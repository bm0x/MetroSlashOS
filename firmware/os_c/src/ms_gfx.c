#include "ms_gfx.h"
#include "ms_hal.h"
#include "esp_timer.h"
#include <string.h>
#include <stdlib.h>

ms_perf_t g_ms_perf;

static uint16_t* s_buf = NULL;
static int64_t   s_frameStartUs = 0;
static int64_t   s_perfSampleUs = 0;
static uint32_t  s_lastVsync = 0;
static uint32_t  s_lastRender = 0;

static const ms_theme_t kThemes[4] = {
  // 0: NOTHING RED
  { "NOTHING RED",  0x0000, 0x1082, 0x18E3, 0x3186, 0xF7BE, 0x8C71, 0xD0C4, 0x2EA9, 0xFD20 },
  // 1: METRO CYAN
  { "METRO CYAN",   0x0000, 0x0882, 0x1104, 0x2208, 0xF7BE, 0x7BEF, 0x05BB, 0x2EA9, 0xFD20 },
  // 2: MATRIX GREEN
  { "MATRIX GREEN", 0x0000, 0x0861, 0x10C2, 0x2184, 0xEF7D, 0x6B6D, 0x26A8, 0x2EA9, 0xFD20 },
  // 3: AMBER DOT
  { "AMBER DOT",    0x0000, 0x1061, 0x20C2, 0x4184, 0xFFF8, 0xA4B0, 0xFD20, 0x2EA9, 0xF800 }
};

const ms_theme_t* ms_gfx_theme(uint8_t id) {
  if (id > 3) id = 0;
  return &kThemes[id];
}

