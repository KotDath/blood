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
void aurora_dialog_close(void);
#include <poll.h>
#include <errno.h>
#include <png.h>
#include <unistd.h>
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
    uint64_t handle;
    EGLSurface target;
    bool secondary;
    float opacity,radius;
    struct wl_output *output;
    int output_transform,mode_width,mode_height;
    bool shell_configured;
    AuroraClipboard clipboard;
#ifdef AURORA_NGF
    DBusConnection *feedback;
#endif
    bool responsive;
    float requested_width, requested_height;
    bool hidden, light, encode_srgb;
    bool showcase, offscreen, readback, captured;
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
    if (!strcmp(name,"wl_output") && !w->output && version>=2) {
        w->output=wl_registry_bind(reg,id,&wl_output_interface,2);
        if (w->output) wl_output_add_listener(w->output,&output_events,w);
    }
    if (!w->scripted && !strcmp(name, "wl_seat") && !w->input.seat)
        input_bind(&w->input, reg, id, version);
    if (!w->secondary && !w->scripted && !strcmp(name, "wl_data_device_manager") && !w->clipboard.manager)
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
    if (role) w->shell_configured=true;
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
#ifdef AURORA_APP
        wl_egl_window_resize(w->window,w->input.surface_w,w->input.surface_h,0,0);
        if (!w->scripted) resize_scene(w);
#else
        wl_egl_window_resize(w->window, width, height, 0, 0);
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
    if (!w->surface) return;
    // Aurora can maximize without ever sending wl_shell_surface.configure.
    // The output mode is unrotated; configure applies the buffer transform.
    int width=w->shell_configured || !w->mode_width ? in->surface_w : w->mode_width;
    int height=w->shell_configured || !w->mode_height ? in->surface_h : w->mode_height;
    int transform=wl_proxy_get_version((struct wl_proxy *)w->surface)>=2?w->output_transform:0;
    if (in->transform==transform && width==in->surface_w && height==in->surface_h) return;
    if (in->touching || in->pressed) input_push(in,12,0,0);
    input_reset(in);
    in->panel_y=in->panel_h=0;
    if (in->transform!=transform) {
        in->transform=transform;
        wl_surface_set_buffer_transform(w->surface,in->transform);
    }
    configure(w,NULL,0,width,height);
}
static void output_mode(void *d,struct wl_output *o,uint32_t f,int w,int h,int hz) {
    (void)o;(void)hz;
    if (!(f&WL_OUTPUT_MODE_CURRENT) || w<=0 || h<=0 || w>32768 || h>32768) return;
    Window *window=d;
    window->mode_width=w;
    window->mode_height=h;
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
    if (!w->display) w->display = wl_display_connect(NULL);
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
#ifdef AURORA_APP
    w->window=wl_egl_window_create(w->surface,w->input.surface_w,w->input.surface_h);
#else
    w->window = wl_egl_window_create(w->surface, w->width, w->height);
#endif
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
#ifdef AURORA_APP
    if (w->secondary) return;
#endif
    if (w->display) wl_display_disconnect(w->display);
}

#ifdef AURORA_APP
extern uint8_t AURORA_ENTRY(float width, float height);
static _Thread_local Window *active;
static _Thread_local Window *windows[AURORA_WINDOWS];
static _Thread_local EGLConfig window_config;
static _Thread_local uint64_t generation;
static _Thread_local unsigned opened;

