#include "ms_net.h"
#include "ms_config.h"
#include "ms_hal.h"
#include "ms_gfx.h"
#include "boot_guard.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_http_server.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "nvs.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/time.h>

#define GITHUB_MANIFEST_URL "https://github.com/bm0x/MetroSlashOS/releases/latest/download/latest.json"
#define GITHUB_OS_BIN_URL   "https://github.com/bm0x/MetroSlashOS/releases/latest/download/metroslash_os.bin"
#define GITHUB_REC_BIN_URL  "https://github.com/bm0x/MetroSlashOS/releases/latest/download/metroslash_recovery.bin"
#define BBC_RSS_URL         "https://feeds.bbci.co.uk/mundo/rss.xml"

ms_net_state_t g_ms_net;
volatile bool g_ms_suspend_ui = false;
volatile bool g_ms_ui_suspended_ack = false;

static SemaphoreHandle_t s_netMutex = NULL;
static httpd_handle_t s_httpd = NULL;
static esp_netif_t* s_staNetif = NULL;

static volatile bool s_reqScan = false;
static volatile bool s_reqConnect = false;
static volatile int8_t s_reqToggle = -1;
static volatile bool s_reqOtaCheck = false;
static volatile bool s_reqOtaInstall = false;
static volatile bool s_reqOtaRec = false;
static volatile bool s_reqNews = false;
static char s_reqSsid[36];
static char s_reqPass[68];
static char s_otaUrl[192] = GITHUB_OS_BIN_URL;

static void net_lock(void)   { if (s_netMutex) xSemaphoreTake(s_netMutex, portMAX_DELAY); }
static void net_unlock(void) { if (s_netMutex) xSemaphoreGive(s_netMutex); }

static void ota_console_reset(const char* title) {
  net_lock();
  snprintf(g_ms_net.ota_ui_title, sizeof(g_ms_net.ota_ui_title), "%s", title);
  snprintf(g_ms_net.ota_ui_step, sizeof(g_ms_net.ota_ui_step), "CONECTANDO CON GITHUB RELEASES...");
  g_ms_net.ota_ui_pct = 0;
  g_ms_net.ota_ui_bytes = 0;
  g_ms_net.ota_ui_total = 0;
  g_ms_net.ota_ui_log_cnt = 0;
  g_ms_net.ota_ui_can_close = false;
  g_ms_net.ota_ui_visible = true;
  net_unlock();
}

static void ota_console_log(const char* tag, const char* msg) {
  net_lock();
  char line[76];
  snprintf(line, sizeof(line), "[%s] %s", tag, msg);
  if (g_ms_net.ota_ui_log_cnt < 6) {
    strcpy(g_ms_net.ota_ui_logs[g_ms_net.ota_ui_log_cnt++], line);
  } else {
    for (int i = 0; i < 5; i++) strcpy(g_ms_net.ota_ui_logs[i], g_ms_net.ota_ui_logs[i + 1]);
    strcpy(g_ms_net.ota_ui_logs[5], line);
  }
  net_unlock();
}

static void ota_console_prog(int pct, size_t b, size_t tot, const char* step) {
  net_lock();
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  g_ms_net.ota_ui_pct = pct;
  g_ms_net.ota_ui_bytes = b;
  g_ms_net.ota_ui_total = tot;
  if (step) snprintf(g_ms_net.ota_ui_step, sizeof(g_ms_net.ota_ui_step), "%s", step);
  net_unlock();
}

static void ensure_tls_epoch(void) {
  time_t now = time(NULL);
  if (now < 1700000000L) {
    struct timeval tv = { .tv_sec = 1796600000L, .tv_usec = 0 };
    settimeofday(&tv, NULL);
  }
}

static void apply_tz(void) {
  char tz[24];
  // POSIX TZ sign is inverted: UTC-3 is "UTC+3"
  int inv = -(int)g_ms_cfg.tz_offset;
  snprintf(tz, sizeof(tz), "UTC%+d", inv);
  setenv("TZ", tz, 1);
  tzset();
}

static void start_sntp(void) {
  apply_tz();
  if (!esp_sntp_enabled()) {
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_setservername(1, "time.google.com");
    esp_sntp_init();
  }
}

