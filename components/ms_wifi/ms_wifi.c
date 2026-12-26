#include "ms_wifi.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "nvs.h"

static const char *TAG = "ms_wifi";

static ms_wifi_snapshot_t s_snap = {0};
static SemaphoreHandle_t  s_lock = NULL;
static bool               s_sntp_started = false;
static bool               s_user_disconnect = false;
static bool               s_tz_task_running = false;
static int                s_retry_cnt = 0;

static void apply_tz_internal(int16_t offset_min, const char *country, bool is_auto, bool persist)
{
    if (offset_min < -720) offset_min = -720; /* UTC-12 */
    if (offset_min > 840)  offset_min = 840;  /* UTC+14 */

    /* Newlib-compatible POSIX TZ (no angle brackets; inverted sign: UTC-3 => "UTC+3") */
    int abs_m = (offset_min < 0) ? -offset_min : offset_min;
    int hh    = abs_m / 60;
    int mm    = abs_m % 60;
    char posix_tz[24];
    if (mm == 0) {
        snprintf(posix_tz, sizeof(posix_tz), "UTC%c%d", (offset_min >= 0) ? '-' : '+', hh);
    } else {
        snprintf(posix_tz, sizeof(posix_tz), "UTC%c%d:%02d", (offset_min >= 0) ? '-' : '+', hh, mm);
    }
    setenv("TZ", posix_tz, 1);
    tzset();

    char label[16];
    char sign = (offset_min >= 0) ? '+' : '-';
    if (mm == 0) {
        if (country && country[0] != '\0') {
            snprintf(label, sizeof(label), "UTC%c%d %.*s", sign, hh, 2, country);
        } else {
            snprintf(label, sizeof(label), "UTC%c%d", sign, hh);
        }
    } else {
        snprintf(label, sizeof(label), "UTC%c%d:%02d", sign, hh, mm);
    }

    if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        s_snap.tz_offset_min = offset_min;
        s_snap.tz_auto       = is_auto;
        snprintf(s_snap.tz_label, sizeof(s_snap.tz_label), "%s", label);
        xSemaphoreGive(s_lock);
    }

    if (persist) {
        nvs_handle_t h;
        if (nvs_open("ms_wifi", NVS_READWRITE, &h) == ESP_OK) {
            (void)nvs_set_i16(h, "tz_min", offset_min);
            (void)nvs_set_u8(h, "tz_auto", is_auto ? 1 : 0);
            if (country && country[0] != '\0') {
                (void)nvs_set_str(h, "tz_cc", country);
            }
            (void)nvs_commit(h);
            nvs_close(h);
        }
    }
    ESP_LOGI(TAG, "Timezone applied: %s (POSIX='%s', auto=%d)", label, posix_tz, (int)is_auto);
}

static void load_tz_nvs(void)
{
    int16_t tz_min = -180; /* Default UTC-3 */
    uint8_t tz_auto = 1;
    char cc[4] = {0};

    nvs_handle_t h;
    if (nvs_open("ms_wifi", NVS_READONLY, &h) == ESP_OK) {
        (void)nvs_get_i16(h, "tz_min", &tz_min);
        (void)nvs_get_u8(h, "tz_auto", &tz_auto);
        size_t len = sizeof(cc);
        (void)nvs_get_str(h, "tz_cc", cc, &len);
        nvs_close(h);
    }
    apply_tz_internal(tz_min, cc, tz_auto != 0, false);
}

