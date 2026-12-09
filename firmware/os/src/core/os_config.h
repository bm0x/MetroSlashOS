#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include <SD.h>
#include <ArduinoJson.h>
#include <Waveshare7HAL.h>

struct OSConfig {
  // Network
  String wifiSsid = "";
  String wifiPass = "";
  bool wifiAutoConnect = true;
  bool bleEnabled = true;

  // Appearance & Seasonal
  uint8_t themeId = 0; // 0=Nothing Metro, 1=Metro Classic, 2=Navidad, 3=Año Nuevo, 4=Halloween, 5=Cumpleaños
  bool autoThemeByDate = true;
  uint8_t bdayMonth = 0; // 0 = desactivado
  uint8_t bdayDay = 0;
  String ownerName = "RAFAEL";

  // Power & Lock Screen (v2.0)
  uint16_t autoLockSec = 60; // 0=OFF, 30, 60, 300
  bool doubleTapWake = true;

  // Minimalist Home Launcher Customization (v2.1)
  bool homeShowMedia  = true;
  bool homeShowNotifs = true;
  bool homeShowGlance = true;

  // Display Refresh Rate & Hardware Transition Animations (v2.7.0 Zero-Glitch 12/14MHz)
  uint8_t displayMhz = 14; // 12 (~30Hz ultra-estable), 14 (~35Hz recomendado), 16 (~40Hz prueba)
  uint8_t animStyle  = 0;  // 0=PUSH, 1=CORTINA, 2=ZOOM, 3=OFF

  // Time
  int8_t tzOffsetHours = -3;
  bool format24h = true;

  // Per-App & OTA Settings
  String ytmCompanionUrl = "http://192.168.1.100:8090";
  String ytmAccountEmail = "cuenta@gmail.com";
  bool ytmAutoPoll = false;

  String browserHomeUrl = "https://feeds.bbci.co.uk/mundo/rss.xml";
  bool browserReaderMode = true;
  String proProxyUrl = "http://192.168.100.115:8787";

  String otaUrl = "";

  // Level-3 Deferred Core-0 Storage Isolator state (ZERO Flash stalls on Core 1!)
  mutable volatile bool     dirtySave     = false;
  mutable volatile bool     dirtyMirrorSD = true;
  mutable volatile uint32_t dirtySaveAtMs = 0;

  void load() {
    Preferences p;
    p.begin("nmetro", true);
    wifiSsid          = p.getString("w_ssid", "");
    wifiPass          = p.getString("w_pass", "");
    wifiAutoConnect   = p.getBool("w_auto", true);
    bleEnabled        = p.getBool("ble_en", true);
    themeId           = p.getUChar("theme", 0);
    if (themeId > 5) themeId = 0;
    autoThemeByDate   = p.getBool("t_auto", true);
    bdayMonth         = p.getUChar("b_mon", 0);
    bdayDay           = p.getUChar("b_day", 0);
    ownerName         = p.getString("owner", "RAFAEL");
    autoLockSec       = p.getUShort("alock", 60);
    doubleTapWake     = p.getBool("dtwake", true);
    homeShowMedia     = p.getBool("h_med", true);
    homeShowNotifs    = p.getBool("h_ntf", true);
    homeShowGlance    = p.getBool("h_gln", true);
    displayMhz        = p.getUChar("d_mhz", 14);
    if (displayMhz != 12 && displayMhz != 14 && displayMhz != 16) displayMhz = 14;
    // One-time v2.7.0 migration: clamp any prior 16/18MHz saved clock down to rock-solid 14MHz!
    bool migrated27   = p.getBool("v27_clk", false);
    animStyle         = p.getUChar("d_anim", 0);
    if (animStyle > 3) animStyle = 0;
    tzOffsetHours     = p.getChar("tz", -3);
    format24h         = p.getBool("f24h", true);
    ytmCompanionUrl   = p.getString("ytm_url", "http://192.168.1.100:8090");
    ytmAccountEmail   = p.getString("ytm_acc", "cuenta@gmail.com");
    ytmAutoPoll       = p.getBool("ytm_poll", false);
    browserHomeUrl    = p.getString("web_home", "https://feeds.bbci.co.uk/mundo/rss.xml");
    browserReaderMode = p.getBool("web_rdr", true);
    proProxyUrl       = p.getString("pro_url", "http://192.168.100.115:8787");
    otaUrl            = p.getString("ota_url", "");
    p.end();
    if (!migrated27) {
      displayMhz = 14;
      Preferences pw;
      pw.begin("nmetro", false);
      pw.putUChar("d_mhz", 14);
      pw.putBool("v27_clk", true);
      pw.end();
    }
  }

  // Zero-loss MicroSD Config Backup & Auto-Restore (survives full USB NVS wipes!)
  // SECURITY: the Wi-Fi password is NEVER written to the SD card anymore (it used
  // to be stored in plain text here). Old backups that still contain "w_pass" are
  // read once for backward compatibility, but the next save rewrites the file
  // without the password.
  void tryRestoreFromSD() {
    if (wifiSsid.length() > 0 || !BoardHAL::g_state.sd_ok) return;
    BoardHAL::SdLockGuard sdGuard;
    if (!SD.exists("/data/config_backup.json")) return;
    File f = SD.open("/data/config_backup.json", FILE_READ);
    if (!f) return;
    JsonDocument doc;
    if (deserializeJson(doc, f) == DeserializationError::Ok) {
      if (doc["w_ssid"].is<const char*>()) wifiSsid = doc["w_ssid"].as<const char*>();
      if (doc["w_pass"].is<const char*>()) wifiPass = doc["w_pass"].as<const char*>();
      if (doc["owner"].is<const char*>())  ownerName = doc["owner"].as<const char*>();
      if (doc["theme"].is<int>())          themeId = (uint8_t)constrain(doc["theme"].as<int>(), 0, 5);
      if (doc["tz"].is<int>())             tzOffsetHours = (int8_t)constrain(doc["tz"].as<int>(), -12, 12);
      if (doc["f24h"].is<bool>())          format24h = doc["f24h"].as<bool>();
      if (doc["alock"].is<int>())          autoLockSec = (uint16_t)doc["alock"].as<int>();
      if (doc["d_anim"].is<int>())         animStyle = (uint8_t)constrain(doc["d_anim"].as<int>(), 0, 3);
      if (doc["pro_url"].is<const char*>()) proProxyUrl = doc["pro_url"].as<const char*>();
      f.close();
      save(false); // Mirror restored settings straight back into NVS!
      Serial.printf("[CFG] Auto-restored Wi-Fi (%s) & settings from MicroSD backup!\n", wifiSsid.c_str());
    } else {
      f.close();
    }
  }

