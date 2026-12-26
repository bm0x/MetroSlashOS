#include "ms_ota_web.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_wifi.h"

static const char *TAG = "ms_ota_web";

static httpd_handle_t     s_srv           = NULL;
static esp_netif_t       *s_ap_netif      = NULL;
static bool               s_started_ap    = false;
static ms_ota_web_state_t s_st            = {0};

static const char OTA_HTML[] =
    "<!doctype html><html><head><meta charset='utf-8'>"
    "<title>MetroSlashOS Web OTA</title>"
    "<style>body{background:#0c1016;color:#eef2f7;font-family:sans-serif;text-align:center;padding:40px}"
    "button,input{padding:12px 18px;border-radius:8px;border:1px solid #303846;background:#161b22;color:#fff;margin:8px}"
    "button{background:#2dd485;color:#0c1016;font-weight:700;cursor:pointer}</style></head><body>"
    "<h2>MetroSlashOS // MODO BOOT / FLASH</h2>"
    "<p>Selecciona tu archivo <code>metroslash_idf.bin</code>:</p>"
    "<input type='file' id='f' accept='.bin'><br><button onclick='go()'>Flashear Firmware</button>"
    "<p id='s'>Listo</p><script>async function go(){const f=document.getElementById('f').files[0];if(!f)return;"
    "document.getElementById('s').innerText='Flasheando '+f.size+' B...';"
    "const r=await fetch('/ota',{method:'POST',body:f});"
    "document.getElementById('s').innerText=await r.text();}</script></body></html>";

static esp_err_t handle_index(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, OTA_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t handle_ota_post(httpd_req_t *req)
{
    const esp_partition_t *dst = esp_ota_get_next_update_partition(NULL);
    if (!dst) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "No OTA partition");
        return ESP_FAIL;
    }

    int total = req->content_len;
    if (total <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Empty firmware");
        return ESP_FAIL;
    }

    uint8_t *buf = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) buf = malloc(4096);
    if (!buf) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "No mem");
        return ESP_FAIL;
    }

    esp_ota_handle_t ota_h = 0;
    esp_err_t err = esp_ota_begin(dst, OTA_WITH_SEQUENTIAL_WRITES, &ota_h);
    if (err != ESP_OK) {
        free(buf);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(err));
        return ESP_FAIL;
    }

    s_st.flashing     = true;
    s_st.done_ok      = false;
    s_st.progress_pct = 0;
    snprintf(s_st.status, sizeof(s_st.status), "FLASHEANDO -> %s", dst->label);

    int received = 0;
    while (received < total) {
        int want = (total - received > 4096) ? 4096 : (total - received);
        int r = httpd_req_recv(req, (char *)buf, want);
        if (r <= 0) {
            if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
            err = ESP_FAIL;
            break;
        }
        err = esp_ota_write(ota_h, buf, r);
        if (err != ESP_OK) break;
        received += r;
        s_st.progress_pct = (uint8_t)((received * 100LL) / total);
    }
    free(buf);

    if (err == ESP_OK) {
        err = esp_ota_end(ota_h);
    } else {
        (void)esp_ota_abort(ota_h);
    }

    s_st.flashing = false;
    if (err == ESP_OK && esp_ota_set_boot_partition(dst) == ESP_OK) {
        s_st.done_ok      = true;
        s_st.progress_pct = 100;
        snprintf(s_st.status, sizeof(s_st.status), "%s", "FLASH OK - PULSA REINICIAR");
        httpd_resp_sendstr(req, "Firmware flasheado OK! Reiniciando suavemente...");
        return ESP_OK;
    }

    snprintf(s_st.status, sizeof(s_st.status), "%s", "ERROR EN FLASH OTA");
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA failed");
    return ESP_FAIL;
}

