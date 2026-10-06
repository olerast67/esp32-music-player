// SPDX-License-Identifier: Apache-2.0
// microSD card: mount (Lite: SD over SPI on the board's SPI host; Pro: SDMMC 4-bit, 1-bit
// until the flash-voltage eFuse is burned), presence by polling, FAT32 formatting, cached
// free space, and the hand-over to the USB card reader on Pro.
//
// All transitions run on the service task (app.c), so the session (library + player) is
// created and destroyed in one place; format requests from the UI task wait for it.
//
// Presence: the board has no card-detect switch. While no card is mounted a mount is tried
// every 2 s. A mounted card is checked every 2 s (and at once after a read error) with a
// stat() of the state folder: with disk_status_check_enable FatFs asks the card (CMD13)
// before every access, so a missing card gives ENODEV/EIO instead of stale data. A mount
// that finds a card without a usable FAT file system reports "card error" (EV_STORAGE b=1),
// which lets the UI offer formatting; such a card is retried every 5 s.
#include <errno.h>
#include <string.h>
#include <sys/stat.h>

#include "app_priv.h"
#include "core/base.h"
#include "core/events.h"
#include "driver/sdmmc_host.h"
#include "driver/sdspi_host.h"
#include "driver/spi_common.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "ff.h"  // before diskio_sdmmc.h (BYTE)
#include "diskio_sdmmc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "sdmmc_cmd.h"

static const char *TAG = "storage";

#define ST_RETRY_ABSENT_MS 2000u
#define ST_RETRY_FAILED_MS 5000u
#define ST_PROBE_MS 2000u
#define ST_INFO_MS 30000u
#define ST_INFO_AFTER_WRITE_MS 3000u
#define ST_ALLOC_UNIT (32u * 1024u)
// Files open at the same time: the library keeps 3 db files open and a scan up to 3 more (2
// writers and a tag read), the readahead 2 tracks (current and gapless next), the cover task
// 1 (a JPEG or a cache file), plus state, settings and playlist saves, CUE sheet, scrobble
// log, Bluetooth device list and web transfers: 12 is the busy case, 20 leaves room. Each
// slot is a FIL with its 4 KiB sector buffer, in PSRAM (CONFIG_FATFS_ALLOC_PREFER_EXTRAM).
#define ST_MAX_FILES 20
#define ST_FORMAT_WAIT_MS (15u * 60u * 1000u)
#define ST_LIBRARY_CLOSE_WAIT_MS 30000u

static struct {
    const board_config_t *b;
    bool sdmmc_4bit;
    bool spi_bus_ready;
    SemaphoreHandle_t lock;   // card handle and mount state
    storage_state_t state;
    sdmmc_card_t *card;
    uint32_t next_try_ms, next_probe_ms, next_info_ms;
    volatile bool io_error;
    volatile bool write_seen;
    bool first_done;
    // format request from another task
    volatile bool format_req;
    int format_result;
    SemaphoreHandle_t format_done;
    // cached status
    portMUX_TYPE mux;
    storage_status_t cache;
    volatile bool powered_down;  // storage_power_down(): no more mounts until the reset
    bool close_wait_logged;
} S = {.mux = portMUX_INITIALIZER_UNLOCKED};

static bool time_reached(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }

static void set_cache(const storage_status_t *st) {
    taskENTER_CRITICAL(&S.mux);
    S.cache = *st;
    taskEXIT_CRITICAL(&S.mux);
}

static void post_storage(int32_t mounted, int32_t failed) { core_event_post_simple(EV_STORAGE, mounted, failed); }

// ------------------------------------------------------------------ mounting ----

static esp_vfs_fat_mount_config_t mount_config(bool format_if_failed) {
    esp_vfs_fat_mount_config_t mc = {
        .format_if_mount_failed = format_if_failed,
        .max_files = ST_MAX_FILES,
        .allocation_unit_size = ST_ALLOC_UNIT,
        .disk_status_check_enable = true,  // fail fast (ENODEV) once the card is pulled
        .use_one_fat = false,
    };
    return mc;
}

static size_t dma_chunk_blocks(void) {
    size_t blocks = (size_t)CONFIG_PLAYER_SD_DMA_CHUNK_KB * 1024u / 512u;
    return blocks ? blocks : 1;
}

