#include "mm/stock_content.h"
#include "mm/content_vfs.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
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

static unsigned char product_byte(const void *units, unsigned unit, size_t index)
{
    /* Preserve Studio's byte comparisons while lending original native rows. */
    return unit == 1 ? ((const unsigned char *)units)[index] :
        (unsigned char)((const unsigned short *)units)[index];
}

static int product_text_equal(const void *units, unsigned unit, size_t offset,
                              const char *ascii, size_t length, int fold)
{
    size_t i;
    for (i = 0; i < length; ++i)
    {
        unsigned char ch = product_byte(units, unit, offset + i);
        if (fold && ch >= 'A' && ch <= 'Z')
            ch = (unsigned char)(ch + ('a' - 'A'));
        if (ch != (unsigned char)ascii[i])
            return 0;
    }
    return 1;
}

static MMStockExpansion identify(const void *text, unsigned unit, size_t offset, size_t length)
{
    static const char *const names[MM_STOCK_EXPANSION_COUNT][2] = {
        {"n3dmm expansion", "n3dmmexp"}, {"doraemon character kit", "doraemon"}, {"expansions", NULL}
    };
    int expansion, alias;
    for (expansion = 0; expansion < MM_STOCK_EXPANSION_COUNT; ++expansion)
        for (alias = 0; alias < 2; ++alias)
        {
            const char *name = names[expansion][alias];
            if (name && strlen(name) == length && product_text_equal(text, unit, offset, name, length, 1))
                return (MMStockExpansion)expansion;
        }
    return MM_STOCK_UNKNOWN_EXPANSION;
}

MMStockExpansion mm_stock_expansion_identify(const char *name, size_t length)
{
    return identify(name, 1, 0, length);
}

MMStockExpansion mm_stock_product_expansion(const MMStockProduct *product)
{
    size_t slash = 0;
    MMStockExpansion expansion;
    while (slash < product->title_length && product_byte(product->title, product->unit, slash) != '/')
        ++slash;
    expansion = identify(product->title, product->unit, 0, slash);
    if (expansion != MM_STOCK_UNKNOWN_EXPANSION || slash == product->title_length)
        return expansion;
    return identify(product->title, product->unit, slash + 1, product->title_length - slash - 1);
}

static int title_starts_with(const MMStockProduct *product, const char *prefix)
{
    const size_t length = strlen(prefix);
    return product->title_length >= length && product_text_equal(product->title, product->unit, 0, prefix, length, 0);
}

static int has_id(const MMStockProduct *product, const char *id, size_t length)
{
    return product->id_length == length && product_text_equal(product->id, product->unit, 0, id, length, 0);
}

static char *expansion_title(const MMStockExpansionProduct *expansion)
{
    const size_t title = strlen(expansion->title), folder = strlen(expansion->folder);
    char *combined;
    if (title > (size_t)-1 - 2 || folder > (size_t)-1 - 2 - title)
        return NULL;
    combined = malloc(title + folder + 2);
    if (combined)
    {
        memcpy(combined, expansion->title, title);
        combined[title] = '/';
        memcpy(combined + title + 1, expansion->folder, folder + 1);
    }
    return combined;
}

MMStockProductsResult mm_stock_publish_products(const MMStockProduct *legacy, size_t count,
    const MMStockExpansionProduct *expansions, MMStockProductVisit *visit, void *context)
{
    static const char base_title[] = "3D Movie Maker/3D Movie";
    static const char portable_title[] = "Virtual3dmm/v3dmm";
    static const MMStockProduct fallback_base = {"2", base_title, 1, sizeof(base_title) - 1, 1};
    static const MMStockProduct fallback_portable = {"6", portable_title, 1, sizeof(portable_title) - 1, 1};
    char ids[MM_STOCK_EXPANSION_COUNT][sizeof(int) * CHAR_BIT + 2];
    char *titles[MM_STOCK_EXPANSION_COUNT] = {NULL};
    MMStockProduct *published;
    size_t i, used = 0;
    int base = 0, portable = 0, pack;
    MMStockProductsResult result = MM_STOCK_PRODUCTS_OK;
    if (count > (size_t)-1 / sizeof(*published) - MM_STOCK_EXPANSION_COUNT - 2)
        return MM_STOCK_PRODUCTS_MEMORY;
    published = malloc((count + MM_STOCK_EXPANSION_COUNT + 2) * sizeof(*published));
    if (!published)
        return MM_STOCK_PRODUCTS_MEMORY;
    for (i = 0; i < count; ++i)
        if (mm_stock_product_expansion(legacy + i) == MM_STOCK_UNKNOWN_EXPANSION)
        {
            published[used++] = legacy[i];
            base |= title_starts_with(legacy + i, "3D Movie Maker/") || title_starts_with(legacy + i, "3DMovie/");
        }
    if (!base)
        published[used++] = fallback_base;
    for (pack = 0; pack < MM_STOCK_EXPANSION_COUNT; ++pack)
    {
        const MMStockExpansionProduct *expansion = expansions + pack;
        MMStockProduct row;
        if ((!expansion->managed_valid && !expansion->external_valid) || !expansion->enabled || expansion->remove)
            continue;
        row.id_length = (size_t)sprintf(ids[pack], "%d", expansion->source_id);
        row.id = ids[pack];
        for (i = 0; i < used; ++i)
            if (has_id(published + i, ids[pack], row.id_length))
            {
                result = MM_STOCK_PRODUCTS_SOURCE_CONFLICT;
                goto done;
            }
        titles[pack] = expansion_title(expansion);
        if (!titles[pack])
        {
            result = MM_STOCK_PRODUCTS_MEMORY;
            goto done;
        }
        row.title = titles[pack];
        row.title_length = strlen(titles[pack]);
        row.unit = 1;
        published[used++] = row;
    }
    for (i = 0; i < used; ++i)
        if (has_id(published + i, "6", 1))
        {
            if (published[i].title_length != sizeof(portable_title) - 1 ||
                !title_starts_with(published + i, portable_title))
            {
                result = MM_STOCK_PRODUCTS_PORTABLE_CONFLICT;
                goto done;
            }
            portable = 1;
        }
    if (!portable)
        published[used++] = fallback_portable;
    for (i = 0; i < used; ++i)
        if (!visit(context, published + i))
        {
            result = MM_STOCK_PRODUCTS_VISITOR;
            break;
        }

done:
    for (pack = 0; pack < MM_STOCK_EXPANSION_COUNT; ++pack)
        free(titles[pack]);
    free(published);
    return result;
}
