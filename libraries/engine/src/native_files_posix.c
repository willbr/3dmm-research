/* Native file services converted from Kauai platform_files_posix.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#if !defined(__APPLE__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64
#endif
#include "mm/native_files.h"
#include "mm/native_path.h"
#include "mm/native_stdio.h"
#include "native_input_platform.h"
#include "native_stage_platform.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#ifdef UNICODE
#error POSIX native paths require byte strings
#endif

typedef struct NativeDirectory { DIR *stream; char *path; } NativeDirectory;
FILE *mm_native_stdio_open_input_utf8(const char *path)
{
    return fopen(path, "rb");
}

FILE *mm_native_stdio_open_text_utf8(const char *path)
{
    return fopen(path, "r");
}

FILE *mm_native_stdio_open_output_utf8(const char *path)
{
    return fopen(path, "wb");
}

static int descriptor(void *handle) { return (int)((ptrdiff_t)handle - 1); }
static void *file_handle(int fd) { return (void *)((ptrdiff_t)fd + 1); }
static int lock_for_mutation(const char *path)
{
    int fd, result, flags = O_RDONLY;
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
    do { fd = open(path, flags); } while (fd < 0 && errno == EINTR);
    if (fd < 0) return -1;
    do { result = flock(fd, LOCK_EX | LOCK_NB); } while (result < 0 && errno == EINTR);
    if (result < 0) { close(fd); return -1; }
    return fd;
}
static size_t copy_path(const char *path, char *output, size_t capacity)
{
    size_t length = strlen(path);
    if (!length || length >= capacity) return 0;
    memcpy(output, path, length + 1);
    return length;
}
static char *join(const char *a, size_t na, const char *b, size_t nb)
{
    char *result;
    if (nb == (size_t)-1 || na > (size_t)-1 - nb - 1) return NULL;
    result = (char *)malloc(na + nb + 1);
    if (result) { memcpy(result, a, na); memcpy(result + na, b, nb); result[na + nb] = 0; }
    return result;
}
static char *absolute_path(const char *path, int *error)
{
    char *cwd, *grown, *prefix, *result;
    size_t capacity = 256, length;
    if (!path || !*path)
    {
        *error = EINVAL;
        return NULL;
    }
    if (*path == '/')
        return join(path, strlen(path), "", 0);
    cwd = malloc(capacity);
    if (!cwd)
        return NULL;
    while (!getcwd(cwd, capacity))
    {
        if (errno != ERANGE || capacity > (size_t)-1 / 2)
        {
            *error = errno;
            free(cwd);
            return NULL;
        }
        capacity *= 2;
        grown = realloc(cwd, capacity);
        if (!grown)
        {
            free(cwd);
            return NULL;
        }
        cwd = grown;
    }
    length = strlen(cwd);
    if (cwd[length - 1] != '/')
    {
        prefix = join(cwd, length, "/", 1);
        free(cwd);
        cwd = prefix;
        if (!cwd)
            return NULL;
        ++length;
    }
    result = join(cwd, length, path, strlen(path));
    free(cwd);
    return result;
}

char *mm_native_absolute_path_utf8_result(const char *path, int *error)
{
    int code = ENOMEM;
    char *result = absolute_path(path, &code);
    if (error)
        *error = result ? 0 : code;
    return result;
}

char *mm_native_absolute_path_utf8(const char *path)
{
    return mm_native_absolute_path_utf8_result(path, NULL);
}

char *mm_native_path_to_utf8(const void *path, unsigned unit, int *error)
{
    char *result = NULL;
    int code = EINVAL;
    if (path && unit == 1)
    {
        result = join(path, strlen(path), "", 0);
        code = result ? 0 : ENOMEM;
    }
    if (error)
        *error = code;
    return result;
}

char *mm_native_legacy_path_utf8(const char *path, int *error)
{
    return mm_native_path_to_utf8(path, 1, error);
}

char *mm_native_temp_directory_utf8(void)
{
    static const char *const variables[] = {"TMPDIR", "TMP", "TEMP", "TEMPDIR"};
    const char *configured = NULL;
    struct stat info;
    char *path;
    size_t i;
    for (i = 0; i < sizeof(variables) / sizeof(variables[0]); ++i)
    {
        configured = getenv(variables[i]);
        if (configured && *configured)
            break;
    }
    path = mm_native_absolute_path_utf8(configured && *configured ? configured : "/tmp");
    if (path && stat(path, &info) == 0 && S_ISDIR(info.st_mode))
        return path;
    free(path);
    return NULL;
}

char *mm_native_normalized_path_utf8_result(const char *path, int *error)
{
    char *input = mm_native_absolute_path_utf8_result(path, error);
    char *result;
    size_t length, start, end, used, count;
    if (!input) return NULL;
    length = strlen(input);
    result = (char *)malloc(length + 1);
    if (!result)
    {
        free(input);
        if (error)
            *error = ENOMEM;
        return NULL;
    }
    /* Lexical normalization: do not follow symlinks or require existence. */
    used = 1; result[0] = '/'; start = 1;
    while (start <= length)
    {
        end = start;
        while (end < length && input[end] != '/') ++end;
        count = end - start;
        if (count == 2 && input[start] == '.' && input[start + 1] == '.')
        {
            while (used > 1 && result[used - 1] != '/') --used;
            if (used > 1) --used;
        }
        else if (count && !(count == 1 && input[start] == '.'))
        {
            if (used > 1) result[used++] = '/';
            memcpy(result + used, input + start, count); used += count;
        }
        start = end + 1;
    }
    if (input[length - 1] == '/' && result[used - 1] != '/') result[used++] = '/';
    result[used] = 0;
    free(input);
    return result;
}

