#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <ArduinoJson.h>
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "net_services.h"
#include <Waveshare7HAL.h>

// ============================================================================
// METROSLASHOS v2.1.1 — NATIVE ESP-IDF HTTPS DUAL-OTA (esp_http_client + CRT)
// Fixes Arduino HTTPClient HTTP -1 on GitHub 302 cross-host redirects & TLS RAM!
// Checks: https://github.com/bm0x/MetroSlashOS/releases/latest/download/latest.json
// ============================================================================

namespace OtaUpdater {

static constexpr const char* CURRENT_VERSION   = "2.1.1";
static constexpr const char* GITHUB_MANIFEST   = "https://github.com/bm0x/MetroSlashOS/releases/latest/download/latest.json";
static constexpr const char* GITHUB_DIRECT_BIN = "https://github.com/bm0x/MetroSlashOS/releases/latest/download/metroslash_os.bin";

inline volatile bool g_checking = false;
inline volatile bool g_running = false;
inline volatile bool g_updateAvailable = false;
inline volatile int  g_progressPct = 0;
inline volatile bool g_dirty = false;
inline String g_latestVersion = "";
inline String g_latestUrl = GITHUB_DIRECT_BIN;
inline String g_statusText = "MetroSlashOS v2.1.1 · Toca 'BUSCAR OTA'";

inline void setStatus(const String& txt, int pct = -1) {
  g_statusText = txt;
  if (pct >= 0) g_progressPct = pct;
  g_dirty = true;
}

inline bool isVersionNewer(const String& remote, const String& local) {
  int r1 = 0, r2 = 0, r3 = 0, l1 = 0, l2 = 0, l3 = 0;
  sscanf(remote.c_str(), "%d.%d.%d", &r1, &r2, &r3);
  sscanf(local.c_str(),  "%d.%d.%d", &l1, &l2, &l3);
  if (r1 != l1) return r1 > l1;
  if (r2 != l2) return r2 > l2;
  return r3 > l3;
}

// ---- Manifest Check via Native esp_http_client_perform() (auto-follows GitHub 302!) ----
struct CheckCtx {
  String body;
};

static esp_err_t checkHttpEventHandler(esp_http_client_event_t* evt) {
  CheckCtx* ctx = (CheckCtx*)evt->user_data;
  if (evt->event_id == HTTP_EVENT_ON_DATA && ctx && evt->data && evt->data_len > 0) {
    if (ctx->body.length() + evt->data_len < 2048) {
      ctx->body.concat((const char*)evt->data, evt->data_len);
    }
  }
  return ESP_OK;
}

inline void checkTask(void*) {
  if (WiFi.status() != WL_CONNECTED) {
    setStatus("Conecta Wi-Fi para comprobar GitHub Releases", 0);
    g_checking = false;
    vTaskDelete(nullptr);
    return;
  }

  // Pause BLE scan if active so mbedTLS has ample internal SRAM
  NetServices::stopBleScan();
  setStatus("Consultando GitHub (bm0x/MetroSlashOS)...", 0);

  CheckCtx ctx;
  ctx.body.reserve(1024);

  esp_http_client_config_t cfg = {};
  cfg.url = GITHUB_MANIFEST;
  cfg.user_agent = "MetroSlashOS/2.1.1";
  cfg.timeout_ms = 15000;
  cfg.buffer_size = 2048;
  cfg.buffer_size_tx = 1024;
  cfg.max_redirection_count = 6;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.event_handler = checkHttpEventHandler;
  cfg.user_data = &ctx;

  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  if (!client) {
    setStatus("Error iniciando cliente HTTPS", 0);
    g_checking = false;
    vTaskDelete(nullptr);
    return;
  }

  esp_err_t err = esp_http_client_perform(client);
  int statusCode = esp_http_client_get_status_code(client);
  esp_http_client_cleanup(client);

  if (err == ESP_OK && statusCode == 200 && ctx.body.length() > 0) {
    JsonDocument doc;
    if (deserializeJson(doc, ctx.body) == DeserializationError::Ok) {
      String remVer = doc["version"] | "";
      String remUrl = doc["url"] | GITHUB_DIRECT_BIN;
      if (remVer.startsWith("v") || remVer.startsWith("V")) remVer = remVer.substring(1);
      g_latestVersion = remVer;
      g_latestUrl = remUrl;

      if (remVer.length() > 0 && isVersionNewer(remVer, CURRENT_VERSION)) {
        g_updateAvailable = true;
        setStatus("¡Nueva v" + remVer + " lista en GitHub! Toca INSTALAR", 0);
      } else if (remVer.length() > 0) {
        g_updateAvailable = false;
        setStatus("Al día: instalada v" + String(CURRENT_VERSION) + " (GitHub: v" + remVer + ")", 100);
      } else {
        setStatus("Manifest recibido sin versión", 0);
      }
    } else {
      setStatus("Error JSON en latest.json", 0);
    }
  } else {
    char eb[72];
    snprintf(eb, sizeof(eb), "Error HTTPS (err=%d, HTTP=%d)", (int)err, statusCode);
    setStatus(eb, 0);
  }

  g_checking = false;
  vTaskDelete(nullptr);
}

inline void checkForUpdate() {
  if (g_checking || g_running) return;
  g_checking = true;
  xTaskCreatePinnedToCore(checkTask, "ota_chk", 14336, nullptr, 1, nullptr, 0);
}

// ---- Firmware Download & Flash via Native esp_http_client_perform() ----
struct OtaStreamCtx {
  const esp_partition_t* target = nullptr;
  esp_ota_handle_t handle = 0;
  bool started = false;
  bool failed = false;
  size_t written = 0;
  int lastLoggedPct = -1;
  int64_t contentLen = 0;
};

static esp_err_t otaHttpEventHandler(esp_http_client_event_t* evt) {
  OtaStreamCtx* ctx = (OtaStreamCtx*)evt->user_data;
  if (!ctx || ctx->failed) return ESP_FAIL;

  if (evt->event_id == HTTP_EVENT_ON_HEADER) {
    if (strcasecmp(evt->header_key, "Content-Length") == 0 && evt->header_value) {
      ctx->contentLen = atoll(evt->header_value);
    }
  } else if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data && evt->data_len > 0) {
    int statusCode = esp_http_client_get_status_code(evt->client);
    if (statusCode != 200) return ESP_OK; // Ignore redirect body bytes

    const uint8_t* bytes = (const uint8_t*)evt->data;
    if (!ctx->started) {
      if (bytes[0] != 0xE9) {
        Serial.printf("[OTA] Invalid ESP32 header byte: 0x%02X\n", bytes[0]);
        ctx->failed = true;
        return ESP_FAIL;
      }
      size_t otaSz = (ctx->contentLen > 0 && (size_t)ctx->contentLen <= ctx->target->size)
                         ? (size_t)ctx->contentLen
                         : OTA_SIZE_UNKNOWN;
      if (esp_ota_begin(ctx->target, otaSz, &ctx->handle) != ESP_OK) {
        Serial.println("[OTA] esp_ota_begin failed");
        ctx->failed = true;
        return ESP_FAIL;
      }
      ctx->started = true;
    }

    if (esp_ota_write(ctx->handle, bytes, evt->data_len) != ESP_OK) {
      Serial.println("[OTA] esp_ota_write failed");
      ctx->failed = true;
      return ESP_FAIL;
    }

    ctx->written += evt->data_len;
    if (ctx->contentLen > 0) {
      int pct = (int)((ctx->written * 100ULL) / (size_t)ctx->contentLen);
      if (pct != ctx->lastLoggedPct && (pct % 10 == 0 || pct == 100)) {
        ctx->lastLoggedPct = pct;
        Serial.printf("[OTA] %d%% (%u / %lld bytes)\n", pct, (unsigned)ctx->written, (long long)ctx->contentLen);
      }
    }
  }
  return ESP_OK;
}

