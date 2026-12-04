#ifndef MM_CONTENT_STOCK_CONTENT_H
#define MM_CONTENT_STOCK_CONTENT_H

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMStockLocation
{
    MM_STOCK_CONTENT, MM_STOCK_ADJACENT, MM_STOCK_MANAGED, MM_STOCK_EXTERNAL
} MMStockLocation;

typedef enum MMStockStatus
{
    MM_STOCK_ERROR = -1, MM_STOCK_MISSING, MM_STOCK_INVALID, MM_STOCK_READY
} MMStockStatus;

typedef enum MMStockLayout
{
    MM_STOCK_LOOSE, MM_STOCK_MEDIA, MM_STOCK_CATALOGUE
} MMStockLayout;

/* The child is NULL when probing a managed or previously inspected
 * external installation. A directory probe reports existence. */
typedef MMStockStatus (*MMStockProbe)(void *, MMStockLocation, const char *child);
typedef struct MMStockMount
{
    void *context;
    MMStockProbe probe;
    /* Return positive when the source is mounted, zero for an empty
     * directory, or negative for a failure. */
    int (*mount)(void *, MMStockLocation, const char *child, const char *source);
} MMStockMount;

/* The first existing child wins. Never try the second child after an error.
 * On a match, borrow its name from first or second. */
MMStockStatus mm_stock_find_directory(MMStockProbe, void *, MMStockLocation,
                                      const char *first, const char *second, const char **child);

/* Media uses the adjacent title directory. Enabled loose packs prefer a
 * managed generation, then try the short-name directory before the title at
 * each root. An empty first root can fall back to the adjacent root. Studio
 * uses its inspected external candidate. An invalid managed generation
 * suppresses all fallback. Return zero on a probe or mount failure. */
int mm_stock_mount_expansion(MMStockLayout, int enabled, int remove, const char *title, const char *folder,
                             const MMStockMount *);

#ifdef __cplusplus
}
#endif
#endif
