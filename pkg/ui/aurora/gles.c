#include "gles.h"
#include <limits.h>
#include <stdio.h>
#include <string.h>
#ifdef AURORA_COUNTER
#include "../linux/ui_linux.h"
#include <stdlib.h>
#endif

// Instance attributes avoid vertex-stage storage buffers on GLES 3.0.
static const char vertex[] =
    "#version 300 es\n"
    "layout(location=0) in vec4 rect;\n"
    "layout(location=1) in vec4 clip;\n"
    "layout(location=2) in vec4 radii;\n"
    "layout(location=3) in vec4 fill;\n"
    "layout(location=4) in vec4 border;\n"
    "layout(location=5) in vec4 stroke;\n"
    "layout(location=6) in vec4 clipBox;\n"
    "layout(location=7) in vec4 clipRadii;\n"
    "flat out vec4 maskBox, maskRadii;\n"
    "uniform vec2 viewport;\n"
    "out vec2 pt;\n"
    "flat out vec4 box, bounds, corners, ink, rim;\n"
    "flat out float thickness;\n"
    "void main() {\n"
    "  vec2 uv = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
    "  pt = rect.xy + rect.zw * uv;\n"
    "  gl_Position = vec4(pt / viewport * vec2(2,-2) + vec2(-1,1), 0, 1);\n"
    "  box = rect; bounds = clip; corners = radii; ink = fill;\n"
    "  thickness = border.x; rim = stroke;\n"
    "  maskBox = clipBox; maskRadii = clipRadii;\n"
    "}\n";

static const char fragment[] =
    "#version 300 es\n"
    "precision highp float;\n"
    "in vec2 pt;\n"
    "flat in vec4 box, bounds, corners, ink, rim;\n"
    "flat in float thickness;\n"
    "flat in vec4 maskBox, maskRadii;\n"
    "uniform float scale;\n"
    "out vec4 color;\n"
    "float coverage(vec4 b, vec4 radii) {\n"
    "  vec2 h=b.zw*0.5, p=pt-b.xy-h;\n"
    "  vec2 pair=p.x>0.0?radii.yz:radii.xw;\n"
    "  float r=clamp(p.y>0.0?pair.y:pair.x,0.0,min(h.x,h.y));\n"
    "  vec2 d=abs(p)-h+r;\n"
    "  return clamp(0.5-(length(max(d,0.0))+min(max(d.x,d.y),0.0)-r)*scale,0.0,1.0);\n"
    "}\n"
    "void main() {\n"
    "  if (bounds != vec4(0) && (any(lessThan(pt, bounds.xy)) ||\n"
    "      any(greaterThanEqual(pt, bounds.xy + bounds.zw)))) discard;\n"
    "  vec2 h = box.zw * 0.5;\n"
    "  vec2 p = pt - box.xy - h;\n"
    "  vec2 pair = p.x > 0.0 ? corners.yz : corners.xw;\n"
    "  float r = clamp(p.y > 0.0 ? pair.y : pair.x, 0.0, min(h.x,h.y));\n"
    "  vec2 d = abs(p) - h + r;\n"
    "  float sdf = length(max(d,0.0)) + min(max(d.x,d.y),0.0) - r;\n"
    "  float cov = r > 0.0 ? clamp(0.5 - sdf * scale,0.0,1.0) : 1.0;\n"
    "  if(maskBox!=vec4(0)) cov*=coverage(maskBox,maskRadii);\n"
    "  float edge = thickness > 0.0 ? clamp(0.5 + (sdf + thickness)*scale,0.0,1.0) : 0.0;\n"
    "  color = (rim * edge + ink * (1.0 - edge * rim.a)) * cov;\n"
    "}\n";

static bool attach(GLuint program, GLenum kind, const char *src) {
    GLuint shader = glCreateShader(kind);
    if (!shader) return false;
    glShaderSource(shader, 1, &src, NULL);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok) {
        glAttachShader(program, shader);
    } else {
        char log[1024] = {0};
        glGetShaderInfoLog(shader, sizeof log, NULL, log);
        fprintf(stderr, "GLES shader: %s\n", log);
    }
    glDeleteShader(shader);
    return ok != 0;
}

void aurora_quads_destroy(AuroraQuads *q) {
    glDeleteVertexArrays(1, &q->vao);
    glDeleteBuffers(1, &q->instances);
    glDeleteBuffers(1, &q->clips);
    glDeleteProgram(q->program);
    *q = (AuroraQuads){0};
}

