/* Licensed under the MIT License. */
#include "mm/file_identity.h"
#include "mm/native_path.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>

MMFilePathResult mm_file_resolve_utf8(const char *path, int require_regular, char **resolved, int *error)
{
    char *canonical;
    if (require_regular)
    {
        const int regular = mm_native_path_is_regular_utf8(path, error);
        if (regular < 0)
            return MM_FILE_PATH_STATUS_ERROR;
        if (!regular)
            return MM_FILE_PATH_MISSING;
    }
#ifdef _WIN32
    /* Preserve the Windows filesystem adapter's empty canonical path. */
    if (!*path)
    {
        canonical = malloc(1);
        if (!canonical)
            return MM_FILE_PATH_MEMORY;
        if (error)
            *error = 0;
        *canonical = '\0';
    }
    else
        canonical = mm_native_canonical_path_utf8(path, error);
#else
    canonical = mm_native_canonical_path_utf8(*path ? path : ".", error);
#endif
    if (!canonical)
        return MM_FILE_PATH_CANONICAL_ERROR;
    *resolved = canonical;
    return MM_FILE_PATH_FOUND;
}

static char *write_decimal(char *output, MMWide magnitude)
{
    MMU32 words[4];
    char reverse[20];
    unsigned count = 0;
    words[0] = (MMU32)magnitude.high >> 16;
    words[1] = (MMU32)magnitude.high & 0xffffU;
    words[2] = magnitude.low >> 16;
    words[3] = magnitude.low & 0xffffU;
    do
    {
        unsigned i;
        MMU32 remainder = 0;
        for (i = 0; i < 4; ++i)
        {
            const MMU32 end = (remainder << 16) | words[i];
            words[i] = end / 10;
            remainder = end % 10;
        }
        reverse[count++] = (char)('0' + remainder);
    } while (words[0] || words[1] || words[2] || words[3]);
    while (count)
        *output++ = reverse[--count];
    *output = '\0';
    return output;
}

static void write_signed_decimal(char *output, MMWide count)
{
    if (count.high < 0)
    {
        *output++ = '-';
        count = mm_wide_subtract(mm_wide_i32(0), count);
    }
    write_decimal(output, count);
}

static void write_unix_nanoseconds(char *output, MMNativeFileTime modified)
{
    const MMU32 per_second = 1000000000UL;
    if (modified.count.high < 0)
    {
        *output++ = '-';
        if (modified.nanoseconds)
        {
            modified.count = mm_wide_add(modified.count, mm_wide_i32(1));
            modified.nanoseconds = per_second - modified.nanoseconds;
        }
        modified.count = mm_wide_subtract(mm_wide_i32(0), modified.count);
    }
    if (modified.count.low || modified.count.high)
    {
        output = write_decimal(output, modified.count);
        sprintf(output, "%09lu", (unsigned long)modified.nanoseconds);
    }
    else
        sprintf(output, "%lu", (unsigned long)modified.nanoseconds);
}

static MMWide unix_nanoseconds_64(MMNativeFileTime modified)
{
    MMWide count = mm_wide_i32((MMI32)modified.nanoseconds);
    MMU32 scale;
    for (scale = 1000000000UL; scale; scale >>= 1)
    {
        if (scale & 1U)
            count = mm_wide_add(count, modified.count);
        modified.count = mm_wide_add(modified.count, modified.count);
    }
    return count;
}

static int write_gnu_nanoseconds(char *output, MMNativeFileTime modified)
{
    /* libstdc++ checks an intermediate Unix clock, then shifts to 2174-01-01.
     * Subtraction uses the two-word duration representation. */
    static const MMWide max_seconds = {633437444UL, 2};
    static const MMWide epoch_nanoseconds = {0xbf520000UL, 0x59572d4cL};
    const MMWide minimum = {0U, (-2147483647 - 1)};
    MMWide count;
    if (mm_wide_compare(modified.count, max_seconds) >= 0)
        return EOVERFLOW;
    count = unix_nanoseconds_64(modified);
    if (mm_wide_compare(count, minimum) != 0)
        count = mm_wide_subtract(count, epoch_nanoseconds);
    write_signed_decimal(output, count);
    return 0;
}

MMFileMetadataResult mm_file_read_metadata_utf8(const char *path, MMFileClock clock,
                                                MMFileMetadata *metadata, int *error)
{
    MMWide size;
    MMNativeFileTime modified;
    *error = mm_native_path_file_size_utf8(path, &size);
    if (*error)
        return MM_FILE_METADATA_SIZE_ERROR;
    *error = mm_native_path_modified_utf8(path, &modified);
    if (*error)
        return MM_FILE_METADATA_TIME_ERROR;
    if (clock == MM_FILE_CLOCK_GNU_NANOSECONDS)
    {
        *error = write_gnu_nanoseconds(metadata->modified, modified);
        if (*error)
            return MM_FILE_METADATA_TIME_ERROR;
    }
    else if (clock == MM_FILE_CLOCK_UNIX_NANOSECONDS)
        write_unix_nanoseconds(metadata->modified, modified);
    else if (clock == MM_FILE_CLOCK_UNIX_NANOSECONDS_64)
        write_signed_decimal(metadata->modified, unix_nanoseconds_64(modified));
    else
        write_signed_decimal(metadata->modified, modified.count);
    write_decimal(metadata->size, size);
    return MM_FILE_METADATA_READY;
}
