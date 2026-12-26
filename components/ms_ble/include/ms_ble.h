#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MS_BLE_MAX_DEVS   8
#define MS_BLE_DB_MAX     16

typedef enum {
    MS_BLE_NAME_NONE   = 0,
    MS_BLE_NAME_VENDOR = 1, /* Company ID (0xFF) / Appearance (0x19) fallback */
    MS_BLE_NAME_ADV    = 2, /* Live AD 0x08 / 0x09 broadcast name */
    MS_BLE_NAME_GATT   = 3, /* On-demand GATT GAP 0x2A00 resolved name */
    MS_BLE_NAME_CUSTOM = 4, /* User custom alias saved in NVS DB */
} ms_ble_name_src_t;

typedef struct {
    uint8_t  mac[6];
    uint8_t  addr_type;
    uint16_t appearance;
    char     name[22];
    char     addr[18];
    int8_t   rssi;
    uint8_t  name_src;    /* ms_ble_name_src_t */
    bool     connectable; /* True if GATT-queryable */
} ms_ble_dev_t;

typedef struct {
    bool         enabled;
    bool         scanning;
    bool         resolving_gatt;
    uint8_t      dev_count;
    uint8_t      db_count;
    char         status_msg[28];
    ms_ble_dev_t devs[MS_BLE_MAX_DEVS];
} ms_ble_snapshot_t;

esp_err_t ms_ble_set_enabled(bool enable);
esp_err_t ms_ble_start_scan(void);
esp_err_t ms_ble_resolve_gatt(const uint8_t mac[6], uint8_t addr_type);
esp_err_t ms_ble_rename_device(const char *addr, const char *custom_name);
void      ms_ble_get_snapshot(ms_ble_snapshot_t *out);

#ifdef __cplusplus
}
#endif
