/* Licensed under the MIT License. */
#ifndef MM_TEST_STOCK_ISO_FIXTURE_H
#define MM_TEST_STOCK_ISO_FIXTURE_H
#include "mm/native_stdio.h"
#include "mm/stock_iso.h"
#include <string.h>

static void stock_iso_words(unsigned char *field, MMU32 value)
{
    unsigned byte;
    for (byte = 0; byte < 4; ++byte)
    {
        field[byte] = field[7 - byte] = (unsigned char)value;
        value >>= 8;
    }
}

static size_t stock_iso_record(unsigned char *record, const char *name, unsigned length, MMU32 sector, MMU32 bytes,
                               int directory)
{
    const unsigned count = 33 + length + !(length % 2);
    record[0] = (unsigned char)count;
    stock_iso_words(record + 2, sector);
    stock_iso_words(record + 10, bytes);
    record[25] = directory ? 2 : 0;
    record[28] = record[31] = 1;
    record[32] = (unsigned char)length;
    memcpy(record + 33, name, length);
    return count;
}

static int write_stock_iso_fixture_bytes(const char *path, const void *payload, size_t bytes)
{
    enum { SECTOR = 2048, SECTORS = 32 };
    const MMStockExpansionDefinition *pack = mm_stock_expansion_definition(MM_STOCK_DORAEMON);
    unsigned char image[SECTOR * SECTORS];
    unsigned char *volume = image + 16 * SECTOR, *entries = image + 21 * SECTOR;
    size_t index;
    FILE *file;
    int complete;
    if (bytes > SECTOR || pack->archive_count > SECTORS - 22)
        return 0;
    memset(image, 0, sizeof(image));
    memcpy(volume, "\001CD001\001", 7);
    stock_iso_words(volume + 80, SECTORS);
    volume[129] = volume[130] = 8;
    stock_iso_record(volume + 156, "", 1, 20, SECTOR, 1);
    stock_iso_record(image + 20 * SECTOR, "CONTENTS", 8, 21, SECTOR, 1);
    for (index = 0; index < pack->archive_count; ++index)
    {
        const size_t length = strlen(pack->archives[index]);
        char name[32];
        memcpy(name, pack->archives[index], length);
        memcpy(name + length, ";1", 2);
        entries += stock_iso_record(entries, name, (unsigned)length + 2, (MMU32)index + 22, (MMU32)bytes, 0);
        memcpy(image + (22 + index) * SECTOR, payload, bytes);
    }
    file = mm_native_stdio_open_output_utf8(path);
    if (!file)
        return 0;
    complete = fwrite(image, 1, sizeof(image), file) == sizeof(image);
    return fclose(file) == 0 && complete;
}

static int write_stock_iso_fixture(const char *path, const char *payload)
{
    return write_stock_iso_fixture_bytes(path, payload, strlen(payload));
}
#endif
