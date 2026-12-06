#include "../ui/app_interface.h"
#include "../ui/ui_kit.h"
#include "../fonts/fonts.h"
#include "../core/os_config.h"
#include "../core/theme_engine.h"
#include "../services/net_services.h"

// ============================================================================
// APP MODULE 6: YOUTUBE MUSIC HUB & COMPANION CONTROLLER
// ============================================================================

struct DemoTrack { const char* title; const char* artist; const char* album; };
static const DemoTrack DEMO_TRACKS[] = {
  {"Nothing (Ambient Mix)", "Nothing Sound Lab", "YouTube Music · Companion"},
  {"Midnight Metro 10",     "Synthwave Collective", "Focus & Code Playlist"},
  {"Noche de Paz (Lo-Fi)",  "Winter Beats",         "Especial Navidad"},
  {"Neon Countdown 2026",   "Electro Pulse",        "Año Nuevo Mix"}
};
static constexpr int DEMO_TRACK_COUNT = sizeof(DEMO_TRACKS) / sizeof(DEMO_TRACKS[0]);

static lv_obj_t* s_ytmTitleLbl = nullptr;
static lv_obj_t* s_ytmArtistLbl = nullptr;
static lv_obj_t* s_ytmPlayBtnLbl = nullptr;
static lv_obj_t* s_ytmBar = nullptr;
static int s_ytmTrackIdx = 0;

static void syncYtmWidgets() {
  if (s_ytmTitleLbl)   lv_label_set_text(s_ytmTitleLbl, NetServices::g_ytm.title.c_str());
  if (s_ytmArtistLbl) {
    String sub = NetServices::g_ytm.artist + " · " + NetServices::g_ytm.album;
    lv_label_set_text(s_ytmArtistLbl, sub.c_str());
  }
  if (s_ytmPlayBtnLbl) lv_label_set_text(s_ytmPlayBtnLbl, NetServices::g_ytm.playing ? "PAUSA" : "PLAY");
  if (s_ytmBar)        lv_bar_set_value(s_ytmBar, NetServices::g_ytm.progressPct, LV_ANIM_ON);
}

class YTMusicApp : public IApp {
  uint32_t m_lastProgMs = 0;

public:
  const char* id() const override { return "youtube_music"; }

