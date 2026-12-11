/* Licensed under the MIT License. */
#ifndef MM_ENGINE_NATIVE_INPUT_PLATFORM_H
#define MM_ENGINE_NATIVE_INPUT_PLATFORM_H
#include "mm/native_input.h"

/* Return bytes read from the checked position, up to the checked count. */
MMU32 mm_native_input_read_block(void *file, MMWide position, void *bytes, MMU32 count);

#endif
