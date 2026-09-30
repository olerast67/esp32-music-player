// SPDX-License-Identifier: Apache-2.0
// Audio task (core 1, priority 20): runs player_run_once() in a loop. The sink write paces
// the loop while playing; when the player is idle the task sleeps for player_wait_hint_ms()
// or until audio_task_kick() (every player command, through player_config_t.wake). While the output buffer runs low the
// CPU is held at its maximum frequency (power_boost), and underruns are logged.
#include <string.h>

#include "app_logic.h"
#include "app_priv.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "hmi.h"
#include "sdkconfig.h"

static const char *TAG = "audio";

#define AUDIO_PRIO 20
#define AUDIO_CORE 1
#define AUDIO_STACK ((uint32_t)CONFIG_PLAYER_AUDIO_STACK_KB * 1024u)
// Idle sleep cap. Every player command wakes the task (player_config_t.wake), so a long
// sleep while paused or stopped costs no latency and lets the CPU reach light sleep.
#define AUDIO_IDLE_MAX_MS 1000u
#define AUDIO_STATUS_MS 1000u
#define AUDIO_BOOST_CHECK_MS 50u
#define AUDIO_YIELD_MS 1000u      // let IDLE1 run now and then even if the sink never blocks
#define AUDIO_ERR_LOG_MS 5000u

static struct {
    TaskHandle_t task;
    player_t *cur;
    player_t *volatile next;
    volatile bool swap;
    SemaphoreHandle_t swapped;
    app_boost_t boost;
    bool boosted;
    uint32_t last_status_ms, last_boost_ms, last_yield_ms, last_err_ms;
    uint32_t underruns;
} A;

static EXT_RAM_BSS_ATTR player_status_t s_st;  // audio task only, read once per second

static void boost_set(bool on) {
    if (on == A.boosted) return;
    A.boosted = on;
    power_boost(on);
}

static void check_status(uint32_t now) {
    if (now - A.last_status_ms < AUDIO_STATUS_MS) return;
    A.last_status_ms = now;
    player_get_status(A.cur, &s_st);
    if (s_st.underruns > A.underruns) {
        uint32_t lvl = readahead_level_permille();
        ESP_LOGW(TAG, "underrun #%u (%s %u Hz, readahead %u.%u %%, %s)", (unsigned)s_st.underruns,
                 codec_name(s_st.codec), (unsigned)s_st.src_fmt.sample_rate, (unsigned)(lvl / 10),
                 (unsigned)(lvl % 10), A.boosted ? "boosted" : "not boosted");
        boost_set(true);  // decoding fell behind: full speed until the buffer is healthy again
        A.boost.on = true;
        A.boost.on_since_ms = now;
        A.boost.healthy_since_ms = 0;
    }
    A.underruns = s_st.underruns;
}

static void audio_task(void *arg) {
    (void)arg;
    for (;;) {
        if (A.swap) {
            A.cur = A.next;
            A.swap = false;
            app_boost_reset(&A.boost);
            boost_set(false);
            A.underruns = 0;
            A.last_status_ms = 0;
            xSemaphoreGive(A.swapped);
        }
        uint32_t now = app_now_ms();
        if (!A.cur) {
            boost_set(false);
            A.last_yield_ms = now;
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(AUDIO_IDLE_MAX_MS));
            continue;
        }
        int32_t n = player_run_once(A.cur);
        now = app_now_ms();
        if (n > 0) {
            if (now - A.last_boost_ms >= AUDIO_BOOST_CHECK_MS) {
                A.last_boost_ms = now;
                int d = app_boost_update(&A.boost, true, mode_sink_buffered_frames(), now);
                if (d > 0) boost_set(true);
                if (d < 0) boost_set(false);
            }
            check_status(now);
            if (now - A.last_yield_ms >= AUDIO_YIELD_MS) {
                A.last_yield_ms = now;
                vTaskDelay(1);
            }
            continue;
        }
        if (n < 0 && now - A.last_err_ms >= AUDIO_ERR_LOG_MS) {
            A.last_err_ms = now;
            ESP_LOGW(TAG, "player_run_once: %s", core_err_name((int)n));
        }
        if (app_boost_update(&A.boost, false, 0, now) < 0 || A.boosted) boost_set(false);
        check_status(now);
        uint32_t hint = player_wait_hint_ms(A.cur);
        if (hint == 0) hint = 1;
        if (hint > AUDIO_IDLE_MAX_MS) hint = AUDIO_IDLE_MAX_MS;
        TickType_t ticks = pdMS_TO_TICKS(hint);
        ulTaskNotifyTake(pdTRUE, ticks ? ticks : 1);
        A.last_yield_ms = app_now_ms();
    }
}

bool audio_task_start(void) {
    if (A.task) return true;
    A.swapped = xSemaphoreCreateBinary();
    if (!A.swapped) return false;
    // Internal RAM first: minimp3 keeps its scratch on this stack and PSRAM is slower.
    BaseType_t ok = xTaskCreatePinnedToCoreWithCaps(audio_task, "audio", AUDIO_STACK, NULL, AUDIO_PRIO, &A.task,
                                                    AUDIO_CORE, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (ok != pdPASS) {
        ESP_LOGW(TAG, "no internal RAM for the %u KiB audio stack, using PSRAM", (unsigned)(AUDIO_STACK / 1024));
        ok = xTaskCreatePinnedToCoreWithCaps(audio_task, "audio", AUDIO_STACK, NULL, AUDIO_PRIO, &A.task, AUDIO_CORE,
                                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "cannot start the audio task");
        A.task = NULL;
        return false;
    }
    return true;
}

void audio_task_set_player(player_t *p) {
    if (!A.task) {
        A.cur = p;
        return;
    }
    if (A.cur == p && !A.swap) return;
    xSemaphoreTake(A.swapped, 0);
    A.next = p;
    A.swap = true;
    xTaskNotifyGive(A.task);
    // One loop iteration: the sink write blocks for at most a DMA buffer, a decoder read for
    // the readahead timeout.
    if (xSemaphoreTake(A.swapped, pdMS_TO_TICKS(6000)) != pdTRUE) ESP_LOGE(TAG, "audio loop did not switch players");
}

void audio_task_kick(void) {
    if (A.task) xTaskNotifyGive(A.task);
}
