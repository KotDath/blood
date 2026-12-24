// Exercise the same renderer on a Mesa pbuffer or an Aurora Wayland surface.
#include "gles.h"
#include <time.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <wayland-client.h>
#include <wayland-egl.h>
#include <stdio.h>
#include <string.h>
#ifdef AURORA_APP
#include "input.h"
#include "wake.h"
#include "../ui_ime.h"
#include "clipboard.h"
#ifdef AURORA_NGF
typedef struct DBusConnection DBusConnection;
DBusConnection *feedback_open(void);
void feedback_close(DBusConnection *);
bool feedback_play(DBusConnection *,uint64_t);
#endif
#include "text-input-v2.h"
#include "surface.h"
#include "../ui_host_abi.h"
#include "../ui_clips.h"
#include "../linux/ui_linux.h"
#include <stdlib.h>
#include <math.h>
#endif

typedef struct {
    struct wl_display *display;
    struct wl_registry *registry;
    struct wl_compositor *compositor;
    struct wl_shell *shell;
    struct wl_surface *surface;
    struct wl_shell_surface *role;
    struct wl_egl_window *window;
    int width, height;
#ifdef AURORA_APP
    AuroraInput input;
    struct wl_output *output;
    int output_transform;
    AuroraClipboard clipboard;
#ifdef AURORA_NGF
    DBusConnection *feedback;
#endif
    bool responsive;
    float requested_width, requested_height;
    bool hidden, light;
    bool showcase, offscreen, readback;
    bool counter, motion, started, moved, settled;
    GLuint fbo, color;
    int frame_width, frame_height;
    unsigned frames;
    AuroraQuads *renderer;
    AuroraText *text;
    struct qt_surface_extension *extension;
    struct qt_extended_surface *extended;
    bool scripted;
    int step;
    bool opened, failed, committed, seen_zero, seen_one;
    uint8_t payload[4096];
    size_t payload_len;
#endif
} Window;

#ifdef AURORA_APP
static const struct wl_output_listener output_events;
#endif

static void global(void *data, struct wl_registry *reg, uint32_t id,
                   const char *name, uint32_t version) {
    (void)version;
    Window *w = data;
    if (!strcmp(name, "wl_compositor") && !w->compositor)
        w->compositor = wl_registry_bind(reg, id, &wl_compositor_interface, version>=2 ? 2 : 1);
    if (!strcmp(name, "wl_shell") && !w->shell)
        w->shell = wl_registry_bind(reg, id, &wl_shell_interface, 1);
#ifdef AURORA_APP
    if (!w->scripted && !strcmp(name,"wl_output") && !w->output && version>=2) {
        w->output=wl_registry_bind(reg,id,&wl_output_interface,2);
        if (w->output) wl_output_add_listener(w->output,&output_events,w);
    }
    if (!w->scripted && !strcmp(name, "wl_seat") && !w->input.seat)
        input_bind(&w->input, reg, id, version);
    if (!w->scripted && !strcmp(name, "wl_data_device_manager") && !w->clipboard.manager)
        w->clipboard.manager = wl_registry_bind(reg,id,&wl_data_device_manager_interface,1);
    if (!w->scripted && !strcmp(name, "zwp_text_input_manager_v2") && !w->input.manager)
        w->input.manager = wl_registry_bind(reg, id, &zwp_text_input_manager_v2_interface, 1);
    if (!w->scripted && !strcmp(name, "qt_surface_extension") && !w->extension)
        w->extension = wl_registry_bind(reg, id, &qt_surface_extension_interface, 1);
#endif
}

static void removed(void *data, struct wl_registry *reg, uint32_t id) {
    (void)data; (void)reg; (void)id;
}

static void ping(void *data, struct wl_shell_surface *role, uint32_t serial) {
    (void)data;
    wl_shell_surface_pong(role, serial);
}

#ifdef AURORA_APP
static int content_width(const Window *w) { return w->width-w->input.left-w->input.right; }
static int content_height(const Window *w) { return w->height-w->input.top-w->input.bottom; }
static int visible_height(const Window *w) {
    int y=w->input.panel_y,h=w->input.panel_h;
    if (h>0 && y>w->input.top && y<w->height && h>=w->height-y-1)
        return fminf(content_height(w),y-w->input.top);
    return content_height(w);
}

static void resize_scene(void *owner) {
    Window *w=owner;
#ifdef AURORA_INSETS
    const int edges[4]={AURORA_INSETS};
    input_insets(&w->input,edges,w->width,w->height);
#endif
    float short_side=fminf(w->width,w->height);
    w->input.scale=w->scripted ? 2.f : fminf(3.f,fmaxf(1.f,short_side/360.f))*w->input.zoom;
    if (!w->responsive && w->requested_width && w->requested_height)
        w->input.scale=fminf(w->input.scale,fminf(content_width(w)/w->requested_width,content_height(w)/w->requested_height)*w->input.zoom);
    if (w->text) ui_text_set_scale(aurora_fonts(w->text),w->input.scale);
    if (w->opened) input_push(&w->input,2,lroundf(content_width(w)*16.f/w->input.scale),
                                         lroundf(visible_height(w)*16.f/w->input.scale));
}
#endif

static void configure(void *data, struct wl_shell_surface *role, uint32_t edges,
                      int32_t width, int32_t height) {
    (void)role; (void)edges;
    Window *w = data;
    if (width <= 0 || height <= 0 || width>32768 || height>32768) return;
#ifdef AURORA_APP
    w->input.surface_w=width;
    w->input.surface_h=height;
    if (w->input.transform&1) { int tmp=width; width=height; height=tmp; }
    if (width!=w->width || height!=w->height) {
        if (w->input.touching || w->input.pressed) input_push(&w->input,12,0,0);
        input_reset(&w->input);
        w->input.panel_y=w->input.panel_h=0;
    }
#endif
    w->width = width;
    w->height = height;
    if (w->window) {
        wl_egl_window_resize(w->window, width, height, 0, 0);
#ifdef AURORA_APP
        if (!w->scripted) resize_scene(w);
#endif
    }
}

static void popup_done(void *data, struct wl_shell_surface *role) {
    (void)data; (void)role;
}

