#pragma once
#include <Arduino.h>
#include <SD.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <Waveshare7HAL.h>
#include <vector>

// ============================================================================
// PIM Storage v1.5 — Persistent Calendar Events & Notes (MicroSD + NVS Fallback)
// ============================================================================

struct CalendarEvent {
  uint16_t year;  // 0 = annual recurring
  uint8_t  month;
  uint8_t  day;
  String   title;
};

struct NoteItem {
  uint32_t id;
  String   title;
  String   body;
};

namespace PIMStorage {

inline std::vector<CalendarEvent> g_events;
inline std::vector<NoteItem>      g_notes;

inline void ensureDataDir() {
  if (BoardHAL::g_state.sd_ok && !SD.exists("/data")) {
    SD.mkdir("/data");
  }
}

inline int daysInMonth(int year, int month) {
  static const int DAYS[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
  if (month < 1 || month > 12) return 30;
  if (month == 2 && ((year % 4 == 0 && year % 100 != 0) || (year % 400 == 0))) return 29;
  return DAYS[month - 1];
}

// Returns 0=Mon .. 6=Sun (Sakamoto's algorithm)
inline int firstWeekdayMon0(int y, int m) {
  static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  if (m < 3) y -= 1;
  int sun0 = (y + y/4 - y/100 + y/400 + t[m - 1] + 1) % 7; // 0=Sun..6=Sat
  return (sun0 + 6) % 7; // Convert to 0=Mon..6=Sun
}

inline void saveEvents() {
  JsonDocument doc;
  JsonArray arr = doc.to<JsonArray>();
  for (const auto& ev : g_events) {
    JsonObject o = arr.add<JsonObject>();
    o["y"] = ev.year;
    o["m"] = ev.month;
    o["d"] = ev.day;
    o["t"] = ev.title;
  }

  String json;
  serializeJson(doc, json);

  // Mirror to NVS (safe up to ~4 KB) and MicroSD (/data/events.json)
  if (json.length() < 3500) {
    sys_iso_flash_begin(); // Level-3: shield RGB DMA while writing flash from Core 1
    Preferences p;
    p.begin("nmetro_pim", false);
    p.putString("events", json);
    p.end();
    sys_iso_flash_end();
  }
  if (BoardHAL::g_state.sd_ok) {
    BoardHAL::SdLockGuard sdGuard; // serialize vs Core 0 hot-plug task
    ensureDataDir();
    File f = SD.open("/data/events.json", FILE_WRITE);
    if (f) { f.print(json); f.close(); }
  }
}

inline void saveNotes() {
  JsonDocument doc;
  JsonArray arr = doc.to<JsonArray>();
  for (const auto& n : g_notes) {
    JsonObject o = arr.add<JsonObject>();
    o["id"] = n.id;
    o["t"]  = n.title;
    o["b"]  = n.body;
  }

  String json;
  serializeJson(doc, json);

  if (json.length() < 3500) {
    sys_iso_flash_begin(); // Level-3: shield RGB DMA while writing flash from Core 1
    Preferences p;
    p.begin("nmetro_pim", false);
    p.putString("notes", json);
    p.end();
    sys_iso_flash_end();
  }
  if (BoardHAL::g_state.sd_ok) {
    BoardHAL::SdLockGuard sdGuard; // serialize vs Core 0 hot-plug task
    ensureDataDir();
    File f = SD.open("/data/notes.json", FILE_WRITE);
    if (f) { f.print(json); f.close(); }
  }
}

inline void load() {
  g_events.clear();
  g_notes.clear();

  // 1. Load Events (prefer MicroSD, fallback to NVS)
  String evJson = "";
  if (BoardHAL::g_state.sd_ok) {
    BoardHAL::SdLockGuard sdGuard;
    if (SD.exists("/data/events.json")) {
      File f = SD.open("/data/events.json", FILE_READ);
      if (f) { evJson = f.readString(); f.close(); }
    }
  }
  if (evJson.length() == 0) {
    Preferences p;
    p.begin("nmetro_pim", true);
    evJson = p.getString("events", "");
    p.end();
  }
  if (evJson.length() > 2) {
    JsonDocument doc;
    if (deserializeJson(doc, evJson) == DeserializationError::Ok && doc.is<JsonArray>()) {
      for (JsonObject o : doc.as<JsonArray>()) {
        g_events.push_back({
          (uint16_t)(o["y"] | 0),
          (uint8_t)(o["m"] | 1),
          (uint8_t)(o["d"] | 1),
          String(o["t"] | "Evento")
        });
      }
    }
  }
  if (g_events.empty()) {
    g_events.push_back({0, 12, 25, "Navidad"});
    g_events.push_back({0,  1,  1, "Año Nuevo"});
    g_events.push_back({0, 10, 31, "Halloween"});
  }

  // 2. Load Notes (prefer MicroSD, fallback to NVS)
  String nJson = "";
  if (BoardHAL::g_state.sd_ok) {
    BoardHAL::SdLockGuard sdGuard;
    if (SD.exists("/data/notes.json")) {
      File f = SD.open("/data/notes.json", FILE_READ);
      if (f) { nJson = f.readString(); f.close(); }
    }
  }
  if (nJson.length() == 0) {
    Preferences p;
    p.begin("nmetro_pim", true);
    nJson = p.getString("notes", "");
    p.end();
  }
  if (nJson.length() > 2) {
    JsonDocument doc;
    if (deserializeJson(doc, nJson) == DeserializationError::Ok && doc.is<JsonArray>()) {
      for (JsonObject o : doc.as<JsonArray>()) {
        g_notes.push_back({
          (uint32_t)(o["id"] | 1),
          String(o["t"] | "Sin título"),
          String(o["b"] | "")
        });
      }
    }
  }
  if (g_notes.empty()) {
    g_notes.push_back({1, "Bienvenido a Nothing-Metro v1.5",
      "Usa esta app para guardar ideas, listas y recordatorios. Tus notas se guardan en MicroSD (/data/notes.json) y en memoria NVS."});
  }
}

inline bool dayHasEvents(int year, int month, int day) {
  for (const auto& ev : g_events) {
    if (ev.month == month && ev.day == day && (ev.year == 0 || ev.year == year)) return true;
  }
  return false;
}

inline void addEvent(uint16_t year, uint8_t month, uint8_t day, const String& title) {
  String t = title;
  t.trim();
  if (t.length() == 0 || g_events.size() >= 48) return;
  g_events.push_back({year, month, day, t});
  saveEvents();
}

inline void deleteEventAt(size_t idx) {
  if (idx < g_events.size()) {
    g_events.erase(g_events.begin() + idx);
    saveEvents();
  }
}

inline uint32_t createNote(const String& title, const String& body) {
  uint32_t nextId = 1;
  for (const auto& n : g_notes) {
    if (n.id >= nextId) nextId = n.id + 1;
  }
  g_notes.insert(g_notes.begin(), {nextId, title, body});
  if (g_notes.size() > 24) g_notes.pop_back();
  saveNotes();
  return nextId;
}

inline void updateNote(uint32_t id, const String& title, const String& body) {
  for (auto& n : g_notes) {
    if (n.id == id) {
      n.title = title.length() > 0 ? title : "Sin título";
      n.body = body;
      saveNotes();
      return;
    }
  }
}

inline void deleteNote(uint32_t id) {
  for (size_t i = 0; i < g_notes.size(); i++) {
    if (g_notes[i].id == id) {
      g_notes.erase(g_notes.begin() + i);
      saveNotes();
      return;
    }
  }
}

} // namespace PIMStorage
