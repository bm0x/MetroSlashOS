#pragma once
#include <Arduino.h>
#include <lvgl.h>
#include <SD.h>
#include <ArduinoJson.h>
#include <Waveshare7HAL.h>

enum ThemeId : uint8_t {
  THEME_NOTHING_METRO = 0,
  THEME_METRO_CLASSIC = 1,
  THEME_NAVIDAD       = 2,
  THEME_ANO_NUEVO     = 3,
  THEME_HALLOWEEN     = 4,
  THEME_CUMPLEANOS    = 5,
  THEME_COUNT         = 6
};

struct ThemePalette {
  uint8_t id;
  const char* name;
  const char* code;
  const char* subtitle;
  const char* banner;
  uint32_t bg;
  uint32_t surface;
  uint32_t surface2;
  uint32_t border;
  uint32_t accent;
  uint32_t accent2;
  uint32_t text;
  uint32_t muted;
  bool particles;
};

namespace ThemeEngine {

inline ThemePalette g_themes[THEME_COUNT] = {
  {
    THEME_NOTHING_METRO,
    "Nothing Metro",
    "NTH-01",
    "AMOLED Negro + Rojo Nothing",
    "NOTHING // METRO OS · SISTEMA ACTIVO",
    0x000000, 0x111111, 0x1B1B1B, 0x2B2B2B,
    0xD71921, 0xFFFFFF, 0xF5F5F5, 0x8E8E93,
    false
  },
  {
    THEME_METRO_CLASSIC,
    "Metro Classic",
    "W10-02",
    "Windows 10 Mobile Azul Cobalto",
    "METRO UI // WINDOWS 10 MOBILE EDITION",
    0x000000, 0x0E131A, 0x17202C, 0x243447,
    0x0078D7, 0x00B7C3, 0xF5F5F5, 0x8FA3B8,
    false
  },
  {
    THEME_NAVIDAD,
    "Navidad",
    "XMAS-25",
    "Pino Profundo + Rojo & Dorado",
    "FELIZ NAVIDAD · EDICIÓN FESTIVA",
    0x06110C, 0x0E2219, 0x153125, 0x254D3B,
    0xD71921, 0xF2C94C, 0xF7FAF8, 0x8FB3A2,
    true
  },
  {
    THEME_ANO_NUEVO,
    "Año Nuevo",
    "NYE-26",
    "Medianoche + Champán Dorado",
    "FELIZ AÑO NUEVO · CUENTA REGRESIVA",
    0x05050A, 0x10101C, 0x19192B, 0x2F2F4A,
    0xE8C56D, 0xFFFFFF, 0xFAF8F0, 0x9C9AB5,
    true
  },
  {
    THEME_HALLOWEEN,
    "Halloween",
    "HWN-31",
    "Nocturno + Calabaza & Violeta",
    "NOCHE DE HALLOWEEN · MODO ESPECIAL",
    0x0A060E, 0x170F20, 0x231630, 0x3A2452,
    0xFF5E1A, 0x9D4EDD, 0xFAF5FF, 0xA691BA,
    true
  },
  {
    THEME_CUMPLEANOS,
    "Cumpleaños",
    "BDAY-00",
    "Celebración Neón Cian & Magenta",
    "¡FELIZ CUMPLEAÑOS! · DÍA ESPECIAL",
    0x080914, 0x12152A, 0x1B203F, 0x2E3766,
    0xFF2E93, 0x00E5FF, 0xF5F9FF, 0x8F9BC2,
    true
  }
};

inline uint8_t g_activeId = THEME_NOTHING_METRO;

inline const ThemePalette& current() {
  return g_themes[g_activeId < THEME_COUNT ? g_activeId : 0];
}

inline const ThemePalette& get(uint8_t id) {
  return g_themes[id < THEME_COUNT ? id : 0];
}

inline void set(uint8_t id) {
  if (id < THEME_COUNT) g_activeId = id;
}

// Optionally load custom accent override from MicroSD: /themes/custom.json
inline void tryLoadSDThemeOverride() {
  if (!BoardHAL::g_state.sd_ok) return;
  BoardHAL::SdLockGuard sdGuard; // serialize vs Core 0 hot-plug task
  if (!SD.exists("/themes/custom.json")) return;
  File f = SD.open("/themes/custom.json", FILE_READ);
  if (!f) return;
  JsonDocument doc;
  if (deserializeJson(doc, f) == DeserializationError::Ok) {
    if (doc["accent"].is<const char*>()) {
      uint32_t acc = (uint32_t)strtoul(doc["accent"].as<const char*>(), nullptr, 16);
      if (acc != 0) g_themes[THEME_NOTHING_METRO].accent = acc;
    }
    if (doc["bg"].is<const char*>()) {
      g_themes[THEME_NOTHING_METRO].bg = (uint32_t)strtoul(doc["bg"].as<const char*>(), nullptr, 16);
    }
  }
  f.close();
}

// Returns recommended seasonal theme for current month/day, or -1 if normal day
inline int detectSeasonalTheme(int month, int day, int bdayMonth, int bdayDay) {
  if (bdayMonth > 0 && bdayDay > 0 && month == bdayMonth && day == bdayDay) return THEME_CUMPLEANOS;
  if ((month == 12 && day >= 15 && day <= 26)) return THEME_NAVIDAD;
  if ((month == 12 && day >= 30) || (month == 1 && day <= 2)) return THEME_ANO_NUEVO;
  if ((month == 10 && day >= 25) || (month == 11 && day <= 1)) return THEME_HALLOWEEN;
  return -1;
}

} // namespace ThemeEngine
