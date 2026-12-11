#include "media_prepare.h"
#include "mm/native_path.h"
#include "mm/sha256.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MARCUS_MEDIA_CACHE_KEY_LENGTH = 24 };

MarcusMediaPathResult marcus_resolve_media_candidate(const char *path, MarcusMediaLocation location,
                                                     char **resolved, int *error)
{
    char *canonical;
    if (location != MARCUS_MEDIA_EXPLICIT)
    {
        const int regular = mm_native_path_is_regular_utf8(path, error);
        if (regular < 0)
            return MARCUS_MEDIA_PATH_STATUS_ERROR;
        if (!regular)
            return MARCUS_MEDIA_PATH_MISSING;
    }
#ifdef _WIN32
    /* Preserve the Windows filesystem adapter's empty canonical path. */
    if (!*path)
    {
        canonical = malloc(1);
        if (!canonical)
            return MARCUS_MEDIA_PATH_MEMORY;
        if (error)
            *error = 0;
        *canonical = '\0';
    }
    else
        canonical = mm_native_canonical_path_utf8(path, error);
#else
    canonical = mm_native_canonical_path_utf8(*path ? path : ".", error);
#endif
    if (!canonical)
        return MARCUS_MEDIA_PATH_CANONICAL_ERROR;
    *resolved = canonical;
    return MARCUS_MEDIA_PATH_FOUND;
}

static char *write_decimal(char *output, MMWide magnitude)
{
    MMU32 words[4];
    char reverse[20];
    unsigned count = 0;
    words[0] = (MMU32)magnitude.high >> 16;
    words[1] = (MMU32)magnitude.high & 0xffffU;
    words[2] = magnitude.low >> 16;
    words[3] = magnitude.low & 0xffffU;
    do
    {
        unsigned i;
        MMU32 remainder = 0;
        for (i = 0; i < 4; ++i)
        {
            const MMU32 end = (remainder << 16) | words[i];
            words[i] = end / 10;
            remainder = end % 10;
        }
        reverse[count++] = (char)('0' + remainder);
    } while (words[0] || words[1] || words[2] || words[3]);
    while (count)
        *output++ = reverse[--count];
    *output = '\0';
    return output;
}

static void write_signed_decimal(char *output, MMWide count)
{
    if (count.high < 0)
    {
        *output++ = '-';
        count = mm_wide_subtract(mm_wide_i32(0), count);
    }
    write_decimal(output, count);
}

static void write_unix_nanoseconds(char *output, MMNativeFileTime modified)
{
    const MMU32 per_second = 1000000000UL;
    if (modified.count.high < 0)
    {
        *output++ = '-';
        if (modified.nanoseconds)
        {
            modified.count = mm_wide_add(modified.count, mm_wide_i32(1));
            modified.nanoseconds = per_second - modified.nanoseconds;
        }
        modified.count = mm_wide_subtract(mm_wide_i32(0), modified.count);
    }
    if (modified.count.low || modified.count.high)
    {
        output = write_decimal(output, modified.count);
        sprintf(output, "%09lu", (unsigned long)modified.nanoseconds);
    }
    else
        sprintf(output, "%lu", (unsigned long)modified.nanoseconds);
}

static int write_gnu_nanoseconds(char *output, MMNativeFileTime modified)
{
    /* libstdc++ checks an intermediate Unix clock, then shifts to 2174-01-01.
     * Subtraction uses the two-word duration representation. */
    static const MMWide max_seconds = {633437444UL, 2};
    static const MMWide epoch_nanoseconds = {0xbf520000UL, 0x59572d4cL};
    const MMWide minimum = {0U, (-2147483647 - 1)};
    MMWide count = mm_wide_i32((MMI32)modified.nanoseconds);
    MMU32 scale;
    if (mm_wide_compare(modified.count, max_seconds) >= 0)
        return EOVERFLOW;
    for (scale = 1000000000UL; scale; scale >>= 1)
    {
        if (scale & 1U)
            count = mm_wide_add(count, modified.count);
        modified.count = mm_wide_add(modified.count, modified.count);
    }
    if (mm_wide_compare(count, minimum) != 0)
        count = mm_wide_subtract(count, epoch_nanoseconds);
    write_signed_decimal(output, count);
    return 0;
}

