#ifndef MARCUS_MOVIE_FONTS_H
#define MARCUS_MOVIE_FONTS_H

#include "mm/caption_runs.h"
#include "mm/content_vfs.h"
#include "mm/font_sources.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusBundledFonts MarcusBundledFonts;
typedef struct MarcusBundledFontError
{
    const char *message;
    char *member;
    int memory;
} MarcusBundledFontError;

/* Load all members in VFS order. Failure discards the staged catalogue.
 * An optional diagnostic starts zeroed and owns its member name. */
MarcusBundledFonts *marcus_bundled_fonts_open(const char *directory, MarcusBundledFontError *);
void marcus_bundled_fonts_close(MarcusBundledFonts *);
void marcus_bundled_font_error_clear(MarcusBundledFontError *);
const MMFontSources *marcus_bundled_fonts_sources(const MarcusBundledFonts *);
const MMVfs *marcus_bundled_fonts_mounts(const MarcusBundledFonts *);

typedef struct MarcusMovieFonts MarcusMovieFonts;
/* The returned owner supplies an installed-font fallback and, when the
 * directory is nonempty, the movie's bundled fonts. Services borrow it. */
MarcusMovieFonts *marcus_movie_fonts_open(const char *directory, MMCaptionFonts *);
void marcus_movie_fonts_close(MarcusMovieFonts *);

#ifdef __cplusplus
}
#endif
#endif
