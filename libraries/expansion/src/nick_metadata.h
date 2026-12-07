#ifndef MM_NICK_METADATA_H
#define MM_NICK_METADATA_H

#include "mm/chunky_file.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMNickArchiveRole
{
    MM_NICK_UNCHANGED,
    MM_NICK_BACKGROUND_CONTENT,
    MM_NICK_BACKGROUND_BROWSER,
    MM_NICK_MATERIAL_BROWSER,
    MM_NICK_MATERIAL_CONTENT,
    MM_NICK_PROP_BROWSER,
    MM_NICK_SOUND_BROWSER,
    MM_NICK_TEMPLATE_CONTENT
} MMNickArchiveRole;

typedef struct MMNickBrowserRow
{
    MMU32 number, incoming;
    int removed;
} MMNickBrowserRow;

int mm_nick_has_browser_plan(MMNickArchiveRole);
/* Rows match the source archive index. On failure, discard the entire plan. */
const char *mm_nick_browser_plan(const MMChunkAccess *, MMNickArchiveRole, MMNickBrowserRow *rows);
const char *mm_nick_rewrite_material(MMNickArchiveRole, MMU32 type, MMU32 id, unsigned char *, size_t);
/* Returns the original name, a static replacement, or a name in the supplied
 * scratch buffer. When it returns the original, its length is unchanged. */
const char *mm_nick_rewrite_name(MMNickArchiveRole, MMU32 type, MMU32 id, char *, size_t, char numeric_name[16]);
void mm_nick_rewrite_link(MMNickArchiveRole, MMU32 type, MMU32 id, MMChunkChild *);

#ifdef __cplusplus
}
#endif

#endif
