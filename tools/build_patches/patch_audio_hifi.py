#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Generate build-private Hi-Fi audio and anti-pop patches for BSP & board_audio."""
import argparse
import hashlib
from pathlib import Path

BSP_AUDIO_SHA256 = '7b9c79dd5485373be498206620017b6ca92febf1b2e9e1b6ad299506b88a0162'
BOARD_AUDIO_SHA256 = '30585ce1050e74f39534a026f4098d5550129b9475a5c4fccb9e07dd83a52b8f'


def replace_once(text: str, before: str, after: str, label: str) -> str:
    count = text.count(before)
    if count != 1:
        raise ValueError(f'audio Hi-Fi anchor mismatch for {label} (matches={count})')
    return text.replace(before, after, 1)


def patch_bsp_audio(source: bytes) -> str:
    digest = hashlib.sha256(source).hexdigest()
    if digest != BSP_AUDIO_SHA256:
        raise ValueError(f'esp-mosaico-bsp onboard/audio.c changed (sha256={digest})')
    text = source.decode()
    text = replace_once(
        text,
        '    config.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;\n'
        '    return config;\n',
        '    config.clk_cfg.clk_src = I2S_CLK_SRC_APLL;\n'
        '    config.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;\n'
        '    return config;\n',
        'bsp_default_i2s_apll',
    )
    text = replace_once(
        text,
        '    audio_codec_i2s_cfg_t data_config = {\n'
        '        .port = I2S_NUM_0,\n'
        '        .tx_handle = s_tx_channel,\n'
        '        .rx_handle = s_rx_channel,\n'
        '    };\n',
        '    audio_codec_i2s_cfg_t data_config = {\n'
        '        .port = I2S_NUM_0,\n'
        '        .tx_handle = s_tx_channel,\n'
        '        .rx_handle = s_rx_channel,\n'
        '        .clk_src = (int)active->clk_cfg.clk_src,\n'
        '    };\n',
        'bsp_data_config_clk_src',
    )
    return text


