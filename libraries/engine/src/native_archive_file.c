#include "mm/native_archive_file.h"
#include "mm/chunk_copy.h"
#include "mm/file_owner.h"
#include "mm/filename_path.h"
#include "mm/native_diagnostics.h"
#include "mm/native_named_file.h"
#include "mm/native_runtime.h"
#include "mm/native_text.h"
#include "mm/private_archive_cache.h"
#include "mm/script_opcodes.h"
#include "mm/string_ops.h"
#include <stdlib.h>
#include <string.h>

struct MMNativeArchiveFile
{
    void *handle;
    MMNativeMutex *mutex;
    size_t references;
    MMU32 flags;
};

static int archive_filename_value(const char *path, const MMFilenameValue *filename, const MMFilenamePathHost *host)
{
    MMNativeFilename storage;
    const MMFilenameValue input = mm_native_filename_view(&storage);
    if (!path)
        return 0;
    mm_string_from_ansi(&input.path, mm_native_text_host(), path, strlen(path));
    return mm_filename_build(filename, host, &input.path, MM_FILENAME_NIL);
}

int mm_native_archive_filename(const char *path, MMNativePathChar *full, const MMStringValue *leaf)
{
    MMNativeFilename storage;
    const MMFilenameValue filename = mm_native_filename_view(&storage);
    const MMFilenamePathHost host = mm_native_filename_path_host();
    if (!archive_filename_value(path, &filename, &host))
        return 0;
    if (full)
        memcpy(full, mm_native_filename_path(&filename),
               ((size_t)mm_string_value_count(&filename.path) + 1) * sizeof(*full));
    if (leaf)
        mm_filename_get_leaf(&filename, &host.value, leaf);
    return 1;
}

int mm_native_archive_legacy_path(const char *path, size_t length, int ansi, const MMTextHost *text, char *out)
{
    unsigned short units[MM_STRING_MAX], round_trip[MM_STRING_MAX];
    size_t count, bytes;
    int status;
    if (!path || !length || memchr(path, 0, length))
        return MM_ARCHIVE_PATH_EMPTY;
    if (!ansi)
    {
        if (length > MM_STRING_MAX)
            return MM_ARCHIVE_PATH_TOO_LONG;
        memcpy(out, path, length);
        out[length] = 0;
        return MM_ARCHIVE_PATH_OK;
    }

    status = mm_text_read_utf8(path, length, units, MM_STRING_MAX, &count);
    if (status != 1)
        return status < 0 ? MM_ARCHIVE_PATH_TOO_LONG : MM_ARCHIVE_PATH_BAD_UTF8;
    bytes = mm_text_ansi_from_units(text, units, count, NULL, 0, 0);
    if (bytes > MM_STRING_MAX)
        return MM_ARCHIVE_PATH_TOO_LONG;
    if (!bytes || mm_text_ansi_from_units(text, units, count, out, bytes, 0) != bytes)
        return MM_ARCHIVE_PATH_ENCODE;
    if (mm_text_utf16(text, out, bytes, MM_TEXT_WINDOWS, round_trip, MM_STRING_MAX) != count ||
        memcmp(units, round_trip, count * sizeof(*units)))
        return MM_ARCHIVE_PATH_LOSSY;
    out[bytes] = 0;
    return MM_ARCHIVE_PATH_OK;
}

static int seek_extent(MMNativeArchiveFile *file, MMU32 offset, size_t bytes)
{
    return offset <= 0x7fffffffUL && bytes <= 0x7fffffffUL - offset && mm_native_file_seek(file->handle, offset);
}

static int read_at(void *p, MMU32 offset, void *data, size_t bytes)
{
    MMNativeArchiveFile *file = p;
    int ok;
    if (!bytes)
        return 1;
    if (mm_native_mutex_enter(file->mutex))
        return 0;
    ok = seek_extent(file, offset, bytes) && mm_native_file_read(file->handle, data, (MMU32)bytes);
    mm_native_mutex_leave(file->mutex);
    return ok;
}

static int read_block(void *context, void *p, MMU32 offset, void *data, size_t bytes)
{
    (void)context;
    return read_at(p, offset, data, bytes);
}

static int write_block(void *context, void *p, MMU32 offset, const void *data, size_t bytes)
{
    MMNativeArchiveFile *file = p;
    int ok;
    (void)context;
    if (!bytes)
        return 1;
    if (mm_native_mutex_enter(file->mutex))
        return 0;
    /* A directory commit publishes the prefix at offset zero. Flush it before
     * returning success so the staged archive can be reopened. */
    ok = seek_extent(file, offset, bytes) && mm_native_file_write(file->handle, data, (MMU32)bytes) &&
         (offset || mm_native_file_flush(file->handle));
    mm_native_mutex_leave(file->mutex);
    return ok;
}

static int size_block(void *context, void *p, MMU32 *bytes)
{
    MMNativeArchiveFile *file = p;
    int ok;
    (void)context;
    if (mm_native_mutex_enter(file->mutex))
        return 0;
    ok = mm_native_file_size(file->handle, bytes);
    mm_native_mutex_leave(file->mutex);
    return ok;
}

