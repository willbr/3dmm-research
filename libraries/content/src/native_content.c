/* Licensed under the MIT License. */
#include "mm/native_content.h"
#include "mm/native_input.h"
#include "mm/native_iso_discovery.h"
#include "mm/string_value.h"
#include <stdlib.h>
#include <string.h>

int mm_native_read_configured_root(const MMStringValue *out)
{
    unsigned short path[MM_STOCK_CONTENT_ROOT_LIMIT + 1];
    size_t length;
    MMStockStatus status;
    if (!out || !out->buffer)
        return -1;
    status = mm_native_configured_content_root(path, MM_STOCK_CONTENT_ROOT_LIMIT + 1, out->unit, &length, NULL);
    if (status == MM_STOCK_MISSING)
        return 0;
    if (status != MM_STOCK_READY)
        return -1;
    mm_string_value_set(out, path, (MMI32)length);
    return 1;
}

typedef struct IsoSearch
{
    const char *executable, *current;
    char *selected;
} IsoSearch;

typedef struct IsoDirectory
{
    const char *path, *entry;
    MMSourceIsoVisit *visit;
    void *receiver;
    char **selected;
} IsoDirectory;

static int check_iso_entry(void *context, int retain)
{
    IsoDirectory *directory = context;
    char *path = mm_native_child_path_utf8(directory->path, directory->entry);
    int regular;
    if (!path)
        return -1;
    regular = mm_native_path_is_regular_utf8(path, NULL) > 0;
    if (regular && retain)
        *directory->selected = path;
    else
        free(path);
    return regular;
}

static int visit_iso_entry(void *context, const char *name)
{
    IsoDirectory *directory = context;
    const char *extension = strrchr(name, '.');
    if (!extension || extension == name)
        return 1;
    directory->entry = name;
    return directory->visit(directory->receiver, extension, check_iso_entry, directory);
}

static int scan_iso_directory(void *context, MMSourceIsoDirectory location, MMSourceIsoVisit *visit, void *receiver)
{
    IsoSearch *search = context;
    IsoDirectory directory;
    directory.path = location == MM_SOURCE_ISO_EXECUTABLE ? search->executable : search->current;
    if (!directory.path || !*directory.path)
        return 1;
    directory.visit = visit;
    directory.receiver = receiver;
    directory.selected = &search->selected;
    /* An interrupted directory keeps its visited prefix. A visitor that
     * stops the scan indicates a candidate failure. */
    return mm_native_visit_entries_utf8(directory.path, visit_iso_entry, NULL, &directory) != 0;
}

MMSourceIsoResult mm_native_discover_iso(const char *executable, const char *current, char **path)
{
    IsoSearch search;
    MMSourceIsoResult result;
    if (!path)
        return MM_SOURCE_ISO_ERROR;
    search.executable = executable;
    search.current = current;
    search.selected = NULL;
    result = mm_source_discover_iso(scan_iso_directory, &search);
    if (result == MM_SOURCE_ISO_FOUND)
        *path = search.selected;
    else
        free(search.selected);
    return result;
}

static MMNativeIsoBootstrapResult discover_iso_path(const MMNativeIsoBootstrap *host, char **image)
{
    const char *executable = host->directory(host->context, MM_NATIVE_ISO_EXECUTABLE_DIRECTORY);
    const char *current = host->directory(host->context, MM_NATIVE_ISO_WORKING_DIRECTORY);
    if (!current)
        return MM_NATIVE_ISO_BOOTSTRAP_WORKING_DIRECTORY;
    switch (mm_native_discover_iso(executable, current, image))
    {
    case MM_SOURCE_ISO_NONE: return MM_NATIVE_ISO_BOOTSTRAP_NONE;
    case MM_SOURCE_ISO_FOUND: return MM_NATIVE_ISO_BOOTSTRAP_READY;
    case MM_SOURCE_ISO_AMBIGUOUS: return MM_NATIVE_ISO_BOOTSTRAP_AMBIGUOUS;
    case MM_SOURCE_ISO_ERROR: return MM_NATIVE_ISO_BOOTSTRAP_DISCOVERY;
    }
    return MM_NATIVE_ISO_BOOTSTRAP_DISCOVERY;
}

