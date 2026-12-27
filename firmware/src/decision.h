#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
typedef struct {
 char id[81],text[121];
 uint64_t generation;
 int64_t expiry,arm;
 unsigned down;
 int result;
 bool used,visible;
} hq_t;
static inline bool hq_text(const char *p){
 if(!p||!*p||strlen(p)>120)return false;
 int n=0;
 while(*p){
 unsigned char a=*p++;
 if(a<32||a==127||a>=240||++n>30)return false;
 if(a<128)continue;
 if(a<194)return false;
 unsigned char b=*p;
 if((a==224&&b<160)||(a==237&&b>=160))return false;
 int more=a>=224?2:1;
 while(more--)if(((unsigned char)*p++&192)!=128)return false;
 }
 return true;
}
static inline void hq_step(hq_t *q,unsigned ev,int64_t now,bool live,bool allowed){
 if(!q->used||q->result)return;
 if(!live||now>=q->expiry){q->result=live?3:4;return;}
 if(!allowed||!q->visible||now<q->arm){q->down=0;return;}
 unsigned press=ev&5;
 if(press){if(press==5||q->down){q->down=8;return;}q->down=press;}
 if((ev&10)&&q->down){
 if(q->down==1&&ev==2)q->result=1;
 if(q->down==4&&ev==8)q->result=2;
 q->down=0;}
}
