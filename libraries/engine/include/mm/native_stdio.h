/* Licensed under the MIT License. */
#ifndef MM_ENGINE_NATIVE_STDIO_H
#define MM_ENGINE_NATIVE_STDIO_H
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Open a buffered binary input by UTF-8 path. The caller owns the stream. */
FILE *mm_native_stdio_open_input_utf8(const char *path);

/* Open a buffered input in the native text mode. The caller owns the stream. */
FILE *mm_native_stdio_open_text_utf8(const char *path);

/* Open a buffered binary output by UTF-8 path, creating or truncating it
 * with ordinary file permissions. The caller owns the stream and must
 * check fclose() to catch any pending write failure. */
FILE *mm_native_stdio_open_output_utf8(const char *path);

#ifdef __cplusplus
}
#endif
#endif
