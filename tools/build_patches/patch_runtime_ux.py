#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Generate build-private mosaico_core runtime UX patches for Mosaico Pocket."""
import argparse
import hashlib
from pathlib import Path

SETUP_VOICE_SHA256S = {
    '14be4f330475b344cda5ee861d1b51d3086b7d295d1b3cb550f851edec7aa41e',
    # 8.3.0 removed the activation language toggle and kept the setup API.
    'cabf0f8a445e380298197b24cbbc3230d8bdfb3aa8bae3d8b4ec382e04db9277',
    # Setup cleanup removed the unused pending predicate.
    'dc264d4bf86da226ef7e2bdd6334cc94fba2c990ab74013422365d0a04ee247d',
}
VOICE_SHA256S = {
    *SETUP_VOICE_SHA256S,
    '25685e7d5f68175d2a0f4e25370b11b48d30ec4652c56f3b1ad25a68a58ef92a',
    '717ef0302fa6f8f373673185b7e851f453a48c3c54e6e4fab07dc1a429ed1f38',
    '4d9145abe70bb44af0aa392b87d225477005e30c27dad6dd59f176199b70fbe3',
    'adb7b8544a252ea1f9eba53698e42210659162cc35e3b5acc1253595486409fa',
    'be73481ada6e15f7b42afb7c1e70d49f8aa1b4dfc9dbf2700712e7cc052efe2d',
}
BOOT_PROV_SHA256 = '4533b08511a081b80325a8b067d4e717dc19e6301c5a71b5062f663bbb191059'
PANEL_SHA256 = 'a0d52d2918e7c38d55355a6a16d54d1ce3b3d27bb9d597356c9f45ba618e0d9c'
RUNTIME_SHA256 = 'ce78708a536a89e5f9ff5cc27c1328c4b2882ca9e5a4256ba16539d200c97571'
GESTURE_SHA256 = '014842ed6ae0213e15c592213d032da7894664e9cc0af3257198ae54423bfd26'


def replace_once(text: str, before: str, after: str, label: str) -> str:
    count = text.count(before)
    if count != 1:
        raise ValueError(f'runtime UX anchor mismatch for {label} (matches={count})')
    return text.replace(before, after, 1)


def patch_voice(source: bytes) -> str:
    digest = hashlib.sha256(source).hexdigest()
    if digest not in VOICE_SHA256S:
        raise ValueError(f'mosaico_runtime_voice.c changed (sha256={digest})')
    text = source.decode()
    if not text.endswith('\n'):
        text += '\n'
    text += '''
/* Build-private Mosaico Pocket voice runtime bridges (mosaico_* namespace). */
bool mosaico_pocket_rt_open_voice_activation(void);
bool mosaico_pocket_rt_start_voice_handsfree(void);
bool mosaico_pocket_rt_voice_overlay_active(void);
bool mosaico_pocket_rt_cancel_voice(void);

bool mosaico_pocket_rt_open_voice_activation(void) {
  runtime_voice_activation_open();
  return true;
}

bool mosaico_pocket_rt_start_voice_handsfree(void) {
  if (R.st.off || R.st.boot_stage || R.st.panel_open) return false;
  runtime_voice_handsfree_begin(runtime_now());
  return true;
}

bool mosaico_pocket_rt_voice_overlay_active(void) {
  return runtime_voice_overlay_visible() || runtime_voice_activation_visible();
}

bool mosaico_pocket_rt_cancel_voice(void) {
  bool cancelled = mosaico_rt_product_voice_interrupt() || voice_cancel_turn(false);
  if (!cancelled) {
    /* Also clear any passive follow-up window sitting in board_voice_turn.c */
    mosaico_hw_voice_cancel();
  }
  return true;
}
'''
    if digest in SETUP_VOICE_SHA256S:
        text = replace_once(text, '  runtime_voice_activation_open();\n  return true;',
                            '  return mosaico_rt_setup_open(MOSAICO_SETUP_XIAOZHI);',
                            'voice_setup_page')
    return text


