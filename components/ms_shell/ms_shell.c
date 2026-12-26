#include "ms_shell.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_timer.h"
#include "display_rgb.h"
#include "icons_a4.h"

/* Sleek Obsidian Minimalist RGB565 Palette */
#define C_BLACK       GFX_RGB565(0, 0, 0)
#define C_BG          GFX_RGB565(12, 16, 22)   /* #0C1016 */
#define C_SURF        GFX_RGB565(22, 27, 34)   /* #161B22 */
#define C_SURF2       GFX_RGB565(30, 36, 46)   /* #1E242E */
#define C_SURF_HI     GFX_RGB565(42, 50, 64)   /* #2A3240 */
#define C_BORDER      GFX_RGB565(48, 56, 70)   /* #303846 */
#define C_DIVIDER     GFX_RGB565(34, 41, 52)   /* #222934 */
#define C_WHITE       GFX_RGB565(238, 242, 247)/* #EEF2F7 */
#define C_SILVER      GFX_RGB565(204, 212, 224)/* #CCD4E0 */
#define C_MUTED       GFX_RGB565(132, 142, 158)/* #848E9E */
#define C_GREEN       GFX_RGB565(45, 212, 133) /* #2DD485 */
#define C_AMBER       GFX_RGB565(245, 170, 36)
#define C_BLUE        GFX_RGB565(64, 156, 255)
#define C_CYAN        GFX_RGB565(56, 200, 220)
#define C_ACCENT      GFX_RGB565(224, 64, 72)
#define C_DANGER_BG   GFX_RGB565(40, 18, 22)
#define C_DANGER_BD   GFX_RGB565(138, 44, 50)
#define C_SIDE_ACT    GFX_RGB565(28, 35, 46)

#define TOP_BAR_H     52
#define SYS_SIDE_W    186

/* Lock-free double buffer in internal DRAM */
static DRAM_ATTR ms_shell_state_t s_buf[2];
static DRAM_ATTR atomic_int       s_active = 0;

/* Smooth Zero-Framebuffer Core 1 Transition State (DRAM_ATTR) */
static DRAM_ATTR ms_page_t s_prev_page   = MS_PAGE_SPLASH;
static DRAM_ATTR uint8_t   s_prev_stab   = 0;
static DRAM_ATTR uint32_t  s_anim_frame0 = 0;
static DRAM_ATTR int8_t    s_anim_dir    = 0;
static DRAM_ATTR int16_t   s_frame_ox    = 0;
static DRAM_ATTR bool      s_was_drag    = false;
static DRAM_ATTR const int16_t s_ease_px[9] = { 240, 164, 104, 62, 32, 14, 5, 2, 0 };

/* DRAM-resident constants (100% pure ASCII, zero Flash .rodata reads inside Core 1 ISR!) */
static DRAM_ATTR const uint16_t s_test_colors[5] = {
    GFX_RGB565(34, 44, 60),
    GFX_RGB565(24, 136, 86),
    GFX_RGB565(34, 96, 186),
    GFX_RGB565(184, 118, 22),
    GFX_RGB565(118, 56, 176),
};

static DRAM_ATTR const char S_BACK_HOME[]  = "< Inicio";
static DRAM_ATTR const char S_BACK_APPS[]  = "< Apps";
static DRAM_ATTR const char S_BACK_REC[]   = "< Recovery";
static DRAM_ATTR const char S_BACK_SYS[]   = "< Sistema";
static DRAM_ATTR const char S_BACK_DIAG[]  = "< Diag";
static DRAM_ATTR const char S_REC_TITLE[]  = "RECOVERY PRO";
static DRAM_ATTR const char S_BTN_APPS[]   = "Aplicaciones";

/* Boot Splash, Shutdown, Boot/Flash, Recovery Pro & Diag HW Strings */
static DRAM_ATTR const char S_SPL_TITLE[]  = "ESP32-S3 OS";
static DRAM_ATTR const char S_SPL_SUB[]    = "ESP-IDF";
static DRAM_ATTR const char S_BF_TITLE[]   = "MODO BOOT / FLASH";
static DRAM_ATTR const char S_BF_TAG[]     = "USB / OTA";
static DRAM_ATTR const char S_BF_WAIT[]    = "Esperando Firmware";
static DRAM_ATTR const char S_BF_SUB[]     = "Puerto USB-C y Web OTA listos para flasheo";
static DRAM_ATTR const char S_BF_FOOT[]    = "Bootloader v2 | Chip: ESP32-S3 | Flash: 16MB QIO | PSRAM: 8MB OPI";
static DRAM_ATTR const char S_BF_B0[]      = "Arrancar OS";
static DRAM_ATTR const char S_BF_B1[]      = "Modo Recovery";
static DRAM_ATTR const char S_BF_B2[]      = "Reiniciar";

static DRAM_ATTR const char S_RP_SLOT[]    = "SLOT: ";
static DRAM_ATTR const char S_RP_T0[]      = "Particiones";
static DRAM_ATTR const char S_RP_T1[]      = "Flasheo";
static DRAM_ATTR const char S_RP_T2[]      = "Memoria";
static DRAM_ATTR const char S_RP_T3[]      = "Energia";
static DRAM_ATTR const char S_RP_C0[]      = "Cambiar Slot OTA";
static DRAM_ATTR const char S_RP_C0S[]     = "ota_0 / ota_1";
static DRAM_ATTR const char S_RP_C1[]      = "Modo Boot / OTA";
static DRAM_ATTR const char S_RP_C1S[]     = "Web OTA / USB-C";
static DRAM_ATTR const char S_RP_C2[]      = "Logs de Crash";
static DRAM_ATTR const char S_RP_C2S[]     = "Core Dump ELF";
static DRAM_ATTR const char S_RP_C3[]      = "Limpiar NVS";
static DRAM_ATTR const char S_RP_C3S[]     = "Borrar config";
static DRAM_ATTR const char S_RP_FOOT[]    = "Web OTA: Listo | PSRAM: 8MB | CH422G: OK";
static DRAM_ATTR const char S_RP_DIAG[]    = "Abrir Diagnostico HW";
static DRAM_ATTR const char S_RP_SD_FW[]   = "Flash desde SD (firmware.bin)";
static DRAM_ATTR const char S_RP_SD_FMT[]  = "Formatear SD (100% FAT32)";
static DRAM_ATTR const char S_RP_SD_DET[]  = "Detectar SD";
static DRAM_ATTR const char S_SD_FMT[]     = "Formatear SD";
static DRAM_ATTR const char S_SD_HDR[]     = "MICROSD SPI:";

static DRAM_ATTR const char S_DH_TITLE[]   = "DIAGNOSTICO HW";
static DRAM_ATTR const char S_DH_OK[]      = "OK";
static DRAM_ATTR const char S_DH_ERR[]     = "ERR";
static DRAM_ATTR const char S_DH_L_HDR[]   = "BUSES Y HARDWARE";
static DRAM_ATTR const char S_DH_R_HDR[]   = "RENDIMIENTO";
static DRAM_ATTR const char S_DH_B0[]      = "PSRAM 8MB OPI";
static DRAM_ATTR const char S_DH_B1[]      = "I2C CH422G";
static DRAM_ATTR const char S_DH_B2[]      = "Tactil GT911";
static DRAM_ATTR const char S_DH_B3[]      = "Flash 16MB QIO";
static DRAM_ATTR const char S_DH_B4[]      = "SD Card SPI";
static DRAM_ATTR const char S_DH_M0[]      = "SRAM Libre";
static DRAM_ATTR const char S_DH_M1[]      = "DMA Underrun";
static DRAM_ATTR const char S_DH_M2[]      = "Temp CPU";
static DRAM_ATTR const char S_DH_ERRS[]    = " errores";
static DRAM_ATTR const char S_DH_PIX[]     = "Test Pixeles";
static DRAM_ATTR const char S_DH_CAL[]     = "Calibrar Tactil";
static DRAM_ATTR const char S_PIX_HINT[]   = "TEST PIXELES - TOCA PARA CAMBIAR COLOR / SALIR";

/* Clean Consolidated Launcher Labels */
static DRAM_ATTR const char S_A_TERM[]     = "Terminal";
static DRAM_ATTR const char S_A_CALC[]     = "Calculadora";
static DRAM_ATTR const char S_A_CAL[]      = "Calendario";
static DRAM_ATTR const char S_A_SIS[]      = "Sistema";
static DRAM_ATTR const char S_A_NOTES[]    = "Notas";
static DRAM_ATTR const char S_A_FILES[]    = "Archivos";

/* Archivos (MicroSD File Explorer) Strings */
static DRAM_ATTR const char S_FS_NO_SD[]   = "MicroSD no detectada";
static DRAM_ATTR const char S_FS_HINT_SD[] = "Inserta la tarjeta y pulsa Detectar (auto cada 3s)";
static DRAM_ATTR const char S_FS_UP[]      = "Subir";
static DRAM_ATTR const char S_FS_RELOAD[]  = "Recargar";
static DRAM_ATTR const char S_FS_DIR[]     = "DIR";
static DRAM_ATTR const char S_FS_EMPTY[]   = "Carpeta vacia";
static DRAM_ATTR const char S_FS_PICK[]    = "Toca un archivo o carpeta";
static DRAM_ATTR const char S_FS_FLASH[]   = "Flashear OTA";
static DRAM_ATTR const char S_FS_BYTES[]   = "B";
static DRAM_ATTR const char S_FS_MB[]      = "MB";

/* Notas App Strings */
static DRAM_ATTR const char S_NT_HDR[]     = "NOTAS";
static DRAM_ATTR const char S_NT_NEW[]     = "+ Nueva";
static DRAM_ATTR const char S_NT_EMPTY[]   = "Nota vacia. Toca aqui para escribir...";
static DRAM_ATTR const char S_NT_NONE[]    = "Sin notas. Pulsa + Nueva para crear una.";
static DRAM_ATTR const char S_NT_ETITLE[]  = "Titulo";
static DRAM_ATTR const char S_NT_EBODY[]   = "Editar Texto";
static DRAM_ATTR const char S_NT_DEL[]     = "Borrar";
static DRAM_ATTR const char S_NT_HINT[]    = "TOCA TITULO O TEXTO PARA EDITAR (NVS)";
static DRAM_ATTR const char S_NT_HINT_SD[] = "SINCRONIZADO EN NVS + /sdcard/notes";

/* Unified Sistema Control Center Sidebar Tabs */
static DRAM_ATTR const char S_ST_WIFI[]    = "Wi-Fi";
static DRAM_ATTR const char S_ST_BT[]      = "Bluetooth";
static DRAM_ATTR const char S_ST_MON[]     = "Monitor";
static DRAM_ATTR const char S_ST_AJ[]      = "Ajustes";
static DRAM_ATTR const char S_ST_PWR[]     = "Energia";

/* Common Units */
static DRAM_ATTR const char S_SRAM[]       = "SRAM:";
static DRAM_ATTR const char S_PSRAM[]      = "PSRAM:";
static DRAM_ATTR const char S_FPS[]        = "FPS";
static DRAM_ATTR const char S_KB[]         = "K";
static DRAM_ATTR const char S_US[]         = "us";
static DRAM_ATTR const char S_CH[]         = "CH";
static DRAM_ATTR const char S_COLON[]      = ":";
static DRAM_ATTR const char S_SLASH[]      = "/";
static DRAM_ATTR const char S_DOT[]        = ".";
static DRAM_ATTR const char S_PCT[]        = "%";
static DRAM_ATTR const char S_DEG_C[]      = "C";

/* Terminal Strings */
static DRAM_ATTR const char S_TERM_HDR[]   = "metroslash@esp32s3:~$";
static DRAM_ATTR const char S_T_CMD0[]     = "STATUS";
static DRAM_ATTR const char S_T_CMD1[]     = "HEAP";
static DRAM_ATTR const char S_T_CMD2[]     = "WIFI";
static DRAM_ATTR const char S_T_CMD3[]     = "BLE";
static DRAM_ATTR const char S_T_CMD4[]     = "CLEAR";

/* Monitor Strings */
static DRAM_ATTR const char S_M_FPS[]      = "REFRESCO";
static DRAM_ATTR const char S_M_STRIP[]    = "FRANJA PEAK";
static DRAM_ATTR const char S_M_SRAM[]     = "SRAM LIBRE";
static DRAM_ATTR const char S_M_PSRAM[]    = "PSRAM OCTAL";
static DRAM_ATTR const char S_M_TEMP[]     = "TEMP CPU";
static DRAM_ATTR const char S_M_DMA[]      = "DMA ERR:";
static DRAM_ATTR const char S_M_FRAG[]     = "FRAG:";

/* Connectivity Strings */
static DRAM_ATTR const char S_TAB_CONN[]   = "CONEXION";
static DRAM_ATTR const char S_TAB_SPEC[]   = "ESPECTRO";
static DRAM_ATTR const char S_BTN_SCAN[]   = "ESCANEAR";
static DRAM_ATTR const char S_BTN_DISC[]   = "DESCON.";
static DRAM_ATTR const char S_SCANNING[]   = "BUSCANDO...";
static DRAM_ATTR const char S_WIFI_AP[]    = "REDES:";
static DRAM_ATTR const char S_BEST_CH[]    = "MEJOR CH:";
static DRAM_ATTR const char S_OPEN[]       = "OPEN";
static DRAM_ATTR const char S_SEC[]        = "WPA";
static DRAM_ATTR const char S_TAP_CONN[]   = "TOCA UNA RED PARA CONECTAR";
static DRAM_ATTR const char S_NO_APS[]     = "PULSA ESCANEAR PARA BUSCAR REDES 2.4G";
static DRAM_ATTR const char S_IP_LBL[]     = "IP:";
static DRAM_ATTR const char S_NET_OFF[]    = "SIN RED";

static DRAM_ATTR const char S_BT_HDR[]     = "BLE 5.0 (TOCA SIN NOMBRE=GATT / CON NOMBRE=DB)";
static DRAM_ATTR const char S_BT_ON[]      = "APAGAR";
static DRAM_ATTR const char S_BT_OFF[]     = "ENCENDER";
static DRAM_ATTR const char S_BT_SCAN[]    = "BUSCAR";
static DRAM_ATTR const char S_BT_HINT_OFF[]= "BLE APAGADO (0 KB RAM). PULSA ENCENDER.";
static DRAM_ATTR const char S_BT_HINT_ON[] = "PULSA BUSCAR PARA ESCANEAR DISPOSITIVOS";
static DRAM_ATTR const char S_BT_GATT[]    = "GATT";
static DRAM_ATTR const char S_BT_DB[]      = "DB";
static DRAM_ATTR const char S_BT_BLE[]     = "BLE";
static DRAM_ATTR const char S_BT_MFG[]     = "MFG";
static DRAM_ATTR const char S_BT_RAW[]     = "RAW";

/* Ajustes & Energia Strings */
static DRAM_ATTR const char S_AJ_DISP[]    = "PANTALLA Y ZONA HORARIA";
static DRAM_ATTR const char S_AJ_TZ[]      = "ZONA HORARIA:";
static DRAM_ATTR const char S_AJ_NOTIF[]   = "LIMPIAR NOTIFICACIONES";
static DRAM_ATTR const char S_SYS_HW[]     = "HARDWARE Y ARRANQUE";
static DRAM_ATTR const char S_SYS_CPU[]    = "ESP32-S3 240MHz | 16MB QIO | 8MB OPI";
static DRAM_ATTR const char S_SYS_SLOT[]   = "SLOT: ";
static DRAM_ATTR const char S_SYS_BOOT[]   = "BOOTS: ";
static DRAM_ATTR const char S_SYS_CRSH[]   = "CRASH: ";
static DRAM_ATTR const char S_SYS_MAC[]    = "MAC: ";
static DRAM_ATTR const char S_SYS_RST[]    = "RST: ";
static DRAM_ATTR const char S_SYS_BL_ON[]  = "BRILLO: ENCENDIDO";
static DRAM_ATTR const char S_SYS_BL_OFF[] = "BRILLO: APAGADO";
static DRAM_ATTR const char S_SYS_REBOOT[] = "REINICIAR OS";
static DRAM_ATTR const char S_SYS_GO_REC[] = "RECOVERY PRO";
static DRAM_ATTR const char S_SYS_BOOTM[]  = "MODO BOOT / FLASH";
static DRAM_ATTR const char S_SYS_ROLLB[]  = "ROLLBACK OTA";

/* Calculator & Calendar Strings */
static DRAM_ATTR const char S_CALC_LBL[20][4] = {
    "C",   "DEL", "%",  "/",
    "7",   "8",   "9",  "*",
    "4",   "5",   "6",  "-",
    "1",   "2",   "3",  "+",
    "+/-", "0",   ".",  "="
};
static DRAM_ATTR const char S_MONTHS[12][12] = {
    "ENERO", "FEBRERO", "MARZO", "ABRIL", "MAYO", "JUNIO",
    "JULIO", "AGOSTO", "SEPTIEMBRE", "OCTUBRE", "NOVIEMBRE", "DICIEMBRE"
};
static DRAM_ATTR const char S_WDAYS[7][3] = { "LU", "MA", "MI", "JU", "VI", "SA", "DO" };
static DRAM_ATTR const char S_CAL_PREV[]  = "<";
static DRAM_ATTR const char S_CAL_NEXT[]  = ">";
static DRAM_ATTR const char S_CAL_TODAY[] = "HOY";
static DRAM_ATTR const char S_CAL_AUTO[]  = "AUTO TZ";
static DRAM_ATTR const char S_NTP_OK[]    = "SNTP SYNC OK";
static DRAM_ATTR const char S_NTP_LOC[]   = "RELOJ LOCAL";
static DRAM_ATTR const char S_RELOJ[]     = "RELOJ";

