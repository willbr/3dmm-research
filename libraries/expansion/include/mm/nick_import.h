/* Licensed under the MIT License. */
#ifndef MM_NICK_IMPORT_H
#define MM_NICK_IMPORT_H
#include "nick_fixup_apply.h"
#include "nick_fixup_zip.h"
#include "nick_native.h"
#include "nick_sources.h"

#ifdef __cplusplus
extern "C"
{
#endif

    typedef enum MMNickImportResult
    {
        MM_NICK_IMPORT_OK,
        MM_NICK_IMPORT_IO,
        MM_NICK_IMPORT_BASELINE_STATE,
        MM_NICK_IMPORT_BASELINE_IMAGES,
        MM_NICK_IMPORT_FINAL_STATE_OR_IMAGES,
        MM_NICK_IMPORT_FIXUP_ERROR,
        MM_NICK_IMPORT_MEMORY,
        MM_NICK_IMPORT_DIRECTORY_ERROR,
        MM_NICK_IMPORT_WRITE_ERROR,
        MM_NICK_IMPORT_RENAME_ERROR,
        MM_NICK_IMPORT_INPUT_ERROR,
        MM_NICK_IMPORT_ZIP_ERROR,
        MM_NICK_IMPORT_HASH_OPEN_ERROR,
        MM_NICK_IMPORT_HASH_READ_ERROR,
        MM_NICK_IMPORT_CONVERTER_ERROR
    } MMNickImportResult;

    typedef enum MMNickReadResult
    {
        MM_NICK_READ_OK, MM_NICK_READ_SIZE_ERROR, MM_NICK_READ_LIMIT, MM_NICK_READ_MEMORY, MM_NICK_READ_ERROR
    } MMNickReadResult;

    typedef struct MMNickImportError
    {
        MMNickFixupApplyResult fixup;
        MMNickFixupZipResult zip;
        MMNickReadResult input;
        MMNickNativeError converter;
        int native_error;
        /* Native directory, rename, size and hash-open failures return owned
         * UTF-8 paths. Free with free(). */
        char *path, *destination;
    } MMNickImportError;

    typedef int (*MMNickStateSink)(void *, const void *bytes, size_t size);
    typedef int (*MMNickImageVisitor)(void *, const char *name);

    typedef struct MMNickImportServices
    {
        void *context;
        /* Filesystem arguments borrow UTF-8 paths for the call. Commands return
         * positive on success. The host retains details of callback failures. */
        int (*stream_state)(void *, const char *pack, MMNickStateSink, void *);
        /* Visit each exported filename once. Return zero if the visitor
         * declined a name, or -1 on I/O failure. */
        int (*export_images)(void *, const char *pack, const char *images, MMNickImageVisitor, void *);
        int (*replace_images)(void *, const char *baseline, const char *corrections, const char *final_pack);
    } MMNickImportServices;

    /* Uses verified sources and an admitted plan. Publication starts only
     * after both packs and the reopened images verify. The caller owns
     * cleanup of the staging and destination directories on failure. */
    MMNickImportResult mm_nick_import(const MMNickFixupPlan *, MMNickFixupZip *,
                                     const MMNickSourceBytes sources[MM_NICK_INPUT_COUNT], const char *workspace,
                                     const char *output, const MMNickImportServices *, MMNickImportError *);

#ifdef __cplusplus
}
#endif
#endif
