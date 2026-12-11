/* Licensed under the MIT License. */
#include "media_prepare.h"
#include "stock_iso_fixture.h"
#include "media_pack.h"
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "media_installer.h"
#include "mm/file_identity.h"
#include "mm/native_files.h"
#include "mm/native_input.h"
#include "mm/native_path.h"
#include "mm/native_stage.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#endif

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "%d: %s\n", __LINE__, #test); exit(1); } } while (0)

typedef struct Fixture
{
    int found[MARCUS_MEDIA_SOURCE_COUNT];
    char trace[512];
    const char *failure, *cache_key, *encoded_base;
    char error_path[96];
    MarcusMediaFileError error_operation;
    int native_error;
} Fixture;

static const char *const names[] = {"base.iso", "dora.iso", "nick.zip", "nick.iso", "fixups.zip", "frankie.zip"};
#ifdef _WIN32
#define MEDIA_SEPARATOR "\\"
#else
#define MEDIA_SEPARATOR "/"
#endif
#define MEDIA_ROOT "cache" MEDIA_SEPARATOR "Microsoft Kids"
#define MEDIA_PRODUCT MEDIA_ROOT MEDIA_SEPARATOR "3D Movie Maker"
static const char media_root[] = MEDIA_ROOT;
static const char media_content[] = MEDIA_PRODUCT;
static const char media_resources[] = MEDIA_PRODUCT MEDIA_SEPARATOR "3dmovie.chk";

static int record(Fixture *test, const char *action, const char *detail)
{
    char event[64];
    sprintf(event, "%s %s", action, detail);
    CHECK(strlen(test->trace) + strlen(event) + 1 < sizeof(test->trace));
    strcat(test->trace, event);
    strcat(test->trace, ";");
    return !test->failure || strcmp(event, test->failure) != 0;
}

static MMFilePathResult resolve(void *context, MarcusMediaSource source, MarcusMediaLocation location, const char *path,
                                char **resolved, int *error)
{
    static const char *const actions[] = {"explicit", "beside", "workspace"};
    static const char *const defaults[][2] = {{"3DMOVIE100.iso", "dist/3DMOVIE100.iso"},
        {"DORAEMON100.iso", "dist/DORAEMON100.iso"}, {"n3dmmexpb1a-1.zip", "expansions/n3dmmexpb1a-1.zip"},
        {NULL, NULL}, {NULL, NULL}, {"3dmmexp1v018.zip", "expansions/3dmmexp1v018.zip"}};
    Fixture *test = context;
    const char *canonical = source == MARCUS_MEDIA_BASE && test->encoded_base ? test->encoded_base : names[source];
    const size_t bytes = strlen(canonical) + 1;
    if (location == MARCUS_MEDIA_EXPLICIT)
        CHECK(!strcmp(path, names[source]) || (source == MARCUS_MEDIA_BASE && !*path));
    else
    {
        const char *prefix = location == MARCUS_MEDIA_WORKSPACE ? "workspace" MEDIA_SEPARATOR : "beside" MEDIA_SEPARATOR;
        const size_t length = strlen(prefix);
        CHECK(!strncmp(path, prefix, length) && !strcmp(path + length, defaults[source][location == MARCUS_MEDIA_WORKSPACE]));
    }
    if (!record(test, actions[location], names[source]))
    {
        *error = EACCES;
        return location == MARCUS_MEDIA_EXPLICIT ? MM_FILE_PATH_CANONICAL_ERROR : MM_FILE_PATH_STATUS_ERROR;
    }
    if (test->found[source] != (int)location)
        return MM_FILE_PATH_MISSING;
    *resolved = malloc(bytes);
    CHECK(*resolved);
    memcpy(*resolved, canonical, bytes);
    return MM_FILE_PATH_FOUND;
}

static MMFileMetadataResult metadata(void *context, MarcusMediaSource source, const char *path, MMFileClock clock,
                                     MMFileMetadata *out, int *error)
{
    CHECK(clock == MM_FILE_CLOCK_UNIX_NANOSECONDS && !strcmp(path, names[source]));
    if (!record((Fixture *)context, "metadata", names[source]))
    {
        *error = EACCES;
        return MM_FILE_METADATA_TIME_ERROR;
    }
    memcpy(out->size, "42", sizeof("42"));
    memcpy(out->modified, "-7", sizeof("-7"));
    return MM_FILE_METADATA_READY;
}

static void file_error(void *context, MarcusMediaFileError operation, const char *path, int error)
{
    Fixture *test = context;
    const size_t length = strlen(path) + 1;
    CHECK(length <= sizeof(test->error_path));
    memcpy(test->error_path, path, length);
    test->error_operation = operation;
    test->native_error = error;
}

static const char *preference_directory(void *context)
{
    return record(context, "prepare", "base") ? "preferences" MEDIA_SEPARATOR : NULL;
}

static MMNativeIsoCachePrepareResult prepare_base(void *context, const MMNativeIsoCacheRequest *request,
                                                  MMNativeIsoCachePrepared *prepared,
                                                  MMNativeIsoCachePrepareFailure *failure)
{
    static const char prefix[] = "preferences" MEDIA_SEPARATOR "media-cache-v1" MEDIA_SEPARATOR;
    const Fixture *test = context;
    const size_t source_bytes = strlen(request->image) + 1;
    CHECK(test->cache_key && !strncmp(request->parent, prefix, sizeof(prefix) - 1) &&
          !strcmp(request->parent + sizeof(prefix) - 1, test->cache_key));
    CHECK(request->lowercase_product && !request->supplement_count &&
          request->file_clock == MM_FILE_CLOCK_UNIX_NANOSECONDS_64 &&
          !strcmp(request->image, test->encoded_base ? test->encoded_base : names[MARCUS_MEDIA_BASE]));
    memset(failure, 0, sizeof(*failure));
    if (test->failure && !strcmp(test->failure, "scan base"))
        return MM_NATIVE_ISO_CACHE_PREPARE_DECODE;
    prepared->product = malloc(sizeof(media_root));
    prepared->source = malloc(source_bytes);
    CHECK(prepared->product && prepared->source);
    memcpy(prepared->product, media_root, sizeof(media_root));
    memcpy(prepared->source, request->image, source_bytes);
    prepared->reused = 0;
    return MM_NATIVE_ISO_CACHE_PREPARED;
}

static void base_error(void *context, const MMNativeIsoCacheRequest *request, MMNativeIsoCachePrepareResult result,
                       const MMNativeIsoCachePrepareFailure *failure)
{
    Fixture *test = context;
    CHECK(result == MM_NATIVE_ISO_CACHE_PREPARE_DECODE && !failure->source && !failure->output.path);
    CHECK(!strcmp(request->image, test->encoded_base ? test->encoded_base : names[MARCUS_MEDIA_BASE]));
    record(test, "scan", "base");
}

static MarcusMediaPackResult prepare_pack(const MMStockExpansionDefinition *pack, const char *root,
                                          const char *target, const MarcusMediaPackInput *input,
                                          const MarcusMediaPackFiles *files, int *publish_error)
{
    Fixture *test = files->context;
    const char *prefix = MEDIA_ROOT MEDIA_SEPARATOR;
    const size_t length = strlen(prefix);
    (void)publish_error;
    CHECK(!strcmp(root, media_root) && pack == mm_stock_expansion_definition(input->id));
    CHECK(!strncmp(target, prefix, length) && !strcmp(target + length, pack->source_title));
    if (input->member)
    {
        CHECK(!input->base && !input->fixups);
        if (input->id == MM_STOCK_NICK)
            CHECK(!strcmp(input->source, names[MARCUS_MEDIA_COMMUNITY]) && !strcmp(input->member, "N3DMMEXPb1a.exe"));
        else
            CHECK(input->id == MM_STOCK_FRANKIE && !strcmp(input->source, names[MARCUS_MEDIA_FRANKIE]) &&
                  !strcmp(input->member, "3DMMEXP1v18.exe"));
    }
    else if (input->id == MM_STOCK_NICK)
    {
        CHECK(!strcmp(input->source, names[MARCUS_MEDIA_NICK_ISO]) &&
              !strcmp(input->base, test->encoded_base ? test->encoded_base : names[MARCUS_MEDIA_BASE]) &&
              !strcmp(input->fixups, names[MARCUS_MEDIA_NICK_FIXUPS]));
    }
    else
        CHECK(input->id == MM_STOCK_DORAEMON && !strcmp(input->source, names[MARCUS_MEDIA_DORAEMON]) &&
              !input->base && !input->fixups);
    return record(test, "install", input->source) ? MARCUS_MEDIA_PACK_OK : MARCUS_MEDIA_PACK_HOST_ERROR;
}

