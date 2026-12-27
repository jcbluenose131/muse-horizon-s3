#include <assert.h>
#include "decision.h"
#include "desk.h"
static uint8_t buf[27200];
static void render(const char *name,int64_t t,time_t epoch){
 desk_render(t,epoch);
 FILE *f=fopen(name,"wb");assert(f);
 for(int y=0;y<170;y++)for(int x=0;x<320;x++){int c=rgb(x,y);fputc(c>>16,f);fputc(c>>8,f);fputc(c,f);}
 fclose(f);
}
int main(void){
 hq_t q={.used=true,.visible=true,.arm=1500,.expiry=45000};
 assert(hq_text("繼續查詢嗎？")&&!hq_text("")&&!hq_text("a\nb")&&!hq_text("\xe4")&&!hq_text("1234567890123456789012345678901"));
 hq_step(&q,1,1000,1,1);hq_step(&q,2,1600,1,1);assert(!q.result);
 hq_step(&q,5,1800,1,1);hq_step(&q,10,1900,1,1);assert(!q.result);
 hq_step(&q,1,2100,1,1);hq_step(&q,2,2200,1,1);assert(q.result==1);
 hq_step(&q,4,2300,1,1);assert(q.result==1);
 q.result=0;hq_step(&q,4,2400,1,1);hq_step(&q,8,2500,1,1);assert(q.result==2);
 q.result=0;hq_step(&q,1,2600,1,0);hq_step(&q,2,2700,1,1);assert(!q.result);
 hq_step(&q,0,45000,1,1);assert(q.result==3);
 q.result=0;hq_step(&q,0,3000,0,1);assert(q.result==4);
 puts("PASS text bounds / early / chord / top / bottom / duplicate / covered / expired / disconnect");
 fb=buf;
 time_t base=1798329600-7*3600;
 for(int i=0;i<12;i++){
 char name[20];snprintf(name,sizeof name,"page%d.rgb",i);
 wx[0]=(Weather){26,2,78,30};
 render(name,3000,base+9*3600+21*60);key(0,3100);
 }
 assert(page==0);
 render("am.rgb",3000,base+6*3600);
 render("pm.rgb",3000,base+17*3600+35*60);
 render("night.rgb",3000,base+22*3600);
 wx[0].code=61;render("rain.rgb",3000,base+14*3600);
 page=6;
 render("before.rgb",4000,base+86399);
 render("start.rgb",5000,base+86400);assert(flip_start==5000);
 render("half.rgb",5160,base+86400);
 render("after.rgb",5700,base+86400);
 render("offline.rgb",6000,0);
 page=3;key(2,1000);assert(remain==300000);
 key(1,2000);key(1,4000);assert(remain==298000);
 key(1,5000);desk_render(303000,0);assert(warning==1);
 key(1,305000);assert(!warning);
 page=4;key(1,10);key(2,1210);assert(lap==1200);
 key(1,1510);assert(elapsed==1500);key(2,2000);assert(elapsed==0);
 key(3,2100);assert(page==0);
 assert(pacific(1772963999)==-8);assert(pacific(1772964000)==-7);
 assert(pacific(1793523599)==-7);assert(pacific(1793523600)==-8);
 page=9;key(2,1000);assert(leave==1801000);key(2,2000);assert(leave==2101000);key(1,2101001);assert(leave==-1);
 page=10;key(2,1000);assert(wait_mark==1);
 page=8;for(int i=0;i<5;i++){char name[16];sprintf(name,"viet%d.rgb",i);render(name,6000,base);key(1,6000);}
 puts("PASS 12 screens / sunrise-day-sunset-night / rain / midnight flip / offline / countdown / lap");
}
