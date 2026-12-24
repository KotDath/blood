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
    int fd, original;
    uint32_t kind;
} Watch;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int port = -1, signal_fd = -1;
static uint64_t owner, serial;
static Watch watches[CAPACITY];
static HostEvent inbox[CAPACITY];
static unsigned head, count;

int wake_open(uint64_t host) {
    pthread_mutex_lock(&lock);
    if (!host || owner) {
        pthread_mutex_unlock(&lock);
        return -1;
    }
    port = epoll_create1(EPOLL_CLOEXEC);
    signal_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK | EFD_SEMAPHORE);
    struct epoll_event e = {.events=EPOLLIN};
    if (port < 0 || signal_fd < 0 || epoll_ctl(port,EPOLL_CTL_ADD,signal_fd,&e)) {
        if (port >= 0) close(port);
        if (signal_fd >= 0) close(signal_fd);
        port = signal_fd = -1;
    } else owner = host;
    pthread_mutex_unlock(&lock);
    return port;
}

void wake_close(uint64_t host) {
    pthread_mutex_lock(&lock);
    if (host && owner == host) {
        for (unsigned i=0; i<CAPACITY; i++) {
            if (watches[i].id) close(watches[i].fd);
            watches[i].id = 0;
        }
        close(port);
        close(signal_fd);
        port = signal_fd = -1;
        owner = head = count = 0;
    }
    pthread_mutex_unlock(&lock);
}

uint64_t blood_ui_post_event(uint64_t host,uint64_t kind,uint64_t mods,int64_t a,int64_t b) {
    if (!host || !kind || kind>UINT32_MAX || mods>UINT32_MAX ||
        kind==UI_EV_COMMIT || kind==UI_EV_PREEDIT || kind==UI_EV_A11Y_ACTION ||
        a<INT32_MIN || a>INT32_MAX || b<INT32_MIN || b>INT32_MAX) return 0;
    pthread_mutex_lock(&lock);
    bool ok = owner==host && count<CAPACITY && !eventfd_write(signal_fd,1);
    if (ok) {
        inbox[(head+count)%CAPACITY] = (HostEvent){.kind=kind,.mods=mods,.a=a,.b=b,.t_ns=blood_ui_now_ns()};
        count++;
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
    return !epoll_ctl(port,operation,w->fd,&e);
}

uint64_t blood_ui_watch_fd(uint64_t host,int32_t fd,uint32_t kind) {
    if (!host || fd<0 || kind==UI_EV_COMMIT || kind==UI_EV_PREEDIT || kind==UI_EV_A11Y_ACTION) return 0;
    uint64_t id = 0;
    pthread_mutex_lock(&lock);
    Watch *w = owner==host ? find(0) : NULL;
    if (w) {
        *w = (Watch){.id=++serial,.original=fd,.fd=fcntl(fd,F_DUPFD_CLOEXEC,0),.kind=kind};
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
        epoll_ctl(port,EPOLL_CTL_DEL,w->fd,NULL);
        close(w->fd);
        w->id=0;
    }
    pthread_mutex_unlock(&lock);
    return w!=NULL;
}

bool wake_next(HostEvent *event) {
    struct epoll_event e;
    bool ok = false;
    pthread_mutex_lock(&lock);
    if (owner && epoll_wait(port,&e,1,0)==1) {
        if (e.data.u64) {
            Watch *w = find(e.data.u64);
            if (w) {
                *event=(HostEvent){.kind=w->kind,.a=w->original,.t_ns=blood_ui_now_ns()};
                ok=true;
            }
        } else {
            eventfd_t n;
            if (count && !eventfd_read(signal_fd,&n)) {
                *event=inbox[head];
                head=(head+1)%CAPACITY;
                count--;
                ok=true;
            }
        }
    }
    pthread_mutex_unlock(&lock);
    return ok;
}
