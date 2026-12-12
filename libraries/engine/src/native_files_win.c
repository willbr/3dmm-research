/* Native file services converted from Kauai platform_files_win.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/native_files.h"
#include "mm/native_path.h"
#include "native_input_platform.h"
#include "native_stage_platform.h"
#include "mm/native_stdio.h"
#include <locale.h>
#include <share.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <wchar.h>
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
static const TCHAR *native(const MMNativePathChar *p) { return (const TCHAR *)p; }
static TCHAR *native_out(MMNativePathChar *p) { return (TCHAR *)p; }
static MMNativePathInfo attributes(DWORD bits)
{
    MMNativePathInfo info;
    info.directory = !!(bits & FILE_ATTRIBUTE_DIRECTORY); info.hidden = !!(bits & FILE_ATTRIBUTE_HIDDEN);
    info.system = !!(bits & FILE_ATTRIBUTE_SYSTEM); info.read_only = !!(bits & FILE_ATTRIBUTE_READONLY);
    info.link = !!(bits & FILE_ATTRIBUTE_REPARSE_POINT); return info;
}
static void entry(const WIN32_FIND_DATA *data, MMNativePathChar *name, MMNativePathInfo *info)
{
    memcpy(name,data->cFileName,sizeof(data->cFileName)); *info = attributes(data->dwFileAttributes);
}
void mm_native_open_options_init(MMNativeOpenOptions *o)
{ o->write = o->deny_read = 0; o->deny_write = 1; o->creation = MM_NATIVE_OPEN_EXISTING; }
static void *open_file(const void *path, const MMNativeOpenOptions *o, int wide)
{
    DWORD access = GENERIC_READ | (o->write ? GENERIC_WRITE : 0);
    DWORD sharing = (o->deny_read ? 0 : FILE_SHARE_READ) | (o->deny_write ? 0 : FILE_SHARE_WRITE);
    DWORD creation = o->creation == MM_NATIVE_OPEN_EXISTING ? OPEN_EXISTING :
                     o->creation == MM_NATIVE_CREATE_ALWAYS ? CREATE_ALWAYS : CREATE_NEW;
    HANDLE handle = wide ? CreateFileW(path, access, sharing, NULL, creation, FILE_ATTRIBUTE_NORMAL, NULL) :
                           CreateFileA(path, access, sharing, NULL, creation, FILE_ATTRIBUTE_NORMAL, NULL);
    return handle == INVALID_HANDLE_VALUE ? NULL : handle;
}
void *mm_native_file_open(const MMNativePathChar *path, const MMNativeOpenOptions *o)
{
    return open_file(path, o, sizeof(*path) == sizeof(WCHAR));
}
void *mm_native_file_open_utf16(const wchar_t *path, const MMNativeOpenOptions *o)
{
    return open_file(path, o, 1);
}

static void *open_append(const void *path, int wide)
{
    const DWORD sharing = FILE_SHARE_READ | FILE_SHARE_WRITE;
    HANDLE file = wide ? CreateFileW(path, FILE_APPEND_DATA, sharing, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL) :
                         CreateFileA(path, FILE_APPEND_DATA, sharing, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    return file == INVALID_HANDLE_VALUE ? NULL : file;
}

void *mm_native_file_open_append(const MMNativePathChar *path)
{
    return open_append(path, sizeof(*path) == sizeof(WCHAR));
}

void *mm_native_file_open_append_utf16(const wchar_t *path)
{
    return open_append(path, 1);
}

static WCHAR *wide_path(const char *path, int *result)
{
    int count;
    WCHAR *wide;
    if (result)
        *result = MM_NATIVE_FILE_OPEN_INVALID_PATH;
    if (!path || !*path)
        return NULL;
    count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    if (result)
        *result = count ? MM_NATIVE_FILE_OPEN_MEMORY : MM_NATIVE_FILE_OPEN_ENCODING;
    if (!count || !(wide = malloc((size_t)count * sizeof(*wide))))
        return NULL;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, count) == count)
        return wide;
    if (result)
        *result = MM_NATIVE_FILE_OPEN_ENCODING;
    free(wide);
    return NULL;
}

static DWORD wide_path_error(int status)
{
    if (status == MM_NATIVE_FILE_OPEN_MEMORY)
        return ERROR_NOT_ENOUGH_MEMORY;
    if (status == MM_NATIVE_FILE_OPEN_ENCODING)
        return ERROR_NO_UNICODE_TRANSLATION;
    return ERROR_INVALID_NAME;
}

void *mm_native_file_open_append_utf8(const char *path)
{
    WCHAR *wide = wide_path(path, NULL);
    void *file = wide ? open_append(wide, 1) : NULL;
    free(wide);
    return file;
}

static FILE *open_stdio_utf8(const char *path, const WCHAR *mode)
{
    WCHAR *wide = wide_path(path, NULL);
    FILE *stream = wide ? _wfsopen(wide, mode, _SH_DENYNO) : NULL;
    free(wide);
    return stream;
}

FILE *mm_native_stdio_open_input_utf8(const char *path)
{
    return open_stdio_utf8(path, L"rb");
}

FILE *mm_native_stdio_open_text_utf8(const char *path)
{
    return open_stdio_utf8(path, L"rt");
}

FILE *mm_native_stdio_open_output_utf8(const char *path)
{
    return open_stdio_utf8(path, L"wb");
}

void *mm_native_file_open_utf8_result(const char *path, const MMNativeOpenOptions *o, int *result)
{
    WCHAR *wide = wide_path(path, result);
    void *file;
    DWORD previous, error;
    BOOL changed;
    if (!wide)
        return NULL;
    changed = SetThreadErrorMode(GetThreadErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX,
                                 &previous);
    file = mm_native_file_open_utf16(wide, o);
    if (result)
    {
        error = file ? ERROR_SUCCESS : GetLastError();
        switch (error)
        {
        case ERROR_SUCCESS: *result = MM_NATIVE_FILE_OPEN_OK; break;
        case ERROR_INVALID_NAME:
        case ERROR_BAD_PATHNAME:
        case ERROR_FILENAME_EXCED_RANGE: *result = MM_NATIVE_FILE_OPEN_INVALID_PATH; break;
        case ERROR_NOT_ENOUGH_MEMORY:
        case ERROR_OUTOFMEMORY: *result = MM_NATIVE_FILE_OPEN_MEMORY; break;
        default: *result = MM_NATIVE_FILE_OPEN_FAILED; break;
        }
    }
    if (changed)
        SetThreadErrorMode(previous, NULL);
    free(wide);
    return file;
}

void *mm_native_file_open_utf8(const char *path, const MMNativeOpenOptions *o)
{
    return mm_native_file_open_utf8_result(path, o, NULL);
}

static HANDLE open_metadata_file(const WCHAR *path, DWORD access, DWORD flags, DWORD *error)
{
    DWORD previous;
    const BOOL changed = SetThreadErrorMode(GetThreadErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX,
                                            &previous);
    const HANDLE file = CreateFileW(path, access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | flags, NULL);
    *error = file == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
    if (changed)
        SetThreadErrorMode(previous, NULL);
    return file;
}

static int open_identity_path(const WCHAR *path, HANDLE *output)
{
    DWORD error;
    const HANDLE file = open_metadata_file(path, 0, 0, &error);
    if (file == INVALID_HANDLE_VALUE)
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_DIRECTORY
            ? MM_NATIVE_MISSING : MM_NATIVE_ERROR;
    *output = file;
    return MM_NATIVE_FOUND;
}

static MMNativeFileMatch match_handles(HANDLE a, HANDLE b)
{
    FILE_ID_INFO extended_a, extended_b;
    BY_HANDLE_FILE_INFORMATION basic_a, basic_b;
    if (GetFileInformationByHandleEx(a, FileIdInfo, &extended_a, sizeof(extended_a)) &&
        GetFileInformationByHandleEx(b, FileIdInfo, &extended_b, sizeof(extended_b)))
        return extended_a.VolumeSerialNumber == extended_b.VolumeSerialNumber &&
               !memcmp(extended_a.FileId.Identifier, extended_b.FileId.Identifier, sizeof(extended_a.FileId.Identifier))
            ? MM_NATIVE_FILE_SAME : MM_NATIVE_FILE_DISTINCT;
    if (!GetFileInformationByHandle(a, &basic_a) || !GetFileInformationByHandle(b, &basic_b))
        return MM_NATIVE_FILE_MATCH_ERROR;
    return basic_a.dwVolumeSerialNumber == basic_b.dwVolumeSerialNumber &&
           basic_a.nFileIndexHigh == basic_b.nFileIndexHigh && basic_a.nFileIndexLow == basic_b.nFileIndexLow
        ? MM_NATIVE_FILE_SAME : MM_NATIVE_FILE_DISTINCT;
}

static WCHAR *full_path_result(const WCHAR *path, WCHAR **leaf, DWORD *error)
{
    const DWORD capacity = GetFullPathNameW(path, 0, NULL, NULL);
    WCHAR *full;
    DWORD length;
    if (!capacity || capacity > 32768)
    {
        *error = capacity ? ERROR_FILENAME_EXCED_RANGE : GetLastError();
        return NULL;
    }
    full = malloc((size_t)capacity * sizeof(*full));
    if (!full)
    {
        *error = ERROR_NOT_ENOUGH_MEMORY;
        return NULL;
    }
    length = GetFullPathNameW(path, capacity, full, leaf);
    if (length && length < capacity)
    {
        *error = ERROR_SUCCESS;
        return full;
    }
    *error = length ? ERROR_INSUFFICIENT_BUFFER : GetLastError();
    free(full);
    return NULL;
}

static WCHAR *full_path_wide(const WCHAR *path, WCHAR **leaf)
{
    DWORD error;
    return full_path_result(path, leaf, &error);
}

static char *utf8_path_result(const WCHAR *wide, DWORD *error)
{
    const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1, NULL, 0, NULL, NULL);
    char *path;
    DWORD code;
    if (!count)
        code = GetLastError();
    else if ((path = malloc((size_t)count)) == NULL)
        code = ERROR_NOT_ENOUGH_MEMORY;
    else if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1, path, count, NULL, NULL) == count)
    {
        if (error)
            *error = ERROR_SUCCESS;
        return path;
    }
    else
    {
        code = GetLastError();
        free(path);
    }
    if (error)
        *error = code;
    return NULL;
}

static char *utf8_path(const WCHAR *wide)
{
    return utf8_path_result(wide, NULL);
}

char *mm_native_absolute_path_utf8_result(const char *path, int *error)
{
    int status;
    WCHAR *wide = wide_path(path, &status), *full = NULL;
    DWORD code;
    char *result = NULL;
    if (wide)
    {
        full = full_path_result(wide, NULL, &code);
        if (full)
            result = utf8_path_result(full, &code);
    }
    else
        code = wide_path_error(status);
    if (error)
        *error = (int)code;
    free(full);
    free(wide);
    return result;
}

char *mm_native_absolute_path_utf8(const char *path)
{
    return mm_native_absolute_path_utf8_result(path, NULL);
}

static UINT legacy_path_code_page(void)
{
#ifdef _MSC_VER
    if (___lc_codepage_func() == CP_UTF8)
        return CP_UTF8;
#endif
    return AreFileApisANSI() ? GetACP() : GetOEMCP();
}

char *mm_native_path_to_utf8(const void *path, unsigned unit, int *error)
{
    DWORD code = ERROR_INVALID_PARAMETER;
    char *result = NULL;
    if (path && unit == sizeof(WCHAR))
        result = utf8_path_result(path, &code);
    else if (path && unit == 1)
    {
        const UINT page = legacy_path_code_page();
        const int count = MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
        WCHAR *wide;
        if (!count)
            code = GetLastError();
        else if ((wide = malloc((size_t)count * sizeof(*wide))) == NULL)
            code = ERROR_NOT_ENOUGH_MEMORY;
        else
        {
            if (MultiByteToWideChar(page, MB_ERR_INVALID_CHARS, path, -1, wide, count) == count)
                result = utf8_path_result(wide, &code);
            else
                code = GetLastError();
            free(wide);
        }
    }
    if (error)
        *error = (int)code;
    return result;
}

static char *legacy_path_utf8(const char *path, int allow_replacement, int *error)
{
    int status, count;
    const UINT page = legacy_path_code_page();
    DWORD flags, code;
    WCHAR *wide = wide_path(path, &status);
    BOOL replaced = FALSE, *used;
    char *narrow = NULL;
    if (!wide)
    {
        *error = (int)wide_path_error(status);
        return NULL;
    }
    flags = page == CP_UTF8 || page == 54936 ? WC_ERR_INVALID_CHARS : WC_NO_BEST_FIT_CHARS;
    used = !allow_replacement && flags == WC_NO_BEST_FIT_CHARS ? &replaced : NULL;
    count = WideCharToMultiByte(page, flags, wide, -1, NULL, 0, NULL, used);
    if (!count && GetLastError() == ERROR_INVALID_FLAGS)
    {
        flags = 0;
        count = WideCharToMultiByte(page, flags, wide, -1, NULL, 0, NULL, used);
    }
    if (replaced)
        code = ERROR_NO_UNICODE_TRANSLATION;
    else if (!count)
        code = GetLastError();
    else if ((narrow = malloc((size_t)count)) == NULL)
        code = ERROR_NOT_ENOUGH_MEMORY;
    else if (WideCharToMultiByte(page, flags, wide, -1, narrow, count, NULL, used) == count && !replaced)
        code = ERROR_SUCCESS;
    else
    {
        code = replaced ? ERROR_NO_UNICODE_TRANSLATION : GetLastError();
        free(narrow);
        narrow = NULL;
    }
    free(wide);
    *error = (int)code;
    return narrow;
}

char *mm_native_legacy_path_utf8(const char *path, int *error)
{
    return legacy_path_utf8(path, 0, error);
}

char *mm_native_path_display(const char *path, int *error)
{
    return legacy_path_utf8(path, 1, error);
}

char *mm_native_normalized_path_utf8(const char *path)
{
    return mm_native_absolute_path_utf8(path);
}

char *mm_native_normalized_path_utf8_result(const char *path, int *error)
{
    return mm_native_absolute_path_utf8_result(path, error);
}

static WCHAR *final_path_wide(HANDLE file, DWORD flags, DWORD *error)
{
    DWORD capacity = GetFinalPathNameByHandleW(file, NULL, 0, flags);
    WCHAR *path;
    for (;;)
    {
        DWORD used;
        if (!capacity)
        {
            *error = GetLastError();
            return NULL;
        }
        if (capacity > 32768)
        {
            *error = ERROR_FILENAME_EXCED_RANGE;
            return NULL;
        }
        path = malloc((size_t)capacity * sizeof(*path));
        if (!path)
        {
            *error = ERROR_NOT_ENOUGH_MEMORY;
            return NULL;
        }
        used = GetFinalPathNameByHandleW(file, path, capacity, flags);
        if (!used)
        {
            *error = GetLastError();
            free(path);
            return NULL;
        }
        if (used < capacity)
        {
            *error = ERROR_SUCCESS;
            return path;
        }
        free(path);
        capacity = used;
    }
}

static char *canonical_path(HANDLE file, int trim_namespace, DWORD *error)
{
    static const WCHAR global_root[] = L"\\\\?\\GLOBALROOT";
    WCHAR *path = final_path_wide(file, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS, error), *expanded;
    const WCHAR *name;
    char *result;
    if (!path && *error == ERROR_PATH_NOT_FOUND)
    {
        path = final_path_wide(file, FILE_NAME_NORMALIZED | VOLUME_NAME_NT, error);
        if (path)
        {
            const size_t length = wcslen(path) + 1;
            expanded = malloc(sizeof(global_root) + length * sizeof(*path));
            if (!expanded)
            {
                free(path);
                *error = ERROR_NOT_ENOUGH_MEMORY;
                return NULL;
            }
            memcpy(expanded, global_root, sizeof(global_root) - sizeof(*path));
            memcpy(expanded + sizeof(global_root) / sizeof(*path) - 1, path, length * sizeof(*path));
            free(path);
            path = expanded;
        }
    }
    if (!path)
        return NULL;
    name = path;
    if (trim_namespace && !wcsncmp(path, L"\\\\?\\UNC\\", 8))
    {
        path[6] = L'\\';
        name = path + 6;
    }
    else if (trim_namespace && !wcsncmp(path, L"\\\\?\\", 4) && path[4] && path[5] == L':')
        name = path + 4;
    result = utf8_path_result(name, error);
    free(path);
    return result;
}

static char *canonical_path_utf8(const char *path, int trim_namespace, int *error)
{
    int status;
    WCHAR *wide = wide_path(path, &status);
    char *resolved = NULL;
    DWORD code;
    if (wide)
    {
        HANDLE file = open_metadata_file(wide, FILE_READ_ATTRIBUTES, 0, &code);
        free(wide);
        if (file != INVALID_HANDLE_VALUE)
        {
            resolved = canonical_path(file, trim_namespace, &code);
            CloseHandle(file);
        }
    }
    else
        code = wide_path_error(status);
    if (error)
        *error = (int)code;
    return resolved;
}

char *mm_native_canonical_path_utf8(const char *path, int *error)
{
    return canonical_path_utf8(path, 1, error);
}

char *mm_native_canonical_stage_parent_utf8(const char *path, int *error)
{
    return canonical_path_utf8(path, 0, error);
}

static DWORD path_attribute_data(const WCHAR *path, WIN32_FILE_ATTRIBUTE_DATA *data)
{
    WIN32_FIND_DATAW found;
    HANDLE search;
    DWORD code;
    if (GetFileAttributesExW(path, GetFileExInfoStandard, data))
        return ERROR_SUCCESS;
    code = GetLastError();
    if (code != ERROR_SHARING_VIOLATION)
        return code;
    /* A directory query can read attributes even if the file is locked. */
    search = FindFirstFileW(path, &found);
    if (search == INVALID_HANDLE_VALUE)
        return GetLastError();
    FindClose(search);
    data->dwFileAttributes = found.dwFileAttributes;
    data->nFileSizeHigh = found.nFileSizeHigh;
    data->nFileSizeLow = found.nFileSizeLow;
    data->ftLastWriteTime = found.ftLastWriteTime;
    return ERROR_SUCCESS;
}

