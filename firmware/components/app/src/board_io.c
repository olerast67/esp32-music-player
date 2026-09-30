// SPDX-License-Identifier: Apache-2.0
// Board outputs and Pro specifics: SD card power, the USB card-reader mux, the DAC RESET line
// on the I/O expander, the flash-voltage eFuse needed for SDMMC 4-bit, and the USB card
// reader mode.
//
// eFuse (Pro): GPIO12 is SD D2 in 4-bit mode and the MTDI strapping pin that picks the flash
// voltage at reset. The card's pull-up on D2 can select 1.8 V, and the 3.3 V flash of the
// WROVER-E then does not boot (or boots unreliably). Burning XPD_SDIO_FORCE, XPD_SDIO_REG
// and XPD_SDIO_TIEH (what "espefuse.py set_flash_voltage 3.3V" does) fixes VDD_SDIO at 3.3 V.
// Risks: it is permanent; on a module with 1.8 V flash it would destroy the flash, which is
// why it is only offered on the Pro board (WROVER-E, 3.3 V flash) and only after the user
// confirms the eFuse screen; a brown-out while burning can leave a partly written eFuse block
// (the IDF API burns and verifies all three bits in one batch). Until the eFuse is burned the
// card runs in 1-bit mode, which never uses D2.
#include <string.h>

#include "app_priv.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hmi.h"
#include "sdkconfig.h"

#if CONFIG_PLAYER_BOARD_PRO
#include "esp_efuse.h"
#include "esp_efuse_table.h"
#endif

static const char *TAG = "board_io";

#define USB_DEBOUNCE_MS 500u

static struct {
    const board_config_t *b;
    bool sd4_allowed;
    bool efuse_needed;
    bool efuse_burning;
    volatile bool efuse_req;
    int usb_stable;          // -1 unknown
    int usb_raw;
    uint32_t usb_changed_ms;
    bool usb_waiting;        // USB power present, waiting for the playback to stop
} B = {.sd4_allowed = true, .usb_stable = -1, .usb_raw = -1};

static void gpio_out(int pin, bool level) {
    if (pin < 0) return;
    gpio_config_t io = {.pin_bit_mask = 1ULL << pin, .mode = GPIO_MODE_OUTPUT};
    gpio_set_level((gpio_num_t)pin, level ? 1 : 0);
    gpio_config(&io);
    gpio_set_level((gpio_num_t)pin, level ? 1 : 0);
}

static void drive(int gpio, int exp_bit, bool level, const char *what) {
    if (gpio >= 0) {
        gpio_out(gpio, level);
    } else if (exp_bit >= 0) {
        esp_err_t err = hmi_expander_set_output((uint8_t)exp_bit, level);
        if (err != ESP_OK) ESP_LOGW(TAG, "%s (expander bit %d): %s", what, exp_bit, esp_err_to_name(err));
    }
}

#if CONFIG_PLAYER_BOARD_PRO
static void efuse_check(void) {
    bool force = esp_efuse_read_field_bit(ESP_EFUSE_XPD_SDIO_FORCE);
    bool reg = esp_efuse_read_field_bit(ESP_EFUSE_XPD_SDIO_REG);
    bool tieh = esp_efuse_read_field_bit(ESP_EFUSE_XPD_SDIO_TIEH);
    if (force) {
        if (reg && !tieh) {
            ESP_LOGE(TAG, "eFuse forces VDD_SDIO to 1.8 V: wrong for a WROVER-E; SD stays in 1-bit mode");
            B.sd4_allowed = false;
        } else {
            B.sd4_allowed = true;  // 3.3 V fixed, or the internal regulator is off (VDD_SDIO fed externally)
        }
        B.efuse_needed = false;
        ESP_LOGI(TAG, "flash-voltage eFuse set (REG %d, TIEH %d): SDMMC 4-bit", reg, tieh);
        return;
    }
#if CONFIG_PLAYER_FIRST_BOOT_EFUSE
    B.sd4_allowed = false;
    B.efuse_needed = true;
    ESP_LOGW(TAG, "flash-voltage eFuse not set: SD in 1-bit mode until it is burned");
#else
    B.sd4_allowed = true;
    B.efuse_needed = false;
    ESP_LOGW(TAG, "flash-voltage eFuse not set and the check is disabled: SDMMC 4-bit");
#endif
}
#endif

void board_io_init(const board_config_t *board) {
    B.b = board;
    if (!board) return;
    // Card powered and connected to the ESP32.
    if (board->sd.power_en >= 0 || board->sd.power_exp_bit >= 0) {
        drive(board->sd.power_en, board->sd.power_exp_bit, board->sd.power_on_level, "SD power");
    }
    if (board_io_has_card_mux()) {
        drive(board->sd.mux_sel, board->sd.mux_exp_bit, !board->sd.mux_usb_level, "SD mux");
    }
    // DAC in reset until the driver probes it (it pulses RESET through board_io_dac_reset).
    if (board->audio.dac_reset < 0 && board->audio.dac_reset_exp_bit >= 0) {
        drive(-1, board->audio.dac_reset_exp_bit, false, "DAC reset");
    }
#if CONFIG_PLAYER_BOARD_PRO
    efuse_check();
#endif
}

