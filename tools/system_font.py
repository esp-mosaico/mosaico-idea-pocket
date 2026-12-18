# SPDX-License-Identifier: Apache-2.0
"""Read shared glyph coverage from the framework's system font bundle or SFNT OTF."""
import json
import os
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GSPB_PATH = Path(os.environ.get(
    "MOSAICO_SYSTEM_FONT",
    ROOT / "build_esp32s31/esp-idf/mosaico_core/gsp_system/mosaico_system_fonts.gspb",
))


def _find_framework_root() -> Path | None:
    for cand in (
        Path(os.environ["MOSAICO_IDEA_SDK_ROOT"]) if os.environ.get("MOSAICO_IDEA_SDK_ROOT") else None,
        ROOT / "third_party/mosaico-idea-sdk",
        ROOT.parents[2] / "vibe_coding/mosaico-idea-sdk" if len(ROOT.parents) > 2 else None,
    ):
        if cand and (cand / "components/mosaico_fonts").is_dir():
            return cand
    return None


def load_gfb1_codepoints(path: Path = GSPB_PATH) -> set[int]:
    cps = set(range(0x20, 0x20 + 95))
    if path.is_file():
        raw = path.read_bytes()
        if raw[:4] in (b"OTTO", b"\x00\x01\x00\x00", b"true"):
            from fontTools import ttLib
            cps.update(ttLib.TTFont(str(path)).getBestCmap().keys())
            return cps
        idx = raw.find(b"GFB1")
        if idx >= 0:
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
    fw = _find_framework_root()
    if fw:
        otf = fw / "components/mosaico_fonts/assets/mosaico_conversation_subset.otf"
        if otf.is_file():
            try:
                from fontTools import ttLib
                cps.update(ttLib.TTFont(str(otf)).getBestCmap().keys())
                return cps
            except Exception:
                pass
        cp_json = fw / "components/mosaico_fonts/source/conversation-codepoints.json"
        if cp_json.is_file():
            cps.update(json.loads(cp_json.read_text(encoding="utf-8")))
    return cps
