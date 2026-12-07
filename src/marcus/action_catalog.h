#ifndef MARCUS_ACTION_CATALOG_H
#define MARCUS_ACTION_CATALOG_H

#include "player.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

struct MMPreviewSession;

typedef struct MarcusActionCatalog
{
    MarcusObjectAction *rows;
    size_t capacity;
    int count;
} MarcusActionCatalog;

enum { MARCUS_ACTION_CATALOG_SELECTION = -1, MARCUS_ACTION_CATALOG_TEXT = -2, MARCUS_ACTION_CATALOG_MEMORY = -3 };

/* Start with a zeroed catalogue. Capture the current actor's rows for the
 * indexed reads that follow. Return the count or a negative status. */
int marcus_action_catalog_load(MarcusActionCatalog *, const struct MMPreviewSession *, int object, unsigned text_unit);
void marcus_action_catalog_clear(MarcusActionCatalog *);
int marcus_action_catalog_get(const MarcusActionCatalog *, int index, MarcusObjectAction *);

#ifdef __cplusplus
}
#endif
#endif
