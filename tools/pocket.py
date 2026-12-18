#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Incremental Mosaico Pocket tests, ESP32-S31 builds and guarded board updates."""
import argparse
import app_dev
from contextlib import contextmanager
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import signal
import subprocess
import sys
import time
from zipfile import BadZipFile

from prepare_vibe_bundle import APP, BUILD, ROOT, prepare

SIM = ROOT / "build_sim"
WORK = ROOT / ".cache/pocket"
TESTS = {
    "all": ("pocket_tests", ""),
    "notifications": ("notifications_test", "notifications"),
    "settings": ("vibe_test", "vibe_settings"),
    "transfer": ("transfer_test", "media_transfer"),
    "camera": ("camera_test", "camera_vision"),
    "fans": ("bfans_test", "bilibili_accounts"),
    "aquarium": ("aquarium_test", "aquarium_motion"),
    "garden": ("garden_test", "garden_growth"),
    "shell": ("mosaico_pocket_test", "mosaico_pocket"),
    "adapter": ("product_adapter_test", "product_adapter"),
    "shim": ("standalone_shim_test", "standalone_shim"),
    "standalone_shim": ("standalone_shim_test", "standalone_shim"),
    "care": ("care_test", "care_automation"),
    "tz": ("tz_test", "timezone"),
    "timezone": ("tz_test", "timezone"),
    "live": ("live_feeds_test", "live_feeds"),
    "photo_lfs": ("photo_lfs_test", "photo_lfs"),
}


def resolve_board(device_id=None, endpoint=None):
    board = (device_id or os.getenv("POCKET_DEVICE_ID") or os.getenv("POCKET_BOARD") or "").strip()
    ep = (endpoint or os.getenv("POCKET_ENDPOINT") or "").strip()
    if not board or not re.fullmatch(r"[0-9A-Fa-f]{8,64}", board):
        raise RuntimeError("Pass --device-id or set POCKET_DEVICE_ID (hex ESP-Iris device ID)")
    if not ep or not re.fullmatch(r"[A-Za-z0-9:._=/-]{1,96}", ep):
        raise RuntimeError("Pass --endpoint or set POCKET_ENDPOINT (e.g. usb:location=1-1:1.0)")
    return board.lower(), ep


def run(label, *cmd, env=None, quiet=False):
    """Keep output off the terminal except for timing and actionable errors."""
    log = WORK / f"{label}.log"
    start = time.monotonic()
    with log.open("wb") as out:
        result = subprocess.run(cmd, cwd=ROOT, env=env, stdout=out, stderr=subprocess.STDOUT)
    if result.returncode:
        lines = log.read_text(errors="replace").splitlines()
        errors = [line for line in lines if re.search(
            r"error:|CMake Error|FAILED:|Assertion |undefined reference|\*\*\*Failed", line, re.I)]
        excerpt = "\n".join(line[:240] for line in (errors[:6] or lines[-8:]))
        raise RuntimeError(f"{label} failed ({result.returncode})\n{excerpt}\nLog: {log}")
    if not quiet:
        print(f"OK  {label}  {time.monotonic() - start:.1f}s", flush=True)
    return log


def cache(directory):
    path = directory / "CMakeCache.txt"
    if not path.exists():
        return {}
    return dict(re.findall(r"^(\w+):\w+=(.*)$", path.read_text(), re.M))


def framework(required=True):
    standalone_env = os.getenv("MOSAICO_STANDALONE_SIM", "").strip().lower()
    if not required and standalone_env in ("1", "true", "on", "yes"):
        return None
    candidates = []
    env_sdk = os.getenv("MOSAICO_IDEA_SDK_ROOT")
    if env_sdk:
        candidates.append(Path(env_sdk))
    cached = cache(BUILD).get("MOSAICO_IDEA_SDK_ROOT")
    if cached:
        candidates.append(Path(cached))
    candidates.append(ROOT / "third_party/mosaico-idea-sdk")
    if len(ROOT.parents) > 2:
        candidates.append(ROOT.parents[2] / "vibe_coding/mosaico-idea-sdk")
    for cand in candidates:
        fw = cand.resolve()
        if (fw / "tools/validate_product_manifest.py").is_file():
            return fw
    if not required:
        return None
    raise RuntimeError("Set MOSAICO_IDEA_SDK_ROOT to the mosaico-idea-sdk checkout")


