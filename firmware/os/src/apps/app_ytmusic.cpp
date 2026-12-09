#include "../ui/app_interface.h"
#include "../ui/ui_kit.h"
#include "../ui/qrcodegen.h"
#include "../fonts/fonts.h"
#include "../core/os_config.h"
#include "../core/theme_engine.h"
#include "../services/net_services.h"
#include "../services/ytm_bridge.h"

// ============================================================================
// APP MODULE 6: YOUTUBE MUSIC HUB — QR PHONE PAIRING + BLE HID MEDIA REMOTE
// ============================================================================

static lv_obj_t* s_ytmTitleLbl = nullptr;
static lv_obj_t* s_ytmArtistLbl = nullptr;
static lv_obj_t* s_ytmStatusLbl = nullptr;
static lv_obj_t* s_ytmPlayBtnLbl = nullptr;
static lv_obj_t* s_ytmBar = nullptr;
static uint16_t* s_qrBuf = nullptr;

static constexpr int QR_CANVAS_SZ = 176;

static lv_image_dsc_t s_qrImgDsc = {};

static lv_obj_t* createQrWidget(lv_obj_t* parent, const char* text) {
  static uint8_t qrData[qrcodegen_BUFFER_LEN_FOR_VERSION(6)];
  static uint8_t tmpBuf[qrcodegen_BUFFER_LEN_FOR_VERSION(6)];

  bool ok = qrcodegen_encodeText(text, tmpBuf, qrData, qrcodegen_Ecc_LOW,
                                 qrcodegen_VERSION_MIN, 6, qrcodegen_Mask_AUTO, true);
  if (!ok) return nullptr;

  int qrSz = qrcodegen_getSize(qrData);
  if (!s_qrBuf) {
    s_qrBuf = (uint16_t*)heap_caps_malloc(QR_CANVAS_SZ * QR_CANVAS_SZ * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
  }
  if (!s_qrBuf) return nullptr;

  // Fill pure white quiet zone
  for (int i = 0; i < QR_CANVAS_SZ * QR_CANVAS_SZ; i++) s_qrBuf[i] = 0xFFFF;

  int scale = (QR_CANVAS_SZ - 16) / qrSz;
  if (scale < 2) scale = 2;
  int pad = (QR_CANVAS_SZ - qrSz * scale) / 2;

  for (int y = 0; y < qrSz; y++) {
    for (int x = 0; x < qrSz; x++) {
      if (qrcodegen_getModule(qrData, x, y)) {
        for (int dy = 0; dy < scale; dy++) {
          int py = pad + y * scale + dy;
          if (py < 0 || py >= QR_CANVAS_SZ) continue;
          for (int dx = 0; dx < scale; dx++) {
            int px = pad + x * scale + dx;
            if (px >= 0 && px < QR_CANVAS_SZ) {
              s_qrBuf[py * QR_CANVAS_SZ + px] = 0x0000;
            }
          }
        }
      }
    }
  }

  s_qrImgDsc.header.magic  = LV_IMAGE_HEADER_MAGIC;
  s_qrImgDsc.header.cf     = LV_COLOR_FORMAT_RGB565;
  s_qrImgDsc.header.flags  = 0;
  s_qrImgDsc.header.w      = QR_CANVAS_SZ;
  s_qrImgDsc.header.h      = QR_CANVAS_SZ;
  s_qrImgDsc.header.stride = QR_CANVAS_SZ * sizeof(uint16_t);
  s_qrImgDsc.data_size     = QR_CANVAS_SZ * QR_CANVAS_SZ * sizeof(uint16_t);
  s_qrImgDsc.data          = (const uint8_t*)s_qrBuf;

  lv_obj_t* img = lv_image_create(parent);
  lv_image_set_src(img, &s_qrImgDsc);
  return img;
}

static void syncYtmWidgets() {
  if (s_ytmTitleLbl)   UIKit::setLabelIfChanged(s_ytmTitleLbl, NetServices::g_ytm.title.c_str());
  if (s_ytmArtistLbl) {
    char sub[112];
    snprintf(sub, sizeof(sub), "%s · %s", NetServices::g_ytm.artist.c_str(), NetServices::g_ytm.album.c_str());
    UIKit::setLabelIfChanged(s_ytmArtistLbl, sub);
  }
  if (s_ytmStatusLbl) {
    const char* st;
    if (YtmBridge::g_hidPhoneConnected) {
      st = "BLE HID CONECTADO · CONTROL DIRECTO EN TELÉFONO";
    } else if (YtmBridge::g_phoneWebPaired) {
      st = "QR EMPAREJADO · VINCULA 'MetroSlashOS-S3' EN BT PARA CONTROL";
    } else if (WiFi.status() == WL_CONNECTED) {
      st = "ESCANEA EL QR O VINCULA BT 'MetroSlashOS-S3'";
    } else {
      st = "VINCULA BT 'MetroSlashOS-S3' EN TU TELÉFONO (O CONECTA WI-FI)";
    }
    UIKit::setLabelIfChanged(s_ytmStatusLbl, st);
  }
  if (s_ytmPlayBtnLbl) UIKit::setLabelIfChanged(s_ytmPlayBtnLbl, NetServices::g_ytm.playing ? "PAUSA" : "PLAY");
  if (s_ytmBar)        lv_bar_set_value(s_ytmBar, NetServices::g_ytm.progressPct, LV_ANIM_OFF);
}

class YTMusicApp : public IApp {
  uint32_t m_lastProgMs = 0;

public:
  const char* id() const override { return "youtube_music"; }

  void onCreate(lv_obj_t* parent, UIShell::SettingsTab) override {
    const auto& th = ThemeEngine::current();
    s_ytmTitleLbl = s_ytmArtistLbl = s_ytmStatusLbl = s_ytmPlayBtnLbl = s_ytmBar = nullptr;

    lv_obj_t* top = UIKit::createAppHeader(parent, "YOUTUBE MUSIC", [](lv_event_t*) {
      UIShell::navigateTo(UIShell::Page::START_TILES);
    });

    lv_obj_t* hidBadge = lv_obj_create(top);
    lv_obj_set_size(hidBadge, 188, 32);
    lv_obj_align(hidBadge, LV_ALIGN_RIGHT_MID, 0, 0);
    UIKit::styleFlatBox(hidBadge, YtmBridge::g_hidPhoneConnected ? th.accent : th.surface2,
                        YtmBridge::g_hidPhoneConnected ? th.accent : th.border, 2);
    lv_obj_remove_flag(hidBadge, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t* hl = lv_label_create(hidBadge);
    lv_label_set_text(hl, YtmBridge::g_hidPhoneConnected ? "TELÉFONO BT OK" : "BLE HID LISTO");
    lv_obj_set_style_text_font(hl, &font_sm_12, 0);
    lv_obj_set_style_text_color(hl, UIKit::C(YtmBridge::g_hidPhoneConnected ? 0xFFFFFF : th.accent), 0);
    lv_obj_center(hl);

    // ---- LEFT CARD: LIVE SCANNABLE QR CODE FOR PHONE PAIRING ----
    lv_obj_t* qrCard = lv_obj_create(parent);
    lv_obj_set_pos(qrCard, 20, 68);
    lv_obj_set_size(qrCard, 232, 260);
    UIKit::styleFlatBox(qrCard, th.surface, th.border, 2);
    lv_obj_set_style_pad_all(qrCard, 12, 0);
    lv_obj_remove_flag(qrCard, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* qrTitle = lv_label_create(qrCard);
    lv_label_set_text(qrTitle, "EMPAREJAR TELÉFONO (QR)");
    lv_obj_set_style_text_font(qrTitle, &font_sm_12, 0);
    lv_obj_set_style_text_color(qrTitle, UIKit::C(th.accent), 0);
    lv_obj_align(qrTitle, LV_ALIGN_TOP_MID, 0, 0);

    String qrUrl = YtmBridge::getPairingUrl();
    lv_obj_t* qrCanvas = createQrWidget(qrCard, qrUrl.c_str());
    if (qrCanvas) {
      lv_obj_align(qrCanvas, LV_ALIGN_CENTER, 0, 0);
    }

    lv_obj_t* qrSub = lv_label_create(qrCard);
    lv_label_set_text(qrSub, WiFi.status() == WL_CONNECTED ? qrUrl.c_str() : "Conecta Wi-Fi para QR HTTP");
    lv_obj_set_width(qrSub, 206);
    lv_label_set_long_mode(qrSub, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(qrSub, &font_sm_12, 0);
    lv_obj_set_style_text_color(qrSub, UIKit::C(th.muted), 0);
    lv_obj_align(qrSub, LV_ALIGN_BOTTOM_MID, 0, 0);

    // ---- RIGHT CARD: TRACK INFO + PLAYBACK & VOLUME REMOTE ----
    lv_obj_t* infoBox = lv_obj_create(parent);
    lv_obj_set_pos(infoBox, 266, 68);
    lv_obj_set_size(infoBox, 514, 260);
    UIKit::styleFlatBox(infoBox, th.surface, th.border, 2);
    lv_obj_set_style_pad_all(infoBox, 16, 0);
    lv_obj_remove_flag(infoBox, LV_OBJ_FLAG_SCROLLABLE);

    s_ytmStatusLbl = lv_label_create(infoBox);
    lv_obj_set_width(s_ytmStatusLbl, 480);
    lv_label_set_long_mode(s_ytmStatusLbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(s_ytmStatusLbl, &font_sm_12, 0);
    lv_obj_set_style_text_color(s_ytmStatusLbl, UIKit::C(th.accent), 0);

    s_ytmTitleLbl = lv_label_create(infoBox);
    lv_obj_set_width(s_ytmTitleLbl, 480);
    lv_label_set_long_mode(s_ytmTitleLbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(s_ytmTitleLbl, &font_sg_20, 0);
    lv_obj_set_style_text_color(s_ytmTitleLbl, UIKit::C(th.text), 0);
    lv_obj_align(s_ytmTitleLbl, LV_ALIGN_TOP_LEFT, 0, 24);

    s_ytmArtistLbl = lv_label_create(infoBox);
    lv_obj_set_width(s_ytmArtistLbl, 480);
    lv_label_set_long_mode(s_ytmArtistLbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(s_ytmArtistLbl, &font_sm_14, 0);
    lv_obj_set_style_text_color(s_ytmArtistLbl, UIKit::C(th.muted), 0);
    lv_obj_align(s_ytmArtistLbl, LV_ALIGN_TOP_LEFT, 0, 52);

    s_ytmBar = lv_bar_create(infoBox);
    lv_obj_set_size(s_ytmBar, 480, 8);
    lv_obj_align(s_ytmBar, LV_ALIGN_TOP_LEFT, 0, 82);
    lv_obj_set_style_bg_color(s_ytmBar, UIKit::C(th.bg), LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_ytmBar, UIKit::C(th.accent), LV_PART_INDICATOR);
    lv_obj_set_style_radius(s_ytmBar, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(s_ytmBar, 0, LV_PART_INDICATOR);

    auto makeCtrl = [&](int x, int y, int w, int h, const char* txt, bool primary, lv_obj_t** outLbl, lv_event_cb_t cb) {
      lv_obj_t* b = lv_btn_create(infoBox);
      lv_obj_set_pos(b, x, y);
      lv_obj_set_size(b, w, h);
      UIKit::styleFlatBox(b, primary ? th.accent : th.surface2, primary ? th.accent : th.border, 2);
      lv_obj_t* l = lv_label_create(b);
      lv_label_set_text(l, txt);
      lv_obj_set_style_text_font(l, &font_sm_14, 0);
      lv_obj_set_style_text_color(l, UIKit::C(primary ? 0xFFFFFF : th.text), 0);
      lv_obj_center(l);
      if (outLbl) *outLbl = l;
      lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
    };

    // Row 1: Transport controls (BLE HID + HTTP Companion!)
    makeCtrl(0,   104, 132, 54, "|< ANT", false, nullptr, [](lv_event_t*) {
      NetServices::g_ytm.progressPct = 5;
      YtmBridge::sendMediaKey(YtmBridge::MEDIA_PREV_TRACK, "prev");
      NetServices::sendYtmCommand("/prev");
      syncYtmWidgets();
    });
    makeCtrl(144, 104, 192, 54, "PLAY", true, &s_ytmPlayBtnLbl, [](lv_event_t*) {
      NetServices::g_ytm.playing = !NetServices::g_ytm.playing;
      YtmBridge::sendMediaKey(YtmBridge::MEDIA_PLAY_PAUSE, NetServices::g_ytm.playing ? "play" : "pause");
      NetServices::sendYtmCommand(NetServices::g_ytm.playing ? "/play" : "/pause");
      syncYtmWidgets();
    });
    makeCtrl(348, 104, 132, 54, "SIG >|", false, nullptr, [](lv_event_t*) {
      NetServices::g_ytm.progressPct = 5;
      YtmBridge::sendMediaKey(YtmBridge::MEDIA_NEXT_TRACK, "next");
      NetServices::sendYtmCommand("/next");
      syncYtmWidgets();
    });

    // Row 2: Direct Phone Volume Controls (BLE HID Consumer Control!)
    makeCtrl(0,   170, 152, 46, "VOL -", false, nullptr, [](lv_event_t*) {
      YtmBridge::sendMediaKey(YtmBridge::MEDIA_VOL_DOWN, "voldown");
    });
    makeCtrl(164, 170, 152, 46, "SILENCIO", false, nullptr, [](lv_event_t*) {
      YtmBridge::sendMediaKey(YtmBridge::MEDIA_MUTE, "mute");
    });
    makeCtrl(328, 170, 152, 46, "VOL +", false, nullptr, [](lv_event_t*) {
      YtmBridge::sendMediaKey(YtmBridge::MEDIA_VOL_UP, "volup");
    });

    // ---- BOTTOM GUIDE STRIP ----
    lv_obj_t* guide = lv_obj_create(parent);
    lv_obj_set_pos(guide, 20, 340);
    lv_obj_set_size(guide, 760, 88);
    UIKit::styleFlatBox(guide, th.surface, th.border, 2);
    lv_obj_set_style_pad_all(guide, 12, 0);
    lv_obj_remove_flag(guide, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* gl = lv_label_create(guide);
    lv_label_set_text(gl,
      "COMO CONTROLAR YOUTUBE MUSIC EN TU TELÉFONO:\n"
      "1) En tu teléfono abre Bluetooth y vincula 'MetroSlashOS-S3' (control directo de Play, Pausa, Siguiente y Volumen).\n"
      "2) Escanea el código QR para abrir el Puente Web en tu teléfono, lanzar YouTube Music y enviar título/artista.");
    lv_obj_set_width(gl, 734);
    lv_obj_set_style_text_font(gl, &font_sm_12, 0);
    lv_obj_set_style_text_color(gl, UIKit::C(th.muted), 0);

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
      NetServices::g_ytm.progressPct = (NetServices::g_ytm.progressPct + 1) % 100;
      if (s_ytmBar) lv_bar_set_value(s_ytmBar, NetServices::g_ytm.progressPct, LV_ANIM_OFF);
    }
  }

  void onDestroy() override {
    s_ytmTitleLbl = s_ytmArtistLbl = s_ytmStatusLbl = s_ytmPlayBtnLbl = s_ytmBar = nullptr;
  }
};

static YTMusicApp s_ytmApp;
IApp* getYTMusicApp() { return &s_ytmApp; }
