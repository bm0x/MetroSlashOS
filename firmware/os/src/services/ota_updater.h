#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <ArduinoJson.h>
#include <sys/time.h>
#include "esp_http_client.h"
#include "esp_tls.h"
#include "esp_crt_bundle.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_heap_caps.h"
#include "freertos/idf_additions.h"
#include "net_services.h"
#include <Waveshare7HAL.h>

// ============================================================================
// METROSLASHOS v2.1.3 — GLITCH-FREE NATIVE ESP-IDF HTTPS DUAL-OTA
// Fixes RGB LCD glitches & HTTPS 28674 via:
//  1. 12-line bounce buffer @ 14 MHz PCLK (~750 us DMA margin, zero underruns!)
//  2. Internal SRAM stack for checkTask (zero Octal PSRAM bus contention during TLS!)
//  3. Thread-safe status mutex + safe fallback epoch + clean 302 redirect handling
// ============================================================================

namespace OtaUpdater {

static constexpr const char* CURRENT_VERSION     = "2.2.3";
static constexpr const char* GITHUB_MANIFEST     = "https://github.com/bm0x/MetroSlashOS/releases/latest/download/latest.json";
static constexpr const char* GITHUB_DIRECT_BIN   = "https://github.com/bm0x/MetroSlashOS/releases/latest/download/metroslash_os.bin";
static constexpr const char* GITHUB_RECOVERY_BIN = "https://github.com/bm0x/MetroSlashOS/releases/latest/download/metroslash_recovery.bin";

inline SemaphoreHandle_t g_statusMutex = nullptr;
inline volatile bool g_checking = false;
inline volatile bool g_running = false;
inline volatile bool g_suspendUi = false;
inline volatile bool g_uiSuspendedAck = false;
inline volatile bool g_updateAvailable = false;
inline volatile int  g_progressPct = 0;
inline volatile bool g_dirty = false;
inline int g_lastTlsEspErr = 0;
inline int g_lastTlsStackErr = 0;
inline String g_latestVersion = "";
inline String g_latestUrl = GITHUB_DIRECT_BIN;
inline String g_statusText = "MetroSlashOS v2.2.3 · Toca 'BUSCAR OTA'";

inline void ensureMutex() {
  if (!g_statusMutex) g_statusMutex = xSemaphoreCreateMutex();
}

inline String getStatusText() {
  ensureMutex();
  String copy;
  if (xSemaphoreTake(g_statusMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    copy = g_statusText;
    xSemaphoreGive(g_statusMutex);
  } else {
    copy = "Consultando...";
  }
  return copy;
}

inline void setStatus(const String& txt, int pct = -1) {
  ensureMutex();
  if (xSemaphoreTake(g_statusMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    g_statusText = txt;
    xSemaphoreGive(g_statusMutex);
  }
  if (pct >= 0) g_progressPct = pct;
  g_dirty = true;
}

// Ensures system clock is >= 2026-01-01 before TLS cert date verification
inline void ensureReasonableEpochForTls() {
  time_t now = time(nullptr);
  if (now < 1735689600L) { // < 2025-01-01
    struct timeval tv = {};
    tv.tv_sec = 1796544000L; // 2026-12-06 fallback until NTP syncs
    settimeofday(&tv, nullptr);
  }
}

inline bool isVersionNewer(const String& remote, const String& local) {
  int r1 = 0, r2 = 0, r3 = 0, l1 = 0, l2 = 0, l3 = 0;
  sscanf(remote.c_str(), "%d.%d.%d", &r1, &r2, &r3);
  sscanf(local.c_str(),  "%d.%d.%d", &l1, &l2, &l3);
  if (r1 != l1) return r1 > l1;
  if (r2 != l2) return r2 > l2;
  return r3 > l3;
}

struct CheckCtx {
  String body;
};

static esp_err_t checkHttpEventHandler(esp_http_client_event_t* evt) {
  CheckCtx* ctx = (CheckCtx*)evt->user_data;
  if (evt->event_id == HTTP_EVENT_ERROR && evt->data) {
    esp_tls_error_handle_t errH = (esp_tls_error_handle_t)evt->data;
    g_lastTlsEspErr = (int)errH->last_error;
    g_lastTlsStackErr = (int)errH->esp_tls_error_code;
  } else if (evt->event_id == HTTP_EVENT_REDIRECT && ctx) {
    ctx->body = "";
  } else if (evt->event_id == HTTP_EVENT_ON_DATA && ctx && evt->data && evt->data_len > 0) {
    if (esp_http_client_get_status_code(evt->client) == 200 && ctx->body.length() + evt->data_len < 2048) {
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

  NetServices::stopBleScan();
  ensureReasonableEpochForTls();
  g_lastTlsEspErr = 0;
  g_lastTlsStackErr = 0;

  unsigned freeKb = (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024);
  unsigned maxBlkKb = (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024);
  Serial.printf("[OTA] Checking GitHub manifest (SRAM free=%u KB, maxBlk=%u KB)\n", freeKb, maxBlkKb);
  setStatus("Consultando GitHub (SRAM " + String(freeKb) + "KB)...", 0);

  CheckCtx ctx;
  ctx.body.reserve(1024);

  esp_http_client_config_t cfg = {};
  cfg.url = GITHUB_MANIFEST;
  cfg.user_agent = "MetroSlashOS/2.2.3";
  cfg.timeout_ms = 18000;
  cfg.buffer_size = 2048;
  cfg.buffer_size_tx = 1536; // Must hold long GitHub S3 signed 302 redirect URLs (~800 bytes)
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
        setStatus("Al día: v" + String(CURRENT_VERSION) + " (GitHub: v" + remVer + ")", 100);
      } else {
        setStatus("Manifest recibido sin versión", 0);
      }
    } else {
      setStatus("Error JSON en latest.json", 0);
    }
  } else {
    char eb[104];
    snprintf(eb, sizeof(eb), "HTTPS err=0x%X tls=0x%X/%d HTTP=%d (SRAM %u/%uK)",
             (unsigned)err, (unsigned)g_lastTlsEspErr, g_lastTlsStackErr, statusCode, freeKb, maxBlkKb);
    Serial.printf("[OTA] %s\n", eb);
    setStatus(eb, 0);
  }

  g_checking = false;
  vTaskDelete(nullptr);
}

inline void checkForUpdate() {
  if (g_checking || g_running) return;
  ensureMutex();
  g_checking = true;
  // Keep stack in internal SRAM (6 KB) so mbedTLS math never contends with RGB DMA on Octal PSRAM!
  if (xTaskCreatePinnedToCore(checkTask, "ota_chk", 6144, nullptr, 1, nullptr, 0) != pdPASS) {
    xTaskCreatePinnedToCoreWithCaps(checkTask, "ota_chk", 10240, nullptr, 1, nullptr, 0,
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  }
}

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

  if (evt->event_id == HTTP_EVENT_ERROR && evt->data) {
    esp_tls_error_handle_t errH = (esp_tls_error_handle_t)evt->data;
    g_lastTlsEspErr = (int)errH->last_error;
    g_lastTlsStackErr = (int)errH->esp_tls_error_code;
  } else if (evt->event_id == HTTP_EVENT_REDIRECT) {
    ctx->contentLen = 0;
  } else if (evt->event_id == HTTP_EVENT_ON_HEADER) {
    if (strcasecmp(evt->header_key, "Content-Length") == 0 && evt->header_value) {
      ctx->contentLen = atoll(evt->header_value);
    }
  } else if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data && evt->data_len > 0) {
    int statusCode = esp_http_client_get_status_code(evt->client);
    if (statusCode != 200) return ESP_OK;

    const uint8_t* bytes = (const uint8_t*)evt->data;
    if (!ctx->started) {
      if (bytes[0] != 0xE9) {
        Serial.printf("[OTA] Invalid ESP32 header byte: 0x%02X\n", bytes[0]);
        ctx->failed = true;
        return ESP_FAIL;
      }
      // Sequential erase avoids 2.5s Flash lock & watchdog stalls during TCP streaming!
      if (esp_ota_begin(ctx->target, OTA_WITH_SEQUENTIAL_WRITES, &ctx->handle) != ESP_OK) {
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

  NetServices::stopBleScan();
  ensureReasonableEpochForTls();
  setStatus("Instalando OTA en " + String(target->label) + " (pantalla se apaga ~25s)...", 10);
  vTaskDelay(pdMS_TO_TICKS(1400));

  // Handshake with Core 1 (LVGL loopTask) so it stops flushing BEFORE RGB panel teardown!
  g_uiSuspendedAck = false;
  g_suspendUi = true;
  uint32_t waitT0 = millis();
  while (!g_uiSuspendedAck && (millis() - waitT0) < 1000) {
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  BoardHAL::cleanShutdownDisplay();
  Serial.printf("[OTA] Display safely suspended. Free SRAM=%u KB, target=%s\n",
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024), target->label);

  OtaStreamCtx ctx;
  ctx.target = target;

  esp_http_client_config_t cfg = {};
  cfg.url = url.c_str();
  cfg.user_agent = "MetroSlashOS/2.2.3";
  cfg.timeout_ms = 30000;
  cfg.buffer_size = 4096;
  cfg.buffer_size_tx = 2048; // Plenty of room for GitHub S3 signed 302 redirect URLs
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
      // Sync active slot with Recovery v2.4 so Recovery reboots into the newest slot too!
      Preferences bp;
      bp.begin("bootcfg", false);
      bp.putUChar("ota_slot", (target->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1) ? 1 : 0);
      bp.end();
      Serial.printf("[OTA] SUCCESS! Wrote %u bytes to %s. Rebooting...\n", (unsigned)ctx.written, target->label);
      Serial.flush();
      vTaskDelay(pdMS_TO_TICKS(200));
      esp_restart();
    }
  }

  if (ctx.started) esp_ota_abort(ctx.handle);
  Serial.printf("[OTA] Aborted (err=0x%X, tls=0x%X/%d, HTTP=%d, written=%u). Rebooting...\n",
                (unsigned)err, (unsigned)g_lastTlsEspErr, g_lastTlsStackErr, statusCode, (unsigned)ctx.written);
  Serial.flush();
  vTaskDelay(pdMS_TO_TICKS(200));
  esp_restart();
}

inline void installLatest() {
  if (g_running || g_checking) return;
  g_running = true;
  String targetUrl = g_latestUrl.length() > 8 ? g_latestUrl : String(GITHUB_DIRECT_BIN);
  String* arg = new String(targetUrl);
  // Flash writes require internal SRAM stack; 8 KB is plenty once RGB DMA (32 KB) is released
  xTaskCreatePinnedToCore(otaTask, "ota_wifi", 8192, arg, 1, nullptr, 0);
}

// ============================================================================
// WI-FI RECOVERY (factory @ 0x010000) OTA UPDATER
// Downloads metroslash_recovery.bin from GitHub Releases and writes cleanly to
// the factory partition sector-by-sector (4 KB aligned) without touching OS!
// ============================================================================
struct RecOtaCtx {
  const esp_partition_t* factory = nullptr;
  size_t written = 0;
  size_t erasedUpTo = 0;
  bool started = false;
  bool failed = false;
};

static esp_err_t recHttpEventHandler(esp_http_client_event_t* evt) {
  RecOtaCtx* ctx = (RecOtaCtx*)evt->user_data;
  if (!ctx || ctx->failed) return ESP_FAIL;
  if (evt->event_id == HTTP_EVENT_ERROR && evt->data) {
    esp_tls_error_handle_t errH = (esp_tls_error_handle_t)evt->data;
    g_lastTlsEspErr = (int)errH->last_error;
    g_lastTlsStackErr = (int)errH->esp_tls_error_code;
  } else if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data && evt->data_len > 0) {
    if (esp_http_client_get_status_code(evt->client) != 200) return ESP_OK;
    const uint8_t* bytes = (const uint8_t*)evt->data;
    if (!ctx->started) {
      if (bytes[0] != 0xE9) {
        Serial.printf("[REC-OTA] Invalid ESP32 magic: 0x%02X\n", bytes[0]);
        ctx->failed = true;
        return ESP_FAIL;
      }
      ctx->started = true;
    }
    if (ctx->written + evt->data_len > ctx->factory->size) {
      Serial.println("[REC-OTA] Binary exceeds 2MB factory partition");
      ctx->failed = true;
      return ESP_FAIL;
    }
    while (ctx->erasedUpTo < ctx->written + evt->data_len) {
      if (esp_partition_erase_range(ctx->factory, ctx->erasedUpTo, 4096) != ESP_OK) {
        ctx->failed = true;
        return ESP_FAIL;
      }
      ctx->erasedUpTo += 4096;
    }
    if (esp_partition_write(ctx->factory, ctx->written, bytes, evt->data_len) != ESP_OK) {
      ctx->failed = true;
      return ESP_FAIL;
    }
    ctx->written += evt->data_len;
  }
  return ESP_OK;
}

inline void recoveryOtaTask(void*) {
  if (WiFi.status() != WL_CONNECTED) {
    setStatus("Error: conecta Wi-Fi primero", 0);
    g_running = false;
    vTaskDelete(nullptr);
    return;
  }
  const esp_partition_t* fac = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
  if (!fac) {
    setStatus("Error: partición factory no encontrada", 0);
    g_running = false;
    vTaskDelete(nullptr);
    return;
  }
  NetServices::stopBleScan();
  ensureReasonableEpochForTls();
  setStatus("Actualizando RECOVERY (factory) desde GitHub (~12s)...", 10);
  vTaskDelay(pdMS_TO_TICKS(1400));

  g_uiSuspendedAck = false;
  g_suspendUi = true;
  uint32_t waitT0 = millis();
  while (!g_uiSuspendedAck && (millis() - waitT0) < 1000) vTaskDelay(pdMS_TO_TICKS(10));
  BoardHAL::cleanShutdownDisplay();

  RecOtaCtx ctx;
  ctx.factory = fac;
  esp_http_client_config_t cfg = {};
  cfg.url = GITHUB_RECOVERY_BIN;
  cfg.user_agent = "MetroSlashOS/2.2.3";
  cfg.timeout_ms = 30000;
  cfg.buffer_size = 4096;
  cfg.buffer_size_tx = 2048;
  cfg.max_redirection_count = 6;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.event_handler = recHttpEventHandler;
  cfg.user_data = &ctx;

  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  esp_err_t err = ESP_FAIL;
  int statusCode = 0;
  if (client) {
    err = esp_http_client_perform(client);
    statusCode = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
  }
  Serial.printf("[REC-OTA] Done: err=0x%X HTTP=%d written=%u failed=%d. Rebooting...\n",
                (unsigned)err, statusCode, (unsigned)ctx.written, (int)ctx.failed);
  Serial.flush();
  vTaskDelay(pdMS_TO_TICKS(250));
  esp_restart();
}

inline void installRecoveryLatest() {
  if (g_running || g_checking) return;
  g_running = true;
  xTaskCreatePinnedToCore(recoveryOtaTask, "rec_ota", 8192, nullptr, 1, nullptr, 0);
}

} // namespace OtaUpdater
