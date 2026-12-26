#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2c_master.h"
#include "driver/gpio.h"
#include "driver/temperature_sensor.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "ch422g.h"
#include "gt911.h"
#include "display_rgb.h"
#include "ms_boot.h"
#include "ms_wifi.h"
#include "ms_ble.h"
#include "ms_ota_web.h"
#include "ms_notes.h"
#include "ms_sdcard.h"
#include "ms_shell.h"

static const char *TAG = "app_main";

#define BOARD_I2C_SDA_GPIO    GPIO_NUM_8
#define BOARD_I2C_SCL_GPIO    GPIO_NUM_9
#define BOARD_I2C_FREQ_HZ     400000
#define BOARD_TOUCH_INT_GPIO  GPIO_NUM_4

typedef struct {
    i2c_master_bus_handle_t     i2c_bus;
    ch422g_handle_t             ch422g;
    gt911_handle_t              gt911;
    temperature_sensor_handle_t tsens;
    ms_boot_info_t              boot;
} core0_ctx_t;

static void probe_hw_buses(core0_ctx_t *ctx, ms_shell_state_t *st)
{
    st->hw_psram_ok  = (heap_caps_get_total_size(MALLOC_CAP_SPIRAM) > 0);
    st->hw_ch422g_ok = (i2c_master_probe(ctx->i2c_bus, 0x24, 50) == ESP_OK);
    st->hw_gt911_ok  = (i2c_master_probe(ctx->i2c_bus, 0x5D, 50) == ESP_OK);
    st->dma_underruns = display_rgb_get_underrun_count();
}

static void set_notice(ms_shell_state_t *st, const char *msg, uint32_t dur_sec)
{
    snprintf(st->notice, sizeof(st->notice), "%s", msg);
    st->notice_until_sec = st->uptime_sec + dur_sec;
}

static void format_note_ts(const ms_shell_state_t *st, char *out, size_t out_sz)
{
    if (st->cal.time_valid) {
        snprintf(out, out_sz, "%02u/%02u %02u:%02u",
                 (unsigned)st->cal.today_day, (unsigned)st->cal.today_month,
                 (unsigned)st->cal.clock_hh, (unsigned)st->cal.clock_mm);
    } else {
        snprintf(out, out_sz, "UP %02lu:%02lu",
                 (unsigned long)((st->uptime_sec / 3600U) % 24U),
                 (unsigned long)((st->uptime_sec / 60U) % 60U));
    }
}

static void update_memory_metrics(ms_shell_state_t *st)
{
    size_t free_int = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    size_t max_blk  = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    st->sram_free_kb    = (uint32_t)(free_int / 1024U);
    st->sram_max_blk_kb = (uint32_t)(max_blk / 1024U);
    if (free_int > 0 && max_blk <= free_int) {
        st->sram_frag_pct = (uint8_t)(((free_int - max_blk) * 100U) / free_int);
    } else {
        st->sram_frag_pct = 0;
    }
    st->psram_free_kb = (uint32_t)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024U);
}

/**
 * @brief Smooth zero-glitch power-off curtain animation -> pure black -> LCD_BL OFF -> clean esp_restart().
 */
static void perform_animated_reboot(core0_ctx_t *ctx, ms_shell_state_t *st,
                                    ms_boot_mode_t target_mode, const char *msg)
{
    ms_ota_web_stop();
    st->shade_open   = false;
    st->kbd.active   = false;
    st->page         = MS_PAGE_SHUTDOWN;
    st->shutdown_pct = 0;
    snprintf(st->shutdown_msg, sizeof(st->shutdown_msg), "%s", msg ? msg : "Reiniciando...");
    ms_shell_publish(st);

    /* Smooth 20-step closing animation + cinema shutter to solid black (~600 ms) */
    for (int p = 5; p <= 100; p += 5) {
        st->shutdown_pct = (uint8_t)p;
        ms_shell_publish(st);
        vTaskDelay(pdMS_TO_TICKS(30));
    }

    /* Hold 3 pure-black frames (~90 ms) then turn CH422G backlight OFF before halting DMA */
    vTaskDelay(pdMS_TO_TICKS(90));
    (void)ch422g_set_backlight(ctx->ch422g, false);
    vTaskDelay(pdMS_TO_TICKS(60));

    if (target_mode == MS_BOOT_MODE_RECOVERY) {
        ms_boot_reboot_to_recovery();
    } else if (target_mode == MS_BOOT_MODE_BOOT_FLASH) {
        ms_boot_reboot_to_boot_flash();
    } else {
        ms_boot_reboot_normal();
    }
}