int mm_native_archive_file_stream(MMNativeArchiveFile *file, MMReadStream *out)
{
    MMU32 bytes;
    if (!out || !mm_block_file_size(mm_native_archive_file_blocks(), file, &bytes))
        return 0;
    out->context = file;
    out->length = bytes;
    out->read_at = read_at;
    return 1;
}

static int resize_block(void *context, void *p, MMU32 bytes)
{
    MMNativeArchiveFile *file = p;
    int ok;
    (void)context;
    if (mm_native_mutex_enter(file->mutex))
        return 0;
    ok = mm_native_file_resize(file->handle, bytes);
    mm_native_mutex_leave(file->mutex);
    return ok;
}

static void retain(void *context, void *p)
{
    MMNativeArchiveFile *file = p;
    (void)context;
    mm_native_mutex_enter(file->mutex);
    ++file->references;
    mm_native_mutex_leave(file->mutex);
}

void mm_native_archive_file_release(MMNativeArchiveFile *file)
{
    int close;
    if (!file)
        return;
    mm_native_mutex_enter(file->mutex);
    close = --file->references == 0;
    mm_native_mutex_leave(file->mutex);
    if (close)
    {
        mm_native_file_close(file->handle);
        mm_native_mutex_destroy(file->mutex);
        free(file);
    }
}

static void release_block(void *context, void *p)
{
    (void)context;
    mm_native_archive_file_release(p);
}

static MMNativeArchiveFile *allocate_file(MMU32 flags)
{
    MMNativeArchiveFile *file = malloc(sizeof(*file));
    if (!file)
        return NULL;
    file->mutex = mm_native_mutex_create(NULL);
    if (!file->mutex)
    {
        free(file);
        return NULL;
    }
    file->handle = NULL;
    file->references = 1;
    file->flags = flags;
    return file;
}

static void *create_temporary(void *context)
{
    MMNativeArchiveFile *file = allocate_file(MM_FILE_PERMISSIONS | MM_FILE_TEMP);
    (void)context;
    if (!file)
        return NULL;
    file->handle = mm_native_file_temporary();
    if (file->handle)
        return file;
    mm_native_archive_file_release(file);
    return NULL;
}

static int get_file_flags(void *context, void *p, MMU32 *flags)
{
    const MMNativeArchiveFile *file = p;
    (void)context;
    *flags = file->flags;
    return 1;
}

const MMBlockFileServices *mm_native_archive_file_blocks(void)
{
    static const MMBlockFileServices blocks = {NULL, retain, release_block, create_temporary, read_block, write_block,
                                               size_block, resize_block, get_file_flags, NULL,
                                               NULL, NULL, NULL, NULL, NULL};
    return &blocks;
}

static const MMChunkOwnerFileIO private_files = {0};

static MMNativeArchiveFile *open_file(const void *path, int utf8, int mode, int *result)
{
    MMNativeOpenOptions options;
    MMNativeArchiveFile *file;
    if (result)
        *result = MM_NATIVE_FILE_OPEN_INVALID_PATH;
    if (!path)
        return NULL;
    mm_native_open_options_init(&options);
    options.write = mode != MM_PRIVATE_ARCHIVE_READ;
    options.deny_read = utf8 && options.write;
    file = allocate_file(MM_FILE_DENY_WRITE | (options.write ? MM_FILE_WRITE : 0) |
                         (options.deny_read ? MM_FILE_DENY_READ : 0));
    if (!file)
    {
        if (result)
            *result = MM_NATIVE_FILE_OPEN_MEMORY;
        return NULL;
    }
    if (mode == MM_PRIVATE_ARCHIVE_CREATE)
        options.creation = MM_NATIVE_CREATE_ALWAYS;
    file->handle = utf8 ? mm_native_file_open_utf8_result(path, &options, result) : mm_native_file_open(path, &options);
    if (file->handle)
        return file;
    mm_native_archive_file_release(file);
    return NULL;
}

MMNativeArchiveFile *mm_native_archive_file_open(const MMNativePathChar *path)
{
    return open_file(path, 0, MM_PRIVATE_ARCHIVE_READ, NULL);
}

void mm_native_archive_source_clear(MMNativeArchiveSource *source)
{
    if (!source)
        return;
    mm_chunk_index_close(source->index);
    mm_native_archive_file_release(source->file);
    memset(source, 0, sizeof(*source));
}

static int open_source(MMNativeArchiveSource *source, MMNativeArchiveFile *file, int expanded, MMU32 max_name_bytes)
{
    const unsigned short order = 1;
    MMChunkPolicy policy = {0};
    MMNativeArchiveSource opened = {0};
    int status = MM_ARCHIVE_INVALID_PAYLOAD;
    policy.expanded_runtime = expanded;
    policy.native_big_endian = *(const unsigned char *)&order == 0;
    policy.max_name_bytes = max_name_bytes;
    opened.file = file;
    if (mm_native_archive_file_stream(opened.file, &opened.stream))
        status = mm_archive_read_index(&opened.stream, &policy, &opened.index);
    if (status == MM_ARCHIVE_READ_OK)
    {
        mm_native_archive_source_clear(source);
        *source = opened;
    }
    else
        mm_native_archive_source_clear(&opened);
    return status;
}

