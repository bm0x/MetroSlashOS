#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <SD.h>
#include <WebServer.h>
#include <Preferences.h>
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_ota_ops.h"
#include <Waveshare7HAL.h>
#include "net_services.h"
#include "ota_updater.h"
#include "web_engine.h"
#include "notif_center.h"
#include "../ui/ui_shell.h"
#include "../ui/ui_kit.h"

extern volatile uint32_t g_osCurrentFps;

// ============================================================================
// METROSLASHOS DEVBRIDGE — LIVE TELEMETRY, REMOTE CONTROL & BMP SCREENSHOTS
// ============================================================================
// Works over BOTH USB Serial (115200 baud) and Wi-Fi HTTP (/api/telemetry,
// /api/screenshot.bmp, POST /api/dev) so the PC can inspect live memory,
// TLS errors, navigate screens, and capture pixel-perfect 800x480 screenshots!
//
// SECURITY (v2.8): every Wi-Fi control/telemetry endpoint now requires the
// per-device API token (X-Metro-Token header or ?token= arg). The token is
// generated once on first boot, persisted in NVS and printed over USB serial
// with the DEV:TOKEN command. This kills blind CSRF/drive-by calls from any
// web page or unauthenticated LAN client. USB Serial stays token-free (physical
// access = trusted).
// ============================================================================

