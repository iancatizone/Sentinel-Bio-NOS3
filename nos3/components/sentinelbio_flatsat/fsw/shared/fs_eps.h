#ifndef FS_EPS_H
#define FS_EPS_H
#include <stddef.h>
#include <stdint.h>
#define FS_EPS_RAIL_COUNT 3
#define FS_EPS_JSON_CAPACITY 2048
#define FS_EPS_MAX_CLIENTS 8
/* Rail order: 3V3, 5V, 12V. Engineering units: volts, amps, watts. */
typedef struct { double voltage_v, current_a; uint8_t ok; const char *error; } FS_EPS_Rail;
typedef struct { char json[FS_EPS_JSON_CAPACITY]; size_t length; uint64_t sequence; } FS_EPS_Cache;
typedef struct {
    int fd; char pending[FS_EPS_JSON_CAPACITY]; size_t length, sent;
    double next_send, pending_since;
} FS_EPS_Client;
typedef struct {
    int listener; FS_EPS_Cache cache; FS_EPS_Client clients[FS_EPS_MAX_CLIENTS];
} FS_EPS_Server;
/* Single-owner API: call update/step from the same task. No hardware access. */
int FS_EPS_Format(FS_EPS_Cache *cache, const FS_EPS_Rail rails[3], const char *utc_timestamp);
int FS_EPS_Open(FS_EPS_Server *server, const char *ipv4, uint16_t port);
int FS_EPS_Update(FS_EPS_Server *server, const FS_EPS_Rail rails[3], const char *utc_timestamp);
int FS_EPS_Step(FS_EPS_Server *server, double monotonic_seconds);
void FS_EPS_Close(FS_EPS_Server *server);
#endif
