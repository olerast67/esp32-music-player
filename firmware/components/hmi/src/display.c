// SPDX-License-Identifier: Apache-2.0
// ST7789 panel over esp_lcd SPI, LVGL 9 display driver and LEDC backlight.
//
// Flushing: LVGL renders into one of two 320 x 10 px RGB565 buffers (internal DMA RAM)
// while the other one is on the wire. flush_cb byte-swaps the strip (the ST7789 takes
// RGB565 MSB first) and queues it; the panel IO's DMA-done callback (ISR context) marks
// the flush ready. flush_wait_cb sleeps on a semaphore instead of LVGL's busy loop, so the
// UI task gives the CPU away while a strip is being sent (~1.3 ms at 40 MHz).
//
// Power: backlight 0 puts the panel into DISPOFF + SLPIN. Waking sends SLPOUT, invalidates
// the whole screen and turns the backlight on only after the last strip of the new frame
// is queued, so the old GRAM content is never visible. While the screen is on, a
// NO_LIGHT_SLEEP PM lock is held: the LEDC timer is clocked from APB and would freeze in
// light sleep (backlight flicker), and the UI wants its 33 ms frame period anyway.
#include <string.h>

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_io_spi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_st7789.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "hmi_priv.h"
#include "hmi_util.h"

static const char *TAG = "hmi.display";

#define LCD_BUF_LINES 10
#define LCD_TRANS_QUEUE_DEPTH 10
#define LCD_CMD_BITS 8
#define LCD_PARAM_BITS 8

#define BL_LEDC_MODE LEDC_LOW_SPEED_MODE
#define BL_LEDC_TIMER LEDC_TIMER_0
#define BL_LEDC_CHANNEL LEDC_CHANNEL_0
#define BL_LEDC_RESOLUTION LEDC_TIMER_10_BIT
#define BL_LEDC_FULL_DUTY (1u << 10)  // LEDC duty range is 0..2^resolution (inclusive = 100 %)
#define BL_PWM_HZ 5000
#define BL_DEFAULT_PERCENT 50
#define BL_FALLBACK_US (250 * 1000)  // backlight on even if no frame arrives after a wake

#define FLUSH_WAIT_SLICE_MS 20
#define FLUSH_WAIT_MAX_MS 500

static struct {
    bool inited;
    const board_config_t *board;
    esp_lcd_panel_io_handle_t io;
    esp_lcd_panel_handle_t panel;
    lv_display_t *disp;
    spi_host_device_t host;
    bool bus_owned;               // we initialized the SPI bus (free it on failure)
    uint8_t *buf[2];
    int32_t hres, vres;

    SemaphoreHandle_t lock;       // panel commands, backlight and sleep state
    SemaphoreHandle_t flush_sem;  // given by the DMA-done callback
    volatile bool flush_busy;     // an LVGL strip is on the wire

    bool bl_ledc;                 // LEDC configured on the backlight pin
    uint8_t bl_percent;           // currently applied
    uint8_t brightness;           // last non-zero request (restored on wake)
    uint8_t bl_target;            // applied when the pending frame is out
    bool bl_pending;
    esp_timer_handle_t bl_timer;

    bool sleeping;                // panel in SLPIN
    bool shutdown;                // power_off in progress: no more panel traffic
    esp_pm_lock_handle_t pm_lock;
    bool pm_held;
    uint32_t flush_errors;
} s_disp;

// ---------------------------------------------------------------------------
// Helpers (caller holds s_disp.lock unless noted)
// ---------------------------------------------------------------------------
static uint32_t lvgl_tick_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static bool map_spi_host(int8_t id, spi_host_device_t *out) {
    switch (id) {
    case 2:
        *out = SPI2_HOST;
        return true;
    case 3:
        *out = SPI3_HOST;
        return true;
    default:
        return false;
    }
}

