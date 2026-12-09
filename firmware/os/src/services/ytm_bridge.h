#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <BLE.h>
#include <hid/HIDTypes.h>
#include "net_services.h"
#include "notif_center.h"
#include "dev_bridge.h"
#include "../ui/ui_shell.h"

// ============================================================================
// YOUTUBE MUSIC PHONE BRIDGE — BLE 5.0 HID MEDIA REMOTE + QR HTTP COMPANION
// ============================================================================
// 1. BLE HID Consumer Control (Usage Page 0x0C):
//    Pair your Android/iPhone once with "Nothing-Metro-S3" in Bluetooth settings.
//    Every Play/Pause, Next, Prev, Vol+, Vol-, Mute tap on the ESP32-S3 sends a
//    native OS media keypress directly to YouTube Music on your phone!
// 2. Embedded Wi-Fi HTTP Phone Bridge (http://<ESP32_IP>/ytm):
//    Scan the live QR code on the ESP32-S3 screen to pair your phone, open
//    YouTube Music in 1 tap, and push live track title/artist metadata!
// ============================================================================

namespace YtmBridge {

static constexpr uint8_t HID_REPORT_ID_MEDIA = 1;
static constexpr uint8_t MEDIA_VOL_UP     = (1 << 0);
static constexpr uint8_t MEDIA_VOL_DOWN   = (1 << 1);
static constexpr uint8_t MEDIA_MUTE       = (1 << 2);
static constexpr uint8_t MEDIA_PLAY_PAUSE = (1 << 3);
static constexpr uint8_t MEDIA_NEXT_TRACK = (1 << 4);
static constexpr uint8_t MEDIA_PREV_TRACK = (1 << 5);

static const uint8_t kMediaReportMap[] = {
  USAGE_PAGE(1),      0x0C, // Consumer
  USAGE(1),           0x01, // Consumer Control
  COLLECTION(1),      0x01, // Application
  REPORT_ID(1),       HID_REPORT_ID_MEDIA,
  LOGICAL_MINIMUM(1), 0x00,
  LOGICAL_MAXIMUM(1), 0x01,
  REPORT_SIZE(1),     0x01,
  REPORT_COUNT(1),    0x06,
  USAGE(1),           0xE9, // Volume Up
  USAGE(1),           0xEA, // Volume Down
  USAGE(1),           0xE2, // Mute
  USAGE(1),           0xCD, // Play/Pause
  USAGE(1),           0xB5, // Scan Next Track
  USAGE(1),           0xB6, // Scan Previous Track
  HIDINPUT(1),        0x02, // Data, Variable, Absolute
  REPORT_SIZE(1),     0x02,
  REPORT_COUNT(1),    0x01,
  HIDINPUT(1),        0x01, // Constant padding
  END_COLLECTION(0)
};

inline bool g_hidReady = false;
inline volatile bool g_hidPhoneConnected = false;
inline String g_hidPeerAddr = "";
inline BLECharacteristic g_mediaChar;
inline BLECharacteristic g_notifRxChar;
inline BLECharacteristic g_notifTxChar;

inline bool g_httpStarted = false;
inline bool g_phoneWebPaired = false;
inline String g_lastCmd = "none";
inline uint32_t g_cmdSeq = 0;
inline WebServer g_http(80);

inline void initBleHid() {
  if (g_hidReady || !NetServices::g_bleInitialized) return;

  BLESecurity sec = BLE.getSecurity();
  sec.setIOCapability(BLEIOCapability::NoInputNoOutput);
  sec.setAuthenticationMode(true, false, true); // Bonding + LE Secure Connections

  BLEServer server = BLE.createServer();
  if (!server) return;

  server.onConnect([](BLEServer, const BLEConnInfo& conn) {
    g_hidPhoneConnected = true;
    g_hidPeerAddr = conn.getAddress().toString().c_str();
    NetServices::g_ytm.companionConnected = true;
    NetServices::g_ytmDirty = true;
    Serial.printf("[YTM-HID] Phone connected: %s\n", g_hidPeerAddr.c_str());
  });
  server.onDisconnect([](BLEServer, const BLEConnInfo&, uint8_t) {
    g_hidPhoneConnected = false;
    g_hidPeerAddr = "";
    NetServices::g_ytm.companionConnected = g_phoneWebPaired;
    NetServices::g_ytmDirty = true;
    BLE.startAdvertising();
    Serial.println("[YTM-HID] Phone disconnected -> re-advertising");
  });

  BLEHIDDevice hid(server);
  hid.manufacturer("MetroSlashOS");
  hid.pnp(0x02, 0x05AC, 0x820A, 0x0210);
  hid.hidInfo(0x00, 0x01);
  hid.reportMap(kMediaReportMap, sizeof(kMediaReportMap));
  hid.setBatteryLevel(100);
  g_mediaChar = hid.inputReport(HID_REPORT_ID_MEDIA);

  // Custom BLE Notification, Song Metadata & Quick-Reply GATT Service (0xFFF0):
  //  - 0xFFF1 (Write): Phone sends "APP|SENDER|MESSAGE" or "META|TITLE|ARTIST|ALBUM"
  //  - 0xFFF2 (Notify): ESP32 sends "REPLY|ID|SENDER|TEXT"
  BLEService notifSvc = server.createService(BLEUUID((uint16_t)0xFFF0));
  if (notifSvc) {
    g_notifRxChar = notifSvc.createCharacteristic(
        BLEUUID((uint16_t)0xFFF1),
        BLEProperty::Read | BLEProperty::Write,
        BLEPermission::ReadWriteOpen);
    if (g_notifRxChar) {
      g_notifRxChar.onWrite([](BLECharacteristic chr, const BLEConnInfo&) {
        String raw = chr.getStringValue();
        raw.trim();
        if (raw.length() == 0) return;
        if (raw.startsWith("META|")) {
          int p1 = raw.indexOf('|', 5);
          int p2 = (p1 >= 0) ? raw.indexOf('|', p1 + 1) : -1;
          if (p1 > 5) {
            NetServices::g_ytm.title = raw.substring(5, p1);
            NetServices::g_ytm.artist = (p2 > p1) ? raw.substring(p1 + 1, p2) : raw.substring(p1 + 1);
            if (p2 > p1) NetServices::g_ytm.album = raw.substring(p2 + 1);
            NetServices::g_ytm.playing = true;
            NetServices::g_ytmDirty = true;
          }
          return;
        }
        int p1 = raw.indexOf('|');
        int p2 = (p1 >= 0) ? raw.indexOf('|', p1 + 1) : -1;
        if (p1 > 0 && p2 > p1) {
          NotifCenter::push(raw.substring(0, p1), raw.substring(p1 + 1, p2), raw.substring(p2 + 1));
        } else {
          NotifCenter::push("Bluetooth", "Teléfono", raw);
        }
      });
    }
    g_notifTxChar = notifSvc.createCharacteristic(
        BLEUUID((uint16_t)0xFFF2),
        BLEProperty::Read | BLEProperty::Notify,
        BLEPermission::ReadWriteOpen);
  }

  NotifCenter::g_bleReplyEmitter = [](const String& payload) {
    if (g_hidReady && g_hidPhoneConnected && g_notifTxChar) {
      g_notifTxChar.setValue(payload.c_str());
      g_notifTxChar.notify();
    }
  };

  server.start();

  BLEAdvertising adv = BLE.getAdvertising();
  adv.setAppearance(BLE_APPEARANCE_HID_GENERIC);
  adv.setScanResponse(true);
  adv.start();

  g_hidReady = true;
  Serial.println("[YTM-HID] BLE Consumer Control Media Remote advertising as 'MetroSlashOS-S3'");
}

inline void sendMediaKey(uint8_t bitMask, const char* cmdName) {
  g_lastCmd = cmdName;
  g_cmdSeq++;
  if (!(g_hidReady && g_hidPhoneConnected && g_mediaChar)) return;
  uint8_t press = bitMask;
  g_mediaChar.setValue(&press, 1);
  g_mediaChar.notify();

  if (xPortGetCoreID() == 1) {
    // Called from an LVGL click callback (Core 1): NEVER block the UI task for
    // 28 ms. Schedule the HID release with a one-shot LVGL timer instead.
    static lv_timer_t* s_releaseTimer = nullptr;
    if (s_releaseTimer) lv_timer_delete(s_releaseTimer);
    s_releaseTimer = lv_timer_create([](lv_timer_t* t) {
      uint8_t release = 0x00;
      if (g_mediaChar) { g_mediaChar.setValue(&release, 1); g_mediaChar.notify(); }
      lv_timer_delete(t);
    }, 28, nullptr);
    lv_timer_set_repeat_count(s_releaseTimer, 1);
  } else {
    // Core 0 (radio/HTTP/BLE task): a short blocking delay is harmless here.
    delay(28);
    uint8_t release = 0x00;
    g_mediaChar.setValue(&release, 1);
    g_mediaChar.notify();
  }
}

inline String getPairingUrl() {
  if (WiFi.status() == WL_CONNECTED) {
    return "http://" + WiFi.localIP().toString() + "/ytm";
  }
  return "METROSLASHOS-S3://PAIR-BLE";
}

// ---- Input sanitization & output escaping (kills stored-XSS chains) ----
// Strips control characters and caps length on untrusted POST/BLE fields.
inline String sanitizeField(const String& in, size_t maxLen) {
  String out;
  out.reserve(in.length() < maxLen ? in.length() : maxLen);
  for (unsigned i = 0; i < in.length() && out.length() < maxLen; i++) {
    char c = in[i];
    if ((unsigned char)c < 32) continue; // no control chars
    out += c;
  }
  return out;
}

// Escapes a string for embedding inside a single-quoted HTML attribute.
inline String htmlAttrEsc(String s) {
  s.replace("&", "&amp;");
  s.replace("'", "&#39;");
  s.replace("<", "&lt;");
  s.replace(">", "&gt;");
  return s;
}

// Escapes a string for embedding inside a JSON string value.
inline String jsonEsc(const String& in) {
  String out;
  out.reserve(in.length() + 8);
  for (unsigned i = 0; i < in.length(); i++) {
    char c = in[i];
    unsigned char u = (unsigned char)c;
    if (u < 32) { // control chars -> \n \r \t or skipped
      if (c == '\n') out += "\\n";
      else if (c == '\r') out += "\\r";
      else if (c == '\t') out += "\\t";
      continue;
    }
    if (c == '\\' || c == '"') { out += '\\'; }
    out += c;
  }
  return out;
}

inline String buildPhoneHtml() {
  String ip = WiFi.localIP().toString();
  String hidStatus = g_hidPhoneConnected ? "CONECTADO (CONTROL DIRECTO ACTIVO)" : "NO VINCULADO AÚN";
  String html =
    "<!DOCTYPE html><html lang='es'><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>MetroSlashOS · Puente Móvil</title>"
    "<style>"
    "body{margin:0;background:#000;color:#f5f5f5;font-family:system-ui,sans-serif;padding:18px}"
    ".card{background:#121212;border:1px solid #2b2b2b;padding:16px;margin-bottom:14px}"
    ".tag{color:#d71921;font-size:12px;letter-spacing:1px;font-weight:700}"
    "h1{margin:6px 0 10px;font-size:22px;letter-spacing:1px}"
    "input{width:100%;box-sizing:border-box;background:#000;color:#fff;border:1px solid #3a3a3a;padding:10px;margin:6px 0 10px;font-size:15px}"
    ".btn{display:block;width:100%;background:#d71921;color:#fff;border:0;padding:13px;font-size:15px;font-weight:700;text-align:center;text-decoration:none;cursor:pointer;margin-top:8px}"
    ".btn2{background:#1f1f1f;border:1px solid #3a3a3a}"
    ".row{display:flex;gap:8px}.row button{flex:1}"
    ".muted{color:#9a9a9a;font-size:13px;line-height:1.45}"
    "</style></head><body>"
    "<div class='card'><div class='tag'>METROSLASHOS v2.1</div>"
    "<h1>PUENTE TELÉFONO · YTM · NOTIF</h1>"
    "<div class='muted'>ESP32 IP: <b>" + ip + "</b><br>"
    "Bluetooth HID: <b style='color:" + String(g_hidPhoneConnected ? "#2ed573" : "#ffa502") + "'>" + hidStatus + "</b></div>"
    "<div class='row'><a class='btn' href='/dev?token=" + DevBridge::getApiToken() + "'>ABRIR DASHBOARD DEVBRIDGE (/dev) -></a></div>"
    "<a class='btn btn2' href='https://music.youtube.com' target='_blank'>ABRIR YOUTUBE MUSIC EN ESTE TELÉFONO -></a>"
    "<div class='row'><button class='btn btn2' onclick=\"fetch('/api/lock?mode=lock&token='+TOK,{method:'POST'})\">BLOQUEAR PANTALLA</button>"
    "<button class='btn btn2' onclick=\"fetch('/api/lock?mode=wake&token='+TOK,{method:'POST'})\">DESPERTAR</button>"
    "<a class='btn btn2' href='/api/screenshot.bmp?token=" + DevBridge::getApiToken() + "' target='_blank'>CAPTURA BMP</a></div>"
    "</div>"
    "<div class='card'><div class='tag'>PASO 1 · CONTROL DIRECTO (SIN APPS)</div>"
    "<p class='muted'>Abre <b>Ajustes &gt; Bluetooth</b> en tu teléfono y vincula <b>MetroSlashOS-S3</b>. "
    "Desde ese momento los botones Play/Pausa, Siguiente, Anterior y Volumen del ESP32 controlarán YouTube Music en tiempo real.</p></div>"
    "<div class='card'><div class='tag'>PASO 2 · SINCRONIZAR PISTA EN PANTALLA</div>"
    "<form action='/api/meta' method='POST'>"
    "<input type='hidden' name='token' value='" + DevBridge::getApiToken() + "'>"
    "<input name='title' placeholder='Título de la canción' value='" + htmlAttrEsc(NetServices::g_ytm.title) + "'>"
    "<input name='artist' placeholder='Artista' value='" + htmlAttrEsc(NetServices::g_ytm.artist) + "'>"
    "<input name='album' placeholder='Álbum / Playlist' value='" + htmlAttrEsc(NetServices::g_ytm.album) + "'>"
    "<button class='btn' type='submit'>ENVIAR METADATOS AL ESP32</button>"
    "</form></div>"
    "<div class='card'><div class='tag'>PASO 3 · NOTIFICACIONES Y RESPUESTAS</div>"
    "<p class='muted'>Para recibir WhatsApp/SMS en el ESP32: usa MacroDroid/Tasker (Android) o Atajos (iPhone) enviando un POST a <b>http://" + ip + "/api/notify</b> (campos: app, sender, msg) o por BLE GATT servicio <b>0xFFF0 / 0xFFF1</b>.</p>"
    "<form action='/api/notify' method='POST'>"
    "<input type='hidden' name='token' value='" + DevBridge::getApiToken() + "'>"
    "<input name='app' placeholder='App (ej. WhatsApp)' value='WhatsApp'>"
    "<input name='sender' placeholder='Remitente' value='Mi Teléfono'>"
    "<input name='msg' placeholder='Escribe una notificación de prueba...'>"
    "<button class='btn btn2' type='submit'>ENVIAR NOTIFICACIÓN AL ESP32</button>"
    "</form></div>"
    "<div class='card'><div class='tag'>CONTROL RÁPIDO BIDIRECCIONAL</div><div class='row'>"
    "<button class='btn btn2' onclick=\"fetch('/api/cmd?c=prev&token='+TOK,{method:'POST'})\">|&lt; ANT</button>"
    "<button class='btn' onclick=\"fetch('/api/cmd?c=toggle&token='+TOK,{method:'POST'})\">PLAY / PAUSA</button>"
    "<button class='btn btn2' onclick=\"fetch('/api/cmd?c=next&token='+TOK,{method:'POST'})\">SIG &gt;|</button>"
    "<div class='card'><div class='tag'>RESPUESTAS DESDE EL ESP32 (EN VIVO)</div>"
    "<div id='rep' class='muted'>Esperando respuestas...</div></div>"
    "<script>const TOK='" + DevBridge::getApiToken() + "';"
    "setInterval(()=>{fetch('/api/replies?token='+TOK).then(r=>r.json()).then(a=>{"
    "const el=document.getElementById('rep');"
    "if(!a.length){el.textContent='Sin respuestas aún.';return;}"
    "el.innerHTML='';"
    "a.forEach(x=>{const b=document.createElement('b');b.textContent=x.sender;"
    "el.appendChild(b);el.appendChild(document.createTextNode(': '+x.reply));"
    "el.appendChild(document.createElement('br'));});"
    "}).catch(()=>{});},3000);</script>"
    "</body></html>";
  return html;
}

inline void startHttpBridgeIfReady() {
  if (g_httpStarted || WiFi.status() != WL_CONNECTED) return;

  // Collect the auth header so requireToken() can validate X-Metro-Token
  const char* hdrKeys[] = {"X-Metro-Token"};
  g_http.collectHeaders(hdrKeys, 1);

  g_http.on("/", HTTP_GET, []() {
    g_phoneWebPaired = true;
    NetServices::g_ytm.companionConnected = true;
    NetServices::g_ytmDirty = true;
    g_http.send(200, "text/html; charset=utf-8", buildPhoneHtml());
  });

  g_http.on("/ytm", HTTP_GET, []() {
    g_phoneWebPaired = true;
    NetServices::g_ytm.companionConnected = true;
    NetServices::g_ytmDirty = true;
    g_http.send(200, "text/html; charset=utf-8", buildPhoneHtml());
  });

  g_http.on("/api/meta", HTTP_POST, []() {
    g_phoneWebPaired = true;
    if (g_http.hasArg("title") && g_http.arg("title").length() > 0)
      NetServices::g_ytm.title = sanitizeField(g_http.arg("title"), 120);
    if (g_http.hasArg("artist") && g_http.arg("artist").length() > 0)
      NetServices::g_ytm.artist = sanitizeField(g_http.arg("artist"), 120);
    if (g_http.hasArg("album") && g_http.arg("album").length() > 0)
      NetServices::g_ytm.album = sanitizeField(g_http.arg("album"), 120);
    NetServices::g_ytm.playing = true;
    NetServices::g_ytm.progressPct = 5;
    NetServices::g_ytm.companionConnected = true;
    NetServices::g_ytmDirty = true;
    g_http.sendHeader("Location", "/ytm");
    g_http.send(303, "text/plain", "OK");
  });

  g_http.on("/api/cmd", HTTP_POST, []() {
    if (!DevBridge::requireToken(g_http)) return;
    String c = g_http.arg("c");
    if (c == "toggle") {
      NetServices::g_ytm.playing = !NetServices::g_ytm.playing;
      sendMediaKey(MEDIA_PLAY_PAUSE, NetServices::g_ytm.playing ? "play" : "pause");
    } else if (c == "next") {
      sendMediaKey(MEDIA_NEXT_TRACK, "next");
    } else if (c == "prev") {
      sendMediaKey(MEDIA_PREV_TRACK, "prev");
    }
    NetServices::g_ytmDirty = true;
    g_http.send(200, "application/json", "{\"ok\":true}");
  });

  g_http.on("/api/state", HTTP_GET, []() {
    if (!DevBridge::requireToken(g_http)) return;
    String j = "{\"playing\":" + String(NetServices::g_ytm.playing ? "true" : "false") +
               ",\"hid\":" + String(g_hidPhoneConnected ? "true" : "false") +
               ",\"cmd\":\"" + g_lastCmd + "\",\"seq\":" + String(g_cmdSeq) +
               ",\"unread\":" + String(NotifCenter::unreadCount()) + "}";
    g_http.send(200, "application/json", j);
  });

  g_http.on("/api/notify", HTTP_POST, []() {
    g_phoneWebPaired = true;
    String app = g_http.hasArg("app") ? sanitizeField(g_http.arg("app"), 40) : "Teléfono";
    String sender = g_http.hasArg("sender") ? sanitizeField(g_http.arg("sender"), 60) : "Mensaje";
    String msg = g_http.hasArg("msg") ? sanitizeField(g_http.arg("msg"), 400)
                                      : sanitizeField(g_http.arg("plain"), 400);
    msg.trim();
    if (msg.length() > 0) {
      NotifCenter::push(app, sender, msg);
    }
    if (g_http.hasArg("app") || g_http.hasArg("sender")) {
      g_http.sendHeader("Location", "/ytm");
      g_http.send(303, "text/plain", "OK");
    } else {
      g_http.send(200, "application/json", "{\"ok\":true}");
    }
  });

  g_http.on("/api/replies", HTTP_GET, []() {
    if (!DevBridge::requireToken(g_http)) return;
    String out = "[";
    NotifCenter::ensureMutex();
    if (xSemaphoreTake(NotifCenter::g_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
      for (size_t i = 0; i < NotifCenter::g_replyQueue.size(); i++) {
        const auto& r = NotifCenter::g_replyQueue[i];
        if (i > 0) out += ",";
        out += "{\"id\":" + String(r.notifId) + ",\"app\":\"" + jsonEsc(r.app) +
               "\",\"sender\":\"" + jsonEsc(r.sender) + "\",\"reply\":\"" + jsonEsc(r.reply) + "\"}";
      }
      xSemaphoreGive(NotifCenter::g_mutex);
    }
    out += "]";
    g_http.send(200, "application/json", out);
  });

  g_http.on("/api/lock", HTTP_POST, []() {
    if (!DevBridge::requireToken(g_http)) return;
    String mode = g_http.arg("mode");
    DevBridge::enqueueUiCommand(mode == "wake" ? "WAKE" : "LOCK");
    g_http.send(200, "application/json", "{\"ok\":true}");
  });

  g_http.on("/dev", HTTP_GET, []() {
    if (!DevBridge::requireToken(g_http)) return;
    g_http.send(200, "text/html; charset=utf-8", DevBridge::buildDashboardHtml());
  });

  g_http.on("/api/telemetry", HTTP_GET, []() {
    if (!DevBridge::requireToken(g_http)) return;
    g_http.send(200, "application/json", DevBridge::buildTelemetryJson());
  });

  g_http.on("/api/screenshot.bmp", HTTP_GET, []() {
    if (!DevBridge::requireToken(g_http)) return;
    DevBridge::streamBmpToHttp(g_http);
  });

  g_http.on("/api/screenshot", HTTP_GET, []() {
    if (!DevBridge::requireToken(g_http)) return;
    DevBridge::streamBmpToHttp(g_http);
  });

  g_http.on("/api/dev", HTTP_POST, []() {
    if (!DevBridge::requireToken(g_http)) return;
    String cmd = g_http.arg("cmd");
    cmd.trim();
    if (cmd == "STAT") {
      g_http.send(200, "text/plain", DevBridge::buildTelemetryJson());
    } else if (cmd == "OTA_CHECK") {
      OtaUpdater::checkForUpdate();
      g_http.send(200, "text/plain", "OK:OTA_CHECK_STARTED");
    } else if (cmd == "OTA_INSTALL") {
      OtaUpdater::installLatest();
      g_http.send(200, "text/plain", "OK:OTA_INSTALL_STARTED");
    } else if (cmd == "OTA_RECOVERY") {
      OtaUpdater::installRecoveryLatest();
      g_http.send(200, "text/plain", "OK:OTA_RECOVERY_STARTED");
    } else {
      // Strictly cross-core isolated: enqueue UI commands from Core 0 HTTP -> Core 1 LVGL!
      DevBridge::enqueueUiCommand(cmd);
      g_http.send(200, "text/plain", "OK:QUEUED:" + cmd);
    }
  });

  g_http.begin();
  g_httpStarted = true;
  Serial.printf("[YTM-HTTP] Phone QR Bridge live at %s\n", getPairingUrl().c_str());
  Serial.printf("[YTM-HTTP] API token (DEV:TOKEN): %s\n", DevBridge::getApiToken().c_str());
}

inline void poll() {
  static uint32_t lastAdvGuardMs = 0;
  if (!g_hidReady && NetServices::g_bleInitialized) {
    initBleHid();
  }
  // Keep BLE HID advertising resilient if phone disconnected & BLE is enabled
  if (g_hidReady && g_cfg.bleEnabled && !g_hidPhoneConnected && !NetServices::g_bleScanning) {
    uint32_t now = millis();
    if (now - lastAdvGuardMs >= 15000) {
      lastAdvGuardMs = now;
      BLE.startAdvertising();
    }
  }
  if (!g_httpStarted && WiFi.status() == WL_CONNECTED) {
    startHttpBridgeIfReady();
  }
  if (g_httpStarted) {
    g_http.handleClient();
  }
}

} // namespace YtmBridge
