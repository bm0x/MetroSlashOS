#include "../ui/app_interface.h"
#include "../ui/ui_kit.h"
#include "../fonts/fonts.h"
#include "../core/os_config.h"
#include "../core/theme_engine.h"
#include "../services/web_engine.h"
#include <Waveshare7HAL.h>

// ============================================================================
// APP MODULE 3: METRONET v2.0 HÍBRIDO (HTML+CSS+Micro-JS + MODO PRO CHROMIUM)
// ============================================================================

static lv_obj_t* s_webUrlTa = nullptr;
static lv_obj_t* s_webStatsLbl = nullptr;
static lv_obj_t* s_webViewBox = nullptr;
static lv_obj_t* s_proBtn = nullptr;
static lv_obj_t* s_proBtnLbl = nullptr;
static lv_obj_t* s_bmRow = nullptr;
static lv_obj_t* s_proWrap = nullptr;
static lv_obj_t* s_proImg = nullptr;
static lv_obj_t* s_proStatusLbl = nullptr;
static lv_image_dsc_t s_proImgDsc = {};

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

  // Quick built-in interactive HTML+CSS+JS demo entry
  lv_obj_t* demoRow = lv_btn_create(list);
  lv_obj_set_size(demoRow, 740, 48);
  UIKit::styleFlatBox(demoRow, th.surface2, th.accent, 2);
  lv_obj_set_style_pad_hor(demoRow, 14, 0);
  lv_obj_t* dl = lv_label_create(demoRow);
  lv_label_set_text(dl, "app://demo  ·  Demo interactiva HTML + CSS + Micro-JS (offline)");
  lv_obj_set_style_text_font(dl, &font_sg_16, 0);
  lv_obj_set_style_text_color(dl, UIKit::C(th.accent), 0);
  lv_obj_align(dl, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_add_event_cb(demoRow, [](lv_event_t*) {
    WebEngine::g_proMode = false;
    WebEngine::openUrl("app://demo");
    UIKit::closeModalAndKeyboard();
  }, LV_EVENT_CLICKED, nullptr);

  // Configure Modo PRO remote URL (PC / Raspberry Pi / VPS)
  lv_obj_t* proCfg = lv_btn_create(list);
  lv_obj_set_size(proCfg, 740, 48);
  UIKit::styleFlatBox(proCfg, th.surface, th.border, 2);
  lv_obj_set_style_pad_hor(proCfg, 14, 0);
  lv_obj_t* pl = lv_label_create(proCfg);
  String plTxt = "Configurar servidor MODO PRO (" + g_cfg.proProxyUrl + ")";
  lv_label_set_text(pl, plTxt.c_str());
  lv_obj_set_style_text_font(pl, &font_sm_14, 0);
  lv_obj_set_style_text_color(pl, UIKit::C(th.text), 0);
  lv_obj_align(pl, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_add_event_cb(proCfg, [](lv_event_t*) {
    UIKit::closeModalAndKeyboard();
    const auto& t2 = ThemeEngine::current();
    lv_obj_t* ov = UIKit::createModalContainer(250, true);
    lv_obj_set_style_pad_all(ov, 18, 0);
    lv_obj_t* tit = lv_label_create(ov);
    lv_label_set_text(tit, "SERVIDOR MODO PRO (PC / RASPBERRY PI / VPS)");
    lv_obj_set_style_text_font(tit, &font_sm_14, 0);
    lv_obj_set_style_text_color(tit, UIKit::C(t2.accent), 0);
    lv_obj_t* ta = lv_textarea_create(ov);
    lv_obj_set_size(ta, 740, 44);
    lv_obj_set_pos(ta, 0, 38);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_text(ta, g_cfg.proProxyUrl.c_str());
    UIKit::styleFlatBox(ta, t2.bg, t2.accent, 2);
    lv_obj_set_style_text_color(ta, UIKit::C(t2.text), 0);
    lv_obj_set_style_text_font(ta, &font_sm_14, 0);
    UIKit::attachKeyboard(ta, [](lv_obj_t* tObj) {
      String u = lv_textarea_get_text(tObj); u.trim();
      if (u.length() > 6) {
        g_cfg.proProxyUrl = u;
        g_cfg.save();
        UIKit::showToast(("MODO PRO -> " + u).c_str());
      }
      UIKit::closeModalAndKeyboard();
    });
  }, LV_EVENT_CLICKED, nullptr);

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
      WebEngine::g_proMode = false;
      if (u) WebEngine::openUrl(String(u));
      UIKit::closeModalAndKeyboard();
    }, LV_EVENT_CLICKED, uDup);
    lv_obj_add_event_cb(row, [](lv_event_t* e) { free(lv_event_get_user_data(e)); }, LV_EVENT_DELETE, uDup);
  }
}

