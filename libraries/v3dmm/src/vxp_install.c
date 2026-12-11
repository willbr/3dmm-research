/* Licensed under the MIT License. */
#include "mm/vxp_selection.h"
#include "mm/vxp_mount.h"
#include "mm/native_movie_save.h"
#include "mm/native_path.h"
#include "mm/native_stage.h"
#include "vxp_json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const MMWide start = {0, 0};
static const char archive_leaf[] = "package.vxp";
static const char manifest_leaf[] = "content.json";
static const char sqlite_catalog_leaf[] = "catalog.sqlite3";
static const char legacy_catalog_leaf[] = "catalog.json";

static int add_digest(void *context, const void *bytes, size_t count)
{
    mm_sha256_update(context, bytes, count);
    return 1;
}

static int digest_input(const MMNativeInput *input, char digest[MM_SHA256_TEXT_BYTES])
{
    MMNativeInputRange range;
    MMSha256 hash;
    MMVmmReader reader = {NULL, {0, 0}, mm_native_input_read_at};
    MMVmmTransfer transfer = {NULL, add_digest, NULL};
    if (!mm_native_input_range(input, start, input->length, &range))
        return 0;
    mm_sha256_init(&hash);
    reader.context = &range;
    reader.length = range.length;
    transfer.context = &hash;
    if (mm_vmm_transfer(&reader, start, reader.length, &transfer) != MM_VMM_OK)
        return 0;
    mm_sha256_digest(&hash, digest);
    return 1;
}

static int digest_file(const char *path, char digest[MM_SHA256_TEXT_BYTES])
{
    MMNativeInput input = {0};
    int ok;
    if (!mm_native_input_open_nofollow(&input, path))
        return 0;
    ok = digest_input(&input, digest);
    mm_native_input_close(&input);
    return ok;
}

static char *path_buffer(const char *directory, size_t leaf_capacity, char **leaf)
{
    const size_t length = strlen(directory);
    char *path;
    size_t prefix = length;
    if (length > (size_t)-1 - leaf_capacity - 1)
        return NULL;
    path = malloc(length + leaf_capacity + 1);
    if (!path)
        return NULL;
    memcpy(path, directory, length);
    if (!length || !mm_native_is_separator(directory[length - 1]))
        path[prefix++] = mm_native_separator();
    *leaf = path + prefix;
    return path;
}

int mm_vxp_read_mounts(const MMVxpFiles *files, const char *directory, MMVfsVisit *visit, void *receiver)
{
    const size_t count = mm_vxp_files_count(files);
    size_t i, capacity = 0;
    char *absolute, *path, *leaf;
    int status = MM_VFS_OK;
    for (i = 0; i < count; ++i)
    {
        const MMVxpFile *member = mm_vxp_files_at(files, i);
        if (mm_vfs_is_portable_member(member->name))
        {
            const size_t bytes = strlen(member->filename) + 1;
            if (!mm_vxp_stored_name_valid(member->filename))
                return MM_VFS_NAME;
            if (bytes > capacity)
                capacity = bytes;
        }
    }
    if (!capacity)
        return MM_VFS_OK;
    absolute = mm_native_normalized_path_utf8(*directory ? directory : ".");
    if (!absolute)
        return MM_VFS_IO;
    path = path_buffer(absolute, capacity, &leaf);
    free(absolute);
    if (!path)
        return MM_VFS_MEMORY;
    for (i = 0; i < count; ++i)
    {
        const MMVxpFile *member = mm_vxp_files_at(files, i);
        if (mm_vfs_is_portable_member(member->name))
        {
            MMVfsMount row;
            strcpy(leaf, member->filename);
            row.name = member->name;
            row.location = path;
            if (!visit(receiver, &row))
            {
                status = MM_VFS_IO;
                break;
            }
        }
    }
    free(path);
    return status;
}

int mm_vxp_measure_mount_file(void *access, const char *location, MMVfsPosition *size)
{
    const MMVxpMountFileAccess *files = access;
    MMVxpMountFileFailure failure = MM_VXP_MOUNT_FILE_SIZE;
    MMWide bytes;
    if (files && files->require_native_name)
    {
        MMNativeFilename storage = {0};
        const MMFilenameValue filename = mm_native_filename_view(&storage);
        if (!mm_native_filename_build_utf8(&filename, location, MM_FILENAME_NIL))
            failure = MM_VXP_MOUNT_FILE_NAME;
    }
    if (failure == MM_VXP_MOUNT_FILE_SIZE && mm_native_path_size_utf8(location, &bytes))
    {
        size->high = (MMU32)bytes.high;
        size->low = bytes.low;
        return 1;
    }
    if (files && files->failed)
        files->failed(files->context, location, failure);
    return 0;
}

static MMVxpInstallStatus installed_directory(const char *root, const char *hash, char **directory, int *present)
{
    char *leaf;
    MMNativeInputStatus status;
    if (!mm_sha256_text_valid(hash, strlen(hash)))
        return MM_VXP_INSTALL_INVALID_ID;
    *directory = path_buffer(root, MM_SHA256_TEXT_BYTES, &leaf);
    if (!*directory)
        return MM_VXP_INSTALL_MEMORY;
    strcpy(leaf, hash);
    status = mm_native_directory_status_utf8(*directory);
    *present = status == MM_NATIVE_INPUT_FOUND;
    return status == MM_NATIVE_INPUT_ERROR ? MM_VXP_INSTALL_LOCATION : MM_VXP_INSTALL_OK;
}

typedef struct InstalledFiles
{
    MMNativeInput input;
    char *path, *leaf;
    char stamp[MM_NATIVE_INPUT_STAMP_CAPACITY];
} InstalledFiles;

static int observe_file(void *context, const MMVxpFile *file, MMVxpFileObservation *observation)
{
    InstalledFiles *access = context;
    mm_native_input_close(&access->input);
    strcpy(access->leaf, file->filename);
    if (!mm_native_input_open_observed(&access->input, access->path, access->stamp))
        return 0;
    observation->bytes = access->input.length;
    observation->stamp = access->stamp;
    return 1;
}

static int digest_observed(void *context, const MMVxpFile *file, char *digest)
{
    InstalledFiles *access = context;
    (void)file;
    return digest_input(&access->input, digest);
}

static MMVxpInstallStatus verify_directory(const char *directory, MMVxpFiles *files, int force, int *changed,
                                           MMVxpInstallResult *result)
{
    InstalledFiles access = {0};
    MMVxpFileServices services = {NULL, observe_file, digest_observed};
    size_t i, capacity = 1;
    if (mm_native_directory_status_utf8(directory) == MM_NATIVE_INPUT_ERROR)
        return MM_VXP_INSTALL_LOCATION;
    for (i = 0; i < mm_vxp_files_count(files); ++i)
    {
        const size_t bytes = strlen(mm_vxp_files_at(files, i)->filename) + 1;
        if (bytes > capacity)
            capacity = bytes;
    }
    access.path = path_buffer(directory, capacity, &access.leaf);
    if (!access.path)
        return MM_VXP_INSTALL_MEMORY;
    *access.leaf = 0;
    services.context = &access;
    result->verification = mm_vxp_files_verify(files, force, &services, changed);
    if (result->verification != MM_VXP_FILES_OK)
    {
        strncpy(result->failed_filename, access.leaf, sizeof(result->failed_filename) - 1);
        result->failed_filename[sizeof(result->failed_filename) - 1] = 0;
    }
    mm_native_input_close(&access.input);
    free(access.path);
    return result->verification == MM_VXP_FILES_OK ? MM_VXP_INSTALL_OK : MM_VXP_INSTALL_VERIFY;
}

typedef struct FileRecords
{
    MMVxpInstallResult *result;
    MMVxpFiles *files;
    MMVxpManifest *manifest;
    char *path, *leaf;
    MMVxpInstallStatus failure;
} FileRecords;

static int read_chunky_at(void *context, MMU32 offset, void *bytes, size_t count)
{
    MMWide position;
    position.low = offset;
    position.high = 0;
    return mm_native_input_read_at(context, position, bytes, count);
}

