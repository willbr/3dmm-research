/* Licensed under the MIT License. */
#include "mm/iso_cache_plan.h"
#include "mm/runtime_math.h"
#include <stdlib.h>
#include <string.h>

static const char product_path[] = "Microsoft Kids/3D Movie Maker/";
static const char manifest_header[] = "3DMM ISO cache v1\n";

struct MMIsoCachePlan
{
    MMIsoCacheFile **files;
    size_t count, capacity;
    int lowercase_product;
    char key[17];
    char *manifest;
};

static char lowercase(char ch)
{
    return ch >= 'A' && ch <= 'Z' ? (char)(ch + ('a' - 'A')) : ch;
}

static size_t file_position(const MMIsoCachePlan *plan, const char *path, int *found)
{
    size_t first = 0, last = plan->count;
    while (first < last)
    {
        size_t middle = first + (last - first) / 2;
        if (mm_iso_compare_names(plan->files[middle]->path, path) < 0)
            first = middle + 1;
        else
            last = middle;
    }
    *found = first < plan->count && !mm_iso_compare_names(plan->files[first]->path, path);
    return first;
}

static MMIsoCacheResult insert_file(MMIsoCachePlan *plan, const MMIsoCacheFile *file, MMIsoCacheResult conflict)
{
    int found;
    size_t index = file_position(plan, file->path, &found);
    MMIsoCacheFile *copy;
    if (found)
        return conflict;
    if (plan->count == plan->capacity)
    {
        size_t capacity = plan->capacity ? plan->capacity * 2 : 32;
        MMIsoCacheFile **files;
        if (capacity < plan->capacity || capacity > (size_t)-1 / sizeof(*files))
            return MM_ISO_CACHE_MEMORY;
        files = (MMIsoCacheFile **)realloc(plan->files, capacity * sizeof(*files));
        if (!files)
            return MM_ISO_CACHE_MEMORY;
        plan->files = files;
        plan->capacity = capacity;
    }
    copy = (MMIsoCacheFile *)malloc(sizeof(*copy));
    if (!copy)
        return MM_ISO_CACHE_MEMORY;
    *copy = *file;
    memmove(plan->files + index + 1, plan->files + index, (plan->count - index) * sizeof(*plan->files));
    plan->files[index] = copy;
    ++plan->count;
    return MM_ISO_CACHE_OK;
}

MMIsoCachePlan *mm_iso_cache_plan_create(int lowercase_product)
{
    MMIsoCachePlan *plan = (MMIsoCachePlan *)calloc(1, sizeof(*plan));
    if (plan)
        plan->lowercase_product = lowercase_product;
    return plan;
}

void mm_iso_cache_plan_destroy(MMIsoCachePlan *plan)
{
    size_t i;
    if (!plan)
        return;
    for (i = 0; i < plan->count; ++i)
        free(plan->files[i]);
    free(plan->files);
    free(plan->manifest);
    free(plan);
}

MMIsoCacheFolder mm_iso_cache_folder(const MMIsoRecord *folder)
{
    if (folder->directory)
    {
        if (!mm_iso_compare_names(folder->name, "3dmovie"))
            return MM_ISO_CACHE_PRODUCT;
        if (!mm_iso_compare_names(folder->name, "samples"))
            return MM_ISO_CACHE_SAMPLES;
        if (!mm_iso_compare_names(folder->name, "setup"))
            return MM_ISO_CACHE_SETUP;
        if (!mm_iso_compare_names(folder->name, "pss"))
            return MM_ISO_CACHE_SUPPORT;
    }
    return MM_ISO_CACHE_SKIP;
}

