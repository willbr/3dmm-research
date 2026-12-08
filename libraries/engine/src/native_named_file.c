#include "mm/native_named_file.h"
#include <stdlib.h>

typedef struct MMNativeNamedFile
{
    MMRegisteredFile registration;
    MMReference references;
    MMFileOwner state;
    MMFileRegistry *registry;
    MMNativeMutex *mutex;
    const MMNativePathChar *path;
    const MMNativeNamedFileDiagnostics *diagnostics;
} MMNativeNamedFile;

static void enter(void *p)
{
    const MMNativeNamedFile *file = p;
    if (mm_native_mutex_enter(file->mutex))
        abort();
}

static void leave(void *p)
{
    const MMNativeNamedFile *file = p;
    if (mm_native_mutex_leave(file->mutex))
        abort();
}

static void *open_file(void *p, int create, MMU32 flags)
{
    const MMNativeNamedFile *file = p;
    MMNativeOpenOptions options;
    options.write = (flags & MM_FILE_WRITE) != 0;
    options.deny_read = (flags & MM_FILE_DENY_READ) != 0;
    options.deny_write = (flags & MM_FILE_DENY_WRITE) != 0;
    options.creation = !create ? MM_NATIVE_OPEN_EXISTING :
                       (flags & MM_FILE_TEMP) ? MM_NATIVE_CREATE_EXCLUSIVE : MM_NATIVE_CREATE_ALWAYS;
    return mm_native_file_open(file->path, &options);
}

static void close_file(void *p, void *handle) { (void)p; mm_native_file_close(handle); }
static int flush(void *p, void *handle) { (void)p; return mm_native_file_flush(handle); }
static int remove_file(void *p) { return mm_native_path_delete(((MMNativeNamedFile *)p)->path); }
static int seek(void *p, void *handle, MMU32 offset) { (void)p; return mm_native_file_seek(handle, offset); }
static int resize(void *p, void *handle, MMU32 bytes) { (void)p; return mm_native_file_resize(handle, bytes); }
static int size(void *p, void *handle, MMU32 *bytes) { (void)p; return mm_native_file_size(handle, bytes); }
static int read(void *p, void *handle, void *bytes, MMU32 count)
{
    (void)p;
    return mm_native_file_read(handle, bytes, count);
}

static int write(void *p, void *handle, const void *bytes, MMU32 count)
{
    (void)p;
    return mm_native_file_write(handle, bytes, count);
}

static void issue(void *p, int code)
{
    const MMNativeNamedFile *file = p;
    file->diagnostics->issue(file->registration.object, code);
}

static void validate(void *p, int base)
{
    const MMNativeNamedFile *file = p;
    file->diagnostics->validate(file->registration.object, base);
}

static void arguments(void *p, int operation, const void *data, MMI32 bytes, MMI32 position)
{
    const MMNativeNamedFile *file = p;
    file->diagnostics->arguments(file->registration.object, operation, data, bytes, position);
}

static void assertion(void *p, int code)
{
    const MMNativeNamedFile *file = p;
    file->diagnostics->assertion(file->registration.object, code);
}

static MMFileOwnerHost named_file_host(void *p)
{
    const MMNativeNamedFile *file = p;
    static const MMFileOwnerHost native = {
        NULL, enter, leave, open_file, close_file, flush, remove_file, seek, resize, size, read, write,
        NULL, NULL, NULL, NULL, 0};
    MMFileOwnerHost host = native;
    host.context = p;
    if (file->diagnostics)
    {
        host.issue = file->diagnostics->issue ? issue : NULL;
        host.validate = file->diagnostics->validate ? validate : NULL;
        host.arguments = file->diagnostics->arguments ? arguments : NULL;
        host.assertion = file->diagnostics->assertion ? assertion : NULL;
        host.debug_read = file->diagnostics->debug_read;
    }
    return host;
}

static int read_at(void *p, MMU32 offset, void *bytes, size_t count)
{
    MMNativeNamedFile *file = p;
    const MMFileOwnerHost host = named_file_host(file);
    return offset <= 0x7fffffffUL && count <= 0x7fffffffUL &&
           mm_file_owner_read(&file->state, &host, bytes, (MMI32)count, (MMI32)offset);
}

MMReadStream mm_native_named_file_stream(const MMRegisteredFile *record)
{
    MMReadStream stream;
    const MMFileOwnerHost host = named_file_host(record->file_context);
    stream.context = record->file_context;
    stream.length = mm_file_owner_size(record->owner, &host);
    stream.read_at = read_at;
    return stream;
}

int mm_native_named_file_new(MMRegisteredFile **out, MMFileRegistry *registry, void *name, const MMNativePathChar *path,
                             MMU32 flags, void *object, MMReference *references,
                             const MMNativeNamedFileDiagnostics *diagnostics)
{
    MMNativeNamedFile *file = malloc(sizeof(*file));
    if (!file)
        return 0;
    file->mutex = mm_native_mutex_create(NULL);
    if (!file->mutex)
    {
        free(file);
        return 0;
    }
    file->registry = registry;
    file->path = path;
    file->diagnostics = diagnostics;
    mm_file_owner_init(&file->state, flags);
    mm_reference_init(&file->references);
    mm_registered_file_init(&file->registration, object ? object : &file->registration, name, &file->state,
                            references ? references : &file->references, file, named_file_host);
    *out = &file->registration;
    mm_file_registry_attach(registry, &file->registration);
    return 1;
}

void mm_native_named_file_bind_object(MMRegisteredFile *record, void *object, MMReference *references,
                                     const MMNativeNamedFileDiagnostics *diagnostics)
{
    MMNativeNamedFile *file = record->file_context;
    *references = *record->references;
    record->references = references;
    record->object = object;
    file->diagnostics = diagnostics;
}

void mm_native_named_file_delete(MMRegisteredFile *record)
{
    MMNativeNamedFile *file = record->file_context;
    const MMFileOwnerHost host = named_file_host(file);
    mm_file_owner_close(&file->state, &host, 1);
    mm_file_registry_detach(file->registry, record);
    mm_native_mutex_destroy(file->mutex);
    free(file);
}

static void enter_registry(void *lock)
{
    if (mm_native_mutex_enter(lock))
        abort();
}

static void leave_registry(void *lock)
{
    if (mm_native_mutex_leave(lock))
        abort();
}

int mm_native_file_registry_init(MMFileRegistry *registry, int *error)
{
    MMNativeMutex *lock = mm_native_mutex_create(error);
    if (!lock)
        return 0;
    mm_file_registry_init(registry, lock, enter_registry, leave_registry);
    return 1;
}

void mm_native_file_registry_dispose(MMFileRegistry *registry)
{
    mm_file_registry_finish_cleanups(registry);
    mm_native_mutex_destroy(registry->lock);
    mm_file_registry_init(registry, NULL, NULL, NULL);
}