  void onCreate(lv_obj_t* parent, UIShell::SettingsTab) override {
    const auto& th = ThemeEngine::current();
    s_ytmTitleLbl = s_ytmArtistLbl = s_ytmPlayBtnLbl = s_ytmBar = nullptr;

    lv_obj_t* top = UIKit::createAppHeader(parent, "YOUTUBE MUSIC", [](lv_event_t*) {
      UIShell::navigateTo(UIShell::Page::START_TILES);
    });

    lv_obj_t* syncBtn = lv_btn_create(top);
    lv_obj_set_size(syncBtn, 160, 34);
    lv_obj_align(syncBtn, LV_ALIGN_RIGHT_MID, 0, 0);
    UIKit::styleFlatBox(syncBtn, th.accent, th.accent, 2);
    lv_obj_t* sl = lv_label_create(syncBtn);
    lv_label_set_text(sl, "SYNC COMPANION");
    lv_obj_set_style_text_font(sl, &font_sm_12, 0);
    lv_obj_set_style_text_color(sl, UIKit::C(0xFFFFFF), 0);
    lv_obj_center(sl);
    lv_obj_add_event_cb(syncBtn, [](lv_event_t*) { NetServices::sendYtmCommand("/status"); }, LV_EVENT_CLICKED, nullptr);

    // Industrial NothingOS Disc Art
    lv_obj_t* art = lv_obj_create(parent);
    lv_obj_set_pos(art, 24, 76);
    lv_obj_set_size(art, 230, 230);
    UIKit::styleFlatBox(art, th.surface, th.border, 2);
    lv_obj_remove_flag(art, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* ring = lv_obj_create(art);
    lv_obj_set_size(ring, 168, 168);
    lv_obj_center(ring);
    UIKit::styleFlatBox(ring, th.bg, th.accent, LV_RADIUS_CIRCLE);
    lv_obj_set_style_border_width(ring, 3, 0);

    lv_obj_t* core = lv_obj_create(ring);
    lv_obj_set_size(core, 48, 48);
    lv_obj_center(core);
    UIKit::styleFlatBox(core, th.accent, th.accent, LV_RADIUS_CIRCLE);

    lv_obj_t* ytLbl = lv_label_create(art);
    lv_label_set_text(ytLbl, "YTM // HUB");
    lv_obj_set_style_text_font(ytLbl, &font_sm_12, 0);
    lv_obj_set_style_text_color(ytLbl, UIKit::C(th.muted), 0);
    lv_obj_align(ytLbl, LV_ALIGN_BOTTOM_MID, 0, -4);

    // Track info + controls
    lv_obj_t* infoBox = lv_obj_create(parent);
    lv_obj_set_pos(infoBox, 274, 76);
    lv_obj_set_size(infoBox, 502, 230);
    UIKit::styleFlatBox(infoBox, th.surface, th.border, 2);
    lv_obj_set_style_pad_all(infoBox, 18, 0);
    lv_obj_remove_flag(infoBox, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* accLbl = lv_label_create(infoBox);
    String acc = "COMPANION: " + g_cfg.ytmCompanionUrl;
    lv_label_set_text(accLbl, acc.c_str());
    lv_obj_set_width(accLbl, 464);
    lv_label_set_long_mode(accLbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(accLbl, &font_sm_12, 0);
    lv_obj_set_style_text_color(accLbl, UIKit::C(th.accent), 0);

    s_ytmTitleLbl = lv_label_create(infoBox);
    lv_obj_set_style_text_font(s_ytmTitleLbl, &font_sg_20, 0);
    lv_obj_set_style_text_color(s_ytmTitleLbl, UIKit::C(th.text), 0);
    lv_obj_align(s_ytmTitleLbl, LV_ALIGN_TOP_LEFT, 0, 28);

    s_ytmArtistLbl = lv_label_create(infoBox);
    lv_obj_set_style_text_font(s_ytmArtistLbl, &font_sm_14, 0);
    lv_obj_set_style_text_color(s_ytmArtistLbl, UIKit::C(th.muted), 0);
    lv_obj_align(s_ytmArtistLbl, LV_ALIGN_TOP_LEFT, 0, 58);

    s_ytmBar = lv_bar_create(infoBox);
    lv_obj_set_size(s_ytmBar, 464, 10);
    lv_obj_align(s_ytmBar, LV_ALIGN_TOP_LEFT, 0, 96);
    lv_obj_set_style_bg_color(s_ytmBar, UIKit::C(th.bg), LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_ytmBar, UIKit::C(th.accent), LV_PART_INDICATOR);
    lv_obj_set_style_radius(s_ytmBar, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(s_ytmBar, 0, LV_PART_INDICATOR);

    auto makeCtrl = [&](int x, int w, const char* txt, bool primary, lv_obj_t** outLbl, lv_event_cb_t cb) {
      lv_obj_t* b = lv_btn_create(infoBox);
      lv_obj_set_pos(b, x, 132);
      lv_obj_set_size(b, w, 54);
      UIKit::styleFlatBox(b, primary ? th.accent : th.surface2, primary ? th.accent : th.border, 2);
      lv_obj_t* l = lv_label_create(b);
      lv_label_set_text(l, txt);
      lv_obj_set_style_text_font(l, &font_sm_14, 0);
      lv_obj_set_style_text_color(l, UIKit::C(primary ? 0xFFFFFF : th.text), 0);
      lv_obj_center(l);
      if (outLbl) *outLbl = l;
      lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
    };

    makeCtrl(0, 120, "|< ANT", false, nullptr, [](lv_event_t*) {
      s_ytmTrackIdx = (s_ytmTrackIdx + DEMO_TRACK_COUNT - 1) % DEMO_TRACK_COUNT;
      NetServices::g_ytm.title = DEMO_TRACKS[s_ytmTrackIdx].title;
      NetServices::g_ytm.artist = DEMO_TRACKS[s_ytmTrackIdx].artist;
      NetServices::g_ytm.album = DEMO_TRACKS[s_ytmTrackIdx].album;
      NetServices::g_ytm.progressPct = 5;
      NetServices::sendYtmCommand("/prev");
      syncYtmWidgets();
    });

    makeCtrl(134, 196, "PLAY", true, &s_ytmPlayBtnLbl, [](lv_event_t*) {
      NetServices::g_ytm.playing = !NetServices::g_ytm.playing;
      NetServices::sendYtmCommand(NetServices::g_ytm.playing ? "/play" : "/pause");
      syncYtmWidgets();
    });

    makeCtrl(344, 120, "SIG >|", false, nullptr, [](lv_event_t*) {
      s_ytmTrackIdx = (s_ytmTrackIdx + 1) % DEMO_TRACK_COUNT;
      NetServices::g_ytm.title = DEMO_TRACKS[s_ytmTrackIdx].title;
      NetServices::g_ytm.artist = DEMO_TRACKS[s_ytmTrackIdx].artist;
      NetServices::g_ytm.album = DEMO_TRACKS[s_ytmTrackIdx].album;
      NetServices::g_ytm.progressPct = 5;
      NetServices::sendYtmCommand("/next");
      syncYtmWidgets();
    });

    // Playlist Strip
    lv_obj_t* plBar = lv_obj_create(parent);
    lv_obj_set_pos(plBar, 24, 324);
    lv_obj_set_size(plBar, 752, 98);
    UIKit::styleFlatBox(plBar, th.surface, th.border, 2);
    lv_obj_set_style_pad_all(plBar, 12, 0);
    lv_obj_set_flex_flow(plBar, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(plBar, 10, 0);
    lv_obj_remove_flag(plBar, LV_OBJ_FLAG_SCROLLABLE);

    for (int i = 0; i < DEMO_TRACK_COUNT; i++) {
      lv_obj_t* card = lv_btn_create(plBar);
      lv_obj_set_size(card, 174, 72);
      UIKit::styleFlatBox(card, th.surface2, th.border, 2);
      lv_obj_set_style_pad_all(card, 8, 0);
      lv_obj_t* lt = lv_label_create(card);
      lv_label_set_text(lt, DEMO_TRACKS[i].title);
      lv_obj_set_width(lt, 156);
      lv_label_set_long_mode(lt, LV_LABEL_LONG_DOT);
      lv_obj_set_style_text_font(lt, &font_sm_14, 0);
      lv_obj_set_style_text_color(lt, UIKit::C(th.text), 0);
      lv_obj_align(lt, LV_ALIGN_TOP_LEFT, 0, 2);

      lv_obj_t* la = lv_label_create(card);
      lv_label_set_text(la, DEMO_TRACKS[i].artist);
      lv_obj_set_width(la, 156);
      lv_label_set_long_mode(la, LV_LABEL_LONG_DOT);
      lv_obj_set_style_text_font(la, &font_sm_12, 0);
      lv_obj_set_style_text_color(la, UIKit::C(th.muted), 0);
      lv_obj_align(la, LV_ALIGN_BOTTOM_LEFT, 0, -2);

      lv_obj_add_event_cb(card, [](lv_event_t* e) {
        int idx = (int)(uintptr_t)lv_event_get_user_data(e);
        s_ytmTrackIdx = idx;
        NetServices::g_ytm.title = DEMO_TRACKS[idx].title;
        NetServices::g_ytm.artist = DEMO_TRACKS[idx].artist;
        NetServices::g_ytm.album = DEMO_TRACKS[idx].album;
        NetServices::g_ytm.playing = true;
        NetServices::g_ytm.progressPct = 10;
        syncYtmWidgets();
      }, LV_EVENT_CLICKED, (void*)(uintptr_t)i);
    }

    syncYtmWidgets();
  }

  void onTick() override {
    if (NetServices::g_ytmDirty) {
      NetServices::g_ytmDirty = false;
      syncYtmWidgets();
    }
    uint32_t now = millis();
    if (NetServices::g_ytm.playing && (now - m_lastProgMs >= 1000)) {
      m_lastProgMs = now;
      NetServices::g_ytm.progressPct = (NetServices::g_ytm.progressPct + 2) % 100;
      if (s_ytmBar) lv_bar_set_value(s_ytmBar, NetServices::g_ytm.progressPct, LV_ANIM_ON);
    }
  }

  void onDestroy() override {
    s_ytmTitleLbl = s_ytmArtistLbl = s_ytmPlayBtnLbl = s_ytmBar = nullptr;
  }
};

static YTMusicApp s_ytmApp;
IApp* getYTMusicApp() { return &s_ytmApp; }