static void core0_system_task(void *arg)
{
    core0_ctx_t *ctx = (core0_ctx_t *)arg;
    const char *mstr = (ctx->boot.mode == MS_BOOT_MODE_RECOVERY) ? "RECOVERY" :
                       ((ctx->boot.mode == MS_BOOT_MODE_BOOT_FLASH) ? "BOOT_FLASH" : "NORMAL");
    ESP_LOGI(TAG, "Core %d System/Touch/Wi-Fi/BLE task online (%s)", xPortGetCoreID(), mstr);

    ESP_ERROR_CHECK(gt911_attach_notify_task(ctx->gt911, xTaskGetCurrentTaskHandle()));

    static ms_shell_state_t st;
    memset(&st, 0, sizeof(st));
    st.boot_mode    = ctx->boot.mode;
    st.rec_reason   = ctx->boot.rec_reason;
    st.reset_reason = ctx->boot.reset_reason;
    st.boot_count   = ctx->boot.boot_count;
    st.crash_count  = ctx->boot.crash_count;
    snprintf(st.slot_label, sizeof(st.slot_label), "%s", ctx->boot.slot_label);
    st.page         = MS_PAGE_SPLASH;
    st.splash_pct   = 0;
    snprintf(st.splash_msg, sizeof(st.splash_msg), "%s", "Inicializando DMA / RGB...");
    st.backlight_on = true;
    ms_calc_init(&st.calc);
    ms_cal_init(&st.cal, 2026, 12, 25);
    (void)ms_notes_init(&st.notes);
    (void)ms_sdcard_init(ctx->ch422g, &st.sd);
    snprintf(st.fs.cur_path, sizeof(st.fs.cur_path), "%s", "/sdcard");
    ms_boot_get_coredump_summary(st.coredump_msg, sizeof(st.coredump_msg));
    probe_hw_buses(ctx, &st);
    ms_notif_push(&st, 0, "METROSLASH OS 5.0 INICIADO");
    ms_term_push(&st, "[BOOT] MetroSlashOS 5.0 ESP-IDF v6.1.1 Zero-FB");
    ms_term_push(&st, "[CORE1] RGB565 800x480 @ 14MHz bounce=16L SRAM");
    ms_term_push(&st, "[CORE0] CH422G + GT911 0x5D + Wi-Fi STA + NimBLE");
    update_memory_metrics(&st);
    ms_shell_publish(&st);

    /* Zero-Glitch Power-On: Wait 3 clean dark DMA frames, then turn backlight ON & animate Splash! */
    vTaskDelay(pdMS_TO_TICKS(90));
    (void)ch422g_set_backlight(ctx->ch422g, true);

    /* Smooth iris reveal 0% -> 30% */
    for (int p = 2; p <= 30; p += 4) {
        st.splash_pct = (uint8_t)p;
        ms_shell_publish(&st);
        vTaskDelay(pdMS_TO_TICKS(30));
    }

    if (ctx->boot.mode == MS_BOOT_MODE_NORMAL) {
        snprintf(st.splash_msg, sizeof(st.splash_msg), "%s", "Iniciando Wi-Fi Core 0...");
        st.splash_pct = 45;
        ms_shell_publish(&st);
        esp_err_t werr = ms_wifi_init_core0();
        if (werr != ESP_OK) {
            ESP_LOGE(TAG, "ms_wifi_init_core0 failed: %s", esp_err_to_name(werr));
        }
        ms_wifi_get_snapshot(&st.wifi);
        ms_ble_get_snapshot(&st.ble);
    } else if (ctx->boot.mode == MS_BOOT_MODE_BOOT_FLASH) {
        snprintf(st.splash_msg, sizeof(st.splash_msg), "%s", "Preparando Modo Boot / OTA...");
        st.splash_pct = 55;
        ms_shell_publish(&st);
        (void)ms_ota_web_start("");
        ms_ota_web_get_state(&st.ota_web);
    } else {
        snprintf(st.splash_msg, sizeof(st.splash_msg), "%s", "Cargando Recovery Pro...");
    }

    /* Smooth progress completion -> 100% */
    for (int p = st.splash_pct + 8; p <= 100; p += 8) {
        st.splash_pct = (uint8_t)((p > 100) ? 100 : p);
        if (st.splash_pct >= 92) {
            snprintf(st.splash_msg, sizeof(st.splash_msg), "%s", "Sistema listo");
        }
        ms_shell_publish(&st);
        vTaskDelay(pdMS_TO_TICKS(30));
    }
    vTaskDelay(pdMS_TO_TICKS(180));

    if (ctx->boot.mode == MS_BOOT_MODE_RECOVERY) {
        st.page = MS_PAGE_RECOVERY;
    } else if (ctx->boot.mode == MS_BOOT_MODE_BOOT_FLASH) {
        st.page = MS_PAGE_BOOT_FLASH;
    } else {
        st.page = MS_PAGE_HOME;
    }
    ms_shell_publish(&st);

    bool prev_pressed     = false;
    bool boot_confirmed   = false;
    bool prev_wifi_conn   = false;
    bool prev_tz_notified = false;
    gt911_touch_data_t td = {0};

    int64_t  boot_us       = esp_timer_get_time();
    int64_t  last_1s_us    = boot_us;
    int64_t  last_500ms_us = boot_us;
    int64_t  last_log_us   = boot_us;
    uint32_t last_frames = display_rgb_get_frame_count();

    while (true) {
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(30));

        bool dirty = false;
        bool updated = false;
        if (gt911_read(ctx->gt911, &td, &updated) == ESP_OK && updated) {
            bool rising = td.pressed && !prev_pressed;
            prev_pressed = td.pressed;
            ms_ui_action_t act = ms_shell_handle_touch(&st, td.x, td.y, td.pressed, rising);
            dirty = true;

            switch (act) {
                case MS_ACT_WIFI_SCAN:
                    if (ctx->boot.mode == MS_BOOT_MODE_NORMAL) {
                        (void)ms_wifi_trigger_scan();
                        ms_wifi_get_snapshot(&st.wifi);
                        set_notice(&st, "ESCANEANDO REDES WI-FI 2.4 GHZ...", 2);
                    }
                    break;
                case MS_ACT_WIFI_CONNECT:
                    if (ctx->boot.mode == MS_BOOT_MODE_NORMAL) {
                        if (ms_wifi_connect(st.connect_ssid, st.connect_pass) == ESP_OK) {
                            ms_wifi_get_snapshot(&st.wifi);
                            set_notice(&st, "CONECTANDO A WI-FI...", 3);
                        } else {
                            set_notice(&st, "ERROR AL INICIAR CONEXION WI-FI", 3);
                        }
                    }
                    break;
                case MS_ACT_WIFI_DISCONNECT:
                    (void)ms_wifi_disconnect();
                    ms_wifi_get_snapshot(&st.wifi);
                    set_notice(&st, "WI-FI DESCONECTADO", 2);
                    break;
                case MS_ACT_BLE_TOGGLE:
                    if (ctx->boot.mode == MS_BOOT_MODE_NORMAL) {
                        bool want = !st.ble.enabled;
                        if (ms_ble_set_enabled(want) == ESP_OK) {
                            ms_ble_get_snapshot(&st.ble);
                            set_notice(&st, want ? "BLUETOOTH 5.0 LE ACTIVADO" : "BLUETOOTH APAGADO (0 KB RAM)", 2);
                            ms_notif_push(&st, want ? 1 : 0, want ? "BLUETOOTH 5.0 LE ACTIVADO" : "BLUETOOTH APAGADO");
                        } else {
                            set_notice(&st, "ERROR CONTROLANDO BLUETOOTH", 3);
                        }
                    }
                    break;
                case MS_ACT_BLE_SCAN:
                    if (ctx->boot.mode == MS_BOOT_MODE_NORMAL) {
                        if (ms_ble_start_scan() == ESP_OK) {
                            ms_ble_get_snapshot(&st.ble);
                            set_notice(&st, "ESCANEANDO DISPOSITIVOS BLE (ACTIVO)...", 3);
                        }
                    }
                    break;
                case MS_ACT_BLE_GATT_RESOLVE:
                    if (ctx->boot.mode == MS_BOOT_MODE_NORMAL) {
                        if (ms_ble_resolve_gatt(st.ble_sel_mac, st.ble_sel_atype) == ESP_OK) {
                            ms_ble_get_snapshot(&st.ble);
                            set_notice(&st, "RESOLVIENDO NOMBRE GATT (0x2A00)...", 4);
                        } else {
                            set_notice(&st, "GATT OCUPADO O BLE NO LISTO", 2);
                        }
                    }
                    break;
                case MS_ACT_BLE_RENAME:
                    if (ms_ble_rename_device(st.connect_ssid, st.connect_pass) == ESP_OK) {
                        ms_ble_get_snapshot(&st.ble);
                        set_notice(&st, "NOMBRE BLE GUARDADO EN DB NVS", 3);
                        ms_notif_push(&st, 1, "ALIAS BLE GUARDADO EN DB");
                    }
                    break;
                case MS_ACT_NOTIF_CLEAR:
                    ms_notif_clear(&st);
                    set_notice(&st, "NOTIFICACIONES LIMPIADAS", 2);
                    break;
                case MS_ACT_TERM_CMD_STATUS: {
                    char line[54];
                    snprintf(line, sizeof(line), "$ status -> %.1f FPS | strip=%luus | temp=%.1fC",
                             st.fps_x10 / 10.0, (unsigned long)st.peak_strip_us, st.temp_c_x10 / 10.0);
                    ms_term_push(&st, line);
                    (void)ms_sdcard_export_log(line);
                    break;
                }
                case MS_ACT_TERM_CMD_HEAP: {
                    char line[54];
                    snprintf(line, sizeof(line), "$ heap -> SRAM:%luK (max %luK) PSRAM:%luK",
                             (unsigned long)st.sram_free_kb, (unsigned long)st.sram_max_blk_kb,
                             (unsigned long)st.psram_free_kb);
                    ms_term_push(&st, line);
                    break;
                }
                case MS_ACT_TERM_CMD_WIFI: {
                    char line[54];
                    if (st.wifi.connected) {
                        snprintf(line, sizeof(line), "$ wifi -> %.22s (%.15s)", st.wifi.ssid, st.wifi.ip);
                    } else {
                        snprintf(line, sizeof(line), "$ wifi -> %.24s (scan)", st.wifi.status_msg);
                        (void)ms_wifi_trigger_scan();
                    }
                    ms_term_push(&st, line);
                    break;
                }
                case MS_ACT_TERM_CMD_BLE: {
                    char line[54];
                    snprintf(line, sizeof(line), "$ ble -> %.26s DB:%u", st.ble.status_msg, (unsigned)st.ble.db_count);
                    ms_term_push(&st, line);
                    break;
                }
                case MS_ACT_TERM_CLEAR:
                    ms_term_clear(&st);
                    ms_term_push(&st, "[TERM] consola limpia");
                    break;
                case MS_ACT_TZ_DEC:
                    ms_wifi_step_tz_hours(-1);
                    ms_wifi_get_snapshot(&st.wifi);
                    set_notice(&st, "ZONA HORARIA GUARDADA EN NVS", 2);
                    break;
                case MS_ACT_TZ_INC:
                    ms_wifi_step_tz_hours(1);
                    ms_wifi_get_snapshot(&st.wifi);
                    set_notice(&st, "ZONA HORARIA GUARDADA EN NVS", 2);
                    break;
                case MS_ACT_TZ_AUTO:
                    ms_wifi_trigger_auto_tz();
                    ms_wifi_get_snapshot(&st.wifi);
                    set_notice(&st, "AUTO-TZ POR IP ACTIVADO", 2);
                    break;
                case MS_ACT_TOGGLE_BL:
                    st.backlight_on = !st.backlight_on;
                    (void)ch422g_set_backlight(ctx->ch422g, st.backlight_on);
                    break;
                case MS_ACT_WIPE_NVS:
                    if (ms_boot_wipe_nvs() == ESP_OK) {
                        set_notice(&st, "NVS LIMPIADA CORRECTAMENTE", 3);
                    } else {
                        set_notice(&st, "ERROR LIMPIANDO NVS", 3);
                    }
                    break;
                case MS_ACT_WIPE_NVS_WIFI:
                    if (ms_boot_wipe_nvs_wifi() == ESP_OK) {
                        set_notice(&st, "CREDENCIALES WI-FI BORRADAS", 3);
                    }
                    break;
                case MS_ACT_READ_COREDUMP:
                    ms_boot_get_coredump_summary(st.coredump_msg, sizeof(st.coredump_msg));
                    set_notice(&st, st.coredump_msg, 4);
                    break;
                case MS_ACT_OPEN_BOOT_FLASH:
                    /* Stay live in interactive MODO BOOT / FLASH screen with Web OTA + USB-C */
                    (void)ms_ota_web_start(st.wifi.connected ? st.wifi.ip : "");
                    ms_ota_web_get_state(&st.ota_web);
                    break;
                case MS_ACT_CLOSE_BOOT_FLASH:
                    ms_ota_web_stop();
                    ms_ota_web_get_state(&st.ota_web);
                    break;
                case MS_ACT_RUN_HW_PROBE:
                    probe_hw_buses(ctx, &st);
                    break;
                case MS_ACT_NOTE_NEW: {
                    char ts[16];
                    format_note_ts(&st, ts, sizeof(ts));
                    if (ms_notes_create(ts, &st.notes) == ESP_OK) {
                        uint8_t si = st.notes.selected;
                        (void)ms_sdcard_export_note(si, st.notes.items[si].title, st.notes.items[si].date, st.notes.items[si].body);
                        ms_sdcard_get_info(&st.sd);
                        set_notice(&st, st.sd.mounted ? "NOTA CREADA (NVS + SD)" : "NUEVA NOTA CREADA EN NVS", 2);
                    } else {
                        set_notice(&st, "LIMITE DE 6 NOTAS ALCANZADO", 3);
                    }
                    break;
                }
                case MS_ACT_NOTE_SAVE_TITLE: {
                    char ts[16];
                    format_note_ts(&st, ts, sizeof(ts));
                    if (ms_notes_set_title(st.notes.selected, st.connect_pass, ts, &st.notes) == ESP_OK) {
                        uint8_t si = st.notes.selected;
                        (void)ms_sdcard_export_note(si, st.notes.items[si].title, st.notes.items[si].date, st.notes.items[si].body);
                        ms_sdcard_get_info(&st.sd);
                        set_notice(&st, st.sd.mounted ? "TITULO GUARDADO (NVS + SD)" : "TITULO GUARDADO EN NVS", 2);
                    }
                    break;
                }
                case MS_ACT_NOTE_SAVE_BODY: {
                    char ts[16];
                    format_note_ts(&st, ts, sizeof(ts));
                    if (ms_notes_set_body(st.notes.selected, st.connect_pass, ts, &st.notes) == ESP_OK) {
                        uint8_t si = st.notes.selected;
                        (void)ms_sdcard_export_note(si, st.notes.items[si].title, st.notes.items[si].date, st.notes.items[si].body);
                        ms_sdcard_get_info(&st.sd);
                        set_notice(&st, st.sd.mounted ? "NOTA GUARDADA (NVS + SD)" : "NOTA GUARDADA EN NVS", 2);
                    }
                    break;
                }
                case MS_ACT_NOTE_DELETE:
                    if (ms_notes_delete(st.notes.selected, &st.notes) == ESP_OK) {
                        set_notice(&st, "NOTA ELIMINADA", 2);
                    }
                    break;
                case MS_ACT_SD_REMOUNT:
                    if (ms_sdcard_remount(&st.sd) == ESP_OK) {
                        (void)ms_sdcard_list_dir("/sdcard", &st.fs);
                        set_notice(&st, st.sd.status, 3);
                        ms_notif_push(&st, 1, st.sd.status);
                    } else {
                        set_notice(&st, "SIN TARJETA MICROSD DETECTADA", 3);
                    }
                    break;
                case MS_ACT_SD_FORMAT:
                    set_notice(&st, "FORMATEANDO MICROSD 100% FAT32...", 4);
                    ms_shell_publish(&st);
                    if (ms_sdcard_format_full(&st.sd) == ESP_OK) {
                        (void)ms_sdcard_list_dir("/sdcard", &st.fs);
                        set_notice(&st, st.sd.status, 3);
                        ms_notif_push(&st, 1, st.sd.status);
                    } else {
                        set_notice(&st, "INSERTA UNA MICROSD PARA FORMATEAR", 3);
                    }
                    break;
                case MS_ACT_SD_FLASH_FW:
                    set_notice(&st, "FLASHEANDO /sdcard/firmware.bin...", 4);
                    ms_shell_publish(&st);
                    if (ms_sdcard_flash_firmware_bin() == ESP_OK) {
                        perform_animated_reboot(ctx, &st, MS_BOOT_MODE_NORMAL, "Firmware SD OK - Reiniciando...");
                    } else {
                        set_notice(&st, "NO SE ENCONTRO /sdcard/firmware.bin", 3);
                    }
                    break;
                case MS_ACT_FS_OPEN:
                    if (!st.sd.mounted) {
                        (void)ms_sdcard_remount(&st.sd);
                    }
                    if (st.sd.mounted) {
                        const char *p = st.fs.cur_path[0] ? st.fs.cur_path : "/sdcard";
                        (void)ms_sdcard_list_dir(p, &st.fs);
                        ms_sdcard_get_info(&st.sd);
                    }
                    break;
                case MS_ACT_FS_UP:
                    if (st.sd.mounted) {
                        char *slash = strrchr(st.fs.cur_path, '/');
                        if (slash && slash > st.fs.cur_path) {
                            *slash = '\0';
                            if (strlen(st.fs.cur_path) < 7) {
                                snprintf(st.fs.cur_path, sizeof(st.fs.cur_path), "%s", "/sdcard");
                            }
                        } else {
                            snprintf(st.fs.cur_path, sizeof(st.fs.cur_path), "%s", "/sdcard");
                        }
                        (void)ms_sdcard_list_dir(st.fs.cur_path, &st.fs);
                    }
                    break;
                case MS_ACT_FS_SELECT:
                    if (st.sd.mounted && st.fs.selected >= 0 && st.fs.selected < (int8_t)st.fs.count) {
                        ms_fs_entry_t sel = st.fs.entries[st.fs.selected];
                        if (sel.is_dir) {
                            char nextp[MS_FS_PATH_MAX];
                            snprintf(nextp, sizeof(nextp), "%.30s/%.16s", st.fs.cur_path, sel.name);
                            (void)ms_sdcard_list_dir(nextp, &st.fs);
                        } else {
                            (void)ms_sdcard_read_preview(st.fs.cur_path, sel.name, sel.size_bytes, &st.fs);
                        }
                    }
                    break;
                case MS_ACT_FS_DELETE:
                    if (st.sd.mounted && st.fs.selected >= 0 && st.fs.selected < (int8_t)st.fs.count) {
                        char target_name[MS_FS_NAME_MAX];
                        snprintf(target_name, sizeof(target_name), "%s", st.fs.entries[st.fs.selected].name);
                        if (ms_sdcard_delete_entry(st.fs.cur_path, target_name) == ESP_OK) {
                            (void)ms_sdcard_list_dir(st.fs.cur_path, &st.fs);
                            ms_sdcard_get_info(&st.sd);
                            set_notice(&st, "ARCHIVO ELIMINADO DE MICROSD", 2);
                        } else {
                            set_notice(&st, "NO SE PUDO BORRAR (CARPETA NO VACIA?)", 3);
                        }
                    }
                    break;
                case MS_ACT_FS_FLASH_SEL:
                    if (st.sd.mounted && st.fs.preview_open && st.fs.preview_is_bin) {
                        char fpath[88];
                        snprintf(fpath, sizeof(fpath), "%.47s/%.27s", st.fs.cur_path, st.fs.preview_name);
                        set_notice(&st, "FLASHEANDO BINARIO DESDE SD...", 4);
                        ms_shell_publish(&st);
                        if (ms_sdcard_flash_path(fpath) == ESP_OK) {
                            perform_animated_reboot(ctx, &st, MS_BOOT_MODE_NORMAL, "Firmware SD OK - Reiniciando...");
                        } else {
                            set_notice(&st, "ERROR AL FLASHEAR BINARIO SD", 3);
                        }
                    }
                    break;
                case MS_ACT_OTA_ROLLBACK:
                    if (ms_boot_try_ota_rollback() != ESP_OK) {
                        set_notice(&st, "NO HAY OTRO SLOT OTA VALIDO", 3);
                    }
                    break;
                case MS_ACT_REBOOT_RECOVERY:
                    perform_animated_reboot(ctx, &st, MS_BOOT_MODE_RECOVERY, "Entrando a Recovery Pro...");
                    break;
                case MS_ACT_REBOOT_BOOT_FLASH:
                    perform_animated_reboot(ctx, &st, MS_BOOT_MODE_BOOT_FLASH, "Iniciando Modo Boot / Flash...");
                    break;
                case MS_ACT_REBOOT_NORMAL:
                    perform_animated_reboot(ctx, &st, MS_BOOT_MODE_NORMAL, "Reiniciando MetroSlashOS...");
                    break;
                default:
                    break;
            }
        }

        int64_t now_us = esp_timer_get_time();
        /* 500 ms BLE snapshot update strictly in Core 0 (never inside Core 1 LCD ISR!) */
        if (ctx->boot.mode == MS_BOOT_MODE_NORMAL && st.ble.enabled && (now_us - last_500ms_us) >= 500000LL) {
            ms_ble_get_snapshot(&st.ble);
            last_500ms_us = now_us;
            dirty = true;
        }
        if ((now_us - last_1s_us) >= 1000000LL) {
            uint32_t frames = display_rgb_get_frame_count();
            uint32_t df = frames - last_frames;
            double dt_s = (double)(now_us - last_1s_us) / 1000000.0;

            st.uptime_sec    = (uint32_t)((now_us - boot_us) / 1000000LL);
            st.fps_x10       = (uint32_t)((df * 10.0) / dt_s);
            st.peak_strip_us = display_rgb_get_peak_strip_cycles() / 240U;
            st.dma_underruns = display_rgb_get_underrun_count();
            update_memory_metrics(&st);

            if (st.page == MS_PAGE_BOOT_FLASH) {
                ms_ota_web_get_state(&st.ota_web);
            }

            /* Automatic MicroSD hot-plug detection every 3s while in Archivos or Ajustes */
            if (!st.sd.mounted && (st.uptime_sec % 3U == 0U) &&
                (st.page == MS_PAGE_FILES || (st.page == MS_PAGE_SYSTEM && st.sys_tab == 3))) {
                if (ms_sdcard_remount(&st.sd) == ESP_OK) {
                    (void)ms_sdcard_list_dir("/sdcard", &st.fs);
                    set_notice(&st, st.sd.status, 3);
                    ms_notif_push(&st, 1, st.sd.status);
                }
            }

            if (ctx->tsens) {
                float t_c = 0.0f;
                if (temperature_sensor_get_celsius(ctx->tsens, &t_c) == ESP_OK) {
                    st.temp_c_x10 = (int16_t)(t_c * 10.0f);
                }
            }

            if (ctx->boot.mode == MS_BOOT_MODE_NORMAL) {
                ms_wifi_get_snapshot(&st.wifi);
                ms_ble_get_snapshot(&st.ble);
                if (st.wifi.connected && !prev_wifi_conn) {
                    char msg[38];
                    snprintf(msg, sizeof(msg), "WI-FI: %s", st.wifi.ip);
                    ms_notif_push(&st, 1, msg);
                    char tline[54];
                    snprintf(tline, sizeof(tline), "[NET] Wi-Fi OK: %s", st.wifi.ip);
                    ms_term_push(&st, tline);
                }
                prev_wifi_conn = st.wifi.connected;
                if (st.wifi.time_synced && !prev_tz_notified) {
                    char msg[38];
                    snprintf(msg, sizeof(msg), "RELOJ SYNC (%s)", st.wifi.tz_label);
                    ms_notif_push(&st, 0, msg);
                    prev_tz_notified = true;
                }
            }

            time_t now_t = 0;
            time(&now_t);
            if (now_t > 1700000000) {
                time_t local_t = now_t + (time_t)st.wifi.tz_offset_min * 60;
                struct tm tm_now;
                gmtime_r(&local_t, &tm_now);
                ms_cal_sync_now(&st.cal, tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
                                tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec, true);
            } else {
                ms_cal_sync_now(&st.cal, 2026, 12, 25,
                                (int)((st.uptime_sec / 3600U) % 24U),
                                (int)((st.uptime_sec / 60U) % 60U),
                                (int)(st.uptime_sec % 60U), false);
            }

            if (!boot_confirmed && ctx->boot.mode == MS_BOOT_MODE_NORMAL && st.uptime_sec >= 10) {
                boot_confirmed = true;
                ms_boot_confirm_healthy();
            }

            last_frames = frames;
            last_1s_us  = now_us;
            dirty = true;
        }

        if (dirty) {
            ms_shell_publish(&st);
        }

        if ((now_us - last_log_us) >= 3000000LL) {
            ESP_LOGI(TAG, "STAT [%s] | %.1f FPS | strip=%lu/937us | SRAM=%luK | PSRAM=%luK | Temp=%.1fC | Time=%02u:%02u (%s)",
                     mstr,
                     st.fps_x10 / 10.0,
                     (unsigned long)st.peak_strip_us,
                     (unsigned long)st.sram_free_kb,
                     (unsigned long)st.psram_free_kb,
                     st.temp_c_x10 / 10.0,
                     (unsigned)st.cal.clock_hh,
                     (unsigned)st.cal.clock_mm,
                     st.wifi.tz_label);
            last_log_us = now_us;
        }
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "=== METROSLASH OS v5.0 (ESP-IDF Pure Zero-FB + Animated Boot/Shutdown + Unified Control Center) ===");

    /* 1. Shared I2C Master Bus (driver/i2c_master.h) on Core 0 */
    i2c_master_bus_config_t i2c_cfg = {
        .i2c_port   = I2C_NUM_0,
        .sda_io_num = BOARD_I2C_SDA_GPIO,
        .scl_io_num = BOARD_I2C_SCL_GPIO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags = { .enable_internal_pullup = true },
    };
    i2c_master_bus_handle_t i2c_bus = NULL;
    ESP_ERROR_CHECK(i2c_new_master_bus(&i2c_cfg, &i2c_bus));

    /* 2. CH422G BEFORE LCD & Touch: deterministic reset with LCD_BL=OFF until Core 1 renders clean Splash */
    ch422g_handle_t ch422g = NULL;
    ESP_ERROR_CHECK(ch422g_init(i2c_bus, BOARD_I2C_FREQ_HZ, &ch422g));
    ESP_ERROR_CHECK(ch422g_reset_lcd_and_touch(ch422g, BOARD_TOUCH_INT_GPIO));

    /* 3. GT911 Capacitive Touch at 0x5D on Core 0 */
    gt911_handle_t gt911 = NULL;
    ESP_ERROR_CHECK(gt911_init(i2c_bus, BOARD_I2C_FREQ_HZ, BOARD_TOUCH_INT_GPIO,
                               DISPLAY_RGB_H_RES, DISPLAY_RGB_V_RES, &gt911));

    /* Sample physical BOOT button (GPIO 0) & touch briefly BEFORE LCD_D6 claims GPIO 0 */
    bool touch_held = false;
    gpio_config_t boot_btn = {
        .pin_bit_mask = (1ULL << GPIO_NUM_0),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    (void)gpio_config(&boot_btn);
    if (gpio_get_level(GPIO_NUM_0) == 0) {
        touch_held = true;
    }
    gpio_reset_pin(GPIO_NUM_0); /* Release GPIO 0 cleanly before LCD_D6 takes it! */

    gt911_touch_data_t boot_td = {0};
    for (int i = 0; i < 6 && !touch_held; i++) {
        bool upd = false;
        if (gt911_read(gt911, &boot_td, &upd) == ESP_OK && upd && boot_td.pressed) {
            touch_held = true;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(25));
    }

    /* 4. Internal ESP32-S3 Die Temperature Sensor */
    temperature_sensor_handle_t tsens = NULL;
    temperature_sensor_config_t tcfg = TEMPERATURE_SENSOR_CONFIG_DEFAULT(10, 80);
    if (temperature_sensor_install(&tcfg, &tsens) == ESP_OK) {
        (void)temperature_sensor_enable(tsens);
    }

    /* 5. Dual-Boot Guard (NORMAL / RECOVERY / BOOT_FLASH via NVS + RTC) */
    static core0_ctx_t s_ctx;
    s_ctx.i2c_bus = i2c_bus;
    s_ctx.ch422g  = ch422g;
    s_ctx.gt911   = gt911;
    s_ctx.tsens   = tsens;
    ESP_ERROR_CHECK(ms_boot_init(touch_held, &s_ctx.boot));
    ms_shell_init(&s_ctx.boot);

    /* 6. RGB565 Zero-Framebuffer LCD strictly initialized & driven by Core 1 ISR */
    ESP_ERROR_CHECK(display_rgb_start_on_core1(ms_shell_render_strip_isr, NULL));

    /* 7. Core 0 System, Touch, Wi-Fi, On-Demand BLE & MicroSD FATFS Task */
    BaseType_t ok = xTaskCreatePinnedToCore(core0_system_task, "ms_core0", 8192, &s_ctx, 5, NULL, 0);
    ESP_ERROR_CHECK(ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}
