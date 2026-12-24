#include "gles.h"
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#ifdef AURORA_APP
#include "../linux/ui_linux.h"
#include "../ui_host_abi.h"
#include "../ui_clips.h"
#include "../ui_icons.h"
#include "icons.h"
#include <math.h>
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
    "layout(location=8) in vec4 shadow;\n"
    "layout(location=9) in uint kind;\n"
    "layout(location=10) in uint flags;\n"
    "flat out highp uint options; flat out vec4 details;\n"
    "flat out vec4 effects;\n"
    "flat out highp uint shape;\n"
    "flat out vec4 maskBox, maskRadii;\n"
    "uniform vec2 viewport;\n"
    "out vec2 pt;\n"
    "flat out vec4 box, bounds, corners, ink, rim;\n"
    "flat out float thickness;\n"
    "void main() {\n"
    "  vec2 uv = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
    "  effects = shadow; shape = kind;\n"
    "  options=flags; details=border;\n"
    "  float pad = kind==0u && shadow.x>0.01 && shadow.w>0.001 ? shadow.x*2.4+abs(shadow.y)+2.0 : 0.0;\n"
    "  pt = rect.xy + rect.zw * uv + (2.0*uv-1.0)*pad;\n"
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
    "flat in vec4 effects;\n"
    "flat in highp uint shape;\n"
    "flat in highp uint options; flat in vec4 details;\n"
    "uniform highp sampler2D backdrop;\n"
    "uniform float scale;\n"
    "out vec4 color;\n"
    "vec4 blood_material(uint slot, vec2 uv, vec2 size, vec4 fill);\n"
    "float distanceBox(vec2 p, vec2 h, vec4 radii, bool continuous) {\n"
    "  vec2 pair=p.x>0.0?radii.yz:radii.xw;\n"
    "  float r=clamp(p.y>0.0?pair.y:pair.x,0.0,min(h.x,h.y));\n"
    "  vec2 d=abs(p)-h+r;\n"
    "  if(continuous && r>1.5 && min(d.x,d.y)>0.0){\n"
    "    float e=mix(2.7,2.0,smoothstep(0.55,0.95,r/min(h.x,h.y)));\n"
    "    vec2 v=pow(d/r,vec2(e)); return r*(pow(v.x+v.y,1.0/e)-1.0);\n"
    "  }\n"
    "  return length(max(d,0.0))+min(max(d.x,d.y),0.0)-r;\n"
    "}\n"
    "float coverage(float d) { return clamp(0.5-d*scale,0.0,1.0); }\n"
    "vec2 erf2(vec2 x) {\n"
    "  vec2 a=abs(x), b=1.0+a*(0.278393+a*(0.230389+a*(0.000972+a*0.078108)));\n"
    "  b*=b; return sign(x)*(1.0-1.0/(b*b));\n"
    "}\n"
    "void main() {\n"
    "  if (bounds != vec4(0) && (any(lessThan(pt, bounds.xy)) ||\n"
    "      any(greaterThanEqual(pt, bounds.xy + bounds.zw)))) discard;\n"
    "  vec2 h = box.zw * 0.5;\n"
    "  vec2 p = pt - box.xy - h;\n"
    "  float sdf=distanceBox(p,h,corners,(options&1u)!=0u), cov=coverage(sdf);\n"
    "  vec2 mh=maskBox.zw*0.5;\n"
    "  float mask=(options&32u)==0u?1.0:coverage(distanceBox(pt-maskBox.xy-mh,mh,maskRadii,false));\n"
    "  float edge=max(cov-coverage(sdf+thickness),0.0);\n"
    "  if(shape==4u){\n"
    "    vec2 v=p/max(h,vec2(0.0001)); float d2=dot(v,v); if(d2>=1.0)discard;\n"
    "    float sigma=effects.x>0.01?effects.x:0.45; float k=0.5/(sigma*sigma);\n"
    "    color=ink*mask*(1.0-d2)*(exp(-k*d2)-exp(-k))/max(1.0-exp(-k),0.00001);return;\n"
    "  }\n"
    "  vec4 base=vec4(0);\n"
    "  if((options&16u)!=0u && details.w>0.0 && cov>0.0){\n"
    "    vec2 dim=vec2(textureSize(backdrop,0)); float sum=0.0;\n"
    "    for(int y=-2;y<=2;y++)for(int x=-2;x<=2;x++){\n"
    "      vec2 o=vec2(x,y);float weight=exp(-0.4*dot(o,o));sum+=weight;\n"
    "      vec2 local=vec2(pt.x*scale,dim.y-pt.y*scale);\n"
    "      base+=texture(backdrop,(local+o*scale*2.0)/dim)*weight;\n"
    "    }\n"
    "    base*=details.w*cov/sum;\n"
    "  }\n"
    "  if(shape==2u||shape==3u){\n"
    "    vec2 k=min(vec2(max(12.0,1.25*max(max(corners.x,corners.y),max(corners.z,corners.w)))),max(h*0.85,vec2(2)));\n"
    "    vec2 v=exp(-max(h-p,vec2(0))/k)-exp(-max(h+p,vec2(0))/k);\n"
    "    vec2 n=v*inversesqrt(dot(v,v)+0.015); float top=max(-n.y,0.0),bot=max(n.y,0.0);\n"
    "    float diag=dot(n,normalize(vec2(0.65,0.76)));\n"
    "    float tl=pow(max(-diag,0.0),2.1),br=pow(max(diag,0.0),2.4);\n"
    "    vec3 hi=rim.a>0.0005?rim.rgb/max(0.001,max(rim.r,max(rim.g,rim.b))):vec3(1);\n"
    "    float sheen=exp(-5.2*clamp((pt.y-box.y)/max(box.w,1.0),0.0,1.0))*effects.z*cov;\n"
    "    vec4 c=ink*cov+vec4(hi*sheen,sheen*0.4);c.a=min(c.a,1.0);\n"
    "    float f=exp(-max(-sdf,0.0)/(max(details.y,1.0)*0.36))*cov*details.z;\n"
    "    f*=shape==3u?0.45+0.65*top:0.72+0.28*top+0.14*bot+effects.y*(0.25*tl+0.18*br);\n"
    "    vec4 glow=vec4(hi*f,min(f*0.82,0.88));c=glow+c*(1.0-glow.a);\n"
    "    float ring=max(cov-coverage(sdf+max(thickness,0.5)),0.0);\n"
    "    vec4 b=rim*ring*(shape==3u?0.30+0.85*top:0.45+0.55*top+0.25*bot+effects.x*(0.35*tl+0.22*br));\n"
    "    if((options&16u)==0u)b.rgb+=vec3(max(-n.x,0.0),abs(n.y)*0.5,max(n.x,0.0))*details.w*ring*(0.35+0.65*(tl+br))*0.35;\n"
    "    c=b+c*(1.0-min(b.a,1.0));color=(c+base*(1.0-c.a))*mask;return;\n"
    "  }\n"
    "  if(shape==5u) {\n"
    "    vec2 uv=clamp((pt-box.xy)/max(box.zw,vec2(1)),0.0,1.0);\n"
    "    float a=clamp(effects.y,0.0,1.0)*edge;\n"
    "    color=vec4(a)+mix(ink,rim,effects.x>0.5?uv.y:uv.x)*(cov-a);\n"
    "    color=(color+base*(1.0-color.a))*mask;\n"
    "    return;\n"
    "  }\n"
    "  vec4 fillColor=ink;\n"
    "  if (shape>=65u && shape<=72u) {\n"
    "    vec2 uv=(pt-box.xy)/max(box.zw,vec2(0.0001));\n"
    "    fillColor=blood_material(shape-64u,uv,box.zw,ink);\n"
    "  }\n"
    "  color=rim*edge+fillColor*(cov-edge*rim.a);\n"
    "  if(effects.x>0.01 && effects.w>0.001) {\n"
    "    vec2 s=p-vec2(0,effects.y);\n"
    "    float k=0.70710678/max(0.5,effects.x*0.5);\n"
    "    vec2 g=0.5*(erf2((h-s)*k)+erf2((h+s)*k));\n"
    "    float blur=corners==vec4(0)?g.x*g.y:0.5*(1.0-erf2(vec2(distanceBox(s,h,corners,false)*k)).x);\n"
    "    color.a+=(1.0-color.a)*blur*effects.w;\n"
    "  }\n"
    "  color=(color+base*(1.0-color.a))*mask;\n"
    "}\n";

