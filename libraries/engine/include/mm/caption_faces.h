#ifndef MM_CAPTION_FACES_H
#define MM_CAPTION_FACES_H

#include "mm/caption_layout.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { MM_CAPTION_FACE_LIMIT = 128 };
typedef struct MMCaptionFaces
{
    struct MMCaptionFaceEntry *entries[MM_CAPTION_FACE_LIMIT];
    size_t count;
} MMCaptionFaces;

typedef struct MMCaptionFaceOptions
{
    MMI32 pixels;
    int bold, italic, underline;
} MMCaptionFaceOptions;

enum
{
    MM_CAPTION_FACE_MISSING = 0, MM_CAPTION_FACE_READY = 1,
    MM_CAPTION_FACE_FAILED = -1, MM_CAPTION_FACE_MEMORY = -2
};

typedef struct MMCaptionFaceServices
{
    void *context;
    /* MISSING means the provider cannot supply the family. An identified
     * bundled face that fails to open returns FAILED. READY transfers a face. */
    int (*bundled)(void *, const MMCaptionFont *, const MMCaptionFaceOptions *, void **);
    int (*installed)(void *, const void *, size_t units, int utf16, const MMCaptionFaceOptions *, void **);
    void (*release)(void *);
} MMCaptionFaceServices;

/* Initialize to zero. The cache owns each loaded face until it is cleared or
 * replaced at its limit. Callbacks are synchronous and do not reenter or throw.
 * A failed lookup does not publish a face. */
int mm_caption_face_get(MMCaptionFaces *, const MMCaptionStyle *, const MMCaptionFaceServices *, void **);
void mm_caption_faces_clear(MMCaptionFaces *);

#ifdef __cplusplus
}
#endif
#endif
