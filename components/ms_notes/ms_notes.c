#include "ms_notes.h"

#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "nvs.h"

static const char *TAG = "ms_notes";
static const char *NVS_NS = "ms_notes";

static ms_notes_snapshot_t s_notes = {0};

static void persist_all_nvs(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    (void)nvs_set_u8(h, "cnt", s_notes.count);
    for (uint8_t i = 0; i < MS_NOTES_MAX; i++) {
        char k_t[8], k_d[8], k_b[8];
        snprintf(k_t, sizeof(k_t), "t%u", (unsigned)i);
        snprintf(k_d, sizeof(k_d), "d%u", (unsigned)i);
        snprintf(k_b, sizeof(k_b), "b%u", (unsigned)i);
        if (i < s_notes.count && s_notes.items[i].used) {
            (void)nvs_set_str(h, k_t, s_notes.items[i].title);
            (void)nvs_set_str(h, k_d, s_notes.items[i].date);
            (void)nvs_set_str(h, k_b, s_notes.items[i].body);
        } else {
            (void)nvs_erase_key(h, k_t);
            (void)nvs_erase_key(h, k_d);
            (void)nvs_erase_key(h, k_b);
        }
    }
    (void)nvs_commit(h);
    nvs_close(h);
}

esp_err_t ms_notes_init(ms_notes_snapshot_t *out)
{
    memset(&s_notes, 0, sizeof(s_notes));

    nvs_handle_t h;
    bool loaded = false;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        uint8_t cnt = 0;
        if (nvs_get_u8(h, "cnt", &cnt) == ESP_OK) {
            if (cnt > MS_NOTES_MAX) cnt = MS_NOTES_MAX;
            for (uint8_t i = 0; i < cnt; i++) {
                char k_t[8], k_d[8], k_b[8];
                snprintf(k_t, sizeof(k_t), "t%u", (unsigned)i);
                snprintf(k_d, sizeof(k_d), "d%u", (unsigned)i);
                snprintf(k_b, sizeof(k_b), "b%u", (unsigned)i);

                size_t lt = sizeof(s_notes.items[i].title);
                size_t ld = sizeof(s_notes.items[i].date);
                size_t lb = sizeof(s_notes.items[i].body);
                (void)nvs_get_str(h, k_t, s_notes.items[i].title, &lt);
                (void)nvs_get_str(h, k_d, s_notes.items[i].date, &ld);
                (void)nvs_get_str(h, k_b, s_notes.items[i].body, &lb);
                if (s_notes.items[i].title[0] == '\0') {
                    snprintf(s_notes.items[i].title, sizeof(s_notes.items[i].title), "Nota %u", (unsigned)(i + 1));
                }
                s_notes.items[i].used = true;
            }
            s_notes.count = cnt;
            loaded = true;
        }
        nvs_close(h);
    }

    if (!loaded) {
        s_notes.count = 1;
        s_notes.selected = 0;
        s_notes.items[0].used = true;
        snprintf(s_notes.items[0].title, sizeof(s_notes.items[0].title), "%s", "Bienvenida");
        snprintf(s_notes.items[0].date,  sizeof(s_notes.items[0].date),  "%s", "MetroSlashOS");
        snprintf(s_notes.items[0].body,  sizeof(s_notes.items[0].body),  "%s",
                 "Toca el texto o el titulo para editar con teclado tactil. Tus notas se guardan en NVS.");
        persist_all_nvs();
    }

    ESP_LOGI(TAG, "Notes ready (%u/%u saved in NVS)", (unsigned)s_notes.count, (unsigned)MS_NOTES_MAX);
    if (out) *out = s_notes;
    return ESP_OK;
}

esp_err_t ms_notes_create(const char *timestamp, ms_notes_snapshot_t *out)
{
    if (s_notes.count >= MS_NOTES_MAX) {
        if (out) *out = s_notes;
        return ESP_ERR_NO_MEM;
    }
    uint8_t idx = s_notes.count++;
    memset(&s_notes.items[idx], 0, sizeof(s_notes.items[idx]));
    s_notes.items[idx].used = true;
    snprintf(s_notes.items[idx].title, sizeof(s_notes.items[idx].title), "Nota %u", (unsigned)(idx + 1));
    snprintf(s_notes.items[idx].date, sizeof(s_notes.items[idx].date), "%s",
             (timestamp && timestamp[0]) ? timestamp : "Nueva");
    s_notes.items[idx].body[0] = '\0';
    s_notes.selected = idx;

    persist_all_nvs();
    if (out) *out = s_notes;
    return ESP_OK;
}

esp_err_t ms_notes_set_title(uint8_t idx, const char *title, const char *timestamp, ms_notes_snapshot_t *out)
{
    if (idx >= s_notes.count) return ESP_ERR_INVALID_ARG;
    if (title && title[0] != '\0') {
        snprintf(s_notes.items[idx].title, sizeof(s_notes.items[idx].title), "%s", title);
    } else {
        snprintf(s_notes.items[idx].title, sizeof(s_notes.items[idx].title), "Nota %u", (unsigned)(idx + 1));
    }
    if (timestamp && timestamp[0] != '\0') {
        snprintf(s_notes.items[idx].date, sizeof(s_notes.items[idx].date), "%s", timestamp);
    }
    s_notes.selected = idx;
    persist_all_nvs();
    if (out) *out = s_notes;
    return ESP_OK;
}

esp_err_t ms_notes_set_body(uint8_t idx, const char *body, const char *timestamp, ms_notes_snapshot_t *out)
{
    if (idx >= s_notes.count) return ESP_ERR_INVALID_ARG;
    snprintf(s_notes.items[idx].body, sizeof(s_notes.items[idx].body), "%s", body ? body : "");
    if (timestamp && timestamp[0] != '\0') {
        snprintf(s_notes.items[idx].date, sizeof(s_notes.items[idx].date), "%s", timestamp);
    }
    s_notes.selected = idx;
    persist_all_nvs();
    if (out) *out = s_notes;
    return ESP_OK;
}

esp_err_t ms_notes_delete(uint8_t idx, ms_notes_snapshot_t *out)
{
    if (idx >= s_notes.count) return ESP_ERR_INVALID_ARG;
    for (uint8_t i = idx; i + 1 < s_notes.count; i++) {
        s_notes.items[i] = s_notes.items[i + 1];
    }
    s_notes.count--;
    memset(&s_notes.items[s_notes.count], 0, sizeof(s_notes.items[0]));
    if (s_notes.selected >= s_notes.count && s_notes.count > 0) {
        s_notes.selected = s_notes.count - 1;
    } else if (s_notes.count == 0) {
        s_notes.selected = 0;
    }
    persist_all_nvs();
    if (out) *out = s_notes;
    return ESP_OK;
}

void ms_notes_get_snapshot(ms_notes_snapshot_t *out)
{
    if (out) *out = s_notes;
}
