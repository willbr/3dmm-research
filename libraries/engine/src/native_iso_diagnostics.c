/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/native_iso_diagnostics.h"
#include "mm/file_diagnostics.h"
#include <errno.h>

static const char cache_error[] = "Cannot prepare ISO cache";

static char *copy_message(const char *message)
{
    return mm_diagnostic_join(&message, 1);
}

char *mm_native_iso_encoding_error(int error)
{
    return mm_file_system_error("Cannot encode the ISO path", error);
}

char *mm_native_iso_asset_error(const char *path, int error)
{
    if (mm_file_diagnostic_style() == MM_FILE_DIAGNOSTIC_WINDOWS)
        return mm_file_path_error("exists", error, path, NULL);
    return mm_file_status_error(path, error);
}

static char *plan_error(MMIsoCacheResult result)
{
    switch (result)
    {
    case MM_ISO_CACHE_MEMORY: return NULL;
    case MM_ISO_CACHE_DUPLICATE: return copy_message("Duplicate retail file in ISO");
    case MM_ISO_CACHE_BAD_SUPPLEMENT: return copy_message("Invalid supplemental cache file");
    case MM_ISO_CACHE_SUPPLEMENT_CONFLICT: return copy_message("Supplement would replace an ISO asset");
    case MM_ISO_CACHE_OK: break;
    }
    return copy_message(cache_error);
}

static char *asset_error(MMNativeIsoCacheOutput result)
{
    switch (result)
    {
    case MM_NATIVE_ISO_CACHE_CREATE_ERROR: return copy_message("Cannot create ISO cache file");
    case MM_NATIVE_ISO_CACHE_EXTENT_ERROR: return copy_message("ISO read extends beyond the image");
    case MM_NATIVE_ISO_CACHE_READ_ERROR: return copy_message("Cannot read ISO contents");
    case MM_NATIVE_ISO_CACHE_WRITE_ERROR: return copy_message("Cannot write ISO cache file");
    case MM_NATIVE_ISO_CACHE_CLOSE_ERROR: return copy_message("Cannot finish ISO cache file");
    case MM_NATIVE_ISO_CACHE_WRITTEN: break;
    }
    return copy_message(cache_error);
}

static char *publication_io_error(const MMNativeIsoCacheFailure *failure)
{
    const int error = failure->native_error;
    const MMFileDiagnosticStyle style = mm_file_diagnostic_style();
    const int gnu = style == MM_FILE_DIAGNOSTIC_LIBSTDCXX;
    const char *create = gnu ? "cannot create directory" : "create_directory";
    const char *create_parents = gnu ? "cannot create directories" : "create_directories";
    const char *remove = gnu ? "cannot remove all" : "remove_all";
    switch (failure->operation)
    {
    case MM_NATIVE_ISO_CACHE_EXISTS:
        return mm_native_iso_asset_error(failure->path, error);
    case MM_NATIVE_ISO_CACHE_CREATE_PARENT:
        if (gnu && failure->occupied_leaf)
            return mm_file_path_error(create_parents, ENOTDIR, failure->path, NULL);
        return mm_file_path_error(create_parents, error, failure->path, NULL);
    case MM_NATIVE_ISO_CACHE_RESERVE:
        return mm_file_path_error(create, error, failure->path, NULL);
    case MM_NATIVE_ISO_CACHE_ASSET:
        return asset_error(failure->asset_error);
    case MM_NATIVE_ISO_CACHE_MANIFEST:
        return copy_message("Cannot finish ISO cache manifest");
    case MM_NATIVE_ISO_CACHE_DISCARD:
        if (!failure->path)
            return copy_message("Cannot remove ISO cache staging directory");
        return mm_file_path_error(remove, error, failure->path, NULL);
    case MM_NATIVE_ISO_CACHE_NONCE_OPEN:
        if (gnu)
            return copy_message("random_device::random_device(const std::string&): device not available");
        return mm_file_system_error("random_device failed to open /dev/urandom", error);
    case MM_NATIVE_ISO_CACHE_NONCE_READ:
        if (style == MM_FILE_DIAGNOSTIC_WINDOWS)
            return copy_message("invalid random_device value");
        if (gnu)
            return copy_message("random_device could not be read");
        return mm_file_system_error("random_device failed to read /dev/urandom", error);
    case MM_NATIVE_ISO_CACHE_DIAGNOSTIC_MEMORY:
        return NULL;
    case MM_NATIVE_ISO_CACHE_NO_FAILURE:
        break;
    }
    return copy_message(cache_error);
}

static char *publication_error(MMIsoCachePublishResult result, const MMNativeIsoCacheFailure *failure)
{
    switch (result)
    {
    case MM_ISO_CACHE_PUBLISH_IO:
        return publication_io_error(failure);
    case MM_ISO_CACHE_PUBLISH_MEMORY:
        return NULL;
    case MM_ISO_CACHE_GENERATIONS_EXHAUSTED:
        return copy_message("Too many incomplete ISO caches; select another cache directory");
    case MM_ISO_CACHE_STAGES_EXHAUSTED:
        return copy_message("Cannot create ISO cache staging directory");
    case MM_ISO_CACHE_RENAME_EXHAUSTED:
        return mm_file_system_error("Cannot publish ISO cache", failure->rename_error);
    case MM_ISO_CACHE_PUBLISHED:
        break;
    }
    return copy_message(cache_error);
}

char *mm_native_iso_cache_error(const MMNativeIsoCacheRequest *request, MMNativeIsoCachePrepareResult result,
                                const MMNativeIsoCachePrepareFailure *failure)
{
    switch (result)
    {
    case MM_NATIVE_ISO_CACHE_PREPARE_MEMORY:
        return NULL;
    case MM_NATIVE_ISO_CACHE_PREPARE_SOURCE:
        return mm_file_canonical_error(request->image, failure->native_error);
    case MM_NATIVE_ISO_CACHE_PREPARE_PARENT:
        if (failure->native_error)
            return mm_file_path_error("absolute", failure->native_error, request->parent, NULL);
        break;
    case MM_NATIVE_ISO_CACHE_PREPARE_DECODE:
        return failure->scan.directory == MM_ISO_MEMORY ? NULL : copy_message(mm_iso_decode_error(failure->scan.directory));
    case MM_NATIVE_ISO_CACHE_PREPARE_SIZE:
    case MM_NATIVE_ISO_CACHE_PREPARE_TIME:
        return mm_file_metadata_error(failure->source, failure->native_error, result == MM_NATIVE_ISO_CACHE_PREPARE_SIZE);
    case MM_NATIVE_ISO_CACHE_PREPARE_PLAN:
        return plan_error(failure->scan.cache);
    case MM_NATIVE_ISO_CACHE_PREPARE_REQUIRED:
    {
        const char *parts[2];
        parts[0] = "ISO does not contain the retail 3D Movie Maker file ";
        parts[1] = failure->scan.missing_file;
        return mm_diagnostic_join(parts, 2);
    }
    case MM_NATIVE_ISO_CACHE_PREPARE_PUBLICATION:
        return publication_error(failure->publication, &failure->output);
    case MM_NATIVE_ISO_CACHE_PREPARED:
        break;
    }
    return copy_message(cache_error);
}
