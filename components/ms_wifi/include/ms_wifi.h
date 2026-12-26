#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MS_WIFI_MAX_APS 10

typedef struct {
    char    ssid[33];
    int8_t  rssi;
    uint8_t channel;
    uint8_t auth_open; /* 1 = OPEN, 0 = SECURED */
} ms_wifi_ap_t;

typedef struct {
    bool         initialized;
    bool         scanning;
    bool         connecting;
    bool         connected;
    bool         time_synced;
    bool         tz_auto;
    int16_t      tz_offset_min; /* Minutes from UTC, e.g. -180 = UTC-3 */
    char         tz_label[16];  /* e.g. "UTC-3 CL" or "UTC+1" */
    int8_t       rssi;
    char         ssid[33];
    char         ip[16];
    char         mac[18];
    char         status_msg[32];
    uint8_t      ap_count;
    uint8_t      best_channel;
    uint8_t      ch_count[14]; /* 1..13 */
    uint8_t      ch_load[14];  /* 0..100 */
    ms_wifi_ap_t aps[MS_WIFI_MAX_APS];
} ms_wifi_snapshot_t;

/**
 * @brief Initializes pure ESP-IDF Wi-Fi STA on Core 0 (zero Arduino, HT20 bandwidth).
 *        Loads saved NVS credentials & timezone and auto-connects if available.
 */
esp_err_t ms_wifi_init_core0(void);

/**
 * @brief Triggers a non-blocking 2.4 GHz scan on Core 0.
 */
esp_err_t ms_wifi_trigger_scan(void);

/**
 * @brief Connects to the given SSID/password and persists credentials in NVS.
 */
esp_err_t ms_wifi_connect(const char *ssid, const char *password);

/**
 * @brief Disconnects active Wi-Fi STA link cleanly.
 */
esp_err_t ms_wifi_disconnect(void);

/**
 * @brief Steps manual timezone offset by delta_hours (-1 or +1) and saves to NVS.
 */
void ms_wifi_step_tz_hours(int delta_hours);

/**
 * @brief Enables automatic IP geolocation timezone lookup (saved in NVS) and refreshes now.
 */
void ms_wifi_trigger_auto_tz(void);

/**
 * @brief Refreshes live RSSI & copies latest Wi-Fi/TZ snapshot for UI publication (Core 0).
 */
void ms_wifi_get_snapshot(ms_wifi_snapshot_t *out);

#ifdef __cplusplus
}
#endif
