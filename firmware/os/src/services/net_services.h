#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <BLE.h>
#include <ArduinoJson.h>
#include <vector>
#include <algorithm>
#include <time.h>
#include "../core/os_config.h"

struct WifiNetInfo {
  String ssid;
  int32_t rssi;
  bool secured;
};

struct BleDevInfo {
  String name;
  String vendor;
  String mac;
  BTAddress addr;
  int rssi = -100;
  bool hasRealName = false;
  bool connectable = true;
};

struct YtmTrackInfo {
  String title   = "Nothing (Interlude)";
  String artist  = "YouTube Music Hub";
  String album   = "Modo Local / Companion";
  int progressPct = 34;
  bool playing   = false;
  bool companionConnected = false;
};

namespace NetServices {

inline SemaphoreHandle_t g_mutex = nullptr;

// Wi-Fi state (Level-2 Core-0 Radio Isolation Domain)
inline bool g_wifiEnabled = true;
inline bool g_wifiScanning = false;
inline bool g_wifiConnecting = false;
inline volatile bool g_wifiScanCalmHeld = false;
inline volatile bool g_bleScanCalmHeld  = false;
inline volatile bool g_reqWifiScan      = false;
inline volatile bool g_reqWifiConnect   = false;
inline volatile int8_t g_reqWifiToggle  = -1; // -1=none, 0=off, 1=on
inline volatile bool g_reqBleScan       = false;
inline volatile bool g_reqBleScanClear  = false;
inline String g_reqWifiSsid = "";
inline String g_reqWifiPass = "";
inline String g_wifiStatusText = "Sin conexión";
inline std::vector<WifiNetInfo> g_wifiList;
inline bool g_wifiListDirty = false;
inline bool g_ntpSynced = false;
inline uint32_t g_wifiNextRetryMs = 0;
inline uint32_t g_wifiRetryBackoffMs = 5000;

// BLE state
inline bool g_bleInitialized = false;
inline bool g_bleScanning = false;
inline bool g_bleConnecting = false;
inline bool g_bleConnected = false;
inline String g_bleConnectedMac = "";
inline String g_bleConnectedName = "";
inline String g_bleStatusNote = "";
inline BLEClient g_bleClient;
inline std::vector<BleDevInfo> g_bleList;
inline bool g_bleListDirty = false;
inline uint32_t g_lastBleUiPushMs = 0;

// Web Browser state
inline bool g_webLoading = false;
inline String g_webUrl = "http://example.com";
inline String g_webTitle = "Navegador MetroSlashOS";
inline String g_webBody = "Conéctate a una red Wi-Fi en Ajustes y escribe una URL o elige un marcador para navegar en tiempo real.";
inline bool g_webDirty = false;

// YouTube Music state
inline YtmTrackInfo g_ytm;
inline bool g_ytmDirty = false;

inline const char* lookupBleVendor(uint16_t companyId) {
  switch (companyId) {
    case 0x004C: return "Apple";
    case 0x0075: return "Samsung";
    case 0x0006: return "Microsoft";
    case 0x00E0: return "Google";
    case 0x038F: return "Xiaomi";
    case 0x0157: return "Huawei";
    case 0x012D: return "Sony";
    case 0x0057: return "Harman / JBL";
    case 0x009E: return "Bose";
    case 0x0087: return "Garmin";
    case 0x02E5: return "Espressif";
    case 0x0D6F: return "Nothing";
    case 0x0059: return "Nordic";
    case 0x000F: return "Broadcom";
    default:     return "";
  }
}

inline void sortBleListLocked() {
  std::sort(g_bleList.begin(), g_bleList.end(), [](const BleDevInfo& a, const BleDevInfo& b) {
    // 1. Connected device always first
    bool aConn = (g_bleConnected && a.mac == g_bleConnectedMac);
    bool bConn = (g_bleConnected && b.mac == g_bleConnectedMac);
    if (aConn != bConn) return aConn;
    // 2. Named devices always above unnamed beacons
    if (a.hasRealName != b.hasRealName) return a.hasRealName;
    // 3. Known vendor above totally unknown
    bool aV = a.vendor.length() > 0;
    bool bV = b.vendor.length() > 0;
    if (aV != bV) return aV;
    // 4. Strongest RSSI first
    return a.rssi > b.rssi;
  });
}

inline void onBleAdvResult(const BLEAdvertisedDevice& dev) {
  if (!g_mutex) return;
  if (xSemaphoreTake(g_mutex, pdMS_TO_TICKS(15)) != pdTRUE) return;

  String mac = dev.getAddress().toString().c_str();
  String rawName = dev.haveName() ? String(dev.getName().c_str()) : "";
  rawName.trim();
  bool hasName = rawName.length() > 0;

  String vendor = "";
  if (dev.haveManufacturerData()) {
    vendor = lookupBleVendor(dev.getManufacturerCompanyId());
  }
  int rssi = dev.getRSSI();

  bool found = false;
  for (auto& item : g_bleList) {
    if (item.mac == mac) {
      // Preserve real name once resolved from ADV_IND or SCAN_RSP!
      if (hasName) {
        item.name = rawName;
        item.hasRealName = true;
      }
      if (vendor.length() > 0 && item.vendor.length() == 0) {
        item.vendor = vendor;
      }
      if (!item.hasRealName && item.vendor.length() > 0) {
        item.name = item.vendor + " (BLE)";
      }
      item.rssi = rssi;
      found = true;
      break;
    }
  }

  if (!found && g_bleList.size() < 32) {
    BleDevInfo info;
    info.mac = mac;
    info.addr = dev.getAddress();
    info.rssi = rssi;
    info.vendor = vendor;
    info.hasRealName = hasName;
    if (hasName) {
      info.name = rawName;
    } else if (vendor.length() > 0) {
      info.name = vendor + " (BLE)";
    } else {
      info.name = "BLE " + mac.substring(max(0, (int)mac.length() - 8));
    }
    g_bleList.push_back(info);
  }

  sortBleListLocked();
  uint32_t now = millis();
  if (now - g_lastBleUiPushMs >= 600) {
    g_lastBleUiPushMs = now;
    g_bleListDirty = true;
  }
  xSemaphoreGive(g_mutex);
}

inline void init() {
  if (!g_mutex) g_mutex = xSemaphoreCreateMutex();
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);