// Both Canvas records occupy four 16-byte lanes. Integer attributes preserve
// the packed half colours, including on ES 3.0 implementations without SSBOs.
static const char canvas_vertex[] =
    "#version 300 es\n"
    "layout(location=0) in vec4 ab;\n"
    "layout(location=1) in uvec4 cd;\n"
    "layout(location=2) in uvec4 inks;\n"
    "layout(location=3) in uvec4 meta;\n"
    "layout(location=4) in vec4 clipBox;\n"
    "layout(location=5) in vec4 clipRadii;\n"
    "uniform vec2 viewport; uniform bool stroke;\n"
    "out vec2 pt; out vec4 paint;\n"
    "flat out vec4 ctrl, extent, arc, bounds, radii;\n"
    "flat out highp uvec4 info;\n"
    "vec4 unpack4(uvec2 v){return vec4(unpackHalf2x16(v.x),unpackHalf2x16(v.y));}\n"
    "void main(){\n"
    "  bounds=clipBox; radii=clipRadii; ctrl=ab; extent=uintBitsToFloat(cd);\n"
    "  arc=unpack4(inks.xy); info=meta;\n"
    "  if(stroke){\n"
    "    vec2 pad=vec2(extent.z+2.0);\n"
    "    vec2 lo=min(ab.xy,min(ab.zw,extent.xy))-pad;\n"
    "    vec2 hi=max(ab.xy,max(ab.zw,extent.xy))+pad;\n"
    "    if(meta.w==2u){lo=ab.xy-extent.x-pad; hi=ab.xy+extent.x+pad;}\n"
    "    pt=mix(lo,hi,vec2(gl_VertexID&1,gl_VertexID>>1)); paint=unpack4(inks.zw);\n"
    "  }else{\n"
    "    pt=gl_VertexID==0?ab.xy:(gl_VertexID==1?ab.zw:extent.xy);\n"
    "    paint=unpack4(gl_VertexID==0?cd.zw:(gl_VertexID==1?inks.xy:inks.zw));\n"
    "  }\n"
    "  gl_Position=vec4(pt/viewport*vec2(2,-2)+vec2(-1,1),0,1);\n"
    "}\n";

