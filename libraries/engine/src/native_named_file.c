#include "mm/native_named_file.h"
#include "mm/native_text.h"
#include <stdlib.h>

typedef struct MMNativeNamedFile
{
    MMRegisteredFile registration;
    MMReference references;
    MMFileOwner state;
    MMFileRegistry *registry;
    MMNativeMutex *mutex;
    MMNativeFilename filename;
    MMFilenameValue name;
    const MMNativeNamedFileDiagnostics *diagnostics;
    void (*dispose_adapter)(void *);
} MMNativeNamedFile;

MMFilenameValue mm_native_filename_view(MMNativeFilename *filename)
{
#if defined(_WIN32) && defined(UNICODE)
    return mm_filename_owned16_view(filename, NULL);
#else
    return mm_filename_owned8_view(filename, NULL);
#endif
}

const MMNativePathChar *mm_native_filename_path(const MMFilenameValue *name)
{
    return name ? (const MMNativePathChar *)name->path.buffer + 1 : NULL;
}

int mm_native_filename_build(const MMFilenameValue *name, const MMNativePathChar *path, MMI32 default_type)
{
    MMNativeFilename storage;
    const MMFilenameValue input = mm_native_filename_view(&storage);
    const MMFilenamePathHost host = mm_native_filename_path_host();
    MMI32 length = 0;
    while (length < 255 && path[length])
        ++length;
    if (path[length])
    {
        mm_filename_value_clear(name, &host.value);
        return 0;
    }
    mm_string_value_set(&input.path, path, length);
    return mm_filename_build(name, &host, &input.path, default_type);
}

static unsigned upper_byte(void *p, unsigned ch)
{
    char byte = (char)ch;
    (void)p;
    mm_native_text_case_mapped(&byte, 1, 1);
    return (unsigned char)byte;
}

static int is_separator(void *p, unsigned ch) { (void)p; return mm_native_is_separator((MMNativePathChar)ch); }
static unsigned separator(void *p) { (void)p; return (unsigned)mm_native_separator(); }
static MMI32 full_path(void *p, const void *path, void *out, MMI32 capacity)
{ (void)p; return (MMI32)mm_native_full_path(path, out, (size_t)capacity, NULL); }
static MMI32 find_path(void *p, const void *path, const void *search, void *out, MMI32 capacity)
{ (void)p; return (MMI32)mm_native_find_path(path, search, out, (size_t)capacity); }
static MMI32 temp_path(void *p, void *out, MMI32 capacity)
{ (void)p; return (MMI32)mm_native_temp_path(out, (size_t)capacity); }
static int path_info(void *p, const void *path, MMFilenameInfo *out)
{
    MMNativePathInfo info;
    int status;
    (void)p;
    status = mm_native_path_info(path, &info);
    if (status == MM_NATIVE_FOUND)
    {
        out->directory = info.directory;
        out->hidden = info.hidden;
        out->system = info.system;
        return MM_FILENAME_FOUND;
    }
    return status == MM_NATIVE_MISSING ? MM_FILENAME_MISSING : MM_FILENAME_INFO_ERROR;
}
static int delete_path(void *p, const void *path) { (void)p; return mm_native_path_delete(path); }
static int rename_path(void *p, const void *a, const void *b) { (void)p; return mm_native_path_rename(a, b); }
static int make_directory(void *p, const void *path) { (void)p; return mm_native_make_directory(path); }
static int equal_paths(void *p, const void *a, const void *b) { (void)p; return mm_native_paths_equal(a, b); }
static MMU32 volume_kinds(void *p, const void *path) { (void)p; return mm_native_volume_kinds(path); }

MMFilenamePathHost mm_native_filename_path_host(void)
{
    MMFilenamePathHost host = {{NULL, upper_byte, is_separator, NULL, NULL, NULL}, NULL, full_path, find_path,
                               separator, path_info, delete_path, rename_path, make_directory, equal_paths,
                               volume_kinds, NULL, NULL, NULL, NULL};
    return host;
}

typedef char NativeCaseStatusesMatch[
    (int)MM_NATIVE_ENTRY == (int)MM_FILENAME_CASE_ENTRY && (int)MM_NATIVE_END == (int)MM_FILENAME_CASE_END &&
    (int)MM_NATIVE_ITERATION_ERROR == (int)MM_FILENAME_CASE_ERROR ? 1 : -1];

