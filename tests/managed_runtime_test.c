/* Licensed under the MIT License. */
#include "mm/managed_pack.h"
#include "mm/managed_runtime.h"
#include "mm/native_files.h"
#include "mm/native_path.h"
#include "mm/native_stage.h"
#include "stock_iso_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "Managed runtime check failed at line %d: %s\n", __LINE__, #condition);                    \
            exit(EXIT_FAILURE);                                                                                        \
        }                                                                                                              \
    } while (0)

typedef struct Fixture
{
    char calls[32];
    size_t steps;
    int pending[MM_STOCK_EXPANSION_COUNT], staged[MM_STOCK_EXPANSION_COUNT];
    int expected_source[MM_STOCK_EXPANSION_COUNT];
    MMManagedPreference saved[MM_STOCK_EXPANSION_COUNT];
    MMStockExpansion stage_fail, discard_fail, publish_fail, remove_pending, inspect_fail;
    int save_fail;
} Fixture;

static void record(Fixture *fixture, char event)
{
    CHECK(fixture->steps + 1 < sizeof(fixture->calls));
    fixture->calls[fixture->steps++] = event;
    fixture->calls[fixture->steps] = '\0';
}

static void expect(Fixture *fixture, const char *calls)
{
    if (strcmp(fixture->calls, calls))
        fprintf(stderr, "Expected %s, got %s\n", calls, fixture->calls);
    CHECK(!strcmp(fixture->calls, calls));
    fixture->steps = 0;
    fixture->calls[0] = '\0';
}

typedef struct IsoStageFixture
{
    const char *expected;
    char failure;
    const char *output;
} IsoStageFixture;

static int iso_step(void *context, char step)
{
    IsoStageFixture *fixture = (IsoStageFixture *)context;
    CHECK(*fixture->expected++ == step);
    return fixture->failure != step;
}

static const char *iso_reserve(void *context)
{
    const IsoStageFixture *fixture = context;
    int error;
    if (!iso_step(context, 'R'))
        return NULL;
    CHECK(mm_native_directory_create_utf8(fixture->output, 1, &error) == MM_NATIVE_DIRECTORY_CREATED);
    return fixture->output;
}

static void iso_import_error(void *context, const MMStockIsoSource *source, const char *output,
                             MMStockIsoResult result, const MMStockIsoImportError *error)
{
    const IsoStageFixture *fixture = context;
    CHECK(!iso_step(context, 'I') && source->pack == MM_STOCK_DORAEMON && !strcmp(output, fixture->output));
    CHECK(result == MM_STOCK_ISO_DISC_ERROR && error->disc == MM_STOCK_ISO_EXPANSION_DISC && error->native_error);
}

static int iso_stage_folder(void *context)
{
    return iso_step(context, 'S');
}

static int iso_remove(void *context, const char *name, int best_effort)
{
    const MMStockExpansionDefinition *pack = mm_stock_expansion_definition(MM_STOCK_DORAEMON);
    size_t index;
    if (!name)
        return iso_step(context, best_effort ? 'x' : 'X');
    for (index = 0; index < pack->archive_count; ++index)
        if (!strcmp(name, pack->archives[index]))
        {
            const int removed = iso_step(context, (char)((best_effort ? 'a' : 'A') + index));
            return removed && !(best_effort && !index);
        }
    CHECK(0);
    return 0;
}

static void iso_discard_stage(void *context)
{
    iso_step(context, 'D');
}

static void test_iso_staging(void)
{
    const IsoStageFixture cases[] = {
        {"RSABCDEFGHX", 0, NULL}, {"R", 'R', NULL}, {"RIabcdefghx", 'I', NULL}, {"RSabcdefghx", 'S', NULL},
        {"RSAabcdefghxD", 'A', NULL}, {"RSABCDEFGHXabcdefghxD", 'X', NULL}};
    IsoStageFixture fixture;
    MMManagedIsoStageServices host = {NULL, iso_reserve, iso_import_error, iso_stage_folder, iso_remove,
                                      iso_discard_stage};
    size_t i;
    host.context = &fixture;
    for (i = 0; i < sizeof(cases) / sizeof(*cases); ++i)
    {
        MMStockIsoSource source = {MM_STOCK_DORAEMON, NULL, NULL, NULL};
        MMNativeStage *stage;
        char image[1024];
        int status;
        fixture = cases[i];
        stage = mm_native_stage_open(".", "iso-stage-test-", "import", &status);
        CHECK(stage && status == MM_NATIVE_STAGE_OK);
        fixture.output = mm_native_stage_path(stage);
        CHECK(strlen(mm_native_stage_directory(stage)) + sizeof("/fixture.iso") <= sizeof(image));
        sprintf(image, "%s/fixture.iso", mm_native_stage_directory(stage));
        source.image = image;
        if (fixture.failure != 'I')
            CHECK(write_stock_iso_fixture(image, "archive fixture"));
        CHECK(mm_managed_stage_iso(&source, &host) ==
              (fixture.failure ? MM_MANAGED_HOST_ERROR : MM_MANAGED_OK));
        CHECK(!*fixture.expected);
        CHECK(mm_native_stage_remove_tree(stage));
    }
}

