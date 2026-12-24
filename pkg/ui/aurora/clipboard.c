#define _GNU_SOURCE
#include "clipboard.h"
#include "../ui_ime.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>

enum { LIMIT = 1024 * 1024 };
static const char utf8[] = "text/plain;charset=utf-8", plain[] = "text/plain";
static const char upper[] = "text/plain;charset=UTF-8", legacy[] = "UTF8_STRING";

static void mime(void *data, struct wl_data_offer *offer, const char *type) {
    AuroraClipboard *c = data;
    if (offer != c->pending) return;
    if (!strcmp(type, utf8)) c->pending_type = utf8;
    else if (c->pending_type!=utf8 && !strcmp(type,upper)) c->pending_type=upper;
    else if ((!c->pending_type || c->pending_type==legacy) && !strcmp(type,plain)) c->pending_type=plain;
    else if (!c->pending_type && !strcmp(type,legacy)) c->pending_type=legacy;
}

static void offered(void *data, struct wl_data_device *device, struct wl_data_offer *offer) {
    (void)device;
    AuroraClipboard *c = data;
    static const struct wl_data_offer_listener listener = {.offer = mime};
    if (c->pending) wl_data_offer_destroy(c->pending);
    c->pending = offer;
    c->pending_type = NULL;
    wl_data_offer_add_listener(offer, &listener, c);
}

static void forget_received(AuroraClipboard *c) {
    free(c->received);
    c->received = NULL;
    c->received_len = 0;
}

static void selection(void *data, struct wl_data_device *device, struct wl_data_offer *offer) {
    (void)device;
    AuroraClipboard *c = data;
    forget_received(c);
    if (c->selection) wl_data_offer_destroy(c->selection);
    c->selection = offer;
    c->type = offer && offer == c->pending ? c->pending_type : NULL;
    if (offer == c->pending) c->pending = NULL;
}

static void enter(void *data, struct wl_data_device *d, uint32_t s, struct wl_surface *surface,
                  wl_fixed_t x, wl_fixed_t y, struct wl_data_offer *offer) {
    (void)d; (void)surface; (void)x; (void)y;
    AuroraClipboard *c = data;
    if (offer && offer == c->pending) {
        wl_data_offer_accept(offer, s, NULL);
        wl_data_offer_destroy(offer);
        c->pending = NULL;
    }
}
static void ignore(void *data, struct wl_data_device *d) { (void)data; (void)d; }
static void motion(void *data, struct wl_data_device *d, uint32_t t, wl_fixed_t x, wl_fixed_t y) {
    (void)data; (void)d; (void)t; (void)x; (void)y;
}

void clipboard_open(AuroraClipboard *c, struct wl_seat *seat) {
    static const struct wl_data_device_listener listener = {offered, enter, ignore, motion, ignore, selection};
    if (!seat || !c->manager) return;
    c->device = wl_data_device_manager_get_data_device(c->manager, seat);
    if (c->device) wl_data_device_add_listener(c->device, &listener, c);
}

static void drop_source(AuroraClipboard *c) {
    if (c->source) wl_data_source_destroy(c->source);
    c->source = NULL;
    free(c->owned);
    c->owned = NULL;
    c->length = 0;
}

void clipboard_close(AuroraClipboard *c) {
    drop_source(c);
    forget_received(c);
    if (c->selection) wl_data_offer_destroy(c->selection);
    if (c->pending) wl_data_offer_destroy(c->pending);
    if (c->device) wl_data_device_destroy(c->device);
    if (c->manager) wl_data_device_manager_destroy(c->manager);
    *c = (AuroraClipboard){0};
}

// Bound both clipboard transfers, including slow peers. Never block Wayland
// dispatch on a receiver draining a pipe larger than the kernel buffer.
static bool ready(int fd, short events, uint64_t deadline) {
    struct pollfd p = {.fd=fd, .events=events};
    for (;;) {
        uint64_t now = input_now();
        if (now >= deadline) return false;
        int rc = poll(&p, 1, (deadline-now+999999)/1000000);
        if (rc < 0 && errno == EINTR) continue;
        return rc > 0 && (p.revents & (events | POLLHUP));
    }
}