void blood_ui_wait(uint64_t ms) {
    if (!windows[0]) return;
    struct wl_display *d=windows[0]->display;
    struct pollfd fds[AURORA_WINDOWS+1]={{.fd=d?wl_display_get_fd(d):-1,.events=POLLIN}};
    unsigned n=1;
    uint64_t now=input_now(),end=now+(ms>2000?2000:ms)*1000000;
    if (d && wl_display_dispatch_pending(d)<0) return;
    for (unsigned i=0;i<AURORA_WINDOWS;i++) {
        Window *w=windows[i];
        if (!w || !w->opened) continue;
        AuroraInput *in=&w->input;
        if (in->length || in->failed) return;
        if (in->repeat_at && in->repeat_at<end) end=in->repeat_at;
        if (in->coast_ns && in->coast_ns<end) end=in->coast_ns;
        fds[n++]=(struct pollfd){.fd=in->wake_fd,.events=POLLIN};
    }
    if (d && wl_display_prepare_read(d)<0) return;
    if (d && wl_display_flush(d)<0) fds[0].events|=POLLOUT;
    int ready=poll(fds,n,end>now?(int)((end-now+999999)/1000000):0);
    if (d) {
        if (ready>0 && (fds[0].revents&POLLIN)) {
            if (!wl_display_read_events(d)) wl_display_dispatch_pending(d);
        } else wl_display_cancel_read(d);
    }
}

// Each window has its own EGL surface and resources on the UI thread's context.
static bool needs_encoding(void) {
    GLint encoding=GL_LINEAR;
    glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER,GL_BACK,
        GL_FRAMEBUFFER_ATTACHMENT_COLOR_ENCODING,&encoding);
    return encoding!=GL_SRGB;
}

static bool select_window(Window *w) {
    if (active!=w && !eglMakeCurrent(eglGetCurrentDisplay(),w->target,w->target,eglGetCurrentContext()))
        return false;
    active=w;
    return true;
}

static bool live_host(uint64_t h) {
    if (!h) return false;
    for (unsigned i=0;i<AURORA_WINDOWS;i++) {
        Window *w=windows[i];
        if (w && w->opened && w->handle==h) return select_window(w);
    }
    return false;
}

static void release_graphics(Window *w) {
    if (w->fbo) glDeleteFramebuffers(1,&w->fbo);
    if (w->color) glDeleteTextures(1,&w->color);
    w->fbo=w->color=0;
    w->captured=false;
    if (w->text) aurora_text_destroy(w->text);
    w->text=NULL;
    if (w->renderer) aurora_quads_destroy(w->renderer);
}

static bool init_graphics(Window *w) {
    if (!w->renderer || !aurora_quads_init(w->renderer)) return false;
#ifdef AURORA_MATERIALS
    static const uint8_t src[]={
#include "materials.inc"
    };
    if (!aurora_reload(w->renderer,src,sizeof src)) return false;
#endif
    w->text=aurora_text_init(w->renderer);
    return w->text!=NULL;
}

static void release_secondary(Window *w) {
    if (!w) return;
    wake_close(w->handle);
    release_graphics(w);
    free(w->renderer);
    if (active==w && !select_window(windows[0])) {
        windows[0]->failed=true;
        active=NULL;
    }
    if (w->target) eglDestroySurface(eglGetCurrentDisplay(),w->target);
    close_window(w);
    free(w);
}

