// SPDX-License-Identifier: Apache-2.0
// Wi-Fi driver control for the net worker: access point "<device_name>-XXXX" (WPA2-PSK)
// or station mode with a timed connection attempt and a fall back to the access point.
//
// Memory: the driver, both default netifs and our event handlers exist only between
// wifi_stack_init() and wifi_stack_deinit(). lwIP itself cannot be deinitialized in
// ESP-IDF (esp_netif_deinit is unsupported), the default event loop is shared and stays.
// Wi-Fi NVS storage is off: nothing is written to the internal flash while music plays
// (flash writes stall PSRAM, see docs/ARCHITECTURE.md).
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_wifi.h"
#include "esp_wifi_ap_get_sta_list.h"
#include "esp_wifi_default.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "net_priv.h"
#include "nvs_flash.h"

#define AP_CHANNEL 6
#define AP_MAX_CLIENTS 4
#define STA_START_TIMEOUT_MS 3000
#define STA_RETRY_DELAY_MS 1000

typedef enum { MODE_NONE = 0, MODE_AP, MODE_STA_CONNECTING, MODE_STA_CONNECTED } radio_mode_t;

static esp_netif_t *s_sta;
static esp_netif_t *s_ap;
static esp_event_handler_instance_t s_wifi_handler;
static esp_event_handler_instance_t s_ip_handler;
static bool s_driver;
static volatile radio_mode_t s_mode;
static volatile uint8_t s_last_reason;
static char s_sta_ip[16];
static wifi_sta_list_t s_sta_list;  // event task only (keeps its small stack free)

// ============================================================== events ====

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg;
    if (base == WIFI_EVENT) {
        switch (id) {
        case WIFI_EVENT_STA_START: net_bits_set(NET_BIT_STA_START); break;
        case WIFI_EVENT_STA_DISCONNECTED: {
            const wifi_event_sta_disconnected_t *d = data;
            s_last_reason = d ? d->reason : 0;
            net_bits_set(NET_BIT_STA_DISCONNECTED);
            break;
        }
        case WIFI_EVENT_AP_STACONNECTED:
        case WIFI_EVENT_AP_STADISCONNECTED:
            if (esp_wifi_ap_get_sta_list(&s_sta_list) == ESP_OK)
                net_status_set_clients(s_sta_list.num > 0 ? (uint32_t)s_sta_list.num : 0);
            break;
        case WIFI_EVENT_AP_STOP: net_status_set_clients(0); break;
        default: break;
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = data;
        if (e) esp_ip4addr_ntoa(&e->ip_info.ip, s_sta_ip, sizeof s_sta_ip);
        net_bits_set(NET_BIT_STA_GOT_IP);
    }
}

// ============================================================ settings ====

void wifi_params_from_settings(net_wifi_params_t *p) {
    memset(p, 0, sizeof *p);
    const net_config_t *cfg = net_cfg();
    settings_t *st = cfg->settings ? cfg->settings() : NULL;
    if (!st) {
        core_strlcpy(p->device_name, "player", sizeof p->device_name);
        return;
    }
    core_strlcpy(p->ssid, st->wifi_ssid, sizeof p->ssid);
    core_strlcpy(p->pass, st->wifi_pass, sizeof p->pass);
    core_strlcpy(p->device_name, st->device_name[0] ? st->device_name : "player", sizeof p->device_name);
    p->sta = !st->wifi_ap_mode && p->ssid[0] != 0;
}

bool wifi_params_equal(const net_wifi_params_t *a, const net_wifi_params_t *b) {
    return a->sta == b->sta && strcmp(a->ssid, b->ssid) == 0 && strcmp(a->pass, b->pass) == 0 &&
           strcmp(a->device_name, b->device_name) == 0;
}

static uint32_t hw_random(void *user) {
    (void)user;
    return esp_random();
}

