/* Licensed under the MIT License. */
#ifndef MM_NICK_IMPORT_H
#define MM_NICK_IMPORT_H
#include "nick_fixup_apply.h"
#include "nick_sources.h"

#ifdef __cplusplus
extern "C"
{
#endif

    typedef enum MMNickImportArea
    {
        MM_NICK_IMPORT_SOURCE,
        MM_NICK_IMPORT_BASELINE,
        MM_NICK_IMPORT_CORRECTIONS,
        MM_NICK_IMPORT_FINAL,
        MM_NICK_IMPORT_PREDICTORS,
        MM_NICK_IMPORT_SAVED
    } MMNickImportArea;

    typedef enum MMNickImportResult
    {
        MM_NICK_IMPORT_OK,
        MM_NICK_IMPORT_IO,
        MM_NICK_IMPORT_BASELINE_STATE,
        MM_NICK_IMPORT_BASELINE_IMAGES,
        MM_NICK_IMPORT_FINAL_STATE_OR_IMAGES,
        MM_NICK_IMPORT_FIXUP_ERROR
    } MMNickImportResult;

    typedef int (*MMNickStateSink)(void *, const void *bytes, size_t size);
    typedef int (*MMNickImageVisitor)(void *, const char *name);

    typedef struct MMNickImportServices
    {
        void *context;
        /* All directories are private to this operation. Commands return
         * positive on success. The host retains details of any I/O failure. */
        int (*make_directory)(void *, MMNickImportArea);
        int (*stage_source)(void *, size_t index, const MMNickSourceBytes *);
        int (*convert)(void *);
        int (*stream_state)(void *, MMNickImportArea pack, MMNickStateSink, void *);
        /* Visit each exported filename once. Return zero if the visitor
         * declined a name, or -1 on I/O failure. */
        int (*export_images)(void *, MMNickImportArea pack, MMNickImportArea images, MMNickImageVisitor, void *);
        MMNickFixupIO fixups;
        int (*replace_images)(void *);
        MMNickFixupReadDigest saved_digest;
        int (*publish_archive)(void *, const char *name);
    } MMNickImportServices;

    /* Uses verified sources and an admitted plan. Publication starts only
     * after both packs and the reopened images verify. The caller owns
     * cleanup of the staging and destination directories on failure. */
    MMNickImportResult mm_nick_import(const MMNickFixupPlan *, const MMNickSourceBytes sources[MM_NICK_INPUT_COUNT],
                                      const MMNickImportServices *, MMNickFixupApplyResult *fixup_result);

#ifdef __cplusplus
}
#endif
#endif
