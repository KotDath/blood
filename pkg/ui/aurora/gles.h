#pragma once
#include <GLES3/gl3.h>
#include "../mac/ui_types.h"

typedef struct {
    GLuint program, vao, instances;
    GLint viewport, scale;
} AuroraQuads;

// Requires a current ES 3 context. The caller owns the framebuffer and viewport.
bool aurora_quads_init(AuroraQuads *q);
void aurora_quads_destroy(AuroraQuads *q);
bool aurora_quads_draw(const AuroraQuads *q, const QuadInst *items, size_t count,
                       float width_pt, float height_pt, float scale);
