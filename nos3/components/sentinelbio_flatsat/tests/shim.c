#include "fs_core.h"
#include <stdio.h>
#include <stdlib.h>
static FS_Mission Mission;
static char Text[4096];
void Test_Reset(double now) { FS_MissionInit(&Mission,now); }
int Test_Eps(FS_Eps *p) { return FS_OnEps(&Mission,p); }
int Test_Health(FS_Health *p) { return FS_OnHealth(&Mission,p); }
void Test_Payload(FS_Payload *p) { FS_OnPayload(&Mission,p); }
int Test_Mode(int mode) { return FS_SetMode(&Mission,(uint8_t)mode); }
const char *Test_Status(double now) { FS_FormatStatus(&Mission,now,Text,sizeof Text); return Text; }
const char *Test_Beacon(double now) { FS_FormatBeacon(&Mission,now,Text,sizeof Text); return Text; }
const char *Test_FormatEps(FS_Eps *p) { FS_FormatEps(p,Text,sizeof Text); return Text; }
unsigned Test_RecentCount(void) { return Mission.RecentCount; }
unsigned Test_RecentNext(void) { return Mission.RecentNext; }
size_t Test_Size(unsigned kind) {
    switch(kind) { case 0:return sizeof(FS_Rail); case 1:return sizeof(FS_Eps); case 2:return sizeof(FS_Health); case 3:return sizeof(FS_Payload); case 4:return sizeof(FS_Status); default:return sizeof(FS_Reply); }
}
