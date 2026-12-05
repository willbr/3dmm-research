/* Licensed under the MIT License. */
#include "mm/font_sfnt.h"
#include <string.h>

static void put_word(unsigned char *bytes, MMU32 word)
{
    bytes[0] = (unsigned char)(word >> 24);
    bytes[1] = (unsigned char)(word >> 16);
    bytes[2] = (unsigned char)(word >> 8);
    bytes[3] = (unsigned char)word;
}

static MMU32 checksum(const unsigned char *bytes, MMU32 count)
{
    MMU32 sum = 0;
    for (; count; bytes += 4, count -= 4)
        sum += ((MMU32)bytes[0] << 24) | ((MMU32)bytes[1] << 16) | ((MMU32)bytes[2] << 8) | bytes[3];
    return sum;
}

static MMU32 table_count(const unsigned char *header)
{
    return ((MMU32)header[4] << 8) | header[5];
}

int mm_font_sfnt_rebuild(const MMFontSfntHost *host)
{
    const MMU32 limit = 0x7fffffffUL;
    unsigned char header[12], tag[4];
    unsigned char *data, *entry;
    MMU32 tables, size, offset, length, padded, head = 0, i;

    if (host->read(host->context, NULL, header, 12) != 12)
        return 0;
    tables = table_count(header);
    if (!tables)
        return 0;
    size = 12 + 16 * tables;
    if ((size_t)size != size)
        return 0;
    data = host->resize(host->context, (size_t)size);
    if (!data || host->read(host->context, NULL, data, size) != size || table_count(data) != tables)
        return 0;

    for (i = 0; i < tables; ++i)
    {
        /* Collection offsets are relative to the original collection. The
         * host reads each table from the selected face by tag instead. */
        entry = data + 12 + 16 * i;
        memcpy(tag, entry, sizeof(tag));
        offset = size;
        length = host->read(host->context, tag, NULL, 0);
        if (length > limit - offset)
            return 0;
        padded = (offset + length + 3) & (MMU32)0xfffffffcUL;
        if (padded > limit || (size_t)padded != padded)
            return 0;
        if (padded != size)
        {
            data = host->resize(host->context, (size_t)padded);
            if (!data || host->read(host->context, tag, data + offset, length) != length)
                return 0;
            memset(data + offset + length, 0, (size_t)(padded - offset - length));
        }
        if (length >= 12 && memcmp(tag, "head", sizeof(tag)) == 0)
        {
            head = offset;
            put_word(data + head + 8, 0);
        }
        entry = data + 12 + 16 * i;
        put_word(entry + 4, checksum(data + offset, padded - offset));
        put_word(entry + 8, offset);
        put_word(entry + 12, length);
        size = padded;
    }
    if (head)
        put_word(data + head + 8, 0xB1B0AFBAUL - checksum(data, size));
    return 1;
}
