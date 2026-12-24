#include "input.h"
#include "wake.h"
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <poll.h>
#include <errno.h>
#include <limits.h>
#include <math.h>

// HostEvent coordinates are 1/16 pt; Wayland gives 1/256 px.
static int32_t coord(const AuroraInput *in, wl_fixed_t x) { return x / (16.0 * in->scale); }
void input_insets(AuroraInput *in,const int edges[4],int width,int height) {
    int t=in->transform;
    in->top=edges[(4-t)&3];
    in->right=edges[(5-t)&3];
    in->bottom=edges[(6-t)&3];
    in->left=edges[(7-t)&3];
    if (in->left+in->right>=width) in->left=in->right=0;
    if (in->top+in->bottom>=height) in->top=in->bottom=0;
}
static void position(const AuroraInput *in, wl_fixed_t *x, wl_fixed_t *y) {
    wl_fixed_t a=*x,b=*y;
    int w=in->surface_w*256,h=in->surface_h*256;
    switch (in->transform) {
        case 1: *x=h-b; *y=a; break;
        case 2: *x=w-a; *y=h-b; break;
        case 3: *x=b; *y=w-a; break;
    }
    *x-=in->left*256;
    *y-=in->top*256;
}
enum { MOVE = 3, DOWN = 4, UP = 5, BLUR = 12 };

uint64_t input_now(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000000000 + now.tv_nsec;
}

void input_push(AuroraInput *in, uint32_t kind, int32_t x, int32_t y) {
    const unsigned cap = sizeof in->queue / sizeof in->queue[0];
    unsigned tail = (in->head + in->length) % cap;
    if ((kind == MOVE || kind == 2) && in->length && in->queue[(tail + cap - 1) % cap].kind == kind)
        tail = (tail + cap - 1) % cap;
    else if (in->length == cap) {
        in->failed = true;
        return;
    } else ++in->length;
    in->queue[tail] = (HostEvent){.kind = kind, .a = x, .b = y, .t_ns = input_now()};
}

void input_reset(AuroraInput *in) {
    in->touching=in->pressed=in->pending_tap=in->scrolling=false;
    in->paired=in->pinching=false;
    in->coast_ns=0;
    in->velocity=0;
}

void input_panel(AuroraInput *in, int y, int h) {
    if (y<0 || h<=0) y=h=0;
    if (in->panel_y==y && in->panel_h==h) return;
    in->panel_y=y;
    in->panel_h=h;
    if (in->viewport) in->viewport(in->owner);
}

// Velocity is measured in sixteenths of a point/ms. Integrate the decay
// over actual elapsed time so a delayed frame doesn't prolong a fling.
static void coast(AuroraInput *in, uint64_t now) {
    float ms=(now-in->motion_ns)*1e-6f;
    float decay=expf(-ms/220.f);
    int dy=lroundf(in->velocity*220.f*(1.f-decay));
    in->velocity*=decay;
    in->motion_ns=now;
    in->coast_ns=fabsf(in->velocity)>.45f ? now+16000000 : 0;
    if (dy) input_push(in,6,0,dy);
}

int input_next(AuroraInput *in, struct wl_display *display, HostEvent *ev, uint8_t *bytes, size_t cap, uint64_t deadline) {
    while (!in->length && !in->failed) {
        if (display && wl_display_dispatch_pending(display) < 0) return -1;
        if (in->length || in->failed) break;
        if (wake_next(in->wake_fd,ev)) return 0;
        int timeout = -1;
        uint64_t wake = in->repeat_at && in->repeat_at < deadline ? in->repeat_at : deadline;
        if (in->coast_ns && in->coast_ns < wake) wake=in->coast_ns;
        if (wake != UINT64_MAX) {
            uint64_t now = input_now();
            if (in->coast_ns && now>=in->coast_ns) {
                coast(in,now);
                continue;
            }
            if (in->repeat_at && now >= in->repeat_at) {
                keyboard_repeat(in, now);
                continue;
            }
            if (now >= wake) {
                input_push(in, 1, 0, 0);
                break;
            }
            uint64_t ms = (wake - now - 1) / 1000000 + 1;
            timeout = ms > INT_MAX ? INT_MAX : (int)ms;
        }
        if (!display && timeout < 0) return -1;
        struct pollfd fd[] = {{.fd = display ? wl_display_get_fd(display) : -1, .events = POLLIN},
                              {.fd = in->wake_fd, .events = POLLIN}};
        if (display && wl_display_prepare_read(display) < 0) continue;
        if (display && wl_display_flush(display) < 0) {
            if (errno != EAGAIN) {
                wl_display_cancel_read(display);
                return -1;
            }
            fd[0].events |= POLLOUT;
        }
        int result = poll(fd, 2, timeout);
        int error = errno;
        if (display) {
            if (result > 0 && (fd[0].revents & POLLIN)) {
                if (wl_display_read_events(display) < 0) return -1;
            } else wl_display_cancel_read(display);
        }
        if ((result < 0 && error != EINTR) || ((fd[0].revents|fd[1].revents) & (POLLERR | POLLHUP | POLLNVAL))) return -1;
    }
    if (in->failed) return -1;
    *ev = in->queue[in->head];
    char *s = in->payload[in->head];
    if (s) {
        size_t n = strlen(s);
        if (n > cap) return -1;
        memcpy(bytes, s, n);
        free(s);
        in->payload[in->head] = NULL;
    }
    in->head = (in->head + 1) % (sizeof in->queue / sizeof in->queue[0]);
    --in->length;
    return 0;
}

