// SPDX-License-Identifier: Apache-2.0
// Firmware updates outside the web interface, and the rollback confirmation.
//
// Rollback (CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE): an image installed over Wi-Fi or from
// the card boots "pending verify". It is confirmed with esp_ota_mark_app_valid_cancel_
// rollback() after a self-test: the UI task runs, the card was tried once, and 10 s passed
// without a crash. A crash or reset before that makes the bootloader return to the previous
// image on the next boot. An image whose version tag does not name the board table it was
// compiled with (built in a directory configured for the other board) is never confirmed:
// it rolls back at once (firmware/CMakeLists.txt refuses to configure such a build).
//
// Card update: /sdcard/update/firmware.bin (the "-app.bin" of a release) is checked (ESP32
// image magic and chip, application descriptor of the same project, board tag "+lite" /
// "+pro" in the version), written to the other OTA slot and verified by esp_ota_end(). The
// file is then renamed to firmware.bin.done, so it is installed once, and the player
// restarts into it. Playback and the library scan stop first: flash writes stall PSRAM.
// A refused file is renamed to firmware.bin.bad. Runs on the service task, whose stack is
// in internal RAM (required while the flash cache is off).
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "app_logic.h"
#include "app_priv.h"
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "update";

#define SELF_TEST_MS 10000u
#define CARD_BUF 4096u

_Static_assert(sizeof(esp_image_header_t) == APP_IMG_HEADER_LEN, "image header size");
_Static_assert(sizeof(esp_image_segment_header_t) == APP_IMG_SEGMENT_LEN, "segment header size");
_Static_assert(sizeof(esp_app_desc_t) == APP_IMG_DESC_LEN, "app descriptor size");
_Static_assert(offsetof(esp_image_header_t, chip_id) == APP_IMG_CHIP_ID_OFFSET, "chip id offset");
_Static_assert(offsetof(esp_app_desc_t, version) == APP_DESC_VERSION_OFFSET, "version offset");
_Static_assert(offsetof(esp_app_desc_t, project_name) == APP_DESC_PROJECT_OFFSET, "project offset");

static struct {
    bool pending_verify;
    bool confirmed;
    bool never_confirm;       // the image carries the wrong board tag
    bool storage_tried;
    bool card_check_waiting;  // a card update waits for the confirmation
} U;

void update_boot_init(void) {
    const esp_partition_t *run = esp_ota_get_running_partition();
    esp_ota_img_states_t st;
    U.pending_verify =
        run && esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY;
    const char *version = esp_app_get_description()->version;
    const char *tag = app_board()->fw_tag;
    switch (app_boot_action(U.pending_verify, version, tag)) {
    case APP_BOOT_RUN:
        break;
    case APP_BOOT_WRONG_TAG:
        ESP_LOGE(TAG, "version %s has no board tag \"+%s\" (built in a directory configured for another board?): "
                      "updates for this board will be refused", version, tag);
        break;
    case APP_BOOT_CONFIRM_LATER:
        ESP_LOGW(TAG, "new firmware on %s: confirming after the self-test", run->label);
        break;
    case APP_BOOT_ROLL_BACK: {
        // Compiled for this board table but tagged for another: the update checks of the
        // other board would take it too, so it must not stay. Back to the previous image now;
        // if that is impossible it stays unconfirmed and the bootloader drops it at the next
        // reset.
        U.never_confirm = true;
        ESP_LOGE(TAG, "new firmware %s is not tagged \"+%s\": rolling back", version, tag);
        esp_err_t err = esp_ota_mark_app_invalid_rollback_and_reboot();
        ESP_LOGE(TAG, "rollback failed (%s): the image stays unconfirmed", esp_err_to_name(err));
        break;
    }
    }
}

void update_note_storage_tried(void) { U.storage_tried = true; }

void update_service(uint32_t now) {
    if (!U.pending_verify || U.confirmed || U.never_confirm) return;
    if (now < SELF_TEST_MS || !U.storage_tried || !ui_task_ui_ready()) return;
    esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "cannot confirm the firmware: %s", esp_err_to_name(err));
        return;
    }
    U.confirmed = true;
    ESP_LOGI(TAG, "firmware %s confirmed", esp_app_get_description()->version);
    if (U.card_check_waiting) {
        U.card_check_waiting = false;
        update_check_card();
    }
}

static void toast(const char *ru, const char *en) { core_event_post_text(EV_TOAST, 0, app_tr(ru, en)); }

static void rename_file(const char *suffix) {
    char to[sizeof(APP_UPDATE_FILE) + 8];
    snprintf(to, sizeof to, "%s%s", APP_UPDATE_FILE, suffix);
    remove(to);
    if (rename(APP_UPDATE_FILE, to) != 0) remove(APP_UPDATE_FILE);
    storage_note_write();
}

