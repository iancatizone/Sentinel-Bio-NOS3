#include "fs_app.h"
#include <arpa/inet.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
int32 FS_AppInit(FS_App *app,const char *name,uint16 mid) {
    memset(app,0,sizeof *app); app->Run=CFE_ES_RunStatus_APP_RUN;
    int32 status=CFE_EVS_Register(NULL,0,CFE_EVS_EventFilter_BINARY);
    if(status==CFE_SUCCESS) status=CFE_SB_CreatePipe(&app->Pipe,8,name);
    if(status==CFE_SUCCESS) status=CFE_SB_Subscribe(CFE_SB_ValueToMsgId(mid),app->Pipe);
    if(status!=CFE_SUCCESS) {
        CFE_ES_WriteToSysLog("%s init error 0x%08x\n",name,(unsigned)status);
        app->Run=CFE_ES_RunStatus_APP_ERROR;
    } else CFE_EVS_SendEvent(1,CFE_EVS_EventType_INFORMATION,"%s initialized; FlatSat ABI %u",name,FS_SCHEMA_VERSION);
    return status;
}
int FS_Subscribe(FS_App *app,uint16 mid) {
    if(CFE_SB_Subscribe(CFE_SB_ValueToMsgId(mid),app->Pipe)==CFE_SUCCESS) return 0;
    app->Run=CFE_ES_RunStatus_APP_ERROR; return -1;
}
int FS_Receive(FS_App *app,CFE_SB_Buffer_t **buf,int32 timeout) {
    int32 s=CFE_SB_ReceiveBuffer(buf,app->Pipe,timeout);
    if(s==CFE_SUCCESS) return 1;
    if(s==CFE_SB_TIME_OUT || s==CFE_SB_NO_MESSAGE) return 0;
    app->Errors++; app->Run=CFE_ES_RunStatus_APP_ERROR;
    CFE_ES_WriteToSysLog("FlatSat pipe failure 0x%08x\n",(unsigned)s); return -1;
}
int FS_Validate(const CFE_MSG_Message_t *msg,size_t expected) {
    CFE_MSG_Size_t size=0;
    return CFE_MSG_GetSize(msg,&size)==CFE_SUCCESS && size==expected;
}
unsigned FS_Mid(const CFE_MSG_Message_t *msg) {
    CFE_SB_MsgId_t mid=CFE_SB_INVALID_MSG_ID; CFE_MSG_GetMsgId(msg,&mid); return (unsigned)CFE_SB_MsgIdToValue(mid);
}
unsigned FS_Code(const CFE_MSG_Message_t *msg) {
    CFE_MSG_FcnCode_t code=0; CFE_MSG_GetFcnCode(msg,&code); return (unsigned)code;
}
void FS_Publish(void *p,size_t size,uint16 mid) {
    /* Payload is populated before this call; init only the telemetry header. */
    if(CFE_MSG_Init((CFE_MSG_Message_t *)p,CFE_SB_ValueToMsgId(mid),sizeof(CFE_MSG_TelemetryHeader_t))!=CFE_SUCCESS) return;
    CFE_MSG_SetSize((CFE_MSG_Message_t *)p,size);
    CFE_SB_TimeStampMsg((CFE_MSG_Message_t *)p);
    if(CFE_SB_TransmitMsg((CFE_MSG_Message_t *)p,true)!=CFE_SUCCESS)
        CFE_ES_WriteToSysLog("FlatSat telemetry send failed MID=0x%04x\n",mid);
}
int FS_SendCommand(uint16 mid,uint8 code) {
    FS_Command cmd;
    if(CFE_MSG_Init(CFE_MSG_PTR(cmd.Header),CFE_SB_ValueToMsgId(mid),sizeof cmd)!=CFE_SUCCESS) return -1;
    CFE_MSG_SetFcnCode(CFE_MSG_PTR(cmd.Header),code);
    return CFE_SB_TransmitMsg(CFE_MSG_PTR(cmd.Header),true)==CFE_SUCCESS?0:-1;
}
double FS_Now(void) { struct timespec t; clock_gettime(CLOCK_REALTIME,&t); return t.tv_sec+t.tv_nsec/1e9; }
double FS_Monotonic(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec+t.tv_nsec/1e9; }
const char *FS_Env(const char *name,const char *fallback) { const char *v=getenv(name); return v && *v?v:fallback; }
int FS_UdpBind(unsigned port) {
    int fd=socket(AF_INET,SOCK_DGRAM,0); if(fd<0) return -1;
    struct sockaddr_in a; memset(&a,0,sizeof a); a.sin_family=AF_INET; a.sin_port=htons((uint16_t)port);
    if(inet_pton(AF_INET,FS_Env("FS_BIND","127.0.0.1"),&a.sin_addr)!=1 ||
       bind(fd,(struct sockaddr *)&a,sizeof a)<0 || fcntl(fd,F_SETFL,O_NONBLOCK)<0) { close(fd); return -1; }
    return fd;
}
