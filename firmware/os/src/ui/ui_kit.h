#pragma once
#include <Arduino.h>
#include <lvgl.h>
#include <time.h>

// ============================================================================
// UIKit — Shared NothingOS x Metro UI Primitives, 5-Row Numeric Keyboard,
// Toast Notifications & Smooth Slide Transition Animations
// ============================================================================
namespace UIKit {

using KbDoneFn = void (*)(lv_obj_t*);

inline lv_color_t C(uint32_t hex) { return lv_color_hex(hex); }

void styleFlatBox(lv_obj_t* obj, uint32_t bg, uint32_t border, int radius = 2);

// Set label text ONLY when it actually changed (avoids per-tick invalidate+realloc
// in 1 Hz live/status widgets — lv_label_set_text() always invalidates).
void setLabelIfChanged(lv_obj_t* label, const char* text);

lv_obj_t* createMetroTile(lv_obj_t* parent, int x, int y, int w, int h,
                          uint32_t bg, uint32_t border, const char* tag,
                          const char* title, const char* sub,
                          lv_obj_t** outSubLbl, lv_event_cb_t onClick,
                          void* userData = nullptr, bool accentBarLeft = false);

// Shared Top Header Bar for Apps (54px)
lv_obj_t* createAppHeader(lv_obj_t* parent, const char* title, lv_event_cb_t onBack);

// Custom 5-Row Nothing-Metro Touch Keyboard (dedicated 1-0 row, zero broken glyphs)
void attachKeyboard(lv_obj_t* ta, KbDoneFn onReadyCb = nullptr);
void closeModalAndKeyboard();
lv_obj_t* createModalContainer(int height, bool alignTop = true);

// Non-blocking Metro Toast banner (e.g., MicroSD Hot-Plug alerts)
void showToast(const char* text, uint32_t durationMs = 2800);
void tickToast();

// Lightweight, silky-smooth Metro transition choreography (zero full-screen overdraw!)
void animateMetroEntrance(lv_obj_t* container, int dir = 1);
void animateSlideIn(lv_obj_t* target, int dir = 1, uint32_t durationMs = 110);
void animateSlideVertical(lv_obj_t* target, int32_t fromY, int32_t toY, uint32_t durationMs = 120);

// Shared time formatter
void getFormattedTime(char* timeBuf, size_t tLen, char* dateBuf, size_t dLen, struct tm* outTm = nullptr);

// Clean Power & Recovery actions (always shut down RGB/backlight cleanly first!)
void systemReboot();
void systemPowerOff();
void rebootToRecovery();

} // namespace UIKit
