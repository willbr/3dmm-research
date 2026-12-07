#ifndef MM_NICK_IMAGES_H
#define MM_NICK_IMAGES_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMNickPalette
{
    unsigned char rgb[256][3];
} MMNickPalette;

typedef struct MMNickImageMaps
{
    unsigned char material[256];
    unsigned char background[256];
} MMNickImageMaps;

typedef enum MMNickImageResult
{
    MM_NICK_IMAGE_OK,
    MM_NICK_IMAGE_TRUNCATED,
    MM_NICK_IMAGE_PLATFORM,
    MM_NICK_IMAGE_BASE_PALETTE,
    MM_NICK_IMAGE_BACKGROUND_PALETTE,
    MM_NICK_IMAGE_TEXTURE,
    MM_NICK_IMAGE_BITMAP_HEADER,
    MM_NICK_IMAGE_BITMAP_BOUNDS,
    MM_NICK_IMAGE_BITMAP_ROW,
    MM_NICK_IMAGE_BITMAP_TRUNCATED_RUN,
    MM_NICK_IMAGE_BITMAP_RUN,
    MM_NICK_IMAGE_BITMAP_TRAILING
} MMNickImageResult;

const char *mm_nick_image_error(MMNickImageResult);
MMNickImageResult mm_nick_windows_header(const unsigned char *, size_t);
MMNickImageResult mm_nick_base_palette(const unsigned char *, size_t, MMNickPalette *);
void mm_nick_image_maps(const MMNickPalette *source, const MMNickPalette *target, MMNickImageMaps *);
MMNickImageResult mm_nick_background_palette(unsigned char *, size_t, const MMNickPalette *);
MMNickImageResult mm_nick_texture(unsigned char *, size_t, const MMNickImageMaps *);
/* A malformed bitmap may be partially remapped. Discard the buffer on failure. */
MMNickImageResult mm_nick_bitmap(unsigned char *, size_t, const MMNickImageMaps *, int background);

#ifdef __cplusplus
}
#endif

#endif
