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

size_t mm_native_input_read_some_at(const MMNativeInput *input, MMWide offset, void *bytes, size_t capacity)
{
    const MMWide limit = {0xffffffffUL, 0x7fffffffL};
    const size_t block_size = 1024UL * 1024;
    unsigned char *output = bytes;
    size_t total = 0;
    if (!input->file || offset.high < 0 || !bytes)
        return 0;
    while (total < capacity)
    {
        MMWide remaining = mm_wide_subtract(limit, offset);
        size_t count = capacity - total;
        MMWide amount;
        MMU32 transferred;
        amount.low = count > block_size ? (MMU32)block_size : (MMU32)count;
        amount.high = 0;
        if (!remaining.high && amount.low > remaining.low)
            amount.low = remaining.low;
        if (!amount.low)
            break;
        transferred = mm_native_input_read_block(input->file, offset, output + total, amount.low);
        total += transferred;
        if (transferred != amount.low)
            break;
        offset = mm_wide_add(offset, amount);
    }
    return total;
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
    MMWide amount;
    if (high > 0x7fffffffUL)
        return 0;
    amount.low = (MMU32)count;
    amount.high = (MMI32)high;
    if (!contains(range->length, offset, amount))
        return 0;
    return mm_native_input_read_some_at(range->input, mm_wide_add(range->offset, offset), bytes, count) == count;
}
