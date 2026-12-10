/* Licensed under the MIT License. */
#ifndef MM_NICK_CATALOGUE_H
#define MM_NICK_CATALOGUE_H
#include "mm/nick_sources.h"
#include "nick_metadata.h"

typedef struct NickArchiveNames
{
    const char *disc, *expansion;
    MMNickArchiveRole role;
} NickArchiveNames;

extern const NickArchiveNames mm_nick_archives[MM_NICK_ARCHIVE_COUNT];

#endif
