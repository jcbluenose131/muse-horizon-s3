#pragma once
static int shift_step,card,bag,packed,wait_item,wait_mark;
static int64_t leave=-1;
static const char *viet[]={"Bao nhiêu tiền?","Có kích cỡ khác không?","Cho tôi xem hóa đơn.","Tôi cần đến sân bay.","Cảm ơn bạn."};
static const char *back[]={"請問多少錢？","還有其他尺寸嗎？","請給我看帳單","我要去機場","謝謝你"};
static const char *goods[]={"護照","鑰匙","手機","充電器"};
static const char *waiting[]={"等待到貨","等待報價","等候回信","等待票價"};
static int pacific(time_t utc){
 struct tm h;gmtime_r(&utc,&h);
 int year=h.tm_year+1900;
 int first=(year+year/4-year/100+year/400+2+1)%7;
 int start=8+(7-first)%7;
 int nov=(year+year/4-year/100+year/400+2+1)%7;
 /* Sakamoto months March and November have the same offset. */
 int end=1+(7-nov)%7;
 int day=h.tm_mday;
 bool dst=(h.tm_mon>2&&h.tm_mon<10)||(h.tm_mon==2&&(day>start||(day==start&&h.tm_hour>=10)))||
 (h.tm_mon==10&&(day<end||(day==end&&h.tm_hour<9)));
 return dst?-7:-8;
}
static void tools_key(int k,int64_t t){
 if(page==7)shift_step=k==2?0:(shift_step+1)%49;
 if(page==8)card=k==2?0:(card+1)%5;
 if(page==9){
 if(k==2){if(leave<0)leave=t+1800000;else leave+=300000;}
 else {packed^=1<<bag;bag=(bag+1)%4;}}
 if(page==10){if(k==2)wait_mark^=1<<wait_item;else wait_item=(wait_item+1)%4;}
}
static void tools_page(int64_t t,time_t utc,bool synced){
 char b[80];
 if(page==7){
 if(!synced){label(14,44,21,WHITE,"等待網路校時");return;}
 time_t target=utc+1800*shift_step;
 int z[]={7,8,9,pacific(target)};
 const char *names[]={"胡志明市","臺北","東京","洛杉磯"};
 for(int i=0;i<4;i++){
 time_t a=target+z[i]*3600;struct tm h;gmtime_r(&a,&h);
 label(12,36+i*25,13,i==3?GOLD:WHITE,names[i]);
 snprintf(b,sizeof b,"%02d/%02d   %02d:%02d",h.tm_mon+1,h.tm_mday,h.tm_hour,h.tm_min);
 label(129,36+i*25,13,h.tm_hour>=8&&h.tm_hour<21?MINT:GOLD,b);}
 label(12,149,13,WHITE,"上鍵加半小時      長按回現在");
 }else if(page==8){
 label(13,50,21,WHITE,viet[card]);label(13,97,21,MINT,back[card]);
 label(12,149,13,WHITE,"上鍵換句           離線常用語");
 }else if(page==9){
 for(int i=0;i<4;i++){
 label(10,40+i*24,13,i==bag?GOLD:MINT,i==bag?">":" ");
 label(33,40+i*24,13,(packed>>i)&1?MINT:WHITE,goods[i]);
 if(packed&(1<<i))label(100,40+i*24,13,MINT,"已帶");}
 if(leave<0)strcpy(b,"長按三十分鐘");
 else if(leave<=t)strcpy(b,"請出門");
 else snprintf(b,sizeof b,"%lld:%02lld",(long long)(leave-t)/60000,(long long)(leave-t)/1000%60);
 label(166,72,21,GOLD,b);
 label(12,149,13,WHITE,"上鍵勾選      長按開始或加五分");
 }else if(page==10){
 label(12,44,21,WHITE,waiting[wait_item]);
 label(12,78,21,MINT,wait_mark&(1<<wait_item)?"已收到":"未收到");
 label(12,112,13,GOLD,"手動記錄，未連接外部來源");
 label(12,149,13,WHITE,"上鍵切換         長按改狀態");
 }else{
 label(12,44,21,GOLD,"NerdMiner  V2");label(12,76,21,WHITE,"74.20  KH/s");
 label(12,113,13,MINT,"原機照片紀念值，未在挖礦");
 label(12,149,13,WHITE,"下鍵回首頁");
 }
}