static void update_pm_lock(void) {
    if (!s_disp.pm_lock) return;
    bool want = !s_disp.shutdown && !s_disp.sleeping && (s_disp.bl_percent > 0 || s_disp.bl_pending);
    if (want && !s_disp.pm_held) {
        if (esp_pm_lock_acquire(s_disp.pm_lock) == ESP_OK) s_disp.pm_held = true;
    } else if (!want && s_disp.pm_held) {
        if (esp_pm_lock_release(s_disp.pm_lock) == ESP_OK) s_disp.pm_held = false;
    }
}

static void backlight_apply(uint8_t percent) {
    s_disp.bl_percent = percent;
    if (!s_disp.bl_ledc) return;
    uint32_t duty = backlight_duty_from_percent(percent, BL_LEDC_FULL_DUTY);
    esp_err_t err = ledc_set_duty(BL_LEDC_MODE, BL_LEDC_CHANNEL, duty);
    if (err == ESP_OK) err = ledc_update_duty(BL_LEDC_MODE, BL_LEDC_CHANNEL);
    if (err != ESP_OK) ESP_LOGW(TAG, "backlight duty: %s", esp_err_to_name(err));
}

static void backlight_pending_done(void) {
    s_disp.bl_pending = false;
    if (s_disp.bl_timer) esp_timer_stop(s_disp.bl_timer);  // ESP_ERR_INVALID_STATE if not running: fine
    backlight_apply(s_disp.bl_target);
    update_pm_lock();
}

static void panel_set_sleep(bool sleep) {
    if (!s_disp.panel || s_disp.sleeping == sleep) return;
    esp_err_t err;
    if (sleep) {
        err = esp_lcd_panel_disp_on_off(s_disp.panel, false);
        if (err == ESP_OK) err = esp_lcd_panel_disp_sleep(s_disp.panel, true);  // SLPIN, waits 100 ms
    } else {
        // SLPOUT needs 5 ms before the next command and 120 ms before a new SLPIN; the
        // driver waits 100 ms and the frame that follows takes longer than the rest.
        err = esp_lcd_panel_disp_sleep(s_disp.panel, false);
        if (err == ESP_OK) err = esp_lcd_panel_disp_on_off(s_disp.panel, true);
    }
    if (err != ESP_OK) ESP_LOGW(TAG, "panel %s: %s", sleep ? "sleep" : "wake", esp_err_to_name(err));
    // Track the requested state even on error: a later request retries the command.
    s_disp.sleeping = sleep;
}

// ---------------------------------------------------------------------------
// LVGL callbacks
// ---------------------------------------------------------------------------
// ISR context (SPI post-transaction callback). Not in IRAM: the SPI interrupt is allocated
// without ESP_INTR_FLAG_IRAM, so it never runs while the flash cache is off.
static bool on_color_trans_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *edata, void *ctx) {
    BaseType_t woken = pdFALSE;
    if (s_disp.flush_busy) {
        s_disp.flush_busy = false;
        if (s_disp.disp) lv_display_flush_ready(s_disp.disp);
    }
    if (s_disp.flush_sem) xSemaphoreGiveFromISR(s_disp.flush_sem, &woken);
    return woken == pdTRUE;
}

static void flush_wait_cb(lv_display_t *disp) {
    uint32_t waited = 0;
    // The semaphore may hold a stale give from a transfer nobody waited for: loop on the flag.
    while (s_disp.flush_busy) {
        if (xSemaphoreTake(s_disp.flush_sem, pdMS_TO_TICKS(FLUSH_WAIT_SLICE_MS)) != pdTRUE) {
            waited += FLUSH_WAIT_SLICE_MS;
            if (waited >= FLUSH_WAIT_MAX_MS) {
                ESP_LOGE(TAG, "display DMA did not finish in %u ms", (unsigned)waited);
                s_disp.flush_busy = false;
                break;
            }
        }
    }
}

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
    xSemaphoreTake(s_disp.lock, portMAX_DELAY);
    if (s_disp.sleeping || s_disp.shutdown || !s_disp.panel) {
        // Nothing is visible: skip the SPI traffic. The wake path redraws everything.
        xSemaphoreGive(s_disp.lock);
        lv_display_flush_ready(disp);
        return;
    }
    lv_draw_rgb565_swap(px_map, lv_area_get_size(area));
    s_disp.flush_busy = true;
    esp_err_t err = esp_lcd_panel_draw_bitmap(s_disp.panel, area->x1, area->y1, area->x2 + 1, area->y2 + 1, px_map);
    if (err != ESP_OK) {
        s_disp.flush_busy = false;
        lv_display_flush_ready(disp);
        if ((s_disp.flush_errors++ % 100) == 0) ESP_LOGE(TAG, "draw_bitmap: %s", esp_err_to_name(err));
    }
    if (s_disp.bl_pending && lv_display_flush_is_last(disp)) backlight_pending_done();
    xSemaphoreGive(s_disp.lock);
}

