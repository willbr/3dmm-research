#include "media_prepare.h"
#include "mm/native_files.h"
#include "mm/native_path.h"
#include "mm/sha256.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

enum { MARCUS_MEDIA_CACHE_KEY_LENGTH = 24 };

static MarcusMediaResult resolve_candidate(const MarcusMediaServices *host, MarcusMediaSource source,
                                            MarcusMediaLocation location, const char *leaf, char **path)
{
    const int specified = location == MARCUS_MEDIA_EXPLICIT;
    char *joined = NULL;
    const char *candidate = leaf;
    MMFilePathResult status;
    int error = 0;
    MarcusMediaResult result = MARCUS_MEDIA_READY;
    if (!specified)
    {
        const char *parent = location == MARCUS_MEDIA_BESIDE_EXECUTABLE ? host->beside : host->workspace;
        joined = mm_native_child_path_utf8(parent, leaf);
        if (!joined)
            return MARCUS_MEDIA_MEMORY;
        candidate = joined;
    }
    if (host->resolve_file)
        status = host->resolve_file(host->context, source, location, candidate, path, &error);
    else if (specified && !*candidate && host->cache_clock == MM_FILE_CLOCK_GNU_NANOSECONDS)
    {
        status = MM_FILE_PATH_CANONICAL_ERROR;
        error = EINVAL;
    }
    else
        status = mm_file_resolve_utf8(candidate, !specified, path, &error);

    if (status == MM_FILE_PATH_MEMORY)
        result = MARCUS_MEDIA_MEMORY;
    else if (status == MM_FILE_PATH_STATUS_ERROR || status == MM_FILE_PATH_CANONICAL_ERROR)
    {
        host->file_error(host->context, status == MM_FILE_PATH_STATUS_ERROR ? MARCUS_MEDIA_FILE_STATUS
                                                                          : MARCUS_MEDIA_FILE_CANONICAL, candidate, error);
        result = MARCUS_MEDIA_HOST_ERROR;
    }
    free(joined);
    return result;
}

static MarcusMediaResult resolve_media(const MarcusMediaServices *host, MarcusMediaSource source, const char *requested,
                                       char **path)
{
    static const char *const defaults[MARCUS_MEDIA_SOURCE_COUNT][2] = {
        {"3DMOVIE100.iso", "dist/3DMOVIE100.iso"},
        {"DORAEMON100.iso", "dist/DORAEMON100.iso"},
        {"n3dmmexpb1a-1.zip", "expansions/n3dmmexpb1a-1.zip"},
        {NULL, NULL},
        {NULL, NULL},
        {"3dmmexp1v018.zip", "expansions/3dmmexp1v018.zip"}};
    MarcusMediaResult result;
    if (requested)
        return resolve_candidate(host, source, MARCUS_MEDIA_EXPLICIT, requested, path);
    if (!defaults[source][0])
        return MARCUS_MEDIA_READY;
    result = resolve_candidate(host, source, MARCUS_MEDIA_BESIDE_EXECUTABLE, defaults[source][0], path);
    if (result != MARCUS_MEDIA_READY || *path)
        return result;
    return resolve_candidate(host, source, MARCUS_MEDIA_WORKSPACE, defaults[source][1], path);
}

static void hash_line(MMSha256 *hash, const char *line)
{
    mm_sha256_update(hash, line, strlen(line));
    mm_sha256_update(hash, "\n", 1);
}

static int hash_source(MMSha256 *hash, const MarcusMediaServices *host, MarcusMediaSource source, const char *path)
{
    MMFileMetadata metadata;
    MMFileMetadataResult status;
    int error;
    if (host->read_metadata)
        status = host->read_metadata(host->context, source, path, host->cache_clock, &metadata, &error);
    else
        status = mm_file_read_metadata_utf8(path, host->cache_clock, &metadata, &error);
    if (status != MM_FILE_METADATA_READY)
    {
        host->file_error(host->context, status == MM_FILE_METADATA_SIZE_ERROR ? MARCUS_MEDIA_FILE_SIZE
                                                                             : MARCUS_MEDIA_FILE_TIME, path, error);
        return 0;
    }
    hash_line(hash, path);
    hash_line(hash, metadata.size);
    hash_line(hash, metadata.modified);
    return 1;
}

