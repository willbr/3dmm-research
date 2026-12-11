/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/stock_iso_diagnostics.h"
#include "mm/file_diagnostics.h"
#include "mm/native_path.h"
#include <stdlib.h>

static const char import_error[] = "Cannot import stock ISO";

static char *message(const char *text)
{
    return mm_diagnostic_join(&text, 1);
}

static char *message_detail(const char *prefix, const char *detail, const char *suffix)
{
    const char *parts[3];
    parts[0] = prefix;
    parts[1] = detail ? detail : "";
    parts[2] = suffix;
    return mm_diagnostic_join(parts, 3);
}

static char *message_path(const char *prefix, const char *path)
{
#ifdef _WIN32
    if (path && *path)
    {
        int error;
        char *display = mm_native_legacy_path_utf8(path, &error);
        char *result;
        if (!display)
            return mm_file_error_is_memory(error) ? NULL : mm_file_system_error("", error);
        result = message_detail(prefix, display, "");
        free(display);
        return result;
    }
#endif
    return message_detail(prefix, path, "");
}

static char *stage_scan_error(const char *path, int error)
{
    const char *operation = "is_empty";
    switch (mm_file_diagnostic_style())
    {
    case MM_FILE_DIAGNOSTIC_LIBSTDCXX: operation = "cannot check if file is empty"; break;
    case MM_FILE_DIAGNOSTIC_LIBCPP: operation = "in directory_iterator::directory_iterator(...)"; break;
    case MM_FILE_DIAGNOSTIC_WINDOWS: break;
    }
    return mm_file_path_error(operation, error, path, NULL);
}

static char *input_size_error(const char *path, int error)
{
    if (mm_file_diagnostic_style() == MM_FILE_DIAGNOSTIC_LIBCPP)
        return mm_file_path_error("in file_size", error, path, NULL);
    return mm_file_metadata_error(path, error, 1);
}

char *mm_nick_native_error_message(const MMNickNativeError *error)
{
    const MMFileDiagnosticStyle style = mm_file_diagnostic_style();
    const char *path = error->path;
    const int code = error->native_error;
    switch (error->result)
    {
    case MM_NICK_NATIVE_RECONSTRUCTION:
        return message_path(error->message, path);
    case MM_NICK_NATIVE_MEMORY:
        return NULL;
    case MM_NICK_NATIVE_STATUS:
        return mm_file_status_error(path, code);
    case MM_NICK_NATIVE_ABSOLUTE:
        if (mm_file_error_is_memory(code))
            return NULL;
        if (style == MM_FILE_DIAGNOSTIC_LIBSTDCXX)
            return mm_file_path_error("cannot make absolute path", code, path, NULL);
        return mm_file_path_error(style == MM_FILE_DIAGNOSTIC_LIBCPP ? "in absolute" : "absolute", code, path, NULL);
    case MM_NICK_NATIVE_ENCODING:
        return mm_file_error_is_memory(code) ? NULL : mm_file_system_error("", code);
    case MM_NICK_NATIVE_PATH_LIMIT:
        return message("Archive path exceeds the core's 255-byte limit");
    case MM_NICK_NATIVE_OUTPUT_EXISTS:
        return message_path("Output already exists: ", path);
    case MM_NICK_NATIVE_STAGE_OCCUPIED:
        return message(error->message);
    case MM_NICK_NATIVE_STAGE_SCAN:
        return stage_scan_error(path, code);
    case MM_NICK_NATIVE_LIST_OPEN:
        if (style == MM_FILE_DIAGNOSTIC_LIBSTDCXX)
            return mm_file_path_error("directory iterator cannot open directory", code, path, NULL);
        return mm_file_path_error(style == MM_FILE_DIAGNOSTIC_LIBCPP ? "in directory_iterator::directory_iterator(...)"
                                                                   : "directory_iterator::directory_iterator", code, path, NULL);
    case MM_NICK_NATIVE_LIST_NEXT:
        if (style == MM_FILE_DIAGNOSTIC_LIBCPP)
        {
            char *operation = message_detail("in directory_iterator::operator++(): at root \"", path, "\"");
            char *result = operation ? mm_file_path_error(operation, code, NULL, NULL) : NULL;
            free(operation);
            return result;
        }
        return mm_file_path_error(style == MM_FILE_DIAGNOSTIC_LIBSTDCXX ? "directory iterator cannot advance"
                                                                      : "directory_iterator::operator++", code, NULL, NULL);
    case MM_NICK_NATIVE_FIXUP_STATUS:
        if (style == MM_FILE_DIAGNOSTIC_WINDOWS)
            return mm_file_path_error("directory_entry::status", code, path, NULL);
        return mm_file_status_error(path, code);
    case MM_NICK_NATIVE_FIXUP_SIZE:
        return input_size_error(path, code);
    case MM_NICK_NATIVE_OK:
        break;
    }
    return message("Cannot convert expansion archives");
}

