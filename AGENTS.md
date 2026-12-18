# Mosaico Pocket — Agent Cold-Start Map

Open this repository root directly as your IDE workspace root for fastest indexing.
`CLAUDE.md` imports this file.

## App development quick start

For a new Pocket App or a visual refactor, use [build-pocket-app](.agents/skills/build-pocket-app/SKILL.md).
Agents without skill support can use the same [development workflow](docs/APP_DEVELOPMENT.md).
Read only the relevant reference.

- Choose a [page template and theme](docs/DESIGN_SYSTEM.md). Use [shared controls](docs/COMPONENTS.md) and [gesture rules](docs/INTERACTION.md). Keep full-screen artwork and gameplay distinctive.
- Run `tools/pocket.py new-app tea --category tools --template control --zh 泡茶 --en Tea`. Add optional `--mcp` or `--service` only when useful. App-local app.json and C files are automatically discovered. Never renumber existing IDs. No manual changes to product.json, desktop lists or global MCP tools are needed for new App directories.
- See [running examples](docs/APP_EXAMPLES.md) and [system services](docs/SYSTEM_SERVICES.md). The 64 KiB foreground arena is reused. Background work must own its data. Route alerts through the Shell. The optional [tea timer](examples/tea/) includes a service, local MCP action and end-to-end host test. Keep the built-in voice aliases in `main/apps/builtin_aliases.json` reserved.
- Run `tools/pocket.py test <slug>` and `tools/pocket.py design-check <slug>`. Inspect both 480×480 PNGs in `.cache/pocket/screens/<slug>/`. Use `preview <slug>` for iteration, `gallery` for component examples and `design-check all` for shared changes. See the [review checklist](docs/REVIEW_CHECKLIST.md).
- The product has 36 built-ins and up to 12 additional components. MP_APP_COUNT is the immutable legacy ID boundary. Iterate MP_APP_LIMIT and skip absent IDs. V4 preserves legacy fields and extends placement, permissions, reminders and per-App values.

## 1. Directory Layout

- `main/core/`: Core engine (`mp_gfx`, `mp_assets` + ROM `tjpgd`, `mp_font`, `mp_icons`, `mp_ui`, `mp_store`, `mp_tz`, `mp_vibe`, `mp_bfans`, `mp_layout`, `mp_care_rules`, `mp_bg`, `mp_dsp`, `mp_jpeg_enc`, `mp_audio`, `mp_registry`, `mp_notify`).
- `main/generated/`: **Machine-generated binary/bitmap tables (excluded by `.ignore`)** — `mp_fonts_data.{h,c}`, `mp_icons_data.inc`, `mp_earth_tex.h`, `mp_bfans_masks.h`. Regenerate via `tools/gen_fonts.py` / `tools/gen_icons.py`; do NOT hand-edit or grep.
- `main/hw/`: Hardware & networking (`mp_subboards_esp.c` / `mp_subboards_sim.c`, `mp_storage_nand.c`, `mp_transfer_http.c`, `mp_transfer_ble.c`, `mp_espnow.c`, `mp_radio_net.c`, `mp_nettest.c`, `mp_netease_crypto.c`, `mp_netease_parse.c`, `mp_netease_net.c`, `mp_market_net.c`, `mp_bfans_net.c`, `mp_tz_net.c`, `mp_weather_net.c`, `mp_radar_net.c`).
- `main/shell/`: Watch-style OS shell (`mp_shell.c` incl. 4-way IMU auto-rotation, `mp_sessions.c`, `mp_home.c`, `mp_desktop.c`, `mp_control_center.c`, `mp_voice_overlay.c`).
- `main/mcp/`: Seven product MCP tools with on-demand app actions, read-only stock queries and request-scoped camera vision. System tools come from the framework.
- `main/apps/`: 43 apps (36 built-in + 7 component apps `cube`, `supercar`, `badge`, `radio`, `undercover`, `nettest`, `netease`) grouped strictly by UI category (`system/`, `core/`, `desk/`, `tools/`, `games/`, `focus/`, `music/`).
- `assets/`: 3 product asset packs (`fortune_pack.bin` `747,904 B` `MPFZ`, `orbit_hello.bin` `16,696 B` Opus `ORV3`, `vibe_icons.bin` `22,624 B` `VIC3`; `787,224 B` / `768.8 KiB` raw total; `product_assets` partition `0xe80000` is `1,572,864 B` / `0x180000` (`1.50 MiB`), hard product budget `1,572,864 B`).
- Build-time driver guards & shared storage: all ESP32-S31 driver guards live in `mosaico-idea-sdk/cmake/mosaico_driver_guards.cmake` and onboard SPI-NAND LittleFS is owned by BSP `mosaico_nand_storage` (`CONFIG_MOSAICO_NAND_STORAGE_ENABLE=y`, zero product-local build patches).
- `build_esp32s31/`, `build_sim/`, `managed_components/`: Incremental build caches — **keep for fast rebuilds** (already excluded by `.ignore`).

