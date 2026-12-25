// SPDX-License-Identifier: Apache-2.0
/**
 * ESP32-S31 firmware hardware bridge for Mosaico Pocket.
 *
 * Implements:
 *  - Dedicated PSRAM-stack background hardware worker (Core 1, prio 4, 6 KiB)
 *  - v1.0 shared-I2C0 safe boot ordering (waits for BMI270 motion snapshot)
 *  - Dynamic hot-plug expansion discovery via mosaico_module_mgr + 1500 ms rescan
 *  - Right-slot wrong-port camera detection (EEPROM type + RST46/PWDN47 SCCB probe)
 *  - Dual BMM150 magnetometer compass & flip-lens Z-axis hinge detection
 *  - On-demand live DVP UYVY->RGB565 (240x180) ping-pong camera streaming
 *  - Lightweight Interaction subboard driver (LDR ADC, PIR, GPIO keys, WS2812 RMT, 38 kHz NEC IR RMT)
 *  - BMI270 axis orientation (+X=right/Roll, +Y=up/Pitch, +Z=out of screen)
 *
 * All large buffers reside exclusively in PSRAM to keep static DIRAM minimal.
 */
#include "mp_hw_bridge.h"
#include "mp_camera_vision.h"
#include "mp_audio.h"
#include "mosaico_runtime.h"
#include "mp_storage_nand.h"
#include "mp_theme.h"
#include "mp_transfer_ble.h"
#include "mp_transfer_http.h"
#include "mp_espnow.h"
#include "mp_transfer_media.h"
#include "mp_tz.h"
#include "mp_tz_net.h"
#include "mp_weather_net.h"
#include "mp_radar_net.h"
#include "mosaico_qr.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef ESP_PLATFORM
#include <stdatomic.h>

#include "bsp/magnetometer.h"
#include "bsp/motor.h"
#include "bsp/subboard.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/rmt_tx.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_cache.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "linux/videodev2.h"
#include "mosaico_board.h"
#include "tusb.h"
#include "mosaico_board_product.h"
#include "mosaico_module_camera.h"
#include "mosaico_module_mgr.h"
#include "mosaico_runtime.h"
#include "mosaico_voice.h"
#include "soc/soc_caps.h"

#if defined(__has_include) && __has_include("factory_camera_preview.h")
#include "factory_camera_preview.h"
#define MP_HAVE_FACTORY_CAMERA_PREVIEW 1
#else
#define MP_HAVE_FACTORY_CAMERA_PREVIEW 0
#endif

#if defined(__has_include) && __has_include("factory_activity.h")
#include "factory_activity.h"
#define MP_HAVE_FACTORY_ACTIVITY 1
#else
#define MP_HAVE_FACTORY_ACTIVITY 0
#endif
#endif /* ESP_PLATFORM */

#define ESP_PREVIEW_W                240
#define ESP_PREVIEW_H                180
#define ESP_PHOTO_W                  160
#define ESP_PHOTO_H                  120
#define ESP_PHOTO_MAX                8

#ifdef ESP_PLATFORM
static const char *TAG = "mp_hw_esp";

#define HW_WORKER_STACK_BYTES        8192u
#define HW_WORKER_MOUNT_PRIO         2
#define HW_WORKER_PRIO               5
#define HW_WORKER_CORE               1

#define HW_BOOT_WAIT_MS              1500u
#define HW_MODULE_POLL_MS            200u
#define HW_MODULE_RESCAN_MS          1500u
#define HW_MODULE_RETRY_MS           1000u
#define HW_MAG_POLL_MS               100u
#define HW_MAG_RETRY_MS              1000u
#define HW_INTERACT_POLL_MS          50u
#define HW_INTERACT_RETRY_MS         1000u
#define HW_INTERACT_PROBE_GRACE_MS   500u
#define HW_CAM_RETRY_MS              1000u
#define HW_CAM_CLOSE_RETRY_MS        250u
#define HW_CAM_FRAME_WAIT_MS         400u
#define HW_CAM_STALL_MS              800u
#define HW_CAM_BUS_GRACE_MS          3000u
#define HW_CAM_PORT_RECHECK_MS       4000u

#define HW_IR_RMT_RES_HZ             1000000u
#define HW_IR_NEC_SYMBOLS            34u
#define HW_WS2812_RMT_RES_HZ         10000000u
#define HW_WS2812_LED_COUNT          6u
#define HW_WS2812_BRIGHT_SCALE       64u /* ~25% cap protects VCC_3V3 rail */

#if CONFIG_IDF_TARGET_ESP32S31
#define HW_LDR_S31_ZERO_CODE         2196
#define HW_LDR_S31_HIGH_CODE         4393
#endif
#define HW_LDR_ADC_MAX               ((1u << SOC_ADC_DIGI_MAX_BITWIDTH) - 1u)

#if SOC_ADC_ATTEN_NUM <= 1
#define HW_INTERACT_ADC_ATTEN        ADC_ATTEN_DB_0
#else
#define HW_INTERACT_ADC_ATTEN        ADC_ATTEN_DB_12
#endif

/* ============================================================================
 * Fallback implementations if mosaico_vision / mosaico_activity are not linked
 * ========================================================================== */
#if !MP_HAVE_FACTORY_CAMERA_PREVIEW
static unsigned mp_u8_clamp(int value)
{
    return (value < 0) ? 0u : ((value > 255) ? 255u : (unsigned)value);
}

static bool factory_camera_preview_convert(const uint8_t *source, size_t source_bytes,
                                           uint32_t width, uint32_t height, uint32_t stride,
                                           uint16_t *output, size_t output_pixels,
                                           uint32_t output_width, uint32_t output_height, bool flip)
{
    if (!source || !output || width < 2u || (width & 1u) || width > 4096u ||
        !height || height > 4096u || !output_width || output_width > 480u ||
        !output_height || output_height > 480u ||
        output_pixels < (size_t)output_width * output_height) {
        return false;
    }
    if (!stride) stride = width * 2u;
    if (stride < width * 2u || (stride & 1u) || height > source_bytes / stride) {
        return false;
    }
    uint32_t crop_height = height;
    uint32_t crop_width = height * output_height / output_width;
    if (crop_width > width) {
        crop_width = width;
        crop_height = width * output_width / output_height;
    }
    crop_width &= ~1u;
    if (!crop_width || !crop_height) return false;
    const uint32_t left = ((width - crop_width) / 2u) & ~1u;
    const uint32_t top = (height - crop_height) / 2u;
    size_t rows[480];
    for (uint32_t x = 0u; x < output_width; ++x) {
        const uint32_t sample = flip ? (output_width - 1u - x) : x;
        rows[x] = (size_t)(top + sample * crop_height / output_width) * stride;
    }
    enum { TILE = 32 };
    for (uint32_t ty = 0u; ty < output_height; ty += TILE) {
        const uint32_t end_y = (output_height - ty < TILE) ? output_height : (ty + TILE);
        uint16_t columns[TILE];
        for (uint32_t y = ty; y < end_y; ++y) {
            columns[y - ty] = (uint16_t)((left + crop_width - 1u - y * crop_width / output_height) * 2u);
        }
        for (uint32_t tx = 0u; tx < output_width; tx += TILE) {
            const uint32_t end_x = (output_width - tx < TILE) ? output_width : (tx + TILE);
            for (uint32_t y = ty; y < end_y; ++y) {
                const uint16_t column = columns[y - ty];
                const size_t pair_offset = (size_t)(column & ~3u);
                const unsigned luma_index = (column & 2u) ? 3u : 1u;
                uint16_t *dest = output + (size_t)y * output_width;
                for (uint32_t x = tx; x < end_x; ++x) {
                    const uint8_t *pair = source + rows[x] + pair_offset;
                    const int luma = (int)pair[luma_index] - 16;
                    const int u = (int)pair[0] - 128;
                    const int v = (int)pair[2] - 128;
                    const int base = 298 * luma + 128;
                    const unsigned r = mp_u8_clamp((base + 409 * v) >> 8);
                    const unsigned g = mp_u8_clamp((base - 100 * u - 208 * v) >> 8);
                    const unsigned b = mp_u8_clamp((base + 516 * u) >> 8);
                    dest[x] = (uint16_t)(((r >> 3u) << 11u) | ((g >> 2u) << 5u) | (b >> 3u));
                }
            }
        }
    }
    return true;
}
#endif /* !MP_HAVE_FACTORY_CAMERA_PREVIEW */

#if !MP_HAVE_FACTORY_ACTIVITY
typedef struct {
    uint16_t magnetic_delta_ut;
    uint16_t magnetic_noise_ut;
    uint16_t baseline_ms;
    uint16_t confirm_ms;
    uint16_t cooldown_ms;
    uint16_t max_sample_gap_ms;
    uint8_t magnetic_axes;
} factory_activity_config_t;

typedef struct {
    uint32_t key_generation;
    uint32_t magnetic_generation;
    uint8_t pressed;
    uint8_t ready;
    bool magnetic_ready;
    int32_t magnetic_difference_ut[3];
} factory_activity_state_t;

typedef struct {
    factory_activity_config_t config;
    factory_activity_state_t state;
    int32_t baseline[3], candidate[3];
    uint32_t stable_at, candidate_at, sample_at, key_at, magnetic_at;
    uint8_t armed_keys, previous_pressed;
    bool primed, candidate_valid, sample_seen, key_seen, magnetic_seen;
} factory_activity_t;

static uint64_t mp_act_dist2(const int32_t a[3], const int32_t b[3], uint8_t axes)
{
    uint64_t sum = 0u;
    for (unsigned i = 0u; i < 3u; ++i) {
        if (axes & (1u << i)) {
            const int64_t delta = (int64_t)a[i] - (int64_t)b[i];
            sum += (uint64_t)(delta * delta);
        }
    }
    return sum;
}

static bool factory_activity_init(factory_activity_t *activity, const factory_activity_config_t *config)
{
    if (!activity || !config || !config->magnetic_axes || (config->magnetic_axes & ~7u) ||
        !config->magnetic_noise_ut || config->magnetic_noise_ut >= config->magnetic_delta_ut ||
        !config->baseline_ms || !config->confirm_ms || !config->cooldown_ms ||
        config->max_sample_gap_ms < config->confirm_ms) {
        return false;
    }
    const factory_activity_config_t selected = *config;
    memset(activity, 0, sizeof(*activity));
    activity->config = selected;
    return true;
}

static void factory_activity_magnetic(factory_activity_t *activity, uint8_t valid_axes,
                                      const int32_t ut[2][3], uint32_t now)
{
    if (!activity) return;
    const factory_activity_config_t *config = &activity->config;
    const uint8_t required = (uint8_t)(config->magnetic_axes | (uint8_t)(config->magnetic_axes << 3u));
    bool valid = ut && ((valid_axes & required) == required);
    int32_t vector[3] = {0, 0, 0};
    if (valid) {
        for (unsigned i = 0u; i < 3u; ++i) {
            if (!(config->magnetic_axes & (1u << i))) continue;
            if (ut[0][i] < -32767 || ut[0][i] > 32767 || ut[1][i] < -32767 || ut[1][i] > 32767) {
                valid = false;
                break;
            }
            vector[i] = ut[1][i] - ut[0][i];
        }
    }
    if (!valid || (activity->sample_seen && (uint32_t)(now - activity->sample_at) > config->max_sample_gap_ms)) {
        activity->primed = false;
        activity->candidate_valid = false;
        activity->state.magnetic_ready = false;
    }
    activity->sample_at = now;
    activity->sample_seen = true;
    if (!valid) return;
    const bool cooling = activity->magnetic_seen && (uint32_t)(now - activity->magnetic_at) < config->cooldown_ms;
    if (!activity->primed || cooling) {
        memcpy(activity->baseline, vector, sizeof(vector));
        activity->stable_at = now;
        activity->primed = true;
        activity->candidate_valid = false;
        return;
    }
    const uint64_t noise = (uint64_t)config->magnetic_noise_ut * config->magnetic_noise_ut;
    const uint64_t delta = (uint64_t)config->magnetic_delta_ut * config->magnetic_delta_ut;
    const uint64_t distance = mp_act_dist2(vector, activity->baseline, config->magnetic_axes);
    if (!activity->state.magnetic_ready) {
        if (distance > noise) {
            memcpy(activity->baseline, vector, sizeof(vector));
            activity->stable_at = now;
        } else if ((uint32_t)(now - activity->stable_at) >= config->baseline_ms) {
            activity->state.magnetic_ready = true;
            memcpy(activity->state.magnetic_difference_ut, activity->baseline, sizeof(activity->baseline));
        }
        return;
    }
    if (distance < delta) {
        activity->candidate_valid = false;
        if (distance <= noise) {
            for (unsigned i = 0u; i < 3u; ++i) {
                activity->baseline[i] += (vector[i] - activity->baseline[i]) / 8;
            }
            if ((uint32_t)(now - activity->stable_at) >= config->baseline_ms) {
                memcpy(activity->state.magnetic_difference_ut, activity->baseline, sizeof(activity->baseline));
            }
        }
        return;
    }
    if (!activity->candidate_valid || mp_act_dist2(vector, activity->candidate, config->magnetic_axes) > noise) {
        memcpy(activity->candidate, vector, sizeof(vector));
        activity->candidate_at = now;
        activity->candidate_valid = true;
        return;
    }
    if ((uint32_t)(now - activity->candidate_at) < config->confirm_ms) return;
    memcpy(activity->baseline, activity->candidate, sizeof(activity->baseline));
    memcpy(activity->state.magnetic_difference_ut, activity->baseline, sizeof(activity->baseline));
    activity->candidate_valid = false;
    activity->magnetic_seen = true;
    activity->magnetic_at = now;
    ++activity->state.magnetic_generation;
}

static const factory_activity_state_t *factory_activity_state(const factory_activity_t *activity)
{
    return activity ? &activity->state : NULL;
}
#endif /* !MP_HAVE_FACTORY_ACTIVITY */

/* Product calibration from factory_camera_facing.h: sensor1 - sensor0 Z in uT */
enum {
    MP_FACING_UNKNOWN = 0,
    MP_FACING_FRONT   = 1,
    MP_FACING_REAR    = 2,
};

static inline unsigned mp_eval_camera_facing(const factory_activity_state_t *act)
{
    if (!act || !act->magnetic_ready) return MP_FACING_UNKNOWN;
    const int32_t z = act->magnetic_difference_ut[2];
    if (z >= 320) return MP_FACING_FRONT;
    if (z <= 280) return MP_FACING_REAR;
    return MP_FACING_UNKNOWN;
}

/* Tiny ISR-safe internal-RAM TX scratch for RMT (allocated only while Interaction attached) */
typedef struct {
    uint8_t ws_grb[HW_WS2812_LED_COUNT * 3u];
    rmt_symbol_word_t ir_syms[HW_IR_NEC_SYMBOLS];
} interact_rmt_buf_t;