static const lv_font_t* pickFont(const WebCssStyle& css, const lv_font_t* fallback) {
  if (css.fontSize == 4) return &font_doto_28;
  if (css.fontSize == 3) return &font_sg_20;
  if (css.fontSize == 2) return &font_sg_16;
  if (css.fontSize == 1) return &font_sm_12;
  return fallback;
}

static lv_text_align_t pickAlign(const WebCssStyle& css) {
  if (css.align == 1) return LV_TEXT_ALIGN_CENTER;
  if (css.align == 2) return LV_TEXT_ALIGN_RIGHT;
  return LV_TEXT_ALIGN_LEFT;
}

class BrowserApp : public IApp {
  void syncModeVisibility() {
    const auto& th = ThemeEngine::current();
    bool pro = WebEngine::g_proMode;
    if (s_proBtn && s_proBtnLbl) {
      UIKit::styleFlatBox(s_proBtn, pro ? th.accent : th.surface2, pro ? th.accent : th.border, 2);
      lv_obj_set_style_text_color(s_proBtnLbl, UIKit::C(pro ? 0xFFFFFF : th.text), 0);
      lv_label_set_text(s_proBtnLbl, pro ? "PRO*" : "PRO");
    }
    if (s_bmRow)       { if (pro) lv_obj_add_flag(s_bmRow, LV_OBJ_FLAG_HIDDEN);       else lv_obj_remove_flag(s_bmRow, LV_OBJ_FLAG_HIDDEN); }
    if (s_webStatsLbl) { if (pro) lv_obj_add_flag(s_webStatsLbl, LV_OBJ_FLAG_HIDDEN); else lv_obj_remove_flag(s_webStatsLbl, LV_OBJ_FLAG_HIDDEN); }
    if (s_webViewBox)  { if (pro) lv_obj_add_flag(s_webViewBox, LV_OBJ_FLAG_HIDDEN);  else lv_obj_remove_flag(s_webViewBox, LV_OBJ_FLAG_HIDDEN); }
    if (s_proWrap)     { if (pro) lv_obj_remove_flag(s_proWrap, LV_OBJ_FLAG_HIDDEN);  else lv_obj_add_flag(s_proWrap, LV_OBJ_FLAG_HIDDEN); }
  }

