#include "mm/content_vfs.h"
#include <stdlib.h>
#include <string.h>

typedef struct Entry
{
    char *source, *name, *location;
} Entry;
struct MMVfsPortableMounts
{
    Entry *entries;
    size_t count;
};
struct MMVfs
{
    MMVfsPortableMounts other, portable;
    MMVfsProvider provider;
};
struct MMVfsFile
{
    MMVfsProvider provider;
    void *handle;
    MMVfsPosition position;
};
static unsigned char fold(unsigned char ch)
{
    return ch >= 'A' && ch <= 'Z' ? (unsigned char)(ch + ('a' - 'A')) : ch;
}
static int equal(const char *a, const char *b)
{
    while (*a && *b && fold((unsigned char)*a) == fold((unsigned char)*b))
    {
        ++a;
        ++b;
    }
    return *a == *b;
}
static int portable_kind(const char *name)
{
    const char *suffix = name ? strrchr(name, '.') : NULL;
    if (!suffix) return 0;
    if (equal(suffix, ".3cn")) return 1;
    if (equal(suffix, ".3th")) return 2;
    return 0;
}
int mm_vfs_is_portable_member(const char *name)
{
    return portable_kind(name) != 0;
}
static int span_equal(const char *text, size_t length, const char *other)
{
    size_t i;
    if (strlen(other) != length)
        return 0;
    for (i = 0; i < length; ++i)
        if (fold((unsigned char)text[i]) != (unsigned char)other[i])
            return 0;
    return 1;
}
static const char *known(const char *text, size_t length)
{
    static const char *aliases[][2] = {{"3dmovie", "3dmovie"},
                                       {"3d movie maker", "3dmovie"},
                                       {"3dmm", "3dmovie"},
                                       {"n3dmmexp", "n3dmmexp"},
                                       {"n3dmm expansion", "n3dmmexp"},
                                       {"nickelodeon", "n3dmmexp"},
                                       {"doraemon", "doraemon"},
                                       {"doraemon character kit", "doraemon"},
                                       {"expansions", "expansions"},
                                       {"3dmm expansion pack", "expansions"},
                                       {"frankie's expansion", "expansions"},
                                       {"v3dmm", "v3dmm"},
                                       {"virtual3dmm", "v3dmm"}};
    size_t i;
    for (i = 0; i < sizeof(aliases) / sizeof(aliases[0]); ++i)
        if (span_equal(text, length, aliases[i][0]))
            return aliases[i][1];
    return NULL;
}
static int normalized_source(const char *title, size_t title_length, const char *folder, size_t folder_length,
                             char *output, size_t capacity)
{
    const char *key;
    size_t length, i;
    if (!title || !output || !capacity)
        return 0;
    if (!folder_length)
    {
        i = title_length;
        while (i && title[i - 1] != '/' && title[i - 1] != '\\')
            --i;
        if (i)
        {
            folder = title + i;
            folder_length = title_length - i;
            title_length = i - 1;
        }
    }
    key = folder_length ? known(folder, folder_length) : NULL;
    if (!key)
        key = known(title, title_length);
    if (key)
        length = strlen(key);
    else
    {
        key = folder_length ? folder : title;
        length = folder_length ? folder_length : title_length;
    }
    if (!length || length >= capacity)
        return 0;
    for (i = 0; i < length; ++i)
        output[i] = (char)fold((unsigned char)key[i]);
    output[length] = 0;
    return 1;
}

int mm_vfs_source_key(const char *title, const char *folder, char *output, size_t capacity)
{
    return normalized_source(title, title ? strlen(title) : 0, folder, folder ? strlen(folder) : 0, output, capacity);
}