// 5x7 ASCII font (0x20..0x7E) — clean, crisp, zero RAM allocation!
static const uint8_t kFont5x7[96][5] = {
  {0x00,0x00,0x00,0x00,0x00}, // ' '
  {0x00,0x00,0x5F,0x00,0x00}, // '!'
  {0x00,0x07,0x00,0x07,0x00}, // '"'
  {0x14,0x7F,0x14,0x7F,0x14}, // '#'
  {0x24,0x2A,0x7F,0x2A,0x12}, // '$'
  {0x23,0x13,0x08,0x64,0x62}, // '%'
  {0x36,0x49,0x55,0x22,0x50}, // '&'
  {0x00,0x05,0x03,0x00,0x00}, // '''
  {0x00,0x1C,0x22,0x41,0x00}, // '('
  {0x00,0x41,0x22,0x1C,0x00}, // ')'
  {0x14,0x08,0x3E,0x08,0x14}, // '*'
  {0x08,0x08,0x3E,0x08,0x08}, // '+'
  {0x00,0x50,0x30,0x00,0x00}, // ','
  {0x08,0x08,0x08,0x08,0x08}, // '-'
  {0x00,0x60,0x60,0x00,0x00}, // '.'
  {0x20,0x10,0x08,0x04,0x02}, // '/'
  {0x3E,0x51,0x49,0x45,0x3E}, // '0'
  {0x00,0x42,0x7F,0x40,0x00}, // '1'
  {0x42,0x61,0x51,0x49,0x46}, // '2'
  {0x21,0x41,0x45,0x4B,0x31}, // '3'
  {0x18,0x14,0x12,0x7F,0x10}, // '4'
  {0x27,0x45,0x45,0x45,0x39}, // '5'
  {0x3C,0x4A,0x49,0x49,0x30}, // '6'
  {0x01,0x71,0x09,0x05,0x03}, // '7'
  {0x36,0x49,0x49,0x49,0x36}, // '8'
  {0x06,0x49,0x49,0x29,0x1E}, // '9'
  {0x00,0x36,0x36,0x00,0x00}, // ':'
  {0x00,0x56,0x36,0x00,0x00}, // ';'
  {0x08,0x14,0x22,0x41,0x00}, // '<'
  {0x14,0x14,0x14,0x14,0x14}, // '='
  {0x00,0x41,0x22,0x14,0x08}, // '>'
  {0x02,0x01,0x51,0x09,0x06}, // '?'
  {0x32,0x49,0x79,0x41,0x3E}, // '@'
  {0x7E,0x11,0x11,0x11,0x7E}, // 'A'
  {0x7F,0x49,0x49,0x49,0x36}, // 'B'
  {0x3E,0x41,0x41,0x41,0x22}, // 'C'
  {0x7F,0x41,0x41,0x22,0x1C}, // 'D'
  {0x7F,0x49,0x49,0x49,0x41}, // 'E'
  {0x7F,0x09,0x09,0x09,0x01}, // 'F'
  {0x3E,0x41,0x49,0x49,0x7A}, // 'G'
  {0x7F,0x08,0x08,0x08,0x7F}, // 'H'
  {0x00,0x41,0x7F,0x41,0x00}, // 'I'
  {0x20,0x40,0x41,0x3F,0x01}, // 'J'
  {0x7F,0x08,0x14,0x22,0x41}, // 'K'
  {0x7F,0x40,0x40,0x40,0x40}, // 'L'
  {0x7F,0x02,0x0C,0x02,0x7F}, // 'M'
  {0x7F,0x04,0x08,0x10,0x7F}, // 'N'
  {0x3E,0x41,0x41,0x41,0x3E}, // 'O'
  {0x7F,0x09,0x09,0x09,0x06}, // 'P'
  {0x3E,0x41,0x51,0x21,0x5E}, // 'Q'
  {0x7F,0x09,0x19,0x29,0x46}, // 'R'
  {0x46,0x49,0x49,0x49,0x31}, // 'S'
  {0x01,0x01,0x7F,0x01,0x01}, // 'T'
  {0x3F,0x40,0x40,0x40,0x3F}, // 'U'
  {0x1F,0x20,0x40,0x20,0x1F}, // 'V'
  {0x3F,0x40,0x38,0x40,0x3F}, // 'W'
  {0x63,0x14,0x08,0x14,0x63}, // 'X'
  {0x07,0x08,0x70,0x08,0x07}, // 'Y'
  {0x61,0x51,0x49,0x45,0x43}, // 'Z'
  {0x00,0x7F,0x41,0x41,0x00}, // '['
  {0x02,0x04,0x08,0x10,0x20}, // '\'
  {0x00,0x41,0x41,0x7F,0x00}, // ']'
  {0x04,0x02,0x01,0x02,0x04}, // '^'
  {0x40,0x40,0x40,0x40,0x40}, // '_'
  {0x00,0x01,0x02,0x04,0x00}, // '`'
  {0x20,0x54,0x54,0x54,0x78}, // 'a'
  {0x7F,0x48,0x44,0x44,0x38}, // 'b'
  {0x38,0x44,0x44,0x44,0x20}, // 'c'
  {0x38,0x44,0x44,0x48,0x7F}, // 'd'
  {0x38,0x54,0x54,0x54,0x18}, // 'e'
  {0x08,0x7E,0x09,0x01,0x02}, // 'f'
  {0x0C,0x52,0x52,0x52,0x3E}, // 'g'
  {0x7F,0x08,0x04,0x04,0x78}, // 'h'
  {0x00,0x44,0x7D,0x40,0x00}, // 'i'
  {0x20,0x40,0x44,0x3D,0x00}, // 'j'
  {0x7F,0x10,0x28,0x44,0x00}, // 'k'
  {0x00,0x41,0x7F,0x40,0x00}, // 'l'
  {0x7C,0x04,0x18,0x04,0x78}, // 'm'
  {0x7C,0x08,0x04,0x04,0x78}, // 'n'
  {0x38,0x44,0x44,0x44,0x38}, // 'o'
  {0x7C,0x14,0x14,0x14,0x08}, // 'p'
  {0x08,0x14,0x14,0x18,0x7C}, // 'q'
  {0x7C,0x08,0x04,0x04,0x08}, // 'r'
  {0x48,0x54,0x54,0x54,0x20}, // 's'
  {0x04,0x3F,0x44,0x40,0x20}, // 't'
  {0x3C,0x40,0x40,0x20,0x7C}, // 'u'
  {0x1C,0x20,0x40,0x20,0x1C}, // 'v'
  {0x3C,0x40,0x30,0x40,0x3C}, // 'w'
  {0x44,0x28,0x10,0x28,0x44}, // 'x'
  {0x0C,0x50,0x50,0x50,0x3C}, // 'y'
  {0x44,0x64,0x54,0x4C,0x44}, // 'z'
  {0x00,0x08,0x36,0x41,0x00}, // '{'
  {0x00,0x00,0x7F,0x00,0x00}, // '|'
  {0x00,0x41,0x36,0x08,0x00}, // '}'
  {0x08,0x04,0x08,0x10,0x08}, // '~'
  {0x00,0x00,0x00,0x00,0x00}
};

static int s_dirtyY1 = MS_LCD_H;
static int s_dirtyY2 = -1;