static DWORD target_attributes(const WCHAR *path, DWORD *attributes)
{
    WIN32_FILE_ATTRIBUTE_DATA data;
    DWORD error = path_attribute_data(path, &data);
    if (error != ERROR_SUCCESS)
        return error;
    *attributes = data.dwFileAttributes;
    if (*attributes & FILE_ATTRIBUTE_REPARSE_POINT)
    {
        HANDLE file = open_metadata_file(path, FILE_READ_ATTRIBUTES, 0, &error);
        if (file != INVALID_HANDLE_VALUE)
        {
            FILE_BASIC_INFO info;
            if (GetFileInformationByHandleEx(file, FileBasicInfo, &info, sizeof(info)))
                *attributes = info.FileAttributes;
            else
                error = GetLastError();
            CloseHandle(file);
        }
    }
    return error;
}

static int missing_path_error(DWORD error)
{
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_BAD_NETPATH ||
           error == ERROR_INVALID_NAME || error == ERROR_DIRECTORY || error == ERROR_NETNAME_DELETED;
}

enum { PATH_EXISTS, PATH_REGULAR, PATH_DIRECTORY };

static int path_status_utf8(const char *path, int kind, int *error)
{
    int status, result = -1;
    WCHAR *wide = wide_path(path, &status);
    DWORD code;
    if (wide)
    {
        DWORD attributes = 0;
        if (kind != PATH_EXISTS)
            code = target_attributes(wide, &attributes);
        else
        {
            attributes = GetFileAttributesW(wide);
            code = attributes == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_SUCCESS;
            if (code == ERROR_SUCCESS && (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            {
                HANDLE file = open_metadata_file(wide, FILE_READ_ATTRIBUTES, 0, &code);
                if (file != INVALID_HANDLE_VALUE)
                    CloseHandle(file);
            }
        }
        free(wide);
        if (code == ERROR_SUCCESS)
            result = kind == PATH_EXISTS || ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) == (kind == PATH_DIRECTORY);
        else if (missing_path_error(code))
        {
            result = 0;
            code = ERROR_SUCCESS;
        }
    }
    else
        code = wide_path_error(status);
    if (error)
        *error = (int)code;
    return result;
}

int mm_native_path_exists_utf8(const char *path, int *error)
{
    return path_status_utf8(path, PATH_EXISTS, error);
}

int mm_native_path_is_regular_utf8(const char *path, int *error)
{
    if (path && !*path)
    {
        if (error)
            *error = 0;
        return 0;
    }
    return path_status_utf8(path, PATH_REGULAR, error);
}

int mm_native_path_is_directory_utf8(const char *path, int *error)
{
    if (path && !*path)
    {
        if (error)
            *error = 0;
        return 0;
    }
    return path_status_utf8(path, PATH_DIRECTORY, error);
}

int mm_native_path_symlink_status_utf8(const char *path, int *error)
{
    int status;
    WCHAR *wide = wide_path(path, &status);
    WIN32_FILE_ATTRIBUTE_DATA data;
    int link = 0;
    DWORD code = wide ? path_attribute_data(wide, &data) : wide_path_error(status);
    if (code == ERROR_SUCCESS && (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
    {
        HANDLE file = open_metadata_file(wide, FILE_READ_ATTRIBUTES, FILE_FLAG_OPEN_REPARSE_POINT, &code);
        if (file != INVALID_HANDLE_VALUE)
        {
            FILE_ATTRIBUTE_TAG_INFO info;
            if (GetFileInformationByHandleEx(file, FileAttributeTagInfo, &info, sizeof(info)))
                link = info.ReparseTag == IO_REPARSE_TAG_SYMLINK;
            else
                code = GetLastError();
            CloseHandle(file);
        }
    }
    free(wide);
    if (missing_path_error(code))
        code = ERROR_SUCCESS;
    if (error)
        *error = (int)code;
    return code == ERROR_SUCCESS ? link : -1;
}

int mm_native_path_is_symlink_utf8(const char *path)
{
    return mm_native_path_symlink_status_utf8(path, NULL) == 1;
}

static int path_metadata_utf8(const char *path, MMWide *size, MMNativeFileTime *modified)
{
    int status;
    WCHAR *wide = wide_path(path, &status);
    const WCHAR *name = wide ? wide : L"";
    WIN32_FILE_ATTRIBUTE_DATA data;
    DWORD code;
    if (!wide && (!path || *path))
        return (int)wide_path_error(status);
    code = path_attribute_data(name, &data);
    if (code == ERROR_SUCCESS && (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
    {
        HANDLE file = open_metadata_file(name, FILE_READ_ATTRIBUTES, 0, &code);
        if (file != INVALID_HANDLE_VALUE)
        {
            if (size)
            {
                FILE_STANDARD_INFO info;
                if (GetFileInformationByHandleEx(file, FileStandardInfo, &info, sizeof(info)))
                {
                    data.nFileSizeLow = info.EndOfFile.LowPart;
                    data.nFileSizeHigh = (DWORD)info.EndOfFile.HighPart;
                }
                else
                    code = GetLastError();
            }
            else
            {
                FILE_BASIC_INFO info;
                if (GetFileInformationByHandleEx(file, FileBasicInfo, &info, sizeof(info)))
                {
                    data.ftLastWriteTime.dwLowDateTime = info.LastWriteTime.LowPart;
                    data.ftLastWriteTime.dwHighDateTime = (DWORD)info.LastWriteTime.HighPart;
                }
                else
                    code = GetLastError();
            }
            CloseHandle(file);
        }
    }
    free(wide);
    if (code == ERROR_SUCCESS)
    {
        if (size)
        {
            size->low = data.nFileSizeLow;
            size->high = (MMI32)data.nFileSizeHigh;
        }
        else
        {
            modified->count.low = data.ftLastWriteTime.dwLowDateTime;
            modified->count.high = (MMI32)data.ftLastWriteTime.dwHighDateTime;
            modified->nanoseconds = 0;
        }
    }
    return (int)code;
}

int mm_native_path_file_size_utf8(const char *path, MMWide *size)
{
    return path_metadata_utf8(path, size, NULL);
}

int mm_native_path_modified_utf8(const char *path, MMNativeFileTime *modified)
{
    return path_metadata_utf8(path, NULL, modified);
}

int mm_native_path_size_utf8(const char *path, MMWide *size)
{
    WCHAR *wide = wide_path(path, NULL);
    HANDLE file;
    BY_HANDLE_FILE_INFORMATION info;
    int status, ok;
    if (!wide)
        return 0;
    status = open_identity_path(wide, &file);
    free(wide);
    if (status != MM_NATIVE_FOUND)
        return 0;
    ok = GetFileType(file) == FILE_TYPE_DISK && GetFileInformationByHandle(file, &info) &&
         !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && info.nFileSizeHigh <= 0x7fffffffUL;
    CloseHandle(file);
    if (ok)
    {
        size->high = (MMI32)info.nFileSizeHigh;
        size->low = info.nFileSizeLow;
    }
    return ok;
}

char *mm_native_temp_directory_utf8(void)
{
    WCHAR path[MAX_PATH + 1];
    const DWORD length = GetTempPathW(MAX_PATH + 1, path);
    WCHAR *absolute = length && length < MAX_PATH + 1 ? full_path_wide(path, NULL) : NULL;
    char *result = NULL;
    if (absolute)
    {
        const DWORD attributes = GetFileAttributesW(absolute);
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY))
            result = utf8_path(absolute);
    }
    free(absolute);
    return result;
}

static int open_parent_identity(WCHAR *path, WCHAR *leaf, HANDLE *output)
{
    if (leaf <= path)
        return MM_NATIVE_ERROR;
    if (leaf - path >= 2 && leaf[-2] == L':')
        *leaf = 0;
    else
        leaf[-1] = 0;
    return open_identity_path(path, output);
}

static MMNativeFileMatch match_missing_names(const WCHAR *a, const WCHAR *b)
{
    WCHAR *leaf_a, *leaf_b;
    WCHAR *full_a = full_path_wide(a, &leaf_a), *full_b = full_path_wide(b, &leaf_b);
    MMNativeFileMatch result = MM_NATIVE_FILE_MATCH_ERROR;
    if (full_a && full_b)
    {
        const int order = CompareStringOrdinal(full_a, -1, full_b, -1, TRUE);
        if (order)
            result = order == CSTR_EQUAL ? MM_NATIVE_FILE_SAME : MM_NATIVE_FILE_DISTINCT;
        if (result == MM_NATIVE_FILE_DISTINCT && leaf_a && leaf_b &&
            CompareStringOrdinal(leaf_a, -1, leaf_b, -1, TRUE) == CSTR_EQUAL)
        {
            HANDLE parent_a, parent_b;
            int status_a, status_b;
            status_a = open_parent_identity(full_a, leaf_a, &parent_a);
            status_b = open_parent_identity(full_b, leaf_b, &parent_b);
            if (status_a == MM_NATIVE_FOUND && status_b == MM_NATIVE_FOUND)
                result = match_handles(parent_a, parent_b);
            else if (status_a == MM_NATIVE_ERROR || status_b == MM_NATIVE_ERROR)
                result = MM_NATIVE_FILE_MATCH_ERROR;
            if (status_a == MM_NATIVE_FOUND) CloseHandle(parent_a);
            if (status_b == MM_NATIVE_FOUND) CloseHandle(parent_b);
        }
    }
    free(full_a);
    free(full_b);
    return result;
}

MMNativeFileMatch mm_native_file_match_utf8(void *source_file, const char *source, const char *destination)
{
    WCHAR *from = wide_path(source, NULL), *to = wide_path(destination, NULL);
    MMNativeFileMatch result = MM_NATIVE_FILE_MATCH_ERROR;
    HANDLE target, named;
    int status;
    if (!from || !to)
        goto done;
    if (!wcscmp(from, to))
    {
        result = MM_NATIVE_FILE_SAME;
        goto done;
    }
    status = open_identity_path(to, &target);
    if (status == MM_NATIVE_MISSING)
    {
        result = match_missing_names(from, to);
        if (result == MM_NATIVE_FILE_SAME)
        {
            status = open_identity_path(from, &named);
            if (status == MM_NATIVE_FOUND)
            {
                CloseHandle(named);
                result = MM_NATIVE_FILE_DISTINCT;
            }
            else if (status == MM_NATIVE_ERROR)
                result = MM_NATIVE_FILE_MATCH_ERROR;
        }
    }
    else if (status == MM_NATIVE_FOUND)
    {
        result = source_file ? match_handles(source_file, target) : MM_NATIVE_FILE_DISTINCT;
        if (result == MM_NATIVE_FILE_DISTINCT)
        {
            status = open_identity_path(from, &named);
            if (status == MM_NATIVE_FOUND)
            {
                result = match_handles(named, target);
                CloseHandle(named);
            }
            else if (status == MM_NATIVE_ERROR)
                result = MM_NATIVE_FILE_MATCH_ERROR;
        }
        CloseHandle(target);
    }
done:
    free(from);
    free(to);
    return result;
}

static void file_stamp(FILETIME time, char *stamp)
{
    ULARGE_INTEGER ticks;
    char reversed[20];
    size_t count = 0;
    ticks.LowPart = time.dwLowDateTime;
    ticks.HighPart = time.dwHighDateTime;
    /* Match the decimal FILETIME stamps from the Windows C++ store. */
    if (ticks.HighPart & 0x80000000UL)
    {
        *stamp++ = '-';
        ticks.QuadPart = 0 - ticks.QuadPart;
    }
    do
    {
        reversed[count++] = (char)('0' + ticks.QuadPart % 10);
        ticks.QuadPart /= 10;
    } while (ticks.QuadPart);
    while (count)
        *stamp++ = reversed[--count];
    *stamp = 0;
}

static MMNativeInputStatus open_input(MMNativeInput *input, const char *path, int nofollow, char *stamp)
{
    WCHAR *wide = wide_path(path, NULL);
    HANDLE file;
    LARGE_INTEGER length;
    BY_HANDLE_FILE_INFORMATION info;
    DWORD flags = FILE_FLAG_OVERLAPPED;
    DWORD previous, error;
    BOOL changed;
    if (!wide)
        return MM_NATIVE_INPUT_ERROR;
    if (nofollow)
        flags |= FILE_FLAG_OPEN_REPARSE_POINT;
    changed = SetThreadErrorMode(GetThreadErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX,
                                 &previous);
    file = CreateFileW(wide, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                       NULL, OPEN_EXISTING, flags, NULL);
    error = file == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
    if (changed)
        SetThreadErrorMode(previous, NULL);
    free(wide);
    if (file == INVALID_HANDLE_VALUE)
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_DIRECTORY
            ? MM_NATIVE_INPUT_MISSING : MM_NATIVE_INPUT_ERROR;
    if (GetFileType(file) != FILE_TYPE_DISK || !GetFileSizeEx(file, &length) || length.HighPart < 0 ||
        (nofollow && (!GetFileInformationByHandle(file, &info) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))))
    {
        CloseHandle(file);
        return MM_NATIVE_INPUT_ERROR;
    }
    input->file = file;
    if (stamp)
    {
        length.LowPart = info.nFileSizeLow;
        length.HighPart = (LONG)info.nFileSizeHigh;
        file_stamp(info.ftLastWriteTime, stamp);
    }
    input->length.low = length.LowPart;
    input->length.high = length.HighPart;
    return MM_NATIVE_INPUT_FOUND;
}

MMNativeInputStatus mm_native_input_open_status(MMNativeInput *input, const char *path)
{ return open_input(input, path, 0, NULL); }
int mm_native_input_open(MMNativeInput *input, const char *path)
{ return mm_native_input_open_status(input, path) == MM_NATIVE_INPUT_FOUND; }
int mm_native_input_open_nofollow(MMNativeInput *input, const char *path)
{ return mm_native_input_open_nofollow_status(input, path) == MM_NATIVE_INPUT_FOUND; }
MMNativeInputStatus mm_native_input_open_nofollow_status(MMNativeInput *input, const char *path)
{ return open_input(input, path, 1, NULL); }

int mm_native_input_open_observed(MMNativeInput *input, const char *path, char stamp[MM_NATIVE_INPUT_STAMP_CAPACITY])
{ return open_input(input, path, 1, stamp) == MM_NATIVE_INPUT_FOUND; }

MMNativeInputStatus mm_native_directory_status_utf8(const char *path)
{
    WCHAR *wide = wide_path(path, NULL);
    DWORD attributes, error;
    if (!wide)
        return MM_NATIVE_INPUT_ERROR;
    attributes = GetFileAttributesW(wide);
    error = GetLastError();
    free(wide);
    if (attributes != INVALID_FILE_ATTRIBUTES)
        return (attributes & FILE_ATTRIBUTE_DIRECTORY) && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT)
            ? MM_NATIVE_INPUT_FOUND : MM_NATIVE_INPUT_ERROR;
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND
        ? MM_NATIVE_INPUT_MISSING : MM_NATIVE_INPUT_ERROR;
}

MMU32 mm_native_input_read_block(void *file, MMWide position, void *bytes, MMU32 count)
{
    OVERLAPPED operation = {0};
    DWORD transferred;
    BOOL ok;
    operation.Offset = position.low;
    operation.OffsetHigh = (DWORD)position.high;
    operation.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!operation.hEvent)
        return 0;
    ok = ReadFile(file, bytes, count, NULL, &operation);
    if (ok || GetLastError() == ERROR_IO_PENDING)
        ok = GetOverlappedResult(file, &operation, &transferred, TRUE);
    CloseHandle(operation.hEvent);
    return ok ? (MMU32)transferred : 0;
}