int mm_vfs_source_key_counted(const char *title, size_t length, char *output, size_t capacity)
{
    const char *end = title ? memchr(title, 0, length) : NULL;
    return normalized_source(title, end ? (size_t)(end - title) : length, NULL, 0, output, capacity);
}
static int source_key(const char *source, char **out)
{
    char *key;
    size_t length, capacity;
    if (!source || !*source)
        return MM_VFS_NAME;
    length = strlen(source);
    if (length > (size_t)-1 - 32)
        return MM_VFS_MEMORY;
    capacity = length + 32;
    key = (char *)malloc(capacity);
    if (!key)
        return MM_VFS_MEMORY;
    if (!mm_vfs_source_key(source, NULL, key, capacity))
    {
        free(key);
        return MM_VFS_NAME;
    }
    *out = key;
    return MM_VFS_OK;
}
static char *copy(const char *text)
{
    char *result;
    size_t length;
    length = strlen(text) + 1;
    result = (char *)malloc(length);
    if (result)
        memcpy(result, text, length);
    return result;
}
static void release(Entry *entries, size_t count)
{
    size_t i;
    for (i = 0; i < count; ++i)
    {
        free(entries[i].source);
        free(entries[i].name);
        free(entries[i].location);
    }
    free(entries);
}
static int append(Entry *entry, const char *source, const char *name, const char *location)
{
    entry->source = copy(source);
    entry->name = copy(name);
    entry->location = copy(location);
    return entry->source && entry->name && entry->location;
}
static int compare(const void *left, const void *right)
{
    const Entry *a, *b;
    int order;
    a = (const Entry *)left;
    b = (const Entry *)right;
    order = strcmp(a->source, b->source);
    return order ? order : strcmp(a->name, b->name);
}
MMVfs *mm_vfs_create(const MMVfsProvider *provider)
{
    MMVfs *vfs;
    vfs = (MMVfs *)calloc(1, sizeof(*vfs));
    if (vfs && provider)
        vfs->provider = *provider;
    return vfs;
}
void mm_vfs_destroy(MMVfs *vfs)
{
    if (vfs)
    {
        release(vfs->other.entries, vfs->other.count);
        release(vfs->portable.entries, vfs->portable.count);
        free(vfs);
    }
}
const char *mm_vfs_error(int error)
{
    static const char *messages[] = {"Success",
                                     "Insufficient memory for content mounts",
                                     "Invalid virtual content name",
                                     "Content mounts have ambiguous filename casing",
                                     "Content file is not mounted",
                                     "Cannot open mounted content",
                                     "Portable content exceeds its disk budget"};
    return error >= 0 && error < (int)(sizeof(messages) / sizeof(messages[0])) ? messages[error] : "VFS error";
}
static int position_valid(MMVfsPosition position)
{
    return position.high <= 0xffffffffUL && position.low <= 0xffffffffUL;
}
static int add_size(MMVfsPosition *total, MMVfsPosition size, MMVfsPosition budget)
{
    unsigned long room = 0xffffffffUL - total->high;
    int carry = size.low > 0xffffffffUL - total->low;
    if (size.high > room || (carry && size.high == room))
        return 0;
    total->high += size.high + (unsigned long)carry;
    total->low = (total->low + size.low) & 0xffffffffUL;
    return total->high < budget.high || (total->high == budget.high && total->low <= budget.low);
}
static int check_portable(const Entry *entries, size_t count, const char *key, const MMVfsPortableCheck *check)
{
    MMVfsPosition total = {0, 0}, size;
    size_t i;
    int kind, last = check->archives_first ? 2 : 0;
    for (kind = check->archives_first ? 1 : 0; kind <= last; ++kind)
        for (i = 0; i < count; ++i)
        {
            if (strcmp(entries[i].source, key) || (kind && kind != portable_kind(entries[i].name)))
                continue;
            if (!check->file_size(check->context, entries[i].location, &size) || !position_valid(size))
                return MM_VFS_IO;
            if (!add_size(&total, size, check->budget))
                return MM_VFS_BUDGET;
        }
    return MM_VFS_OK;
}
typedef struct MountStage
{
    const char *source;
    Entry *entries;
    size_t count, capacity;
    int portable, status;
} MountStage;

static int reserve_mounts(MountStage *stage, size_t capacity)
{
    Entry *entries = realloc(stage->entries, capacity * sizeof(*entries));
    if (!entries)
        return 0;
    stage->entries = entries;
    stage->capacity = capacity;
    return 1;
}

static int stage_entry(MountStage *stage, const char *source, const char *name, const char *location)
{
    if (stage->count == stage->capacity)
    {
        const size_t limit = (size_t)-1 / sizeof(*stage->entries);
        const size_t grown = stage->capacity > limit / 2 ? limit : stage->capacity * 2;
        if (stage->capacity == limit || !reserve_mounts(stage, grown ? grown : 8))
            return 0;
    }
    return append(&stage->entries[stage->count++], source, name, location);
}

