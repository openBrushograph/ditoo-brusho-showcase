#!/usr/bin/env python3
"""Render pixel-exact 320x320 LED-matrix PNG screenshots from visuals.h."""
from __future__ import annotations

import math
from pathlib import Path
import struct
import zlib

OUT_DIR = Path(__file__).resolve().parent.parent / "screenshots"

POT_NONE = 0
POT_WATER = 1
POT_C1 = 2
POT_C2 = 3
POT_C3 = 4
POT_C4 = 5

POT_COLORS = {
    POT_WATER: (135, 215, 255),
    POT_C1: (245, 35, 130),
    POT_C2: (25, 135, 255),
    POT_C3: (35, 225, 85),
    POT_C4: (255, 120, 15),
}

DIGITS = [
    [0b010, 0b110, 0b010, 0b010, 0b111],  # 1
    [0b111, 0b001, 0b111, 0b100, 0b111],  # 2
    [0b111, 0b001, 0b111, 0b001, 0b111],  # 3
    [0b101, 0b101, 0b111, 0b001, 0b001],  # 4
    [0b111, 0b100, 0b111, 0b001, 0b111],  # 5
    [0b111, 0b100, 0b111, 0b101, 0b111],  # 6
    [0b111, 0b001, 0b010, 0b010, 0b010],  # 7
    [0b111, 0b101, 0b111, 0b101, 0b111],  # 8
    [0b111, 0b101, 0b111, 0b001, 0b111],  # 9
]

B_GLYPH = [
    0b11110,
    0b10001,
    0b10001,
    0b11110,
    0b10001,
    0b10001,
    0b11110,
]


def make_canvas() -> list[tuple[int, int, int]]:
    return [(0, 0, 0)] * 256


def set_px(rgb: list[tuple[int, int, int]], x: int, y: int, r: int, g: int, b: int) -> None:
    if 0 <= x < 16 and 0 <= y < 16:
        rgb[y * 16 + x] = (r, g, b)


def clear_px(rgb: list[tuple[int, int, int]], r: int = 0, g: int = 0, b: int = 0) -> None:
    for i in range(256):
        rgb[i] = (r, g, b)


def draw_border(rgb: list[tuple[int, int, int]], r: int, g: int, b: int) -> None:
    for i in range(16):
        set_px(rgb, i, 0, r, g, b)
        set_px(rgb, i, 15, r, g, b)
        set_px(rgb, 0, i, r, g, b)
        set_px(rgb, 15, i, r, g, b)


def fill_rect(rgb: list[tuple[int, int, int]], x0: int, y0: int, x1: int, y1: int, r: int, g: int, b: int) -> None:
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            set_px(rgb, x, y, r, g, b)


def draw_small_digit(rgb: list[tuple[int, int, int]], ox: int, oy: int, d1_9: int, r: int, g: int, b: int) -> None:
    d = max(1, min(9, d1_9)) - 1
    for row in range(5):
        for col in range(3):
            if DIGITS[d][row] & (1 << (2 - col)):
                set_px(rgb, ox + col, oy + row, r, g, b)


def draw_brushograph_b(rgb: list[tuple[int, int, int]], ox: int, oy: int, r: int, g: int, b: int, reveal: int = 7) -> None:
    for row in range(min(7, reveal)):
        for col in range(5):
            if B_GLYPH[row] & (1 << (4 - col)):
                set_px(rgb, ox + col, oy + row, r, g, b)