uint16_t* ms_gfx_begin_frame(void) {
  s_frameStartUs = esp_timer_get_time();
  s_buf = rgb_antitear_pick_free_fb(&g_ms_hw.antitear);
  s_dirtyY1 = MS_LCD_H;
  s_dirtyY2 = -1;
  return s_buf;
}

void ms_gfx_mark_dirty_rows(int y1, int y2) {
  if (y1 < 0) y1 = 0;
  if (y2 >= MS_LCD_H) y2 = MS_LCD_H - 1;
  if (y1 < s_dirtyY1) s_dirtyY1 = y1;
  if (y2 > s_dirtyY2) s_dirtyY2 = y2;
}

static void finish_frame_internal(bool full_screen) {
  if (!s_buf) return;
  int64_t drawUs = esp_timer_get_time() - s_frameStartUs;
  g_ms_perf.last_frame_us = (uint32_t)drawUs;
  g_ms_perf.avg_frame_us = (g_ms_perf.avg_frame_us == 0)
                             ? (uint32_t)drawUs
                             : ((g_ms_perf.avg_frame_us * 7 + (uint32_t)drawUs) >> 3);

  if (full_screen || s_dirtyY2 < s_dirtyY1) {
    rgb_antitear_mark_dirty(&g_ms_hw.antitear, 0, MS_LCD_H - 1);
  } else {
    rgb_antitear_mark_dirty(&g_ms_hw.antitear, s_dirtyY1, s_dirtyY2);
  }

  // TRUE Hardware Triple-Buffer Mailbox Commit -> 1:1 VSYNC consistency!
  if (g_ms_hw.triple_fb) {
    rgb_antitear_commit_triple(&g_ms_hw.antitear, s_buf);
  } else {
    rgb_antitear_commit_frame(&g_ms_hw.antitear, s_buf);
  }
  g_ms_perf.frame_count++;
  s_buf = NULL;

  int64_t now = esp_timer_get_time();
  if (s_perfSampleUs == 0) {
    s_perfSampleUs = now;
    s_lastVsync = g_ms_hw.antitear.vsync_count;
    s_lastRender = g_ms_perf.frame_count;
  } else if (now - s_perfSampleUs >= 500000LL) {
    uint32_t curV = g_ms_hw.antitear.vsync_count;
    uint32_t curR = g_ms_perf.frame_count;
    int64_t dt = now - s_perfSampleUs;
    g_ms_perf.vsync_hz   = (uint32_t)(((int64_t)(curV - s_lastVsync) * 1000000LL) / dt);
    g_ms_perf.render_fps = (uint32_t)(((int64_t)(curR - s_lastRender) * 1000000LL) / dt);
    s_lastVsync = curV;
    s_lastRender = curR;
    s_perfSampleUs = now;

    int idx = g_ms_perf.hist_idx;
    g_ms_perf.fps_hist[idx] = (uint8_t)(g_ms_perf.render_fps > 60 ? 60 : g_ms_perf.render_fps);
    g_ms_perf.hz_hist[idx]  = (uint8_t)(g_ms_perf.vsync_hz   > 60 ? 60 : g_ms_perf.vsync_hz);
    g_ms_perf.hist_idx = (idx + 1) % 60;
  }
}

void ms_gfx_end_frame(void) {
  finish_frame_internal(true);
}

void ms_gfx_end_partial_frame(void) {
  finish_frame_internal(false);
}

void ms_gfx_sync_all_fbs(void (*draw_full_screen)(void)) {
  if (!draw_full_screen) return;
  s_buf = rgb_antitear_pick_free_fb(&g_ms_hw.antitear);
  draw_full_screen();
  uint16_t* done = s_buf;
  s_buf = NULL;
  rgb_antitear_sync_both_fbs(&g_ms_hw.antitear, done);
}

void ms_gfx_present_transition(rgb_trans_type_t type, int top_static_rows, uint16_t accent, int frames,
                               void (*draw_new_screen)(void)) {
  if (!draw_new_screen) return;
  if (type == RGB_TRANS_NONE || !g_ms_hw.antitear_ok) {
    ms_gfx_begin_frame();
    draw_new_screen();
    ms_gfx_end_frame();
    return;
  }
  // 1. Capture live front_fb as OLD
  rgb_transition_capture_old(&g_ms_hw.antitear);
  // 2. Render NEW off-screen into free FB without flipping
  s_buf = rgb_antitear_pick_free_fb(&g_ms_hw.antitear);
  draw_new_screen();
  rgb_transition_capture_new(&g_ms_hw.antitear, s_buf);
  s_buf = NULL;
  // 3. Play locked 40-45 FPS pure-C Triple-FB hardware transition!
  rgb_transition_play(&g_ms_hw.antitear, type, top_static_rows, accent, frames);
}

