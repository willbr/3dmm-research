#include "mm/app_modal.h"
#include "mm/command_dispatch.h"
#include <stdio.h>
#include <stdlib.h>

static void check(int ok, int line)
{
    if (!ok)
    {
        fprintf(stderr, "command dispatch check failed at line %d\n", line);
        exit(EXIT_FAILURE);
    }
}
#define CHECK(condition) check((condition), __LINE__)

typedef struct Fixture
{
    MMCommandDispatch dispatch;
    MMQueuedCommand current;
    int handlers[4];
    int trace[16], count, finished, released, fail_send, refuse_growth, live_buffers;
    int blocked, discard_error;
} Fixture;

static void *resize(void *context, void *buffer, MMU32 old_bytes, MMU32 bytes, int priority)
{
    Fixture *f = (Fixture *)context;
    void *result;
    (void)old_bytes;
    (void)priority;
    if (f->refuse_growth)
        return 0;
    if (!buffer)
    {
        result = malloc(bytes);
        if (result)
            ++f->live_buffers;
        return result;
    }
    return realloc(buffer, bytes);
}

static void free_buffer(void *context, void *buffer, MMU32 bytes)
{
    Fixture *f = (Fixture *)context;
    (void)bytes;
    free(buffer);
    --f->live_buffers;
}

static int release_group(void *context, void *group)
{
    Fixture *f = (Fixture *)context;
    f->released = f->released * 10 + *(int *)group;
    return 0;
}

static int prepare(void *context)
{
    Fixture *f = (Fixture *)context;
    return mm_commands_take(&f->dispatch, &f->current);
}

static void *target(void *context)
{
    return ((Fixture *)context)->current.target;
}

static int send(void *, void *);
static int finish(void *context)
{
    Fixture *f = (Fixture *)context;
    ++f->finished;
    return 0;
}

static int allowed(void *context, void *handler)
{
    return *(int *)handler != ((Fixture *)context)->blocked;
}

static int discard(void *context)
{
    Fixture *f = (Fixture *)context;
    if (f->current.group)
    {
        release_group(f, f->current.group);
        f->current.group = NULL;
    }
    return f->discard_error;
}

static const MMCommandRoute route = {prepare, target, send, finish, allowed, discard};

static int send(void *context, void *handler)
{
    Fixture *f = (Fixture *)context;
    int number = *(int *)handler;
    CHECK(f->count < (int)(sizeof(f->trace) / sizeof(f->trace[0])));
    f->trace[f->count++] = number;
    if (f->fail_send)
        return -7;
    if (number == 1)
    {
        CHECK(!mm_commands_route(&f->dispatch, f, &route));
        mm_commands_remove_filter(&f->dispatch, handler, 0);
        CHECK(mm_commands_add_filter(&f->dispatch, &f->handlers[1], 0, MM_COMMAND_ALL));
        f->current.target = 0;
    }
    return number == 4;
}

static int enable(void *context, void *handler, MMU32 *flags)
{
    Fixture *f = (Fixture *)context;
    int number = *(int *)handler;
    CHECK(f->count < (int)(sizeof(f->trace) / sizeof(f->trace[0])));
    CHECK(*flags == 0);
    f->trace[f->count++] = number;
    *flags = 8;
    return number == 4;
}

typedef struct MapEntry
{
    MMCommandBinding binding;
    unsigned char tag[7];
} MapEntry;

static int has_default(const void *entry)
{
    return ((const MapEntry *)entry)->tag[0] != 0;
}