// ============================================================================
// PURE-C ESP-IDF HTTP DEVBRIDGE (/api/telemetry, /api/screenshot.bmp, /dev)
// ============================================================================
static esp_err_t http_telemetry_handler(httpd_req_t* req) {
  const esp_partition_t* run = esp_ota_get_running_partition();
  char json[512];
  snprintf(json, sizeof(json),
    "{\"os\":\"MetroSlashOS\",\"engine\":\"PURE-C\",\"lvgl\":false,\"ver\":\"%s\","
    "\"slot\":\"%s\",\"fps\":%lu,\"vsync_hz\":%lu,\"render_fps\":%lu,\"frame_us\":%lu,"
    "\"triple_fb\":%s,\"pclk_mhz\":%lu,\"bounce_lines\":%d,"
    "\"sram_free_kb\":%u,\"sram_max_kb\":%u,\"psram_free_kb\":%u,"
    "\"wifi\":%s,\"ip\":\"%s\",\"rssi\":%d,\"ntp\":%s,\"ota\":\"%s\"}",
    MS_OS_VERSION,
    run ? run->label : "ota_0",
    (unsigned long)g_ms_perf.render_fps,
    (unsigned long)g_ms_perf.vsync_hz,
    (unsigned long)g_ms_perf.render_fps,
    (unsigned long)g_ms_perf.avg_frame_us,
    g_ms_hw.triple_fb ? "true" : "false",
    (unsigned long)(g_ms_hw.active_pclk_hz / 1000000UL),
    g_ms_hw.bounce_lines,
    (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
    (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
    (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
    g_ms_net.wifi_connected ? "true" : "false",
    g_ms_net.ip,
    (int)g_ms_net.rssi,
    g_ms_net.ntp_synced ? "true" : "false",
    g_ms_net.ota_status);
  httpd_resp_set_type(req, "application/json");
  return httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t http_screenshot_handler(httpd_req_t* req) {
  const uint16_t* fb = g_ms_hw.antitear.front_fb;
  if (!fb) return httpd_resp_send_500(req);

  uint8_t hdr[66];
  memset(hdr, 0, sizeof(hdr));
  uint32_t imgBytes = MS_LCD_W * MS_LCD_H * 2;
  uint32_t fileBytes = 66 + imgBytes;
  uint32_t off = 66, dib = 40;
  int32_t w = MS_LCD_W, negH = -MS_LCD_H;
  uint16_t planes = 1, bpp = 16;
  uint32_t comp = 3, rM = 0xF800, gM = 0x07E0, bM = 0x001F;
  hdr[0] = 'B'; hdr[1] = 'M';
  memcpy(hdr + 2, &fileBytes, 4); memcpy(hdr + 10, &off, 4);
  memcpy(hdr + 14, &dib, 4); memcpy(hdr + 18, &w, 4); memcpy(hdr + 22, &negH, 4);
  memcpy(hdr + 26, &planes, 2); memcpy(hdr + 28, &bpp, 2); memcpy(hdr + 30, &comp, 4);
  memcpy(hdr + 34, &imgBytes, 4);
  memcpy(hdr + 54, &rM, 4); memcpy(hdr + 58, &gM, 4); memcpy(hdr + 62, &bM, 4);

  httpd_resp_set_type(req, "image/bmp");
  httpd_resp_send_chunk(req, (const char*)hdr, 66);
  const char* p = (const char*)fb;
  size_t rem = imgBytes;
  while (rem > 0) {
    size_t chunk = rem > 8192 ? 8192 : rem;
    if (httpd_resp_send_chunk(req, p, (ssize_t)chunk) != ESP_OK) break;
    p += chunk;
    rem -= chunk;
  }
  return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t http_dev_handler(httpd_req_t* req) {
  static const char* kHtml =
    "<!doctype html><html><head><meta charset=utf-8><title>MetroSlashOS v3.0 Pure-C</title>"
    "<style>body{background:#080808;color:#eee;font-family:monospace;padding:16px}"
    "img{max-width:100%;border:1px solid #d71921}pre{background:#121212;padding:12px}</style></head>"
    "<body><h2>METROSLASHOS v3.0 // PURE-C ENGINE (ZERO LVGL)</h2>"
    "<img id=s src=/api/screenshot.bmp><br><button onclick=\"s.src='/api/screenshot.bmp?t='+Date.now()\">CAPTURA</button>"
    "<pre id=j>...</pre><script>async function p(){j.textContent=JSON.stringify(await(await fetch('/api/telemetry')).json(),null,2);}"
    "p();setInterval(p,2000);</script></body></html>";
  httpd_resp_set_type(req, "text/html");
  return httpd_resp_send(req, kHtml, HTTPD_RESP_USE_STRLEN);
}

static void start_httpd(void) {
  if (s_httpd) return;
  httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
  cfg.core_id = 0; // Strictly Core 0!
  cfg.task_priority = 1;
  cfg.stack_size = 4096;
  if (httpd_start(&s_httpd, &cfg) == ESP_OK) {
    httpd_uri_t u1 = { .uri = "/api/telemetry",      .method = HTTP_GET, .handler = http_telemetry_handler,  .user_ctx = NULL };
    httpd_uri_t u2 = { .uri = "/api/screenshot.bmp", .method = HTTP_GET, .handler = http_screenshot_handler, .user_ctx = NULL };
    httpd_uri_t u3 = { .uri = "/dev",                .method = HTTP_GET, .handler = http_dev_handler,        .user_ctx = NULL };
    httpd_register_uri_handler(s_httpd, &u1);
    httpd_register_uri_handler(s_httpd, &u2);
    httpd_register_uri_handler(s_httpd, &u3);
    printf("[MS-NET] Pure-C DevBridge HTTP server live on Core 0\n");
  }
}

// ============================================================================
// PURE-C ESP-IDF WI-FI EVENT HANDLER
// ============================================================================
static void wifi_event_handler(void* arg, esp_event_base_t base, int32_t id, void* data) {
  (void)arg;
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
    if (g_ms_cfg.wifi_auto && g_ms_cfg.wifi_ssid[0]) esp_wifi_connect();
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    net_lock();
    g_ms_net.wifi_connected = false;
    strcpy(g_ms_net.ip, "0.0.0.0");
    g_ms_net.rssi = 0;
    snprintf(g_ms_net.status, sizeof(g_ms_net.status), "DESCONECTADO");
    net_unlock();
    if (g_ms_net.wifi_enabled && g_ms_cfg.wifi_ssid[0] && !g_ms_net.wifi_scanning) {
      esp_wifi_connect();
    }
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    ip_event_got_ip_t* ev = (ip_event_got_ip_t*)data;
    net_lock();
    g_ms_net.wifi_connected = true;
    snprintf(g_ms_net.ip, sizeof(g_ms_net.ip), IPSTR, IP2STR(&ev->ip_info.ip));
    snprintf(g_ms_net.ssid, sizeof(g_ms_net.ssid), "%s", g_ms_cfg.wifi_ssid);
    snprintf(g_ms_net.status, sizeof(g_ms_net.status), "CONECTADO (%s)", g_ms_net.ip);
    net_unlock();
    start_sntp();
    start_httpd();
    printf("[MS-NET] Wi-Fi connected! IP=%s\n", g_ms_net.ip);
  }
}

static void init_wifi_core0(void) {
  esp_netif_init();
  esp_event_loop_create_default();
  s_staNetif = esp_netif_create_default_wifi_sta();

  wifi_init_config_t wcfg = WIFI_INIT_CONFIG_DEFAULT();
  esp_wifi_init(&wcfg);

  esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL);
  esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL);

  esp_wifi_set_storage(WIFI_STORAGE_RAM); // NEVER write Flash silently from Wi-Fi driver!
  esp_wifi_set_mode(WIFI_MODE_STA);

  wifi_config_t sta = {0};
  if (g_ms_cfg.wifi_ssid[0]) {
    strncpy((char*)sta.sta.ssid, g_ms_cfg.wifi_ssid, sizeof(sta.sta.ssid) - 1);
    strncpy((char*)sta.sta.password, g_ms_cfg.wifi_pass, sizeof(sta.sta.password) - 1);
    esp_wifi_set_config(WIFI_IF_STA, &sta);
  }
  g_ms_net.wifi_enabled = true;
  esp_wifi_start();
}

static void do_wifi_scan_core0(void) {
  net_lock();
  g_ms_net.wifi_scanning = true;
  snprintf(g_ms_net.status, sizeof(g_ms_net.status), "ESCANEANDO REDES WI-FI...");
  net_unlock();

  wifi_scan_config_t sc = {0};
  if (esp_wifi_scan_start(&sc, true) == ESP_OK) {
    uint16_t num = MS_MAX_WIFI_APS;
    wifi_ap_record_t recs[MS_MAX_WIFI_APS];
    if (esp_wifi_scan_get_ap_records(&num, recs) == ESP_OK) {
      net_lock();
      g_ms_net.ap_count = 0;
      for (int i = 0; i < (int)num && g_ms_net.ap_count < MS_MAX_WIFI_APS; i++) {
        if (recs[i].ssid[0] == '\0') continue;
        ms_ap_info_t* a = &g_ms_net.aps[g_ms_net.ap_count++];
        strncpy(a->ssid, (const char*)recs[i].ssid, sizeof(a->ssid) - 1);
        a->ssid[sizeof(a->ssid) - 1] = '\0';
        a->rssi = recs[i].rssi;
        a->secured = (recs[i].authmode != WIFI_AUTH_OPEN);
      }
      net_unlock();
    }
  }
  net_lock();
  g_ms_net.wifi_scanning = false;
  snprintf(g_ms_net.status, sizeof(g_ms_net.status),
           g_ms_net.wifi_connected ? "CONECTADO (%s)" : "%d REDES ENCONTRADAS",
           g_ms_net.wifi_connected ? g_ms_net.ip : "");
  if (!g_ms_net.wifi_connected) {
    snprintf(g_ms_net.status, sizeof(g_ms_net.status), "%d REDES ENCONTRADAS", g_ms_net.ap_count);
  }
  net_unlock();
}

// ============================================================================
// PURE-C HTTPS CLIENT HELPERS (OTA CHECK, ATOMIC PSRAM OTA, BBC MUNDO RSS)
// ============================================================================
typedef struct {
  uint8_t* buf;
  size_t   cap;
  size_t   len;
  int64_t  content_len;
  int      last_pct;
  bool     show_progress;
  bool     failed;
} http_buf_ctx_t;

static esp_err_t http_buf_ev(esp_http_client_event_t* evt) {
  http_buf_ctx_t* c = (http_buf_ctx_t*)evt->user_data;
  if (!c || c->failed) return ESP_FAIL;
  if (evt->event_id == HTTP_EVENT_REDIRECT) {
    c->len = 0; c->content_len = 0; c->last_pct = -1;
  } else if (evt->event_id == HTTP_EVENT_ON_HEADER) {
    if (strcasecmp(evt->header_key, "Content-Length") == 0 && evt->header_value) {
      c->content_len = atoll(evt->header_value);
    }
  } else if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data && evt->data_len > 0) {
    if (esp_http_client_get_status_code(evt->client) != 200) return ESP_OK;
    if (c->len + (size_t)evt->data_len > c->cap) {
      if (!c->show_progress) return ESP_OK; // Truncate cleanly for text/RSS
      c->failed = true;
      return ESP_FAIL;
    }
    memcpy(c->buf + c->len, evt->data, (size_t)evt->data_len);
    c->len += (size_t)evt->data_len;
    if (c->show_progress) {
      int pct = (c->content_len > 0)
                  ? (int)((c->len * 88ULL) / (size_t)c->content_len)
                  : (int)(c->len / 18000);
      if (pct > 88) pct = 88;
      if (pct != c->last_pct) {
        c->last_pct = pct;
        ota_console_prog(pct, c->len, c->content_len > 0 ? (size_t)c->content_len : 0,
                         "DESCARGANDO A OCTAL PSRAM (FLASH INTACTA)...");
      }
    }
  }
  return ESP_OK;
}

static bool extract_json_str(const char* json, const char* key, char* out, size_t max_len) {
  char pat[48];
  snprintf(pat, sizeof(pat), "\"%s\"", key);
  const char* p = strstr(json, pat);
  if (!p) return false;
  p = strchr(p + strlen(pat), ':');
  if (!p) return false;
  p = strchr(p + 1, '"');
  if (!p) return false;
  p++;
  const char* e = strchr(p, '"');
  if (!e) return false;
  size_t n = (size_t)(e - p);
  if (n >= max_len) n = max_len - 1;
  memcpy(out, p, n);
  out[n] = '\0';
  return true;
}

static void do_ota_check_core0(void) {
  if (!g_ms_net.wifi_connected) {
    snprintf(g_ms_net.ota_status, sizeof(g_ms_net.ota_status), "CONECTA WI-FI PRIMERO");
    g_ms_net.ota_checking = false;
    return;
  }
  ensure_tls_epoch();
  snprintf(g_ms_net.ota_status, sizeof(g_ms_net.ota_status), "CONSULTANDO GITHUB RELEASES...");

  uint8_t* body = (uint8_t*)heap_caps_calloc(1, 2048, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!body) { g_ms_net.ota_checking = false; return; }

  http_buf_ctx_t ctx = { .buf = body, .cap = 2040, .len = 0, .content_len = 0, .last_pct = -1, .show_progress = false, .failed = false };
  esp_http_client_config_t cfg = {0};
  cfg.url = GITHUB_MANIFEST_URL;
  cfg.user_agent = "MetroSlashOS-C/3.0.0";
  cfg.timeout_ms = 15000;
  cfg.buffer_size = 2048;
  cfg.buffer_size_tx = 2048;
  cfg.max_redirection_count = 6;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.event_handler = http_buf_ev;
  cfg.user_data = &ctx;

  esp_http_client_handle_t cli = esp_http_client_init(&cfg);
  esp_err_t err = ESP_FAIL;
  int code = 0;
  if (cli) {
    err = esp_http_client_perform(cli);
    code = esp_http_client_get_status_code(cli);
    esp_http_client_cleanup(cli);
  }
  body[ctx.len] = '\0';

  if (err == ESP_OK && code == 200 && ctx.len > 10) {
    char ver[24] = {0}, url[192] = {0};
    extract_json_str((const char*)body, "version", ver, sizeof(ver));
    if (extract_json_str((const char*)body, "url", url, sizeof(url))) {
      snprintf(s_otaUrl, sizeof(s_otaUrl), "%s", url);
    }
    const char* v = (ver[0] == 'v' || ver[0] == 'V') ? (ver + 1) : ver;
    snprintf(g_ms_net.ota_latest_ver, sizeof(g_ms_net.ota_latest_ver), "%s", v);
    if (v[0] && strcmp(v, MS_OS_VERSION) != 0) {
      g_ms_net.ota_update_avail = true;
      snprintf(g_ms_net.ota_status, sizeof(g_ms_net.ota_status), "GITHUB: v%s DISPONIBLE! TOCA INSTALAR", v);
    } else {
      g_ms_net.ota_update_avail = false;
      snprintf(g_ms_net.ota_status, sizeof(g_ms_net.ota_status), "AL DIA: v%s (GITHUB v%s)", MS_OS_VERSION, v);
    }
  } else {
    snprintf(g_ms_net.ota_status, sizeof(g_ms_net.ota_status), "HTTPS ERR=0x%X HTTP=%d (SRAM %uK)",
             (unsigned)err, code, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
  }
  heap_caps_free(body);
  g_ms_net.ota_checking = false;
}

static void do_ota_install_core0(bool is_recovery) {
  if (!g_ms_net.wifi_connected) {
    g_ms_net.ota_running = false;
    return;
  }
  ensure_tls_epoch();

  const esp_partition_t* target = is_recovery
      ? esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL)
      : esp_ota_get_next_update_partition(NULL);
  if (!target) {
    g_ms_net.ota_running = false;
    return;
  }

  ota_console_reset(is_recovery ? "RECOVERY OTA (C PURO)" : "OTA WI-FI FLASHER (C PURO)");
  char lbuf[64];
  snprintf(lbuf, sizeof(lbuf), "DESTINO: %s (ATOMIC PSRAM STAGING)", target->label);
  ota_console_log("SYS", lbuf);
  snprintf(lbuf, sizeof(lbuf), "SRAM LIBRE: %u KB (SIN LVGL!)", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
  ota_console_log("MEM", lbuf);

  size_t stageCap = is_recovery ? (1024UL * 1024UL) : (3200UL * 1024UL);
  uint8_t* stageBuf = (uint8_t*)heap_caps_malloc(stageCap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!stageBuf) {
    ota_console_log("ERR", "NO HAY PSRAM DISPONIBLE");
    g_ms_net.ota_ui_can_close = true;
    g_ms_net.ota_running = false;
    return;
  }

  ota_console_log("NET", is_recovery ? "DESCARGANDO METROSLASH_RECOVERY.BIN..." : "DESCARGANDO METROSLASH_OS.BIN...");
  ota_console_prog(2, 0, 0, "CONECTANDO HTTPS CON GITHUB...");

  http_buf_ctx_t ctx = { .buf = stageBuf, .cap = stageCap, .len = 0, .content_len = 0, .last_pct = -1, .show_progress = true, .failed = false };
  esp_http_client_config_t cfg = {0};
  cfg.url = is_recovery ? GITHUB_REC_BIN_URL : s_otaUrl;
  cfg.user_agent = "MetroSlashOS-C/3.0.0";
  cfg.timeout_ms = 30000;
  cfg.buffer_size = 4096;
  cfg.buffer_size_tx = 2048;
  cfg.max_redirection_count = 6;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.event_handler = http_buf_ev;
  cfg.user_data = &ctx;

  esp_http_client_handle_t cli = esp_http_client_init(&cfg);
  esp_err_t err = ESP_FAIL;
  int code = 0;
  if (cli) {
    err = esp_http_client_perform(cli);
    code = esp_http_client_get_status_code(cli);
    esp_http_client_cleanup(cli);
  }

  bool ok = (err == ESP_OK && code == 200 && !ctx.failed &&
             ctx.len >= 131072 && stageBuf[0] == 0xE9 &&
             (ctx.content_len <= 0 || (int64_t)ctx.len == ctx.content_len));
  if (!ok) {
    heap_caps_free(stageBuf);
    snprintf(lbuf, sizeof(lbuf), "FALLO HTTP=%d ERR=0x%X (%u KB) - FLASH INTACTA",
             code, (unsigned)err, (unsigned)(ctx.len / 1024));
    ota_console_log("ERR", lbuf);
    ota_console_prog(0, ctx.len, 0, "ABORTADO SIN TOCAR FLASH · TOCA VOLVER");
    g_ms_net.ota_ui_can_close = true;
    g_ms_net.ota_running = false;
    return;
  }

  snprintf(lbuf, sizeof(lbuf), "IMAGEN VERIFICADA: %u KB (0xE9 OK)", (unsigned)(ctx.len / 1024));
  ota_console_log("CHK", lbuf);
  ota_console_log("FLS", "GRABANDO FLASH (~3s) Y REINICIANDO...");
  ota_console_prog(95, ctx.len, ctx.len, "ESCRIBIENDO PARTICION - NO APAGAR...");
  vTaskDelay(pdMS_TO_TICKS(1000));

  // Suspend Core 1 UI cleanly & run pure-C Boot Shutdown curtain before Flash erase!
  g_ms_ui_suspended_ack = false;
  g_ms_suspend_ui = true;
  for (int i = 0; i < 100 && !g_ms_ui_suspended_ack; i++) vTaskDelay(pdMS_TO_TICKS(10));
  ms_hal_shutdown_display(true, ms_gfx_theme(g_ms_cfg.theme_id)->accent);

  bool writeOk = false;
  if (is_recovery) {
    size_t eraseLen = (ctx.len + 4095) & ~((size_t)4095);
    writeOk = (esp_partition_erase_range(target, 0, eraseLen) == ESP_OK);
    for (size_t off = 0; writeOk && off < ctx.len; off += 4096) {
      size_t ch = (ctx.len - off > 4096) ? 4096 : (ctx.len - off);
      if (esp_partition_write(target, off, stageBuf + off, ch) != ESP_OK) writeOk = false;
    }
    if (writeOk) writeOk = boot_guard_verify_partition_image(target);
  } else {
    esp_ota_handle_t oh = 0;
    if (esp_ota_begin(target, OTA_WITH_SEQUENTIAL_WRITES, &oh) == ESP_OK) {
      writeOk = true;
      for (size_t off = 0; off < ctx.len; off += 32768) {
        size_t ch = (ctx.len - off > 32768) ? 32768 : (ctx.len - off);
        if (esp_ota_write(oh, stageBuf + off, ch) != ESP_OK) { writeOk = false; break; }
      }
      if (writeOk && esp_ota_end(oh) == ESP_OK) {
        esp_ota_set_boot_partition(target);
        const esp_partition_t* cur = esp_ota_get_running_partition();
        uint8_t oldS = (cur && cur->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1) ? 1 : 0;
        uint8_t newS = (target->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1) ? 1 : 0;
        nvs_handle_t h;
        if (nvs_open("bootcfg", NVS_READWRITE, &h) == ESP_OK) {
          nvs_set_u8(h, "prev_slot", oldS);
          nvs_set_u8(h, "ota_slot",  newS);
          nvs_set_u8(h, "boot_ok",   0);
          nvs_set_u8(h, "trial_left", 2);
          nvs_set_u8(h, "boot_fails", 0);
          nvs_commit(h);
          nvs_close(h);
        }
      } else {
        esp_ota_abort(oh);
      }
    }
  }
  heap_caps_free(stageBuf);
  vTaskDelay(pdMS_TO_TICKS(200));
  esp_restart();
}

static void do_news_fetch_core0(void) {
  if (!g_ms_net.wifi_connected) {
    snprintf(g_ms_net.news_status, sizeof(g_ms_net.news_status), "CONECTA WI-FI PARA CARGAR NOTICIAS");
    g_ms_net.news_loading = false;
    return;
  }
  ensure_tls_epoch();
  snprintf(g_ms_net.news_status, sizeof(g_ms_net.news_status), "CARGANDO BBC MUNDO (HTTPS)...");

  uint8_t* xml = (uint8_t*)heap_caps_calloc(1, 32768, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!xml) { g_ms_net.news_loading = false; return; }

  http_buf_ctx_t ctx = { .buf = xml, .cap = 32760, .len = 0, .content_len = 0, .last_pct = -1, .show_progress = false, .failed = false };
  esp_http_client_config_t cfg = {0};
  cfg.url = BBC_RSS_URL;
  cfg.user_agent = "MetroSlashOS-C/3.0.0";
  cfg.timeout_ms = 15000;
  cfg.buffer_size = 2048;
  cfg.buffer_size_tx = 1024;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.event_handler = http_buf_ev;
  cfg.user_data = &ctx;

  esp_http_client_handle_t cli = esp_http_client_init(&cfg);
  esp_err_t err = ESP_FAIL;
  if (cli) {
    err = esp_http_client_perform(cli);
    esp_http_client_cleanup(cli);
  }
  xml[ctx.len] = '\0';

  int count = 0;
  if (err == ESP_OK && ctx.len > 100) {
    const char* p = (const char*)xml;
    // Skip first <item> header before extracting news titles
    const char* item = strstr(p, "<item>");
    if (item) p = item;
    while (count < MS_MAX_NEWS) {
      const char* t0 = strstr(p, "<title>");
      if (!t0) break;
      t0 += 7;
      if (strncmp(t0, "<![CDATA[", 9) == 0) t0 += 9;
      const char* t1 = strstr(t0, "]]>");
      const char* t2 = strstr(t0, "</title>");
      const char* end = (t1 && (!t2 || t1 < t2)) ? t1 : t2;
      if (!end) break;
      size_t n = (size_t)(end - t0);
      if (n > 90) n = 90;
      net_lock();
      memcpy(g_ms_net.news_titles[count], t0, n);
      g_ms_net.news_titles[count][n] = '\0';
      net_unlock();
      count++;
      p = end + 8;
    }
  }
  net_lock();
  g_ms_net.news_count = count;
  if (count > 0) snprintf(g_ms_net.news_status, sizeof(g_ms_net.news_status), "BBC MUNDO · %d TITULARES EN VIVO", count);
  else           snprintf(g_ms_net.news_status, sizeof(g_ms_net.news_status), "ERROR HTTPS (0x%X)", (unsigned)err);
  net_unlock();

  heap_caps_free(xml);
  g_ms_net.news_loading = false;
}

// ============================================================================
// DEDICATED CORE 0 NETWORK & STORAGE ISOLATION WORKER (PRIORITY 1)
// ============================================================================
static void ms_net_core0_task(void* arg) {
  (void)arg;
  init_wifi_core0();
  uint32_t ticks = 0;

  while (true) {
    if (s_reqToggle >= 0) {
      bool en = (s_reqToggle == 1);
      s_reqToggle = -1;
      g_ms_net.wifi_enabled = en;
      if (!en) {
        esp_wifi_disconnect();
        esp_wifi_stop();
        g_ms_net.wifi_connected = false;
        strcpy(g_ms_net.ip, "0.0.0.0");
        snprintf(g_ms_net.status, sizeof(g_ms_net.status), "WI-FI APAGADO");
      } else {
        esp_wifi_start();
        snprintf(g_ms_net.status, sizeof(g_ms_net.status), "WI-FI ACTIVADO");
      }
    }
    if (s_reqConnect) {
      s_reqConnect = false;
      wifi_config_t sta = {0};
      strncpy((char*)sta.sta.ssid, s_reqSsid, sizeof(sta.sta.ssid) - 1);
      strncpy((char*)sta.sta.password, s_reqPass, sizeof(sta.sta.password) - 1);
      esp_wifi_disconnect();
      esp_wifi_set_config(WIFI_IF_STA, &sta);
      esp_wifi_connect();
      snprintf(g_ms_net.status, sizeof(g_ms_net.status), "CONECTANDO A %s...", s_reqSsid);
    }
    if (s_reqScan) {
      s_reqScan = false;
      do_wifi_scan_core0();
    }
    if (s_reqOtaCheck) {
      s_reqOtaCheck = false;
      do_ota_check_core0();
    }
    if (s_reqOtaInstall) {
      bool rec = s_reqOtaRec;
      s_reqOtaInstall = false;
      do_ota_install_core0(rec);
    }
    if (s_reqNews) {
      s_reqNews = false;
      do_news_fetch_core0();
    }

    // Periodic RSSI + NTP check every ~2s & Deferred NVS flush strictly on Core 0!
    if ((ticks % 40) == 0 && g_ms_net.wifi_connected) {
      wifi_ap_record_t ap;
      if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) g_ms_net.rssi = ap.rssi;
      time_t now = time(NULL);
      if (now > 1700000000L) g_ms_net.ntp_synced = true;
    }
    ms_cfg_flush_core0();
    ticks++;
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

void ms_net_start_core0(void) {
  memset(&g_ms_net, 0, sizeof(g_ms_net));
  strcpy(g_ms_net.ip, "0.0.0.0");
  strcpy(g_ms_net.status, "INICIANDO WI-FI (CORE 0)...");
  snprintf(g_ms_net.ota_status, sizeof(g_ms_net.ota_status), "METROSLASHOS v%s C PURO · TOCA BUSCAR", MS_OS_VERSION);
  strcpy(g_ms_net.news_status, "TOCA ACTUALIZAR PARA LEER BBC MUNDO");
  if (!s_netMutex) s_netMutex = xSemaphoreCreateMutex();
  xTaskCreatePinnedToCore(ms_net_core0_task, "ms_net_c0", 8192, NULL, 1, NULL, 0);
}

void ms_net_request_scan(void) {
  if (!g_ms_net.wifi_scanning) s_reqScan = true;
}

void ms_net_request_connect(const char* ssid, const char* pass) {
  strncpy(g_ms_cfg.wifi_ssid, ssid, sizeof(g_ms_cfg.wifi_ssid) - 1);
  strncpy(g_ms_cfg.wifi_pass, pass, sizeof(g_ms_cfg.wifi_pass) - 1);
  ms_cfg_save_deferred();
  strncpy(s_reqSsid, ssid, sizeof(s_reqSsid) - 1);
  strncpy(s_reqPass, pass, sizeof(s_reqPass) - 1);
  s_reqConnect = true;
}

void ms_net_request_wifi_toggle(bool enable) { s_reqToggle = enable ? 1 : 0; }
void ms_net_request_ota_check(void) {
  if (!g_ms_net.ota_checking && !g_ms_net.ota_running) { g_ms_net.ota_checking = true; s_reqOtaCheck = true; }
}
void ms_net_request_ota_install(bool is_recovery) {
  if (!g_ms_net.ota_running && !g_ms_net.ota_checking) {
    g_ms_net.ota_running = true;
    s_reqOtaRec = is_recovery;
    s_reqOtaInstall = true;
  }
}
void ms_net_close_ota_console(void) { g_ms_net.ota_ui_visible = false; }
void ms_net_request_news(void) {
  if (!g_ms_net.news_loading) { g_ms_net.news_loading = true; s_reqNews = true; }
}