int mm_native_archive_source_open(MMNativeArchiveSource *source, const MMNativePathChar *path,
                                  int expanded, MMU32 max_name_bytes)
{
    return source ? open_source(source, mm_native_archive_file_open(path), expanded, max_name_bytes) :
                    MM_ARCHIVE_INVALID_PAYLOAD;
}

int mm_native_archive_source_reader(const MMNativeArchiveSource *source, const MMArchiveReaderOptions *options,
                                    MMArchiveReader **out)
{
    return source ? mm_archive_reader_open_wire(source->index, &source->stream, options, out) :
                    MM_ARCHIVE_INVALID_PAYLOAD;
}

static MMResourceCache *source_cache(const MMNativeArchiveSource *source, MMArchiveReader *reader,
                                    MMI32 budget, const MMResourceServices *profile,
                                    const MMStorageAllocator *owner, const MMStorageAllocator *storage)
{
    MMResourceSource wire = {0};
    MMResourceServices services;
    if (!source || !source->index || !source->file || !profile)
        return NULL;
    wire.index = source->index;
    wire.backing = source->file;
    wire.wire_reader = reader;
    services = *profile;
    if (!services.handles)
        services.handles = mm_chunk_handle_services();
    services.block_files = mm_native_archive_file_blocks();
    return mm_resource_cache_create(&wire, budget, &services, owner, storage);
}

MMResourceCache *mm_native_archive_source_cache(const MMNativeArchiveSource *source, MMI32 budget,
                                                 const MMResourceServices *profile,
                                                 const MMStorageAllocator *owner, const MMStorageAllocator *storage)
{
    MMArchiveReader *reader = NULL;
    MMArchiveReaderOptions options = {0};
    MMResourceCache *cache;
    if (!profile)
        return NULL;
    options.max_packed_bytes = options.max_string_bytes = MM_STORAGE_LIMIT;
    options.encoding = MM_TEXT_WINDOWS;
    if (profile->copy)
    {
        options.encoding = profile->copy->titles.encoding;
        options.context = profile->copy->titles.context;
        options.legacy_name = profile->copy->legacy_name;
    }
    if (mm_native_archive_source_reader(source, &options, &reader) != MM_ARCHIVE_READ_OK)
        return NULL;
    cache = source_cache(source, reader, budget, profile, owner, storage);
    mm_archive_reader_close(reader);
    return cache;
}

MMResourceCache *mm_native_archive_open_cache(const MMNativeArchiveCacheProfile *profile, MMFilenameValue *name,
                                              int media, MMI32 budget)
{
    MMNativeArchiveSource source = {0};
    const MMNativePathChar *path = mm_native_filename_path(name);
    MMResourceCache *cache = NULL;
    if (!profile || !path)
        return NULL;
    if (profile->live)
    {
        const int prefer_working = media ||
            (mm_native_volume_kinds(path) & (MM_NATIVE_VOLUME_FLOPPY | MM_NATIVE_VOLUME_CD | MM_NATIVE_VOLUME_REMOVABLE));
        int selected;
        cache = mm_shared_archive_cache_open(profile->live, name, prefer_working, budget, &selected, NULL);
        if (selected)
            return cache;
    }
    if (profile->stored &&
        mm_native_archive_source_open(&source, path, profile->expanded, profile->max_name_bytes) == MM_ARCHIVE_READ_OK)
    {
        const MMResourceTypedHost *typed = profile->stored->typed;
        cache = mm_native_archive_source_cache(&source, budget, profile->stored, typed ? typed->owner : NULL,
                                               typed ? typed->storage : NULL);
    }
    mm_native_archive_source_clear(&source);
    return cache;
}

void mm_native_archive_input_close(MMNativeArchiveInput *input)
{
    mm_archive_reader_close(input->reader);
    if (input->live)
        mm_resource_cache_release(input->live);
    mm_native_archive_source_clear(&input->stored);
    memset(input, 0, sizeof(*input));
}

static int finish_input(MMNativeArchiveInput *input, MMNativeArchiveInput *next, int mode, int status)
{
    if (status == MM_ARCHIVE_READ_OK)
    {
        next->mode = mode;
        mm_native_archive_input_close(input);
        *input = *next;
    }
    else
        mm_native_archive_input_close(next);
    return status;
}