#ifdef AURORA_APP
static void geometry(void *data, struct wl_output *o, int x,int y,int pw,int ph,int sub,
                     const char *make,const char *model,int transform) {
    (void)o;(void)x;(void)y;(void)pw;(void)ph;(void)sub;(void)make;(void)model;
    if (transform>=0 && transform<=3) ((Window *)data)->output_transform=transform;
}
static void output_done(void *data,struct wl_output *o) {
    (void)o;
    Window *w=data;
    AuroraInput *in=&w->input;
    if (!w->surface || wl_proxy_get_version((struct wl_proxy *)w->surface)<2 ||
        in->transform==w->output_transform) return;
    if (in->touching || in->pressed) input_push(in,12,0,0);
    input_reset(in);
    in->panel_y=in->panel_h=0;
    in->transform=w->output_transform;
    wl_surface_set_buffer_transform(w->surface,in->transform);
    configure(w,w->role,0,in->surface_w,in->surface_h);
}
static void output_mode(void *d,struct wl_output *o,uint32_t f,int w,int h,int hz) {
    (void)d;(void)o;(void)f;(void)w;(void)h;(void)hz;
}
static void output_scale(void *d,struct wl_output *o,int n) { (void)d;(void)o;(void)n; }
static const struct wl_output_listener output_events={
    .geometry=geometry,.mode=output_mode,.done=output_done,.scale=output_scale
};

static void visibility(void *data, struct qt_extended_surface *surface, int32_t state) {
    (void)surface;
    Window *w = data;
    w->hidden=state==0 || state==3;
    if (w->hidden) w->input.repeat_at=0;
    if (w->hidden) input_reset(&w->input);
    if (w->hidden && w->text) aurora_evict_icon(w->text,NULL,0);
    input_push(&w->input, w->hidden ? 12 : 13, 0, 0);
    if (!w->hidden && w->opened) resize_scene(w);
}
static void property(void *data, struct qt_extended_surface *s, const char *key, struct wl_array *a) {
    (void)data; (void)s; (void)key; (void)a;
}
static void close_requested(void *data, struct qt_extended_surface *surface) {
    (void)surface;
    Window *w = data;
    input_push(&w->input, 10, 0, 0);
}
#endif

static bool open_window(Window *w) {
    static const struct wl_registry_listener globals = {global, removed};
    static const struct wl_shell_surface_listener events = {ping, configure, popup_done};
    w->display = wl_display_connect(NULL);
    if (!w->display) return false;
    w->registry = wl_display_get_registry(w->display);
    if (!w->registry || wl_registry_add_listener(w->registry, &globals, w) < 0 ||
        wl_display_roundtrip(w->display) < 0 || !w->compositor || !w->shell) return false;
    w->surface = wl_compositor_create_surface(w->compositor);
    if (!w->surface) return false;
#ifdef AURORA_APP
    w->input.surface = w->surface;
    w->input.surface_w=w->width;
    w->input.surface_h=w->height;
    output_done(w,w->output);
    ime_open(&w->input);
    clipboard_open(&w->clipboard,w->input.seat);
#endif
    w->role = wl_shell_get_shell_surface(w->shell, w->surface);
    if (!w->role || wl_shell_surface_add_listener(w->role, &events, w) < 0) return false;
#ifdef AURORA_APP
    wl_shell_surface_set_class(w->role, AURORA_APP_ID);
#else
    wl_shell_surface_set_title(w->role, "Blood renderer test");
#endif
    wl_shell_surface_set_maximized(w->role, NULL);
#ifdef AURORA_APP
    if (w->extension) {
        static const struct qt_extended_surface_listener listener = {visibility, property, close_requested};
        w->extended = qt_surface_extension_get_extended_surface(w->extension, w->surface);
        if (!w->extended || qt_extended_surface_add_listener(w->extended, &listener, w)) return false;
    }
#endif
    if (wl_display_roundtrip(w->display) < 0) return false;
    w->window = wl_egl_window_create(w->surface, w->width, w->height);
    return w->window != NULL;
}

static void close_window(Window *w) {
#ifdef AURORA_APP
    clipboard_close(&w->clipboard);
    input_close(&w->input);
    if (w->output) wl_output_destroy(w->output);
    if (w->extended) qt_extended_surface_destroy(w->extended);
    if (w->extension) qt_surface_extension_destroy(w->extension);
#endif
    if (w->window) wl_egl_window_destroy(w->window);
    if (w->role) wl_shell_surface_destroy(w->role);
    if (w->surface) wl_surface_destroy(w->surface);
    if (w->shell) wl_shell_destroy(w->shell);
    if (w->compositor) wl_compositor_destroy(w->compositor);
    if (w->registry) wl_registry_destroy(w->registry);
    if (w->display) wl_display_disconnect(w->display);
}

#ifdef AURORA_APP
extern uint8_t AURORA_ENTRY(float width, float height);
static _Thread_local Window *active;
static bool live_host(uint64_t h);
static const char sample[] = "Привет";

uint64_t blood_ui_capabilities(void) {
    uint64_t caps=UI_CAP_IME | UI_CAP_TRIS | UI_CAP_ICONS | UI_CAP_LAYER_OVERLAY |
           UI_CAP_UI_SCALE | UI_CAP_EXTERNAL_TEX | UI_CAP_SHADER_RELOAD;
#ifdef AURORA_NGF
    if (active && active->feedback) caps|=UI_CAP_HAPTICS;
#endif
    return caps;
}

uint64_t blood_ui_reload_shaders(uint64_t h,const uint8_t *src,uint64_t len) {
    if (!live_host(h) || !aurora_reload(active->renderer,src,len)) return 0;
    if (active->renderer->reload_state==2) resize_scene(active);
    return 1;
}
uint64_t blood_ui_shader_reload_status(uint64_t h,uint8_t *out,uint64_t cap) {
    return live_host(h) ? aurora_reload_status(active->renderer,out,cap) : 0;
}
uint64_t blood_ui_upload_external_pixels(uint64_t host,uint64_t slot,const uint8_t *p,uint64_t len,
                                        uint64_t width,uint64_t height,uint64_t stride,uint64_t order) {
    if (!host) return 0;
    return aurora_external(((Window *)(uintptr_t)host)->renderer,slot,p,len,width,height,stride,order);
}
uint64_t blood_ui_clear_external_texture(uint64_t host,uint64_t slot) {
    if (!host || !slot || slot>UI_MAX_EXTERNAL) return 0;
    GLuint *texture=&((Window *)(uintptr_t)host)->renderer->external[slot-1];
    glDeleteTextures(1,texture);
    *texture=0;
    return 1;
}
uint64_t blood_ui_font(uint64_t host,uint64_t face,const uint8_t *spec,uint64_t size,uint64_t weight) {
    if (!host || face>=UI_FACE_SLOTS || weight>UINT32_MAX) return 0;
    return ui_text_register_face(aurora_fonts(((Window *)(uintptr_t)host)->text),face,spec,size,weight);
}
uint64_t blood_ui_haptic(uint64_t h,uint64_t k) {
#ifdef AURORA_NGF
    return live_host(h) && !active->hidden && feedback_play(active->feedback,k);
#else
    (void)h;(void)k;return 0;
#endif
}
uint64_t blood_ui_set_screen_share_private(uint64_t h,uint64_t v) { (void)h;(void)v;return 0; }
uint64_t blood_ui_set_dock_icon_visible(uint64_t h,uint64_t v) { (void)h;(void)v;return 0; }
uint64_t blood_ui_set_glass(uint64_t h,const GlassKnobs *k,uint64_t n) { (void)h;(void)k;(void)n;return 0; }
uint64_t blood_ui_evict_icon(uint64_t h,const uint8_t *k,uint64_t n) {
    return live_host(h) ? aurora_evict_icon(active->text,k,n) : 0;
}

