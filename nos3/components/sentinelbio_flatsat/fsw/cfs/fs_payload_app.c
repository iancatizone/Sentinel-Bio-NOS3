#include "fs_app.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
static FS_App App;
static FS_PayloadPacket Packet;
static FS_ReplyPacket Reply;
static void write_load_state(int on) {
    const char *path=FS_Env("FS_LOAD_STATE_FILE","");
    if(!path || !*path) return;
    char temporary[512]; int n=snprintf(temporary,sizeof temporary,"%s.tmp",path);
    if(n<0 || (size_t)n>=sizeof temporary) return;
    FILE *f=fopen(temporary,"w");
    if(!f) return;
    fprintf(f,"payload_on=%d\n",on?1:0);
    if(fclose(f)!=0) { remove(temporary); return; }
    (void)rename(temporary,path);
}
void FS_PAYLOAD_AppMain(void) {
    if(FS_AppInit(&App,"FS_PAYLOAD",FS_PAYLOAD_CMD_MID)!=CFE_SUCCESS) { CFE_ES_ExitApp(App.Run); return; }
    int on=0; uint32_t index=0,rng=(uint32_t)strtoul(FS_Env("FS_PAYLOAD_SEED","1"),NULL,10);
    write_load_state(on);
    double next=FS_Monotonic();
    while(CFE_ES_RunLoop(&App.Run)) {
        CFE_SB_Buffer_t *buf=NULL;
        if(FS_Receive(&App,&buf,20)>0) {
            unsigned code=FS_Code(&buf->Msg);
            if(!FS_Validate(&buf->Msg,sizeof(FS_Command))) App.Errors++;
            else if(code==FS_PAYLOAD_ON) { on=1; write_load_state(on); }
            else if(code==FS_PAYLOAD_OFF) { on=0; write_load_state(on); }
            else if(code==FS_PAYLOAD_STATUS) {
                memset(&Reply,0,sizeof Reply); Reply.Data.Code=code; Reply.Data.Success=1;
                snprintf(Reply.Data.Text,sizeof Reply.Data.Text,"STATUS: power=%s samples=%u",on?"ON":"OFF",(unsigned)index);
                FS_Publish(&Reply,sizeof Reply,FS_PAYLOAD_REPLY_MID);
            } else if(code!=0) App.Errors++;
        }
        double now=FS_Monotonic();
        if(now>=next) {
            next=now+1; FS_MakePayload(&Packet.Data,&index,on,FS_Now(),&rng);
            FS_Publish(&Packet,sizeof Packet,FS_PAYLOAD_TLM_MID);
        }
    }
    CFE_ES_ExitApp(App.Run);
}