/* Touch Calibration Strings */
static DRAM_ATTR const char S_BTN_CORE[]   = "TOCAR AQUI";
static DRAM_ATTR const char S_X[]          = "X:";
static DRAM_ATTR const char S_Y[]          = "Y:";
static DRAM_ATTR const char S_TAPS[]       = "TOQUES:";

/* Notification Shade Strings */
static DRAM_ATTR const char S_SHD_HDR[]    = "NOTIFICACIONES Y CONTROL RAPIDO";
static DRAM_ATTR const char S_SHD_BL[]     = "BRILLO";
static DRAM_ATTR const char S_SHD_WIFI[]   = "WI-FI";
static DRAM_ATTR const char S_SHD_BT[]     = "BLUETOOTH";
static DRAM_ATTR const char S_SHD_REC[]    = "RECOVERY";
static DRAM_ATTR const char S_SHD_NOTIF[]  = "NOTIFICACIONES:";
static DRAM_ATTR const char S_SHD_CLR[]    = "LIMPIAR";
static DRAM_ATTR const char S_SHD_EMPTY[]  = "SIN NOTIFICACIONES";

/* Keyboard Strings */
static DRAM_ATTR const char S_KBD_HDR[]    = "CLAVE WI-FI:";
static DRAM_ATTR const char S_KBD_BLE[]    = "NOMBRE BLE:";
static DRAM_ATTR const char S_KBD_NTIT[]   = "TITULO NOTA:";
static DRAM_ATTR const char S_KBD_NBOD[]   = "TEXTO NOTA:";
static DRAM_ATTR const char S_KBD_R0[11]   = "1234567890";
static DRAM_ATTR const char S_KBD_R1L[11]  = "qwertyuiop";
static DRAM_ATTR const char S_KBD_R1U[11]  = "QWERTYUIOP";
static DRAM_ATTR const char S_KBD_R1S[11]  = "!@#$%^&*()";
static DRAM_ATTR const char S_KBD_R2L[10]  = "asdfghjkl";
static DRAM_ATTR const char S_KBD_R2U[10]  = "ASDFGHJKL";
static DRAM_ATTR const char S_KBD_R2S[10]  = "-_=+[]{}:";
static DRAM_ATTR const char S_KBD_R3L[8]   = "zxcvbnm";
static DRAM_ATTR const char S_KBD_R3U[8]   = "ZXCVBNM";
static DRAM_ATTR const char S_KBD_R3S[8]   = ".,?/;<>";
static DRAM_ATTR const char S_KBD_SHF[]    = "SHF";
static DRAM_ATTR const char S_KBD_DEL[]    = "DEL";
static DRAM_ATTR const char S_KBD_SYM[]    = "SYM";
static DRAM_ATTR const char S_KBD_ABC[]    = "ABC";
static DRAM_ATTR const char S_KBD_SPC[]    = "ESPACIO";
static DRAM_ATTR const char S_KBD_CAN[]    = "CANCEL";
static DRAM_ATTR const char S_KBD_OK[]     = "CONECTAR";
static DRAM_ATTR const char S_KBD_SAVE[]   = "GUARDAR";

/* ============================================================================
 * FAST IRAM HELPERS
 * ============================================================================ */

static inline IRAM_ATTR bool pt_in_rect(const ms_shell_state_t *st, int x, int y, int w, int h)
{
    return st->pressed && !st->drag_active &&
           (int)st->touch_x >= x && (int)st->touch_x < (x + w) &&
           (int)st->touch_y >= y && (int)st->touch_y < (y + h);
}

static inline IRAM_ATTR void draw_two_digit(const gfx_strip_t *s, int x, int y, uint32_t v, uint16_t col, int sc)
{
    char b[3];
    b[0] = (char)('0' + ((v / 10U) % 10U));
    b[1] = (char)('0' + (v % 10U));
    b[2] = '\0';
    gfx_strip_draw_text(s, x, y, b, col, sc);
}

static inline IRAM_ATTR void draw_rbtn(const gfx_strip_t *s, const ms_shell_state_t *st,
                                       int x, int y, int w, int h,
                                       uint16_t bg, uint16_t border, const char *lbl, uint16_t fg, int sc)
{
    if (s->y_end <= y || s->y_start >= (y + h)) return;
    bool down = pt_in_rect(st, x, y, w, h);
    gfx_strip_rrect(s, x, y, w, h, down ? C_SURF_HI : bg, down ? C_SILVER : border);
    int len = 0;
    while (lbl[len]) len++;
    int tw = len * 8 * sc;
    int th = 8 * sc;
    gfx_strip_draw_text(s, x + (w - tw) / 2, y + (h - th) / 2, lbl, fg, sc);
}

/* ============================================================================
 * TOP STATUS BAR
 * ============================================================================ */

static inline IRAM_ATTR void render_top_bar(const gfx_strip_t *s, const ms_shell_state_t *st)
{
    if (st->page == MS_PAGE_SPLASH || st->page == MS_PAGE_SHUTDOWN || st->page == MS_PAGE_PIXEL_TEST) return;
    if (s->y_start > TOP_BAR_H) return;

    gfx_strip_fill_rect(s, 0, 0, DISPLAY_RGB_H_RES, TOP_BAR_H, C_BG);
    gfx_strip_fill_rect(s, 0, TOP_BAR_H, DISPLAY_RGB_H_RES, 1, C_DIVIDER);

    if (st->page == MS_PAGE_RECOVERY) {
        gfx_strip_fill_circle(s, 28, 26, 5, C_AMBER);
        gfx_strip_draw_text(s, 46, 18, S_REC_TITLE, C_WHITE, 2);
        int sx = gfx_strip_draw_text(s, 588, 18, S_RP_SLOT, C_MUTED, 2);
        gfx_strip_draw_text(s, sx, 18, st->slot_label, C_SILVER, 2);
        return;
    }

    if (st->page == MS_PAGE_BOOT_FLASH) {
        gfx_strip_fill_circle(s, 28, 26, 5, C_BLUE);
        gfx_strip_draw_text(s, 46, 18, S_BF_TITLE, C_WHITE, 2);
        gfx_strip_draw_text(s, 636, 18, S_BF_TAG, C_MUTED, 2);
        return;
    }

    if (st->page == MS_PAGE_DIAG_HW) {
        const char *bl = st->diag_from_rec ? S_BACK_REC : S_BACK_SYS;
        gfx_strip_draw_text(s, 24, 18, bl, C_SILVER, 2);
        gfx_strip_draw_text(s, 288, 18, S_DH_TITLE, C_WHITE, 2);
        bool all_ok = st->hw_psram_ok && st->hw_ch422g_ok && st->hw_gt911_ok;
        gfx_strip_fill_circle(s, 722, 26, 5, all_ok ? C_GREEN : C_AMBER);
        gfx_strip_draw_text(s, 738, 18, all_ok ? S_DH_OK : S_DH_ERR, C_SILVER, 2);
        return;
    }

    if (st->page == MS_PAGE_HOME) {
        uint16_t dot = st->wifi.connected ? C_GREEN : (st->wifi.connecting ? C_AMBER : C_GREEN);
        gfx_strip_fill_circle(s, 30, 26, 5, dot);
    } else {
        const char *back_lbl = (st->page == MS_PAGE_APPS) ? S_BACK_HOME :
                               ((st->page == MS_PAGE_CORE_TEST) ? S_BACK_DIAG : S_BACK_APPS);
        bool bdown = pt_in_rect(st, 0, 0, 170, TOP_BAR_H);
        gfx_strip_draw_text(s, 24, 18, back_lbl, bdown ? C_WHITE : C_SILVER, 2);

        uint32_t hh = st->cal.time_valid ? st->cal.clock_hh : ((st->uptime_sec / 3600U) % 100U);
        uint32_t mm = st->cal.time_valid ? st->cal.clock_mm : ((st->uptime_sec / 60U) % 60U);
        draw_two_digit(s, 360, 18, hh, C_WHITE, 2);
        gfx_strip_draw_text(s, 392, 18, S_COLON, C_WHITE, 2);
        draw_two_digit(s, 408, 18, mm, C_WHITE, 2);
    }

    /* Right status icons (24x24 A4 antialiased): Wi-Fi, Bell, Battery */
    gfx_strip_draw_icon_a4(s, 672, 14, &icon_wifi_24, st->wifi.connected ? C_WHITE : C_MUTED);
    gfx_strip_draw_icon_a4(s, 708, 14, &icon_bell_24, C_SILVER);
    if (st->notif_count > 0) {
        gfx_strip_fill_circle(s, 726, 19, 3, C_GREEN);
    }
    gfx_strip_draw_icon_a4(s, 744, 14, &icon_battery_24, C_SILVER);
}

/* ============================================================================
 * ANIMATED ZERO-GLITCH POWER-ON SPLASH & POWER-OFF SHUTDOWN CURTAIN
 * ============================================================================ */

static inline IRAM_ATTR void render_splash(const gfx_strip_t *s, const ms_shell_state_t *st)
{
    int pct = (st->splash_pct > 100) ? 100 : (int)st->splash_pct;

    /* Smooth vertical cinema-iris reveal from solid black during first 20% */
    if (pct < 20) {
        int open_half = (pct * 240) / 20;
        int y_lo = 240 - open_half;
        int y_hi = 240 + open_half;
        if (s->y_end <= y_lo || s->y_start >= y_hi) {
            gfx_strip_clear(s, C_BLACK);
            return;
        }
    }

    gfx_strip_draw_icon_a4(s, 368, 104, &icon_boot_cpu_64, C_SILVER);

    if (s->y_end > 192 && s->y_start < 264) {
        gfx_strip_draw_text(s, 268, 196, S_SPL_TITLE, C_WHITE, 3);
        gfx_strip_draw_text_tracked(s, 336, 238, S_SPL_SUB, C_MUTED, 2, 2);
    }

    if (s->y_end > 288 && s->y_start < 308) {
        int fw = (pct * 260) / 100;
        gfx_strip_fill_rect(s, 270, 292, 260, 10, C_SURF2);
        if (fw > 0) gfx_strip_fill_rect(s, 270, 292, fw, 10, C_GREEN);
    }

    if (s->y_end > 410 && s->y_start < 436) {
        int len = 0;
        while (st->splash_msg[len]) len++;
        int tx = (DISPLAY_RGB_H_RES - len * 16) / 2;
        if (tx < 16) tx = 16;
        gfx_strip_draw_text(s, tx, 414, st->splash_msg, C_MUTED, 2);
    }

    /* Mask outer iris edges cleanly to solid black during opening */
    if (pct < 20) {
        int open_half = (pct * 240) / 20;
        int y_lo = 240 - open_half;
        int y_hi = 240 + open_half;
        if (y_lo > 0) gfx_strip_fill_rect(s, 0, 0, DISPLAY_RGB_H_RES, y_lo, C_BLACK);
        if (y_hi < DISPLAY_RGB_V_RES) gfx_strip_fill_rect(s, 0, y_hi, DISPLAY_RGB_H_RES, DISPLAY_RGB_V_RES - y_hi, C_BLACK);
    }
}

static inline IRAM_ATTR void render_shutdown(const gfx_strip_t *s, const ms_shell_state_t *st)
{
    int pct = (st->shutdown_pct > 100) ? 100 : (int)st->shutdown_pct;
    if (pct >= 96) {
        gfx_strip_clear(s, C_BLACK);
        return;
    }

    /* Smooth vertical cinema-shutter closing from 55%..96% to solid black */
    int shutter_h = (pct > 55) ? (((pct - 55) * 240) / 41) : 0;
    if (shutter_h > 240) shutter_h = 240;
    if (s->y_end <= shutter_h || s->y_start >= (DISPLAY_RGB_V_RES - shutter_h)) {
        gfx_strip_clear(s, C_BLACK);
        return;
    }

    gfx_strip_draw_icon_a4(s, 368, 110, &icon_boot_cpu_64, (pct > 40) ? C_MUTED : C_SILVER);

    if (s->y_end > 196 && s->y_start < 248) {
        gfx_strip_draw_text(s, 268, 200, S_SPL_TITLE, (pct > 45) ? C_SILVER : C_WHITE, 3);
    }

    /* Shrinking amber/emerald power-down bar */
    if (s->y_end > 266 && s->y_start < 288) {
        int rem = (pct < 60) ? (((60 - pct) * 260) / 60) : 0;
        gfx_strip_fill_rect(s, 270, 272, 260, 8, C_SURF2);
        if (rem > 0) {
            int bx = 400 - rem / 2;
            gfx_strip_fill_rect(s, bx, 272, rem, 8, C_AMBER);
        }
    }

    if (s->y_end > 312 && s->y_start < 342) {
        int len = 0;
        while (st->shutdown_msg[len]) len++;
        int tx = (DISPLAY_RGB_H_RES - len * 16) / 2;
        if (tx < 16) tx = 16;
        gfx_strip_draw_text(s, tx, 318, st->shutdown_msg, C_MUTED, 2);
    }

    if (shutter_h > 0) {
        gfx_strip_fill_rect(s, 0, 0, DISPLAY_RGB_H_RES, shutter_h, C_BLACK);
        gfx_strip_fill_rect(s, 0, DISPLAY_RGB_V_RES - shutter_h, DISPLAY_RGB_H_RES, shutter_h, C_BLACK);
    }
}

/* ============================================================================
 * PAGE 0: MINIMALIST HOME CLOCK + "Aplicaciones" PILL
 * ============================================================================ */

static inline IRAM_ATTR void render_home(const gfx_strip_t *s, const ms_shell_state_t *st, int ox)
{
    uint32_t hh = st->cal.time_valid ? st->cal.clock_hh : ((st->uptime_sec / 3600U) % 24U);
    uint32_t mm = st->cal.time_valid ? st->cal.clock_mm : ((st->uptime_sec / 60U) % 60U);

    if (s->y_end > 168 && s->y_start < 246) {
        int bx = 281 + ox;
        gfx_strip_draw_big_digit(s, bx,       170, (uint8_t)((hh / 10U) % 10U), C_WHITE, 3);
        gfx_strip_draw_big_digit(s, bx + 56,  170, (uint8_t)(hh % 10U),         C_WHITE, 3);

        uint16_t cc = (st->uptime_sec & 1U) ? C_WHITE : C_SILVER;
        gfx_strip_fill_circle(s, bx + 119, 194, 5, cc);
        gfx_strip_fill_circle(s, bx + 119, 222, 5, cc);

        gfx_strip_draw_big_digit(s, bx + 134, 170, (uint8_t)((mm / 10U) % 10U), C_WHITE, 3);
        gfx_strip_draw_big_digit(s, bx + 190, 170, (uint8_t)(mm % 10U),         C_WHITE, 3);
    }

    if (s->y_end > 266 && s->y_start < 290) {
        int len = 0;
        while (st->cal.home_date[len]) len++;
        int tw = len * 18;
        int dx = (DISPLAY_RGB_H_RES - tw) / 2 + ox;
        gfx_strip_draw_text_tracked(s, dx, 268, st->cal.home_date, C_MUTED, 2, 2);
    }

    if (s->y_end > 392 && s->y_start < 448) {
        int px = 276 + ox, py = 394, pw = 248, ph = 50;
        bool down = pt_in_rect(st, px, py, pw, ph);
        gfx_strip_rrect(s, px, py, pw, ph, down ? C_SURF_HI : C_SURF, down ? C_SILVER : C_BORDER);
        gfx_strip_draw_icon_a4(s, px + 20, py + 15, &icon_apps_20, C_SILVER);
        gfx_strip_draw_text(s, px + 48, py + 17, S_BTN_APPS, C_WHITE, 2);
    }
}

/* ============================================================================
 * PAGE 1: CLEAN CONSOLIDATED "Aplicaciones" LAUNCHER (Single 3x2 Grid)
 * ============================================================================ */

static inline IRAM_ATTR void draw_launcher_card(const gfx_strip_t *s, const ms_shell_state_t *st,
                                                int x, int y, const gfx_icon_a4_t *icon,
                                                const char *label, bool muted)
{
    int w = 212, h = 152;
    if (s->y_end <= y || s->y_start >= (y + h)) return;

    bool down = !muted && pt_in_rect(st, x, y, w, h);
    gfx_strip_rrect(s, x, y, w, h,
                    down ? C_SURF_HI : (muted ? C_BG : C_SURF),
                    down ? C_SILVER : (muted ? C_DIVIDER : C_BORDER));

    if (icon) {
        gfx_strip_draw_icon_a4(s, x + (w - 40) / 2, y + 34, icon, muted ? C_BORDER : C_SILVER);
    }

    int len = 0;
    while (label[len]) len++;
    int tx = x + (w - len * 16) / 2;
    gfx_strip_draw_text(s, tx, y + 104, label, muted ? C_MUTED : C_WHITE, 2);
}