def compile_host(jobs, target, suite):
    config = SIM / "CMakeCache.txt"
    source = ROOT / "tests/sim"
    fw = framework(required=False)
    if fw is None and target == "care_test":
        raise RuntimeError("care_automation test requires mosaico-idea-sdk (MOSAICO_IDEA_SDK_ROOT)")
    want_ninja = bool(shutil.which("ninja"))
    sim_cache = cache(SIM)
    if config.exists() and want_ninja and sim_cache.get("CMAKE_GENERATOR") != "Ninja":
        shutil.rmtree(SIM)
        sim_cache = {}
    want_standalone = "ON" if fw is None else "OFF"
    cached_standalone = sim_cache.get("MOSAICO_STANDALONE_SIM", "OFF")
    fw_mismatch = (fw is not None and sim_cache.get("MOSAICO_IDEA_SDK_ROOT") != str(fw))
    if (not (SIM / "pocket_apps/tests.cmake").exists() or not config.exists()
            or not (SIM / "CTestTestfile.cmake").exists()
            or (source / "CMakeLists.txt").stat().st_mtime_ns > (SIM / "CTestTestfile.cmake").stat().st_mtime_ns
            or cached_standalone != want_standalone
            or fw_mismatch
            or (target.startswith("component_") and target not in (SIM / "pocket_apps/tests.cmake").read_text())):
        gen = ["-G", "Ninja"] if want_ninja else []
        cc = os.environ.get("CC") or ("clang" if shutil.which("clang") else "cc")
        cfg_args = [f"-DMOSAICO_STANDALONE_SIM={want_standalone}"]
        if fw is not None:
            cfg_args.append(f"-DMOSAICO_IDEA_SDK_ROOT={fw}")
        run("configure-tests", "cmake", *gen, "-S", source, "-B", SIM, *cfg_args,
            env=dict(os.environ, CC=cc))
    run("compile-" + suite, "cmake", "--build", SIM, "-j", str(jobs), "--target", target)


def test(suite, jobs):
    if suite in TESTS:
        target, name = TESTS[suite]
    else:
        entry = next((a for a in app_dev.catalog() if a["slug"] == suite), None)
        if not entry:
            raise ValueError(f"Unknown suite or app: {suite}")
        if "test" in entry:
            target = name = "component_" + suite
        else:
            target, name = TESTS["shell"]
    compile_host(jobs, target, suite)
    args = ["-R", f"^{name}$"] if name else []
    log = run("test-" + suite, "ctest", "--test-dir", SIM, "-j", str(jobs), "--output-on-failure",
              "--no-tests=error", *args, env=dict(os.environ, MP_BFANS_OFFLINE_TEST="1"))
    summary = [line for line in log.read_text().splitlines() if "tests passed" in line]
    if summary:
        print(summary[-1])


def idf_python():
    return cache(BUILD).get("PYTHON", sys.executable)


def _idf_env_key(idf: Path, py: str) -> dict:
    mtimes = {}
    for rel in ("export.sh", "version.txt", "tools/tools.json"):
        p = idf / rel
        if p.exists():
            mtimes[rel] = p.stat().st_mtime_ns
    return {"idf": str(idf), "python": py, "mtimes": mtimes}


