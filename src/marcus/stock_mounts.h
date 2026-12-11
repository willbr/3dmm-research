#ifndef MARCUS_STOCK_MOUNTS_H
#define MARCUS_STOCK_MOUNTS_H

#include "mm/content_vfs.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Populate a private VFS before movie admission. A failure leaves the
 * staged VFS for its caller to discard. Base and adjacent are UTF-8 roots.
 * Success publishes the owned VXP catalogue path. Failure publishes an
 * owned diagnostic or null for a memory error. Free either with free(). */
int marcus_mount_stock(MMVfs *, const char *base, const char *adjacent, char **catalogue, char **diagnostic);

#ifdef __cplusplus
}
#endif
#endif
