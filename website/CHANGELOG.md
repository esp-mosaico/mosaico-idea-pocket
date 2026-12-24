# 1.3.1 版本更新说明

**Mosaico Pocket 1.3.1** 基于开源 [**Mosaico IDEA SDK v0.9.3**](https://github.com/esp-mosaico/mosaico-idea-sdk/releases/tag/v0.9.3) 构建，全面参照 Vibe Mode 原生体验重构无线网络设置，实现与 Vibe Mode 共享 `sysmeta` Wi-Fi 凭据、免跳转直连配网，并彻底修复旧设备默认 NVS 分区爆满导致无法配网的问题，同时固件体积缩减约 **216 KiB**。

## 本版本变更

- **无线网络设置重构为 Vibe Mode 直连双屏体验**：
  - 彻底移除多层跳转页与多余的手机扫码配网按钮，打开「设置 → 无线网络」首屏即直接展示当前连接状态卡、最多 10 个附近热点（Vibe Mode 已保存热点优先置顶）以及「重新扫描」「忘记网络」按钮。
  - 点击开放热点或已保存热点原地直连零跳转；点击加密热点直接呼出内联 4 模式触摸键盘输入密码（支持明文/掩码切换与 8–63 位长度校验，提交或返回即清零内存草稿，成功后同步写入 Vibe Mode 共享 `sysmeta`）。
  - 统一控制中心无线药丸、小智离线提示与系统设置的配网入口，全部直达无线网络页。
  - 关闭未使用的系统独立配网页面与配网语音资源，应用固件与 `.irisfw` 安装包体积缩减约 **216 KiB**。
- **Vibe Mode 共享存储继承与满 NVS 自愈（SDK v0.9.3）**：
  - 启动与切网优先读写 Vibe Mode 共享 `sysmeta` 分区，切换 IDEA 无需重复配网；忘记网络仅清理共享 Wi-Fi 凭据，保留自定义共享信息与系统偏好。
  - 修复历史安装过多第三方 IDEA 导致默认 `nvs` 分区写满时触发 `ESP_ERR_NVS_NOT_ENOUGH_SPACE` 及 `reason=15` 四次握手超时的问题：主动降级至 RAM Wi-Fi 配置并清空过期 PMK 缓存，同时按白名单安全回收孤立第三方命名空间，绝不触碰 `sysmeta` 与本机核心数据。

## 兼容与提示

- **恢复系统版本要求**：`mosaico-pocket-v1.3.1.irisfw` 声明 `minimum_recovery_version` 为 **`0.3.0`**，兼容 Vibe Mode `0.3.0` 及以上恢复环境（16 MiB 闪存 `mosaico-retained-test-2m-v2` 布局）。
- **数据升级兼容**：无损保留现有系统设置、桌面布局、磁印槽位与本地记录，并自动继承 Vibe Mode 已保存的 Wi-Fi 凭据。

## 已完成验证

- **主机测试**：SDK `127/127`、Pocket 独立模式 `19/19` 与 SDK `v0.9.3` 联动 `20/20` 全量 ASan+UBSan 测试套件通过。
- **ESP32-S31 固件构建与预算门禁**：基于 `esp-mosaico/mosaico-idea-sdk@v0.9.3`（`ESP-IDF v6.1-dev-8142-g188e3e55bb2`）构建完成：
  - 主应用镜像（`main_app` / `ota_0`）：`6,363,600 B`（分区容量 `11,206,656 B`，占用 `56.8%`，余量 `4.62 MiB`，较 `1.3.0` 缩减 `261.6 KiB`），静态内部 SRAM `275,820 B`（`layout_failures: []`）。
  - 发布包 `mosaico-pocket-v1.3.1.irisfw`：`6,266,663 B`（`minimum_recovery_version: 0.3.0`，SHA-256 `7c129db155a63e2beeab4defa8ab8cf61a6126e350c10f9eaede97057efeffe4`，较 `1.3.0` 缩减 `208.7 KiB`）。
- **ESP32-S31 实机验收**：通过 ESP-Iris `system-update` 在 `52FA` 与 `618A` 两台 ESP32-S31 真机实测验证（`app_version=1.3.1`、`crash_count=0`），覆盖满 NVS 旧设备继承 Vibe Mode Wi-Fi、首屏扫描与热点列表、内联键盘输入与长度校验、控制中心直达无线网络页及小智就绪状态。
