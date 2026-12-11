/* Licensed under the MIT License. */
#include "mm/iso9660.h"
#include "mm/managed_pack.h"
#include "package_json.h"
#include <stdlib.h>
#include <string.h>

#define SOURCE_LIMIT (256UL * 1024 * 1024)
#define ARCHIVE_LIMIT (128UL * 1024 * 1024)

typedef struct InputName
{
    const char *name;
    size_t index;
} InputName;

typedef struct StagedFile
{
    size_t source;
    MMWide size;
    char digest[MM_SHA256_TEXT_BYTES];
} StagedFile;

static int compare_inputs(const void *first, const void *second)
{
    return mm_iso_compare_names(((const InputName *)first)->name, ((const InputName *)second)->name);
}

static MMManagedResult find_sources(const char *const *names, size_t count, const char *const *inputs,
                                    size_t input_count, const MMManagedStageServices *services, StagedFile *files,
                                    const char **detail)
{
    InputName *sorted = NULL;
    size_t index;
    MMManagedResult result = MM_MANAGED_OK;
    if (input_count)
    {
        if (input_count > (size_t)-1 / sizeof(*sorted))
            return MM_MANAGED_MEMORY;
        sorted = (InputName *)malloc(input_count * sizeof(*sorted));
        if (!sorted)
            return MM_MANAGED_MEMORY;
        for (index = 0; index < input_count; ++index)
        {
            sorted[index].name = inputs[index];
            sorted[index].index = index;
        }
        qsort(sorted, input_count, sizeof(*sorted), compare_inputs);
        for (index = 1; index < input_count; ++index)
            if (!compare_inputs(sorted + index - 1, sorted + index))
            {
                result = MM_MANAGED_AMBIGUOUS_SOURCE;
                goto done;
            }
    }
    for (index = 0; index < count; ++index)
    {
        InputName key = {NULL, 0};
        const InputName *input;
        MMManagedFileInfo info;
        key.name = names[index];
        input = sorted ? (const InputName *)bsearch(&key, sorted, input_count, sizeof(*sorted), compare_inputs) : NULL;
        if (input && !services->source_info(services->context, input->index, &info))
        {
            result = MM_MANAGED_HOST_ERROR;
            break;
        }
        if (!input || info.type != MM_MANAGED_REGULAR || info.size.high || !info.size.low ||
            info.size.low > SOURCE_LIMIT)
        {
            *detail = names[index];
            result = MM_MANAGED_INVALID_SOURCE;
            break;
        }
        files[index].source = input->index;
    }
done:
    free(sorted);
    return result;
}

static void append_size(sqlite3_str *out, MMWide size)
{
    char decimal[20];
    char *start = decimal + sizeof(decimal);
    MMU32 words[4];
    words[0] = (MMU32)size.high >> 16;
    words[1] = (MMU32)size.high & 0xffffU;
    words[2] = size.low >> 16;
    words[3] = size.low & 0xffffU;
    do
    {
        MMU32 remainder = 0;
        size_t word;
        for (word = 0; word < 4; ++word)
        {
            const MMU32 part = (remainder << 16) | words[word];
            words[word] = part / 10;
            remainder = part % 10;
        }
        *--start = (char)('0' + remainder);
    } while (words[0] || words[1] || words[2] || words[3]);
    sqlite3_str_append(out, start, (int)(decimal + sizeof(decimal) - start));
}

