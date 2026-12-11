/* Licensed under the MIT License. */
#ifndef MM_NICK_NATIVE_PATHS_H
#define MM_NICK_NATIVE_PATHS_H
#include "mm/nick_native.h"
#include "nick_reconstruct.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMNickNativePaths
{
    const char *source, *secondary, *output;
    MMNickNativeError *error;
} MMNickNativePaths;

MMPrivateArchiveProfile mm_nick_native_profile(void);
MMNickReconstructionHost mm_nick_native_host(MMNickNativePaths *);
void mm_nick_native_capture_error(MMNickNativePaths *, const MMNickReconstructionError *);

#ifdef __cplusplus
}
#endif
#endif