static int open_stored_input(MMNativeArchiveInput *next, const char *path, int expanded,
                              MMU32 max_name_bytes, const MMArchiveReaderOptions *options)
{
    int status, file_result;
    MMNativeArchiveFile *file = open_file(path, 1, MM_PRIVATE_ARCHIVE_READ, &file_result);
    if (!file)
    {
        switch (file_result)
        {
        case MM_NATIVE_FILE_OPEN_INVALID_PATH: return MM_ARCHIVE_INVALID_PATH;
        case MM_NATIVE_FILE_OPEN_ENCODING: return MM_ARCHIVE_INVALID_PATH_ENCODING;
        case MM_NATIVE_FILE_OPEN_MEMORY: return MM_ARCHIVE_MEMORY;
        default: return MM_ARCHIVE_INVALID_PAYLOAD;
        }
    }
    status = open_source(&next->stored, file, expanded, max_name_bytes);
    return status == MM_ARCHIVE_READ_OK ? mm_native_archive_source_reader(&next->stored, options, &next->reader) : status;
}

static int open_live_input(MMNativeArchiveInput *input, const MMNativeArchiveOpenOptions *options,
                           MMChunkEntry *failed_parent)
{
    int status;
    if (!input->live)
        return MM_ARCHIVE_INVALID_PAYLOAD;
    status = mm_archive_reader_open_owner(input->live_reader, options->reader, &input->reader);
    if (status == MM_ARCHIVE_INVALID_PAYLOAD)
        return MM_ARCHIVE_INVALID_LIVE_INDEX;
    if (status != MM_ARCHIVE_READ_OK || !options->check_live_links)
        return status;
    switch (mm_archive_reader_catalog(input->reader, NULL, NULL, NULL, failed_parent))
    {
    case MM_ARCHIVE_CATALOG_OK: return MM_ARCHIVE_READ_OK;
    case MM_ARCHIVE_CATALOG_CHILD: return MM_ARCHIVE_INVALID_LIVE_CHILD;
    case MM_ARCHIVE_CATALOG_MEMORY: return MM_ARCHIVE_MEMORY;
    default: return MM_ARCHIVE_INVALID_LIVE_INDEX;
    }
}

static int open_stored_path(MMNativeArchiveInput *input, const char *path, size_t bytes,
                             const MMNativeArchiveOpenOptions *options)
{
    char *terminated = malloc(bytes + 1);
    int status;
    if (!terminated)
        return MM_ARCHIVE_MEMORY;
    memcpy(terminated, path, bytes);
    terminated[bytes] = 0;
    status = open_stored_input(input, terminated, options->expanded, options->max_name_bytes, options->reader);
    free(terminated);
    return status;
}

static void lookup_live_archive(MMNativeArchiveLookup *request)
{
    if (request->services)
        request->cache = mm_shared_archive_cache_open(request->services, request->name, 0, 0,
                                                     &request->selected, &request->reader);
}

static int lookup_counted_live(MMNativeArchiveInput *input, const char *path, size_t bytes,
                               const MMNativeArchivePathHost *host, int *selected)
{
    char legacy_path[MM_STRING_MAX + 1];
    MMNativeFilename storage;
    MMFilenameValue filename = mm_native_filename_view(&storage);
    const MMFilenamePathHost paths = mm_native_filename_path_host();
    MMNativeArchiveLookup request = {0};
    int status = MM_ARCHIVE_READ_OK;
    if (!host || (!host->invoke && !host->live) ||
        mm_native_archive_legacy_path(path, bytes, host->ansi, host->text, legacy_path) != MM_ARCHIVE_PATH_OK)
        return status;
    if (archive_filename_value(legacy_path, &filename, &paths))
    {
        request.name = &filename;
        request.services = host->live;
        if (host->invoke)
            status = host->invoke(host->context, lookup_live_archive, &request);
        else
            lookup_live_archive(&request);
        input->live = request.cache;
        input->live_reader = request.reader;
        *selected = request.selected;
    }
    if (status == MM_ARCHIVE_READ_OK && !*selected)
        mm_native_diagnostics_clear_assertion();
    return status;
}

int mm_native_archive_input_open_path(MMNativeArchiveInput *input, const char *path, size_t bytes,
                                      const MMNativeArchiveOpenOptions *options, const MMNativeArchivePathHost *host,
                                      MMChunkEntry *failed_parent)
{
    MMNativeArchiveInput next = {0};
    int selected = 0, status = MM_ARCHIVE_READ_OK;
    if (!input || !options || !options->reader)
        return MM_ARCHIVE_INVALID_PAYLOAD;
    if (!path || !bytes || bytes == (size_t)-1 || memchr(path, 0, bytes))
        return MM_ARCHIVE_PATH_ARGUMENT;
    if (options->mode != MM_NATIVE_ARCHIVE_STORED)
        status = lookup_counted_live(&next, path, bytes, host, &selected);
    if (status == MM_ARCHIVE_READ_OK)
    {
        if (selected)
            status = open_live_input(&next, options, failed_parent);
        else
        {
            mm_native_archive_input_close(&next);
            status = open_stored_path(&next, path, bytes, options);
        }
    }
    if (status == MM_ARCHIVE_READ_OK && options->reader->accept && !options->reader->accept(options->reader->context))
        status = MM_ARCHIVE_READER_REJECTED;
    return finish_input(input, &next, options->mode, status);
}

