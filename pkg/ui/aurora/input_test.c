// Exercise the actual Wayland callbacks without a compositor or a real clock.
#include "input.c"
#include <stdio.h>
#define CHECK(expr) do { if (!(expr)) { fprintf(stderr,"line %d: %s\n",__LINE__,#expr); return 1; } } while (0)
void keyboard_bind(AuroraInput *in, struct wl_seat *seat, bool available) {
    (void)in; (void)seat; (void)available;
}
void keyboard_repeat(AuroraInput *in,uint64_t now) { (void)in; (void)now; }
void ime_close(AuroraInput *in) { (void)in; }
bool wake_next(int port,HostEvent *ev) { (void)port; (void)ev; return false; }
static void changed(void *owner) { ++*(int *)owner; }

int main(void) {
    int calls=0;
    AuroraInput in={.scale=2,.zoom=1,.viewport=changed,.owner=&calls,.surface_w=720,.surface_h=1600};
    for (int t=0;t<4;t++) {
        const int xs[]={10,1580,710,20},ys[]={20,10,1580,710};
        in.transform=t;
        down(&in,NULL,0,0,NULL,5,10*256,20*256);
        up(&in,NULL,0,0,5);
        CHECK(in.length==2 && in.queue[0].kind==DOWN && in.queue[1].kind==UP);
        CHECK(in.queue[0].a==xs[t]*8 && in.queue[0].b==ys[t]*8);
        in.length=0;
    }
    in.transform=0;
    for (int first=0;first<2;first++) {
        in.zoom=1;
        down(&in,NULL,0,0,NULL,1,0,0);
        down(&in,NULL,0,0,NULL,2,100*256,0);
        motion(&in,NULL,0,2,150*256,0);
        frame(&in,NULL);
        CHECK(in.zoom==1.5f);
        motion(&in,NULL,0,2,300*256,0);
        frame(&in,NULL);
        CHECK(in.zoom==1.6f);
        up(&in,NULL,0,0,1+first);
        motion(&in,NULL,0,2-first,0,0);
        up(&in,NULL,0,0,2-first);
        CHECK(!in.touching && !in.length);
    }
    CHECK(calls==4);
    input_panel(&in,1100,500);
    input_panel(&in,1100,500);
    input_panel(&in,0,0);
    CHECK(calls==6 && !in.panel_h);
    down(&in,NULL,0,0,NULL,1,0,400*256);
    in.motion_ns-=16000000;
    motion(&in,NULL,0,1,0,340*256);
    up(&in,NULL,0,0,1);
    CHECK(in.length==2 && in.queue[1].kind==6 && in.queue[1].b==-480 && in.coast_ns);
    for (int i=0;i<100 && in.coast_ns;i++) {
        in.length=0;
        coast(&in,in.coast_ns);
        CHECK(in.length==1 && in.queue[0].b<0);
    }
    CHECK(!in.coast_ns);
    down(&in,NULL,0,0,NULL,1,0,0);
    cancel(&in,NULL);
    CHECK(!in.touching && !in.pending_tap && !in.failed);
    int edges[]={40,10,20,30};
    for (int t=0;t<4;t++) {
        in.transform=t;
        input_insets(&in,edges,720,1600);
        CHECK(in.top==edges[(4-t)%4] && in.left==edges[(7-t)%4]);
        wl_fixed_t x=50*256,y=60*256;
        position(&in,&x,&y);
        const int xs[]={20,1520,660,20},ys[]={20,20,1520,660};
        CHECK(x==xs[t]*256 && y==ys[t]*256);
    }
    input_insets(&in,edges,10,10);
    CHECK(!in.left && !in.top && !in.right && !in.bottom);
    return 0;
}
