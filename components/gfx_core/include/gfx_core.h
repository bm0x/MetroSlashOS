#pragma once

#include <stdint.h>
#include <stddef.h>
#include "esp_attr.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Compile-time RGB888 -> RGB565 helper */
#define GFX_RGB565(r, g, b) \
    ((uint16_t)((((uint16_t)(r) & 0xF8U) << 8) | (((uint16_t)(g) & 0xFCU) << 3) | (((uint16_t)(b) & 0xF8U) >> 3)))

#define GFX_SCREEN_WIDTH 800

typedef struct {
    uint16_t *buf;     /* Internal DMA SRAM bounce buffer */
    int       width;   /* Active screen width (800) */
    int       y_start; /* Inclusive first scanline of current strip */
    int       y_end;   /* Exclusive last scanline of current strip */
} gfx_strip_t;

/* Fixed-ABI 4-bit Alpha Map (A4) icon descriptor (DRAM_ATTR, MSB-first, 2 px/byte) */
typedef struct {
    uint16_t       width;
    uint16_t       height;
    uint16_t       stride;    /* bytes per row = (width + 1) / 2 */
    const uint8_t *data;      /* pointer to DRAM_ATTR 4-byte aligned array */
} gfx_icon_a4_t;

/* 8x8 ASCII bitmap font (0x20..0x7E) permanently resident in internal DRAM */
extern const uint8_t gfx_font8x8[95][8];

/* 16x24 modern bold sans-serif clock digits ('0'..'9') in internal DRAM */
extern const uint16_t gfx_digits16x24[10][24];

/* Rounded corner inset LUT for radius 10 in DRAM */
extern const uint8_t gfx_r10_inset[10];

static inline IRAM_ATTR void gfx_strip_clear(const gfx_strip_t *s, uint16_t color)
{
    int total_px = s->width * (s->y_end - s->y_start);
    uint32_t pair = ((uint32_t)color << 16) | (uint32_t)color;
    uint32_t *dst32 = (uint32_t *)s->buf;
    int pairs = total_px >> 1;
    int i = 0;
    for (; i + 7 < pairs; i += 8) {
        dst32[i + 0] = pair; dst32[i + 1] = pair;
        dst32[i + 2] = pair; dst32[i + 3] = pair;
        dst32[i + 4] = pair; dst32[i + 5] = pair;
        dst32[i + 6] = pair; dst32[i + 7] = pair;
    }
    for (; i < pairs; i++) {
        dst32[i] = pair;
    }
    if (total_px & 1) {
        s->buf[total_px - 1] = color;
    }
}

static inline IRAM_ATTR void gfx_strip_hline(const gfx_strip_t *s, int x0, int x1, int y, uint16_t color)
{
    if (y < s->y_start || y >= s->y_end) return;
    if (x0 < 0) x0 = 0;
    if (x1 > s->width) x1 = s->width;
    if (x0 >= x1) return;

    int rem = x1 - x0;
    uint16_t *p = s->buf + (y - s->y_start) * s->width + x0;
    if (((uintptr_t)p & 3U) && rem > 0) {
        *p++ = color;
        rem--;
    }
    uint32_t pair = ((uint32_t)color << 16) | (uint32_t)color;
    uint32_t *p32 = (uint32_t *)p;
    int pairs = rem >> 1;
    for (int i = 0; i < pairs; i++) {
        p32[i] = pair;
    }
    if (rem & 1) {
        ((uint16_t *)(p32 + pairs))[0] = color;
    }
}

static inline IRAM_ATTR void gfx_strip_fill_rect(const gfx_strip_t *s,
                                                 int x, int y, int w, int h,
                                                 uint16_t color)
{
    int y0 = (y > s->y_start) ? y : s->y_start;
    int y1 = (y + h < s->y_end) ? (y + h) : s->y_end;
    if (y0 >= y1) return;

    int x0 = (x > 0) ? x : 0;
    int x1 = (x + w < s->width) ? (x + w) : s->width;
    if (x0 >= x1) return;

    for (int row = y0; row < y1; row++) {
        gfx_strip_hline(s, x0, x1, row, color);
    }
}

