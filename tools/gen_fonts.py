#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Bake 4-bit anti-aliased C font tables using official mosaico-ui Latin fonts
(Archivo Extended + Inter) merged with high-clarity CJK glyphs.

Scans all C/H sources in main/ plus a comprehensive baseline vocabulary for all
38 Mosaico Pocket apps (lunar calendar, 24 solar terms, OCTAVE music symbols,
UI labels, XiaoZhi status, camera/sentry/color/IR/sensors, and games).
"""
from __future__ import annotations

import argparse
import os
import re
import tempfile
from pathlib import Path
from typing import TYPE_CHECKING

if TYPE_CHECKING:
    from PIL import ImageFont

ROOT = Path(__file__).resolve().parent.parent
MAIN_DIR = ROOT / "main"
OUT_H = MAIN_DIR / "generated" / "mp_fonts_data.h"
OUT_C = MAIN_DIR / "generated" / "mp_fonts_data.c"

DEFAULT_LATIN_FONTS_DIR = Path(
    os.environ.get("MOSAICO_UI_FONTS", str(ROOT / "third_party" / "mosaico-ui-fonts"))
)
ARCHIVO_WOFF2_NAME = "Archivo-Extended-Variable-latin.woff2"
INTER_WOFF2_NAME = "Inter-Variable-latin.woff2"

DEFAULT_CJK_CANDIDATES = [
    Path.home() / "Library/Fonts/NotoSansCJK.ttc",
]

ASCII_PRINTABLE = "".join(chr(c) for c in range(32, 127))
SYMBOLS = "°·—…℃¥$€£♯♭♮○×█♪♫★☆◀▶▲▼←→↑↓✓✕±µΩΔ∞≤≥≠÷！？，。、：；（）【】「」•"

BASE_CJK = (
    # Core OS / Launcher / Settings / Control Center / Lunar Calendar / Essentials
    "主屏首页应用设置控制中心亮度音量静音震动翻转手电免打扰省电常显待机休眠唤醒"
    "时间日期闹钟秒表计时器世界时钟表盘经典橙色极简语言中文英文数据清除重置关于体检诊断"
    "电池电量充电剩余小时循环温度电压电流功耗内存状态正常异常通过未插左槽右槽扩展模块"
    "返回取消确认完成保存删除编辑添加开始暂停继续停止重来退出跳过离线在线配网连接成功失败"
    "小智语音对话聆听思考说话唤醒长按单击双击上滑下滑左滑右滑已暂停提醒时间到任意键关闭"
    # Lunar calendar 1901-2099: stems, branches, zodiac, months, days, 24 solar terms, festivals
    "甲乙丙丁戊己庚辛壬癸子丑寅卯辰巳午未申酉戌亥"
    "鼠牛虎兔龙蛇马羊猴鸡狗猪"
    "正二三四五六七八九十冬腊初廿卅闰大小月日年周星期一"
    "小寒大寒立春雨水惊蛰春分清明谷雨立夏小满芒种夏至小暑大暑立秋处暑白露秋分寒露霜降立冬小雪大雪冬至"
    "元旦春节元宵端午七夕中秋重阳国庆除夕劳动儿童"
    # Cities & Common
    "北京上海深圳东京伦敦纽约巴黎悉尼新加坡首尔香港台北"
    "红橙黄绿青蓝紫粉白灰黑棕金银点击滑动拖动摇一摇按住松开扣屏"
    # Preserve standalone coverage previously supplied by desk app strings.
    "几前名当才报收能集"
)

_RE_BLOCK_COMMENT = re.compile(r"/\*.*?\*/", re.DOTALL)
_RE_LINE_COMMENT = re.compile(r"//[^\n]*")
_RE_C_STRING = re.compile(r'"(?:\\.|[^"\\])*"')


def scan_source_chars() -> str:
    chars = set(ASCII_PRINTABLE + SYMBOLS + BASE_CJK)
    scan_dirs = [MAIN_DIR, ROOT / "sim"]
    files = []
    for d in scan_dirs:
        if d.exists():
            files.extend(d.rglob("*.c"))
            files.extend(d.rglob("*.h"))
    for path in files:
        if MAIN_DIR / "generated" in path.parents:
            continue
        text = path.read_text(encoding="utf-8", errors="ignore")
        # Strip C comments so comment-only prose never bloats embedded Flash fonts,
        # while keeping 100% of runtime string literals across all 38 apps.
        stripped = _RE_LINE_COMMENT.sub("", _RE_BLOCK_COMMENT.sub("", text))
        for m in _RE_C_STRING.finditer(stripped):
            for ch in m.group(0):
                if ord(ch) >= 0x80:
                    chars.add(ch)
    return "".join(sorted(chars))


def instantiate_woff2(woff2_path: Path, axes: dict[str, float], out_ttf: Path) -> Path:
    from fontTools import ttLib
    from fontTools.varLib import instancer

    font = ttLib.TTFont(str(woff2_path))
    if "fvar" in font:
        avail = {a.axisTag for a in font["fvar"].axes}
        filtered = {k: v for k, v in axes.items() if k in avail}
        if filtered:
            font = instancer.instantiateVariableFont(font, filtered, inplace=True)
    font.flavor = None
    font.save(str(out_ttf))
    return out_ttf


def resolve_cjk_indices(cjk_path: Path, reg_idx: int = 17, bold_idx: int = 37) -> tuple[int, int]:
    if cjk_path.suffix.lower() != ".ttc":
        return 0, 0
    try:
        from fontTools import ttLib

        collection = ttLib.TTCollection(str(cjk_path))
        count = len(collection.fonts)
        if reg_idx < count and bold_idx < count:
            return reg_idx, bold_idx
        return 0, min(1, max(0, count - 1))
    except Exception:
        return 0, 0


def pick_cjk_font(cli_cjk_font: str | None = None) -> tuple[Path, int, int]:
    candidates: list[Path] = []
    if cli_cjk_font:
        candidates.append(Path(cli_cjk_font).expanduser())
    env_cjk = os.environ.get("MOSAICO_CJK_FONT", "").strip()
    if env_cjk:
        candidates.append(Path(env_cjk).expanduser())
    candidates.extend(DEFAULT_CJK_CANDIDATES)
    for path in candidates:
        if path.is_file():
            reg_idx, bold_idx = resolve_cjk_indices(path)
            return path, reg_idx, bold_idx
    raise SystemExit("Missing SIL OFL 1.1 NotoSansCJK font; pass MOSAICO_CJK_FONT=/path/to/NotoSansCJK.ttc")


def rasterize_glyph(font_lat: ImageFont.FreeTypeFont, font_cjk: ImageFont.FreeTypeFont,
                    cp: int, size: int, ascent: int) -> tuple[int, int, int, int, int, bytes]:
    from PIL import Image, ImageDraw

    ch = chr(cp)
    is_latin = cp < 0x0250 or ch in "°·—…±µΩ"
    f = font_lat if is_latin else font_cjk
    bbox = f.getbbox(ch, anchor="ls")
    adv = int(round(f.getlength(ch)))
    if adv <= 0:
        adv = max(1, size // 2)
    if bbox is None:
        return 0, 0, 0, 0, adv, b""
    x0, y0, x1, y1 = bbox
    gw = max(0, x1 - x0)
    gh = max(0, y1 - y0)
    if gw == 0 or gh == 0:
        return 0, 0, 0, 0, adv, b""
    img = Image.new("L", (gw, gh), 0)
    draw = ImageDraw.Draw(img)
    draw.text((-x0, -y0), ch, fill=255, font=f, anchor="ls")
    raw = img.tobytes()
    stride = (gw + 1) // 2
    packed = bytearray(stride * gh)
    for row in range(gh):
        rbase = row * gw
        pbase = row * stride
        for col in range(gw):
            v = raw[rbase + col]
            a4 = min(15, (v + 8) >> 4)
            if col & 1:
                packed[pbase + (col >> 1)] |= a4
            else:
                packed[pbase + (col >> 1)] = a4 << 4
    xoff = max(-128, min(127, x0))
    yoff = max(-128, min(127, ascent + y0))
    return gw, gh, xoff, yoff, min(255, adv), bytes(packed)


def encode_rows(data: bytes, stride: int) -> bytes:
    """Lossless A4 byte runs. Each row decodes independently, including odd widths."""
    out = bytearray()
    for start in range(0, len(data), stride):
        i = start
        while i < start + stride:
            b = data[i]
            count = 1
            if b in (0, 255):
                end = min(i + 8, start + stride)
                while i + count < end and data[i + count] == b:
                    count += 1
            if count > 1:
                out.append(0x70 | (b & 8) | (count - 1))
            else:
                if b >> 4 == 7:
                    out.append(0x70)
                out.append(b)
            i += count
    return bytes(out)


def main() -> None:
    parser = argparse.ArgumentParser(description="Bake 4-bit anti-aliased C font tables for Mosaico Pocket.")
    parser.add_argument(
        "--latin-fonts",
        type=Path,
        default=DEFAULT_LATIN_FONTS_DIR,
        help="Directory containing Archivo-Extended-Variable-latin.woff2 and Inter-Variable-latin.woff2",
    )
    parser.add_argument(
        "--cjk-font",
        type=str,
        default=None,
        help="Path to SIL OFL 1.1 NotoSansCJK font (.ttc/.otf/.ttf); overrides MOSAICO_CJK_FONT",
    )
    args = parser.parse_args()

    from PIL import ImageFont

    latin_dir = args.latin_fonts.expanduser()
    archivo_woff2 = latin_dir / ARCHIVO_WOFF2_NAME
    inter_woff2 = latin_dir / INTER_WOFF2_NAME
    if not archivo_woff2.is_file() or not inter_woff2.is_file():
        raise SystemExit(
            f"Missing Latin WOFF2 fonts in {latin_dir}; set MOSAICO_UI_FONTS or pass --latin-fonts"
        )

    all_chars = scan_source_chars()
    # Defer common CJK to the mapped system font. Keep essential UI text in
    # the app for the host simulator and early boot before partition mapping.
    from system_font import GSPB_PATH, load_gfb1_codepoints
    covered = load_gfb1_codepoints()
    if len(covered) <= 95:
        raise SystemExit(f"Build the system font before regenerating glyphs: {GSPB_PATH}")
    keep = set(ASCII_PRINTABLE + SYMBOLS + BASE_CJK)
    for source in ("app_aquarium.c", "app_plant.c"):
        for token in _RE_C_STRING.findall((MAIN_DIR / "apps/desk" / source).read_text()):
            keep.update(token)
    all_chars = "".join(ch for ch in all_chars if ch in keep or ord(ch) not in covered)
    disp_digits = "".join(sorted(set(ASCII_PRINTABLE + "°·—…±µ♯♭→正反")))
    cjk_path, cjk_reg_idx, cjk_bold_idx = pick_cjk_font(args.cjk_font)

    with tempfile.TemporaryDirectory(prefix="mp-fonts-") as td:
        tmp = Path(td)
        inter_reg = instantiate_woff2(inter_woff2, {"wght": 450}, tmp / "inter_reg.ttf")
        inter_med = instantiate_woff2(inter_woff2, {"wght": 500}, tmp / "inter_med.ttf")
        arch_bold = instantiate_woff2(archivo_woff2, {"wght": 600, "wdth": 120}, tmp / "arch_bold.ttf")

        specs = [
            ("sm",      inter_reg, cjk_path, cjk_reg_idx,  18, all_chars),
            ("body",    inter_med, cjk_path, cjk_reg_idx,  24, all_chars),
            ("lg",      inter_med, cjk_path, cjk_bold_idx, 30, all_chars),
            ("disp_48", arch_bold, cjk_path, cjk_bold_idx, 48, disp_digits),
            ("disp_80", arch_bold, cjk_path, cjk_bold_idx, 80, "0123456789:.°%-+ /"),
        ]

        h_lines = [
            "// SPDX-License-Identifier: OFL-1.1",
            "/* Auto-generated by tools/gen_fonts.py — DO NOT EDIT BY HAND. */",
            "/* Generated glyph bitmaps derived from Archivo Extended, Inter, and Noto Sans CJK SC (SIL OFL 1.1; see THIRD_PARTY_LICENSES.md). */",
            "#pragma once",
            '#include "mp_font.h"',
            "",
            "extern const mp_font_face_t g_mp_fonts[MP_FONT_COUNT];",
            "",
        ]
        c_lines = [
            "// SPDX-License-Identifier: OFL-1.1",
            "/* Auto-generated by tools/gen_fonts.py — DO NOT EDIT BY HAND. */",
            "/* Generated glyph bitmaps derived from Archivo Extended, Inter, and Noto Sans CJK SC (SIL OFL 1.1; see THIRD_PARTY_LICENSES.md). */",
            '#include "mp_fonts_data.h"',
            '_Static_assert(sizeof(mp_glyph_t) == 16, "Update font size accounting");',
            "",
        ]
        face_entries = []
        total_bytes = 0
        raw_bytes = 0

        for name, lat_ttf, cjk_file, cjk_idx, size, charset in specs:
            f_lat = ImageFont.truetype(str(lat_ttf), size)
            f_cjk = ImageFont.truetype(str(cjk_file), int(round(size * 0.94)), index=cjk_idx)
            asc_l, desc_l = f_lat.getmetrics()
            ascent = max(1, asc_l)
            line_h = max(size, asc_l + desc_l)

            glyphs = []
            bitmap = bytearray()
            for ch in sorted(set(charset)):
                cp = ord(ch)
                gw, gh, xoff, yoff, adv, data = rasterize_glyph(f_lat, f_cjk, cp, size, ascent)
                off = len(bitmap)
                raw_bytes += len(data)
                # Keep the frequent small ASCII glyphs directly addressable.
                packed = encode_rows(data, (gw + 1) // 2) if data and (size >= 48 or cp >= 128) else data
                rle_size = len(packed) if len(packed) < len(data) else 0
                if gw > 255 or gh > 255 or rle_size > 65535:
                    raise ValueError(f"Glyph U+{cp:04X} exceeds the embedded format")
                bitmap.extend(packed if rle_size else data)
                glyphs.append((cp, off, gw, gh, xoff, yoff, adv, rle_size))

            total_bytes += len(bitmap) + len(glyphs) * 16
            c_lines.append(f"static const uint8_t s_bmp_{name}[{max(1, len(bitmap))}] = {{")
            for i in range(0, len(bitmap), 16):
                chunk = ", ".join(f"0x{b:02X}" for b in bitmap[i:i + 16])
                c_lines.append(f"    {chunk},")
            c_lines.append("};\n")

            c_lines.append(f"static const mp_glyph_t s_gl_{name}[{len(glyphs)}] = {{")
            for cp, off, gw, gh, xoff, yoff, adv, rle_size in glyphs:
                c_lines.append(f"    {{0x{cp:04X}u, {off}u, {gw}u, {gh}u, {xoff}, {yoff}, {adv}u, {rle_size}u}},")
            c_lines.append("};\n")

            face = f"{{{line_h}u, {ascent}u, {len(glyphs)}u, s_gl_{name}, s_bmp_{name}}}"
            face_entries.append(f"    [MP_FONT_{name.upper()}] = {face},")
            if name == "body":
                face_entries.append(f"    [MP_FONT_DISP_24] = {face},")

        c_lines.append("const mp_font_face_t g_mp_fonts[MP_FONT_COUNT] = {")
        c_lines.extend(face_entries)
        c_lines.append("};\n")

        OUT_H.write_text("\n".join(h_lines), encoding="utf-8")
        OUT_C.write_text("\n".join(c_lines), encoding="utf-8")
        print(f"Generated {OUT_C.name}: {len(all_chars)} chars, {raw_bytes} raw bitmap bytes, "
              f"{total_bytes} bytes including glyph records")


if __name__ == "__main__":
    main()
