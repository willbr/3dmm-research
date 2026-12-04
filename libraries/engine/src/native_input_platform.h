/* Licensed under the MIT License. */
#ifndef MM_ENGINE_NATIVE_INPUT_PLATFORM_H
#define MM_ENGINE_NATIVE_INPUT_PLATFORM_H
#include "mm/native_input.h"

/* The range adapter has checked position and count before calling this. */
int mm_native_input_read_block(void *file, MMWide position, void *bytes, MMU32 count);

#endif