static inline IRAM_ATTR void gfx_strip_draw_rect(const gfx_strip_t *s,
                                                 int x, int y, int w, int h,
                                                 int thickness, uint16_t color)
{
    if (thickness <= 0 || w <= 0 || h <= 0) return;
    gfx_strip_fill_rect(s, x, y, w, thickness, color);
    gfx_strip_fill_rect(s, x, y + h - thickness, w, thickness, color);
    gfx_strip_fill_rect(s, x, y + thickness, thickness, h - 2 * thickness, color);
    gfx_strip_fill_rect(s, x + w - thickness, y + thickness, thickness, h - 2 * thickness, color);
}

/* Fast rounded rectangle fill + optional 1px/2px border (radius = 10px, zero sqrt in ISR) */
static inline IRAM_ATTR void gfx_strip_rrect(const gfx_strip_t *s,
                                             int x, int y, int w, int h,
                                             uint16_t fill, uint16_t border)
{
    int y0 = (y > s->y_start) ? y : s->y_start;
    int y1 = (y + h < s->y_end) ? (y + h) : s->y_end;
    if (y0 >= y1 || w < 22 || h < 22) return;

    for (int row = y0; row < y1; row++) {
        int dy_top = row - y;
        int dy_bot = (y + h - 1) - row;
        int dy = (dy_top < dy_bot) ? dy_top : dy_bot;
        int ins = (dy < 10) ? (int)gfx_r10_inset[dy] : 0;

        int lx = x + ins;
        int rx = x + w - ins;
        if (dy == 0) {
            gfx_strip_hline(s, lx, rx, row, border);
        } else {
            int next_ins = (dy < 10) ? (int)gfx_r10_inset[dy - 1] : 0;
            int bw = (next_ins > ins) ? (next_ins - ins + 1) : 1;
            gfx_strip_hline(s, lx, lx + bw, row, border);
            gfx_strip_hline(s, lx + bw, rx - bw, row, fill);
            gfx_strip_hline(s, rx - bw, rx, row, border);
        }
    }
}

/* Small filled circle (r <= 12) for status dots & modern clock colon */
static inline IRAM_ATTR void gfx_strip_fill_circle(const gfx_strip_t *s,
                                                   int cx, int cy, int r,
                                                   uint16_t color)
{
    int y0 = (cy - r > s->y_start) ? (cy - r) : s->y_start;
    int y1 = (cy + r + 1 < s->y_end) ? (cy + r + 1) : s->y_end;
    if (y0 >= y1) return;

    int r2 = r * r;
    for (int row = y0; row < y1; row++) {
        int dy = row - cy;
        int dx = r;
        while (dx > 0 && (dx * dx + dy * dy) > r2) {
            dx--;
        }
        gfx_strip_hline(s, cx - dx, cx + dx + 1, row, color);
    }
}

static inline IRAM_ATTR void gfx_strip_draw_char(const gfx_strip_t *s,
                                                 int x, int y, char ch,
                                                 uint16_t fg, int scale)
{
    if (scale <= 0) return;
    int glyph_h = 8 * scale;
    if (y + glyph_h <= s->y_start || y >= s->y_end) return;
    int glyph_w = 8 * scale;
    if (x + glyph_w <= 0 || x >= s->width) return;

    unsigned char uc = (unsigned char)ch;
    if (uc < 0x20 || uc > 0x7E) uc = '?';
    const uint8_t *glyph = gfx_font8x8[uc - 0x20];

    int y0 = (y > s->y_start) ? y : s->y_start;
    int y1 = (y + glyph_h < s->y_end) ? (y + glyph_h) : s->y_end;

    for (int py = y0; py < y1; py++) {
        int dy = py - y;
        int gy = (scale == 1) ? dy : ((scale == 2) ? (dy >> 1) : (dy / scale));
        uint8_t bits = glyph[gy];
        if (!bits) continue;
        uint16_t *row_ptr = s->buf + (py - s->y_start) * s->width;
        for (int gx = 0; gx < 8; gx++) {
            if (bits & (0x80U >> gx)) {
                int px0 = x + gx * scale;
                int px1 = px0 + scale;
                if (px0 < 0) px0 = 0;
                if (px1 > s->width) px1 = s->width;
                for (int px = px0; px < px1; px++) {
                    row_ptr[px] = fg;
                }
            }
        }
    }
}

