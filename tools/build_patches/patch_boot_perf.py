#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Build-private ESP-GSP boot-latency patches for Mosaico Pocket.

1. mosaico_core/src/gsp/mosaico_gsp_device_start.c:
   - Set config.disable_bundle_crc = true so GSP skips redundant whole-GSPB and
     nested GSB/GRB/GFB CRC32 checks on every boot (including the 3.7 MB `font`
     partition). Structural/alignment/bounds/version validation stays enabled;
     both `ota_0` and `font` are SHA256-verified at install time (and `ota_0` is
     verified by the bootloader on boot), matching mosaico_gsp_conversation_font.c.
   - Add mosaico_gsp_ui_start_prepared() backed by esp_gsp_esp_lcd_start_prepared()
     so mosaico_gsp_ui_init() and product startup run on the render task before
     GSP presents its first frame (eliminating the empty-scene blank flash and
     the post-start timer delay).
2. mosaico_core/src/gsp/mosaico_gsp_runtime_entry.c:
   - Add mosaico_gsp_runtime_start_prepared() to register callbacks/timers and
     execute runtime_init_product_checked() + initial input-ownership sync right
     inside the prepare callback on the render task.
3. mosaico_board/src/board_start_gsp.c:
   - Start GSP via mosaico_gsp_ui_start_prepared() and bind the runtime inside
     its prepare callback so the very first frame presented on CO5300 is Home.
