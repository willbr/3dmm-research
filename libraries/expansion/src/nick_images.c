/* Licensed under the MIT License. */
#include "nick_images.h"
#include <string.h>

enum
{
    FIRST_MATERIAL = 10,
    FIRST_SCENE_COLOUR = 156,
    AFTER_SCENE_COLOURS = 246,
    PALETTE_HEADER = 12,
    PALETTE_ENTRY = 4,
    BASE_COLOURS = 256,
    BACKGROUND_COLOURS = AFTER_SCENE_COLOURS - FIRST_MATERIAL,
    TEXTURE_HEADER = 20,
    BITMAP_HEADER = 28
};

static unsigned read16(const unsigned char *bytes)
{
    return bytes[0] | ((unsigned)bytes[1] << 8);
}

static MMU32 read32(const unsigned char *bytes)
{
    return read16(bytes) | ((MMU32)read16(bytes + 2) << 16);
}

int mm_nick_is_image_type(MMU32 type)
{
    return type == MM_NICK_PALETTE_CHUNK || type == MM_NICK_TEXTURE_CHUNK || type == MM_NICK_BITMAP_CHUNK;
}

const char *mm_nick_image_error(MMNickImageResult result)
{
    switch (result)
    {
    case MM_NICK_IMAGE_OK: return NULL;
    case MM_NICK_IMAGE_TRUNCATED: return "Truncated chunk header";
    case MM_NICK_IMAGE_PLATFORM: return "Unsupported chunk byte order or platform";
    case MM_NICK_IMAGE_BASE_PALETTE: return "Invalid base palette";
    case MM_NICK_IMAGE_BACKGROUND_PALETTE: return "Unsupported background palette";
    case MM_NICK_IMAGE_TEXTURE: return "Invalid indexed texture";
    case MM_NICK_IMAGE_BITMAP_HEADER: return "Invalid masked bitmap header";
    case MM_NICK_IMAGE_BITMAP_BOUNDS: return "Invalid masked bitmap bounds";
    case MM_NICK_IMAGE_BITMAP_ROW: return "Masked bitmap row extends beyond its chunk";
    case MM_NICK_IMAGE_BITMAP_TRUNCATED_RUN: return "Truncated masked bitmap run";
    case MM_NICK_IMAGE_BITMAP_RUN: return "Invalid masked bitmap run";
    case MM_NICK_IMAGE_BITMAP_TRAILING: return "Trailing masked bitmap data";
    }
    return "Invalid Nickelodeon image";
}

MMNickImageResult mm_nick_windows_header(const unsigned char *bytes, size_t size)
{
    if (size < 2)
        return MM_NICK_IMAGE_TRUNCATED;
    if (read16(bytes) != 1)
        return MM_NICK_IMAGE_PLATFORM;
    if (size < 4)
        return MM_NICK_IMAGE_TRUNCATED;
    return read16(bytes + 2) == 0x0303 ? MM_NICK_IMAGE_OK : MM_NICK_IMAGE_PLATFORM;
}

static int palette_layout(const unsigned char *bytes, size_t size, unsigned colours)
{
    return size == PALETTE_HEADER + PALETTE_ENTRY * colours &&
           read32(bytes + 4) == PALETTE_ENTRY && read32(bytes + 8) == colours;
}

MMNickImageResult mm_nick_base_palette(const unsigned char *bytes, size_t size, MMNickPalette *palette)
{
    unsigned i;
    MMNickImageResult status = mm_nick_windows_header(bytes, size);
    if (status != MM_NICK_IMAGE_OK)
        return status;
    if (!palette_layout(bytes, size, BASE_COLOURS))
        return MM_NICK_IMAGE_BASE_PALETTE;
    for (i = 0; i < BASE_COLOURS; ++i)
        memcpy(palette->rgb[i], bytes + PALETTE_HEADER + PALETTE_ENTRY * i, 3);
    return MM_NICK_IMAGE_OK;
}

void mm_nick_image_maps(const MMNickPalette *source, const MMNickPalette *target, MMNickImageMaps *maps)
{
    MMNickPalette editor = *target;
    unsigned i, j, c;

    /* Derive Pencil's three working palette differences from the disc colours. */
    ++editor.rgb[11][2];
    memcpy(editor.rgb[12], source->rgb[12], 3);
    --editor.rgb[21][2];

    maps->material[0] = 0;
    for (i = 1; i < BASE_COLOURS; ++i)
    {
        MMU32 minimum = ~(MMU32)0;
        for (j = FIRST_MATERIAL; j < FIRST_SCENE_COLOUR; ++j)
        {
            MMU32 distance = 0;
            for (c = 0; c < 3; ++c)
            {
                MMI32 delta = (MMI32)source->rgb[i][c] - editor.rgb[j][c];
                distance += (MMU32)(delta * delta);
            }
            if (distance < minimum)
            {
                minimum = distance;
                maps->material[i] = (unsigned char)j;
            }
        }
    }
    memcpy(maps->background, maps->material, sizeof(maps->material));
    for (i = FIRST_SCENE_COLOUR; i < AFTER_SCENE_COLOURS; ++i)
        maps->background[i] = (unsigned char)i;
}

