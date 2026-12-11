/* Licensed under the MIT License. */
#ifndef MM_ENGINE_NATIVE_INPUT_H
#define MM_ENGINE_NATIVE_INPUT_H
#include "wide.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMNativeInput
{
    void *file;
    MMWide length;
} MMNativeInput;

typedef struct MMNativeInputRange
{
    const MMNativeInput *input;
    MMWide offset, length;
} MMNativeInputRange;

typedef enum MMNativeInputStatus
{
    MM_NATIVE_INPUT_FOUND,
    MM_NATIVE_INPUT_MISSING,
    MM_NATIVE_INPUT_ERROR
} MMNativeInputStatus;

/* Open a regular file by UTF-8 path and measure the open handle. The input
 * must be empty before opening. Failure leaves it untouched. The handle
 * remains bound to this file if its name changes. Close it after all reads. */
int mm_native_input_open(MMNativeInput *, const char *path);
/* Distinguish an absent file from other failures without a separate stat. */
MMNativeInputStatus mm_native_input_open_status(MMNativeInput *, const char *path);
/* As above, but reject a link at the leaf when opening an enumerated file. */
int mm_native_input_open_nofollow(MMNativeInput *, const char *path);
MMNativeInputStatus mm_native_input_open_nofollow_status(MMNativeInput *, const char *path);
enum { MM_NATIVE_INPUT_STAMP_CAPACITY = 32 };
/* Open a regular file without following its leaf and record the modification
 * stamp of the same file. The stamp is opaque text for fingerprint caches. */
int mm_native_input_open_observed(MMNativeInput *, const char *path, char stamp[MM_NATIVE_INPUT_STAMP_CAPACITY]);
/* Inspect a directory leaf without following links. */
MMNativeInputStatus mm_native_directory_status_utf8(const char *path);
void mm_native_input_close(MMNativeInput *);

/* Read up to capacity from a live file at a signed 64-bit offset. Return
 * bytes transferred before EOF or an error. This uses the open handle,
 * leaves its position alone, and does not use the length measured at open. */
size_t mm_native_input_read_some_at(const MMNativeInput *, MMWide offset, void *bytes, size_t capacity);

/* Build a bounded view that borrows an open input. Failure leaves the view
 * untouched. Reads are exact and positional, with no shared seek position. */
int mm_native_input_range(const MMNativeInput *, MMWide offset, MMWide length, MMNativeInputRange *);
int mm_native_input_read_at(void *range, MMWide offset, void *bytes, size_t count);

#ifdef __cplusplus
}
#endif
#endif
