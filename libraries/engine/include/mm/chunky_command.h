/* Standalone command policy shared by Chomp and Movie Chomp. */
#ifndef MM_ENGINE_CHUNKY_COMMAND_H
#define MM_ENGINE_CHUNKY_COMMAND_H

#include "chunk_owner.h"
#include "file_sink.h"
#include "filename_path.h"
#include "text.h"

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
    const MMFilenamePathHost *paths;
    const MMTextHost *text;
    unsigned path_unit;
    int (*compile)(void *, MMFilenameValue *, MMFilenameValue *);
    MMChunkyCommandList list;
    void (*report)(void *, const char *);
    void (*archive_issue)(void *, int);
    const void *output_prefix;
    MMU32 output_prefix_size;
    const char *output_error;
} MMChunkyCommand;

/* Apply options in argument order. Convert ANSI arguments and own the
 * filenames for the duration of the command. The path provider uses native
 * units of width one or two. Compile borrows both registered paths. Returns
 * zero on success or one on failure. */
int mm_chunky_command(int argc, char *const argv[], const MMChunkyCommand *);

#ifdef __cplusplus
}
#endif
#endif
