// SPDX-License-Identifier: Apache-2.0
// Readahead streams for the player (player_config_t.open_stream): one reader task (core 0,
// priority 15) fills a PSRAM ring per open stream from the card, the decoder in the audio
// task reads from the ring and never waits for the card unless the ring ran dry.
//
// - At most two streams use rings (current track + the gapless next one). Rings are
//   allocated once at start-up (CONFIG_PLAYER_READAHEAD_KB each, halved until they fit), so
//   opening a track allocates nothing. A third stream, or one opened when the rings could
//   not be allocated, falls back to a plain buffered file stream.
// - The card is read in chunks of CONFIG_PLAYER_SD_DMA_CHUNK_KB into an internal DMA-capable
//   bounce buffer, then copied to PSRAM (the classic ESP32 cannot DMA into PSRAM). Reads end
//   on chunk boundaries, so they stay sector and 32 KB cluster aligned and FatFs passes them
//   to the card driver as multi-block transfers without extra copies.
// - A new stream is prefetched only 256 KiB ahead until the decoder has read that much, so
//   tag reads and probes cost little card time; then the whole ring is used.
// - The stream that is least full is served first; the oldest open stream counts as the
//   current track for readahead_level_permille() (library scan pacing, CPU boost).
// - Seeks inside the buffered window (plus 64 KiB behind the read position) are free;
//   others drop the ring and restart the reader at the new offset. A read still in flight
//   for the old position is discarded (generation counter).
// - A decoder waits at most RA_READ_TIMEOUT_MS for data, then gets CORE_EIO. Card errors are
//   sticky per stream until a seek, and reported to storage.c, which checks the card.
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "app_logic.h"
#include "app_priv.h"
#include "core/base.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "ra_ring.h"
#include "sdkconfig.h"

static const char *TAG = "readahead";

#define RA_STREAMS 2
#define RA_TASK_STACK 5120
#define RA_TASK_PRIO 15
#define RA_TASK_CORE 0
#define RA_CHUNK_MAX ((size_t)CONFIG_PLAYER_SD_DMA_CHUNK_KB * 1024u)
#define RA_CHUNK_MIN 4096u
#define RA_RING_MIN (128u * 1024u)
#define RA_BACK_KEEP (64u * 1024u)
#define RA_READ_TIMEOUT_MS 4000u
#define RA_WAIT_SLICE_MS 100u
#define RA_IDLE_POLL_MS 500u
#define RA_CLOSE_WAIT_MS 5000u
#define RA_FALLBACK_BUF 16384u
#define RA_RAMP_BYTES (256u * 1024u)

typedef struct {
    bool used;          // handed out to a stream
    bool closing;       // close() waits for the reader
    bool busy;          // the reader is inside read() for this slot
    bool waiting;       // the consumer sleeps on `data`
    bool eof;           // the whole file is in (or went through) the ring
    int err;            // sticky read error (CORE_EIO), cleared by a seek
    int fd;
    int64_t size;
    int64_t file_pos;   // where the fd is positioned (reader only)
    uint64_t consumed;  // bytes handed to the decoder (ramp-up of the prefetch)
    uint32_t gen;       // bumped when the ring is reset
    uint32_t seq;       // open order: the smallest open seq is the current track
    ra_ring_t ring;
    SemaphoreHandle_t data;    // reader -> consumer: data, EOF or error arrived
    SemaphoreHandle_t closed;  // reader -> close(): the slot is no longer busy
    char name[48];      // file name for the log
} ra_slot_t;

static struct {
    bool inited;
    SemaphoreHandle_t lock;
    TaskHandle_t task;
    volatile bool reader_idle;
    volatile bool aborted;
    uint8_t *bounce;
    size_t chunk;
    size_t ring_cap;
    uint8_t *ring_mem[RA_STREAMS];
    ra_slot_t slot[RA_STREAMS];
    uint32_t seq;
    readahead_stats_t st;
} R;

