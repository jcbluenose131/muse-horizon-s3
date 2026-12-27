#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_wifi.h"
#include <stdlib.h>
#include <stdatomic.h>
#include "desk.h"
static atomic_bool horizon_active=true;
static portMUX_TYPE wx_lock=portMUX_INITIALIZER_UNLOCKED;
static Weather report[3];
static char *response;
static size_t used;
static atomic_bool ntp_ok=false;
static time_t server_time;
static int64_t last_http_sync=-3600000;
static time_t http_date(const char *s){
 char month[4]; int y,m,d,h,n,sec;
 if(!s||strlen(s)!=29||strcmp(s+25," GMT")||
    sscanf(s,"%*3s, %d %3s %d %d:%d:%d",&d,month,&y,&h,&n,&sec)!=6)return 0;
 for(m=0;m<12;m++)if(!strncmp("JanFebMarAprMayJunJulAugSepOctNovDec"+3*m,month,3))break;
 if(m>=12||y<2024||y>2099||d<1||d>31||h<0||h>23||n<0||n>59||sec<0||sec>59)return 0;
 static const int before[]={0,31,59,90,120,151,181,212,243,273,304,334};
 int days=365*(y-1970)+(y-1969)/4+before[m]+(m>=2&&y%4==0)+d-1;
 return (time_t)days*86400+h*3600+n*60+sec;
}
static esp_err_t collect(esp_http_client_event_t *e){
 if(e->event_id==HTTP_EVENT_ON_HEADER&&e->header_key&&!strcasecmp(e->header_key,"Date"))
    server_time=http_date(e->header_value);
 if(e->event_id==HTTP_EVENT_ON_DATA && used+e->data_len<3072){
 memcpy(response+used,e->data,e->data_len);used+=e->data_len;response[used]=0;}
 return ESP_OK;
}
static int field(char *p,const char *name){
 char *q=strstr(p,name);if(!q)return -999;
 char *v=q+strlen(name),*end;
 double n=strtod(v,&end);
 return v==end||!isfinite(n)||fabs(n)>500?-999:(int)round(n);
}
#include "esp_netif_sntp.h"
#include "esp_sntp.h"
static void horizon_time_synced(struct timeval *tv){
 if(tv && tv->tv_sec>1700000000){atomic_store(&ntp_ok,true);ESP_LOGI("desk","HORIZON SNTP 1");}
}
static void weather_worker(void *arg){
 response=malloc(3072);if(!response){vTaskDelete(NULL);return;}
 bool attempted=false;
 long long next[3]={0};
 for(;;){
 vTaskDelay(pdMS_TO_TICKS(5000));
 if(!atomic_load(&horizon_active))continue;
 wifi_ap_record_t ap;
 if(esp_wifi_sta_get_ap_info(&ap)!=ESP_OK){esp_wifi_connect();continue;}
 if(!attempted){
 ESP_LOGI("desk","HORIZON ONLINE 1");
 if(!esp_sntp_enabled()){
 esp_sntp_config_t cf=ESP_NETIF_SNTP_DEFAULT_CONFIG("time.google.com");
 cf.sync_cb=horizon_time_synced;
 attempted=esp_netif_sntp_init(&cf)==ESP_OK;
 }else attempted=true;
 }
 for(int i=0;i<3;i++){
 long long ms=esp_timer_get_time()/1000;
 if(ms<next[i])continue;
 char url[256];snprintf(url,sizeof url,"https://api.open-meteo.com/v1/forecast?latitude=%.2f&longitude=%.2f&current=temperature_2m,relative_humidity_2m,weather_code",lat[i],lon[i]);
 esp_http_client_config_t cfg={.url=url,.crt_bundle_attach=esp_crt_bundle_attach,.event_handler=collect,.timeout_ms=8000,.disable_auto_redirect=true};
 next[i]=ms+120000;used=0;response[0]=0;server_time=0;
 esp_http_client_handle_t client=esp_http_client_init(&cfg);
 if(!client)break;
 bool ok=esp_http_client_perform(client)==ESP_OK&&esp_http_client_get_status_code(client)==200;
 ESP_LOGI("desk","HORIZON HTTP %d",esp_http_client_get_status_code(client));esp_http_client_cleanup(client);
 char *p=strstr(response,"\"current\":");
 if(ok&&p){
 if(server_time&&!atomic_load(&ntp_ok)&&ms-last_http_sync>=3600000){
 struct timeval tv={.tv_sec=server_time};
 if(!settimeofday(&tv,NULL)){last_http_sync=ms;ESP_LOGI("desk","HORIZON HTTPS_TIME %lld",(long long)server_time);}
 }
 Weather r={field(p,"\"temperature_2m\":"),field(p,"\"weather_code\":"),field(p,"\"relative_humidity_2m\":"),ms};
 if(r.temp>=-70&&r.temp<65&&r.code>=0&&r.code<100&&r.humid>=0&&r.humid<=100){
 portENTER_CRITICAL(&wx_lock);report[i]=r;portEXIT_CRITICAL(&wx_lock);
 next[i]=ms+1200000;ESP_LOGI("desk","HORIZON WEATHER %d",i);}
 }
 break;
 }
 }
}