static void auto_tz_task(void *arg)
{
    (void)arg;
    esp_http_client_config_t cfg = {
        .url = "http://ip-api.com/json/?fields=status,offset,countryCode",
        .timeout_ms = 5000,
        .buffer_size = 512,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (client) {
        if (esp_http_client_open(client, 0) == ESP_OK) {
            (void)esp_http_client_fetch_headers(client);
            char buf[256];
            int rd = esp_http_client_read(client, buf, sizeof(buf) - 1);
            if (rd > 0) {
                buf[rd] = '\0';
                const char *off_p = strstr(buf, "\"offset\":");
                if (off_p) {
                    long off_sec = strtol(off_p + 9, NULL, 10);
                    int16_t off_min = (int16_t)(off_sec / 60L);
                    char cc[4] = {0};
                    const char *cc_p = strstr(buf, "\"countryCode\":\"");
                    if (cc_p) {
                        cc_p += 15;
                        int i = 0;
                        while (i < 2 && cc_p[i] >= 'A' && cc_p[i] <= 'Z') {
                            cc[i] = cc_p[i];
                            i++;
                        }
                        cc[i] = '\0';
                    }
                    apply_tz_internal(off_min, cc, true, true);
                }
            }
            esp_http_client_close(client);
        }
        esp_http_client_cleanup(client);
    }
    s_tz_task_running = false;
    vTaskDelete(NULL);
}

static void launch_auto_tz_if_connected(void)
{
    if (s_tz_task_running || !s_snap.connected) return;
    s_tz_task_running = true;
    if (xTaskCreatePinnedToCore(auto_tz_task, "ms_tz", 4096, NULL, 3, NULL, 0) != pdPASS) {
        s_tz_task_running = false;
    }
}

static void start_sntp_once(void)
{
    if (s_sntp_started) return;
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    cfg.smooth_sync = false;
    if (esp_netif_sntp_init(&cfg) == ESP_OK) {
        s_sntp_started = true;
        ESP_LOGI(TAG, "SNTP time sync started (pool.ntp.org)");
    }
}

static void save_creds_nvs(const char *ssid, const char *pass)
{
    nvs_handle_t h;
    if (nvs_open("ms_wifi", NVS_READWRITE, &h) == ESP_OK) {
        (void)nvs_set_str(h, "ssid", ssid ? ssid : "");
        (void)nvs_set_str(h, "pass", pass ? pass : "");
        (void)nvs_commit(h);
        nvs_close(h);
    }
}

static bool load_creds_nvs(char *ssid, size_t ssid_sz, char *pass, size_t pass_sz)
{
    nvs_handle_t h;
    if (nvs_open("ms_wifi", NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    size_t slen = ssid_sz;
    size_t plen = pass_sz;
    esp_err_t e1 = nvs_get_str(h, "ssid", ssid, &slen);
    esp_err_t e2 = nvs_get_str(h, "pass", pass, &plen);
    nvs_close(h);
    if (e1 != ESP_OK || ssid[0] == '\0') {
        return false;
    }
    if (e2 != ESP_OK) {
        pass[0] = '\0';
    }
    return true;
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;

    if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        uint16_t ap_num = 0;
        esp_wifi_scan_get_ap_num(&ap_num);

        ms_wifi_ap_t aps[MS_WIFI_MAX_APS];
        memset(aps, 0, sizeof(aps));
        uint8_t ch_count[14] = {0};
        uint8_t ch_load[14]  = {0};
        uint8_t out_count    = 0;
        uint8_t best_ch      = 1;

        if (ap_num > 0) {
            uint16_t cap = (ap_num > 32) ? 32 : ap_num;
            wifi_ap_record_t *recs = heap_caps_calloc(cap, sizeof(wifi_ap_record_t),
                                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (!recs) {
                recs = calloc(cap, sizeof(wifi_ap_record_t));
            }
            if (recs) {
                if (esp_wifi_scan_get_ap_records(&cap, recs) == ESP_OK) {
                    for (uint16_t i = 0; i < cap; i++) {
                        uint8_t ch = recs[i].primary;
                        if (ch < 1 || ch > 13) ch = 1;
                        ch_count[ch]++;

                        int strength = (int)recs[i].rssi + 100;
                        if (strength < 5)  strength = 5;
                        if (strength > 70) strength = 70;
                        for (int dc = -2; dc <= 2; dc++) {
                            int c = (int)ch + dc;
                            if (c >= 1 && c <= 13) {
                                int w = (dc == 0) ? strength : ((dc == -1 || dc == 1) ? (strength * 2) / 3 : strength / 3);
                                int v = (int)ch_load[c] + (w / 2);
                                ch_load[c] = (uint8_t)(v > 100 ? 100 : v);
                            }
                        }

                        if (out_count < MS_WIFI_MAX_APS) {
                            ms_wifi_ap_t *dst = &aps[out_count++];
                            if (recs[i].ssid[0] == '\0') {
                                snprintf(dst->ssid, sizeof(dst->ssid), "%s", "<OCULTA>");
                            } else {
                                snprintf(dst->ssid, sizeof(dst->ssid), "%.*s",
                                         (int)(sizeof(dst->ssid) - 1), (const char *)recs[i].ssid);
                            }
                            dst->rssi      = recs[i].rssi;
                            dst->channel   = ch;
                            dst->auth_open = (recs[i].authmode == WIFI_AUTH_OPEN) ? 1 : 0;
                        }
                    }
                }
                free(recs);
            }
        }

        const uint8_t pref[3] = {1, 6, 11};
        uint8_t best_load = 255;
        for (int i = 0; i < 3; i++) {
            if (ch_load[pref[i]] < best_load) {
                best_load = ch_load[pref[i]];
                best_ch = pref[i];
            }
        }

        if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
            s_snap.scanning     = false;
            s_snap.ap_count     = out_count;
            s_snap.best_channel = best_ch;
            memcpy(s_snap.ch_count, ch_count, sizeof(ch_count));
            memcpy(s_snap.ch_load,  ch_load,  sizeof(ch_load));
            memcpy(s_snap.aps,      aps,      sizeof(aps));
            xSemaphoreGive(s_lock);
        }
        ESP_LOGI(TAG, "Wi-Fi scan complete: %u APs found (best CH %u)", (unsigned)ap_num, (unsigned)best_ch);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
            s_snap.connected = false;
            s_snap.ip[0] = '\0';
            if (s_user_disconnect) {
                s_snap.connecting = false;
                snprintf(s_snap.status_msg, sizeof(s_snap.status_msg), "%s", "DESCONECTADO");
            } else if (s_retry_cnt < 3) {
                s_retry_cnt++;
                s_snap.connecting = true;
                snprintf(s_snap.status_msg, sizeof(s_snap.status_msg), "REINTENTANDO (%d/3)...", s_retry_cnt);
                esp_wifi_connect();
            } else {
                s_snap.connecting = false;
                snprintf(s_snap.status_msg, sizeof(s_snap.status_msg), "%s", "ERROR DE CONEXION");
            }
            xSemaphoreGive(s_lock);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *ev = (const ip_event_got_ip_t *)data;
        s_retry_cnt = 0;
        bool want_auto_tz = false;
        if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
            s_snap.connected  = true;
            s_snap.connecting = false;
            snprintf(s_snap.ip, sizeof(s_snap.ip), IPSTR, IP2STR(&ev->ip_info.ip));
            snprintf(s_snap.status_msg, sizeof(s_snap.status_msg), "%s", "CONECTADO");
            want_auto_tz = s_snap.tz_auto;
            xSemaphoreGive(s_lock);
        }
        ESP_LOGI(TAG, "Wi-Fi STA connected, IP=" IPSTR, IP2STR(&ev->ip_info.ip));
        start_sntp_once();
        if (want_auto_tz) {
            launch_auto_tz_if_connected();
        }
    }
}

esp_err_t ms_wifi_init_core0(void)
{
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutex();
        ESP_RETURN_ON_FALSE(s_lock, ESP_ERR_NO_MEM, TAG, "mutex failed");
    }
    if (s_snap.initialized) {
        return ESP_OK;
    }

    load_tz_nvs();

    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif init failed");
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        return err;
    }
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    cfg.static_rx_buf_num  = 4;
    cfg.dynamic_rx_buf_num = 16;
    cfg.dynamic_tx_buf_num = 16;
    ESP_RETURN_ON_ERROR(esp_wifi_init(&cfg), TAG, "esp_wifi_init failed");

    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                   wifi_event_handler, NULL),
                        TAG, "wifi event reg failed");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                   wifi_event_handler, NULL),
                        TAG, "ip event reg failed");

    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "set_mode failed");
    ESP_RETURN_ON_ERROR(esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW20), TAG, "set_bw failed");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "wifi_start failed");
    ESP_RETURN_ON_ERROR(esp_wifi_set_ps(WIFI_PS_MIN_MODEM), TAG, "set_ps failed");

    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_snap.initialized  = true;
    s_snap.best_channel = 1;
    snprintf(s_snap.mac, sizeof(s_snap.mac), "%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    snprintf(s_snap.status_msg, sizeof(s_snap.status_msg), "%s", "LISTO");
    xSemaphoreGive(s_lock);

    char saved_ssid[33] = {0};
    char saved_pass[65] = {0};
    if (load_creds_nvs(saved_ssid, sizeof(saved_ssid), saved_pass, sizeof(saved_pass))) {
        ESP_LOGI(TAG, "Auto-connecting saved Wi-Fi SSID: %s", saved_ssid);
        (void)ms_wifi_connect(saved_ssid, saved_pass);
    }

    ESP_LOGI(TAG, "Pure ESP-IDF Wi-Fi STA initialized on Core %d (HT20 + PSRAM buffers)", xPortGetCoreID());
    return ESP_OK;
}