bool aurora_quads_init(AuroraQuads *q) {
    *q = (AuroraQuads){.program = glCreateProgram()};
    if (!q->program || !attach(q->program, GL_VERTEX_SHADER, vertex) ||
        !attach(q->program, GL_FRAGMENT_SHADER, fragment)) goto fail;
    glLinkProgram(q->program);
    GLint ok = 0;
    glGetProgramiv(q->program, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = {0};
        glGetProgramInfoLog(q->program, sizeof log, NULL, log);
        fprintf(stderr, "GLES link: %s\n", log);
        goto fail;
    }
    q->viewport = glGetUniformLocation(q->program, "viewport");
    q->scale = glGetUniformLocation(q->program, "scale");
    glGenVertexArrays(1, &q->vao);
    glBindVertexArray(q->vao);
    glGenBuffers(1, &q->instances);
    glBindBuffer(GL_ARRAY_BUFFER, q->instances);
    const size_t offsets[] = {offsetof(QuadInst, rect), offsetof(QuadInst, clip),
                              offsetof(QuadInst, radii), offsetof(QuadInst, fill),
                              offsetof(QuadInst, border), offsetof(QuadInst, second_ink)};
    for (GLuint i = 0; i < 6; ++i) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, 4, i < 2 ? GL_FLOAT : GL_HALF_FLOAT, GL_FALSE,
                              sizeof(QuadInst), (const void *)offsets[i]);
        glVertexAttribDivisor(i, 1);
    }
    glGenBuffers(1, &q->clips);
    glBindBuffer(GL_ARRAY_BUFFER, q->clips);
    for (GLuint i=6; i<=7; ++i) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, 4, GL_FLOAT, GL_FALSE, sizeof(ClipRect),
                              (const void *)(uintptr_t)((i-6)*16));
        glVertexAttribDivisor(i, 1);
    }
    glBindVertexArray(0);
    if (glGetError() == GL_NO_ERROR) return true;
fail:
    aurora_quads_destroy(q);
    return false;
}

bool aurora_quads_draw(const AuroraQuads *q, const QuadInst *items, size_t count,
                       const ClipRect *clips, size_t clip_count,
                       float width_pt, float height_pt, float scale) {
    if (!count) return true;
    if (!items || count > INT_MAX || count > PTRDIFF_MAX / sizeof *items ||
        !(width_pt > 0 && height_pt > 0 && scale > 0)) return false;
    // Fail the whole batch before drawing if it needs another shader.
    // Compare the half lanes as bits: GCC 12 on x86 uses uint16_t storage.
    const blood_f16x4 zero = {0};
    for (size_t i = 0; i < count; ++i) {
        const QuadInst *item = &items[i];
        if (item->kind || (item->flags & 0x9bu) ||
            ((item->flags & 32u) && (!clips || (item->flags >> 16) >= clip_count)) ||
            memcmp(&item->shadow, &zero, sizeof zero)) {
            fprintf(stderr, "unsupported quad %zu: kind=%u flags=%#x\n", i, item->kind, item->flags);
            return false;
        }
    }
    glBindBuffer(GL_ARRAY_BUFFER, q->clips);
    glBufferData(GL_ARRAY_BUFFER, count*sizeof(ClipRect), NULL, GL_STREAM_DRAW);
    ClipRect *masks = glMapBufferRange(GL_ARRAY_BUFFER, 0, count*sizeof(ClipRect),
                                        GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT);
    if (!masks) return false;
    for (size_t i=0; i<count; i++)
        masks[i] = items[i].flags & 32u ? clips[items[i].flags >> 16] : (ClipRect){0};
    if (!glUnmapBuffer(GL_ARRAY_BUFFER)) return false;
    glUseProgram(q->program);
    glUniform2f(q->viewport, width_pt, height_pt);
    glUniform1f(q->scale, scale);
    glBindVertexArray(q->vao);
    glBindBuffer(GL_ARRAY_BUFFER, q->instances);
    glBufferData(GL_ARRAY_BUFFER, count * sizeof *items, items, GL_STREAM_DRAW);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, (GLsizei)count);
    glBindVertexArray(0);
    glUseProgram(0);
    return glGetError() == GL_NO_ERROR;
}

#ifdef AURORA_COUNTER
// Linux's shaper returns pixel positions, normalized UVs and point-space clips.
typedef struct { GlyphInst glyph; blood_f32x4 clip; } AtlasEntry;
struct AuroraText {
    UiText *fonts;
    GLuint atlas, program, vao, vbo;
    GlyphInst glyphs[4096];
    ClipRect clips[512];
    AtlasEntry batch[4096];
};

