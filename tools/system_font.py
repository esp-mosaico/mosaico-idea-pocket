# SPDX-License-Identifier: Apache-2.0
"""Read shared glyph coverage from the framework's system font bundle."""
import os
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GSPB_PATH = Path(os.environ.get(
    "MOSAICO_SYSTEM_FONT",
    ROOT / "build_esp32s31/esp-idf/mosaico_core/gsp_system/mosaico_system_fonts.gspb",
))


def load_gfb1_codepoints(path: Path = GSPB_PATH) -> set[int]:
    cps = set(range(0x20, 0x20 + 95))
    if not path.is_file():
        return cps
    raw = path.read_bytes()
    idx = raw.find(b"GFB1")
    if idx < 0:
        return cps
    base = raw[idx:]
    sec_count = struct.unpack_from("<I", base, 16)[0]
    for i in range(sec_count):
        kind, _, off, slen, _ = struct.unpack_from("<HHIII", base, 0x20 + i * 16)
        if kind == 0x0203:
            ext_start = off + 95 * 2
            ext_cnt = (slen - 95 * 2) // 6
            for k in range(ext_cnt):
                cp, _ = struct.unpack_from("<IH", base, ext_start + k * 6)
                cps.add(cp)
    return cps
