| Supported Targets | ESP32-S31 |
| ----------------- | --------- |

# Reusable ESP-IDF Components

* [中文版](./README_CN.md)

Mosaico Pocket bundles three reusable ESP-IDF components under `components/`. Every public C header provides `#ifdef __cplusplus extern "C"` guards and carries an `Apache-2.0` SPDX license header.

| Component | Description | Documentation |
| --- | --- | --- |
| [`mosaico_module_mgr`](./mosaico_module_mgr/) | Hot-pluggable expansion-slot discovery, EEPROM V1 descriptor validation, event subscription, and exclusive slot claim/release over shared I2C | [Component README](./mosaico_module_mgr/README.md) |
| [`mosaico_module_camera`](./mosaico_module_camera/) | Managed OV3640 / SC101IOT DVP camera driver with left-slot claim, `/dev/video2` lifecycle control, and power-down management | [Component README](./mosaico_module_camera/README.md) |
| [`mp_vision_cam`](./mp_vision_cam/) | Pure-C, allocation-free UYVY422-to-RGB565 preview converter, magnetic flip-hinge facing detection, and key/sensor activity helpers | [Component README](./mp_vision_cam/README.md) |
