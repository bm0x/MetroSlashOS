#include "../ui/app_interface.h"
#include "../ui/ui_kit.h"
#include "../fonts/fonts.h"
#include "../core/os_config.h"
#include "../core/theme_engine.h"
#include "../core/pim_storage.h"
#include "../services/net_services.h"
#include "../services/ytm_bridge.h"
#include "../services/notif_center.h"
#include <Waveshare7HAL.h>

extern volatile uint32_t g_osCurrentFps;

// ============================================================================
// METROSLASHOS v2.1 — MINIMALIST, INFORMATIVE & CUSTOMIZABLE HOME LAUNCHER
// Clean floating typography, live telemetry pills, inline BLE HID media widget,
// live notification preview card, and slim 6-item bottom dock.
// ============================================================================

class HomeTilesApp : public IApp {
  static constexpr int PARTICLE_COUNT = 10;
  lv_obj_t* m_clock = nullptr;
  lv_obj_t* m_date = nullptr;
  lv_obj_t* m_wifiChipLbl = nullptr;
  lv_obj_t* m_bleChipLbl = nullptr;
  lv_obj_t* m_sdChipLbl = nullptr;
  lv_obj_t* m_glanceMetaLbl = nullptr;
  lv_obj_t* m_mediaTitleLbl = nullptr;
  lv_obj_t* m_mediaArtistLbl = nullptr;
  lv_obj_t* m_mediaPlayLbl = nullptr;
  lv_obj_t* m_mediaBar = nullptr;
  lv_obj_t* m_notifHdrLbl = nullptr;
  lv_obj_t* m_notifBodyLbl = nullptr;
  lv_obj_t* m_particles[PARTICLE_COUNT] = {nullptr};
  int m_pX[PARTICLE_COUNT] = {0};
  int m_pY[PARTICLE_COUNT] = {0};
  int m_pSpeed[PARTICLE_COUNT] = {0};
  uint32_t m_lastParticleMs = 0;
  uint32_t m_lastLiveMs = 0;

  void syncLiveWidgets() {
    char tBuf[24], dBuf[48];
    UIKit::getFormattedTime(tBuf, sizeof(tBuf), dBuf, sizeof(dBuf));
    if (m_clock) UIKit::setLabelIfChanged(m_clock, tBuf);
    if (m_date)  UIKit::setLabelIfChanged(m_date, dBuf);

    if (m_wifiChipLbl) {
      // Stack buffer instead of String concat: zero heap churn on the 1 Hz tick.
      char wb[40];
      if (WiFi.status() == WL_CONNECTED) snprintf(wb, sizeof(wb), "WF · %s", WiFi.SSID().c_str());
      else snprintf(wb, sizeof(wb), "%s", NetServices::g_wifiEnabled ? "WF · SIN RED" : "WF · OFF");
      UIKit::setLabelIfChanged(m_wifiChipLbl, wb);
    }
    if (m_bleChipLbl) {
      const char* bs = !g_cfg.bleEnabled ? "BLE · OFF"
                : (YtmBridge::g_hidPhoneConnected ? "BLE · TELÉFONO" : "BLE · 5.0");
      UIKit::setLabelIfChanged(m_bleChipLbl, bs);
    }
    if (m_sdChipLbl) {
      char sb[28];
      if (BoardHAL::g_state.sd_ok) snprintf(sb, sizeof(sb), "SD · %lluG", (unsigned long long)(BoardHAL::g_state.sd_total_mb / 1024ULL));
      else snprintf(sb, sizeof(sb), "SD · --");
      UIKit::setLabelIfChanged(m_sdChipLbl, sb);
    }
    if (m_glanceMetaLbl) {
      char gm[84];
      snprintf(gm, sizeof(gm), "%u notas  ·  %u eventos  ·  %lu HZ  ·  PSRAM %u MB",
               (unsigned)PIMStorage::g_notes.size(),
               (unsigned)PIMStorage::g_events.size(),
               (unsigned long)g_osCurrentFps,
               (unsigned)(ESP.getFreePsram() / (1024 * 1024)));
      UIKit::setLabelIfChanged(m_glanceMetaLbl, gm);
    }
    if (m_mediaTitleLbl)  UIKit::setLabelIfChanged(m_mediaTitleLbl, NetServices::g_ytm.title.c_str());
    if (m_mediaArtistLbl) UIKit::setLabelIfChanged(m_mediaArtistLbl, NetServices::g_ytm.artist.c_str());
    if (m_mediaPlayLbl)   UIKit::setLabelIfChanged(m_mediaPlayLbl, NetServices::g_ytm.playing ? "PAUSA" : "PLAY");
    if (m_mediaBar)       lv_bar_set_value(m_mediaBar, NetServices::g_ytm.progressPct, LV_ANIM_OFF);

    if (m_notifHdrLbl && m_notifBodyLbl) {
      int unread = NotifCenter::unreadCount();
      char nh[48];
      snprintf(nh, sizeof(nh), unread > 0 ? "NOTIFICACIONES (%d NUEVAS)" : "NOTIFICACIONES", unread);
      UIKit::setLabelIfChanged(m_notifHdrLbl, nh);

      String preview = "Todo al día.\nDesliza desde arriba para centro de acciones o toca para ver notas.";
      NotifCenter::ensureMutex();
      if (xSemaphoreTake(NotifCenter::g_mutex, pdMS_TO_TICKS(15)) == pdTRUE) {
        if (!NotifCenter::g_notifs.empty()) {
          const auto& latest = NotifCenter::g_notifs[0];
          preview = latest.app + " · " + latest.sender + " (" + latest.timeStr + ")\n" + latest.message;
        }
        xSemaphoreGive(NotifCenter::g_mutex);
      }
      UIKit::setLabelIfChanged(m_notifBodyLbl, preview.c_str());
    }
  }

public:
  const char* id() const override { return "home_tiles"; }