typedef struct {
    bool claimed;
    bool ready;
    mosaico_module_mgr_slot_t slot;
    mosaico_module_lease_t lease;
    gpio_num_t ldr_io;
    gpio_num_t ir_io;
    gpio_num_t key_l_io;
    gpio_num_t key_r_io;
    gpio_num_t pir_io;
    gpio_num_t ws2812_io;
    adc_oneshot_unit_handle_t adc;
    adc_channel_t ldr_channel;
    int ldr_filtered_q8;
    bool ldr_filter_valid;
    rmt_channel_handle_t ws_chan;
    rmt_encoder_handle_t ws_enc;
    rmt_channel_handle_t ir_chan;
    rmt_encoder_handle_t ir_enc;
    interact_rmt_buf_t *tx_buf;
    bool key_l_prev_raw;
    bool key_r_prev_raw;
    bool key_l_debounced;
    bool key_r_debounced;
    bool probe_err_pending;
    TickType_t probe_err_since;
    TickType_t retry_at;
    TickType_t next_poll_at;
} interact_drv_t;

typedef struct {
    TaskHandle_t worker_task;
    _Atomic bool stop_req;
    _Atomic bool worker_done;
    _Atomic int8_t storage_done;   /* 0=pending, 1=mounted, -1=failed, 2=handled */

    /* Module manager state */
    bool mgr_started;
    TickType_t mgr_retry_at;
    TickType_t mod_poll_at;
    TickType_t mod_rescan_at;

    /* Detected slot state (worker-private) */
    bool cam_present;
    bool cam_wrong_slot;
    bool cam_port_candidate;
    bool cam_port_checked;
    bool cam_right_port;
    bool right_cam_desc;
    bool right_slot_free;
    TickType_t cam_port_check_at;

    bool interact_detected;
    mosaico_module_mgr_slot_t interact_detected_slot;
    mp_subboard_kind_t slot_left_det;
    mp_subboard_kind_t slot_right_det;
    bool joystick_det;

    /* Camera capture state */
    mosaico_camera_handle_t cam;
    mosaico_camera_frame_t cam_frame;
    bool cam_frame_pending;
    bool cam_closing;
    bool cam_flash_applied;
    TickType_t cam_retry_at;
    TickType_t cam_close_retry_at;
    TickType_t cam_started_tick;
    TickType_t cam_last_frame_tick;
    uint16_t *cam_buf[2];          /* 2x 240x180 RGB565 ping-pong in PSRAM */
    _Atomic uint8_t cam_front_idx;
    uint32_t cam_seq;
    bool cam_streaming;

    /* Dual BMM150 + Flip-lens hinge state */
    bool mag_owned[BSP_MAGNETOMETER_NUM];
    TickType_t mag_poll_at;
    TickType_t mag_retry_at[BSP_MAGNETOMETER_NUM];
    factory_activity_t mag_activity;
    bool mag_activity_inited;
    bool facing_known;
    bool cam_front_facing;
    _Atomic bool hinge_flip_event;

    /* Lightweight Interaction subboard driver */
    interact_drv_t ia;

    /* Pending UI->Worker LED & IR commands */
    _Atomic bool led_dirty;
    uint32_t led_pending[HW_WS2812_LED_COUNT];
    bool led_has_user_val;
    _Atomic bool ir_pending;
    uint16_t ir_pending_addr;
    uint16_t ir_pending_cmd;

    /* Published thread-safe sensor snapshot (guarded by s_hw_mux) */
    bool pub_mag_valid;
    float pub_mag_x_ut;
    float pub_mag_y_ut;
    float pub_mag_z_ut;
    float pub_mag_heading_deg;
    float pub_mag_field_ut;
    float pub_mag_hinge_dz_ut;
    bool pub_mag0_valid;
    bool pub_mag1_valid;
    uint8_t pub_mag_valid_axes;
    uint8_t pub_mag_overflow_axes;
    float pub_mag0_x_ut, pub_mag0_y_ut, pub_mag0_z_ut;
    float pub_mag1_x_ut, pub_mag1_y_ut, pub_mag1_z_ut;

    mp_subboard_kind_t pub_slot_left;
    mp_subboard_kind_t pub_slot_right;
    bool pub_camera_ready;
    bool pub_camera_wrong_slot;
    bool pub_camera_front_facing;
    bool pub_interact_ready;
    uint16_t pub_interact_lux;
    bool pub_interact_pir;
    bool pub_interact_key_l;
    bool pub_interact_key_r;
    bool pub_joystick_ready;
} esp_hw_state_t;

static esp_hw_state_t *s_hw = NULL;
static portMUX_TYPE s_hw_mux = portMUX_INITIALIZER_UNLOCKED;
static _Atomic bool s_cam_wanted_req = false;
static _Atomic bool s_cam_mcp_hold_req = false;
static _Atomic bool s_flash_wanted_req = false;
static _Atomic bool s_hw_closing = false;
static _Atomic int s_cam_waiters = 0;
static StaticSemaphore_t s_photo_mtx_buf;
static SemaphoreHandle_t s_photo_mtx = NULL;

static inline void photo_lock(void)
{
    if (s_photo_mtx) (void)xSemaphoreTake(s_photo_mtx, portMAX_DELAY);
}
static inline void photo_unlock(void)
{
    if (s_photo_mtx) (void)xSemaphoreGive(s_photo_mtx);
}

#endif /* ESP_PLATFORM */

typedef struct {
    mp_photo_meta_t meta;
    uint16_t pixels[ESP_PHOTO_W * ESP_PHOTO_H];
} esp_photo_t;

static esp_photo_t *s_photos = NULL;
static int s_photo_count = 0;
static uint32_t s_photo_seq = 0u;
static uint32_t s_clock_prev_ms = 0u;
static uint32_t s_clock_rem_ms = 0u;
static uint32_t s_http_poll_prev_ms = 0u;
#ifdef ESP_PLATFORM
static _Atomic int64_t s_offline_epoch = 0;
static _Atomic uint8_t s_remote_echo_del_mask = 0u;
#else
static int64_t s_offline_epoch = 0;
static uint8_t s_remote_echo_del_mask = 0u;
static inline void photo_lock(void) {}
static inline void photo_unlock(void) {}
#endif

static void on_remote_echo_deleted(int slot)
{
    if (slot < 0 || slot >= MP_ECHO_SLOTS) return;
#ifdef ESP_PLATFORM
    atomic_fetch_or_explicit(&s_remote_echo_del_mask, (uint8_t)(1u << slot), memory_order_release);
#else
    s_remote_echo_del_mask |= (uint8_t)(1u << slot);
#endif
}

static void *psram_calloc(size_t n, size_t sz)
{
#ifdef ESP_PLATFORM
    return heap_caps_calloc(n, sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return calloc(n, sz);
#endif
}

#ifdef ESP_PLATFORM

/* ============================================================================
 * Interaction Subboard Lightweight Driver (ADC + PIR + Keys + WS2812 + NEC IR)
 * ========================================================================== */

static void interact_release_ir(interact_drv_t *ia)
{
    if (ia->ir_chan) {
        (void)rmt_disable(ia->ir_chan);
        (void)rmt_del_channel(ia->ir_chan);
        ia->ir_chan = NULL;
    }
    if (ia->ir_enc) {
        (void)rmt_del_encoder(ia->ir_enc);
        ia->ir_enc = NULL;
    }
}

static esp_err_t interact_ensure_ir(interact_drv_t *ia)
{
    if (ia->ir_chan && ia->ir_enc) return ESP_OK;
    interact_release_ir(ia);

    const rmt_tx_channel_config_t tx_cfg = {
        .gpio_num = ia->ir_io,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = HW_IR_RMT_RES_HZ,
        .mem_block_symbols = SOC_RMT_MEM_WORDS_PER_CHANNEL,
        .trans_queue_depth = 4u,
    };
    esp_err_t err = rmt_new_tx_channel(&tx_cfg, &ia->ir_chan);
    if (err != ESP_OK) return err;

    const rmt_carrier_config_t carrier = {
        .frequency_hz = 38000u,
        .duty_cycle = 0.33f,
    };
    err = rmt_apply_carrier(ia->ir_chan, &carrier);
    if (err != ESP_OK) {
        interact_release_ir(ia);
        return err;
    }

    rmt_copy_encoder_config_t copy_cfg;
    memset(&copy_cfg, 0, sizeof(copy_cfg));
    err = rmt_new_copy_encoder(&copy_cfg, &ia->ir_enc);
    if (err != ESP_OK) {
        interact_release_ir(ia);
        return err;
    }

    err = rmt_enable(ia->ir_chan);
    if (err != ESP_OK) {
        interact_release_ir(ia);
        return err;
    }
    return ESP_OK;
}

static uint16_t nec_pack_word(uint16_t v)
{
    if (v <= 0xFFu) {
        const uint8_t lo = (uint8_t)(v & 0xFFu);
        return (uint16_t)((uint16_t)lo | ((uint16_t)((uint8_t)(~lo)) << 8u));
    }
    /* High byte sent first on the wire (e.g. 0x20DF -> byte 0x20 then 0xDF LSB-first) */
    const uint8_t b0 = (uint8_t)((v >> 8u) & 0xFFu);
    const uint8_t b1 = (uint8_t)(v & 0xFFu);
    return (uint16_t)((uint16_t)b0 | ((uint16_t)b1 << 8u));
}

static size_t interact_build_nec_frame(uint16_t addr, uint16_t cmd, rmt_symbol_word_t out[HW_IR_NEC_SYMBOLS])
{
    size_t n = 0u;
    out[n++] = (rmt_symbol_word_t){
        .level0 = 1, .duration0 = 9000,
        .level1 = 0, .duration1 = 4500,
    };
    const uint16_t words[2] = { nec_pack_word(addr), nec_pack_word(cmd) };
    for (size_t w = 0u; w < 2u; ++w) {
        for (int bit = 0; bit < 16; ++bit) {
            const bool one = ((words[w] >> (unsigned)bit) & 1u) != 0u;
            out[n++] = (rmt_symbol_word_t){
                .level0 = 1, .duration0 = 560,
                .level1 = 0, .duration1 = one ? 1690 : 560,
            };
        }
    }
    out[n++] = (rmt_symbol_word_t){
        .level0 = 1, .duration0 = 560,
        .level1 = 0, .duration1 = 560,
    };
    return n;
}

static esp_err_t interact_send_ir(interact_drv_t *ia, uint16_t addr, uint16_t cmd)
{
    if (!ia->ready || !ia->tx_buf) return ESP_ERR_INVALID_STATE;
    esp_err_t err = interact_ensure_ir(ia);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "IR RMT init failed: %s", esp_err_to_name(err));
        return err;
    }
    const size_t count = interact_build_nec_frame(addr, cmd, ia->tx_buf->ir_syms);
    const rmt_transmit_config_t tx_cfg = { .loop_count = 0 };
    err = rmt_transmit(ia->ir_chan, ia->ir_enc, ia->tx_buf->ir_syms,
                       count * sizeof(ia->tx_buf->ir_syms[0]), &tx_cfg);
    if (err == ESP_OK) {
        err = rmt_tx_wait_all_done(ia->ir_chan, 100);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "IR NEC TX failed: %s", esp_err_to_name(err));
        interact_release_ir(ia);
    }
    return err;
}

static uint8_t scale_led_ch(uint8_t val)
{
    if (val == 0u) return 0u;
    unsigned scaled = ((unsigned)val * HW_WS2812_BRIGHT_SCALE) / 255u;
    return (uint8_t)(scaled > 0u ? scaled : 1u);
}

static esp_err_t interact_ws2812_write(interact_drv_t *ia, const uint32_t rgb6[HW_WS2812_LED_COUNT])
{
    if (!ia->ws_chan || !ia->ws_enc || !ia->tx_buf) return ESP_ERR_INVALID_STATE;
    uint8_t *grb = ia->tx_buf->ws_grb;
    for (unsigned i = 0u; i < HW_WS2812_LED_COUNT; ++i) {
        const uint32_t c = rgb6[i];
        const uint8_t r = (uint8_t)((c >> 16u) & 0xFFu);
        const uint8_t g = (uint8_t)((c >> 8u) & 0xFFu);
        const uint8_t b = (uint8_t)(c & 0xFFu);
        grb[i * 3u + 0u] = scale_led_ch(g);
        grb[i * 3u + 1u] = scale_led_ch(r);
        grb[i * 3u + 2u] = scale_led_ch(b);
    }
    const rmt_transmit_config_t tx_cfg = { .loop_count = 0 };
    esp_err_t err = rmt_transmit(ia->ws_chan, ia->ws_enc, grb, sizeof(ia->tx_buf->ws_grb), &tx_cfg);
    if (err == ESP_OK) {
        err = rmt_tx_wait_all_done(ia->ws_chan, 50);
        esp_rom_delay_us(60u);
    }
    return err;
}

static void interact_teardown(esp_hw_state_t *hw)
{
    interact_drv_t *ia = &hw->ia;
    if (ia->ws_chan) {
        if (ia->ready && ia->tx_buf) {
            static const uint32_t k_off[HW_WS2812_LED_COUNT] = {0};
            (void)interact_ws2812_write(ia, k_off);
        }
        (void)rmt_disable(ia->ws_chan);
        (void)rmt_del_channel(ia->ws_chan);
        ia->ws_chan = NULL;
    }
    if (ia->ws_enc) {
        (void)rmt_del_encoder(ia->ws_enc);
        ia->ws_enc = NULL;
    }
    interact_release_ir(ia);
    if (ia->adc) {
        (void)adc_oneshot_del_unit(ia->adc);
        ia->adc = NULL;
    }
    if (ia->claimed) {
        (void)gpio_reset_pin(ia->pir_io);
        (void)gpio_reset_pin(ia->key_l_io);
        (void)gpio_reset_pin(ia->key_r_io);
        (void)gpio_reset_pin(ia->ws2812_io);
        (void)gpio_reset_pin(ia->ir_io);
        if (mosaico_module_mgr_release(&ia->lease) == ESP_OK) {
            ia->claimed = false;
            ia->lease = (mosaico_module_lease_t){0};
        } else {
            ESP_LOGW(TAG, "Interaction lease release retry pending");
        }
    }
    if (ia->tx_buf) {
        heap_caps_free(ia->tx_buf);
        ia->tx_buf = NULL;
    }
    ia->ready = false;
    ia->ldr_filter_valid = false;
    ia->key_l_prev_raw = false;
    ia->key_r_prev_raw = false;
    ia->key_l_debounced = false;
    ia->key_r_debounced = false;
    ia->probe_err_pending = false;

    portENTER_CRITICAL(&s_hw_mux);
    hw->pub_interact_ready = false;
    hw->pub_interact_pir = false;
    hw->pub_interact_key_l = false;
    hw->pub_interact_key_r = false;
    hw->pub_interact_lux = 0u;
    portEXIT_CRITICAL(&s_hw_mux);
}