static bool ensure_netif_and_optional_softap(bool has_sta_ip)
{
    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "esp_netif_init: %s", esp_err_to_name(err));
        return false;
    }
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "event_loop: %s", esp_err_to_name(err));
    }

    if (has_sta_ip) {
        return true;
    }

    /* No STA IP (e.g., booted directly into Recovery/Boot): start lightweight SoftAP on Core 0 */
    if (!s_ap_netif) {
        s_ap_netif = esp_netif_create_default_wifi_ap();
    }

    wifi_mode_t cur_mode = WIFI_MODE_NULL;
    if (esp_wifi_get_mode(&cur_mode) == ESP_ERR_WIFI_NOT_INIT) {
        wifi_init_config_t wcfg = WIFI_INIT_CONFIG_DEFAULT();
        if (esp_wifi_init(&wcfg) != ESP_OK) {
            return false;
        }
    }

    wifi_config_t ap_cfg = { 0 };
    snprintf((char *)ap_cfg.ap.ssid, sizeof(ap_cfg.ap.ssid), "%s", "MetroSlash-OTA");
    ap_cfg.ap.ssid_len       = (uint8_t)strlen("MetroSlash-OTA");
    ap_cfg.ap.channel        = 6;
    ap_cfg.ap.max_connection = 2;
    ap_cfg.ap.authmode       = WIFI_AUTH_OPEN;

    if (esp_wifi_set_mode(WIFI_MODE_AP) == ESP_OK &&
        esp_wifi_set_config(WIFI_IF_AP, &ap_cfg) == ESP_OK &&
        esp_wifi_start() == ESP_OK) {
        s_started_ap = true;
        return true;
    }
    return false;
}

esp_err_t ms_ota_web_start(const char *sta_ip)
{
    bool has_sta = (sta_ip && sta_ip[0] != '\0');
    s_st.active       = true;
    s_st.flashing     = false;
    s_st.done_ok      = false;
    s_st.progress_pct = 0;

    if (s_srv) {
        return ESP_OK;
    }

    bool net_ready = ensure_netif_and_optional_softap(has_sta);
    if (!net_ready) {
        snprintf(s_st.url, sizeof(s_st.url), "%s", "USB-C COM5 LISTO");
        snprintf(s_st.status, sizeof(s_st.status), "%s", "ESPERANDO FIRMWARE POR USB-C");
        ESP_LOGW(TAG, "Net stack unavailable, staying in USB-C Boot/Flash menu safely");
        return ESP_OK;
    }

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.core_id          = 0; /* Strictly Core 0! */
    cfg.stack_size       = 4096;
    cfg.max_uri_handlers = 4;

    esp_err_t err = httpd_start(&s_srv, &cfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "httpd_start skipped (%s) - USB-C mode active", esp_err_to_name(err));
        snprintf(s_st.url, sizeof(s_st.url), "%s", "USB-C COM5 LISTO");
        snprintf(s_st.status, sizeof(s_st.status), "%s", "ESPERANDO FIRMWARE POR USB-C");
        return ESP_OK;
    }

    const httpd_uri_t u_idx = { .uri = "/",    .method = HTTP_GET,  .handler = handle_index };
    const httpd_uri_t u_ota = { .uri = "/ota", .method = HTTP_POST, .handler = handle_ota_post };
    (void)httpd_register_uri_handler(s_srv, &u_idx);
    (void)httpd_register_uri_handler(s_srv, &u_ota);

    if (has_sta) {
        snprintf(s_st.url, sizeof(s_st.url), "http://%s/", sta_ip);
        snprintf(s_st.status, sizeof(s_st.status), "%s", "WEB OTA ACTIVO (WI-FI)");
    } else if (s_started_ap) {
        snprintf(s_st.url, sizeof(s_st.url), "%s", "AP MetroSlash-OTA -> 192.168.4.1");
        snprintf(s_st.status, sizeof(s_st.status), "%s", "WEB OTA SOFTAP + USB-C LISTOS");
    } else {
        snprintf(s_st.url, sizeof(s_st.url), "%s", "USB-C COM5 LISTO");
        snprintf(s_st.status, sizeof(s_st.status), "%s", "ESPERANDO FIRMWARE POR USB-C");
    }

    ESP_LOGI(TAG, "Boot/Flash OTA server online on Core 0 (%s)", s_st.url);
    return ESP_OK;
}

void ms_ota_web_stop(void)
{
    if (s_srv) {
        httpd_stop(s_srv);
        s_srv = NULL;
    }
    if (s_started_ap) {
        (void)esp_wifi_stop();
        s_started_ap = false;
    }
    s_st.active   = false;
    s_st.flashing = false;
}

void ms_ota_web_get_state(ms_ota_web_state_t *out)
{
    if (out) *out = s_st;
}