"""

from __future__ import annotations

import argparse
import hashlib
from pathlib import Path

GSP_DEVICE_START_SHA256 = "e83eb64f4e499720ed0628dcf6cebda1ae0bc8cf992fd9893acdade57d2b4437"
GSP_RUNTIME_ENTRY_SHA256 = "fe0a2d86ade6ecac5c2708d59b969f6e3026773a21a0610f122302a3cb09cbf2"
BOARD_START_GSP_SHA256 = "1ccc9d9eead900234380a18c3609294dcc4736a5f41150d732035e30d6e4d2e7"


def _verify_sha256(data: bytes, expected: str, label: str) -> None:
    actual = hashlib.sha256(data).hexdigest()
    if actual != expected:
        raise SystemExit(
            f"patch_boot_perf.py: {label} SHA256 mismatch: expected {expected}, got {actual}"
        )


def _replace_once(text: str, old: str, new: str, label: str) -> str:
    count = text.count(old)
    if count != 1:
        raise SystemExit(
            f"patch_boot_perf.py: expected exactly 1 match for {label}, found {count}"
        )
    return text.replace(old, new, 1)


def _patch_device_start(text: str) -> str:
    old_fn = """esp_err_t mosaico_gsp_ui_start(const esp_gsp_esp_lcd_config_t *lcd, esp_gsp_handle_t *out_ui)
{
    ESP_RETURN_ON_FALSE(lcd != NULL && out_ui != NULL, ESP_ERR_INVALID_ARG, TAG,
                        "display configuration missing");"""
    new_fn = """typedef struct {
    esp_gsp_esp_lcd_prepare_cb_t prepare;
    void *prepare_ctx;
    esp_gsp_err_t ui_err;
    bool called;
} mosaico_gsp_prepare_ctx_t;

#if !MOSAICO_GSP_DEVICE_TEST
static void mosaico_gsp_ui_prepare_cb(esp_gsp_handle_t ui, void *ctx)
{
    mosaico_gsp_prepare_ctx_t *p = (mosaico_gsp_prepare_ctx_t *)ctx;
    p->called = true;
    p->ui_err = mosaico_gsp_ui_init(ui);
    if (p->ui_err == ESP_GSP_OK && p->prepare != NULL) {
        p->prepare(ui, p->prepare_ctx);
    }
}
#endif

esp_err_t mosaico_gsp_ui_start_prepared(const esp_gsp_esp_lcd_config_t *lcd,
                                        esp_gsp_esp_lcd_prepare_cb_t prepare,
                                        void *prepare_ctx,
                                        esp_gsp_handle_t *out_ui);

esp_err_t mosaico_gsp_ui_start_prepared(const esp_gsp_esp_lcd_config_t *lcd,
                                        esp_gsp_esp_lcd_prepare_cb_t prepare,
                                        void *prepare_ctx,
                                        esp_gsp_handle_t *out_ui)
{
    ESP_RETURN_ON_FALSE(lcd != NULL && out_ui != NULL, ESP_ERR_INVALID_ARG, TAG,
                        "display configuration missing");"""
    text = _replace_once(text, old_fn, new_fn, "device_start signature")

    old_cat = "    config.font_catalog = mosaico_gsp_conversation_font_catalog();"
    new_cat = (
        "    config.font_catalog = mosaico_gsp_conversation_font_catalog();\n"
        "    /* Both `ota_0` and `font` are SHA256-verified at install time (and `ota_0` at\n"
        "     * boot). Keep structural/bounds checks and skip redundant per-boot CRC32. */\n"
        "    config.disable_bundle_crc = true;"
    )
    text = _replace_once(text, old_cat, new_cat, "device_start disable_bundle_crc")

    old_tail = """    esp_gsp_handle_t ui = NULL;
    ESP_RETURN_ON_ERROR(esp_gsp_esp_lcd_start(&config, lcd, &ui), TAG,
                        "GSP start (%u-byte bundle%s)", (unsigned)config.bundle_size,
                        config.font_catalog == NULL
                            ? "; the `font` partition holds no conversation font catalog"
                            : "");
#if MOSAICO_GSP_DEVICE_TEST
    ESP_LOGW(TAG, "device-test scene up (%u-byte bundle); the system scene is not shown",
             (unsigned)config.bundle_size);
    *out_ui = ui;
    return ESP_OK;
#endif
    /* The header and the bundle come from one build, so a refusal here is a
     * build defect. The UI keeps running; the board reports the failure. */
    const esp_gsp_err_t err = mosaico_gsp_ui_init(ui);
    ESP_RETURN_ON_FALSE(err == ESP_GSP_OK, ESP_ERR_INVALID_STATE, TAG,
                        "the embedded bundle is not the system scene (0x%x)", (unsigned)err);
    ESP_LOGI(TAG, "system scene up (%u-byte bundle)", (unsigned)config.bundle_size);
    *out_ui = ui;
    return ESP_OK;
}"""
    new_tail = """    esp_gsp_handle_t ui = NULL;
#if MOSAICO_GSP_DEVICE_TEST
    ESP_RETURN_ON_ERROR(esp_gsp_esp_lcd_start_prepared(&config, lcd, prepare, prepare_ctx, &ui), TAG,
                        "GSP start (%u-byte bundle%s)", (unsigned)config.bundle_size,
                        config.font_catalog == NULL
                            ? "; the `font` partition holds no conversation font catalog"
                            : "");
    ESP_LOGW(TAG, "device-test scene up (%u-byte bundle); the system scene is not shown",
             (unsigned)config.bundle_size);
    *out_ui = ui;
    return ESP_OK;
#else
    mosaico_gsp_prepare_ctx_t prep = {
        .prepare = prepare,
        .prepare_ctx = prepare_ctx,
        .ui_err = ESP_GSP_ERR_INVALID_STATE,
        .called = false,
    };
    ESP_RETURN_ON_ERROR(esp_gsp_esp_lcd_start_prepared(&config, lcd, mosaico_gsp_ui_prepare_cb, &prep, &ui), TAG,
                        "GSP start (%u-byte bundle%s)", (unsigned)config.bundle_size,
                        config.font_catalog == NULL
                            ? "; the `font` partition holds no conversation font catalog"
                            : "");
    /* The header and the bundle come from one build, so a refusal here is a
     * build defect. The UI keeps running; the board reports the failure. */
    ESP_RETURN_ON_FALSE(prep.called && prep.ui_err == ESP_GSP_OK, ESP_ERR_INVALID_STATE, TAG,
                        "the embedded bundle is not the system scene (0x%x)", (unsigned)prep.ui_err);
    ESP_LOGI(TAG, "system scene up (%u-byte bundle)", (unsigned)config.bundle_size);
    *out_ui = ui;
    return ESP_OK;
#endif
}

esp_err_t mosaico_gsp_ui_start(const esp_gsp_esp_lcd_config_t *lcd, esp_gsp_handle_t *out_ui)
{
    return mosaico_gsp_ui_start_prepared(lcd, NULL, NULL, out_ui);
}"""
    return _replace_once(text, old_tail, new_tail, "device_start start_prepared")


def _patch_runtime_entry(text: str) -> str:
    old = """  if (err != ESP_GSP_OK && reason) *reason = "GSP refused the runtime's callbacks or its timer";
  return err;
}"""
    new = """  if (err != ESP_GSP_OK && reason) *reason = "GSP refused the runtime's callbacks or its timer";
  return err;
}

