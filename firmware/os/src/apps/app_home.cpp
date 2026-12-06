#include "../ui/app_interface.h"
#include "../ui/ui_kit.h"
#include "../fonts/fonts.h"
#include "../core/os_config.h"
#include "../core/theme_engine.h"
#include "../core/pim_storage.h"
#include "../services/net_services.h"
#include <Waveshare7HAL.h>

// ============================================================================
// APP MODULE 1: METRO START SCREEN (LIVE TILES) & APP LIST (A-Z)
// Completely destroyed via onDestroy() whenever any other app opens so 100%
// of CPU and RAM goes to the active app!
// ============================================================================

class HomeTilesApp : public IApp {
  static constexpr int PARTICLE_COUNT = 12;
  lv_obj_t* m_clock = nullptr;
  lv_obj_t* m_date = nullptr;
  lv_obj_t* m_wifiSub = nullptr;
  lv_obj_t* m_bleSub = nullptr;
  lv_obj_t* m_ytmSub = nullptr;
  lv_obj_t* m_sysSub = nullptr;
  lv_obj_t* m_particles[PARTICLE_COUNT] = {nullptr};
  int m_pX[PARTICLE_COUNT] = {0};
  int m_pY[PARTICLE_COUNT] = {0};
  int m_pSpeed[PARTICLE_COUNT] = {0};
  uint32_t m_lastParticleMs = 0;
  uint32_t m_lastLiveMs = 0;

public:
  const char* id() const override { return "home_tiles"; }

  void onCreate(lv_obj_t* parent, UIShell::SettingsTab) override {
    const auto& th = ThemeEngine::current();
    m_clock = m_date = m_wifiSub = m_bleSub = m_ytmSub = m_sysSub = nullptr;
    for (int i = 0; i < PARTICLE_COUNT; i++) m_particles[i] = nullptr;

    lv_obj_t* grid = lv_obj_create(parent);
    lv_obj_set_size(grid, 800, 444);
    lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(grid, 0, 0);
    lv_obj_set_style_pad_all(grid, 0, 0);
    lv_obj_remove_flag(grid, LV_OBJ_FLAG_SCROLLABLE);

    // ---- COLUMN 1 (x=14, w=304): Hero Clock Live Tile + YouTube Music ----
    lv_obj_t* clockTile = lv_btn_create(grid);
    lv_obj_set_pos(clockTile, 14, 14);
    lv_obj_set_size(clockTile, 304, 212);
    UIKit::styleFlatBox(clockTile, th.surface, th.border, 2);
    lv_obj_set_style_pad_all(clockTile, 18, 0);
    lv_obj_remove_flag(clockTile, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(clockTile, [](lv_event_t*) { UIShell::navigateTo(UIShell::Page::CALENDAR_EVENTS); }, LV_EVENT_CLICKED, nullptr);

    lv_obj_t* banner = lv_label_create(clockTile);
    lv_label_set_text(banner, th.banner);
    lv_obj_set_style_text_font(banner, &font_sm_12, 0);
    lv_obj_set_style_text_color(banner, UIKit::C(th.accent), 0);
    lv_obj_set_width(banner, 268);
    lv_label_set_long_mode(banner, LV_LABEL_LONG_DOT);
    lv_obj_align(banner, LV_ALIGN_TOP_LEFT, 0, 0);

    char tBuf[24], dBuf[48];
    UIKit::getFormattedTime(tBuf, sizeof(tBuf), dBuf, sizeof(dBuf));

    m_clock = lv_label_create(clockTile);
    lv_label_set_text(m_clock, tBuf);
    lv_obj_set_style_text_font(m_clock, &font_doto_48, 0);
    lv_obj_set_style_text_color(m_clock, UIKit::C(th.text), 0);
    lv_obj_align(m_clock, LV_ALIGN_LEFT_MID, 0, -6);

    m_date = lv_label_create(clockTile);
    lv_label_set_text(m_date, dBuf);
    lv_obj_set_style_text_font(m_date, &font_sm_14, 0);
    lv_obj_set_style_text_color(m_date, UIKit::C(th.muted), 0);
    lv_obj_align(m_date, LV_ALIGN_BOTTOM_LEFT, 0, -20);

    lv_obj_t* ownerLbl = lv_label_create(clockTile);
    String hi = "HOLA, " + g_cfg.ownerName + " · CALENDARIO >";
    lv_label_set_text(ownerLbl, hi.c_str());
    lv_obj_set_style_text_font(ownerLbl, &font_sm_12, 0);
    lv_obj_set_style_text_color(ownerLbl, UIKit::C(th.accent2), 0);
    lv_obj_align(ownerLbl, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    UIKit::createMetroTile(grid, 14, 238, 304, 192, th.surface, th.border,
                    "YOUTUBE MUSIC // HUB", NetServices::g_ytm.title.c_str(),
                    NetServices::g_ytm.artist.c_str(), &m_ytmSub,
                    [](lv_event_t*) { UIShell::navigateTo(UIShell::Page::YOUTUBE_MUSIC); }, nullptr, true);

    lv_obj_t* musicTag = lv_label_create(grid);
    lv_label_set_text(musicTag, "MÚSICA");
    lv_obj_set_style_text_font(musicTag, &font_doto_28, 0);
    lv_obj_set_style_text_color(musicTag, UIKit::C(th.accent), 0);
    lv_obj_set_pos(musicTag, 38, 286);
    lv_obj_remove_flag(musicTag, LV_OBJ_FLAG_CLICKABLE);

    // ---- COLUMN 2 (x=330, w=224): Wi-Fi, Bluetooth LE, MetroNet Browser ----
    String wifiSub = (WiFi.status() == WL_CONNECTED)
        ? (WiFi.SSID() + " (" + String(WiFi.RSSI()) + " dBm)")
        : NetServices::g_wifiStatusText;
    UIKit::createMetroTile(grid, 330, 14, 224, 132, th.surface, th.border,
                    "RED // 2.4GHZ", "Wi-Fi", wifiSub.c_str(), &m_wifiSub,
                    [](lv_event_t*) { UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::WIFI); });

    String bleSub;
    if (!g_cfg.bleEnabled) bleSub = "Desactivado";
    else if (NetServices::g_bleConnected) bleSub = "Conectado: " + NetServices::g_bleConnectedName;
    else bleSub = "BLE 5.0 · " + String(NetServices::g_bleList.size()) + " disp.";
    UIKit::createMetroTile(grid, 330, 158, 224, 132, th.surface, th.border,
                    "RADIO // BLE 5.0", "Bluetooth", bleSub.c_str(), &m_bleSub,
                    [](lv_event_t*) { UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::BLUETOOTH); });

    UIKit::createMetroTile(grid, 330, 302, 224, 128, th.surface, th.border,
                    "METRONET // v1.6.1", "Navegador", "HTML · XML · RSS · SD", nullptr,
                    [](lv_event_t*) { UIShell::navigateTo(UIShell::Page::WEB_BROWSER); });

    // ---- COLUMN 3 (x=566, w=220): Temas, Ajustes + Notas, Sistema + Lista Apps ----
    UIKit::createMetroTile(grid, 566, 14, 220, 132, th.accent, th.accent,
                    th.code, "Temas", th.name, nullptr,
                    [](lv_event_t*) { UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::THEMES); });

