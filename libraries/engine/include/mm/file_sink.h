#ifndef MM_FILE_SINK_H
#define MM_FILE_SINK_H

#include "block_owner.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMFileSink
{
    const MMBlockFileServices *files;
    const void *prefix;
    MMU32 prefix_size;
    void *file;
    MMU32 position;
    int failed;
} MMFileSink;

/* The provider and prefix are borrowed. The sink owns its current file. */
void mm_file_sink_init(MMFileSink *, const MMBlockFileServices *, const void *prefix, MMU32 prefix_size);
/* Retain a borrowed file, truncate it and start with the prefix. A null
 * file clears the sink. Setting the same file starts a fresh output. */
void mm_file_sink_set_file(MMFileSink *, void *file);
/* Create named output. A failed open leaves the current sink intact.
 * Once open, truncation and prefix failures latch the sink's error flag. */
int mm_file_sink_create(MMFileSink *, void *path, MMU32 flags);
/* Create temporary output on demand and advance only for successful writes.
 * The error flag remains set until the next file is installed. */
void mm_file_sink_write(MMFileSink *, const void *, MMU32 bytes);
/* Transfer the current file reference to the caller. */
void *mm_file_sink_take_file(MMFileSink *);

#ifdef __cplusplus
}
#endif
#endif
