/* Licensed under the MIT License. */
#ifndef MM_MANAGED_STAGE_INTERNAL_H
#define MM_MANAGED_STAGE_INTERNAL_H
#include "mm/managed_pack.h"
#include "mm/managed_preferences.h"

struct MMManagedStage
{
    const MMStockExpansionDefinition *definition;
    char *root, *pending;
    char generation[MM_MANAGED_GENERATION_BYTES];
};

#endif
