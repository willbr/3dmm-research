/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/native_iso_diagnostics.h"
#include "mm/native_path.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

static const char cache_error[] = "Cannot prepare ISO cache";

const char *mm_native_iso_memory_error(void)
{
#ifdef _MSC_VER
    return "bad allocation";
#else
    return "std::bad_alloc";
#endif
}

static char *join_parts(const char *const *parts, size_t count)
{
    size_t i, bytes = 1;
    char *text, *next;
    for (i = 0; i < count; ++i)
    {
        const size_t length = strlen(parts[i]);
        if (length > (size_t)-1 - bytes)
            return NULL;
        bytes += length;
    }
    text = malloc(bytes);
    if (!text)
        return NULL;
    next = text;
    for (i = 0; i < count; ++i)
    {
        const size_t length = strlen(parts[i]);
        memcpy(next, parts[i], length);
        next += length;
    }
    *next = 0;
    return text;
}

static char *copy_message(const char *message)
{
    return join_parts(&message, 1);
}

static char *format_error(const char *prefix, const char *operation, const char *error,
                          const char *path, const char *second_path)
{
#ifdef _WIN32
    const char *path_open = ": \"", *path_close = "\"";
#elif defined(MM_ISO_USES_LIBSTDCXX)
    const char *path_open = " [", *path_close = "]";
#else
    const char *path_open = " [\"", *path_close = "\"]";
#endif
    const char *parts[10];
    size_t count = 0;
    parts[count++] = prefix;
    if (*operation)
    {
        parts[count++] = operation;
        parts[count++] = ": ";
    }
    parts[count++] = error;
    if (path)
    {
        parts[count++] = path_open;
        parts[count++] = path;
        parts[count++] = path_close;
    }
    if (second_path)
    {
        parts[count++] = path_open;
        parts[count++] = second_path;
        parts[count++] = path_close;
    }
    return join_parts(parts, count);
}

static char *system_error(const char *prefix, const char *operation, int error,
                          const char *path, const char *second_path)
{
#ifdef _WIN32
    DWORD language = 0, bytes;
    char *localized = NULL;
    char *result;
    char *displayed = NULL;
    int conversion_error;
    if (path && *path)
    {
        displayed = mm_native_path_display(path, &conversion_error);
        if (!displayed)
        {
            if (conversion_error == ERROR_NOT_ENOUGH_MEMORY)
                return NULL;
            path = NULL;
            operation = "";
            error = conversion_error;
        }
        else
            path = displayed;
    }
    if (!GetLocaleInfoEx(LOCALE_NAME_SYSTEM_DEFAULT, LOCALE_ILANGUAGE | LOCALE_RETURN_NUMBER,
                         (WCHAR *)&language, sizeof(language) / sizeof(WCHAR)))
        language = 0;
    bytes = FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                           NULL, (DWORD)error, language, (char *)&localized, 0, NULL);
    while (bytes && strchr(" \t\r\n\v\f", localized[bytes - 1]))
        localized[--bytes] = 0;
    result = format_error(prefix, operation, bytes ? localized : "unknown error", path, second_path);
    if (localized)
        LocalFree(localized);
    free(displayed);
    return result;
#else
    return format_error(prefix, operation, strerror(error), path, second_path);
#endif
}

static char *filesystem_error(const char *operation, int error, const char *path, const char *second_path)
{
#ifdef _WIN32
    return system_error("", operation, error, path, second_path);
#else
    return system_error("filesystem error: ", operation, error, path, second_path);
#endif
}

char *mm_native_iso_encoding_error(int error)
{
    return system_error("", "Cannot encode the ISO path", error, NULL, NULL);
}

char *mm_native_iso_asset_error(const char *path, int error)
{
#ifdef _WIN32
    return filesystem_error("exists", error, path, NULL);
#elif defined(MM_ISO_USES_LIBSTDCXX)
    return filesystem_error("status", error, path, NULL);
#else
    return filesystem_error("posix_stat: failed to determine attributes for the specified path", error, path, NULL);
#endif
}

static char *canonical_error(const char *path, int error)
{
#if defined(_WIN32)
    return filesystem_error("canonical", error, path, NULL);
#elif defined(MM_ISO_USES_LIBSTDCXX)
    return filesystem_error("cannot make canonical path", error, path, NULL);
#else
    char *working, *message;
    int working_error;
    if (mm_native_path_is_absolute_utf8(path))
        return filesystem_error("canonical", error, path, "");
    working = mm_native_canonical_path_utf8(".", &working_error);
    if (!working)
        return filesystem_error("in current_path", working_error, NULL, NULL);
    message = filesystem_error("canonical", error, path, working);
    free(working);
    return message;
#endif
}

static char *plan_error(MMIsoCacheResult result)
{
    switch (result)
    {
    case MM_ISO_CACHE_MEMORY: return NULL;
    case MM_ISO_CACHE_DUPLICATE: return copy_message("Duplicate retail file in ISO");
    case MM_ISO_CACHE_BAD_SUPPLEMENT: return copy_message("Invalid supplemental cache file");
    case MM_ISO_CACHE_SUPPLEMENT_CONFLICT: return copy_message("Supplement would replace an ISO asset");
    case MM_ISO_CACHE_OK: break;
    }
    return copy_message(cache_error);
}

static char *asset_error(MMNativeIsoCacheOutput result)
{
    switch (result)
    {
    case MM_NATIVE_ISO_CACHE_CREATE_ERROR: return copy_message("Cannot create ISO cache file");
    case MM_NATIVE_ISO_CACHE_EXTENT_ERROR: return copy_message("ISO read extends beyond the image");
    case MM_NATIVE_ISO_CACHE_READ_ERROR: return copy_message("Cannot read ISO contents");
    case MM_NATIVE_ISO_CACHE_WRITE_ERROR: return copy_message("Cannot write ISO cache file");
    case MM_NATIVE_ISO_CACHE_CLOSE_ERROR: return copy_message("Cannot finish ISO cache file");
    case MM_NATIVE_ISO_CACHE_WRITTEN: break;
    }
    return copy_message(cache_error);
}

