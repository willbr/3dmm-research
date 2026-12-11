#include "media_pack.h"
#include <stdlib.h>
#include <string.h>

enum { STAGING_ATTEMPTS = 32, PUBLISH_ATTEMPTS = 20, PUBLISH_DELAY = 50 };

typedef struct ArchiveCheck
{
    const MMStockExpansionDefinition *pack;
    const MarcusMediaPackServices *host;
    unsigned char *seen;
    size_t missing;
    int duplicate;
} ArchiveCheck;

static void visit_archive(void *context, const char *name)
{
    ArchiveCheck *check = context;
    size_t i;
    for (i = 0; i < check->pack->archive_count; ++i)
        if (check->host->names_equal(name, check->pack->archives[i]))
        {
            if (check->seen[i])
                check->duplicate = 1;
            else
            {
                check->seen[i] = 1;
                --check->missing;
            }
        }
}

static int complete(ArchiveCheck *check, MarcusMediaPackDirectory directory)
{
    const MarcusMediaPackServices *host = check->host;
    int scanned;
    check->missing = check->pack->archive_count;
    check->duplicate = 0;
    if (check->missing)
        memset(check->seen, 0, check->missing);
    scanned = host->scan(host->context, directory, visit_archive, check);
    return scanned <= 0 ? scanned : !check->missing && !check->duplicate;
}

static MarcusMediaPackResult publish(ArchiveCheck *check)
{
    const MarcusMediaPackServices *host = check->host;
    unsigned attempt;
    for (attempt = 0; attempt < PUBLISH_ATTEMPTS; ++attempt)
    {
        int status = host->publish(host->context);
        if (status)
            return status > 0 ? MARCUS_MEDIA_PACK_OK : MARCUS_MEDIA_PACK_HOST_ERROR;
        status = complete(check, MARCUS_MEDIA_PACK_TARGET);
        if (status)
            return status > 0 ? MARCUS_MEDIA_PACK_OK : MARCUS_MEDIA_PACK_HOST_ERROR;
        if (attempt + 1 == PUBLISH_ATTEMPTS)
            break;
        status = host->target_exists(host->context);
        if (status)
            return status > 0 ? MARCUS_MEDIA_PACK_PUBLISH_ERROR : MARCUS_MEDIA_PACK_HOST_ERROR;
        host->wait(host->context, PUBLISH_DELAY);
    }
    return MARCUS_MEDIA_PACK_PUBLISH_ERROR;
}

static MarcusMediaPackResult prepare(ArchiveCheck *check)
{
    const MarcusMediaPackServices *host = check->host;
    unsigned attempt;
    int status = complete(check, MARCUS_MEDIA_PACK_TARGET);
    MarcusMediaPackResult result;
    if (status)
        return status > 0 ? MARCUS_MEDIA_PACK_OK : MARCUS_MEDIA_PACK_HOST_ERROR;
    for (attempt = 0; attempt < STAGING_ATTEMPTS; ++attempt)
    {
        status = host->reserve(host->context);
        if (status)
            break;
    }
    if (status <= 0)
        return status ? MARCUS_MEDIA_PACK_HOST_ERROR : MARCUS_MEDIA_PACK_NO_STAGE;

    result = MARCUS_MEDIA_PACK_HOST_ERROR;
    if (host->populate(host->context))
    {
        status = complete(check, MARCUS_MEDIA_PACK_STAGE);
        if (status > 0)
            result = publish(check);
        else if (!status)
            result = MARCUS_MEDIA_PACK_INCOMPLETE;
    }
    host->cleanup(host->context);
    return result;
}

MarcusMediaPackResult marcus_prepare_media_pack(const MMStockExpansionDefinition *pack,
                                               const MarcusMediaPackServices *host)
{
    ArchiveCheck check = {NULL, NULL, NULL, 0, 0};
    MarcusMediaPackResult result;
    check.pack = pack;
    check.host = host;
    if (pack->archive_count)
    {
        check.seen = malloc(pack->archive_count);
        if (!check.seen)
            return MARCUS_MEDIA_PACK_MEMORY;
    }
    result = prepare(&check);
    free(check.seen);
    return result;
}
