#!/usr/bin/env python3
"""
Standalone ISO/IEC 18004 QR Code Generator (Byte mode, ECC Level M, Versions 2-5).
Exports crisp SVG vectors and high-resolution PNG images with a 4-module quiet zone.

Usage:
    python3 docs/tools/generate_qr.py
    python3 docs/tools/generate_qr.py <url> <output_stem>
"""

import os
import sys
from PIL import Image


# Version -> (size, data_bytes_per_block, num_blocks, ec_bytes_per_block, alignment_coords)
# All specified for ECC Level M.
VERSION_M_SPECS = {
    2: (25, 28, 1, 16, [6, 18]),
    3: (29, 44, 1, 26, [6, 22]),
    4: (33, 32, 2, 18, [6, 26]),
    5: (37, 43, 2, 24, [6, 30]),
}

GF_EXP = [0] * 255
GF_LOG = [0] * 256


def _init_gf() -> None:
    x = 1
    for i in range(255):
        GF_EXP[i] = x
        GF_LOG[x] = i
        x <<= 1
        if x >= 256:
            x ^= 0x11D


_init_gf()


def gf_mul(a: int, b: int) -> int:
    if a == 0 or b == 0:
        return 0
    return GF_EXP[(GF_LOG[a] + GF_LOG[b]) % 255]


def rs_generator_poly(ec_len: int) -> list[int]:
    poly = [1]
    for i in range(ec_len):
        root = GF_EXP[i]
        nxt = [0] * (len(poly) + 1)
        for j, coeff in enumerate(poly):
            nxt[j] ^= coeff
            nxt[j + 1] ^= gf_mul(coeff, root)
        poly = nxt
    return poly


def rs_encode_block(data: list[int], ec_len: int) -> list[int]:
    gen = rs_generator_poly(ec_len)
    buf = list(data) + [0] * ec_len
    for i in range(len(data)):
        coef = buf[i]
        if coef != 0:
            for j in range(1, len(gen)):
                buf[i + j] ^= gf_mul(gen[j], coef)
    return buf[len(data):]


def choose_version(byte_len: int) -> int:
    # Byte mode overhead: 4-bit mode + 8-bit count + 4-bit terminator = 16 bits (2 bytes)
    needed_bytes = byte_len + 2
    for ver in sorted(VERSION_M_SPECS):
        _, data_per_blk, n_blk, _, _ = VERSION_M_SPECS[ver]
        if needed_bytes <= data_per_blk * n_blk:
            return ver
    raise ValueError(f"Payload too long ({byte_len} bytes) for V2-V5 Level M")