## 2. 43-App File & Symbol Lookup Table

| Category | 中文名 | Source File | Enum ID | Slug |
| :--- | :--- | :--- | :--- | :--- |
| Home Dock | 小智 | `main/apps/system/app_xiaozhi.c` | `MP_APP_XIAOZHI` | `xiaozhi` |
| Home Dock | 相机 | `main/apps/core/app_camera.c` | `MP_APP_CAMERA` | `camera` |
| Home Dock | 系统设置 | `main/apps/system/app_settings.c` | `MP_APP_SETTINGS` | `settings` |
| Page 1 核心 | 留声相册 | `main/apps/core/app_vault.c` | `MP_APP_VAULT` | `vault` |
| Page 1 核心 | 时钟 | `main/apps/core/clock/app.c` | `MP_APP_CLOCK` | `clock` |
| Page 1 核心 | 日历 | `main/apps/core/app_calendar.c` | `MP_APP_CALENDAR` | `calendar` |
| Page 1 核心 | 留声机 | `main/apps/core/app_echo.c` | `MP_APP_ECHO` | `echo` |
| Page 1 核心 | 天气地球 | `main/apps/core/app_weather.c` | `MP_APP_WELLNESS` | `weather` |
| Page 1 核心 | 补光灯 | `main/apps/core/app_light.c` | `MP_APP_LIGHT` | `light` |
| Page 2 生态 | 电子鱼缸 | `main/apps/desk/app_aquarium.c` | `MP_APP_LIQUID` | `aquarium` |
| Page 2 生态 | 桌宠 | `main/apps/desk/app_plant.c` | `MP_APP_PLANT` | `plant` |
| Page 2 生态 | 粉丝牌 | `main/apps/desk/fans/app.c` | `MP_APP_MORSE` | `fans` |
| Page 2 生态 | 股市行情 | `main/apps/desk/app_markets.c` | `MP_APP_STREAK` | `stocks` |
| Page 2 生态 | 航班雷达 | `main/apps/desk/app_flight_radar.c` | `MP_APP_SILK` | `radar` |
| Page 2 生态 | 数字雨 | `main/apps/desk/app_digital_rain.c` | `MP_APP_KINETIC` | `kinetic` |
| Page 3 工具 | 计算器 | `main/apps/tools/app_calculator.c` | `MP_APP_REMOTE` | `calc` |
| Page 3 工具 | 信号雷达 | `main/apps/tools/app_signal_radar.c` | `MP_APP_SCORE` | `signal` |
| Page 3 工具 | 水平罗盘 | `main/apps/tools/app_level.c` | `MP_APP_LEVEL` | `level` |
| Page 3 工具 | 环境监测 | `main/apps/tools/app_meters.c` | `MP_APP_METERS` | `meters` |
| Page 3 工具 | 小决定 | `main/apps/tools/app_decision.c` | `MP_APP_LUCKY` | `lucky` |
| Page 3 工具 | 每日灵签 | `main/apps/tools/app_fortune.c` | `MP_APP_EAR` | `fortune` |
| Page 4 街机 | 掌上弹珠/迷宫 | `main/apps/games/app_pinball_maze.c` | `MP_APP_REFLEX` | `toybox` |
| Page 4 街机 | 深矿寻宝 | `main/apps/games/app_gold_miner.c` | `MP_APP_COPYCAT` | `miner` |
| Page 4 街机 | 益智合集 | `main/apps/games/app_puzzles.c` | `MP_APP_STRATEGY` | `puzzles` |
| Page 4 街机 | 经典街机 | `main/apps/games/app_arcade.c` | `MP_APP_ARCADE` | `arcade` |
| Page 4 街机 | 霓虹雨 | `main/apps/games/app_air_battle.c` | `MP_APP_NEON_RAIN` | `neon_rain` |
| Page 4 街机 | 解压 | `main/apps/games/app_fidget.c` | `MP_APP_FIDGET` | `fidget` |
| Page 5 专注 | 专注 | `main/apps/focus/focus/app.c` | `MP_APP_FOCUS` | `focus` |
| Page 5 专注 | 呼吸 | `main/apps/focus/app_breathe.c` | `MP_APP_BREATHE` | `breathe` |
| Page 5 专注 | 白噪音 | `main/apps/focus/app_noise.c` | `MP_APP_NOISE` | `noise` |
| Page 5 专注 | 健身 | `main/apps/focus/app_workout.c` | `MP_APP_WORKOUT` | `workout` |
| Page 6 音乐 | 调音 | `main/apps/music/app_tuner.c` | `MP_APP_TUNER` | `tuner` |
| Page 6 音乐 | 节拍 | `main/apps/music/app_beat.c` | `MP_APP_BEAT` | `beat` |
| Page 6 音乐 | 音阶和弦 | `main/apps/music/app_chords.c` | `MP_APP_CHORDS` | `chords` |
| Page 6 音乐 | 指板 | `main/apps/music/app_fret.c` | `MP_APP_FRET` | `fret` |
| Page 6 音乐 | 声波 | `main/apps/music/app_scope.c` | `MP_APP_SCOPE` | `scope` |
| Page 4 街机 (组件) | 魔方 | `main/apps/games/cube/app.c` | `id: 36` | `cube` |
| Page 2 生态 (组件) | 跑车 | `main/apps/desk/supercar/app.c` | `id: 37` | `supercar` |
| Page 1 核心 (组件) | 个人工牌 | `main/apps/core/badge/app.c` | `id: 38` | `badge` |
| Page 6 音乐 (组件) | 城市电台 | `main/apps/music/radio/app.c` | `id: 39` | `radio` |
| Page 4 街机 (组件) | 谁是卧底 | `main/apps/games/undercover/app.c` | `id: 40` | `undercover` |
| Page 3 工具 (组件) | 网络测速 | `main/apps/tools/nettest/app.c` | `id: 41` | `nettest` |
| Page 6 音乐 (组件) | 网易云 | `main/apps/music/netease/app.c` | `id: 42` | `netease` |

