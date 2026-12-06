#include "rgb_transition.h"
#include "esp_heap_caps.h"
#include <string.h>

static uint16_t* s_snapOld = NULL;
static uint16_t* s_snapNew = NULL;
static uint32_t  s_w = 0;
static uint32_t  s_h = 0;
static size_t    s_bytes = 0;

bool rgb_transition_init(uint32_t h_res, uint32_t v_res) {
  s_w = h_res;
  s_h = v_res;
  s_bytes = (size_t)h_res * (size_t)v_res * sizeof(uint16_t);
  if (!s_snapOld) s_snapOld = (uint16_t*)heap_caps_malloc(s_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!s_snapNew) s_snapNew = (uint16_t*)heap_caps_malloc(s_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return (s_snapOld != NULL && s_snapNew != NULL);
}

void rgb_transition_capture_old(rgb_antitear_t* at) {
  if (!at || !s_snapOld || !at->front_fb) return;
  memcpy(s_snapOld, at->front_fb, s_bytes);
}

void rgb_transition_capture_new(rgb_antitear_t* at, const uint16_t* new_fb) {
  if (!at || !s_snapNew || !new_fb) return;
  memcpy(s_snapNew, new_fb, s_bytes);
}

// Smooth cubic ease-out in Q10 fixed-point (0..1024) — zero float overhead!
static inline int32_t ease_out_q10(int step, int total) {
  if (step <= 0) return 0;
  if (step >= total) return 1024;
  int32_t inv = 1024 - (step * 1024) / total; // 1024 -> 0
  int32_t inv2 = (inv * inv) >> 10;
  int32_t inv3 = (inv2 * inv) >> 10;
  return 1024 - inv3;
}

void rgb_transition_play(rgb_antitear_t* at,
                         rgb_trans_type_t type,
                         int top_static_rows,
                         uint16_t accent_rgb565,
                         int num_frames) {
  if (!at || !s_snapOld || !s_snapNew || type == RGB_TRANS_NONE) return;
  if (num_frames < 2) num_frames = 2;
  if (num_frames > 16) num_frames = 16;
  if (top_static_rows < 0) top_static_rows = 0;
  if (top_static_rows >= (int)s_h) top_static_rows = 0;

  const int w = (int)s_w;
  const int h = (int)s_h;
  const int content_h = h - top_static_rows;
  const size_t top_bytes = (size_t)top_static_rows * (size_t)w * sizeof(uint16_t);

  // Copy static status bar into all hardware FBs once before animating content rows!
  if (top_bytes > 0) {
    memcpy(at->fb0, s_snapNew, top_bytes);
    memcpy(at->fb1, s_snapNew, top_bytes);
    if (at->triple_fb && at->fb2) {
      memcpy(at->fb2, s_snapNew, top_bytes);
    }
  }

  for (int f = 1; f < num_frames; f++) {
    int32_t p = ease_out_q10(f, num_frames); // 0..1024
    uint16_t* dst = rgb_antitear_pick_free_fb(at);

    if (type == RGB_TRANS_PUSH_LEFT) {
      // New app slides in from right (splitX: w -> 0), old app parallax-shifts left by 0.35x
      int splitX = w - (int)((p * w) >> 10);
      int oldShift = (int)(((w - splitX) * 35) / 100);
      for (int y = top_static_rows; y < h; y++) {
        uint16_t* dRow = dst + y * w;
        const uint16_t* oRow = s_snapOld + y * w;
        const uint16_t* nRow = s_snapNew + y * w;
        if (splitX > 0) {
          int copyOld = splitX;
          int srcX = oldShift;
          if (srcX + copyOld > w) copyOld = w - srcX;
          if (copyOld > 0) memcpy(dRow, oRow + srcX, (size_t)copyOld * sizeof(uint16_t));
        }
        int newW = w - splitX;
        if (newW > 0) {
          memcpy(dRow + splitX, nRow, (size_t)newW * sizeof(uint16_t));
        }
        // Crisp 2px Nothing Red motion edge
        if (splitX >= 0 && splitX < w - 1) {
          dRow[splitX] = accent_rgb565;
          dRow[splitX + 1] = accent_rgb565;
        }
      }
    } else if (type == RGB_TRANS_POP_RIGHT) {
      // Current (old) app slides out to right (splitX: 0 -> w), previous/Home parallax-enters from left
      int splitX = (int)((p * w) >> 10);
      int newShift = (int)(((w - splitX) * 35) / 100);
      for (int y = top_static_rows; y < h; y++) {
        uint16_t* dRow = dst + y * w;
        const uint16_t* oRow = s_snapOld + y * w;
        const uint16_t* nRow = s_snapNew + y * w;
        if (splitX > 0) {
          int copyNew = splitX;
          int srcX = newShift;
          if (srcX + copyNew > w) srcX = w - copyNew;
          if (srcX < 0) srcX = 0;
          memcpy(dRow, nRow + srcX, (size_t)copyNew * sizeof(uint16_t));
        }
        int oldW = w - splitX;
        if (oldW > 0) {
          memcpy(dRow + splitX, oRow, (size_t)oldW * sizeof(uint16_t));
        }
        if (splitX > 1 && splitX < w) {
          dRow[splitX - 1] = accent_rgb565;
          dRow[splitX] = accent_rgb565;
        }
      }
    } else if (type == RGB_TRANS_HOME_UP) {
      // Current app glides upward off-screen, revealing Home underneath!
      int cutY = h - (int)((p * content_h) >> 10); // h -> top_static_rows
      if (cutY < top_static_rows) cutY = top_static_rows;
      int oldRows = cutY - top_static_rows;
      int srcStartY = h - oldRows;
      // Upper region: retreating old app
      if (oldRows > 0) {
        memcpy(dst + top_static_rows * w, s_snapOld + srcStartY * w,
               (size_t)oldRows * (size_t)w * sizeof(uint16_t));
      }
      // Lower region: revealed Home screen
      int revealRows = h - cutY;
      if (revealRows > 0) {
        memcpy(dst + cutY * w, s_snapNew + cutY * w,
               (size_t)revealRows * (size_t)w * sizeof(uint16_t));
      }
      // Crisp 2px accent bottom edge of retreating app
      if (cutY > top_static_rows && cutY < h - 1) {
        uint16_t* eRow = dst + cutY * w;
        for (int x = 0; x < w; x++) eRow[x] = accent_rgb565;
      }
    } else if (type == RGB_TRANS_DRAWER_DOWN) {
      // Action Drawer pulls smoothly down from Status Bar over live app!
      int curY = top_static_rows + (int)((p * content_h) >> 10);
      if (curY > h) curY = h;
      int drawerRows = curY - top_static_rows;
      int srcDrawerY = h - drawerRows;
      if (drawerRows > 0) {
        memcpy(dst + top_static_rows * w, s_snapNew + srcDrawerY * w,
               (size_t)drawerRows * (size_t)w * sizeof(uint16_t));
      }
      int bgRows = h - curY;
      if (bgRows > 0) {
        memcpy(dst + curY * w, s_snapOld + curY * w,
               (size_t)bgRows * (size_t)w * sizeof(uint16_t));
      }
      if (curY > top_static_rows && curY < h) {
        uint16_t* eRow = dst + (curY - 1) * w;
        for (int x = 0; x < w; x++) eRow[x] = accent_rgb565;
      }
    } else if (type == RGB_TRANS_DRAWER_UP) {
      // Action Drawer retracts smoothly upward revealing live app underneath!
      int curY = h - (int)((p * content_h) >> 10);
      if (curY < top_static_rows) curY = top_static_rows;
      int drawerRows = curY - top_static_rows;
      int srcDrawerY = h - drawerRows;
      if (drawerRows > 0) {
        memcpy(dst + top_static_rows * w, s_snapOld + srcDrawerY * w,
               (size_t)drawerRows * (size_t)w * sizeof(uint16_t));
      }
      int bgRows = h - curY;
      if (bgRows > 0) {
        memcpy(dst + curY * w, s_snapNew + curY * w,
               (size_t)bgRows * (size_t)w * sizeof(uint16_t));
      }
      if (curY > top_static_rows && curY < h) {
        uint16_t* eRow = dst + (curY - 1) * w;
        for (int x = 0; x < w; x++) eRow[x] = accent_rgb565;
      }
    } else if (type == RGB_TRANS_WIPE_CURTAIN) {
      // Smooth center-out split curtain revealing NEW screen with crisp dual red beams
      int halfOpen = (int)((p * (w / 2)) >> 10);
      int xL = (w / 2) - halfOpen;
      int xR = (w / 2) + halfOpen;
      if (xL < 0) xL = 0;
      if (xR > w) xR = w;
      int midW = xR - xL;
      for (int y = top_static_rows; y < h; y++) {
        uint16_t* dRow = dst + y * w;
        const uint16_t* oRow = s_snapOld + y * w;
        const uint16_t* nRow = s_snapNew + y * w;
        if (xL > 0) memcpy(dRow, oRow, (size_t)xL * sizeof(uint16_t));
        if (midW > 0) memcpy(dRow + xL, nRow + xL, (size_t)midW * sizeof(uint16_t));
        if (xR < w) memcpy(dRow + xR, oRow + xR, (size_t)(w - xR) * sizeof(uint16_t));
        if (xL > 0 && xL < w) dRow[xL] = accent_rgb565;
        if (xR > 0 && xR < w) dRow[xR - 1] = accent_rgb565;
      }
    } else if (type == RGB_TRANS_ZOOM_POP) {
      // Sleek centered expanding box-zoom reveal with Nothing Red frame
      int halfW = (int)((p * (w / 2)) >> 10);
      int halfH = (int)((p * (content_h / 2)) >> 10);
      int cy = top_static_rows + content_h / 2;
      int x0 = (w / 2) - halfW, x1 = (w / 2) + halfW;
      int y0 = cy - halfH, y1 = cy + halfH;
      if (x0 < 0) x0 = 0;
      if (x1 > w) x1 = w;
      if (y0 < top_static_rows) y0 = top_static_rows;
      if (y1 > h) y1 = h;
      int boxW = x1 - x0;
      for (int y = top_static_rows; y < h; y++) {
        uint16_t* dRow = dst + y * w;
        const uint16_t* oRow = s_snapOld + y * w;
        const uint16_t* nRow = s_snapNew + y * w;
        if (y < y0 || y >= y1) {
          memcpy(dRow, oRow, (size_t)w * sizeof(uint16_t));
        } else {
          if (x0 > 0) memcpy(dRow, oRow, (size_t)x0 * sizeof(uint16_t));
          if (y == y0 || y == y1 - 1) {
            for (int x = x0; x < x1; x++) dRow[x] = accent_rgb565;
          } else {
            if (boxW > 0) memcpy(dRow + x0, nRow + x0, (size_t)boxW * sizeof(uint16_t));
            if (x0 < x1) dRow[x0] = accent_rgb565;
            if (x1 > x0) dRow[x1 - 1] = accent_rgb565;
          }
          if (x1 < w) memcpy(dRow + x1, oRow + x1, (size_t)(w - x1) * sizeof(uint16_t));
        }
      }
    }

    rgb_antitear_mark_dirty(at, top_static_rows, h - 1);
    rgb_antitear_commit_triple(at, dst);
  }

  // Final frame: mirror s_snapNew into BOTH fb0 and fb1 (and fb2) so LVGL Direct Mode resumes 100% synced!
  rgb_antitear_sync_both_fbs(at, s_snapNew);
}

static inline void fill_row_u16(uint16_t* row, int count, uint16_t val) {
  if (val == 0) {
    memset(row, 0, (size_t)count * sizeof(uint16_t));
    return;
  }
  uint32_t pair = ((uint32_t)val << 16) | (uint32_t)val;
  uint32_t* p32 = (uint32_t*)row;
  int pairs = count >> 1;
  for (int i = 0; i < pairs; i++) p32[i] = pair;
  if (count & 1) row[count - 1] = val;
}

void rgb_transition_play_shutdown(rgb_antitear_t* at, uint16_t accent_rgb565) {
  if (!at || !at->panel || !at->fb0) return;
  const int w = (int)at->h_res;
  const int h = (int)at->v_res;
  const int halfH = h / 2;

  if (s_snapOld && at->front_fb && s_w == at->h_res && s_h == at->v_res) {
    memcpy(s_snapOld, at->front_fb, at->fb_bytes);

    // Phase 1 (10 frames): Smooth top & bottom pure-black curtains closing toward center
    const int closeFrames = 10;
    for (int f = 1; f <= closeFrames; f++) {
      int32_t p = ease_out_q10(f, closeFrames);
      int bandHalf = halfH - (int)((p * (halfH - 2)) >> 10);
      if (bandHalf < 2) bandHalf = 2;
      int yTop = halfH - bandHalf;
      int yBot = halfH + bandHalf;

      uint16_t* dst = rgb_antitear_pick_free_fb(at);
      if (yTop > 0) {
        memset(dst, 0, (size_t)yTop * (size_t)w * sizeof(uint16_t));
      }
      int visRows = yBot - yTop;
      if (visRows > 0) {
        memcpy(dst + yTop * w, s_snapOld + yTop * w,
               (size_t)visRows * (size_t)w * sizeof(uint16_t));
      }
      if (yBot < h) {
        memset(dst + yBot * w, 0, (size_t)(h - yBot) * (size_t)w * sizeof(uint16_t));
      }
      // Crisp 2px Nothing-Red horizon edges
      if (yTop >= 0 && yTop < h) fill_row_u16(dst + yTop * w, w, accent_rgb565);
      if (yBot > 0 && yBot < h)  fill_row_u16(dst + (yBot - 1) * w, w, accent_rgb565);

      rgb_antitear_mark_dirty(at, 0, h - 1);
      rgb_antitear_commit_triple(at, dst);
    }

    // Phase 2 (6 frames): Horizontal collapse of the center Nothing-Red beam to a dot -> pure black
    const int dotFrames = 6;
    for (int f = 1; f <= dotFrames; f++) {
      int32_t p = ease_out_q10(f, dotFrames);
      int halfW = (w / 2) - (int)((p * (w / 2)) >> 10);
      uint16_t* dst = rgb_antitear_pick_free_fb(at);
      memset(dst, 0, at->fb_bytes);
      if (halfW > 2) {
        int x0 = (w / 2) - halfW;
        int len = halfW * 2;
        for (int dy = -1; dy <= 1; dy++) {
          fill_row_u16(dst + (halfH + dy) * w + x0, len, accent_rgb565);
        }
      }
      rgb_antitear_mark_dirty(at, halfH - 4, halfH + 4);
      rgb_antitear_commit_triple(at, dst);
    }
  }

  // Phase 3: Guarantee every hardware FB is pure 0x0000 black & physically scanned 2 VSYNCs!
  rgb_antitear_blank_all_fbs(at);
}