static MMManagedResult save_manifest(const char *pack, const char *const *names, size_t count, const StagedFile *files,
                                     const MMManagedStageServices *services, int *attempted)
{
    sqlite3_str *out = sqlite3_str_new(NULL);
    char *text;
    int length, status;
    size_t index;
    MMManagedResult result;
    sqlite3_str_appendall(out, "{\n  \"files\": [");
    for (index = 0; index < count; ++index)
    {
        if (index)
            sqlite3_str_appendchar(out, 1, ',');
        sqlite3_str_appendall(out, "\n    {\n      \"name\": ");
        mm_package_json_append_string(out, names[index], strlen(names[index]));
        sqlite3_str_appendall(out, ",\n      \"sha256\": ");
        mm_package_json_append_string(out, files[index].digest, strlen(files[index].digest));
        sqlite3_str_appendall(out, ",\n      \"size\": ");
        append_size(out, files[index].size);
        sqlite3_str_appendall(out, "\n    }");
    }
    if (count)
        sqlite3_str_appendall(out, "\n  ");
    sqlite3_str_appendall(out, "],\n  \"pack\": ");
    mm_package_json_append_string(out, pack, strlen(pack));
    sqlite3_str_appendall(out, ",\n  \"schema\": \"3dmm-managed-pack-1\"\n}\n");
    status = sqlite3_str_errcode(out);
    length = sqlite3_str_length(out);
    text = sqlite3_str_finish(out);
    if (status == SQLITE_TOOBIG || (size_t)length > MM_MANAGED_MANIFEST_LIMIT)
        result = MM_MANAGED_INVALID_JSON;
    else if (!text)
        result = MM_MANAGED_MEMORY;
    else
    {
        *attempted = 1;
        result =
            services->write_manifest(services->context, text, (size_t)length) ? MM_MANAGED_OK : MM_MANAGED_HOST_ERROR;
    }
    sqlite3_free(text);
    return result;
}

MMManagedResult mm_managed_stage(const char *pack, const char *const *names, size_t count, const char *const *inputs,
                                 size_t input_count, const MMManagedStageServices *services, const char **detail)
{
    void *context = services->context;
    StagedFile *files = NULL;
    size_t index, copied = 0;
    int manifest_attempted = 0;
    MMManagedResult result;
    *detail = NULL;
    if (count)
    {
        if (count > (size_t)-1 / sizeof(*files))
            return MM_MANAGED_MEMORY;
        files = (StagedFile *)malloc(count * sizeof(*files));
        if (!files)
            return MM_MANAGED_MEMORY;
    }
    result = find_sources(names, count, inputs, input_count, services, files, detail);
    if (result != MM_MANAGED_OK)
        goto done;
    if (!services->reserve(context))
    {
        result = MM_MANAGED_HOST_ERROR;
        goto done;
    }
    for (index = 0; index < count; ++index)
    {
        const char *name = names[index];
        StagedFile *file = &files[index];
        ++copied;
        if (!services->copy_file(context, file->source, name) ||
            !services->validate_archive(context, name, ARCHIVE_LIMIT) ||
            !services->file_size(context, name, &file->size) || !services->hash_file(context, name, file->digest))
        {
            result = MM_MANAGED_HOST_ERROR;
            break;
        }
    }
    if (result == MM_MANAGED_OK)
        result = save_manifest(pack, names, count, files, services, &manifest_attempted);
    if (result != MM_MANAGED_OK)
    {
        for (index = 0; index < copied; ++index)
            services->discard_file(context, names[index]);
        if (manifest_attempted)
            services->discard_file(context, "pack.json");
        services->discard_directory(context);
    }
done:
    free(files);
    return result;
}

static int remove_iso_import(const char *const *names, size_t count, const MMManagedIsoStageServices *services,
                             int best_effort)
{
    size_t index;
    for (index = 0; index < count; ++index)
        if (!services->remove_import(services->context, names[index], best_effort) && !best_effort)
            return 0;
    return services->remove_import(services->context, NULL, best_effort);
}

MMManagedResult mm_managed_stage_iso(const MMStockIsoSource *source, const MMManagedIsoStageServices *services)
{
    const MMStockExpansionDefinition *definition = mm_stock_expansion_definition(source->pack);
    void *context = services->context;
    const char *output;
    int staged;
    if (!definition)
        return MM_MANAGED_INVALID_SOURCE;
    output = services->reserve(context);
    if (!output)
        return MM_MANAGED_HOST_ERROR;
    staged = mm_stock_import_iso_report(source, output, services->import_error, context) == MM_STOCK_ISO_OK &&
             services->stage_folder(context);
    if (staged && remove_iso_import(definition->archives, definition->archive_count, services, 0))
        return MM_MANAGED_OK;
    remove_iso_import(definition->archives, definition->archive_count, services, 1);
    if (staged)
        services->discard_stage(context);
    return MM_MANAGED_HOST_ERROR;
}
