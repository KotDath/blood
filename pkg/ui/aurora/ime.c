#include "input.h"
#include "text-input-v2.h"
#include "../ui_ime.h"
#include <stdlib.h>
#include <string.h>

typedef struct zwp_text_input_v2 TextInput;

static void sync_panel(AuroraInput *in, bool full) {
    if (!in->ime || !in->entered) return;
    if (!in->focused) {
        input_panel(in,0,0);
        if (in->enabled) {
            zwp_text_input_v2_set_surrounding_text(in->ime, "", 0, 0);
            zwp_text_input_v2_update_state(in->ime, in->serial, ZWP_TEXT_INPUT_V2_UPDATE_STATE_CHANGE);
            zwp_text_input_v2_hide_input_panel(in->ime);
            zwp_text_input_v2_disable(in->ime, in->surface);
            in->enabled = in->composing = false;
        }
        return;
    }
    bool start = !in->enabled;
    if (start) {
        zwp_text_input_v2_enable(in->ime, in->surface);
        in->enabled = true;
    }
    if (start || full) zwp_text_input_v2_set_content_type(in->ime, 0, 0);
    zwp_text_input_v2_set_surrounding_text(in->ime, in->surrounding, in->caret, in->anchor);
    zwp_text_input_v2_update_state(in->ime, in->serial,
        start || full ? ZWP_TEXT_INPUT_V2_UPDATE_STATE_FULL : ZWP_TEXT_INPUT_V2_UPDATE_STATE_CHANGE);
    if (start) zwp_text_input_v2_show_input_panel(in->ime);
}

void ime_update(AuroraInput *in, bool focused, const uint8_t *value, size_t length,
                size_t caret, size_t anchor) {
    if (!focused || length > 3900 || caret > length || anchor > length ||
        (length && (!value || memchr(value,0,length) || ui_utf8_clamp(value,length,length)!=length ||
        (caret<length && (value[caret]&0xc0)==0x80) || (anchor<length && (value[anchor]&0xc0)==0x80))))
        length = caret = anchor = 0;
    if (in->focused == focused && in->caret == caret && in->anchor == anchor &&
        strlen(in->surrounding) == length && (!length || !memcmp(in->surrounding, value, length))) return;
    if (length < strlen(in->surrounding)) memset(in->surrounding,0,sizeof in->surrounding);
    if (length) memcpy(in->surrounding, value, length);
    in->surrounding[length] = 0;
    in->caret = caret;
    in->anchor = anchor;
    in->focused = focused;
    sync_panel(in, false);
}

static void enter(void *data, TextInput *ti, uint32_t serial, struct wl_surface *surface) {
    (void)ti;
    AuroraInput *in = data;
    if (surface != in->surface) return;
    in->serial = serial;
    in->entered = true;
    sync_panel(in, true);
}
static void leave(void *data, TextInput *ti, uint32_t serial, struct wl_surface *surface) {
    (void)ti; (void)serial; (void)surface;
    AuroraInput *in = data;
    in->entered = in->enabled = in->composing = false;
    input_panel(in,0,0);
    ime_update(in,false,NULL,0,0,0);
    input_push(in, 12, 0, 0);
}
static void changed(void *data, TextInput *ti, uint32_t serial, uint32_t flags) {
    (void)ti; (void)flags;
    AuroraInput *in = data;
    in->serial = serial;
    sync_panel(in, true);
}
static void send_text(AuroraInput *in, const char *s, bool marked) {
    if (!in->enabled || !s || in->failed) return;
    size_t n = strlen(s);
    if (n > 4096) return;
    unsigned slot = (in->head + in->length) % 32;
    size_t pos=n;
    if (marked && in->have_cursor && in->preedit_cursor>=0 && (size_t)in->preedit_cursor<n)
        pos=ui_utf8_clamp((const uint8_t *)s,n,in->preedit_cursor);
    in->have_cursor=false;
    input_push(in, marked ? 15 : 16, marked ? pos : n, marked ? pos : ui_utf8_first_scalar((const uint8_t *)s,n));
    if (in->failed) return;
    in->payload[slot] = strdup(s);
    if (!in->payload[slot]) in->failed = true;
    in->queue[slot].mods = marked ? n : in->composing;
    in->composing = marked && n;
}
static void preedit(void *data, TextInput *ti, const char *s, const char *fallback) {
    (void)ti; (void)fallback;
    send_text(data, s, true);
}
static void commit(void *data, TextInput *ti, const char *s) {
    (void)ti;
    send_text(data, s, false);
}
static void key(void *data, TextInput *ti, uint32_t time, uint32_t code, uint32_t state, uint32_t mods) {
    (void)ti; (void)time; (void)mods;
    AuroraInput *in = data;
    if (!state || !in->enabled) return;
    switch (code) {
    case 0xff08: input_push(in, 7, 127, 0); break;
    case 0xffff: input_push(in, 7, 63272, 0); break;
    case 0xff51: input_push(in, 7, 63234, 0); break;
    case 0xff53: input_push(in, 7, 63235, 0); break;
    case 0xff0d: case 0xff8d: input_push(in, 7, 13, 0); break;
    }
}
extern int32_t blood_aurora_delete_count(const uint8_t *,size_t,uint64_t,uint64_t);

