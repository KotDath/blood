#pragma once
#include <wayland-client.h>
#include "../mac/ui_types.h"

typedef struct {
    struct wl_surface *surface;
    struct wl_seat *seat;
    struct wl_touch *touch;
    struct wl_pointer *pointer;
    HostEvent queue[32];
    unsigned head, length;
    bool failed, touching, pressed, inside;
    int32_t finger, tx, ty, px, py;
} AuroraInput;

void input_bind(AuroraInput *in, struct wl_registry *reg, uint32_t id);
void input_close(AuroraInput *in);
void input_push(AuroraInput *in, uint32_t kind, int32_t x, int32_t y);
int input_next(AuroraInput *in, struct wl_display *display, HostEvent *ev);
