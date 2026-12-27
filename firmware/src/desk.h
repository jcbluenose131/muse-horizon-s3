#pragma once
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include <time.h>
#include <string.h>
#include "font.h"
#include "tc.h"
static uint8_t *fb;
static const int pal[]={0x091629,0x0e153a,0x232853,0x393573,0x412256,0x95465c,0xff7950,0x08385a,0x145578,0x277b95,0x399cb7,0xfff7de,0x73ecd4,0xffbe61,0xa5cff9,0xef5145};
static int colorindex(int c){
 static int last=-1,index;
 if(c==last)return index;
 last=c;int best=999999;
 for(int i=0;i<16;i++){
 int u=pal[i],r=(u>>16)-(c>>16),g=((u>>8)&255)-((c>>8)&255),b=(u&255)-(c&255);
 int d=r*r+g*g+b*b;
 if(d<best){best=d;index=i;}}
 return index;
}
static const char *city[]={"胡志明市","臺北","東京"};
static const float lat[]={10.82,25.03,35.68},lon[]={106.63,121.57,139.69};
static int place,page,preset;
static const int focus[]={25,5,15,45,60,1};
static int64_t remain=1500000,started=-1,elapsed,sw=-1,lap=-1;
static int warning;
typedef struct {int temp,code,humid;long long at;} Weather;
static Weather wx[3];
static int mix(int a,int b,int k){
 int c=0;for(int i=0;i<24;i+=8)c|=((((a>>i)&255)*(255-k)+((b>>i)&255)*k)/255)<<i;
 return c;
}
static void dot(int x,int y,int c){
 if((unsigned)x<320&&(unsigned)y<170){
 uint8_t *v=&fb[160*y+x/2];int a=colorindex(c);
 *v=(x&1)?((*v&240)|a):((*v&15)|(a<<4));}
}
static void box(int x,int y,int w,int h,int c){
 for(int j=0;j<h;j++)for(int i=0;i<w;i++)dot(x+i,y+j,c);
}
static void disc(int x,int y,int r,int c){
 for(int j=-r;j<=r;j++)for(int i=-r;i<=r;i++)if(i*i+j*j<=r*r)dot(x+i,y+j,c);
}
static int label(int x,int y,int sz,int c,const char *s){
 while(*s){
 if((unsigned char)*s>=128){
 int n=(unsigned char)*s<224?2:3;
 int id=0;for(;glyph[id][0];id++)if(!strncmp(s,glyph[id],n))break;
 s+=n;if(!glyph[id][0])continue;
 bool vn=sz==21&&is_viet[id];int w=sz==13?15:21;
 const unsigned char *bits=sz==13?z15[id]:z21[id];
 for(int j=0;j<w;j++)for(int i=0;i<w;i++)if(bits[(j*w+i)/8]&(128>>((j*w+i)%8)))dot(x+i,y+j,c);
 x+=vn?14:w+1;continue;
 }
 int idx=*s++-(sz==52?'0':32);
 if(idx<0||idx>=(sz==52?11:95))continue;
 const unsigned char *p=sz==52?f52:sz==21?f21:f13;
 while(idx--)p+=1+sz*p[0];
 int w=*p++;
 for(int j=0;j<sz;j++)for(int i=0;i<w;i++){
 int a=*p++;
 if(a>80)dot(x+i,y+j,c);
 }
 x+=w;
 }
 return x;
}
#define WHITE 0xfff7de
#define MINT 0x73ecd4
#define GOLD 0xffbe61
#include "tools225.h"
static void key(int k,int64_t t){
 if(k==1&&leave>0&&t>=leave){leave=-1;return;}
 if(k==3){page=0;return;}
 if(k==0){page=(page+1)%12;return;}
 if(page>=7){tools_key(k,t);return;}
 if(page<=2||page==6){place=(place+1)%3;return;}
 if(page==3){
 if(k==2||warning){if(started<0&&!warning)preset=(preset+1)%6;
 warning=0;remain=60000LL*focus[preset];started=-1;}
 else if(started<0)started=t;
 else{remain-=t-started;started=-1;if(remain<=0){remain=0;warning=1;}}
 }
 if(page==4){
 if(k==2){if(sw<0){elapsed=0;lap=-1;}else lap=elapsed+t-sw;}
 else if(sw<0)sw=t;
 else{elapsed+=t-sw;sw=-1;}
 }
}
static int solar(int day,float hour){
 float a=6.2831853f*(day-1)/365;
 float e=229.18f*(.000075f+.001868f*cosf(a)-.032077f*sinf(a)-.014615f*cosf(2*a)-.040849f*sinf(2*a));
 float d=.4091f*sinf(6.2831853f*(day-81)/365),l=lat[place]*.017453293f;
 float ha=(hour-12+(lon[place]-15*(7+place))/15+e/60)*.2617994f;
 return (int)(100*(sinf(l)*sinf(d)+cosf(l)*cosf(d)*cosf(ha)));
}