int mm_native_archive_input_open_utf8(MMNativeArchiveInput *input, const char *path, int expanded, MMU32 max_name_bytes,
                                      const MMArchiveReaderOptions *options)
{
    MMNativeArchiveInput next = {0};
    int status;
    if (!input || !options)
        return MM_ARCHIVE_INVALID_PAYLOAD;
    status = open_stored_input(&next, path, expanded, max_name_bytes, options);
    return finish_input(input, &next, MM_NATIVE_ARCHIVE_STORED, status);
}

int mm_native_archive_preview_open_path(MMNativeArchiveInput *input, const char *path, size_t path_bytes,
                                        int expanded, MMU32 max_name_bytes,
                                        const MMArchiveReaderOptions *options)
{
    MMNativeArchiveOpenOptions open_options;
    MMArchiveReaderOptions defaults;
    open_options.reader = options;
    open_options.max_name_bytes = max_name_bytes;
    open_options.mode = MM_NATIVE_ARCHIVE_PREVIEW;
    open_options.expanded = expanded;
    open_options.check_live_links = 0;
    if (options && !options->encoding)
    {
        const unsigned short order = 1;
        const int encoding = *(const unsigned char *)&order ? MM_TEXT_UTF16_LE : MM_TEXT_UTF16_BE;
        const MMPrivateArchiveProfile profile = mm_native_archive_profile(encoding, encoding, expanded, 0);
        defaults = *options;
        defaults.encoding = profile.encoding;
        defaults.convert = profile.convert;
        open_options.reader = &defaults;
    }
    return mm_native_archive_input_open_path(input, path, path_bytes, &open_options, NULL, NULL);
}

MMMovieSessionGraph mm_native_archive_input_graph(const MMNativeArchiveInput *input)
{
    return input->live ? mm_movie_owner_graph(input->live_reader) : mm_archive_reader_graph(input->reader);
}

static const MMResourceCopyServices *preview_name_codec(void);

MMResourceCache *mm_native_archive_input_cache(const MMNativeArchiveInput *input, MMI32 budget,
                                               const MMResourceServices *profile)
{
    const MMResourceTypedHost *host = profile ? profile->typed : NULL;
    MMResourceServices services;
    if (input->live)
        return mm_resource_cache_typed_sibling(input->live, budget);
    if (!input->reader || input->mode == MM_NATIVE_ARCHIVE_STORED)
        return NULL;
    if (profile && !profile->copy)
    {
        services = *profile;
        services.copy = preview_name_codec();
        profile = &services;
    }
    return source_cache(&input->stored, input->reader, budget, profile,
                        host ? host->owner : NULL, host ? host->storage : NULL);
}

static size_t convert_ansi(void *context, const void *input, size_t bytes, int encoding, void *out, size_t capacity)
{
    (void)context;
    return mm_text_ansi(mm_native_text_host(), input, bytes, encoding, capacity ? out : NULL, capacity);
}

static size_t convert_utf16(void *context, const void *input, size_t bytes, int encoding, void *out, size_t capacity)
{
    (void)context;
    return mm_text_utf16(mm_native_text_host(), input, bytes, encoding, capacity ? out : NULL, capacity);
}

static int name_mac(void *context, const char *name, void *out, MMU32 capacity, MMU32 *written)
{
    (void)context;
    return mm_string_wire_encode_ansi(NULL, MM_TEXT_MAC, name, out, capacity, written);
}

static int name_windows(void *context, const char *name, void *out, MMU32 capacity, MMU32 *written)
{
    (void)context;
    return mm_string_wire_encode_ansi(NULL, MM_TEXT_WINDOWS, name, out, capacity, written);
}

static MMI32 convert_preview_name(void *context, const void *input, MMU32 bytes, int encoding,
                                 void *out, MMU32 capacity)
{
    return (MMI32)convert_ansi(context, input, bytes, encoding, out, capacity);
}

static const MMResourceCopyServices *preview_name_codec(void)
{
    static const MMResourceCopyServices codec = {
        NULL, {NULL, MM_TEXT_WINDOWS, 0, convert_preview_name, NULL, NULL, NULL}, name_windows, 1, 0
    };
    return &codec;
}

static int name_utf16_be(void *context, const char *name, void *out, MMU32 capacity, MMU32 *written)
{
    (void)context;
    return mm_string_wire_encode_ansi(mm_native_text_host(), MM_TEXT_UTF16_BE, name, out, capacity, written);
}

static int name_utf16_le(void *context, const char *name, void *out, MMU32 capacity, MMU32 *written)
{
    (void)context;
    return mm_string_wire_encode_ansi(mm_native_text_host(), MM_TEXT_UTF16_LE, name, out, capacity, written);
}