MMIsoCacheResult mm_iso_cache_add_file(MMIsoCachePlan *plan, MMIsoCacheFolder folder, const MMIsoRecord *record)
{
    MMIsoCacheFile file = {0};
    char name[MM_ISO_NAME_MAX + 1];
    const char *extension, *prefix, *output;
    size_t i, prefix_length;
    if (record->directory)
        return MM_ISO_CACHE_OK;
    for (i = 0; record->name[i]; ++i)
        name[i] = lowercase(record->name[i]);
    name[i] = '\0';
    extension = strrchr(name, '.');
    if (!extension || extension == name)
        extension = "";
    output = record->name;
    if (folder == MM_ISO_CACHE_PRODUCT && strcmp(extension, ".exe"))
    {
        prefix = product_path;
        if (plan->lowercase_product)
            output = name;
    }
    else if (folder == MM_ISO_CACHE_SAMPLES && !strcmp(extension, ".3mm"))
        prefix = "Microsoft Kids/Users/Melanie/";
    else if (folder == MM_ISO_CACHE_SETUP && (!strcmp(name, "comic.ttf") || !strcmp(name, "comicbd.ttf")))
        prefix = "fonts/";
    else if (folder == MM_ISO_CACHE_SUPPORT && !strncmp(name, "3dmm.", 5))
        prefix = product_path;
    else
        return MM_ISO_CACHE_OK;
    prefix_length = strlen(prefix);
    memcpy(file.path, prefix, prefix_length);
    memcpy(file.path + prefix_length, output, i + 1);
    file.sector = record->sector;
    file.bytes = record->bytes;
    return insert_file(plan, &file, MM_ISO_CACHE_DUPLICATE);
}

const char *mm_iso_cache_missing_file(const MMIsoCachePlan *plan)
{
    static const char *const required[] = {"3dmovie.chk", "bldgdata.chk", "bldghd.chk", "building.chk", "studio.chk",
                                           "shared.chk",  "sharecd.chk",  "help.chk",   "helpaud.chk",  "tmpls.3cn",
                                           "bkgds.3cn",   "mtrls.3cn",    "tdfs.3cn",   "snds.3cn"};
    char path[sizeof(product_path) + MM_ISO_NAME_MAX];
    size_t i;
    memcpy(path, product_path, sizeof(product_path) - 1);
    for (i = 0; i < sizeof(required) / sizeof(required[0]); ++i)
    {
        int found;
        memcpy(path + sizeof(product_path) - 1, required[i], strlen(required[i]) + 1);
        file_position(plan, path, &found);
        if (!found)
            return required[i];
    }
    return NULL;
}

MMIsoCacheScanResult mm_iso_cache_scan_disc(int lowercase_product, MMWide image_bytes, MMIsoReadAt read_at,
    void *context, const MMIsoRecord *root_record, MMIsoCachePlan **out)
{
    MMIsoCacheScanResult result = {MM_ISO_OK, MM_ISO_CACHE_OK, NULL};
    MMIsoCachePlan *plan = mm_iso_cache_plan_create(lowercase_product);
    MMIsoDirectory *root;
    size_t i;
    if (!plan)
    {
        result.cache = MM_ISO_CACHE_MEMORY;
        return result;
    }
    result.directory = mm_iso_read_directory(image_bytes, read_at, context, root_record, &root);
    if (result.directory == MM_ISO_OK)
    {
        for (i = 0; i < mm_iso_directory_count(root); ++i)
        {
            const MMIsoRecord *folder = mm_iso_directory_at(root, i);
            const MMIsoCacheFolder kind = mm_iso_cache_folder(folder);
            MMIsoDirectory *entries;
            size_t j;
            if (kind == MM_ISO_CACHE_SKIP)
                continue;
            result.directory = mm_iso_read_directory(image_bytes, read_at, context, folder, &entries);
            if (result.directory != MM_ISO_OK)
                break;
            for (j = 0; j < mm_iso_directory_count(entries) && result.cache == MM_ISO_CACHE_OK; ++j)
                result.cache = mm_iso_cache_add_file(plan, kind, mm_iso_directory_at(entries, j));
            mm_iso_directory_destroy(entries);
            if (result.cache != MM_ISO_CACHE_OK)
                break;
        }
        mm_iso_directory_destroy(root);
    }
    if (result.directory == MM_ISO_OK && result.cache == MM_ISO_CACHE_OK)
    {
        result.missing_file = mm_iso_cache_missing_file(plan);
        if (!result.missing_file)
        {
            *out = plan;
            return result;
        }
    }
    mm_iso_cache_plan_destroy(plan);
    return result;
}

static int relative_path(const char *name, size_t length)
{
    size_t first = 0, end;
    if (!length || length >= sizeof(((MMIsoCacheFile *)0)->path))
        return 0;
    for (end = 0; end < length; ++end)
    {
        if (name[end] == '/')
        {
            if (!mm_iso_leaf(name + first, end - first))
                return 0;
            first = end + 1;
        }
    }
    return mm_iso_leaf(name + first, length - first);
}

