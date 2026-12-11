#include "media_pack.h"
#include "mm/native_path.h"
#include "mm/native_stage.h"
#include <stdlib.h>

enum { STAGE_ATTEMPTS = 32 };

typedef struct PackStage
{
    const MMStockExpansionDefinition *pack;
    const MarcusMediaPackInput *input;
    const MarcusMediaPackFiles *host;
    const char *cache_parent, *target;
    MMNativeStage *stage;
    int publish_error;
} PackStage;

typedef struct PackScan
{
    const MarcusMediaPackFiles *host;
    const char *directory;
    MarcusMediaPackVisit visit;
    void *receiver;
} PackScan;

static int visit_file(void *context, const char *name)
{
    const PackScan *scan = context;
    scan->visit(scan->receiver, name);
    return 1;
}

static void scan_error(void *context, MMNativeScanOperation operation, const char *leaf, int error)
{
    const PackScan *scan = context;
    scan->host->scan_error(scan->host->context, scan->directory, operation, leaf, error);
}

static int scan(void *context, MarcusMediaPackDirectory directory, MarcusMediaPackVisit visit, void *receiver)
{
    const PackStage *stage = context;
    PackScan source = {NULL, NULL, NULL, NULL};
    source.host = stage->host;
    source.directory = directory == MARCUS_MEDIA_PACK_TARGET ? stage->target : mm_native_stage_path(stage->stage);
    source.visit = visit;
    source.receiver = receiver;
    return mm_native_visit_nonempty_files_utf8(source.directory, visit_file, scan_error, &source);
}

static MarcusMediaPackResult reserve(void *context)
{
    PackStage *stage = context;
    int status, error;
    char *parent = mm_native_canonical_path_utf8(stage->cache_parent, &error);
    if (!parent)
    {
        stage->host->path_error(stage->host->context, MARCUS_MEDIA_PACK_CANONICAL, stage->cache_parent, error);
        return MARCUS_MEDIA_PACK_HOST_ERROR;
    }
    stage->stage = mm_native_stage_open_limited(parent, ".media-", stage->pack->source_title, STAGE_ATTEMPTS,
                                                &status, &error);
    if (error)
        stage->host->path_error(stage->host->context, MARCUS_MEDIA_PACK_CREATE_DIRECTORY, parent, error);
    free(parent);
    if (stage->stage)
        return MARCUS_MEDIA_PACK_OK;
    if (status == MM_NATIVE_STAGE_MEMORY)
        return MARCUS_MEDIA_PACK_MEMORY;
    if (error)
        return MARCUS_MEDIA_PACK_HOST_ERROR;
    return MARCUS_MEDIA_PACK_NO_STAGE;
}

static int populate(void *context)
{
    const PackStage *stage = context;
    const MarcusMediaPackInput *input = stage->input;
    const MarcusMediaPackFiles *host = stage->host;
    const char *output = mm_native_stage_path(stage->stage);
    MarcusInstallerResult result;
    int error;
    if (mm_native_directory_create_utf8(output, 0, &error) != MM_NATIVE_DIRECTORY_CREATED)
    {
        host->path_error(host->context, MARCUS_MEDIA_PACK_CREATE_DIRECTORY, output, error);
        return 0;
    }
    if (!input->member)
    {
        MMStockIsoSource source = {0};
        source.pack = input->id;
        source.image = input->source;
        source.base_image = input->base;
        source.fixups_path = input->fixups;
        return mm_stock_import_iso_report(&source, output, host->iso_error, host->context) == MM_STOCK_ISO_OK;
    }
    result = host->install_community(host->context, stage->pack, input->source, input->member,
                                     mm_native_stage_directory(stage->stage), output, &error);
    if (result != MARCUS_INSTALLER_OK)
        host->installer_error(host->context, stage->pack, input->source, result, error);
    return result == MARCUS_INSTALLER_OK;
}

static int publish(void *context)
{
    PackStage *stage = context;
    return mm_native_directory_rename_utf8(mm_native_stage_path(stage->stage), stage->target, &stage->publish_error);
}

static int target_exists(void *context)
{
    const PackStage *stage = context;
    int error;
    const int result = mm_native_path_exists_utf8(stage->target, &error);
    if (result < 0)
        stage->host->path_error(stage->host->context, MARCUS_MEDIA_PACK_TARGET_EXISTS, stage->target, error);
    return result;
}

static void wait_for_retry(void *context, unsigned milliseconds)
{
    const PackStage *stage = context;
    stage->host->wait(milliseconds);
}

static void cleanup(void *context)
{
    PackStage *stage = context;
    mm_native_stage_remove_tree(stage->stage);
}

MarcusMediaPackResult marcus_prepare_media_pack_files(const MMStockExpansionDefinition *pack, const char *cache_parent,
                                                     const char *target, const MarcusMediaPackInput *input,
                                                     const MarcusMediaPackFiles *host, int *publish_error)
{
    PackStage stage = {0};
    MarcusMediaPackServices services = {NULL, scan, NULL, reserve, populate, publish, target_exists,
                                        wait_for_retry, cleanup};
    MarcusMediaPackResult result;
    stage.pack = pack;
    stage.input = input;
    stage.host = host;
    stage.cache_parent = cache_parent;
    stage.target = target;
    services.context = &stage;
    services.names_equal = host->names_equal;
    result = marcus_prepare_media_pack(pack, &services);
    if (result == MARCUS_MEDIA_PACK_PUBLISH_ERROR)
        *publish_error = stage.publish_error;
    return result;
}
