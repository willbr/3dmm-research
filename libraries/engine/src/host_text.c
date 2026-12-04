/* Licensed under the MIT License. */
#include "mm/text.h"
#include <stdlib.h>
#include <string.h>

enum { TEXT_SCRATCH_UNITS = 256 };

int mm_text_host_to_utf8(const MMTextHost *host, const void *text, size_t count, unsigned unit, int font_name,
                        void *context, int (*write)(void *, const char *, size_t))
{
    unsigned short scratch[TEXT_SCRATCH_UNITS], *units = scratch;
    size_t length, i;
    int ok = 0;
    if ((unit != 1 && unit != 2) || count > 2147483647UL || (!text && count))
        return 0;
    if (!count)
        return !font_name;
    length = unit == 1 ? mm_text_utf16(host, text, count, MM_TEXT_WINDOWS, NULL, 0) : count;
    if (!length || length > (size_t)-1 / sizeof(*units))
        return 0;
    if (length > TEXT_SCRATCH_UNITS)
    {
        units = malloc(length * sizeof(*units));
        if (!units)
            return 0;
    }
    if (unit == 2)
        memcpy(units, text, length * sizeof(*units));
    else if (mm_text_utf16(host, text, count, MM_TEXT_WINDOWS, units, length) != length)
        goto done;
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

static int write_ansi_name(const MMTextHost *host, const unsigned short *units, size_t count,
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
    ok = mm_text_ansi_from_units(host, units, count, ansi, bytes, 1) == bytes && write(context, ansi, bytes) > 0;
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
            ok = write_ansi_name(host, units, count, context, write);
    }
    if (units != scratch)
        free(units);
    return ok;
}