static const char canvas_fragment[] =
    "#version 300 es\n"
    "precision highp float; precision highp int;\n"
    "in vec2 pt; in vec4 paint; uniform bool stroke; uniform float scale;\n"
    "flat in vec4 ctrl, extent, arc, bounds, radii;\n"
    "flat in uvec4 info; out vec4 color;\n"
    "vec2 curve(float t){return mix(mix(ctrl.xy,ctrl.zw,t),mix(ctrl.zw,extent.xy,t),t);}\n"
    "vec2 circle(float t){float a=mix(ctrl.z,ctrl.w,t);return ctrl.xy+extent.x*vec2(cos(a),sin(a));}\n"
    "void main(){\n"
    "  float cov=1.0;\n"
    "  if(info.x!=0xffffffffu){\n"
    "    vec2 h=bounds.zw*0.5,p=pt-bounds.xy-h;\n"
    "    vec2 pair=p.x>0.0?radii.yz:radii.xw;\n"
    "    float r=clamp(p.y>0.0?pair.y:pair.x,0.0,min(h.x,h.y));\n"
    "    vec2 d=abs(p)-h+r;\n"
    "    cov=clamp(0.5-(length(max(d,0.0))+min(max(d.x,d.y),0.0)-r)*scale,0.0,1.0);\n"
    "    if(cov==0.0)discard;\n"
    "  }\n"
    "  if(stroke){\n"
    "    float t=0.5,d; bool roundCap=(info.z&1u)!=0u;\n"
    "    if(info.w==2u){\n"
    "      vec2 p=pt-ctrl.xy; float sweep=ctrl.w-ctrl.z;\n"
    "      float a=dot(p,p)>1e-12?atan(p.y,p.x):ctrl.z;\n"
    "      t=sweep==0.0?0.0:mod((a-ctrl.z)*sign(sweep),6.283185307)/abs(sweep);\n"
    "      d=abs(length(p)-extent.x);\n"
    "      if(t<arc.x||t>arc.y){\n"
    "        if(!roundCap)discard;\n"
    "        t=distance(pt,circle(arc.x))<distance(pt,circle(arc.y))?arc.x:arc.y;\n"
    "        d=distance(pt,circle(t));\n"
    "      }\n"
    "    }else{\n"
    "      vec2 v=ctrl.zw-ctrl.xy,b=ctrl.xy-2.0*ctrl.zw+extent.xy;\n"
    "      for(int i=0;i<5;i++){\n"
    "        vec2 delta=curve(t)-pt,tanv=2.0*(v+t*b);\n"
    "        float den=dot(tanv,tanv)+2.0*dot(delta,b);\n"
    "        if(abs(den)<1e-8)break;\n"
    "        t=clamp(t-dot(delta,tanv)/den,0.0,1.0);\n"
    "      }\n"
    "      t=clamp(t,arc.x,arc.y); vec2 delta=pt-curve(t);\n"
    "      float side=dot(delta,v+t*b);\n"
    "      if(!roundCap&&((t<=arc.x&&side<0.0)||(t>=arc.y&&side>0.0)))discard;\n"
    "      d=length(delta);\n"
    "    }\n"
    "    cov*=clamp(0.5+(extent.z-d)*scale/0.75,0.0,1.0);\n"
    "    if(arc.z>0.01){float f=clamp((t-arc.x)*extent.w*scale/arc.z,0.0,1.0);cov*=f*f;}\n"
    "    if((info.z&16u)!=0u&&arc.w>0.01&&fract(t*extent.w/arc.w)>float(info.y)/255.0)discard;\n"
    "  }\n"
    "  color=paint*cov;\n"
    "}\n";

static const char image_vertex[] =
    "#version 300 es\n"
    "layout(location=0) in vec4 rect;\n"
    "layout(location=1) in vec4 coords;\n"
    "layout(location=2) in vec4 tint;\n"
    "uniform vec2 viewport; out vec2 pt, uv; out vec4 paint;\n"
    "void main(){\n"
    "  vec2 o=vec2(gl_VertexID&1,gl_VertexID>>1);\n"
    "  pt=rect.xy+rect.zw*o; uv=mix(coords.xy,coords.zw,o); paint=tint;\n"
    "  gl_Position=vec4(pt/viewport*vec2(2,-2)+vec2(-1,1),0,1);\n"
    "}\n";
static const char image_fragment[] =
    "#version 300 es\n"
    "precision highp float; in vec2 pt,uv; in vec4 paint;\n"
    "uniform sampler2D tex; uniform vec4 bounds,radii; uniform float scale; out vec4 color;\n"
    "void main(){\n"
    "  float cov=1.0;\n"
    "  if(bounds!=vec4(0)){\n"
    "    vec2 h=bounds.zw*0.5,p=pt-bounds.xy-h;\n"
    "    vec2 pair=p.x>0.0?radii.yz:radii.xw;\n"
    "    float r=clamp(p.y>0.0?pair.y:pair.x,0.0,min(h.x,h.y));\n"
    "    vec2 d=abs(p)-h+r;\n"
    "    cov=clamp(0.5-(length(max(d,0.0))+min(max(d.x,d.y),0.0)-r)*scale,0.0,1.0);\n"
    "  }\n"
    "  vec4 c=texture(tex,uv); color=vec4(c.rgb*c.a,c.a)*paint*cov;\n"
    "}\n";

