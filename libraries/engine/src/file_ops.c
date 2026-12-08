/* File factories, registries and name transactions converted from Kauai
 * file.cpp/file_native.cpp. Copyright (c) Microsoft Corporation.
 * Licensed under the MIT License. */
#include "mm/file_ops.h"
#include "mm/filename_value.h"
#include <stddef.h>

static void enter_registry(const MMFileRegistry *registry)
{ if (registry->enter) registry->enter(registry->lock); }
static void leave_registry(const MMFileRegistry *registry)
{ if (registry->leave) registry->leave(registry->lock); }

void mm_file_registry_init(MMFileRegistry *registry, void *lock, void (*enter)(void *), void (*leave)(void *))
{
    registry->head = NULL;
    registry->cleanup = NULL;
    registry->lock = lock;
    registry->enter = enter;
    registry->leave = leave;
}

void mm_registered_file_init(MMRegisteredFile *file, void *object, void *name, MMFileOwner *owner,
                             MMReference *references, void *file_context, MMFileOwnerHost (*file_host)(void *))
{
    mm_linked_list_init(&file->link, file);
    file->object = object;
    file->name = name;
    file->owner = owner;
    file->references = references;
    file->file_context = file_context;
    file->file_host = file_host;
}

void *mm_registered_file_existing_object(const MMRegisteredFile *file)
{
    return file && file->object != file ? file->object : NULL;
}

void mm_file_registry_attach(MMFileRegistry *registry, MMRegisteredFile *file)
{
    enter_registry(registry);
    mm_linked_list_attach(&file->link, &registry->head, NULL);
    leave_registry(registry);
}

static void finish_cleanups(MMFileRegistry *registry, int final)
{
    MMFileCleanup **link = &registry->cleanup;
    while (*link) {
        MMFileCleanup *cleanup = *link;
        MMFileCleanup *next = cleanup->next;
        if (cleanup->finish(cleanup->context, final)) *link = next;
        else link = &cleanup->next;
    }
}

void mm_file_registry_defer_cleanup(MMFileRegistry *registry, MMFileCleanup *cleanup)
{
    enter_registry(registry);
    if (!cleanup->finish(cleanup->context, 0)) {
        cleanup->next = registry->cleanup;
        registry->cleanup = cleanup;
    }
    leave_registry(registry);
}

void mm_file_registry_finish_cleanups(MMFileRegistry *registry)
{
    enter_registry(registry);
    finish_cleanups(registry, 1);
    leave_registry(registry);
}

void mm_file_registry_detach(MMFileRegistry *registry, MMRegisteredFile *file)
{
    enter_registry(registry);
    mm_linked_list_attach(&file->link, NULL, NULL);
    finish_cleanups(registry, 0);
    leave_registry(registry);
}

MMRegisteredFile *mm_file_registry_first(const MMFileRegistry *registry)
{ return registry->head ? registry->head->owner : NULL; }
MMRegisteredFile *mm_file_registry_next(const MMRegisteredFile *file)
{ return file->link.next ? file->link.next->owner : NULL; }

int mm_file_registry_contains(const MMFileRegistry *registry, const MMRegisteredFile *file)
{
    MMRegisteredFile *p;
    enter_registry(registry);
    for (p = mm_file_registry_first(registry); p && p != file; p = mm_file_registry_next(p)) {}
    leave_registry(registry);
    return p != NULL;
}

