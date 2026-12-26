#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "ch422g.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MS_FS_MAX_ENTRIES  12
#define MS_FS_NAME_MAX     28
#define MS_FS_PATH_MAX     48
#define MS_FS_PREVIEW_MAX  220

typedef struct {
    bool     mounted;
    bool     auto_formatted;
    bool     has_firmware_bin;
    uint32_t total_mb;
    uint32_t free_mb;
    char     card_name[12];
    char     status[36];
} ms_sdcard_info_t;

typedef struct {
    char     name[MS_FS_NAME_MAX];
    uint32_t size_bytes;
    bool     is_dir;
} ms_fs_entry_t;

typedef struct {
    char          cur_path[MS_FS_PATH_MAX];
    uint8_t       count;
    int8_t        selected;
    ms_fs_entry_t entries[MS_FS_MAX_ENTRIES];
    bool          preview_open;
    bool          preview_is_bin;
    char          preview_name[MS_FS_NAME_MAX];
    uint32_t      preview_size;
    char          preview_text[MS_FS_PREVIEW_MAX];
} ms_fs_view_t;

esp_err_t ms_sdcard_init(ch422g_handle_t ch422g, ms_sdcard_info_t *out);
esp_err_t ms_sdcard_remount(ms_sdcard_info_t *out);
esp_err_t ms_sdcard_format_full(ms_sdcard_info_t *out);
esp_err_t ms_sdcard_export_note(uint8_t idx, const char *title, const char *date, const char *body);
esp_err_t ms_sdcard_export_log(const char *line);
esp_err_t ms_sdcard_flash_path(const char *full_path);
esp_err_t ms_sdcard_flash_firmware_bin(void);
void      ms_sdcard_get_info(ms_sdcard_info_t *out);

/* Native File Explorer VFS helpers (Core 0 only) */
esp_err_t ms_sdcard_list_dir(const char *path, ms_fs_view_t *out);
esp_err_t ms_sdcard_read_preview(const char *dir_path, const char *name, uint32_t size_bytes, ms_fs_view_t *out);
esp_err_t ms_sdcard_delete_entry(const char *dir_path, const char *name);

#ifdef __cplusplus
}
#endif