static int stage_mount(void *context, const MMVfsMount *file)
{
    MountStage *stage = context;
    size_t i;
    if (stage->status != MM_VFS_OK)
        return 0;
    if (stage->portable && file->name && !mm_vfs_is_portable_member(file->name))
        return 1;
    if (!file->name || !file->name[0] || !file->location || !file->location[0] ||
        !strcmp(file->name, ".") || !strcmp(file->name, "..") || strpbrk(file->name, "/\\:"))
        stage->status = MM_VFS_NAME;
    else
    {
        for (i = 0; i < stage->count; ++i)
        {
            const Entry *entry = stage->entries + i;
            if (!strcmp(entry->source, stage->source) && equal(entry->name, file->name))
            {
                if (strcmp(entry->name, file->name))
                    stage->status = MM_VFS_CASE;
                return stage->status == MM_VFS_OK;
            }
        }
        if (!stage_entry(stage, stage->source, file->name, file->location))
            stage->status = MM_VFS_MEMORY;
    }
    return stage->status == MM_VFS_OK;
}

static int mount(MMVfs *vfs, const char *source, int replace, const MMVfsPortableCheck *check,
                 MMVfsPortableMounts **previous, MMVfsMountRead *read, void *reader, size_t count_hint)
{
    MountStage stage = {0};
    MMVfsPortableMounts *table, *saved = NULL;
    char *key = NULL;
    size_t i, capacity;
    int error;
    if (!vfs || !source || !source[0] || !read)
        return MM_VFS_NAME;
    error = source_key(source, &key);
    if (error != MM_VFS_OK)
        return error;
    table = !strcmp(key, "v3dmm") ? &vfs->portable : &vfs->other;
    stage.source = key;
    stage.portable = check != NULL;
    error = MM_VFS_MEMORY;
    if (count_hint > (size_t)-1 / sizeof(Entry) - table->count)
        goto fail;
    capacity = table->count + count_hint;
    if (capacity && !reserve_mounts(&stage, capacity))
        goto fail;
    for (i = 0; i < table->count; ++i)
    {
        const Entry *entry = table->entries + i;
        if ((!replace || strcmp(entry->source, key)) && !stage_entry(&stage, entry->source, entry->name, entry->location))
            goto fail;
    }
    error = read(reader, stage_mount, &stage);
    if (stage.status != MM_VFS_OK)
        error = stage.status;
    if (error != MM_VFS_OK)
        goto fail;
    if (stage.count > 1)
        qsort(stage.entries, stage.count, sizeof(*stage.entries), compare);
    if (check)
    {
        error = check_portable(stage.entries, stage.count, key, check);
        if (error != MM_VFS_OK)
            goto fail;
    }
    if (previous)
    {
        saved = malloc(sizeof(*saved));
        if (!saved)
        {
            error = MM_VFS_MEMORY;
            goto fail;
        }
        *saved = *table;
        *previous = saved;
    }
    else
        release(table->entries, table->count);
    table->entries = stage.entries;
    table->count = stage.count;
    free(key);
    return MM_VFS_OK;
fail:
    release(stage.entries, stage.count);
    free(key);
    return error;
}

typedef struct MountArray
{
    const MMVfsMount *files;
    size_t count;
} MountArray;

static int read_mount_array(void *context, MMVfsVisit *visit, void *receiver)
{
    const MountArray *mounts = context;
    size_t i;
    for (i = 0; i < mounts->count; ++i)
        if (!visit(receiver, mounts->files + i))
            return MM_VFS_IO;
    return MM_VFS_OK;
}

int mm_vfs_mount(MMVfs *vfs, const char *source, const MMVfsMount *files, size_t count, int replace)
{
    MountArray reader;
    if (count && !files)
        return MM_VFS_NAME;
    reader.files = files;
    reader.count = count;
    return mount(vfs, source, replace, NULL, NULL, read_mount_array, &reader, count);
}

typedef struct DirectoryMounts
{
    MMVfsMount *files;
    size_t count, capacity;
    int status;
} DirectoryMounts;