static void pack_error(void *context, const MMStockExpansionDefinition *pack, MarcusMediaPackResult result, int error)
{
    (void)context;
    CHECK(pack == mm_stock_expansion_definition(MM_STOCK_NICK) && result == MARCUS_MEDIA_PACK_HOST_ERROR && !error);
}

static int mark_media(void *context, const char *marker)
{
    CHECK(!strcmp(marker, MEDIA_PRODUCT MEDIA_SEPARATOR ".marcus-media"));
    return record((Fixture *)context, "publish", "media");
}

static void expect_output(Fixture *test, const MarcusMediaOptions *options, const MarcusMediaOutput *output,
                          MarcusMediaResult result, const char *trace)
{
    MarcusMediaPackFiles packs = {0};
    MarcusMediaServices host = {NULL, "beside" MEDIA_SEPARATOR, "workspace", MM_FILE_CLOCK_UNIX_NANOSECONDS,
                                MM_FILE_CLOCK_UNIX_NANOSECONDS_64, resolve, metadata, file_error, preference_directory,
                                prepare_base, base_error, NULL, prepare_pack, pack_error, mark_media};
    host.context = test;
    host.pack_files = &packs;
    packs.context = test;
    test->native_error = 0;
    CHECK(marcus_prepare_media_inputs(options, output, &host) == result);
    if (strcmp(test->trace, trace))
        fprintf(stderr, "Expected %s\nGot %s\n", trace, test->trace);
    CHECK(!strcmp(test->trace, trace));
    test->trace[0] = '\0';
}

static void expect(Fixture *test, const MarcusMediaOptions *options, MarcusMediaResult result, const char *trace)
{
    char resources[sizeof(media_resources)], content[sizeof(media_content)], description[128];
    MarcusMediaOutput output = {NULL, NULL, NULL, sizeof(resources), sizeof(content), sizeof(description)};
    output.resources = resources;
    output.content = content;
    output.description = description;
    expect_output(test, options, &output, result, trace);
    if (result == MARCUS_MEDIA_READY)
        CHECK(!strcmp(content, media_content) && !strcmp(resources, media_resources));
}

static void test_media_output(void)
{
    static const char selected_trace[] = "explicit base.iso;explicit dora.iso;beside nick.zip;workspace nick.zip;"
        "beside frankie.zip;workspace frankie.zip;metadata dora.iso;prepare base;install dora.iso;publish media;";
    static const char encoded[] = "base \xc3\xa9.iso";
    static const char summary[] = "base \xc3\xa9.iso\ndora.iso";
    char resources[sizeof(media_resources)] = "old resources", content[sizeof(media_content)] = "old content";
    char description[sizeof(summary)] = "old description";
    MarcusMediaOutput output = {NULL, NULL, NULL, sizeof(resources), sizeof(content), sizeof(description)};
    Fixture test = {0};
    MarcusMediaOptions options = {0};
    size_t i;
    for (i = 0; i < MARCUS_MEDIA_SOURCE_COUNT; ++i)
        test.found[i] = -1;
    output.resources = resources;
    output.content = content;
    output.description = description;
    expect_output(&test, &options, &output, MARCUS_MEDIA_SKIPPED, "beside base.iso;workspace base.iso;");
    CHECK(!strcmp(resources, "old resources") && !strcmp(content, "old content") &&
          !strcmp(description, "old description"));

    options.iso = names[MARCUS_MEDIA_BASE];
    options.doraemon_iso = names[MARCUS_MEDIA_DORAEMON];
    test.found[MARCUS_MEDIA_BASE] = test.found[MARCUS_MEDIA_DORAEMON] = MARCUS_MEDIA_EXPLICIT;
    test.cache_key = "5d3c21def2e290d907c9c242";
    test.encoded_base = encoded;
    test.failure = "metadata dora.iso";
    expect_output(&test, &options, &output, MARCUS_MEDIA_HOST_ERROR,
                  "explicit base.iso;explicit dora.iso;beside nick.zip;workspace nick.zip;"
                  "beside frankie.zip;workspace frankie.zip;metadata dora.iso;");
    CHECK(test.native_error == EACCES && test.error_operation == MARCUS_MEDIA_FILE_TIME &&
          !strcmp(test.error_path, names[MARCUS_MEDIA_DORAEMON]));
    CHECK(!strcmp(resources, "old resources") && !strcmp(content, "old content") &&
          !strcmp(description, "old description"));
    test.failure = "scan base";
    expect_output(&test, &options, &output, MARCUS_MEDIA_HOST_ERROR,
                  "explicit base.iso;explicit dora.iso;beside nick.zip;workspace nick.zip;"
                  "beside frankie.zip;workspace frankie.zip;metadata dora.iso;prepare base;scan base;");
    CHECK(!strcmp(resources, "old resources") && !strcmp(content, "old content") &&
          !strcmp(description, "old description"));
    test.failure = "publish media";
    expect_output(&test, &options, &output, MARCUS_MEDIA_HOST_ERROR, selected_trace);
    CHECK(!strcmp(resources, "old resources") && !strcmp(content, "old content") &&
          !strcmp(description, "old description"));

    test.failure = NULL;
    --output.resources_size;
    expect_output(&test, &options, &output, MARCUS_MEDIA_PATH_LIMIT, selected_trace);
    CHECK(!strcmp(resources, "old resources") && !strcmp(content, "old content") &&
          !strcmp(description, "old description"));

    ++output.resources_size;
    --output.content_size;
    expect_output(&test, &options, &output, MARCUS_MEDIA_PATH_LIMIT, selected_trace);
    CHECK(!strcmp(resources, media_resources) && !strcmp(content, "old content") &&
          !strcmp(description, "old description"));

    ++output.content_size;
    --output.description_size;
    expect_output(&test, &options, &output, MARCUS_MEDIA_PATH_LIMIT, selected_trace);
    CHECK(!strcmp(resources, media_resources) && !strcmp(content, media_content) &&
          !strcmp(description, "old description"));
    ++output.description_size;
    expect_output(&test, &options, &output, MARCUS_MEDIA_READY, selected_trace);
    CHECK(!strcmp(description, summary));

    output.resources = NULL;
    output.resources_size = 0;
    expect_output(&test, &options, &output, MARCUS_MEDIA_READY, selected_trace);
    CHECK(!strcmp(content, media_content) && !strcmp(description, summary));
}

typedef enum PackContents
{
    PACK_ABSENT, PACK_COMPLETE, PACK_MISSING_ARCHIVE, PACK_DUPLICATE_ARCHIVE, PACK_SCAN_ERROR
} PackContents;

typedef struct PackFixture
{
    PackContents target, stage, after_publish;
    unsigned rename_at, publish_calls, existence_calls, waits;
    MarcusMediaPackResult reservation;
    int populate_error, has_target;
    char trace[96];
    size_t steps;
} PackFixture;

static void pack_step(PackFixture *test, char step)
{
    CHECK(test->steps + 1 < sizeof(test->trace));
    test->trace[test->steps++] = step;
    test->trace[test->steps] = '\0';
}

static int scan_pack(void *context, MarcusMediaPackDirectory directory, MarcusMediaPackVisit visit, void *receiver)
{
    PackFixture *test = context;
    PackContents state = directory == MARCUS_MEDIA_PACK_STAGE ? test->stage : test->target;
    pack_step(test, directory == MARCUS_MEDIA_PACK_STAGE ? 'S' : 'T');
    if (state == PACK_ABSENT || state == PACK_SCAN_ERROR)
        return state == PACK_ABSENT ? 0 : -1;
    visit(receiver, "first.3cn");
    visit(receiver, "metadata.txt");
    if (state != PACK_MISSING_ARCHIVE)
        visit(receiver, "second.3th");
    if (state == PACK_DUPLICATE_ARCHIVE)
        visit(receiver, "FIRST.3CN");
    return 1;
}

static int equal_archive(const char *left, const char *right)
{
    /* The fixture uses folded spellings and a duplicate in canonical case. */
    return !strcmp(left, right) || (!strcmp(left, "first.3cn") && !strcmp(right, "FIRST.3CN")) ||
           (!strcmp(left, "second.3th") && !strcmp(right, "SECOND.3TH"));
}