char *mm_native_normalized_path_utf8(const char *path)
{
    return mm_native_normalized_path_utf8_result(path, NULL);
}

char *mm_native_canonical_path_utf8(const char *path, int *error)
{
    char *resolved;
    do { resolved = realpath(path, NULL); } while (!resolved && errno == EINTR);
    if (error)
        *error = resolved ? 0 : errno;
    return resolved;
}

char *mm_native_canonical_stage_parent_utf8(const char *path, int *error)
{
    return mm_native_canonical_path_utf8(path, error);
}

static int stat_path(const char *path, struct stat *info)
{
    int status;
    do { status = stat(path, info); } while (status < 0 && errno == EINTR);
    return status == 0 ? 0 : errno;
}

enum { PATH_EXISTS, PATH_REGULAR, PATH_DIRECTORY };

static int path_status_utf8(const char *path, int kind, int *error)
{
    struct stat info;
    const int code = stat_path(path, &info);
    if (code == ENOENT || code == ENOTDIR)
    {
        if (error)
            *error = 0;
        return 0;
    }
    if (error)
        *error = code;
    if (code)
        return -1;
    return kind == PATH_EXISTS || (kind == PATH_DIRECTORY ? S_ISDIR(info.st_mode) : S_ISREG(info.st_mode));
}

int mm_native_path_exists_utf8(const char *path, int *error)
{
    return path_status_utf8(path, PATH_EXISTS, error);
}

int mm_native_path_is_regular_utf8(const char *path, int *error)
{
    return path_status_utf8(path, PATH_REGULAR, error);
}

int mm_native_path_is_directory_utf8(const char *path, int *error)
{
    return path_status_utf8(path, PATH_DIRECTORY, error);
}

int mm_native_path_symlink_status_utf8(const char *path, int *error)
{
    struct stat info;
    int result, code;
    do { result = lstat(path, &info); } while (result < 0 && errno == EINTR);
    code = result < 0 ? errno : 0;
    if (code == ENOENT || code == ENOTDIR)
        code = 0;
    if (error)
        *error = code;
    return code ? -1 : result == 0 && S_ISLNK(info.st_mode);
}

int mm_native_path_is_symlink_utf8(const char *path)
{
    return mm_native_path_symlink_status_utf8(path, NULL) == 1;
}