// esp_timer task: turns the backlight on when a wake produced no frame (nothing invalid).
static void bl_fallback_cb(void *arg) {
    if (xSemaphoreTake(s_disp.lock, 0) != pdTRUE) {
        // A panel command (SLPIN/SLPOUT waits 100 ms) holds the lock: never block the
        // esp_timer task, try again shortly.
        esp_timer_start_once(s_disp.bl_timer, 20 * 1000);
        return;
    }
    if (s_disp.bl_pending && !s_disp.sleeping && !s_disp.shutdown) backlight_pending_done();
    xSemaphoreGive(s_disp.lock);
}

// ---------------------------------------------------------------------------
// Init
// ---------------------------------------------------------------------------
static void backlight_init(const board_config_t *board) {
    int bl = board->display.backlight;
    if (bl < 0) return;
    // A deep-sleep hold from power_off() keeps the pin frozen until released.
    gpio_hold_dis((gpio_num_t)bl);
    gpio_deep_sleep_hold_dis();

    ledc_timer_config_t tcfg = {
        .speed_mode = BL_LEDC_MODE,
        .duty_resolution = BL_LEDC_RESOLUTION,
        .timer_num = BL_LEDC_TIMER,
        .freq_hz = BL_PWM_HZ,
        // APB: when DFS lowers APB to 40 MHz the PWM frequency halves but the duty ratio,
        // i.e. the brightness, stays the same.
        .clk_cfg = LEDC_USE_APB_CLK,
    };
    esp_err_t err = ledc_timer_config(&tcfg);
    if (err == ESP_OK) {
        ledc_channel_config_t ccfg = {
            .gpio_num = bl,
            .speed_mode = BL_LEDC_MODE,
            .channel = BL_LEDC_CHANNEL,
            .timer_sel = BL_LEDC_TIMER,
            .duty = 0,
            .hpoint = 0,
            .sleep_mode = LEDC_SLEEP_MODE_NO_ALIVE_NO_PD,
            .flags.output_invert = board->display.backlight_active_high ? 0 : 1,
        };
        err = ledc_channel_config(&ccfg);
    }
    if (err != ESP_OK) {
        // Fall back to a plain on/off pin so the screen is still usable.
        ESP_LOGE(TAG, "backlight PWM on GPIO%d: %s (on/off only)", bl, esp_err_to_name(err));
        gpio_config_t io = {.pin_bit_mask = 1ULL << bl, .mode = GPIO_MODE_OUTPUT};
        gpio_config(&io);
        gpio_set_level((gpio_num_t)bl, board->display.backlight_active_high ? 1 : 0);
        return;
    }
    s_disp.bl_ledc = true;
}

