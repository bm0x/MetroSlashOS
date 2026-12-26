#include "ms_sdcard.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/spi_common.h"
#include "driver/spi_master.h"
#include "driver/sdspi_host.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"

static const char *TAG = "ms_sdcard";

/* Waveshare ESP32-S3-Touch-LCD-7 MicroSD SPI2 Pinout (CS via CH422G EXIO4) */
#define MS_SD_MOUNT_POINT "/sdcard"
#define MS_SD_SPI_HOST    SPI2_HOST
#define MS_SD_PIN_MOSI    GPIO_NUM_11
#define MS_SD_PIN_CLK     GPIO_NUM_12
#define MS_SD_PIN_MISO    GPIO_NUM_13

static ch422g_handle_t  s_ch422g   = NULL;
static sdmmc_card_t    *s_card     = NULL;
static bool             s_bus_init = false;
static ms_sdcard_info_t s_info     = {0};

/**
 * @brief Sends >= 80 dummy SPI clocks with CH422G EXIO4 (SD_CS) = HIGH so freshly
 *        inserted SD/SDHC/SDXC cards reliably enter SPI mode per SD Physical Layer spec.
 */
static void sd_wakeup_dummy_clocks(void)
{
    if (!s_ch422g || !s_bus_init) return;

    (void)ch422g_set_pin(s_ch422g, CH422G_PIN_SD_CS, true);
    vTaskDelay(pdMS_TO_TICKS(5));

    spi_device_interface_config_t dummy_cfg = {
        .clock_speed_hz = 400000,
        .mode           = 0,
        .spics_io_num   = GPIO_NUM_NC,
        .queue_size     = 1,
    };
    spi_device_handle_t h = NULL;
    if (spi_bus_add_device(MS_SD_SPI_HOST, &dummy_cfg, &h) == ESP_OK) {
        uint8_t ff[16];
        memset(ff, 0xFF, sizeof(ff));
        spi_transaction_t t = {
            .length    = sizeof(ff) * 8,
            .tx_buffer = ff,
        };
        (void)spi_device_polling_transmit(h, &t);
        (void)spi_bus_remove_device(h);
    }
    vTaskDelay(pdMS_TO_TICKS(5));
}

/**
 * @brief Per-command CH422G EXIO4 (SD_CS) wrapper around sdspi_host_do_transaction.
 *        Provides exact CS_LOW -> transaction -> CS_HIGH framing on Waveshare expander!
 */
static esp_err_t ms_sdspi_do_transaction(int slot, sdmmc_command_t *cmdinfo)
{
    if (!s_ch422g) {
        return sdspi_host_do_transaction(slot, cmdinfo);
    }

    if (cmdinfo && cmdinfo->opcode == 0) {
        /* CMD0 (GO_IDLE_STATE): ensure CS=HIGH briefly before asserting CS=LOW */
        (void)ch422g_set_pin(s_ch422g, CH422G_PIN_SD_CS, true);
        vTaskDelay(pdMS_TO_TICKS(2));
    }

    (void)ch422g_set_pin(s_ch422g, CH422G_PIN_SD_CS, false);
    esp_err_t err = sdspi_host_do_transaction(slot, cmdinfo);
    (void)ch422g_set_pin(s_ch422g, CH422G_PIN_SD_CS, true);
    return err;
}

