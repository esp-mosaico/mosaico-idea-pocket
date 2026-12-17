#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""
Bake all 36 studio-grade Mosaico Pocket launcher icons (official 236x236
mosaico-ui app-icons + freshly generated matching icons) into a compact
16-color per-icon RGB565 + 4-bit RLE C include (`main/generated/mp_icons_data.inc`)
AND emit a WYSIWYG 6x6 118x118 medallion contact sheet for visual QA.

Target budget: ~50-68 KiB Flash total for all 36 anti-aliased icons (86x86
pictograms centered inside procedurally anti-aliased 118x118 #FCFCFF discs).
"""
from __future__ import annotations

import glob
import math
import os
import shutil
import sys
from pathlib import Path
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
GEN_DIR = ROOT / "tools" / "icons_src"
OFFICIAL_DIR = Path(os.environ.get("MOSAICO_UI_ICONS_DIR", str(ROOT / "tools" / "icons_official")))
ARTIFACT_DIR = Path(os.environ.get("MOSAICO_ICON_STAGING_DIR", str(ROOT / "tools" / "icons_staging")))
OUT_INC = ROOT / "main" / "generated" / "mp_icons_data.inc"
OUT_SHEET = ARTIFACT_DIR / "showcase_36_icons.png"

SPR_W = 86
SPR_H = 86
DISC_D = 118

# Exact mp_icon_id_t enum order (0..35):
# (enum_name, display_label, source_kind, filename_or_prefix)
# source_kind: "official" -> OFFICIAL_DIR/name, "gen" -> GEN_DIR/name.png (pulled from ARTIFACT_DIR if newer)
ICONS: list[tuple[str, str, str, str]] = [
    # Page 1: Core & Media
    ("MP_ICO_XIAOZHI",   "01 Xiaozhi",   "gen",      "xiaozhi"),
    ("MP_ICO_CAMERA",    "02 Camera",    "gen",      "camera"),
    ("MP_ICO_VAULT",     "03 Vault",     "official", "album.png"),
    ("MP_ICO_CLOCK",     "04 Clock",     "official", "clock.png"),
    ("MP_ICO_CALENDAR",  "05 Calendar",  "official", "agenda.png"),
    ("MP_ICO_ECHO",      "06 Echo",      "gen",      "echo"),
    # Page 2: Focus & Live
    ("MP_ICO_FOCUS",     "07 Focus",     "official", "stopwatch.png"),
    ("MP_ICO_WELLNESS",  "08 Weather",   "official", "weather.png"),
    ("MP_ICO_BREATHE",   "09 Breathe",   "gen",      "breathe"),
    ("MP_ICO_NOISE",     "10 Noise",     "gen",      "noise"),
    ("MP_ICO_STREAK",    "11 Stocks",    "gen",      "stocks"),
    ("MP_ICO_LIGHT",     "12 Light",     "gen",      "light"),
    # Page 3: Tools & RF
    ("MP_ICO_LEVEL",     "13 Level",     "gen",      "level"),
    ("MP_ICO_METERS",    "14 Meters",    "gen",      "meters"),
    ("MP_ICO_REMOTE",    "15 Calc",      "official", "calculator.png"),
    ("MP_ICO_WORKOUT",   "16 Workout",   "gen",      "workout"),
    ("MP_ICO_LUCKY",     "17 Decision",  "official", "decision.png"),
    ("MP_ICO_SCORE",     "18 Signal",    "official", "signal-hunter.png"),
    # Page 4: Music & Ritual
    ("MP_ICO_TUNER",     "19 Tuner",     "gen",      "tuner"),
    ("MP_ICO_BEAT",      "20 Beat",      "gen",      "beat"),
    ("MP_ICO_CHORDS",    "21 Chords",    "gen",      "chords"),
    ("MP_ICO_FRET",      "22 Fret",      "gen",      "fret"),
    ("MP_ICO_SCOPE",     "23 Scope",     "gen",      "scope"),
    ("MP_ICO_EAR",       "24 Fortune",   "official", "fortune.png"),
    # Page 5: Living Desk
    ("MP_ICO_LIQUID",    "25 AquaTank",  "gen",      "aquarium"),
    ("MP_ICO_SILK",      "26 Radar",     "official", "radar.png"),
    ("MP_ICO_KINETIC",   "27 Matrix",    "official", "digital-rain-clock.png"),
    ("MP_ICO_PLANT",     "28 Plant",     "gen",      "plant"),
    ("MP_ICO_FIDGET",    "29 Fidget",    "gen",      "fidget"),
    ("MP_ICO_MORSE",     "30 Fans",      "gen",      "fans"),
    # Page 6: Arcade & System
    ("MP_ICO_NEON_RAIN", "31 AirBattle", "official", "air-battle.png"),
    ("MP_ICO_COPYCAT",   "32 GoldMiner", "official", "gold-miner.png"),
    ("MP_ICO_STRATEGY",  "33 Puzzles",   "official", "puzzle-games.png"),
    ("MP_ICO_REFLEX",    "34 ToyBox",    "official", "rolling-maze.png"),
    ("MP_ICO_ARCADE",    "35 Arcade",    "official", "bricks.png"),
    ("MP_ICO_SETTINGS",  "36 Settings",  "gen",      "settings"),
]


def rgb888_to_rgb565(r: int, g: int, b: int) -> int:
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)


def rgb565_to_rgb888(c: int) -> tuple[int, int, int]:
    r = ((c >> 11) & 0x1F) * 255 // 31
    g = ((c >> 5) & 0x3F) * 255 // 63
    b = (c & 0x1F) * 255 // 31
    return (r, g, b)


def sync_generated_sources() -> None:
    """Copy newest generated .jpg/.png artifacts into assets/icons_gen/<prefix>.png."""
    GEN_DIR.mkdir(parents=True, exist_ok=True)
    for _, _, kind, prefix in ICONS:
        if kind != "gen":
            continue
        dst = GEN_DIR / f"{prefix}.png"
        # Look for matching generated image in ARTIFACT_DIR (e.g. light_179699*.jpg or stocks_v2_*.jpg)
        cands = sorted(
            glob.glob(str(ARTIFACT_DIR / f"{prefix}_*.jpg"))
            + glob.glob(str(ARTIFACT_DIR / f"{prefix}_*.png")),
            key=os.path.getmtime,
        )
        if cands:
            src = Path(cands[-1])
            if not dst.exists() or src.stat().st_mtime > dst.stat().st_mtime:
                im = Image.open(src).convert("RGBA")
                im.save(dst)


def normalize_to_sprite(img_path: Path, is_official: bool) -> Image.Image:
    """
    Extract the off-white circular disc, normalize to 118x118, isolate the inner
    pictogram (stripping any rim/exterior artifacts), and optically normalize
    into an 86x86 RGB image over pure #FCFCFF background.
    """
    im = Image.open(img_path).convert("RGBA")
    w, h = im.size

    if is_official:
        # Official mosaico-ui icons are 236x236 RGBA with disc occupying 230x230 at (3,3)
        bg = Image.new("RGBA", (w, h), (252, 252, 255, 255))
        comp = Image.alpha_composite(bg, im).convert("RGB")
        disc = comp.resize((DISC_D, DISC_D), Image.Resampling.LANCZOS)
    else:
        # Generated icons may have black, light-gray, or pure-white exterior outside the disc.
        # Inspect corner color to cleanly separate exterior vs off-white disc vs foreground pictogram.
        rgb = im.convert("RGB")
        px = rgb.load()
        corners = [px[2, 2], px[w - 3, 2], px[2, h - 3], px[w - 3, h - 3]]
        c_luma = sum((r + g + b) // 3 for r, g, b in corners) // 4
        if c_luma < 100:
            # Dark/black exterior: locate bright circular disc precisely
            min_x, min_y, max_x, max_y = w, h, -1, -1
            for y in range(h):
                for x in range(w):
                    r, g, b = px[x, y]
                    if r >= 200 and g >= 200 and b >= 200:
                        if x < min_x: min_x = x
                        if y < min_y: min_y = y
                        if x > max_x: max_x = x
                        if y > max_y: max_y = y
            if max_x > min_x + 20 and max_y > min_y + 20:
                cx_d = (min_x + max_x) / 2.0
                cy_d = (min_y + max_y) / 2.0
                half = max(max_x - min_x, max_y - min_y) / 2.0
                crop = rgb.crop((
                    max(0, int(round(cx_d - half))),
                    max(0, int(round(cy_d - half))),
                    min(w, int(round(cx_d + half))),
                    min(h, int(round(cy_d + half))),
                ))
                disc = crop.resize((DISC_D, DISC_D), Image.Resampling.LANCZOS)
            else:
                disc = rgb.resize((DISC_D, DISC_D), Image.Resampling.LANCZOS)
        elif c_luma < 235:
            # Light-gray exterior: locate brighter off-white disc pixels
            thresh = min(242, c_luma + 10)
            min_x, min_y, max_x, max_y = w, h, -1, -1
            for y in range(h):
                for x in range(w):
                    r, g, b = px[x, y]
                    if (r + g + b) // 3 >= thresh and (max(r, g, b) - min(r, g, b) <= 18):
                        if x < min_x: min_x = x
                        if y < min_y: min_y = y
                        if x > max_x: max_x = x
                        if y > max_y: max_y = y
            if max_x > min_x + 20 and max_y > min_y + 20:
                cx_d = (min_x + max_x) / 2.0
                cy_d = (min_y + max_y) / 2.0
                half = max(max_x - min_x, max_y - min_y) / 2.0
                crop = rgb.crop((
                    max(0, int(round(cx_d - half))),
                    max(0, int(round(cy_d - half))),
                    min(w, int(round(cx_d + half))),
                    min(h, int(round(cy_d + half))),
                ))
                disc = crop.resize((DISC_D, DISC_D), Image.Resampling.LANCZOS)
            else:
                disc = rgb.resize((DISC_D, DISC_D), Image.Resampling.LANCZOS)
        else:
            # Pure white exterior: pictogram sits cleanly centered on white
            disc = rgb.resize((DISC_D, DISC_D), Image.Resampling.LANCZOS)

    # Mask outside radius 51 (leaves guaranteed 8px clean disc ring around inner zone)
    # and find exact foreground bounding box of the pictogram inside the disc.
    dpx = disc.load()
    cx = (DISC_D - 1) / 2.0
    cy = (DISC_D - 1) / 2.0
    fg_x0, fg_y0, fg_x1, fg_y1 = DISC_D, DISC_D, -1, -1
    max_r_sq = 50.0 * 50.0
    for y in range(DISC_D):
        for x in range(DISC_D):
            dx = x - cx
            dy = y - cy
            if dx * dx + dy * dy > max_r_sq:
                dpx[x, y] = (252, 252, 255)
                continue
            r, g, b = dpx[x, y]
            # Snap very-near-white JPEG noise to exact #FCFCFF
            if r >= 234 and g >= 234 and b >= 234 and (max(r, g, b) - min(r, g, b) <= 14):
                dpx[x, y] = (252, 252, 255)
            else:
                if x < fg_x0: fg_x0 = x
                if y < fg_y0: fg_y0 = y
                if x > fg_x1: fg_x1 = x
                if y > fg_y1: fg_y1 = y

    out = Image.new("RGB", (SPR_W, SPR_H), (252, 252, 255))
    if fg_x1 <= fg_x0 or fg_y1 <= fg_y0:
        return out

    # Add 2px padding around pictogram bbox so AA fringes are preserved
    px0 = max(0, fg_x0 - 2)
    py0 = max(0, fg_y0 - 2)
    px1 = min(DISC_D, fg_x1 + 3)
    py1 = min(DISC_D, fg_y1 + 3)
    glyph = disc.crop((px0, py0, px1, py1))
    gw, gh = glyph.size
    gmax = max(gw, gh)

    # Harmonize optical fill inside 118px disc:
    # Official icons already calibrated around ~72-80px; clamp/scale generated icons to exact 76px max
    # (which is 64.4% of 118px — matching clock.png & calculator.png with generous white breathing rim!)
    target_max = 78 if is_official else 76
    if is_official:
        # Preserve official optical ratio unless exceeding SPR_W - 2
        scale = min(1.0, (SPR_W - 2) / float(gmax)) if gmax > (SPR_W - 2) else 1.0
    else:
        scale = target_max / float(gmax)
    nw = max(1, int(round(gw * scale)))
    nh = max(1, int(round(gh * scale)))
    if nw != gw or nh != gh:
        glyph = glyph.resize((nw, nh), Image.Resampling.LANCZOS)

    ox = (SPR_W - nw) // 2
    oy = (SPR_H - nh) // 2
    out.paste(glyph, (ox, oy))
    return out


def encode_icon(im: Image.Image) -> tuple[list[int], bytes]:
    """Quantize 86x86 RGB icon into 16-entry RGB565 palette (0 = transparent) + 4-bit RLE."""
    px = list(im.getdata())
    fg_mask = [not (r >= 240 and g >= 240 and b >= 242 and (max(r, g, b) - min(r, g, b) <= 12)) for (r, g, b) in px]
    fg_im = Image.new("RGB", (SPR_W, SPR_H), (252, 252, 255))
    fg_im.putdata([(r, g, b) if m else (252, 252, 255) for (r, g, b), m in zip(px, fg_mask)])
    q = fg_im.quantize(colors=15, method=Image.Quantize.MEDIANCUT)
    raw_pal = q.getpalette()[:45]
    pal565 = [rgb888_to_rgb565(252, 252, 255)]
    for i in range(15):
        r, g, b = raw_pal[i * 3], raw_pal[i * 3 + 1], raw_pal[i * 3 + 2]
        pal565.append(rgb888_to_rgb565(r, g, b))

    qdata = list(q.getdata())
    nibbles = [0 if not m else (v + 1) for v, m in zip(qdata, fg_mask)]

    # Compact 4-bit RLE:
    #   0x80..0xFF: run of (b - 0x80) + 1 transparent pixels (index 0) [1..128]
    #   0x40..0x7F: run of (b - 0x40) + 3 identical pixels [3..66], next byte = idx (1..15)
    #   0x00..0x3F: literal run of b + 1 nibbles [1..64], packed 2/byte (hi<<4 | lo)
    out = bytearray()
    i, n = 0, len(nibbles)
    while i < n:
        j = i + 1
        while j < n and nibbles[j] == nibbles[i] and (j - i) < 128:
            j += 1
        run = j - i
        if nibbles[i] == 0 and run >= 2:
            r = min(run, 128)
            out.append(0x80 | (r - 1))
            i += r
        elif nibbles[i] != 0 and run >= 3:
            r = min(run, 66)
            out.append(0x40 | (r - 3))
            out.append(nibbles[i])
            i += r
        else:
            lits: list[int] = []
            while i < n and len(lits) < 64:
                if nibbles[i] == 0 and i + 1 < n and nibbles[i + 1] == 0:
                    break
                if nibbles[i] != 0 and i + 2 < n and nibbles[i] == nibbles[i + 1] == nibbles[i + 2]:
                    break
                lits.append(nibbles[i])
                i += 1
            out.append(len(lits) - 1)
            for k in range(0, len(lits), 2):
                a = lits[k]
                b = lits[k + 1] if (k + 1) < len(lits) else 0
                out.append((a << 4) | b)
    return pal565, bytes(out)


def decode_icon_preview(pal565: list[int], rle: bytes) -> Image.Image:
    """Exact bit-for-bit Python twin of C RLE decoder onto a 118x118 #FCFCFF medallion."""
    med = Image.new("RGB", (DISC_D, DISC_D), (0, 0, 0))
    draw = ImageDraw.Draw(med)
    draw.ellipse((1, 1, DISC_D - 2, DISC_D - 2), fill=(252, 252, 255))
    ox = (DISC_D - SPR_W) // 2
    oy = (DISC_D - SPR_H) // 2
    mpx = med.load()

    pos = 0
    total = SPR_W * SPR_H
    idx = 0
    rlen = len(rle)
    while idx < rlen and pos < total:
        tag = rle[idx]
        idx += 1
        if tag & 0x80:
            pos += (tag & 0x7F) + 1
        elif tag & 0x40:
            cnt = (tag & 0x3F) + 3
            col = rgb565_to_rgb888(pal565[rle[idx] & 0x0F])
            idx += 1
            for _ in range(cnt):
                if pos >= total:
                    break
                mpx[ox + (pos % SPR_W), oy + (pos // SPR_W)] = col
                pos += 1
        else:
            cnt = (tag & 0x3F) + 1
            for k in range(cnt):
                b = rle[idx + (k >> 1)]
                nib = (b >> 4) if ((k & 1) == 0) else (b & 0x0F)
                if pos < total and nib != 0:
                    mpx[ox + (pos % SPR_W), oy + (pos // SPR_W)] = rgb565_to_rgb888(pal565[nib])
                pos += 1
            idx += (cnt + 1) >> 1
    assert pos == total, f"RLE decode mismatch: {pos} != {total}"
    return med


def main() -> int:
    sync_generated_sources()
    missing: list[str] = []
    pals: list[list[int]] = []
    rles: list[bytes] = []
    previews: list[tuple[str, Image.Image]] = []

    for enum_name, label, kind, ref in ICONS:
        if kind == "official":
            path = OFFICIAL_DIR / ref
            is_off = True
        else:
            path = GEN_DIR / f"{ref}.png"
            is_off = False
        if not path.exists():
            missing.append(f"{enum_name} ({path})")
            continue
        spr = normalize_to_sprite(path, is_off)
        pal, rle = encode_icon(spr)
        pals.append(pal)
        rles.append(rle)
        previews.append((label, decode_icon_preview(pal, rle)))

    if missing:
        print("MISSING ICONS:", len(missing))
        for m in missing:
            print("  -", m)
        return 1

    # Emit main/generated/mp_icons_data.inc
    blob = bytearray()
    offs = [0]
    for rle in rles:
        blob.extend(rle)
        offs.append(len(blob))

    lines: list[str] = [
        "/* AUTO-GENERATED by tools/gen_icons.py — DO NOT EDIT BY HAND. */",
        f"#define MP_ICON_SPR_W {SPR_W}",
        f"#define MP_ICON_SPR_H {SPR_H}",
        "",
        f"static const uint16_t k_mp_icon_pal[{len(ICONS)}][16] = {{",
    ]
    for (enum_name, _, _, _), pal in zip(ICONS, pals):
        hexes = ", ".join(f"0x{c:04X}u" for c in pal)
        lines.append(f"    /* {enum_name} */ {{ {hexes} }},")
    lines.append("};")
    lines.append("")
    lines.append(f"static const uint32_t k_mp_icon_off[{len(offs)}] = {{")
    for i in range(0, len(offs), 12):
        chunk = ", ".join(f"{v}u" for v in offs[i : i + 12])
        lines.append(f"    {chunk},")
    lines.append("};")
    lines.append("")
    lines.append(f"static const uint8_t k_mp_icon_rle[{len(blob)}] = {{")
    for i in range(0, len(blob), 16):
        chunk = ", ".join(f"0x{b:02X}u" for b in blob[i : i + 16])
        lines.append(f"    {chunk},")
    lines.append("};")
    lines.append("")

    OUT_INC.write_text("\n".join(lines), encoding="utf-8")

    # Emit 6x6 WYSIWYG 118x118 medallion contact sheet
    cols, rows = 6, 6
    pad, lbl_h = 18, 24
    W = cols * DISC_D + (cols + 1) * pad
    H = rows * (DISC_D + lbl_h) + (rows + 1) * pad
    sheet = Image.new("RGB", (W, H), (0, 0, 0))
    sdraw = ImageDraw.Draw(sheet)
    for idx, (label, med) in enumerate(previews):
        r, c = divmod(idx, cols)
        x = pad + c * (DISC_D + pad)
        y = pad + r * (DISC_D + lbl_h + pad)
        sheet.paste(med, (x, y))
        sdraw.text((x + 8, y + DISC_D + 5), label, fill=(235, 238, 244))
    OUT_SHEET.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(OUT_SHEET)

    total_bytes = len(blob) + len(ICONS) * 32 + len(offs) * 4
    print(f"BAKED 36/36 ICONS -> {OUT_INC} ({total_bytes} B / {total_bytes/1024.0:.1f} KiB)")
    print(f"CONTACT SHEET -> {OUT_SHEET}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
