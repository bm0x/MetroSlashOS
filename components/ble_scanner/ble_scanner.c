#include "ble_scanner.h"

#include <stdio.h>
#include <string.h>

#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "host/util/util.h"

static const char *TAG = "ble_scanner";

#define BLE_TTL_US             ((int64_t)BLE_DEVICE_TTL_MS * 1000LL)
#define BLE_AUTO_GATT_MAX_PER_SCAN 3

#if !CONFIG_BT_NIMBLE_EXT_ADV
static const struct ble_gap_disc_params s_scan_params = {
    .itvl              = 0x0060, /* 60 ms */
    .window            = 0x0030, /* 30 ms (50% duty cycle) */
    .filter_policy     = BLE_HCI_SCAN_FILT_NO_WL,
    .limited           = 0,
    .passive           = 0,      /* Active Scan -> SCAN_RSP */
    .filter_duplicates = 0,      /* Merge ADV_IND + SCAN_RSP + EMA RSSI */
};
#endif

/* Static fixed-size table: ZERO malloc/free inside discovery callbacks */
static ble_device_entry_t s_table[BLE_MAX_DEVICES];
static SemaphoreHandle_t  s_mutex         = NULL;
static bool               s_initialized   = false;
static bool               s_synced        = false;
static bool               s_scanning      = false;
static bool               s_pending_scan  = false;
static uint8_t            s_own_addr_type = BLE_OWN_ADDR_PUBLIC;

/* Smart GATT resolution state (reads 0x1800/0x2A00 + fallback 0x180A/0x2A24 & 0x2A29) */
typedef enum {
    GATT_STAGE_GAP_SVC = 0,
    GATT_STAGE_DIS_SVC = 1,
} gatt_stage_t;

static bool         s_gatt_busy      = false;
static bool         s_gatt_auto_mode = false;
static uint8_t      s_gatt_auto_rem  = 0;
static uint8_t      s_gatt_mac[6]    = {0};
static uint8_t      s_gatt_atype     = 0;
static uint16_t     s_gatt_conn_h    = BLE_HS_CONN_HANDLE_NONE;
static uint16_t     s_svc_start      = 0;
static uint16_t     s_svc_end        = 0;
static gatt_stage_t s_gatt_stage     = GATT_STAGE_GAP_SVC;
static bool         s_gatt_got_name  = false;
static uint16_t     s_dis_model_h    = 0;
static uint16_t     s_dis_mfg_h      = 0;
static char         s_dis_mfg_buf[20];

/* Bluetooth SIG Company IDs lookup table (const in Flash, zero SRAM cost) */
typedef struct {
    uint16_t    id;
    const char *name;
} ble_company_map_t;

static const ble_company_map_t s_company_table[] = {
    { 0x004C, "Apple Device"     },
    { 0x0075, "Samsung Device"   },
    { 0x0006, "Microsoft Device" },
    { 0x00E0, "Google Device"    },
    { 0x038F, "Xiaomi Device"    },
    { 0x0157, "Huawei Device"    },
    { 0x027D, "Huawei Device"    },
    { 0x0059, "Nordic Semi"      },
    { 0x02E5, "Espressif"        },
    { 0x012D, "Sony Audio"       },
    { 0x0057, "Harman / JBL"     },
    { 0x009E, "Bose Audio"       },
    { 0x01DA, "Logitech HID"     },
    { 0x0087, "Garmin Watch"     },
    { 0x00C4, "LG Electronics"   },
    { 0x0171, "Amazon Echo"      },
    { 0x000A, "Qualcomm Audio"   },
    { 0x005D, "Realtek BLE"      },
    { 0x000D, "TI BLE Sensor"    },
    { 0x01AB, "Meta / Quest"     },
    { 0x0553, "Nintendo Dev"     },
};

static size_t sanitize_ascii_copy(char *dst, size_t dst_sz, const uint8_t *src, size_t src_len)
{
    if (!dst || dst_sz == 0) return 0;
    size_t out = 0;
    size_t max_out = dst_sz - 1;
    for (size_t i = 0; i < src_len && out < max_out; i++) {
        uint8_t c = src[i];
        if (c >= 0x20 && c <= 0x7E) {
            dst[out++] = (char)c;
        }
    }
    while (out > 0 && dst[out - 1] == ' ') out--;
    dst[out] = '\0';
    return out;
}

static const char *lookup_company_name(uint16_t company_id)
{
    for (size_t i = 0; i < (sizeof(s_company_table) / sizeof(s_company_table[0])); i++) {
        if (s_company_table[i].id == company_id) {
            return s_company_table[i].name;
        }
    }
    return NULL;
}