static void kick_reader(void) {
    if (R.task && R.reader_idle) xTaskNotifyGive(R.task);
}

// ------------------------------------------------------------------ reader ----

// Choose the slot to read for (caller holds the lock). Returns -1 when none needs data.
static int pick_slot(size_t *len_out) {
    int best = -1;
    uint32_t best_level = 0;
    size_t best_len = 0;
    for (int i = 0; i < RA_STREAMS; i++) {
        ra_slot_t *s = &R.slot[i];
        if (!s->used || s->closing || s->err || s->eof || !R.ring_mem[i]) continue;
        int64_t remaining = s->size - s->ring.fill;
        if (remaining <= 0) {
            s->eof = true;
            if (s->waiting) xSemaphoreGive(s->data);
            continue;
        }
        size_t space = ra_ring_space(&s->ring);
        // Ramp-up: a fresh stream (tag reads, probing, the gapless next track) is filled only
        // RA_RAMP_BYTES ahead until its reader has consumed that much.
        if (s->consumed < RA_RAMP_BYTES) {
            size_t ahead = ra_ring_avail(&s->ring);
            size_t room = ahead < RA_RAMP_BYTES ? RA_RAMP_BYTES - ahead : 0;
            if (room < space) space = room;
        }
        // Wait for a whole chunk of room unless the rest of the file is smaller.
        size_t want = remaining < (int64_t)R.chunk ? (size_t)remaining : R.chunk;
        if (space < want) continue;
        size_t len = app_ra_next_read(s->ring.fill, R.chunk, space, remaining);
        if (!len) continue;
        uint32_t level = ra_ring_level_permille(&s->ring);
        if (best < 0 || level < best_level || (level == best_level && s->seq < R.slot[best].seq)) {
            best = i;
            best_level = level;
            best_len = len;
        }
    }
    *len_out = best_len;
    return best;
}

static void reader_task(void *arg) {
    (void)arg;
    for (;;) {
        size_t len = 0;
        xSemaphoreTake(R.lock, portMAX_DELAY);
        int i = R.aborted ? -1 : pick_slot(&len);
        if (i < 0) {
            R.reader_idle = true;
            xSemaphoreGive(R.lock);
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(RA_IDLE_POLL_MS));
            R.reader_idle = false;
            continue;
        }
        ra_slot_t *s = &R.slot[i];
        s->busy = true;
        int fd = s->fd;
        int64_t pos = s->ring.fill;
        int64_t file_pos = s->file_pos;
        uint32_t gen = s->gen;
        xSemaphoreGive(R.lock);

        ssize_t got;
        if (file_pos != pos && lseek(fd, (off_t)pos, SEEK_SET) != (off_t)pos) {
            got = -1;
        } else {
            got = read(fd, R.bounce, len);
        }
        int err_no = errno;

        xSemaphoreTake(R.lock, portMAX_DELAY);
        s->busy = false;
        R.st.reads++;
        if (got > 0) {
            s->file_pos = pos + got;
        } else {
            s->file_pos = -1;  // unknown: seek before the next read
        }
        if (s->closing) {
            xSemaphoreGive(s->closed);
        } else if (gen == s->gen) {
            if (got < 0) {
                s->err = CORE_EIO;
                R.st.read_errors++;
                ESP_LOGW(TAG, "%s: read at %lld failed (errno %d)", s->name, (long long)pos, err_no);
            } else if (got == 0) {
                s->eof = true;  // the file is shorter than fstat said
            } else {
                ra_ring_write(&s->ring, R.bounce, (size_t)got);
                R.st.bytes += (uint64_t)got;
                if (s->ring.fill >= s->size) s->eof = true;
            }
            if (s->waiting) xSemaphoreGive(s->data);
        }
        bool failed = got < 0 && !s->closing;
        xSemaphoreGive(R.lock);
        if (failed) {
            storage_report_io_error();
            vTaskDelay(pdMS_TO_TICKS(50));  // do not spin on a failing card
        }
    }
}