static int enum_entry(int status, const MMNativePathInfo *info, MMFilenameEnumInfo *out)
{
    if (status == MM_NATIVE_ENTRY && out)
    {
        out->directory = info->directory;
        out->hidden = info->hidden;
        out->system = info->system;
        out->link = info->link;
    }
    return status;
}

static int enum_first(void *context, const void *pattern, void **iterator, void *name, MMI32 capacity,
                       MMFilenameEnumInfo *out)
{
    MMNativePathInfo info;
    (void)context;
    if (capacity < MM_FILENAME_CASE_NAME_CAPACITY)
        return MM_FILENAME_CASE_ERROR;
    return enum_entry(mm_native_directory_first(pattern, iterator, name, &info), &info, out);
}

static int enum_next(void *context, void *iterator, void *name, MMI32 capacity, MMFilenameEnumInfo *out)
{
    MMNativePathInfo info;
    (void)context;
    if (capacity < MM_FILENAME_CASE_NAME_CAPACITY)
        return MM_FILENAME_CASE_ERROR;
    return enum_entry(mm_native_directory_next(iterator, name, &info), &info, out);
}

static void enum_close(void *context, void *iterator)
{
    (void)context;
    mm_native_directory_close(iterator);
}

static MMU32 enum_roots(void *context)
{ (void)context; return mm_native_root_mask(); }

static int enum_root_path(void *context, unsigned index, void *path, MMI32 capacity)
{ (void)context; return mm_native_root_path(index, path, (size_t)capacity); }

MMFilenameEnumHost mm_native_filename_enum_host(void)
{
    MMFilenameEnumHost host = {0};
    host.path = mm_native_filename_path_host();
    host.first = enum_first;
    host.next = enum_next;
    host.close = enum_close;
    host.roots = enum_roots;
    host.root_path = enum_root_path;
    return host;
}

static int case_first(void *context, const void *pattern, void **iterator, void *name, MMI32 capacity)
{ return enum_first(context, pattern, iterator, name, capacity, NULL); }

static int case_next(void *context, void *iterator, void *name, MMI32 capacity)
{ return enum_next(context, iterator, name, capacity, NULL); }

MMFilenameCaseHost mm_native_filename_case_host(void)
{
    MMFilenameCaseHost host = {0};
    host.path = mm_native_filename_path_host();
#ifndef _WIN32
    host.sensitive = 1;
#endif
    host.first = case_first;
    host.next = case_next;
    host.close = enum_close;
    return host;
}

static int equal_names(void *p, void *a, void *b)
{
    const MMNativeFileNames *names = p;
    return mm_filename_equal(a, &names->naming.path, b);
}
static void copy_name(void *p, void *destination, const void *source)
{ (void)p; mm_filename_owned_copy(destination, source, 1, NULL); }
static int unique_name(void *p, void *name)
{
    MMNativeFileNames *names = p;
    const MMFilenameValue *value = name;
    return mm_filename_unique(value, &names->naming, names->state, value->state->type);
}
static int temporary_name(void *p, void *name)
{
    MMNativeFileNames *names = p;
    MMFilenameNamingHost naming = names->naming;
    if (!naming.temp_path)
        naming.temp_path = temp_path;
    return mm_filename_temp(name, &naming, names->state, names->temp_directory,
                            names->temp_type(naming.path.context));
}
static int same_directory(void *p, void *a, void *b)
{
    const MMNativeFileNames *names = p;
    MMNativeFilename first, second;
    const MMFilenameValue x = mm_native_filename_view(&first), y = mm_native_filename_view(&second);
    mm_filename_owned_init(&x, NULL);
    mm_filename_owned_init(&y, NULL);
    return mm_filename_same_directory(a, &names->naming.path, b, &x, &y);
}
static int rename_name(void *p, void *a, void *b)
{
    const MMNativeFileNames *names = p;
    return mm_filename_rename(a, &names->naming.path, b);
}
static int name_status(void *p, void *name)
{
    const MMNativeFileNames *names = p;
    return mm_filename_exists(name, &names->naming.path);
}
static int delete_name(void *p, void *name)
{
    const MMNativeFileNames *names = p;
    return mm_filename_delete(name, &names->naming.path);
}

