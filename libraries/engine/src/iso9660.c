/* Licensed under the MIT License. */
#include "mm/iso9660.h"
#include <stdlib.h>
#include <string.h>

enum
{
    MM_ISO_DIRECTORY_MAX_ENTRIES = 4096
};
#define MM_ISO_DIRECTORY_MAX_BYTES 16777216UL
#define MM_ISO_REQUEST_MAX_BYTES 268435456UL

struct MMIsoDirectory
{
    MMIsoRecord *entries;
    size_t count, capacity;
    unsigned short ordered[MM_ISO_DIRECTORY_MAX_ENTRIES];
};

const char *mm_iso_decode_error(MMIsoResult result)
{
    switch (result)
    {
    case MM_ISO_SHORT_IMAGE: return "Cannot read ISO image";
    case MM_ISO_READ_FAILED: return "Cannot read ISO contents";
    case MM_ISO_SIGNATURE: return "Expected an ISO 9660 image";
    case MM_ISO_SECTOR_SIZE: return "Unsupported ISO sector size";
    case MM_ISO_TRUNCATED: return "ISO image is truncated";
    case MM_ISO_NO_PRIMARY: return "ISO primary volume descriptor is missing";
    case MM_ISO_RECORD: return "Unsupported or corrupt ISO directory record";
    case MM_ISO_ENDIAN: return "Inconsistent ISO directory record";
    case MM_ISO_EXTENT: return "ISO file extends beyond the image";
    case MM_ISO_VERSION: return "Unsupported ISO file version";
    case MM_ISO_FILENAME: return "Unsafe ISO filename";
    case MM_ISO_DIRECTORY_SIZE: return "Invalid ISO directory";
    case MM_ISO_DIRECTORY_ENTRIES: return "Ambiguous or excessive ISO directory entries";
    case MM_ISO_REQUEST_NAME: return "Invalid requested ISO filename";
    default: return "Cannot decode ISO contents";
    }
}

MMWide mm_iso_sector_offset(MMU32 sector)
{
    MMWide offset;
    offset.low = sector << 11;
    offset.high = (MMI32)(sector >> 21);
    return offset;
}

static int extent_fits(MMWide image_bytes, MMU32 sector, MMU32 bytes)
{
    MMWide size;
    size.low = bytes;
    size.high = 0;
    return mm_wide_compare(mm_wide_add(mm_iso_sector_offset(sector), size), image_bytes) <= 0;
}

static int both32(const unsigned char *p, MMU32 *value)
{
    MMU32 little = (MMU32)p[0] | (MMU32)p[1] << 8 | (MMU32)p[2] << 16 | (MMU32)p[3] << 24;
    MMU32 big = (MMU32)p[4] << 24 | (MMU32)p[5] << 16 | (MMU32)p[6] << 8 | (MMU32)p[7];
    if (little != big)
        return 0;
    *value = little;
    return 1;
}

int mm_iso_leaf(const char *name, size_t length)
{
    size_t i;
    if (!length || length > MM_ISO_NAME_MAX || name[length - 1] == '.' || name[length - 1] == ' ')
        return 0;
    for (i = 0; i < length; ++i)
    {
        unsigned char c = (unsigned char)name[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
              c == '-' || c == ' '))
            return 0;
    }
    return 1;
}

static unsigned char lowercase(unsigned char c)
{
    return c >= 'A' && c <= 'Z' ? (unsigned char)(c + ('a' - 'A')) : c;
}

int mm_iso_compare_names(const char *left, const char *right)
{
    while (*left && lowercase((unsigned char)*left) == lowercase((unsigned char)*right))
    {
        ++left;
        ++right;
    }
    return lowercase((unsigned char)*left) - lowercase((unsigned char)*right);
}

static MMIsoResult decode_record(MMWide image_bytes, const unsigned char *p, size_t available, MMIsoRecord *record)
{
    size_t length;
    const unsigned char *name, *version;
    if (available < 34 || p[0] < 34 || p[0] > available || p[32] > p[0] - 33 || p[1] || p[26] || p[27] ||
        (p[25] & 0x80))
        return MM_ISO_RECORD;
    if (!both32(p + 2, &record->sector) || !both32(p + 10, &record->bytes))
        return MM_ISO_ENDIAN;
    if (!extent_fits(image_bytes, record->sector, record->bytes))
        return MM_ISO_EXTENT;
    record->directory = (p[25] & 2) != 0;
    name = p + 33;
    length = p[32];
    record->name[0] = '\0';
    if (length == 1 && name[0] < 2)
        return MM_ISO_OK;
    version = (const unsigned char *)memchr(name, ';', length);
    if (version)
    {
        size_t prefix = (size_t)(version - name);
        if (length - prefix != 2 || version[1] != '1')
            return MM_ISO_VERSION;
        length = prefix;
    }
    if (length && name[length - 1] == '.')
        --length;
    if (!mm_iso_leaf((const char *)name, length))
        return MM_ISO_FILENAME;
    memcpy(record->name, name, length);
    record->name[length] = '\0';
    return MM_ISO_OK;
}

