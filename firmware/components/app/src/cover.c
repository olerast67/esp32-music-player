// SPDX-License-Identifier: Apache-2.0
// Album art for Now Playing (ui_model.h load_cover): the embedded picture of the track (FLAC
// PICTURE, ID3 APIC, MP4 covr: offset and size come from the tag parser), else cover.jpg /
// folder.jpg / front.jpg / albumart.jpg next to the file. Baseline JPEG only (PNG and
// progressive JPEG are not supported), decoded by cover_decode.c at a reduced scale.
//
// cover_load() never blocks: it copies a picture from the RAM cache, or queues the request
// and returns false. The cover task (core 0, priority 2: below the UI and the service task,
// above the scan; PSRAM stack, card I/O only) keeps only the newest request: a newer one
// replaces the queued one and stops a decode that is still running for another track. When a
// request is done the task posts EV_COVER_READY (text = file name of the track, a = 1 decoded,
// 0 no usable picture) and the UI calls load_cover() again, which then hits the RAM cache.
//
// Caches (cover_cache.c): a RAM LRU of COVER_LRU_MAX pictures (about 41 KiB each at 144 px,
// in PSRAM) and one file per picture on the card in APP_STATE_DIR/covers, so a picture is
// decoded once and later sessions read 41 KiB instead of decoding. The cache file is only
// written while the audio buffer is healthy (the scan's rule: wait while music plays and the
// readahead ring is below half full), card reads wait for it a bounded time.
//
// Session: app_on_storage_detach() calls cover_cancel_and_wait() before the unmount (the task
// holds run_lock for every request), and app_on_storage_attached() calls cover_resume().
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "app_logic.h"
#include "app_priv.h"
#include "core/base.h"
#include "core/events.h"
#include "cover_cache.h"
#include "cover_decode.h"
#include "cover_scale.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "hmi.h"

static const char *TAG = "cover";

#define COVER_STACK 8192
#define COVER_PRIO 2
#define COVER_CORE 0
#define COVER_DIR APP_COVER_DIR
#define COVER_RAM_BUDGET (192u * 1024u)       // RAM LRU pixels: 4 covers of 144 px
#define COVER_YIELD_MS 25                      // a tick for scan and IDLE0 at least this often
#define COVER_DECODE_MAX_MS 20000u             // decode time, waits for the audio buffer excluded
#define COVER_READ_WAIT_MAX_MS 2000u           // a card read waits this long for the audio buffer
#define COVER_WRITE_WAIT_MAX_MS 30000u         // the cache write waits this long, then it is skipped
#define COVER_IO_SLICE_MS 50u
#define COVER_INTERNAL_MARGIN (40u * 1024u)    // internal RAM left for others when buffers go there
#define FOLDER_ART_MAX COVER_MAX_JPEG_BYTES

typedef enum {
    JOB_ABORTED = -1,  // cancelled or replaced by a newer request: nothing to report
    JOB_NONE = 0,      // no usable picture (remembered in the RAM cache)
    JOB_DECODED = 1,
    JOB_TRANSIENT,     // card trouble or no memory: a = 0 now, asked again later it is retried
} job_result_t;

static EXT_RAM_BSS_ATTR struct {
    cover_lru_t lru;               // under lock
    cover_req_t pending;           // newest request not started yet (under lock)
    cover_req_t current;           // request of the running job (under lock)
} R;

static struct {
    TaskHandle_t task;
    SemaphoreHandle_t lock;        // R, the flags below and the LRU buffers
    SemaphoreHandle_t run_lock;    // held by the task for a whole job
    uint16_t lru_side;             // side the LRU slots are sized for
    bool pending_valid;
    bool busy;
    bool paused;                   // no session: requests wait for cover_resume()
    volatile bool superseded;      // a newer request for another track: stop the running job
    volatile bool cancel;          // session teardown
    volatile uint32_t gen;         // bumped by every teardown
    // cover task only
    uint32_t job_gen;
    bool transient;                // this job met a card error or a memory shortage
    uint16_t *work;                // decode / cache read target, side * side
    size_t work_bytes;
    int64_t yield_at_us, deadline_us;
} C;

// ------------------------------------------------------------------ helpers ----

static void post_ready(const char *path, bool ok) {
    core_event_t ev;
    memset(&ev, 0, sizeof ev);
    ev.type = EV_COVER_READY;
    ev.a = ok ? 1 : 0;
    const char *base = core_path_basename(path);
    size_t n = strlen(base);
    if (n >= sizeof ev.text) n = app_utf8_complete_len(base, sizeof ev.text - 1);  // whole characters
    memcpy(ev.text, base, n);
    ev.text[n] = '\0';
    core_event_post(&ev);
}

