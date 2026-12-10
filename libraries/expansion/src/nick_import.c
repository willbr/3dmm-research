/* Licensed under the MIT License. */
#include "mm/nick_import.h"
#include <string.h>

typedef struct MMNickImageSet
{
    const MMNickFixupPlan *plan;
    size_t count;
} MMNickImageSet;

static int state_bytes(void *context, const void *bytes, size_t size)
{
    mm_sha256_update((MMSha256 *)context, bytes, size);
    return 1;
}

static int admit_image(void *context, const char *name)
{
    MMNickImageSet *images = (MMNickImageSet *)context;
    if (!mm_nick_fixup_has_image(images->plan, name))
        return 0;
    ++images->count;
    return 1;
}

static MMNickImportResult verify_pack(const MMNickFixupPlan *plan, const MMNickImportServices *host,
                                      MMNickImportArea pack, MMNickImportArea images)
{
    MMSha256 hash;
    char digest[MM_SHA256_TEXT_BYTES];
    MMNickImageSet expected;
    int exported;
    mm_sha256_init(&hash);
    if (host->stream_state(host->context, pack, state_bytes, &hash) <= 0)
        return MM_NICK_IMPORT_IO;
    mm_sha256_digest(&hash, digest);
    if (strcmp(digest, mm_nick_fixup_state_digest(plan)))
        return pack == MM_NICK_IMPORT_BASELINE ? MM_NICK_IMPORT_BASELINE_STATE : MM_NICK_IMPORT_FINAL_STATE_OR_IMAGES;

    if (host->make_directory(host->context, images) <= 0)
        return MM_NICK_IMPORT_IO;
    expected.plan = plan;
    expected.count = 0;
    exported = host->export_images(host->context, pack, images, admit_image, &expected);
    if (exported < 0)
        return MM_NICK_IMPORT_IO;
    if (!exported || expected.count != mm_nick_fixup_image_count(plan))
        return pack == MM_NICK_IMPORT_BASELINE ? MM_NICK_IMPORT_BASELINE_IMAGES : MM_NICK_IMPORT_FINAL_STATE_OR_IMAGES;
    return MM_NICK_IMPORT_OK;
}

MMNickImportResult mm_nick_import(const MMNickFixupPlan *plan, const MMNickSourceBytes sources[MM_NICK_INPUT_COUNT],
                                  const MMNickImportServices *host, MMNickFixupApplyResult *fixup_result)
{
    static const MMNickImportArea directories[] = {MM_NICK_IMPORT_SOURCE, MM_NICK_IMPORT_BASELINE,
                                                   MM_NICK_IMPORT_CORRECTIONS, MM_NICK_IMPORT_FINAL};
    size_t i;
    MMNickImportResult checked;
    void *context = host->context;
    for (i = 0; i < sizeof(directories) / sizeof(*directories); ++i)
        if (host->make_directory(context, directories[i]) <= 0)
            return MM_NICK_IMPORT_IO;
    for (i = 0; i < MM_NICK_INPUT_COUNT; ++i)
        if (host->stage_source(context, i, &sources[i]) <= 0)
            return MM_NICK_IMPORT_IO;
    if (host->convert(context) <= 0)
        return MM_NICK_IMPORT_IO;
    checked = verify_pack(plan, host, MM_NICK_IMPORT_BASELINE, MM_NICK_IMPORT_PREDICTORS);
    if (checked != MM_NICK_IMPORT_OK)
        return checked;

    *fixup_result = mm_nick_fixup_apply(plan, &host->fixups);
    if (*fixup_result != MM_NICK_APPLY_OK)
        return MM_NICK_IMPORT_FIXUP_ERROR;
    if (host->replace_images(context) <= 0)
        return MM_NICK_IMPORT_IO;
    checked = verify_pack(plan, host, MM_NICK_IMPORT_FINAL, MM_NICK_IMPORT_SAVED);
    if (checked != MM_NICK_IMPORT_OK)
        return checked;
    *fixup_result = mm_nick_fixup_verify_saved(plan, host->saved_digest, context);
    if (*fixup_result != MM_NICK_APPLY_OK)
        return MM_NICK_IMPORT_FIXUP_ERROR;

    for (i = 0; i < MM_NICK_ARCHIVE_COUNT; ++i)
        if (host->publish_archive(context, mm_nick_output_name(i)) <= 0)
            return MM_NICK_IMPORT_IO;
    return MM_NICK_IMPORT_OK;
}
