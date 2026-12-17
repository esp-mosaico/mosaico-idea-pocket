# 在 Pocket 添加一个 App

在仓库根目录工作。固件使用 ESP-IDF 原生 C 接口，应用随固件编译。需要 Python 3、CMake、Clang 和可用的 Mosaico Framework。首次在独立检出中运行时设置环境变量 MOSAICO_FRAMEWORK_ROOT 指向框架根目录。预览还需要 Pillow。

~~~sh
tools/pocket.py new-app tea --category tools --template control --zh 泡茶 --en Tea --mcp
tools/pocket.py test tea
tools/pocket.py design-check tea
~~~

新目录位于 main/apps/tools/tea。直接复制一个合规目录也可自动发现。命令只创建目录，默认示例是可计数、重置和保存的双语小工具。替换计数器业务和测试后再交付。通用导航、模拟器和小智目录无需额外维护。

## 选择入口

- category 取 core、desk、tools、games、focus、music。按内容分类放置，满页自动寻找空槽。
- template 取 tool、dashboard、control、list、immersive。参见[设计规则](DESIGN_SYSTEM.md)。
- 按需使用命令行选项 --service 和 --mcp。前者生成按前后台频率检查里程碑的服务，后者演示当前 App 的 status 动作。只保留产品真正需要的功能。
- app.json 的 slug 与目录名一致，以小写字母开头，只含小写字母、数字及下划线。ID 0–35 已发布，36–47 供扩展。脚手架自动分配空闲 ID，发布后稳定保留。每个名字、别名和 C 描述符只属于一个 App。冲突时只修改尚未发布的新 App。
- zh 和 en 是显示名，icon 使用 mp_icons.h 中去掉 MP_ICO_ 的小写名称。aliases 是可选的口语别名数组。actions 是前台动作数组。service 为 true 时必须提供 service.c 和对应 `mp_service_<slug>`。
- app.c 实现 `mp_app_<slug>` 描述符，以生成的 `MP_INFO_<大写 slug>` 初始化公共字段。view.c 绘制界面，app_private.h 定义私有模型和共用热区。目录内除 test.c 外的 .c 自动编进固件和模拟器。test.c 提供主机测试 main 函数。
- 新增或删除目录会触发 CMake 重配。配置阶段产物位于构建目录 pocket_apps 下。旧式单文件应用由 builtin.json 兼容接入，新应用无需编辑它。

## 生命周期

on_enter 恢复设置、校验初始 tab，on_input 按事件更改模型，on_tick 按实际 dt_ms 推进动画，on_render 仅负责绘制，on_exit 释放前台资源。state_size 不超过 64 KiB。所有应用共用同一块前台内存。不要在渲染循环做网络、文件 I/O 或反复分配。需要跨 App 恢复时成对实现 save_session / restore_session，只存值。需要定时、常驻和 MCP 时参阅[系统服务](SYSTEM_SERVICES.md)。

命名使用 mp_ 前缀或带 App 标识的符号。实现文件内的局部函数保持 static。代码注释使用英文。