static int stage(void *context, MMStockExpansion pack, char *generation)
{
    Fixture *fixture = (Fixture *)context;
    static const char name[] = "g-0123456789abcdef0123456789abcdef";
    record(fixture, (char)('0' + pack));
    CHECK(!fixture->staged[pack]);
    if (pack == fixture->stage_fail)
        return 0;
    memcpy(generation, name, sizeof(name));
    fixture->pending[pack] = fixture->staged[pack] = 1;
    return 1;
}

static int discard(void *context, MMStockExpansion pack)
{
    Fixture *fixture = (Fixture *)context;
    record(fixture, (char)('a' + pack));
    CHECK(fixture->staged[pack]);
    if (pack == fixture->discard_fail)
        return 0;
    fixture->pending[pack] = fixture->staged[pack] = 0;
    return 1;
}

static int publish(void *context, MMStockExpansion pack)
{
    Fixture *fixture = (Fixture *)context;
    record(fixture, (char)('A' + pack));
    CHECK(fixture->pending[pack] && fixture->staged[pack]);
    if (pack == fixture->publish_fail)
        return 0;
    fixture->pending[pack] = 0;
    return 1;
}

static int save(void *context)
{
    Fixture *fixture = (Fixture *)context;
    record(fixture, 'S');
    return !fixture->save_fail;
}

static int save_edits(void *context, const MMManagedPreference *rows)
{
    Fixture *fixture = (Fixture *)context;
    if (!save(context))
        return 0;
    memcpy(fixture->saved, rows, sizeof(fixture->saved));
    return 1;
}

static void retire(void *context, MMStockExpansion pack)
{
    Fixture *fixture = (Fixture *)context;
    record(fixture, (char)('a' + pack));
    CHECK(!fixture->pending[pack]);
    fixture->staged[pack] = 0;
}

static void test_commit(void)
{
    const MMManagedPreference settings[MM_STOCK_EXPANSION_COUNT] = {{"", 1, 0, 3}, {"", 1, 0, 4}, {"", 1, 0, 5}};
    const int enabled[MM_STOCK_EXPANSION_COUNT] = {1, 1, 1};
    Fixture fixture = {0};
    MMManagedEdits edits;
    MMManagedCommitServices services = {NULL, publish, save_edits, retire};
    services.context = &fixture;
    fixture.stage_fail = MM_STOCK_UNKNOWN_EXPANSION;
    fixture.publish_fail = MM_STOCK_DORAEMON;
    fixture.save_fail = 1;
    mm_managed_edits_init(&edits, settings, enabled);
    CHECK(mm_managed_edits_install(&edits, MM_STOCK_NICK, stage, &fixture) == MM_MANAGED_EDIT_OK);
    CHECK(mm_managed_edits_install(&edits, MM_STOCK_DORAEMON, stage, &fixture) == MM_MANAGED_EDIT_OK);
    CHECK(mm_managed_edits_install(&edits, MM_STOCK_FRANKIE, stage, &fixture) == MM_MANAGED_EDIT_OK);
    expect(&fixture, "012");

    CHECK(!mm_managed_edits_commit(&edits, &services));
    expect(&fixture, "AB");
    CHECK(fixture.staged[0] && fixture.staged[1] && fixture.staged[2]);
    CHECK(edits.stages[0] == MM_MANAGED_STAGE_PUBLISHED && edits.stages[1] == MM_MANAGED_STAGE_PENDING &&
          edits.stages[2] == MM_MANAGED_STAGE_PENDING);
    fixture.publish_fail = MM_STOCK_UNKNOWN_EXPANSION;
    CHECK(!mm_managed_edits_commit(&edits, &services));
    expect(&fixture, "BCS");
    CHECK(fixture.staged[0] && fixture.staged[1] && fixture.staged[2]);

    fixture.save_fail = 0;
    CHECK(mm_managed_edits_commit(&edits, &services));
    expect(&fixture, "Sabc");
    CHECK(!fixture.staged[0] && !fixture.staged[1] && !fixture.staged[2]);
    CHECK(!mm_managed_edits_has_stage(&edits, MM_STOCK_NICK) && mm_managed_edits_is_managed(&edits, MM_STOCK_NICK));
    CHECK(!strcmp(edits.original[0].generation, fixture.saved[0].generation) && edits.original[0].generation[0]);
}