def patch_text_prompt(source: bytes) -> str:
    digest = hashlib.sha256(source).hexdigest()
    if digest != '925d1b51de5c22a3018327235eb76513a1860b2bee449dfe2614e016f841ab33':
        raise ValueError(f'mosaico_voice_session.c changed (sha256={digest})')
    # A text prompt already has a transcript. Keep the normal bounded reply and MCP
    # deadlines, but do not time it out as a silent microphone recording.
    anchor = '    mosaico_voice_response_await_reply(ctx->response,\n' \
             '                                      esp_timer_get_time(), true);\n'
    return replace_once(source.decode(), anchor,
                        anchor + '    mosaico_voice_response_receipt_finished(ctx->response);\n',
                        'text_prompt_no_stt_receipt')


def patch_boot_prov(source: bytes) -> str:
    digest = hashlib.sha256(source).hexdigest()
    if digest == 'd8874af86d470f0b82f0a693a410d5bbec84a1479b2193e278cbc784aafe0e41':
        # The new runtime ends provisioning directly and opens binding on demand.
        return source.decode()
    if digest != BOOT_PROV_SHA256:
        raise ValueError(f'mosaico_runtime_boot_prov.c changed (sha256={digest})')
    text = source.decode()
    text = replace_once(
        text,
        '    if (R.prov_from_panel || R.product_managed_startup) {\n'
        '      /* A completed Wi-Fi setup continues into XiaoZhi binding even after an\n'
        '       * earlier "Link later"; leaving setup with Back keeps that choice. */\n'
        '      if (R.prov_from_panel) runtime_voice_activation_resume();\n'
        '      boot_end(now);\n',
        '    if (R.prov_from_panel || R.product_managed_startup) {\n'
        '      /* A completed Wi-Fi setup continues into XiaoZhi binding even after an\n'
        '       * earlier "Link later"; leaving setup with Back keeps that choice. */\n'
        '      runtime_voice_activation_resume();\n'
        '      boot_end(now);\n',
        'boot_prov_resume_activation',
    )
    return text


def patch_panel(source: bytes) -> str:
    digest = hashlib.sha256(source).hexdigest()
    if digest not in (PANEL_SHA256, '1a241fa57c2779e0c00bffefcde7d750fd246e742e01c63f228f543f978ce294',
                      '69c29567afe92a3d32807388d1a88ef191597b00285eb620f255573c23305d52'):
        raise ValueError(f'mosaico_runtime_panel.c changed (sha256={digest})')
    text = source.decode()
    text = replace_once(
        text,
        '  mosaico_ui_panel_pullable(!chrome_guide_visible() &&\n'
        '                            !runtime_voice_activation_visible() &&\n'
        '                            !runtime_pairing_visible());\n',
        '  mosaico_ui_panel_pullable(!chrome_guide_visible() &&\n'
        '                            !runtime_voice_activation_visible() &&\n'
        '                            !runtime_pairing_visible() &&\n'
        '                            !runtime_product_modal());\n',
        'panel_pullable_modal_guard',
    )
    return text


def patch_runtime(source: bytes) -> str:
    digest = hashlib.sha256(source).hexdigest()
    if digest not in (RUNTIME_SHA256, '59aa6cb6941ea7d69c13d18853b0d129b1a0a493b05e75f977aaa75abfb02e23',
                      '348c765958c24ac390c97894c7f5be71c02b2e470e99c2eda75bfa0f2e8bda0e',
                      'e20d1b1c52a0adb1fdd3228abd14765a57310ce6501394ec41786ca1fe3160d3'):
        raise ValueError(f'mosaico_runtime.c changed (sha256={digest})')
    text = source.decode()
    text = replace_once(
        text,
        'static void setting_feedback(bool volume) {\n'
        '  if (!R.ad || !R.hud_ready || R.st.off || R.st.boot_stage) return;\n'
        '  chrome_panel_refresh();\n'
        '  /* The settings slider already supplies a live value; keep it unobscured. */\n',
        'static void setting_feedback(bool volume) {\n'
        '  if (!R.ad || !R.hud_ready || R.st.off || R.st.boot_stage) return;\n'
        '  chrome_panel_refresh();\n'
        '  if (runtime_product_modal()) return;\n'
        '  /* The settings slider already supplies a live value; keep it unobscured. */\n',
        'runtime_setting_feedback_modal_guard',
    )
    if not text.endswith('\n'):
        text += '\n'
    text += '''
/* Build-private Mosaico Pocket system runtime bridges (mosaico_* namespace). */
bool mosaico_pocket_rt_power(bool *external);
bool mosaico_pocket_rt_power(bool *external) {
  if (!s_runtime.external_power_known) return false;
  *external = s_runtime.external_power;
  return true;
}

void mosaico_pocket_rt_set_language(bool lang_en);
/* Pocket appends its own 2-minute choice without changing the SDK enum ABI. */
bool mosaico_pocket_rt_set_two_minutes(void);
bool mosaico_pocket_rt_set_two_minutes(void) {
  if (!product_idle_sleep_user_configurable()) return false;
  if (R.st.idle_sleep_minutes != 2u) {
    R.st.idle_sleep_minutes = 2u;
    R.last_activity_ms = runtime_now();
    persist_later(R.last_activity_ms);
    chrome_panel_refresh();
  }
  return true;
}
void mosaico_pocket_rt_factory_reset(void);

void mosaico_pocket_rt_set_language(bool lang_en) {
  ch_language_select(lang_en);
}

void mosaico_pocket_rt_factory_reset(void) {
  mosaico_hw_factory_reset();
}
'''
    return text