def _load_idf_env(idf: Path, cfg: dict, base_env: dict) -> dict:
    """Reuse a cached `export.sh` environment delta instead of resourcing bash each build."""
    if (os.getenv("IDF_PATH") == str(idf) and shutil.which("idf.py") and
            os.getenv("IDF_PYTHON_ENV_PATH")):
        return base_env
    py = str(cfg.get("PYTHON", ""))
    key = _idf_env_key(idf, py)
    snap = WORK / "idf-env.json"
    if snap.is_file():
        try:
            data = json.loads(snap.read_text())
            delta = data.get("env", {})
            if data.get("key") == key and shutil.which("idf.py", path=delta.get("PATH")):
                merged = dict(base_env)
                merged.update(delta)
                return merged
        except (OSError, ValueError):
            pass
    probe_env = dict(base_env)
    if py:
        probe_env["PATH"] = str(Path(py).parent) + os.pathsep + probe_env.get("PATH", "")
    proc = subprocess.run(
        ["bash", "-c",
         '. "$IDF_PATH/export.sh" >/dev/null && python3 -c "import json,os; print(json.dumps(dict(os.environ)))"'],
        cwd=ROOT, env=probe_env, capture_output=True, text=True,
    )
    if proc.returncode != 0:
        raise RuntimeError(f"export.sh failed ({proc.returncode})\n{proc.stderr[-400:]}")
    exported = json.loads(proc.stdout.splitlines()[-1])
    delta = {
        k: v for k, v in exported.items()
        if base_env.get(k) != v
    }
    delta.pop("PWD", None)
    delta.pop("SHLVL", None)
    delta.pop("_", None)
    tmp = snap.with_suffix(".tmp")
    tmp.write_text(json.dumps({"key": key, "env": delta}, indent=2) + "\n")
    try:
        os.chmod(tmp, 0o600)
    except OSError:
        pass
    tmp.replace(snap)
    merged = dict(base_env)
    merged.update(delta)
    return merged


def _app_elf_digest() -> str:
    with (BUILD / f"{APP}.bin").open("rb") as app:
        app.seek(176)  # ESP32-S31 app descriptor, app_elf_sha256
        digest = app.read(32).hex()
    if digest != hashlib.sha256((BUILD / f"{APP}.elf").read_bytes()).hexdigest():
        raise RuntimeError("Application binary does not match the built ELF")
    return digest


def _data_partition_hashes() -> dict[str, str]:
    font_path = BUILD / "esp-idf/mosaico_core/gsp_system/mosaico_system_fonts.gspb"
    flasher = BUILD / "flasher_args.json"
    if flasher.is_file():
        try:
            ff = json.loads(flasher.read_text()).get("flash_files", {})
            for rel in ff.values():
                if isinstance(rel, str) and rel.endswith((".otf", ".ttf", "mosaico_system_fonts.gspb")):
                    cand = (BUILD / rel).resolve()
                    if cand.is_file():
                        font_path = cand
                        break
        except (OSError, ValueError, KeyError, TypeError):
            pass
    files = {
        "partition-table.bin": BUILD / "partition_table/partition-table.bin",
        "model.bin": BUILD / "srmodels/srmodels.bin",
        "font.bin": font_path,
        "product_assets.bin": BUILD / "mmap_build/mosaico-product-assets/product_assets/product_assets.bin",
    }
    out = {}
    for name, path in files.items():
        if not path.is_file():
            continue
        data = path.read_bytes()
        if name == "partition-table.bin" and len(data) <= 4096:
            data = data.ljust(4096, b"\xff")
        out[name] = hashlib.sha256(data).hexdigest()
    return out


def _recorded_data_hashes(board: str) -> dict[str, str] | None:
    rec = WORK / "last-data-hashes.json"
    if rec.is_file():
        try:
            data = json.loads(rec.read_text())
            if data.get("device_id") == board and isinstance(data.get("hashes"), dict):
                return data["hashes"]
        except (OSError, ValueError):
            pass
    # Seed from the latest succeeded system-update.log for this board if present.
    slog = WORK / "system-update.log"
    if slog.is_file():
        try:
            op = json.loads(slog.read_text())
            if (op.get("operation", {}).get("device_id") == board and
                    op.get("operation", {}).get("status") == "succeeded"):
                comps = (op.get("operation", {}).get("params", {}).get("bundle", {}).get("components")
                         or op.get("manifest", {}).get("components") or [])
                hashes = {c["file"]: c["sha256"] for c in comps if c.get("file") != "ota_0.bin" and "sha256" in c}
                if len(hashes) == 4:
                    return hashes
        except (OSError, ValueError, KeyError, TypeError):
            pass
    return None


def _save_data_hashes(board: str, hashes: dict[str, str]) -> None:
    (WORK / "last-data-hashes.json").write_text(
        json.dumps({"device_id": board, "hashes": hashes}, indent=2, sort_keys=True) + "\n"
    )