static MarcusMediaResult prepare_base(const MarcusMediaServices *host, char *const paths[MARCUS_MEDIA_SOURCE_COUNT],
                                      char **root)
{
    MMSha256 hash;
    MMNativeIsoCacheRequest request = {0};
    MMNativeIsoCachePrepared prepared = {0};
    MMNativeIsoCachePrepareFailure failure;
    MMNativeIsoCachePrepareResult result;
    char digest[MM_SHA256_TEXT_BYTES];
    const char *preferences;
    char *directory, *parent;
    int i;
    mm_sha256_init(&hash);
    for (i = MARCUS_MEDIA_DORAEMON; i < MARCUS_MEDIA_SOURCE_COUNT; ++i)
    {
        if (!paths[i])
            mm_sha256_update(&hash, "\n", 1);
        else if (!hash_source(&hash, host, (MarcusMediaSource)i, paths[i]))
            return MARCUS_MEDIA_HOST_ERROR;
    }
    mm_sha256_digest(&hash, digest);
    digest[MARCUS_MEDIA_CACHE_KEY_LENGTH] = '\0';
    preferences = host->preference_directory(host->context);
    if (!preferences)
        return MARCUS_MEDIA_HOST_ERROR;
    directory = mm_native_child_path_utf8(preferences, "media-cache-v1");
    if (!directory)
        return MARCUS_MEDIA_MEMORY;
    parent = mm_native_child_path_utf8(directory, digest);
    free(directory);
    if (!parent)
        return MARCUS_MEDIA_MEMORY;
    request.image = paths[MARCUS_MEDIA_BASE];
    request.parent = parent;
    request.file_clock = host->iso_clock;
    request.lowercase_product = 1;
    request.reject_empty_image = host->iso_clock == MM_FILE_CLOCK_GNU_NANOSECONDS;
    result = host->prepare_base ? host->prepare_base(host->context, &request, &prepared, &failure)
                                : mm_native_iso_cache_prepare(&request, &prepared, &failure);
    if (result == MM_NATIVE_ISO_CACHE_PREPARED)
    {
        *root = prepared.product;
        prepared.product = NULL;
    }
    else
        host->base_error(host->context, &request, result, &failure);
    mm_native_iso_cache_prepared_clear(&prepared);
    free(parent);
    free(failure.source);
    free(failure.output.path);
    return result == MM_NATIVE_ISO_CACHE_PREPARED ? MARCUS_MEDIA_READY : MARCUS_MEDIA_HOST_ERROR;
}

static MarcusMediaResult prepare_pack(const MarcusMediaServices *host, const char *root,
                                      const MarcusMediaPackInput *input)
{
    const MMStockExpansionDefinition *definition = mm_stock_expansion_definition(input->id);
    char *target = mm_native_child_path_utf8(root, definition->source_title);
    MarcusMediaPackResult result;
    int error = 0;
    if (!target)
        return MARCUS_MEDIA_MEMORY;
    result = host->prepare_pack(definition, root, target, input, host->pack_files, &error);
    free(target);
    if (result == MARCUS_MEDIA_PACK_OK)
        return MARCUS_MEDIA_READY;
    if (result == MARCUS_MEDIA_PACK_MEMORY)
        return MARCUS_MEDIA_MEMORY;
    host->pack_error(host->context, definition, result, error);
    return MARCUS_MEDIA_HOST_ERROR;
}

static MarcusMediaResult prepare_packs(const MarcusMediaServices *host, const char *root,
                                       char *const paths[MARCUS_MEDIA_SOURCE_COUNT])
{
    static const struct PackChoice
    {
        MMStockExpansion id;
        MarcusMediaSource source;
        const char *member;
    } choices[] = {
        {MM_STOCK_NICK, MARCUS_MEDIA_NICK_ISO, NULL},
        {MM_STOCK_NICK, MARCUS_MEDIA_COMMUNITY, "N3DMMEXPb1a.exe"},
        {MM_STOCK_DORAEMON, MARCUS_MEDIA_DORAEMON, NULL},
        {MM_STOCK_FRANKIE, MARCUS_MEDIA_FRANKIE, "3DMMEXP1v18.exe"}};
    size_t i;
    for (i = 0; i < sizeof(choices) / sizeof(*choices); ++i)
    {
        const struct PackChoice *choice = &choices[i];
        MarcusMediaPackInput input = {0};
        MarcusMediaResult result;
        if (!paths[choice->source])
            continue;
        input.id = choice->id;
        input.source = paths[choice->source];
        input.member = choice->member;
        if (choice->source == MARCUS_MEDIA_NICK_ISO)
        {
            input.base = paths[MARCUS_MEDIA_BASE];
            input.fixups = paths[MARCUS_MEDIA_NICK_FIXUPS];
        }
        result = prepare_pack(host, root, &input);
        if (result != MARCUS_MEDIA_READY)
            return result;
    }
    return MARCUS_MEDIA_READY;
}

static int copy_path(char *output, size_t capacity, const char *path)
{
    const size_t length = strlen(path);
    if (!output || length >= capacity)
        return 0;
    memcpy(output, path, length + 1);
    return 1;
}

