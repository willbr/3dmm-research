#include "media_prepare.h"
#include "mm/sha256.h"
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

MarcusMediaResult marcus_prepare_media_inputs(const MarcusMediaOptions *options, const MarcusMediaServices *host)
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
    if (selected[MARCUS_MEDIA_FRANKIE] < 0 || !prepare_base(host, selected) || !prepare_packs(host, selected) ||
        !host->finish(host->context))
        return MARCUS_MEDIA_HOST_ERROR;
    return MARCUS_MEDIA_READY;
}