void *mm_native_file_temporary(void)
{
    static volatile LONG serial;
    const unsigned long process = GetCurrentProcessId() * 0x9e3779b9UL;
    WCHAR path[MAX_PATH];
    char leaf[sizeof("3mm-01234567")];
    DWORD base, error, previous;
    BOOL changed;
    HANDLE file = INVALID_HANDLE_VALUE;
    unsigned attempt, i;
    base = GetTempPathW(MAX_PATH, path);
    if (!base || base > MAX_PATH - sizeof(leaf))
        return NULL;
    changed = SetThreadErrorMode(GetThreadErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &previous);
    for (attempt = 0; attempt < 128; ++attempt)
    {
        sprintf(leaf, "3mm-%08lx", process + (unsigned long)InterlockedIncrement(&serial));
        for (i = 0; i < sizeof(leaf); ++i)
            path[base + i] = (WCHAR)leaf[i];
        file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE | DELETE, 0, NULL, CREATE_NEW,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
        if (file != INVALID_HANDLE_VALUE)
            break;
        error = GetLastError();
        if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS)
            break;
    }
    if (changed)
        SetThreadErrorMode(previous, NULL);
    return file == INVALID_HANDLE_VALUE ? NULL : file;
}
int mm_native_file_close_checked(void *handle) { return !handle || CloseHandle(handle); }
void mm_native_file_close(void *handle) { (void)mm_native_file_close_checked(handle); }
int mm_native_file_flush(void *handle) { return FlushFileBuffers(handle) != 0; }
int mm_native_file_seek(void *handle, MMU32 position)
{ return position <= 0x7fffffffUL && SetFilePointer(handle,position,NULL,FILE_BEGIN) != INVALID_SET_FILE_POINTER; }
int mm_native_file_resize(void *handle, MMU32 bytes) { return mm_native_file_seek(handle,bytes) && SetEndOfFile(handle); }
int mm_native_file_size(void *handle, MMU32 *bytes)
{
    LARGE_INTEGER length;
    if (!GetFileSizeEx(handle,&length) || length.QuadPart < 0 || length.QuadPart > 0x7fffffffL) return 0;
    *bytes = (MMU32)length.QuadPart; return 1;
}
int mm_native_file_read(void *handle, void *data, MMU32 bytes)
{ DWORD transferred; return ReadFile(handle,data,bytes,&transferred,NULL) && transferred == bytes; }
int mm_native_file_write(void *handle, const void *data, MMU32 bytes)
{ DWORD transferred; return WriteFile(handle,data,bytes,&transferred,NULL) && transferred == bytes; }
int mm_native_path_info(const MMNativePathChar *path, MMNativePathInfo *info)
{
    DWORD bits = GetFileAttributes(native(path)); DWORD error;
    if (bits != INVALID_FILE_ATTRIBUTES) { *info = attributes(bits); return MM_NATIVE_FOUND; }
    error = GetLastError();
    /* A missing parent remains an error for Filename::TExists. */
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_INVALID_DRIVE ? MM_NATIVE_MISSING : MM_NATIVE_ERROR;
}
int mm_native_path_delete(const MMNativePathChar *path) { return DeleteFile(native(path)) != 0; }
int mm_native_path_rename(const MMNativePathChar *source, const MMNativePathChar *destination)
{
    DWORD bits = GetFileAttributes(native(source));
    return bits != INVALID_FILE_ATTRIBUTES && !(bits & FILE_ATTRIBUTE_READONLY) && MoveFile(native(source),native(destination));
}
int mm_native_path_delete_utf8(const char *path)
{
    WCHAR *wide = wide_path(path, NULL);
    int result = wide && DeleteFileW(wide);
    free(wide);
    return result;
}
int mm_native_path_rename_utf8(const char *source, const char *destination)
{
    WCHAR *from = wide_path(source, NULL), *to = wide_path(destination, NULL);
    DWORD bits = from ? GetFileAttributesW(from) : INVALID_FILE_ATTRIBUTES;
    int result = to && bits != INVALID_FILE_ATTRIBUTES && !(bits & FILE_ATTRIBUTE_READONLY) && MoveFileW(from, to);
    free(from);
    free(to);
    return result;
}