static void validate_name(const MMFileOpsHost *h, void *name)
{ if (h->validate_name) h->validate_name(h->context, name); }
static void validate(const MMFileOpsHost *h, const MMRegisteredFile *file)
{ if (h->validate_file) h->validate_file(h->context, file); }
static void issue(const MMFileOpsHost *h, int code)
{ if (h->issue) h->issue(h->context, code); }
static void assertion(const MMFileOpsHost *h, int code)
{ if (h->assertion) h->assertion(h->context, code); }
static MMFileOwnerHost file_host(const MMRegisteredFile *file)
{
    return file->file_host(file->file_context);
}
static void enter_file(const MMFileOwnerHost *host)
{ if (host->enter) host->enter(host->context); }
static void leave_file(const MMFileOwnerHost *host)
{ if (host->leave) host->leave(host->context); }
static int open_owner(MMRegisteredFile *file, int create, MMU32 flags)
{
    const MMFileOwnerHost host = file_host(file);
    return mm_file_owner_open(file->owner, &host, create, flags);
}
int mm_registered_file_set_flags(const MMRegisteredFile *file, MMU32 flags, MMU32 mask)
{
    const MMFileOwnerHost host = file_host(file);
    return mm_file_owner_set_flags(file->owner, &host, flags, mask);
}
int mm_file_ops_matches(const MMFileOpsHost *h, const MMRegisteredFile *file, void *name)
{
    const MMFileOwnerHost host = file_host(file);
    int equal;
    enter_file(&host);
    equal = h->equal_names(h->context, name, file->name);
    leave_file(&host);
    return equal;
}
static MMRegisteredFile *find_file(const MMFileOpsHost *h, void *name, int retain)
{
    MMRegisteredFile *p;
    validate_name(h, name); enter_registry(h->registry);
    for (p = mm_file_registry_first(h->registry); p; p = mm_file_registry_next(p)) {
        validate(h, p);
        if (mm_file_ops_matches(h, p, name)) break;
    }
    if (p && retain) mm_file_ops_retain(h, p);
    leave_registry(h->registry); return p;
}
MMRegisteredFile *mm_file_ops_find(const MMFileOpsHost *h, void *name)
{ return find_file(h, name, 0); }
MMRegisteredFile *mm_file_ops_acquire(const MMFileOpsHost *h, void *name)
{ return find_file(h, name, 1); }
void mm_file_ops_retain(const MMFileOpsHost *h, MMRegisteredFile *file)
{
    if (h->retain)
    {
        h->retain(h->context, file->object);
        return;
    }
    validate(h, file);
    if (mm_reference_add(file->references) <= 0)
        assertion(h, MM_FILE_OP_RETAIN_NONPOSITIVE);
}
static void report_invalid_release(void *context, void *file)
{
    const MMFileOpsHost *h = context;
    const MMRegisteredFile *record = file;
    if (h->invalid_release)
        h->invalid_release(h->context, record->object);
}
static void destroy_retired_file(void *context, void *file)
{
    const MMFileOpsHost *h = context;
    h->destroy(h->context, file);
}
void mm_file_ops_release(const MMFileOpsHost *h, MMRegisteredFile *file)
{
    validate(h, file);
    mm_reference_release_marked(file->references, (file->owner->flags & MM_FILE_MARK) != 0,
                                file, (void *)h, report_invalid_release, destroy_retired_file);
}
void mm_file_ops_copy_name(const MMFileOpsHost *h, const MMRegisteredFile *file, void *output)
{
    const MMFileOwnerHost host = file_host(file);
    enter_file(&host);
    h->copy_name(h->context, output, file->name);
    leave_file(&host);
}
void mm_registered_file_flush(const MMRegisteredFile *file)
{
    const MMFileOwnerHost host = file_host(file);
    mm_file_owner_flush(file->owner, &host);
}
static int registered_read_at(void *context, MMU32 offset, void *bytes, size_t count)
{
    const MMRegisteredFile *file = context;
    MMFileOwnerHost host;
    if (!file || count > 0x7fffffffUL || !mm_range_contains(0x7fffffffUL, offset, (MMU32)count))
        return 0;
    host = file_host(file);
    return mm_file_owner_read(file->owner, &host, bytes, (MMI32)count, (MMI32)offset);
}
static int registered_write_at(void *context, MMU32 offset, const void *bytes, size_t count)
{
    const MMRegisteredFile *file = context;
    MMFileOwnerHost host;
    if (!file || count > 0x7fffffffUL || !mm_range_contains(0x7fffffffUL, offset, (MMU32)count))
        return 0;
    host = file_host(file);
    return mm_file_owner_write(file->owner, &host, bytes, (MMI32)count, (MMI32)offset);
}
MMBlockIO mm_registered_file_block(MMRegisteredFile *file, MMU32 offset, MMU32 bytes)
{
    MMBlockIO block = {0};
    block.view.kind = MM_BLOCK_FILE;
    block.view.start = offset;
    block.view.length = bytes;
    block.context = file;
    block.read_file = registered_read_at;
    block.write_file = registered_write_at;
    return block;
}
static MMRegisteredFile *block_registration(const MMRegisteredBlockFiles *binding, void *file)
{
    return binding->registration ? binding->registration(file) : file;
}
static void *block_token(const MMRegisteredBlockFiles *binding, MMRegisteredFile *file)
{
    if (!file || !binding->registration)
        return file;
    return binding->object ? binding->object(file) : file->object;
}
static void *owned_block_token(const MMRegisteredBlockFiles *binding, MMRegisteredFile *file)
{
    void *token = block_token(binding, file);
    if (file && !token)
        mm_file_ops_release(binding->ops, file);
    return token;
}
static void retain_block_file(void *context, void *file)
{
    const MMRegisteredBlockFiles *binding = context;
    mm_file_ops_retain(binding->ops, block_registration(binding, file));
}
static void release_block_file(void *context, void *file)
{
    const MMRegisteredBlockFiles *binding = context;
    mm_file_ops_release(binding->ops, block_registration(binding, file));
}
static void *create_block_file(void *context)
{
    const MMRegisteredBlockFiles *binding = context;
    return owned_block_token(binding, binding->create_temp(binding->ops));
}
static int read_block_file(void *context, void *file, MMU32 offset, void *bytes, size_t count)
{
    const MMRegisteredBlockFiles *binding = context;
    return !count || registered_read_at(block_registration(binding, file), offset, bytes, count);
}
static int write_block_file(void *context, void *file, MMU32 offset, const void *bytes, size_t count)
{
    const MMRegisteredBlockFiles *binding = context;
    return !count || registered_write_at(block_registration(binding, file), offset, bytes, count);
}
static int size_block_file(void *context, void *file, MMU32 *bytes)
{
    const MMRegisteredBlockFiles *binding = context;
    const MMRegisteredFile *registered = block_registration(binding, file);
    MMFileOwnerHost host;
    if (!registered)
        return 0;
    host = file_host(registered);
    return mm_file_owner_measure(registered->owner, &host, bytes);
}
static int resize_block_file(void *context, void *file, MMU32 bytes)
{
    const MMRegisteredBlockFiles *binding = context;
    const MMRegisteredFile *registered = block_registration(binding, file);
    MMFileOwnerHost host;
    if (!registered || bytes > 0x7fffffffUL)
        return 0;
    host = file_host(registered);
    return mm_file_owner_resize(registered->owner, &host, (MMI32)bytes);
}
static int get_block_file_flags(void *context, void *file, MMU32 *flags)
{
    const MMRegisteredBlockFiles *binding = context;
    const MMRegisteredFile *registered = block_registration(binding, file);
    MMFileOwnerHost host;
    if (!registered)
        return 0;
    host = file_host(registered);
    enter_file(&host);
    *flags = registered->owner->flags;
    leave_file(&host);
    return 1;
}
static int set_block_file_flags(void *context, void *file, MMU32 flags, MMU32 mask)
{
    const MMRegisteredBlockFiles *binding = context;
    const MMRegisteredFile *registered = block_registration(binding, file);
    return registered && mm_registered_file_set_flags(registered, flags, mask);
}
static MMI32 block_file_error(void *context, void *file)
{
    const MMRegisteredBlockFiles *binding = context;
    const MMRegisteredFile *registered = block_registration(binding, file);
    MMFileOwnerHost host;
    MMI32 level;
    if (!registered)
        return MM_FILE_ERROR_NONE;
    host = file_host(registered);
    enter_file(&host);
    level = registered->owner->error;
    leave_file(&host);
    return level;
}

