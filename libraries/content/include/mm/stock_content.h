#ifndef MM_CONTENT_STOCK_CONTENT_H
#define MM_CONTENT_STOCK_CONTENT_H

#include "mm/content_vfs.h"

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

enum { MM_STOCK_CONTENT_ROOT_LIMIT = 255 };

/* Validate a counted native content-root candidate. An empty path leaves
 * discovery enabled. A nonempty path must be absolute, fit the limit and
 * contain no zero code units. unit is 1 or 2; this check does no I/O. */
int mm_stock_content_root_valid(const void *path, size_t length, unsigned unit, int windows);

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

typedef enum MMStockRetailLayout
{
    MM_STOCK_RETAIL_DIRECT, MM_STOCK_RETAIL_DISCOVER
} MMStockRetailLayout;

typedef int MMStockRetailVisit(void *, const char *child);

typedef struct MMStockRetailMount
{
    void *context;
    /* Probes return positive for a match, zero for absence, negative on error. */
    int (*root_exists)(void *);
    int (*file_exists)(void *, const char *name);
    /* Visit immediate child directories in host order, lending each name.
     * Return one on completion, zero when the visitor stops, minus one on error. */
    int (*scan_directories)(void *, MMStockRetailVisit *, void *visitor);
    /* A NULL child selects the root. Return the same status as MMStockMount. */
    int (*mount)(void *, const char *child, const char *source);
} MMStockRetailMount;

/* Honour an explicit directory, or look for a retail archive in the root
 * before trying alias-matched children in host order. An empty child can
 * fall through to the next child. Return zero only for a host failure. */
int mm_stock_mount_retail(MMStockRetailLayout, const MMStockRetailMount *);

typedef enum MMStockExpansion
{
    MM_STOCK_NICK = 0, MM_STOCK_DORAEMON, MM_STOCK_FRANKIE, MM_STOCK_EXPANSION_COUNT,
    MM_STOCK_UNKNOWN_EXPANSION = -1
} MMStockExpansion;

/* Nickelodeon image fixups store archive positions in this order. */
enum { MM_NICK_ARCHIVE_COUNT = 10 };

typedef struct MMStockExpansionDefinition
{
    const char *key, *label, *source_title, *source_folder;
    int default_source_id;
    const char *const *archives;
    size_t archive_count;
} MMStockExpansionDefinition;

/* Borrow the static definition. An unknown expansion returns NULL. */
const MMStockExpansionDefinition *mm_stock_expansion_definition(MMStockExpansion);

/* Studio recognizes the legacy long and short names for each expansion. */
MMStockExpansion mm_stock_expansion_identify(const char *, size_t);

/* Select the title directory before the short name, then check its immediate
 * regular files against the required archives. An incomplete directory is
 * INVALID and retains its child name. A missing directory has no child.
 * On an MM_VFS error, both outputs are untouched. */
int mm_stock_inspect_external(MMStockProbe, MMVfsDirectoryRead *, void *context, const char *title,
                              const char *folder, const char *const *required, size_t required_count,
                              MMStockStatus *status, const char **child);

typedef enum MMStockAccess
{
    MM_STOCK_ACCESS_LEGACY, MM_STOCK_ACCESS_AVAILABLE, MM_STOCK_ACCESS_DISABLED, MM_STOCK_ACCESS_MISSING
} MMStockAccess;

typedef struct MMStockAccessState
{
    int enabled, remove;
    MMStockStatus managed, external;
    const char *managed_path;
} MMStockAccessState;

/* Try the short name before the title. The inspected states follow stock
 * expansion order and use READY, INVALID or MISSING. Assign the borrowed
 * managed path only for AVAILABLE or MISSING access. */
MMStockAccess mm_stock_resolve_access(const char *short_name, size_t short_length, const char *title,
                                      size_t title_length, const MMStockAccessState[MM_STOCK_EXPANSION_COUNT],
                                      const char **path);

typedef struct MMStockProduct
{
    const void *id, *title;
    size_t id_length, title_length;
    unsigned unit; /* One byte or one unsigned short per native character. */
} MMStockProduct;
MMStockExpansion mm_stock_product_expansion(const MMStockProduct *);
/* Return the expansion for a wholly consumed positive decimal ID. Keep the
 * native product reader's low-byte interpretation of wide characters.
 * An unrecognized title or invalid ID leaves source_id untouched. */
MMStockExpansion mm_stock_product_source_id(const MMStockProduct *, int *source_id);

