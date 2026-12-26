#!/usr/bin/env python3
"""
tools/svg_to_a4.py — MetroSlashOS SVG -> 4-bit Alpha Map (A4) C Header Generator.

Converts minimalist outline SVG icons (Lucide / Tabler style, 0 0 24 24 viewBox)
into 4-byte-aligned DRAM_ATTR A4 C arrays (MSB-first: 2 pixels/byte, 16 AA levels)
ready for IRAM_ATTR strip blitting on ESP32-S3 without LVGL/PNG/Flash overhead.

Features:
  - Uses cairosvg + Pillow automatically when installed AND working.
  - Built-in zero-dependency analytical SDF 8x8 supersampled SVG stroke rasterizer
    (supports <path> M/L/H/V/Q/C/A/Z, <line>, <rect rx>, <circle>, <polyline>,
    <polygon>) with round caps, round joins, uniform stroke (1.85 px) and 2 px
    internal padding so it works out-of-the-box on Windows without GTK/Cairo DLLs.

Usage:
  # Generate the built-in MetroSlashOS icon pack -> components/gfx_core/icons_a4.h
  python tools/svg_to_a4.py --generate-builtins

  # Convert custom SVG files into a C header
  python tools/svg_to_a4.py --input icon1.svg icon2.svg --size 40 --output my_icons.h
"""

import argparse
import io
import math
import os
import re
import xml.etree.ElementTree as ET


# ==============================================================================
# 1. ANALYTICAL 2D STROKE SDF + 8x8 SUPERSAMPLED SVG RASTERIZER (Zero-Dependency)
# ==============================================================================

def _dist_seg(px, py, ax, ay, bx, by):
    vx, vy = bx - ax, by - ay
    wx, wy = px - ax, py - ay
    c1 = vx * wx + vy * wy
    if c1 <= 0.0:
        return math.hypot(px - ax, py - ay)
    c2 = vx * vx + vy * vy
    if c2 <= c1:
        return math.hypot(px - bx, py - by)
    t = c1 / c2
    return math.hypot(px - (ax + t * vx), py - (ay + t * vy))


def _arc_to_segments(x0, y0, rx, ry, phi_deg, large_arc, sweep, x1, y1, steps=20):
    """SVG elliptical arc -> polyline segments."""
    if abs(x0 - x1) < 1e-6 and abs(y0 - y1) < 1e-6:
        return []
    rx, ry = abs(rx), abs(ry)
    if rx < 1e-6 or ry < 1e-6:
        return [(x0, y0, x1, y1)]

    phi = math.radians(phi_deg % 360.0)
    cos_p, sin_p = math.cos(phi), math.sin(phi)
    dx2, dy2 = (x0 - x1) * 0.5, (y0 - y1) * 0.5
    x1p = cos_p * dx2 + sin_p * dy2
    y1p = -sin_p * dx2 + cos_p * dy2

    lam = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry)
    if lam > 1.0:
        s = math.sqrt(lam)
        rx *= s
        ry *= s

    num = max(0.0, rx * rx * ry * ry - rx * rx * y1p * y1p - ry * ry * x1p * x1p)
    den = rx * rx * y1p * y1p + ry * ry * x1p * x1p
    coef = math.sqrt(num / den) if den > 1e-12 else 0.0
    if large_arc == sweep:
        coef = -coef
    cxp = coef * (rx * y1p / ry)
    cyp = coef * (-ry * x1p / rx)

    cx = cos_p * cxp - sin_p * cyp + (x0 + x1) * 0.5
    cy = sin_p * cxp + cos_p * cyp + (y0 + y1) * 0.5

    def _angle(ux, uy, vx, vy):
        dot = ux * vx + uy * vy
        mag = math.hypot(ux, uy) * math.hypot(vx, vy)
        c = max(-1.0, min(1.0, dot / mag)) if mag > 1e-12 else 1.0
        a = math.acos(c)
        return -a if (ux * vy - uy * vx) < 0.0 else a

    ux, uy = (x1p - cxp) / rx, (y1p - cyp) / ry
    vx, vy = (-x1p - cxp) / rx, (-y1p - cyp) / ry
    t1 = _angle(1.0, 0.0, ux, uy)
    dt = _angle(ux, uy, vx, vy)
    if not sweep and dt > 0:
        dt -= 2.0 * math.pi
    elif sweep and dt < 0:
        dt += 2.0 * math.pi

    segs = []
    px, py = x0, y0
    for i in range(1, steps + 1):
        t = t1 + dt * (i / steps)
        ct, st = math.cos(t), math.sin(t)
        nx = cos_p * rx * ct - sin_p * ry * st + cx
        ny = sin_p * rx * ct + cos_p * ry * st + cy
        segs.append((px, py, nx, ny))
        px, py = nx, ny
    return segs


