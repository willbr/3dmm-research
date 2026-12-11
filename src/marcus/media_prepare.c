#include "media_prepare.h"
#include "mm/native_files.h"
#include "mm/sha256.h"
#include <stdlib.h>
#include <string.h>

enum { MARCUS_MEDIA_CACHE_KEY_LENGTH = 24 };

static int resolve_media(const MarcusMediaServices *host, MarcusMediaSource source, const char *requested)
{
    static const char *const defaults[MARCUS_MEDIA_SOURCE_COUNT][2] = {
        {"3DMOVIE100.iso", "dist/3DMOVIE100.iso"},
        {"DORAEMON100.iso", "dist/DORAEMON100.iso"},
        {"n3dmmexpb1a-1.zip", "expansions/n3dmmexpb1a-1.zip"},
        {NULL, NULL},
        {NULL, NULL},
        {"3dmmexp1v018.zip", "expansions/3dmmexp1v018.zip"}};
    int result;
    if (requested)
        return host->resolve(host->context, source, MARCUS_MEDIA_EXPLICIT, requested);
    if (!defaults[source][0])
        return 0;
    result = host->resolve(host->context, source, MARCUS_MEDIA_BESIDE_EXECUTABLE, defaults[source][0]);
    if (result)
        return result;
    return host->resolve(host->context, source, MARCUS_MEDIA_WORKSPACE, defaults[source][1]);
}

static void hash_line(MMSha256 *hash, const char *line)
{
    mm_sha256_update(hash, line, strlen(line));
    mm_sha256_update(hash, "\n", 1);
}

static int prepare_base(const MarcusMediaServices *host, const int selected[MARCUS_MEDIA_SOURCE_COUNT], char **root)
{
    MMSha256 hash;
    MMNativeIsoCacheRequest request = {0};
    MMNativeIsoCachePrepareFailure failure;
    MMNativeIsoCachePrepareResult result;
    char digest[MM_SHA256_TEXT_BYTES];
    int i, reused;
    mm_sha256_init(&hash);
    for (i = MARCUS_MEDIA_DORAEMON; i < MARCUS_MEDIA_SOURCE_COUNT; ++i)
    {
        if (selected[i])
        {
            MarcusMediaIdentity identity;
            if (!host->identity(host->context, (MarcusMediaSource)i, &identity))
                return 0;
            hash_line(&hash, identity.path);
            hash_line(&hash, identity.size);
            hash_line(&hash, identity.modified);
        }
        else
            mm_sha256_update(&hash, "\n", 1);
    }
    mm_sha256_digest(&hash, digest);
    digest[MARCUS_MEDIA_CACHE_KEY_LENGTH] = '\0';
    if (!host->base_request(host->context, "media-cache-v1", digest, &request))
        return 0;
    request.lowercase_product = 1;
    result = host->prepare_base(&request, root, &reused, &failure);
    if (result != MM_NATIVE_ISO_CACHE_PREPARED)
        host->base_error(host->context, result, &failure);
    free(failure.source);
    free(failure.output.path);
    return result == MM_NATIVE_ISO_CACHE_PREPARED;
}

static int prepare_packs(const MarcusMediaServices *host, const char *root, const int selected[MARCUS_MEDIA_SOURCE_COUNT])
{
    void *context = host->context;
    if (selected[MARCUS_MEDIA_NICK_ISO] &&
        !host->prepare_iso_pack(context, root, MM_STOCK_NICK, MARCUS_MEDIA_NICK_ISO, MARCUS_MEDIA_BASE,
                                MARCUS_MEDIA_NICK_FIXUPS))
        return 0;
    if (selected[MARCUS_MEDIA_COMMUNITY] &&
        !host->prepare_community_pack(context, root, MM_STOCK_NICK, MARCUS_MEDIA_COMMUNITY, "N3DMMEXPb1a.exe"))
        return 0;
    if (selected[MARCUS_MEDIA_DORAEMON] &&
        !host->prepare_iso_pack(context, root, MM_STOCK_DORAEMON, MARCUS_MEDIA_DORAEMON, MARCUS_MEDIA_NO_SOURCE,
                                MARCUS_MEDIA_NO_SOURCE))
        return 0;
    if (selected[MARCUS_MEDIA_FRANKIE] &&
        !host->prepare_community_pack(context, root, MM_STOCK_FRANKIE, MARCUS_MEDIA_FRANKIE, "3DMMEXP1v18.exe"))
        return 0;
    return 1;
}

static int copy_path(char *output, size_t capacity, const char *path)
{
    const size_t length = strlen(path);
    if (!output || length >= capacity)
        return 0;
    memcpy(output, path, length + 1);
    return 1;
}

