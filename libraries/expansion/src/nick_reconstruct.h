#ifndef MM_NICK_RECONSTRUCT_H
#define MM_NICK_RECONSTRUCT_H

#include "nick_metadata.h"
#include "mm/private_archive.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMNickPathKind
{
    MM_NICK_NO_PATH, MM_NICK_DISC_LEAF, MM_NICK_DISC_PATH, MM_NICK_BASE_PATH, MM_NICK_OUTPUT_PATH,
    MM_NICK_PACK_PATH, MM_NICK_REFERENCE_PATH
} MMNickPathKind;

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

typedef struct MMNickFixupHost
{
    void *context;
    /* 1 claims the named file, 0 means absent, -1 reports a host error.
     * Lengths outside MMU32 range may be reported as the maximum MMU32. */
    int (*size)(void *, const char *name, MMU32 *length);
    int (*read)(void *, const char *name, void *bytes, MMU32 length);
    int (*has_pending)(void *);
} MMNickFixupHost;

typedef int (*MMNickWriteImage)(void *, const char *name, const void *, MMU32 length);
typedef int (*MMNickWriteState)(void *, const void *, size_t length);

typedef struct MMNickComparison
{
    size_t archives, chunks, images, other;
    const char *first_archive;
    MMU32 first_type, first_number;
} MMNickComparison;

int mm_nick_export_images(const MMNickReconstructionHost *, const MMPrivateArchiveProfile *,
                          MMNickWriteImage, void *, MMNickReconstructionError *);
int mm_nick_replace_images(const MMNickReconstructionHost *, const MMPrivateArchiveProfile *,
                           const MMNickFixupHost *, MMNickReconstructionError *);
int mm_nick_write_state(const MMNickReconstructionHost *, const MMPrivateArchiveProfile *,
                        MMNickWriteState, void *, MMNickReconstructionError *);
int mm_nick_compare(const MMNickReconstructionHost *, const MMPrivateArchiveProfile *,
                    MMNickComparison *, MMNickReconstructionError *);

#ifdef __cplusplus
}
#endif

#endif