static void lower_block_file_error(void *context, void *file, MMI32 level)
{
    const MMRegisteredBlockFiles *binding = context;
    const MMRegisteredFile *registered = block_registration(binding, file);
    MMFileOwnerHost host;
    if (!registered)
        return;
    host = file_host(registered);
    enter_file(&host);
    if (registered->owner->error > level)
        registered->owner->error = level;
    leave_file(&host);
}

static void *block_filename(const MMRegisteredBlockFiles *binding, void *name, MMFilenameValue *view)
{
    if (!name || !binding->filename)
        return name;
    binding->filename(name, view);
    return view;
}

static int block_file_matches(void *context, void *file, void *path, int *matches)
{
    const MMRegisteredBlockFiles *binding = context;
    const MMRegisteredFile *registered = block_registration(binding, file);
    MMFilenameValue view;
    if (!registered)
        return 0;
    *matches = mm_file_ops_matches(binding->ops, registered, block_filename(binding, path, &view));
    return 1;
}

static void *create_block_file_near(void *context, void *current, void *path, void *scratch)
{
    const MMRegisteredBlockFiles *binding = context;
    MMFilenameValue input, output;
    void *basis = block_filename(binding, path, &input);
    MMRegisteredFile *file;
    if (!basis)
    {
        const MMRegisteredFile *registered = block_registration(binding, current);
        if (!registered)
            return NULL;
        basis = registered->name;
    }
    file = mm_file_ops_temp(binding->ops, basis, block_filename(binding, scratch, &output));
    return owned_block_token(binding, file);
}