  void onCreate(lv_obj_t* parent, UIShell::SettingsTab) override {
    const auto& th = ThemeEngine::current();
    m_clock = m_date = m_wifiChipLbl = m_bleChipLbl = m_sdChipLbl = m_glanceMetaLbl = nullptr;
    m_mediaTitleLbl = m_mediaArtistLbl = m_mediaPlayLbl = m_mediaBar = nullptr;
    m_notifHdrLbl = m_notifBodyLbl = nullptr;
    for (int i = 0; i < PARTICLE_COUNT; i++) m_particles[i] = nullptr;

    lv_obj_t* canvas = lv_obj_create(parent);
    lv_obj_set_size(canvas, 800, 444);
    lv_obj_set_style_bg_opa(canvas, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(canvas, 0, 0);
    lv_obj_set_style_pad_all(canvas, 0, 0);
    lv_obj_remove_flag(canvas, LV_OBJ_FLAG_SCROLLABLE);

    // Subtle seasonal particles behind foreground widgets
    if (th.particles) {
      for (int i = 0; i < PARTICLE_COUNT; i++) {
        lv_obj_t* p = lv_obj_create(canvas);
        int sz = (i % 3 == 0) ? 5 : 3;
        lv_obj_set_size(p, sz, sz);
        uint32_t col = (i % 2 == 0) ? th.accent2 : th.accent;
        lv_obj_set_style_bg_color(p, UIKit::C(col), 0);
        lv_obj_set_style_bg_opa(p, LV_OPA_50, 0);
        lv_obj_set_style_border_width(p, 0, 0);
        lv_obj_set_style_radius(p, 0, 0);
        lv_obj_remove_flag(p, LV_OBJ_FLAG_CLICKABLE);
        m_pX[i] = (i * 79 + 24) % 776;
        m_pY[i] = (i * 41) % 360;
        m_pSpeed[i] = 1 + (i % 3);
        lv_obj_set_pos(p, m_pX[i], m_pY[i]);
        m_particles[i] = p;
      }
    }

    // =========================================================================
    // LEFT HERO ZONE (Clean floating clock & live telemetry pills — NO big box!)
    // =========================================================================
    lv_obj_t* greetRow = lv_btn_create(canvas);
    lv_obj_set_pos(greetRow, 28, 20);
    lv_obj_set_size(greetRow, 412, 26);
    lv_obj_set_style_bg_opa(greetRow, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(greetRow, 0, 0);
    lv_obj_set_style_pad_all(greetRow, 0, 0);
    lv_obj_add_event_cb(greetRow, [](lv_event_t*) {
      UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::THEMES);
    }, LV_EVENT_CLICKED, nullptr);

    lv_obj_t* greetDot = lv_obj_create(greetRow);
    lv_obj_set_size(greetDot, 8, 8);
    lv_obj_align(greetDot, LV_ALIGN_LEFT_MID, 0, 0);
    UIKit::styleFlatBox(greetDot, th.accent, th.accent, LV_RADIUS_CIRCLE);
    lv_obj_remove_flag(greetDot, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t* greetLbl = lv_label_create(greetRow);
    String hi = "HOLA, " + g_cfg.ownerName + "  ·  " + String(th.name) + "  ·  PERSONALIZAR >";
    lv_label_set_text(greetLbl, hi.c_str());
    lv_obj_set_width(greetLbl, 392);
    lv_label_set_long_mode(greetLbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(greetLbl, &font_sm_12, 0);
    lv_obj_set_style_text_color(greetLbl, UIKit::C(th.accent), 0);
    lv_obj_align(greetLbl, LV_ALIGN_LEFT_MID, 16, 0);

    // Floating Giant Dot-Matrix Clock (tap -> Calendar)
    lv_obj_t* clockHit = lv_btn_create(canvas);
    lv_obj_set_pos(clockHit, 26, 52);
    lv_obj_set_size(clockHit, 412, 114);
    lv_obj_set_style_bg_opa(clockHit, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(clockHit, 0, 0);
    lv_obj_set_style_pad_all(clockHit, 0, 0);
    lv_obj_add_event_cb(clockHit, [](lv_event_t*) {
      UIShell::navigateTo(UIShell::Page::CALENDAR_EVENTS);
    }, LV_EVENT_CLICKED, nullptr);

    m_clock = lv_label_create(clockHit);
    lv_label_set_text(m_clock, "00:00");
    lv_obj_set_style_text_font(m_clock, &font_doto_48, 0);
    lv_obj_set_style_text_color(m_clock, UIKit::C(th.text), 0);
    lv_obj_align(m_clock, LV_ALIGN_TOP_LEFT, 0, 6);

    m_date = lv_label_create(clockHit);
    lv_label_set_text(m_date, "METROSLASHOS v2.1");
    lv_obj_set_style_text_font(m_date, &font_sg_16, 0);
    lv_obj_set_style_text_color(m_date, UIKit::C(th.muted), 0);
    lv_obj_align(m_date, LV_ALIGN_BOTTOM_LEFT, 2, -10);

    // Minimalist hairline separator
    lv_obj_t* line = lv_obj_create(canvas);
    lv_obj_set_pos(line, 28, 174);
    lv_obj_set_size(line, 408, 1);
    UIKit::styleFlatBox(line, th.border, th.border, 0);
    lv_obj_remove_flag(line, LV_OBJ_FLAG_CLICKABLE);

    // 3 Compact Live Telemetry Pills (y=190, h=34)
    auto makeChip = [&](int x, int w, lv_obj_t** outLbl, lv_event_cb_t cb) {
      lv_obj_t* c = lv_btn_create(canvas);
      lv_obj_set_pos(c, x, 190);
      lv_obj_set_size(c, w, 34);
      UIKit::styleFlatBox(c, th.surface, th.border, 2);
      lv_obj_set_style_pad_hor(c, 10, 0);
      lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_t* l = lv_label_create(c);
      lv_label_set_text(l, "--");
      lv_obj_set_width(l, w - 20);
      lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
      lv_obj_set_style_text_font(l, &font_sm_12, 0);
      lv_obj_set_style_text_color(l, UIKit::C(th.text), 0);
      lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
      if (outLbl) *outLbl = l;
      lv_obj_add_event_cb(c, cb, LV_EVENT_CLICKED, nullptr);
    };

    makeChip(28,  164, &m_wifiChipLbl, [](lv_event_t*) { UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::WIFI); });
    makeChip(202, 134, &m_bleChipLbl,  [](lv_event_t*) { UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::BLUETOOTH); });
    makeChip(346, 90,  &m_sdChipLbl,   [](lv_event_t*) { UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::SYSTEM_SD); });

    // Optional Minimalist Glance Card (Calendar / Notes / FPS Summary)
    if (g_cfg.homeShowGlance) {
      lv_obj_t* glance = lv_btn_create(canvas);
      lv_obj_set_pos(glance, 28, 240);
      lv_obj_set_size(glance, 408, 106);
      UIKit::styleFlatBox(glance, th.surface, th.border, 2);
      lv_obj_set_style_pad_all(glance, 14, 0);
      lv_obj_remove_flag(glance, LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_add_event_cb(glance, [](lv_event_t*) { UIShell::navigateTo(UIShell::Page::CALENDAR_EVENTS); }, LV_EVENT_CLICKED, nullptr);

      lv_obj_t* bar = lv_obj_create(glance);
      lv_obj_set_size(bar, 3, 76);
      lv_obj_align(bar, LV_ALIGN_LEFT_MID, -4, 0);
      UIKit::styleFlatBox(bar, th.accent, th.accent, 0);

      lv_obj_t* gTag = lv_label_create(glance);
      lv_label_set_text(gTag, "AGENDA Y RESUMEN DEL SISTEMA");
      lv_obj_set_style_text_font(gTag, &font_sm_12, 0);
      lv_obj_set_style_text_color(gTag, UIKit::C(th.accent), 0);
      lv_obj_align(gTag, LV_ALIGN_TOP_LEFT, 8, 0);

      lv_obj_t* gMain = lv_label_create(glance);
      String evSummary = "Sin eventos próximos · Toca para abrir Agenda";
      if (!PIMStorage::g_events.empty()) {
        const auto& ev = PIMStorage::g_events[0];
        char eb[96];
        snprintf(eb, sizeof(eb), "%02u/%02u · %s", (unsigned)ev.day, (unsigned)ev.month, ev.title.c_str());
        evSummary = eb;
      }
      lv_label_set_text(gMain, evSummary.c_str());
      lv_obj_set_width(gMain, 366);
      lv_label_set_long_mode(gMain, LV_LABEL_LONG_DOT);
      lv_obj_set_style_text_font(gMain, &font_sg_16, 0);
      lv_obj_set_style_text_color(gMain, UIKit::C(th.text), 0);
      lv_obj_align(gMain, LV_ALIGN_LEFT_MID, 8, 2);

      m_glanceMetaLbl = lv_label_create(glance);
      lv_label_set_text(m_glanceMetaLbl, "MetroSlashOS v2.1");
      lv_obj_set_style_text_font(m_glanceMetaLbl, &font_sm_12, 0);
      lv_obj_set_style_text_color(m_glanceMetaLbl, UIKit::C(th.muted), 0);
      lv_obj_align(m_glanceMetaLbl, LV_ALIGN_BOTTOM_LEFT, 8, 0);
    }

    // =========================================================================
    // RIGHT LIVE WIDGET STACK (Dynamic: Media Remote + Notification Preview)
    // =========================================================================
    int rightY = 20;

    if (g_cfg.homeShowMedia) {
      lv_obj_t* med = lv_obj_create(canvas);
      lv_obj_set_pos(med, 460, rightY);
      lv_obj_set_size(med, 312, 174);
      UIKit::styleFlatBox(med, th.surface, th.border, 2);
      lv_obj_set_style_pad_all(med, 14, 0);
      lv_obj_remove_flag(med, LV_OBJ_FLAG_SCROLLABLE);

      // Clickable upper track info -> opens full YouTube Music + QR screen
      lv_obj_t* trackHit = lv_btn_create(med);
      lv_obj_set_pos(trackHit, 0, 0);
      lv_obj_set_size(trackHit, 282, 82);
      lv_obj_set_style_bg_opa(trackHit, LV_OPA_TRANSP, 0);
      lv_obj_set_style_border_width(trackHit, 0, 0);
      lv_obj_set_style_pad_all(trackHit, 0, 0);
      lv_obj_add_event_cb(trackHit, [](lv_event_t*) {
        UIShell::navigateTo(UIShell::Page::YOUTUBE_MUSIC);
      }, LV_EVENT_CLICKED, nullptr);

      lv_obj_t* mTag = lv_label_create(trackHit);
      lv_label_set_text(mTag, YtmBridge::g_hidPhoneConnected ? "YOUTUBE MUSIC · BLE HID OK" : "YOUTUBE MUSIC · ABRIR QR >");
      lv_obj_set_style_text_font(mTag, &font_sm_12, 0);
      lv_obj_set_style_text_color(mTag, UIKit::C(th.accent), 0);

      m_mediaTitleLbl = lv_label_create(trackHit);
      lv_obj_set_width(m_mediaTitleLbl, 280);
      lv_label_set_long_mode(m_mediaTitleLbl, LV_LABEL_LONG_DOT);
      lv_obj_set_style_text_font(m_mediaTitleLbl, &font_sg_20, 0);
      lv_obj_set_style_text_color(m_mediaTitleLbl, UIKit::C(th.text), 0);
      lv_obj_align(m_mediaTitleLbl, LV_ALIGN_TOP_LEFT, 0, 22);

      m_mediaArtistLbl = lv_label_create(trackHit);
      lv_obj_set_width(m_mediaArtistLbl, 280);
      lv_label_set_long_mode(m_mediaArtistLbl, LV_LABEL_LONG_DOT);
      lv_obj_set_style_text_font(m_mediaArtistLbl, &font_sm_12, 0);
      lv_obj_set_style_text_color(m_mediaArtistLbl, UIKit::C(th.muted), 0);
      lv_obj_align(m_mediaArtistLbl, LV_ALIGN_TOP_LEFT, 0, 50);

      m_mediaBar = lv_bar_create(med);
      lv_obj_set_pos(m_mediaBar, 0, 86);
      lv_obj_set_size(m_mediaBar, 282, 4);
      lv_obj_set_style_bg_color(m_mediaBar, UIKit::C(th.bg), LV_PART_MAIN);
      lv_obj_set_style_bg_color(m_mediaBar, UIKit::C(th.accent), LV_PART_INDICATOR);
      lv_obj_set_style_radius(m_mediaBar, 0, LV_PART_MAIN);
      lv_obj_set_style_radius(m_mediaBar, 0, LV_PART_INDICATOR);

      auto makeMiniCtrl = [&](int x, int w, const char* txt, bool primary, lv_obj_t** outL, lv_event_cb_t cb) {
        lv_obj_t* b = lv_btn_create(med);
        lv_obj_set_pos(b, x, 102);
        lv_obj_set_size(b, w, 40);
        UIKit::styleFlatBox(b, primary ? th.accent : th.surface2, primary ? th.accent : th.border, 2);
        lv_obj_t* l = lv_label_create(b);
        lv_label_set_text(l, txt);
        lv_obj_set_style_text_font(l, &font_sm_12, 0);
        lv_obj_set_style_text_color(l, UIKit::C(primary ? 0xFFFFFF : th.text), 0);
        lv_obj_center(l);
        if (outL) *outL = l;
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
      };

      makeMiniCtrl(0,   76,  "|<",   false, nullptr, [](lv_event_t*) {
        YtmBridge::sendMediaKey(YtmBridge::MEDIA_PREV_TRACK, "prev");
        NetServices::g_ytmDirty = true;
      });
      makeMiniCtrl(86,  110, "PLAY", true,  &m_mediaPlayLbl, [](lv_event_t*) {
        NetServices::g_ytm.playing = !NetServices::g_ytm.playing;
        YtmBridge::sendMediaKey(YtmBridge::MEDIA_PLAY_PAUSE, NetServices::g_ytm.playing ? "play" : "pause");
        NetServices::g_ytmDirty = true;
      });
      makeMiniCtrl(206, 76,  ">|",   false, nullptr, [](lv_event_t*) {
        YtmBridge::sendMediaKey(YtmBridge::MEDIA_NEXT_TRACK, "next");
        NetServices::g_ytmDirty = true;
      });

      rightY += 188;
    }

    if (g_cfg.homeShowNotifs) {
      int nH = (rightY == 20) ? 180 : 138;
      lv_obj_t* nCard = lv_btn_create(canvas);
      lv_obj_set_pos(nCard, 460, rightY);
      lv_obj_set_size(nCard, 312, nH);
      UIKit::styleFlatBox(nCard, th.surface, th.border, 2);
      lv_obj_set_style_pad_all(nCard, 14, 0);
      lv_obj_remove_flag(nCard, LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_add_event_cb(nCard, [](lv_event_t*) {
        UIShell::navigateTo(UIShell::Page::NOTES);
      }, LV_EVENT_CLICKED, nullptr);

      m_notifHdrLbl = lv_label_create(nCard);
      lv_label_set_text(m_notifHdrLbl, "NOTIFICACIONES");
      lv_obj_set_style_text_font(m_notifHdrLbl, &font_sm_12, 0);
      lv_obj_set_style_text_color(m_notifHdrLbl, UIKit::C(th.accent), 0);
      lv_obj_align(m_notifHdrLbl, LV_ALIGN_TOP_LEFT, 0, 0);

      m_notifBodyLbl = lv_label_create(nCard);
      lv_obj_set_width(m_notifBodyLbl, 282);
      lv_obj_set_style_text_font(m_notifBodyLbl, &font_sm_14, 0);
      lv_obj_set_style_text_color(m_notifBodyLbl, UIKit::C(th.text), 0);
      lv_obj_align(m_notifBodyLbl, LV_ALIGN_TOP_LEFT, 0, 24);
    }

    // =========================================================================
    // SLIM FLOATING BOTTOM DOCK (6 sleek compact pills — zero cluttered tiles!)
    // =========================================================================
    lv_obj_t* dock = lv_obj_create(canvas);
    lv_obj_set_pos(dock, 28, 368);
    lv_obj_set_size(dock, 744, 54);
    UIKit::styleFlatBox(dock, th.surface, th.border, 4);
    lv_obj_set_style_pad_hor(dock, 8, 0);
    lv_obj_set_style_pad_ver(dock, 7, 0);
    lv_obj_set_flex_flow(dock, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dock, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(dock, LV_OBJ_FLAG_SCROLLABLE);

    struct DockItem { const char* label; UIShell::Page page; UIShell::SettingsTab tab; bool accent; };
    static const DockItem DOCK[] = {
      {"MÚSICA",   UIShell::Page::YOUTUBE_MUSIC,   UIShell::SettingsTab::WIFI, false},
      {"WEB",      UIShell::Page::WEB_BROWSER,     UIShell::SettingsTab::WIFI, false},
      {"AGENDA",   UIShell::Page::CALENDAR_EVENTS, UIShell::SettingsTab::WIFI, false},
      {"NOTAS",    UIShell::Page::NOTES,           UIShell::SettingsTab::WIFI, false},
      {"AJUSTES",  UIShell::Page::SETTINGS,        UIShell::SettingsTab::WIFI, false},
      {"APPS ->",  UIShell::Page::APP_LIST,        UIShell::SettingsTab::WIFI, true}
    };

    for (size_t i = 0; i < sizeof(DOCK) / sizeof(DOCK[0]); i++) {
      const auto& d = DOCK[i];
      lv_obj_t* b = lv_btn_create(dock);
      lv_obj_set_size(b, 114, 38);
      UIKit::styleFlatBox(b, d.accent ? th.accent : th.bg, d.accent ? th.accent : th.border, 2);
      lv_obj_t* l = lv_label_create(b);
      lv_label_set_text(l, d.label);
      lv_obj_set_style_text_font(l, &font_sm_12, 0);
      lv_obj_set_style_text_color(l, UIKit::C(d.accent ? 0xFFFFFF : th.text), 0);
      lv_obj_center(l);
      lv_obj_add_event_cb(b, [](lv_event_t* e) {
        size_t idx = (size_t)(uintptr_t)lv_event_get_user_data(e);
        UIShell::navigateTo(DOCK[idx].page, DOCK[idx].tab);
      }, LV_EVENT_CLICKED, (void*)(uintptr_t)i);
    }

    syncLiveWidgets();
  }

  void onTick() override {
    uint32_t now = millis();
    if (now - m_lastParticleMs >= 33) {
      m_lastParticleMs = now;
      for (int i = 0; i < PARTICLE_COUNT; i++) {
        if (!m_particles[i]) continue;
        m_pY[i] += m_pSpeed[i];
        if (m_pY[i] > 362) { m_pY[i] = -6; m_pX[i] = (m_pX[i] + 53) % 776; }
        lv_obj_set_pos(m_particles[i], m_pX[i], m_pY[i]);
      }
    }
    if (NetServices::g_ytmDirty) {
      NetServices::g_ytmDirty = false;
      syncLiveWidgets();
    }
    if (now - m_lastLiveMs >= 1000) {
      m_lastLiveMs = now;
      syncLiveWidgets();
    }
  }

  void onDestroy() override {
    m_clock = m_date = m_wifiChipLbl = m_bleChipLbl = m_sdChipLbl = m_glanceMetaLbl = nullptr;
    m_mediaTitleLbl = m_mediaArtistLbl = m_mediaPlayLbl = m_mediaBar = nullptr;
    m_notifHdrLbl = m_notifBodyLbl = nullptr;
    for (int i = 0; i < PARTICLE_COUNT; i++) m_particles[i] = nullptr;
  }
};

// ============================================================================
// APP LIST (ALPHABETICAL VIEW)
// ============================================================================
struct AppEntry {
  const char* letter;
  const char* name;
  const char* desc;
  UIShell::Page page;
  UIShell::SettingsTab tab;
};

static const AppEntry ALL_APPS[] = {
  {"A", "Ajustes",             "Configuración general de MetroSlashOS",     UIShell::Page::SETTINGS, UIShell::SettingsTab::WIFI},
  {"A", "Ajustes de Apps",     "URLs de YouTube Music, Web, reloj y cumple", UIShell::Page::SETTINGS, UIShell::SettingsTab::APP_CONFIG},
  {"B", "Bluetooth LE",        "Escáner en vivo y conexión BLE 5.0",        UIShell::Page::SETTINGS, UIShell::SettingsTab::BLUETOOTH},
  {"C", "Calendario",          "Vista mensual, eventos y recordatorios",    UIShell::Page::CALENDAR_EVENTS, UIShell::SettingsTab::WIFI},
  {"N", "Navegador MetroNet",  "Parser HTML/XML/RSS + enlaces + MicroSD",   UIShell::Page::WEB_BROWSER, UIShell::SettingsTab::WIFI},
  {"N", "Notas",               "Bloc de notas persistente en SD y NVS",     UIShell::Page::NOTES, UIShell::SettingsTab::WIFI},
  {"P", "Personalizar Inicio", "Temas de color y widgets del Home",         UIShell::Page::SETTINGS, UIShell::SettingsTab::THEMES},
  {"S", "Sistema y OTA",       "GitHub OTA automático, Bloqueo y Recovery", UIShell::Page::SETTINGS, UIShell::SettingsTab::SYSTEM_SD},
  {"W", "Wi-Fi",               "Escaneo, teclado numérico y conexión NVS",  UIShell::Page::SETTINGS, UIShell::SettingsTab::WIFI},
  {"Y", "YouTube Music",       "Control BLE HID + QR Puente Móvil",         UIShell::Page::YOUTUBE_MUSIC, UIShell::SettingsTab::WIFI}
};

class AppListApp : public IApp {
public:
  const char* id() const override { return "app_list"; }

  void onCreate(lv_obj_t* parent, UIShell::SettingsTab) override {
    const auto& th = ThemeEngine::current();
    UIKit::createAppHeader(parent, "TODAS LAS APPS", [](lv_event_t*) {
      UIShell::navigateTo(UIShell::Page::START_TILES);
    });

    lv_obj_t* list = lv_obj_create(parent);
    lv_obj_set_size(list, 800, 390);
    lv_obj_align(list, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(list, 0, 0);
    lv_obj_set_style_pad_all(list, 18, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 10, 0);

    const char* prevLetter = "";
    for (size_t i = 0; i < sizeof(ALL_APPS) / sizeof(ALL_APPS[0]); i++) {
      const auto& app = ALL_APPS[i];
      if (strcmp(prevLetter, app.letter) != 0) {
        prevLetter = app.letter;
        lv_obj_t* badge = lv_obj_create(list);
        lv_obj_set_size(badge, 42, 42);
        UIKit::styleFlatBox(badge, th.accent, th.accent, 2);
        lv_obj_remove_flag(badge, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t* blt = lv_label_create(badge);
        lv_label_set_text(blt, app.letter);
        lv_obj_set_style_text_font(blt, &font_doto_28, 0);
        lv_obj_set_style_text_color(blt, UIKit::C(0xFFFFFF), 0);
        lv_obj_center(blt);
      }

      lv_obj_t* row = lv_btn_create(list);
      lv_obj_set_size(row, 744, 62);
      UIKit::styleFlatBox(row, th.surface, th.border, 2);
      lv_obj_set_style_pad_hor(row, 16, 0);
      lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

      lv_obj_t* iconSq = lv_obj_create(row);
      lv_obj_set_size(iconSq, 36, 36);
      lv_obj_align(iconSq, LV_ALIGN_LEFT_MID, 0, 0);
      UIKit::styleFlatBox(iconSq, th.surface2, th.accent, 2);
      lv_obj_remove_flag(iconSq, LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_t* il = lv_label_create(iconSq);
      lv_label_set_text(il, app.letter);
      lv_obj_set_style_text_font(il, &font_sm_14, 0);
      lv_obj_set_style_text_color(il, UIKit::C(th.accent), 0);
      lv_obj_center(il);

      lv_obj_t* nm = lv_label_create(row);
      lv_label_set_text(nm, app.name);
      lv_obj_set_style_text_font(nm, &font_sg_20, 0);
      lv_obj_set_style_text_color(nm, UIKit::C(th.text), 0);
      lv_obj_align(nm, LV_ALIGN_LEFT_MID, 52, -10);

      lv_obj_t* ds = lv_label_create(row);
      lv_label_set_text(ds, app.desc);
      lv_obj_set_style_text_font(ds, &font_sm_12, 0);
      lv_obj_set_style_text_color(ds, UIKit::C(th.muted), 0);
      lv_obj_align(ds, LV_ALIGN_LEFT_MID, 52, 12);

      lv_obj_add_event_cb(row, [](lv_event_t* e) {
        size_t idx = (size_t)(uintptr_t)lv_event_get_user_data(e);
        UIShell::navigateTo(ALL_APPS[idx].page, ALL_APPS[idx].tab);
      }, LV_EVENT_CLICKED, (void*)(uintptr_t)i);
    }
  }
};

static HomeTilesApp s_homeApp;
static AppListApp   s_appListApp;
IApp* getHomeTilesApp() { return &s_homeApp; }
IApp* getAppListApp()   { return &s_appListApp; }
