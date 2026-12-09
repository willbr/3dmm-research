/* Studio Kidspace descriptors, representations and monochrome cursors. */
#ifndef MM_ENGINE_STUDIO_RESOURCE_H
#define MM_ENGINE_STUDIO_RESOURCE_H
#include "chunk_storage.h"
#include "collection_storage.h"
#include "pixel_raster.h"
#include "resource_cache.h"
#ifdef __cplusplus
extern "C"
{
#endif
    typedef struct MMKidspaceLocation
    {
        MMI32 hidPar, xp, yp, zp;
    } MMKidspaceLocation;
    typedef struct MMKidspaceCursor
    {
        MMU32 grfcustMask, grfcust, grfbitSno, cnoCurs, chidScript;
        MMI32 cidDefault;
        MMU32 cnoTopic;
    } MMKidspaceCursor;
    typedef struct MMKidspaceDescriptor
    {
        MMCollectionStorage storage;
        MMI32 kind;
        MMU32 locations, cursors;
        int big_endian;
    } MMKidspaceDescriptor;
    /* Read into a fresh descriptor. On success it owns immutable wire records
     * until disposed. The final location always has parent zero. */
    int mm_kidspace_read(MMKidspaceDescriptor *, const MMReadStream *, const MMStorageAllocator *);
    void mm_kidspace_dispose(MMKidspaceDescriptor *);
    void mm_kidspace_location(const MMKidspaceDescriptor *, MMI32 parent, MMKidspaceLocation *);
    int mm_kidspace_cursor(const MMKidspaceDescriptor *, MMU32 flags, MMU32 state, MMKidspaceCursor *);

    typedef struct MMKidspaceOwner MMKidspaceOwner;
    typedef struct MMKidspaceOwnerHost
    {
        const MMStorageAllocator *objects;
        const MMStorageAllocator *records;
        MMBlockTransform decode;
        void *decode_context;
        void (*mark)(MMKidspaceOwner *);
    } MMKidspaceOwnerHost;
    /* The cache reader borrows the host for the lifetime of the cached object.
     * A NULL host selects the C heap and supports unpacked blocks. */
    int mm_kidspace_owner_fetch(MMOwnedBlock *, void **object, MMI32 *bytes, const MMKidspaceOwnerHost *);
    const MMResourceObjectServices *mm_kidspace_owner_services(void);
    const MMKidspaceDescriptor *mm_kidspace_owner_descriptor(const MMKidspaceOwner *);
    const MMResourceObject *mm_kidspace_owner_binding(const MMKidspaceOwner *);
    void mm_kidspace_owner_retain(MMKidspaceOwner *);
    void mm_kidspace_owner_release(MMKidspaceOwner *);
    void mm_kidspace_owner_priority(MMKidspaceOwner *, MMI32 priority);

    enum MMKidspaceRepresentationStatus
    {
        MM_KIDSPACE_REP_MISSING_BITMAP = -2,
        MM_KIDSPACE_REP_BAD_RECORD = -1,
        MM_KIDSPACE_REP_UNAVAILABLE = 0,
        MM_KIDSPACE_REP_READY = 1
    };
    typedef struct MMKidspaceFill
    {
        MMPixelRect rect;
        MMI32 foreground, background;
        unsigned char pattern[8];
    } MMKidspaceFill;
    enum MMKidspaceTilePart
    {
        MM_KIDSPACE_TILE_LEFT_BORDER,
        MM_KIDSPACE_TILE_RIGHT_BORDER,
        MM_KIDSPACE_TILE_LEFT,
        MM_KIDSPACE_TILE_LEFT_FLEX,
        MM_KIDSPACE_TILE_LEFT_INCREMENT,
        MM_KIDSPACE_TILE_MIDDLE,
        MM_KIDSPACE_TILE_RIGHT_FLEX,
        MM_KIDSPACE_TILE_RIGHT_INCREMENT,
        MM_KIDSPACE_TILE_RIGHT,
        MM_KIDSPACE_TILE_PARTS
    };
    typedef struct MMKidspaceTile
    {
        short columns[MM_KIDSPACE_TILE_PARTS], rows[MM_KIDSPACE_TILE_PARTS];
        MMI32 width, height;
        MMU32 bitmap;
    } MMKidspaceTile;
    /* Read exact-size decoded payloads. TILE also resolves the slot-zero MBMP
     * link. The caller owns the resource cache, and failure preserves output. */
    enum MMKidspaceRepresentationStatus mm_kidspace_fill_load(MMResourceCache *, MMU32 type, MMU32 number,
                                                              MMKidspaceFill *);
    enum MMKidspaceRepresentationStatus mm_kidspace_tile_load(MMResourceCache *, MMU32 type, MMU32 number,
                                                              MMKidspaceTile *);

    enum MMKidspaceSelectionStatus
    {
        MM_KIDSPACE_SELECT_STOPPED = -1,
        MM_KIDSPACE_SELECT_UNAVAILABLE = 0,
        MM_KIDSPACE_SELECT_REUSED = 1,
        MM_KIDSPACE_SELECT_LOADED = 2
    };
    typedef struct MMKidspaceRepresentationChoice
    {
        MMU32 type, number;
        void *representation;
    } MMKidspaceRepresentationChoice;
    typedef struct MMKidspaceSelectionServices
    {
        /* Return nonzero with the live representation's key, if present. */
        int (*current)(void *context, MMU32 *type, MMU32 *number);
        /* Load an owned reference on success. Zero tries the next candidate;
         * a negative result stops traversal. */
        int (*load)(void *context, MMU32 type, MMU32 number, void **representation);
    } MMKidspaceSelectionServices;
    /* Try the descriptor's non-animation children in chunk index order. A
     * zero type accepts any non-animation type. Only LOADED publishes a choice. */
    enum MMKidspaceSelectionStatus mm_kidspace_rep_select(const MMChunkAccess *, MMU32 descriptor_type,
                                                          MMU32 descriptor_number, MMU32 slot, MMU32 type, int reset,
                                                          const MMKidspaceSelectionServices *, void *context,
                                                          MMKidspaceRepresentationChoice *);

    typedef struct MMStudioCursor
    {
        int width, height, pitch, hot_x, hot_y;
        unsigned char and_bits[128], xor_bits[128];
    } MMStudioCursor;
    /* Pick the first largest supported monochrome image that fits. Bounds and
     * hotspots use pixels. Output is unchanged on failure. */
    int mm_studio_cursor_read(const MMReadStream *, int width, int height, MMStudioCursor *);

    enum MMStudioCursorImportResult
    {
        MM_CURSOR_IMPORT_OK,
        MM_CURSOR_IMPORT_INVALID,
        MM_CURSOR_IMPORT_STORAGE
    };
    /* Import 16- or 32-pixel Windows monochrome cursor rows in directory order.
     * All rows are staged before archive publication. A null archive validates
     * and stages the same rows without writing. Storage errors include failure
     * to read the body after the directory header has been validated. */
    int mm_studio_cursor_import(const MMReadStream *, const MMStorageAllocator *, const MMArchiveWriter *,
                                MMChunkRecordKey, const MMArchivePayloadOptions *);
#ifdef __cplusplus
}
#endif
#endif