// ------------------------------------------------------------------ stream ops ----

// The oldest open stream is the track that plays now (caller holds the lock).
static bool is_current(const ra_slot_t *s) {
    for (int i = 0; i < RA_STREAMS; i++) {
        const ra_slot_t *o = &R.slot[i];
        if (o != s && o->used && !o->closing && o->seq < s->seq) return false;
    }
    return true;
}

static int32_t ra_read(void *ctx, void *buf, size_t len) {
    ra_slot_t *s = ctx;
    if (!len) return 0;
    uint32_t waited = 0;
    xSemaphoreTake(R.lock, portMAX_DELAY);
    for (;;) {
        size_t n = ra_ring_read(&s->ring, buf, len > INT32_MAX ? INT32_MAX : len);
        if (n) {
            s->consumed += n;
            if (is_current(s)) {
                uint32_t lvl = s->eof ? 1000u : ra_ring_level_permille(&s->ring);
                if (lvl < R.st.min_level_permille) R.st.min_level_permille = lvl;
            }
            xSemaphoreGive(R.lock);
            kick_reader();
            return (int32_t)n;
        }
        if (s->ring.pos >= s->size) break;  // EOF
        int err = s->err ? s->err : (R.aborted ? CORE_EIO : 0);
        if (err) {
            xSemaphoreGive(R.lock);
            return err;
        }
        if (s->eof) break;  // file shorter than expected
        if (waited >= RA_READ_TIMEOUT_MS) {
            R.st.timeouts++;
            ESP_LOGW(TAG, "%s: no data for %u ms", s->name, (unsigned)waited);
            xSemaphoreGive(R.lock);
            return CORE_EIO;
        }
        s->waiting = true;
        xSemaphoreTake(s->data, 0);  // drop a stale wake-up
        xSemaphoreGive(R.lock);
        kick_reader();
        xSemaphoreTake(s->data, pdMS_TO_TICKS(RA_WAIT_SLICE_MS));
        waited += RA_WAIT_SLICE_MS;
        xSemaphoreTake(R.lock, portMAX_DELAY);
        s->waiting = false;
    }
    xSemaphoreGive(R.lock);
    return 0;
}

static int ra_seek(void *ctx, int64_t offset, int whence) {
    ra_slot_t *s = ctx;
    xSemaphoreTake(R.lock, portMAX_DELAY);
    int64_t base = whence == 0 ? 0 : whence == 1 ? s->ring.pos : whence == 2 ? s->size : -1;
    if (base < 0) {
        xSemaphoreGive(R.lock);
        return CORE_EINVAL;
    }
    int64_t target = base + offset;
    if (target < 0 || target > s->size) {
        xSemaphoreGive(R.lock);
        return CORE_EINVAL;
    }
    if (!ra_ring_seek(&s->ring, target)) {
        ra_ring_reset(&s->ring, target);
        s->gen++;
        s->err = 0;
        s->eof = target >= s->size;
    }
    xSemaphoreGive(R.lock);
    kick_reader();
    return CORE_OK;
}

static int64_t ra_tell(void *ctx) {
    ra_slot_t *s = ctx;
    xSemaphoreTake(R.lock, portMAX_DELAY);
    int64_t p = s->ring.pos;
    xSemaphoreGive(R.lock);
    return p;
}

static int64_t ra_size(void *ctx) { return ((ra_slot_t *)ctx)->size; }

static void ra_close(void *ctx) {
    ra_slot_t *s = ctx;
    xSemaphoreTake(R.lock, portMAX_DELAY);
    s->closing = true;
    bool busy = s->busy;
    xSemaphoreTake(s->closed, 0);
    xSemaphoreGive(R.lock);
    if (busy && xSemaphoreTake(s->closed, pdMS_TO_TICKS(RA_CLOSE_WAIT_MS)) != pdTRUE) {
        // The card driver is stuck inside read(): leak the slot rather than close an fd in use.
        ESP_LOGE(TAG, "%s: reader still busy, slot leaked", s->name);
        return;
    }
    if (s->fd >= 0) close(s->fd);
    xSemaphoreTake(R.lock, portMAX_DELAY);
    s->fd = -1;
    s->used = false;
    s->closing = false;
    s->waiting = false;
    xSemaphoreGive(R.lock);
}

