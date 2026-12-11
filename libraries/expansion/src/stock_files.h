/* Licensed under the MIT License. */
#ifndef MM_STOCK_FILES_H
#define MM_STOCK_FILES_H
#include <stddef.h>

char *mm_stock_path_utf8(const char *directory, const char *leaf);
int mm_stock_write_path_utf8(const char *path, const void *bytes, size_t size);

#endif
