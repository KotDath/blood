#pragma once
#include <wayland-client.h>
#include "../mac/ui_types.h"

typedef struct {
    float scale;
    int wake_fd;
    struct wl_surface *surface;
    struct wl_seat *seat;
    struct wl_touch *touch;
    struct wl_pointer *pointer;
    struct wl_keyboard *keyboard;
    struct xkb_state *keys;
    uint32_t selection_serial, mods;
    uint32_t repeat_code;
    uint64_t repeat_at, repeat_delay, repeat_interval;
    bool keyboard_focus;
    HostEvent queue[32];
    char *payload[32];
    struct zwp_text_input_manager_v2 *manager;
    struct zwp_text_input_v2 *ime;
    uint32_t serial;
    bool entered, focused, enabled, composing;
    int32_t preedit_cursor;
    bool have_cursor;
    char surrounding[4097];
    size_t caret, anchor;
    unsigned head, length;
    bool failed, touching, pressed, inside;
    int32_t finger, tx, ty, px, py;
    int32_t start_x, start_y, last_y;
    bool pending_tap, scrolling;
    uint64_t motion_ns, coast_ns;
    float velocity, zoom, pinch_distance, pinch_zoom;
    bool pinching, paired;
    int32_t second, panel_y, panel_h;
    int transform, surface_w, surface_h;
    int left,top,right,bottom;
    float x1, y1, x2, y2;
    void (*viewport)(void *);
    void *owner;
} AuroraInput;

void input_reset(AuroraInput *in);
void input_insets(AuroraInput *in,const int edges[4],int width,int height);
void input_panel(AuroraInput *in, int y, int h);
void input_bind(AuroraInput *in, struct wl_registry *reg, uint32_t id, uint32_t version);
void keyboard_repeat(AuroraInput *in, uint64_t now);
void keyboard_bind(AuroraInput *in, struct wl_seat *seat, bool available);
void input_close(AuroraInput *in);
void input_push(AuroraInput *in, uint32_t kind, int32_t x, int32_t y);
uint64_t input_now(void);
int input_next(AuroraInput *in, struct wl_display *display, HostEvent *ev, uint8_t *bytes, size_t cap, uint64_t deadline);
void ime_open(AuroraInput *in);
void ime_close(AuroraInput *in);
void ime_update(AuroraInput *in, bool focused, const uint8_t *value, size_t length, size_t caret, size_t anchor);