int mm_native_directory_publish_utf8(const char *source, const char *destination)
{
    return mm_native_path_rename_utf8(source, destination);
}

static DWORD rename_utf8(const char *source, const char *destination, DWORD flags)
{
    int from_status, to_status;
    WCHAR *from = wide_path(source, &from_status), *to = wide_path(destination, &to_status);
    DWORD result;
    if (!from || !to)
        result = wide_path_error(from ? to_status : from_status);
    else
        result = MoveFileExW(from, to, flags) ? ERROR_SUCCESS : GetLastError();
    free(from);
    free(to);
    return result;
}

int mm_native_directory_publish_utf8_result(const char *source, const char *destination)
{
    return (int)rename_utf8(source, destination, 0);
}

int mm_native_copy_file_utf8(const char *source, const char *destination, int *cleanup)
{
    int status;
    WCHAR *from = wide_path(source, &status), *to;
    DWORD result;
    *cleanup = 0;
    if (!from)
        return (int)wide_path_error(status);
    to = wide_path(destination, &status);
    if (!to)
        result = wide_path_error(status);
    else if (GetFileAttributesW(to) != INVALID_FILE_ATTRIBUTES)
        result = ERROR_FILE_EXISTS;
    else
    {
        result = CopyFileW(from, to, TRUE) ? ERROR_SUCCESS : GetLastError();
        *cleanup = result != ERROR_FILE_EXISTS && result != ERROR_ALREADY_EXISTS;
    }
    free(to);
    free(from);
    return (int)result;
}