// Opt-in for touch-first lists. Keep the wheel target at the initial hit
// even if the finger passes over a toolbar. Horizontal drags select text.
static void gesture(AuroraInput *in, int kind, int32_t x, int32_t y) {
#ifdef AURORA_SWIPE
    uint64_t now=input_now();
    if (kind == DOWN) {
        in->motion_ns=now;
        in->velocity=0;
        in->coast_ns=0;
        in->start_x = x;
        in->start_y = in->last_y = y;
        in->pending_tap = true;
        in->scrolling = false;
        return;
    }
    if (in->pending_tap) {
        int dx = abs(x - in->start_x), dy = abs(y - in->start_y);
        if (kind == MOVE && dx < 128 && dy < 128) return;
        in->pending_tap = false;
        in->scrolling = dy >= 128 && dy > dx;
        input_push(in, in->scrolling ? MOVE : DOWN, in->start_x, in->start_y);
    }
    if (in->scrolling) {
        int delta = y - in->last_y;
        float ms=(now-in->motion_ns)*1e-6f;
        if (delta && ms>0) {
            float speed=fmaxf(-48.f,fminf(48.f,delta/fmaxf(ms,4.f)));
            in->velocity=ms>100 ? 0 : .55f*in->velocity+.45f*speed;
            in->motion_ns=now;
        }
        if (kind==UP && ms<85 && fabsf(in->velocity)>2.f)
            in->coast_ns=now+16000000;
        in->last_y = y;
        unsigned cap=sizeof in->queue/sizeof in->queue[0];
        unsigned tail = (in->head + in->length + cap-1) % cap;
        if (in->length && in->queue[tail].kind == 6) in->queue[tail].b += delta;
        else if (delta) input_push(in, 6, 0, delta);
        return;
    }
#endif
    input_push(in, kind, x, y);
}

static void down(void *data, struct wl_touch *touch, uint32_t serial, uint32_t time,
                 struct wl_surface *surface, int32_t id, wl_fixed_t x, wl_fixed_t y) {
    (void)touch; (void)serial; (void)time;
    AuroraInput *in = data;
    if (surface != in->surface || in->pressed) return;
    position(in,&x,&y);
    if (in->touching) {
#ifdef AURORA_SWIPE
        if (in->paired || in->pinching || id==in->finger) return;
        if (!in->scrolling && !in->pending_tap) input_push(in,BLUR,0,0);
        in->paired=in->pinching=true;
        in->second=id;
        in->x2=wl_fixed_to_double(x);
        in->y2=wl_fixed_to_double(y);
        in->pinch_distance=hypotf(in->x2-in->x1,in->y2-in->y1);
        in->pinch_zoom=in->zoom;
#endif
        return;
    }
    in->x1=wl_fixed_to_double(x);
    in->y1=wl_fixed_to_double(y);
    in->finger = id;
    in->selection_serial = serial;
    in->touching = true;
    in->tx = coord(in,x);
    in->ty = coord(in,y);
    gesture(in, DOWN, in->tx, in->ty);
}

static void motion(void *data, struct wl_touch *touch, uint32_t time,
                   int32_t id, wl_fixed_t x, wl_fixed_t y) {
    (void)touch; (void)time;
    AuroraInput *in = data;
    if (!in->touching) return;
    position(in,&x,&y);
    if (in->finger==id) {
        in->x1=wl_fixed_to_double(x);
        in->y1=wl_fixed_to_double(y);
    } else if (in->paired && in->second==id) {
        in->x2=wl_fixed_to_double(x);
        in->y2=wl_fixed_to_double(y);
    } else return;
    if (in->pinching) return;
    in->tx = coord(in,x);
    in->ty = coord(in,y);
    gesture(in, MOVE, in->tx, in->ty);
}

static void up(void *data, struct wl_touch *touch, uint32_t serial, uint32_t time, int32_t id) {
    (void)touch; (void)serial; (void)time;
    AuroraInput *in = data;
    if (!in->touching) return;
    if (in->paired && id==in->second) { in->paired=false; return; }
    if (in->finger != id) return;
    if (in->paired) {
        in->finger=in->second;
        in->paired=false;
        return;
    }
    if (in->pinching) { input_reset(in); return; }
    in->touching = false;
    gesture(in, UP, in->tx, in->ty);
}

static void cancel(void *data, struct wl_touch *touch) {
    (void)touch;
    AuroraInput *in = data;
    if (in->touching) input_push(in, BLUR, 0, 0);
    input_reset(in);
}

