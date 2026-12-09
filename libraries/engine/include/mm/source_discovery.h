/* Source discovery converted from engine tagman.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_SOURCE_DISCOVERY_H
#define MM_ENGINE_SOURCE_DISCOVERY_H
#include "filename_path.h"
#include "source.h"
#include "source_names.h"
#ifdef __cplusplus
extern "C"
{
#endif
    typedef struct MMSourceDiscovery
    {
        void *context;
        const MMFilenamePathHost *paths;
        int (*access)(void *, MMI32 sid, const MMFilenameValue *output);
        int (*begin_drives)(void *);
        int (*next_drive)(void *, const MMFilenameValue *directory, int *floppy);
        void (*media_errors)(void *, int suppress);
    } MMSourceDiscovery;
    /* Local tries long then short on one root candidate. Media never searches after
     * a known-path miss, skips floppy drives, and tries short then long per drive.
     * Failed descent uses the same candidate for fallback, as in legacy Filename.
     * The local access provider may update output directly. Media stages its
     * result and publishes only on a successful change. Source names and paths
     * use one matching filename profile. The path host copies C-owned views.
     * Callbacks borrow views synchronously. Optional media_errors runs around
     * each media existence probe, in balanced suppress/restore pairs. */
    int mm_source_discover_local(MMSourceNames *, MMI32 sid, const MMFilenameValue *root,
                                 const MMFilenameValue *output, const MMSourceDiscovery *, int *exists);
    int mm_source_discover_media(MMSourceNames *, MMI32 sid, const MMFilenameValue *output,
                                 const MMSourceDiscovery *, int *changed);
#ifdef __cplusplus
}
#endif
#endif