static bool begin_offscreen(Window *w,int width,int height) {
    if (!w->fbo) glGenFramebuffers(1,&w->fbo);
    glBindFramebuffer(GL_FRAMEBUFFER,w->fbo);
    if (!w->color || w->frame_width!=width || w->frame_height!=height) {
        if (!w->color) glGenRenderbuffers(1,&w->color);
        glBindRenderbuffer(GL_RENDERBUFFER,w->color);
        glRenderbufferStorage(GL_RENDERBUFFER,GL_RGBA8,width,height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,w->color);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE || glGetError()) return false;
        w->frame_width=width;
        w->frame_height=height;
    }
    return true;
}

uint64_t blood_ui_read_pixels(uint64_t host,uint8_t *dst,uint64_t len) {
    Window *w=(Window *)(uintptr_t)host;
    if (!w || !w->fbo) return 0;
    size_t width=w->frame_width,height=w->frame_height,bytes=width*height*4;
    if (!len) return ((uint64_t)width<<32)|height;
    if (!dst || len<bytes) return 0;
    glBindFramebuffer(GL_FRAMEBUFFER,w->fbo);
    glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,dst);
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    if (glGetError()) return 0;
    uint8_t srgb[256];
    for (unsigned i=0;i<256;i++) {
        float c=i/255.f;
        srgb[i]=lroundf(255.f*(c<=0.0031308f ? 12.92f*c : 1.055f*powf(c,1.f/2.4f)-0.055f));
    }
    for (size_t y=0;y<(height+1)/2;y++) for (size_t x=0;x<width;x++) {
        uint8_t *a=dst+4*(y*width+x),*b=dst+4*((height-1-y)*width+x);
        uint8_t top[]={srgb[b[2]],srgb[b[1]],srgb[b[0]],b[3]};
        uint8_t bottom[]={srgb[a[2]],srgb[a[1]],srgb[a[0]],a[3]};
        memcpy(a,top,4);
        memcpy(b,bottom,4);
    }
    w->readback=true;
    return bytes;
}
uint64_t blood_ui_set_ui_scale(uint64_t host,uint64_t milli) {
    Window *w=(Window *)(uintptr_t)host;
    if (!w || milli<750 || milli>1600) return 0;
    w->input.zoom=milli/1000.f;
    resize_scene(w);
    return 1;
}
float blood_ui_ui_scale(uint64_t host) { return ((Window *)(uintptr_t)host)->input.zoom; }
uint64_t blood_ui_image(uint64_t host,uint64_t id,const uint8_t *rgba,uint64_t len,uint64_t width,uint64_t height) {
    return aurora_image_upload(((Window *)(uintptr_t)host)->renderer,id,rgba,len,width,height);
}
uint64_t blood_ui_image_release(uint64_t host,uint64_t id) {
    return aurora_image_release(((Window *)(uintptr_t)host)->renderer,id);
}
uint64_t blood_ui_now_ns(void) { return input_now(); }

static bool live_host(uint64_t h) {
    return active && active->opened && h==(uintptr_t)active;
}

uint64_t blood_ui_adopt(uint64_t h) { return live_host(h) ? h : 0; }

uint64_t blood_ui_set_title(uint64_t h,const uint8_t *title,uint64_t len) {
    if (!live_host(h) || !active->role || len>=4096 ||
        (len && (!title || memchr(title,0,len) || ui_utf8_clamp(title,len,len)!=len))) return 0;
    char name[4096];
    if (len) memcpy(name,title,len);
    name[len]=0;
    wl_shell_surface_set_title(active->role,name);
    return 1;
}

uint64_t blood_ui_set_theme(uint64_t h,uint64_t light) {
    if (!live_host(h) || light>1) return 0;
    active->light=light;
    return 1;
}

void blood_ui_set_logical_size(uint64_t h,uint32_t width,uint32_t height) {
    if (!live_host(h) || !width || !height || width>16384 || height>16384) return;
    active->requested_width=width;
    active->requested_height=height;
    active->responsive=false;
    resize_scene(active);
}

uint64_t blood_ui_window_display(uint64_t h,DisplayMetrics *out,uint64_t cap) {
    if (!live_host(h) || !out || !cap) return 0;
    float scale=active->input.scale;
    blood_f32x4 frame={0,0,active->width/scale,active->height/scale};
    blood_f32x4 visible={active->input.left/scale,active->input.top/scale,
                         content_width(active)/scale,visible_height(active)/scale};
    *out=(DisplayMetrics){.frame=frame,.visible=visible,.scale=scale,
                          .flags=UI_DISPLAY_IS_PRIMARY|UI_DISPLAY_TOP_LEFT_ORIGIN};
    return 1;
}

uint64_t blood_ui_display_at_pointer(uint64_t h,DisplayMetrics *out,uint64_t cap) {
    if (!live_host(h) || !active->input.inside) return 0;
    return blood_ui_window_display(h,out,cap);
}

