/* Licensed under the MIT License. */
#ifndef MM_NATIVE_STAGE_H
#define MM_NATIVE_STAGE_H
#include "native_files.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMNativeStage MMNativeStage;
struct MMBlockFileServices;
enum { MM_NATIVE_STAGE_OK, MM_NATIVE_STAGE_MEMORY, MM_NATIVE_STAGE_FAILED };

/* Reserve a private directory under the UTF-8 parent, or the native temporary
 * directory if parent is null. The result uses an absolute path. An optional
 * flat leaf names an unused file there. The caller owns any file it creates.
 * Closing releases the path strings and removes the directory if empty. */
MMNativeStage *mm_native_stage_open(const char *parent, const char *prefix, const char *leaf, int *status);
/* As above, with a caller-specified collision limit. Publish a native
 * directory creation error when creation fails for a reason other than
 * a name collision. Other outcomes leave the error code zero. */
MMNativeStage *mm_native_stage_open_limited(const char *parent, const char *prefix, const char *leaf,
                                          unsigned attempts, int *status, int *native_error);
/* Reserve a stage with ordinary permissions under an absolute, canonical
 * parent. The caller owns the optional failed path on a native error. */
MMNativeStage *mm_native_stage_open_ordinary(const char *parent, const char *prefix, int *status,
                                            int *native_error, char **failed_path);
/* Count the parent prefix of a UTF-8 destination, including its last
 * separator or a Windows drive prefix. A bare filename has no prefix. */
size_t mm_native_stage_parent_bytes(const char *destination);
/* Reserve a private movie stage beside the native destination, or in the
 * native temporary directory when destination is null. The input and candidate
 * use legacy filename lengths. On success output receives the terminated
 * candidate in native path units. Failure leaves output unchanged and
 * releases any reservation made before the candidate could be returned.
 * A supplied file provider must outlive the stage. On close it can defer
 * directory cleanup until its registered files close. */
MMNativeStage *mm_native_stage_open_movie(const struct MMBlockFileServices *, const MMNativePathChar *destination,
                                         MMNativePathChar *output, size_t capacity, int *status);
const char *mm_native_stage_directory(const MMNativeStage *);
const char *mm_native_stage_path(const MMNativeStage *);
void mm_native_stage_close(MMNativeStage *);
/* Consume a plain stage and try to remove its directory tree. Verify the
 * original parent, leave a linked stage root alone, and unlink descendant
 * links without following them. Report successful removal or confirmed
 * absence under the verified parent. */
int mm_native_stage_remove_tree(MMNativeStage *);
/* Owner callback for APIs that carry an opaque stage. */
void mm_native_stage_release(void *);

#ifdef __cplusplus
}
#endif
#endif
