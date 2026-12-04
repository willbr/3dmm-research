#include "mm/stock_content.h"
#include <stddef.h>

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
