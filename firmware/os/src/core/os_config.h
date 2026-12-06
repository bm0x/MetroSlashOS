#pragma once
#include <Arduino.h>
#include <Preferences.h>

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

  // Display Refresh Rate & Hardware Transition Animations (v2.2.3)
  uint8_t displayMhz = 12; // 12 (~30Hz default), 14 (~35Hz), 16 (~40Hz) — all glitch-free with dynamic DMA!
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
    displayMhz        = p.getUChar("d_mhz", 12);
    if (displayMhz != 12 && displayMhz != 14 && displayMhz != 16) displayMhz = 12;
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
  }

  // Smart Flash/NVS Wear-Leveling Save: writes ONLY modified keys so SPI1 Flash
  // isn't erased unnecessarily (protects Flash endurance & avoids PSRAM bus stalls!).
  void save() const {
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
  }
};

inline OSConfig g_cfg;