static bool file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

void update_check_card(void) {
    struct stat st;
    if (stat(APP_UPDATE_FILE, &st) != 0) return;
    if (U.pending_verify && !U.confirmed) {
        U.card_check_waiting = true;  // esp_ota_begin() refuses while this image is unconfirmed
        return;
    }
    const esp_app_desc_t *run = esp_app_get_description();
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    uint8_t *buf = heap_caps_malloc(CARD_BUF, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    FILE *f = buf ? fopen(APP_UPDATE_FILE, "rb") : NULL;
    if (!f) {
        heap_caps_free(buf);
        return;
    }
    size_t head = fread(buf, 1, APP_IMG_HEAD_LEN, f);
    const app_image_expect_t expect = {
        .chip_id = (uint16_t)CONFIG_IDF_FIRMWARE_CHIP_ID,
        .project_name = run->project_name,
        .board_tag = app_board()->fw_tag,
    };
    char version[APP_DESC_TEXT_LEN + 1];
    app_img_result_t chk = app_image_check(buf, head, &expect, version, sizeof version);
    const char *bad = NULL;
    if (chk != APP_IMG_OK) {
        bad = app_image_result_text(chk);
    } else if (!part) {
        bad = "no OTA partition";
    } else if ((uint64_t)st.st_size > part->size) {
        bad = "the image is larger than the update partition";
    }
    if (bad) {
        fclose(f);
        heap_caps_free(buf);
        ESP_LOGW(TAG, "%s refused: %s", APP_UPDATE_FILE, bad);
        toast("Файл обновления не подходит", "The update file does not fit this player");
        rename_file(".bad");
        return;
    }
    // The same build again (the file was copied back): nothing to install.
    const uint8_t *sha = buf + APP_IMG_DESC_OFFSET + offsetof(esp_app_desc_t, app_elf_sha256);
    if (strcmp(version, run->version) == 0 && memcmp(sha, run->app_elf_sha256, sizeof run->app_elf_sha256) == 0) {
        fclose(f);
        heap_caps_free(buf);
        ESP_LOGI(TAG, "%s is the running firmware", APP_UPDATE_FILE);
        rename_file(".done");
        return;
    }

    ESP_LOGI(TAG, "installing %s from the card (%ld bytes) into %s", version, (long)st.st_size, part->label);
    player_t *p = app_player();
    if (p) {
        player_cmd_stop(p);
        audio_task_kick();
    }
    scan_cancel_and_wait(10000);
    toast("Обновление прошивки…", "Updating the firmware…");

    esp_ota_handle_t h = 0;
    esp_err_t err = esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &h);
    size_t done = 0;
    unsigned next_pct = 10;
    if (err == ESP_OK) err = esp_ota_write(h, buf, head);
    done = head;
    while (err == ESP_OK && done < (size_t)st.st_size) {
        size_t n = fread(buf, 1, CARD_BUF, f);
        if (n == 0) {
            err = ESP_ERR_INVALID_SIZE;
            break;
        }
        err = esp_ota_write(h, buf, n);
        done += n;
        unsigned pct = (unsigned)((uint64_t)done * 100u / (uint64_t)st.st_size);
        if (pct >= next_pct && pct < 100) {
            char msg[48];
            snprintf(msg, sizeof msg, app_tr("Обновление %u %%", "Updating %u %%"), pct);
            core_event_post_text(EV_TOAST, 0, msg);
            next_pct = pct / 10u * 10u + 10u;
        }
    }
    fclose(f);
    heap_caps_free(buf);
    if (err == ESP_OK) {
        err = esp_ota_end(h);  // verifies the whole image (segments, checksum, SHA-256)
    } else if (h) {
        esp_ota_abort(h);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "card update failed: %s", esp_err_to_name(err));
        toast("Обновление не удалось", "The update failed");
        if (err == ESP_ERR_OTA_VALIDATE_FAILED || err == ESP_ERR_INVALID_SIZE) rename_file(".bad");
        return;
    }
    // Never boot into it unless the file is gone: a file that stays would loop the update.
    rename_file(".done");
    if (file_exists(APP_UPDATE_FILE)) {
        ESP_LOGE(TAG, "cannot rename or remove %s: update not activated", APP_UPDATE_FILE);
        toast("Не удалось переименовать файл обновления", "Cannot rename the update file");
        return;
    }
    err = esp_ota_set_boot_partition(part);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_set_boot_partition: %s", esp_err_to_name(err));
        toast("Обновление не удалось", "The update failed");
        return;
    }
    ESP_LOGI(TAG, "firmware %s installed, restarting", version);
    toast("Прошивка обновлена, перезапуск", "Firmware updated, restarting");
    vTaskDelay(pdMS_TO_TICKS(1500));
    app_reboot();
}
