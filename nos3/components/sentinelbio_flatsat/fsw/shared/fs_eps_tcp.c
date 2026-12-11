#define _POSIX_C_SOURCE 200809L
#include "fs_eps.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
static int append(char *dst, size_t *n, const char *fmt, ...) {
    va_list ap; va_start(ap,fmt);
    int r=vsnprintf(dst+*n,FS_EPS_JSON_CAPACITY-*n,fmt,ap); va_end(ap);
    if(r<0 || (size_t)r>=FS_EPS_JSON_CAPACITY-*n) return -1;
    *n+=(size_t)r; return 0;
}
static int quote(char *dst,size_t *n,const char *s) {
    if(append(dst,n,"\"")) return -1;
    for(const unsigned char *p=(const unsigned char *)s;*p;p++) {
        if(*p=='"' || *p=='\\') { if(append(dst,n,"\\%c",*p)) return -1; }
        else if(*p<32) { if(append(dst,n,"\\u%04x",*p)) return -1; }
        else if(append(dst,n,"%c",*p)) return -1;
    }
    return append(dst,n,"\"");
}
int FS_EPS_Format(FS_EPS_Cache *cache,const FS_EPS_Rail rails[3],const char *stamp) {
    static const char *names[]={"3V3","5V","12V"};
    FS_EPS_Cache next={0}; size_t n=0; double total=0;
    if(!cache || !rails || !stamp) return -1;
    if(append(next.json,&n,"{\"subsystem\":\"eps\",\"timestamp\":") ||
       quote(next.json,&n,stamp) || append(next.json,&n,",\"rails\":{")) return -1;
    for(int i=0;i<3;i++) {
        const FS_EPS_Rail *r=&rails[i];
        if(append(next.json,&n,"%s\"%s\":{",i?",":"",names[i])) return -1;
        if(r->ok) {
            double power=r->voltage_v*r->current_a;
            if(!isfinite(r->voltage_v)||!isfinite(r->current_a)||!isfinite(power)) return -1;
            char rounded[128];
            int count=snprintf(rounded,sizeof rounded,"%.5f",power);
            if(count<0 || (size_t)count>=sizeof rounded) return -1;
            double rounded_power;
            if(sscanf(rounded,"%lf",&rounded_power)!=1) return -1;
            total+=rounded_power;
            if(append(next.json,&n,"\"voltage_v\":%.4f,\"current_a\":%.5f,\"power_w\":%.5f,\"ok\":true}",r->voltage_v,r->current_a,power)) return -1;
        } else {
            if(append(next.json,&n,"\"voltage_v\":null,\"current_a\":null,\"power_w\":null,\"ok\":false,\"error\":") ||
               quote(next.json,&n,r->error?r->error:"rail acquisition failed") || append(next.json,&n,"}")) return -1;
        }
    }
    if(!isfinite(total) || append(next.json,&n,"},\"total_power_w\":%.5f}\n",total)) return -1;
    next.length=n; next.sequence=cache->sequence+1; *cache=next; return 0;
}
static int nonblock(int fd) { int f=fcntl(fd,F_GETFL,0); return f<0?-1:fcntl(fd,F_SETFL,f|O_NONBLOCK); }
static void drop(FS_EPS_Client *c) { if(c->fd>=0) close(c->fd); c->fd=-1; c->length=c->sent=0; }
int FS_EPS_Open(FS_EPS_Server *s,const char *ip,uint16_t port) {
    if(!s || !ip) return -1;
    memset(s,0,sizeof *s); s->listener=-1;
    for(int i=0;i<FS_EPS_MAX_CLIENTS;i++) s->clients[i].fd=-1;
    struct sockaddr_in a={0}; a.sin_family=AF_INET; a.sin_port=htons(port);
    if(inet_pton(AF_INET,ip,&a.sin_addr)!=1) return -1;
    int fd=socket(AF_INET,SOCK_STREAM,0); if(fd<0) return -1;
    int one=1; (void)setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&one,sizeof one);
    if(nonblock(fd)<0 || bind(fd,(struct sockaddr *)&a,sizeof a)<0 || listen(fd,8)<0) { close(fd); return -1; }
    s->listener=fd; return 0;
}
int FS_EPS_Update(FS_EPS_Server *s,const FS_EPS_Rail rails[3],const char *stamp) {
    return s?FS_EPS_Format(&s->cache,rails,stamp):-1;
}
int FS_EPS_Step(FS_EPS_Server *s,double now) {
    if(!s || s->listener<0 || !isfinite(now)) return -1;
    /* Bound work even if connections arrive continuously. */
    for(int k=0;k<FS_EPS_MAX_CLIENTS;k++) {
        int fd=accept(s->listener,NULL,NULL);
        if(fd<0) { if(errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR) break; return -1; }
        int slot=-1;
        for(int i=0;i<FS_EPS_MAX_CLIENTS;i++) if(s->clients[i].fd<0) { slot=i; break; }
        if(slot<0 || nonblock(fd)<0) { close(fd); continue; }
        FS_EPS_Client *c=&s->clients[slot]; memset(c,0,sizeof *c); c->fd=fd; c->next_send=now;
    }
    for(int i=0;i<FS_EPS_MAX_CLIENTS;i++) {
        FS_EPS_Client *c=&s->clients[i]; if(c->fd<0) continue;
        if(c->length && now-c->pending_since>2.0) { drop(c); continue; }
        if(!c->length && s->cache.length && now>=c->next_send) {
            memcpy(c->pending,s->cache.json,s->cache.length); c->length=s->cache.length;
            c->sent=0; c->pending_since=now; c->next_send=now+1.0;
        }
        if(c->length) {
            ssize_t n=send(c->fd,c->pending+c->sent,c->length-c->sent,MSG_NOSIGNAL);
            if(n>0) { c->sent+=(size_t)n; if(c->sent==c->length) c->sent=c->length=0; }
            else if(n==0 || (errno!=EAGAIN && errno!=EWOULDBLOCK && errno!=EINTR)) drop(c);
        }
    }
    return 0;
}
void FS_EPS_Close(FS_EPS_Server *s) {
    if(!s) return;
    for(int i=0;i<FS_EPS_MAX_CLIENTS;i++) drop(&s->clients[i]);
    if(s->listener>=0) close(s->listener);
    s->listener=-1;
}
