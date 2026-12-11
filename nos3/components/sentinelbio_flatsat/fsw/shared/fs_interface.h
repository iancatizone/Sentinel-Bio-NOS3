#ifndef FS_INTERFACE_H
#define FS_INTERFACE_H
#include <stdint.h>
/* Exclusive FlatSat ABI v1. Packed LE payloads; CCSDS headers remain network order. */
#define FS_CDH_CMD_MID     0x19D0
#define FS_EPS_CMD_MID     0x19D1
#define FS_HEALTH_CMD_MID  0x19D2
#define FS_PAYLOAD_CMD_MID 0x19D3
#define FS_COMMS_CMD_MID   0x19D4
#define FS_COMMS_REPLY_MID 0x09D6
#define FS_CDH_TLM_MID     0x09D0
#define FS_EPS_TLM_MID     0x09D1
#define FS_HEALTH_TLM_MID  0x09D2
#define FS_PAYLOAD_TLM_MID 0x09D3
#define FS_REPLY_TLM_MID   0x09D4
#define FS_PAYLOAD_REPLY_MID 0x09D5
#define FS_CC_NOOP 0
#define FS_CC_STATUS 1
#define FS_CC_BEACON 2
#define FS_CC_MODE_SAFE 3
#define FS_CC_MODE_NOMINAL 4
#define FS_CC_PAYLOAD_ON 5
#define FS_CC_PAYLOAD_OFF 6
#define FS_CC_EPS 7
#define FS_CC_HELP 8
#define FS_CC_SEND_BEACON 9
#define FS_BEACON_CAP 341
#define FS_PAYLOAD_ON 1
#define FS_PAYLOAD_OFF 2
#define FS_PAYLOAD_STATUS 3
#define FS_SET_INPUT 1
#define FS_RESET_INPUT 2
#define FS_MODE_BOOT 0
#define FS_MODE_NOMINAL 1
#define FS_MODE_SAFE 2
#define FS_REPLY_CAP 2048
#define FS_SCHEMA_VERSION 1
#pragma pack(push,1)
typedef struct {
    double VoltageV, CurrentA, PowerW;
    uint8_t Ok;
    char Error[80];
} FS_Rail;
typedef struct {
    double Timestamp;
    FS_Rail Rails[3]; /* 3V3, 5V, 12V */
    double TotalPowerW;
    uint32_t SampleCount, ErrorCount;
} FS_Eps;
typedef struct {
    double Timestamp, UptimeSeconds;
    char Hostname[64];
    double Load[3];
    uint64_t MemoryTotalKb, MemoryAvailableKb;
    double MemoryUsedPercent;
    uint64_t DiskTotalBytes, DiskFreeBytes;
    double DiskUsedPercent, CpuMaxC, CpuAverageC;
    uint32_t CpuZoneCount;
    uint8_t CpuTemperatureValid;
} FS_Health;
typedef struct {
    double Timestamp;
    uint32_t SampleIndex;
    double WavelengthNm, IntensityCounts;
    uint8_t PowerOn, HasData;
} FS_Payload;
typedef struct {
    double Timestamp, UptimeSeconds, HealthAgeSeconds, PayloadAgeSeconds;
    uint32_t CommandCount, CommandErrorCount, ModeChanges;
    uint8_t Mode, HealthPresent, PayloadPresent, EpsPresent;
    FS_Eps Eps;
} FS_Status;
typedef struct { uint32_t CommandCount; uint16_t Code; uint8_t Success; char Text[FS_REPLY_CAP]; } FS_Reply;
#pragma pack(pop)
#endif
