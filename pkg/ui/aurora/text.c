// Share the exact font cache and fallback shaping used by the Linux atlas.
// The desktop implementation of ui_text_measure lives in the wgpu backend.
#include "../linux/text_linux.c"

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
