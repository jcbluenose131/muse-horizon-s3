/* Linked mode. Clock rendering runs only on LVGL's own task.
   A tiny input queue retains releases while the SDK owns menus and pairing. */
#include "lvgl.h"
#include "config_store.h"
static atomic_bool live_cover;
static atomic_int live_cmd;
static lv_obj_t *live_panel;
static uint8_t *indexed;
static bool started_wx;
static int64_t return_time;
static int64_t live_paint;
bool h225_panel(bool idle,bool available){
 int64_t ms=esp_timer_get_time()/1000;
 int cmd=atomic_exchange(&live_cmd,0);
 if(cmd==9)return_time=ms+12000;
 else if(cmd)key(cmd-1,ms);
 if(!available||!idle||ms<return_time){
  if(live_panel)lv_obj_add_flag(live_panel,LV_OBJ_FLAG_HIDDEN);
  atomic_store(&live_cover,false);
  return false;
 }
 if(!live_panel){
  if(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<30000||esp_get_free_heap_size()<71000)return false;
  indexed=heap_caps_calloc(1,27264,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
  if(!indexed)return false;
  live_panel=lv_canvas_create(lv_layer_top());
  if(!live_panel){free(indexed);indexed=NULL;return false;}
  fb=indexed+64;
  lv_canvas_set_buffer(live_panel,indexed,320,170,LV_COLOR_FORMAT_I4);
  lv_obj_set_pos(live_panel,0,0);lv_obj_remove_flag(live_panel,LV_OBJ_FLAG_CLICKABLE);
  for(int i=0;i<16;i++){
   lv_color32_t c={.red=pal[i]>>16,.green=pal[i]>>8,.blue=pal[i],.alpha=255};
   lv_canvas_set_palette(live_panel,i,c);
  }
  ESP_LOGI(TAG,"HORIZON CANVAS 1");
 }
 if(!started_wx&&esp_get_free_heap_size()>81000){
  started_wx=xTaskCreate(weather_worker,"linkedmeteo",10240,(void*)1,2,NULL)==pdPASS;
 }
 if(cmd||ms-live_paint>=(page==6&&ms-flip_start<700?65:500)){
  live_paint=ms;
  portENTER_CRITICAL(&wx_lock);memcpy(wx,report,sizeof wx);portEXIT_CRITICAL(&wx_lock);
  desk_render(ms,time(NULL));
  if(panorama){
   for(int y=0;y<143;y++){
    int col=colorindex(skyrow[y]);
    for(int i=y*160;i<(y+1)*160;i++){
     int b=fb[i];
     if(!(b&240))b|=col<<4;
     if(!(b&15))b|=col;
     fb[i]=b;
    }
   }
  }
  lv_obj_invalidate(live_panel);
 }
 lv_obj_remove_flag(live_panel,LV_OBJ_FLAG_HIDDEN);
 atomic_store(&live_cover,true);
 return true;
}
unsigned h225_panel_keys(unsigned ev,bool allow){
 static int pressed;
 static int64_t when;
 int64_t ms=esp_timer_get_time()/1000;
 if(pressed){
  if(!allow||!atomic_load(&live_cover))pressed=-1;
#if CONFIG_MUSE_TDS3_PDM
  if(pressed==4&&(ev&1)){
   atomic_store(&live_cmd,3);
   pressed=-2;
   return ev&~15u;
  }
  if(pressed==-2){
   if(ev&8)pressed=0;
   return ev&~15u;
  }
  if(pressed==1&&(ev&4))pressed=-1;
  if(pressed==1&&ms-when>=650&&!(ev&10)){
   pressed=0;
   atomic_store(&live_cmd,9);
   return (ev&~15u)|1u;
  }
#endif
  if(ev&10){
   if(pressed>0){
    bool longpress=ms-when>650;
#if CONFIG_MUSE_TDS3_PDM
    if(pressed==1&&longpress){pressed=0;return ev&~15u;}
#endif
    int choice=pressed==4?(longpress?4:1):(longpress?3:2);
    atomic_store(&live_cmd,choice);
   }
   pressed=0;
  }
  return ev&~15u;
 }
 if(!allow||!atomic_load(&live_cover))return ev;
 if((ev&5)==5)return ev&~15u;
 if(ev&4){pressed=4;when=ms;return ev&~15u;}
 if(ev&1){
  pressed=1;when=ms;return ev&~15u;
 }
 return ev;
}
