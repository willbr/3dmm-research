#include "stock_mounts.h"
#include "archive_file.h"
#include "studio_settings_reader.h"
#include <SDL3/SDL.h>
#include <stdlib.h>

typedef struct StockMount
{
    MMVfs *files;
    const char *base, *adjacent, *managed;
    const MarcusStockServices *host;
    MarcusStockMountError *error;
    size_t pack;
} StockMount;

static const char *root(const StockMount *stock, MMStockLocation location)
{
    return location == MM_STOCK_ADJACENT ? stock->adjacent : stock->base;
}

static int probe_child(StockMount *stock, const char *directory, const char *leaf, int regular_file)
{
    char *path;
    int found;
    if (!*directory)
        return 0;
    if (!leaf)
        return stock->host->probe(stock->host->context, directory, regular_file);
    path = marcus_archive_child_path(directory, leaf);
    if (!path)
    {
        stock->error->vfs_status = MM_VFS_MEMORY;
        return -1;
    }
    found = stock->host->probe(stock->host->context, path, regular_file);
    SDL_free(path);
    return found;
}

static int retail_probe(void *context)
{
    StockMount *stock = context;
    return probe_child(stock, stock->base, NULL, 0);
}

static int mount_path(StockMount *stock, const char *path, const char *source)
{
    const MarcusStockServices *host = stock->host;
    const int status = mm_vfs_mount_directory(stock->files, source, path, host->read_directory, host->context);
    if (status != MM_VFS_OK)
    {
        stock->error->source = source;
        stock->error->vfs_status = status;
        return -1;
    }
    return mm_vfs_mounted(stock->files, source);
}

static int retail_mount(void *context, const char *child, const char *source)
{
    StockMount *stock = context;
    (void)child;
    return mount_path(stock, stock->base, source);
}

static MMStockStatus pack_probe(void *context, MMStockLocation location, const char *leaf)
{
    StockMount *stock = context;
    int found;
    if (location == MM_STOCK_MANAGED)
        return stock->host->managed(stock->host->context, stock->pack, &stock->managed);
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
    path = marcus_archive_child_path(root(stock, location), leaf);
    if (!path)
    {
        stock->error->vfs_status = MM_VFS_MEMORY;
        return -1;
    }
    mounted = mount_path(stock, path, source);
    SDL_free(path);
    return mounted;
}

int marcus_mount_stock(MMVfs *vfs, const char *base, const char *adjacent, const MarcusStockServices *host,
                       MarcusStockMountError *error)
{
    StockMount stock = {0};
    MMStockRetailMount retail = {NULL, retail_probe, NULL, NULL, retail_mount};
    MMStockMount expansion = {NULL, pack_probe, pack_mount};
    const MarcusStockPreference *preferences;
    char *text = NULL;
    size_t length = 0, count;
    int prepared, media;
    stock.files = vfs;
    stock.base = base;
    stock.adjacent = adjacent;
    stock.host = host;
    stock.error = error;
    retail.context = &stock;
    expansion.context = &stock;
    media = probe_child(&stock, base, ".marcus-media", 1);
    if (media < 0 || !mm_stock_mount_retail(MM_STOCK_RETAIL_DIRECT, &retail) || !host->open_store(host->context))
        return MARCUS_STOCK_FAILED;
    if (!media && studio_settings_read_string("User", "ExpansionPacks", &text, &length) == MM_INI_ERROR)
        return MARCUS_STOCK_SETTINGS;
    prepared = host->preferences(host->context, text ? text : "", length, &preferences, &count);
    free(text);
    if (!prepared || count > MM_STOCK_EXPANSION_COUNT)
        return MARCUS_STOCK_FAILED;
    for (stock.pack = 0; stock.pack < count; ++stock.pack)
    {
        const MarcusStockPreference *pack = preferences + stock.pack;
        const MMStockExpansionDefinition *definition = mm_stock_expansion_definition((MMStockExpansion)stock.pack);
        if (!mm_stock_mount_expansion(media ? MM_STOCK_MEDIA : MM_STOCK_LOOSE, pack->enabled, pack->remove,
                                      definition->source_title, definition->source_folder, &expansion))
            return MARCUS_STOCK_FAILED;
    }
    return MARCUS_STOCK_OK;
}
