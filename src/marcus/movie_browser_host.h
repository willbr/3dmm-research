#ifndef MARCUS_MOVIE_BROWSER_HOST_H
#define MARCUS_MOVIE_BROWSER_HOST_H

#include "movie_browser_worker.h"
#include "movie_input.h"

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

/* Pass an empty output. An ordinary movie leaves it empty, and a VMM
 * publishes a lease only after closing the complete inner movie. */
int marcus_browser_stage_preview_bundle(const char *path, void *, MarcusBrowserCancelled *, MarcusFileLease **);

#ifdef __cplusplus
}
#endif
#endif
