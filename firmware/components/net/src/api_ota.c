// SPDX-License-Identifier: Apache-2.0
// POST /api/ota: firmware update over Wi-Fi.
//
// The body (raw firmware.bin, Content-Length required) is streamed into the next OTA
// partition; nothing is buffered as a whole. Before the first flash write the image
// header is checked (ESP32 image magic, chip id, application descriptor with the same
// project name and the same board tag "+lite"/"+pro" in the version), so a wrong file is
// refused without touching the flash. Playback stops first: flash writes stall PSRAM
// (see docs/ARCHITECTURE.md). esp_ota_end() verifies the
// whole image, then the boot partition is switched, the answer goes out and the player
// reboots. With CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE the new image boots "pending
// verify" and the bootloader returns to the old one unless the app confirms it.
#include <inttypes.h>
#include <stddef.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "net_priv.h"
#include "sdkconfig.h"

#define OTA_BUF 16384
#define OTA_BUF_MIN 4096
#define OTA_REBOOT_DELAY_MS 1000
// Image header + first segment header + application descriptor.
#define OTA_HEAD_LEN (sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t) + sizeof(esp_app_desc_t))

static bool s_update_done;  // a new image is waiting for the reboot

static bool read_exact(net_req_t *r, char *buf, size_t len) {
    size_t got = 0;
    while (got < len) {
        const int n = net_body_read(r, buf + got, len - got);
        if (n <= 0) return false;
        got += (size_t)n;
    }
    return true;
}

// Board tag of a firmware version: the last dot-separated identifier after '+'
// ("0.1.0+lite" -> "lite", "0.2.0-dev+abc1234.pro" -> "pro", see firmware/CMakeLists.txt).
// Returns false when there is none.
static bool board_tag(const char *version, size_t max, char *out, size_t out_size) {
    size_t n = strnlen(version, max);
    const char *plus = memchr(version, '+', n);
    if (!plus) return false;
    const char *end = version + n;
    const char *tag = plus + 1;
    for (const char *p = plus + 1; p < end; p++)
        if (*p == '.') tag = p + 1;
    size_t len = (size_t)(end - tag);
    if (len == 0 || len >= out_size) return false;
    for (size_t i = 0; i < len; i++) {
        char c = tag[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
    }
    memcpy(out, tag, len);
    out[len] = 0;
    return true;
}

// NULL when the header is acceptable, else a message for the user.
static const char *check_head(const uint8_t *head, esp_app_desc_t *desc) {
    esp_image_header_t h;
    memcpy(&h, head, sizeof h);
    if (h.magic != ESP_IMAGE_HEADER_MAGIC) return "not an ESP32 firmware image";
    if ((uint32_t)h.chip_id != (uint32_t)CONFIG_IDF_FIRMWARE_CHIP_ID) return "the firmware is built for another chip";
    memcpy(desc, head + sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t), sizeof *desc);
    if (desc->magic_word != ESP_APP_DESC_MAGIC_WORD) return "not an application image (bootloader or data file?)";
    const esp_app_desc_t *run = esp_app_get_description();
    if (run && strncmp(desc->project_name, run->project_name, sizeof desc->project_name) != 0)
        return "this firmware belongs to another project";
    // Lite and Pro images share the project name: the board tag in the version tells them
    // apart. A running firmware without a tag (built before tags existed) accepts any image.
    char run_tag[16], new_tag[16];
    if (run && board_tag(run->version, sizeof run->version, run_tag, sizeof run_tag) &&
        (!board_tag(desc->version, sizeof desc->version, new_tag, sizeof new_tag) || strcmp(run_tag, new_tag) != 0))
        return "this firmware is built for another board";
    return NULL;
}

