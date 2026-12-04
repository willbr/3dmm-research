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

/* Borrow the copied request on the worker thread. Cancellation is checked
 * while enumerating, staging archives, or waiting for an isolated helper.
 * Null means no result could be constructed. These calls do not unwind. */
MarcusBrowserListing *marcus_browser_host_list(const MarcusBrowserListingRequest *, void *, MarcusBrowserCancelled *);
MarcusBrowserResult *marcus_browser_host_prepare(const MarcusBrowserMediaRequest *, void *, MarcusBrowserCancelled *);

#ifdef __cplusplus
}
#endif
#endif
