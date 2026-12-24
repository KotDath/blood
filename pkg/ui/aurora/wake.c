#include "wake.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <unistd.h>

enum { CAPACITY = 64 };
typedef struct {
    uint64_t id;
    int fd, original, port;
    uint32_t kind;
} Watch;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
typedef struct {
    int port, signal_fd;
    uint64_t owner;
    HostEvent inbox[CAPACITY];
    unsigned head,count;
} Channel;
static Channel channels[AURORA_WINDOWS];
static uint64_t serial;
static Watch watches[CAPACITY];

static Channel *lookup(uint64_t owner) {
    for (unsigned i=0;i<AURORA_WINDOWS;i++)
        if (channels[i].owner==owner) return &channels[i];
    return NULL;
}

int wake_open(uint64_t host) {
    pthread_mutex_lock(&lock);
    Channel *c=lookup(0);
    if (!host || !c || lookup(host)) {
        pthread_mutex_unlock(&lock);
        return -1;
    }
    int port = epoll_create1(EPOLL_CLOEXEC);
    int signal_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK | EFD_SEMAPHORE);
    struct epoll_event e = {.events=EPOLLIN};
    if (port < 0 || signal_fd < 0 || epoll_ctl(port,EPOLL_CTL_ADD,signal_fd,&e)) {
        if (port >= 0) close(port);
        if (signal_fd >= 0) close(signal_fd);
        port = -1;
    } else *c=(Channel){.owner=host,.port=port,.signal_fd=signal_fd};
    pthread_mutex_unlock(&lock);
    return port;
}

void wake_close(uint64_t host) {
    pthread_mutex_lock(&lock);
    Channel *c=lookup(host);
    if (host && c) {
        for (unsigned i=0; i<CAPACITY; i++) {
            if (!watches[i].id || watches[i].port!=c->port) continue;
            close(watches[i].fd);
            watches[i].id = 0;
        }
        close(c->port);
        close(c->signal_fd);
        *c=(Channel){0};
    }
    pthread_mutex_unlock(&lock);
}

uint64_t blood_ui_post_event(uint64_t host,uint64_t kind,uint64_t mods,int64_t a,int64_t b) {
    if (!host || !kind || kind>UINT32_MAX || mods>UINT32_MAX ||
        kind==UI_EV_COMMIT || kind==UI_EV_PREEDIT || kind==UI_EV_A11Y_ACTION ||
        a<INT32_MIN || a>INT32_MAX || b<INT32_MIN || b>INT32_MAX) return 0;
    pthread_mutex_lock(&lock);
    Channel *c=lookup(host);
    bool ok = c && c->count<CAPACITY && !eventfd_write(c->signal_fd,1);
    if (ok) {
        c->inbox[(c->head+c->count)%CAPACITY] = (HostEvent){.kind=kind,.mods=mods,.a=a,.b=b,.t_ns=blood_ui_now_ns()};
        c->count++;
    }
    pthread_mutex_unlock(&lock);
    return ok;
}

static Watch *find(uint64_t id) {
    for (unsigned i=0; i<CAPACITY; i++) if (watches[i].id==id) return &watches[i];
    return NULL;
}

static bool arm(Watch *w, int operation) {
    struct epoll_event e = {.events=EPOLLIN|EPOLLONESHOT,.data.u64=w->id};
    return !epoll_ctl(w->port,operation,w->fd,&e);
}

uint64_t blood_ui_watch_fd(uint64_t host,int32_t fd,uint32_t kind) {
    if (!host || fd<0 || kind==UI_EV_COMMIT || kind==UI_EV_PREEDIT || kind==UI_EV_A11Y_ACTION) return 0;
    uint64_t id = 0;
    pthread_mutex_lock(&lock);
    Channel *c=lookup(host);
    Watch *w = c ? find(0) : NULL;
    if (w) {
        *w = (Watch){.id=++serial,.port=c->port,.original=fd,.fd=fcntl(fd,F_DUPFD_CLOEXEC,0),.kind=kind};
        if (w->fd>=0 && arm(w,EPOLL_CTL_ADD)) id=w->id;
        else {
            if (w->fd>=0) close(w->fd);
            w->id=0;
        }
    }
    pthread_mutex_unlock(&lock);
    return id;
}

uint64_t blood_ui_rearm_fd(uint64_t id) {
    pthread_mutex_lock(&lock);
    Watch *w = id ? find(id) : NULL;
    bool ok = w && arm(w,EPOLL_CTL_MOD);
    pthread_mutex_unlock(&lock);
    return ok;
}

uint64_t blood_ui_unwatch_fd(uint64_t id) {
    pthread_mutex_lock(&lock);
    Watch *w = id ? find(id) : NULL;
    if (w) {
        epoll_ctl(w->port,EPOLL_CTL_DEL,w->fd,NULL);
        close(w->fd);
        w->id=0;
    }
    pthread_mutex_unlock(&lock);
    return w!=NULL;
}

bool wake_next(int port,HostEvent *event) {
    struct epoll_event e;
    bool ok = false;
    pthread_mutex_lock(&lock);
    Channel *c=NULL;
    for (unsigned i=0;i<AURORA_WINDOWS;i++)
        if (channels[i].owner && channels[i].port==port) c=&channels[i];
    if (c && epoll_wait(port,&e,1,0)==1) {
        if (e.data.u64) {
            Watch *w = find(e.data.u64);
            if (w) {
                *event=(HostEvent){.kind=w->kind,.a=w->original,.t_ns=blood_ui_now_ns()};
                ok=true;
            }
        } else {
            eventfd_t n;
            if (c->count && !eventfd_read(c->signal_fd,&n)) {
                *event=c->inbox[c->head];
                c->head=(c->head+1)%CAPACITY;
                c->count--;
                ok=true;
            }
        }
    }
    pthread_mutex_unlock(&lock);
    return ok;
}