    UIKit::createMetroTile(grid, 566, 158, 104, 132, th.surface, th.border,
                    "CFG", "Ajustes", "Wi-Fi·BLE", nullptr,
                    [](lv_event_t*) { UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::WIFI); });

    char notesSub[24];
    snprintf(notesSub, sizeof(notesSub), "%u notas", (unsigned)PIMStorage::g_notes.size());
    UIKit::createMetroTile(grid, 682, 158, 104, 132, th.surface, th.border,
                    "PIM", "Notas", notesSub, nullptr,
                    [](lv_event_t*) { UIShell::navigateTo(UIShell::Page::NOTES); });

    char sysBuf[24];
    snprintf(sysBuf, sizeof(sysBuf), BoardHAL::g_state.sd_ok ? "SD OK" : "SIN SD");
    UIKit::createMetroTile(grid, 566, 302, 104, 128, th.surface, th.border,
                    "SYS", "Sistema", sysBuf, &m_sysSub,
                    [](lv_event_t*) { UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::SYSTEM_SD); });

    lv_obj_t* appsBtn = lv_btn_create(grid);
    lv_obj_set_pos(appsBtn, 682, 302);
    lv_obj_set_size(appsBtn, 104, 128);
    UIKit::styleFlatBox(appsBtn, th.surface2, th.accent, 2);
    lv_obj_remove_flag(appsBtn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(appsBtn, [](lv_event_t*) { UIShell::navigateTo(UIShell::Page::APP_LIST); }, LV_EVENT_CLICKED, nullptr);

    lv_obj_t* arrow = lv_label_create(appsBtn);
    lv_label_set_text(arrow, "->");
    lv_obj_set_style_text_font(arrow, &font_doto_28, 0);
    lv_obj_set_style_text_color(arrow, UIKit::C(th.accent), 0);
    lv_obj_align(arrow, LV_ALIGN_TOP_LEFT, 6, 8);

    lv_obj_t* appsLbl = lv_label_create(appsBtn);
    lv_label_set_text(appsLbl, "Lista\nApps");
    lv_obj_set_style_text_font(appsLbl, &font_sg_16, 0);
    lv_obj_set_style_text_color(appsLbl, UIKit::C(th.text), 0);
    lv_obj_align(appsLbl, LV_ALIGN_BOTTOM_LEFT, 6, -4);

    // Seasonal dot-matrix particles (only exist while HomeTilesApp is active!)
    if (th.particles) {
      for (int i = 0; i < PARTICLE_COUNT; i++) {
        lv_obj_t* p = lv_obj_create(grid);
        int sz = (i % 3 == 0) ? 6 : 4;
        lv_obj_set_size(p, sz, sz);
        uint32_t col = (i % 2 == 0) ? th.accent2 : th.accent;
        lv_obj_set_style_bg_color(p, UIKit::C(col), 0);
        lv_obj_set_style_bg_opa(p, LV_OPA_60, 0);
        lv_obj_set_style_border_width(p, 0, 0);
        lv_obj_set_style_radius(p, 0, 0);
        lv_obj_remove_flag(p, LV_OBJ_FLAG_CLICKABLE);
        m_pX[i] = (i * 67 + 20) % 780;
        m_pY[i] = (i * 39) % 420;
        m_pSpeed[i] = 2 + (i % 3);
        lv_obj_set_pos(p, m_pX[i], m_pY[i]);
        m_particles[i] = p;
      }
    }
  }

  void onTick() override {
    uint32_t now = millis();
    if (now - m_lastParticleMs >= 33) { // Smooth 30 FPS drift without DMA contention
      m_lastParticleMs = now;
      for (int i = 0; i < PARTICLE_COUNT; i++) {
        if (!m_particles[i]) continue;
        m_pY[i] += m_pSpeed[i];
        if (m_pY[i] > 436) { m_pY[i] = -6; m_pX[i] = (m_pX[i] + 53) % 780; }
        lv_obj_set_pos(m_particles[i], m_pX[i], m_pY[i]);
      }
    }
    if (now - m_lastLiveMs >= 1000) {
      m_lastLiveMs = now;
      char tBuf[24], dBuf[48];
      UIKit::getFormattedTime(tBuf, sizeof(tBuf), dBuf, sizeof(dBuf));
      if (m_clock) lv_label_set_text(m_clock, tBuf);
      if (m_date)  lv_label_set_text(m_date, dBuf);
      if (m_wifiSub) {
        String ws = (WiFi.status() == WL_CONNECTED)
            ? (WiFi.SSID() + " (" + String(WiFi.RSSI()) + " dBm)")
            : NetServices::g_wifiStatusText;
        lv_label_set_text(m_wifiSub, ws.c_str());
      }
      if (m_bleSub) {
        String bs;
        if (!g_cfg.bleEnabled) bs = "Desactivado";
        else if (NetServices::g_bleConnected) bs = "Conectado: " + NetServices::g_bleConnectedName;
        else bs = "BLE 5.0 · " + String(NetServices::g_bleList.size()) + " disp.";
        lv_label_set_text(m_bleSub, bs.c_str());
      }
      if (m_sysSub) {
        lv_label_set_text(m_sysSub, BoardHAL::g_state.sd_ok ? "SD OK" : "SIN SD");
      }
    }
  }

  void onDestroy() override {
    m_clock = m_date = m_wifiSub = m_bleSub = m_ytmSub = m_sysSub = nullptr;
    for (int i = 0; i < PARTICLE_COUNT; i++) m_particles[i] = nullptr;
  }
};

