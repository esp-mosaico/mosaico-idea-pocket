// SPDX-License-Identifier: Apache-2.0
/* Retain the same product diagnostics as the adapter in warning-level builds. */
#if defined(ESP_PLATFORM) && !defined(LOG_LOCAL_LEVEL)
#define LOG_LOCAL_LEVEL ESP_LOG_INFO
#endif
#include "mp_mcp_tools.h"
#include "mp_components.h"
#include "mp_audio.h"
#include "mp_bg.h"
#include "mp_dsp.h"
#include "mp_hw_bridge.h"
#include "mp_netease_net.h"
#include "mp_camera_vision.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_shell.h"
#ifdef ESP_PLATFORM
#include "mosaico_voice.h"
#endif
#include <stdatomic.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum {
    ARG_STRING = 0,
    ARG_INT,
    ARG_BOOL,
} arg_type_t;

typedef struct {
    const char *name;
    arg_type_t type;
    bool required;
    int32_t min_v;
    int32_t max_v;
    int32_t def_int;
    const char *def_str;
} arg_spec_t;

typedef struct {
    const char *name;
    const char *desc;
    const arg_spec_t *args;
    uint8_t arg_count;
} tool_spec_t;

static const arg_spec_t k_args_open[] = {
    {"app", ARG_STRING, true, 0, 0, 0, ""},
    {"tab", ARG_STRING, false, 0, 0, 0, ""},
};
static const arg_spec_t k_args_list[] = {
    {"app", ARG_STRING, false, 0, 0, 0, ""},
    {"offset", ARG_INT, false, 0, MP_APP_LIMIT, 0, NULL},
};
static const arg_spec_t k_args_action[] = {
    {"app", ARG_STRING, true, 0, 0, 0, ""},
    {"action", ARG_STRING, true, 0, 0, 0, ""},
    {"value", ARG_INT, false, 0, 604800, 0, NULL},
    {"extra", ARG_INT, false, 0, 999, 0, NULL},
    {"option", ARG_STRING, false, 0, 0, 0, ""},
    {"text", ARG_STRING, false, 0, 0, 0, ""},
    {"context_id", ARG_INT, false, 0, INT32_MAX, 0, NULL},
};

static const arg_spec_t k_args_stock[] = {
    {"code", ARG_STRING, false, 0, 0, 0, "current"},
};

static const arg_spec_t k_args_vision[] = {
    {"question", ARG_STRING, true, 0, 0, 0, ""},
};

static const arg_spec_t k_args_music[] = {
    {"query", ARG_STRING, false, 0, 0, 0, ""},
    {"action", ARG_STRING, false, 0, 0, 0, "play"},
};

static const tool_spec_t k_tools[MP_MCP_TOOL_COUNT] = {
    {"pocket.list_apps", "分页查应用。问当前角色名字或让机甲做动作，先传app=current获取robot、local和context_id。", k_args_list, 2},
    {"pocket.open_app", "按名称或ID打开应用，可指定tab。返回动作和context_id。", k_args_open, 2},
    {"pocket.go_home", "返回主屏并暂停游戏。", NULL, 0},
    {"pocket.get_status", "查询当前应用、可用操作、电量、传感器和后台任务。查鱼缸进度、查盆栽进度时调用，按progress回答数量、下一尾所需粒数或花名与收集进度。行情页返回屏幕报价。", NULL, 0},
    {"pocket.app_action", "执行应用动作。可直接radio/play|stop听电台、camera/capture拍照、light/light_on补光、"
        "focus/start_pomodoro专注、noise/play_noise白噪音、lucky/dice掷骰、ir/power遥控。"
        "星轨(Orbit)挥手、踢腿、转头等先list_apps(current)，传app=supercar、local中的动作和最新context_id。"
        "其他动作先list_apps。value为分钟、亮度、数量或BPM，extra为抽号上限，option为模式/音名/设备，"
        "text为歌名、问题或表达式。当前页动作需context_id。", k_args_action, 7},
    {"query_stock", "问股票、股价、行情、涨跌或指数时优先调用。没有点名或问这只时，code传current读取当前屏幕，"
        "不必打开应用。也可传A股六位代码、名称、拼音或指数名。按返回的标的、行情时间、价格和涨跌幅回答，"
        "缓存须说明，缺失勿猜。", k_args_stock, 1},
    {"self.camera.take_photo", "用户明确要求识图或看镜头时调用一次，传原问题，保留帧编号，不保存照片，不重试。", k_args_vision, 1},
    {"self.music.play_song", "明确点歌、放歌、听音乐、私人FM或控制本机网易云播放时立即调用（勿用云端search_music）。"
        "query填完整歌名或歌手歌名，action为play/fm/pause/resume/next/prev/stop/like/status。", k_args_music, 2},
};

static atomic_uint s_context = 1;
void mp_mcp_context_changed(void)
{
    atomic_fetch_add(&s_context, 1);
}

uint32_t mp_mcp_context_id(void)
{
    return atomic_load(&s_context) & INT32_MAX;
}

const char *mp_mcp_tool_name(mp_mcp_tool_id_t id)
{
    return ((unsigned)id < MP_MCP_TOOL_COUNT) ? k_tools[id].name : "";
}

const char *mp_mcp_tool_desc(mp_mcp_tool_id_t id)
{
    return ((unsigned)id < MP_MCP_TOOL_COUNT) ? k_tools[id].desc : "";
}

size_t mp_mcp_write_tool_entry(char *buf, size_t cap, mp_mcp_tool_id_t id)
{
    if (!buf || cap < 64u || (unsigned)id >= MP_MCP_TOOL_COUNT) return 0u;
    const tool_spec_t *t = &k_tools[id];
    int n = snprintf(buf, cap,
                     "{\"name\":\"%s\",\"description\":\"%s\",\"inputSchema\":{\"type\":\"object\",\"properties\":{",
                     t->name, t->desc);
    if (n < 0 || (size_t)n >= cap) return 0u;
    size_t len = (size_t)n;
    for (uint8_t i = 0; i < t->arg_count; ++i) {
        const arg_spec_t *a = &t->args[i];
        const char *ts = (a->type == ARG_INT) ? "integer" : ((a->type == ARG_BOOL) ? "boolean" : "string");
        char meta[104] = {0};
        if (a->type == ARG_INT) {
            snprintf(meta, sizeof(meta), ",\"default\":%ld,\"minimum\":%ld,\"maximum\":%ld",
                     (long)a->def_int, (long)a->min_v, (long)a->max_v);
        } else if (!a->required && a->type == ARG_STRING) {
            snprintf(meta, sizeof(meta), ",\"default\":\"%s\"", a->def_str ? a->def_str : "");
        } else if (!a->required) {
            snprintf(meta, sizeof(meta), ",\"default\":%s", a->def_int ? "true" : "false");
        }
        int w = snprintf(buf + len, cap - len, "%s\"%s\":{\"type\":\"%s\"%s}",
                         i ? "," : "", a->name, ts, meta);
        if (w < 0 || (size_t)w >= cap - len) return 0u;
        len += (size_t)w;
    }
    bool required = false;
    for (uint8_t i = 0; i < t->arg_count; ++i) {
        const arg_spec_t *a = &t->args[i];
        if (!a->required) continue;
        int w = snprintf(buf + len, cap - len, "%s\"%s\"", required ? "," : "},\"required\":[", a->name);
        if (w < 0 || (size_t)w >= cap - len) return 0u;
        len += (size_t)w;
        required = true;
    }
    int tail = snprintf(buf + len, cap - len, "%s", required ? "]}}" : "}}}");
    if (tail < 0 || len + (size_t)tail >= cap) return 0u;
    return len + (size_t)tail;
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline))
#endif
static size_t compute_catalog_bytes(void)
{
    char scratch[1152];
    size_t total = 2u; /* [ ] */
    for (unsigned i = 0; i < MP_MCP_TOOL_COUNT; ++i) {
        size_t u = mp_mcp_write_tool_entry(scratch, sizeof(scratch), (mp_mcp_tool_id_t)i);
        if (u == 0u) return 0u;
        total += u + (i ? 1u : 0u);
    }
    return total;
}

size_t mp_mcp_catalog_bytes(void)
{
    static size_t s_cached = 0u;
    if (s_cached == 0u) {
        s_cached = compute_catalog_bytes();
    }
    return s_cached;
}