static MMVxpInstallStatus inspect_member(const char *path, const MMVxpMember *member,
                                         MMVxpInstallResult *result, char digest[MM_SHA256_TEXT_BYTES])
{
    const unsigned short one = 1;
    MMChunkPolicy policy = {0, 0, 516};
    MMNativeInput input = {0};
    MMNativeInputRange range;
    MMReadStream stream;
    MMVxpInstallStatus status = MM_VXP_INSTALL_CHUNKY;
    policy.native_big_endian = *(const unsigned char *)&one == 0;
    result->chunky = MM_CHUNK_ARCHIVE_INDEX;
    if (!mm_native_input_open_nofollow(&input, path))
        return status;
    if (!input.length.high && input.length.low == member->bytes.low && !member->bytes.high &&
        mm_native_input_range(&input, start, input.length, &range))
    {
        stream.context = &range;
        stream.length = input.length.low;
        stream.read_at = read_chunky_at;
        result->chunky = mm_chunk_archive_validate(&stream, &policy, MM_VXP_DEFAULT_MEMBER_BYTES,
                                                   member->kind == MM_VXP_THUMBNAILS);
        if (result->chunky == MM_CHUNK_ARCHIVE_OK)
            status = digest_input(&input, digest) ? MM_VXP_INSTALL_OK : MM_VXP_INSTALL_HASH;
    }
    mm_native_input_close(&input);
    return status;
}

static int record_member(void *context, const MMVxpMember *member, const char *filename)
{
    FileRecords *records = context;
    char digest[MM_SHA256_TEXT_BYTES];
    MMVxpFile row;
    if (records->manifest)
    {
        if (!mm_vxp_manifest_hash(records->manifest, filename, digest))
            records->failure = MM_VXP_INSTALL_MANIFEST_HASH;
    }
    else
    {
        strcpy(records->leaf, filename);
        records->failure = inspect_member(records->path, member, records->result, digest);
    }
    if (records->failure != MM_VXP_INSTALL_OK)
        return 0;
    row.name = member->name;
    row.filename = filename;
    row.hash = digest;
    row.stamp = "";
    row.bytes.low = member->bytes.low;
    row.bytes.high = (MMI32)member->bytes.high;
    row.verified = 0;
    if (!mm_vxp_files_append(records->files, &row))
        records->failure = MM_VXP_INSTALL_MEMORY;
    return records->failure == MM_VXP_INSTALL_OK;
}

static MMVxpFiles *archive_records(const char *hash, MMWide length)
{
    MMVxpFiles *files = mm_vxp_files_create();
    MMVxpFile row = {"", archive_leaf, NULL, "", {0, 0}, 0};
    row.hash = hash;
    row.bytes = length;
    if (files && !mm_vxp_files_append(files, &row))
    {
        mm_vxp_files_close(files);
        files = NULL;
    }
    return files;
}

static int compare_leaves(const void *a, const void *b)
{
    const MMVxpFile *const *left = a, *const *right = b;
    return strcmp((*left)->filename, (*right)->filename);
}

static MMVxpInstallStatus write_manifest(const char *path, const MMVxpFiles *files)
{
    const size_t count = mm_vxp_files_count(files) - 1;
    const MMVxpFile **members = malloc(count * sizeof(*members));
    char line[sizeof("  \"\": \"\",\n") + MM_VXP_CONTENT_FILENAME_CAPACITY + MM_SHA256_TEXT_BYTES];
    void *file;
    size_t i;
    int ok;
    if (!members)
        return MM_VXP_INSTALL_MEMORY;
    for (i = 0; i < count; ++i)
        members[i] = mm_vxp_files_at(files, i + 1);
    qsort(members, count, sizeof(*members), compare_leaves);
    file = mm_native_file_create_output(path);
    ok = file && mm_native_file_write_exact(file, "{\n", 2);
    for (i = 0; ok && i < count; ++i)
    {
        const int bytes = sprintf(line, "  \"%s\": \"%s\"%s\n", members[i]->filename, members[i]->hash,
                                  i + 1 < count ? "," : "");
        ok = mm_native_file_write_exact(file, line, (size_t)bytes);
    }
    free(members);
    if (file)
    {
        ok = ok && mm_native_file_write_exact(file, "}\n", 2);
        if (!mm_native_file_close_checked(file) || !ok)
        {
            mm_native_path_delete_utf8(path);
            ok = 0;
        }
    }
    return ok ? MM_VXP_INSTALL_OK : MM_VXP_INSTALL_MANIFEST;
}

static MMVmmResult copy_archive(const MMVmmRetainedDependency *input, const char *path)
{
    MMVmmSourceRange range;
    MMVmmResult status = mm_vmm_source_open_range(input->archive, input->archive_offset, input->archive_length, &range);
    if (status == MM_VMM_OK)
    {
        const MMVmmReader reader = mm_vmm_source_range_reader(&range);
        status = mm_vmm_copy_file(path, &reader);
        mm_vmm_source_range_close(&range);
    }
    return status;
}

static MMVmmResult open_package(const MMVmmRetainedDependency *row, MMVmmPackage **package,
                               const MMVmmWriteHooks *errors)
{
    return mm_vmm_package_open(row, package, errors ? errors->package_error : NULL, errors ? errors->context : NULL);
}

static MMVmmResult open_archive(const char *archive, MMVmmSource **source, MMVmmPackage **package,
                                const MMVmmWriteHooks *errors)
{
    MMVmmRetainedDependency row = {0};
    MMVmmResult status = mm_vmm_source_open_nofollow(archive, source);
    if (status != MM_VMM_OK)
        return status;
    row.archive = *source;
    row.archive_length = mm_vmm_source_length(*source);
    return open_package(&row, package, errors);
}

static MMVxpInstallStatus recover_records(const char *destination, const MMVxpPackage *package, FileRecords *records)
{
    char *leaf, *path = path_buffer(destination, sizeof(manifest_leaf), &leaf);
    MMVxpJsonStatus opened;
    int ok;
    if (!path)
        return MM_VXP_INSTALL_MEMORY;
    strcpy(leaf, manifest_leaf);
    opened = mm_vxp_manifest_open(path, &records->manifest);
    free(path);
    if (opened != MM_VXP_JSON_OK)
        return opened == MM_VXP_JSON_MEMORY ? MM_VXP_INSTALL_MEMORY : MM_VXP_INSTALL_MANIFEST;
    ok = mm_vxp_materialize(package, record_member, records);
    mm_vxp_manifest_close(records->manifest);
    return ok ? MM_VXP_INSTALL_OK : records->failure;
}

/* Keep readable labels even when the member manifest cannot be recovered. */
static MMVxpInstallStatus inspect_installed(const char *directory, const char *hash,
    const MMVxpInstallServices *services, MMVxpInstallResult *result, MMVxpPackage *metadata, MMVxpFiles **files)
{
    MMVmmSource *source = NULL;
    MMVmmPackage *package = NULL;
    FileRecords records = {0};
    MMVxpInstallStatus status;
    char *leaf, *archive = path_buffer(directory, sizeof(archive_leaf), &leaf);
    if (!archive)
        return MM_VXP_INSTALL_MEMORY;
    strcpy(leaf, archive_leaf);
    result->source = open_archive(archive, &source, &package, services->package_errors);
    free(archive);
    if (result->source == MM_VMM_OK)
    {
        mm_vmm_package_take_metadata(package, metadata);
        records.files = archive_records(hash, mm_vmm_source_length(source));
    }
    mm_vmm_package_close(package);
    mm_vmm_source_close(source);
    if (result->source != MM_VMM_OK)
        return result->source == MM_VMM_OPEN_FAILED ? MM_VXP_INSTALL_ARCHIVE : MM_VXP_INSTALL_SOURCE;
    if (!records.files)
        return MM_VXP_INSTALL_MEMORY;

    status = recover_records(directory, metadata, &records);
    if (status == MM_VXP_INSTALL_OK)
    {
        mm_vxp_files_sort(records.files);
        *files = records.files;
    }
    else
        mm_vxp_files_close(records.files);
    return status;
}