static MMNativeIsoBootstrapResult select_iso_path(const MMNativeIsoBootstrap *host, const void *command_line,
                                                  unsigned unit, int automatic, char **image, int *native_error)
{
    const MMSourceIsoInput input =
        mm_source_select_iso_input(command_line != NULL, automatic, host->environment, host->context);
    switch (input.kind)
    {
    case MM_SOURCE_ISO_INPUT_NONE:
        return MM_NATIVE_ISO_BOOTSTRAP_NONE;
    case MM_SOURCE_ISO_INPUT_COMMAND_LINE:
        *image = mm_native_path_to_utf8(command_line, unit, native_error);
        if (!*image)
            return MM_NATIVE_ISO_BOOTSTRAP_ENCODING;
        return **image ? MM_NATIVE_ISO_BOOTSTRAP_READY : MM_NATIVE_ISO_BOOTSTRAP_NONE;
    case MM_SOURCE_ISO_INPUT_ENVIRONMENT:
        *image = mm_native_child_path_utf8("", input.environment_path);
        return *image ? MM_NATIVE_ISO_BOOTSTRAP_READY : MM_NATIVE_ISO_BOOTSTRAP_MEMORY;
    case MM_SOURCE_ISO_INPUT_DISCOVERY:
        return discover_iso_path(host, image);
    }
    return MM_NATIVE_ISO_BOOTSTRAP_NONE;
}

static MMNativeIsoBootstrapResult select_iso_cache(const MMNativeIsoBootstrap *host, char **cache)
{
    const char *configured = host->environment(host->context, "THREEDMM_CACHE_DIR");
    if (configured && *configured)
    {
        if (!mm_native_path_is_absolute_utf8(configured))
            return MM_NATIVE_ISO_BOOTSTRAP_CACHE_OVERRIDE;
        *cache = mm_native_child_path_utf8("", configured);
    }
    else
    {
        const char *preferences = host->directory(host->context, MM_NATIVE_ISO_PREFERENCE_DIRECTORY);
        if (!preferences)
            return MM_NATIVE_ISO_BOOTSTRAP_PREFERENCE_DIRECTORY;
        *cache = mm_native_child_path_utf8(preferences, "iso-cache");
    }
    return *cache ? MM_NATIVE_ISO_BOOTSTRAP_READY : MM_NATIVE_ISO_BOOTSTRAP_MEMORY;
}

static int configure_iso_asset(const MMNativeIsoBootstrap *host, const char *variable, const char *relative_path)
{
    const char *configured = host->environment(host->context, variable);
    return (configured && *configured) || host->configure_asset(host->context, variable, relative_path);
}

MMNativeIsoBootstrapResult mm_native_bootstrap_iso(const void *command_line, unsigned unit, int automatic,
                                                   const MMNativeIsoBootstrap *host, int *native_error)
{
    void *context = host->context;
    char *image = NULL, *cache = NULL;
    MMNativeIsoBootstrapResult result;
    if (native_error)
        *native_error = 0;
    result = select_iso_path(host, command_line, unit, automatic, &image, native_error);
    if (result == MM_NATIVE_ISO_BOOTSTRAP_READY)
    {
        result = select_iso_cache(host, &cache);
        if (result == MM_NATIVE_ISO_BOOTSTRAP_READY && !host->prepare(context, image, cache))
            result = MM_NATIVE_ISO_BOOTSTRAP_HOST_ERROR;
    }
    free(cache);
    free(image);
    if (result == MM_NATIVE_ISO_BOOTSTRAP_READY &&
        (!host->read_root(context) ||
         !configure_iso_asset(host, "KAUAI_SOUNDFONT", "assets/GeneralUserGS.sf2") ||
         !configure_iso_asset(host, "KAUAI_FONT_PATH", "fonts") || !host->publish(context)))
        result = MM_NATIVE_ISO_BOOTSTRAP_HOST_ERROR;
    return result;
}

static void *open_content(void *context, const char *path)
{
    MMNativeInput *input = calloc(1, sizeof(*input));
    (void)context;
    if (input && mm_native_input_open(input, path))
        return input;
    free(input);
    return NULL;
}

static size_t read_content(void *context, void *file, MMVfsPosition position, void *bytes, size_t capacity)
{
    MMWide offset;
    (void)context;
    if (position.high > 0x7fffffffUL)
        return 0;
    offset.low = (MMU32)position.low;
    offset.high = (MMI32)position.high;
    return mm_native_input_read_some_at(file, offset, bytes, capacity);
}

static void close_content(void *context, void *file)
{
    (void)context;
    mm_native_input_close(file);
    free(file);
}

