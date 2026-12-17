# 公共控件速查

包含 mp_ui.h、mp_theme.h。紧凑标题与标签另包含 mp_compact_ui.h。画面和输入共用同一份坐标。

~~~c
static const mp_box_t start = {32, 348, 416, MP_TOUCH_MIN};
mp_ui_action(fb, start, en ? "Start" : "开始", MP_ACTION_PRIMARY, pressed);
if (event->type == MP_INP_TAP && mp_box_hit(start, event->x, event->y)) {
    begin_session(ctx);
}
~~~

| 使用场景 | 接口与约定 |
| --- | --- |
| 标题、返回和右侧入口 | mp_ui_header，mp_ui_hit_back，mp_ui_hit_header_right |
| 标准底栏 | mp_ui_bottom_tabs，mp_ui_hit_bottom_tabs |
| 仪表和密集工具 | mp_compact_header，mp_compact_hit_back，mp_compact_hit_right，mp_compact_tabs，mp_compact_tab_at。支持 2–5 项，底栏仅接点击 |
| 带读数的紧凑标题 | `mp_compact_header_left(fb, title, right_x, ink)` 共用返回箭头和左对齐标题，`right_x` 是右侧读数的起点。返回值可用于安排紧随标题的单位或数量 |
| 主次操作 | mp_ui_action 支持 PRIMARY、SECONDARY、DANGER、DISABLED 和按下态。禁用时同时忽略输入 |
| 惯性滚动 | 按下时清零 `mp_scroll_t`，拖动时用 `mp_ui_scroll_drag` 记录位移和时间，松开后在 tick 用 `mp_ui_scroll_coast` 更新位置。再次按下或取消时停止 |
| 图标、开关与滑块 | mp_ui_icon_button、mp_icon_draw_medallion、mp_icon_draw_glyph、mp_ui_toggle、mp_ui_slider_24、mp_ui_vbar 及对应 value_at |
| 内容 | mp_ui_row、mp_ui_label、mp_ui_progress、mp_ui_trend。长标签按 UTF-8 字符省略，关键数值应先用 mp_font_measure 校验 |
| 窄字段 | `mp_ui_label_font(text, width)` 在 24px 和 18px 间选择。关键数值在 18px 仍放不下时须调整布局 |
| 单字缩放 | `mp_font_find_glyph` 精确查找内置字形，`mp_font_blit_glyph` 从字形左上角绘制，支持原始和压缩位图。普通文字使用 `mp_ui_label` 或 `mp_font_draw_*` 以支持系统字库回退 |
| 空态与恢复 | mp_ui_state 支持 LOADING、EMPTY、OFFLINE、CACHED、RETRY、DENIED。重试动作由调用者处理 |
| 系统反馈 | ctx->toast、mp_dialog_confirm、mp_notify_post、mp_ui_pause_sheet。弹窗和通知由系统负责展示与拦截输入 |

mp_box_t 是 x、y、w、h。矩形包含左上边界，不包含右下边界。mp_rect_t 是裁剪边界，两者不可混用。滚动时先保存并在完成后恢复画布 clip。
