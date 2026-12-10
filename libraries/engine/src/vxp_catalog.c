/* Licensed under the MIT License. */
#include "mm/vxp_catalog.h"
#include <stdlib.h>
#include <string.h>

struct MMVxpFiles
{
    MMVxpFile *rows;
    size_t count, capacity;
};

MMVxpFiles *mm_vxp_files_create(void)
{
    return calloc(1, sizeof(MMVxpFiles));
}

void mm_vxp_files_close(MMVxpFiles *files)
{
    if (files)
    {
        size_t i;
        for (i = 0; i < files->count; ++i)
        {
            free((void *)files->rows[i].name);
            free((void *)files->rows[i].stamp);
        }
        free(files->rows);
        free(files);
    }
}

static char *copy_text(const char *text)
{
    const size_t bytes = strlen(text) + 1;
    char *copy = malloc(bytes);
    if (copy)
        memcpy(copy, text, bytes);
    return copy;
}

int mm_vxp_files_append(MMVxpFiles *files, const MMVxpFile *entry)
{
    MMVxpFile row = *entry;
    const size_t name = strlen(row.name) + 1, filename = strlen(row.filename) + 1, hash = strlen(row.hash) + 1;
    char *text, *stamp;
    if (filename > (size_t)-1 - name || hash > (size_t)-1 - name - filename)
        return 0;
    if (files->count == files->capacity)
    {
        const size_t capacity = files->capacity ? files->capacity * 2 : 8;
        MMVxpFile *rows;
        if (files->capacity > (size_t)-1 / sizeof(*rows) / 2 ||
            !(rows = realloc(files->rows, capacity * sizeof(*rows))))
            return 0;
        files->rows = rows;
        files->capacity = capacity;
    }
    text = malloc(name + filename + hash);
    stamp = copy_text(row.stamp);
    if (!text || !stamp)
    {
        free(text);
        free(stamp);
        return 0;
    }
    memcpy(text, row.name, name);
    memcpy(text + name, row.filename, filename);
    memcpy(text + name + filename, row.hash, hash);
    row.name = text;
    row.filename = text + name;
    row.hash = text + name + filename;
    row.stamp = stamp;
    files->rows[files->count++] = row;
    return 1;
}

static int compare_files(const void *a, const void *b)
{
    const MMVxpFile *left = a, *right = b;
    return strcmp(left->name, right->name);
}

void mm_vxp_files_sort(MMVxpFiles *files)
{
    if (files->count > 1)
        qsort(files->rows, files->count, sizeof(*files->rows), compare_files);
}

size_t mm_vxp_files_count(const MMVxpFiles *files)
{
    return files ? files->count : 0;
}

size_t mm_vxp_files_member_count(const MMVxpFiles *files)
{
    size_t i, members = 0;
    const size_t count = mm_vxp_files_count(files);
    for (i = 0; i < count; ++i)
        members += *files->rows[i].name != 0;
    return members;
}

const MMVxpFile *mm_vxp_files_at(const MMVxpFiles *files, size_t slot)
{
    return slot < mm_vxp_files_count(files) ? files->rows + slot : NULL;
}

const MMVxpFile *mm_vxp_files_find(const MMVxpFiles *files, const char *name)
{
    size_t i;
    const size_t count = mm_vxp_files_count(files);
    for (i = 0; i < count; ++i)
        if (!strcmp(files->rows[i].name, name))
            return files->rows + i;
    return NULL;
}

int mm_vxp_stored_name_valid(const char *name)
{
    return *name && strcmp(name, ".") && strcmp(name, "..") && !strpbrk(name, "/\\:");
}

static MMVxpFileResult verify_file(const MMVxpFile *row, int force, const MMVxpFileServices *services, char **stamp)
{
    MMVxpFileObservation observation;
    char digest[MM_SHA256_TEXT_BYTES];
    if (!mm_vxp_stored_name_valid(row->filename) || !mm_sha256_text_valid(row->hash, strlen(row->hash)))
        return MM_VXP_FILES_INVALID;
    if (!services->observe(services->context, row, &observation) || !observation.stamp ||
        mm_wide_compare(row->bytes, observation.bytes))
        return MM_VXP_FILES_MISSING;
    if (!force && row->verified && !strcmp(row->stamp, observation.stamp))
        return MM_VXP_FILES_OK;
    *stamp = copy_text(observation.stamp);
    if (!*stamp)
        return MM_VXP_FILES_MEMORY;
    if (!services->digest(services->context, row, digest))
        return MM_VXP_FILES_HASH_READ;
    digest[MM_SHA256_TEXT_BYTES - 1] = 0;
    if (strcmp(row->hash, digest))
        return MM_VXP_FILES_HASH_CHANGED;
    if (!services->observe(services->context, row, &observation) || !observation.stamp ||
        mm_wide_compare(row->bytes, observation.bytes) || strcmp(*stamp, observation.stamp))
        return MM_VXP_FILES_UNSTABLE;
    return MM_VXP_FILES_OK;
}

MMVxpFileResult mm_vxp_files_verify(MMVxpFiles *files, int force, const MMVxpFileServices *services, int *changed)
{
    char **stamps;
    size_t i;
    MMVxpFileResult result = MM_VXP_FILES_OK;
    if (!mm_vxp_files_count(files))
        return MM_VXP_FILES_EMPTY;
    stamps = calloc(files->count, sizeof(*stamps));
    if (!stamps)
        return MM_VXP_FILES_MEMORY;
    for (i = 0; i < files->count; ++i)
    {
        result = verify_file(files->rows + i, force, services, stamps + i);
        if (result != MM_VXP_FILES_OK)
            break;
    }
    if (result == MM_VXP_FILES_OK)
        *changed = 0;
    for (i = 0; i < files->count; ++i)
    {
        if (result == MM_VXP_FILES_OK && stamps[i])
        {
            free((void *)files->rows[i].stamp);
            files->rows[i].stamp = stamps[i];
            files->rows[i].verified = 1;
            *changed = 1;
        }
        else
            free(stamps[i]);
    }
    free(stamps);
    return result;
}
