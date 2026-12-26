#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MS_NOTES_MAX       6
#define MS_NOTE_TITLE_MAX  24
#define MS_NOTE_DATE_MAX   16
#define MS_NOTE_BODY_MAX   168

typedef struct {
    bool used;
    char title[MS_NOTE_TITLE_MAX];
    char date[MS_NOTE_DATE_MAX];
    char body[MS_NOTE_BODY_MAX];
} ms_note_item_t;

typedef struct {
    uint8_t        count;
    uint8_t        selected;
    ms_note_item_t items[MS_NOTES_MAX];
} ms_notes_snapshot_t;

/**
 * @brief Loads persistent notes from NVS (Core 0). Seeds a welcome note on first boot.
 */
esp_err_t ms_notes_init(ms_notes_snapshot_t *out);

/**
 * @brief Creates a new empty note with current timestamp and selects it.
 */
esp_err_t ms_notes_create(const char *timestamp, ms_notes_snapshot_t *out);

/**
 * @brief Updates the title of note `idx` and persists to NVS.
 */
esp_err_t ms_notes_set_title(uint8_t idx, const char *title, const char *timestamp, ms_notes_snapshot_t *out);

/**
 * @brief Updates the body text of note `idx` and persists to NVS.
 */
esp_err_t ms_notes_set_body(uint8_t idx, const char *body, const char *timestamp, ms_notes_snapshot_t *out);

/**
 * @brief Deletes note `idx`, compacts remaining notes, and persists to NVS.
 */
esp_err_t ms_notes_delete(uint8_t idx, ms_notes_snapshot_t *out);

/**
 * @brief Copies current notes snapshot for lock-free UI publishing.
 */
void ms_notes_get_snapshot(ms_notes_snapshot_t *out);

#ifdef __cplusplus
}
#endif
