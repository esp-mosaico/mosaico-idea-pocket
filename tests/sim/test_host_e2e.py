#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""End-to-end host integration tests for Mosaico Pocket (no framework required).

Verifies:
  1. tools/standalone_manifest.py generation, idempotency, and error handling
  2. tools/app_catalog.py 43-app catalog discovery
  3. mp_sim_headless 480x480 PPM rendering (home & m1)
  4. sim/web_server.py live HTTP API, interactive state transitions, and security guards
  5. Standalone ISO/IEC 18004 QR encoder end-to-end decoding (macOS CoreImage or Linux zbarimg)
  6. tools/build_patches hygiene (only SPI-NAND photo wrappers remain; SDK hooks are native)
"""
from __future__ import annotations

import argparse
import ctypes
import http.client
import io
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile
import threading
import time

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "sim"))


def test_standalone_manifest() -> None:
    tool = ROOT / "tools" / "standalone_manifest.py"
    with tempfile.TemporaryDirectory() as td:
        out_cmake = Path(td) / "mosaico-product-manifest.cmake"
        subprocess.run(
            [sys.executable, str(tool), str(ROOT / "product.json"), "--emit-cmake", str(out_cmake)],
            check=True,
        )
        hdr = Path(td) / "mosaico_product_manifest.h"
        src = Path(td) / "mosaico_product_manifest.c"
        assert out_cmake.is_file() and hdr.is_file() and src.is_file()
        cmake_txt = out_cmake.read_text(encoding="utf-8")
        src_txt = src.read_text(encoding="utf-8")
        assert 'MOSAICO_PRODUCT_MODE_COUNT "1"' in cmake_txt
        assert '.product_id = "mosaico-pocket"' in src_txt
        assert "MOSAICO_PRODUCT_MANIFEST_CAPABILITIES" in src_txt

        # Idempotent second run preserves mtime
        mtime_before = src.stat().st_mtime_ns
        time.sleep(0.02)
        subprocess.run(
            [sys.executable, str(tool), str(ROOT / "product.json"), "--emit-cmake", str(out_cmake)],
            check=True,
        )
        assert src.stat().st_mtime_ns == mtime_before

        # Missing manifest must fail non-zero
        bad = subprocess.run(
            [sys.executable, str(tool), str(Path(td) / "missing.json"), "--emit-cmake", str(out_cmake)],
            capture_output=True,
        )
        assert bad.returncode != 0
    print("OK  e2e: standalone_manifest.py")


def test_app_catalog() -> None:
    tool = ROOT / "tools" / "app_catalog.py"
    with tempfile.TemporaryDirectory() as td:
        subprocess.run([sys.executable, str(tool), td], check=True)
        sources = (Path(td) / "sources.cmake").read_text(encoding="utf-8")
        tests = (Path(td) / "tests.cmake").read_text(encoding="utf-8")
        for slug in ("cube", "supercar", "badge", "radio", "undercover", "nettest", "netease"):
            assert f"component_{slug}" in tests, f"missing component test {slug}"
            assert slug in sources
    print("OK  e2e: app_catalog.py")


def test_headless_renderer(build_dir: Path) -> None:
    exe = build_dir / "mp_sim_headless"
    assert exe.is_file(), f"Missing {exe}; build tests/sim first"
    with tempfile.TemporaryDirectory() as td:
        subprocess.run([str(exe), td, "home"], check=True, stdout=subprocess.DEVNULL)
        ppms = sorted(Path(td).glob("*.ppm"))
        assert len(ppms) >= 2, f"expected >=2 home PPMs, got {ppms}"
        for ppm in ppms:
            raw = ppm.read_bytes()
            header = b"P6\n480 480\n255\n"
            assert raw.startswith(header), f"unexpected PPM header in {ppm.name}"
            pix = raw[len(header):]
            assert len(pix) == 480 * 480 * 3
            assert sum(1 for b in pix if b != 0) > 40000
    print("OK  e2e: mp_sim_headless (480x480 PPMs)")


def _http_req(port: int, method: str, path: str, body: bytes | None = None,
              headers: dict[str, str] | None = None) -> tuple[int, dict[str, str], bytes]:
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=5)
    try:
        hdrs = dict(headers or {})
        if body is not None and "Content-Length" not in hdrs:
            hdrs["Content-Length"] = str(len(body))
        conn.request(method, path, body=body, headers=hdrs)
        resp = conn.getresponse()
        data = resp.read()
        resp_hdrs = {k.lower(): v for k, v in resp.getheaders()}
        return resp.status, resp_hdrs, data
    finally:
        conn.close()


def test_web_simulator_http(build_dir: Path) -> None:
    import web_server  # noqa: E402

    server, sim = web_server.create_server("127.0.0.1", 0, build_dir=build_dir)
    port = server.server_address[1]
    srv_thread = threading.Thread(target=server.serve_forever, daemon=True)
    srv_thread.start()
    try:
        # 1. GET / & security headers
        code, hdrs, html = _http_req(port, "GET", "/")
        assert code == 200 and b"<html" in html.lower()
        assert hdrs.get("x-content-type-options") == "nosniff"
        assert hdrs.get("cache-control") == "no-store"

        # 2. GET /api/info -> 43 apps
        code, _, raw_info = _http_req(port, "GET", "/api/info")
        assert code == 200
        info = json.loads(raw_info.decode("utf-8"))
        assert "43" in info["version"], f"unexpected version string: {info}"

        # 3. GET /frame.jpg -> valid 480x480 RGB JPEG
        code, hdrs, jpg1 = _http_req(port, "GET", "/frame.jpg")
        assert code == 200 and hdrs.get("content-type") == "image/jpeg"
        im1 = Image.open(io.BytesIO(jpg1))
        assert im1.size == (480, 480) and im1.mode == "RGB"
        px1 = im1.tobytes()
        assert sum(1 for b in px1 if b != 0) > 40000

        # 4. Interactive POST controls: BOOT click -> Desktop changes frame
        json_hdr = {"Host": f"127.0.0.1:{port}", "Content-Type": "application/json"}
        code, _, body = _http_req(port, "POST", "/api/key", b'{"action": 3}', json_hdr)
        assert code == 200 and body == b'{"ok":true}'
        time.sleep(0.12)
        code, _, jpg2 = _http_req(port, "GET", "/frame.jpg")
        assert code == 200
        im2 = Image.open(io.BytesIO(jpg2))
        assert im2.size == (480, 480)
        assert im2.tobytes() != px1, "expected BOOT click to change rendered 480x480 frame"

        # Pointer, pinch, sensors, voice endpoints
        for path, payload in (
            ("/api/pointer", b'{"down": 1, "x": 240, "y": 240}'),
            ("/api/pointer", b'{"down": 0, "x": 240, "y": 240}'),
            ("/api/pinch", b'{"phase": 0, "scale": 65536}'),
            ("/api/pinch", b'{"phase": 2, "scale": 65536}'),
            ("/api/sensors", b'{"ax": 0.1, "ay": -0.1, "az": 0.99, "hdg": 90.0, "ut": 49.0, "lux": 420}'),
            ("/api/voice", b'{"query": "status"}'),
        ):
            code, _, _ = _http_req(port, "POST", path, payload, json_hdr)
            assert code == 200, f"POST {path} returned {code}"

        # 5. Security & input validation guards
        code, _, _ = _http_req(port, "GET", "/nonexistent")
        assert code == 404
        code, _, _ = _http_req(
            port, "POST", "/api/key", b'{"action": 0}',
            {"Host": "evil.example", "Content-Type": "application/json"},
        )
        assert code == 403
        code, _, _ = _http_req(
            port, "POST", "/api/key", b'{"action": 0}',
            {"Host": f"127.0.0.1:{port}", "Content-Type": "text/plain"},
        )
        assert code == 415
        code, _, _ = _http_req(port, "POST", "/api/key", b"{bad json", json_hdr)
        assert code == 400
        code, _, _ = _http_req(port, "POST", "/api/key", b'{"a":"' + b"x" * 17000 + b'"}', json_hdr)
        assert code == 413
    finally:
        server.shutdown()
        server.server_close()
        sim.stop()
        srv_thread.join(timeout=2.0)
    print("OK  e2e: sim/web_server.py HTTP API + frame transition + security guards")


def _decode_qr_images(cases: list[tuple[str, Path, str]], require_decoder: bool) -> None:
    if platform.system() == "Darwin" and shutil.which("swift"):
        with tempfile.TemporaryDirectory() as td:
            sf = Path(td) / "decode.swift"
            sf.write_text(
                "import Foundation\nimport CoreImage\n"
                "let ctx = CIContext()\n"
                "let det = CIDetector(ofType: CIDetectorTypeQRCode, context: ctx, "
                "options: [CIDetectorAccuracy: CIDetectorAccuracyHigh])!\n"
                "for path in Array(CommandLine.arguments.dropFirst()) {\n"
                "    let ci = CIImage(contentsOf: URL(fileURLWithPath: path))!\n"
                "    let feats = det.features(in: ci) as! [CIQRCodeFeature]\n"
                "    print(\"\\(path)\\t\\(feats.first?.messageString ?? \"<NONE>\")\")\n"
                "}\n",
                encoding="utf-8",
            )
            res = subprocess.run(
                ["swift", str(sf)] + [str(p) for _, p, _ in cases],
                capture_output=True, text=True, check=True,
            )
            got_map = {}
            for line in res.stdout.strip().splitlines():
                p, msg = line.split("\t", 1)
                got_map[p] = msg
            for name, path, expected in cases:
                assert got_map.get(str(path)) == expected, (
                    f"CoreImage QR mismatch for {name}: got {got_map.get(str(path))!r}"
                )
        print(f"OK  e2e: QR real decode via macOS CoreImage ({len(cases)} versions)")
        return

    if shutil.which("zbarimg"):
        for name, path, expected in cases:
            res = subprocess.run(
                ["zbarimg", "--raw", "-q", str(path)],
                capture_output=True, text=True, check=True,
            )
            got = res.stdout.rstrip("\r\n")
            assert got == expected, f"zbarimg QR mismatch for {name}: got {got!r}"
        print(f"OK  e2e: QR real decode via zbarimg ({len(cases)} versions)")
        return

    if require_decoder:
        raise RuntimeError("No QR decoder found (expected macOS swift/CoreImage or Linux zbarimg)")
    print("SKIP e2e: QR external decoder not installed (structural checks covered by standalone_shim_test)")


def test_qr_shim_real_decode(require_decoder: bool) -> None:
    cc = os.environ.get("CC") or shutil.which("clang") or shutil.which("cc")
    assert cc, "No C compiler found for QR shared library check"
    with tempfile.TemporaryDirectory() as td:
        td_path = Path(td)
        ext = ".dylib" if platform.system() == "Darwin" else ".so"
        so_path = td_path / f"libqr_e2e{ext}"
        subprocess.run(
            [
                cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-shared", "-fPIC",
                f"-I{ROOT / 'sim' / 'standalone_shim' / 'include'}",
                str(ROOT / "sim" / "standalone_shim" / "src" / "mosaico_qr_shim.c"),
                "-o", str(so_path),
            ],
            check=True,
        )
        lib = ctypes.CDLL(str(so_path))
        lib.mosaico_qr_render.argtypes = [
            ctypes.c_char_p, ctypes.c_uint32, ctypes.c_int32,
            ctypes.c_bool, ctypes.c_void_p, ctypes.c_int32,
        ]
        lib.mosaico_qr_render.restype = ctypes.c_bool

        payloads = [
            ("V1_http", "http://192.168.4.1/", 152),
            ("V3_wifi", "WIFI:T:WPA;S:MosaicoCam-1234-ABCD;P:DemoPocket123456;;", 152),
            ("V5_mecard", "MECARD:N:Mosaico Pocket;ORG:Espressif;TITLE:FW Eng;ADR:Shanghai;URL:https://mosaico.ai/zh-hans/software/ee65EH9et3mk;;", 220),
            ("V7_verinfo", "https://mosaico.ai/pocket/v7?" + "a" * 100, 224),
            ("V10_len16", "https://mosaico.ai/pocket/v10?" + "b" * 165, 256),
            ("V14_align4", "https://mosaico.ai/pocket/v14?" + "c" * 315, 320),
        ]
        rendered: list[tuple[str, Path, str]] = []
        for name, text, size in payloads:
            raw = text.encode("utf-8")
            stride = (size + 7) // 8
            buf = (ctypes.c_uint8 * (stride * size))()
            assert lib.mosaico_qr_render(raw, len(raw), size, True, buf, stride)
            im = Image.new("L", (size, size), 255)
            px = im.load()
            for y in range(size):
                for x in range(size):
                    if (buf[y * stride + (x >> 3)] >> (7 - (x & 7))) & 1:
                        px[x, y] = 0
            out = td_path / f"{name}.png"
            im.save(out)
            rendered.append((name, out, text))
        _decode_qr_images(rendered, require_decoder)


def test_build_patches_hygiene() -> None:
    patch_dir = ROOT / "tools" / "build_patches"
    assert not patch_dir.exists(), f"tools/build_patches should be removed (zero build-time patches): {patch_dir}"
    patch_cmake = ROOT / "tools" / "cmake" / "build_patches.cmake"
    assert not patch_cmake.exists(), f"tools/cmake/build_patches.cmake should be removed: {patch_cmake}"
    top_cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    assert "build_patches.cmake" not in top_cmake, "CMakeLists.txt must not include removed build_patches.cmake"
    print("OK  e2e: zero build-time monkey patches (all guards & NAND storage owned by mosaico-idea-sdk / BSP)")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--build-dir", default=str(ROOT / "build_sim"),
                    help="Host simulator build directory containing libmp_pocket_sim and mp_sim_headless")
    ap.add_argument("--require-qr-decode", action="store_true",
                    help="Fail if no external QR decoder (CoreImage/zbarimg) is available")
    args = ap.parse_args()
    build_dir = Path(args.build_dir).resolve()

    test_standalone_manifest()
    test_app_catalog()
    test_headless_renderer(build_dir)
    test_web_simulator_http(build_dir)
    test_qr_shim_real_decode(args.require_qr_decode)
    test_build_patches_hygiene()
    print("PASS: all host E2E integration checks succeeded")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
