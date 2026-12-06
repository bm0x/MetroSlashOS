#include "../ui/app_interface.h"
#include "../ui/ui_kit.h"
#include "../fonts/fonts.h"
#include "../core/os_config.h"
#include "../core/theme_engine.h"
#include "../services/net_services.h"
#include "../services/ota_updater.h"
#include <Waveshare7HAL.h>
#include "esp_ota_ops.h"
#include "esp_partition.h"

extern volatile uint32_t g_osCurrentFps;

// ============================================================================
// APP MODULE 2: METRO SETTINGS (Wi-Fi, Bluetooth 5.0 LE, Themes, Apps, Sistema)
// Includes unified Power Controls: REINICIAR · APAGAR · RECOVERY
// ============================================================================

static String s_pendingWifiSsid = "";

static void openWifiPasswordModal(const String& ssid) {
  s_pendingWifiSsid = ssid;
  const auto& th = ThemeEngine::current();

  lv_obj_t* overlay = UIKit::createModalContainer(208, true);
  lv_obj_t* card = lv_obj_create(overlay);
  lv_obj_set_size(card, 772, 184);
  lv_obj_center(card);
  UIKit::styleFlatBox(card, th.surface, th.accent, 2);
  lv_obj_set_style_pad_all(card, 14, 0);
  lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* title = lv_label_create(card);
  String t = "CONECTAR WI-FI: " + ssid;
  lv_label_set_text(title, t.c_str());
  lv_obj_set_style_text_font(title, &font_sg_20, 0);
  lv_obj_set_style_text_color(title, UIKit::C(th.text), 0);

  lv_obj_t* sub = lv_label_create(card);
  lv_label_set_text(sub, "USA LA FILA SUPERIOR 1-0 PARA NÚMEROS · PULSA OK O CONECTAR");
  lv_obj_set_style_text_font(sub, &font_sm_12, 0);
  lv_obj_set_style_text_color(sub, UIKit::C(th.muted), 0);
  lv_obj_align(sub, LV_ALIGN_TOP_LEFT, 0, 26);

  lv_obj_t* ta = lv_textarea_create(card);
  lv_obj_set_size(ta, 740, 44);
  lv_obj_align(ta, LV_ALIGN_TOP_LEFT, 0, 50);
  lv_textarea_set_one_line(ta, true);
  lv_textarea_set_password_mode(ta, false);
  lv_textarea_set_placeholder_text(ta, "Escribe la contraseña Wi-Fi...");
  UIKit::styleFlatBox(ta, th.bg, th.accent, 2);
  lv_obj_set_style_text_color(ta, UIKit::C(th.text), 0);
  lv_obj_set_style_text_font(ta, &font_sg_20, 0);

  lv_obj_t* btnCancel = lv_btn_create(card);
  lv_obj_set_size(btnCancel, 160, 40);
  lv_obj_align(btnCancel, LV_ALIGN_BOTTOM_LEFT, 0, 0);
  UIKit::styleFlatBox(btnCancel, th.surface2, th.border, 2);
  lv_obj_t* lc = lv_label_create(btnCancel);
  lv_label_set_text(lc, "CANCELAR");
  lv_obj_set_style_text_font(lc, &font_sm_14, 0);
  lv_obj_set_style_text_color(lc, UIKit::C(th.text), 0);
  lv_obj_center(lc);
  lv_obj_add_event_cb(btnCancel, [](lv_event_t*) { UIKit::closeModalAndKeyboard(); }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t* btnClear = lv_btn_create(card);
  lv_obj_set_size(btnClear, 140, 40);
  lv_obj_align(btnClear, LV_ALIGN_BOTTOM_LEFT, 174, 0);
  UIKit::styleFlatBox(btnClear, th.surface2, th.border, 2);
  lv_obj_t* lcl = lv_label_create(btnClear);
  lv_label_set_text(lcl, "LIMPIAR");
  lv_obj_set_style_text_font(lcl, &font_sm_14, 0);
  lv_obj_set_style_text_color(lcl, UIKit::C(th.muted), 0);
  lv_obj_center(lcl);
  lv_obj_add_event_cb(btnClear, [](lv_event_t* e) {
    lv_obj_t* input = (lv_obj_t*)lv_event_get_user_data(e);
    if (input) lv_textarea_set_text(input, "");
  }, LV_EVENT_CLICKED, ta);

  lv_obj_t* btnConn = lv_btn_create(card);
  lv_obj_set_size(btnConn, 200, 40);
  lv_obj_align(btnConn, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
  UIKit::styleFlatBox(btnConn, th.accent, th.accent, 2);
  lv_obj_t* lo = lv_label_create(btnConn);
  lv_label_set_text(lo, "CONECTAR ->");
  lv_obj_set_style_text_font(lo, &font_sm_14, 0);
  lv_obj_set_style_text_color(lo, UIKit::C(0xFFFFFF), 0);
  lv_obj_center(lo);

  auto submitWifi = [](lv_obj_t* input) {
    if (!input) return;
    NetServices::connectWifi(s_pendingWifiSsid, String(lv_textarea_get_text(input)));
    UIKit::closeModalAndKeyboard();
  };
  lv_obj_add_event_cb(btnConn, [](lv_event_t* e) {
    lv_obj_t* input = (lv_obj_t*)lv_event_get_user_data(e);
    if (!input) return;
    NetServices::connectWifi(s_pendingWifiSsid, String(lv_textarea_get_text(input)));
    UIKit::closeModalAndKeyboard();
  }, LV_EVENT_CLICKED, ta);
  UIKit::attachKeyboard(ta, submitWifi);
}

class SettingsApp : public IApp {
  UIShell::SettingsTab m_tab = UIShell::SettingsTab::WIFI;
  lv_obj_t* m_wifiListBox = nullptr;
  lv_obj_t* m_wifiStatusLbl = nullptr;
  lv_obj_t* m_bleListBox = nullptr;
  lv_obj_t* m_bleStatusLbl = nullptr;
  lv_obj_t* m_otaStatusLbl = nullptr;
  uint32_t  m_deferredScanAt = 0;
  bool      m_needWifiAutoScan = false;
  bool      m_needBleAutoScan = false;

  void refreshWifiList() {
    if (!m_wifiListBox || m_tab != UIShell::SettingsTab::WIFI) return;
    const auto& th = ThemeEngine::current();
    lv_obj_clean(m_wifiListBox);

    if (m_wifiStatusLbl) {
      String st = NetServices::g_wifiScanning ? "Escaneando redes 2.4 GHz..." : NetServices::g_wifiStatusText;
      lv_label_set_text(m_wifiStatusLbl, st.c_str());
    }

    std::vector<WifiNetInfo> copy;
    if (xSemaphoreTake(NetServices::g_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
      copy = NetServices::g_wifiList;
      xSemaphoreGive(NetServices::g_mutex);
    }

    if (copy.empty()) {
      lv_obj_t* empty = lv_label_create(m_wifiListBox);
      lv_label_set_text(empty, NetServices::g_wifiScanning ? "Buscando redes cercanas..." : "Pulsa 'ESCANEAR REDES' para buscar Wi-Fi.");
      lv_obj_set_style_text_font(empty, &font_sg_16, 0);
      lv_obj_set_style_text_color(empty, UIKit::C(th.muted), 0);
      return;
    }

    for (const auto& net : copy) {
      bool isConn = (WiFi.status() == WL_CONNECTED && WiFi.SSID() == net.ssid);
      lv_obj_t* row = lv_btn_create(m_wifiListBox);
      lv_obj_set_size(row, 530, 56);
      UIKit::styleFlatBox(row, isConn ? th.surface2 : th.surface, isConn ? th.accent : th.border, 2);
      lv_obj_set_style_pad_hor(row, 14, 0);
      lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

      lv_obj_t* ln = lv_label_create(row);
      lv_label_set_text(ln, net.ssid.c_str());
      lv_obj_set_style_text_font(ln, &font_sg_16, 0);
      lv_obj_set_style_text_color(ln, UIKit::C(th.text), 0);
      lv_obj_align(ln, LV_ALIGN_LEFT_MID, 0, -8);

      char meta[64];
      snprintf(meta, sizeof(meta), "%d dBm  ·  %s%s", (int)net.rssi,
               net.secured ? "SEGURA" : "ABIERTA", isConn ? "  ·  CONECTADA" : "");
      lv_obj_t* lm = lv_label_create(row);
      lv_label_set_text(lm, meta);
      lv_obj_set_style_text_font(lm, &font_sm_12, 0);
      lv_obj_set_style_text_color(lm, UIKit::C(isConn ? th.accent : th.muted), 0);
      lv_obj_align(lm, LV_ALIGN_LEFT_MID, 0, 12);

      char* ssidDup = strdup(net.ssid.c_str());
      lv_obj_add_event_cb(row, [](lv_event_t* e) {
        const char* s = (const char*)lv_event_get_user_data(e);
        if (s) openWifiPasswordModal(String(s));
      }, LV_EVENT_CLICKED, ssidDup);
      lv_obj_add_event_cb(row, [](lv_event_t* e) { free(lv_event_get_user_data(e)); }, LV_EVENT_DELETE, ssidDup);
    }
  }

  void refreshBleList() {
    if (!m_bleListBox || m_tab != UIShell::SettingsTab::BLUETOOTH) return;
    const auto& th = ThemeEngine::current();
    lv_obj_clean(m_bleListBox);

    if (m_bleStatusLbl) {
      if (!g_cfg.bleEnabled) lv_label_set_text(m_bleStatusLbl, "Bluetooth 5.0 LE desactivado");
      else if (NetServices::g_bleConnecting) lv_label_set_text(m_bleStatusLbl, "Conectando y leyendo nombre GAP...");
      else if (NetServices::g_bleScanning) {
        char buf[96];
        snprintf(buf, sizeof(buf), "ESCANEANDO EN VIVO · %u disp. (resolviendo nombres...)", (unsigned)NetServices::g_bleList.size());
        lv_label_set_text(m_bleStatusLbl, buf);
      } else if (NetServices::g_bleConnected) {
        String st = "CONECTADO A: " + NetServices::g_bleConnectedName;
        lv_label_set_text(m_bleStatusLbl, st.c_str());
      } else if (NetServices::g_bleStatusNote.length() > 0) {
        lv_label_set_text(m_bleStatusLbl, NetServices::g_bleStatusNote.c_str());
      } else {
        char buf[80];
        snprintf(buf, sizeof(buf), "BLE 5.0 ACTIVO · %u dispositivos encontrados", (unsigned)NetServices::g_bleList.size());
        lv_label_set_text(m_bleStatusLbl, buf);
      }
    }

    std::vector<BleDevInfo> copy;
    if (xSemaphoreTake(NetServices::g_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
      copy = NetServices::g_bleList;
      xSemaphoreGive(NetServices::g_mutex);
    }

    if (copy.empty()) {
      lv_obj_t* empty = lv_label_create(m_bleListBox);
      lv_label_set_text(empty, NetServices::g_bleScanning ? "Buscando dispositivos y nombres BLE..." : "Pulsa 'ESCANEAR BLE' para detectar dispositivos.");
      lv_obj_set_style_text_font(empty, &font_sg_16, 0);
      lv_obj_set_style_text_color(empty, UIKit::C(th.muted), 0);
      return;
    }

    for (const auto& d : copy) {
      bool isConn = (NetServices::g_bleConnected && NetServices::g_bleConnectedMac == d.mac);
      lv_obj_t* row = lv_btn_create(m_bleListBox);
      lv_obj_set_size(row, 534, 58);
      UIKit::styleFlatBox(row, isConn ? th.surface2 : th.surface, isConn ? th.accent : th.border, 2);
      lv_obj_set_style_pad_hor(row, 14, 0);
      lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

      lv_obj_t* ln = lv_label_create(row);
      lv_label_set_text(ln, d.name.c_str());
      lv_obj_set_width(ln, 380);
      lv_label_set_long_mode(ln, LV_LABEL_LONG_DOT);
      lv_obj_set_style_text_font(ln, &font_sg_16, 0);
      lv_obj_set_style_text_color(ln, UIKit::C(d.hasRealName || isConn ? th.text : th.muted), 0);
      lv_obj_align(ln, LV_ALIGN_LEFT_MID, 0, -9);

      char meta[96];
      if (d.vendor.length() > 0 && d.hasRealName)
        snprintf(meta, sizeof(meta), "%s  ·  %s  ·  %d dBm", d.vendor.c_str(), d.mac.c_str(), d.rssi);
      else
        snprintf(meta, sizeof(meta), "%s  ·  %d dBm", d.mac.c_str(), d.rssi);
      lv_obj_t* lm = lv_label_create(row);
      lv_label_set_text(lm, meta);
      lv_obj_set_style_text_font(lm, &font_sm_12, 0);
      lv_obj_set_style_text_color(lm, UIKit::C(isConn ? th.accent : th.muted), 0);
      lv_obj_align(lm, LV_ALIGN_LEFT_MID, 0, 12);

      lv_obj_t* badge = lv_label_create(row);
      lv_label_set_text(badge, isConn ? "CONECTADO" : "CONECTAR >");
      lv_obj_set_style_text_font(badge, &font_sm_12, 0);
      lv_obj_set_style_text_color(badge, UIKit::C(isConn ? th.accent2 : th.accent), 0);
      lv_obj_align(badge, LV_ALIGN_RIGHT_MID, 0, 0);

      char* macDup = strdup(d.mac.c_str());
      lv_obj_add_event_cb(row, [](lv_event_t* e) {
        const char* m = (const char*)lv_event_get_user_data(e);
        if (m) NetServices::connectBleDevice(String(m));
      }, LV_EVENT_CLICKED, macDup);
      lv_obj_add_event_cb(row, [](lv_event_t* e) { free(lv_event_get_user_data(e)); }, LV_EVENT_DELETE, macDup);
    }
  }

  void buildPane(lv_obj_t* pane) {
    const auto& th = ThemeEngine::current();
    m_wifiListBox = m_wifiStatusLbl = m_bleListBox = m_bleStatusLbl = m_otaStatusLbl = nullptr;

    if (m_tab == UIShell::SettingsTab::WIFI) {
      lv_obj_t* h = lv_label_create(pane);
      lv_label_set_text(h, "WI-FI Y RED");
      lv_obj_set_style_text_font(h, &font_doto_28, 0);
      lv_obj_set_style_text_color(h, UIKit::C(th.text), 0);

      m_wifiStatusLbl = lv_label_create(pane);
      lv_label_set_text(m_wifiStatusLbl, NetServices::g_wifiStatusText.c_str());
      lv_obj_set_style_text_font(m_wifiStatusLbl, &font_sm_12, 0);
      lv_obj_set_style_text_color(m_wifiStatusLbl, UIKit::C(th.accent), 0);

      lv_obj_t* row = lv_obj_create(pane);
      lv_obj_set_size(row, 540, 44);
      lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
      lv_obj_set_style_border_width(row, 0, 0);
      lv_obj_set_style_pad_all(row, 0, 0);
      lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
      lv_obj_set_style_pad_column(row, 12, 0);
      lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

      lv_obj_t* sw = lv_switch_create(row);
      if (NetServices::g_wifiEnabled) lv_obj_add_state(sw, LV_STATE_CHECKED);
      lv_obj_set_style_bg_color(sw, UIKit::C(th.accent), LV_PART_INDICATOR | LV_STATE_CHECKED);
      lv_obj_add_event_cb(sw, [](lv_event_t* e) {
        NetServices::setWifiEnabled(lv_obj_has_state((lv_obj_t*)lv_event_get_target(e), LV_STATE_CHECKED));
        NetServices::g_wifiListDirty = true;
      }, LV_EVENT_VALUE_CHANGED, nullptr);

      lv_obj_t* scanBtn = lv_btn_create(row);
      lv_obj_set_size(scanBtn, 190, 38);
      UIKit::styleFlatBox(scanBtn, th.accent, th.accent, 2);
      lv_obj_t* sl = lv_label_create(scanBtn);
      lv_label_set_text(sl, "ESCANEAR REDES");
      lv_obj_set_style_text_font(sl, &font_sm_12, 0);
      lv_obj_set_style_text_color(sl, UIKit::C(0xFFFFFF), 0);
      lv_obj_center(sl);
      lv_obj_add_event_cb(scanBtn, [](lv_event_t*) {
        NetServices::startWifiScan();
        NetServices::g_wifiListDirty = true;
      }, LV_EVENT_CLICKED, nullptr);

      m_wifiListBox = lv_obj_create(pane);
      lv_obj_set_size(m_wifiListBox, 548, 290);
      lv_obj_set_style_bg_opa(m_wifiListBox, LV_OPA_TRANSP, 0);
      lv_obj_set_style_border_width(m_wifiListBox, 0, 0);
      lv_obj_set_style_pad_all(m_wifiListBox, 0, 0);
      lv_obj_set_flex_flow(m_wifiListBox, LV_FLEX_FLOW_COLUMN);
      lv_obj_set_style_pad_row(m_wifiListBox, 8, 0);

      if (NetServices::g_wifiList.empty() && NetServices::g_wifiEnabled) {
        m_needWifiAutoScan = true;
        m_deferredScanAt = millis() + 180;
      }
      refreshWifiList();

    } else if (m_tab == UIShell::SettingsTab::BLUETOOTH) {
      lv_obj_t* h = lv_label_create(pane);
      lv_label_set_text(h, "BLUETOOTH 5.0 LE");
      lv_obj_set_style_text_font(h, &font_doto_28, 0);
      lv_obj_set_style_text_color(h, UIKit::C(th.text), 0);

      m_bleStatusLbl = lv_label_create(pane);
      lv_label_set_text(m_bleStatusLbl, g_cfg.bleEnabled ? "BLE 5.0 activo" : "Desactivado");
      lv_obj_set_style_text_font(m_bleStatusLbl, &font_sm_12, 0);
      lv_obj_set_style_text_color(m_bleStatusLbl, UIKit::C(th.accent), 0);

      lv_obj_t* note = lv_obj_create(pane);
      lv_obj_set_size(note, 544, 54);
      UIKit::styleFlatBox(note, th.surface2, th.accent, 2);
      lv_obj_set_style_pad_all(note, 8, 0);
      lv_obj_remove_flag(note, LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_t* nl = lv_label_create(note);
      lv_label_set_text(nl, "HARDWARE ESP32-S3: Soporta BLE 5.0 (ratones, teclados, sensores). No incluye BT Classic A2DP para bocinas de audio.");
      lv_obj_set_width(nl, 524);
      lv_obj_set_style_text_font(nl, &font_sm_12, 0);
      lv_obj_set_style_text_color(nl, UIKit::C(th.muted), 0);

      lv_obj_t* row = lv_obj_create(pane);
      lv_obj_set_size(row, 540, 44);
      lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
      lv_obj_set_style_border_width(row, 0, 0);
      lv_obj_set_style_pad_all(row, 0, 0);
      lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
      lv_obj_set_style_pad_column(row, 12, 0);
      lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

      lv_obj_t* sw = lv_switch_create(row);
      if (g_cfg.bleEnabled) lv_obj_add_state(sw, LV_STATE_CHECKED);
      lv_obj_set_style_bg_color(sw, UIKit::C(th.accent), LV_PART_INDICATOR | LV_STATE_CHECKED);
      lv_obj_add_event_cb(sw, [](lv_event_t* e) {
        NetServices::setBleEnabled(lv_obj_has_state((lv_obj_t*)lv_event_get_target(e), LV_STATE_CHECKED));
        NetServices::g_bleListDirty = true;
      }, LV_EVENT_VALUE_CHANGED, nullptr);

      lv_obj_t* scanBtn = lv_btn_create(row);
      lv_obj_set_size(scanBtn, 190, 38);
      UIKit::styleFlatBox(scanBtn, th.accent, th.accent, 2);
      lv_obj_t* sl = lv_label_create(scanBtn);
      lv_label_set_text(sl, "ESCANEAR BLE");
      lv_obj_set_style_text_font(sl, &font_sm_12, 0);
      lv_obj_set_style_text_color(sl, UIKit::C(0xFFFFFF), 0);
      lv_obj_center(sl);
      lv_obj_add_event_cb(scanBtn, [](lv_event_t*) {
        NetServices::startBleScan(true);
      }, LV_EVENT_CLICKED, nullptr);

      m_bleListBox = lv_obj_create(pane);
      lv_obj_set_size(m_bleListBox, 548, 226);
      lv_obj_set_style_bg_opa(m_bleListBox, LV_OPA_TRANSP, 0);
      lv_obj_set_style_border_width(m_bleListBox, 0, 0);
      lv_obj_set_style_pad_all(m_bleListBox, 0, 0);
      lv_obj_set_flex_flow(m_bleListBox, LV_FLEX_FLOW_COLUMN);
      lv_obj_set_style_pad_row(m_bleListBox, 8, 0);

      if (g_cfg.bleEnabled && !NetServices::g_bleScanning && !NetServices::g_bleConnecting) {
        m_needBleAutoScan = true;
        m_deferredScanAt = millis() + 180;
      }
      refreshBleList();

    } else if (m_tab == UIShell::SettingsTab::THEMES) {
      lv_obj_t* h = lv_label_create(pane);
      lv_label_set_text(h, "INICIO Y TEMAS");
      lv_obj_set_style_text_font(h, &font_doto_28, 0);
      lv_obj_set_style_text_color(h, UIKit::C(th.text), 0);

      // Home Launcher Widget Customization Bar (v2.1)
      lv_obj_t* wRow = lv_obj_create(pane);
      lv_obj_set_size(wRow, 544, 40);
      lv_obj_set_style_bg_opa(wRow, LV_OPA_TRANSP, 0);
      lv_obj_set_style_border_width(wRow, 0, 0);
      lv_obj_set_style_pad_all(wRow, 0, 0);
      lv_obj_set_flex_flow(wRow, LV_FLEX_FLOW_ROW);
      lv_obj_set_style_pad_column(wRow, 8, 0);
      lv_obj_remove_flag(wRow, LV_OBJ_FLAG_SCROLLABLE);

      auto makeHomeTog = [&](int w, const char* txt, bool on, lv_event_cb_t cb) {
        lv_obj_t* b = lv_btn_create(wRow);
        lv_obj_set_size(b, w, 36);
        UIKit::styleFlatBox(b, on ? th.accent : th.surface2, on ? th.accent : th.border, 2);
        lv_obj_t* l = lv_label_create(b);
        lv_label_set_text(l, txt);
        lv_obj_set_style_text_font(l, &font_sm_12, 0);
        lv_obj_set_style_text_color(l, UIKit::C(on ? 0xFFFFFF : th.text), 0);
        lv_obj_center(l);
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
      };

      makeHomeTog(174, g_cfg.homeShowMedia  ? "MÚSICA HOME: ON" : "MÚSICA HOME: OFF", g_cfg.homeShowMedia, [](lv_event_t*) {
        g_cfg.homeShowMedia = !g_cfg.homeShowMedia; g_cfg.save();
        UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::THEMES);
      });
      makeHomeTog(174, g_cfg.homeShowNotifs ? "NOTIF HOME: ON"  : "NOTIF HOME: OFF",  g_cfg.homeShowNotifs, [](lv_event_t*) {
        g_cfg.homeShowNotifs = !g_cfg.homeShowNotifs; g_cfg.save();
        UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::THEMES);
      });
      makeHomeTog(174, g_cfg.homeShowGlance ? "AGENDA HOME: ON" : "AGENDA HOME: OFF", g_cfg.homeShowGlance, [](lv_event_t*) {
        g_cfg.homeShowGlance = !g_cfg.homeShowGlance; g_cfg.save();
        UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::THEMES);
      });

      lv_obj_t* autoRow = lv_obj_create(pane);
      lv_obj_set_size(autoRow, 544, 38);
      UIKit::styleFlatBox(autoRow, th.surface, th.border, 2);
      lv_obj_set_style_pad_hor(autoRow, 12, 0);
      lv_obj_remove_flag(autoRow, LV_OBJ_FLAG_SCROLLABLE);

      lv_obj_t* al = lv_label_create(autoRow);
      lv_label_set_text(al, "Tema automático por fecha (NTP)");
      lv_obj_set_style_text_font(al, &font_sm_14, 0);
      lv_obj_set_style_text_color(al, UIKit::C(th.text), 0);
      lv_obj_align(al, LV_ALIGN_LEFT_MID, 0, 0);

      lv_obj_t* asw = lv_switch_create(autoRow);
      if (g_cfg.autoThemeByDate) lv_obj_add_state(asw, LV_STATE_CHECKED);
      lv_obj_set_style_bg_color(asw, UIKit::C(th.accent), LV_PART_INDICATOR | LV_STATE_CHECKED);
      lv_obj_align(asw, LV_ALIGN_RIGHT_MID, 0, 0);
      lv_obj_add_event_cb(asw, [](lv_event_t* e) {
        g_cfg.autoThemeByDate = lv_obj_has_state((lv_obj_t*)lv_event_get_target(e), LV_STATE_CHECKED);
        g_cfg.save();
      }, LV_EVENT_VALUE_CHANGED, nullptr);

      lv_obj_t* grid = lv_obj_create(pane);
      lv_obj_set_size(grid, 550, 240);
      lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, 0);
      lv_obj_set_style_border_width(grid, 0, 0);
      lv_obj_set_style_pad_all(grid, 0, 0);
      lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
      lv_obj_set_style_pad_column(grid, 10, 0);
      lv_obj_set_style_pad_row(grid, 8, 0);
      lv_obj_remove_flag(grid, LV_OBJ_FLAG_SCROLLABLE);

      for (uint8_t i = 0; i < THEME_COUNT; i++) {
        const auto& p = ThemeEngine::get(i);
        bool sel = (i == ThemeEngine::g_activeId);
        lv_obj_t* card = lv_btn_create(grid);
        lv_obj_set_size(card, 266, 70);
        UIKit::styleFlatBox(card, p.surface, sel ? p.accent : p.border, 2);
        lv_obj_set_style_border_width(card, sel ? 2 : 1, 0);
        lv_obj_set_style_pad_all(card, 10, 0);
        lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t* sw1 = lv_obj_create(card);
        lv_obj_set_size(sw1, 18, 56);
        lv_obj_align(sw1, LV_ALIGN_LEFT_MID, 0, 0);
        UIKit::styleFlatBox(sw1, p.accent, p.accent, 0);

        lv_obj_t* sw2 = lv_obj_create(card);
        lv_obj_set_size(sw2, 6, 56);
        lv_obj_align(sw2, LV_ALIGN_LEFT_MID, 22, 0);
        UIKit::styleFlatBox(sw2, p.accent2, p.accent2, 0);

        lv_obj_t* ln = lv_label_create(card);
        lv_label_set_text(ln, p.name);
        lv_obj_set_style_text_font(ln, &font_sg_16, 0);
        lv_obj_set_style_text_color(ln, UIKit::C(p.text), 0);
        lv_obj_align(ln, LV_ALIGN_TOP_LEFT, 36, 4);

        lv_obj_t* ls = lv_label_create(card);
        lv_label_set_text(ls, p.code);
        lv_obj_set_style_text_font(ls, &font_sm_12, 0);
        lv_obj_set_style_text_color(ls, UIKit::C(p.accent), 0);
        lv_obj_align(ls, LV_ALIGN_BOTTOM_LEFT, 36, -4);

        lv_obj_add_event_cb(card, [](lv_event_t* e) {
          uint8_t id = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
          g_cfg.themeId = id;
          g_cfg.save();
          ThemeEngine::set(id);
          UIShell::applyThemeAndRefresh();
        }, LV_EVENT_CLICKED, (void*)(uintptr_t)i);
      }

    } else if (m_tab == UIShell::SettingsTab::APP_CONFIG) {
      lv_obj_t* h = lv_label_create(pane);
      lv_label_set_text(h, "AJUSTES POR APP");
      lv_obj_set_style_text_font(h, &font_doto_28, 0);
      lv_obj_set_style_text_color(h, UIKit::C(th.text), 0);

      lv_obj_t* l1 = lv_label_create(pane);
      lv_label_set_text(l1, "YOUTUBE MUSIC // SERVIDOR COMPANION URL");
      lv_obj_set_style_text_font(l1, &font_sm_12, 0);
      lv_obj_set_style_text_color(l1, UIKit::C(th.muted), 0);

      lv_obj_t* taYtm = lv_textarea_create(pane);
      lv_obj_set_size(taYtm, 540, 40);
      lv_textarea_set_one_line(taYtm, true);
      lv_textarea_set_text(taYtm, g_cfg.ytmCompanionUrl.c_str());
      UIKit::styleFlatBox(taYtm, th.surface, th.border, 2);
      lv_obj_set_style_text_color(taYtm, UIKit::C(th.text), 0);
      lv_obj_set_style_text_font(taYtm, &font_sm_14, 0);
      lv_obj_add_event_cb(taYtm, [](lv_event_t* e) {
        UIKit::attachKeyboard((lv_obj_t*)lv_event_get_target(e), [](lv_obj_t* input) {
          if (!input) return;
          g_cfg.ytmCompanionUrl = lv_textarea_get_text(input);
          g_cfg.save();
        });
      }, LV_EVENT_FOCUSED, nullptr);

      lv_obj_t* l2 = lv_label_create(pane);
      lv_label_set_text(l2, "NAVEGADOR METRONET // PÁGINA DE INICIO");
      lv_obj_set_style_text_font(l2, &font_sm_12, 0);
      lv_obj_set_style_text_color(l2, UIKit::C(th.muted), 0);

      lv_obj_t* taWeb = lv_textarea_create(pane);
      lv_obj_set_size(taWeb, 540, 40);
      lv_textarea_set_one_line(taWeb, true);
      lv_textarea_set_text(taWeb, g_cfg.browserHomeUrl.c_str());
      UIKit::styleFlatBox(taWeb, th.surface, th.border, 2);
      lv_obj_set_style_text_color(taWeb, UIKit::C(th.text), 0);
      lv_obj_set_style_text_font(taWeb, &font_sm_14, 0);
      lv_obj_add_event_cb(taWeb, [](lv_event_t* e) {
        UIKit::attachKeyboard((lv_obj_t*)lv_event_get_target(e), [](lv_obj_t* input) {
          if (!input) return;
          g_cfg.browserHomeUrl = lv_textarea_get_text(input);
          g_cfg.save();
        });
      }, LV_EVENT_FOCUSED, nullptr);

      lv_obj_t* rowCfg = lv_obj_create(pane);
      lv_obj_set_size(rowCfg, 540, 48);
      UIKit::styleFlatBox(rowCfg, th.surface, th.border, 2);
      lv_obj_set_style_pad_hor(rowCfg, 12, 0);
      lv_obj_remove_flag(rowCfg, LV_OBJ_FLAG_SCROLLABLE);

      char tzBuf[48];
      snprintf(tzBuf, sizeof(tzBuf), "RELOJ NTP  ·  UTC %+d", (int)g_cfg.tzOffsetHours);
      lv_obj_t* lb = lv_label_create(rowCfg);
      lv_label_set_text(lb, tzBuf);
      lv_obj_set_style_text_font(lb, &font_sm_14, 0);
      lv_obj_set_style_text_color(lb, UIKit::C(th.text), 0);
      lv_obj_align(lb, LV_ALIGN_LEFT_MID, 0, 0);

      lv_obj_t* tzBtn = lv_btn_create(rowCfg);
      lv_obj_set_size(tzBtn, 92, 32);
      lv_obj_align(tzBtn, LV_ALIGN_RIGHT_MID, -102, 0);
      UIKit::styleFlatBox(tzBtn, th.surface2, th.border, 2);
      lv_obj_t* tzl = lv_label_create(tzBtn);
      lv_label_set_text(tzl, "UTC +1");
      lv_obj_set_style_text_font(tzl, &font_sm_12, 0);
      lv_obj_set_style_text_color(tzl, UIKit::C(th.text), 0);
      lv_obj_center(tzl);
      lv_obj_add_event_cb(tzBtn, [](lv_event_t*) {
        g_cfg.tzOffsetHours = (g_cfg.tzOffsetHours >= 12) ? -12 : (g_cfg.tzOffsetHours + 1);
        g_cfg.save();
        NetServices::syncNtpTime();
        UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::APP_CONFIG);
      }, LV_EVENT_CLICKED, nullptr);

      lv_obj_t* h24Btn = lv_btn_create(rowCfg);
      lv_obj_set_size(h24Btn, 92, 32);
      lv_obj_align(h24Btn, LV_ALIGN_RIGHT_MID, 0, 0);
      UIKit::styleFlatBox(h24Btn, th.accent, th.accent, 2);
      lv_obj_t* hl = lv_label_create(h24Btn);
      lv_label_set_text(hl, g_cfg.format24h ? "24 HORAS" : "12 HORAS");
      lv_obj_set_style_text_font(hl, &font_sm_12, 0);
      lv_obj_set_style_text_color(hl, UIKit::C(0xFFFFFF), 0);
      lv_obj_center(hl);
      lv_obj_add_event_cb(h24Btn, [](lv_event_t*) {
        g_cfg.format24h = !g_cfg.format24h;
        g_cfg.save();
        UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::APP_CONFIG);
      }, LV_EVENT_CLICKED, nullptr);

      lv_obj_t* rowBday = lv_obj_create(pane);
      lv_obj_set_size(rowBday, 540, 48);
      UIKit::styleFlatBox(rowBday, th.surface, th.border, 2);
      lv_obj_set_style_pad_hor(rowBday, 12, 0);
      lv_obj_remove_flag(rowBday, LV_OBJ_FLAG_SCROLLABLE);

      char bdayBuf[48];
      if (g_cfg.bdayMonth == 0 || g_cfg.bdayDay == 0) snprintf(bdayBuf, sizeof(bdayBuf), "CUMPLEAÑOS: DESACTIVADO");
      else snprintf(bdayBuf, sizeof(bdayBuf), "CUMPLEAÑOS: %02d / %02d", g_cfg.bdayDay, g_cfg.bdayMonth);
      lv_obj_t* lbd = lv_label_create(rowBday);
      lv_label_set_text(lbd, bdayBuf);
      lv_obj_set_style_text_font(lbd, &font_sm_14, 0);
      lv_obj_set_style_text_color(lbd, UIKit::C(th.text), 0);
      lv_obj_align(lbd, LV_ALIGN_LEFT_MID, 0, 0);

      auto makeBdayBtn = [&](int rightOff, int w, const char* txt, bool acc, lv_event_cb_t cb) {
        lv_obj_t* b = lv_btn_create(rowBday);
        lv_obj_set_size(b, w, 32);
        lv_obj_align(b, LV_ALIGN_RIGHT_MID, rightOff, 0);
        UIKit::styleFlatBox(b, acc ? th.accent : th.surface2, acc ? th.accent : th.border, 2);
        lv_obj_t* l = lv_label_create(b);
        lv_label_set_text(l, txt);
        lv_obj_set_style_text_font(l, &font_sm_12, 0);
        lv_obj_set_style_text_color(l, UIKit::C(acc ? 0xFFFFFF : th.text), 0);
        lv_obj_center(l);
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
      };

      makeBdayBtn(-156, 70, "DÍA +", false, [](lv_event_t*) {
        if (g_cfg.bdayMonth == 0) g_cfg.bdayMonth = 1;
        g_cfg.bdayDay = (g_cfg.bdayDay >= 31) ? 1 : (g_cfg.bdayDay + 1);
        g_cfg.save();
        UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::APP_CONFIG);
      });
      makeBdayBtn(-78, 70, "MES +", false, [](lv_event_t*) {
        if (g_cfg.bdayDay == 0) g_cfg.bdayDay = 1;
        g_cfg.bdayMonth = (g_cfg.bdayMonth >= 12) ? 1 : (g_cfg.bdayMonth + 1);
        g_cfg.save();
        UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::APP_CONFIG);
      });
      makeBdayBtn(0, 70, "OFF", true, [](lv_event_t*) {
        g_cfg.bdayDay = 0; g_cfg.bdayMonth = 0;
        g_cfg.save();
        UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::APP_CONFIG);
      });

      // Display Refresh Rate (30 / 35 / 40 HZ) & Hardware Animation Style
      lv_obj_t* rowDisp = lv_obj_create(pane);
      lv_obj_set_size(rowDisp, 540, 48);
      UIKit::styleFlatBox(rowDisp, th.surface, th.border, 2);
      lv_obj_set_style_pad_hor(rowDisp, 12, 0);
      lv_obj_remove_flag(rowDisp, LV_OBJ_FLAG_SCROLLABLE);

      lv_obj_t* ldp = lv_label_create(rowDisp);
      lv_label_set_text(ldp, "PANTALLA Y ANIMACIONES C");
      lv_obj_set_style_text_font(ldp, &font_sm_14, 0);
      lv_obj_set_style_text_color(ldp, UIKit::C(th.text), 0);
      lv_obj_align(ldp, LV_ALIGN_LEFT_MID, 0, 0);

      lv_obj_t* hzBtn = lv_btn_create(rowDisp);
      lv_obj_set_size(hzBtn, 118, 32);
      lv_obj_align(hzBtn, LV_ALIGN_RIGHT_MID, -138, 0);
      UIKit::styleFlatBox(hzBtn, th.surface2, th.accent, 2);
      lv_obj_t* hzl = lv_label_create(hzBtn);
      const char* hzTxt = (g_cfg.displayMhz == 18) ? "45 HZ (18M)" :
                          ((g_cfg.displayMhz == 16) ? "40 HZ (16M)" :
                          ((g_cfg.displayMhz == 14) ? "35 HZ (14M)" : "30 HZ (12M)"));
      lv_label_set_text(hzl, hzTxt);
      lv_obj_set_style_text_font(hzl, &font_sm_12, 0);
      lv_obj_set_style_text_color(hzl, UIKit::C(th.text), 0);
      lv_obj_center(hzl);
      lv_obj_add_event_cb(hzBtn, [](lv_event_t*) {
        uint8_t nextMhz = (g_cfg.displayMhz == 12) ? 14 :
                          ((g_cfg.displayMhz == 14) ? 16 :
                          ((g_cfg.displayMhz == 16) ? 18 : 12));
        // Safe pure-C 10-second trial: never overwrites saved safe clock until confirmed!
        boot_guard_set_display_trial(nextMhz);
        UIKit::showToast("PROBANDO NUEVA FRECUENCIA (AUTO-REVERT 10S)...");
        lv_refr_now(nullptr);
        delay(350);
        UIKit::systemReboot();
      }, LV_EVENT_CLICKED, nullptr);

      lv_obj_t* anBtn = lv_btn_create(rowDisp);
      lv_obj_set_size(anBtn, 130, 32);
      lv_obj_align(anBtn, LV_ALIGN_RIGHT_MID, 0, 0);
      UIKit::styleFlatBox(anBtn, th.accent, th.accent, 2);
      lv_obj_t* anl = lv_label_create(anBtn);
      const char* anNames[] = {"ANIM: PUSH", "ANIM: CORTINA", "ANIM: ZOOM", "ANIM: OFF"};
      lv_label_set_text(anl, anNames[g_cfg.animStyle <= 3 ? g_cfg.animStyle : 0]);
      lv_obj_set_style_text_font(anl, &font_sm_12, 0);
      lv_obj_set_style_text_color(anl, UIKit::C(0xFFFFFF), 0);
      lv_obj_center(anl);
      lv_obj_add_event_cb(anBtn, [](lv_event_t*) {
        g_cfg.animStyle = (g_cfg.animStyle + 1) % 4;
        g_cfg.save();
        UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::APP_CONFIG);
      }, LV_EVENT_CLICKED, nullptr);

    } else {
      // =====================================================================
      // SISTEMA v2.0 — Diagnóstico, Auto-Bloqueo, OTA Wi-Fi y Energía/Recovery
      // =====================================================================
      lv_obj_t* h = lv_label_create(pane);
      lv_label_set_text(h, "METROSLASHOS v2.6.0");
      lv_obj_set_style_text_font(h, &font_doto_28, 0);
      lv_obj_set_style_text_color(h, UIKit::C(th.text), 0);

      const esp_partition_t* running = esp_ota_get_running_partition();
      sys_iso_stats_t iso = {};
      sys_iso_get_stats(&iso);
      char info[460];
      snprintf(info, sizeof(info),
        "OS    : METROSLASHOS v2.6.0 (%lu HZ · %s-FB VSYNC)\n"
        "AISL. : CORE1 VISUAL (P4) · CORE0 WI-FI/BLE/NVS · CALM:%lu RESYNC:%lu\n"
        "CPU   : ESP32-S3 @ %lu MHZ (-O2) · PSRAM %u/%u KB · SRAM %u KB\n"
        "FLASH : %u MB (SLOT: %s) · MICROSD: %s (%llu MB) · IP %s",
        (unsigned long)g_osCurrentFps,
        BoardHAL::g_state.antitear.triple_fb ? "TRIPLE" : "DUAL",
        (unsigned long)iso.calm_activations,
        (unsigned long)iso.dma_resyncs,
        (unsigned long)ESP.getCpuFreqMHz(),
        (unsigned)(ESP.getFreePsram() / 1024),
        (unsigned)(ESP.getPsramSize() / 1024),
        (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
        (unsigned)(ESP.getFlashChipSize() / (1024 * 1024)),
        running ? running->label : "ota_0",
        BoardHAL::g_state.sd_ok ? "OK" : "NO",
        (unsigned long long)BoardHAL::g_state.sd_total_mb,
        WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "0.0.0.0");

      lv_obj_t* box = lv_obj_create(pane);
      lv_obj_set_size(box, 544, 114);
      UIKit::styleFlatBox(box, th.surface, th.border, 2);
      lv_obj_set_style_pad_all(box, 10, 0);
      lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);

      lv_obj_t* li = lv_label_create(box);
      lv_label_set_text(li, info);
      lv_obj_set_style_text_font(li, &font_sm_12, 0);
      lv_obj_set_style_text_color(li, UIKit::C(th.text), 0);

      // Lock Screen & Double-Tap Wake Controls
      lv_obj_t* lockRow = lv_obj_create(pane);
      lv_obj_set_size(lockRow, 544, 42);
      lv_obj_set_style_bg_opa(lockRow, LV_OPA_TRANSP, 0);
      lv_obj_set_style_border_width(lockRow, 0, 0);
      lv_obj_set_style_pad_all(lockRow, 0, 0);
      lv_obj_set_flex_flow(lockRow, LV_FLEX_FLOW_ROW);
      lv_obj_set_style_pad_column(lockRow, 8, 0);
      lv_obj_remove_flag(lockRow, LV_OBJ_FLAG_SCROLLABLE);

      auto makeSmallBtn = [&](lv_obj_t* parentRow, int w, const char* txt, bool acc, lv_event_cb_t cb) {
        lv_obj_t* b = lv_btn_create(parentRow);
        lv_obj_set_size(b, w, 38);
        UIKit::styleFlatBox(b, acc ? th.accent : th.surface2, acc ? th.accent : th.border, 2);
        lv_obj_t* l = lv_label_create(b);
        lv_label_set_text(l, txt);
        lv_obj_set_style_text_font(l, &font_sm_12, 0);
        lv_obj_set_style_text_color(l, UIKit::C(acc ? 0xFFFFFF : th.text), 0);
        lv_obj_center(l);
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
      };

      char alTxt[32];
      if (g_cfg.autoLockSec == 0) snprintf(alTxt, sizeof(alTxt), "AUTO-BLOQ: OFF");
      else snprintf(alTxt, sizeof(alTxt), "AUTO-BLOQ: %us", (unsigned)g_cfg.autoLockSec);
      makeSmallBtn(lockRow, 174, alTxt, false, [](lv_event_t*) {
        if (g_cfg.autoLockSec == 0) g_cfg.autoLockSec = 30;
        else if (g_cfg.autoLockSec == 30) g_cfg.autoLockSec = 60;
        else if (g_cfg.autoLockSec == 60) g_cfg.autoLockSec = 300;
        else g_cfg.autoLockSec = 0;
        g_cfg.save();
        UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::SYSTEM_SD);
      });

      makeSmallBtn(lockRow, 198, g_cfg.doubleTapWake ? "DOBLE TOQUE: ON" : "DOBLE TOQUE: OFF", g_cfg.doubleTapWake, [](lv_event_t*) {
        g_cfg.doubleTapWake = !g_cfg.doubleTapWake;
        g_cfg.save();
        UIShell::navigateTo(UIShell::Page::SETTINGS, UIShell::SettingsTab::SYSTEM_SD);
      });

      makeSmallBtn(lockRow, 154, "BLOQUEAR AHORA", false, [](lv_event_t*) {
        UIShell::lockScreen(true);
      });

      // Zero-URL Automatic GitHub Releases Dual-OTA (bm0x/MetroSlashOS)
      lv_obj_t* otaRow = lv_obj_create(pane);
      lv_obj_set_size(otaRow, 544, 42);
      lv_obj_set_style_bg_opa(otaRow, LV_OPA_TRANSP, 0);
      lv_obj_set_style_border_width(otaRow, 0, 0);
      lv_obj_set_style_pad_all(otaRow, 0, 0);
      lv_obj_set_flex_flow(otaRow, LV_FLEX_FLOW_ROW);
      lv_obj_set_style_pad_column(otaRow, 10, 0);
      lv_obj_remove_flag(otaRow, LV_OBJ_FLAG_SCROLLABLE);

      makeSmallBtn(otaRow, 178, "BUSCAR OTA (GITHUB)", false, [](lv_event_t*) {
        OtaUpdater::checkForUpdate();
      });

      makeSmallBtn(otaRow, 178, "INSTALAR OS OTA", true, [](lv_event_t*) {
        OtaUpdater::installLatest();
      });

      makeSmallBtn(otaRow, 168, "RECOVERY OTA", false, [](lv_event_t*) {
        OtaUpdater::installRecoveryLatest();
      });

      m_otaStatusLbl = lv_label_create(pane);
      String otaInit = OtaUpdater::getStatusText();
      lv_label_set_text(m_otaStatusLbl, otaInit.c_str());
      lv_obj_set_style_text_font(m_otaStatusLbl, &font_sm_12, 0);
      lv_obj_set_style_text_color(m_otaStatusLbl, UIKit::C(th.accent), 0);

      // Unified Power & Recovery Section
      lv_obj_t* pwrRow = lv_obj_create(pane);
      lv_obj_set_size(pwrRow, 544, 50);
      lv_obj_set_style_bg_opa(pwrRow, LV_OPA_TRANSP, 0);
      lv_obj_set_style_border_width(pwrRow, 0, 0);
      lv_obj_set_style_pad_all(pwrRow, 0, 0);
      lv_obj_set_flex_flow(pwrRow, LV_FLEX_FLOW_ROW);
      lv_obj_set_style_pad_column(pwrRow, 10, 0);
      lv_obj_remove_flag(pwrRow, LV_OBJ_FLAG_SCROLLABLE);

      auto makePwrBtn = [&](int w, const char* txt, uint32_t bg, uint32_t bd, uint32_t fg, lv_event_cb_t cb) {
        lv_obj_t* b = lv_btn_create(pwrRow);
        lv_obj_set_size(b, w, 46);
        UIKit::styleFlatBox(b, bg, bd, 2);
        lv_obj_t* l = lv_label_create(b);
        lv_label_set_text(l, txt);
        lv_obj_set_style_text_font(l, &font_sm_14, 0);
        lv_obj_set_style_text_color(l, UIKit::C(fg), 0);
        lv_obj_center(l);
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
      };

      makePwrBtn(168, "REINICIAR", th.surface2, th.border, th.text,
                 [](lv_event_t*) { UIKit::systemReboot(); });
      makePwrBtn(168, "APAGAR", th.surface2, th.border, th.text,
                 [](lv_event_t*) { UIKit::systemPowerOff(); });
      makePwrBtn(188, "RECOVERY", th.accent, th.accent, 0xFFFFFF,
                 [](lv_event_t*) { UIKit::rebootToRecovery(); });
    }
  }

