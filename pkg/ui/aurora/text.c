// Share the exact font cache and fallback shaping used by the Linux atlas.
// The desktop implementation of ui_text_measure lives in the wgpu backend.
#define _POSIX_C_SOURCE 200809L
#include "icons.h"
#include "../ui_ime.h"
static unsigned aurora_cluster(IconCache *cache,const uint8_t *s,unsigned len) {
    if (len<3 || len>128) return 0;
    uint32_t cp=ui_utf8_scalar_at(s,len,0);
    bool emoji=(cp>=0x1f000 && cp<=0x1faff) || cp==0x231a || cp==0x231b ||
        (cp>=0x23e9 && cp<=0x23ec) || cp==0x23f0 || cp==0x23f3 ||
        (cp>=0x2648 && cp<=0x2653) || cp==0x2614 || cp==0x2615 ||
        cp==0x267f || cp==0x2693 || cp==0x26a1 || cp==0x26bd || cp==0x26be ||
        cp==0x2705 || cp==0x2728 || cp==0x274c || cp==0x2757 || cp==0x2b50;
    for (unsigned i=1;i+2<len;i++) {
        if (s[i]==0xef && s[i+1]==0xb8 && s[i+2]==0x8e) return 0;
        if ((s[i]==0xef && s[i+1]==0xb8 && s[i+2]==0x8f) ||
            (s[i]==0xe2 && s[i+1]==0x83 && s[i+2]==0xa3)) emoji=true;
    }
    return emoji ? emoji_glyph(cache,s,len) : 0;
}
#define UI_COLOR_EMOJI
#include "../linux/text_linux.c"

void aurora_bind_icons(UiText *t,IconCache *cache) { t->icons=cache; }

float ui_text_measure(UiText *t, float scale, const uint8_t *text, uint64_t len,
                      float pt, uint32_t face, const uint8_t *family, uint64_t family_len) {
    if (!t || !text || !len || len>1048576 || !(pt>0) || !(scale>0)) return 0;
    if (family && family_len==9 && !memcmp(family,"monospace",9)) face=UI_FACE_MONO;
    uint16_t size=(uint16_t)fminf(65535,pt*16+0.5f);
    SizedFont *fb=get_font(t,FALLBACK_SLOT,size);
    SizedFont *f=get_font(t,face<UI_FACE_SLOTS ? face : 0,size);
    if (!f) return 0;
    const Shaped *glyphs=NULL;
    float width=0;
    shape(t,f,fb,text,len,&width,&glyphs);
    return width/scale;
}
