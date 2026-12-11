/* Licensed under the MIT License. */
#ifndef MM_NICK_NATIVE_H
#define MM_NICK_NATIVE_H
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMNickNativeResult
{
    MM_NICK_NATIVE_OK, MM_NICK_NATIVE_RECONSTRUCTION, MM_NICK_NATIVE_MEMORY,
    MM_NICK_NATIVE_STATUS, MM_NICK_NATIVE_ABSOLUTE, MM_NICK_NATIVE_ENCODING, MM_NICK_NATIVE_PATH_LIMIT,
    MM_NICK_NATIVE_OUTPUT_EXISTS, MM_NICK_NATIVE_STAGE_OCCUPIED, MM_NICK_NATIVE_STAGE_SCAN,
    MM_NICK_NATIVE_LIST_OPEN, MM_NICK_NATIVE_LIST_NEXT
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

typedef int (*MMNickStateSink)(void *, const void *bytes, size_t size);
typedef int (*MMNickImageVisitor)(void *, const char *name);

/* The source and output are UTF-8 directories. State bytes are streamed
 * in canonical order. Export requires an empty output directory and visits
 * its entries after all images have been written. The visitor is optional.
 * Export returns one on success, zero if the visitor stops, or minus one
 * on failure. On failure free error->path with free(). */
int mm_nick_native_stream_state_utf8(const char *source, MMNickStateSink, void *context, MMNickNativeError *);
int mm_nick_native_export_images_utf8(const char *source, const char *output, MMNickImageVisitor, void *context,
                                     MMNickNativeError *);

#ifdef __cplusplus
}
#endif
#endif
