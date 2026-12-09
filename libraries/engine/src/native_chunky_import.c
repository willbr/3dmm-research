/* Chunky import filename resolution from Kauai chcm.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/native_chunky_import.h"
#include "mm/string_wire.h"

MMChunkyImportPath mm_native_chunky_resolve_import(void *context, const MMLexText *text)
{
    MMNativeChunkyImport *import = context;
    MMChunkyImportPath path = {0};
    MMNativeFilename storage;
    const MMFilenameValue authored = mm_native_filename_view(&storage);
    mm_string_value_set(&authored.path, &text->units, (MMI32)text->length);
#ifdef _WIN32
    if (import->include_search)
    {
        MMNativePathChar found[MM_STRING_MAX];
        const size_t length = mm_native_find_include_path(mm_native_filename_path(&authored), found, MM_STRING_MAX);
        if (length >= MM_STRING_MAX)
        {
            const MMFilenamePathHost *paths = &import->lookup.path;
            mm_filename_value_clear(&import->filename, &paths->value);
            if (paths->issue)
                paths->issue(paths->context, &import->filename, MM_FILENAME_GENERAL);
            return path;
        }
        if (length)
            mm_string_value_set(&authored.path, found, (MMI32)length);
    }
#endif
    if (mm_filename_build(&import->filename, &import->lookup.path, &authored.path, MM_FILENAME_NIL) &&
        (import->include_search || mm_filename_resolve_case(&import->filename, &import->lookup)))
    {
        path.file = &import->filename;
        path.native = import->filename.owner;
        path.display_path = &import->filename.path;
    }
    return path;
}
