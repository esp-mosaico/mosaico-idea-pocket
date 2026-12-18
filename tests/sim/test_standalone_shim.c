// SPDX-License-Identifier: Apache-2.0
/* Standalone host shim unit tests: ABI v3 contract, key detector, and ISO/IEC 18004 QR encoder. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_err.h"
#include "mosaico_board_product.h"
#include "mosaico_content_adapter.h"
#include "mosaico_product.h"
#include "mosaico_product_contract.h"
#include "mosaico_qr.h"
#include "mosaico_touch.h"

static void dummy_on_event(void *ctx, const mosaico_product_event_t *e) { (void)ctx; (void)e; }
static bool dummy_on_tap(void *ctx, const mosaico_ctx_t *c, int16_t x, int16_t y)
{
    (void)ctx; (void)c; (void)x; (void)y;
    return true;
}
static bool dummy_on_gesture(void *ctx, const mosaico_ctx_t *c, const mosaico_product_gesture_event_t *g)
{
    (void)ctx; (void)c; (void)g;
    return true;
}
static void dummy_on_frame(void *ctx, const mosaico_ctx_t *c, uint32_t now, uint32_t dt)
{
    (void)ctx; (void)c; (void)now; (void)dt;
}
static void dummy_on_voice(void *ctx, const mosaico_product_voice_event_t *v) { (void)ctx; (void)v; }

static void test_product_contract_shim(void)
{
    static const mosaico_theme_t k_themes[1] = {
        {.key = "t0", .zh = "主", .en = "Main", .acc = {.red = 0xFF, .green = 0x4C, .blue = 0x01}},
    };
    static const mosaico_mode_t k_modes[1] = {
        {.zh = "主页", .en = "Home", .styles = 1u},
    };
    static const mosaico_product_ops_t k_ops = {
        .on_event = dummy_on_event,
        .on_tap = dummy_on_tap,
        .on_gesture = dummy_on_gesture,
        .on_frame = dummy_on_frame,
        .on_voice = dummy_on_voice,
    };

    mosaico_content_adapter_t adapter = {
        .id = "mosaico-pocket",
        .version = "1.2.0",
        .themes = k_themes,
        .theme_count = 1u,
        .default_theme = 0u,
        .modes = k_modes,
        .mode_count = 1u,
    };
    const char *reason = NULL;
    assert(mosaico_content_adapter_validate(&adapter, &reason) && reason == NULL);

    /* Negative adapter checks */
    assert(!mosaico_content_adapter_validate(NULL, &reason) && reason != NULL);
    mosaico_content_adapter_t bad_ad = adapter;
    bad_ad.id = "";
    assert(!mosaico_content_adapter_validate(&bad_ad, &reason));
    bad_ad = adapter;
    bad_ad.default_theme = 1u;
    assert(!mosaico_content_adapter_validate(&bad_ad, &reason));
    bad_ad = adapter;
    bad_ad.mode_count = 0u;
    assert(!mosaico_content_adapter_validate(&bad_ad, &reason));

    /* Valid descriptor + contract */
    mosaico_product_descriptor_t desc;
    mosaico_product_descriptor_from_legacy(&desc, &adapter);
    desc.ops = &k_ops;
    desc.capabilities = MOSAICO_PRODUCT_CAP_EVENTS | MOSAICO_PRODUCT_CAP_TAP |
                        MOSAICO_PRODUCT_CAP_GESTURE | MOSAICO_PRODUCT_CAP_FRAME |
                        MOSAICO_PRODUCT_CAP_VOICE;
    desc.policy.frame_interval_ms = 33u;
    assert(mosaico_product_validate(&desc, &reason));

    /* Negative descriptor checks */
    mosaico_product_descriptor_t bad_desc = desc;
    bad_desc.abi_version = 2u;
    assert(!mosaico_product_validate(&bad_desc, &reason));
    bad_desc = desc;
    bad_desc.struct_size = 8u;
    assert(!mosaico_product_validate(&bad_desc, &reason));
    bad_desc = desc;
    bad_desc.capabilities |= (1u << 20);
    assert(!mosaico_product_validate(&bad_desc, &reason));
    bad_desc = desc;
    bad_desc.policy.frame_interval_ms = 5u;
    assert(!mosaico_product_validate(&bad_desc, &reason));
    mosaico_product_ops_t missing_tap_ops = k_ops;
    missing_tap_ops.on_tap = NULL;
    bad_desc = desc;
    bad_desc.ops = &missing_tap_ops;
    assert(!mosaico_product_validate(&bad_desc, &reason));

    /* Contract queries & mismatch checks */
    static const mosaico_product_contract_mode_t c_modes[1] = {
        {"home", "主页", "Home", 1u, {0, 0, 0}},
    };
    static const mosaico_product_contract_style_t c_styles[1] = {
        {"default", "默认", "Default", 0u, 0u, {0, 0}},
    };
    static const mosaico_product_contract_copy_t c_copy[2] = {
        {"home.action", "轻触", "Tap"},
        {"home.title", "口袋", "Pocket"},
    };
    static const mosaico_product_contract_region_t c_regions[1] = {
        {"content", 32, 96, 416u, 288u},
    };
    mosaico_product_contract_t contract = {
        .abi_version = MOSAICO_PRODUCT_CONTRACT_ABI_VERSION,
        .struct_size = sizeof(mosaico_product_contract_t),
        .product_id = "mosaico-pocket",
        .product_version = "1.2.0",
        .product_name_zh = "Mosaico Pocket",
        .product_name_en = "Mosaico Pocket",
        .capabilities = desc.capabilities,
        .screen_width = 480u,
        .screen_height = 480u,
        .mode_count = 1u,
        .copy_count = 2u,
        .region_count = 1u,
        .style_count = 1u,
        .modes = c_modes,
        .styles = c_styles,
        .copy = c_copy,
        .regions = c_regions,
    };
    assert(mosaico_product_contract_validate(&contract, &desc, &reason));
    assert(strcmp(mosaico_product_contract_text(&contract, "home.title", true), "Pocket") == 0);
    assert(strcmp(mosaico_product_contract_text(&contract, "home.title", false), "口袋") == 0);
    assert(mosaico_product_contract_text(&contract, "missing", true) == NULL);
    assert(mosaico_product_contract_region_find(&contract, "content") == &c_regions[0]);
    assert(mosaico_product_contract_style_find(&contract, 0u, "default") == &c_styles[0]);
    assert(mosaico_product_contract_style_at(&contract, 0u, 0u) == &c_styles[0]);

    mosaico_product_contract_t bad_c = contract;
    bad_c.product_version = "9.9.9";
    assert(!mosaico_product_contract_validate(&bad_c, &desc, &reason));

    /* Event helpers */
    mosaico_product_event_t ev;
    mosaico_product_event_init(&ev, MOSAICO_PRODUCT_EVENT_ACTIVITY, 1234u);
    assert(ev.type == MOSAICO_PRODUCT_EVENT_ACTIVITY && ev.timestamp_ms == 1234u);
    assert(mosaico_product_event_set_text(&ev, "hello"));
    assert(ev.payload_size == 6u && strcmp((const char *)ev.payload, "hello") == 0);
    uint8_t oversized[MOSAICO_PRODUCT_EVENT_PAYLOAD_CAPACITY + 1u] = {0};
    assert(!mosaico_product_event_set_payload(&ev, oversized, sizeof(oversized)));

    /* Board config initializer macro */
    mosaico_board_config_t cfg = MOSAICO_BOARD_CONFIG_INIT(&desc);
    assert(cfg.abi_version == MOSAICO_BOARD_CONFIG_ABI_VERSION);
    assert(cfg.struct_size == sizeof(cfg) && cfg.product == &desc);
}

