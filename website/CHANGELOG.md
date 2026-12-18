# 1.2.0 版本更新说明

**Mosaico Pocket 1.2.0** 全面迁移至开源 [**Mosaico IDEA SDK v0.9.0**](https://github.com/esp-mosaico/mosaico-idea-sdk/releases/tag/v0.9.0)（`>=0.9.0`，ABI v3），彻底移除全部 24 项构建期 monkey patch，新增 5 款组件微应用（合计 **43 款微应用**，覆盖 **7 个桌面页** + 3 槽首页 Dock），并接入真实 BLE Observer 扫描、零配置独立主机模拟器与 GitHub Actions CI。

## 本版本变更

- **迁移至开源 `mosaico-idea-sdk`（`>=0.9.0`）与零补丁构建**：将图形渲染（`mosaico_gfx`）、主题（`mosaico_theme`）、画布字体（`mosaico_canvas_font`）、音频/DSP（`mosaico_audio` / `mosaico_dsp`）、JPEG/zlib、时区/农历与 NAND 存储封装统一切换至 SDK 可复用组件，完整删除 `tools/build_patches/` 下 24 个补丁脚本。
- **新增 5 款组件微应用（总计 43 款）**：新增**个人工牌**（`badge`，支持本地网页编辑）、**城市电台**（`radio`）、**谁是卧底**（`undercover` 多人聚会游戏）、**网络测速**（`nettest`）与**网易云音乐**（`netease` 黑胶播放界面）。
- **信号雷达真实 BLE 扫描与节日彩蛋**：信号雷达启用真实 NimBLE Observer 扫描；新增圣诞日彩蛋（圣诞帽、主屏飘雪与摇晃触发特效）。
- **资源包压缩与更大分区余量**：压缩 `assets/fortune_pack.bin`（`1.89 MB → 748 KB`）、`assets/orbit_hello.bin`（`190 KB → 17 KB`）与 `assets/vibe_icons.bin`（`155 KB → 23 KB`），`main_app`（`10.69 MiB`）剩余 `41.4%`、`product_assets`（`1.50 MiB`）剩余 `50%`。
- **零配置主机仿真与跨平台 CI**：新增 `sim/standalone_shim` 与 `.github/workflows/host-ci.yml`（覆盖 Ubuntu Standalone、macOS Standalone 与 Ubuntu SDK `v0.9.0` 矩阵），修复 Linux glibc 下 `mp_radio_net.c` 的 `nanosleep` 兼容性。

## 兼容与提示

- **恢复系统版本要求**：`mosaico-pocket-v1.2.0.irisfw` 声明 `minimum_recovery_version` 为 **`0.3.0`**，兼容 Vibe Mode `0.3.0` 及以上恢复环境（16 MiB 闪存 `mosaico-retained-test-2m-v2` 布局）。
- **娱乐与免责说明**：每日灵签与小决定全部结果基于预设文案与本地随机算法生成，仅供休闲娱乐与文化体验，不具备预测或现实决策参考价值；股市行情、天气、航班与电台等联网信息仅供参考。

## 已完成验证

- **主机测试**：Standalone `19/19` 与 SDK `v0.9.0` 联动 `20/20` 全部原生 C 测试套件在 `ASan + UBSan` 下 100% 通过。
- **ESP32-S31 固件构建与预算门禁**：基于公开仓库 `esp-mosaico/mosaico-idea-sdk@v0.9.0`（`d154582`，`ESP-IDF v6.1-dev-8142-g188e3e55bb2`）构建完成：
  - 主应用镜像（`main_app` / `ota_0`）：`6,561,600 B`（分区容量 `11,206,656 B`，占用 `58.6%`，余量 `4.43 MiB`）
  - 发布包 `mosaico-pocket-v1.2.0.irisfw`：`6,435,427 B`（`minimum_recovery_version: 0.3.0`，SHA-256 `df3eeb0c390d902e7def21f06655bbd868864ce1660bcf4703f791c0f734d1a1`），经 `tools/prepare_vibe_bundle.py` 全 5 分区 SHA-256 校验通过。
- **ESP32-S31 实机验收**：通过 ESP-Iris `system-update` 实机刷入并验收通过（`project_name=mosaico_mosaico_pocket`、`app_version=1.2.0`、`lifecycle_state=2`、`last_result=0`、`crash_count=0`、实机 ELF SHA-256 与构建产物 100% 一致，实测内部 SRAM 空闲 `128,899 B` / 最低水位 `72,624 B`，PSRAM 空闲 `4,624,052 B` / 最低水位 `4,621,688 B`）。