static inline void fill_span32(uint16_t* dst, int count, uint16_t color) {
  if (color == 0) {
    memset(dst, 0, (size_t)count * 2);
    return;
  }
  if (((uintptr_t)dst & 2) && count > 0) {
    *dst++ = color;
    count--;
  }
  uint32_t pair = ((uint32_t)color << 16) | (uint32_t)color;
  uint32_t* p32 = (uint32_t*)dst;
  int pairs = count >> 1;
  while (pairs >= 4) {
    p32[0] = pair; p32[1] = pair; p32[2] = pair; p32[3] = pair;
    p32 += 4;
    pairs -= 4;
  }
  while (pairs-- > 0) *p32++ = pair;
  if (count & 1) *((uint16_t*)p32) = color;
}

void ms_gfx_clear(uint16_t color) {
  if (!s_buf) return;
  fill_span32(s_buf, MS_LCD_W * MS_LCD_H, color);
}

void ms_gfx_fill_rect(int x, int y, int w, int h, uint16_t color) {
  if (!s_buf) return;
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > MS_LCD_W) w = MS_LCD_W - x;
  if (y + h > MS_LCD_H) h = MS_LCD_H - y;
  if (w <= 0 || h <= 0) return;
  if (x == 0 && w == MS_LCD_W) {
    fill_span32(s_buf + y * MS_LCD_W, w * h, color);
    return;
  }
  for (int row = y; row < y + h; row++) {
    fill_span32(s_buf + row * MS_LCD_W + x, w, color);
  }
}

void ms_gfx_draw_hline(int x, int y, int w, uint16_t color) {
  ms_gfx_fill_rect(x, y, w, 1, color);
}

void ms_gfx_draw_vline(int x, int y, int h, uint16_t color) {
  ms_gfx_fill_rect(x, y, 1, h, color);
}

void ms_gfx_draw_rect(int x, int y, int w, int h, uint16_t color, int thick) {
  if (thick < 1) thick = 1;
  ms_gfx_fill_rect(x, y, w, thick, color);
  ms_gfx_fill_rect(x, y + h - thick, w, thick, color);
  ms_gfx_fill_rect(x, y, thick, h, color);
  ms_gfx_fill_rect(x + w - thick, y, thick, h, color);
}

void ms_gfx_draw_line(int x0, int y0, int x1, int y1, uint16_t color) {
  if (!s_buf) return;
  int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
  int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  while (true) {
    if (x0 >= 0 && x0 < MS_LCD_W && y0 >= 0 && y0 < MS_LCD_H) {
      s_buf[y0 * MS_LCD_W + x0] = color;
      if (y0 + 1 < MS_LCD_H) s_buf[(y0 + 1) * MS_LCD_W + x0] = color;
    }
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
  }
}

void ms_gfx_fill_circle(int cx, int cy, int r, uint16_t color) {
  if (!s_buf || r <= 0) return;
  for (int dy = -r; dy <= r; dy++) {
    int y = cy + dy;
    if (y < 0 || y >= MS_LCD_H) continue;
    int span = 0;
    while ((span + 1) * (span + 1) + dy * dy <= r * r) span++;
    int x0 = cx - span;
    int w = span * 2 + 1;
    if (x0 < 0) { w += x0; x0 = 0; }
    if (x0 + w > MS_LCD_W) w = MS_LCD_W - x0;
    if (w > 0) fill_span32(s_buf + y * MS_LCD_W + x0, w, color);
  }
}

void ms_gfx_dot_grid(int x, int y, int w, int h, int step, uint16_t color) {
  if (!s_buf || step < 4) return;
  for (int yy = y; yy < y + h && yy < MS_LCD_H; yy += step) {
    if (yy < 0) continue;
    uint16_t* row = s_buf + yy * MS_LCD_W;
    for (int xx = x; xx < x + w && xx < MS_LCD_W; xx += step) {
      if (xx >= 0) row[xx] = color;
    }
  }
}

void ms_gfx_card(int x, int y, int w, int h, uint16_t bg, uint16_t border, int thick) {
  ms_gfx_fill_rect(x, y, w, h, bg);
  if (thick > 0) ms_gfx_draw_rect(x, y, w, h, border, thick);
}

