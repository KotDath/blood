// Optional WindowHost operations unavailable on the single maximized surface.
// Keep them linkable so applications can use their normal capability fallbacks.
#include "../ui_host_abi.h"

uint64_t blood_ui_set_window_level(uint64_t h,uint64_t level) { (void)h;(void)level;return 0; }
uint64_t blood_ui_set_cursor(uint64_t h,uint32_t kind) { (void)h;(void)kind;return 0; }
void blood_ui_wait(uint64_t ms) { (void)ms; }
uint64_t blood_ui_screenshot(uint64_t h,const uint8_t *p,uint64_t n) {
    (void)h;(void)p;(void)n;return 0;
}
uint64_t blood_ui_register_hotkey(uint64_t h,uint64_t id,uint64_t key,uint64_t mods) {
    (void)h;(void)id;(void)key;(void)mods;return 0;
}
uint64_t blood_ui_unregister_hotkey(uint64_t h,uint64_t id) { (void)h;(void)id;return 0; }
uint64_t blood_ui_panel_has_key_focus(uint64_t h) { (void)h;return 0; }
uint64_t blood_ui_set_panel_origin(uint64_t h,float x,float y) { (void)h;(void)x;(void)y;return 0; }
uint64_t blood_ui_hide_to_app(uint64_t h,int32_t pid) { (void)h;(void)pid;return 0; }
int32_t blood_ui_launch_prev_pid(uint64_t h) { (void)h;return 0; }
uint64_t blood_ui_reload_shaders(uint64_t h,const uint8_t *p,uint64_t n) {
    (void)h;(void)p;(void)n;return 0;
}
uint64_t blood_ui_shader_reload_status(uint64_t h,uint8_t *p,uint64_t n) {
    (void)h;(void)p;(void)n;return 0;
}
uint64_t blood_ui_a11y_announce(uint64_t h,const uint8_t *p,uint64_t n,uint64_t polite) {
    (void)h;(void)p;(void)n;(void)polite;return 0;
}
uint64_t blood_ui_font_features(uint64_t h,uint64_t face,const uint8_t *p,uint64_t n) {
    (void)h;(void)face;(void)p;(void)n;return 0;
}
// As on Linux, let Blood compute the caret map.
uint64_t blood_ui_field_offsets(uint64_t h,const uint8_t *p,uint64_t n,float pt,uint64_t face,
                                const uint64_t *offsets,uint64_t count,float *out,uint64_t cap) {
    (void)h;(void)p;(void)n;(void)pt;(void)face;(void)offsets;(void)count;(void)out;(void)cap;
    return 0;
}
