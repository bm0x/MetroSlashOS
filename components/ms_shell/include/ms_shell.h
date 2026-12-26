#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "gfx_core.h"
#include "ms_boot.h"
#include "ms_wifi.h"
#include "ms_ble.h"
#include "ms_ota_web.h"
#include "ms_notes.h"
#include "ms_sdcard.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MS_PAGE_HOME       = 0,  /* Minimal Clock + "Aplicaciones" pill */
    MS_PAGE_APPS       = 1,  /* Clean single 3x2 Rounded Grid Launcher */
    MS_PAGE_TERMINAL   = 2,  /* Interactive Native Console / Log viewer */
    MS_PAGE_SYSTEM     = 3,  /* Unified Control Center: Wi-Fi, BLE, Monitor, Ajustes, Energia */
    MS_PAGE_CALC       = 4,  /* Calculadora Nativa */
    MS_PAGE_CALENDAR   = 5,  /* Calendario & Reloj */
    MS_PAGE_CORE_TEST  = 6,  /* GT911 Touch Calibration (launched from Diagnostico HW) */
    MS_PAGE_RECOVERY   = 7,  /* RECOVERY PRO (Sidebar + 2x2 Cards) */
    MS_PAGE_SPLASH     = 8,  /* Animated Boot Splash (Zero-Glitch Power-On) */
    MS_PAGE_BOOT_FLASH = 9,  /* MODO BOOT / FLASH + Live Web OTA + Manual Reboot */
    MS_PAGE_DIAG_HW    = 10, /* DIAGNOSTICO HW (Live I2C Probe + Perf + Tests) */
    MS_PAGE_PIXEL_TEST = 11, /* Full-screen Dead Pixel Test (R/G/B/W/K) */
    MS_PAGE_SHUTDOWN   = 12, /* Animated Zero-Glitch Shutdown / Reboot Curtain */
    MS_PAGE_NOTES      = 13, /* Persistent Native Notes App (NVS + SD) */
    MS_PAGE_FILES      = 14, /* Native MicroSD FATFS File Explorer */
} ms_page_t;

typedef enum {
    MS_ACT_NONE = 0,
    MS_ACT_WIFI_SCAN,
    MS_ACT_WIFI_CONNECT,
    MS_ACT_WIFI_DISCONNECT,
    MS_ACT_BLE_TOGGLE,
    MS_ACT_BLE_SCAN,
    MS_ACT_BLE_GATT_RESOLVE,
    MS_ACT_BLE_RENAME,
    MS_ACT_NOTIF_CLEAR,
    MS_ACT_TERM_CMD_STATUS,
    MS_ACT_TERM_CMD_HEAP,
    MS_ACT_TERM_CMD_WIFI,
    MS_ACT_TERM_CMD_BLE,
    MS_ACT_TERM_CLEAR,
    MS_ACT_TZ_DEC,
    MS_ACT_TZ_INC,
    MS_ACT_TZ_AUTO,
    MS_ACT_TOGGLE_BL,
    MS_ACT_REBOOT_NORMAL,
    MS_ACT_REBOOT_RECOVERY,
    MS_ACT_REBOOT_BOOT_FLASH,
    MS_ACT_WIPE_NVS,
    MS_ACT_WIPE_NVS_WIFI,
    MS_ACT_OTA_ROLLBACK,
    MS_ACT_READ_COREDUMP,
    MS_ACT_OPEN_BOOT_FLASH,
    MS_ACT_CLOSE_BOOT_FLASH,
    MS_ACT_RUN_HW_PROBE,
    MS_ACT_NOTE_NEW,
    MS_ACT_NOTE_SAVE_TITLE,
    MS_ACT_NOTE_SAVE_BODY,
    MS_ACT_NOTE_DELETE,
    MS_ACT_SD_REMOUNT,
    MS_ACT_SD_FORMAT,
    MS_ACT_SD_FLASH_FW,
    MS_ACT_FS_OPEN,
    MS_ACT_FS_UP,
    MS_ACT_FS_SELECT,
    MS_ACT_FS_DELETE,
    MS_ACT_FS_FLASH_SEL,
} ms_ui_action_t;

/* Calculator app state (pure DRAM, zero heap) */
typedef struct {
    char   display[20];
    char   expr[28];
    double acc;
    char   pending_op;
    bool   fresh_entry;
    bool   error;
} ms_calc_state_t;

/* Calendar & Date state (pure DRAM, zero heap) */
typedef struct {
    int16_t view_year;
    uint8_t view_month;    /* 1..12 */
    uint8_t today_day;     /* 1..31 */
    uint8_t today_month;   /* 1..12 */
    int16_t today_year;
    uint8_t today_wday;    /* 0=Mon..6=Sun */
    uint8_t first_wday;    /* 0=Mon..6=Sun */
    uint8_t days_in_month; /* 28..31 */
    uint8_t clock_hh;
    uint8_t clock_mm;
    uint8_t clock_ss;
    bool    time_valid;
    char    home_date[24]; /* e.g. "VIERNES 25 DIC" */
} ms_cal_state_t;

#define MS_NOTIF_MAX 4
#define MS_TERM_MAX  10

typedef struct {
    char    time_str[8]; /* "HH:MM" */
    char    text[38];
    uint8_t level;       /* 0=info, 1=ok, 2=warn */
} ms_notif_t;

typedef enum {
    MS_KBD_WIFI_PASS   = 0,
    MS_KBD_BLE_RENAME  = 1,
    MS_KBD_NOTE_TITLE  = 2,
    MS_KBD_NOTE_BODY   = 3,
} ms_kbd_mode_t;