uint64_t blood_ui_open(uint64_t width, uint64_t height, const uint8_t *title, uint64_t len, uint64_t kind) {
    if (!active || active->opened || (kind & UI_WINDOW_KIND_MASK) != UI_WINDOW_STANDARD) return 0;
    if (!width || !height || width>16384 || height>16384) return 0;
    active->responsive=fabsf(width-content_width(active)/active->input.scale)<1.f &&
                       fabsf(height-content_height(active)/active->input.scale)<1.f;
    active->requested_width=width;
    active->requested_height=height;
    resize_scene(active);
    active->input.wake_fd=wake_open((uintptr_t)active);
    if (active->input.wake_fd<0) return 0;
    active->opened=true;
    active->light=(kind&UI_WINDOW_LIGHT)!=0;
    blood_ui_set_title((uintptr_t)active,title,len);
    return (uintptr_t)active;
}

uint64_t blood_ui_close(uint64_t host) {
    if (!active || host!=(uintptr_t)active) return 0;
    wake_close(host);
    active->opened=false;
    return 0;
}

uint64_t blood_ui_poll(uint64_t host, uint64_t wait, HostEvent *next, uint64_t cap) {
    Window *w = (Window *)(uintptr_t)host;
    if (!w || !next || !cap) return 0;
    uint64_t deadline = input_now() + (wait > 2000 ? 2000 : wait)*1000000;
    if (w->scripted && w->motion) {
        int step=w->step++;
        if (step==1 || step==2) input_push(&w->input,step+3,110*16,182*16);
        if (step==5 || step==6) input_push(&w->input,step-1,720*16,158*16);
        if (step>65 || w->settled) input_push(&w->input,10,0,0);
    } else if (w->scripted && !w->counter) {
        if (++w->step>6) input_push(&w->input,10,0,0);
    } else if (w->scripted && !w->failed) {
        int step = w->step++;
        if (step==0) input_push(&w->input, 1, 0, 0);
        else if (step<=4) {
            input_push(&w->input, (step & 1) ? 4 : 5, w->width * 4, (step <= 2 ? 240 : 402) * 16);
        } else if (step==5) {
            if (!w->input.focused) w->failed=true;
            memcpy(w->payload, sample, sizeof sample);
            input_push(&w->input, 16, sizeof sample-1, 0);
        } else if (step==6) deadline=input_now()+5000000;
        else input_push(&w->input, 10, 0, 0);
    }
    if (w->hidden) deadline=UINT64_MAX;
    if (!w->failed && input_next(&w->input, w->display, next, w->payload, sizeof w->payload, deadline)<0)
        w->failed=true;
    if (w->failed) *next=(HostEvent){.kind=10,.t_ns=input_now()};
    if (w->scripted && w->counter && w->step==7 && (next->kind!=1 || next->t_ns<deadline)) w->failed=true;
    w->payload_len=next->kind==16 ? (uint32_t)next->a : next->kind==15 ? next->mods : 0;
    return 1;
}

uint64_t blood_ui_poll_live(uint64_t host, uint64_t ms, HostEvent *ev, uint64_t cap, UiLiveEventFn cb, uint64_t ctx) {
    (void)cb; (void)ctx;
    return blood_ui_poll(host, ms, ev, cap);
}

uint64_t blood_ui_set_ime_cursor(uint64_t host, const ImeCursor *c, uint64_t count) {
    Window *w=(Window *)(uintptr_t)host;
    if (!c || !count) return 0;
    float scale=w->input.scale;
    if (w->input.ime && c->active) {
        int x=c->x*scale,y=c->y*scale,a=fmaxf(1,c->w*scale),b=fmaxf(1,c->h*scale);
        x+=w->input.left;
        y+=w->input.top;
        int sw=w->input.surface_w,sh=w->input.surface_h;
        switch (w->input.transform) {
            case 1: zwp_text_input_v2_set_cursor_rectangle(w->input.ime,y,sh-x-a,b,a); break;
            case 2: zwp_text_input_v2_set_cursor_rectangle(w->input.ime,sw-x-a,sh-y-b,a,b); break;
            case 3: zwp_text_input_v2_set_cursor_rectangle(w->input.ime,sw-y-b,x,b,a); break;
            default: zwp_text_input_v2_set_cursor_rectangle(w->input.ime,x,y,a,b);
        }
    }
    if (!c->active || !w->input.focused) ime_update(&w->input,c->active,NULL,0,0,0);
    return 1;
}

uint64_t blood_ui_aurora_surrounding(uint64_t host,const uint8_t *text,uint64_t len,uint64_t caret,uint64_t anchor) {
    if (!live_host(host) || !active->input.focused) return 0;
    ime_update(&active->input,true,text,len,caret,anchor);
    return 1;
}

uint64_t blood_ui_ime_preedit(uint64_t host, uint8_t *buf, uint64_t cap) {
    Window *w=(Window *)(uintptr_t)host;
    if (!buf || cap<w->payload_len) return 0;
    memcpy(buf,w->payload,w->payload_len);
    return w->payload_len;
}
uint64_t blood_ui_ime_commit(uint64_t host, uint8_t *buf, uint64_t cap) {
    uint64_t n=blood_ui_ime_preedit(host,buf,cap);
    ((Window *)(uintptr_t)host)->payload_len=0;
    return n;
}

float blood_ui_measure_text(uint64_t host,const uint8_t *s,uint64_t n,float pt,uint64_t face,
                            const uint8_t *family,uint64_t len) {
    Window *w=(Window *)(uintptr_t)host;
    return ui_text_measure(aurora_fonts(w->text),w->input.scale,s,n,pt,face,family,len);
}

uint64_t blood_ui_font_metrics(uint64_t host,float pt,uint64_t face,float *out,uint64_t cap) {
    Window *w=(Window *)(uintptr_t)host;
    return cap>=4 && out && ui_text_font_metrics(aurora_fonts(w->text),pt,face,out) ? 4 : 0;
}

// Single maximized surface. Optional desktop services are not advertised.
uint64_t blood_ui_gpu_fence(uint64_t h,uint64_t t) { (void)h;(void)t;return 0; }
uint64_t blood_ui_set_visible(uint64_t h,uint64_t v) { (void)h;return v==1; }
uint64_t blood_ui_set_min_size(uint64_t h,float x,float y) { (void)h;(void)x;(void)y;return 0; }
uint64_t blood_ui_set_overlay_hits(uint64_t h,const ClipRect *r,uint64_t n,uint64_t b) {
    (void)h;(void)r;(void)n;(void)b;return 0;
}
uint64_t blood_ui_toggle_fullscreen(uint64_t h) { (void)h;return 0; }
uint64_t blood_ui_panel_origin(uint64_t h,float *xy,uint64_t n) { (void)h;(void)xy;(void)n;return 0; }
uint64_t blood_ui_clipboard_read(uint64_t h,uint8_t *s,uint64_t n) {
    Window *w=(Window *)(uintptr_t)h;
    return clipboard_read(&w->clipboard,w->display,s,n);
}
uint64_t blood_ui_clipboard_write(uint64_t h,const uint8_t *s,uint64_t n) {
    Window *w=(Window *)(uintptr_t)h;
    return clipboard_write(&w->clipboard,w->input.selection_serial,s,n);
}
uint64_t blood_ui_a11y_update(uint64_t h,const A11yNode *a,uint64_t n,const uint64_t *r,uint64_t m,
                              const uint8_t *s,uint64_t l,uint64_t f,uint64_t c) {
    (void)h;(void)a;(void)n;(void)r;(void)m;(void)s;(void)l;(void)f;(void)c;return 0;
}

