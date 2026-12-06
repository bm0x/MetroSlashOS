#pragma once
#include <Arduino.h>
#include <vector>

// ============================================================================
// PHONE NOTIFICATION CENTER & QUICK REPLY QUEUE (BLE GATT + HTTP WEBHOOK)
// ============================================================================

struct PhoneNotif {
  uint32_t id = 0;
  String app;
  String sender;
  String message;
  String timeStr;
  bool unread = true;
  bool replied = false;
  String replyText;
};

struct OutgoingReply {
  uint32_t notifId = 0;
  String app;
  String sender;
  String reply;
};

namespace NotifCenter {

inline SemaphoreHandle_t g_mutex = nullptr;
inline std::vector<PhoneNotif> g_notifs;
inline std::vector<OutgoingReply> g_replyQueue;
inline uint32_t g_nextId = 1;
inline volatile bool g_dirty = false;
inline volatile bool g_hasNewToast = false;
inline String g_latestToastText = "";

using BleReplyEmitFn = void (*)(const String& payload);
inline BleReplyEmitFn g_bleReplyEmitter = nullptr;

inline void ensureMutex() {
  if (!g_mutex) g_mutex = xSemaphoreCreateMutex();
}

inline void push(const String& app, const String& sender, const String& message) {
  ensureMutex();
  if (xSemaphoreTake(g_mutex, pdMS_TO_TICKS(50)) != pdTRUE) return;

  PhoneNotif n;
  n.id = g_nextId++;
  n.app = app.length() ? app : "Teléfono";
  n.sender = sender.length() ? sender : "Mensaje";
  n.message = message;
  n.unread = true;

  time_t now = time(nullptr);
  struct tm ti;
  localtime_r(&now, &ti);
  char tb[12];
  if (ti.tm_year >= 120) snprintf(tb, sizeof(tb), "%02d:%02d", ti.tm_hour, ti.tm_min);
  else {
    uint32_t m = millis() / 60000UL;
    snprintf(tb, sizeof(tb), "%02lu:%02lu", (unsigned long)((20 + m / 60) % 24), (unsigned long)(m % 60));
  }
  n.timeStr = tb;

  g_notifs.insert(g_notifs.begin(), n);
  if (g_notifs.size() > 14) g_notifs.pop_back();

  g_latestToastText = n.app + " · " + n.sender + ": " + n.message;
  if (g_latestToastText.length() > 46) g_latestToastText = g_latestToastText.substring(0, 44) + "..";
  g_hasNewToast = true;
  g_dirty = true;
  xSemaphoreGive(g_mutex);
}

inline void sendReply(uint32_t notifId, const String& replyText) {
  ensureMutex();
  if (replyText.length() == 0) return;
  String blePayload = "";

  if (xSemaphoreTake(g_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    for (auto& n : g_notifs) {
      if (n.id == notifId) {
        n.unread = false;
        n.replied = true;
        n.replyText = replyText;
        OutgoingReply r{n.id, n.app, n.sender, replyText};
        g_replyQueue.push_back(r);
        if (g_replyQueue.size() > 16) g_replyQueue.erase(g_replyQueue.begin());
        blePayload = "REPLY|" + String(n.id) + "|" + n.sender + "|" + replyText;
        g_dirty = true;
        break;
      }
    }
    xSemaphoreGive(g_mutex);
  }

  if (blePayload.length() > 0 && g_bleReplyEmitter) {
    g_bleReplyEmitter(blePayload);
  }
}

inline void markAllRead() {
  ensureMutex();
  if (xSemaphoreTake(g_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    for (auto& n : g_notifs) n.unread = false;
    g_dirty = true;
    xSemaphoreGive(g_mutex);
  }
}

inline void clearAll() {
  ensureMutex();
  if (xSemaphoreTake(g_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    g_notifs.clear();
    g_dirty = true;
    xSemaphoreGive(g_mutex);
  }
}

inline int unreadCount() {
  ensureMutex();
  int c = 0;
  if (xSemaphoreTake(g_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
    for (const auto& n : g_notifs) if (n.unread) c++;
    xSemaphoreGive(g_mutex);
  }
  return c;
}

} // namespace NotifCenter