static void test_map(void)
{
    static const MapEntry base[] = {{{19, MM_COMMAND_ALL}, {1}}, {{29, MM_COMMAND_ALL}, {2}},
                                    {{0, MM_COMMAND_ALL}, {3}}};
    static const MapEntry derived[] = {{{19, MM_COMMAND_SELF}, {4}}, {{29, MM_COMMAND_ALL}, {0}},
                                       {{0, MM_COMMAND_UNTARGETED}, {5}}};
    static const MapEntry empty_default[] = {{{0, MM_COMMAND_ALL}, {0}}};
    static const MMCommandMap base_map = {NULL, base, sizeof(*base)};
    static const MMCommandMap derived_map = {&base_map, derived, sizeof(*derived)};
    static const MMCommandMap empty_map = {&derived_map, empty_default, sizeof(*empty_default)};
    CHECK(mm_command_map_find(&empty_map, 19, MM_COMMAND_OTHER, has_default) == &base[0]);
    CHECK(mm_command_map_find(&empty_map, 19, MM_COMMAND_SELF, has_default) == &derived[0]);
    CHECK(mm_command_map_find(&empty_map, 29, MM_COMMAND_OTHER, has_default) == &derived[1]);
    CHECK(mm_command_map_find(&empty_map, 33, MM_COMMAND_UNTARGETED, has_default) == &derived[2]);
    CHECK(mm_command_map_find(&empty_map, 33, MM_COMMAND_SELF, has_default) == &base[2]);
    CHECK(mm_command_map_find(&empty_map, 33, 0, has_default) == NULL);
    CHECK(mm_command_binding_enable(&derived[1].binding, 0, 1) == MM_COMMAND_ENABLE_NONE);
    CHECK(mm_command_binding_enable(&derived[0].binding, 1, 0) == MM_COMMAND_ENABLE_EXPLICIT);
    CHECK(mm_command_binding_enable(&derived[2].binding, 1, 0) == MM_COMMAND_ENABLE_NONE);
    CHECK(mm_command_binding_enable(&base[2].binding, 1, 1) == MM_COMMAND_ENABLE_CALLBACK);
}

typedef struct IdProbe
{
    MMI32 occupied, ids[8];
    int count, error;
} IdProbe;

static int id_in_use(void *context, MMI32 id)
{
    IdProbe *probe = (IdProbe *)context;
    CHECK(probe->count < (int)(sizeof(probe->ids) / sizeof(probe->ids[0])));
    probe->ids[probe->count++] = id;
    return probe->error ? probe->error : id == probe->occupied;
}

static void test_ids(void)
{
    IdProbe probe = {0};
    MMU32 last = 0;
    MMI32 first = 77;
    CHECK(!mm_command_id_allocate(&last, 0, &probe, id_in_use, &first));
    CHECK(!last && first == 77 && !probe.count);

    probe.occupied = -2147483646L;
    CHECK(mm_command_id_allocate(&last, 2, &probe, id_in_use, &first) == 1);
    CHECK(first == -2147483645L && last == 0x80000004UL && probe.count == 4);
    CHECK(probe.ids[0] == -2147483647L && probe.ids[1] == probe.occupied);
    CHECK(probe.ids[2] == first && probe.ids[3] == first + 1);

    last = 0xfffffffeUL;
    probe.occupied = 0;
    probe.count = 0;
    CHECK(mm_command_id_allocate(&last, 2, &probe, id_in_use, &first) == 1);
    CHECK(first == -2147483647L && last == 0x80000002UL && probe.count == 3);
    CHECK(probe.ids[0] == -1 && probe.ids[1] == first && probe.ids[2] == first + 1);

    probe.error = -17;
    first = 77;
    CHECK(mm_command_id_allocate(&last, 1, &probe, id_in_use, &first) == -17);
    CHECK(probe.count == 4 && last == 0x80000003UL && first == 77);
    CHECK(mm_command_id_allocate(&last, 1, NULL, NULL, &first) == 1 && first == -2147483644L);
}

typedef struct Node
{
    struct Node *parent;
} Node;

static void *parent(void *object)
{
    return ((Node *)object)->parent;
}

