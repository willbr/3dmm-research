#ifndef MARCUS_MOVIE_FONTS_H
#define MARCUS_MOVIE_FONTS_H

#include "mm/caption_runs.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusMovieFonts MarcusMovieFonts;
/* The returned owner supplies an installed-font fallback and, when the
 * directory is nonempty, the movie's bundled fonts. Services borrow it. */
MarcusMovieFonts *marcus_movie_fonts_open(const char *directory, MMCaptionFonts *);
void marcus_movie_fonts_close(MarcusMovieFonts *);

#ifdef __cplusplus
}
#endif
#endif