static bool ci_eq(const char *a, const char *b)
{
    if (!a || !b) return false;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

static uint8_t resolve_tab_name(mp_app_id_t app, const char *tab)
{
    if (!tab || !tab[0]) return 0u;
    if (app == MP_APP_CAMERA) {
        if (ci_eq(tab, "sentry") || ci_eq(tab, "motion") || strstr(tab, "哨兵") || strstr(tab, "移动")) return 1u;
        if (ci_eq(tab, "color") || strstr(tab, "取色") || strstr(tab, "测色") || strstr(tab, "颜色")) return 2u;
        if (ci_eq(tab, "vision") || ci_eq(tab, "recognize") || strstr(tab, "识图") || strstr(tab, "识别")) return 3u;
    } else if (app == MP_APP_VAULT) {
        if (ci_eq(tab, "echo") || ci_eq(tab, "memos") || strstr(tab, "录音") || strstr(tab, "留声")) return 1u;
        if (ci_eq(tab, "share") || ci_eq(tab, "transfer") || ci_eq(tab, "wifi") || ci_eq(tab, "ble") ||
            strstr(tab, "传手机") || strstr(tab, "手机互传") || strstr(tab, "从手机接收") || strstr(tab, "传输") || strstr(tab, "蓝牙")) return 2u;
    } else if (app == MP_APP_STREAK) {
        int sym = mp_stock_symbol(tab);
        if (sym >= 0) return sym ? (uint8_t)(MP_STOCK_DETAIL_TAB + sym) : 0u;
        if (ci_eq(tab, "us") || strstr(tab, "美股")) return 2u;
        if (ci_eq(tab, "cn") || strstr(tab, "A股") || strstr(tab, "大盘")) return 1u;
    } else if (app == MP_APP_CLOCK) {
        if (ci_eq(tab, "stopwatch") || strstr(tab, "秒表")) return 1u;
        if (ci_eq(tab, "timer") || strstr(tab, "计时")) return 2u;
        if (ci_eq(tab, "world") || strstr(tab, "世界")) return 3u;
    } else if (app == MP_APP_LEVEL) {
        if (ci_eq(tab, "id") || ci_eq(tab, "mag_id") || ci_eq(tab, "recognize") || ci_eq(tab, "learn") ||
            strstr(tab, "磁印") || strstr(tab, "识别") || strstr(tab, "标定")) return 2u;
        if (ci_eq(tab, "mag") || ci_eq(tab, "probe") || ci_eq(tab, "6axis") || ci_eq(tab, "compass") ||
            strstr(tab, "指南") || strstr(tab, "磁") || strstr(tab, "探")) return 1u;
    } else if (app == MP_APP_METERS) {
        if (ci_eq(tab, "lux") || strstr(tab, "照度") || strstr(tab, "光")) return 1u;
    } else if (app == MP_APP_BREATHE) {
        if (ci_eq(tab, "meditate") || strstr(tab, "冥想") || strstr(tab, "钵")) return 1u;
    } else if (app == MP_APP_WORKOUT) {
        if (ci_eq(tab, "sets") || strstr(tab, "计组")) return 1u;
    } else if (app == MP_APP_LUCKY) {
        if (ci_eq(tab, "pick") || strstr(tab, "抽号")) return 1u;
    } else if (app == MP_APP_SCORE) {
        if (ci_eq(tab, "spectrum") || strstr(tab, "频谱") || strstr(tab, "信道")) return 1u;
        if (ci_eq(tab, "list") || strstr(tab, "档案")) return 2u;
    } else if (app == MP_APP_TUNER) {
        if (ci_eq(tab, "hold") || strstr(tab, "长音")) return 1u;
    } else if (app == MP_APP_CHORDS) {
        if (ci_eq(tab, "chord") || strstr(tab, "和弦")) return 1u;
    } else if (app == MP_APP_SCOPE) {
        if (ci_eq(tab, "range") || strstr(tab, "音域")) return 1u;
    } else if (app == MP_APP_EAR) {
        if (ci_eq(tab, "jiaobei") || strstr(tab, "筊") || strstr(tab, "圣杯")) return 1u;
        if (ci_eq(tab, "tarot") || strstr(tab, "塔罗")) return 2u;
        if (ci_eq(tab, "answer") || strstr(tab, "答案")) return 3u;
    } else if (app == MP_APP_STRATEGY) {
        if (ci_eq(tab, "pointwork") || strstr(tab, "道岔")) return 1u;
    } else if (app == MP_APP_REFLEX) {
        if (ci_eq(tab, "hop") || strstr(tab, "跳台")) return 1u;
    } else if (app == MP_APP_ARCADE) {
        if (ci_eq(tab, "blocks") || strstr(tab, "落块") || strstr(tab, "方块")) return 1u;
        if (ci_eq(tab, "bricks") || strstr(tab, "砖块")) return 2u;
        if (ci_eq(tab, "runner") || ci_eq(tab, "reaction") || strstr(tab, "跑酷") || strstr(tab, "反应")) return 3u;
    } else if (app == MP_APP_SETTINGS) {
        if (ci_eq(tab, "diag") || strstr(tab, "体检")) return 1u;
    }
    return 0u;
}

static void json_escape_str(const char *src, char *dst, size_t cap)
{
    if (!dst || cap == 0u) return;
    size_t w = 0u;
    if (src) {
        for (size_t i = 0; src[i] != '\0' && w + 2u < cap; ++i) {
            unsigned char c = (unsigned char)src[i];
            if (c == '"' || c == '\\') {
                dst[w++] = '\\';
                dst[w++] = (char)c;
            } else if (c < 0x20u) {
                dst[w++] = ' ';
            } else {
                dst[w++] = (char)c;
            }
        }
    }
    dst[w] = '\0';
}

static int parse_note_midi(const char *s, int def_midi)
{
    if (!s || !s[0]) return def_midi;
    static const int k_pc[7] = {9, 11, 0, 2, 4, 5, 7}; /* A B C D E F G */
    int ch = toupper((unsigned char)s[0]);
    if (ch < 'A' || ch > 'G') return def_midi;
    int pc = k_pc[ch - 'A'];
    int idx = 1;
    if (s[idx] == '#') { pc++; idx++; }
    else if (s[idx] == 'b' || s[idx] == 'B') { pc--; idx++; }
    int oct = (s[idx] >= '0' && s[idx] <= '7') ? (s[idx] - '0') : 4;
    int midi = (oct + 1) * 12 + pc;
    return mp_clampi(midi, 24, 96);
}

/* A single allowlist drives discovery and dispatch. Only explicit global
 * commands may cross application boundaries. Empty entries are launcher-only. */
typedef struct {
    const char *direct;
    const char *local;
    mp_mcp_tool_id_t route;
} actions_t;

static const actions_t actions[MP_APP_LIMIT] = {
    [MP_APP_FOCUS] = {"start_pomodoro,pause,resume,stop", NULL, MP_MCP_TOOL_FOCUS_CONTROL},
    [MP_APP_BREATHE] = {"start_breathe", NULL, MP_MCP_TOOL_FOCUS_CONTROL},
    [MP_APP_NOISE] = {"play_noise,pause_noise,resume_noise,stop_noise", NULL, MP_MCP_TOOL_FOCUS_CONTROL},
    [MP_APP_BEAT] = {"beat_start,beat_stop", NULL, MP_MCP_TOOL_MUSIC_CONTROL},
    [MP_APP_TUNER] = {"tuner_ref", NULL, MP_MCP_TOOL_MUSIC_CONTROL},
    [MP_APP_CHORDS] = {"chord_play,drone_start,drone_stop", NULL, MP_MCP_TOOL_MUSIC_CONTROL},
    [MP_APP_LUCKY] = {"dice,coin,yesno,pick", NULL, MP_MCP_TOOL_LUCKY_DRAW},
    [MP_APP_LIGHT] = {"light_on,light_off", NULL, MP_MCP_TOOL_LIGHT_CONTROL},
    [MP_APP_CAMERA] = {"capture,vision,pick_color,mode,flash_on,flash_off,sentry_status",
                       "tab,sens,scene", MP_MCP_TOOL_CAMERA_CONTROL},
    [MP_APP_VAULT] = {NULL, "share,next,prev,fullscreen,play,stop", MP_MCP_TOOL_CAMERA_CONTROL},
#include "mp_actions.inc"
    [MP_APP_REMOTE] = {.local = "tab,eval"},
    [MP_APP_LEVEL] = {.local = "tab,zero,calibrate,reset_zero,tare,geiger,scope,learn,clear,label,status"},
    [MP_APP_METERS] = {.local = "tab,reset_peak,slow,fast"},
    [MP_APP_CALENDAR] = {.local = "tab,today"},
    [MP_APP_ECHO] = {.local = "slot,play,stop"},
    [MP_APP_EAR] = {.local = "mode,draw,shake"},
    [MP_APP_STREAK] = {.local = "quote,status,refresh,select,view,tab,toggle_color"},
    [MP_APP_PLANT] = {.local = "water,lamp,sun,bloom"},
    [MP_APP_LIQUID] = {.local = "feed,growth,style,variant,theme,light,mode,puff,clock,dex,shake,splash,bubble"},
    [MP_APP_COPYCAT] = {.local = "level,drop,blast"},
};

static bool contains(const char *list, const char *word)
{
    if (!list || !word || !*word || strchr(word, ',')) return false;
    size_t n = strlen(word);
    for (const char *p = list; p; ) {
        if (!strncmp(p, word, n) && (p[n] == 0 || p[n] == ',')) return true;
        p = strchr(p, ',');
        if (p) ++p;
    }
    return false;
}

static void reject(mp_mcp_reply_t *r, const char *reason)
{
    r->ok = false;
    snprintf(r->json, sizeof(r->json), "{\"error\":\"%s\"}", reason);
}

static const mp_app_desc_t *foreground(const mp_ctx_t *ctx)
{
    const mp_shell_t *sh = ctx->owner;
    if (!sh || sh->notices.dialog || sh->bg.has_active_alert || sh->switcher_open || sh->cc_open || sh->system_covered || sh->editing) return NULL;
    if (sh->settings_open) return mp_app_get(MP_APP_SETTINGS);
    return sh->view == MP_SHELL_APP ? sh->active_desc : NULL;
}

/* The market formatter emits fixed labels, numbers and validated timestamps only. */
static void append_market(const mp_ctx_t *ctx, mp_mcp_reply_t *out)
{
    size_t n = strlen(out->json);
    if (!n || out->json[n - 1] != '}') return;
    size_t left = sizeof(out->json) - n + 1;
    char *field = out->json + n - 1;
    int h = snprintf(field, left, ",\"stock_tool\":\"query_stock\",\"screen\":\"");
    if (h < 0 || (size_t)h + 4 >= left) { reject(out, "overflow"); return; }
    (void)mp_markets_read(ctx->owner->app_arena, NULL, field + h, left - (size_t)h - 2);
    strcat(field, "\"}");
}

static void append_care(const mp_ctx_t *ctx, const mp_app_desc_t *d, mp_mcp_reply_t *out, bool usage)
{
    if (d && (d->id == MP_APP_LIQUID || d->id == MP_APP_PLANT)) {
        bool fish = d->id == MP_APP_LIQUID;
        char progress[100] = {0};
        size_t n = strlen(out->json);
        if (!n || out->json[n-1] != '}' || !d->on_mcp_cmd || !ctx->owner->app_arena) return;
        /* Trusted local summaries contain only fixed labels and counters. */
        if (!d->on_mcp_cmd(&ctx->owner->ctx,ctx->owner->app_arena,fish ? "growth" : "bloom",
                           0,NULL,progress,sizeof(progress))) return;
        size_t room = sizeof(out->json)-n+1;
        if (!usage) {
            int written = snprintf(out->json+n-1,room,",\"progress\":\"%s\"}",progress);
            if (written < 0 || (size_t)written >= room) reject(out,"overflow");
            return;
        }
        int written = snprintf(out->json+n-1,room,",\"progress\":\"%s\",\"usage\":\"%s\"}",
            progress,fish ? "feed value 1-8; style option Koi/Line/Deep/Paper/Reef/Moon/Prism; variant value 1-3" :
            "water 浇水; lamp 切换补光; bloom 花名和图鉴进度");
        if (written < 0 || (size_t)written >= room) reject(out,"overflow");
    }
}

/* The global tool list is session-scoped. Resolve the live character on
 * the UI owner instead of retaining an arena pointer across app switches. */
static void append_robot(mp_ctx_t *ctx, const mp_app_desc_t *d, mp_mcp_reply_t *out)
{
    if (!d || !ci_eq(d->slug, "supercar") || !d->on_mcp_cmd || d != foreground(ctx)) return;
    char robot[160];
    if (!d->on_mcp_cmd(ctx,ctx->owner->app_arena,"status",0,"",robot,sizeof(robot))) return;
    size_t n = strlen(out->json);
    if (!n || out->json[n-1] != '}' || n + strlen(robot) + 10 > sizeof(out->json)) return;
    snprintf(out->json+n-1,sizeof(out->json)-n+1,",\"robot\":%s}",robot);
}

static void describe(mp_ctx_t *ctx, const mp_app_desc_t *d, int tab, mp_mcp_reply_t *out)
{
    if (!d) { reject(out, "no_foreground_app"); return; }
    const actions_t *a = &actions[d->id];
    bool current = d == foreground(ctx);
    const char *key = tab >= 0 ? "opened" : "app";
    if (current && d->id == MP_APP_STREAK && d->session_tab) {
        int route = d->session_tab(ctx->owner->app_arena);
        tab = route >= MP_STOCK_DETAIL_TAB ? MP_STOCK_DETAIL_TAB : route;
    }
    out->context_id = current ? mp_mcp_context_id() : 0;
    const char *direct_str = (d->id == MP_ID_NETEASE)
        ? "play,fm,next,prev,pause,resume,stop,like,status,qr"
        : (d->id == MP_ID_RADIO)
        ? "play,stop,next,prev,category,status"
        : (a->direct ? a->direct : "");
    snprintf(out->json, sizeof(out->json),
        "{\"%s\":\"%s\",\"name\":\"%s\",\"tab\":%d,\"context_id\":%lu,"
        "\"direct\":\"%s\",\"local\":\"%s\"%s}",
        key, d->slug, d->name_zh, tab, (unsigned long)out->context_id,
        direct_str, current && a->local ? a->local : "",
        current && d->id == MP_APP_STREAK ?
            ",\"select\":\"0乐鑫,1上证,2深成,3创业板,4科创50,5标普500,6纳指,7道指\"" : "");
    if (current && d->id == MP_APP_STREAK) append_market(ctx, out);
    if (current) append_care(ctx,d,out,true);
    if (current) append_robot(ctx,d,out);
}

static void discover(mp_ctx_t *ctx, const mp_mcp_cmd_t *cmd, mp_mcp_reply_t *out)
{
    if (ci_eq(cmd->app, "ir")) {
        snprintf(out->json, sizeof(out->json),
            "{\"app\":\"ir\",\"option\":\"ac,tv,fan,projector\",\"direct\":\"power,temp_up,temp_down,vol_up,vol_down,mute\"}");
        return;
    }
    if (cmd->app[0]) {
        const mp_app_desc_t *d = foreground(ctx);
        if (!ci_eq(cmd->app, "current")) {
            mp_app_id_t id;
            uint8_t tab;
            if (!mp_app_resolve_alias(cmd->app, &id, &tab)) { reject(out, "unknown_app"); return; }
            d = mp_app_get(id);
        }
        describe(ctx, d, -1, out);
        return;
    }
    unsigned count = mp_layout_count(ctx->store, false);
    unsigned offset = (unsigned)cmd->arg_int;
    if (offset > count) { reject(out, "invalid_offset"); return; }
    unsigned end = offset + 6 < count ? offset + 6 : count;
    const mp_app_desc_t *d = foreground(ctx);
    size_t cap = sizeof(out->json);
    size_t pos = snprintf(out->json, cap,
        "{\"count\":%u,\"next\":%u,\"current\":\"%s\",\"modules\":{\"camera\":%s,\"interact\":%s,\"joystick\":%s},\"apps\":[",
        count, end == count ? 0 : end, d ? d->slug : "",
        ctx->sensors->camera_ready ? "true" : "false", ctx->sensors->interact_ready ? "true" : "false",
        ctx->sensors->joystick_ready ? "true" : "false");
    for (unsigned i = offset; i < end; ++i) {
        d = mp_app_get(mp_layout_nth(ctx->store, i, false));
        if (!d || pos >= cap) { reject(out, "invalid_layout"); return; }
        pos += snprintf(out->json + pos, cap - pos, "%s[\"%s\",\"%s\"]", i == offset ? "" : ",", d->slug, d->name_zh);
    }
    if (pos + 3 > cap) { reject(out, "overflow"); return; }
    memcpy(out->json + pos, "]}", 3);
}

static bool resolve_action(mp_ctx_t *ctx, mp_mcp_cmd_t *c, mp_mcp_reply_t *r)
{
    if (c->context_id && c->context_id != mp_mcp_context_id()) {
        reject(r, "stale_context");
        return false;
    }
    if (ci_eq(c->app, "ir")) {
        if (!contains("ac,tv,fan,projector", c->arg_str) ||
            !contains("power,temp_up,temp_down,vol_up,vol_down,mute", c->action) ||
            (contains("tv,projector", c->arg_str) && contains("temp_up,temp_down", c->action))) {
            reject(r, "invalid_ir"); return false;
        }
        snprintf(c->arg_str2, sizeof(c->arg_str2), "%s", c->action);
        c->tool = MP_MCP_TOOL_IR_REMOTE;
        return true;
    }
    const mp_app_desc_t *d = foreground(ctx);
    bool implicit = ci_eq(c->app, "current");
    if (!implicit) {
        d = NULL;
        for (int i = 0; i < MP_APP_LIMIT; ++i) {
            const mp_app_desc_t *p = mp_app_get(i);
            if (!p) continue;
            if (ci_eq(c->app, p->slug) || ci_eq(c->app, p->name_zh)) { d = p; break; }
        }
        if (!d) {
            mp_app_id_t aid;
            uint8_t atab;
            if (mp_app_resolve_alias(c->app, &aid, &atab)) d = mp_app_get(aid);
        }
    }
    if (!d) { reject(r, "unknown_app"); return false; }
    if (d->id == MP_ID_NETEASE) {
        if (ci_eq(c->action, "search") || ci_eq(c->action, "play_song") || ci_eq(c->action, "play_music")) {
            snprintf(c->action, sizeof(c->action), "play");
        } else if (ci_eq(c->action, "unpause") || ci_eq(c->action, "continue")) {
            snprintf(c->action, sizeof(c->action), "resume");
        }
        if (contains("status,play,fm,next,prev,pause,resume,toggle,stop,like,qr", c->action)) {
            c->tool = MP_MCP_TOOL_NETEASE_CONTROL;
            return true;
        }
    }
    if (d->id == MP_ID_RADIO &&
        contains("status,play,stop,next,prev,category", c->action)) {
        c->tool = MP_MCP_TOOL_RADIO_CONTROL;
        return true;
    }
    const actions_t *a = &actions[d->id];
    bool local = contains(a->local, c->action);
    if ((local || implicit || c->context_id) && (!c->context_id || d != foreground(ctx))) {
        reject(r, "stale_context"); return false;
    }
    if (local) {
        mp_shell_t *sh = ctx->owner;
        if (d->id == MP_APP_STREAK && contains("quote,status", c->action)) {
            if (c->arg_str2[0]) snprintf(c->arg_str, sizeof(c->arg_str), "%s", c->arg_str2);
            c->tool = MP_MCP_TOOL_QUERY_STOCK;
            return true;
        }
        if (!d->on_mcp_cmd || sh->app_paused || sh->bg.has_active_alert ||
            (ci_eq(c->action, "alarm_toggle") && (unsigned)c->arg_int > 1) ||
            (ci_eq(c->action, "slot") && (unsigned)c->arg_int >= MP_ECHO_SLOTS) ||
            (ci_eq(c->action, "tab") && (unsigned)c->arg_int > 3) ||
            !d->on_mcp_cmd(ctx, sh->app_arena, c->action, c->arg_int,
                           c->arg_str2[0] ? c->arg_str2 : c->arg_str, r->json, sizeof(r->json))) {
            reject(r, "action_unavailable");
        } else {
            sh->dirty = true;
            if (!r->json[0]) snprintf(r->json, sizeof(r->json), "{\"ok\":true}");
        }
        return false;
    }
    if (!contains(a->direct, c->action)) { reject(r, "unsupported_action"); return false; }
    c->tool = a->route;
    int v = c->arg_int;
    if (v < 0 || (c->tool == MP_MCP_TOOL_FOCUS_CONTROL && v > 90) ||
        (c->tool == MP_MCP_TOOL_LIGHT_CONTROL && ((v && v < 10) || v > 100 ||
            (c->arg_str[0] && !contains("white,warm,cool,red,sos,ambient", c->arg_str)))) ||
        (c->tool == MP_MCP_TOOL_LUCKY_DRAW && (v > 12 || (ci_eq(c->action,"dice") && v > 3) ||
            c->arg_int2 < 0 || c->arg_int2 == 1 || c->arg_int2 > 999)) ||
        (c->tool == MP_MCP_TOOL_MUSIC_CONTROL && v && (v < 20 || v > 300)) ||
        (ci_eq(c->action,"play_noise") && c->arg_str[0] && !contains("white,rain,pink,brown,ocean",c->arg_str)) ||
        (ci_eq(c->action,"mode") && !contains("preview,sentry,color,vision",c->arg_str)) ||
        (ci_eq(c->action,"share") && !contains("wifi,hotspot,ble",c->arg_str))) {
        reject(r, "invalid_argument"); return false;
    }
    if (ci_eq(c->action, "beat_start") && c->arg_str[0]) {
        if (!contains("sound,vibe", c->arg_str)) { reject(r, "invalid_argument"); return false; }
        snprintf(c->arg_str2, sizeof(c->arg_str2), "%s", c->arg_str);
    }
    if (c->tool == MP_MCP_TOOL_LUCKY_DRAW) snprintf(c->arg_str, sizeof(c->arg_str), "%s", c->action);
    if (c->tool == MP_MCP_TOOL_LIGHT_CONTROL) c->arg_bool = ci_eq(c->action,"light_on");
    if (contains("flash_on,flash_off", c->action)) {
        c->arg_bool = ci_eq(c->action,"flash_on");
        snprintf(c->action, sizeof(c->action), "flash");
    }
    return true;
}

static void mcp_release_voice_for_audio(const mp_mcp_reply_t *out)
{
    if (!out || !out->ok || strstr(out->json, "\"error\"") != NULL) return;
#ifdef ESP_PLATFORM
    /* End the hands-free voice session once XiaoZhi's confirmation TTS drains
     * instead of arming the 10s silent follow-up window that holds audio focus. */
    mosaico_voice_request_session_end();
#endif
}

void mp_mcp_execute_on_owner(mp_ctx_t *ctx, const mp_mcp_cmd_t *cmd, mp_mcp_reply_t *out)
{
    if (!ctx || !cmd || !out) return;
    memset(out, 0, sizeof(*out));
    out->ok = true;
    if (ctx->owner && (ctx->owner->notices.dialog || ctx->owner->notices.clear ||
                       ctx->owner->bg.has_active_alert) &&
        cmd->tool != MP_MCP_TOOL_LIST_APPS && cmd->tool != MP_MCP_TOOL_QUERY_STOCK) {
        reject(out, "modal_active");
        return;
    }
    mp_mcp_cmd_t action;
    if (cmd->tool == MP_MCP_TOOL_APP_ACTION) {
        action = *cmd;
        if (!resolve_action(ctx, &action, out)) return;
        cmd = &action;
    }
    if (cmd->context_id && cmd->context_id != mp_mcp_context_id()) {
        reject(out, "stale_context");
        return;
    }
    char esc1[96], esc2[96];
    json_escape_str(cmd->arg_str, esc1, sizeof(esc1));
    json_escape_str(cmd->arg_str2, esc2, sizeof(esc2));

    switch (cmd->tool) {
    case MP_MCP_TOOL_LIST_APPS:
        discover(ctx, cmd, out);
        break;
    case MP_MCP_TOOL_OPEN_APP: {
        mp_app_id_t app = MP_APP_NONE;
        uint8_t tab = 0;
        if (ci_eq(cmd->arg_str, "home") || strstr(cmd->arg_str, "主页") || strstr(cmd->arg_str, "主屏")) {
            if (ctx->force_home) ctx->force_home(ctx);
            else if (ctx->go_home) ctx->go_home(ctx);
            snprintf(out->json, sizeof(out->json), "{\"opened\":\"home\"}");
            break;
        }
        if (!mp_app_resolve_alias(cmd->arg_str, &app, &tab)) {
            out->ok = false;
            snprintf(out->json, sizeof(out->json), "{\"error\":\"unknown_app\",\"query\":\"%s\"}", esc1);
            break;
        }
        if (cmd->arg_str2[0] != '\0') tab = resolve_tab_name(app, cmd->arg_str2);
        else if (app == MP_APP_STREAK && mp_stock_symbol(cmd->arg_str) > 0)
            tab = resolve_tab_name(app, cmd->arg_str);
        const mp_app_desc_t *desc = mp_app_get(app);
        bool generic_market = app == MP_APP_STREAK &&
            (ci_eq(cmd->arg_str, desc->name_zh) || ci_eq(cmd->arg_str, desc->name_en) ||
             ci_eq(cmd->arg_str, "股票") || ci_eq(cmd->arg_str, "行情") || ci_eq(cmd->arg_str, "股市"));
        bool robot = ci_eq(desc->slug, "supercar") && (ci_eq(cmd->arg_str, "Orbit") ||
            ci_eq(cmd->arg_str, "星轨") || ci_eq(cmd->arg_str, "星轨机甲") || ci_eq(cmd->arg_str, "机甲"));
        if (ctx->owner && !cmd->arg_str2[0] && !tab && (ci_eq(cmd->arg_str, desc->slug) || generic_market || robot))
            mp_shell_resume_app(ctx->owner, app);
        else if (ctx->open_app) ctx->open_app(ctx, app, tab);
        if (robot && desc == foreground(ctx) && desc->on_mcp_cmd)
            desc->on_mcp_cmd(ctx, ctx->owner->app_arena, "transform", 0, "", out->json, sizeof(out->json));
        describe(ctx, desc, tab, out);
        break;
    }

    case MP_MCP_TOOL_GO_HOME:
        if (ctx->force_home) ctx->force_home(ctx);
        else if (ctx->go_home) ctx->go_home(ctx);
        snprintf(out->json, sizeof(out->json), "{\"home\":true}");
        break;

    case MP_MCP_TOOL_FOCUS_CONTROL: {
        int mins = mp_clampi(cmd->arg_int > 0 ? cmd->arg_int : 25, 1, 90);
        if (ci_eq(cmd->action, "start_pomodoro")) {
            mp_bg_pomo_start(ctx->bg, ctx->store, (uint8_t)mins);
            if (ctx->open_app) ctx->open_app(ctx, MP_APP_FOCUS, 0);
            snprintf(out->json, sizeof(out->json), "{\"pomodoro\":\"started\",\"minutes\":%d}", mins);
        } else if (ci_eq(cmd->action, "play_noise")) {
            mp_noise_kind_t k = MP_NOISE_RAIN;
            if (ci_eq(cmd->arg_str, "white")) k = MP_NOISE_WHITE;
            else if (ci_eq(cmd->arg_str, "pink")) k = MP_NOISE_PINK;
            else if (ci_eq(cmd->arg_str, "brown")) k = MP_NOISE_BROWN;
            else if (ci_eq(cmd->arg_str, "ocean")) k = MP_NOISE_OCEAN;
            ctx->store->noise_layer_a = (uint8_t)k;
            mp_bg_noise_start(ctx->bg, (uint8_t)mins);
            mp_audio_set_noise(ctx->audio, true, k, ctx->store->noise_mix_a,
                               (mp_noise_kind_t)ctx->store->noise_layer_b, ctx->store->noise_mix_b, 1.0f);
            if (ctx->open_app) ctx->open_app(ctx, MP_APP_NOISE, 0);
            snprintf(out->json, sizeof(out->json), "{\"noise\":\"playing\",\"minutes\":%d}", mins);
            mcp_release_voice_for_audio(out);
        } else if (ci_eq(cmd->action, "stop_noise")) {
            mp_bg_noise_stop(ctx->bg);
            mp_audio_set_noise(ctx->audio, false, MP_NOISE_RAIN, 0, MP_NOISE_PINK, 0, 0.0f);
            snprintf(out->json, sizeof(out->json), "{\"noise\":\"stopped\"}");
        } else if (ci_eq(cmd->action, "start_breathe")) {
            if (ctx->open_app) ctx->open_app(ctx, MP_APP_BREATHE, 0);
            snprintf(out->json, sizeof(out->json), "{\"breathe\":\"opened\",\"minutes\":%d}", mins);
        } else if (ci_eq(cmd->action, "pause") && ctx->bg->pomo_phase != MP_POMO_IDLE) {
            if (ctx->bg->pomo_running) mp_bg_pomo_toggle(ctx->bg);
            snprintf(out->json, sizeof(out->json), "{\"pomodoro\":\"paused\"}");
        } else if (ci_eq(cmd->action, "resume") && ctx->bg->pomo_phase != MP_POMO_IDLE) {
            if (!ctx->bg->pomo_running) mp_bg_pomo_toggle(ctx->bg);
            snprintf(out->json, sizeof(out->json), "{\"pomodoro\":\"running\"}");
        } else if (ci_eq(cmd->action, "stop")) {
            mp_bg_pomo_reset(ctx->bg);
            snprintf(out->json, sizeof(out->json), "{\"focus\":\"stopped\"}");
        } else if ((ci_eq(cmd->action, "pause_noise") && ctx->bg->noise_playing) ||
                   (ci_eq(cmd->action, "resume_noise") && ctx->bg->noise_paused)) {
            mp_bg_noise_toggle(ctx->bg);
            snprintf(out->json, sizeof(out->json), "{\"noise_playing\":%s}", ctx->bg->noise_playing ? "true" : "false");
            if (ctx->bg->noise_playing) mcp_release_voice_for_audio(out);
        } else reject(out, "unsupported_action");
        break;
    }

    case MP_MCP_TOOL_MUSIC_CONTROL: {
        if (!contains("beat_start,beat_stop,tuner_ref,drone_start,drone_stop,chord_play",cmd->action)) {
            reject(out, "unsupported_action"); break;
        }
        int bpm = (cmd->arg_int >= 20 && cmd->arg_int <= 300) ? cmd->arg_int : ctx->store->octave_beat_bpm;
        if (ci_eq(cmd->action, "beat_start")) {
            ctx->store->octave_beat_bpm = (uint16_t)bpm;
            if (ctx->open_app) ctx->open_app(ctx, MP_APP_BEAT, 0);
            if (ctx->dispatch_app_mcp) ctx->dispatch_app_mcp(ctx, "beat_start", bpm, cmd->arg_str2);
            snprintf(out->json, sizeof(out->json), "{\"beat\":\"started\",\"bpm\":%d,\"mode\":\"%s\"}",
                     bpm, esc2[0] ? esc2 : "sound");
        } else if (ci_eq(cmd->action, "beat_stop")) {
            if (ctx->dispatch_app_mcp) ctx->dispatch_app_mcp(ctx, "beat_stop", 0, "");
            snprintf(out->json, sizeof(out->json), "{\"beat\":\"stopped\"}");
        } else if (ci_eq(cmd->action, "tuner_ref")) {
            int midi = parse_note_midi(cmd->arg_str, 69);
            float hz = mp_dsp_midi_to_hz((float)midi, ctx->store->octave_a4_hz);
            if (ctx->open_app) ctx->open_app(ctx, MP_APP_TUNER, 0);
            mp_audio_note(ctx->audio, MP_WAVE_SINE, hz, 0.0f, 1200, 0.45f);
            snprintf(out->json, sizeof(out->json), "{\"tuner\":\"ref_tone\",\"note\":\"%s\",\"hz\":%d}",
                     esc1[0] ? esc1 : "A4", (int)(hz + 0.5f));
        } else if (ci_eq(cmd->action, "drone_start")) {
            int midi = parse_note_midi(cmd->arg_str, 48);
            float hz = mp_dsp_midi_to_hz((float)midi, ctx->store->octave_a4_hz);
            if (ctx->open_app) ctx->open_app(ctx, MP_APP_CHORDS, 0);
            mp_audio_set_drone(ctx->audio, true, hz, MP_DRONE_TANPURA);
            snprintf(out->json, sizeof(out->json), "{\"drone\":\"started\",\"hz\":%d}", (int)(hz + 0.5f));
        } else if (ci_eq(cmd->action, "drone_stop")) {
            mp_audio_set_drone(ctx->audio, false, 130.81f, MP_DRONE_TANPURA);
            snprintf(out->json, sizeof(out->json), "{\"drone\":\"stopped\"}");
        } else {
            int root = parse_note_midi(cmd->arg_str, 60);
            if (ctx->open_app) ctx->open_app(ctx, MP_APP_CHORDS, 1);
            mp_audio_note(ctx->audio, MP_WAVE_PLUCK, mp_dsp_midi_to_hz((float)root, ctx->store->octave_a4_hz), 0.0f, 900, 0.45f);
            mp_audio_note(ctx->audio, MP_WAVE_PLUCK, mp_dsp_midi_to_hz((float)(root + 4), ctx->store->octave_a4_hz), 0.0f, 900, 0.40f);
            mp_audio_note(ctx->audio, MP_WAVE_PLUCK, mp_dsp_midi_to_hz((float)(root + 7), ctx->store->octave_a4_hz), 0.0f, 900, 0.40f);
            snprintf(out->json, sizeof(out->json), "{\"chord\":\"played\",\"root\":\"%s\"}", esc1[0] ? esc1 : "C4");
        }
        break;
    }

    case MP_MCP_TOOL_LIGHT_CONTROL: {
        if (cmd->arg_bool) {
            uint8_t tab = 0u;
            if (ci_eq(cmd->arg_str, "sos")) tab = 1u;
            else if (ci_eq(cmd->arg_str, "ambient")) tab = 2u;
            int bri = (cmd->arg_int >= 10 && cmd->arg_int <= 100) ? cmd->arg_int : 90;
            if (ctx->open_app) ctx->open_app(ctx, MP_APP_LIGHT, tab);
            if (ctx->dispatch_app_mcp) ctx->dispatch_app_mcp(ctx, "light_set", bri, cmd->arg_str);
            if (ctx->set_interact_leds) {
                uint32_t c = ci_eq(cmd->arg_str, "red") ? 0xFF2000u :
                             (ci_eq(cmd->arg_str, "cool") ? 0xDDEEFFu :
                              (ci_eq(cmd->arg_str, "white") ? 0xFFFFFFu : 0xFFE4B5u));
                uint32_t leds[6] = {c, c, c, c, c, c};
                ctx->set_interact_leds(ctx, leds);
            }
            snprintf(out->json, sizeof(out->json), "{\"light\":\"on\",\"mode\":\"%s\",\"brightness\":%d}",
                     esc1[0] ? esc1 : "warm", bri);
        } else {
            /* Light releases its own hardware on exit. Never dismiss another app. */
            if (foreground(ctx) == mp_app_get(MP_APP_LIGHT)) {
                if (ctx->force_home) ctx->force_home(ctx);
                else if (ctx->go_home) ctx->go_home(ctx);
            }
            snprintf(out->json, sizeof(out->json), "{\"light\":\"off\"}");
        }
        break;
    }

    case MP_MCP_TOOL_LUCKY_DRAW: {
        static uint32_t s_lucky_seq = 1u;
        uint32_t seed = (ctx->now_ms ^ (s_lucky_seq++ * 2654435761u)) * 1664525u + 1013904223u;
        int cnt = mp_clampi(cmd->arg_int > 0 ? cmd->arg_int : 1, 1, 12);
        int mx = mp_clampi(cmd->arg_int2 > 1 ? cmd->arg_int2 : 6, 2, 999);
        if (ctx->open_app) ctx->open_app(ctx, MP_APP_LUCKY, ci_eq(cmd->arg_str, "pick") ? 1u : 0u);
        if (ci_eq(cmd->arg_str, "coin")) {
            bool heads = ((seed >> 24) & 1u) == 0u;
            snprintf(out->json, sizeof(out->json), "{\"mode\":\"coin\",\"result\":\"%s\"}",
                     heads ? "正面" : "反面");
        } else if (ci_eq(cmd->arg_str, "yesno")) {
            snprintf(out->json, sizeof(out->json), "{\"mode\":\"yesno\",\"result\":\"%s\"}",
                     ((seed >> 24) & 1u) ? "可以" : "再想想");
        } else {
            if (ci_eq(cmd->arg_str, "dice")) { cnt = mp_clampi(cnt, 1, 3); mx = 6; }
            char nums[128] = {0};
            size_t p = 0;
            for (int i = 0; i < cnt && p + 8u < sizeof(nums); ++i) {
                seed = seed * 1664525u + 1013904223u;
                int v = 1 + (int)((seed >> 16) % (uint32_t)mx);
                int w = snprintf(nums + p, sizeof(nums) - p, "%s%d", i ? "," : "", v);
                if (w > 0) p += (size_t)w;
            }
            snprintf(out->json, sizeof(out->json), "{\"mode\":\"%s\",\"values\":[%s]}",
                     esc1[0] ? esc1 : "dice", nums);
        }
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
        break;
    }

    case MP_MCP_TOOL_CAMERA_CONTROL: {
        if (ci_eq(cmd->action, "share") || ci_eq(cmd->action, "transfer")) {
            /* Never start HTTP/AP/BLE transfer radios or disclose LAN IPs via remote MCP.
             * Open the Vault transfer screen so the user starts sharing explicitly on-device. */
            if (ctx->open_app) ctx->open_app(ctx, MP_APP_VAULT, 2u);
            mp_hw_transfer_wifi_stop();
            mp_hw_transfer_ble_stop();
            mp_transfer_status_t ts;
            mp_hw_transfer_get_status(&ts);
            snprintf(out->json, sizeof(out->json),
                     "{\"share_opened\":true,\"confirm_on_device\":true,\"photos\":%u,\"echos\":%u}",
                     (unsigned)ts.photo_count, (unsigned)ts.echo_count);
            break;
        }
        if (!ctx->sensors || !ctx->sensors->camera_ready) {
            out->ok = false;
            snprintf(out->json, sizeof(out->json),
                     "{\"error\":\"camera_not_connected\",\"hint\":\"请将摄像头模块插入机身左侧插槽\"}");
            break;
        }
        uint8_t tab = resolve_tab_name(MP_APP_CAMERA, cmd->arg_str);
        if (ci_eq(cmd->action, "flash")) {
            if (ctx->camera_set_flash) ctx->camera_set_flash(ctx, cmd->arg_bool);
            if (ctx->dispatch_app_mcp) ctx->dispatch_app_mcp(ctx, "flash", cmd->arg_bool ? 1 : 0, "");
            snprintf(out->json, sizeof(out->json), "{\"flash\":%s}", cmd->arg_bool ? "true" : "false");
        } else if (ci_eq(cmd->action, "prepare_cam")) {
            if ((ci_eq(cmd->app, "current") && !cmd->context_id) ||
                (cmd->context_id && foreground(ctx) != mp_app_get(MP_APP_CAMERA))) {
                reject(out, "stale_context");
                break;
            }
            if (ctx->open_app) ctx->open_app(ctx, MP_APP_CAMERA, tab);
            out->context_id = mp_mcp_context_id();
            snprintf(out->json, sizeof(out->json), "{\"ready\":true,\"tab\":%u}", (unsigned)tab);
        } else if (ci_eq(cmd->action, "notify_capture")) {
            mp_audio_sfx(ctx->audio, MP_SFX_SHUTTER);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            if (ctx->toast) {
                char msg[48];
                snprintf(msg, sizeof(msg), ctx->lang_en ? "Captured #%02d" : "小智已拍照 #%02d",
                         mp_hw_photo_count());
                ctx->toast(ctx, msg);
            }
            snprintf(out->json, sizeof(out->json), "{\"notified\":true}");
        } else if (ci_eq(cmd->action, "sentry_status")) {
            snprintf(out->json, sizeof(out->json), "{\"sentry_events\":%lu,\"camera_ready\":true}",
                     (unsigned long)ctx->store->sentry_events_total);
        } else if (ci_eq(cmd->action, "capture") || ci_eq(cmd->action, "take_photo")) {
            if (ctx->open_app) ctx->open_app(ctx, MP_APP_CAMERA, 0);
            const uint16_t *fb = NULL; int w = 0, h = 0; uint32_t seq = 0;
            char fname[32] = "";
            bool grabbed = (ctx->camera_grab_frame && ctx->camera_grab_frame(ctx, &fb, &w, &h, &seq) &&
                            fb && w > 0 && h > 0 && !mp_hw_camera_is_uniform(fb, w, h));
            bool saved = grabbed && mp_hw_camera_save_ex(ctx, fb, w, h,
                                                         ctx->sensors->camera_front_facing, false,
                                                         fname, sizeof(fname));
            if (saved) {
                mp_audio_sfx(ctx->audio, MP_SFX_SHUTTER);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            }
            out->ok = saved;
            snprintf(out->json, sizeof(out->json), "{\"captured\":%s,\"file\":\"%s\",\"count\":%d}",
                     saved ? "true" : "false", fname, mp_hw_photo_count());
        } else if (ci_eq(cmd->action, "pick_color")) {
            if (ctx->open_app) ctx->open_app(ctx, MP_APP_CAMERA, 2);
            const uint16_t *fb = NULL; int w = 0, h = 0; uint32_t seq = 0;
            uint32_t rgb = MP_RGB_ORANGE;
            bool ok_px = (ctx->camera_grab_frame && ctx->camera_grab_frame(ctx, &fb, &w, &h, &seq) &&
                          fb && w > 0 && h > 0 && !mp_hw_camera_is_uniform(fb, w, h));
            if (ok_px) {
                rgb = mp_rgb888_from_565(fb[(h / 2) * w + (w / 2)]);
            }
            snprintf(out->json, sizeof(out->json), "{\"hex\":\"#%06lX\",\"r\":%u,\"g\":%u,\"b\":%u}",
                     (unsigned long)rgb,
                     (unsigned)((rgb >> 16u) & 0xFFu),
                     (unsigned)((rgb >> 8u) & 0xFFu),
                     (unsigned)(rgb & 0xFFu));
        } else if (ci_eq(cmd->action, "vision") || ci_eq(cmd->action, "explain") || ci_eq(cmd->action, "recognize")) {
            if (ctx->open_app) ctx->open_app(ctx, MP_APP_CAMERA, 3);
            /* Internal UI commands only open live vision. A cloud request
             * requires the transport callback's scoped capabilities. */
            snprintf(out->json, sizeof(out->json), "{\"vision\":\"preview\",\"source\":\"local\"}");
        } else {
            if (ctx->open_app) ctx->open_app(ctx, MP_APP_CAMERA, tab);
            snprintf(out->json, sizeof(out->json), "{\"camera_opened\":true,\"tab\":%u}", (unsigned)tab);
        }
        break;
    }

    case MP_MCP_TOOL_IR_REMOTE: {
        if (!ctx->sensors || !ctx->sensors->interact_ready) {
            out->ok = false;
            snprintf(out->json, sizeof(out->json),
                     "{\"error\":\"interact_not_connected\",\"hint\":\"请将交互模块插入机身右侧插槽\"}");
            break;
        }
        /* Match NEC address/command table for IR remote MCP action */
        uint16_t addr = 0x00FFu, code = 0x01u;
        if (ci_eq(cmd->arg_str, "tv")) {
            addr = 0x20DFu; code = 0x10u;
            if (ci_eq(cmd->arg_str2, "vol_up")) code = 0x13u;
            else if (ci_eq(cmd->arg_str2, "vol_down")) code = 0x16u;
            else if (ci_eq(cmd->arg_str2, "mute")) code = 0x11u;
        } else if (ci_eq(cmd->arg_str, "fan")) {
            addr = 0x807Fu; code = 0x20u;
            if (ci_eq(cmd->arg_str2, "vol_up") || ci_eq(cmd->arg_str2, "temp_up")) code = 0x23u;
            else if (ci_eq(cmd->arg_str2, "vol_down") || ci_eq(cmd->arg_str2, "temp_down")) code = 0x26u;
            else if (ci_eq(cmd->arg_str2, "mute")) code = 0x24u;
        } else if (ci_eq(cmd->arg_str, "projector")) {
            addr = 0x4CB3u; code = 0x30u;
            if (ci_eq(cmd->arg_str2, "vol_up")) code = 0x33u;
            else if (ci_eq(cmd->arg_str2, "vol_down")) code = 0x36u;
            else if (ci_eq(cmd->arg_str2, "mute")) code = 0x38u;
        } else {
            if (ci_eq(cmd->arg_str2, "temp_up") || ci_eq(cmd->arg_str2, "vol_up")) code = 0x04u;
            else if (ci_eq(cmd->arg_str2, "temp_down") || ci_eq(cmd->arg_str2, "vol_down")) code = 0x07u;
            else if (ci_eq(cmd->arg_str2, "mute")) code = 0x08u;
        }
        if (ctx->send_ir_nec) ctx->send_ir_nec(ctx, addr, code);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        snprintf(out->json, sizeof(out->json), "{\"ir_sent\":true,\"device\":\"%s\",\"command\":\"%s\"}",
                 esc1, esc2);
        break;
    }

    case MP_MCP_TOOL_PLAY_MUSIC:
    case MP_MCP_TOOL_NETEASE_CONTROL: {
        const mp_app_desc_t *nd = mp_app_get(MP_ID_NETEASE);
        if (!nd || !nd->on_mcp_cmd) { reject(out, "action_unavailable"); break; }
        bool online = ctx->sensors && ctx->sensors->wifi_online;
        mp_netease_net_init(ctx->audio);
        mp_netease_net_set_online(online);
        const char *act = cmd->action[0] ? cmd->action : "play";
        if (ci_eq(act, "search") || ci_eq(act, "play_song") || ci_eq(act, "play_music")) act = "play";
        else if (ci_eq(act, "unpause") || ci_eq(act, "continue")) act = "resume";
        const char *q = cmd->arg_str2[0] ? cmd->arg_str2 : cmd->arg_str;
        bool open_ui = ci_eq(act, "play") || ci_eq(act, "fm") || ci_eq(act, "qr");
        if (open_ui && foreground(ctx) != nd) {
            if (ctx->owner) mp_shell_resume_app(ctx->owner, MP_ID_NETEASE);
            else if (ctx->open_app) ctx->open_app(ctx, MP_ID_NETEASE, 0u);
        }
        void *nstate = (ctx->owner && ctx->owner->view == MP_SHELL_APP && ctx->owner->active_desc == nd)
            ? ctx->owner->app_arena : NULL;
        if (!nd->on_mcp_cmd(ctx, nstate, act, cmd->arg_int, q, out->json, sizeof(out->json))) {
            reject(out, "action_unavailable");
        } else {
            if (ctx->owner) ctx->owner->dirty = true;
            if (contains("play,fm,resume,next,prev", act)) {
                mcp_release_voice_for_audio(out);
            }
        }
        break;
    }

    case MP_MCP_TOOL_RADIO_CONTROL: {
        const mp_app_desc_t *rd = mp_app_get(MP_ID_RADIO);
        if (!rd || !rd->on_mcp_cmd) { reject(out, "action_unavailable"); break; }
        bool open_ui = ci_eq(cmd->action, "play") || ci_eq(cmd->action, "category");
        if (open_ui && foreground(ctx) != rd) {
            if (ctx->owner) mp_shell_resume_app(ctx->owner, MP_ID_RADIO);
            else if (ctx->open_app) ctx->open_app(ctx, MP_ID_RADIO, 0u);
        }
        void *rstate = (ctx->owner && ctx->owner->view == MP_SHELL_APP && ctx->owner->active_desc == rd)
            ? ctx->owner->app_arena : NULL;
        const char *q = cmd->arg_str2[0] ? cmd->arg_str2 : cmd->arg_str;
        if (!rd->on_mcp_cmd(ctx, rstate, cmd->action, cmd->arg_int, q, out->json, sizeof(out->json))) {
            reject(out, "action_unavailable");
        } else {
            if (ctx->owner) ctx->owner->dirty = true;
            if (contains("play,next,prev", cmd->action)) {
                mcp_release_voice_for_audio(out);
            }
        }
        break;
    }

    case MP_MCP_TOOL_QUERY_STOCK: {
        const mp_app_desc_t *d = foreground(ctx);
        void *state = d && d->id == MP_APP_STREAK ? ctx->owner->app_arena : NULL;
        out->stock = mp_markets_read(state, cmd->arg_str, out->json, sizeof(out->json));
        break;
    }
    case MP_MCP_TOOL_GET_STATUS: {
        const mp_app_desc_t *d = foreground(ctx);
        const actions_t *a = d ? &actions[d->id] : NULL;
        const mp_sensors_t *s = ctx->sensors;
        int db = ctx->dsp ? (int)(ctx->dsp->db_fast + 0.5f) : 35;
        mp_transfer_status_t ts;
        mp_hw_transfer_get_status(&ts);
        snprintf(out->json, sizeof(out->json),
                 "{\"battery_pct\":%u,\"charging\":%s,\"db_a\":%d,\"pitch\":%d,\"roll\":%d,"
                 "\"heading\":%d,\"lux\":%u,\"pir\":%s,\"camera\":%s,\"interact\":%s,"
                 "\"timer_running\":%s,\"pomo_running\":%s,\"photos\":%u,\"echos\":%u,\"nand\":%s,"
                 "\"app\":\"%s\",\"context_id\":%lu,\"timer_paused\":%s,\"timer_ms\":%lu,"
                 "\"focus_ms\":%lu,\"stopwatch_ms\":%lu,\"sw_running\":%s,\"noise\":\"%s\",\"direct\":\"%s\",\"local\":\"%s\"}",
                 s ? (unsigned)s->battery_pct : 85u,
                 (s && s->charging) ? "true" : "false",
                 db,
                 s ? (int)s->pitch_deg : 0,
                 s ? (int)s->roll_deg : 0,
                 s ? (int)s->mag_heading_deg : 0,
                 s ? (unsigned)s->interact_lux : 0u,
                 (s && s->interact_pir_present) ? "true" : "false",
                 (s && s->camera_ready) ? "true" : "false",
                 (s && s->interact_ready) ? "true" : "false",
                 (ctx->bg && ctx->bg->timer_running) ? "true" : "false",
                 (ctx->bg && ctx->bg->pomo_running) ? "true" : "false",
                 (unsigned)ts.photo_count,
                 (unsigned)ts.echo_count,
                 ts.nand_mounted ? "true" : "false", d ? d->slug : "",
                 (unsigned long)mp_mcp_context_id(),
                 (ctx->bg && ctx->bg->timer_paused) ? "true" : "false",
                 (unsigned long)((ctx->bg && (ctx->bg->timer_running || ctx->bg->timer_paused)) ? ctx->bg->timer_rem_ms : 0),
                 (unsigned long)(ctx->bg ? ctx->bg->pomo_rem_ms : 0),
                 (unsigned long)(ctx->bg ? ctx->bg->sw_elapsed_ms : 0),
                 (ctx->bg && ctx->bg->sw_running) ? "true" : "false",
                 !ctx->bg ? "off" : ctx->bg->noise_playing ? "playing" : ctx->bg->noise_paused ? "paused" : "off",
                 a && a->direct ? a->direct : "", a && a->local ? a->local : "");
        if (d && d->id == MP_APP_STREAK) append_market(ctx, out);
        append_robot(ctx,d,out);
        append_care(ctx,d,out,false);
        break;
    }

    default:
        out->ok = false;
        snprintf(out->json, sizeof(out->json), "{\"error\":\"unsupported\"}");
        break;
    }
}

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mcp_engine.h"
#include "esp_mcp_property.h"
#include "esp_mcp_tool.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mosaico_board_product.h"

typedef struct {
    bool in_use;
    bool claimed;
    bool done;
    bool abandoned;
    uint32_t ticket;
    mp_mcp_cmd_t cmd;
    mp_mcp_reply_t reply;
} mcp_slot_t;

static portMUX_TYPE s_mcp_lock = portMUX_INITIALIZER_UNLOCKED;
static mcp_slot_t *s_slots = NULL;
static uint32_t s_next_ticket = 1u;

static mcp_slot_t *ensure_mcp_slots(void)
{
    mcp_slot_t *slots = s_slots;
    if (slots) return slots;
    mcp_slot_t *mem = (mcp_slot_t *)heap_caps_calloc(
        MP_MCP_CMD_QUEUE_CAP, sizeof(mcp_slot_t),
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!mem) mem = (mcp_slot_t *)calloc(MP_MCP_CMD_QUEUE_CAP, sizeof(mcp_slot_t));
    if (!mem) return NULL;
    portENTER_CRITICAL(&s_mcp_lock);
    if (!s_slots) {
        s_slots = mem;
        mem = NULL;
    }
    slots = s_slots;
    portEXIT_CRITICAL(&s_mcp_lock);
    if (mem) free(mem);
    return slots;
}

bool mp_mcp_poll_pending(mp_mcp_cmd_t *out_cmd, uint32_t *out_ticket)
{
    if (!out_cmd || !out_ticket) return false;
    mcp_slot_t *slots = s_slots;
    if (!slots) return false;
    bool found = false;
    portENTER_CRITICAL(&s_mcp_lock);
    for (unsigned i = 0; i < MP_MCP_CMD_QUEUE_CAP; ++i) {
        if (slots[i].in_use && !slots[i].claimed && !slots[i].done) {
            slots[i].claimed = true;
            *out_cmd = slots[i].cmd;
            *out_ticket = slots[i].ticket;
            found = true;
            break;
        }
    }
    portEXIT_CRITICAL(&s_mcp_lock);
    return found;
}

void mp_mcp_complete_pending(uint32_t ticket, const mp_mcp_reply_t *reply)
{
    if (!reply) return;
    mcp_slot_t *slots = s_slots;
    if (!slots) return;
    portENTER_CRITICAL(&s_mcp_lock);
    for (unsigned i = 0; i < MP_MCP_CMD_QUEUE_CAP; ++i) {
        if (slots[i].in_use && slots[i].ticket == ticket) {
            if (slots[i].abandoned) {
                slots[i].in_use = false;
                slots[i].claimed = false;
                slots[i].abandoned = false;
            } else {
                slots[i].reply = *reply;
                slots[i].done = true;
            }
            break;
        }
    }
    portEXIT_CRITICAL(&s_mcp_lock);
}

static esp_err_t dispatch_sync(const mp_mcp_cmd_t *cmd, esp_mcp_tool_result_t *result)
{
    mcp_slot_t *slots = ensure_mcp_slots();
    if (!slots) {
        (void)esp_mcp_tool_result_add_text(result, "{\"error\":\"no_mem\"}");
        return esp_mcp_tool_result_set_is_error(result, true);
    }
    uint32_t ticket = 0;
    int idx = -1;
    portENTER_CRITICAL(&s_mcp_lock);
    for (unsigned i = 0; i < MP_MCP_CMD_QUEUE_CAP; ++i) {
        if (!slots[i].in_use) {
            idx = (int)i;
            ticket = s_next_ticket++;
            if (s_next_ticket == 0u) s_next_ticket = 1u;
            slots[i].in_use = true;
            slots[i].claimed = false;
            slots[i].done = false;
            slots[i].abandoned = false;
            slots[i].ticket = ticket;
            slots[i].cmd = *cmd;
            break;
        }
    }
    portEXIT_CRITICAL(&s_mcp_lock);
    if (idx < 0) {
        (void)esp_mcp_tool_result_add_text(result, "{\"error\":\"queue_full\"}");
        return esp_mcp_tool_result_set_is_error(result, true);
    }

    mosaico_product_event_t ev;
    mosaico_product_event_init(&ev, MOSAICO_PRODUCT_EVENT_CUSTOM_BASE + 1u, 0u);
    (void)mosaico_board_post_product_event(&ev);

    int64_t deadline = esp_timer_get_time() + 1200000LL;
    mp_mcp_reply_t reply = {.ok = false, .json = "{\"error\":\"timeout\"}"};
    while (esp_timer_get_time() < deadline) {
        bool ready = false;
        portENTER_CRITICAL(&s_mcp_lock);
        if (slots[idx].in_use && slots[idx].ticket == ticket && slots[idx].done) {
            reply = slots[idx].reply;
            slots[idx].in_use = false;
            slots[idx].claimed = false;
            ready = true;
        }
        portEXIT_CRITICAL(&s_mcp_lock);
        if (ready) break;
        vTaskDelay(pdMS_TO_TICKS(5) ? pdMS_TO_TICKS(5) : 1);
    }
    bool executing = false;
    portENTER_CRITICAL(&s_mcp_lock);
    if (slots[idx].in_use && slots[idx].ticket == ticket) {
        if (slots[idx].claimed && !slots[idx].done) {
            /* Owner thread is executing it; let complete_pending release the slot */
            slots[idx].abandoned = true;
            executing = true;
        } else {
            if (slots[idx].done) reply = slots[idx].reply;
            slots[idx].in_use = false;
            slots[idx].claimed = false;
        }
    }
    portEXIT_CRITICAL(&s_mcp_lock);

    if (executing) reject(&reply, "outcome_unknown");
    if (reply.ok && (cmd->tool == MP_MCP_TOOL_QUERY_STOCK || reply.stock.pending || reply.stock.mask)) {
        const char *code = cmd->tool == MP_MCP_TOOL_APP_ACTION && cmd->arg_str2[0] ? cmd->arg_str2 : cmd->arg_str;
        mp_stock_finish(reply.stock, code, mp_market_voice_fetch, reply.json, sizeof(reply.json));
        ESP_LOGI("mp_mcp", "query_stock mask=0x%02x fetch=%d bytes=%u", reply.stock.mask,
                 reply.stock.pending, (unsigned)strlen(reply.json));
    }
    if (cmd->tool == MP_MCP_TOOL_GET_STATUS || cmd->tool == MP_MCP_TOOL_LIST_APPS ||
        cmd->tool == MP_MCP_TOOL_APP_ACTION || cmd->tool == MP_MCP_TOOL_PLAY_MUSIC) {
        ESP_LOGI("mp_mcp","%s ok=%d care=%d bytes=%u",mp_mcp_tool_name(cmd->tool),
                 reply.ok, strstr(reply.json,"\"progress\"") != NULL, (unsigned)strlen(reply.json));
    }
    esp_err_t err = esp_mcp_tool_result_add_text(result, reply.json);
    return err == ESP_OK ? esp_mcp_tool_result_set_is_error(result, !reply.ok) : err;
}

static void copy_prop_str(const esp_mcp_property_list_t *p, const char *k, char *dst, size_t cap)
{
    if (!dst || cap == 0u) return;
    const char *v = esp_mcp_property_list_get_property_string(p, k);
    if (!v) { dst[0] = '\0'; return; }
    size_t n = strlen(v);
    if (n >= cap) {
        n = cap - 1u;
        /* Back up to avoid splitting a multi-byte UTF-8 sequence */
        while (n > 0u && (((unsigned char)v[n] & 0xC0u) == 0x80u)) n--;
    }
    memcpy(dst, v, n);
    dst[n] = '\0';
}

static esp_err_t cb_list_apps(const esp_mcp_property_list_t *p, esp_mcp_tool_result_t *r)
{
    mp_mcp_cmd_t c = {.tool = MP_MCP_TOOL_LIST_APPS};
    copy_prop_str(p, "app", c.app, sizeof(c.app));
    c.arg_int = esp_mcp_property_list_get_property_int(p, "offset");
    return dispatch_sync(&c, r);
}

static esp_err_t cb_open_app(const esp_mcp_property_list_t *p, esp_mcp_tool_result_t *r)
{
    mp_mcp_cmd_t c = {.tool = MP_MCP_TOOL_OPEN_APP};
    copy_prop_str(p, "app", c.arg_str, sizeof(c.arg_str));
    copy_prop_str(p, "tab", c.arg_str2, sizeof(c.arg_str2));
    return dispatch_sync(&c, r);
}

static esp_err_t cb_go_home(const esp_mcp_property_list_t *p, esp_mcp_tool_result_t *r)
{ (void)p; mp_mcp_cmd_t c = {.tool = MP_MCP_TOOL_GO_HOME}; return dispatch_sync(&c, r); }

static esp_err_t camera_error(esp_mcp_tool_result_t *r, const char *reason)
{
    esp_err_t err = esp_mcp_tool_result_add_text(r, reason);
    return err == ESP_OK ? esp_mcp_tool_result_set_is_error(r, true) : err;
}

static esp_err_t vision_answer(const esp_mcp_request_context_t *request, esp_mcp_tool_result_t *r,
                               uint32_t context, mp_vision_frame_t *staged,
                               const uint16_t *pixels, int w, int h, bool mirror, const char *question)
{
    char text[384] = {0};
    if (staged) {
        pixels = staged->pixels;
        w = staged->w;
        h = staged->h;
        mirror = staged->mirror;
        question = mp_vision_question(staged->en);
    }
    if (!question || !question[0]) question = "请简短描述画面中的主要物体。";
    mp_vision_state_t result = mp_vision_query(request, context, staged, pixels, w, h, mirror,
                                               question, text, sizeof(text));
    bool current = staged ? mp_vision_finish(staged, result, text) : context == mp_mcp_context_id();
    if (!current) return camera_error(r, "识图已取消，不要重试。");
    if (result == MP_VISION_NO_SERVICE) return camera_error(r, "本次请求缺少识图服务配置，不要重试。");
    if (result == MP_VISION_TIMEOUT) return camera_error(r, "识图超时，请稍后再试。");
    if (result != MP_VISION_DONE) return camera_error(r, "本次识图失败，请勿推测画面或重试。");
    return esp_mcp_tool_result_add_text(r, text);
}

static esp_err_t camera_work(mp_mcp_cmd_t c, const esp_mcp_request_context_t *request,
                             esp_mcp_tool_result_t *r)
{
    bool is_cap = ci_eq(c.action, "capture") || ci_eq(c.action, "take_photo");
    bool is_col = ci_eq(c.action, "pick_color");
    bool is_vis = ci_eq(c.action, "vision") || ci_eq(c.action, "explain") || ci_eq(c.action, "recognize");
    if (!is_cap && !is_col && !is_vis) {
        return dispatch_sync(&c, r);
    }

    if (is_vis) {
        if ((ci_eq(c.app, "current") && !c.context_id) ||
            (c.context_id && c.context_id != mp_mcp_context_id()))
            return camera_error(r, "{\"error\":\"stale_context\"}");
        ESP_LOGI("mp_mcp", "Vision callback scope=%s",
                 request && request->protocol_version ? "request" : "session");
        bool blocked;
        mp_vision_frame_t *staged = mp_vision_claim((uint32_t)c.arg_int,
                                                    (uint32_t)(esp_timer_get_time() / 1000), &blocked);
        if (blocked) return camera_error(r, "本帧已处理或取消，请勿重新拍照。");
        if (staged) return vision_answer(request, r, 0, staged, NULL, 0, 0, false, NULL);
    }

    /* 1. Ask UI owner thread to verify camera_ready, open Camera app, and arm mcp_hold */
    mp_mcp_cmd_t prep = {.tool = MP_MCP_TOOL_CAMERA_CONTROL, .context_id = c.context_id};
    snprintf(prep.app, sizeof(prep.app), "%s", c.app);
    snprintf(prep.action, sizeof(prep.action), "prepare_cam");
    snprintf(prep.arg_str, sizeof(prep.arg_str), "%s",
             is_vis ? "vision" : (is_col ? "color" : "preview"));
    mp_mcp_reply_t prep_rep = {0};
    /* Reuse internal queue synchronously without writing to r yet */
    mcp_slot_t *slots = ensure_mcp_slots();
    if (!slots) {
        (void)esp_mcp_tool_result_add_text(r, "{\"error\":\"no_mem\"}");
        return esp_mcp_tool_result_set_is_error(r, true);
    }
    uint32_t ticket = 0;
    int idx = -1;
    portENTER_CRITICAL(&s_mcp_lock);
    for (unsigned i = 0; i < MP_MCP_CMD_QUEUE_CAP; ++i) {
        if (!slots[i].in_use) {
            idx = (int)i;
            ticket = s_next_ticket++;
            if (s_next_ticket == 0u) s_next_ticket = 1u;
            slots[i].in_use = true;
            slots[i].claimed = false;
            slots[i].done = false;
            slots[i].abandoned = false;
            slots[i].ticket = ticket;
            slots[i].cmd = prep;
            break;
        }
    }
    portEXIT_CRITICAL(&s_mcp_lock);
    if (idx < 0) {
        (void)esp_mcp_tool_result_add_text(r, "{\"error\":\"queue_full\"}");
        return esp_mcp_tool_result_set_is_error(r, true);
    }
    mosaico_product_event_t ev;
    mosaico_product_event_init(&ev, MOSAICO_PRODUCT_EVENT_CUSTOM_BASE + 1u, 0u);
    (void)mosaico_board_post_product_event(&ev);
    int64_t dl = esp_timer_get_time() + 1200000LL;
    bool got_prep = false;
    while (esp_timer_get_time() < dl) {
        portENTER_CRITICAL(&s_mcp_lock);
        if (slots[idx].in_use && slots[idx].ticket == ticket && slots[idx].done) {
            prep_rep = slots[idx].reply;
            slots[idx].in_use = false;
            slots[idx].claimed = false;
            got_prep = true;
        }
        portEXIT_CRITICAL(&s_mcp_lock);
        if (got_prep) break;
        vTaskDelay(pdMS_TO_TICKS(5) ? pdMS_TO_TICKS(5) : 1);
    }
    if (!got_prep) {
        portENTER_CRITICAL(&s_mcp_lock);
        if (slots[idx].in_use && slots[idx].ticket == ticket) {
            if (slots[idx].claimed && !slots[idx].done) slots[idx].abandoned = true;
            else { slots[idx].in_use = false; slots[idx].claimed = false; }
        }
        portEXIT_CRITICAL(&s_mcp_lock);
        (void)esp_mcp_tool_result_add_text(r, "{\"error\":\"timeout\"}");
        return esp_mcp_tool_result_set_is_error(r, true);
    }
    if (!prep_rep.ok) {
        esp_err_t e = esp_mcp_tool_result_add_text(r, prep_rep.json);
        return e == ESP_OK ? esp_mcp_tool_result_set_is_error(r, true) : e;
    }

    mp_hw_camera_mcp_hold(true);
    /* 2. Wait up to 3s for real non-uniform DVP frame (off UI thread!) */
    uint16_t *snap = (uint16_t *)heap_caps_malloc(240u * 180u * sizeof(uint16_t),
                                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    int fw = 0, fh = 0;
    bool front = false;
    bool ok_frame = snap && mp_hw_camera_wait_frame_copy(snap, &fw, &fh, &front, 3000u);
    char out_json[512];
    bool ok_res = false;

    mp_hw_camera_mcp_hold(false);
    if (prep_rep.context_id != mp_mcp_context_id()) {
        snprintf(out_json, sizeof(out_json), "{\"error\":\"stale_context\"}");
    } else if (!ok_frame || fw <= 0 || fh <= 0) {
        snprintf(out_json, sizeof(out_json),
                 "{\"error\":\"camera_warmup_timeout\",\"hint\":\"相机正在启动，请稍候再试\"}");
    } else if (is_cap) {
        char fname[32] = "";
        if (mp_hw_camera_save_ex(NULL, snap, fw, fh, front, false, fname, sizeof(fname))) {
            ok_res = true;
            snprintf(out_json, sizeof(out_json),
                     "{\"captured\":true,\"file\":\"%s\",\"count\":%d}",
                     fname, mp_hw_photo_count());
            /* Fire shutter SFX/toast on UI thread */
            mp_mcp_cmd_t ncmd = {.tool = MP_MCP_TOOL_CAMERA_CONTROL, .context_id = prep_rep.context_id};
            snprintf(ncmd.action, sizeof(ncmd.action), "notify_capture");
            portENTER_CRITICAL(&s_mcp_lock);
            for (unsigned i = 0; i < MP_MCP_CMD_QUEUE_CAP; ++i) {
                if (!slots[i].in_use) {
                    slots[i].in_use = true;
                    slots[i].claimed = false;
                    slots[i].done = false;
                    slots[i].abandoned = true; /* fire-and-forget notification */
                    slots[i].ticket = s_next_ticket++;
                    if (s_next_ticket == 0u) s_next_ticket = 1u;
                    slots[i].cmd = ncmd;
                    break;
                }
            }
            portEXIT_CRITICAL(&s_mcp_lock);
            (void)mosaico_board_post_product_event(&ev);
        } else {
            snprintf(out_json, sizeof(out_json), "{\"captured\":false,\"error\":\"save_failed\"}");
        }
    } else if (is_col) {
        uint32_t sr = 0u, sg = 0u, sb = 0u, cnt = 0u;
        int cx = fw / 2, cy = fh / 2;
        for (int dy = -2; dy <= 2; ++dy) {
            int sy = mp_clampi(cy + dy, 0, fh - 1);
            for (int dx = -2; dx <= 2; ++dx) {
                int sx = mp_clampi(cx + dx, 0, fw - 1);
                if (front) sx = (fw - 1) - sx;
                uint32_t c8 = mp_rgb888_from_565(snap[sy * fw + sx]);
                sr += (c8 >> 16u) & 0xFFu;
                sg += (c8 >> 8u) & 0xFFu;
                sb += c8 & 0xFFu;
                cnt++;
            }
        }
        uint32_t rr = cnt ? (sr / cnt) : 0u;
        uint32_t gg = cnt ? (sg / cnt) : 0u;
        uint32_t bb = cnt ? (sb / cnt) : 0u;
        uint32_t rgb = (rr << 16u) | (gg << 8u) | bb;
        ok_res = true;
        snprintf(out_json, sizeof(out_json),
                 "{\"hex\":\"#%06lX\",\"r\":%u,\"g\":%u,\"b\":%u}",
                 (unsigned long)rgb, (unsigned)rr, (unsigned)gg, (unsigned)bb);
    } else {
        esp_err_t answer = vision_answer(request, r, prep_rep.context_id, NULL,
                                         snap, fw, fh, front, c.arg_str2);
        heap_caps_free(snap);
        return answer;
    }

    if (snap) heap_caps_free(snap);
    if (!is_cap && mp_mcp_context_id() != prep_rep.context_id) {
        ok_res = false;
        snprintf(out_json, sizeof(out_json), "{\"error\":\"stale_context\"}");
    }
    esp_err_t err = esp_mcp_tool_result_add_text(r, out_json);
    return err == ESP_OK ? esp_mcp_tool_result_set_is_error(r, !ok_res) : err;
}

static esp_err_t camera_dispatch(mp_mcp_cmd_t c, const esp_mcp_request_context_t *request,
                                 esp_mcp_tool_result_t *r)
{
    static atomic_flag busy = ATOMIC_FLAG_INIT;
    if (atomic_flag_test_and_set(&busy)) return camera_error(r, "{\"error\":\"camera_busy\"}");
    esp_err_t err = camera_work(c, request, r);
    atomic_flag_clear(&busy);
    return err;
}

static esp_err_t cb_vision(const esp_mcp_property_list_t *p, const esp_mcp_request_context_t *request,
                           esp_mcp_tool_result_t *r, void *user)
{
    (void)user;
    mp_mcp_cmd_t c = {.tool = MP_MCP_TOOL_CAMERA_CONTROL, .app = "camera", .action = "vision"};
    copy_prop_str(p, "question", c.arg_str2, sizeof(c.arg_str2));
    if (!c.arg_str2[0]) return camera_error(r, "请说明识图问题。");
    const char *marker = strchr(esp_mcp_property_list_get_property_string(p, "question"), 'P');
    if (marker && isdigit((unsigned char)marker[1])) {
        char *end;
        long id = strtol(marker + 1, &end, 10);
        if (*end == ':' && id > 0 && id <= 604800) c.arg_int = (int32_t)id;
    }
    return camera_dispatch(c, request, r);
}

static esp_err_t cb_action(const esp_mcp_property_list_t *p, const esp_mcp_request_context_t *request,
                           esp_mcp_tool_result_t *r, void *user)
{
    (void)user;
    mp_mcp_cmd_t c = {.tool = MP_MCP_TOOL_APP_ACTION};
    copy_prop_str(p, "app", c.app, sizeof(c.app));
    copy_prop_str(p, "action", c.action, sizeof(c.action));
    copy_prop_str(p, "option", c.arg_str, sizeof(c.arg_str));
    copy_prop_str(p, "text", c.arg_str2, sizeof(c.arg_str2));
    c.arg_int = esp_mcp_property_list_get_property_int(p, "value");
    c.arg_int2 = esp_mcp_property_list_get_property_int(p, "extra");
    c.context_id = esp_mcp_property_list_get_property_int(p, "context_id");
    if ((ci_eq(c.app, "camera") || ci_eq(c.app, "相机") || ci_eq(c.app, "current")) &&
        contains("capture,pick_color,vision", c.action)) {
        return camera_dispatch(c, request, r);
    }
    return dispatch_sync(&c, r);
}

static esp_err_t cb_status(const esp_mcp_property_list_t *p, esp_mcp_tool_result_t *r)
{
    (void)p;
    mp_mcp_cmd_t c = {.tool = MP_MCP_TOOL_GET_STATUS};
    return dispatch_sync(&c, r);
}

static esp_err_t cb_stock(const esp_mcp_property_list_t *p, esp_mcp_tool_result_t *r)
{
    mp_mcp_cmd_t c = {.tool = MP_MCP_TOOL_QUERY_STOCK};
    const char *code = esp_mcp_property_list_get_property_string(p, "code");
    if (code && strlen(code) >= sizeof(c.arg_str)) {
        return esp_mcp_tool_result_add_text(r, "请仅传股票简称、代码或current。");
    }
    copy_prop_str(p, "code", c.arg_str, sizeof(c.arg_str));
    return dispatch_sync(&c, r);
}

static esp_err_t cb_play_music(const esp_mcp_property_list_t *p, esp_mcp_tool_result_t *r)
{
    mp_mcp_cmd_t c = {.tool = MP_MCP_TOOL_PLAY_MUSIC};
    copy_prop_str(p, "query", c.arg_str2, sizeof(c.arg_str2));
    copy_prop_str(p, "action", c.action, sizeof(c.action));
    if (!c.action[0]) snprintf(c.action, sizeof(c.action), "play");
    return dispatch_sync(&c, r);
}

static const esp_mcp_tool_callback_ex_t k_cbs[MP_MCP_TOOL_COUNT] = {
    cb_list_apps, cb_open_app, cb_go_home, cb_status, NULL, cb_stock, NULL, cb_play_music,
};

esp_err_t mp_mcp_register_tools(struct esp_mcp_s *engine, void *user_context)
{
    (void)user_context;
    mp_mcp_context_changed();
    for (unsigned i = 0; i < MP_MCP_TOOL_COUNT; ++i) {
        const tool_spec_t *t = &k_tools[i];
        esp_mcp_tool_t *tool = k_cbs[i]
            ? esp_mcp_tool_create_ex(t->name, NULL, t->desc, k_cbs[i])
            : esp_mcp_tool_create_with_context(t->name, t->desc,
                i == MP_MCP_TOOL_CAMERA_VISION ? cb_vision : cb_action, NULL);
        if (!tool) return ESP_ERR_NO_MEM;
        for (uint8_t j = 0; j < t->arg_count; ++j) {
            const arg_spec_t *a = &t->args[j];
            esp_mcp_property_t *prop = NULL;
            if (a->type == ARG_STRING) {
                prop = a->required ? esp_mcp_property_create(a->name, ESP_MCP_PROPERTY_TYPE_STRING)
                                   : esp_mcp_property_create_with_string(a->name, a->def_str ? a->def_str : "");
            } else if (a->type == ARG_INT) {
                prop = esp_mcp_property_create_with_int_and_range(a->name, a->def_int, a->min_v, a->max_v);
            } else {
                prop = a->required ? esp_mcp_property_create(a->name, ESP_MCP_PROPERTY_TYPE_BOOLEAN)
                                   : esp_mcp_property_create_with_bool(a->name, a->def_int != 0);
            }
            if (!prop || esp_mcp_tool_add_property(tool, prop) != ESP_OK) {
                if (prop) esp_mcp_property_destroy(prop);
                esp_mcp_tool_destroy(tool);
                return ESP_ERR_NO_MEM;
            }
        }
        esp_err_t err = esp_mcp_add_tool(engine, tool);
        if (err != ESP_OK) {
            esp_mcp_tool_destroy(tool);
            return err;
        }
    }
    return ESP_OK;
}
#endif