static MMVxpInstallStatus inspect_hash(const char *root, const char *hash, const MMVxpInstallServices *services,
    MMVxpInstallResult *result, MMVxpPackage *metadata, MMVxpFiles **files)
{
    char *path = NULL;
    MMVxpInstallStatus status;
    int present;
    memset(result, 0, sizeof(*result));
    status = installed_directory(root, hash, &path, &present);
    if (status == MM_VXP_INSTALL_OK)
    {
        memcpy(result->hash, hash, sizeof(result->hash));
        status = inspect_installed(path, hash, services, result, metadata, files);
    }
    free(path);
    return status;
}

static MMVxpInstallation catalogue_row(const MMVxpPackage *metadata, const char *hash, int enabled,
                                        const char *diagnostic)
{
    MMVxpInstallation entry;
    entry.hash = hash;
    entry.name = metadata->name ? metadata->name : hash;
    entry.author = !*diagnostic && metadata->author ? metadata->author : "";
    entry.short_name = metadata->short_name ? metadata->short_name : "";
    entry.error = diagnostic;
    entry.enabled = enabled;
    return entry;
}

typedef struct LegacyCatalog
{
    const char *root;
    const MMVxpInstallServices *services;
    MMVxpLegacyDiagnostic *describe;
    MMVxpInstallResult *result;
    MMVxpDbImportRow *append;
    void *writer;
    MMVxpInstallStatus status;
} LegacyCatalog;

static int import_legacy_installation(void *context, const char *hash, int enabled)
{
    LegacyCatalog *catalog = context;
    MMVxpPackage metadata = {0};
    MMVxpFiles *files = NULL;
    MMVxpInstallStatus status = inspect_hash(catalog->root, hash, catalog->services, catalog->result, &metadata, &files);
    const char *reason = status == MM_VXP_INSTALL_OK ? "" :
        catalog->describe(catalog->services->context, status, catalog->result);
    if (reason)
    {
        const MMVxpInstallation entry = catalogue_row(&metadata, hash, enabled, reason);
        status = catalog->append(catalog->writer, &entry, files) ? MM_VXP_INSTALL_OK : MM_VXP_INSTALL_DATABASE;
    }
    mm_vxp_files_close(files);
    mm_vxp_dispose(&metadata);
    catalog->status = status;
    return status == MM_VXP_INSTALL_OK;
}

static int read_legacy_catalog(void *context, MMVxpDbImportRow *append, void *writer)
{
    LegacyCatalog *catalog = context;
    char *leaf, *path = path_buffer(catalog->root, sizeof(legacy_catalog_leaf), &leaf);
    MMVxpJsonStatus status;
    if (!path)
    {
        catalog->status = MM_VXP_INSTALL_MEMORY;
        return 0;
    }
    strcpy(leaf, legacy_catalog_leaf);
    catalog->append = append;
    catalog->writer = writer;
    status = mm_vxp_read_legacy_json(path, import_legacy_installation, catalog);
    free(path);
    switch (status)
    {
    case MM_VXP_JSON_OK:
    case MM_VXP_JSON_MISSING: return 1;
    case MM_VXP_JSON_MEMORY: catalog->status = MM_VXP_INSTALL_MEMORY; break;
    case MM_VXP_JSON_ID: catalog->status = MM_VXP_INSTALL_INVALID_ID; break;
    case MM_VXP_JSON_DUPLICATE: catalog->status = MM_VXP_INSTALL_DUPLICATE_ID; break;
    case MM_VXP_JSON_INVALID: catalog->status = MM_VXP_INSTALL_LEGACY_CATALOG; break;
    case MM_VXP_JSON_VISITOR: break;
    }
    return 0;
}

MMVxpInstallStatus mm_vxp_migrate_legacy_catalog(MMVxpDatabase *db, const char *root,
    const MMVxpInstallServices *services, MMVxpLegacyDiagnostic *describe, MMVxpInstallResult *result)
{
    LegacyCatalog catalog = {0};
    catalog.root = root;
    catalog.services = services;
    catalog.describe = describe;
    catalog.result = result;
    memset(result, 0, sizeof(*result));
    if (mm_vxp_db_migrate(db, read_legacy_catalog, &catalog))
        return MM_VXP_INSTALL_OK;
    return catalog.status == MM_VXP_INSTALL_OK ? MM_VXP_INSTALL_DATABASE : catalog.status;
}

static MMVxpInstallStatus resolve_installation(MMVxpDatabase *db, const char *root, const char *hash,
    int retryable, int force, const MMVxpInstallServices *services, MMVxpFiles **output,
    char **resolved_directory, MMVxpInstallResult *result)
{
    MMVxpPackage metadata = {0};
    MMVxpFiles *files = NULL;
    MMVxpInstallStatus status;
    char *directory = NULL;
    int present, enabled, changed;
    memset(result, 0, sizeof(*result));
    status = installed_directory(root, hash, &directory, &present);
    if (status != MM_VXP_INSTALL_OK)
        goto done;
    memcpy(result->hash, hash, sizeof(result->hash));
    if (retryable)
        status = inspect_installed(directory, hash, services, result, &metadata, &files);
    else
    {
        files = mm_vxp_db_files(db, hash);
        if (!files)
            status = MM_VXP_INSTALL_DATABASE;
    }
    if (status != MM_VXP_INSTALL_OK)
        goto done;
    status = verify_directory(directory, files, force || retryable, &changed, result);
    if (status != MM_VXP_INSTALL_OK)
        goto done;
    if (retryable)
    {
        const MMVxpInstallation entry = catalogue_row(&metadata, hash, 0, "");
        if (!mm_vxp_db_repair(db, &entry, files, &enabled))
            status = MM_VXP_INSTALL_DATABASE;
    }
    else if (changed && !mm_vxp_db_verified(db, hash, files))
        status = MM_VXP_INSTALL_DATABASE;

done:
    if (status == MM_VXP_INSTALL_OK)
    {
        *output = files;
        if (resolved_directory)
        {
            *resolved_directory = directory;
            directory = NULL;
        }
    }
    else
        mm_vxp_files_close(files);
    mm_vxp_dispose(&metadata);
    free(directory);
    return status;
}

MMVxpInstallStatus mm_vxp_resolve_installation(MMVxpDatabase *db, const char *root, const char *hash,
    int retryable, int force, const MMVxpInstallServices *services, MMVxpFiles **output, MMVxpInstallResult *result)
{
    return resolve_installation(db, root, hash, retryable, force, services, output, NULL, result);
}

typedef struct CatalogRefresh
{
    const MMVxpCatalogView *view;
    size_t count;
    unsigned char retryable[MM_VXP_DEFAULT_MEMBERS];
} CatalogRefresh;

struct MMVxpInstalledCatalog
{
    MMVxpDatabase *db;
    MMVmmPackageCatalog *entries;
    unsigned char retryable[MM_VXP_DEFAULT_MEMBERS];
};

struct MMVxpInstalledMembers
{
    char *directory, *archive, *name;
    char id[MM_SHA256_TEXT_BYTES];
    MMVxpFiles *files;
};

static MMVxpInstallStatus set_member_identity(MMVxpInstalledMembers *members, const MMVmmPackageCatalog *catalog,
                                              const char *id)
{
    const MMVmmCatalogEntry *entry = mm_vmm_package_catalog_at(catalog, mm_vmm_package_catalog_find(catalog, id));
    char *leaf;
    size_t name_bytes;
    if (!entry)
        return MM_VXP_INSTALL_INVALID_ID;
    name_bytes = strlen(entry->name) + 1;
    members->archive = path_buffer(members->directory, sizeof(archive_leaf), &leaf);
    members->name = malloc(name_bytes);
    if (!members->archive || !members->name)
        return MM_VXP_INSTALL_MEMORY;
    strcpy(leaf, archive_leaf);
    memcpy(members->id, id, sizeof(members->id));
    memcpy(members->name, entry->name, name_bytes);
    return MM_VXP_INSTALL_OK;
}

static int read_catalog_row(void *context, const MMVxpInstallation *row, MMVxpFiles *files)
{
    CatalogRefresh *refresh = context;
    refresh->retryable[refresh->count++] = *row->error != '\0';
    if (refresh->view)
        return refresh->view->visit(refresh->view->context, row, files);
    mm_vxp_files_close(files);
    return 1;
}