void ms_gfx_progress_bar(int x, int y, int w, int h, int pct, uint16_t bg, uint16_t fill, uint16_t border) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  ms_gfx_fill_rect(x, y, w, h, bg);
  int fw = ((w - 2) * pct) / 100;
  if (fw > 0) ms_gfx_fill_rect(x + 1, y + 1, fw, h - 2, fill);
  ms_gfx_draw_rect(x, y, w, h, border, 1);
}

// Map UTF-8 Spanish accents cleanly to ASCII uppercase/lowercase so every word is crisp!
static char decode_next_char(const char** p) {
  const unsigned char* s = (const unsigned char*)(*p);
  unsigned char c = *s++;
  if (c == 0xC3 && *s) {
    unsigned char c2 = *s++;
    *p = (const char*)s;
    switch (c2) {
      case 0x81: return 'A'; case 0xA1: return 'a';
      case 0x89: return 'E'; case 0xA9: return 'e';
      case 0x8D: return 'I'; case 0xAD: return 'i';
      case 0x93: return 'O'; case 0xB3: return 'o';
      case 0x9A: return 'U'; case 0xBA: return 'u';
      case 0x91: return 'N'; case 0xB1: return 'n';
      default:   return ' ';
    }
  } else if (c == 0xC2 && *s) {
    unsigned char c2 = *s++;
    *p = (const char*)s;
    if (c2 == 0xB7) return '.';
    if (c2 == 0xB0) return 'o';
    if (c2 == 0xA1) return '!';
    if (c2 == 0xBF) return '?';
    return ' ';
  }
  *p = (const char*)s;
  return (char)c;
}

int ms_gfx_text_width(const char* s, int scale) {
  if (!s || scale < 1) return 0;
  int n = 0;
  const char* p = s;
  while (*p) { decode_next_char(&p); n++; }
  return (n > 0) ? (n * 6 * scale - scale) : 0;
}

void ms_gfx_text(int x, int y, const char* s, int scale, uint16_t color, bool dot_matrix) {
  if (!s_buf || !s || scale < 1) return;
  int cx = x;
  int dot = (dot_matrix && scale >= 3) ? (scale - 1) : scale;
  const char* p = s;
  while (*p) {
    char ch = decode_next_char(&p);
    if (ch < 0x20 || ch > 0x7E) ch = ' ';
    const uint8_t* glyph = kFont5x7[ch - 0x20];
    if (cx + 5 * scale >= 0 && cx < MS_LCD_W) {
      for (int col = 0; col < 5; col++) {
        uint8_t bits = glyph[col];
        if (!bits) continue;
        int gx = cx + col * scale;
        for (int row = 0; row < 7; row++) {
          if (bits & (1 << row)) {
            ms_gfx_fill_rect(gx, y + row * scale, dot, dot, color);
          }
        }
      }
    }
    cx += 6 * scale;
    if (cx >= MS_LCD_W) break;
  }
}

void ms_gfx_text_center(int x, int y, int w, int h, const char* s, int scale, uint16_t color, bool dot_matrix) {
  int tw = ms_gfx_text_width(s, scale);
  int th = 7 * scale;
  int tx = x + (w - tw) / 2;
  int ty = y + (h - th) / 2;
  ms_gfx_text(tx, ty, s, scale, color, dot_matrix);
}

void ms_gfx_text_wrap(int x, int y, int max_w, int max_lines, const char* s, int scale, uint16_t color) {
  if (!s || scale < 1) return;
  int charsPerLine = max_w / (6 * scale);
  if (charsPerLine < 4) charsPerLine = 4;
  char line[128];
  const char* p = s;
  int ln = 0;
  while (*p && ln < max_lines) {
    int n = 0;
    while (*p && *p != '\n' && n < charsPerLine && n < 120) {
      line[n++] = decode_next_char(&p);
    }
    if (*p == '\n') p++;
    line[n] = '\0';
    ms_gfx_text(x, y + ln * (9 * scale), line, scale, color, false);
    ln++;
  }
}

void ms_gfx_button(ms_rect_t r, const char* label, int scale, uint16_t bg, uint16_t border, uint16_t fg, bool pressed) {
  ms_gfx_card(r.x, r.y, r.w, r.h, pressed ? border : bg, border, pressed ? 2 : 1);
  ms_gfx_text_center(r.x, r.y, r.w, r.h, label, scale, pressed ? 0xFFFF : fg, false);
}