static const core_stream_ops_t k_ops = {
    .read = ra_read,
    .seek = ra_seek,
    .tell = ra_tell,
    .size = ra_size,
    .close = ra_close,
};

// ------------------------------------------------------------------ public ----

int readahead_init(void) {
    if (R.inited) return CORE_OK;
    R.lock = xSemaphoreCreateMutex();
    if (!R.lock) return CORE_ENOMEM;
    for (int i = 0; i < RA_STREAMS; i++) {
        R.slot[i].fd = -1;
        R.slot[i].data = xSemaphoreCreateBinary();
        R.slot[i].closed = xSemaphoreCreateBinary();
        if (!R.slot[i].data || !R.slot[i].closed) return CORE_ENOMEM;
    }
    R.st.min_level_permille = 1000;

    // Bounce buffer: internal, DMA-capable (SD SPI and SDMMC DMA cannot reach PSRAM).
    for (size_t c = RA_CHUNK_MAX; c >= RA_CHUNK_MIN && !R.bounce; c /= 2) {
        R.bounce = heap_caps_malloc(c, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (R.bounce) R.chunk = c;
    }
    if (!R.bounce) {
        ESP_LOGE(TAG, "no DMA memory for the bounce buffer: readahead off");
        return CORE_ENOMEM;
    }

    // Rings in PSRAM, both the same size, halved until they fit.
    size_t cap = (size_t)CONFIG_PLAYER_READAHEAD_KB * 1024u;
    for (; cap >= RA_RING_MIN; cap /= 2) {
        int got = 0;
        for (int i = 0; i < RA_STREAMS; i++) {
            R.ring_mem[i] = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (R.ring_mem[i]) got++;
        }
        if (got == RA_STREAMS) break;
        for (int i = 0; i < RA_STREAMS; i++) {
            heap_caps_free(R.ring_mem[i]);
            R.ring_mem[i] = NULL;
        }
    }
    if (cap < RA_RING_MIN) {
        // Not even two small rings: try one, the second stream uses the file fallback.
        R.ring_mem[0] = heap_caps_malloc(RA_RING_MIN, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        cap = R.ring_mem[0] ? RA_RING_MIN : 0;
    }
    R.ring_cap = cap;

    BaseType_t ok = xTaskCreatePinnedToCore(reader_task, "reader", RA_TASK_STACK, NULL, RA_TASK_PRIO, &R.task,
                                            RA_TASK_CORE);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "cannot start the reader task");
        R.task = NULL;
        return CORE_ENOMEM;
    }
    R.inited = true;
    ESP_LOGI(TAG, "%d x %u KiB rings in PSRAM, %u KiB card chunks", R.ring_mem[1] ? 2 : (R.ring_mem[0] ? 1 : 0),
             (unsigned)(cap / 1024), (unsigned)(R.chunk / 1024));
    return CORE_OK;
}

static core_stream_t *fallback_open(const char *path) {
    core_stream_t *s = core_stream_open_file(path, RA_FALLBACK_BUF);
    if (s) {
        xSemaphoreTake(R.lock, portMAX_DELAY);
        R.st.fallbacks++;
        xSemaphoreGive(R.lock);
    }
    return s;
}

