#include "fs_app.h"
#include "adcs_wire.h" /* Sentinel Bio ADCS */
#include <arpa/inet.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
static AdcsFeed Adcs={.fd=-1};
static FS_App App;
static FS_Mission Mission;
static FS_StatusPacket Status;
static FS_ReplyPacket Reply;
static int Udp=-1,Out=-1;
static struct sockaddr_in Ground,Legacy;
static char LogDir[256];
static void log_line(const char *name,const char *line) {
    char path[320]; snprintf(path,sizeof path,"%s/%s.log",LogDir,name);
    FILE *f=fopen(path,"a"); if(f) { fprintf(f,"%s\n",line); fclose(f); }
}
static void raw_tlm(const void *packet,size_t size) {
    if(Out>=0 && sendto(Out,packet,size,MSG_DONTWAIT,(struct sockaddr *)&Ground,sizeof Ground)<0) App.Errors++;
}
static void emit(const char *source,const char *data) {
    char line[4096];
    int n=snprintf(line,sizeof line,"{\"timestamp_unix\":%.6f,\"subsystem\":\"cdh\",\"mode\":\"%s\",\"source\":\"%s\",\"data\":%s}",FS_Now(),FS_ModeName(Mission.Mode),source,data);
    if(n<0 || (size_t)n>=sizeof line) { App.Errors++; return; }
    if(Out>=0 && sendto(Out,line,(size_t)n,MSG_DONTWAIT,(struct sockaddr *)&Legacy,sizeof Legacy)<0) App.Errors++;
    log_line("cdh",line); log_line(source,data);
}
static int payload(unsigned code) { return FS_SendCommand(FS_PAYLOAD_CMD_MID,(uint8)code); }
static int send_beacon(void) {
    FS_BeaconRequest request; memset(&request,0,sizeof request);
    if(CFE_MSG_Init(CFE_MSG_PTR(request.Header),CFE_SB_ValueToMsgId(FS_COMMS_CMD_MID),sizeof request)!=CFE_SUCCESS) return -1;
    CFE_MSG_SetFcnCode(CFE_MSG_PTR(request.Header),1);
    if(FS_FormatBeacon(&Mission,FS_Now(),request.Text,sizeof request.Text)<0) return -1;
    return CFE_SB_TransmitMsg(CFE_MSG_PTR(request.Header),true)==CFE_SUCCESS?0:-1;
}
static int command(unsigned code,char *text,size_t cap) {
    Mission.CommandCount++;
    if(code==ADCS_SHOW) {
        if(Adcs.last_rx==0 || FS_Monotonic()-Adcs.last_rx>2.5) {
            snprintf(text,cap,"ERR: no fresh ADCS telemetry on TCP 9200");
            return -1;
        }
        int n=snprintf(text,cap,"%s",Adcs.latest);
        return n<0 || (size_t)n>=cap?-1:0;
    }
    if(code>=ADCS_MODE_SAFE && code<=ADCS_MODE_NADIR) {
        unsigned mode=code-ADCS_MODE_SAFE+ADCS_SAFE;
        const char *names[]={"","SAFE","DETUMBLE","SUN","NADIR"};
        if(Mission.Mode==FS_MODE_SAFE && mode!=ADCS_SAFE) {
            snprintf(text,cap,"REJ: C&DH is SAFE. Send MODE_NOMINAL first.");
            return -1;
        }
        int result=FS_SendCommand(ADCS_CMD_MID,(uint8)mode);
        if(result) snprintf(text,cap,"ERR: ADCS command routing failed");
        else snprintf(text,cap,"ACK: ADCS %s routed; verify with ADCS",names[mode]);
        return result;
    }
    if(code==FS_CC_STATUS) return FS_FormatStatus(&Mission,FS_Now(),text,cap)<0?-1:0;
    if(code==FS_CC_BEACON) return FS_FormatBeacon(&Mission,FS_Now(),text,cap)<0?-1:0;
    if(code==FS_CC_SEND_BEACON) {
        int status=send_beacon();
        snprintf(text,cap,status?"ERR: beacon routing failed":"ACK: beacon routed to fs_comms; inspect COMMS_REPLY for outcome");
        return status;
    }
    if(code==FS_CC_MODE_SAFE) {
        int changed=FS_SetMode(&Mission,FS_MODE_SAFE); (void)payload(FS_PAYLOAD_OFF);
        if(changed && send_beacon()) Mission.CommandErrorCount++;
        (void)FS_SendCommand(ADCS_CMD_MID,ADCS_SAFE);
        snprintf(text,cap,"ACK: mode SAFE"); return 0;
    }
    if(code==FS_CC_MODE_NOMINAL) { FS_SetMode(&Mission,FS_MODE_NOMINAL); snprintf(text,cap,"ACK: mode NOMINAL"); return 0; }
    if(code==FS_CC_PAYLOAD_ON || code==FS_CC_PAYLOAD_OFF) {
        if(code==FS_CC_PAYLOAD_ON && Mission.Mode==FS_MODE_SAFE) { snprintf(text,cap,"REJ: cannot turn payload ON in SAFE mode"); return -1; }
        int result=payload(code==FS_CC_PAYLOAD_ON?FS_PAYLOAD_ON:FS_PAYLOAD_OFF);
        snprintf(text,cap,"ACK: payload %s (%s)",code==FS_CC_PAYLOAD_ON?"ON":"OFF",result?"ERR: Software Bus delivery":"ACK: command routed");
        return result;
    }
    if(code==FS_CC_EPS) {
        if(!Mission.EpsPresent) { snprintf(text,cap,"ERR: no EPS data"); return -1; }
        int n=snprintf(text,cap,"total_power=%.5gW",Mission.Eps.TotalPowerW);
        if(n<0 || (size_t)n>=cap) return -1;
        static const char *names[3]={"3V3","5V","12V"};
        for(int i=0;i<3;i++) {
            char v[40]="None",a[40]="None";
            if(Mission.Eps.Rails[i].Ok) { snprintf(v,sizeof v,"%.8g",Mission.Eps.Rails[i].VoltageV); snprintf(a,sizeof a,"%.8g",Mission.Eps.Rails[i].CurrentA); }
            int k=snprintf(text+n,cap-(size_t)n," | %s: %sV %sA",names[i],v,a);
            if(k<0 || (size_t)k>=cap-(size_t)n) return -1;
            n+=k;
        }
        return 0;
    }
    /* The ground dictionary also accepts ADCS mode and sensor commands. */
    if(code==FS_CC_HELP) { snprintf(text,cap,"CMDS: STATUS BEACON SEND_BEACON EPS MODE_SAFE MODE_NOMINAL PAYLOAD_ON PAYLOAD_OFF ADCS ADCS_SAFE ADCS_DETUMBLE ADCS_SUN ADCS_NADIR HELP"); return 0; }
    if(code==FS_CC_NOOP) { snprintf(text,cap,"ACK: fs_cdh NOOP"); return 0; }
    snprintf(text,cap,"ERR: unknown command code %u; try HELP",code); return -1;
}
static void run_command(unsigned code,struct sockaddr_in *peer,socklen_t peer_len) {
    memset(&Reply,0,sizeof Reply);
    int result=command(code,Reply.Data.Text,sizeof Reply.Data.Text);
    if(result) Mission.CommandErrorCount++;
    Reply.Data.Code=(uint16)code; Reply.Data.Success=result==0; Reply.Data.CommandCount=Mission.CommandCount;
    FS_Publish(&Reply,sizeof Reply,FS_REPLY_TLM_MID); raw_tlm(&Reply,sizeof Reply);
    if(peer) {
        char line[FS_REPLY_CAP+1]; int n=snprintf(line,sizeof line,"%s\n",Reply.Data.Text);
        if(n>0) sendto(Udp,line,(size_t)n,MSG_DONTWAIT,(struct sockaddr *)peer,peer_len);
    }
}
static void ingress(void) {
    /* Deliberately bounded; commands cannot starve subscriptions or status. */
    for(int i=0;i<8;i++) {
        union { uint64_t Align; unsigned char Bytes[4096]; } wire;
        struct sockaddr_in peer; socklen_t len=sizeof peer;
        ssize_t size=recvfrom(Udp,wire.Bytes,sizeof wire.Bytes,MSG_DONTWAIT|MSG_TRUNC,(struct sockaddr *)&peer,&len);
        if(size<0) { if(errno!=EAGAIN && errno!=EWOULDBLOCK && errno!=EINTR) App.Errors++; return; }
        if(size<(ssize_t)sizeof(FS_Command) || size>(ssize_t)sizeof wire.Bytes) { App.Errors++; continue; }
        CFE_MSG_Message_t *msg=(CFE_MSG_Message_t *)wire.Bytes;
        unsigned mid=FS_Mid(msg),code=FS_Code(msg); size_t expected=sizeof(FS_Command);
        if(mid==FS_HEALTH_CMD_MID && code==FS_SET_INPUT) expected=sizeof(FS_HealthInput);
        if(mid==FS_EPS_CMD_MID && code==FS_SET_INPUT) expected=sizeof(FS_EpsInput);
        unsigned char xor=0; for(ssize_t k=0;k<size;k++) xor^=wire.Bytes[k];
        if((size_t)size!=expected || !FS_Validate(msg,expected) || xor!=0xff ||
           (mid!=FS_CDH_CMD_MID && mid!=FS_EPS_CMD_MID && mid!=FS_HEALTH_CMD_MID && mid!=FS_PAYLOAD_CMD_MID)) {
            App.Errors++; continue;
        }
        if(mid==FS_CDH_CMD_MID) run_command(code,&peer,len);
        else {
            int ok=CFE_SB_TransmitMsg(msg,true)==CFE_SUCCESS;
            const char *response=ok?"ACK: command routed\n":"ERR: Software Bus delivery\n";
            sendto(Udp,response,strlen(response),MSG_DONTWAIT,(struct sockaddr *)&peer,len);
        }
    }
}
void FS_CDH_AppMain(void) {
    if(FS_AppInit(&App,"FS_CDH",FS_CDH_CMD_MID)!=CFE_SUCCESS) { CFE_ES_ExitApp(App.Run); return; }
    FS_Subscribe(&App,FS_EPS_TLM_MID); FS_Subscribe(&App,FS_HEALTH_TLM_MID); FS_Subscribe(&App,FS_PAYLOAD_TLM_MID); FS_Subscribe(&App,FS_PAYLOAD_REPLY_MID);
    FS_Subscribe(&App,FS_COMMS_REPLY_MID);
    FS_MissionInit(&Mission,FS_Now());
    Udp=FS_UdpBind(5010); Out=socket(AF_INET,SOCK_DGRAM,0);
    memset(&Ground,0,sizeof Ground); Ground.sin_family=AF_INET; Ground.sin_port=htons(5011);
    const char *host=FS_Env("FS_GROUND_IP","127.0.0.1");
    if(Udp<0 || Out<0 || inet_pton(AF_INET,host,&Ground.sin_addr)!=1) {
        CFE_ES_WriteToSysLog("FS_CDH UDP ground setup failed\n"); App.Run=CFE_ES_RunStatus_APP_ERROR;
    }
    Legacy=Ground; Legacy.sin_port=htons(5012);
    snprintf(LogDir,sizeof LogDir,"%s",FS_Env("FS_LOG_DIR","data")); mkdir(LogDir,0755);
    double next=FS_Monotonic();
    while(CFE_ES_RunLoop(&App.Run)) {
        CFE_SB_Buffer_t *buf=NULL;
        int received=FS_Receive(&App,&buf,20);
        if(received>0) {
            unsigned mid=FS_Mid(&buf->Msg); char json[2048]; int n=-1;
            uint8 previous=Mission.Mode;
            if(mid==FS_CDH_CMD_MID && FS_Validate(&buf->Msg,sizeof(FS_Command))) run_command(FS_Code(&buf->Msg),NULL,0);
            else if(mid==FS_EPS_TLM_MID && FS_Validate(&buf->Msg,sizeof(FS_EpsPacket))) {
                FS_EpsPacket p; memcpy(&p,buf,sizeof p);
                if(FS_OnEps(&Mission,&p.Data)) {
                    (void)payload(FS_PAYLOAD_OFF);
                    (void)FS_SendCommand(ADCS_CMD_MID,ADCS_SAFE);
                }
                n=FS_FormatEps(&p.Data,json,sizeof json); if(n>=0) emit("eps",json); raw_tlm(&p,sizeof p);
            } else if(mid==FS_HEALTH_TLM_MID && FS_Validate(&buf->Msg,sizeof(FS_HealthPacket))) {
                FS_HealthPacket p; memcpy(&p,buf,sizeof p);
                if(FS_OnHealth(&Mission,&p.Data)) {
                    (void)payload(FS_PAYLOAD_OFF);
                    (void)FS_SendCommand(ADCS_CMD_MID,ADCS_SAFE);
                }
                n=FS_FormatHealth(&p.Data,json,sizeof json); if(n>=0) emit("health",json); raw_tlm(&p,sizeof p);
            } else if(mid==FS_PAYLOAD_TLM_MID && FS_Validate(&buf->Msg,sizeof(FS_PayloadPacket))) {
                FS_PayloadPacket p; memcpy(&p,buf,sizeof p); FS_OnPayload(&Mission,&p.Data);
                n=FS_FormatPayload(&p.Data,json,sizeof json); if(n>=0) emit("payload",json); raw_tlm(&p,sizeof p);
            } else if((mid==FS_PAYLOAD_REPLY_MID || mid==FS_COMMS_REPLY_MID) && FS_Validate(&buf->Msg,sizeof(FS_ReplyPacket))) {
                raw_tlm(buf,sizeof(FS_ReplyPacket));
            } else App.Errors++;
            if(previous!=Mission.Mode) {
                if(mid!=FS_CDH_CMD_MID && Mission.Mode==FS_MODE_SAFE && send_beacon()) Mission.CommandErrorCount++;
                CFE_EVS_SendEvent(3,CFE_EVS_EventType_INFORMATION,"FS_CDH mode %s -> %s",FS_ModeName(previous),FS_ModeName(Mission.Mode));
            }
        }
        ingress(); double now=FS_Monotonic();
        if(adcs_feed_tick(&Adcs,now)) emit("adcs",Adcs.latest);
        if(now>=next) {
            if(Mission.Mode==FS_MODE_SAFE) (void)FS_SendCommand(ADCS_CMD_MID,ADCS_SAFE);
            next=now+1; FS_GetStatus(&Mission,FS_Now(),&Status.Data);
            Status.Data.CommandErrorCount+=App.Errors;
            FS_Publish(&Status,sizeof Status,FS_CDH_TLM_MID); raw_tlm(&Status,sizeof Status);
        }
    }
    adcs_close(&Adcs.fd);
    if(Udp>=0) close(Udp);
    if(Out>=0) close(Out);
    CFE_ES_ExitApp(App.Run);
}
