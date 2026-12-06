#include "../ui/app_interface.h"
#include "../ui/ui_kit.h"
#include "../fonts/fonts.h"
#include "../core/os_config.h"
#include "../core/theme_engine.h"
#include "../services/web_engine.h"
#include <Waveshare7HAL.h>

// ============================================================================
// APP MODULE 3: METRONET ENGINE v1.6 BROWSER (HTML / XML / RSS + MicroSD)
// ============================================================================

static lv_obj_t* s_webUrlTa = nullptr;
static lv_obj_t* s_webStatsLbl = nullptr;
static lv_obj_t* s_webViewBox = nullptr;

static void openSDFilesModal() {
  const auto& th = ThemeEngine::current();
  WebEngine::refreshSDFileList();

  lv_obj_t* overlay = UIKit::createModalContainer(480, false);
  lv_obj_set_style_pad_all(overlay, 18, 0);

  lv_obj_t* h = lv_label_create(overlay);
  lv_label_set_text(h, "ARCHIVOS LOCALES MICROSD (/web/saved)");
  lv_obj_set_style_text_font(h, &font_doto_28, 0);
  lv_obj_set_style_text_color(h, UIKit::C(th.text), 0);

  lv_obj_t* closeBtn = lv_btn_create(overlay);
  lv_obj_set_size(closeBtn, 110, 36);
  lv_obj_align(closeBtn, LV_ALIGN_TOP_RIGHT, 0, 0);
  UIKit::styleFlatBox(closeBtn, th.surface2, th.border, 2);
  lv_obj_t* cl = lv_label_create(closeBtn);
  lv_label_set_text(cl, "CERRAR X");
  lv_obj_set_style_text_font(cl, &font_sm_12, 0);
  lv_obj_set_style_text_color(cl, UIKit::C(th.text), 0);
  lv_obj_center(cl);
  lv_obj_add_event_cb(closeBtn, [](lv_event_t*) { UIKit::closeModalAndKeyboard(); }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* list = lv_obj_create(overlay);
  lv_obj_set_pos(list, 0, 52);
  lv_obj_set_size(list, 764, 386);
  lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(list, 0, 0);
  lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(list, 8, 0);

  if (WebEngine::g_sdFiles.empty()) {
    lv_obj_t* emp = lv_label_create(list);
    lv_label_set_text(emp, BoardHAL::g_state.sd_ok
      ? "No hay archivos en /web/saved/. Pulsa 'GUARDAR' en cualquier página o copia .html/.xml/.json ahí."
      : "No se detectó MicroSD en FAT32. Inserta una tarjeta (hot-plug automático).");
    lv_obj_set_width(emp, 720);
    lv_obj_set_style_text_font(emp, &font_sg_16, 0);
    lv_obj_set_style_text_color(emp, UIKit::C(th.muted), 0);
    return;
  }

  for (const auto& fpath : WebEngine::g_sdFiles) {
    lv_obj_t* row = lv_btn_create(list);
    lv_obj_set_size(row, 740, 48);
    UIKit::styleFlatBox(row, th.surface, th.border, 2);
    lv_obj_set_style_pad_hor(row, 14, 0);
    lv_obj_t* fl = lv_label_create(row);
    lv_label_set_text(fl, fpath.c_str());
    lv_obj_set_style_text_font(fl, &font_sg_16, 0);
    lv_obj_set_style_text_color(fl, UIKit::C(th.text), 0);
    lv_obj_align(fl, LV_ALIGN_LEFT_MID, 0, 0);

    String sdUrl = "sd://" + fpath;
    char* uDup = strdup(sdUrl.c_str());
    lv_obj_add_event_cb(row, [](lv_event_t* e) {
      const char* u = (const char*)lv_event_get_user_data(e);
      if (u) WebEngine::openUrl(String(u));
      UIKit::closeModalAndKeyboard();
    }, LV_EVENT_CLICKED, uDup);
    lv_obj_add_event_cb(row, [](lv_event_t* e) { free(lv_event_get_user_data(e)); }, LV_EVENT_DELETE, uDup);
  }
}

class BrowserApp : public IApp {
  void refreshViewport() {
    if (!s_webViewBox) return;
    const auto& th = ThemeEngine::current();
    lv_obj_clean(s_webViewBox);

    String url, title, stats;
    std::vector<WebBlock> blocks;
    WebEngine::ensureMutex();
    if (xSemaphoreTake(WebEngine::g_mutex, pdMS_TO_TICKS(80)) == pdTRUE) {
      url    = WebEngine::g_currentUrl;
      title  = WebEngine::g_pageTitle;
      stats  = WebEngine::g_pageStats;
      blocks = WebEngine::g_blocks;
      xSemaphoreGive(WebEngine::g_mutex);
    }

    if (s_webUrlTa && url.length() > 0) lv_textarea_set_text(s_webUrlTa, url.c_str());
    if (s_webStatsLbl) lv_label_set_text(s_webStatsLbl, stats.c_str());

    lv_obj_t* h = lv_label_create(s_webViewBox);
    lv_label_set_text(h, title.c_str());
    lv_obj_set_width(h, 730);
    lv_obj_set_style_text_font(h, &font_sg_20, 0);
    lv_obj_set_style_text_color(h, UIKit::C(th.accent), 0);

    if (blocks.empty()) {
      lv_obj_t* hint = lv_label_create(s_webViewBox);
      lv_label_set_text(hint, "Escribe una URL o búsqueda (ej. 'ESP32') para buscar en DuckDuckGo Lite, o toca un marcador RSS / Wikipedia / MicroSD.");
      lv_obj_set_width(hint, 730);
      lv_obj_set_style_text_font(hint, &font_sg_16, 0);
      lv_obj_set_style_text_color(hint, UIKit::C(th.muted), 0);
      return;
    }

    for (const auto& blk : blocks) {
      if (blk.type == WebBlockType::LINK && blk.href.length() > 0) {
        lv_obj_t* btn = lv_btn_create(s_webViewBox);
        lv_obj_set_width(btn, 730);
        lv_obj_set_height(btn, LV_SIZE_CONTENT);
        UIKit::styleFlatBox(btn, th.surface2, th.accent, 2);
        lv_obj_set_style_pad_hor(btn, 12, 0);
        lv_obj_set_style_pad_ver(btn, 8, 0);

        String lbl = "> " + blk.text;
        lv_obj_t* l = lv_label_create(btn);
        lv_label_set_text(l, lbl.c_str());
        lv_obj_set_width(l, 700);
        lv_obj_set_style_text_font(l, &font_sg_16, 0);
        lv_obj_set_style_text_color(l, UIKit::C(th.text), 0);

        char* hrefDup = strdup(blk.href.c_str());
        lv_obj_add_event_cb(btn, [](lv_event_t* e) {
          const char* u = (const char*)lv_event_get_user_data(e);
          if (u && s_webStatsLbl) lv_label_set_text(s_webStatsLbl, "STREAMING DESDE RED / SD...");
          if (u) WebEngine::openUrl(String(u));
        }, LV_EVENT_CLICKED, hrefDup);
        lv_obj_add_event_cb(btn, [](lv_event_t* e) { free(lv_event_get_user_data(e)); }, LV_EVENT_DELETE, hrefDup);
      } else if (blk.type == WebBlockType::HEADING) {
        lv_obj_t* l = lv_label_create(s_webViewBox);
        lv_label_set_text(l, blk.text.c_str());
        lv_obj_set_width(l, 730);
        lv_obj_set_style_text_font(l, &font_sg_20, 0);
        lv_obj_set_style_text_color(l, UIKit::C(th.accent2), 0);
      } else {
        lv_obj_t* l = lv_label_create(s_webViewBox);
        String txt = (blk.type == WebBlockType::LIST_ITEM) ? ("- " + blk.text) : blk.text;
        lv_label_set_text(l, txt.c_str());
        lv_obj_set_width(l, 730);
        lv_obj_set_style_text_font(l, &font_sg_16, 0);
        lv_obj_set_style_text_color(l, UIKit::C(th.text), 0);
      }
    }
  }

public:
  const char* id() const override { return "browser"; }

  void onCreate(lv_obj_t* parent, UIShell::SettingsTab) override {
    const auto& th = ThemeEngine::current();
    s_webUrlTa = s_webStatsLbl = s_webViewBox = nullptr;

    lv_obj_t* bar = lv_obj_create(parent);
    lv_obj_set_size(bar, 800, 54);
    lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, 0);
    UIKit::styleFlatBox(bar, th.surface, th.border, 0);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_pad_hor(bar, 10, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* homeBtn = lv_btn_create(bar);
    lv_obj_set_size(homeBtn, 68, 36);
    lv_obj_align(homeBtn, LV_ALIGN_LEFT_MID, 0, 0);
    UIKit::styleFlatBox(homeBtn, th.surface2, th.border, 2);
    lv_obj_t* hl = lv_label_create(homeBtn);
    lv_label_set_text(hl, "HOME");
    lv_obj_set_style_text_font(hl, &font_sm_12, 0);
    lv_obj_set_style_text_color(hl, UIKit::C(th.text), 0);
    lv_obj_center(hl);
    lv_obj_add_event_cb(homeBtn, [](lv_event_t*) {
      UIKit::closeModalAndKeyboard();
      UIShell::navigateTo(UIShell::Page::START_TILES);
    }, LV_EVENT_CLICKED, nullptr);

    lv_obj_t* backBtn = lv_btn_create(bar);
    lv_obj_set_size(backBtn, 46, 36);
    lv_obj_align(backBtn, LV_ALIGN_LEFT_MID, 74, 0);
    UIKit::styleFlatBox(backBtn, th.surface2, th.border, 2);
    lv_obj_t* bl = lv_label_create(backBtn);
    lv_label_set_text(bl, "<");
    lv_obj_set_style_text_font(bl, &font_sm_14, 0);
    lv_obj_set_style_text_color(bl, UIKit::C(th.text), 0);
    lv_obj_center(bl);
    lv_obj_add_event_cb(backBtn, [](lv_event_t*) {
      if (WebEngine::canGoBack()) {
        if (s_webStatsLbl) lv_label_set_text(s_webStatsLbl, "VOLVIENDO...");
        WebEngine::goBack();
      }
    }, LV_EVENT_CLICKED, nullptr);

    s_webUrlTa = lv_textarea_create(bar);
    lv_obj_set_size(s_webUrlTa, 434, 36);
    lv_obj_align(s_webUrlTa, LV_ALIGN_LEFT_MID, 126, 0);
    lv_textarea_set_one_line(s_webUrlTa, true);
    lv_textarea_set_placeholder_text(s_webUrlTa, "URL o búsqueda (DuckDuckGo)...");
    lv_textarea_set_text(s_webUrlTa, WebEngine::g_currentUrl.length() ? WebEngine::g_currentUrl.c_str() : g_cfg.browserHomeUrl.c_str());
    UIKit::styleFlatBox(s_webUrlTa, th.bg, th.border, 2);
    lv_obj_set_style_text_color(s_webUrlTa, UIKit::C(th.text), 0);
    lv_obj_set_style_text_font(s_webUrlTa, &font_sm_14, 0);
    lv_obj_add_event_cb(s_webUrlTa, [](lv_event_t* e) {
      UIKit::attachKeyboard((lv_obj_t*)lv_event_get_target(e), [](lv_obj_t* input) {
        if (input) {
          if (s_webStatsLbl) lv_label_set_text(s_webStatsLbl, "CONECTANDO Y PARSEANDO...");
          WebEngine::openUrl(String(lv_textarea_get_text(input)));
        }
      });
    }, LV_EVENT_FOCUSED, nullptr);

    lv_obj_t* goBtn = lv_btn_create(bar);
    lv_obj_set_size(goBtn, 62, 36);
    lv_obj_align(goBtn, LV_ALIGN_RIGHT_MID, -148, 0);
    UIKit::styleFlatBox(goBtn, th.accent, th.accent, 2);
    lv_obj_t* gl = lv_label_create(goBtn);
    lv_label_set_text(gl, "IR");
    lv_obj_set_style_text_font(gl, &font_sm_14, 0);
    lv_obj_set_style_text_color(gl, UIKit::C(0xFFFFFF), 0);
    lv_obj_center(gl);
    lv_obj_add_event_cb(goBtn, [](lv_event_t*) {
      if (!s_webUrlTa) return;
      if (s_webStatsLbl) lv_label_set_text(s_webStatsLbl, "CONECTANDO Y PARSEANDO...");
      WebEngine::openUrl(String(lv_textarea_get_text(s_webUrlTa)));
    }, LV_EVENT_CLICKED, nullptr);

    lv_obj_t* saveBtn = lv_btn_create(bar);
    lv_obj_set_size(saveBtn, 72, 36);
    lv_obj_align(saveBtn, LV_ALIGN_RIGHT_MID, -70, 0);
    UIKit::styleFlatBox(saveBtn, th.surface2, th.border, 2);
    lv_obj_t* svl = lv_label_create(saveBtn);
    lv_label_set_text(svl, "GUARDAR");
    lv_obj_set_style_text_font(svl, &font_sm_12, 0);
    lv_obj_set_style_text_color(svl, UIKit::C(th.text), 0);
    lv_obj_center(svl);
    lv_obj_add_event_cb(saveBtn, [](lv_event_t*) {
      bool ok = WebEngine::saveCurrentCacheToSD();
      UIKit::showToast(ok ? "PÁGINA GUARDADA EN /web/saved/" : "SIN MICROSD O CACHÉ VACÍA");
    }, LV_EVENT_CLICKED, nullptr);

    lv_obj_t* sdBtn = lv_btn_create(bar);
    lv_obj_set_size(sdBtn, 64, 36);
    lv_obj_align(sdBtn, LV_ALIGN_RIGHT_MID, 0, 0);
    UIKit::styleFlatBox(sdBtn, th.surface2, th.accent, 2);
    lv_obj_t* sdl = lv_label_create(sdBtn);
    lv_label_set_text(sdl, "SD");
    lv_obj_set_style_text_font(sdl, &font_sm_12, 0);
    lv_obj_set_style_text_color(sdl, UIKit::C(th.accent), 0);
    lv_obj_center(sdl);
    lv_obj_add_event_cb(sdBtn, [](lv_event_t*) { openSDFilesModal(); }, LV_EVENT_CLICKED, nullptr);

    // Dynamic Bookmarks
    lv_obj_t* bm = lv_obj_create(parent);
    lv_obj_set_pos(bm, 12, 60);
    lv_obj_set_size(bm, 776, 38);
    lv_obj_set_style_bg_opa(bm, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(bm, 0, 0);
    lv_obj_set_style_pad_all(bm, 0, 0);
    lv_obj_set_flex_flow(bm, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(bm, 8, 0);

    for (size_t i = 0; i < WebEngine::g_bookmarks.size(); i++) {
      lv_obj_t* b = lv_btn_create(bm);
      lv_obj_set_size(b, 148, 32);
      UIKit::styleFlatBox(b, th.surface, th.border, 2);
      lv_obj_t* l = lv_label_create(b);
      lv_label_set_text(l, WebEngine::g_bookmarks[i].name.c_str());
      lv_obj_set_style_text_font(l, &font_sm_12, 0);
      lv_obj_set_style_text_color(l, UIKit::C(th.text), 0);
      lv_obj_center(l);
      lv_obj_add_event_cb(b, [](lv_event_t* e) {
        size_t idx = (size_t)(uintptr_t)lv_event_get_user_data(e);
        if (idx < WebEngine::g_bookmarks.size()) {
          if (s_webStatsLbl) lv_label_set_text(s_webStatsLbl, "CARGANDO STREAM...");
          WebEngine::openUrl(WebEngine::g_bookmarks[idx].url);
        }
      }, LV_EVENT_CLICKED, (void*)(uintptr_t)i);
    }

    s_webStatsLbl = lv_label_create(parent);
    lv_obj_set_pos(s_webStatsLbl, 14, 102);
    lv_label_set_text(s_webStatsLbl, WebEngine::g_pageStats.c_str());
    lv_obj_set_style_text_font(s_webStatsLbl, &font_sm_12, 0);
    lv_obj_set_style_text_color(s_webStatsLbl, UIKit::C(th.muted), 0);

    s_webViewBox = lv_obj_create(parent);
    lv_obj_set_pos(s_webViewBox, 12, 120);
    lv_obj_set_size(s_webViewBox, 776, 314);
    UIKit::styleFlatBox(s_webViewBox, th.surface, th.border, 2);
    lv_obj_set_style_pad_all(s_webViewBox, 14, 0);
    lv_obj_set_flex_flow(s_webViewBox, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_webViewBox, 8, 0);

    refreshViewport();
  }

  void onTick() override {
    if (WebEngine::g_dirty) {
      WebEngine::g_dirty = false;
      refreshViewport();
    }
  }

  void onDestroy() override {
    s_webUrlTa = s_webStatsLbl = s_webViewBox = nullptr;
  }
};

static BrowserApp s_browserApp;
IApp* getBrowserApp() { return &s_browserApp; }
