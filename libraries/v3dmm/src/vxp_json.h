/* Licensed under the MIT License. */
#ifndef MM_V3DMM_VXP_JSON_H
#define MM_V3DMM_VXP_JSON_H
#include "mm/sha256.h"

typedef enum MMVxpJsonStatus
{
    MM_VXP_JSON_OK, MM_VXP_JSON_MISSING, MM_VXP_JSON_INVALID, MM_VXP_JSON_MEMORY,
    MM_VXP_JSON_ID, MM_VXP_JSON_DUPLICATE, MM_VXP_JSON_VISITOR
} MMVxpJsonStatus;

typedef struct MMVxpManifest MMVxpManifest;
MMVxpJsonStatus mm_vxp_manifest_open(const char *path, MMVxpManifest **);
int mm_vxp_manifest_hash(MMVxpManifest *, const char *leaf, char digest[MM_SHA256_TEXT_BYTES]);
void mm_vxp_manifest_close(MMVxpManifest *);

typedef int MMVxpLegacyVisit(void *, const char *hash, int enabled);
MMVxpJsonStatus mm_vxp_read_legacy_json(const char *path, MMVxpLegacyVisit *, void *);

#endif
