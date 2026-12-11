#include "fs_app.h"
#include "fs_eps.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#ifdef FS_WITH_HWLIB
#include "hwlib.h"
static i2c_bus_info_t Buses[3];
static const int Handles[3]={3,2,1};
static const uint8 Addresses[3]={0x44,0x41,0x40};
#endif
static const int PhysicalBuses[3]={2,1,3};
static FS_App App;
static FS_EpsPacket Packet;
static FS_EPS_Server Tcp;
static FS_Eps Injected;
static int Inject, TcpOpen;
static int reg_read(int fd,int index,uint8 reg,uint16 *value) {
    uint8 bytes[2];
#ifdef FS_WITH_HWLIB
    if(fd<0) {
        if(i2c_master_transaction(&Buses[index],Addresses[index],&reg,1,bytes,2,10)!=OS_SUCCESS) return -1;
    } else
#else
    (void)index;
#endif
    {
        if(write(fd,&reg,1)!=1 || read(fd,bytes,2)!=2) return -1;
    }
    *value=((uint16)bytes[0]<<8)|bytes[1]; return 0;
}
static int reg_write(int fd,int index,uint8 reg,uint16 value) {
    uint8 bytes[3]={reg,(uint8)(value>>8),(uint8)value};
#ifdef FS_WITH_HWLIB
    if(fd<0) return i2c_master_transaction(&Buses[index],Addresses[index],bytes,3,NULL,0,10)==OS_SUCCESS?0:-1;
#else
    (void)index;
#endif
    return write(fd,bytes,3)==3?0:-1;
}
static void acquire(FS_Eps *p) {
    const char *backend=FS_Env("FS_EPS_BACKEND",FS_DEFAULT_EPS_BACKEND);
    for(int i=0;i<3;i++) {
        FS_Rail *r=&p->Rails[i]; memset(r,0,sizeof *r);
        int fd=-1,ready=0;
        uint16 bus=0,current=0,config=0,cal=0;
        if(!strcmp(backend,"sim")) {
            if(Inject) *r=Injected.Rails[i];
            else { const double voltages[3]={3.3,5,12}; r->VoltageV=voltages[i]; r->CurrentA=i==1?0.4:0; r->Ok=1; }
            continue;
        }
#ifdef FS_WITH_HWLIB
        if(!strcmp(backend,"nos3")) {
            if(Buses[i].isOpen!=I2C_OPEN && i2c_master_init(&Buses[i])==OS_SUCCESS) Buses[i].isOpen=I2C_OPEN;
            ready=Buses[i].isOpen==I2C_OPEN;
        } else
#endif
        if(!strcmp(backend,"linux")) {
            char path[40]; snprintf(path,sizeof path,"/dev/i2c-%d",PhysicalBuses[i]);
            fd=open(path,O_RDWR); ready=fd>=0 && ioctl(fd,0x0703,0x40)>=0;
        }
        if(ready && !reg_read(fd,i,0,&config) && !reg_read(fd,i,5,&cal)) {
            /* Retain the working simulator's reset/recovery setup. */
            int changed=0,failed=0;
            if(config!=0x399f) { changed=1; failed|=reg_write(fd,i,0,0x399f); }
            if(cal!=4096) { changed=1; failed|=reg_write(fd,i,5,4096); }
            if(changed) snprintf(r->Error,sizeof r->Error,failed?"INA219 setup failed":"INA219 conversion pending after configuration");
            else if(!reg_read(fd,i,2,&bus) && !reg_read(fd,i,4,&current) && !(bus&1) && (bus&2)) {
                r->VoltageV=(bus>>3)*0.004;
                r->CurrentA=((current&0x8000)?(int)current-65536:(int)current)*0.0001;
                r->Ok=1;
            }
        }
        if(fd>=0) close(fd);
        if(!r->Ok && !r->Error[0]) snprintf(r->Error,sizeof r->Error,"INA219 rail %d read failed (%s)",i,backend);
    }
}
void FS_EPS_AppMain(void) {
    if(FS_AppInit(&App,"FS_EPS",FS_EPS_CMD_MID)!=CFE_SUCCESS) { CFE_ES_ExitApp(App.Run); return; }
#ifdef FS_WITH_HWLIB
    for(int i=0;i<3;i++) { Buses[i].handle=Handles[i]; Buses[i].addr=Addresses[i]; Buses[i].speed=100; Buses[i].isOpen=I2C_CLOSED; }
#endif
    TcpOpen=FS_EPS_Open(&Tcp,FS_Env("FS_BIND","127.0.0.1"),9002)==0;
    if(!TcpOpen) { CFE_EVS_SendEvent(2,CFE_EVS_EventType_ERROR,"FS_EPS TCP 9002 bind failed"); App.Run=CFE_ES_RunStatus_APP_ERROR; }
    double next=FS_Monotonic();
    while(CFE_ES_RunLoop(&App.Run)) {
        CFE_SB_Buffer_t *buf=NULL;
        if(FS_Receive(&App,&buf,20)>0) {
            unsigned code=FS_Code(&buf->Msg);
            if(code==FS_SET_INPUT && FS_Validate(&buf->Msg,sizeof(FS_EpsInput)) && !strcmp(FS_Env("FS_EPS_BACKEND",FS_DEFAULT_EPS_BACKEND),"sim")) {
                FS_EpsInput input; memcpy(&input,buf,sizeof input); int valid=1;
                for(int i=0;i<3;i++) if(input.Data.Rails[i].Ok>1 || !isfinite(input.Data.Rails[i].VoltageV) || !isfinite(input.Data.Rails[i].CurrentA)) valid=0;
                if(valid) { Injected=input.Data; for(int i=0;i<3;i++) Injected.Rails[i].Error[79]=0; Inject=1; } else App.Errors++;
            } else if(code==FS_RESET_INPUT && FS_Validate(&buf->Msg,sizeof(FS_Command))) Inject=0;
            else if(code!=0 || !FS_Validate(&buf->Msg,sizeof(FS_Command))) App.Errors++;
        }
        double now=FS_Monotonic();
        if(now>=next) {
            next=now+1; acquire(&Packet.Data); Packet.Data.Timestamp=FS_Now();
            FS_MakeEps(&Packet.Data); Packet.Data.SampleCount++;
            for(int i=0;i<3;i++) if(!Packet.Data.Rails[i].Ok) { Packet.Data.ErrorCount++; break; }
            FS_Publish(&Packet,sizeof Packet,FS_EPS_TLM_MID);
            FS_EPS_Rail rails[3];
            for(int i=0;i<3;i++) { rails[i].voltage_v=Packet.Data.Rails[i].VoltageV; rails[i].current_a=Packet.Data.Rails[i].CurrentA; rails[i].ok=Packet.Data.Rails[i].Ok; rails[i].error=Packet.Data.Rails[i].Error; }
            time_t t=(time_t)Packet.Data.Timestamp; struct tm utc; char stamp[64],date[40]; gmtime_r(&t,&utc);
            strftime(date,sizeof date,"%Y-%m-%dT%H:%M:%S",&utc);
            snprintf(stamp,sizeof stamp,"%s.%06u+00:00",date,(unsigned)((Packet.Data.Timestamp-floor(Packet.Data.Timestamp))*1e6));
            if(FS_EPS_Update(&Tcp,rails,stamp)) App.Errors++;
        }
        if(FS_EPS_Step(&Tcp,now)) { App.Errors++; App.Run=CFE_ES_RunStatus_APP_ERROR; }
    }
    if(TcpOpen) FS_EPS_Close(&Tcp);
#ifdef FS_WITH_HWLIB
    for(int i=0;i<3;i++) if(Buses[i].isOpen==I2C_OPEN) i2c_master_close(&Buses[i]);
#endif
    CFE_ES_ExitApp(App.Run);
}
