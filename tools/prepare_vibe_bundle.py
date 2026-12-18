#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Prepare a verified Pocket system update bundle with an explicit minimum recovery version."""
import argparse
import hashlib
import json
import re
import struct
from pathlib import Path
from tempfile import NamedTemporaryFile
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build_esp32s31"
APP = "mosaico_mosaico_pocket"
DEFAULT_MIN_RECOVERY = "0.3.0"
FLASH_SIZE = 0x1000000
PARTITION_TABLE_OFFSET = 0x8000
PARTITION_TABLE_REGION = 0x1000
_ENTRY = struct.Struct("<HBBII16sI")
_TYPES = {"app": 0x00, "data": 0x01}
_SUBTYPES = {
    (0x00, "factory"): 0x00, (0x00, "ota_0"): 0x10, (0x00, "test"): 0x20,
    (0x01, "ota"): 0x00, (0x01, "phy"): 0x01, (0x01, "nvs"): 0x02,
    (0x01, "coredump"): 0x03, (0x01, "spiffs"): 0x82,
}
# Immutable Recovery prefix (0x9000..0x200000) plus NVS (0x200000..0x210000).
_FIXED_PREFIX = (
    ("otadata", 0x01, 0x00, 0x9000, 0x2000),
    ("phy_init", 0x01, 0x01, 0xB000, 0x1000),
    ("sysmeta", 0x01, 0x02, 0xC000, 0x14000),
    ("vibe_mode", 0x00, 0x20, 0x20000, 0x1C0000),
    ("coredump", 0x01, 0x03, 0x1E0000, 0x20000),
    ("nvs", 0x01, 0x02, 0x200000, 0x10000),
)
_COMPONENT_PARTITIONS = {
    "ota_0.bin": "main_app",
    "model.bin": "model",
    "font.bin": "font",
    "product_assets.bin": "product_assets",
}


def _load_csv_layout(csv_path: Path) -> list[tuple[str, int, int, int, int]]:
    rows: list[tuple[str, int, int, int, int]] = []
    for raw in csv_path.read_text(encoding="utf-8").splitlines():
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        fields = [f.strip() for f in line.split(",")]
        if len(fields) < 5 or (len(fields) >= 6 and fields[5]):
            raise ValueError(f"Invalid partition row in {csv_path}: {raw!r}")
        name, ptype_s, sub_s, off_s, sz_s = fields[:5]
        ptype = _TYPES[ptype_s.lower()]
        sub = _SUBTYPES.get((ptype, sub_s.lower()))
        if sub is None:
            sub = int(sub_s, 0)
        rows.append((name, ptype, sub, int(off_s, 0), int(sz_s, 0)))
    if tuple(rows[: len(_FIXED_PREFIX)]) != _FIXED_PREFIX:
        raise ValueError(f"{csv_path} does not preserve the Recovery + NVS prefix")
    cursor = 0x210000
    for name, ptype, _sub, off, sz in rows[len(_FIXED_PREFIX) :]:
        align = 0x10000 if ptype == 0x00 else 0x1000
        if sz <= 0 or off < cursor or off % align or sz % align or off + sz > FLASH_SIZE:
            raise ValueError(f"Invalid partition bounds for {name}: offset={off:#x} size={sz:#x}")
        cursor = off + sz
    return rows


def _parse_binary_layout(data: bytes) -> list[tuple[str, int, int, int, int]]:
    rows: list[tuple[str, int, int, int, int]] = []
    digest_src = bytearray()
    for pos in range(0, len(data), _ENTRY.size):
        chunk = data[pos : pos + _ENTRY.size]
        if len(chunk) < _ENTRY.size:
            break
        magic = int.from_bytes(chunk[:2], "little")
        if magic == 0xFFFF:
            break
        if magic == 0xEBEB:
            if chunk[16:] != hashlib.md5(digest_src).digest():
                raise ValueError("partition-table.bin MD5 checksum mismatch")
            continue
        if magic != 0x50AA:
            raise ValueError(f"Unexpected partition entry magic {magic:#x} at {pos:#x}")
        digest_src.extend(chunk)
        _, ptype, sub, off, sz, raw_name, flags = _ENTRY.unpack(chunk)
        if flags:
            raise ValueError(f"Non-zero flags {flags:#x} in partition-table.bin")
        rows.append((raw_name.split(b"\0", 1)[0].decode("utf-8"), ptype, sub, off, sz))
    return rows


def _expected_layout(build_dir: Path) -> tuple[str, dict[str, tuple[int, int]]]:
    csv_rows = _load_csv_layout(ROOT / "partitions.csv")
    bin_path = build_dir / "partition_table/partition-table.bin"
    raw_table = bin_path.read_bytes()
    if not raw_table or len(raw_table) > PARTITION_TABLE_REGION:
        raise ValueError(f"Invalid partition-table.bin size: {len(raw_table)}")
    if _parse_binary_layout(raw_table) != csv_rows:
        raise ValueError("partition-table.bin does not match partitions.csv")
    padded = raw_table.ljust(PARTITION_TABLE_REGION, b"\xff")
    layout_sha = hashlib.sha256(padded).hexdigest()
    by_name = {name: (off, sz) for name, _pt, _sub, off, sz in csv_rows}
    if by_name.get("main_app", (0, 0))[0] != 0x210000:
        raise ValueError("main_app must start at 0x210000")
    specs: dict[str, tuple[int, int]] = {"partition-table.bin": (PARTITION_TABLE_OFFSET, PARTITION_TABLE_REGION)}
    for comp_file, part_name in _COMPONENT_PARTITIONS.items():
        if part_name not in by_name:
            raise ValueError(f"partitions.csv is missing {part_name}")
        specs[comp_file] = by_name[part_name]
    return layout_sha, specs