uint32_t aurora_image_upload(AuroraQuads *q, uint64_t id, const uint8_t *rgba,
                             uint64_t len, uint64_t width, uint64_t height) {
    GLint max_size=0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE,&max_size);
    if (!rgba || !width || !height || width>(uint64_t)max_size || height>(uint64_t)max_size ||
        len!=width*height*4 || id>256 || (id && !q->textures[id-1])) return 0;
    if (!id) {
        for (id=1; id<=256 && q->textures[id-1]; id++) {}
        if (id>256) return 0;
    }
    GLuint texture=0;
    glGenTextures(1,&texture);
    glBindTexture(GL_TEXTURE_2D,texture);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D,0,GL_SRGB8_ALPHA8,width,height,0,GL_RGBA,GL_UNSIGNED_BYTE,rgba);
    if (glGetError()!=GL_NO_ERROR) {
        glDeleteTextures(1,&texture);
        return 0;
    }
    glDeleteTextures(1,&q->textures[id-1]);
    q->textures[id-1]=texture;
    return id;
}

bool aurora_image_release(AuroraQuads *q, uint64_t id) {
    if (!id || id>256 || !q->textures[id-1]) return false;
    glDeleteTextures(1,&q->textures[id-1]);
    q->textures[id-1]=0;
    return true;
}

bool aurora_external(AuroraQuads *q, uint64_t slot, const uint8_t *pixels, uint64_t len,
                     uint64_t width, uint64_t height, uint64_t stride, uint64_t order) {
    if (!slot || slot>64 || !pixels || !width || !height || width>16384 || height>16384 ||
        stride<width*4 || stride>len/height || order>1) return false;
    GLint limit=0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE,&limit);
    if (width>(unsigned)limit || height>(unsigned)limit) return false;
    uint8_t *rgba=malloc(width*height*4);
    if (!rgba) return false;
    for (size_t y=0;y<height;y++) {
        uint8_t *row=rgba+y*width*4;
        memcpy(row,pixels+y*stride,width*4);
        if (order) for (size_t x=0;x<width*4;x+=4) {
            uint8_t b=row[x]; row[x]=row[x+2]; row[x+2]=b;
        }
    }
    GLuint tex=0;
    glGenTextures(1,&tex);
    glBindTexture(GL_TEXTURE_2D,tex);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D,0,GL_SRGB8_ALPHA8,width,height,0,GL_RGBA,GL_UNSIGNED_BYTE,rgba);
    free(rgba);
    if (glGetError()) { glDeleteTextures(1,&tex);return false; }
    glDeleteTextures(1,&q->external[slot-1]);
    q->external[slot-1]=tex;
    return true;
}

bool aurora_images_draw(const AuroraQuads *q, const ImageInst *images, size_t count,
                        const ClipRect *clips, size_t nc, float width, float height, float scale) {
    if (!count) return true;
    if (!images || count>INT_MAX || count>PTRDIFF_MAX/sizeof *images) return false;
    GLuint p=q->image_program;
    glUseProgram(p);
    glUniform2f(glGetUniformLocation(p,"viewport"),width,height);
    glUniform1f(glGetUniformLocation(p,"scale"),scale);
    GLint box=glGetUniformLocation(p,"bounds"), radii=glGetUniformLocation(p,"radii");
    glBindVertexArray(q->image_vao);
    glBindBuffer(GL_ARRAY_BUFFER,q->instances);
    glBufferData(GL_ARRAY_BUFFER,count*sizeof *images,images,GL_STREAM_DRAW);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
    glActiveTexture(GL_TEXTURE0);
    for (size_t i=0;i<count;i++) {
        const ImageInst *m=images+i;
        bool external=(m->image&0x80000000u)!=0;
        uint32_t slot=m->image&0x7fffffffu;
        if (!slot || slot>(external?64u:256u)) continue;
        GLuint texture=external?q->external[slot-1]:q->textures[slot-1];
        if (!texture) continue;
        ClipRect mask={.rect=m->clip};
        if (m->flags&32u) {
            if (!clips || (m->flags>>16)>=nc) return false;
            mask=clips[m->flags>>16];
        }
        glUniform4fv(box,1,(const GLfloat *)&mask.rect);
        glUniform4fv(radii,1,(const GLfloat *)&mask.radii);
        glBindTexture(GL_TEXTURE_2D,texture);
        const size_t offsets[]={offsetof(ImageInst,rect),offsetof(ImageInst,uv),offsetof(ImageInst,tint)};
        for (GLuint j=0;j<3;j++)
            glVertexAttribPointer(j,4,j==2?GL_HALF_FLOAT:GL_FLOAT,GL_FALSE,sizeof *m,
                                  (const void *)(i*sizeof *m+offsets[j]));
        glDrawArraysInstanced(GL_TRIANGLE_STRIP,0,4,1);
    }
    glBindVertexArray(0);
    glUseProgram(0);
    return glGetError()==GL_NO_ERROR;
}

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

