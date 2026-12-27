from pathlib import Path
p=Path('main/live.inc')
s=p.read_text().replace('static bool started_wx;', '''static atomic_bool meteo_active;
static int64_t refresh225=10000;
static void wx225(void *arg){
 int count=0;
 response=malloc(3072);
 if(response){
  char url[256]="https://api.open-meteo.com/v1/forecast?latitude=10.82,25.03,35.68&longitude=106.63,121.57,139.69&current=temperature_2m,relative_humidity_2m,weather_code";
  used=0;response[0]=0;
  esp_http_client_config_t cfg={.url=url,.crt_bundle_attach=esp_crt_bundle_attach,.event_handler=collect,.timeout_ms=6000,.disable_auto_redirect=true,.buffer_size=768,.buffer_size_tx=512};
  esp_http_client_handle_t c=esp_http_client_init(&cfg);
  if(c){
   esp_err_t err=esp_http_client_perform(c);
   int code=esp_http_client_get_status_code(c);
   ESP_LOGI(TAG,"HORIZON HTTP %d ERR %d",code,(int)err);
   esp_http_client_cleanup(c);
   if(err==ESP_OK&&code==200&&used&&response[used-1]==']'){
    char *a=response;
    for(int i=0;i<3;i++){
     a=strstr(a,"\\\\"current\\\\":");if(!a)break;
     char *end=strchr(a,'}');if(!end)break;*end=0;
     Weather r={field(a,"\\\\"temperature_2m\\\\":"),field(a,"\\\\"weather_code\\\\":"),field(a,"\\\\"relative_humidity_2m\\\\":"),esp_timer_get_time()/1000};
     if(r.temp>=-70&&r.temp<65&&r.code>=0&&r.code<100&&r.humid>=0&&r.humid<=100){
      portENTER_CRITICAL(&wx_lock);report[i]=r;portEXIT_CRITICAL(&wx_lock);count++;
     }
     a=end+1;
    }
   }
  }
  free(response);response=NULL;
 }
 ESP_LOGI(TAG,"HORIZON WEATHER %d",count);
 atomic_store(&meteo_active,false);vTaskDelete(NULL);
}'''.replace('\\\\"','\\"'))
s=s.replace(' if(!live_panel){',''' if(atomic_load(&meteo_active))return false;
 if(ms>=refresh225&&page<=1&&!warning&&due_first(time(NULL))<0&&time(NULL)>1700000000&&!cmd){
  refresh225=ms+1200000;
  atomic_store(&live_cover,false);
  if(live_panel){
   lv_obj_delete(live_panel);live_panel=NULL;free(indexed);indexed=fb=NULL;
  }
  if(esp_get_free_heap_size()>63000){
   atomic_store(&meteo_active,true);
   if(xTaskCreate(wx225,"meteo",8192,NULL,2,NULL)!=pdPASS)atomic_store(&meteo_active,false);
  }
  return false;
 }
 if(!live_panel){''').replace('esp_get_free_heap_size()<71000','esp_get_free_heap_size()<61500').replace('<30000','<27300')
s=s[:s.index(' if(!started_wx')]+s[s.index(' if(cmd||ms-live_paint'):]
p.write_text(s)