static inline IRAM_ATTR void render_apps(const gfx_strip_t *s, const ms_shell_state_t *st, int ox)
{
    /* Row 1: Real Native User Apps */
    draw_launcher_card(s, st, 60  + ox, 92,  &icon_terminal_40, S_A_TERM, false);
    draw_launcher_card(s, st, 294 + ox, 92,  &icon_calc_40,     S_A_CALC, false);
    draw_launcher_card(s, st, 528 + ox, 92,  &icon_calendar_40, S_A_CAL,  false);

    /* Row 2: Unified Sistema Control Center + Notas + Archivos */
    draw_launcher_card(s, st, 60  + ox, 266, &icon_settings_40, S_A_SIS,   false);
    draw_launcher_card(s, st, 294 + ox, 266, &icon_notes_40,    S_A_NOTES, false);
    draw_launcher_card(s, st, 528 + ox, 266, &icon_folder_40,   S_A_FILES, false);
}

/* ============================================================================
 * PAGE 2: TERMINAL (Interactive Native Console)
 * ============================================================================ */

static inline IRAM_ATTR void render_terminal(const gfx_strip_t *s, const ms_shell_state_t *st, int ox)
{
    if (s->y_end > 66 && s->y_start < 394) {
        gfx_strip_rrect(s, 20 + ox, 66, 760, 326, C_SURF, C_BORDER);
        gfx_strip_draw_text(s, 36 + ox, 80, S_TERM_HDR, C_GREEN, 2);
        gfx_strip_fill_rect(s, 34 + ox, 104, 732, 1, C_DIVIDER);

        int rows = (st->term_count > MS_TERM_MAX) ? MS_TERM_MAX : st->term_count;
        for (int i = 0; i < rows; i++) {
            int ry = 114 + i * 26;
            if (s->y_end <= ry || s->y_start >= (ry + 20)) continue;
            gfx_strip_draw_text(s, 36 + ox, ry, st->term_lines[i], C_SILVER, 1);
        }
    }

    if (s->y_end > 404 && s->y_start < 456) {
        draw_rbtn(s, st, 20  + ox, 406, 142, 44, C_SURF, C_BORDER, S_T_CMD0, C_GREEN,  2);
        draw_rbtn(s, st, 174 + ox, 406, 142, 44, C_SURF, C_BORDER, S_T_CMD1, C_CYAN,   2);
        draw_rbtn(s, st, 328 + ox, 406, 142, 44, C_SURF, C_BORDER, S_T_CMD2, C_BLUE,   2);
        draw_rbtn(s, st, 482 + ox, 406, 142, 44, C_SURF, C_BORDER, S_T_CMD3, C_SILVER, 2);
        draw_rbtn(s, st, 636 + ox, 406, 144, 44, C_SURF, C_BORDER, S_T_CMD4, C_AMBER,  2);
    }
}

/* ============================================================================
 * PAGE 3: UNIFIED "Sistema" CONTROL CENTER
 *         (Sidebar: Wi-Fi | Bluetooth | Monitor | Ajustes | Energia)
 * ============================================================================ */

static inline IRAM_ATTR void render_sys_wifi(const gfx_strip_t *s, const ms_shell_state_t *st, int px)
{
    /* Sub-tabs: CONEXION | ESPECTRO + ESCANEAR (y = 66..106) */
    if (s->y_end > 64 && s->y_start < 110) {
        draw_rbtn(s, st, px,       66, 168, 40,
                  (st->wifi_subtab == 0) ? C_SURF_HI : C_SURF,
                  (st->wifi_subtab == 0) ? C_SILVER : C_BORDER, S_TAB_CONN, C_WHITE, 2);
        draw_rbtn(s, st, px + 178, 66, 168, 40,
                  (st->wifi_subtab == 1) ? C_SURF_HI : C_SURF,
                  (st->wifi_subtab == 1) ? C_SILVER : C_BORDER, S_TAB_SPEC, C_WHITE, 2);
        draw_rbtn(s, st, px + 402, 66, 182, 40, C_BLUE, C_BLUE,
                  st->wifi.scanning ? S_SCANNING : S_BTN_SCAN, C_WHITE, 2);
    }

    if (st->wifi_subtab == 0) {
        /* Status Card (y = 116..172) */
        if (s->y_end > 114 && s->y_start < 176) {
            gfx_strip_rrect(s, px, 116, 584, 56, C_SURF, st->wifi.connected ? C_GREEN : C_BORDER);
            gfx_strip_draw_text(s, px + 14, 126, st->wifi.status_msg,
                                st->wifi.connected ? C_GREEN : (st->wifi.connecting ? C_AMBER : C_WHITE), 2);
            if (st->wifi.connected) {
                gfx_strip_draw_text(s, px + 14,  150, st->wifi.ssid, C_CYAN, 1);
                gfx_strip_draw_text(s, px + 230, 150, st->wifi.ip,   C_SILVER, 1);
                draw_rbtn(s, st, px + 436, 125, 136, 38, C_SURF2, C_AMBER, S_BTN_DISC, C_AMBER, 2);
            } else {
                gfx_strip_draw_text(s, px + 14, 150, S_TAP_CONN, C_MUTED, 1);
            }
        }
        /* AP List (y = 182..458) */
        if (s->y_end > 180 && s->y_start < 462) {
            gfx_strip_rrect(s, px, 182, 584, 276, C_SURF, C_BORDER);
            if (st->wifi.ap_count == 0) {
                gfx_strip_draw_text(s, px + 36, 310, st->wifi.scanning ? S_SCANNING : S_NO_APS, C_MUTED, 1);
            } else {
                int rows = (st->wifi.ap_count > 7) ? 7 : st->wifi.ap_count;
                for (int i = 0; i < rows; i++) {
                    int ry = 192 + i * 36;
                    if (s->y_end <= ry || s->y_start >= (ry + 32)) continue;
                    const ms_wifi_ap_t *ap = &st->wifi.aps[i];
                    bool down = pt_in_rect(st, px + 10, ry, 564, 32);
                    gfx_strip_fill_rect(s, px + 10, ry, 564, 32, down ? C_SURF_HI : ((i & 1) ? C_BG : C_SURF2));
                    gfx_strip_draw_text(s, px + 18, ry + 8, ap->ssid, C_WHITE, 2);

                    int cx = gfx_strip_draw_text(s, px + 340, ry + 11, S_CH, C_MUTED, 1);
                    gfx_strip_draw_u32(s, cx + 2, ry + 11, ap->channel, C_CYAN, 1);
                    gfx_strip_draw_text(s, px + 392, ry + 11, ap->auth_open ? S_OPEN : S_SEC,
                                        ap->auth_open ? C_AMBER : C_MUTED, 1);

                    int pct = (int)ap->rssi + 100;
                    if (pct < 4) pct = 4;
                    if (pct > 70) pct = 70;
                    uint16_t rc = (ap->rssi > -60) ? C_GREEN : ((ap->rssi > -75) ? C_AMBER : C_ACCENT);
                    gfx_strip_fill_rect(s, px + 448, ry + 12, 54, 8, C_BG);
                    gfx_strip_fill_rect(s, px + 448, ry + 12, (pct * 54) / 70, 8, rc);

                    gfx_strip_draw_char(s, px + 510, ry + 8, '-', C_WHITE, 2);
                    uint32_t abs_r = (ap->rssi < 0) ? (uint32_t)(-ap->rssi) : (uint32_t)ap->rssi;
                    gfx_strip_draw_u32(s, px + 526, ry + 8, abs_r, C_WHITE, 2);
                }
            }
        }
    } else {
        /* 2.4 GHz Spectrum Analyzer */
        if (s->y_end > 114 && s->y_start < 312) {
            gfx_strip_rrect(s, px, 116, 584, 194, C_SURF, C_BORDER);
            int hx = gfx_strip_draw_text(s, px + 14, 128, S_WIFI_AP, C_MUTED, 2);
            gfx_strip_draw_u32(s, hx + 6, 128, st->wifi.ap_count, C_WHITE, 2);
            int bx = gfx_strip_draw_text(s, px + 216, 128, S_BEST_CH, C_MUTED, 2);
            gfx_strip_draw_u32(s, bx + 6, 128, st->wifi.best_channel, C_GREEN, 2);

            for (int ch = 1; ch <= 13; ch++) {
                int cx = px + 16 + (ch - 1) * 43;
                uint8_t load = st->wifi.ch_load[ch];
                int bar_h = (load * 96) / 100;
                uint16_t col = (load < 30) ? C_GREEN : ((load < 65) ? C_AMBER : C_ACCENT);
                gfx_strip_fill_rect(s, cx + 4, 174, 24, 96, C_BG);
                if (bar_h > 0) gfx_strip_fill_rect(s, cx + 4, 174 + (96 - bar_h), 24, bar_h, col);
                gfx_strip_draw_u32(s, cx + 12, 160, st->wifi.ch_count[ch], C_MUTED, 1);
                bool key_ch = (ch == 1 || ch == 6 || ch == 11);
                gfx_strip_draw_u32(s, cx + 8, 280, (uint32_t)ch, key_ch ? C_WHITE : C_MUTED, 1);
            }
        }
        if (s->y_end > 318 && s->y_start < 462) {
            gfx_strip_rrect(s, px, 320, 584, 138, C_SURF, C_BORDER);
            int rows = (st->wifi.ap_count > 4) ? 4 : st->wifi.ap_count;
            for (int i = 0; i < rows; i++) {
                int ry = 330 + i * 30;
                if (s->y_end <= ry || s->y_start >= (ry + 26)) continue;
                const ms_wifi_ap_t *ap = &st->wifi.aps[i];
                gfx_strip_fill_rect(s, px + 10, ry, 564, 25, (i & 1) ? C_BG : C_SURF2);
                gfx_strip_draw_text(s, px + 18, ry + 5, ap->ssid, C_WHITE, 2);
                int cx = gfx_strip_draw_text(s, px + 400, ry + 5, S_CH, C_MUTED, 2);
                gfx_strip_draw_u32(s, cx + 4, ry + 5, ap->channel,
                                   (ap->channel == st->wifi.best_channel) ? C_GREEN : C_ACCENT, 2);
                gfx_strip_draw_char(s, px + 506, ry + 5, '-', C_WHITE, 2);
                uint32_t abs_r = (ap->rssi < 0) ? (uint32_t)(-ap->rssi) : (uint32_t)ap->rssi;
                gfx_strip_draw_u32(s, px + 522, ry + 5, abs_r, C_WHITE, 2);
            }
        }
    }
}

static inline IRAM_ATTR void render_sys_ble(const gfx_strip_t *s, const ms_shell_state_t *st, int px)
{
    /* BLE Control Header (y = 66..140) */
    if (s->y_end > 64 && s->y_start < 144) {
        gfx_strip_rrect(s, px, 66, 584, 74, C_SURF, st->ble.enabled ? C_CYAN : C_BORDER);
        gfx_strip_draw_text(s, px + 14, 78, S_BT_HDR, C_MUTED, 1);
        gfx_strip_draw_text(s, px + 14, 102, st->ble.status_msg, st->ble.enabled ? C_GREEN : C_SILVER, 2);

        draw_rbtn(s, st, px + 294, 88, 136, 40,
                  st->ble.enabled ? C_ACCENT : C_GREEN,
                  st->ble.enabled ? C_ACCENT : C_GREEN,
                  st->ble.enabled ? S_BT_ON : S_BT_OFF,
                  st->ble.enabled ? C_WHITE : C_BG, 2);
        draw_rbtn(s, st, px + 440, 88, 132, 40, C_BLUE, C_BLUE,
                  st->ble.scanning ? S_SCANNING : S_BT_SCAN, C_WHITE, 2);
    }

    /* Device List (y = 152..458) */
    if (s->y_end > 150 && s->y_start < 462) {
        gfx_strip_rrect(s, px, 152, 584, 306, C_SURF, C_BORDER);
        if (!st->ble.enabled) {
            gfx_strip_draw_text(s, px + 60, 294, S_BT_HINT_OFF, C_MUTED, 1);
        } else if (st->ble.dev_count == 0) {
            gfx_strip_draw_text(s, px + 60, 294, st->ble.scanning ? S_SCANNING : S_BT_HINT_ON, C_MUTED, 1);
        } else {
            int rows = (st->ble.dev_count > 8) ? 8 : st->ble.dev_count;
            for (int i = 0; i < rows; i++) {
                int ry = 162 + i * 36;
                if (s->y_end <= ry || s->y_start >= (ry + 32)) continue;
                const ms_ble_dev_t *d = &st->ble.devs[i];
                bool down = pt_in_rect(st, px + 10, ry, 564, 32);
                gfx_strip_fill_rect(s, px + 10, ry, 564, 32, down ? C_SURF_HI : ((i & 1) ? C_BG : C_SURF2));
                uint16_t ncol = (d->name_src == MS_BLE_NAME_CUSTOM || d->name_src == MS_BLE_NAME_GATT) ? C_GREEN :
                                ((d->name_src == MS_BLE_NAME_ADV) ? C_WHITE :
                                ((d->name_src == MS_BLE_NAME_VENDOR) ? C_CYAN : C_MUTED));
                gfx_strip_draw_text(s, px + 18, ry + 8, d->name, ncol, 2);
                gfx_strip_draw_text(s, px + 296, ry + 12, d->addr, C_MUTED, 1);
                const char *src_lbl = (d->name_src == MS_BLE_NAME_CUSTOM) ? S_BT_DB :
                                      ((d->name_src == MS_BLE_NAME_GATT) ? S_BT_GATT :
                                      ((d->name_src == MS_BLE_NAME_ADV) ? S_BT_BLE :
                                      ((d->name_src == MS_BLE_NAME_VENDOR) ? S_BT_MFG : S_BT_RAW)));
                gfx_strip_draw_text(s, px + 440, ry + 8, src_lbl, ncol, 2);

                gfx_strip_draw_char(s, px + 510, ry + 8, '-', C_WHITE, 2);
                uint32_t abs_r = (d->rssi < 0) ? (uint32_t)(-d->rssi) : (uint32_t)d->rssi;
                gfx_strip_draw_u32(s, px + 526, ry + 8, abs_r, C_WHITE, 2);
            }
        }
    }
}

static inline IRAM_ATTR void render_sys_monitor(const gfx_strip_t *s, const ms_shell_state_t *st, int px)
{
    /* Row 1: 2x2 Live Performance Cards (y = 66..344) */
    if (s->y_end > 64 && s->y_start < 194) {
        /* FPS + DMA Underruns */
        gfx_strip_rrect(s, px, 66, 284, 124, C_SURF, C_BORDER);
        gfx_strip_draw_text(s, px + 16, 80, S_M_FPS, C_MUTED, 1);
        int ex = gfx_strip_draw_u32(s, px + 16, 106, st->fps_x10 / 10U, C_GREEN, 3);
        gfx_strip_draw_text(s, ex + 6, 120, S_FPS, C_MUTED, 1);
        ex = gfx_strip_draw_text(s, px + 16, 158, S_M_DMA, C_MUTED, 2);
        gfx_strip_draw_u32(s, ex + 6, 158, st->dma_underruns, (st->dma_underruns == 0) ? C_GREEN : C_ACCENT, 2);

        /* Strip Peak us */
        int c2 = px + 300;
        gfx_strip_rrect(s, c2, 66, 284, 124, C_SURF, C_BORDER);
        gfx_strip_draw_text(s, c2 + 16, 80, S_M_STRIP, C_MUTED, 1);
        ex = gfx_strip_draw_u32(s, c2 + 16, 106, st->peak_strip_us, (st->peak_strip_us < 650U) ? C_GREEN : C_AMBER, 3);
        gfx_strip_draw_text(s, ex + 6, 120, S_US, C_MUTED, 1);
        int sp_w = (int)((st->peak_strip_us * 252U) / 937U);
        if (sp_w > 252) sp_w = 252;
        gfx_strip_fill_rect(s, c2 + 16, 162, 252, 10, C_BG);
        gfx_strip_fill_rect(s, c2 + 16, 162, sp_w, 10, (st->peak_strip_us < 650U) ? C_GREEN : C_AMBER);
    }

    if (s->y_end > 202 && s->y_start < 342) {
        /* SRAM Libre + Fragmentation */
        gfx_strip_rrect(s, px, 204, 284, 134, C_SURF, C_BORDER);
        gfx_strip_draw_text(s, px + 16, 218, S_M_SRAM, C_MUTED, 1);
        int ex = gfx_strip_draw_u32(s, px + 16, 242, st->sram_free_kb, C_CYAN, 3);
        gfx_strip_draw_text(s, ex + 4, 256, S_KB, C_MUTED, 1);
        int fx = gfx_strip_draw_text(s, px + 150, 256, S_M_FRAG, C_MUTED, 1);
        fx = gfx_strip_draw_u32(s, fx + 2, 256, st->sram_frag_pct, (st->sram_frag_pct < 45) ? C_GREEN : C_AMBER, 1);
        gfx_strip_draw_text(s, fx, 256, S_PCT, C_MUTED, 1);
        int sr_w = (int)((st->sram_free_kb * 252U) / 320U);
        if (sr_w > 252) sr_w = 252;
        gfx_strip_fill_rect(s, px + 16, 304, 252, 10, C_BG);
        gfx_strip_fill_rect(s, px + 16, 304, sr_w, 10, C_CYAN);

        /* PSRAM + Die Temp */
        int c2 = px + 300;
        gfx_strip_rrect(s, c2, 204, 284, 134, C_SURF, C_BORDER);
        gfx_strip_draw_text(s, c2 + 16, 218, S_M_PSRAM, C_MUTED, 1);
        ex = gfx_strip_draw_u32(s, c2 + 16, 242, st->psram_free_kb, C_BLUE, 3);
        gfx_strip_draw_text(s, ex + 4, 256, S_KB, C_MUTED, 1);

        int tx = gfx_strip_draw_text(s, c2 + 16, 298, S_M_TEMP, C_MUTED, 2);
        uint32_t ti = (st->temp_c_x10 > 0) ? (uint32_t)(st->temp_c_x10 / 10) : 0U;
        uint32_t tf = (st->temp_c_x10 > 0) ? (uint32_t)(st->temp_c_x10 % 10) : 0U;
        tx = gfx_strip_draw_u32(s, tx + 10, 298, ti, C_AMBER, 2);
        tx = gfx_strip_draw_text(s, tx, 298, S_DOT, C_AMBER, 2);
        tx = gfx_strip_draw_u32(s, tx, 298, tf, C_AMBER, 2);
        gfx_strip_draw_text(s, tx + 4, 298, S_DEG_C, C_AMBER, 2);
    }

    /* Bottom Action: Open full DIAGNOSTICO HW (I2C Probe + Pixel Test + Touch Calibration) */
    if (s->y_end > 356 && s->y_start < 436) {
        draw_rbtn(s, st, px, 360, 584, 68, C_SURF, C_GREEN, S_RP_DIAG, C_GREEN, 2);
    }
}

