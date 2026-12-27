from pathlib import Path
import shutil
shutil.copy(Path(__file__).with_name('read225.h'),'main/read225.h')
def patch(path,tag,a,b):
 p=Path(path);s=p.read_text()
 if tag in s:return
 assert s.count(a)==1,a
 p.write_text(s.replace(a,b))
p=Path('main/bridge.inc')
s=p.read_text().replace('#include "decision.h"','#include "read225.h"\nstatic book_t *reading;')
s=s.replace('gen,bool demo){','gen,bool demo,book_t *bk){').replace('hq_demo=demo;','hq_demo=demo;reading=bk;if(bk)hq.expiry=now+145000;').replace('0,true);','0,true,NULL);')
s=s.replace('if(state)strcpy(out,hq.text);','''if(state&&reading){
 state=4;
 if(reading->at==reading->n)snprintf(out,240,"Muse   /   請選擇\\\\n右上   %s\\\\n右下   %s\\\\n長按上鍵重讀\\\\n長按下鍵離開",reading->up,reading->down);
 else snprintf(out,240,"Muse   %d/%d   %s\\\\n%s\\\\n上 %s   下 下一頁",reading->at+1,reading->n,reading->auto_next?"自動":"手動",reading->pages[reading->at],reading->at?"上一頁":"自動");
 }else if(state)strcpy(out,hq.text);'''.replace('\\\\n','\\n'))
s=s.replace('v&&text&&!strcmp(text,hq.text)','v&&text&&(reading||!strcmp(text,hq.text))')
s=s.replace(' hq_step(&hq,',''' if(reading&&live==noise_ctrl_session_live_of(hq.generation)&&now<hq.expiry){
 if(catch_key)book_event(reading,&hq,ev&15,now);else hq.down=0;
 }else hq_step(&hq,''')
s=s.replace(' int r=hq.result;',''' int r=hq.result;
 book_t *old=r?reading:NULL;if(r)reading=NULL;''')
s=s.replace(' if(demo||r==4',''' char choice[25]={0};bool custom=old!=NULL;
 if(old){strcpy(choice,r==1?old->up:old->down);free(old);}
 if(demo||r==4''')
s=s.replace('r==1?"continue_research":r==2?"skip":"expired"','r==5?"dismissed":r==3?"expired":custom?choice:r==1?"continue_research":"skip"')
p.write_text(s)
patch('main/app.c','"horizon.read"','    if(strcmp(command,"horizon.ask")==0){','''    if(strcmp(command,"horizon.read")==0){
        if(!session_generation||noise_ctrl_session_live()!=noise_ctrl_session_live_of(session_generation))
            return command_error("unavailable","closed");
        book_t *bk=malloc(sizeof(book_t));
        if(!bk)return command_error("busy","memory");
        #define PARAM225(k) cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(params,k))
        bool valid=book_init(bk,PARAM225("text"),PARAM225("top"),PARAM225("bottom"),PARAM225("mode"));
        #undef PARAM225
        if(!valid){free(bk);return command_error("invalid_params","360 BMP text and two distinct 1-8 char labels");}
        cJSON *p=cJSON_CreateObject();
        if(!p||!cJSON_AddBoolToObject(p,"_async",true)||!hq_open(request_id,"book",session_generation,false,bk)){
            cJSON_Delete(p);free(bk);return command_error("busy","not accepted");}
        return p;
    }
    if(strcmp(command,"horizon.ask")==0){''')
p=Path("main/app.c")
p.write_text(p.read_text().replace('hq_open(request_id,v->valuestring,session_generation,false)','hq_open(request_id,v->valuestring,session_generation,false,NULL)'))
patch('main/noise_control.cpp','"horizon.read"','    add_command(commands, "device.health",','''    {
        cJSON *r=cJSON_CreateObject(),*o=cJSON_CreateObject();
        cJSON_AddItemToObject(r,"text",string_param("Conclusion first. Traditional Chinese 1-360 chars; no emoji."));
        cJSON_AddItemToObject(r,"top",string_param("First choice 1-8 chars"));
        cJSON_AddItemToObject(r,"bottom",string_param("Other choice 1-8 chars"));
        cJSON_AddItemToObject(o,"mode",string_param("manual default or auto"));
        add_command(commands,"horizon.read","Page a long answer and ask. Return chosen label as preference only. No transaction or external action. Split longer text.",r,o);
        cJSON_AddNumberToObject(cJSON_GetObjectItem(commands,"horizon.read"),"timeout_ms",155000);
    }
    add_command(commands, "device.health",''')
p=Path('components/muse/muse_ui.c')
s=p.read_text().replace('static char text[121],line[256];','static char text[240],line[256];')
s=s.replace('if(view&&(prior!=view||tick!=epoch)){','if(view&&(prior!=view||tick!=epoch||(view==4&&strcmp(line,text)))){')
s=s.replace('}else snprintf(line,sizeof(line),"%s','}else if(view==4)strcpy(line,text);else snprintf(line,sizeof(line),"%s')
s=s.replace('h225_visible(text,view==1||view==2);','h225_visible(text,view==1||view==2||view==4);')
p.write_text(s)

p.write_text(p.read_text().replace("static char text[240],line[256];","static char text[240],line[352];"))
