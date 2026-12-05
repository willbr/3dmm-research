/* Licensed under the MIT License. */
#include "studio_font_host.h"
#ifdef KAUAI_FONT_HOST_FREETYPE
#include "studio_caption_fonts.h"
#include "mm/native_text.h"
#endif
#ifdef KAUAI_FONT_HOST_GDI
#include "font_gdi_raster.h"
#include <stdlib.h>
#include <string.h>
#endif

/* Studio graphics and caption font opens are owned by the UI thread. */
static MMStudioFontStats stats;

static void increment(MMRuntimeCounter *counter)
{
    if (++counter->low == 0)
        ++counter->high;
}

MMStudioFontProvider mm_studio_font_provider(void)
{
#ifdef KAUAI_FONT_HOST_FREETYPE
#ifdef KAUAI_FONT_HOST_GDI
    const char *name = getenv("KAUAI_FONT_PROVIDER");
    if (name && strcmp(name, "gdi") == 0)
        return MM_STUDIO_FONT_GDI;
#endif
    return MM_STUDIO_FONT_FREETYPE;
#elif defined(KAUAI_FONT_HOST_GDI)
    return MM_STUDIO_FONT_GDI;
#else
    return MM_STUDIO_FONT_NONE;
#endif
}

const char *mm_studio_font_provider_name(void)
{
    switch (mm_studio_font_provider())
    {
    case MM_STUDIO_FONT_FREETYPE: return "freetype";
    case MM_STUDIO_FONT_GDI: return "gdi";
    default: return "none";
    }
}

MMStudioFontStats mm_studio_font_stats(void)
{
    return stats;
}

void mm_studio_font_note_native_text(int measurement)
{
    if (mm_studio_font_provider() == MM_STUDIO_FONT_FREETYPE)
        increment(measurement ? &stats.native_measurements : &stats.native_draws);
}

void mm_studio_font_note_enumeration(int portable)
{
    increment(portable ? &stats.portable_enumerations : &stats.native_enumerations);
}

#ifdef KAUAI_FONT_HOST_FREETYPE
static void record_portable_face(int opened)
{
    increment(opened ? &stats.portable : &stats.fallback);
}

MMFontFace *mm_studio_font_open_file(const MMFileFontHost *host, MMFontText family, MMI32 pixels,
                                      int bold, int italic, int underline)
{
    const MMTextHost *text = mm_native_text_host();
    MMFreeTypeFace *face = mm_freetype_host_open(host, text, &family, pixels, bold, italic);
    return mm_freetype_bind_face(face, text, underline);
}

static const MMFileFontHost *caption_file_fonts(void *context)
{
    (void)context;
    return mm_studio_file_font_host();
}

static void caption_font_opened(void *context, int opened)
{
    (void)context;
    record_portable_face(opened);
}

MMCaptionFontHost *mm_studio_caption_font_host_create(void)
{
    const MMCaptionInstalledFonts installed = {NULL, caption_file_fonts, caption_font_opened};
    return mm_caption_font_host_create(mm_native_text_host(), &installed);
}
#endif

MMFontFace *mm_studio_font_open(MMFontText family, MMI32 pixels, int bold, int italic, int underline)
{
#ifdef KAUAI_FONT_HOST_FREETYPE
    MMFontFace *face = mm_studio_font_open_file(mm_studio_file_font_host(), family, pixels, bold, italic, underline);
    record_portable_face(face != NULL);
    return face;
#else
    (void)family;
    (void)pixels;
    (void)bold;
    (void)italic;
    (void)underline;
    return NULL;
#endif
}

int mm_studio_font_build_list(MMStringTable *table, MMStringCompare compare, MMU32 *system_index)
{
#ifdef KAUAI_FONT_HOST_FREETYPE
    return mm_freetype_host_font_list(mm_studio_file_font_host(), mm_native_text_host(), table, compare, system_index);
#else
    (void)table;
    (void)compare;
    (void)system_index;
    return 0;
#endif
}

#ifdef KAUAI_FONT_HOST_GDI
MMFontFace *mm_studio_font_open_native(void *native_font)
{
    increment(&stats.native_bootstraps);
#ifdef KAUAI_FONT_HOST_GDI_FREETYPE
    if (mm_studio_font_provider() == MM_STUDIO_FONT_FREETYPE)
    {
        int underline = 0;
        MMFreeTypeFace *native = mm_freetype_open_gdi_font(native_font, &underline);
        MMFontFace *face = mm_freetype_bind_face(native, mm_native_text_host(), underline);
        record_portable_face(face != NULL);
        if (face)
            return face;
    }
#endif
    increment(&stats.native);
    return mm_gdi_face_open(native_font);
}
#endif
