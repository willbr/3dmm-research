/* Source discovery converted from engine tagman.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_SOURCE_DISCOVERY_H
#define MM_ENGINE_SOURCE_DISCOVERY_H
#include "filename_case.h"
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

    typedef enum MMSourceProductPath
    {
        MM_SOURCE_PRODUCT_FOUND, MM_SOURCE_PRODUCT_NO_DIRECTORY, MM_SOURCE_PRODUCT_NO_CHUNK
    } MMSourceProductPath;

    /* Try the long then short leaf in one directory. A null short leaf
     * requests a single probe. Leave the final attempted filename on a miss
     * so the host can report it. */
    int mm_source_product_chunk(const MMFilenameValue *directory, const MMStringValue *long_name,
                                const MMStringValue *short_name, MMI32 type, const MMFilenameCaseHost *,
                                const MMFilenameValue *output);
    /* Keep the first directory that exists, then probe its product chunk.
     * A marker uses its fixed leaf and inferred type in place of either
     * product name. On missing directory, output holds the root for the
     * host's prompt. On missing chunk, output is nil. */
    MMSourceProductPath mm_source_discover_product(const MMFilenameValue *root, const MMStringValue *long_name,
        const MMStringValue *short_name, MMI32 type, const MMStringValue *marker, const MMFilenameCaseHost *,
        const MMFilenameValue *directory);

    typedef struct MMSourceRootSearch
    {
        const MMFilenameValue *current, *executable;
        const MMStringValue *product_title, *product_folder;
        /* Optional installed parents, in host order after executable and cwd. */
        const MMStringValue *installed[2];
    } MMSourceRootSearch;

    typedef struct MMSourceRootMedia
    {
        void *context;
        int (*requested_iso)(void *);
        /* Fill the engine's counted native path on success. Return one for
         * success, zero when absent or negative on failure. */
        int (*read_iso)(void *, int automatic, const MMStringValue *);
        int (*configured_root)(void *, const MMStringValue *);
    } MMSourceRootMedia;

    typedef enum MMSourceRootResult
    {
        MM_SOURCE_ROOT_FOUND, MM_SOURCE_ROOT_NOT_FOUND, MM_SOURCE_ROOT_ISO_FAILED,
        MM_SOURCE_ROOT_ISO_PATH_FAILED, MM_SOURCE_ROOT_CONFIG_INVALID, MM_SOURCE_ROOT_CONFIG_INCOMPLETE
    } MMSourceRootResult;

    /* A media provider enables explicit ISO and configured roots, the loose
     * tree search, and automatic ISO discovery before installed roots. Installed
     * discovery keeps the first incomplete root if no complete root is found. */
    MMSourceRootResult mm_source_discover_root(const MMSourceRootSearch *, const MMSourceRootMedia *,
                                               const MMFilenameCaseHost *, const MMFilenameValue *output);

    typedef enum MMSourceIsoInputKind
    {
        MM_SOURCE_ISO_INPUT_NONE, MM_SOURCE_ISO_INPUT_COMMAND_LINE, MM_SOURCE_ISO_INPUT_ENVIRONMENT,
        MM_SOURCE_ISO_INPUT_DISCOVERY
    } MMSourceIsoInputKind;
    typedef struct MMSourceIsoInput
    {
        MMSourceIsoInputKind kind;
        const char *environment_path;
    } MMSourceIsoInput;
    typedef const char *MMSourceIsoEnvironment(void *, const char *name);

    /* An explicit command-line path bypasses the environment provider.
     * An empty environment value allows discovery when enabled. The result
     * borrows an environment path only when selecting that source. */
    MMSourceIsoInput mm_source_select_iso_input(int command_line, int automatic, MMSourceIsoEnvironment *, void *);

    typedef struct MMSourceIsoBootstrap
    {
        void *context;
        MMSourceIsoEnvironment *environment;
        /* Return one for a selected image, zero for absence, or negative on failure. */
        int (*select_image)(void *, const MMSourceIsoInput *);
        /* Cache, preparation and publication callbacks return nonzero on success. */
        int (*configured_cache)(void *, const char *path);
        int (*preference_cache)(void *, const char *leaf);
        int (*prepare)(void *);
        int (*read_root)(void *);
        /* Publish the bundled asset path when it exists. A missing asset is success. */
        int (*configure_asset)(void *, const char *variable, const char *relative_path);
        int (*publish)(void *);
    } MMSourceIsoBootstrap;

    /* Select and prepare an ISO, validate its root, then configure asset
     * defaults before publishing success. Return one on publication, zero
     * when no image was selected, or negative on the first host failure. */
    int mm_source_bootstrap_iso(int command_line, int automatic, const MMSourceIsoBootstrap *);

    typedef enum MMSourceIsoDirectory
    {
        MM_SOURCE_ISO_EXECUTABLE, MM_SOURCE_ISO_CURRENT
    } MMSourceIsoDirectory;
    typedef enum MMSourceIsoResult
    {
        MM_SOURCE_ISO_NONE, MM_SOURCE_ISO_FOUND, MM_SOURCE_ISO_AMBIGUOUS, MM_SOURCE_ISO_ERROR
    } MMSourceIsoResult;
    /* Check whether the entry is a regular file. A positive result retains
     * the path when requested. Return negative on a host failure. */
    typedef int MMSourceIsoCandidate(void *, int retain);
    typedef int MMSourceIsoVisit(void *, const char *extension, MMSourceIsoCandidate *, void *);
    /* Visit a directory's entries with their native extension spelling. Stop
     * on a rejected visit. An unavailable or interrupted directory supplies
     * any entries already read. Return zero on a fatal host failure. */
    typedef int MMSourceIsoScan(void *, MMSourceIsoDirectory, MMSourceIsoVisit *, void *);
    /* Prefer the executable directory and consult cwd only on a miss.
     * Use the retained path only on FOUND. */
    MMSourceIsoResult mm_source_discover_iso(MMSourceIsoScan *, void *);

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
