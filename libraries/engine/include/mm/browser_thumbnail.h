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
 * visitors returning zero. With a zero child type, visit consecutive roots of
 * the same type and stop on zero. Negative results and structural errors stop
 * either scan. */
int mm_browser_thumbnail_visit(const MMChunkAccess *, MMU32 first, MMU32 child_type,
                               MMBrowserThumbnailVisit, void *context);
/* Decode the 12-byte .THD record. The last word is a number or a slot according
 * to the query. A missing slot-zero GOKD uses that word as its graphic number. */
int mm_browser_thumbnail_decode(const MMReadStream *, MMBrowserThumbnail *);
int mm_browser_thumbnail_read(MMResourceCache *, MMU32 type, MMU32 number, MMBlockTransform,
                              MMBrowserThumbnail *);

typedef enum MMBrowserThumbnailFileAction
{
    MM_BROWSER_THUMBNAIL_DIRECTORY_SOURCE,
    MM_BROWSER_THUMBNAIL_BEGIN_LEGACY,
    MM_BROWSER_THUMBNAIL_NEXT_LEGACY,
    MM_BROWSER_THUMBNAIL_LEGACY_ACCESS,
    MM_BROWSER_THUMBNAIL_SOURCE_AT,
    MM_BROWSER_THUMBNAIL_MANAGED_ACCESS,
    MM_BROWSER_THUMBNAIL_HAS_ARCHIVES,
    MM_BROWSER_THUMBNAIL_BEGIN_FILES,
    MM_BROWSER_THUMBNAIL_NEXT_FILE,
    MM_BROWSER_THUMBNAIL_NEXT_ARCHIVE
} MMBrowserThumbnailFileAction;

typedef struct MMBrowserThumbnailFile
{
    MMI32 sid;
    MMU32 index;
    int is_product, is_thumbnail;
} MMBrowserThumbnailFile;

typedef struct MMBrowserThumbnailFiles
{
    void *context;
    /* Filesystem cursors and selected path belong to the host. The product
     * directory stream is open on entry. Negative results abort and access
     * uses MM_SOURCE_*.
     * A successful open transfers a cache reference to the caller. */
    int (*file)(void *, MMBrowserThumbnailFileAction, MMBrowserThumbnailFile *);
    int (*open)(void *, MMI32 budget, MMResourceCache **);
} MMBrowserThumbnailFiles;

/* Visit the selected file in the host's cursor. Returning zero stops discovery. */
typedef int (*MMBrowserThumbnailFileVisit)(void *, const MMBrowserThumbnailFile *);
int mm_browser_thumbnail_discover(const MMBrowserThumbnailFiles *, int resolve_product_source,
                                 MMBrowserThumbnailFileVisit, void *);

typedef struct MMBrowserThumbnailList
{
    MMU32 root_type, root_number, child_type, first_row;
    MMResourceManager *manager;
    MMI32 budget;
    void *context;
    int (*add_row)(void *, const MMBrowserThumbnailRow *);
    int (*add_label)(void *, MMResourceCache *, MMU32 type, MMU32 number);
    int (*remove_label)(void *);
    int (*add_actor_graphic)(void *, MMU32 template_number, MMU32 graphic);
    void (*missing_actor_graphic)(void *);
} MMBrowserThumbnailList;

/* Scan product, legacy siblings and then managed sources in registration order.
 * An ordinary list skips unreadable files and attaches caches with matching
 * roots. The roll call uses add_actor_graphic, requires readable files, and
 * attaches each cache regardless of its roots. A rejected child is skipped.
 * A rejected root or negative callback aborts. Earlier rows remain published. */
int mm_browser_thumbnail_populate(const MMBrowserThumbnailFiles *, const MMBrowserThumbnailList *);

#ifdef __cplusplus
}
#endif
#endif