static void test_touch_and_key_detector(void)
{
    mosaico_rect_t r = {10, 20, 100, 50};
    assert(mosaico_rect_valid(&r));
    assert(mosaico_rect_contains(&r, 10, 20));
    assert(!mosaico_rect_contains(&r, 110, 20));
    assert(!mosaico_rect_contains(&r, 10, 70));

    mosaico_product_gesture_event_t g = {
        .delta_x = -84,
        .delta_y = 6,
        .direction = MOSAICO_PRODUCT_GESTURE_LEFT,
    };
    assert(mosaico_gesture_swipe(&g, MOSAICO_PRODUCT_GESTURE_LEFT, 80));
    assert(!mosaico_gesture_swipe(&g, MOSAICO_PRODUCT_GESTURE_LEFT, 90));
    assert(!mosaico_gesture_swipe(&g, MOSAICO_PRODUCT_GESTURE_RIGHT, 10));

    /* Single click after double-click window closes */
    mosaico_key_detector_t d;
    mosaico_key_detector_init(&d, 0u, 0u);
    assert(d.hold_ms == MOSAICO_SPEC_KEY_HOLD_MS);
    assert(d.double_ms == MOSAICO_SPEC_KEY_DBL_WINDOW_MS);
    assert(mosaico_key_detector_edge(&d, true, 1000u) == MOSAICO_KEY_NONE);
    assert(mosaico_key_detector_pressed(&d));
    assert(mosaico_key_detector_edge(&d, false, 1080u) == MOSAICO_KEY_NONE);
    assert(mosaico_key_detector_tick(&d, 1500u) == MOSAICO_KEY_NONE);
    assert(mosaico_key_detector_tick(&d, 1530u) == MOSAICO_KEY_CLICK);

    /* Double click inside window */
    assert(mosaico_key_detector_edge(&d, true, 2000u) == MOSAICO_KEY_NONE);
    assert(mosaico_key_detector_edge(&d, false, 2060u) == MOSAICO_KEY_NONE);
    assert(mosaico_key_detector_edge(&d, true, 2150u) == MOSAICO_KEY_NONE);
    assert(mosaico_key_detector_edge(&d, false, 2210u) == MOSAICO_KEY_DOUBLE_CLICK);

    /* Hold + release across uint32_t wrap-around */
    uint32_t t0 = UINT32_MAX - 100u;
    assert(mosaico_key_detector_edge(&d, true, t0) == MOSAICO_KEY_NONE);
    assert(mosaico_key_detector_tick(&d, t0 + 500u) == MOSAICO_KEY_NONE);
    assert(mosaico_key_detector_tick(&d, t0 + 560u) == MOSAICO_KEY_HOLD);
    assert(mosaico_key_detector_edge(&d, false, t0 + 700u) == MOSAICO_KEY_HOLD_RELEASE);

    /* Immediate click when double-click disabled */
    mosaico_key_detector_init(&d, 0u, MOSAICO_KEY_DETECTOR_DISABLED);
    mosaico_product_activity_payload_t act = {
        .x = 1, .y = -1, .source = MOSAICO_PRODUCT_ACTIVITY_KEY, .pressed = 1u,
    };
    mosaico_key_action_t ka = MOSAICO_KEY_NONE;
    assert(!mosaico_key_detector_activity(&d, &act, 0u, 3000u, &ka));
    assert(mosaico_key_detector_activity(&d, &act, 1u, 3000u, &ka) && ka == MOSAICO_KEY_NONE);
    act.pressed = 0u;
    assert(mosaico_key_detector_activity(&d, &act, 1u, 3040u, &ka) && ka == MOSAICO_KEY_CLICK);

    /* Cancel drops pending press/click */
    mosaico_key_detector_init(&d, 0u, 0u);
    assert(mosaico_key_detector_edge(&d, true, 4000u) == MOSAICO_KEY_NONE);
    assert(mosaico_key_detector_edge(&d, false, 4050u) == MOSAICO_KEY_NONE);
    mosaico_key_detector_cancel(&d);
    assert(mosaico_key_detector_tick(&d, 5000u) == MOSAICO_KEY_NONE);
}

