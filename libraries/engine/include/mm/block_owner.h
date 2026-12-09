/* Block ownership policy converted from Kauai file.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_BLOCK_OWNER_H
#define MM_ENGINE_BLOCK_OWNER_H
#include "block_io.h"
#ifdef __cplusplus
extern "C"
{
#endif
    typedef struct MMBlockFile
    {
        void *file;
        MMU32 offset, length;
    } MMBlockFile;
    /* Optional named operations. Path and scratch tokens belong to the provider.
     * Scratch is an initialized name distinct from the destination and stored
     * names. create_near returns an owned temporary in the destination directory,
     * or beside current when path is null. */
    typedef struct MMBlockFileNames
    {
        int (*matches)(void *, void *file, void *path, int *matches);
        void *(*create_near)(void *, void *current, void *path, void *scratch);
        int (*replace)(void *, void *file, void *path);
        int (*swap)(void *, void *new_file, void *old_file, void *scratch);
        void *(*find)(void *, void *path);
        void *(*open)(void *, void *path, MMU32 flags, int create);
        int (*temp_name)(void *, void *basis, void *scratch);
        void *(*acquire)(void *, void *path);
        void (*copy_name)(void *, void *file, void *output);
        int (*set_name)(void *, void *file, void *path, void *scratch);
    } MMBlockFileNames;
    typedef struct MMFileCleanup
    {
        struct MMFileCleanup *next;
        void *context;
        int (*finish)(void *, int final);
    } MMFileCleanup;
    /* create_temp returns one owned reference to an empty file. File callbacks are
     * positional; writing can extend the file. Service/context lifetimes are borrowed.
     * Physical size, resize and file flags are optional for fixed extents.
     * File flags use MM_FILE_* from file_owner.h. A provider that supports
     * changing temporary ownership must accept MM_FILE_TEMP changes for
     * retained archive files. No callback may edit/re-enter the block. */
    typedef struct MMBlockFileServices
    {
        void *context;
        void (*retain)(void *, void *);
        void (*release)(void *, void *);
        void *(*create_temp)(void *);
        int (*read)(void *, void *, MMU32, void *, size_t);
        int (*write)(void *, void *, MMU32, const void *, size_t);
        int (*size)(void *, void *file, MMU32 *bytes);
        int (*resize)(void *, void *file, MMU32 bytes);
        int (*get_flags)(void *, void *file, MMU32 *flags);
        int (*set_flags)(void *, void *file, MMU32 flags, MMU32 mask);
        MMI32 (*error)(void *, void *file);
        void (*lower_error)(void *, void *file, MMI32 level);
        const MMBlockFileNames *names;
        void (*flush)(void *, void *file);
        void (*defer_cleanup)(void *, MMFileCleanup *);
    } MMBlockFileServices;
    /* File lengths must fit the signed 32-bit offset range. Size preserves
     * the caller's output on failure. */
    int mm_block_file_size(const MMBlockFileServices *, void *file, MMU32 *bytes);
    int mm_block_file_resize(const MMBlockFileServices *, void *file, MMU32 bytes);
    /* Preserve the output if file flags are unavailable. */
    int mm_block_file_get_flags(const MMBlockFileServices *, void *file, MMU32 *flags);
    int mm_block_file_set_flags(const MMBlockFileServices *, void *file, MMU32 flags, MMU32 mask);
    int mm_block_file_is_temp(const MMBlockFileServices *, void *file, int *temporary);
    int mm_block_file_set_temp(const MMBlockFileServices *, void *file, int temporary);
    /* Missing files and providers without sticky errors report MM_FILE_ERROR_NONE. */
    MMI32 mm_block_file_error(const MMBlockFileServices *, void *file);
    void mm_block_file_lower_error(const MMBlockFileServices *, void *file, MMI32 level);
    /* Lookup borrows a registered token. The caller serializes use of the token
     * with registry changes. Acquire retains it during lookup. Neither operation
     * opens a file or changes permissions. Open transfers an owned reference
     * and creates a file when requested. Temporary name selection only writes scratch. */
    void *mm_block_file_find(const MMBlockFileServices *, void *path);
    void *mm_block_file_acquire(const MMBlockFileServices *, void *path);
    void *mm_block_file_open(const MMBlockFileServices *, void *path, MMU32 flags, int create);
    /* Open an existing file and return one owned reference to its entire
     * extent. On failure, release any newly opened file and preserve output. */
    int mm_block_file_open_extent(const MMBlockFileServices *, void *path, MMU32 flags, MMBlockFile *out);
    int mm_block_file_temp_name(const MMBlockFileServices *, void *basis, void *scratch);
    void mm_block_file_copy_name(const MMBlockFileServices *, void *file, void *output);
    /* Rename a retained file. Registered providers swap names with an open
     * destination and mark that displaced file temporary. */
    int mm_block_file_set_name(const MMBlockFileServices *, void *file, void *path, void *scratch);
    void mm_block_file_flush(const MMBlockFileServices *, void *file);
    /* Transfer the cleanup record. The provider may try immediately and retry
     * after files close. A successful finish consumes the record. A final call
     * always consumes it, even if cleanup fails. Without deferral, finish is
     * called once with final set. Finish may run with the registry locked. */
    void mm_block_file_defer_cleanup(const MMBlockFileServices *, MMFileCleanup *);
    /* Borrow the provider and extent for synchronous byte I/O. Keep the view
     * unchanged while using a bound stream. Offsets are relative to the
     * extent. A writer may extend the underlying file. */
    typedef struct MMBlockFileView
    {
        const MMBlockFileServices *files;
        MMBlockFile extent;
    } MMBlockFileView;
    int mm_block_file_reader(MMBlockFileView *, MMReadStream *);
    int mm_block_file_writer(MMBlockFileView *, MMStorageWriter *);
    int mm_block_file_copy(MMBlockFileView *source, MMBlockFileView *destination, const MMStorageAllocator *);

    /* Owns exactly one file reference or opaque handle. Initialize before use;
     * never copy/move this owning record. Views and I/O descriptors are borrowed
     * until the next mutation. A file view may extend past EOF until written. */
    typedef struct MMOwnedBlock
    {
        MMBlockView view;
        void *file;
        const MMHandleServices *handles;
        const MMBlockFileServices *files;
    } MMOwnedBlock;
    int mm_owned_block_init(MMOwnedBlock *, const MMHandleServices *, const MMBlockFileServices *);
    int mm_owned_block_check(const MMOwnedBlock *);
    int mm_owned_block_clear(MMOwnedBlock *);
    /* Retain the borrowed file before releasing the prior state.
     * Handle input is independently owned, adopted and set to NULL on success. */
    int mm_owned_block_set_file(MMOwnedBlock *, const MMBlockFile *, int packed);
    /* Bind an extent from another provider, retaining it before dropping the
     * old payload through its original services. Failure preserves the block. */
    int mm_owned_block_bind_file(MMOwnedBlock *, const MMBlockFileServices *, const MMBlockFile *, int packed);
    int mm_owned_block_set_handle(MMOwnedBlock *, void **handle, int packed);
    /* Preserve packed state; try NORMAL memory below 8 MiB, then an empty temp file.
     * Failures leave the prior owner intact. Files are not extended by selection. */
    int mm_owned_block_set_temp(MMOwnedBlock *, MMU32 bytes, int force_file);
    /* Use the supplied file provider for new storage and later materialization.
     * Release any prior file through its provider only after selection succeeds. */
    int mm_owned_block_set_temp_with_files(MMOwnedBlock *, const MMBlockFileServices *, MMU32 bytes, int force_file);
    int mm_owned_block_io(MMOwnedBlock *, MMBlockIO *);
    /* Borrow the owner's stored bytes, including packed bytes. Keep the owner
     * and the caller's I/O descriptor live and unchanged while reading. */
    int mm_owned_block_stored_stream(MMOwnedBlock *, MMBlockIO *, MMReadStream *);
    /* Publish one owned file reference on success. Memory materialization does not
     * redirect/consume its block. Empty/zero-memory blocks return a NULL file;
     * zero-length file blocks retain their existing file. Failure leaves out intact. */
    int mm_owned_block_materialize(MMOwnedBlock *, int packed_ok, MMBlockFile *out);
    int mm_owned_block_take_handle(MMOwnedBlock *, int packed_ok, void **out, int *shrink_failed);
    /* Encoding/decoding commit returned handles and release prior files in C.
     * Transform success consumes/replaces its handle; failure preserves it.
     * A null unpack transform uses the handle provider's default decoder. */
    int mm_owned_block_code(MMOwnedBlock *, int pack, void *context, MMBlockTransform,
                                  int *shrink_failed);
    /* Decode in place, then borrow the owner and I/O descriptor for exact reads.
     * Keep both live and unchanged for the life of the stream. */
    int mm_owned_block_decoded_stream(MMOwnedBlock *, void *context, MMBlockTransform,
                                      MMBlockIO *, MMReadStream *);
#ifdef __cplusplus
}
#endif
#endif