// Synchronous callback: the borrowed frame expires when we return to Blood.
static bool draw_frame(Window *w, const QuadInst *items, size_t count,
    const TextRun *runs, size_t nr, const uint8_t *bytes, size_t len,
    const ClipRect *clips, size_t nc, const TriInst *tris, size_t nt,
    const StrokeInst *strokes, size_t ns, const IconRun *icons, size_t ni,
    const ImageInst *images, size_t nm) {
    glViewport(w->offscreen?0:w->input.left,w->offscreen?0:w->input.bottom,w->width,w->height);
    if (w->light) glClearColor(1,1,1,1);
    else glClearColor(0.01f, 0.02f, 0.035f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    uint32_t mask[2][8]={{0}};
    for (size_t i=0;i<count;i++) ui_band_mask_set(mask[!!(items[i].flags&4)],ui_draw_band(items[i].flags));
    for (size_t i=0;i<nt;i++) ui_band_mask_set(mask[!!(tris[i].meta[1]&4)],ui_tri_band(tris+i));
    for (size_t i=0;i<nm;i++) ui_band_mask_set(mask[!!(images[i].flags&4)],ui_draw_band(images[i].flags));
    for (size_t i=0;i<ns;i++) ui_band_mask_set(mask[!!(strokes[i].meta[2]&4)],ui_stroke_band(strokes+i));
    for (size_t i=0;i<ni;i++) ui_band_mask_set(mask[!!(icons[i].kind&UI_ICON_OVERLAY)],ui_icon_band(icons+i));
    for (size_t i=0;i<nr;i++) ui_band_mask_set(mask[!!(runs[i].align&UI_RUN_OVERLAY)],ui_run_band(runs+i));
    float scale=w->input.scale,width=w->width/scale,height=w->height/scale;
    // Keep source order within each band. Borrow contiguous spans without copying the frame.
#define SPANS(length, flags, draw) do { \
    for (size_t i=0;i<(length);) { \
        if (((flags)&0xff04u)!=key) { ++i; continue; } \
        size_t start=i++; \
        while (i<(length) && ((flags)&0xff04u)==key) ++i; \
        if (!(draw)) return false; \
    } \
} while (0)
    for (unsigned layer=0;layer<2;layer++) for (unsigned word=0;word<8;word++)
    for (uint32_t bits=mask[layer][word];bits;bits&=bits-1) {
        unsigned band=word*32+__builtin_ctz(bits);
        uint32_t key=(band<<8)|(layer<<2);
        SPANS(count,items[i].flags,aurora_quads_draw(w->renderer,items+start,i-start,clips,nc,width,height,scale));
        SPANS(nt,tris[i].meta[1],aurora_canvas_draw(w->renderer,tris+start,i-start,NULL,0,clips,nc,width,height,scale));
        SPANS(nm,images[i].flags,aurora_images_draw(w->renderer,images+start,i-start,clips,nc,width,height,scale));
        SPANS(ns,strokes[i].meta[2],aurora_canvas_draw(w->renderer,NULL,0,strokes+start,i-start,clips,nc,width,height,scale));
        if (!aurora_text_draw(w->text,runs,nr,icons,ni,layer,band,bytes,len,clips,nc,w->width,w->height,scale,w->light)) return false;
    }
#undef SPANS
    if (w->scripted && w->motion && w->step>=3) {
        // Sample the selection pill above the text baseline, in logical points.
        GLubyte row[384*4];
        int span=lroundf(384*scale);
        if (span>384 || span<4) return false;
        glReadPixels(lroundf(396*scale),w->height-lroundf(149*scale),span,1,GL_RGBA,GL_UNSIGNED_BYTE,row);
        if (glGetError()) return false;
        int total=0,sum=0;
        for (int i=0;i<span;i++) {
            if (row[4*i+2]>180 && row[4*i+2]>row[4*i]+100) { total++;sum+=i; }
        }
        if (total>span/12) {
            float center=(float)sum/total/span;
            if (w->step<=6 && center<0.24f) w->started=true;
            if (w->started && center>0.24f && center<0.76f) w->moved=true;
            // llvmpipe can finish the spring in fewer presentations than a GPU.
            if (w->moved && fabsf(center-0.875f)<0.02f && fabsf((float)total/span-0.25f)<0.03f)
                w->settled=true;
        }
    } else if (w->scripted && w->counter) {
        // The top segment is lit for zero, dark for one. The right stays lit.
        GLubyte top[4], right[4];
        glReadPixels(w->width / 2, w->height - 89, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, top);
        glReadPixels(w->width / 2 + 60, w->height - 145, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, right);
        printf("frame %d: %zu quads, green(top/right) = %u/%u\n", w->step, count, top[1], right[1]);
        if (glGetError() || count < 10 || nr < 3 || ni!=1 || ns!=1 || nt!=1 || right[1] < 180) return false;
        if (w->step<=2 && top[1]>=180) w->seen_zero=true;
        if (w->step>=3 && top[1]<=40) w->seen_one=true;
        for (size_t i=0;i<nr;i++) {
            if (runs[i].byte_len==sizeof sample-1 && runs[i].byte_off+sizeof sample-1<=len &&
                !memcmp(bytes+runs[i].byte_off,sample,sizeof sample-1) &&
                !strcmp(w->input.surrounding,sample) && w->input.caret==sizeof sample-1 &&
                w->input.anchor==w->input.caret) w->committed=true;
        }
        // The Cyrillic heading sits on the clear background, without a quad.
        GLubyte label[520 * 64 * 4];
        if (w->width < 520 || w->height < 736) return false;
        glReadPixels(w->width/2-260, w->height-736, 520, 64, GL_RGBA, GL_UNSIGNED_BYTE, label);
        unsigned lit = 0;
        for (size_t i = 1; i < sizeof label; i += 4) lit += label[i] > 100;
        if (glGetError() || lit < 100) return false;
    }
    if (w->offscreen) return true;
    ++w->frames;
    return !w->window || eglSwapBuffers(eglGetCurrentDisplay(), eglGetCurrentSurface(EGL_DRAW));
}