/* Draws a DRAM-resident null-terminated string onto the current strip. Returns ending X. */
static inline IRAM_ATTR int gfx_strip_draw_text(const gfx_strip_t *s,
                                                int x, int y, const char *str,
                                                uint16_t fg, int scale)
{
    if (!str || scale <= 0) return x;
    int adv = 8 * scale;
    int glyph_h = 8 * scale;
    int cur_x = x;

    if (y + glyph_h <= s->y_start || y >= s->y_end) {
        while (*str++) cur_x += adv;
        return cur_x;
    }

    while (*str) {
        gfx_strip_draw_char(s, cur_x, y, *str++, fg, scale);
        cur_x += adv;
    }
    return cur_x;
}

/* Draws a string with extra letter tracking (px) for clean minimalist subtitles */
static inline IRAM_ATTR int gfx_strip_draw_text_tracked(const gfx_strip_t *s,
                                                        int x, int y, const char *str,
                                                        uint16_t fg, int scale, int track_px)
{
    if (!str || scale <= 0) return x;
    int adv = 8 * scale + track_px;
    int glyph_h = 8 * scale;
    int cur_x = x;

    if (y + glyph_h <= s->y_start || y >= s->y_end) {
        while (*str++) cur_x += adv;
        return cur_x;
    }

    while (*str) {
        gfx_strip_draw_char(s, cur_x, y, *str++, fg, scale);
        cur_x += adv;
    }
    return cur_x;
}

/* Draws a crisp 16x24 modern bold sans-serif digit (0..9) scaled by `scale` (e.g. 3 => 48x72) */
static inline IRAM_ATTR void gfx_strip_draw_big_digit(const gfx_strip_t *s,
                                                      int x, int y, uint8_t digit,
                                                      uint16_t fg, int scale)
{
    if (digit > 9 || scale <= 0) return;
    int gh = 24 * scale;
    int gw = 16 * scale;
    if (y + gh <= s->y_start || y >= s->y_end) return;
    if (x + gw <= 0 || x >= s->width) return;

    const uint16_t *glyph = gfx_digits16x24[digit];
    int y0 = (y > s->y_start) ? y : s->y_start;
    int y1 = (y + gh < s->y_end) ? (y + gh) : s->y_end;

    for (int py = y0; py < y1; py++) {
        int gy = (py - y) / scale;
        uint16_t bits = glyph[gy];
        if (!bits) continue;
        uint16_t *row_ptr = s->buf + (py - s->y_start) * s->width;
        for (int gx = 0; gx < 16; gx++) {
            if (bits & (0x8000U >> gx)) {
                int px0 = x + gx * scale;
                int px1 = px0 + scale;
                if (px0 < 0) px0 = 0;
                if (px1 > s->width) px1 = s->width;
                for (int px = px0; px < px1; px++) {
                    row_ptr[px] = fg;
                }
            }
        }
    }
}

/* High-speed IRAM_ATTR 4-bit Alpha (A4) icon blitter with 32-bit RGB565 expansion (0x07E0F81F)
 * - O(1) vertical clipping against [strip_y0, strip_y0 + strip_h)
 * - Zero floating point, zero Flash/PSRAM reads (all icon data lives in DRAM_ATTR)
 * - alpha == 0: skip, alpha == 15: direct write, 1..14: exact fixed-point RGB565 alpha blend
 */