static void erase(void *data, TextInput *ti, uint32_t before, uint32_t after) {
    (void)ti;
    AuroraInput *in = data;
    if (!in->enabled) return;
    size_t pos = in->caret;
    size_t end = strlen(in->surrounding);
    if (before > pos || after > end - pos || in->anchor!=pos) return;
    const uint8_t *bytes=(const uint8_t *)in->surrounding;
    int32_t left=blood_aurora_delete_count(bytes,end,pos-before,pos);
    int32_t right=blood_aurora_delete_count(bytes,end,pos,pos+after);
    // Reserve room for the commit that normally follows a replacement.
    if (left<0 || right<0 || in->length+left+right>=sizeof in->queue/sizeof in->queue[0]) return;
    for (int32_t i=0;i<left;i++) input_push(in,7,127,0);
    for (int32_t i=0;i<right;i++) input_push(in,7,63272,0);
}
// Optional v2 notifications that have no equivalent in the single-line demo.
static void panel(void *d, TextInput *t, uint32_t s, int32_t x, int32_t y, int32_t w, int32_t h) {
    (void)t;
    AuroraInput *in=d;
    if (!s || !in->enabled || w<=0 || h<=0) { input_panel(in,0,0); return; }
    switch (in->transform) {
        case 1: input_panel(in,x,w); break;
        case 2: input_panel(in,in->surface_h-y-h,h); break;
        case 3: input_panel(in,in->surface_w-x-w,w); break;
        default: input_panel(in,y,h);
    }
}
static void style(void *d, TextInput *t, uint32_t i, uint32_t n, uint32_t s) {
    (void)d; (void)t; (void)i; (void)n; (void)s;
}
static void cursor(void *d, TextInput *t, int32_t i) {
    (void)t;
    AuroraInput *in=d;
    in->preedit_cursor=i;
    in->have_cursor=true;
}
static void range(void *d, TextInput *t, int32_t a, int32_t b) { (void)d; (void)t; (void)a; (void)b; }
static void map(void *d, TextInput *t, struct wl_array *a) { (void)d; (void)t; (void)a; }
static void language(void *d, TextInput *t, const char *s) { (void)d; (void)t; (void)s; }
static void direction(void *d, TextInput *t, uint32_t n) { (void)d; (void)t; (void)n; }

void ime_open(AuroraInput *in) {
    static const struct zwp_text_input_v2_listener listener = {
        .enter = enter, .leave = leave, .input_panel_state = panel,
        .preedit_string = preedit, .preedit_styling = style, .preedit_cursor = cursor,
        .commit_string = commit, .cursor_position = range, .delete_surrounding_text = erase,
        .modifiers_map = map, .keysym = key, .language = language, .text_direction = direction,
        .configure_surrounding_text = range, .input_method_changed = changed
    };
    if (!in->manager || !in->seat) return;
    in->ime = zwp_text_input_manager_v2_get_text_input(in->manager, in->seat);
    if (!in->ime || zwp_text_input_v2_add_listener(in->ime, &listener, in)) in->failed = true;
}
void ime_close(AuroraInput *in) {
    if (in->ime) zwp_text_input_v2_destroy(in->ime);
    if (in->manager) zwp_text_input_manager_v2_destroy(in->manager);
}