int mm_native_directory_rename_utf8(const char *source, const char *destination, int *error)
{
    const DWORD result = rename_utf8(source, destination, MOVEFILE_REPLACE_EXISTING);
    if (error)
        *error = (int)result;
    return result == ERROR_SUCCESS;
}

int mm_native_file_rename_utf8(const char *source, const char *destination)
{
    return (int)rename_utf8(source, destination, MOVEFILE_COPY_ALLOWED | MOVEFILE_REPLACE_EXISTING);
}

#ifdef FILE_RENAME_FLAG_POSIX_SEMANTICS
static int replace_shared_file(const WCHAR *source, const WCHAR *destination)
{
    DWORD units = GetFullPathNameW(destination, 0, NULL, NULL);
    DWORD length, bytes;
    FILE_RENAME_INFO *rename;
    HANDLE file;
    int result = 0;
    if (!units || units > 32768)
        return 0;
    bytes = (DWORD)offsetof(FILE_RENAME_INFO, FileName) + units * sizeof(WCHAR);
    rename = calloc(1, bytes);
    if (!rename)
        return 0;
    length = GetFullPathNameW(destination, units, rename->FileName, NULL);
    if (length && length < units)
    {
        file = CreateFileW(source, DELETE | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file != INVALID_HANDLE_VALUE)
        {
            rename->Flags = FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS;
            rename->FileNameLength = length * sizeof(WCHAR);
            result = FlushFileBuffers(file) && SetFileInformationByHandle(file, FileRenameInfoEx, rename, bytes);
            CloseHandle(file);
        }
    }
    free(rename);
    return result;
}
#endif

