#include "input.h"
#include "../ui_host_abi.h"
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon.h>

static void keymap(void *data, struct wl_keyboard *keyboard, uint32_t format, int fd, uint32_t size) {
    (void)keyboard;
    AuroraInput *in = data;
    struct stat st;
    in->repeat_at = 0;
    xkb_state_unref(in->keys);
    in->keys = NULL;
    if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 || !size || size > 16 * 1024 * 1024 ||
        fstat(fd, &st) || st.st_size < size) {
        close(fd);
        return;
    }
    const char *map = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (map == MAP_FAILED) return;
    // The compositor sends a complete keymap. Aurora's application sandbox
    // need not expose an X11 configuration tree or user include directories.
    struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_DEFAULT_INCLUDES |
                                               XKB_CONTEXT_NO_ENVIRONMENT_NAMES);
    if (ctx && !map[size-1]) {
        struct xkb_keymap *layout = xkb_keymap_new_from_string(ctx, map, XKB_KEYMAP_FORMAT_TEXT_V1,
                                                             XKB_KEYMAP_COMPILE_NO_FLAGS);
        if (layout) in->keys = xkb_state_new(layout);
        xkb_keymap_unref(layout);
    }
    xkb_context_unref(ctx);
    munmap((void *)map, size);
}

static void enter(void *data, struct wl_keyboard *keyboard, uint32_t serial,
                  struct wl_surface *surface, struct wl_array *held) {
    (void)keyboard; (void)held;
    AuroraInput *in = data;
    in->keyboard_focus = surface == in->surface;
    if (in->keyboard_focus) {
        in->selection_serial = serial;
        input_push(in, UI_EV_FOCUS, 0, 0);
    }
}

static void leave(void *data, struct wl_keyboard *keyboard, uint32_t serial, struct wl_surface *surface) {
    (void)keyboard; (void)serial; (void)surface;
    AuroraInput *in = data;
    if (in->keyboard_focus) input_push(in, UI_EV_BLUR, 0, 0);
    in->keyboard_focus = false;
    in->repeat_at = 0;
    in->mods = in->selection_serial = 0;
}

static void push(AuroraInput *in, uint32_t kind, int32_t key, int32_t scalar) {
    input_push(in, kind, key, scalar);
    if (!in->failed) {
        size_t cap = sizeof in->queue / sizeof in->queue[0];
        in->queue[(in->head + in->length - 1) % cap].mods = in->mods;
    }
}

static void modifiers(void *data, struct wl_keyboard *keyboard, uint32_t serial,
                      uint32_t depressed, uint32_t latched, uint32_t locked, uint32_t group) {
    (void)keyboard; (void)serial;
    AuroraInput *in = data;
    if (!in->keys) return;
    xkb_state_update_mask(in->keys, depressed, latched, locked, 0, 0, group);
    static const char *names[] = {XKB_MOD_NAME_CTRL, XKB_MOD_NAME_SHIFT, XKB_MOD_NAME_ALT, XKB_MOD_NAME_LOGO};
    uint32_t mods = 0;
    for (unsigned i=0; i<4; i++)
        if (xkb_state_mod_name_is_active(in->keys, names[i], XKB_STATE_MODS_EFFECTIVE)>0) mods |= 1u << i;
    if (in->mods == mods) return;
    in->mods = mods;
    if (in->keyboard_focus) push(in, UI_EV_MODS, 0, 0);
}

static int32_t named(xkb_keysym_t sym) {
    if (sym >= XKB_KEY_F1 && sym <= XKB_KEY_F12) return UI_KEY_F1 + sym - XKB_KEY_F1;
    switch (sym) {
    case XKB_KEY_Tab: case XKB_KEY_ISO_Left_Tab: return UI_KEY_TAB;
    case XKB_KEY_Return: case XKB_KEY_KP_Enter: return UI_KEY_ENTER;
    case XKB_KEY_Escape: return UI_KEY_ESCAPE;
    case XKB_KEY_BackSpace: return UI_KEY_BACKSPACE;
    case XKB_KEY_Delete: return UI_KEY_DELETE;
    case XKB_KEY_Up: return UI_KEY_UP;
    case XKB_KEY_Down: return UI_KEY_DOWN;
    case XKB_KEY_Left: return UI_KEY_LEFT;
    case XKB_KEY_Right: return UI_KEY_RIGHT;
    case XKB_KEY_Home: return UI_KEY_HOME;
    case XKB_KEY_End: return UI_KEY_END;
    case XKB_KEY_Page_Up: return UI_KEY_PAGE_UP;
    case XKB_KEY_Page_Down: return UI_KEY_PAGE_DOWN;
    default: return 0;
    }
}

static void emit_key(AuroraInput *in, uint32_t code, uint32_t state) {
    xkb_keysym_t sym = xkb_state_key_get_one_sym(in->keys, code+8);
    int32_t value = named(sym);
    bool chord = (in->mods & (UI_MOD_CMD | UI_MOD_CTRL)) != 0;
    if (!value && chord) value = xkb_keysym_to_utf32(xkb_keysym_to_lower(sym));
    if (value) push(in, state ? 7 : UI_EV_KEY_UP, value, 0);
    else if (!chord && state) {
        uint32_t c = xkb_state_key_get_utf32(in->keys, code+8);
        if (c >= 32 && c != 127) push(in, 8, 0, c);
    }
}

static void repeat_info(void *data, struct wl_keyboard *keyboard, int32_t rate, int32_t delay) {
    (void)keyboard;
    AuroraInput *in = data;
    in->repeat_at = 0;
    in->repeat_interval = rate > 0 ? 1000000000u / (rate > 200 ? 200 : rate) : 0;
    in->repeat_delay = delay > 0 ? (uint64_t)delay * 1000000 : 0;
}

static void key(void *data, struct wl_keyboard *keyboard, uint32_t serial, uint32_t time,
                uint32_t code, uint32_t state) {
    (void)keyboard; (void)time;
    AuroraInput *in = data;
    if (!in->keyboard_focus || !in->keys || code > UINT32_MAX-8) return;
    in->selection_serial = serial;
    if (!state && code == in->repeat_code) in->repeat_at = 0;
    if (state && in->repeat_interval && xkb_keymap_key_repeats(xkb_state_get_keymap(in->keys),code+8)) {
        in->repeat_code = code;
        in->repeat_at = input_now() + in->repeat_delay;
    }
    emit_key(in,code,state);
}

void keyboard_repeat(AuroraInput *in, uint64_t now) {
    in->repeat_at = now + in->repeat_interval;
    in->mods |= UI_MOD_REPEAT;
    emit_key(in,in->repeat_code,1);
    in->mods &= ~UI_MOD_REPEAT;
}

void keyboard_bind(AuroraInput *in, struct wl_seat *seat, bool available) {
    static const struct wl_keyboard_listener listener = {
        .keymap=keymap, .enter=enter, .leave=leave, .key=key, .modifiers=modifiers,
        .repeat_info=repeat_info
    };
    if (available && !in->keyboard) {
        in->keyboard = wl_seat_get_keyboard(seat);
        if (!in->keyboard || wl_keyboard_add_listener(in->keyboard, &listener, in)) in->failed=true;
    } else if (!available && in->keyboard) {
        leave(in, in->keyboard, 0, in->surface);
        wl_keyboard_destroy(in->keyboard);
        in->keyboard = NULL;
        xkb_state_unref(in->keys);
        in->keys = NULL;
    }
}
