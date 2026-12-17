# SPDX-License-Identifier: Apache-2.0
"""Tap full Wi-Fi scan records (BSSID/channel/RSSI/security) in the build tree."""
from pathlib import Path
import sys


def edit(src: str, needle: str, replacement: str, count: int = 1) -> str:
    if src.count(needle) != count:
        raise ValueError(f"Review board_prov_scan.c compatibility at {needle!r}")
    return src.replace(needle, replacement)


def patch(src: str) -> str:
    decl_anchor = 'static const char *TAG = "board_network";'
    decl = (
        decl_anchor
        + "\n\n"
        + "void mosaico_product_wifi_scan_begin(uint16_t count);\n"
        + "void mosaico_product_wifi_scan_item(const uint8_t *ssid, size_t ssid_len,\n"
        + "        const uint8_t bssid[6], int8_t rssi, uint8_t channel, bool secured);\n"
        + "void mosaico_product_wifi_scan_end(void);\n"
        + "__attribute__((weak)) void mosaico_product_wifi_scan_begin(uint16_t count)\n"
        + "{\n    (void)count;\n}\n"
        + "__attribute__((weak)) void mosaico_product_wifi_scan_item(\n"
        + "        const uint8_t *ssid, size_t ssid_len, const uint8_t bssid[6],\n"
        + "        int8_t rssi, uint8_t channel, bool secured)\n"
        + "{\n    (void)ssid;\n    (void)ssid_len;\n    (void)bssid;\n"
        + "    (void)rssi;\n    (void)channel;\n    (void)secured;\n}\n"
        + "__attribute__((weak)) void mosaico_product_wifi_scan_end(void) {}\n"
    )
    src = edit(src, decl_anchor, decl)

    empty_anchor = (
        "    if (err != ESP_OK || available == 0) {\n"
        "        (void)esp_wifi_clear_ap_list();\n"
        "        scan_cache_record_empty();\n"
        "        return BOARD_PROV_SCAN_FINISHED;\n"
        "    }"
    )
    empty_repl = (
        "    if (err != ESP_OK || available == 0) {\n"
        "        (void)esp_wifi_clear_ap_list();\n"
        "        mosaico_product_wifi_scan_begin(0);\n"
        "        mosaico_product_wifi_scan_end();\n"
        "        scan_cache_record_empty();\n"
        "        return BOARD_PROV_SCAN_FINISHED;\n"
        "    }"
    )
    src = edit(src, empty_anchor, empty_repl)

    tap_anchor = "    provision_ap_t filtered[PROV_SCAN_LIMIT] = {0};"
    tap_repl = (
        "    mosaico_product_wifi_scan_begin(count);\n"
        "    for (uint16_t i = 0; i < count; i++) {\n"
        "        size_t tap_len = strnlen((const char *)records[i].ssid, PROV_SSID_MAX);\n"
        "        mosaico_product_wifi_scan_item(records[i].ssid, tap_len, records[i].bssid,\n"
        "                records[i].rssi, records[i].primary,\n"
        "                records[i].authmode != WIFI_AUTH_OPEN);\n"
        "    }\n"
        "    mosaico_product_wifi_scan_end();\n\n"
        + tap_anchor
    )
    src = edit(src, tap_anchor, tap_repl)
    return src


if __name__ == "__main__":
    source, target = map(Path, sys.argv[1:])
    result = patch(source.read_text(encoding="utf-8"))
    target.parent.mkdir(parents=True, exist_ok=True)
    if not target.exists() or target.read_text(encoding="utf-8") != result:
        target.write_text(result, encoding="utf-8")