static void refresh_installed_catalog(MMVxpInstalledCatalog *catalog, const MMVxpCatalogView *view,
                                      MMVxpInstalledMembers *members, MMVxpCatalogResult *result)
{
    MMVmmPackageCatalog *entries = mm_vmm_package_catalog_create();
    CatalogRefresh refresh = {0};
    if (!entries)
    {
        result->status = MM_VXP_INSTALL_MEMORY;
        return;
    }
    refresh.view = view;
    if (!mm_vxp_db_read(catalog->db, entries, read_catalog_row, &refresh))
    {
        mm_vmm_package_catalog_close(entries);
        result->database = *mm_vxp_db_error(catalog->db);
        result->status = MM_VXP_INSTALL_DATABASE;
        return;
    }
    if (members)
    {
        result->status = set_member_identity(members, entries, result->install.hash);
        if (result->status != MM_VXP_INSTALL_OK)
        {
            mm_vmm_package_catalog_close(entries);
            return;
        }
    }
    if (catalog->entries)
        mm_vmm_package_catalog_replace(catalog->entries, entries);
    else
        catalog->entries = entries;
    memcpy(catalog->retryable, refresh.retryable, refresh.count);
    result->refreshed = 1;
}

static MMVxpCatalogPathStatus catalog_path_error(MMVxpCatalogPathError *report, void *context,
    MMVxpCatalogPathOperation operation, const char *path, int native_error)
{
    if (report)
        report(context, operation, path, native_error);
    return MM_VXP_CATALOG_PATH_FAILED;
}

static MMVxpCatalogPathStatus probe_catalog_leaf(const char *directory, const char *leaf,
    MMVxpCatalogPathError *report, void *context)
{
    char *path = mm_native_child_path_utf8(directory, leaf);
    MMVxpCatalogPathStatus status;
    int found, error;
    if (!path)
        return MM_VXP_CATALOG_PATH_MEMORY;
    found = mm_native_path_exists_utf8(path, &error);
    status = found > 0 ? MM_VXP_CATALOG_PATH_READY : MM_VXP_CATALOG_PATH_ABSENT;
    if (found < 0)
        status = catalog_path_error(report, context, MM_VXP_CATALOG_PATH_STATUS, path, error);
    free(path);
    return status;
}

MMVxpCatalogPathStatus mm_vxp_installed_catalog_paths_utf8(const char *directory, int create,
    char **root, char **database, MMVxpCatalogPathError *report, void *context)
{
    char *absolute = NULL, *canonical = NULL, *path = NULL;
    MMVxpCatalogPathStatus status;
    int error, link;
    if (create)
    {
        absolute = mm_native_absolute_path_utf8_result(directory, &error);
        if (!absolute)
            return catalog_path_error(report, context, MM_VXP_CATALOG_PATH_ABSOLUTE, directory, error);
        directory = absolute;
        if (mm_native_directory_ensure_utf8(directory, &error) != 1)
        {
            status = catalog_path_error(report, context, MM_VXP_CATALOG_PATH_CREATE, directory, error);
            goto done;
        }
    }
    else
    {
        status = probe_catalog_leaf(directory, sqlite_catalog_leaf, report, context);
        if (status == MM_VXP_CATALOG_PATH_ABSENT)
            status = probe_catalog_leaf(directory, legacy_catalog_leaf, report, context);
        if (status != MM_VXP_CATALOG_PATH_READY)
            return status;
    }
    canonical = mm_native_canonical_path_utf8(directory, &error);
    if (!canonical)
    {
        status = catalog_path_error(report, context, MM_VXP_CATALOG_PATH_CANONICAL, directory, error);
        goto done;
    }
    path = mm_native_child_path_utf8(canonical, sqlite_catalog_leaf);
    if (!path)
    {
        status = MM_VXP_CATALOG_PATH_MEMORY;
        goto done;
    }
    link = mm_native_path_symlink_status_utf8(path, &error);
    if (link)
    {
        status = catalog_path_error(report, context,
            link > 0 ? MM_VXP_CATALOG_PATH_SYMLINK : MM_VXP_CATALOG_PATH_LINK_STATUS, path, error);
        goto done;
    }
    *root = canonical;
    *database = path;
    free(absolute);
    return MM_VXP_CATALOG_PATH_READY;
done:
    free(path);
    free(canonical);
    free(absolute);
    return status;
}

MMVxpInstalledCatalog *mm_vxp_installed_catalog_open(const char *root, const char *database,
    const MMVxpInstallServices *services, MMVxpLegacyDiagnostic *describe, const MMVxpCatalogView *view,
    MMVxpCatalogResult *result)
{
    const size_t length = strlen(root);
    MMVxpInstalledCatalog *catalog;
    memset(result, 0, sizeof(*result));
    result->status = MM_VXP_INSTALL_MEMORY;
    if (length > (size_t)-1 - sizeof(*catalog) - 1)
        return NULL;
    catalog = calloc(1, sizeof(*catalog) + length + 1);
    if (!catalog)
        return NULL;
    memcpy(catalog + 1, root, length + 1);
    catalog->db = mm_vxp_db_open(database, &result->database);
    result->status = MM_VXP_INSTALL_DATABASE;
    if (catalog->db)
    {
        result->status = mm_vxp_migrate_legacy_catalog(catalog->db, root, services, describe, &result->install);
        if (result->status == MM_VXP_INSTALL_OK)
            refresh_installed_catalog(catalog, view, NULL, result);
        if (result->status == MM_VXP_INSTALL_OK)
            return catalog;
        if (result->status == MM_VXP_INSTALL_DATABASE)
            result->database = *mm_vxp_db_error(catalog->db);
    }
    mm_vxp_installed_catalog_close(catalog);
    return NULL;
}

void mm_vxp_installed_catalog_close(MMVxpInstalledCatalog *catalog)
{
    if (catalog)
    {
        mm_vmm_package_catalog_close(catalog->entries);
        mm_vxp_db_close(catalog->db);
        free(catalog);
    }
}

const char *mm_vxp_installed_catalog_root(const MMVxpInstalledCatalog *catalog)
{
    return (const char *)(catalog + 1);
}

const MMVmmPackageCatalog *mm_vxp_installed_catalog_entries(const MMVxpInstalledCatalog *catalog)
{
    return catalog ? catalog->entries : NULL;
}

MMVxpCatalogPathStatus mm_vxp_lazy_catalog_get_utf8(MMVxpLazyCatalog *owner, const char *directory,
    MMVxpOpenAdmittedCatalog *open, MMVxpCatalogPathError *report, void *context, MMVxpInstalledCatalog **output)
{
    if (!owner->checked)
    {
        char *root, *database;
        MMVxpCatalogPathStatus status = mm_vxp_installed_catalog_paths_utf8(directory, 0, &root, &database,
                                                                          report, context);
        if (status == MM_VXP_CATALOG_PATH_READY)
        {
            MMVxpInstalledCatalog *opened = NULL;
            const int success = open(context, root, database, &opened);
            free(database);
            free(root);
            if (!success || !opened)
            {
                mm_vxp_installed_catalog_close(opened);
                return MM_VXP_CATALOG_PATH_FAILED;
            }
            owner->catalog = opened;
        }
        else if (status != MM_VXP_CATALOG_PATH_ABSENT)
            return status;
        owner->checked = 1;
    }
    *output = owner->catalog;
    return owner->catalog ? MM_VXP_CATALOG_PATH_READY : MM_VXP_CATALOG_PATH_ABSENT;
}

void mm_vxp_lazy_catalog_close(MMVxpLazyCatalog *owner)
{
    mm_vxp_installed_catalog_close(owner->catalog);
    owner->catalog = NULL;
    owner->checked = 0;
}

MMVxpCatalogPathStatus mm_vxp_catalog_lookup(const MMVxpCatalogLookup *lookup, MMVxpInstalledCatalog **catalog)
{
    if (!lookup)
    {
        *catalog = NULL;
        return MM_VXP_CATALOG_PATH_ABSENT;
    }
    return mm_vxp_lazy_catalog_get_utf8(lookup->owner, lookup->directory, lookup->open, lookup->path_error,
                                       lookup->context, catalog);
}