static bool job_cancelled(void) { return C.cancel || C.superseded || C.job_gen != C.gen; }
static bool job_stopped(void) { return job_cancelled() || !storage_available(); }

// Internal RAM when there is plenty of it (faster for the decoder), PSRAM otherwise.
static void *alloc_work(size_t n, uint32_t internal_caps) {
    if (heap_caps_get_largest_free_block(internal_caps) >= n + COVER_INTERNAL_MARGIN) {
        void *p = heap_caps_malloc(n, internal_caps);
        if (p) return p;
    }
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

// Card I/O pacing (cover_io_pace_t and the decoder's before_read): wait while music plays and
// the readahead ring of the current track is below half full. Reads go on after
// COVER_READ_WAIT_MAX_MS; a cache write is given up after COVER_WRITE_WAIT_MAX_MS, so the
// cache is never written while the audio buffer is low.
static bool io_pace(void *user, bool write) {
    (void)user;
    uint32_t waited = 0, limit = write ? COVER_WRITE_WAIT_MAX_MS : COVER_READ_WAIT_MAX_MS;
    while (app_scan_should_wait(g_app_playing, readahead_level_permille())) {
        if (job_stopped()) return false;
        if (waited >= limit) {
            if (write) return false;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(COVER_IO_SLICE_MS));
        waited += COVER_IO_SLICE_MS;
    }
    C.deadline_us += (int64_t)waited * 1000;  // the decode budget counts work, not waits
    return !job_stopped();
}

static bool before_read(void *user) { return io_pace(user, false); }

// After every decoded MCU: stop when asked or out of time; let lower priorities run.
static bool keep_going(void *user) {
    (void)user;
    if (job_stopped()) return false;
    int64_t now = esp_timer_get_time();
    if (now >= C.deadline_us) return false;
    if (now >= C.yield_at_us) {
        vTaskDelay(1);  // scan and IDLE0 (task watchdog) get a tick
        C.yield_at_us = esp_timer_get_time() + COVER_YIELD_MS * 1000;
    }
    return true;
}

// ------------------------------------------------------------------ one source ----

typedef enum { SRC_HIT, SRC_DECODED, SRC_FAILED, SRC_ABORTED } src_result_t;

// The picture at [offset, offset + size) of path: from the card cache, else decoded (and
// written to the cache). The result is in C.work.
static src_result_t try_source(const char *path, uint64_t offset, uint32_t size, int64_t mtime, uint16_t side) {
    char key[COVER_KEY_MAX + 1], file[CORE_PATH_MAX + 8];
    const cover_src_t src = {.path = path, .offset = offset, .size = size, .mtime = mtime, .side = side};
    bool cacheable = cover_src_key(&src, key, sizeof key) && cover_cache_file(COVER_DIR, key, false, file, sizeof file);
    if (cacheable && cover_cache_load(file, key, side, C.work, io_pace, NULL)) return SRC_HIT;
    if (job_stopped()) return SRC_ABORTED;

    FILE *f = fopen(path, "rb");
    if (!f) {
        C.transient = true;  // stat() found it: card error or no free file handle
        return SRC_FAILED;
    }
    setvbuf(f, NULL, _IONBF, 0);  // the decoder reads COVER_IO_BUF at a time
    void *pool = alloc_work(COVER_JPEG_POOL, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    uint8_t *io = alloc_work(COVER_IO_BUF, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);  // no SD bounce buffer
    cover_dec_result_t rc = COVER_DEC_NOMEM;
    cover_dec_info_t info = {0};
    int64_t t0 = esp_timer_get_time();
    if (pool && io) {
        const cover_decode_opts_t opts = {
            .pool = pool,
            .io = io,
            .io_size = COVER_IO_BUF,
            .before_read = before_read,
            .keep_going = keep_going,
            .user = NULL,
        };
        C.deadline_us = t0 + (int64_t)COVER_DECODE_MAX_MS * 1000;
        C.yield_at_us = t0 + COVER_YIELD_MS * 1000;
        power_boost(true);  // DFS would run the decoder at the minimum frequency
        rc = cover_decode_jpeg(f, offset, size, side, C.work, &opts, &info);
        power_boost(false);
    }
    heap_caps_free(io);
    heap_caps_free(pool);
    fclose(f);
    unsigned ms = (unsigned)((esp_timer_get_time() - t0) / 1000);
    if (rc != COVER_DEC_OK) {
        if (rc == COVER_DEC_IO || rc == COVER_DEC_NOMEM) C.transient = true;
        if (rc == COVER_DEC_ABORTED && !job_stopped()) {
            ESP_LOGW(TAG, "%s: stopped after %u ms (%ux%u)", core_path_basename(path), ms, info.width, info.height);
        } else if (rc != COVER_DEC_ABORTED) {
            ESP_LOGI(TAG, "%s: %ux%u, %s", core_path_basename(path), info.width, info.height,
                     cover_dec_result_name(rc));
        }
        return rc == COVER_DEC_ABORTED ? SRC_ABORTED : SRC_FAILED;
    }
    ESP_LOGI(TAG, "%s: %ux%u at 1/%u in %u ms", core_path_basename(path), info.width, info.height,
             1u << (unsigned)info.scale, ms);
    if (cacheable) {
        mkdir(COVER_DIR, 0775);  // made at mount; the user may have deleted it since
        int wrc = cover_cache_store(file, key, side, C.work, io_pace, NULL);
        if (wrc == CORE_OK) {
            storage_note_write();
        } else if (wrc != CORE_EAGAIN) {
            ESP_LOGW(TAG, "cache file not written: %s", core_err_name(wrc));
        }
    }
    return SRC_DECODED;
}

static int64_t file_mtime(const struct stat *st) { return (int64_t)st->st_mtime; }

static job_result_t find_picture(const cover_req_t *r) {
    size_t bytes = (size_t)r->side * r->side * sizeof(uint16_t);
    if (!C.work || C.work_bytes < bytes) {
        heap_caps_free(C.work);
        C.work = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        C.work_bytes = C.work ? bytes : 0;
        if (!C.work) return JOB_TRANSIENT;
    }
    struct stat st;
    // 1. The picture embedded in the track.
    if (r->offset && r->size && stat(r->path, &st) == 0) {
        src_result_t s = try_source(r->path, r->offset, r->size, file_mtime(&st), r->side);
        if (s == SRC_HIT || s == SRC_DECODED) return JOB_DECODED;
        if (s == SRC_ABORTED) return JOB_ABORTED;
    }
    // 2. A picture file in the track's folder (FAT names are case-insensitive: Cover.JPG).
    static const char *const names[] = {"cover.jpg", "folder.jpg", "front.jpg", "albumart.jpg"};
    char dir[CORE_PATH_MAX], path[CORE_PATH_MAX];
    core_path_dirname(r->path, dir, sizeof dir);
    for (size_t i = 0; i < CORE_ARRAY_SIZE(names); i++) {
        if (job_stopped()) return JOB_ABORTED;
        if (core_path_join(path, sizeof path, dir, names[i]) != CORE_OK) continue;
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > (off_t)FOLDER_ART_MAX)
            continue;
        src_result_t s = try_source(path, 0, (uint32_t)st.st_size, file_mtime(&st), r->side);
        if (s == SRC_HIT || s == SRC_DECODED) return JOB_DECODED;
        if (s == SRC_ABORTED) return JOB_ABORTED;
    }
    return JOB_NONE;
}

static job_result_t run_job(const cover_req_t *r) {
    C.transient = false;
    job_result_t res = job_cancelled() ? JOB_ABORTED : find_picture(r);
    if (job_cancelled()) return JOB_ABORTED;
    // Stopped by the card (gone or failing) or short of a resource: not "no picture".
    if (res == JOB_ABORTED || (res == JOB_NONE && (C.transient || !storage_available()))) return JOB_TRANSIENT;
    return res;
}

// Under C.lock: size the LRU slots for side (frees the buffers of another size).
static void lru_prepare(uint16_t side) {
    if (C.lru_side == side) return;
    for (uint32_t i = 0; i < COVER_LRU_MAX; i++) heap_caps_free(cover_lru_take_buffer(&R.lru, i));
    cover_lru_init(&R.lru, cover_lru_cap_for(side, COVER_RAM_BUDGET));
    C.lru_side = side;
}

static void cover_task(void *arg) {
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        for (;;) {
            xSemaphoreTake(C.lock, portMAX_DELAY);
            if (!C.pending_valid || C.paused) {
                xSemaphoreGive(C.lock);
                break;
            }
            R.current = R.pending;
            C.pending_valid = false;
            C.busy = true;
            C.superseded = false;
            C.job_gen = C.gen;
            xSemaphoreGive(C.lock);

            xSemaphoreTake(C.run_lock, portMAX_DELAY);
            job_result_t res = run_job(&R.current);
            xSemaphoreTake(C.lock, portMAX_DELAY);
            bool valid = C.job_gen == C.gen && !C.cancel;
            if (valid && (res == JOB_DECODED || res == JOB_NONE)) {
                lru_prepare(R.current.side);
                if (res == JOB_DECODED) {
                    cover_lru_put(&R.lru, &R.current, true, &C.work, &C.work_bytes);  // C.work: the slot's old buffer
                } else {
                    cover_lru_put(&R.lru, &R.current, false, NULL, NULL);
                }
            } else if (valid && res == JOB_ABORTED && !C.superseded && !C.pending_valid) {
                // Replaced, and then the UI asked for this track again before the stop was seen.
                R.pending = R.current;
                C.pending_valid = true;
            }
            C.busy = false;
            xSemaphoreGive(C.lock);
            xSemaphoreGive(C.run_lock);
            if (valid && res != JOB_ABORTED) post_ready(R.current.path, res == JOB_DECODED);
        }
    }
}