def patch_state_blob(source: bytes) -> str:
    text = source.decode()
    check = "sleep == 1u || sleep == 5u"
    if text.count(check) != 2:
        raise ValueError("Unexpected state blob sleep validation")
    return text.replace(check, "sleep == 1u || sleep == 2u || sleep == 5u")


def patch_vibe(source: bytes) -> str:
    text = replace_once(source.decode(), "if (minutes == 1u) return 60u;",
                        "if (minutes == 1u) return 60u;\n    if (minutes == 2u) return 120u;",
                        "Vibe timeout export")
    text = replace_once(text, "if (seconds == 180u || seconds == 300u) return 5u;",
                        "if (seconds == 120u || seconds == 180u) return 2u;\n    if (seconds == 300u) return 5u;",
                        "Vibe timeout import")
    # Use the existing shutdown worker, after network and store owners stop.
    # A durable marker lets Recovery finish the four-namespace cleanup.
    return replace_once(text, """    esp_err_t err = clear_shared_preferences();
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_flash_deinit();
    if (err != ESP_OK) {
        return err;
    }
    return nvs_flash_erase();""", """    extern esp_err_t mp_vibe_prepare_reset(void);
    esp_err_t err = mp_vibe_prepare_reset();
    if (err != ESP_OK) return err;
    return clear_shared_preferences();""", "scoped Vibe factory reset")


def patch_board_store(source: bytes) -> str:
    """Store product state (`pXXXXXXXX`) inside the single unified `mosaico` NVS
    namespace with one-time power-safe migration from legacy `mosaico_product`."""
    text = replace_once(
        source.decode(),
        '#define PRODUCT_NS    "mosaico_product"',
        '#define PRODUCT_NS        "mosaico"\n#define LEGACY_PRODUCT_NS "mosaico_product"',
        "unified product NVS namespace",
    )
    text = replace_once(
        text,
        """    nvs_handle_t handle;
    if (nvs_open(PRODUCT_NS, NVS_READONLY, &handle) == ESP_OK) {""",
        """    nvs_handle_t handle;
    bool migrate_legacy_copy = false;
    for (int ns_pass = 0; ns_pass < 2 && !restored; ++ns_pass) {
        const char *ns_name = ns_pass == 0 ? PRODUCT_NS : LEGACY_PRODUCT_NS;
        if (nvs_open(ns_name, NVS_READONLY, &handle) != ESP_OK) continue;""",
        "product NVS fallback loop open",
    )
    text = replace_once(
        text,
        """            heap_caps_free(blob);
        }
        nvs_close(handle);
    }""",
        """            if (blob != NULL && ns_pass == 1 && restored) {
                nvs_handle_t dst;
                if (nvs_open(PRODUCT_NS, NVS_READWRITE, &dst) == ESP_OK) {
                    if (nvs_set_blob(dst, product_key, blob, blob_size) == ESP_OK &&
                        nvs_commit(dst) == ESP_OK) {
                        migrate_legacy_copy = true;
                    }
                    nvs_close(dst);
                }
            }
            heap_caps_free(blob);
        }
        nvs_close(handle);
    }
    if (migrate_legacy_copy && nvs_open(LEGACY_PRODUCT_NS, NVS_READWRITE, &handle) == ESP_OK) {
        (void)nvs_erase_key(handle, product_key);
        (void)nvs_commit(handle);
        nvs_close(handle);
    }""",
        "product NVS fallback loop migrate",
    )
    return text