/* Rich Protocol Payload Decoders (Apple Continuity, Microsoft Swift Pair/CDP, Samsung) */
static ble_name_source_t decode_mfg_payload(uint16_t cid, const uint8_t *mfg, uint8_t mfg_len,
                                            char *out, size_t out_sz)
{
    /* 1. Microsoft (0x0006): Swift Pair embeds REAL ASCII name inside 0xFF! */
    if (cid == 0x0006 && mfg_len >= 4) {
        if (mfg[2] == 0x03 && mfg_len > 6) {
            /* Swift Pair Beacon: bytes [6..] = Display Name */
            if (sanitize_ascii_copy(out, out_sz, &mfg[6], (size_t)(mfg_len - 6)) > 1) {
                return BLE_NAME_COMPLETE;
            }
        }
        if (mfg[2] == 0x01 && mfg_len >= 4) {
            /* Microsoft CDP (Connected Devices Platform) */
            switch (mfg[3] & 0x3F) {
                case 0x01: snprintf(out, out_sz, "%s", "Xbox One");        return BLE_NAME_MFG_FALLBACK;
                case 0x06: snprintf(out, out_sz, "%s", "Windows Phone");   return BLE_NAME_MFG_FALLBACK;
                case 0x09: snprintf(out, out_sz, "%s", "Windows PC");      return BLE_NAME_MFG_FALLBACK;
                case 0x0B: snprintf(out, out_sz, "%s", "Xbox Console");    return BLE_NAME_MFG_FALLBACK;
                case 0x0E: snprintf(out, out_sz, "%s", "Windows Laptop");  return BLE_NAME_MFG_FALLBACK;
                default:   snprintf(out, out_sz, "%s", "Windows Device");  return BLE_NAME_MFG_FALLBACK;
            }
        }
    }

    /* 2. Apple Continuity (0x004C): Decode AirPods/Beats models, iPhone/iPad, Mac, AirTag, AirPlay */
    if (cid == 0x004C && mfg_len >= 4) {
        size_t pos = 2;
        while (pos + 2 <= mfg_len) {
            uint8_t ctype = mfg[pos];
            uint8_t clen  = mfg[pos + 1];
            if (ctype == 0x07 && clen >= 3 && (pos + 5) <= mfg_len) {
                /* Proximity Pairing: 2-byte Apple Audio model ID */
                uint16_t mdl = ((uint16_t)mfg[pos + 3] << 8) | mfg[pos + 4];
                switch (mdl) {
                    case 0x0220: snprintf(out, out_sz, "%s", "AirPods");         return BLE_NAME_MFG_FALLBACK;
                    case 0x0F20: snprintf(out, out_sz, "%s", "AirPods 2");       return BLE_NAME_MFG_FALLBACK;
                    case 0x1320: snprintf(out, out_sz, "%s", "AirPods 3");       return BLE_NAME_MFG_FALLBACK;
                    case 0x0E20: snprintf(out, out_sz, "%s", "AirPods Pro");     return BLE_NAME_MFG_FALLBACK;
                    case 0x1420: snprintf(out, out_sz, "%s", "AirPods Pro 2");   return BLE_NAME_MFG_FALLBACK;
                    case 0x0A20: snprintf(out, out_sz, "%s", "AirPods Max");     return BLE_NAME_MFG_FALLBACK;
                    case 0x0620: snprintf(out, out_sz, "%s", "Beats Solo3");     return BLE_NAME_MFG_FALLBACK;
                    case 0x0B20: snprintf(out, out_sz, "%s", "Powerbeats Pro");  return BLE_NAME_MFG_FALLBACK;
                    case 0x1020: snprintf(out, out_sz, "%s", "Beats Flex");      return BLE_NAME_MFG_FALLBACK;
                    default:     snprintf(out, out_sz, "%s", "Apple Audio");     return BLE_NAME_MFG_FALLBACK;
                }
            } else if (ctype == 0x09 || ctype == 0x0A) {
                snprintf(out, out_sz, "%s", "Apple AirPlay");
                return BLE_NAME_MFG_FALLBACK;
            } else if (ctype == 0x0C) {
                snprintf(out, out_sz, "%s", "Mac / Handoff");
                return BLE_NAME_MFG_FALLBACK;
            } else if (ctype == 0x10) {
                snprintf(out, out_sz, "%s", "iPhone / iPad");
                return BLE_NAME_MFG_FALLBACK;
            } else if (ctype == 0x12) {
                snprintf(out, out_sz, "%s", "AirTag / FindMy");
                return BLE_NAME_MFG_FALLBACK;
            } else if (ctype == 0x05) {
                snprintf(out, out_sz, "%s", "Apple AirDrop");
                return BLE_NAME_MFG_FALLBACK;
            } else if (ctype == 0x02) {
                snprintf(out, out_sz, "%s", "Apple iBeacon");
                return BLE_NAME_MFG_FALLBACK;
            }
            if (clen == 0) break;
            pos += (size_t)(2 + clen);
        }
    }

    /* 3. Samsung (0x0075): Distinguish Smart TV / Galaxy / Watch / Buds */
    if (cid == 0x0075 && mfg_len >= 5) {
        if (mfg[2] == 0x42) {
            uint8_t sub = mfg[3];
            if (sub == 0x04)      { snprintf(out, out_sz, "%s", "Samsung Smart TV"); return BLE_NAME_MFG_FALLBACK; }
            if (sub == 0x01)      { snprintf(out, out_sz, "%s", "Galaxy Watch/Buds"); return BLE_NAME_MFG_FALLBACK; }
            if (sub == 0x09 || sub == 0x0C) {
                snprintf(out, out_sz, "%s", "Samsung Galaxy");
                return BLE_NAME_MFG_FALLBACK;
            }
        }
    }

    const char *cname = lookup_company_name(cid);
    if (cname) {
        snprintf(out, out_sz, "%s", cname);
        return BLE_NAME_MFG_FALLBACK;
    }
    return BLE_NAME_NONE;
}

