#pragma once
#include <Arduino.h>
#include <lvgl.h>

namespace UIShell {

enum class Page : uint8_t {
  BOOT = 0,
  START_TILES,
  APP_LIST,
  SETTINGS,
  YOUTUBE_MUSIC,
  WEB_BROWSER,
  CALENDAR_EVENTS,
  NOTES
};

enum class SettingsTab : uint8_t {
  WIFI = 0,
  BLUETOOTH,
  THEMES,
  APP_CONFIG,
  SYSTEM_SD
};

void init();
void tick(); // Called periodically from LVGL task / loop
void handleTouchGesture(bool pressed, int16_t x, int16_t y); // 4-way gestures + Double-Tap Wake/Lock
bool isScreenOff();
void lockScreen(bool turnOffBacklight = true);
void wakeToLockScreen();
void unlockScreen();
void navigateTo(Page page, SettingsTab tab = SettingsTab::WIFI);
void navigateBack();
void applyThemeAndRefresh();
void startDisplayTrialModal(uint8_t trialMhz);

} // namespace UIShell
