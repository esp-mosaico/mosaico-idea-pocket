| 支持的芯片 | ESP32-S31 |
| ---------- | --------- |

# 可复用 ESP-IDF 组件目录

* [English Version](./README.md)

Mosaico Pocket 在 `components/` 目录下提供三个按 ESP-IDF 规范封装的可复用组件，全部公开头文件均包含 C++ 兼容保护与 `Apache-2.0` SPDX 许可声明。

| 组件名称 | 核心职责 | 说明文档 |
| --- | --- | --- |
| [`mosaico_module_mgr`](./mosaico_module_mgr/) | 左右扩展槽热插拔识别、EEPROM V1 描述校验、事件订阅及共享 I2C 槽位独占管理 | [组件说明](./mosaico_module_mgr/README.md) |
| [`mosaico_module_camera`](./mosaico_module_camera/) | OV3640 / SC101IOT DVP 相机模组驱动，负责左槽独占、`/dev/video2` 生命周期与低功耗休眠管理 | [组件说明](./mosaico_module_camera/README.md) |
| [`mp_vision_cam`](./mp_vision_cam/) | 纯 C 零分配 UYVY422 转 RGB565 预览转换、双磁传感翻转镜头朝向判定与按键活动滤波工具 | [组件说明](./mp_vision_cam/README.md) |