MarcusMediaMetadataResult marcus_read_media_metadata(const char *path, MarcusMediaFileClock clock,
                                                    MarcusMediaMetadata *metadata, int *error)
{
    MMWide size;
    MMNativeFileTime modified;
    *error = mm_native_path_file_size_utf8(path, &size);
    if (*error)
        return MARCUS_MEDIA_METADATA_SIZE_ERROR;
    *error = mm_native_path_modified_utf8(path, &modified);
    if (*error)
        return MARCUS_MEDIA_METADATA_TIME_ERROR;
    if (clock == MARCUS_MEDIA_GNU_NANOSECONDS)
    {
        *error = write_gnu_nanoseconds(metadata->modified, modified);
        if (*error)
            return MARCUS_MEDIA_METADATA_TIME_ERROR;
    }
    else if (clock == MARCUS_MEDIA_UNIX_NANOSECONDS)
        write_unix_nanoseconds(metadata->modified, modified);
    else
        write_signed_decimal(metadata->modified, modified.count);
    write_decimal(metadata->size, size);
    return MARCUS_MEDIA_METADATA_READY;
}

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

static int prepare_base(const MarcusMediaServices *host, const int selected[MARCUS_MEDIA_SOURCE_COUNT])
{
    MMSha256 hash;
    char digest[MM_SHA256_TEXT_BYTES];
    int i;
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
    return host->prepare_base(host->context, "media-cache-v1", digest);
}

static int prepare_packs(const MarcusMediaServices *host, const int selected[MARCUS_MEDIA_SOURCE_COUNT])
{
    void *context = host->context;
    if (selected[MARCUS_MEDIA_NICK_ISO] &&
        !host->prepare_iso_pack(context, MM_STOCK_NICK, MARCUS_MEDIA_NICK_ISO, MARCUS_MEDIA_BASE,
                                MARCUS_MEDIA_NICK_FIXUPS))
        return 0;
    if (selected[MARCUS_MEDIA_COMMUNITY] &&
        !host->prepare_community_pack(context, MM_STOCK_NICK, MARCUS_MEDIA_COMMUNITY, "N3DMMEXPb1a.exe"))
        return 0;
    if (selected[MARCUS_MEDIA_DORAEMON] &&
        !host->prepare_iso_pack(context, MM_STOCK_DORAEMON, MARCUS_MEDIA_DORAEMON, MARCUS_MEDIA_NO_SOURCE,
                                MARCUS_MEDIA_NO_SOURCE))
        return 0;
    if (selected[MARCUS_MEDIA_FRANKIE] &&
        !host->prepare_community_pack(context, MM_STOCK_FRANKIE, MARCUS_MEDIA_FRANKIE, "3DMMEXP1v18.exe"))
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

static MarcusMediaResult publish_media(const MarcusMediaOutput *output, const MarcusMediaServices *host,
                                       const int selected[MARCUS_MEDIA_SOURCE_COUNT])
{
    void *context = host->context;
    const char *path;
    if (!host->mark_media(context, "3D Movie Maker", ".marcus-media"))
        return MARCUS_MEDIA_HOST_ERROR;
    if (output->resources)
    {
        if (!host->product_path(context, "3dmovie.chk", &path))
            return MARCUS_MEDIA_HOST_ERROR;
        if (!copy_path(output->resources, output->resources_size, path))
            return MARCUS_MEDIA_PATH_LIMIT;
    }
    if (!host->product_path(context, NULL, &path))
        return MARCUS_MEDIA_HOST_ERROR;
    if (!copy_path(output->content, output->content_size, path))
        return MARCUS_MEDIA_PATH_LIMIT;
    return describe_media(output, host, selected);
}

MarcusMediaResult marcus_prepare_media_inputs(const MarcusMediaOptions *options, const MarcusMediaOutput *output,
                                               const MarcusMediaServices *host)
{
    const int use_fixups = options->nick_iso || options->nick_fixups;
    int selected[MARCUS_MEDIA_SOURCE_COUNT] = {0};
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
    if (selected[MARCUS_MEDIA_FRANKIE] < 0 || !prepare_base(host, selected) || !prepare_packs(host, selected))
        return MARCUS_MEDIA_HOST_ERROR;
    return publish_media(output, host, selected);
}
