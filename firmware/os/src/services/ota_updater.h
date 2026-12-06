#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include <Waveshare7HAL.h>

// ============================================================================
// DUAL-OTA WI-FI REMOTE UPDATER (ota_0 <-> ota_1, 6MB slots with verification)
// ============================================================================

namespace OtaUpdater {

inline volatile bool g_running = false;
inline volatile int  g_progressPct = 0;
inline volatile bool g_dirty = false;
inline String g_statusText = "Listo (Dual-OTA A/B 6MB)";

inline void setStatus(const String& txt, int pct = -1) {
  g_statusText = txt;
  if (pct >= 0) g_progressPct = pct;
  g_dirty = true;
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

  setStatus("Conectando al servidor OTA...", 2);
  HTTPClient http;
  http.setTimeout(12000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setUserAgent("NothingMetroOS/2.0 (ESP32-S3)");

  WiFiClientSecure sec;
  bool began = false;
  if (url.startsWith("https://")) {
    sec.setInsecure();
    began = http.begin(sec, url);
  } else {
    if (!url.startsWith("http://")) url = "http://" + url;
    began = http.begin(url);
  }

  if (!began) {
    setStatus("Error: URL OTA inválida", 0);
    g_running = false;
    vTaskDelete(nullptr);
    return;
  }

  int code = http.GET();
  if (code != 200) {
    setStatus("Error HTTP " + String(code), 0);
    http.end();
    g_running = false;
    vTaskDelete(nullptr);
    return;
  }

  int totalLen = http.getSize();
  if (totalLen > 0 && (size_t)totalLen > target->size) {
    setStatus("Error: binario excede 6 MB", 0);
    http.end();
    g_running = false;
    vTaskDelete(nullptr);
    return;
  }

  WiFiClient* stream = http.getStreamPtr();
  static uint8_t buf[2048];
  size_t written = 0;
  esp_ota_handle_t handle = 0;
  bool otaStarted = false;
  int lastPct = -1;
  uint32_t lastDataMs = millis();

  while (http.connected() && (totalLen <= 0 || (int)written < totalLen)) {
    size_t avail = stream->available();
    if (avail == 0) {
      if (millis() - lastDataMs > 10000) break;
      vTaskDelay(pdMS_TO_TICKS(5));
      continue;
    }
    lastDataMs = millis();
    int r = stream->readBytes(buf, min(avail, sizeof(buf)));
    if (r <= 0) break;

    if (!otaStarted) {
      if (buf[0] != 0xE9) {
        setStatus("Error: cabecera ESP32 inválida", 0);
        http.end();
        g_running = false;
        vTaskDelete(nullptr);
        return;
      }
      if (esp_ota_begin(target, (totalLen > 0) ? (size_t)totalLen : OTA_SIZE_UNKNOWN, &handle) != ESP_OK) {
        setStatus("Error al preparar partición OTA", 0);
        http.end();
        g_running = false;
        vTaskDelete(nullptr);
        return;
      }
      otaStarted = true;
      setStatus("Escribiendo en " + String(target->label) + "...", 5);
    }

    if (esp_ota_write(handle, buf, r) != ESP_OK) {
      esp_ota_abort(handle);
      setStatus("Error escribiendo Flash OTA", 0);
      http.end();
      g_running = false;
      vTaskDelete(nullptr);
      return;
    }

    written += r;
    int pct = (totalLen > 0) ? (int)((written * 100ULL) / (size_t)totalLen) : 50;
    if (pct != lastPct && (pct % 4 == 0 || pct == 100)) {
      lastPct = pct;
      setStatus("Descargando " + String(target->label) + " (" + String(written / 1024) + " KB) " + String(pct) + "%", pct);
    }
    taskYIELD();
  }
  http.end();

  if (!otaStarted || (totalLen > 0 && (int)written != totalLen)) {
    if (otaStarted) esp_ota_abort(handle);
    setStatus("Descarga OTA incompleta", 0);
    g_running = false;
    vTaskDelete(nullptr);
    return;
  }

  if (esp_ota_end(handle) != ESP_OK) {
    setStatus("Error de verificación SHA/OTA", 0);
    g_running = false;
    vTaskDelete(nullptr);
    return;
  }

  esp_ota_set_boot_partition(target);
  setStatus("OTA OK en " + String(target->label) + " · Reiniciando...", 100);
  vTaskDelay(pdMS_TO_TICKS(900));
  BoardHAL::cleanShutdownDisplay();
  esp_restart();
}

inline void start(const String& url) {
  if (g_running) return;
  if (url.length() < 8) {
    setStatus("Configura una URL .bin válida primero", 0);
    return;
  }
  g_running = true;
  g_progressPct = 1;
  String* arg = new String(url);
  xTaskCreatePinnedToCore(otaTask, "ota_wifi", 12288, arg, 1, nullptr, 0);
}

} // namespace OtaUpdater
