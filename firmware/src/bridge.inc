#include "decision.h"
static hq_t hq;
static portMUX_TYPE hq_lock=portMUX_INITIALIZER_UNLOCKED;
static char hq_seen[4][81];
static unsigned hq_ring;
static bool hq_demo;
static int64_t hq_now(void){return esp_timer_get_time()/1000;}
static bool hq_open(const char *id,const char *text,uint64_t gen,bool demo){
 if(!id||!*id||strlen(id)>80||!hq_text(text))return false;
 int64_t now=hq_now();
 portENTER_CRITICAL(&hq_lock);
 bool ok=!hq.used;
 if(!demo)for(int i=0;i<4;i++)if(!strcmp(hq_seen[i],id))ok=false;
 if(ok){
 if(!demo)strcpy(hq_seen[hq_ring++%4],id);
 hq=(hq_t){.generation=gen,.expiry=now+45000,.used=true};
 strcpy(hq.id,id);strcpy(hq.text,text);hq_demo=demo;
 }
 portEXIT_CRITICAL(&hq_lock);
 if(ok){muse_state_set_asleep(false);muse_state_poke();}
 return ok;
}
bool h225_demo(void){return hq_open("LOCAL","本機測試：要繼續查詢嗎？",0,true);}
int h225_read(char *out){
 portENTER_CRITICAL(&hq_lock);
 int state=hq.used&&!hq.result?(hq_demo?2:1):0;
 if(state)strcpy(out,hq.text);
 portEXIT_CRITICAL(&hq_lock);
 return state;
}
void h225_visible(const char *text,bool v){
 int64_t now=hq_now();
 portENTER_CRITICAL(&hq_lock);
 if(hq.used){
 v=v&&text&&!strcmp(text,hq.text);
 if(v&&!hq.visible)hq.arm=now+450;
 hq.visible=v;if(!v)hq.down=0;
 }
 portEXIT_CRITICAL(&hq_lock);
}
unsigned h225_events(unsigned ev,bool allow){
 static unsigned releases;
 uint32_t live=noise_ctrl_session_live();
 int64_t now=hq_now();
 portENTER_CRITICAL(&hq_lock);
 bool catch_key=hq.used&&hq.visible&&allow;
 unsigned claimed=ev&releases;
 releases&=~claimed;
 if(catch_key){
 releases|=(ev&5)<<1;claimed|=ev&15;
 }
 hq_step(&hq,catch_key?ev&15:0,now,hq_demo||live==noise_ctrl_session_live_of(hq.generation),allow);
 portEXIT_CRITICAL(&hq_lock);
 return ev&~claimed;
}
void h225_finish(void){
 char id[81];uint64_t gen;bool demo;
 portENTER_CRITICAL(&hq_lock);
 int r=hq.result;
 if(r){gen=hq.generation;strcpy(id,hq.id);demo=hq_demo;hq=(hq_t){0};}
 portEXIT_CRITICAL(&hq_lock);
 if(!r)return;
 ESP_LOGI("horizon","HORIZON DECISION %d LOCAL %d",r,(int)demo);
 if(demo||r==4||noise_ctrl_session_live()!=noise_ctrl_session_live_of(gen))return;
 cJSON *wrapper=cJSON_CreateObject();
 if(!wrapper)return;
 cJSON *payload=cJSON_AddObjectToObject(wrapper,"payload");
 if(!payload||!cJSON_AddBoolToObject(wrapper,"ok",true)||
 !cJSON_AddStringToObject(payload,"reply",r==1?"continue_research":r==2?"skip":"expired")){
 cJSON_Delete(wrapper);return;}
 noise_ctrl_send_command_result(gen,id,wrapper);
}