static MarcusMediaPackResult reserve_pack(void *context)
{
    PackFixture *test = context;
    pack_step(test, 'R');
    return test->reservation;
}

static int populate_pack(void *context)
{
    PackFixture *test = context;
    pack_step(test, 'I');
    return !test->populate_error;
}

static int publish_pack(void *context)
{
    PackFixture *test = context;
    pack_step(test, 'P');
    test->target = test->after_publish;
    return ++test->publish_calls == test->rename_at;
}

static int target_exists(void *context)
{
    PackFixture *test = context;
    pack_step(test, 'E');
    ++test->existence_calls;
    return test->has_target;
}

static void wait_for_pack(void *context, unsigned milliseconds)
{
    PackFixture *test = context;
    CHECK(milliseconds == 50);
    pack_step(test, 'W');
    ++test->waits;
}

static void cleanup_pack(void *context)
{
    pack_step(context, 'C');
}

static void expect_pack(PackFixture *test, MarcusMediaPackResult expected, const char *trace)
{
    static const char *const archives[] = {"FIRST.3CN", "SECOND.3TH"};
    const MMStockExpansionDefinition pack = {"fixture", "Fixture", "Fixture", "fixture", 0, archives, 2};
    MarcusMediaPackServices host = {NULL, scan_pack, equal_archive, reserve_pack, populate_pack, publish_pack,
                                    target_exists, wait_for_pack, cleanup_pack};
    host.context = test;
    CHECK(marcus_prepare_media_pack(&pack, &host) == expected);
    if (trace)
    {
        if (strcmp(test->trace, trace))
            fprintf(stderr, "Expected %s\nGot %s\n", trace, test->trace);
        CHECK(!strcmp(test->trace, trace));
    }
}

static void test_media_pack(void)
{
    PackFixture test = {0};
    const PackFixture empty = {0};
    test.target = PACK_COMPLETE;
    expect_pack(&test, MARCUS_MEDIA_PACK_OK, "T");
    test = empty;
    test.target = PACK_DUPLICATE_ARCHIVE;
    test.stage = PACK_COMPLETE;
    test.rename_at = 1;
    expect_pack(&test, MARCUS_MEDIA_PACK_OK, "TRISPC");

    test = empty;
    test.reservation = MARCUS_MEDIA_PACK_NO_STAGE;
    expect_pack(&test, MARCUS_MEDIA_PACK_NO_STAGE, "TR");
    test = empty;
    test.populate_error = 1;
    expect_pack(&test, MARCUS_MEDIA_PACK_HOST_ERROR, "TRIC");
    test = empty;
    test.stage = PACK_DUPLICATE_ARCHIVE;
    expect_pack(&test, MARCUS_MEDIA_PACK_INCOMPLETE, "TRISC");
    test = empty;
    test.stage = PACK_MISSING_ARCHIVE;
    expect_pack(&test, MARCUS_MEDIA_PACK_INCOMPLETE, "TRISC");

    test = empty;
    test.stage = PACK_COMPLETE;
    test.after_publish = PACK_COMPLETE;
    expect_pack(&test, MARCUS_MEDIA_PACK_OK, "TRISPTC");
    test = empty;
    test.stage = PACK_COMPLETE;
    test.after_publish = PACK_SCAN_ERROR;
    expect_pack(&test, MARCUS_MEDIA_PACK_HOST_ERROR, "TRISPTC");
    test = empty;
    test.stage = PACK_COMPLETE;
    test.after_publish = PACK_MISSING_ARCHIVE;
    test.has_target = 1;
    expect_pack(&test, MARCUS_MEDIA_PACK_PUBLISH_ERROR, "TRISPTEC");
    test = empty;
    test.stage = PACK_COMPLETE;
    test.rename_at = 2;
    expect_pack(&test, MARCUS_MEDIA_PACK_OK, "TRISPTEWPC");
    test = empty;
    test.stage = PACK_COMPLETE;
    expect_pack(&test, MARCUS_MEDIA_PACK_PUBLISH_ERROR, NULL);
    CHECK(test.publish_calls == 20 && test.existence_calls == 19 && test.waits == 19);
    CHECK(test.trace[test.steps - 1] == 'C');
}

/* A stored Setup.ExE member containing the seven bytes "fixture". */
static const unsigned char installer_zip[] = {
    0x50, 0x4b, 0x03, 0x04, 0x14, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x21, 0x00, 0xee, 0x40,
    0xe5, 0x05, 0x07, 0x00, 0x00, 0x00, 0x07, 0x00, 0x00, 0x00, 0x09, 0x00, 0x00, 0x00, 0x53, 0x65,
    0x74, 0x75, 0x70, 0x2e, 0x45, 0x78, 0x45, 0x66, 0x69, 0x78, 0x74, 0x75, 0x72, 0x65, 0x50, 0x4b,
    0x01, 0x02, 0x14, 0x00, 0x14, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x21, 0x00, 0xee, 0x40,
    0xe5, 0x05, 0x07, 0x00, 0x00, 0x00, 0x07, 0x00, 0x00, 0x00, 0x09, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x01, 0x00, 0x00, 0x00, 0x00, 0x53, 0x65, 0x74, 0x75,
    0x70, 0x2e, 0x45, 0x78, 0x45, 0x50, 0x4b, 0x05, 0x06, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01,
    0x00, 0x37, 0x00, 0x00, 0x00, 0x2e, 0x00, 0x00, 0x00, 0x00, 0x00
};

typedef struct InstallerFixture
{
    MMZipSize length;
    unsigned char zip[sizeof(installer_zip)], output[7];
    size_t written;
    char trace[16];
    char failure, later_failure;
} InstallerFixture;

static int installer_step(InstallerFixture *test, char step)
{
    size_t end = strlen(test->trace);
    CHECK(end + 1 < sizeof(test->trace));
    test->trace[end] = step;
    test->trace[end + 1] = '\0';
    return test->failure != step && test->later_failure != step;
}

static int installer_read(void *context, void *bytes, size_t count)
{
    InstallerFixture *test = context;
    CHECK(count == sizeof(test->zip));
    memcpy(bytes, test->zip, count);
    return installer_step(test, 'R');
}

static int installer_open(void *context)
{
    return installer_step(context, 'O');
}

static int installer_append(void *context, const void *bytes, size_t count)
{
    InstallerFixture *test = context;
    CHECK(count <= sizeof(test->output) - test->written);
    memcpy(test->output + test->written, bytes, count);
    test->written += count;
    return installer_step(test, 'A');
}

static int installer_close(void *context)
{
    return installer_step(context, 'C');
}

static void expect_installer(InstallerFixture *test, const char *name, MarcusInstallerResult result, const char *trace)
{
    MarcusInstallerServices host = {NULL, installer_read, installer_open, installer_append, installer_close};
    host.context = test;
    test->trace[0] = '\0';
    test->written = 0;
    CHECK(marcus_extract_installer(name, test->length, &host) == result);
    CHECK(!strcmp(test->trace, trace));
}

static void test_media_installer(void)
{
    InstallerFixture test = {0};
    const char *name = "setup.exe";
    test.length.low = sizeof(installer_zip);
    memcpy(test.zip, installer_zip, sizeof(test.zip));
    expect_installer(&test, name, MARCUS_INSTALLER_OK, "ROAC");
    CHECK(test.written == 7 && !memcmp(test.output, "fixture", test.written));
    expect_installer(&test, "nested/setup.exe", MARCUS_INSTALLER_MEMBER, "R");

    test.length.low = 0;
    expect_installer(&test, name, MARCUS_INSTALLER_SIZE, "");
    test.length.low = MARCUS_INSTALLER_LIMIT + 1;
    expect_installer(&test, name, MARCUS_INSTALLER_SIZE, "");
    test.length.low = sizeof(installer_zip);
    test.length.high = 1;
    expect_installer(&test, name, MARCUS_INSTALLER_SIZE, "");
    test.length.high = 0;
    test.failure = 'R';
    expect_installer(&test, name, MARCUS_INSTALLER_READ, "R");
    test.failure = 'O';
    expect_installer(&test, name, MARCUS_INSTALLER_EXTRACT, "RO");
    test.failure = 'A';
    test.later_failure = 'C';
    expect_installer(&test, name, MARCUS_INSTALLER_EXTRACT, "ROAC");
    test.failure = 'C';
    test.later_failure = 0;
    expect_installer(&test, name, MARCUS_INSTALLER_FINISH, "ROAC");

    test.failure = 0;
    test.zip[39] ^= 1; /* Damage the payload without updating its CRC. */
    expect_installer(&test, name, MARCUS_INSTALLER_EXTRACT, "ROAC");
    test.zip[46] = 0; /* Break the central directory signature. */
    expect_installer(&test, name, MARCUS_INSTALLER_ZIP, "R");
}

