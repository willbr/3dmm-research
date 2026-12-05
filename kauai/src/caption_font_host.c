/* Licensed under the MIT License. */
#include "mm/freetype_caption.h"
#include "mm/caption_faces.h"
#include "mm/freetype_face.h"
#include <stdlib.h>
#include <string.h>

struct MMCaptionFontHost
{
    MMCaptionFaces cache;
    const MMFontSources *bundle;
    const MMTextHost *text;
    MMCaptionInstalledFonts installed;
    MMFreeTypeFace *face;
    int underline, memory_failed;
};

MMCaptionFontHost *mm_caption_font_host_create(const MMTextHost *text, const MMCaptionInstalledFonts *installed)
{
    MMCaptionFontHost *host = calloc(1, sizeof(*host));
    if (host)
    {
        host->text = text;
        if (installed)
            host->installed = *installed;
    }
    return host;
}

void mm_caption_font_host_destroy(MMCaptionFontHost *host)
{
    if (host)
        mm_caption_faces_clear(&host->cache);
    free(host);
}

void mm_caption_font_host_catalog(MMCaptionFontHost *host, const MMFontSources *bundle)
{
    mm_caption_faces_clear(&host->cache);
    host->face = NULL;
    host->bundle = bundle;
}

static MMFreeTypeFace *open_face(const MMFontSource *source, const MMCaptionFaceOptions *options)
{
    MMFreeTypeRequest request = {0};
    request.pixels = options->pixels;
    request.bitmap_scale = 1;
    request.bold = options->bold;
    request.italic = options->italic;
    request.monochrome = request.legacy_cell = 1;
    return mm_freetype_open_source(source, &request);
}

static int bundled_face(void *context, const MMCaptionFont *name, const MMCaptionFaceOptions *options, void **out)
{
    const MMCaptionFontHost *host = context;
    const MMFontCatalogSource catalog = mm_font_sources_catalog(host->bundle);
    size_t index;
    if (!mm_font_catalog_select(&catalog, name->name, name->length, options->pixels, options->bold, options->italic,
                                &index))
        return MM_CAPTION_FACE_MISSING;
    *out = open_face(&host->bundle->faces[index], options);
    return *out ? MM_CAPTION_FACE_READY : MM_CAPTION_FACE_FAILED;
}

typedef struct CaptionFamilyName
{
    char *bytes;
    size_t length, capacity;
    char scratch[128];
} CaptionFamilyName;

static int append_name(void *context, const char *bytes, size_t count)
{
    CaptionFamilyName *name = context;
    size_t capacity;
    char *grown;
    if (count > (size_t)-1 - name->length)
        return 0;
    if (count > name->capacity - name->length)
    {
        capacity = name->capacity <= (size_t)-1 / 2 ? name->capacity * 2 : name->length + count;
        if (capacity < name->length + count)
            capacity = name->length + count;
        if (name->bytes == name->scratch)
        {
            grown = malloc(capacity);
            if (grown)
                memcpy(grown, name->scratch, name->length);
        }
        else
            grown = realloc(name->bytes, capacity);
        if (!grown)
            return 0;
        name->bytes = grown;
        name->capacity = capacity;
    }
    memcpy(name->bytes + name->length, bytes, count);
    name->length += count;
    return 1;
}

static int installed_face(void *context, const void *name, size_t length, int utf16,
                           const MMCaptionFaceOptions *options, void **out)
{
    const MMCaptionFontHost *host = context;
    const MMFileFontHost *installed = host->installed.get ? host->installed.get(host->installed.context) : NULL;
    MMFreeTypeFace *face = NULL;
    const MMFontSource *source;
    CaptionFamilyName family;
    family.bytes = family.scratch;
    family.length = 0;
    family.capacity = sizeof(family.scratch);
    if (installed && mm_text_host_to_utf8(host->text, name, length, utf16 ? 2 : 1, 1, &family, append_name))
    {
        source = mm_file_font_host_find(installed, family.bytes, family.length, options->pixels,
                                       options->bold, options->italic);
        face = open_face(source, options);
    }
    if (family.bytes != family.scratch)
        free(family.bytes);
    if (host->installed.opened)
        host->installed.opened(host->installed.context, face != NULL);
    *out = face;
    return face ? MM_CAPTION_FACE_READY : MM_CAPTION_FACE_MISSING;
}

