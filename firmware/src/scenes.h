#pragma once
static int skyrow[144];
static bool panorama;
static int skycolor(int x,int y){
 int c=skyrow[y];
 if((x+2*y)%4==0)c+=0x020202;
 return c;
}
static int rgb(int x,int y){
 int a=(fb[y*160+x/2]>>(x%2?0:4))&15;
 return panorama&&y<143&&!a?skycolor(x,y):pal[a];
}
static void skybg(int alt,int hour){
 int night=alt<-13,twilight=alt<14;
 int a=night?0x060e2d:twilight?0x241949:0x07305a;
 int b=night?0x252550:twilight?(hour<12?0xa34773:0xb13747):0x1279a8;
 int c=night?0x653865:twilight?0xffad61:0x8dd5d3;
 for(int y=0;y<143;y++)skyrow[y]=y<88?mix(a,b,y*255/88):mix(b,c,(y-88)*255/55);
}
static void scenery(int64_t t,int alt,int code){
 if(alt<0){
 for(int i=0;i<55;i++){
 int x=(i*131+53)%318,y=26+(i*i*7)%96;
 if(x<220&&y<78)continue;
 dot(x,y,(t/450+i)%7?0x9fbcdd:WHITE);
 if((i+t/450)%17==0){box(x-1,y,3,1,WHITE);box(x,y-1,1,3,WHITE);}
 }
 }else if(code>0){
 for(int i=0;i<3;i++){
 int x=(int)((t/130+i*103)%410)-45,y=43+i*22;
 if(y<72&&x<238)continue;
 int col=code>=51?0x277b95:0xa5cff9;
 for(int j=-1;j<=1;j++)disc(x+10*j,y-4*(j==0),j==0?10:7,col);
 box(x-17,y,35,6,col);}
 }
 for(int x=0;x<320;x++){
 int h=127+(x%122<61?x%61:61-x%61)/5+(x%37)/9;
 box(x,h,1,143-h,alt>0?0x145578:0x232853);
 int k=136+(x*7%103)/27;
 box(x,k,1,143-k,0x0e153a);
 }
}
static void planet(int x,int y,int alt){
 for(int i=-14;i<=14;i++)for(int j=-14;j<=14;j++){
 int r=i*i+j*j;
 if(r<=196&&((i+j*3)&(r<100?1:3))==0)dot(x+i,y+j,alt<0?0xa5cff9:0xffbe61);}
 disc(x,y,8,alt<0?0xa5cff9:0xffbe61);disc(x,y,6,WHITE);
 if(alt<0)disc(x+3,y-2,5,0x232853);
}
static void digit_half(int x,int digit,int bottom,int h,int ink,int ground){
 const unsigned char *g=f52;
 for(int k=0;k<digit;k++)g+=1+52*g[0];
 int w=*g++;
 for(int j=0;j<h;j++){
 int y=bottom?82+j:81-j;
 int src=bottom?22+21*j/h:21-21*j/h;
 int edge=j>=h-3?3:1;
 box(x+edge,y,68-2*edge,1,ground);
 for(int i=0;i<50;i++)if(g[src*w+i*w/50]>96)dot(x+9+i,y,ink);
 }
}
static int64_t flip_start=-5000;
static void flipclock(int64_t t,time_t local,int synced){
 static time_t last=-1,prev;
 time_t minute=local/60;
 if(minute!=last){prev=last;last=minute;flip_start=(prev>=0&&minute==prev+1)?t:t-2000;}
 int dt=(int)((t-flip_start)>2000?2000:t-flip_start);
 struct tm h;gmtime_r(&local,&h);
 char s[64];label(12,7,13,MINT,city[place]);
 if(!synced){label(50,76,21,WHITE,"等待網路校時");return;}
 snprintf(s,64,"%02d / %02d",h.tm_mon+1,h.tm_mday);label(230,7,13,GOLD,s);
 int v=(int)(minute/60%24)*100+(int)(minute%60);
 int old=prev>0?(int)(prev/60%24)*100+(int)(prev%60):v;
 for(int i=3;i>=0;i--,v/=10,old/=10){
 int x=10+72*i+(i>1?16:0),d=v%10,b=old%10;
 bool move=dt<640&&b!=d;
 digit_half(x,d,0,50,WHITE,0x393573);
 digit_half(x,move?b:d,1,50,0xa5cff9,0x232853);
 if(move){
 float k=cosf(dt*.0049087385f);
 digit_half(x,k>0?b:d,k<=0,(int)(50*fabsf(k)),k>0?WHITE:0xa5cff9,k>0?0x232853:0x393573);}
 box(x,81,68,2,0x091629);
 box(x+2,78,3,8,0x145578);box(x+63,78,3,8,0x145578);
 }
 disc(160,70,3,GOLD);disc(160,94,3,GOLD);
 for(int n=0;n<60;n++)box(11+5*n,151,3,n%5?4:7,n<=h.tm_sec?GOLD:0x393573);
}