def verify(bundle: ZipFile, version: str, build_dir: Path = BUILD) -> dict:
    layout_sha, specs = _expected_layout(build_dir)
    manifest = json.loads(bundle.read("manifest.json"))
    if manifest.get("schema") != "esp-iris-system-update/0.2":
        raise ValueError(f"Unexpected schema: got {manifest.get('schema')!r}, expected 'esp-iris-system-update/0.2'")
    if manifest.get("release") != version:
        raise ValueError(f"Unexpected release: got {manifest.get('release')!r}, expected {version!r}")
    if manifest.get("target_layout_sha256") != layout_sha:
        raise ValueError(f"Unexpected target_layout_sha256: got {manifest.get('target_layout_sha256')!r}, expected {layout_sha!r}")
    if manifest.get("target") != {"chip_id": 32, "flash_size": FLASH_SIZE}:
        raise ValueError(f"Unexpected target: got {manifest.get('target')!r}")
    components = manifest["components"]
    if (sorted(bundle.namelist()) != sorted([*specs, "manifest.json"])
            or sorted(c["file"] for c in components) != sorted(specs)):
        raise ValueError(f"Unexpected system update contents: {sorted(bundle.namelist())}")
    for component in components:
        name = component["file"]
        data = bundle.read(name)
        digest = hashlib.sha256(data).hexdigest()
        expected_offset, capacity = specs[name]
        if (component["target_offset"] != expected_offset or len(data) != component["size"]
                or len(data) > capacity or digest != component["sha256"]
                or (name == "partition-table.bin" and digest != layout_sha)):
            raise ValueError(f"Invalid component {name}: offset={component['target_offset']:#x} size={len(data)} cap={capacity} sha256={digest}")
    if bundle.read("ota_0.bin") != (build_dir / f"{APP}.bin").read_bytes():
        raise ValueError(f"Bundle ota_0.bin does not match {build_dir / f'{APP}.bin'}")
    return manifest


def prepare(output_dir: Path, min_recovery: str = DEFAULT_MIN_RECOVERY, filename: str | None = None,
            build_dir: Path = BUILD) -> Path:
    if not re.fullmatch(r"\d+\.\d+\.\d+", min_recovery):
        raise ValueError(f"Invalid minimum recovery version: {min_recovery}")
    version = json.loads((ROOT / "product.json").read_text())["product"]["version"]
    if filename:
        output_name = Path(filename).name
        if not output_name or output_name in (".", ".."):
            raise ValueError(f"Invalid output filename: {filename!r}")
    elif min_recovery == "0.3.0":
        output_name = f"{APP}-v{version}-vibe-compat.irisfw"
    else:
        output_name = f"{APP}-v{version}-recovery-{min_recovery}.irisfw"
    output_dir.mkdir(parents=True, exist_ok=True)
    output = output_dir / output_name
    with ZipFile(build_dir / f"{APP}-system-update.irisfw") as source:
        manifest = verify(source, version, build_dir)
        src_min = manifest.get("minimum_recovery_version")
        if src_min not in ("0.3.0", "0.4.1", min_recovery):
            raise ValueError(f"Unexpected source minimum_recovery_version {src_min!r}; review compatibility before repackaging")
        manifest["minimum_recovery_version"] = min_recovery
        with NamedTemporaryFile(dir=output_dir, delete=False) as temp:
            path = Path(temp.name)
        try:
            with ZipFile(path, "w") as target:
                for entry in source.infolist():
                    data = source.read(entry)
                    if entry.filename == "manifest.json":
                        data = (json.dumps(manifest, sort_keys=True, indent=2) + "\n").encode()
                    target.writestr(entry, data)
            with ZipFile(path) as target:
                if verify(target, version, build_dir) != manifest:
                    raise ValueError("Manifest mismatch after packaging")
            path.replace(output)
        finally:
            path.unlink(missing_ok=True)
    return output


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--min-recovery", default=DEFAULT_MIN_RECOVERY,
                        help=f"minimum_recovery_version written to manifest.json (default: {DEFAULT_MIN_RECOVERY})")
    parser.add_argument("--build-dir", type=Path, default=BUILD)
    parser.add_argument("--output-dir", type=Path, default=None)
    parser.add_argument("--filename", default=None)
    args = parser.parse_args()
    out_dir = args.output_dir or args.build_dir
    output = prepare(out_dir, min_recovery=args.min_recovery, filename=args.filename, build_dir=args.build_dir)
    print(hashlib.sha256(output.read_bytes()).hexdigest(), output)


if __name__ == "__main__":
    main()