// Aurora's compositor expects a native-size buffer with pre-rotated content.
// Map each physical pixel to the same logical pixel as input.c:position,
// accounting for GL's bottom-left origin. No filtering or CPU readback.
bool aurora_rotate(AuroraQuads *q,GLuint texture,int transform,int width,int height,bool encode) {
    if (!q->rotate_program) {
        GLuint p=glCreateProgram();
        if (!p) return false;
        GLint linked=0;
        if (attach(p,GL_VERTEX_SHADER,
            "#version 300 es\nvoid main(){vec2 a=vec2((gl_VertexID<<1)&2,gl_VertexID&2);"
            "gl_Position=vec4(a*2.-1.,0.,1.);}") &&
            attach(p,GL_FRAGMENT_SHADER,
            "#version 300 es\nprecision highp float;precision highp int;"
            "uniform highp sampler2D frame;uniform int turn;uniform bool encode;out vec4 color;"
            "void main(){ivec2 p=ivec2(gl_FragCoord.xy),last=textureSize(frame,0)-1;"
            "if(turn==1)p=ivec2(p.y,last.y-p.x);"
            "else if(turn==2)p=last-p;"
            "else if(turn==3)p=ivec2(last.x-p.y,p.x);"
            "color=texelFetch(frame,p,0);"
            "if(encode){vec3 c=color.rgb;"
            "color.rgb=mix(12.92*c,1.055*pow(c,vec3(1./2.4))-.055,"
            "greaterThan(c,vec3(.0031308)));}}")) {
            glLinkProgram(p);
            glGetProgramiv(p,GL_LINK_STATUS,&linked);
        }
        if (!linked) { glDeleteProgram(p); return false; }
        q->rotate_program=p;
    }
    glViewport(0,0,width,height);
    glDisable(GL_BLEND);
    glUseProgram(q->rotate_program);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D,texture);
    glUniform1i(glGetUniformLocation(q->rotate_program,"turn"),transform);
    glUniform1i(glGetUniformLocation(q->rotate_program,"encode"),encode);
    glBindVertexArray(0);
    glDrawArrays(GL_TRIANGLES,0,3);
    glBindTexture(GL_TEXTURE_2D,0);
    glEnable(GL_BLEND);
    return glGetError()==GL_NO_ERROR;
}

