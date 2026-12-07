#ifndef MARCUS_SOUND_CATALOG_H
#define MARCUS_SOUND_CATALOG_H

#include "player.h"
#include "mm/private_archive.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusSoundCatalog
{
    MarcusSoundAsset *rows;
    char *directory, *library;
    int count;
} MarcusSoundCatalog;

void marcus_sound_catalog_clear(MarcusSoundCatalog *);
const MarcusSoundAsset *marcus_sound_catalog_asset(const MarcusSoundCatalog *, int index);

/* Start with a zeroed catalog. Reuse a populated catalog for the same
 * directory. Publish the library path and rows together after a full read. */
enum { MARCUS_SOUND_CATALOG_OK, MARCUS_SOUND_CATALOG_OPEN, MARCUS_SOUND_CATALOG_MEMORY };
int marcus_sound_catalog_load(MarcusSoundCatalog *, const char *directory, const MMPrivateArchiveProfile *);

#ifdef __cplusplus
}
#endif
#endif