static inline IRAM_ATTR void render_sys_ajustes(const gfx_strip_t *s, const ms_shell_state_t *st, int px)
{
    if (s->y_end > 64 && s->y_start < 458) {
        gfx_strip_rrect(s, px, 66, 584, 208, C_SURF, C_BORDER);
        gfx_strip_draw_text(s, px + 20, 82, S_AJ_DISP, C_MUTED, 2);

        draw_rbtn(s, st, px + 20, 118, 264, 48, C_SURF2, C_BORDER,
                  st->backlight_on ? S_SYS_BL_ON : S_SYS_BL_OFF, C_WHITE, 1);
        draw_rbtn(s, st, px + 300, 118, 264, 48, C_SURF2, C_BORDER, S_AJ_NOTIF, C_AMBER, 1);

        gfx_strip_draw_text(s, px + 20, 182, S_AJ_TZ, C_MUTED, 2);
        draw_rbtn(s, st, px + 20,  214, 52,  44, C_SURF2, C_BORDER, S_CAL_PREV, C_WHITE, 2);
        gfx_strip_rrect(s, px + 80, 214, 210, 44, C_BG, st->wifi.tz_auto ? C_CYAN : C_BORDER);
        gfx_strip_draw_text(s, px + 96, 228, st->wifi.tz_label, C_WHITE, 2);
        draw_rbtn(s, st, px + 298, 214, 52,  44, C_SURF2, C_BORDER, S_CAL_NEXT, C_WHITE, 2);
        draw_rbtn(s, st, px + 364, 214, 200, 44, st->wifi.tz_auto ? C_BLUE : C_SURF2, C_CYAN, S_CAL_AUTO, C_WHITE, 2);

        /* MicroSD Storage Management Card (y = 288..444) */
        gfx_strip_rrect(s, px, 288, 584, 156, C_SURF, st->sd.mounted ? C_GREEN : C_BORDER);
        int sx = gfx_strip_draw_text(s, px + 20, 306, S_SD_HDR, C_MUTED, 2);
        gfx_strip_draw_text(s, sx + 8, 306, st->sd.status, st->sd.mounted ? C_GREEN : C_AMBER, 2);

        draw_rbtn(s, st, px + 20,  362, 264, 60, C_SURF2,     C_CYAN,      S_RP_SD_DET, C_WHITE,  2);
        draw_rbtn(s, st, px + 300, 362, 264, 60, C_DANGER_BG, C_DANGER_BD, S_SD_FMT,    C_ACCENT, 2);
    }
}

static inline IRAM_ATTR void render_sys_energia(const gfx_strip_t *s, const ms_shell_state_t *st, int px)
{
    /* Hardware & Slot Info Card (y = 66..244) */
    if (s->y_end > 64 && s->y_start < 248) {
        gfx_strip_rrect(s, px, 66, 584, 178, C_SURF, C_BORDER);
        gfx_strip_draw_text(s, px + 18, 82, S_SYS_HW, C_SILVER, 2);
        gfx_strip_draw_text(s, px + 18, 112, S_SYS_CPU, C_MUTED, 1);

        int x = gfx_strip_draw_text(s, px + 18, 136, S_SYS_SLOT, C_MUTED, 2);
        gfx_strip_draw_text(s, x, 136, st->slot_label, C_GREEN, 2);
        x = gfx_strip_draw_text(s, px + 300, 136, S_SYS_RST, C_MUTED, 2);
        gfx_strip_draw_text(s, x, 136, ms_boot_reset_str(st->reset_reason), C_CYAN, 2);

        x = gfx_strip_draw_text(s, px + 18, 168, S_SYS_BOOT, C_MUTED, 2);
        gfx_strip_draw_u32(s, x, 168, st->boot_count, C_WHITE, 2);
        x = gfx_strip_draw_text(s, px + 300, 168, S_SYS_CRSH, C_MUTED, 2);
        gfx_strip_draw_u32(s, x, 168, st->crash_count, (st->crash_count == 0) ? C_GREEN : C_ACCENT, 2);

        x = gfx_strip_draw_text(s, px + 18, 206, S_IP_LBL, C_MUTED, 1);
        gfx_strip_draw_text(s, x + 4, 206, st->wifi.connected ? st->wifi.ip : S_NET_OFF,
                            st->wifi.connected ? C_GREEN : C_MUTED, 1);
        x = gfx_strip_draw_text(s, px + 260, 206, S_SYS_MAC, C_MUTED, 1);
        gfx_strip_draw_text(s, x + 4, 206, st->wifi.mac, C_WHITE, 1);
    }

    /* 2x2 Power & Boot Control Buttons (y = 264..446) */
    if (s->y_end > 260 && s->y_start < 450) {
        draw_rbtn(s, st, px,       266, 284, 78, C_SURF,   C_BLUE,   S_SYS_BOOTM,  C_CYAN,  2);
        draw_rbtn(s, st, px + 300, 266, 284, 78, C_SURF,   C_AMBER,  S_SYS_GO_REC, C_AMBER, 2);
        draw_rbtn(s, st, px,       362, 284, 78, C_SURF,   C_BORDER, S_SYS_ROLLB,  C_WHITE, 2);
        draw_rbtn(s, st, px + 300, 362, 284, 78, C_ACCENT, C_ACCENT, S_SYS_REBOOT, C_WHITE, 2);
    }
}

static inline IRAM_ATTR void render_system_center(const gfx_strip_t *s, const ms_shell_state_t *st, int ox)
{
    /* Left Sidebar (x = 0..186, matching Recovery Pro sleek aesthetic) */
    if (s->y_end > TOP_BAR_H) {
        gfx_strip_fill_rect(s, SYS_SIDE_W, TOP_BAR_H + 1, 1, DISPLAY_RGB_V_RES - TOP_BAR_H, C_DIVIDER);
    }

    const char *tabs[5] = { S_ST_WIFI, S_ST_BT, S_ST_MON, S_ST_AJ, S_ST_PWR };
    const gfx_icon_a4_t *tics[5] = {
        &icon_wifi_24, &icon_apps_20, &icon_apps_20, &icon_refresh_20, &icon_battery_24
    };
    for (int i = 0; i < 5; i++) {
        int ty = 68 + i * 68;
        if (s->y_end <= ty || s->y_start >= (ty + 58)) continue;
        bool act = (st->sys_tab == (uint8_t)i);
        if (act) {
            gfx_strip_fill_rect(s, 0, ty, SYS_SIDE_W, 58, C_SIDE_ACT);
            gfx_strip_fill_rect(s, 0, ty, 4, 58, C_GREEN);
        }
        gfx_strip_draw_icon_a4(s, 14, ty + 17, tics[i], act ? C_WHITE : C_MUTED);
        gfx_strip_draw_text(s, 44, ty + 21, tabs[i], act ? C_WHITE : C_MUTED, 2);
    }

    /* Right Panel Content (x = 200..784) */
    int px = 200 + ox;
    switch (st->sys_tab) {
        case 0: render_sys_wifi(s, st, px);    break;
        case 1: render_sys_ble(s, st, px);     break;
        case 2: render_sys_monitor(s, st, px); break;
        case 3: render_sys_ajustes(s, st, px); break;
        default: render_sys_energia(s, st, px); break;
    }
}

/* ============================================================================
 * SCREEN 2: MODO BOOT / FLASH + LIVE WEB OTA + MANUAL REBOOT
 * ============================================================================ */

static inline IRAM_ATTR void render_boot_flash(const gfx_strip_t *s, const ms_shell_state_t *st, int ox)
{
    gfx_strip_draw_icon_a4(s, 376 + ox, 98, &icon_chip_dl_48, C_SILVER);

    if (s->y_end > 160 && s->y_start < 306) {
        gfx_strip_draw_text(s, 184 + ox, 166, S_BF_WAIT, C_WHITE, 3);
        gfx_strip_draw_text(s, 132 + ox, 208, S_BF_SUB, C_MUTED, 2);

        if (st->ota_web.url[0] != '\0') {
            int len = 0;
            while (st->ota_web.url[len]) len++;
            int sc = (len > 26) ? 1 : 2;
            int ux = (DISPLAY_RGB_H_RES - len * 8 * sc) / 2 + ox;
            gfx_strip_draw_text(s, ux, 244, st->ota_web.url, C_CYAN, sc);
        }
        if (st->ota_web.status[0] != '\0') {
            int len = 0;
            while (st->ota_web.status[len]) len++;
            int sx = (DISPLAY_RGB_H_RES - len * 8) / 2 + ox;
            gfx_strip_draw_text(s, sx, 274, st->ota_web.status,
                                st->ota_web.done_ok ? C_GREEN : C_SILVER, 1);
        }
    }

    if ((st->ota_web.flashing || st->ota_web.done_ok) && s->y_end > 292 && s->y_start < 314) {
        int fw = ((int)st->ota_web.progress_pct * 320) / 100;
        gfx_strip_fill_rect(s, 240 + ox, 296, 320, 10, C_SURF2);
        if (fw > 0) gfx_strip_fill_rect(s, 240 + ox, 296, fw, 10, C_GREEN);
    }

    /* 3 Interactive Pill Buttons (y = 326..376) */
    if (s->y_end > 322 && s->y_start < 380) {
        draw_rbtn(s, st, 98  + ox, 326, 194, 50, C_SURF, C_GREEN,  S_BF_B0, C_WHITE, 2);
        draw_rbtn(s, st, 304 + ox, 326, 206, 50, C_SURF, C_AMBER,  S_BF_B1, C_WHITE, 2);
        draw_rbtn(s, st, 522 + ox, 326, 180, 50, C_SURF, C_ACCENT, S_BF_B2, C_WHITE, 2);
    }

    if (s->y_end > 432 && s->y_start < 454) {
        gfx_strip_draw_text(s, 138 + ox, 438, S_BF_FOOT, C_MUTED, 1);
    }
}

/* ============================================================================
 * SCREEN 3: RECOVERY PRO SIDEBAR + 2x2 CARDS
 * ============================================================================ */

static inline IRAM_ATTR void draw_rec_card(const gfx_strip_t *s, const ms_shell_state_t *st,
                                           int x, int y, const gfx_icon_a4_t *ic,
                                           const char *title, const char *sub, bool danger)
{
    int w = 256, h = 148;
    if (s->y_end <= y || s->y_start >= (y + h)) return;
    bool down = pt_in_rect(st, x, y, w, h);
    uint16_t bg = down ? C_SURF_HI : (danger ? C_DANGER_BG : C_SURF);
    uint16_t bd = down ? C_WHITE   : (danger ? C_DANGER_BD : C_BORDER);
    gfx_strip_rrect(s, x, y, w, h, bg, bd);
    if (ic) gfx_strip_draw_icon_a4(s, x + 20, y + 20, ic, danger ? C_ACCENT : C_SILVER);
    gfx_strip_draw_text(s, x + 20, y + 74, title, C_WHITE, 2);
    gfx_strip_draw_text(s, x + 20, y + 106, sub, C_MUTED, 1);
}

static inline IRAM_ATTR void render_recovery_pro(const gfx_strip_t *s, const ms_shell_state_t *st)
{
    if (s->y_end > TOP_BAR_H) {
        gfx_strip_fill_rect(s, 216, TOP_BAR_H + 1, 1, DISPLAY_RGB_V_RES - TOP_BAR_H, C_DIVIDER);
    }

    const char *tabs[4] = { S_RP_T0, S_RP_T1, S_RP_T2, S_RP_T3 };
    const gfx_icon_a4_t *tics[4] = { &icon_apps_20, &icon_dl_20, &icon_apps_20, &icon_battery_24 };
    for (int i = 0; i < 4; i++) {
        int ty = 74 + i * 62;
        if (s->y_end <= ty || s->y_start >= (ty + 54)) continue;
        bool act = (st->rec_tab == (uint8_t)i);
        if (act) {
            gfx_strip_fill_rect(s, 0, ty, 216, 54, C_SIDE_ACT);
            gfx_strip_fill_rect(s, 0, ty, 4, 54, C_WHITE);
        }
        gfx_strip_draw_icon_a4(s, 18, ty + 15, tics[i], act ? C_WHITE : C_MUTED);
        gfx_strip_draw_text(s, 50, ty + 19, tabs[i], act ? C_WHITE : C_MUTED, 2);
    }

    if (st->rec_tab == 0) {
        draw_rec_card(s, st, 244, 92,  &icon_swap_32,  S_RP_C0, S_RP_C0S, false);
        draw_rec_card(s, st, 518, 92,  &icon_sd_32,    S_RP_C1, S_RP_C1S, false);
        draw_rec_card(s, st, 244, 258, &icon_log_32,   S_RP_C2, S_RP_C2S, false);
        draw_rec_card(s, st, 518, 258, &icon_trash_32, S_RP_C3, S_RP_C3S, true);
    } else if (st->rec_tab == 1) {
        if (s->y_end > 90 && s->y_start < 410) {
            draw_rbtn(s, st, 244, 92,  530, 68, C_SURF,      C_BLUE,      S_BF_TITLE,  C_WHITE,  2);
            draw_rbtn(s, st, 244, 174, 530, 68, C_SURF,      C_GREEN,     S_RP_SD_FW,  C_GREEN,  2);
            draw_rbtn(s, st, 244, 256, 530, 68, C_DANGER_BG, C_DANGER_BD, S_RP_SD_FMT, C_ACCENT, 2);
            draw_rbtn(s, st, 244, 338, 530, 62, C_SURF,      C_CYAN,      S_RP_SD_DET, C_CYAN,   2);
        }
    } else if (st->rec_tab == 2) {
        if (s->y_end > 90 && s->y_start < 410) {
            gfx_strip_rrect(s, 244, 92, 530, 124, C_SURF, C_BORDER);
            gfx_strip_draw_text(s, 264, 110, st->coredump_msg, C_AMBER, 2);
            int sx = gfx_strip_draw_text(s, 264, 152, S_SRAM, C_MUTED, 2);
            sx = gfx_strip_draw_u32(s, sx + 4, 152, st->sram_free_kb, C_GREEN, 2);
            gfx_strip_draw_text(s, sx, 152, S_KB, C_GREEN, 2);
            int px = gfx_strip_draw_text(s, 484, 152, S_PSRAM, C_MUTED, 2);
            px = gfx_strip_draw_u32(s, px + 4, 152, st->psram_free_kb, C_BLUE, 2);
            gfx_strip_draw_text(s, px, 152, S_KB, C_BLUE, 2);

            draw_rbtn(s, st, 244, 236, 530, 68, C_SURF, C_GREEN,  S_RP_DIAG, C_GREEN, 2);
            draw_rbtn(s, st, 244, 322, 256, 62, C_SURF, C_BORDER, S_DH_PIX,  C_WHITE, 2);
            draw_rbtn(s, st, 518, 322, 256, 62, C_SURF, C_BORDER, S_DH_CAL,  C_WHITE, 2);
        }
    } else {
        if (s->y_end > 90 && s->y_start < 380) {
            draw_rbtn(s, st, 244, 96,  530, 68, C_SURF,   C_BORDER,
                      st->backlight_on ? S_SYS_BL_ON : S_SYS_BL_OFF, C_WHITE, 2);
            draw_rbtn(s, st, 244, 182, 530, 68, C_GREEN,  C_GREEN,  S_BF_B0,      C_BG,    2);
            draw_rbtn(s, st, 244, 268, 530, 68, C_ACCENT, C_ACCENT, S_SYS_REBOOT, C_WHITE, 2);
        }
    }

    if (s->y_end > 442 && s->y_start < 462) {
        gfx_strip_draw_text(s, 244, 446, st->sd.status, st->sd.mounted ? C_GREEN : C_AMBER, 1);
        gfx_strip_draw_text(s, 486, 446, S_RP_FOOT, C_MUTED, 1);
    }
}

