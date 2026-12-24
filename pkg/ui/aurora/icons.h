#pragma once
#include "gles.h"

typedef struct IconCache IconCache;
IconCache *icons_new(const AuroraQuads *renderer);
void icons_free(IconCache *cache);
unsigned icons_evict(IconCache *cache,const uint8_t *key,size_t len);
bool icons_draw(IconCache *cache,const IconRun *run,const uint8_t *key,
                const ClipRect *table,size_t count,float w,float h,float scale,bool light);