inline void otaTask(void* param) {
  String* urlPtr = (String*)param;
  String url = *urlPtr;
  delete urlPtr;

  if (WiFi.status() != WL_CONNECTED) {
    setStatus("Error: conecta Wi-Fi primero", 0);
    g_running = false;
    vTaskDelete(nullptr);
    return;
  }

  const esp_partition_t* target = esp_ota_get_next_update_partition(nullptr);
  if (!target) {
    setStatus("Error: sin partición OTA destino", 0);
    g_running = false;
    vTaskDelete(nullptr);
    return;
  }

  // Stop BLE scan and cleanly shut down RGB DMA BEFORE opening TLS & erasing Flash!
  // Frees 51.2 KB of internal SRAM bounce buffers for mbedTLS AND prevents screen glitches!
  NetServices::stopBleScan();
  setStatus("Instalando OTA en " + String(target->label) + " (pantalla se apaga ~25s)...", 10);
  vTaskDelay(pdMS_TO_TICKS(1400));
  BoardHAL::cleanShutdownDisplay();

  OtaStreamCtx ctx;
  ctx.target = target;

  esp_http_client_config_t cfg = {};
  cfg.url = url.c_str();
  cfg.user_agent = "MetroSlashOS/2.1.1";
  cfg.timeout_ms = 25000;
  cfg.buffer_size = 4096;
  cfg.buffer_size_tx = 1024;
  cfg.max_redirection_count = 6;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.event_handler = otaHttpEventHandler;
  cfg.user_data = &ctx;

  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  esp_err_t err = ESP_FAIL;
  int statusCode = 0;
  if (client) {
    err = esp_http_client_perform(client);
    statusCode = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
  }

  if (err == ESP_OK && statusCode == 200 && ctx.started && !ctx.failed && ctx.written > 65536) {
    if (esp_ota_end(ctx.handle) == ESP_OK) {
      esp_ota_set_boot_partition(target);
      Serial.printf("[OTA] SUCCESS! Wrote %u bytes to %s. Rebooting...\n", (unsigned)ctx.written, target->label);
      Serial.flush();
      vTaskDelay(pdMS_TO_TICKS(200));
      esp_restart();
    }
  }

  if (ctx.started) esp_ota_abort(ctx.handle);
  Serial.printf("[OTA] Aborted (err=%d, HTTP=%d, written=%u). Rebooting to current slot...\n",
                (int)err, statusCode, (unsigned)ctx.written);
  Serial.flush();
  vTaskDelay(pdMS_TO_TICKS(200));
  esp_restart();
}

inline void installLatest() {
  if (g_running || g_checking) return;
  g_running = true;
  String targetUrl = g_latestUrl.length() > 8 ? g_latestUrl : String(GITHUB_DIRECT_BIN);
  String* arg = new String(targetUrl);
  xTaskCreatePinnedToCore(otaTask, "ota_wifi", 16384, arg, 1, nullptr, 0);
}

} // namespace OtaUpdater