MMIsoResult mm_iso_read_root(MMWide image_bytes, MMIsoReadSector read_sector, void *context, MMIsoRecord *root)
{
    unsigned char descriptor[MM_ISO_SECTOR_BYTES];
    MMU32 sector;
    if (mm_wide_compare(mm_iso_sector_offset(17), image_bytes) > 0)
        return MM_ISO_SHORT_IMAGE;
    for (sector = 16; sector < 80 && mm_wide_compare(mm_iso_sector_offset(sector + 1), image_bytes) <= 0; ++sector)
    {
        MMU32 volume_sectors;
        MMIsoRecord record = {0};
        MMIsoResult result;
        if (!read_sector(context, sector, descriptor))
            return MM_ISO_READ_FAILED;
        if (memcmp(descriptor + 1, "CD001", 5) || descriptor[6] != 1)
            return MM_ISO_SIGNATURE;
        if (descriptor[0] == 255)
            break;
        if (descriptor[0] != 1)
            continue;
        if (descriptor[128] != 0 || descriptor[129] != 8 || descriptor[130] != 8 || descriptor[131] != 0)
            return MM_ISO_SECTOR_SIZE;
        if (!both32(descriptor + 80, &volume_sectors))
            return MM_ISO_ENDIAN;
        if (mm_wide_compare(mm_iso_sector_offset(volume_sectors), image_bytes) > 0)
            return MM_ISO_TRUNCATED;
        result = decode_record(image_bytes, descriptor + 156, sizeof(descriptor) - 156, &record);
        if (result != MM_ISO_OK)
            return result;
        if (!record.directory)
            break;
        *root = record;
        return MM_ISO_OK;
    }
    return MM_ISO_NO_PRIMARY;
}

MMIsoResult mm_iso_next_record(MMWide image_bytes, const unsigned char *data, size_t length, size_t *position,
                               MMIsoRecord *record)
{
    size_t offset = *position;
    while (offset < length)
    {
        size_t available = MM_ISO_SECTOR_BYTES - offset % MM_ISO_SECTOR_BYTES;
        MMIsoRecord entry = {0};
        MMIsoResult result;
        if (available > length - offset)
            available = length - offset;
        if (!data[offset])
        {
            offset += available;
            continue;
        }
        result = decode_record(image_bytes, data + offset, available, &entry);
        if (result != MM_ISO_OK)
            return result;
        offset += data[offset];
        if (entry.name[0])
        {
            *position = offset;
            *record = entry;
            return MM_ISO_OK;
        }
    }
    *position = length;
    return MM_ISO_END;
}

static size_t directory_position(const MMIsoDirectory *directory, const char *name, int *found)
{
    size_t first = 0, last = directory->count;
    while (first < last)
    {
        size_t middle = first + (last - first) / 2;
        if (mm_iso_compare_names(directory->entries[directory->ordered[middle]].name, name) < 0)
            first = middle + 1;
        else
            last = middle;
    }
    *found =
        first < directory->count && !mm_iso_compare_names(directory->entries[directory->ordered[first]].name, name);
    return first;
}

static MMIsoResult admit_record(MMIsoDirectory *directory, const MMIsoRecord *record)
{
    int found;
    size_t position;
    if (directory->count == MM_ISO_DIRECTORY_MAX_ENTRIES)
        return MM_ISO_DIRECTORY_ENTRIES;
    position = directory_position(directory, record->name, &found);
    if (found)
        return MM_ISO_DIRECTORY_ENTRIES;
    if (directory->count == directory->capacity)
    {
        size_t capacity = directory->capacity ? directory->capacity * 2 : 32;
        MMIsoRecord *entries = (MMIsoRecord *)realloc(directory->entries, capacity * sizeof(*entries));
        if (!entries)
            return MM_ISO_MEMORY;
        directory->entries = entries;
        directory->capacity = capacity;
    }
    memmove(directory->ordered + position + 1, directory->ordered + position,
            (directory->count - position) * sizeof(*directory->ordered));
    directory->ordered[position] = (unsigned short)directory->count;
    directory->entries[directory->count++] = *record;
    return MM_ISO_OK;
}

