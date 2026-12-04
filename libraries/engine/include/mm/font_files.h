/* Licensed under the MIT License. */
#ifndef MM_ENGINE_FONT_FILES_H
#define MM_ENGINE_FONT_FILES_H
#include "native_files.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Visit installed font paths in native lexical order, with each directory's
 * files before its subdirectories. Skip links encountered during enumeration.
 * Depth zero visits only the root. The maximum supported depth is 32.
 * Paths are borrowed for the duration of each callback. Return zero on a
 * directory error or rejected callback while continuing other visits. */
int mm_font_files_visit(const MMNativePathChar *root, unsigned depth,
                        int (*visit)(void *, const MMNativePathChar *), void *context);

#ifdef __cplusplus
}
#endif
#endif
