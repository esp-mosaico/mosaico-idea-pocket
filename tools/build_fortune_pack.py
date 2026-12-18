#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Build assets/fortune_pack.bin ('MPFP' v1) from design/mosaico-ui Fortune sources.

Packs all canonical Direction 02 Matte Vermilion artwork (exact CSS display
dimensions, baseline JFIF 4:2:0 compatible with ESP32-S31 ROM tjpgd), all 24
Zodiac/Planet SVG glyphs (40x40 4-bit alpha masks), and 100% of the authentic
Fortune text corpora (100 Guan Di lots + verse-by-verse modern readings,
100 original answers, 78 1909 RWS Tarot cards + reflections, 36 Astrology
symbols = 1,728 combinations, and 5-mode origin/usage help) into a single
zero-copy memory-mappable binary blob for the ESP32-S31 `product_assets`
Flash partition (and Host Simulator).
"""
from __future__ import annotations

import io
import os
import json
import re
import struct
import subprocess
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

from system_font import load_gfb1_codepoints

ROOT = Path(__file__).resolve().parents[1]
UI_ROOT = Path(os.environ.get("MOSAICO_UI_ROOT", ROOT / "../../../../design/mosaico-ui")).resolve()
DATA_DIR = UI_ROOT / "apps/fortune/data"
ASSET_DIR = UI_ROOT / "src/screens/fortune/assets"
FRAMEWORK = Path(os.environ.get(
    "MOSAICO_IDEA_SDK_ROOT", ROOT / "../../../vibe_coding/mosaico-idea-sdk"
)).resolve()
FW_FONT = FRAMEWORK / "components/mosaico_fonts/source/SourceHanSansSC-Normal.otf"
OUT_PATH = ROOT / "assets/fortune_pack.bin"
RSVG = os.environ.get("RSVG_CONVERT", "rsvg-convert")

MPFP_MAGIC = 0x5046504D  # 'MPFP'
MPFP_VERSION = 1


def eval_fortune_data_with_node() -> dict:
    """Import the exact ES module data files from design/mosaico-ui via node."""
    script = r"""
import { guanDiLots } from './apps/fortune/data/guan-di-lots.js';
import { lotReadings } from './apps/fortune/data/lot-readings.js';
import { originalAnswers } from './apps/fortune/data/original-answers.js';
import { tarotDeck } from './apps/fortune/data/tarot-deck.js';
import { astroBodies, astroSigns, astroHouses } from './apps/fortune/data/astro-divination.js';
import { modeHelp } from './apps/fortune/data/mode-help.js';
import { getFortuneReading } from './apps/fortune/data/result-readings.js';

// Extract 22 major reflections & 4 suit contexts cleanly via getFortuneReading
const majorRefl = [];
for (let i = 0; i < 22; i++) {
  const r = getFortuneReading('tarot', tarotDeck[i]);
  majorRefl.push(r.sections[0].text);
}
const suitCtx = ['wands', 'cups', 'swords', 'pentacles'].map((suit) => {
  const card = tarotDeck.find((c) => c.card.startsWith(suit + '-'));
  return getFortuneReading('tarot', card).sections[0].text;
});

const lots = guanDiLots.map((lot) => {
  const rd = lotReadings[lot.number];
  return {
    number: lot.number,
    grade: lot.grade,
    story: lot.story,
    poem: lot.poem,
    title: rd.title,
    overview: rd.overview,
    translation: rd.translation,
    context: rd.context,
    reflection: rd.reflection,
  };
});

const helpOrder = ['daily', 'answer', 'tarot', 'astrolabe', 'jiaobei'];
const helps = helpOrder.map((id) => modeHelp[id]);