static esp_err_t panel_init(const board_config_t *board, spi_host_device_t host) {
    const size_t buf_bytes = (size_t)s_disp.hres * LCD_BUF_LINES * sizeof(uint16_t);

    spi_bus_config_t bus = {
        .mosi_io_num = board->display.mosi,
        .miso_io_num = -1,
        .sclk_io_num = board->display.sclk,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .data4_io_num = -1,
        .data5_io_num = -1,
        .data6_io_num = -1,
        .data7_io_num = -1,
        .max_transfer_sz = (int)buf_bytes,
    };
    esp_err_t err = spi_bus_initialize(host, &bus, SPI_DMA_CH_AUTO);
    if (err == ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "SPI host %d already initialized, sharing it", (int)board->display.host);
    } else if (err != ESP_OK) {
        ESP_LOGE(TAG, "SPI bus: %s", esp_err_to_name(err));
        return err;
    } else {
        s_disp.bus_owned = true;
    }
    s_disp.host = host;

    esp_lcd_panel_io_spi_config_t io_cfg = {
        .cs_gpio_num = (gpio_num_t)board->display.cs,
        .dc_gpio_num = (gpio_num_t)board->display.dc,
        .spi_mode = 0,
        .pclk_hz = board->display.clock_hz ? board->display.clock_hz : 40 * 1000 * 1000,
        .trans_queue_depth = LCD_TRANS_QUEUE_DEPTH,
        .on_color_trans_done = on_color_trans_done,
        .user_ctx = NULL,
        .lcd_cmd_bits = LCD_CMD_BITS,
        .lcd_param_bits = LCD_PARAM_BITS,
    };
    err = esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)host, &io_cfg, &s_disp.io);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "panel IO: %s", esp_err_to_name(err));
        return err;
    }

    esp_lcd_panel_dev_config_t dev_cfg = {
        .reset_gpio_num = (gpio_num_t)board->display.rst,
        .rgb_ele_order = board->display.bgr ? LCD_RGB_ELEMENT_ORDER_BGR : LCD_RGB_ELEMENT_ORDER_RGB,
        .data_endian = LCD_RGB_DATA_ENDIAN_BIG,
        .bits_per_pixel = 16,
    };
    err = esp_lcd_new_panel_st7789(s_disp.io, &dev_cfg, &s_disp.panel);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ST7789 panel: %s", esp_err_to_name(err));
        return err;
    }

    // Reset (hardware if wired, else SWRESET), SLPOUT, pixel format, then orientation.
    err = esp_lcd_panel_reset(s_disp.panel);
    if (err == ESP_OK) err = esp_lcd_panel_init(s_disp.panel);
    if (err == ESP_OK) err = esp_lcd_panel_invert_color(s_disp.panel, board->display.invert_colors);
    if (err == ESP_OK) err = esp_lcd_panel_swap_xy(s_disp.panel, board->display.swap_xy);
    if (err == ESP_OK) err = esp_lcd_panel_mirror(s_disp.panel, board->display.mirror_x, board->display.mirror_y);
    if (err == ESP_OK) err = esp_lcd_panel_set_gap(s_disp.panel, board->display.x_gap, board->display.y_gap);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "panel setup: %s (is the display connected?)", esp_err_to_name(err));
        return err;
    }
    return ESP_OK;
}