MMPrivateArchiveProfile mm_native_archive_profile(int encoding, int swapped_unicode, int expanded, int trash_unused)
{
    static const struct
    {
        int encoding;
        unsigned unit;
        MMChunkLegacyName name;
        MMStringConvert convert;
    } codecs[] = {
        {MM_TEXT_MAC, 1, name_mac, convert_ansi},
        {MM_TEXT_WINDOWS, 1, name_windows, convert_ansi},
        {MM_TEXT_UTF16_BE, 2, name_utf16_be, convert_utf16},
        {MM_TEXT_UTF16_LE, 2, name_utf16_le, convert_utf16}
    };
    MMPrivateArchiveProfile profile = {0};
    size_t i;
    for (i = 0; i < sizeof(codecs) / sizeof(*codecs); ++i)
    {
        if (codecs[i].encoding == encoding)
        {
            profile.unit = codecs[i].unit;
            profile.encoding = encoding;
            profile.swapped_unicode_encoding = swapped_unicode;
            profile.expanded = expanded;
            profile.trash_unused = trash_unused;
            profile.legacy_name = codecs[i].name;
            profile.convert = codecs[i].convert;
            break;
        }
    }
    return profile;
}

MMPrivateArchiveProfile mm_native_archive_platform_profile(int mac, int wide, int expanded, int trash_unused)
{
    const int encoding = mac ? (wide ? MM_TEXT_UTF16_BE : MM_TEXT_MAC) :
                               (wide ? MM_TEXT_UTF16_LE : MM_TEXT_WINDOWS);
    return mm_native_archive_profile(encoding, mac ? MM_TEXT_UTF16_LE : MM_TEXT_UTF16_BE, expanded, trash_unused);
}

static void invalidate_chunk_number(MMU32 *number)
{
    if (number)
        memset(number, 0xa3, sizeof(*number));
}

MMChunkArchiveProfile mm_native_chunk_archive_profile(const MMChunkPayloadServices *payloads, int encoding,
                                                     int expanded, int debug)
{
    const MMPrivateArchiveProfile text = mm_native_archive_profile(encoding, encoding, expanded, debug);
    MMChunkArchiveProfile profile = {0};
    profile.expanded = expanded;
    profile.payloads = payloads;
    profile.max_name_bytes = 2 + (MM_STRING_MAX + 2) * 2;
    profile.index.legacy_name = text.legacy_name;
    profile.index.trash_unused = debug;
    profile.write.max_references = expanded ? MM_STORAGE_LIMIT : 65535;
    profile.write.system = encoding;
    profile.write.scan_all_references = debug;
    profile.write.invalidate_number = debug ? invalidate_chunk_number : NULL;
    return profile;
}

static MMI32 convert_archive_title(void *context, const void *input, MMU32 bytes, int encoding,
                                  void *output, MMU32 capacity)
{
    const MMPrivateArchiveProfile *profile = context;
    return (MMI32)profile->convert(NULL, input, bytes, encoding, output, capacity);
}

MMChunkTitleIO mm_native_archive_title_codec(const MMPrivateArchiveProfile *profile)
{
    MMChunkTitleIO codec = {0};
    codec.context = (void *)profile;
    codec.encoding = profile->encoding;
    codec.swapped_unicode_encoding = profile->swapped_unicode_encoding;
    if (profile->convert)
        codec.convert = convert_archive_title;
    return codec;
}

MMScriptHost mm_native_archive_script_host(const MMPrivateArchiveProfile *profile)
{
    MMScriptHost host = {0};
    host.encoding = profile->encoding;
    host.unit_bytes = profile->unit;
    host.convert = profile->convert;
    return host;
}

typedef struct ChunkyListing
{
    const MMPrivateArchiveProfile *profile;
    const MMNativeChunkyListing *output;
} ChunkyListing;

static void listing_text(const ChunkyListing *listing, const void *text, size_t count,
                          unsigned unit, int end_line, int diagnostic)
{
    const MMNativeChunkyListing *output = listing->output;
    const unsigned native_unit = listing->profile->unit;
    unsigned short line[MM_CHUNKY_LISTING_LINE_LIMIT + 1];
    size_t i;
    if (count > MM_CHUNKY_LISTING_LINE_LIMIT)
        count = MM_CHUNKY_LISTING_LINE_LIMIT;
    if (unit == native_unit)
    {
        if (count)
            memcpy(line, text, count * unit);
    }
    else
        for (i = 0; i < count; ++i)
            line[i] = ((const unsigned char *)text)[i];
    memset((unsigned char *)line + count * native_unit, 0, native_unit);
    if (diagnostic)
    {
        if (output->diagnostic)
            output->diagnostic(output->context, line);
    }
    else
        output->write(output->context, line, end_line);
}

static void listing_line(void *context, const void *text, size_t count, unsigned unit)
{
    listing_text(context, text, count, unit, 1, 0);
}

static void listing_script(void *context, const void *text, MMU32 count, int end_line)
{
    const ChunkyListing *listing = context;
    listing_text(listing, text, count, listing->profile->unit, end_line, 0);
}

static void listing_error(const ChunkyListing *listing, const char *message)
{
    if (message)
        listing_text(listing, message, strlen(message), 1, 1, 1);
}

static void listing_script_error(void *context, const char *message)
{
    listing_error(context, message);
    listing_error(context, "Dumping script failed");
}

