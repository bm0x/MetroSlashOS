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
  uint8_t bdayMonth = 0; // 0 = desactivado hasta que configures tu fecha real en Ajustes
  uint8_t bdayDay = 0;
  String ownerName = "RAFAEL";

  // Time
  int8_t tzOffsetHours = -3;
  bool format24h = true;

  // Per-App Settings
  String ytmCompanionUrl = "http://192.168.1.100:8090";
  String ytmAccountEmail = "cuenta@gmail.com";
  bool ytmAutoPoll = false;

  String browserHomeUrl = "https://feeds.bbci.co.uk/mundo/rss.xml";
  bool browserReaderMode = true;

  void load() {
    Preferences p;
    p.begin("nmetro", true);
    wifiSsid         = p.getString("w_ssid", "");
    wifiPass         = p.getString("w_pass", "");
    wifiAutoConnect  = p.getBool("w_auto", true);
    bleEnabled       = p.getBool("ble_en", true);
    themeId          = p.getUChar("theme", 0);
    if (themeId > 5) themeId = 0;
    autoThemeByDate  = p.getBool("t_auto", true);
    bdayMonth        = p.getUChar("b_mon", 0);
    bdayDay          = p.getUChar("b_day", 0);
    ownerName        = p.getString("owner", "RAFAEL");
    tzOffsetHours    = p.getChar("tz", -3);
    format24h        = p.getBool("f24h", true);
    ytmCompanionUrl  = p.getString("ytm_url", "http://192.168.1.100:8090");
    ytmAccountEmail  = p.getString("ytm_acc", "cuenta@gmail.com");
    ytmAutoPoll      = p.getBool("ytm_poll", false);
    browserHomeUrl   = p.getString("web_home", "https://feeds.bbci.co.uk/mundo/rss.xml");
    browserReaderMode = p.getBool("web_rdr", true);
    p.end();
  }

  void save() const {
    Preferences p;
    p.begin("nmetro", false);
    p.putString("w_ssid", wifiSsid);
    p.putString("w_pass", wifiPass);
    p.putBool("w_auto", wifiAutoConnect);
    p.putBool("ble_en", bleEnabled);
    p.putUChar("theme", themeId);
    p.putBool("t_auto", autoThemeByDate);
    p.putUChar("b_mon", bdayMonth);
    p.putUChar("b_day", bdayDay);
    p.putString("owner", ownerName);
    p.putChar("tz", tzOffsetHours);
    p.putBool("f24h", format24h);
    p.putString("ytm_url", ytmCompanionUrl);
    p.putString("ytm_acc", ytmAccountEmail);
    p.putBool("ytm_poll", ytmAutoPoll);
    p.putString("web_home", browserHomeUrl);
    p.putBool("web_rdr", browserReaderMode);
    p.end();
  }
};

inline OSConfig g_cfg;
