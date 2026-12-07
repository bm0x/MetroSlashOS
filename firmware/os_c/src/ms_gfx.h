#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "rgb_transition.h"

#ifdef __cplusplus
extern "C" {
#endif

static inline uint16_t ms_rgb565(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

typedef struct {
  const char* name;
  uint16_t bg;
  uint16_t surface;
  uint16_t surface2;
  uint16_t border;
  uint16_t text;
  uint16_t muted;
  uint16_t accent;
  uint16_t ok;
  uint16_t warn;
} ms_theme_t;

typedef struct {
  uint32_t vsync_hz;
  uint32_t render_fps;
  uint32_t last_frame_us;
  uint32_t avg_frame_us;
  uint32_t frame_count;
  uint8_t  fps_hist[60];
  uint8_t  hz_hist[60];
  int      hist_idx;
} ms_perf_t;

extern ms_perf_t g_ms_perf;

const ms_theme_t* ms_gfx_theme(uint8_t id);

// Frame lifecycle (TRUE 1:1 VSYNC-locked Triple-FB / Dual-FB)
uint16_t* ms_gfx_begin_frame(void);
void ms_gfx_end_frame(void);
void ms_gfx_sync_all_fbs(void (*draw_full_screen)(void));
void ms_gfx_mark_dirty_rows(int y1, int y2);
void ms_gfx_end_partial_frame(void);
void ms_gfx_present_transition(rgb_trans_type_t type, int top_static_rows, uint16_t accent, int frames,
                               void (*draw_new_screen)(void));

// Ultra-fast 32-bit RGB565 drawing primitives
void ms_gfx_clear(uint16_t color);
void ms_gfx_fill_rect(int x, int y, int w, int h, uint16_t color);
void ms_gfx_draw_rect(int x, int y, int w, int h, uint16_t color, int thick);
void ms_gfx_draw_hline(int x, int y, int w, uint16_t color);
void ms_gfx_draw_vline(int x, int y, int h, uint16_t color);
void ms_gfx_draw_line(int x0, int y0, int x1, int y1, uint16_t color);
void ms_gfx_fill_circle(int cx, int cy, int r, uint16_t color);
void ms_gfx_dot_grid(int x, int y, int w, int h, int step, uint16_t color);
void ms_gfx_card(int x, int y, int w, int h, uint16_t bg, uint16_t border, int thick);
void ms_gfx_progress_bar(int x, int y, int w, int h, int pct, uint16_t bg, uint16_t fill, uint16_t border);

// Crisp pure-C Font Engine (ASCII + Spanish glyphs, Dot-Matrix or Solid)
void ms_gfx_text(int x, int y, const char* s, int scale, uint16_t color, bool dot_matrix);
void ms_gfx_text_center(int x, int y, int w, int h, const char* s, int scale, uint16_t color, bool dot_matrix);
void ms_gfx_text_wrap(int x, int y, int max_w, int max_lines, const char* s, int scale, uint16_t color);
int  ms_gfx_text_width(const char* s, int scale);

// Button helper (draws Nothing-Metro tactile button and checks hit)
typedef struct {
  int x, y, w, h;
} ms_rect_t;

static inline bool ms_rect_hit(ms_rect_t r, int16_t tx, int16_t ty) {
  return (tx >= r.x && tx < r.x + r.w && ty >= r.y && ty < r.y + r.h);
}

void ms_gfx_button(ms_rect_t r, const char* label, int scale, uint16_t bg, uint16_t border, uint16_t fg, bool pressed);

#ifdef __cplusplus
}
#endif