static void listing_issue(void *context, MMChunkyDecompileIssue issue)
{
    const ChunkyListing *listing = context;
    if (issue == MM_CHUNKY_DECOMPILE_PAYLOAD)
        listing_error(listing, "Dumping chunk failed");
    else if (listing->output->issue)
        listing->output->issue(listing->output->context, issue);
}

static void listing_bad_name(void *context)
{
    listing_issue(context, MM_CHUNKY_DECOMPILE_NAME);
}

static size_t listing_convert(void *context, const void *input, size_t bytes, int encoding,
                               void *output, size_t capacity)
{
    const ChunkyListing *listing = context;
    return listing->profile->convert(NULL, input, bytes, encoding, output, capacity);
}

static MMI32 listing_name_convert(void *context, const void *input, MMU32 bytes, int encoding,
                                   void *output, MMU32 capacity)
{
    return (MMI32)listing_convert(context, input, bytes, encoding, output, capacity);
}

int mm_native_archive_list_chunky(MMChunkOwnerRead *reader, const MMPrivateArchiveProfile *profile,
                                  const MMNativeChunkyListing *output)
{
    ChunkyListing binding;
    MMScriptHost script;
    MMChunkyScriptListing scripts = {
        NULL, MM_SCRIPT_KIDSPACE_CURRENT, MM_SCRIPT_KIDSPACE_MINIMUM, listing_script, listing_script_error
    };
    MMChunkyCollectionListing collections;
    MMChunkTitleIO names;
    MMChunkyDecompile source = {0};
    if (!reader || !profile || !profile->convert || (profile->unit != 1 && profile->unit != 2) ||
        !output || !output->write)
        return 0;
    binding.profile = profile;
    binding.output = output;
    script = mm_native_archive_script_host(profile);
    scripts.host = &script;
    collections.context = &binding;
    collections.write_line = listing_line;
    collections.convert_string = listing_convert;
    collections.native_unit = profile->unit;
    collections.native_system = profile->encoding;
    collections.windows_system = profile->unit == 2 ? MM_TEXT_UTF16_LE : MM_TEXT_WINDOWS;
    collections.windows_is_native = profile->encoding == collections.windows_system;
    names = mm_native_archive_title_codec(profile);
    names.context = &binding;
    names.convert = listing_name_convert;
    names.read = mm_chunk_owner_title_read;
    names.bad_string = listing_bad_name;
    source.chunks = mm_chunk_owner_access(reader->storage);
    source.archive = reader;
    source.payloads = &reader->payloads;
    source.names = &names;
    source.listing = &collections;
    source.scripts = &scripts;
    source.issue = listing_issue;
    return mm_chunky_decompile(&source);
}

static MMPrivateArchive *open_private(const void *path, int utf8, int mode, const MMPrivateArchiveProfile *profile)
{
    MMNativeArchiveFile *file;
    if (mode != MM_PRIVATE_ARCHIVE_CREATE && mode != MM_PRIVATE_ARCHIVE_EDIT && mode != MM_PRIVATE_ARCHIVE_READ)
        return NULL;
    file = open_file(path, utf8, mode, NULL);
    return mm_private_archive_open(file, mode, &private_files, mm_native_archive_file_blocks(), profile);
}

MMPrivateArchive *mm_native_private_archive_open(const MMNativePathChar *path, int mode,
                                                const MMPrivateArchiveProfile *profile)
{
    return open_private(path, 0, mode, profile);
}

MMPrivateArchive *mm_native_private_archive_open_utf8(const char *path, int mode, const MMPrivateArchiveProfile *profile)
{
    return open_private(path, 1, mode, profile);
}

MMPrivateArchive *mm_native_private_archive_temporary(const MMPrivateArchiveProfile *profile)
{
    const MMBlockFileServices *blocks = mm_native_archive_file_blocks();
    return mm_private_archive_open(blocks->create_temp(blocks->context), MM_PRIVATE_ARCHIVE_CREATE,
                                   &private_files, blocks, profile);
}

static int write_archive_copy(MMNativeArchiveFile *source, MMU32 length, MMNativeArchiveFile *file,
    const MMPrivateArchiveProfile *profile, MMU32 creator, void *context, int (*edit)(void *, MMPrivateArchive *))
{
    const MMBlockFileServices *blocks = mm_native_archive_file_blocks();
    MMPrivateArchive *archive = NULL;
    int result = MM_NATIVE_ARCHIVE_SAVE_COPY;
    if (source)
    {
        MMBlockFileView input = {0}, output = {0};
        input.files = output.files = blocks;
        input.extent.file = source;
        output.extent.file = file;
        input.extent.length = output.extent.length = length;
        if (mm_block_file_copy(&input, &output, NULL) != MM_DATA_OK)
            goto done;
    }
    if (!edit)
    {
        result = mm_native_file_flush(file->handle) ? MM_NATIVE_ARCHIVE_SAVE_OK : MM_NATIVE_ARCHIVE_SAVE_WRITE;
        goto done;
    }
    result = MM_NATIVE_ARCHIVE_SAVE_OPEN;
    if (!profile || !profile->unit)
        goto done;
    archive = mm_private_archive_open(file, source ? MM_PRIVATE_ARCHIVE_EDIT : MM_PRIVATE_ARCHIVE_CREATE,
                                       &private_files, blocks, profile);
    file = NULL;
    if (!archive)
        goto done;
    result = MM_NATIVE_ARCHIVE_SAVE_EDIT;
    if (edit(context, archive) == 1)
        result = mm_private_archive_save(archive, creator) ? MM_NATIVE_ARCHIVE_SAVE_OK : MM_NATIVE_ARCHIVE_SAVE_WRITE;
done:
    mm_private_archive_close(archive);
    mm_native_archive_file_release(file);
    return result;
}

