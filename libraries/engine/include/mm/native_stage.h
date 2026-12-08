/* Licensed under the MIT License. */
#ifndef MM_NATIVE_STAGE_H
#define MM_NATIVE_STAGE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMNativeStage MMNativeStage;
struct MMFileRegistry;
enum { MM_NATIVE_STAGE_OK, MM_NATIVE_STAGE_MEMORY, MM_NATIVE_STAGE_FAILED };

/* Reserve a private directory under the UTF-8 parent. An optional flat
 * leaf names an unused file there. The caller owns any file it creates.
 * Closing releases the path strings and removes the directory if empty. */
MMNativeStage *mm_native_stage_open(const char *parent, const char *prefix, const char *leaf, int *status);
const char *mm_native_stage_directory(const MMNativeStage *);
const char *mm_native_stage_path(const MMNativeStage *);
void mm_native_stage_close(MMNativeStage *);
/* Release through the registry if registered files keep the directory busy. */
void mm_native_stage_close_registered(MMNativeStage *, struct MMFileRegistry *);

#ifdef __cplusplus
}
#endif
#endif