typedef struct { int fd; size_t len; uint8_t bytes[]; } Transfer;
static void *send_bytes(void *arg) {
    Transfer *t = arg;
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &signals, NULL);
    uint64_t deadline = input_now()+1000000000;
    size_t offset = 0;
    while (offset < t->len && ready(t->fd, POLLOUT, deadline)) {
        ssize_t n = write(t->fd, t->bytes+offset, t->len-offset);
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (n <= 0) break;
        offset += n;
    }
    close(t->fd);
    free(t);
    return NULL;
}

static void send_data(void *data, struct wl_data_source *src, const char *type, int fd) {
    AuroraClipboard *c = data;
    if (src == c->source && (!strcmp(type,utf8) || !strcmp(type,plain) ||
        !strcmp(type,upper) || !strcmp(type,legacy)) &&
        fcntl(fd, F_SETFL, O_NONBLOCK) == 0) {
        Transfer *t = malloc(sizeof *t+c->length);
        if (t) {
            t->fd = fd;
            t->len = c->length;
            memcpy(t->bytes, c->owned, t->len);
            pthread_t thread;
            if (!pthread_create(&thread, NULL, send_bytes, t)) {
                pthread_detach(thread);
                return;
            }
            free(t);
        }
    }
    close(fd);
}

static void cancelled(void *data, struct wl_data_source *src) {
    AuroraClipboard *c = data;
    if (src == c->source) drop_source(c);
}
static void target(void *data, struct wl_data_source *src, const char *type) {
    (void)data; (void)src; (void)type;
}

uint64_t clipboard_write(AuroraClipboard *c, uint32_t serial, const uint8_t *text, uint64_t len) {
    static const struct wl_data_source_listener listener = {
        .target=target, .send=send_data, .cancelled=cancelled
    };
    if (!c->device || !serial || len > LIMIT || (len && (!text || ui_utf8_clamp(text,len,len)!=len))) return 0;
    if (!len) {
        wl_data_device_set_selection(c->device, NULL, serial);
        drop_source(c);
        forget_received(c);
        return 1;
    }
    uint8_t *copy = malloc(len);
    if (!copy) return 0;
    struct wl_data_source *src = wl_data_device_manager_create_data_source(c->manager);
    if (!src) { free(copy); return 0; }
    memcpy(copy,text,len);
    drop_source(c);
    forget_received(c);
    c->source = src;
    c->owned = copy;
    c->length = len;
    wl_data_source_add_listener(src,&listener,c);
    wl_data_source_offer(src,utf8);
    wl_data_source_offer(src,plain);
    wl_data_source_offer(src,upper);
    wl_data_source_offer(src,legacy);
    wl_data_device_set_selection(c->device,src,serial);
    return 1;
}

static bool receive_text(AuroraClipboard *c,int fd,uint64_t deadline) {
    size_t capacity=4096;
    c->received=malloc(capacity);
    while (c->received && c->received_len<=LIMIT && ready(fd,POLLIN,deadline)) {
        if (c->received_len==capacity) {
            capacity=capacity>=LIMIT ? LIMIT+1 : capacity*2;
            uint8_t *next=realloc(c->received,capacity);
            if (!next) break;
            c->received=next;
        }
        ssize_t n=read(fd,c->received+c->received_len,capacity-c->received_len);
        if (n<0 && errno==EINTR) continue;
        if (!n && ui_utf8_clamp(c->received,c->received_len,c->received_len)==c->received_len)
            return true;
        if (n<=0) break;
        c->received_len+=n;
    }
    forget_received(c);
    return false;
}

uint64_t clipboard_read(AuroraClipboard *c, struct wl_display *d, uint8_t *out, uint64_t cap) {
    if (c->owned) {
        if (out && cap>=c->length) memcpy(out,c->owned,c->length);
        return cap && cap<c->length ? 0 : c->length;
    }
    if (!c->selection || !c->type || !d) return 0;
    if (!cap || !c->received) {
        forget_received(c);
        int fd[2];
        if (pipe2(fd,O_CLOEXEC)) return 0;
        wl_data_offer_receive(c->selection,c->type,fd[1]);
        close(fd[1]);
        uint64_t deadline = input_now()+250000000;
        bool complete=wl_display_flush(d)>=0 && receive_text(c,fd[0],deadline);
        close(fd[0]);
        if (!complete) return 0;
    }
    size_t n=c->received_len;
    if (!cap) return n;
    if (!out || cap<n) return 0;
    memcpy(out,c->received,n);
    forget_received(c);
    return n;
}