esp_err_t ms_wifi_trigger_scan(void)
{
    if (!s_snap.initialized || s_snap.scanning) {
        return ESP_OK;
    }
    wifi_scan_config_t sc = {
        .show_hidden = true,
        .scan_type   = WIFI_SCAN_TYPE_ACTIVE,
        .scan_time   = { .active = { .min = 60, .max = 120 } },
    };
    esp_err_t err = esp_wifi_scan_start(&sc, false);
    if (err == ESP_OK && s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        s_snap.scanning = true;
        xSemaphoreGive(s_lock);
    }
    return err;
}

esp_err_t ms_wifi_connect(const char *ssid, const char *password)
{
    if (!s_snap.initialized || !ssid || ssid[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }

    s_user_disconnect = true;
    (void)esp_wifi_disconnect();
    s_user_disconnect = false;
    s_retry_cnt = 0;

    wifi_config_t wc = {0};
    snprintf((char *)wc.sta.ssid, sizeof(wc.sta.ssid), "%s", ssid);
    if (password && password[0] != '\0') {
        snprintf((char *)wc.sta.password, sizeof(wc.sta.password), "%s", password);
        wc.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    } else {
        wc.sta.threshold.authmode = WIFI_AUTH_OPEN;
    }
    wc.sta.pmf_cfg.capable  = true;
    wc.sta.pmf_cfg.required = false;

    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &wc), TAG, "set_config failed");
    save_creds_nvs(ssid, password ? password : "");

    if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        s_snap.connected  = false;
        s_snap.connecting = true;
        s_snap.ip[0] = '\0';
        snprintf(s_snap.ssid, sizeof(s_snap.ssid), "%.*s", (int)(sizeof(s_snap.ssid) - 1), ssid);
        snprintf(s_snap.status_msg, sizeof(s_snap.status_msg), "%s", "CONECTANDO...");
        xSemaphoreGive(s_lock);
    }

    ESP_LOGI(TAG, "Connecting to Wi-Fi SSID='%s'...", ssid);
    return esp_wifi_connect();
}