static int replace_block_file(void *context, void *file, void *path)
{
    const MMRegisteredBlockFiles *binding = context;
    MMRegisteredFile *registered = block_registration(binding, file);
    MMFilenameValue view;
    return registered && mm_file_ops_rename_replacing(binding->ops, registered, block_filename(binding, path, &view));
}

static int swap_block_files(void *context, void *fresh, void *old, void *scratch)
{
    const MMRegisteredBlockFiles *binding = context;
    MMRegisteredFile *a = block_registration(binding, fresh);
    MMRegisteredFile *b = block_registration(binding, old);
    MMFilenameValue view;
    return a && b && mm_file_ops_swap(binding->ops, a, b, block_filename(binding, scratch, &view));
}

static void *find_block_file(void *context, void *path)
{
    const MMRegisteredBlockFiles *binding = context;
    MMFilenameValue view;
    return block_token(binding, mm_file_ops_find(binding->ops, block_filename(binding, path, &view)));
}

static void *open_block_file(void *context, void *path, MMU32 flags, int create)
{
    const MMRegisteredBlockFiles *binding = context;
    MMFilenameValue view;
    void *name = block_filename(binding, path, &view);
    MMRegisteredFile *file = create ? mm_file_ops_create(binding->ops, name, flags) :
                                     mm_file_ops_open(binding->ops, name, flags);
    return owned_block_token(binding, file);
}

static int temp_block_file_name(void *context, void *basis, void *scratch)
{
    const MMRegisteredBlockFiles *binding = context;
    MMFilenameValue input, output;
    return mm_file_ops_temp_name(binding->ops, block_filename(binding, basis, &input),
                                 block_filename(binding, scratch, &output));
}

static void *acquire_block_file(void *context, void *path)
{
    const MMRegisteredBlockFiles *binding = context;
    MMFilenameValue view;
    return owned_block_token(binding, mm_file_ops_acquire(binding->ops, block_filename(binding, path, &view)));
}

static void copy_block_file_name(void *context, void *file, void *output)
{
    const MMRegisteredBlockFiles *binding = context;
    const MMRegisteredFile *registered = block_registration(binding, file);
    MMFilenameValue view;
    if (registered)
        mm_file_ops_copy_name(binding->ops, registered, block_filename(binding, output, &view));
}

static int set_block_file_name(void *context, void *file, void *path, void *scratch)
{
    const MMRegisteredBlockFiles *binding = context;
    MMRegisteredFile *registered = block_registration(binding, file);
    MMFilenameValue input, output;
    return registered && mm_file_ops_set_name(binding->ops, registered, block_filename(binding, path, &input),
                                               block_filename(binding, scratch, &output));
}

static void flush_block_file(void *context, void *file)
{
    const MMRegisteredBlockFiles *binding = context;
    const MMRegisteredFile *registered = block_registration(binding, file);
    if (registered)
        mm_registered_file_flush(registered);
}

static void defer_block_file_cleanup(void *context, MMFileCleanup *cleanup)
{
    const MMRegisteredBlockFiles *binding = context;
    mm_file_registry_defer_cleanup(binding->ops->registry, cleanup);
}