static esp_err_t interact_open(esp_hw_state_t *hw, mosaico_module_mgr_slot_t slot)
{
    interact_drv_t *ia = &hw->ia;
    const mosaico_module_mgr_claim_config_t claim_cfg = {
        .expected_type = MOSAICO_BOARD_TYPE_INTERACT,
        .slot = slot,
        .timeout_ms = 0u,
        .flags = 0u,
    };
    esp_err_t err = mosaico_module_mgr_claim(&claim_cfg, &ia->lease);
    if (err != ESP_OK) return err;

    ia->claimed = true;
    ia->slot = ia->lease.slot;
    const bsp_subboard_slot_t bsp_slot = (bsp_subboard_slot_t)ia->slot;
    ia->ldr_io    = bsp_subboard_map_gpio(bsp_slot, GPIO_NUM_53);
    ia->ir_io     = bsp_subboard_map_gpio(bsp_slot, GPIO_NUM_48);
    ia->key_l_io  = bsp_subboard_map_gpio(bsp_slot, GPIO_NUM_13);
    ia->key_r_io  = bsp_subboard_map_gpio(bsp_slot, GPIO_NUM_12);
    ia->pir_io    = bsp_subboard_map_gpio(bsp_slot, GPIO_NUM_4);
    ia->ws2812_io = bsp_subboard_map_gpio(bsp_slot, GPIO_NUM_15);

    ia->tx_buf = (interact_rmt_buf_t *)heap_caps_calloc(1u, sizeof(interact_rmt_buf_t),
                                                        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!ia->tx_buf) {
        err = ESP_ERR_NO_MEM;
        goto fail;
    }

    /* 1. PIR input with pulldown */
    (void)gpio_reset_pin(ia->pir_io);
    const gpio_config_t pir_cfg = {
        .pin_bit_mask = (UINT64_C(1) << (unsigned)ia->pir_io),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    err = gpio_config(&pir_cfg);
    if (err != ESP_OK) goto fail;

    /* 2. Mechanical side buttons KEY_L / KEY_R active-low with pullup */
    (void)gpio_reset_pin(ia->key_l_io);
    (void)gpio_reset_pin(ia->key_r_io);
    const gpio_config_t key_cfg = {
        .pin_bit_mask = (UINT64_C(1) << (unsigned)ia->key_l_io) |
                        (UINT64_C(1) << (unsigned)ia->key_r_io),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    err = gpio_config(&key_cfg);
    if (err != ESP_OK) goto fail;

    /* 3. LDR ADC oneshot */
    adc_unit_t adc_unit = ADC_UNIT_1;
    err = adc_oneshot_io_to_channel((int)ia->ldr_io, &adc_unit, &ia->ldr_channel);
    if (err != ESP_OK) goto fail;

    const adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id = adc_unit,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    err = adc_oneshot_new_unit(&unit_cfg, &ia->adc);
    if (err != ESP_OK) goto fail;

    const adc_oneshot_chan_cfg_t chan_cfg = {
        .bitwidth = ADC_BITWIDTH_DEFAULT,
        .atten = HW_INTERACT_ADC_ATTEN,
    };
    err = adc_oneshot_config_channel(ia->adc, ia->ldr_channel, &chan_cfg);
    if (err != ESP_OK) goto fail;

    /* 4. 6x WS2812 RGB LEDs via RMT TX at 10 MHz with 48-word single memory block */
    const rmt_tx_channel_config_t ws_cfg = {
        .gpio_num = ia->ws2812_io,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = HW_WS2812_RMT_RES_HZ,
        .mem_block_symbols = SOC_RMT_MEM_WORDS_PER_CHANNEL,
        .trans_queue_depth = 2u,
    };
    err = rmt_new_tx_channel(&ws_cfg, &ia->ws_chan);
    if (err != ESP_OK) goto fail;

    const rmt_bytes_encoder_config_t enc_cfg = {
        .bit0 = { .level0 = 1, .duration0 = 3, .level1 = 0, .duration1 = 9 },
        .bit1 = { .level0 = 1, .duration0 = 9, .level1 = 0, .duration1 = 3 },
        .flags = { .msb_first = 1 },
    };
    err = rmt_new_bytes_encoder(&enc_cfg, &ia->ws_enc);
    if (err != ESP_OK) goto fail;

    err = rmt_enable(ia->ws_chan);
    if (err != ESP_OK) goto fail;

    ia->ldr_filter_valid = false;
    ia->ready = true;

    /* Clear strip on attach (or push pending user colors if already queued) */
    if (!hw->led_has_user_val) {
        static const uint32_t k_off[HW_WS2812_LED_COUNT] = {0};
        (void)interact_ws2812_write(ia, k_off);
    } else {
        atomic_store_explicit(&hw->led_dirty, true, memory_order_release);
    }

    ESP_LOGI(TAG, "Interact ready: slot=%s LDR=%d PIR=%d KL=%d KR=%d WS=%d IR=%d",
             mosaico_module_mgr_slot_to_name(ia->slot),
             (int)ia->ldr_io, (int)ia->pir_io, (int)ia->key_l_io,
             (int)ia->key_r_io, (int)ia->ws2812_io, (int)ia->ir_io);
    return ESP_OK;

fail:
    ESP_LOGW(TAG, "Interact open failed: %s", esp_err_to_name(err));
    interact_teardown(hw);
    return err;
}

static void poll_interact(esp_hw_state_t *hw, TickType_t now)
{
    interact_drv_t *ia = &hw->ia;

    /* Teardown on unplug or slot change */
    if (!hw->interact_detected || (ia->claimed && ia->slot != hw->interact_detected_slot)) {
        if (ia->claimed || ia->ready || ia->adc || ia->ws_chan || ia->ir_chan) {
            interact_teardown(hw);
        }
        return;
    }

    /* Retry incomplete teardown before re-opening */
    if (ia->claimed && !ia->ready) {
        interact_teardown(hw);
        return;
    }

    /* Open when detected and not yet claimed */
    if (!ia->claimed) {
        if ((int32_t)(now - ia->retry_at) < 0) return;
        if (interact_open(hw, hw->interact_detected_slot) != ESP_OK) {
            ia->retry_at = now + pdMS_TO_TICKS(HW_INTERACT_RETRY_MS);
            return;
        }
    }

    /* Apply pending WS2812 RGB updates immediately */
    if (atomic_exchange_explicit(&hw->led_dirty, false, memory_order_acq_rel)) {
        uint32_t rgb6[HW_WS2812_LED_COUNT];
        portENTER_CRITICAL(&s_hw_mux);
        memcpy(rgb6, hw->led_pending, sizeof(rgb6));
        portEXIT_CRITICAL(&s_hw_mux);
        (void)interact_ws2812_write(ia, rgb6);
    }

    /* Send pending NEC IR frame immediately */
    if (atomic_exchange_explicit(&hw->ir_pending, false, memory_order_acq_rel)) {
        uint16_t addr = 0u, cmd = 0u;
        portENTER_CRITICAL(&s_hw_mux);
        addr = hw->ir_pending_addr;
        cmd = hw->ir_pending_cmd;
        portEXIT_CRITICAL(&s_hw_mux);
        (void)interact_send_ir(ia, addr, cmd);
    }

    if ((int32_t)(now - ia->next_poll_at) < 0) return;
    ia->next_poll_at = now + pdMS_TO_TICKS(HW_INTERACT_POLL_MS);

    /* Read PIR + debounced mechanical side keys */
    const bool pir = (gpio_get_level(ia->pir_io) != 0);
    const bool kl_raw = (gpio_get_level(ia->key_l_io) == 0);
    const bool kr_raw = (gpio_get_level(ia->key_r_io) == 0);
    if (kl_raw == ia->key_l_prev_raw) ia->key_l_debounced = kl_raw;
    if (kr_raw == ia->key_r_prev_raw) ia->key_r_debounced = kr_raw;
    ia->key_l_prev_raw = kl_raw;
    ia->key_r_prev_raw = kr_raw;

    /* Read LDR ADC with exact ESP32-S31 inverted N-side formula */
    uint16_t lux = hw->pub_interact_lux;
    int ldr_raw = 0;
    if (ia->adc && adc_oneshot_read(ia->adc, ia->ldr_channel, &ldr_raw) == ESP_OK) {
#if CONFIG_IDF_TARGET_ESP32S31
        const bool inverted = ((unsigned)ia->ldr_channel & 1u) == 0u;
        int level = inverted ? (HW_LDR_S31_ZERO_CODE - ldr_raw) : (ldr_raw - HW_LDR_S31_ZERO_CODE);
        const int span = inverted ? HW_LDR_S31_ZERO_CODE : (HW_LDR_S31_HIGH_CODE - HW_LDR_S31_ZERO_CODE);
#else
        int level = ldr_raw;
        const int span = (int)HW_LDR_ADC_MAX;
#endif
        if (level < 0) level = 0;
        if (level > span) level = span;
        const int target_q8 = (level * 100 * 256 + span / 2) / span;
        if (!ia->ldr_filter_valid) {
            ia->ldr_filtered_q8 = target_q8;
            ia->ldr_filter_valid = true;
        } else {
            ia->ldr_filtered_q8 = (ia->ldr_filtered_q8 * 3 + target_q8 + 2) / 4;
        }
        int pct = (ia->ldr_filtered_q8 + 128) / 256;
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        lux = (uint16_t)(pct * 12);
    }

    portENTER_CRITICAL(&s_hw_mux);
    hw->pub_interact_ready = true;
    hw->pub_interact_lux = lux;
    hw->pub_interact_pir = pir;
    hw->pub_interact_key_l = ia->key_l_debounced;
    hw->pub_interact_key_r = ia->key_r_debounced;
    portEXIT_CRITICAL(&s_hw_mux);
}

/* ============================================================================
 * Module Discovery & Right-Slot Camera Probe (hello-mosaico proven logic)
 * ========================================================================== */

static mp_subboard_kind_t board_type_to_kind(uint8_t board_type)
{
    switch (board_type) {
    case MOSAICO_BOARD_TYPE_CAMERA:   return MP_SUBBOARD_CAMERA;
    case MOSAICO_BOARD_TYPE_INTERACT: return MP_SUBBOARD_INTERACT;
    case MOSAICO_BOARD_TYPE_HANDLE:   return MP_SUBBOARD_JOYSTICK;
    default:                          return MP_SUBBOARD_OTHER;
    }
}

static bool camera_right_port_probe(void)
{
    /* Toggle right-slot RST (GPIO46) / PWDN (GPIO47) across two awake/standby cycles
     * and check which camera SCCB address follows. Constant I2C ACKs cancel out. */
    const gpio_num_t reset = bsp_subboard_map_gpio(BSP_SUBBOARD_SLOT_RIGHT, GPIO_NUM_53);
    const gpio_num_t pwdn  = bsp_subboard_map_gpio(BSP_SUBBOARD_SLOT_RIGHT, GPIO_NUM_48);
    const gpio_config_t pins = {
        .pin_bit_mask = (UINT64_C(1) << (unsigned)reset) | (UINT64_C(1) << (unsigned)pwdn),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    static const uint8_t k_sensors[4] = { 0x21u, 0x30u, 0x3cu, 0x68u };
    i2c_master_bus_handle_t bus = bsp_subboard_get_i2c_bus();
    if (!bus) return false;

    uint8_t follows = (uint8_t)((1u << (sizeof(k_sensors) / sizeof(k_sensors[0]))) - 1u);
    esp_err_t err = gpio_set_level(pwdn, 0);
    if (err == ESP_OK) err = gpio_set_level(reset, 1);
    if (err == ESP_OK) err = gpio_config(&pins);

    for (unsigned step = 0u; err == ESP_OK && follows && step < 4u; ++step) {
        const bool awake = (step & 1u) == 0u;
        if (step > 0u) {
            err = gpio_set_level(pwdn, awake ? 0 : 1);
            if (err == ESP_OK) err = gpio_set_level(reset, awake ? 1 : 0);
        }
        vTaskDelay(pdMS_TO_TICKS(20));
        uint8_t ack = 0u;
        for (size_t i = 0u; err == ESP_OK && i < sizeof(k_sensors); ++i) {
            if (i2c_master_probe(bus, k_sensors[i], 25) == ESP_OK) {
                ack |= (uint8_t)(1u << i);
            }
        }
        follows &= awake ? ack : (uint8_t)~ack;
    }

    (void)gpio_reset_pin(reset);
    (void)gpio_reset_pin(pwdn);
    return (err == ESP_OK) && (follows != 0u);
}

static bool slot_is_valid_type(const mosaico_module_mgr_info_t *info, uint8_t expected,
                               bool allow_err_grace)
{
    if (info->presence != MOSAICO_MODULE_PRESENCE_PRESENT) return false;
    if (info->descriptor_state != MOSAICO_MODULE_DESCRIPTOR_VALID) return false;
    if (info->eeprom.board_type != expected) return false;
    if (info->last_error != ESP_OK && !allow_err_grace) return false;
    return true;
}

static void publish_module_state(esp_hw_state_t *hw)
{
    const bool wrong = hw->right_cam_desc || hw->cam_right_port;
    const bool cam_ok = hw->cam_present && !wrong;
    mp_subboard_kind_t left_k = hw->slot_left_det;
    mp_subboard_kind_t right_k = hw->slot_right_det;
    if (wrong) {
        right_k = MP_SUBBOARD_CAMERA;
        if (left_k == MP_SUBBOARD_CAMERA) left_k = MP_SUBBOARD_NONE;
    }
    hw->cam_wrong_slot = wrong;

    portENTER_CRITICAL(&s_hw_mux);
    hw->pub_slot_left = left_k;
    hw->pub_slot_right = right_k;
    hw->pub_camera_ready = cam_ok;
    hw->pub_camera_wrong_slot = wrong;
    hw->pub_joystick_ready = hw->joystick_det;
    portEXIT_CRITICAL(&s_hw_mux);
}

static void poll_modules(esp_hw_state_t *hw, TickType_t now)
{
    if (!hw->mgr_started) {
        if ((int32_t)(now - hw->mgr_retry_at) < 0) return;
        esp_err_t err = mosaico_module_mgr_init(NULL);
        if (err == ESP_OK) {
            hw->mgr_started = true;
            hw->mod_rescan_at = now + pdMS_TO_TICKS(HW_MODULE_RESCAN_MS);
            hw->mod_poll_at = now;
            ESP_LOGI(TAG, "mosaico_module_mgr started");
        } else {
            ESP_LOGW(TAG, "mosaico_module_mgr_init failed: %s", esp_err_to_name(err));
            hw->mgr_retry_at = now + pdMS_TO_TICKS(HW_MODULE_RETRY_MS);
            return;
        }
    }

    if ((int32_t)(now - hw->mod_poll_at) < 0) return;
    hw->mod_poll_at = now + pdMS_TO_TICKS(HW_MODULE_POLL_MS);

    /* Periodic 1500 ms descriptor rescan prevents stale board_type after rapid swaps */
    if ((int32_t)(now - hw->mod_rescan_at) >= 0) {
        for (unsigned s = 0u; s < MOSAICO_MODULE_MGR_SLOT_COUNT; ++s) {
            const mosaico_module_mgr_slot_t slot = (mosaico_module_mgr_slot_t)s;
            mosaico_module_mgr_info_t tmp = {0};
            if (mosaico_module_mgr_get_info(slot, &tmp) == ESP_OK &&
                (tmp.owner_state == MOSAICO_MODULE_OWNER_FREE ||
                 (hw->ia.claimed && slot == hw->ia.slot))) {
                (void)mosaico_module_mgr_request_rescan(slot);
            }
        }
        hw->mod_rescan_at = now + pdMS_TO_TICKS(HW_MODULE_RESCAN_MS);
    }

    mosaico_module_mgr_info_t linfo = {0};
    mosaico_module_mgr_info_t rinfo = {0};
    const bool l_ok = (mosaico_module_mgr_get_info(MOSAICO_MODULE_MGR_SLOT_LEFT, &linfo) == ESP_OK);
    const bool r_ok = (mosaico_module_mgr_get_info(MOSAICO_MODULE_MGR_SLOT_RIGHT, &rinfo) == ESP_OK);

    /* Shared-bus transient error grace for actively streaming camera */
    const bool cam_grace = (hw->cam != NULL && !hw->cam_closing && hw->cam_streaming &&
                            l_ok && linfo.owner_state == MOSAICO_MODULE_OWNER_CLAIMED &&
                            (now - hw->cam_last_frame_tick) < pdMS_TO_TICKS(HW_CAM_BUS_GRACE_MS));

    /* Shared-bus 500 ms timeout grace for claimed Interaction module */
    bool ia_grace_r = false;
    bool ia_grace_l = false;
    if (hw->ia.claimed && hw->ia.ready) {
        const mosaico_module_mgr_info_t *ai = (hw->ia.slot == MOSAICO_MODULE_MGR_SLOT_RIGHT)
                                            ? (r_ok ? &rinfo : NULL)
                                            : (l_ok ? &linfo : NULL);
        if (ai && ai->last_error == ESP_ERR_TIMEOUT &&
            ai->presence == MOSAICO_MODULE_PRESENCE_PRESENT &&
            ai->owner_state == MOSAICO_MODULE_OWNER_CLAIMED &&
            ai->descriptor_state == MOSAICO_MODULE_DESCRIPTOR_VALID &&
            ai->eeprom.board_type == MOSAICO_BOARD_TYPE_INTERACT) {
            if (!hw->ia.probe_err_pending) {
                hw->ia.probe_err_pending = true;
                hw->ia.probe_err_since = now;
            }
            if ((now - hw->ia.probe_err_since) < pdMS_TO_TICKS(HW_INTERACT_PROBE_GRACE_MS)) {
                if (hw->ia.slot == MOSAICO_MODULE_MGR_SLOT_RIGHT) ia_grace_r = true;
                else ia_grace_l = true;
            }
        } else {
            hw->ia.probe_err_pending = false;
        }
    }

    const bool prev_cam_present = hw->cam_present;
    const bool l_cam = l_ok && slot_is_valid_type(&linfo, MOSAICO_BOARD_TYPE_CAMERA, cam_grace);
    const bool r_cam = r_ok && slot_is_valid_type(&rinfo, MOSAICO_BOARD_TYPE_CAMERA, false);
    const bool r_ia  = r_ok && slot_is_valid_type(&rinfo, MOSAICO_BOARD_TYPE_INTERACT, ia_grace_r);
    const bool l_ia  = l_ok && slot_is_valid_type(&linfo, MOSAICO_BOARD_TYPE_INTERACT, ia_grace_l);

    hw->cam_present = l_cam;
    hw->right_cam_desc = r_cam;
    if (l_cam && !prev_cam_present) {
        hw->cam_retry_at = 0;
    }

    if (r_ia) {
        hw->interact_detected = true;
        hw->interact_detected_slot = MOSAICO_MODULE_MGR_SLOT_RIGHT;
    } else if (l_ia) {
        hw->interact_detected = true;
        hw->interact_detected_slot = MOSAICO_MODULE_MGR_SLOT_LEFT;
    } else {
        hw->interact_detected = false;
    }

    hw->slot_left_det = MP_SUBBOARD_NONE;
    if (l_ok && linfo.presence == MOSAICO_MODULE_PRESENCE_PRESENT &&
        linfo.descriptor_state == MOSAICO_MODULE_DESCRIPTOR_VALID &&
        (linfo.last_error == ESP_OK || cam_grace || ia_grace_l)) {
        hw->slot_left_det = board_type_to_kind(linfo.eeprom.board_type);
    }

    hw->slot_right_det = MP_SUBBOARD_NONE;
    if (r_ok && rinfo.presence == MOSAICO_MODULE_PRESENCE_PRESENT &&
        rinfo.descriptor_state == MOSAICO_MODULE_DESCRIPTOR_VALID &&
        (rinfo.last_error == ESP_OK || ia_grace_r)) {
        hw->slot_right_det = board_type_to_kind(rinfo.eeprom.board_type);
    }

    hw->joystick_det = (hw->slot_left_det == MP_SUBBOARD_JOYSTICK) ||
                       (hw->slot_right_det == MP_SUBBOARD_JOYSTICK);

    const bool right_absent = r_ok &&
                              rinfo.presence == MOSAICO_MODULE_PRESENCE_ABSENT &&
                              rinfo.owner_state == MOSAICO_MODULE_OWNER_FREE;
    const bool right_present = r_ok && rinfo.presence == MOSAICO_MODULE_PRESENCE_PRESENT;
    const bool left_absent = l_ok && linfo.presence == MOSAICO_MODULE_PRESENCE_ABSENT;

    hw->right_slot_free = right_absent && !hw->ia.claimed && !hw->interact_detected;
    if (right_present) {
        hw->cam_port_checked = false;
        hw->cam_right_port = false;
    } else if (left_absent && !hw->cam_right_port) {
        hw->cam_port_checked = false;
    }
    hw->cam_port_candidate = hw->right_slot_free &&
                             (l_cam || (l_ok && linfo.presence == MOSAICO_MODULE_PRESENCE_PRESENT &&
                                        linfo.last_error != ESP_OK));

    /* Run right-slot RST/PWDN SCCB probe before publishing so right-slot camera
     * (whose fixed-0x50 EEPROM aliases as left slot) never falsely marks left ready. */
    if (hw->right_slot_free && !hw->cam && !hw->cam_closing) {
        const bool need_immediate = hw->cam_port_candidate && !hw->cam_port_checked;
        const bool need_periodic = (hw->cam_right_port || !hw->cam_present) &&
                                   ((int32_t)(now - hw->cam_port_check_at) >= 0);
        if (need_immediate || need_periodic) {
            const bool right_hit = camera_right_port_probe();
            if (right_hit != hw->cam_right_port) {
                ESP_LOGW(TAG, "Camera right-slot probe: %s",
                         right_hit ? "CAMERA IN RIGHT SLOT (unsupported)" : "cleared");
            }
            hw->cam_right_port = right_hit;
            hw->cam_port_checked = true;
            hw->cam_port_check_at = xTaskGetTickCount() + pdMS_TO_TICKS(HW_CAM_PORT_RECHECK_MS);
        }
    }

    publish_module_state(hw);
}

/* ============================================================================
 * Dual BMM150 Magnetometers + Compass + Flip-Lens Hinge (every 100 ms)
 * ========================================================================== */

static void stop_magnetometers(esp_hw_state_t *hw)
{
    for (unsigned i = 0u; i < BSP_MAGNETOMETER_NUM; ++i) {
        if (!hw->mag_owned[i]) continue;
        struct bmm150_dev *dev = bsp_magnetometer_get_handle((bsp_magnetometer_t)i);
        if (dev) {
            struct bmm150_settings settings = { .pwr_mode = BMM150_POWERMODE_SUSPEND };
            (void)bmm150_set_op_mode(&settings, dev);
        }
        (void)bsp_magnetometer_deinit((bsp_magnetometer_t)i);
        hw->mag_owned[i] = false;
    }
}

static void poll_magnetometers(esp_hw_state_t *hw, TickType_t now)
{
    if ((int32_t)(now - hw->mag_poll_at) < 0) return;
    hw->mag_poll_at = now + pdMS_TO_TICKS(HW_MAG_POLL_MS);

    if (!hw->mag_activity_inited) {
        const factory_activity_config_t act_cfg = {
            .magnetic_delta_ut = 80u,
            .magnetic_noise_ut = 12u,
            .baseline_ms = 400u,
            .confirm_ms = 400u,
            .cooldown_ms = 400u,
            .max_sample_gap_ms = 600u,
            .magnetic_axes = 4u, /* Z axis: sensor 1 minus sensor 0 */
        };
        hw->mag_activity_inited = factory_activity_init(&hw->mag_activity, &act_cfg);
    }

    int32_t samples[BSP_MAGNETOMETER_NUM][3] = { {0, 0, 0}, {0, 0, 0} };
    bool chip_ok[BSP_MAGNETOMETER_NUM] = { false, false };
    uint8_t valid_axes = 0u;
    uint8_t overflow_axes = 0u;

    for (unsigned i = 0u; i < BSP_MAGNETOMETER_NUM; ++i) {
        if (hw->mag_retry_at[i] != 0 && (int32_t)(now - hw->mag_retry_at[i]) < 0) {
            continue;
        }
        esp_err_t err = ESP_OK;
        if (!bsp_magnetometer_get_handle((bsp_magnetometer_t)i)) {
            hw->mag_owned[i] = true;
            err = bsp_magnetometer_init((bsp_magnetometer_t)i);
        }
        struct bmm150_mag_data mag = {0};
        if (err == ESP_OK) {
            err = bsp_magnetometer_read((bsp_magnetometer_t)i, &mag);
        }
        if (err != ESP_OK) {
            hw->mag_retry_at[i] = now + pdMS_TO_TICKS(HW_MAG_RETRY_MS);
            continue;
        }
        chip_ok[i] = true;
        samples[i][0] = (int32_t)mag.x;
        samples[i][1] = (int32_t)mag.y;
        samples[i][2] = (int32_t)mag.z;
        /* Handle per-axis overflow (-32768) gracefully without discarding valid axes */
        for (unsigned axis = 0u; axis < 3u; ++axis) {
            uint8_t bit = (uint8_t)(1u << (3u * i + axis));
            if (samples[i][axis] != (int32_t)BMM150_OVERFLOW_OUTPUT) {
                valid_axes |= bit;
            } else {
                overflow_axes |= bit;
            }
        }
    }

    /* Compass heading & field magnitude from m0 (fallback to m1 if m0 X/Y clips) */
    bool mag_ok = false;
    float mx = 0.0f, my = 0.0f, mz = 0.0f;
    float heading_deg = 0.0f, field_ut = 0.0f;
    if ((valid_axes & 0x03u) == 0x03u) {
        mag_ok = true;
        mx = (float)samples[0][0];
        my = (float)samples[0][1];
        mz = ((valid_axes & 0x04u) != 0u) ? (float)samples[0][2] : 0.0f;
    } else if ((valid_axes & 0x18u) == 0x18u) {
        mag_ok = true;
        mx = (float)samples[1][0];
        my = (float)samples[1][1];
        mz = ((valid_axes & 0x20u) != 0u) ? (float)samples[1][2] : 0.0f;
    }
    if (mag_ok) {
        heading_deg = mp_atan2f(my, mx) * (180.0f / 3.14159265f);
        if (heading_deg < 0.0f) heading_deg += 360.0f;
        field_ut = mp_sqrtf(mx * mx + my * my + mz * mz);
    }

    /* Flip-lens hinge Z differential (m1.z - m0.z) */
    float hinge_dz = hw->pub_mag_hinge_dz_ut;
    if ((valid_axes & 0x24u) == 0x24u) {
        hinge_dz = (float)(samples[1][2] - samples[0][2]);
    }

    const bool cam_ok = hw->cam_present && !hw->cam_wrong_slot;
    if (hw->mag_activity_inited) {
        const uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000LL);
        factory_activity_magnetic(&hw->mag_activity, cam_ok ? valid_axes : 0u, samples, now_ms);
        const factory_activity_state_t *act = factory_activity_state(&hw->mag_activity);
        const unsigned facing = mp_eval_camera_facing(act);
        if (facing != MP_FACING_UNKNOWN) {
            const bool new_front = (facing == MP_FACING_FRONT);
            if (hw->facing_known && new_front != hw->cam_front_facing && cam_ok) {
                atomic_store_explicit(&hw->hinge_flip_event, true, memory_order_release);
            }
            hw->cam_front_facing = new_front;
            hw->facing_known = true;
        } else if (!cam_ok) {
            hw->facing_known = false;
            hw->cam_front_facing = false;
        }
    }

    portENTER_CRITICAL(&s_hw_mux);
    hw->pub_mag_valid = mag_ok || chip_ok[0] || chip_ok[1];
    hw->pub_mag0_valid = chip_ok[0];
    hw->pub_mag1_valid = chip_ok[1];
    hw->pub_mag_valid_axes = valid_axes;
    hw->pub_mag_overflow_axes = overflow_axes;
    if (chip_ok[0]) {
        if (valid_axes & 0x01u) hw->pub_mag0_x_ut = (float)samples[0][0];
        if (valid_axes & 0x02u) hw->pub_mag0_y_ut = (float)samples[0][1];
        if (valid_axes & 0x04u) hw->pub_mag0_z_ut = (float)samples[0][2];
    }
    if (chip_ok[1]) {
        if (valid_axes & 0x08u) hw->pub_mag1_x_ut = (float)samples[1][0];
        if (valid_axes & 0x10u) hw->pub_mag1_y_ut = (float)samples[1][1];
        if (valid_axes & 0x20u) hw->pub_mag1_z_ut = (float)samples[1][2];
    }
    if (mag_ok) {
        hw->pub_mag_x_ut = mx;
        hw->pub_mag_y_ut = my;
        hw->pub_mag_z_ut = mz;
        hw->pub_mag_heading_deg = heading_deg;
        hw->pub_mag_field_ut = field_ut;
    }
    hw->pub_mag_hinge_dz_ut = hinge_dz;
    hw->pub_camera_front_facing = hw->cam_front_facing;
    portEXIT_CRITICAL(&s_hw_mux);
}

/* ============================================================================
 * On-Demand Real DVP Camera Capture (mosaico_module_camera -> 240x180 RGB565)
 * ========================================================================== */

static bool camera_close_step(esp_hw_state_t *hw)
{
    hw->cam_closing = true;

    portENTER_CRITICAL(&s_hw_mux);
    hw->cam_streaming = false;
    portEXIT_CRITICAL(&s_hw_mux);

    const TickType_t now = xTaskGetTickCount();
    if (hw->cam_close_retry_at != 0 && (int32_t)(now - hw->cam_close_retry_at) < 0) {
        return false;
    }

    if (hw->cam) {
        if (hw->cam_flash_applied) {
            (void)mosaico_camera_flash_stop(hw->cam);
            hw->cam_flash_applied = false;
        }
        if (hw->cam_frame_pending) {
            esp_err_t rerr = mosaico_camera_return_frame(hw->cam, &hw->cam_frame);
            if (rerr != ESP_OK) {
                ESP_LOGW(TAG, "Camera return_frame on close failed: %s", esp_err_to_name(rerr));
                hw->cam_close_retry_at = now + pdMS_TO_TICKS(HW_CAM_CLOSE_RETRY_MS);
                return false;
            }
            hw->cam_frame_pending = false;
            memset(&hw->cam_frame, 0, sizeof(hw->cam_frame));
        }
        esp_err_t derr = mosaico_camera_del(hw->cam);
        if (derr != ESP_OK) {
            ESP_LOGW(TAG, "mosaico_camera_del retry needed: %s", esp_err_to_name(derr));
            hw->cam_close_retry_at = now + pdMS_TO_TICKS(HW_CAM_CLOSE_RETRY_MS);
            return false;
        }
        hw->cam = NULL;
        ESP_LOGI(TAG, "Camera stream closed & resources released");
    }

    hw->cam_closing = false;
    hw->cam_close_retry_at = 0;
    hw->cam_last_frame_tick = 0;
    hw->cam_started_tick = 0;
    return true;
}

static esp_err_t camera_open_stream(esp_hw_state_t *hw)
{
    if (!hw->cam_buf[0] || !hw->cam_buf[1]) return ESP_ERR_NO_MEM;

    mosaico_camera_config_t cfg = MOSAICO_CAMERA_DEFAULT_CONFIG();
    cfg.slot = MOSAICO_MODULE_MGR_SLOT_LEFT;
    cfg.width = 640u;
    cfg.height = 480u;
    cfg.pixel_format = V4L2_PIX_FMT_UYVY;
    cfg.buffer_count = 2u;
    cfg.frame_timeout_ms = HW_CAM_FRAME_WAIT_MS;
    cfg.discovery_timeout_ms = 1500u;

    esp_err_t err = mosaico_camera_new(&cfg, &hw->cam);
    if (err != ESP_OK) return err;

    err = mosaico_camera_open(hw->cam);
    if (err != ESP_OK) return err;

    err = mosaico_camera_start_stream(hw->cam);
    if (err != ESP_OK) return err;

    hw->cam_started_tick = xTaskGetTickCount();
    hw->cam_last_frame_tick = 0;
    hw->cam_flash_applied = false;
    ESP_LOGI(TAG, "Camera DVP stream started (640x480 UYVY -> 240x180 RGB565)");
    return ESP_OK;
}

static void poll_camera(esp_hw_state_t *hw, TickType_t now)
{
    if (hw->cam_closing) {
        (void)camera_close_step(hw);
        return;
    }

    const bool want_cam = atomic_load_explicit(&s_cam_wanted_req, memory_order_acquire) ||
                          atomic_load_explicit(&s_cam_mcp_hold_req, memory_order_acquire);
    const bool cam_ok = hw->mgr_started && hw->cam_present && !hw->cam_wrong_slot;

    if (!want_cam || !cam_ok) {
        if (hw->cam) {
            (void)camera_close_step(hw);
        }
        return;
    }

    if (!hw->cam) {
        if ((int32_t)(now - hw->cam_retry_at) < 0) return;
        esp_err_t err = camera_open_stream(hw);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Camera open failed: %s", esp_err_to_name(err));
            if (hw->cam) (void)camera_close_step(hw);
            hw->cam_retry_at = xTaskGetTickCount() + pdMS_TO_TICKS(HW_CAM_RETRY_MS);
            hw->cam_port_checked = false;
            return;
        }
    }

    /* Sync flash LED state */
    const bool want_flash = atomic_load_explicit(&s_flash_wanted_req, memory_order_acquire);
    if (want_flash != hw->cam_flash_applied) {
        esp_err_t ferr = want_flash ? mosaico_camera_flash_trigger(hw->cam)
                                    : mosaico_camera_flash_stop(hw->cam);
        if (ferr == ESP_OK) {
            hw->cam_flash_applied = want_flash;
        }
    }

    /* Capture one DVP frame */
    esp_err_t err = mosaico_camera_get_frame(hw->cam, &hw->cam_frame);
    if (err == ESP_OK) {
        hw->cam_frame_pending = true;
        if (!hw->cam_frame.data || hw->cam_frame.pixel_format != V4L2_PIX_FMT_UYVY ||
            hw->cam_frame.width < 2u || hw->cam_frame.height == 0u) {
            err = ESP_ERR_INVALID_SIZE;
        }
        if (err == ESP_OK) {
            err = esp_cache_msync((void *)hw->cam_frame.data, hw->cam_frame.size,
                                  ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_INVALIDATE);
        }
        uint8_t front = atomic_load_explicit(&hw->cam_front_idx, memory_order_acquire) & 1u;
        uint8_t back = (uint8_t)(1u - front);
        if (err == ESP_OK) {
            bool ok = factory_camera_preview_convert(
                (const uint8_t *)hw->cam_frame.data, hw->cam_frame.size,
                hw->cam_frame.width, hw->cam_frame.height,
                hw->cam_frame.bytes_per_line,
                hw->cam_buf[back], (size_t)ESP_PREVIEW_W * ESP_PREVIEW_H,
                (uint32_t)ESP_PREVIEW_W, (uint32_t)ESP_PREVIEW_H, false);
            if (!ok) err = ESP_ERR_INVALID_SIZE;
        }

        const esp_err_t ret_err = mosaico_camera_return_frame(hw->cam, &hw->cam_frame);
        if (ret_err == ESP_OK) {
            hw->cam_frame_pending = false;
            memset(&hw->cam_frame, 0, sizeof(hw->cam_frame));
        } else {
            /* Ownership return failed: tear down immediately without stall grace */
            ESP_LOGW(TAG, "Camera return_frame failed: %s", esp_err_to_name(ret_err));
            (void)camera_close_step(hw);
            hw->cam_retry_at = xTaskGetTickCount() + pdMS_TO_TICKS(HW_CAM_RETRY_MS);
            hw->cam_port_checked = false;
            return;
        }

        if (err == ESP_OK) {
            portENTER_CRITICAL(&s_hw_mux);
            atomic_store_explicit(&hw->cam_front_idx, back, memory_order_release);
            hw->cam_seq++;
            hw->cam_streaming = true;
            portEXIT_CRITICAL(&s_hw_mux);
            hw->cam_last_frame_tick = xTaskGetTickCount();
            return;
        }
    }

    /* Stop publishing stale frames on a missed dequeue. Try one local
     * restart before falling back to full close/discovery with backoff. */
    const TickType_t last = hw->cam_last_frame_tick ? hw->cam_last_frame_tick : hw->cam_started_tick;
    const bool soft_gap = err == ESP_ERR_TIMEOUT || err == ESP_ERR_INVALID_RESPONSE ||
                          err == ESP_ERR_INVALID_SIZE;
    const TickType_t gap = xTaskGetTickCount() - last;
    if (soft_gap && gap >= pdMS_TO_TICKS(HW_CAM_FRAME_WAIT_MS)) {
        portENTER_CRITICAL(&s_hw_mux);
        hw->cam_streaming = false;
        portEXIT_CRITICAL(&s_hw_mux);
    }
    if (soft_gap && gap < pdMS_TO_TICKS(HW_CAM_STALL_MS)) return;
    if (soft_gap && hw->cam_last_frame_tick && !hw->cam_frame_pending &&
        (atomic_load_explicit(&s_cam_wanted_req, memory_order_acquire) ||
         atomic_load_explicit(&s_cam_mcp_hold_req, memory_order_acquire))) {
        hw->cam_flash_applied = false;
        if (mosaico_camera_stop_stream(hw->cam) == ESP_OK &&
            mosaico_camera_start_stream(hw->cam) == ESP_OK) {
            hw->cam_last_frame_tick = 0;
            hw->cam_started_tick = xTaskGetTickCount();
            ESP_LOGW(TAG, "Camera preview restarted after %u ms gap", (unsigned)pdTICKS_TO_MS(gap));
            return;
        }
    }

    ESP_LOGW(TAG, "Camera stalled/error (%s); releasing stream", esp_err_to_name(err));
    (void)camera_close_step(hw);
    hw->cam_retry_at = xTaskGetTickCount() + pdMS_TO_TICKS(HW_CAM_RETRY_MS);
    hw->cam_port_checked = false;
}

/* ============================================================================
 * Dedicated PSRAM-Stack Background Hardware Worker Task
 * ========================================================================== */

static void mp_hw_worker(void *arg)
{
    esp_hw_state_t *hw = (esp_hw_state_t *)arg;

    /* Mount SPI NAND on BSP_NAND_SPI_HOST (native SPI2_HOST) immediately (independent
     * of shared I2C0) at low priority so it never delays the first Home frame or preempts render. */
    if (!atomic_load_explicit(&hw->stop_req, memory_order_acquire)) {
        bool nand_ok = mp_storage_init();
        atomic_store_explicit(&hw->storage_done, nand_ok ? 1 : -1, memory_order_release);
    }
    vTaskPrioritySet(NULL, HW_WORKER_PRIO);

    /* CRITICAL BOOT ORDER: Wait for BMI270 motion snapshot (or 1500 ms fallback)
     * so board_audio_init() finishes resetting shared I2C0 on v1.0 boards first! */
    const TickType_t boot_deadline = xTaskGetTickCount() + pdMS_TO_TICKS(HW_BOOT_WAIT_MS);
    while (!atomic_load_explicit(&hw->stop_req, memory_order_acquire)) {
        mosaico_board_motion_snapshot_t mot = {0};
        if (mosaico_board_motion_snapshot(&mot) && mot.valid) {
            break;
        }
        if ((int32_t)(xTaskGetTickCount() - boot_deadline) >= 0) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    while (!atomic_load_explicit(&hw->stop_req, memory_order_acquire)) {
        const TickType_t now = xTaskGetTickCount();
        poll_modules(hw, now);
        poll_magnetometers(hw, now);
        poll_interact(hw, now);
        poll_camera(hw, now);

        if (hw->cam != NULL && !hw->cam_closing) {
            /* Streaming: yield 1 tick so DQBUF paces frame rate smoothly */
            vTaskDelay(1);
        } else {
            /* Idle: responsive 20 ms tick for instant LED/IR/camera wake */
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }

    /* Clean shutdown sequence */
    for (int tries = 0; tries < 8 && (hw->cam != NULL || hw->cam_closing); ++tries) {
        if (camera_close_step(hw)) break;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    interact_teardown(hw);
    stop_magnetometers(hw);
    if (hw->mgr_started) {
        (void)mosaico_module_mgr_deinit();
        hw->mgr_started = false;
    }

    atomic_store_explicit(&hw->worker_done, true, memory_order_release);
    vTaskDeleteWithCaps(NULL);
}

#endif /* ESP_PLATFORM */

/* ============================================================================
 * Public Hardware Bridge API
 * ========================================================================== */

#ifdef ESP_PLATFORM
static StaticSemaphore_t s_wifi_rich_mtx_buf;
static SemaphoreHandle_t s_wifi_rich_mtx;
static void pocket_wifi_scan_begin(uint16_t count, void *ctx);
static void pocket_wifi_scan_item(const uint8_t *ssid, size_t ssid_len,
                                  const uint8_t bssid[6], int8_t rssi,
                                  uint8_t channel, bool secured, void *ctx);
static void pocket_wifi_scan_end(void *ctx);
static const mosaico_board_wifi_scan_tap_t s_wifi_scan_tap = {
    .on_begin = pocket_wifi_scan_begin,
    .on_item = pocket_wifi_scan_item,
    .on_end = pocket_wifi_scan_end,
};
#endif

void mp_hw_init(mp_shell_t *sh)
{
#ifdef ESP_PLATFORM
    mp_storage_prepare_lock();
    bool nand_ok = mp_storage_is_mounted();
    bool need_sync_storage = !nand_ok;
    if (need_sync_storage) {
        mp_storage_begin_async_mount();
    }
#else
    bool nand_ok = mp_storage_init();
    if (nand_ok && sh && sh->store) {
        mp_storage_echo_sync_store(sh->store);
    }
#endif
    mp_transfer_http_set_echo_delete_cb(on_remote_echo_deleted);
    mp_transfer_ble_set_echo_delete_cb(on_remote_echo_deleted);
#ifdef ESP_PLATFORM
    atomic_store_explicit(&s_remote_echo_del_mask, 0u, memory_order_release);
#else
    s_remote_echo_del_mask = 0u;
    if (!nand_ok && !s_photos) {
        s_photos = (esp_photo_t *)psram_calloc(ESP_PHOTO_MAX, sizeof(esp_photo_t));
    }
#endif
    s_photo_count = 0;
    s_photo_seq = 0u;
    s_clock_prev_ms = 0u;
    s_clock_rem_ms = 0u;
    s_http_poll_prev_ms = 0u;
    int64_t init_ep = (sh && sh->store && sh->store->last_epoch_s)
        ? (int64_t)sh->store->last_epoch_s : 1796990400LL;
#ifdef ESP_PLATFORM
    if (!s_photo_mtx) s_photo_mtx = xSemaphoreCreateMutexStatic(&s_photo_mtx_buf);
    if (!s_wifi_rich_mtx) s_wifi_rich_mtx = xSemaphoreCreateMutexStatic(&s_wifi_rich_mtx_buf);
    mosaico_board_wifi_scan_tap_set(&s_wifi_scan_tap, NULL);
    atomic_store_explicit(&s_offline_epoch, init_ep, memory_order_release);
    atomic_store_explicit(&s_hw_closing, false, memory_order_release);
#else
    s_offline_epoch = init_ep;
#endif
    if (sh && sh->store) (void)mp_tz_apply(sh->store);
    mp_tz_net_init();
    mp_weather_net_init();
    mp_radar_net_init();

    if (sh) {
        sh->sensors.imu_valid = true;
        sh->sensors.az_g = 1.0f;
        sh->sensors.battery_valid = false;
    }

#ifdef ESP_PLATFORM
    atomic_store_explicit(&s_cam_wanted_req, false, memory_order_release);
    atomic_store_explicit(&s_cam_mcp_hold_req, false, memory_order_release);
    atomic_store_explicit(&s_flash_wanted_req, false, memory_order_release);
    mp_vision_cancel();

    if (!s_hw) {
        esp_hw_state_t *hw = (esp_hw_state_t *)psram_calloc(1u, sizeof(esp_hw_state_t));
        if (hw) {
            hw->cam_buf[0] = (uint16_t *)psram_calloc((size_t)ESP_PREVIEW_W * ESP_PREVIEW_H, sizeof(uint16_t));
            hw->cam_buf[1] = (uint16_t *)psram_calloc((size_t)ESP_PREVIEW_W * ESP_PREVIEW_H, sizeof(uint16_t));
            atomic_init(&hw->stop_req, false);
            atomic_init(&hw->worker_done, true);
            atomic_init(&hw->storage_done, 0);
            atomic_init(&hw->cam_front_idx, 0u);
            atomic_init(&hw->hinge_flip_event, false);
            atomic_init(&hw->led_dirty, false);
            atomic_init(&hw->ir_pending, false);

            s_hw = hw;
            if (xTaskCreatePinnedToCoreWithCaps(
                    mp_hw_worker, "mp_hw_worker", HW_WORKER_STACK_BYTES, hw,
                    HW_WORKER_MOUNT_PRIO, &hw->worker_task, HW_WORKER_CORE,
                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) {
                atomic_store_explicit(&hw->worker_done, false, memory_order_release);
                need_sync_storage = false;
            } else {
                ESP_LOGE(TAG, "Failed to start mp_hw_worker task");
                hw->worker_task = NULL;
            }
        }
    }
    if (need_sync_storage || (nand_ok && (!s_hw || !s_hw->worker_task))) {
        nand_ok = mp_storage_init();
        if (nand_ok && sh && sh->store) {
            (void)mp_storage_echo_apply_cached(sh->store);
        } else if (!nand_ok) {
            photo_lock();
            if (!s_photos) s_photos = (esp_photo_t *)psram_calloc(ESP_PHOTO_MAX, sizeof(esp_photo_t));
            photo_unlock();
        }
    }
#endif
}

void mp_hw_deinit(void)
{
    mp_tz_net_wait_idle(500u);
    mp_weather_net_stop();
    mp_radar_net_stop();
    mp_transfer_http_stop();
    mp_espnow_stop_all();
    mp_ble_scan_stop();
    mp_transfer_ble_stop();
#ifdef ESP_PLATFORM
    (void)bsp_motor_set_strength(0);
    atomic_store_explicit(&s_cam_wanted_req, false, memory_order_release);
    atomic_store_explicit(&s_cam_mcp_hold_req, false, memory_order_release);
    atomic_store_explicit(&s_flash_wanted_req, false, memory_order_release);
    atomic_store_explicit(&s_hw_closing, true, memory_order_release);
    mp_vision_cancel();
    for (int i = 0; i < 100 && atomic_load_explicit(&s_cam_waiters, memory_order_acquire) > 0; ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    if (s_hw) {
        esp_hw_state_t *hw = s_hw;
        bool stopped = true;
        if (hw->worker_task) {
            atomic_store_explicit(&hw->stop_req, true, memory_order_release);
            stopped = false;
            for (int i = 0; i < 200; ++i) {
                if (atomic_load_explicit(&hw->worker_done, memory_order_acquire)) {
                    stopped = true;
                    break;
                }
                vTaskDelay(pdMS_TO_TICKS(10));
            }
            hw->worker_task = NULL;
        }
        if (stopped && atomic_load_explicit(&s_cam_waiters, memory_order_acquire) == 0) {
            portENTER_CRITICAL(&s_hw_mux);
            s_hw = NULL;
            portEXIT_CRITICAL(&s_hw_mux);
            free(hw->cam_buf[0]);
            free(hw->cam_buf[1]);
            free(hw);
        }
    }
#endif
    mp_storage_deinit();
    photo_lock();
    free(s_photos);
    s_photos = NULL;
    s_photo_count = 0;
    photo_unlock();
}

void mp_hw_set_camera_wanted(bool want)
{
#ifdef ESP_PLATFORM
    atomic_store_explicit(&s_cam_wanted_req, want, memory_order_release);
#else
    (void)want;
#endif
}

uint32_t mp_hw_current_epoch_s(void)
{
#ifdef ESP_PLATFORM
    mosaico_board_clock_snapshot_t clk;
    if (mosaico_board_clock_snapshot(&clk) && clk.synchronized && clk.unix_time > 0) {
        return (uint32_t)clk.unix_time;
    }
    int64_t ep = atomic_load_explicit(&s_offline_epoch, memory_order_acquire);
    return (ep > 0) ? (uint32_t)ep : 0u;
#else
    if (s_offline_epoch > 0) return (uint32_t)s_offline_epoch;
    time_t t = time(NULL);
    return (t > 0) ? (uint32_t)t : 0u;
#endif
}

void mp_hw_poll_sensors(mp_shell_t *sh, uint32_t now_ms)
{
    if (!sh) return;
    (void)now_ms;
#ifdef ESP_PLATFORM
    /* 1. Clock snapshot (active TZ via localtime_r, wrap-safe delta for offline clock) */
    mosaico_board_clock_snapshot_t clk;
    if (mosaico_board_clock_snapshot(&clk) && clk.synchronized) {
        sh->sensors.year = (uint16_t)(clk.local_time.tm_year + 1900);
        sh->sensors.month = (uint8_t)(clk.local_time.tm_mon + 1);
        sh->sensors.day = (uint8_t)clk.local_time.tm_mday;
        sh->sensors.weekday = (uint8_t)clk.local_time.tm_wday;
        sh->sensors.hour = (uint8_t)clk.local_time.tm_hour;
        sh->sensors.minute = (uint8_t)clk.local_time.tm_min;
        sh->sensors.second = (uint8_t)clk.local_time.tm_sec;
        sh->sensors.epoch_s = (uint32_t)clk.unix_time;
        sh->sensors.time_synced = true;
        atomic_store_explicit(&s_offline_epoch, (int64_t)clk.unix_time, memory_order_release);
        s_clock_prev_ms = now_ms;
        s_clock_rem_ms = 0u;
        if (sh->store) sh->store->last_epoch_s = (uint32_t)clk.unix_time;
    } else {
        sh->sensors.time_synced = false;
        uint32_t dms = (s_clock_prev_ms == 0u) ? 0u : (uint32_t)(now_ms - s_clock_prev_ms);
        s_clock_prev_ms = now_ms;
        s_clock_rem_ms += dms;
        int64_t off_ep = atomic_load_explicit(&s_offline_epoch, memory_order_acquire);
        if (s_clock_rem_ms >= 1000u) {
            off_ep += (int64_t)(s_clock_rem_ms / 1000u);
            atomic_store_explicit(&s_offline_epoch, off_ep, memory_order_release);
            s_clock_rem_ms %= 1000u;
        }
        time_t t = (time_t)off_ep;
        struct tm lt;
        if (localtime_r(&t, &lt)) {
            sh->sensors.year = (uint16_t)(lt.tm_year + 1900);
            sh->sensors.month = (uint8_t)(lt.tm_mon + 1);
            sh->sensors.day = (uint8_t)lt.tm_mday;
            sh->sensors.weekday = (uint8_t)lt.tm_wday;
            sh->sensors.hour = (uint8_t)lt.tm_hour;
            sh->sensors.minute = (uint8_t)lt.tm_min;
            sh->sensors.second = (uint8_t)lt.tm_sec;
        }
        sh->sensors.epoch_s = (uint32_t)off_ep;
    }

    /* 2. Network & authoritative XiaoZhi binding snapshot */
    mosaico_board_network_snapshot_t net;
    if (mosaico_board_network_snapshot(&net)) {
        sh->sensors.wifi_online = (net.state == MOSAICO_BOARD_NETWORK_ONLINE);
        sh->sensors.wifi_state = (uint8_t)net.state;
        snprintf(sh->sensors.wifi_ssid, sizeof(sh->sensors.wifi_ssid), "%s", net.ssid);
        snprintf(sh->sensors.wifi_ipv4, sizeof(sh->sensors.wifi_ipv4), "%s", net.ipv4);
        sh->sensors.wifi_rssi = net.rssi;
    }

    if (mp_tz_net_tick(sh, now_ms)) {
        mp_tz_sync_sensors(&sh->sensors);
        sh->dirty = true;
        if (sh->ctx.request_save) sh->ctx.request_save(&sh->ctx);
    }

    mosaico_voice_binding_snapshot_t bsnap;
    memset(&bsnap, 0, sizeof(bsnap));
    mosaico_voice_get_binding_snapshot(&bsnap);
    bool voice_rdy = mosaico_voice_is_ready();
    uint8_t bstate = (uint8_t)bsnap.state;
    if (voice_rdy) {
        bstate = (uint8_t)MP_XZ_BIND_READY;
    } else if (!sh->sensors.wifi_online && bstate == (uint8_t)MP_XZ_BIND_UNAVAILABLE) {
        bstate = (uint8_t)MP_XZ_BIND_WAITING_WIFI;
    }
    sh->sensors.xiaozhi_binding_state = bstate;
    sh->sensors.xiaozhi_ready = voice_rdy || (bstate == (uint8_t)MP_XZ_BIND_READY);
    snprintf(sh->sensors.xiaozhi_status_msg, sizeof(sh->sensors.xiaozhi_status_msg), "%.47s", bsnap.message);
    if (bstate == (uint8_t)MP_XZ_BIND_REQUIRED && bsnap.code[0] != '\0') {
        size_t clen = strlen(bsnap.code);
        bool all_digits = (clen == 6u);
        for (size_t i = 0; all_digits && i < clen; ++i) {
            if (bsnap.code[i] < '0' || bsnap.code[i] > '9') all_digits = false;
        }
        if (all_digits) {
            strlcpy(sh->sensors.xiaozhi_activation_code, bsnap.code, sizeof(sh->sensors.xiaozhi_activation_code));
        } else {
            sh->sensors.xiaozhi_activation_code[0] = '\0';
        }
    } else {
        sh->sensors.xiaozhi_activation_code[0] = '\0';
    }

    /* 3. The first power event can precede product startup. Wait for a known power source. */
    int pct = 0;
    bool mounted = tud_mounted();
    sh->sensors.usb_suspended = mounted && tud_suspended();
    sh->sensors.usb_connected = mounted && !sh->sensors.usb_suspended;
    sh->sensors.battery_valid = mosaico_rt_external_power(&sh->sensors.charging) &&
                                mosaico_board_get_battery_percent(&pct) && pct >= 0 && pct <= 100;
    if (sh->sensors.battery_valid) {
        int cpct = mp_clampi(pct, 0, 100);
        sh->sensors.battery_pct = (uint8_t)cpct;
    }

    /* 4. BMI270 motion snapshot (+X=right/Roll, +Y=up/Pitch, +Z=out of screen) */
    mosaico_board_motion_snapshot_t mot;
    if (mosaico_board_motion_snapshot(&mot) && mot.valid) {
        sh->sensors.imu_valid = true;
        sh->sensors.raw_ax_g = mot.acceleration_x_g;
        sh->sensors.raw_ay_g = mot.acceleration_y_g;
        sh->sensors.raw_az_g = mot.acceleration_z_g;
        sh->sensors.ax_g = mot.acceleration_x_g;
        sh->sensors.ay_g = mot.acceleration_y_g;
        sh->sensors.az_g = mot.acceleration_z_g;
        sh->sensors.pitch_deg = mp_atan2f(mot.acceleration_y_g,
            mp_sqrtf(mot.acceleration_x_g * mot.acceleration_x_g +
                     mot.acceleration_z_g * mot.acceleration_z_g)) * (180.0f / 3.14159265f);
        sh->sensors.roll_deg = mp_atan2f(mot.acceleration_x_g,
            mp_sqrtf(mot.acceleration_y_g * mot.acceleration_y_g +
                     mot.acceleration_z_g * mot.acceleration_z_g)) * (180.0f / 3.14159265f);
    }

    /* 5. Dynamic expansion modules, Dual BMM150 compass/hinge, and Interaction I/O */
    if (s_hw) {
        portENTER_CRITICAL(&s_hw_mux);
        sh->sensors.mag_valid = s_hw->pub_mag_valid;
        sh->sensors.mag_x_ut = s_hw->pub_mag_x_ut;
        sh->sensors.mag_y_ut = s_hw->pub_mag_y_ut;
        sh->sensors.mag_z_ut = s_hw->pub_mag_z_ut;
        sh->sensors.mag_heading_deg = s_hw->pub_mag_heading_deg;
        sh->sensors.mag_field_ut = s_hw->pub_mag_field_ut;
        sh->sensors.mag_hinge_dz_ut = s_hw->pub_mag_hinge_dz_ut;
        sh->sensors.mag0_valid = s_hw->pub_mag0_valid;
        sh->sensors.mag1_valid = s_hw->pub_mag1_valid;
        sh->sensors.mag_valid_axes = s_hw->pub_mag_valid_axes;
        sh->sensors.mag_overflow_axes = s_hw->pub_mag_overflow_axes;
        sh->sensors.mag0_x_ut = s_hw->pub_mag0_x_ut;
        sh->sensors.mag0_y_ut = s_hw->pub_mag0_y_ut;
        sh->sensors.mag0_z_ut = s_hw->pub_mag0_z_ut;
        sh->sensors.mag1_x_ut = s_hw->pub_mag1_x_ut;
        sh->sensors.mag1_y_ut = s_hw->pub_mag1_y_ut;
        sh->sensors.mag1_z_ut = s_hw->pub_mag1_z_ut;

        sh->sensors.slot_left = s_hw->pub_slot_left;
        sh->sensors.slot_right = s_hw->pub_slot_right;
        sh->sensors.camera_ready = s_hw->pub_camera_ready;
        sh->sensors.camera_wrong_slot = s_hw->pub_camera_wrong_slot;
        sh->sensors.camera_streaming = s_hw->cam_streaming;
        sh->sensors.camera_front_facing = s_hw->pub_camera_front_facing;

        sh->sensors.interact_ready = s_hw->pub_interact_ready;
        sh->sensors.interact_lux = s_hw->pub_interact_lux;
        sh->sensors.interact_pir_present = s_hw->pub_interact_pir;
        sh->sensors.raw_interact_key_l = s_hw->pub_interact_key_l;
        sh->sensors.raw_interact_key_r = s_hw->pub_interact_key_r;
        sh->sensors.interact_key_l = s_hw->pub_interact_key_l;
        sh->sensors.interact_key_r = s_hw->pub_interact_key_r;
        sh->sensors.joystick_ready = s_hw->pub_joystick_ready;
        sh->sensors.joy_x = sh->sensors.raw_joy_x;
        sh->sensors.joy_y = sh->sensors.raw_joy_y;
        portEXIT_CRITICAL(&s_hw_mux);

        if (atomic_exchange_explicit(&s_hw->hinge_flip_event, false, memory_order_acq_rel)) {
            sh->sensors.camera_hinge_flip_event = true;
        }
    }

    /* 6. Complete one-shot async SPI NAND mount handoff, then drain remote Echo deletions */
    if (s_hw) {
        int8_t sd = atomic_load_explicit(&s_hw->storage_done, memory_order_acquire);
        if ((sd == 1 || sd == -1) &&
            atomic_compare_exchange_strong_explicit(
                &s_hw->storage_done, &sd, 2, memory_order_acq_rel, memory_order_acquire)) {
            if (sd == 1) {
                bool changed = sh->store && mp_storage_echo_apply_cached(sh->store);
                if (changed || sh->view != MP_SHELL_HOME || sh->settings_open) {
                    sh->dirty = true;
                }
            } else {
                photo_lock();
                if (!s_photos) s_photos = (esp_photo_t *)psram_calloc(ESP_PHOTO_MAX, sizeof(esp_photo_t));
                photo_unlock();
            }
        }
    }
    uint8_t del_mask = atomic_exchange_explicit(&s_remote_echo_del_mask, 0u, memory_order_acq_rel);
    if (del_mask != 0u) {
        for (int i = 0; i < MP_ECHO_SLOTS; ++i) {
            if (del_mask & (uint8_t)(1u << i)) {
                mp_audio_echo_delete(&sh->audio, i);
                if (sh->store) {
                    sh->store->echo_slots[i].valid = 0u;
                    sh->store->echo_slots[i].duration_ds = 0u;
                    sh->store->echo_slots[i].repeat_daily = 0u;
                }
            }
        }
        if (sh->ctx.request_save) sh->ctx.request_save(&sh->ctx);
    }
    uint8_t imp_mask = mp_media_take_echo_import_mask();
    if (imp_mask != 0u) {
        for (int i = 0; i < MP_ECHO_SLOTS; ++i) {
            if (imp_mask & (uint8_t)(1u << i)) {
                mp_audio_echo_delete(&sh->audio, i);
                if (sh->store) {
                    sh->store->echo_slots[i].hour = sh->sensors.hour % 24u;
                    sh->store->echo_slots[i].minute = sh->sensors.minute % 60u;
                    sh->store->echo_slots[i].pitch_mode = 0u;
                    sh->store->echo_slots[i].repeat_daily = 0u;
                }
            }
        }
        if (sh->store) {
            mp_storage_echo_sync_store(sh->store);
            if (sh->ctx.request_save) sh->ctx.request_save(&sh->ctx);
        }
    }
    if ((uint32_t)(now_ms - s_http_poll_prev_ms) >= 500u) {
        s_http_poll_prev_ms = now_ms;
        mp_transfer_http_poll();
    }
#endif
}

void mp_hw_haptic(mp_ctx_t *ctx, mp_haptic_t pat)
{
    if (!ctx || !ctx->store || !ctx->store->haptics_on) return;
#ifdef ESP_PLATFORM
    mosaico_haptic_t hp = MOSAICO_HAPTIC_TICK;
    switch (pat) {
    case MP_HAPTIC_CLICK:  hp = MOSAICO_HAPTIC_CLICK; break;
    case MP_HAPTIC_DOUBLE: hp = MOSAICO_HAPTIC_DOUBLE; break;
    case MP_HAPTIC_ALERT:  hp = MOSAICO_HAPTIC_ALERT; break;
    case MP_HAPTIC_HEAVY:  hp = MOSAICO_HAPTIC_ALERT; break;
    case MP_HAPTIC_SOFT:
    case MP_HAPTIC_TICK:
    default:               hp = MOSAICO_HAPTIC_TICK; break;
    }
    mosaico_rt_haptic(hp);
#else
    (void)pat;
#endif
}

void mp_hw_haptic_pwm(mp_ctx_t *ctx, uint8_t strength_pct)
{
    if (!ctx || !ctx->store || (!ctx->store->haptics_on && strength_pct > 0u)) strength_pct = 0u;
    if (strength_pct > 100u) strength_pct = 100u;
#ifdef ESP_PLATFORM
    (void)bsp_motor_set_strength(strength_pct);
#else
    (void)strength_pct;
#endif
}

void mp_hw_set_interact_leds(mp_ctx_t *ctx, const uint32_t rgb6[6])
{
    (void)ctx;
    if (!rgb6) return;
#ifdef ESP_PLATFORM
    if (!s_hw) return;
    portENTER_CRITICAL(&s_hw_mux);
    memcpy(s_hw->led_pending, rgb6, sizeof(s_hw->led_pending));
    s_hw->led_has_user_val = true;
    portEXIT_CRITICAL(&s_hw_mux);
    atomic_store_explicit(&s_hw->led_dirty, true, memory_order_release);
#endif
}

void mp_hw_send_ir_nec(mp_ctx_t *ctx, uint16_t addr, uint16_t cmd)
{
    (void)ctx;
#ifdef ESP_PLATFORM
    if (!s_hw) return;
    portENTER_CRITICAL(&s_hw_mux);
    s_hw->ir_pending_addr = addr;
    s_hw->ir_pending_cmd = cmd;
    portEXIT_CRITICAL(&s_hw_mux);
    atomic_store_explicit(&s_hw->ir_pending, true, memory_order_release);
#else
    (void)addr;
    (void)cmd;
#endif
}

bool mp_hw_camera_grab(mp_ctx_t *ctx, const uint16_t **out_rgb565, int *out_w, int *out_h, uint32_t *out_seq)
{
    if (!ctx || !ctx->sensors) return false;
    if (!ctx->sensors->camera_ready || !ctx->sensors->camera_streaming) return false;
#ifdef ESP_PLATFORM
    if (!s_hw) return false;
    portENTER_CRITICAL(&s_hw_mux);
    const bool streaming = s_hw->cam_streaming;
    const uint8_t idx = atomic_load_explicit(&s_hw->cam_front_idx, memory_order_acquire) & 1u;
    const uint32_t seq = s_hw->cam_seq;
    const uint16_t *buf = s_hw->cam_buf[idx];
    portEXIT_CRITICAL(&s_hw_mux);

    if (!streaming || !buf || seq == 0u) return false;
    if (out_rgb565) *out_rgb565 = buf;
    if (out_w) *out_w = ESP_PREVIEW_W;
    if (out_h) *out_h = ESP_PREVIEW_H;
    if (out_seq) *out_seq = seq;
    return true;
#else
    (void)out_rgb565;
    (void)out_w;
    (void)out_h;
    (void)out_seq;
    return false;
#endif
}

bool mp_hw_camera_copy_latest(mp_ctx_t *ctx, uint16_t *dst_rgb565, size_t cap_pixels,
                              int *out_w, int *out_h, uint32_t *out_seq)
{
    if (!ctx || !dst_rgb565 || cap_pixels == 0u) return false;
    if (ctx->camera_grab_frame && ctx->camera_grab_frame != mp_hw_camera_grab) {
        const uint16_t *frame = NULL;
        int w = 0, h = 0;
        uint32_t seq = 0u;
        if (!ctx->camera_grab_frame(ctx, &frame, &w, &h, &seq) ||
            !frame || w <= 0 || h <= 0 || (size_t)w * (size_t)h > cap_pixels) {
            return false;
        }
        memcpy(dst_rgb565, frame, (size_t)w * (size_t)h * sizeof(uint16_t));
        if (out_w) *out_w = w;
        if (out_h) *out_h = h;
        if (out_seq) *out_seq = seq;
        return true;
    }
#ifdef ESP_PLATFORM
    if (!ctx->sensors || !ctx->sensors->camera_ready || !ctx->sensors->camera_streaming) return false;
    const size_t pixels = (size_t)ESP_PREVIEW_W * ESP_PREVIEW_H;
    if (cap_pixels < pixels) return false;
    for (int attempt = 0; attempt < 3; ++attempt) {
        bool streaming = false;
        uint8_t idx = 0u;
        uint32_t seq = 0u;
        const uint16_t *buf = NULL;
        portENTER_CRITICAL(&s_hw_mux);
        esp_hw_state_t *hw = s_hw;
        if (hw) {
            streaming = hw->cam_streaming;
            idx = atomic_load_explicit(&hw->cam_front_idx, memory_order_acquire) & 1u;
            seq = hw->cam_seq;
            buf = hw->cam_buf[idx];
        }
        portEXIT_CRITICAL(&s_hw_mux);
        if (!hw || !streaming || !buf || seq == 0u) return false;

        memcpy(dst_rgb565, buf, pixels * sizeof(uint16_t));

        portENTER_CRITICAL(&s_hw_mux);
        bool still_streaming = (s_hw == hw) && hw->cam_streaming;
        uint32_t seq_after = (s_hw == hw) ? hw->cam_seq : 0u;
        portEXIT_CRITICAL(&s_hw_mux);
        if (!still_streaming) return false;
        if (seq_after == seq || (attempt == 2 && (uint32_t)(seq_after - seq) <= 1u)) {
            if (out_w) *out_w = ESP_PREVIEW_W;
            if (out_h) *out_h = ESP_PREVIEW_H;
            if (out_seq) *out_seq = seq;
            return true;
        }
    }
    return false;
#else
    (void)out_w; (void)out_h; (void)out_seq;
    return false;
#endif
}

bool mp_hw_camera_is_uniform(const uint16_t *rgb565, int w, int h)
{
    if (!rgb565 || w <= 2 || h <= 2) return true;
    uint16_t p0 = rgb565[(h / 2) * w + (w / 2)];
    int r0 = (int)((p0 >> 11) & 31u);
    int g0 = (int)((p0 >> 5) & 63u);
    int b0 = (int)(p0 & 31u);
    int max_diff = 0;
    static const int k_num[3] = {1, 2, 3};
    for (int iy = 0; iy < 3; ++iy) {
        int sy = (h * k_num[iy]) / 4;
        for (int ix = 0; ix < 3; ++ix) {
            int sx = (w * k_num[ix]) / 4;
            uint16_t p = rgb565[sy * w + sx];
            int dr = (int)((p >> 11) & 31u) - r0;
            int dg = (int)((p >> 5) & 63u) - g0;
            int db = (int)(p & 31u) - b0;
            if (dr < 0) dr = -dr;
            if (dg < 0) dg = -dg;
            if (db < 0) db = -db;
            int d = dr + (dg >> 1) + db;
            if (d > max_diff) max_diff = d;
        }
    }
    return max_diff <= 2;
}

bool mp_hw_camera_save_ex(mp_ctx_t *ctx, const uint16_t *rgb565, int w, int h,
                          bool mirror_x, bool is_sentry, char *out_name, size_t cap)
{
    if (!rgb565 || w <= 0 || h <= 0) return false;
#ifdef ESP_PLATFORM
    uint32_t epoch_s = (ctx && ctx->sensors) ? ctx->sensors->epoch_s
        : (uint32_t)atomic_load_explicit(&s_offline_epoch, memory_order_acquire);
#else
    uint32_t epoch_s = (ctx && ctx->sensors) ? ctx->sensors->epoch_s : (uint32_t)s_offline_epoch;
#endif
    if (mp_storage_is_mounting()) (void)mp_storage_wait_ready(2000u);
    if (mp_storage_is_mounted()) {
        return mp_storage_photo_save(rgb565, w, h, mirror_x, is_sentry, epoch_s, out_name, cap);
    }
    photo_lock();
    if (!s_photos) {
        photo_unlock();
        return false;
    }
    int slot;
    if (s_photo_count < ESP_PHOTO_MAX) {
        slot = s_photo_count++;
    } else {
        memmove(&s_photos[0], &s_photos[1], sizeof(esp_photo_t) * (ESP_PHOTO_MAX - 1));
        slot = ESP_PHOTO_MAX - 1;
    }
    s_photo_seq++;
    esp_photo_t *p = &s_photos[slot];
    p->meta.is_sentry = is_sentry;
    p->meta.epoch_s = epoch_s;
    p->meta.width = ESP_PHOTO_W;
    p->meta.height = ESP_PHOTO_H;
    snprintf(p->meta.name, sizeof(p->meta.name), "%s_%03u.rgb",
             is_sentry ? "SENTRY" : "IMG", (unsigned)(s_photo_seq % 1000u));
    for (int y = 0; y < ESP_PHOTO_H; y++) {
        int sy = (y * h) / ESP_PHOTO_H;
        for (int x = 0; x < ESP_PHOTO_W; x++) {
            int sx = (x * w) / ESP_PHOTO_W;
            if (mirror_x) sx = (w - 1) - sx;
            p->pixels[y * ESP_PHOTO_W + x] = rgb565[sy * w + sx];
        }
    }
    if (out_name && cap > 0u) snprintf(out_name, cap, "%s", p->meta.name);
    photo_unlock();
    return true;
}

bool mp_hw_camera_save(mp_ctx_t *ctx, const uint16_t *rgb565, int w, int h, bool is_sentry, char *out_name, size_t cap)
{
    return mp_hw_camera_save_ex(ctx, rgb565, w, h, false, is_sentry, out_name, cap);
}

void mp_hw_camera_mcp_hold(bool hold)
{
#ifdef ESP_PLATFORM
    atomic_store_explicit(&s_cam_mcp_hold_req, hold, memory_order_release);
#else
    (void)hold;
#endif
}

bool mp_hw_camera_mcp_is_held(void)
{
#ifdef ESP_PLATFORM
    return atomic_load_explicit(&s_cam_mcp_hold_req, memory_order_acquire);
#else
    return false;
#endif
}

bool mp_hw_camera_wait_frame_copy(uint16_t *dst_rgb565, int *out_w, int *out_h,
                                  bool *out_front_facing, uint32_t timeout_ms)
{
    if (!dst_rgb565) return false;
#ifdef ESP_PLATFORM
    atomic_fetch_add_explicit(&s_cam_waiters, 1, memory_order_acq_rel);
    bool got = false;
    const TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(timeout_ms ? timeout_ms : 2500u);
    while (!atomic_load_explicit(&s_hw_closing, memory_order_acquire)) {
        bool streaming = false;
        uint8_t idx = 0u;
        uint32_t seq = 0u;
        const uint16_t *buf = NULL;
        bool front = false;

        portENTER_CRITICAL(&s_hw_mux);
        esp_hw_state_t *hw = s_hw;
        if (hw) {
            streaming = hw->cam_streaming;
            idx = atomic_load_explicit(&hw->cam_front_idx, memory_order_acquire) & 1u;
            seq = hw->cam_seq;
            buf = hw->cam_buf[idx];
            front = hw->pub_camera_front_facing;
        }
        portEXIT_CRITICAL(&s_hw_mux);
        if (!hw) break;

        if (streaming && buf && seq > 0u) {
            memcpy(dst_rgb565, buf, (size_t)ESP_PREVIEW_W * ESP_PREVIEW_H * sizeof(uint16_t));
            portENTER_CRITICAL(&s_hw_mux);
            bool current = (s_hw == hw) && hw->cam_streaming && hw->cam_seq == seq;
            portEXIT_CRITICAL(&s_hw_mux);
            if (current && !mp_hw_camera_is_uniform(dst_rgb565, ESP_PREVIEW_W, ESP_PREVIEW_H)) {
                if (out_w) *out_w = ESP_PREVIEW_W;
                if (out_h) *out_h = ESP_PREVIEW_H;
                if (out_front_facing) *out_front_facing = front;
                got = true;
                break;
            }
        }
        if ((int32_t)(xTaskGetTickCount() - deadline) >= 0) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(40));
    }
    atomic_fetch_sub_explicit(&s_cam_waiters, 1, memory_order_acq_rel);
    return got;
#else
    (void)out_w; (void)out_h; (void)out_front_facing; (void)timeout_ms;
    return false;
#endif
}

void mp_hw_camera_set_flash(mp_ctx_t *ctx, bool on)
{
#ifdef ESP_PLATFORM
    atomic_store_explicit(&s_flash_wanted_req, on, memory_order_release);
#endif
    if (ctx && ctx->sensors) ctx->sensors->camera_flash_on = on;
}

int mp_hw_photo_count(void)
{
    if (mp_storage_is_mounted()) return mp_storage_photo_count();
    photo_lock();
    int cnt = s_photo_count;
    photo_unlock();
    return cnt;
}

bool mp_hw_photo_meta(int index, mp_photo_meta_t *out)
{
    if (!out) return false;
    if (mp_storage_is_mounted()) {
        mp_storage_photo_info_t pi;
        if (!mp_storage_photo_info(index, &pi)) return false;
        memset(out, 0, sizeof(*out));
        snprintf(out->name, sizeof(out->name), "%s", pi.name);
        out->is_sentry = pi.is_sentry;
        out->epoch_s = pi.epoch_s;
        out->width = pi.width;
        out->height = pi.height;
        return true;
    }
    photo_lock();
    bool ok = (s_photos && index >= 0 && index < s_photo_count);
    if (ok) *out = s_photos[index].meta;
    photo_unlock();
    return ok;
}

bool mp_hw_photo_read_rgb565(int index, uint16_t *dst, int dst_w, int dst_h)
{
    if (!dst || dst_w <= 0 || dst_h <= 0) return false;
    if (mp_storage_is_mounted()) {
        return mp_storage_photo_read_rgb565(index, dst, dst_w, dst_h);
    }
    photo_lock();
    if (!s_photos || index < 0 || index >= s_photo_count) {
        photo_unlock();
        return false;
    }
    const uint16_t *src = s_photos[index].pixels;
    for (int y = 0; y < dst_h; y++) {
        int sy = (y * ESP_PHOTO_H) / dst_h;
        for (int x = 0; x < dst_w; x++) {
            int sx = (x * ESP_PHOTO_W) / dst_w;
            dst[y * dst_w + x] = src[sy * ESP_PHOTO_W + sx];
        }
    }
    photo_unlock();
    return true;
}

bool mp_hw_photo_delete(int index)
{
    if (mp_storage_is_mounted()) {
        return mp_storage_photo_delete(index);
    }
    photo_lock();
    if (!s_photos || index < 0 || index >= s_photo_count) {
        photo_unlock();
        return false;
    }
    if (index + 1 < s_photo_count) {
        memmove(&s_photos[index], &s_photos[index + 1],
                sizeof(esp_photo_t) * (size_t)(s_photo_count - index - 1));
    }
    s_photo_count--;
    photo_unlock();
    return true;
}

bool mp_hw_echo_save(mp_audio_t *a, int slot)
{
    if (!a || slot < 0 || slot >= MP_ECHO_SLOTS) return false;
    if (mp_storage_is_mounting()) (void)mp_storage_wait_ready(2000u);
    if (!mp_storage_is_mounted()) return false;
    uint32_t max_n = (a->rec_cap_samples > 0u) ? a->rec_cap_samples : (MP_AUDIO_RATE * 10u);
    int16_t *tmp = (int16_t *)psram_calloc(max_n, sizeof(int16_t));
    if (!tmp) return false;
    uint32_t n = mp_audio_echo_copy_pcm(a, slot, tmp, max_n);
    bool ok = (n > 0u) && mp_storage_echo_save(slot, tmp, n);
    free(tmp);
    return ok;
}

bool mp_hw_echo_ensure_loaded(mp_audio_t *a, int slot)
{
    if (!a || slot < 0 || slot >= MP_ECHO_SLOTS) return false;
    if (mp_audio_echo_samples(a, slot) > 0u) return true;
    if (!mp_storage_is_mounted()) return false;
    uint32_t max_n = (a->rec_cap_samples > 0u) ? a->rec_cap_samples : (MP_AUDIO_RATE * 10u);
    int16_t *tmp = (int16_t *)psram_calloc(max_n, sizeof(int16_t));
    if (!tmp) return false;
    uint32_t n = 0u;
    bool ok = mp_storage_echo_load(slot, tmp, max_n, &n) && (n > 0u) &&
              mp_audio_echo_load_pcm(a, slot, tmp, n);
    free(tmp);
    return ok;
}

bool mp_hw_echo_delete(mp_audio_t *a, int slot)
{
    if (slot < 0 || slot >= MP_ECHO_SLOTS) return false;
    if (a) mp_audio_echo_delete(a, slot);
    if (mp_storage_is_mounting()) (void)mp_storage_wait_ready(2000u);
    if (mp_storage_is_mounted()) (void)mp_storage_echo_delete(slot);
    return true;
}

void mp_hw_storage_wipe_pocket(mp_audio_t *a)
{
    mp_transfer_http_stop();
    mp_transfer_ble_stop();
    if (a) {
        for (int i = 0; i < MP_ECHO_SLOTS; ++i) {
            mp_audio_echo_delete(a, i);
        }
    }
    if (mp_storage_is_mounting()) (void)mp_storage_wait_ready(2000u);
    mp_storage_wipe_pocket();
    photo_lock();
    s_photo_count = 0;
    photo_unlock();
}

bool mp_hw_transfer_wifi_start(bool prefer_hotspot)
{
    return mp_transfer_http_start(prefer_hotspot);
}

void mp_hw_transfer_wifi_stop(void)
{
    mp_transfer_http_stop();
}

bool mp_hw_transfer_ble_start(void)
{
    return mp_transfer_ble_start();
}

void mp_hw_transfer_ble_stop(void)
{
    mp_transfer_ble_stop();
}

void mp_hw_transfer_get_status(mp_transfer_status_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));

    mp_storage_info_t si;
    mp_storage_get_info(&si);
    out->nand_mounted = si.mounted;
    out->nand_total_kb = si.total_kb;
    out->nand_used_kb = si.used_kb;
    out->photo_count = si.mounted ? si.photo_count : (uint16_t)mp_hw_photo_count();
    out->echo_count = si.echo_count;

    mp_transfer_http_status_t hs;
    mp_transfer_http_get_status(&hs);
    out->http_running = hs.running;
    out->ap_active = hs.ap_active;
    out->ap_connected = hs.ap_connected;
    out->http_port = hs.port;
    out->http_downloads = hs.downloads;
    out->http_uploads = hs.uploads;
    memcpy(out->qr_url, hs.qr_url, sizeof(out->qr_url));
    snprintf(out->wifi_url, sizeof(out->wifi_url), "%s", hs.wifi_url);
    snprintf(out->mdns_url, sizeof(out->mdns_url), "%s", hs.mdns_url);
    snprintf(out->ap_ssid, sizeof(out->ap_ssid), "%s", hs.ap_ssid);
    snprintf(out->ap_pass, sizeof(out->ap_pass), "%s", hs.ap_pass);
    snprintf(out->last_file, sizeof(out->last_file), "%s", hs.last_file);

    mp_transfer_ble_status_t bs;
    mp_transfer_ble_get_status(&bs);
    out->ble_supported = bs.supported;
    out->ble_advertising = bs.advertising;
    out->ble_connected = bs.connected;
    out->ble_busy = bs.busy;
    out->ble_mtu = bs.mtu;
    out->ble_progress_pct = bs.progress_pct;
    out->ble_transfers = bs.transfers;
    snprintf(out->ble_name, sizeof(out->ble_name), "%s", bs.name);
    if (!out->last_file[0] && bs.last_file[0]) {
        snprintf(out->last_file, sizeof(out->last_file), "%s", bs.last_file);
    }
}

bool mp_hw_qr_render(const char *text, int size, uint8_t *bits, int stride)
{
    if (!text || !text[0] || size <= 0 || !bits || stride < MOSAICO_QR_MIN_STRIDE(size)) {
        return false;
    }
    return mosaico_qr_render(text, (uint32_t)strlen(text), (int32_t)size, true, bits, (int32_t)stride);
}

bool mp_hw_xiaozhi_retry_binding(void)
{
    return mosaico_voice_binding_retry();
}

#ifdef ESP_PLATFORM
#define MP_WIFI_RICH_MAX 16u
static mp_wifi_ap_rich_t *s_wifi_rich_stage;
static mp_wifi_ap_rich_t *s_wifi_rich_cache;
static size_t s_wifi_rich_stage_n;
static size_t s_wifi_rich_cache_n;
static uint32_t s_wifi_rich_seq;

static void pocket_wifi_scan_begin(uint16_t count, void *ctx)
{
    (void)count;
    (void)ctx;
    if (!s_wifi_rich_mtx) return;
    xSemaphoreTake(s_wifi_rich_mtx, portMAX_DELAY);
    if (!s_wifi_rich_stage) {
        s_wifi_rich_stage = (mp_wifi_ap_rich_t *)psram_calloc(MP_WIFI_RICH_MAX, sizeof(mp_wifi_ap_rich_t));
    }
    if (!s_wifi_rich_cache) {
        s_wifi_rich_cache = (mp_wifi_ap_rich_t *)psram_calloc(MP_WIFI_RICH_MAX, sizeof(mp_wifi_ap_rich_t));
    }
    s_wifi_rich_stage_n = 0u;
    xSemaphoreGive(s_wifi_rich_mtx);
}

static void pocket_wifi_scan_item(const uint8_t *ssid, size_t ssid_len,
                                  const uint8_t bssid[6], int8_t rssi,
                                  uint8_t channel, bool secured, void *ctx)
{
    (void)ctx;
    if (!s_wifi_rich_mtx || !bssid) return;
    if (ssid_len > 32u) ssid_len = 32u;
    xSemaphoreTake(s_wifi_rich_mtx, portMAX_DELAY);
    if (!s_wifi_rich_stage) {
        xSemaphoreGive(s_wifi_rich_mtx);
        return;
    }
    mp_wifi_ap_rich_t *slot = NULL;
    for (size_t i = 0u; i < s_wifi_rich_stage_n; ++i) {
        if (s_wifi_rich_stage[i].has_bssid &&
            memcmp(s_wifi_rich_stage[i].bssid, bssid, 6u) == 0) {
            if (rssi > s_wifi_rich_stage[i].rssi) slot = &s_wifi_rich_stage[i];
            else {
                xSemaphoreGive(s_wifi_rich_mtx);
                return;
            }
            break;
        }
    }
    if (!slot) {
        if (s_wifi_rich_stage_n < MP_WIFI_RICH_MAX) {
            slot = &s_wifi_rich_stage[s_wifi_rich_stage_n++];
        } else {
            size_t weakest = 0u;
            for (size_t i = 1u; i < s_wifi_rich_stage_n; ++i) {
                if (s_wifi_rich_stage[i].rssi < s_wifi_rich_stage[weakest].rssi) weakest = i;
            }
            if (rssi > s_wifi_rich_stage[weakest].rssi) slot = &s_wifi_rich_stage[weakest];
        }
    }
    if (slot) {
        memset(slot, 0, sizeof(*slot));
        if (ssid && ssid_len > 0u) memcpy(slot->ssid, ssid, ssid_len);
        memcpy(slot->bssid, bssid, 6u);
        slot->rssi = rssi;
        slot->channel = channel;
        slot->secured = secured;
        slot->has_bssid = true;
    }
    xSemaphoreGive(s_wifi_rich_mtx);
}

static void pocket_wifi_scan_end(void *ctx)
{
    (void)ctx;
    if (!s_wifi_rich_mtx) return;
    xSemaphoreTake(s_wifi_rich_mtx, portMAX_DELAY);
    if (!s_wifi_rich_stage || !s_wifi_rich_cache) {
        xSemaphoreGive(s_wifi_rich_mtx);
        return;
    }
    for (size_t i = 1u; i < s_wifi_rich_stage_n; ++i) {
        mp_wifi_ap_rich_t key = s_wifi_rich_stage[i];
        size_t j = i;
        while (j > 0u && s_wifi_rich_stage[j - 1u].rssi < key.rssi) {
            s_wifi_rich_stage[j] = s_wifi_rich_stage[j - 1u];
            --j;
        }
        s_wifi_rich_stage[j] = key;
    }
    if (s_wifi_rich_stage_n > 0u) {
        memcpy(s_wifi_rich_cache, s_wifi_rich_stage, s_wifi_rich_stage_n * sizeof(mp_wifi_ap_rich_t));
    }
    s_wifi_rich_cache_n = s_wifi_rich_stage_n;
    s_wifi_rich_seq++;
    if (s_wifi_rich_seq == 0u || (s_wifi_rich_seq & 0x80000000u) != 0u) s_wifi_rich_seq = 1u;
    xSemaphoreGive(s_wifi_rich_mtx);
}
#endif

void mp_hw_wifi_scan_start(mp_ctx_t *ctx)
{
    (void)ctx;
#ifdef ESP_PLATFORM
    (void)mosaico_board_network_scan_request();
#endif
}

uint32_t mp_hw_wifi_scan_generation(void)
{
#ifdef ESP_PLATFORM
    return mosaico_board_network_scan_generation();
#else
    return 0u;
#endif
}

bool mp_hw_wifi_is_remembered(const char *ssid)
{
#ifdef ESP_PLATFORM
    return mosaico_board_network_is_remembered(ssid);
#else
    (void)ssid;
    return false;
#endif
}

int mp_hw_wifi_connect(const char *ssid, const char *password)
{
#ifdef ESP_PLATFORM
    esp_err_t err = mosaico_board_network_connect_request(ssid, password ? password : "");
    if (err == ESP_OK) return 0;
    if (err == ESP_ERR_INVALID_ARG || err == ESP_ERR_INVALID_SIZE) return -1;
    return -2;
#else
    (void)ssid;
    (void)password;
    return -2;
#endif
}

bool mp_hw_wifi_forget(void)
{
#ifdef ESP_PLATFORM
    return mosaico_board_network_forget() == ESP_OK;
#else
    return false;
#endif
}

bool mp_hw_wifi_forget_ssid(const char *ssid)
{
#ifdef ESP_PLATFORM
    return mosaico_board_network_forget_ssid(ssid) == ESP_OK;
#else
    (void)ssid;
    return false;
#endif
}

bool mp_hw_wifi_promote_ssid(const char *ssid)
{
#ifdef ESP_PLATFORM
    return mosaico_board_network_promote_ssid(ssid) == ESP_OK;
#else
    (void)ssid;
    return false;
#endif
}

size_t mp_hw_wifi_remembered_copy(char out_ssids[][33], size_t cap)
{
#ifdef ESP_PLATFORM
    return mosaico_board_network_remembered_copy(out_ssids, cap);
#else
    (void)out_ssids;
    (void)cap;
    return 0u;
#endif
}

bool mp_hw_wifi_change_snapshot(uint32_t *out_seq, uint8_t *out_status)
{
#ifdef ESP_PLATFORM
    mosaico_board_wifi_change_status_t st = MOSAICO_BOARD_WIFI_CHANGE_NONE;
    bool ok = mosaico_board_network_change_snapshot(out_seq, &st);
    if (out_status) *out_status = (uint8_t)st;
    return ok;
#else
    if (out_seq) *out_seq = 0u;
    if (out_status) *out_status = 0u;
    return false;
#endif
}

size_t mp_hw_wifi_scan_copy(mp_ctx_t *ctx, char ssids[][33], int8_t rssis[], bool secured[], size_t cap)
{
    (void)ctx;
    if (!ssids || !rssis || !secured || cap == 0u) return 0u;
#ifdef ESP_PLATFORM
    mosaico_board_wifi_ap_t aps[16];
    size_t want = cap < 16u ? cap : 16u;
    size_t n = mosaico_board_network_scan_copy(aps, want);
    for (size_t i = 0u; i < n; ++i) {
        memcpy(ssids[i], aps[i].ssid, 32u);
        ssids[i][32] = '\0';
        rssis[i] = aps[i].rssi;
        secured[i] = aps[i].secured;
    }
    return n;
#else
    return 0u;
#endif
}

size_t mp_hw_wifi_scan_copy_rich(mp_ctx_t *ctx, mp_wifi_ap_rich_t *out, size_t cap, uint32_t *out_seq)
{
    (void)ctx;
    if (!out || cap == 0u) return 0u;
#ifdef ESP_PLATFORM
    if (s_wifi_rich_mtx) {
        xSemaphoreTake(s_wifi_rich_mtx, portMAX_DELAY);
        uint32_t seq = s_wifi_rich_seq;
        if (seq != 0u && s_wifi_rich_cache) {
            size_t n = (s_wifi_rich_cache_n < cap) ? s_wifi_rich_cache_n : cap;
            if (n > 0u) memcpy(out, s_wifi_rich_cache, n * sizeof(mp_wifi_ap_rich_t));
            xSemaphoreGive(s_wifi_rich_mtx);
            if (out_seq) *out_seq = seq;
            return n;
        }
        xSemaphoreGive(s_wifi_rich_mtx);
    }
    mosaico_board_wifi_ap_t aps[12];
    size_t want = cap < 12u ? cap : 12u;
    size_t n = mosaico_board_network_scan_copy(aps, want);
    for (size_t i = 0u; i < n; ++i) {
        memset(&out[i], 0, sizeof(out[i]));
        memcpy(out[i].ssid, aps[i].ssid, 32u);
        out[i].rssi = aps[i].rssi;
        out[i].secured = aps[i].secured;
    }
    if (out_seq) *out_seq = (n > 0u) ? (0x80000000u | (uint32_t)n) : 0u;
    return n;
#else
    if (out_seq) *out_seq = 0u;
    return 0u;
#endif
}