static void write_installer_fixture(const char *path, const void *bytes, size_t count)
{
    MMNativeOpenOptions options;
    void *file;
    mm_native_open_options_init(&options);
    options.write = 1;
    options.creation = MM_NATIVE_CREATE_ALWAYS;
    file = mm_native_file_open_utf8(path, &options);
    CHECK(file && mm_native_file_write_exact(file, bytes, count));
    CHECK(mm_native_file_close_checked(file));
}

static void expect_installer_bytes(const char *path, const char *expected)
{
    MMNativeOpenOptions options;
    void *file;
    MMU32 size;
    char bytes[16];
    mm_native_open_options_init(&options);
    file = mm_native_file_open_utf8(path, &options);
    CHECK(file && mm_native_file_size(file, &size) && size == strlen(expected) && size <= sizeof(bytes));
    CHECK(mm_native_file_read(file, bytes, size) && !memcmp(bytes, expected, size));
    CHECK(mm_native_file_close_checked(file));
}

static const char *const native_pack_names[] = {"first.3cn", "second.3th"};
static const char native_pack_leaf[] = "Native \xe6\xbc\xa2 pack";

typedef struct NativePackFixture
{
    const char *parent, *target;
    char stage[2048];
    unsigned populated;
    int concurrent, error;
} NativePackFixture;

static void pack_path(char *path, size_t capacity, const char *directory, const char *leaf)
{
    CHECK(strlen(directory) + strlen(leaf) + 2 <= capacity);
    sprintf(path, "%s/%s", directory, leaf);
}

static void fill_native_pack(const char *directory, const char *bytes)
{
    char path[2048];
    size_t i;
    for (i = 0; i < sizeof(native_pack_names) / sizeof(*native_pack_names); ++i)
    {
        pack_path(path, sizeof(path), directory, native_pack_names[i]);
        write_installer_fixture(path, bytes, strlen(bytes));
    }
}

static void remove_native_pack(const char *directory)
{
    char path[2048];
    size_t i;
    for (i = 0; i < sizeof(native_pack_names) / sizeof(*native_pack_names); ++i)
    {
        pack_path(path, sizeof(path), directory, native_pack_names[i]);
        mm_native_path_delete_utf8(path);
    }
    mm_native_directory_remove_utf8(directory);
}

static MarcusInstallerResult install_native_pack(void *context, const MMStockExpansionDefinition *pack,
                                                 const char *source, const char *member, const char *stage,
                                                 const char *output, int *error)
{
    NativePackFixture *test = context;
    char extra[2048], junk[2048];
    const char *separator = strrchr(output, (char)mm_native_separator());
#ifndef _WIN32
    struct stat info;
#endif
    CHECK(!strcmp(pack->source_title, native_pack_leaf) && !strcmp(source, "source.zip") &&
          !strcmp(member, "Setup.ExE"));
    CHECK(separator && !strcmp(separator + 1, native_pack_leaf));
    CHECK(strlen(stage) == (size_t)(separator - output) && !strncmp(stage, output, strlen(stage)));
#ifndef _WIN32
    CHECK(stat(stage, &info) == 0 && (info.st_mode & 0777) == 0700);
    CHECK(stat(output, &info) == 0 && (info.st_mode & 0777) == 0750);
#endif
    CHECK(mm_native_directory_status_utf8(stage) == MM_NATIVE_INPUT_FOUND);
    CHECK(mm_native_directory_status_utf8(output) == MM_NATIVE_INPUT_FOUND);
    CHECK(strlen(stage) < sizeof(test->stage));
    strcpy(test->stage, stage);
    ++test->populated;
    pack_path(extra, sizeof(extra), stage, "extra");
    pack_path(junk, sizeof(junk), extra, "junk");
    CHECK(mm_native_directory_create_exclusive_utf8(extra) == MM_NATIVE_DIRECTORY_CREATED);
    write_installer_fixture(junk, "staged junk", 11);
    fill_native_pack(output, "candidate");
    if (test->concurrent)
    {
        CHECK(mm_native_directory_create_exclusive_utf8(test->target) == MM_NATIVE_DIRECTORY_CREATED);
        fill_native_pack(test->target, "winner");
    }
    *error = 0;
    return MARCUS_INSTALLER_OK;
}

static void native_pack_wait(unsigned milliseconds)
{
    (void)milliseconds;
    CHECK(0);
}

static void native_pack_error(void *context, MarcusMediaPackPathOperation operation, const char *path, int code)
{
    NativePackFixture *test = context;
    CHECK(operation == MARCUS_MEDIA_PACK_CANONICAL);
    CHECK(!strcmp(path, test->parent));
    test->error = code;
}

static void native_pack_scan_error(void *context, const char *path, MMNativeScanOperation operation,
                                   const char *leaf, int code)
{
    (void)context;
    (void)path;
    (void)operation;
    (void)leaf;
    (void)code;
    CHECK(0);
}

static void test_native_pack(void)
{
    const MMStockExpansionDefinition pack = {"fixture", "Fixture", native_pack_leaf, "fixture", 0, native_pack_names, 2};
    char target[2048], archive[2048], missing[2048];
    NativePackFixture fixture = {0};
    const MarcusMediaPackInput source = {MM_STOCK_DORAEMON, "source.zip", NULL, NULL, "Setup.ExE"};
    MarcusMediaPackFiles files = {NULL, native_pack_scan_error, equal_archive, NULL, install_native_pack, NULL,
                                  native_pack_wait, native_pack_error};
    int error = -1, status;
#ifndef _WIN32
    const mode_t saved_mask = umask(0027);
#endif
    MMNativeStage *root = mm_native_stage_open(".", "native-pack-test-", NULL, &status);
    const char *parent;
    CHECK(root && status == MM_NATIVE_STAGE_OK);
    parent = mm_native_stage_directory(root);
    fixture.parent = parent;
    fixture.target = target;
    files.context = &fixture;
    pack_path(target, sizeof(target), parent, native_pack_leaf);
    pack_path(archive, sizeof(archive), target, native_pack_names[0]);
    pack_path(missing, sizeof(missing), parent, "absent");
    CHECK(marcus_prepare_media_pack_files(&pack, parent, target, &source, &files, &error) == MARCUS_MEDIA_PACK_OK);
    CHECK(error == -1 && fixture.populated == 1);
    CHECK(mm_native_directory_status_utf8(fixture.stage) == MM_NATIVE_INPUT_MISSING);
    expect_installer_bytes(archive, "candidate");
    CHECK(marcus_prepare_media_pack_files(&pack, missing, target, &source, &files, &error) == MARCUS_MEDIA_PACK_OK);
    CHECK(fixture.populated == 1);
    remove_native_pack(target);

    fixture.concurrent = 1;
    CHECK(marcus_prepare_media_pack_files(&pack, parent, target, &source, &files, &error) == MARCUS_MEDIA_PACK_OK);
    CHECK(error == -1 && fixture.populated == 2);
    CHECK(mm_native_directory_status_utf8(fixture.stage) == MM_NATIVE_INPUT_MISSING);
    expect_installer_bytes(archive, "winner");
    remove_native_pack(target);
    fixture.concurrent = 0;

    write_installer_fixture(target, "blocked", 7);
#ifdef _WIN32
    CHECK(marcus_prepare_media_pack_files(&pack, parent, target, &source, &files, &error) == MARCUS_MEDIA_PACK_OK);
    CHECK(error == -1);
    expect_installer_bytes(archive, "candidate");
    remove_native_pack(target);
#else
    CHECK(marcus_prepare_media_pack_files(&pack, parent, target, &source, &files, &error) == MARCUS_MEDIA_PACK_PUBLISH_ERROR);
    CHECK(error > 0);
    expect_installer_bytes(target, "blocked");
    CHECK(mm_native_path_delete_utf8(target));
#endif
    CHECK(fixture.populated == 3 && mm_native_directory_status_utf8(fixture.stage) == MM_NATIVE_INPUT_MISSING);

    CHECK(mm_native_directory_create_exclusive_utf8(target) == MM_NATIVE_DIRECTORY_CREATED);
#ifdef _WIN32
    CHECK(marcus_prepare_media_pack_files(&pack, parent, target, &source, &files, &error) == MARCUS_MEDIA_PACK_PUBLISH_ERROR);
    CHECK(error > 0 && mm_native_directory_remove_utf8(target));
#else
    CHECK(marcus_prepare_media_pack_files(&pack, parent, target, &source, &files, &error) == MARCUS_MEDIA_PACK_OK);
    expect_installer_bytes(archive, "candidate");
    remove_native_pack(target);
#endif
    fixture.parent = missing;
    CHECK(marcus_prepare_media_pack_files(&pack, missing, target, &source, &files, &error) == MARCUS_MEDIA_PACK_HOST_ERROR);
    CHECK(fixture.error > 0 && fixture.populated == 4);
    CHECK(mm_native_directory_remove_utf8(parent));
    CHECK(mm_native_stage_remove_tree(root));
#ifndef _WIN32
    umask(saved_mask);
#endif
}

