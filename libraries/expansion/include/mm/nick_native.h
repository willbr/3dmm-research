/* Licensed under the MIT License. */
#ifndef MM_NICK_NATIVE_H
#define MM_NICK_NATIVE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMNickNativeResult
{
    MM_NICK_NATIVE_OK, MM_NICK_NATIVE_RECONSTRUCTION, MM_NICK_NATIVE_MEMORY,
    MM_NICK_NATIVE_STATUS, MM_NICK_NATIVE_ABSOLUTE, MM_NICK_NATIVE_ENCODING, MM_NICK_NATIVE_PATH_LIMIT,
    MM_NICK_NATIVE_OUTPUT_EXISTS, MM_NICK_NATIVE_STAGE_OCCUPIED, MM_NICK_NATIVE_STAGE_SCAN
} MMNickNativeResult;

typedef struct MMNickNativeError
{
    MMNickNativeResult result;
    const char *message;
    char *path;
    int native_error;
} MMNickNativeError;

struct MMNickReconstructionStats;
/* The paths are UTF-8. The converter retains the legacy narrow archive path
 * rules. On failure free error->path with free(). Stats may be null. */
int mm_nick_native_convert_utf8(const char *source, const char *base, const char *output,
                                struct MMNickReconstructionStats *, MMNickNativeError *);

#ifdef __cplusplus
}
#endif
#endif