def build(jobs, bundle):
    fw = framework()
    cfg = cache(BUILD)
    desc = BUILD / "project_description.json"
    saved = json.loads(desc.read_text()) if desc.exists() else {}
    if cfg and (cfg.get("IDF_TARGET") != "esp32s31" or
                Path(cfg["CMAKE_HOME_DIRECTORY"]).resolve() != ROOT or
                Path(cfg.get("MOSAICO_IDEA_SDK_ROOT", "")).resolve() != fw):
        raise RuntimeError(f"Check target, project and SDK paths in {BUILD}/CMakeCache.txt")
    # Prefer the IDF that created this cache over an unrelated shell default.
    idf = Path(saved.get("idf_path") or os.getenv("IDF_PATH", ""))
    if not (idf / "export.sh").is_file():
        raise RuntimeError("Activate ESP-IDF 6.2 or set IDF_PATH before the first build")
    # Git index refreshes touch submodule .git directories watched by CMake.
    # Keep the IDF submodule checks, but avoid invalidating an unchanged build.
    base_env = dict(os.environ, IDF_PATH=str(idf), CMAKE_BUILD_PARALLEL_LEVEL=str(jobs),
                    GIT_OPTIONAL_LOCKS="0")
    use_ccache = bool(shutil.which("ccache")) and os.getenv("POCKET_NO_CCACHE") != "1"
    if use_ccache:
        base_env["IDF_CCACHE_ENABLE"] = "1"
    env = _load_idf_env(idf, cfg, base_env)
    extra = ["system-update-bundle"] if bundle else []
    if saved and cfg:
        if use_ccache and cfg.get("CCACHE_ENABLE", "").upper() not in ("1", "ON", "TRUE"):
            run("enable-ccache", "cmake", "-B", BUILD, "-DCCACHE_ENABLE=ON", env=env)
        cmd = ["cmake", "--build", BUILD, "-j", str(jobs), "--target", "all", *extra]
    else:
        cc = ["-DCCACHE_ENABLE=ON"] if use_ccache else []
        ext = (["-DMOSAICO_DEVELOPMENT_EXTERNAL_SDK=ON"]
               if fw != (ROOT / "third_party/mosaico-idea-sdk").resolve() else [])
        cmd = ["idf.py", "-B", BUILD, "-DIDF_TARGET=esp32s31", *cc,
               f"-DMOSAICO_IDEA_SDK_ROOT={fw}", *ext, "build", *extra]
    fw_log = run("firmware", *cmd, env=env)
    fw_text = fw_log.read_text(errors="replace")
    budget_lines = [ln for ln in fw_text.splitlines() if ln.startswith("PRODUCT BUDGET PASS:")]
    if budget_lines:
        (WORK / "budget.log").write_text(budget_lines[-1] + "\n")
    # Ninja's `all` already executes mosaico_memory_check and mosaico_product_budget_gate;
    # only run the standalone checks if either pass marker was absent.
    python = idf_python()
    if "MOSAICO FRAMEWORK SDKCONFIG PASS" not in fw_text:
        run("sdkconfig", python, fw / "tools/verify_sdkconfig.py", "--allow-product-nimble",
            BUILD / "config/sdkconfig.h")
    if not budget_lines:
        run("budget", python, fw / "tools/check_product_budget.py", "--manifest", "product.json",
            "--app-bin", BUILD / f"{APP}.bin", "--map", BUILD / f"{APP}.map",
            "--asset-bin", BUILD / "mmap_build/mosaico-product-assets/product_assets/product_assets.bin")


def package():
    bundle = prepare(WORK, min_recovery="0.3.0")
    digest = _app_elf_digest()
    print(f"OK  Vibe 0.3.0  {bundle.relative_to(ROOT)}  ELF {digest[:12]}")
    return bundle, digest


