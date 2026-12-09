#ifndef MM_BROWSER_THUMBNAIL_H
#define MM_BROWSER_THUMBNAIL_H
#include "collections.h"
#include "filename_frame.h"
#include "source.h"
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

typedef struct MMBrowserThumbnailFiles
{
    void *context;
    const MMFilenameEnumHost *filesystem;
    MMI32 archive_type;
    /* Negative results abort. access uses MM_SOURCE_*; a null output queries
     * availability. Names and filename views are borrowed during each call.
     * A successful open transfers one cache reference. */
    int (*source_for_name)(void *, const void *name, MMU32 count, MMI32 *sid);
    int (*source_at)(void *, MMU32 index, MMI32 *sid);
    int (*access)(void *, MMI32 sid, const MMFilenameValue *output);
    int (*has_archives)(void *, MMI32 sid);
    int (*archive_at)(void *, MMI32 sid, MMU32 index, const MMFilenameValue *output);
    int (*open)(void *, MMFilenameValue *name, MMI32 budget, MMResourceCache **);
} MMBrowserThumbnailFiles;

typedef struct MMBrowserThumbnailScan
{
    const MMBrowserThumbnailFiles *files;
    unsigned unit;
    MMFilenameScan siblings, archives;
    MMSourcePath product, parent, directory, selected;
} MMBrowserThumbnailScan;

/* Begin prepares the product directory at a stable scan address. Run discovery
 * or population once and close on every exit, including an aborted visit.
 * Services outlive the scan. The supplied product view is copied by begin. */
int mm_browser_thumbnail_begin(MMBrowserThumbnailScan *, const MMBrowserThumbnailFiles *, const MMFilenameValue *);
void mm_browser_thumbnail_close(MMBrowserThumbnailScan *);
/* The selected name is borrowed for the callback. Zero stops discovery. */
typedef int (*MMBrowserThumbnailFileVisit)(void *, MMFilenameValue *name, MMI32 sid);
int mm_browser_thumbnail_discover(MMBrowserThumbnailScan *, int resolve_product_source,
                                 MMBrowserThumbnailFileVisit, void *);

typedef struct MMBrowserThumbnailList
{
    MMU32 root_type, root_number, child_type, first_row;
    MMResourceManager *manager;
    MMI32 budget;
    void *context;
    int (*add_row)(void *, const MMBrowserThumbnailRow *);
    int (*add_label)(void *, const MMStringValue *); /* The name is borrowed during this call. */
    unsigned name_unit;
    int (*remove_label)(void *);
    int (*add_actor_graphic)(void *, MMU32 template_number, MMU32 graphic);
    void (*missing_actor_graphic)(void *);
} MMBrowserThumbnailList;

/* Scan product, legacy siblings and then managed sources in registration order.
 * An ordinary list skips unreadable files and attaches caches with matching
 * roots. The roll call uses add_actor_graphic, requires readable files, and
 * attaches each cache regardless of its roots. A rejected child is skipped.
 * A rejected root or negative callback aborts. Earlier rows remain published. */
int mm_browser_thumbnail_populate(MMBrowserThumbnailScan *, const MMBrowserThumbnailList *);

#ifdef __cplusplus
}
#endif
#endif