static void hash_bytes(MMRuntimeCounter *hash, const void *input, size_t count)
{
    const unsigned char *bytes = (const unsigned char *)input;
    size_t i;
    /* FNV-1a's 64-bit prime is 0x00000100000001b3. */
    for (i = 0; i < count; ++i)
    {
        MMU32 low = hash->low ^ bytes[i];
        MMRuntimeCounter product = mm_runtime_counter_multiply(low, 435);
        hash->high = product.high + hash->high * 435 + (low << 8);
        hash->low = product.low;
    }
}

static void write_key(char *key, MMRuntimeCounter hash)
{
    static const char hex[] = "0123456789abcdef";
    unsigned i;
    for (i = 0; i < 8; ++i)
    {
        key[7 - i] = hex[hash.high & 15];
        key[15 - i] = hex[hash.low & 15];
        hash.high >>= 4;
        hash.low >>= 4;
    }
    key[16] = '\0';
}

static char *write_decimal(char *out, size_t value)
{
    char digits[sizeof(value) * CHAR_BIT];
    size_t count = 0;
    do
    {
        digits[count++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    while (count)
        *out++ = digits[--count];
    return out;
}

static MMIsoCacheResult build_manifest(MMIsoCachePlan *plan)
{
    size_t row_max = sizeof(plan->files[0]->path) + sizeof(size_t) * CHAR_BIT + 1;
    size_t header_bytes = sizeof(manifest_header) - 1 + sizeof(plan->key);
    size_t i;
    char *out;
    if (plan->count > ((size_t)-1 - header_bytes - 1) / row_max)
        return MM_ISO_CACHE_MEMORY;
    plan->manifest = (char *)malloc(header_bytes + plan->count * row_max + 1);
    if (!plan->manifest)
        return MM_ISO_CACHE_MEMORY;
    out = plan->manifest;
    memcpy(out, manifest_header, sizeof(manifest_header) - 1);
    out += sizeof(manifest_header) - 1;
    memcpy(out, plan->key, sizeof(plan->key) - 1);
    out += sizeof(plan->key) - 1;
    *out++ = '\n';
    for (i = 0; i < plan->count; ++i)
    {
        const MMIsoCacheFile *file = plan->files[i];
        size_t length = strlen(file->path);
        memcpy(out, file->path, length);
        out += length;
        *out++ = '\t';
        out = write_decimal(out, file->bytes);
        *out++ = '\n';
    }
    *out = '\0';
    return MM_ISO_CACHE_OK;
}

MMIsoCacheResult mm_iso_cache_finish(MMIsoCachePlan *plan, const char *source_path, const char *source_size,
                                     const char *source_stamp, const MMIsoCacheSupplement *supplements, size_t count)
{
    static const char lowercase_marker[] = "lowercase-product-names";
    MMRuntimeCounter hash = {0x84222325UL, 0xcbf29ce4UL};
    size_t i;
    hash_bytes(&hash, source_path, strlen(source_path));
    hash_bytes(&hash, source_size, strlen(source_size));
    hash_bytes(&hash, source_stamp, strlen(source_stamp));
    if (plan->lowercase_product)
        hash_bytes(&hash, lowercase_marker, sizeof(lowercase_marker) - 1);
    for (i = 0; i < count; ++i)
    {
        const MMIsoCacheSupplement *supplement = &supplements[i];
        MMIsoCacheFile file = {0};
        MMIsoCacheResult result;
        if (!relative_path(supplement->name, supplement->name_length) || (!supplement->data && supplement->bytes))
            return MM_ISO_CACHE_BAD_SUPPLEMENT;
        memcpy(file.path, supplement->name, supplement->name_length);
        file.data = supplement->data;
        file.bytes = supplement->bytes;
        result = insert_file(plan, &file, MM_ISO_CACHE_SUPPLEMENT_CONFLICT);
        if (result != MM_ISO_CACHE_OK)
            return result;
        hash_bytes(&hash, supplement->name, supplement->name_length);
        hash_bytes(&hash, supplement->data, supplement->bytes);
    }
    write_key(plan->key, hash);
    return build_manifest(plan);
}

const char *mm_iso_cache_key(const MMIsoCachePlan *plan)
{
    return plan->key;
}

const char *mm_iso_cache_manifest(const MMIsoCachePlan *plan)
{
    return plan->manifest;
}

size_t mm_iso_cache_file_count(const MMIsoCachePlan *plan)
{
    return plan->count;
}

const MMIsoCacheFile *mm_iso_cache_file_at(const MMIsoCachePlan *plan, size_t index)
{
    return plan->files[index];
}
