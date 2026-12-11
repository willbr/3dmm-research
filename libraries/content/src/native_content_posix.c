/* Licensed under the MIT License. */
#if !defined(__APPLE__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif
#include "mm/native_content.h"
#include "mm/string_value.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

MMStockStatus mm_native_configured_content_root(void *path, size_t capacity, unsigned unit, size_t *length,
                                                int *native_error)
{
    const char *value;
    size_t count;
    if (native_error)
        *native_error = 0;
    if (!path || !length || unit != 1)
        return MM_STOCK_INVALID;
    value = getenv("THREEDMM_CONTENT_ROOT");
    if (!value || !*value)
        return MM_STOCK_MISSING;
    count = strlen(value);
    if (count >= capacity || !mm_stock_content_root_valid(value, count, unit, 0))
        return MM_STOCK_INVALID;
    memcpy(path, value, count + 1);
    *length = count;
    return MM_STOCK_READY;
}

MMNativeContentRootResult mm_native_content_root_utf8(const char *path, const MMStringValue *out)
{
    size_t length;
    if (!out || !out->buffer || out->unit != 1 || !path || !*path)
        return MM_NATIVE_CONTENT_ROOT_INVALID;
    length = strlen(path);
    if (!mm_stock_content_root_valid(path, length, out->unit, 0))
        return MM_NATIVE_CONTENT_ROOT_INVALID;
    mm_string_value_set(out, path, (MMI32)length);
    return MM_NATIVE_CONTENT_ROOT_READY;
}

static MMStockStatus manifest_error(int *native_error, int error)
{
    *native_error = error;
    return MM_STOCK_ERROR;
}

static MMStockStatus parse_manifest(const char *bytes, size_t length, MMStockProductSnapshot **out)
{
    MMStockTsvResult result = mm_stock_product_snapshot_parse_tsv(bytes, length, 1, out);
    if (result == MM_STOCK_TSV_OK)
        return MM_STOCK_READY;
    return result == MM_STOCK_TSV_INVALID ? MM_STOCK_INVALID : MM_STOCK_ERROR;
}

static MMStockStatus read_manifest(int fd, MMStockProductSnapshot **out, int *native_error)
{
    char block[4096], *bytes = NULL;
    size_t length = 0, capacity = 0;
    MMStockStatus result;
    for (;;)
    {
        const size_t remaining = MM_STOCK_PRODUCTS_TSV_LIMIT - length;
        const size_t request = remaining < sizeof(block) ? remaining + 1 : sizeof(block);
        ssize_t count = read(fd, block, request);
        if (count < 0)
        {
            if (errno == EINTR)
                continue;
            result = manifest_error(native_error, errno);
            break;
        }
        if (!count)
        {
            result = parse_manifest(bytes, length, out);
            break;
        }
        if ((size_t)count > remaining)
        {
            result = MM_STOCK_INVALID;
            break;
        }
        if (length + (size_t)count > capacity)
        {
            size_t next = capacity ? capacity * 2 : sizeof(block);
            char *grown;
            if (next > MM_STOCK_PRODUCTS_TSV_LIMIT)
                next = MM_STOCK_PRODUCTS_TSV_LIMIT;
            grown = realloc(bytes, next);
            if (!grown)
            {
                result = manifest_error(native_error, ENOMEM);
                break;
            }
            bytes = grown;
            capacity = next;
        }
        memcpy(bytes + length, block, (size_t)count);
        length += (size_t)count;
    }
    free(bytes);
    return result;
}

MMStockStatus mm_native_read_product_manifest(const char *root, MMStockProductSnapshot **out, int *native_error)
{
    struct stat info;
    char *path;
    MMStockStatus result;
    int fd, error;
    if (!native_error)
        native_error = &error;
    *native_error = 0;
    if (!out || !root || !*root || !mm_stock_content_root_valid(root, strlen(root), 1, 0))
        return MM_STOCK_INVALID;
    /* A missing installation root is an I/O error. Only the manifest is optional. */
    if (stat(root, &info) != 0)
        return manifest_error(native_error, errno);
    if (!S_ISDIR(info.st_mode))
        return MM_STOCK_INVALID;
    path = mm_native_child_path_utf8(root, "products.tsv");
    if (!path)
        return manifest_error(native_error, ENOMEM);
    fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    error = fd < 0 ? errno : 0;
    free(path);
    if (fd < 0)
        return error == ENOENT ? MM_STOCK_MISSING : manifest_error(native_error, error);
    if (fstat(fd, &info) != 0)
        result = manifest_error(native_error, errno);
    else if (!S_ISREG(info.st_mode) || info.st_size > MM_STOCK_PRODUCTS_TSV_LIMIT)
        result = MM_STOCK_INVALID;
    else
        result = read_manifest(fd, out, native_error);
    close(fd);
    return result;
}
