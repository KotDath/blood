#include "icons.h"
#include "../ui_host_abi.h"
#include "../ui_clips.h"
#include "../ui_icons.h"
#include <ft2build.h>
#include FT_FREETYPE_H
#include <hb-ft.h>
#include <math.h>
#include <png.h>
#include <stdio.h>
#include <stdlib.h>

enum { CAP=32, KEY=128 };
typedef struct {
    uint8_t key[KEY];
    unsigned len,kind,id;
    float aspect;
} Entry;

struct IconCache {
    AuroraQuads images;
    Entry entries[CAP];
    unsigned next;
    FT_Library lib;
    FT_Face face;
    hb_font_t *font;
    bool tried;
};

IconCache *icons_new(const AuroraQuads *renderer) {
    IconCache *c=calloc(1,sizeof *c);
    if (c) {
        // Share the image pipeline, keeping icon IDs out of the application's slots.
        c->images.image_program=renderer->image_program;
        c->images.image_vao=renderer->image_vao;
        c->images.instances=renderer->instances;
    }
    return c;
}

unsigned icons_evict(IconCache *c,const uint8_t *key,size_t len) {
    unsigned removed=0;
    if (!c || (len && !key)) return 0;
    for (unsigned i=0;i<CAP;i++) {
        Entry *e=&c->entries[i];
        if (!e->len || (len && (e->len!=len || memcmp(e->key,key,len)))) continue;
        if (e->id) aurora_image_release(&c->images,e->id);
        *e=(Entry){0};
        removed++;
    }
    return removed;
}

void icons_free(IconCache *c) {
    if (!c) return;
    icons_evict(c,NULL,0);
    if (c->font) hb_font_destroy(c->font);
    if (c->face) FT_Done_Face(c->face);
    if (c->lib) FT_Done_FreeType(c->lib);
    free(c);
}

static void upload(IconCache *c,Entry *e,uint8_t *rgba,unsigned w,unsigned h) {
    e->id=aurora_image_upload(&c->images,0,rgba,4ull*w*h,w,h);
    e->aspect=(float)w/h;
    free(rgba);
}

#ifndef EMOJI_PATH
#define EMOJI_PATH "/usr/share/" AURORA_APP_ID "/NotoColorEmoji.ttf"
#endif

unsigned emoji_glyph(IconCache *c,const uint8_t *s,unsigned len) {
    if (!c || !len || len>KEY) return 0;
    if (!c->tried) {
        c->tried=true;
        if (FT_Init_FreeType(&c->lib)) return 0;
        if (FT_New_Face(c->lib,EMOJI_PATH,0,&c->face) &&
            FT_New_Face(c->lib,"/usr/share/fonts/noto/NotoColorEmoji.ttf",0,&c->face)) return 0;
        if (!FT_HAS_COLOR(c->face) || FT_Select_Size(c->face,0)) return 0;
        c->font=hb_ft_font_create_referenced(c->face);
    }
    if (!c->font) return 0;
    hb_buffer_t *b=hb_buffer_create();
    hb_buffer_add_utf8(b,(const char *)s,len,0,len);
    hb_buffer_guess_segment_properties(b);
    hb_shape(c->font,b,NULL,0);
    unsigned n=0;
    const hb_glyph_info_t *info=hb_buffer_get_glyph_infos(b,&n);
    unsigned gid=n==1 ? info[0].codepoint : 0;
    hb_buffer_destroy(b);
    // Keep normal font fallback if this strike cannot supply a color bitmap.
    if (!gid || FT_Load_Glyph(c->face,gid,FT_LOAD_COLOR|FT_LOAD_RENDER) ||
        c->face->glyph->bitmap.pixel_mode!=FT_PIXEL_MODE_BGRA) return 0;
    return gid;
}

static void emoji(IconCache *c,Entry *e,unsigned gid) {
    if (!gid || FT_Load_Glyph(c->face,gid,FT_LOAD_COLOR|FT_LOAD_RENDER)) return;
    const FT_Bitmap *bm=&c->face->glyph->bitmap;
    unsigned w=bm->width,h=bm->rows;
    if (bm->pixel_mode!=FT_PIXEL_MODE_BGRA || !w || !h || w>512 || h>512) return;
    uint8_t *rgba=malloc(4*w*h);
    if (!rgba) return;
    for (unsigned y=0;y<h;y++) {
        const uint8_t *row=bm->buffer+(ptrdiff_t)y*bm->pitch;
        for (unsigned x=0;x<w;x++) {
            const uint8_t *src=row+4*x;
            uint8_t *dst=rgba+4*(y*w+x);
            unsigned a=dst[3]=src[3];
            for (int j=0;j<3;j++) dst[j]=a ? (src[2-j]*255u+a/2)/a : 0;
        }
    }
    upload(c,e,rgba,w,h);
}

static const char *symbol(const Entry *e) {
    if (e->kind==UI_ICON_FILE)
        return ui_icon_is_folder(e->key,e->len) ? "file-folder" : "document";
    static const char *const names[][2]={
        {"folder","file-folder"},{"folder.fill","file-folder"},{"doc","document"},
        {"doc.text","document"},{"plus","add"},{"pencil","edit"},{"trash","delete"},
        {"magnifyingglass","search"},{"star","favorite"},{"star.fill","favorite-selected"},
        {"gear","settings"},{"xmark","close"},{"checkmark","accept"},{"arrow.left","back"},
        {"arrow.right","forward"},{"square.and.arrow.up","share"},{"heart","like"}
    };
    for (size_t i=0;i<sizeof names/sizeof names[0];i++)
        if (strlen(names[i][0])==e->len && !memcmp(e->key,names[i][0],e->len)) return names[i][1];
    return NULL;
}