static void frame(void *data, struct wl_touch *touch) {
    (void)touch;
    AuroraInput *in=data;
    if (!in->paired) return;
    float d=hypotf(in->x2-in->x1,in->y2-in->y1);
    if (in->pinch_distance<8.f) { in->pinch_distance=d; return; }
    float zoom=fminf(1.6f,fmaxf(.75f,in->pinch_zoom*d/in->pinch_distance));
    if (fabsf(zoom-in->zoom)<.01f) return;
    in->zoom=zoom;
    if (in->viewport) in->viewport(in->owner);
}

static void enter(void *data, struct wl_pointer *p, uint32_t serial,
                  struct wl_surface *surface, wl_fixed_t x, wl_fixed_t y) {
    (void)p; (void)serial;
    AuroraInput *in = data;
    in->inside = surface == in->surface;
    position(in,&x,&y);
    in->px = coord(in,x);
    in->py = coord(in,y);
}

static void leave(void *data, struct wl_pointer *p, uint32_t serial, struct wl_surface *surface) {
    (void)p; (void)serial; (void)surface;
    AuroraInput *in = data;
    if (in->pressed) input_push(in, BLUR, 0, 0);
    in->pressed = in->inside = false;
}

static void pointer_move(void *data, struct wl_pointer *p, uint32_t time, wl_fixed_t x, wl_fixed_t y) {
    (void)p; (void)time;
    AuroraInput *in = data;
    position(in,&x,&y);
    in->px = coord(in,x);
    in->py = coord(in,y);
    if (in->inside && !in->touching) {
        if (in->pressed) gesture(in, MOVE, in->px, in->py);
        else input_push(in, MOVE, in->px, in->py);
    }
}

static void button(void *data, struct wl_pointer *p, uint32_t serial, uint32_t time,
                   uint32_t code, uint32_t state) {
    (void)p; (void)serial; (void)time;
    AuroraInput *in = data;
    if (!in->inside || in->touching || code != 0x110) return; // BTN_LEFT
    if (!in->pressed && state != WL_POINTER_BUTTON_STATE_PRESSED) return;
    in->pressed = state == WL_POINTER_BUTTON_STATE_PRESSED;
    in->selection_serial = serial;
    gesture(in, in->pressed ? DOWN : UP, in->px, in->py);
}

static void axis(void *data, struct wl_pointer *p, uint32_t time, uint32_t dir, wl_fixed_t v) {
    (void)p; (void)time;
    AuroraInput *in = data;
    if (!in->inside || in->touching) return;
    in->coast_ns=0;
    input_push(in, MOVE, in->px, in->py);
    input_push(in, 6, dir == WL_POINTER_AXIS_HORIZONTAL_SCROLL ? -coord(in,v) : 0,
               dir == WL_POINTER_AXIS_VERTICAL_SCROLL ? -coord(in,v) : 0);
}

static void capabilities(void *data, struct wl_seat *seat, uint32_t caps) {
    AuroraInput *in = data;
    keyboard_bind(in, seat, caps & WL_SEAT_CAPABILITY_KEYBOARD);
    static const struct wl_touch_listener fingers = {
        .down = down, .motion = motion, .up = up, .cancel = cancel, .frame = frame};
    static const struct wl_pointer_listener mouse = {
        .enter = enter, .leave = leave, .motion = pointer_move, .button = button, .axis = axis};
    if ((caps & WL_SEAT_CAPABILITY_TOUCH) && !in->touch) {
        in->touch = wl_seat_get_touch(seat);
        if (!in->touch || wl_touch_add_listener(in->touch, &fingers, in)) in->failed = true;
    } else if (!(caps & WL_SEAT_CAPABILITY_TOUCH) && in->touch) {
        cancel(in, in->touch);
        wl_touch_destroy(in->touch);
        in->touch = NULL;
    }
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !in->pointer) {
        in->pointer = wl_seat_get_pointer(seat);
        if (!in->pointer || wl_pointer_add_listener(in->pointer, &mouse, in)) in->failed = true;
    } else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && in->pointer) {
        leave(in, in->pointer, 0, in->surface);
        wl_pointer_destroy(in->pointer);
        in->pointer = NULL;
    }
}

static void seat_name(void *data, struct wl_seat *seat, const char *name) {
    (void)data; (void)seat; (void)name;
}

void input_bind(AuroraInput *in, struct wl_registry *reg, uint32_t id, uint32_t version) {
    static const struct wl_seat_listener listener = {.capabilities = capabilities, .name=seat_name};
    in->seat = wl_registry_bind(reg, id, &wl_seat_interface, version < 4 ? version : 4);
    if (!in->seat || wl_seat_add_listener(in->seat, &listener, in)) in->failed = true;
}

void input_close(AuroraInput *in) {
    ime_close(in);
    for (unsigned i = 0; i < 32; ++i) free(in->payload[i]);
    capabilities(in, in->seat, 0);
    if (in->seat) wl_seat_destroy(in->seat);
}