static void test_modal_tree(void)
{
    Node root = {0}, modal = {0}, child = {0}, sibling = {0};
    modal.parent = sibling.parent = &root;
    child.parent = &modal;
    CHECK(mm_command_modal_allows(NULL, &sibling, parent));
    CHECK(mm_command_modal_allows(&modal, NULL, parent));
    CHECK(mm_command_modal_allows(&modal, &modal, parent));
    CHECK(mm_command_modal_allows(&modal, &child, parent));
    CHECK(!mm_command_modal_allows(&modal, &root, parent));
    CHECK(!mm_command_modal_allows(&modal, &sibling, parent));
}

typedef struct ModalFixture
{
    MMAppModalFrame live;
    MMU32 clock;
    int references, filters, release_clock, fail_clock, fail_scale;
} ModalFixture;

static void modal_snapshot(void *context, MMAppModalFrame *frame)
{
    *frame = ((ModalFixture *)context)->live;
    frame->scale = *(MMU32 *)frame->clock;
}

static int modal_acquire(void *context, void *requested, void **out)
{
    ++((ModalFixture *)context)->references;
    *out = requested;
    return 1;
}

static int modal_clock(void *context, void **out)
{
    ModalFixture *fixture = (ModalFixture *)context;
    if (fixture->fail_clock)
        return 0;
    *out = &fixture->clock;
    return 1;
}

static int modal_register(void *context, void *commands)
{
    (void)commands;
    ++((ModalFixture *)context)->filters;
    return 1;
}

static int modal_unregister(void *context, void *commands)
{
    (void)commands;
    --((ModalFixture *)context)->filters;
    return 1;
}

static int modal_suspend(void *context, void *commands, int suspended)
{
    (void)context;
    (void)commands;
    (void)suspended;
    return 1;
}

static int modal_scale(void *context, void *clock, MMU32 scale)
{
    ModalFixture *fixture = (ModalFixture *)context;
    if (fixture->fail_scale)
        return -7;
    *(MMU32 *)clock = scale;
    return 1;
}

static void modal_set_commands(void *context, void *commands)
{
    ((ModalFixture *)context)->live.commands = commands;
}

static void modal_set_clock(void *context, void *clock)
{
    ((ModalFixture *)context)->live.clock = clock;
}

static int modal_release_commands(void *context, void *commands)
{
    (void)commands;
    --((ModalFixture *)context)->references;
    return 1;
}

static int modal_release_clock(void *context, void *clock)
{
    CHECK(clock == &((ModalFixture *)context)->clock);
    ++((ModalFixture *)context)->release_clock;
    return 1;
}