// A fresh access point password (NET_AP_PASS_LEN characters of NET_AP_PASS_ALPHABET, about
// 60 bits). The hardware RNG is only truly random while the radio runs, so the station
// interface is started for a moment first.
static void generate_ap_pass(char *out, size_t size) {
    bool started = esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK && esp_wifi_start() == ESP_OK;
    if (started) vTaskDelay(pdMS_TO_TICKS(50));
    char pass[NET_AP_PASS_LEN + 1];
    net_random_chars(pass, NET_AP_PASS_LEN, NET_AP_PASS_ALPHABET, hw_random, NULL);
    if (started) esp_wifi_stop();
    net_bits_clear(NET_BIT_STA_START | NET_BIT_STA_DISCONNECTED);
    core_strlcpy(out, pass, size);
}

// ============================================================ lifetime ====

// Same as esp_netif_create_default_wifi_ap/sta(), which abort() when memory is short;
// here a failure is reported and Wi-Fi mode shows an error instead.
static esp_netif_t *netif_get_or_create(const char *key, bool ap) {
    esp_netif_t *n = esp_netif_get_handle_from_ifkey(key);  // left over from a failed session
    if (n) return n;
    const esp_netif_config_t ap_cfg = ESP_NETIF_DEFAULT_WIFI_AP();
    const esp_netif_config_t sta_cfg = ESP_NETIF_DEFAULT_WIFI_STA();
    n = esp_netif_new(ap ? &ap_cfg : &sta_cfg);
    if (!n) return NULL;
    esp_err_t e = ap ? esp_netif_attach_wifi_ap(n) : esp_netif_attach_wifi_station(n);
    if (e == ESP_OK) e = ap ? esp_wifi_set_default_wifi_ap_handlers() : esp_wifi_set_default_wifi_sta_handlers();
    if (e != ESP_OK) {
        esp_netif_destroy_default_wifi(n);
        return NULL;
    }
    return n;
}

int wifi_stack_init(void) {
    esp_err_t e = nvs_flash_init();  // PHY calibration data; the app normally did this already
    if (e != ESP_OK) ESP_LOGW(NET_TAG, "nvs_flash_init: %s (PHY calibration will not be cached)", esp_err_to_name(e));
    e = esp_netif_init();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) goto fail;
    e = esp_event_loop_create_default();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) goto fail;
    s_sta = netif_get_or_create("WIFI_STA_DEF", false);
    s_ap = netif_get_or_create("WIFI_AP_DEF", true);
    if (!s_sta || !s_ap) {
        e = ESP_ERR_NO_MEM;
        goto fail;
    }
    wifi_init_config_t wc = WIFI_INIT_CONFIG_DEFAULT();
    wc.nvs_enable = 0;
    e = esp_wifi_init(&wc);
    if (e != ESP_OK) goto fail;
    s_driver = true;
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    e = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL, &s_wifi_handler);
    if (e != ESP_OK) goto fail;
    e = esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL, &s_ip_handler);
    if (e != ESP_OK) goto fail;
    s_mode = MODE_NONE;
    return CORE_OK;
fail:
    ESP_LOGE(NET_TAG, "Wi-Fi init failed: %s", esp_err_to_name(e));
    wifi_stack_deinit();
    return e == ESP_ERR_NO_MEM ? CORE_ENOMEM : CORE_EIO;
}

void wifi_stack_deinit(void) {
    if (s_driver) {
        esp_wifi_stop();
    }
    if (s_wifi_handler) {
        esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, s_wifi_handler);
        s_wifi_handler = NULL;
    }
    if (s_ip_handler) {
        esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, s_ip_handler);
        s_ip_handler = NULL;
    }
    if (s_driver) {
        esp_err_t e = esp_wifi_deinit();
        if (e != ESP_OK) ESP_LOGW(NET_TAG, "esp_wifi_deinit: %s", esp_err_to_name(e));
        s_driver = false;
    }
    if (s_ap) {
        esp_netif_destroy_default_wifi(s_ap);
        s_ap = NULL;
    }
    if (s_sta) {
        esp_netif_destroy_default_wifi(s_sta);
        s_sta = NULL;
    }
    s_mode = MODE_NONE;
    net_status_set_clients(0);
}

bool wifi_is_sta_connected(void) { return s_mode == MODE_STA_CONNECTED; }

// ====================================================== access point ====

