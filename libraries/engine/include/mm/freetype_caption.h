/* Licensed under the MIT License. */
#ifndef MM_FREETYPE_CAPTION_H
#define MM_FREETYPE_CAPTION_H
#include "caption_runs.h"
#include "file_font_host.h"
#include "text.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMCaptionFontHost MMCaptionFontHost;
typedef struct MMCaptionInstalledFonts
{
    void *context;
    const MMFileFontHost *(*get)(void *);
    void (*opened)(void *, int);
} MMCaptionInstalledFonts;

/* The host borrows the text provider and installed-font callbacks. Callbacks
 * are synchronous and must not throw. A null installed provider is allowed. */
MMCaptionFontHost *mm_caption_font_host_create(const MMTextHost *, const MMCaptionInstalledFonts *);
void mm_caption_font_host_destroy(MMCaptionFontHost *);
/* Replace the borrowed bundle catalog and clear the cached faces. */
void mm_caption_font_host_catalog(MMCaptionFontHost *, const MMFontSources *);
/* Services borrow the host on its owning thread and reset its memory status. */
MMCaptionFonts mm_caption_font_host_services(MMCaptionFontHost *);
int mm_caption_font_host_memory_failed(const MMCaptionFontHost *);
/* Render a transparent ANSI sample and transfer the mask on success. */
int mm_caption_font_host_sample(MMCaptionFontHost *, const MMCaptionStyle *, const char *, size_t,
                                MMCaptionMaskOwner *);

#ifdef __cplusplus
}
#endif
#endif