#include "scenes.h"
static void desk_render(int64_t t,time_t utc){
 char s[64];time_t local=utc+(7+place)*3600;
 struct tm h;gmtime_r(&local,&h);
 int synced=utc>1700000000;
 int64_t left=remain-(started<0?0:t-started);
 if(left<=0){warning=1;left=remain=0;started=-1;}
 Weather w=wx[place];int fresh=w.at>0&&t-w.at<3600000;
 int hour=h.tm_hour,minute=h.tm_min;
 int now=(hour*60+minute)*319/1440;
 int alt=synced?solar(h.tm_yday+1,hour+minute/60.f):-80;
 panorama=page==0;
 memset(fb,0,27200);
 if(page==6)flipclock(t,local,synced);
 if(!page){
 skybg(alt,hour);
 scenery(t,alt,fresh?w.code:0);
 if(synced){
 for(int x=0;x<320;x++){
 int y=104-solar(h.tm_yday+1,x*24.f/320)*29/100;
 if(x<now||x%3==0)dot(x,y,x<=now?GOLD:0xbae3eb);
 }
 for(int i=0;i<24;i++)box(i*320/24,138,1,i%6?2:5,MINT);
 int y=104-alt*29/100;
 planet(now,y,alt);
 for(int i=1;i<=2;i++){
 int x=(now+319+((place+i)%3-place)*320/24)%319;
 disc(x,137,2,i==1?MINT:GOLD);}
 if(started>=0){int flag=((hour*60+minute+(int)(left/60000))%1440)*319/1440;
 box(flag,89,1,48,WHITE);box(flag,89,8,5,0xff6747);}
 }
 if(fresh&&w.code>=51)for(int i=0;i<25;i++)box(i*73%320,76+(i*13+t/45)%59,1,4,0x9fdef5);
 label(12,8,13,MINT,city[place]);
 if(synced){snprintf(s,64,"%02d / %02d",h.tm_mon+1,h.tm_mday);label(117,8,13,WHITE,s);}
 if(fresh)snprintf(s,64,"%d °C",w.temp);else snprintf(s,64,"%s",w.at?"已過期":"-- °C");
 label(239,8,13,GOLD,s);
 snprintf(s,64,"%02d:%02d",hour,minute);
 if(synced){label(12,25,52,WHITE,s);snprintf(s,64,"%02d",h.tm_sec);label(185,47,21,MINT,s);}
 else label(12,37,21,WHITE,"等待網路校時");
 for(int i=0;i<2;i++){int zone=(place+i+1)%3;
 if(synced)snprintf(s,64,"%s %02d:%02d",city[zone],(hour+24+zone-place)%24,minute);
 else snprintf(s,64,"%s --:--",city[zone]);
 label(12+i*157,150,13,MINT,s);}
 }else if(page!=6){
 const char *titles[]={"","即時天氣","世界時鐘","專注倒數","碼表","語音助理","翻頁時鐘","跨國約時","越南語卡","出門清單","等待回覆","礦機回憶"};
 label(12,10,13,MINT,titles[page]);snprintf(s,64,"%02d / 12",page+1);label(253,10,13,WHITE,s);
 box(12,30,296,1,0x27405c);
 const char *hint="下鍵換頁             上鍵換城市";
 if(page>=7)tools_page(t,utc,synced);
 else if(page==1){
 label(12,39,21,WHITE,city[place]);
 if(fresh){
 snprintf(s,64,"%d °C   /   %d %%",w.temp,w.humid);label(12,69,21,GOLD,s);
 label(12,98,13,MINT,w.code>=95?"雷雨":w.code>=71&&w.code<=77?"降雪":w.code>=51?"下雨":w.code>=45?"有霧":w.code?"多雲":"晴朗");
 snprintf(s,64,"Open-Meteo  /  %lld 分鐘前",(t-w.at)/60000);label(12,120,13,WHITE,s);
 }else{label(12,75,21,GOLD,w.at?"資料已過期":"等待更新");label(12,111,13,WHITE,"連線與校時後自動更新");}
 }else if(page==2){
 for(int i=0;i<3;i++){
 label(12,39+33*i,21,i==place?GOLD:WHITE,city[i]);
 if(synced)snprintf(s,64,"%02d:%02d",(hour+24+i-place)%24,minute);else strcpy(s,"--:--");
 label(210,39+33*i,21,MINT,s);}
 }else if(page<5){
 int64_t v=page==3?(left+999)/1000:(elapsed+(sw<0?0:t-sw))/1000;
 snprintf(s,64,"%02d:%02d",(int)(v/60%1000),(int)(v%60));label(12,42,52,WHITE,s);
 if(page==3){box(13,100,294,4,0x294260);box(13,100,(int)(294*left/(60000LL*focus[preset])),4,GOLD);
 label(12,116,13,MINT,started<0?"長按上鍵切換分鐘數":"長按上鍵重設倒數");}
 else{if(lap>=0)snprintf(s,64,"單圈  %lld.%02lld 秒",(long long)lap/1000,(long long)lap/10%100);
 else {strcpy(s,sw<0?"長按上鍵歸零":"長按上鍵記圈");} label(12,114,13,MINT,s);}
 hint=(page==3?started:sw)<0?"下鍵換頁                 上鍵開始":"下鍵換頁                 上鍵暫停";
 }else{label(12,43,21,GOLD,"Muse 配對模式");label(12,80,13,WHITE,"長按右上橘鍵進入連線模式");label(12,106,13,MINT,"初次配對按右上橘鍵");hint="下鍵換頁                 上鍵長按";}
 box(12,143,296,1,0x27405c);if(page<7)label(12,150,13,WHITE,hint);
 }
 if(leave>0&&leave<=t+600000&&page!=9){box(0,0,320,28,0x393573);label(12,6,13,GOLD,t>=leave?"請出門！上鍵清除":"十分鐘內出發");}
 if(warning){box(0,0,320,32,t/500%2?0xae352b:0x872325);label(12,8,13,WHITE,"時間到！按上鍵結束");}
}

