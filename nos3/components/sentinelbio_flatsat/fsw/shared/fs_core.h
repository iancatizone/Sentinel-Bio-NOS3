#ifndef FS_CORE_H
#define FS_CORE_H
#include "fs_interface.h"
#include <stddef.h>
typedef struct {
    uint8_t Mode, HealthPresent, PayloadPresent, EpsPresent;
    uint32_t ModeChanges, CommandCount, CommandErrorCount;
    double BootTime;
    FS_Eps Eps;
    FS_Health Health;
    FS_Payload Payload;
    /* The original deque retains the most recent 120 labeled packets. */
    struct { uint8_t Source; union { FS_Eps Eps; FS_Health Health; FS_Payload Payload; } Data; } Recent[120];
    uint32_t RecentNext, RecentCount;
} FS_Mission;
void FS_MissionInit(FS_Mission *s,double now);
int FS_OnEps(FS_Mission *s,const FS_Eps *p);
int FS_OnHealth(FS_Mission *s,const FS_Health *p);
void FS_OnPayload(FS_Mission *s,const FS_Payload *p);
int FS_SetMode(FS_Mission *s,uint8_t mode);
const char *FS_ModeName(uint8_t mode);
void FS_GetStatus(const FS_Mission *s,double now,FS_Status *p);
int FS_FormatStatus(const FS_Mission *s,double now,char *dst,size_t cap);
int FS_FormatBeacon(const FS_Mission *s,double now,char *dst,size_t cap);
int FS_FormatEps(const FS_Eps *p,char *dst,size_t cap);
int FS_FormatHealth(const FS_Health *p,char *dst,size_t cap);
int FS_FormatPayload(const FS_Payload *p,char *dst,size_t cap);
void FS_MakeEps(FS_Eps *p);
void FS_MakePayload(FS_Payload *p,uint32_t *index,int on,double now,uint32_t *rng);
#endif
