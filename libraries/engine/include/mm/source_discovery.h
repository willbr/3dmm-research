/* Source discovery converted from engine tagman.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_SOURCE_DISCOVERY_H
#define MM_ENGINE_SOURCE_DISCOVERY_H
#include "source.h"
#include "source_names.h"
#ifdef __cplusplus
extern "C"
{
#endif
    typedef struct MMSourceDiscovery
    {
        void *context;
        const MMFilenameEnumHost *filesystem;
        MMU32 floppy_mask;
        int (*access)(void *, MMI32 sid, const MMFilenameValue *output);
        void (*media_errors)(void *, int suppress);
    } MMSourceDiscovery;
    /* Local tries long then short on one root candidate. Media never searches after
     * a known-path miss, skips floppy drives, and tries short then long per drive.
     * Failed descent uses the same candidate for fallback, as in legacy Filename.
     * The filesystem provides the root mask, native paths, and volume kinds.
     * The local access provider may update output directly. Media stages its
     * result and publishes only on a successful change. Source names and paths
     * use one matching filename profile. The path host copies C-owned views.
     * Callbacks borrow views synchronously. Optional media_errors runs around
     * each media existence probe, in balanced suppress/restore pairs. */
    int mm_source_discover_local(MMSourceNames *, MMI32 sid, const MMFilenameValue *root,
                                 const MMFilenameValue *output, const MMSourceDiscovery *, int *exists);
    int mm_source_discover_media(MMSourceNames *, MMI32 sid, const MMFilenameValue *output,
                                 const MMSourceDiscovery *, int *changed);

    struct MMTag;
    typedef struct MMMissingSourceRequest
    {
        MMI32 sid;
        const void *title, *folder;
        MMU32 title_count, folder_count;
        const MMFilenameValue *content_root;
        const struct MMTag *asset;
        int disabled;
    } MMMissingSourceRequest;
    enum { MM_SOURCE_PROMPT_NO_NAME, MM_SOURCE_PROMPT_CANCEL, MM_SOURCE_PROMPT_RETRY };
    /* Query access only for a named source. The prompt borrows a stable
     * snapshot of both aliases in native units and may update the catalogue.
     * Root and optional asset are borrowed for the prompt. Nonzero requests
     * a retry. The caller owns any invalid-SID diagnostic. */
    int mm_source_prompt(MMSourceNames *, MMI32 sid, const MMFilenameValue *content_root, const struct MMTag *asset,
                         int (*access)(void *, MMI32), int (*prompt)(void *, const MMMissingSourceRequest *),
                         void *context);
#ifdef __cplusplus
}
#endif
#endif