def _parse_path_to_segments(d):
    tokens = re.findall(r"[A-Za-z]|[-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?", d)
    segs = []
    i = 0
    cmd = ""
    cx = cy = sx = sy = 0.0
    last_ctrl = None

    def next_f():
        nonlocal i
        v = float(tokens[i])
        i += 1
        return v

    while i < len(tokens):
        if tokens[i].isalpha():
            cmd = tokens[i]
            i += 1
        elif cmd == "M":
            cmd = "L"
        elif cmd == "m":
            cmd = "l"

        if cmd in ("M", "m"):
            x, y = next_f(), next_f()
            if cmd == "m":
                x += cx
                y += cy
            cx = sx = x
            cy = sy = y
            last_ctrl = None
        elif cmd in ("L", "l"):
            x, y = next_f(), next_f()
            if cmd == "l":
                x += cx
                y += cy
            segs.append((cx, cy, x, y))
            cx, cy = x, y
            last_ctrl = None
        elif cmd in ("H", "h"):
            x = next_f()
            if cmd == "h":
                x += cx
            segs.append((cx, cy, x, cy))
            cx = x
            last_ctrl = None
        elif cmd in ("V", "v"):
            y = next_f()
            if cmd == "v":
                y += cy
            segs.append((cx, cy, cx, y))
            cy = y
            last_ctrl = None
        elif cmd in ("Q", "q"):
            x1, y1, x2, y2 = next_f(), next_f(), next_f(), next_f()
            if cmd == "q":
                x1 += cx; y1 += cy; x2 += cx; y2 += cy
            px, py = cx, cy
            for k in range(1, 13):
                t = k / 12.0
                mt = 1.0 - t
                nx = mt * mt * cx + 2 * mt * t * x1 + t * t * x2
                ny = mt * mt * cy + 2 * mt * t * y1 + t * t * y2
                segs.append((px, py, nx, ny))
                px, py = nx, ny
            last_ctrl = (x1, y1)
            cx, cy = x2, y2
        elif cmd in ("C", "c"):
            x1, y1, x2, y2, x3, y3 = (
                next_f(), next_f(), next_f(), next_f(), next_f(), next_f()
            )
            if cmd == "c":
                x1 += cx; y1 += cy; x2 += cx; y2 += cy; x3 += cx; y3 += cy
            px, py = cx, cy
            for k in range(1, 17):
                t = k / 16.0
                mt = 1.0 - t
                nx = mt**3 * cx + 3 * mt**2 * t * x1 + 3 * mt * t**2 * x2 + t**3 * x3
                ny = mt**3 * cy + 3 * mt**2 * t * y1 + 3 * mt * t**2 * y2 + t**3 * y3
                segs.append((px, py, nx, ny))
                px, py = nx, ny
            last_ctrl = (x2, y2)
            cx, cy = x3, y3
        elif cmd in ("S", "s"):
            x2, y2, x3, y3 = next_f(), next_f(), next_f(), next_f()
            if cmd == "s":
                x2 += cx; y2 += cy; x3 += cx; y3 += cy
            if last_ctrl is not None:
                x1 = 2.0 * cx - last_ctrl[0]
                y1 = 2.0 * cy - last_ctrl[1]
            else:
                x1, y1 = cx, cy
            px, py = cx, cy
            for k in range(1, 17):
                t = k / 16.0
                mt = 1.0 - t
                nx = mt**3 * cx + 3 * mt**2 * t * x1 + 3 * mt * t**2 * x2 + t**3 * x3
                ny = mt**3 * cy + 3 * mt**2 * t * y1 + 3 * mt * t**2 * y2 + t**3 * y3
                segs.append((px, py, nx, ny))
                px, py = nx, ny
            last_ctrl = (x2, y2)
            cx, cy = x3, y3
        elif cmd in ("T", "t"):
            x2, y2 = next_f(), next_f()
            if cmd == "t":
                x2 += cx; y2 += cy
            if last_ctrl is not None:
                x1 = 2.0 * cx - last_ctrl[0]
                y1 = 2.0 * cy - last_ctrl[1]
            else:
                x1, y1 = cx, cy
            px, py = cx, cy
            for k in range(1, 13):
                t = k / 12.0
                mt = 1.0 - t
                nx = mt * mt * cx + 2 * mt * t * x1 + t * t * x2
                ny = mt * mt * cy + 2 * mt * t * y1 + t * t * y2
                segs.append((px, py, nx, ny))
                px, py = nx, ny
            last_ctrl = (x1, y1)
            cx, cy = x2, y2
        elif cmd in ("A", "a"):
            rx, ry, rot = next_f(), next_f(), next_f()
            la, sw = int(round(next_f())), int(round(next_f()))
            x1, y1 = next_f(), next_f()
            if cmd == "a":
                x1 += cx; y1 += cy
            segs.extend(_arc_to_segments(cx, cy, rx, ry, rot, la, sw, x1, y1))
            cx, cy = x1, y1
            last_ctrl = None
        elif cmd in ("Z", "z"):
            if math.hypot(cx - sx, cy - sy) > 1e-6:
                segs.append((cx, cy, sx, sy))
            cx, cy = sx, sy
            last_ctrl = None
        else:
            break
    return segs


