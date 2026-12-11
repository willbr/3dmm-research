#include "stock_mounts.h"
#include "studio_settings_reader.h"
#include "mm/file_diagnostics.h"
#include "mm/managed_pack.h"
#include "mm/managed_preferences.h"
#include "mm/native_content.h"
#include <stdlib.h>
#include <string.h>

typedef struct StockMount
{
    MMVfs *files;
    const char *base, *adjacent;
    char *store, *catalogue, *managed, *diagnostic;
    int reported;
    const MMStockExpansionDefinition *definition;
    const char *generation;
} StockMount;

static void record_error(StockMount *stock, char *diagnostic)
{
    free(stock->diagnostic);
    stock->diagnostic = diagnostic;
    stock->reported = 1;
}

static void record_message(StockMount *stock, const char *message)
{
    record_error(stock, mm_diagnostic_join(&message, 1));
}

static void directory_error(void *context, MMNativeScanOperation operation, const char *path, int error)
{
    record_error(context, mm_native_content_error(operation, path, error));
}

static void mount_error(StockMount *stock, const char *source, int status)
{
    const char *parts[3];
    if (stock->reported)
        return;
    if (status == MM_VFS_MEMORY)
    {
        record_error(stock, NULL);
        return;
    }
    parts[0] = mm_vfs_error(status);
    parts[1] = " in ";
    parts[2] = source;
    record_error(stock, mm_diagnostic_join(parts, 3));
}

static int set_store_paths(StockMount *stock)
{
    char *selected;
    int error;
    const MMManagedPackRootResult result = mm_managed_pack_root_utf8(studio_settings_ini_path(), getenv("THREEDMM_PACK_DIR"),
                                                                      1, &selected);
    if (result == MM_MANAGED_PACK_ROOT_RELATIVE)
    {
        record_message(stock, "THREEDMM_PACK_DIR must be absolute");
        return 0;
    }
    if (result == MM_MANAGED_PACK_ROOT_MEMORY)
    {
        record_error(stock, NULL);
        return 0;
    }
    stock->store = mm_native_normalized_path_utf8_result(selected, &error);
    if (!stock->store)
        record_error(stock, mm_file_error_is_memory(error) ? NULL : mm_file_path_error("absolute", error, selected, NULL));
    else
    {
        stock->catalogue = mm_native_child_path_utf8(selected, "v3dmm");
        if (!stock->catalogue)
            record_error(stock, NULL);
    }
    free(selected);
    return stock->catalogue != NULL;
}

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
        record_error(stock, NULL);
        return -1;
    }
    found = regular_file ? mm_native_path_is_regular_utf8(path, &error) : mm_native_path_is_directory_utf8(path, &error);
    if (found < 0)
        directory_error(stock, MM_NATIVE_SCAN_STATUS, path, error);
    free(path);
    return found;
}

static int mount_path(StockMount *stock, const char *path, const char *source)
{
    const int status = mm_vfs_mount_directory_utf8(stock->files, source, path, directory_error, stock);
    if (status != MM_VFS_OK)
    {
        mount_error(stock, source, status);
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
        record_error(stock, NULL);
        return -1;
    }
    mounted = mount_path(stock, path, source);
    free(path);
    return mounted;
}

int marcus_mount_stock(MMVfs *vfs, const char *base, const char *adjacent, char **catalogue, char **diagnostic)
{
    StockMount stock = {0};
    MMStockMount expansion = {NULL, pack_probe, pack_mount};
    MMManagedPreference preferences[MM_STOCK_EXPANSION_COUNT];
    MMManagedPreferenceResult preference_result;
    const char *detail = NULL;
    char *text = NULL;
    size_t length = 0, index;
    int media, retail, ready = 0;
    stock.files = vfs;
    stock.base = base;
    stock.adjacent = adjacent;
    expansion.context = &stock;
    media = probe_child(&stock, base, ".marcus-media", 1);
    if (media < 0)
        goto done;
    retail = mm_vfs_mount_retail_utf8(vfs, base, MM_STOCK_RETAIL_DIRECT, directory_error, &stock);
    if (retail != MM_VFS_OK)
    {
        mount_error(&stock, "3dmovie", retail);
        goto done;
    }
    if (!set_store_paths(&stock))
        goto done;
    if (!media && studio_settings_read_string("User", "ExpansionPacks", &text, &length) == MM_INI_ERROR)
    {
        record_message(&stock, "Cannot read Studio's expansion preferences");
        goto done;
    }
    preference_result = mm_managed_preferences_read(text, length, preferences, &detail);
    if (preference_result != MM_MANAGED_PREF_OK)
    {
        record_error(&stock, mm_managed_preference_error(preference_result, detail));
        goto done;
    }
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
            goto done;
    }
    ready = !stock.reported;

done:
    free(text);
    free(stock.store);
    if (ready)
        *catalogue = stock.catalogue;
    else
    {
        free(stock.catalogue);
        if (!stock.reported)
            record_message(&stock, "Cannot mount stock movie content.");
    }
    *diagnostic = stock.diagnostic;
    return ready;
}