static Window *new_secondary(Window *root) {
    Window *w=calloc(1,sizeof *w);
    if (!w) return NULL;
    w->secondary=true;
    w->width=root->input.surface_w?root->input.surface_w:root->width;
    w->height=root->input.surface_h?root->input.surface_h:root->height;
    w->display=root->display;
    w->scripted=root->scripted;
    w->input=(AuroraInput){.owner=w,.viewport=resize_scene,.scale=2,.zoom=1};
#ifdef AURORA_NGF
    w->feedback=root->feedback;
#endif
    EGLDisplay d=eglGetCurrentDisplay();
    if (root->display) {
        if (!open_window(w)) goto fail;
        EGLint colorspace=0;
        if (eglQuerySurface(d,root->target,EGL_GL_COLORSPACE_KHR,&colorspace) && colorspace==EGL_GL_COLORSPACE_SRGB_KHR) {
            const EGLint attr[]={EGL_GL_COLORSPACE_KHR,EGL_GL_COLORSPACE_SRGB_KHR,EGL_NONE};
            w->target=eglCreateWindowSurface(d,window_config,(EGLNativeWindowType)w->window,attr);
        }
        if (!w->target) w->target=eglCreateWindowSurface(d,window_config,(EGLNativeWindowType)w->window,NULL);
    } else {
        const EGLint size[]={EGL_WIDTH,w->width,EGL_HEIGHT,w->height,EGL_NONE};
        w->target=eglCreatePbufferSurface(d,window_config,size);
    }
    if (!w->target || !select_window(w)) goto fail;
    w->encode_srgb=needs_encoding();
    w->renderer=calloc(1,sizeof *w->renderer);
    if (!init_graphics(w)) goto fail;
    resize_scene(w);
    return w;
fail:
    release_secondary(w);
    return NULL;
}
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
    if (!live_host(host)) return 0;
    return aurora_external(active->renderer,slot,p,len,width,height,stride,order);
}
uint64_t blood_ui_clear_external_texture(uint64_t host,uint64_t slot) {
    if (!live_host(host) || !slot || slot>UI_MAX_EXTERNAL) return 0;
    GLuint *texture=&active->renderer->external[slot-1];
    glDeleteTextures(1,texture);
    *texture=0;
    return 1;
}
uint64_t blood_ui_font(uint64_t host,uint64_t face,const uint8_t *spec,uint64_t size,uint64_t weight) {
    if (!live_host(host) || face>=UI_FACE_SLOTS || weight>UINT32_MAX) return 0;
    return ui_text_register_face(aurora_fonts(active->text),face,spec,size,weight);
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
        if (!w->color) glGenTextures(1,&w->color);
        glBindTexture(GL_TEXTURE_2D,w->color);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D,0,GL_SRGB8_ALPHA8,width,height,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
        glBindTexture(GL_TEXTURE_2D,0);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,w->color,0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE || glGetError()) return false;
        w->frame_width=width;
        w->frame_height=height;
    }
    return true;
}

uint64_t blood_ui_read_pixels(uint64_t host,uint8_t *dst,uint64_t len) {
    if (!live_host(host)) return 0;
    Window *w=active;
    if (!w->fbo || !w->captured) return 0;
    size_t width=w->frame_width,height=w->frame_height,bytes=width*height*4;
    if (!len) return ((uint64_t)width<<32)|height;
    if (!dst || len<bytes) return 0;
    glBindFramebuffer(GL_FRAMEBUFFER,w->fbo);
    glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,dst);
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    if (glGetError()) return 0;
    for (size_t y=0;y<(height+1)/2;y++) for (size_t x=0;x<width;x++) {
        uint8_t *a=dst+4*(y*width+x),*b=dst+4*((height-1-y)*width+x);
        uint8_t top[]={b[2],b[1],b[0],b[3]};
        uint8_t bottom[]={a[2],a[1],a[0],a[3]};
        memcpy(a,top,4);
        memcpy(b,bottom,4);
    }
    w->readback=true;
    return bytes;
}

static float linear_channel(uint8_t byte) {
    float c=byte/255.f;
    return c<=.04045f?c/12.92f:powf((c+.055f)/1.055f,2.4f);
}