def _rounded_rect_segments(x, y, w, h, rx):
    rx = max(0.0, min(rx, w * 0.5, h * 0.5))
    if rx < 1e-4:
        return [
            (x, y, x + w, y),
            (x + w, y, x + w, y + h),
            (x + w, y + h, x, y + h),
            (x, y + h, x, y),
        ]
    d = (
        f"M {x + rx} {y} H {x + w - rx} "
        f"A {rx} {rx} 0 0 1 {x + w} {y + rx} V {y + h - rx} "
        f"A {rx} {rx} 0 0 1 {x + w - rx} {y + h} H {x + rx} "
        f"A {rx} {rx} 0 0 1 {x} {y + h - rx} V {y + rx} "
        f"A {rx} {rx} 0 0 1 {x + rx} {y} Z"
    )
    return _parse_path_to_segments(d)


def rasterize_svg_to_a4_sdf(svg_text, size, stroke_px=1.85, pad_px=2.0):
    """Rasterizes an outline SVG using 8x8 supersampled round-cap SDF into A4 bytes."""
    root = ET.fromstring(svg_text)
    vb = root.attrib.get("viewBox", "0 0 24 24").replace(",", " ").split()
    vb_x, vb_y, vb_w, vb_h = [float(v) for v in vb[:4]]

    segs = []
    circles = []   # (cx, cy, r, filled)
    points = []    # (cx, cy, r_scale)

    for elem in root.iter():
        tag = elem.tag.split("}")[-1].lower()
        fill_attr = elem.attrib.get("fill", "none").strip().lower()
        filled = fill_attr not in ("none", "", "transparent")

        if tag == "line":
            x1, y1 = float(elem.attrib["x1"]), float(elem.attrib["y1"])
            x2, y2 = float(elem.attrib["x2"]), float(elem.attrib["y2"])
            segs.append((x1, y1, x2, y2))
        elif tag == "rect":
            x = float(elem.attrib.get("x", 0))
            y = float(elem.attrib.get("y", 0))
            w = float(elem.attrib["width"])
            h = float(elem.attrib["height"])
            rx = float(elem.attrib.get("rx", elem.attrib.get("ry", 0)))
            segs.extend(_rounded_rect_segments(x, y, w, h, rx))
        elif tag == "circle":
            cx = float(elem.attrib.get("cx", 0))
            cy = float(elem.attrib.get("cy", 0))
            r = float(elem.attrib["r"])
            if filled and r <= 1.25:
                points.append((cx, cy, r))
            else:
                circles.append((cx, cy, r, filled))
        elif tag in ("polyline", "polygon"):
            nums = [float(n) for n in re.findall(r"[-+]?(?:\d+\.?\d*|\.\d+)", elem.attrib.get("points", ""))]
            pts = list(zip(nums[0::2], nums[1::2]))
            for k in range(len(pts) - 1):
                segs.append((pts[k][0], pts[k][1], pts[k + 1][0], pts[k + 1][1]))
            if tag == "polygon" and len(pts) > 2:
                segs.append((pts[-1][0], pts[-1][1], pts[0][0], pts[0][1]))
        elif tag == "path":
            d = elem.attrib.get("d", "")
            if d:
                segs.extend(_parse_path_to_segments(d))

    # Map viewBox -> [pad_px, size - pad_px] preserving aspect ratio
    usable = max(1.0, float(size) - 2.0 * pad_px)
    scale = usable / max(vb_w, vb_h)
    ox = (size - vb_w * scale) * 0.5 - vb_x * scale
    oy = (size - vb_h * scale) * 0.5 - vb_y * scale

    t_segs = [(ax * scale + ox, ay * scale + oy, bx * scale + ox, by * scale + oy) for ax, ay, bx, by in segs]
    t_circs = [(cx * scale + ox, cy * scale + oy, r * scale, fl) for cx, cy, r, fl in circles]
    t_pts = [(cx * scale + ox, cy * scale + oy, max(stroke_px * 0.62, r * scale)) for cx, cy, r in points]

    half_stroke = stroke_px * 0.5
    # 6x6 supersampling gives 36 subsamples/pixel (smooth 16-level A4 antialiasing)
    SS = 6
    inv_ss = 1.0 / SS
    inv_total = 1.0 / (SS * SS)

    alpha_grid = [[0] * size for _ in range(size)]
    for py in range(size):
        for px in range(size):
            # Quick pixel-center bounding reject (saves >70% work)
            cx0, cy0 = px + 0.5, py + 0.5
            min_c = 1e9
            for ax, ay, bx, by in t_segs:
                d = _dist_seg(cx0, cy0, ax, ay, bx, by) - half_stroke
                if d < min_c:
                    min_c = d
            for ccx, ccy, cr, fl in t_circs:
                dc = math.hypot(cx0 - ccx, cy0 - ccy)
                d = (dc - cr) if fl else (abs(dc - cr) - half_stroke)
                if d < min_c:
                    min_c = d
            for ppx, ppy, pr in t_pts:
                d = math.hypot(cx0 - ppx, cy0 - ppy) - pr
                if d < min_c:
                    min_c = d

            if min_c > 0.85:
                alpha_grid[py][px] = 0
                continue
            if min_c < -0.85:
                alpha_grid[py][px] = 15
                continue

            hits = 0
            for sy in range(SS):
                sample_y = py + (sy + 0.5) * inv_ss
                for sx in range(SS):
                    sample_x = px + (sx + 0.5) * inv_ss
                    inside = False
                    for ax, ay, bx, by in t_segs:
                        if _dist_seg(sample_x, sample_y, ax, ay, bx, by) <= half_stroke:
                            inside = True
                            break
                    if not inside:
                        for ccx, ccy, cr, fl in t_circs:
                            dc = math.hypot(sample_x - ccx, sample_y - ccy)
                            if (fl and dc <= cr) or (not fl and abs(dc - cr) <= half_stroke):
                                inside = True
                                break
                    if not inside:
                        for ppx, ppy, pr in t_pts:
                            if math.hypot(sample_x - ppx, sample_y - ppy) <= pr:
                                inside = True
                                break
                    if inside:
                        hits += 1
            a4 = int(round((hits * inv_total) * 15.0))
            alpha_grid[py][px] = max(0, min(15, a4))

    return pack_a4_msb(alpha_grid, size, size)