static char *input_error(MMNickReadResult result, const char *path, int error)
{
    switch (result)
    {
    case MM_NICK_READ_SIZE_ERROR: return input_size_error(path, error);
    case MM_NICK_READ_LIMIT: return message("Pack input is too large");
    case MM_NICK_READ_MEMORY: return NULL;
    case MM_NICK_READ_ERROR: return message("Cannot read pack input");
    case MM_NICK_READ_OK: break;
    }
    return message(import_error);
}

static char *zip_error(MMNickFixupZipResult result)
{
    switch (result)
    {
    case MM_NICK_ZIP_MEMORY:
    case MM_NICK_ZIP_BUFFER: return NULL;
    case MM_NICK_ZIP_INPUT_LIMIT: return message("Pack input is too large");
    case MM_NICK_ZIP_INVALID: return message("Cannot read image fixups ZIP");
    case MM_NICK_ZIP_ENTRY_LIMIT: return message("Too many image fixup entries");
    case MM_NICK_ZIP_BAD_ENTRY: return message("Invalid or duplicate image fixup member");
    case MM_NICK_ZIP_MISSING: return message("Missing image fixup member");
    case MM_NICK_ZIP_MEMBER_LIMIT: return message("Image fixup member is too large");
    case MM_NICK_ZIP_DAMAGED: return message("Damaged image fixup member");
    case MM_NICK_ZIP_OK: break;
    }
    return message(import_error);
}

static char *manifest_error(MMNickFixupResult result, const MMNickFixupFieldError *error)
{
    switch (result)
    {
    case MM_NICK_FIXUP_MEMORY: return NULL;
    case MM_NICK_FIXUP_JSON_ERROR: return message("Invalid image fixup manifest JSON");
    case MM_NICK_FIXUP_FIELD_ERROR:
        if (error->missing_key)
            return message_detail("[json.exception.out_of_range.403] key '", error->missing_key, "' not found");
        if (error->object_type)
            return message_detail("[json.exception.type_error.304] cannot use at() with ", error->object_type, "");
        return message_detail("[json.exception.type_error.302] type must be string, but is ", error->name_type, "");
    case MM_NICK_FIXUP_HEADER_ERROR: return message("Unsupported image fixup package");
    case MM_NICK_FIXUP_SOURCES_ERROR: return message("The selected discs do not match these image fixups");
    case MM_NICK_FIXUP_IMAGE_ERROR: return message("Invalid image chunk identity, size or digest");
    case MM_NICK_FIXUP_RESIDUAL_ERROR: return message("Invalid image residual");
    case MM_NICK_FIXUP_MEMBERS_ERROR: return message("Unexpected or oversized image fixup members");
    case MM_NICK_FIXUP_OK: break;
    }
    return message(import_error);
}

static char *fixup_error(MMNickFixupApplyResult result)
{
    switch (result)
    {
    case MM_NICK_APPLY_IO: return message("Cannot read pack input");
    case MM_NICK_APPLY_PREDICTOR_ERROR: return message("Image predictor does not match the fixups");
    case MM_NICK_APPLY_RESIDUAL_ERROR: return message("Damaged image residual");
    case MM_NICK_APPLY_IMAGE_ERROR: return message("Historical image verification failed");
    case MM_NICK_APPLY_SAVED_ERROR: return message("Saved image verification failed");
    case MM_NICK_APPLY_OK: break;
    }
    return message(import_error);
}

static char *create_directory_error(const char *path, int error)
{
    const char *operation = "create_directory";
    if (!path)
        return message("Cannot create ISO work directory");
    switch (mm_file_diagnostic_style())
    {
    case MM_FILE_DIAGNOSTIC_LIBSTDCXX: operation = "cannot create directory"; break;
    case MM_FILE_DIAGNOSTIC_LIBCPP: operation = "in create_directory"; break;
    case MM_FILE_DIAGNOSTIC_WINDOWS: break;
    }
    return mm_file_path_error(operation, error, path, NULL);
}