void board_io_dac_reset(bool assert, void *user) {
    (void)user;
    if (!B.b || B.b->audio.dac_reset_exp_bit < 0) return;
    drive(-1, B.b->audio.dac_reset_exp_bit, !assert, "DAC reset");
}

bool board_io_has_card_mux(void) { return B.b && (B.b->sd.mux_sel >= 0 || B.b->sd.mux_exp_bit >= 0); }

void board_io_card_to_usb(bool usb) {
    if (!board_io_has_card_mux()) return;
    bool level = usb ? B.b->sd.mux_usb_level : !B.b->sd.mux_usb_level;
    drive(B.b->sd.mux_sel, B.b->sd.mux_exp_bit, level, "SD mux");
}

int board_io_usb_power(void) {
    if (!B.b || B.b->usb_detect < 0) return -1;
    int lv = gpio_get_level((gpio_num_t)B.b->usb_detect);
    return (lv == (B.b->usb_detect_active_high ? 1 : 0)) ? 1 : 0;
}

bool board_io_sd_4bit_allowed(void) { return B.sd4_allowed; }

bool board_io_efuse_needed(void) { return B.efuse_needed; }

void board_io_efuse_request(void) {
    B.efuse_req = true;
    app_svc_kick();
}

void board_io_efuse_service(void) {
    if (!B.efuse_req) return;
    B.efuse_req = false;
#if CONFIG_PLAYER_BOARD_PRO
    if (!B.efuse_needed || B.efuse_burning) return;
    B.efuse_burning = true;
    ESP_LOGW(TAG, "burning XPD_SDIO_FORCE, XPD_SDIO_REG, XPD_SDIO_TIEH (VDD_SDIO = 3.3 V)");
    esp_err_t err = esp_efuse_batch_write_begin();
    if (err == ESP_OK) err = esp_efuse_write_field_bit(ESP_EFUSE_XPD_SDIO_FORCE);
    if (err == ESP_OK) err = esp_efuse_write_field_bit(ESP_EFUSE_XPD_SDIO_REG);
    if (err == ESP_OK) err = esp_efuse_write_field_bit(ESP_EFUSE_XPD_SDIO_TIEH);
    if (err == ESP_OK) {
        err = esp_efuse_batch_write_commit();
    } else {
        esp_efuse_batch_write_cancel();
    }
    bool ok = err == ESP_OK && esp_efuse_read_field_bit(ESP_EFUSE_XPD_SDIO_FORCE) &&
              esp_efuse_read_field_bit(ESP_EFUSE_XPD_SDIO_REG) && esp_efuse_read_field_bit(ESP_EFUSE_XPD_SDIO_TIEH);
    B.efuse_needed = false;
    app_efuse_set_pending(false);
    if (!ok) {
        ESP_LOGE(TAG, "eFuse burn failed: %s", esp_err_to_name(err));
        core_event_post_text(EV_TOAST, 0, app_tr("Ошибка записи eFuse", "eFuse write failed"));
        B.efuse_burning = false;
        return;
    }
    ESP_LOGI(TAG, "eFuse burned, restarting for SDMMC 4-bit");
    core_event_post_text(EV_TOAST, 0, app_tr("Готово, перезапуск", "Done, restarting"));
    vTaskDelay(pdMS_TO_TICKS(1500));
    app_reboot();
#endif
}

void board_io_service(uint32_t now) {
#if CONFIG_PLAYER_BOARD_PRO && CONFIG_PLAYER_USB_CARD_READER
    if (!board_io_has_card_mux()) return;
    int raw = board_io_usb_power();
    if (raw < 0) return;
    if (raw != B.usb_raw) {
        B.usb_raw = raw;
        B.usb_changed_ms = now;
        return;
    }
    if (raw != B.usb_stable && now - B.usb_changed_ms >= USB_DEBOUNCE_MS) {
        // Only a plug-in after boot starts the reader mode: a player switched on while it
        // charges keeps its card.
        bool rising = B.usb_stable == 0 && raw == 1;
        B.usb_stable = raw;
        B.usb_waiting = rising;
        if (raw == 0 && storage_state() == STORAGE_USB) storage_set_usb(false);
    }
    if (B.usb_waiting && B.usb_stable == 1) {
        // Hand the card over only while nothing plays (a charger looks like a PC). The
        // session saves the player state before the card goes away.
        if (!g_app_playing && storage_state() != STORAGE_USB) {
            B.usb_waiting = false;
            storage_set_usb(true);
        }
    }
#else
    (void)now;
#endif
}
