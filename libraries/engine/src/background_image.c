#include "mm/background_image.h"

void mm_background_draw_colour(const MMMaskedBitmap *source, unsigned char *pixels, MMI32 pitch,
                               MMI32 width, MMI32 height, MMI32 left, MMI32 top)
{
    MMMaskedRect clip = {0, 0, 0, 0};
    clip.right = width;
    clip.bottom = height;
    mm_masked_blit8(source, mm_masked_native_big_endian(), pixels, pitch, height, left, top, &clip, NULL);
}

void mm_background_draw_depth(const MMDepthBitmap *source, void *pixels, MMI32 pitch, MMI32 width, MMI32 height)
{
    MMDepthRect clip = {0, 0, 0, 0};
    clip.right = width;
    clip.bottom = height;
    mm_depth_draw(source, pixels, pitch, height, 0, 0, &clip, NULL, 0);
}