/* Raw AD LTV parser for 16-bit Service Data (0x16) and Service UUIDs (0x02/0x03) */
static const char *decode_service_hint(const uint8_t *data, uint8_t len)
{
    size_t pos = 0;
    while (pos + 2 <= len) {
        uint8_t flen  = data[pos];
        if (flen == 0 || (pos + 1 + flen) > len) break;
        uint8_t ftype = data[pos + 1];
        if ((ftype == 0x16 || ftype == 0x02 || ftype == 0x03) && flen >= 3) {
            uint16_t uuid16 = (uint16_t)data[pos + 2] | ((uint16_t)data[pos + 3] << 8);
            switch (uuid16) {
                case 0xFE2C: return "Google Fast Pair";
                case 0xFE9F: return "Google Cast / Pair";
                case 0xFEF3: return "Google Nearby";
                case 0xFEAA: return "Google Eddystone";
                case 0xFE95: return "Xiaomi MiBeacon";
                case 0xFCD2: return "BTHome Sensor";
                case 0x1812: return "BLE HID Device";
                case 0x180D: return "Heart Rate BLE";
                case 0x184E:
                case 0x1853: return "BLE Audio Device";
                default: break;
            }
        }
        pos += (size_t)(1 + flen);
    }
    return NULL;
}

static const char *lookup_appearance_label(uint16_t appearance)
{
    switch (appearance) {
        case 0x03C1: return "BLE Keyboard";
        case 0x03C2: return "BLE Mouse";
        case 0x03C4: return "BLE Gamepad";
        case 0x0941: return "BLE Headphones";
        case 0x0942: return "BLE Speaker";
        default: {
            uint16_t cat = appearance >> 6;
            if (cat == 1)  return "BLE Phone";
            if (cat == 2)  return "BLE Computer";
            if (cat == 3)  return "BLE Watch";
            if (cat == 15) return "BLE HID Device";
            if (cat == 33 || cat == 37) return "BLE Audio";
            return NULL;
        }
    }
}

static int find_mac_locked(const uint8_t mac[6])
{
    for (int i = 0; i < BLE_MAX_DEVICES; i++) {
        if (s_table[i].in_use && memcmp(s_table[i].mac, mac, 6) == 0) {
            return i;
        }
    }
    return -1;
}

static int alloc_slot_locked(int64_t now_us)
{
    for (int i = 0; i < BLE_MAX_DEVICES; i++) {
        if (!s_table[i].in_use) return i;
    }
    for (int i = 0; i < BLE_MAX_DEVICES; i++) {
        if ((now_us - s_table[i].last_seen_us) > BLE_TTL_US) return i;
    }
    int worst = 0;
    for (int i = 1; i < BLE_MAX_DEVICES; i++) {
        if (s_table[i].rssi < s_table[worst].rssi) worst = i;
    }
    return worst;
}

static void start_next_auto_gatt(void);

/* ============================================================================
 * UNIFIED ADV / EXT_ADV PACKET PROCESSOR (Core 0, ZERO malloc/free)
 * ============================================================================ */