static char *reconstruction_error(MMNickImportResult result, const MMNickImportError *error)
{
    switch (result)
    {
    case MM_NICK_IMPORT_BASELINE_STATE: return message("Chunk conversion changed non-image data or metadata");
    case MM_NICK_IMPORT_BASELINE_IMAGES: return message("Image identities differ from the fixup package");
    case MM_NICK_IMPORT_FINAL_STATE_OR_IMAGES: return message("Saving changed pack data or identities");
    case MM_NICK_IMPORT_FIXUP_ERROR: return fixup_error(error->fixup);
    case MM_NICK_IMPORT_MEMORY: return NULL;
    case MM_NICK_IMPORT_DIRECTORY_ERROR: return create_directory_error(error->path, error->native_error);
    case MM_NICK_IMPORT_WRITE_ERROR: return message("Cannot write pack staging data");
    case MM_NICK_IMPORT_INPUT_ERROR: return input_error(error->input, error->path, error->native_error);
    case MM_NICK_IMPORT_ZIP_ERROR: return zip_error(error->zip);
    case MM_NICK_IMPORT_HASH_OPEN_ERROR: return message_detail("Cannot hash file: ", error->path, "");
    case MM_NICK_IMPORT_HASH_READ_ERROR: return message("Cannot finish hashing file");
    case MM_NICK_IMPORT_ARCHIVE_ERROR: return mm_nick_native_error_message(&error->archive);
    case MM_NICK_IMPORT_RENAME_ERROR:
    {
        const char *operation = "rename";
        switch (mm_file_diagnostic_style())
        {
        case MM_FILE_DIAGNOSTIC_LIBSTDCXX: operation = "cannot rename"; break;
        case MM_FILE_DIAGNOSTIC_LIBCPP: operation = "in rename"; break;
        case MM_FILE_DIAGNOSTIC_WINDOWS: break;
        }
        return mm_file_path_error(operation, error->native_error, error->path, error->destination);
    }
    case MM_NICK_IMPORT_OK: break;
    }
    return message(import_error);
}

char *mm_stock_iso_error_message(const MMStockIsoSource *source, const char *output, MMStockIsoResult result,
                                 const MMStockIsoImportError *error)
{
    switch (result)
    {
    case MM_STOCK_ISO_LOOSE_ONLY:
        return message("Install Frankie's Expansion from its extracted content folder");
    case MM_STOCK_ISO_NEEDS_SUPPORT:
        return message("Nickelodeon ISO installation needs the base-game ISO and image fixups");
    case MM_STOCK_ISO_DISC_ERROR:
        if (error->native_error)
            return mm_file_metadata_error(error->disc == MM_STOCK_ISO_BASE_DISC ? source->base_image : source->image,
                                          error->native_error, 1);
        if (error->disc_status == MM_ISO_REQUEST_FILE)
            return message_detail("Missing or invalid ISO file: ", error->disc_member, "");
        return error->disc_status == MM_ISO_MEMORY ? NULL : message(mm_iso_decode_error(error->disc_status));
    case MM_STOCK_ISO_ZIP_ERROR: return zip_error(error->zip);
    case MM_STOCK_ISO_FIXUP_READ_ERROR: return input_error(error->fixup_input, source->fixups_path, error->native_error);
    case MM_STOCK_ISO_MANIFEST_ERROR: return manifest_error(error->manifest, &error->field);
    case MM_STOCK_ISO_RECONSTRUCTION_ERROR: return reconstruction_error(error->reconstruction, &error->nick);
    case MM_STOCK_ISO_STAGE_OCCUPIED: return message("ISO output must be empty staging");
    case MM_STOCK_ISO_STAGE_ERROR:
        return error->stage_scanning ? stage_scan_error(output, error->native_error)
                                     : mm_file_status_error(output, error->native_error);
    case MM_STOCK_ISO_WRITE_ERROR: return message("Cannot write pack staging data");
    case MM_STOCK_ISO_WORKSPACE_PARENT_ERROR: return mm_file_canonical_error(output, error->native_error);
    case MM_STOCK_ISO_WORKSPACE_CREATE_ERROR: return create_directory_error(error->workspace_path, error->native_error);
    case MM_STOCK_ISO_MEMORY: return NULL;
    case MM_STOCK_ISO_OK: break;
    }
    return message(import_error);
}
