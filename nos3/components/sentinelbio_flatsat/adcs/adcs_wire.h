#ifndef SENTINELBIO_ADCS_WIRE_H
#define SENTINELBIO_ADCS_WIRE_H
#include "adcs.h"
#include <stddef.h>
#include <netinet/in.h>

typedef struct { struct sockaddr_in address; double retry_at; } AdcsDevice;
typedef struct { int listen_fd, clients[8]; } AdcsPublisher;
typedef struct {
    int fd;
    bool connecting;
    double next_connect, last_rx;
    size_t used;
    char partial[ADCS_JSON_CAP], latest[ADCS_JSON_CAP];
} AdcsFeed;

double adcs_monotonic(void);
int adcs_device_request(AdcsDevice *device, const char *host, const char *request, char *reply, size_t cap);
int adcs_publisher_open(AdcsPublisher *publisher, const char *bind_address);
void adcs_publisher_send(AdcsPublisher *publisher, const char *line);
void adcs_publisher_close(AdcsPublisher *publisher);
bool adcs_feed_tick(AdcsFeed *feed, double now);
void adcs_close(int *fd);
#endif
