#ifndef FS_APP_H
#define FS_APP_H
#include "cfe.h"
#include "fs_core.h"
#include <stddef.h>
#pragma pack(push,1)
typedef struct { CFE_MSG_CommandHeader_t Header; } FS_Command;
typedef struct { CFE_MSG_CommandHeader_t Header; FS_Eps Data; } FS_EpsInput;
typedef struct { CFE_MSG_CommandHeader_t Header; char Text[FS_BEACON_CAP]; } FS_BeaconRequest;
typedef struct { CFE_MSG_CommandHeader_t Header; FS_Health Data; } FS_HealthInput;
typedef struct { CFE_MSG_TelemetryHeader_t Header; FS_Eps Data; } FS_EpsPacket;
typedef struct { CFE_MSG_TelemetryHeader_t Header; FS_Health Data; } FS_HealthPacket;
typedef struct { CFE_MSG_TelemetryHeader_t Header; FS_Payload Data; } FS_PayloadPacket;
typedef struct { CFE_MSG_TelemetryHeader_t Header; FS_Status Data; } FS_StatusPacket;
typedef struct { CFE_MSG_TelemetryHeader_t Header; FS_Reply Data; } FS_ReplyPacket;
#pragma pack(pop)
/* Ground ABI verified against this repository's CCSDS header option. */
typedef char FS_CommandHeaderMustBe8[(sizeof(CFE_MSG_CommandHeader_t)==8)?1:-1];
typedef char FS_TlmHeaderMustBe16[(sizeof(CFE_MSG_TelemetryHeader_t)==16)?1:-1];
typedef struct { CFE_SB_PipeId_t Pipe; uint32 Run; uint32 Errors; } FS_App;
int32 FS_AppInit(FS_App *app,const char *name,uint16 cmd_mid);
int FS_Subscribe(FS_App *app,uint16 mid);
int FS_Receive(FS_App *app,CFE_SB_Buffer_t **buf,int32 timeout);
int FS_Validate(const CFE_MSG_Message_t *msg,size_t expected);
unsigned FS_Mid(const CFE_MSG_Message_t *msg);
unsigned FS_Code(const CFE_MSG_Message_t *msg);
void FS_Publish(void *packet,size_t size,uint16 mid);
int FS_SendCommand(uint16 mid,uint8 code);
double FS_Now(void);
double FS_Monotonic(void);
const char *FS_Env(const char *name,const char *fallback);
int FS_UdpBind(unsigned port);
void FS_EPS_AppMain(void);
void FS_HEALTH_AppMain(void);
void FS_PAYLOAD_AppMain(void);
void FS_CDH_AppMain(void);
#endif
