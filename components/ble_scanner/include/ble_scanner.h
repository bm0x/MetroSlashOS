#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BLE_MAX_DEVICES     32
#define BLE_NAME_MAX_LEN    32
#define BLE_DEVICE_TTL_MS   15000 /* Purge devices silent for > 15 s */

typedef enum {
    BLE_NAME_NONE = 0,
    BLE_NAME_MFG_FALLBACK,
    BLE_NAME_SHORTENED,
    BLE_NAME_COMPLETE,
    BLE_NAME_GATT_RESOLVED
} ble_name_source_t;

typedef struct {
    uint8_t           mac[6];
    uint8_t           addr_type;
    int8_t            rssi;             /* Smoothed via EMA: (rssi_old * 3 + rssi_new) / 4 */
    uint16_t          company_id;
    uint16_t          appearance;
    ble_name_source_t name_src;
    char              name[BLE_NAME_MAX_LEN];
    int64_t           last_seen_us;     /* esp_timer_get_time() */
    bool              in_use;
    bool              connectable;      /* True if ADV_IND / BLE 5.0 connectable */
    bool              gatt_tried;       /* True once post-scan/manual GATT was attempted */
} ble_device_entry_t;

esp_err_t ble_scanner_init(void);
esp_err_t ble_scanner_deinit(void);
esp_err_t ble_scanner_start(void);
esp_err_t ble_scanner_stop(void);
size_t    ble_scanner_get_snapshot(ble_device_entry_t *out_buf, size_t max_items);
esp_err_t ble_scanner_resolve_gatt_name(const uint8_t mac[6], uint8_t addr_type);

bool ble_scanner_is_initialized(void);
bool ble_scanner_is_scanning(void);
bool ble_scanner_is_resolving_gatt(void);

#ifdef __cplusplus
}
#endif