MMBlockFileServices mm_registered_block_files(MMRegisteredBlockFiles *binding)
{
    static const MMBlockFileNames names = {block_file_matches, create_block_file_near,
                                          replace_block_file, swap_block_files,
                                          find_block_file, open_block_file, temp_block_file_name,
                                          acquire_block_file, copy_block_file_name, set_block_file_name};
    MMBlockFileServices services = {NULL, retain_block_file, release_block_file, create_block_file,
                                    read_block_file, write_block_file, size_block_file, resize_block_file,
                                    get_block_file_flags, set_block_file_flags,
                                    block_file_error, lower_block_file_error, &names, flush_block_file,
                                    defer_block_file_cleanup};
    services.context = binding;
    if (!binding->create_temp)
        services.create_temp = NULL;
    return services;
}

void *mm_registered_block_file_peer(const MMBlockFileServices *source, const MMBlockFileServices *target, void *file)
{
    const MMRegisteredBlockFiles *from, *to;
    MMRegisteredFile *registration;
    if (!file || !source || !target)
        return NULL;
    if (source == target)
        return file;
    if (source->read != read_block_file || target->read != read_block_file)
        return NULL;
    from = source->context;
    to = target->context;
    if (from->ops->registry != to->ops->registry)
        return NULL;
    registration = block_registration(from, file);
    return to->registration ? mm_registered_file_existing_object(registration) : registration;
}