namespace DevBridge {

inline String g_serialLine = "";
inline SemaphoreHandle_t g_cmdMutex = nullptr;
inline String g_pendingUiCmd = "";

// ---------------------------------------------------------------------------
// Per-device HTTP API token (NVS-persisted, 32 hex chars, generated on boot)
// ---------------------------------------------------------------------------
inline String g_apiToken = "";
inline bool   g_apiTokenLoaded = false;

inline String getApiToken() {
  if (!g_apiTokenLoaded) {
    Preferences p;
    p.begin("nmetro", true);
    g_apiToken = p.getString("api_tok", "");
    p.end();
    if (g_apiToken.length() != 32) {
      static const char kHex[] = "0123456789abcdef";
      char buf[33];
      for (int i = 0; i < 32; i++) buf[i] = kHex[esp_random() & 0xF];
      buf[32] = '\0';
      g_apiToken = buf;
      sys_iso_flash_begin(); // shield RGB DMA: NVS write may run on Core 1 (serial TOKEN)
      Preferences pw;
      pw.begin("nmetro", false);
      pw.putString("api_tok", g_apiToken);
      pw.end();
      sys_iso_flash_end();
      Serial.printf("[AUTH] Generated HTTP API token: %s\n", g_apiToken.c_str());
    }
    g_apiTokenLoaded = true;
  }
  return g_apiToken;
}

// Returns true when the request carries a valid token; otherwise replies 401.
inline bool requireToken(WebServer& srv) {
  const String tok = getApiToken();
  bool ok = false;
  if (srv.hasHeader("X-Metro-Token")) ok = (srv.header("X-Metro-Token") == tok);
  if (!ok && srv.hasArg("token"))     ok = (srv.arg("token") == tok);
  if (!ok) {
    srv.send(401, "application/json",
             "{\"error\":\"unauthorized\",\"hint\":\"add ?token=<API_TOKEN> or X-Metro-Token header (get it with DEV:TOKEN on USB serial)\"}");
  }
  return ok;
}

inline void enqueueUiCommand(const String& cmd) {
  if (!g_cmdMutex) g_cmdMutex = xSemaphoreCreateMutex();
  if (g_cmdMutex && xSemaphoreTake(g_cmdMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    g_pendingUiCmd = cmd;
    xSemaphoreGive(g_cmdMutex);
  }
}

// Builds a standard 66-byte Windows BMP header (16-bit RGB565 BI_BITFIELDS, top-down)
inline void fillRgb565BmpHeader(uint8_t hdr[66], int32_t w, int32_t h) {
  memset(hdr, 0, 66);
  uint32_t imgBytes = (uint32_t)w * (uint32_t)h * 2;
  uint32_t fileBytes = 66 + imgBytes;
  int32_t negH = -h; // Top-down scanlines match front_fb directly!

  // BITMAPFILEHEADER (14 bytes)
  hdr[0] = 'B'; hdr[1] = 'M';
  memcpy(hdr + 2,  &fileBytes, 4);
  uint32_t off = 66;
  memcpy(hdr + 10, &off, 4);

  // BITMAPINFOHEADER (40 bytes) + 12-byte RGB565 bitmasks immediately after
  uint32_t dibSize = 40;
  memcpy(hdr + 14, &dibSize, 4);
  memcpy(hdr + 18, &w, 4);
  memcpy(hdr + 22, &negH, 4);
  uint16_t planes = 1;
  uint16_t bpp = 16;
  uint32_t comp = 3; // BI_BITFIELDS
  memcpy(hdr + 26, &planes, 2);
  memcpy(hdr + 28, &bpp, 2);
  memcpy(hdr + 30, &comp, 4);
  memcpy(hdr + 34, &imgBytes, 4);

  // RGB565 bitfields masks (R=0xF800, G=0x07E0, B=0x001F)
  uint32_t rMask = 0x0000F800;
  uint32_t gMask = 0x000007E0;
  uint32_t bMask = 0x0000001F;
  memcpy(hdr + 54, &rMask, 4);
  memcpy(hdr + 58, &gMask, 4);
  memcpy(hdr + 62, &bMask, 4);
}

inline String buildTelemetryJson() {
  const esp_partition_t* running = esp_ota_get_running_partition();
  sys_iso_stats_t iso = {};
  sys_iso_get_stats(&iso);
  char buf[580];
  String otaEsc = OtaUpdater::getStatusText();
  otaEsc.replace("\"", "'");
  snprintf(buf, sizeof(buf),
    "{\"os\":\"MetroSlashOS\",\"ver\":\"%s\",\"slot\":\"%s\",\"fps\":%lu,\"vsync\":%lu,"
    "\"sram_free_kb\":%u,\"sram_max_kb\":%u,\"psram_free_kb\":%u,"
    "\"wifi\":%s,\"ip\":\"%s\",\"rssi\":%d,\"ntp\":%s,\"epoch\":%ld,"
    "\"ble\":%s,\"sd\":%s,\"sd_mb\":%llu,\"screen_off\":%s,"
    "\"unread\":%d,\"tls_err\":%d,\"tls_stack\":%d,"
    "\"iso_calm\":%lu,\"iso_resync\":%lu,\"iso_nvs\":%lu,\"ota\":\"%s\"}",
    OtaUpdater::CURRENT_VERSION,
    running ? running->label : "ota_0",
    (unsigned long)g_osCurrentFps,
    (unsigned long)BoardHAL::g_state.antitear.vsync_count,
    (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
    (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
    (unsigned)(ESP.getFreePsram() / 1024),
    (WiFi.status() == WL_CONNECTED) ? "true" : "false",
    (WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString().c_str() : "0.0.0.0",
    (WiFi.status() == WL_CONNECTED) ? (int)WiFi.RSSI() : 0,
    NetServices::g_ntpSynced ? "true" : "false",
    (long)time(nullptr),
    g_cfg.bleEnabled ? "true" : "false",
    BoardHAL::g_state.sd_ok ? "true" : "false",
    (unsigned long long)BoardHAL::g_state.sd_total_mb,
    UIShell::isScreenOff() ? "true" : "false",
    NotifCenter::unreadCount(),
    OtaUpdater::g_lastTlsEspErr,
    OtaUpdater::g_lastTlsStackErr,
    (unsigned long)iso.calm_activations,
    (unsigned long)iso.dma_resyncs,
    (unsigned long)iso.shielded_nvs_writes,
    otaEsc.c_str());
  return String(buf);
}

inline bool saveScreenshotToSD(String& outPath) {
  if (!BoardHAL::g_state.sd_ok || !BoardHAL::g_state.antitear.front_fb) return false;
  BoardHAL::SdLockGuard sdGuard(pdMS_TO_TICKS(200)); // RAII: serialized vs Core 0 hot-plug
  if (!sdGuard.locked) return false;
  if (!SD.exists("/screenshots")) SD.mkdir("/screenshots");
  char p[48];
  snprintf(p, sizeof(p), "/screenshots/shot_%lu.bmp", (unsigned long)(millis() / 1000));
  outPath = p;

  File f = SD.open(p, FILE_WRITE);
  bool ok = false;
  if (f) {
    uint8_t hdr[66];
    fillRgb565BmpHeader(hdr, BoardHAL::LCD_H_RES, BoardHAL::LCD_V_RES);
    f.write(hdr, 66);
    const uint8_t* px = (const uint8_t*)BoardHAL::g_state.antitear.front_fb;
    size_t total = (size_t)BoardHAL::LCD_H_RES * BoardHAL::LCD_V_RES * 2;
    size_t written = 0;
    while (written < total) {
      size_t chunk = min((size_t)8192, total - written);
      f.write(px + written, chunk);
      written += chunk;
      taskYIELD();
    }
    f.close();
    ok = true;
  }
  return ok;
}

inline void streamBmpToHttp(WebServer& srv) {
  const uint8_t* px = (const uint8_t*)BoardHAL::g_state.antitear.front_fb;
  if (!px) {
    srv.send(503, "text/plain", "Framebuffer unavailable");
    return;
  }
  uint8_t hdr[66];
  fillRgb565BmpHeader(hdr, BoardHAL::LCD_H_RES, BoardHAL::LCD_V_RES);
  size_t imgBytes = (size_t)BoardHAL::LCD_H_RES * BoardHAL::LCD_V_RES * 2;
  srv.setContentLength(66 + imgBytes);
  srv.send(200, "image/bmp", "");
  WiFiClient c = srv.client();
  c.write(hdr, 66);
  size_t sent = 0;
  while (sent < imgBytes && c.connected()) {
    size_t chunk = min((size_t)4096, imgBytes - sent);
    size_t w = c.write(px + sent, chunk);
    if (w == 0) break;
    sent += w;
    taskYIELD();
  }
}

inline void streamBmpToSerial() {
  const uint8_t* px = (const uint8_t*)BoardHAL::g_state.antitear.front_fb;
  if (!px) { Serial.println("DEV:ERR NO_FB"); return; }
  uint8_t hdr[66];
  fillRgb565BmpHeader(hdr, BoardHAL::LCD_H_RES, BoardHAL::LCD_V_RES);
  size_t total = 66 + (size_t)BoardHAL::LCD_H_RES * BoardHAL::LCD_V_RES * 2;
  Serial.printf("<<BMP_BEGIN:%u>>\n", (unsigned)total);
  Serial.flush();
  Serial.write(hdr, 66);
  size_t imgBytes = (size_t)BoardHAL::LCD_H_RES * BoardHAL::LCD_V_RES * 2;
  size_t sent = 0;
  while (sent < imgBytes) {
    size_t chunk = min((size_t)2048, imgBytes - sent);
    Serial.write(px + sent, chunk);
    sent += chunk;
    taskYIELD();
  }
  Serial.flush();
  Serial.println("\n<<BMP_END>>");
}

inline String executeCommand(const String& cmdRaw) {
  String cmd = cmdRaw;
  cmd.trim();
  if (cmd == "STAT") {
    return buildTelemetryJson();
  } else if (cmd == "TOKEN") {
    // USB serial only (physical access): reveal the Wi-Fi API token
    return getApiToken();
  } else if (cmd == "SCREEN") {
    streamBmpToSerial();
    return "OK";
  } else if (cmd == "SCREEN_SD") {
    String path;
    if (saveScreenshotToSD(path)) {
      UIKit::showToast(("CAPTURA GUARDADA: " + path).c_str());
      return "OK:" + path;
    }
    return "ERR:NO_SD";
  } else if (cmd.startsWith("NAV ")) {
    UIShell::unlockScreen();
    String dst = cmd.substring(4); dst.trim(); dst.toLowerCase();
    if (dst == "home")        UIShell::navigateTo(UIShell::Page::START_TILES);
    else if (dst == "apps")   UIShell::navigateTo(UIShell::Page::APP_LIST);
    else if (dst == "wifi")   UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::WIFI);
    else if (dst == "ble")    UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::BLUETOOTH);
    else if (dst == "themes") UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::THEMES);
    else if (dst == "appscfg")UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::APP_CONFIG);
    else if (dst == "sys")    UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::SYSTEM_SD);
    else if (dst == "ytm")    UIShell::navigateTo(UIShell::Page::YOUTUBE_MUSIC);
    else if (dst == "web")    UIShell::navigateTo(UIShell::Page::WEB_BROWSER);
    else if (dst == "cal")    UIShell::navigateTo(UIShell::Page::CALENDAR_EVENTS);
    else if (dst == "notes")  UIShell::navigateTo(UIShell::Page::NOTES);
    else return "ERR:UNKNOWN_PAGE";
    return "OK:NAV:" + dst;
  } else if (cmd.startsWith("WEB ")) {
    UIShell::unlockScreen();
    String url = cmd.substring(4); url.trim();
    WebEngine::g_proMode = false;
    UIShell::navigateTo(UIShell::Page::WEB_BROWSER);
    WebEngine::openUrl(url);
    return "OK:WEB:" + url;
  } else if (cmd.startsWith("PRO ")) {
    UIShell::unlockScreen();
    String url = cmd.substring(4); url.trim();
    WebEngine::g_proMode = true;
    UIShell::navigateTo(UIShell::Page::WEB_BROWSER);
    WebEngine::proOpenUrl(url);
    return "OK:PRO:" + url;
  } else if (cmd.startsWith("JS ")) {
    String code = cmd.substring(3); code.trim();
    WebEngine::runJsEvent(code);
    return "OK:JS";
  } else if (cmd == "BACK") {
    UIShell::unlockScreen();
    UIShell::navigateBack();
    return "OK:BACK";
  } else if (cmd == "LOCK") {
    UIShell::lockScreen(true);
    return "OK:LOCK";
  } else if (cmd == "WAKE") {
    UIShell::wakeToLockScreen();
    return "OK:WAKE";
  } else if (cmd == "UNLOCK") {
    UIShell::unlockScreen();
    return "OK:UNLOCK";
  } else if (cmd == "OTA_CHECK") {
    OtaUpdater::checkForUpdate();
    return "OK:OTA_CHECK_STARTED";
  } else if (cmd == "OTA_INSTALL") {
    OtaUpdater::installLatest();
    return "OK:OTA_INSTALL_STARTED";
  } else if (cmd == "OTA_RECOVERY") {
    OtaUpdater::installRecoveryLatest();
    return "OK:OTA_RECOVERY_STARTED";
  } else if (cmd == "REBOOT") {
    UIKit::systemReboot();
    return "OK:REBOOT";
  } else if (cmd == "RECOVERY") {
    UIKit::rebootToRecovery();
    return "OK:RECOVERY";
  }
  return "ERR:UNKNOWN_CMD";
}

