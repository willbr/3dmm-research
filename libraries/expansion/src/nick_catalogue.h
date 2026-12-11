/* Licensed under the MIT License. */
#ifndef MM_NICK_CATALOGUE_H
#define MM_NICK_CATALOGUE_H
#include "mm/nick_sources.h"
#include "nick_metadata.h"

typedef struct NickArchiveSource
{
    const char *disc;
    MMNickArchiveRole role;
} NickArchiveSource;

extern const NickArchiveSource mm_nick_archives[MM_NICK_ARCHIVE_COUNT];

#endif
