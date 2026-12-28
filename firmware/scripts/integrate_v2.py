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

    # 2b. Compile Montserrat 4-bpp Vietnamese fonts (14px & 20px) into muse component (FW-12 + FW-13!)
    muse_cm = SDK_ESP32 / "components/muse/CMakeLists.txt"
    patch_once(
        muse_cm,
        "hv2_vi_fonts",
        '    if(CONFIG_MUSE_UI_LANG_VI)\n        # Montserrat\'s Vietnamese letters, for the menu and the pairing card\n        list(APPEND srcs "fonts/muse_font_vi_12.c" "fonts/muse_font_vi_14.c"\n                         "fonts/muse_font_vi_20.c" "fonts/muse_font_vi_28.c")\n    endif()',
        '    if(CONFIG_MUSE_UI_LANG_VI)\n        # Montserrat\'s Vietnamese letters, for the menu and the pairing card\n        list(APPEND srcs "fonts/muse_font_vi_12.c" "fonts/muse_font_vi_14.c"\n                         "fonts/muse_font_vi_20.c" "fonts/muse_font_vi_28.c")\n    else()\n        # hv2_vi_fonts: enable smooth 4-bpp Vietnamese tone marks (14px & 20px) for Horizon Translate & UI\n        list(APPEND srcs "fonts/muse_font_vi_14.c" "fonts/muse_font_vi_20.c")\n    endif()',
    )

    # 3. Export proportional Latin + Vietnamese + Full-CJK font chains from muse_ui.c
    patch_once(
        ui_c,
        "hv2_caption_font",
        "static const lv_font_t *caption_font(void)",
        "const lv_font_t *hv2_caption_font(void);\nconst lv_font_t *hv2_translate_big_font(void);\nstatic const lv_font_t *caption_font(void)",
    )
    ui_txt = ui_c.read_text(encoding="utf-8")
    v3_font_fn = (
        "\nextern const lv_font_t muse_font_vi_14;\n"
        "extern const lv_font_t muse_font_vi_20;\n"
        "const lv_font_t *hv2_caption_font(void)\n"
        "{\n"
        "    static lv_font_t prop_font, vi14;\n"
        "    if (!prop_font.get_glyph_dsc) {\n"
        "        vi14 = muse_font_vi_14;\n"
        "        vi14.fallback = caption_font();\n"
        "        prop_font = lv_font_montserrat_14;\n"
        "        prop_font.fallback = &vi14;\n"
        "    }\n"
        "    return &prop_font;\n"
        "}\n"
        "const lv_font_t *hv2_translate_big_font(void)\n"
        "{\n"
        "    static lv_font_t big_font, vi20;\n"
        "    if (!big_font.get_glyph_dsc) {\n"
        "        vi20 = muse_font_vi_20;\n"
        "        vi20.fallback = caption_font();\n"
        "        big_font = lv_font_montserrat_20;\n"
        "        big_font.fallback = &vi20;\n"
        "    }\n"
        "    return &big_font;\n"
        "}\n"
        "extern bool noise_ctrl_is_registered(void);\n"
        "bool hv2_muse_is_online(void)\n"
        "{\n"
        "    return muse_link_state() == MUSE_LINK_ONLINE && noise_ctrl_is_registered();\n"
        "}\n"
    )
    old_prop_fn = (
        "\nconst lv_font_t *hv2_caption_font(void)\n"
        "{\n"
        "    static lv_font_t prop_font;\n"
        "    if (!prop_font.get_glyph_dsc) {\n"
        "        prop_font = lv_font_montserrat_14;\n"
        "        prop_font.fallback = caption_font();\n"
        "    }\n"
        "    return &prop_font;\n"
        "}\n"
    )
    old_fn = "\nconst lv_font_t *hv2_caption_font(void)\n{\n    return caption_font();\n}\n"
    old_v32_online = "bool hv2_muse_is_online(void)\n{\n    return muse_link_state() == MUSE_LINK_ONLINE;\n}"
    new_v33_online = "extern bool noise_ctrl_is_registered(void);\nbool hv2_muse_is_online(void)\n{\n    return muse_link_state() == MUSE_LINK_ONLINE && noise_ctrl_is_registered();\n}"
    if "noise_ctrl_is_registered" not in ui_txt:
        if old_v32_online in ui_txt:
            ui_txt = ui_txt.replace(old_v32_online, new_v33_online, 1)
        elif "hv2_translate_big_font(void)\n{" in ui_txt:
            ui_txt += "\n" + new_v33_online + "\n"
        elif old_prop_fn in ui_txt:
            ui_txt = ui_txt.replace(old_prop_fn, v3_font_fn, 1)
        elif old_fn in ui_txt:
            ui_txt = ui_txt.replace(old_fn, v3_font_fn, 1)
        else:
            ui_txt += v3_font_fn
        ui_c.write_text(ui_txt, encoding="utf-8")
        print("  [OK]   Exported hv2_muse_is_online() (v3.3 registered gate) + VN/CJK font chains in muse_ui.c")

    # v3.2 Offline-Resilient Companion Mode: keep Horizon desktop & orange buttons 100% alive
    # even when Meta Cloud VM hibernates overnight (HTTP 502) or Wi-Fi blinks!
    patch_once(
        ui_c,
        "hv2_paired_run",
        "int view=safe?(q?q:((muse_link_state()==MUSE_LINK_ONLINE&&(!s_caption_lbl||lv_obj_has_flag(s_caption_lbl,LV_OBJ_FLAG_HIDDEN))&&(!s_reply_lbl||lv_obj_has_flag(s_reply_lbl,LV_OBJ_FLAG_HIDDEN)))?3:0)):0;",
        "muse_link_state_t hv2_ls=muse_link_state();\n"
        "        bool hv2_paired_run=(hv2_ls==MUSE_LINK_ONLINE||hv2_ls==MUSE_LINK_CONNECTING||hv2_ls==MUSE_LINK_OFFLINE);\n"
        "        int view=safe?(q?q:((hv2_paired_run&&(!s_caption_lbl||lv_obj_has_flag(s_caption_lbl,LV_OBJ_FLAG_HIDDEN))&&(!s_reply_lbl||lv_obj_has_flag(s_reply_lbl,LV_OBJ_FLAG_HIDDEN)))?3:0)):0;",
    )
    patch_once(
        inp_c,
        "hv2_paired_run",
        "own=h225_panel_keys(own,muse_link_state()==MUSE_LINK_ONLINE&&!muse_local_press_prompting());",
        "muse_link_state_t hv2_ls=muse_link_state();\n"
        "        bool hv2_paired_run=(hv2_ls==MUSE_LINK_ONLINE||hv2_ls==MUSE_LINK_CONNECTING||hv2_ls==MUSE_LINK_OFFLINE);\n"
        "        own=h225_panel_keys(own,hv2_paired_run&&!muse_local_press_prompting());",
    )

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

    # 5. Wire new commands + v3.4 Zero-PSRAM TLS RAM yield & stack hardening into main/app.c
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
    # v3.4a: Yield TuanTuan (+23 KiB RAM) & block concurrent weather/market HTTPS during vm_auth_rfsh + bump stack 8K->9K
    patch_once(
        app_c,
        "extern void hv2_net_busy_enter(void);",
        "static void vm_auth_refresh_task(void *arg) {",
        "extern void hv2_net_busy_enter(void);\nextern void hv2_net_busy_leave(void);\nstatic void vm_auth_refresh_task(void *arg) {",
    )
    patch_once(
        app_c,
        "hv2_net_busy_enter(); /* vm_auth_rfsh */",
        '    ESP_LOGI(TAG, "refreshing VM credentials and reconnecting");',
        '    ESP_LOGI(TAG, "refreshing VM credentials and reconnecting");\n'
        '    hv2_net_busy_enter(); /* vm_auth_rfsh */\n'
        '    vTaskDelay(pdMS_TO_TICKS(100)); /* let LVGL release TuanTuan 23 KiB before TLS */',
    )
    patch_once(
        app_c,
        "hv2_net_busy_leave(); /* vm_auth_rfsh */",
        '    if (have_operation_gate) {\n'
        '        operation_gate_give();\n'
        '    }\n'
        '    finish_vm_auth_refresh_task();',
        '    hv2_net_busy_leave(); /* vm_auth_rfsh */\n'
        '    if (have_operation_gate) {\n'
        '        operation_gate_give();\n'
        '    }\n'
        '    finish_vm_auth_refresh_task();',
    )
    patch_once(
        app_c,
        '"vm_auth_rfsh", 9216',
        'xTaskCreate(vm_auth_refresh_task, "vm_auth_rfsh", 8192, NULL, 4, NULL)',
        'xTaskCreate(vm_auth_refresh_task, "vm_auth_rfsh", 9216, NULL, 4, NULL)',
    )
    patch_once(
        app_c,
        "hv2_net_busy_enter(); /* vm_wake */",
        '            ESP_LOGI(TAG, "VM %s unreachable; asking the API to wake it", vm_id);\n'
        '            long retry_after_s = -1;\n'
        '            int rc = vm_api_wake_vm(access, vm_id, &retry_after_s);\n'
        '            if (rc == VM_API_ERR_AUTH && have_operation_gate) {\n'
        '                vm_api_budget_begin(VM_WAKE_BUDGET_MS);\n'
        '                rc = vm_wake_refused_with_gate_held(&access, vm_id, &retry_after_s);\n'
        '                vm_api_budget_end();\n'
        '            }',
        '            ESP_LOGI(TAG, "VM %s unreachable; asking the API to wake it", vm_id);\n'
        '            hv2_net_busy_enter(); /* vm_wake */\n'
        '            vTaskDelay(pdMS_TO_TICKS(100));\n'
        '            long retry_after_s = -1;\n'
        '            int rc = vm_api_wake_vm(access, vm_id, &retry_after_s);\n'
        '            if (rc == VM_API_ERR_AUTH && have_operation_gate) {\n'
        '                vm_api_budget_begin(VM_WAKE_BUDGET_MS);\n'
        '                rc = vm_wake_refused_with_gate_held(&access, vm_id, &retry_after_s);\n'
        '                vm_api_budget_end();\n'
        '            }\n'
        '            hv2_net_busy_leave();',
    )

    # 5b. v3.4b: KILL Codex legacy panic-trapdoor in main/runner.c!
    # Previously, ANY single ESP_RST_PANIC/TASK_WDT caused horizon_boot() to skip config_setup_complete()
    # and trap the paired board forever in Codex's old Muse-less Sun-Horizon desktop()!
    runner_c = main_dir / "runner.c"
    patch_once(
        runner_c,
        "/* hv2_no_panic_trapdoor */",
        "if(!native&&esp_reset_reason()!=ESP_RST_PANIC&&esp_reset_reason()!=ESP_RST_TASK_WDT&&nvs_flash_init()==ESP_OK){",
        "/* hv2_no_panic_trapdoor */ if(!native&&nvs_flash_init()==ESP_OK){",
    )

    # 5c. v3.4c: Enforce CONFIG_ESP32S3_DATA_CACHE_32KB=y on build sdkconfigs!
    # ESP-IDF v6.0.3 + DATA_CACHE_16KB adds 0x3C000000..0x3C004000 (16 KiB) to heap, which lies
    # outside esp_ptr_in_dram() -> ANY FreeRTOS task stack allocated there immediately crashes in
    # spi_flash_disable_interrupts_caches_and_other_cpu (cache_utils.c:126) on the first NVS op!
    for bdir in ("build-muse-tds3-pdm", "build-225-pdm"):
        sc = SDK_ESP32 / bdir / "sdkconfig"
        if sc.exists():
            stxt = sc.read_text(encoding="utf-8")
            if "CONFIG_ESP32S3_DATA_CACHE_16KB=y" in stxt:
                stxt = stxt.replace("CONFIG_ESP32S3_DATA_CACHE_16KB=y", "# CONFIG_ESP32S3_DATA_CACHE_16KB is not set")
                stxt = stxt.replace("# CONFIG_ESP32S3_DATA_CACHE_32KB is not set", "CONFIG_ESP32S3_DATA_CACHE_32KB=y")
                sc.write_text(stxt, encoding="utf-8")
                print(f"  [OK]   Switched {bdir}/sdkconfig DATA_CACHE 16KB -> 32KB (eliminates 0x3C000000 NVS assert)")

    # 6. Register new commands in main/noise_control.cpp + v3.3 Zero-PSRAM INBOUND_IN_PLACE (-30 KiB RAM!)
    nc_cpp = main_dir / "noise_control.cpp"
    patch_once(
        nc_cpp,
        "CONFIG_MUSE_BOARD_TDS3_PDM",
        "#if SMALL_CONTROL_SESSION && (CONFIG_MUSE_BOARD_M5STACK_CARDPUTER_ADV || \\\n"
        "                              CONFIG_MUSE_BOARD_M5STACK_CARDPUTER_V11 || \\\n"
        "                              CONFIG_MUSE_BOARD_AI_PASSPORT)",
        "#if SMALL_CONTROL_SESSION && (CONFIG_MUSE_BOARD_M5STACK_CARDPUTER_ADV || \\\n"
        "                              CONFIG_MUSE_BOARD_M5STACK_CARDPUTER_V11 || \\\n"
        "                              CONFIG_MUSE_BOARD_AI_PASSPORT || \\\n"
        "                              CONFIG_MUSE_BOARD_TDS3_PDM)",
    )
    patch_once(
        nc_cpp,
        "CONFIG_MUSE_BOARD_AI_PASSPORT || CONFIG_MUSE_BOARD_TDS3_PDM",
        "#if INBOUND_IN_PLACE && CONFIG_MUSE_BOARD_AI_PASSPORT",
        "#if INBOUND_IN_PLACE && (CONFIG_MUSE_BOARD_AI_PASSPORT || CONFIG_MUSE_BOARD_TDS3_PDM)",
    )
    patch_once(
        nc_cpp,
        "noise_ctrl_is_registered",
        'extern "C" bool noise_ctrl_is_connected(void) {\n    return s_connected;\n}',
        'extern "C" bool noise_ctrl_is_connected(void) {\n    return s_connected;\n}\n\n'
        'extern "C" bool noise_ctrl_is_registered(void) {\n    return s_connected && s_register_acked;\n}',
    )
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
        '"horizon.space.get"',
        '    add_command(commands, "device.health",',
        '''    {
        cJSON *o=cJSON_CreateObject();
        cJSON_AddItemToObject(o,"slot",string_param("Optional slot 0..2; omit to read all active slots and checked states"));
        add_command(commands,"horizon.space.get","Read current Space slots including locally toggled checklist checked states and cursor.",nullptr,o);
    }
    add_command(commands, "device.health",''',
    )
    patch_once(
        nc_cpp,
        '"horizon.market.set"',
        '    add_command(commands, "device.health",',
        '''    {
        cJSON *r=cJSON_CreateObject(),*o=cJSON_CreateObject();
        cJSON_AddItemToObject(r,"tickers",string_param("Comma-separated 1..4 TradingView tickers e.g. TWSE:2330,TVC:GOLD,FX_IDC:USDTWD,BITSTAMP:BTCUSD"));
        cJSON_AddItemToObject(o,"labels",string_param("Optional comma-separated Traditional Chinese display labels"));
        add_command(commands,"horizon.market.set","Update the 4 live TradingView financial/commodity tickers displayed on Page 2 (persisted in NVS).",r,o);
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

    # 7b. Patch main/desk.h for 5-strip 320x34 I4 canvases (5 x 5.37 KiB, 100% fragmentation-proof!)
    #     and accurate 11-page indicator (01 / 11 .. 11 / 11).
    desk_h = main_dir / "desk.h"
    ds = desk_h.read_text(encoding="utf-8")
    if "fb_s[5]" not in ds:
        # Handle either fresh desk.h or previously 2-strip patched desk.h cleanly (keep fb for unlinked runner.c!)
        ds = ds.replace("static uint8_t *fb, *fb_bot;", "static uint8_t *fb, *fb_s[5]; static int hv2_disp_page;")
        ds = ds.replace("static uint8_t *fb;", "static uint8_t *fb, *fb_s[5]; static int hv2_disp_page;")
        ds = ds.replace(
            "uint8_t *v=(y<85||!fb_bot)?&fb[160*y+x/2]:&fb_bot[160*(y-85)+x/2];int a=colorindex(c);",
            "uint8_t *st=fb_s[0]?fb_s[y/34]:NULL;uint8_t *v=st?&st[160*(y%34)+x/2]:(fb?&fb[160*y+x/2]:NULL);if(!v)return;int a=colorindex(c);",
        )
        ds = ds.replace(
            "uint8_t *v=&fb[160*y+x/2];int a=colorindex(c);",
            "uint8_t *st=fb_s[0]?fb_s[y/34]:NULL;uint8_t *v=st?&st[160*(y%34)+x/2]:(fb?&fb[160*y+x/2]:NULL);if(!v)return;int a=colorindex(c);",
        )
        ds = ds.replace(
            "if(fb){memset(fb,0,fb_bot?13600:27200);}\n if(fb_bot){memset(fb_bot,0,13600);}",
            "if(fb_s[0]){for(int si=0;si<5;si++){if(fb_s[si])memset(fb_s[si],0,5440);}}else if(fb){memset(fb,0,27200);}",
        )
        ds = ds.replace(
            "memset(fb,0,27200);",
            "if(fb_s[0]){for(int si=0;si<5;si++){if(fb_s[si])memset(fb_s[si],0,5440);}}else if(fb){memset(fb,0,27200);}",
        )
        ds = ds.replace(
            'snprintf(s,64,"%02d / 12",page+1);',
            'snprintf(s,64,"%02d / 10",hv2_disp_page>0?hv2_disp_page:(page+1));',
        )
        desk_h.write_text(ds, encoding="utf-8")
        print("  [OK]   Patched desk.h (5-strip 320x34 I4 + 10-page counter)")
    else:
        if '"%02d / 11"' in ds:
            ds = ds.replace('"%02d / 11"', '"%02d / 10"')
            desk_h.write_text(ds, encoding="utf-8")
            print("  [OK]   Updated desk.h page denominator to / 10")
        else:
            print("  [SKIP] desk.h already has 5-strip fb_s[5]")

    # 8. Write clean unified main/live.inc (v3.0: 10-page companion layout, double-click Prev Page,
    #    autonomous TradingView market task, dynamic Bridge hide, 5-strip I4 + 4-strip TuanTuan!)
    clean_live = r'''/* Horizon v3.0 Linked Mode: Ultra-Fragmentation-Proof Companion Engine (0-PSRAM Safe)
 *   - Page 0 (Home): 4 x 5.78 KiB TuanTuan + Date/Temp/Humid + Live Chat Marquee (FW-14)
 *   - Page 1: Bilingual Translate (20px 4-bpp Vietnamese + CJK, FW-12+13)
 *   - Page 2: Autonomous TradingView Financial Market (customizable via horizon.market.set, FW-11)
 *   - Page 3: Muse Space (3 independent NVS slots: kpi/bars/spark/list, FW-01..10)
 *   - Pages 4..9: Sunrise, Weather, Flip Clock, Pomodoro, Stopwatch, World Meeting (5 x 5.37 KiB I4)
 *   - Page 10: Smart Home Bridge (dynamically hidden from rotation when 0 devices enrolled!)
 *   - Global Bottom-Right Double-Click (<280ms) = Previous Page (or List Previous Item)!
 */
#include "lvgl.h"
#include "config_store.h"
#include "flags.inc"
#include "horizon_v2_rt.h"

extern void muse_state_set_asleep(bool asleep);
extern void muse_state_poke(void);
extern bool muse_menu_is_open(void);

/* Export thin I4 drawing helpers for horizon_v2_rt.c */
void hv2_i4_clear(void) {
    for (int i = 0; i < 5; i++) if (fb_s[i]) memset(fb_s[i], 0, 5440);
}
void hv2_i4_box(int x, int y, int w, int h, int color) { if (fb_s[0]) box(x, y, w, h, color); }
void hv2_i4_label(int x, int y, int sz, int color, const char *s) { if (fb_s[0]) label(x, y, sz, color, s); }
void hv2_i4_line(int x0, int y0, int x1, int y1, int color) {
    if (!fb_s[0]) return;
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
/* v3.1 Bulletproof 2-button state machine (zero missed double-clicks, instant-hold Home!) */
static atomic_bool  s_bot_down;
static atomic_llong s_bot_pending_ms;
static atomic_bool  s_top_down;
static atomic_llong s_top_pending_ms;
static lv_obj_t *live_strips[5];
static uint8_t *indexed_s[5];
static atomic_bool meteo_active;
static bool s_sntp_started_v2;
static int64_t refresh225 = 5500;
static int64_t return_time;
static int64_t live_paint;
static int s_last_logged_page = -1;
/* Streamlined v3.0 page map (top-4 most used pages adjacent; Bridge hidden when 0 enrolled!):
 *   0=Companion Home (TuanTuan+Info+Marquee Chat), 1=Translate(20px VN/JP/EN),
 *   2=TradingView Market, 3=Muse Space(3 slots), 4=Sunrise, 5=Weather,
 *   6=Flip Clock, 7=Pomodoro, 8=Stopwatch, 9=Meeting, 10=Bridge(dynamic)
 */
static int v2_page = 0;
static const int k_desk_map[11] = { -1, -1, -1, -1, 0, 1, 6, 3, 4, 7, -1 };
#define V2_MAX_PAGES 11

static int v2_active_pages(void) {
    return hv2_bridge_count() > 0 ? 11 : 10;
}

static void ensure_sntp_started(void) {
    if (s_sntp_started_v2 || time(NULL) > 1700000000) return;
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return;
    if (!esp_sntp_enabled()) {
        esp_sntp_config_t cf = ESP_NETIF_SNTP_DEFAULT_CONFIG("time.google.com");
        cf.sync_cb = horizon_time_synced;
        if (esp_netif_sntp_init(&cf) == ESP_OK) {
            s_sntp_started_v2 = true;
            ESP_LOGI(TAG, "HORIZON SNTP STARTED");
        }
    } else {
        s_sntp_started_v2 = true;
    }
}

static void wx225(void *arg) {
    int count = 0;
    response = malloc(3072);
    if (response) {
        char url[256] = "https://api.open-meteo.com/v1/forecast?latitude=10.82,25.03,35.68&longitude=106.63,121.57,139.69&current=temperature_2m,relative_humidity_2m,weather_code";
        used = 0; response[0] = 0; server_time = 0;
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
            if (server_time > 1700000000 && time(NULL) < 1700000000) {
                struct timeval tv = { .tv_sec = server_time };
                if (settimeofday(&tv, NULL) == 0) {
                    ESP_LOGI(TAG, "HORIZON HTTPS_TIME %lld", (long long)server_time);
                }
            }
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
    ESP_LOGI(TAG, "HORIZON WEATHER %d T=%d,%d,%d", count, report[0].temp, report[1].temp, report[2].temp);
    if (count == 0) {
        refresh225 = esp_timer_get_time() / 1000 + 12000;
    }
    atomic_store(&meteo_active, false);
    vTaskDelete(NULL);
}

static void mkt225(void *arg) {
    hv2_market_fetch_sync();
    atomic_store(&meteo_active, false);
    vTaskDelete(NULL);
}

static void free_i4_panel(void) {
    hv2_bind_i4_strips(NULL);
    for (int i = 0; i < 5; i++) {
        if (live_strips[i]) { lv_image_set_src(live_strips[i], NULL); lv_obj_delete(live_strips[i]); live_strips[i] = NULL; }
        if (indexed_s[i]) { free(indexed_s[i]); indexed_s[i] = NULL; }
        fb_s[i] = NULL;
    }
}

static void set_i4_default_palette(void) {
    if (!live_strips[0]) return;
    for (int i = 0; i < 16; i++) {
        lv_color32_t c = { .red = pal[i] >> 16, .green = pal[i] >> 8, .blue = pal[i], .alpha = 255 };
        for (int s = 0; s < 5; s++) {
            if (live_strips[s]) lv_canvas_set_palette(live_strips[s], i, c);
        }
    }
}

static void log_page_ok(int pg, const char *kind, bool forced) {
    if (!forced && pg == s_last_logged_page) return;
    s_last_logged_page = pg;
    int wxc = (report[0].at > 0) + (report[1].at > 0) + (report[2].at > 0);
    ESP_LOGI(TAG, "HV2_PAGE_OK page=%d kind=%s clock=%d wx=%d free=%u largest=%u",
             pg, kind, (int)(time(NULL) > 1700000000), wxc,
             (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
}

bool h225_panel(bool idle, bool available) {
    hv2_init_once();
    ensure_sntp_started();
    int64_t ms = esp_timer_get_time() / 1000;

    /* Flush pending bottom-right single-click ONLY when finger is NOT holding down for 2nd click! */
    int64_t bpend = atomic_load(&s_bot_pending_ms);
    if (bpend > 0 && !atomic_load(&s_bot_down) && ms - bpend >= 340) {
        if (atomic_compare_exchange_strong(&s_bot_pending_ms, &bpend, 0)) {
            atomic_store(&live_cmd, 1);
        }
    }
    int64_t tpend = atomic_load(&s_top_pending_ms);
    if (tpend > 0 && !atomic_load(&s_top_down) && ms - tpend >= 320) {
        if (atomic_compare_exchange_strong(&s_top_pending_ms, &tpend, 0)) {
            atomic_store(&live_cmd, 2);
        }
    }

    int cmd = atomic_exchange(&live_cmd, 0);
    int total_pages = v2_active_pages();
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
            /* Bottom long press -> Companion Home (Page 0) */
            v2_page = 0;
            hv2_tt_event(TT_STATE_WAKE, 2000, TT_STATE_IDLE);
        } else if (cmd == 1) {
            /* Bottom single-click: in Space LIST move down until last item, else Next page */
            if (v2_page == 3 && hv2_space_step_bottom(+1)) {
                /* consumed: next item */
            } else {
                v2_page = (v2_page + 1) % total_pages;
                if (v2_page == 0 && !hv2_has_tuantuan()) v2_page = 1;
            }
        } else if (cmd == 5) {
            /* FW-01: Bottom double-click -> in Space LIST move UP (or Prev page at item 0), else Prev page! */
            if (v2_page == 3 && hv2_space_step_bottom(-1)) {
                /* consumed: previous item */
            } else {
                v2_page = (v2_page - 1 + total_pages) % total_pages;
                if (v2_page == 0 && !hv2_has_tuantuan()) v2_page = total_pages - 1;
            }
        } else if (v2_page == 0) {
            if (cmd == 2) { place = (place + 1) % 3; hv2_tt_event(TT_STATE_WAKE, 1500, TT_STATE_IDLE); }
            else if (cmd == 3) { v2_page = 3; } /* Top long on Home -> direct jump to Muse Space! */
        } else if (v2_page == 1) {
            hv2_translate_key(cmd);
        } else if (v2_page == 2) {
            hv2_market_key(cmd);
        } else if (v2_page == 3) {
            hv2_space_key(cmd);
        } else if (v2_page == 10) {
            hv2_bridge_key(cmd);
        } else if (v2_page >= 4 && v2_page <= 9) {
            page = k_desk_map[v2_page];
            key(cmd - 1, ms);
        }
    }

    if (!available || !idle || ms < return_time || hv2_needs_ram_yield()) {
        hv2_tt_home_hide();
        hv2_lv_page_hide();
        for (int i = 0; i < 5; i++) if (live_strips[i]) lv_obj_add_flag(live_strips[i], LV_OBJ_FLAG_HIDDEN);
        if (hv2_needs_ram_yield()) free_i4_panel();
        atomic_store(&live_cover, false);
        return false;
    }

    if (atomic_load(&meteo_active)) return false;

    /* v3.4: When SDK vm_auth_rfsh / vm_wake runs TLS, yield heavy 23 KiB canvas strips (Page 0 / I4)
     * and defer weather/market HTTPS so two TLS stacks never collide, while keeping LVGL Pages 1/2/3/10 live! */
    bool net_busy = hv2_net_is_busy();
    if (net_busy) {
        hv2_tt_home_hide();
        free_i4_panel();
    }

    /* Background HTTPS tasks (weather + TradingView market) cleanly borrow visual RAM */
    if (!net_busy && ms >= refresh225 && !warning && due_first(time(NULL)) < 0 && !cmd) {
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
            refresh225 = ms + 1200000;
            atomic_store(&live_cover, false);
            hv2_tt_home_hide();
            hv2_lv_page_hide();
            free_i4_panel();
            if (esp_get_free_heap_size() > 54000) {
                atomic_store(&meteo_active, true);
                if (xTaskCreate(wx225, "meteo", 8192, NULL, 2, NULL) != pdPASS) {
                    atomic_store(&meteo_active, false);
                    refresh225 = ms + 10000;
                }
            } else {
                refresh225 = ms + 10000;
            }
            return false;
        } else {
            refresh225 = ms + 3000;
        }
    }

    if (!net_busy && hv2_market_wants_fetch(ms) && !warning && due_first(time(NULL)) < 0 && !cmd) {
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
            atomic_store(&live_cover, false);
            hv2_tt_home_hide();
            hv2_lv_page_hide();
            free_i4_panel();
            if (esp_get_free_heap_size() > 46000) {
                hv2_market_mark_dispatched();
                atomic_store(&meteo_active, true);
                if (xTaskCreate(mkt225, "mkt", 8192, NULL, 2, NULL) != pdPASS) {
                    atomic_store(&meteo_active, false);
                }
            }
            return false;
        }
    }

    bool jumped = false;
    { int jp = hv2_take_jump_page(); if (jp >= 0 && jp < V2_MAX_PAGES) { v2_page = jp; jumped = true; } }
    bool want_crle = hv2_crle_wants_screen();
    bool need_i4 = hv2_crle_wants_i4_bind();

    /* Route A: Default Page 0 -> Unified Companion Home (TuanTuan + Date/Temp/Humid + Live Marquee Chat!) */
    if (v2_page == 0 && hv2_has_tuantuan() && !need_i4) {
        if (net_busy) { atomic_store(&live_cover, false); return false; }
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
            log_page_ok(0, "TT", jumped || cmd != 0);
            atomic_store(&live_cover, true);
            return true;
        }
    }

    /* Route B: Pages 1(Translate), 2(Market), 3(Space), 10(Bridge) -> Proportional VN+CJK LVGL */
    if ((v2_page == 1 || v2_page == 2 || v2_page == 3 || v2_page == 10) && !need_i4) {
        hv2_tt_home_hide();
        free_i4_panel();
        bool force_lv = jumped || cmd != 0;
        bool ok = (v2_page == 1) ? hv2_lv_translate_tick(ms, force_lv)
                : (v2_page == 2) ? hv2_lv_market_tick(ms, time(NULL), force_lv)
                : (v2_page == 3) ? hv2_lv_space_tick(ms, time(NULL), force_lv)
                                 : hv2_lv_bridge_tick(ms, force_lv);
        if (ok) {
            log_page_ok(v2_page, "LVGL", force_lv);
            atomic_store(&live_cover, true);
            return true;
        }
    }

    /* Route C: Pages 4..9 or active HTML RLE -> 5 x 320x34 I4 Strips (5.37 KiB each, 0-fragmentation!) */
    if (net_busy) { atomic_store(&live_cover, false); return false; }
    hv2_tt_home_hide();
    hv2_lv_page_hide();
    if (!live_strips[0]) {
        size_t ssz = 64 + 5440; /* 5,504 B per 320x34 strip */
        if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < ssz + 128 ||
            esp_get_free_heap_size() < 34000) {
            ESP_LOGW(TAG, "I4 STRIP WAIT FREE=%u LARGEST=%u",
                     (unsigned)esp_get_free_heap_size(),
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
            return false;
        }
        bool ok = true;
        for (int i = 0; i < 5; i++) {
            indexed_s[i] = heap_caps_calloc(1, ssz, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            if (!indexed_s[i]) { ok = false; break; }
            live_strips[i] = lv_canvas_create(lv_layer_top());
            if (!live_strips[i]) { ok = false; break; }
            fb_s[i] = indexed_s[i] + 64;
            lv_canvas_set_buffer(live_strips[i], indexed_s[i], 320, 34, LV_COLOR_FORMAT_I4);
            lv_obj_set_pos(live_strips[i], 0, i * 34);
            lv_obj_remove_flag(live_strips[i], LV_OBJ_FLAG_CLICKABLE);
            lv_obj_move_foreground(live_strips[i]);
        }
        if (!ok) { free_i4_panel(); return false; }
        hv2_bind_i4_strips(fb_s);
        set_i4_default_palette();
        ESP_LOGI(TAG, "HORIZON 5-STRIP CANVAS OK FREE=%u LARGEST=%u",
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
        if (hv2_crle_render_into(fb_s[0], cpal)) {
            for (int i = 0; i < 16; i++) {
                lv_color32_t c = { .red = cpal[i] >> 16, .green = cpal[i] >> 8, .blue = cpal[i], .alpha = 255 };
                for (int s = 0; s < 5; s++) lv_canvas_set_palette(live_strips[s], i, c);
            }
            for (int s = 0; s < 5; s++) lv_obj_invalidate(live_strips[s]);
        }
    } else if (jumped || cmd || ms - live_paint >= (v2_page == 6 && ms - flip_start < 700 ? 65 : 500)) {
        live_paint = ms;
        set_i4_default_palette();
        time_t current = time(NULL);
        shown = due_first(current); displayed = shown >= 0 ? peek225(shown) : 0;
        page = (v2_page >= 4 && v2_page <= 9) ? k_desk_map[v2_page] : 0;
        hv2_disp_page = v2_page + 1;
        portENTER_CRITICAL(&wx_lock); memcpy(wx, report, sizeof wx); portEXIT_CRITICAL(&wx_lock);
        desk_render(ms, current);
        if (panorama) {
            for (int y = 0; y < 143; y++) {
                int col = colorindex(skyrow[y]);
                uint8_t *row = fb_s[y / 34] + (y % 34) * 160;
                for (int i = 0; i < 160; i++) {
                    int b = row[i];
                    if (!(b & 240)) b |= col << 4;
                    if (!(b & 15)) b |= col;
                    row[i] = b;
                }
            }
        }
        flags_draw(current);
        log_page_ok(v2_page, "I4", jumped || cmd != 0);
        for (int s = 0; s < 5; s++) lv_obj_invalidate(live_strips[s]);
    }

    for (int s = 0; s < 5; s++) lv_obj_remove_flag(live_strips[s], LV_OBJ_FLAG_HIDDEN);
    atomic_store(&live_cover, true);
    return true;
}

unsigned h225_panel_keys(unsigned ev, bool allow) {
    /* v3.1 Bulletproof Global 2-Button State Machine:
     *   - Bottom-Right (ev 4/8) = 100% GLOBAL NAVIGATION on EVERY page:
     *       * Single-click  -> Next Page (or List Next Item)
     *       * Double-click  -> INSTANT on 2nd press-down (<=420ms) -> Prev Page (or List Prev Item)!
     *       * Hold >=600ms  -> INSTANT while held -> Companion Home (Page 0)!
     *   - Top-Right (ev 1/2) = 100% PAGE ACTION:
     *       * Short-click   -> Page primary action (Check / Refresh Market / Switch Lang / Start-Pause)
     *       * Double-click  -> On Page 3 (Muse Space w/ >1 slots) -> Switch Slot 0/1/2!
     *       * Hold >=650ms  -> Secondary action (Home->Space, Space->Privacy, Timer->Reset, PDM->PTT)
     *   - Both Buttons together -> Official Settings MENU (brightness, etc.)
     */
    static int pressed;        /* 0=idle, 1=top, 4=bot, -1=cancelled, -2=pdm combo, -3=swallow release */
    static int64_t when;
    int64_t ms = esp_timer_get_time() / 1000;
    if (ev & 5) {
        muse_state_set_asleep(false);
        muse_state_poke();
    }
    if (muse_menu_is_open()) {
        pressed = 0;
        atomic_store(&s_bot_down, false);
        atomic_store(&s_top_down, false);
        atomic_store(&s_bot_pending_ms, 0);
        atomic_store(&s_top_pending_ms, 0);
        return ev;
    }

    if (pressed) {
        if (!allow) pressed = -1;
        /* Both buttons pressed within 150ms -> open official Settings MENU! */
        if ((pressed == 4 && (ev & 1) && ms - when <= 150) ||
            (pressed == 1 && (ev & 4) && ms - when <= 150)) {
            pressed = 0;
            atomic_store(&s_bot_down, false);
            atomic_store(&s_top_down, false);
            atomic_store(&s_bot_pending_ms, 0);
            atomic_store(&s_top_pending_ms, 0);
            return (ev & ~3u) | 4u; /* pass AUX press cleanly to MENU */
        }
#if CONFIG_MUSE_TDS3_PDM
        if (pressed == 4 && (ev & 1)) {
            atomic_store(&live_cmd, 3);
            pressed = -2;
            return ev & ~15u;
        }
        if (pressed == -2) {
            if (ev & 8) { pressed = 0; atomic_store(&s_bot_down, false); }
            return ev & ~15u;
        }
        if (pressed == 1 && (ev & 4)) pressed = -1;
        if (pressed == 1 && ms - when >= 650 && !(ev & 10)) {
            pressed = 0;
            atomic_store(&s_top_down, false);
            atomic_store(&live_cmd, 9);
            return (ev & ~15u) | 1u;
        }
#endif
        /* INSTANT-HOLD triggers while button is still held down (immediate visual feedback!) */
        if (pressed == 4 && ms - when >= 600 && !(ev & 8)) {
            atomic_store(&s_bot_pending_ms, 0);
            atomic_store(&live_cmd, 4); /* INSTANT Home! */
            pressed = -3;               /* swallow matching release */
            return ev & ~15u;
        }
#if !CONFIG_MUSE_TDS3_PDM
        if (pressed == 1 && ms - when >= 650 && !(ev & 2)) {
            atomic_store(&s_top_pending_ms, 0);
            atomic_store(&live_cmd, 3); /* INSTANT Top-Long! */
            pressed = -3;               /* swallow matching release */
            return ev & ~15u;
        }
#endif
        if (ev & 10) {
            if (ev & 8) atomic_store(&s_bot_down, false);
            if (ev & 2) atomic_store(&s_top_down, false);
            if (pressed == 4) {
                /* Short bottom release: arm 340ms window for possible 2nd press (double-click) */
                atomic_store(&s_bot_pending_ms, ms);
            } else if (pressed == 1) {
                /* Short top release: on Page 3 w/ multiple slots allow double-click slot switch; else instant! */
                if (v2_page == 3 && hv2_space_has_multi_slots()) {
                    atomic_store(&s_top_pending_ms, ms);
                } else {
                    atomic_store(&live_cmd, 2);
                }
            }
            pressed = 0;
        }
        return ev & ~15u;
    }

    if (!allow) return ev;
    if ((ev & 5) == 5) {
        atomic_store(&s_bot_pending_ms, 0);
        atomic_store(&s_top_pending_ms, 0);
        return (ev & ~3u);
    }

    /* Bottom-Right Press-Down (ev & 4) */
    if (ev & 4) {
        atomic_store(&s_bot_down, true);
        int64_t prev = atomic_exchange(&s_bot_pending_ms, 0);
        if (prev > 0 && ms - prev <= 420) {
            /* INSTANT PRESS-DOWN DOUBLE-CLICK -> Prev Page / Prev Item! */
            atomic_store(&live_cmd, 5);
            pressed = -3; /* swallow release of 2nd click */
            return ev & ~15u;
        }
        pressed = 4;
        when = ms;
        return ev & ~15u;
    }

    /* Top-Right Press-Down (ev & 1) */
    if (ev & 1) {
        atomic_store(&s_top_down, true);
        int64_t prev = atomic_exchange(&s_top_pending_ms, 0);
        if (prev > 0 && ms - prev <= 400 && v2_page == 3) {
            /* INSTANT TOP DOUBLE-CLICK on Muse Space -> Switch Slot! */
            atomic_store(&live_cmd, 6);
            pressed = -3;
            return ev & ~15u;
        }
        pressed = 1;
        when = ms;
        return ev & ~15u;
    }
    return ev;
}
'''
    (main_dir / "live.inc").write_text(clean_live, encoding="utf-8")
    print("  [OK]   Wrote unified clean Horizon v3.0 live.inc")
    return 0


if __name__ == "__main__":
    sys.exit(main())
