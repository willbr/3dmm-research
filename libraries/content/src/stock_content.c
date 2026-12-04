#include "mm/stock_content.h"
#include "mm/content_vfs.h"
#include <string.h>

MMStockStatus mm_stock_find_directory(MMStockProbe probe, void *context, MMStockLocation location,
                                      const char *first, const char *second, const char **child)
{
    MMStockStatus status = probe(context, location, first);
    if (status == MM_STOCK_MISSING && second)
    {
        first = second;
        status = probe(context, location, first);
    }
    *child = status == MM_STOCK_READY ? first : NULL;
    return status;
}

static int mount_ready(const MMStockMount *host, MMStockStatus status, MMStockLocation location,
                       const char *child, const char *source)
{
    if (status == MM_STOCK_READY)
        return host->mount(host->context, location, child, source);
    return status == MM_STOCK_ERROR ? -1 : 0;
}

static int mount_directory(const MMStockMount *host, MMStockLocation location,
                           const char *first, const char *second, const char *source)
{
    const char *child;
    MMStockStatus status = mm_stock_find_directory(host->probe, host->context, location, first, second, &child);
    return mount_ready(host, status, location, child, source);
}

int mm_stock_mount_expansion(MMStockLayout layout, int enabled, int remove, const char *title, const char *folder,
                             const MMStockMount *host)
{
    MMStockStatus managed;
    int mounted;
    if (layout == MM_STOCK_MEDIA)
        return mount_directory(host, MM_STOCK_ADJACENT, title, NULL, folder) >= 0;
    if (!enabled || remove)
        return 1;
    managed = host->probe(host->context, MM_STOCK_MANAGED, NULL);
    if (managed != MM_STOCK_MISSING)
        return mount_ready(host, managed, MM_STOCK_MANAGED, NULL, folder) >= 0;
    if (layout == MM_STOCK_CATALOGUE)
        return mount_ready(host, host->probe(host->context, MM_STOCK_EXTERNAL, NULL), MM_STOCK_EXTERNAL, NULL, folder) >= 0;
    mounted = mount_directory(host, MM_STOCK_CONTENT, folder, title, folder);
    if (mounted != 0)
        return mounted > 0;
    return mount_directory(host, MM_STOCK_ADJACENT, folder, title, folder) >= 0;
}

int mm_stock_mount_retail(MMStockRetailLayout layout, const MMStockRetailMount *host)
{
    static const char retail[] = "3dmovie";
    const char *child;
    char key[sizeof(retail)];
    int status = host->root_exists(host->context);
    if (status <= 0)
        return status == 0;
    if (layout == MM_STOCK_RETAIL_DIRECT)
        return host->mount(host->context, NULL, retail) >= 0;
    status = host->file_exists(host->context, "BKGDS.3CN");
    if (!status)
        status = host->file_exists(host->context, "bkgds.3cn");
    if (status)
        return status > 0 && host->mount(host->context, NULL, retail) >= 0;
    while ((status = host->next_directory(host->context, &child)) > 0)
        if (mm_vfs_source_key(child, NULL, key, sizeof(key)) && !strcmp(key, retail))
        {
            status = host->mount(host->context, child, retail);
            if (status)
                return status > 0;
        }
    return status == 0;
}