static int stage_directory_file(void *context, const MMVfsMount *file)
{
    DirectoryMounts *directory = context;
    char *name, *location;
    MMVfsMount *next;
    if (!file->name || !file->location || !*file->location)
    {
        directory->status = MM_VFS_NAME;
        return 0;
    }
    if (strrchr(file->name, '.') == file->name || !mm_vfs_is_portable_member(file->name))
        return 1;
    if (directory->count == directory->capacity)
    {
        const size_t limit = (size_t)-1 / sizeof(*next);
        const size_t capacity = directory->capacity ? directory->capacity * 2 : 8;
        if (capacity > limit || !(next = realloc(directory->files, capacity * sizeof(*next))))
        {
            directory->status = MM_VFS_MEMORY;
            return 0;
        }
        directory->files = next;
        directory->capacity = capacity;
    }
    name = copy(file->name);
    location = copy(file->location);
    if (!name || !location)
    {
        free(name);
        free(location);
        directory->status = MM_VFS_MEMORY;
        return 0;
    }
    next = directory->files + directory->count++;
    next->name = name;
    next->location = location;
    return 1;
}

int mm_vfs_mount_directory(MMVfs *vfs, const char *source, const char *directory, MMVfsDirectoryRead *read, void *context)
{
    DirectoryMounts staged = {0};
    size_t i;
    int status = read(context, directory, stage_directory_file, &staged);
    if (staged.status != MM_VFS_OK)
        status = staged.status;
    if (status == MM_VFS_OK)
        status = mm_vfs_mount(vfs, source, staged.files, staged.count, 0);
    for (i = 0; i < staged.count; ++i)
    {
        free((void *)staged.files[i].name);
        free((void *)staged.files[i].location);
    }
    free(staged.files);
    return status;
}

int mm_vfs_replace_portable(MMVfs *vfs, const MMVfsMount *files, size_t count, const MMVfsPortableCheck *check)
{
    return mm_vfs_stage_portable(vfs, files, count, check, NULL);
}
int mm_vfs_stage_portable(MMVfs *vfs, const MMVfsMount *files, size_t count, const MMVfsPortableCheck *check,
                          MMVfsPortableMounts **previous)
{
    MountArray reader;
    if ((count && !files) || !check || !check->file_size || !position_valid(check->budget))
        return MM_VFS_NAME;
    reader.files = files;
    reader.count = count;
    return mount(vfs, "v3dmm", 1, check, previous, read_mount_array, &reader, count);
}

int mm_vfs_stage_portable_from(MMVfs *vfs, MMVfsMountRead *read, void *reader, const MMVfsPortableCheck *check,
                               MMVfsPortableMounts **previous)
{
    if (!check || !check->file_size || !position_valid(check->budget))
        return MM_VFS_NAME;
    return mount(vfs, "v3dmm", 1, check, previous, read, reader, 0);
}
void mm_vfs_restore_portable(MMVfs *vfs, MMVfsPortableMounts *previous)
{
    release(vfs->portable.entries, vfs->portable.count);
    vfs->portable = *previous;
    free(previous);
}
void mm_vfs_discard_portable(MMVfsPortableMounts *previous)
{
    if (previous)
    {
        release(previous->entries, previous->count);
        free(previous);
    }
}
static int next_by_key(const MMVfs *vfs, const char *key, const char *extension, size_t *cursor, MMVfsMount *file)
{
    const MMVfsPortableMounts *table = !strcmp(key, "v3dmm") ? &vfs->portable : &vfs->other;
    const Entry *entry;
    const char *suffix;
    while (*cursor < table->count)
    {
        entry = &table->entries[(*cursor)++];
        if (strcmp(key, entry->source))
            continue;
        if (extension)
        {
            suffix = strrchr(entry->name, '.');
            if (!suffix || !equal(suffix, extension))
                continue;
        }
        file->name = entry->name;
        file->location = entry->location;
        return 1;
    }
    return 0;
}
static int next_mount(const MMVfs *vfs, const char *source, const char *extension, size_t *cursor, MMVfsMount *file)
{
    char *key;
    int found;
    if (!vfs || !cursor || !file || source_key(source, &key) != MM_VFS_OK)
        return 0;
    found = next_by_key(vfs, key, extension, cursor, file);
    free(key);
    return found;
}
int mm_vfs_next(const MMVfs *vfs, const char *source, size_t *cursor, MMVfsMount *file)
{
    return next_mount(vfs, source, NULL, cursor, file);
}
int mm_vfs_next_extension(const MMVfs *vfs, const char *source, const char *extension, size_t *cursor, MMVfsMount *file)
{
    return extension && extension[0] == '.' && next_mount(vfs, source, extension, cursor, file);
}