/* Native on-screen touch keyboard overlay state */
typedef struct {
    bool          active;
    bool          shift;
    bool          symbols;
    ms_kbd_mode_t mode;
    char          target_ssid[33]; /* SSID, BLE MAC, or Note Header */
    char          text[MS_NOTE_BODY_MAX];
    uint8_t       len;
    uint8_t       max_len;
} ms_kbd_state_t;

/* Complete DRAM-resident immutable frame snapshot published lock-free from Core 0 -> Core 1 ISR */
typedef struct {
    ms_page_t            page;
    ms_page_t            prev_page;
    uint8_t              sys_tab;       /* 0=Wi-Fi, 1=Bluetooth, 2=Monitor, 3=Ajustes, 4=Energia */
    uint8_t              wifi_subtab;   /* 0=Conexion, 1=Espectro 2.4G */
    uint8_t              rec_tab;       /* 0=Particiones, 1=Flasheo, 2=Memoria, 3=Energia */
    uint8_t              splash_pct;    /* 0..100 animated boot splash progress */
    uint8_t              shutdown_pct;  /* 0..100 animated shutdown shutter progress */
    uint8_t              pixel_step;    /* 0=R, 1=G, 2=B, 3=W, 4=K */
    bool                 diag_from_rec; /* Return destination for DIAGNOSTICO HW */
    bool                 hw_psram_ok;
    bool                 hw_ch422g_ok;
    bool                 hw_gt911_ok;
    uint32_t             dma_underruns;
    char                 splash_msg[36];
    char                 shutdown_msg[36];
    char                 coredump_msg[44];
    ms_ota_web_state_t   ota_web;
    bool                 shade_open;
    bool                 drag_active;   /* True once movement >= TOUCH_SLOP (cancels tap highlight) */
    uint8_t              gesture_edge;  /* 0=none, 1=left, 2=bottom, 3=top */
    uint8_t              gesture_prog;  /* 0..100 visual feedback */
    int16_t              drag_dx;       /* Live horizontal drag follow offset (px) */
    int16_t              drag_dy;       /* Live vertical drag follow offset (px) */
    ms_boot_mode_t       boot_mode;
    ms_recovery_reason_t rec_reason;
    esp_reset_reason_t   reset_reason;
    uint32_t             boot_count;
    uint32_t             crash_count;
    char                 slot_label[20];

    /* Live system & hardware telemetry */
    uint32_t             uptime_sec;
    uint32_t             fps_x10;
    uint32_t             peak_strip_us;
    uint32_t             sram_free_kb;
    uint32_t             sram_max_blk_kb;
    uint8_t              sram_frag_pct;
    uint32_t             psram_free_kb;
    int16_t              temp_c_x10;
    bool                 backlight_on;

    /* Live touch & GT911 calibration state */
    uint16_t             touch_x;
    uint16_t             touch_y;
    uint32_t             tap_count;
    uint8_t              btn_color_idx;
    bool                 pressed;
    bool                 has_touch;

    /* Action feedback toast */
    char                 notice[48];
    uint32_t             notice_until_sec;

    /* Connectivity snapshots (Core 0) */
    ms_wifi_snapshot_t   wifi;
    ms_ble_snapshot_t    ble;

    /* Native Apps & Touch Keyboard */
    ms_calc_state_t      calc;
    ms_cal_state_t       cal;
    ms_kbd_state_t       kbd;
    ms_notes_snapshot_t  notes;
    ms_sdcard_info_t     sd;
    ms_fs_view_t         fs;

    /* Notification Center Ring Buffer */
    uint8_t              notif_count;
    ms_notif_t           notifs[MS_NOTIF_MAX];

    /* Native Terminal Log Lines */
    uint8_t              term_count;
    char                 term_lines[MS_TERM_MAX][54];

    /* Pending Wi-Fi credentials, BLE rename/GATT, or Note edit */
    uint8_t              ble_sel_mac[6];
    uint8_t              ble_sel_atype;
    char                 connect_ssid[33];
    char                 connect_pass[MS_NOTE_BODY_MAX];
} ms_shell_state_t;

/* Core 0 app helpers (implemented in ms_shell_apps.c) */
void ms_calc_init(ms_calc_state_t *c);
void ms_calc_press(ms_calc_state_t *c, char key);
void ms_cal_init(ms_cal_state_t *cal, int year, int month, int day);
void ms_cal_set_view(ms_cal_state_t *cal, int year, int month);
void ms_cal_step_month(ms_cal_state_t *cal, int delta);
void ms_cal_sync_now(ms_cal_state_t *cal, int year, int month, int day, int hh, int mm, int ss, bool valid);
void ms_kbd_open(ms_kbd_state_t *k, ms_kbd_mode_t mode, const char *target, const char *initial_text);
int  ms_kbd_handle_touch(ms_kbd_state_t *k, uint16_t x, uint16_t y);
void ms_notif_push(ms_shell_state_t *st, uint8_t level, const char *msg);
void ms_notif_clear(ms_shell_state_t *st);
void ms_term_push(ms_shell_state_t *st, const char *line);
void ms_term_clear(ms_shell_state_t *st);

void ms_shell_init(const ms_boot_info_t *boot_info);
void ms_shell_publish(const ms_shell_state_t *state);
ms_ui_action_t ms_shell_handle_touch(ms_shell_state_t *st, uint16_t x, uint16_t y, bool pressed, bool rising_edge);
void ms_shell_render_strip_isr(const gfx_strip_t *strip, uint32_t frame_count, void *user_ctx);

#ifdef __cplusplus
}
#endif