static void test_modal_rollback(void)
{
    static const MMAppModalServices services = {
        modal_snapshot, modal_acquire, modal_clock, modal_register, modal_unregister,
        modal_suspend, modal_scale, modal_set_commands, modal_set_clock,
        modal_release_commands, modal_release_clock
    };
    Fixture memory = {0};
    MMStorageAllocator allocator = {0, resize, free_buffer};
    ModalFixture host = {0};
    MMAppModal modal;
    MMAppModalFrame saved;
    MMU32 root_clock = 90;
    int root, supplied;

    host.live.commands = &root;
    host.live.clock = &root_clock;
    allocator.context = &memory;
    CHECK(mm_app_modal_init(&modal, &allocator, 1));
    CHECK(mm_app_modal_begin_long_operation(&modal));
    CHECK(!mm_app_modal_begin_long_operation(&modal));
    CHECK(!mm_app_modal_begin_long_operation(&modal));
    memory.refuse_growth = 1;
    CHECK(mm_app_modal_push(&modal, &supplied, &services, &host) == 0);
    CHECK(host.references == 0 && host.filters == 0 && !mm_app_modal_top(&modal, &saved));

    memory.refuse_growth = 0;
    host.fail_clock = 1;
    CHECK(mm_app_modal_push(&modal, &supplied, &services, &host) == 0);
    CHECK(host.references == 0 && host.filters == 0 && host.release_clock == 0);
    CHECK(host.live.commands == &root && host.live.clock == &root_clock);
    CHECK(modal.long_operations == 3 && root_clock == 90 && !mm_app_modal_top(&modal, &saved));

    host.fail_clock = 0;
    host.fail_scale = 1;
    CHECK(mm_app_modal_push(&modal, &supplied, &services, &host) == -7);
    CHECK(host.references == 0 && host.filters == 0 && host.release_clock == 1);
    CHECK(host.live.commands == &root && host.live.clock == &root_clock);
    CHECK(modal.long_operations == 3 && root_clock == 90 && !mm_app_modal_top(&modal, &saved));

    host.fail_scale = 0;
    CHECK(mm_app_modal_push(&modal, &supplied, &services, &host) == 1);
    CHECK(mm_app_modal_top(&modal, &saved) && saved.commands == &root && saved.scale == 90);
    CHECK(host.live.commands == &supplied && host.live.clock == &host.clock);
    CHECK(!mm_app_modal_cursor(&modal, 0, 0).wait && root_clock == 0);
    CHECK(mm_app_modal_begin_long_operation(&modal));
    host.fail_scale = 1;
    CHECK(mm_app_modal_pop(&modal, &services, &host) == -7);
    CHECK(host.references == 0 && host.release_clock == 2);
    CHECK(host.live.commands == &root && host.live.clock == &root_clock);
    CHECK(modal.long_operations == 3 && !mm_app_modal_top(&modal, &saved));

    root_clock = 90;
    host.fail_scale = 0;
    CHECK(mm_app_modal_push(&modal, &supplied, &services, &host) == 1);
    mm_app_modal_dispose(&modal, &services, &host);
    CHECK(host.references == 0 && host.release_clock == 3);
    CHECK(host.live.commands == &root && host.live.clock == &root_clock);
    CHECK(modal.long_operations == 3 && root_clock == 90);
    CHECK(memory.live_buffers == 0);
}

static void test_long_operation_cursor(void)
{
    MMAppModal modal = {0};
    MMAppCursorSelection selection;
    int normal, wait;

    selection = mm_app_modal_cursor(&modal, &normal, &wait);
    CHECK(!selection.wait && selection.custom == &normal);
    selection = mm_app_modal_cursor(&modal, 0, &wait);
    CHECK(!selection.wait && !selection.custom);
    CHECK(!mm_app_modal_end_long_operation(&modal, 0));

    CHECK(mm_app_modal_begin_long_operation(&modal));
    selection = mm_app_modal_cursor(&modal, &normal, &wait);
    CHECK(selection.wait && selection.custom == &wait);
    selection = mm_app_modal_cursor(&modal, &normal, 0);
    CHECK(selection.wait && !selection.custom);
    CHECK(!mm_app_modal_begin_long_operation(&modal));
    CHECK(!mm_app_modal_end_long_operation(&modal, 0));
    CHECK(mm_app_modal_cursor(&modal, 0, 0).wait);
    CHECK(mm_app_modal_end_long_operation(&modal, 0));
    CHECK(!mm_app_modal_cursor(&modal, 0, 0).wait);

    CHECK(mm_app_modal_begin_long_operation(&modal));
    CHECK(!mm_app_modal_begin_long_operation(&modal));
    CHECK(mm_app_modal_end_long_operation(&modal, 1));
    CHECK(!mm_app_modal_end_long_operation(&modal, 1));
    CHECK(!mm_app_modal_cursor(&modal, 0, 0).wait);
}