esp_gsp_err_t mosaico_gsp_runtime_start_prepared(esp_gsp_handle_t ui,
                                                 const mosaico_product_descriptor_t *product,
                                                 const char **reason);

esp_gsp_err_t mosaico_gsp_runtime_start_prepared(esp_gsp_handle_t ui,
                                                 const mosaico_product_descriptor_t *product,
                                                 const char **reason) {
  const esp_gsp_err_t err = mosaico_gsp_runtime_start(ui, product, reason);
  if (err != ESP_GSP_OK) return err;
  const char *init_reason = NULL;
  if (!runtime_init_product_checked(s.ui, &s.product, &init_reason)) {
    s.failure_reason = init_reason ? init_reason : "runtime initialization failed";
    atomic_store_explicit(&s.failed, true, memory_order_release);
    mosaico_ui_gsp_trace("runtime initialization failed: %s", init_reason ? init_reason : "unknown");
    if (reason) *reason = s.failure_reason;
    return ESP_GSP_ERR_INVALID_STATE;
  }
  atomic_store_explicit(&s.ready, true, memory_order_release);
#ifdef MOSAICO_GSP_COMPOSED_PRODUCT
  mosaico_ui_gsp_report(mosaico_gsp_product_sync_input(
      s.ui, runtime_product_scene_controls_enabled(),
      runtime_product_panel_controls_enabled(), true), "product native input ownership");
#endif
  return ESP_GSP_OK;
}"""
    return _replace_once(text, old, new, "runtime_entry start_prepared")


def _patch_board_start(text: str) -> str:
    old_decl = "static esp_gsp_handle_t s_ui;"
    new_decl = """static esp_gsp_handle_t s_ui;

extern esp_err_t mosaico_gsp_ui_start_prepared(const esp_gsp_esp_lcd_config_t *lcd,
                                               esp_gsp_esp_lcd_prepare_cb_t prepare,
                                               void *prepare_ctx,
                                               esp_gsp_handle_t *out_ui);
extern esp_gsp_err_t mosaico_gsp_runtime_start_prepared(esp_gsp_handle_t ui,
                                                        const mosaico_product_descriptor_t *product,
                                                        const char **reason);

typedef struct {
    const mosaico_product_descriptor_t *product;
    esp_gsp_err_t rt_err;
    const char *reason;
    bool ran;
} board_gsp_prepare_t;

static void board_gsp_prepare_cb(esp_gsp_handle_t ui, void *arg)
{
    board_gsp_prepare_t *prep = arg;
    prep->ran = true;
    prep->rt_err = mosaico_gsp_runtime_start_prepared(ui, prep->product, &prep->reason);
}"""
    text = _replace_once(text, old_decl, new_decl, "board_start decls")

    old_call = """    start->result = mosaico_gsp_ui_start(&start->lcd, &s_ui);
    const int64_t display_ready_us = esp_timer_get_time();
    if (start->result == ESP_OK &&
        mosaico_gsp_runtime_start(s_ui, start->product, &start->reason) != ESP_GSP_OK) {
        start->result = ESP_FAIL;
    }"""
    new_call = """    board_gsp_prepare_t prep = {
        .product = start->product,
        .rt_err = ESP_GSP_ERR_INVALID_STATE,
        .reason = NULL,
        .ran = false,
    };
    start->result = mosaico_gsp_ui_start_prepared(&start->lcd, board_gsp_prepare_cb, &prep, &s_ui);
    const int64_t display_ready_us = esp_timer_get_time();
    if (start->result == ESP_OK && (!prep.ran || prep.rt_err != ESP_GSP_OK)) {
        start->reason = prep.reason;
        start->result = ESP_FAIL;
    }"""
    return _replace_once(text, old_call, new_call, "board_start start_prepared")


PATCHERS = {
    "device_start": (GSP_DEVICE_START_SHA256, _patch_device_start),
    "runtime_entry": (GSP_RUNTIME_ENTRY_SHA256, _patch_runtime_entry),
    "board_start": (BOARD_START_GSP_SHA256, _patch_board_start),
}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kind", choices=sorted(PATCHERS), required=True)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()

    raw = args.source.read_bytes()
    expected_sha, fn = PATCHERS[args.kind]
    _verify_sha256(raw, expected_sha, args.source.name)
    result = fn(raw.decode("utf-8"))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    if not args.output.exists() or args.output.read_text(encoding="utf-8") != result:
        args.output.write_text(result, encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