MMVfs *mm_vfs_create_native(void)
{
    const MMVfsProvider provider = {NULL, open_content, read_content, close_content};
    return mm_vfs_create(&provider);
}

typedef struct NativeDirectory
{
    const char *directory;
    MMVfsVisit *visit;
    void *visitor;
    MMNativeContentError report;
    void *diagnostics;
    int result;
} NativeDirectory;

static void directory_error(void *context, MMNativeScanOperation operation, const char *leaf, int error)
{
    NativeDirectory *directory = context;
    (void)leaf;
    directory->result = MM_VFS_IO;
    if (directory->report)
        directory->report(directory->diagnostics, operation, directory->directory, error);
}

static int visit_file(void *context, const char *name)
{
    NativeDirectory *directory = context;
    char *path = mm_native_child_path_utf8(directory->directory, name), *absolute;
    int regular, error;
    if (!path)
    {
        directory->result = MM_VFS_MEMORY;
        return 0;
    }
    regular = mm_native_path_is_regular_utf8(path, &error);
    if (regular > 0)
    {
        absolute = mm_native_normalized_path_utf8_result(path, &error);
        if (absolute)
        {
            MMVfsMount entry;
            entry.name = name;
            entry.location = absolute;
            if (!directory->visit(directory->visitor, &entry))
                directory->result = MM_VFS_IO;
            free(absolute);
        }
        else
            regular = -1;
    }
    if (regular < 0)
    {
        directory->result = MM_VFS_IO;
        if (directory->report)
            directory->report(directory->diagnostics, MM_NATIVE_SCAN_ENTRY, path, error);
    }
    free(path);
    return directory->result == MM_VFS_OK;
}

int mm_vfs_read_directory_utf8(const char *directory, MMVfsVisit *visit, void *visitor,
                               MMNativeContentError report, void *diagnostics)
{
    NativeDirectory reader;
    int scanned;
    reader.directory = directory;
    reader.visit = visit;
    reader.visitor = visitor;
    reader.report = report;
    reader.diagnostics = diagnostics;
    reader.result = MM_VFS_OK;
    scanned = mm_native_visit_entries_utf8(directory, visit_file, directory_error, &reader);
    return scanned == 1 || reader.result != MM_VFS_OK ? reader.result : MM_VFS_IO;
}

typedef struct DirectoryDiagnostics
{
    MMNativeContentError report;
    void *context;
} DirectoryDiagnostics;

static int read_mount_directory(void *context, const char *path, MMVfsVisit *visit, void *visitor)
{
    const DirectoryDiagnostics *diagnostics = context;
    return mm_vfs_read_directory_utf8(path, visit, visitor, diagnostics->report, diagnostics->context);
}

int mm_vfs_mount_directory_utf8(MMVfs *vfs, const char *source, const char *directory, MMNativeContentError report,
                                void *diagnostics)
{
    DirectoryDiagnostics errors;
    errors.report = report;
    errors.context = diagnostics;
    return mm_vfs_mount_directory(vfs, source, directory, read_mount_directory, &errors);
}

typedef struct RetailDirectory
{
    MMVfs *vfs;
    const char *root;
    MMNativeContentError report;
    void *diagnostics;
    int result;
} RetailDirectory;

static void retail_error(RetailDirectory *retail, MMNativeScanOperation operation, const char *path, int error)
{
    retail->result = MM_VFS_IO;
    if (retail->report)
        retail->report(retail->diagnostics, operation, path, error);
}

static int retail_root(void *context)
{
    RetailDirectory *retail = context;
    int error, found = mm_native_path_is_directory_utf8(retail->root, &error);
    if (found < 0)
        retail_error(retail, MM_NATIVE_SCAN_STATUS, retail->root, error);
    return found;
}

static int retail_file(void *context, const char *name)
{
    RetailDirectory *retail = context;
    char *path = mm_native_child_path_utf8(retail->root, name);
    int found, error;
    if (!path)
    {
        retail->result = MM_VFS_MEMORY;
        return -1;
    }
    found = mm_native_path_exists_utf8(path, &error);
    if (found < 0)
        retail_error(retail, MM_NATIVE_SCAN_STATUS, path, error);
    free(path);
    return found;
}

typedef struct RetailScan
{
    RetailDirectory *retail;
    MMStockRetailVisit *visit;
    void *visitor;
} RetailScan;