/* ============================================================================
 * SCREEN 4: DIAGNOSTICO HW + TEST PIXELES + CALIBRAR TACTIL
 * ============================================================================ */

static inline IRAM_ATTR void draw_hw_row(const gfx_strip_t *s, int x, int y, const char *name, bool ok)
{
    if (s->y_end <= y || s->y_start >= (y + 30)) return;
    gfx_strip_fill_circle(s, x + 6, y + 14, 3, C_MUTED);
    gfx_strip_draw_text(s, x + 20, y + 6, name, C_SILVER, 2);
    gfx_strip_rrect(s, x + 266, y, 52, 28, ok ? C_GREEN : C_ACCENT, ok ? C_GREEN : C_ACCENT);
    gfx_strip_draw_text(s, x + 276, y + 6, ok ? S_DH_OK : S_DH_ERR, C_BG, 2);
}

static inline IRAM_ATTR void render_diag_hw(const gfx_strip_t *s, const ms_shell_state_t *st, int ox)
{
    if (s->y_end > 82 && s->y_start < 430) {
        gfx_strip_rrect(s, 28 + ox, 84, 360, 342, C_SURF, C_BORDER);
        gfx_strip_draw_text(s, 48 + ox, 102, S_DH_L_HDR, C_WHITE, 2);
        gfx_strip_fill_rect(s, 48 + ox, 134, 320, 1, C_DIVIDER);

        draw_hw_row(s, 48 + ox, 156, S_DH_B0, st->hw_psram_ok);
        draw_hw_row(s, 48 + ox, 202, S_DH_B1, st->hw_ch422g_ok);
        draw_hw_row(s, 48 + ox, 248, S_DH_B2, st->hw_gt911_ok);
        draw_hw_row(s, 48 + ox, 294, S_DH_B3, true);
        draw_hw_row(s, 48 + ox, 340, S_DH_B4, st->sd.mounted);

        gfx_strip_rrect(s, 412 + ox, 84, 360, 342, C_SURF, C_BORDER);
        gfx_strip_draw_text(s, 432 + ox, 102, S_DH_R_HDR, C_WHITE, 2);
        gfx_strip_fill_rect(s, 432 + ox, 134, 320, 1, C_DIVIDER);

        uint32_t sram_pct = (st->sram_free_kb * 100U) / 320U;
        if (sram_pct > 100U) sram_pct = 100U;
        gfx_strip_draw_text(s, 432 + ox, 154, S_DH_M0, C_MUTED, 2);
        int spx = gfx_strip_draw_u32(s, 696 + ox, 154, sram_pct, C_WHITE, 2);
        gfx_strip_draw_text(s, spx, 154, S_PCT, C_WHITE, 2);
        gfx_strip_fill_rect(s, 432 + ox, 182, 320, 10, C_SURF2);
        gfx_strip_fill_rect(s, 432 + ox, 182, (int)((sram_pct * 320U) / 100U), 10, C_GREEN);

        gfx_strip_draw_text(s, 432 + ox, 212, S_DH_M1, C_MUTED, 2);
        int ux = gfx_strip_draw_u32(s, 614 + ox, 212, st->dma_underruns,
                                    (st->dma_underruns == 0) ? C_WHITE : C_ACCENT, 2);
        gfx_strip_draw_text(s, ux, 212, S_DH_ERRS, C_SILVER, 2);
        gfx_strip_fill_rect(s, 432 + ox, 240, 320, 10, C_SURF2);
        if (st->dma_underruns > 0) {
            gfx_strip_fill_rect(s, 432 + ox, 240, 120, 10, C_ACCENT);
        }

        uint32_t ti = (st->temp_c_x10 > 0) ? (uint32_t)(st->temp_c_x10 / 10) : 0U;
        gfx_strip_draw_text(s, 432 + ox, 270, S_DH_M2, C_MUTED, 2);
        int tx = gfx_strip_draw_u32(s, 696 + ox, 270, ti, C_WHITE, 2);
        gfx_strip_draw_text(s, tx + 4, 270, S_DEG_C, C_WHITE, 2);
        int tw = (int)((ti * 320U) / 90U);
        if (tw > 320) tw = 320;
        gfx_strip_fill_rect(s, 432 + ox, 298, 320, 10, C_SURF2);
        gfx_strip_fill_rect(s, 432 + ox, 298, tw, 10, (ti < 65U) ? C_GREEN : C_AMBER);

        draw_rbtn(s, st, 432 + ox, 350, 152, 52, C_SURF2, C_BORDER, S_DH_PIX, C_WHITE, 1);
        draw_rbtn(s, st, 596 + ox, 350, 156, 52, C_SURF2, C_BORDER, S_DH_CAL, C_WHITE, 1);
    }
}

static inline IRAM_ATTR void render_pixel_test(const gfx_strip_t *s, const ms_shell_state_t *st)
{
    static DRAM_ATTR const uint16_t pcols[5] = {
        GFX_RGB565(255, 0, 0),
        GFX_RGB565(0, 255, 0),
        GFX_RGB565(0, 0, 255),
        GFX_RGB565(255, 255, 255),
        GFX_RGB565(0, 0, 0),
    };
    gfx_strip_clear(s, pcols[st->pixel_step % 5U]);
    if (s->y_end > 440 && s->y_start < 470) {
        gfx_strip_draw_text(s, 210, 448, S_PIX_HINT, (st->pixel_step == 3) ? C_BG : C_WHITE, 1);
    }
}

static inline IRAM_ATTR void render_tactil(const gfx_strip_t *s, const ms_shell_state_t *st, int ox)
{
    int by = 122, bh = 226;
    if (s->y_end > by && s->y_start < (by + bh)) {
        uint16_t fill   = s_test_colors[st->btn_color_idx % 5U];
        uint16_t border = st->pressed ? C_WHITE : C_BORDER;
        gfx_strip_rrect(s, 180 + ox, by, 440, bh, fill, border);

        gfx_strip_draw_text(s, 280 + ox, by + 34, S_BTN_CORE, C_WHITE, 3);

        int cx = gfx_strip_draw_text(s, 276 + ox, by + 102, S_X, C_SILVER, 2);
        gfx_strip_draw_u32(s, cx + 6, by + 102, st->has_touch ? st->touch_x : 0U, C_WHITE, 2);
        cx = gfx_strip_draw_text(s, 420 + ox, by + 102, S_Y, C_SILVER, 2);
        gfx_strip_draw_u32(s, cx + 6, by + 102, st->has_touch ? st->touch_y : 0U, C_WHITE, 2);

        int tx = gfx_strip_draw_text(s, 316 + ox, by + 148, S_TAPS, C_SILVER, 2);
        gfx_strip_draw_u32(s, tx + 8, by + 148, st->tap_count, C_GREEN, 2);
    }
}

/* ============================================================================
 * CALCULADORA & CALENDARIO
 * ============================================================================ */

static inline IRAM_ATTR void render_calc(const gfx_strip_t *s, const ms_shell_state_t *st, int ox)
{
    if (s->y_end > 66 && s->y_start < 168) {
        gfx_strip_rrect(s, 110 + ox, 68, 580, 96, C_SURF, C_BORDER);
        if (st->calc.expr[0] != '\0') {
            int elen = 0;
            while (st->calc.expr[elen]) elen++;
            int ex = 672 + ox - elen * 16;
            if (ex < 128 + ox) ex = 128 + ox;
            gfx_strip_draw_text(s, ex, 80, st->calc.expr, C_MUTED, 2);
        }
        int dlen = 0;
        while (st->calc.display[dlen]) dlen++;
        int sc = (dlen > 14) ? 2 : ((dlen > 10) ? 3 : 4);
        int dx = 672 + ox - dlen * 8 * sc;
        if (dx < 128 + ox) dx = 128 + ox;
        gfx_strip_draw_text(s, dx, 112, st->calc.display, st->calc.error ? C_ACCENT : C_WHITE, sc);
    }

    if (s->y_end > 176 && s->y_start < 454) {
        for (int r = 0; r < 5; r++) {
            int ky = 178 + r * 55;
            if (s->y_end <= ky || s->y_start >= (ky + 48)) continue;
            for (int c = 0; c < 4; c++) {
                int idx = r * 4 + c;
                int kx = 110 + ox + c * 147;
                bool is_eq = (idx == 19);
                bool is_op = (c == 3 && !is_eq);
                bool is_fn = (r == 0 && c < 3);
                uint16_t bg = is_eq ? C_GREEN : (is_op ? C_SURF2 : (is_fn ? C_SURF2 : C_SURF));
                uint16_t bd = is_eq ? C_GREEN : (is_op ? C_SILVER : C_BORDER);
                uint16_t fg = is_eq ? C_BG : (is_op ? C_AMBER : (is_fn ? C_CYAN : C_WHITE));
                draw_rbtn(s, st, kx, ky, 139, 48, bg, bd, S_CALC_LBL[idx], fg, 2);
            }
        }
    }
}

static inline IRAM_ATTR void render_calendar(const gfx_strip_t *s, const ms_shell_state_t *st, int ox)
{
    if (s->y_end > 66 && s->y_start < 454) {
        gfx_strip_rrect(s, 20 + ox, 68, 250, 382, C_SURF, C_BORDER);
        gfx_strip_draw_text(s, 38 + ox, 86, S_RELOJ, C_MUTED, 2);

        uint32_t hh = st->cal.time_valid ? st->cal.clock_hh : ((st->uptime_sec / 3600U) % 24U);
        uint32_t mm = st->cal.time_valid ? st->cal.clock_mm : ((st->uptime_sec / 60U) % 60U);
        uint32_t ss = st->cal.time_valid ? st->cal.clock_ss : (st->uptime_sec % 60U);

        draw_two_digit(s, 38 + ox, 128, hh, C_WHITE, 4);
        gfx_strip_draw_text(s, 110 + ox, 128, S_COLON, (ss & 1U) ? C_GREEN : C_MUTED, 4);
        draw_two_digit(s, 142 + ox, 128, mm, C_WHITE, 4);
        draw_two_digit(s, 122 + ox, 182, ss, C_CYAN, 2);

        draw_two_digit(s, 54 + ox, 232, st->cal.today_day, C_WHITE, 2);
        gfx_strip_draw_text(s, 86 + ox, 232, S_SLASH, C_MUTED, 2);
        draw_two_digit(s, 102 + ox, 232, st->cal.today_month, C_WHITE, 2);
        gfx_strip_draw_text(s, 134 + ox, 232, S_SLASH, C_MUTED, 2);
        gfx_strip_draw_u32(s, 150 + ox, 232, (uint32_t)st->cal.today_year, C_WHITE, 2);

        gfx_strip_rrect(s, 32 + ox, 274, 226, 32, C_BG, st->cal.time_valid ? C_GREEN : C_AMBER);
        gfx_strip_draw_text(s, 48 + ox, 282, st->cal.time_valid ? S_NTP_OK : S_NTP_LOC,
                            st->cal.time_valid ? C_GREEN : C_AMBER, 2);

        draw_rbtn(s, st, 32  + ox, 318, 40, 40, C_SURF2, C_BORDER, S_CAL_PREV, C_WHITE, 2);
        gfx_strip_rrect(s, 76 + ox, 318, 138, 40, C_BG, C_BORDER);
        gfx_strip_draw_text(s, 84 + ox, 330, st->wifi.tz_label, C_WHITE, 2);
        draw_rbtn(s, st, 218 + ox, 318, 40, 40, C_SURF2, C_BORDER, S_CAL_NEXT, C_WHITE, 2);

        draw_rbtn(s, st, 32  + ox, 372, 122, 48, st->wifi.tz_auto ? C_BLUE : C_SURF2, C_CYAN, S_CAL_AUTO, C_WHITE, 2);
        draw_rbtn(s, st, 162 + ox, 372, 96,  48, C_SURF2, C_BORDER, S_CAL_TODAY, C_WHITE, 2);

        gfx_strip_rrect(s, 286 + ox, 68, 494, 382, C_SURF, C_BORDER);
        if (s->y_end > 76 && s->y_start < 124) {
            draw_rbtn(s, st, 302 + ox, 80, 56, 38, C_SURF2, C_BORDER, S_CAL_PREV, C_WHITE, 2);
            draw_rbtn(s, st, 708 + ox, 80, 56, 38, C_SURF2, C_BORDER, S_CAL_NEXT, C_WHITE, 2);
            int m_idx = (st->cal.view_month >= 1 && st->cal.view_month <= 12) ? (st->cal.view_month - 1) : 0;
            int mx = gfx_strip_draw_text(s, 396 + ox, 90, S_MONTHS[m_idx], C_WHITE, 2);
            gfx_strip_draw_u32(s, mx + 14, 90, (uint32_t)st->cal.view_year, C_SILVER, 2);
        }
        if (s->y_end > 130 && s->y_start < 156) {
            for (int c = 0; c < 7; c++) {
                int cx = 302 + ox + c * 68;
                gfx_strip_draw_text(s, cx + 18, 134, S_WDAYS[c], (c >= 5) ? C_AMBER : C_MUTED, 2);
            }
        }
        if (s->y_end > 162 && s->y_start < 436) {
            bool same_ym = (st->cal.view_year == st->cal.today_year &&
                            st->cal.view_month == st->cal.today_month);
            for (int r = 0; r < 6; r++) {
                int cy = 164 + r * 44;
                if (s->y_end <= cy || s->y_start >= (cy + 38)) continue;
                for (int c = 0; c < 7; c++) {
                    int day = r * 7 + c - (int)st->cal.first_wday + 1;
                    if (day < 1 || day > (int)st->cal.days_in_month) continue;
                    int cx = 302 + ox + c * 68;
                    bool is_today = (same_ym && day == (int)st->cal.today_day);
                    gfx_strip_rrect(s, cx, cy, 58, 38, is_today ? C_GREEN : C_BG, is_today ? C_GREEN : C_DIVIDER);
                    int tx = cx + ((day < 10) ? 21 : 13);
                    gfx_strip_draw_u32(s, tx, cy + 11, (uint32_t)day,
                                       is_today ? C_BG : ((c >= 5) ? C_AMBER : C_WHITE), 2);
                }
            }
        }
    }
}

/* ============================================================================
 * PAGE 13: NOTAS (Persistent Native NVS Notes App)
 * ============================================================================ */

