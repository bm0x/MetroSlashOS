#include "ms_ble.h"
#include "ble_scanner.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "nvs.h"

static const char *TAG = "ms_ble";

typedef struct {
    char    addr[18];
    char    name[22];
    uint8_t is_custom;
} ble_db_entry_t;

typedef struct {
    uint32_t       magic;
    uint8_t        count;
    ble_db_entry_t entries[MS_BLE_DB_MAX];
} ble_db_blob_t;

#define BLE_DB_MAGIC 0x424C4442UL /* "BLDB" */

static SemaphoreHandle_t s_db_lock = NULL;
static ble_db_blob_t    *s_db      = NULL;

static void db_load_locked(void)
{
    if (!s_db) {
        s_db = heap_caps_calloc(1, sizeof(ble_db_blob_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_db) s_db = calloc(1, sizeof(ble_db_blob_t));
        if (!s_db) return;
    }
    nvs_handle_t h;
    if (nvs_open("ms_ble_db", NVS_READONLY, &h) == ESP_OK) {
        size_t sz = sizeof(ble_db_blob_t);
        if (nvs_get_blob(h, "devs", s_db, &sz) != ESP_OK ||
            s_db->magic != BLE_DB_MAGIC || s_db->count > MS_BLE_DB_MAX) {
            memset(s_db, 0, sizeof(*s_db));
            s_db->magic = BLE_DB_MAGIC;
        }
        nvs_close(h);
    } else {
        memset(s_db, 0, sizeof(*s_db));
        s_db->magic = BLE_DB_MAGIC;
    }
}

static void db_save_locked(void)
{
    if (!s_db) return;
    s_db->magic = BLE_DB_MAGIC;
    nvs_handle_t h;
    if (nvs_open("ms_ble_db", NVS_READWRITE, &h) == ESP_OK) {
        (void)nvs_set_blob(h, "devs", s_db, sizeof(ble_db_blob_t));
        (void)nvs_commit(h);
        nvs_close(h);
    }
}

static const ble_db_entry_t *db_find_locked(const char *addr)
{
    if (!s_db || !addr) return NULL;
    for (uint8_t i = 0; i < s_db->count; i++) {
        if (strcmp(s_db->entries[i].addr, addr) == 0) {
            return &s_db->entries[i];
        }
    }
    return NULL;
}

static void db_upsert_locked(const char *addr, const char *name, bool is_custom)
{
    if (!s_db || !addr || !name || name[0] == '\0') return;
    for (uint8_t i = 0; i < s_db->count; i++) {
        if (strcmp(s_db->entries[i].addr, addr) == 0) {
            if (!is_custom && s_db->entries[i].is_custom) return;
            if (strcmp(s_db->entries[i].name, name) != 0 || s_db->entries[i].is_custom != (uint8_t)is_custom) {
                snprintf(s_db->entries[i].name, sizeof(s_db->entries[i].name), "%.21s", name);
                s_db->entries[i].is_custom = is_custom ? 1 : 0;
                db_save_locked();
            }
            return;
        }
    }
    uint8_t slot = s_db->count;
    if (slot >= MS_BLE_DB_MAX) {
        slot = 0;
        for (uint8_t i = 0; i < MS_BLE_DB_MAX; i++) {
            if (!s_db->entries[i].is_custom) { slot = i; break; }
        }
    } else {
        s_db->count++;
    }
    snprintf(s_db->entries[slot].addr, sizeof(s_db->entries[slot].addr), "%.17s", addr);
    snprintf(s_db->entries[slot].name, sizeof(s_db->entries[slot].name), "%.21s", name);
    s_db->entries[slot].is_custom = is_custom ? 1 : 0;
    db_save_locked();
}

static void ensure_db_init(void)
{
    if (!s_db_lock) {
        s_db_lock = xSemaphoreCreateMutex();
        if (s_db_lock && xSemaphoreTake(s_db_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
            db_load_locked();
            xSemaphoreGive(s_db_lock);
        }
    }
}

esp_err_t ms_ble_set_enabled(bool enable)
{
    ensure_db_init();
    if (enable) {
        esp_err_t err = ble_scanner_init();
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "Bluetooth 5.0 LE enabled on demand via ble_scanner (Core 0)");
        }
        return err;
    } else {
        esp_err_t err = ble_scanner_deinit();
        ESP_LOGI(TAG, "Bluetooth 5.0 LE disabled (0 KB overhead)");
        return err;
    }
}

esp_err_t ms_ble_start_scan(void)
{
    ensure_db_init();
    return ble_scanner_start();
}

