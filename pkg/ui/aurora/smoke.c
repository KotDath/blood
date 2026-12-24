// Exercise the same renderer on a Mesa pbuffer or an Aurora Wayland surface.
#include "gles.h"
#include <EGL/egl.h>
#include <wayland-client.h>
#include <wayland-egl.h>
#include <stdio.h>
#include <string.h>
#ifdef AURORA_COUNTER
#include "input.h"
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
#ifdef AURORA_COUNTER
    AuroraInput input;
    AuroraQuads *renderer;
    bool scripted;
    int step;
#endif
} Window;

static void global(void *data, struct wl_registry *reg, uint32_t id,
                   const char *name, uint32_t version) {
    (void)version;
    Window *w = data;
    if (!strcmp(name, "wl_compositor") && !w->compositor)
        w->compositor = wl_registry_bind(reg, id, &wl_compositor_interface, 1);
    if (!strcmp(name, "wl_shell") && !w->shell)
        w->shell = wl_registry_bind(reg, id, &wl_shell_interface, 1);
#ifdef AURORA_COUNTER
    if (!w->scripted && !strcmp(name, "wl_seat") && !w->input.seat)
        input_bind(&w->input, reg, id);
#endif
}

static void removed(void *data, struct wl_registry *reg, uint32_t id) {
    (void)data; (void)reg; (void)id;
}

static void ping(void *data, struct wl_shell_surface *role, uint32_t serial) {
    (void)data;
    wl_shell_surface_pong(role, serial);
}

static void configure(void *data, struct wl_shell_surface *role, uint32_t edges,
                      int32_t width, int32_t height) {
    (void)role; (void)edges;
    Window *w = data;
    if (width <= 0 || height <= 0) return;
    w->width = width;
    w->height = height;
    if (w->window) {
        wl_egl_window_resize(w->window, width, height, 0, 0);
#ifdef AURORA_COUNTER
        if (!w->scripted) input_push(&w->input, 2, width * 8, height * 8);
#endif
    }
}

static void popup_done(void *data, struct wl_shell_surface *role) {
    (void)data; (void)role;
}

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
#ifdef AURORA_COUNTER
    w->input.surface = w->surface;
#endif
    w->role = wl_shell_get_shell_surface(w->shell, w->surface);
    if (!w->role || wl_shell_surface_add_listener(w->role, &events, w) < 0) return false;
    wl_shell_surface_set_title(w->role, "Blood GLES smoke");
    wl_shell_surface_set_maximized(w->role, NULL);
    if (wl_display_roundtrip(w->display) < 0) return false;
    w->window = wl_egl_window_create(w->surface, w->width, w->height);
    return w->window != NULL;
}

static void close_window(Window *w) {
#ifdef AURORA_COUNTER
    input_close(&w->input);
#endif
    if (w->window) wl_egl_window_destroy(w->window);
    if (w->role) wl_shell_surface_destroy(w->role);
    if (w->surface) wl_surface_destroy(w->surface);
    if (w->shell) wl_shell_destroy(w->shell);
    if (w->compositor) wl_compositor_destroy(w->compositor);
    if (w->registry) wl_registry_destroy(w->registry);
    if (w->display) wl_display_disconnect(w->display);
}

#ifdef AURORA_COUNTER
extern int32_t blood_aurora_counter(uint64_t host, float width, float height);