// Multiply the premultiplied surface by a rounded-rectangle coverage mask.
// Wayland composites the resulting alpha. No framebuffer copy is needed.
bool aurora_window_mask(AuroraQuads *q,float width,float height,float radius,float opacity) {
    if (!q->mask_program) {
        GLuint p=glCreateProgram();
        if (!p) return false;
        GLint linked=0;
        if (attach(p,GL_VERTEX_SHADER,
            "#version 300 es\nout highp vec2 uv;\n"
            "void main(){uv=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(uv*2.-1.,0.,1.);}") &&
            attach(p,GL_FRAGMENT_SHADER,
            "#version 300 es\nprecision highp float;in vec2 uv;uniform vec4 params;out vec4 color;\n"
            "void main(){vec2 dim=params.xy;float r=min(params.z,min(dim.x,dim.y)*.5);"
            "vec2 q=abs(uv-.5)*dim-dim*.5+r;"
            "float d=length(max(q,0.))+min(max(q.x,q.y),0.)-r;"
            "color=vec4(params.w*clamp(.5-d,0.,1.));}")) {
            glLinkProgram(p);
            glGetProgramiv(p,GL_LINK_STATUS,&linked);
        }
        if (!linked) { glDeleteProgram(p); return false; }
        q->mask_program=p;
    }
    glEnable(GL_BLEND);
    glBlendFunc(GL_ZERO,GL_SRC_ALPHA);
    glUseProgram(q->mask_program);
    glUniform4f(glGetUniformLocation(q->mask_program,"params"),width,height,radius,opacity);
    glBindVertexArray(0);
    glDrawArrays(GL_TRIANGLES,0,3);
    glBlendFunc(GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
    return glGetError()==GL_NO_ERROR;
}

static const char plain[]="vec4 blood_material(uint slot,vec2 uv,vec2 size,vec4 fill){return fill;}\n";

// Keep the previous program and uniform locations live until linking succeeds.
static bool install_program(AuroraQuads *q,const char *src,size_t len) {
    GLuint program=glCreateProgram(),shader=glCreateShader(GL_FRAGMENT_SHADER);
    GLint ok=0;
    if (!program || !shader || !attach(program,GL_VERTEX_SHADER,vertex)) {
        snprintf(q->diagnostic,sizeof q->diagnostic,"Cannot initialize material pipeline");
        goto failed;
    }
    const GLchar *parts[]={fragment,"\n#line 1\n",src};
    GLint lengths[]={-1,-1,(GLint)len};
    glShaderSource(shader,3,parts,lengths);
    glCompileShader(shader);
    glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
    if (!ok) {
        glGetShaderInfoLog(shader,sizeof q->diagnostic,NULL,q->diagnostic);
        goto failed;
    }
    glAttachShader(program,shader);
    glLinkProgram(program);
    glGetProgramiv(program,GL_LINK_STATUS,&ok);
    if (!ok) {
        glGetProgramInfoLog(program,sizeof q->diagnostic,NULL,q->diagnostic);
        goto failed;
    }
    glDeleteShader(shader);
    glDeleteProgram(q->program);
    q->program=program;
    q->viewport=glGetUniformLocation(program,"viewport");
    q->scale=glGetUniformLocation(program,"scale");
    return true;
failed:
    if (shader) glDeleteShader(shader);
    if (program) glDeleteProgram(program);
    if (!q->diagnostic[0]) snprintf(q->diagnostic,sizeof q->diagnostic,"Material compilation failed");
    return false;
}

bool aurora_reload(AuroraQuads *q,const uint8_t *src,size_t len) {
    if (!q || !src || !len || len>65536 || memchr(src,0,len)) return false;
    struct timespec start,end;
    clock_gettime(CLOCK_MONOTONIC,&start);
    q->diagnostic[0]=0;
    q->generation++;
    q->reload_state=install_program(q,(const char *)src,len)?2:3;
    clock_gettime(CLOCK_MONOTONIC,&end);
    int64_t ms=((end.tv_sec-start.tv_sec)*1000000000LL+end.tv_nsec-start.tv_nsec)/1000000;
    q->elapsed_ms=ms>65535?65535:(uint32_t)ms;
    return true;
}

uint64_t aurora_reload_status(const AuroraQuads *q,uint8_t *out,size_t cap) {
    size_t n=strlen(q->diagnostic);
    if (!out) cap=0;
    if (n>cap) n=cap;
    if (n) memcpy(out,q->diagnostic,n);
    return q->generation | (uint64_t)q->reload_state<<32 |
           (uint64_t)q->elapsed_ms<<36 | (uint64_t)n<<52;
}

void aurora_quads_destroy(AuroraQuads *q) {
    glDeleteProgram(q->rotate_program);
    glDeleteProgram(q->mask_program);
    glDeleteTextures(256,q->textures);
    glDeleteTextures(64,q->external);
    glDeleteTextures(1,&q->backdrop);
    glDeleteVertexArrays(1,&q->image_vao);
    glDeleteProgram(q->image_program);
    glDeleteVertexArrays(1, &q->canvas_vao);
    glDeleteProgram(q->canvas);
    glDeleteVertexArrays(1, &q->vao);
    glDeleteBuffers(1, &q->instances);
    glDeleteBuffers(1, &q->clips);
    glDeleteProgram(q->program);
    *q = (AuroraQuads){0};
}

bool aurora_quads_init(AuroraQuads *q) {
    *q = (AuroraQuads){0};
    if (!install_program(q,plain,sizeof plain-1)) {
        fprintf(stderr,"GLES: %s\n",q->diagnostic);
        goto fail;
    }
    GLint ok = 0;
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
    glEnableVertexAttribArray(8);
    glVertexAttribPointer(8, 4, GL_HALF_FLOAT, GL_FALSE, sizeof(QuadInst), (const void *)offsetof(QuadInst, shadow));
    glVertexAttribDivisor(8, 1);
    glEnableVertexAttribArray(9);
    glVertexAttribIPointer(9, 1, GL_UNSIGNED_INT, sizeof(QuadInst), (const void *)offsetof(QuadInst, kind));
    glVertexAttribDivisor(9, 1);
    glEnableVertexAttribArray(10);
    glVertexAttribIPointer(10, 1, GL_UNSIGNED_INT, sizeof(QuadInst), (const void *)offsetof(QuadInst, flags));
    glVertexAttribDivisor(10, 1);
    glGenTextures(1,&q->backdrop);
    glBindTexture(GL_TEXTURE_2D,q->backdrop);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glGenBuffers(1, &q->clips);
    glBindBuffer(GL_ARRAY_BUFFER, q->clips);
    for (GLuint i=6; i<=7; ++i) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, 4, GL_FLOAT, GL_FALSE, sizeof(ClipRect),
                              (const void *)(uintptr_t)((i-6)*16));
        glVertexAttribDivisor(i, 1);
    }
    q->image_program=glCreateProgram();
    if (!q->image_program || !attach(q->image_program,GL_VERTEX_SHADER,image_vertex) ||
        !attach(q->image_program,GL_FRAGMENT_SHADER,image_fragment)) goto fail;
    glLinkProgram(q->image_program);
    glGetProgramiv(q->image_program,GL_LINK_STATUS,&ok);
    if (!ok) goto fail;
    glGenVertexArrays(1,&q->image_vao);
    glBindVertexArray(q->image_vao);
    for (GLuint i=0;i<3;i++) {
        glEnableVertexAttribArray(i);
        glVertexAttribDivisor(i,1);
    }
    q->canvas = glCreateProgram();
    if (!q->canvas || !attach(q->canvas, GL_VERTEX_SHADER, canvas_vertex) ||
        !attach(q->canvas, GL_FRAGMENT_SHADER, canvas_fragment)) goto fail;
    glLinkProgram(q->canvas);
    glGetProgramiv(q->canvas, GL_LINK_STATUS, &ok);
    if (!ok) goto fail;
    glGenVertexArrays(1, &q->canvas_vao);
    glBindVertexArray(q->canvas_vao);
    for (GLuint i=0; i<6; i++) {
        glBindBuffer(GL_ARRAY_BUFFER, i<4 ? q->instances : q->clips);
        glEnableVertexAttribArray(i);
        const void *offset = (const void *)(uintptr_t)((i%4)*16);
        if (i>0 && i<4) glVertexAttribIPointer(i, 4, GL_UNSIGNED_INT, 64, offset);
        else glVertexAttribPointer(i, 4, GL_FLOAT, GL_FALSE, i<4 ? 64 : 32, offset);
        glVertexAttribDivisor(i, 1);
    }
    glBindVertexArray(0);
    if (glGetError() == GL_NO_ERROR) return true;
fail:
    aurora_quads_destroy(q);
    return false;
}