MMVxpInstalledMembers *mm_vxp_installed_catalog_resolve(MMVxpInstalledCatalog *catalog, const char *id, int force,
    const MMVxpInstallServices *services, const MMVxpCatalogView *view, MMVxpCatalogResult *result)
{
    const size_t slot = mm_vmm_package_catalog_find(catalog->entries, id);
    MMVxpInstalledMembers *members;
    memset(result, 0, sizeof(*result));
    result->status = MM_VXP_INSTALL_INVALID_ID;
    if (slot == MM_VMM_NO_CATALOG_ENTRY)
        return NULL;
    result->status = MM_VXP_INSTALL_MEMORY;
    members = calloc(1, sizeof(*members));
    if (!members)
        return NULL;
    result->status = resolve_installation(catalog->db, mm_vxp_installed_catalog_root(catalog), id,
        catalog->retryable[slot], force, services, &members->files, &members->directory, &result->install);
    if (result->status == MM_VXP_INSTALL_OK)
    {
        if (catalog->retryable[slot])
            refresh_installed_catalog(catalog, view, members, result);
        else
            result->status = set_member_identity(members, catalog->entries, result->install.hash);
    }
    if (result->status == MM_VXP_INSTALL_OK)
        return members;
    if (result->status == MM_VXP_INSTALL_DATABASE)
        result->database = *mm_vxp_db_error(catalog->db);
    mm_vxp_installed_members_close(members);
    return NULL;
}

const MMVxpFiles *mm_vxp_installed_members_files(const MMVxpInstalledMembers *members)
{
    return members->files;
}

const char *mm_vxp_installed_members_directory(const MMVxpInstalledMembers *members)
{
    return members->directory;
}

MMVxpFiles *mm_vxp_installed_members_take_files(MMVxpInstalledMembers *members)
{
    MMVxpFiles *files = members->files;
    members->files = NULL;
    return files;
}

void mm_vxp_installed_members_close(void *opaque)
{
    MMVxpInstalledMembers *members = opaque;
    if (members)
    {
        mm_vxp_files_close(members->files);
        free(members->name);
        free(members->archive);
        free(members->directory);
        free(members);
    }
}

void mm_vxp_installed_movie_entry(MMVxpInstalledMembers *members, MMMoviePackageEntry *entry)
{
    entry->id = members->id;
    entry->name = members->name;
    entry->installation = members;
}

const char *mm_vxp_installed_movie_archive(void *context, const MMMoviePackageEntry *entry)
{
    const MMVxpInstalledMembers *members = entry->installation;
    (void)context;
    return members->archive;
}

int mm_vxp_write_movie_package(const char *movie, const char *destination, const MMVmmWriteHooks *hooks,
                               MMMoviePackageWrite *write, void *writer, MMVxpMovieSaveResult *result)
{
    MMMoviePackageSaveFiles files = {NULL, NULL, NULL, NULL, mm_vxp_installed_movie_archive,
        mm_vmm_retain_archive_file, mm_vmm_source_close, mm_vmm_publish_movie};
    char *source, *output;
    int saved = 0;
    memset(result, 0, sizeof(*result));
    source = mm_native_absolute_path_utf8_result(movie, &result->path_error);
    if (!source)
    {
        result->path = movie;
        return 0;
    }
    output = mm_native_absolute_path_utf8_result(destination, &result->path_error);
    if (output)
    {
        files.movie = source;
        files.destination = output;
        files.hooks = hooks;
        saved = write(writer, &files, &result->written);
        free(output);
    }
    else
        result->path = destination;
    free(source);
    return saved;
}

void mm_vxp_installed_catalog_install(MMVxpInstalledCatalog *catalog, const MMVmmRetainedDependency *input,
    const MMVxpInstallServices *services, const MMVxpCatalogView *view, MMVxpCatalogResult *result)
{
    memset(result, 0, sizeof(*result));
    result->status = mm_vxp_install(catalog->db, mm_vxp_installed_catalog_root(catalog), catalog->entries,
                                   input, services, &result->install);
    if (result->status == MM_VXP_INSTALL_DATABASE)
        result->database = *mm_vxp_db_error(catalog->db);
    if (result->status == MM_VXP_INSTALL_OK ||
        (result->status == MM_VXP_INSTALL_EXISTING &&
         mm_vmm_package_catalog_find(catalog->entries, result->install.hash) == MM_VMM_NO_CATALOG_ENTRY))
        refresh_installed_catalog(catalog, view, NULL, result);
}

void mm_vxp_installed_catalog_set_enabled(MMVxpInstalledCatalog *catalog, const char *id, int enabled,
    const MMVxpCatalogView *view, MMVxpCatalogResult *result)
{
    memset(result, 0, sizeof(*result));
    if (!mm_vxp_db_set_enabled(catalog->db, id, enabled))
    {
        result->status = MM_VXP_INSTALL_DATABASE;
        result->database = *mm_vxp_db_error(catalog->db);
        return;
    }
    refresh_installed_catalog(catalog, view, NULL, result);
}

typedef struct WritableSelection
{
    const MMVmmDependencyList *dependencies;
    const MMVxpWritableMovieServices *host;
    MMVmmStockLibraries stock;
    MMMoviePackageSelection *selection;
    MMVxpInstalledMembers *pending;
    MMVxpCatalogResult *package;
} WritableSelection;

static int writable_library(void *context, size_t slot)
{
    const WritableSelection *writable = context;
    const MMVmmRetainedDependency *row = mm_vmm_dependency_list_at(writable->dependencies, slot);
    return mm_vmm_stock_library_available(writable->stock, mm_vmm_library_id(row->name));
}

static int open_writable_catalog(void *context, const MMVmmPackageCatalog **snapshot)
{
    const WritableSelection *writable = context;
    if (!writable->host->catalog)
        return 0;
    *snapshot = mm_vxp_installed_catalog_entries(writable->host->catalog);
    return 1;
}

static void publish_selection_view(const MMVxpSelectionServices *services, const MMVxpCatalogResult *result)
{
    if (result->refreshed && services->publish_view)
        services->publish_view(services->view_context);
}

static MMVxpInstalledMembers *resolve_selection_member(MMVxpInstalledCatalog *catalog, const char *id,
    const MMVxpSelectionServices *services, MMVxpCatalogResult *result)
{
    MMVxpInstalledMembers *members = mm_vxp_installed_catalog_resolve(catalog, id, 0, services->install,
                                                                      services->view, result);
    publish_selection_view(services, result);
    return members;
}

static int select_writable_package(void *context, size_t slot, const char *id, MMVmmPackage *embedded,
                                   const char **name)
{
    WritableSelection *writable = context;
    const MMVxpSelectionServices *services = &writable->host->selection;
    MMVxpCatalogResult *result = writable->package;
    char imported[MM_SHA256_TEXT_BYTES];
    MMMoviePackageEntry row;
    (void)embedded;
    mm_vxp_installed_members_close(writable->pending);
    writable->pending = NULL;
    if (!id)
    {
        const MMVmmRetainedDependency *source = mm_vmm_dependency_list_at(writable->dependencies, slot);
        mm_vxp_installed_catalog_install(writable->host->catalog, source, services->install, services->view, result);
        publish_selection_view(services, result);
        if (result->status != MM_VXP_INSTALL_OK && result->status != MM_VXP_INSTALL_EXISTING)
            return 0;
        memcpy(imported, result->install.hash, sizeof(imported));
        id = imported;
    }
    writable->pending = resolve_selection_member(writable->host->catalog, id, services, result);
    if (!writable->pending)
        return 0;
    mm_vxp_installed_movie_entry(writable->pending, &row);
    *name = row.name;
    return 1;
}

static const char *writable_kept_name(void *context, size_t slot)
{
    const WritableSelection *writable = context;
    return mm_movie_package_selection_at(writable->selection, slot)->name;
}

static int keep_writable_package(void *context)
{
    WritableSelection *writable = context;
    MMMoviePackageEntry row;
    mm_vxp_installed_movie_entry(writable->pending, &row);
    if (!mm_movie_package_selection_append(writable->selection, &row))
    {
        writable->package->status = MM_VXP_INSTALL_MEMORY;
        return 0;
    }
    writable->pending = NULL;
    return 1;
}