@contextmanager
def gateway(board, endpoint):
    env_ws = os.getenv("ESP_MOSAICO_VIBE")
    if env_ws:
        ws = Path(env_ws).resolve()
    elif len(ROOT.parents) > 1 and (ROOT.parents[1] / "src/esp-mosaico-vibe/mosaico.py").is_file():
        ws = (ROOT.parents[1] / "src/esp-mosaico-vibe").resolve()
    else:
        raise RuntimeError("Set ESP_MOSAICO_VIBE to the esp-mosaico-vibe workspace")
    ws_tools = ws / "submodule/esp-mosaico-utils/ESP-Iris/components/esp_iris/tools"
    tools = ws_tools if ws_tools.is_dir() else framework() / "third_party/esp-mosaico-utils/ESP-Iris/components/esp_iris/tools"
    python = cache(BUILD).get("ESP_IRIS_PYTHON", idf_python())
    vibe = [python, ws / "mosaico.py", "--workspace", ws, "iris"]
    # Keep a client alive across claim, update, reboot and verification. Always
    # supply both selectors so a new gateway never auto-selects a sibling board.
    target = ["--project", ROOT, "--endpoint", endpoint, "--device-id", board]
    log = WORK / "gateway.log"
    with log.open("wb") as stream:
        client = subprocess.Popen([*vibe, "run", *target], cwd=ROOT, stdin=subprocess.DEVNULL,
                                  stdout=stream, stderr=subprocess.STDOUT)
    try:
        deadline = time.monotonic() + 35
        while True:
            output = log.read_text(errors="replace")
            if client.poll() is not None or time.monotonic() >= deadline:
                raise RuntimeError(f"Cannot retain project Gateway: {output[-300:]} (see {log})")
            match = re.search(r"^Project Gateway: (http://127\.0\.0\.1:[0-9]+)\b", output, re.M)
            if match:
                break
            time.sleep(0.1)
        claim_device(vibe, target, board, endpoint)
        base = [python, "-m", "iris_gateway", "ctl", "--url", match.group(1)]

        def ctl(label, *args):
            if client.poll() is not None:
                raise RuntimeError(f"Project Gateway client exited, see {log}")
            return run(label, *base, *args, env=dict(os.environ, PYTHONPATH=str(tools)), quiet=True)
        yield ctl
    finally:
        if client.poll() is None:
            client.send_signal(signal.SIGINT)
            try:
                client.wait(timeout=10)
            except subprocess.TimeoutExpired:
                client.terminate()
                client.wait(timeout=5)


def claim_device(vibe, target, board, endpoint):
    gateway_log = ROOT / ".gateway/gateway.log"
    before = gateway_log.stat() if gateway_log.exists() else None
    try:
        run("claim", *vibe, "claim", *target, quiet=True)
    except RuntimeError as failure:
        # Detect this claim's USB error even when the CLI only reports HTTP 500.
        if gateway_log.is_file():
            after = gateway_log.stat()
            start = before.st_size if before and before.st_ino == after.st_ino and before.st_size <= after.st_size else 0
            with gateway_log.open("rb") as log:
                log.seek(max(start, after.st_size - 8192))
                if f"USB endpoint is absent: {endpoint}".encode() in log.read():
                    raise RuntimeError(f"Board {board[-12:]} absent at {endpoint}. No update sent. "
                                       f"Log: {gateway_log}") from failure
        raise


def board_status(ctl, board, endpoint):
    info = json.loads(ctl("status", "--json", "status", board).read_text())
    if info["device_id"] != board or info["endpoint"] != endpoint:
        raise RuntimeError("Unexpected device or USB endpoint")
    if not re.fullmatch(r"[0-9a-f]{64}", str(info.get("firmware_sha256", ""))):
        raise RuntimeError("Invalid firmware digest from the board")
    ver = str(info.get("app_version", ""))
    ver_ok = bool(re.fullmatch(r"\d+\.\d+\.\d+", ver)) and tuple(int(x) for x in ver.split(".")) >= (0, 3, 0)
    if info["project_name"] != APP and not (
            info["project_name"] == "vibe-mode" and info["firmware_mode"] == "recovery" and ver_ok):
        raise RuntimeError("Unexpected firmware on the test board")
    print(f"OK  {board[-12:]}  {info['project_name']} {info['app_version']}  "
          f"ELF {info['firmware_sha256'][:12]}", flush=True)
    return info