esp_err_t ms_wifi_disconnect(void)
{
    if (!s_snap.initialized) return ESP_OK;
    s_user_disconnect = true;
    esp_err_t err = esp_wifi_disconnect();
    if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        s_snap.connected  = false;
        s_snap.connecting = false;
        s_snap.ip[0] = '\0';
        snprintf(s_snap.status_msg, sizeof(s_snap.status_msg), "%s", "DESCONECTADO");
        xSemaphoreGive(s_lock);
    }
    return err;
}

void ms_wifi_step_tz_hours(int delta_hours)
{
    int16_t cur = s_snap.tz_offset_min;
    int16_t rounded = (int16_t)((cur / 60) * 60 + delta_hours * 60);
    if (rounded < -720) rounded = 840;
    if (rounded > 840)  rounded = -720;
    apply_tz_internal(rounded, "", false, true);
}

void ms_wifi_trigger_auto_tz(void)
{
    apply_tz_internal(s_snap.tz_offset_min, "", true, true);
    launch_auto_tz_if_connected();
}

void ms_wifi_get_snapshot(ms_wifi_snapshot_t *out)
{
    if (!out) return;
    if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        if (s_snap.connected) {
            wifi_ap_record_t ap;
            if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
                s_snap.rssi = ap.rssi;
            }
        }
        time_t now = 0;
        time(&now);
        s_snap.time_synced = (now > 1700000000);
        *out = s_snap;
        xSemaphoreGive(s_lock);
    }
}
