#include "mm/stock_content.h"
#include "mm/content_vfs.h"
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const nick_archives[] = {
    "NICKACTOR.3TH", "NICKBKGDS.3CN", "NICKBKGDS.3TH", "NICKMTRL.3TH", "NICKMTRLS.3CN",
    "NICKPROP.3TH", "NICKSNDS.3CN", "NICKSOUND.3TH", "NICKTDFS.3CN", "NICKTMPLS.3CN"};
static const char *const doraemon_archives[] = {
    "DORAACTR.3TH", "DORABKGD.3CN", "DORABKGD.3TH", "DORAPROP.3CN", "DORAPROP.3TH", "DORASNDS.3CN",
    "DORASNDS.3TH", "DORATMPL.3CN"};
static const char *const frankie_archives[] = {
    "3DFONTPACK1.3CN", "3DFONTPACK1.3TH", "MTRLPACK1-2.3CN", "MTRLPACK1.3CN", "MTRLPACK1.3TH",
    "MTRLPACK1old.3CN", "SCENEPACK1.3CN", "SCENEPACK1.3TH", "SOLIDMTRLPACK.3CN", "SOLIDMTRLPACK.3TH",
    "SOUNDPACK1.3CN", "SOUNDPACK1.3TH", "TMPLPACK1.3CN", "TMPLPACK1actors.3TH", "WACKYDINGS.3CN",
    "WACKYDINGS.3TH"};

typedef char NickArchiveCountMatches[sizeof(nick_archives) / sizeof(*nick_archives) == MM_NICK_ARCHIVE_COUNT ? 1 : -1];

static const MMStockExpansionDefinition definitions[MM_STOCK_EXPANSION_COUNT] = {
    {"nickelodeon", "Nickelodeon", "N3DMM EXPANSION", "N3DMMExp", 3, nick_archives, MM_NICK_ARCHIVE_COUNT},
    {"doraemon", "Doraemon", "Doraemon Character Kit", "DORAEMON", 4, doraemon_archives,
     sizeof(doraemon_archives) / sizeof(*doraemon_archives)},
    {"frankie", "Frankie's Expansion", "Expansions", "EXPANSIONS", 5, frankie_archives,
     sizeof(frankie_archives) / sizeof(*frankie_archives)}};

const MMStockExpansionDefinition *mm_stock_expansion_definition(MMStockExpansion pack)
{
    return pack >= MM_STOCK_NICK && pack < MM_STOCK_EXPANSION_COUNT ? definitions + pack : NULL;
}

static unsigned short native_character(const void *units, unsigned unit, size_t index)
{
    return unit == 1 ? ((const unsigned char *)units)[index] : ((const unsigned short *)units)[index];
}

static int root_separator(unsigned short ch)
{
    return ch == '/' || ch == '\\';
}

int mm_stock_content_root_valid(const void *path, size_t length, unsigned unit, int windows)
{
    unsigned short first, second;
    size_t i;
    if ((unit != 1 && unit != 2) || length > MM_STOCK_CONTENT_ROOT_LIMIT)
        return 0;
    if (!length)
        return 1;
    for (i = 0; i < length; ++i)
        if (!native_character(path, unit, i))
            return 0;
    first = native_character(path, unit, 0);
    if (!windows)
        return first == '/';
    if (length < 3)
        return 0;
    second = native_character(path, unit, 1);
    if (root_separator(first) && root_separator(second))
        return 1;
    return ((first >= 'a' && first <= 'z') || (first >= 'A' && first <= 'Z')) && second == ':' &&
           root_separator(native_character(path, unit, 2));
}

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

static const char retail_source[] = "3dmovie";

typedef struct RetailChildren
{
    const MMStockRetailMount *host;
    int mounted;
} RetailChildren;

static int mount_retail_child(void *context, const char *child)
{
    RetailChildren *children = context;
    char key[sizeof(retail_source)];
    if (mm_vfs_source_key(child, NULL, key, sizeof(key)) && !strcmp(key, retail_source))
        children->mounted = children->host->mount(children->host->context, child, retail_source);
    return children->mounted == 0;
}