static void ensure_dirs_and_probe(bool compute_free_space)
{
    (void)mkdir(MS_SD_MOUNT_POINT "/notes",   0755);
    (void)mkdir(MS_SD_MOUNT_POINT "/logs",    0755);
    (void)mkdir(MS_SD_MOUNT_POINT "/backups", 0755);

    struct stat st;
    s_info.has_firmware_bin = (stat(MS_SD_MOUNT_POINT "/firmware.bin", &st) == 0 && st.st_size > 16384);

    if (s_card) {
        uint64_t cap = ((uint64_t)s_card->csd.capacity) * s_card->csd.sector_size;
        s_info.total_mb = (uint32_t)(cap / (1024ULL * 1024ULL));
    }

    /* On SDXC cards (>32 GB), f_getfree() scans the entire FAT table (~14 s over SPI).
     * Keep boot & folder browsing instant (<50 ms) by only scanning FAT free space on <=32 GB cards. */
    if (compute_free_space && s_info.total_mb > 0 && s_info.total_mb <= 32768U) {
        uint64_t total_b = 0, free_b = 0;
        if (esp_vfs_fat_info(MS_SD_MOUNT_POINT, &total_b, &free_b) == ESP_OK) {
            s_info.total_mb = (uint32_t)(total_b / (1024ULL * 1024ULL));
            s_info.free_mb  = (uint32_t)(free_b  / (1024ULL * 1024ULL));
        }
    } else if (compute_free_space) {
        s_info.free_mb = s_info.total_mb;
    }
}

static esp_err_t do_mount_internal(void)
{
    if (!s_ch422g) return ESP_ERR_INVALID_STATE;

    if (!s_bus_init) {
        /* Enable internal pull-ups on SPI lines for clean SD detection & idle state */
        (void)gpio_set_pull_mode(MS_SD_PIN_MOSI, GPIO_PULLUP_ONLY);
        (void)gpio_set_pull_mode(MS_SD_PIN_MISO, GPIO_PULLUP_ONLY);
        (void)gpio_set_pull_mode(MS_SD_PIN_CLK,  GPIO_PULLUP_ONLY);

        spi_bus_config_t bus_cfg = {
            .mosi_io_num     = MS_SD_PIN_MOSI,
            .miso_io_num     = MS_SD_PIN_MISO,
            .sclk_io_num     = MS_SD_PIN_CLK,
            .quadwp_io_num   = -1,
            .quadhd_io_num   = -1,
            .max_transfer_sz = 4096,
        };
        esp_err_t berr = spi_bus_initialize(MS_SD_SPI_HOST, &bus_cfg, SPI_DMA_CH_AUTO);
        if (berr != ESP_OK && berr != ESP_ERR_INVALID_STATE) {
            ESP_LOGE(TAG, "spi_bus_initialize failed: %s", esp_err_to_name(berr));
            snprintf(s_info.status, sizeof(s_info.status), "%s", "ERROR BUS SPI2");
            return berr;
        }
        s_bus_init = true;
    }

    /* Send 128 wakeup clocks with CS=HIGH before SPI SD init */
    sd_wakeup_dummy_clocks();

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot           = MS_SD_SPI_HOST;
    host.max_freq_khz   = 10000; /* 10 MHz: maximum compatibility across SD/SDHC/SDXC cards */
    host.do_transaction = &ms_sdspi_do_transaction;

    sdspi_device_config_t slot_cfg = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_cfg.host_id = MS_SD_SPI_HOST;
    slot_cfg.gpio_cs = SDSPI_SLOT_NO_CS; /* Controlled per-command via CH422G EXIO4 */

    esp_vfs_fat_mount_config_t mount_cfg = {
        .format_if_mount_failed   = true, /* Auto-partition 100% + FAT32 if unformatted */
        .max_files                = 4,
        .allocation_unit_size     = 16 * 1024,
        .disk_status_check_enable = false,
        .use_one_fat              = false,
    };

    esp_err_t err = esp_vfs_fat_sdspi_mount(MS_SD_MOUNT_POINT, &host, &slot_cfg, &mount_cfg, &s_card);
    if (err != ESP_OK) {
        (void)ch422g_set_pin(s_ch422g, CH422G_PIN_SD_CS, true);
        s_card = NULL;
        s_info.mounted          = false;
        s_info.has_firmware_bin = false;
        s_info.total_mb         = 0;
        s_info.free_mb          = 0;
        snprintf(s_info.card_name, sizeof(s_info.card_name), "%s", "SIN SD");
        snprintf(s_info.status, sizeof(s_info.status), "%s", "SIN TARJETA MICROSD");
        ESP_LOGI(TAG, "No MicroSD card detected (%s)", esp_err_to_name(err));
        return err;
    }

    s_info.mounted = true;
    snprintf(s_info.card_name, sizeof(s_info.card_name), "%.8s", s_card->cid.name);
    ensure_dirs_and_probe(true);
    if (s_info.total_mb > 32768U) {
        snprintf(s_info.status, sizeof(s_info.status), "SD OK %lu GB",
                 (unsigned long)((s_info.total_mb + 512U) / 1024U));
    } else {
        snprintf(s_info.status, sizeof(s_info.status), "SD OK %lu/%lu MB",
                 (unsigned long)s_info.free_mb, (unsigned long)s_info.total_mb);
    }

    ESP_LOGI(TAG, "MicroSD mounted at %s | Name=%s | %lu MB free / %lu MB total | fw.bin=%d",
             MS_SD_MOUNT_POINT, s_info.card_name,
             (unsigned long)s_info.free_mb, (unsigned long)s_info.total_mb,
             s_info.has_firmware_bin ? 1 : 0);
    return ESP_OK;
}