  void backupToSD() const {
    if (!BoardHAL::g_state.sd_ok || wifiSsid.length() == 0) return;
    BoardHAL::SdLockGuard sdGuard;
    if (!SD.exists("/data")) SD.mkdir("/data");
    File f = SD.open("/data/config_backup.json", FILE_WRITE);
    if (!f) return;
    JsonDocument doc;
    doc["w_ssid"]  = wifiSsid;
    // NOTE: wifiPass is intentionally NOT persisted to SD (plain-text leak risk).
    doc["owner"]   = ownerName;
    doc["theme"]   = themeId;
    doc["tz"]      = tzOffsetHours;
    doc["f24h"]    = format24h;
    doc["alock"]   = autoLockSec;
    doc["d_anim"]  = animStyle;
    doc["pro_url"] = proProxyUrl;
    serializeJson(doc, f);
    f.close();
  }

  // Level-3 Isolated Storage Commit: shields RGB DMA with Bus-Calm + VSYNC resync!
  void saveNow(bool mirrorSD = true) const {
    sys_iso_flash_begin();
    Preferences p;
    p.begin("nmetro", false);
    auto putStrDiff = [&](const char* k, const String& v) {
      if (!p.isKey(k) || p.getString(k, "") != v) p.putString(k, v);
    };
    auto putBoolDiff = [&](const char* k, bool v) {
      if (!p.isKey(k) || p.getBool(k, !v) != v) p.putBool(k, v);
    };
    auto putUCharDiff = [&](const char* k, uint8_t v) {
      if (!p.isKey(k) || p.getUChar(k, (uint8_t)(v ^ 1)) != v) p.putUChar(k, v);
    };
    auto putCharDiff = [&](const char* k, int8_t v) {
      if (!p.isKey(k) || p.getChar(k, (int8_t)(v ^ 1)) != v) p.putChar(k, v);
    };
    auto putUShortDiff = [&](const char* k, uint16_t v) {
      if (!p.isKey(k) || p.getUShort(k, (uint16_t)(v ^ 1)) != v) p.putUShort(k, v);
    };

    putStrDiff("w_ssid", wifiSsid);
    putStrDiff("w_pass", wifiPass);
    putBoolDiff("w_auto", wifiAutoConnect);
    putBoolDiff("ble_en", bleEnabled);
    putUCharDiff("theme", themeId);
    putBoolDiff("t_auto", autoThemeByDate);
    putUCharDiff("b_mon", bdayMonth);
    putUCharDiff("b_day", bdayDay);
    putStrDiff("owner", ownerName);
    putUShortDiff("alock", autoLockSec);
    putBoolDiff("dtwake", doubleTapWake);
    putBoolDiff("h_med", homeShowMedia);
    putBoolDiff("h_ntf", homeShowNotifs);
    putBoolDiff("h_gln", homeShowGlance);
    putUCharDiff("d_mhz", displayMhz);
    putUCharDiff("d_anim", animStyle);
    putCharDiff("tz", tzOffsetHours);
    putBoolDiff("f24h", format24h);
    putStrDiff("ytm_url", ytmCompanionUrl);
    putStrDiff("ytm_acc", ytmAccountEmail);
    putBoolDiff("ytm_poll", ytmAutoPoll);
    putStrDiff("web_home", browserHomeUrl);
    putBoolDiff("web_rdr", browserReaderMode);
    putStrDiff("pro_url", proProxyUrl);
    putStrDiff("ota_url", otaUrl);
    p.end();
    sys_iso_flash_end();
    if (mirrorSD) backupToSD();
  }

  // Non-blocking deferred save called from Core 1 UI -> flushed safely on Core 0!
  void save(bool mirrorSD = true) const {
    if (mirrorSD) dirtyMirrorSD = true;
    dirtySaveAtMs = millis() + 450;
    dirtySave = true;
  }

  // Executed strictly inside Core 0 Storage Worker once UI is idle!
  void flushPendingSave() const {
    if (!dirtySave) return;
    uint32_t now = millis();
    if ((int32_t)(now - dirtySaveAtMs) < 0) return;
    if ((int32_t)(now - BoardHAL::g_state.ui_busy_until_ms) < 0) return;
    bool doSd = dirtyMirrorSD;
    dirtySave = false;
    dirtyMirrorSD = false;
    saveNow(doSd);
  }

  // Called right before reboot/shutdown (after RGB DMA is stopped) so zero settings are lost!
  void flushNowIfDirty() const {
    if (!dirtySave) return;
    bool doSd = dirtyMirrorSD;
    dirtySave = false;
    dirtyMirrorSD = false;
    saveNow(doSd);
  }
};

inline OSConfig g_cfg;