static char *publication_io_error(const MMNativeIsoCacheFailure *failure)
{
    const int error = failure->native_error;
#if defined(MM_ISO_USES_LIBSTDCXX) && !defined(_WIN32)
    const char *create = "cannot create directory", *create_parents = "cannot create directories", *remove = "cannot remove all";
#else
    const char *create = "create_directory", *create_parents = "create_directories", *remove = "remove_all";
#endif
    switch (failure->operation)
    {
    case MM_NATIVE_ISO_CACHE_EXISTS:
        return mm_native_iso_asset_error(failure->path, error);
    case MM_NATIVE_ISO_CACHE_CREATE_PARENT:
#if defined(MM_ISO_USES_LIBSTDCXX) && !defined(_WIN32)
        if (failure->occupied_leaf)
            return filesystem_error(create_parents, ENOTDIR, failure->path, NULL);
#endif
        return filesystem_error(create_parents, error, failure->path, NULL);
    case MM_NATIVE_ISO_CACHE_RESERVE:
        return filesystem_error(create, error, failure->path, NULL);
    case MM_NATIVE_ISO_CACHE_ASSET:
        return asset_error(failure->asset_error);
    case MM_NATIVE_ISO_CACHE_MANIFEST:
        return copy_message("Cannot finish ISO cache manifest");
    case MM_NATIVE_ISO_CACHE_DISCARD:
        if (!failure->path)
            return copy_message("Cannot remove ISO cache staging directory");
        return filesystem_error(remove, error, failure->path, NULL);
    case MM_NATIVE_ISO_CACHE_NONCE_OPEN:
#if defined(MM_ISO_USES_LIBSTDCXX) && !defined(_WIN32)
        return copy_message("random_device::random_device(const std::string&): device not available");
#else
        return system_error("", "random_device failed to open /dev/urandom", error, NULL, NULL);
#endif
    case MM_NATIVE_ISO_CACHE_NONCE_READ:
#ifdef _WIN32
        return copy_message("invalid random_device value");
#elif defined(MM_ISO_USES_LIBSTDCXX)
        return copy_message("random_device could not be read");
#else
        return system_error("", "random_device failed to read /dev/urandom", error, NULL, NULL);
#endif
    case MM_NATIVE_ISO_CACHE_DIAGNOSTIC_MEMORY:
        return NULL;
    case MM_NATIVE_ISO_CACHE_NO_FAILURE:
        break;
    }
    return copy_message(cache_error);
}

static char *publication_error(MMIsoCachePublishResult result, const MMNativeIsoCacheFailure *failure)
{
    switch (result)
    {
    case MM_ISO_CACHE_PUBLISH_IO:
        return publication_io_error(failure);
    case MM_ISO_CACHE_PUBLISH_MEMORY:
        return NULL;
    case MM_ISO_CACHE_GENERATIONS_EXHAUSTED:
        return copy_message("Too many incomplete ISO caches; select another cache directory");
    case MM_ISO_CACHE_STAGES_EXHAUSTED:
        return copy_message("Cannot create ISO cache staging directory");
    case MM_ISO_CACHE_RENAME_EXHAUSTED:
        return system_error("", "Cannot publish ISO cache", failure->rename_error, NULL, NULL);
    case MM_ISO_CACHE_PUBLISHED:
        break;
    }
    return copy_message(cache_error);
}

char *mm_native_iso_cache_error(const MMNativeIsoCacheRequest *request, MMNativeIsoCachePrepareResult result,
                                const MMNativeIsoCachePrepareFailure *failure)
{
#if defined(MM_ISO_USES_LIBSTDCXX) && !defined(_WIN32)
    const char *size = "cannot get file size", *time = "cannot get file time";
#else
    const char *size = "file_size", *time = "last_write_time";
#endif
    switch (result)
    {
    case MM_NATIVE_ISO_CACHE_PREPARE_MEMORY:
        return NULL;
    case MM_NATIVE_ISO_CACHE_PREPARE_SOURCE:
        return canonical_error(request->image, failure->native_error);
    case MM_NATIVE_ISO_CACHE_PREPARE_PARENT:
        if (failure->native_error)
            return filesystem_error("absolute", failure->native_error, request->parent, NULL);
        break;
    case MM_NATIVE_ISO_CACHE_PREPARE_DECODE:
        return failure->scan.directory == MM_ISO_MEMORY ? NULL : copy_message(mm_iso_decode_error(failure->scan.directory));
    case MM_NATIVE_ISO_CACHE_PREPARE_SIZE:
    case MM_NATIVE_ISO_CACHE_PREPARE_TIME:
        return filesystem_error(result == MM_NATIVE_ISO_CACHE_PREPARE_SIZE ? size : time, failure->native_error,
                                 failure->source, NULL);
    case MM_NATIVE_ISO_CACHE_PREPARE_PLAN:
        return plan_error(failure->scan.cache);
    case MM_NATIVE_ISO_CACHE_PREPARE_REQUIRED:
    {
        const char *parts[2];
        parts[0] = "ISO does not contain the retail 3D Movie Maker file ";
        parts[1] = failure->scan.missing_file;
        return join_parts(parts, 2);
    }
    case MM_NATIVE_ISO_CACHE_PREPARE_PUBLICATION:
        return publication_error(failure->publication, &failure->output);
    case MM_NATIVE_ISO_CACHE_PREPARED:
        break;
    }
    return copy_message(cache_error);
}