static inline IRAM_ATTR void gfx_draw_icon_a4_strip(uint16_t *strip_buf,
                                                    int strip_y0, int strip_h,
                                                    int x, int y,
                                                    const gfx_icon_a4_t *icon,
                                                    uint16_t fg_rgb565)
{
    if (!icon || !icon->data) return;

    int iw = (int)icon->width;
    int ih = (int)icon->height;
    int strip_y1 = strip_y0 + strip_h;

    /* O(1) vertical & horizontal reject */
    if (y >= strip_y1 || (y + ih) <= strip_y0) return;
    if (x >= GFX_SCREEN_WIDTH || (x + iw) <= 0) return;

    int y0 = (y > strip_y0) ? y : strip_y0;
    int y1 = (y + ih < strip_y1) ? (y + ih) : strip_y1;
    int x0 = (x > 0) ? x : 0;
    int x1 = (x + iw < GFX_SCREEN_WIDTH) ? (x + iw) : GFX_SCREEN_WIDTH;

    /* Pre-expand foreground RGB565 once: 00000 GGGGGG 00000 RRRRR 000000 BBBBB */
    uint32_t fg_exp = ((uint32_t)fg_rgb565 | ((uint32_t)fg_rgb565 << 16)) & 0x07E0F81FUL;
    int stride = (int)icon->stride;

    for (int py = y0; py < y1; py++) {
        const uint8_t *src_row = icon->data + (py - y) * stride;
        uint16_t      *dst_row = strip_buf + (py - strip_y0) * GFX_SCREEN_WIDTH;

        for (int px = x0; px < x1; px++) {
            int ix = px - x;
            uint8_t byte = src_row[ix >> 1];
            uint32_t alpha = (ix & 1) ? (uint32_t)(byte & 0x0FU) : (uint32_t)(byte >> 4);

            if (alpha == 0U) {
                continue;
            }
            if (alpha == 15U) {
                dst_row[px] = fg_rgb565;
            } else {
                uint32_t bg = (uint32_t)dst_row[px];
                uint32_t bg_exp = (bg | (bg << 16)) & 0x07E0F81FUL;
                /* Map 1..14 cleanly onto 1..15/16 unity weights (w + inv_w == 16) */
                uint32_t w = alpha + (alpha >> 3);
                uint32_t out_exp = ((fg_exp * w + bg_exp * (16U - w)) >> 4) & 0x07E0F81FUL;
                dst_row[px] = (uint16_t)(out_exp | (out_exp >> 16));
            }
        }
    }
}

static inline IRAM_ATTR void gfx_strip_draw_icon_a4(const gfx_strip_t *s,
                                                    int x, int y,
                                                    const gfx_icon_a4_t *icon,
                                                    uint16_t fg_rgb565)
{
    gfx_draw_icon_a4_strip(s->buf, s->y_start, s->y_end - s->y_start, x, y, icon, fg_rgb565);
}

/* Lock-free, IRAM-safe decimal uint32 formatter directly onto strip. Returns ending X. */
static inline IRAM_ATTR int gfx_strip_draw_u32(const gfx_strip_t *s,
                                               int x, int y, uint32_t val,
                                               uint16_t fg, int scale)
{
    char digits[12];
    int n = 0;
    if (val == 0) {
        digits[n++] = '0';
    } else {
        char rev[12];
        int r = 0;
        while (val > 0 && r < 11) {
            rev[r++] = (char)('0' + (val % 10U));
            val /= 10U;
        }
        while (r > 0) {
            digits[n++] = rev[--r];
        }
    }
    digits[n] = '\0';
    return gfx_strip_draw_text(s, x, y, digits, fg, scale);
}

#ifdef __cplusplus
}
#endif
