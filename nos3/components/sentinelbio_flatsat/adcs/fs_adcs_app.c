#include "fs_app.h"
#include "adcs.h"
#include "adcs_wire.h"
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static FS_App App;
static AdcsState State;
static AdcsDevice Device;
static AdcsPublisher Publisher;
static AdcsConfig Config={.kp=1.5e-6,.kd=4e-6,.bdot_gain=2500,.dipole_max=0.2,
                          .sun_axis={1,0,0},.nadir_axis={0,0,1}};
static const char *Host;
static unsigned Sequence, Missed;
static struct { CFE_MSG_TelemetryHeader_t Header; char Json[ADCS_JSON_CAP]; } Packet;

static bool axis_config(const char *env, AdcsVec *axis)
{
    const char *s=getenv(env);
    if(!s) return true;
    char trailing;
    AdcsVec v;
    if(sscanf(s,"%lf,%lf,%lf %c",&v.x,&v.y,&v.z,&trailing)!=3 || !adcs_unit(&v)) return false;
    *axis=v;
    return true;
}

static bool gain_config(const char *env, double *value, double minimum, double maximum)
{
    const char *s=getenv(env);
    if(!s) return true;
    char *end;
    double result=strtod(s,&end);
    if(end==s || *end || !isfinite(result) || result<minimum || result>maximum) return false;
    *value=result;
    return true;
}

static bool blank(void)
{
    char reply[32];
    return !adcs_device_request(&Device,Host,"OFF\n",reply,sizeof reply) && !strcmp(reply,"OFF");
}

static void settle(void)
{
    struct timespec delay={.tv_nsec=(long)(ADCS_SETTLE_S*1e9)};
    while(nanosleep(&delay,&delay)<0 && errno==EINTR) {}
}

static bool read_sample(AdcsSample *s)
{
    char wire[512], trailing;
    if(adcs_device_request(&Device,Host,"READ\n",wire,sizeof wire)) return false;
    double v[14];
    unsigned flags;
    if(sscanf(wire,"READ %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf %lf %u %lf %c",
              &v[0],&v[1],&v[2],&v[3],&v[4],&v[5],&v[6],&v[7],&v[8],&v[9],
              &v[10],&v[11],&v[12],&flags,&v[13],&trailing)!=15 || flags>15) return false;
    for(unsigned i=0;i<14;i++) if(!isfinite(v[i])) return false;
    if(fabs(v[1])>90 || fabs(v[2])>180 || v[3]< -500 || v[3]>2000000 || v[13]<15) return false;
    *s=(AdcsSample){.utc=v[0],.latitude_deg=v[1],.longitude_deg=v[2],.height_m=v[3],
                    .gyro={v[4],v[5],v[6]},.magnetic={v[7],v[8],v[9]},.sun={v[10],v[11],v[12]},
                    .quiet_ms=v[13],.valid=flags};
    if(adcs_norm(s->gyro)>10) s->valid&=~ADCS_GYRO;
    if(adcs_norm(s->magnetic)>0.002) s->valid&=~ADCS_MAG;
    if(adcs_norm(s->sun)<0.5 || adcs_norm(s->sun)>1.5) s->valid&=~ADCS_SUN_SENSOR;
    return true;
}

static bool drive(AdcsVec duty, AdcsVec *current)
{
    char reply[128], line[128], trailing;
    snprintf(line,sizeof line,"SET %.8f %.8f %.8f\n",duty.x,duty.y,duty.z);
    if(adcs_device_request(&Device,Host,line,reply,sizeof reply)) return false;
    if(sscanf(reply,"SET %lf %lf %lf %c",&current->x,&current->y,&current->z,&trailing)!=3 ||
       !isfinite(current->x) || !isfinite(current->y) || !isfinite(current->z) ||
       adcs_norm(*current)>10) {
        *current=(AdcsVec){0};
        return false;
    }
    return true;
}