// Only an offscreen render has defined pixels after eglSwapBuffers.
uint64_t blood_ui_screenshot(uint64_t h,const uint8_t *path,uint64_t len) {
    if (!path || !len || len>=4096 || memchr(path,0,len)) return 0;
    uint64_t size=blood_ui_read_pixels(h,NULL,0);
    if (!size) return 0;
    png_image image={.version=PNG_IMAGE_VERSION,.width=size>>32,.height=(uint32_t)size,
                     .format=PNG_FORMAT_BGRA};
    size_t bytes=PNG_IMAGE_SIZE(image);
    uint8_t *pixels=malloc(bytes);
    char name[4096];
    memcpy(name,path,len);
    name[len]=0;
    bool ok=pixels && blood_ui_read_pixels(h,pixels,bytes)==bytes;
    // PNG stores straight alpha. Undo premultiplication in linear space.
    if (ok) {
        for (size_t i=0;i<bytes;i+=4) {
            unsigned a=pixels[i+3];
            if (a==255) continue;
            for (int j=0;j<3;j++) {
                float c=a?fminf(1,linear_channel(pixels[i+j])*255.f/a):0;
                pixels[i+j]=lroundf(255.f*(c<=.0031308f?12.92f*c:1.055f*powf(c,1.f/2.4f)-.055f));
            }
        }
        ok=png_image_write_to_file(&image,name,0,pixels,0,NULL);
    }
    png_image_free(&image);
    free(pixels);
    return ok;
}
uint64_t blood_ui_set_ui_scale(uint64_t host,uint64_t milli) {
    if (!live_host(host) || milli<750 || milli>1600) return 0;
    Window *w=active;
    w->input.zoom=milli/1000.f;
    resize_scene(w);
    return 1;
}
float blood_ui_ui_scale(uint64_t host) { return live_host(host)?active->input.zoom:0; }
uint64_t blood_ui_image(uint64_t host,uint64_t id,const uint8_t *rgba,uint64_t len,uint64_t width,uint64_t height) {
    return live_host(host)?aurora_image_upload(active->renderer,id,rgba,len,width,height):0;
}
uint64_t blood_ui_image_release(uint64_t host,uint64_t id) {
    return live_host(host) && aurora_image_release(active->renderer,id);
}
uint64_t blood_ui_now_ns(void) { return input_now(); }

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
    if (!windows[0] || (kind & UI_WINDOW_KIND_MASK) != UI_WINDOW_STANDARD) return 0;
    if (!width || !height || width>16384 || height>16384) return 0;
    unsigned slot=0;
    while (slot<AURORA_WINDOWS && windows[slot] && windows[slot]->opened) slot++;
    if (slot==AURORA_WINDOWS) return 0;
    Window *w=slot ? new_secondary(windows[0]) : windows[0];
    if (!w || !select_window(w)) return 0;
    if (w->handle) {
        if (!init_graphics(w)) { release_graphics(w); return 0; }
        input_reset(&w->input);
        w->input.zoom=1;
        w->input.failed=false;
        w->responsive=true;
        resize_scene(w);
        for (unsigned i=0;i<32;i++) {
            free(w->input.payload[i]);
            w->input.payload[i]=NULL;
        }
        w->input.head=w->input.length=w->payload_len=0;
        w->input.repeat_at=w->input.selection_serial=0;
        w->hidden=false;
        w->captured=false;
    }
    w->handle=++generation;
    w->input.wake_fd=wake_open(w->handle);
    if (w->input.wake_fd<0) {
        if (slot) release_secondary(w);
        else release_graphics(w);
        return 0;
    }
    windows[slot]=w;
    opened++;
    active->responsive=fabsf(width-content_width(active)/active->input.scale)<1.f &&
                       fabsf(height-content_height(active)/active->input.scale)<1.f;
    active->requested_width=width;
    active->requested_height=height;
    resize_scene(active);
    active->opened=true;
    w->opacity=1.f;
    w->radius=0.f;
    active->light=(kind&UI_WINDOW_LIGHT)!=0;
    blood_ui_set_title(w->handle,title,len);
    return w->handle;
}

uint64_t blood_ui_close(uint64_t host) {
    if (!live_host(host)) return 0;
    active->opened=false;
    opened--;
    if (!opened) aurora_dialog_close();
    if (active->secondary) {
        for (unsigned i=1;i<AURORA_WINDOWS;i++) if (windows[i]==active) windows[i]=NULL;
        release_secondary(active);
    } else {
        wake_close(host);
        ime_update(&active->input,false,NULL,0,0,0);
        release_graphics(active);
        if (!active->surface) return 0;
        wl_surface_attach(active->surface,NULL,0,0);
        wl_surface_commit(active->surface);
        wl_display_flush(active->display);
    }
    return 0;
}

