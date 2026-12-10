#ifndef MARCUS_TEXT_PREVIEW_HOST_H
#define MARCUS_TEXT_PREVIEW_HOST_H

#include "text_preview.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusTextPreviewDraft
{
    const char *path;
    void *lease;
    void (*release)(void *);
} MarcusTextPreviewDraft;

/* Prepare on the player thread. On success the caller owns the lease and
 * its UTF-8 path. On failure the host writes a diagnostic and returns 0
 * for rejected edits or -1 for an exception. Release can run on the worker. */
int marcus_text_preview_prepare(MarcusPlayer *, int object, const MarcusText *, MarcusTextPreviewDraft *,
                                 char *error, size_t capacity);

#ifdef __cplusplus
}
#include "journal_owner.h"
/* Transfer the prepared template lease to the isolated preview. */
MarcusFileRef MarcusPrepareTextPreview(MarcusPlayer *, int object, const MarcusText &);
#endif
#endif