MMIsoResult mm_iso_read_directory(MMWide image_bytes, MMIsoReadAt read_at, void *context, const MMIsoRecord *record,
                                  MMIsoDirectory **directory)
{
    MMIsoDirectory *loaded;
    unsigned char *data = NULL;
    size_t position = 0;
    MMIsoResult result = MM_ISO_OK;
    if (!record->directory || record->bytes > MM_ISO_DIRECTORY_MAX_BYTES)
        return MM_ISO_DIRECTORY_SIZE;
    if (!extent_fits(image_bytes, record->sector, record->bytes))
        return MM_ISO_EXTENT;
    loaded = (MMIsoDirectory *)calloc(1, sizeof(*loaded));
    if (!loaded)
        return MM_ISO_MEMORY;
    if (record->bytes)
    {
        data = (unsigned char *)malloc(record->bytes);
        if (!data)
            result = MM_ISO_MEMORY;
        else if (!read_at(context, mm_iso_sector_offset(record->sector), data, record->bytes))
            result = MM_ISO_READ_FAILED;
    }
    while (result == MM_ISO_OK)
    {
        MMIsoRecord entry;
        result = mm_iso_next_record(image_bytes, data, record->bytes, &position, &entry);
        if (result == MM_ISO_OK)
            result = admit_record(loaded, &entry);
    }
    free(data);
    if (result != MM_ISO_END)
    {
        mm_iso_directory_destroy(loaded);
        return result;
    }
    *directory = loaded;
    return MM_ISO_OK;
}

void mm_iso_directory_destroy(MMIsoDirectory *directory)
{
    if (directory)
    {
        free(directory->entries);
        free(directory);
    }
}

size_t mm_iso_directory_count(const MMIsoDirectory *directory)
{
    return directory->count;
}

const MMIsoRecord *mm_iso_directory_at(const MMIsoDirectory *directory, size_t index)
{
    return &directory->entries[index];
}

static const MMIsoRecord *find_record(const MMIsoDirectory *directory, const char *name, size_t length)
{
    char key[MM_ISO_NAME_MAX + 1];
    int found;
    size_t position;
    if (!directory)
        return NULL;
    memcpy(key, name, length);
    key[length] = '\0';
    position = directory_position(directory, key, &found);
    return found ? &directory->entries[directory->ordered[position]] : NULL;
}

const MMIsoRecord *mm_iso_find_folder(const MMIsoDirectory *directory, const char *name, size_t length)
{
    const MMIsoRecord *record;
    if (!mm_iso_leaf(name, length))
        return NULL;
    record = find_record(directory, name, length);
    return record && record->directory ? record : NULL;
}

MMIsoResult mm_iso_select_file(const MMIsoDirectory *directory, const char *name, size_t length,
                               const MMIsoRecord **record)
{
    const MMIsoRecord *selected;
    if (!mm_iso_leaf(name, length))
        return MM_ISO_REQUEST_NAME;
    selected = find_record(directory, name, length);
    if (!selected || selected->directory || !selected->bytes || selected->bytes > MM_ISO_REQUEST_MAX_BYTES)
        return MM_ISO_REQUEST_FILE;
    *record = selected;
    return MM_ISO_OK;
}

MMIsoResult mm_iso_read_members(MMWide image_bytes, MMIsoReadAt read_at, void *context,
    const MMIsoRecord *root_record, const MMIsoMemberRequests *requests, size_t *failed_request)
{
    MMIsoDirectory *root, *entries = NULL;
    const MMIsoRecord *folder;
    size_t index;
    MMIsoResult result = mm_iso_read_directory(image_bytes, read_at, context, root_record, &root);
    if (result != MM_ISO_OK)
        return result;
    folder = mm_iso_find_folder(root, requests->directory, requests->directory_length);
    if (folder)
        result = mm_iso_read_directory(image_bytes, read_at, context, folder, &entries);
    mm_iso_directory_destroy(root);
    if (result != MM_ISO_OK)
        return result;
    for (index = 0; index < requests->count; ++index)
    {
        size_t length;
        const char *name = requests->name_at(requests->context, index, &length);
        const MMIsoRecord *file;
        result = mm_iso_select_file(entries, name, length, &file);
        if (result == MM_ISO_OK)
        {
            void *buffer = requests->buffer_at(requests->context, index, file->bytes);
            if (!buffer)
                result = MM_ISO_MEMORY;
            else if (!read_at(context, mm_iso_sector_offset(file->sector), buffer, file->bytes))
                result = MM_ISO_READ_FAILED;
        }
        if (result != MM_ISO_OK)
        {
            *failed_request = index;
            break;
        }
    }
    mm_iso_directory_destroy(entries);
    return result;
}
