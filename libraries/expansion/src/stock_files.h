/* Licensed under the MIT License. */
#ifndef MM_STOCK_FILES_H
#define MM_STOCK_FILES_H
#include "mm/nick_import.h"

char *mm_stock_path_utf8(const char *directory, const char *leaf);
int mm_stock_write_path_utf8(const char *path, const void *bytes, size_t size);
int mm_stock_allocate_buffer(void *context, size_t size, void **bytes);
MMNickReadResult mm_stock_read_path_utf8(const char *path, MMU32 limit, MMNickFixupBuffer *, int *native_error);

#endif
