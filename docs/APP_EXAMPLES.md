# 可运行的参考 App

| 想解决的问题 | 阅读入口 | 建议验证 |
| --- | --- | --- |
| 多页工具、闹钟和倒计时 | main/apps/core/clock 下的 app.json、app.c、view.c | 切换 4 个标签，操作秒表和计时，切后台 |
| 真实趋势和后台服务 | main/apps/desk/fans 下的 service.c、app.c、view.c，以及 mp_bfans | 断网缓存、多账户切换、后台采集 |
| 自定义旋钮与统一动作区 | main/apps/focus/focus 下的 app.c 与 view.c | 预设、拖动、暂停、完成提醒 |
| 无边框内容 | main/apps/desk/app_aquarium.c | 跟手、手势避让和临时菜单 |

运行 tools/pocket.py preview clock 或替换为 fans、focus、aquarium。图鉴代码在 sim/mp_gallery.h。正式固件只包含 App 实际使用的组件。

## 标准样板截图

| 时钟 | 粉丝牌 | 专注 |
| --- | --- | --- |
| ![时钟](screens/clock-zh.png) | ![粉丝牌](screens/fans-zh.png) | ![专注](screens/focus-zh.png) |
| ![Clock](screens/clock-en.png) | ![Fans](screens/fans-en.png) | ![Focus](screens/focus-en.png) |

这些首屏来自主机模拟器。截图时粉丝牌关闭联网，空数据不填充虚构粉丝数。点击[双语图鉴](screens/gallery.png)查看控件状态、各类布局和系统通知。

## 可选扩展 App（示例 ID 38）

[泡茶计时器](../examples/tea/) 展示怎样组合三档茶叶预设、暂停、到期通知、偏好恢复和小智查询。计时只在本次开机有效，重启保留上次启动时的预设。需要跨重启通知的应用改用[持久化提醒](SYSTEM_SERVICES.md)。

当前默认包含 36 个内置应用和 2 个组件应用（`cube` = 36、`supercar` = 37）。在只包含默认 38 个应用的副本里运行以下命令。它与脚手架演示使用相同的 `tea` 目录，两种示例任选其一。已有自定义应用时，先检查 ID 38 是否已分配。若已分配，给尚未发布的示例选择空闲 ID。

~~~sh
test ! -e main/apps/tools/tea && cp -R examples/tea main/apps/tools/
tools/pocket.py test tea
tools/pocket.py design-check tea
~~~

| 计时中 | 暂停 | 切到后台后到期 |
| --- | --- | --- |
| ![红茶计时](screens/running-zh.png) | ![Paused](screens/paused-en.png) | ![到期通知](screens/notice-zh.png) |

切换到计算器等到计时结束。点通知回到泡茶页，再切换到系统时钟确认“计时”仍能打开倒计时页。测试代码还覆盖时钟回绕、静默和关闭权限、重复到期、旧版语音上下文与损坏的偏好数据。