static void process_adv_report(const ble_addr_t *addr, int8_t rssi,
                               const uint8_t *data, uint8_t data_len,
                               bool connectable)
{
    struct ble_hs_adv_fields fields;
    memset(&fields, 0, sizeof(fields));
    if (data && data_len > 0) {
        (void)ble_hs_adv_parse_fields(&fields, data, data_len);
    }

    char resolved[BLE_NAME_MAX_LEN];
    resolved[0] = '\0';
    ble_name_source_t new_src = BLE_NAME_NONE;
    uint16_t company_id = 0;
    uint16_t appearance = fields.appearance_is_present ? fields.appearance : 0;

    /* Priority 1: AD 0x09 Complete > AD 0x08 Shortened */
    if (fields.name != NULL && fields.name_len > 0) {
        if (sanitize_ascii_copy(resolved, sizeof(resolved), fields.name, fields.name_len) > 0) {
            new_src = fields.name_is_complete ? BLE_NAME_COMPLETE : BLE_NAME_SHORTENED;
        }
    }

    /* Priority 2: AD 0xFF Manufacturer Data (Swift Pair / Apple Continuity / Samsung / SIG ID) */
    if (fields.mfg_data != NULL && fields.mfg_data_len >= 2) {
        company_id = (uint16_t)fields.mfg_data[0] | ((uint16_t)fields.mfg_data[1] << 8);
        if (new_src == BLE_NAME_NONE) {
            new_src = decode_mfg_payload(company_id, fields.mfg_data, fields.mfg_data_len,
                                         resolved, sizeof(resolved));
        }
    }

    /* Priority 3: AD 0x16 Service Data / 0x03 UUIDs (Google Fast Pair, MiBeacon, BLE HID/Audio) */
    if (new_src == BLE_NAME_NONE && data && data_len > 0) {
        const char *shint = decode_service_hint(data, data_len);
        if (shint) {
            snprintf(resolved, sizeof(resolved), "%s", shint);
            new_src = BLE_NAME_MFG_FALLBACK;
        }
    }

    /* Priority 4: AD 0x19 Appearance fallback */
    if (new_src == BLE_NAME_NONE && appearance != 0) {
        const char *aname = lookup_appearance_label(appearance);
        if (aname) {
            snprintf(resolved, sizeof(resolved), "%s", aname);
            new_src = BLE_NAME_MFG_FALLBACK;
        }
    }

    int64_t now_us = esp_timer_get_time();

    if (s_mutex && xSemaphoreTake(s_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
        int idx = find_mac_locked(addr->val);
        if (idx >= 0) {
            ble_device_entry_t *e = &s_table[idx];
            e->rssi         = (int8_t)(((int)e->rssi * 3 + (int)rssi) / 4);
            e->last_seen_us = now_us;
            e->addr_type    = addr->type;
            if (connectable) e->connectable = true;
            if (company_id != 0) e->company_id = company_id;
            if (appearance != 0) e->appearance = appearance;
            if (new_src != BLE_NAME_NONE && new_src >= e->name_src) {
                snprintf(e->name, sizeof(e->name), "%s", resolved);
                e->name_src = new_src;
            }
        } else {
            idx = alloc_slot_locked(now_us);
            ble_device_entry_t *e = &s_table[idx];
            memset(e, 0, sizeof(*e));
            memcpy(e->mac, addr->val, 6);
            e->addr_type    = addr->type;
            e->rssi         = rssi;
            e->company_id   = company_id;
            e->appearance   = appearance;
            e->last_seen_us = now_us;
            e->in_use       = true;
            e->connectable  = connectable;
            e->gatt_tried   = false;
            if (new_src != BLE_NAME_NONE) {
                snprintf(e->name, sizeof(e->name), "%s", resolved);
                e->name_src = new_src;
            } else {
                e->name[0]  = '\0';
                e->name_src = BLE_NAME_NONE;
            }
        }
        xSemaphoreGive(s_mutex);
    }
}

static void log_scan_summary(void)
{
    ble_device_entry_t snap[10];
    size_t n = ble_scanner_get_snapshot(snap, 10);
    ESP_LOGI(TAG, "=== BLE 5.0 Scan Summary (%u active devices) ===", (unsigned)n);
    for (size_t i = 0; i < n; i++) {
        const char *src_s = (snap[i].name_src == BLE_NAME_GATT_RESOLVED) ? "GATT" :
                            ((snap[i].name_src == BLE_NAME_COMPLETE) ? "FULL" :
                            ((snap[i].name_src == BLE_NAME_SHORTENED) ? "SHRT" :
                            ((snap[i].name_src == BLE_NAME_MFG_FALLBACK) ? "DECD" : "RAW")));
        ESP_LOGI(TAG, "  [%u] %02X:%02X:%02X:%02X:%02X:%02X | %4d dBm | %-20s | %s | conn=%d | cid=0x%04X",
                 (unsigned)i,
                 snap[i].mac[5], snap[i].mac[4], snap[i].mac[3],
                 snap[i].mac[2], snap[i].mac[1], snap[i].mac[0],
                 (int)snap[i].rssi,
                 snap[i].name[0] ? snap[i].name : "(unnamed)",
                 src_s, snap[i].connectable ? 1 : 0, (unsigned)snap[i].company_id);
    }
}

static int ble_gap_disc_cb(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
        case BLE_GAP_EVENT_DISC: {
            bool conn = (event->disc.event_type == BLE_HCI_ADV_RPT_EVTYPE_ADV_IND ||
                         event->disc.event_type == BLE_HCI_ADV_RPT_EVTYPE_DIR_IND);
            process_adv_report(&event->disc.addr, event->disc.rssi,
                               event->disc.data, event->disc.length_data, conn);
            break;
        }
#if CONFIG_BT_NIMBLE_EXT_ADV
        case BLE_GAP_EVENT_EXT_DISC: {
            bool conn = ((event->ext_disc.props & BLE_HCI_ADV_CONN_MASK) != 0);
            process_adv_report(&event->ext_disc.addr, event->ext_disc.rssi,
                               event->ext_disc.data, event->ext_disc.length_data, conn);
            break;
        }
#endif
        case BLE_GAP_EVENT_DISC_COMPLETE:
            s_scanning = false;
            log_scan_summary();
            /* Trigger smart post-scan GATT resolution for up to 3 connectable unnamed devices */
            s_gatt_auto_mode = true;
            s_gatt_auto_rem  = BLE_AUTO_GATT_MAX_PER_SCAN;
            start_next_auto_gatt();
            break;

        default:
            break;
    }
    return 0;
}

