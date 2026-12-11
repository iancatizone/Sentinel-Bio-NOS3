#include "fs_app.h"
#include <glob.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <unistd.h>
static FS_App App;
static FS_HealthPacket Packet;
static FS_Health Sim;
static int valid(const FS_Health *p) {
    return isfinite(p->UptimeSeconds) && p->UptimeSeconds>=0 &&
        isfinite(p->MemoryUsedPercent) && p->MemoryUsedPercent>=0 && p->MemoryUsedPercent<=100 &&
        isfinite(p->DiskUsedPercent) && p->DiskUsedPercent>=0 && p->DiskUsedPercent<=100 &&
        p->MemoryTotalKb>0 && p->MemoryAvailableKb<=p->MemoryTotalKb && p->DiskTotalBytes>0 && p->DiskFreeBytes<=p->DiskTotalBytes &&
        isfinite(p->Load[0]) && isfinite(p->Load[1]) && isfinite(p->Load[2]) && p->Load[0]>=0 && p->Load[1]>=0 && p->Load[2]>=0 &&
        isfinite(p->CpuMaxC) && isfinite(p->CpuAverageC) && p->CpuTemperatureValid<=1;
}
static void defaults(void) {
    memset(&Sim,0,sizeof Sim); snprintf(Sim.Hostname,sizeof Sim.Hostname,"portenta-x8-sim");
    Sim.MemoryTotalKb=2001548; Sim.MemoryAvailableKb=1600312; Sim.MemoryUsedPercent=20.0;
    Sim.DiskTotalBytes=14586617856ULL; Sim.DiskFreeBytes=10685046784ULL; Sim.DiskUsedPercent=26.7;
    Sim.Load[0]=0.00341796875; Sim.Load[1]=0.00830078125; Sim.Load[2]=0;
    Sim.CpuMaxC=Sim.CpuAverageC=62; Sim.CpuZoneCount=1; Sim.CpuTemperatureValid=1;
}
static int linux_health(FS_Health *p) {
    memset(p,0,sizeof *p); gethostname(p->Hostname,sizeof p->Hostname-1);
    FILE *f=fopen("/proc/uptime","r"); if(!f) return -1;
    int count=fscanf(f,"%lf",&p->UptimeSeconds); fclose(f); if(count!=1) return -1;
    double loads[3]; if(getloadavg(loads,3)!=3) return -1; memcpy(p->Load,loads,sizeof loads);
    f=fopen("/proc/meminfo","r"); if(!f) return -1;
    char line[256]; unsigned long long value;
    while(fgets(line,sizeof line,f)) {
        if(sscanf(line,"MemTotal: %llu kB",&value)==1) p->MemoryTotalKb=value;
        if(sscanf(line,"MemAvailable: %llu kB",&value)==1) p->MemoryAvailableKb=value;
    }
    fclose(f); if(!p->MemoryTotalKb) return -1;
    p->MemoryUsedPercent=nearbyint(1000.0*(p->MemoryTotalKb-p->MemoryAvailableKb)/p->MemoryTotalKb)/10;
    struct statvfs disk; if(statvfs("/",&disk)) return -1;
    p->DiskTotalBytes=(uint64_t)disk.f_blocks*disk.f_frsize; p->DiskFreeBytes=(uint64_t)disk.f_bavail*disk.f_frsize;
    if(!p->DiskTotalBytes) return -1;
    p->DiskUsedPercent=nearbyint(1000.0*(p->DiskTotalBytes-p->DiskFreeBytes)/p->DiskTotalBytes)/10;
    glob_t paths={0}; double sum=0,max=-1e9;
    if(glob("/sys/class/thermal/thermal_zone*/temp",0,NULL,&paths)==0) {
        for(size_t i=0;i<paths.gl_pathc;i++) {
            f=fopen(paths.gl_pathv[i],"r"); if(!f) continue;
            double temp=0; count=fscanf(f,"%lf",&temp); fclose(f);
            if(count==1 && isfinite(temp)) { temp/=1000; sum+=temp; if(temp>max) max=temp; p->CpuZoneCount++; }
        }
    }
    globfree(&paths);
    if(p->CpuZoneCount) { p->CpuTemperatureValid=1; p->CpuMaxC=nearbyint(max*10)/10; p->CpuAverageC=nearbyint(sum/p->CpuZoneCount*10)/10; }
    return 0;
}
void FS_HEALTH_AppMain(void) {
    if(FS_AppInit(&App,"FS_HEALTH",FS_HEALTH_CMD_MID)!=CFE_SUCCESS) { CFE_ES_ExitApp(App.Run); return; }
    defaults(); double boot=FS_Monotonic(),next=boot,sim_base=boot;
    int simulate=!strcmp(FS_Env("FS_HEALTH_BACKEND",FS_DEFAULT_HEALTH_BACKEND),"sim");
    while(CFE_ES_RunLoop(&App.Run)) {
        CFE_SB_Buffer_t *buf=NULL;
        if(FS_Receive(&App,&buf,50)>0) {
            unsigned code=FS_Code(&buf->Msg);
            if(code==FS_SET_INPUT && FS_Validate(&buf->Msg,sizeof(FS_HealthInput)) && simulate) {
                FS_HealthInput input; memcpy(&input,buf,sizeof input);
                if(valid(&input.Data)) { Sim=input.Data; Sim.Hostname[63]=0; sim_base=FS_Monotonic(); } else App.Errors++;
            } else if(code==FS_RESET_INPUT && FS_Validate(&buf->Msg,sizeof(FS_Command)) && simulate) { defaults(); sim_base=FS_Monotonic(); }
            else if(code!=0 || !FS_Validate(&buf->Msg,sizeof(FS_Command))) App.Errors++;
        }
        double now=FS_Monotonic();
        if(now>=next) {
            next=now+5;
            if(simulate) { Packet.Data=Sim; Packet.Data.UptimeSeconds+=now-sim_base; }
            else if(linux_health(&Packet.Data)) { App.Errors++; continue; }
            Packet.Data.Timestamp=FS_Now(); FS_Publish(&Packet,sizeof Packet,FS_HEALTH_TLM_MID);
        }
    }
    CFE_ES_ExitApp(App.Run);
}