static void native_iso_error(void *context, const MMStockIsoSource *source, const char *output,
                             MMStockIsoResult result, const MMStockIsoImportError *error)
{
    NativePackFixture *test = context;
    CHECK(source->pack == MM_STOCK_DORAEMON && result == MM_STOCK_ISO_DISC_ERROR);
    CHECK(error->disc == MM_STOCK_ISO_EXPANSION_DISC && error->native_error && !error->disc_member);
    CHECK(strlen(output) < sizeof(test->stage));
    strcpy(test->stage, output);
    ++test->error;
}

static void test_native_iso_pack(void)
{
    const char payload[] = "ISO archive";
    const MMStockExpansionDefinition *pack = mm_stock_expansion_definition(MM_STOCK_DORAEMON);
    MarcusMediaPackFiles host = {NULL, native_pack_scan_error, equal_archive, native_iso_error, NULL, NULL,
                                native_pack_wait, native_pack_error};
    MarcusMediaPackInput source = {MM_STOCK_DORAEMON, NULL, NULL, NULL, NULL};
    NativePackFixture test = {0};
    char image[2048], target[2048], archive[2048];
    int error = -1, status;
    MMNativeStage *root = mm_native_stage_open(".", "native-iso-test-", NULL, &status);
    size_t index;
    CHECK(root && status == MM_NATIVE_STAGE_OK);
    test.parent = mm_native_stage_directory(root);
    test.target = target;
    host.context = &test;
    pack_path(image, sizeof(image), test.parent, "source.iso");
    pack_path(target, sizeof(target), test.parent, pack->source_title);
    source.source = image;
    CHECK(marcus_prepare_media_pack_files(pack, test.parent, target, &source, &host, &error) ==
          MARCUS_MEDIA_PACK_HOST_ERROR);
    CHECK(test.error == 1 && error == -1 && mm_native_directory_status_utf8(test.stage) == MM_NATIVE_INPUT_MISSING);
    CHECK(mm_native_directory_status_utf8(target) == MM_NATIVE_INPUT_MISSING);
    CHECK(write_stock_iso_fixture(image, payload));
    CHECK(marcus_prepare_media_pack_files(pack, test.parent, target, &source, &host, &error) == MARCUS_MEDIA_PACK_OK);
    CHECK(test.error == 1 && error == -1);
    for (index = 0; index < pack->archive_count; ++index)
    {
        pack_path(archive, sizeof(archive), target, pack->archives[index]);
        expect_installer_bytes(archive, payload);
    }
    CHECK(mm_native_path_delete_utf8(image));
    CHECK(marcus_prepare_media_pack_files(pack, test.parent, target, &source, &host, &error) == MARCUS_MEDIA_PACK_OK);
    CHECK(test.error == 1 && mm_native_stage_remove_tree(root));
}

static void test_native_pack_paths(void)
{
    char file[2048], missing[2048], dotted[2048], beneath[2048];
    int status, error = -1;
    MMNativeStage *root = mm_native_stage_open(".", "native-path-test-", NULL, &status);
    const char *directory;
    char *canonical, *resolved, *canonical_file, *candidate = NULL;
#ifndef _WIN32
    char link[2048];
#endif
    CHECK(root && status == MM_NATIVE_STAGE_OK);
    directory = mm_native_stage_directory(root);
    pack_path(file, sizeof(file), directory, "archive-\xe6\xbc\xa2.3cn");
    pack_path(missing, sizeof(missing), directory, "absent");
    pack_path(dotted, sizeof(dotted), directory, ".");
    pack_path(beneath, sizeof(beneath), file, "child");
    write_installer_fixture(file, "present", 7);
    canonical = mm_native_canonical_path_utf8(directory, &error);
    CHECK(canonical && !error);
    resolved = mm_native_canonical_path_utf8(dotted, &error);
    CHECK(resolved && !error && !strcmp(canonical, resolved));
    free(resolved);
    CHECK(mm_native_path_exists_utf8(directory, &error) == 1 && !error);
    CHECK(mm_native_path_exists_utf8(file, &error) == 1 && !error);
    CHECK(mm_native_path_exists_utf8(missing, &error) == 0 && !error);
    CHECK(mm_native_path_exists_utf8(beneath, &error) == 0 && !error);
    CHECK(!mm_native_canonical_path_utf8(missing, &error) && error > 0);
    canonical_file = mm_native_canonical_path_utf8(file, &error);
    CHECK(canonical_file && !error);
    CHECK(mm_file_resolve_utf8(file, 1, &candidate, &error) ==
          MM_FILE_PATH_FOUND && !error && !strcmp(candidate, canonical_file));
    free(candidate);
    candidate = NULL;
    CHECK(mm_file_resolve_utf8(missing, 1, &candidate, &error) ==
          MM_FILE_PATH_MISSING && !error && !candidate);
    CHECK(mm_file_resolve_utf8(beneath, 1, &candidate, &error) ==
          MM_FILE_PATH_MISSING && !error && !candidate);
    CHECK(mm_file_resolve_utf8(directory, 1, &candidate, &error) ==
          MM_FILE_PATH_MISSING && !error && !candidate);
    CHECK(mm_file_resolve_utf8(missing, 0, &candidate, &error) ==
          MM_FILE_PATH_CANONICAL_ERROR && error > 0 && !candidate);
    CHECK(mm_file_resolve_utf8(directory, 0, &candidate, &error) ==
          MM_FILE_PATH_FOUND && !error && !strcmp(candidate, canonical));
    free(candidate);
    candidate = NULL;
    CHECK(mm_file_resolve_utf8("", 0, &candidate, &error) ==
          MM_FILE_PATH_FOUND && !error && candidate);
#ifdef _WIN32
    CHECK(!*candidate);
    free(candidate);
    candidate = NULL;
    CHECK(mm_native_path_exists_utf8("\xff", &error) == -1 && error > 0);
    CHECK(!mm_native_canonical_path_utf8("\xff", &error) && error > 0);
    CHECK(mm_file_resolve_utf8("\xff", 1, &candidate, &error) ==
          MM_FILE_PATH_STATUS_ERROR && error > 0 && !candidate);
#else
    resolved = mm_native_canonical_path_utf8(".", &error);
    CHECK(resolved && !error && !strcmp(candidate, resolved));
    free(resolved);
    free(candidate);
    candidate = NULL;
    pack_path(link, sizeof(link), directory, "alias");
    CHECK(symlink(directory, link) == 0);
    resolved = mm_native_canonical_path_utf8(link, &error);
    CHECK(resolved && !error && !strcmp(canonical, resolved));
    free(resolved);
    CHECK(mm_native_path_exists_utf8(link, &error) == 1 && !error);
    CHECK(mm_file_resolve_utf8(link, 1, &candidate, &error) ==
          MM_FILE_PATH_MISSING && !error && !candidate);
    CHECK(unlink(link) == 0 && symlink(file, link) == 0);
    CHECK(mm_file_resolve_utf8(link, 1, &candidate, &error) ==
          MM_FILE_PATH_FOUND && !error && !strcmp(candidate, canonical_file));
    free(candidate);
    candidate = NULL;
    CHECK(unlink(link) == 0 && symlink(missing, link) == 0);
    CHECK(mm_native_path_exists_utf8(link, &error) == 0 && !error);
    CHECK(mm_file_resolve_utf8(link, 1, &candidate, &error) ==
          MM_FILE_PATH_MISSING && !error && !candidate);
    CHECK(unlink(link) == 0 && symlink("alias", link) == 0);
    CHECK(mm_native_path_exists_utf8(link, &error) == -1 && error > 0);
    CHECK(!mm_native_canonical_path_utf8(link, &error) && error > 0);
    CHECK(mm_file_resolve_utf8(link, 1, &candidate, &error) ==
          MM_FILE_PATH_STATUS_ERROR && error > 0 && !candidate);
    CHECK(unlink(link) == 0 && mkfifo(link, 0600) == 0);
    CHECK(mm_file_resolve_utf8(link, 1, &candidate, &error) ==
          MM_FILE_PATH_MISSING && !error && !candidate);
#endif
    free(canonical_file);
    free(canonical);
    CHECK(mm_native_stage_remove_tree(root));
}

