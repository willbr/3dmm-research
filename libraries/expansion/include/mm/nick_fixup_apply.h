/* Licensed under the MIT License. */
#ifndef MM_NICK_FIXUP_APPLY_H
#define MM_NICK_FIXUP_APPLY_H
#include "nick_fixup_manifest.h"

#ifdef __cplusplus
extern "C"
{
#endif

    typedef enum MMNickFixupApplyResult
    {
        MM_NICK_APPLY_OK,
        MM_NICK_APPLY_IO,
        MM_NICK_APPLY_PREDICTOR_ERROR,
        MM_NICK_APPLY_RESIDUAL_ERROR,
        MM_NICK_APPLY_IMAGE_ERROR,
        MM_NICK_APPLY_SAVED_ERROR
    } MMNickFixupApplyResult;

    typedef struct MMNickFixupBuffer
    {
        unsigned char *data;
        size_t size;
    } MMNickFixupBuffer;

    typedef struct MMNickFixupIO
    {
        void *context;
        /* Return positive on success. The provider retains both buffers and
         * keeps them distinct and valid until the next image is read. C89
         * modifies the residual buffer and writes only verified output. */
        int (*read_image)(void *, const char *name, MMNickFixupBuffer *);
        int (*read_residual)(void *, const char *member, MMU32 size_limit, MMNickFixupBuffer *);
        int (*write_image)(void *, const char *name, const MMNickFixupBuffer *);
    } MMNickFixupIO;

    /* Use an admitted plan. Successful writes are private to the caller's
     * staging directory, which the caller owns on failure. */
    MMNickFixupApplyResult mm_nick_fixup_apply(const MMNickFixupPlan *, const MMNickFixupIO *);

    /* The reader hashes each reopened image and returns its terminated digest. */
    typedef int (*MMNickFixupReadDigest)(void *, const char *name, char digest[MM_SHA256_TEXT_BYTES]);
    MMNickFixupApplyResult mm_nick_fixup_verify_saved(const MMNickFixupPlan *, MMNickFixupReadDigest, void *);

#ifdef __cplusplus
}
#endif
#endif
