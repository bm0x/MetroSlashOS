#include "ms_keyboard.h"
#include <string.h>
#include <stdio.h>

static bool s_open = false;
static bool s_mask = false;
static int  s_mode = 0; // 0=lower, 1=UPPER, 2=SYM
static int  s_maxLen = 64;
static char s_title[48];
static char s_buf[140];
static ms_kb_done_cb_t s_cb = NULL;

static const char* kRows[3][3] = {
  { "qwertyuiop", "asdfghjkl", "zxcvbnm.-" },
  { "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM_@" },
  { "1234567890", "!#$%&/()=", ":;+-*?.,@" }
};

bool ms_kb_is_open(void) { return s_open; }

void ms_kb_open(const char* title, const char* initial_text, int max_len, bool mask_pass, ms_kb_done_cb_t cb) {
  s_open = true;
  s_mask = mask_pass;
  s_mode = 0;
  s_maxLen = (max_len > 127) ? 127 : max_len;
  s_cb = cb;
  snprintf(s_title, sizeof(s_title), "%s", title ? title : "ENTRADA");
  snprintf(s_buf, sizeof(s_buf), "%s", initial_text ? initial_text : "");
}

void ms_kb_close(void) {
  s_open = false;
  s_cb = NULL;
}

static ms_rect_t key_rect(int row, int col, int count) {
  int totalW = 776;
  int gap = 6;
  int kw = (totalW - gap * (count - 1)) / count;
  int startX = 12 + (totalW - (kw * count + gap * (count - 1))) / 2;
  ms_rect_t r = { startX + col * (kw + gap), 192 + row * 68, kw, 60 };
  return r;
}

void ms_kb_draw(const ms_theme_t* th, bool touch_down, int16_t tx, int16_t ty) {
  if (!s_open) return;
  ms_gfx_clear(th->bg);
  ms_gfx_card(12, 14, 776, 162, th->surface, th->accent, 2);
  ms_gfx_text(28, 28, s_title, 2, th->accent, false);

  // Input display box
  ms_gfx_card(28, 66, 744, 54, th->bg, th->border, 1);
  char disp[144];
  size_t len = strlen(s_buf);
  if (s_mask && len > 0) {
    size_t i;
    for (i = 0; i < len && i < 138; i++) disp[i] = (i == len - 1) ? s_buf[i] : '*';
    disp[i] = '_'; disp[i + 1] = '\0';
  } else {
    snprintf(disp, sizeof(disp), "%s_", s_buf);
  }
  const char* show = disp;
  if (strlen(show) > 38) show = disp + strlen(disp) - 38;
  ms_gfx_text(42, 82, show, 3, th->text, false);

  char cnt[32];
  snprintf(cnt, sizeof(cnt), "%u / %d  ·  TECLADO C PURO", (unsigned)len, s_maxLen);
  ms_gfx_text(28, 138, cnt, 2, th->muted, false);

  // 3 letter/symbol rows
  for (int r = 0; r < 3; r++) {
    const char* str = kRows[s_mode][r];
    int n = (int)strlen(str);
    for (int c = 0; c < n; c++) {
      ms_rect_t kr = key_rect(r, c, n);
      char ch[2] = { str[c], '\0' };
      bool pr = touch_down && ms_rect_hit(kr, tx, ty);
      ms_gfx_button(kr, ch, 3, th->surface, th->border, th->text, pr);
    }
  }

  // Bottom action row (y = 398, h = 68)
  ms_rect_t bMode  = { 12,  398, 118, 68 };
  ms_rect_t bSpace = { 138, 398, 284, 68 };
  ms_rect_t bDel   = { 430, 398, 118, 68 };
  ms_rect_t bCanc  = { 556, 398, 112, 68 };
  ms_rect_t bOk    = { 676, 398, 112, 68 };

  const char* mTxt = (s_mode == 0) ? "MAY" : ((s_mode == 1) ? "SYM" : "abc");
  ms_gfx_button(bMode,  mTxt,      2, th->surface2, th->border, th->text,   touch_down && ms_rect_hit(bMode, tx, ty));
  ms_gfx_button(bSpace, "ESPACIO", 2, th->surface,  th->border, th->text,   touch_down && ms_rect_hit(bSpace, tx, ty));
  ms_gfx_button(bDel,   "BORRAR",  2, th->surface2, th->warn,   th->warn,   touch_down && ms_rect_hit(bDel, tx, ty));
  ms_gfx_button(bCanc,  "CERRAR",  2, th->surface2, th->border, th->muted,  touch_down && ms_rect_hit(bCanc, tx, ty));
  ms_gfx_button(bOk,    "OK",      3, th->accent,   th->accent, 0xFFFF,     touch_down && ms_rect_hit(bOk, tx, ty));
}

void ms_kb_handle_tap(int16_t tx, int16_t ty) {
  if (!s_open) return;
  for (int r = 0; r < 3; r++) {
    const char* str = kRows[s_mode][r];
    int n = (int)strlen(str);
    for (int c = 0; c < n; c++) {
      if (ms_rect_hit(key_rect(r, c, n), tx, ty)) {
        size_t len = strlen(s_buf);
        if ((int)len < s_maxLen) {
          s_buf[len] = str[c];
          s_buf[len + 1] = '\0';
        }
        return;
      }
    }
  }

  ms_rect_t bMode  = { 12,  398, 118, 68 };
  ms_rect_t bSpace = { 138, 398, 284, 68 };
  ms_rect_t bDel   = { 430, 398, 118, 68 };
  ms_rect_t bCanc  = { 556, 398, 112, 68 };
  ms_rect_t bOk    = { 676, 398, 112, 68 };

  if (ms_rect_hit(bMode, tx, ty)) {
    s_mode = (s_mode + 1) % 3;
  } else if (ms_rect_hit(bSpace, tx, ty)) {
    size_t len = strlen(s_buf);
    if ((int)len < s_maxLen) { s_buf[len] = ' '; s_buf[len + 1] = '\0'; }
  } else if (ms_rect_hit(bDel, tx, ty)) {
    size_t len = strlen(s_buf);
    if (len > 0) s_buf[len - 1] = '\0';
  } else if (ms_rect_hit(bCanc, tx, ty)) {
    ms_kb_done_cb_t cb = s_cb;
    s_open = false; s_cb = NULL;
    if (cb) cb(s_buf, false);
  } else if (ms_rect_hit(bOk, tx, ty)) {
    ms_kb_done_cb_t cb = s_cb;
    s_open = false; s_cb = NULL;
    if (cb) cb(s_buf, true);
  }
}