void mm_native_file_bind_names(MMFileOpsHost *host, MMNativeFileNames *names)
{
    host->context = names;
    host->equal_names = equal_names;
    host->copy_name = copy_name;
    host->unique_name = unique_name;
    host->temp_name = temporary_name;
    host->same_directory = same_directory;
    host->rename_name = rename_name;
    host->name_status = name_status;
    host->delete_name = delete_name;
}

static const MMNativePathChar *file_path(const MMNativeNamedFile *file)
{ return mm_native_filename_path(&file->name); }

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
    return mm_native_file_open(file_path(file), &options);
}

static void close_file(void *p, void *handle) { (void)p; mm_native_file_close(handle); }
static int flush(void *p, void *handle) { (void)p; return mm_native_file_flush(handle); }
static int remove_file(void *p) { return mm_native_path_delete(file_path(p)); }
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

int mm_native_named_file_new(MMRegisteredFile **out, MMFileRegistry *registry, const MMFilenameValue *name,
                             MMU32 flags, const MMNativeNamedFileAdapter *adapter,
                             const MMNativeNamedFileDiagnostics *diagnostics)
{
    MMNativeNamedFile *file;
    if (name->path.unit != sizeof(MMNativePathChar))
        return 0;
    file = malloc(sizeof(*file));
    if (!file)
        return 0;
    file->mutex = mm_native_mutex_create(NULL);
    if (!file->mutex)
    {
        free(file);
        return 0;
    }
    file->registry = registry;
    file->name = mm_native_filename_view(&file->filename);
    mm_filename_owned_copy(&file->name, name, 0, NULL);
    file->diagnostics = diagnostics;
    file->dispose_adapter = adapter ? adapter->dispose : NULL;
    mm_file_owner_init(&file->state, flags);
    mm_reference_init(&file->references);
    mm_registered_file_init(&file->registration, adapter ? adapter->object : &file->registration, &file->name,
                            &file->state, adapter ? adapter->references : &file->references, file, named_file_host);
    *out = &file->registration;
    mm_file_registry_attach(registry, &file->registration);
    return 1;
}

void mm_native_named_file_bind_object(MMRegisteredFile *record, const MMNativeNamedFileAdapter *adapter,
                                     const MMNativeNamedFileDiagnostics *diagnostics)
{
    MMNativeNamedFile *file = record->file_context;
    *adapter->references = *record->references;
    record->references = adapter->references;
    record->object = adapter->object;
    file->diagnostics = diagnostics;
    file->dispose_adapter = adapter->dispose;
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

void mm_native_named_file_retire(void *context, MMRegisteredFile *record)
{
    const MMNativeNamedFile *file = record->file_context;
    (void)context;
    if (file->dispose_adapter)
        file->dispose_adapter(record->object);
    else
        mm_native_named_file_delete(record);
}

static MMRegisteredFile *construct_registered(void *context, void *name, MMU32 flags)
{
    MMNativeFileService *service = context;
    MMRegisteredFile *record;
    if (mm_native_named_file_new(&record, service->operations.registry, name, flags, NULL, service->diagnostics))
        return record;
    if (service->allocation_failed)
        service->allocation_failed();
    return NULL;
}

MMRegisteredFile *mm_native_file_create_temp(const MMFileOpsHost *operations)
{
    MMNativeFilename storage;
    MMFilenameValue name = mm_native_filename_view(&storage);
    mm_filename_owned_init(&name, NULL);
    return mm_file_ops_temp(operations, NULL, &name);
}

const MMBlockFileServices *mm_native_file_service_init(MMNativeFileService *service, const MMFileOpsHost *operations,
                                                      const MMNativeNamedFileDiagnostics *diagnostics,
                                                      void (*allocation_failed)(void))
{
    static const MMRegisteredBlockFiles binding = {NULL, NULL, mm_native_file_create_temp, NULL, NULL};
    service->names = *(const MMNativeFileNames *)operations->context;
    service->operations = *operations;
    service->diagnostics = diagnostics;
    service->allocation_failed = allocation_failed;
    mm_native_file_bind_names(&service->operations, &service->names);
    service->operations.construct = construct_registered;
    service->operations.destroy = mm_native_named_file_retire;
    service->operations.retain = NULL;
    service->binding = binding;
    service->binding.ops = &service->operations;
    service->blocks = mm_registered_block_files(&service->binding);
    return &service->blocks;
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