uint64_t blood_ui_poll(uint64_t host, uint64_t wait, HostEvent *next, uint64_t cap) {
    if (!live_host(host) || !next || !cap) return 0;
    Window *w=active;
    uint64_t deadline = input_now() + (wait > 2000 ? 2000 : wait)*1000000;
    if (w->scripted && wait>16) deadline=input_now()+16000000;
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
    // Runner blocks on the first window only. Wake it for input or work
    // belonging to any sibling, then let each poll drain its own queue.
    if (!w->scripted && (opened>1 || !wait)) {
        blood_ui_wait(wait);
        deadline=input_now();
    } else if (wait && w->hidden && opened==1) deadline=UINT64_MAX;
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
    if (!live_host(host) || !c || !count) return 0;
    Window *w=active;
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
    if (!live_host(host)) return 0;
    Window *w=active;
    if (!buf || cap<w->payload_len) return 0;
    memcpy(buf,w->payload,w->payload_len);
    return w->payload_len;
}
uint64_t blood_ui_ime_commit(uint64_t host, uint8_t *buf, uint64_t cap) {
    uint64_t n=blood_ui_ime_preedit(host,buf,cap);
    if (n) active->payload_len=0;
    return n;
}

float blood_ui_measure_text(uint64_t host,const uint8_t *s,uint64_t n,float pt,uint64_t face,
                            const uint8_t *family,uint64_t len) {
    if (!live_host(host)) return 0;
    Window *w=active;
    return ui_text_measure(aurora_fonts(w->text),w->input.scale,s,n,pt,face,family,len);
}

uint64_t blood_ui_font_metrics(uint64_t host,float pt,uint64_t face,float *out,uint64_t cap) {
    if (!live_host(host)) return 0;
    Window *w=active;
    return cap>=4 && out && ui_text_font_metrics(aurora_fonts(w->text),pt,face,out) ? 4 : 0;
}

// Optional desktop services are not advertised.
uint64_t blood_ui_gpu_fence(uint64_t h,uint64_t t) { (void)h;(void)t;return 0; }
uint64_t blood_ui_set_visible(uint64_t h,uint64_t v) {
    if (!live_host(h) || v>1) return 0;
    if (!active->extended) return v==1;
    if (v) qt_extended_surface_raise(active->extended);
    else qt_extended_surface_lower(active->extended);
    return wl_display_flush(active->display)>=0 || errno==EAGAIN;
}
uint64_t blood_ui_set_window_level(uint64_t h,uint64_t level) {
    if (level>1 || !live_host(h) || !active->extended) return 0;
    qt_extended_surface_set_window_flags(active->extended,level?2:0);
    return wl_display_flush(active->display)>=0 || errno==EAGAIN;
}
uint64_t blood_ui_aurora_primary(void) {
    return windows[0] && windows[0]->opened ? windows[0]->handle : 0;
}
uint64_t blood_ui_aurora_effects(uint64_t host,uint64_t opacity_milli,uint64_t radius_pt) {
    if (!host && windows[0]) host=windows[0]->handle;
    if (opacity_milli>1000 || radius_pt>512 || !live_host(host)) return 0;
    active->opacity=opacity_milli*.001f;
    active->radius=radius_pt;
    resize_scene(active);
    return 1;
}
uint64_t blood_ui_set_min_size(uint64_t h,float x,float y) { (void)h;(void)x;(void)y;return 0; }
uint64_t blood_ui_set_overlay_hits(uint64_t h,const ClipRect *r,uint64_t n,uint64_t b) {
    (void)h;(void)r;(void)n;(void)b;return 0;
}
uint64_t blood_ui_toggle_fullscreen(uint64_t h) { (void)h;return 0; }
uint64_t blood_ui_panel_origin(uint64_t h,float *xy,uint64_t n) { (void)h;(void)xy;(void)n;return 0; }
uint64_t blood_ui_clipboard_read(uint64_t h,uint8_t *s,uint64_t n) {
    if (!live_host(h)) return 0;
    return clipboard_read(&windows[0]->clipboard,active->display,s,n);
}
uint64_t blood_ui_clipboard_write(uint64_t h,const uint8_t *s,uint64_t n) {
    if (!live_host(h)) return 0;
    Window *w=active;
    return clipboard_write(&windows[0]->clipboard,w->input.selection_serial,s,n);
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
    else glClearColor(linear_channel(22),linear_channel(22),linear_channel(24),1);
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
    if ((w->opacity<1.f || w->radius>0) &&
        !aurora_window_mask(w->renderer,w->width,w->height,w->radius*scale,w->opacity)) return false;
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
    if (w->input.transform || w->encode_srgb) {
        glBindFramebuffer(GL_FRAMEBUFFER,0);
        if (!aurora_rotate(w->renderer,w->color,w->input.transform,
                           w->window?w->input.surface_w:w->frame_width,
                           w->window?w->input.surface_h:w->frame_height,w->encode_srgb))
            return false;
    }
    ++w->frames;
    return !w->window || eglSwapBuffers(eglGetCurrentDisplay(), eglGetCurrentSurface(EGL_DRAW));
}