def patch_board_audio(source: bytes) -> str:
    digest = hashlib.sha256(source).hexdigest()
    if digest != BOARD_AUDIO_SHA256:
        raise ValueError(f'mosaico_board src/board_audio.c changed (sha256={digest})')
    text = source.decode()

    text = replace_once(
        text,
        '#include "bsp/esp-bsp.h"\n'
        '#include "driver/i2s_std.h"\n',
        '#include "bsp/esp-bsp.h"\n'
        '#include "driver/gpio.h"\n'
        '#include "driver/i2s_std.h"\n',
        'board_audio_gpio_include',
    )

    text = replace_once(
        text,
        '#define ES8311_REG_ADC_DATA_SEL 0x44\n'
        '#define ES8311_ADC_DATA_ADCL_DACR 0x58\n',
        '#define ES8311_REG_ADC_DATA_SEL 0x44\n'
        '#define ES8311_ADC_DATA_ADCL_DACR 0x58\n'
        '#define ES8311_REG_DAC_RAMPRATE 0x37\n'
        '#define ES8311_REG_SDP_IN 0x09\n'
        '#define ES8311_REG_SDP_OUT 0x0A\n'
        '#define PA_IDLE_OFF_MS 380u\n',
        'board_audio_es8311_defs',
    )

    text = replace_once(
        text,
        'static esp_codec_dev_vol_map_t s_speaker_volume_map[] = {\n'
        '    { .vol = 0,   .db_value = -50.0f },\n'
        '    { .vol = 10,  .db_value = -36.0f },\n'
        '    { .vol = 20,  .db_value = -26.0f },\n'
        '    { .vol = 40,  .db_value = -16.0f },\n'
        '    { .vol = 60,  .db_value = -10.0f },\n'
        '    { .vol = 80,  .db_value = -5.0f },\n'
        '    { .vol = 100, .db_value = 0.0f },\n'
        '};\n',
        'static esp_codec_dev_vol_map_t s_speaker_volume_map[] = {\n'
        '    { .vol = 0,   .db_value = -95.5f },\n'
        '    { .vol = 10,  .db_value = -35.0f },\n'
        '    { .vol = 20,  .db_value = -26.0f },\n'
        '    { .vol = 40,  .db_value = -17.0f },\n'
        '    { .vol = 60,  .db_value = -11.5f },\n'
        '    { .vol = 80,  .db_value = -7.2f },\n'
        '    { .vol = 100, .db_value = -3.8f },\n'
        '};\n',
        'board_audio_vol_map',
    )

    text = replace_once(
        text,
        'static _Atomic bool s_speaker_muted;\n'
        'static _Atomic bool s_mute_tick_valid;\n'
        'static _Atomic uint32_t s_mute_tick;\n',
        'static _Atomic bool s_speaker_muted;\n'
        'static _Atomic bool s_mute_tick_valid;\n'
        'static _Atomic uint32_t s_mute_tick;\n'
        'static _Atomic bool s_pa_enabled;\n'
        'static _Atomic uint32_t s_last_play_tick;\n',
        'board_audio_pa_state',
    )

    text = replace_once(
        text,
        '    if (s_spk != NULL) {\n'
        '        esp_codec_dev_delete(s_spk);\n'
        '        s_spk = NULL;\n'
        '    }\n',
        '    gpio_set_level(BSP_AUDIO_PA_CTRL, 0);\n'
        '    atomic_store_explicit(&s_pa_enabled, false, memory_order_release);\n'
        '    if (s_spk != NULL) {\n'
        '        esp_codec_dev_delete(s_spk);\n'
        '        s_spk = NULL;\n'
        '    }\n',
        'board_audio_cleanup_pa_off',
    )

    text = replace_once(
        text,
        '    atomic_store(&s_speaker_muted, false);\n'
        '    atomic_store(&s_mute_tick_valid, false);\n'
        '    atomic_store(&s_mute_tick, 0);\n',
        '    atomic_store(&s_speaker_muted, false);\n'
        '    atomic_store(&s_mute_tick_valid, false);\n'
        '    atomic_store(&s_mute_tick, 0);\n'
        '    atomic_store(&s_pa_enabled, false);\n'
        '    atomic_store(&s_last_play_tick, 0);\n',
        'board_audio_cleanup_pa_reset',
    )

    pa_helpers = '''    atomic_store_explicit(&s_mute_tick_valid, mute, memory_order_release);
    atomic_store_explicit(&s_speaker_muted, mute, memory_order_release);
    return true;
}

/* Caller owns s_speaker_lock. Flushes I2S DMA with zeros, mutes the DAC, and
 * shuts down the 5V Class-D PA (GPIO45) to eliminate idle hiss and turn-off pop. */
static void pa_gate_off_locked(bool flush_zeros)
{
    if (!atomic_load_explicit(&s_pa_enabled, memory_order_acquire)) {
        return;
    }
    if (flush_zeros && s_spk != NULL && s_play_stereo != NULL) {
        memset(s_play_stereo, 0,
               PLAY_WRITE_CHUNK_SAMPLES * 2u * sizeof(*s_play_stereo));
        for (unsigned i = 0; i < 2u; ++i) {
            (void)esp_codec_dev_write(
                    s_spk, s_play_stereo,
                    (int)(PLAY_WRITE_CHUNK_SAMPLES * 2u *
                          sizeof(*s_play_stereo)));
        }
    }
    (void)set_speaker_mute_locked(true);
    vTaskDelay(pdMS_TO_TICKS(8));
    gpio_set_level(BSP_AUDIO_PA_CTRL, 0);
    atomic_store_explicit(&s_pa_enabled, false, memory_order_release);
}

/* Caller owns s_speaker_lock. Primes I2S DMA with zeros, enables the 5V PA,
 * and waits for bias settle before DAC unmute. */
static void pa_gate_on_locked(void)
{
    if (atomic_load_explicit(&s_pa_enabled, memory_order_acquire)) {
        return;
    }
    if (s_spk != NULL && s_play_stereo != NULL) {
        memset(s_play_stereo, 0,
               PLAY_WRITE_CHUNK_SAMPLES * 2u * sizeof(*s_play_stereo));
        (void)esp_codec_dev_write(
                s_spk, s_play_stereo,
                (int)(PLAY_WRITE_CHUNK_SAMPLES * 2u * sizeof(*s_play_stereo)));
    }
    gpio_set_level(BSP_AUDIO_PA_CTRL, 1);
    vTaskDelay(pdMS_TO_TICKS(12));
    atomic_store_explicit(&s_pa_enabled, true, memory_order_release);
}

static void pa_idle_check(void)
{
    if (s_spk == NULL || s_speaker_lock == NULL ||
            !atomic_load_explicit(&s_pa_enabled, memory_order_acquire)) {
        return;
    }
    const bool muted = atomic_load_explicit(
            &s_master_output_muted, memory_order_acquire);
    const TickType_t last_tick = (TickType_t)atomic_load_explicit(
            &s_last_play_tick, memory_order_acquire);
    const bool idle = (TickType_t)(xTaskGetTickCount() - last_tick) >=
                      pdMS_TO_TICKS(PA_IDLE_OFF_MS);
    if (!muted && !idle) {
        return;
    }
    if (xSemaphoreTake(s_speaker_lock, 0) != pdTRUE) {
        return;
    }
    const bool still_muted = atomic_load_explicit(
            &s_master_output_muted, memory_order_acquire);
    const TickType_t cur_last_tick = (TickType_t)atomic_load_explicit(
            &s_last_play_tick, memory_order_acquire);
    const bool still_idle =
            (TickType_t)(xTaskGetTickCount() - cur_last_tick) >=
            pdMS_TO_TICKS(PA_IDLE_OFF_MS);
    if (still_muted || still_idle) {
        pa_gate_off_locked(true);
    }
    xSemaphoreGive(s_speaker_lock);
}
'''
    text = replace_once(
        text,
        '    atomic_store_explicit(&s_mute_tick_valid, mute, memory_order_release);\n'
        '    atomic_store_explicit(&s_speaker_muted, mute, memory_order_release);\n'
        '    return true;\n'
        '}\n',
        pa_helpers,
        'board_audio_pa_helpers',
    )

    text = replace_once(
        text,
        '            (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(CAPTURE_RETRY_MS));\n'
        '            apply_pending_speaker_mute();\n'
        '            apply_pending_volume();\n'
        '            apply_product_effect_reference_tail();\n'
        '            continue;\n',
        '            (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(CAPTURE_RETRY_MS));\n'
        '            apply_pending_speaker_mute();\n'
        '            apply_pending_volume();\n'
        '            pa_idle_check();\n'
        '            apply_product_effect_reference_tail();\n'
        '            continue;\n',
        'board_audio_capture_retry_pa_idle',
    )

    text = replace_once(
        text,
        '        mic_tap_dispatch(rmnm, mono, CHUNK_SAMPLES);\n'
        '        apply_pending_speaker_mute();\n'
        '        apply_pending_volume();\n'
        '        apply_product_effect_reference_tail();\n',
        '        mic_tap_dispatch(rmnm, mono, CHUNK_SAMPLES);\n'
        '        apply_pending_speaker_mute();\n'
        '        apply_pending_volume();\n'
        '        pa_idle_check();\n'
        '        apply_product_effect_reference_tail();\n',
        'board_audio_capture_loop_pa_idle',
    )

    text = replace_once(
        text,
        '    const i2s_std_config_t config = {\n'
        '        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE_HZ),\n'
        '        .slot_cfg = I2S_STD_PHILIP_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,\n'
        '                                                       I2S_SLOT_MODE_STEREO),\n'
        '        .gpio_cfg = {\n'
        '            .mclk = BSP_I2S_MCLK,\n'
        '            .bclk = BSP_I2S_SCLK,\n'
        '            .ws = BSP_I2S_LCLK,\n'
        '            .dout = BSP_I2S_DOUT,\n'
        '            .din = BSP_I2S_DSIN,\n'
        '            .invert_flags = {\n'
        '                .mclk_inv = false,\n'
        '                .bclk_inv = false,\n'
        '                .ws_inv = false,\n'
        '            },\n'
        '        },\n'
        '    };\n'
        '    if (bsp_audio_init(&config) != ESP_OK) {\n',
        '    i2s_std_config_t config = {\n'
        '        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE_HZ),\n'
        '        .slot_cfg = I2S_STD_PHILIP_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,\n'
        '                                                       I2S_SLOT_MODE_STEREO),\n'
        '        .gpio_cfg = {\n'
        '            .mclk = BSP_I2S_MCLK,\n'
        '            .bclk = BSP_I2S_SCLK,\n'
        '            .ws = BSP_I2S_LCLK,\n'
        '            .dout = BSP_I2S_DOUT,\n'
        '            .din = BSP_I2S_DSIN,\n'
        '            .invert_flags = {\n'
        '                .mclk_inv = false,\n'
        '                .bclk_inv = false,\n'
        '                .ws_inv = false,\n'
        '            },\n'
        '        },\n'
        '    };\n'
        '    config.clk_cfg.clk_src = I2S_CLK_SRC_APLL;\n'
        '    config.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;\n'
        '    if (bsp_audio_init(&config) != ESP_OK) {\n',
        'board_audio_init_apll',
    )

    text = replace_once(
        text,
        '    if (esp_codec_dev_open(s_spk, &format) != ESP_CODEC_DEV_OK ||\n'
        '            esp_codec_dev_open(s_mic, &format) != ESP_CODEC_DEV_OK) {\n'
        '        ESP_LOGW(TAG, "codec open failed");\n'
        '        audio_cleanup();\n'
        '        return false;\n'
        '    }\n',
        '    /* Warm-reboot guard: clear stale bitwidth bits in REG09/REG0A before\n'
        '     * es8311_set_bits_per_sample() ORs the 32-bit mask during open. */\n'
        '    (void)esp_codec_dev_write_reg(s_spk, ES8311_REG_SDP_IN, 0x00);\n'
        '    (void)esp_codec_dev_write_reg(s_spk, ES8311_REG_SDP_OUT, 0x00);\n'
        '    if (esp_codec_dev_open(s_spk, &format) != ESP_CODEC_DEV_OK ||\n'
        '            esp_codec_dev_open(s_mic, &format) != ESP_CODEC_DEV_OK) {\n'
        '        ESP_LOGW(TAG, "codec open failed");\n'
        '        audio_cleanup();\n'
        '        return false;\n'
        '    }\n'
        '    /* Enable ES8311 DAC soft-ramp after both opens (es8311_start resets REG37). */\n'
        '    (void)esp_codec_dev_write_reg(s_spk, ES8311_REG_DAC_RAMPRATE, 0x48);\n',
        'board_audio_init_warm_reboot_and_ramp',
    )

    text = replace_once(
        text,
        '    if (xSemaphoreTake(s_speaker_lock, portMAX_DELAY) == pdTRUE) {\n'
        '        initially_muted = set_speaker_mute_locked(true);\n'
        '        xSemaphoreGive(s_speaker_lock);\n'
        '    }\n',
        '    if (xSemaphoreTake(s_speaker_lock, portMAX_DELAY) == pdTRUE) {\n'
        '        initially_muted = set_speaker_mute_locked(true);\n'
        '        gpio_set_level(BSP_AUDIO_PA_CTRL, 0);\n'
        '        atomic_store_explicit(&s_pa_enabled, false, memory_order_release);\n'
        '        atomic_store_explicit(&s_last_play_tick, (uint32_t)xTaskGetTickCount(),\n'
        '                              memory_order_release);\n'
        '        xSemaphoreGive(s_speaker_lock);\n'
        '    }\n',
        'board_audio_init_pa_off',
    )

    text = replace_once(
        text,
        '            if (!atomic_load_explicit(&s_master_output_muted,\n'
        '                                      memory_order_acquire) &&\n'
        '                    !set_speaker_mute_locked(false)) {\n'
        '                xSemaphoreGive(s_speaker_lock);\n'
        '                return ESP_FAIL;\n'
        '            }\n'
        '            /* Close the arm-vs-unmute race before any samples are queued. */\n'
        '            if (!board_audio_playback_epoch_matches(&s_playback_epoch, epoch)) {\n'
        '                bool muted = set_speaker_mute_locked(true);\n'
        '                xSemaphoreGive(s_speaker_lock);\n'
        '                return muted ? ESP_OK : ESP_FAIL;\n'
        '            }\n'
        '        }\n',
        '            if (!atomic_load_explicit(&s_master_output_muted,\n'
        '                                      memory_order_acquire)) {\n'
        '                pa_gate_on_locked();\n'
        '                if (!set_speaker_mute_locked(false)) {\n'
        '                    xSemaphoreGive(s_speaker_lock);\n'
        '                    return ESP_FAIL;\n'
        '                }\n'
        '            }\n'
        '            /* Close the arm-vs-unmute race before any samples are queued. */\n'
        '            if (!board_audio_playback_epoch_matches(&s_playback_epoch, epoch)) {\n'
        '                bool muted = set_speaker_mute_locked(true);\n'
        '                xSemaphoreGive(s_speaker_lock);\n'
        '                return muted ? ESP_OK : ESP_FAIL;\n'
        '            }\n'
        '        } else if (!atomic_load_explicit(&s_master_output_muted,\n'
        '                                         memory_order_acquire) &&\n'
        '                   !atomic_load_explicit(&s_pa_enabled,\n'
        '                                         memory_order_acquire)) {\n'
        '            pa_gate_on_locked();\n'
        '        }\n',
        'board_audio_play_pa_gate_on',
    )

    text = replace_once(
        text,
        '        if (atomic_load_explicit(&s_master_output_muted,\n'
        '                                 memory_order_acquire)) {\n'
        '            board_audio_output_force_silence(s_play_stereo, chunk);\n'
        '        }\n'
        '        result = esp_codec_dev_write(s_spk, s_play_stereo,\n'
        '                                     (int)(chunk * 2u * sizeof(*s_play_stereo)));\n'
        '        offset += chunk;\n',
        '        const bool chunk_muted = atomic_load_explicit(\n'
        '                &s_master_output_muted, memory_order_acquire);\n'
        '        if (chunk_muted) {\n'
        '            board_audio_output_force_silence(s_play_stereo, chunk);\n'
        '        }\n'
        '        result = esp_codec_dev_write(s_spk, s_play_stereo,\n'
        '                                     (int)(chunk * 2u * sizeof(*s_play_stereo)));\n'
        '        if (result == ESP_CODEC_DEV_OK && !chunk_muted) {\n'
        '            atomic_store_explicit(&s_last_play_tick,\n'
        '                                  (uint32_t)xTaskGetTickCount(),\n'
        '                                  memory_order_release);\n'
        '        }\n'
        '        offset += chunk;\n',
        'board_audio_play_last_tick',
    )

    return text


PATCHERS = {
    'bsp_audio': patch_bsp_audio,
    'board_audio': patch_board_audio,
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
