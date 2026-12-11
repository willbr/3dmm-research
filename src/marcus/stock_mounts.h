#ifndef MARCUS_STOCK_MOUNTS_H
#define MARCUS_STOCK_MOUNTS_H

#include "mm/managed_preferences.h"
#include "mm/native_content.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusStockServices
{
    void *context;
    MMNativeContentError report;
    /* Borrow the absolute, normalized UTF-8 store root for this mount. */
    const char *(*store_root)(void *);
} MarcusStockServices;

typedef struct MarcusStockMountError
{
    const char *source;
    int vfs_status;
    MMManagedPreferenceResult preference_result;
    const char *preference_detail;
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