static bool get_bit(const uint8_t *bits, int stride, int x, int y)
{
    return ((bits[y * stride + (x >> 3)] >> (7 - (x & 7))) & 1u) != 0u;
}

static void assert_finder(const uint8_t *bits, int stride, int margin, int scale, int side, int ox, int oy)
{
    for (int dy = -1; dy <= 7; ++dy) {
        for (int dx = -1; dx <= 7; ++dx) {
            int mx = ox + dx;
            int my = oy + dy;
            if (mx < 0 || my < 0 || mx >= side || my >= side) continue;
            int ax = dx < 3 ? 3 - dx : dx - 3;
            int ay = dy < 3 ? 3 - dy : dy - 3;
            int d = ax > ay ? ax : ay;
            bool expect_dark = (d <= 3) && (d != 2);
            int px = margin + mx * scale;
            int py = margin + my * scale;
            for (int sy = 0; sy < scale; ++sy) {
                for (int sx = 0; sx < scale; ++sx) {
                    assert(get_bit(bits, stride, px + sx, py + sy) == expect_dark);
                }
            }
        }
    }
}

static void verify_qr_case(const uint8_t *payload, uint32_t len, int size, bool quiet_zone)
{
    int stride = MOSAICO_QR_MIN_STRIDE(size);
    uint8_t *bits = (uint8_t *)calloc((size_t)stride * (size_t)size, 1u);
    assert(bits != NULL);
    assert(mosaico_qr_render(payload, len, size, quiet_zone, bits, stride));

    /* Locate top-left dark pixel -> must be finder (0,0) corner */
    int min_x = size, min_y = size, max_x = -1, max_y = -1;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            if (get_bit(bits, stride, x, y)) {
                if (x < min_x) min_x = x;
                if (y < min_y) min_y = y;
                if (x > max_x) max_x = x;
                if (y > max_y) max_y = y;
            }
        }
    }
    assert(min_x == min_y);
    assert(max_x == max_y);
    int scaled = max_x - min_x + 1;
    assert(scaled > 0 && scaled <= size);
    if (quiet_zone) {
        assert(min_x >= 2 && (size - 1 - max_x) >= 2);
    }

    /* Deduce integer module scale from the top-left finder's 7-module top bar */
    int bar_w = 0;
    while (min_x + bar_w < size && get_bit(bits, stride, min_x + bar_w, min_y)) bar_w++;
    assert(bar_w >= 7 && (bar_w % 7) == 0);
    int scale = bar_w / 7;
    assert((scaled % scale) == 0);
    int side = scaled / scale;
    assert(side >= 21 && side <= 81 && ((side - 17) % 4) == 0);

    /* Verify all 3 finder patterns + separators */
    assert_finder(bits, stride, min_x, scale, side, 0, 0);
    assert_finder(bits, stride, min_x, scale, side, side - 7, 0);
    assert_finder(bits, stride, min_x, scale, side, 0, side - 7);

    /* Verify horizontal & vertical timing patterns */
    for (int i = 8; i <= side - 9; ++i) {
        bool expect_dark = ((i & 1) == 0);
        assert(get_bit(bits, stride, min_x + i * scale, min_y + 6 * scale) == expect_dark);
        assert(get_bit(bits, stride, min_x + 6 * scale, min_y + i * scale) == expect_dark);
    }

    /* Verify always-dark module at (8, side - 8) */
    assert(get_bit(bits, stride, min_x + 8 * scale, min_y + (side - 8) * scale));

    free(bits);
}

