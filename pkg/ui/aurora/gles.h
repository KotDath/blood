#pragma once
#include <GLES3/gl3.h>
#include "../mac/ui_types.h"

typedef struct {
    GLuint program, vao, instances, clips;
    GLint viewport, scale;
} AuroraQuads;

typedef struct AuroraText AuroraText;
AuroraText *aurora_text_init(void);
void aurora_text_destroy(AuroraText *t);
bool aurora_text_draw(AuroraText *t, const TextRun *runs, size_t count,
                      const uint8_t *bytes, size_t length, const ClipRect *table,
                      size_t table_len, int width, int height);

// Requires a current ES 3 context. The caller owns the framebuffer and viewport.
bool aurora_quads_init(AuroraQuads *q);
void aurora_quads_destroy(AuroraQuads *q);
bool aurora_quads_draw(const AuroraQuads *q, const QuadInst *items, size_t count,
                       const ClipRect *clips, size_t clip_count,
                       float width_pt, float height_pt, float scale);
