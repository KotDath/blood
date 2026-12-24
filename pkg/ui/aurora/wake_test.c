#include "wake.h"
#include <poll.h>
#include <pthread.h>
#include <unistd.h>
#undef NDEBUG
#include <assert.h>

uint64_t blood_ui_now_ns(void) { return 42; }

static void *post(void *arg) {
    (void)arg;
    assert(blood_ui_post_event(1,100,2,-3,4));
    return NULL;
}

int main(void) {
    struct pollfd port={.fd=wake_open(1),.events=POLLIN};
    assert(port.fd>=0);
    pthread_t thread;
    assert(!pthread_create(&thread,NULL,post,NULL));
    assert(poll(&port,1,1000)==1);
    HostEvent ev;
    assert(wake_next(port.fd,&ev) && ev.kind==100 && ev.mods==2 && ev.a==-3 && ev.b==4 && ev.t_ns==42);
    assert(!pthread_join(thread,NULL));
    assert(!blood_ui_post_event(2,1,0,0,0));
    assert(!blood_ui_post_event(1,UI_EV_COMMIT,0,100,0));
    int fds[2];
    assert(!pipe(fds));
    uint64_t watch=blood_ui_watch_fd(1,fds[0],101);
    assert(watch && write(fds[1],"a",1)==1);
    int second=wake_open(2);
    assert(second>=0 && second!=port.fd && wake_open(2)<0);
    assert(blood_ui_post_event(2,102,0,0,0));
    assert(wake_next(port.fd,&ev) && ev.kind==101 && ev.a==fds[0]);
    assert(!wake_next(port.fd,&ev));
    assert(blood_ui_rearm_fd(watch) && wake_next(port.fd,&ev));
    assert(blood_ui_unwatch_fd(watch) && !blood_ui_rearm_fd(watch));
    close(fds[0]);
    close(fds[1]);
    wake_close(1);
    assert(wake_next(second,&ev) && ev.kind==102);
    wake_close(2);
    assert(!blood_ui_post_event(1,100,0,0,0));
    return 0;
}
