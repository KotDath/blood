#pragma once
#include <GLES3/gl3.h>
#include "../mac/ui_types.h"

typedef struct {
    GLuint program, vao, instances, clips, mask_program, rotate_program;
    GLuint canvas, canvas_vao;
    GLuint image_program, image_vao, textures[256], external[64], backdrop;
    GLint viewport, scale;
    uint32_t generation, reload_state, elapsed_ms;
    char diagnostic[2048];
} AuroraQuads;

bool aurora_reload(AuroraQuads *q,const uint8_t *src,size_t len);
uint64_t aurora_reload_status(const AuroraQuads *q,uint8_t *out,size_t cap);

uint32_t aurora_image_upload(AuroraQuads *q, uint64_t id, const uint8_t *rgba,
                             uint64_t len, uint64_t width, uint64_t height);
bool aurora_image_release(AuroraQuads *q, uint64_t id);
bool aurora_external(AuroraQuads *q, uint64_t slot, const uint8_t *pixels, uint64_t len,
                     uint64_t width, uint64_t height, uint64_t stride, uint64_t order);
bool aurora_images_draw(const AuroraQuads *q, const ImageInst *images, size_t count,
                        const ClipRect *clips, size_t nc, float width, float height, float scale);

bool aurora_canvas_draw(const AuroraQuads *q, const TriInst *tris, size_t nt,
                        const StrokeInst *strokes, size_t ns, const ClipRect *clips,
                        size_t nc, float width, float height, float scale);

typedef struct AuroraText AuroraText;
AuroraText *aurora_text_init(const AuroraQuads *renderer);
unsigned aurora_evict_icon(AuroraText *t,const uint8_t *key,size_t len);
void aurora_text_destroy(AuroraText *t);
struct UiText *aurora_fonts(AuroraText *t);
bool aurora_text_draw(AuroraText *t, const TextRun *runs, size_t count,
                      const IconRun *icons, size_t icon_count, bool overlay, int band,
                      const uint8_t *bytes, size_t length, const ClipRect *table,
                      size_t table_len, int width, int height, float scale, bool light);

// Requires a current ES 3 context. The caller owns the framebuffer and viewport.
bool aurora_quads_init(AuroraQuads *q);
bool aurora_window_mask(AuroraQuads *q,float width,float height,float radius,float opacity);
bool aurora_rotate(AuroraQuads *q,GLuint texture,int transform,int width,int height,bool encode);
void aurora_quads_destroy(AuroraQuads *q);
bool aurora_quads_draw(const AuroraQuads *q, const QuadInst *items, size_t count,
                       const ClipRect *clips, size_t clip_count,
                       float width_pt, float height_pt, float scale);
