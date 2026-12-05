/* Licensed under the MIT License. */
#ifndef MM_ENGINE_FONT_SFNT_H
#define MM_ENGINE_FONT_SFNT_H

#include "types.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MM_FONT_SFNT_READ_ERROR ((MMU32)0xffffffffUL)

typedef struct MMFontSfntHost
{
    void *context;
    /* A null tag reads the selected face's directory. A null destination
     * queries the length of a named table. Tags use their four on-disk bytes.
     * A read returns the byte count, or MM_FONT_SFNT_READ_ERROR on failure. */
    MMU32 (*read)(void *, const unsigned char *tag, unsigned char *destination, MMU32 bytes);
    /* Resize the output storage while retaining its existing prefix. */
    unsigned char *(*resize)(void *, size_t bytes);
} MMFontSfntHost;

/* Rebuild one selected face as a standalone SFNT. The source remains stable
 * for the call. The host discards its staging buffer on failure. Callbacks
 * must not throw. */
int mm_font_sfnt_rebuild(const MMFontSfntHost *);

#ifdef __cplusplus
}
#endif
#endif
