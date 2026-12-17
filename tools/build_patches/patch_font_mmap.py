#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Build-private patch exposing the already-mmap'd `font` partition pointer.

Zero extra Flash MMU pages, zero SRAM copies: Mosaico Pocket's mp_font.c
shares the exact same `font` partition GSPB/GFB1 mapping created once by
mosaico_gsp_conversation_font_catalog() so Vision AI / XiaoZhi Chinese text
has full 6,651-character GB2312 CJK coverage with zero '?' fallback glyphs.
"""
import argparse
from pathlib import Path


def patch_font_mmap(text: str) -> str:
    anchor_static = "static esp_partition_mmap_handle_t s_mmap;"
    if text.count(anchor_static) != 1:
        raise ValueError("mosaico_gsp_conversation_font.c s_mmap anchor changed")
    text = text.replace(
        anchor_static,
        anchor_static + "\nstatic const void *s_mapped_ptr;\nstatic size_t s_mapped_size;",
        1,
    )

    anchor_ret = (
        '    ESP_LOGI(TAG, "conversation font catalog mapped from \'font\': %" PRIu32 " bytes, not copied",\n'
        "             partition->size);\n"
        "    return s_catalog;\n"
        "}"
    )
    if text.count(anchor_ret) != 1:
        raise ValueError("mosaico_gsp_conversation_font.c return anchor changed")
    replacement = (
        "    s_mapped_ptr = mapped;\n"
        "    s_mapped_size = (size_t)partition->size;\n"
        + anchor_ret
        + "\n\n"
        "const void *mosaico_pocket_get_font_partition_mmap(size_t *out_size)\n"
        "{\n"
        "    if (s_mapped_ptr == NULL) {\n"
        "        (void)mosaico_gsp_conversation_font_catalog();\n"
        "    }\n"
        "    if (out_size != NULL) {\n"
        "        *out_size = s_mapped_size;\n"
        "    }\n"
        "    return s_mapped_ptr;\n"
        "}\n"
    )
    return text.replace(anchor_ret, replacement, 1)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    result = patch_font_mmap(args.source.read_text(encoding="utf-8"))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    if not args.output.exists() or args.output.read_text(encoding="utf-8") != result:
        args.output.write_text(result, encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
