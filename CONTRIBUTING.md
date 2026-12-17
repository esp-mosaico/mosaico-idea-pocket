# Contributing to Mosaico Pocket

Thank you for your interest in contributing to **Mosaico Pocket**!

## Dependency Note

Full ESP32-S31 firmware and host simulator/CTest builds require **ESP-Mosaico Framework v8.3.0** (`>=8.0.0 <9.0.0`, ABI v3) and **ESP-IDF 6.2** (tested with `v6.1-dev-8142-g188e3e55bb2`). Point CMake and `tools/pocket.py` to your framework checkout via `MOSAICO_FRAMEWORK_ROOT` (or place it under `third_party/esp-mosaico-framework`).

Note that `esp-mosaico-framework` is not yet publicly mirrored on `github.com/esp-mosaico`; until it is published, contributors without a framework checkout can still contribute documentation, Python tooling, asset scripts, app manifests, and localized copy, verified by the repository hygiene CI workflow.

## Adding or Modifying an App

Read [docs/APP_DEVELOPMENT.md](./docs/APP_DEVELOPMENT.md), [docs/COMPONENTS.md](./docs/COMPONENTS.md), and [docs/DESIGN_SYSTEM.md](./docs/DESIGN_SYSTEM.md) before creating a new micro-application.

1. Scaffold a component app (automatically discovered under `main/apps/<category>/<slug>`):
   ```sh
   python3 tools/pocket.py new-app <slug> --category tools --template control --zh 示例 --en Example
   ```
   Pass `--service` and/or `--mcp` only when the app actually needs them. Never renumber existing IDs (`0..35` are immutable built-in IDs; `36..47` are allocated for component apps).
2. Respect the shared 64 KiB PSRAM active-app state arena (`MP_APP_STATE_ARENA_BYTES`), release temporary buffers on `on_exit`, and never edit shared ESP-IDF or `esp-mosaico-framework` files in place.
3. Run host tests and checks (requires `MOSAICO_FRAMEWORK_ROOT`):
   ```sh
   python3 tools/pocket.py test <slug>
   python3 tools/pocket.py test
   python3 tools/pocket.py check
   ```
4. For optional hardware flashing, **never** run raw `idf.py flash` or `erase-flash` (which would overwrite retained Recovery). Supply your board's ESP-Iris identity explicitly via flags or environment variables:
   ```sh
   python3 tools/pocket.py status --device-id <HEX_ID> --endpoint <USB_ENDPOINT>
   python3 tools/pocket.py flash  --device-id <HEX_ID> --endpoint <USB_ENDPOINT>
   ```
   (Or export `POCKET_DEVICE_ID` and `POCKET_ENDPOINT`.)

## Coding & Repository Conventions

- Add `SPDX-License-Identifier: Apache-2.0` to every new source, header, CMake, `.inc`, HTML (after `<!DOCTYPE html>`), and Python file you author (preserve `#!/usr/bin/env python3` on line 1 when present). For third-party or derived assets, document their exact license in [THIRD_PARTY_LICENSES.md](./THIRD_PARTY_LICENSES.md).
- Keep line endings LF (`.gitattributes`).
- Never commit personal paths, device IDs, MAC addresses, tokens, `dependencies.lock`, `sdkconfig`, or generated build directories (`build_sim/`, `build_esp32s31/`, `.cache/`).
- Avoid adding large binary arrays to `main/`; pack large media into `product_assets` or use the existing generators (`tools/gen_fonts.py`, `tools/gen_icons.py`).
- Python tooling dependencies are listed in [requirements.txt](./requirements.txt).

## Code of Conduct

Please follow our [Code of Conduct](./CODE_OF_CONDUCT.md) in all interactions.

## License & Contribution Terms

By submitting a pull request or other contribution to this repository, you agree that your contribution is licensed under the **Apache License, Version 2.0** (see [LICENSE](./LICENSE)) without any additional terms or conditions, unless you explicitly state otherwise in the file's SPDX header and [THIRD_PARTY_LICENSES.md](./THIRD_PARTY_LICENSES.md).