esp_err_t api_ota_post(net_req_t *r) {
    if (s_update_done) return net_send_error(r, 409, "an update is already installed, the player is restarting");
    if (!net_body_has_length(r)) return net_send_error(r, 411, "Content-Length is required");
    const size_t total = r->req->content_len;
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    if (!part) return net_send_error(r, 500, "no OTA partition in the partition table");
    if (total < OTA_HEAD_LEN) return net_send_error(r, 400, "not an ESP32 firmware image");
    if (total > part->size) return net_send_error(r, 413, "the image is larger than the update partition");

    size_t cap = 0;
    char *buf = net_alloc_io_buffer(OTA_BUF, OTA_BUF_MIN, &cap);
    if (!buf) return net_send_err_code(r, CORE_ENOMEM, "update");
    if (!read_exact(r, buf, OTA_HEAD_LEN)) {
        heap_caps_free(buf);
        return ESP_FAIL;
    }
    esp_app_desc_t desc;
    const char *bad = check_head((const uint8_t *)buf, &desc);
    if (bad) {
        heap_caps_free(buf);
        ESP_LOGW(NET_TAG, "OTA refused: %s", bad);
        return net_send_error(r, 400, bad);
    }
    char version[sizeof desc.version + 1];
    memcpy(version, desc.version, sizeof desc.version);
    version[sizeof desc.version] = 0;
    ESP_LOGI(NET_TAG, "OTA: %u bytes, version %s -> %s", (unsigned)total, version, part->label);

    player_t *p = r->cfg->player ? r->cfg->player() : NULL;
    if (p) player_cmd_stop(p);

    esp_ota_handle_t h = 0;
    esp_err_t e = esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &h);  // erases sector by sector while writing
    if (e != ESP_OK) {
        heap_caps_free(buf);
        ESP_LOGE(NET_TAG, "esp_ota_begin: %s", esp_err_to_name(e));
        if (e == ESP_ERR_OTA_ROLLBACK_INVALID_STATE)
            return net_send_error(r, 409, "the running firmware is not confirmed yet: restart the player first");
        return net_send_error(r, 500, "cannot start the update");
    }
    const int64_t t0 = esp_timer_get_time();
    size_t done = OTA_HEAD_LEN;
    e = esp_ota_write(h, buf, OTA_HEAD_LEN);
    unsigned next_log = 10;
    while (e == ESP_OK && done < total) {
        const size_t want = total - done < cap ? total - done : cap;
        const int n = net_body_read(r, buf, want);
        if (n <= 0) {
            ESP_LOGW(NET_TAG, "OTA: client stopped at %u of %u bytes", (unsigned)done, (unsigned)total);
            esp_ota_abort(h);
            heap_caps_free(buf);
            return ESP_FAIL;
        }
        e = esp_ota_write(h, buf, (size_t)n);
        done += (size_t)n;
        const unsigned pct = (unsigned)((uint64_t)done * 100u / total);
        if (pct >= next_log) {
            ESP_LOGI(NET_TAG, "OTA: %u %%", pct);
            next_log = pct / 10u * 10u + 10u;
        }
    }
    heap_caps_free(buf);
    if (e != ESP_OK) {
        ESP_LOGE(NET_TAG, "esp_ota_write: %s", esp_err_to_name(e));
        esp_ota_abort(h);
        return net_send_error(r, e == ESP_ERR_OTA_VALIDATE_FAILED ? 400 : 500,
                              e == ESP_ERR_OTA_VALIDATE_FAILED ? "the image is invalid" : "flash write failed");
    }
    e = esp_ota_end(h);  // verifies segments, checksum and hash
    if (e != ESP_OK) {
        ESP_LOGE(NET_TAG, "esp_ota_end: %s", esp_err_to_name(e));
        return net_send_error(r, e == ESP_ERR_OTA_VALIDATE_FAILED ? 400 : 500,
                              e == ESP_ERR_OTA_VALIDATE_FAILED ? "the image is corrupted (verification failed)"
                                                                : "the update could not be finished");
    }
    e = esp_ota_set_boot_partition(part);
    if (e != ESP_OK) {
        ESP_LOGE(NET_TAG, "esp_ota_set_boot_partition: %s", esp_err_to_name(e));
        return net_send_error(r, 500, "cannot switch to the new firmware");
    }
    s_update_done = true;
    const uint32_t ms = (uint32_t)((esp_timer_get_time() - t0) / 1000);
    ESP_LOGI(NET_TAG, "OTA: %s written in %u ms, rebooting", version, (unsigned)ms);

    jw_t *w = net_json_begin(r, 200);
    jw_obj_begin(w);
    jw_kv_bool(w, "ok", true);
    jw_kv_str(w, "version", version);
    jw_obj_end(w);
    const esp_err_t res = net_json_end(r);
    net_schedule_reboot(OTA_REBOOT_DELAY_MS);
    return res;
}