/* ============================================================================
 * SMART GATT NAME RESOLUTION (0x1800/0x2A00 + Fallback 0x180A/0x2A24 & 0x2A29)
 * ============================================================================ */

static void gatt_finish_and_disconnect(uint16_t conn_handle)
{
    if (conn_handle != BLE_HS_CONN_HANDLE_NONE) {
        (void)ble_gap_terminate(conn_handle, BLE_ERR_REM_USER_CONN_TERM);
    } else {
        s_gatt_busy = false;
    }
}

static void gatt_save_resolved_name(const char *clean)
{
    if (!clean || clean[0] == '\0') return;
    if (s_mutex && xSemaphoreTake(s_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        int idx = find_mac_locked(s_gatt_mac);
        if (idx >= 0) {
            snprintf(s_table[idx].name, sizeof(s_table[idx].name), "%s", clean);
            s_table[idx].name_src     = BLE_NAME_GATT_RESOLVED;
            s_table[idx].last_seen_us = esp_timer_get_time();
        }
        xSemaphoreGive(s_mutex);
    }
    s_gatt_got_name = true;
    ESP_LOGI(TAG, "GATT resolved name: '%s'", clean);
}

static int gatt_disc_svc_cb(uint16_t conn_handle, const struct ble_gatt_error *error,
                            const struct ble_gatt_svc *svc, void *arg);

static void gatt_try_dis_fallback(uint16_t conn_handle)
{
    if (s_gatt_stage == GATT_STAGE_GAP_SVC && !s_gatt_got_name) {
        s_gatt_stage  = GATT_STAGE_DIS_SVC;
        s_svc_start   = 0;
        s_svc_end     = 0;
        s_dis_model_h = 0;
        s_dis_mfg_h   = 0;
        s_dis_mfg_buf[0] = '\0';
        const ble_uuid16_t uuid_dis = BLE_UUID16_INIT(0x180A);
        int rc = ble_gattc_disc_svc_by_uuid(conn_handle, &uuid_dis.u, gatt_disc_svc_cb, NULL);
        if (rc == 0) return;
    }
    gatt_finish_and_disconnect(conn_handle);
}

static int gatt_read_model_cb(uint16_t conn_handle, const struct ble_gatt_error *error,
                              struct ble_gatt_attr *attr, void *arg)
{
    (void)arg;
    if (error->status == 0 && attr && attr->om) {
        uint8_t raw[BLE_NAME_MAX_LEN];
        uint16_t len = OS_MBUF_PKTLEN(attr->om);
        if (len >= sizeof(raw)) len = sizeof(raw) - 1;
        if (len > 0 && os_mbuf_copydata(attr->om, 0, len, raw) == 0) {
            char mdl[BLE_NAME_MAX_LEN];
            if (sanitize_ascii_copy(mdl, sizeof(mdl), raw, len) > 0) {
                char combined[BLE_NAME_MAX_LEN];
                if (s_dis_mfg_buf[0] != '\0') {
                    snprintf(combined, sizeof(combined), "%.12s %.18s", s_dis_mfg_buf, mdl);
                } else {
                    snprintf(combined, sizeof(combined), "%s", mdl);
                }
                gatt_save_resolved_name(combined);
            }
        }
    }
    if (!s_gatt_got_name && s_dis_mfg_buf[0] != '\0') {
        gatt_save_resolved_name(s_dis_mfg_buf);
    }
    gatt_finish_and_disconnect(conn_handle);
    return 0;
}

static int gatt_read_mfg_cb(uint16_t conn_handle, const struct ble_gatt_error *error,
                            struct ble_gatt_attr *attr, void *arg)
{
    (void)arg;
    if (error->status == 0 && attr && attr->om) {
        uint8_t raw[20];
        uint16_t len = OS_MBUF_PKTLEN(attr->om);
        if (len >= sizeof(raw)) len = sizeof(raw) - 1;
        if (len > 0 && os_mbuf_copydata(attr->om, 0, len, raw) == 0) {
            (void)sanitize_ascii_copy(s_dis_mfg_buf, sizeof(s_dis_mfg_buf), raw, len);
        }
    }
    if (s_dis_model_h != 0) {
        if (ble_gattc_read(conn_handle, s_dis_model_h, gatt_read_model_cb, NULL) == 0) {
            return 0;
        }
    }
    if (s_dis_mfg_buf[0] != '\0') {
        gatt_save_resolved_name(s_dis_mfg_buf);
    }
    gatt_finish_and_disconnect(conn_handle);
    return 0;
}

static int gatt_read_gap_name_cb(uint16_t conn_handle, const struct ble_gatt_error *error,
                                 struct ble_gatt_attr *attr, void *arg)
{
    (void)arg;
    if (error->status == 0 && attr && attr->om) {
        uint8_t raw[BLE_NAME_MAX_LEN];
        uint16_t len = OS_MBUF_PKTLEN(attr->om);
        if (len >= sizeof(raw)) len = sizeof(raw) - 1;
        if (len > 0 && os_mbuf_copydata(attr->om, 0, len, raw) == 0) {
            char clean[BLE_NAME_MAX_LEN];
            if (sanitize_ascii_copy(clean, sizeof(clean), raw, len) > 0) {
                gatt_save_resolved_name(clean);
                gatt_finish_and_disconnect(conn_handle);
                return 0;
            }
        }
    }
    /* GAP 0x2A00 empty or unreadable -> fallback to Device Info Service (0x180A) */
    gatt_try_dis_fallback(conn_handle);
    return 0;
}

static int gatt_disc_chr_cb(uint16_t conn_handle, const struct ble_gatt_error *error,
                            const struct ble_gatt_chr *chr, void *arg)
{
    (void)arg;
    if (s_gatt_stage == GATT_STAGE_GAP_SVC) {
        if (error->status == 0 && chr) {
            int rc = ble_gattc_read(conn_handle, chr->val_handle, gatt_read_gap_name_cb, NULL);
            if (rc != 0) gatt_try_dis_fallback(conn_handle);
            return 0;
        }
        if (error->status == BLE_HS_EDONE) {
            if (!s_gatt_got_name) gatt_try_dis_fallback(conn_handle);
            return 0;
        }
        gatt_try_dis_fallback(conn_handle);
        return 0;
    }

    /* DIS Service (0x180A) characteristic discovery */
    if (error->status == 0 && chr) {
        uint16_t u16 = ble_uuid_u16(&chr->uuid.u);
        if (u16 == 0x2A24) s_dis_model_h = chr->val_handle;
        if (u16 == 0x2A29) s_dis_mfg_h   = chr->val_handle;
        return 0;
    }
    if (error->status == BLE_HS_EDONE) {
        if (s_dis_mfg_h != 0) {
            if (ble_gattc_read(conn_handle, s_dis_mfg_h, gatt_read_mfg_cb, NULL) == 0) return 0;
        } else if (s_dis_model_h != 0) {
            if (ble_gattc_read(conn_handle, s_dis_model_h, gatt_read_model_cb, NULL) == 0) return 0;
        }
    }
    gatt_finish_and_disconnect(conn_handle);
    return 0;
}

static int gatt_disc_svc_cb(uint16_t conn_handle, const struct ble_gatt_error *error,
                            const struct ble_gatt_svc *svc, void *arg)
{
    (void)arg;
    if (error->status == 0 && svc) {
        s_svc_start = svc->start_handle;
        s_svc_end   = svc->end_handle;
        return 0;
    }
    if (error->status == BLE_HS_EDONE && s_svc_start != 0 && s_svc_end >= s_svc_start) {
        if (s_gatt_stage == GATT_STAGE_GAP_SVC) {
            const ble_uuid16_t uuid_dev_name = BLE_UUID16_INIT(0x2A00);
            int rc = ble_gattc_disc_chrs_by_uuid(conn_handle, s_svc_start, s_svc_end,
                                                 &uuid_dev_name.u, gatt_disc_chr_cb, NULL);
            if (rc != 0) gatt_try_dis_fallback(conn_handle);
        } else {
            int rc = ble_gattc_disc_all_chrs(conn_handle, s_svc_start, s_svc_end,
                                             gatt_disc_chr_cb, NULL);
            if (rc != 0) gatt_finish_and_disconnect(conn_handle);
        }
        return 0;
    }
    if (s_gatt_stage == GATT_STAGE_GAP_SVC) {
        gatt_try_dis_fallback(conn_handle);
    } else {
        gatt_finish_and_disconnect(conn_handle);
    }
    return 0;
}

static int ble_gatt_gap_cb(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
        case BLE_GAP_EVENT_CONNECT:
            if (event->connect.status == 0) {
                s_gatt_conn_h   = event->connect.conn_handle;
                s_gatt_stage    = GATT_STAGE_GAP_SVC;
                s_gatt_got_name = false;
                s_svc_start     = 0;
                s_svc_end       = 0;
                const ble_uuid16_t uuid_gap_svc = BLE_UUID16_INIT(0x1800);
                int rc = ble_gattc_disc_svc_by_uuid(s_gatt_conn_h, &uuid_gap_svc.u,
                                                    gatt_disc_svc_cb, NULL);
                if (rc != 0) gatt_finish_and_disconnect(s_gatt_conn_h);
            } else {
                s_gatt_conn_h = BLE_HS_CONN_HANDLE_NONE;
                s_gatt_busy   = false;
                if (s_gatt_auto_mode) start_next_auto_gatt();
            }
            break;

        case BLE_GAP_EVENT_DISCONNECT:
            s_gatt_conn_h = BLE_HS_CONN_HANDLE_NONE;
            s_gatt_busy   = false;
            if (s_gatt_auto_mode) start_next_auto_gatt();
            break;

        default:
            break;
    }
    return 0;
}