typedef struct MMStockExpansionProduct
{
    int source_id, managed_valid, external_valid, enabled, remove;
} MMStockExpansionProduct;

typedef enum MMStockProductsResult
{
    MM_STOCK_PRODUCTS_OK, MM_STOCK_PRODUCTS_MEMORY, MM_STOCK_PRODUCTS_SOURCE_CONFLICT,
    MM_STOCK_PRODUCTS_PORTABLE_CONFLICT, MM_STOCK_PRODUCTS_VISITOR, MM_STOCK_PRODUCTS_INVALID
} MMStockProductsResult;
typedef int MMStockProductVisit(void *, const MMStockProduct *);

enum { MM_STOCK_PRODUCT_FIELD_LIMIT = 255, MM_STOCK_PRODUCTS_TSV_LIMIT = 1024 * 1024 };

typedef struct MMStockRegistryValue
{
    const void *name, *data;
    size_t name_length, data_bytes;
    int is_string; /* A native plain string value. */
} MMStockRegistryValue;

typedef enum MMStockRegistryReadResult
{
    MM_STOCK_REGISTRY_ERROR = -1, MM_STOCK_REGISTRY_DONE, MM_STOCK_REGISTRY_VALUE, MM_STOCK_REGISTRY_OVERSIZED
} MMStockRegistryReadResult;
typedef MMStockRegistryReadResult MMStockRegistryRead(void *, unsigned long index, MMStockRegistryValue *);

/* Read values in native enumeration order, borrowing each row during its
 * visit. unit is the native character width in bytes (1 or 2). Skip oversized
 * values, non-strings and misaligned data. Return zero on a read or visit
 * failure so the caller can discard staged rows and report its diagnostic. */
int mm_stock_read_registry_products(unsigned unit, MMStockRegistryRead *, MMStockProductVisit *, void *);

typedef enum MMStockTsvResult
{
    MM_STOCK_TSV_OK, MM_STOCK_TSV_INVALID, MM_STOCK_TSV_VISITOR
} MMStockTsvResult;

/* Visit counted byte fields in file order, borrowing from the input. An
 * invalid row or rejected visit requires discarding any staged rows. */
MMStockTsvResult mm_stock_parse_products_tsv(const char *, size_t, MMStockProductVisit *, void *);

/* Validate the merged list, then visit borrowed rows in publication order.
 * Legacy rows keep their original native units. Stock titles use the definitions.
 * The expansions array is in MMStockExpansion order. On visitor failure,
 * discard any rows staged by the visitor. */
MMStockProductsResult mm_stock_publish_products(const MMStockProduct *, size_t,
    const MMStockExpansionProduct *, MMStockProductVisit *, void *);

typedef struct MMStockProductSnapshot MMStockProductSnapshot;
/* Retain the legacy rows independently of registry buffers or TSV input.
 * unit selects the native width and must be 1 or 2. TSV bytes widen to native
 * units when requested. Output is untouched on read, parse or copy failure. */
int mm_stock_product_snapshot_read_registry(unsigned unit, MMStockRegistryRead *, void *, MMStockProductSnapshot **);
MMStockTsvResult mm_stock_product_snapshot_parse_tsv(const char *, size_t, unsigned unit, MMStockProductSnapshot **);
/* Own a validated publication in a single native character width. Copy
 * counted fields and terminate them for legacy readers. Inputs may use the
 * requested width or one-byte fields that can be widened. Legacy fields may
 * contain up to MM_STOCK_PRODUCT_FIELD_LIMIT units. Leave the output untouched
 * on failure. Borrowed rows remain valid until close. */
MMStockProductsResult mm_stock_product_snapshot_create(const MMStockProduct *, size_t,
    const MMStockExpansionProduct *, unsigned unit, MMStockProductSnapshot **);
/* Apply the publication rules to an owned legacy snapshot. A null legacy
 * snapshot means no legacy rows. Both snapshots own their fields. */
MMStockProductsResult mm_stock_product_snapshot_publish(const MMStockProductSnapshot *,
    const MMStockExpansionProduct *, unsigned unit, MMStockProductSnapshot **);
void mm_stock_product_snapshot_close(MMStockProductSnapshot *);
size_t mm_stock_product_snapshot_count(const MMStockProductSnapshot *);
const MMStockProduct *mm_stock_product_snapshot_at(const MMStockProductSnapshot *, size_t index);
/* Product provider for queries that scan from last to first. */
int mm_stock_product_snapshot_read_reverse(void *, size_t reverse_index, MMStockProduct *);

#ifdef __cplusplus
}
#endif
#endif