static esp_err_t alloc_buffers(void) {
    const size_t buf_bytes = (size_t)s_disp.hres * LCD_BUF_LINES * sizeof(uint16_t);
    const size_t align = LV_DRAW_BUF_ALIGN < 4 ? 4 : LV_DRAW_BUF_ALIGN;
    for (int i = 0; i < 2; i++) {
        s_disp.buf[i] = heap_caps_aligned_alloc(align, buf_bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        if (!s_disp.buf[i]) {
            ESP_LOGE(TAG, "no internal DMA RAM for display buffer %d (%u bytes)", i, (unsigned)buf_bytes);
            return ESP_ERR_NO_MEM;
        }
    }
    return ESP_OK;
}

// Black frame before the panel is switched on: the GRAM holds noise after power-up.
static void panel_clear(void) {
    const size_t buf_bytes = (size_t)s_disp.hres * LCD_BUF_LINES * sizeof(uint16_t);
    memset(s_disp.buf[0], 0, buf_bytes);
    for (int32_t y = 0; y < s_disp.vres; y += LCD_BUF_LINES) {
        int32_t y_end = y + LCD_BUF_LINES;
        if (y_end > s_disp.vres) y_end = s_disp.vres;
        // The buffer never changes, so queued DMA reads of it are safe.
        if (esp_lcd_panel_draw_bitmap(s_disp.panel, 0, y, s_disp.hres, y_end, s_disp.buf[0]) != ESP_OK) break;
    }
}

static void display_cleanup(void) {
    if (s_disp.panel) esp_lcd_panel_del(s_disp.panel);
    if (s_disp.io) esp_lcd_panel_io_del(s_disp.io);
    if (s_disp.bus_owned) spi_bus_free(s_disp.host);
    for (int i = 0; i < 2; i++) {
        heap_caps_free(s_disp.buf[i]);
        s_disp.buf[i] = NULL;
    }
    if (s_disp.bl_timer) esp_timer_delete(s_disp.bl_timer);
    if (s_disp.pm_lock) esp_pm_lock_delete(s_disp.pm_lock);
    if (s_disp.flush_sem) vSemaphoreDelete(s_disp.flush_sem);
    if (s_disp.lock) vSemaphoreDelete(s_disp.lock);
    bool bl_ledc = s_disp.bl_ledc;
    memset(&s_disp, 0, sizeof s_disp);
    s_disp.bl_ledc = bl_ledc;  // the channel stays configured (duty 0)
}

lv_display_t *display_init(const board_config_t *board) {
    if (s_disp.inited) return s_disp.disp;
    if (!board) return NULL;

    spi_host_device_t host;
    if (!map_spi_host(board->display.host, &host) || board->display.sclk < 0 || board->display.mosi < 0 ||
        board->display.dc < 0) {
        ESP_LOGE(TAG, "board has no usable display (host %d, SCLK %d, MOSI %d, DC %d)", board->display.host,
                 board->display.sclk, board->display.mosi, board->display.dc);
        return NULL;
    }
    s_disp.board = board;
    s_disp.hres = board->display.swap_xy ? board->display.height : board->display.width;
    s_disp.vres = board->display.swap_xy ? board->display.width : board->display.height;
    if (s_disp.hres <= 0 || s_disp.vres <= 0) {
        ESP_LOGE(TAG, "invalid panel size %dx%d", (int)board->display.width, (int)board->display.height);
        return NULL;
    }
    if (s_disp.hres != UI_WIDTH || s_disp.vres != UI_HEIGHT) {
        ESP_LOGW(TAG, "panel is %dx%d after rotation, the UI is laid out for %dx%d", (int)s_disp.hres,
                 (int)s_disp.vres, UI_WIDTH, UI_HEIGHT);
    }

    // Backlight first and off, so nothing of the power-up noise is visible.
    backlight_init(board);

    s_disp.lock = xSemaphoreCreateMutex();
    s_disp.flush_sem = xSemaphoreCreateBinary();
    if (!s_disp.lock || !s_disp.flush_sem) {
        ESP_LOGE(TAG, "no mem for display locks");
        display_cleanup();
        return NULL;
    }
    esp_err_t err = esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "display", &s_disp.pm_lock);
    if (err != ESP_OK) {
        s_disp.pm_lock = NULL;  // PM disabled in sdkconfig: nothing to hold
        if (err != ESP_ERR_NOT_SUPPORTED) ESP_LOGW(TAG, "PM lock: %s", esp_err_to_name(err));
    }
    const esp_timer_create_args_t targs = {.callback = bl_fallback_cb, .name = "backlight"};
    if (esp_timer_create(&targs, &s_disp.bl_timer) != ESP_OK) s_disp.bl_timer = NULL;

    if (alloc_buffers() != ESP_OK || panel_init(board, host) != ESP_OK) {
        display_cleanup();
        return NULL;
    }
    panel_clear();
    if (esp_lcd_panel_disp_on_off(s_disp.panel, true) != ESP_OK) {  // also waits for the clear DMA
        ESP_LOGE(TAG, "display on failed");
        display_cleanup();
        return NULL;
    }

    if (!lv_is_initialized()) lv_init();
    lv_tick_set_cb(lvgl_tick_ms);
    s_disp.disp = lv_display_create(s_disp.hres, s_disp.vres);
    if (!s_disp.disp) {
        ESP_LOGE(TAG, "lv_display_create failed");
        display_cleanup();
        return NULL;
    }
    lv_display_set_color_format(s_disp.disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(s_disp.disp, s_disp.buf[0], s_disp.buf[1],
                           (uint32_t)(s_disp.hres * LCD_BUF_LINES * sizeof(uint16_t)), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(s_disp.disp, flush_cb);
    lv_display_set_flush_wait_cb(s_disp.disp, flush_wait_cb);

    s_disp.brightness = BL_DEFAULT_PERCENT;
    s_disp.bl_percent = 0;
    s_disp.sleeping = false;
    s_disp.inited = true;
    ESP_LOGI(TAG, "ST7789 %dx%d on SPI%d @ %u MHz, backlight GPIO%d", (int)s_disp.hres, (int)s_disp.vres,
             (int)board->display.host, (unsigned)(board->display.clock_hz / 1000000), board->display.backlight);
    return s_disp.disp;
}

// ---------------------------------------------------------------------------
// Public controls
// ---------------------------------------------------------------------------
void display_set_backlight(uint8_t percent) {
    if (!s_disp.inited) return;
    if (percent > 100) percent = 100;
    bool redraw = false;

    xSemaphoreTake(s_disp.lock, portMAX_DELAY);
    if (s_disp.shutdown) {
        xSemaphoreGive(s_disp.lock);
        return;
    }
    if (percent == 0) {
        s_disp.bl_pending = false;
        if (s_disp.bl_timer) esp_timer_stop(s_disp.bl_timer);
        backlight_apply(0);
        panel_set_sleep(true);
    } else {
        s_disp.brightness = percent;
        if (s_disp.sleeping) {
            panel_set_sleep(false);
            s_disp.bl_target = percent;
            s_disp.bl_pending = true;
            if (s_disp.bl_timer) {
                esp_timer_stop(s_disp.bl_timer);
                esp_timer_start_once(s_disp.bl_timer, BL_FALLBACK_US);
            }
            redraw = true;
        } else if (s_disp.bl_pending) {
            s_disp.bl_target = percent;  // applied with the frame that is being prepared
        } else {
            backlight_apply(percent);
        }
    }
    update_pm_lock();
    xSemaphoreGive(s_disp.lock);

    if (redraw && s_disp.disp) {
        // The panel skipped every frame while asleep: redraw everything.
        lv_obj_t *scr = lv_display_get_screen_active(s_disp.disp);
        if (scr) lv_obj_invalidate(scr);
    }
}

void display_sleep(bool sleep) {
    if (!s_disp.inited) return;
    if (sleep) {
        display_set_backlight(0);
    } else {
        display_set_backlight(s_disp.brightness ? s_disp.brightness : BL_DEFAULT_PERCENT);
    }
}

bool display_is_awake(void) {
    if (!s_disp.inited) return true;
    return !s_disp.shutdown && !s_disp.sleeping && (s_disp.bl_percent > 0 || s_disp.bl_pending);
}

void display_shutdown(void) {
    if (!s_disp.inited) return;
    // Called from whichever task powers off; do not wait forever for a stuck UI task.
    bool locked = xSemaphoreTake(s_disp.lock, pdMS_TO_TICKS(1000)) == pdTRUE;
    s_disp.bl_pending = false;
    if (s_disp.bl_timer) esp_timer_stop(s_disp.bl_timer);
    backlight_apply(0);
    panel_set_sleep(true);
    s_disp.shutdown = true;
    update_pm_lock();

    const board_config_t *b = s_disp.board;
    int bl = b ? b->display.backlight : -1;
    if (bl >= 0) {
        // Digital pads float in deep sleep and many modules pull BLK up (backlight on):
        // drive the off level and hold it through deep sleep.
        int off = b->display.backlight_active_high ? 0 : 1;
        if (s_disp.bl_ledc) ledc_stop(BL_LEDC_MODE, BL_LEDC_CHANNEL, 0);
        gpio_set_level((gpio_num_t)bl, off);
        gpio_config_t io = {.pin_bit_mask = 1ULL << bl, .mode = GPIO_MODE_OUTPUT};
        gpio_config(&io);  // also routes the pad back from LEDC to plain GPIO, no inversion
        gpio_set_level((gpio_num_t)bl, off);
        gpio_hold_en((gpio_num_t)bl);
    }
    if (locked) xSemaphoreGive(s_disp.lock);
}
