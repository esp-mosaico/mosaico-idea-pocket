#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Measure encoded MCP pages in build-private SDK sources."""
import argparse
import hashlib
from pathlib import Path

MCP_ENGINE_SHA256S = {
    'cef99ac57aaae0650f24e366292bf01a2cbce30c989970463b02c35dea878619',
    'f127349dba6f65948f062b3213c2dcbc768d7e0ef29de6f358cb48f529e910de',
    '17a2d81be842fa3922d6f74c75ddd39cf2885acd5a42b179c2658d3c1de8b485',
}


def replace_once(text: str, before: str, after: str, label: str) -> str:
    count = text.count(before)
    if count != 1:
        raise ValueError(f'MCP patch anchor mismatch for {label} (matches={count})')
    return text.replace(before, after, 1)


def patch_mcp_engine(source: bytes) -> str:
    digest = hashlib.sha256(source).hexdigest()
    if digest not in MCP_ENGINE_SHA256S:
        raise ValueError(f'esp_mcp_engine.c changed (sha256={digest})')
    text = source.decode()
    # Measure each fully encoded page, including framework tools and the envelope.
    if digest == 'cef99ac57aaae0650f24e366292bf01a2cbce30c989970463b02c35dea878619':
        anchor = '    cJSON_Delete(tools);\n    if (payload_str) {\n        ret = esp_mcp_xiaozhi_send_enveloped'
        text = replace_once(text, anchor, (
            '    if (payload_str) {\n'
            '        extern void mosaico_pocket_report_mcp_page(unsigned, int, int);\n'
            '        mosaico_pocket_report_mcp_page((unsigned)(strlen(payload_str) + envelope_size),\n'
            '                 cJSON_GetArraySize(tools_array), cJSON_HasObjectItem(tools, "nextCursor"));\n'
            '    }\n' + anchor
        ), 'tools_list_metrics')
    return text


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    try:
        result = patch_mcp_engine(args.source.read_bytes())
    except ValueError as error:
        parser.error(str(error))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    if not args.output.exists() or args.output.read_text() != result:
        args.output.write_text(result)


if __name__ == '__main__':
    main()