def patch_camera_session(source: bytes) -> str:
    """Publish only a session-scoped initialize capability for local button taps."""
    text = replace_once(source.decode(), "    char vision_connection_id[32];",
                       "    uint32_t pocket_vision_ticket;\n    char vision_connection_id[32];", "vision ticket")
    anchor = "static void finish_mcp_request(void *ctx, uint32_t generation)"
    helper = Path(__file__).with_name("camera_session.inc").read_text()
    text = replace_once(text, anchor, helper + "\n" + anchor, "vision session reader")
    # The sole writer is the MCP worker. Withhold the ticket until all fields
    # are stable, including when the same connection is re-initialized.
    text = replace_once(text, "    if (strcmp(chat->vision_connection_id, routing_session)) {",
                        """    if (strcmp(chat->vision_connection_id, routing_session)) {
        pocket_vision_invalidate(chat);""", "route change")
    text = replace_once(text, "        memset(&chat->vision, 0, sizeof chat->vision);",
                        """        pocket_vision_invalidate(chat);
        memset(&chat->vision, 0, sizeof chat->vision);""", "refresh")
    return replace_once(text, "        esp_xiaozhi_chat_note_vision(chat, request);",
                        """        esp_xiaozhi_chat_note_vision(chat, request);
        pocket_vision_publish(chat);""", "initialized vision")


def patch_gesture(source: bytes) -> str:
    digest = hashlib.sha256(source).hexdigest()
    if digest not in (GESTURE_SHA256, 'b7e4f8f4f45340d2b2ee7d2354c326824c9a1e604d3c52ffb236ba01682fb0e5',
                      'd9a437960cd8fe3661f816212d6347ce141e5983e2fe34310db9fdd2300fba0c'):
        raise ValueError(f'mosaico_runtime_gesture.c changed (sha256={digest})')
    text = source.decode()
    text = replace_once(
        text,
        '    if (y >= MOSAICO_SPEC_HOME_ORIGIN_Y) chrome_homebar_show(now);\n',
        '    if (y >= MOSAICO_SPEC_HOME_ORIGIN_Y && !runtime_product_modal()) chrome_homebar_show(now);\n',
        'gesture_homebar_modal_guard',
    )
    text = replace_once(
        text,
        '    gest_t dec = kinds[mosaico_interaction_classify(s_gesture.x0, s_gesture.y0,\n'
        '        dx, dy, runtime_product_modal(), R.st.panel_open)];\n',
        '    gest_t dec = kinds[mosaico_interaction_classify(s_gesture.x0, s_gesture.y0,\n'
        '        dx, dy, runtime_product_modal(), R.st.panel_open)];\n'
        '    if (runtime_product_modal() && !R.st.panel_open && (dec == G_HOME || dec == G_NATIVE_PANEL)) dec = G_CONTENT;\n',
        'gesture_classify_modal_guard',
    )
    return text


def patch_scheduler(source: bytes) -> str:
    """Mirror only confirmed deliveries on the serialized runtime thread."""
    s = source.decode()
    anchor = '#include "mosaico_scheduler_internal.h"'
    s = replace_once(s, anchor, anchor + '\nextern void mp_scheduler_delivered(uint32_t id, const char *text);', 'notice_decl')
    for message, key, execute in (('s_timer_text', '0', 'false'),
                                  ('reminder->text', 'reminder->id', 'reminder->execute')):
        for call in (f'if (mosaico_rt_reminder_announce({message}, {execute})) {{',
                     f'mosaico_rt_toast({message});'):
            indent = " " * (12 if call.startswith("if") else 16)
            s = replace_once(s, call, call + f'\n{indent}mp_scheduler_delivered({key}, {message});', call)
    return s


PATCHERS = {
    'scheduler': patch_scheduler,
    'voice': patch_voice,
    'text_prompt': patch_text_prompt,
    'boot_prov': patch_boot_prov,
    'panel': patch_panel,
    'runtime': patch_runtime,
    'state_blob': patch_state_blob,
    'vibe': patch_vibe,
    'board_store': patch_board_store,
    'camera_session': patch_camera_session,
    'gesture': patch_gesture,
}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--kind', choices=sorted(PATCHERS), required=True)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    try:
        result = PATCHERS[args.kind](args.source.read_bytes())
    except ValueError as error:
        parser.error(str(error))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    if not args.output.exists() or args.output.read_text() != result:
        args.output.write_text(result)


if __name__ == '__main__':
    main()