int mm_stock_mount_retail(MMStockRetailLayout layout, const MMStockRetailMount *host)
{
    RetailChildren children;
    int status = host->root_exists(host->context);
    if (status <= 0)
        return status == 0;
    if (layout == MM_STOCK_RETAIL_DIRECT)
        return host->mount(host->context, NULL, retail_source) >= 0;
    status = host->file_exists(host->context, "BKGDS.3CN");
    if (!status)
        status = host->file_exists(host->context, "bkgds.3cn");
    if (status)
        return status > 0 && host->mount(host->context, NULL, retail_source) >= 0;
    children.host = host;
    children.mounted = 0;
    status = host->scan_directories(host->context, mount_retail_child, &children);
    return status >= 0 && children.mounted >= 0;
}

static unsigned char product_byte(const void *units, unsigned unit, size_t index)
{
    /* Preserve Studio's byte comparisons while lending original native rows. */
    return (unsigned char)native_character(units, unit, index);
}

static unsigned char ascii_lower(unsigned char ch)
{
    return ch >= 'A' && ch <= 'Z' ? (unsigned char)(ch + ('a' - 'A')) : ch;
}

static int product_text_equal(const void *units, unsigned unit, size_t offset,
                              const char *ascii, size_t length, int fold)
{
    size_t i;
    for (i = 0; i < length; ++i)
    {
        unsigned char ch = product_byte(units, unit, offset + i);
        unsigned char other = (unsigned char)ascii[i];
        if (fold ? ascii_lower(ch) != ascii_lower(other) : ch != other)
            return 0;
    }
    return 1;
}

static MMStockExpansion identify(const void *text, unsigned unit, size_t offset, size_t length)
{
    int expansion;
    for (expansion = 0; expansion < MM_STOCK_EXPANSION_COUNT; ++expansion)
    {
        const MMStockExpansionDefinition *definition = definitions + expansion;
        const char *title = definition->source_title, *folder = definition->source_folder;
        if ((strlen(title) == length && product_text_equal(text, unit, offset, title, length, 1)) ||
            (strlen(folder) == length && product_text_equal(text, unit, offset, folder, length, 1)))
            return (MMStockExpansion)expansion;
    }
    return MM_STOCK_UNKNOWN_EXPANSION;
}

MMStockExpansion mm_stock_expansion_identify(const char *name, size_t length)
{
    return identify(name, 1, 0, length);
}

typedef struct ExternalArchiveCheck
{
    const char *const *required;
    size_t count, remaining;
    unsigned char *found;
} ExternalArchiveCheck;

static int check_external_archive(void *context, const MMVfsMount *file)
{
    ExternalArchiveCheck *check = (ExternalArchiveCheck *)context;
    const size_t length = strlen(file->name);
    size_t i;
    for (i = 0; i < check->count && check->remaining; ++i)
        if (!check->found[i] && strlen(check->required[i]) == length &&
            product_text_equal(file->name, 1, 0, check->required[i], length, 1))
        {
            check->found[i] = 1;
            --check->remaining;
        }
    return 1;
}

int mm_stock_inspect_external(MMStockProbe probe, MMVfsDirectoryRead *read, void *context, const char *title,
                              const char *folder, const char *const *required, size_t count,
                              MMStockStatus *status, const char **child)
{
    const char *candidate;
    MMStockStatus result = mm_stock_find_directory(probe, context, MM_STOCK_CONTENT, title, folder, &candidate);
    if (result == MM_STOCK_ERROR)
        return MM_VFS_IO;
    if (result == MM_STOCK_READY)
    {
        ExternalArchiveCheck check = {NULL, 0, 0, NULL};
        int error;
        check.required = required;
        check.count = check.remaining = count;
        if (count)
        {
            check.found = calloc(count, sizeof(*check.found));
            if (!check.found)
                return MM_VFS_MEMORY;
        }
        error = read(context, candidate, check_external_archive, &check);
        free(check.found);
        if (error != MM_VFS_OK)
            return error;
        if (check.remaining)
            result = MM_STOCK_INVALID;
    }
    *status = result;
    *child = candidate;
    return MM_VFS_OK;
}

