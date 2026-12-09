/* Standalone command policy shared by Chomp and Movie Chomp. */
#ifndef MM_ENGINE_CHUNKY_COMMAND_H
#define MM_ENGINE_CHUNKY_COMMAND_H

#include "chunk_owner.h"
#include "file_sink.h"
#include "filename_value.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { MM_CHUNKY_COMMAND_SLASH = 1, MM_CHUNKY_COMMAND_MOVIE_OPTION = 2 };

/* Borrow the live reader and sink. An absent sink file selects stdout.
 * Mark sink->failed on a write error. */
typedef int (*MMChunkyCommandList)(void *, MMChunkOwnerRead *, MMFileSink *);

typedef struct MMChunkyCommand
{
    void *context;
    unsigned options;
    const MMChunkArchiveProfile *archive;
    MMFilenameValue *source, *destination;
    int (*build_path)(void *, MMFilenameValue *, const char *);
    int (*compile)(void *, const MMFilenameValue *, const MMFilenameValue *);
    MMChunkyCommandList list;
    void (*report)(void *, const char *);
    void (*archive_issue)(void *, int);
    const void *output_prefix;
    MMU32 output_prefix_size;
    const char *output_error;
} MMChunkyCommand;

/* Apply options in argument order. Build paths as they are encountered.
 * The native hosts own the filename storage and the compile/list adapters.
 * The driver owns the listing archive and any named output. Returns an exit
 * status of zero on success or one on failure. */
int mm_chunky_command(int argc, char *const argv[], const MMChunkyCommand *);

#ifdef __cplusplus
}
#endif
#endif
