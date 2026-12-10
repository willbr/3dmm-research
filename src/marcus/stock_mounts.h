#ifndef MARCUS_STOCK_MOUNTS_H
#define MARCUS_STOCK_MOUNTS_H

#include "mm/content_vfs.h"
#include "mm/stock_content.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusStockPreference
{
    const char *title, *folder;
    int enabled, remove;
} MarcusStockPreference;

typedef struct MarcusStockServices
{
    void *context;
    int (*probe)(void *, const char *path, int regular_file);
    MMVfsDirectoryRead *read_directory;
    int (*open_store)(void *);
    /* Decode the optional counted Studio preferences. Return borrowed rows
     * that follow the managed store's pack order. */
    int (*preferences)(void *, const char *, size_t, const MarcusStockPreference **, size_t *);
    MMStockStatus (*managed)(void *, size_t pack, const char **path);
} MarcusStockServices;

typedef struct MarcusStockMountError
{
    const char *source;
    int vfs_status;
} MarcusStockMountError;

enum { MARCUS_STOCK_OK, MARCUS_STOCK_FAILED, MARCUS_STOCK_SETTINGS };

/* Populate a private VFS before movie admission. A failure leaves the
 * staged VFS for its caller to discard. Base and adjacent are UTF-8 roots. */
int marcus_mount_stock(MMVfs *, const char *base, const char *adjacent, const MarcusStockServices *,
                       MarcusStockMountError *);

#ifdef __cplusplus
}
#endif
#endif
