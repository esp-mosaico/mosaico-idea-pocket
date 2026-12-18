#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Repack an MPFP v1 fortune_pack.bin into aggressive MPFZ (zlib meta + slim JPEGs).

- Keeps the 3 realistic props (CYLINDER, JIAOBEI_FLAT, JIAOBEI_CONVEX) verbatim.
- Resizes the 78 RWS Tarot fronts (12..89) to 136x224 baseline SOF0 4:2:0 q60 optimize.
- Strips the 45 geometric/engraved images (1,2,3,6..11, 90..125) to offset=0, size=0
  (preserving logical width/height) so app_fortune.c synthesizes them procedurally.
- Compresses the MPFP v1 metadata/tables/strings/glyphs/extra_cjk prefix with zlib-9.
"""

from __future__ import annotations

import argparse
import io
import struct
import zlib
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

HEADER_FMT = "<I12H14I"
HEADER_SIZE = 84
KEEP_RAW_IDS = {0, 4, 5}
TAROT_IDS = set(range(12, 90))
PROC_IDS = {1, 2, 3, 6, 7, 8, 9, 10, 11} | set(range(90, 126))


def align4(buf: bytearray) -> None:
    rem = len(buf) & 3
    if rem:
        buf.extend(b"\x00" * (4 - rem))


def reencode_tarot(jpg: bytes, w: int, h: int, quality: int) -> bytes:
    with Image.open(io.BytesIO(jpg)) as im:
        rgb = im.convert("RGB").resize((w, h), Image.Resampling.LANCZOS)
    buf = io.BytesIO()
    rgb.save(buf, format="JPEG", quality=quality, subsampling=2, progressive=False, optimize=True)
    out = buf.getvalue()
    if b"\xff\xc0" not in out or b"\xff\xc2" in out:
        raise ValueError("tarot JPEG is not baseline SOF0")
    return out


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("input", type=Path, help="source MPFP v1 fortune_pack.bin")
    parser.add_argument("output", type=Path, help="destination MPFZ fortune_pack.bin")
    parser.add_argument("--tarot-w", type=int, default=136)
    parser.add_argument("--tarot-h", type=int, default=224)
    parser.add_argument("--tarot-q", type=int, default=60)
    parser.add_argument("--extra-cjk-font", type=Path, default=None,
                        help="Optional font (.otf/.ttf/.ttc) to re-bake Fortune extra_cjk A8 glyphs")
    parser.add_argument("--extra-cjk-index", type=int, default=0,
                        help="Face index inside --extra-cjk-font when using a .ttc collection")
    args = parser.parse_args()

    raw = args.input.read_bytes()
    hdr = list(struct.unpack_from(HEADER_FMT, raw, 0))
    magic, ver, img_cnt = hdr[0], hdr[1], hdr[2]
    extra_cjk_cnt = hdr[4]
    images_off = hdr[13]
    extra_cjk_off = hdr[15]
    total_orig = hdr[26]
    if magic != 0x5046504D or ver != 1 or total_orig != len(raw):
        raise SystemExit(f"{args.input}: expected MPFP v1 pack")

    entries = [list(struct.unpack_from("<IIHH", raw, images_off + i * 12)) for i in range(img_cnt)]
    nonzero_offs = [e[0] for e in entries if e[1] > 0]
    first_img_off = min(nonzero_offs)
    meta = bytearray(raw[:first_img_off])
    if args.extra_cjk_font is not None and extra_cjk_cnt > 0:
        ec_recs = [list(struct.unpack_from("<IIBBbbBBH", meta, extra_cjk_off + i * 16))
                   for i in range(extra_cjk_cnt)]
        pix_offs = [r[1] for r in ec_recs if r[2] > 0 and r[3] > 0]
        if pix_offs:
            del meta[min(pix_offs):]
        ec_font = ImageFont.truetype(str(args.extra_cjk_font), 32, index=args.extra_cjk_index)
        ec_ascent, _ = ec_font.getmetrics()
        for i, rec in enumerate(ec_recs):
            cp = rec[0]
            ch = chr(cp)
            canvas = Image.new("L", (48, 48), 0)
            ImageDraw.Draw(canvas).text((8, 8), ch, font=ec_font, fill=255)
            bbox = canvas.getbbox()
            adv = max(8, min(40, int(round(ec_font.getlength(ch)))))
            if not bbox:
                struct.pack_into("<IIBBbbBBH", meta, extra_cjk_off + i * 16,
                                 cp, len(meta), 0, 0, 0, 0, adv, 32, 0)
                continue
            x0, y0, x1, y1 = bbox
            crop = canvas.crop((x0, y0, x1, y1))
            w, h = crop.size
            bx = max(-127, min(127, x0 - 8))
            top = max(-127, min(127, ec_ascent - (y0 - 8)))
            poff = len(meta)
            meta.extend(crop.tobytes())
            struct.pack_into("<IIBBbbBBH", meta, extra_cjk_off + i * 16,
                             cp, poff, w, h, bx, top, adv, 32, 0)
    align4(meta)
    meta_raw_size = len(meta)
    struct.pack_into("<I", meta, HEADER_SIZE - 4, meta_raw_size)

    new_blobs: list[bytes] = []
    new_dims: list[tuple[int, int]] = []
    kept_bytes = 0
    tarot_bytes = 0
    stripped_orig = 0
    for idx, (off, size, w, h) in enumerate(entries):
        if idx in KEEP_RAW_IDS:
            blob = raw[off : off + size]
            new_blobs.append(blob)
            new_dims.append((w, h))
            kept_bytes += len(blob)
        elif idx in TAROT_IDS:
            blob = reencode_tarot(raw[off : off + size], args.tarot_w, args.tarot_h, args.tarot_q)
            new_blobs.append(blob)
            new_dims.append((args.tarot_w, args.tarot_h))
            tarot_bytes += len(blob)
        elif idx in PROC_IDS:
            new_blobs.append(b"")
            new_dims.append((w, h))
            stripped_orig += size
        else:
            blob = raw[off : off + size]
            new_blobs.append(blob)
            new_dims.append((w, h))
            kept_bytes += len(blob)

    # First pass with placeholder image offsets to know final compressed meta length
    # Wait: changing image offsets slightly changes meta_comp; converge in <=5 iterations.
    meta_comp = b""
    meta_adler = 0
    blob_start_guess = 20 + len(zlib.compress(bytes(meta), 9))
    blob_start_guess = (blob_start_guess + 3) & ~3
    for _ in range(16):
        trial = bytearray(meta)
        cur = blob_start_guess
        for idx, (blob, (w, h)) in enumerate(zip(new_blobs, new_dims)):
            if blob:
                cur = (cur + 3) & ~3
                struct.pack_into("<IIHH", trial, images_off + idx * 12, cur, len(blob), w, h)
                cur += len(blob)
            else:
                struct.pack_into("<IIHH", trial, images_off + idx * 12, 0, 0, w, h)
        trial_bytes = bytes(trial)
        comp = zlib.compress(trial_bytes, 9)
        needed_start = (20 + len(comp) + 3) & ~3
        if needed_start <= blob_start_guess:
            meta_comp = comp
            meta_adler = zlib.adler32(trial_bytes) & 0xFFFFFFFF
            break
        blob_start_guess = needed_start
    else:
        raise RuntimeError("failed to converge MPFZ header offset")

    # Wait: record exact meta_comp size and pad between meta_comp and blob_start_guess
    # so reader reads MPFZ header [0..20), comp [20..20+meta_comp), JPEGs at absolute offsets.
    out = bytearray(struct.pack("<4sIIII", b"MPFZ", meta_raw_size, len(meta_comp), meta_adler, 0))
    out.extend(meta_comp)
    if len(out) > blob_start_guess:
        raise RuntimeError("MPFZ overlap")
    out.extend(b"\x00" * (blob_start_guess - len(out)))
    for blob in new_blobs:
        if blob:
            align4(out)
            out.extend(blob)
    align4(out)
    struct.pack_into("<I", out, 16, len(out))

    # Round-trip verify every kept image offset
    check_meta = zlib.decompress(bytes(out[20 : 20 + len(meta_comp)]))
    assert len(check_meta) == meta_raw_size
    assert (zlib.adler32(check_meta) & 0xFFFFFFFF) == meta_adler
    for idx, blob in enumerate(new_blobs):
        off, size, _w, _h = struct.unpack_from("<IIHH", check_meta, images_off + idx * 12)
        if blob:
            assert bytes(out[off : off + size]) == blob, f"mismatch at image {idx}"
        else:
            assert off == 0 and size == 0

    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(out)
    print(
        f"MPFZ: {args.input} {len(raw):,} -> {len(out):,} B "
        f"(saved {len(raw) - len(out):,} B; meta {meta_raw_size:,} -> {len(meta_comp):,} B, "
        f"3 props {kept_bytes:,} B, 78 tarots {tarot_bytes:,} B, stripped {stripped_orig:,} B)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
