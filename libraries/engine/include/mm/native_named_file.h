#ifndef MM_NATIVE_NAMED_FILE_H
#define MM_NATIVE_NAMED_FILE_H

#include "file_ops.h"
#include "native_files.h"
#include "native_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMNativeNamedFileDiagnostics
{
    void (*issue)(void *, int code);
    void (*validate)(void *, int base_only);
    void (*arguments)(void *, int operation, const void *, MMI32 bytes, MMI32 position);
    void (*assertion)(void *, int code);
    int debug_read;
} MMNativeNamedFileDiagnostics;

/* Allocate and register an unopened file. The registry, name, terminated
 * path and optional diagnostics are borrowed until deletion. The path stays
 * at a stable address while name transactions update its contents. If no
 * object or reference state is supplied, use the registration as the object
 * and initialize one owned reference. Diagnostics receive the object token. */
int mm_native_named_file_new(MMRegisteredFile **out, MMFileRegistry *, void *name, const MMNativePathChar *,
                             MMU32 flags, void *object, MMReference *, const MMNativeNamedFileDiagnostics *);
/* Bind an adapter to a native registration while holding its file lock.
 * The adapter supplies reference storage and inherits the current count. */
void mm_native_named_file_bind_object(MMRegisteredFile *, void *object, MMReference *,
                                     const MMNativeNamedFileDiagnostics *);
/* Close the file, detach it from its registry and free its storage. */
void mm_native_named_file_delete(MMRegisteredFile *);
MMReadStream mm_native_named_file_stream(const MMRegisteredFile *);
int mm_native_file_registry_init(MMFileRegistry *, int *error);
/* Detach all files and stop registry callers before disposal. */
void mm_native_file_registry_dispose(MMFileRegistry *);

#ifdef __cplusplus
}
#endif
#endif