uint64_t blood_ui_present_frame(uint64_t host,const QuadInst *q,uint64_t nq,const TriInst *t,uint64_t nt,
    const IconRun *icons,uint64_t ni,const TextRun *r,uint64_t nr,const uint8_t *bytes,uint64_t len,
    const StrokeInst *s,uint64_t ns,const ImageInst *images,uint64_t nm,const ClipRect *clips,uint64_t nc,
    uint64_t flags,uint64_t sidebar) {
    (void)sidebar;
    if (!live_host(host)) return 0;
    Window *w=active;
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
    if (w->offscreen) {
        if (!begin_offscreen(w,w->width,w->height)) w->failed=true;
    } else if ((w->input.transform || w->encode_srgb) && !begin_offscreen(w,width,height)) w->failed=true;
    if (!w->failed && !draw_frame(w,q,nq,r,nr,bytes,len,clips,nc,t,nt,s,ns,icons,ni,images,nm)) w->failed=true;
    w->captured=w->offscreen && !w->failed;
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    w->width=width;
    w->height=height;
    w->offscreen=false;
    return (input_now()-start)/1000;
}

static bool rotation_test(AuroraQuads *q) {
    // Six distinct pixels, indexed from the bottom left of the scene.
    // Verify both dimensions, direction and every edge on the native target.
    const uint8_t expected[4][6]={{0,1,2,3,4,5},{4,2,0,5,3,1},{5,4,3,2,1,0},{1,3,5,0,2,4}};
    uint8_t src[6][4],dst[6][4];
    for (int i=0;i<6;i++) for (int c=0;c<4;c++)
        src[i][c]=c==3 || (i+1)&(1<<c) ? 255:0;
    GLuint tex;
    glGenTextures(1,&tex);
    bool ok=true;
    for (int t=0;t<4 && ok;t++) {
        glBindTexture(GL_TEXTURE_2D,tex);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,t&1?2:3,t&1?3:2,0,GL_RGBA,GL_UNSIGNED_BYTE,src);
        ok=aurora_rotate(q,tex,t,3,2,needs_encoding());
        glReadPixels(0,0,3,2,GL_RGBA,GL_UNSIGNED_BYTE,dst);
        for (int i=0;i<6;i++) if (memcmp(dst[i],src[expected[t][i]],4)) ok=false;
    }
    glDeleteTextures(1,&tex);
    return ok && !glGetError();
}

static bool color_test(Window *w) {
    const uint8_t expected[][3]={{22,22,24},{37,73,103},{128,128,128},{188,188,188}};
    QuadInst white={.rect={0,0,8,8}};
    const uint16_t half[]={0x3800,0x3800,0x3800,0x3800};
    memcpy(&white.fill,half,sizeof half);
    printf("EGL attachment: %s\n",w->encode_srgb?"linear (shader encoding)":"sRGB");
    for (int t=0;t<4;t++) {
        printf("turn %d:",t);
        for (int i=0;i<4;i++) {
            bool stage=t || w->encode_srgb;
            if (stage && !begin_offscreen(w,8,8)) return false;
            glViewport(0,0,8,8);
            const uint8_t *rgb=expected[i];
            if (i==3) glClearColor(0,0,0,1);
            else glClearColor(linear_channel(rgb[0]),linear_channel(rgb[1]),linear_channel(rgb[2]),1);
            glClear(GL_COLOR_BUFFER_BIT);
            if (i==3 && !aurora_quads_draw(w->renderer,&white,1,NULL,0,8,8,1)) return false;
            if (stage) {
                glBindFramebuffer(GL_FRAMEBUFFER,0);
                if (!aurora_rotate(w->renderer,w->color,t,8,8,w->encode_srgb)) return false;
            }
            uint8_t px[4];
            glReadPixels(4,4,1,1,GL_RGBA,GL_UNSIGNED_BYTE,px);
            printf(" #%02x%02x%02x",px[0],px[1],px[2]);
            for (int c=0;c<3;c++) if (abs(px[c]-rgb[c])>1) return false;
        }
        puts("");
    }
    return !glGetError();
}

