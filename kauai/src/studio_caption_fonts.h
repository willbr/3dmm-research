/* Licensed under the MIT License. */
#ifndef KAUAI_STUDIO_CAPTION_FONTS_H
#define KAUAI_STUDIO_CAPTION_FONTS_H
#include "mm/freetype_caption.h"

#ifdef __cplusplus
extern "C" {
#endif

const MMFileFontHost *mm_studio_file_font_host(void);
MMCaptionFontHost *mm_studio_caption_font_host_create(void);

#ifdef __cplusplus
}
#endif
#endif