inline void processPendingUiCommands() {
  if (!g_cmdMutex) return;
  String cmd = "";
  if (xSemaphoreTake(g_cmdMutex, 0) == pdTRUE) {
    if (g_pendingUiCmd.length() > 0) {
      cmd = g_pendingUiCmd;
      g_pendingUiCmd = "";
    }
    xSemaphoreGive(g_cmdMutex);
  }
  if (cmd.length() > 0) {
    executeCommand(cmd);
  }
}

inline void pollSerial() {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      g_serialLine.trim();
      if (g_serialLine.startsWith("DEV:")) {
        String resp = executeCommand(g_serialLine.substring(4));
        if (resp != "OK") {
          Serial.print("DEV:RESP ");
          Serial.println(resp);
        }
      }
      g_serialLine = "";
    } else if (g_serialLine.length() < 96) {
      g_serialLine += c;
    }
  }
}

inline String buildDashboardHtml() {
  static const char* kHtml = R"HTML(<!DOCTYPE html><html lang="es"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>MetroSlashOS · DevBridge Dashboard</title>
<style>
*{box-sizing:border-box}body{margin:0;background:#080808;color:#f2f2f2;font-family:ui-monospace,Consolas,monospace;padding:14px}
.top{display:flex;justify-content:space-between;align-items:center;border-bottom:1px solid #242424;padding-bottom:10px;margin-bottom:14px;flex-wrap:wrap;gap:8px}
.dot{display:inline-block;width:10px;height:10px;border-radius:50%;background:#d71921;margin-right:8px}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(150px,1fr));gap:10px;margin-bottom:14px}
.stat{background:#121212;border:1px solid #252525;border-radius:4px;padding:10px}
.stat .k{font-size:11px;color:#888;text-transform:uppercase}.stat .v{font-size:18px;font-weight:700;margin-top:4px;color:#fff}
.red{color:#d71921!important}.ok{color:#2ed573!important}
.main{display:grid;grid-template-columns:1.35fr 1fr;gap:14px}@media(max-width:900px){.main{grid-template-columns:1fr}}
.card{background:#111;border:1px solid #242424;border-radius:4px;padding:12px}
.tag{font-size:11px;color:#d71921;letter-spacing:1.2px;margin-bottom:8px;text-transform:uppercase}
#scr{width:100%;height:auto;border:1px solid #2c2c2c;border-radius:3px;background:#000;display:block}
.btns{display:flex;flex-wrap:wrap;gap:6px;margin-top:8px}
button,a.b{background:#1d1d1d;color:#eee;border:1px solid #333;padding:8px 11px;border-radius:3px;cursor:pointer;font:inherit;font-size:12px;text-decoration:none}
button:hover,a.b:hover{border-color:#d71921}button.pri{background:#d71921;border-color:#d71921;color:#fff;font-weight:700}
input{width:100%;padding:8px;background:#090909;color:#fff;border:1px solid #333;border-radius:3px;font:inherit;margin-top:6px}
#log{margin-top:8px;font-size:12px;color:#2ed573;min-height:18px}
</style></head><body>
<div class="top">
  <div><span class="dot"></span><b>METROSLASHOS</b> · DEVBRIDGE CONTROL CENTER</div>
  <div class="btns" style="margin:0"><a class="b" href="/ytm">PUENTE TELÉFONO</a><a class="b" href="/api/telemetry?token=__TOKEN__" target="_blank">JSON</a></div>
</div>
<div class="grid">
  <div class="stat"><div class="k">Versión / Slot</div><div class="v red" id="s_ver">...</div></div>
  <div class="stat"><div class="k">Refresco VSYNC</div><div class="v ok" id="s_fps">...</div></div>
  <div class="stat"><div class="k">SRAM Libre / Bloque</div><div class="v" id="s_sram">...</div></div>
  <div class="stat"><div class="k">Octal PSRAM Libre</div><div class="v" id="s_psram">...</div></div>
  <div class="stat"><div class="k">Wi-Fi / RSSI</div><div class="v" id="s_wifi">...</div></div>
  <div class="stat"><div class="k">MicroSD / BLE / NTP</div><div class="v" id="s_hw">...</div></div>
</div>
<div class="main">
  <div class="card">
    <div class="tag">VISTA EN VIVO DEL FRAMEBUFFER (800x480 RGB565)</div>
    <img id="scr" src="/api/screenshot.bmp?token=__TOKEN__" alt="Pantalla MetroSlashOS">
    <div class="btns">
      <button class="pri" onclick="snap()">ACTUALIZAR CAPTURA</button>
      <button id="abtn" onclick="toggleAuto()">AUTO 3s: OFF</button>
      <a class="b" href="/api/screenshot.bmp?token=__TOKEN__" download="metroslash_screen.bmp">DESCARGAR BMP</a>
      <button onclick="run('SCREEN_SD')">GUARDAR EN SD</button>
    </div>
    <div id="ota_bar" style="margin-top:10px;font-size:12px;color:#aaa">OTA: ...</div>
  </div>
  <div class="card">
    <div class="tag">NAVEGACIÓN Y CONTROL REMOTO</div>
    <div class="btns">
      <button class="pri" onclick="run('NAV home')">INICIO</button>
      <button onclick="run('NAV apps')">APPS</button>
      <button onclick="run('NAV ytm')">YT MUSIC</button>
      <button onclick="run('NAV web')">NAVEGADOR</button>
      <button onclick="run('NAV cal')">AGENDA</button>
      <button onclick="run('NAV notes')">NOTAS</button>
      <button onclick="run('NAV wifi')">WI-FI</button>
      <button onclick="run('NAV ble')">BLE</button>
      <button onclick="run('NAV themes')">TEMAS</button>
      <button onclick="run('NAV sys')">SISTEMA</button>
      <button onclick="run('BACK')">ATRÁS</button>
    </div>
    <div class="tag" style="margin-top:14px">ENERGÍA Y OTA GITHUB</div>
    <div class="btns">
      <button onclick="run('UNLOCK')">DESBLOQUEAR</button>
      <button onclick="run('LOCK')">BLOQUEAR</button>
      <button class="pri" onclick="run('OTA_CHECK')">BUSCAR OTA GITHUB</button>
      <button onclick="run('REBOOT')">REINICIAR</button>
      <button onclick="run('RECOVERY')">RECOVERY</button>
    </div>
    <div class="tag" style="margin-top:14px">ABRIR WEB EN METRONET v2.0 (NATIVO O MODO PRO)</div>
    <input id="wurl" value="app://demo" placeholder="URL (ej. app://demo o https://es.m.wikipedia.org/wiki/ESP32)">
    <div class="btns">
      <button class="pri" onclick="run('WEB '+document.getElementById('wurl').value)">ABRIR NATIVO (HTML+JS)</button>
      <button onclick="run('PRO '+document.getElementById('wurl').value)">ABRIR MODO PRO (CHROMIUM)</button>
    </div>
    <div id="log">Listo.</div>
  </div>
</div>
<script>
const T='__TOKEN__';
let autoT=null;
async function poll(){
  try{
    const d=await(await fetch('/api/telemetry?token='+T)).json();
    document.getElementById('s_ver').textContent='v'+d.ver+' ('+d.slot+')';
    document.getElementById('s_fps').textContent=d.fps+' HZ';
    document.getElementById('s_sram').textContent=d.sram_free_kb+' / '+d.sram_max_kb+' KB';
    document.getElementById('s_psram').textContent=(d.psram_free_kb/1024).toFixed(2)+' MB';
    document.getElementById('s_wifi').textContent=d.ip+' ('+d.rssi+'dBm)';
    document.getElementById('s_hw').textContent=(d.sd?'SD ':'-- ')+(d.ble?'BLE ':'-- ')+(d.ntp?'NTP':'--');
    document.getElementById('ota_bar').textContent='OTA: '+d.ota;
  }catch(e){}
}
function snap(){document.getElementById('scr').src='/api/screenshot.bmp?t='+Date.now()+'&token='+T;}
function toggleAuto(){
  const b=document.getElementById('abtn');
  if(autoT){clearInterval(autoT);autoT=null;b.textContent='AUTO 3s: OFF';}
  else{snap();autoT=setInterval(snap,3000);b.textContent='AUTO 3s: ON';}
}
async function run(c){
  const r=await(await fetch('/api/dev?token='+T+'&cmd='+encodeURIComponent(c),{method:'POST'})).text();
  document.getElementById('log').textContent='> '+c+' => '+r;
  setTimeout(()=>{poll();snap();},650);
}
poll();setInterval(poll,2500);
</script></body></html>)HTML";
  String html(kHtml);
  html.replace("__TOKEN__", getApiToken());
  return html;
}

} // namespace DevBridge
