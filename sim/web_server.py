#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Interactive PC Web Simulator for Mosaico Pocket (480x480 + AI/BOOT physical bezel)."""
from __future__ import annotations

import ctypes
import io
import json
import os
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlparse
from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
WEB_HTML_PATH = ROOT / "sim" / "web" / "index.html"


def _load_sim(build_dir: Path | None = None):
    build = Path(build_dir) if build_dir is not None else Path(
        os.environ.get("MOSAICO_SIM_BUILD_DIR", str(ROOT / "build_sim"))
    )
    candidates = [build / "libmp_pocket_sim.dylib", build / "libmp_pocket_sim.so"]
    lib_path = next((p for p in candidates if p.exists()), None)
    if not lib_path:
        raise FileNotFoundError(f"Build simulator shared lib first in {build}")

    lib = ctypes.CDLL(str(lib_path))
    lib.mp_web_init.argtypes = []
    lib.mp_web_app_count.argtypes = []
    lib.mp_web_app_count.restype = ctypes.c_int
    lib.mp_web_pointer.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_int]
    lib.mp_web_key.argtypes = [ctypes.c_int]
    lib.mp_web_set_sensors.argtypes = [
        ctypes.c_float, ctypes.c_float, ctypes.c_float,
        ctypes.c_float, ctypes.c_float, ctypes.c_int,
    ]
    lib.mp_web_voice_query.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
    lib.mp_web_step_rgb24.argtypes = [ctypes.c_int]
    lib.mp_web_step_rgb24.restype = ctypes.POINTER(ctypes.c_uint8)
    lib.mp_web_pinch.argtypes = [ctypes.c_int, ctypes.c_uint32]
    lib.mp_web_init()

    info = json.dumps({
        "version": f"Mosaico Pocket · {lib.mp_web_app_count()} 个应用 · 多任务",
        "dylib_mtime": time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(lib_path.stat().st_mtime)),
        "server_started": time.strftime("%H:%M:%S"),
        "pid": os.getpid(),
    }, ensure_ascii=False).encode("utf-8")
    return lib, info


class SimState:
    def __init__(self, build_dir: Path | None = None):
        self.lib, self.build_info = _load_sim(build_dir)
        self.lock = threading.Lock()
        self.frame = self.lib.mp_web_step_rgb24(1)
        self.stop_event = threading.Event()
        self._thread = threading.Thread(target=self._run_clock, daemon=True)

    def start_clock(self) -> None:
        if not self._thread.is_alive():
            self._thread.start()

    def stop(self) -> None:
        self.stop_event.set()
        if self._thread.is_alive():
            self._thread.join(timeout=1.0)

    def _run_clock(self) -> None:
        """Run services independently of viewer count, HTTP latency and tab visibility."""
        last = time.monotonic_ns() // 1_000_000
        while not self.stop_event.is_set():
            wait_s = max(0, last + 33 - time.monotonic_ns() // 1_000_000) / 1000
            if self.stop_event.wait(wait_s):
                break
            with self.lock:
                now = time.monotonic_ns() // 1_000_000
                self.frame = self.lib.mp_web_step_rgb24(max(1, now - last))
                last = now


def make_handler(sim: SimState):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            return

        def _send(self, code: int, ctype: str, body: bytes):
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            p = urlparse(self.path).path
            if p == "/" or p == "/index.html":
                html = WEB_HTML_PATH.read_text(encoding="utf-8")
                self._send(200, "text/html; charset=utf-8", html.encode("utf-8"))
            elif p == "/api/info":
                self._send(200, "application/json; charset=utf-8", sim.build_info)
            elif p == "/frame.jpg":
                with sim.lock:
                    raw = ctypes.string_at(sim.frame, 480 * 480 * 3) if sim.frame else None
                if not raw:
                    self._send(500, "text/plain", b"sim uninitialized")
                    return
                im = Image.frombytes("RGB", (480, 480), raw)
                buf = io.BytesIO()
                im.save(buf, format="JPEG", quality=92)
                self._send(200, "image/jpeg", buf.getvalue())
            else:
                self._send(404, "text/plain", b"not found")

        def do_POST(self):
            host = (self.headers.get("Host") or "").split(":")[0].lower()
            if host not in ("127.0.0.1", "localhost"):
                self._send(403, "text/plain", b"forbidden host")
                return
            ctype = (self.headers.get("Content-Type") or "").split(";")[0].strip().lower()
            if ctype != "application/json":
                self._send(415, "text/plain", b"expected application/json")
                return
            try:
                length = int(self.headers.get("Content-Length", "0"))
                if length < 0 or length > 16384:
                    self._send(413, "text/plain", b"payload too large")
                    return
                data = json.loads(self.rfile.read(length) or b"{}")
                if not isinstance(data, dict):
                    raise ValueError("expected object")
            except (ValueError, UnicodeDecodeError):
                self._send(400, "text/plain", b"bad json")
                return
            p = urlparse(self.path).path
            try:
                if p == "/api/pointer":
                    with sim.lock:
                        sim.lib.mp_web_pointer(int(data.get("down", 0)), int(data.get("x", 0)), int(data.get("y", 0)))
                    self._send(200, "application/json", b'{"ok":true}')
                elif p == "/api/pinch":
                    with sim.lock:
                        sim.lib.mp_web_pinch(int(data["phase"]), max(0, min(16 * 65536, int(data["scale"]))))
                    self._send(200, "application/json", b'{"ok":true}')
                elif p == "/api/key":
                    with sim.lock:
                        sim.lib.mp_web_key(int(data.get("action", 0)))
                    self._send(200, "application/json", b'{"ok":true}')
                elif p == "/api/sensors":
                    with sim.lock:
                        sim.lib.mp_web_set_sensors(
                            float(data.get("ax", 0.0)), float(data.get("ay", 0.0)), float(data.get("az", 1.0)),
                            float(data.get("hdg", 42.0)), float(data.get("ut", 48.5)), int(data.get("lux", 340)),
                        )
                    self._send(200, "application/json", b'{"ok":true}')
                elif p == "/api/voice":
                    q = str(data.get("query", "")).replace("\x00", "").encode("utf-8")
                    out = ctypes.create_string_buffer(1024)
                    with sim.lock:
                        sim.lib.mp_web_voice_query(q, out, len(out))
                    body = out.value or b'{"ok":true}'
                    self._send(200, "application/json" if body.startswith(b"{") else "text/plain; charset=utf-8", body)
                else:
                    self._send(404, "text/plain", b"not found")
            except (ValueError, KeyError, TypeError):
                self._send(400, "text/plain", b"bad parameters")

    return Handler


def create_server(host: str = "127.0.0.1", port: int = 8765,
                  build_dir: Path | None = None) -> tuple[ThreadingHTTPServer, SimState]:
    sim = SimState(build_dir)
    sim.start_clock()
    server = ThreadingHTTPServer((host, port), make_handler(sim))
    return server, sim


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8765
    try:
        server, sim = create_server("127.0.0.1", port)
    except FileNotFoundError as exc:
        sys.exit(str(exc))
    print(f"Mosaico Pocket Interactive Simulator -> http://127.0.0.1:{server.server_address[1]}")
    try:
        server.serve_forever()
    finally:
        sim.stop()