static void release_face(void *face)
{
    mm_freetype_close(face);
}

static MMFreeTypeFace *choose_face(MMCaptionFontHost *host, const MMCaptionStyle *style)
{
    const size_t previous_count = host->cache.count;
    MMCaptionFaceServices services;
    void *face = NULL;
    int status;
    services.context = host;
    services.bundled = host->bundle ? bundled_face : NULL;
    services.installed = installed_face;
    services.release = release_face;
    status = mm_caption_face_get(&host->cache, style, &services, &face);
    if (host->cache.count < previous_count)
        host->face = NULL;
    if (status == MM_CAPTION_FACE_MEMORY)
        host->memory_failed = 1;
    return face;
}

static int select_face(void *context, const MMCaptionStyle *style)
{
    MMCaptionFontHost *host = context;
    host->face = choose_face(host, style);
    host->underline = (style->flags & 4) != 0;
    return host->face != NULL;
}

static int measure_text(void *context, const unsigned short *chars, MMI32 count, MMCaptionMetrics *out)
{
    MMCaptionFontHost *host = context;
    MMFreeTypeText text;
    MMFreeTypeMetrics metrics;
    if (!host->face || count < 0)
        return 0;
    text.data = chars;
    text.count = (size_t)count;
    text.unit = 2;
    if (!mm_freetype_measure(host->face, host->text, &text, &metrics))
        return 0;
    out->advance = metrics.advance;
    out->ascent = metrics.cell.ascent;
    out->cell_height = metrics.cell.cell_height;
    out->leading = metrics.cell.leading;
    return 1;
}

static int allocate_planes(void *context, size_t size, int opaque, MMGlyphPlanes *planes)
{
    MMCaptionMaskOwner *mask = context;
    const size_t count = opaque ? 2 : 1;
    unsigned char *bytes;
    if (size > (size_t)-1 / count)
        return 0;
    bytes = calloc(count, size);
    if (!bytes)
        return 0;
    planes->coverage = bytes;
    planes->background = opaque ? bytes + size : NULL;
    mask->bytes = size * count;
    mask->owner = bytes;
    mask->release = free;
    mask->raster.ink = planes->coverage;
    mask->raster.paper = planes->background;
    return 1;
}

static int render_text(MMCaptionFontHost *host, MMFreeTypeFace *face, int underline, const MMFreeTypeText *text,
                       int opaque, MMCaptionMaskOwner *out)
{
    MMCaptionMaskOwner mask = {0};
    MMGlyphBounds bounds;
    if (!face || !mm_freetype_rasterize(face, host->text, text, opaque, underline, &bounds, &mask, allocate_planes))
    {
        free(mask.owner);
        return 0;
    }
    mask.raster.geometry.left = bounds.left;
    mask.raster.geometry.top = bounds.top;
    mask.raster.geometry.width = mask.raster.geometry.pitch = bounds.width;
    mask.raster.geometry.height = bounds.height;
    mask.raster.density = 1.0f;
    *out = mask;
    return 1;
}

static int raster_text(void *context, const unsigned short *chars, MMI32 count, MMCaptionMaskOwner *out)
{
    MMCaptionFontHost *host = context;
    MMFreeTypeText text;
    if (count < 0)
        return 0;
    text.data = chars;
    text.count = (size_t)count;
    text.unit = 2;
    return render_text(host, host->face, host->underline, &text, 1, out);
}

MMCaptionFonts mm_caption_font_host_services(MMCaptionFontHost *host)
{
    MMCaptionFonts services = {0};
    host->memory_failed = 0;
    services.context = host;
    services.face = select_face;
    services.measure = measure_text;
    services.mask = raster_text;
    return services;
}

int mm_caption_font_host_memory_failed(const MMCaptionFontHost *host)
{
    return host->memory_failed;
}

int mm_caption_font_host_sample(MMCaptionFontHost *host, const MMCaptionStyle *style, const char *bytes, size_t count,
                                MMCaptionMaskOwner *out)
{
    MMFreeTypeText text;
    host->memory_failed = 0;
    text.data = bytes;
    text.count = count;
    text.unit = 1;
    return render_text(host, choose_face(host, style), (style->flags & 4) != 0, &text, 0, out);
}