static inline IRAM_ATTR void render_notes(const gfx_strip_t *s, const ms_shell_state_t *st, int ox)
{
    /* Left Sidebar (x = 0..236) */
    if (s->y_end > TOP_BAR_H) {
        gfx_strip_fill_rect(s, 236, TOP_BAR_H + 1, 1, DISPLAY_RGB_V_RES - TOP_BAR_H, C_DIVIDER);
    }

    if (s->y_end > 60 && s->y_start < 104) {
        gfx_strip_draw_text(s, 14, 72, S_NT_HDR, C_SILVER, 2);
        draw_rbtn(s, st, 114, 62, 112, 36, C_GREEN, C_GREEN, S_NT_NEW, C_BG, 1);
    }

    int cnt = (st->notes.count > MS_NOTES_MAX) ? MS_NOTES_MAX : (int)st->notes.count;
    for (int i = 0; i < cnt; i++) {
        int ny = 108 + i * 58;
        if (s->y_end <= ny || s->y_start >= (ny + 52)) continue;
        bool act = (st->notes.selected == (uint8_t)i);
        bool down = pt_in_rect(st, 8, ny, 220, 52);
        gfx_strip_rrect(s, 8, ny, 220, 52, down ? C_SURF_HI : (act ? C_SIDE_ACT : C_SURF),
                        act ? C_GREEN : C_BORDER);
        if (act) {
            gfx_strip_fill_rect(s, 8, ny + 8, 4, 36, C_GREEN);
        }
        /* Draw up to 12 chars of title at scale 2 (or 22 chars at scale 1) */
        char tbuf[18];
        int j = 0;
        while (j < 17 && st->notes.items[i].title[j]) {
            tbuf[j] = st->notes.items[i].title[j];
            j++;
        }
        tbuf[j] = '\0';
        gfx_strip_draw_text(s, 20, ny + 10, tbuf, act ? C_WHITE : C_SILVER, 1);
        gfx_strip_draw_text(s, 20, ny + 30, st->notes.items[i].date, C_MUTED, 1);
    }

    /* Right Note Viewer / Editor Panel (x = 250..784) */
    int px = 250 + ox;
    if (cnt == 0) {
        if (s->y_end > 180 && s->y_start < 300) {
            gfx_strip_rrect(s, px, 180, 534, 110, C_SURF, C_BORDER);
            gfx_strip_draw_text(s, px + 60, 228, S_NT_NONE, C_MUTED, 1);
        }
        return;
    }

    uint8_t sel = (st->notes.selected < cnt) ? st->notes.selected : 0;
    const ms_note_item_t *nt = &st->notes.items[sel];

    /* Top Title Card (y = 62..126) */
    if (s->y_end > 60 && s->y_start < 130) {
        bool tdown = pt_in_rect(st, px, 62, 534, 64);
        gfx_strip_rrect(s, px, 62, 534, 64, tdown ? C_SURF_HI : C_SURF, C_BORDER);
        gfx_strip_draw_text(s, px + 16, 74, nt->title, C_WHITE, 2);
        gfx_strip_draw_text(s, px + 16, 104, nt->date, C_CYAN, 1);
        gfx_strip_draw_text(s, px + 170, 104, st->sd.mounted ? S_NT_HINT_SD : S_NT_HINT,
                            st->sd.mounted ? C_GREEN : C_MUTED, 1);
    }

    /* Wrapped Body Card (y = 136..394) */
    if (s->y_end > 134 && s->y_start < 398) {
        bool bdown = pt_in_rect(st, px, 136, 534, 258);
        gfx_strip_rrect(s, px, 136, 534, 258, bdown ? C_SURF_HI : C_SURF, C_BORDER);
        if (nt->body[0] == '\0') {
            gfx_strip_draw_text(s, px + 24, 252, S_NT_EMPTY, C_MUTED, 1);
        } else {
            /* Fast IRAM word-wrap into lines of up to 31 chars @ scale 2 (496 px width) */
            const char *p = nt->body;
            for (int line = 0; line < 7 && *p != '\0'; line++) {
                char lbuf[32];
                int n = 0;
                int last_sp = -1;
                while (n < 31 && p[n] != '\0') {
                    if (p[n] == ' ') last_sp = n;
                    n++;
                }
                int take = n;
                if (p[n] != '\0' && last_sp > 10) {
                    take = last_sp;
                }
                for (int k = 0; k < take; k++) lbuf[k] = p[k];
                lbuf[take] = '\0';
                int ly = 154 + line * 32;
                if (s->y_end > ly && s->y_start < (ly + 20)) {
                    gfx_strip_draw_text(s, px + 18, ly, lbuf, C_SILVER, 2);
                }
                p += take;
                while (*p == ' ') p++;
            }
        }
    }

    /* Bottom Action Buttons (y = 406..454) */
    if (s->y_end > 404 && s->y_start < 458) {
        draw_rbtn(s, st, px,       406, 152, 48, C_SURF,      C_BORDER,    S_NT_ETITLE, C_WHITE,  2);
        draw_rbtn(s, st, px + 164, 406, 224, 48, C_SURF,      C_GREEN,     S_NT_EBODY,  C_GREEN,  2);
        draw_rbtn(s, st, px + 400, 406, 134, 48, C_DANGER_BG, C_DANGER_BD, S_NT_DEL,    C_ACCENT, 2);
    }
}

/* ============================================================================
 * PAGE 14: ARCHIVOS (Native MicroSD FATFS Explorer + Text Preview + SD OTA)
 * ============================================================================ */

static inline IRAM_ATTR void render_files(const gfx_strip_t *s, const ms_shell_state_t *st, int ox)
{
    if (!st->sd.mounted) {
        if (s->y_end > 110 && s->y_start < 388) {
            gfx_strip_rrect(s, 120 + ox, 118, 560, 264, C_SURF, C_BORDER);
            gfx_strip_draw_icon_a4(s, 384 + ox, 142, &icon_sd_32, C_AMBER);
            gfx_strip_draw_text(s, 236 + ox, 194, S_FS_NO_SD, C_WHITE, 2);
            gfx_strip_draw_text(s, 200 + ox, 232, S_FS_HINT_SD, C_MUTED, 1);
            draw_rbtn(s, st, 152 + ox, 292, 236, 56, C_BLUE,      C_BLUE,      S_RP_SD_DET, C_WHITE,  2);
            draw_rbtn(s, st, 412 + ox, 292, 236, 56, C_DANGER_BG, C_DANGER_BD, S_SD_FMT,    C_ACCENT, 2);
        }
        return;
    }

    /* Top Path & Capacity Bar (y = 60..100) */
    if (s->y_end > 58 && s->y_start < 104) {
        gfx_strip_rrect(s, 16 + ox, 60, 420, 40, C_SURF, C_BORDER);
        gfx_strip_draw_text(s, 28 + ox, 72, st->fs.cur_path, C_CYAN, 2);

        bool in_sub = (st->fs.cur_path[7] == '/'); /* deeper than "/sdcard" */
        draw_rbtn(s, st, 446 + ox, 60, 100, 40, in_sub ? C_SURF2 : C_BG,
                  in_sub ? C_SILVER : C_DIVIDER, S_FS_UP, in_sub ? C_WHITE : C_MUTED, 2);
        draw_rbtn(s, st, 554 + ox, 60, 118, 40, C_SURF2, C_BORDER, S_FS_RELOAD, C_WHITE, 1);

        gfx_strip_rrect(s, 680 + ox, 60, 104, 40, C_SURF, C_GREEN);
        int mx = gfx_strip_draw_u32(s, 690 + ox, 76, st->sd.free_mb, C_GREEN, 1);
        gfx_strip_draw_text(s, mx + 3, 76, S_FS_MB, C_MUTED, 1);
    }

    /* Left File List Panel (x = 16..436, y = 110..456) */
    if (s->y_end > 108 && s->y_start < 460) {
        gfx_strip_rrect(s, 16 + ox, 110, 420, 346, C_SURF, C_BORDER);
        if (st->fs.count == 0) {
            gfx_strip_draw_text(s, 120 + ox, 272, S_FS_EMPTY, C_MUTED, 2);
        } else {
            int rows = (st->fs.count > 8) ? 8 : (int)st->fs.count;
            for (int i = 0; i < rows; i++) {
                int ry = 120 + i * 41;
                if (s->y_end <= ry || s->y_start >= (ry + 36)) continue;
                const ms_fs_entry_t *e = &st->fs.entries[i];
                bool sel = (st->fs.selected == i);
                bool down = pt_in_rect(st, 24 + ox, ry, 404, 36);
                gfx_strip_fill_rect(s, 24 + ox, ry, 404, 36,
                                    down ? C_SURF_HI : (sel ? C_SIDE_ACT : ((i & 1) ? C_BG : C_SURF2)));
                if (sel) gfx_strip_fill_rect(s, 24 + ox, ry, 4, 36, C_GREEN);

                if (e->is_dir) {
                    gfx_strip_draw_text(s, 34 + ox, ry + 14, S_FS_DIR, C_CYAN, 1);
                    gfx_strip_draw_text(s, 72 + ox, ry + 10, e->name, C_WHITE, 2);
                } else {
                    char nbuf[17];
                    int j = 0;
                    while (j < 16 && e->name[j]) { nbuf[j] = e->name[j]; j++; }
                    nbuf[j] = '\0';
                    gfx_strip_draw_text(s, 34 + ox, ry + 10, nbuf, sel ? C_WHITE : C_SILVER, 2);
                    if (e->size_bytes >= 1024U) {
                        int sx = gfx_strip_draw_u32(s, 336 + ox, ry + 14, (e->size_bytes + 1023U) / 1024U, C_MUTED, 1);
                        gfx_strip_draw_text(s, sx + 2, ry + 14, S_KB, C_MUTED, 1);
                    } else {
                        int sx = gfx_strip_draw_u32(s, 344 + ox, ry + 14, e->size_bytes, C_MUTED, 1);
                        gfx_strip_draw_text(s, sx + 2, ry + 14, S_FS_BYTES, C_MUTED, 1);
                    }
                }
            }
        }
    }

    /* Right Inspector / Preview Panel (x = 446..784, y = 110..456) */
    if (s->y_end > 108 && s->y_start < 460) {
        int px = 446 + ox;
        gfx_strip_rrect(s, px, 110, 338, 280, C_SURF, C_BORDER);
        if (!st->fs.preview_open) {
            gfx_strip_draw_text(s, px + 56, 240, S_FS_PICK, C_MUTED, 1);
        } else {
            gfx_strip_draw_text(s, px + 14, 124, st->fs.preview_name, C_WHITE, 2);
            gfx_strip_fill_rect(s, px + 14, 150, 310, 1, C_DIVIDER);

            /* Word-wrapped ASCII preview (up to 9 lines x 38 chars @ scale 1) */
            const char *p = st->fs.preview_text;
            for (int line = 0; line < 9 && *p != '\0'; line++) {
                char lbuf[39];
                int n = 0;
                int last_sp = -1;
                while (n < 38 && p[n] != '\0') {
                    if (p[n] == ' ') last_sp = n;
                    n++;
                }
                int take = n;
                if (p[n] != '\0' && last_sp > 14) take = last_sp;
                for (int k = 0; k < take; k++) lbuf[k] = p[k];
                lbuf[take] = '\0';
                int ly = 164 + line * 22;
                if (s->y_end > ly && s->y_start < (ly + 14)) {
                    gfx_strip_draw_text(s, px + 14, ly, lbuf,
                                        st->fs.preview_is_bin ? C_GREEN : C_SILVER, 1);
                }
                p += take;
                while (*p == ' ') p++;
            }
        }

        /* Bottom Action Buttons (y = 402..454) */
        if (s->y_end > 400 && s->y_start < 458) {
            if (st->fs.preview_open && st->fs.preview_is_bin) {
                draw_rbtn(s, st, px,       402, 194, 52, C_GREEN,     C_GREEN,     S_FS_FLASH, C_BG,     2);
            } else {
                draw_rbtn(s, st, px,       402, 194, 52, C_SURF,      C_BORDER,    S_SD_FMT,   C_AMBER,  2);
            }
            draw_rbtn(s, st, px + 206, 402, 132, 52, C_DANGER_BG, C_DANGER_BD, S_NT_DEL,   C_ACCENT, 2);
        }
    }
}

/* ============================================================================
 * TOP NOTIFICATION & CONTROL SHADE + ON-SCREEN KEYBOARD
 * ============================================================================ */

static inline IRAM_ATTR void render_quick_shade(const gfx_strip_t *s, const ms_shell_state_t *st, int oy)
{
    int top = 54 + oy;
    if (s->y_end <= top || s->y_start >= (top + 322)) return;
    if (s->y_end <= TOP_BAR_H) return;

    gfx_strip_rrect(s, 14, top, 772, 318, C_SURF, C_BORDER);
    gfx_strip_draw_text(s, 32, top + 12, S_SHD_HDR, C_MUTED, 1);

    draw_rbtn(s, st, 32,  top + 30, 172, 50,
              st->wifi.connected ? C_GREEN : C_SURF2, C_BORDER, S_SHD_WIFI,
              st->wifi.connected ? C_BG : C_WHITE, 2);
    draw_rbtn(s, st, 216, top + 30, 172, 50,
              st->ble.enabled ? C_CYAN : C_SURF2, C_BORDER, S_SHD_BT,
              st->ble.enabled ? C_BG : C_WHITE, 2);
    draw_rbtn(s, st, 400, top + 30, 172, 50,
              st->backlight_on ? C_AMBER : C_SURF2, C_BORDER, S_SHD_BL,
              st->backlight_on ? C_BG : C_WHITE, 2);
    draw_rbtn(s, st, 584, top + 30, 184, 50,
              C_SURF2, C_ACCENT, S_SHD_REC, C_ACCENT, 2);

    if (s->y_end > (top + 88) && s->y_start < (top + 126)) {
        gfx_strip_fill_rect(s, 32, top + 90, 736, 1, C_DIVIDER);
        int nx = gfx_strip_draw_text(s, 32, top + 100, S_SHD_NOTIF, C_SILVER, 2);
        gfx_strip_draw_u32(s, nx + 6, top + 100, st->notif_count, C_GREEN, 2);
        gfx_strip_draw_text(s, 360, top + 102, st->wifi.tz_label, C_MUTED, 2);
        draw_rbtn(s, st, 632, top + 94, 136, 30, C_SURF2, C_BORDER, S_SHD_CLR, C_AMBER, 2);
    }

    if (s->y_end > (top + 130) && s->y_start < (top + 296)) {
        if (st->notif_count == 0) {
            gfx_strip_rrect(s, 32, top + 132, 736, 152, C_BG, C_DIVIDER);
            gfx_strip_draw_text(s, 256, top + 200, S_SHD_EMPTY, C_MUTED, 2);
        } else {
            int rows = (st->notif_count > MS_NOTIF_MAX) ? MS_NOTIF_MAX : st->notif_count;
            for (int i = 0; i < rows; i++) {
                int ry = top + 132 + i * 38;
                if (s->y_end <= ry || s->y_start >= (ry + 34)) continue;
                const ms_notif_t *nf = &st->notifs[i];
                uint16_t bar = (nf->level == 1) ? C_GREEN : ((nf->level == 2) ? C_AMBER : C_CYAN);
                gfx_strip_fill_rect(s, 32, ry, 736, 34, C_BG);
                gfx_strip_fill_rect(s, 32, ry, 4, 34, bar);
                gfx_strip_draw_text(s, 46, ry + 9, nf->time_str, C_MUTED, 2);
                gfx_strip_draw_text(s, 142, ry + 9, nf->text, C_WHITE, 2);
            }
        }
    }

    gfx_strip_fill_rect(s, 340, top + 304, 120, 4, C_BORDER);
}

static inline IRAM_ATTR void draw_key_char(const gfx_strip_t *s, const ms_shell_state_t *st,
                                           int x, int y, int w, int h, char ch)
{
    if (s->y_end <= y || s->y_start >= (y + h)) return;
    bool down = pt_in_rect(st, x, y, w, h);
    gfx_strip_rrect(s, x, y, w, h, down ? C_SURF_HI : C_SURF2, down ? C_WHITE : C_BORDER);
    gfx_strip_draw_char(s, x + (w - 16) / 2, y + (h - 16) / 2, ch, C_WHITE, 2);
}

static inline IRAM_ATTR void render_keyboard(const gfx_strip_t *s, const ms_shell_state_t *st)
{
    if (s->y_end > 60 && s->y_start < 164) {
        gfx_strip_rrect(s, 16, 60, 768, 100, C_SURF, C_BORDER);
        const char *hdr = S_KBD_HDR;
        if (st->kbd.mode == MS_KBD_BLE_RENAME)      hdr = S_KBD_BLE;
        else if (st->kbd.mode == MS_KBD_NOTE_TITLE) hdr = S_KBD_NTIT;
        else if (st->kbd.mode == MS_KBD_NOTE_BODY)  hdr = S_KBD_NBOD;
        int hx = gfx_strip_draw_text(s, 28, 72, hdr, C_MUTED, 2);
        gfx_strip_draw_text(s, hx + 8, 72, st->kbd.target_ssid, C_CYAN, 2);

        gfx_strip_rrect(s, 28, 104, 744, 44, C_BG, C_BORDER);
        /* Keep cursor visible even for long note bodies (>43 chars) */
        const char *vis = st->kbd.text;
        int vlen = (int)st->kbd.len;
        if (vlen > 43) {
            vis = st->kbd.text + (vlen - 43);
        }
        int tx = gfx_strip_draw_text(s, 40, 118, vis, C_WHITE, 2);
        if (st->uptime_sec & 1U) gfx_strip_fill_rect(s, tx + 2, 116, 10, 20, C_GREEN);
    }

    if (s->y_end > 170 && s->y_start < 220) {
        for (int i = 0; i < 10; i++) draw_key_char(s, st, 16 + i * 77, 170, 71, 48, S_KBD_R0[i]);
    }
    if (s->y_end > 226 && s->y_start < 276) {
        const char *row = st->kbd.symbols ? S_KBD_R1S : (st->kbd.shift ? S_KBD_R1U : S_KBD_R1L);
        for (int i = 0; i < 10; i++) draw_key_char(s, st, 16 + i * 77, 226, 71, 48, row[i]);
    }
    if (s->y_end > 282 && s->y_start < 332) {
        const char *row = st->kbd.symbols ? S_KBD_R2S : (st->kbd.shift ? S_KBD_R2U : S_KBD_R2L);
        for (int i = 0; i < 9; i++) draw_key_char(s, st, 54 + i * 77, 282, 71, 48, row[i]);
    }
    if (s->y_end > 338 && s->y_start < 388) {
        draw_rbtn(s, st, 16, 338, 102, 48, st->kbd.shift ? C_BLUE : C_SURF, C_BORDER, S_KBD_SHF, C_WHITE, 2);
        const char *row = st->kbd.symbols ? S_KBD_R3S : (st->kbd.shift ? S_KBD_R3U : S_KBD_R3L);
        for (int i = 0; i < 7; i++) draw_key_char(s, st, 126 + i * 77, 338, 71, 48, row[i]);
        draw_rbtn(s, st, 665, 338, 119, 48, C_SURF, C_AMBER, S_KBD_DEL, C_AMBER, 2);
    }
    if (s->y_end > 396 && s->y_start < 454) {
        draw_rbtn(s, st, 16,  396, 130, 56, C_SURF,  C_BORDER, st->kbd.symbols ? S_KBD_ABC : S_KBD_SYM, C_CYAN, 2);
        draw_rbtn(s, st, 154, 396, 314, 56, C_SURF2, C_BORDER, S_KBD_SPC, C_WHITE, 2);
        draw_rbtn(s, st, 476, 396, 142, 56, C_SURF,  C_ACCENT, S_KBD_CAN, C_ACCENT, 2);
        draw_rbtn(s, st, 626, 396, 158, 56, C_GREEN, C_GREEN,
                  (st->kbd.mode == MS_KBD_WIFI_PASS) ? S_KBD_OK : S_KBD_SAVE, C_BG, 2);
    }
}