esp_err_t ms_sdcard_init(ch422g_handle_t ch422g, ms_sdcard_info_t *out)
{
    s_ch422g = ch422g;
    memset(&s_info, 0, sizeof(s_info));
    snprintf(s_info.card_name, sizeof(s_info.card_name), "%s", "SIN SD");
    snprintf(s_info.status, sizeof(s_info.status), "%s", "SIN TARJETA MICROSD");

    esp_err_t err = do_mount_internal();
    if (out) *out = s_info;
    return err;
}

esp_err_t ms_sdcard_remount(ms_sdcard_info_t *out)
{
    if (s_info.mounted && s_card) {
        (void)esp_vfs_fat_sdcard_unmount(MS_SD_MOUNT_POINT, s_card);
        s_card = NULL;
        s_info.mounted = false;
        (void)ch422g_set_pin(s_ch422g, CH422G_PIN_SD_CS, true);
        vTaskDelay(pdMS_TO_TICKS(40));
    }
    esp_err_t err = do_mount_internal();
    if (out) *out = s_info;
    return err;
}

esp_err_t ms_sdcard_format_full(ms_sdcard_info_t *out)
{
    if (!s_info.mounted || !s_card) {
        esp_err_t merr = do_mount_internal();
        if (merr != ESP_OK) {
            if (out) *out = s_info;
            return merr;
        }
    }

    esp_vfs_fat_mount_config_t fmt_cfg = {
        .format_if_mount_failed   = true,
        .max_files                = 4,
        .allocation_unit_size     = 16 * 1024,
        .disk_status_check_enable = false,
        .use_one_fat              = false,
    };

    ESP_LOGW(TAG, "Formatting MicroSD (100%% partition + FAT32)...");
    esp_err_t err = esp_vfs_fat_sdcard_format_cfg(MS_SD_MOUNT_POINT, s_card, &fmt_cfg);
    if (err == ESP_OK) {
        s_info.auto_formatted = true;
        ensure_dirs_and_probe(true);
        snprintf(s_info.status, sizeof(s_info.status), "FORMATEADA %lu MB",
                 (unsigned long)s_info.total_mb);
        ESP_LOGI(TAG, "MicroSD formatted cleanly (%lu MB FAT32)", (unsigned long)s_info.total_mb);
    } else {
        snprintf(s_info.status, sizeof(s_info.status), "%s", "ERROR AL FORMATEAR SD");
        ESP_LOGE(TAG, "Format failed: %s", esp_err_to_name(err));
    }
    if (out) *out = s_info;
    return err;
}

esp_err_t ms_sdcard_export_note(uint8_t idx, const char *title, const char *date, const char *body)
{
    if (!s_info.mounted) return ESP_ERR_INVALID_STATE;
    char path[44];
    snprintf(path, sizeof(path), MS_SD_MOUNT_POINT "/notes/nota_%u.txt", (unsigned)(idx + 1));
    FILE *f = fopen(path, "w");
    if (!f) return ESP_FAIL;
    fprintf(f, "Titulo: %s\nFecha: %s\n---\n%s\n",
            title ? title : "", date ? date : "", body ? body : "");
    fclose(f);
    return ESP_OK;
}

