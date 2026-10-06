// SPDX-License-Identifier: Apache-2.0
// Power management: dynamic frequency scaling with automatic light sleep, a counted CPU
// boost lock, and power off into deep sleep.
//
// DFS: max = max_mhz (160 by default, docs/RESEARCH.md 7.4), min = XTAL (40 MHz). On the
// classic ESP32 the I2S driver holds ESP_PM_APB_FREQ_MAX while a channel is enabled, whatever
// its clock source, so during wired playback the CPU sits at 80 MHz (max 160) or 240 MHz
// (max 240) and light sleep never happens; the decoder raises it to max with power_boost()
// when its buffer runs low. Light sleep (~0.8 mA) happens on pause with the I2S channel
// disabled, the screen off and the wheel counter stopped (see input.c and display.c).
// Automatic light sleep needs CONFIG_FREERTOS_USE_TICKLESS_IDLE; without it only DFS runs.
#include <string.h>

#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "hmi_priv.h"
#include "hmi_util.h"
#include "sdkconfig.h"

static const char *TAG = "hmi.power";

#define WAKE_RELEASE_TIMEOUT_US (3 * 1000 * 1000)
#define WAKE_RELEASE_STABLE_MS 50

static struct {
    bool configured;
    esp_pm_lock_handle_t boost_lock;
    SemaphoreHandle_t boost_mutex;
    int boost_count;
} s_pwr;

static bool valid_cpu_mhz(uint32_t mhz) { return mhz == 80 || mhz == 160 || mhz == 240; }

void power_init(uint32_t max_mhz) {
    if (!valid_cpu_mhz(max_mhz)) {
        uint32_t fallback = 160;
#ifdef CONFIG_PLAYER_CPU_MAX_MHZ
        if (valid_cpu_mhz(CONFIG_PLAYER_CPU_MAX_MHZ)) fallback = CONFIG_PLAYER_CPU_MAX_MHZ;
#endif
        ESP_LOGW(TAG, "CPU max %u MHz is not 80/160/240, using %u", (unsigned)max_mhz, (unsigned)fallback);
        max_mhz = fallback;
    }

    int min_mhz = 80;
#if defined(CONFIG_XTAL_FREQ) && CONFIG_XTAL_FREQ >= 24
    min_mhz = CONFIG_XTAL_FREQ;  // CPU straight from the crystal when no lock is held
#endif
#if CONFIG_FREERTOS_USE_TICKLESS_IDLE
    const bool light_sleep = true;
#else
    const bool light_sleep = false;
    ESP_LOGW(TAG, "CONFIG_FREERTOS_USE_TICKLESS_IDLE is off: DFS only, no automatic light sleep");
#endif

    esp_pm_config_t cfg = {
        .max_freq_mhz = (int)max_mhz,
        .min_freq_mhz = min_mhz,
        .light_sleep_enable = light_sleep,
    };
    esp_err_t err = esp_pm_configure(&cfg);
    if (err == ESP_ERR_INVALID_ARG && cfg.min_freq_mhz < 80) {
        cfg.min_freq_mhz = 80;
        err = esp_pm_configure(&cfg);
    }
    if (err == ESP_OK) {
        s_pwr.configured = true;
        ESP_LOGI(TAG, "DFS %d..%d MHz, light sleep %s", cfg.min_freq_mhz, cfg.max_freq_mhz,
                 light_sleep ? "on" : "off");
    } else {
        ESP_LOGE(TAG, "esp_pm_configure: %s (CONFIG_PM_ENABLE?)", esp_err_to_name(err));
    }

    if (!s_pwr.boost_mutex) s_pwr.boost_mutex = xSemaphoreCreateMutex();
    if (!s_pwr.boost_lock) {
        err = esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "boost", &s_pwr.boost_lock);
        if (err != ESP_OK) {
            s_pwr.boost_lock = NULL;
            if (err != ESP_ERR_NOT_SUPPORTED) ESP_LOGW(TAG, "boost lock: %s", esp_err_to_name(err));
        }
    }
}

void power_boost(bool on) {
    if (!s_pwr.boost_lock || !s_pwr.boost_mutex) return;
    // The mutex keeps the count and the PM lock state in step when several tasks boost.
    xSemaphoreTake(s_pwr.boost_mutex, portMAX_DELAY);
    if (on) {
        if (esp_pm_lock_acquire(s_pwr.boost_lock) == ESP_OK) s_pwr.boost_count++;
    } else if (s_pwr.boost_count > 0) {
        if (esp_pm_lock_release(s_pwr.boost_lock) == ESP_OK) s_pwr.boost_count--;
    } else {
        ESP_LOGW(TAG, "power_boost(false) without a matching power_boost(true)");
    }
    xSemaphoreGive(s_pwr.boost_mutex);
}

