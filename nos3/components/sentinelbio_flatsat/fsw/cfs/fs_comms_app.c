#include "fs_app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <termios.h>
#include <errno.h>
#ifdef FS_WITH_HWLIB
#include "hwlib.h"
#endif
static FS_App App;
static FS_ReplyPacket Reply;
static unsigned Requests;
static int Stage,Port=-1;
static char Beacon[FS_BEACON_CAP],Rx[1024],Tx[512];
static size_t RxSize,TxSize,TxSent;
static double Deadline;
#ifdef FS_WITH_HWLIB
static uart_info_t Uart;
#endif
static void result(int success,const char *text) {
    memset(&Reply,0,sizeof Reply);
    Reply.Data.CommandCount=Requests; Reply.Data.Code=1; Reply.Data.Success=success!=0;
    snprintf(Reply.Data.Text,sizeof Reply.Data.Text,"%s",text);
    FS_Publish(&Reply,sizeof Reply,FS_COMMS_REPLY_MID);
    CFE_EVS_SendEvent(4,success?CFE_EVS_EventType_INFORMATION:CFE_EVS_EventType_ERROR,"FS_COMMS: %s",text);
}
static int open_uart(void) {
#ifdef FS_WITH_HWLIB
    memset(&Uart,0,sizeof Uart); Uart.handle=2; Uart.baud=19200;
    Uart.access_option=uart_access_flag_RDWR; Uart.deviceString="/dev/ttymxc2";
    if(uart_init_port(&Uart)!=OS_SUCCESS) return -1;
    uart_flush(&Uart); Port=0;
#else
    Port=open(FS_Env("FS_COMMS_UART","/dev/ttymxc2"),O_RDWR|O_NOCTTY|O_NONBLOCK);
    if(Port<0) return -1;
    struct termios a;
    if(tcgetattr(Port,&a)) { close(Port); Port=-1; return -1; }
    cfmakeraw(&a); cfsetispeed(&a,B19200); cfsetospeed(&a,B19200);
    a.c_cflag&=~(CSIZE|PARENB|CSTOPB|CRTSCTS); a.c_cflag|=CS8|CLOCAL|CREAD;
    if(tcsetattr(Port,TCSANOW,&a)) { close(Port); Port=-1; return -1; }
    tcflush(Port,TCIOFLUSH);
#endif
    return 0;
}
static int receive_bytes(char *buf,size_t capacity) {
#ifdef FS_WITH_HWLIB
    int32_t n=uart_bytes_available(&Uart);
    if(n<=0) return 0;
    return uart_read_port(&Uart,(uint8_t*)buf,(uint32_t)((size_t)n<capacity?(size_t)n:capacity));
#else
    ssize_t n=read(Port,buf,capacity);
    return n<0&&(errno==EAGAIN||errno==EINTR)?0:(int)n;
#endif
}
static void issue(const char *text,int stage) {
    snprintf(Tx,sizeof Tx,"%s\r",text); TxSize=strlen(Tx); TxSent=0;
    RxSize=0; Rx[0]=0; Stage=stage; Deadline=FS_Monotonic()+(stage==6?95:5);
}
static void step(void) {
    if(!Stage) return;
    if(FS_Monotonic()>Deadline) { Stage=0; result(0,"modem timeout; no retry"); return; }
    if(TxSent<TxSize) {
        int n;
#ifdef FS_WITH_HWLIB
        n=uart_write_port(&Uart,(uint8_t*)Tx+TxSent,(uint32_t)(TxSize-TxSent));
#else
        n=(int)write(Port,Tx+TxSent,TxSize-TxSent);
        if(n<0&&(errno==EAGAIN||errno==EINTR)) n=0;
#endif
        if(n<0) { Stage=0; result(0,"UART write failed"); return; }
        TxSent+=(size_t)n;
        if(TxSent<TxSize) return;
    }
    int n=receive_bytes(Rx+RxSize,sizeof Rx-1-RxSize);
    if(n<0) { Stage=0; result(0,"UART read failed"); return; }
    RxSize+=(size_t)n; Rx[RxSize]=0;
    if(strstr(Rx,"\r\nERROR\r\n")) { Stage=0; result(0,"modem ERROR; no retry"); return; }
    if(RxSize==sizeof Rx-1) { Stage=0; result(0,"modem response too long"); return; }
    if(Stage==4) { if(strstr(Rx,"READY\r\n")) issue(Beacon,5); return; }
    if(!strstr(Rx,"\r\nOK\r\n")) return;
    switch(Stage) {
        case 1: issue("ATE0",2); break;
        case 2: issue("AT&K0",3); break;
        case 3: issue("AT+SBDWT",4); break;
        case 5:
            if(strstr(Rx,"\r\n0\r\n")) issue("AT+SBDIX",6);
            else { Stage=0; result(0,"modem rejected MO buffer write"); }
            break;
        case 6: {
            unsigned mo,seq,mt,msn,len,queued;
            const char *p=strstr(Rx,"+SBDIX:");
            int ok=p&&sscanf(p,"+SBDIX: %u, %u, %u, %u, %u, %u",&mo,&seq,&mt,&msn,&len,&queued)==6;
            char text[160];
            if(ok) snprintf(text,sizeof text,"SBD session complete: MO=%u MOMSN=%u",mo,seq);
            else snprintf(text,sizeof text,"malformed SBDIX response");
            Stage=0; result(ok&&(mo<=4),text); break;
        }
        default: break;
    }
}
void FS_COMMS_AppMain(void) {
    if(FS_AppInit(&App,"FS_COMMS",FS_COMMS_CMD_MID)!=CFE_SUCCESS) { CFE_ES_ExitApp(App.Run); return; }
    while(CFE_ES_RunLoop(&App.Run)) {
        CFE_SB_Buffer_t *buf=NULL;
        if(FS_Receive(&App,&buf,20)>0) {
            if(FS_Code(&buf->Msg)==1 && FS_Validate(&buf->Msg,sizeof(FS_BeaconRequest))) {
                Requests++;
                FS_BeaconRequest request; memcpy(&request,buf,sizeof request);
                size_t size=strnlen(request.Text,sizeof request.Text);
                if(Stage) result(0,"busy: beacon dropped; no queue");
                else if(size==0||size>340||strchr(request.Text,'\r')||strchr(request.Text,'\n')) result(0,"invalid beacon text");
                else if(Port<0 && open_uart()) result(0,"UART2 open failed");
                else {
#ifdef FS_WITH_HWLIB
                    uart_flush(&Uart);
#else
                    tcflush(Port,TCIFLUSH);
#endif
                    memcpy(Beacon,request.Text,size+1); issue("AT",1);
                }
            } else if(FS_Code(&buf->Msg)!=0 || !FS_Validate(&buf->Msg,sizeof(FS_Command))) App.Errors++;
        }
        step();
    }
#ifdef FS_WITH_HWLIB
    if(Port>=0) uart_close_port(&Uart);
#else
    if(Port>=0) close(Port);
#endif
    CFE_ES_ExitApp(App.Run);
}
