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
#include "mbedtls/md.h"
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

static constexpr const char* CURRENT_VERSION     = "3.1.2";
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
inline String g_latestSha256 = "";      // SHA-256 of metroslash_os.bin from latest.json
inline String g_latestRecSha256 = "";   // SHA-256 of metroslash_recovery.bin from latest.json
inline String g_statusText = "MetroSlashOS v3.1.2 · Toca 'BUSCAR OTA'";

// Computes the lowercase hex SHA-256 of a buffer (65-byte output incl. NUL).
inline bool sha256Hex(const uint8_t* data, size_t len, char out[65]) {
  const mbedtls_md_info_t* info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  if (!info) return false;
  mbedtls_md_context_t ctx;
  mbedtls_md_init(&ctx);
  unsigned char dig[32];
  bool ok = (mbedtls_md_setup(&ctx, info, 0) == 0 &&
             mbedtls_md_starts(&ctx) == 0 &&
             mbedtls_md_update(&ctx, data, len) == 0 &&
             mbedtls_md_finish(&ctx, dig) == 0);
  mbedtls_md_free(&ctx);
  if (!ok) return false;
  for (int i = 0; i < 32; i++) snprintf(out + i * 2, 3, "%02x", dig[i]);
  out[64] = '\0';
  return true;
}

// Full-Screen Recovery-Style OTA Progress Console State (v2.5.2)
inline volatile bool   g_consoleVisible  = false;
inline volatile bool   g_consoleCanClose = false;
inline volatile bool   g_consoleDirty    = false;
inline volatile int    g_consolePct      = 0;
inline volatile size_t g_consoleBytes    = 0;
inline volatile size_t g_consoleTotal    = 0;
inline String g_consoleTitle = "OTA WI-FI FLASHER";
inline String g_consoleStep  = "INICIANDO...";
inline String g_consoleLogs[6];
inline int    g_consoleLogCount = 0;

inline void ensureMutex() {
  if (!g_statusMutex) g_statusMutex = xSemaphoreCreateMutex();
}