static MMVmmDependencyResult select_writable_dependencies(const MMVmmDependencyList *dependencies,
    const MMVxpWritableMovieServices *host, MMVmmStockLibraries stock, MMVxpWritableMovie *movie,
    MMVxpWritableSelectionResult *result)
{
    const MMVmmWriteHooks *hooks = host->selection.install->package_errors;
    WritableSelection writable = {0};
    MMVmmDependencyServices services = {NULL, writable_library, open_writable_catalog,
        select_writable_package, writable_kept_name, keep_writable_package};
    MMVmmDependencyResult status;
    memset(result, 0, sizeof(*result));
    result->failed = mm_vmm_dependency_list_count(dependencies);
    writable.selection = mm_movie_package_selection_create(mm_vxp_installed_members_close);
    if (!writable.selection)
        return MM_VMM_DEPENDENCIES_MEMORY;
    writable.dependencies = dependencies;
    writable.host = host;
    writable.stock = stock;
    writable.package = &result->package;
    services.context = &writable;
    status = mm_vmm_resolve_file_dependencies(dependencies, MM_VMM_WRITABLE_CATALOG, &services, movie->libraries,
        &result->failed, hooks ? hooks->package_error : NULL, hooks ? hooks->context : NULL, &result->opened);
    mm_vxp_installed_members_close(writable.pending);
    if (result->package.status == MM_VXP_INSTALL_MEMORY)
        status = MM_VMM_DEPENDENCIES_MEMORY;
    if (status == MM_VMM_DEPENDENCIES_OK)
        movie->selection = writable.selection;
    else
        mm_movie_package_selection_close(writable.selection);
    return status;
}

typedef struct WritableAdmission
{
    const MMVxpWritableMovieServices *host;
    MMVxpWritableMovie movie;
    char *workspace_parent;
    MMVxpMovieOpenNameError *missing_working;
} WritableAdmission;

static MMVmmDependencyList *create_stock_libraries(MMVmmStockLibraries stock)
{
    MMVmmDependencyList *libraries = mm_vmm_dependency_list_create(mm_vmm_source_close);
    if (libraries && mm_vmm_append_available_stock(libraries, stock) == MM_VMM_DEPENDENCIES_OK)
        return libraries;
    mm_vmm_dependency_list_close(libraries);
    return NULL;
}

static MMVmmResult admit_writable_packages(void *context, const MMVmmDependencyList *dependencies, MMVmmWork *work)
{
    WritableAdmission *admission = context;
    const MMVxpWritableMovieServices *host = admission->host;
    MMVmmStockLibraries stock = 0;
    MMVxpWritableSelectionResult result;
    MMVmmDependencyResult status;
    (void)work;
    if (!host->read_stock(host->context, &stock))
        return MM_VMM_READ_FAILED;
    if (admission->missing_working)
    {
        *admission->missing_working = MM_VXP_MOVIE_OPEN_NO_WORKING_NAME;
        return MM_VMM_READ_FAILED;
    }
    admission->movie.libraries = create_stock_libraries(stock);
    if (!admission->movie.libraries)
        return MM_VMM_NO_MEMORY;
    status = select_writable_dependencies(dependencies, host, stock, &admission->movie, &result);
    if (status == MM_VMM_DEPENDENCIES_OK)
        return MM_VMM_OK;
    if (host->failed)
        host->failed(host->context, dependencies, status, &result);
    return status == MM_VMM_DEPENDENCIES_MEMORY ? MM_VMM_NO_MEMORY : MM_VMM_READ_FAILED;
}

static MMVmmResult writable_workspace_parent(void *context, const char **parent)
{
    WritableAdmission *admission = context;
    const MMVxpWritableMovieServices *host = admission->host;
    int error;
    admission->workspace_parent = mm_native_child_path_utf8(mm_vxp_installed_catalog_root(host->catalog), "work");
    if (!admission->workspace_parent)
        return MM_VMM_NO_MEMORY;
    if (mm_native_directory_ensure_utf8(admission->workspace_parent, &error) != 1)
    {
        if (host->workspace_error)
            host->workspace_error(host->context, MM_VXP_CATALOG_PATH_CREATE, admission->workspace_parent, error);
        return MM_VMM_WORK_DIRECTORY;
    }
    *parent = admission->workspace_parent;
    return MM_VMM_OK;
}

void mm_vxp_writable_movie_close(MMVxpWritableMovie *movie)
{
    mm_movie_package_selection_close(movie->selection);
    mm_vmm_dependency_list_close(movie->libraries);
    mm_vmm_admission_close(&movie->bundle);
    memset(movie, 0, sizeof(*movie));
}

static MMVmmResult admit_installed_movie(const char *source, int required, const MMVxpWritableMovieServices *host,
                                         MMVxpWritableMovie *out, MMVxpMovieOpenNameError *missing_working)
{
    WritableAdmission admission = {0};
    MMVmmAdmissionServices services = {NULL, "", MM_VMM_WRITABLE_CATALOG, NULL, admit_writable_packages};
    MMVmmResult result;
    admission.host = host;
    admission.missing_working = missing_working;
    services.context = &admission;
    if (host->catalog)
        services.workspace_parent = writable_workspace_parent;
    result = mm_vmm_admit_movie(source, required, NULL, &services, &admission.movie.bundle);
    free(admission.workspace_parent);
    if (result == MM_VMM_OK)
    {
        MMVxpWritableMovie previous = *out;
        *out = admission.movie;
        mm_vxp_writable_movie_close(&previous);
    }
    else
        mm_vxp_writable_movie_close(&admission.movie);
    return result;
}

MMVmmResult mm_vxp_installed_admit_movie(const char *source, int required, const MMVxpWritableMovieServices *host,
                                        MMVxpWritableMovie *out)
{
    return admit_installed_movie(source, required, host, out, NULL);
}

MMMoviePackageResult mm_vxp_writable_movie_activate(MMVxpWritableMovie *movie, MMMoviePackageState *state,
                                                    void *mount_context, MMMovieContainer *out, int *mount_error)
{
    MMMoviePackageResult result;
    if (!movie->bundle.archive.path)
        return MM_MOVIE_PACKAGE_NO_DOCUMENT;
    result = mm_movie_package_open(state, &movie->bundle.archive, 1, &movie->selection, &movie->libraries,
                                   mount_context, out, mount_error);
    if (result == MM_MOVIE_PACKAGE_CHANGED || result == MM_MOVIE_PACKAGE_UNCHANGED)
        mm_vmm_admission_close(&movie->bundle);
    return result;
}

typedef struct InstalledSelection
{
    MMVxpInstalledCatalog *catalog;
    const MMVxpSelectionServices *services;
    MMVxpCatalogResult *result;
} InstalledSelection;

static int resolve_catalog_entry(void *context, const char *id, MMMoviePackageEntry *entry)
{
    const InstalledSelection *selection = context;
    const MMVmmPackageCatalog *entries = mm_vxp_installed_catalog_entries(selection->catalog);
    MMVxpInstalledMembers *members;
    if (mm_vmm_package_catalog_find(entries, id) == MM_VMM_NO_CATALOG_ENTRY)
        return 0;
    members = resolve_selection_member(selection->catalog, id, selection->services, selection->result);
    if (!members)
        return -1;
    mm_vxp_installed_movie_entry(members, entry);
    return 1;
}

static MMMoviePackageCatalog selection_catalog(InstalledSelection *selection, MMVxpInstalledCatalog *catalog,
    const MMVxpSelectionServices *services, MMVxpCatalogResult *result)
{
    MMMoviePackageCatalog provider = {NULL, NULL, resolve_catalog_entry, mm_vxp_installed_members_close};
    memset(result, 0, sizeof(*result));
    selection->catalog = catalog;
    selection->services = services;
    selection->result = result;
    provider.context = selection;
    provider.entries = mm_vxp_installed_catalog_entries(catalog);
    return provider;
}

MMMoviePackageResult mm_vxp_installed_select_defaults(MMVxpInstalledCatalog *catalog,
    const MMVxpSelectionServices *services, MMMoviePackageSelection **selected, MMVxpCatalogResult *result)
{
    InstalledSelection selection;
    const MMMoviePackageCatalog provider = selection_catalog(&selection, catalog, services, result);
    return mm_movie_package_select_defaults(&provider, selected);
}