// ------------------------------------------------------------------ public ----

bool cover_init(void) {
    C.lock = xSemaphoreCreateMutex();
    C.run_lock = xSemaphoreCreateMutex();
    if (!C.lock || !C.run_lock) return false;
    C.paused = true;  // until the first session
    cover_lru_init(&R.lru, 1);
    // Card reads and writes only, never the flash: the stack may live in PSRAM.
    BaseType_t ok = xTaskCreatePinnedToCoreWithCaps(cover_task, "cover", COVER_STACK, NULL, COVER_PRIO, &C.task,
                                                    COVER_CORE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (ok != pdPASS) {
        ok = xTaskCreatePinnedToCore(cover_task, "cover", COVER_STACK, NULL, COVER_PRIO, &C.task, COVER_CORE);
    }
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "cannot start the cover task: no album art");
        C.task = NULL;
        return false;
    }
    return true;
}

bool cover_load(const char *path, uint64_t offset, uint32_t size, uint16_t *out, uint16_t side) {
    if (!path || !*path || !out) return false;
    cover_req_t r;
    if (!C.task || side == 0 || side > COVER_MAX_SIDE || !app_path_below(APP_MOUNT, path) ||
        !cover_req_set(&r, path, offset, size, side)) {
        post_ready(path, false);  // nothing will come: the UI stops waiting
        return false;
    }
    xSemaphoreTake(C.lock, portMAX_DELAY);
    const cover_lru_entry_t *e = C.paused ? NULL : cover_lru_get(&R.lru, &r);
    if (e) {
        bool ok = e->ok;
        if (ok) memcpy(out, e->px, (size_t)side * side * sizeof(uint16_t));
        xSemaphoreGive(C.lock);
        if (!ok) post_ready(path, false);  // known to have no picture
        return ok;
    }
    bool running = C.busy && cover_req_equal(&R.current, &r);
    if (running) {
        C.superseded = false;  // asked for again: it is the newest request
        C.pending_valid = false;
    } else if (!(C.pending_valid && cover_req_equal(&R.pending, &r))) {
        // Only the newest request is kept. Without a card (or during a session change) it
        // waits for cover_resume().
        R.pending = r;
        C.pending_valid = true;
        if (C.busy) C.superseded = true;  // the running decode is for another track
        if (!C.paused) xTaskNotifyGive(C.task);
    }
    xSemaphoreGive(C.lock);
    return false;
}

bool cover_cancel_and_wait(uint32_t timeout_ms) {
    if (!C.lock) return true;
    xSemaphoreTake(C.lock, portMAX_DELAY);
    C.paused = true;
    C.pending_valid = false;
    C.cancel = true;
    C.gen++;
    xSemaphoreGive(C.lock);
    bool quiet = xSemaphoreTake(C.run_lock, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
    if (quiet) xSemaphoreGive(C.run_lock);
    xSemaphoreTake(C.lock, portMAX_DELAY);
    cover_lru_invalidate(&R.lru);  // the next card may have other pictures under the same paths
    xSemaphoreGive(C.lock);
    if (!quiet) ESP_LOGE(TAG, "cover task still busy after %u ms", (unsigned)timeout_ms);
    return quiet;
}

void cover_resume(void) {
    if (!C.lock) return;
    xSemaphoreTake(C.lock, portMAX_DELAY);
    C.paused = false;
    C.cancel = false;
    if (C.pending_valid && C.task) xTaskNotifyGive(C.task);  // asked for while there was no card
    xSemaphoreGive(C.lock);
}