bool aurora_canvas_draw(const AuroraQuads *q, const TriInst *tris, size_t nt,
                        const StrokeInst *strokes, size_t ns, const ClipRect *clips,
                        size_t nc, float width, float height, float scale) {
    if (!nt && !ns) return true;
    if ((nt && !tris) || (ns && !strokes) || (nc && !clips) ||
        nt>INT_MAX || ns>INT_MAX || nt>PTRDIFF_MAX/64 || ns>PTRDIFF_MAX/64) return false;
    glUseProgram(q->canvas);
    glUniform2f(glGetUniformLocation(q->canvas, "viewport"), width, height);
    glUniform1f(glGetUniformLocation(q->canvas, "scale"), scale);
    glBindVertexArray(q->canvas_vao);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    for (int pass=0; pass<2; ++pass) {
        size_t n = pass ? ns : nt;
        if (!n) continue;
        glBindBuffer(GL_ARRAY_BUFFER, q->clips);
        glBufferData(GL_ARRAY_BUFFER, n*sizeof(ClipRect), NULL, GL_STREAM_DRAW);
        ClipRect *m = glMapBufferRange(GL_ARRAY_BUFFER, 0, n*sizeof(ClipRect), GL_MAP_WRITE_BIT);
        if (!m) return false;
        for (size_t i=0; i<n; ++i) {
            uint32_t ix = pass ? strokes[i].meta[0] : tris[i].meta[0];
            if (!pass && ix != UINT32_MAX) ix &= 0xffff;
            if (ix != UINT32_MAX && ix >= nc) {
                glUnmapBuffer(GL_ARRAY_BUFFER);
                return false;
            }
            m[i] = ix == UINT32_MAX ? (ClipRect){0} : clips[ix];
        }
        if (!glUnmapBuffer(GL_ARRAY_BUFFER)) return false;
        glBindBuffer(GL_ARRAY_BUFFER, q->instances);
        glBufferData(GL_ARRAY_BUFFER, n*64, pass ? (const void *)strokes : (const void *)tris, GL_STREAM_DRAW);
        glUniform1i(glGetUniformLocation(q->canvas, "stroke"), pass);
        glDrawArraysInstanced(pass ? GL_TRIANGLE_STRIP : GL_TRIANGLES, 0, pass ? 4 : 3, n);
    }
    glBindVertexArray(0);
    glUseProgram(0);
    return glGetError()==GL_NO_ERROR;
}

bool aurora_quads_draw(const AuroraQuads *q, const QuadInst *items, size_t count,
                       const ClipRect *clips, size_t clip_count,
                       float width_pt, float height_pt, float scale) {
    if (!count) return true;
    if (!items || count > INT_MAX || count > PTRDIFF_MAX / sizeof *items ||
        !(width_pt > 0 && height_pt > 0 && scale > 0)) return false;
    // Fail the whole batch before drawing if it needs another shader.
    bool frost=false,indexed=false;
    for (size_t i = 0; i < count; ++i) {
        const QuadInst *item = &items[i];
        frost |= (item->flags&16u)!=0;
        indexed |= (item->flags&32u)!=0;
        if ((item->kind > 5 && (item->kind<65 || item->kind>72)) || (item->flags & 0x8au) ||
            ((item->flags & 32u) && (!clips || (item->flags >> 16) >= clip_count))) {
            fprintf(stderr, "unsupported quad %zu: kind=%u flags=%#x\n", i, item->kind, item->flags);
            return false;
        }
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D,q->backdrop);
    if (frost) {
        GLint viewport[4], fbo=0, encoding=GL_LINEAR;
        glGetIntegerv(GL_VIEWPORT,viewport);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&fbo);
        glGetFramebufferAttachmentParameteriv(GL_READ_FRAMEBUFFER,fbo?GL_COLOR_ATTACHMENT0:GL_BACK,
                                               GL_FRAMEBUFFER_ATTACHMENT_COLOR_ENCODING,&encoding);
        glCopyTexImage2D(GL_TEXTURE_2D,0,encoding==GL_SRGB?GL_SRGB8_ALPHA8:GL_RGBA8,
                         viewport[0],viewport[1],viewport[2],viewport[3],0);
    }
    glBindVertexArray(q->vao);
    // Plain batches use the clip inside QuadInst. Skip the parallel mask stream.
    if (indexed) {
        glEnableVertexAttribArray(6);
        glEnableVertexAttribArray(7);
        glBindBuffer(GL_ARRAY_BUFFER, q->clips);
        glBufferData(GL_ARRAY_BUFFER, count*sizeof(ClipRect), NULL, GL_STREAM_DRAW);
        ClipRect *masks = glMapBufferRange(GL_ARRAY_BUFFER, 0, count*sizeof(ClipRect),
                                            GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT);
        if (!masks) return false;
        for (size_t i=0; i<count; i++)
            masks[i] = items[i].flags & 32u ? clips[items[i].flags >> 16] : (ClipRect){0};
        if (!glUnmapBuffer(GL_ARRAY_BUFFER)) return false;
    } else {
        glDisableVertexAttribArray(6);
        glDisableVertexAttribArray(7);
    }
    glUseProgram(q->program);
    glUniform2f(q->viewport, width_pt, height_pt);
    glUniform1f(q->scale, scale);
    glBindBuffer(GL_ARRAY_BUFFER, q->instances);
    glBufferData(GL_ARRAY_BUFFER, count * sizeof *items, items, GL_STREAM_DRAW);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, (GLsizei)count);
    glBindVertexArray(0);
    glUseProgram(0);
    return glGetError() == GL_NO_ERROR;
}

#ifdef AURORA_APP
// Linux's shaper returns pixel positions, normalized UVs and point-space clips.
typedef struct { GlyphInst glyph; blood_f32x4 clip; } AtlasEntry;
struct AuroraText {
    IconCache *icons;
    UiText *fonts;
    GLuint atlas, program, vao, vbo;
    GlyphInst glyphs[4096];
    ClipRect clips[512];
    AtlasEntry batch[4096];
};

UiText *aurora_fonts(AuroraText *t) { return t->fonts; }

