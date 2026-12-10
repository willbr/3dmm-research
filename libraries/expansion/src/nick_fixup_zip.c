/* Licensed under the MIT License. */
#include "mm/nick_fixup_zip.h"
#include "mm/nick_fixup_manifest.h"
#include "mm/zip.h"
#include <stdlib.h>
#include <string.h>

typedef struct MMNickZipEntry
{
    char *name;
    MMU32 slot;
    MMZipMember member;
} MMNickZipEntry;

struct MMNickFixupZip
{
    const unsigned char *bytes;
    size_t size, count;
    MMZip *archive;
    MMNickZipEntry *entries;
};

static int read_archive(void *context, MMZipSize position, void *out, size_t count)
{
    const MMNickFixupZip *zip = (const MMNickFixupZip *)context;
    if (position.high || position.low > zip->size || count > zip->size - position.low)
        return 0;
    if (count)
        memcpy(out, zip->bytes + position.low, count);
    return 1;
}

static int compare_entries(const void *left, const void *right)
{
    return strcmp(((const MMNickZipEntry *)left)->name, ((const MMNickZipEntry *)right)->name);
}

static int compare_name(const void *name, const void *entry)
{
    return strcmp((const char *)name, ((const MMNickZipEntry *)entry)->name);
}

static const MMNickZipEntry *find_entry(const MMNickFixupZip *zip, const char *name)
{
    if (!zip->count)
        return NULL;
    return (const MMNickZipEntry *)bsearch(name, zip->entries, zip->count, sizeof(*zip->entries), compare_name);
}

static MMNickFixupZipResult index_entries(MMNickFixupZip *zip)
{
    MMU32 slot, count = mm_zip_count(zip->archive);
    if (count > MM_NICK_FIXUP_MAX_IMAGES + 1)
        return MM_NICK_ZIP_ENTRY_LIMIT;
    if (!count)
        return MM_NICK_ZIP_OK;
    zip->entries = (MMNickZipEntry *)calloc(count, sizeof(*zip->entries));
    if (!zip->entries)
        return MM_NICK_ZIP_MEMORY;
    for (slot = 0; slot < count; ++slot)
    {
        MMNickZipEntry *entry = &zip->entries[slot];
        size_t length;
        if (!mm_zip_member(zip->archive, slot, &entry->member) || entry->member.directory || entry->member.encrypted)
            return MM_NICK_ZIP_BAD_ENTRY;
        length = mm_zip_name(zip->archive, slot, NULL, 0);
        if (!length)
            return MM_NICK_ZIP_BAD_ENTRY;
        entry->name = (char *)malloc(length);
        if (!entry->name)
            return MM_NICK_ZIP_MEMORY;
        ++zip->count;
        if (mm_zip_name(zip->archive, slot, entry->name, length) != length || memchr(entry->name, '\0', length - 1))
            return MM_NICK_ZIP_BAD_ENTRY;
        entry->slot = slot;
    }
    qsort(zip->entries, zip->count, sizeof(*zip->entries), compare_entries);
    for (slot = 1; slot < count; ++slot)
        if (!compare_entries(&zip->entries[slot - 1], &zip->entries[slot]))
            return MM_NICK_ZIP_BAD_ENTRY;
    return MM_NICK_ZIP_OK;
}

MMNickFixupZipResult mm_nick_fixup_zip_open(const void *bytes, size_t count, MMNickFixupZip **out)
{
    MMNickFixupZip *zip;
    MMZipInput input;
    MMZipResult opened;
    MMNickFixupZipResult result;
    if (count > MM_NICK_FIXUP_MAX_ARCHIVE_BYTES)
        return MM_NICK_ZIP_INPUT_LIMIT;
    zip = (MMNickFixupZip *)calloc(1, sizeof(*zip));
    if (!zip)
        return MM_NICK_ZIP_MEMORY;
    zip->bytes = (const unsigned char *)bytes;
    zip->size = count;
    input.context = zip;
    input.length.low = (MMU32)count;
    input.length.high = 0;
    input.read = read_archive;
    opened = mm_zip_open(&input, &zip->archive);
    if (opened != MM_ZIP_OK)
        result = opened == MM_ZIP_MEMORY ? MM_NICK_ZIP_MEMORY : MM_NICK_ZIP_INVALID;
    else
        result = index_entries(zip);
    if (result != MM_NICK_ZIP_OK)
    {
        mm_nick_fixup_zip_close(zip);
        return result;
    }
    *out = zip;
    return MM_NICK_ZIP_OK;
}

void mm_nick_fixup_zip_close(MMNickFixupZip *zip)
{
    size_t i;
    if (!zip)
        return;
    for (i = 0; i < zip->count; ++i)
        free(zip->entries[i].name);
    free(zip->entries);
    mm_zip_close(zip->archive);
    free(zip);
}

size_t mm_nick_fixup_zip_count(const MMNickFixupZip *zip)
{
    return zip->count;
}

int mm_nick_fixup_zip_contains(void *context, const char *name)
{
    return find_entry((const MMNickFixupZip *)context, name) != NULL;
}

static int append_bytes(void *context, const void *bytes, size_t count)
{
    unsigned char **out = (unsigned char **)context;
    if (count)
    {
        memcpy(*out, bytes, count);
        *out += count;
    }
    return 1;
}

MMNickFixupZipResult mm_nick_fixup_zip_read(MMNickFixupZip *zip, const char *name, MMU32 limit, MMNickZipBuffer buffer,
                                            void *context)
{
    const MMNickZipEntry *entry = find_entry(zip, name);
    MMZipOutput output;
    void *bytes = NULL;
    unsigned char *cursor;
    if (!entry)
        return MM_NICK_ZIP_MISSING;
    if (entry->member.bytes.high || entry->member.bytes.low > limit)
        return MM_NICK_ZIP_MEMBER_LIMIT;
    if (buffer(context, entry->member.bytes.low, &bytes) <= 0 || (!bytes && entry->member.bytes.low))
        return MM_NICK_ZIP_BUFFER;
    cursor = (unsigned char *)bytes;
    mm_zip_output_init(&output, entry->member.bytes.low, append_bytes, &cursor);
    if (!mm_zip_extract(zip->archive, entry->slot, mm_zip_output_write, &output) ||
        !mm_zip_output_complete(&output, entry->member.crc))
        return MM_NICK_ZIP_DAMAGED;
    return MM_NICK_ZIP_OK;
}