static void test_native_media_metadata(void)
{
    char path[2048];
    MMWide bytes = {17U, 3};
    MMFileMetadata metadata = {"old size", "old time"};
    int status, error;
    MMNativeStage *stage = mm_native_stage_open(".", "media-metadata-test-", NULL, &status);
#ifdef _WIN32
    const MMFileClock clock = MM_FILE_CLOCK_WINDOWS_FILETIME;
#else
    const MMFileClock clock = MM_FILE_CLOCK_UNIX_NANOSECONDS;
    const struct timespec times[2] = {{0, 0}, {-1, 999999999L}};
#endif
    CHECK(stage && status == MM_NATIVE_STAGE_OK);
    pack_path(path, sizeof(path), mm_native_stage_directory(stage), "source-\xe6\xbc\xa2.zip");
    CHECK(mm_native_path_file_size_utf8(path, &bytes) && bytes.low == 17U && bytes.high == 3);
    CHECK(mm_file_read_metadata_utf8(path, clock, &metadata, &error) ==
          MM_FILE_METADATA_SIZE_ERROR && error > 0);
    CHECK(!strcmp(metadata.size, "old size") && !strcmp(metadata.modified, "old time"));

    write_installer_fixture(path, "payload", 7);
#ifndef _WIN32
    CHECK(utimensat(AT_FDCWD, path, times, 0) == 0);
#endif
    CHECK(mm_native_path_file_size_utf8(path, &bytes) == 0 && bytes.low == 7U && !bytes.high);
    CHECK(mm_file_read_metadata_utf8(path, clock, &metadata, &error) ==
          MM_FILE_METADATA_READY && !error && !strcmp(metadata.size, "7"));
#ifdef _WIN32
    CHECK(metadata.modified[0] >= '0' && metadata.modified[0] <= '9');
#else
    CHECK(!strcmp(metadata.modified, "-1"));
    CHECK(mm_file_read_metadata_utf8(path, MM_FILE_CLOCK_UNIX_NANOSECONDS_64, &metadata, &error) ==
          MM_FILE_METADATA_READY && !error && !strcmp(metadata.modified, "-1"));
    CHECK(mm_file_read_metadata_utf8(path, MM_FILE_CLOCK_GNU_NANOSECONDS, &metadata, &error) ==
          MM_FILE_METADATA_READY && !error && !strcmp(metadata.size, "7") &&
          !strcmp(metadata.modified, "-6437664000000000001"));
#endif
    CHECK(mm_native_stage_remove_tree(stage));
}

static void test_stage_tree_cleanup(void)
{
    char stage_path[2048], nested[2048], stored[2048], sibling[2048], sentinel[2048];
    int status;
    MMNativeStage *root = mm_native_stage_open(".", "stage-tree-test-", NULL, &status);
    MMNativeStage *stage;
    const char *parent;
#ifndef _WIN32
    char link[2048], moved[2048], clone[2048], protected_file[2048];
    MMNativeStage *original_parent;
    const char *original_path, *leaf;
#endif
    CHECK(root && status == MM_NATIVE_STAGE_OK);
    parent = mm_native_stage_directory(root);
    pack_path(sibling, sizeof(sibling), parent, "other");
    pack_path(sentinel, sizeof(sentinel), sibling, "keep");
    CHECK(mm_native_directory_create_exclusive_utf8(sibling) == MM_NATIVE_DIRECTORY_CREATED);
    write_installer_fixture(sentinel, "sibling", 7);
    stage = mm_native_stage_open(parent, ".media-", NULL, &status);
    CHECK(stage && status == MM_NATIVE_STAGE_OK && strlen(mm_native_stage_directory(stage)) < sizeof(stage_path));
    strcpy(stage_path, mm_native_stage_directory(stage));
    pack_path(nested, sizeof(nested), stage_path, "nested-\xe6\xbc\xa2");
    pack_path(stored, sizeof(stored), nested, "file");
    CHECK(mm_native_directory_create_exclusive_utf8(nested) == MM_NATIVE_DIRECTORY_CREATED);
    write_installer_fixture(stored, "staged", 6);
#ifndef _WIN32
    pack_path(link, sizeof(link), nested, "directory-link");
    CHECK(symlink(sibling, link) == 0);
    pack_path(link, sizeof(link), nested, "dangling-link");
    CHECK(symlink("missing", link) == 0);
#endif
    CHECK(mm_native_stage_remove_tree(stage));
    CHECK(mm_native_directory_status_utf8(stage_path) == MM_NATIVE_INPUT_MISSING);
    expect_installer_bytes(sentinel, "sibling");

    stage = mm_native_stage_open(parent, ".media-", NULL, &status);
    CHECK(stage && status == MM_NATIVE_STAGE_OK && strlen(mm_native_stage_directory(stage)) < sizeof(stage_path));
    strcpy(stage_path, mm_native_stage_directory(stage));
    CHECK(mm_native_directory_remove_utf8(stage_path));
    write_installer_fixture(stage_path, "replacement", 11);
    CHECK(!mm_native_stage_remove_tree(stage));
    expect_installer_bytes(stage_path, "replacement");
    CHECK(mm_native_path_delete_utf8(stage_path));

#ifndef _WIN32
    stage = mm_native_stage_open(parent, ".media-", NULL, &status);
    CHECK(stage && status == MM_NATIVE_STAGE_OK && strlen(mm_native_stage_directory(stage)) < sizeof(stage_path));
    strcpy(stage_path, mm_native_stage_directory(stage));
    CHECK(mm_native_directory_remove_utf8(stage_path));
    CHECK(symlink(sibling, stage_path) == 0);
    CHECK(!mm_native_stage_remove_tree(stage));
    expect_installer_bytes(sentinel, "sibling");
    CHECK(unlink(stage_path) == 0);

    original_parent = mm_native_stage_open(parent, "original-", NULL, &status);
    CHECK(original_parent && status == MM_NATIVE_STAGE_OK);
    original_path = mm_native_stage_directory(original_parent);
    stage = mm_native_stage_open(original_path, ".media-", NULL, &status);
    CHECK(stage && status == MM_NATIVE_STAGE_OK && strlen(mm_native_stage_directory(stage)) < sizeof(stage_path));
    strcpy(stage_path, mm_native_stage_directory(stage));
    leaf = strrchr(stage_path, '/') + 1;
    pack_path(clone, sizeof(clone), sibling, leaf);
    CHECK(mm_native_directory_create_exclusive_utf8(clone) == MM_NATIVE_DIRECTORY_CREATED);
    pack_path(protected_file, sizeof(protected_file), clone, "keep");
    write_installer_fixture(protected_file, "outside", 7);
    pack_path(moved, sizeof(moved), parent, "moved");
    CHECK(mm_native_directory_rename_utf8(original_path, moved, NULL));
    CHECK(symlink(sibling, original_path) == 0);
    CHECK(!mm_native_stage_remove_tree(stage));
    expect_installer_bytes(protected_file, "outside");
    CHECK(unlink(original_path) == 0);
    CHECK(mm_native_directory_rename_utf8(moved, original_path, NULL));
    CHECK(mm_native_directory_remove_utf8(stage_path));
    mm_native_stage_close(original_parent);
    CHECK(mm_native_path_delete_utf8(protected_file) && mm_native_directory_remove_utf8(clone));
#endif
    CHECK(mm_native_path_delete_utf8(sentinel) && mm_native_directory_remove_utf8(sibling));
    CHECK(mm_native_stage_remove_tree(root));
}

typedef struct NativeScanFixture
{
    int visited, error;
    MMNativeScanOperation operation;
} NativeScanFixture;

