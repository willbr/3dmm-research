#ifndef MM_BROWSER_THUMBNAIL_H
#define MM_BROWSER_THUMBNAIL_H
#include "collections.h"
#include "string_table.h"
#include "tag.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MM_BROWSER_THUMBNAIL_ANY 0xffffffffUL
typedef struct MMBrowserThumbnail
{
    MMU32 type, value, graphic;
    int has_graphic;
} MMBrowserThumbnail;

typedef int (*MMBrowserThumbnailVisit)(void *, MMU32 type, MMU32 number, MMU32 slot);

typedef struct MMBrowserThumbnailRow
{
    MMTag tag;
    MMU32 graphic, slot, label_index;
} MMBrowserThumbnailRow;

typedef enum MMBrowserThumbnailKey
{
    MM_BROWSER_THUMBNAIL_BY_INDEX = 1,
    MM_BROWSER_THUMBNAIL_BY_CHILD,
    MM_BROWSER_THUMBNAIL_BY_CHUNK
} MMBrowserThumbnailKey;

/* Child browsers sort by thumbnail slot across sources, but select by the
 * child ID stored in the tag. Chunk browsers sort within contiguous source
 * runs. Equal keys keep the first row. Named rows initially reference labels
 * in insertion order. Publish both collection views after sorting. */
int mm_browser_thumbnail_sort(MMArray *, MMStringTable *labels, MMBrowserThumbnailKey,
                              MMI32 preferred_source, int *preferred_source_conflict);
long mm_browser_thumbnail_find(const MMArray *, MMBrowserThumbnailKey, MMI32 value, MMI32 source);
int mm_browser_thumbnail_selection(const MMArray *, MMBrowserThumbnailKey, long index, MMI32 *value, MMI32 *source);
/* Style thumbnails use the tag type as a mask, with the last match winning. */
long mm_browser_thumbnail_find_style(const MMArray *, MMU32 style);

/* Resolve a specific root, or the first row of its type for an unnumbered query. */
int mm_browser_thumbnail_first(const MMChunkAccess *, MMU32 type, MMU32 number, MMU32 *position);
/* With a child type, visit the matching children of the selected root and skip
 * failed visitors. With a zero child type, visit consecutive roots of the same
 * type and stop on a failed visitor. Structural errors stop either scan. */
int mm_browser_thumbnail_visit(const MMChunkAccess *, MMU32 first, MMU32 child_type,
                               MMBrowserThumbnailVisit, void *context);
/* Decode the 12-byte .THD record. The last word is a number or a slot according
 * to the query. A missing slot-zero GOKD uses that word as its graphic number. */
int mm_browser_thumbnail_decode(const MMReadStream *, MMBrowserThumbnail *);
int mm_browser_thumbnail_read(MMResourceCache *, MMU32 type, MMU32 number, MMBlockTransform,
                              MMBrowserThumbnail *);

#ifdef __cplusplus
}
#endif
#endif
