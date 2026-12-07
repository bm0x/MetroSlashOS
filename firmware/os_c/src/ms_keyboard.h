#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "ms_gfx.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*ms_kb_done_cb_t)(const char* text, bool accepted);

bool ms_kb_is_open(void);
void ms_kb_open(const char* title, const char* initial_text, int max_len, bool mask_pass, ms_kb_done_cb_t cb);
void ms_kb_close(void);
void ms_kb_draw(const ms_theme_t* th, bool touch_down, int16_t tx, int16_t ty);
void ms_kb_handle_tap(int16_t tx, int16_t ty);

#ifdef __cplusplus
}
#endif