static void start_next_auto_gatt(void)
{
    if (!s_initialized || !s_synced || s_gatt_busy || s_scanning || s_gatt_auto_rem == 0) {
        s_gatt_auto_mode = false;
        return;
    }

    uint8_t target_mac[6] = {0};
    uint8_t target_atype  = 0;
    bool    found         = false;
    int8_t  best_rssi     = -128;

    if (s_mutex && xSemaphoreTake(s_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
        int best_idx = -1;
        for (int i = 0; i < BLE_MAX_DEVICES; i++) {
            const ble_device_entry_t *e = &s_table[i];
            if (!e->in_use || !e->connectable || e->gatt_tried) continue;
            if (e->name_src >= BLE_NAME_COMPLETE) continue;
            if (e->rssi > best_rssi) {
                best_rssi = e->rssi;
                best_idx  = i;
            }
        }
        if (best_idx >= 0) {
            s_table[best_idx].gatt_tried = true;
            memcpy(target_mac, s_table[best_idx].mac, 6);
            target_atype = s_table[best_idx].addr_type;
            found = true;
        }
        xSemaphoreGive(s_mutex);
    }

    if (!found) {
        s_gatt_auto_mode = false;
        return;
    }

    s_gatt_auto_rem--;
    memcpy(s_gatt_mac, target_mac, 6);
    s_gatt_atype = target_atype;
    s_gatt_busy  = true;

    ble_addr_t peer;
    peer.type = target_atype;
    memcpy(peer.val, target_mac, 6);

    int rc = ble_gap_connect(s_own_addr_type, &peer, 2000, NULL, ble_gatt_gap_cb, NULL);
    if (rc != 0) {
        s_gatt_busy      = false;
        s_gatt_auto_mode = false;
    } else {
        ESP_LOGI(TAG, "Auto-GATT 0x2A00/0x180A -> %02X:%02X:%02X:%02X:%02X:%02X (rssi=%d)",
                 target_mac[5], target_mac[4], target_mac[3],
                 target_mac[2], target_mac[1], target_mac[0], (int)best_rssi);
    }
}

/* ============================================================================
 * NIMBLE HOST SYNC & CORE 0 TASK LIFECYCLE
 * ============================================================================ */

static void ble_on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (rc == 0) {
        (void)ble_hs_id_infer_auto(0, &s_own_addr_type);
    }
    s_synced = true;
    ESP_LOGI(TAG, "NimBLE synced on Core %d (BLE 5.0 ExtAdv=%d, Observer+Central)",
             xPortGetCoreID(),
#if CONFIG_BT_NIMBLE_EXT_ADV
             1
#else
             0
#endif
    );
    if (s_pending_scan) {
        s_pending_scan = false;
        (void)ble_scanner_start();
    }
}

