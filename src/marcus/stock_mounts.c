#include "stock_mounts.h"
#include "studio_settings_reader.h"
#include "mm/managed_pack.h"
#include <stdlib.h>
#include <string.h>

typedef struct StockMount
{
    MMVfs *files;
    const char *base, *adjacent, *store;
    char *managed;
    const MarcusStockServices *host;
    MarcusStockMountError *error;
    const MMStockExpansionDefinition *definition;
    const char *generation;
} StockMount;

static const char *root(const StockMount *stock, MMStockLocation location)
{
    return location == MM_STOCK_ADJACENT ? stock->adjacent : stock->base;
}

static int probe_child(StockMount *stock, const char *directory, const char *leaf, int regular_file)
{
    char *path;
    int found, error;
    if (!*directory)
        return 0;
    path = mm_native_child_path_utf8(directory, leaf);
    if (!path)
    {
        stock->error->vfs_status = MM_VFS_MEMORY;
        return -1;
    }
    found = regular_file ? mm_native_path_is_regular_utf8(path, &error) : mm_native_path_is_directory_utf8(path, &error);
    if (found < 0 && stock->host->report)
        stock->host->report(stock->host->context, MM_NATIVE_SCAN_STATUS, path, error);
    free(path);
    return found;
}

static int mount_path(StockMount *stock, const char *path, const char *source)
{
    const MarcusStockServices *host = stock->host;
    const int status = mm_vfs_mount_directory_utf8(stock->files, source, path, host->report, host->context);
    if (status != MM_VFS_OK)
    {
        stock->error->source = source;
        stock->error->vfs_status = status;
        return -1;
    }
    return mm_vfs_mounted(stock->files, source);
}

static void ignore_managed_error(void *context, MMManagedDirectoryOperation operation, const char *path,
                                 const char *other, int error)
{
    /* An invalid managed generation suppresses loose fallback without a diagnostic. */
    (void)context;
    (void)operation;
    (void)path;
    (void)other;
    (void)error;
}

static MMStockStatus pack_probe(void *context, MMStockLocation location, const char *leaf)
{
    StockMount *stock = context;
    int found;
    if (location == MM_STOCK_MANAGED)
    {
        const char *detail;
        MMManagedResult result;
        if (!*stock->generation)
            return MM_STOCK_MISSING;
        result = mm_managed_inspect(stock->store, stock->definition, stock->generation, strlen(stock->generation),
                                    0, &stock->managed, &detail, ignore_managed_error, NULL);
        return result == MM_MANAGED_OK ? MM_STOCK_READY : MM_STOCK_INVALID;
    }
    found = probe_child(stock, root(stock, location), leaf, 0);
    return found > 0 ? MM_STOCK_READY : found < 0 ? MM_STOCK_ERROR : MM_STOCK_MISSING;
}

static int pack_mount(void *context, MMStockLocation location, const char *leaf, const char *source)
{
    StockMount *stock = context;
    char *path;
    int mounted;
    if (location == MM_STOCK_MANAGED)
        return mount_path(stock, stock->managed, source);
    path = mm_native_child_path_utf8(root(stock, location), leaf);
    if (!path)
    {
        stock->error->vfs_status = MM_VFS_MEMORY;
        return -1;
    }
    mounted = mount_path(stock, path, source);
    free(path);
    return mounted;
}

int marcus_mount_stock(MMVfs *vfs, const char *base, const char *adjacent, const MarcusStockServices *host,
                       MarcusStockMountError *error)
{
    StockMount stock = {0};
    const MarcusStockMountError no_error = {NULL, MM_VFS_OK, MM_MANAGED_PREF_OK, NULL};
    MMStockMount expansion = {NULL, pack_probe, pack_mount};
    MMManagedPreference preferences[MM_STOCK_EXPANSION_COUNT];
    char *text = NULL;
    size_t length = 0, index;
    int media, retail;
    *error = no_error;
    stock.files = vfs;
    stock.base = base;
    stock.adjacent = adjacent;
    stock.host = host;
    stock.error = error;
    expansion.context = &stock;
    media = probe_child(&stock, base, ".marcus-media", 1);
    if (media < 0)
        return MARCUS_STOCK_FAILED;
    retail = mm_vfs_mount_retail_utf8(vfs, base, MM_STOCK_RETAIL_DIRECT, host->report, host->context);
    if (retail != MM_VFS_OK)
    {
        error->source = "3dmovie";
        error->vfs_status = retail;
        return MARCUS_STOCK_FAILED;
    }
    stock.store = host->store_root(host->context);
    if (!stock.store)
        return MARCUS_STOCK_FAILED;
    if (!media && studio_settings_read_string("User", "ExpansionPacks", &text, &length) == MM_INI_ERROR)
        return MARCUS_STOCK_SETTINGS;
    error->preference_result = mm_managed_preferences_read(text, length, preferences, &error->preference_detail);
    free(text);
    if (error->preference_result != MM_MANAGED_PREF_OK)
        return MARCUS_STOCK_SETTINGS;
    for (index = 0; index < MM_STOCK_EXPANSION_COUNT; ++index)
    {
        const MMManagedPreference *pack = preferences + index;
        int mounted;
        stock.definition = mm_stock_expansion_definition((MMStockExpansion)index);
        stock.generation = pack->generation;
        mounted = mm_stock_mount_expansion(media ? MM_STOCK_MEDIA : MM_STOCK_LOOSE, pack->enabled, pack->remove,
                                           stock.definition->source_title, stock.definition->source_folder, &expansion);
        free(stock.managed);
        stock.managed = NULL;
        if (!mounted)
            return MARCUS_STOCK_FAILED;
    }
    return MARCUS_STOCK_OK;
}
