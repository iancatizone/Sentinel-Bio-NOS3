#include "adcs_wire.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <netdb.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

double adcs_monotonic(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec+t.tv_nsec/1e9;
}

void adcs_close(int *fd)
{
    if(*fd>=0) close(*fd);
    *fd=-1;
}

static int nonblocking(int fd)
{
    if(fd>=0 && fcntl(fd,F_SETFL,O_NONBLOCK)<0) adcs_close(&fd);
    return fd;
}

static bool wait_fd(int fd, short events, double deadline)
{
    struct pollfd p={.fd=fd,.events=events};
    for(;;) {
        double remaining=deadline-adcs_monotonic();
        if(remaining<=0) return false;
        int result=poll(&p,1,(int)ceil(remaining*1000));
        if(result<0 && errno==EINTR) continue;
        return result>0 && (p.revents&events);
    }
}

static bool connected(int fd)
{
    int error=0;
    socklen_t n=sizeof error;
    return getsockopt(fd,SOL_SOCKET,SO_ERROR,&error,&n)==0 && error==0;
}

int adcs_device_request(AdcsDevice *d, const char *host, const char *request, char *reply, size_t cap)
{
    double deadline=adcs_monotonic()+0.075;
    if(!d->address.sin_family) {
        if(deadline<d->retry_at) return -1;
        struct addrinfo hints={.ai_family=AF_INET,.ai_socktype=SOCK_STREAM}, *result=NULL;
        d->retry_at=deadline+0.5;
        if(getaddrinfo(host,"9201",&hints,&result)!=0) return -1;
        memcpy(&d->address,result->ai_addr,sizeof d->address);
        freeaddrinfo(result);
    }
    int fd=nonblocking(socket(AF_INET,SOCK_STREAM,0));
    if(fd<0) return -1;
    int status=connect(fd,(struct sockaddr *)&d->address,sizeof d->address);
    if(status<0 && (errno!=EINPROGRESS || !wait_fd(fd,POLLOUT,deadline) || !connected(fd))) {
        d->address.sin_family=0;
        adcs_close(&fd);
        return -1;
    }
    size_t pending=strlen(request);
    status=-1;
    while(pending && wait_fd(fd,POLLOUT,deadline)) {
        ssize_t sent=send(fd,request,pending,MSG_NOSIGNAL);
        if(sent<0 && (errno==EAGAIN || errno==EINTR)) continue;
        if(sent<=0) break;
        request+=sent;
        pending-=(size_t)sent;
    }
    size_t used=0;
    while(!pending && cap>used+1 && wait_fd(fd,POLLIN,deadline)) {
        ssize_t got=recv(fd,reply+used,cap-used-1,0);
        if(got<0 && (errno==EAGAIN || errno==EINTR)) continue;
        if(got<=0) break;
        char *end=memchr(reply+used,'\n',(size_t)got);
        if(end) { *end=0; status=0; break; }
        used+=(size_t)got;
    }
    adcs_close(&fd);
    return status;
}

int adcs_publisher_open(AdcsPublisher *p, const char *bind_address)
{
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(ADCS_PORT)};
    for(size_t i=0;i<sizeof p->clients/sizeof p->clients[0];i++) p->clients[i]=-1;
    p->listen_fd=nonblocking(socket(AF_INET,SOCK_STREAM,0));
    if(p->listen_fd<0) return -1;
    int reuse=1;
    setsockopt(p->listen_fd,SOL_SOCKET,SO_REUSEADDR,&reuse,sizeof reuse);
    if(inet_pton(AF_INET,bind_address,&addr.sin_addr)!=1 ||
       bind(p->listen_fd,(struct sockaddr *)&addr,sizeof addr)<0 || listen(p->listen_fd,8)<0) {
        adcs_close(&p->listen_fd);
        return -1;
    }
    return 0;
}

void adcs_publisher_send(AdcsPublisher *p, const char *line)
{
    if(p->listen_fd<0) return;
    size_t size=strlen(line);
    for(size_t i=0;i<sizeof p->clients/sizeof p->clients[0];i++) {
        if(p->clients[i]>=0 && send(p->clients[i],line,size,MSG_NOSIGNAL)!=(ssize_t)size)
            adcs_close(&p->clients[i]);
        if(p->clients[i]<0) {
            p->clients[i]=nonblocking(accept(p->listen_fd,NULL,NULL));
            if(p->clients[i]>=0 && send(p->clients[i],line,size,MSG_NOSIGNAL)!=(ssize_t)size)
                adcs_close(&p->clients[i]);
        }
    }
}

void adcs_publisher_close(AdcsPublisher *p)
{
    adcs_close(&p->listen_fd);
    for(size_t i=0;i<sizeof p->clients/sizeof p->clients[0];i++) adcs_close(&p->clients[i]);
}

bool adcs_feed_tick(AdcsFeed *f, double now)
{
    if(f->fd<0) {
        if(now<f->next_connect) return false;
        f->next_connect=now+1;
        f->used=0;
        struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(ADCS_PORT),.sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
        f->fd=nonblocking(socket(AF_INET,SOCK_STREAM,0));
        if(f->fd<0) return false;
        int r=connect(f->fd,(struct sockaddr *)&a,sizeof a);
        f->connecting=r<0;
        if(r<0 && errno!=EINPROGRESS) { adcs_close(&f->fd); return false; }
    }
    if(f->connecting) {
        struct pollfd p={.fd=f->fd,.events=POLLOUT};
        if(poll(&p,1,0)<=0) return false;
        if(!connected(f->fd)) { adcs_close(&f->fd); return false; }
        f->connecting=false;
    }
    char buf[2*ADCS_JSON_CAP];
    ssize_t n=recv(f->fd,buf,sizeof buf,0);
    if(n<=0) {
        if(!n || (errno!=EAGAIN && errno!=EWOULDBLOCK && errno!=EINTR)) adcs_close(&f->fd);
        return false;
    }
    bool updated=false;
    static const char marker[]="{\"schema\":\"sentinelbio.adcs.v1\",";
    for(ssize_t i=0;i<n;i++) {
        if(buf[i]=='\n') {
            if(f->used>=sizeof marker && f->partial[f->used-1]=='}' &&
               !memcmp(f->partial,marker,sizeof marker-1)) {
                f->partial[f->used]=0;
                memcpy(f->latest,f->partial,f->used+1);
                f->last_rx=now;
                updated=true;
            }
            f->used=0;
        } else if(f->used<sizeof f->partial-1) f->partial[f->used++]=buf[i];
        else { adcs_close(&f->fd); f->used=0; break; }
    }
    return updated;
}