int main(void)
{
    Fixture f = {0};
    MMStorageAllocator allocator = {0, resize, free_buffer};
    MMCommandEnable query = {target, enable, allowed};
    MMQueuedCommand command = {0}, removed;
    MMU32 flags;
    int first_group = 1, second_group = 2, dispatch_group = 3, close_group = 4;

    test_map();
    test_ids();
    test_modal_tree();
    test_modal_rollback();
    test_long_operation_cursor();
    allocator.context = &f;
    CHECK(mm_commands_init(&f.dispatch, &allocator, 1));
    f.refuse_growth = 1;
    CHECK(!mm_commands_reserve(&f.dispatch, 1, 1));
    CHECK(!mm_commands_insert(&f.dispatch, &command, 0));
    CHECK(!mm_commands_add_filter(&f.dispatch, &f.handlers[0], 0, MM_COMMAND_ALL));
    CHECK(mm_commands_take_key(&f.dispatch, 2, &removed) == 0);
    f.refuse_growth = 0;

    f.handlers[0] = 1;
    f.handlers[1] = 2;
    f.handlers[2] = 3;
    f.handlers[3] = 4;
    CHECK(mm_commands_add_filter(&f.dispatch, &f.handlers[0], 0, MM_COMMAND_ALL));
    CHECK(mm_commands_add_filter(&f.dispatch, &f.handlers[2], 10, MM_COMMAND_OTHER));
    CHECK(mm_commands_add_filter(&f.dispatch, &f.handlers[3], 10, MM_COMMAND_UNTARGETED));
    command.id = 1;
    command.group = &first_group;
    command.target = &f.handlers[2];
    CHECK(mm_commands_insert(&f.dispatch, &command, 0));
    command.group = &second_group;
    CHECK(mm_commands_insert(&f.dispatch, &command, 0));
    command.id = 2;
    command.group = &dispatch_group;
    CHECK(mm_commands_insert(&f.dispatch, &command, 1));
    CHECK(mm_commands_take_key(&f.dispatch, 3, &removed) == -1);
    CHECK(mm_commands_route(&f.dispatch, &f, &route) == 1);
    CHECK(f.count == 2 && f.trace[0] == 1 && f.trace[1] == 4);
    CHECK(f.finished == 1 && f.released == 3);

    CHECK(mm_commands_contains(&f.dispatch, 1));
    CHECK(mm_commands_flush(&f.dispatch, 1, &f, release_group) == 0);
    CHECK(f.released == 312 && !mm_commands_contains(&f.dispatch, 1));
    f.count = 0;
    CHECK(mm_commands_enable(&f.dispatch, &f, &query, &flags) == 1 && flags == 8);
    CHECK(f.count == 2 && f.trace[0] == 2 && f.trace[1] == 4);
    f.blocked = 4;
    CHECK(mm_commands_enable(&f.dispatch, &f, &query, &flags) == 0 && flags == 0);
    CHECK(f.count == 4 && f.trace[2] == 2 && f.trace[3] == 3);
    f.blocked = 0;

    command.group = 0;
    CHECK(mm_commands_insert(&f.dispatch, &command, 0));
    CHECK(mm_commands_take_key(&f.dispatch, 2, &removed) == 1 && removed.id == 2);
    command.group = &first_group;
    CHECK(mm_commands_insert(&f.dispatch, &command, 0));
    f.fail_send = 1;
    f.discard_error = -9;
    CHECK(mm_commands_route(&f.dispatch, &f, &route) == -7);
    CHECK(f.finished == 1 && !f.dispatch.dispatching && f.released == 3121 && !f.current.group);
    CHECK(mm_commands_route(&f.dispatch, &f, &route) == 0);
    CHECK(mm_commands_insert(&f.dispatch, &command, 0));
    CHECK(mm_commands_bury(&f.dispatch, &f.handlers[2], &f, release_group) == 0);
    CHECK(f.released == 31211 && f.dispatch.filters.count == 2);
    command.target = 0;
    command.group = &close_group;
    CHECK(mm_commands_insert(&f.dispatch, &command, 0));
    CHECK(mm_commands_dispose(&f.dispatch, &f, release_group) == 0);
    CHECK(f.released == 312114 && f.live_buffers == 0);
    return EXIT_SUCCESS;
}