static void test_qr_iso18004_structure(void)
{
    uint8_t buf[64 * 8];
    /* Invalid arguments must return false */
    assert(!mosaico_qr_render("abc", 3u, 64, true, NULL, 8));
    assert(!mosaico_qr_render("abc", 3u, 0, true, buf, 8));
    assert(!mosaico_qr_render("abc", 3u, 64, true, buf, 4));
    assert(!mosaico_qr_render(NULL, 3u, 64, true, buf, 8));

    /* Payload exceeding V16 ECC-M capacity (450 bytes) must fail cleanly and zero buffer */
    uint8_t too_big[451];
    memset(too_big, 'X', sizeof(too_big));
    memset(buf, 0xAA, sizeof(buf));
    assert(!mosaico_qr_render(too_big, sizeof(too_big), 64, true, buf, 8));
    for (size_t i = 0; i < sizeof(buf); ++i) assert(buf[i] == 0u);

    /* Valid payloads across V1, V2, V3, V4, V7, V10, V14, and V16 (max capacity) */
    verify_qr_case((const uint8_t *)"", 0u, 152, true);
    verify_qr_case((const uint8_t *)"http://192.168.4.1/", 19u, 152, true);
    verify_qr_case((const uint8_t *)"WIFI:T:WPA;S:MosaicoCam-1234-ABCD;P:DemoPocket123456;;", 54u, 152, true);
    verify_qr_case((const uint8_t *)"https://music.163.com/login?codekey=xyz789", 42u, 224, true);
    verify_qr_case((const uint8_t *)"http://192.168.4.1/", 19u, 105, false);

    uint8_t fill[450];
    for (size_t i = 0; i < sizeof(fill); ++i) fill[i] = (uint8_t)('A' + (i % 26u));
    verify_qr_case(fill, 62u, 220, true);   /* V4 (2 blocks) */
    verify_qr_case(fill, 120u, 224, true);  /* V7 (version BCH) */
    verify_qr_case(fill, 195u, 256, true);  /* V10 (16-bit byte count) */
    verify_qr_case(fill, 345u, 320, true);  /* V14 (4x4 alignment) */
    verify_qr_case(fill, 450u, 340, true);  /* V16 (max capacity, 10 blocks) */
}

int main(void)
{
    test_product_contract_shim();
    test_touch_and_key_detector();
    test_qr_iso18004_structure();
    puts("[PASS] standalone_shim (ABI v3 contract, key detector wrap-around, ISO/IEC 18004 QR V1..V16)");
    return 0;
}