static MarcusMediaResult describe_media(const MarcusMediaOutput *output, char *const paths[MARCUS_MEDIA_SOURCE_COUNT])
{
    size_t lengths[MARCUS_MEDIA_SOURCE_COUNT], remaining = output->description_size;
    char *description = output->description;
    int fits = description && remaining;
    int i;
    if (fits)
        --remaining;
    for (i = MARCUS_MEDIA_BASE; i < MARCUS_MEDIA_SOURCE_COUNT; ++i)
    {
        size_t separator;
        if (!paths[i])
            continue;
        lengths[i] = strlen(paths[i]);
        separator = i != MARCUS_MEDIA_BASE;
        if (fits && lengths[i] <= remaining && separator <= remaining - lengths[i])
            remaining -= lengths[i] + separator;
        else
            fits = 0;
    }
    if (!fits)
        return MARCUS_MEDIA_PATH_LIMIT;

    for (i = MARCUS_MEDIA_BASE; i < MARCUS_MEDIA_SOURCE_COUNT; ++i)
    {
        if (!paths[i])
            continue;
        if (i != MARCUS_MEDIA_BASE)
            *description++ = '\n';
        memcpy(description, paths[i], lengths[i]);
        description += lengths[i];
    }
    *description = '\0';
    return MARCUS_MEDIA_READY;
}

static MarcusMediaResult publish_media(const MarcusMediaOutput *output, const MarcusMediaServices *host, const char *root,
                                       char *const paths[MARCUS_MEDIA_SOURCE_COUNT])
{
    MarcusMediaResult result = MARCUS_MEDIA_MEMORY;
    char *product = mm_native_child_path_utf8(root, "3D Movie Maker");
    char *path = product ? mm_native_child_path_utf8(product, ".marcus-media") : NULL;
    void *marker = NULL;
    if (!path)
        goto done;
    if (host->mark_media)
    {
        if (!host->mark_media(host->context, path))
        {
            result = MARCUS_MEDIA_HOST_ERROR;
            goto done;
        }
    }
    else
    {
        marker = mm_native_file_open_append_utf8(path);
        if (!marker)
        {
            result = MARCUS_MEDIA_MARK_ERROR;
            goto done;
        }
    }
    if (output->resources)
    {
        free(path);
        path = mm_native_child_path_utf8(product, "3dmovie.chk");
        if (!path)
            goto done;
        if (!copy_path(output->resources, output->resources_size, path))
        {
            result = MARCUS_MEDIA_PATH_LIMIT;
            goto done;
        }
    }
    result = copy_path(output->content, output->content_size, product) ? describe_media(output, paths)
                                                                     : MARCUS_MEDIA_PATH_LIMIT;
done:
    mm_native_file_close(marker);
    free(path);
    free(product);
    return result;
}

MarcusMediaResult marcus_prepare_media_inputs(const MarcusMediaOptions *options, const MarcusMediaOutput *output,
                                               const MarcusMediaServices *host)
{
    const int use_fixups = options->nick_iso || options->nick_fixups;
    char *paths[MARCUS_MEDIA_SOURCE_COUNT] = {0};
    char *root = NULL;
    MarcusMediaResult result;
    int i;

    result = resolve_media(host, MARCUS_MEDIA_BASE, options->iso, &paths[MARCUS_MEDIA_BASE]);
    if (result != MARCUS_MEDIA_READY)
        goto done;
    if (use_fixups && (!options->nick_iso || !options->nick_fixups || options->expansion_zip))
    {
        result = MARCUS_MEDIA_OPTION_CONFLICT;
        goto done;
    }
    if (!paths[MARCUS_MEDIA_BASE])
    {
        result = use_fixups || options->doraemon_iso || options->expansion_zip || options->frankie_zip ?
            MARCUS_MEDIA_NEEDS_BASE : MARCUS_MEDIA_SKIPPED;
        goto done;
    }

    result = resolve_media(host, MARCUS_MEDIA_DORAEMON, options->doraemon_iso, &paths[MARCUS_MEDIA_DORAEMON]);
    if (result != MARCUS_MEDIA_READY)
        goto done;
    if (use_fixups)
    {
        result = resolve_media(host, MARCUS_MEDIA_NICK_ISO, options->nick_iso, &paths[MARCUS_MEDIA_NICK_ISO]);
        if (result == MARCUS_MEDIA_READY)
            result = resolve_media(host, MARCUS_MEDIA_NICK_FIXUPS, options->nick_fixups, &paths[MARCUS_MEDIA_NICK_FIXUPS]);
    }
    else
        result = resolve_media(host, MARCUS_MEDIA_COMMUNITY, options->expansion_zip, &paths[MARCUS_MEDIA_COMMUNITY]);
    if (result != MARCUS_MEDIA_READY)
        goto done;
    result = resolve_media(host, MARCUS_MEDIA_FRANKIE, options->frankie_zip, &paths[MARCUS_MEDIA_FRANKIE]);
    if (result != MARCUS_MEDIA_READY)
        goto done;
    result = prepare_base(host, paths, &root);
    if (result != MARCUS_MEDIA_READY)
        goto done;
    result = prepare_packs(host, root, paths);
    if (result == MARCUS_MEDIA_READY)
        result = publish_media(output, host, root, paths);

done:
    for (i = MARCUS_MEDIA_BASE; i < MARCUS_MEDIA_SOURCE_COUNT; ++i)
        free(paths[i]);
    free(root);
    return result;
}
