#ifndef MM_CAPTION_FONT_HOST_H
#define MM_CAPTION_FONT_HOST_H

#include "mm/caption_runs.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMCaptionFontHost MMCaptionFontHost;

MMCaptionFontHost *mm_caption_font_host_create(void);
void mm_caption_font_host_destroy(MMCaptionFontHost *);
/* Services borrow the provider on its owning thread. */
MMCaptionFonts mm_caption_font_host_services(MMCaptionFontHost *);

#ifdef __cplusplus
}

namespace KauaiFonts
{
class Face;
class FontCatalog;
}
void mm_caption_font_host_catalog(MMCaptionFontHost *, KauaiFonts::FontCatalog *);
KauaiFonts::Face *mm_caption_font_host_face(MMCaptionFontHost *, const MMCaptionStyle &);
void mm_caption_font_host_check(const MMCaptionFontHost *);
#endif

#endif