/* ============================================================================
 * CORE 1 ZERO-FRAMEBUFFER STRIP RENDER CALLBACK (IRAM_ATTR)
 * ============================================================================ */

void IRAM_ATTR ms_shell_render_strip_isr(const gfx_strip_t *strip, uint32_t frame_count, void *user_ctx)
{
    (void)user_ctx;
    int idx = atomic_load_explicit(&s_active, memory_order_acquire);
    const ms_shell_state_t *st = &s_buf[idx];

    if (strip->y_start == 0) {
        if (st->page != s_prev_page) {
            bool no_slide = (st->page == MS_PAGE_SPLASH || st->page == MS_PAGE_SHUTDOWN ||
                             st->page == MS_PAGE_PIXEL_TEST || s_prev_page == MS_PAGE_SPLASH);
            s_anim_dir    = no_slide ? 0 : ((st->page < s_prev_page) ? -1 : 1);
            s_prev_page   = st->page;
            s_prev_stab   = st->sys_tab;
            s_anim_frame0 = frame_count;
            s_was_drag    = false;
        } else if (st->page == MS_PAGE_SYSTEM && st->sys_tab != s_prev_stab) {
            s_anim_dir    = (st->sys_tab > s_prev_stab) ? 1 : -1;
            s_prev_stab   = st->sys_tab;
            s_anim_frame0 = frame_count;
            s_was_drag    = false;
        }

        bool horiz_drag = st->drag_active && !st->shade_open && !st->kbd.active &&
                          st->gesture_edge == 1 &&
                          st->page != MS_PAGE_RECOVERY && st->page != MS_PAGE_BOOT_FLASH &&
                          st->page != MS_PAGE_SPLASH && st->page != MS_PAGE_SHUTDOWN;
        if (horiz_drag) {
            int dx = (int)st->drag_dx;
            if (dx < 0) dx = 0;
            if (dx > 260) dx = 260;
            s_frame_ox = (int16_t)dx;
            s_was_drag = true;
        } else if (s_was_drag) {
            s_frame_ox = (int16_t)((s_frame_ox * 2) / 3);
            if (s_frame_ox > -2 && s_frame_ox < 2) {
                s_frame_ox = 0;
                s_was_drag = false;
            }
        } else {
            uint32_t dt = frame_count - s_anim_frame0;
            s_frame_ox = (dt < 8U) ? (int16_t)((int)s_ease_px[dt] * (int)s_anim_dir) : 0;
        }
    }
    int ox = (int)s_frame_ox;

    gfx_strip_clear(strip, (st->page == MS_PAGE_SHUTDOWN && st->shutdown_pct >= 96) ? C_BLACK : C_BG);
    render_top_bar(strip, st);

    if (st->kbd.active) {
        render_keyboard(strip, st);
    } else {
        switch (st->page) {
            case MS_PAGE_HOME:       render_home(strip, st, ox); break;
            case MS_PAGE_APPS:       render_apps(strip, st, ox); break;
            case MS_PAGE_TERMINAL:   render_terminal(strip, st, ox); break;
            case MS_PAGE_SYSTEM:     render_system_center(strip, st, ox); break;
            case MS_PAGE_CALC:       render_calc(strip, st, ox); break;
            case MS_PAGE_CALENDAR:   render_calendar(strip, st, ox); break;
            case MS_PAGE_CORE_TEST:  render_tactil(strip, st, ox); break;
            case MS_PAGE_RECOVERY:   render_recovery_pro(strip, st); break;
            case MS_PAGE_SPLASH:     render_splash(strip, st); break;
            case MS_PAGE_BOOT_FLASH: render_boot_flash(strip, st, ox); break;
            case MS_PAGE_DIAG_HW:    render_diag_hw(strip, st, ox); break;
            case MS_PAGE_PIXEL_TEST: render_pixel_test(strip, st); break;
            case MS_PAGE_SHUTDOWN:   render_shutdown(strip, st); break;
            case MS_PAGE_NOTES:      render_notes(strip, st, ox); break;
            case MS_PAGE_FILES:      render_files(strip, st, ox); break;
            default:                 render_home(strip, st, ox); break;
        }
    }

    /* Interactive pull-down Notification & Quick Control Shade (Normal OS screens only) */
    bool allow_shade = (st->page != MS_PAGE_RECOVERY && st->page != MS_PAGE_BOOT_FLASH &&
                        st->page != MS_PAGE_SPLASH && st->page != MS_PAGE_SHUTDOWN &&
                        st->page != MS_PAGE_PIXEL_TEST && !st->kbd.active);
    if (allow_shade) {
        if (st->shade_open) {
            int soy = (st->drag_active && st->drag_dy < 0) ? (int)st->drag_dy : 0;
            if (soy < -318) soy = -318;
            render_quick_shade(strip, st, soy);
        } else if (st->drag_active && st->gesture_edge == 3 && st->drag_dy > 8) {
            int soy = -318 + (int)st->drag_dy;
            if (soy > 0) soy = 0;
            render_quick_shade(strip, st, soy);
        }
    }

    /* Subtle edge gesture feedback */
    if (allow_shade) {
        if (st->gesture_edge == 1 && st->gesture_prog > 10) {
            int gw = 4 + (st->gesture_prog / 8);
            gfx_strip_fill_rect(strip, 0, 180, gw, 120, C_GREEN);
        } else if (st->gesture_edge == 2 && st->gesture_prog > 10) {
            int py = 474 - (st->gesture_prog / 8);
            gfx_strip_fill_rect(strip, 330, py, 140, 4, C_GREEN);
        }
    }

    /* Toast notice overlay */
    if (st->page != MS_PAGE_SPLASH && st->page != MS_PAGE_SHUTDOWN &&
        st->notice[0] != '\0' && st->uptime_sec <= st->notice_until_sec) {
        if (strip->y_end > 58 && strip->y_start < 100) {
            gfx_strip_rrect(strip, 130, 58, 540, 38, C_SURF2, C_GREEN);
            gfx_strip_draw_text(strip, 148, 69, st->notice, C_WHITE, 2);
        }
    }

    /* Live touch crosshair inside Calibration or Recovery */
    if (st->pressed && (st->page == MS_PAGE_CORE_TEST || st->page == MS_PAGE_RECOVERY)) {
        gfx_strip_fill_rect(strip, (int)st->touch_x - 10, (int)st->touch_y - 1, 21, 3, C_GREEN);
        gfx_strip_fill_rect(strip, (int)st->touch_x - 1, (int)st->touch_y - 10, 3, 21, C_GREEN);
    }
}

/* ============================================================================
 * CORE 0 STATE INIT, PUBLISH, EDGE GESTURES & TOUCH ROUTING
 * ============================================================================ */

void ms_shell_init(const ms_boot_info_t *boot_info)
{
    memset(s_buf, 0, sizeof(s_buf));
    ms_shell_state_t *init = &s_buf[0];
    init->backlight_on = true;
    ms_calc_init(&init->calc);
    ms_cal_init(&init->cal, 2026, 12, 25);

    if (boot_info) {
        init->boot_mode    = boot_info->mode;
        init->rec_reason   = boot_info->rec_reason;
        init->reset_reason = boot_info->reset_reason;
        init->boot_count   = boot_info->boot_count;
        init->crash_count  = boot_info->crash_count;
        snprintf(init->slot_label, sizeof(init->slot_label), "%s", boot_info->slot_label);
    }
    init->page       = MS_PAGE_SPLASH;
    init->splash_pct = 0;
    snprintf(init->splash_msg, sizeof(init->splash_msg), "%s", "Inicializando DMA / RGB...");
    s_prev_page = init->page;
    s_buf[1] = s_buf[0];
    atomic_store_explicit(&s_active, 0, memory_order_release);
}

void ms_shell_publish(const ms_shell_state_t *state)
{
    if (!state) return;
    int next = 1 - atomic_load_explicit(&s_active, memory_order_relaxed);
    s_buf[next] = *state;
    atomic_store_explicit(&s_active, next, memory_order_release);
}

static bool hit(uint16_t x, uint16_t y, int rx, int ry, int rw, int rh)
{
    return (x >= rx && x < (rx + rw) && y >= ry && y < (ry + rh));
}

#define TOUCH_SLOP_PX        22
#define GESTURE_COOLDOWN_US  150000LL

static uint16_t s_gest_x0             = 0;
static uint16_t s_gest_y0             = 0;
static int      s_max_dist            = 0;
static bool     s_gest_active         = false;
static bool     s_drag_locked         = false;
static bool     s_gest_fired          = false;
static bool     s_prev_down           = false;
static int64_t  s_cooldown_until_us   = 0;

static void navigate_to(ms_shell_state_t *st, ms_page_t dst)
{
    if (st->page != dst) {
        st->prev_page = st->page;
        st->page      = dst;
    }
}

static void perform_back(ms_shell_state_t *st)
{
    if (st->shade_open) { st->shade_open = false; return; }
    if (st->kbd.active) { st->kbd.active = false; return; }
    if (st->page == MS_PAGE_CORE_TEST) {
        navigate_to(st, MS_PAGE_DIAG_HW);
    } else if (st->page == MS_PAGE_DIAG_HW) {
        navigate_to(st, st->diag_from_rec ? MS_PAGE_RECOVERY : MS_PAGE_SYSTEM);
    } else if (st->page == MS_PAGE_APPS) {
        navigate_to(st, MS_PAGE_HOME);
    } else if (st->page != MS_PAGE_HOME && st->page != MS_PAGE_RECOVERY && st->page != MS_PAGE_BOOT_FLASH) {
        navigate_to(st, MS_PAGE_APPS);
    }
}