def flash(ctl, board, endpoint, bundle, digest, app_only=False):
    before = board_status(ctl, board, endpoint)
    if app_only:
        print("Updating app (ota_0 only) via ESP-Iris OTA. Keep the board connected.", flush=True)
        ctl("ota", "ota", "--execution-mode", "recovery", "--validation-mode", "elf_sha256",
            "--wait", "--elf", BUILD / f"{APP}.elf", "--map", BUILD / f"{APP}.map",
            board, BUILD / f"{APP}.bin")
        _save_data_hashes(board, _data_partition_hashes())
    else:
        print("Updating via ESP-Iris. Keep the board connected.", flush=True)
        ctl("system-update", "system-update", "--wait", board, bundle)
        _save_data_hashes(board, _data_partition_hashes())
    after = board_status(ctl, board, endpoint)
    if (after["boot_id"] == before["boot_id"] or after["project_name"] != APP
            or after["firmware_sha256"] != digest):
        raise RuntimeError("Reboot or firmware identity check failed")
    crash = json.loads(ctl("crash", "--json", "crash", board).read_text())["reports"][0]
    if crash["device_id"] != board or crash["previous_boot_crash"]:
        raise RuntimeError("Check the board crash report in .cache/pocket/crash.log")
    ctl("screenshot", "screenshot", board, WORK / "boot.png")
    print("OK  Reboot and ELF verified. See .cache/pocket/boot.png")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("-j", "--jobs", type=int, default=8, help="parallel compilation jobs")
    commands = parser.add_subparsers(dest="action", required=True)
    tests = commands.add_parser("test", help="build and run host tests (default: all)")
    tests.add_argument("suite", nargs="?", default="all", help="suite name or app slug")
    app_dev.arguments(commands)
    commands.add_parser("build", help="incremental firmware build with SDK and budget checks")
    commands.add_parser("check", help="all tests, firmware checks and bundle, no USB")
    st_cmd = commands.add_parser("status", help="identify the designated board via ESP-Iris")
    st_cmd.add_argument("--device-id", help="ESP-Iris hex device ID (or POCKET_DEVICE_ID)")
    st_cmd.add_argument("--endpoint", help="ESP-Iris USB endpoint (or POCKET_ENDPOINT)")
    update = commands.add_parser("flash", help="check, update the designated board and verify boot")
    update.add_argument("--device-id", help="ESP-Iris hex device ID (or POCKET_DEVICE_ID)")
    update.add_argument("--endpoint", help="ESP-Iris USB endpoint (or POCKET_ENDPOINT)")
    update.add_argument("--dry-run", action="store_true", help="same as check, no USB")
    update.add_argument("--skip-tests", action="store_true", help="skip host tests when just verified")
    update.add_argument("--app-only", action="store_true",
                        help="OTA only ota_0 when partition-table/model/font/product_assets are unchanged")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("jobs must be positive")
    WORK.mkdir(parents=True, exist_ok=True)
    with (WORK / "run.lock").open("a") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise RuntimeError("Another pocket.py command is using the build cache") from None
        if args.action == "new-app":
            return app_dev.scaffold(args, TESTS)
        if args.action in ("preview", "design-check", "gallery"):
            return app_dev.inspect(args, SIM, WORK, run, compile_host)
        if args.action == "test":
            return test(args.suite, args.jobs)
        if args.action == "status":
            board, endpoint = resolve_board(args.device_id, args.endpoint)
            with gateway(board, endpoint) as ctl:
                return board_status(ctl, board, endpoint)
        framework()
        if args.action == "build":
            return build(args.jobs, False)
        if not (args.action == "flash" and args.skip_tests):
            test("all", args.jobs)
        want_app_only = args.action == "flash" and args.app_only and not args.dry_run
        build(args.jobs, not want_app_only)
        if want_app_only:
            board, _ = resolve_board(args.device_id, args.endpoint)
            cur = _data_partition_hashes()
            prev = _recorded_data_hashes(board)
            if prev is None or len(cur) != 4 or cur != prev:
                print("NOTE  Data partitions changed or unrecorded; running full system-update.", flush=True)
                want_app_only = False
                build(args.jobs, True)
        if want_app_only:
            bundle, digest = None, _app_elf_digest()
        else:
            bundle, digest = package()
        if args.action == "flash" and not args.dry_run:
            board, endpoint = resolve_board(args.device_id, args.endpoint)
            with gateway(board, endpoint) as ctl:
                flash(ctl, board, endpoint, bundle, digest, app_only=want_app_only)
        else:
            print("Offline checks passed. USB untouched.")


if __name__ == "__main__":
    try:
        main()
    except (ImportError, RuntimeError, OSError, ValueError, KeyError, IndexError, BadZipFile) as exc:
        sys.exit(f"ERROR  {exc}")