## 3. Fast Build, Test, Flash & Release Commands

### A. Keep the iteration loop short

- Start with the app table above. Read the relevant function and its callers. Use focused diffs after edits. Avoid repeated full-file reads, generated tables, build trees and full logs.
- For a small change, run the matching host suite first. Use simulated time for timers, retries and long intervals. For shared shell, storage, networking or build changes, run all suites before handoff.
- Reuse `build_sim/`, `build_esp32s31/` and `managed_components/`. Check the target, SDK path, framework and first failing step before considering a clean build. Keep other windows' changes and release packages intact.
- Group edits before hardware validation. When flashing is requested, run `flash` once after focused tests. It includes the full checks. Running `test`, `build` and `check` immediately before it repeats work.
- Wait for a full real-time cycle when the behavior needs hardware timing validation. Use timestamps to distinguish background work from a refresh on return. Preserve the user's settings and remove temporary test accounts.
- Report results, meaningful changes and blockers concisely. For failures, inspect the failing step's log first. Keep screenshots to the states needed to prove the behavior.

### B. Single command entry point

Run `tools/pocket.py` from the project root (Python 3 on macOS/Linux). Use `-j N` before the command to override the default 8 build jobs.

| Command | Scope |
| --- | --- |
| `tools/pocket.py test settings` | Vibe controls, USB state, scrolling feedback, shared keys and simulated resets. See [system settings](docs/VIBE_SETTINGS.md). |
| `tools/pocket.py test fans` | One ASan + UBSan suite. Other names are `camera`, `aquarium`, `garden`, `shell`, `adapter`, `notifications`, `tz` (`timezone`), `live`, `transfer`, `photo_lfs`, and `care` (when enabled). |
| `tools/pocket.py test` | All 15 configured host suites (strictly offline via `MP_NET_OFFLINE_TEST=1`), skipping simulator binaries. |
| `tools/pocket.py build` | Incremental ESP32-S31 firmware (includes Ninja's sdkconfig, memory and budget gates). |
| `tools/pocket.py check` or `tools/pocket.py flash --dry-run` | All 15 host tests, firmware checks and unified Vibe 0.3.0+ release bundle. No USB access. |
| `tools/pocket.py status --device-id <ID> --endpoint <EP>` | Claim and identify the target ESP-Iris board without writing firmware (or set `POCKET_DEVICE_ID` / `POCKET_ENDPOINT`). |
| `tools/pocket.py flash --device-id <ID> --endpoint <EP>` | Full checks, one guarded system update, reboot and ELF verification, crash check and boot screenshot. Add `--app-only` to OTA only `ota_0` when `model`/`font`/`product_assets` are unchanged, and `--skip-tests` if host tests already passed. |

- Firmware commands preflight the runtime patches in memory before configuring IDF. If the shared framework changes, review the new setup and voice paths. Keep Wi-Fi setup and XiaoZhi activation enabled. Never skip compatibility or budget checks.
- For the first firmware build activate ESP-IDF 6.2 (`IDF_PATH`). Subsequent builds prefer the SDK and Python recorded in the firmware cache. Set `MOSAICO_IDEA_SDK_ROOT` or `ESP_MOSAICO_VIBE` if the sibling checkouts are elsewhere.
- Full logs, the test bundle and `boot.png` are in the ignored `.cache/pocket/` directory. Each step replaces its own log. Use `tools/pocket.py --help` for usage.

### C. Hardware and release safeguards

- Always pass the target board explicitly via `--device-id` and `--endpoint` (or environment variables `POCKET_DEVICE_ID` and `POCKET_ENDPOINT`, or store local instructions in gitignored `AGENTS.local.md`). Never probe, claim, or flash unspecified boards, and never commit personal device IDs or MAC addresses.
- Keep Recovery intact. `tools/prepare_vibe_bundle.py` defaults to `--min-recovery 0.3.0` (aligned with `esp-mosaico-vibe` / `esp-mosaico-utils` `product_contract.json`), and `tools/pocket.py` uses ESP-Iris Gateway `system-update --wait` for writes. Never bypass an identity, layout or budget failure.
- A boot check covers firmware identity and restart only. Exercise the changed feature on the board when hardware testing is requested. Keep the evidence separate from release artifacts.

### D. Mosaico Ideas Listing Sync (NEVER submit/publish without explicit user instruction)
- Published listing: `ee65EH9et3mk` — public `https://mosaico.ai/zh-hans/software/ee65EH9et3mk`.
- Because `ee65EH9et3mk` is already published, maintainers update it through the authenticated web editor after running `$MOSAICO_IDEAS_RELEASE_TOOL` (`inspect-fw` -> `package --expect-sha256` -> `audit-repo --check-urls`).

## 4. Hard Engineering Invariants

- **Budgets**: `firmware_flash <= 11,206,656 B` (`0xab0000`, with `MOSAICO_GSP_COMPRESS_BUNDLE=ON` and `MOSAICO_GSP_DYNAMIC_FONT=ON`), `internal_ram <= 294,912 B`, `asset_flash <= 1,572,864 B` (`0x180000`). Keep all temporary decode/network/media buffers in **PSRAM** (`MALLOC_CAP_SPIRAM`) and free on app exit (`0 B` persistent internal SRAM).
- **Large media**: Pack images/sprites/audio into `product_assets` (`assets/*.bin`) and decode on demand with ESP32-S31 silicon Mask ROM `tjpgd` (`esp32s31/rom/tjpgd.h`) instead of embedding C byte arrays in `main_app`.
- **NVS compatibility**: Never reorder or delete fields in `mp_store_t` or `mp_app_id_t` enums; append new prefs at the end of `mp_store_t`.
- **Never** run raw `idf.py flash/erase-flash` (blocked by `idf_ext.py` to protect retained Recovery). Keep shared ESP-IDF untouched; when an `mosaico-idea-sdk` gate or interface blocks a real product feature (e.g., BLE Observer scanning), update the framework cleanly with an explicit opt-in profile and matching test rather than leaving the feature disabled.
