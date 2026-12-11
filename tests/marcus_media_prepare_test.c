/* Licensed under the MIT License. */
#include "media_prepare.h"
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
    return 0;
}