static void cycle(double tick, double dt)
{
    AdcsSample sample={0};
    double quiet=0;
    bool off=blank(), sampled=false;
    if(off) {
        double start=adcs_monotonic();
        settle();
        quiet=(adcs_monotonic()-start)*1000;
        sampled=read_sample(&sample);
    }
    adcs_step(&State,&sample,&Config,dt);
    AdcsVec duty=adcs_scale(State.dipole,1/Config.dipole_max), current={0};
    bool current_valid=off;
    bool applied=false;
    if(sampled && State.mode!=ADCS_SAFE && adcs_norm(duty)>0) {
        applied=drive(duty,&current);
        current_valid=applied;
        if(!applied) (void)blank();
    }
    AdcsQuat q=State.filter.q;
    memset(Packet.Json,0,sizeof Packet.Json);
    int n=snprintf(Packet.Json,sizeof Packet.Json,
        "{\"schema\":\"sentinelbio.adcs.v1\",\"seq\":%u,\"mode\":\"%s\","
        "\"packet_unix\":%.6f,\"sample_unix\":%.6f,\"tick_monotonic_s\":%.6f,\"dt_s\":%.6f,"
        "\"missed_ticks\":%u,\"sensor_flags\":%u,\"sensor_packet_ok\":%s,"
        "\"lat_deg\":%.8g,\"lon_deg\":%.8g,\"height_m\":%.8g,"
        "\"magnetic_T\":[%.9g,%.9g,%.9g],\"gyro_rad_s\":[%.9g,%.9g,%.9g],"
        "\"sun_body\":[%.9g,%.9g,%.9g],\"q_body_to_ecef_wxyz\":[%.9g,%.9g,%.9g,%.9g],"
        "\"estimated_rate_body_rad_s\":[%.9g,%.9g,%.9g],\"estimate_valid\":%s,"
        "\"gyro_bias_rad_s\":[%.9g,%.9g,%.9g],"
        "\"dipole_Am2\":[%.9g,%.9g,%.9g],\"signed_pwm\":[%.9g,%.9g,%.9g],"
        "\"torquer_current_A\":[%.9g,%.9g,%.9g],\"torquer_current_valid\":%s,"
        "\"actuation_applied\":%s,\"blank_ack\":%s,\"flight_off_to_read_ms\":%.6f,\"sim_quiet_ms\":%.6f}",
        ++Sequence,adcs_mode_name(State.mode),FS_Now(),sample.utc,tick,dt,Missed,sample.valid,
        sampled?"true":"false",sample.latitude_deg,sample.longitude_deg,sample.height_m,
        sample.magnetic.x,sample.magnetic.y,sample.magnetic.z,sample.gyro.x,sample.gyro.y,sample.gyro.z,
        sample.sun.x,sample.sun.y,sample.sun.z,q.w,q.x,q.y,q.z,
        State.rate.x,State.rate.y,State.rate.z,State.estimate_valid?"true":"false",
        State.filter.bias.x,State.filter.bias.y,State.filter.bias.z,State.dipole.x,State.dipole.y,State.dipole.z,
        duty.x,duty.y,duty.z,current.x,current.y,current.z,current_valid?"true":"false",
        applied?"true":"false",off?"true":"false",quiet,sample.quiet_ms);
    if(n<0 || (size_t)n>=sizeof Packet.Json-1) return;
    FS_Publish(&Packet,sizeof Packet,ADCS_TLM_MID);
    Packet.Json[n]='\n';
    Packet.Json[n+1]=0;
    adcs_publisher_send(&Publisher,Packet.Json);
}

void FS_ADCS_AppMain(void)
{
    if(FS_AppInit(&App,"FS_ADCS",ADCS_CMD_MID)!=CFE_SUCCESS) { CFE_ES_ExitApp(App.Run); return; }
    adcs_set_mode(&State,ADCS_SAFE);
    Host=FS_Env("FS_ADCS_DEVICE_HOST","127.0.0.1");
    bool configured=axis_config("FS_ADCS_SUN_AXIS",&Config.sun_axis) &&
        axis_config("FS_ADCS_NADIR_AXIS",&Config.nadir_axis) &&
        gain_config("FS_ADCS_KP",&Config.kp,0,0.01) && gain_config("FS_ADCS_KD",&Config.kd,0,0.01) &&
        gain_config("FS_ADCS_BDOT",&Config.bdot_gain,0,100000) &&
        gain_config("FS_ADCS_DIPOLE_MAX",&Config.dipole_max,0.001,10);
    if(!configured || adcs_publisher_open(&Publisher,FS_Env("FS_BIND","127.0.0.1"))) {
        CFE_ES_WriteToSysLog("FS_ADCS invalid configuration or TCP 9200 bind failure\n");
        (void)blank();
        CFE_ES_ExitApp(CFE_ES_RunStatus_APP_ERROR);
        return;
    }
    double next=adcs_monotonic(), last=next-ADCS_PERIOD_S;
    while(CFE_ES_RunLoop(&App.Run)) {
        double now=adcs_monotonic();
        if(now>=next) {
            unsigned skipped=(unsigned)((now-next)/ADCS_PERIOD_S);
            Missed+=skipped;
            next+=(skipped+1)*ADCS_PERIOD_S;
            cycle(now,now-last);
            last=now;
        }
        int32 timeout=(int32)fmax(1,ceil((next-adcs_monotonic())*1000));
        CFE_SB_Buffer_t *buf=NULL;
        if(FS_Receive(&App,&buf,timeout)>0 && FS_Validate(&buf->Msg,sizeof(FS_Command))) {
            unsigned code=FS_Code(&buf->Msg);
            if(code>=ADCS_SAFE && code<=ADCS_NADIR && code!=State.mode) {
                (void)blank();
                adcs_set_mode(&State,code);
                CFE_EVS_SendEvent(2,CFE_EVS_EventType_INFORMATION,"FS_ADCS mode %s",adcs_mode_name(code));
            }
        }
    }
    (void)blank();
    adcs_publisher_close(&Publisher);
    CFE_ES_ExitApp(App.Run);
}
