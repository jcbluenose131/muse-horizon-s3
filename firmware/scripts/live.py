from pathlib import Path
import shutil
d=Path(__file__).resolve().parent
shutil.copy(d/'live.inc','main/live.inc')
def fix(f,a,b):
 p=Path(f);s=p.read_text()
 if b in s:return
 assert a in s,a
 p.write_text(s.replace(a,b,1))
fix('main/runner.c','static RTC_NOINIT_ATTR uint32_t request;','''static RTC_NOINIT_ATTR uint32_t request;
#include "live.inc"''')
fix('main/runner.c',' request=0;',''' request=0;
 if(!native&&esp_reset_reason()!=ESP_RST_PANIC&&esp_reset_reason()!=ESP_RST_TASK_WDT&&nvs_flash_init()==ESP_OK){
  native=config_setup_complete();
  nvs_flash_deinit();
 }''')
fix('main/connect.h','if(esp_wifi_sta_get_ap_info(&ap)!=ESP_OK){esp_wifi_connect();continue;}','''if(esp_wifi_sta_get_ap_info(&ap)!=ESP_OK){if(!arg)esp_wifi_connect();continue;}
 if(arg&&(esp_get_free_heap_size()<62000||heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)<19000))continue;''')
fix('main/connect.h','if(!esp_sntp_enabled()){','if(!arg&&!esp_sntp_enabled()){')
fix('main/connect.h','if(server_time&&!atomic_load','if(!arg&&server_time&&!atomic_load')
fix('main/live.inc','else if(cmd)key(cmd-1,ms);','''else if(cmd){
 if(warning&&(cmd==2||cmd==3)){warning=0;started=-1;remain=60000LL*focus[preset];}
 else if(page==5&&cmd==3){return_time=ms+12000;}
 else key(cmd-1,ms);
 }''')
f='components/muse/muse_ui.c'
fix(f,'        if(view&&!msg){','''        extern bool h225_panel(bool,bool);
        if(h225_panel(view==3, safe&&!q))view=0;
        if(view&&!msg){''')
fix(f,'    if (update_sleep()) {\n        ask_hidden();','''    if (update_sleep()) {
        extern void h225_visible(const char *,bool);
        h225_visible(NULL,false);
        ask_hidden();''')
fix(f,'    lv_label_set_text(s_pair_hint, muse_lang_menu(s_small ? "Enter on phone" : "Enter it on your phone"));','''    lv_obj_set_style_text_font(s_pair_hint, caption_font(),0);
    lv_label_set_text(s_pair_hint, "請在手機輸入");''')
fix(f,'        const char *shown = muse_lang_menu(code), *shown_hint = muse_lang_menu(hint);','''        const char *shown = muse_lang_menu(code), *shown_hint = muse_lang_menu(hint);
        if(!muse_board->touch)shown_hint=confirm?(muse_link_token_stored()?"短按右下橘鍵一次":"短按右上橘鍵一次"):"請在手機輸入";''')
fix('components/muse/muse_input.c','        h225_finish();','''        h225_finish();
        extern unsigned h225_panel_keys(unsigned,bool);
        own=h225_panel_keys(own,muse_link_state()==MUSE_LINK_ONLINE&&!muse_local_press_prompting());''')
fix('components/muse/muse_input.c','static void check_sleep(void)\n{','''static void check_sleep(void)
{
    if(muse_link_state()==MUSE_LINK_ONLINE&&!muse_state_asleep())return;''')