static void candidate_options(MMNativeOpenOptions *options)
{
    mm_native_open_options_init(options);
    options->write = options->deny_read = 1;
    options->creation = MM_NATIVE_CREATE_EXCLUSIVE;
}

int mm_native_archive_write_copy_utf8(const char *source, const char *candidate,
    const MMPrivateArchiveProfile *profile, MMU32 creator, void *context, int (*edit)(void *, MMPrivateArchive *))
{
    MMNativeArchiveFile *input = NULL, *output;
    MMNativeOpenOptions options;
    MMU32 length = 0;
    int result;
    if (!source || !candidate || !*candidate || (!*source && !edit))
        return MM_NATIVE_ARCHIVE_SAVE_ARGUMENT;
    if (*source)
    {
        input = open_file(source, 1, MM_PRIVATE_ARCHIVE_READ, NULL);
        if (!mm_block_file_size(mm_native_archive_file_blocks(), input, &length))
        {
            mm_native_archive_file_release(input);
            return MM_NATIVE_ARCHIVE_SAVE_COPY;
        }
    }
    output = allocate_file(MM_FILE_PERMISSIONS);
    result = MM_NATIVE_ARCHIVE_SAVE_MEMORY;
    if (output)
    {
        candidate_options(&options);
        output->handle = mm_native_file_open_utf8(candidate, &options);
        if (output->handle)
        {
            result = write_archive_copy(input, length, output, profile, creator, context, edit);
            if (result != MM_NATIVE_ARCHIVE_SAVE_OK)
                mm_native_path_delete_utf8(candidate);
        }
        else
        {
            result = MM_NATIVE_ARCHIVE_SAVE_STAGE;
            mm_native_archive_file_release(output);
        }
    }
    mm_native_archive_file_release(input);
    return result;
}

int mm_native_archive_save_copy_utf8(const MMNativeArchiveInput *input, const char *destination, void *context,
                                      int (*edit)(void *, MMPrivateArchive *))
{
    static const char suffix[] = ".3mm-save-00";
    MMPrivateArchiveProfile profile = {0};
    const MMChunkHeader *header;
    MMNativeOpenOptions options;
    MMNativeArchiveFile *file;
    char *stage;
    size_t length;
    unsigned attempt;
    int result = MM_NATIVE_ARCHIVE_SAVE_STAGE;
    if (!input || !input->stored.index || !input->stored.file || !destination || !*destination)
        return MM_NATIVE_ARCHIVE_SAVE_ARGUMENT;
    length = strlen(destination);
    if (length > (size_t)-1 - sizeof(suffix))
        return MM_NATIVE_ARCHIVE_SAVE_ARGUMENT;
    stage = malloc(length + sizeof(suffix));
    file = allocate_file(MM_FILE_PERMISSIONS);
    if (!stage || !file)
    {
        result = MM_NATIVE_ARCHIVE_SAVE_MEMORY;
        goto done;
    }
    memcpy(stage, destination, length);
    memcpy(stage + length, suffix, sizeof(suffix));
    candidate_options(&options);
    for (attempt = 0; attempt < 100 && !file->handle; ++attempt)
    {
        stage[length + sizeof(suffix) - 3] = (char)('0' + attempt / 10);
        stage[length + sizeof(suffix) - 2] = (char)('0' + attempt % 10);
        file->handle = mm_native_file_open_utf8(stage, &options);
    }
    if (!file->handle)
        goto done;
    header = mm_chunk_index_header(input->stored.index);
    if (edit)
        profile = mm_native_archive_profile(header->system, MM_TEXT_UTF16_LE,
                                            mm_chunk_index_expanded(input->stored.index), 0);
    result = write_archive_copy(input->stored.file, input->stored.stream.length, file, &profile, header->creator,
                                 context, edit);
    file = NULL;
    if (result == MM_NATIVE_ARCHIVE_SAVE_OK && !mm_native_path_rename_utf8(stage, destination))
        result = MM_NATIVE_ARCHIVE_SAVE_PUBLISH;
    if (result != MM_NATIVE_ARCHIVE_SAVE_OK)
        mm_native_path_delete_utf8(stage);
done:
    mm_native_archive_file_release(file);
    free(stage);
    return result;
}