process.stdout.write(JSON.stringify({
  lots,
  answers: originalAnswers,
  tarots: tarotDeck,
  majorRefl,
  suitCtx,
  bodies: astroBodies,
  signs: astroSigns,
  houses: astroHouses,
  helps,
}));
"""
    cp = subprocess.run(
        ["node", "--input-type=module", "-e", script],
        cwd=str(UI_ROOT),
        capture_output=True,
        text=True,
        check=True,
    )
    return json.loads(cp.stdout)


def encode_jpeg_contain(
    src_path: Path,
    box_w: int,
    box_h: int,
    quality: int,
    bg_rgb: tuple[int, int, int],
    scale_factor: float = 1.0,
) -> tuple[int, int, bytes]:
    """Composite source image using CSS object-fit: contain (with optional scale)
    into (box_w, box_h) and encode as baseline JFIF 4:2:0 for ROM tjpgd."""
    im = Image.open(src_path)
    if im.mode in ("RGBA", "LA") or ("transparency" in im.info):
        im = im.convert("RGBA")
        canvas_src = Image.new("RGB", im.size, bg_rgb)
        canvas_src.paste(im, mask=im.split()[-1])
        im = canvas_src
    else:
        im = im.convert("RGB")

    sw, sh = im.size
    fit = min(box_w / sw, box_h / sh) * scale_factor
    nw = max(1, int(round(sw * fit)))
    nh = max(1, int(round(sh * fit)))
    resized = im.resize((nw, nh), Image.Resampling.LANCZOS)

    out = Image.new("RGB", (box_w, box_h), bg_rgb)
    ox = (box_w - nw) // 2
    oy = (box_h - nh) // 2
    out.paste(resized, (ox, oy))

    buf = io.BytesIO()
    out.save(
        buf,
        format="JPEG",
        quality=quality,
        subsampling=2,
        progressive=False,
        optimize=False,
    )
    data = buf.getvalue()
    # Verify baseline SOF0 (0xFFC0), never progressive SOF2 (0xFFC2)
    assert b"\xff\xc0" in data and b"\xff\xc2" not in data, f"Non-baseline JPEG for {src_path}"
    return box_w, box_h, data


def encode_jpeg_cover(
    src_path: Path, box_w: int, box_h: int, quality: int
) -> tuple[int, int, bytes]:
    im = Image.open(src_path).convert("RGB")
    sw, sh = im.size
    fit = max(box_w / sw, box_h / sh)
    nw = max(box_w, int(round(sw * fit)))
    nh = max(box_h, int(round(sh * fit)))
    resized = im.resize((nw, nh), Image.Resampling.LANCZOS)
    ox = (nw - box_w) // 2
    oy = (nh - box_h) // 2
    out = resized.crop((ox, oy, ox + box_w, oy + box_h))
    buf = io.BytesIO()
    out.save(buf, format="JPEG", quality=quality, subsampling=2, progressive=False, optimize=False)
    data = buf.getvalue()
    assert b"\xff\xc0" in data and b"\xff\xc2" not in data
    return box_w, box_h, data


def rasterize_svg_alpha4(svg_path: Path, size: int = 40) -> bytes:
    """Rasterize a Zodiac Fonts SVG into a crisp 40x40 4-bit packed alpha mask (800 bytes)."""
    svg_txt = svg_path.read_text(encoding="utf-8").replace("currentColor", "#FFFFFF")
    cp = subprocess.run(
        [RSVG, "-w", str(size), "-h", str(size), "-f", "png"],
        input=svg_txt.encode("utf-8"),
        capture_output=True,
        check=True,
    )
    im = Image.open(io.BytesIO(cp.stdout)).convert("RGBA")
    alpha = list(im.getchannel("A").get_flattened_data())
    assert len(alpha) == size * size
    packed = bytearray((size * size + 1) // 2)
    for i in range(0, len(alpha), 2):
        hi = (alpha[i] >> 4) & 0x0F
        lo = (alpha[i + 1] >> 4) & 0x0F if i + 1 < len(alpha) else 0
        packed[i >> 1] = (hi << 4) | lo
    return bytes(packed)


def bake_extra_cjk(all_text: str, gfb_cps: set[int]) -> list[tuple[int, int, int, int, int, int, bytes]]:
    """Bake 32px 8-bit A8 glyphs for all Fortune CJK codepoints missing from GFB1."""
    need = sorted({ord(ch) for ch in all_text if ord(ch) > 127 and ord(ch) not in gfb_cps})
    # Also ensure key UI punctuation/symbols used by Fortune are covered
    for ch in "筊籤骰·—…「」『』《》“”：；，。！？、（）":
        if ord(ch) not in gfb_cps and ord(ch) not in need:
            need.append(ord(ch))
    need = sorted(set(need))
    font = ImageFont.truetype(str(FW_FONT), 32)
    ascent, _descent = font.getmetrics()
    out_glyphs: list[tuple[int, int, int, int, int, int, bytes]] = []
    for cp in need:
        ch = chr(cp)
        canvas = Image.new("L", (48, 48), 0)
        draw = ImageDraw.Draw(canvas)
        # Render anchored at (8, 8)
        draw.text((8, 8), ch, font=font, fill=255)
        bbox = canvas.getbbox()
        adv = max(8, min(40, int(round(font.getlength(ch)))))
        if not bbox:
            out_glyphs.append((cp, 0, 0, 0, 0, adv, b""))
            continue
        x0, y0, x1, y1 = bbox
        crop = canvas.crop((x0, y0, x1, y1))
        w, h = crop.size
        bx = max(-127, min(127, x0 - 8))
        top = max(-127, min(127, ascent - (y0 - 8)))
        out_glyphs.append((cp, w, h, bx, top, adv, crop.tobytes()))
    return out_glyphs


class StringPool:
    def __init__(self) -> None:
        self._buf = bytearray(b"\x00")
        self._map: dict[str, int] = {"": 0}

    def add(self, s: str) -> int:
        if s is None:
            s = ""
        if s in self._map:
            return self._map[s]
        off = len(self._buf)
        self._map[s] = off
        self._buf.extend(s.encode("utf-8"))
        self._buf.append(0)
        return off

    def bytes(self) -> bytes:
        return bytes(self._buf)


def align4(buf: bytearray) -> None:
    while len(buf) & 3:
        buf.append(0)


def main() -> int:
    data = eval_fortune_data_with_node()
    assert len(data["lots"]) == 100
    assert len(data["answers"]) == 100
    assert len(data["tarots"]) == 78
    assert len(data["majorRefl"]) == 22
    assert len(data["suitCtx"]) == 4
    assert len(data["bodies"]) == 12
    assert len(data["signs"]) == 12
    assert len(data["houses"]) == 12
    assert len(data["helps"]) == 5

    # Exact HTML Direction 02 Matte Vermilion ground colors
    BG_CHARCOAL = (20, 19, 18)   # #141312
    BG_DARK = (9, 9, 9)          # #090909 (Answer Book)
    BG_PAPER = (239, 233, 221)   # #EFE9DD (Astrology paper card)

    images_spec: list[tuple[str, tuple[int, int, bytes]]] = []

    # 12 Core images (IDs 0..11)
    core_defs = [
        ("cylinder",     ASSET_DIR / "objects/matte-cylinder-v1.webp",      256, 376, 86, BG_CHARCOAL, 1.0, False),
        ("lot",          ASSET_DIR / "objects/matte-lot-v1.webp",           264, 396, 86, BG_CHARCOAL, 1.0, False),
        ("answer-cover", ASSET_DIR / "objects/answer-cover-v4.webp",        416, 333, 86, BG_DARK,     1.0, False),
        ("answer-page",  ASSET_DIR / "objects/answer-page-v5.webp",         416, 333, 86, BG_DARK,     1.0, False),
        ("jiaobei-flat", ASSET_DIR / "objects/matte-jiaobei-flat-v1.webp",  208, 208, 86, BG_CHARCOAL, 1.0, False),
        ("jiaobei-conv", ASSET_DIR / "objects/matte-jiaobei-convex-v1.webp",208, 208, 86, BG_CHARCOAL, 1.0, False),
        # fortune.css line 173: .fortune-tarot-back { transform: scale(1.9); }
        ("tarot-back",   ASSET_DIR / "objects/tarot-card-front-v1.png",     190, 314, 86, BG_CHARCOAL, 1.85, False),
        ("astro-bg",     ASSET_DIR / "astrology/charcoal-stock-v2.webp",    240, 240, 82, BG_CHARCOAL, 1.0, True),
        ("astro-paper",  ASSET_DIR / "astrology/paper-stock-v2.webp",       188, 296, 86, BG_PAPER,    1.0, True),
        ("astro-bk-b",   ASSET_DIR / "astrology/card-back-body-v2.webp",    138, 180, 84, BG_PAPER,    1.0, False),
        ("astro-bk-s",   ASSET_DIR / "astrology/card-back-sign-v2.webp",    138, 180, 84, BG_PAPER,    1.0, False),
        ("astro-bk-h",   ASSET_DIR / "astrology/card-back-house-v2.webp",   138, 180, 84, BG_PAPER,    1.0, False),
    ]
    core_bytes = 0
    for name, path, w, h, q, bg, sc, is_cover in core_defs:
        res = encode_jpeg_cover(path, w, h, q) if is_cover else encode_jpeg_contain(path, w, h, q, bg, sc)
        images_spec.append((name, res))
        core_bytes += len(res[2])

    # 78 RWS 1909 Public-Domain Tarot Cards (IDs 12..89, 176x292 -> crisp upscaled/exact on 190x314)
    tarot_bytes = 0
    for t in data["tarots"]:
        p = ASSET_DIR / "tarot-rws" / f"{t['card']}.webp"
        res = encode_jpeg_contain(p, 176, 292, 72, BG_CHARCOAL, 1.0)
        images_spec.append((t["card"], res))
        tarot_bytes += len(res[2])

    # 36 Illustrated Astrology Card Faces (IDs 90..125: 12 bodies + 12 signs + 12 houses)
    astro_bytes = 0
    astro_face_ids = (
        [b["id"] for b in data["bodies"]]
        + [s["id"] for s in data["signs"]]
        + [f"house-{h['id']}" for h in data["houses"]]
    )
    for fid in astro_face_ids:
        ver = 2 if fid in ("venus", "libra", "house-7") else 3
        p = ASSET_DIR / "astrology" / f"card-face-{fid}-v{ver}.webp"
        res = encode_jpeg_contain(p, 176, 168, 80, BG_PAPER, 1.0)
        images_spec.append((f"astro-{fid}", res))
        astro_bytes += len(res[2])

    assert len(images_spec) == 126

    # 24 Astrology SVG glyphs (12 bodies + 12 signs, 40x40 4-bit alpha = 800 B each)
    glyphs_raw: list[bytes] = []
    for sym in list(data["bodies"]) + list(data["signs"]):
        svg_p = ASSET_DIR / "astrology" / f"{sym['id']}.svg"
        glyphs_raw.append(rasterize_svg_alpha4(svg_p, 40))
    assert len(glyphs_raw) == 24

    # Build String Pool & Structured Tables
    sp = StringPool()

    # Lots: uint16 num, uint16 pad, 13 x uint32 string offsets (grade, story, poem[4], title, overview, trans[4], context, reflection -> 14 offsets!)
    lot_recs = bytearray()
    for lot in data["lots"]:
        lot_recs.extend(struct.pack(
            "<HH14I",
            int(lot["number"]),
            0,
            sp.add(lot["grade"]),
            sp.add(lot["story"]),
            sp.add(lot["poem"][0]),
            sp.add(lot["poem"][1]),
            sp.add(lot["poem"][2]),
            sp.add(lot["poem"][3]),
            sp.add(lot["title"]),
            sp.add(lot["overview"]),
            sp.add(lot["translation"][0]),
            sp.add(lot["translation"][1]),
            sp.add(lot["translation"][2]),
            sp.add(lot["translation"][3]),
            sp.add(lot["context"]),
            sp.add(lot["reflection"]),
        ))

    # Answers: 3 x uint32 (title, copy, meta)
    ans_recs = bytearray()
    for a in data["answers"]:
        ans_recs.extend(struct.pack("<3I", sp.add(a["title"]), sp.add(a["copy"]), sp.add(a["meta"])))

    # Tarots: uint8 suit_id (0=major,1=wands,2=cups,3=swords,4=pentacles), uint8 card_num, uint16 pad, 4 x uint32 (title, value, meta, copy)
    suit_map = {"major": 0, "wands": 1, "cups": 2, "swords": 3, "pentacles": 4}
    tarot_recs = bytearray()
    for t in data["tarots"]:
        s_str, n_str = t["card"].split("-")
        tarot_recs.extend(struct.pack(
            "<BBH4I",
            suit_map[s_str],
            int(n_str),
            0,
            sp.add(t["title"]),
            sp.add(t["value"]),
            sp.add(t["meta"]),
            sp.add(t["copy"]),
        ))

    major_refl_recs = struct.pack("<22I", *(sp.add(s) for s in data["majorRefl"]))
    suit_ctx_recs = struct.pack("<4I", *(sp.add(s) for s in data["suitCtx"]))

    # Astrology bodies (5 str), signs (5 str), houses (5 str)
    body_recs = bytearray()
    for b in data["bodies"]:
        body_recs.extend(struct.pack(
            "<5I",
            sp.add(b["name"]), sp.add(b["keyword"]), sp.add(b["action"]),
            sp.add(b["meaning"]), sp.add(b["practice"]),
        ))

    sign_recs = bytearray()
    for s in data["signs"]:
        sign_recs.extend(struct.pack(
            "<5I",
            sp.add(s["name"]), sp.add(s["element"]), sp.add(s["keyword"]),
            sp.add(s["manner"]), sp.add(s["meaning"]),
        ))

    house_recs = bytearray()
    for h in data["houses"]:
        house_recs.extend(struct.pack(
            "<5I",
            sp.add(h["name"]), sp.add(h["keyword"]), sp.add(h["topic"]),
            sp.add(h["meaning"]), sp.add(h["question"]),
        ))

    help_recs = bytearray()
    for hp in data["helps"]:
        help_recs.extend(struct.pack(
            "<5I",
            sp.add(hp["origin"]), sp.add(hp["purpose"]), sp.add(hp["how"]),
            sp.add(hp["credit"]), sp.add(hp["note"]),
        ))

    str_bytes = sp.bytes()

    # Bake supplementary 32px A8 glyphs (from SIL OFL 1.1 SourceHanSansSC) for any
    # Traditional / classical CJK chars not present in the 6,651-char GFB1 partition.
    gfb_cps = load_gfb1_codepoints()
    extra_cjk = bake_extra_cjk(str_bytes.decode("utf-8", errors="ignore"), gfb_cps)

    # Assemble binary layout
    # Header: magic(I), version(H), 11 counts/pad(11H), 14 offsets/sizes(14I) = 4 + 24 + 56 = 84 bytes
    HEADER_FMT = "<I12H14I"
    HEADER_SIZE = struct.calcsize(HEADER_FMT)
    assert HEADER_SIZE == 84

    out = bytearray(HEADER_SIZE)

    images_off = len(out)
    # Image table: (off:I, size:I, w:H, h:H) = 12 bytes each
    out.extend(b"\x00" * (len(images_spec) * 12))
    align4(out)

    glyphs_off = len(out)
    # Glyph table: (off:I, w:H, h:H) = 8 bytes each
    out.extend(b"\x00" * (len(glyphs_raw) * 8))
    align4(out)

    extra_cjk_off = len(out)
    # Extra CJK table: (cp:I, pix_off:I, w:B, h:B, bx:b, top:b, adv:B, px_size:B, pad:H) = 16 bytes each
    out.extend(b"\x00" * (len(extra_cjk) * 16))
    align4(out)

    lots_off = len(out); out.extend(lot_recs); align4(out)
    answers_off = len(out); out.extend(ans_recs); align4(out)
    tarots_off = len(out); out.extend(tarot_recs); align4(out)
    major_refl_off = len(out); out.extend(major_refl_recs); align4(out)
    suit_ctx_off = len(out); out.extend(suit_ctx_recs); align4(out)
    bodies_off = len(out); out.extend(body_recs); align4(out)
    signs_off = len(out); out.extend(sign_recs); align4(out)
    houses_off = len(out); out.extend(house_recs); align4(out)
    helps_off = len(out); out.extend(help_recs); align4(out)
    strings_off = len(out); out.extend(str_bytes); align4(out)

    # Append glyph payloads and fill glyph table
    for idx, gbytes in enumerate(glyphs_raw):
        align4(out)
        goff = len(out)
        out.extend(gbytes)
        struct.pack_into("<IHH", out, glyphs_off + idx * 8, goff, 40, 40)

    # Append extra CJK A8 bitmaps and fill extra_cjk table
    extra_cjk_bytes = 0
    for idx, (cp, w, h, bx, top, adv, pix) in enumerate(extra_cjk):
        poff = len(out)
        out.extend(pix)
        extra_cjk_bytes += len(pix)
        struct.pack_into("<IIBBbbBBH", out, extra_cjk_off + idx * 16, cp, poff, w, h, bx, top, adv, 32, 0)
    align4(out)

    # Append JPEG payloads and fill image table
    for idx, (_name, (w, h, jbytes)) in enumerate(images_spec):
        align4(out)
        joff = len(out)
        out.extend(jbytes)
        struct.pack_into("<IIHH", out, images_off + idx * 12, joff, len(jbytes), w, h)

    align4(out)
    total_size = len(out)

    struct.pack_into(
        HEADER_FMT, out, 0,
        MPFP_MAGIC, MPFP_VERSION,
        len(images_spec), len(glyphs_raw), len(extra_cjk),
        len(data["lots"]), len(data["answers"]), len(data["tarots"]),
        len(data["bodies"]), len(data["signs"]), len(data["houses"]), len(data["helps"]),
        0,
        images_off, glyphs_off, extra_cjk_off, lots_off, answers_off, tarots_off,
        major_refl_off, suit_ctx_off, bodies_off, signs_off, houses_off,
        helps_off, strings_off, total_size,
    )

    OUT_PATH.parent.mkdir(parents=True, exist_ok=True)
    OUT_PATH.write_bytes(out)

    print(f"Built {OUT_PATH}")
    print(f"  Total size      : {total_size:,} B ({total_size / 1024:.1f} KiB, {total_size / (1024*1024):.2f} MiB)")
    print(f"  12 Core JPEGs   : {core_bytes / 1024:.1f} KiB")
    print(f"  78 RWS Tarots   : {tarot_bytes / 1024:.1f} KiB")
    print(f"  36 Astro Faces  : {astro_bytes / 1024:.1f} KiB")
    print(f"  24 SVG Glyphs   : {sum(len(g) for g in glyphs_raw) / 1024:.1f} KiB")
    print(f"  {len(extra_cjk)} Extra CJK A8  : {extra_cjk_bytes / 1024:.1f} KiB")
    print(f"  UTF-8 Strings   : {len(str_bytes) / 1024:.1f} KiB")
    print("  Note: Run tools/repack_fortune_pack.py to shrink MPFP v1 -> MPFZ for the 1.50 MiB product_assets partition.")
    assert total_size < 2400000, f"Uncompressed MPFP pack unexpectedly large: {total_size}"
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