esp_err_t ms_ble_resolve_gatt(const uint8_t mac[6], uint8_t addr_type)
{
    ensure_db_init();
    return ble_scanner_resolve_gatt_name(mac, addr_type);
}

esp_err_t ms_ble_rename_device(const char *addr, const char *custom_name)
{
    ensure_db_init();
    if (!addr || addr[0] == '\0' || !custom_name || custom_name[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_db_lock && xSemaphoreTake(s_db_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        db_upsert_locked(addr, custom_name, true);
        xSemaphoreGive(s_db_lock);
    }
    ESP_LOGI(TAG, "BLE DB saved alias: %s -> '%s'", addr, custom_name);
    return ESP_OK;
}

void ms_ble_get_snapshot(ms_ble_snapshot_t *out)
{
    ensure_db_init();
    if (!out) return;
    memset(out, 0, sizeof(*out));

    bool init  = ble_scanner_is_initialized();
    bool scan  = ble_scanner_is_scanning();
    bool gatt  = ble_scanner_is_resolving_gatt();

    out->enabled        = init;
    out->scanning       = scan;
    out->resolving_gatt = gatt;
    out->db_count       = s_db ? s_db->count : 0;

    if (!init) {
        snprintf(out->status_msg, sizeof(out->status_msg), "%s", "APAGADO (BAJO DEMANDA)");
        return;
    }

    ble_device_entry_t raw[MS_BLE_MAX_DEVS];
    size_t n = ble_scanner_get_snapshot(raw, MS_BLE_MAX_DEVS);
    out->dev_count = (uint8_t)n;

    if (s_db_lock && xSemaphoreTake(s_db_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        for (size_t i = 0; i < n; i++) {
            ms_ble_dev_t *d = &out->devs[i];
            memcpy(d->mac, raw[i].mac, 6);
            d->addr_type   = raw[i].addr_type;
            d->appearance  = raw[i].appearance;
            d->rssi        = raw[i].rssi;
            d->connectable = raw[i].connectable;
            snprintf(d->addr, sizeof(d->addr), "%02X:%02X:%02X:%02X:%02X:%02X",
                     raw[i].mac[5], raw[i].mac[4], raw[i].mac[3],
                     raw[i].mac[2], raw[i].mac[1], raw[i].mac[0]);

            /* Map ble_name_source_t -> UI name source + merge NVS custom alias DB */
            const ble_db_entry_t *db_ent = db_find_locked(d->addr);
            if (db_ent && db_ent->is_custom) {
                snprintf(d->name, sizeof(d->name), "%.21s", db_ent->name);
                d->name_src = MS_BLE_NAME_CUSTOM;
            } else if (raw[i].name_src == BLE_NAME_GATT_RESOLVED && raw[i].name[0]) {
                snprintf(d->name, sizeof(d->name), "%.21s", raw[i].name);
                d->name_src = MS_BLE_NAME_GATT;
                db_upsert_locked(d->addr, raw[i].name, false);
            } else if ((raw[i].name_src == BLE_NAME_COMPLETE || raw[i].name_src == BLE_NAME_SHORTENED) && raw[i].name[0]) {
                snprintf(d->name, sizeof(d->name), "%.21s", raw[i].name);
                d->name_src = MS_BLE_NAME_ADV;
                db_upsert_locked(d->addr, raw[i].name, false);
            } else if (db_ent && db_ent->name[0]) {
                snprintf(d->name, sizeof(d->name), "%.21s", db_ent->name);
                d->name_src = MS_BLE_NAME_ADV;
            } else if (raw[i].name_src == BLE_NAME_MFG_FALLBACK && raw[i].name[0]) {
                snprintf(d->name, sizeof(d->name), "%.21s", raw[i].name);
                d->name_src = MS_BLE_NAME_VENDOR;
            } else {
                snprintf(d->name, sizeof(d->name), "BLE %02X:%02X", raw[i].mac[1], raw[i].mac[0]);
                d->name_src = MS_BLE_NAME_NONE;
            }
        }
        out->db_count = s_db ? s_db->count : 0;
        xSemaphoreGive(s_db_lock);
    }

    if (gatt) {
        snprintf(out->status_msg, sizeof(out->status_msg), "%s", "RESOLVIENDO GATT 0x2A00...");
    } else if (scan) {
        snprintf(out->status_msg, sizeof(out->status_msg), "ESCANEANDO (%u DISP)", (unsigned)n);
    } else {
        snprintf(out->status_msg, sizeof(out->status_msg), "ACTIVO (%u DISP | DB:%u)",
                 (unsigned)n, (unsigned)out->db_count);
    }
}