def rasterize_svg_to_a4(svg_text, size, stroke_px=1.85, pad_px=2.0, prefer_cairo=False):
    """Attempts cairosvg+Pillow if requested & installed, else uses analytical SDF."""
    if prefer_cairo:
        try:
            import cairosvg
            from PIL import Image
            png_bytes = cairosvg.svg2png(bytestring=svg_text.encode("utf-8"),
                                         output_width=size, output_height=size)
            img = Image.open(io.BytesIO(png_bytes)).convert("RGBA")
            alpha = img.getchannel("A")
            grid = [[(alpha.getpixel((x, y)) * 15 + 127) // 255 for x in range(size)] for y in range(size)]
            return pack_a4_msb(grid, size, size)
        except Exception:
            pass
    return rasterize_svg_to_a4_sdf(svg_text, size, stroke_px=stroke_px, pad_px=pad_px)


def pack_a4_msb(grid, width, height):
    """MSB-first A4 packing: high nibble = even x, low nibble = odd x+1."""
    stride = (width + 1) // 2
    out = bytearray(stride * height)
    for y in range(height):
        row_off = y * stride
        for x in range(0, width, 2):
            hi = grid[y][x] & 0x0F
            lo = (grid[y][x + 1] & 0x0F) if (x + 1) < width else 0
            out[row_off + (x >> 1)] = (hi << 4) | lo
    return stride, bytes(out)


# ==============================================================================
# 2. BUILT-IN LUCIDE-STYLE MINIMALIST SVG ICON SET FOR METROSLASH OS 5.0
# ==============================================================================

BUILTIN_ICONS = [
    # --- Top Status Bar Icons (24x24, stride=12, 288 B) & Apps Pill (20x20, 200 B) ---
    ("icon_wifi_24", 24, 1.75, 2.0, """
    <svg viewBox="0 0 24 24" fill="none">
      <path d="M2 8.82a15 15 0 0 1 20 0"/>
      <path d="M5 12.86a10 10 0 0 1 14 0"/>
      <path d="M8.5 16.43a5 5 0 0 1 7 0"/>
      <circle cx="12" cy="20" r="1.1" fill="white"/>
    </svg>"""),

    ("icon_bell_24", 24, 1.75, 2.0, """
    <svg viewBox="0 0 24 24" fill="none">
      <path d="M6 8a6 6 0 0 1 12 0c0 7 3 9 3 9H3s3-2 3-9"/>
      <path d="M10.3 21a1.94 1.94 0 0 0 3.4 0"/>
    </svg>"""),

    ("icon_battery_24", 24, 1.75, 2.0, """
    <svg viewBox="0 0 24 24" fill="none">
      <rect x="2" y="7" width="16" height="10" rx="2"/>
      <line x1="22" y1="10.5" x2="22" y2="13.5"/>
      <line x1="6" y1="12" x2="14" y2="12"/>
    </svg>"""),

    ("icon_apps_20", 20, 1.75, 2.0, """
    <svg viewBox="0 0 24 24" fill="none">
      <rect x="3" y="3" width="7" height="7" rx="1.5"/>
      <rect x="14" y="3" width="7" height="7" rx="1.5"/>
      <rect x="3" y="14" width="7" height="7" rx="1.5"/>
      <rect x="14" y="14" width="7" height="7" rx="1.5"/>
    </svg>"""),

    # --- App Launcher Cards (40x40, stride=20, 800 B — Matching User Mockup Image 2) ---
    ("icon_terminal_40", 40, 2.0, 2.5, """
    <svg viewBox="0 0 24 24" fill="none">
      <rect x="2" y="4" width="20" height="16" rx="2.5"/>
      <polyline points="7,9 11,12.5 7,16"/>
      <line x1="13" y1="16" x2="17" y2="16"/>
    </svg>"""),

    ("icon_monitor_40", 40, 2.0, 2.5, """
    <svg viewBox="0 0 24 24" fill="none">
      <rect x="2" y="3" width="20" height="14" rx="2"/>
      <line x1="8" y1="21" x2="16" y2="21"/>
      <line x1="12" y1="17" x2="12" y2="21"/>
    </svg>"""),

    ("icon_network_40", 40, 2.0, 2.5, """
    <svg viewBox="0 0 24 24" fill="none">
      <rect x="9" y="2" width="6" height="6" rx="1.2"/>
      <rect x="2" y="16" width="6" height="6" rx="1.2"/>
      <rect x="16" y="16" width="6" height="6" rx="1.2"/>
      <path d="M5 16v-3a1 1 0 0 1 1-1h12a1 1 0 0 1 1 1v3"/>
      <line x1="12" y1="8" x2="12" y2="12"/>
    </svg>"""),

    ("icon_settings_40", 40, 1.9, 2.5, """
    <svg viewBox="0 0 24 24" fill="none">
      <circle cx="12" cy="12" r="3.2"/>
      <circle cx="12" cy="12" r="7.2"/>
      <line x1="12" y1="2.2" x2="12" y2="4.6"/>
      <line x1="12" y1="19.4" x2="12" y2="21.8"/>
      <line x1="2.2" y1="12" x2="4.6" y2="12"/>
      <line x1="19.4" y1="12" x2="21.8" y2="12"/>
      <line x1="5.1" y1="5.1" x2="6.9" y2="6.9"/>
      <line x1="17.1" y1="17.1" x2="18.9" y2="18.9"/>
      <line x1="18.9" y1="5.1" x2="17.1" y2="6.9"/>
      <line x1="6.9" y1="17.1" x2="5.1" y2="18.9"/>
    </svg>"""),

    ("icon_touch_40", 40, 1.9, 2.5, """
    <svg viewBox="0 0 24 24" fill="none">
      <path d="M7.5 10.5a4.5 4.5 0 1 1 7.6 0"/>
      <path d="M11.3 8.5v7.5"/>
      <path d="M11.3 8.5a1.4 1.4 0 0 1 2.8 0v4.8"/>
      <path d="M14.1 11.8a1.4 1.4 0 0 1 2.7 0v2.2"/>
      <path d="M16.8 13.0a1.3 1.3 0 0 1 2.6 0v3.5a5.5 5.5 0 0 1-5.5 5.5h-1.8a5.2 5.2 0 0 1-4.2-2.2l-2.3-3.4a1.4 1.4 0 0 1 2.1-1.8l1.6 1.4"/>
    </svg>"""),

    ("icon_cpu_40", 40, 1.95, 2.5, """
    <svg viewBox="0 0 24 24" fill="none">
      <rect x="5" y="5" width="14" height="14" rx="2"/>
      <rect x="9" y="9" width="6" height="6" rx="1"/>
      <line x1="9" y1="2" x2="9" y2="5"/>
      <line x1="12" y1="2" x2="12" y2="5"/>
      <line x1="15" y1="2" x2="15" y2="5"/>
      <line x1="9" y1="19" x2="9" y2="22"/>
      <line x1="12" y1="19" x2="12" y2="22"/>
      <line x1="15" y1="19" x2="15" y2="22"/>
      <line x1="2" y1="9" x2="5" y2="9"/>
      <line x1="2" y1="12" x2="5" y2="12"/>
      <line x1="2" y1="15" x2="5" y2="15"/>
      <line x1="19" y1="9" x2="22" y2="9"/>
      <line x1="19" y1="12" x2="22" y2="12"/>
      <line x1="19" y1="15" x2="22" y2="15"/>
    </svg>"""),

    ("icon_calc_40", 40, 1.95, 2.5, """
    <svg viewBox="0 0 24 24" fill="none">
      <rect x="4" y="2" width="16" height="20" rx="2"/>
      <rect x="8" y="6" width="8" height="3.5" rx="0.8"/>
      <circle cx="8.5" cy="13.5" r="0.9" fill="white"/>
      <circle cx="12" cy="13.5" r="0.9" fill="white"/>
      <circle cx="15.5" cy="13.5" r="0.9" fill="white"/>
      <circle cx="8.5" cy="17.5" r="0.9" fill="white"/>
      <circle cx="12" cy="17.5" r="0.9" fill="white"/>
      <circle cx="15.5" cy="17.5" r="0.9" fill="white"/>
    </svg>"""),

    ("icon_calendar_40", 40, 1.95, 2.5, """
    <svg viewBox="0 0 24 24" fill="none">
      <rect x="3" y="4" width="18" height="18" rx="2"/>
      <line x1="16" y1="2" x2="16" y2="6"/>
      <line x1="8" y1="2" x2="8" y2="6"/>
      <line x1="3" y1="10" x2="21" y2="10"/>
      <circle cx="8.5" cy="14.5" r="0.9" fill="white"/>
      <circle cx="12" cy="14.5" r="0.9" fill="white"/>
      <circle cx="15.5" cy="14.5" r="0.9" fill="white"/>
      <circle cx="8.5" cy="18.2" r="0.9" fill="white"/>
      <circle cx="12" cy="18.2" r="0.9" fill="white"/>
    </svg>"""),

    ("icon_bluetooth_40", 40, 2.0, 2.5, """
    <svg viewBox="0 0 24 24" fill="none">
      <polyline points="6.5,6.5 17.5,17.5 12,22 12,2 17.5,6.5 6.5,17.5"/>
    </svg>"""),

    ("icon_notes_40", 40, 1.95, 2.5, """
    <svg viewBox="0 0 24 24" fill="none">
      <path d="M14 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8z"/>
      <polyline points="14,2 14,8 20,8"/>
      <line x1="8" y1="13" x2="16" y2="13"/>
      <line x1="8" y1="17" x2="14" y2="17"/>
      <line x1="8" y1="9" x2="10.5" y2="9"/>
    </svg>"""),

    ("icon_folder_40", 40, 1.95, 2.5, """
    <svg viewBox="0 0 24 24" fill="none">
      <path d="M20 20a2 2 0 0 0 2-2V8a2 2 0 0 0-2-2h-7.9a2 2 0 0 1-1.69-.9L9.6 3.9A2 2 0 0 0 7.93 3H4a2 2 0 0 0-2 2v13a2 2 0 0 0 2 2z"/>
    </svg>"""),

    # --- Boot Splash, Boot/Flash & Recovery Pro Icons (A4 Antialiased) ---
    ("icon_boot_cpu_64", 64, 2.1, 3.0, """
    <svg viewBox="0 0 24 24" fill="none">
      <rect x="6" y="6" width="12" height="12" rx="2"/>
      <rect x="9.5" y="9.5" width="5" height="5" rx="1"/>
      <path d="M9 6V4L7.5 2"/>
      <line x1="12" y1="6" x2="12" y2="2"/>
      <path d="M15 6V4L16.5 2"/>
      <path d="M9 18v2L7.5 22"/>
      <line x1="12" y1="18" x2="12" y2="22"/>
      <path d="M15 18v2L16.5 22"/>
      <path d="M6 9H4L2 7.5"/>
      <line x1="6" y1="12" x2="2" y2="12"/>
      <path d="M6 15H4L2 16.5"/>
      <path d="M18 9h2L22 7.5"/>
      <line x1="18" y1="12" x2="22" y2="12"/>
      <path d="M18 15h2L22 16.5"/>
    </svg>"""),

    ("icon_chip_dl_48", 48, 2.0, 2.5, """
    <svg viewBox="0 0 24 24" fill="none">
      <rect x="5" y="5" width="14" height="14" rx="2"/>
      <line x1="9" y1="2" x2="9" y2="5"/>
      <line x1="12" y1="2" x2="12" y2="5"/>
      <line x1="15" y1="2" x2="15" y2="5"/>
      <line x1="9" y1="19" x2="9" y2="22"/>
      <line x1="12" y1="19" x2="12" y2="22"/>
      <line x1="15" y1="19" x2="15" y2="22"/>
      <line x1="2" y1="9" x2="5" y2="9"/>
      <line x1="2" y1="12" x2="5" y2="12"/>
      <line x1="2" y1="15" x2="5" y2="15"/>
      <line x1="19" y1="9" x2="22" y2="9"/>
      <line x1="19" y1="12" x2="22" y2="12"/>
      <line x1="19" y1="15" x2="22" y2="15"/>
      <line x1="12" y1="8.5" x2="12" y2="14.5"/>
      <polyline points="9.5,12.2 12,14.8 14.5,12.2"/>
      <line x1="9" y1="16" x2="15" y2="16"/>
    </svg>"""),

    ("icon_swap_32", 32, 1.85, 2.0, """
    <svg viewBox="0 0 24 24" fill="none">
      <polyline points="17,2 21,6 17,10"/>
      <path d="M3 11V9a3 3 0 0 1 3-3h15"/>
      <polyline points="7,22 3,18 7,14"/>
      <path d="M21 13v2a3 3 0 0 1-3 3H3"/>
    </svg>"""),

    ("icon_sd_32", 32, 1.85, 2.0, """
    <svg viewBox="0 0 24 24" fill="none">
      <path d="M8 2h10a2 2 0 0 1 2 2v16a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V7l4-5z"/>
      <line x1="12" y1="9" x2="12" y2="16"/>
      <polyline points="9.5,13.5 12,16 14.5,13.5"/>
    </svg>"""),

    ("icon_log_32", 32, 1.85, 2.0, """
    <svg viewBox="0 0 24 24" fill="none">
      <path d="M14 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8z"/>
      <polyline points="14,2 14,8 20,8"/>
      <polyline points="8,13 10.5,15 8,17"/>
      <line x1="12.5" y1="17" x2="16" y2="17"/>
    </svg>"""),

    ("icon_trash_32", 32, 1.85, 2.0, """
    <svg viewBox="0 0 24 24" fill="none">
      <polyline points="3,6 5,6 21,6"/>
      <path d="M8 6V4a2 2 0 0 1 2-2h4a2 2 0 0 1 2 2v2"/>
      <path d="M6 6l1 14a2 2 0 0 0 2 2h6a2 2 0 0 0 2-2l1-14"/>
      <line x1="10" y1="11" x2="10" y2="17"/>
      <line x1="14" y1="11" x2="14" y2="17"/>
    </svg>"""),

    ("icon_dl_20", 20, 1.75, 2.0, """
    <svg viewBox="0 0 24 24" fill="none">
      <line x1="12" y1="3" x2="12" y2="15"/>
      <polyline points="7,10 12,15 17,10"/>
      <path d="M4 17v2a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-2"/>
    </svg>"""),

    ("icon_refresh_20", 20, 1.75, 2.0, """
    <svg viewBox="0 0 24 24" fill="none">
      <path d="M21 12a9 9 0 1 1-2.64-6.36L21 8"/>
      <polyline points="21,3 21,8 16,8"/>
    </svg>"""),
]


def format_c_header(icons_compiled):
    lines = [
        "#pragma once",
        "",
        "/* Auto-generated by tools/svg_to_a4.py — DO NOT EDIT MANUALLY",
        " * Format: 4-bit Alpha Map (A4), MSB-first (2 px/byte), 16 AA levels (0x0..0xF)",
        " * Memory: DRAM_ATTR + 4-byte aligned (zero Flash/PSRAM stalls inside Core 1 ISR)",
        " */",
        "",
        "#include <stdint.h>",
        "#include \"esp_attr.h\"",
        "#include \"gfx_core.h\"",
        "",
    ]

    total_bytes = 0
    for name, size, stride, data in icons_compiled:
        total_bytes += len(data)
        lines.append(
            f"static const uint8_t DRAM_ATTR __attribute__((aligned(4))) {name}_data[{len(data)}] = {{"
        )
        for off in range(0, len(data), 16):
            chunk = ", ".join(f"0x{b:02X}" for b in data[off : off + 16])
            lines.append(f"    {chunk},")
        lines.append("};")
        lines.append(
            f"static const gfx_icon_a4_t DRAM_ATTR {name} = {{ {size}, {size}, {stride}, {name}_data }};"
        )
        lines.append("")

    lines.append(f"/* Total DRAM footprint for all A4 icons: {total_bytes} bytes */")
    return "\n".join(lines) + "\n", total_bytes


def main():
    parser = argparse.ArgumentParser(description="Convert outline SVGs to ESP32-S3 A4 DRAM_ATTR C header")
    parser.add_argument("--generate-builtins", action="store_true",
                        help="Generate built-in MetroSlashOS icons into components/gfx_core/icons_a4.h")
    parser.add_argument("--input", nargs="*", default=[], help="Input SVG file path(s)")
    parser.add_argument("--size", type=int, default=40, help="Target square icon size (multiple of 4)")
    parser.add_argument("--stroke", type=float, default=1.9, help="Stroke width in pixels (1.75..2.0)")
    parser.add_argument("--pad", type=float, default=2.0, help="Internal padding in pixels")
    parser.add_argument("--output", default="components/gfx_core/icons_a4.h", help="Output C header path")
    parser.add_argument("--cairo", action="store_true", help="Prefer cairosvg+Pillow if available")
    parser.add_argument("--preview", action="store_true", help="Print ASCII AA preview of generated icons")
    args = parser.parse_args()

    compiled = []
    if args.generate_builtins or not args.input:
        for name, size, stroke, pad, svg_xml in BUILTIN_ICONS:
            stride, raw = rasterize_svg_to_a4(svg_xml, size, stroke_px=stroke, pad_px=pad, prefer_cairo=args.cairo)
            compiled.append((name, size, stride, raw))
    else:
        for path in args.input:
            with open(path, "r", encoding="utf-8") as f:
                svg_xml = f.read()
            base = re.sub(r"[^a-zA-Z0-9_]", "_", os.path.splitext(os.path.basename(path))[0]).lower()
            name = f"icon_{base}_{args.size}"
            stride, raw = rasterize_svg_to_a4(svg_xml, args.size, stroke_px=args.stroke,
                                              pad_px=args.pad, prefer_cairo=args.cairo)
            compiled.append((name, args.size, stride, raw))

    header_text, total_bytes = format_c_header(compiled)
    os.makedirs(os.path.dirname(os.path.abspath(args.output)), exist_ok=True)
    with open(args.output, "w", encoding="utf-8", newline="\n") as f:
        f.write(header_text)

    print(f"Generated {args.output}: {len(compiled)} A4 icons, {total_bytes} bytes total DRAM.")
    if args.preview:
        ramp = " .:-=+*#%@"
        for name, size, stride, raw in compiled:
            print(f"\n=== {name} ({size}x{size}, {len(raw)} B) ===")
            for y in range(size):
                row = []
                for x in range(size):
                    b = raw[y * stride + (x >> 1)]
                    a = (b >> 4) if ((x & 1) == 0) else (b & 0x0F)
                    row.append(ramp[(a * 9) // 15])
                print("".join(row))


if __name__ == "__main__":
    main()