MMStockAccess mm_stock_resolve_access(const char *short_name, size_t short_length, const char *title,
                                      size_t title_length, const MMStockAccessState packs[MM_STOCK_EXPANSION_COUNT],
                                      const char **path)
{
    const MMStockAccessState *pack;
    MMStockExpansion index = mm_stock_expansion_identify(short_name, short_length);
    if (index == MM_STOCK_UNKNOWN_EXPANSION)
        index = mm_stock_expansion_identify(title, title_length);
    if (index == MM_STOCK_UNKNOWN_EXPANSION)
        return MM_STOCK_ACCESS_LEGACY;
    pack = &packs[index];
    if (pack->remove || (!pack->enabled && (pack->managed != MM_STOCK_MISSING || pack->external != MM_STOCK_MISSING)))
        return MM_STOCK_ACCESS_DISABLED;
    if (pack->managed == MM_STOCK_MISSING)
        return MM_STOCK_ACCESS_LEGACY;
    *path = pack->managed_path;
    return pack->managed == MM_STOCK_READY ? MM_STOCK_ACCESS_AVAILABLE : MM_STOCK_ACCESS_MISSING;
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

MMStockExpansion mm_stock_product_source_id(const MMStockProduct *product, int *source_id)
{
    const MMStockExpansion expansion = mm_stock_product_expansion(product);
    size_t position = 0;
    int value = 0;
    if (expansion == MM_STOCK_UNKNOWN_EXPANSION)
        return expansion;
    while (position < product->id_length && isspace(product_byte(product->id, product->unit, position)))
        ++position;
    if (position < product->id_length && product_byte(product->id, product->unit, position) == '+')
        ++position;
    for (; position < product->id_length; ++position)
    {
        const int digit = product_byte(product->id, product->unit, position) - '0';
        if (digit < 0 || digit > 9 || value > (INT_MAX - digit) / 10)
            return MM_STOCK_UNKNOWN_EXPANSION;
        value = value * 10 + digit;
    }
    if (!value)
        return MM_STOCK_UNKNOWN_EXPANSION;
    *source_id = value;
    return expansion;
}

static int read_registry_products(unsigned unit, MMStockRegistryRead *read, void *source,
                                  MMStockProductVisit *visit, void *destination)
{
    unsigned long index;
    if (unit != 1 && unit != 2)
        return 0;
    for (index = 0;; ++index)
    {
        MMStockRegistryValue value;
        MMStockProduct product;
        const unsigned char *title;
        size_t length = 0;
        const MMStockRegistryReadResult result = read(source, index, &value);
        if (result == MM_STOCK_REGISTRY_DONE)
            return 1;
        if (result == MM_STOCK_REGISTRY_OVERSIZED)
            continue;
        if (result != MM_STOCK_REGISTRY_VALUE)
            return 0;
        if (!value.is_string || value.name_length > MM_STOCK_PRODUCT_FIELD_LIMIT ||
            value.data_bytes > (MM_STOCK_PRODUCT_FIELD_LIMIT + 1) * unit || value.data_bytes % unit)
            continue;
        title = value.data;
        while (length < value.data_bytes && (title[length] || (unit == 2 && title[length + 1])))
            length += unit;
        if (length / unit > MM_STOCK_PRODUCT_FIELD_LIMIT)
            continue;
        product.id = value.name;
        product.id_length = value.name_length;
        product.title = value.data;
        product.title_length = length / unit;
        product.unit = unit;
        if (!visit(destination, &product))
            return 0;
    }
}

int mm_stock_read_registry_products(unsigned unit, MMStockRegistryRead *read, MMStockProductVisit *visit, void *context)
{
    return read_registry_products(unit, read, context, visit, context);
}

MMStockTsvResult mm_stock_parse_products_tsv(const char *bytes, size_t length, MMStockProductVisit *visit, void *context)
{
    if (length > MM_STOCK_PRODUCTS_TSV_LIMIT || (length && memchr(bytes, '\0', length)))
        return MM_STOCK_TSV_INVALID;
    while (length)
    {
        const char *newline = memchr(bytes, '\n', length);
        size_t line_length = newline ? (size_t)(newline - bytes) : length;
        const size_t consumed = line_length + (newline != NULL);
        if (line_length && bytes[line_length - 1] == '\r')
            --line_length;
        if (line_length && *bytes != '#')
        {
            const char *tab = memchr(bytes, '\t', line_length);
            MMStockProduct product;
            if (!tab)
                return MM_STOCK_TSV_INVALID;
            product.id_length = (size_t)(tab - bytes);
            product.title_length = line_length - product.id_length - 1;
            if (!product.id_length || product.id_length > MM_STOCK_PRODUCT_FIELD_LIMIT ||
                !product.title_length || product.title_length > MM_STOCK_PRODUCT_FIELD_LIMIT ||
                memchr(tab + 1, '\t', product.title_length) || memchr(bytes, '\r', line_length))
                return MM_STOCK_TSV_INVALID;
            product.id = bytes;
            product.title = tab + 1;
            product.unit = 1;
            if (!visit(context, &product))
                return MM_STOCK_TSV_VISITOR;
        }
        bytes += consumed;
        length -= consumed;
    }
    return MM_STOCK_TSV_OK;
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

static char *expansion_title(const MMStockExpansionDefinition *definition)
{
    const size_t title = strlen(definition->source_title), folder = strlen(definition->source_folder);
    char *combined;
    if (title > (size_t)-1 - 2 || folder > (size_t)-1 - 2 - title)
        return NULL;
    combined = malloc(title + folder + 2);
    if (combined)
    {
        memcpy(combined, definition->source_title, title);
        combined[title] = '/';
        memcpy(combined + title + 1, definition->source_folder, folder + 1);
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
        titles[pack] = expansion_title(definitions + pack);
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

struct MMStockProductSnapshot
{
    /* Each row owns a single allocation starting at its ID. */
    MMStockProduct *rows;
    size_t count, capacity;
    unsigned unit;
};

static MMStockProductSnapshot *new_product_snapshot(unsigned unit)
{
    MMStockProductSnapshot *snapshot = calloc(1, sizeof(*snapshot));
    if (snapshot)
        snapshot->unit = unit;
    return snapshot;
}

void mm_stock_product_snapshot_close(MMStockProductSnapshot *snapshot)
{
    size_t i;
    if (!snapshot)
        return;
    for (i = 0; i < snapshot->count; ++i)
        free((void *)snapshot->rows[i].id);
    free(snapshot->rows);
    free(snapshot);
}

size_t mm_stock_product_snapshot_count(const MMStockProductSnapshot *snapshot)
{
    return snapshot ? snapshot->count : 0;
}

const MMStockProduct *mm_stock_product_snapshot_at(const MMStockProductSnapshot *snapshot, size_t index)
{
    return index < mm_stock_product_snapshot_count(snapshot) ? snapshot->rows + index : NULL;
}

int mm_stock_product_snapshot_read_reverse(void *context, size_t index, MMStockProduct *out)
{
    const MMStockProductSnapshot *snapshot = context;
    const size_t count = mm_stock_product_snapshot_count(snapshot);
    if (index >= count)
        return 0;
    *out = snapshot->rows[count - 1 - index];
    return 1;
}

static void copy_product_field(void *out, unsigned unit, const void *text, size_t length, unsigned text_unit)
{
    size_t i;
    if (!length)
        return;
    if (unit == text_unit)
        memcpy(out, text, length * unit);
    else
        for (i = 0; i < length; ++i)
            ((unsigned short *)out)[i] = ((const unsigned char *)text)[i];
}

static int reserve_product_row(MMStockProductSnapshot *snapshot)
{
    size_t capacity;
    MMStockProduct *rows;
    if (snapshot->count < snapshot->capacity)
        return 1;
    capacity = snapshot->capacity ? snapshot->capacity * 2 : 8;
    if (capacity <= snapshot->capacity || capacity > (size_t)-1 / sizeof(*rows))
        return 0;
    rows = realloc(snapshot->rows, capacity * sizeof(*rows));
    if (!rows)
        return 0;
    snapshot->rows = rows;
    snapshot->capacity = capacity;
    return 1;
}

static int keep_product(void *context, const MMStockProduct *row)
{
    MMStockProductSnapshot *snapshot = context;
    const size_t title_offset = (row->id_length + 1) * snapshot->unit;
    unsigned char *fields;
    MMStockProduct *copy;
    if (!reserve_product_row(snapshot))
        return 0;
    fields = calloc(row->id_length + row->title_length + 2, snapshot->unit);
    if (!fields)
        return 0;
    copy_product_field(fields, snapshot->unit, row->id, row->id_length, row->unit);
    copy_product_field(fields + title_offset, snapshot->unit, row->title, row->title_length, row->unit);
    copy = snapshot->rows + snapshot->count++;
    *copy = *row;
    copy->id = fields;
    copy->title = fields + title_offset;
    copy->unit = snapshot->unit;
    return 1;
}

int mm_stock_product_snapshot_read_registry(unsigned unit, MMStockRegistryRead *read, void *context,
                                             MMStockProductSnapshot **out)
{
    MMStockProductSnapshot *snapshot;
    if ((unit != 1 && unit != 2) || !read || !out)
        return 0;
    snapshot = new_product_snapshot(unit);
    if (!snapshot)
        return 0;
    if (!read_registry_products(unit, read, context, keep_product, snapshot))
    {
        mm_stock_product_snapshot_close(snapshot);
        return 0;
    }
    *out = snapshot;
    return 1;
}

MMStockTsvResult mm_stock_product_snapshot_parse_tsv(const char *bytes, size_t length, unsigned unit,
                                                     MMStockProductSnapshot **out)
{
    MMStockProductSnapshot *snapshot;
    MMStockTsvResult result;
    if ((unit != 1 && unit != 2) || (length && !bytes) || !out)
        return MM_STOCK_TSV_INVALID;
    snapshot = new_product_snapshot(unit);
    if (!snapshot)
        return MM_STOCK_TSV_VISITOR;
    result = mm_stock_parse_products_tsv(bytes, length, keep_product, snapshot);
    if (result != MM_STOCK_TSV_OK)
    {
        mm_stock_product_snapshot_close(snapshot);
        return result;
    }
    *out = snapshot;
    return MM_STOCK_TSV_OK;
}

MMStockProductsResult mm_stock_product_snapshot_create(const MMStockProduct *legacy, size_t count,
    const MMStockExpansionProduct *expansions, unsigned unit, MMStockProductSnapshot **out)
{
    MMStockProductSnapshot *snapshot;
    MMStockProductsResult result;
    size_t i;
    if ((unit != 1 && unit != 2) || (count && !legacy) || !expansions || !out)
        return MM_STOCK_PRODUCTS_INVALID;
    if (count > (size_t)-1 / sizeof(MMStockProduct) - MM_STOCK_EXPANSION_COUNT - 2)
        return MM_STOCK_PRODUCTS_MEMORY;
    for (i = 0; i < count; ++i)
    {
        const MMStockProduct *row = legacy + i;
        if ((row->unit != unit && row->unit != 1) || row->id_length > MM_STOCK_PRODUCT_FIELD_LIMIT ||
            row->title_length > MM_STOCK_PRODUCT_FIELD_LIMIT || (row->id_length && !row->id) ||
            (row->title_length && !row->title))
            return MM_STOCK_PRODUCTS_INVALID;
    }
    snapshot = new_product_snapshot(unit);
    if (!snapshot)
        return MM_STOCK_PRODUCTS_MEMORY;
    snapshot->capacity = count + MM_STOCK_EXPANSION_COUNT + 2;
    snapshot->rows = malloc(snapshot->capacity * sizeof(*snapshot->rows));
    if (!snapshot->rows)
    {
        mm_stock_product_snapshot_close(snapshot);
        return MM_STOCK_PRODUCTS_MEMORY;
    }
    result = mm_stock_publish_products(legacy, count, expansions, keep_product, snapshot);
    if (result != MM_STOCK_PRODUCTS_OK)
    {
        mm_stock_product_snapshot_close(snapshot);
        return result == MM_STOCK_PRODUCTS_VISITOR ? MM_STOCK_PRODUCTS_MEMORY : result;
    }
    *out = snapshot;
    return MM_STOCK_PRODUCTS_OK;
}

MMStockProductsResult mm_stock_product_snapshot_publish(const MMStockProductSnapshot *legacy,
    const MMStockExpansionProduct *expansions, unsigned unit, MMStockProductSnapshot **out)
{
    return mm_stock_product_snapshot_create(legacy ? legacy->rows : NULL, mm_stock_product_snapshot_count(legacy),
                                            expansions, unit, out);
}