  if (g_cfg.wifiAutoConnect && g_cfg.wifiSsid.length() > 0) {
    g_wifiConnecting = true;
    g_wifiStatusText = "Conectando a " + g_cfg.wifiSsid + "...";
    WiFi.begin(g_cfg.wifiSsid.c_str(), g_cfg.wifiPass.c_str());
  }

  if (g_cfg.bleEnabled) {
    BLE.begin("MetroSlashOS-S3");
    g_bleInitialized = true;
  }
}

inline void stopBleScan();

inline void startWifiScan() {
  if (!g_wifiEnabled || g_wifiScanning) return;
  // Core-1 safe: enqueue to Core-0 Radio Worker so Core 1 NEVER executes Wi-Fi driver calls!
  g_reqWifiScan = true;
}

inline void connectWifi(const String& ssid, const String& pass) {
  g_cfg.wifiSsid = ssid;
  g_cfg.wifiPass = pass;
  g_cfg.save(); // Deferred Core-0 NVS save (0ms on Core 1!)

  if (g_mutex && xSemaphoreTake(g_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    g_reqWifiSsid = ssid;
    g_reqWifiPass = pass;
    g_reqWifiConnect = true;
    xSemaphoreGive(g_mutex);
  }
  g_wifiEnabled = true;
  g_wifiConnecting = true;
  g_wifiStatusText = "Conectando a " + ssid + "...";
}

inline void setWifiEnabled(bool en) {
  g_wifiEnabled = en;
  g_reqWifiToggle = en ? 1 : 0;
  g_wifiStatusText = en ? "Activando Wi-Fi..." : "Desactivando Wi-Fi...";
}

inline void executeWifiScanCore0() {
  if (!g_wifiEnabled || g_wifiScanning) return;
  // Level-2 Radio Coexistence: never scan Wi-Fi & BLE simultaneously on shared 2.4 GHz radio!
  stopBleScan();
  if (!g_wifiScanCalmHeld) {
    sys_iso_acquire_bus_calm();
    g_wifiScanCalmHeld = true;
  }
  g_wifiScanning = true;
  WiFi.scanDelete();
  WiFi.scanNetworks(true, false);
}

inline void executeWifiConnectCore0(const String& ssid, const String& pass) {
  stopBleScan();
  sys_iso_acquire_bus_calm();
  WiFi.mode(WIFI_STA);
  WiFi.disconnect(false);
  vTaskDelay(pdMS_TO_TICKS(30));
  WiFi.begin(ssid.c_str(), pass.c_str());
  vTaskDelay(pdMS_TO_TICKS(120));
  sys_iso_release_bus_calm();
}

inline void executeWifiToggleCore0(bool en) {
  sys_iso_acquire_bus_calm();
  if (!en) {
    if (g_wifiScanCalmHeld) { g_wifiScanCalmHeld = false; sys_iso_release_bus_calm(); }
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
    g_wifiConnecting = false;
    g_wifiScanning = false;
    g_wifiStatusText = "Wi-Fi desactivado";
  } else {
    WiFi.mode(WIFI_STA);
    g_wifiStatusText = "Wi-Fi activado";
    if (g_cfg.wifiSsid.length() > 0) {
      WiFi.begin(g_cfg.wifiSsid.c_str(), g_cfg.wifiPass.c_str());
      g_wifiConnecting = true;
      g_wifiStatusText = "Reconectando...";
    }
  }
  sys_iso_release_bus_calm();
}

inline void syncNtpTime() {
  configTime((long)g_cfg.tzOffsetHours * 3600L, 0, "pool.ntp.org", "time.google.com", "time.cloudflare.com");
}

inline void executeBleScanCore0(bool clearExisting);

inline void pollWifi() {
  // Process queued Core-1 -> Core-0 radio commands strictly inside Core 0!
  if (g_reqWifiToggle >= 0) {
    bool en = (g_reqWifiToggle == 1);
    g_reqWifiToggle = -1;
    executeWifiToggleCore0(en);
  }
  if (g_reqWifiConnect) {
    String ss, pw;
    if (g_mutex && xSemaphoreTake(g_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
      ss = g_reqWifiSsid; pw = g_reqWifiPass; g_reqWifiConnect = false;
      xSemaphoreGive(g_mutex);
    }
    if (ss.length() > 0) executeWifiConnectCore0(ss, pw);
  }
  if (g_reqWifiScan) {
    g_reqWifiScan = false;
    executeWifiScanCore0();
  }
  if (g_reqBleScan && !g_wifiScanning) {
    bool clr = g_reqBleScanClear;
    g_reqBleScan = false;
    g_reqBleScanClear = false;
    executeBleScanCore0(clr);
  }

  static uint32_t lastPoll = 0;
  uint32_t now = millis();
  if (now - lastPoll < 200) return;
  lastPoll = now;

  if (g_bleConnected && (!g_bleClient || !g_bleClient.isConnected())) {
    g_bleConnected = false;
    g_bleConnectedMac = "";
    g_bleConnectedName = "";
    g_bleStatusNote = "Dispositivo BLE desconectado";
    g_bleListDirty = true;
  }

  if (!g_wifiEnabled) return;

  if (g_wifiScanning) {
    int n = WiFi.scanComplete();
    if (n >= 0) {
      if (xSemaphoreTake(g_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        g_wifiList.clear();
        int count = min(n, 18);
        for (int i = 0; i < count; i++) {
          String s = WiFi.SSID(i);
          if (s.length() == 0) continue;
          bool dup = false;
          for (auto& existing : g_wifiList) {
            if (existing.ssid == s) {
              if (WiFi.RSSI(i) > existing.rssi) existing.rssi = WiFi.RSSI(i);
              dup = true;
              break;
            }
          }
          if (!dup) {
            g_wifiList.push_back({s, WiFi.RSSI(i), WiFi.encryptionType(i) != WIFI_AUTH_OPEN});
          }
        }
        std::sort(g_wifiList.begin(), g_wifiList.end(), [](const WifiNetInfo& a, const WifiNetInfo& b) {
          return a.rssi > b.rssi;
        });
        g_wifiListDirty = true;
        xSemaphoreGive(g_mutex);
      }
      WiFi.scanDelete();
      g_wifiScanning = false;
      if (g_wifiScanCalmHeld) {
        g_wifiScanCalmHeld = false;
        sys_iso_release_bus_calm();
      }
    } else if (n == WIFI_SCAN_FAILED) {
      g_wifiScanning = false;
      if (g_wifiScanCalmHeld) {
        g_wifiScanCalmHeld = false;
        sys_iso_release_bus_calm();
      }
    }
  }

  wl_status_t st = WiFi.status();
  if (st == WL_CONNECTED) {
    g_wifiRetryBackoffMs = 5000;
    g_wifiNextRetryMs = 0;
    if (g_wifiConnecting || !g_ntpSynced) {
      g_wifiConnecting = false;
      g_wifiStatusText = WiFi.SSID() + " (" + WiFi.localIP().toString() + ")";
      g_wifiListDirty = true;
      if (!g_ntpSynced) {
        syncNtpTime();
        g_ntpSynced = true;
      }
    }
  } else {
    if (g_wifiConnecting && (st == WL_CONNECT_FAILED || st == WL_NO_SSID_AVAIL)) {
      g_wifiConnecting = false;
      g_wifiStatusText = "Sin red (reintento automático...)";
      g_wifiListDirty = true;
    }
    // Smart exponential-backoff auto-reconnect (5s -> 15s -> 30s) without blocking LVGL!
    if (g_cfg.wifiAutoConnect && g_cfg.wifiSsid.length() > 0 && !g_wifiScanning) {
      if (g_wifiNextRetryMs == 0) {
        g_wifiNextRetryMs = now + g_wifiRetryBackoffMs;
      } else if ((int32_t)(now - g_wifiNextRetryMs) >= 0) {
        Serial.printf("[NET] Auto-reconnecting Wi-Fi '%s' (backoff=%lu ms)...\n",
                      g_cfg.wifiSsid.c_str(), (unsigned long)g_wifiRetryBackoffMs);
        WiFi.reconnect();
        g_wifiConnecting = true;
        g_wifiRetryBackoffMs = (g_wifiRetryBackoffMs < 15000) ? 15000 : 30000;
        g_wifiNextRetryMs = now + g_wifiRetryBackoffMs;
      }
    }
  }
}

// ============================================================================
// Bluetooth 5.0 LE (BLE) Continuous Live Name Resolver & Client Connection
// ============================================================================
inline void stopBleScan() {
  if (!g_bleInitialized) return;
  BLEScan scan = BLE.getScan();
  if (scan && scan.isScanning()) {
    scan.stop();
  }
  g_bleScanning = false;
  if (g_bleScanCalmHeld) {
    g_bleScanCalmHeld = false;
    sys_iso_release_bus_calm();
  }
}

inline void startBleScan(bool clearExisting = false) {
  if (!g_cfg.bleEnabled || g_bleConnecting) return;
  // Core-1 safe: enqueue BLE scan strictly onto Core-0 Radio Worker!
  g_reqBleScanClear = clearExisting;
  g_reqBleScan = true;
}

inline void executeBleScanCore0(bool clearExisting) {
  if (!g_cfg.bleEnabled || g_bleConnecting || g_wifiScanning) return;
  if (!g_bleInitialized) {
    sys_iso_acquire_bus_calm();
    BLE.begin("MetroSlashOS-S3");
    g_bleInitialized = true;
    sys_iso_release_bus_calm();
  }

  BLEScan scan = BLE.getScan();
  if (!scan) return;
  if (scan.isScanning()) scan.stop();

  if (clearExisting && xSemaphoreTake(g_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    std::vector<BleDevInfo> kept;
    for (const auto& d : g_bleList) {
      if (g_bleConnected && d.mac == g_bleConnectedMac) kept.push_back(d);
    }
    g_bleList = kept;
    g_bleListDirty = true;
    xSemaphoreGive(g_mutex);
  }

  if (!g_bleScanCalmHeld) {
    sys_iso_acquire_bus_calm();
    g_bleScanCalmHeld = true;
  }

  // Active Scan + FilterDuplicates=FALSE guarantees SCAN_RSP packets with real names arrive!
  scan.setActiveScan(true);
  scan.setFilterDuplicates(false);
  scan.setInterval(80);
  scan.setWindow(60);
  scan.onResult(onBleAdvResult);
  scan.onComplete([](BLEScan::Results&) {
    g_bleScanning = false;
    g_bleListDirty = true;
    if (g_bleScanCalmHeld) {
      g_bleScanCalmHeld = false;
      sys_iso_release_bus_calm();
    }
  });

  g_bleScanning = true;
  g_bleStatusNote = "Escaneando BLE aislado en Core 0...";
  g_lastBleUiPushMs = 0;
  scan.start(10000, false); // Non-blocking 10-second live discovery wave!
  g_bleListDirty = true;
}

inline void bleConnectTask(void* param) {
  String* macPtr = (String*)param;
  String targetMac = *macPtr;
  delete macPtr;

  stopBleScan();

  BTAddress targetAddr;
  String currentName = targetMac;
  bool found = false;

  if (xSemaphoreTake(g_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    for (const auto& d : g_bleList) {
      if (d.mac == targetMac) {
        targetAddr = d.addr;
        currentName = d.name;
        found = true;
        break;
      }
    }
    xSemaphoreGive(g_mutex);
  }

  if (found) {
    if (g_bleClient && g_bleClient.isConnected()) {
      g_bleClient.disconnect();
      delay(100);
    }
    g_bleClient = BLE.createClient();
    if (g_bleClient) {
      BTStatus st = g_bleClient.connect(targetAddr);
      if (st) {
        g_bleConnected = true;
        g_bleConnectedMac = targetMac;
        g_bleConnectedName = currentName;

        // Read standard GAP Generic Access Service (0x1800) -> Device Name (0x2A00) to resolve real name!
        if (g_bleClient.discoverServices()) {
          BLERemoteService gapSvc = g_bleClient.getService(BLEUUID((uint16_t)0x1800));
          if (gapSvc) {
            BLERemoteCharacteristic nameChr = gapSvc.getCharacteristic(BLEUUID((uint16_t)0x2A00));
            if (nameChr && nameChr.canRead()) {
              String gapName = nameChr.readValue();
              gapName.trim();
              if (gapName.length() > 0) {
                g_bleConnectedName = gapName;
                if (xSemaphoreTake(g_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
                  for (auto& d : g_bleList) {
                    if (d.mac == targetMac) {
                      d.name = gapName;
                      d.hasRealName = true;
                      break;
                    }
                  }
                  sortBleListLocked();
                  xSemaphoreGive(g_mutex);
                }
              }
            }
          }
        }
        g_bleStatusNote = "Conectado a " + g_bleConnectedName;
      } else {
        g_bleConnected = false;
        g_bleConnectedMac = "";
        g_bleStatusNote = "No se pudo conectar (requiere emparejamiento o no es BLE GATT)";
      }
    }
  }

  g_bleConnecting = false;
  g_bleListDirty = true;
  vTaskDelete(nullptr);
}

inline void connectBleDevice(const String& mac) {
  if (!g_cfg.bleEnabled || g_bleConnecting) return;
  if (g_bleConnected && g_bleConnectedMac == mac) {
    // Disconnect if tapping already-connected device
    if (g_bleClient && g_bleClient.isConnected()) g_bleClient.disconnect();
    g_bleConnected = false;
    g_bleConnectedMac = "";
    g_bleConnectedName = "";
    g_bleStatusNote = "Desconectado";
    g_bleListDirty = true;
    return;
  }
  g_bleConnecting = true;
  g_bleStatusNote = "Conectando y resolviendo nombre GATT...";
  g_bleListDirty = true;
  String* arg = new String(mac);
  xTaskCreatePinnedToCore(bleConnectTask, "ble_conn", 8192, arg, 1, nullptr, 0);
}

inline void setBleEnabled(bool en) {
  g_cfg.bleEnabled = en;
  g_cfg.save();
  if (en && !g_bleInitialized) {
    BLE.begin("MetroSlashOS-S3");
    g_bleInitialized = true;
    startBleScan(true);
  } else if (!en && g_bleInitialized && !g_bleConnecting) {
    stopBleScan();
    if (g_bleClient && g_bleClient.isConnected()) g_bleClient.disconnect();
    BLE.end();
    g_bleInitialized = false;
    g_bleConnected = false;
    g_bleConnectedMac = "";
    g_bleStatusNote = "Bluetooth desactivado";
    if (xSemaphoreTake(g_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
      g_bleList.clear();
      g_bleListDirty = true;
      xSemaphoreGive(g_mutex);
    }
  }
}

// ============================================================================
// Lightweight HTML -> Readable Text Parser + Async HTTP/HTTPS Fetcher
// ============================================================================
inline String stripHtmlToReadable(const String& html, String& outTitle) {
  int tStart = html.indexOf("<title");
  if (tStart >= 0) {
    int gt = html.indexOf('>', tStart);
    int tEnd = html.indexOf("</title>", gt);
    if (gt > 0 && tEnd > gt) {
      outTitle = html.substring(gt + 1, tEnd);
      outTitle.trim();
    }
  }

  String out;
  out.reserve(min((size_t)4096, html.length()));

  bool inTag = false;
  bool skipBlock = false;
  bool lastWasSpace = false;
  String tagName;

  for (size_t i = 0; i < html.length() && out.length() < 3600; i++) {
    char c = html[i];
    if (c == '<') { inTag = true; tagName = ""; continue; }
    if (inTag) {
      if (c == '>') {
        inTag = false;
        tagName.toLowerCase();
        if (tagName.startsWith("script") || tagName.startsWith("style") || tagName.startsWith("noscript")) {
          skipBlock = true;
        } else if (tagName.startsWith("/script") || tagName.startsWith("/style") || tagName.startsWith("/noscript")) {
          skipBlock = false;
        } else if (tagName == "p" || tagName == "/p" || tagName == "br" || tagName == "br/" ||
                   tagName == "div" || tagName == "/h1" || tagName == "/h2" || tagName == "/h3" ||
                   tagName == "li") {
          if (out.length() > 0 && out[out.length() - 1] != '\n') out += '\n';
          if (tagName == "li") out += "- ";
          lastWasSpace = true;
        }
      } else if (tagName.length() < 12 && c != ' ') {
        tagName += c;
      }
      continue;
    }
    if (skipBlock) continue;

    if (c == '\r' || c == '\n' || c == '\t' || c == ' ') {
      if (!lastWasSpace) { out += ' '; lastWasSpace = true; }
    } else {
      out += c;
      lastWasSpace = false;
    }
  }

  out.replace("&nbsp;", " "); out.replace("&amp;", "&");
  out.replace("&quot;", "\""); out.replace("&#39;", "'");
  out.replace("&lt;", "<"); out.replace("&gt;", ">");
  out.replace("&aacute;", "á"); out.replace("&eacute;", "é");
  out.replace("&iacute;", "í"); out.replace("&oacute;", "ó");
  out.replace("&uacute;", "ú"); out.replace("&ntilde;", "ñ");
  out.trim();
  return out;
}

inline void webFetchTask(void* param) {
  String* urlPtr = (String*)param;
  String url = *urlPtr;
  delete urlPtr;

  String title = url;
  String body;

  if (WiFi.status() != WL_CONNECTED) {
    title = "Sin conexión Wi-Fi";
    body = "Conecta tu ESP32-S3 a una red Wi-Fi desde Ajustes -> Wi-Fi para cargar páginas reales.";
  } else {
    HTTPClient http;
    http.setTimeout(8000);
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    http.setUserAgent("MetroSlashOS/2.1 (ESP32-S3)");

    bool began = false;
    WiFiClientSecure secClient;
    if (url.startsWith("https://")) {
      secClient.setInsecure();
      began = http.begin(secClient, url);
    } else {
      if (!url.startsWith("http://")) url = "http://" + url;
      began = http.begin(url);
    }

    if (began) {
      int code = http.GET();
      if (code > 0 && code < 400) {
        WiFiClient* stream = http.getStreamPtr();
        String raw;
        raw.reserve(16384);
        uint32_t t0 = millis();
        while (http.connected() && raw.length() < 16000 && (millis() - t0) < 6000) {
          size_t avail = stream->available();
          if (avail) {
            char buf[512];
            int r = stream->readBytes(buf, min(avail, sizeof(buf) - 1));
            if (r > 0) { buf[r] = 0; raw += buf; }
          } else {
            delay(10);
          }
        }
        if (raw.startsWith("{") || raw.startsWith("[")) {
          title = "JSON · " + url;
          body = raw.substring(0, min((size_t)3000, raw.length()));
        } else {
          body = stripHtmlToReadable(raw, title);
          if (body.length() == 0) body = "(Página recibida sin texto visible)";
        }
      } else {
        title = "Error HTTP " + String(code);
        body = "No se pudo cargar " + url + "\nCódigo: " + String(code);
      }
      http.end();
    } else {
      title = "URL inválida";
      body = "No se pudo abrir la conexión hacia: " + url;
    }
  }

  if (xSemaphoreTake(g_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    g_webUrl = url;
    g_webTitle = title;
    g_webBody = body;
    g_webDirty = true;
    xSemaphoreGive(g_mutex);
  }
  g_webLoading = false;
  vTaskDelete(nullptr);
}

inline void fetchWebPage(const String& url) {
  if (g_webLoading) return;
  g_webLoading = true;
  String* arg = new String(url);
  xTaskCreatePinnedToCore(webFetchTask, "web_fetch", 10240, arg, 1, nullptr, 0);
}

// ============================================================================
// YouTube Music Companion Command Task
// ============================================================================
inline void ytmCmdTask(void* param) {
  String* endpointPtr = (String*)param;
  String ep = *endpointPtr;
  delete endpointPtr;

  if (WiFi.status() == WL_CONNECTED && g_cfg.ytmCompanionUrl.length() > 7) {
    HTTPClient http;
    http.setTimeout(2500);
    String fullUrl = g_cfg.ytmCompanionUrl + ep;
    if (http.begin(fullUrl)) {
      int code = http.GET();
      if (code == 200) {
        String payload = http.getString();
        JsonDocument doc;
        if (deserializeJson(doc, payload) == DeserializationError::Ok) {
          if (xSemaphoreTake(g_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
            g_ytm.companionConnected = true;
            if (doc["title"].is<const char*>())  g_ytm.title  = doc["title"].as<const char*>();
            if (doc["artist"].is<const char*>()) g_ytm.artist = doc["artist"].as<const char*>();
            if (doc["album"].is<const char*>())  g_ytm.album  = doc["album"].as<const char*>();
            if (doc["playing"].is<bool>())       g_ytm.playing = doc["playing"].as<bool>();
            if (doc["progress"].is<int>())       g_ytm.progressPct = doc["progress"].as<int>();
            g_ytmDirty = true;
            xSemaphoreGive(g_mutex);
          }
        }
      }
      http.end();
    }
  }
  vTaskDelete(nullptr);
}

inline void sendYtmCommand(const String& endpoint) {
  String* arg = new String(endpoint);
  xTaskCreatePinnedToCore(ytmCmdTask, "ytm_cmd", 6144, arg, 1, nullptr, 0);
}

} // namespace NetServices
