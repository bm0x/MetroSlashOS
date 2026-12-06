#include "../ui/app_interface.h"
#include "../ui/ui_kit.h"
#include "../fonts/fonts.h"
#include "../core/theme_engine.h"
#include "../core/pim_storage.h"
#include <time.h>

// ============================================================================
// APP MODULE 4: INTERACTIVE MONTHLY CALENDAR & PERSISTENT EVENTS
// ============================================================================

static int s_calYear = 2026;
static int s_calMonth = 12;
static int s_calSelDay = 5;
static bool s_calInit = false;

static void openAddEventModal() {
  const auto& th = ThemeEngine::current();
  lv_obj_t* overlay = UIKit::createModalContainer(208, true);

  lv_obj_t* card = lv_obj_create(overlay);
  lv_obj_set_size(card, 772, 184);
  lv_obj_center(card);
  UIKit::styleFlatBox(card, th.surface, th.accent, 2);
  lv_obj_set_style_pad_all(card, 14, 0);
  lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

  char hdr[64];
  snprintf(hdr, sizeof(hdr), "NUEVO EVENTO // %02d/%02d/%04d", s_calSelDay, s_calMonth, s_calYear);
  lv_obj_t* title = lv_label_create(card);
  lv_label_set_text(title, hdr);
  lv_obj_set_style_text_font(title, &font_sg_20, 0);
  lv_obj_set_style_text_color(title, UIKit::C(th.text), 0);

  lv_obj_t* ta = lv_textarea_create(card);
  lv_obj_set_size(ta, 740, 44);
  lv_obj_align(ta, LV_ALIGN_TOP_LEFT, 0, 42);
  lv_textarea_set_one_line(ta, true);
  lv_textarea_set_placeholder_text(ta, "Escribe el recordatorio o punto importante...");
  UIKit::styleFlatBox(ta, th.bg, th.accent, 2);
  lv_obj_set_style_text_color(ta, UIKit::C(th.text), 0);
  lv_obj_set_style_text_font(ta, &font_sg_20, 0);

  lv_obj_t* cancelBtn = lv_btn_create(card);
  lv_obj_set_size(cancelBtn, 150, 40);
  lv_obj_align(cancelBtn, LV_ALIGN_BOTTOM_LEFT, 0, 0);
  UIKit::styleFlatBox(cancelBtn, th.surface2, th.border, 2);
  lv_obj_t* lc = lv_label_create(cancelBtn);
  lv_label_set_text(lc, "CANCELAR");
  lv_obj_set_style_text_font(lc, &font_sm_14, 0);
  lv_obj_set_style_text_color(lc, UIKit::C(th.text), 0);
  lv_obj_center(lc);
  lv_obj_add_event_cb(cancelBtn, [](lv_event_t*) { UIKit::closeModalAndKeyboard(); }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* saveBtn = lv_btn_create(card);
  lv_obj_set_size(saveBtn, 200, 40);
  lv_obj_align(saveBtn, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
  UIKit::styleFlatBox(saveBtn, th.accent, th.accent, 2);
  lv_obj_t* ls = lv_label_create(saveBtn);
  lv_label_set_text(ls, "GUARDAR EVENTO");
  lv_obj_set_style_text_font(ls, &font_sm_14, 0);
  lv_obj_set_style_text_color(ls, UIKit::C(0xFFFFFF), 0);
  lv_obj_center(ls);

  auto submitEv = [](lv_obj_t* input) {
    if (!input) return;
    PIMStorage::addEvent((uint16_t)s_calYear, (uint8_t)s_calMonth, (uint8_t)s_calSelDay, String(lv_textarea_get_text(input)));
    UIKit::closeModalAndKeyboard();
    UIShell::navigateTo(UIShell::Page::CALENDAR_EVENTS);
  };
  lv_obj_add_event_cb(saveBtn, [](lv_event_t* e) {
    lv_obj_t* input = (lv_obj_t*)lv_event_get_user_data(e);
    if (!input) return;
    PIMStorage::addEvent((uint16_t)s_calYear, (uint8_t)s_calMonth, (uint8_t)s_calSelDay, String(lv_textarea_get_text(input)));
    UIKit::closeModalAndKeyboard();
    UIShell::navigateTo(UIShell::Page::CALENDAR_EVENTS);
  }, LV_EVENT_CLICKED, ta);
  UIKit::attachKeyboard(ta, submitEv);
}

class CalendarApp : public IApp {
public:
  const char* id() const override { return "calendar"; }

  void onCreate(lv_obj_t* parent, UIShell::SettingsTab) override {
    const auto& th = ThemeEngine::current();

    time_t now = time(nullptr);
    struct tm ti;
    localtime_r(&now, &ti);
    int todayY = (ti.tm_year >= 120) ? (ti.tm_year + 1900) : 2026;
    int todayM = (ti.tm_year >= 120) ? (ti.tm_mon + 1)     : 12;
    int todayD = (ti.tm_year >= 120) ? ti.tm_mday          : 5;
    if (!s_calInit) {
      s_calYear = todayY; s_calMonth = todayM; s_calSelDay = todayD;
      s_calInit = true;
    }

    static const char* MONTH_NAMES[] = {
      "ENERO","FEBRERO","MARZO","ABRIL","MAYO","JUNIO",
      "JULIO","AGOSTO","SEPTIEMBRE","OCTUBRE","NOVIEMBRE","DICIEMBRE"
    };

    lv_obj_t* top = UIKit::createAppHeader(parent, "", [](lv_event_t*) {
      UIShell::navigateTo(UIShell::Page::START_TILES);
    });

    lv_obj_t* prevM = lv_btn_create(top);
    lv_obj_set_size(prevM, 40, 34);
    lv_obj_align(prevM, LV_ALIGN_LEFT_MID, 114, 0);
    UIKit::styleFlatBox(prevM, th.surface2, th.border, 2);
    lv_obj_t* pml = lv_label_create(prevM);
    lv_label_set_text(pml, "<");
    lv_obj_set_style_text_font(pml, &font_sm_14, 0);
    lv_obj_set_style_text_color(pml, UIKit::C(th.text), 0);
    lv_obj_center(pml);
    lv_obj_add_event_cb(prevM, [](lv_event_t*) {
      s_calMonth--; if (s_calMonth < 1) { s_calMonth = 12; s_calYear--; }
      s_calSelDay = 1;
      UIShell::navigateTo(UIShell::Page::CALENDAR_EVENTS);
    }, LV_EVENT_CLICKED, nullptr);

    char mTitle[32];
    snprintf(mTitle, sizeof(mTitle), "%s %d", MONTH_NAMES[(s_calMonth - 1) % 12], s_calYear);
    lv_obj_t* ttl = lv_label_create(top);
    lv_label_set_text(ttl, mTitle);
    lv_obj_set_style_text_font(ttl, &font_doto_28, 0);
    lv_obj_set_style_text_color(ttl, UIKit::C(th.text), 0);
    lv_obj_align(ttl, LV_ALIGN_LEFT_MID, 166, 0);

    lv_obj_t* nextM = lv_btn_create(top);
    lv_obj_set_size(nextM, 40, 34);
    lv_obj_align(nextM, LV_ALIGN_RIGHT_MID, -252, 0);
    UIKit::styleFlatBox(nextM, th.surface2, th.border, 2);
    lv_obj_t* nml = lv_label_create(nextM);
    lv_label_set_text(nml, ">");
    lv_obj_set_style_text_font(nml, &font_sm_14, 0);
    lv_obj_set_style_text_color(nml, UIKit::C(th.text), 0);
    lv_obj_center(nml);
    lv_obj_add_event_cb(nextM, [](lv_event_t*) {
      s_calMonth++; if (s_calMonth > 12) { s_calMonth = 1; s_calYear++; }
      s_calSelDay = 1;
      UIShell::navigateTo(UIShell::Page::CALENDAR_EVENTS);
    }, LV_EVENT_CLICKED, nullptr);

    lv_obj_t* addBtn = lv_btn_create(top);
    lv_obj_set_size(addBtn, 134, 34);
    lv_obj_align(addBtn, LV_ALIGN_RIGHT_MID, -108, 0);
    UIKit::styleFlatBox(addBtn, th.accent, th.accent, 2);
    lv_obj_t* adl = lv_label_create(addBtn);
    lv_label_set_text(adl, "+ EVENTO");
    lv_obj_set_style_text_font(adl, &font_sm_12, 0);
    lv_obj_set_style_text_color(adl, UIKit::C(0xFFFFFF), 0);
    lv_obj_center(adl);
    lv_obj_add_event_cb(addBtn, [](lv_event_t*) { openAddEventModal(); }, LV_EVENT_CLICKED, nullptr);

    lv_obj_t* thBtn = lv_btn_create(top);
    lv_obj_set_size(thBtn, 98, 34);
    lv_obj_align(thBtn, LV_ALIGN_RIGHT_MID, 0, 0);
    UIKit::styleFlatBox(thBtn, th.surface2, th.accent, 2);
    lv_obj_t* thl = lv_label_create(thBtn);
    lv_label_set_text(thl, "TEMAS");
    lv_obj_set_style_text_font(thl, &font_sm_12, 0);
    lv_obj_set_style_text_color(thl, UIKit::C(th.accent), 0);
    lv_obj_center(thl);
    lv_obj_add_event_cb(thBtn, [](lv_event_t*) {
      UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::THEMES);
    }, LV_EVENT_CLICKED, nullptr);

    // LEFT: 7-Column Monthly Grid
    lv_obj_t* calBox = lv_obj_create(parent);
    lv_obj_set_pos(calBox, 14, 64);
    lv_obj_set_size(calBox, 452, 368);
    UIKit::styleFlatBox(calBox, th.surface, th.border, 2);
    lv_obj_set_style_pad_all(calBox, 10, 0);
    lv_obj_remove_flag(calBox, LV_OBJ_FLAG_SCROLLABLE);

    static const char* DOW[7] = {"LU","MA","MI","JU","VI","SA","DO"};
    for (int c = 0; c < 7; c++) {
      lv_obj_t* dl = lv_label_create(calBox);
      lv_label_set_text(dl, DOW[c]);
      lv_obj_set_style_text_font(dl, &font_sm_12, 0);
      lv_obj_set_style_text_color(dl, UIKit::C(c >= 5 ? th.accent : th.muted), 0);
      lv_obj_set_pos(dl, 18 + c * 62, 4);
    }

    int startCol = PIMStorage::firstWeekdayMon0(s_calYear, s_calMonth);
    int numDays  = PIMStorage::daysInMonth(s_calYear, s_calMonth);
    for (int d = 1; d <= numDays; d++) {
      int slot = startCol + (d - 1);
      int col = slot % 7;
      int row = slot / 7;
      bool isToday = (s_calYear == todayY && s_calMonth == todayM && d == todayD);
      bool isSel   = (d == s_calSelDay);
      bool hasEv   = PIMStorage::dayHasEvents(s_calYear, s_calMonth, d);

      lv_obj_t* cell = lv_btn_create(calBox);
      lv_obj_set_pos(cell, 4 + col * 62, 28 + row * 52);
      lv_obj_set_size(cell, 56, 46);
      UIKit::styleFlatBox(cell, isSel ? th.accent : th.bg, isToday ? th.accent2 : (isSel ? th.accent : th.border), 2);
      lv_obj_set_style_border_width(cell, isToday ? 2 : 1, 0);
      lv_obj_remove_flag(cell, LV_OBJ_FLAG_SCROLLABLE);

      char numBuf[4];
      snprintf(numBuf, sizeof(numBuf), "%d", d);
      lv_obj_t* nl = lv_label_create(cell);
      lv_label_set_text(nl, numBuf);
      lv_obj_set_style_text_font(nl, &font_sg_16, 0);
      lv_obj_set_style_text_color(nl, UIKit::C(isSel ? 0xFFFFFF : th.text), 0);
      lv_obj_align(nl, LV_ALIGN_CENTER, 0, hasEv ? -4 : 0);

      if (hasEv) {
        lv_obj_t* dot = lv_obj_create(cell);
        lv_obj_set_size(dot, 6, 6);
        lv_obj_align(dot, LV_ALIGN_BOTTOM_MID, 0, -3);
        UIKit::styleFlatBox(dot, isSel ? 0xFFFFFF : th.accent, isSel ? 0xFFFFFF : th.accent, LV_RADIUS_CIRCLE);
        lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE);
      }

      lv_obj_add_event_cb(cell, [](lv_event_t* e) {
        s_calSelDay = (int)(uintptr_t)lv_event_get_user_data(e);
        UIShell::navigateTo(UIShell::Page::CALENDAR_EVENTS);
      }, LV_EVENT_CLICKED, (void*)(uintptr_t)d);
    }

    // RIGHT: Selected Day Events Panel
    lv_obj_t* evBox = lv_obj_create(parent);
    lv_obj_set_pos(evBox, 478, 64);
    lv_obj_set_size(evBox, 308, 368);
    UIKit::styleFlatBox(evBox, th.surface, th.border, 2);
    lv_obj_set_style_pad_all(evBox, 14, 0);
    lv_obj_set_flex_flow(evBox, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(evBox, 8, 0);

    char dayHdr[48];
    snprintf(dayHdr, sizeof(dayHdr), "DÍA %02d / %02d / %04d", s_calSelDay, s_calMonth, s_calYear);
    lv_obj_t* dh = lv_label_create(evBox);
    lv_label_set_text(dh, dayHdr);
    lv_obj_set_style_text_font(dh, &font_sm_14, 0);
    lv_obj_set_style_text_color(dh, UIKit::C(th.accent), 0);

    int shown = 0;
    for (size_t i = 0; i < PIMStorage::g_events.size(); i++) {
      const auto& ev = PIMStorage::g_events[i];
      if (ev.month == s_calMonth && ev.day == s_calSelDay && (ev.year == 0 || ev.year == s_calYear)) {
        shown++;
        lv_obj_t* item = lv_obj_create(evBox);
        lv_obj_set_size(item, 276, 52);
        UIKit::styleFlatBox(item, th.surface2, th.border, 2);
        lv_obj_set_style_pad_hor(item, 10, 0);
        lv_obj_remove_flag(item, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t* el = lv_label_create(item);
        lv_label_set_text(el, ev.title.c_str());
        lv_obj_set_width(el, 212);
        lv_label_set_long_mode(el, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(el, &font_sg_16, 0);
        lv_obj_set_style_text_color(el, UIKit::C(th.text), 0);
        lv_obj_align(el, LV_ALIGN_LEFT_MID, 0, 0);

        lv_obj_t* del = lv_btn_create(item);
        lv_obj_set_size(del, 34, 34);
        lv_obj_align(del, LV_ALIGN_RIGHT_MID, 0, 0);
        UIKit::styleFlatBox(del, th.bg, th.accent, 2);
        lv_obj_t* dl = lv_label_create(del);
        lv_label_set_text(dl, "X");
        lv_obj_set_style_text_font(dl, &font_sm_12, 0);
        lv_obj_set_style_text_color(dl, UIKit::C(th.accent), 0);
        lv_obj_center(dl);
        lv_obj_add_event_cb(del, [](lv_event_t* e) {
          PIMStorage::deleteEventAt((size_t)(uintptr_t)lv_event_get_user_data(e));
          UIShell::navigateTo(UIShell::Page::CALENDAR_EVENTS);
        }, LV_EVENT_CLICKED, (void*)(uintptr_t)i);
      }
    }

    if (shown == 0) {
      lv_obj_t* emp = lv_label_create(evBox);
      lv_label_set_text(emp, "Sin eventos este día.\nPulsa '+ EVENTO' arriba para guardar un punto importante.");
      lv_obj_set_width(emp, 274);
      lv_obj_set_style_text_font(emp, &font_sg_16, 0);
      lv_obj_set_style_text_color(emp, UIKit::C(th.muted), 0);
    }
  }
};

static CalendarApp s_calendarApp;
IApp* getCalendarApp() { return &s_calendarApp; }
