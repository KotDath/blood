#include "gles.h"
#include <limits.h>
#include <stdio.h>
#include <string.h>

// Instance attributes avoid vertex-stage storage buffers on GLES 3.0.
static const char vertex[] =
    "#version 300 es\n"
    "layout(location=0) in vec4 rect;\n"
    "layout(location=1) in vec4 clip;\n"
    "layout(location=2) in vec4 radii;\n"
    "layout(location=3) in vec4 fill;\n"
    "uniform vec2 viewport;\n"
    "out vec2 pt;\n"
    "flat out vec4 box, bounds, corners, ink;\n"
    "void main() {\n"
    "  vec2 uv = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
    "  pt = rect.xy + rect.zw * uv;\n"
    "  gl_Position = vec4(pt / viewport * vec2(2,-2) + vec2(-1,1), 0, 1);\n"
    "  box = rect; bounds = clip; corners = radii; ink = fill;\n"
    "}\n";

static const char fragment[] =
    "#version 300 es\n"
    "precision highp float;\n"
    "in vec2 pt;\n"
    "flat in vec4 box, bounds, corners, ink;\n"
    "uniform float scale;\n"
    "out vec4 color;\n"
    "void main() {\n"
    "  if (bounds != vec4(0) && (any(lessThan(pt, bounds.xy)) ||\n"
    "      any(greaterThanEqual(pt, bounds.xy + bounds.zw)))) discard;\n"
    "  vec2 h = box.zw * 0.5;\n"
    "  vec2 p = pt - box.xy - h;\n"
    "  vec2 pair = p.x > 0.0 ? corners.yz : corners.xw;\n"
    "  float r = clamp(p.y > 0.0 ? pair.y : pair.x, 0.0, min(h.x,h.y));\n"
    "  vec2 d = abs(p) - h + r;\n"
    "  float sdf = length(max(d,0.0)) + min(max(d.x,d.y),0.0) - r;\n"
    "  color = ink * (r > 0.0 ? clamp(0.5 - sdf * scale,0.0,1.0) : 1.0);\n"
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
                              offsetof(QuadInst, radii), offsetof(QuadInst, fill)};
    for (GLuint i = 0; i < 4; ++i) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, 4, i < 2 ? GL_FLOAT : GL_HALF_FLOAT, GL_FALSE,
                              sizeof(QuadInst), (const void *)offsets[i]);
        glVertexAttribDivisor(i, 1);
    }
    glBindVertexArray(0);
    if (glGetError() == GL_NO_ERROR) return true;
fail:
    aurora_quads_destroy(q);
    return false;
}

bool aurora_quads_draw(const AuroraQuads *q, const QuadInst *items, size_t count,
                       float width_pt, float height_pt, float scale) {
    if (!count) return true;
    if (!items || count > INT_MAX || count > PTRDIFF_MAX / sizeof *items ||
        !(width_pt > 0 && height_pt > 0 && scale > 0)) return false;
    // Fail the whole batch before drawing if it needs another shader.
    // Compare the half lanes as bits: GCC 12 on x86 uses uint16_t storage.
    const blood_f16x4 zero = {0};
    for (size_t i = 0; i < count; ++i) {
        const QuadInst *item = &items[i];
        if (item->kind || item->flags ||
            memcmp(&item->border, &zero, sizeof zero) ||
            memcmp(&item->shadow, &zero, sizeof zero)) return false;
    }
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