static void test_edits(void)
{
    const MMManagedPreference settings[MM_STOCK_EXPANSION_COUNT] = {
        {"g-00000000000000000000000000000000", 0, 1, 3}, {"", 0, 0, 23}, {"", 1, 0, 5}};
    const int enabled[MM_STOCK_EXPANSION_COUNT] = {1, 0, 1};
    Fixture fixture = {0};
    MMManagedEdits edits;
    MMManagedCommitServices services = {NULL, publish, save_edits, retire};
    services.context = &fixture;
    mm_managed_edits_init(&edits, settings, enabled);
    CHECK(mm_managed_edits_toggle_remove(&edits, MM_STOCK_NICK, discard, &fixture) == MM_MANAGED_EDIT_OK);
    CHECK(edits.values[0].enabled && !edits.values[0].remove);
    mm_managed_edits_enable(&edits, MM_STOCK_NICK, 0);
    CHECK(mm_managed_edits_toggle_remove(&edits, MM_STOCK_NICK, discard, &fixture) == MM_MANAGED_EDIT_OK);
    CHECK(edits.values[0].remove && !edits.values[0].enabled);
    CHECK(mm_managed_edits_toggle_remove(&edits, MM_STOCK_NICK, discard, &fixture) == MM_MANAGED_EDIT_OK);
    CHECK(!edits.values[0].remove && !edits.values[0].enabled);
    CHECK(mm_managed_edits_install(&edits, MM_STOCK_NICK, stage, &fixture) == MM_MANAGED_EDIT_ALREADY_MANAGED);
    CHECK(mm_managed_edits_toggle_remove(&edits, MM_STOCK_DORAEMON, discard, &fixture) == MM_MANAGED_EDIT_READ_ONLY);
    expect(&fixture, "");

    fixture.stage_fail = MM_STOCK_DORAEMON;
    CHECK(mm_managed_edits_install(&edits, MM_STOCK_DORAEMON, stage, &fixture) == MM_MANAGED_EDIT_FAILED);
    CHECK(!mm_managed_edits_is_managed(&edits, MM_STOCK_DORAEMON) && !edits.values[1].enabled);
    expect(&fixture, "1");
    fixture.stage_fail = MM_STOCK_UNKNOWN_EXPANSION;
    CHECK(mm_managed_edits_install(&edits, MM_STOCK_DORAEMON, stage, &fixture) == MM_MANAGED_EDIT_OK);
    CHECK(edits.values[1].generation[0] && edits.values[1].enabled && edits.values[1].source_id == 23);
    CHECK(mm_managed_edits_toggle_remove(&edits, MM_STOCK_DORAEMON, discard, &fixture) == MM_MANAGED_EDIT_OK);
    CHECK(!mm_managed_edits_is_managed(&edits, MM_STOCK_DORAEMON) && !edits.values[1].enabled);
    expect(&fixture, "1b");

    CHECK(mm_managed_edits_install(&edits, MM_STOCK_DORAEMON, stage, &fixture) == MM_MANAGED_EDIT_OK);
    CHECK(mm_managed_edits_install(&edits, MM_STOCK_FRANKIE, stage, &fixture) == MM_MANAGED_EDIT_OK);
    expect(&fixture, "12");
    fixture.publish_fail = MM_STOCK_UNKNOWN_EXPANSION;
    fixture.save_fail = 1;
    CHECK(!mm_managed_edits_commit(&edits, &services));
    CHECK(edits.stages[1] == MM_MANAGED_STAGE_PUBLISHED && edits.stages[2] == MM_MANAGED_STAGE_PUBLISHED);
    expect(&fixture, "BCS");
    fixture.discard_fail = MM_STOCK_DORAEMON;
    CHECK(mm_managed_edits_toggle_remove(&edits, MM_STOCK_DORAEMON, discard, &fixture) == MM_MANAGED_EDIT_FAILED);
    CHECK(edits.values[1].generation[0] && mm_managed_edits_has_stage(&edits, MM_STOCK_DORAEMON));
    expect(&fixture, "b");
    mm_managed_edits_cancel(&edits, discard, &fixture);
    expect(&fixture, "bc");
    CHECK(edits.values[0].remove && mm_managed_edits_has_stage(&edits, MM_STOCK_DORAEMON) &&
          !mm_managed_edits_has_stage(&edits, MM_STOCK_FRANKIE));
    fixture.discard_fail = MM_STOCK_UNKNOWN_EXPANSION;
    mm_managed_edits_cancel(&edits, discard, &fixture);
    expect(&fixture, "b");
    CHECK(!mm_managed_edits_is_managed(&edits, MM_STOCK_DORAEMON) &&
          !mm_managed_edits_is_managed(&edits, MM_STOCK_FRANKIE));
}

