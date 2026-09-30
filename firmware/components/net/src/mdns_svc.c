// SPDX-License-Identifier: Apache-2.0
// mDNS responder: "<device_name>.local" and the web interface as _http._tcp on port 80.
// The espressif/mdns component follows the default Wi-Fi netifs by itself (access point
// start, station IP), so this module only names the host and the service.
#include <stdio.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_log.h"
#include "mdns.h"
#include "net_priv.h"

#define MDNS_SERVICE "_http"
#define MDNS_PROTO "_tcp"
#define MDNS_PORT 80

static bool s_on;

static void instance_name(const char *hostname, char *out, size_t size) {
    snprintf(out, size, "%s music player", hostname && *hostname ? hostname : "player");
}

int net_mdns_start(const char *hostname) {
    if (s_on) return CORE_OK;
    esp_err_t e = mdns_init();
    if (e != ESP_OK) {
        ESP_LOGW(NET_TAG, "mDNS unavailable: %s", esp_err_to_name(e));
        return CORE_EIO;
    }
    s_on = true;
    char inst[64];
    instance_name(hostname, inst, sizeof inst);
    e = mdns_hostname_set(hostname);
    if (e == ESP_OK) e = mdns_instance_name_set(inst);
    const esp_app_desc_t *app = esp_app_get_description();
    mdns_txt_item_t txt[] = {
        {"path", "/"},
        {"version", app ? app->version : ""},
    };
    if (e == ESP_OK) e = mdns_service_add(inst, MDNS_SERVICE, MDNS_PROTO, MDNS_PORT, txt, CORE_ARRAY_SIZE(txt));
    if (e != ESP_OK) {
        ESP_LOGW(NET_TAG, "mDNS setup failed: %s", esp_err_to_name(e));
        net_mdns_stop();
        return CORE_EIO;
    }
    ESP_LOGI(NET_TAG, "mDNS: http://%s.local", hostname);
    return CORE_OK;
}

void net_mdns_set_hostname(const char *hostname) {
    if (!s_on) return;
    char inst[64];
    instance_name(hostname, inst, sizeof inst);
    esp_err_t e = mdns_hostname_set(hostname);
    if (e == ESP_OK) e = mdns_instance_name_set(inst);
    if (e == ESP_OK) e = mdns_service_instance_name_set(MDNS_SERVICE, MDNS_PROTO, inst);
    if (e != ESP_OK) ESP_LOGW(NET_TAG, "mDNS rename failed: %s", esp_err_to_name(e));
}

void net_mdns_stop(void) {
    if (!s_on) return;
    mdns_service_remove_all();
    mdns_free();  // also unregisters its netif event handlers
    s_on = false;
}
