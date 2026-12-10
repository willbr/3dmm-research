/* Licensed under the MIT License. */
#ifndef MARCUS_MOVIE_ZIP_H
#define MARCUS_MOVIE_ZIP_H

#include "mm/vmm_work.h"
#include "mm/zip.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusZipEntry
{
    char *name;
    const char *extension;
    MMZipMember member;
    MMU32 slot;
} MarcusZipEntry;
typedef struct MarcusZipList
{
    MarcusZipEntry *items;
    MMU32 count, capacity;
} MarcusZipList;
typedef struct MarcusZipCatalog
{
    MarcusZipList movies, fonts;
} MarcusZipCatalog;

enum { MARCUS_ZIP_FONT_FILE_BYTES = 16 * 1024 * 1024 };
int marcus_zip_signature(const char *filename, const char signature[4]);
int marcus_zip_is_font(const char *filename);
/* Read an archive in directory order and retain the original slot of each
 * selected entry, including duplicate names. The result is untouched on error.
 * Pass an empty result. A non-null return is a diagnostic string. */
const char *marcus_zip_catalog_read(MMZip *, int (*cancelled)(void *), void *context, MarcusZipCatalog *);
void marcus_zip_catalog_clear(MarcusZipCatalog *);
const char *marcus_zip_check_movie(const MarcusZipEntry *);
int marcus_zip_check_fonts(const MarcusZipList *);
int marcus_zip_legacy_unambiguous(const MarcusZipList *, const MarcusZipEntry *);

typedef struct MarcusZipFile
{
    MMNativeInput input;
    MMNativeInputRange range;
    MMZip *zip;
    MarcusZipCatalog catalog;
} MarcusZipFile;

/* Open a movie or ZIP by UTF-8 path. A plain file has no ZIP catalogue.
 * Pass an empty object and keep it at a fixed address until close. A non-null
 * diagnostic indicates failure and the object has no open resources. */
const char *marcus_zip_open_file(MarcusZipFile *, const char *path, int (*cancelled)(void *), void *context);
void marcus_zip_close_file(MarcusZipFile *);

typedef enum MarcusZipExtractResult
{
    MARCUS_ZIP_EXTRACT_OK,
    MARCUS_ZIP_EXTRACT_CREATE,
    MARCUS_ZIP_EXTRACT_DATA,
    MARCUS_ZIP_EXTRACT_SIZE_CRC,
    MARCUS_ZIP_EXTRACT_CANCELLED,
    MARCUS_ZIP_EXTRACT_AMBIGUOUS,
    MARCUS_ZIP_EXTRACT_LEGACY_UNAVAILABLE,
    MARCUS_ZIP_EXTRACT_LEGACY_OUTPUT,
    MARCUS_ZIP_EXTRACT_LEGACY_FAILED
} MarcusZipExtractResult;

/* Extract a validated entry into a new file in caller-owned staging. A failed
 * extraction removes its own output. The archive path is used for the legacy
 * decoder, which selects unambiguous member names instead of directory slots. */
MarcusZipExtractResult marcus_zip_extract_file(MarcusZipFile *, const char *archive, const MarcusZipList *,
    const MarcusZipEntry *, const char *target, int (*cancelled)(void *), void *context);

typedef struct MarcusZipStage
{
    MMVmmWork *work;
    const char *directory, *movie;
    char *font_directory;
    char **fonts;
    MMU32 font_count;
} MarcusZipStage;

/* Stage a selected movie and its fonts in a newly reserved directory under
 * the supplied UTF-8 temporary root. Pass an empty result. On failure the
 * result is untouched and the returned diagnostic may have a borrowed member
 * name to append. The caller's lease owns the staged files on success. */
const char *marcus_zip_stage_movie(MarcusZipFile *, const char *archive, MMU32 movie, const char *temporary,
    int (*cancelled)(void *), void *context, MarcusZipStage *, const char **failed_member);
void marcus_zip_stage_close(MarcusZipStage *);

#ifdef __cplusplus
}
#endif
#endif
