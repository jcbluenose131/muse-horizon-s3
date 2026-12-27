#include "read225.h"
#include <assert.h>
int main(){
 book_t b;
 char t[365];memset(t,'X',364);t[364]=0;
 assert(!book_init(&b,t,"上","下",NULL));
 t[360]=0;assert(book_init(&b,t,"上","下",NULL)&&b.n==12);
 assert(!book_init(&b,"好","相同","相同",NULL));
 assert(!book_init(&b,"好","一二三四五六七八九","下",NULL));
 assert(book_init(&b,"台北明天下雨。請帶傘。東京今天晴朗。是否要改成提前五分鐘出門呢？","提前五分","照原計畫",NULL)&&b.n==2);
 hq_t q={.visible=true};
 book_event(&b,&q,4,0);book_event(&b,&q,8,100);assert(!q.result&&b.at==1);
 book_event(&b,&q,4,120);book_event(&b,&q,8,140);assert(b.at==1);
 book_event(&b,&q,1,900);book_event(&b,&q,2,1000);assert(!b.at);
 book_event(&b,&q,1,2000);book_event(&b,&q,2,2100);assert(b.auto_next);
 book_event(&b,&q,0,8100);book_event(&b,&q,0,14100);assert(b.at==2&&!q.result);
 book_event(&b,&q,4,15000);book_event(&b,&q,8,15100);assert(q.result==2);
 q.result=0;book_event(&b,&q,1,16000);book_event(&b,&q,2,16100);assert(q.result==1);
 q.result=0;book_event(&b,&q,4,17000);book_event(&b,&q,8,18000);assert(q.result==5);
 puts("PASS 360 / reject oversize / next / bounce / prev / auto / two choices / exit");
}