esp_err_t ms_sdcard_export_log(const char *line)
{
    if (!s_info.mounted || !line) return ESP_ERR_INVALID_STATE;
    FILE *f = fopen(MS_SD_MOUNT_POINT "/logs/sys_log.txt", "a");
    if (!f) return ESP_FAIL;
    fprintf(f, "%s\n", line);
    fclose(f);
    return ESP_OK;
}

esp_err_t ms_sdcard_flash_path(const char *full_path)
{
    if (!s_info.mounted || !full_path) return ESP_ERR_INVALID_STATE;

    FILE *f = fopen(full_path, "rb");
    if (!f) {
        ESP_LOGW(TAG, "%s not found", full_path);
        return ESP_ERR_NOT_FOUND;
    }

    const esp_partition_t *dst = esp_ota_get_next_update_partition(NULL);
    if (!dst) {
        fclose(f);
        return ESP_ERR_NOT_FOUND;
    }

    uint8_t *buf = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) buf = malloc(4096);
    if (!buf) {
        fclose(f);
        return ESP_ERR_NO_MEM;
    }

    esp_ota_handle_t ota_h = 0;
    esp_err_t err = esp_ota_begin(dst, OTA_WITH_SEQUENTIAL_WRITES, &ota_h);
    if (err != ESP_OK) {
        free(buf);
        fclose(f);
        return err;
    }

    size_t n = 0;
    size_t total = 0;
    while ((n = fread(buf, 1, 4096, f)) > 0) {
        err = esp_ota_write(ota_h, buf, n);
        if (err != ESP_OK) break;
        total += n;
    }

    free(buf);
    fclose(f);

    if (err == ESP_OK && total > 16384) {
        err = esp_ota_end(ota_h);
        if (err == ESP_OK) {
            err = esp_ota_set_boot_partition(dst);
        }
    } else {
        (void)esp_ota_abort(ota_h);
        if (err == ESP_OK) err = ESP_ERR_INVALID_SIZE;
    }

    ESP_LOGI(TAG, "SD OTA flash (%s): %s (%u bytes -> %s)",
             full_path, esp_err_to_name(err), (unsigned)total, dst->label);
    return err;
}

esp_err_t ms_sdcard_flash_firmware_bin(void)
{
    return ms_sdcard_flash_path(MS_SD_MOUNT_POINT "/firmware.bin");
}

void ms_sdcard_get_info(ms_sdcard_info_t *out)
{
    if (out) *out = s_info;
}

/* ============================================================================
 * NATIVE FILE EXPLORER HELPERS (Core 0 VFS POSIX)
 * ============================================================================ */

static bool ends_with_bin(const char *name)
{
    size_t n = strlen(name);
    if (n < 4) return false;
    return (tolower((unsigned char)name[n - 4]) == '.' &&
            tolower((unsigned char)name[n - 3]) == 'b' &&
            tolower((unsigned char)name[n - 2]) == 'i' &&
            tolower((unsigned char)name[n - 1]) == 'n');
}