static bool windows_test(void) {
    uint64_t a=blood_ui_open(360,800,(const uint8_t *)"First",5,0);
    if (!a) return false;
    Window *root=active;
    if (!color_test(root)) return false;
    if (!rotation_test(root->renderer)) return false;
    puts("PASS native pixel mapping: 0/90/180/270");
    glClearColor(0,0,1,1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (!eglSwapBuffers(eglGetCurrentDisplay(),root->target)) return false;
    uint64_t b=blood_ui_open(360,800,(const uint8_t *)"Second",6,UI_WINDOW_LIGHT);
    if (!b || b==a || active->target==root->target) return false;
    glClearColor(0,1,0,1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (!eglSwapBuffers(eglGetCurrentDisplay(),active->target)) return false;
    if (!live_host(a) || eglGetCurrentSurface(EGL_DRAW)!=root->target) return false;
    if (!blood_ui_post_event(b,102,0,0,0)) return false;
    HostEvent ev;
    if (!blood_ui_poll(a,1000,&ev,1) || !wake_next(windows[1]->input.wake_fd,&ev) || ev.kind!=102) return false;
    blood_ui_close(a);
    if (blood_ui_post_event(a,100,0,0,0) || !blood_ui_post_event(b,101,0,0,0)) return false;
    blood_ui_wait(500);
    if (!live_host(b) || !wake_next(active->input.wake_fd,&ev) || ev.kind!=101) return false;
    if (!blood_ui_aurora_effects(b,750,28) || blood_ui_aurora_effects(b,1001,28)) return false;
    blood_ui_present_frame(b,NULL,0,NULL,0,NULL,0,NULL,0,NULL,0,NULL,0,NULL,0,NULL,0,UI_PRESENT_OFFSCREEN,0);
    uint8_t corner[4],center[4];
    glBindFramebuffer(GL_FRAMEBUFFER,active->fbo);
    glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,corner);
    glReadPixels(active->frame_width/2,active->frame_height/2,1,1,GL_RGBA,GL_UNSIGNED_BYTE,center);
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    if (corner[3] || center[3]<190 || center[3]>192 || abs(center[0]-225)>1) return false;
    if (active->extended && (!blood_ui_set_window_level(b,0) || !blood_ui_set_visible(b,1))) return false;
    uint8_t path[]="/tmp/blood-window-XXXXXX";
    int fd=mkstemp((char *)path);
    if (fd<0) return false;
    close(fd);
    png_image img={.version=PNG_IMAGE_VERSION};
    bool ok=blood_ui_screenshot(b,path,sizeof path-1) &&
            png_image_begin_read_from_file(&img,(char *)path) &&
            img.width==(unsigned)active->frame_width && img.height==(unsigned)active->frame_height;
    unlink((char *)path);
    png_image_free(&img);
    if (!ok) return false;
    uint64_t c=blood_ui_open(360,800,(const uint8_t *)"Third",5,0);
    blood_ui_close(b);
    if (!c || c==a || live_host(a) || live_host(b) || !live_host(c)) return false;
    blood_ui_close(c);
    return !opened && !glGetError();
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

static bool benchmark(AuroraQuads *q,int width,int height,int batches) {
    QuadInst tiles[256]={0};
    const uint16_t white[]={0x3c00,0x3c00,0x3c00,0x3c00};
    float dx=width/16.f,dy=height/16.f;
    for (int i=0;i<256;i++) {
        tiles[i].rect=(blood_f32x4){(i%16)*dx,(i/16)*dy,dx-1,dy-1};
        memcpy(&tiles[i].fill,white,sizeof white);
    }
    glViewport(0,0,width,height);
    for (int round=0;round<4;round++) {
        struct timespec begin,end;
        glClear(GL_COLOR_BUFFER_BIT);
        glFinish();
        clock_gettime(CLOCK_MONOTONIC,&begin);
        for (int i=0;i<batches;i++)
            if (!aurora_quads_draw(q,tiles,256,NULL,0,width,height,1)) return false;
        glFinish();
        clock_gettime(CLOCK_MONOTONIC,&end);
        if (glGetError()) return false;
        if (round) printf("%dx%d, 256 plain quads: %.2f us/batch\n",width,height,
            ((end.tv_sec-begin.tv_sec)*1e6+(end.tv_nsec-begin.tv_nsec)/1e3)/batches);
    }
    return true;
}

int main(int argc, char **argv) {
#ifdef AURORA_APP
    bool multi=argc==2 && (!strcmp(argv[1],"--windows") || !strcmp(argv[1],"--wayland-windows"));
    bool bench=argc==2 && !strcmp(argv[1],"--wayland-bench");
    bool live = bench || argc == 1 || (argc == 2 && (!strcmp(argv[1], "--wayland-test") || !strcmp(argv[1],"--wayland-windows")));
    if (!live && !multi && (argc != 2 || strcmp(argv[1], "--test"))) return 2;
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
#ifdef AURORA_APP
    if (multi) w.scripted=false;
#endif
    if (live) CHECK(open_window(&w));
    d = eglGetDisplay(live ? (EGLNativeDisplayType)w.display : EGL_DEFAULT_DISPLAY);
    CHECK(eglInitialize(d, NULL, NULL));
    CHECK(eglBindAPI(EGL_OPENGL_ES_API));
    CHECK(eglChooseConfig(d, attrs, &cfg, 1, &n) && n == 1);
    ctx = eglCreateContext(d, cfg, EGL_NO_CONTEXT, version);
    CHECK(ctx != EGL_NO_CONTEXT);
#ifdef AURORA_APP
    // Blood supplies linear premultiplied color. Request hardware sRGB
    // encoding after blending. Check the actual attachment after make-current.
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
#ifdef AURORA_APP
    w.encode_srgb=needs_encoding();
#endif
    printf("%s / %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));
    CHECK(aurora_quads_init(&q));
    if (bench) {
#ifdef AURORA_APP
        EGLint ew=0,eh=0;
        CHECK(eglQuerySurface(d,surface,EGL_WIDTH,&ew) && eglQuerySurface(d,surface,EGL_HEIGHT,&eh));
        printf("Mode %dx%d, transform %d, EGL buffer %dx%d, scene %dx%d\n",
               w.mode_width,w.mode_height,w.input.transform,ew,eh,w.width,w.height);
        CHECK(ew==w.input.surface_w && eh==w.input.surface_h);
#endif
        CHECK(benchmark(&q,128,128,500));
#ifdef AURORA_APP
        CHECK(benchmark(&q,w.input.surface_w,w.input.surface_h,32));
        status=0;
        goto done;
#endif
    }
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
    w.target=surface;
    window_config=cfg;
    windows[0]=active=&w;
#ifdef AURORA_NGF
    if (live) w.feedback=feedback_open();
    if (live && w.scripted && w.feedback)
        printf("NGF accepted: %d\n",feedback_play(w.feedback,UI_HAPTIC_LEVEL_CHANGE));
#endif
    uint8_t exit_code=multi ? !windows_test() : AURORA_ENTRY(content_width(&w)/w.input.scale,content_height(&w)/w.input.scale);
    aurora_dialog_close();
    for (unsigned i=1;i<AURORA_WINDOWS;i++) if (windows[i]) release_secondary(windows[i]);
    wake_close(w.handle);
    windows[0]=active=NULL;
    if (exit_code) fprintf(stderr,"Blood exit code: %u\n",exit_code);
    CHECK(!exit_code && !w.failed);
    if (multi) puts("PASS independent surfaces, wake, PNG and stale handles");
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
    if (w.color) glDeleteTextures(1,&w.color);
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
