#!/usr/bin/env python3
"""Integrate Horizon v2 modules (TuanTuan 256-color RLE, horizon.canvas_rle,
horizon.space, voice_router, ww_dtw, horizon.bridge, device.guide, TTAN guard)
into an ESP-IDF muse-gadget-sdk esp32/ working tree that already has S225 applied.

Idempotent: safe to re-run without duplicating hooks.
"""
import os
import shutil
import sys
from pathlib import Path

SRC_DIR = Path(__file__).resolve().parent.parent / "src"
SDK_ESP32 = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("/tmp/muse224.kNSW4FOX/sdk/esp32")


def patch_once(path: Path, marker: str, anchor: str, replacement: str) -> None:
    s = path.read_text(encoding="utf-8")
    if marker in s:
        print(f"  [SKIP] {path.name} already has {marker}")
        return
    if anchor not in s:
        raise RuntimeError(f"Anchor not found in {path}: {anchor!r}")
    path.write_text(s.replace(anchor, replacement, 1), encoding="utf-8")
    print(f"  [OK]   Patched {path.name} ({marker})")


def main() -> int:
    main_dir = SDK_ESP32 / "main"
    ui_c = SDK_ESP32 / "components/muse/muse_ui.c"
    inp_c = SDK_ESP32 / "components/muse/muse_input.c"

    # 1. Copy all new modular C/H files into main/
    new_files = [
        "tuantuan_player.h", "tuantuan_player.c",
        "canvas_rle.h", "canvas_rle.c",
        "space_engine.h", "space_engine.c",
        "voice_router.h",
        "ww_dtw.h", "ww_dtw.c",
        "bridge_allowlist.h", "bridge_allowlist.c",
        "horizon_v2_rt.h", "horizon_v2_rt.c",
    ]
    for fn in new_files:
        shutil.copy2(SRC_DIR / fn, main_dir / fn)
    shutil.copy2(SRC_DIR / "guide_s3.md", main_dir / "guide.md")
    print(f"Copied {len(new_files)} modules + guide.md into {main_dir}")

    # 2. Register new C sources in main/CMakeLists.txt
    cm = main_dir / "CMakeLists.txt"
    cm_txt = cm.read_text(encoding="utf-8")
    if "horizon_v2_rt.c" not in cm_txt:
        with cm.open("a", encoding="utf-8") as fh:
            fh.write(
                '\ntarget_sources(${COMPONENT_LIB} PRIVATE '
                '"tuantuan_player.c" "canvas_rle.c" "space_engine.c" '
                '"ww_dtw.c" "bridge_allowlist.c" "horizon_v2_rt.c")\n'
            )
        print("  [OK]   Added v2 C sources to CMakeLists.txt")

    # 3. Export caption_font() accessor from muse_ui.c + wire hv2_enroll overlay
    patch_once(
        ui_c,
        "hv2_caption_font",
        "static const lv_font_t *caption_font(void)",
        "const lv_font_t *hv2_caption_font(void);\nstatic const lv_font_t *caption_font(void)",
    )
    patch_once(
        ui_c,
        "const lv_font_t *hv2_caption_font(void){",
        "passcode_screens_tick();",
        "passcode_screens_tick();",
    )
    # Add definition of hv2_caption_font at end of muse_ui.c if missing
    ui_txt = ui_c.read_text(encoding="utf-8")
    if "const lv_font_t *hv2_caption_font(void)\n{" not in ui_txt:
        ui_txt += "\nconst lv_font_t *hv2_caption_font(void)\n{\n    return caption_font();\n}\n"
        ui_c.write_text(ui_txt, encoding="utf-8")
        print("  [OK]   Exported hv2_caption_font() in muse_ui.c")

    # Hook bridge enrollment approval card into muse_ui.c view selector
    patch_once(
        ui_c,
        "hv2_enroll_active",
        "int q=h225_read(text);",
        "extern bool hv2_enroll_active(char *, size_t);\n"
        "        int q=hv2_enroll_active(text,sizeof(text))?4:h225_read(text);",
    )

    # 4. Hook enrollment keys + async finish + console cmds in muse_input.c
    patch_once(
        inp_c,
        "hv2_enroll_keys",
        "own=h225_events(own,muse_link_state()!=MUSE_LINK_CONFIRM && !muse_local_press_prompting());",
        "extern unsigned hv2_enroll_keys(unsigned,bool);\n"
        "        extern void hv2_enroll_finish(void);\n"
        "        own=hv2_enroll_keys(own,muse_link_state()!=MUSE_LINK_CONFIRM && !muse_local_press_prompting());\n"
        "        hv2_enroll_finish();\n"
        "        own=h225_events(own,muse_link_state()!=MUSE_LINK_CONFIRM && !muse_local_press_prompting());",
    )
    patch_once(
        inp_c,
        "hv2_console_cmd",
        'if (!strcmp(line,"horizon.test")){',
        'extern bool hv2_console_cmd(const char *);\n'
        '    if (hv2_console_cmd(line)) return true;\n'
        '    if (!strcmp(line,"horizon.test")){',
    )
    # 4b. Force Always-On desk screen & disable false-battery WIFI_NAP_MS on wall chargers!
    patch_once(
        inp_c,
        "/* hv2_always_on */",
        "static bool sleep_refused(void)\n{\n    return HEADLESS || mic_live();\n}",
        "static bool sleep_refused(void)\n{\n    /* hv2_always_on */ return true;\n}",
    )
    # 4c. Cap Wi-Fi TX power at 17 dBm (68) to prevent wall-charger LDO droop during Wi-Fi assoc/DHCP
    wifi_c = main_dir / "wifi_mgr.c"
    patch_once(
        wifi_c,
        "esp_wifi_set_max_tx_power(68)",
        "ESP_ERROR_CHECK(esp_wifi_start());",
        "ESP_ERROR_CHECK(esp_wifi_start());\n    esp_wifi_set_max_tx_power(68); /* 17 dBm: charger-safe Wi-Fi */",
    )

    # 5. Wire new commands into main/app.c
    app_c = main_dir / "app.c"
    patch_once(
        app_c,
        '#include "horizon_v2_rt.h"',
        '#include "bridge.inc"',
        '#include "bridge.inc"\n#include "horizon_v2_rt.h"',
    )
    patch_once(
        app_c,
        "hv2_handle_command(",
        '    if(strcmp(command,"horizon.flag")==0){',
        '    { cJSON *hv2r = hv2_handle_command(command, params, request_id, session_generation);\n'
        '      if (hv2r) return hv2r; }\n'
        '    if(strcmp(command,"horizon.flag")==0){',
    )

    # 6. Register new commands in main/noise_control.cpp
    nc_cpp = main_dir / "noise_control.cpp"
    patch_once(
        nc_cpp,
        '"horizon.canvas_rle"',
        '    add_command(commands, "device.health",',
        '''    {
        cJSON *r=cJSON_CreateObject(),*o=cJSON_CreateObject();
        cJSON_AddItemToObject(r,"id",string_param("Space frame id"));
        cJSON_AddItemToObject(r,"rle",string_param("Base64 4-bit RLE packed 320x170 (or band 0..3)"));
        cJSON_AddItemToObject(o,"pal",string_param("96 hex chars RGB24 16-color palette"));
        cJSON_AddItemToObject(o,"band",string_param("-1 full or 0..3 horizontal band"));
        cJSON_AddItemToObject(o,"title",string_param("Optional title"));
        cJSON_AddItemToObject(o,"top_act",string_param("Optional top-right button label 1-8 chars"));
        cJSON_AddItemToObject(o,"bot_act",string_param("Optional bottom-right button label 1-8 chars"));
        add_command(commands,"horizon.canvas_rle","Cast 320x170 16-color HTML Space frame to screen. If top_act/bot_act given, waits for orange button reply.",r,o);
        cJSON_AddNumberToObject(cJSON_GetObjectItem(commands,"horizon.canvas_rle"),"timeout_ms",120000);
    }
    {
        cJSON *r=cJSON_CreateObject(),*o=cJSON_CreateObject();
        cJSON_AddItemToObject(r,"title",string_param("Traditional Chinese title <=16 chars"));
        cJSON_AddItemToObject(o,"slot",string_param("0, 1, or 2"));
        cJSON_AddItemToObject(o,"mode",string_param("kpi | spark | bars | list"));
        cJSON_AddItemToObject(o,"mood",string_param("idle | wake | work | craft | celebrate"));
        cJSON_AddItemToObject(o,"source",string_param("Data source e.g. TradingView or Muse"));
        add_command(commands,"horizon.space","Upsert native persistent Micro-Space card (KPI/spark/bars/list) with TuanTuan mood and NVS save.",r,o);
    }
    {
        cJSON *r=cJSON_CreateObject();
        cJSON_AddItemToObject(r,"slot",string_param("0, 1, or 2"));
        add_command(commands,"horizon.space.clear","Clear a saved Micro-Space slot.",r,nullptr);
    }
    {
        cJSON *r=cJSON_CreateObject(),*o=cJSON_CreateObject();
        cJSON_AddItemToObject(r,"name",string_param("Device name e.g. 客廳冷氣"));
        cJSON_AddItemToObject(r,"host",string_param("Private RFC1918 LAN IPv4"));
        cJSON_AddItemToObject(o,"port",string_param("HTTP port (infra ports blocked)"));
        cJSON_AddItemToObject(o,"proto",string_param("http_get or http_post"));
        cJSON_AddItemToObject(o,"default_path",string_param("HTTP path starting with /"));
        add_command(commands,"horizon.bridge.enroll","Propose LAN smart-home device; requires physical top-right orange button approval on S3.",r,o);
        cJSON_AddNumberToObject(cJSON_GetObjectItem(commands,"horizon.bridge.enroll"),"timeout_ms",55000);
    }
    {
        cJSON *r=cJSON_CreateObject(),*o=cJSON_CreateObject();
        cJSON_AddItemToObject(r,"name",string_param("Enrolled device name"));
        cJSON_AddItemToObject(r,"path",string_param("HTTP path starting with /"));
        cJSON_AddItemToObject(o,"body",string_param("Optional HTTP POST body"));
        add_command(commands,"horizon.bridge.call","Call an already physically enrolled LAN smart-home device.",r,o);
    }
    add_command(commands, "device.health",''',
    )

    patch_once(
        nc_cpp,
        '"horizon.chat"',
        '    add_command(commands, "device.health",',
        '''    {
        cJSON *r=cJSON_CreateObject(),*o=cJSON_CreateObject();
        cJSON_AddItemToObject(r,"reply",string_param("Traditional Chinese reply <=360 UTF-8 bytes"));
        cJSON_AddItemToObject(o,"user",string_param("Optional user question <=96 bytes"));
        cJSON_AddItemToObject(o,"state",string_param("待命中 | 聆聽中 | 思考中 | 已回覆"));
        add_command(commands,"horizon.chat","Display live Muse conversation turn on dedicated Full-CJK Muse Chat screen (Page 1).",r,o);
    }
    {
        cJSON *r=cJSON_CreateObject(),*o=cJSON_CreateObject();
        cJSON_AddItemToObject(r,"dst",string_param("Translated target text <=160 UTF-8 bytes"));
        cJSON_AddItemToObject(o,"src",string_param("Original source text <=128 bytes"));
        cJSON_AddItemToObject(o,"pair",string_param("zh-vi | zh-ja | zh-en"));
        cJSON_AddItemToObject(o,"note",string_param("Optional pronunciation hint <=96 bytes"));
        add_command(commands,"horizon.translate","Display large bilingual translation card on Full-CJK Translate screen (Page 2).",r,o);
    }
    add_command(commands, "device.health",''',
    )

    # 7. Protect TTAN magic in owner_data.c when wiping `files` partition
    od_c = main_dir / "owner_data.c"
    patch_once(
        od_c,
        "0x4E415454u",
        '        const esp_partition_t *p;\n        esp_err_t err = find(k_parts[i].bit, &p);',
        '        const esp_partition_t *p;\n'
        '        esp_err_t err = find(k_parts[i].bit, &p);\n'
        '        if (k_parts[i].bit == P_FILES && err == ESP_OK && p) {\n'
        '            uint32_t m = 0;\n'
        '            if (esp_partition_read(p, 0, &m, 4) == ESP_OK && m == 0x4E415454u) {\n'
        '                wiped |= P_FILES;\n'
        '                continue;\n'
        '            }\n'
        '        }',
    )

    # 7b. Patch main/desk.h for zero-fragmentation split I4 strips (13.3 KiB x 2)
    desk_h = main_dir / "desk.h"
    patch_once(desk_h, "fb_bot", "static uint8_t *fb;", "static uint8_t *fb, *fb_bot;")
    patch_once(
        desk_h,
        "y<85||!fb_bot",
        "uint8_t *v=&fb[160*y+x/2];int a=colorindex(c);",
        "uint8_t *v=(y<85||!fb_bot)?&fb[160*y+x/2]:&fb_bot[160*(y-85)+x/2];int a=colorindex(c);",
    )
    patch_once(
        desk_h,
        "fb_bot?13600:27200",
        "memset(fb,0,27200);",
        "if(fb){memset(fb,0,fb_bot?13600:27200);}\n if(fb_bot){memset(fb_bot,0,13600);}",
    )

    # 8. Write clean unified main/live.inc (fixing duplicate wx225 bug + adding TuanTuan Page 0,
    #    HTML RLE overlay, Space Page 12, Bridge Page 13, and Voice RAM yield!)
    clean_live = r'''/* Horizon v2 Linked Mode: Mutually Exclusive Visual Memory Slot (0-PSRAM Safe)
 *   - Page 0 (Default): 140x140 256-color I8 TuanTuan (20.6 KiB) + LVGL Big Clock
 *   - Pages 1..13 & HTML RLE: 320x170 16-color I4 Canvas (27.2 KiB), NEVER coexisting with I8!
 *   - Weather/Bridge/Voice Yield: Both slots freed (~73 KiB free internal RAM).
 */
#include "lvgl.h"
#include "config_store.h"
#include "flags.inc"
#include "horizon_v2_rt.h"

extern void hv2_bind_i4_fb(uint8_t *fb_top, uint8_t *fb_bot);
extern void muse_state_set_asleep(bool asleep);
extern void muse_state_poke(void);
extern bool muse_menu_is_open(void);

/* Export thin I4 drawing helpers for horizon_v2_rt.c */
void hv2_i4_clear(void) {
    if (fb) memset(fb, 0, fb_bot ? 13600 : 27200);
    if (fb_bot) memset(fb_bot, 0, 13600);
}
void hv2_i4_box(int x, int y, int w, int h, int color) { if (fb) box(x, y, w, h, color); }
void hv2_i4_label(int x, int y, int sz, int color, const char *s) { if (fb) label(x, y, sz, color, s); }
void hv2_i4_line(int x0, int y0, int x1, int y1, int color) {
    if (!fb) return;
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        dot(x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static atomic_bool live_cover;
static atomic_int live_cmd;
static lv_obj_t *live_panel;
static lv_obj_t *live_panel_bot;
static uint8_t *indexed;
static uint8_t *indexed_bot;
static atomic_bool meteo_active;
static int64_t refresh225 = 10000;
static int64_t return_time;
static int64_t live_paint;
/* Clean 11-page purposeful desk cycle (0 junk pages; Stopwatch + Chat + Translate + Space + Bridge!):
 *   0=TuanTuan Home, 1=Muse Chat(CJK), 2=Translate(CJK), 3=Sunrise, 4=Weather,
 *   5=Flip Clock, 6=Pomodoro Focus, 7=Stopwatch, 8=Meeting(4-city), 9=Muse Space(CJK), 10=Bridge(CJK)
 */
static int v2_page = 0;
static const int k_desk_map[11] = { -1, -1, -1, 0, 1, 6, 3, 4, 7, -1, -1 };
#define V2_TOTAL_PAGES 11

static void wx225(void *arg) {
    int count = 0;
    response = malloc(3072);
    if (response) {
        char url[256] = "https://api.open-meteo.com/v1/forecast?latitude=10.82,25.03,35.68&longitude=106.63,121.57,139.69&current=temperature_2m,relative_humidity_2m,weather_code";
        used = 0; response[0] = 0;
        esp_http_client_config_t cfg = {
            .url = url, .crt_bundle_attach = esp_crt_bundle_attach,
            .event_handler = collect, .timeout_ms = 6000,
            .disable_auto_redirect = true, .buffer_size = 768, .buffer_size_tx = 512
        };
        esp_http_client_handle_t c = esp_http_client_init(&cfg);
        if (c) {
            esp_err_t err = esp_http_client_perform(c);
            int code = esp_http_client_get_status_code(c);
            ESP_LOGI(TAG, "HORIZON HTTP %d ERR %d", code, (int)err);
            esp_http_client_cleanup(c);
            if (err == ESP_OK && code == 200 && used && response[used - 1] == ']') {
                char *a = response;
                for (int i = 0; i < 3; i++) {
                    a = strstr(a, "\"current\":"); if (!a) break;
                    char *end = strchr(a, '}'); if (!end) break; *end = 0;
                    Weather r = { field(a, "\"temperature_2m\":"), field(a, "\"weather_code\":"),
                                  field(a, "\"relative_humidity_2m\":"), esp_timer_get_time() / 1000 };
                    if (r.temp >= -70 && r.temp < 65 && r.code >= 0 && r.code < 100 && r.humid >= 0 && r.humid <= 100) {
                        portENTER_CRITICAL(&wx_lock); report[i] = r; portEXIT_CRITICAL(&wx_lock); count++;
                    }
                    a = end + 1;
                }
            }
        }
        free(response); response = NULL;
    }
    ESP_LOGI(TAG, "HORIZON WEATHER %d", count);
    atomic_store(&meteo_active, false);
    vTaskDelete(NULL);
}

static void free_i4_panel(void) {
    hv2_bind_i4_fb(NULL, NULL);
    if (live_panel) { lv_obj_delete(live_panel); live_panel = NULL; }
    if (live_panel_bot) { lv_obj_delete(live_panel_bot); live_panel_bot = NULL; }
    if (indexed) { free(indexed); indexed = fb = NULL; }
    if (indexed_bot) { free(indexed_bot); indexed_bot = fb_bot = NULL; }
}

static void set_i4_default_palette(void) {
    if (!live_panel || !live_panel_bot) return;
    for (int i = 0; i < 16; i++) {
        lv_color32_t c = { .red = pal[i] >> 16, .green = pal[i] >> 8, .blue = pal[i], .alpha = 255 };
        lv_canvas_set_palette(live_panel, i, c);
        lv_canvas_set_palette(live_panel_bot, i, c);
    }
}

bool h225_panel(bool idle, bool available) {
    hv2_init_once();
    int64_t ms = esp_timer_get_time() / 1000;
    int cmd = atomic_exchange(&live_cmd, 0);
    load225();

    static int shown = -1;
    static uint32_t displayed;
    if (cmd == 2 && shown >= 0) {
        flag225('A' + shown, 0, displayed);
        hv2_notify_muse_done();
        cmd = 0;
    }
    if (cmd == 9) {
        return_time = ms + 12000;
    } else if (cmd) {
        if (hv2_crle_handle_key(cmd, ms)) {
            cmd = 0;
        } else if (warning && (cmd == 2 || cmd == 3)) {
            warning = 0; started = -1; remain = 60000LL * focus[preset];
            hv2_notify_muse_done();
        } else if (cmd == 4) {
            /* Bottom long press -> Home (Page 0 TuanTuan) */
            v2_page = 0;
            hv2_tt_event(TT_STATE_WAKE, 2000, TT_STATE_IDLE);
        } else if (cmd == 1) {
            /* Bottom short press -> Next page */
            v2_page = (v2_page + 1) % V2_TOTAL_PAGES;
            if (v2_page == 0 && !hv2_has_tuantuan()) v2_page = 1;
        } else if (v2_page == 0) {
            if (cmd == 2) { place = (place + 1) % 3; hv2_tt_event(TT_STATE_WAKE, 1500, TT_STATE_IDLE); }
            else if (cmd == 3) { v2_page = 9; } /* Top long on Home -> jump to Muse Space! */
        } else if (v2_page == 1) {
            hv2_chat_key(cmd);
        } else if (v2_page == 2) {
            hv2_translate_key(cmd);
        } else if (v2_page == 9) {
            hv2_space_key(cmd);
        } else if (v2_page == 10) {
            hv2_bridge_key(cmd);
        } else if (v2_page >= 3 && v2_page <= 8) {
            page = k_desk_map[v2_page];
            key(cmd - 1, ms);
        }
    }

    if (!available || !idle || ms < return_time || hv2_needs_ram_yield()) {
        hv2_tt_home_hide();
        hv2_lv_page_hide();
        if (live_panel) lv_obj_add_flag(live_panel, LV_OBJ_FLAG_HIDDEN);
        if (live_panel_bot) lv_obj_add_flag(live_panel_bot, LV_OBJ_FLAG_HIDDEN);
        if (hv2_needs_ram_yield()) free_i4_panel();
        atomic_store(&live_cover, false);
        return false;
    }

    if (atomic_load(&meteo_active)) return false;

    /* Periodic Open-Meteo 3-city refresh (borrows visual RAM cleanly) */
    if (ms >= refresh225 && (v2_page == 0 || v2_page == 3 || v2_page == 4) && !warning && due_first(time(NULL)) < 0 && time(NULL) > 1700000000 && !cmd) {
        refresh225 = ms + 1200000;
        atomic_store(&live_cover, false);
        hv2_tt_home_hide();
        hv2_lv_page_hide();
        free_i4_panel();
        if (esp_get_free_heap_size() > 63000) {
            atomic_store(&meteo_active, true);
            if (xTaskCreate(wx225, "meteo", 8192, NULL, 2, NULL) != pdPASS) atomic_store(&meteo_active, false);
        }
        return false;
    }

    /* Route A: Default Page 0 -> TuanTuan 256-color Home */
    { int jp = hv2_take_jump_page(); if (jp >= 0 && jp < V2_TOTAL_PAGES) v2_page = jp; }
    bool want_crle = hv2_crle_wants_screen();
    bool need_i4 = hv2_crle_wants_i4_bind();
    if (v2_page == 0 && hv2_has_tuantuan() && !need_i4) {
        hv2_lv_page_hide();
        free_i4_panel();
        portENTER_CRITICAL(&wx_lock); memcpy(wx, report, sizeof wx); portEXIT_CRITICAL(&wx_lock);
        Weather w = wx[place];
        bool fresh = w.at > 0 && ms - w.at < 3600000;
        time_t cur = time(NULL);
        shown = due_first(cur); displayed = shown >= 0 ? peek225(shown) : 0;
        int64_t left = remain - (started < 0 ? 0 : ms - started);
        if (left <= 0 && started >= 0) { warning = 1; left = remain = 0; started = -1; hv2_notify_muse_done(); }
        if (hv2_tt_home_tick(ms, cur, place, w.temp, w.humid, fresh, city[place], started >= 0, left, shown >= 0)) {
            atomic_store(&live_cover, true);
            return true;
        }
    }

    /* Route B: Pages 1(Chat), 2(Translate), 9(Space), 10(Bridge) -> Full-CJK LVGL (0 missing glyphs, +27 KiB free RAM!) */
    if ((v2_page == 1 || v2_page == 2 || v2_page == 9 || v2_page == 10) && !need_i4) {
        hv2_tt_home_hide();
        free_i4_panel();
        bool ok = (v2_page == 1) ? hv2_lv_chat_tick(ms, cmd != 0)
                : (v2_page == 2) ? hv2_lv_translate_tick(ms, cmd != 0)
                : (v2_page == 9) ? hv2_lv_space_tick(ms, time(NULL), cmd != 0)
                                 : hv2_lv_bridge_tick(ms, cmd != 0);
        if (ok) {
            atomic_store(&live_cover, true);
            return true;
        }
    }

    /* Route C: Pages 3..8 or active HTML RLE -> Split 320x85 I4 Canvases (2 x 13.3 KiB, 0-fragmentation!) */
    hv2_tt_home_hide();
    hv2_lv_page_hide();
    if (!live_panel) {
        size_t ssz = 64 + 13600; /* 13,664 B per 320x85 strip */
        if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < ssz + 256 ||
            esp_get_free_heap_size() < 42000) {
            return false;
        }
        indexed = heap_caps_calloc(1, ssz, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        indexed_bot = heap_caps_calloc(1, ssz, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (!indexed || !indexed_bot) { free_i4_panel(); return false; }
        live_panel = lv_canvas_create(lv_layer_top());
        live_panel_bot = lv_canvas_create(lv_layer_top());
        if (!live_panel || !live_panel_bot) { free_i4_panel(); return false; }
        fb = indexed + 64;
        fb_bot = indexed_bot + 64;
        hv2_bind_i4_fb(fb, fb_bot);
        lv_canvas_set_buffer(live_panel, indexed, 320, 85, LV_COLOR_FORMAT_I4);
        lv_obj_set_pos(live_panel, 0, 0);
        lv_obj_remove_flag(live_panel, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_move_foreground(live_panel);
        lv_canvas_set_buffer(live_panel_bot, indexed_bot, 320, 85, LV_COLOR_FORMAT_I4);
        lv_obj_set_pos(live_panel_bot, 0, 85);
        lv_obj_remove_flag(live_panel_bot, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_move_foreground(live_panel_bot);
        set_i4_default_palette();
        ESP_LOGI(TAG, "HORIZON SPLIT CANVAS 1 FREE=%u LARGEST=%u",
                 (unsigned)esp_get_free_heap_size(),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    }
    {
        static int64_t i4_poke_ms;
        if (ms - i4_poke_ms >= 30000 || i4_poke_ms == 0) {
            i4_poke_ms = ms;
            muse_state_poke();
        }
    }

    if (want_crle) {
        uint32_t cpal[16];
        if (hv2_crle_render_into(fb, cpal)) {
            for (int i = 0; i < 16; i++) {
                lv_color32_t c = { .red = cpal[i] >> 16, .green = cpal[i] >> 8, .blue = cpal[i], .alpha = 255 };
                lv_canvas_set_palette(live_panel, i, c);
                lv_canvas_set_palette(live_panel_bot, i, c);
            }
            lv_obj_invalidate(live_panel);
            lv_obj_invalidate(live_panel_bot);
        }
    } else if (cmd || ms - live_paint >= (v2_page == 5 && ms - flip_start < 700 ? 65 : 500)) {
        live_paint = ms;
        set_i4_default_palette();
        time_t current = time(NULL);
        shown = due_first(current); displayed = shown >= 0 ? peek225(shown) : 0;
        page = (v2_page >= 3 && v2_page <= 8) ? k_desk_map[v2_page] : 0;
        portENTER_CRITICAL(&wx_lock); memcpy(wx, report, sizeof wx); portEXIT_CRITICAL(&wx_lock);
        desk_render(ms, current);
        if (panorama) {
            for (int y = 0; y < 143; y++) {
                int col = colorindex(skyrow[y]);
                uint8_t *row = (y < 85) ? (fb + y * 160) : (fb_bot + (y - 85) * 160);
                for (int i = 0; i < 160; i++) {
                    int b = row[i];
                    if (!(b & 240)) b |= col << 4;
                    if (!(b & 15)) b |= col;
                    row[i] = b;
                }
            }
        }
        flags_draw(current);
        static int64_t next_log;
        if (ms >= next_log || cmd) {
            next_log = ms + 30000;
            ESP_LOGI(TAG, "HORIZON V2 PAGE %d CLOCK %d WX %d%d%d FREE %u LARGEST %u",
                     v2_page, current > 1700000000, wx[0].at > 0, wx[1].at > 0, wx[2].at > 0,
                     (unsigned)esp_get_free_heap_size(),
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
        }
        lv_obj_invalidate(live_panel);
        lv_obj_invalidate(live_panel_bot);
    }

    lv_obj_remove_flag(live_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(live_panel_bot, LV_OBJ_FLAG_HIDDEN);
    atomic_store(&live_cover, true);
    return true;
}

unsigned h225_panel_keys(unsigned ev, bool allow) {
    static int pressed;
    static int64_t when;
    int64_t ms = esp_timer_get_time() / 1000;
    if (ev & 5) {
        muse_state_set_asleep(false);
        muse_state_poke();
    }
    /* When official Settings MENU is already open, let its buttons navigate normally */
    if (muse_menu_is_open()) {
        pressed = 0;
        return ev;
    }
    if (pressed) {
        if (!allow) pressed = -1;
#if CONFIG_MUSE_TDS3_PDM
        if (pressed == 4 && (ev & 1)) {
            atomic_store(&live_cmd, 3);
            pressed = -2;
            return ev & ~15u;
        }
        if (pressed == -2) {
            if (ev & 8) pressed = 0;
            return ev & ~15u;
        }
        if (pressed == 1 && (ev & 4)) pressed = -1;
        if (pressed == 1 && ms - when >= 650 && !(ev & 10)) {
            pressed = 0;
            atomic_store(&live_cmd, 9);
            return (ev & ~15u) | 1u;
        }
#endif
        if (ev & 10) {
            if (pressed > 0) {
                bool longpress = ms - when > 650;
#if CONFIG_MUSE_TDS3_PDM
                if (pressed == 1 && longpress) { pressed = 0; return ev & ~15u; }
#endif
                int choice = pressed == 4 ? (longpress ? 4 : 1) : (longpress ? 3 : 2);
                atomic_store(&live_cmd, choice);
            }
            pressed = 0;
        }
        return ev & ~15u;
    }
    if (!allow) return ev;
    /* Only open official Settings MENU when BOTH orange buttons are pressed together */
    if ((ev & 5) == 5) return (ev & ~3u);
    /* Prevent accidental single-press bottom-right button from opening official MENU even during brief cover reload */
    if (!atomic_load(&live_cover)) {
        if (ev & 4) { pressed = 4; when = ms; return ev & ~15u; }
        if (ev & 1) { pressed = 1; when = ms; return ev & ~15u; }
        return ev;
    }
    if (ev & 4) { pressed = 4; when = ms; return ev & ~15u; }
    if (ev & 1) { pressed = 1; when = ms; return ev & ~15u; }
    return ev;
}
'''
    (main_dir / "live.inc").write_text(clean_live, encoding="utf-8")
    print("  [OK]   Wrote unified clean Horizon v2 live.inc")
    return 0


if __name__ == "__main__":
    sys.exit(main())