static MMMoviePackageResult open_loose_movie(MMMoviePackageState *state, MMMoviePackageSelection **selection,
    void *mount_context, MMMovieContainer *out, MMVxpReadStock *read_stock, void *stock_context, int *mount_error)
{
    MMMovieWorkingArchive archive = {0};
    MMVmmStockLibraries stock = 0;
    MMVmmDependencyList *libraries;
    MMMoviePackageResult status;
    if (read_stock && !read_stock(stock_context, &stock))
        return MM_MOVIE_PACKAGE_RESOLVE_FAILED;
    libraries = create_stock_libraries(stock);
    if (!libraries)
        return MM_MOVIE_PACKAGE_MEMORY;
    status = mm_movie_package_open(state, &archive, 0, selection, &libraries, mount_context, out, mount_error);
    mm_vmm_dependency_list_close(libraries);
    return status;
}

MMMoviePackageResult mm_vxp_installed_activate_defaults(MMVxpInstalledCatalog *catalog,
    const MMVxpSelectionServices *services, MMMoviePackageState *state, void *mount_context, MMMovieContainer *out,
    MMVxpReadStock *read_stock, void *stock_context, MMVxpCatalogResult *result, int *mount_error)
{
    MMMoviePackageSelection *selected;
    MMMoviePackageResult status = mm_vxp_installed_select_defaults(catalog, services, &selected, result);
    if (status != MM_MOVIE_PACKAGE_CHANGED)
        return status;
    if (out)
        status = open_loose_movie(state, &selected, mount_context, out, read_stock, stock_context, mount_error);
    else
        status = mm_movie_package_defaults(state, selected, mount_context, mount_error);
    if (status != MM_MOVIE_PACKAGE_CHANGED && status != MM_MOVIE_PACKAGE_UNCHANGED)
        mm_movie_package_selection_close(selected);
    return status;
}

int mm_vxp_installed_open_movie(const MMFilenameValue *original, int required, const MMFilenameValue *working,
    const MMVxpMovieOpenServices *services, MMMoviePackageState *state, int *bundled, MMMovieContainer *out,
    MMVxpMovieOpenResult *result)
{
    const MMVxpWritableMovieServices *host = services->writable;
    MMVxpWritableMovie movie = {0};
    MMNativeFilename storage = {0};
    const MMFilenameValue staged = mm_native_filename_view(&storage);
    char source[MM_STRING_UTF8_MAX + 1] = "";
    memset(result, 0, sizeof(*result));
    result->mount = MM_VFS_OK;
    if (original && !mm_native_filename_utf8(original, source, sizeof(source)))
    {
        result->name_error = MM_VXP_MOVIE_OPEN_SOURCE_NAME;
        return 0;
    }
    result->admission = admit_installed_movie(source, original && required, host, &movie,
                                              working ? NULL : &result->name_error);
    if (result->admission == MM_VMM_NOT_BUNDLE)
        result->activation = mm_vxp_installed_activate_defaults(host->catalog, &host->selection, state,
            services->mount_context, out, host->read_stock, host->context, &result->defaults, &result->mount);
    else if (result->admission == MM_VMM_OK)
    {
        if (!working->state || !working->path.buffer || working->path.unit != staged.path.unit ||
            !mm_native_filename_build_utf8(&staged, movie.bundle.archive.path, MM_FILENAME_NIL))
        {
            result->name_error = MM_VXP_MOVIE_OPEN_WORKING_NAME;
            mm_vxp_writable_movie_close(&movie);
            return 0;
        }
        result->activation = mm_vxp_writable_movie_activate(&movie, state, services->mount_context, out, &result->mount);
        mm_vxp_writable_movie_close(&movie);
    }
    else
        return 0;
    if (result->activation != MM_MOVIE_PACKAGE_CHANGED && result->activation != MM_MOVIE_PACKAGE_UNCHANGED)
        return 0;
    *bundled = result->admission == MM_VMM_OK;
    if (*bundled)
        mm_filename_owned_copy(working, &staged, 1, NULL);
    return 1;
}

int mm_vxp_installed_source_filename(const MMVxpInstalledCatalog *catalog, const MMMoviePackageState *state,
                                     const MMFilenameValue *filename)
{
    return catalog && mm_movie_package_active_count(state) &&
           mm_native_filename_build_utf8(filename, mm_vxp_installed_catalog_root(catalog), MM_FILENAME_DIRECTORY);
}

static size_t source_ascii(const void *name, size_t length, unsigned unit, char *ascii)
{
    size_t i;
    if (!name || length > MM_STRING_MAX || (unit != 1 && unit != 2))
        return 0;
    /* The recognized names are ASCII. Preserve the full value of wide units
     * so a non-ASCII name cannot become an alias through truncation. */
    for (i = 0; i < length; ++i)
    {
        unsigned short ch = unit == 1 ? ((const unsigned char *)name)[i] : ((const unsigned short *)name)[i];
        if (ch > 127)
            return 0;
        ascii[i] = (char)ch;
    }
    return length;
}

MMStockAccess mm_vxp_movie_source_directory(const MMVxpTagSourceNames *names, const MMStockAccessState *packs,
    const MMVxpInstalledCatalog *catalog, const MMMoviePackageState *state, const MMFilenameValue *filename)
{
    static const char portable_short[] = "v3dmm", portable_title[] = "Virtual3dmm";
    char title[MM_STRING_MAX], short_name[MM_STRING_MAX];
    size_t title_length = source_ascii(names->title, names->title_length, names->unit, title);
    size_t short_length = source_ascii(names->short_name, names->short_length, names->unit, short_name);
    const char *path = NULL;
    MMStockAccess access;
    if ((short_length == sizeof(portable_short) - 1 && !memcmp(short_name, portable_short, short_length)) ||
        (title_length == sizeof(portable_title) - 1 && !memcmp(title, portable_title, title_length)))
        return mm_vxp_installed_source_filename(catalog, state, filename)
            ? MM_STOCK_ACCESS_AVAILABLE : MM_STOCK_ACCESS_MISSING;
    access = mm_stock_resolve_access(short_name, short_length, title, title_length, packs, &path);
    if (access == MM_STOCK_ACCESS_AVAILABLE && !mm_native_filename_build_utf8(filename, path, MM_FILENAME_DIRECTORY))
        return MM_STOCK_ACCESS_MISSING;
    return access;
}

int mm_vxp_movie_archive_filename(const MMVfs *vfs, MMI32 source, const char *extension, MMI32 index,
    MMMovieContentProductAt *product_at, void *context, const MMFilenameValue *filename)
{
    const char *location = NULL;
    const int found = mm_movie_content_find_archive(vfs, source, extension, index, product_at, context, &location);
    if (found <= 0 || !location)
        return found;
    return mm_native_filename_build_utf8(filename, location, MM_FILENAME_NIL);
}

MMMoviePackageResult mm_vxp_installed_apply_packages(MMVxpInstalledCatalog *catalog,
    const MMVxpSelectionServices *services, MMMovieSaveState *save, const char *const *ids, size_t count,
    void *mount_context, int *mount_error, MMVxpCatalogResult *result)
{
    InstalledSelection selection;
    const MMMoviePackageCatalog provider = selection_catalog(&selection, catalog, services, result);
    return mm_movie_package_apply(save, &provider, ids, count, mount_context, mount_error);
}

typedef struct DefaultMount
{
    MMVxpMountFileAccess files;
    MMVxpDefaultMountResult *result;
} DefaultMount;

int mm_vxp_installed_movie_mounts(void *context, const MMMoviePackageEntry *entry, MMVfsVisit *visit, void *reader)
{
    const MMVxpInstalledMembers *members = entry->installation;
    (void)context;
    return mm_vxp_read_mounts(members->files, members->directory, visit, reader);
}

static int default_file_size(void *context, const char *location, MMVfsPosition *size)
{
    DefaultMount *mount = context;
    return mm_vxp_measure_mount_file(&mount->files, location, size);
}