static int observe_scan_file(void *context, const char *name)
{
    NativeScanFixture *scan = context;
    CHECK(!strcmp(name, "FIRST-\xe6\xbc\xa2.3CN"));
    ++scan->visited;
    return 1;
}

static void observe_scan_error(void *context, MMNativeScanOperation operation, const char *leaf, int error)
{
    NativeScanFixture *scan = context;
    CHECK(!leaf);
    scan->error = error;
    scan->operation = operation;
}

static void test_native_pack_scan(void)
{
    NativeScanFixture scan = {0};
    char regular[2048], empty[2048], nested[2048];
    int status;
    MMNativeStage *root = mm_native_stage_open(".", "native-scan-test-", NULL, &status);
    const char *directory;
#ifndef _WIN32
    char link[2048], loop[2048], beneath[2048];
#endif
    CHECK(root && status == MM_NATIVE_STAGE_OK);
    directory = mm_native_stage_directory(root);
    pack_path(regular, sizeof(regular), directory, "FIRST-\xe6\xbc\xa2.3CN");
    pack_path(empty, sizeof(empty), directory, "empty.3cn");
    pack_path(nested, sizeof(nested), directory, "directory.3cn");
    CHECK(mm_native_visit_nonempty_files_utf8(regular, observe_scan_file, observe_scan_error, &scan) == 0);
    CHECK(mm_native_visit_nonempty_files_utf8(directory, observe_scan_file, observe_scan_error, &scan) == 1);
    CHECK(!scan.visited && !scan.error);
    write_installer_fixture(regular, "archive", 7);
    write_installer_fixture(empty, "", 0);
    CHECK(mm_native_directory_create_exclusive_utf8(nested) == MM_NATIVE_DIRECTORY_CREATED);
#ifndef _WIN32
    pack_path(link, sizeof(link), directory, "linked.3cn");
    CHECK(symlink(regular, link) == 0);
#endif
    CHECK(mm_native_visit_nonempty_files_utf8(directory, observe_scan_file, observe_scan_error, &scan) == 1);
    CHECK(scan.visited == 1 && !scan.error);
    CHECK(mm_native_visit_nonempty_files_utf8(regular, observe_scan_file, observe_scan_error, &scan) == 0);
#ifdef _WIN32
    CHECK(mm_native_visit_nonempty_files_utf8("\xff", observe_scan_file, observe_scan_error, &scan) == -1);
#else
    CHECK(unlink(link) == 0 && symlink(directory, link) == 0);
    CHECK(mm_native_visit_nonempty_files_utf8(link, observe_scan_file, observe_scan_error, &scan) == 0);
    pack_path(loop, sizeof(loop), directory, "loop");
    pack_path(beneath, sizeof(beneath), loop, "child");
    CHECK(symlink("loop", loop) == 0);
    CHECK(mm_native_visit_nonempty_files_utf8(beneath, observe_scan_file, observe_scan_error, &scan) == -1);
    CHECK(unlink(loop) == 0 && unlink(link) == 0);
#endif
    CHECK(scan.visited == 1 && scan.error > 0 && scan.operation == MM_NATIVE_SCAN_STATUS);
    CHECK(mm_native_path_delete_utf8(regular) && mm_native_path_delete_utf8(empty));
    CHECK(mm_native_directory_remove_utf8(nested) && mm_native_directory_remove_utf8(directory));
    CHECK(mm_native_stage_remove_tree(root));
}

static void test_media_marker_file(void)
{
    const char *marker = "marker-\xe6\xbc\xa2";
    void *first, *second;
    mm_native_path_delete_utf8(marker);
    CHECK(!mm_native_file_open_append_utf8("."));
    first = mm_native_file_open_append_utf8(marker);
    CHECK(first && mm_native_file_close_checked(first));
    expect_installer_bytes(marker, "");
    write_installer_fixture(marker, "keep", 4);
    first = mm_native_file_open_append_utf8(marker);
    second = mm_native_file_open_append_utf8(marker);
    CHECK(first && second);
    CHECK(mm_native_file_write_exact(second, "1", 1));
    CHECK(mm_native_file_write_exact(first, "2", 1));
    CHECK(mm_native_file_close_checked(first) && mm_native_file_close_checked(second));
    expect_installer_bytes(marker, "keep12");
    CHECK(mm_native_path_delete_utf8(marker));
}

static void test_installer_files(void)
{
    const char *archive = "installer-\xe6\xbc\xa2.zip", *output = "payload-\xe6\xbc\xa2.exe";
    const char *bad_output = "installer-\xe6\xbc\xa2.zip/payload.exe";
    int size_error;
    mm_native_path_delete_utf8(archive);
    write_installer_fixture(output, "old payload", 11);
    CHECK(marcus_extract_installer_file(archive, "setup.exe", output, &size_error) == MARCUS_INSTALLER_FILE_SIZE);
    CHECK(size_error != 0);
    write_installer_fixture(archive, "", 0);
    CHECK(marcus_extract_installer_file(archive, "setup.exe", output, &size_error) == MARCUS_INSTALLER_SIZE);
    CHECK(!size_error);
    write_installer_fixture(archive, "invalid", 7);
    CHECK(marcus_extract_installer_file(archive, "setup.exe", output, &size_error) == MARCUS_INSTALLER_ZIP);
    CHECK(!size_error);
    write_installer_fixture(archive, installer_zip, sizeof(installer_zip));
    CHECK(marcus_extract_installer_file(archive, "missing.exe", output, &size_error) == MARCUS_INSTALLER_MEMBER);
    CHECK(!size_error);
    CHECK(marcus_extract_installer_file(archive, "setup.exe", bad_output, &size_error) == MARCUS_INSTALLER_EXTRACT);
    CHECK(!size_error);
    expect_installer_bytes(output, "old payload");
    CHECK(marcus_extract_installer_file(archive, "setup.exe", output, &size_error) == MARCUS_INSTALLER_OK);
    CHECK(!size_error);
    expect_installer_bytes(output, "fixture");
    /* Reusing the input path verifies that extraction uses the retained bytes
     * after closing the input. Opening the destination truncates the archive. */
    CHECK(marcus_extract_installer_file(archive, "setup.exe", archive, NULL) == MARCUS_INSTALLER_OK);
    expect_installer_bytes(archive, "fixture");
    CHECK(mm_native_path_delete_utf8(archive) && mm_native_path_delete_utf8(output));
}

typedef struct InstallerCommandFixture
{
    size_t attempts, launch_at;
    MarcusInstallerProcessResult launched;
    const char *payload;
} InstallerCommandFixture;

static MarcusInstallerProcessResult run_installer_command(void *context, const char *const *arguments)
{
    static const char *const programs[] = {"7z", "7zz", "C:/Program Files/7-Zip/7z.exe",
                                          "C:/Program Files (x86)/7-Zip/7z.exe"};
    static const char *const expected[] = {"e", "-tNsis", "-y", "-spd", "-ssc-", "-p-",
        "-oC:/Media Cache/Stock Pack", "--", "C:/Private Stage/installer.exe",
        "Stock Pack/Mixed Name.3TH", "Stock Pack/FIRST.3CN"};
    InstallerCommandFixture *test = context;
    size_t i;
    CHECK(test->attempts < sizeof(programs) / sizeof(*programs));
    CHECK(arguments[0] && !strcmp(arguments[0], programs[test->attempts++]));
    for (i = 0; i < sizeof(expected) / sizeof(*expected); ++i)
    {
        const char *value = i == 8 && test->payload ? test->payload : expected[i];
        CHECK(arguments[i + 1] && !strcmp(arguments[i + 1], value));
    }
    CHECK(!arguments[i + 1]);
    if (test->payload)
        expect_installer_bytes(test->payload, "fixture");
    return test->attempts == test->launch_at ? test->launched : MARCUS_INSTALLER_NOT_LAUNCHED;
}

