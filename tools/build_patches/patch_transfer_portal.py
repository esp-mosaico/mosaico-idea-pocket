# SPDX-License-Identifier: Apache-2.0
"""Enable the local media portal on private session hotspots in the build tree."""
from pathlib import Path
import sys


def edit(src, needle, replacement, count=1):
    if src.count(needle) != count:
        raise ValueError(f"Review session AP compatibility at {needle!r}")
    return src.replace(needle, replacement)


def session_ap(src):
    # The passphrase changes on each open. Avoid stale saved credentials
    # and cached captive-network decisions on phones rejoining Pocket.
    marker = '    generate_session_passphrase(passphrase, sizeof(passphrase));'
    src = edit(src, marker, marker + '\n    const unsigned suffix = portal ? 0 : esp_random() & 0xffffu;')
    return edit(src, '''        strlcpy(s_session_snapshot.ssid, board_network_session_ssid(),
                sizeof(s_session_snapshot.ssid));''',
                '''        snprintf(s_session_snapshot.ssid, sizeof(s_session_snapshot.ssid),
                 "%.26s-%04X", board_network_session_ssid(), suffix);''')


def board(src):
    # Pocket uses private (non-setup) sessions for media transfer only. Offer
    # the existing AP-local DHCP/DNS portal there too, without starting the
    # provisioning HTTP server or enabling station access to setup routes.
    marker = '    esp_err_t err = configure_session_ap_netif();\n    if (err == ESP_OK) {'
    src = edit(src, marker, '''    esp_err_t err = configure_session_ap_netif();
    if (err == ESP_OK && !configure_captive_portal()) err = ESP_FAIL;
    if (err == ESP_OK) {''')
    src = edit(src, 'if (board_session_ap_is_portal() && !board_prov_dns_start(s_ap_ip_be))',
               'if (!board_prov_dns_start(s_ap_ip_be))')
    src = edit(src, 'Configuration AP DNS unavailable', 'Session AP DNS unavailable')
    marker = '    board_session_ap_set_client_count(0);\n    board_prov_dns_stop();'
    src = edit(src, marker, marker + '\n    s_captive_configured = false;')
    return src


if __name__ == '__main__':
    source, target = map(Path, sys.argv[1:])
    raw = source.read_text()
    transforms = {'board_network.c': board, 'board_session_ap.c': session_ap}
    result = transforms[source.name](raw)
    if not target.exists() or target.read_text() != result:
        target.write_text(result)