MMRegisteredFile *mm_file_ops_open(const MMFileOpsHost *h, void *name, MMU32 flags)
{
    MMRegisteredFile *p;
    validate_name(h, name);
    if (flags & MM_FILE_TEMP) assertion(h, MM_FILE_OP_TEMP_OPEN);
    p = mm_file_ops_find(h, name);
    if (p) {
        if (!mm_registered_file_set_flags(p, flags, 0xffffffffUL)) return NULL;
        mm_file_ops_retain(h, p); return p;
    }
    p = h->construct(h->context, name, flags);
    if (!p) goto fail;
    if (!open_owner(p, 0, flags)) { h->destroy(h->context, p); goto fail; }
    validate(h, p); return p;
fail:
    issue(h, MM_FILE_OP_OPEN); return NULL;
}
MMRegisteredFile *mm_file_ops_create(const MMFileOpsHost *h, void *name, MMU32 flags)
{
    MMRegisteredFile *p;
    validate_name(h, name);
    if (mm_file_ops_find(h, name)) { assertion(h, MM_FILE_OP_CREATE_OPEN); return NULL; }
    flags |= MM_FILE_WRITE;
    p = h->construct(h->context, name, flags);
    if (!p) goto fail;
    if (!open_owner(p, 1, flags)) { h->destroy(h->context, p); goto fail; }
    validate(h, p); return p;
fail:
    issue(h, MM_FILE_OP_CREATE); return NULL;
}
int mm_file_ops_temp_name(const MMFileOpsHost *h, void *basis, void *scratch)
{
    if (!basis) return h->temp_name(h->context, scratch);
    validate_name(h, basis);
    h->copy_name(h->context, scratch, basis);
    return h->unique_name(h->context, scratch);
}
MMRegisteredFile *mm_file_ops_temp(const MMFileOpsHost *h, void *basis, void *scratch)
{
    if (mm_file_ops_temp_name(h, basis, scratch))
        return mm_file_ops_create(h, scratch, MM_FILE_TEMP | MM_FILE_WRITE | MM_FILE_DENY_WRITE);
    issue(h, MM_FILE_OP_CREATE); return NULL;
}
int mm_file_ops_swap(const MMFileOpsHost *h, MMRegisteredFile *a, MMRegisteredFile *b, void *scratch)
{
    int result = 0;
    void *an, *bn;
    MMFileOwnerHost ah, bh;
    validate(h, a); validate(h, b);
    if (a == b) { assertion(h, MM_FILE_OP_SWAP_SELF); return 1; }
    ah = file_host(a); bh = file_host(b);
    enter_file(&ah); enter_file(&bh);
    an = a->name; bn = b->name;
    if (h->assertion && !h->same_directory(h->context, an, bn)) assertion(h, MM_FILE_OP_SWAP_DIRECTORY);
    h->copy_name(h->context, scratch, bn);
    if (!h->unique_name(h->context, scratch)) goto done;
    mm_file_owner_close(a->owner, &ah, 0);
    mm_file_owner_close(b->owner, &bh, 0);
    if (!h->rename_name(h->context, an, scratch)) goto reopen;
    if (!h->rename_name(h->context, bn, an)) goto recover_a;
    if (!h->rename_name(h->context, scratch, bn)) {
        if (!h->rename_name(h->context, an, bn)) {
            assertion(h, MM_FILE_OP_RECOVERY);
            h->copy_name(h->context, bn, an); h->copy_name(h->context, an, scratch);
            goto reopen;
        }
recover_a:
        if (!h->rename_name(h->context, scratch, an)) {
            assertion(h, MM_FILE_OP_RECOVERY); h->copy_name(h->context, an, scratch);
        }
        goto reopen;
    }
    h->copy_name(h->context, scratch, an);
    h->copy_name(h->context, an, bn); h->copy_name(h->context, bn, scratch);
    result = 1;
reopen:
    mm_file_owner_open(a->owner, &ah, 0, a->owner->flags);
    mm_file_owner_open(b->owner, &bh, 0, b->owner->flags);
done:
    leave_file(&ah); leave_file(&bh);
    if (!result) issue(h, MM_FILE_OP_SWAP);
    validate(h, a); validate(h, b); return result;
}
int mm_file_ops_rename(const MMFileOpsHost *h, MMRegisteredFile *file, void *name)
{
    const MMFileOwnerHost host = file_host(file);
    int result;
    void *old;
    validate(h, file); validate_name(h, name);
    enter_file(&host); old = file->name;
    if (h->assertion && !h->same_directory(h->context, old, name)) assertion(h, MM_FILE_OP_RENAME_DIRECTORY);
    mm_file_owner_close(file->owner, &host, 0);
    result = h->rename_name(h->context, old, name);
    if (result) h->copy_name(h->context, old, name);
    if (!mm_file_owner_open(file->owner, &host, 0, file->owner->flags)) result = 0;
    leave_file(&host);
    if (!result) issue(h, MM_FILE_OP_RENAME);
    validate(h, file); return result;
}
int mm_file_ops_rename_replacing(const MMFileOpsHost *h, MMRegisteredFile *file, void *name)
{
    if (h->name_status(h->context, name) != MM_FILE_NAME_MISSING) h->delete_name(h->context, name);
    return mm_file_ops_rename(h, file, name);
}
int mm_file_ops_set_name(const MMFileOpsHost *h, MMRegisteredFile *file, void *name, void *scratch)
{
    MMFileOwnerHost host;
    MMRegisteredFile *old = mm_file_ops_find(h, name);
    if (old) {
        if (old == file) return 1;
        if (!mm_file_ops_swap(h, file, old, scratch)) return 0;
        host = file_host(old);
        mm_file_owner_set_temp(old->owner, &host, 1); return 1;
    }
    return mm_file_ops_rename_replacing(h, file, name);
}
void mm_file_ops_clear_marks(const MMFileOpsHost *h)
{
    MMRegisteredFile *p;
    enter_registry(h->registry);
    for (p = mm_file_registry_first(h->registry); p; p = mm_file_registry_next(p)) {
        validate(h, p); mm_registered_file_set_flags(p, 0, MM_FILE_MARK);
    }
    leave_registry(h->registry);
}
void mm_file_ops_close_unmarked(const MMFileOpsHost *h)
{
    MMRegisteredFile *p, *next;
    enter_registry(h->registry);
    for (p = mm_file_registry_first(h->registry); p; p = next) {
        validate(h, p); next = mm_file_registry_next(p);
        if (!(p->owner->flags & MM_FILE_MARK) && p->references->count == 0)
            h->destroy(h->context, p);
    }
    leave_registry(h->registry);
}
void mm_file_ops_shutdown(const MMFileOpsHost *h)
{
    MMRegisteredFile *p;
    enter_registry(h->registry);
    for (p = mm_file_registry_first(h->registry); p; p = mm_file_registry_next(p)) {
        const MMFileOwnerHost host = file_host(p);
        validate(h, p); mm_file_owner_close(p->owner, &host, 1);
    }
    finish_cleanups(h->registry, 1);
    leave_registry(h->registry);
}