inline void consoleReset(const char* title) {
  ensureMutex();
  if (xSemaphoreTake(g_statusMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    g_consoleTitle = title ? title : "OTA WI-FI FLASHER";
    g_consoleStep = "CONECTANDO CON SERVIDOR GITHUB...";
    g_consolePct = 0;
    g_consoleBytes = 0;
    g_consoleTotal = 0;
    g_consoleLogCount = 0;
    for (int i = 0; i < 6; i++) g_consoleLogs[i] = "";
    g_consoleCanClose = false;
    g_consoleVisible = true;
    g_consoleDirty = true;
    xSemaphoreGive(g_statusMutex);
  }
}

inline void consoleLog(const char* tag, const String& msg) {
  ensureMutex();
  if (xSemaphoreTake(g_statusMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    String line = "[" + String(tag) + "] " + msg;
    if (g_consoleLogCount < 6) {
      g_consoleLogs[g_consoleLogCount++] = line;
    } else {
      for (int i = 0; i < 5; i++) g_consoleLogs[i] = g_consoleLogs[i + 1];
      g_consoleLogs[5] = line;
    }
    g_consoleDirty = true;
    xSemaphoreGive(g_statusMutex);
  }
}

inline void consoleProgress(int pct, size_t bytes, size_t total, const char* step) {
  ensureMutex();
  if (xSemaphoreTake(g_statusMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    g_consolePct = constrain(pct, 0, 100);
    g_consoleBytes = bytes;
    g_consoleTotal = total;
    if (step) g_consoleStep = step;
    g_consoleDirty = true;
    xSemaphoreGive(g_statusMutex);
  }
}

inline void consoleFinishError(const String& errMsg) {
  consoleLog("ERR", errMsg);
  ensureMutex();
  if (xSemaphoreTake(g_statusMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    g_consoleStep = "ABORTADO SIN TOCAR FLASH · TOCA VOLVER";
    g_consoleCanClose = true;
    g_consoleDirty = true;
    xSemaphoreGive(g_statusMutex);
  }
}

inline void consoleClose() {
  g_consoleVisible = false;
  g_consoleCanClose = false;
  g_consoleDirty = true;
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
  cfg.user_agent = "MetroSlashOS/3.1.2";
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
      String remSha = doc["sha256"] | "";
      String remRecSha = doc["recovery_sha256"] | "";
      if (remVer.startsWith("v") || remVer.startsWith("V")) remVer = remVer.substring(1);
      g_latestVersion = remVer;
      g_latestUrl = remUrl;
      remSha.toLowerCase();
      remRecSha.toLowerCase();
      g_latestSha256 = (remSha.length() == 64) ? remSha : "";
      g_latestRecSha256 = (remRecSha.length() == 64) ? remRecSha : "";
      if (g_latestSha256.length() == 64) {
        Serial.println("[OTA] Manifest sha256 loaded (integrity check armed)");
      } else {
        Serial.println("[OTA] WARNING: manifest has no valid sha256");
      }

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

struct OtaStageCtx {
  uint8_t* psramBuf = nullptr;
  size_t   cap = 0;
  size_t   received = 0;
  int64_t  contentLen = 0;
  int      lastUiPct = -1;
  bool     failed = false;
};

static esp_err_t otaStageHttpHandler(esp_http_client_event_t* evt) {
  OtaStageCtx* ctx = (OtaStageCtx*)evt->user_data;
  if (!ctx || ctx->failed) return ESP_FAIL;

  if (evt->event_id == HTTP_EVENT_ERROR && evt->data) {
    esp_tls_error_handle_t errH = (esp_tls_error_handle_t)evt->data;
    g_lastTlsEspErr = (int)errH->last_error;
    g_lastTlsStackErr = (int)errH->esp_tls_error_code;
  } else if (evt->event_id == HTTP_EVENT_REDIRECT) {
    ctx->contentLen = 0;
    ctx->received = 0;
    ctx->lastUiPct = -1;
  } else if (evt->event_id == HTTP_EVENT_ON_HEADER) {
    if (strcasecmp(evt->header_key, "Content-Length") == 0 && evt->header_value) {
      ctx->contentLen = atoll(evt->header_value);
    }
  } else if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data && evt->data_len > 0) {
    if (esp_http_client_get_status_code(evt->client) != 200) return ESP_OK;
    if (ctx->received + evt->data_len > ctx->cap) {
      ctx->failed = true;
      return ESP_FAIL;
    }
    memcpy(ctx->psramBuf + ctx->received, evt->data, evt->data_len);
    ctx->received += evt->data_len;

    // Live 0%..85% download percentage on Full-Screen OTA Console (zero Flash writes yet!)
    int pct = (ctx->contentLen > 0)
                ? (int)((ctx->received * 85ULL) / (size_t)ctx->contentLen)
                : min(84, (int)(ctx->received / 28000));
    if (pct != ctx->lastUiPct) {
      ctx->lastUiPct = pct;
      consoleProgress(pct, ctx->received,
                      ctx->contentLen > 0 ? (size_t)ctx->contentLen : 0,
                      "DESCARGANDO IMAGEN A PSRAM (FLASH INTACTA)...");
      if (pct % 15 == 0) {
        Serial.printf("[OTA] Stage %d%% (%u / %lld bytes)\n",
                      pct, (unsigned)ctx->received, (long long)ctx->contentLen);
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
  consoleReset("OTA WI-FI FLASHER");
  consoleLog("SYS", "DESTINO: " + String(target->label) + " (SLOT ALTERNO A/B)");
  consoleLog("NET", "CONECTANDO CON GITHUB RELEASES (HTTPS)...");
  consoleProgress(2, 0, 0, "RESERVANDO BUFFER ATOMICO EN OCTAL PSRAM...");

  // Stage full OS binary (~2.3 MB) inside Octal PSRAM first so live 0%..92% UI runs glitch-free!
  size_t freePsram = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  size_t stageCap = min((size_t)(3200UL * 1024UL), (freePsram > 256 * 1024) ? (freePsram - 128 * 1024) : 0);
  uint8_t* stageBuf = (stageCap >= 2600UL * 1024UL)
                        ? (uint8_t*)heap_caps_malloc(stageCap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
                        : nullptr;

  if (!stageBuf) {
    consoleFinishError("SIN PSRAM SUFICIENTE PARA STAGING ATOMICO");
    setStatus("Error: sin PSRAM para OTA", 0);
    g_running = false;
    vTaskDelete(nullptr);
    return;
  }

  consoleLog("MEM", "BUFFER PSRAM LISTO (" + String((unsigned)(stageCap / 1024)) + " KB)");
  consoleProgress(5, 0, 0, "DESCARGANDO METROSLASHOS.BIN DESDE GITHUB...");

  OtaStageCtx ctx;
  ctx.psramBuf = stageBuf;
  ctx.cap = stageCap;

  esp_http_client_config_t cfg = {};
  cfg.url = url.c_str();
  cfg.user_agent = "MetroSlashOS/2.5.2";
  cfg.timeout_ms = 30000;
  cfg.buffer_size = 4096;
  cfg.buffer_size_tx = 2048;
  cfg.max_redirection_count = 6;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.event_handler = otaStageHttpHandler;
  cfg.user_data = &ctx;

  // Shield Octal PSRAM bus during HTTPS download so Full-Screen OTA Console has 0 glitches!
  sys_iso_acquire_bus_calm();
  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  esp_err_t err = ESP_FAIL;
  int statusCode = 0;
  if (client) {
    err = esp_http_client_perform(client);
    statusCode = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
  }
  sys_iso_release_bus_calm();

  bool valid = (err == ESP_OK && statusCode == 200 && !ctx.failed &&
                ctx.received >= 131072 && stageBuf[0] == 0xE9 &&
                (ctx.contentLen <= 0 || (int64_t)ctx.received == ctx.contentLen));

  if (!valid) {
    heap_caps_free(stageBuf);
    char eb[104];
    snprintf(eb, sizeof(eb), "DESCARGA FALLIDA (HTTP=%d err=0x%X %u KB)",
             statusCode, (unsigned)err, (unsigned)(ctx.received / 1024));
    Serial.printf("[OTA] %s\n", eb);
    consoleFinishError(eb);
    setStatus(eb, 0);
    g_running = false;
    vTaskDelete(nullptr);
    return;
  }

  // Integrity: verify the staged image against the SHA-256 published in latest.json
  if (g_latestSha256.length() == 64) {
    consoleProgress(89, ctx.received, ctx.received, "VERIFICANDO SHA-256 DEL MANIFIESTO...");
    char h[65] = {0};
    bool computed = sha256Hex(stageBuf, ctx.received, h);
    bool shaOk = computed && strcasecmp(h, g_latestSha256.c_str()) == 0;
    if (!shaOk) {
      Serial.printf("[OTA] SHA-256 MISMATCH: got=%s want=%s\n",
                    computed ? h : "(hash error)", g_latestSha256.c_str());
      heap_caps_free(stageBuf);
      consoleFinishError("SHA-256 NO COINCIDE CON EL MANIFIESTO - IMAGEN RECHAZADA");
      setStatus("Error: sha256 del binario no coincide con latest.json", 0);
      g_running = false;
      vTaskDelete(nullptr);
      return;
    }
    consoleLog("CHK", "SHA-256 DEL MANIFIESTO VERIFICADO OK");
  } else {
    consoleLog("CHK", "AVISO: MANIFIESTO SIN SHA256 (VALIDACION 0xE9+TAMANO)");
  }

  consoleProgress(90, ctx.received, ctx.received, "CABECERA 0XE9 Y TAMANO VERIFICADOS OK");
  consoleLog("CHK", "IMAGEN VALIDA: " + String((unsigned)(ctx.received / 1024)) + " KB (0xE9 OK)");
  consoleLog("FLS", "GRABANDO " + String(target->label) + " (~4s, NO APAGAR)...");
  consoleProgress(94, ctx.received, ctx.received, "GRABANDO FLASH Y REINICIANDO...");
  vTaskDelay(pdMS_TO_TICKS(1100));

  // Handshake with Core 1 (LVGL loopTask) & play pure-C Boot Shutdown curtain before Flash erase!
  g_uiSuspendedAck = false;
  g_suspendUi = true;
  uint32_t waitT0 = millis();
  while (!g_uiSuspendedAck && (millis() - waitT0) < 1000) {
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  BoardHAL::cleanShutdownDisplay(true);

  esp_ota_handle_t handle = 0;
  bool writeOk = (esp_ota_begin(target, OTA_WITH_SEQUENTIAL_WRITES, &handle) == ESP_OK);
  if (writeOk) {
    size_t off = 0;
    while (off < ctx.received) {
      size_t chunk = min((size_t)32768, ctx.received - off);
      if (esp_ota_write(handle, stageBuf + off, chunk) != ESP_OK) {
        writeOk = false;
        break;
      }
      off += chunk;
    }
  }
  heap_caps_free(stageBuf);

  if (writeOk && esp_ota_end(handle) == ESP_OK) {
    esp_ota_set_boot_partition(target);
    const esp_partition_t* cur = esp_ota_get_running_partition();
    uint8_t oldSlot = (cur && cur->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1) ? 1 : 0;
    uint8_t newSlot = (target->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1) ? 1 : 0;
    Preferences bp;
    bp.begin("bootcfg", false);
    bp.putUChar("prev_slot", oldSlot);
    bp.putUChar("ota_slot", newSlot);
    bp.putUChar("boot_ok", 0);
    bp.putUChar("trial_left", 2);
    bp.putUChar("boot_fails", 0);
    bp.end();
    Serial.printf("[OTA] ATOMIC SUCCESS! Wrote %u bytes to %s (trial_left=2, prev=%u). Rebooting...\n",
                  (unsigned)ctx.received, target->label, oldSlot);
    Serial.flush();
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_restart();
  }

  if (handle) esp_ota_abort(handle);
  Serial.println("[OTA] Flash write failed after staging. Rebooting cleanly...");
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
// ATOMIC PSRAM-STAGED WI-FI RECOVERY (factory @ 0x010000) OTA UPDATER
// Downloads ENTIRE metroslash_recovery.bin into 8 MB Octal PSRAM FIRST while
// factory Flash remains 100% UNTOUCHED. Only after complete HTTP 200 + size +
// 0xE9 magic validation does it erase & write factory in < 1.5 seconds!
// -> IMPOSSIBLE to brick factory if Wi-Fi drops mid-download!
// ============================================================================
struct RecOtaCtx {
  uint8_t* psramBuf = nullptr;
  size_t   cap = 0;
  size_t   received = 0;
  int64_t  contentLen = 0;
  bool     failed = false;
};

static esp_err_t recHttpEventHandler(esp_http_client_event_t* evt) {
  RecOtaCtx* ctx = (RecOtaCtx*)evt->user_data;
  if (!ctx || ctx->failed) return ESP_FAIL;
  if (evt->event_id == HTTP_EVENT_ERROR && evt->data) {
    esp_tls_error_handle_t errH = (esp_tls_error_handle_t)evt->data;
    g_lastTlsEspErr = (int)errH->last_error;
    g_lastTlsStackErr = (int)errH->esp_tls_error_code;
  } else if (evt->event_id == HTTP_EVENT_REDIRECT) {
    ctx->contentLen = 0;
    ctx->received = 0;
  } else if (evt->event_id == HTTP_EVENT_ON_HEADER) {
    if (strcasecmp(evt->header_key, "Content-Length") == 0 && evt->header_value) {
      ctx->contentLen = atoll(evt->header_value);
    }
  } else if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data && evt->data_len > 0) {
    if (esp_http_client_get_status_code(evt->client) != 200) return ESP_OK;
    if (ctx->received + evt->data_len > ctx->cap) {
      ctx->failed = true;
      return ESP_FAIL;
    }
    memcpy(ctx->psramBuf + ctx->received, evt->data, evt->data_len);
    ctx->received += evt->data_len;
    int pct = (ctx->contentLen > 0)
                ? (int)((ctx->received * 85ULL) / (size_t)ctx->contentLen)
                : min(84, (int)(ctx->received / 5500));
    consoleProgress(pct, ctx->received,
                    ctx->contentLen > 0 ? (size_t)ctx->contentLen : 0,
                    "DESCARGANDO RECOVERY A PSRAM (FACTORY INTACTA)...");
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

  constexpr size_t MAX_REC_BYTES = 1024 * 1024; // 1 MB PSRAM staging buffer (Recovery is ~450 KB)
  uint8_t* stageBuf = (uint8_t*)heap_caps_malloc(MAX_REC_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!stageBuf) {
    setStatus("Error: sin PSRAM para staging de Recovery", 0);
    g_running = false;
    vTaskDelete(nullptr);
    return;
  }

  NetServices::stopBleScan();
  ensureReasonableEpochForTls();
  consoleReset("RECOVERY OTA FLASHER");
  consoleLog("SYS", "DESTINO: FACTORY @ 0x010000 (MODO ATOMICO PSRAM)");
  consoleLog("NET", "DESCARGANDO METROSLASH_RECOVERY.BIN...");
  consoleProgress(5, 0, 0, "CONECTANDO CON GITHUB RELEASES...");
  setStatus("Descargando Recovery a PSRAM (Flash intacta)...", 20);

  RecOtaCtx ctx;
  ctx.psramBuf = stageBuf;
  ctx.cap = min(MAX_REC_BYTES, (size_t)fac->size);

  esp_http_client_config_t cfg = {};
  cfg.url = GITHUB_RECOVERY_BIN;
  cfg.user_agent = "MetroSlashOS/2.5.2";
  cfg.timeout_ms = 30000;
  cfg.buffer_size = 4096;
  cfg.buffer_size_tx = 2048;
  cfg.max_redirection_count = 6;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.event_handler = recHttpEventHandler;
  cfg.user_data = &ctx;

  // Shield Octal PSRAM bus during HTTPS download so Full-Screen OTA Console has 0 glitches!
  sys_iso_acquire_bus_calm();
  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  esp_err_t err = ESP_FAIL;
  int statusCode = 0;
  if (client) {
    err = esp_http_client_perform(client);
    statusCode = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
  }
  sys_iso_release_bus_calm();

  bool valid = (err == ESP_OK && statusCode == 200 && !ctx.failed &&
                ctx.received >= 131072 && stageBuf[0] == 0xE9 &&
                (ctx.contentLen <= 0 || (int64_t)ctx.received == ctx.contentLen));

  if (!valid) {
    heap_caps_free(stageBuf);
    char eb[96];
    snprintf(eb, sizeof(eb), "RECOVERY ABORTADO SIN TOCAR FLASH (HTTP=%d %u KB)", statusCode, (unsigned)(ctx.received / 1024));
    Serial.printf("[REC-OTA] %s\n", eb);
    consoleFinishError(eb);
    setStatus(eb, 0);
    g_running = false;
    vTaskDelete(nullptr);
    return;
  }

  // Integrity: verify recovery image against recovery_sha256 from latest.json (when published)
  if (g_latestRecSha256.length() == 64) {
    consoleProgress(91, ctx.received, ctx.received, "VERIFICANDO SHA-256 DEL RECOVERY...");
    char h[65] = {0};
    bool computed = sha256Hex(stageBuf, ctx.received, h);
    bool shaOk = computed && strcasecmp(h, g_latestRecSha256.c_str()) == 0;
    if (!shaOk) {
      Serial.printf("[REC-OTA] SHA-256 MISMATCH: got=%s want=%s\n",
                    computed ? h : "(hash error)", g_latestRecSha256.c_str());
      heap_caps_free(stageBuf);
      consoleFinishError("SHA-256 RECOVERY NO COINCIDE - IMAGEN RECHAZADA");
      setStatus("Error: sha256 del recovery no coincide con latest.json", 0);
      g_running = false;
      vTaskDelete(nullptr);
      return;
    }
    consoleLog("CHK", "SHA-256 RECOVERY VERIFICADO OK");
  }

  consoleProgress(92, ctx.received, ctx.received, "RECOVERY VERIFICADO! GRABANDO FACTORY (~1.5s)...");
  consoleLog("CHK", "IMAGEN RECOVERY VALIDA (" + String((unsigned)(ctx.received / 1024)) + " KB · 0xE9 OK)");
  consoleLog("FLS", "GRABANDO PARTICION FACTORY Y VERIFICANDO SHA-256...");
  setStatus("Imagen Recovery verificada! Grabando factory (~2s)...", 80);
  vTaskDelay(pdMS_TO_TICKS(1000));

  g_uiSuspendedAck = false;
  g_suspendUi = true;
  uint32_t waitT0 = millis();
  while (!g_uiSuspendedAck && (millis() - waitT0) < 1000) vTaskDelay(pdMS_TO_TICKS(10));
  BoardHAL::cleanShutdownDisplay(true);

  size_t eraseLen = (ctx.received + 4095) & ~((size_t)4095);
  bool flashOk = (esp_partition_erase_range(fac, 0, eraseLen) == ESP_OK);
  if (flashOk) {
    size_t off = 0;
    while (off < ctx.received) {
      size_t chunk = min((size_t)4096, ctx.received - off);
      if (esp_partition_write(fac, off, stageBuf + off, chunk) != ESP_OK) {
        flashOk = false;
        break;
      }
      off += chunk;
    }
  }
  heap_caps_free(stageBuf);

  bool verifiedFlash = flashOk && boot_guard_verify_partition_image(fac);
  Serial.printf("[REC-OTA] Atomic write done: bytes=%u flashOk=%d shaVerify=%d. Rebooting...\n",
                (unsigned)ctx.received, (int)flashOk, (int)verifiedFlash);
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