static MarcusMediaResult describe_media(const MarcusMediaOutput *output, const MarcusMediaServices *host,
                                        const int selected[MARCUS_MEDIA_SOURCE_COUNT])
{
    const char *paths[MARCUS_MEDIA_SOURCE_COUNT];
    size_t lengths[MARCUS_MEDIA_SOURCE_COUNT], remaining = output->description_size;
    char *description = output->description;
    int fits = description && remaining;
    int i;
    if (fits)
        --remaining;
    for (i = MARCUS_MEDIA_BASE; i < MARCUS_MEDIA_SOURCE_COUNT; ++i)
    {
        size_t separator;
        if (!selected[i])
            continue;
        if (!host->source_path(host->context, (MarcusMediaSource)i, &paths[i]))
            return MARCUS_MEDIA_HOST_ERROR;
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
        if (!selected[i])
            continue;
        if (i != MARCUS_MEDIA_BASE)
            *description++ = '\n';
        memcpy(description, paths[i], lengths[i]);
        description += lengths[i];
    }
    *description = '\0';
    return MARCUS_MEDIA_READY;
}

static char *media_child(const char *parent, const char *leaf)
{
    const size_t prefix = strlen(parent), suffix = strlen(leaf);
    size_t start = prefix;
    char *path;
    if (suffix > (size_t)-1 - 2 || prefix > (size_t)-1 - suffix - 2)
        return NULL;
    path = malloc(prefix + suffix + 2);
    if (!path)
        return NULL;
    memcpy(path, parent, prefix);
    if (prefix && !mm_native_is_separator(parent[prefix - 1]))
        path[start++] = (char)mm_native_separator();
    memcpy(path + start, leaf, suffix + 1);
    return path;
}

static MarcusMediaResult publish_media(const MarcusMediaOutput *output, const MarcusMediaServices *host, const char *root,
                                       const int selected[MARCUS_MEDIA_SOURCE_COUNT])
{
    MarcusMediaResult result = MARCUS_MEDIA_MEMORY;
    char *product = media_child(root, "3D Movie Maker");
    char *path = product ? media_child(product, ".marcus-media") : NULL;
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
        path = media_child(product, "3dmovie.chk");
        if (!path)
            goto done;
        if (!copy_path(output->resources, output->resources_size, path))
        {
            result = MARCUS_MEDIA_PATH_LIMIT;
            goto done;
        }
    }
    result = copy_path(output->content, output->content_size, product) ? describe_media(output, host, selected)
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
    int selected[MARCUS_MEDIA_SOURCE_COUNT] = {0};
    char *root = NULL;
    MarcusMediaResult result = MARCUS_MEDIA_HOST_ERROR;
    selected[MARCUS_MEDIA_BASE] = resolve_media(host, MARCUS_MEDIA_BASE, options->iso);
    if (selected[MARCUS_MEDIA_BASE] < 0)
        return MARCUS_MEDIA_HOST_ERROR;
    if (use_fixups && (!options->nick_iso || !options->nick_fixups || options->expansion_zip))
        return MARCUS_MEDIA_OPTION_CONFLICT;
    if (!selected[MARCUS_MEDIA_BASE])
        return use_fixups || options->doraemon_iso || options->expansion_zip || options->frankie_zip ?
            MARCUS_MEDIA_NEEDS_BASE : MARCUS_MEDIA_SKIPPED;

    selected[MARCUS_MEDIA_DORAEMON] = resolve_media(host, MARCUS_MEDIA_DORAEMON, options->doraemon_iso);
    if (selected[MARCUS_MEDIA_DORAEMON] < 0)
        return MARCUS_MEDIA_HOST_ERROR;
    if (use_fixups)
    {
        selected[MARCUS_MEDIA_NICK_ISO] = resolve_media(host, MARCUS_MEDIA_NICK_ISO, options->nick_iso);
        if (selected[MARCUS_MEDIA_NICK_ISO] < 0)
            return MARCUS_MEDIA_HOST_ERROR;
        selected[MARCUS_MEDIA_NICK_FIXUPS] = resolve_media(host, MARCUS_MEDIA_NICK_FIXUPS, options->nick_fixups);
        if (selected[MARCUS_MEDIA_NICK_FIXUPS] < 0)
            return MARCUS_MEDIA_HOST_ERROR;
    }
    else
    {
        selected[MARCUS_MEDIA_COMMUNITY] = resolve_media(host, MARCUS_MEDIA_COMMUNITY, options->expansion_zip);
        if (selected[MARCUS_MEDIA_COMMUNITY] < 0)
            return MARCUS_MEDIA_HOST_ERROR;
    }
    selected[MARCUS_MEDIA_FRANKIE] = resolve_media(host, MARCUS_MEDIA_FRANKIE, options->frankie_zip);
    if (selected[MARCUS_MEDIA_FRANKIE] >= 0 && prepare_base(host, selected, &root) && prepare_packs(host, root, selected))
        result = publish_media(output, host, root, selected);
    free(root);
    return result;
}
