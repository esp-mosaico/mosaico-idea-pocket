| Supported Targets | ESP32-S31 |
| ----------------- | --------- |

# Mosaico Pocket

* [中文版](./README_CN.md)

> **Source Release & Dependency Notice**: Full ESP32-S31 firmware builds require **Mosaico IDEA SDK** (`mosaico-idea-sdk`, `>=0.9.0`, ABI v3). Ready-to-install prebuilt `.irisfw` packages are available on [GitHub Releases](https://github.com/esp-mosaico/mosaico-idea-pocket/releases) and the [Mosaico Ideas listing](https://mosaico.ai/zh-hans/software/ee65EH9et3mk). While this repository's source code is Apache-2.0, linked firmware binaries also include external components licensed under the **Espressif Modified MIT / ESPRESSIF MIT** licenses (restricted to Espressif Systems products) and **FreeType (FTL / GPLv2)**—see [`THIRD_PARTY_LICENSES.md`](./THIRD_PARTY_LICENSES.md) and [`NOTICE`](./NOTICE).

Mosaico Pocket v1.3.1 is an all-in-one pocket instrument, desktop companion, and micro-application suite for the ESP32-S31 Mosaico device (`480x480` AMOLED touchscreen), built on **Mosaico IDEA SDK** (`ABI v3`, scaffold revision 5).

It delivers **43 micro-applications** (**36 built-in + 7 auto-discovered component apps**: 3D Cube, 3D Sports Cars / Orbit, Badge, City Radio, Undercover, Speed Test, and NetEase Cloud Music) arranged across **7 curated desktop pages** plus a customizable **3-slot Home Dock** (XiaoZhi AI, Camera Vision, and System Settings by default), unified with a 64 KiB PSRAM active-app state arena, elapsed-time background services and streaming audio, a 25 Hz microphone DSP pipeline, seven XiaoZhi MCP tools, bilingual English / Simplified Chinese rendering, and a full host simulator + 20-suite ASan/UBSan test suite.

## Build a Pocket App

See the [developer guide](docs/APP_DEVELOPMENT.md), [UI components](docs/COMPONENTS.md), [bilingual screenshots](docs/APP_EXAMPLES.md) and [agent skill](.agents/skills/build-pocket-app/SKILL.md). A directory under `main/apps/<category>/<slug>` contains the manifest, implementation and host test. Both builds discover it automatically. The [tea timer](examples/tea/) shows how to add a background service, notification and a local XiaoZhi action without changing the 36 built-in apps.

Swipe down from the top and tap the bell to open notifications. The most recent 20 entries last until restart. Choose per-app delivery in Settings. Alarms and battery warnings remain system-managed.

[Vibe settings](docs/VIBE_SETTINGS.md) include the original icons, drag feedback, shared keys, and a 30% Eco brightness cap. Factory reset offers three scopes (system only, also erase photos, or erase all data); the default keeps NAND files, media-wiping modes require mounted NAND, and formatting requires a separate confirmation in Vibe Mode.

## Architecture Highlights

- **SDK Contract**: Mosaico IDEA SDK `>=0.9.0`, ABI v3 (`product_descriptor_get()`, `product_board_config_get()`), scaffold revision 5, ESP-GSP display/touch integration, NVS persistent configuration store.
- **Shell & System Overlays**:
  - **Home Screen**: Top status bar, interactive Hero card (date, active background timer/Pomodoro/stopwatch/noise, countdowns, battery/AI status), live analog dial (Mosaico Tapisserie or Orbital Regulator, selected randomly at boot and switchable by long press), and 3 pinned circular medallion dock slots.
  - **7-Page Medallion Desktop & List View**: 40 non-docked apps organized into 7 semantic pages (`118x118` anti-aliased circular medallions) plus a scrollable full list mode.
  - **System Overlays**: Pull-down Control Center (brightness, volume, mute, haptics, DND, rotation lock, AOD, light, background tasks), Recent App Switcher, Vibe-style System Settings overlay, XiaoZhi voice overlay, game-safe alert deferral banner, and pixel-shifted Always-On Display (AOD).
- **Memory & Rendering Efficiency**:
  - Single shared 64 KiB PSRAM arena (`MP_APP_STATE_ARENA_BYTES`) reused across all 43 applications.
  - Zero-BSS scanline-streaming 4-bit RLE icon decoder (`main/core/mp_icons.c`) for built-in `86x86` 16-color RGB565 sprites plus component app icons.
  - Pre-baked 4-bit anti-aliased glyph bitmap tables (Archivo Extended, Inter, and Noto Sans CJK SC).
- **Audio & DSP Engine**: 25 Hz microphone DSP (`main/core/mp_dsp.c`) providing RMS dB(A) metering, FFT spectrum analysis, and YIN pitch detection for the OCTAVE music suite, paired with real-time synthesized audio cues, metronome clicks, singing-bowl resonance, and dual-layer procedural ambient noise.

## 43-App Catalog

### Home Dock (Default 3 Pinned Slots)

| # | App | Slug | Description |
| --- | --- | --- | --- |
| 1 | XiaoZhi | `xiaozhi` | AI voice assistant interface and on-demand app actions |
| 2 | Camera | `camera` | Live camera preview, motion sentry, color picker, and AI vision capture (requires Camera expansion module) |
| 3 | Settings | `settings` | Display brightness, volume, haptics, language, time zone (auto IP lookup + 42 manual zones with DST), watch skin, Privacy & Lock (hide location + 4-digit PIN), Wi-Fi status, hardware diagnostics, and reset |

### Page 1: Core & Daily (6 Desktop Apps)

| # | App | Slug | Description |
| --- | --- | --- | --- |
| 4 | Clock | `clock` | Multi-skin watch face, alarms, stopwatch, countdown timer, and world clock |
| 5 | Weather Earth | `weather` | Interactive 3D textured globe with continuous 1.0x-3.5x pinch/rail zoom, tap-anywhere Open-Meteo live weather & expandable 12-hour forecast, air quality, IP-located local city, UTC solar terminator, and cloud-cover-scaled procedural wisps |
| 6 | Calendar | `calendar` | Gregorian and lunar calendar (1901-2099), 24 solar terms, and event countdowns |
| 7 | Photo Vault | `vault` | SPI NAND gallery with [two-way QR transfer in the browser](./tools/pocket_link/README.md), private hotspot and BLE 5.0 |
| 8 | Echo | `echo` | Voice memo recorder with pitch-shifted playback |
| 9 | Fill Light | `light` | Full-screen torch, warm/cool studio fill, SOS strobe, and ambient lamp |

### Page 2: Living Desk (6 Desktop Apps)

| # | App | Slug | Description |
| --- | --- | --- | --- |
| 10 | Aquarium | `aquarium` | Full-screen Koi, Line, Deep, Paper, Reef, Moon and Prism styles. Tap the selected style to cycle through three schools. Tap the bottom to show the controls, drag to guide fish, tap to feed or shake to scatter the school |
| 11 | Desk Plant | `plant` | Water a mystery seed to discover ten flowers, including four rare blooms. Open the album after flowering to sow again. |
| 12 | Fan Counter | `fans` | Bilibili presets for Espressif (default) and ESP_Friends, plus custom UID entry. Both presets and one saved custom UID refresh about every 10 seconds while visible and every 5 minutes in the background. Recent samples, 7-day totals and 30-day daily changes use local observations. Offline readings show the cache time. |
| 13 | Markets | `stocks` | Espressif, mainland Chinese and US indices, intraday charts and XiaoZhi quotes |
| 14 | Flight Radar | `radar` | Live ADS-B sweep radar (Flightradar24 public feed primary, `adsb.fi` v3 fallback) with IP-located or preset centers and 1.0x straight-line dead-reckoning |
| 15 | Digital Rain | `kinetic` | Falling glyph digital-rain clock and kinetic typography poster |

### Page 3: Tools & RF (6 Desktop Apps)

| # | App | Slug | Description |
| --- | --- | --- | --- |
| 16 | Calculator | `calc` | Standard, scientific, bill-splitting, and radix-conversion calculator |
| 17 | Signal Radar | `signal` | Real Wi-Fi AP scan radar (SSID, BSSID, RSSI, 2.4 GHz channel, security) with RSSI-estimated distance and hashed bearing (single antenna has no AoA; BLE scan unavailable) |
| 18 | Level & Mag | `level` | Dual-axis BMI270 bubble inclinometer with REF HOLD, full 6-axis dual-BMM150 magnetic flux probe (L/R 6-axis matrix & dual oscilloscope, Geiger clicker), and 6-slot NVS-persisted Mag ID object recognizer |
| 19 | Environment Meters | `meters` | Real-time dB(A) sound level meter and ambient lux gauge |
| 20 | Decision Wheel | `lucky` | Spin wheel, coin flip, random number picker (including dice presets), and finger/person picker |
| 21 | Daily Fortune | `fortune` | Matte Vermilion 5-mode fortune suite backed by `product_assets`: 100 Guan Di lots, 78-card 1909 RWS Tarot, 3-card Astrology, Book of Answers, and JiaoBei (for casual entertainment and cultural novelty only; not predictive or real-world advice) |

### Page 4: Arcade & Toys (6 Desktop Apps)

| # | App | Slug | Description |
| --- | --- | --- | --- |
| 22 | Toy Box | `toybox` | IMU gravity marble maze and pocket pachinko physics toy |
| 23 | Deep Miner | `miner` | Swing-hook underground treasure mining arcade game |
| 24 | Puzzles | `puzzles` | 2048, Sokoban, Memory Flip, and Color Match puzzle collection |
| 25 | Classic Arcade | `arcade` | Block Stack, Snake, Brick Breaker, and Pixel Bird arcade suite |
| 26 | Air Battle | `neon_rain` | Vertical bullet-hell arcade shooter |
| 27 | Tactile Fidget | `fidget` | Mechanical ratchet wheel, bubble pop, toggle switches, mini maze, and wooden fish counter |

### Page 5: Focus & Health (4 Desktop Apps)

| # | App | Slug | Description |
| --- | --- | --- | --- |
| 28 | Focus | `focus` | Pomodoro focus timer with round tracking and background notifications |
| 29 | Breathe | `breathe` | Guided rhythmic breathing pacer and singing-bowl meditation |
| 30 | Ambient Noise | `noise` | Dual-layer procedural rain/pink/brown noise mixer with sleep fade-out |
| 31 | Workout | `workout` | Interval / Tabata timer and 10-exercise set counter |

### Page 6: OCTAVE Music (5 Desktop Apps)

| # | App | Slug | Description |
| --- | --- | --- | --- |
| 32 | Tuner | `tuner` | Real-time YIN chromatic pitch tuner with note hold and reference tone |
| 33 | Beat | `beat` | Visual, audio, and haptic metronome with tap tempo |
| 34 | Chords | `chords` | Musical scale reference and interactive chord keyboard |
| 35 | Fretboard | `fret` | Guitar and ukulele chord/scale fretboard diagram explorer |
| 36 | Acoustic Scope | `scope` | Real-time waveform oscilloscope, FFT spectrum, and vocal range analyzer |

### Auto-Discovered Component Apps (7 Additional Apps)

| # | App | Slug | Category / Default Slot | Description |
| --- | --- | --- | --- | --- |
| 37 | Cube | `cube` (`id: 36`) | Arcade & Toys (default Page 5 slot 5) | Interactive 3D Rubik's Cube with scramble, swipe turns, and camera orbit |
| 38 | Sports Cars | `supercar` (`id: 37`) | Living Desk (default Page 5 slot 6) | 3D Aero GT showroom (3 kits) transforming into the Orbit robot with bilingual greeting, voice chat, and MCP pose actions |
| 39 | Badge | `badge` (`id: 38`) | Core & Daily (auto-placed) | Digital ID card (5 themes, 5 corner layouts), MECARD/URL QR, **ESP-NOW** nearby swap + 12-card wallet, and QR phone portal (avatar/bg crop + desktop icon sorter) |
| 40 | City Radio | `radio` (`id: 39`) | OCTAVE Music (auto-placed) | Public MP3 radio directory via Radio Browser (8 genres + 8 preset cities), tactile horizontal tuning dial, favorites, background playback, and Control Center card |
| 41 | Undercover | `undercover` (`id: 40`) | Arcade & Toys (auto-placed) | 3–8 player social deduction game (96 bilingual word pairs, optional Mr. White, tiebreaks) with Pass & Play, **ESP-NOW** Pocket-to-Pocket, and phone browser QR room |
| 42 | Speed Test | `nettest` (`id: 41`) | Tools & RF (auto-placed) | 3 HTTPS reachability/RTT probes plus HTTP download/upload throughput (Cloudflare / CacheFly presets, labeled as onboard Wi-Fi co-processor) |
| 43 | NetEase | `netease` (`id: 42`) | OCTAVE Music (auto-placed) | Wi-Fi NetEase Cloud Music (no BT): official QR sign-in (NVS session), personal playlists & public charts, Personal FM, circular album cover disc (PSRAM tjpgd), 128k MP3 background playback, and synced 3-line LRC lyrics (with LRCLIB fallback) |

## Physical Controls and Gestures

| Gesture or key | Result |
| --- | --- |
| Swipe up from the bottom edge | Leave an app to return to the original desktop page, list position or watch face. Swipe up on the desktop to go Home or in Settings to dismiss it. On Home, the desktop or in an app, swipe up at least 80 pixels and hold still for about 180 ms to open Recents |
| Swipe horizontally along the center of the bottom edge | Switch quickly between apps. In Recents, swipe sideways to browse, tap a card to open it or swipe it up to close |
| Hold an icon for half a second | Drag to move or swap icons, or tap an empty slot to move the selected icon. Hold at a side edge to change pages. The last row shows the Home Dock |
| Select an icon and tap Remove | Hide the icon and keep its data. In Recents, open the Removed tab to launch it once or restore it. If its original slot is occupied, it goes to a nearby free slot |
| Pull down from the top | Swipe across the lower-left task card to select Focus, Timer, Stopwatch or Noise. Tap the task name to open the app or use the button below to pause or resume |
| Swipe right from the left edge | Go back in apps that support edge navigation |
| Press BOOT | Enter or page through the desktop, or perform an immediate app action. Hold for Settings unless the app owns this gesture |
| Press AI | Dismiss an overlay, go back, pause a game or lock from Home |
| Double press | On Home either key opens Recents. On the desktop BOOT opens Recents and AI returns Home. In-app actions respond without a double-press delay |
| Hold AI | Start XiaoZhi. Drag captions vertically, tap to expand, or press stop to end the conversation. Speech can continue across app switches |
| Shake or turn face down | Shake to snooze a ringing alarm for five minutes. Turn face down to dismiss an alert when flip-to-mute is enabled |

**Background tasks and privacy**

Recents keeps up to six cards. Camera, Vault, Echo and XiaoZhi show icons for privacy. Apps with session support restore progress, with games paused on return. Other apps reopen and Settings appears as an overlay. Previews and saved sessions are volatile and use at most 300 KiB and 96 KiB of PSRAM respectively. They can be evicted under memory pressure.

Closing a card or hiding an icon leaves background tasks running. Alarms, timers, Focus, the stopwatch and ambient noise continue across app switches. The device shares a single countdown with the system scheduler, which handles expiry. Alarms use synchronized local time. Leaving a recording finishes it and attempts to save it.

## XiaoZhi MCP Tools

The product registers five general tools, one read-only stock query and one camera vision tool on each connection. App actions are discovered on demand. Host tests cap the product catalog at 4096 bytes. On the current firmware, the `mp_mcp` log reports actual encoded page sizes including system tools and envelope overhead, tool counts and pagination.

### Aquarium, garden and XiaoZhi rules

Two fry grow as they eat. The school adds a member after 5, 12, 21, 32, 45, 60, 77 and 96 bites. Tap the upper-right progress indicator to ask XiaoZhi. Changing styles preserves growth. In Plant, water a seed or use the lamp. Seedling, bud and flower appear at 20, 60 and 120 XP. The first ten blooms are distinct, including four rare flowers. Open the album after a bloom to plant again. Schema v3 imports v1 and v2 progress.

The Rules tab offers voice examples and a read-only query. Follow the `next` pages of the `self.automation.manage` catalog for product hooks. Examples for `self.automation.add` include `pocket.focus_done` → `pocket.feed=3`, `pocket.new_fry` → `pocket.water=1` and `pocket.bloom` → `toast=Bloom`. Rules persist. Care actions wait until the relevant app is visible, with room for eight pellets and one watering per boot at a time. A full queue rejects further requests. Restarting clears pending actions. No rules are created by default.

| Tool | Usage |
| --- | --- |
| `pocket.list_apps` | Returns up to six visible apps per page. Pass `next` as the following `offset`. Use `app=current` for foreground actions or supply a slug |
| `pocket.open_app` | Open an app by alias or slug with an optional `tab`. Returns `direct`, `local` and `context_id` |
| `pocket.app_action` | Supply `app`, `action` and any applicable `value`, `extra`, `option` or `text`. Local actions require the current `context_id` |
| `pocket.go_home` | Return Home and save supported sessions |
| `pocket.get_status` | Report the foreground app, actions, battery, sensors and tasks, including the visible quote in Markets |
| `query_stock` | Omit `code` or use `current` for the visible stock, index or market overview. Also accepts an A-share code, exchange-qualified code, name or pinyin |
| `self.camera.take_photo` | Pass the user's `question` to identify one frame. This does not save a photo to Vault. |

In Camera → Vision, the center shutter opens a local report. Ask AI sends a single frame to XiaoZhi using the current request's vision configuration. The preview stays live until a result is ready. Tap Cancel to dismiss a pending request or Rescan to leave a report. Cancelling cannot recall an upload already in progress.

Resuming Markets restores the last list or index detail. Dismissing the card resets the next launch to Espressif. Pass `app=stocks` and `tab=IXIC` to `pocket.open_app` to open the Nasdaq detail directly. Refresh the `context_id` through `pocket.list_apps` after changing tabs or indices.

Hold a chart or list in Markets to ask XiaoZhi for a quote. Quotes are marked as cached after a failed refresh or 45 seconds without an update. Feed timestamps can refer to the previous trading day. Use `000001.SH` for the Shanghai index. Bare `000001` denotes the Shenzhen stock. Name searches send the query term to Tencent's stock search service.

For example, open `calc` and pass its returned `context_id` with `app=calc`, `action=eval` and `text=6*7` to `pocket.app_action`. Query the current app again on `stale_context`. To start a 25-minute focus session directly, use `app=focus`, `action=start_pomodoro` and `value=25`. Focus and noise have independent stop actions.

## Hardware Support

### Verified On-Board Hardware (ESP32-S31 Mosaico Mainboard)

- **Display & Touch**: 480x480 AMOLED capacitive touchscreen driven through Mosaico IDEA SDK / ESP-GSP.
- **Physical Controls**: `BOOT` and `AI` side keys with edge/click/double-click/hold detection.
- **Motion Sensor**: BMI270 6-axis IMU (`mosaico_board_motion_snapshot`) for inclinometer, gravity toys, shake-to-snooze, and flip-to-mute.
- **Audio & Haptics**: On-board speaker, microphone DSP input, and vibration motor (`mosaico_rt_haptic` + `bsp_motor_set_strength`).
- **Connectivity & Storage**: Wi-Fi station status and AP RSSI scan (`mosaico_board_network_scan_*`), battery percentage gauge, NVS persistent configuration store, and PSRAM buffers for framebuffer/app arena/photo vault.

### Optional Magnetic Expansion Modules (Hardware-Dependent)

Expansion slots are probed dynamically at runtime via `mosaico_module_mgr` and `mosaico_board_subboard_get_instance()` (`main/hw/mp_subboards_esp.c`). Apps degrade gracefully when modules are detached:

- **Left-Slot Camera Module**: Hot-plug detected with wrong-slot guidance; enables live OV3640 / SC101IOT DVP preview, dual BMM150 magnetic flip-lens selfie mirroring, motion sentry, live color picker, NAND JPEG photo capture, and one-tap XiaoZhi cloud vision recognition.
- **Right-Slot Interaction Module**: Auto-detected for ambient lux auto-brightness, 6-LED WS2812 RGB lighting sync, PIR presence sensing, 38 kHz NEC IR remote transmission, and handheld `270°` `L/R` mechanical controls across arcade games.
- **Joystick Module**: Enumerated automatically when plugged into either subboard slot.

## Host Simulation and Testing

All core UI, shell navigation, MCP tools, DSP routines, persistent store validation, and all 43 applications compile natively on macOS/Linux with AddressSanitizer and UndefinedBehaviorSanitizer (`ASan + UBSan`).

### 1. Build and Run Host CTest Suite

Host builds require `zlib`, `freetype`, and `opus` development libraries (e.g., `brew install freetype opus` on macOS, or `sudo apt install zlib1g-dev libfreetype-dev libopus-dev` on Debian/Ubuntu).

```sh
cmake -S tests/sim -B build_sim
cmake --build build_sim -j
ctest --test-dir build_sim --output-on-failure --no-tests=error
```

To include SDK automation tests, pass `-DMOSAICO_IDEA_SDK_ROOT=/path/to/mosaico-idea-sdk` or set `MOSAICO_IDEA_SDK_ROOT`.

The CMake build produces 20 `ASan + UBSan` CTest suites (all run strictly offline via `MP_NET_OFFLINE_TEST=1`):
- `product_adapter` & `mosaico_pocket`: ABI v3 manifest contract, shell, MCP catalog, DSP, storage, and 43-app tests.
- `component_cube` & `component_supercar`: 3D Rubik's Cube and Aero GT / Orbit transforming robot, voice, and MCP pose tests.
- `component_badge`, `component_radio`, `component_undercover`, `component_nettest`, & `component_netease`: Badge/layout sorter/ESP-NOW swap & NAND wipe, Radio catalog/SSRF filter/stream audio & background controls, Undercover rules & ESP-NOW loopback, Speed Test throughput math & 4-digit PIN lock, and NetEase WEAPI/EAPI crypto, QR/LRC parsers, and background playback tests.
- `vibe_settings`, `timezone`, `live_feeds`, `notifications`, `media_transfer`, `camera_vision`, and `photo_lfs`: Vibe settings/reset guards, timezone catalog/POSIX/JSON/world-clock, live IP-geo/Open-Meteo/FR24/`adsb.fi` parsers and offline app smoke checks, notification center, QR/BLE transfer, camera vision/motion, and NAND LittleFS photo persistence.
- `aquarium_motion`, `garden_growth`, `bilibili_accounts`, `standalone_shim`, and `care_automation`: Fish motion/growth, flower collection, Bilibili fan history/offline cache, standalone ABI v3 / ISO/IEC 18004 QR host shim, and framework automations.
- `tests/sim/test_host_e2e.py`: End-to-end host integration check (manifest/catalog generation, headless PPM render, live `sim/web_server.py` HTTP API & security guards, real QR decode, and build-patch idempotency).
- `mp_sim_headless`: Headless 480x480 visual verification renderer.
- `libmp_pocket_sim.{dylib,so}`: Shared library driving the interactive browser simulator.

### 2. Run the Interactive Web Simulator

After building `build_sim`, launch the local browser simulator (requires Python 3 and Pillow):

For Chinese text, set `MOSAICO_SYSTEM_FONT` to override with a `.otf`, `.ttf`, `.ttc`, or `.gspb` font file (otherwise a system CJK font is auto-detected).

```sh
python3 sim/web_server.py 8765
```

Open `http://127.0.0.1:8765` in a browser to interact with the 480x480 touchscreen, physical `AI` and `BOOT` bezel keys, simulated IMU/lux sensors, and XiaoZhi voice/MCP query input.

## ESP32-S31 Firmware Build and Deployment

### Prerequisites

- **ESP-IDF 6.2** (target `esp32s31`; development builds tested with `v6.1-dev-8142-g188e3e55bb2`)
- **Mosaico IDEA SDK** (`mosaico-idea-sdk`, `>=0.9.0`, ABI v3, scaffold revision 5) with its `esp-mosaico-utils` submodule initialized. Source the ESP-IDF environment and point `MOSAICO_IDEA_SDK_ROOT` to your local SDK checkout (or place it at `third_party/mosaico-idea-sdk`).

Pocket applies its runtime, display, camera, and voice patches only to build-private copies under the build directory; shared ESP-IDF and SDK source files remain unchanged.

### Local build and validation

```sh
export MOSAICO_IDEA_SDK_ROOT="/path/to/mosaico-idea-sdk"
idf.py -B build_esp32s31 -DIDF_TARGET=esp32s31 \
  -DMOSAICO_IDEA_SDK_ROOT="$MOSAICO_IDEA_SDK_ROOT" \
  -DMOSAICO_DEVELOPMENT_EXTERNAL_SDK=ON build system-update-bundle
python3 "$MOSAICO_IDEA_SDK_ROOT/tools/verify_sdkconfig.py" \
  --allow-product-nimble build_esp32s31/config/sdkconfig.h
python3 "$MOSAICO_IDEA_SDK_ROOT/tools/check_product_budget.py" \
  --manifest product.json \
  --app-bin build_esp32s31/mosaico_mosaico_pocket.bin \
  --map build_esp32s31/mosaico_mosaico_pocket.map \
  --asset-bin build_esp32s31/mmap_build/mosaico-product-assets/product_assets/product_assets.bin
python3 "$MOSAICO_IDEA_SDK_ROOT/tools/verify_product_version_metadata.py" .
```

Or run the all-in-one wrapper `python3 tools/pocket.py check` (runs all 20 host tests, incremental ESP32-S31 build, sdkconfig/budget gates, and release bundle validation without touching USB). Add `--release-gate` to `verify_product_version_metadata.py` on a committed revision. A public release also requires `verify_product_baseline.py` and `test_product_firmware_release.sh` with a pinned framework.

### Retained Recovery updates

The app runs in `ota_0`; keep Recovery intact in `vibe_mode`. Run `python3 tools/prepare_vibe_bundle.py` (defaults to `--min-recovery 0.3.0`) to validate the partition layout, application, and component hashes and emit the unified release `.irisfw` compatible with Vibe Mode `0.3.0` and newer. Flash only through the ESP-Iris Gateway wrapper by passing your own board's identity:

```sh
export POCKET_DEVICE_ID="<HEX_DEVICE_ID>"
export POCKET_ENDPOINT="<USB_ENDPOINT>"
python3 tools/pocket.py status
python3 tools/pocket.py flash
```

(You can also pass `--device-id` and `--endpoint` directly; append `--app-only` to update `ota_0` only when data partitions are unchanged.) **Never** use raw `idf.py flash` or `erase-flash`.

## Resource Budgets

Declared in [`product.json`](./product.json) (16 MiB Flash `mosaico-retained-test-2m-v2` layout):

| Resource | Estimate | Hard Budget |
| --- | ---: | ---: |
| Firmware Flash (`ota_0`) | 6,150,000 B (5.87 MiB) | 11,206,656 B (10.69 MiB) |
| Static Internal RAM | 272,000 B (265.6 KiB) | 294,912 B (288.0 KiB) |
| PSRAM Working Footprint | 7,500,000 B (7.15 MiB) | 8,388,608 B (8.00 MiB) |
| Product Asset Partition | 790,000 B (771.5 KiB) | 1,572,864 B (1.50 MiB) |

The `font` partition (`0xd20000`, `1,441,792 B` / `1.375 MiB`) stores the subsetted `Noto Sans CJK SC Medium` OTF (SIL OFL 1.1; `1,277,816 B`, 6,446 glyphs covering 6,457 of the 6,653 conversation codepoints alongside a tiny embedded `GSPZ` fallback for the remaining 194 symbols and ASCII), and `product_assets` (`0xe80000`, `1,572,864 B` / `1.50 MiB`) stores compressed `MPFZ` fortune, Opus `ORV3` voice, and `VIC3` icon packs.

## Asset Regeneration Tools

Embedded font and icon C tables are checked in so standard builds require no external design assets. To regenerate them:

- **Fonts (`tools/gen_fonts.py`)**: Build the ESP32-S31 firmware first to supply the shared system font or set `MOSAICO_SYSTEM_FONT` to its `.gspb` path. Requires `fontTools`, `brotli`, and `Pillow` (see [`requirements.txt`](./requirements.txt)), Latin WOFF2 files (`Archivo-Extended-Variable-latin.woff2`, `Inter-Variable-latin.woff2`), and a SIL OFL 1.1 `NotoSansCJK` font file:
  ```sh
  MOSAICO_UI_FONTS=/path/to/mosaico-ui-fonts \
  MOSAICO_CJK_FONT=/path/to/NotoSansCJK.ttc \
  python3 tools/gen_fonts.py
  ```
- **Icons (`tools/gen_icons.py`)**: Requires `Pillow`, official ESP-Mosaico UI icons in `MOSAICO_UI_ICONS_DIR` (defaults to `tools/icons_official`), and original icons in `tools/icons_src`:
  ```sh
  MOSAICO_UI_ICONS_DIR=/path/to/mosaico-ui-app-icons \
  MOSAICO_ICON_STAGING_DIR=./build_icons \
  python3 tools/gen_icons.py
  ```

## Privacy, Network Endpoints & Disclaimers

When connected to Wi-Fi, specific features contact external services directly (no telemetry is collected by Mosaico Pocket itself):

| Feature | Endpoints / Transport | Notes |
| --- | --- | --- |
| Auto Time Zone & Location | `ipwho.is`, `api.ip.sb`, `get.geojs.io`, `api.ipapi.is` (HTTPS) | Ordered fallback by outbound IP. Automatic time-zone updates stop when a manual zone is picked in **Settings → Time Zone**; opening **Weather Earth** or **Flight Radar** may still request coarse city-level coordinates (`latitude`/`longitude`) without overwriting a manual zone. |
| Weather Earth | `api.open-meteo.com`, `air-quality-api.open-meteo.com` (HTTPS) | Live current conditions, 12-hour forecast, cloud cover, US AQI, and UV index (15-minute cache per slot). The globe's procedural cloud overlay is scaled by live `cloud_cover` (raw NOAA GOES imagery is omitted because it requires ~12.5 MiB PSRAM and only covers the Americas/Pacific). |
| Flight Radar | `data-cloud.flightradar24.com`, `opendata.adsb.fi` (HTTPS) | Unofficial public Flightradar24 web feed (no credentials; personal/educational reference) with `adsb.fi` v3 opendata fallback (15-second refresh, 60-second stale window, up to 16 nearest airborne aircraft). No fictional aircraft or route percentages are generated when offline or empty. |
| Fan Counter | `api.bilibili.com` (HTTPS) | Queries public follower counts for the configured UIDs (two presets + optional user UID). |
| Markets | `qt.gtimg.cn`, `web.ifzq.gtimg.cn`, `smartbox.gtimg.cn` (HTTPS) | Public quote, intraday chart, and symbol/name search feeds (Tencent). |
| Camera AI Vision | Request-scoped XiaoZhi `explain_url` (HTTPS) | Sends a single JPEG frame only on explicit user/tool request; blocks `localhost`, `*.local`, literal IPv6, and private/loopback/link-local literal IPv4 addresses. |
| Photo Vault Transfer | Local Wi-Fi HTTP (`:8088`), temporary WPA2-PSK AP hotspot, or BLE 5.0 GATT | **Local only** (no cloud relay). Must be started on-device; remote MCP auto-start is disabled. **BLE GATT transfer is currently unauthenticated and unencrypted**—see [`SECURITY.md`](./SECURITY.md). |
| City Radio | `de1` / `fi1` / `at1.api.radio-browser.info` (HTTPS) + user-selected public MP3 streams | Fetches `codec=MP3` listings only and blocks private/loopback/IPv6/`.local` hosts (including after redirects). Respects **Settings → Privacy & Lock → Hide Location**. |
| NetEase Cloud Music | `music.163.com`, `interfacepc.music.163.com`, `*.126.net`, and fallback `lrclib.net` (HTTPS) | Direct Wi-Fi playback only (no BT); contacted only on explicit QR login or playback. Session cookies stay in local NVS and are never exposed over MCP; falls back to `lrclib.net` when NetEase lacks synced lyrics. |
| Speed Test | `speed.cloudflare.com`, `cachefly.cachefly.net`, `connectivitycheck.platform.hicloud.com`, `api.open-meteo.com`, `de1.api.radio-browser.info` | Runs only on explicit user tap. Cloudflare runs download + upload (≤512 KiB); CacheFly runs download only. |
| Badge / Undercover | **ESP-NOW** (Pocket ↔ Pocket broadcast, 6 Mbps) + reused local HTTP portal (`:8088` / hotspot) | **Local only** (no private server). Multi-Pocket play/swap uses ESP-NOW (follows STA channel when associated; offline default CH 6); phone browser editing, desktop sorting, and room join use local HTTP + QR. |

- **Sensor & RF Scope**: **Signal Radar** reads real Wi-Fi scan records (SSID, BSSID, RSSI, channel, security) via a build-private tap on the framework scan handler (`tools/build_patches/patch_wifi_scan_tap.py`), and performs real on-demand BLE Observer scanning (`ble_gap_disc`, bounded 60 ms / 100 ms duty cycle, sharing the NimBLE host on Core 0 and pausing automatically during an active GATT transfer). Because the single-antenna hardware cannot measure RF angle of arrival (AoA), blips use a deterministic hashed bearing and log-distance RSSI estimate (labeled `EST`). The Spectrum tab displays Wi-Fi channels 1–13 only because BLE advertising hops across channels 37/38/39 without exposing per-packet RF channel metadata. **Environment Meters**, **Acoustic Scope**, and **Tuner** render real microphone DSP data only and display idle/zero states when silent.
- **Third-Party Free-Tier Services**: The public IP geolocation, Open-Meteo, Flightradar24, `adsb.fi`, Bilibili, and market endpoints above are operated by independent third parties and may impose rate limits or non-commercial free-tier terms (see [`THIRD_PARTY_LICENSES.md`](./THIRD_PARTY_LICENSES.md)).
- **No Investment Advice**: Market quotes, charts, and weather data are provided for informational display only and do not constitute financial, investment, or professional advice.
- **Entertainment Only**: **Daily Fortune** (Guan Di lots, Tarot, Astrology, Book of Answers, JiaoBei) and **Decision Wheel** rely on preset cultural text and local pseudo-random selection for casual entertainment only; they are not predictive and should not be used for real-world decisions.

## Documentation and Links

| Document / Resource | Purpose |
| --- | --- |
| [Simplified Chinese README](./README_CN.md) | Complete Chinese overview, controls, and build instructions |
| [Reusable Components Index](./components/README.md) | Overview of `mosaico_module_mgr`, `mosaico_module_camera`, and `mp_vision_cam` |
| [Changelog](./CHANGELOG.md) | Full release history across firmware versions |
| [Mosaico Ideas Listing Copy](./website/README.md) | Chinese product page copy and cover assets for `mosaico.ai` |
| [Mosaico Ideas Release Notes](./website/CHANGELOG.md) | Chinese release notes published on `mosaico.ai` |
| [BLE Transfer Companion Web Tool](./tools/pocket_ble_transfer.html) | Offline Web Bluetooth tool for downloading photos and recordings |
| [Phone transfer](./tools/pocket_link/README.md) | Scan to save a photo or recording in the phone browser, or send files from iPhone and Android |
| [License](./LICENSE), [NOTICE](./NOTICE) & [Third-Party Notices](./THIRD_PARTY_LICENSES.md) | Apache-2.0 source license, §4(d) notices, and complete third-party attributions |
| [Security Policy](./SECURITY.md) & [Contributing](./CONTRIBUTING.md) | Vulnerability reporting, BLE/transfer threat model, and contribution workflow |
| [ESP-Mosaico Platform](https://mosaico.ai) & [Developer Guide](https://mosaico.ai/en/guide/develop) | Official Mosaico Ideas catalog and publishing guide |

## License and Third-Party Notices

- Project source code is licensed under the **Apache License, Version 2.0** — see [`LICENSE`](./LICENSE) and [`NOTICE`](./NOTICE).
- Embedded glyph bitmaps (`main/generated/mp_fonts_data.h`, `main/generated/mp_fonts_data.c`) are derived from Noto Sans CJK SC, Archivo Extended, and Inter, and `assets/fortune_pack.bin` embeds Zodiac Fonts and Source Han Sans SC glyphs — all under the **SIL Open Font License Version 1.1** (`OFL-1.1`).
- Binary product asset packs `assets/vibe_icons.bin` and `assets/orbit_hello.bin` (AI-generated bilingual TTS) and the signed iPhone shortcut under `tools/pocket_link/shortcuts/` are documented with their provenance and terms in [`THIRD_PARTY_LICENSES.md`](./THIRD_PARTY_LICENSES.md).
- Linked firmware builds also depend on external components including **ESP-GSP** / `esp_audio_codec` (**Espressif Modified MIT**), `esp_video` / `esp-sr` / `esp_new_jpeg` (**ESPRESSIF MIT**), **FreeType** (**FTL / GPLv2**), `littlefs` (BSD-3-Clause), `joltwallet/littlefs` (MIT), `dhara` (ISC), and Bosch sensor SDKs (BSD-3-Clause). Complete notices, NASA Blue Marble terms ([`LICENSES/LicenseRef-NASA-Public-Domain.txt`](./LICENSES/LicenseRef-NASA-Public-Domain.txt)), and [`device/OFL-NotoSansCJK.txt`](./device/OFL-NotoSansCJK.txt) are listed in [`THIRD_PARTY_LICENSES.md`](./THIRD_PARTY_LICENSES.md).
