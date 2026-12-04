#ifndef MARCUS_MOVIE_BROWSER_HOST_H
#define MARCUS_MOVIE_BROWSER_HOST_H

#include "movie_browser_worker.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusBrowserListingRequest
{
    char *path;
    MarcusBrowserRecent *recents;
    int count;
} MarcusBrowserListingRequest;

typedef struct MarcusBrowserMediaRequest
{
    char *path, *member, *resources, *content;
    int row, operation, entry;
} MarcusBrowserMediaRequest;

typedef int MarcusBrowserCancelled(void *);

/* Borrow the copied request on the worker thread. Null means no result
 * could be constructed. These calls do not unwind. */
MarcusBrowserListing *marcus_browser_read_listing(const MarcusBrowserListingRequest *, void *, MarcusBrowserCancelled *);
MarcusBrowserResult *marcus_browser_prepare_media(const MarcusBrowserMediaRequest *, void *, MarcusBrowserCancelled *);

typedef struct MarcusBrowserDirectoryEntry
{
    const char *path, *basename;
    const void *native;
    int directory;
} MarcusBrowserDirectoryEntry;

/* Entries and native metadata are borrowed for the visit. Returning 0
 * stops enumeration successfully. Filesystem failures report an SDL error. */
typedef int MarcusBrowserDirectoryVisit(void *, const MarcusBrowserDirectoryEntry *);
int marcus_browser_host_directory(const char *path, void *, MarcusBrowserDirectoryVisit *);
void marcus_browser_host_metadata(const MarcusBrowserDirectoryEntry *, MarcusBrowserFile *);
int marcus_browser_host_is_directory(const char *path); /* -1 on error */
double marcus_browser_host_file_size(const char *path); /* 0 if unavailable */
int marcus_browser_host_open_input(MarcusMovieInput *, const char *path, void *, MarcusBrowserCancelled *);

typedef struct MarcusBrowserMovieFile
{
    const char *path, *fonts;
    void *lease;
    void (*release)(void *);
} MarcusBrowserMovieFile;

/* File views borrow the lease. The bundle adapter leaves an empty output
 * for an ordinary movie. Failures report an SDL error. */
int marcus_browser_host_materialize(MarcusMovieInput *, int entry, void *, MarcusBrowserCancelled *, MarcusBrowserMovieFile *);
int marcus_browser_host_preview_bundle(const MarcusBrowserMovieFile *, void *, MarcusBrowserCancelled *, MarcusBrowserMovieFile *);
void marcus_browser_host_keep_prepared(MarcusMovieInput *, const MarcusBrowserMovieFile *);

#ifdef __cplusplus
}
#endif
#endif