static void theme(IconCache *c,Entry *e) {
    const char *name=symbol(e);
    if (!name) return;
    char path[256];
    snprintf(path,sizeof path,"/usr/share/themes/aurora-default/meegotouch/z2.0/icons/icon-m-%s.png",name);
    png_image img={.version=PNG_IMAGE_VERSION};
    if (!png_image_begin_read_from_file(&img,path)) return;
    img.format=PNG_FORMAT_RGBA;
    if (img.width<=512 && img.height<=512) {
        uint8_t *rgba=malloc(PNG_IMAGE_SIZE(img));
        if (rgba && png_image_finish_read(&img,NULL,rgba,0,NULL)) {
            for (unsigned i=0;i<img.width*img.height;i++) memset(rgba+4*i,255,3);
            upload(c,e,rgba,img.width,img.height);
        } else free(rgba);
    }
    png_image_free(&img);
}

// ImageInst stores IEEE half bits even on ARM compilers without _Float16.
static uint16_t half(float f) {
    uint32_t bits;
    memcpy(&bits,&f,4);
    return f<0.00006103515625f ? (uint16_t)lroundf(f*16777216.f) :
           (uint16_t)((bits-0x38000000u+4096)>>13);
}

bool icons_draw(IconCache *c,const IconRun *run,const uint8_t *key,
                const ClipRect *table,size_t count,float w,float h,float scale,bool light) {
    if (!c || !run->byte_len || run->byte_len>KEY) return false;
    unsigned kind=run->kind&UI_ICON_KIND_MASK;
    Entry *e=NULL;
    for (unsigned i=0;i<CAP;i++) {
        Entry *p=&c->entries[i];
        if (p->kind==kind && p->len==run->byte_len && !memcmp(p->key,key,p->len)) { e=p; break; }
    }
    if (!e) {
        e=&c->entries[c->next++%CAP];
        if (e->id) aurora_image_release(&c->images,e->id);
        *e=(Entry){.kind=kind,.len=run->byte_len};
        memcpy(e->key,key,e->len);
        if (kind==UI_ICON_EMOJI) emoji(c,e,emoji_glyph(c,key,e->len));
        else theme(c,e);
    }
    if (!e->id) return false;
    ImageInst m={.image=e->id,.uv={0,0,1,1},.clip=run->clip};
    if (run->kind&UI_ICON_CLIP_INDEX) {
        uint32_t ix;
        memcpy(&ix,&run->clip,4);
        if (ix>=count) return true;
        m.flags=32u|(ix<<16);
    }
    float side=fminf(run->rect[2],run->rect[3]);
    if (kind==UI_ICON_SYMBOL && run->size_milli) side=fminf(side,run->size_milli/16.f);
    float iw=side*fminf(1,e->aspect),ih=side*fminf(1,1/e->aspect);
    m.rect=(blood_f32x4){run->rect[0]+(run->rect[2]-iw)/2,run->rect[1]+(run->rect[3]-ih)/2,iw,ih};
    float a=run->rgba[3]/255.f;
    uint16_t tint[4]={0,0,0,half(a)};
    for (int i=0;i<3;i++) {
        float s=run->rgba[i]/255.f;
        if (kind==UI_ICON_EMOJI) s=1;
        else if (kind==UI_ICON_FILE || (run->weight&UI_ICON_MULTICOLOR)) s=light?.12f:.94f;
        tint[i]=half(a*(s<=.04045f?s/12.92f:powf((s+.055f)/1.055f,2.4f)));
    }
    memcpy(&m.tint,tint,sizeof tint);
    return aurora_images_draw(&c->images,&m,1,table,count,w,h,scale);
}

bool emoji_draw(IconCache *c,unsigned gid,const GlyphInst *g,blood_f32x4 clip,
                float width,float height,float scale) {
    // Text is keyed by glyph ID so cached shaping never borrows the source bytes.
    Entry *e=NULL;
    for (unsigned i=0;i<CAP;i++) {
        Entry *p=&c->entries[i];
        if (p->kind==4 && p->len==sizeof gid && !memcmp(p->key,&gid,sizeof gid)) { e=p; break; }
    }
    if (!e) {
        e=&c->entries[c->next++%CAP];
        if (e->id) aurora_image_release(&c->images,e->id);
        *e=(Entry){.kind=4,.len=sizeof gid};
        memcpy(e->key,&gid,sizeof gid);
        emoji(c,e,gid);
    }
    if (!e->id) return false;
    float w=g->size[0]/scale,h=w/e->aspect;
    ImageInst m={.image=e->id,.uv={0,0,1,1},.clip=clip,
        .rect={g->pos[0]/scale,g->pos[1]/scale-h/2,w,h}};
    for (int i=0;i<4;i++) m.tint[i]=g->color[3];
    return aurora_images_draw(&c->images,&m,1,NULL,0,width,height,scale);
}
