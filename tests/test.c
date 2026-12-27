#include <assert.h>
#include "desk.h"
static uint8_t buf[160*170];
int main(){
 fb=buf;
 wx[0]=(Weather){29,61,80,100};
 for(int i=0;i<6;i++){
 desk_render(2000,1798339200);
 char s[64];sprintf(s,"/tmp/muse224.kNSW4FOX/p%d.rgb",i);
 FILE *out=fopen(s,"wb");assert(out);fwrite(buf,1,sizeof buf,out);fclose(out);
 key(0,2000);
 }
 assert(page==0);
 key(1,500);assert(place==1);
 page=3;key(2,1000);assert(remain==300000);
 key(1,2000);key(1,4000);assert(remain==298000);
 key(1,5000);desk_render(303000,0);assert(warning==1);
 key(1,305000);assert(!warning);
 page=4;key(1,10);key(2,1210);assert(lap==1200);
 key(1,1510);assert(elapsed==1500);key(2,2000);assert(elapsed==0);
 key(3,2100);assert(page==0);
 puts("6 screen renders + clock, preset, pause, alarm, lap, reset OK");
}
