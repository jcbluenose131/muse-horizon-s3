/* Four named slots. Clock is UTC. No network or private message content stored. */
#include <stdlib.h>
#include <stdatomic.h>
static _Atomic uint32_t due225[4];
static bool flags_ready;
static void load225(void){
 if(flags_ready)return;
 nvs_handle_t h;
 if(nvs_open("deskflags",NVS_READWRITE,&h)!=ESP_OK)return;
 for(int i=0;i<4;i++){
  uint32_t v=0;char k[]={'A'+i,0};
  esp_err_t e=nvs_get_u32(h,k,&v);
  if(e!=ESP_OK&&e!=ESP_ERR_NVS_NOT_FOUND){nvs_close(h);return;}
  atomic_store(due225+i,v);
 }
 nvs_close(h);flags_ready=true;
}
static int due_first(time_t now){
 if(now<1700000000)return -1;
 int first=-1;
 for(int i=0;i<4;i++){uint32_t v=atomic_load(due225+i);if(v&&v<=now&&(first<0||v<atomic_load(due225+first)))first=i;}
 return first;
}
static atomic_flag flag_lock=ATOMIC_FLAG_INIT;
int flag225(char slot,uint32_t v,uint32_t expected){
 int i=slot-'A';if(i<0||i>3||!flags_ready)return 0;
 if(atomic_flag_test_and_set(&flag_lock))return 0;
 nvs_handle_t h;
 char k[]={slot,0};int ok=0;
 if(atomic_load(due225+i)==expected&&nvs_open("deskflags",NVS_READWRITE,&h)==ESP_OK){
  ok=nvs_set_u32(h,k,v)==ESP_OK&&nvs_commit(h)==ESP_OK;
  if(ok)atomic_store(due225+i,v);
  nvs_close(h);
 }
 atomic_flag_clear(&flag_lock);return ok;
}
uint32_t peek225(int i){return atomic_load(due225+i);}
static void flags_draw(time_t now){
 if(now<1700000000)return;
 int first=due_first(now);char line[64];
 int offset=(7+place)*3600;
 if(page==0){
  for(int i=0;i<4;i++){
   time_t v=atomic_load(due225+i);if(v<=now)continue;
   int x=((v+offset)%86400)*298/86400;
   int c=(v+offset)/86400==(now+offset)/86400?GOLD:MINT;
   int y=79+15*i;
   box(x,y,1,139-y,c);box(x,y,18,15,c);
   line[0]='A'+i;line[1]=0;label(x+4,y,13,0x091629,line);
  }
 }
 if(page==5){
  box(0,0,320,170,0x091629);
  label(10,6,13,MINT,"Muse   /   時間表");label(212,6,13,WHITE,city[place]);
  for(int i=0;i<4;i++){
   time_t v=atomic_load(due225+i);
   if(v){time_t l=v+offset;struct tm a;gmtime_r(&l,&a);
    snprintf(line,sizeof line,"%c     %02d / %02d       %02d:%02d:%02d",'A'+i,a.tm_mon+1,a.tm_mday,a.tm_hour,a.tm_min,a.tm_sec);
   }else snprintf(line,sizeof line,"%c     --",'A'+i);
   label(12,32+i*27,21,v?GOLD:WHITE,line);
  }
  label(10,149,13,MINT,"下鍵換頁           長按上鍵看連線");
 }
 if(first>=0){
  box(0,0,320,38,0x95465c);
  snprintf(line,sizeof line,"Muse %c   時間到！上鍵清除",'A'+first);
  label(8,8,21,WHITE,line);
 }
}
