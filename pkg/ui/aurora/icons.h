#pragma once
#include "gles.h"

typedef struct IconCache IconCache;
void aurora_bind_icons(struct UiText *fonts,IconCache *cache);
unsigned emoji_glyph(IconCache *cache,const uint8_t *s,unsigned len);
bool emoji_draw(IconCache *cache,unsigned gid,const GlyphInst *glyph,blood_f32x4 clip,
                float width,float height,float scale);
IconCache *icons_new(const AuroraQuads *renderer);
void icons_free(IconCache *cache);
unsigned icons_evict(IconCache *cache,const uint8_t *key,size_t len);
bool icons_draw(IconCache *cache,const IconRun *run,const uint8_t *key,
                const ClipRect *table,size_t count,float w,float h,float scale,bool light);