public:
  const char* id() const override { return "settings"; }

  void onCreate(lv_obj_t* parent, UIShell::SettingsTab tab) override {
    m_tab = tab;
    m_needWifiAutoScan = false;
    m_needBleAutoScan = false;
    m_deferredScanAt = 0;
    const auto& th = ThemeEngine::current();

    // Left Metro Sidebar (216px)
    lv_obj_t* rail = lv_obj_create(parent);
    lv_obj_set_size(rail, 216, 444);
    lv_obj_align(rail, LV_ALIGN_LEFT_MID, 0, 0);
    UIKit::styleFlatBox(rail, th.surface, th.border, 0);
    lv_obj_set_style_border_side(rail, LV_BORDER_SIDE_RIGHT, 0);
    lv_obj_set_style_pad_all(rail, 12, 0);
    lv_obj_set_flex_flow(rail, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(rail, 8, 0);
    lv_obj_remove_flag(rail, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* back = lv_btn_create(rail);
    lv_obj_set_size(back, 190, 36);
    UIKit::styleFlatBox(back, th.surface2, th.border, 2);
    lv_obj_t* bl = lv_label_create(back);
    lv_label_set_text(bl, "<- INICIO");
    lv_obj_set_style_text_font(bl, &font_sm_12, 0);
    lv_obj_set_style_text_color(bl, UIKit::C(th.text), 0);
    lv_obj_center(bl);
    lv_obj_add_event_cb(back, [](lv_event_t*) { UIShell::navigateTo(UIShell::Page::START_TILES); }, LV_EVENT_CLICKED, nullptr);

    lv_obj_t* ttl = lv_label_create(rail);
    lv_label_set_text(ttl, "AJUSTES");
    lv_obj_set_style_text_font(ttl, &font_doto_28, 0);
    lv_obj_set_style_text_color(ttl, UIKit::C(th.text), 0);

    struct TabItem { UIShell::SettingsTab tab; const char* name; const char* sub; };
    static const TabItem TABS[] = {
      {UIShell::SettingsTab::WIFI,       "Wi-Fi",      "Redes e Internet"},
      {UIShell::SettingsTab::BLUETOOTH,  "Bluetooth",  "BLE 5.0 Escáner"},
      {UIShell::SettingsTab::THEMES,     "Temas",      "Estaciones y color"},
      {UIShell::SettingsTab::APP_CONFIG, "Apps y Uso", "URLs, reloj, cumple"},
      {UIShell::SettingsTab::SYSTEM_SD,  "Sistema",    "Info, Energía, Recovery"}
    };

    for (const auto& item : TABS) {
      bool active = (item.tab == m_tab);
      lv_obj_t* btn = lv_btn_create(rail);
      lv_obj_set_size(btn, 190, 56);
      UIKit::styleFlatBox(btn, active ? th.surface2 : th.bg, active ? th.accent : th.border, 2);
      lv_obj_set_style_pad_hor(btn, 12, 0);
      lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);

      if (active) {
        lv_obj_t* ind = lv_obj_create(btn);
        lv_obj_set_size(ind, 4, 38);
        lv_obj_align(ind, LV_ALIGN_LEFT_MID, -8, 0);
        UIKit::styleFlatBox(ind, th.accent, th.accent, 0);
      }

      lv_obj_t* ln = lv_label_create(btn);
      lv_label_set_text(ln, item.name);
      lv_obj_set_style_text_font(ln, &font_sg_16, 0);
      lv_obj_set_style_text_color(ln, UIKit::C(th.text), 0);
      lv_obj_align(ln, LV_ALIGN_LEFT_MID, active ? 6 : 0, -9);

      lv_obj_t* ls = lv_label_create(btn);
      lv_label_set_text(ls, item.sub);
      lv_obj_set_style_text_font(ls, &font_sm_12, 0);
      lv_obj_set_style_text_color(ls, UIKit::C(active ? th.accent : th.muted), 0);
      lv_obj_align(ls, LV_ALIGN_LEFT_MID, active ? 6 : 0, 11);

      lv_obj_add_event_cb(btn, [](lv_event_t* e) {
        UIShell::SettingsTab t = (UIShell::SettingsTab)(uintptr_t)lv_event_get_user_data(e);
        UIShell::navigateTo(UIShell::Page::SETTINGS, t);
      }, LV_EVENT_CLICKED, (void*)(uintptr_t)item.tab);
    }

    lv_obj_t* pane = lv_obj_create(parent);
    lv_obj_set_size(pane, 584, 444);
    lv_obj_align(pane, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_set_style_bg_opa(pane, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(pane, 0, 0);
    lv_obj_set_style_pad_all(pane, 18, 0);
    lv_obj_set_flex_flow(pane, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(pane, 10, 0);
    buildPane(pane);
  }

  void onTick() override {
    // Run deferred Wi-Fi/BLE scans AFTER the transition finishes so opening Settings is instant!
    if ((m_needWifiAutoScan || m_needBleAutoScan) && millis() >= m_deferredScanAt) {
      if (m_needWifiAutoScan) { m_needWifiAutoScan = false; NetServices::startWifiScan(); }
      if (m_needBleAutoScan)  { m_needBleAutoScan  = false; NetServices::startBleScan(false); }
    }
    if (NetServices::g_wifiListDirty) {
      NetServices::g_wifiListDirty = false;
      refreshWifiList();
    }
    if (NetServices::g_bleListDirty) {
      NetServices::g_bleListDirty = false;
      refreshBleList();
    }
    if (OtaUpdater::g_dirty) {
      OtaUpdater::g_dirty = false;
      if (m_otaStatusLbl) {
        String st = OtaUpdater::getStatusText();
        lv_label_set_text(m_otaStatusLbl, st.c_str());
      }
    }
  }

  void onDestroy() override {
    m_wifiListBox = m_wifiStatusLbl = m_bleListBox = m_bleStatusLbl = m_otaStatusLbl = nullptr;
  }
};

static SettingsApp s_settingsApp;
IApp* getSettingsApp() { return &s_settingsApp; }
