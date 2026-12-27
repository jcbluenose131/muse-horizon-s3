from pathlib import Path
import shutil
shutil.copy(Path(__file__).with_name('flags.inc'),'main/flags.inc')
def edit(path,tag,a,b):
 p=Path(path);s=p.read_text()
 if tag in s:return
 assert s.count(a)==1,a
 p.write_text(s.replace(a,b))
edit('main/live.inc','flags.inc','#include "config_store.h"','''#include "config_store.h"
#include "flags.inc"''')
edit('main/live.inc','load225();',' if(cmd==9)',''' load225();
 static int shown=-1;
 static uint32_t displayed;
 if(cmd==2&&shown>=0){
  flag225('A'+shown,0,displayed);cmd=0;
 }
 if(cmd==9)''')
edit('main/live.inc','flags_draw(','  lv_obj_invalidate(live_panel);','''  time_t current=time(NULL);
  shown=due_first(current);displayed=shown>=0?peek225(shown):0;
  flags_draw(current);
  static int64_t next_log;
  if(ms>=next_log||cmd){
   next_log=ms+30000;
   ESP_LOGI(TAG,"HORIZON PANEL %d CLOCK %d WX %d%d%d FREE %u LARGEST %u",page,current>1700000000,wx[0].at>0,wx[1].at>0,wx[2].at>0,(unsigned)esp_get_free_heap_size(),(unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
  }
  lv_obj_invalidate(live_panel);''')
edit('main/app.c','"horizon.flag"','    if(strcmp(command,"horizon.ask")==0){','''    if(strcmp(command,"horizon.flag")==0){
        extern int flag225(char,uint32_t,uint32_t);
        extern uint32_t peek225(int);
        const char *op=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params,"entry"));
        if(!op||!session_generation||noise_ctrl_session_live()!=noise_ctrl_session_live_of(session_generation))
            return command_error("invalid_params","entry and live session required");
        time_t now=time(NULL);
        if(now<1700000000)return command_error("unavailable","clock not ready");
        if(strcmp(op,"list")){
            if(op[0]<'A'||op[0]>'D'||op[1]!='='||!op[2]||strlen(op)>12||strspn(op+2,"0123456789")!=strlen(op+2))
                return command_error("invalid_params","A=epoch_seconds or A=0");
            int i=op[0]-'A';
            unsigned long long v=strtoull(op+2,NULL,10);
            uint32_t prev=peek225(i);
            if(v&&(v<=now||v>now+31*86400))return command_error("range","future within 31 days");
            if(prev!=v&&!flag225(op[0],v,prev))return command_error("busy","not saved");
            ESP_LOGI("desk","HORIZON FLAG %d",i);
        }
        cJSON *r=cJSON_CreateObject();if(!r)return NULL;
        cJSON_AddBoolToObject(r,"ok",true);
        cJSON *p=cJSON_AddObjectToObject(r,"payload");
        if(!p){cJSON_Delete(r);return NULL;}
        cJSON_AddNumberToObject(p,"now",now);
        for(int i=0;i<4;i++){char k[]={'A'+i,0};cJSON_AddNumberToObject(p,k,peek225(i));}
        return r;
    }
    if(strcmp(command,"horizon.ask")==0){''')
edit('main/noise_control.cpp','"horizon.flag"','    add_command(commands, "device.health",','''    {
        cJSON *r=cJSON_CreateObject();
        cJSON_AddItemToObject(r,"entry",string_param("list or A=UTC_UNIX_SECONDS or A=0 to cancel; A through D"));
        add_command(commands,"horizon.flag","Local visual reminder on desk only. First list, use empty slot. Set only on explicit request. Confirm before replacing/cancelling. Future within 31 days. Return slot/time.",r,nullptr);
    }
    add_command(commands, "device.health",''')
edit('main/bridge.inc','HORIZON EDGE',' unsigned claimed=ev&releases;', ' unsigned claimed=ev&releases;')
p=Path("main/bridge.inc")
s=p.read_text()
if 'HORIZON EDGE' not in s:p.write_text(s.replace(' return ev&~claimed;', ' if(ev&&catch_key)ESP_LOGI("desk","HORIZON EDGE %u",ev&15);\n return ev&~claimed;'))

