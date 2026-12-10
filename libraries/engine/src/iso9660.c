/* Licensed under the MIT License. */
#include "mm/iso9660.h"
#include <string.h>

static MMWide sector_offset(MMU32 sector)
{
    MMWide offset;
    offset.low = sector << 11;
    offset.high = (MMI32)(sector >> 21);
    return offset;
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

static MMIsoResult decode_record(MMWide image_bytes, const unsigned char *p, size_t available, MMIsoRecord *record)
{
    size_t length;
    const unsigned char *name, *version;
    MMWide size, end;
    if (available < 34 || p[0] < 34 || p[0] > available || p[32] > p[0] - 33 || p[1] || p[26] || p[27] ||
        (p[25] & 0x80))
        return MM_ISO_RECORD;
    if (!both32(p + 2, &record->sector) || !both32(p + 10, &record->bytes))
        return MM_ISO_ENDIAN;
    size.low = record->bytes;
    size.high = 0;
    end = mm_wide_add(sector_offset(record->sector), size);
    if (mm_wide_compare(end, image_bytes) > 0)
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
    if (mm_wide_compare(sector_offset(17), image_bytes) > 0)
        return MM_ISO_SHORT_IMAGE;
    for (sector = 16; sector < 80 && mm_wide_compare(sector_offset(sector + 1), image_bytes) <= 0; ++sector)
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
        if (mm_wide_compare(sector_offset(volume_sectors), image_bytes) > 0)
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
