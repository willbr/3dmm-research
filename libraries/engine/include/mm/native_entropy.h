/* Licensed under the MIT License. */
#ifndef MM_ENGINE_NATIVE_ENTROPY_H
#define MM_ENGINE_NATIVE_ENTROPY_H
#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMNativeEntropyResult
{
    MM_NATIVE_ENTROPY_OK, MM_NATIVE_ENTROPY_OPEN, MM_NATIVE_ENTROPY_READ
} MMNativeEntropyResult;

/* Read two words from the operating system. Failure preserves the words. */
MMNativeEntropyResult mm_native_entropy_words(MMU32 values[2], int *native_error);
/* Format a failed read. Free the diagnostic with free(). */
char *mm_native_entropy_error(MMNativeEntropyResult, int native_error);

#ifdef __cplusplus
}
#endif
#endif
