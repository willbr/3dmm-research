#ifndef MM_NATIVE_NAMED_FILE_H
#define MM_NATIVE_NAMED_FILE_H

#include "file_ops.h"
#include "filename_case.h"
#include "filename_enum.h"
#include "filename_naming.h"
#include "filename_owned.h"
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

#if defined(_WIN32) && defined(UNICODE)
typedef MMFilenameOwned16 MMNativeFilename;
#else
typedef MMFilenameOwned8 MMNativeFilename;
#endif
MMFilenameValue mm_native_filename_view(MMNativeFilename *);
/* Borrow the terminated path in a view using the native character profile. */
const MMNativePathChar *mm_native_filename_path(const MMFilenameValue *);
int mm_native_filename_build(const MMFilenameValue *, const MMNativePathChar *, MMI32 default_type);
MMFilenamePathHost mm_native_filename_path_host(void);
MMFilenameCaseHost mm_native_filename_case_host(void);
MMFilenameEnumHost mm_native_filename_enum_host(void);

typedef struct MMNativeFileNames
{
    MMFilenameNamingHost naming;
    MMFilenameNamingState *state;
    const MMFilenameValue *temp_directory;
    MMI32 (*temp_type)(void *);
} MMNativeFileNames;
/* Bind the name operations and context for a registry of MMFilenameValue
 * records. The configuration and its shared naming state outlive the host. */
void mm_native_file_bind_names(MMFileOpsHost *, MMNativeFileNames *);

typedef struct MMNativeNamedFileAdapter
{
    void *object;
    MMReference *references;
    void (*dispose)(void *);
} MMNativeNamedFileAdapter;

/* Allocate and register an unopened file with an owned copy of its name.
 * The registry and optional diagnostics are borrowed until deletion. If no
 * adapter is supplied, use the registration as the object and initialize one
 * owned reference. Otherwise copy the adapter callbacks and borrow its
 * already initialized reference state. Diagnostics receive the object token. */
int mm_native_named_file_new(MMRegisteredFile **out, MMFileRegistry *, const MMFilenameValue *, MMU32 flags,
                             const MMNativeNamedFileAdapter *, const MMNativeNamedFileDiagnostics *);
/* Bind an adapter to a native registration while holding its file lock.
 * The adapter supplies reference storage and inherits the current count. */
void mm_native_named_file_bind_object(MMRegisteredFile *, const MMNativeNamedFileAdapter *,
                                     const MMNativeNamedFileDiagnostics *);
/* Close the file, detach it from its registry and free its storage. */
void mm_native_named_file_delete(MMRegisteredFile *);
/* File-operations destroy callback. An attached adapter's destructor takes
 * responsibility for deleting the registration. */
void mm_native_named_file_retire(void *, MMRegisteredFile *);
MMReadStream mm_native_named_file_stream(const MMRegisteredFile *);
int mm_native_file_registry_init(MMFileRegistry *, int *error);
/* Detach all files and stop registry callers before disposal. */
void mm_native_file_registry_dispose(MMFileRegistry *);

typedef struct MMNativeFileService
{
    MMNativeFileNames names; /* File-operations context at the start of the provider. */
    MMFileOpsHost operations;
    MMRegisteredBlockFiles binding;
    MMBlockFileServices blocks;
    const MMNativeNamedFileDiagnostics *diagnostics;
    void (*allocation_failed)(void);
} MMNativeFileService;

/* Initialize the registration-token block provider at a stable address.
 * The supplied operations must have a registry and a name configuration
 * installed by mm_native_file_bind_names. The provider shares the registry,
 * naming state and cached directory, and copies the synchronous diagnostic
 * hooks. Caller-owned state and diagnostics outlive the provider. The provider
 * installs its own factory and retirement policy and uses C reference counts.
 * Stop callers and release their files before reinitializing or moving it. */
const MMBlockFileServices *mm_native_file_service_init(MMNativeFileService *, const MMFileOpsHost *,
                                                      const MMNativeNamedFileDiagnostics *,
                                                      void (*allocation_failed)(void));
MMRegisteredFile *mm_native_file_create_temp(const MMFileOpsHost *);

#ifdef __cplusplus
}
#endif
#endif
