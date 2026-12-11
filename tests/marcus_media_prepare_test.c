/* Licensed under the MIT License. */
#include "media_prepare.h"
#include "media_pack.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "%d: %s\n", __LINE__, #test); exit(1); } } while (0)

typedef struct Fixture
{
    int found[MARCUS_MEDIA_SOURCE_COUNT];
    char trace[512];
    const char *failure, *cache_key;
} Fixture;

static const char *const names[] = {"base.iso", "dora.iso", "nick.zip", "nick.iso", "fixups.zip", "frankie.zip"};

static int record(Fixture *test, const char *action, const char *detail)
{
    char event[64];
    sprintf(event, "%s %s", action, detail);
    CHECK(strlen(test->trace) + strlen(event) + 1 < sizeof(test->trace));
    strcat(test->trace, event);
    strcat(test->trace, ";");
    return !test->failure || strcmp(event, test->failure) != 0;
}

static int resolve(void *context, MarcusMediaSource source, MarcusMediaLocation location, const char *path)
{
    static const char *const actions[] = {"explicit", "beside", "workspace"};
    static const char *const defaults[][2] = {{"3DMOVIE100.iso", "dist/3DMOVIE100.iso"},
        {"DORAEMON100.iso", "dist/DORAEMON100.iso"}, {"n3dmmexpb1a-1.zip", "expansions/n3dmmexpb1a-1.zip"},
        {NULL, NULL}, {NULL, NULL}, {"3dmmexp1v018.zip", "expansions/3dmmexp1v018.zip"}};
    Fixture *test = (Fixture *)context;
    if (location == MARCUS_MEDIA_EXPLICIT)
        CHECK(!strcmp(path, names[source]) || (source == MARCUS_MEDIA_BASE && !*path));
    else
        CHECK(!strcmp(path, defaults[source][location == MARCUS_MEDIA_WORKSPACE]));
    if (!record(test, actions[location], names[source]))
        return -1;
    return test->found[source] == (int)location;
}

static int identity(void *context, MarcusMediaSource source, MarcusMediaIdentity *out)
{
    out->path = names[source];
    out->size = "42";
    out->modified = "-7";
    return record((Fixture *)context, "metadata", names[source]);
}

static int base(void *context, const char *directory, const char *key)
{
    Fixture *test = (Fixture *)context;
    CHECK(!strcmp(directory, "media-cache-v1") && test->cache_key && !strcmp(key, test->cache_key));
    return record(test, "prepare", "base");
}

static int iso_pack(void *context, MMStockExpansion pack, MarcusMediaSource image, MarcusMediaSource base_source,
                    MarcusMediaSource fixups)
{
    if (pack == MM_STOCK_NICK)
        CHECK(image == MARCUS_MEDIA_NICK_ISO && base_source == MARCUS_MEDIA_BASE && fixups == MARCUS_MEDIA_NICK_FIXUPS);
    else
        CHECK(pack == MM_STOCK_DORAEMON && image == MARCUS_MEDIA_DORAEMON && base_source == MARCUS_MEDIA_NO_SOURCE &&
              fixups == MARCUS_MEDIA_NO_SOURCE);
    return record((Fixture *)context, "install", names[image]);
}

static int community_pack(void *context, MMStockExpansion pack, MarcusMediaSource image, const char *member)
{
    if (pack == MM_STOCK_NICK)
        CHECK(image == MARCUS_MEDIA_COMMUNITY && !strcmp(member, "N3DMMEXPb1a.exe"));
    else
        CHECK(pack == MM_STOCK_FRANKIE && image == MARCUS_MEDIA_FRANKIE && !strcmp(member, "3DMMEXP1v18.exe"));
    return record((Fixture *)context, "install", names[image]);
}

static int finish(void *context)
{
    return record((Fixture *)context, "publish", "media");
}

static void expect(Fixture *test, const MarcusMediaOptions *options, MarcusMediaResult result, const char *trace)
{
    MarcusMediaServices host = {NULL, resolve, identity, base, iso_pack, community_pack, finish};
    host.context = test;
    CHECK(marcus_prepare_media_inputs(options, &host) == result);
    if (strcmp(test->trace, trace))
        fprintf(stderr, "Expected %s\nGot %s\n", trace, test->trace);
    CHECK(!strcmp(test->trace, trace));
    test->trace[0] = '\0';
}

typedef enum PackContents
{
    PACK_ABSENT, PACK_COMPLETE, PACK_MISSING_ARCHIVE, PACK_DUPLICATE_ARCHIVE, PACK_SCAN_ERROR
} PackContents;

typedef struct PackFixture
{
    PackContents target, stage, after_publish;
    unsigned collisions, reserve_calls, rename_at, publish_calls, existence_calls, waits;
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

static int reserve_pack(void *context)
{
    PackFixture *test = context;
    pack_step(test, 'R');
    return ++test->reserve_calls > test->collisions;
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
    test.collisions = 1;
    test.stage = PACK_COMPLETE;
    test.rename_at = 1;
    expect_pack(&test, MARCUS_MEDIA_PACK_OK, "TRRISPC");

    test = empty;
    test.collisions = 32;
    expect_pack(&test, MARCUS_MEDIA_PACK_NO_STAGE, "TRRRRRRRRRRRRRRRRRRRRRRRRRRRRRRRR");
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
    test_media_pack();
    return 0;
}