esp_err_t ms_sdcard_list_dir(const char *path, ms_fs_view_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    const char *dirp = (path && path[0] != '\0') ? path : MS_SD_MOUNT_POINT;

    memset(out, 0, sizeof(*out));
    snprintf(out->cur_path, sizeof(out->cur_path), "%s", dirp);
    out->selected = -1;

    if (!s_info.mounted) {
        return ESP_ERR_INVALID_STATE;
    }

    DIR *d = opendir(dirp);
    if (!d) {
        /* Fallback to root if subdir disappeared */
        snprintf(out->cur_path, sizeof(out->cur_path), "%s", MS_SD_MOUNT_POINT);
        d = opendir(MS_SD_MOUNT_POINT);
        if (!d) return ESP_FAIL;
    }

    ms_fs_entry_t files_tmp[MS_FS_MAX_ENTRIES];
    uint8_t n_dirs = 0, n_files = 0;
    int scanned = 0;

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL && scanned < 24) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        scanned++;
        bool is_dir = (ent->d_type == DT_DIR);
        if (is_dir && n_dirs >= MS_FS_MAX_ENTRIES) continue;
        if (!is_dir && n_files >= MS_FS_MAX_ENTRIES) continue;

        uint32_t sz = 0;
        if (!is_dir) {
            char full[88];
            snprintf(full, sizeof(full), "%.47s/%.27s", out->cur_path, ent->d_name);
            struct stat st;
            if (stat(full, &st) == 0) {
                is_dir = S_ISDIR(st.st_mode);
                sz = (uint32_t)st.st_size;
            }
        }
        if (is_dir) {
            if (n_dirs < MS_FS_MAX_ENTRIES) {
                snprintf(out->entries[n_dirs].name, sizeof(out->entries[n_dirs].name), "%.27s", ent->d_name);
                out->entries[n_dirs].size_bytes = 0;
                out->entries[n_dirs].is_dir     = true;
                n_dirs++;
            }
        } else {
            if (n_files < MS_FS_MAX_ENTRIES) {
                snprintf(files_tmp[n_files].name, sizeof(files_tmp[n_files].name), "%.27s", ent->d_name);
                files_tmp[n_files].size_bytes = sz;
                files_tmp[n_files].is_dir     = false;
                n_files++;
            }
        }
        if (n_dirs >= MS_FS_MAX_ENTRIES && n_files >= MS_FS_MAX_ENTRIES) break;
    }
    closedir(d);

    out->count = n_dirs;
    for (uint8_t i = 0; i < n_files && out->count < MS_FS_MAX_ENTRIES; i++) {
        out->entries[out->count++] = files_tmp[i];
    }

    return ESP_OK;
}

esp_err_t ms_sdcard_read_preview(const char *dir_path, const char *name, uint32_t size_bytes, ms_fs_view_t *out)
{
    if (!out || !dir_path || !name) return ESP_ERR_INVALID_ARG;
    out->preview_open   = true;
    out->preview_is_bin = ends_with_bin(name);
    out->preview_size   = size_bytes;
    snprintf(out->preview_name, sizeof(out->preview_name), "%s", name);
    out->preview_text[0] = '\0';

    if (out->preview_is_bin) {
        snprintf(out->preview_text, sizeof(out->preview_text),
                 "Binario firmware (%lu KB). Pulsa Flashear OTA para instalar.",
                 (unsigned long)((size_bytes + 1023U) / 1024U));
        return ESP_OK;
    }

    char full[88];
    snprintf(full, sizeof(full), "%.47s/%.27s", dir_path, name);
    FILE *f = fopen(full, "rb");
    if (!f) {
        snprintf(out->preview_text, sizeof(out->preview_text), "%s", "No se pudo abrir el archivo.");
        return ESP_FAIL;
    }

    uint8_t raw[MS_FS_PREVIEW_MAX];
    size_t nr = fread(raw, 1, sizeof(raw) - 1, f);
    fclose(f);

    size_t w = 0;
    for (size_t i = 0; i < nr && w < (sizeof(out->preview_text) - 1); i++) {
        uint8_t c = raw[i];
        if (c == '\r') continue;
        if (c == '\n' || c == '\t') {
            out->preview_text[w++] = ' ';
        } else if (c >= 0x20 && c <= 0x7E) {
            out->preview_text[w++] = (char)c;
        } else {
            out->preview_text[w++] = '.';
        }
    }
    out->preview_text[w] = '\0';
    if (w == 0) {
        snprintf(out->preview_text, sizeof(out->preview_text), "%s", "(Archivo vacio)");
    }
    return ESP_OK;
}

esp_err_t ms_sdcard_delete_entry(const char *dir_path, const char *name)
{
    if (!s_info.mounted || !dir_path || !name) return ESP_ERR_INVALID_ARG;
    char full[88];
    snprintf(full, sizeof(full), "%.47s/%.27s", dir_path, name);
    if (unlink(full) != 0) {
        if (rmdir(full) != 0) {
            return ESP_FAIL;
        }
    }
    return ESP_OK;
}