static int remove_generation(void *context, MMStockExpansion pack, const MMManagedPreferenceView *row)
{
    Fixture *fixture = (Fixture *)context;
    record(fixture, (char)('a' + pack));
    CHECK(!row->enabled && row->remove && row->generation_length);
    return pack != fixture->remove_pending;
}

static int inspect(void *context, MMStockExpansion pack, const MMManagedPreferenceView *row)
{
    Fixture *fixture = (Fixture *)context;
    record(fixture, (char)('A' + pack));
    CHECK(row->source_id == fixture->expected_source[pack]);
    return pack != fixture->inspect_fail;
}

static const MMStockProduct products[] = {
    {"17", "N3DMMExp", 2, sizeof("N3DMMExp") - 1, 1},
    {" +023", "Localized/Doraemon", 5, sizeof("Localized/Doraemon") - 1, 1},
    {"31", "N3DMM EXPANSION", 2, sizeof("N3DMM EXPANSION") - 1, 1},
    {"83 ", "N3DMMExp", 3, sizeof("N3DMMExp") - 1, 1},
    {"47", "Unrecognized", 2, sizeof("Unrecognized") - 1, 1}};

static void read_product(void *context, size_t index, MMStockProduct *row)
{
    record((Fixture *)context, (char)('0' + index));
    *row = products[index];
}

static void test_startup(void)
{
    const char generation[] = "g-0123456789abcdef0123456789abcdef";
    MMManagedPreferenceView saved[MM_STOCK_EXPANSION_COUNT] = {
        {NULL, 34, 1, 1, 3}, {NULL, 34, 1, 1, 4}, {"", 0, 1, 1, 5}};
    const MMManagedPreferenceView initial[MM_STOCK_EXPANSION_COUNT] = {
        {"", 0, 1, 0, 3}, {"", 0, 1, 0, 4}, {"", 0, 1, 0, 5}};
    MMManagedPreferenceView rows[MM_STOCK_EXPANSION_COUNT];
    Fixture fixture = {0};
    MMManagedStartupServices services = {NULL, remove_generation, inspect, save,
                                         sizeof(products) / sizeof(products[0]), read_product};
    services.context = &fixture;
    fixture.expected_source[0] = 3;
    fixture.expected_source[1] = 4;
    fixture.expected_source[2] = 5;
    fixture.remove_pending = MM_STOCK_DORAEMON;
    fixture.inspect_fail = MM_STOCK_UNKNOWN_EXPANSION;
    saved[0].generation = saved[1].generation = generation;
    memcpy(rows, saved, sizeof(rows));

    CHECK(mm_managed_startup(rows, 0, &services));
    expect(&fixture, "aAbBCS");
    CHECK(!rows[0].enabled && !rows[0].remove && !rows[0].generation_length && !*rows[0].generation);
    CHECK(!rows[1].enabled && rows[1].remove && rows[1].generation == generation && rows[1].generation_length == 34);
    CHECK(rows[2].enabled && rows[2].remove && !rows[2].generation_length);
    CHECK(mm_managed_startup(rows, 0, &services));
    expect(&fixture, "AbBC");

    fixture.remove_pending = MM_STOCK_UNKNOWN_EXPANSION;
    fixture.save_fail = 1;
    CHECK(!mm_managed_startup(rows, 0, &services));
    expect(&fixture, "AbBCS");
    CHECK(!rows[1].remove && !rows[1].generation_length);
    fixture.save_fail = 0;
    rows[1] = saved[1];
    CHECK(mm_managed_startup(rows, 0, &services));
    expect(&fixture, "AbBCS");
    fixture.inspect_fail = MM_STOCK_DORAEMON;
    memcpy(rows, saved, sizeof(rows));
    CHECK(!mm_managed_startup(rows, 0, &services));
    expect(&fixture, "aAbB");

    fixture.inspect_fail = MM_STOCK_UNKNOWN_EXPANSION;
    memcpy(rows, initial, sizeof(rows));
    fixture.expected_source[0] = 31;
    fixture.expected_source[1] = 23;
    CHECK(mm_managed_startup(rows, 1, &services));
    expect(&fixture, "01234ABCS");
    CHECK(rows[0].source_id == 31 && rows[1].source_id == 23 && rows[2].source_id == 5);
    CHECK(mm_managed_startup(rows, 0, &services));
    expect(&fixture, "ABC");
}

int main(void)
{
    test_iso_staging();
    test_commit();
    test_edits();
    test_startup();
    return EXIT_SUCCESS;
}