// Synchronous callback: the borrowed frame expires when we return to Blood.
int32_t blood_aurora_present(uint64_t host, const QuadInst *items, size_t count, HostEvent *next) {
    Window *w = (Window *)(uintptr_t)host;
    glViewport(0, 0, w->width, w->height);
    glClearColor(0.01f, 0.02f, 0.035f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (!aurora_quads_draw(w->renderer, items, count, w->width / 2.f, w->height / 2.f, 2)) {
        fprintf(stderr, "failed to draw %zu Blood quads\n", count);
        return -1;
    }
    if (w->scripted) {
        // The top segment is lit for zero, dark for one. The right stays lit.
        GLubyte top[4], right[4];
        glReadPixels(w->width / 2, w->height - 89, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, top);
        glReadPixels(w->width / 2 + 60, w->height - 145, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, right);
        printf("frame %d: %zu quads, green(top/right) = %u/%u\n", w->step, count, top[1], right[1]);
        if (glGetError() || count != 10 || right[1] < 180 ||
            (w->step == 2 ? top[1] > 40 : top[1] < 180)) return -1;
    }
    if (w->window && !eglSwapBuffers(eglGetCurrentDisplay(), eglGetCurrentSurface(EGL_DRAW))) return -1;
    if (w->scripted) {
        if (w->step == 2) return 1;
        input_push(&w->input, w->step++ ? 5 : 4, w->width * 4, 240 * 16);
    }
    return input_next(&w->input, w->display, next);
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

static bool frame(const AuroraQuads *q, int width, int height) {
    // IEEE binary16 bit patterns also work on GCC targets without _Float16.
    const uint16_t one = 0x3c00, half = 0x3800, eight = 0x4800;
    const uint16_t red[] = {one, 0, 0, one}, green[] = {0, half, 0, half};
    const uint16_t corners[] = {eight, 0, 0, 0};
    QuadInst items[] = {
        {.rect = {4, 4, 48, 36}},
        {.rect = {16, 8, 24, 24}, .clip = {20, 8, 16, 24}},
        {.rect = {0, 0, 64, 64}, .clip = {1, 1, 0, 64}},
    };
    memcpy(&items[0].radii, corners, sizeof corners);
    memcpy(&items[0].fill, red, sizeof red);
    memcpy(&items[1].fill, green, sizeof green);
    memcpy(&items[2].fill, red, sizeof red);
    glViewport(0, 0, width, height);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    QuadInst unsupported = {.kind = 1};
    return aurora_quads_draw(q, NULL, 0, width, height, 1) &&
           !aurora_quads_draw(q, &unsupported, 1, width, height, 1) &&
           aurora_quads_draw(q, items, 3, width / 2.f, height / 2.f, 2) &&
           pixel(9, 9, height, 0, 0) && pixel(101, 9, height, 255, 0) &&
           pixel(36, 32, height, 255, 0) && pixel(48, 32, height, 128, 128) &&
           pixel(48, 90, height, 0, 0);
}
#endif

int main(int argc, char **argv) {
#ifdef AURORA_COUNTER
    bool live = argc == 1 || (argc == 2 && !strcmp(argv[1], "--wayland-test"));
    if (!live && (argc != 2 || strcmp(argv[1], "--test"))) return 2;
    Window w = {.width = 720, .height = 1600, .scripted = argc == 2};
#else
    bool live = argc == 2 && !strcmp(argv[1], "--wayland");
    if (argc != 1 && !live) return 2;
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
    surface = live ? eglCreateWindowSurface(d, cfg, (EGLNativeWindowType)w.window, NULL)
                   : eglCreatePbufferSurface(d, cfg, size);
    CHECK(surface != EGL_NO_SURFACE);
    CHECK(eglMakeCurrent(d, surface, surface, ctx));
    printf("%s / %s\n", glGetString(GL_VERSION), glGetString(GL_RENDERER));
    CHECK(aurora_quads_init(&q));
#ifdef AURORA_COUNTER
    w.renderer = &q;
    CHECK(blood_aurora_counter((uintptr_t)&w, w.width / 2.f, w.height / 2.f) == 1);
    if (w.scripted) puts("PASS Blood counter: 0 -> 1");
#else
    for (int i = 0; i < (live ? 3 : 1); ++i) {
        CHECK(frame(&q, w.width, w.height));
        if (live) {
            CHECK(eglSwapBuffers(d, surface));
            CHECK(wl_display_roundtrip(w.display) >= 0);
        }
    }
    printf("PASS %dx%d: scale, corners, clipping, blending\n", w.width, w.height);
#endif
    status = 0;
done:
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
