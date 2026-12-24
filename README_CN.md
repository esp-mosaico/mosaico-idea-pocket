| 支持的芯片 | ESP32-S31 |
| ---------- | --------- |

# Mosaico Pocket

* [English Version](./README.md)

> **源码发布与依赖说明**：完整的 ESP32-S31 固件构建依赖 **Mosaico IDEA SDK**（`mosaico-idea-sdk`，`>=0.9.0`，ABI v3）。可直接安装的预编译 `.irisfw` 固件包请前往 [GitHub Releases](https://github.com/esp-mosaico/mosaico-idea-pocket/releases) 或 [Mosaico Ideas 发布页](https://mosaico.ai/zh-hans/software/ee65EH9et3mk) 获取。本仓库自有源码采用 Apache-2.0 协议，但链接后的固件产物还包含遵循 **Espressif Modified MIT / ESPRESSIF MIT**（仅限用于乐鑫产品）与 **FreeType（FTL / GPLv2）** 协议的外部组件，详见 [`THIRD_PARTY_LICENSES.md`](./THIRD_PARTY_LICENSES.md) 与 [`NOTICE`](./NOTICE)。

![Mosaico Pocket 总览](./website/covers/cover-hero.png)

Mosaico Pocket v1.3.0 是面向 ESP32-S31 Mosaico 硬件平台（`480x480` AMOLED 触摸屏）打造的一体化掌上工具箱与微应用桌面套件，基于 **Mosaico IDEA SDK**（`ABI v3`，脚手架第 5 版）构建。

系统内置 **43 款微应用**（**36 款内置 + 7 款自动发现组件应用**：3D 魔方、3D 跑车/星轨、个人工牌、城市电台、谁是卧底、网络测速与网易云音乐），分布在 **7 个主题桌面页** 与 **3 槽位首页快捷栏**（默认放置小智、相机、系统设置），采用 64 KiB PSRAM 共享应用状态区、按实际经过时间推进的后台计时与流式音频、25 Hz 麦克风音频 DSP 管线、7 个小智 MCP 入口以及中英双语界面，并提供完整的主机端 20 项 ASan+UBSan 单元测试与浏览器交互仿真器。

## 新增应用

从[开发指南](docs/APP_DEVELOPMENT.md)、[公共控件](docs/COMPONENTS.md)、[双语样板截图](docs/APP_EXAMPLES.md)和 [Agent Skill](.agents/skills/build-pocket-app/SKILL.md) 开始。在 `main/apps/<分类>/<应用名>` 中放置清单、代码和测试，固件和模拟器会自动发现。[泡茶计时器](examples/tea/) 演示后台服务、通知和小智前台查询，默认不编入固件。

[系统设置与 Vibe Mode](docs/VIBE_SETTINGS.md) 支持原版图标、滑动触感、共享信息和 30% 省电亮度上限。恢复出厂设置提供三档清理范围（仅重置系统设置 / 重置并清理图片 / 清理所有信息），默认保留 NAND 文件，涉及清理媒体的模式在 NAND 未挂载时会阻止提交，格式化需在 Vibe Mode 中另行确认。

从屏幕顶部任意位置下拉，点击铃铛查看本次开机最近 20 条通知。在设置中可逐个选择正常、仅通知中心或关闭。闹钟和低电量由系统管理。

## 架构特性

- **SDK 契约**：兼容 Mosaico IDEA SDK `>=0.9.0`、ABI v3（`product_descriptor_get()`、`product_board_config_get()`）、脚手架第 5 版，集成 ESP-GSP 显示与触控管线及 NVS 持久化存储。
- **桌面外壳与系统浮层**：
  - **主屏**：顶部状态栏、交互式主卡片（点击循环切换日期、后台计时/番茄钟/秒表/白噪音、倒数日、电量与在线状态）、实时模拟时钟（每次开机随机显示 Mosaico Tapisserie 或 Orbital Regulator，长按可切换）以及底部 3 个可自定义圆形快捷应用槽。
  - **七页圆形图标桌面与列表视图**：40 款非固定应用按 7 大场景分组排布（`118x118` 抗锯齿圆形徽章图标），支持切换完整列表模式。
  - **系统浮层**：下拉控制中心（亮度、音量、静音、触感、免打扰、旋转锁定、息屏常显、补光、后台任务）、最近应用切换器、系统设置浮层、小智语音浮层、游戏防打断提醒横幅以及像素位移防烧屏常显时钟。
- **内存与渲染优化**：
  - 全部 43 款应用分时复用同一块 64 KiB PSRAM 状态区（`MP_APP_STATE_ARENA_BYTES`）。
  - 零静态 BSS 占用的逐行 4-bit RLE 图标解码器（`main/core/mp_icons.c`），紧凑存储内置 `86x86` 16 色 RGB565 图标及各组件应用图标。
  - 预烘焙 4-bit 抗锯齿位图字体表（融合 Archivo Extended、Inter 与 Noto Sans CJK SC）。
- **音频与数字信号处理**：25 Hz 麦克风 DSP 引擎（`main/core/mp_dsp.c`）支持实时 RMS dB(A) 声压测算、FFT 频谱分析与 YIN 基频音高识别，配合实时合成音频提示音、节拍器、颂钵共鸣与双层程序化白噪音。

## 应用目录

### 首页快捷栏（默认 3 槽）

| 序号 | 应用名称 | 标识 | 功能简介 |
| --- | --- | --- | --- |
| 1 | 小智 | `xiaozhi` | 语音助手对话界面与按需查询的应用操作 |
| 2 | 相机 | `camera` | 实时取景预览、移动哨兵监测、取色器与 AI 识图抓拍（需连接摄像头扩展模块） |
| 3 | 系统设置 | `settings` | 亮度、音量、触感、语言、时区（支持按 IP 自动定位与 42 个手动时区/夏令时）、表盘皮肤、隐私安全（位置隐藏与 4 位 PIN 锁屏）、Wi-Fi 状态、硬件诊断与恢复出厂设置 |

### 第 1 页：核心与日常（6 款）

| 序号 | 应用名称 | 标识 | 功能简介 |
| --- | --- | --- | --- |
| 4 | 时钟 | `clock` | 多皮肤模拟与数字表盘、双闹钟、秒表、倒计时与世界时钟 |
| 5 | 天气地球 | `weather` | 可交互三维纹理地球仪，支持 1.0×–3.5× 双指/滑轨无级缩放与点选地球任意海陆位置实时查询 Open-Meteo 天气、展开 12 小时预报、空气质量、IP 定位与真实 UTC 太阳晨昏线 |
| 6 | 日历 | `calendar` | 1901-2099 公历与农历、二十四节气及重要事件倒数日 |
| 7 | 留声相册 | `vault` | SPI NAND 照片（最多 128 张）与录音（8 槽）库，支持 [免安装扫码互传](./tools/pocket_link/README.md)、iPhone 快捷指令、临时热点和蓝牙 BLE 5.0 |
| 8 | 留声机 | `echo` | 语音备忘录制与变调回放 |
| 9 | 补光灯 | `light` | 全屏手电、冷暖色温补光、求救频闪与氛围夜灯 |

### 第 2 页：桌面生态（6 款）

| 序号 | 应用名称 | 标识 | 功能简介 |
| --- | --- | --- | --- |
| 10 | 电子鱼缸 | `aquarium` | 全屏锦鲤、线条、深海、折纸、珊瑚、月夜、棱镜七种风格，每种三组鱼，支持跟手游动和摇晃互动 |
| 11 | 桌宠 | `plant` | 神秘种子长成十种花，含四种稀有花。点图鉴查看收藏，开花后可播下新种子 |
| 12 | 粉丝牌 | `fans` | 默认乐鑫信息科技，可切换到 ESP_Friends 或输入自定义 UID。两个预设账号和一个自定义账号分别记录，前台约每 10 秒、后台约每 5 分钟更新。近期曲线、7 天总数和 30 天净增只使用本机实测记录，断网时标注缓存时间。 |
| 13 | 股市行情 | `stocks` | 乐鑫科技、A 股和美股指数，支持分时图和小智播报 |
| 14 | 航班雷达 | `radar` | 实时 ADS-B 航班雷达（Flightradar24 公开源优先，`adsb.fi` v3 回退），支持 IP 定位或预设城市切换及 1.0× 真实速度直线航迹推算 |
| 15 | 数字雨 | `kinetic` | 下落字符数字雨时钟与动态排版海报 |

### 第 3 页：测量与工具（6 款）

| 序号 | 应用名称 | 标识 | 功能简介 |
| --- | --- | --- | --- |
| 16 | 计算器 | `calc` | 标准计算、科学函数、多人分账与进制转换 |
| 17 | 信号雷达 | `signal` | 真实 Wi-Fi 热点扫描雷达（SSID、BSSID、RSSI、2.4 GHz 信道与加密状态），以 RSSI 估算距离与哈希方位角显示（单天线无测向；BLE 扫描受固件配置限制不可用） |
| 18 | 水平磁探 | `level` | 基于 BMI270 的双轴气泡水平倾角仪（支持参考锁定）、双 BMM150 全 6 轴去本底磁力探针（左右双芯片 6 轴矩阵与双通道示波器、盖革提示）及 6 槽位磁印标定与物件自动识别 |
| 19 | 环境监测 | `meters` | 实时分贝声压计与环境光照度表 |
| 20 | 小决定 | `lucky` | 决策转盘、抛硬币、抽个数（含掷骰子等预设）与抽个人 |
| 21 | 每日灵签 | `fortune` | 哑光朱红五模式灵签：清刊关帝百签、1909 真牌面塔罗、三卡占星问卜、答案之书与月牙筊杯（仅供休闲娱乐与文化体验，不具备预测与决策参考价值） |

### 第 4 页：趣味与街机（6 款）

| 序号 | 应用名称 | 标识 | 功能简介 |
| --- | --- | --- | --- |
| 22 | 掌上弹珠 | `toybox` | 体感重力滚珠迷宫与掌上物理弹珠机 |
| 23 | 深矿寻宝 | `miner` | 摆钩抓矿与地下宝藏收集街机游戏 |
| 24 | 益智合集 | `puzzles` | 2048、推箱子、记忆翻牌与辨色挑战合集 |
| 25 | 经典街机 | `arcade` | 方块堆叠、贪吃蛇、打砖块与像素飞鸟街机合集 |
| 26 | 霓虹雨 | `neon_rain` | 竖屏弹幕射击战机游戏 |
| 27 | 解压 | `fidget` | 机械棘轮、捏泡泡、拨动开关、迷你迷宫与电子木鱼 |

### 第 5 页：专注与身心（4 款）

| 序号 | 应用名称 | 标识 | 功能简介 |
| --- | --- | --- | --- |
| 28 | 专注 | `focus` | 番茄工作法计时器、轮次统计与后台到期提醒 |
| 29 | 呼吸 | `breathe` | 节律呼吸呼吸引导与颂钵冥想 |
| 30 | 白噪音 | `noise` | 双层程序化雨声/粉噪/褐噪混音器与助眠渐隐定时 |
| 31 | 健身 | `workout` | 间歇训练计时器与 10 项动作组数记录 |

### 第 6 页：OCTAVE 音乐（5 款）

| 序号 | 应用名称 | 标识 | 功能简介 |
| --- | --- | --- | --- |
| 32 | 调音 | `tuner` | 实时 YIN 半音阶调音表，支持稳音保持与标准音发声 |
| 33 | 节拍 | `beat` | 声光电与触感多模节拍器，支持点击测速 |
| 34 | 音阶和弦 | `chords` | 常用音阶查询与交互式和弦琴键 |
| 35 | 指板 | `fret` | 吉他与尤克里里和弦、音阶指板图谱 |
| 36 | 声波 | `scope` | 实时音频示波器、FFT 频谱图与人声音域分析 |

### 自动发现组件应用（7 款）

| 序号 | 应用名称 | 标识 | 归属分页 / 默认槽位 | 功能简介 |
| --- | --- | --- | --- | --- |
| 37 | 魔方 | `cube`（`id: 36`） | 趣味与街机（默认第 5 页第 5 槽） | 可交互 3D 三阶魔方，支持打乱、滑动拧转与视角旋转 |
| 38 | 跑车 | `supercar`（`id: 37`） | 桌面生态（默认第 5 页第 6 槽） | 3D Aero GT 跑车展厅（三套件），可变形为「星轨」机甲，支持双语问候、语音对话与小智动作控制 |
| 39 | 个人工牌 | `badge`（`id: 38`） | 核心与日常（自动落位） | 5 套主题与 5 种角标布局、MECARD/URL 二维码、**ESP-NOW** 附近名片直连交换与 12 张名片夹，以及手机扫码网页编辑（含头像/背景裁剪与桌面图标排序） |
| 40 | 城市电台 | `radio`（`id: 39`） | OCTAVE 音乐（自动落位） | 接入 Radio Browser 公开 MP3 目录（8 分类 + 8 预设城市），横向刻度盘换台、收藏夹、后台播放与控制中心切歌/暂停 |
| 41 | 谁是卧底 | `undercover`（`id: 40`） | 趣味与街机（自动落位） | 3–8 人聚会游戏（96 组双语词库、卧底与可选白板、平票加赛），支持单机传机、**ESP-NOW** 多机直连与手机扫码浏览器房 |
| 42 | 网络测速 | `nettest`（`id: 41`） | 测量与工具（自动落位） | 3 路 HTTPS 连通性与 RTT 探测、HTTP 下载/上传吞吐实测（Cloudflare / CacheFly 预设，显式标注板端 Wi-Fi 协处理器实测） |
| 43 | 网易云 | `netease`（`id: 42`） | OCTAVE 音乐（自动落位） | 网易云音乐 Wi-Fi 直连版（无 BT 依赖）：App 扫码登录（NVS 持久化）、我的歌单/公开榜单、私人 FM、专辑封面圆盘（tjpgd PSRAM 解码）、128k MP3 后台播控与 3 行同步 LRC 歌词（含 LRCLIB 外文回退） |

## 按键与手势交互

| 操作 | 效果 |
| --- | --- |
| 从底边上滑松手 | 退出应用回到原桌面页、列表位置或表盘。在桌面上滑回表盘，在设置中上滑关闭设置。在应用、主屏或桌面上滑至少 80 像素，停稳约 180 毫秒再松手可打开后台 |
| 在底边中间横滑 | 快速切换最近使用的应用。后台中左右划卡片，点按进入，上划卡片关闭 |
| 长按应用图标约半秒 | 拖动可移动或交换图标，也可以点选空位移动图标。拖到左右边缘停留可跨页。底下一排是主屏快捷栏 |
| 选中图标后点“移除” | 隐藏图标并保留应用数据。后台的“已移除”页可打开一次或恢复到桌面。原位置已占用时放入附近空位 |
| 从顶边下拉 | 在控制中心左右划动左下任务卡，分别管理专注、倒计时、秒表或白噪音。点任务名称进入应用，点下方按钮暂停或继续 |
| 从左边缘右滑 | 返回上一级。部分沉浸式应用保留自己的手势 |
| 单击 BOOT | 主屏进入桌面，桌面翻页，应用内触发即时动作。长按打开设置，部分独占按键的应用除外 |
| 单击 AI | 关闭浮层或逐层返回。游戏优先暂停。在主屏锁屏 |
| 双击按键 | 主屏双击 AI 或 BOOT 打开后台。桌面双击 BOOT 打开后台，双击 AI 回主屏。应用内单击无需等待双击窗口 |
| 长按 AI | 唤起小智，上下拖动字幕条可让出位置，点按可展开，点停止键结束会话。切换应用可继续对话 |
| 摇一摇或扣放 | 响铃时摇动可贪睡 5 分钟。开启翻转静音后，扣放可关闭当前提醒 |

### 应用内手势

从屏幕中间起手，避开返回、控制中心和后台手势的边缘区域。

| 应用 | 操作 |
| --- | --- |
| 电子鱼缸 | 在水中划动引鱼，点按投喂，双击激起水波，摇晃惊散鱼群。点屏幕底部调出菜单，上排切换鱼群风格，再点已选风格换一组鱼，圆点显示组别。下排控制投喂、光照、图鉴和时钟。菜单自动收起，重启前保留上次选择的风格 |
| 桌宠、数字雨、粉丝牌 | 拨动植物，触摸数字雨，拖动粉丝趋势图查看日期，长按对比。点自定义行右侧箭头修改 UID，清空再点移除可停止跟踪 |
| 行情、天气地球 | 指数详情上下划切换同组指数。拖动地球旋转，在下方天气栏横划换城市 |
| 日历、时钟 | 长按日期进入倒数日编辑，确认后才保存。在闹钟翻页牌和倒计时旋钮以外横划切页 |
| 相机、相册、留声机 | 横划取景区切模式，取色模式保留拖动取色。全屏照片下划退出，横划留声机槽位尺切换录音 |
| 小智、设置 | 左划查看小智提问示例，右划返回语音页。点击设置标题回到列表顶部 |
| 计算器、灵签、航班雷达、信号雷达 | 快划列表后松手继续滚动，停住再松手可精确定位 |
| 解压、益智合集、深矿寻宝 | 一笔划过多个气泡，长按棋盘撤销 2048 或推箱子上一步，上划收钩 |
| 调音、声波、和弦、指板 | 长按右上角恢复标准音，长按波形冻结，滑动转盘试听和弦，快速跨弦扫奏 |
| 健身、呼吸 | 左右划选择训练预设，在颂钵页摇动设备敲响颂钵 |

**后台与隐私**

最近使用保留最多 6 张卡片。相机、留声相册、留声机和小智以图标代替画面。支持保存状态的应用可恢复进度，游戏恢复时先暂停。其他应用重新进入，设置以浮层打开。缩略图和应用进度只存于 PSRAM，分别最多占用 300 KiB 和 96 KiB。内存不足或重启时可能丢失。

关闭卡片、移除图标与停止任务相互独立。时钟提醒、专注、秒表和白噪音可以在切换应用后继续。真机倒计时与系统共用一个计时器，由系统负责到期提醒。闹钟使用同步后的本地时间。离开录音界面时会结束录音并尝试保存。

## 语音工具接口

小智每次连接注册 5 个通用工具、1 个只读行情工具和 1 个相机识图工具。按需查询当前应用支持的操作，切换应用无需重新注册工具。主机测试校验产品工具目录不超过 4096 字节。当前框架的真机日志 `mp_mcp` 可查看包含系统工具和消息封装的每页字节数、工具数以及是否还有下一页。

### 养成与小智联动

鱼缸从两尾小鱼苗开始。吃掉饲料才计入进度，累计吃掉 5、12、21、32、45、60、77、96 粒时分别增加一个成员，最多 10 个。每条鱼会随个人进食量和全缸进度长大。打开菜单后点右上角进度，可问小智下一尾鱼何时出现。换画风不重置成长记录。

进入桌宠，浇水或补光让种子发芽。20、60、120 XP 分别进入小苗、花苞和盛开阶段。种子选定后不会因重进而改变。前十轮不重复，六种常见花、四种稀有花。点右上角问小智当前进度。开花后进图鉴可再播种。存档 v3 会迁移 v1 和 v2 的已有进度。

小智的「联动」页列出语音示例，查询按钮只读取规则。8.3.0 规则通过 `self.automation.manage` 的 `catalog` 逐页发现，按返回的 `next` 读取更多。下表列出可交给 `self.automation.add` 的示例组合。

| 条件 when | 动作 then | 效果 |
|---|---|---|
| `pocket.focus_done` | `pocket.feed=3` | 自然完成一轮专注，投喂三粒 |
| `pocket.new_fry` | `pocket.water=1` | 新鱼苗加入后，给花浇水 |
| `pocket.bloom` | `toast=花开了` | 开花时显示提醒 |

规则保存在设备上。投喂和浇水在对应应用的养成界面可见时执行，等待中的投喂最多 8 粒，浇水最多 1 次，超出时拒绝新动作。重启会清空尚未执行的动作。没有预置启用的联动。

| 工具 | 用法 |
| --- | --- |
| `pocket.list_apps` | 每页最多返回 6 个可见应用，按 `next` 继续传 `offset`。传 `app=current` 可查询当前页动作，也可指定应用标识 |
| `pocket.open_app` | 按名称或标识打开应用，可指定 `tab`。返回 `direct`、`local` 和 `context_id` |
| `pocket.app_action` | 传 `app` 和 `action`。按动作使用 `value`、`extra`、`option` 或 `text`。当前页操作需携带有效的 `context_id` |
| `pocket.go_home` | 回主屏并保留可恢复的进度 |
| `pocket.get_status` | 查询当前应用及操作、电量、传感器与后台任务，在行情页附带屏幕报价 |
| `query_stock` | 省略 `code` 或传 `current` 读取当前个股、指数详情或大盘列表。也可传名称、拼音、带市场的代码或六位 A 股代码 |
| `self.camera.take_photo` | 通过 `question` 传入识图问题，识别一帧画面，不存入相册 |

在「相机 → 识图」中，点中间快门查看本地分析。点「唤小智」会使用本次请求的识图配置向小智发送一帧画面。等待时可继续预览，点「取消」可结束等待，已经开始的上传无法撤回。查看结果后点「重测」返回实时预览。

从后台切回行情会恢复之前的列表或指数详情。划掉卡片后再次打开则回到乐鑫科技。使用 `pocket.open_app` 时可传 `app=stocks` 和 `tab=纳指` 直接打开详情。切换标签或指数后，先用 `pocket.list_apps` 获取新的 `context_id` 再执行页面操作。

在行情页长按图表或列表即可让小智播报，也可长按 AI 键直接提问。未能刷新或超过 45 秒未收到新报价时，旧数据会标为缓存。报价时间来自行情源，可能为上一个交易日。六位代码 `000001` 默认指深市个股，上证指数请用 `上证指数` 或 `000001.SH`。按名称查询时，仅将查询词发给腾讯行情搜索服务。

例如，先用 `pocket.open_app` 打开 `calc`，再把返回的 `context_id` 与 `app=calc`、`action=eval`、`text=6*7` 传给 `pocket.app_action`。若收到 `stale_context`，先重新查询当前应用。可以直接指定 `app=focus`、`action=start_pomodoro`、`value=25` 启动专注。专注和白噪音各有独立的停止操作。

## 硬件支持说明

### 主板已验证板载硬件（ESP32-S31 Mosaico 主板）

- **显示与触控**：`480x480` AMOLED 电容触摸屏（通过 Mosaico IDEA SDK 与 ESP-GSP 驱动）。
- **物理按键**：侧边 `BOOT` 键与 `AI` 键，支持按下边沿、单击、双击与长按识别。
- **惯性传感器**：BMI270 六轴 IMU（`mosaico_board_motion_snapshot`），支持水平仪、重力滚珠、摇一摇贪睡与翻转静音。
- **音频与触觉反馈**：板载扬声器、麦克风 DSP 采集与线性马达（`mosaico_rt_haptic` 及 `bsp_motor_set_strength`）。
- **网络与存储**：Wi-Fi 联网状态与热点 RSSI 扫描（`mosaico_board_network_scan_*`）、电量计、NVS 持久化配置及 PSRAM 帧缓冲/应用状态区/相册缓存。

### 可选磁吸扩展模块（按实际硬件挂载启用）

固件通过 `mosaico_module_mgr` 与 `mosaico_board_subboard_get_instance()`（`main/hw/mp_subboards_esp.c`）在运行时动态探测左右扩展槽热插拔状态，未连接扩展模块时相关应用会优雅降级：

- **左侧摄像头模块**：支持热插拔检测与错槽提醒，启用 OV3640 / SC101IOT 实时 DVP 取景、双 BMM150 翻转镜头自拍镜像、移动哨兵、屏幕取色、机载 NAND JPEG 抓拍与一击唤小智云端识图。
- **右侧交互板模块**：自动识别后启用环境光照自动调光、6 颗 WS2812 RGB 氛围灯同步、PIR 人体感应、38 kHz NEC 红外发射，以及立握 `270°` 掌机 `L/R` 机械侧键游戏操控。
- **摇杆扩展模块**：插入左右任一槽位均可自动识别并上报状态。

## 主机仿真与测试

全部核心图形库、外壳交互、MCP 工具、音频 DSP、持久化校验以及 43 款应用均可在 macOS/Linux 主机端直接编译，并启用地址与未定义行为检测（`ASan + UBSan`）。

### 一、编译并运行主机测试套件

主机端构建依赖 `zlib`、`freetype` 与 `opus` 开发库（macOS 可执行 `brew install freetype opus`，Debian/Ubuntu 可执行 `sudo apt install zlib1g-dev libfreetype-dev libopus-dev`）。

```sh
cmake -S tests/sim -B build_sim
cmake --build build_sim -j
ctest --test-dir build_sim --output-on-failure --no-tests=error
```

如需额外运行 SDK 联动测试，可通过 `-DMOSAICO_IDEA_SDK_ROOT=/path/to/mosaico-idea-sdk` 或 `MOSAICO_IDEA_SDK_ROOT` 环境变量指定 SDK 目录。

主要构建目标包含 20 项 `ASan + UBSan` CTest 测试套件（均通过 `MP_NET_OFFLINE_TEST=1` 严格离线执行）：
- `product_adapter` 与 `mosaico_pocket`：ABI v3 清单契约、外壳、MCP 工具目录、DSP、存储与 43 款应用单元测试。
- `component_cube` 与 `component_supercar`：3D 魔方与 Aero GT / 星轨机甲变形、语音事件与 MCP 动作测试。
- `component_badge`、`component_radio`、`component_undercover`、`component_nettest` 与 `component_netease`：个人工牌/桌面排序/ESP-NOW 交换与 NAND 清理、城市电台目录解析/SSRF 过滤/流式音频与后台播控、谁是卧底规则与 ESP-NOW 回环联机、网络测速换算与 4 位 PIN 锁屏、网易云 WEAPI/EAPI 加解密/扫码解析/LRC 歌词与后台播控测试。
- `vibe_settings`、`timezone`、`live_feeds`、`notifications`、`media_transfer`、`camera_vision` 与 `photo_lfs`：Vibe 设置与重置保护、时区表/POSIX/JSON/世界时钟、IP 定位/Open-Meteo/FR24/`adsb.fi` 解析与离线应用冒烟、通知中心、扫码/蓝牙互传、相机识图与移动检测、NAND LittleFS 相册持久化测试。
- `aquarium_motion`、`garden_growth`、`bilibili_accounts`、`standalone_shim` 与 `care_automation`：鱼群运动与成长、花种收藏与迁移、粉丝牌多账户与断网缓存、ABI v3 契约与 ISO/IEC 18004 QR 编码器测试，以及框架联动测试。
- `tests/sim/test_host_e2e.py`：主机端到端集成测试（清单/目录生成、无头 PPM 渲染、`sim/web_server.py` HTTP 交互与安全防线、QR 真扫码还原以及构建补丁幂等校验）。
- `mp_sim_headless`：无头 `480x480` 视觉验证渲染器。
- `libmp_pocket_sim.{dylib,so}`：供浏览器交互仿真器调用的共享库。

### 二、启动交互式浏览器仿真器

完成 `build_sim` 编译后，运行以下命令（需安装 Python 3 与 Pillow）：

模拟器会自动探测系统 CJK 字体显示动态中文，也可用 `MOSAICO_SYSTEM_FONT` 指定 `.otf`、`.ttf`、`.ttc` 或 `.gspb` 文件。

```sh
python3 sim/web_server.py 8765
```

随后在浏览器中访问 `http://127.0.0.1:8765`，即可体验完整 `480x480` 触控交互、虚拟 `AI` 与 `BOOT` 实体按键、传感器数值滑块以及小智语音指令调试。

## 固件编译与部署

### 环境要求

- **ESP-IDF 6.2**（目标芯片 `esp32s31`；开发构建实测版本 `v6.1-dev-8142-g188e3e55bb2`）
- **Mosaico IDEA SDK**（`mosaico-idea-sdk`，`>=0.9.0`，ABI v3，脚手架第 5 版），并初始化其 `esp-mosaico-utils` 子模块。请先加载 ESP-IDF 环境，并通过 `MOSAICO_IDEA_SDK_ROOT` 指向本地 SDK 目录（或放置于 `third_party/mosaico-idea-sdk`）。

Mosaico Pocket 只在构建目录的私有副本中应用运行时、显示、相机与语音补丁，不会修改共享的 ESP-IDF 或 SDK 源码。

### 本地构建和校验

```sh
export MOSAICO_IDEA_SDK_ROOT="/path/to/mosaico-idea-sdk"
idf.py -B build_esp32s31 -DIDF_TARGET=esp32s31 \
  -DMOSAICO_IDEA_SDK_ROOT="$MOSAICO_IDEA_SDK_ROOT" \
  -DMOSAICO_DEVELOPMENT_EXTERNAL_SDK=ON build system-update-bundle
python3 "$MOSAICO_IDEA_SDK_ROOT/tools/verify_sdkconfig.py" \
  --allow-product-nimble build_esp32s31/config/sdkconfig.h
python3 "$MOSAICO_IDEA_SDK_ROOT/tools/check_product_budget.py" \
  --manifest product.json \
  --app-bin build_esp32s31/mosaico_mosaico_pocket.bin \
  --map build_esp32s31/mosaico_mosaico_pocket.map \
  --asset-bin build_esp32s31/mmap_build/mosaico-product-assets/product_assets/product_assets.bin
python3 "$MOSAICO_IDEA_SDK_ROOT/tools/verify_product_version_metadata.py" .
```

也可直接运行一键封装命令 `python3 tools/pocket.py check`（依次执行全部 20 项主机测试、ESP32-S31 增量构建、sdkconfig 与资源预算门禁以及发布包校验，不访问 USB）。对已提交的版本可向 `verify_product_version_metadata.py` 追加 `--release-gate`。正式发布还需在固定框架基线下运行 `verify_product_baseline.py` 和 `test_product_firmware_release.sh`。

### 保留恢复系统的升级方式

应用运行在 `ota_0`，`vibe_mode` 中的恢复系统必须保留。运行 `python3 tools/prepare_vibe_bundle.py`（默认 `--min-recovery 0.3.0`）校验分区布局、应用和各组件哈希，生成兼容 Vibe Mode `0.3.0` 及以上版本的统一发布包。刷写时请传入你自己的开发板 ESP-Iris 标识：

```sh
export POCKET_DEVICE_ID="<HEX_DEVICE_ID>"
export POCKET_ENDPOINT="<USB_ENDPOINT>"
python3 tools/pocket.py status
python3 tools/pocket.py flash
```

（也可直接传入 `--device-id` 和 `--endpoint`；数据分区未变更时可追加 `--app-only` 仅更新 `ota_0`。）**禁止**使用原始 `idf.py flash` 或 `erase-flash`。

## 资源预算

声明于 [`product.json`](./product.json)（16 MiB Flash `mosaico-retained-test-2m-v2` 分区布局）：

| 资源项 | 当前估算 | 硬性预算上限 |
| --- | ---: | ---: |
| 固件闪存（`ota_0`） | 6,150,000 B（5.87 MiB） | 11,206,656 B（10.69 MiB） |
| 静态内部 RAM | 272,000 B（265.6 KiB） | 294,912 B（288.0 KiB） |
| PSRAM 运行占用 | 7,500,000 B（7.15 MiB） | 8,388,608 B（8.00 MiB） |
| 产品资源分区 | 790,000 B（771.5 KiB） | 1,572,864 B（1.50 MiB） |

`font` 分区（`0xd20000`，`1,441,792 B` / `1.375 MiB`）存放子集化的 `Noto Sans CJK SC Medium` OTF（SIL OFL 1.1，`1,277,816 B`；覆盖 6,653 码点对话字集中的 6,457 个码点，其余 194 个非 CJK 符号与 ASCII 由内嵌的极小 `GSPZ` 回退表补齐）；`product_assets` 分区（`0xe80000`，`1,572,864 B` / `1.50 MiB`）存放压缩后的 `MPFZ` 灵签包、Opus `ORV3` 语音包与 `VIC3` 图标包。

## 字体与图标生成工具

字库与图标 C 代码表已随仓库提交，常规构建无需额外设计源文件。如需重新生成：

- **字库生成（`tools/gen_fonts.py`）**：先构建 ESP32-S31 固件以生成共享字库（生成器会自动复用系统已有字形），也可用 `MOSAICO_SYSTEM_FONT` 指定 `.gspb` 路径。依赖 `fontTools`、`brotli` 与 `Pillow`（见 [`requirements.txt`](./requirements.txt)），需要拉丁可变字体（`Archivo-Extended-Variable-latin.woff2`、`Inter-Variable-latin.woff2`）及 SIL OFL 1.1 协议的 `NotoSansCJK` 字体：
  ```sh
  MOSAICO_UI_FONTS=/path/to/mosaico-ui-fonts \
  MOSAICO_CJK_FONT=/path/to/NotoSansCJK.ttc \
  python3 tools/gen_fonts.py
  ```
- **图标生成（`tools/gen_icons.py`）**：依赖 `Pillow`，通过 `MOSAICO_UI_ICONS_DIR` 指定官方图标目录（默认 `tools/icons_official`），并结合 `tools/icons_src` 中的原创图标生成压缩表：
  ```sh
  MOSAICO_UI_ICONS_DIR=/path/to/mosaico-ui-app-icons \
  MOSAICO_ICON_STAGING_DIR=./build_icons \
  python3 tools/gen_icons.py
  ```

## 隐私、网络端点与免责声明

联网后仅以下功能会主动访问外部服务（Mosaico Pocket 本身不采集遥测数据）：

| 功能 | 访问端点 / 传输方式 | 说明 |
| --- | --- | --- |
| 自动时区与定位 | `ipwho.is`、`api.ip.sb`、`get.geojs.io`、`api.ipapi.is`（HTTPS） | 按出口 IP 依次回退查询；在「系统设置 → 时区」手动选择后立即停止自动改写时区，打开**天气地球**或**航班雷达**时仍可请求粗略城市级经纬度（不会覆盖手动时区）。 |
| 天气地球 | `api.open-meteo.com`、`air-quality-api.open-meteo.com`（HTTPS） | 读取实时天气、12 小时预报、云量、US AQI 与紫外线指数（每槽位缓存 15 分钟）。地球程序化云层按实时 `cloud_cover` 缩放；未接入 NOAA GOES 原始云图（需约 12.5 MiB PSRAM 且仅覆盖美洲/太平洋，超出 8 MiB PSRAM 硬预算）。 |
| 航班雷达 | `data-cloud.flightradar24.com`、`opendata.adsb.fi`（HTTPS） | 非官方 Flightradar24 公开网页源（免密钥，个人/学习用途）优先，失败回退 `adsb.fi` v3 开放数据（15 秒刷新、60 秒过期，最多显示 16 架最近在空航班）。离线或空域无目标时不伪造虚拟航班或航线进度。 |
| 粉丝牌 | `api.bilibili.com`（HTTPS） | 读取已配置 UID（两个预设账号及可选自定义 UID）的公开粉丝数。 |
| 股市行情 | `qt.gtimg.cn`、`web.ifzq.gtimg.cn`、`smartbox.gtimg.cn`（HTTPS） | 腾讯公开行情、分时与代码/名称搜索接口。 |
| 相机 AI 识图 | 请求级小智 `explain_url`（HTTPS） | 仅在用户主动触发或调用工具时上传单帧 JPEG；已拦截 `localhost`、`*.local`、IPv6 字面量及私网/回环/链路本地 IPv4 字面量。 |
| 留声相册互传 | 本地 Wi-Fi HTTP（`:8088`）、本机临时 WPA2-PSK 热点或 BLE 5.0 GATT | **仅限本地直连**（不经云端中转），必须在本机确认开启，已禁用远程 MCP 自动拉起。**当前 BLE GATT 传输未启用配对认证与加密**，详见 [`SECURITY.md`](./SECURITY.md)。 |
| 城市电台 | `de1` / `fi1` / `at1.api.radio-browser.info`（HTTPS）及用户选定 MP3 公开流 | 仅拉取 `codec=MP3` 公开目录并过滤私网/回环/IPv6/`.local`（含重定向复检）；开启「隐私安全 → 隐藏位置」时禁用按 IP 定位城市。 |
| 网易云音乐 | `music.163.com`、`interfacepc.music.163.com`、`*.126.net` 与可选 `lrclib.net`（HTTPS） | 仅在用户主动扫码登录或点击播放时直连网易云官方接口（纯 Wi-Fi 播放、不启用 BT，凭据存本机 NVS 且不经 MCP 暴露）；网易云缺同步歌词时回退 `lrclib.net`。 |
| 网络测速 | `speed.cloudflare.com`、`cachefly.cachefly.net`、`connectivitycheck.platform.hicloud.com`、`api.open-meteo.com`、`de1.api.radio-browser.info` | 仅在用户点击「开始测速」时执行；Cloudflare 预设支持下载与上传（≤512 KiB），CacheFly 预设仅执行下载。 |
| 工牌 / 谁是卧底 | **ESP-NOW**（Pocket ↔ Pocket 广播直连，6 Mbps）及复用本地 HTTP 门户（`:8088` / 临时热点） | **仅限本地直连**，无私有云端服务器。多台 Pocket 联机走 ESP-NOW（已关联 STA 时跟随当前信道，离线默认信道 6）；手机端编辑/桌面排序/浏览器进房仍走本地 HTTP + 二维码。 |

- **传感器与射频边界**：**信号雷达**通过构建期私有补丁（`tools/build_patches/patch_wifi_scan_tap.py`）采集框架扫描返回的真实 Wi-Fi 记录（SSID、BSSID、RSSI、信道与加密状态），并支持按需开启真实 BLE Observer 扫描（`ble_gap_disc`，60 ms / 100 ms 受控占空比，与传输服务复用 Core 0 上的 NimBLE 协议栈，并在 GATT 文件传输连接期间自动暂停）。因单天线硬件无法测量射频到达角（AoA），目标方位角采用 BSSID/MAC 确定性哈希，距离按对数路径损耗从 RSSI 估算并显式标注 `RSSI 估算`。频谱页仅绘制 Wi-Fi 1–13 信道（BLE 广播在 37/38/39 信道跳频且不提供单包信道元数据）。**环境监测**、**声波**与**调音**仅展示真实麦克风 DSP 数据，无输入时保持空闲/归零状态。
- **第三方免费接口条款**：上述公网 IP 定位、Open-Meteo、Flightradar24、`adsb.fi`、B 站及行情接口均由独立第三方运营，可能存在频率限制或非商业使用条款，详见 [`THIRD_PARTY_LICENSES.md`](./THIRD_PARTY_LICENSES.md)。
- **非投资建议**：股市行情、分时图及天气数据仅供信息展示参考，不构成任何投资、理财或专业建议。
- **仅供娱乐**：**每日灵签**（关帝百签、塔罗、占星问卜、答案之书、筊杯）与**小决定**基于预设文化文案与本地随机算法生成，仅供休闲娱乐与文化体验，不具备预测功能，亦不构成任何现实决策建议。

## 文档导航与资源链接

| 文档与资源 | 说明 |
| --- | --- |
| [英文文档](./README.md) | 完整英文项目介绍、交互说明与构建指南 |
| [可复用组件目录](./components/README_CN.md) | `mosaico_module_mgr`、`mosaico_module_camera` 与 `mp_vision_cam` 组件索引 |
| [更新记录](./CHANGELOG.md) | 完整版本演进历史 |
| [IDEA 平台介绍页](./website/README.md) | 发布至 `mosaico.ai` 的图文功能介绍页 |
| [IDEA 平台发布说明](./website/CHANGELOG.md) | 发布至 `mosaico.ai` 的版本发布说明 |
| [蓝牙传手机配套网页](./tools/pocket_ble_transfer.html) | 离线 Web Bluetooth 照片与录音导出工具 |
| [手机互传](./tools/pocket_link/README.md) | iPhone 与 Android 扫码收发照片和录音，支持从 iPhone 相册用快捷指令发送 |
| [开源许可证](./LICENSE)、[NOTICE](./NOTICE) 与 [第三方许可声明](./THIRD_PARTY_LICENSES.md) | Apache-2.0 源码协议、§4(d) 声明及完整第三方署名 |
| [安全策略](./SECURITY.md) 与 [贡献指南](./CONTRIBUTING.md) | 漏洞上报方式、蓝牙/互传威胁模型与贡献流程 |
| [ESP-Mosaico 官方平台](https://mosaico.ai) · [开发者指南](https://mosaico.ai/zh-hans/guide/develop) | 官方 IDEA 商店与开发发布指南 |

## 许可证与第三方声明

- 本项目源代码基于 **Apache License 2.0** 开源，完整条款见 [`LICENSE`](./LICENSE) 与 [`NOTICE`](./NOTICE)。
- 预烘焙字形位图数据（`main/generated/mp_fonts_data.h`、`main/generated/mp_fonts_data.c`）衍生自 Noto Sans CJK SC、Archivo Extended 与 Inter，`assets/fortune_pack.bin` 内嵌 Zodiac Fonts 与 Source Han Sans SC 字形，均遵循 **SIL Open Font License 1.1**（`OFL-1.1`）。
- 二进制资源包 `assets/vibe_icons.bin`、`assets/orbit_hello.bin`（AI 生成双语 TTS 问候音频）及 `tools/pocket_link/shortcuts/发到 Pocket.shortcut` 的来源与条款说明见 [`THIRD_PARTY_LICENSES.md`](./THIRD_PARTY_LICENSES.md)。
- 链接后的固件产物还依赖 **ESP-GSP** / `esp_audio_codec`（**Espressif Modified MIT**）、`esp_video` / `esp-sr` / `esp_new_jpeg`（**ESPRESSIF MIT**）、**FreeType**（**FTL / GPLv2**）、`littlefs`（BSD-3-Clause）、`joltwallet/littlefs`（MIT）、`dhara`（ISC）及 Bosch 传感器驱动（BSD-3-Clause）等外部组件。完整许可、NASA Blue Marble 声明（[`LICENSES/LicenseRef-NASA-Public-Domain.txt`](./LICENSES/LicenseRef-NASA-Public-Domain.txt)）及 [`device/OFL-NotoSansCJK.txt`](./device/OFL-NotoSansCJK.txt) 请参阅 [`THIRD_PARTY_LICENSES.md`](./THIRD_PARTY_LICENSES.md)。