// Board tables number the SPI hosts like the hardware (2 = SPI2/HSPI, 3 = SPI3/VSPI).
static bool map_spi_host(int8_t id, spi_host_device_t *out) {
    if (id == 2) {
        *out = SPI2_HOST;
    } else if (id == 3) {
        *out = SPI3_HOST;
    } else {
        return false;
    }
    return true;
}

static esp_err_t spi_bus_up(spi_host_device_t host) {
    if (S.spi_bus_ready) return ESP_OK;
    spi_bus_config_t bus = {
        .mosi_io_num = S.b->sd.mosi,
        .miso_io_num = S.b->sd.miso,
        .sclk_io_num = S.b->sd.sclk,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4096,
    };
    esp_err_t err = spi_bus_initialize(host, &bus, SPI_DMA_CH_AUTO);
    if (err == ESP_ERR_INVALID_STATE) err = ESP_OK;  // already initialized by someone else
    if (err == ESP_OK) S.spi_bus_ready = true;
    return err;
}

// Returns ESP_OK (mounted), ESP_FAIL (card answers, no usable file system) or another
// error (no card / card does not answer).
static esp_err_t mount_card(bool format_if_failed) {
    esp_vfs_fat_mount_config_t mc = mount_config(format_if_failed);
    sdmmc_card_t *card = NULL;
    esp_err_t err;
    if (S.b->sd.mode == BOARD_SD_SPI) {
        spi_host_device_t spi;
        if (!map_spi_host(S.b->sd.spi_host, &spi)) {
            ESP_LOGE(TAG, "board has no usable SD SPI host (%d)", S.b->sd.spi_host);
            return ESP_ERR_INVALID_ARG;
        }
        err = spi_bus_up(spi);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "SPI%d bus: %s", S.b->sd.spi_host, esp_err_to_name(err));
            return err;
        }
        sdmmc_host_t host = SDSPI_HOST_DEFAULT();
        host.slot = spi;
        host.max_freq_khz = S.b->sd.freq_khz ? (int)S.b->sd.freq_khz : SDMMC_FREQ_DEFAULT;
        host.unaligned_multi_block_rw_max_chunk_size = dma_chunk_blocks();
        sdspi_device_config_t dev = SDSPI_DEVICE_CONFIG_DEFAULT();
        dev.host_id = spi;
        dev.gpio_cs = (gpio_num_t)S.b->sd.cs;
        err = esp_vfs_fat_sdspi_mount(APP_MOUNT, &host, &dev, &mc, &card);
    } else {
        sdmmc_host_t host = SDMMC_HOST_DEFAULT();
        host.max_freq_khz = S.b->sd.freq_khz ? (int)S.b->sd.freq_khz : SDMMC_FREQ_DEFAULT;
        host.unaligned_multi_block_rw_max_chunk_size = dma_chunk_blocks();
        sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
        // Slot 1 of the classic ESP32 uses fixed IO_MUX pins; set them anyway for clarity.
        slot.clk = (gpio_num_t)S.b->sd.clk;
        slot.cmd = (gpio_num_t)S.b->sd.cmd;
        slot.d0 = (gpio_num_t)S.b->sd.d0;
        slot.d1 = (gpio_num_t)S.b->sd.d1;
        slot.d2 = (gpio_num_t)S.b->sd.d2;
        slot.d3 = (gpio_num_t)S.b->sd.d3;
        slot.width = S.sdmmc_4bit ? 4 : 1;
        slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;  // backup for the board's external pull-ups
        err = esp_vfs_fat_sdmmc_mount(APP_MOUNT, &host, &slot, &mc, &card);
    }
    if (err == ESP_OK) S.card = card;
    return err;
}

static void unmount_card(void) {
    if (!S.card) return;
    esp_err_t err = esp_vfs_fat_sdcard_unmount(APP_MOUNT, S.card);
    if (err != ESP_OK) ESP_LOGW(TAG, "unmount: %s", esp_err_to_name(err));
    S.card = NULL;
}

