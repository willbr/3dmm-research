/* Licensed under the MIT License. */
#include "mm/managed_runtime.h"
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
    MMStockExpansion publish_fail, remove_pending, inspect_fail;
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

static void retire(void *context, MMStockExpansion pack)
{
    Fixture *fixture = (Fixture *)context;
    record(fixture, (char)('a' + pack));
    CHECK(!fixture->pending[pack]);
    fixture->staged[pack] = 0;
}

static void test_commit(void)
{
    Fixture fixture = {
        {0}, 0, {1, 1, 1}, {1, 1, 1}, MM_STOCK_DORAEMON, MM_STOCK_UNKNOWN_EXPANSION, MM_STOCK_UNKNOWN_EXPANSION, 1};
    MMManagedCommitServices services = {NULL, publish, save, retire};
    services.context = &fixture;

    CHECK(!mm_managed_commit(fixture.pending, &services));
    expect(&fixture, "AB");
    CHECK(fixture.staged[0] && fixture.staged[1] && fixture.staged[2]);
    fixture.publish_fail = MM_STOCK_UNKNOWN_EXPANSION;
    CHECK(!mm_managed_commit(fixture.pending, &services));
    expect(&fixture, "BCS");
    CHECK(fixture.staged[0] && fixture.staged[1] && fixture.staged[2]);

    fixture.save_fail = 0;
    CHECK(mm_managed_commit(fixture.pending, &services));
    expect(&fixture, "Sabc");
    CHECK(!fixture.staged[0] && !fixture.staged[1] && !fixture.staged[2]);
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
    CHECK(row->source_id == 3 + pack);
    return pack != fixture->inspect_fail;
}

static void test_startup(void)
{
    const char generation[] = "g-0123456789abcdef0123456789abcdef";
    MMManagedPreferenceView saved[MM_STOCK_EXPANSION_COUNT] = {
        {NULL, 34, 1, 1, 3}, {NULL, 34, 1, 1, 4}, {"", 0, 1, 1, 5}};
    MMManagedPreferenceView rows[MM_STOCK_EXPANSION_COUNT];
    Fixture fixture = {0};
    MMManagedStartupServices services = {NULL, remove_generation, inspect, save};
    services.context = &fixture;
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
    CHECK(mm_managed_startup(rows, 1, &services));
    expect(&fixture, "ABCS");

    fixture.inspect_fail = MM_STOCK_DORAEMON;
    memcpy(rows, saved, sizeof(rows));
    CHECK(!mm_managed_startup(rows, 0, &services));
    expect(&fixture, "aAbB");
}

int main(void)
{
    test_commit();
    test_startup();
    return EXIT_SUCCESS;
}
