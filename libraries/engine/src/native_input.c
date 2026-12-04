/* Licensed under the MIT License. */
#include "native_input_platform.h"
#include "mm/native_files.h"

void mm_native_input_close(MMNativeInput *input)
{
    mm_native_file_close(input->file);
    input->file = NULL;
    input->length.low = 0;
    input->length.high = 0;
}

static int contains(MMWide extent, MMWide offset, MMWide length)
{
    return offset.high >= 0 && length.high >= 0 && mm_wide_compare(offset, extent) <= 0 &&
           mm_wide_compare(length, mm_wide_subtract(extent, offset)) <= 0;
}

int mm_native_input_range(const MMNativeInput *input, MMWide offset, MMWide length, MMNativeInputRange *range)
{
    if (!input->file || !contains(input->length, offset, length))
        return 0;
    range->input = input;
    range->offset = offset;
    range->length = length;
    return 1;
}

int mm_native_input_read_at(void *context, MMWide offset, void *bytes, size_t count)
{
    const MMNativeInputRange *range = context;
    const size_t high = (count >> 16) >> 16;
    unsigned char *output = bytes;
    MMWide amount, position;
    if (high > 0x7fffffffUL)
        return 0;
    amount.low = (MMU32)count;
    amount.high = (MMI32)high;
    if (!contains(range->length, offset, amount))
        return 0;
    position = mm_wide_add(range->offset, offset);
    amount.high = 0;
    while (count)
    {
        amount.low = count > 1024UL * 1024 ? 1024UL * 1024 : (MMU32)count;
        if (!mm_native_input_read_block(range->input->file, position, output, amount.low))
            return 0;
        position = mm_wide_add(position, amount);
        output += amount.low;
        count -= amount.low;
    }
    return 1;
}