static int ap_start(const net_wifi_params_t *p) {
    char pass[65];
    core_strlcpy(pass, p->pass, sizeof pass);
    if (p->sta) {
        // Fallback from station mode: wifi_pass is the router password. It stays in the
        // settings and is never shown on the screen; this session gets a one-off password.
        generate_ap_pass(pass, sizeof pass);
        ESP_LOGI(NET_TAG, "fallback access point uses a temporary password");
    } else if (!net_wpa_pass_valid(pass)) {
        // Own access point without a usable password: create one and keep it (the screen
        // shows it, so the phone only has to be paired once).
        generate_ap_pass(pass, sizeof pass);
        const net_config_t *cfg = net_cfg();
        settings_t *st = cfg->settings ? cfg->settings() : NULL;
        if (st && settings_set_string(st, "wifi_pass", pass) == CORE_OK) {
            if (cfg->settings_changed) cfg->settings_changed();
            ESP_LOGI(NET_TAG, "generated a new access point password");
        }
    }
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    char ssid[33];
    net_ap_ssid(p->device_name, mac, ssid, sizeof ssid);

    wifi_config_t wc;
    memset(&wc, 0, sizeof wc);
    const size_t sl = strlen(ssid);
    memcpy(wc.ap.ssid, ssid, sl);
    wc.ap.ssid_len = (uint8_t)sl;
    memcpy(wc.ap.password, pass, strlen(pass));
    wc.ap.channel = AP_CHANNEL;
    wc.ap.authmode = WIFI_AUTH_WPA2_PSK;
    wc.ap.max_connection = AP_MAX_CLIENTS;
    wc.ap.beacon_interval = 100;
    wc.ap.pmf_cfg.required = false;

    esp_err_t e = esp_wifi_set_mode(WIFI_MODE_AP);
    if (e == ESP_OK) e = esp_wifi_set_config(WIFI_IF_AP, &wc);
    if (e == ESP_OK) e = esp_wifi_start();
    if (e != ESP_OK) {
        ESP_LOGE(NET_TAG, "access point failed: %s", esp_err_to_name(e));
        net_status_update(WIFI_STATE_ERROR, ssid, "", "");
        return CORE_EIO;
    }
    char addr[48] = "http://192.168.4.1";
    esp_netif_ip_info_t ip;
    if (esp_netif_get_ip_info(s_ap, &ip) == ESP_OK && ip.ip.addr) {
        char ipbuf[16];
        esp_ip4addr_ntoa(&ip.ip, ipbuf, sizeof ipbuf);
        snprintf(addr, sizeof addr, "http://%s", ipbuf);
    }
    s_mode = MODE_AP;
    net_status_update(WIFI_STATE_AP, ssid, pass, addr);
    ESP_LOGI(NET_TAG, "access point \"%s\" at %s", ssid, addr);
    return CORE_OK;
}

// ============================================================ station ====

// Wait for an IP until timeout_ms, reconnecting after each failure. The radio must be
// started in station mode. Returns true when connected; false on timeout or stop.
static bool sta_wait_connected(uint32_t timeout_ms) {
    const TickType_t start = xTaskGetTickCount();
    const TickType_t limit = pdMS_TO_TICKS(timeout_ms);
    s_mode = MODE_STA_CONNECTING;
    net_bits_clear(NET_BIT_STA_GOT_IP | NET_BIT_STA_DISCONNECTED);
    esp_wifi_connect();
    for (;;) {
        const TickType_t used = xTaskGetTickCount() - start;
        if (used >= limit) break;
        const uint32_t left_ms = (uint32_t)((limit - used) * portTICK_PERIOD_MS);
        const uint32_t b =
            net_bits_wait(NET_BIT_STOP | NET_BIT_STA_GOT_IP | NET_BIT_STA_DISCONNECTED, false, left_ms ? left_ms : 1);
        if (b & NET_BIT_STOP) return false;
        if (b & NET_BIT_STA_GOT_IP) {
            net_bits_clear(NET_BIT_STA_GOT_IP | NET_BIT_STA_DISCONNECTED);
            s_mode = MODE_STA_CONNECTED;
            return true;
        }
        if (b & NET_BIT_STA_DISCONNECTED) {
            net_bits_clear(NET_BIT_STA_DISCONNECTED);
            ESP_LOGD(NET_TAG, "station: attempt failed (reason %u), retrying", (unsigned)s_last_reason);
            if (net_bits_wait(NET_BIT_STOP, false, STA_RETRY_DELAY_MS)) return false;
            esp_wifi_connect();
        }
    }
    esp_wifi_disconnect();
    return false;
}

