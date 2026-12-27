#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_attr.h"
#include "esp_system.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "nvs_flash.h"
#include "nvs.h"
#include <sys/time.h>
#include <unistd.h>
#include <strings.h>
static const char *TAG="desk";
static uint16_t (*pix)[320];
#include "screen.h"
#include "connect.h"
static RTC_NOINIT_ATTR uint32_t request;
static void signal_net(void *arg,esp_event_base_t base,int32_t id,void *data){
 if(base==IP_EVENT)ESP_LOGI(TAG,"HORIZON IP 1");
 else if(id==WIFI_EVENT_STA_DISCONNECTED)ESP_LOGW(TAG,"HORIZON LOST %d",((wifi_event_sta_disconnected_t*)data)->reason);
}
static void network(void *arg){
 nvs_handle_t h;
 if(nvs_flash_init()!=ESP_OK||nvs_open("homehub",NVS_READONLY,&h)!=ESP_OK)goto stop;
 wifi_config_t c={0};
 size_t a=sizeof c.sta.ssid,b=sizeof c.sta.password;
 bool ok=nvs_get_str(h,"ssid",(char*)c.sta.ssid,&a)==ESP_OK&&nvs_get_str(h,"password",(char*)c.sta.password,&b)==ESP_OK;
 nvs_close(h);
 if(!ok||esp_netif_init()!=ESP_OK||esp_event_loop_create_default()!=ESP_OK)goto stop;
 esp_netif_create_default_wifi_sta();
 wifi_init_config_t cfg=WIFI_INIT_CONFIG_DEFAULT();
 if(esp_wifi_init(&cfg)!=ESP_OK)goto stop;
 esp_event_handler_register(IP_EVENT,IP_EVENT_STA_GOT_IP,signal_net,NULL);
 esp_event_handler_register(WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,signal_net,NULL);
 esp_wifi_set_storage(WIFI_STORAGE_RAM);
 esp_wifi_set_mode(WIFI_MODE_STA);
 if(esp_wifi_set_config(WIFI_IF_STA,&c)!=ESP_OK||esp_wifi_start()!=ESP_OK)goto stop;
 wifi_scan_config_t sc={.show_hidden=true};
 if(esp_wifi_scan_start(&sc,true)==ESP_OK){
 uint16_t total=0;
 esp_wifi_scan_get_ap_num(&total);
 int near=0,exact=0;
 wifi_ap_record_t ap;
 for(int i=0;i<total&&esp_wifi_scan_get_ap_record(&ap)==ESP_OK;i++){
 if(!strcasecmp((char*)ap.ssid,(char*)c.sta.ssid)){
 near++;if(!strcmp((char*)ap.ssid,(char*)c.sta.ssid))exact++;
 ESP_LOGI(TAG,"HORIZON SIGNAL %d CHANNEL %d",ap.rssi,ap.primary);
 }}
 esp_wifi_clear_ap_list();
 ESP_LOGI(TAG,"HORIZON AP_COUNT %u MATCH %d EXACT %d",total,near,exact);
 }
 memset(&c,0,sizeof c);esp_wifi_connect();
 weather_worker(NULL);
 stop: ESP_LOGW(TAG,"HORIZON OFFLINE 1");vTaskDelete(NULL);
}
static void serial_task(void *arg){
 char line[48];size_t n=0;char c;
 for(;;){
 if(read(STDIN_FILENO,&c,1)!=1){vTaskDelay(pdMS_TO_TICKS(60));continue;}
 if(c=='\n'){
 line[n]=0;n=0;
 if(!strncmp(line,">clock=",7)){
 long long v=strtoll(line+7,NULL,10);
 if(v>1700000000&&v<4102444800LL){
 struct timeval tv={.tv_sec=v};settimeofday(&tv,NULL);ESP_LOGI(TAG,"HORIZON CLOCK 1");}}
 if(!strcmp(line,">muse")){request=0x224feed1;esp_restart();}
 }else if(c!='\r'&&n<47)line[n++]=c;
 }
}
static void desktop(void *arg){
 pix=heap_caps_calloc(10,640,MALLOC_CAP_DMA);fb=calloc(1,27200);
 if(!fb||!pix){ESP_LOGE(TAG,"HORIZON BUFFER 0");vTaskDelete(NULL);return;}
 ESP_ERROR_CHECK(init());
 for(int i=0;i<=14;i+=14){gpio_set_direction(i,GPIO_MODE_INPUT);gpio_pullup_en(i);}
 xTaskCreate(serial_task,"local",3072,NULL,2,NULL);
 xTaskCreate(network,"meteo",10240,NULL,3,NULL);
 int old=0,candidate=0,stable=0,frames=0;
 int64_t held=0,rendered=0;
 for(;;){
 vTaskDelay(pdMS_TO_TICKS(20));
 int64_t ms=esp_timer_get_time()/1000;
 int k=(!gpio_get_level(14))|((!gpio_get_level(0))<<1);
 if(candidate!=k){candidate=k;stable=0;}
 if(++stable>=2&&old!=k){
 if(k)held=ms;
 if(!k&&old){
 bool hold=ms-held>650;
 if(old==1&&hold&&page==5&&!warning){
 request=0x224feed1;esp_restart();}
 if(warning&&old==1){warning=0;started=-1;remain=60000LL*focus[preset];}
 else key(old==2?(hold?3:0):(hold?2:1),ms);
 ESP_LOGI(TAG,"HORIZON PAGE %d",page);rendered=0;
 }
 old=k;
 }
 if(ms-rendered<(page==6&&ms-flip_start<700?45:200))continue;
 rendered=ms;
 portENTER_CRITICAL(&wx_lock);memcpy(wx,report,sizeof wx);portEXIT_CRITICAL(&wx_lock);
 desk_render(ms,time(NULL));paint();
 if(frames++%15==0)ESP_LOGI(TAG,"HORIZON FRAME %d CLOCK %d WX %d%d%d FREE %u",frames,time(NULL)>1700000000,wx[0].at>0,wx[1].at>0,wx[2].at>0,(unsigned)esp_get_free_heap_size());
 }
}
bool horizon_boot(void){
 bool native=request==0x224feed1&&esp_reset_reason()==ESP_RST_SW;
 request=0;
 if(native){ESP_LOGI(TAG,"HORIZON MUSE 1");return false;}
 return xTaskCreate(desktop,"desktop",7168,NULL,4,NULL)==pdPASS;
}
