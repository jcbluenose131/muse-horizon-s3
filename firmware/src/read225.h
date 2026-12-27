#pragma once
#include "decision.h"
#include <stdio.h>
typedef struct {
 char pages[12][100],up[25],down[25];
 int n,at;bool auto_next;
 int64_t held,next;
} book_t;
static inline bool book_init(book_t *b,const char *p,const char *u,const char *d,const char *mode){
 if(!p||!*p||!hq_text(u)||!hq_text(d)||!strcmp(u,d)||strlen(u)>24||strlen(d)>24)return false;
 const char *labels[]={u,d};
 for(int a=0;a<2;a++){
  int k=0;for(const unsigned char *v=(const unsigned char*)labels[a];*v;v++)if((*v&192)!=128&&++k>8)return false;
 }
 *b=(book_t){0};strcpy(b->up,u);strcpy(b->down,d);
 b->auto_next=mode&&!strcmp(mode,"auto");
 while(*p){
  if(b->n>=12)return false;
  char *dest=b->pages[b->n++];
  for(int n=0;*p&&n<30;n++){
   unsigned char x=*p;
   int size=x<128?1:x<224?2:3;
   if(x>=240||x==127||(x<32&&x!='\n'&&x!='\r'))return false;
   if(n&&n%10==0)*dest++='\n';
   char cell[4]={0};
   for(int i=0;i<size;i++){if(!*p)return false;cell[i]=*p++;}
   if(x<32)cell[0]=' ';
   if(!hq_text(cell))return false;
   memcpy(dest,cell,size);dest+=size;
  }
  *dest=0;
 }
 return true;
}
static inline void book_event(book_t *b,hq_t *q,int ev,int64_t now){
 if(!q->visible||now<q->arm){q->down=0;return;}
 if(!b->next)b->next=now+6000;
 if(ev&5){
  q->down=q->down?5:ev&5;b->held=now;b->auto_next=false;
 }
 if((ev&10)&&q->down){
  int down=q->down;q->down=0;
  if(!((down==1&&ev==2)||(down==4&&ev==8)))return;
  if(now-b->held>=650){if(down==4)q->result=5;else b->at=0;}
  else if(b->at==b->n)q->result=down==1?1:2;
  else if(down==4)b->at++;
  else if(b->at)b->at--;
  else b->auto_next=true;
  q->arm=now+360;b->next=now+6000;
 }else if(b->auto_next&&!q->down&&b->at<b->n&&now>=b->next){
  b->at++;q->arm=now+450;b->next=now+6000;
 }
}