static void sta_report_connected(const net_wifi_params_t *p) {
    char addr[48];
    snprintf(addr, sizeof addr, "http://%s", s_sta_ip[0] ? s_sta_ip : "0.0.0.0");
    net_status_update(WIFI_STATE_STA_CONNECTED, p->ssid, "", addr);
    ESP_LOGI(NET_TAG, "connected to \"%s\", %s", p->ssid, addr);
}

static bool sta_start(const net_wifi_params_t *p) {
    wifi_config_t wc;
    memset(&wc, 0, sizeof wc);
    memcpy(wc.sta.ssid, p->ssid, strnlen(p->ssid, sizeof wc.sta.ssid));
    memcpy(wc.sta.password, p->pass, strnlen(p->pass, sizeof wc.sta.password));
    wc.sta.threshold.authmode = p->pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    wc.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wc.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    wc.sta.pmf_cfg.capable = true;
    wc.sta.pmf_cfg.required = false;
    wc.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;

    net_bits_clear(NET_BIT_STA_START);
    esp_err_t e = esp_wifi_set_mode(WIFI_MODE_STA);
    if (e == ESP_OK) e = esp_wifi_set_config(WIFI_IF_STA, &wc);
    if (e == ESP_OK) e = esp_wifi_start();
    if (e != ESP_OK) {
        ESP_LOGE(NET_TAG, "station start failed: %s", esp_err_to_name(e));
        return false;
    }
    if (!(net_bits_wait(NET_BIT_STA_START | NET_BIT_STOP, false, STA_START_TIMEOUT_MS) & NET_BIT_STA_START))
        return false;
    // Transfers matter more than the radio's sleep in this mode (uploads, OTA).
    esp_wifi_set_ps(WIFI_PS_NONE);
    return true;
}

// ================================================================ apply ====

int wifi_apply(const net_wifi_params_t *p, uint32_t timeout_ms) {
    esp_wifi_stop();  // harmless when not started
    s_mode = MODE_NONE;
    s_sta_ip[0] = 0;
    net_bits_clear(NET_BIT_STA_START | NET_BIT_STA_GOT_IP | NET_BIT_STA_DISCONNECTED);
    esp_netif_set_hostname(s_sta, p->device_name);  // DHCP host name on the router

    if (p->sta) {
        net_status_update(WIFI_STATE_STARTING, p->ssid, "", "");
        if (sta_start(p) && sta_wait_connected(timeout_ms)) {
            sta_report_connected(p);
            return CORE_OK;
        }
        if (net_bits_wait(NET_BIT_STOP, false, 0)) return CORE_EAGAIN;
        ESP_LOGW(NET_TAG, "no connection to \"%s\" (reason %u), starting the access point", p->ssid,
                 (unsigned)s_last_reason);
        esp_wifi_stop();
        s_mode = MODE_NONE;
    }
    return ap_start(p);
}

void wifi_handle_sta_lost(const net_wifi_params_t *p, uint32_t grace_ms) {
    ESP_LOGW(NET_TAG, "connection to \"%s\" lost (reason %u)", p->ssid, (unsigned)s_last_reason);
    net_status_update(WIFI_STATE_STARTING, p->ssid, "", "");
    if (sta_wait_connected(grace_ms)) {
        sta_report_connected(p);
        return;
    }
    if (net_bits_wait(NET_BIT_STOP, false, 0)) return;
    ESP_LOGW(NET_TAG, "\"%s\" did not come back, starting the access point", p->ssid);
    esp_wifi_stop();
    s_mode = MODE_NONE;
    ap_start(p);
}
