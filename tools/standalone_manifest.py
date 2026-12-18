#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Standalone host manifest generator for Mosaico Pocket.

Emits the same CMake variables and ABI v3 `mosaico_product_manifest.{h,c}`
contract files as the framework's validator so host unit tests and the PC
simulator build without an external mosaico-idea-sdk checkout.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import sys

CAP_BITS = {
    "events": 1 << 0,
    "tap": 1 << 1,
    "gesture": 1 << 2,
    "frame": 1 << 3,
    "voice": 1 << 4,
    "modal": 1 << 5,
    "scene": 1 << 6,
    "bounded_navigation": 1 << 7,
}


def c_str(value: str) -> str:
    escaped = (
        value.replace("\\", "\\\\")
        .replace('"', '\\"')
        .replace("\n", "\\n")
        .replace("\r", "\\r")
        .replace("\t", "\\t")
    )
    return f'"{escaped}"'


def cmake_quote(value: str) -> str:
    escaped = value.replace("\\", "/").replace('"', '\\"')
    return f'"{escaped}"'


def cmake_list(name: str, items: list[str]) -> str:
    if not items:
        return f"set({name})\n"
    body = "\n".join(f"    {cmake_quote(item)}" for item in items)
    return f"set({name}\n{body}\n)\n"


def resolve_rel(root: Path, rel: str, must_exist: bool = True) -> str:
    p = (root / rel).resolve()
    if must_exist and not p.exists():
        raise FileNotFoundError(f"Manifest path not found: {rel} ({p})")
    return p.as_posix()


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("manifest", help="Path to product.json")
    ap.add_argument("--emit-cmake", required=True, help="Output .cmake file path")
    args = ap.parse_args()

    manifest_path = Path(args.manifest).resolve()
    root = manifest_path.parent
    out_cmake = Path(args.emit_cmake).resolve()
    out_dir = out_cmake.parent
    out_dir.mkdir(parents=True, exist_ok=True)

    data = json.loads(manifest_path.read_text(encoding="utf-8"))
    product = data["product"]
    adapter = data["adapter"]
    build = data["build"]
    content = data["content"]
    modes = data["modes"]
    resources = data.get("resources", {})
    budgets = resources.get("budgets", {})
    estimates = resources.get("estimates", {})
    baseline = data.get("baseline", {})

    copy_path = Path(resolve_rel(root, content["copy"]))
    layout_path = Path(resolve_rel(root, content["layout"]))
    copy_data = json.loads(copy_path.read_text(encoding="utf-8"))
    layout_data = json.loads(layout_path.read_text(encoding="utf-8"))

    cap_mask = 0
    for cap in adapter.get("capabilities", []):
        if cap not in CAP_BITS:
            raise ValueError(f"Unknown capability in product.json: {cap}")
        cap_mask |= CAP_BITS[cap]

    adapter_src = resolve_rel(root, adapter["source"])
    adapter_hdr = resolve_rel(root, adapter["header"])
    adapter_inc = Path(adapter_hdr).parent.as_posix()

    common_srcs = [resolve_rel(root, p) for p in build.get("common_sources", [])]
    fw_srcs = [resolve_rel(root, p) for p in build.get("firmware_sources", [])]
    sim_srcs = [resolve_rel(root, p) for p in build.get("simulator_sources", [])]
    inc_dirs = [resolve_rel(root, p) for p in build.get("include_dirs", [])]
    priv_reqs = list(build.get("private_requires", []))

    assets = content.get("assets", [])
    asset_files: list[str] = []
    asset_sizes: list[str] = []
    for asset in assets:
        p = Path(resolve_rel(root, asset["path"]))
        asset_files.append(p.as_posix())
        asset_sizes.append(str(p.stat().st_size))

    style_rows: list[tuple[str, str, str, int, int]] = []
    for m_idx, mode in enumerate(modes):
        for s_idx, style in enumerate(mode.get("styles", [])):
            style_rows.append((
                style["id"],
                style["label"]["zh"],
                style["label"]["en"],
                m_idx,
                s_idx,
            ))

    copy_rows = sorted(copy_data.items(), key=lambda kv: kv[0])
    regions = layout_data.get("regions", [])
    screen = layout_data.get("screen", {"width": 480, "height": 480})

    hdr_path = out_dir / "mosaico_product_manifest.h"
    src_path = out_dir / "mosaico_product_manifest.c"

    hdr_text = f"""// SPDX-License-Identifier: Apache-2.0
/* Generated from product.json by tools/standalone_manifest.py; do not edit. */
#ifndef MOSAICO_PRODUCT_MANIFEST_H
#define MOSAICO_PRODUCT_MANIFEST_H

#include "mosaico_product_contract.h"

#ifdef __cplusplus
extern "C" {{
#endif

#define MOSAICO_PRODUCT_MANIFEST_MODE_COUNT {len(modes)}u
#define MOSAICO_PRODUCT_MANIFEST_STYLE_COUNT {len(style_rows)}u
#define MOSAICO_PRODUCT_MANIFEST_COPY_COUNT {len(copy_rows)}u
#define MOSAICO_PRODUCT_MANIFEST_REGION_COUNT {len(regions)}u
#define MOSAICO_PRODUCT_MANIFEST_CAPABILITIES UINT32_C(0x{cap_mask:08x})

extern const mosaico_product_contract_t mosaico_product_manifest_contract;

#ifdef __cplusplus
}}
#endif
#endif /* MOSAICO_PRODUCT_MANIFEST_H */
"""

    mode_lines = "\n".join(
        f"    {{ {c_str(m['id'])}, {c_str(m['label']['zh'])}, {c_str(m['label']['en'])}, "
        f"{len(m.get('styles', []))}u, {{ 0, 0, 0 }} }},"
        for m in modes
    )
    style_lines = "\n".join(
        f"    {{ {c_str(sid)}, {c_str(zh)}, {c_str(en)}, {m_idx}u, {s_idx}u, {{ 0, 0 }} }},"
        for sid, zh, en, m_idx, s_idx in style_rows
    )
    copy_lines = "\n".join(
        f"    {{ {c_str(cid)}, {c_str(val['zh'])}, {c_str(val['en'])} }},"
        for cid, val in copy_rows
    )
    region_lines = "\n".join(
        f"    {{ {c_str(r['id'])}, {int(r['x'])}, {int(r['y'])}, "
        f"{int(r['width'])}u, {int(r['height'])}u }},"
        for r in regions
    )

    src_text = f"""// SPDX-License-Identifier: Apache-2.0
/* Generated from product.json by tools/standalone_manifest.py; do not edit. */
#include "mosaico_product_manifest.h"

static const mosaico_product_contract_mode_t s_modes[] = {{
{mode_lines}
}};

static const mosaico_product_contract_style_t s_styles[] = {{
{style_lines}
}};

static const mosaico_product_contract_copy_t s_copy[] = {{
{copy_lines}
}};

static const mosaico_product_contract_region_t s_regions[] = {{
{region_lines}
}};

const mosaico_product_contract_t mosaico_product_manifest_contract = {{
    .abi_version = MOSAICO_PRODUCT_CONTRACT_ABI_VERSION,
    .struct_size = sizeof(mosaico_product_contract_t),
    .product_id = {c_str(product["id"])},
    .product_version = {c_str(product["version"])},
    .product_name_zh = {c_str(product["name"]["zh"])},
    .product_name_en = {c_str(product["name"]["en"])},
    .capabilities = MOSAICO_PRODUCT_MANIFEST_CAPABILITIES,
    .screen_width = {int(screen["width"])}u,
    .screen_height = {int(screen["height"])}u,
    .mode_count = MOSAICO_PRODUCT_MANIFEST_MODE_COUNT,
    .copy_count = MOSAICO_PRODUCT_MANIFEST_COPY_COUNT,
    .region_count = MOSAICO_PRODUCT_MANIFEST_REGION_COUNT,
    .style_count = MOSAICO_PRODUCT_MANIFEST_STYLE_COUNT,
    .modes = s_modes,
    .styles = s_styles,
    .copy = s_copy,
    .regions = s_regions,
}};
"""

    cmake_parts = [
        "# SPDX-License-Identifier: Apache-2.0\n",
        "# Generated from product.json by tools/standalone_manifest.py; do not edit.\n",
        f"set(MOSAICO_PRODUCT_ROOT {cmake_quote(root.as_posix())})\n",
        f"set(MOSAICO_PRODUCT_MANIFEST {cmake_quote(manifest_path.as_posix())})\n",
        f'set(MOSAICO_PRODUCT_MODE_COUNT "{len(modes)}")\n',
        f'set(MOSAICO_PRODUCT_SCAFFOLD_REVISION "{int(baseline.get("scaffold_revision", 5))}")\n',
        f"set(MOSAICO_PRODUCT_ADAPTER_SOURCE {cmake_quote(adapter_src)})\n",
        f"set(MOSAICO_PRODUCT_ADAPTER_HEADER {cmake_quote(adapter_hdr)})\n",
        f"set(MOSAICO_PRODUCT_ADAPTER_INCLUDE_DIR {cmake_quote(adapter_inc)})\n",
        f"set(MOSAICO_PRODUCT_ADAPTER_GETTER {cmake_quote(adapter['getter'])})\n",
        f"set(MOSAICO_PRODUCT_DESCRIPTOR_GETTER {cmake_quote(adapter['descriptor_getter'])})\n",
        f"set(MOSAICO_PRODUCT_BOARD_CONFIG_GETTER {cmake_quote(adapter.get('board_config_getter', ''))})\n",
        f"set(MOSAICO_PRODUCT_COPY_FILE {cmake_quote(copy_path.as_posix())})\n",
        f"set(MOSAICO_PRODUCT_LAYOUT_FILE {cmake_quote(layout_path.as_posix())})\n",
        f"set(MOSAICO_PRODUCT_CONTRACT_HEADER {cmake_quote(hdr_path.as_posix())})\n",
        f"set(MOSAICO_PRODUCT_CONTRACT_SOURCE {cmake_quote(src_path.as_posix())})\n",
        f"set(MOSAICO_PRODUCT_CONTRACT_INCLUDE_DIR {cmake_quote(out_dir.as_posix())})\n",
        f'set(MOSAICO_PRODUCT_ASSET_COUNT "{len(assets)}")\n',
        f'set(MOSAICO_PRODUCT_ASSET_TOTAL_BYTES "{sum(int(s) for s in asset_sizes)}")\n',
        f'set(MOSAICO_PRODUCT_FIRMWARE_FLASH_BUDGET_BYTES "{int(budgets.get("firmware_flash_bytes", 0))}")\n',
        f'set(MOSAICO_PRODUCT_ASSET_FLASH_BUDGET_BYTES "{int(budgets.get("asset_flash_bytes", 0))}")\n',
        f'set(MOSAICO_PRODUCT_ASSET_FLASH_ESTIMATE_BYTES "{int(estimates.get("asset_flash_bytes", 0))}")\n',
        cmake_list("MOSAICO_PRODUCT_FIRMWARE_SOURCES", fw_srcs),
        cmake_list("MOSAICO_PRODUCT_SIMULATOR_SOURCES", sim_srcs),
        cmake_list("MOSAICO_PRODUCT_COMMON_SOURCES", common_srcs),
        cmake_list("MOSAICO_PRODUCT_INCLUDE_DIRS", inc_dirs),
        cmake_list("MOSAICO_PRODUCT_PRIVATE_REQUIRES", priv_reqs),
        cmake_list("MOSAICO_PRODUCT_ASSET_FILES", asset_files),
        cmake_list("MOSAICO_PRODUCT_ASSET_SOURCE_SIZES", asset_sizes),
    ]

    for path, text in ((hdr_path, hdr_text), (src_path, src_text), (out_cmake, "".join(cmake_parts))):
        if not path.exists() or path.read_text(encoding="utf-8") != text:
            path.write_text(text, encoding="utf-8")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as exc:
        print(f"standalone_manifest.py error: {exc}", file=sys.stderr)
        raise SystemExit(1)