// Free space and file system type (may read the FAT: seconds on a big card without FSINFO).
static void refresh_info(void) {
    storage_status_t st;
    memset(&st, 0, sizeof st);
    if (S.state == STORAGE_MOUNTED && S.card) {
        BYTE pdrv = ff_diskio_get_pdrv_card(S.card);
        char drv[3] = {(char)('0' + pdrv), ':', 0};
        DWORD free_clusters = 0;
        FATFS *fs = NULL;
        if (pdrv != 0xFF && f_getfree(drv, &free_clusters, &fs) == FR_OK && fs) {
#if FF_MAX_SS != FF_MIN_SS
            uint64_t ss = fs->ssize;
#else
            uint64_t ss = FF_MAX_SS;
#endif
            uint64_t cluster = (uint64_t)fs->csize * ss;
            st.mounted = true;
            st.total_bytes = (uint64_t)(fs->n_fatent - 2) * cluster;
            st.free_bytes = (uint64_t)free_clusters * cluster;
            const char *type = fs->fs_type == FS_FAT32 ? "FAT32" : fs->fs_type == FS_FAT16 ? "FAT16" : "FAT12";
            core_strlcpy(st.fs_type, type, sizeof st.fs_type);
        } else {
            st.mounted = true;  // mounted but the query failed: keep the flag right
        }
    }
    set_cache(&st);
}

// Card went away (or is handed over): drop the session, then unmount.
static void detach(bool card_present, bool post) {
    // A vanished card: fail pending reads at once so the audio loop lets go quickly. A card
    // that stays (USB hand-over) keeps its streams until the session saved the player state;
    // app_on_storage_detach() aborts them after that.
    if (!card_present) readahead_abort_all();
    app_on_storage_detach(card_present);
    unmount_card();
    S.state = STORAGE_ABSENT;
    storage_status_t st;
    memset(&st, 0, sizeof st);
    set_cache(&st);
    if (post) post_storage(0, 0);
}

static void attached(uint32_t now) {
    S.state = STORAGE_MOUNTED;
    S.next_probe_ms = now + ST_PROBE_MS;
    readahead_resume();
    ESP_LOGI(TAG, "card mounted: %s, %u MHz, %s", S.card ? S.card->cid.name : "?",
             S.card ? (unsigned)(S.card->real_freq_khz / 1000) : 0u,
             S.b->sd.mode == BOARD_SD_SPI ? "SPI" : (S.sdmmc_4bit ? "SDMMC 4-bit" : "SDMMC 1-bit"));
    refresh_info();
    S.next_info_ms = now + ST_INFO_MS;
    app_on_storage_attached();
    post_storage(1, 0);
}

// The drivers log an error for every failed mount; retries every 2 s without a card would
// flood the console, so only the first attempt of a series is logged by them.
static void quiet_drivers(bool quiet) {
    static const char *const tags[] = {"vfs_fat_sdmmc", "sdmmc_init", "sdmmc_common", "sdmmc_sd",
                                       "sdmmc_cmd",     "sdmmc_req",  "sdspi_host",   "sdmmc_periph"};
    for (size_t i = 0; i < CORE_ARRAY_SIZE(tags); i++) esp_log_level_set(tags[i], quiet ? ESP_LOG_NONE : ESP_LOG_WARN);
}

static void try_mount(uint32_t now) {
    storage_state_t before = S.state;
    bool quiet = S.first_done;
    if (quiet) quiet_drivers(true);
    esp_err_t err = mount_card(false);
    if (quiet) quiet_drivers(false);
    if (err == ESP_OK) {
        attached(now);
        return;
    }
    if (err == ESP_FAIL) {
        // The card answered but f_mount failed: no or damaged FAT file system.
        S.state = STORAGE_FAILED;
        S.next_try_ms = now + ST_RETRY_FAILED_MS;
        if (before != STORAGE_FAILED || !S.first_done) {
            ESP_LOGW(TAG, "card without a usable FAT file system");
            post_storage(0, 1);
        }
    } else {
        S.state = STORAGE_ABSENT;
        S.next_try_ms = now + ST_RETRY_ABSENT_MS;
        if (before != STORAGE_ABSENT || !S.first_done) {
            ESP_LOGI(TAG, "no card (%s)", esp_err_to_name(err));
            post_storage(0, 0);
        }
    }
}