static void test_installer_command(void)
{
    static const char *const archives[] = {"Mixed Name.3TH", "FIRST.3CN"};
    static const struct InstallerCommandCase
    {
        size_t launch_at, attempts;
        MarcusInstallerProcessResult launched;
        MarcusInstallerCommandResult result;
    } cases[] = {
        {1, 1, MARCUS_INSTALLER_EXIT_OK, MARCUS_INSTALLER_COMMAND_OK},
        {3, 3, MARCUS_INSTALLER_EXIT_OK, MARCUS_INSTALLER_COMMAND_OK},
        {2, 2, MARCUS_INSTALLER_EXIT_FAILED, MARCUS_INSTALLER_COMMAND_FAILED},
        {0, 4, MARCUS_INSTALLER_NOT_LAUNCHED, MARCUS_INSTALLER_COMMAND_UNAVAILABLE}};
    MMStockExpansionDefinition pack = {"test", "Test", "Stock Pack", "TEST", 0, archives, 2};
    InstallerCommandFixture test = {0, 0, MARCUS_INSTALLER_NOT_LAUNCHED, NULL};
    const char *input = "C:/Private Stage/installer.exe", *output = "C:/Media Cache/Stock Pack";
    const char *stage = "installer-workflow-stage/", *archive = "installer-workflow.zip";
    int size_error;
    size_t i;
    for (i = 0; i < sizeof(cases) / sizeof(*cases); ++i)
    {
        test.attempts = 0;
        test.launch_at = cases[i].launch_at;
        test.launched = cases[i].launched;
        CHECK(marcus_run_community_installer(&pack, input, output, run_installer_command, &test) == cases[i].result);
        CHECK(test.attempts == cases[i].attempts);
    }

    pack.archive_count = (size_t)-1;
    test.attempts = 0;
    CHECK(marcus_run_community_installer(&pack, input, output, run_installer_command, &test) ==
          MARCUS_INSTALLER_COMMAND_MEMORY);
    CHECK(!test.attempts);

    pack.archive_count = 2;
    CHECK(mm_native_directory_ensure_utf8(stage, &size_error) == 1);
    write_installer_fixture(archive, installer_zip, sizeof(installer_zip));
    test.payload = "installer-workflow-stage/installer.exe";
    CHECK(marcus_install_community_pack(&pack, archive, "missing.exe", stage, output, run_installer_command, &test,
                                       &size_error) == MARCUS_INSTALLER_MEMBER);
    CHECK(!test.attempts && !size_error);
    test.launch_at = 2;
    test.launched = MARCUS_INSTALLER_EXIT_OK;
    CHECK(marcus_install_community_pack(&pack, archive, "setup.exe", stage, output, run_installer_command, &test,
                                       &size_error) == MARCUS_INSTALLER_OK);
    CHECK(test.attempts == 2 && !size_error);
    test.attempts = 0;
    test.launched = MARCUS_INSTALLER_EXIT_FAILED;
    CHECK(marcus_install_community_pack(&pack, archive, "setup.exe", stage, output, run_installer_command, &test,
                                       &size_error) == MARCUS_INSTALLER_PROCESS_FAILED);
    CHECK(test.attempts == 2 && !size_error);
    test.attempts = 0;
    test.launch_at = 0;
    CHECK(marcus_install_community_pack(&pack, archive, "setup.exe", stage, output, run_installer_command, &test,
                                       &size_error) == MARCUS_INSTALLER_PROCESS_UNAVAILABLE);
    CHECK(test.attempts == 4 && !size_error);
    CHECK(mm_native_path_delete_utf8(test.payload) && mm_native_path_delete_utf8(archive));
    CHECK(mm_native_directory_remove_utf8("installer-workflow-stage"));
}

int main(void)
{
    static const char loose[] = "beside base.iso;workspace base.iso;";
    static const char community[] = "beside base.iso;workspace base.iso;explicit dora.iso;beside nick.zip;"
        "beside frankie.zip;workspace frankie.zip;metadata dora.iso;metadata nick.zip;metadata frankie.zip;"
        "prepare base;install nick.zip;install dora.iso;install frankie.zip;publish media;";
    static const char fixups[] = "explicit base.iso;explicit dora.iso;explicit nick.iso;explicit fixups.zip;"
        "beside frankie.zip;workspace frankie.zip;metadata dora.iso;metadata nick.iso;metadata fixups.zip;"
        "metadata frankie.zip;prepare base;install nick.iso;install dora.iso;install frankie.zip;publish media;";
    Fixture test = {0};
    MarcusMediaOptions options = {0};
    size_t i;
    for (i = 0; i < MARCUS_MEDIA_SOURCE_COUNT; ++i)
        test.found[i] = -1;
    expect(&test, &options, MARCUS_MEDIA_SKIPPED, loose);
    options.doraemon_iso = names[MARCUS_MEDIA_DORAEMON];
    expect(&test, &options, MARCUS_MEDIA_NEEDS_BASE, loose);
    options.nick_iso = names[MARCUS_MEDIA_NICK_ISO];
    expect(&test, &options, MARCUS_MEDIA_OPTION_CONFLICT, loose);
    options.iso = "";
    test.failure = "explicit base.iso";
    expect(&test, &options, MARCUS_MEDIA_HOST_ERROR, "explicit base.iso;");
    CHECK(test.native_error == EACCES && test.error_operation == MARCUS_MEDIA_FILE_CANONICAL && !*test.error_path);
    options.iso = NULL;
    test.failure = "beside base.iso";
    expect(&test, &options, MARCUS_MEDIA_HOST_ERROR, "beside base.iso;");
    CHECK(test.native_error == EACCES && test.error_operation == MARCUS_MEDIA_FILE_STATUS &&
          !strcmp(test.error_path, "beside" MEDIA_SEPARATOR "3DMOVIE100.iso"));

    options.iso = options.nick_iso = NULL;
    test.failure = NULL;
    test.found[MARCUS_MEDIA_BASE] = MARCUS_MEDIA_WORKSPACE;
    test.found[MARCUS_MEDIA_DORAEMON] = MARCUS_MEDIA_EXPLICIT;
    test.found[MARCUS_MEDIA_COMMUNITY] = MARCUS_MEDIA_BESIDE_EXECUTABLE;
    test.found[MARCUS_MEDIA_FRANKIE] = MARCUS_MEDIA_WORKSPACE;
    test.cache_key = "e3d744407ec42d84f9e6d49f";
    expect(&test, &options, MARCUS_MEDIA_READY, community);

    options.iso = names[MARCUS_MEDIA_BASE];
    options.nick_iso = names[MARCUS_MEDIA_NICK_ISO];
    options.nick_fixups = names[MARCUS_MEDIA_NICK_FIXUPS];
    test.found[MARCUS_MEDIA_BASE] = MARCUS_MEDIA_EXPLICIT;
    test.found[MARCUS_MEDIA_NICK_ISO] = test.found[MARCUS_MEDIA_NICK_FIXUPS] = MARCUS_MEDIA_EXPLICIT;
    test.cache_key = "8939fdc4d58b44cfec04cbd3";
    expect(&test, &options, MARCUS_MEDIA_READY, fixups);
    test.failure = "install nick.iso";
    expect(&test, &options, MARCUS_MEDIA_HOST_ERROR,
           "explicit base.iso;explicit dora.iso;explicit nick.iso;explicit fixups.zip;beside frankie.zip;"
           "workspace frankie.zip;metadata dora.iso;metadata nick.iso;metadata fixups.zip;metadata frankie.zip;"
           "prepare base;install nick.iso;");
    test.failure = "explicit fixups.zip";
    expect(&test, &options, MARCUS_MEDIA_HOST_ERROR,
           "explicit base.iso;explicit dora.iso;explicit nick.iso;explicit fixups.zip;");
    options.expansion_zip = names[MARCUS_MEDIA_COMMUNITY];
    expect(&test, &options, MARCUS_MEDIA_OPTION_CONFLICT, "explicit base.iso;");

    memset(&options, 0, sizeof(options));
    options.iso = names[MARCUS_MEDIA_BASE];
    test.failure = NULL;
    test.found[MARCUS_MEDIA_FRANKIE] = test.found[MARCUS_MEDIA_COMMUNITY] = -1;
    test.cache_key = "7c370d9536d7d0d6a0f7cd7f";
    expect(&test, &options, MARCUS_MEDIA_READY,
           "explicit base.iso;beside dora.iso;workspace dora.iso;beside nick.zip;workspace nick.zip;"
           "beside frankie.zip;workspace frankie.zip;prepare base;publish media;");
    test_media_output();
    test_media_pack();
    test_native_pack();
    test_native_iso_pack();
    test_native_pack_paths();
    test_native_media_metadata();
    test_stage_tree_cleanup();
    test_native_pack_scan();
    test_media_installer();
    test_installer_files();
    test_media_marker_file();
    test_installer_command();
    return 0;
}
