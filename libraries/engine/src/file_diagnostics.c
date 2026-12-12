/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/file_diagnostics.h"
#include "mm/native_path.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

const char *mm_diagnostic_memory_error(void)
{
#ifdef _MSC_VER
    return "bad allocation";
#else
    return "std::bad_alloc";
#endif
}

char *mm_diagnostic_join(const char *const *parts, size_t count)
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

static char *format_error(const char *prefix, const char *operation, const char *error,
                          const char *path, const char *second_path)
{
#ifdef _WIN32
    const char *path_open = ": \"", *path_close = "\"";
#elif defined(MM_FILE_USES_LIBSTDCXX)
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
        if (*error)
            parts[count++] = ": ";
    }
    parts[count++] = error;
    if (path)
    {
        parts[count++] = path_open;
        parts[count++] = path;
#ifdef _WIN32
        if (second_path && *second_path)
        {
            parts[count++] = "\", \"";
            parts[count++] = second_path;
        }
#endif
        parts[count++] = path_close;
    }
#ifndef _WIN32
    if (second_path)
    {
        parts[count++] = path_open;
        parts[count++] = second_path;
        parts[count++] = path_close;
    }
#endif
    return mm_diagnostic_join(parts, count);
}

static char *system_error(const char *prefix, const char *operation, int error,
                          const char *path, const char *second_path)
{
#ifdef _WIN32
    DWORD language = 0, bytes;
    char *localized = NULL;
    char *result;
    char *displayed = NULL, *second_displayed = NULL;
    int conversion_error = 0;
    if (path && *path)
    {
        displayed = mm_native_path_display(path, &conversion_error);
        path = displayed;
    }
    if (!conversion_error && second_path && *second_path)
    {
        second_displayed = mm_native_path_display(second_path, &conversion_error);
        second_path = second_displayed;
    }
    if (conversion_error)
    {
        free(displayed);
        free(second_displayed);
        if (mm_file_error_is_memory(conversion_error))
            return NULL;
        return mm_file_system_error("", conversion_error);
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
    free(second_displayed);
    return result;
#else
    const char *message = !error && mm_file_diagnostic_style() == MM_FILE_DIAGNOSTIC_LIBCPP ? "" : strerror(error);
    return format_error(prefix, operation, message, path, second_path);
#endif
}

char *mm_file_path_error(const char *operation, int error, const char *path, const char *second_path)
{
#ifdef _WIN32
    return system_error("", operation, error, path, second_path);
#else
    return system_error("filesystem error: ", operation, error, path, second_path);
#endif
}

char *mm_file_system_error(const char *operation, int error)
{
    return system_error("", operation, error, NULL, NULL);
}

MMFileDiagnosticStyle mm_file_diagnostic_style(void)
{
#ifdef _WIN32
    return MM_FILE_DIAGNOSTIC_WINDOWS;
#elif defined(MM_FILE_USES_LIBSTDCXX)
    return MM_FILE_DIAGNOSTIC_LIBSTDCXX;
#else
    return MM_FILE_DIAGNOSTIC_LIBCPP;
#endif
}

MMFileClock mm_file_cache_clock(void)
{
    switch (mm_file_diagnostic_style())
    {
    case MM_FILE_DIAGNOSTIC_WINDOWS: return MM_FILE_CLOCK_WINDOWS_FILETIME;
    case MM_FILE_DIAGNOSTIC_LIBSTDCXX: return MM_FILE_CLOCK_GNU_NANOSECONDS;
    case MM_FILE_DIAGNOSTIC_LIBCPP: return MM_FILE_CLOCK_UNIX_NANOSECONDS;
    }
    return MM_FILE_CLOCK_UNIX_NANOSECONDS;
}

int mm_file_error_is_memory(int error)
{
#ifdef _WIN32
    return error == ERROR_NOT_ENOUGH_MEMORY || error == ERROR_OUTOFMEMORY;
#else
    return error == ENOMEM;
#endif
}

int mm_file_error_is_permission(int error)
{
#ifdef _WIN32
    return error == ERROR_ACCESS_DENIED;
#else
    return error == EACCES;
#endif
}

char *mm_file_status_error(const char *path, int error)
{
    const char *operation = mm_file_diagnostic_style() == MM_FILE_DIAGNOSTIC_LIBCPP ?
        "posix_stat: failed to determine attributes for the specified path" : "status";
    return mm_file_path_error(operation, error, path, NULL);
}

char *mm_file_absolute_error(const char *path, int error)
{
    const MMFileDiagnosticStyle style = mm_file_diagnostic_style();
    const char *operation = "absolute";
    if (style == MM_FILE_DIAGNOSTIC_LIBSTDCXX)
        operation = "cannot make absolute path";
    else if (style == MM_FILE_DIAGNOSTIC_LIBCPP)
        operation = "in absolute";
    return mm_file_path_error(operation, error, path, NULL);
}

char *mm_file_canonical_error(const char *path, int error)
{
#if defined(_WIN32)
    return mm_file_path_error("canonical", error, path, NULL);
#elif defined(MM_FILE_USES_LIBSTDCXX)
    return mm_file_path_error("cannot make canonical path", error, path, NULL);
#else
    char *working, *message;
    int working_error;
    if (mm_native_path_is_absolute_utf8(path))
        return mm_file_path_error("canonical", error, path, "");
    working = mm_native_canonical_path_utf8(".", &working_error);
    if (!working)
        return mm_file_path_error("in current_path", working_error, NULL, NULL);
    message = mm_file_path_error("canonical", error, path, working);
    free(working);
    return message;
#endif
}

char *mm_file_metadata_error(const char *path, int error, int size)
{
    const char *operation;
    if (mm_file_diagnostic_style() == MM_FILE_DIAGNOSTIC_LIBSTDCXX)
        operation = size ? "cannot get file size" : "cannot get file time";
    else
        operation = size ? "file_size" : "last_write_time";
    return mm_file_path_error(operation, error, path, NULL);
}