uint64_t blood_ui_present_frame(uint64_t host,const QuadInst *q,uint64_t nq,const TriInst *t,uint64_t nt,
    const IconRun *icons,uint64_t ni,const TextRun *r,uint64_t nr,const uint8_t *bytes,uint64_t len,
    const StrokeInst *s,uint64_t ns,const ImageInst *images,uint64_t nm,const ClipRect *clips,uint64_t nc,
    uint64_t flags,uint64_t sidebar) {
    (void)sidebar;
    Window *w=(Window *)(uintptr_t)host;
    if (w->hidden) return 0;
    uint64_t start=input_now();
    int width=w->width,height=w->height;
    w->offscreen=(flags&UI_PRESENT_OFFSCREEN)!=0;
    if (w->offscreen) {
        w->width=fmaxf(1,roundf(w->requested_width*w->input.scale));
        w->height=fmaxf(1,roundf(w->requested_height*w->input.scale));
    } else {
        w->width=content_width(w);
        w->height=content_height(w);
    }
    if (w->offscreen && !begin_offscreen(w,w->width,w->height)) w->failed=true;
    if (!w->failed && !draw_frame(w,q,nq,r,nr,bytes,len,clips,nc,t,nt,s,ns,icons,ni,images,nm)) w->failed=true;
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    w->width=width;
    w->height=height;
    w->offscreen=false;
    return (input_now()-start)/1000;
}
#else
static bool pixel(int x, int y, int height, int red, int green) {
    GLubyte rgba[4] = {0};
    glReadPixels(x, height - 1 - y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    if (glGetError() == GL_NO_ERROR && rgba[0] >= red-1 && rgba[0] <= red+1 &&
        rgba[1] >= green-1 && rgba[1] <= green+1 && !rgba[2] && rgba[3] == 255) return true;
    fprintf(stderr, "(%d,%d) got %u,%u,%u,%u; expected %d,%d,0,255\n",
            x, y, rgba[0], rgba[1], rgba[2], rgba[3], red, green);
    return false;
}

static bool frame(AuroraQuads *q, int width, int height) {
    // IEEE binary16 bit patterns also work on GCC targets without _Float16.
    const uint16_t one = 0x3c00, half = 0x3800, eight = 0x4800;
    const uint16_t red[] = {one, 0, 0, one}, green[] = {0, half, 0, half};
    const uint16_t corners[] = {eight, 0, 0, 0};
    QuadInst items[] = {
        {.rect = {4, 4, 48, 36}},
        {.rect = {16, 8, 24, 24}, .clip = {20, 8, 16, 24}},
        {.rect = {0, 0, 64, 64}, .clip = {1, 1, 0, 64}},
        {.rect = {2, 45, 16, 16}, .kind = 5},
        {.rect = {20, 45, 16, 16}, .kind = 5},
        {.rect = {40, 45, 24, 19}},
        {.rect = {44, 46, 16, 6}},
    };
    memcpy(&items[0].radii, corners, sizeof corners);
    memcpy(&items[0].fill, red, sizeof red);
    memcpy(&items[1].fill, green, sizeof green);
    memcpy(&items[2].fill, red, sizeof red);
    const uint16_t lime[] = {0, one, 0, one};
    const uint16_t vertical[] = {one, 0, 0, 0};
    const uint16_t shadow[] = {0x4000, eight, 0, half};
    for (int i=3; i<=4; i++) {
        memcpy(&items[i].fill, red, sizeof red);
        memcpy(&items[i].second_ink, lime, sizeof lime);
    }
    memcpy(&items[4].shadow, vertical, sizeof vertical);
    memcpy(&items[5].fill, red, sizeof red);
    memcpy(&items[6].fill, lime, sizeof lime);
    memcpy(&items[6].shadow, shadow, sizeof shadow);
    TriInst tri = {.a={4,16}, .b={16,16}, .c={4,28}, .meta={0,0,0,0}};
    memcpy(&tri.ink_a, lime, sizeof lime);
    memcpy(&tri.ink_b, lime, sizeof lime);
    memcpy(&tri.ink_c, lime, sizeof lime);
    ClipRect mask = {.rect={7,16,10,12}};
    StrokeInst strokes[] = {
        {.ctrl={20,36,28,30}, .end_w={36,36,1,18}, .meta={UINT32_MAX,0,1,0}},
        {.ctrl={44,24,0,3.141593f}, .end_w={6,0,1,19}, .meta={UINT32_MAX,0,1,2}},
    };
    const uint16_t full[] = {0, one, 0, 0};
    for (int i=0; i<2; ++i) {
        memcpy(&strokes[i].arc, full, sizeof full);
        memcpy(&strokes[i].ink, lime, sizeof lime);
    }
    glViewport(0, 0, width, height);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    QuadInst unsupported = {.kind = 64};
    const uint8_t texel[]={0,255,0,128};
    ImageInst img={.rect={40,8,8,8},.clip={42,8,6,8},.uv={0,0,1,1}};
    const uint16_t white[]={one,one,one,one};
    QuadInst glow={.rect={0.5f,0.5f,32,32},.kind=4};
    memcpy(&glow.fill,lime,sizeof lime);
    QuadInst glass={.rect={64,8,32,32},.kind=2,.flags=17};
    memcpy(&glass.radii,corners,sizeof corners);
    memcpy(&glass.border,white,sizeof white);
    const uint8_t bgra[]={0,0,255,255,0,0,0,0};
    ImageInst ext={.rect={8,8,32,32},.uv={0,0,1,1},.image=0x80000040u};
    memcpy(&ext.tint,white,sizeof white);
    if (!aurora_quads_draw(q,&glow,1,NULL,0,width,height,1) ||
        !pixel(16,16,height,0,255) || !pixel(1,1,height,0,0) ||
        aurora_external(q,65,bgra,8,1,1,8,1) || aurora_external(q,64,bgra,7,1,1,8,1) ||
        !aurora_external(q,64,bgra,8,1,1,8,1) ||
        !aurora_images_draw(q,&ext,1,NULL,0,width,height,1) || !pixel(16,16,height,255,0) ||
        !aurora_quads_draw(q,&glass,1,NULL,0,width,height,1)) return false;
    glClear(GL_COLOR_BUFFER_BIT);
    QuadInst clipped={.rect={0,0,32,32},.flags=32};
    memcpy(&clipped.fill,lime,sizeof lime);
    static const uint8_t src[]="vec4 blood_material(uint slot,vec2 uv,vec2 size,vec4 fill){"
        "return slot==8u && uv.x<0.5 ? vec4(1,0,0,1) : fill;}";
    QuadInst custom=clipped;
    custom.kind=72;
    uint8_t msg[8];
    if (!aurora_quads_draw(q,&custom,1,&mask,1,width,height,1) ||
        !pixel(10,20,height,0,255) ||
        !aurora_reload(q,src,sizeof src-1) || q->reload_state!=2 ||
        !aurora_reload(q,src,6) || q->reload_state!=3 ||
        !(aurora_reload_status(q,msg,sizeof msg)>>52) ||
        !aurora_quads_draw(q,&custom,1,&mask,1,width,height,1) ||
        !pixel(10,20,height,255,0) || !pixel(16,20,height,0,255) ||
        !pixel(4,20,height,0,0)) return false;
    static const uint8_t reset[]="vec4 blood_material(uint slot,vec2 uv,vec2 size,vec4 fill){return fill;}";
    if (!aurora_reload(q,reset,sizeof reset-1) || q->reload_state!=2) return false;
    if (!aurora_quads_draw(q,&clipped,1,&mask,1,width,height,1) ||
        !pixel(10,20,height,0,255) || !pixel(4,20,height,0,0)) return false;
    glClear(GL_COLOR_BUFFER_BIT);
    memcpy(&img.tint,white,sizeof white);
    img.image=aurora_image_upload(q,0,texel,4,1,1);
    return aurora_quads_draw(q, NULL, 0, NULL, 0, width, height, 1) &&
           !aurora_quads_draw(q, &unsupported, 1, NULL, 0, width, height, 1) &&
           aurora_quads_draw(q, items, sizeof items / sizeof *items, NULL, 0, width / 2.f, height / 2.f, 2) &&
           pixel(9, 9, height, 0, 0) && pixel(101, 9, height, 255, 0) &&
           pixel(36, 32, height, 255, 0) && pixel(48, 32, height, 128, 128) &&
           pixel(11, 105, height, 195, 60) && pixel(48, 113, height, 68, 187) &&
           pixel(104, 98, height, 0, 255) && pixel(104, 113, height, 128, 0) &&
           aurora_canvas_draw(q, &tri, 1, strokes, 2, &mask, 1, width/2.f, height/2.f, 2) &&
           pixel(11, 36, height, 255, 0) && pixel(16, 36, height, 0, 255) &&
           pixel(56, 66, height, 0, 255) && pixel(88, 60, height, 0, 255) &&
           pixel(88, 36, height, 255, 0) && img.image &&
           !aurora_image_upload(q,img.image,texel,3,1,1) &&
           aurora_image_upload(q,img.image,texel,4,1,1)==img.image &&
           aurora_images_draw(q,&img,1,NULL,0,width/2.f,height/2.f,2) &&
           pixel(82,20,height,255,0) && pixel(90,20,height,127,128) &&
           aurora_image_release(q,img.image) && !aurora_image_release(q,img.image);
}
#endif

#ifdef AURORA_TEST_EMOJI
static bool mixed_text(AuroraText *text,int width,int height) {
    static const uint8_t sample[]="Я🔥🇷🇺👩🏽‍💻❤️Я";
    UiText *fonts=aurora_fonts(text);
    TextRun run={.rect={0,0,320,40},.size_milli=320,.rgba={255,255,255,255},.byte_len=sizeof sample-1};
    GlyphInst glyphs[32];
    ClipRect clips[1];
    uint32_t nc=0;
    float measured=ui_text_measure(fonts,2,sample,run.byte_len,20,0,NULL,0);
    uint32_t n=ui_text_shape(fonts,&run,1,sample,run.byte_len,false,glyphs,0,32,clips,&nc,1,0);
    if (n!=6 || !glyphs[0].size[1] || !glyphs[5].size[1]) {
        fprintf(stderr,"Mixed emoji run produced %u glyphs, expected 6\n",n);
        return false;
    }
    for (unsigned i=1;i<=4;i++) if (glyphs[i].size[1] || glyphs[i].size[0]!=48) return false;
    float letter=ui_text_measure(fonts,2,sample,2,20,0,NULL,0);
    if (fabsf(measured-2*letter-96)>.1f) return false;
    glViewport(0,0,width,height);
    glClearColor(0,0,0,1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (!aurora_text_draw(text,&run,1,NULL,0,false,0,sample,run.byte_len,NULL,0,width,height,2,false)) return false;
    uint8_t pixels[80][320][4];
    glReadPixels(0,height-80,320,80,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    unsigned colored=0,tail=0;
    for (int y=0;y<80;y++) for (int x=0;x<320;x++) {
        uint8_t *p=pixels[y][x];
        if (p[0]>p[2]+40) colored++;
        if (x>=glyphs[5].pos[0] && p[1]>128) tail++;
    }
    printf("Mixed text: %u color pixels, %u trailing letter pixels\n",colored,tail);
    return colored>100 && tail>10 && glGetError()==GL_NO_ERROR;
}
#endif

int main(int argc, char **argv) {
#ifdef AURORA_APP
    bool live = argc == 1 || (argc == 2 && !strcmp(argv[1], "--wayland-test"));
    if (!live && (argc != 2 || strcmp(argv[1], "--test"))) return 2;
    Window w = {.width = 720, .height = 1600, .scripted = argc == 2, .input.scale=2,
                .input.zoom=1, .input.owner=&w, .input.viewport=resize_scene};
#ifdef AURORA_SHOWCASE
    w.showcase=true;
#endif
#ifdef AURORA_COUNTER_TEST
    w.counter=true;
#endif
#ifdef AURORA_MOTION
    w.motion=true;
#endif
#else
    bool live = argc == 2 && !strcmp(argv[1], "--wayland");
    bool bench = argc == 2 && !strcmp(argv[1], "--bench");
    if (argc != 1 && !live && !bench) return 2;
    Window w = {.width = 128, .height = 128};
#endif
    EGLDisplay d = EGL_NO_DISPLAY;
    EGLContext ctx = EGL_NO_CONTEXT;
    EGLSurface surface = EGL_NO_SURFACE;
    AuroraQuads q = {0};
    int status = 1;
    const EGLint attrs[] = {EGL_SURFACE_TYPE, live ? EGL_WINDOW_BIT : EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    const EGLint version[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    const EGLint size[] = {EGL_WIDTH, w.width, EGL_HEIGHT, w.height, EGL_NONE};
    EGLConfig cfg;
    EGLint n;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "failed: %s (EGL %#x)\n", #expr, eglGetError()); goto done; \
} } while (0)
    if (live) CHECK(open_window(&w));
    d = eglGetDisplay(live ? (EGLNativeDisplayType)w.display : EGL_DEFAULT_DISPLAY);
    CHECK(eglInitialize(d, NULL, NULL));
    CHECK(eglBindAPI(EGL_OPENGL_ES_API));
    CHECK(eglChooseConfig(d, attrs, &cfg, 1, &n) && n == 1);
    ctx = eglCreateContext(d, cfg, EGL_NO_CONTEXT, version);
    CHECK(ctx != EGL_NO_CONTEXT);
#ifdef AURORA_APP
    // Blood supplies linear premultiplied color. Request hardware sRGB
    // encoding after blending, leaving offscreen readback in linear RGBA.
    const char *extensions=eglQueryString(d,EGL_EXTENSIONS);
    if (live && extensions && strstr(extensions,"EGL_KHR_gl_colorspace")) {
        const EGLint srgb[]={EGL_GL_COLORSPACE_KHR,EGL_GL_COLORSPACE_SRGB_KHR,EGL_NONE};
        surface=eglCreateWindowSurface(d,cfg,(EGLNativeWindowType)w.window,srgb);
        if (surface==EGL_NO_SURFACE) (void)eglGetError();
    }
#endif
    if (surface==EGL_NO_SURFACE)
        surface = live ? eglCreateWindowSurface(d, cfg, (EGLNativeWindowType)w.window, NULL)
                       : eglCreatePbufferSurface(d, cfg, size);
    CHECK(surface != EGL_NO_SURFACE);
    CHECK(eglMakeCurrent(d, surface, surface, ctx));
    printf("%s / %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));
    CHECK(aurora_quads_init(&q));
#ifdef AURORA_APP
    w.renderer = &q;
#ifdef AURORA_MATERIALS
    static const uint8_t materials[]={
#include "materials.inc"
    };
    CHECK(aurora_reload(&q,materials,sizeof materials));
    if (q.reload_state!=2) fprintf(stderr,"materials.glsl: %s\n",q.diagnostic);
    CHECK(!w.scripted || q.reload_state==2);
#endif
    w.text = aurora_text_init(w.renderer);
    CHECK(w.text);
#ifdef AURORA_TEST_EMOJI
    if (w.scripted) CHECK(mixed_text(w.text,w.width,w.height));
#endif
    resize_scene(&w);
    active=&w;
#ifdef AURORA_NGF
    if (live) w.feedback=feedback_open();
    if (live && w.scripted && w.feedback)
        printf("NGF accepted: %d\n",feedback_play(w.feedback,UI_HAPTIC_LEVEL_CHANGE));
#endif
    uint8_t exit_code=AURORA_ENTRY(content_width(&w)/w.input.scale,content_height(&w)/w.input.scale);
    wake_close((uintptr_t)&w);
    active=NULL;
    if (exit_code) fprintf(stderr,"Blood exit code: %u\n",exit_code);
    CHECK(!exit_code && !w.failed);
    if (w.scripted && w.motion) {
        printf("Motion Lab: %u frames, start=%d moving=%d end=%d\n",w.frames,w.started,w.moved,w.settled);
        CHECK(w.settled);
    } else if (w.scripted && w.showcase) {
        CHECK(w.readback && w.frames>=2);
        printf("PASS ui.smoke: offscreen BGRA readback and %u live frames\n",w.frames);
    } else if (w.scripted && w.counter) {
        CHECK(w.seen_zero && w.seen_one && w.committed);
        puts("PASS Blood counter: 0 -> 1, Cyrillic label, field focus and commit");
    } else if (w.scripted) {
        CHECK(w.frames>0);
        printf("PASS %s: %u frames\n",AURORA_APP_ID,w.frames);
    }
#else
    if (bench) {
        QuadInst tiles[256]={0};
        const uint16_t white[]={0x3c00,0x3c00,0x3c00,0x3c00};
        for (int i=0;i<256;i++) {
            tiles[i].rect=(blood_f32x4){(i%16)*8,(i/16)*8,7,7};
            memcpy(&tiles[i].fill,white,sizeof white);
        }
        glViewport(0,0,128,128);
        for (int round=0;round<4;round++) {
            struct timespec begin,end;
            clock_gettime(CLOCK_MONOTONIC,&begin);
            for (int i=0;i<500;i++)
                CHECK(aurora_quads_draw(&q,tiles,256,NULL,0,128,128,1));
            glFinish();
            clock_gettime(CLOCK_MONOTONIC,&end);
            if (round) printf("256 plain quads: %.2f us/batch\n",
                ((end.tv_sec-begin.tv_sec)*1e6+(end.tv_nsec-begin.tv_nsec)/1e3)/500);
        }
    }
    for (int i = 0; i < (live ? 3 : 1); ++i) {
        CHECK(frame(&q, w.width, w.height));
        if (live) {
            CHECK(eglSwapBuffers(d, surface));
            CHECK(wl_display_roundtrip(w.display) >= 0);
        }
    }
    printf("PASS %dx%d: scale, corners, clipping, blending, gradients, shadow, triangle, curve, arc, image\n", w.width, w.height);
#endif
    status = 0;
done:
#ifdef AURORA_APP
    if (w.fbo) glDeleteFramebuffers(1,&w.fbo);
    if (w.color) glDeleteRenderbuffers(1,&w.color);
    aurora_text_destroy(w.text);
#ifdef AURORA_NGF
    feedback_close(w.feedback);
#endif
#endif
    if (q.program) aurora_quads_destroy(&q);
    if (d != EGL_NO_DISPLAY) {
        eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (surface != EGL_NO_SURFACE) eglDestroySurface(d, surface);
        if (ctx != EGL_NO_CONTEXT) eglDestroyContext(d, ctx);
        eglTerminate(d);
    }
    close_window(&w);
    return status;
}
