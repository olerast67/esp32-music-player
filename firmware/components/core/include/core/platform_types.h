// SPDX-License-Identifier: Apache-2.0
// Plain data types shared by the platform services and the UI (no behaviour).
#pragma once

#include "core/base.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { BT_STATE_OFF = 0, BT_STATE_IDLE, BT_STATE_SCANNING, BT_STATE_CONNECTING, BT_STATE_CONNECTED } bt_state_t;
typedef enum { WIFI_STATE_OFF = 0, WIFI_STATE_STARTING, WIFI_STATE_AP, WIFI_STATE_STA_CONNECTED, WIFI_STATE_ERROR } wifi_state_t;

typedef struct {
    char name[64];
    char addr[18];       // "aa:bb:cc:dd:ee:ff"
    int8_t rssi;         // dBm, 0 if unknown
    bool paired;
    bool connected;
} bt_device_t;

typedef struct {
    bt_state_t state;
    char device_name[64];
    char codec[16];      // "SBC", "SBC-XQ", "AAC"
    char mode[24];       // "Joint Stereo", "Dual Channel"
    uint8_t bitpool;
    uint16_t bitrate_kbps;
    uint32_t sample_rate;
} bt_status_t;

typedef struct {
    wifi_state_t state;
    char ssid[33];
    char password[65];   // shown in AP mode
    char address[48];    // "http://player.local" or "http://192.168.4.1"
    uint32_t clients;    // stations connected to our AP
} wifi_status_t;

typedef struct {
    uint8_t percent;     // 0..100
    bool charging;
    bool usb_power;
    float volts;
    uint16_t hours_left_estimate;  // rough, 0 if unknown (no accuracy guarantee)
    bool present;        // false when no fuel gauge / ADC is available
} battery_status_t;

typedef struct {
    bool mounted;
    uint64_t total_bytes;
    uint64_t free_bytes;
    char fs_type[8];     // "FAT32", "exFAT"
} storage_status_t;

typedef struct {
    char firmware_version[32];
    char board_name[32];
    char dac_name[32];
    char idf_version[32];
    uint32_t free_internal;   // bytes
    uint32_t min_free_internal;
    uint32_t free_psram;
    uint32_t uptime_s;
} system_info_t;

#ifdef __cplusplus
}
#endif
