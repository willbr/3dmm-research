/* Licensed under the MIT License. */
#include "mm/text.h"
#include <stdlib.h>
#include <string.h>

enum { TEXT_SCRATCH_UNITS = 256 };

static int valid_host_text(const void *text, size_t count, unsigned unit)
{
    return (unit == 1 || unit == 2) && count <= 2147483647UL && (text || !count);
}

static unsigned short *host_units(const MMTextHost *host, const void *text, size_t count, unsigned unit,
                                  unsigned short *scratch, size_t *out_length)
{
    unsigned short *units = scratch;
    const size_t length = unit == 1 ? mm_text_utf16(host, text, count, MM_TEXT_WINDOWS, NULL, 0) : count;
    if (!length || length > (size_t)-1 / sizeof(*units))
        return NULL;
    if (length > TEXT_SCRATCH_UNITS)
    {
        units = malloc(length * sizeof(*units));
        if (!units)
            return NULL;
    }
    if (unit == 2)
        memcpy(units, text, length * sizeof(*units));
    else if (mm_text_utf16(host, text, count, MM_TEXT_WINDOWS, units, length) != length)
    {
        if (units != scratch)
            free(units);
        return NULL;
    }
    *out_length = length;
    return units;
}

int mm_text_host_to_utf8(const MMTextHost *host, const void *text, size_t count, unsigned unit, int font_name,
                        void *context, int (*write)(void *, const char *, size_t))
{
    unsigned short scratch[TEXT_SCRATCH_UNITS], *units;
    size_t length, i;
    int ok = 0;
    if (!valid_host_text(text, count, unit))
        return 0;
    if (!count)
        return !font_name;
    units = host_units(host, text, count, unit, scratch, &length);
    if (!units)
        return 0;
    if (font_name)
        for (i = 0; i < length; ++i)
            if (!units[i])
                goto done;
    ok = mm_text_encode_utf8(units, length, context, write) == 1;
done:
    if (units != scratch)
        free(units);
    return ok;
}

static int write_ansi(const MMTextHost *host, const unsigned short *units, size_t count, int exact,
                      void *context, int (*write)(void *, const void *, size_t))
{
    char scratch[TEXT_SCRATCH_UNITS], *ansi = scratch;
    const size_t bytes = mm_text_ansi_from_units(host, units, count, NULL, 0, 0);
    int ok;
    if (!bytes)
        return 0;
    if (bytes > sizeof(scratch))
    {
        ansi = malloc(bytes);
        if (!ansi)
            return 0;
    }
    ok = mm_text_ansi_from_units(host, units, count, ansi, bytes, exact) == bytes && write(context, ansi, bytes) > 0;
    if (ansi != scratch)
        free(ansi);
    return ok;
}

int mm_text_name_from_utf8(const MMTextHost *host, const char *utf8, size_t length, unsigned unit,
                          void *context, int (*write)(void *, const void *, size_t))
{
    unsigned short scratch[TEXT_SCRATCH_UNITS], *units = scratch;
    size_t count;
    int ok = 0;
    if ((unit != 1 && unit != 2) || !utf8 || !length || length > 2147483647UL ||
        length > (size_t)-1 / sizeof(*units) || memchr(utf8, 0, length))
        return 0;
    if (length > TEXT_SCRATCH_UNITS)
    {
        units = malloc(length * sizeof(*units));
        if (!units)
            return 0;
    }
    if (mm_text_read_utf8(utf8, length, units, length, &count) == 1)
    {
        if (unit == 2)
            ok = write(context, units, count * sizeof(*units)) > 0;
        else
            ok = write_ansi(host, units, count, 1, context, write);
    }
    if (units != scratch)
        free(units);
    return ok;
}

typedef struct CharacterSink
{
    void *context;
    int (*write)(void *, MMU32);
} CharacterSink;

static int byte_characters(void *context, const void *text, size_t count)
{
    const CharacterSink *sink = context;
    const unsigned char *bytes = text;
    size_t i;
    for (i = 0; i < count; ++i)
        if (sink->write(sink->context, bytes[i]) <= 0)
            return 0;
    return 1;
}

static int unicode_characters(const unsigned short *units, size_t count, const CharacterSink *sink)
{
    size_t i;
    MMU32 value;
    for (i = 0; i < count; ++i)
    {
        value = units[i];
        if (value >= 0xd800 && value <= 0xdfff)
        {
            if (value <= 0xdbff && i + 1 < count && units[i + 1] >= 0xdc00 && units[i + 1] <= 0xdfff)
                value = 0x10000UL + ((value - 0xd800UL) << 10) + units[++i] - 0xdc00UL;
            else
                value = 0xfffd;
        }
        if (sink->write(sink->context, value) <= 0)
            return 0;
    }
    return 1;
}

int mm_text_host_characters(const MMTextHost *host, const void *text, size_t count, unsigned unit, int byte_charmap,
                           void *context, int (*write)(void *, MMU32))
{
    unsigned short scratch[TEXT_SCRATCH_UNITS], *units;
    CharacterSink sink;
    size_t length;
    int ok;
    if (!valid_host_text(text, count, unit))
        return 0;
    if (!count)
        return 1;
    sink.context = context;
    sink.write = write;
    if (byte_charmap && unit == 1)
        return byte_characters(&sink, text, count);
    units = host_units(host, text, count, unit, scratch, &length);
    if (!units)
        return 0;
    ok = byte_charmap ? write_ansi(host, units, length, 0, &sink, byte_characters)
                     : unicode_characters(units, length, &sink);
    if (units != scratch)
        free(units);
    return ok;
}
