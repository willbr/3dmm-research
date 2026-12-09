#ifndef MM_NATIVE_CHUNKY_LISTING_H
#define MM_NATIVE_CHUNKY_LISTING_H

#include "chunky_decompile.h"
#include "file_sink.h"
#include "private_archive.h"
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMNativeListingOutput
{
    MMFileSink *file;
    FILE *stream; /* Used when the file sink has no named output. */
    FILE *diagnostics;
    void (*issue)(MMChunkyDecompileIssue);
} MMNativeListingOutput;

/* Borrow both sinks. Flush the standard stream after listing and latch any
 * output error on the file sink. The caller flushes and closes named files. */
int mm_native_chunky_list(MMChunkOwnerRead *, const MMPrivateArchiveProfile *, const MMNativeListingOutput *);
int mm_native_movie_list(MMChunkOwnerRead *, const MMPrivateArchiveProfile *, const MMNativeListingOutput *);

#ifdef __cplusplus
}
#endif
#endif