static void ble_on_reset(int reason)
{
    s_synced         = false;
    s_scanning       = false;
    s_gatt_busy      = false;
    s_gatt_auto_mode = false;
    ESP_LOGW(TAG, "NimBLE host reset reason=%d", reason);
}

static void ble_host_task_core0(void *param)
{
    (void)param;
    ESP_LOGI(TAG, "NimBLE host task running strictly on Core %d", xPortGetCoreID());
    nimble_port_run();
    vTaskDelete(NULL);
}

esp_err_t ble_scanner_init(void)
{
    if (!s_mutex) {
        s_mutex = xSemaphoreCreateMutex();
        if (!s_mutex) return ESP_ERR_NO_MEM;
    }
    if (s_initialized) return ESP_OK;

    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        memset(s_table, 0, sizeof(s_table));
        xSemaphoreGive(s_mutex);
    }

    s_synced         = false;
    s_scanning       = false;
    s_gatt_busy      = false;
    s_gatt_auto_mode = false;
    s_gatt_conn_h    = BLE_HS_CONN_HANDLE_NONE;

    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %s", esp_err_to_name(err));
        return err;
    }

    ble_hs_cfg.sync_cb  = ble_on_sync;
    ble_hs_cfg.reset_cb = ble_on_reset;

    BaseType_t ok = xTaskCreatePinnedToCore(ble_host_task_core0, "nimble_host", 4096, NULL, 5, NULL, 0);
    if (ok != pdPASS) {
        (void)nimble_port_deinit();
        return ESP_ERR_NO_MEM;
    }

    s_initialized = true;
    return ESP_OK;
}