static bool card_still_there(void) {
    struct stat st;
    if (stat(APP_STATE_DIR, &st) == 0) return true;
    int e = errno;
    if (e == ENOENT || e == ENOTDIR) {
        mkdir(APP_STATE_DIR, 0775);  // deleted on a PC: the card itself is fine
        return true;
    }
    ESP_LOGW(TAG, "card check failed (errno %d)", e);
    return !(e == ENODEV || e == EIO || e == ENXIO || e == EBADF);
}

// A scan that did not stop at the session teardown closes its library when it returns
// (scan_adopt_library): wait for that before the file system changes under it.
static void wait_library_closed(uint32_t timeout_ms) {
    for (uint32_t t = 0; scan_close_pending() && t < timeout_ms; t += 100) vTaskDelay(pdMS_TO_TICKS(100));
    if (scan_close_pending()) ESP_LOGE(TAG, "the scan of the old session still holds its library");
}

static int do_format(void) {
    uint32_t now = app_now_ms();
    ESP_LOGW(TAG, "formatting the card (FAT32, 32 KiB clusters)");
    esp_err_t err;
    if (S.state == STORAGE_MOUNTED && S.card) {
        app_on_storage_detach(true);  // saves the state, then aborts the readahead streams
        wait_library_closed(ST_LIBRARY_CLOSE_WAIT_MS);
        esp_vfs_fat_mount_config_t mc = mount_config(false);
        err = esp_vfs_fat_sdcard_format_cfg(APP_MOUNT, S.card, &mc);
        uint64_t total = 0, free_b = 0;
        if (esp_vfs_fat_info(APP_MOUNT, &total, &free_b) == ESP_ERR_INVALID_STATE) {
            // The driver could not mount the new file system and released the card itself.
            S.card = NULL;
            S.state = STORAGE_ABSENT;
            if (err == ESP_OK) err = ESP_FAIL;
        } else if (err != ESP_OK) {
            unmount_card();
            S.state = STORAGE_ABSENT;
        }
    } else if (S.state != STORAGE_USB) {
        // No usable file system (or no card): a mount with format_if_mount_failed partitions
        // and formats the card when it answers.
        err = mount_card(true);
    } else {
        err = ESP_ERR_INVALID_STATE;
    }
    if (err == ESP_OK && S.card) {
        ESP_LOGI(TAG, "format done");
        attached(now);
        return CORE_OK;
    }
    ESP_LOGE(TAG, "format failed: %s", esp_err_to_name(err));
    if (S.state != STORAGE_USB) {
        S.state = STORAGE_ABSENT;
        S.next_try_ms = now;  // look at the card again right away
    }
    post_storage(0, 1);
    return CORE_EIO;
}

// ------------------------------------------------------------------ public ----

void storage_init(const board_config_t *board, bool sdmmc_4bit) {
    S.b = board;
    S.sdmmc_4bit = sdmmc_4bit;
    S.lock = xSemaphoreCreateMutex();
    S.format_done = xSemaphoreCreateBinary();
    S.state = STORAGE_ABSENT;
    S.next_try_ms = 0;
}

void storage_service(uint32_t now) {
    if (!S.b || !S.lock || S.powered_down) return;
    xSemaphoreTake(S.lock, portMAX_DELAY);
    if (S.powered_down) {
        xSemaphoreGive(S.lock);
        return;
    }
    if (S.format_req) {
        S.format_req = false;
        S.format_result = do_format();
        xSemaphoreGive(S.format_done);
    }
    switch (S.state) {
    case STORAGE_ABSENT:
    case STORAGE_FAILED:
        if (scan_close_pending()) {
            // The scan of the old session still holds its library and closes it when it
            // stops: its file handles must not meet the files of a new mount.
            if (!S.close_wait_logged) ESP_LOGW(TAG, "no mount until the old library is closed");
            S.close_wait_logged = true;
            break;
        }
        S.close_wait_logged = false;
        if (!S.first_done || time_reached(now, S.next_try_ms)) {
            try_mount(now);
            if (!S.first_done) {
                S.first_done = true;
                update_note_storage_tried();
            }
        }
        break;
    case STORAGE_MOUNTED:
        if (S.io_error || time_reached(now, S.next_probe_ms)) {
            S.io_error = false;
            S.next_probe_ms = now + ST_PROBE_MS;
            if (!card_still_there()) {
                ESP_LOGW(TAG, "card removed");
                detach(false, true);
                S.next_try_ms = now + 500;
                break;
            }
        }
        if (S.write_seen) {
            // Something was written: refresh the free space soon (writes come in bursts).
            S.write_seen = false;
            uint32_t soon = now + ST_INFO_AFTER_WRITE_MS;
            if ((int32_t)(S.next_info_ms - soon) > 0) S.next_info_ms = soon;
        }
        if (time_reached(now, S.next_info_ms)) {
            refresh_info();
            S.next_info_ms = now + ST_INFO_MS;
        }
        break;
    case STORAGE_USB:
        break;
    }
    xSemaphoreGive(S.lock);
}