core_stream_t *readahead_open(const char *path, void *user) {
    (void)user;
    if (!path || !*path) return NULL;
    if (!storage_available()) return NULL;
    if (!R.inited) return core_stream_open_file(path, RA_FALLBACK_BUF);

    int fd = open(path, O_RDONLY);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size < 0) {
        close(fd);
        return NULL;
    }

    xSemaphoreTake(R.lock, portMAX_DELAY);
    ra_slot_t *s = NULL;
    int idx = -1;
    for (int i = 0; i < RA_STREAMS; i++) {
        if (!R.slot[i].used && R.ring_mem[i]) {
            s = &R.slot[i];
            idx = i;
            break;
        }
    }
    if (!s || R.aborted) {
        xSemaphoreGive(R.lock);
        close(fd);
        return R.aborted ? NULL : fallback_open(path);
    }
    s->used = true;
    s->closing = s->busy = s->waiting = false;
    s->err = 0;
    s->fd = fd;
    s->size = (int64_t)st.st_size;
    s->file_pos = 0;
    s->consumed = 0;
    s->gen++;
    s->seq = ++R.seq;
    s->eof = s->size == 0;
    ra_ring_init(&s->ring, R.ring_mem[idx], R.ring_cap, RA_BACK_KEEP);
    ra_ring_reset(&s->ring, 0);
    core_strlcpy(s->name, core_path_basename(path), sizeof s->name);
    xSemaphoreTake(s->data, 0);
    xSemaphoreTake(s->closed, 0);
    R.st.opens++;
    xSemaphoreGive(R.lock);

    core_stream_t *cs = core_stream_create(&k_ops, s);
    if (!cs) {
        ra_close(s);
        return NULL;
    }
    kick_reader();
    return cs;
}

uint32_t readahead_level_permille(void) {
    if (!R.inited) return 1000;
    xSemaphoreTake(R.lock, portMAX_DELAY);
    const ra_slot_t *cur = NULL;
    for (int i = 0; i < RA_STREAMS; i++) {
        const ra_slot_t *s = &R.slot[i];
        if (s->used && !s->closing && (!cur || s->seq < cur->seq)) cur = s;
    }
    uint32_t lvl = 1000;
    if (cur && !cur->eof && !cur->err) lvl = ra_ring_level_permille(&cur->ring);
    xSemaphoreGive(R.lock);
    return lvl;
}

uint32_t readahead_open_count(void) {
    if (!R.inited) return 0;
    uint32_t n = 0;
    xSemaphoreTake(R.lock, portMAX_DELAY);
    for (int i = 0; i < RA_STREAMS; i++)
        if (R.slot[i].used) n++;
    xSemaphoreGive(R.lock);
    return n;
}

void readahead_abort_all(void) {
    if (!R.inited) return;
    xSemaphoreTake(R.lock, portMAX_DELAY);
    R.aborted = true;
    for (int i = 0; i < RA_STREAMS; i++) {
        ra_slot_t *s = &R.slot[i];
        if (!s->used) continue;
        s->err = CORE_EIO;
        if (s->waiting) xSemaphoreGive(s->data);
    }
    xSemaphoreGive(R.lock);
}

bool readahead_wait_quiet(uint32_t timeout_ms) {
    if (!R.inited) return true;
    for (uint32_t t = 0;; t += 5) {
        bool busy = false;
        xSemaphoreTake(R.lock, portMAX_DELAY);
        for (int i = 0; i < RA_STREAMS; i++) busy = busy || R.slot[i].busy;
        xSemaphoreGive(R.lock);
        if (!busy) return true;
        if (t >= timeout_ms) return false;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

void readahead_resume(void) {
    if (!R.inited) return;
    xSemaphoreTake(R.lock, portMAX_DELAY);
    R.aborted = false;
    xSemaphoreGive(R.lock);
}

void readahead_stats(readahead_stats_t *out, bool reset_min) {
    if (!out) return;
    if (!R.inited) {
        memset(out, 0, sizeof *out);
        return;
    }
    xSemaphoreTake(R.lock, portMAX_DELAY);
    *out = R.st;
    if (reset_min) R.st.min_level_permille = 1000;
    xSemaphoreGive(R.lock);
}