def render_painting_icon(rgb: list[tuple[int, int, int]], idx: int) -> None:
    idx %= 8
    if idx == 0:
        clear_px(rgb, 4, 12, 6)
        fill_rect(rgb, 0, 14, 15, 15, 24, 58, 22)
        fill_rect(rgb, 3, 13, 12, 13, 24, 58, 22)
        fill_rect(rgb, 7, 9, 8, 14, 120, 65, 25)
        set_px(rgb, 6, 14, 120, 65, 25)
        set_px(rgb, 9, 14, 120, 65, 25)
        fill_rect(rgb, 3, 5, 12, 10, 15, 110, 45)
        fill_rect(rgb, 5, 2, 10, 11, 15, 110, 45)
        fill_rect(rgb, 4, 4, 11, 9, 35, 175, 65)
        fill_rect(rgb, 6, 2, 9, 10, 35, 175, 65)
        fill_rect(rgb, 5, 3, 9, 5, 95, 235, 95)
        fill_rect(rgb, 7, 2, 8, 3, 95, 235, 95)
        set_px(rgb, 5, 7, 95, 235, 95)
        set_px(rgb, 10, 6, 95, 235, 95)
    elif idx == 1:
        clear_px(rgb, 8, 4, 22)
        fill_rect(rgb, 3, 2, 12, 11, 30, 18, 70)
        fill_rect(rgb, 4, 1, 11, 2, 230, 35, 165)
        fill_rect(rgb, 4, 4, 11, 12, 0, 175, 220)
        fill_rect(rgb, 5, 13, 10, 14, 0, 175, 220)
        fill_rect(rgb, 4, 8, 5, 10, 230, 35, 165)
        fill_rect(rgb, 10, 8, 11, 10, 230, 35, 165)
        fill_rect(rgb, 7, 4, 8, 9, 250, 200, 30)
        set_px(rgb, 5, 6, 245, 240, 225)
        set_px(rgb, 6, 6, 245, 240, 225)
        set_px(rgb, 9, 6, 245, 240, 225)
        set_px(rgb, 10, 6, 245, 240, 225)
        fill_rect(rgb, 6, 11, 9, 11, 245, 240, 225)
    elif idx == 2:
        clear_px(rgb, 4, 8, 20)
        fill_rect(rgb, 7, 9, 8, 14, 30, 175, 70)
        fill_rect(rgb, 4, 11, 6, 12, 30, 175, 70)
        set_px(rgb, 5, 11, 80, 225, 100)
        fill_rect(rgb, 9, 10, 11, 11, 30, 175, 70)
        set_px(rgb, 10, 10, 80, 225, 100)
        fill_rect(rgb, 5, 2, 10, 9, 225, 35, 145)
        fill_rect(rgb, 3, 4, 12, 7, 225, 35, 145)
        fill_rect(rgb, 6, 1, 9, 2, 255, 120, 195)
        fill_rect(rgb, 6, 9, 9, 10, 255, 120, 195)
        fill_rect(rgb, 3, 5, 4, 6, 255, 120, 195)
        fill_rect(rgb, 11, 5, 12, 6, 255, 120, 195)
        fill_rect(rgb, 7, 5, 8, 6, 255, 215, 25)
    elif idx == 3:
        clear_px(rgb, 16, 6, 12)
        fill_rect(rgb, 3, 3, 12, 12, 215, 40, 55)
        set_px(rgb, 3, 3, 255, 210, 45)
        set_px(rgb, 12, 3, 255, 210, 45)
        set_px(rgb, 3, 12, 255, 210, 45)
        set_px(rgb, 12, 12, 255, 210, 45)
        fill_rect(rgb, 5, 5, 5, 10, 245, 240, 225)
        fill_rect(rgb, 10, 5, 10, 10, 245, 240, 225)
        set_px(rgb, 6, 6, 245, 240, 225)
        set_px(rgb, 7, 7, 245, 240, 225)
        set_px(rgb, 8, 8, 245, 240, 225)
        set_px(rgb, 9, 9, 245, 240, 225)
        fill_rect(rgb, 3, 13, 12, 13, 40, 195, 220)
        set_px(rgb, 5, 14, 40, 195, 220)
        set_px(rgb, 10, 14, 40, 195, 220)
    elif idx == 4:
        clear_px(rgb, 8, 10, 18)
        fill_rect(rgb, 2, 2, 6, 6, 245, 35, 130)
        fill_rect(rgb, 9, 2, 13, 6, 25, 135, 255)
        fill_rect(rgb, 2, 9, 6, 13, 35, 225, 85)
        fill_rect(rgb, 9, 9, 13, 13, 255, 120, 15)
        fill_rect(rgb, 7, 7, 8, 8, 255, 235, 60)
    elif idx == 5:
        clear_px(rgb, 6, 8, 28)
        fill_rect(rgb, 6, 3, 10, 11, 20, 95, 220)
        set_px(rgb, 10, 1, 255, 230, 40)
        set_px(rgb, 9, 2, 255, 230, 40); set_px(rgb, 10, 2, 255, 230, 40)
        set_px(rgb, 8, 3, 255, 230, 40); set_px(rgb, 9, 3, 255, 230, 40)
        set_px(rgb, 7, 4, 255, 230, 40); set_px(rgb, 8, 4, 255, 230, 40)
        set_px(rgb, 6, 5, 255, 230, 40); set_px(rgb, 7, 5, 255, 230, 40)
        fill_rect(rgb, 6, 6, 10, 7, 255, 230, 40)
        set_px(rgb, 8, 8, 255, 230, 40); set_px(rgb, 9, 8, 255, 230, 40)
        set_px(rgb, 7, 9, 255, 230, 40); set_px(rgb, 8, 9, 255, 230, 40)
        set_px(rgb, 6, 10, 255, 230, 40); set_px(rgb, 7, 10, 255, 230, 40)
        set_px(rgb, 6, 11, 255, 230, 40); set_px(rgb, 7, 11, 255, 230, 40)
        set_px(rgb, 5, 12, 255, 230, 40); set_px(rgb, 6, 12, 255, 230, 40)
        set_px(rgb, 5, 13, 255, 230, 40)
        set_px(rgb, 5, 14, 255, 230, 40)
        set_px(rgb, 9, 2, 240, 250, 255)
        set_px(rgb, 8, 4, 240, 250, 255)
        set_px(rgb, 7, 6, 240, 250, 255)
        set_px(rgb, 9, 7, 240, 250, 255)
        set_px(rgb, 8, 9, 240, 250, 255)
        set_px(rgb, 6, 12, 240, 250, 255)
        set_px(rgb, 3, 4, 40, 220, 255)
        set_px(rgb, 12, 11, 40, 220, 255)
    elif idx == 6:
        clear_px(rgb, 6, 12, 22)
        fill_rect(rgb, 4, 1, 9, 2, 40, 220, 255)
        fill_rect(rgb, 7, 3, 11, 4, 25, 135, 255)
        fill_rect(rgb, 9, 5, 12, 5, 25, 135, 255)
        fill_rect(rgb, 7, 6, 11, 7, 245, 35, 130)
        fill_rect(rgb, 4, 8, 9, 9, 245, 35, 130)
        fill_rect(rgb, 3, 10, 7, 11, 255, 120, 15)
        fill_rect(rgb, 5, 12, 10, 13, 255, 120, 15)
        fill_rect(rgb, 8, 13, 12, 14, 255, 215, 40)
    else:
        clear_px(rgb, 6, 10, 24)
        draw_border(rgb, 20, 75, 120)
        draw_brushograph_b(rgb, 6, 3, 235, 245, 255)
        set_px(rgb, 11, 4, 255, 235, 60)
        set_px(rgb, 12, 3, 255, 235, 60)
        set_px(rgb, 13, 2, 190, 120, 45)
        set_px(rgb, 3, 8, 135, 215, 255)
        set_px(rgb, 3, 9, 135, 215, 255)
        fill_rect(rgb, 2, 11, 4, 12, 245, 35, 130)
        fill_rect(rgb, 5, 11, 7, 12, 25, 135, 255)
        fill_rect(rgb, 8, 11, 10, 12, 35, 225, 85)
        fill_rect(rgb, 11, 11, 13, 12, 255, 120, 15)


