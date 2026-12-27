from pathlib import Path
import shutil
d=Path(__file__).resolve().parent
for n in ['decision.h','bridge.inc']:shutil.copy(d/n,Path('main')/n)
def patch(name,tag,a,b):
 p=Path(name)
 s=p.read_text()
 if tag in s:return
 assert s.count(a)==1,(name,a,s.count(a))
 p.write_text(s.replace(a,b))
patch('main/app.c','"bridge.inc"','static cJSON *on_ws_command(','''#include "muse_state.h"
#include "bridge.inc"
static cJSON *on_ws_command(''')
patch('main/app.c','"horizon.ask"','#if CONFIG_HOMEHUB_BLE_COMMANDS\n    if (ble_commands_handles(command))','''    if(strcmp(command,"horizon.ask")==0){
        const cJSON *v=cJSON_GetObjectItemCaseSensitive(params,"question");
        if(!cJSON_IsString(v)||!hq_text(v->valuestring))
            return command_error("invalid_params","one short question, 30 characters max");
        if(!session_generation||noise_ctrl_session_live()!=noise_ctrl_session_live_of(session_generation))
            return command_error("unavailable","session closed");
        cJSON *pending=cJSON_CreateObject();
        if(!pending||!cJSON_AddBoolToObject(pending,"_async",true)){
            cJSON_Delete(pending);return command_error("out_of_memory","no slot");
        }
        if(!hq_open(request_id,v->valuestring,session_generation,false)){
            cJSON_Delete(pending);return command_error("busy","duplicate or pending question");
        }
        return pending;
    }
#if CONFIG_HOMEHUB_BLE_COMMANDS
    if (ble_commands_handles(command))''')
patch('main/noise_control.cpp','"horizon.ask"','    add_command(commands, "device.health",','''    {
        cJSON *r=cJSON_CreateObject();
        cJSON_AddItemToObject(r,"question",string_param("Traditional Chinese, <=30 characters. No links or secrets."));
        add_command(commands,"horizon.ask","Notify desk. Physical choice: continue_research or skip, expires 45s. Never authorizes purchases or external action. No retry.",r,nullptr);
        cJSON_AddNumberToObject(cJSON_GetObjectItem(commands,"horizon.ask"),"timeout_ms",55000);
    }
    add_command(commands, "device.health",''')
i='components/muse/muse_input.c'
patch(i,'h225_events','        if (own & MUSE_BTN_TALK_PRESS) {','''        extern unsigned h225_events(unsigned,bool);
        extern void h225_finish(void);
        own=h225_events(own,muse_link_state()!=MUSE_LINK_CONFIRM && !muse_local_press_prompting());
        h225_finish();
        if (own & MUSE_BTN_TALK_PRESS) {''')
patch(i,'h225_demo','    if (!strcmp(line, "status")) {','''    if (!strcmp(line,"horizon.test")){
        extern bool h225_demo(void);
        printf("HORIZON TEST %d\\n",h225_demo());fflush(stdout);return true;
    }
    if (!strcmp(line, "status")) {''')
u='components/muse/muse_ui.c'
patch(u,'h225_visible','    passcode_screens_tick();\n    muse_home_bench_tick();','''    passcode_screens_tick();
    {
        extern int h225_read(char *);
        extern void h225_visible(const char *,bool);
        static lv_obj_t *msg;
        static char text[121],line[256];
        static int prior;
        static time_t tick;
        bool safe=face_shown()&&!muse_menu_is_open()&&!muse_passcode_ui_covering()
           &&!muse_passcode_ui_locked_face()&&(!s_pair||lv_obj_has_flag(s_pair,LV_OBJ_FLAG_HIDDEN))
           &&muse_link_state()!=MUSE_LINK_CONFIRM&&!muse_local_press_prompting()
           &&mode==MUSE_MODE_IDLE&&!s_image_dsc.data;
        int q=h225_read(text);
        int view=safe?(q?q:((muse_link_state()==MUSE_LINK_ONLINE&&!s_caption_shown)?3:0)):0;
        if(view&&!msg){
            msg=lv_label_create(lv_layer_top());
            if(msg){
            lv_obj_set_size(msg,320,170);lv_obj_center(msg);
            lv_obj_set_style_bg_color(msg,lv_color_hex(0x102244),0);
            lv_obj_set_style_bg_opa(msg,LV_OPA_COVER,0);
            lv_obj_set_style_text_color(msg,lv_color_hex(0xffe7bb),0);
            lv_obj_set_style_text_align(msg,LV_TEXT_ALIGN_CENTER,0);
            lv_obj_set_style_text_font(msg,caption_font(),0);
            lv_obj_set_style_pad_all(msg,9,0);
            lv_obj_set_style_text_line_space(msg,5,0);
            lv_obj_remove_flag(msg,LV_OBJ_FLAG_CLICKABLE);
            }
        }
        if(!msg)view=0;
        if(msg&&view!=prior)lv_obj_set_flag(msg,LV_OBJ_FLAG_HIDDEN,!view);
        time_t epoch=time(NULL);
        if(view&&(prior!=view||tick!=epoch)){
            tick=epoch;
            if(view==3){
                time_t local=epoch+7*3600;struct tm h;gmtime_r(&local,&h);
                snprintf(line,sizeof(line),"\\nMuse   /   已連線\\n\\n胡志明市   %02d:%02d:%02d\\n臺北   %02d:%02d     東京   %02d:%02d",h.tm_hour,h.tm_min,h.tm_sec,(h.tm_hour+1)%24,h.tm_min,(h.tm_hour+2)%24,h.tm_min);
            }else snprintf(line,sizeof(line),"%s\\n%s\\n\\n右上鍵  繼續查詢\\n右下鍵  略過",view==2?"本機測試":"Muse   /   新通知",text);
            lv_label_set_text_static(msg,line);
        }
        if(view!=prior)ESP_LOGI("desk","HORIZON VIEW %d",view);
        prior=view;h225_visible(text,view==1||view==2);
    }
    muse_home_bench_tick();''')

patch(u,'#include <time.h> /* horizon */','#include "muse_link.h"','#include <time.h> /* horizon */\n#include "muse_local_press.h"\n#include "muse_link.h"')
p=Path(u)
p.write_text(p.read_text().replace('MUSE_LINK_ONLINE&&!s_caption_shown','MUSE_LINK_ONLINE&&(!s_caption_lbl||lv_obj_has_flag(s_caption_lbl,LV_OBJ_FLAG_HIDDEN))&&(!s_reply_lbl||lv_obj_has_flag(s_reply_lbl,LV_OBJ_FLAG_HIDDEN))'))

p=Path(u)
s=p.read_text()
s=s.replace('操作鍵  繼續查詢','右上鍵  繼續查詢').replace('換頁鍵  略過','右下鍵  略過')
p.write_text(s)
p=Path('components/muse/boards/board_tds3_pdm.c')
s=p.read_text().replace('= "IO14",','= "TOP",').replace('= "BOOT",','= "BOTTOM",')
p.write_text(s)
p.write_text(p.read_text().replace('#define DRAW_BUF_LINES 10','#define DRAW_BUF_LINES 3'))
