#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MS_OS_VERSION "3.0.0"
#define MS_MAX_WIFI_APS 10
#define MS_MAX_NEWS     7

typedef struct {
  char ssid[34];
  int8_t rssi;
  bool secured;
} ms_ap_info_t;

typedef struct {
  bool wifi_enabled;
  bool wifi_connected;
  bool wifi_scanning;
  int8_t rssi;
  char ip[20];
  char ssid[36];
  char status[64];
  bool ntp_synced;
  ms_ap_info_t aps[MS_MAX_WIFI_APS];
  int ap_count;

  // OTA state + Full-Screen Pure-C Progress Console
  bool ota_checking;
  bool ota_running;
  bool ota_update_avail;
  char ota_latest_ver[20];
  char ota_status[96];

  bool   ota_ui_visible;
  bool   ota_ui_can_close;
  int    ota_ui_pct;
  size_t ota_ui_bytes;
  size_t ota_ui_total;
  char   ota_ui_title[40];
  char   ota_ui_step[72];
  char   ota_ui_logs[6][76];
  int    ota_ui_log_cnt;

  // Pure-C RSS News
  bool news_loading;
  char news_titles[MS_MAX_NEWS][96];
  int  news_count;
  char news_status[64];
} ms_net_state_t;

extern ms_net_state_t g_ms_net;
extern volatile bool g_ms_suspend_ui;
extern volatile bool g_ms_ui_suspended_ack;

void ms_net_start_core0(void);
void ms_net_request_scan(void);
void ms_net_request_connect(const char* ssid, const char* pass);
void ms_net_request_wifi_toggle(bool enable);
void ms_net_request_ota_check(void);
void ms_net_request_ota_install(bool is_recovery);
void ms_net_close_ota_console(void);
void ms_net_request_news(void);

#ifdef __cplusplus
}
#endif