static int visit_retail_directory(void *context, const char *name)
{
    RetailScan *scan = context;
    RetailDirectory *retail = scan->retail;
    char *path = mm_native_child_path_utf8(retail->root, name);
    int found, error;
    if (!path)
    {
        retail->result = MM_VFS_MEMORY;
        return 0;
    }
    found = mm_native_path_is_directory_utf8(path, &error);
    if (found < 0)
        retail_error(retail, MM_NATIVE_SCAN_ENTRY, path, error);
    free(path);
    return found == 0 || (found > 0 && scan->visit(scan->visitor, name));
}

static void retail_scan_error(void *context, MMNativeScanOperation operation, const char *leaf, int error)
{
    RetailScan *scan = context;
    (void)leaf;
    retail_error(scan->retail, operation, scan->retail->root, error);
}

static int scan_retail_directories(void *context, MMStockRetailVisit *visit, void *visitor)
{
    RetailDirectory *retail = context;
    RetailScan scan;
    int scanned;
    scan.retail = retail;
    scan.visit = visit;
    scan.visitor = visitor;
    scanned = mm_native_visit_entries_utf8(retail->root, visit_retail_directory, retail_scan_error, &scan);
    return retail->result == MM_VFS_OK ? scanned : -1;
}

static int mount_retail(void *context, const char *child, const char *source)
{
    RetailDirectory *retail = context;
    char *path = child ? mm_native_child_path_utf8(retail->root, child) : NULL;
    if (child && !path)
    {
        retail->result = MM_VFS_MEMORY;
        return -1;
    }
    retail->result = mm_vfs_mount_directory_utf8(retail->vfs, source, child ? path : retail->root,
                                                retail->report, retail->diagnostics);
    free(path);
    return retail->result == MM_VFS_OK ? (!child || mm_vfs_mounted(retail->vfs, source)) : -1;
}

int mm_vfs_mount_retail_utf8(MMVfs *vfs, const char *root, MMStockRetailLayout layout,
                             MMNativeContentError report, void *diagnostics)
{
    RetailDirectory retail;
    MMStockRetailMount services = {NULL, retail_root, retail_file, scan_retail_directories, mount_retail};
    int success;
    retail.vfs = vfs;
    retail.root = root;
    retail.report = report;
    retail.diagnostics = diagnostics;
    retail.result = MM_VFS_OK;
    services.context = &retail;
    success = mm_stock_mount_retail(layout, &services);
    return success || retail.result != MM_VFS_OK ? retail.result : MM_VFS_IO;
}

typedef struct ExternalDirectory
{
    const char *root;
    char *path;
    MMNativeContentError report;
    void *diagnostics;
    int result;
} ExternalDirectory;

static MMStockStatus probe_external(void *context, MMStockLocation location, const char *child)
{
    ExternalDirectory *directory = context;
    char *path = mm_native_child_path_utf8(directory->root, child);
    int found, error;
    (void)location;
    if (!path)
    {
        directory->result = MM_VFS_MEMORY;
        return MM_STOCK_ERROR;
    }
    found = mm_native_path_is_directory_utf8(path, &error);
    if (found > 0)
    {
        directory->path = path;
        return MM_STOCK_READY;
    }
    if (found < 0 && directory->report)
        directory->report(directory->diagnostics, MM_NATIVE_SCAN_STATUS, path, error);
    free(path);
    return found < 0 ? MM_STOCK_ERROR : MM_STOCK_MISSING;
}

static int read_external(void *context, const char *child, MMVfsVisit *visit, void *visitor)
{
    const ExternalDirectory *directory = context;
    (void)child;
    return mm_vfs_read_directory_utf8(directory->path, visit, visitor, directory->report, directory->diagnostics);
}

int mm_stock_inspect_external_utf8(const char *root, const MMStockExpansionDefinition *definition,
                                   MMStockStatus *status, char **path, MMNativeContentError report, void *diagnostics)
{
    ExternalDirectory directory;
    const char *child;
    int result;
    directory.root = root;
    directory.path = NULL;
    directory.report = report;
    directory.diagnostics = diagnostics;
    directory.result = MM_VFS_OK;
    result = mm_stock_inspect_external(probe_external, read_external, &directory, definition->source_title,
                                       definition->source_folder, definition->archives, definition->archive_count,
                                       status, &child);
    if (result == MM_VFS_OK)
        *path = directory.path;
    else
        free(directory.path);
    return directory.result == MM_VFS_OK ? result : directory.result;
}