ms_ui_action_t ms_shell_handle_touch(ms_shell_state_t *st, uint16_t x, uint16_t y, bool pressed, bool rising_edge)
{
    if (!st) return MS_ACT_NONE;
    if (st->page == MS_PAGE_SPLASH || st->page == MS_PAGE_SHUTDOWN) return MS_ACT_NONE;

    int64_t now_us = esp_timer_get_time();
    bool falling_edge = (!pressed && s_prev_down);
    s_prev_down = pressed;

    st->pressed = pressed;
    if (pressed) {
        st->touch_x   = x;
        st->touch_y   = y;
        st->has_touch = true;
    }

    bool gestures_ok = (st->page != MS_PAGE_RECOVERY && st->page != MS_PAGE_BOOT_FLASH &&
                        st->page != MS_PAGE_PIXEL_TEST);

    if (rising_edge) {
        if (now_us < s_cooldown_until_us) {
            s_gest_active = false;
            return MS_ACT_NONE;
        }
        s_gest_x0        = x;
        s_gest_y0        = y;
        s_max_dist       = 0;
        s_gest_active    = true;
        s_drag_locked    = false;
        s_gest_fired     = false;
        st->drag_active  = false;
        st->drag_dx      = 0;
        st->drag_dy      = 0;
        st->gesture_edge = !gestures_ok ? 0
                         : ((x <= 52) ? 1 : ((y >= 408) ? 2 : ((y <= 56) ? 3 : 0)));
        st->gesture_prog = 0;
        return MS_ACT_NONE;
    }

    if (pressed && s_gest_active) {
        int dx  = (int)x - (int)s_gest_x0;
        int dy  = (int)y - (int)s_gest_y0;
        int adx = (dx < 0) ? -dx : dx;
        int ady = (dy < 0) ? -dy : dy;
        int dist = adx + ady;
        if (dist > s_max_dist) s_max_dist = dist;

        if (!s_drag_locked && s_max_dist >= TOUCH_SLOP_PX) {
            s_drag_locked   = true;
            st->drag_active = true;
        }

        if (s_drag_locked) {
            st->drag_dx = (int16_t)dx;
            st->drag_dy = (int16_t)dy;
        }

        if (gestures_ok && !s_gest_fired) {
            if (s_gest_y0 >= 404 && dy < -10) {
                int p = (-dy * 100) / 68;
                st->gesture_edge = 2;
                st->gesture_prog = (uint8_t)(p > 100 ? 100 : p);
                if (dy <= -68) {
                    s_gest_fired = true; s_drag_locked = true;
                    st->drag_active = false; st->drag_dx = 0; st->drag_dy = 0;
                    st->shade_open = false; st->kbd.active = false;
                    st->gesture_edge = 0; st->gesture_prog = 0;
                    s_cooldown_until_us = now_us + GESTURE_COOLDOWN_US;
                    navigate_to(st, (st->page == MS_PAGE_HOME) ? MS_PAGE_APPS : MS_PAGE_HOME);
                    return MS_ACT_NONE;
                }
            } else if (s_gest_x0 <= 56 && dx > 10 && adx >= ady) {
                int p = (dx * 100) / 115;
                st->gesture_edge = 1;
                st->gesture_prog = (uint8_t)(p > 100 ? 100 : p);
                if (dx >= 115) {
                    s_gest_fired = true; s_drag_locked = true;
                    st->drag_active = false; st->drag_dx = 0; st->drag_dy = 0;
                    st->gesture_edge = 0; st->gesture_prog = 0;
                    s_cooldown_until_us = now_us + GESTURE_COOLDOWN_US;
                    perform_back(st);
                    return MS_ACT_NONE;
                }
            } else if (!st->kbd.active && !st->shade_open && s_gest_y0 <= 56 && dy >= 110 && ady >= adx) {
                s_gest_fired = true; s_drag_locked = true;
                st->drag_active = false; st->drag_dx = 0; st->drag_dy = 0;
                st->shade_open = true; st->gesture_edge = 0; st->gesture_prog = 0;
                s_cooldown_until_us = now_us + GESTURE_COOLDOWN_US;
                return MS_ACT_NONE;
            } else if (st->shade_open && dy <= -95 && ady >= adx) {
                s_gest_fired = true; s_drag_locked = true;
                st->drag_active = false; st->drag_dx = 0; st->drag_dy = 0;
                st->shade_open = false; st->gesture_edge = 0; st->gesture_prog = 0;
                s_cooldown_until_us = now_us + GESTURE_COOLDOWN_US;
                return MS_ACT_NONE;
            }
        }
        return MS_ACT_NONE;
    }

    if (!falling_edge) {
        return MS_ACT_NONE;
    }

    bool is_clean_tap = s_gest_active && !s_drag_locked && !s_gest_fired && (s_max_dist < TOUCH_SLOP_PX);
    bool was_drag     = s_gest_active && s_drag_locked && !s_gest_fired;
    int  fin_dx       = (int)st->drag_dx;
    int  fin_dy       = (int)st->drag_dy;
    uint16_t tx       = s_gest_x0;
    uint16_t ty       = s_gest_y0;

    s_gest_active    = false;
    s_drag_locked    = false;
    s_gest_fired     = false;
    st->drag_active  = false;
    st->drag_dx      = 0;
    st->drag_dy      = 0;
    st->gesture_edge = 0;
    st->gesture_prog = 0;

    if (was_drag && gestures_ok) {
        int adx = (fin_dx < 0) ? -fin_dx : fin_dx;
        int ady = (fin_dy < 0) ? -fin_dy : fin_dy;
        if (ty >= 404 && fin_dy <= -46) {
            st->shade_open = false; st->kbd.active = false;
            navigate_to(st, (st->page == MS_PAGE_HOME) ? MS_PAGE_APPS : MS_PAGE_HOME);
            s_cooldown_until_us = now_us + GESTURE_COOLDOWN_US;
        } else if (tx <= 56 && fin_dx >= 58 && adx >= ady) {
            perform_back(st);
            s_cooldown_until_us = now_us + GESTURE_COOLDOWN_US;
        } else if (!st->kbd.active && !st->shade_open && ty <= 56 && fin_dy >= 48 && ady >= adx) {
            st->shade_open = true;
            s_cooldown_until_us = now_us + GESTURE_COOLDOWN_US;
        } else if (st->shade_open && fin_dy <= -42 && ady >= adx) {
            st->shade_open = false;
            s_cooldown_until_us = now_us + GESTURE_COOLDOWN_US;
        }
        return MS_ACT_NONE;
    }

    if (!is_clean_tap) {
        return MS_ACT_NONE;
    }

    x = tx;
    y = ty;

    /* Quick Notification & Control Shade */
    if (st->shade_open && gestures_ok) {
        if (y > 376) { st->shade_open = false; return MS_ACT_NONE; }
        if (hit(x, y, 32,  84, 172, 50)) {
            st->shade_open  = false;
            st->sys_tab     = 0; /* Wi-Fi tab inside unified Sistema */
            st->wifi_subtab = 0;
            navigate_to(st, MS_PAGE_SYSTEM);
            return (st->wifi.ap_count == 0 && !st->wifi.scanning) ? MS_ACT_WIFI_SCAN : MS_ACT_NONE;
        }
        if (hit(x, y, 216, 84, 172, 50)) return MS_ACT_BLE_TOGGLE;
        if (hit(x, y, 400, 84, 172, 50)) return MS_ACT_TOGGLE_BL;
        if (hit(x, y, 584, 84, 184, 50)) { st->shade_open = false; return MS_ACT_REBOOT_RECOVERY; }
        if (hit(x, y, 632, 148, 136, 30)) return MS_ACT_NOTIF_CLEAR;
        return MS_ACT_NONE;
    }

    /* Native Keyboard Overlay */
    if (st->kbd.active) {
        int res = ms_kbd_handle_touch(&st->kbd, x, y);
        if (res == 1) {
            snprintf(st->connect_ssid, sizeof(st->connect_ssid), "%s", st->kbd.target_ssid);
            snprintf(st->connect_pass, sizeof(st->connect_pass), "%s", st->kbd.text);
            if (st->kbd.mode == MS_KBD_BLE_RENAME)  return MS_ACT_BLE_RENAME;
            if (st->kbd.mode == MS_KBD_NOTE_TITLE)  return MS_ACT_NOTE_SAVE_TITLE;
            if (st->kbd.mode == MS_KBD_NOTE_BODY)   return MS_ACT_NOTE_SAVE_BODY;
            return MS_ACT_WIFI_CONNECT;
        }
        return MS_ACT_NONE;
    }

    /* RECOVERY PRO */
    if (st->page == MS_PAGE_RECOVERY) {
        if (x < 216 && y >= 74 && y < 322) {
            int t = ((int)y - 74) / 62;
            if (t >= 0 && t < 4) { st->rec_tab = (uint8_t)t; return MS_ACT_NONE; }
        }
        if (st->rec_tab == 0) {
            if (hit(x, y, 244, 92,  256, 148)) return MS_ACT_OTA_ROLLBACK;
            if (hit(x, y, 518, 92,  256, 148)) {
                navigate_to(st, MS_PAGE_BOOT_FLASH);
                return MS_ACT_OPEN_BOOT_FLASH;
            }
            if (hit(x, y, 244, 258, 256, 148)) return MS_ACT_READ_COREDUMP;
            if (hit(x, y, 518, 258, 256, 148)) return MS_ACT_WIPE_NVS;
        } else if (st->rec_tab == 1) {
            if (hit(x, y, 244, 92,  530, 68)) {
                navigate_to(st, MS_PAGE_BOOT_FLASH);
                return MS_ACT_OPEN_BOOT_FLASH;
            }
            if (hit(x, y, 244, 174, 530, 68)) return MS_ACT_SD_FLASH_FW;
            if (hit(x, y, 244, 256, 530, 68)) return MS_ACT_SD_FORMAT;
            if (hit(x, y, 244, 338, 530, 62)) return MS_ACT_SD_REMOUNT;
        } else if (st->rec_tab == 2) {
            if (hit(x, y, 244, 236, 530, 68)) {
                st->diag_from_rec = true;
                navigate_to(st, MS_PAGE_DIAG_HW);
                return MS_ACT_RUN_HW_PROBE;
            }
            if (hit(x, y, 244, 322, 256, 62)) {
                st->pixel_step = 0; st->diag_from_rec = true;
                navigate_to(st, MS_PAGE_PIXEL_TEST);
                return MS_ACT_NONE;
            }
            if (hit(x, y, 518, 322, 256, 62)) {
                st->diag_from_rec = true;
                navigate_to(st, MS_PAGE_CORE_TEST);
                return MS_ACT_NONE;
            }
        } else {
            if (hit(x, y, 244, 96,  530, 68)) return MS_ACT_TOGGLE_BL;
            if (hit(x, y, 244, 182, 530, 68)) return MS_ACT_REBOOT_NORMAL;
            if (hit(x, y, 244, 268, 530, 68)) return MS_ACT_REBOOT_RECOVERY;
        }
        return MS_ACT_NONE;
    }

    /* MODO BOOT / FLASH — Stays active indefinitely until user taps Arrancar OS / Recovery / Reiniciar */
    if (st->page == MS_PAGE_BOOT_FLASH) {
        if (hit(x, y, 98,  326, 194, 50)) {
            if (st->boot_mode == MS_BOOT_MODE_NORMAL) {
                navigate_to(st, MS_PAGE_HOME);
                return MS_ACT_CLOSE_BOOT_FLASH;
            }
            return MS_ACT_REBOOT_NORMAL;
        }
        if (hit(x, y, 304, 326, 206, 50)) {
            navigate_to(st, MS_PAGE_RECOVERY);
            return MS_ACT_CLOSE_BOOT_FLASH;
        }
        if (hit(x, y, 522, 326, 180, 50)) {
            /* Explicit manual smooth reboot button requested by user */
            return MS_ACT_REBOOT_NORMAL;
        }
        return MS_ACT_NONE;
    }

    /* Dead-pixel test */
    if (st->page == MS_PAGE_PIXEL_TEST) {
        if (st->pixel_step < 4) st->pixel_step++;
        else navigate_to(st, MS_PAGE_DIAG_HW);
        return MS_ACT_NONE;
    }

    /* DIAGNOSTICO HW */
    if (st->page == MS_PAGE_DIAG_HW) {
        if (y <= TOP_BAR_H && x < 190) {
            navigate_to(st, st->diag_from_rec ? MS_PAGE_RECOVERY : MS_PAGE_SYSTEM);
            return MS_ACT_NONE;
        }
        if (hit(x, y, 432, 350, 152, 52)) {
            st->pixel_step = 0;
            navigate_to(st, MS_PAGE_PIXEL_TEST);
            return MS_ACT_NONE;
        }
        if (hit(x, y, 596, 350, 156, 52)) {
            navigate_to(st, MS_PAGE_CORE_TEST);
            return MS_ACT_NONE;
        }
        return MS_ACT_NONE;
    }

    /* Top Status Bar */
    if (y <= TOP_BAR_H) {
        if (st->page != MS_PAGE_HOME && x < 170) {
            perform_back(st);
            return MS_ACT_NONE;
        }
        if (x >= 660) {
            st->shade_open = true;
            return MS_ACT_NONE;
        }
        return MS_ACT_NONE;
    }

    switch (st->page) {
        case MS_PAGE_HOME:
            if (hit(x, y, 260, 384, 280, 70)) navigate_to(st, MS_PAGE_APPS);
            break;

        case MS_PAGE_APPS:
            if (hit(x, y, 60,  92,  212, 152)) { navigate_to(st, MS_PAGE_TERMINAL); return MS_ACT_NONE; }
            if (hit(x, y, 294, 92,  212, 152)) { navigate_to(st, MS_PAGE_CALC);     return MS_ACT_NONE; }
            if (hit(x, y, 528, 92,  212, 152)) { navigate_to(st, MS_PAGE_CALENDAR); return MS_ACT_NONE; }
            if (hit(x, y, 60,  266, 212, 152)) {
                navigate_to(st, MS_PAGE_SYSTEM);
                return (st->sys_tab == 0 && st->wifi.ap_count == 0 && !st->wifi.scanning)
                       ? MS_ACT_WIFI_SCAN : MS_ACT_NONE;
            }
            if (hit(x, y, 294, 266, 212, 152)) { navigate_to(st, MS_PAGE_NOTES);    return MS_ACT_NONE; }
            if (hit(x, y, 528, 266, 212, 152)) {
                navigate_to(st, MS_PAGE_FILES);
                return MS_ACT_FS_OPEN;
            }
            break;

        case MS_PAGE_TERMINAL:
            if (hit(x, y, 20,  406, 142, 44)) return MS_ACT_TERM_CMD_STATUS;
            if (hit(x, y, 174, 406, 142, 44)) return MS_ACT_TERM_CMD_HEAP;
            if (hit(x, y, 328, 406, 142, 44)) return MS_ACT_TERM_CMD_WIFI;
            if (hit(x, y, 482, 406, 142, 44)) return MS_ACT_TERM_CMD_BLE;
            if (hit(x, y, 636, 406, 144, 44)) return MS_ACT_TERM_CLEAR;
            break;

        case MS_PAGE_SYSTEM: {
            /* Left Sidebar Tab Selection */
            if (x < SYS_SIDE_W && y >= 68 && y < 408) {
                int t = ((int)y - 68) / 68;
                if (t >= 0 && t < 5) {
                    st->sys_tab = (uint8_t)t;
                    if (t == 0 && st->wifi.ap_count == 0 && !st->wifi.scanning) {
                        return MS_ACT_WIFI_SCAN;
                    }
                    return MS_ACT_NONE;
                }
            }
            /* Content Area (px = 200) */
            if (st->sys_tab == 0) {
                /* Wi-Fi & Spectrum */
                if (hit(x, y, 200, 66, 168, 40)) { st->wifi_subtab = 0; return MS_ACT_NONE; }
                if (hit(x, y, 378, 66, 168, 40)) { st->wifi_subtab = 1; return MS_ACT_NONE; }
                if (hit(x, y, 602, 66, 182, 40)) return MS_ACT_WIFI_SCAN;
                if (st->wifi_subtab == 0) {
                    if (st->wifi.connected && hit(x, y, 636, 125, 136, 38)) return MS_ACT_WIFI_DISCONNECT;
                    if (st->wifi.ap_count > 0 && x >= 210 && y >= 192 && y < 444) {
                        int row = ((int)y - 192) / 36;
                        if (row >= 0 && row < st->wifi.ap_count && row < 7) {
                            const ms_wifi_ap_t *ap = &st->wifi.aps[row];
                            if (ap->auth_open) {
                                snprintf(st->connect_ssid, sizeof(st->connect_ssid), "%s", ap->ssid);
                                st->connect_pass[0] = '\0';
                                return MS_ACT_WIFI_CONNECT;
                            } else {
                                ms_kbd_open(&st->kbd, MS_KBD_WIFI_PASS, ap->ssid, "");
                            }
                        }
                    }
                }
            } else if (st->sys_tab == 1) {
                /* Bluetooth 5.0 LE */
                if (hit(x, y, 494, 88, 136, 40)) return MS_ACT_BLE_TOGGLE;
                if (hit(x, y, 640, 88, 132, 40)) return MS_ACT_BLE_SCAN;
                if (st->ble.enabled && st->ble.dev_count > 0 && x >= 210 && y >= 162 && y < 450) {
                    int row = ((int)y - 162) / 36;
                    if (row >= 0 && row < st->ble.dev_count && row < 8) {
                        const ms_ble_dev_t *d = &st->ble.devs[row];
                        if (d->connectable && d->name_src <= MS_BLE_NAME_VENDOR) {
                            /* Connectable device without full name -> resolve GATT 0x2A00 + 0x180A */
                            memcpy(st->ble_sel_mac, d->mac, 6);
                            st->ble_sel_atype = d->addr_type;
                            return MS_ACT_BLE_GATT_RESOLVE;
                        }
                        /* Non-connectable beacon or already named -> assign custom alias in NVS DB */
                        ms_kbd_open(&st->kbd, MS_KBD_BLE_RENAME, d->addr,
                                    (d->name_src >= MS_BLE_NAME_VENDOR) ? d->name : "");
                    }
                }
            } else if (st->sys_tab == 2) {
                /* Monitor -> Diagnostico HW */
                if (hit(x, y, 200, 360, 584, 68)) {
                    st->diag_from_rec = false;
                    navigate_to(st, MS_PAGE_DIAG_HW);
                    return MS_ACT_RUN_HW_PROBE;
                }
            } else if (st->sys_tab == 3) {
                /* Ajustes + MicroSD */
                if (hit(x, y, 220, 118, 264, 48)) return MS_ACT_TOGGLE_BL;
                if (hit(x, y, 500, 118, 264, 48)) return MS_ACT_NOTIF_CLEAR;
                if (hit(x, y, 220, 214, 52,  44)) return MS_ACT_TZ_DEC;
                if (hit(x, y, 498, 214, 52,  44)) return MS_ACT_TZ_INC;
                if (hit(x, y, 564, 214, 200, 44)) return MS_ACT_TZ_AUTO;
                if (hit(x, y, 220, 362, 264, 60)) return MS_ACT_SD_REMOUNT;
                if (hit(x, y, 500, 362, 264, 60)) return MS_ACT_SD_FORMAT;
            } else {
                /* Energia */
                if (hit(x, y, 200, 266, 284, 78)) {
                    /* Enter interactive MODO BOOT / FLASH cleanly without losing screen! */
                    navigate_to(st, MS_PAGE_BOOT_FLASH);
                    return MS_ACT_OPEN_BOOT_FLASH;
                }
                if (hit(x, y, 500, 266, 284, 78)) return MS_ACT_REBOOT_RECOVERY;
                if (hit(x, y, 200, 362, 284, 78)) return MS_ACT_OTA_ROLLBACK;
                if (hit(x, y, 500, 362, 284, 78)) return MS_ACT_REBOOT_NORMAL;
            }
            break;
        }

        case MS_PAGE_CORE_TEST:
            if (hit(x, y, 180, 122, 440, 226)) {
                st->btn_color_idx = (uint8_t)((st->btn_color_idx + 1U) % 5U);
                st->tap_count++;
            }
            break;

        case MS_PAGE_CALC: {
            static const char keys[20] = {
                'C', '<', '%', '/',
                '7', '8', '9', '*',
                '4', '5', '6', '-',
                '1', '2', '3', '+',
                'S', '0', '.', '='
            };
            if (x >= 110 && x < 698 && y >= 178 && y < 453) {
                int r = ((int)y - 178) / 55;
                int c = ((int)x - 110) / 147;
                if (r >= 0 && r < 5 && c >= 0 && c < 4) {
                    ms_calc_press(&st->calc, keys[r * 4 + c]);
                }
            }
            break;
        }

        case MS_PAGE_CALENDAR:
            if (hit(x, y, 302, 80,  56,  38)) ms_cal_step_month(&st->cal, -1);
            if (hit(x, y, 708, 80,  56,  38)) ms_cal_step_month(&st->cal,  1);
            if (hit(x, y, 32,  318, 40,  40)) return MS_ACT_TZ_DEC;
            if (hit(x, y, 218, 318, 40,  40)) return MS_ACT_TZ_INC;
            if (hit(x, y, 32,  372, 122, 48)) return MS_ACT_TZ_AUTO;
            if (hit(x, y, 162, 372, 96,  48)) {
                ms_cal_set_view(&st->cal, st->cal.today_year, st->cal.today_month);
            }
            break;

        case MS_PAGE_NOTES: {
            /* + Nueva button */
            if (hit(x, y, 114, 62, 112, 36)) return MS_ACT_NOTE_NEW;
            /* Sidebar note selection */
            if (x < 236 && y >= 108 && st->notes.count > 0) {
                int idx = ((int)y - 108) / 58;
                if (idx >= 0 && idx < (int)st->notes.count) {
                    st->notes.selected = (uint8_t)idx;
                    return MS_ACT_NONE;
                }
            }
            if (st->notes.count > 0) {
                uint8_t sel = (st->notes.selected < st->notes.count) ? st->notes.selected : 0;
                const ms_note_item_t *nt = &st->notes.items[sel];
                /* Tap title card OR Titulo button */
                if (hit(x, y, 250, 62, 534, 64) || hit(x, y, 250, 406, 152, 48)) {
                    ms_kbd_open(&st->kbd, MS_KBD_NOTE_TITLE, nt->title, nt->title);
                    return MS_ACT_NONE;
                }
                /* Tap body card OR Editar Texto button */
                if (hit(x, y, 250, 136, 534, 258) || hit(x, y, 414, 406, 224, 48)) {
                    ms_kbd_open(&st->kbd, MS_KBD_NOTE_BODY, nt->title, nt->body);
                    return MS_ACT_NONE;
                }
                /* Borrar button */
                if (hit(x, y, 650, 406, 134, 48)) return MS_ACT_NOTE_DELETE;
            }
            break;
        }

        case MS_PAGE_FILES: {
            if (!st->sd.mounted) {
                if (hit(x, y, 152, 292, 236, 56)) return MS_ACT_SD_REMOUNT;
                if (hit(x, y, 412, 292, 236, 56)) return MS_ACT_SD_FORMAT;
                return MS_ACT_NONE;
            }
            if (hit(x, y, 446, 60, 100, 40)) return MS_ACT_FS_UP;
            if (hit(x, y, 554, 60, 118, 40)) return MS_ACT_FS_OPEN;
            if (x >= 24 && x < 428 && y >= 120 && y < 448 && st->fs.count > 0) {
                int row = ((int)y - 120) / 41;
                if (row >= 0 && row < (int)st->fs.count && row < 8) {
                    st->fs.selected = (int8_t)row;
                    return MS_ACT_FS_SELECT;
                }
            }
            if (hit(x, y, 446, 402, 194, 52)) {
                return (st->fs.preview_open && st->fs.preview_is_bin)
                       ? MS_ACT_FS_FLASH_SEL : MS_ACT_SD_FORMAT;
            }
            if (hit(x, y, 652, 402, 132, 52)) {
                return (st->fs.selected >= 0 && st->fs.selected < (int8_t)st->fs.count)
                       ? MS_ACT_FS_DELETE : MS_ACT_NONE;
            }
            break;
        }

        default:
            break;
    }

    return MS_ACT_NONE;
}
