#ifndef MM_CONTENT_VFS_H
#define MM_CONTENT_VFS_H
#include <stddef.h>
#ifdef __cplusplus
extern "C"
{
#endif
    typedef struct MMVfs MMVfs;
    typedef struct MMVfsFile MMVfsFile;
    typedef struct MMVfsPortableMounts MMVfsPortableMounts;
    typedef struct MMVfsPosition
    {
        unsigned long high, low; /* Each carries 32 significant bits, without C99 types. */
    } MMVfsPosition;
    typedef struct MMVfsProvider
    {
        void *context;
        void *(*open)(void *context, const char *location);
        size_t (*read_at)(void *context, void *file, MMVfsPosition position, void *buffer, size_t capacity);
        void (*close)(void *context, void *file);
    } MMVfsProvider;
    typedef struct MMVfsMount
    {
        const char *name, *location;
    } MMVfsMount;
    typedef int MMVfsVisit(void *, const MMVfsMount *);
    typedef int MMVfsMountRead(void *, MMVfsVisit *, void *);
    typedef int MMVfsDirectoryRead(void *, const char *directory, MMVfsVisit *, void *);
    enum MMVfsError
    {
        MM_VFS_OK,
        MM_VFS_MEMORY,
        MM_VFS_NAME,
        MM_VFS_CASE,
        MM_VFS_MISSING,
        MM_VFS_IO,
        MM_VFS_BUDGET
    };
    /* Names preserve their original bytes and use ASCII case folding. Physical
     * locations are opaque to the core; the host supplies platform I/O. Provider
     * context must outlive open files. NULL permits lookup without I/O. */
    MMVfs *mm_vfs_create(const MMVfsProvider *provider);
    void mm_vfs_destroy(MMVfs *vfs);
    const char *mm_vfs_error(int error);
    int mm_vfs_source_key(const char *title, const char *folder, char *output, size_t capacity);
    /* Resolve a counted title or title/folder, with the same NUL-termination
     * and alias rules as an ordinary source name. The span need not end in NUL.
     * The output can begin at the title buffer for in-place normalization. */
    int mm_vfs_source_key_counted(const char *title, size_t length, char *output, size_t capacity);
    /* Transactional. First mount wins for identical virtual names. Ambiguous
     * casing and path traversal names are rejected. replace clears this source. */
    int mm_vfs_mount(MMVfs *vfs, const char *source, const MMVfsMount *files, size_t count,
                           int replace);
    /* The reader visits immediate regular files with borrowed names and
     * physical locations. It stops on a rejected visit and returns an
     * MM_VFS status. Stage .3cn and .3th files, then publish them together. */
    int mm_vfs_mount_directory(MMVfs *, const char *source, const char *directory, MMVfsDirectoryRead *, void *);
    typedef struct MMVfsPortableCheck
    {
        void *context;
        int (*file_size)(void *, const char *location, MMVfsPosition *size);
        MMVfsPosition budget;
        int archives_first;
    } MMVfsPortableCheck;
    /* Replace the portable source using ordered package members. Only .3cn
     * and .3th files participate. The callback inspects each effective file
     * after precedence and casing checks, in filename order or archives first.
     * The total uses both 32-bit words. No mount changes on inspection failure
     * or excess size. The callback must not mutate the VFS. */
    int mm_vfs_replace_portable(MMVfs *, const MMVfsMount *, size_t count, const MMVfsPortableCheck *);
    /* If previous is supplied, give it the previous portable mounts on
     * success. Restore consumes the snapshot without allocating or touching
     * other sources. Discard consumes it without changing the VFS. */
    int mm_vfs_stage_portable(MMVfs *, const MMVfsMount *, size_t count, const MMVfsPortableCheck *,
                              MMVfsPortableMounts **previous);
    /* Same transaction, with ordered rows borrowed for each visit. The reader
     * stops on a rejected visit and reports an MM_VFS status. It must leave
     * the VFS unchanged. Failure leaves previous untouched. */
    int mm_vfs_stage_portable_from(MMVfs *, MMVfsMountRead *, void *reader, const MMVfsPortableCheck *,
                                   MMVfsPortableMounts **previous);
    void mm_vfs_restore_portable(MMVfs *, MMVfsPortableMounts *);
    void mm_vfs_discard_portable(MMVfsPortableMounts *);
    int mm_vfs_is_portable_member(const char *name);
    int mm_vfs_mounted(const MMVfs *vfs, const char *source);
    /* Results are borrowed until mutation/destruction. Start cursor at zero.
     * Enumeration is sorted by virtual filename, independently of physical paths. */
    int mm_vfs_next(const MMVfs *vfs, const char *source, size_t *cursor, MMVfsMount *file);
    /* Same order and lifetime, with an ASCII-insensitive extension filter.
     * Include the leading dot in extension. */
    int mm_vfs_next_extension(const MMVfs *, const char *source, const char *extension,
                              size_t *cursor, MMVfsMount *);
    /* Select a zero-based index from the same filtered order. Leave the output
     * untouched if there is no such member. */
    int mm_vfs_at_extension(const MMVfs *, const char *source, const char *extension,
                            size_t index, MMVfsMount *);
    /* Normalize the source once before visiting any members. Visitors borrow
     * entries and must leave the VFS unchanged. Zero stops with MM_VFS_IO. */
    int mm_vfs_visit_extension(const MMVfs *, const char *source, const char *extension, MMVfsVisit *, void *);
    const char *mm_vfs_resolve(const MMVfs *vfs, const char *source, const char *name);
    MMVfsFile *mm_vfs_open(const MMVfs *vfs, const char *source, const char *name);
    /* Open handles survive unmounts and VFS destruction; close each explicitly. */
    size_t mm_vfs_read(MMVfsFile *file, void *buffer, size_t capacity);
    int mm_vfs_seek(MMVfsFile *file, MMVfsPosition position);
    MMVfsPosition mm_vfs_tell(const MMVfsFile *file);
    void mm_vfs_close(MMVfsFile *file);
#ifdef __cplusplus
}
#endif
#endif