// ============================================================================
// APP LIST (WINDOWS 10 MOBILE ALPHABETICAL VIEW)
// ============================================================================
struct AppEntry {
  const char* letter;
  const char* name;
  const char* desc;
  UIShell::Page page;
  UIShell::SettingsTab tab;
};

static const AppEntry ALL_APPS[] = {
  {"A", "Ajustes",             "Configuración estilo Metro del sistema",    UIShell::Page::SETTINGS, UIShell::SettingsTab::WIFI},
  {"A", "Ajustes de Apps",     "URLs de YouTube Music, Web, reloj y cumple", UIShell::Page::SETTINGS, UIShell::SettingsTab::APP_CONFIG},
  {"B", "Bluetooth LE",        "Escáner en vivo y conexión BLE 5.0",        UIShell::Page::SETTINGS, UIShell::SettingsTab::BLUETOOTH},
  {"C", "Calendario",          "Vista mensual, eventos y recordatorios",    UIShell::Page::CALENDAR_EVENTS, UIShell::SettingsTab::WIFI},
  {"N", "Navegador MetroNet",  "Parser HTML/XML/RSS + enlaces + MicroSD",   UIShell::Page::WEB_BROWSER, UIShell::SettingsTab::WIFI},
  {"N", "Notas",               "Bloc de notas persistente en SD y NVS",     UIShell::Page::NOTES, UIShell::SettingsTab::WIFI},
  {"S", "Sistema",             "Diagnóstico, FPS, Energía y Recovery",      UIShell::Page::SETTINGS, UIShell::SettingsTab::SYSTEM_SD},
  {"T", "Temas",               "Motor estacional NothingOS x Metro UI",     UIShell::Page::SETTINGS, UIShell::SettingsTab::THEMES},
  {"W", "Wi-Fi",               "Escaneo, teclado numérico y conexión NVS",  UIShell::Page::SETTINGS, UIShell::SettingsTab::WIFI},
  {"Y", "YouTube Music",       "Hub multimedia y Companion de Google",      UIShell::Page::YOUTUBE_MUSIC, UIShell::SettingsTab::WIFI}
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