MMNickImageResult mm_nick_background_palette(unsigned char *bytes, size_t size, const MMNickPalette *palette)
{
    unsigned i;
    MMNickImageResult status = mm_nick_windows_header(bytes, size);
    if (status != MM_NICK_IMAGE_OK)
        return status;
    if (!palette_layout(bytes, size, BACKGROUND_COLOURS))
        return MM_NICK_IMAGE_BACKGROUND_PALETTE;
    for (i = FIRST_MATERIAL; i < FIRST_SCENE_COLOUR; ++i)
        memcpy(bytes + PALETTE_HEADER + PALETTE_ENTRY * (i - FIRST_MATERIAL), palette->rgb[i], 3);
    return MM_NICK_IMAGE_OK;
}

MMNickImageResult mm_nick_texture(unsigned char *bytes, size_t size, const MMNickImageMaps *maps)
{
    unsigned stride, width, height, x, y;
    unsigned char *row;
    MMNickImageResult status = mm_nick_windows_header(bytes, size);
    if (status != MM_NICK_IMAGE_OK)
        return status;
    if (size < 16)
        return MM_NICK_IMAGE_TRUNCATED;
    stride = read16(bytes + 4);
    width = read16(bytes + 12);
    height = read16(bytes + 14);
    if (size < TEXTURE_HEADER || bytes[6] != 3 || !width || !height || stride < width ||
        size - TEXTURE_HEADER != (MMU32)stride * height)
        return MM_NICK_IMAGE_TEXTURE;
    row = bytes + TEXTURE_HEADER;
    for (y = 0; y < height; ++y, row += stride)
        for (x = 0; x < width; ++x)
            row[x] = maps->material[row[x]];
    return MM_NICK_IMAGE_OK;
}

static int rectangle_extent(const unsigned char *start, const unsigned char *end, size_t *extent)
{
    /* Flip the sign bit to order signed wire coordinates as unsigned values. */
    MMU32 first = read32(start) ^ 0x80000000UL;
    MMU32 last = read32(end) ^ 0x80000000UL;
    if (last < first || last - first > 32767)
        return 0;
    *extent = (size_t)(last - first);
    return 1;
}

MMNickImageResult mm_nick_bitmap(unsigned char *bytes, size_t size, const MMNickImageMaps *maps, int background)
{
    size_t width, height, cursor, row;
    int constant_fill;
    const unsigned char *mapping = background ? maps->background : maps->material;
    MMNickImageResult status = mm_nick_windows_header(bytes, size);
    if (status != MM_NICK_IMAGE_OK)
        return status;
    if (size < BITMAP_HEADER || read32(bytes + 24) != size || bytes[4] > 1)
        return MM_NICK_IMAGE_BITMAP_HEADER;
    if (!rectangle_extent(bytes + 8, bytes + 16, &width) ||
        !rectangle_extent(bytes + 12, bytes + 20, &height) || height > (size - BITMAP_HEADER) / 2)
        return MM_NICK_IMAGE_BITMAP_BOUNDS;

    constant_fill = bytes[4];
    if (constant_fill)
        bytes[5] = mapping[bytes[5]];
    cursor = BITMAP_HEADER + 2 * height;
    for (row = 0; row < height; ++row)
    {
        unsigned row_size = read16(bytes + BITMAP_HEADER + 2 * row);
        size_t row_end, x = 0;
        if (row_size > size - cursor)
            return MM_NICK_IMAGE_BITMAP_ROW;
        row_end = cursor + row_size;
        while (cursor < row_end)
        {
            unsigned count, pixel;
            if (row_end - cursor < 2)
                return MM_NICK_IMAGE_BITMAP_TRUNCATED_RUN;
            x += bytes[cursor++];
            count = bytes[cursor++];
            x += count;
            if (x > width || (!constant_fill && count > row_end - cursor))
                return MM_NICK_IMAGE_BITMAP_RUN;
            if (!constant_fill)
                for (pixel = 0; pixel < count; ++pixel, ++cursor)
                    bytes[cursor] = mapping[bytes[cursor]];
        }
    }
    return cursor == size ? MM_NICK_IMAGE_OK : MM_NICK_IMAGE_BITMAP_TRAILING;
}