int mm_native_path_replace_utf8(const char *source, const char *destination)
{
    WCHAR *from = wide_path(source, NULL), *to = wide_path(destination, NULL);
    int result = from && to && MoveFileExW(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
#ifdef FILE_RENAME_FLAG_POSIX_SEMANTICS
    DWORD error = result ? ERROR_SUCCESS : GetLastError();
    /* Replace the name while readers that shared delete keep the old file. */
    if (from && to && (error == ERROR_ACCESS_DENIED || error == ERROR_SHARING_VIOLATION))
        result = replace_shared_file(from, to);
#endif
    free(from);
    free(to);
    return result;
}
static int create_directory_wide(const WCHAR *path, int directory_collision, DWORD *error)
{
    DWORD code;
    int result = MM_NATIVE_DIRECTORY_ERROR;
    if (CreateDirectoryW(path, NULL))
    {
        code = ERROR_SUCCESS;
        result = MM_NATIVE_DIRECTORY_CREATED;
    }
    else
    {
        code = GetLastError();
        if (!directory_collision && (code == ERROR_ALREADY_EXISTS || code == ERROR_FILE_EXISTS))
            result = MM_NATIVE_DIRECTORY_EXISTS;
        else if (directory_collision && code == ERROR_ALREADY_EXISTS)
        {
            DWORD attributes;
            code = target_attributes(path, &attributes);
            if (code == ERROR_SUCCESS)
            {
                if (attributes & FILE_ATTRIBUTE_DIRECTORY)
                    result = MM_NATIVE_DIRECTORY_EXISTS;
                else
                    code = ERROR_ALREADY_EXISTS;
            }
        }
    }
    *error = code;
    return result;
}

static int create_directory_utf8(const char *path, int directory_collision, int *error)
{
    int status, result = MM_NATIVE_DIRECTORY_ERROR;
    WCHAR *wide = wide_path(path, &status);
    DWORD code;
    if (wide)
        result = create_directory_wide(wide, directory_collision, &code);
    else
        code = wide_path_error(status);
    free(wide);
    if (error)
        *error = (int)code;
    return result;
}

int mm_native_directory_create_utf8(const char *path, int private_directory, int *error)
{
    (void)private_directory;
    return create_directory_utf8(path, 0, error);
}

int mm_native_directory_reserve_utf8(const char *path, int *error)
{
    return create_directory_utf8(path, 1, error);
}

static int wide_separator(WCHAR ch)
{
    return ch == L'\\' || ch == L'/';
}

static int drive_prefix(const WCHAR *path, size_t length)
{
    return length >= 2 && path[1] == L':' &&
           ((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z'));
}

static size_t directory_components_start(const WCHAR *path, size_t length)
{
    size_t start = 0;
    if (drive_prefix(path, length))
        start = 2;
    else if (length >= 4 && wide_separator(path[0]) && path[1] == L'?' && path[2] == L'?' &&
             wide_separator(path[3]))
        start = 3;
    else if (length >= 3 && wide_separator(path[0]) && wide_separator(path[1]) && !wide_separator(path[2]))
    {
        start = 3;
        while (start < length && !wide_separator(path[start]))
            ++start;
    }
    while (start < length && wide_separator(path[start]))
        ++start;
    if (start && length - start >= 3 && drive_prefix(path + start, length - start) && wide_separator(path[start + 2]))
        start += 2;
    return start;
}

int mm_native_directory_ensure_utf8(const char *path, int *error)
{
    int status, result = -1;
    WCHAR *wide = wide_path(path, &status);
    DWORD code = ERROR_SUCCESS, last_blocker = ERROR_SUCCESS;
    if (wide)
    {
        const size_t length = wcslen(wide);
        size_t end = directory_components_start(wide, length);
        while (end < length)
        {
            WCHAR saved;
            while (wide_separator(wide[end]))
                ++end;
            while (end < length && !wide_separator(wide[end]))
                ++end;
            saved = wide[end];
            wide[end] = 0;
            create_directory_wide(wide, 1, &code);
            wide[end] = saved;
            if (code != ERROR_SUCCESS && !missing_path_error(code))
                last_blocker = code;
        }
        result = code == ERROR_SUCCESS ? 1 : code == ERROR_ALREADY_EXISTS ? 0 : -1;
        /* A blocked ancestor is more specific than a missing child path. */
        if (code != ERROR_SUCCESS && last_blocker != ERROR_SUCCESS)
            code = last_blocker;
        free(wide);
    }
    else
        code = path && !*path ? ERROR_PATH_NOT_FOUND : wide_path_error(status);
    if (error)
        *error = (int)code;
    return result;
}
int mm_native_directory_create_exclusive_utf8(const char *path)
{
    return mm_native_directory_create_utf8(path, 1, NULL);
}
int mm_native_directory_remove_utf8(const char *path)
{
    WCHAR *wide = wide_path(path, NULL);
    int result = wide && RemoveDirectoryW(wide);
    free(wide);
    return result;
}

typedef struct StageDirectory
{
    struct StageDirectory *parent;
    WCHAR *path;
    HANDLE file, entries;
    WIN32_FIND_DATAW entry;
} StageDirectory;

static WCHAR *join_wide_path(const WCHAR *parent, const WCHAR *leaf)
{
    const size_t length = wcslen(parent), units = wcslen(leaf);
    const int separator = length && parent[length - 1] != L'\\';
    WCHAR *path;
    if (length + separator + units >= 32768)
        return NULL;
    path = malloc((length + separator + units + 1) * sizeof(*path));
    if (!path)
        return NULL;
    memcpy(path, parent, length * sizeof(*path));
    if (separator)
        path[length] = L'\\';
    memcpy(path + length + separator, leaf, (units + 1) * sizeof(*path));
    return path;
}

static const WCHAR *ordinary_path(const WCHAR *path, int *unc)
{
    *unc = 0;
    if (!wcsncmp(path, L"\\\\?\\UNC\\", 8))
    {
        *unc = 1;
        return path + 8;
    }
    if (!wcsncmp(path, L"\\\\?\\", 4))
        return path + 4;
    if (!wcsncmp(path, L"\\\\", 2))
    {
        *unc = 1;
        return path + 2;
    }
    return path;
}

static int same_stage_path(const WCHAR *expected, const WCHAR *actual)
{
    int expected_unc, actual_unc;
    size_t a, b;
    expected = ordinary_path(expected, &expected_unc);
    actual = ordinary_path(actual, &actual_unc);
    a = wcslen(expected);
    b = wcslen(actual);
    while (a && expected[a - 1] == L'\\')
        --a;
    while (b && actual[b - 1] == L'\\')
        --b;
    return expected_unc == actual_unc && a == b && !wcsncmp(expected, actual, a);
}

static WCHAR *verified_stage_path(HANDLE file, const WCHAR *expected)
{
    DWORD error;
    WCHAR *actual = final_path_wide(file, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS, &error);
    if (actual && same_stage_path(expected, actual))
        return actual;
    free(actual);
    return NULL;
}

static HANDLE open_stage_entry(const WCHAR *path, DWORD access)
{
    /* Keep each real directory open without delete sharing while opening its
     * children. Open reparse points themselves so removal cannot follow one. */
    return CreateFileW(path, access | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                       NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
}

static int stage_entry_matches(HANDLE file, const WCHAR *path)
{
    WCHAR *actual = verified_stage_path(file, path);
    const int matches = actual != NULL;
    free(actual);
    return matches;
}

static int real_stage_directory(DWORD attributes)
{
    return (attributes & FILE_ATTRIBUTE_DIRECTORY) && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
}

static int mark_stage_entry_deleted(HANDLE file)
{
    FILE_DISPOSITION_INFO disposition;
#ifdef FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE
    FILE_DISPOSITION_INFO_EX extended;
    extended.Flags = FILE_DISPOSITION_FLAG_DELETE | FILE_DISPOSITION_FLAG_POSIX_SEMANTICS |
                     FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE;
    if (SetFileInformationByHandle(file, FileDispositionInfoEx, &extended, sizeof(extended)))
        return 1;
#endif
    disposition.DeleteFile = TRUE;
    return SetFileInformationByHandle(file, FileDispositionInfo, &disposition, sizeof(disposition)) != 0;
}

int mm_native_remove_entry_utf8(const char *path, int *error)
{
    int status, removed = 0;
    WCHAR *wide = wide_path(path, &status);
    DWORD code = wide ? ERROR_SUCCESS : wide_path_error(status);
    if (wide)
    {
        HANDLE file = CreateFileW(wide, DELETE | FILE_READ_ATTRIBUTES,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                                  FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
        if (file == INVALID_HANDLE_VALUE)
        {
            code = GetLastError();
            if (missing_path_error(code))
                code = ERROR_SUCCESS;
        }
        else
        {
            removed = mark_stage_entry_deleted(file);
            if (!removed)
                code = GetLastError();
            CloseHandle(file);
        }
        free(wide);
    }
    *error = (int)code;
    return code == ERROR_SUCCESS ? removed : -1;
}

static StageDirectory *push_stage_directory(StageDirectory *parent, WCHAR *path, HANDLE file)
{
    StageDirectory *directory = malloc(sizeof(*directory));
    if (directory)
    {
        directory->parent = parent;
        directory->path = path;
        directory->file = file;
        directory->entries = INVALID_HANDLE_VALUE;
    }
    return directory;
}

static StageDirectory *pop_stage_directory(StageDirectory *directory)
{
    StageDirectory *parent = directory->parent;
    if (directory->entries != INVALID_HANDLE_VALUE)
        FindClose(directory->entries);
    CloseHandle(directory->file);
    free(directory->path);
    free(directory);
    return parent;
}

static int stage_directory_next(StageDirectory *directory, DWORD *error)
{
    if (directory->entries == INVALID_HANDLE_VALUE)
    {
        WCHAR *pattern = join_wide_path(directory->path, L"*");
        if (!pattern)
        {
            *error = ERROR_NOT_ENOUGH_MEMORY;
            return MM_NATIVE_ITERATION_ERROR;
        }
        directory->entries = FindFirstFileW(pattern, &directory->entry);
        *error = GetLastError();
        free(pattern);
        if (directory->entries != INVALID_HANDLE_VALUE)
            return MM_NATIVE_ENTRY;
    }
    else
    {
        if (FindNextFileW(directory->entries, &directory->entry))
            return MM_NATIVE_ENTRY;
        *error = GetLastError();
    }
    return *error == ERROR_NO_MORE_FILES || *error == ERROR_FILE_NOT_FOUND ? MM_NATIVE_END : MM_NATIVE_ITERATION_ERROR;
}

static DWORD remove_stage_child(StageDirectory **directory)
{
    const WCHAR *leaf = (*directory)->entry.cFileName;
    WCHAR *path;
    HANDLE file;
    BY_HANDLE_FILE_INFORMATION info;
    DWORD error = ERROR_SUCCESS;
    if (!wcscmp(leaf, L".") || !wcscmp(leaf, L".."))
        return ERROR_SUCCESS;
    path = join_wide_path((*directory)->path, leaf);
    if (!path)
        return ERROR_NOT_ENOUGH_MEMORY;
    file = open_stage_entry(path, DELETE);
    if (file != INVALID_HANDLE_VALUE)
    {
        if (!GetFileInformationByHandle(file, &info))
            error = GetLastError();
        else if (!stage_entry_matches(file, path))
            error = ERROR_ACCESS_DENIED;
        else if (real_stage_directory(info.dwFileAttributes))
        {
            StageDirectory *child = push_stage_directory(*directory, path, file);
            if (child)
            {
                *directory = child;
                return ERROR_SUCCESS;
            }
            error = ERROR_NOT_ENOUGH_MEMORY;
        }
        else if (!mark_stage_entry_deleted(file))
            error = GetLastError();
        CloseHandle(file);
    }
    else
    {
        error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
            error = ERROR_SUCCESS;
    }
    free(path);
    return error;
}

static DWORD remove_stage_directories(StageDirectory *directory)
{
    DWORD error = ERROR_SUCCESS;
    while (directory && error == ERROR_SUCCESS)
    {
        const int status = stage_directory_next(directory, &error);
        if (status == MM_NATIVE_ENTRY)
            error = remove_stage_child(&directory);
        else if (status == MM_NATIVE_END)
        {
            if (directory->entries != INVALID_HANDLE_VALUE)
                FindClose(directory->entries);
            directory->entries = INVALID_HANDLE_VALUE;
            error = mark_stage_entry_deleted(directory->file) ? ERROR_SUCCESS : GetLastError();
            directory = pop_stage_directory(directory);
        }
    }
    while (directory)
        directory = pop_stage_directory(directory);
    return error;
}

static DWORD remove_named_stage_entry(const WCHAR *stage, const WCHAR *name)
{
    WCHAR *path = join_wide_path(stage, name);
    HANDLE file;
    DWORD error = ERROR_SUCCESS;
    if (!path)
        return ERROR_NOT_ENOUGH_MEMORY;
    file = open_stage_entry(path, DELETE);
    if (file != INVALID_HANDLE_VALUE)
    {
        if (!stage_entry_matches(file, path))
            error = ERROR_ACCESS_DENIED;
        else if (!mark_stage_entry_deleted(file))
            error = GetLastError();
        CloseHandle(file);
    }
    else
    {
        error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
            error = ERROR_SUCCESS;
    }
    free(path);
    return error;
}

static DWORD remove_stage_root(HANDLE parent, const WCHAR *expected, const WCHAR *leaf, const WCHAR *entry,
                               int recursive)
{
    BY_HANDLE_FILE_INFORMATION info;
    WCHAR *actual, *path;
    HANDLE file;
    StageDirectory *directory = NULL;
    DWORD error;
    if (!GetFileInformationByHandle(parent, &info))
        return GetLastError();
    if (!real_stage_directory(info.dwFileAttributes))
        return ERROR_ACCESS_DENIED;
    actual = verified_stage_path(parent, expected);
    if (!actual)
        return ERROR_ACCESS_DENIED;
    path = join_wide_path(actual, leaf);
    free(actual);
    if (!path)
        return ERROR_NOT_ENOUGH_MEMORY;
    file = open_stage_entry(path, entry ? 0 : DELETE);
    if (file != INVALID_HANDLE_VALUE)
    {
        if (!GetFileInformationByHandle(file, &info))
            error = GetLastError();
        else if (!real_stage_directory(info.dwFileAttributes) || !stage_entry_matches(file, path))
            error = ERROR_ACCESS_DENIED;
        else if (recursive)
        {
            directory = push_stage_directory(NULL, path, file);
            if (directory)
                return remove_stage_directories(directory);
            error = ERROR_NOT_ENOUGH_MEMORY;
        }
        else if (entry)
            error = remove_named_stage_entry(path, entry);
        else
            error = mark_stage_entry_deleted(file) ? ERROR_SUCCESS : GetLastError();
        CloseHandle(file);
    }
    else
    {
        error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
            error = ERROR_SUCCESS;
    }
    free(path);
    return error;
}

static int remove_stage_utf8(const char *parent, const char *leaf, const char *entry, int recursive)
{
    WCHAR *wide = wide_path(parent, NULL), *name = wide_path(leaf, NULL);
    WCHAR *member = entry ? wide_path(entry, NULL) : NULL;
    WCHAR *full = wide ? full_path_wide(wide, NULL) : NULL;
    DWORD error = ERROR_INVALID_NAME;
    if (full && name && (!entry || member))
    {
        size_t length = wcslen(full);
        HANDLE directory;
        if (length > 1 && full[length - 1] == L'\\' && full[length - 2] != L':')
            full[length - 1] = 0;
        directory = open_stage_entry(full, 0);
        if (directory != INVALID_HANDLE_VALUE)
        {
            error = remove_stage_root(directory, full, name, member, recursive);
            CloseHandle(directory);
        }
        else
        {
            error = GetLastError();
            if (!recursive && (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND))
                error = ERROR_SUCCESS;
        }
    }
    free(full);
    free(member);
    free(name);
    free(wide);
    return (int)error;
}

int mm_native_remove_stage_tree_utf8(const char *parent, const char *leaf)
{
    return remove_stage_utf8(parent, leaf, NULL, 1);
}

int mm_native_remove_stage_entry_utf8(const char *parent, const char *stage, const char *entry)
{
    if (!*stage || strpbrk(stage, "/\\:") || !strcmp(stage, ".") || !strcmp(stage, "..") ||
        (entry && (!*entry || strpbrk(entry, "/\\:") || !strcmp(entry, ".") || !strcmp(entry, ".."))))
        return ERROR_INVALID_NAME;
    return remove_stage_utf8(parent, stage, entry, 0);
}

int mm_native_make_directory(const MMNativePathChar *path) { return CreateDirectory(native(path),NULL) != 0; }
int mm_native_delete_directory(const MMNativePathChar *path) { return RemoveDirectory(native(path)) != 0; }
int mm_native_paths_equal(const MMNativePathChar *a, const MMNativePathChar *b)
{
    size_t count = (size_t)lstrlen(native(a)), block;
    TCHAR left[255], right[255];
    if (count != (size_t)lstrlen(native(b))) return 0;
    while (count) {
        block = count < 255 ? count : 255;
        memcpy(left,native(a),block * sizeof(TCHAR)); memcpy(right,native(b),block * sizeof(TCHAR));
        CharUpperBuff(left,(DWORD)block); CharUpperBuff(right,(DWORD)block);
        if (memcmp(left,right,block * sizeof(TCHAR))) return 0;
        a += block; b += block; count -= block;
    }
    return 1;
}
int mm_native_is_separator(MMNativePathChar ch) { return ch == '\\' || ch == '/'; }
MMNativePathChar mm_native_separator(void) { return '\\'; }
size_t mm_native_lookup_leaf(const MMNativePathChar *path, MMNativePathChar *output, size_t capacity)
{
    WIN32_FIND_DATA data; HANDLE handle; size_t length = 0;
    if (!output || !capacity) return 0;
    output[0] = 0; if (!path || !*path) return 0;
    handle = FindFirstFile(native(path),&data); if (handle == INVALID_HANDLE_VALUE) return 0;
    FindClose(handle); while (data.cFileName[length]) ++length;
    if (!length || length >= capacity) return 0;
    memcpy(output,data.cFileName,(length + 1) * sizeof(MMNativePathChar)); return length;
}
size_t mm_native_full_path(const MMNativePathChar *input, MMNativePathChar *output, size_t capacity, MMNativePathChar **leaf)
{
    TCHAR *native_leaf;
    DWORD length = GetFullPathName(native(input),(DWORD)capacity,native_out(output),&native_leaf);
    if (!length || length >= capacity) return 0;
    if (leaf) *leaf = (MMNativePathChar *)native_leaf;
    return length;
}
static size_t search_path_length(const MMNativePathChar *input, const MMNativePathChar *search,
                                 MMNativePathChar *output, size_t capacity)
{
    return SearchPath(native(search),native(input),NULL,(DWORD)capacity,native_out(output),NULL);
}
size_t mm_native_find_path(const MMNativePathChar *input, const MMNativePathChar *search, MMNativePathChar *output, size_t capacity)
{
    const size_t length = search_path_length(input, search, output, capacity);
    return length < capacity ? length : 0;
}
size_t mm_native_find_include_path(const MMNativePathChar *input, MMNativePathChar *output, size_t capacity)
{
    static MMNativePathChar include_paths[1024];
    if (!include_paths[0])
    {
        const DWORD limit = sizeof(include_paths) / sizeof(*include_paths) - 1;
        const DWORD length = GetEnvironmentVariable(TEXT("include"), native_out(include_paths), limit);
        if (!length || length >= limit)
            include_paths[0] = 0;
    }
    return search_path_length(input, include_paths, output, capacity);
}
size_t mm_native_temp_path(MMNativePathChar *output, size_t capacity)
{
    DWORD length = GetTempPath((DWORD)capacity,native_out(output)); return !length || length >= capacity ? 0 : length;
}
int mm_native_make_directories(const MMNativePathChar *path)
{
    MMNativePathChar *copy; size_t length, i; MMNativePathInfo info; int result, absolute;
    if (!path || !*path) return 0;
    absolute = (mm_native_is_separator(path[0]) && mm_native_is_separator(path[1])) ||
               (path[1] == ':' && mm_native_is_separator(path[2]));
    if (!absolute) return 0;
    length = (size_t)lstrlen(native(path));
    if (length >= (size_t)-1 / sizeof(*copy)) return 0;
    copy = (MMNativePathChar *)malloc((length + 1) * sizeof(*copy)); if (!copy) return 0;
    memcpy(copy,path,(length + 1) * sizeof(*copy));
    for (i = 0; i < length; ++i) if (copy[i] == '/') copy[i] = '\\';
    if (mm_native_path_info(copy,&info) == MM_NATIVE_FOUND) { result = info.directory; free(copy); return result; }
    /* Keep the existing ownerless shell call and confirm the directory. */
    SHCreateDirectoryEx(NULL,native(copy),NULL);
    result = mm_native_path_info(copy,&info) == MM_NATIVE_FOUND && info.directory;
    free(copy); return result;
}
int mm_native_change_directory(const MMNativePathChar *path, MMU32 *error)
{
    int valid = path && *path;
    int result = valid && SetCurrentDirectory(native(path)) != 0;
    if (error) *error = result ? 0 : valid ? GetLastError() : ERROR_INVALID_PARAMETER;
    return result;
}
size_t mm_native_current_directory(MMNativePathChar *output, size_t capacity)
{
    DWORD length;
    if (!output || !capacity) return 0;
    output[0] = 0; if (capacity > 0xffffffffUL) return 0;
    length = GetCurrentDirectory((DWORD)capacity,native_out(output));
    if (!length || length >= capacity) { output[0] = 0; return 0; }
    return length;
}
size_t mm_native_executable_path(MMNativePathChar *output, size_t capacity)
{
    DWORD length;
    if (!output || !capacity) return 0;
    output[0] = 0; if (capacity > 0xffffffffUL) return 0;
    length = GetModuleFileName(NULL,native_out(output),(DWORD)capacity);
    if (!length || length >= capacity) { output[0] = 0; return 0; }
    return length;
}
MMU32 mm_native_root_mask(void) { return GetLogicalDrives(); }
MMU32 mm_native_suppress_media_errors(void) { return SetErrorMode(SEM_FAILCRITICALERRORS); }
void mm_native_restore_media_errors(MMU32 token) { SetErrorMode(token); }
int mm_native_root_path(unsigned index, MMNativePathChar *output, size_t capacity)
{
    if (index >= 26 || capacity < 4) return 0;
    output[0] = (MMNativePathChar)('A' + index); output[1] = ':'; output[2] = '\\'; output[3] = 0; return 1;
}
MMU32 mm_native_volume_kinds(const MMNativePathChar *path)
{
    TCHAR root[4];
    if (!path[0] || !path[1] || path[1] != ':' || !mm_native_is_separator(path[2])) return MM_NATIVE_VOLUME_NETWORK;
    root[0] = native(path)[0]; root[1] = ':'; root[2] = '\\'; root[3] = 0;
    switch (GetDriveType(root)) {
    case DRIVE_FIXED: case DRIVE_RAMDISK: return 0;
    case DRIVE_REMOVABLE:
        return MM_NATIVE_VOLUME_REMOVABLE |
               ((root[0] == 'A' || root[0] == 'a' || root[0] == 'B' || root[0] == 'b') ? MM_NATIVE_VOLUME_FLOPPY : 0);
    case DRIVE_CDROM: return MM_NATIVE_VOLUME_REMOVABLE | MM_NATIVE_VOLUME_CD;
    default: return MM_NATIVE_VOLUME_NETWORK;
    }
}
int mm_native_directory_first(const MMNativePathChar *pattern, void **handle, MMNativePathChar *name, MMNativePathInfo *info)
{
    WIN32_FIND_DATA data; HANDLE found = FindFirstFile(native(pattern),&data); DWORD error;
    *handle = found == INVALID_HANDLE_VALUE ? NULL : found;
    if (!*handle) { error = GetLastError(); return error == ERROR_FILE_NOT_FOUND || error == ERROR_NO_MORE_FILES ? MM_NATIVE_END : MM_NATIVE_ITERATION_ERROR; }
    entry(&data,name,info); return MM_NATIVE_ENTRY;
}
int mm_native_directory_next(void *handle, MMNativePathChar *name, MMNativePathInfo *info)
{
    WIN32_FIND_DATA data;
    if (!FindNextFile(handle,&data)) return GetLastError() == ERROR_NO_MORE_FILES ? MM_NATIVE_END : MM_NATIVE_ITERATION_ERROR;
    entry(&data,name,info); return MM_NATIVE_ENTRY;
}
void mm_native_directory_close(void *handle) { if (handle) FindClose(handle); }

static int scan_failure(MMNativeScanFailure failure, void *context, MMNativeScanOperation operation, DWORD code)
{
    if (failure)
        failure(context, operation, NULL, (int)code);
    return -1;
}

static int visit_directory(const char *directory, int all_entries, int nonempty, int (*visit)(void *, const char *),
                           int (*visit_row)(void *, const MMNativeDirectoryEntry *), MMNativeScanFailure failure,
                           void *context)
{
    int status;
    WCHAR *wide = wide_path(directory, &status), *pattern;
    WIN32_FIND_DATAW data;
    HANDLE found;
    char name[1024];
    size_t length;
    DWORD error, attributes;
    MMNativeScanOperation advance_error = all_entries ? MM_NATIVE_SCAN_OPEN : MM_NATIVE_SCAN_NEXT;
    int result = -1;
    if (!wide)
        return scan_failure(failure, context, MM_NATIVE_SCAN_STATUS, wide_path_error(status));
    if (nonempty)
    {
        attributes = GetFileAttributesW(wide);
        if (attributes == INVALID_FILE_ATTRIBUTES)
        {
            error = GetLastError();
            free(wide);
            if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_DIRECTORY)
                return 0;
            return scan_failure(failure, context, MM_NATIVE_SCAN_STATUS, error);
        }
        if (!(attributes & FILE_ATTRIBUTE_DIRECTORY) || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
        {
            free(wide);
            return 0;
        }
    }
    length = wcslen(wide);
    pattern = length < 32768 ? malloc((length + 3) * sizeof(*pattern)) : NULL;
    if (!pattern)
    {
        free(wide);
        return scan_failure(failure, context, MM_NATIVE_SCAN_OPEN,
                            length < 32768 ? ERROR_NOT_ENOUGH_MEMORY : ERROR_FILENAME_EXCED_RANGE);
    }
    memcpy(pattern, wide, length * sizeof(*pattern));
    if (!wide_separator(wide[length - 1]) && !(all_entries && length == 2 && drive_prefix(wide, length)))
        pattern[length++] = L'\\';
    pattern[length++] = L'*';
    pattern[length] = 0;
    found = FindFirstFileW(pattern, &data);
    error = GetLastError();
    free(pattern);
    if (found == INVALID_HANDLE_VALUE)
    {
        attributes = GetFileAttributesW(wide);
        if ((error == ERROR_FILE_NOT_FOUND || error == ERROR_NO_MORE_FILES) &&
            attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) &&
            (!nonempty || !(attributes & FILE_ATTRIBUTE_REPARSE_POINT)))
            result = 1;
        else
            result = scan_failure(failure, context, MM_NATIVE_SCAN_OPEN, error);
    }
    else
    {
        for (;;)
        {
            const int selected = all_entries ? wcscmp(data.cFileName, L".") && wcscmp(data.cFileName, L"..") :
                !(data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)) &&
                (!nonempty || data.nFileSizeHigh || data.nFileSizeLow);
            if (selected)
            {
                int more;
                advance_error = MM_NATIVE_SCAN_NEXT;
                if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, data.cFileName, -1, name, sizeof(name), NULL, NULL))
                {
                    result = scan_failure(failure, context, MM_NATIVE_SCAN_NAME, GetLastError());
                    break;
                }
                if (visit_row)
                {
                    MMNativeDirectoryEntry row = {0};
                    row.name = name;
                    if (!(data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                    {
                        row.metadata = 1;
                        row.directory = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                        row.size.low = data.nFileSizeLow;
                        row.size.high = (MMI32)data.nFileSizeHigh;
                        row.modified.count.low = data.ftLastWriteTime.dwLowDateTime;
                        row.modified.count.high = (MMI32)data.ftLastWriteTime.dwHighDateTime;
                    }
                    more = visit_row(context, &row);
                }
                else
                    more = visit(context, name);
                if (!more)
                {
                    if (all_entries)
                        result = 0;
                    break;
                }
            }
            if (!FindNextFileW(found, &data))
            {
                error = GetLastError();
                result = error == ERROR_NO_MORE_FILES ? 1 : scan_failure(failure, context, advance_error, error);
                break;
            }
        }
        FindClose(found);
    }
    free(wide);
    return result;
}

int mm_native_visit_regular_files_utf8(const char *directory, int (*visit)(void *, const char *), void *context)
{
    return visit_directory(directory, 0, 0, visit, NULL, NULL, context) == 1;
}

int mm_native_visit_nonempty_files_utf8(const char *directory, int (*visit)(void *, const char *),
                                        MMNativeScanFailure failure, void *context)
{
    return visit_directory(directory, 0, 1, visit, NULL, failure, context);
}

int mm_native_visit_entries_utf8(const char *directory, int (*visit)(void *, const char *),
                                MMNativeScanFailure failure, void *context)
{
    return visit_directory(directory, 1, 0, visit, NULL, failure, context);
}

int mm_native_visit_directory_utf8(const char *directory, int (*visit)(void *, const MMNativeDirectoryEntry *),
                                  MMNativeScanFailure failure, void *context)
{
    return visit_directory(directory, 1, 0, NULL, visit, failure, context);
}

static DWORD scan_for_entry(const WCHAR *path, int *empty)
{
    WCHAR *pattern;
    size_t length = wcslen(path);
    WIN32_FIND_DATAW data;
    HANDLE found;
    DWORD error;
    if (length >= 32768)
        return ERROR_FILENAME_EXCED_RANGE;
    pattern = malloc((length + 3) * sizeof(*pattern));
    if (!pattern)
        return ERROR_NOT_ENOUGH_MEMORY;
    memcpy(pattern, path, length * sizeof(*pattern));
    if (!wide_separator(path[length - 1]) && !(length == 2 && drive_prefix(path, length)))
        pattern[length++] = L'\\';
    pattern[length++] = L'*';
    pattern[length] = 0;
    found = FindFirstFileW(pattern, &data);
    error = found == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
    free(pattern);
    if (found != INVALID_HANDLE_VALUE)
    {
        while (!wcscmp(data.cFileName, L".") || !wcscmp(data.cFileName, L".."))
            if (!FindNextFileW(found, &data))
            {
                error = GetLastError();
                break;
            }
        FindClose(found);
    }
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_NO_MORE_FILES)
    {
        *empty = 1;
        return ERROR_SUCCESS;
    }
    return error;
}

int mm_native_directory_is_empty_utf8(const char *path, int *error, int *scanning)
{
    int status, empty = 0;
    WCHAR *wide = wide_path(path, &status);
    DWORD code = wide ? ERROR_SUCCESS : wide_path_error(status);
    *scanning = 0;
    if (wide)
    {
        DWORD attributes;
        code = target_attributes(wide, &attributes);
        if (code == ERROR_SUCCESS && (attributes & FILE_ATTRIBUTE_DIRECTORY))
        {
            *scanning = 1;
            code = scan_for_entry(wide, &empty);
        }
    }
    if (!*scanning && missing_path_error(code))
        code = ERROR_SUCCESS;
    free(wide);
    *error = (int)code;
    return code == ERROR_SUCCESS ? empty : -1;
}