static int retain_default(void *context, const MMMoviePackageEntry *entry, MMVmmDependencyList *dependencies)
{
    DefaultMount *mount = context;
    mount->result->archive = mm_vmm_retain_archive_file(dependencies, entry->name,
                                                       mm_vxp_installed_movie_archive(NULL, entry));
    return mount->result->archive == MM_VMM_OK;
}

MMVmmDependencyResult mm_vxp_installed_mount_defaults(MMVxpInstalledCatalog *catalog, MMVfs *vfs,
    MMVmmDependencyList *dependencies, const MMVxpInstallServices *services, MMVxpMountFileError *file_error,
    void *context, MMVxpDefaultMountResult *result)
{
    const MMMoviePackageFiles files = {mm_vxp_installed_movie_mounts, default_file_size, 0};
    MMVxpSelectionServices selection = {0};
    DefaultMount mount = {0};
    MMMoviePackageSelection *selected;
    MMMoviePackageResult prepared;
    MMVmmDependencyResult status;
    memset(result, 0, sizeof(*result));
    result->mount = MM_VFS_OK;
    selection.install = services;
    mount.files.failed = file_error;
    mount.files.context = context;
    mount.result = result;
    prepared = mm_vxp_installed_select_defaults(catalog, &selection, &selected, &result->package);
    if (prepared != MM_MOVIE_PACKAGE_CHANGED)
        return prepared == MM_MOVIE_PACKAGE_MEMORY ? MM_VMM_DEPENDENCIES_MEMORY : MM_VMM_DEPENDENCY_IO;
    status = mm_movie_package_mount_defaults(vfs, selected, dependencies, &files, retain_default, &mount, &result->mount);
    mm_movie_package_selection_close(selected);
    return status;
}

int mm_vxp_load_default_source(void *context, MMVmmDependencyList *dependencies)
{
    MMVxpDefaultSource *source = context;
    MMVxpInstalledCatalog *catalog;
    source->catalog_status = mm_vxp_catalog_lookup(source->lookup, &catalog);
    if (source->catalog_status != MM_VXP_CATALOG_PATH_READY && source->catalog_status != MM_VXP_CATALOG_PATH_ABSENT)
        return 0;
    source->mount_status = mm_vxp_installed_mount_defaults(catalog, source->files, dependencies, source->install,
        source->file_error, source->install->context, &source->mount);
    return source->mount_status == MM_VMM_DEPENDENCIES_OK;
}

static void clear_stage_files(FileRecords *records, int extracted, int manifest_written)
{
    size_t i;
    if (extracted)
        for (i = 1; i < mm_vxp_files_count(records->files); ++i)
        {
            strcpy(records->leaf, mm_vxp_files_at(records->files, i)->filename);
            mm_native_path_delete_utf8(records->path);
        }
    if (manifest_written)
    {
        strcpy(records->leaf, manifest_leaf);
        mm_native_path_delete_utf8(records->path);
    }
}

MMVxpInstallStatus mm_vxp_install(MMVxpDatabase *db, const char *root, const MMVmmPackageCatalog *installed,
                                  const MMVmmRetainedDependency *input, const MMVxpInstallServices *services,
                                  MMVxpInstallResult *result)
{
    MMNativeStage *stage;
    MMVmmSource *staged = NULL;
    MMVmmPackage *package = NULL;
    MMVxpPackage metadata = {0};
    const MMVxpPackage *loaded;
    const MMVmmCatalogEntry *existing;
    FileRecords files = {0};
    MMVxpInstallStatus status;
    MMVxpInstallation entry;
    MMVxpFiles *verified, *recovered = NULL;
    char *destination = NULL;
    MMWide length;
    int stage_status, archive_written = 0, extracted = 0, manifest_written = 0, published = 0, present, created, changed;

    memset(result, 0, sizeof(*result));
    if (!input || !input->archive)
    {
        result->source = MM_VMM_INVALID_RANGE;
        return MM_VXP_INSTALL_SOURCE;
    }
    result->source = open_package(input, &package, services->package_errors);
    if (result->source != MM_VMM_OK)
        return MM_VXP_INSTALL_SOURCE;
    mm_vmm_package_close(package);
    package = NULL;

    stage = mm_native_stage_open(root, ".pending-", archive_leaf, &stage_status);
    if (!stage)
        return stage_status == MM_NATIVE_STAGE_MEMORY ? MM_VXP_INSTALL_MEMORY : MM_VXP_INSTALL_STAGE;
    result->source = copy_archive(input, mm_native_stage_path(stage));
    status = MM_VXP_INSTALL_SOURCE;
    if (result->source != MM_VMM_OK)
        goto done;
    archive_written = 1;
    result->source = open_archive(mm_native_stage_path(stage), &staged, &package, services->package_errors);
    if (result->source != MM_VMM_OK)
        goto done;
    loaded = mm_vmm_package_metadata(package);
    length = mm_vmm_source_length(staged);
    status = MM_VXP_INSTALL_HASH;
    if (!digest_file(mm_native_stage_path(stage), result->hash))
        goto done;
    existing = mm_vmm_package_catalog_match(installed, loaded->name, NULL);
    if (existing)
    {
        if (!strcmp(existing->id, result->hash))
            status = MM_VXP_INSTALL_EXISTING;
        else
        {
            services->name_conflict(services->context, loaded->name);
            status = MM_VXP_INSTALL_HOST;
        }
        goto done;
    }
    status = installed_directory(root, result->hash, &destination, &present);
    if (status != MM_VXP_INSTALL_OK)
        goto done;

    if (!present)
    {
        files.result = result;
        files.files = archive_records(result->hash, length);
        files.path = path_buffer(mm_native_stage_directory(stage), MM_VXP_CONTENT_FILENAME_CAPACITY, &files.leaf);
        if (!files.files || !files.path)
            goto done;
        result->extract = mm_vmm_package_materialize(package, mm_native_stage_directory(stage), record_member, &files);
        status = files.failure ? files.failure : MM_VXP_INSTALL_EXTRACT;
        if (result->extract != MM_VXP_OK)
            goto done;
        extracted = 1;
        strcpy(files.leaf, manifest_leaf);
        status = write_manifest(files.path, files.files);
        if (status != MM_VXP_INSTALL_OK)
            goto done;
        manifest_written = 1;
    }
    mm_vmm_package_take_metadata(package, &metadata);
    mm_vmm_package_close(package);
    package = NULL;
    mm_vmm_source_close(staged);
    staged = NULL;

    if (!present)
    {
        published = mm_native_directory_publish_utf8(mm_native_stage_directory(stage), destination);
        if (!published)
        {
            const MMNativeInputStatus location = mm_native_directory_status_utf8(destination);
            status = location == MM_NATIVE_INPUT_ERROR ? MM_VXP_INSTALL_LOCATION : MM_VXP_INSTALL_PUBLISH;
            if (location != MM_NATIVE_INPUT_FOUND)
                goto done;
            present = 1;
        }
    }
    verified = files.files;
    if (present)
    {
        mm_vxp_dispose(&metadata);
        status = inspect_installed(destination, result->hash, services, result, &metadata, &recovered);
        if (status != MM_VXP_INSTALL_OK)
            goto done;
        verified = recovered;
    }
    else
        mm_vxp_files_sort(verified);
    status = verify_directory(destination, verified, 1, &changed, result);
    if (status != MM_VXP_INSTALL_OK)
        goto done;
    entry = catalogue_row(&metadata, result->hash, 1, "");
    status = MM_VXP_INSTALL_DATABASE;
    if (mm_vxp_db_install(db, &entry, verified, &created))
        status = created ? MM_VXP_INSTALL_OK : MM_VXP_INSTALL_EXISTING;

done:
    mm_vmm_package_close(package);
    mm_vmm_source_close(staged);
    mm_vxp_dispose(&metadata);
    if (!published)
    {
        clear_stage_files(&files, extracted, manifest_written);
        if (archive_written)
            mm_native_path_delete_utf8(mm_native_stage_path(stage));
    }
    mm_native_stage_close(stage);
    mm_vxp_files_close(recovered);
    mm_vxp_files_close(files.files);
    free(files.path);
    free(destination);
    return status;
}