def make_tree_preview_mask() -> list[int]:
    # Clean organic RandenTree silhouette inside paper bounds x=1..14, y=1..13
    pattern = [
        "................",
        "......####......",
        "....########....",
        "...###.##.###...",
        "..############..",
        "..##.######.##..",
        "...##########...",
        "....########....",
        "......####......",
        ".......##.......",
        "......####......",
        ".......##.......",
        ".....######.....",
        "....###..###....",
        "................",
        "................",
    ]
    mask = [0] * 256
    for y in range(16):
        for x in range(16):
            if pattern[y][x] == "#":
                mask[y * 16 + x] = 1
    return mask


def render_boot(step: int = 12, wifi: bool = True, cnc: bool = False) -> list[tuple[int, int, int]]:
    rgb = make_canvas()
    clear_px(rgb, 6, 8, 16)
    draw_border(rgb, 24, 38, 64)
    draw_brushograph_b(rgb, 5, 2, 235, 245, 255, min(7, max(1, step)))
    if (step % 2) == 0:
        set_px(rgb, 11, 2, 255, 245, 60)
    stripe_w = min(12, max(1, step + 1))
    for i in range(stripe_w):
        x = 2 + i
        r, g, b = POT_COLORS[POT_C1 + (i // 3)]
        set_px(rgb, x, 10, r, g, b)
        set_px(rgb, x, 11, r, g, b)
    fill_rect(rgb, 2, 14, 4, 14, 25, 135, 255)
    blink = (step % 2) == 0
    if wifi:
        fill_rect(rgb, 7, 14, 8, 14, 35, 225, 85)
    else:
        fill_rect(rgb, 7, 14, 8, 14, 255 if blink else 90, 165 if blink else 50, 20 if blink else 5)
    if cnc:
        fill_rect(rgb, 11, 14, 13, 14, 35, 225, 85)
    else:
        fill_rect(rgb, 11, 14, 13, 14, 255 if blink else 90, 165 if blink else 50, 20 if blink else 5)
    return rgb


def render_connect(step: int = 6, wifi: bool = True, cnc: bool = False) -> list[tuple[int, int, int]]:
    rgb = make_canvas()
    clear_px(rgb, 2, 6, 16)
    draw_border(rgb, 20, 40, 72)
    ar, ag, ab = (40, 210, 255) if wifi else (255, 165, 20)
    phase = (step // 2) % 4
    fill_rect(rgb, 7, 9, 8, 9, ar, ag, ab)
    if phase >= 1:
        fill_rect(rgb, 6, 7, 9, 7, ar, ag, ab)
        set_px(rgb, 5, 8, ar, ag, ab)
        set_px(rgb, 10, 8, ar, ag, ab)
    if phase >= 2:
        fill_rect(rgb, 5, 5, 10, 5, ar, ag, ab)
        set_px(rgb, 4, 6, ar, ag, ab)
        set_px(rgb, 11, 6, ar, ag, ab)
    if phase >= 3:
        fill_rect(rgb, 4, 3, 11, 3, ar, ag, ab)
        set_px(rgb, 3, 4, ar, ag, ab)
        set_px(rgb, 12, 4, ar, ag, ab)
    blink = (step % 2) == 0
    fill_rect(rgb, 2, 12, 4, 13, 25, 135, 255)
    if wifi:
        fill_rect(rgb, 6, 12, 9, 13, 35, 225, 85)
    else:
        fill_rect(rgb, 6, 12, 9, 13, 255 if blink else 75, 165 if blink else 45, 20 if blink else 5)
    if cnc:
        fill_rect(rgb, 11, 12, 13, 13, 35, 225, 85)
    else:
        fill_rect(rgb, 11, 12, 13, 13, 245 if blink else 80, 55 if blink else 18, 40 if blink else 12)
    return rgb


def render_menu(
    slot: int,
    step: int = 4,
    show_blueprint: bool = False,
    auto_loop: bool = False,
    cooldown_frac: float = 0.45,
    sonify_mode: int = 1,
    preview_mask: list[int] | None = None,
) -> list[tuple[int, int, int]]:
    rgb = make_canvas()
    slot %= 11
    if slot < 8:
        if show_blueprint and preview_mask:
            clear_px(rgb, 4, 8, 18)
            border_color = (18, 38, 68)
            draw_border(rgb, *border_color)
            for y in range(1, 14):
                for x in range(1, 15):
                    if preview_mask[y * 16 + x]:
                        set_px(rgb, x, y, 40, 220, 255)
            p5 = [POT_WATER, POT_C1, POT_C2, POT_C3, POT_C4]
            x5 = [2, 5, 7, 10, 12]
            for i in range(5):
                r, g, b = POT_COLORS[p5[i]]
                set_px(rgb, x5[i], 14, r, g, b)
        else:
            render_painting_icon(rgb, slot)
        fill_rect(rgb, 0, 0, 4, 6, 6, 6, 14)
        draw_small_digit(rgb, 1, 1, slot + 1, 255, 255, 255)
        if (step // 2) % 2 == 0:
            set_px(rgb, 14, 1, 35, 225, 85)
        else:
            set_px(rgb, 14, 1, 18, 85, 35)
    elif slot == 8:
        clear_px(rgb, 4, 10, 24)
        draw_border(rgb, 0, 145, 195)
        fill_rect(rgb, 5, 3, 6, 10, 235, 245, 255)
        fill_rect(rgb, 9, 3, 10, 10, 235, 245, 255)
        fill_rect(rgb, 7, 6, 8, 7, 235, 245, 255)
        phase = step % 3
        set_px(rgb, 4 - phase, 11 + phase, 255, 220, 40)
        set_px(rgb, 2, 13, 255, 220, 40)
        set_px(rgb, 3, 13, 255, 220, 40)
        set_px(rgb, 2, 12, 255, 220, 40)
    elif slot == 9:
        clear_px(rgb, 6, 10, 20)
        draw_border(rgb, 18, 38, 68)
        cr, cg, cb = (35, 225, 85) if auto_loop else (255, 165, 20)
        fill_rect(rgb, 5, 4, 10, 4, cr, cg, cb)
        fill_rect(rgb, 5, 11, 10, 11, cr, cg, cb)
        fill_rect(rgb, 4, 5, 4, 9, cr, cg, cb)
        fill_rect(rgb, 11, 6, 11, 10, cr, cg, cb)
        if (step // 2) % 2 == 0:
            set_px(rgb, 11, 5, 255, 255, 255)
            set_px(rgb, 4, 10, 255, 255, 255)
        else:
            set_px(rgb, 10, 3, 255, 255, 255)
            set_px(rgb, 5, 12, 255, 255, 255)
        if auto_loop:
            fill_rect(rgb, 13, 1, 14, 2, 35, 225, 85)
        else:
            fill_rect(rgb, 13, 1, 14, 2, 245, 55, 40)
    else:
        clear_px(rgb, 6, 8, 20)
        draw_border(rgb, 18, 38, 68)
        nr, ng, nb = (40, 220, 255)
        if sonify_mode == 2:
            nr, ng, nb = (235, 90, 245)
        elif sonify_mode == 0:
            nr, ng, nb = (90, 95, 110)
        fill_rect(rgb, 5, 4, 9, 5, nr, ng, nb)
        fill_rect(rgb, 5, 6, 5, 11, nr, ng, nb)
        fill_rect(rgb, 9, 6, 9, 10, nr, ng, nb)
        fill_rect(rgb, 3, 10, 5, 12, nr, ng, nb)
        fill_rect(rgb, 7, 9, 9, 11, nr, ng, nb)
        if sonify_mode != 0:
            w_phase = (step // 2) % 3
            if w_phase >= 1:
                fill_rect(rgb, 11, 7, 11, 9, 255, 255, 255)
            if w_phase >= 2:
                fill_rect(rgb, 13, 6, 13, 10, nr, ng, nb)
        if sonify_mode == 1:
            fill_rect(rgb, 13, 1, 14, 2, 35, 225, 85)
        elif sonify_mode == 2:
            fill_rect(rgb, 13, 1, 14, 2, 255, 220, 40)
        else:
            fill_rect(rgb, 13, 1, 14, 2, 245, 55, 40)

    if (step // 3) % 2 == 0:
        ch_r, ch_g, ch_b = 255, 220, 40
    else:
        ch_r, ch_g, ch_b = 140, 120, 25
    set_px(rgb, 0, 7, ch_r, ch_g, ch_b)
    set_px(rgb, 0, 8, ch_r, ch_g, ch_b)
    set_px(rgb, 15, 7, ch_r, ch_g, ch_b)
    set_px(rgb, 15, 8, ch_r, ch_g, ch_b)

    if auto_loop:
        set_px(rgb, 15, 0, 35, 225, 85)
        fill = max(0, min(14, int(round(cooldown_frac * 14.0))))
        for x in range(1, fill + 1):
            set_px(rgb, x, 15, 35, 225, 85)
    else:
        dots = [2, 3, 4, 5, 6, 7, 8, 9, 11, 12, 13]
        for i, dx in enumerate(dots):
            if i == slot:
                set_px(rgb, dx, 15, 255, 220, 40)
            elif i < 8:
                set_px(rgb, dx, 15, 55, 65, 90)
            else:
                set_px(rgb, dx, 15, 35, 85, 105)
    return rgb


def render_launch(painting_idx: int = 0, step: int = 2) -> list[tuple[int, int, int]]:
    rgb = make_canvas()
    render_painting_icon(rgb, painting_idx)
    if (step % 2) == 0:
        draw_border(rgb, 40, 255, 90)
    else:
        draw_border(rgb, 255, 215, 30)
    fill_rect(rgb, 2, 4, 13, 11, 6, 6, 14)
    draw_small_digit(rgb, 4, 5, (painting_idx % 8) + 1, 255, 255, 255)
    for y in range(5, 10):
        set_px(rgb, 9, y, 40, 255, 90)
    for y in range(6, 9):
        set_px(rgb, 10, y, 40, 255, 90)
    set_px(rgb, 11, 7, 40, 255, 90)
    return rgb


def render_homing(step: int = 2, home_step: int = 7, home_total: int = 12) -> list[tuple[int, int, int]]:
    rgb = make_canvas()
    clear_px(rgb, 2, 6, 18)
    draw_border(rgb, 0, 80, 110)
    fill_rect(rgb, 5, 5, 5, 10, 0, 105, 135)
    fill_rect(rgb, 10, 5, 10, 10, 0, 105, 135)
    fill_rect(rgb, 6, 7, 9, 8, 0, 105, 135)
    phase = step % 4
    set_px(rgb, 5 - phase, 10 + phase, 255, 190, 30)
    set_px(rgb, 1, 14, 255, 190, 30)
    set_px(rgb, 2, 14, 255, 190, 30)
    set_px(rgb, 1, 13, 255, 190, 30)
    set_px(rgb, 6, 8, 255, 255, 255)
    fill = max(1, min(14, int(round((home_step / home_total) * 14.0))))
    for x in range(1, fill + 1):
        set_px(rgb, x, 15, 255, 220, 40)
    set_px(rgb, 0, 0, 255, 220, 40)
    return rgb


def render_painting(preview_mask: list[int], step: int = 4) -> list[tuple[int, int, int]]:
    rgb = make_canvas()
    clear_px(rgb, 0, 0, 0)
    draw_border(rgb, 14, 26, 48)

    # 1) Dark Grey G-code Preview layer
    for y in range(1, 14):
        for x in range(1, 15):
            if preview_mask[y * 16 + x]:
                set_px(rgb, x, y, 42, 42, 48)

    # 2) Rich Multi-Color Painted Trail layer (using exact POT_COLORS)
    trail_strokes = [
        (POT_C3, [(7, 13), (8, 13), (7, 12), (8, 12), (7, 11), (8, 11), (6, 12), (9, 12)]),
        (POT_C2, [(5, 8), (6, 8), (7, 8), (8, 8), (9, 8), (4, 7), (5, 7), (6, 7), (7, 7), (8, 7), (9, 7), (10, 7)]),
        (POT_C1, [(4, 5), (5, 5), (6, 5), (7, 5), (8, 5), (9, 5), (10, 5), (5, 4), (6, 4), (7, 4), (8, 4), (9, 4)]),
        (POT_C4, [(6, 2), (7, 2), (8, 2), (9, 2), (5, 3), (6, 3), (8, 3)]),
    ]
    for pot, coords in trail_strokes:
        r, g, b = POT_COLORS[pot]
        for x, y in coords:
            set_px(rgb, x, y, r, g, b)

    # 3) Bottom 5-Pot Palette Tray on Row y=14 (POT_C4 currently active -> 2px wide)
    active_pot = POT_C4
    slots = [(POT_WATER, 1), (POT_C1, 4), (POT_C2, 7), (POT_C3, 10), (POT_C4, 13)]
    for pot, x0 in slots:
        r, g, b = POT_COLORS[pot]
        set_px(rgb, x0, 14, r, g, b)
        if pot == active_pot:
            set_px(rgb, x0 + 1, 14, r, g, b)

    # 4) Live yellow brush head
    set_px(rgb, 9, 3, 255, 245, 60)

    # 5) Top-right yellow dot (#1)
    set_px(rgb, 14, 0, 255, 245, 60)

    # 6) Bottom green SD progress bar (60% -> 8 px)
    for x in range(1, 9):
        set_px(rgb, x, 15, 35, 225, 85)

    # 7) Green RUN LED
    set_px(rgb, 0, 0, 35, 225, 85)
    return rgb


def render_paused(sd_pct: float = 62.0, step: int = 2) -> list[tuple[int, int, int]]:
    rgb = make_canvas()
    clear_px(rgb, 24, 14, 2)
    draw_border(rgb, 255, 175, 20)
    fill_rect(rgb, 4, 4, 6, 11, 255, 245, 210)
    fill_rect(rgb, 9, 4, 11, 11, 255, 245, 210)
    fill = max(0, min(14, int(round((sd_pct / 100.0) * 14.0))))
    for x in range(1, fill + 1):
        set_px(rgb, x, 15, 35, 225, 85)
    return rgb


def render_stop_confirm(secs: int = 4, frac: float = 0.72, step: int = 2) -> list[tuple[int, int, int]]:
    rgb = make_canvas()
    clear_px(rgb, 22, 4, 4)
    draw_border(rgb, 255, 35, 35)
    fill_rect(rgb, 3, 5, 9, 11, 255, 255, 255)
    fill_rect(rgb, 4, 6, 8, 10, 255, 35, 35)
    fill_rect(rgb, 11, 0, 15, 6, 6, 6, 14)
    draw_small_digit(rgb, 12, 1, secs, 255, 220, 40)
    fill_rect(rgb, 1, 15, 14, 15, 6, 6, 14)
    fill = max(1, min(14, int(math.ceil(frac * 14.0))))
    for x in range(1, fill + 1):
        set_px(rgb, x, 15, 255, 35, 35)
    return rgb


def render_done(finished_idx: int = 0, step: int = 2) -> list[tuple[int, int, int]]:
    rgb = make_canvas()
    render_painting_icon(rgb, finished_idx)
    draw_border(rgb, 40, 255, 90)
    fill_rect(rgb, 4, 4, 11, 11, 6, 6, 14)
    set_px(rgb, 5, 8, 255, 255, 255)
    set_px(rgb, 6, 9, 255, 255, 255)
    set_px(rgb, 7, 8, 255, 255, 255)
    set_px(rgb, 8, 7, 255, 255, 255)
    set_px(rgb, 9, 6, 255, 255, 255)
    set_px(rgb, 10, 5, 40, 255, 90)
    return rgb


def render_alarm(step: int = 2) -> list[tuple[int, int, int]]:
    rgb = make_canvas()
    clear_px(rgb, 18, 0, 0)
    draw_border(rgb, 255, 30, 30)
    fill_rect(rgb, 7, 3, 8, 9, 255, 220, 40)
    fill_rect(rgb, 7, 11, 8, 12, 255, 220, 40)
    return rgb


def write_png(path: Path, width: int, height: int, rows: list[bytes]) -> None:
    def chunk(tag: bytes, data: bytes) -> bytes:
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    raw = b"".join(b"\x00" + r for r in rows)
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    path.write_bytes(png)


def render_ditoo_png(rgb: list[tuple[int, int, int]], out_path: Path, cell_px: int = 20) -> None:
    """Render 16x16 RGB pixels onto a matte 320x320 rounded LED diffuser grid."""
    size = 16 * cell_px
    bezel = (11, 14, 20)

    # Precompute diffuser shape weights per (lx, ly) inside cell_px x cell_px
    weights = [[0.0] * cell_px for _ in range(cell_px)]
    half = (cell_px - 1) / 2.0
    for ly in range(cell_px):
        dy = abs(ly - half) / half
        for lx in range(cell_px):
            dx = abs(lx - half) / half
            # Superellipse rounded square LED cell
            dist = (dx ** 3.4 + dy ** 3.4) ** (1.0 / 3.4)
            if dist > 0.88:
                weights[ly][lx] = 0.0
            else:
                # Subtle brighter LED center diffuser
                glow = 1.0 - 0.22 * (dist / 0.88) ** 2
                weights[ly][lx] = glow

    rows: list[bytes] = []
    for gy in range(16):
        for ly in range(cell_px):
            row = bytearray(size * 3)
            off = 0
            for gx in range(16):
                pr, pg, pb = rgb[gy * 16 + gx]
                lit = (pr + pg + pb) > 0
                for lx in range(cell_px):
                    w = weights[ly][lx]
                    if w <= 0.0:
                        r, g, b = bezel
                    elif not lit:
                        # Subtle dark unlit LED plastic lens
                        r, g, b = 17, 21, 30
                    else:
                        # Slight minimum floor + boosted luminance like photographed LEDs
                        r = min(255, int(14 + pr * w * 1.05))
                        g = min(255, int(14 + pg * w * 1.05))
                        b = min(255, int(18 + pb * w * 1.05))
                    row[off] = r
                    row[off + 1] = g
                    row[off + 2] = b
                    off += 3
            rows.append(bytes(row))

    write_png(out_path, size, size, rows)


def main() -> None:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    tree_mask = make_tree_preview_mask()

    shots = [
        ("01_boot.png", render_boot(step=12, wifi=True, cnc=False)),
        ("02_connect.png", render_connect(step=6, wifi=True, cnc=False)),
        ("03_menu_1_randentree.png", render_menu(0, step=4)),
        ("04_menu_2_ebuka.png", render_menu(1, step=4)),
        ("05_menu_3_flower.png", render_menu(2, step=4)),
        ("05b_menu_4_nam.png", render_menu(3, step=4)),
        ("05c_menu_5_dusjagr_quad.png", render_menu(4, step=4)),
        ("05d_menu_6_tesla_sig.png", render_menu(5, step=4)),
        ("05e_menu_7_ribbon.png", render_menu(6, step=4)),
        ("05f_menu_8_logo_mikro.png", render_menu(7, step=4)),
        ("06_menu_blueprint.png", render_menu(0, step=4, show_blueprint=True, preview_mask=tree_mask)),
        ("07_menu_4_home.png", render_menu(8, step=4)),
        ("08_menu_5_autoloop.png", render_menu(9, step=4, auto_loop=True, cooldown_frac=0.58)),
        ("09_menu_6_sonify_pent.png", render_menu(10, step=4, sonify_mode=1)),
        ("10_menu_6_sonify_raw.png", render_menu(10, step=4, sonify_mode=2)),
        ("11_menu_6_sonify_off.png", render_menu(10, step=4, sonify_mode=0)),
        ("12_launch.png", render_launch(0, step=2)),
        ("13_homing.png", render_homing(step=2, home_step=7, home_total=12)),
        ("14_painting.png", render_painting(tree_mask, step=4)),
        ("15_paused.png", render_paused(sd_pct=62.0, step=2)),
        ("16_stop_confirm.png", render_stop_confirm(secs=4, frac=0.72, step=2)),
        ("17_done.png", render_done(0, step=2)),
        ("18_alarm.png", render_alarm(step=2)),
    ]

    for fname, rgb in shots:
        out_p = OUT_DIR / fname
        render_ditoo_png(rgb, out_p)
        print(f"Wrote {out_p.name} ({out_p.stat().st_size} B)")


if __name__ == "__main__":
    main()