int mm_vfs_at_extension(const MMVfs *vfs, const char *source, const char *extension, size_t index, MMVfsMount *file)
{
    char *key;
    size_t cursor = 0;
    MMVfsMount next;
    int found = 0;
    if (!vfs || !file || !extension || extension[0] != '.' || source_key(source, &key) != MM_VFS_OK)
        return 0;
    while (next_by_key(vfs, key, extension, &cursor, &next))
    {
        if (!index)
        {
            *file = next;
            found = 1;
            break;
        }
        --index;
    }
    free(key);
    return found;
}

int mm_vfs_visit_extension(const MMVfs *vfs, const char *source, const char *extension, MMVfsVisit *visit, void *context)
{
    char *key;
    size_t cursor = 0;
    MMVfsMount file;
    int status;
    if (!vfs || !extension || extension[0] != '.' || !visit)
        return MM_VFS_NAME;
    status = source_key(source, &key);
    if (status != MM_VFS_OK)
        return status;
    while (next_by_key(vfs, key, extension, &cursor, &file))
        if (!visit(context, &file))
        {
            status = MM_VFS_IO;
            break;
        }
    free(key);
    return status;
}
int mm_vfs_mounted(const MMVfs *vfs, const char *source)
{
    size_t cursor;
    MMVfsMount file;
    cursor = 0;
    return mm_vfs_next(vfs, source, &cursor, &file);
}
const char *mm_vfs_resolve(const MMVfs *vfs, const char *source, const char *name)
{
    size_t cursor;
    MMVfsMount file;
    if (!name)
        return NULL;
    cursor = 0;
    while (mm_vfs_next(vfs, source, &cursor, &file))
        if (equal(name, file.name))
            return file.location;
    return NULL;
}
MMVfsFile *mm_vfs_open(const MMVfs *vfs, const char *source, const char *name)
{
    const char *location;
    MMVfsFile *file;
    if (!vfs || !vfs->provider.open || !vfs->provider.read_at || !vfs->provider.close)
        return NULL;
    location = mm_vfs_resolve(vfs, source, name);
    if (!location)
        return NULL;
    file = (MMVfsFile *)calloc(1, sizeof(*file));
    if (!file)
        return NULL;
    file->provider = vfs->provider;
    file->handle = file->provider.open(file->provider.context, location);
    if (!file->handle)
    {
        free(file);
        return NULL;
    }
    return file;
}
size_t mm_vfs_read(MMVfsFile *file, void *buffer, size_t capacity)
{
    size_t count;
    unsigned long old;
    if (!file || !capacity || !buffer)
        return 0;
    if (capacity > 0xffffffffUL)
        capacity = 0xffffffffUL;
    if (file->position.high == 0xffffffffUL && capacity > 0xffffffffUL - file->position.low)
        capacity = (size_t)(0xffffffffUL - file->position.low);
    count = file->provider.read_at(file->provider.context, file->handle, file->position, buffer, capacity);
    if (count > capacity)
        return 0;
    old = file->position.low;
    file->position.low = (old + (unsigned long)count) & 0xffffffffUL;
    if ((unsigned long)count > 0xffffffffUL - old)
        ++file->position.high;
    return count;
}
int mm_vfs_seek(MMVfsFile *file, MMVfsPosition position)
{
    if (!file || !position_valid(position))
        return 0;
    file->position = position;
    return 1;
}
MMVfsPosition mm_vfs_tell(const MMVfsFile *file)
{
    MMVfsPosition zero;
    zero.high = zero.low = 0;
    return file ? file->position : zero;
}
void mm_vfs_close(MMVfsFile *file)
{
    if (file)
    {
        file->provider.close(file->provider.context, file->handle);
        free(file);
    }
}