void storage_power_down(uint32_t timeout_ms) {
    if (!S.lock) return;
    // Nothing may read the card any more: pending and later reads fail at once, and a read in
    // flight ends before FatFs goes away under it.
    readahead_abort_all();
    if (!readahead_wait_quiet(timeout_ms)) {
        ESP_LOGW(TAG, "a card read is still running: powering down without unmounting");
        S.powered_down = true;
        return;
    }
    if (xSemaphoreTake(S.lock, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        ESP_LOGW(TAG, "card busy: powering down without unmounting");
        S.powered_down = true;
        return;
    }
    S.powered_down = true;
    if (S.state == STORAGE_MOUNTED || S.card) {
        // The session state and the settings were saved before; this flushes FatFs and stops
        // the SD host, so the card can lose its supply in a quiet state.
        unmount_card();
        ESP_LOGI(TAG, "card unmounted for power off");
    }
    if (S.state != STORAGE_USB) S.state = STORAGE_ABSENT;
    xSemaphoreGive(S.lock);
}

storage_state_t storage_state(void) { return S.state; }

bool storage_available(void) { return S.state == STORAGE_MOUNTED && !S.io_error; }

void storage_status(storage_status_t *out) {
    if (!out) return;
    taskENTER_CRITICAL(&S.mux);
    *out = S.cache;
    taskEXIT_CRITICAL(&S.mux);
}

void storage_note_write(void) { S.write_seen = true; }

void storage_report_io_error(void) {
    if (S.state != STORAGE_MOUNTED) return;
    S.io_error = true;
    app_svc_kick();
}

int storage_format(void) {
    if (!S.lock) return CORE_EINVAL;
    xSemaphoreTake(S.format_done, 0);
    // The format drops the session first; its UI barrier must not wait for this task.
    bool ui = ui_task_is_current();
    if (ui) ui_task_park(true);
    S.format_req = true;
    app_svc_kick();
    bool done = xSemaphoreTake(S.format_done, pdMS_TO_TICKS(ST_FORMAT_WAIT_MS)) == pdTRUE;
    if (ui) ui_task_park(false);
    if (!done) {
        ESP_LOGE(TAG, "format did not finish");
        return CORE_EIO;
    }
    return S.format_result;
}

int storage_set_usb(bool usb) {
    if (!S.lock || !board_io_has_card_mux()) return CORE_EUNSUPPORTED;
    xSemaphoreTake(S.lock, portMAX_DELAY);
    int rc = CORE_OK;
    if (usb && S.state != STORAGE_USB) {
        if (S.state == STORAGE_MOUNTED) detach(true, false);
        board_io_card_to_usb(true);
        S.state = STORAGE_USB;
        ESP_LOGI(TAG, "card handed to the USB card reader");
        core_event_post_simple(EV_USB, 1, 0);
    } else if (!usb && S.state == STORAGE_USB) {
        board_io_card_to_usb(false);
        S.state = STORAGE_ABSENT;
        S.next_try_ms = app_now_ms() + 500;  // let the card settle after the switch
        ESP_LOGI(TAG, "card back from the USB card reader");
        core_event_post_simple(EV_USB, 0, 0);
    }
    xSemaphoreGive(S.lock);
    return rc;
}
