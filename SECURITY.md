# Security Policy

## Reporting a Vulnerability

Please **do not** report security vulnerabilities through public GitHub issues.

Instead, open a private report using [GitHub Security Advisories](https://github.com/esp-mosaico/mosaico-idea-pocket/security/advisories/new) on `esp-mosaico/mosaico-idea-pocket`. Include the affected version/commit, reproduction steps, and impact assessment.

## Supported Versions

Security fixes are targeted at the latest release on `main` (`1.1.x`).

## Security Model and Known Limitations

Mosaico Pocket runs on ESP-Mosaico development hardware using a retained-Recovery partition layout. Users and contributors should keep the following platform and firmware boundaries in mind:

1. **No Flash/NVS Encryption or Secure Boot**: Retained-Recovery development devices do not enable hardware Flash Encryption, NVS Encryption, or Secure Boot. Anyone with physical USB/flash access can inspect stored photos, voice memos, and configuration in flash/NAND.
2. **BLE GATT File Transfer Is Currently Unauthenticated and Unencrypted**: The on-demand BLE 5.0 GATT transfer service (`main/hw/mp_transfer_ble.c`) does not enforce BLE bonding, passkey/MITM pairing, or application-layer encryption/authentication. To preserve compatibility with existing builds and companion tools, the GATT wire protocol is unchanged in `1.1.1`. Remote XiaoZhi MCP auto-start of transfer radios (HTTP/AP/BLE) is disabled—opening transfer returns `confirm_on_device: true` so sharing must be started explicitly on the device inside Photo Vault. Only enable BLE transfer in a trusted physical environment and exit the transfer screen when finished.
3. **Cleartext Local HTTP Transfer (`:8088`)**: Station-mode QR transfer (`main/hw/mp_transfer_http.c`) serves cleartext HTTP over the local Wi-Fi network protected by a per-session token (constant-time comparison). On untrusted LANs, prefer the device's temporary private WPA2-PSK hotspot (AP mode).
4. **Cross-IDEA Shared Storage (`sysmeta`)**: Shared device metadata persisted in `sysmeta` / shared namespaces may be readable by other IDEAs installed on the same device. Do not store per-app secrets there.
5. **Factory Reset & Core Dump Erasure**:
   - *System only* and *Also erase photos* resets keep core dumps and non-targeted partitions intact.
   - *Erase all data* (`MP_RESET_ALL`) wipes the default `nvs` partition, Pocket NAND media (requiring mounted NAND and aborting on incomplete wipe), and calls `esp_core_dump_image_erase()` to clear saved core dumps, while preserving installed IDEA binaries, `phy_init`, Recovery, and `sysmeta` device identity/pairing.
6. **Camera & Cloud Vision Controls**:
   - Remote MCP `self.camera.take_photo` cannot activate the DVP camera while a blocking overlay (screen off, Control Center, boot, or setup) is active.
   - Vision upload requests (`main/mcp/mp_camera_vision.c`) reject literal IPv6 addresses, `localhost`, `*.local`, and private/loopback/link-local literal IPv4 ranges (`0/8`, `10/8`, `127/8`, `169.254/16`, `172.16/12`, `192.168/16`).