static const char glyph_vs[] =
    "#version 300 es\n"
    "layout(location=0) in vec2 pos;\n"
    "layout(location=1) in vec4 color;\n"
    "layout(location=2) in vec2 size;\n"
    "layout(location=3) in vec2 origin;\n"
    "layout(location=4) in vec2 extent;\n"
    "layout(location=5) in vec4 clip;\n"
    "uniform vec2 viewport;\n"
    "flat out vec4 ink, bounds;\n"
    "out vec2 uv, pt;\n"
    "void main(){\n"
    " vec2 c=vec2(gl_VertexID&1,gl_VertexID>>1);\n"
    " vec2 px=pos+c*size; pt=px*0.5; uv=origin+c*extent; ink=color; bounds=clip;\n"
    " gl_Position=vec4(px/viewport*vec2(2,-2)+vec2(-1,1),0,1);\n"
    "}\n";
static const char glyph_fs[] =
    "#version 300 es\nprecision highp float;\n"
    "uniform highp sampler2D atlas;\n"
    "flat in vec4 ink, bounds;\n"
    "in vec2 uv, pt; out vec4 result;\n"
    "void main(){\n"
    " if(any(lessThan(pt,bounds.xy))||any(greaterThanEqual(pt,bounds.xy+bounds.zw))) discard;\n"
    " result=ink*texture(atlas,uv).r;\n"
    "}\n";

void aurora_text_destroy(AuroraText *t) {
    if (!t) return;
    if (t->fonts) ui_text_destroy(t->fonts);
    glDeleteTextures(1, &t->atlas);
    glDeleteProgram(t->program);
    glDeleteVertexArrays(1, &t->vao);
    glDeleteBuffers(1, &t->vbo);
    free(t);
}

AuroraText *aurora_text_init(void) {
    AuroraText *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->fonts = ui_text_create(2);
    t->program = glCreateProgram();
    if (!t->fonts || !attach(t->program, GL_VERTEX_SHADER, glyph_vs) ||
        !attach(t->program, GL_FRAGMENT_SHADER, glyph_fs)) goto fail;
    glLinkProgram(t->program);
    GLint ok = 0;
    glGetProgramiv(t->program, GL_LINK_STATUS, &ok);
    if (!ok) goto fail;
    glGenTextures(1, &t->atlas);
    glBindTexture(GL_TEXTURE_2D, t->atlas);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_R8, UI_ATLAS_DIM, UI_ATLAS_DIM);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glGenVertexArrays(1, &t->vao);
    glBindVertexArray(t->vao);
    glGenBuffers(1, &t->vbo);
    glBindBuffer(GL_ARRAY_BUFFER, t->vbo);
    const size_t offsets[] = {offsetof(GlyphInst,pos), offsetof(GlyphInst,color),
        offsetof(GlyphInst,size), offsetof(GlyphInst,uv_pos), offsetof(GlyphInst,uv_size),
        offsetof(AtlasEntry,clip)};
    for (GLuint i=0; i<6; i++) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, i==1 || i==5 ? 4 : 2, i==0 || i==5 ? GL_FLOAT : GL_HALF_FLOAT,
                              GL_FALSE, sizeof(AtlasEntry), (const void *)offsets[i]);
        glVertexAttribDivisor(i, 1);
    }
    glBindVertexArray(0);
    if (!glGetError()) return t;
fail:
    aurora_text_destroy(t);
    return NULL;
}

bool aurora_text_draw(AuroraText *t, const TextRun *runs, size_t count,
                      const uint8_t *bytes, size_t length, const ClipRect *table,
                      size_t table_len, int width, int height) {
    if (!count) return true;
    if (table_len > 512 || count > 512-table_len) return false;
    ui_text_begin_frame(t->fonts);
    uint32_t clips = table_len;
    if (table_len) memcpy(t->clips, table, table_len * sizeof *table);
    uint32_t n = ui_text_shape(t->fonts, runs, count, bytes, length, false,
        t->glyphs, 0, 4096, t->clips, &clips, 512, table_len);
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t slot = t->glyphs[i].clip_ix & 0xffff;
        if (slot >= clips) return false;
        t->batch[i] = (AtlasEntry){t->glyphs[i], t->clips[slot].rect};
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, t->atlas);
    uint32_t y0, y1;
    if (ui_text_take_dirty(t->fonts, &y0, &y1))
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, y0, UI_ATLAS_DIM, y1-y0, GL_RED,
                        GL_UNSIGNED_BYTE, ui_text_atlas(t->fonts) + y0*UI_ATLAS_DIM);
    glUseProgram(t->program);
    glUniform2f(glGetUniformLocation(t->program, "viewport"), width, height);
    glBindVertexArray(t->vao);
    glBindBuffer(GL_ARRAY_BUFFER, t->vbo);
    glBufferData(GL_ARRAY_BUFFER, n*sizeof(AtlasEntry), t->batch, GL_STREAM_DRAW);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, n);
    glBindVertexArray(0);
    glUseProgram(0);
    return glGetError() == GL_NO_ERROR;
}
#endif