  void refreshProViewport() {
    if (!s_proImg || !s_proStatusLbl) return;
    lv_label_set_text(s_proStatusLbl, WebEngine::g_proStatus.c_str());
    if (WebEngine::g_proHasFrame && WebEngine::g_proFb) {
      s_proImgDsc.header.magic = LV_IMAGE_HEADER_MAGIC;
      s_proImgDsc.header.cf    = LV_COLOR_FORMAT_RGB565;
      s_proImgDsc.header.w     = WebEngine::PRO_W;
      s_proImgDsc.header.h     = WebEngine::PRO_H;
      s_proImgDsc.header.stride = WebEngine::PRO_W * 2;
      s_proImgDsc.data_size    = WebEngine::PRO_BYTES;
      s_proImgDsc.data         = (const uint8_t*)WebEngine::g_proFb;
      lv_image_set_src(s_proImg, &s_proImgDsc);
      lv_obj_invalidate(s_proImg);
      lv_obj_add_flag(s_proStatusLbl, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_remove_flag(s_proStatusLbl, LV_OBJ_FLAG_HIDDEN);
    }
  }

  void refreshViewport(bool runScripts) {
    syncModeVisibility();
    if (WebEngine::g_proMode) {
      refreshProViewport();
      return;
    }
    if (!s_webViewBox) return;
    const auto& th = ThemeEngine::current();
    lv_obj_clean(s_webViewBox);

    if (runScripts) {
      WebEngine::runPageScripts();
    }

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

    if (blocks.empty()) {
      lv_obj_t* h = lv_label_create(s_webViewBox);
      lv_label_set_text(h, title.c_str());
      lv_obj_set_width(h, 730);
      lv_obj_set_style_text_font(h, &font_sg_20, 0);
      lv_obj_set_style_text_color(h, UIKit::C(th.accent), 0);

      lv_obj_t* hint = lv_label_create(s_webViewBox);
      lv_label_set_text(hint, "Toca 'Demo HTML+JS' para probar CSS y JavaScript nativo, 'Noticias BBC' para RSS en vivo, o activa 'PRO' para Chromium real.");
      lv_obj_set_width(hint, 730);
      lv_obj_set_style_text_font(hint, &font_sg_16, 0);
      lv_obj_set_style_text_color(hint, UIKit::C(th.muted), 0);
      return;
    }

    // Show page title header only if first block isn't already an H1
    if (blocks[0].type != WebBlockType::HEADING || blocks[0].level != 1) {
      lv_obj_t* h = lv_label_create(s_webViewBox);
      lv_label_set_text(h, title.c_str());
      lv_obj_set_width(h, 730);
      lv_obj_set_style_text_font(h, &font_sg_20, 0);
      lv_obj_set_style_text_color(h, UIKit::C(th.accent), 0);
    }

    for (const auto& blk : blocks) {
      if (blk.type == WebBlockType::DIVIDER) {
        lv_obj_t* hr = lv_obj_create(s_webViewBox);
        lv_obj_set_size(hr, 730, 2);
        uint32_t col = blk.css.hasBorder ? blk.css.border : (blk.css.hasColor ? blk.css.color : th.border);
        UIKit::styleFlatBox(hr, col, col, 0);
        lv_obj_remove_flag(hr, LV_OBJ_FLAG_SCROLLABLE);

      } else if (blk.type == WebBlockType::BUTTON) {
        lv_obj_t* btn = lv_btn_create(s_webViewBox);
        lv_obj_set_size(btn, 730, 44);
        uint32_t bg = blk.css.hasBg ? blk.css.bg : th.surface2;
        uint32_t bd = blk.css.hasBorder ? blk.css.border : (blk.css.hasBg ? bg : th.accent);
        uint32_t fg = blk.css.hasColor ? blk.css.color : (blk.css.hasBg ? 0xFFFFFF : th.text);
        UIKit::styleFlatBox(btn, bg, bd, 2);
        lv_obj_set_style_pad_hor(btn, 14, 0);
        lv_obj_t* l = lv_label_create(btn);
        lv_label_set_text(l, blk.text.c_str());
        lv_obj_set_style_text_font(l, pickFont(blk.css, &font_sm_14), 0);
        lv_obj_set_style_text_color(l, UIKit::C(fg), 0);
        lv_obj_center(l);

        if (blk.onClick.length() > 0) {
          char* jsCopy = strdup(blk.onClick.c_str());
          lv_obj_add_event_cb(btn, [](lv_event_t* e) {
            const char* code = (const char*)lv_event_get_user_data(e);
            if (code) WebEngine::runJsEvent(String(code));
          }, LV_EVENT_CLICKED, jsCopy);
          lv_obj_add_event_cb(btn, [](lv_event_t* e) { free(lv_event_get_user_data(e)); }, LV_EVENT_DELETE, jsCopy);
        }

      } else if (blk.type == WebBlockType::TEXT_INPUT) {
        lv_obj_t* ta = lv_textarea_create(s_webViewBox);
        lv_obj_set_size(ta, 730, 44);
        lv_textarea_set_one_line(ta, true);
        if (blk.href.length() > 0) lv_textarea_set_placeholder_text(ta, blk.href.c_str());
        lv_textarea_set_text(ta, blk.value.c_str());
        UIKit::styleFlatBox(ta, blk.css.hasBg ? blk.css.bg : th.bg, blk.css.hasBorder ? blk.css.border : th.border, 2);
        lv_obj_set_style_text_font(ta, &font_sg_16, 0);
        lv_obj_set_style_text_color(ta, UIKit::C(blk.css.hasColor ? blk.css.color : th.text), 0);

        char* idCopy = strdup(blk.id.c_str());
        lv_obj_add_event_cb(ta, [](lv_event_t* e) {
          lv_obj_t* tObj = (lv_obj_t*)lv_event_get_target(e);
          const char* idStr = (const char*)lv_event_get_user_data(e);
          String idKey = idStr ? String(idStr) : "";
          UIKit::attachKeyboard(tObj, [](lv_obj_t* tb) {
            const char* k = (const char*)lv_obj_get_user_data(tb);
            if (k && k[0]) WebEngine::setInputValueById(String(k), String(lv_textarea_get_text(tb)));
          });
          lv_obj_set_user_data(tObj, (void*)idStr);
          if (idKey.length()) WebEngine::setInputValueById(idKey, String(lv_textarea_get_text(tObj)));
        }, LV_EVENT_FOCUSED, idCopy);
        lv_obj_add_event_cb(ta, [](lv_event_t* e) {
          lv_obj_t* tObj = (lv_obj_t*)lv_event_get_target(e);
          const char* idStr = (const char*)lv_event_get_user_data(e);
          if (idStr && idStr[0]) WebEngine::setInputValueById(String(idStr), String(lv_textarea_get_text(tObj)));
        }, LV_EVENT_VALUE_CHANGED, idCopy);
        lv_obj_add_event_cb(ta, [](lv_event_t* e) { free(lv_event_get_user_data(e)); }, LV_EVENT_DELETE, idCopy);

      } else if (blk.type == WebBlockType::LINK && blk.href.length() > 0) {
        lv_obj_t* btn = lv_btn_create(s_webViewBox);
        lv_obj_set_width(btn, 730);
        lv_obj_set_height(btn, LV_SIZE_CONTENT);
        UIKit::styleFlatBox(btn, blk.css.hasBg ? blk.css.bg : th.bg, blk.css.hasBorder ? blk.css.border : th.accent, 2);
        lv_obj_set_style_pad_all(btn, 10, 0);
        lv_obj_t* l = lv_label_create(btn);
        String txt = "> " + blk.text;
        lv_label_set_text(l, txt.c_str());
        lv_obj_set_width(l, 706);
        lv_obj_set_style_text_font(l, pickFont(blk.css, &font_sg_16), 0);
        lv_obj_set_style_text_color(l, UIKit::C(blk.css.hasColor ? blk.css.color : th.text), 0);
        lv_obj_set_style_text_align(l, pickAlign(blk.css), 0);

        char* hrefCopy = strdup(blk.href.c_str());
        lv_obj_add_event_cb(btn, [](lv_event_t* e) {
          const char* u = (const char*)lv_event_get_user_data(e);
          if (u) WebEngine::openUrl(String(u));
        }, LV_EVENT_CLICKED, hrefCopy);
        lv_obj_add_event_cb(btn, [](lv_event_t* e) { free(lv_event_get_user_data(e)); }, LV_EVENT_DELETE, hrefCopy);

      } else if (blk.type == WebBlockType::HEADING) {
        const lv_font_t* hf = (blk.level == 1) ? &font_doto_28 : ((blk.level == 2) ? &font_sg_20 : &font_sg_16);
        lv_obj_t* l = lv_label_create(s_webViewBox);
        lv_label_set_text(l, blk.text.c_str());
        lv_obj_set_width(l, 730);
        lv_obj_set_style_text_font(l, pickFont(blk.css, hf), 0);
        lv_obj_set_style_text_color(l, UIKit::C(blk.css.hasColor ? blk.css.color : th.accent), 0);
        lv_obj_set_style_text_align(l, pickAlign(blk.css), 0);

      } else if (blk.type == WebBlockType::CODE) {
        lv_obj_t* box = lv_obj_create(s_webViewBox);
        lv_obj_set_width(box, 730);
        lv_obj_set_height(box, LV_SIZE_CONTENT);
        UIKit::styleFlatBox(box, blk.css.hasBg ? blk.css.bg : 0x0A0A0A, blk.css.hasBorder ? blk.css.border : th.border, 2);
        lv_obj_set_style_pad_all(box, 10, 0);
        lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t* l = lv_label_create(box);
        lv_label_set_text(l, blk.text.c_str());
        lv_obj_set_width(l, 706);
        lv_obj_set_style_text_font(l, &font_sm_12, 0);
        lv_obj_set_style_text_color(l, UIKit::C(blk.css.hasColor ? blk.css.color : 0x2ED573), 0);

      } else {
        // Styled CSS Card or standard Paragraph / List item
        String txt = (blk.type == WebBlockType::LIST_ITEM) ? ("· " + blk.text) : blk.text;
        if (blk.css.hasBg || blk.css.hasBorder) {
          lv_obj_t* card = lv_obj_create(s_webViewBox);
          lv_obj_set_width(card, 730);
          lv_obj_set_height(card, LV_SIZE_CONTENT);
          UIKit::styleFlatBox(card, blk.css.hasBg ? blk.css.bg : th.bg, blk.css.hasBorder ? blk.css.border : th.border, 2);
          lv_obj_set_style_pad_all(card, 10, 0);
          lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
          lv_obj_t* l = lv_label_create(card);
          lv_label_set_text(l, txt.c_str());
          lv_obj_set_width(l, 706);
          lv_obj_set_style_text_font(l, pickFont(blk.css, &font_sg_16), 0);
          lv_obj_set_style_text_color(l, UIKit::C(blk.css.hasColor ? blk.css.color : th.text), 0);
          lv_obj_set_style_text_align(l, pickAlign(blk.css), 0);
        } else {
          lv_obj_t* l = lv_label_create(s_webViewBox);
          lv_label_set_text(l, txt.c_str());
          lv_obj_set_width(l, 730);
          lv_obj_set_style_text_font(l, pickFont(blk.css, &font_sg_16), 0);
          lv_obj_set_style_text_color(l, UIKit::C(blk.css.hasColor ? blk.css.color : th.text), 0);
          lv_obj_set_style_text_align(l, pickAlign(blk.css), 0);
        }
      }
    }
  }

public:
  const char* id() const override { return "web_browser"; }

  void onCreate(lv_obj_t* parent, UIShell::SettingsTab) override {
    const auto& th = ThemeEngine::current();
    s_webUrlTa = s_webStatsLbl = s_webViewBox = nullptr;
    s_proBtn = s_proBtnLbl = s_bmRow = s_proWrap = s_proImg = s_proStatusLbl = nullptr;

    // Top Navigation Bar (52 px)
    lv_obj_t* nav = lv_obj_create(parent);
    lv_obj_set_size(nav, 800, 52);
    lv_obj_align(nav, LV_ALIGN_TOP_MID, 0, 0);
    UIKit::styleFlatBox(nav, th.bg, th.border, 0);
    lv_obj_set_style_border_side(nav, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_pad_hor(nav, 8, 0);
    lv_obj_set_style_pad_ver(nav, 0, 0);
    lv_obj_remove_flag(nav, LV_OBJ_FLAG_SCROLLABLE);

    auto makeNavBtn = [&](int x, int w, const char* txt, bool acc, lv_event_cb_t cb) -> lv_obj_t* {
      lv_obj_t* b = lv_btn_create(nav);
      lv_obj_set_pos(b, x, 7);
      lv_obj_set_size(b, w, 36);
      UIKit::styleFlatBox(b, acc ? th.accent : th.surface2, acc ? th.accent : th.border, 2);
      lv_obj_t* l = lv_label_create(b);
      lv_label_set_text(l, txt);
      lv_obj_set_style_text_font(l, &font_sm_12, 0);
      lv_obj_set_style_text_color(l, UIKit::C(acc ? 0xFFFFFF : th.text), 0);
      lv_obj_center(l);
      lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
      return b;
    };

    makeNavBtn(0, 62, "HOME", false, [](lv_event_t*) {
      UIKit::closeModalAndKeyboard();
      UIShell::navigateTo(UIShell::Page::START_TILES);
    });
    makeNavBtn(68, 42, "<", false, [](lv_event_t*) { WebEngine::goBack(); });

    s_webUrlTa = lv_textarea_create(nav);
    lv_obj_set_pos(s_webUrlTa, 116, 7);
    lv_obj_set_size(s_webUrlTa, 444, 36);
    lv_textarea_set_one_line(s_webUrlTa, true);
    lv_textarea_set_placeholder_text(s_webUrlTa, "URL, búsqueda o app://demo");
    lv_textarea_set_text(s_webUrlTa, WebEngine::g_currentUrl.c_str());
    UIKit::styleFlatBox(s_webUrlTa, th.surface, th.border, 2);
    lv_obj_set_style_text_color(s_webUrlTa, UIKit::C(th.text), 0);
    lv_obj_set_style_text_font(s_webUrlTa, &font_sm_14, 0);
    lv_obj_add_event_cb(s_webUrlTa, [](lv_event_t* e) {
      UIKit::attachKeyboard((lv_obj_t*)lv_event_get_target(e), [](lv_obj_t* ta) {
        WebEngine::openUrl(String(lv_textarea_get_text(ta)));
      });
    }, LV_EVENT_FOCUSED, nullptr);

    makeNavBtn(566, 56, "IR", true, [](lv_event_t*) {
      UIKit::closeModalAndKeyboard();
      if (s_webUrlTa) WebEngine::openUrl(String(lv_textarea_get_text(s_webUrlTa)));
    });

    // MODO PRO toggle button (Chromium Remote Streaming)
    s_proBtn = lv_btn_create(nav);
    lv_obj_set_pos(s_proBtn, 628, 7);
    lv_obj_set_size(s_proBtn, 66, 36);
    UIKit::styleFlatBox(s_proBtn, WebEngine::g_proMode ? th.accent : th.surface2, WebEngine::g_proMode ? th.accent : th.border, 2);
    s_proBtnLbl = lv_label_create(s_proBtn);
    lv_label_set_text(s_proBtnLbl, WebEngine::g_proMode ? "PRO*" : "PRO");
    lv_obj_set_style_text_font(s_proBtnLbl, &font_sm_12, 0);
    lv_obj_set_style_text_color(s_proBtnLbl, UIKit::C(WebEngine::g_proMode ? 0xFFFFFF : th.text), 0);
    lv_obj_center(s_proBtnLbl);
    lv_obj_add_event_cb(s_proBtn, [](lv_event_t*) {
      WebEngine::g_proMode = !WebEngine::g_proMode;
      if (WebEngine::g_proMode) {
        String u = s_webUrlTa ? String(lv_textarea_get_text(s_webUrlTa)) : WebEngine::g_currentUrl;
        if (u.startsWith("app://") || u.startsWith("sd://") || u.length() < 4) u = "https://es.m.wikipedia.org/wiki/ESP32";
        WebEngine::proOpenUrl(u);
      }
      WebEngine::g_proFrameDirty = true;
      WebEngine::g_dirty = true;
    }, LV_EVENT_CLICKED, nullptr);

    makeNavBtn(700, 82, "SD/CFG", false, [](lv_event_t*) { openSDFilesModal(); });

    // ---- NATIVE MODE ELEMENTS ----
    s_bmRow = lv_obj_create(parent);
    lv_obj_set_pos(s_bmRow, 0, 56);
    lv_obj_set_size(s_bmRow, 800, 38);
    lv_obj_set_style_bg_opa(s_bmRow, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_bmRow, 0, 0);
    lv_obj_set_style_pad_hor(s_bmRow, 12, 0);
    lv_obj_set_style_pad_ver(s_bmRow, 2, 0);
    lv_obj_set_flex_flow(s_bmRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(s_bmRow, 8, 0);
    lv_obj_remove_flag(s_bmRow, LV_OBJ_FLAG_SCROLLABLE);

    WebEngine::ensureMutex();
    std::vector<WebBookmark> bms;
    if (xSemaphoreTake(WebEngine::g_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
      bms = WebEngine::g_bookmarks;
      xSemaphoreGive(WebEngine::g_mutex);
    }
    for (size_t i = 0; i < bms.size() && i < 5; i++) {
      lv_obj_t* b = lv_btn_create(s_bmRow);
      lv_obj_set_size(b, 148, 32);
      UIKit::styleFlatBox(b, th.surface, th.border, 2);
      lv_obj_t* l = lv_label_create(b);
      lv_label_set_text(l, bms[i].name.c_str());
      lv_obj_set_style_text_font(l, &font_sm_12, 0);
      lv_obj_set_style_text_color(l, UIKit::C(th.text), 0);
      lv_obj_center(l);
      char* uCopy = strdup(bms[i].url.c_str());
      lv_obj_add_event_cb(b, [](lv_event_t* e) {
        const char* u = (const char*)lv_event_get_user_data(e);
        if (u) WebEngine::openUrl(String(u));
      }, LV_EVENT_CLICKED, uCopy);
      lv_obj_add_event_cb(b, [](lv_event_t* e) { free(lv_event_get_user_data(e)); }, LV_EVENT_DELETE, uCopy);
    }

    s_webStatsLbl = lv_label_create(parent);
    lv_obj_set_pos(s_webStatsLbl, 14, 98);
    lv_label_set_text(s_webStatsLbl, WebEngine::g_pageStats.c_str());
    lv_obj_set_style_text_font(s_webStatsLbl, &font_sm_12, 0);
    lv_obj_set_style_text_color(s_webStatsLbl, UIKit::C(th.muted), 0);

    s_webViewBox = lv_obj_create(parent);
    lv_obj_set_pos(s_webViewBox, 12, 118);
    lv_obj_set_size(s_webViewBox, 776, 316);
    UIKit::styleFlatBox(s_webViewBox, th.surface, th.border, 2);
    lv_obj_set_style_pad_all(s_webViewBox, 14, 0);
    lv_obj_set_flex_flow(s_webViewBox, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_webViewBox, 10, 0);

    // ---- MODO PRO VIEWPORT (800x388 Full-Width RGB565 Stream + Touch Controls) ----
    s_proWrap = lv_obj_create(parent);
    lv_obj_set_pos(s_proWrap, 0, 54);
    lv_obj_set_size(s_proWrap, 800, 390);
    UIKit::styleFlatBox(s_proWrap, 0x050505, 0x050505, 0);
    lv_obj_set_style_pad_all(s_proWrap, 0, 0);
    lv_obj_remove_flag(s_proWrap, LV_OBJ_FLAG_SCROLLABLE);

    s_proImg = lv_image_create(s_proWrap);
    lv_obj_set_pos(s_proImg, 0, 0);
    lv_obj_set_size(s_proImg, WebEngine::PRO_W, WebEngine::PRO_H);
    lv_obj_add_flag(s_proImg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_proImg, [](lv_event_t*) {
      lv_indev_t* indev = lv_indev_active();
      if (!indev) return;
      lv_point_t pt;
      lv_indev_get_point(indev, &pt);
      int rx = constrain((int)pt.x, 0, WebEngine::PRO_W - 1);
      int ry = constrain((int)pt.y - 90, 0, WebEngine::PRO_H - 1); // 36 status bar + 54 nav
      WebEngine::proClick(rx, ry);
    }, LV_EVENT_CLICKED, nullptr);

    s_proStatusLbl = lv_label_create(s_proWrap);
    lv_label_set_text(s_proStatusLbl, WebEngine::g_proStatus.c_str());
    lv_obj_set_width(s_proStatusLbl, 740);
    lv_obj_set_style_text_font(s_proStatusLbl, &font_sg_16, 0);
    lv_obj_set_style_text_color(s_proStatusLbl, UIKit::C(th.accent), 0);
    lv_obj_set_style_text_align(s_proStatusLbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(s_proStatusLbl);

    // Floating compact touch helper buttons for Modo PRO (Scroll Up/Down, Type, Reload)
    auto makeFloatBtn = [&](int rightOff, const char* txt, lv_event_cb_t cb) {
      lv_obj_t* b = lv_btn_create(s_proWrap);
      lv_obj_set_size(b, 46, 36);
      lv_obj_align(b, LV_ALIGN_BOTTOM_RIGHT, rightOff, -10);
      UIKit::styleFlatBox(b, 0x161616, th.accent, 2);
      lv_obj_t* l = lv_label_create(b);
      lv_label_set_text(l, txt);
      lv_obj_set_style_text_font(l, &font_sm_12, 0);
      lv_obj_set_style_text_color(l, UIKit::C(0xFFFFFF), 0);
      lv_obj_center(l);
      lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
    };
    makeFloatBtn(-158, "UP", [](lv_event_t*) { WebEngine::proScroll(-220); });
    makeFloatBtn(-108, "DN", [](lv_event_t*) { WebEngine::proScroll(220); });
    makeFloatBtn(-58,  "KB", [](lv_event_t*) {
      const auto& t2 = ThemeEngine::current();
      lv_obj_t* ov = UIKit::createModalContainer(250, true);
      lv_obj_set_style_pad_all(ov, 18, 0);
      lv_obj_t* tit = lv_label_create(ov);
      lv_label_set_text(tit, "ENVIAR TEXTO + ENTER A CHROMIUM (MODO PRO)");
      lv_obj_set_style_text_font(tit, &font_sm_14, 0);
      lv_obj_set_style_text_color(tit, UIKit::C(t2.accent), 0);
      lv_obj_t* ta = lv_textarea_create(ov);
      lv_obj_set_size(ta, 740, 44);
      lv_obj_set_pos(ta, 0, 38);
      lv_textarea_set_one_line(ta, true);
      UIKit::styleFlatBox(ta, t2.bg, t2.accent, 2);
      lv_obj_set_style_text_color(ta, UIKit::C(t2.text), 0);
      lv_obj_set_style_text_font(ta, &font_sm_14, 0);
      UIKit::attachKeyboard(ta, [](lv_obj_t* tObj) {
        String txt = lv_textarea_get_text(tObj);
        UIKit::closeModalAndKeyboard();
        if (txt.length() > 0) WebEngine::proTypeText(txt);
      });
    });
    makeFloatBtn(-8, "RF", [](lv_event_t*) { WebEngine::proReload(); });

    if (WebEngine::g_blocks.empty() && !WebEngine::g_loading && !WebEngine::g_proMode) {
      WebEngine::openUrl("app://demo");
    } else {
      refreshViewport(false);
    }
  }

  void onTick() override {
    if (WebEngine::g_pendingToast.length() > 0) {
      String msg = WebEngine::g_pendingToast;
      WebEngine::g_pendingToast = "";
      UIKit::showToast(msg.c_str());
    }
    if (WebEngine::g_pendingNavUrl.length() > 0) {
      String u = WebEngine::g_pendingNavUrl;
      WebEngine::g_pendingNavUrl = "";
      WebEngine::openUrl(u);
    }
    if (WebEngine::g_proFrameDirty) {
      WebEngine::g_proFrameDirty = false;
      syncModeVisibility();
      refreshProViewport();
    }
    if (WebEngine::g_dirty) {
      WebEngine::g_dirty = false;
      bool hasNewScript = (WebEngine::g_pageScript.length() > 0);
      refreshViewport(hasNewScript);
      if (hasNewScript) WebEngine::g_pageScript = ""; // Execute once per loaded page
    } else if (WebEngine::g_loading && s_webStatsLbl && !WebEngine::g_proMode) {
      lv_label_set_text(s_webStatsLbl, "Cargando HTML + CSS + Micro-JS...");
    }
  }

  void onDestroy() override {
    s_webUrlTa = s_webStatsLbl = s_webViewBox = nullptr;
    s_proBtn = s_proBtnLbl = s_bmRow = s_proWrap = s_proImg = s_proStatusLbl = nullptr;
  }
};

static BrowserApp s_browserApp;
IApp* getBrowserApp() { return &s_browserApp; }