// ---------------------------------------------------------------------------
// Power off
// ---------------------------------------------------------------------------
static bool expander_buttons_released(const board_config_t *b, uint16_t levels) {
    for (int i = 0; i < BTN_COUNT; i++) {
        const board_button_pin_t *p = &b->buttons[i];
        if (i == BTN_HOLD || p->expander_bit < 0 || p->expander_bit > 15) continue;  // HOLD may stay on
        bool lv = (levels >> p->expander_bit) & 1u;
        if (p->active_low ? !lv : lv) return false;
    }
    return true;
}

// The wake input must be idle before sleeping, or the chip wakes at once: a GPIO wake button
// must be released; with the expander INT as wake source every button on the expander must
// be released (a release is a change and would assert INT), then a last read clears INT.
// Returns false when the line did not go idle in time.
static bool wait_wake_idle(const board_config_t *b, int wake, bool expander_int) {
    int64_t deadline = esp_timer_get_time() + WAKE_RELEASE_TIMEOUT_US;
    int64_t idle_since = -1;
    while (esp_timer_get_time() < deadline) {
        bool idle = true;
        if (expander_int) {
            uint16_t levels;
            if (hmi_expander_read(&levels) == ESP_OK) idle = expander_buttons_released(b, levels);
        }
        if (gpio_get_level((gpio_num_t)wake) == 0) idle = false;
        int64_t now = esp_timer_get_time();
        if (!idle) {
            idle_since = -1;
        } else if (idle_since < 0) {
            idle_since = now;
        } else if (now - idle_since >= WAKE_RELEASE_STABLE_MS * 1000) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return false;
}

void power_off(const board_config_t *board) {
    ESP_LOGI(TAG, "power off");
    // No automatic light sleep from here on: it would re-arm the timer wakeup source.
    esp_pm_lock_handle_t awake = NULL;
    if (esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "power_off", &awake) == ESP_OK) esp_pm_lock_acquire(awake);

    display_shutdown();

    int wake = board ? board->wake_gpio : -1;
    bool wake_ok = wake >= 0 && rtc_gpio_is_valid_gpio((gpio_num_t)wake);
    bool expander_int = wake_ok && board->expander.int_gpio == wake && hmi_expander_present();
    if (wake >= 0 && !wake_ok) ESP_LOGE(TAG, "wake GPIO%d is not an RTC GPIO", wake);

    if (wake_ok) {
        gpio_config_t io = {
            .pin_bit_mask = 1ULL << wake,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = hmi_gpio_has_pulls(wake) ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        gpio_config(&io);
        if (!wait_wake_idle(board, wake, expander_int)) {
            if (gpio_get_level((gpio_num_t)wake) == 0) {
                // A line that stays low (key held for seconds, INT not connected or shorted)
                // would wake the chip at once, again and again, and drain the battery.
                ESP_LOGE(TAG, "wake line GPIO%d stays low: sleeping without a key wake (reset starts the player)",
                         wake);
                wake_ok = false;
            } else {
                ESP_LOGW(TAG, "wake input GPIO%d did not settle: the player may wake up at once", wake);
            }
        }
    }

    // Light sleep left a timer wakeup armed (esp_pm enables it with 0 us): clear all sources.
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    if (wake_ok) {
        if (hmi_gpio_has_pulls(wake)) {
            // RTC pull-up keeps an active-low button (to GND) idle high during deep sleep.
            // GPIO34..39 (Lite: expander INT on GPIO39) have none: the board's resistor does it.
            rtc_gpio_pullup_en((gpio_num_t)wake);
            rtc_gpio_pulldown_dis((gpio_num_t)wake);
        }
        // ext0 keeps the RTC peripherals powered, so the pull-up stays on.
        esp_err_t err = esp_sleep_enable_ext0_wakeup((gpio_num_t)wake, 0);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "ext0 wake on GPIO%d: %s, trying ext1", wake, esp_err_to_name(err));
            esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);  // keep the pull-up
#if CONFIG_IDF_TARGET_ESP32
            err = esp_sleep_enable_ext1_wakeup_io(1ULL << wake, ESP_EXT1_WAKEUP_ALL_LOW);
#else
            err = esp_sleep_enable_ext1_wakeup_io(1ULL << wake, ESP_EXT1_WAKEUP_ANY_LOW);
#endif
            if (err != ESP_OK) ESP_LOGE(TAG, "ext1 wake on GPIO%d: %s", wake, esp_err_to_name(err));
        }
        if (expander_int) {
            uint16_t levels;
            hmi_expander_read(&levels);  // clear INT right before sleeping
        }
        ESP_LOGI(TAG, "deep sleep, wake on GPIO%d low", wake);
    } else {
        ESP_LOGW(TAG, "no wake source: only reset or a power cycle starts the player again");
    }

    // Keep pads with gpio_hold_en() (backlight off level) through deep sleep.
    gpio_deep_sleep_hold_en();
    esp_deep_sleep_start();
}
