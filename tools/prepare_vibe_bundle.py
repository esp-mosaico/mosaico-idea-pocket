#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Prepare a verified Pocket system update bundle with an explicit minimum recovery version."""
import argparse
import hashlib
import json
import re
from pathlib import Path
from tempfile import NamedTemporaryFile
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build_esp32s31"
APP = "mosaico_mosaico_pocket"
DEFAULT_MIN_RECOVERY = "0.3.0"
# Only the tested 16 MiB layout is compatible with this recovery image.
# SHA-256 of the 3,072-byte partition-table.bin right-padded with 0xFF to 4,096 bytes.
LAYOUT = "fa6e172ed46e14dc1468b26e9edbbe6a0bb7dd9e73bb8d93ed99530c3d9d6a15"
OFFSETS = {
    "partition-table.bin": 0x8000,
    "ota_0.bin": 0x210000,
    "model.bin": 0x910000,
    "font.bin": 0x970000,
    "product_assets.bin": 0xD10000,
}


def verify(bundle: ZipFile, version: str, build_dir: Path = BUILD) -> dict:
    manifest = json.loads(bundle.read("manifest.json"))
    if manifest.get("schema") != "esp-iris-system-update/0.2":
        raise ValueError(f"Unexpected schema: got {manifest.get('schema')!r}, expected 'esp-iris-system-update/0.2'")
    if manifest.get("release") != version:
        raise ValueError(f"Unexpected release: got {manifest.get('release')!r}, expected {version!r}")
    if manifest.get("target_layout_sha256") != LAYOUT:
        raise ValueError(f"Unexpected target_layout_sha256: got {manifest.get('target_layout_sha256')!r}, expected {LAYOUT!r}")
    if manifest.get("target") != {"chip_id": 32, "flash_size": 0x1000000}:
        raise ValueError(f"Unexpected target: got {manifest.get('target')!r}")
    components = manifest["components"]
    if (sorted(bundle.namelist()) != sorted([*OFFSETS, "manifest.json"])
            or sorted(c["file"] for c in components) != sorted(OFFSETS)):
        raise ValueError(f"Unexpected system update contents: {sorted(bundle.namelist())}")
    for component in components:
        name = component["file"]
        data = bundle.read(name)
        digest = hashlib.sha256(data).hexdigest()
        if (component["target_offset"] != OFFSETS[name] or len(data) != component["size"]
                or digest != component["sha256"] or (name == "partition-table.bin" and digest != LAYOUT)):
            raise ValueError(f"Invalid component {name}: offset={component['target_offset']:#x} size={len(data)} sha256={digest}")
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
        if src_min not in ("0.4.1", min_recovery):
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
