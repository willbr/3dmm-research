/* Block ownership policy converted from Kauai file.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/block_owner.h"
#include "mm/file_owner.h"
#include <string.h>
#define OK MM_DATA_OK
#define BAD MM_DATA_ARGUMENT
int mm_block_file_size(const MMBlockFileServices *files, void *file, MMU32 *bytes)
{
    MMU32 size;
    if (!files || !files->size || !file || !bytes || !files->size(files->context, file, &size) ||
        size > 0x7fffffffUL)
        return 0;
    *bytes = size;
    return 1;
}
int mm_block_file_resize(const MMBlockFileServices *files, void *file, MMU32 bytes)
{
    return files && files->resize && file && bytes <= 0x7fffffffUL && files->resize(files->context, file, bytes);
}

int mm_block_file_get_flags(const MMBlockFileServices *files, void *file, MMU32 *flags)
{
    MMU32 value;
    if (!files || !files->get_flags || !file || !flags || !files->get_flags(files->context, file, &value))
        return 0;
    *flags = value;
    return 1;
}

int mm_block_file_set_flags(const MMBlockFileServices *files, void *file, MMU32 flags, MMU32 mask)
{
    return files && files->set_flags && file && files->set_flags(files->context, file, flags, mask);
}

int mm_block_file_is_temp(const MMBlockFileServices *files, void *file, int *temporary)
{
    MMU32 flags;
    if (!temporary || !mm_block_file_get_flags(files, file, &flags))
        return 0;
    *temporary = (flags & MM_FILE_TEMP) != 0;
    return 1;
}

int mm_block_file_set_temp(const MMBlockFileServices *files, void *file, int temporary)
{
    return mm_block_file_set_flags(files, file, temporary ? MM_FILE_TEMP : 0, MM_FILE_TEMP);
}

MMI32 mm_block_file_error(const MMBlockFileServices *files, void *file)
{
    return files && files->error && file ? files->error(files->context, file) : MM_FILE_ERROR_NONE;
}

void mm_block_file_lower_error(const MMBlockFileServices *files, void *file, MMI32 level)
{
    if (files && files->lower_error && file)
        files->lower_error(files->context, file, level);
}

void *mm_block_file_find(const MMBlockFileServices *files, void *path)
{
    return files && files->names && files->names->find && path ? files->names->find(files->context, path) : NULL;
}

void *mm_block_file_acquire(const MMBlockFileServices *files, void *path)
{
    return files && files->release && files->names && files->names->acquire && path ?
           files->names->acquire(files->context, path) : NULL;
}

void *mm_block_file_open(const MMBlockFileServices *files, void *path, MMU32 flags, int create)
{
    return files && files->release && files->names && files->names->open && path ?
           files->names->open(files->context, path, flags, create) : NULL;
}

int mm_block_file_open_extent(const MMBlockFileServices *files, void *path, MMU32 flags, MMBlockFile *out)
{
    MMBlockFile extent = {0};
    if (!out)
        return 0;
    extent.file = mm_block_file_open(files, path, flags, 0);
    if (!extent.file)
        return 0;
    if (!mm_block_file_size(files, extent.file, &extent.length))
    {
        files->release(files->context, extent.file);
        return 0;
    }
    *out = extent;
    return 1;
}

int mm_block_file_temp_name(const MMBlockFileServices *files, void *basis, void *scratch)
{
    return files && files->names && files->names->temp_name && scratch &&
           files->names->temp_name(files->context, basis, scratch);
}

void mm_block_file_copy_name(const MMBlockFileServices *files, void *file, void *output)
{
    if (files && files->names && files->names->copy_name && file && output)
        files->names->copy_name(files->context, file, output);
}

int mm_block_file_set_name(const MMBlockFileServices *files, void *file, void *path, void *scratch)
{
    return files && files->names && files->names->set_name && file && path && scratch &&
           files->names->set_name(files->context, file, path, scratch);
}

void mm_block_file_flush(const MMBlockFileServices *files, void *file)
{
    if (files && files->flush && file)
        files->flush(files->context, file);
}

void mm_block_file_defer_cleanup(const MMBlockFileServices *files, MMFileCleanup *cleanup)
{
    if (files && files->defer_cleanup)
        files->defer_cleanup(files->context, cleanup);
    else
        cleanup->finish(cleanup->context, 1);
}

static int file_view_valid(const MMBlockFileView *view)
{
    return view && view->files && view->extent.file &&
           mm_range_contains(0x7fffffffUL, view->extent.offset, view->extent.length);
}
static int read_file_view(void *context, MMU32 offset, void *output, size_t count)
{
    const MMBlockFileView *view = context;
    if (offset > view->extent.length || count > view->extent.length - offset || (!output && count))
        return 0;
    return !count || view->files->read(view->files->context, view->extent.file, view->extent.offset + offset,
                                       output, count);
}
static int write_file_view(void *context, MMU32 offset, const void *input, size_t count)
{
    const MMBlockFileView *view = context;
    if (offset > view->extent.length || count > view->extent.length - offset || (!input && count))
        return 0;
    return !count || view->files->write(view->files->context, view->extent.file, view->extent.offset + offset,
                                        input, count);
}
int mm_block_file_reader(MMBlockFileView *view, MMReadStream *out)
{
    if (!out || !file_view_valid(view) || !view->files->read)
        return BAD;
    out->context = view;
    out->length = view->extent.length;
    out->read_at = read_file_view;
    return OK;
}
int mm_block_file_writer(MMBlockFileView *view, MMStorageWriter *out)
{
    if (!out || !file_view_valid(view) || !view->files->write)
        return BAD;
    out->context = view;
    out->length = view->extent.length;
    out->write_at = write_file_view;
    return OK;
}
int mm_block_file_copy(MMBlockFileView *source, MMBlockFileView *destination, const MMStorageAllocator *allocator)
{
    MMReadStream input;
    MMStorageWriter output;
    if (mm_block_file_reader(source, &input) != OK || mm_block_file_writer(destination, &output) != OK)
        return BAD;
    if (input.length != output.length)
        return MM_DATA_WRONG_SIZE;
    return mm_stream_copy(&input, &output, allocator);
}

static int services_valid(const MMHandleServices *h, const MMBlockFileServices *f)
{
    return h && h->allocate && h->release && h->size && h->lock && h->unlock && h->resize && f && f->retain &&
           f->release && f->create_temp && f->read && f->write;
}
int mm_owned_block_check(const MMOwnedBlock *b)
{
    if (!b || !services_valid(b->handles, b->files) || ((b->view.kind == MM_BLOCK_FILE) != (b->file != NULL)) ||
        (b->view.kind != MM_BLOCK_MEMORY && b->view.memory))
        return BAD;
    return mm_block_check(&b->view, 0, b->view.length, 1, NULL);
}
int mm_owned_block_init(MMOwnedBlock *b, const MMHandleServices *h, const MMBlockFileServices *f)
{
    if (!b || !services_valid(h, f))
        return BAD;
    memset(b, 0, sizeof(*b));
    b->handles = h;
    b->files = f;
    return OK;
}
int mm_owned_block_clear(MMOwnedBlock *b)
{
    void *file, *handle;
    if (mm_owned_block_check(b) != OK)
        return BAD;
    file = b->file;
    handle = b->view.memory;
    b->file = NULL;
    memset(&b->view, 0, sizeof(b->view));
    if (file)
        b->files->release(b->files->context, file);
    if (handle)
        b->handles->release(b->handles->context, handle);
    return OK;
}
int mm_owned_block_bind_file(MMOwnedBlock *b, const MMBlockFileServices *files, const MMBlockFile *file, int packed)
{
    MMBlockView view;
    void *token;
    if (!file || !file->file || mm_owned_block_check(b) != OK || !services_valid(b->handles, files))
        return BAD;
    memset(&view, 0, sizeof(view));
    view.kind = MM_BLOCK_FILE;
    view.start = file->offset;
    view.length = file->length;
    view.packed = packed != 0;
    if (mm_block_check(&view, 0, view.length, 1, NULL) != OK)
        return BAD;
    token = file->file;
    files->retain(files->context, token);
    mm_owned_block_clear(b);
    b->files = files;
    b->file = token;
    b->view = view;
    return OK;
}
int mm_owned_block_set_file(MMOwnedBlock *b, const MMBlockFile *file, int packed)
{
    return b ? mm_owned_block_bind_file(b, b->files, file, packed) : BAD;
}
int mm_owned_block_set_handle(MMOwnedBlock *b, void **handle, int packed)
{
    MMU32 bytes;
    void *owned;
    if (!handle || !*handle || mm_owned_block_check(b) != OK)
        return BAD;
    owned = *handle;
    bytes = b->handles->size(b->handles->context, owned);
    if (bytes >= MM_STORAGE_LIMIT)
        return BAD;
    mm_owned_block_clear(b);
    b->view.kind = MM_BLOCK_MEMORY;
    b->view.packed = packed != 0;
    b->view.memory = owned;
    b->view.length = b->view.capacity = bytes;
    *handle = NULL;
    return OK;
}
int mm_owned_block_set_temp_with_files(MMOwnedBlock *b, const MMBlockFileServices *files, MMU32 bytes, int force_file)
{
    void *handle = NULL, *file;
    int packed, result;
    if (mm_owned_block_check(b) != OK || !services_valid(b->handles, files) || bytes >= MM_STORAGE_LIMIT)
        return BAD;
    packed = b->view.packed;
    if (!force_file && bytes < 0x00800000UL && b->handles->allocate(b->handles->context, bytes, &handle))
    {
        result = mm_owned_block_set_handle(b, &handle, packed);
        if (result == OK)
            b->files = files;
        else
            b->handles->release(b->handles->context, handle);
        return result;
    }
    file = files->create_temp(files->context);
    if (!file)
        return MM_DATA_MEMORY;
    mm_owned_block_clear(b);
    b->files = files;
    b->view.kind = MM_BLOCK_FILE;
    b->view.packed = packed;
    b->view.length = bytes;
    b->file = file;
    return OK;
}
int mm_owned_block_set_temp(MMOwnedBlock *b, MMU32 bytes, int force_file)
{
    return b ? mm_owned_block_set_temp_with_files(b, b->files, bytes, force_file) : BAD;
}
static int read_file(void *context, MMU32 offset, void *output, size_t n)
{
    MMOwnedBlock *b = (MMOwnedBlock *)context;
    return b->files->read(b->files->context, b->file, offset, output, n);
}
static int write_file(void *context, MMU32 offset, const void *input, size_t n)
{
    MMOwnedBlock *b = (MMOwnedBlock *)context;
    return b->files->write(b->files->context, b->file, offset, input, n);
}
int mm_owned_block_io(MMOwnedBlock *b, MMBlockIO *out)
{
    MMBlockIO io;
    if (!out || mm_owned_block_check(b) != OK)
        return BAD;
    memset(&io, 0, sizeof(io));
    io.view = b->view;
    io.handles = b->handles;
    io.context = b;
    io.read_file = read_file;
    io.write_file = write_file;
    *out = io;
    return OK;
}
int mm_owned_block_stored_stream(MMOwnedBlock *b, MMBlockIO *io, MMReadStream *stream)
{
    int result;
    if (!stream)
        return BAD;
    result = mm_owned_block_io(b, io);
    if (result != OK)
        return result;
    io->view.packed = 0;
    return mm_block_io_stream(io, stream);
}
int mm_owned_block_materialize(MMOwnedBlock *b, int packed_ok, MMBlockFile *out)
{
    MMBlockFile file;
    MMOwnedBlock target;
    MMBlockIO source, destination;
    int result;
    if (!out || mm_owned_block_check(b) != OK)
        return BAD;
    if (b->view.packed && !packed_ok)
        return MM_DATA_PACKED;
    memset(&file, 0, sizeof(file));
    if (b->view.kind == MM_BLOCK_FILE)
    {
        file.file = b->file;
        file.offset = b->view.start;
        file.length = b->view.length;
        b->files->retain(b->files->context, file.file);
        *out = file;
        return OK;
    }
    if (b->view.kind == MM_BLOCK_MEMORY && b->view.length)
    {
        file.file = b->files->create_temp(b->files->context);
        if (!file.file)
            return MM_DATA_MEMORY;
        file.length = b->view.length;
        mm_owned_block_init(&target, b->handles, b->files);
        target.file = file.file;
        target.view.kind = MM_BLOCK_FILE;
        target.view.length = file.length;
        mm_owned_block_io(b, &source);
        mm_owned_block_io(&target, &destination);
        result = mm_block_copy(&source, &destination, 1, NULL);
        if (result != OK)
        {
            mm_owned_block_clear(&target);
            return result;
        }
        /* Transfer the creation reference to the caller, leaving b untouched. */
    }
    *out = file;
    return OK;
}
int mm_owned_block_take_handle(MMOwnedBlock *b, int packed_ok, void **out, int *shrink_failed)
{
    MMBlockIO io;
    int result;
    if (mm_owned_block_io(b, &io) != OK)
        return BAD;
    result = mm_block_take_handle(&io, packed_ok, out, shrink_failed);
    if (result == OK)
        b->view = io.view;
    return result;
}
typedef struct CodeContext
{
    MMOwnedBlock *owner;
    void *context;
    MMBlockTransform code;
} CodeContext;
static int read_handle(void *context, void **handle)
{
    CodeContext *call = (CodeContext *)context;
    MMBlockIO io;
    mm_owned_block_io(call->owner, &io);
    return mm_block_read_handle(&io, 0, io.view.length, 1, handle) == OK;
}
static int transform(void *context, void **handle)
{
    CodeContext *call = (CodeContext *)context;
    return call->code(call->context, handle);
}
static void release_handle(void *context, void *handle)
{
    CodeContext *call = (CodeContext *)context;
    call->owner->handles->release(call->owner->handles->context, handle);
}
static MMU32 handle_size(void *context, void *handle)
{
    CodeContext *call = (CodeContext *)context;
    return call->owner->handles->size(call->owner->handles->context, handle);
}
int mm_owned_block_code(MMOwnedBlock *b, int pack, void *context, MMBlockTransform code,
                              int *shrink_failed)
{
    CodeContext call;
    MMBlockDecoder codec;
    int result;
    void *prior_file;
    if (mm_owned_block_check(b) != OK)
        return BAD;
    if (!pack && !code)
    {
        code = b->handles->decode;
        context = b->handles->context;
    }
    if (!code)
        return BAD;
    call.owner = b;
    call.context = context;
    call.code = code;
    codec.context = &call;
    codec.read_file = read_handle;
    codec.decode = transform;
    codec.release = release_handle;
    codec.size = handle_size;
    prior_file = b->file;
    if (shrink_failed)
        *shrink_failed = 0;
    result = pack ? mm_block_pack(&b->view, &codec, b->handles, shrink_failed)
                  : mm_block_unpack(&b->view, &codec);
    if (prior_file && b->view.kind == MM_BLOCK_MEMORY)
    {
        b->file = NULL;
        b->files->release(b->files->context, prior_file);
    }
    return result;
}

int mm_owned_block_decoded_stream(MMOwnedBlock *b, void *context, MMBlockTransform decode,
                                  MMBlockIO *io, MMReadStream *stream)
{
    int result = mm_owned_block_code(b, 0, context, decode, NULL);
    if (result == OK)
        result = mm_owned_block_io(b, io);
    if (result == OK)
        result = mm_block_io_stream(io, stream);
    return result;
}
