/* Licensed under the MIT License. */
#include "mm/nick_fixup_apply.h"
#include <string.h>

static void apply_residual(MMNickFixupMode mode, const MMNickFixupBuffer *image, MMNickFixupBuffer *delta)
{
    size_t i, overlap = image->size < delta->size ? image->size : delta->size;
    /* The residual supplies the output size. Its tail already represents the
     * corrected bytes where the predictor is padded with zeros. */
    if (mode == MM_NICK_FIXUP_XOR)
    {
        for (i = 0; i < overlap; ++i)
            delta->data[i] ^= image->data[i];
    }
    else
    {
        for (i = 0; i < overlap; ++i)
            delta->data[i] = (unsigned char)(image->data[i] + delta->data[i]);
    }
}

MMNickFixupApplyResult mm_nick_fixup_apply(const MMNickFixupPlan *plan, const MMNickFixupIO *io)
{
    size_t index;
    void *context = io->context;
    for (index = 0; index < mm_nick_fixup_image_count(plan); ++index)
    {
        const MMNickFixupImage *row = mm_nick_fixup_image_at(plan, index);
        MMNickFixupBuffer image, delta;
        char member[MM_NICK_ZIP_NAME_BYTES];
        if (io->read_image(context, row->name, &image) <= 0)
            return MM_NICK_APPLY_IO;
        if (row->mode == MM_NICK_FIXUP_NO_RESIDUAL)
        {
            if (image.size != row->size || !mm_sha256_matches(image.data, image.size, row->digest))
                return MM_NICK_APPLY_IMAGE_ERROR;
            continue;
        }
        if (!mm_sha256_matches(image.data, image.size, row->source_digest))
            return MM_NICK_APPLY_PREDICTOR_ERROR;
        mm_nick_fixup_member_name(row, member);
        if (io->read_residual(context, member, row->size, &delta) <= 0)
            return MM_NICK_APPLY_IO;
        if (delta.size != row->size || !mm_sha256_matches(delta.data, delta.size, row->delta_digest))
            return MM_NICK_APPLY_RESIDUAL_ERROR;
        apply_residual(row->mode, &image, &delta);
        if (!mm_sha256_matches(delta.data, delta.size, row->digest))
            return MM_NICK_APPLY_IMAGE_ERROR;
        if (io->write_image(context, row->name, &delta) <= 0)
            return MM_NICK_APPLY_IO;
    }
    return MM_NICK_APPLY_OK;
}

MMNickFixupApplyResult mm_nick_fixup_verify_saved(const MMNickFixupPlan *plan, MMNickFixupReadDigest read_digest,
                                                  void *context)
{
    size_t index;
    for (index = 0; index < mm_nick_fixup_image_count(plan); ++index)
    {
        const MMNickFixupImage *row = mm_nick_fixup_image_at(plan, index);
        char digest[MM_SHA256_TEXT_BYTES];
        if (read_digest(context, row->name, digest) <= 0)
            return MM_NICK_APPLY_IO;
        if (memcmp(digest, row->digest, sizeof(digest)))
            return MM_NICK_APPLY_SAVED_ERROR;
    }
    return MM_NICK_APPLY_OK;
}