esp_err_t ble_scanner_deinit(void)
{
    if (!s_initialized) return ESP_OK;
    s_gatt_auto_mode = false;
    (void)ble_scanner_stop();
    if (s_gatt_conn_h != BLE_HS_CONN_HANDLE_NONE) {
        (void)ble_gap_terminate(s_gatt_conn_h, BLE_ERR_REM_USER_CONN_TERM);
    }
    (void)nimble_port_stop();
    vTaskDelay(pdMS_TO_TICKS(40));
    (void)nimble_port_deinit();

    s_initialized  = false;
    s_synced       = false;
    s_scanning     = false;
    s_pending_scan = false;
    s_gatt_busy    = false;
    s_gatt_conn_h  = BLE_HS_CONN_HANDLE_NONE;

    if (s_mutex && xSemaphoreTake(s_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        memset(s_table, 0, sizeof(s_table));
        xSemaphoreGive(s_mutex);
    }
    return ESP_OK;
}

esp_err_t ble_scanner_start(void)
{
    if (!s_initialized) {
        s_pending_scan = true;
        return ble_scanner_init();
    }
    if (!s_synced) {
        s_pending_scan = true;
        return ESP_OK;
    }
    s_gatt_auto_mode = false;
    if (s_gatt_busy) {
        (void)ble_gap_conn_cancel();
        if (s_gatt_conn_h != BLE_HS_CONN_HANDLE_NONE) {
            (void)ble_gap_terminate(s_gatt_conn_h, BLE_ERR_REM_USER_CONN_TERM);
        }
        s_gatt_busy = false;
    }
    if (s_scanning) return ESP_OK;

    /* Reset gatt_tried flags on fresh manual scan so newly woken devices get queried */
    if (s_mutex && xSemaphoreTake(s_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
        for (int i = 0; i < BLE_MAX_DEVICES; i++) {
            s_table[i].gatt_tried = false;
        }
        xSemaphoreGive(s_mutex);
    }

#if CONFIG_BT_NIMBLE_EXT_ADV
    /* BLE 5.0 Extended Active Scan: captures BOTH legacy 31B + extended 254B packets! */
    struct ble_gap_ext_disc_params uncoded = {
        .itvl    = 0x0060, /* 60 ms */
        .window  = 0x0030, /* 30 ms (50% duty cycle) */
        .passive = 0,      /* Active scan -> SCAN_RSP */
    };
    int rc = ble_gap_ext_disc(s_own_addr_type, 800, 0, 0,
                              BLE_HCI_SCAN_FILT_NO_WL, 0,
                              &uncoded, NULL, ble_gap_disc_cb, NULL);
#else
    int rc = ble_gap_disc(s_own_addr_type, 8000, &s_scan_params, ble_gap_disc_cb, NULL);
#endif
    if (rc != 0 && rc != BLE_HS_EALREADY) {
        ESP_LOGW(TAG, "ble_gap_disc/ext_disc failed rc=%d", rc);
        return ESP_FAIL;
    }
    s_scanning = true;
    return ESP_OK;
}

esp_err_t ble_scanner_stop(void)
{
    if (!s_initialized || !s_scanning) {
        s_scanning = false;
        return ESP_OK;
    }
    int rc = ble_gap_disc_cancel();
    s_scanning = false;
    return (rc == 0 || rc == BLE_HS_EALREADY) ? ESP_OK : ESP_FAIL;
}

size_t ble_scanner_get_snapshot(ble_device_entry_t *out_buf, size_t max_items)
{
    if (!out_buf || max_items == 0 || !s_mutex) return 0;

    int64_t now_us = esp_timer_get_time();
    ble_device_entry_t tmp[BLE_MAX_DEVICES];
    size_t count = 0;

    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(15)) != pdTRUE) return 0;
    for (int i = 0; i < BLE_MAX_DEVICES; i++) {
        if (!s_table[i].in_use) continue;
        if ((now_us - s_table[i].last_seen_us) > BLE_TTL_US) {
            s_table[i].in_use = false;
            continue;
        }
        tmp[count++] = s_table[i];
    }
    xSemaphoreGive(s_mutex);

    for (size_t i = 0; i < count; i++) {
        for (size_t j = i + 1; j < count; j++) {
            if (tmp[j].rssi > tmp[i].rssi) {
                ble_device_entry_t sw = tmp[i];
                tmp[i] = tmp[j];
                tmp[j] = sw;
            }
        }
    }

    size_t n = (count > max_items) ? max_items : count;
    if (n > 0) memcpy(out_buf, tmp, n * sizeof(ble_device_entry_t));
    return n;
}

esp_err_t ble_scanner_resolve_gatt_name(const uint8_t mac[6], uint8_t addr_type)
{
    if (!mac || !s_initialized || !s_synced) return ESP_ERR_INVALID_STATE;
    if (s_gatt_busy) return ESP_ERR_INVALID_STATE;

    s_gatt_auto_mode = false;
    (void)ble_scanner_stop();

    memcpy(s_gatt_mac, mac, 6);
    s_gatt_atype = addr_type;
    s_gatt_busy  = true;

    ble_addr_t peer;
    peer.type = addr_type;
    memcpy(peer.val, mac, 6);

    int rc = ble_gap_connect(s_own_addr_type, &peer, 2500, NULL, ble_gatt_gap_cb, NULL);
    if (rc != 0) {
        ESP_LOGW(TAG, "ble_gap_connect failed rc=%d", rc);
        s_gatt_busy = false;
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "Manual GATT 0x2A00/0x180A -> %02X:%02X:%02X:%02X:%02X:%02X",
             mac[5], mac[4], mac[3], mac[2], mac[1], mac[0]);
    return ESP_OK;
}

bool ble_scanner_is_initialized(void)    { return s_initialized; }
bool ble_scanner_is_scanning(void)       { return s_scanning; }
bool ble_scanner_is_resolving_gatt(void) { return s_gatt_busy; }