static const char glyph_vs[] =
    "#version 300 es\n"
    "layout(location=0) in vec2 pos;\n"
    "layout(location=1) in vec4 color;\n"
    "layout(location=2) in vec2 size;\n"
    "layout(location=3) in vec2 origin;\n"
    "layout(location=4) in vec2 extent;\n"
    "layout(location=5) in vec4 clip;\n"
    "uniform float scale;\n"
    "uniform vec2 viewport;\n"
    "flat out vec4 ink, bounds;\n"
    "out vec2 uv, pt;\n"
    "void main(){\n"
    " vec2 c=vec2(gl_VertexID&1,gl_VertexID>>1);\n"
    " vec2 px=pos+c*size; pt=px/scale; uv=origin+c*extent; ink=color; bounds=clip;\n"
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

unsigned aurora_evict_icon(AuroraText *t,const uint8_t *key,size_t len) {
    return icons_evict(t->icons,key,len);
}

void aurora_text_destroy(AuroraText *t) {
    if (!t) return;
    icons_free(t->icons);
    if (t->fonts) ui_text_destroy(t->fonts);
    glDeleteTextures(1, &t->atlas);
    glDeleteProgram(t->program);
    glDeleteVertexArrays(1, &t->vao);
    glDeleteBuffers(1, &t->vbo);
    free(t);
}

AuroraText *aurora_text_init(const AuroraQuads *renderer) {
    AuroraText *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->icons=icons_new(renderer);
    t->fonts = ui_text_create(2);
    if (t->fonts) aurora_bind_icons(t->fonts,t->icons);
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
                      const IconRun *icons, size_t icon_count, bool overlay, int band,
                      const uint8_t *bytes, size_t length, const ClipRect *table,
                      size_t table_len, int width, int height, float scale, bool light) {
    if (!count && !icon_count) return true;
    if (table_len > 512 || count > 512-table_len || icon_count>512-table_len-count) return false;
    ui_text_begin_frame(t->fonts);
    uint32_t clips = table_len;
    if (table_len) memcpy(t->clips, table, table_len * sizeof *table);
    uint32_t n=0;
    for (size_t i=0;i<icon_count;i++) {
        const IconRun *ic=icons+i;
        unsigned kind=ic->kind&UI_ICON_KIND_MASK;
        if (kind==UI_ICON_PREWARM || !ic->byte_len || (uint64_t)ic->byte_off+ic->byte_len>length ||
            ((ic->kind&UI_ICON_OVERLAY)!=0)!=overlay || ui_icon_band(ic)!=(unsigned)band) continue;
        const uint8_t *name=bytes+ic->byte_off;
        if (icons_draw(t->icons,ic,name,table,table_len,width/scale,height/scale,scale,light)) continue;
        const char *glyph=NULL;
        if (kind==UI_ICON_FILE) glyph=ui_icon_is_folder(name,ic->byte_len)?"■":"□";
        else if (kind==UI_ICON_SYMBOL && *name<128 && !ui_is_ascii_keycap(name,ic->byte_len))
            glyph=ui_lookup_symbol(name,ic->byte_len);
        float side=fminf(ic->rect[2],ic->rect[3]);
        if (!(side>1)) continue;
        float pt=kind==UI_ICON_SYMBOL && ic->size_milli ? fminf(side*0.95f,ic->size_milli/16.f) :
                 side*(kind==UI_ICON_EMOJI?0.65f:0.8f);
        TextRun tr={.rect=ic->rect,.clip=ic->clip,.byte_len=glyph?strlen(glyph):ic->byte_len,
                    .size_milli=(uint16_t)fminf(65535,pt*16+0.5f),
                    .align=1|UI_RUN_TRIM_CAP|(ic->kind&UI_ICON_CLIP_INDEX)};
        memcpy(tr.rgba,ic->rgba,4);
        if ((kind==UI_ICON_FILE || kind==UI_ICON_EMOJI || (ic->weight&UI_ICON_MULTICOLOR)) &&
            !(tr.rgba[0]|tr.rgba[1]|tr.rgba[2])) memset(tr.rgba,light?28:235,3);
        n+=ui_text_shape(t->fonts,&tr,1,glyph?(const uint8_t *)glyph:name,tr.byte_len,false,
                         t->glyphs,n,4096,t->clips,&clips,512,table_len);
    }
    n+=ui_text_shape_band(t->fonts,runs,count,bytes,length,overlay,
        t->glyphs,n,4096,t->clips,&clips,512,table_len,band);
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
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    for (uint32_t i=0;i<n;) {
        GlyphInst *g=&t->glyphs[i];
        if (!g->size[1]) {
            uint32_t gid;
            memcpy(&gid,&g->uv_pos,sizeof gid);
            if (!emoji_draw(t->icons,gid,g,t->batch[i].clip,width/scale,height/scale,scale)) return false;
            i++;
            continue;
        }
        uint32_t start=i;
        while (i<n && t->glyphs[i].size[1]) i++;
        glBindTexture(GL_TEXTURE_2D,t->atlas);
        glUseProgram(t->program);
        glUniform2f(glGetUniformLocation(t->program, "viewport"), width, height);
        glUniform1f(glGetUniformLocation(t->program, "scale"), scale);
        glBindVertexArray(t->vao);
        glBindBuffer(GL_ARRAY_BUFFER, t->vbo);
        glBufferData(GL_ARRAY_BUFFER,(i-start)*sizeof(AtlasEntry),t->batch+start,GL_STREAM_DRAW);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP,0,4,i-start);
    }
    glBindVertexArray(0);
    glUseProgram(0);
    return glGetError() == GL_NO_ERROR;
}
#endif
