#ifndef MM_NICK_RECONSTRUCT_H
#define MM_NICK_RECONSTRUCT_H

#include "nick_metadata.h"
#include "mm/private_archive.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMNickPathKind
{
    MM_NICK_NO_PATH, MM_NICK_DISC_LEAF, MM_NICK_DISC_PATH, MM_NICK_BASE_PATH, MM_NICK_OUTPUT_PATH
} MMNickPathKind;

typedef struct MMNickArchiveNames
{
    const char *disc, *expansion;
    MMNickArchiveRole role;
} MMNickArchiveNames;

enum { MM_NICK_ARCHIVE_COUNT = 10 };
#define MM_NICK_MAX_PAYLOAD (128UL * 1024 * 1024)
extern const MMNickArchiveNames mm_nick_archives[MM_NICK_ARCHIVE_COUNT];

typedef struct MMNickReconstructionHost
{
    void *context;
    int (*has_disc_file)(void *, const char *name);
    /* On success transfers the archive reference to reconstruction. */
    MMPrivateArchive *(*open)(void *, MMNickPathKind, const char *name, const MMPrivateArchiveProfile *);
} MMNickReconstructionHost;

typedef struct MMNickReconstructionError
{
    const char *message, *name;
    MMNickPathKind path;
} MMNickReconstructionError;

typedef struct MMNickReconstructionStats
{
    size_t archives, chunks, images, palettes;
} MMNickReconstructionStats;

/* Inputs are borrowed. Output archives are private to the caller's staging
 * directory. Failed reconstruction reports the completed work and leaves
 * directory cleanup to the host. The profile supplies narrow chunk labels. */
int mm_nick_reconstruct(const MMNickReconstructionHost *, const MMPrivateArchiveProfile *,
                        MMNickReconstructionStats *, MMNickReconstructionError *);

#ifdef __cplusplus
}
#endif

#endif
