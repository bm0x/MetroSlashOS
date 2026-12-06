#pragma once
#include <lvgl.h>
#include "ui_shell.h"

// ============================================================================
// IApp — Strict OS Application Lifecycle Contract
// Only ONE app exists in RAM at a time. When switching apps, the shell calls
// onDestroy() and destroys all LVGL widgets of the previous app (including the
// Metro Start Screen!) so 100% of CPU and RAM goes to the active app.
// ============================================================================
struct IApp {
  virtual ~IApp() = default;
  virtual const char* id() const = 0;
  virtual void onCreate(lv_obj_t* container, UIShell::SettingsTab tab) = 0;
  virtual void onTick() {}
  virtual void onDestroy() {}
};

// Modular app singletons (defined in src/apps/app_*.cpp)
IApp* getHomeTilesApp();
IApp* getAppListApp();
IApp* getSettingsApp();
IApp* getBrowserApp();
IApp* getCalendarApp();
IApp* getNotesApp();
IApp* getYTMusicApp();