int mm_native_directory_is_empty_utf8(const char *path, int *error, int *scanning)
{
    struct stat info;
    DIR *directory;
    const struct dirent *entry;
    int empty;
    *scanning = 0;
    *error = stat_path(path, &info);
    if (*error == ENOENT || *error == ENOTDIR)
    {
        *error = 0;
        return 0;
    }
    if (*error)
        return -1;
    if (!S_ISDIR(info.st_mode))
        return 0;
    *scanning = 1;
    directory = opendir(path);
    if (!directory)
    {
        *error = errno;
        return -1;
    }
    do
    {
        errno = 0;
        entry = readdir(directory);
    } while (entry && (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")));
    empty = entry == NULL;
    *error = empty ? errno : 0;
    closedir(directory);
    return *error ? -1 : empty;
}

int mm_native_path_file_size_utf8(const char *path, MMWide *size)
{
    struct stat info;
    const int code = stat_path(path, &info);
    if (code)
        return code;
    if (S_ISDIR(info.st_mode))
        return EISDIR;
    if (!S_ISREG(info.st_mode))
        return ENOTSUP;
    if (info.st_size < 0)
        return EOVERFLOW;
    size->high = (MMI32)(info.st_size / 65536 / 65536);
    size->low = (MMU32)info.st_size;
    return 0;
}

int mm_native_path_size_utf8(const char *path, MMWide *size)
{
    return path && *path && mm_native_path_file_size_utf8(path, size) == 0;
}

static struct timespec stat_modified(const struct stat *info)
{
#ifdef __APPLE__
    return info->st_mtimespec;
#else
    return info->st_mtim;
#endif
}

static void file_time(const struct stat *info, MMNativeFileTime *modified)
{
    const struct timespec stamp = stat_modified(info);
    modified->count.low = (MMU32)stamp.tv_sec;
    modified->count.high = (MMI32)((stamp.tv_sec >> 16) >> 16);
    modified->nanoseconds = (MMU32)stamp.tv_nsec;
}

int mm_native_path_modified_utf8(const char *path, MMNativeFileTime *modified)
{
    struct stat info;
    const int code = stat_path(path, &info);
    if (code)
        return code;
    file_time(&info, modified);
    return 0;
}
void mm_native_open_options_init(MMNativeOpenOptions *o)
{ o->write = o->deny_read = 0; o->deny_write = 1; o->creation = MM_NATIVE_OPEN_EXISTING; }
void *mm_native_file_open(const char *path, const MMNativeOpenOptions *o)
{
    int fd, result, flags = o->write ? O_RDWR : O_RDONLY;
    if (o->creation != MM_NATIVE_OPEN_EXISTING) flags |= O_CREAT;
    if (o->creation == MM_NATIVE_CREATE_EXCLUSIVE) flags |= O_EXCL;
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
    do { fd = open(path, flags, 0666); } while (fd < 0 && errno == EINTR);
    if (fd < 0) return NULL;
    /* Acquire the cooperative lock before truncating an existing file. */
    do { result = flock(fd, (o->write || o->deny_read ? LOCK_EX : LOCK_SH) | LOCK_NB); }
    while (result < 0 && errno == EINTR);
    if (result < 0 || (o->creation == MM_NATIVE_CREATE_ALWAYS && ftruncate(fd, 0) != 0))
    {
        int error = errno;
        if (o->creation == MM_NATIVE_CREATE_EXCLUSIVE)
            unlink(path);
        close(fd);
        errno = error;
        return NULL;
    }
    return file_handle(fd);
}

void *mm_native_file_open_append(const char *path)
{
    int fd, flags = O_WRONLY | O_APPEND | O_CREAT;
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
    do { fd = open(path, flags, 0666); } while (fd < 0 && errno == EINTR);
    return fd < 0 ? NULL : file_handle(fd);
}

void *mm_native_file_open_append_utf8(const char *path)
{
    return mm_native_file_open_append(path);
}

void *mm_native_file_open_utf8_result(const char *path, const MMNativeOpenOptions *o, int *result)
{
    void *file = NULL;
    int status = MM_NATIVE_FILE_OPEN_INVALID_PATH;
    if (path && *path)
    {
        file = mm_native_file_open(path, o);
        if (file)
            status = MM_NATIVE_FILE_OPEN_OK;
        else if (errno == ENOMEM)
            status = MM_NATIVE_FILE_OPEN_MEMORY;
        else if (errno != ENAMETOOLONG)
            status = MM_NATIVE_FILE_OPEN_FAILED;
    }
    if (result)
        *result = status;
    return file;
}

void *mm_native_file_open_utf8(const char *path, const MMNativeOpenOptions *o)
{
    return mm_native_file_open_utf8_result(path, o, NULL);
}

static int identity_stat(const char *path, struct stat *info)
{
    int result;
    do { result = stat(path, info); } while (result < 0 && errno == EINTR);
    return result == 0 ? MM_NATIVE_FOUND :
           errno == ENOENT || errno == ENOTDIR ? MM_NATIVE_MISSING : MM_NATIVE_ERROR;
}

static int identical_file(const struct stat *a, const struct stat *b)
{
    return a->st_dev == b->st_dev && a->st_ino == b->st_ino;
}

static int parent_identity(const char *path, const char *leaf, struct stat *info)
{
    char *parent;
    int status;
    if (path == leaf)
        return identity_stat(".", info);
    parent = strdup(path);
    if (!parent)
        return MM_NATIVE_ERROR;
    parent[leaf - path] = 0;
    status = identity_stat(parent, info);
    free(parent);
    return status;
}

static MMNativeFileMatch match_missing_names(const char *source, const char *destination)
{
    const char *a = strrchr(source, '/'), *b = strrchr(destination, '/');
    struct stat parent_a, parent_b;
    int status_a, status_b;
    a = a ? a + 1 : source;
    b = b ? b + 1 : destination;
    if (strcmp(a, b))
        return MM_NATIVE_FILE_DISTINCT;
    status_a = parent_identity(source, a, &parent_a);
    status_b = parent_identity(destination, b, &parent_b);
    if (status_a == MM_NATIVE_ERROR || status_b == MM_NATIVE_ERROR)
        return MM_NATIVE_FILE_MATCH_ERROR;
    return status_a == MM_NATIVE_FOUND && status_b == MM_NATIVE_FOUND && identical_file(&parent_a, &parent_b)
        ? MM_NATIVE_FILE_SAME : MM_NATIVE_FILE_DISTINCT;
}

MMNativeFileMatch mm_native_file_match_utf8(void *source_file, const char *source, const char *destination)
{
    struct stat input, target;
    int status;
    if (!source || !*source || !destination || !*destination)
        return MM_NATIVE_FILE_MATCH_ERROR;
    if (!strcmp(source, destination))
        return MM_NATIVE_FILE_SAME;
    status = identity_stat(destination, &target);
    if (status == MM_NATIVE_MISSING)
        return match_missing_names(source, destination);
    if (status == MM_NATIVE_ERROR)
        return MM_NATIVE_FILE_MATCH_ERROR;
    if (source_file)
    {
        do { status = fstat(descriptor(source_file), &input); } while (status < 0 && errno == EINTR);
        if (status < 0)
            return MM_NATIVE_FILE_MATCH_ERROR;
        if (identical_file(&input, &target))
            return MM_NATIVE_FILE_SAME;
    }
    status = identity_stat(source, &input);
    if (status == MM_NATIVE_ERROR)
        return MM_NATIVE_FILE_MATCH_ERROR;
    return status == MM_NATIVE_FOUND && identical_file(&input, &target) ? MM_NATIVE_FILE_SAME : MM_NATIVE_FILE_DISTINCT;
}

static MMNativeInputStatus open_input(MMNativeInput *input, const char *path, int nofollow, char *stamp)
{
    struct stat status;
    int fd, flags = O_RDONLY | O_NONBLOCK | (nofollow ? O_NOFOLLOW : 0);
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
    if (!path || !*path)
        return MM_NATIVE_INPUT_ERROR;
    do { fd = open(path, flags); } while (fd < 0 && errno == EINTR);
    if (fd < 0)
        return errno == ENOENT || errno == ENOTDIR ? MM_NATIVE_INPUT_MISSING : MM_NATIVE_INPUT_ERROR;
    if (fstat(fd, &status) || !S_ISREG(status.st_mode) || status.st_size < 0)
    {
        close(fd);
        return MM_NATIVE_INPUT_ERROR;
    }
    input->file = file_handle(fd);
    input->length.low = (MMU32)status.st_size;
    input->length.high = (MMI32)((status.st_size >> 16) >> 16);
    if (stamp)
    {
        const struct timespec modified = stat_modified(&status);
        /* Keep a stable OS stamp across C++ filesystem clock epochs. */
        sprintf(stamp, "P%08lx%08lx.%09lu", (unsigned long)(MMU32)((modified.tv_sec >> 16) >> 16),
                (unsigned long)(MMU32)modified.tv_sec, (unsigned long)modified.tv_nsec);
    }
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
    struct stat status;
    if (!lstat(path, &status))
        return S_ISDIR(status.st_mode) ? MM_NATIVE_INPUT_FOUND : MM_NATIVE_INPUT_ERROR;
    return errno == ENOENT ? MM_NATIVE_INPUT_MISSING : MM_NATIVE_INPUT_ERROR;
}

MMU32 mm_native_input_read_block(void *file, MMWide position, void *bytes, MMU32 count)
{
    off_t offset = (off_t)position.high * 65536 * 65536 + position.low;
    unsigned char *output = bytes;
    MMU32 transferred = 0;
    ssize_t read_count;
    while (transferred < count)
    {
        read_count = pread(descriptor(file), output + transferred, count - transferred, offset + transferred);
        if (read_count < 0 && errno == EINTR)
            continue;
        if (read_count <= 0)
            break;
        transferred += (MMU32)read_count;
    }
    return transferred;
}

void *mm_native_file_temporary(void)
{
    const char suffix[] = "/3mm-XXXXXX";
    const char *configured = getenv("TMPDIR");
    char *directory = mm_native_normalized_path_utf8(configured && *configured ? configured : "/tmp");
    char *path;
    size_t length, skip;
    int fd, removed;
    if (!directory)
        return NULL;
    length = strlen(directory);
    skip = directory[length - 1] == '/';
    path = join(directory, length, suffix + skip, sizeof(suffix) - 1 - skip);
    free(directory);
    if (!path)
        return NULL;
    fd = mkstemp(path);
    if (fd >= 0)
    {
        do { removed = unlink(path); } while (removed < 0 && errno == EINTR);
        if (removed != 0 || fcntl(fd, F_SETFD, FD_CLOEXEC) < 0)
        {
            close(fd);
            fd = -1;
        }
    }
    free(path);
    return fd < 0 ? NULL : file_handle(fd);
}
int mm_native_file_close_checked(void *h) { return !h || close(descriptor(h)) == 0; }
void mm_native_file_close(void *h) { (void)mm_native_file_close_checked(h); }
int mm_native_file_flush(void *h)
{ int result; do { result = fsync(descriptor(h)); } while (result < 0 && errno == EINTR); return result == 0; }
int mm_native_file_seek(void *h, MMU32 n)
{ return n <= 2147483647UL && lseek(descriptor(h), (off_t)n, SEEK_SET) == (off_t)n; }
int mm_native_file_resize(void *h, MMU32 n)
{ return n <= 2147483647UL && ftruncate(descriptor(h), n) == 0; }
int mm_native_file_size(void *h, MMU32 *n)
{
    struct stat status;
    if (fstat(descriptor(h), &status) || status.st_size < 0 || status.st_size > 2147483647L) return 0;
    *n = (MMU32)status.st_size; return 1;
}
int mm_native_file_read(void *h, void *data, MMU32 bytes)
{
    unsigned char *output = (unsigned char *)data;
    ssize_t count;
    while (bytes)
    {
        count = read(descriptor(h), output, bytes);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return 0;
        output += count; bytes -= (MMU32)count;
    }
    return 1;
}
int mm_native_file_write(void *h, const void *data, MMU32 bytes)
{
    const unsigned char *input = (const unsigned char *)data;
    ssize_t count;
    while (bytes)
    {
        count = write(descriptor(h), input, bytes);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return 0;
        input += count; bytes -= (MMU32)count;
    }
    return 1;
}
int mm_native_path_info(const char *path, MMNativePathInfo *info)
{
    struct stat status, target;
    const char *leaf;
    if (lstat(path, &status) != 0) return errno == ENOENT || errno == ENOTDIR ? MM_NATIVE_MISSING : MM_NATIVE_ERROR;
    memset(info, 0, sizeof(*info)); info->link = !!S_ISLNK(status.st_mode);
    if (info->link)
    {
        if (stat(path, &target) == 0) status = target;
        else if (errno != ENOENT && errno != ENOTDIR) return MM_NATIVE_ERROR;
    }
    info->directory = !!S_ISDIR(status.st_mode);
    info->read_only = (status.st_mode & (S_IWUSR | S_IWGRP | S_IWOTH)) == 0;
    leaf = strrchr(path, '/'); leaf = leaf ? leaf + 1 : path;
    info->hidden = leaf[0] == '.' && strcmp(leaf, ".") && strcmp(leaf, "..");
    return MM_NATIVE_FOUND;
}
int mm_native_path_delete(const char *path)
{
    MMNativePathInfo info;
    int guard, result;
    if (mm_native_path_info(path, &info) != MM_NATIVE_FOUND || info.directory) return 0;
    if (info.link) return unlink(path) == 0;
    if (info.read_only) return 0;
    guard = lock_for_mutation(path);
    if (guard < 0) return 0;
    result = unlink(path) == 0; close(guard); return result;
}
int mm_native_path_rename(const char *source, const char *destination)
{
    MMNativePathInfo info;
    int guard, result;
    if (mm_native_path_info(source, &info) != MM_NATIVE_FOUND || info.directory || (!info.link && info.read_only)) return 0;
    guard = info.link ? -1 : lock_for_mutation(source);
    if (!info.link && guard < 0) return 0;
    result = linkat(AT_FDCWD, source, AT_FDCWD, destination, 0) == 0;
    if (result && unlink(source) != 0) { unlink(destination); result = 0; }
    if (guard >= 0) close(guard);
    return result;
}
int mm_native_path_delete_utf8(const char *path) { return mm_native_path_delete(path); }
int mm_native_path_rename_utf8(const char *source, const char *destination)
{
    return mm_native_path_rename(source, destination);
}
int mm_native_path_replace_utf8(const char *source, const char *destination)
{
    return rename(source, destination) == 0;
}

int mm_native_copy_file_utf8(const char *source, const char *destination, int *cleanup)
{
    struct stat info;
    unsigned char buffer[65536];
    ssize_t count;
    int from, to, error = 0;
    *cleanup = 0;
    do { from = open(source, O_RDONLY | O_NONBLOCK | O_NOFOLLOW); } while (from < 0 && errno == EINTR);
    if (from < 0)
        return errno;
    if (fstat(from, &info) != 0)
        error = errno;
    else if (!S_ISREG(info.st_mode))
        error = EINVAL;
    if (!error)
    {
        do { to = open(destination, O_WRONLY | O_CREAT | O_EXCL, 0600); } while (to < 0 && errno == EINTR);
        if (to < 0)
            error = errno;
        else
        {
            *cleanup = 1;
            for (;;)
            {
                do { count = read(from, buffer, sizeof(buffer)); } while (count < 0 && errno == EINTR);
                if (count <= 0)
                {
                    if (count < 0)
                        error = errno;
                    break;
                }
                if (!mm_native_file_write(file_handle(to), buffer, (MMU32)count))
                {
                    error = errno ? errno : EIO;
                    break;
                }
            }
            if (!error && fchmod(to, info.st_mode & 07777) != 0)
                error = errno;
            if (close(to) != 0 && !error)
                error = errno;
        }
    }
    close(from);
    return error;
}

int mm_native_directory_create_utf8(const char *path, int private_directory, int *error)
{
    const int code = mkdir(path, private_directory ? 0700 : 0777) == 0 ? 0 : errno;
    if (error)
        *error = code;
    if (!code)
        return MM_NATIVE_DIRECTORY_CREATED;
    return code == EEXIST ? MM_NATIVE_DIRECTORY_EXISTS : MM_NATIVE_DIRECTORY_ERROR;
}
int mm_native_directory_create_exclusive_utf8(const char *path)
{
    return mm_native_directory_create_utf8(path, 1, NULL);
}

int mm_native_directory_reserve_utf8(const char *path, int *error)
{
    int result = mm_native_directory_create_utf8(path, 0, error);
    if (result == MM_NATIVE_DIRECTORY_EXISTS)
    {
        struct stat info;
        if (stat_path(path, &info) || !S_ISDIR(info.st_mode))
            result = MM_NATIVE_DIRECTORY_ERROR;
        else if (error)
            *error = 0;
    }
    return result;
}

static int ensure_directories(char *path, int *error)
{
    size_t length = strlen(path), end;
    struct stat info;
    while (length > 1 && path[length - 1] == '/')
        --length;
    end = length;
    for (;;)
    {
        const char saved = path[end];
        path[end] = 0;
        *error = stat_path(path, &info);
        path[end] = saved;
        if (!*error)
        {
            if (S_ISDIR(info.st_mode))
                break;
            *error = end == length ? EEXIST : ENOTDIR;
            return end == length ? 0 : -1;
        }
        if (*error != ENOENT && *error != ENOTDIR)
            return -1;
        while (end && path[end - 1] != '/')
            --end;
        while (end && path[end - 1] == '/')
            --end;
        if (!end)
            break;
    }
    while (end < length)
    {
        char saved;
        int result;
        while (path[end] == '/')
            ++end;
        while (end < length && path[end] != '/')
            ++end;
        saved = path[end];
        path[end] = 0;
        result = mm_native_directory_reserve_utf8(path, error);
        path[end] = saved;
        if (result == MM_NATIVE_DIRECTORY_ERROR)
            return -1;
    }
    return 1;
}

int mm_native_directory_ensure_utf8(const char *path, int *error)
{
    int code = EINVAL, result = -1;
    if (path && *path)
    {
        char *copy = join(path, strlen(path), "", 0);
        code = ENOMEM;
        if (copy)
        {
            result = ensure_directories(copy, &code);
            free(copy);
        }
    }
    if (error)
        *error = code;
    return result;
}
int mm_native_directory_rename_utf8(const char *source, const char *destination, int *error)
{
    const int code = mm_native_file_rename_utf8(source, destination);
    if (error)
        *error = code;
    return !code;
}

int mm_native_file_rename_utf8(const char *source, const char *destination)
{
    return rename(source, destination) == 0 ? 0 : errno;
}
int mm_native_directory_remove_utf8(const char *path)
{
    return rmdir(path) == 0;
}

int mm_native_directory_publish_utf8_result(const char *source, const char *destination)
{
    struct stat info;
#if defined(SYS_renameat2) && defined(RENAME_NOREPLACE)
    if (syscall(SYS_renameat2, AT_FDCWD, source, AT_FDCWD, destination, RENAME_NOREPLACE) == 0)
        return 0;
    if (errno != ENOSYS && errno != EINVAL && errno != EOPNOTSUPP)
        return errno;
#elif defined(__APPLE__) && defined(RENAME_EXCL)
    return renamex_np(source, destination, RENAME_EXCL) == 0 ? 0 : errno;
#endif
    /* Portable rename cannot replace a nonempty installation. Check for an
     * occupied leaf first on platforms without an exclusive rename. */
    if (lstat(destination, &info) == 0)
        return EEXIST;
    return errno == ENOENT ? mm_native_file_rename_utf8(source, destination) : errno;
}

int mm_native_directory_publish_utf8(const char *source, const char *destination)
{
    return mm_native_directory_publish_utf8_result(source, destination) == 0;
}
int mm_native_make_directory(const char *p) { return mkdir(p, 0777) == 0; }
int mm_native_delete_directory(const char *p) { return rmdir(p) == 0; }
int mm_native_paths_equal(const char *a, const char *b) { return strcmp(a, b) == 0; }
int mm_native_is_separator(char c) { return c == '/'; }
char mm_native_separator(void) { return '/'; }
int mm_native_make_directories(const char *path)
{
    char *part, saved;
    size_t end, length;
    struct stat info;
    int ok = 1;
    if (!path || path[0] != '/') return 0;
    length = strlen(path); part = join(path, length, "", 0);
    if (!part) return 0;
    for (end = 1; end <= length; ++end)
    {
        if (end < length && part[end] != '/') continue;
        saved = part[end]; part[end] = 0;
        if ((mkdir(part, 0700) != 0 && errno != EEXIST) || stat(part, &info) != 0 || !S_ISDIR(info.st_mode))
        { ok = 0; break; }
        part[end] = saved;
    }
    free(part); return ok;
}
int mm_native_change_directory(const char *path, MMU32 *error)
{
    int valid = path && *path;
    int result = valid && chdir(path) == 0;
    if (error) *error = result ? 0 : valid ? (MMU32)errno : (MMU32)EINVAL;
    return result;
}
size_t mm_native_current_directory(char *output, size_t capacity)
{
    if (!output || !capacity) return 0;
    output[0] = 0;
    if (!getcwd(output, capacity)) { output[0] = 0; return 0; }
    return strlen(output);
}
size_t mm_native_executable_path(char *output, size_t capacity)
{
#ifdef __APPLE__
    uint32_t length;
    size_t result;
#elif defined(__linux__)
    ssize_t length;
#endif
    if (!output || !capacity) return 0;
    output[0] = 0;
#ifdef __APPLE__
    if (capacity > 0xffffffffUL) return 0;
    length = (uint32_t)capacity;
    if (_NSGetExecutablePath(output, &length) != 0) { output[0] = 0; return 0; }
    result = mm_native_full_path(output, output, capacity, NULL);
    if (!result) output[0] = 0;
    return result;
#elif defined(__linux__)
    length = readlink("/proc/self/exe", output, capacity);
    if (length < 0 || (size_t)length >= capacity) { output[0] = 0; return 0; }
    output[length] = 0; return (size_t)length;
#else
    return 0;
#endif
}
size_t mm_native_lookup_leaf(const char *path, char *output, size_t capacity)
{
    struct stat info;
    const char *separator, *leaf;
    if (!output || !capacity) return 0;
    output[0] = 0;
    if (!path || !*path || lstat(path, &info) != 0) return 0;
    separator = strrchr(path, '/'); leaf = separator ? separator + 1 : path;
    return copy_path(leaf, output, capacity);
}
size_t mm_native_full_path(const char *input, char *output, size_t capacity, char **leaf)
{
    char *path = mm_native_normalized_path_utf8(input);
    size_t length;
    if (!path) return 0;
    length = copy_path(path, output, capacity);
    if (length && leaf) *leaf = path[length - 1] == '/' ? NULL : output + (strrchr(path, '/') - path) + 1;
    free(path); return length;
}
size_t mm_native_find_path(const char *input, const char *search, char *output, size_t capacity)
{
    MMNativePathInfo info;
    const char *end;
    char *directory, *candidate;
    size_t length, result;
    if (strchr(input, '/'))
        return mm_native_path_info(input, &info) == MM_NATIVE_FOUND && !info.directory ? mm_native_full_path(input, output, capacity, NULL) : 0;
    if (!search) search = getenv("PATH");
    if (!search) search = "";
    do
    {
        end = strchr(search, ':'); length = end ? (size_t)(end - search) : strlen(search);
        directory = length ? join(search, length, "/", 1) : join("./", 2, "", 0);
        if (!directory) return 0;
        candidate = join(directory, strlen(directory), input, strlen(input)); free(directory);
        if (!candidate) return 0;
        if (mm_native_path_info(candidate, &info) == MM_NATIVE_FOUND && !info.directory)
        { result = mm_native_full_path(candidate, output, capacity, NULL); free(candidate); return result; }
        free(candidate);
        if (!end) break;
        search = end + 1;
    } while (1);
    return 0;
}
size_t mm_native_temp_path(char *output, size_t capacity)
{
    const char *configured = getenv("TMPDIR");
    char *path = mm_native_normalized_path_utf8(configured && *configured ? configured : "/tmp");
    char *extended;
    size_t length, result;
    if (!path) return 0;
    length = strlen(path);
    if (path[length - 1] != '/')
    {
        extended = join(path, length, "/", 1); free(path); path = extended;
        if (!path) return 0;
    }
    result = copy_path(path, output, capacity); free(path); return result;
}
MMU32 mm_native_root_mask(void) { return 1; }
MMU32 mm_native_suppress_media_errors(void) { return 0; }
void mm_native_restore_media_errors(MMU32 token) { (void)token; }
int mm_native_root_path(unsigned index, char *output, size_t capacity)
{ return index == 0 && copy_path("/", output, capacity) != 0; }
MMU32 mm_native_volume_kinds(const char *path) { (void)path; return 0; }
int mm_native_directory_first(const char *pattern, void **handle, char *name, MMNativePathInfo *info)
{
    NativeDirectory *directory;
    size_t length;
    *handle = NULL;
    length = strlen(pattern);
    if (!length || pattern[length - 1] != '*') return MM_NATIVE_ITERATION_ERROR;
    directory = (NativeDirectory *)malloc(sizeof(*directory));
    if (!directory) return MM_NATIVE_ITERATION_ERROR;
    directory->path = join(pattern, length - 1, "", 0);
    if (!directory->path) { free(directory); return MM_NATIVE_ITERATION_ERROR; }
    directory->stream = opendir(directory->path);
    if (!directory->stream) { free(directory->path); free(directory); return MM_NATIVE_ITERATION_ERROR; }
    *handle = directory; return mm_native_directory_next(directory, name, info);
}
int mm_native_directory_next(void *handle, char *name, MMNativePathInfo *info)
{
    NativeDirectory *directory = (NativeDirectory *)handle;
    struct dirent *item;
    char *path;
    int result;
    if (!directory) return MM_NATIVE_ITERATION_ERROR;
    errno = 0; item = readdir(directory->stream);
    if (!item) return errno ? MM_NATIVE_ITERATION_ERROR : MM_NATIVE_END;
    if (!copy_path(item->d_name, name, 1024)) return MM_NATIVE_ITERATION_ERROR;
    path = join(directory->path, strlen(directory->path), item->d_name, strlen(item->d_name));
    if (!path) return MM_NATIVE_ITERATION_ERROR;
    result = mm_native_path_info(path, info); free(path);
    return result == MM_NATIVE_FOUND ? MM_NATIVE_ENTRY : MM_NATIVE_ITERATION_ERROR;
}
void mm_native_directory_close(void *handle)
{
    NativeDirectory *directory = (NativeDirectory *)handle;
    if (directory) { closedir(directory->stream); free(directory->path); free(directory); }
}

static int open_directory_nofollow(int parent, const char *path)
{
    int fd, flags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW;
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
    do { fd = openat(parent, path, flags); } while (fd < 0 && errno == EINTR);
    return fd;
}

static DIR *own_directory(int fd)
{
    DIR *directory;
    if (fd < 0)
        return NULL;
    directory = fdopendir(fd);
    if (!directory)
    {
        const int error = errno;
        close(fd);
        errno = error;
    }
    return directory;
}

static DIR *open_scan_directory(const char *path, int nofollow)
{
    if (nofollow)
        return own_directory(open_directory_nofollow(AT_FDCWD, path));
    return opendir(path);
}

static int open_stage_parent(const char *parent)
{
    char *path = mm_native_normalized_path_utf8(parent), *part, *end;
    int fd, next;
    if (!path)
    {
        errno = ENOMEM;
        return -1;
    }
    fd = open_directory_nofollow(AT_FDCWD, "/");
    for (part = path + 1; fd >= 0 && *part; part = end + 1)
    {
        end = strchr(part, '/');
        if (end)
            *end = '\0';
        next = open_directory_nofollow(fd, part);
        {
            const int error = errno;
            close(fd);
            errno = error;
        }
        fd = next;
        if (!end)
            break;
    }
    free(path);
    return fd;
}

static int same_directory(const struct stat *a, const struct stat *b)
{
    return S_ISDIR(b->st_mode) && a->st_dev == b->st_dev && a->st_ino == b->st_ino;
}

static int remove_stage_entry(int parent, const char *leaf, int root)
{
    struct stat original, current;
    struct dirent *item;
    DIR *directory;
    int fd, error;
    if (fstatat(parent, leaf, &original, AT_SYMLINK_NOFOLLOW))
        return errno == ENOENT ? 0 : errno;
    if (!S_ISDIR(original.st_mode))
    {
        if (root)
            return ENOTDIR;
        return unlinkat(parent, leaf, 0) == 0 || errno == ENOENT ? 0 : errno;
    }
    directory = own_directory(open_directory_nofollow(parent, leaf));
    if (!directory)
        return errno == ENOENT ? 0 : errno;
    fd = dirfd(directory);
    error = fstat(fd, &current) ? errno : same_directory(&original, &current) ? 0 : EACCES;
    while (!error)
    {
        errno = 0;
        item = readdir(directory);
        if (!item)
        {
            error = errno;
            break;
        }
        if (strcmp(item->d_name, ".") && strcmp(item->d_name, ".."))
            error = remove_stage_entry(fd, item->d_name, 0);
    }
    if (!error)
    {
        if (fstatat(parent, leaf, &current, AT_SYMLINK_NOFOLLOW))
            error = errno == ENOENT ? 0 : errno;
        else if (!same_directory(&original, &current))
            error = EACCES;
        else if (unlinkat(parent, leaf, AT_REMOVEDIR) && errno != ENOENT)
            error = errno;
    }
    closedir(directory);
    return error;
}

int mm_native_remove_stage_tree_utf8(const char *parent, const char *leaf)
{
    const int fd = open_stage_parent(parent);
    int error;
    if (fd < 0)
        return errno;
    error = remove_stage_entry(fd, leaf, 1);
    close(fd);
    return error;
}

int mm_native_remove_stage_entry_utf8(const char *parent, const char *stage, const char *entry)
{
    int fd, directory, error = 0;
    struct stat info;
    if (!*stage || strpbrk(stage, "/\\:") || !strcmp(stage, ".") || !strcmp(stage, "..") ||
        (entry && (!*entry || strpbrk(entry, "/\\:") || !strcmp(entry, ".") || !strcmp(entry, ".."))))
        return EINVAL;
    fd = open_stage_parent(parent);
    if (fd < 0)
        return errno == ENOENT ? 0 : errno;
    if (!entry)
    {
        if (unlinkat(fd, stage, AT_REMOVEDIR) && errno != ENOENT)
            error = errno;
    }
    else
    {
        directory = open_directory_nofollow(fd, stage);
        if (directory < 0)
            error = errno == ENOENT ? 0 : errno;
        else
        {
            if (fstatat(directory, entry, &info, AT_SYMLINK_NOFOLLOW))
                error = errno == ENOENT ? 0 : errno;
            else if (unlinkat(directory, entry, S_ISDIR(info.st_mode) ? AT_REMOVEDIR : 0) && errno != ENOENT)
                error = errno;
            close(directory);
        }
    }
    close(fd);
    return error;
}

int mm_native_remove_entry_utf8(const char *path, int *error)
{
    *error = 0;
    if (remove(path) == 0)
        return 1;
    if (errno == ENOENT || errno == ENOTDIR)
        return 0;
    *error = errno;
    return -1;
}

static int visit_directory(const char *path, int all_entries, int nonempty, int (*visit)(void *, const char *),
                           int (*visit_row)(void *, const MMNativeDirectoryEntry *), MMNativeScanFailure failure,
                           void *context)
{
    DIR *directory;
    struct dirent *item;
    struct stat status;
    int code, result = -1;
    MMNativeScanOperation operation = all_entries ? MM_NATIVE_SCAN_OPEN : MM_NATIVE_SCAN_NEXT;
    const char *leaf = NULL;
    if (nonempty)
    {
        if (lstat(path, &status))
        {
            code = errno;
            if (code == ENOENT || code == ENOTDIR)
                return 0;
            if (failure)
                failure(context, MM_NATIVE_SCAN_STATUS, NULL, code);
            return -1;
        }
        if (!S_ISDIR(status.st_mode))
            return 0;
    }
    directory = open_scan_directory(path, nonempty);
    if (!directory)
    {
        if (failure)
            failure(context, MM_NATIVE_SCAN_OPEN, NULL, errno);
        return -1;
    }
    code = 0;
    for (;;)
    {
        errno = 0;
        item = readdir(directory);
        if (!item)
        {
            code = errno;
            if (!code)
                result = 1;
            break;
        }
        if (all_entries)
        {
            if (strcmp(item->d_name, ".") && strcmp(item->d_name, ".."))
            {
                int more;
                operation = MM_NATIVE_SCAN_NEXT;
                if (visit_row)
                {
                    MMNativeDirectoryEntry row = {0};
                    row.name = item->d_name;
                    if (!fstatat(dirfd(directory), row.name, &status, 0))
                    {
                        row.metadata = 1;
                        row.directory = S_ISDIR(status.st_mode);
                        if (S_ISREG(status.st_mode) && status.st_size >= 0)
                        {
                            row.size.low = (MMU32)status.st_size;
                            row.size.high = (MMI32)(status.st_size / 65536 / 65536);
                        }
                        file_time(&status, &row.modified);
                    }
                    more = visit_row(context, &row);
                }
                else
                    more = visit(context, item->d_name);
                if (!more)
                {
                    result = 0;
                    break;
                }
            }
            continue;
        }
        if (fstatat(dirfd(directory), item->d_name, &status, AT_SYMLINK_NOFOLLOW))
        {
            if (errno == ENOENT)
                continue;
            code = errno;
            operation = MM_NATIVE_SCAN_ENTRY;
            leaf = item->d_name;
            break;
        }
        if (S_ISREG(status.st_mode) && (!nonempty || status.st_size > 0) && !visit(context, item->d_name))
            break;
    }
    if (failure && code)
        failure(context, operation, leaf, code);
    closedir(directory);
    return result;
}

int mm_native_visit_regular_files_utf8(const char *path, int (*visit)(void *, const char *), void *context)
{
    return visit_directory(path, 0, 0, visit, NULL, NULL, context) == 1;
}

int mm_native_visit_nonempty_files_utf8(const char *path, int (*visit)(void *, const char *),
                                        MMNativeScanFailure failure, void *context)
{
    return visit_directory(path, 0, 1, visit, NULL, failure, context);
}

int mm_native_visit_entries_utf8(const char *path, int (*visit)(void *, const char *),
                                MMNativeScanFailure failure, void *context)
{
    return visit_directory(path, 1, 0, visit, NULL, failure, context);
}

int mm_native_visit_directory_utf8(const char *path, int (*visit)(void *, const MMNativeDirectoryEntry *),
                                  MMNativeScanFailure failure, void *context)
{
    return visit_directory(path, 1, 0, NULL, visit, failure, context);
}