def encode_data_bits(payload: bytes, version: int) -> list[int]:
    _, data_per_blk, n_blk, ec_per_blk, _ = VERSION_M_SPECS[version]
    total_data_bytes = data_per_blk * n_blk
    total_data_bits = total_data_bytes * 8

    bits: list[int] = []

    def push_bits(val: int, width: int) -> None:
        for shift in range(width - 1, -1, -1):
            bits.append((val >> shift) & 1)

    push_bits(0b0100, 4)  # Byte mode
    push_bits(len(payload), 8)
    for b in payload:
        push_bits(b, 8)

    term = min(4, total_data_bits - len(bits))
    bits.extend([0] * term)
    while len(bits) % 8 != 0:
        bits.append(0)

    data_bytes = [0] * (len(bits) // 8)
    for i in range(len(data_bytes)):
        byte_val = 0
        for bit_idx in range(8):
            byte_val = (byte_val << 1) | bits[i * 8 + bit_idx]
        data_bytes[i] = byte_val

    pad_cycle = (0xEC, 0x11)
    pad_idx = 0
    while len(data_bytes) < total_data_bytes:
        data_bytes.append(pad_cycle[pad_idx])
        pad_idx ^= 1

    blocks = [
        data_bytes[i * data_per_blk : (i + 1) * data_per_blk]
        for i in range(n_blk)
    ]
    ec_blocks = [rs_encode_block(blk, ec_per_blk) for blk in blocks]

    interleaved: list[int] = []
    for col in range(data_per_blk):
        for blk in blocks:
            interleaved.append(blk[col])
    for col in range(ec_per_blk):
        for ec in ec_blocks:
            interleaved.append(ec[col])

    out_bits: list[int] = []
    for b in interleaved:
        for shift in range(7, -1, -1):
            out_bits.append((b >> shift) & 1)
    out_bits.extend([0] * 7)  # Versions 2-5 always have 7 remainder bits
    return out_bits


def build_base_matrix(version: int) -> tuple[list[list[int]], list[list[bool]]]:
    size, _, _, _, align = VERSION_M_SPECS[version]
    mat = [[0] * size for _ in range(size)]
    func = [[False] * size for _ in range(size)]

    def set_func(r: int, c: int, val: int) -> None:
        if 0 <= r < size and 0 <= c < size:
            mat[r][c] = val
            func[r][c] = True

    def place_finder(top: int, left: int) -> None:
        for dr in range(-1, 8):
            for dc in range(-1, 8):
                r, c = top + dr, left + dc
                if 0 <= r < size and 0 <= c < size:
                    in_box = 0 <= dr <= 6 and 0 <= dc <= 6
                    dark = in_box and (
                        dr in (0, 6)
                        or dc in (0, 6)
                        or (2 <= dr <= 4 and 2 <= dc <= 4)
                    )
                    set_func(r, c, 1 if dark else 0)

    place_finder(0, 0)
    place_finder(0, size - 7)
    place_finder(size - 7, 0)

    for ar in align:
        for ac in align:
            if (ar <= 8 and ac <= 8) or (ar <= 8 and ac >= size - 9) or (ar >= size - 9 and ac <= 8):
                continue
            for dr in range(-2, 3):
                for dc in range(-2, 3):
                    dark = max(abs(dr), abs(dc)) != 1
                    set_func(ar + dr, ac + dc, 1 if dark else 0)

    for i in range(8, size - 8):
        bit = 1 if (i % 2 == 0) else 0
        set_func(6, i, bit)
        set_func(i, 6, bit)

    # Dark module & reserved format info pixels
    set_func(size - 8, 8, 1)
    for r in range(9):
        if r != 6:
            set_func(r, 8, 0)
    for c in range(9):
        if c != 6:
            set_func(8, c, 0)
    for r in range(size - 7, size):
        set_func(r, 8, 0)
    for c in range(size - 8, size):
        set_func(8, c, 0)

    return mat, func


def place_data_bits(mat: list[list[int]], func: list[list[bool]], bits: list[int]) -> None:
    size = len(mat)
    idx = 0
    col = size - 1
    upward = True
    while col > 0:
        if col == 6:
            col -= 1
        rows = range(size - 1, -1, -1) if upward else range(size)
        for r in rows:
            for dc in (0, 1):
                c = col - dc
                if not func[r][c] and idx < len(bits):
                    mat[r][c] = bits[idx]
                    idx += 1
        col -= 2
        upward = not upward
    if idx != len(bits):
        raise RuntimeError(f"Placed {idx} bits, expected {len(bits)}")


def format_bits_level_m(mask_id: int) -> int:
    # ECC Level M indicator is 00 (2 bits)
    data = mask_id & 0x07
    d = data << 10
    for shift in range(4, -1, -1):
        if d & (1 << (shift + 10)):
            d ^= 0x537 << shift
    return ((data << 10) | d) ^ 0x5412


def apply_format_info(mat: list[list[int]], mask_id: int) -> None:
    size = len(mat)
    fmt = format_bits_level_m(mask_id)
    coords1 = (
        [(8, 0), (8, 1), (8, 2), (8, 3), (8, 4), (8, 5), (8, 7), (8, 8), (7, 8)]
        + [(5 - i, 8) for i in range(6)]
    )
    coords2 = (
        [(size - 1 - i, 8) for i in range(7)]
        + [(8, size - 8 + i) for i in range(8)]
    )
    for idx in range(15):
        bit = (fmt >> (14 - idx)) & 1
        r1, c1 = coords1[idx]
        r2, c2 = coords2[idx]
        mat[r1][c1] = bit
        mat[r2][c2] = bit


def mask_predicate(mask_id: int, r: int, c: int) -> bool:
    if mask_id == 0:
        return (r + c) % 2 == 0
    if mask_id == 1:
        return r % 2 == 0
    if mask_id == 2:
        return c % 3 == 0
    if mask_id == 3:
        return (r + c) % 3 == 0
    if mask_id == 4:
        return (r // 2 + c // 3) % 2 == 0
    if mask_id == 5:
        return (r * c) % 2 + (r * c) % 3 == 0
    if mask_id == 6:
        return ((r * c) % 2 + (r * c) % 3) % 2 == 0
    return ((r + c) % 2 + (r * c) % 3) % 2 == 0


def penalty_score(mat: list[list[int]]) -> int:
    size = len(mat)
    score = 0

    # N1: 5+ consecutive same-color modules in rows and columns
    for is_row in (True, False):
        for i in range(size):
            run_color = -1
            run_len = 0
            for j in range(size):
                val = mat[i][j] if is_row else mat[j][i]
                if val == run_color:
                    run_len += 1
                    if run_len == 5:
                        score += 3
                    elif run_len > 5:
                        score += 1
                else:
                    run_color = val
                    run_len = 1

    # N2: 2x2 same-color blocks
    for r in range(size - 1):
        for c in range(size - 1):
            v = mat[r][c]
            if v == mat[r][c + 1] == mat[r + 1][c] == mat[r + 1][c + 1]:
                score += 3

    # N3: Finder-like 1:1:3:1:1 with 4 light modules on either side
    p1 = (1, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0)
    p2 = (0, 0, 0, 0, 1, 0, 1, 1, 1, 0, 1)
    for r in range(size):
        row = mat[r]
        for c in range(size - 10):
            seg = tuple(row[c : c + 11])
            if seg == p1 or seg == p2:
                score += 40
    for c in range(size):
        col = [mat[r][c] for r in range(size)]
        for r in range(size - 10):
            seg = tuple(col[r : r + 11])
            if seg == p1 or seg == p2:
                score += 40

    # N4: Dark module ratio vs 50%
    dark = sum(sum(row) for row in mat)
    pct = (dark * 100) / (size * size)
    score += int(abs(pct - 50) // 5) * 10
    return score


def generate_qr_matrix(text: str) -> list[list[int]]:
    payload = text.encode("utf-8")
    version = choose_version(len(payload))
    bits = encode_data_bits(payload, version)
    base, func = build_base_matrix(version)
    place_data_bits(base, func, bits)

    size = len(base)
    best_mat = None
    best_score = 10**9
    for mask_id in range(8):
        cand = [
            [
                base[r][c] ^ (1 if (not func[r][c] and mask_predicate(mask_id, r, c)) else 0)
                for c in range(size)
            ]
            for r in range(size)
        ]
        apply_format_info(cand, mask_id)
        sc = penalty_score(cand)
        if sc < best_score:
            best_score = sc
            best_mat = cand
    assert best_mat is not None
    return best_mat


def save_svg(mat: list[list[int]], path: str, quiet: int = 4, module_px: int = 10) -> None:
    size = len(mat)
    total = (size + quiet * 2) * module_px
    rects = []
    for r, row in enumerate(mat):
        for c, val in enumerate(row):
            if val:
                x = (c + quiet) * module_px
                y = (r + quiet) * module_px
                rects.append(f"M{x},{y}h{module_px}v{module_px}h-{module_px}z")
    d = "".join(rects)
    svg = (
        f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {total} {total}" '
        f'width="{total}" height="{total}" shape-rendering="crispEdges">\n'
        f'  <rect width="100%" height="100%" fill="#ffffff"/>\n'
        f'  <path d="{d}" fill="#000000"/>\n'
        f"</svg>\n"
    )
    with open(path, "w", encoding="utf-8") as f:
        f.write(svg)


def save_png(mat: list[list[int]], path: str, quiet: int = 4, target_px: int = 1000) -> tuple[int, int]:
    size = len(mat)
    full_mods = size + quiet * 2
    scale = max(16, target_px // full_mods)
    dim = full_mods * scale
    img = Image.new("L", (full_mods, full_mods), 255)
    px = img.load()
    for r, row in enumerate(mat):
        for c, val in enumerate(row):
            if val:
                px[c + quiet, r + quiet] = 0
    resample_nearest = getattr(Image, "Resampling", Image).NEAREST
    img = img.resize((dim, dim), resample_nearest)
    img.save(path, format="PNG")
    return dim, dim


def main() -> int:
    repo_root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
    out_dir = os.path.join(repo_root, "docs", "qr")
    os.makedirs(out_dir, exist_ok=True)

    if len(sys.argv) >= 3:
        targets = [(sys.argv[2], sys.argv[1])]
    else:
        targets = [
            ("qr_openbrushograph", "https://openbrushograph.github.io/"),
            ("qr_ditoo_showcase", "https://openbrushograph.github.io/ditoo-brusho-showcase/"),
            ("qr_sgmk_wiki", "https://wiki.sgmk-ssam.ch/wiki/Brushograph"),
        ]

    for stem, url in targets:
        mat = generate_qr_matrix(url)
        svg_path = os.path.join(out_dir, f"{stem}.svg")
        png_path = os.path.join(out_dir, f"{stem}.png")
        save_svg(mat, svg_path)
        w, h = save_png(mat, png_path)
        print(f"Generated {stem} ({len(mat)}x{len(mat)} modules -> {w}x{h} PNG + SVG) for {url}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
