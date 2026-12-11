#include "fs_core.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
static const char *RailNames[3]={"3V3","5V","12V"};
static const double RailMin[3]={3.0,4.5,10.8};
static double rounded(double x,int n) { double scale=pow(10.0,n); return nearbyint(x*scale)/scale; }
static int add(char *s,size_t cap,size_t *n,const char *fmt,...) {
    va_list ap; va_start(ap,fmt); int k=vsnprintf(s+*n,cap-*n,fmt,ap); va_end(ap);
    if(k<0 || (size_t)k>=cap-*n) return -1;
    *n+=(size_t)k; return 0;
}
static int quote(char *s,size_t cap,size_t *n,const char *value,size_t max) {
    if(add(s,cap,n,"\"")) return -1;
    for(size_t i=0;i<max && value[i];i++) {
        unsigned char c=(unsigned char)value[i];
        if(c=='"'||c=='\\') { if(add(s,cap,n,"\\%c",c)) return -1; }
        else if(c<32) { if(add(s,cap,n,"\\u%04x",c)) return -1; }
        else if(add(s,cap,n,"%c",c)) return -1;
    }
    return add(s,cap,n,"\"");
}
const char *FS_ModeName(uint8_t mode) { return mode==FS_MODE_SAFE?"SAFE":mode==FS_MODE_NOMINAL?"NOMINAL":"BOOT"; }
void FS_MissionInit(FS_Mission *s,double now) { memset(s,0,sizeof *s); s->BootTime=now; }
int FS_SetMode(FS_Mission *s,uint8_t mode) {
    if(s->Mode==mode) return 0;
    s->Mode=mode; s->ModeChanges++; return 1;
}
static unsigned recent(FS_Mission *s,uint8_t source) {
    unsigned i=s->RecentNext; s->Recent[i].Source=source; s->RecentNext=(i+1)%120;
    if(s->RecentCount<120) s->RecentCount++;
    return i;
}
int FS_OnEps(FS_Mission *s,const FS_Eps *p) {
    s->Eps=*p; s->EpsPresent=1; s->Recent[recent(s,1)].Data.Eps=*p;
    for(int i=0;i<3;i++) if(p->Rails[i].Ok && p->Rails[i].VoltageV<RailMin[i])
        return FS_SetMode(s,FS_MODE_SAFE);
    return 0;
}
int FS_OnHealth(FS_Mission *s,const FS_Health *p) {
    s->Health=*p; s->HealthPresent=1; s->Recent[recent(s,2)].Data.Health=*p;
    if(s->Mode==FS_MODE_BOOT) FS_SetMode(s,FS_MODE_NOMINAL);
    if(p->MemoryUsedPercent>90 || p->Load[0]>4.0) return FS_SetMode(s,FS_MODE_SAFE);
    return 0;
}
void FS_OnPayload(FS_Mission *s,const FS_Payload *p) {
    s->Payload=*p; s->PayloadPresent=1; s->Recent[recent(s,3)].Data.Payload=*p;
}
void FS_GetStatus(const FS_Mission *s,double now,FS_Status *p) {
    memset(p,0,sizeof *p); p->Timestamp=now; p->UptimeSeconds=now-s->BootTime;
    p->HealthAgeSeconds=s->HealthPresent?now-s->Health.Timestamp:-1;
    p->PayloadAgeSeconds=s->PayloadPresent?now-s->Payload.Timestamp:-1;
    p->CommandCount=s->CommandCount; p->CommandErrorCount=s->CommandErrorCount;
    p->ModeChanges=s->ModeChanges; p->Mode=s->Mode;
    p->HealthPresent=s->HealthPresent; p->PayloadPresent=s->PayloadPresent; p->EpsPresent=s->EpsPresent;
    p->Eps=s->Eps;
}
void FS_MakeEps(FS_Eps *p) {
    p->TotalPowerW=0;
    for(int i=0;i<3;i++) {
        FS_Rail *r=&p->Rails[i];
        if(r->Ok && (!isfinite(r->VoltageV)||!isfinite(r->CurrentA)||!isfinite(r->VoltageV*r->CurrentA))) {
            r->Ok=0; snprintf(r->Error,sizeof r->Error,"nonfinite sensor reading");
        }
        if(r->Ok) {
            /* Python computes power from the unrounded readings first. */
            r->PowerW=rounded(r->VoltageV*r->CurrentA,5);
            r->VoltageV=rounded(r->VoltageV,4); r->CurrentA=rounded(r->CurrentA,5);
            p->TotalPowerW+=r->PowerW;
        } else { r->VoltageV=r->CurrentA=r->PowerW=0; }
    }
    p->TotalPowerW=rounded(p->TotalPowerW,5);
}
int FS_FormatEps(const FS_Eps *p,char *dst,size_t cap) {
    if(!dst || !cap) return -1;
    size_t n=0; char stamp[64],date[40];
    time_t sec=(time_t)p->Timestamp; struct tm utc;
    if(!gmtime_r(&sec,&utc) || !strftime(date,sizeof date,"%Y-%m-%dT%H:%M:%S",&utc)) return -1;
    snprintf(stamp,sizeof stamp,"%s.%06u+00:00",date,(unsigned)((p->Timestamp-floor(p->Timestamp))*1000000));
    if(add(dst,cap,&n,"{\"subsystem\":\"eps\",\"timestamp\":\"%s\",\"rails\":{",stamp)) return -1;
    for(int i=0;i<3;i++) {
        const FS_Rail *r=&p->Rails[i];
        if(add(dst,cap,&n,"%s\"%s\":{",i?",":"",RailNames[i])) return -1;
        if(r->Ok) { if(add(dst,cap,&n,"\"voltage_v\":%.4f,\"current_a\":%.5f,\"power_w\":%.5f,\"ok\":true}",r->VoltageV,r->CurrentA,r->PowerW)) return -1; }
        else if(add(dst,cap,&n,"\"voltage_v\":null,\"current_a\":null,\"power_w\":null,\"ok\":false,\"error\":") ||
                quote(dst,cap,&n,r->Error,sizeof r->Error) || add(dst,cap,&n,"}")) return -1;
    }
    return add(dst,cap,&n,"},\"total_power_w\":%.5f}",p->TotalPowerW)?-1:(int)n;
}
int FS_FormatHealth(const FS_Health *p,char *dst,size_t cap) {
    if(!dst||!cap) return -1;
    size_t n=0;
    if(add(dst,cap,&n,"{\"timestamp_unix\":%.6f,\"hostname\":",p->Timestamp) || quote(dst,cap,&n,p->Hostname,sizeof p->Hostname) ||
       add(dst,cap,&n,",\"uptime_seconds\":%.3f,\"load_average\":{\"1min\":%.8g,\"5min\":%.8g,\"15min\":%.8g},\"memory\":{\"total_kb\":%llu,\"available_kb\":%llu,\"used_percent\":%.1f},\"disk\":{\"total_bytes\":%llu,\"free_bytes\":%llu,\"used_percent\":%.1f},\"cpu_temperature\":",
          p->UptimeSeconds,p->Load[0],p->Load[1],p->Load[2],(unsigned long long)p->MemoryTotalKb,(unsigned long long)p->MemoryAvailableKb,p->MemoryUsedPercent,
          (unsigned long long)p->DiskTotalBytes,(unsigned long long)p->DiskFreeBytes,p->DiskUsedPercent)) return -1;
    if(p->CpuTemperatureValid) { if(add(dst,cap,&n,"{\"max_c\":%.1f,\"avg_c\":%.1f,\"zone_count\":%u}",p->CpuMaxC,p->CpuAverageC,(unsigned)p->CpuZoneCount)) return -1; }
    else if(add(dst,cap,&n,"null")) return -1;
    return add(dst,cap,&n,"}")?-1:(int)n;
}
static double uniform(uint32_t *state) { *state=*state*1664525U+1013904223U; return ((double)*state+1)/4294967297.0; }
void FS_MakePayload(FS_Payload *p,uint32_t *index,int on,double now,uint32_t *rng) {
    memset(p,0,sizeof *p); p->Timestamp=now; p->SampleIndex=*index; p->PowerOn=on!=0; p->HasData=p->PowerOn;
    if(on) {
        double wavelength=400+(sin(*index/30.0)+1)/2*300;
        double noise=sqrt(-2*log(uniform(rng)))*cos(6.283185307179586*uniform(rng));
        p->WavelengthNm=rounded(wavelength,2);
        p->IntensityCounts=rounded(1000*exp(-pow(wavelength-550,2)/(2*25*25))+50+5*noise,1);
        (*index)++;
    }
}
int FS_FormatPayload(const FS_Payload *p,char *dst,size_t cap) {
    int n=snprintf(dst,cap,"{\"timestamp_unix\":%.6f,\"subsystem\":\"payload_sim\",\"power\":\"%s\",\"sample_index\":%u,",p->Timestamp,p->PowerOn?"ON":"OFF",(unsigned)p->SampleIndex);
    if(n<0 || (size_t)n>=cap) return -1;
    size_t used=(size_t)n;
    if(p->HasData) return add(dst,cap,&used,"\"data\":{\"wavelength_nm\":%.2f,\"intensity_counts\":%.1f}}",p->WavelengthNm,p->IntensityCounts)?-1:(int)used;
    return add(dst,cap,&used,"\"heartbeat\":true}")?-1:(int)used;
}
int FS_FormatStatus(const FS_Mission *s,double now,char *dst,size_t cap) {
    size_t n=0; char ha[48]="null",pa[48]="null";
    if(s->HealthPresent) snprintf(ha,sizeof ha,"%.6f",now-s->Health.Timestamp);
    if(s->PayloadPresent) snprintf(pa,sizeof pa,"%.6f",now-s->Payload.Timestamp);
    if(add(dst,cap,&n,"{\"mode\":\"%s\",\"mode_changes\":%u,\"uptime_seconds\":%.6f,\"command_count\":%u,\"last_health_age_s\":%s,\"last_payload_age_s\":%s,\"last_eps_present\":%s,\"eps\":",
           FS_ModeName(s->Mode),(unsigned)s->ModeChanges,now-s->BootTime,(unsigned)s->CommandCount,ha,pa,s->EpsPresent?"true":"false")) return -1;
    if(!s->EpsPresent) return add(dst,cap,&n,"null}")?-1:(int)n;
    if(add(dst,cap,&n,"{\"total_power_w\":%.5f,\"rails\":{",s->Eps.TotalPowerW)) return -1;
    for(int i=0;i<3;i++) {
        const FS_Rail *r=&s->Eps.Rails[i]; char v[48]="null",a[48]="null";
        if(r->Ok) { snprintf(v,sizeof v,"%.4f",r->VoltageV); snprintf(a,sizeof a,"%.5f",r->CurrentA); }
        if(add(dst,cap,&n,"%s\"%s\":{\"v\":%s,\"i\":%s}",i?",":"",RailNames[i],v,a)) return -1;
    }
    return add(dst,cap,&n,"}}}")?-1:(int)n;
}
int FS_FormatBeacon(const FS_Mission *s,double now,char *dst,size_t cap) {
    char v[3][48];
    for(int i=0;i<3;i++) {
        if(!s->EpsPresent) snprintf(v[i],sizeof v[i],"-1");
        else if(!s->Eps.Rails[i].Ok) snprintf(v[i],sizeof v[i],"None");
        else snprintf(v[i],sizeof v[i],"%.8g",s->Eps.Rails[i].VoltageV);
    }
    int n=snprintf(dst,cap,"M=%s;MEM=%.8g;LOAD=%.8g;PL=%s;V3=%s;V5=%s;V12=%s;W=%.8g;T=%lld",
         FS_ModeName(s->Mode),s->HealthPresent?s->Health.MemoryUsedPercent:-1,s->HealthPresent?s->Health.Load[0]:-1,
         s->PayloadPresent?(s->Payload.PowerOn?"ON":"OFF"):"?",v[0],v[1],v[2],s->EpsPresent?s->Eps.TotalPowerW:-1,(long long)now);
    return n<0 || (size_t)n>=cap?-1:n;
}
