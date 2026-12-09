#include "mm/script_resource.h"
#include "mm/script_compile.h"
#include "mm/script_kidspace.h"
#include "mm/chunky_assembly.h"
#include "mm/chunky_collection.h"
#include "mm/chunky_decompile.h"
#include "mm/chunky_listing.h"
#include "mm/collections.h"
#include "mm/file_owner.h"
#include "mm/filename_owned.h"
#include "mm/masked_bitmap.h"
#include "mm/script_runtime.h"
#include "mm/script_opcodes.h"
#include "mm/script_strings.h"
#include "mm/script_vm.h"
#include "mm/studio_resource.h"
#include "mm/text.h"
#include "mm/wide.h"
#include "engine_resource_block_fixture.h"
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "script resource check failed at %d\n", __LINE__); exit(1); } } while (0)
#define SCPT 0x53435054UL
#define GSTX 0x47535458UL

#define LITERAL_START 64

typedef struct Host
{
    ResourceTestBlock block;
    MMScriptHost host;
    MMStorageAllocator allocator;
    MMChunkPayloadServices payloads;
    MMResourceCache cache;
    unsigned char file[128];
    int collections_live, packed, decode_fail, child, missing, fail_create;
    int decodes, root_lookups, child_lookups, invalidations;
    MMU32 decoded_bytes, literal_bytes;
} Host;

static void *allocate_collection(void *, void *, MMU32, MMU32, int);
static void release_collection(void *, void *, MMU32);

static int read_file(void *v, void *file, MMU32 off, void *out, size_t n)
{
    Host *h = v;
    CHECK(file == v && off <= sizeof(h->file) && n <= sizeof(h->file) - off);
    memcpy(out, h->file + off, n);
    return 1;
}
static int write_file(void *v, void *file, MMU32 off, const void *in, size_t n)
{
    (void)v; (void)file; (void)off; (void)in; (void)n;
    return 0;
}
static int locate(void *v, MMU32 type, MMU32 number, MMBlockFile *out, int *packed)
{
    Host *h = v;
    out->file = v;
    if (type == SCPT && number == 7)
    {
        ++h->root_lookups;
        out->offset = 0;
        out->length = h->packed ? 15 : h->decoded_bytes;
        *packed = h->packed;
        return 1;
    }
    CHECK(type == GSTX && number == 3);
    ++h->child_lookups;
    out->offset = LITERAL_START;
    out->length = h->literal_bytes;
    *packed = 0;
    return !h->missing;
}
static int entry(void *v, MMU32 row, MMChunkEntry *out)
{
    Host *h = v;
    memset(out, 0, sizeof(*out));
    out->type = row ? SCPT : GSTX;
    out->number = row ? 7 : 3;
    out->child_count = row && h->child;
    return row < 2;
}
static int child(void *v, MMU32 parent, MMU32 row, MMChunkChild *out)
{
    Host *h = v;
    CHECK(parent == 1 && row == 0);
    out->type = h->child == 2 ? GSTX + 1 : GSTX;
    out->number = 3;
    out->slot = 0;
    return 1;
}
static MMChunkAccess chunks(void *v)
{
    MMChunkAccess access;
    access.context = v;
    access.count = 2;
    access.entry = entry;
    access.child = child;
    return access;
}
static int decode(void *v, void **handle)
{
    Host *h = v;
    CHECK(resource_handle_size(NULL, *handle) == 15);
    ++h->decodes;
    if (h->decode_fail)
        return 0;
    resource_block_decode(handle, h->file, h->decoded_bytes);
    return 1;
}
static void invalidate(void *v, void *out, size_t n)
{
    Host *h = v;
    CHECK(out && n);
    ++h->invalidations;
}
static void init(Host *h)
{
    memset(h, 0, sizeof(*h));
    resource_block_init(&h->block, h, read_file, write_file);
    h->allocator.context = h;
    h->allocator.resize = allocate_collection;
    h->allocator.release = release_collection;
    h->host.context = h;
    h->host.decode = decode;
    h->host.objects = &h->allocator;
    h->host.encoding = MM_TEXT_WINDOWS;
    h->host.unit_bytes = 1;
    h->host.invalidate = invalidate;
    h->payloads.files = h->block.owner.files;
    h->payloads.handles = h->block.owner.handles;
    h->payloads.locate = locate;
    h->payloads.decode = decode;
    h->payloads.decode_context = h;
    h->cache.file = h;
    h->cache.services.live_chunks = chunks;
    h->cache.services.locate = locate;
    h->cache.services.block_files = h->payloads.files;
    h->cache.services.handles = h->payloads.handles;
}
static void root(Host *h)
{
    MMBlockFile file;
    file.file = h;
    file.offset = 0;
    file.length = h->packed ? 15 : h->decoded_bytes;
    CHECK(mm_owned_block_set_file(&h->block.owner, &file, h->packed) == MM_DATA_OK);
}

static void *allocate_collection(void *v, void *old, MMU32 old_bytes, MMU32 bytes, int priority)
{
    Host *h = v;
    CHECK(!old && !old_bytes && priority == MM_STORAGE_NORMAL);
    if (h->fail_create)
        return NULL;
    ++h->collections_live;
    return malloc(bytes);
}

static void release_collection(void *v, void *p, MMU32 bytes)
{
    Host *h = v;
    CHECK(h->collections_live-- > 0 && bytes != 0);
    free(p);
}

static void word(unsigned char *p, MMU32 value, int big)
{
    unsigned i;
    for (i = 0; i < 4; ++i)
        p[big ? 3 - i : i] = (unsigned char)(value >> (8 * i));
}

static void script_wire(Host *h, int big, int bad_width, int empty)
{
    MMCollectionHeader header;
    unsigned char *data;
    memset(&header, 0, sizeof(header));
    header.kind = MM_COLLECTION_ARRAY;
    header.big_endian = big;
    header.system = MM_TEXT_WINDOWS;
    header.width = bad_width ? 8 : 4;
    header.count = 3;
    header.free_count = -1;
    CHECK(mm_collection_layout(&header) == MM_STORAGE_OK);
    CHECK(mm_collection_header_write(&header, h->file, sizeof(h->file)) == MM_STORAGE_OK);
    h->decoded_bytes = header.header_bytes + header.first_bytes;
    data = h->file + header.header_bytes;
    word(data, 0x11223344UL, big);
    word(data + 4, 0xfffffffeUL, big);
    word(data + 8, 0x01234567UL, big);

    header.kind = MM_COLLECTION_STRINGS;
    header.width = 8;
    header.count = empty ? 0 : 1;
    header.bytes = empty ? 0 : 5;
    CHECK(mm_collection_layout(&header) == MM_STORAGE_OK);
    CHECK(mm_collection_header_write(&header, h->file + LITERAL_START, sizeof(h->file) - LITERAL_START) ==
          MM_STORAGE_OK);
    h->literal_bytes = header.header_bytes + header.first_bytes + header.second_bytes;
    if (!empty)
    {
        data = h->file + LITERAL_START + header.header_bytes;
        memcpy(data, "\004text", 5);
        word(data + 5, 0, big);
        memcpy(data + 9, "id!?", 4);
    }
}

static int write_section(void *context, MMU32 offset, const void *bytes, size_t count)
{
    unsigned char *buffer = context;
    memcpy(buffer + offset, bytes, count);
    return 1;
}

static void scripts(void)
{
    Host h;
    MMChunkAccess access;
    MMCompiledScript *script;
    void *out;
    const void *literal;
    unsigned char saved[48];
    MMStorageWriter writer;
    MMU32 count;
    MMI32 bytes;
    int mode;
    for (mode = 0; mode < 8; ++mode)
    {
        int success = mode < 3 || mode == 7;
        init(&h);
        h.child = mode == 2 ? 2 : 1;
        h.packed = 1;
        h.missing = mode == 3;
        h.fail_create = mode == 5;
        script_wire(&h, mode % 2 == 0, mode == 4, mode == 7);
        if (mode == 6)
            --h.literal_bytes;
        if (mode == 0)
        {
            access = chunks(&h);
            script = mm_script_resource_archive(&access, &h.payloads, &h, SCPT, 7, &h.host);
            CHECK(h.root_lookups == 1);
        }
        else
        {
            root(&h);
            CHECK(mm_script_resource_fetch(&h.cache, SCPT, 7, &h.block.owner, NULL, &bytes, &h.host));
            CHECK(bytes == 15 && !h.decodes && !h.root_lookups && !h.child_lookups);
            CHECK(mm_script_resource_fetch(&h.cache, SCPT, 7, &h.block.owner, &out, &bytes, &h.host) == success);
            CHECK(bytes == 15 && !h.root_lookups);
            script = out;
        }
        CHECK(h.decodes == 1 && h.child_lookups == (mode != 2 && mode != 4 && mode != 5));
        if (success)
        {
            CHECK(script && h.collections_live == 1 && mm_script_word_count(script) == 3);
            CHECK(mm_script_word(script, 0) == 0x11223344L && mm_script_word(script, 1) == -2 &&
                  mm_script_word(script, 2) == 0x01234567L);
            CHECK(mm_script_has_literals(script) == (mode != 2));
            CHECK(mm_script_literal_count(script) == (MMU32)(mode < 2));
            if (mode < 2)
            {
                CHECK(mm_script_literal(script, 0, &literal, &count) && count == 4 && !memcmp(literal, "text", 4));
                writer.context = saved;
                writer.length = mm_script_section_size(script, 1);
                writer.write_at = write_section;
                CHECK(writer.length == h.literal_bytes && writer.length <= sizeof(saved));
                CHECK(mm_script_write_section(script, 1, &writer) &&
                      !memcmp(saved + writer.length - 4, "id!?", 4));
            }
            else
            {
                CHECK(!mm_script_literal(script, 0, &literal, &count));
                CHECK(mm_script_section_size(script, 1) == (mode == 7 ? h.literal_bytes : 0));
            }
            mm_script_retain(script);
            mm_script_release(script);
            CHECK(h.collections_live == 1);
            mm_script_release(script);
        }
        else
            CHECK(!script);
        CHECK(!h.collections_live && mm_owned_block_clear(&h.block.owner) == MM_DATA_OK);
    }
}

static void collection_wire(Host *h, int registry, int big, int bad_width)
{
    MMCollectionHeader header;
    unsigned char *data;
    memset(&header, 0, sizeof(header));
    header.kind = registry ? MM_COLLECTION_STRINGS : MM_COLLECTION_ARRAY;
    header.big_endian = big;
    header.system = MM_TEXT_WINDOWS;
    header.width = registry != bad_width ? 8 : 4;
    header.count = 2;
    header.bytes = registry ? 8 : 0;
    header.free_count = -1;
    CHECK(mm_collection_layout(&header) == MM_STORAGE_OK);
    CHECK(mm_collection_header_write(&header, h->file, sizeof(h->file)) == MM_STORAGE_OK);
    h->decoded_bytes = header.header_bytes + header.first_bytes + header.second_bytes;
    data = h->file + header.header_bytes;
    if (registry)
    {
        memcpy(data, "\003cat\003dog", 8);
        word(data + 8, 0, big);
        word(data + 12, 73, big);
        word(data + 16, 4, big);
        word(data + 20, 0xffffffefUL, big);
    }
    else
        memcpy(data, "abcdefgh", 8);
}

typedef struct MergeTrace
{
    int calls, wide;
} MergeTrace;

static int put_string(void *context, MMI32 id, const void *text, MMU32 count)
{
    MergeTrace *trace = context;
    const char *expected = trace->calls ? "cat" : "dog";
    unsigned short wide[3];
    CHECK(count == 3 && trace->calls < 2 && id == (trace->calls ? 73 : -17));
    if (trace->wide)
    {
        memcpy(wide, text, sizeof(wide));
        CHECK(wide[0] == expected[0] && wide[1] == expected[1] && wide[2] == expected[2]);
    }
    else
        CHECK(!memcmp(text, expected, 3));
    return trace->calls++ != 0;
}

static size_t widen(void *context, const void *text, size_t bytes, int encoding, void *out, size_t capacity)
{
    const unsigned char *source = text;
    unsigned short *target = out;
    size_t i;
    (void)context;
    CHECK(encoding == MM_TEXT_WINDOWS && bytes <= capacity);
    for (i = 0; i < bytes; ++i)
        target[i] = source[i];
    return bytes;
}

static void collections(void)
{
    Host h;
    void *out;
    MMI32 bytes;
    int registry, big, mode, success;
    MergeTrace trace;
    MMU32 count;
    for (registry = 0; registry <= 1; ++registry)
        for (big = 0; big <= 1; ++big)
            for (mode = 0; mode < (registry ? 6 : 5); ++mode)
            {
                init(&h);
                h.packed = 1;
                success = mode == 0 || mode == 5;
                collection_wire(&h, registry, big, mode == 1);
                h.fail_create = mode == 2;
                h.decode_fail = mode == 3;
                if (mode == 4)
                    --h.decoded_bytes;
                trace.wide = mode == 5;
                h.host.encoding = trace.wide ? MM_TEXT_UTF16_LE : MM_TEXT_WINDOWS;
                h.host.unit_bytes = trace.wide ? 2 : 1;
                h.host.convert = widen;
                root(&h);
                CHECK((registry ? mm_script_registry_fetch(&h.block.owner, NULL, &bytes, &h.host)
                                : mm_script_colors_fetch(&h.block.owner, NULL, &bytes, &h.host)) == 1);
                CHECK(bytes == 15 && !h.decodes);
                out = NULL;
                CHECK((registry ? mm_script_registry_fetch(&h.block.owner, &out, &bytes, &h.host)
                                : mm_script_colors_fetch(&h.block.owner, &out, &bytes, &h.host)) == success);
                if (success)
                {
                    CHECK(out && bytes == (MMI32)h.decoded_bytes && h.collections_live == 1);
                    if (registry)
                    {
                        MMScriptStrings imported;
                        const void *text;
                        MMU32 units;
                        trace.calls = 0;
                        CHECK(!mm_script_registry_merge(out, put_string, &trace) && trace.calls == 2);
                        CHECK(mm_script_strings_init(&imported, h.host.unit_bytes, 0, NULL) == MM_STORAGE_OK);
                        CHECK(mm_script_registry_import(out, &imported));
                        CHECK(mm_script_strings_get(&imported, -17, &text, &units) && units == 3);
                        trace.calls = 0;
                        CHECK(!put_string(&trace, -17, text, units));
                        mm_script_strings_dispose(&imported);
                    }
                    else
                    {
                        const void *rows = mm_script_color_rows(out, &count);
                        CHECK(count == 2 && !memcmp(rows, "abcdefgh", 8));
                    }
                    mm_script_collection_priority(out, 1);
                    mm_script_collection_release(out);
                }
                else
                    CHECK(!out && h.invalidations == (registry && mode == 3 ? 0 : 2));
                CHECK(!h.collections_live);
                CHECK(mm_owned_block_clear(&h.block.owner) == MM_DATA_OK);
            }
}
static void runtime(void)
{
    MMScriptStack stack;
    MMScriptVariables local, object;
    MMI32 values[] = {10, 20, 30, 40, 50, 60};
    MMI32 rotated[] = {10, 20, 60, 30, 40, 50};
    MMI32 reversed[] = {10, 20, 50, 40, 30, 60};
    MMI32 pairs[] = {100, 7, 200, -8, 300, 7};
    MMI32 value;

    CHECK(mm_script_stack_init(&stack, NULL, 1) == MM_STORAGE_OK);
    CHECK(mm_script_stack_pop(&stack, &value) == MM_STORAGE_ARGUMENT);
    CHECK(mm_script_stack_rotate(&stack, 1, -2) == MM_STORAGE_OK);
    CHECK(mm_script_stack_reserve(&stack, 6) == MM_STORAGE_OK);
    CHECK(mm_script_stack_push(&stack, values, 6) == MM_STORAGE_OK);
    CHECK(mm_script_stack_rotate(&stack, 4, -1) == MM_STORAGE_OK);
    CHECK(!memcmp(mm_script_stack_top(&stack, 6), rotated, sizeof(rotated)));
    CHECK(mm_script_stack_reverse(&stack, 4) == MM_STORAGE_OK);
    CHECK(!memcmp(mm_script_stack_top(&stack, 6), reversed, sizeof(reversed)));
    CHECK(mm_storage_lock(&stack.storage, 0) == MM_STORAGE_OK);
    CHECK(mm_script_stack_duplicate(&stack, 6) == MM_STORAGE_LOCKED);
    CHECK(stack.count == 6 && !memcmp(mm_script_stack_top(&stack, 6), reversed, sizeof(reversed)));
    CHECK(mm_storage_unlock(&stack.storage, 0) == MM_STORAGE_OK);
    CHECK(mm_script_stack_duplicate(&stack, 6) == MM_STORAGE_OK);
    CHECK(stack.count == 12 && !memcmp(mm_script_stack_top(&stack, 6), reversed, sizeof(reversed)));
    CHECK(mm_script_stack_drop(&stack, 13) == MM_STORAGE_ARGUMENT);
    CHECK(mm_script_stack_select(&stack, 6, 1) == MM_STORAGE_OK);
    CHECK(mm_script_stack_pop(&stack, &value) == MM_STORAGE_OK && value == 30);
    CHECK(!memcmp(mm_script_stack_top(&stack, 6), reversed, sizeof(reversed)));
    CHECK(mm_script_stack_drop(&stack, 6) == MM_STORAGE_OK);
    CHECK(mm_script_stack_push(&stack, pairs, 6) == MM_STORAGE_OK);
    CHECK(mm_script_stack_match(&stack, 0x7fffffff, 7, 41) == MM_STORAGE_ARGUMENT);
    CHECK(mm_script_stack_match(&stack, 3, 7, 41) == MM_STORAGE_OK);
    CHECK(mm_script_stack_pop(&stack, &value) == MM_STORAGE_OK && value == 300);
    CHECK(mm_script_stack_push(&stack, pairs, 6) == MM_STORAGE_OK);
    CHECK(mm_script_stack_match(&stack, 3, 6, 41) == MM_STORAGE_OK);
    CHECK(mm_script_stack_pop(&stack, &value) == MM_STORAGE_OK && value == 41);
    mm_script_stack_dispose(&stack);
    CHECK(stack.count == 0 && !stack.storage.buffers[0].data);
    CHECK(mm_script_stack_push(&stack, &value, 1) == MM_STORAGE_OK);
    mm_script_stack_dispose(&stack);

    CHECK(mm_script_variables_init(&local, NULL) == MM_STORAGE_OK);
    CHECK(mm_script_variables_init(&object, NULL) == MM_STORAGE_OK);
    CHECK(mm_script_variables_set(&local, 0xffffffffUL, 0, -2));
    CHECK(mm_script_variables_set(&local, 0, 0xffffffffUL, -3));
    CHECK(mm_script_variables_set(&local, 0, 1, 10));
    CHECK(mm_script_variables_set(&local, 0, 0xffffffffUL, 12));
    CHECK(mm_script_variables_set(&object, 0, 1, 45));
    CHECK(local.count == 3 && object.count == 1);
    CHECK(mm_script_variables_get(&local, 0xffffffffUL, 0, &value) && value == -2);
    CHECK(mm_script_variables_get(&local, 0, 0xffffffffUL, &value) && value == 12);
    CHECK(mm_script_variables_get(&local, 0, 1, &value) && value == 10);
    CHECK(mm_script_variables_get(&object, 0, 1, &value) && value == 45);
    CHECK(!mm_script_variables_get(&object, 0, 0xffffffffUL, &value) && value == 45);
    mm_script_variables_dispose(&local);
    CHECK(!mm_script_variables_get(&local, 0, 1, &value) && value == 45);
    mm_script_variables_dispose(&object);
}

#define VM_IMMEDIATES(n) ((MMU32)(n) << 16)
#define VM_VARIABLE(op) (((MMU32)(op) << 24) | VM_IMMEDIATES(1) | 0xabcdUL)
#define VM_VERSION 0x000a000aUL

typedef struct VMScopeFixture
{
    MMScriptVariables object, global, remote;
    unsigned calls;
} VMScopeFixture;

static MMScriptVariables *vm_variables(void *context, int scope, MMI32 object)
{
    VMScopeFixture *fixture = context;
    ++fixture->calls;
    if (scope == MM_SCRIPT_SCOPE_THIS)
        return &fixture->object;
    if (scope == MM_SCRIPT_SCOPE_GLOBAL)
        return &fixture->global;
    CHECK(scope == MM_SCRIPT_SCOPE_REMOTE && object == 123);
    return &fixture->remote;
}

static int attach_versioned_program(Host *host, MMScriptVM *vm, const MMU32 *words, size_t count,
                                    unsigned current, unsigned minimum)
{
    MMCompiledScript *script = mm_script_create(&host->host);
    size_t i;
    int ok;
    CHECK(script);
    for (i = 0; i < count; ++i)
        CHECK(mm_script_add_word(script, mm_signed_word(words[i])));
    ok = mm_script_vm_attach(vm, script, current, minimum, NULL, 0);
    mm_script_release(script);
    return ok;
}

static int attach_program(Host *host, MMScriptVM *vm, const MMU32 *words, size_t count)
{
    return attach_versioned_program(host, vm, words, count, 10, 10);
}

static void execute_scripts(void)
{
    static const MMScriptVMServices services = {vm_variables, NULL, NULL, NULL, NULL, NULL, NULL, NULL};
    static const MMU32 pause[] = {
        VM_VERSION, VM_IMMEDIATES(2), 0xfffffff1UL, 4, kopDiv,
        VM_IMMEDIATES(1) | kopPause, 0x7fffffffUL, kopInc,
        VM_IMMEDIATES(1), 0x80000000UL, kopEq, kopAdd, kopReturn
    };
    static const MMU32 branch[] = {
        VM_VERSION, VM_IMMEDIATES(2), 0xcc000008UL, 1, VM_IMMEDIATES(1) | kopGoNz,
        999, VM_IMMEDIATES(1), 888, VM_IMMEDIATES(1), 42, kopReturn
    };
    static const MMU32 scopes[] = {
        VM_VERSION, VM_IMMEDIATES(2), 0xffffffa8UL, 0xffffffffUL,
        VM_VARIABLE(kopPopLocArray), 9, VM_IMMEDIATES(1), 0xffffffffUL,
        VM_VARIABLE(kopPushLocArray), 9, VM_VARIABLE(kopPopThisVar), 9,
        VM_VARIABLE(kopPushThisVar), 9, VM_VARIABLE(kopPopGlobalVar), 9,
        VM_VARIABLE(kopPushGlobalVar), 9, VM_IMMEDIATES(1), 123,
        VM_VARIABLE(kopPopRemoteVar), 9, VM_IMMEDIATES(1), 123,
        VM_VARIABLE(kopPushRemoteVar), 9, kopReturn
    };
    static const MMU32 short_instruction[] = {VM_VERSION, VM_IMMEDIATES(2), 1};
    static const MMU32 short_variable[] = {VM_VERSION, (MMU32)kopPushLocVar << 24};
    static const MMU32 underflow[] = {VM_VERSION, kopAdd};
    static const MMU32 divide_overflow[] = {VM_VERSION, VM_IMMEDIATES(2), 0x80000000UL, 0xffffffffUL, kopDiv};
    static const MMU32 invalid_label[] = {VM_VERSION, VM_IMMEDIATES(2), 0xc1000001UL, 0, kopGoNz};
    static const MMU32 future[] = {0x000b000bUL, kopExit};
    VMScopeFixture fixture;
    MMScriptVM vm;
    MMI32 value;
    Host host;

    memset(&fixture, 0, sizeof(fixture));
    init(&host);
    CHECK(mm_script_variables_init(&fixture.object, NULL) == MM_STORAGE_OK);
    CHECK(mm_script_variables_init(&fixture.global, NULL) == MM_STORAGE_OK);
    CHECK(mm_script_variables_init(&fixture.remote, NULL) == MM_STORAGE_OK);
    CHECK(mm_script_vm_init(&vm, NULL, 1, NULL, &services, &fixture) == MM_STORAGE_OK);

    CHECK(attach_program(&host, &vm, pause, sizeof(pause) / sizeof(*pause)));
    CHECK(mm_script_vm_resume(&vm) && vm.paused && vm.pc == 7 && vm.stack.count == 2);
    CHECK(mm_script_vm_resume(&vm) && !vm.paused && vm.result == -2);
    mm_script_vm_dispose(&vm);
    CHECK(!host.collections_live && vm.result == -2 && !vm.script);
    CHECK(attach_program(&host, &vm, branch, sizeof(branch) / sizeof(*branch)));
    CHECK(mm_script_vm_resume(&vm) && !vm.paused && vm.result == 42 && vm.stack.count == 0);
    mm_script_vm_dispose(&vm);

    CHECK(attach_program(&host, &vm, scopes, sizeof(scopes) / sizeof(*scopes)));
    CHECK(mm_script_vm_resume(&vm) && !vm.paused && vm.result == -88 && fixture.calls == 6);
    CHECK(mm_script_variables_get(&vm.locals, 0xffffabcdUL, 9, &value) && value == -88);
    mm_script_vm_dispose(&vm);
    CHECK(mm_script_variables_get(&fixture.object, 0xabcd, 9, &value) && value == -88);
    CHECK(mm_script_variables_get(&fixture.global, 0xabcd, 9, &value) && value == -88);
    CHECK(mm_script_variables_get(&fixture.remote, 0xabcd, 9, &value) && value == -88);
    mm_script_variables_dispose(&fixture.object);
    mm_script_variables_dispose(&fixture.global);
    mm_script_variables_dispose(&fixture.remote);

    CHECK(attach_program(&host, &vm, short_instruction, sizeof(short_instruction) / sizeof(*short_instruction)));
    CHECK(!mm_script_vm_resume(&vm) && vm.error == MM_SCRIPT_ERROR_INSTRUCTION && !vm.paused);
    mm_script_vm_dispose(&vm);
    CHECK(attach_program(&host, &vm, short_variable, sizeof(short_variable) / sizeof(*short_variable)));
    CHECK(!mm_script_vm_resume(&vm) && vm.error == MM_SCRIPT_ERROR_VARIABLE);
    mm_script_vm_dispose(&vm);
    CHECK(attach_program(&host, &vm, underflow, sizeof(underflow) / sizeof(*underflow)));
    CHECK(!mm_script_vm_resume(&vm) && vm.error == MM_SCRIPT_ERROR_OPERAND);
    mm_script_vm_dispose(&vm);
    CHECK(attach_program(&host, &vm, divide_overflow, sizeof(divide_overflow) / sizeof(*divide_overflow)));
    CHECK(!mm_script_vm_resume(&vm) && vm.error == MM_SCRIPT_ERROR_OPERAND);
    mm_script_vm_dispose(&vm);
    CHECK(attach_program(&host, &vm, invalid_label, sizeof(invalid_label) / sizeof(*invalid_label)));
    CHECK(!mm_script_vm_resume(&vm) && vm.error == MM_SCRIPT_ERROR_OPERAND);
    mm_script_vm_dispose(&vm);
    CHECK(!attach_program(&host, &vm, future, sizeof(future) / sizeof(*future)) &&
          vm.error == MM_SCRIPT_ERROR_VERSION);
    mm_script_vm_dispose(&vm);
    CHECK(!host.collections_live);
}

static void runtime_strings(void)
{
    MMScriptStrings registry;
    const void *text;
    MMU32 count;
    MMI32 id;
    char large[255];

    CHECK(mm_script_strings_init(&registry, 1, 1, NULL) == MM_STORAGE_OK);
    CHECK(mm_script_strings_put(&registry, mm_signed_word(0x80000001UL), "occupied", 8));
    CHECK(mm_script_strings_add(&registry, &id, "literal", 7) && (MMU32)id == 0x80000002UL);
    CHECK(mm_script_strings_put(&registry, 10, "source", 6));
    CHECK(mm_script_strings_put(&registry, 20, "destination", 11));
    CHECK(mm_script_strings_put(&registry, 30, "next", 4));
    CHECK(!mm_script_strings_move(&registry, 10, 15));
    CHECK(mm_script_strings_move(&registry, 20, 20));
    CHECK(mm_script_strings_move(&registry, 10, 20));
    CHECK(mm_script_strings_get(&registry, 10, &text, &count) && count == 6 && !memcmp(text, "source", 6));
    CHECK(mm_script_strings_get(&registry, 20, &text, &count) && count == 4 && !memcmp(text, "next", 4));
    CHECK(!mm_script_strings_get(&registry, 30, &text, &count) && !text && !count);
    CHECK(mm_script_strings_move(&registry, 10, 20));
    CHECK(!mm_script_strings_get(&registry, 20, &text, &count));
    CHECK(mm_script_strings_get(&registry, 10, &text, &count) && count == 6);

    memset(large, 'x', sizeof(large));
    CHECK(mm_storage_lock(&registry.storage, 0) == MM_STORAGE_OK);
    CHECK(!mm_script_strings_add(&registry, &id, large, sizeof(large)) && (MMU32)id == 0x80000003UL);
    CHECK(!mm_script_strings_get(&registry, id, &text, &count));
    CHECK(mm_storage_unlock(&registry.storage, 0) == MM_STORAGE_OK);
    CHECK(mm_script_strings_add(&registry, &id, large, sizeof(large)) && (MMU32)id == 0x80000004UL);
    CHECK(mm_script_strings_get(&registry, id, &text, &count) && count == sizeof(large));
    mm_script_strings_delete(&registry, id);
    CHECK(!mm_script_strings_get(&registry, id, &text, &count));
    mm_script_strings_dispose(&registry);
}

static void execute_string_scripts(void)
{
    static const MMU32 program[] = {
        VM_VERSION, VM_IMMEDIATES(3), 100, 2, 1,
        ((MMU32)kopPushLocVar << 24) | VM_IMMEDIATES(1), 0, kopCopySubStr, kopPop,
        VM_IMMEDIATES(3), 100, 101, 100, kopConcatStrs, kopPop,
        VM_IMMEDIATES(1), 100, kopLenStr, kopSetReturn, kopPause,
        VM_IMMEDIATES(2), 102, 0x80000000UL, kopNumToStr, kopPop,
        VM_IMMEDIATES(3), 9, 7, 102, kopStrToNum, kopReturn
    };
    static const unsigned char narrow[] = {'a', 'b', 'c', 'd'};
    static const unsigned short wide[] = {'a', 'b', 'c', 'd'};
    static const unsigned char suffix[] = {' ', 'x'};
    static const unsigned short wide_suffix[] = {' ', 0x03a9};
    static const unsigned char expected[] = {'b', 'c', ' ', 'x'};
    static const unsigned short wide_expected[] = {'b', 'c', ' ', 0x03a9};
    Host host;
    MMScriptStrings registry;
    MMScriptVM vm;
    MMCompiledScript *script;
    const void *text;
    MMU32 i, count;
    unsigned unit;

    for (unit = 1; unit <= 2; ++unit)
    {
        init(&host);
        host.host.unit_bytes = unit;
        if (unit == 2)
            host.host.encoding = MM_TEXT_UTF16_LE;
        script = mm_script_create(&host.host);
        CHECK(script && mm_script_add_literal(script, unit == 1 ? (const void *)narrow : wide, 4, &i) && !i);
        for (i = 0; i < sizeof(program) / sizeof(*program); ++i)
            CHECK(mm_script_add_word(script, mm_signed_word(program[i])));
        CHECK(mm_script_strings_init(&registry, unit, 1, NULL) == MM_STORAGE_OK);
        CHECK(mm_script_strings_put(&registry, 101, unit == 1 ? (const void *)suffix : wide_suffix, 2));
        CHECK(mm_script_vm_init(&vm, NULL, 1, &registry, NULL, NULL) == MM_STORAGE_OK);
        CHECK(mm_script_vm_attach(&vm, script, 10, 10, NULL, 0));
        mm_script_release(script);
        CHECK(mm_script_strings_get(&registry, mm_signed_word(0x80000001UL), &text, &count) && count == 4);
        CHECK(mm_script_vm_resume(&vm) && vm.paused && vm.result == 4);
        CHECK(mm_script_strings_get(&registry, 100, &text, &count) && count == 4 &&
              !memcmp(text, unit == 1 ? (const void *)expected : wide_expected, 4 * unit));
        CHECK(mm_script_vm_resume(&vm) && !vm.paused && vm.result == mm_signed_word(0x80000000UL));
        mm_script_vm_dispose(&vm);
        CHECK(!mm_script_strings_get(&registry, mm_signed_word(0x80000001UL), &text, &count));
        CHECK(mm_script_strings_get(&registry, 100, &text, &count) && count == 4);
        mm_script_strings_dispose(&registry);
        CHECK(!host.collections_live);
    }
}

typedef struct FixtureAllocator
{
    int fail, speculate;
    int releases;
} FixtureAllocator;

static void *fixture_resize(void *context, void *old, MMU32 old_bytes, MMU32 new_bytes, int priority)
{
    FixtureAllocator *allocator = context;
    (void)old_bytes;
    CHECK(priority == MM_STORAGE_NORMAL || (allocator->speculate && priority == MM_STORAGE_SPEED));
    return allocator->fail ? NULL : realloc(old, new_bytes);
}

static void fixture_release(void *context, void *data, MMU32 bytes)
{
    FixtureAllocator *allocator = context;
    CHECK(bytes > 0);
    ++allocator->releases;
    free(data);
}

static void random_decks(void)
{
    static const MMI32 first[] = {2, 1, 0, 3, 4, 5};
    static const MMI32 second[] = {2, 1, 0, 4, 3, 5};
    static const MMI32 cards[] = {91, -8, 999, 75};
    static const MMI32 custom[] = {-8, 91, 75, 999};
    static const MMI32 repeated[] = {75, 999, 91, -8};
    MMRandom random;
    MMShuffle deck;
    MMStorageAllocator storage;
    FixtureAllocator allocator;
    size_t i;

    CHECK(mm_random_seed_from_ticks(0x12345678UL) == 0x78563412UL);
    random.seed = 0x963a8b66UL;
    CHECK(mm_random_bounded(&random, 0x07ffffffUL) == 4194303 && random.seed == 0x08000001UL);
    random.seed = 0x12345678UL;
    memset(&allocator, 0, sizeof(allocator));
    storage.context = &allocator;
    storage.resize = fixture_resize;
    storage.release = fixture_release;
    CHECK(mm_shuffle_init(&deck, &random, &storage) == MM_STORAGE_OK);
    CHECK(mm_shuffle_next(&deck, 0) == 0 && random.seed == 0x12345678UL);
    for (i = 0; i < sizeof(first) / sizeof(*first); ++i)
        CHECK(mm_shuffle_next(&deck, 6) == first[i]);
    for (i = 0; i < sizeof(second) / sizeof(*second); ++i)
        CHECK(mm_shuffle_next(&deck, 0) == second[i]);
    CHECK(mm_shuffle_set(&deck, 4, cards));
    for (i = 0; i < sizeof(custom) / sizeof(*custom); ++i)
        CHECK(mm_shuffle_next(&deck, 0) == custom[i]);
    for (i = 0; i < sizeof(repeated) / sizeof(*repeated); ++i)
        CHECK(mm_shuffle_next(&deck, 0) == repeated[i]);
    CHECK(mm_shuffle_next(&deck, 4) == 0 && mm_shuffle_next(&deck, 4) == 3 && !deck.custom);
    CHECK(random.seed == 0xabd57425UL);

    allocator.fail = 1;
    random.seed = 0xffeeddccUL;
    CHECK(mm_shuffle_next(&deck, 5) == 0 && random.seed == 99738687);
    CHECK(!deck.count && !deck.storage.buffers[0].data && allocator.releases == 1);
    CHECK(mm_shuffle_next(&deck, 0) == 0 && random.seed == 99738687);
    mm_shuffle_dispose(&deck);
    CHECK(allocator.releases == 1);
}

static void record_scale(void *context, MMU32 scale)
{
    *(MMU32 *)context = scale;
}

static void execute_random_scripts(void)
{
    static const MMU32 prepare[] = {
        VM_VERSION, VM_IMMEDIATES(1), 6, kopShuffle, kopNextCard, kopReturn
    };
    static const MMU32 next[] = {VM_VERSION, kopNextCard, kopReturn};
    static const MMU32 list[] = {
        VM_VERSION, VM_IMMEDIATES(5), 91, 0xfffffff8UL, 999, 75, 4, kopShuffleList, kopNextCard, kopReturn
    };
    static const MMU32 draw[] = {
        VM_VERSION, VM_IMMEDIATES(1), 0x80000000UL, kopScaleTime,
        VM_IMMEDIATES(1), 1000, kopRnd, kopReturn
    };
    static const MMU32 draw_list[] = {
        VM_VERSION, VM_IMMEDIATES(4), 10, 20, 30, 3, kopRndList, kopReturn
    };
    Host host;
    MMScriptVM first, second;
    MMScriptVMServices services;
    MMRandom random, deck_random;
    MMShuffle deck;
    MMU32 clock_scale = 0;

    init(&host);
    random.seed = 0x13579bdfUL;
    deck_random.seed = 0x12345678UL;
    CHECK(mm_shuffle_init(&deck, &deck_random, NULL) == MM_STORAGE_OK);
    memset(&services, 0, sizeof(services));
    services.random = &random;
    services.deck = &deck;
    services.scale_time = record_scale;
    CHECK(mm_script_vm_init(&first, NULL, 1, NULL, &services, &clock_scale) == MM_STORAGE_OK);
    CHECK(mm_script_vm_init(&second, NULL, 1, NULL, &services, &clock_scale) == MM_STORAGE_OK);

    CHECK(attach_program(&host, &first, prepare, sizeof(prepare) / sizeof(*prepare)));
    CHECK(mm_script_vm_resume(&first) && first.result == 2);
    mm_script_vm_dispose(&first);
    CHECK(attach_program(&host, &second, next, sizeof(next) / sizeof(*next)));
    CHECK(mm_script_vm_resume(&second) && second.result == 1);
    mm_script_vm_dispose(&second);
    CHECK(attach_program(&host, &first, list, sizeof(list) / sizeof(*list)));
    CHECK(mm_script_vm_resume(&first) && first.result == 91 && first.stack.count == 4);
    CHECK(!first.stack.storage.buffers[0].locks);
    mm_script_vm_dispose(&first);
    CHECK(attach_program(&host, &second, next, sizeof(next) / sizeof(*next)));
    CHECK(mm_script_vm_resume(&second) && second.result == -8);
    mm_script_vm_dispose(&second);

    CHECK(attach_program(&host, &first, draw, sizeof(draw) / sizeof(*draw)));
    CHECK(mm_script_vm_resume(&first) && first.result == 792 && clock_scale == 0x80000000UL);
    mm_script_vm_dispose(&first);
    CHECK(attach_program(&host, &second, draw_list, sizeof(draw_list) / sizeof(*draw_list)));
    CHECK(mm_script_vm_resume(&second) && second.result == 30 && random.seed == 897371577);
    mm_script_vm_dispose(&second);
    mm_shuffle_dispose(&deck);
    CHECK(!host.collections_live);
}

typedef struct KidObject
{
    MMI32 id;
    MMPixelRect bounds;
    int fixed;
    struct KidObject *parent, *child;
} KidObject;

typedef struct KidFixture
{
    KidObject parent, child;
    MMQueuedCommand command;
    MMI32 params[2], count;
    MMU32 script;
    int by_number, runs, run_status;
    int cells, missing, argument_failures, run_failures;
} KidFixture;

static void *kid_find(void *context, MMI32 id)
{
    KidFixture *fixture = context;
    return id == 1 ? &fixture->parent : id == 2 ? &fixture->child : NULL;
}

static MMI32 kid_id(void *context, void *object)
{
    (void)context;
    return ((KidObject *)object)->id;
}

static void *kid_relative(void *context, void *object, int relation)
{
    KidObject *gob = object;
    (void)context;
    return relation == MM_KIDSPACE_PARENT ? gob->parent :
           relation == MM_KIDSPACE_FIRST_CHILD ? gob->child : NULL;
}

static int kid_rect(void *context, void *object, int mode, MMPixelRect *out)
{
    KidObject *gob = object;
    (void)context;
    if (mode == MM_KIDSPACE_MOVABLE_RECT && gob->fixed)
        return 0;
    *out = gob->bounds;
    if (mode == MM_KIDSPACE_LOCAL_RECT)
    {
        out->right -= out->left;
        out->bottom -= out->top;
        out->left = out->top = 0;
    }
    return 1;
}

static void kid_set_rect(void *context, void *object, const MMPixelRect *in)
{
    (void)context;
    ((KidObject *)object)->bounds = *in;
}

static int kid_point(void *context, void *object, int mode, MMPixelPoint *out)
{
    KidObject *gob = object;
    (void)context;
    if (mode == MM_KIDSPACE_MOUSE)
    {
        out->x = -7;
        out->y = 6;
    }
    else if (!gob->parent)
        return 0;
    else
    {
        out->x = 3;
        out->y = 4;
        if (mode == MM_KIDSPACE_PARENT_REGISTRATION)
        {
            out->x += gob->bounds.left;
            out->y += gob->bounds.top;
        }
    }
    return 1;
}

static void kid_enqueue(void *context, const MMQueuedCommand *command)
{
    ((KidFixture *)context)->command = *command;
}

static int kid_run(void *context, void *object, MMU32 script, int by_number, void *params,
                   MMI32 count, MMI32 *out)
{
    KidFixture *fixture = context;
    CHECK(object == &fixture->child && (count == 0 || count == 2));
    ++fixture->runs;
    fixture->script = script;
    fixture->by_number = by_number;
    fixture->count = count;
    if (params)
        memcpy(fixture->params, params, sizeof(fixture->params));
    else
        CHECK(count == 0);
    *out = 73;
    return fixture->run_status;
}

static void kid_cell(void *context, void *object, MMU32 child, unsigned flags, MMU32 tag,
                     MMI32 dx, MMI32 dy, MMU32 delay)
{
    KidFixture *fixture = context;
    CHECK(object == &fixture->child && child == 0x80000000UL && dx == 5 && dy == -2 && delay == 9);
    CHECK(flags == MM_KIDSPACE_REP_SKIP_ANIMATION && !tag);
    ++fixture->cells;
}

static void kid_notice(void *context, int reason, unsigned opcode, MMI32 id, MMU32 script)
{
    KidFixture *fixture = context;
    if (reason == MM_KIDSPACE_MISSING_OBJECT)
    {
        CHECK((opcode == kopResizeGob && id == 1) || (opcode == kopRunScriptGob && id == 99));
        ++fixture->missing;
    }
    else
    {
        CHECK(opcode == kopRunScriptCnoThis && id == 2 && script == 701);
        if (reason == MM_KIDSPACE_ARGUMENT_ALLOCATION)
            ++fixture->argument_failures;
        else if (reason == MM_KIDSPACE_NESTED_FAILURE)
            ++fixture->run_failures;
    }
}

static void execute_kidspace_scripts(void)
{
    static const MMKidspaceScriptServices services = {
        kid_find, kid_id, kid_relative, NULL, kid_rect, kid_set_rect, kid_point,
        kid_find, kid_enqueue, kid_run, kid_cell, kid_notice, NULL, NULL, NULL, NULL, NULL, NULL
    };
    static const MMU32 geometry[] = {
        0x101d101dUL, VM_IMMEDIATES(3), 21, 22, 1, kopResizeGob,
        VM_IMMEDIATES(3), 70, 60, 2, kopMoveAbsGob,
        VM_IMMEDIATES(2), 0xfffffffcUL, 10, kopMoveRelThis,
        VM_IMMEDIATES(2), 12, 0xfffffffdUL, kopResizeThis,
        VM_IMMEDIATES(1), 1, kopXGob, kopWidthThis, kopAdd, kopHeightThis, kopAdd, kopGidParThis, kopAdd,
        VM_IMMEDIATES(2), 1, 2, kopFIsDescendent, kopAdd,
        VM_IMMEDIATES(1), 1, kopGidChild, kopAdd, kopYMouseThis, kopAdd, kopReturn
    };
    static const MMU32 command[] = {
        0x101d101dUL, VM_IMMEDIATES(6), 44, 33, 0xffffffeaUL, 11, 2, 900, kopEnqueueCid, kopExit
    };
    static const MMU32 invoke[] = {
        0x101d101dUL, VM_IMMEDIATES(4), 311, 0xffffff99UL, 701, 2, kopRunScriptCnoThis, kopReturn
    };
    static const MMU32 missing[] = {
        0x101d101dUL, VM_IMMEDIATES(3), 701, 99, 0, kopRunScriptGob, kopReturn
    };
    static const MMU32 animation[] = {
        0x101d101dUL, VM_IMMEDIATES(4), 9, 0xfffffffeUL, 5, 0x80000000UL, VM_IMMEDIATES(1) | kopCell, 17, kopReturn
    };
    static const MMPixelRect parent = {10, 20, 110, 220}, child = {20, 30, 50, 70};
    const unsigned current = 0x101d, minimum = 0x1015;
    Host host;
    MMScriptVM vm;
    KidFixture fixture;
    FixtureAllocator failure;
    MMStorageAllocator allocator;

    init(&host);
    memset(&fixture, 0, sizeof(fixture));
    memset(&failure, 0, sizeof(failure));
    fixture.parent.id = 1;
    fixture.parent.bounds = parent;
    fixture.parent.fixed = 1;
    fixture.parent.child = &fixture.child;
    fixture.child.id = 2;
    fixture.child.bounds = child;
    fixture.child.parent = &fixture.parent;
    fixture.run_status = 1;
    allocator.context = &failure;
    allocator.resize = fixture_resize;
    allocator.release = fixture_release;
    CHECK(mm_script_vm_init(&vm, &allocator, 1, NULL, NULL, &fixture) == MM_STORAGE_OK);
    vm.kidspace = &services;
    vm.this_object = 2;

    CHECK(attach_versioned_program(&host, &vm, geometry, sizeof(geometry) / sizeof(*geometry), current, minimum));
    CHECK(mm_script_vm_resume(&vm) && vm.result == 32 && fixture.missing == 1);
    CHECK(fixture.child.bounds.left == 67 && fixture.child.bounds.top == 62 &&
          fixture.child.bounds.right == 67 && fixture.child.bounds.bottom == 74);
    CHECK(fixture.parent.bounds.right == 110 && fixture.parent.bounds.bottom == 220);
    mm_script_vm_dispose(&vm);

    CHECK(attach_versioned_program(&host, &vm, command, sizeof(command) / sizeof(*command), current, minimum));
    CHECK(mm_script_vm_resume(&vm) && fixture.command.id == 900 && fixture.command.target == &fixture.child);
    CHECK(!fixture.command.group && fixture.command.arguments[0] == 11 && fixture.command.arguments[1] == -22 &&
          fixture.command.arguments[2] == 33 && fixture.command.arguments[3] == 44);
    mm_script_vm_dispose(&vm);

    CHECK(attach_versioned_program(&host, &vm, invoke, sizeof(invoke) / sizeof(*invoke), current, minimum));
    CHECK(mm_script_vm_resume(&vm) && vm.result == 73 && fixture.runs == 1 && fixture.count == 2);
    CHECK(fixture.params[0] == -103 && fixture.params[1] == 311 && fixture.by_number && fixture.script == 701);
    mm_script_vm_dispose(&vm);
    CHECK(attach_versioned_program(&host, &vm, invoke, sizeof(invoke) / sizeof(*invoke), current, minimum));
    failure.fail = 1;
    fixture.run_status = 0;
    CHECK(mm_script_vm_resume(&vm) && vm.result == 0 && fixture.runs == 2 && !fixture.count);
    CHECK(fixture.argument_failures == 1 && fixture.run_failures == 1);
    failure.fail = 0;
    mm_script_vm_dispose(&vm);
    CHECK(attach_versioned_program(&host, &vm, missing, sizeof(missing) / sizeof(*missing), current, minimum));
    CHECK(mm_script_vm_resume(&vm) && vm.result == 0 && fixture.runs == 2 && fixture.missing == 2);
    mm_script_vm_dispose(&vm);

    CHECK(attach_versioned_program(&host, &vm, animation, sizeof(animation) / sizeof(*animation), current, minimum));
    CHECK(mm_script_vm_resume(&vm) && vm.paused && fixture.cells == 1 && vm.stack.count == 1);
    CHECK(mm_script_vm_resume(&vm) && !vm.paused && fixture.cells == 1 && vm.result == 17);
    mm_script_vm_dispose(&vm);
    CHECK(!host.collections_live);
}

typedef struct TimedKidspace
{
    MMAlarmClock clock;
    int references, starts, stops, retained, missing_clock, failed_alarm;
    int current_gob, other_gob, mixer, attached_plays, global_plays, mouse_plays, fallbacks;
    unsigned operations;
    MMI32 volume;
} TimedKidspace;

static void *timed_find(void *context, MMI32 id)
{
    TimedKidspace *fixture = context;
    return id == 2 ? &fixture->current_gob : id == 1 ? &fixture->other_gob : NULL;
}

static MMI32 timed_unique(void *context)
{
    (void)context;
    return 77;
}

static MMAlarmClock *timed_clock(void *context, MMI32 id)
{
    TimedKidspace *fixture = context;
    return fixture->references && fixture->clock.id == id ? &fixture->clock : NULL;
}

static int timed_create(void *context, MMI32 id)
{
    TimedKidspace *fixture = context;
    CHECK(!fixture->references && id == 77);
    fixture->references = 1;
    return mm_alarm_clock_init(&fixture->clock, fixture, id, 0, NULL, 1);
}

static void timed_retain(void *context, MMAlarmClock *clock)
{
    TimedKidspace *fixture = context;
    CHECK(clock == &fixture->clock);
    ++fixture->references;
}

static void timed_release(void *context, MMAlarmClock *clock)
{
    TimedKidspace *fixture = context;
    CHECK(clock == &fixture->clock && fixture->references > 0);
    if (!--fixture->references)
        CHECK(mm_alarm_clock_dispose(clock));
}

static int timed_now(void *context, MMU32 *milliseconds)
{
    (void)context;
    *milliseconds = 43;
    return 1;
}

static void timed_start(void *context, MMAlarmClock *clock, MMU32 time)
{
    TimedKidspace *fixture = context;
    static const MMClockServices services = {NULL, timed_now, NULL};
    CHECK(clock == &fixture->clock && mm_alarm_clock_start(clock, time, &services));
    ++fixture->starts;
}

static void timed_stop(void *context, MMAlarmClock *clock)
{
    TimedKidspace *fixture = context;
    CHECK(clock == &fixture->clock);
    ++fixture->stops;
}

static int timed_alarm(void *context, MMAlarmClock *clock, void *target, MMI32 delay, MMI32 script)
{
    TimedKidspace *fixture = context;
    CHECK(clock == &fixture->clock);
    return mm_alarm_clock_schedule(clock, delay, target, script, 0, 0);
}

static int timed_sound_object(void *context, void *object)
{
    return object == &((TimedKidspace *)context)->current_gob;
}

static MMI32 timed_play(void *context, void *object, const MMSoundPlay *play)
{
    TimedKidspace *fixture = context;
    CHECK(play->type == 0x57415645UL && play->number == 0x80000010UL && play->queue == 5 &&
          play->volume == 2748 && play->plays == 3 && !play->offset && play->priority == -7 &&
          play->sound_class == -8);
    if (object)
    {
        CHECK(object == &fixture->current_gob);
        ++fixture->attached_plays;
        return 81;
    }
    ++fixture->global_plays;
    return fixture->mixer ? 82 : 0;
}

static MMI32 timed_mouse(void *context, void *object, MMU32 type, MMU32 number)
{
    TimedKidspace *fixture = context;
    CHECK(object == &fixture->current_gob && type == 0x4d494453UL && number == 0xffffffffUL);
    ++fixture->mouse_plays;
    return 83;
}

static int timed_control(void *context, int operation, MMI32 first, MMI32 second, MMI32 *out)
{
    TimedKidspace *fixture = context;
    if (!fixture->mixer)
        return 0;
    fixture->operations |= 1U << operation;
    switch (operation)
    {
    case MM_SOUND_ALL_STOP: case MM_SOUND_ALL_RESUME: case MM_SOUND_ALL_PLAYING:
        CHECK(first == 7 && second == 6);
        *out = 1;
        break;
    case MM_SOUND_INSTANCE_PAUSE:
        CHECK(first == 81 && !second);
        break;
    case MM_SOUND_VOLUME:
        fixture->volume = first;
        break;
    case MM_SOUND_GET_VOLUME:
        *out = fixture->volume;
        break;
    default:
        CHECK(0);
    }
    return 1;
}

static void timed_notice(void *context, int reason, unsigned opcode, MMI32 id, MMU32 detail)
{
    TimedKidspace *fixture = context;
    (void)detail;
    switch (reason)
    {
    case MM_KIDSPACE_CLOCK_RETAINED:
        CHECK(opcode == kopCreateClock && id == 77);
        ++fixture->retained;
        break;
    case MM_KIDSPACE_CLOCK_MISSING:
        CHECK(opcode == kopTimeCur && id == 88);
        ++fixture->missing_clock;
        break;
    case MM_KIDSPACE_ALARM_FAILED:
        CHECK(opcode == kopSetAlarm && id == 88);
        ++fixture->failed_alarm;
        break;
    case MM_KIDSPACE_SOUND_FALLBACK:
        CHECK(opcode == kopPlaySoundGob && id == 1);
        ++fixture->fallbacks;
        break;
    default:
        CHECK(0);
    }
}

static void execute_timed_scripts(void)
{
    static const MMKidspaceClockServices clock = {
        timed_clock, timed_create, timed_retain, timed_release, timed_start, timed_stop, timed_alarm
    };
    static const MMKidspaceSoundServices sound = {timed_play, timed_mouse, timed_control};
    static const MMKidspaceScriptServices services = {
        timed_find, NULL, NULL, timed_unique, NULL, NULL, NULL,
        NULL, NULL, NULL, NULL, timed_notice, &clock, &sound, timed_sound_object, NULL, NULL, NULL
    };
    static const MMU32 clocks[] = {
        0x101d101dUL, VM_IMMEDIATES(1), 0, kopCreateClock, kopPop,
        VM_IMMEDIATES(1), 77, kopCreateClock, kopPop,
        VM_IMMEDIATES(2), 0x80000025UL, 77, kopStartClock,
        VM_IMMEDIATES(2), 2, 77, kopSetAlarm,
        VM_IMMEDIATES(3), 0x80000003UL, 3, 77, kopSetAlarmThis,
        VM_IMMEDIATES(4), 9, 4, 77, 1, kopSetAlarmGob,
        VM_IMMEDIATES(1), 77, kopStopClock,
        VM_IMMEDIATES(1), 77, kopDestroyClock,
        VM_IMMEDIATES(1), 77, kopTimeCur, kopReturn
    };
    static const MMU32 missing[] = {
        0x101d101dUL, VM_IMMEDIATES(2), 2, 88, kopSetAlarm,
        VM_IMMEDIATES(1), 88, kopTimeCur, kopReturn
    };
    static const MMU32 sounds[] = {
        0x101d101dUL, VM_IMMEDIATES(7), 0xfffffff8UL, 0xfffffff9UL, 3, 2748, 5, 0x80000010UL, 0x57415645UL,
        kopPlaySoundThis, kopPop,
        VM_IMMEDIATES(8), 0xfffffff8UL, 0xfffffff9UL, 3, 2748, 5, 0x80000010UL, 0x57415645UL, 1,
        kopPlaySoundGob, kopPop,
        VM_IMMEDIATES(3), 0xffffffffUL, 0x4d494453UL, 2, kopPlayMouseSoundGob, kopPop,
        VM_IMMEDIATES(2), 6, 7, kopStopSoundClass,
        VM_IMMEDIATES(2), 6, 7, kopResumeSoundClass,
        VM_IMMEDIATES(1), 81, kopPauseSound,
        VM_IMMEDIATES(1), 0x87654321UL, kopSetMasterVolume,
        VM_IMMEDIATES(2), 6, 7, kopPlayingSoundClass, kopGetMasterVolume, kopAdd, kopReturn
    };
    static const MMU32 no_mixer[] = {
        0x101d101dUL, VM_IMMEDIATES(1), 83, kopPlayingSound,
        VM_IMMEDIATES(2), 6, 7, kopPlayingSoundClass, kopGetMasterVolume, kopReturn
    };
    const unsigned current = 0x101d, minimum = 0x1015;
    TimedKidspace fixture;
    MMClockAlarm alarm;
    Host host;
    MMScriptVM vm;

    init(&host);
    memset(&fixture, 0, sizeof(fixture));
    CHECK(mm_script_vm_init(&vm, NULL, 1, NULL, NULL, &fixture) == MM_STORAGE_OK);
    vm.kidspace = &services;
    vm.this_object = 2;
    CHECK(attach_versioned_program(&host, &vm, clocks, sizeof(clocks) / sizeof(*clocks), current, minimum));
    CHECK(mm_script_vm_resume(&vm) && (MMU32)vm.result == 0x80000025UL && !vm.stack.count);
    CHECK(fixture.references == 1 && fixture.retained == 1 && fixture.starts == 1 && fixture.stops == 1);
    CHECK(fixture.clock.count == 3 && fixture.clock.stamp == 43);
    CHECK(mm_alarm_clock_at(&fixture.clock, 0, &alarm) && alarm.target == &fixture.other_gob &&
          alarm.time == 0x80000029UL && alarm.value == 9);
    CHECK(mm_alarm_clock_at(&fixture.clock, 1, &alarm) && alarm.target == &fixture.current_gob &&
          alarm.time == 0x80000028UL && (MMU32)alarm.value == 0x80000003UL);
    CHECK(mm_alarm_clock_at(&fixture.clock, 2, &alarm) && alarm.target == &fixture.current_gob &&
          alarm.time == 0x80000027UL && alarm.value == -1);
    mm_script_vm_dispose(&vm);
    timed_release(&fixture, &fixture.clock);
    CHECK(attach_versioned_program(&host, &vm, missing, sizeof(missing) / sizeof(*missing), current, minimum));
    CHECK(mm_script_vm_resume(&vm) && vm.result == 0 && fixture.missing_clock == 1 && fixture.failed_alarm == 1);
    mm_script_vm_dispose(&vm);

    fixture.mixer = 1;
    CHECK(attach_versioned_program(&host, &vm, sounds, sizeof(sounds) / sizeof(*sounds), current, minimum));
    CHECK(mm_script_vm_resume(&vm) && (MMU32)vm.result == 0x87654322UL && !vm.stack.count);
    CHECK(fixture.attached_plays == 1 && fixture.global_plays == 1 && fixture.mouse_plays == 1 && fixture.fallbacks == 1);
    CHECK(fixture.operations == ((1U << MM_SOUND_ALL_STOP) | (1U << MM_SOUND_ALL_RESUME) |
          (1U << MM_SOUND_ALL_PLAYING) | (1U << MM_SOUND_INSTANCE_PAUSE) |
          (1U << MM_SOUND_VOLUME) | (1U << MM_SOUND_GET_VOLUME)));
    mm_script_vm_dispose(&vm);

    fixture.mixer = 0;
    CHECK(attach_versioned_program(&host, &vm, no_mixer, sizeof(no_mixer) / sizeof(*no_mixer), current, minimum));
    CHECK(mm_script_vm_resume(&vm) && vm.result == 0 && !vm.stack.count);
    mm_script_vm_dispose(&vm);
    CHECK(!host.collections_live);
}

typedef struct ScriptObject
{
    MMI32 id;
    struct ScriptObject *parent, *first, *next;
} ScriptObject;

typedef struct ObjectFixture
{
    ScriptObject world, current, child, help;
    MMI32 state, plane, frame;
    int forgotten, releases, playing, reps, filtered, no_slip, streamed, tooltip;
    int missing, invalid_states, destroyed_world, failed_filters;
    MMI32 released[3];
} ObjectFixture;

static void *script_object_find(void *context, MMI32 id)
{
    ObjectFixture *fixture = context;
    return id == 1 ? &fixture->world : id == 2 && fixture->current.parent ? &fixture->current : NULL;
}

static MMI32 script_object_id(void *context, void *object)
{
    (void)context;
    return ((ScriptObject *)object)->id;
}

static void *script_object_relative(void *context, void *object, int relation)
{
    (void)context;
    CHECK(relation == MM_KIDSPACE_FIRST_CHILD);
    return ((ScriptObject *)object)->first;
}

static int script_object_kind(void *context, void *object)
{
    return object == &((ObjectFixture *)context)->current;
}

static void *script_object_world(void *context)
{
    return &((ObjectFixture *)context)->world;
}

static void script_object_forget(void *context)
{
    ++((ObjectFixture *)context)->forgotten;
}

static void *script_object_create_child(void *context, void *parent, MMI32 id, MMU32 descriptor)
{
    ObjectFixture *fixture = context;
    ScriptObject *object = parent;
    CHECK(fixture->forgotten > 0 && descriptor == 0x80000001UL && id == -17);
    if (object == &fixture->current)
        return NULL;
    CHECK(object == &fixture->world && object->first == &fixture->current);
    fixture->child.id = id;
    fixture->child.parent = object;
    fixture->child.next = object->first;
    object->first = &fixture->child;
    return object->first;
}

static void *script_object_create_help(void *context, void *parent, MMU32 topic)
{
    ObjectFixture *fixture = context;
    ScriptObject *object = parent;
    CHECK(object == &fixture->current && fixture->forgotten == 2 && topic == 52);
    fixture->help.id = 81;
    fixture->help.parent = object;
    object->first = &fixture->help;
    return object->first;
}

static void script_object_release(void *context, void *object)
{
    ObjectFixture *fixture = context;
    ScriptObject *child = object;
    CHECK(fixture->forgotten > 0 && child->parent && child->parent->first == child && fixture->releases < 3);
    child->parent->first = child->next;
    child->parent = NULL;
    fixture->released[fixture->releases++] = child->id;
}

static void script_object_change(void *context, void *object, MMI32 state)
{
    ObjectFixture *fixture = context;
    CHECK(object == &fixture->current && state == 32766 && fixture->forgotten == 4);
    fixture->state = state;
}

static MMI32 script_object_state(void *context, void *object)
{
    CHECK(script_object_kind(context, object));
    return ((ObjectFixture *)context)->state;
}

static MMI32 script_object_plane(void *context, void *object)
{
    CHECK(script_object_kind(context, object));
    return ((ObjectFixture *)context)->plane;
}

static void script_object_set_plane(void *context, void *object, MMI32 plane)
{
    CHECK(script_object_kind(context, object));
    ((ObjectFixture *)context)->plane = plane;
}

static void script_object_play(void *context, void *object)
{
    CHECK(script_object_kind(context, object));
    ((ObjectFixture *)context)->playing = -1;
}

static int script_object_playing(void *context, void *object)
{
    CHECK(script_object_kind(context, object));
    return ((ObjectFixture *)context)->playing;
}

static void script_object_stop(void *context, void *object)
{
    CHECK(script_object_kind(context, object));
    ((ObjectFixture *)context)->playing = 0;
}

static void script_object_goto(void *context, void *object, MMI32 frame)
{
    CHECK(script_object_kind(context, object));
    ((ObjectFixture *)context)->frame = frame;
}

static MMI32 script_object_frame(void *context, void *object)
{
    CHECK(script_object_kind(context, object));
    return ((ObjectFixture *)context)->frame;
}

static MMI32 script_object_frames(void *context, void *object)
{
    CHECK(script_object_kind(context, object));
    return 18;
}

static int script_object_filter(void *context, void *object, MMI32 command, MMI32 id, MMU32 script)
{
    CHECK(script_object_kind(context, object) && command == 102 && id == -9 && script == 0xffffffffUL);
    ++((ObjectFixture *)context)->filtered;
    return 0;
}

static void script_object_no_slip(void *context, void *object, int enabled)
{
    CHECK(script_object_kind(context, object) && enabled == 1);
    ++((ObjectFixture *)context)->no_slip;
}

static void script_object_stream(void *context, void *object, int enabled)
{
    CHECK(script_object_kind(context, object) && !enabled);
    ++((ObjectFixture *)context)->streamed;
}

static void script_object_tooltip(void *context, void *object, MMI32 id)
{
    CHECK(script_object_kind(context, object) && id == -21);
    ++((ObjectFixture *)context)->tooltip;
}

static void script_object_rep(void *context, void *object, MMU32 child, unsigned flags, MMU32 tag,
                              MMI32 dx, MMI32 dy, MMU32 delay)
{
    static const MMU32 tags[] = {MM_KIDSPACE_TAG_ANIMATION, MM_KIDSPACE_TAG_BITMAP, 0};
    ObjectFixture *fixture = context;
    int index = fixture->reps++;
    CHECK(object == &fixture->current && index < 3 && child == 0xf0000000UL + index && !dx && !dy && !delay);
    CHECK(tag == tags[index] && flags == (index ? MM_KIDSPACE_REP_KILL_ANIMATION : 0));
}

static void script_object_notice(void *context, int reason, unsigned opcode, MMI32 id, MMU32 detail)
{
    ObjectFixture *fixture = context;
    switch (reason)
    {
    case MM_KIDSPACE_MISSING_OBJECT:
        CHECK((opcode == kopCreateHelpGob && id == 99) || (opcode == kopCurFrameGob && id == 1));
        ++fixture->missing;
        break;
    case MM_KIDSPACE_INVALID_STATE:
        CHECK(opcode == kopChangeStateGob && id == 2 && (detail == 0xffffffffUL || detail == 32767));
        ++fixture->invalid_states;
        break;
    case MM_KIDSPACE_FILTER_FAILED:
        CHECK(opcode == kopFilterCmdsGob && id == 2);
        ++fixture->failed_filters;
        break;
    case MM_KIDSPACE_DESTROY_WORLD:
        CHECK(opcode == kopDestroyGob && id == 1);
        ++fixture->destroyed_world;
        break;
    default:
        CHECK(0);
    }
}

static void execute_kidspace_objects(void)
{
    static const MMKidspaceObjectServices objects = {
        script_object_world, script_object_create_child, script_object_create_help,
        script_object_release, script_object_change, script_object_state, script_object_plane, script_object_set_plane,
        script_object_play, script_object_playing, script_object_stop, script_object_frame, script_object_frames,
        script_object_goto, script_object_filter, script_object_no_slip, script_object_tooltip, script_object_stream
    };
    static const MMKidspaceScriptServices services = {
        script_object_find, script_object_id, script_object_relative, NULL, NULL, NULL, NULL,
        NULL, NULL, NULL, script_object_rep, script_object_notice, NULL, NULL, script_object_kind, &objects,
        script_object_forget, NULL
    };
    static const MMU32 create[] = {
        0x101d101dUL, VM_IMMEDIATES(3), 0x80000001UL, 0xffffffefUL, 1, kopCreateChildGob,
        VM_IMMEDIATES(1), 52, kopCreateHelpThis, kopAdd,
        VM_IMMEDIATES(2), 0x80000001UL, 0xffffffefUL, kopCreateChildThis, kopAdd,
        VM_IMMEDIATES(2), 52, 99, kopCreateHelpGob, kopAdd, kopReturn
    };
    static const MMU32 control[] = {
        0x101d101dUL, VM_IMMEDIATES(2), 0xffffffffUL, 2, kopChangeStateGob,
        VM_IMMEDIATES(2), 32767, 2, kopChangeStateGob,
        VM_IMMEDIATES(1), 32766, kopChangeStateThis, kopStateThis,
        VM_IMMEDIATES(1), 0xf0000000UL, kopAnimateThis,
        VM_IMMEDIATES(2), 0xf0000001UL, 2, kopSetPictureGob,
        VM_IMMEDIATES(1), 0xf0000002UL, kopSetRepThis,
        VM_IMMEDIATES(2), 0xfffffff7UL, 2, kopSetZGob, kopZThis, kopAdd,
        kopPlayThis, VM_IMMEDIATES(1), 2, kopPlayingGob, kopAdd,
        VM_IMMEDIATES(2), 3, 2, kopGotoFrameGob, kopCurFrameThis, kopAdd, kopCountFramesThis, kopAdd,
        VM_IMMEDIATES(1), 1, kopCurFrameGob, kopAdd,
        VM_IMMEDIATES(4), 0xffffffffUL, 0xfffffff7UL, 102, 2, kopFilterCmdsGob,
        VM_IMMEDIATES(1), 0xfffffffbUL, kopSetNoSlipThis,
        VM_IMMEDIATES(2), 0xffffffebUL, 2, kopSetToolTipSourceGob,
        VM_IMMEDIATES(1), 0, kopStreamThis,
        VM_IMMEDIATES(1), 2, kopStopGob, kopPlayingThis, kopAdd, kopReturn
    };
    static const MMU32 destroy[] = {
        0x101d101dUL, kopDestroyChildrenThis,
        VM_IMMEDIATES(1), 1, kopDestroyGob, kopDestroyThis, kopGidThis, kopReturn
    };
    const unsigned current = 0x101d, minimum = 0x1015;
    ObjectFixture fixture;
    Host host;
    MMScriptVM vm;

    init(&host);
    memset(&fixture, 0, sizeof(fixture));
    fixture.world.id = 1;
    fixture.world.first = &fixture.current;
    fixture.current.id = 2;
    fixture.current.parent = &fixture.world;
    CHECK(mm_script_vm_init(&vm, NULL, 1, NULL, NULL, &fixture) == MM_STORAGE_OK);
    vm.kidspace = &services;
    vm.this_object = 2;

    CHECK(attach_versioned_program(&host, &vm, create, sizeof(create) / sizeof(*create), current, minimum));
    CHECK(mm_script_vm_resume(&vm) && vm.result == 64 && !vm.stack.count);
    CHECK(fixture.forgotten == 3 && fixture.missing == 1);
    mm_script_vm_dispose(&vm);
    CHECK(attach_versioned_program(&host, &vm, control, sizeof(control) / sizeof(*control), current, minimum));
    CHECK(mm_script_vm_resume(&vm) && vm.result == 32779 && !vm.stack.count);
    CHECK(fixture.invalid_states == 2 && fixture.missing == 2 && fixture.reps == 3 && !fixture.playing);
    CHECK(fixture.filtered == 1 && fixture.failed_filters == 1 && fixture.forgotten == 4);
    CHECK(fixture.no_slip == 1 && fixture.streamed == 1 && fixture.tooltip == 1);
    mm_script_vm_dispose(&vm);
    CHECK(attach_versioned_program(&host, &vm, destroy, sizeof(destroy) / sizeof(*destroy), current, minimum));
    CHECK(mm_script_vm_resume(&vm) && vm.result == 2 && !vm.stack.count);
    CHECK(fixture.destroyed_world == 1 && fixture.forgotten == 6 && fixture.releases == 3 && !fixture.world.first);
    CHECK(fixture.released[0] == 81 && fixture.released[1] == -17 && fixture.released[2] == 2);
    mm_script_vm_dispose(&vm);
    CHECK(!host.collections_live);
}

typedef struct AppFixture
{
    Host *host;
    int palettes, loads, transitions, edit_reads, edit_writes, launches, helps;
    int messages, destinations[3], forgotten, failures, begins, ends;
    MMU32 modifiers, events;
    unsigned text_unit;
    char text[3][MM_KIDSPACE_TEXT_LIMIT + 1];
} AppFixture;

static MMScriptCollection *app_palette(void *context, MMU32 number)
{
    AppFixture *app = context;
    Host *host = app->host;
    MMI32 bytes;
    void *palette;
    ++app->loads;
    if (number == 9)
        return NULL;
    CHECK(number == 8);
    collection_wire(host, 0, 0, 0);
    root(host);
    CHECK(mm_script_colors_fetch(&host->block.owner, &palette, &bytes, &host->host));
    CHECK(mm_owned_block_clear(&host->block.owner) == MM_DATA_OK);
    return palette;
}

static void app_set_palette(void *context, const MMKidspacePalette *palette)
{
    CHECK(palette && palette->count == 2 && !memcmp(palette->rows, "abcdefgh", 8));
    ++((AppFixture *)context)->palettes;
}

static void app_transition(void *context, MMI32 kind, MMI32 parameter, MMU32 milliseconds,
                           MMU32 color, const MMKidspacePalette *palette)
{
    AppFixture *app = context;
    CHECK(kind == 4 && parameter == -3 && color == 0x80230405UL);
    if (app->transitions++ == 0)
        CHECK(milliseconds == 1016 && palette && palette->count == 2 && !memcmp(palette->rows, "abcdefgh", 8));
    else
        CHECK(milliseconds == 2863311514UL && !palette);
}

static MMU32 app_modifiers(void *context)
{
    return ((AppFixture *)context)->modifiers;
}

static void app_change_modifiers(void *context, MMU32 set, MMU32 toggle)
{
    AppFixture *app = context;
    CHECK(set == 0x10 && toggle == 0x04000000UL);
    app->modifiers = (app->modifiers | set) ^ toggle;
}

static void *app_object(void *context, MMI32 id)
{
    AppFixture *app = context;
    return id == 2 ? &app->edit_reads : id == 3 ? &app->edit_writes : NULL;
}

static int app_is_edit(void *context, void *object)
{
    return object == &((AppFixture *)context)->edit_reads;
}

static MMU32 app_read_edit(void *context, void *object, void *text, MMU32 capacity)
{
    CHECK(app_is_edit(context, object) && capacity == 255);
    ++((AppFixture *)context)->edit_reads;
    memset(text, 'e', capacity);
    return capacity;
}

static void app_write_edit(void *context, void *object, const void *text, MMU32 count)
{
    AppFixture *app = context;
    CHECK(app_is_edit(context, object));
    if (app->edit_writes++ == 0)
        CHECK(count == 255 && ((const char *)text)[0] == 'e' && ((const char *)text)[254] == 'e');
    else
        CHECK(!text && !count);
}

static int app_get_prop(void *context, MMI32 id, MMI32 *out)
{
    CHECK(((AppFixture *)context)->forgotten > 0 && (id == 5 || id == 6));
    *out = -450;
    return id == 5;
}

static int app_set_prop(void *context, MMI32 id, MMI32 value)
{
    CHECK(((AppFixture *)context)->forgotten > 0 && id == 7 && value == -22);
    return 0;
}

static int app_launch(void *context, const void *text, MMU32 count)
{
    CHECK(count == 3 && !memcmp(text, "toy", 3));
    ++((AppFixture *)context)->launches;
    return -3;
}

static void app_begin(void *context)
{
    ++((AppFixture *)context)->begins;
}

static void app_end(void *context, int all)
{
    CHECK(all == 1);
    ++((AppFixture *)context)->ends;
}

static int app_help(void *context, MMU32 topic, MMI32 *result)
{
    ++((AppFixture *)context)->helps;
    CHECK(topic == 27 || topic == 28);
    *result = 310;
    return topic == 27;
}

static void app_flush(void *context, MMU32 mask)
{
    ((AppFixture *)context)->events = mask;
}

static void app_message(void *context, int destination, const void *text, MMU32 count)
{
    AppFixture *app = context;
    int index = app->messages++;
    MMU32 i;
    CHECK(index < 3 && count <= MM_KIDSPACE_TEXT_LIMIT);
    app->destinations[index] = destination;
    if (app->text_unit == 1)
        memcpy(app->text[index], text, count);
    else
    {
        const unsigned short *wide = text;
        CHECK(count > 0 && wide[count - 1] == 0x263a);
        for (i = 0; i + 1 < count; ++i)
        {
            CHECK(wide[i] < 128);
            app->text[index][i] = (char)wide[i];
        }
        app->text[index][count - 1] = '!';
    }
    app->text[index][count] = 0;
}

static void app_forget(void *context)
{
    ++((AppFixture *)context)->forgotten;
}

static void app_notice(void *context, int reason, unsigned opcode, MMI32 id, MMU32 detail)
{
    AppFixture *app = context;
    CHECK(reason == MM_KIDSPACE_MISSING_EDIT || reason == MM_KIDSPACE_GET_PROPERTY_FAILED ||
          reason == MM_KIDSPACE_SET_PROPERTY_FAILED || reason == MM_KIDSPACE_LAUNCH_STRING_MISSING);
    if (reason == MM_KIDSPACE_MISSING_EDIT)
        CHECK(opcode == kopGetEdit && id == 3);
    else if (reason == MM_KIDSPACE_GET_PROPERTY_FAILED)
        CHECK(opcode == kopGetProp && id == 6);
    else if (reason == MM_KIDSPACE_SET_PROPERTY_FAILED)
        CHECK(opcode == kopSetProp && id == 7 && mm_signed_word(detail) == -22);
    else
        CHECK(opcode == kopLaunch && id == 99);
    app->failures |= 1 << (reason - MM_KIDSPACE_MISSING_EDIT);
}

static void execute_kidspace_app(void)
{
    static MMKidspaceAppServices app = {
        app_palette, app_set_palette, app_transition, app_modifiers, app_change_modifiers,
        app_is_edit, app_read_edit, app_write_edit, app_get_prop, app_set_prop, app_launch,
        app_begin, app_end, app_help, app_flush, app_message, 0
    };
    static const MMKidspaceScriptServices services = {
        app_object, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
        app_notice, NULL, NULL, NULL, NULL, app_forget, &app
    };
    static const MMU32 graphics[] = {
        0x101d101dUL, VM_IMMEDIATES(1), 8, kopSetColorTable,
        VM_IMMEDIATES(1), 9, kopSetColorTable,
        VM_IMMEDIATES(1), 0xffffffffUL, kopSetColorTable,
        VM_IMMEDIATES(5), 8, 0x80230405UL, 61, 0xfffffffdUL, 4, kopTransition,
        VM_IMMEDIATES(5), 0xffffffffUL, 0x80230405UL, 0xffffffffUL, 0xfffffffdUL, 4, kopTransition,
        VM_IMMEDIATES(2), 0x04000000UL, 0x10, kopChangeModifierState, kopGetModifierState, kopReturn
    };
    static const MMU32 commands[] = {
        0x101d101dUL,
        VM_IMMEDIATES(2), 93, 2, kopGetEdit, VM_IMMEDIATES(2), 93, 2, kopSetEdit,
        VM_IMMEDIATES(2), 99, 2, kopSetEdit, VM_IMMEDIATES(2), 99, 3, kopGetEdit,
        VM_IMMEDIATES(1), 5, kopGetProp, VM_IMMEDIATES(1), 6, kopGetProp, kopAdd,
        VM_IMMEDIATES(2), 0xffffffeaUL, 7, kopSetProp,
        VM_IMMEDIATES(1), 91, kopLaunch, kopAdd, VM_IMMEDIATES(1), 99, kopLaunch, kopAdd,
        VM_IMMEDIATES(2), 71, 27, kopModalHelp, kopAdd,
        VM_IMMEDIATES(2), 0xfffffff7UL, 28, kopModalHelp, kopAdd,
        kopStartLongOp, VM_IMMEDIATES(1), 0x80000000UL, kopEndLongOp,
        VM_IMMEDIATES(1), 0xf0000001UL, kopFlushUserEvents, kopReturn
    };
    static const MMU32 messages[] = {
        0x101d101dUL, VM_IMMEDIATES(3), 0xfffffff7UL, 17, 2, kopAlert,
        VM_IMMEDIATES(4), 91, 99, 92, 3, kopPrintStr,
        VM_IMMEDIATES(3), 9, 17, 2, kopPrintStat, kopAdd, kopReturn
    };
    static const MMU32 statistics[] = {
        0x101d101dUL, VM_IMMEDIATES(2), 91, 1, kopPrintStrStat, kopExit
    };
    static const MMU32 malformed[] = {0x101d101dUL, VM_IMMEDIATES(1), 0x7fffffffUL, kopAlert, kopExit};
    static const MMU32 unused[] = {0x101d101dUL, kopUNUSED100, kopExit};
    static const unsigned short wide[] = {'W', 'i', 'd', 'e', 0x263a};
    const unsigned current = 0x101d, minimum = 0x1015;
    AppFixture fixture;
    MMScriptStrings registry;
    Host host;
    MMScriptVM vm;

    init(&host);
    memset(&fixture, 0, sizeof(fixture));
    fixture.host = &host;
    fixture.modifiers = 0x81234567UL;
    fixture.text_unit = 1;
    CHECK(mm_script_strings_init(&registry, 1, 0, NULL) == MM_STORAGE_OK);
    CHECK(mm_script_strings_put(&registry, 91, "toy", 3) && mm_script_strings_put(&registry, 92, "World", 5));
    CHECK(mm_script_vm_init(&vm, NULL, 1, &registry, NULL, &fixture) == MM_STORAGE_OK);
    vm.kidspace = &services;
    app.statistics_enabled = 0;

    CHECK(attach_versioned_program(&host, &vm, graphics, sizeof(graphics) / sizeof(*graphics), current, minimum));
    CHECK(mm_script_vm_resume(&vm) && (MMU32)vm.result == 0x85234577UL);
    CHECK(fixture.loads == 3 && fixture.palettes == 1 && fixture.transitions == 2 && fixture.forgotten == 2);
    mm_script_vm_dispose(&vm);
    CHECK(!host.collections_live);
    CHECK(attach_versioned_program(&host, &vm, commands, sizeof(commands) / sizeof(*commands), current, minimum));
    CHECK(mm_script_vm_resume(&vm) && vm.result == -148 && !vm.stack.count);
    CHECK(fixture.edit_reads == 1 && fixture.edit_writes == 2 && fixture.launches == 1 && fixture.helps == 2);
    CHECK(fixture.failures == 15 && fixture.begins == 1 && fixture.ends == 1 && fixture.events == 0xf0000001UL);
    mm_script_vm_dispose(&vm);
    CHECK(attach_versioned_program(&host, &vm, messages, sizeof(messages) / sizeof(*messages), current, minimum));
    CHECK(mm_script_vm_resume(&vm) && vm.result == 26 && !vm.stack.count && fixture.messages == 2);
    CHECK(fixture.destinations[0] == MM_KIDSPACE_ALERT &&
          !strcmp(fixture.text[0], "Script Message ('\001\001\001\001', 0x0, 6): 17 (0x11) -9 (0xFFFFFFF7) "));
    CHECK(fixture.destinations[1] == MM_KIDSPACE_PRINT && strstr(fixture.text[1], "): Worldtoy"));
    mm_script_vm_dispose(&vm);
    app.statistics_enabled = 1;
    CHECK(attach_versioned_program(&host, &vm, statistics, sizeof(statistics) / sizeof(*statistics), current, minimum));
    CHECK(mm_script_vm_resume(&vm) && !vm.stack.count && fixture.messages == 3);
    CHECK(fixture.destinations[2] == MM_KIDSPACE_STATISTICS && strstr(fixture.text[2], "): toy"));
    mm_script_vm_dispose(&vm);
    CHECK(attach_versioned_program(&host, &vm, malformed, sizeof(malformed) / sizeof(*malformed), current, minimum));
    CHECK(!mm_script_vm_resume(&vm) && vm.error == MM_SCRIPT_ERROR_OPERAND && fixture.messages == 3);
    mm_script_vm_dispose(&vm);
    CHECK(attach_versioned_program(&host, &vm, unused, sizeof(unused) / sizeof(*unused), current, minimum));
    CHECK(!mm_script_vm_resume(&vm) && vm.error == MM_SCRIPT_ERROR_OPCODE);
    mm_script_vm_dispose(&vm);
    mm_script_strings_dispose(&registry);

    fixture.messages = 0;
    fixture.text_unit = 2;
    host.host.unit_bytes = 2;
    host.host.encoding = MM_TEXT_UTF16_LE;
    CHECK(mm_script_strings_init(&registry, 2, 0, NULL) == MM_STORAGE_OK);
    CHECK(mm_script_strings_put(&registry, 91, wide, sizeof(wide) / sizeof(*wide)));
    CHECK(attach_versioned_program(&host, &vm, statistics, sizeof(statistics) / sizeof(*statistics), current, minimum));
    CHECK(mm_script_vm_resume(&vm) && fixture.messages == 1 && !vm.stack.count);
    CHECK(fixture.destinations[0] == MM_KIDSPACE_STATISTICS && strstr(fixture.text[0], "): Wide!"));
    mm_script_vm_dispose(&vm);
    mm_script_strings_dispose(&registry);
    CHECK(!host.collections_live);
}

typedef struct CompileTrace
{
    int errors[4], count;
} CompileTrace;

static void compile_diagnostic(void *context, int error)
{
    CompileTrace *trace = context;
    CHECK(trace->count < 4);
    trace->errors[trace->count++] = error;
}

static void emit_script(void)
{
    Host host;
    MMScriptEmitter *emitter;
    MMCompiledScript *script;
    const void *text;
    MMU32 units, i;
    CompileTrace trace;
    FixtureAllocator failure;
    MMStorageAllocator allocator;

    init(&host);
    memset(&trace, 0, sizeof(trace));
    emitter = mm_script_emitter_create(&host.host, 10, 9, compile_diagnostic, &trace);
    CHECK(emitter);
    mm_script_emit_label_reference(emitter, "exit", 4);
    mm_script_emit_opcode(emitter, kopGo);
    mm_script_emit_label(emitter, "body", 4);
    mm_script_emit_variable(emitter, kopPushLocVar, 0xfe7d, 0x25db1000UL);
    for (i = 0; i < 255; ++i)
        mm_script_emit_immediate(emitter, (MMI32)i);
    mm_script_emit_label(emitter, "Exit", 4);
    mm_script_emit_literal(emitter, "x", 1);
    mm_script_emit_label(emitter, "exit", 4);
    mm_script_emit_immediate(emitter, 17);
    mm_script_emit_label_reference(emitter, "Exit", 4);
    mm_script_emit_opcode(emitter, kopReturn);
    script = mm_script_emitter_finish(emitter);
    mm_script_emitter_destroy(emitter);
    CHECK(script && !trace.count && host.collections_live == 1 && mm_script_word_count(script) == 268);
    CHECK(mm_script_word(script, 0) == 0x000a0009UL && mm_script_word(script, 1) == VM_IMMEDIATES(1));
    CHECK((MMU32)mm_script_word(script, 2) == 0xcc000108UL && mm_script_word(script, 3) == kopGo);
    CHECK(mm_script_word(script, 4) == 0x01fffe7dUL && mm_script_word(script, 5) == 0x25db1000UL);
    for (i = 0; i < 254; ++i)
        CHECK(mm_script_word(script, 6 + i) == (MMI32)i);
    CHECK(mm_script_word(script, 260) == VM_IMMEDIATES(1) && mm_script_word(script, 261) == 254);
    CHECK(mm_script_word(script, 262) == 0x01010000UL && mm_script_word(script, 263) == 0);
    CHECK(mm_script_word(script, 264) == VM_IMMEDIATES(2) && mm_script_word(script, 265) == 17);
    CHECK((MMU32)mm_script_word(script, 266) == 0xcc000106UL && mm_script_word(script, 267) == kopReturn);
    CHECK(mm_script_literal(script, 0, &text, &units) && units == 1 && !memcmp(text, "x", 1));
    mm_script_release(script);

    emitter = mm_script_emitter_create(&host.host, 10, 10, compile_diagnostic, &trace);
    CHECK(emitter);
    mm_script_emit_label_reference(emitter, "missing", 7);
    mm_script_emit_label_reference(emitter, "same", 4);
    mm_script_emit_label(emitter, "same", 4);
    mm_script_emit_label(emitter, "same", 4);
    CHECK(!mm_script_emitter_finish(emitter) && trace.count == 2);
    CHECK(trace.errors[0] == MM_SCRIPT_COMPILE_DUPLICATE_LABEL && trace.errors[1] == MM_SCRIPT_COMPILE_UNDEFINED_LABEL);
    mm_script_emitter_destroy(emitter);
    CHECK(!host.collections_live);

    memset(&failure, 0, sizeof(failure));
    allocator.context = &failure;
    allocator.resize = fixture_resize;
    allocator.release = fixture_release;
    failure.speculate = 1;
    host.host.storage = &allocator;
    emitter = mm_script_emitter_create(&host.host, 10, 10, compile_diagnostic, &trace);
    CHECK(emitter);
    failure.fail = 1;
    mm_script_emit_label_reference(emitter, "short", 5);
    CHECK(!mm_script_emitter_finish(emitter) && trace.count == 3 && trace.errors[2] == MM_SCRIPT_COMPILE_MEMORY);
    mm_script_emitter_destroy(emitter);
    CHECK(!host.collections_live);
}

typedef struct CompilerTokenSource
{
    const MMScriptToken *tokens;
    MMU32 next;
} CompilerTokenSource;

static int compiler_token(void *context, MMScriptToken *out)
{
    CompilerTokenSource *input = context;
    *out = input->tokens[input->next++];
    return out->kind != ttNil;
}

static void compile_postfix(void)
{
    static const MMScriptToken tokens[] = {
        {ttSub, 0, NULL, 0}, {ttLong, (-2147483647 - 1), NULL, 0},
        {ttGt, 0, NULL, 0}, {ttName, 0, "value", 5},
        {ttDollar, 0, NULL, 0}, {ttName, 0, "done", 4}, {ttName, 0, "Go", 2},
        {ttLong, 99, NULL, 0}, {ttName, 0, "Return", 6},
        {ttAt, 0, NULL, 0}, {ttName, 0, "done", 4},
        {ttLt, 0, NULL, 0}, {ttName, 0, "value", 5}, {ttName, 0, "Return", 6}, {ttNil, 0, NULL, 0}
    };
    MMScriptInput input;
    CompilerTokenSource source;
    CompileTrace trace;
    MMScriptCompileOptions options = {10, 10, 0, ttNil, compile_diagnostic, NULL};
    Host host;
    MMCompiledScript *script;
    MMScriptVM vm;

    init(&host);
    memset(&trace, 0, sizeof(trace));
    source.tokens = tokens;
    source.next = 0;
    input.context = &source;
    input.next = compiler_token;
    input.dialect = MM_SCRIPT_BASE;
    options.diagnostic_context = &trace;
    script = mm_script_compile_source(&host.host, &input, &options);
    CHECK(script && !trace.count && source.next == sizeof(tokens) / sizeof(*tokens));
    CHECK(mm_script_vm_init(&vm, NULL, 1, NULL, NULL, NULL) == MM_STORAGE_OK);
    CHECK(mm_script_vm_attach(&vm, script, 10, 10, NULL, 0));
    mm_script_release(script);
    CHECK(mm_script_vm_resume(&vm) && (MMU32)vm.result == 0x80000000UL);
    mm_script_vm_dispose(&vm);
    CHECK(!host.collections_live);
}

#define TOKEN(kind) {kind, 0, NULL, 0}
#define NUMBER(value) {ttLong, value, NULL, 0}
#define IDENTIFIER(name) {ttName, 0, name, sizeof(name) - 1}
static void compile_infix(void)
{
    static const MMScriptToken program[] = {
        IDENTIFIER("Goto"), TOKEN(ttOpenParen), IDENTIFIER("start"), TOKEN(ttDollar), TOKEN(ttCloseParen), TOKEN(ttSemi),
        IDENTIFIER("Return"), TOKEN(ttOpenParen), NUMBER(99), TOKEN(ttCloseParen), TOKEN(ttSemi),
        IDENTIFIER("start"), TOKEN(ttAt),
        IDENTIFIER("x"), TOKEN(ttAssign), NUMBER(5), TOKEN(ttAdd), NUMBER(2), TOKEN(ttMul), NUMBER(3), TOKEN(ttSemi),
        IDENTIFIER("y"), TOKEN(ttAssign), NUMBER(0), TOKEN(ttSemi),
        IDENTIFIER("While"), TOKEN(ttOpenParen), IDENTIFIER("x"), TOKEN(ttGt), NUMBER(4), TOKEN(ttCloseParen), TOKEN(ttSemi),
        IDENTIFIER("x"), TOKEN(ttASub), NUMBER(2), TOKEN(ttSemi),
        IDENTIFIER("If"), TOKEN(ttOpenParen), IDENTIFIER("x"), TOKEN(ttEq), NUMBER(7), TOKEN(ttCloseParen), TOKEN(ttSemi),
        IDENTIFIER("Continue"), TOKEN(ttSemi), IDENTIFIER("End"), TOKEN(ttSemi),
        IDENTIFIER("y"), TOKEN(ttAAdd), IDENTIFIER("x"), TOKEN(ttSemi), IDENTIFIER("End"), TOKEN(ttSemi),
        IDENTIFIER("Return"), TOKEN(ttOpenParen), IDENTIFIER("y"), TOKEN(ttGt), NUMBER(15), TOKEN(ttQuery),
        IDENTIFIER("y"), TOKEN(ttColon), NUMBER(1), TOKEN(ttCloseParen), TOKEN(ttSemi), TOKEN(ttNil)
    };
    static const MMScriptToken overflow[] = {
        IDENTIFIER("Return"), TOKEN(ttOpenParen), NUMBER((-2147483647 - 1)), TOKEN(ttDiv), TOKEN(ttSub), NUMBER(1),
        TOKEN(ttCloseParen), TOKEN(ttSemi), TOKEN(ttNil)
    };
    CompilerTokenSource source;
    MMScriptInput input;
    CompileTrace trace;
    MMScriptCompileOptions options = {10, 10, 1, ttNil, compile_diagnostic, NULL};
    MMCompiledScript *script;
    MMScriptVM vm;
    Host host;

    init(&host);
    memset(&trace, 0, sizeof(trace));
    source.tokens = program;
    source.next = 0;
    input.context = &source;
    input.next = compiler_token;
    input.dialect = MM_SCRIPT_BASE;
    options.diagnostic_context = &trace;
    script = mm_script_compile_source(&host.host, &input, &options);
    CHECK(script && !trace.count && source.next == sizeof(program) / sizeof(*program));
    CHECK(mm_script_vm_init(&vm, NULL, 1, NULL, NULL, NULL) == MM_STORAGE_OK);
    CHECK(mm_script_vm_attach(&vm, script, 10, 10, NULL, 0));
    mm_script_release(script);
    CHECK(mm_script_vm_resume(&vm) && vm.result == 17);
    mm_script_vm_dispose(&vm);

    source.tokens = overflow;
    source.next = 0;
    CHECK(!mm_script_compile_source(&host.host, &input, &options) && trace.count == 1);
    CHECK(trace.errors[0] == MM_SCRIPT_COMPILE_DIVISION_OVERFLOW);
    CHECK(!host.collections_live);
}

static void compile_source_end(void)
{
    static const MMScriptToken tokens[] = {
        TOKEN(ttDollar), IDENTIFIER("missing"), IDENTIFIER("Go"), TOKEN(ttEndChunk), NUMBER(73), TOKEN(ttNil)
    };
    Host host;
    CompileTrace trace = {{0}, 0};
    CompilerTokenSource source = {tokens, 0};
    MMScriptInput input = {NULL, compiler_token, MM_SCRIPT_KIDSPACE};
    MMScriptCompileOptions options = {10, 9, 0, ttEndChunk, compile_diagnostic, NULL};
    FixtureAllocator failure = {1, 0, 0};
    MMStorageAllocator allocator = {NULL, fixture_resize, fixture_release};
    MMScriptToken token;

    init(&host);
    input.context = &source;
    options.diagnostic_context = &trace;
    CHECK(!mm_script_compile_source(&host.host, &input, &options));
    CHECK(trace.count == 1 && trace.errors[0] == MM_SCRIPT_COMPILE_UNDEFINED_LABEL);
    CHECK(compiler_token(&source, &token) && token.kind == ttLong && token.value == 73);
    CHECK(!host.collections_live);

    allocator.context = &failure;
    host.host.objects = &allocator;
    source.next = 0;
    trace.count = 0;
    options.infix = 1;
    CHECK(!mm_script_compile_source(&host.host, &input, &options));
    CHECK(trace.count == 1 && trace.errors[0] == MM_SCRIPT_COMPILE_MEMORY);
    CHECK(compiler_token(&source, &token) && token.kind == ttLong && token.value == 73);
    CHECK(!host.collections_live);
}
#undef IDENTIFIER
#undef NUMBER
#undef TOKEN

typedef struct ListingTrace
{
    char text[512];
    MMU32 length;
    unsigned unit;
} ListingTrace;

static void listing_text(void *context, const void *text, MMU32 length, int end_line)
{
    ListingTrace *trace = context;
    MMU32 i;
    unsigned short ch;
    CHECK(trace->length + length + (end_line != 0) < sizeof(trace->text));
    for (i = 0; i < length; ++i)
    {
        if (trace->unit == 1)
            ch = ((const unsigned char *)text)[i];
        else
            memcpy(&ch, (const unsigned char *)text + i * 2, 2);
        CHECK(ch < 128);
        trace->text[trace->length++] = (char)ch;
    }
    if (end_line)
        trace->text[trace->length++] = '\n';
    trace->text[trace->length] = '\0';
}

static void disassemble_script(void)
{
    static const unsigned short label_wide[] = {'e', 'n', 'd'};
    static const unsigned short literal_wide[] = {'x', '\t', '"', '\\', '\r', '\n'};
    static const char expected[] = "@L_0001 $L_000A \n@L_0003 Go \n"
                                   "@L_0004 \"x\\t\\\"\\\\\\n\n\" \n"
                                   "@L_0006 <::&Bounds 43707 /*0xAABB*/ \n"
                                   "@L_0009 PrintStrStat \n@L_000A \n";
    Host host;
    MMScriptEmitter *emitter;
    MMCompiledScript *script;
    ListingTrace trace;
    const void *label, *literal;
    MMU32 high, low, original;
    unsigned unit;
    const unsigned version = 0x101d;

    for (unit = 1; unit <= 2; ++unit)
    {
        init(&host);
        host.host.unit_bytes = unit;
        host.host.encoding = unit == 1 ? MM_TEXT_WINDOWS : MM_TEXT_UTF16_LE;
        memset(&trace, 0, sizeof(trace));
        trace.unit = unit;
        CHECK(mm_script_variable_name("Bounds", 6, 1, &high, &low));
        label = unit == 1 ? (const void *)"end" : label_wide;
        literal = unit == 1 ? (const void *)"x\t\"\\\r\n" : literal_wide;
        emitter = mm_script_emitter_create(&host.host, version, version, NULL, NULL);
        CHECK(emitter);
        mm_script_emit_label_reference(emitter, label, 3);
        mm_script_emit_opcode(emitter, kopGo);
        mm_script_emit_literal(emitter, literal, 6);
        mm_script_emit_variable(emitter, kopPushGlobalArray, high, low);
        mm_script_emit_immediate(emitter, mm_signed_word(0xcc00aabbUL));
        mm_script_emit_opcode(emitter, kopPrintStrStat);
        mm_script_emit_label(emitter, label, 3);
        script = mm_script_emitter_finish(emitter);
        mm_script_emitter_destroy(emitter);
        CHECK(script);
        CHECK(mm_script_disassemble(script, MM_SCRIPT_KIDSPACE, version, version, listing_text, &trace) ==
              MM_SCRIPT_DISASSEMBLED);
        CHECK(!strcmp(expected, trace.text));
        CHECK(mm_script_disassemble(script, MM_SCRIPT_BASE, version, version, NULL, NULL) ==
              MM_SCRIPT_DISASSEMBLE_OPCODE);
        CHECK(mm_script_disassemble(script, MM_SCRIPT_KIDSPACE, version - 1, version - 1, NULL, NULL) ==
              MM_SCRIPT_DISASSEMBLE_VERSION);

        original = (MMU32)mm_script_word(script, 4);
        mm_script_set_word(script, 4, mm_signed_word(original & ~0xff0000UL));
        CHECK(mm_script_disassemble(script, MM_SCRIPT_KIDSPACE, version, version, NULL, NULL) ==
              MM_SCRIPT_DISASSEMBLE_VARIABLE_INSTRUCTION);
        mm_script_set_word(script, 4, mm_signed_word(original));
        mm_script_set_word(script, 5, 8);
        CHECK(mm_script_disassemble(script, MM_SCRIPT_KIDSPACE, version, version, NULL, NULL) ==
              MM_SCRIPT_DISASSEMBLE_LITERAL);
        mm_script_set_word(script, 5, 0);
        mm_script_set_word(script, 9, (MMI32)(VM_IMMEDIATES(1) | kopPrintStrStat));
        CHECK(mm_script_disassemble(script, MM_SCRIPT_KIDSPACE, version, version, NULL, NULL) ==
              MM_SCRIPT_DISASSEMBLE_INSTRUCTION);
        mm_script_release(script);
        CHECK(!host.collections_live);
    }
}

static unsigned lex_unit(const MMLexText *text, unsigned width, unsigned index)
{
    return width == 1 ? text->units.narrow[index] : text->units.wide[index];
}

static void check_lex_text(const MMLexText *text, unsigned width, const char *expected)
{
    unsigned i;
    CHECK(text->length == strlen(expected));
    for (i = 0; i < text->length; ++i)
        CHECK(lex_unit(text, width, i) == (unsigned char)expected[i]);
}

static void lexer_tokens(void)
{
    static const char tail[] =
        "#line 41 \"source\\\\file.cht\"\r\n"
        "alpha9>>=0xFFFFFFFF 08 'ABCD' \"A\\t\\101\\x42\\0\" /* join */ \"C\\\r\nD\" ; // skip\r\n"
        "\"folder\\new file\" next \"\\x263a\" ; \"\\xQ\" ignored\r\n"
        "done /* unterminated";
    unsigned char bytes[508 + sizeof(tail)];
    unsigned short wide[508 + sizeof(tail)];
    MMMemoryStream input;
    MMLexer lexer;
    MMLexToken token;
    MMLexText path;
    unsigned i, width;

    memset(bytes, ' ', 508);
    memcpy(bytes + 508, tail, sizeof(tail) - 1);
    for (i = 0; i < sizeof(bytes) - 1; ++i)
        wide[i] = bytes[i];
    for (width = 1; width <= 2; ++width)
    {
        CHECK(mm_memory_stream_init(&input, width == 1 ? (void *)bytes : (void *)wide,
                                    (sizeof(bytes) - 1) * width));
        CHECK(mm_lexer_init(&lexer, &input.stream, width, 1));
        CHECK(mm_lexer_next(&lexer, &token, NULL, NULL) && token.kind == ttName);
        check_lex_text(&token.text, width, "alpha9");
        CHECK(lexer.line == 41 && lexer.column == 6 && lexer.has_filename);
        check_lex_text(&lexer.filename, width, "source\\file.cht");
        CHECK(mm_lexer_next(&lexer, &token, NULL, NULL) && token.kind == ttAShr);
        CHECK(mm_lexer_next(&lexer, &token, NULL, NULL) && token.kind == ttLong && token.number == -1);
        CHECK(mm_lexer_next(&lexer, &token, NULL, NULL) && token.kind == ttError);
        CHECK(mm_lexer_next(&lexer, &token, NULL, NULL) && token.kind == ttLong && token.number == 8);
        CHECK(mm_lexer_next(&lexer, &token, NULL, NULL) && token.kind == ttLong && token.number == 0x41424344);
        CHECK(mm_lexer_next(&lexer, &token, NULL, NULL) && token.kind == ttString);
        check_lex_text(&token.text, width, "A\tABCD");
        CHECK(lexer.line == 41);
        CHECK(mm_lexer_next(&lexer, &token, NULL, NULL) && token.kind == ttSemi);
        CHECK(mm_lexer_path(&lexer, &path) && lexer.line == 42);
        check_lex_text(&path, width, "folder\\new file");
        CHECK(mm_lexer_next(&lexer, &token, NULL, NULL) && token.kind == ttName);
        check_lex_text(&token.text, width, "next");
        CHECK(mm_lexer_next(&lexer, &token, NULL, NULL) && token.kind == ttString && token.text.length == 1);
        CHECK(lex_unit(&token.text, width, 0) == (width == 1 ? 0x3aU : 0x263aU));
        CHECK(mm_lexer_next(&lexer, &token, NULL, NULL) && token.kind == ttSemi);
        CHECK(mm_lexer_next(&lexer, &token, NULL, NULL) && token.kind == ttError);
        CHECK(mm_lexer_next(&lexer, &token, NULL, NULL) && token.kind == ttName && lexer.line == 43);
        check_lex_text(&token.text, width, "done");
        CHECK(mm_lexer_next(&lexer, &token, NULL, NULL) && token.kind == ttError);
        CHECK(!mm_lexer_next(&lexer, &token, NULL, NULL) && token.kind == ttNil);
    }

    memset(bytes, 'a', sizeof(bytes));
    bytes[sizeof(bytes) - 1] = '+';
    CHECK(mm_memory_stream_init(&input, bytes, sizeof(bytes)));
    CHECK(mm_lexer_init(&lexer, &input.stream, 1, 0));
    CHECK(mm_lexer_next(&lexer, &token, NULL, NULL) && token.kind == ttName);
    CHECK(token.text.length == MM_LEX_TEXT_CAPACITY && lexer.column == sizeof(bytes) - 1);
    CHECK(mm_lexer_next(&lexer, &token, NULL, NULL) && token.kind == ttAdd);
    CHECK(!mm_lexer_next(&lexer, &token, NULL, NULL));

    CHECK(mm_memory_stream_init(&input, "\"a\"\"b\"", 6));
    CHECK(mm_lexer_init(&lexer, &input.stream, 1, 0));
    CHECK(mm_lexer_next(&lexer, &token, NULL, NULL) && token.kind == ttString);
    check_lex_text(&token.text, 1, "a");
    CHECK(mm_lexer_next(&lexer, &token, NULL, NULL) && token.kind == ttString);
    check_lex_text(&token.text, 1, "b");
}

static void chunky_tokens(void)
{
    static const char source[] =
        "SET LongName = - - 33 SET A = 0x7fffffff SET A++ A SET A-- A "
        "SET A = 0x80000003 SET A >>= 33 A SET A <<= -1 A "
        "SET A ^= -1 A SET A &= 3 A SET A |= 4 A SET A += LongName A "
        "SET A -= 41 A SET A *= 7 A SET A /= 3 A SET A = -7 SET A %= 3 A "
        "SET BYTE = 5 BYTE SET C = BYTE C CHUNK Chunk a set "
        "SET R = missing R SET A /= 0 A "
        "SET A = 0x80000000 SET A %= -1 A SET 123 tail SET Gap";
    static const struct Expected
    {
        int kind;
        MMI32 number;
        const char *name;
    } expected[] = {
        {ttLong, (-2147483647 - 1), "A"}, {ttLong, 2147483647, "A"},
        {ttLong, 0x40000001, "A"}, {ttLong, (-2147483647 - 1), "A"},
        {ttLong, 2147483647, "A"}, {ttLong, 3, "A"}, {ttLong, 7, "A"},
        {ttLong, 40, "A"}, {ttLong, -1, "A"}, {ttLong, -7, "A"},
        {ttLong, -2, "A"}, {ttLong, -1, "A"}, {ttModeByte, 0, "BYTE"},
        {ttLong, 5, "C"}, {ttChunk, 0, "CHUNK"}, {ttName, 0, "Chunk"},
        {ttName, 0, "a"}, {ttName, 0, "set"}, {ttError, 0, "missing"},
        {ttLong, 0, "R"}, {ttError, 0, ""}, {ttLong, -1, "A"},
        {ttError, 0, ""}, {ttLong, (-2147483647 - 1), "A"}, {ttError, 0, ""},
        {ttName, 0, "tail"}, {ttError, 0, ""}
    };
    static const char failed_insert[] = "SET First = 12 First SET Next = 7 Next";
    unsigned short wide[sizeof(source)];
    MMMemoryStream input;
    MMLexer base;
    MMChunkyLexer lexer;
    MMLexToken token;
    FixtureAllocator failure = {1, 1, 0};
    MMStorageAllocator allocator;
    unsigned i, width;

    for (i = 0; i < sizeof(source) - 1; ++i)
        wide[i] = (unsigned char)source[i];
    for (width = 1; width <= 2; ++width)
    {
        CHECK(mm_memory_stream_init(&input, width == 1 ? (const void *)source : (const void *)wide,
                                    (sizeof(source) - 1) * width));
        CHECK(mm_lexer_init(&base, &input.stream, width, 1));
        CHECK(mm_chunky_lexer_init(&lexer, width, NULL));
        for (i = 0; i < sizeof(expected) / sizeof(*expected); ++i)
        {
            CHECK(mm_chunky_lexer_next(&lexer, &base, &token, NULL, NULL) && token.kind == expected[i].kind);
            if (token.kind == ttLong)
                CHECK(token.number == expected[i].number);
            check_lex_text(&token.text, width, expected[i].name);
        }
        CHECK(!mm_chunky_lexer_next(&lexer, &base, &token, NULL, NULL) && token.kind == ttNil);
        mm_chunky_lexer_dispose(&lexer);
    }

    CHECK(mm_memory_stream_init(&input, failed_insert, sizeof(failed_insert) - 1));
    CHECK(mm_lexer_init(&base, &input.stream, 1, 1));
    allocator.context = &failure;
    allocator.resize = fixture_resize;
    allocator.release = fixture_release;
    CHECK(mm_chunky_lexer_init(&lexer, 1, &allocator));
    CHECK(mm_chunky_lexer_next(&lexer, &base, &token, NULL, NULL) && token.kind == ttError);
    CHECK(mm_chunky_lexer_next(&lexer, &base, &token, NULL, NULL) && token.kind == ttName);
    check_lex_text(&token.text, 1, "First");
    failure.fail = 0;
    CHECK(mm_chunky_lexer_next(&lexer, &base, &token, NULL, NULL) && token.kind == ttLong && token.number == 7);
    CHECK(!mm_chunky_lexer_next(&lexer, &base, &token, NULL, NULL));
    mm_chunky_lexer_dispose(&lexer);
    CHECK(failure.releases == 2);
}

static void chunky_modes(void)
{
    const MMChunkyFormats codes = {1, 2, 3, 4};
    MMChunkyFormat format = {smStz, 4, 2, 4};
    MMI32 number = -3;
    int sign = 0;
    unsigned char bytes[4], swapped[4];

    CHECK(!mm_chunky_clean_token(&format, &codes, ttSub, &number, &sign) && sign != 0);
    CHECK(!mm_chunky_clean_token(&format, &codes, ttModeStn, &number, &sign) && format.string_mode == smStn);
    CHECK(!mm_chunky_clean_token(&format, &codes, ttModeShort, &number, &sign) && format.number_bytes == 2);
    CHECK(!mm_chunky_clean_token(&format, &codes, ttMacBo, &number, &sign) && format.byte_order == 1);
    CHECK(!mm_chunky_clean_token(&format, &codes, ttMacOsk, &number, &sign) && format.os_kind == 3);
    CHECK(mm_chunky_clean_token(&format, &codes, ttLong, &number, &sign) && !sign && number == 3);
    CHECK(!mm_chunky_clean_token(&format, &codes, ttSub, &number, &sign));
    CHECK(!mm_chunky_clean_token(&format, &codes, ttSub, &number, &sign));
    CHECK(mm_chunky_clean_token(&format, &codes, ttName, &number, &sign) && sign != 0);
    CHECK(mm_chunky_clean_token(&format, &codes, ttLong, &number, &sign) && !sign && number == 3);
    CHECK(mm_chunky_write_number(4, 0, 0x12345678, bytes) == MM_CHUNKY_NUMBER_OK);
    CHECK(mm_chunky_write_number(4, 1, 0x12345678, swapped) == MM_CHUNKY_NUMBER_OK);
    CHECK(bytes[0] == swapped[3] && bytes[1] == swapped[2] && bytes[2] == swapped[1] && bytes[3] == swapped[0]);
    CHECK(mm_chunky_write_number(2, 0, 65535, bytes) == MM_CHUNKY_NUMBER_OK && bytes[0] == 255 && bytes[1] == 255);
    CHECK(mm_chunky_write_number(2, 1, -32767, bytes) == MM_CHUNKY_NUMBER_OK);
    CHECK(mm_chunky_write_number(2, 1, -32768, bytes) == MM_CHUNKY_NUMBER_SHORT_RANGE);
    CHECK(mm_chunky_write_number(1, 0, 256, bytes) == MM_CHUNKY_NUMBER_BYTE_RANGE && !bytes[0]);
}

typedef struct ChunkySourceTrace
{
    const MMChunkySourceToken *tokens;
    MMChunkyInput *input;
    size_t count, index;
    MMChunkyFormat format;
    MMChunkyFormats codes;
    int errors[8];
    unsigned error_count, files;
    const unsigned char *file_bytes;
    MMU32 file_length, file_offset;
    int file_refs, fail_read, open_status;
    FixtureAllocator payload_allocation;
    MMStorageAllocator payload_allocator;
    MMBlockFileServices payload_services;
    MMPieceBlockFiles payload_files;
    unsigned char wire[128];
    MMU32 wire_size;
    int saves, fail_save;
} ChunkySourceTrace;

static void chunky_import_paths(void)
{
    static const char paths[] = "\"media\\new/caf\xe9.bmp\" \"unchanged\\path\" unquoted";
    unsigned short wide[sizeof(paths) - 1];
    unsigned i, width;

    for (i = 0; i < sizeof(wide) / sizeof(*wide); ++i)
        wide[i] = (unsigned char)paths[i];
    for (width = 1; width <= 2; ++width)
    {
        MMMemoryStream stream;
        MMLexer lexer;
        MMChunkyInput input;
        MMChunkySourceToken token;
        MMLexText path;
        CHECK(mm_memory_stream_init(&stream, width == 1 ? (const void *)paths : (const void *)wide,
                                    (sizeof(paths) - 1) * width));
        CHECK(mm_lexer_init(&lexer, &stream.stream, width, 1));
        CHECK(mm_chunky_input_init(&input, &lexer, NULL));
        CHECK(mm_chunky_input_path(&input, '/', &path));
        check_lex_text(&path, width, "media/new/caf\xe9.bmp");
        CHECK(mm_chunky_input_path(&input, 0, &path));
        check_lex_text(&path, width, "unchanged\\path");
        CHECK(!mm_chunky_input_path(&input, '/', &path));
        CHECK(mm_chunky_input_next(&input, &token, MM_CHUNKY_READ_RAW) && token.kind == ttName);
        check_lex_text(&input.token.text, width, "unquoted");
        mm_chunky_input_dispose(&input);
    }
}

static void source_report(void *context, int error)
{
    ChunkySourceTrace *trace = context;
    CHECK(trace->error_count < sizeof(trace->errors) / sizeof(*trace->errors));
    trace->errors[trace->error_count++] = error;
}

static void chunky_input(void)
{
    static const char program[] =
        "; SET V = 7 SHORT MACBO -, V SCRIPT Return(V + 2); ENDCHUNK \"after\" \"script\" -";
    const MMChunkyFormats codes = {1, 2, 3, 4};
    const MMChunkyFormat format = {smStz, 4, 2, 4};
    const MMScriptCompileOptions options = {10, 10, 1, ttEndChunk, NULL, NULL};
    unsigned short wide[sizeof(program) - 1];
    unsigned i, width;

    for (i = 0; i < sizeof(wide) / sizeof(*wide); ++i)
        wide[i] = (unsigned char)program[i];
    for (width = 1; width <= 2; ++width)
    {
        Host host;
        MMMemoryStream stream;
        MMLexer lexer;
        MMChunkyInput input;
        MMScriptInput source = {NULL, mm_chunky_input_script, MM_SCRIPT_KIDSPACE};
        MMChunkySourceToken token;
        ChunkySourceTrace trace;
        MMLexText text;
        MMCompiledScript *script;
        MMScriptVM vm;

        init(&host);
        host.host.unit_bytes = width;
        memset(&trace, 0, sizeof(trace));
        CHECK(mm_memory_stream_init(&stream, width == 1 ? (const void *)program : (const void *)wide,
                                    (sizeof(program) - 1) * width));
        CHECK(mm_lexer_init(&lexer, &stream.stream, width, 1));
        CHECK(mm_chunky_input_init(&input, &lexer, NULL));
        input.format = format;
        input.codes = codes;
        input.context = &trace;
        input.report = source_report;
        CHECK(mm_chunky_input_next(&input, &token, MM_CHUNKY_READ_RAW) && token.kind == ttSemi);
        CHECK(mm_chunky_input_next(&input, &token, MM_CHUNKY_READ_CLEAN) && token.kind == ttLong && token.number == -7);
        CHECK(input.format.number_bytes == 2 && input.format.byte_order == 1 && !trace.error_count);
        CHECK(mm_chunky_input_next(&input, &token, MM_CHUNKY_READ_CLEAN) && token.kind == ttScript);

        source.context = &input;
        script = mm_script_compile_source(&host.host, &source, &options);
        CHECK(script && mm_script_vm_init(&vm, NULL, width, NULL, NULL, NULL) == MM_STORAGE_OK);
        CHECK(mm_script_vm_attach(&vm, script, 10, 10, NULL, 0));
        mm_script_release(script);
        CHECK(mm_script_vm_resume(&vm) && vm.result == 9);
        mm_script_vm_dispose(&vm);

        CHECK(mm_chunky_input_next(&input, &token, MM_CHUNKY_READ_CLEAN) && mm_chunky_copy_text(&text, &token, width));
        check_lex_text(&text, width, "afterscript");
        CHECK(!mm_chunky_input_next(&input, &token, MM_CHUNKY_READ_CLEAN_EOF));
        CHECK(trace.error_count == 1 && trace.errors[0] == ertSyntax);
        CHECK(!mm_chunky_input_next(&input, &token, MM_CHUNKY_READ_CLEAN));
        CHECK(trace.error_count == 2 && trace.errors[1] == ertEof);
        mm_chunky_input_dispose(&input);
        CHECK(!host.collections_live);
    }
}

static int source_read(void *context, MMChunkySourceToken *out, int mode)
{
    ChunkySourceTrace *trace = context;
    int sign = 0;
    if (trace->input)
        return mm_chunky_input_next(trace->input, out, mode);
    while (trace->index < trace->count)
    {
        *out = trace->tokens[trace->index++];
        if (mode == MM_CHUNKY_READ_RAW)
            return 1;
        if (out->kind == ttSemi || out->kind == ttComma)
            continue;
        if (mm_chunky_clean_token(&trace->format, &trace->codes, out->kind, &out->number, &sign))
        {
            if (sign)
                source_report(context, ertSyntax);
            return 1;
        }
    }
    if (mode == MM_CHUNKY_READ_CLEAN)
        source_report(context, ertEof);
    return 0;
}

static int source_has_error(void *context)
{
    return ((ChunkySourceTrace *)context)->error_count != 0;
}

static void source_retain_file(void *context, void *file)
{
    ChunkySourceTrace *trace = context;
    CHECK(file == trace && trace->file_refs > 0);
    ++trace->file_refs;
}

static void source_release_file(void *context, void *file)
{
    ChunkySourceTrace *trace = context;
    CHECK(file == trace && trace->file_refs > 0);
    --trace->file_refs;
}

static int source_read_file(void *context, void *file, MMU32 offset, void *bytes, size_t count)
{
    const ChunkySourceTrace *trace = context;
    CHECK(file == trace && trace->file_refs > 0);
    if (trace->fail_read || offset > trace->file_length || count > trace->file_length - offset)
        return 0;
    memcpy(bytes, trace->file_bytes + offset, count);
    return 1;
}

static void *source_no_temp(void *context)
{
    (void)context;
    return NULL;
}

static int source_no_write(void *context, void *file, MMU32 offset, const void *bytes, size_t count)
{
    (void)context;
    (void)file;
    (void)offset;
    (void)bytes;
    (void)count;
    return 0;
}

static int source_open_file(void *context, MMBlockFile *extent)
{
    ChunkySourceTrace *trace = context;
    ++trace->files;
    if (trace->open_status != MM_CHUNKY_FILE_OPENED)
        return trace->open_status;
    ++trace->file_refs;
    extent->file = trace;
    extent->offset = trace->file_offset;
    extent->length = trace->file_length - trace->file_offset;
    return MM_CHUNKY_FILE_OPENED;
}

static void source_init(MMChunkySource *source, ChunkySourceTrace *trace,
                        const MMChunkySourceToken *tokens, size_t count)
{
    const unsigned short one = 1;
    int big = *(const unsigned char *)&one == 0;
    memset(trace, 0, sizeof(*trace));
    trace->tokens = tokens;
    trace->count = count;
    trace->codes.mac_order = big ? 1 : 2;
    trace->codes.windows_order = big ? 2 : 1;
    trace->codes.mac_os_kind = MM_TEXT_MAC;
    trace->codes.windows_os_kind = MM_TEXT_WINDOWS;
    trace->format.string_mode = smStz;
    trace->format.number_bytes = 2;
    trace->format.byte_order = trace->codes.windows_order;
    trace->format.os_kind = MM_TEXT_WINDOWS;
    trace->file_bytes = (const unsigned char *)"\xfe";
    trace->file_length = 1;
    trace->payload_allocation.speculate = 1;
    trace->payload_allocator.context = &trace->payload_allocation;
    trace->payload_allocator.resize = fixture_resize;
    trace->payload_allocator.release = fixture_release;
    trace->payload_services.context = trace;
    trace->payload_services.retain = source_retain_file;
    trace->payload_services.release = source_release_file;
    trace->payload_services.read = source_read_file;
    trace->payload_services.create_temp = source_no_temp;
    trace->payload_services.write = source_no_write;
    trace->payload_files.files = &trace->payload_services;
    source->context = trace;
    source->next = source_read;
    source->report = source_report;
    source->has_error = source_has_error;
    source->open_file = source_open_file;
    source->format = &trace->format;
    source->unit_bytes = 1;
    source->native_encoding = MM_TEXT_WINDOWS;
    source->native_order = 1;
}

static void source_start_payload(ChunkySourceTrace *trace, MMPieceTable *payload)
{
    CHECK(mm_piece_table_init_block_files(payload, &trace->payload_allocator, &trace->payload_files, 1) == MM_DATA_OK);
}

static void chunky_file_input(void)
{
    static const unsigned char first[] = "#line 41 \"logical.cht\"\r\nCHUNK ";
    unsigned char bytes[MM_FILE_PIECE_COPY_LIMIT + 2];
    ChunkySourceTrace trace;
    MMChunkySource source;
    MMChunkyFileInput file;
    MMReadStream stream;
    MMLexer lexer;
    MMChunkyInput input;
    MMChunkySourceToken token;
    unsigned char ch;

    source_init(&source, &trace, NULL, 0);
    memset(&file, 0, sizeof(file));
    memset(bytes, ' ', sizeof(bytes));
    memcpy(bytes + 1, first, sizeof(first) - 1);
    trace.file_bytes = bytes;
    trace.file_length = sizeof(bytes);
    file.view.files = &trace.payload_services;
    file.view.extent.file = &trace;
    file.view.extent.offset = 1;
    file.view.extent.length = MM_FILE_PIECE_COPY_LIMIT - 1;
    trace.file_refs = 1;
    trace.fail_read = 1;
    CHECK(mm_chunky_file_stream(&file, &stream) == MM_DATA_IO && trace.file_refs == 1);
    trace.fail_read = 0;
    CHECK(mm_chunky_file_stream(&file, &stream) == MM_DATA_OK && !trace.file_refs);
    CHECK(stream.length == MM_FILE_PIECE_COPY_LIMIT - 1);
    CHECK(mm_read_exact(&stream, 0, &ch, 1) && ch == '#');
    CHECK(!mm_read_exact(&stream, stream.length, &ch, 1));
    mm_chunky_file_dispose(&file);

    file.view.extent.file = &trace;
    file.view.extent.length = MM_FILE_PIECE_COPY_LIMIT;
    trace.file_refs = 1;
    CHECK(mm_chunky_file_stream(&file, &stream) == MM_DATA_OK && trace.file_refs == 1);
    CHECK(mm_lexer_init(&lexer, &stream, 1, 1));
    CHECK(mm_chunky_input_init(&input, &lexer, NULL));
    input.context = &trace;
    input.report = source_report;
    CHECK(mm_chunky_input_next(&input, &token, MM_CHUNKY_READ_CLEAN_EOF) && token.kind == ttChunk);
    CHECK(lexer.line == 41 && lexer.has_filename);
    check_lex_text(&lexer.filename, 1, "logical.cht");

    trace.fail_read = 1;
    CHECK(!mm_chunky_input_next(&input, &token, MM_CHUNKY_READ_CLEAN_EOF));
    CHECK(!mm_chunky_input_next(&input, &token, MM_CHUNKY_READ_CLEAN));
    CHECK(lexer.read_failed && trace.error_count == 1 && trace.errors[0] == ertReadSource);
    mm_chunky_input_dispose(&input);
    mm_chunky_file_dispose(&file);
    CHECK(!trace.file_refs);
}

#define SOURCE_KIND(kind) {kind, 0, NULL, 0}
#define SOURCE_NUMBER(word) {ttLong, word, NULL, 0}
#define SOURCE_TEXT(text) {ttString, 0, text, sizeof(text) - 1}
#define SOURCE_COUNT(tokens) (sizeof(tokens) / sizeof(*(tokens)))

static void chunky_source_headers(void)
{
    static const MMChunkySourceToken good[] = {
        SOURCE_KIND(ttOpenParen), SOURCE_KIND(ttSub), SOURCE_KIND(ttModeShort), SOURCE_NUMBER(7),
        SOURCE_KIND(ttComma), SOURCE_TEXT("name"), SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttEndChunk)
    };
    static const MMChunkySourceToken bad[] = {
        SOURCE_KIND(ttOpenParen), SOURCE_TEXT("number"), SOURCE_NUMBER(3), SOURCE_KIND(ttName),
        SOURCE_KIND(ttSemi), SOURCE_KIND(ttModeByte), SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttEndChunk)
    };
    MMChunkySource source;
    ChunkySourceTrace trace;
    MMChunkyHeaderField fields[3];
    MMLexText name, omitted;

    memset(fields, 0, sizeof(fields));
    fields[1].text = &name;
    fields[2].text = &omitted;
    omitted.length = 1;
    source_init(&source, &trace, good, SOURCE_COUNT(good));
    CHECK(mm_chunky_parse_header(&source, fields, SOURCE_COUNT(fields)) == 2 && !trace.error_count);
    CHECK(fields[0].number == -7 && trace.index == 7 && trace.format.number_bytes == 2);
    check_lex_text(&name, 1, "name");
    CHECK(!omitted.length);

    fields[0].number = 42;
    omitted.length = 1;
    source_init(&source, &trace, bad, SOURCE_COUNT(bad));
    CHECK(mm_chunky_parse_header(&source, fields, SOURCE_COUNT(fields)) == -1);
    CHECK(trace.error_count == 4 && trace.errors[0] == ertNeedNumber && trace.errors[1] == ertNeedString &&
          trace.errors[2] == ertBadToken && trace.errors[3] == ertParenClose);
    CHECK(!fields[0].number && !name.length && omitted.length == 1);
    CHECK(trace.index == 7 && trace.format.number_bytes == 1);
}

static void chunky_source_payload(void)
{
    static const MMChunkySourceToken valid[] = {
        SOURCE_NUMBER(0x1234), SOURCE_KIND(ttMacBo), SOURCE_KIND(ttModeByte), SOURCE_NUMBER(0x10),
        SOURCE_KIND(ttBOr), SOURCE_NUMBER(3), SOURCE_KIND(ttAlign), SOURCE_NUMBER(5),
        SOURCE_KIND(ttFile), SOURCE_KIND(ttBo), SOURCE_KIND(ttMacOsk), SOURCE_KIND(ttOsk), SOURCE_KIND(ttEndChunk)
    };
    static const unsigned char expected[] = {0x12, 0x34, 0x13, 0, 0, 0xfe, 0, 1, 2, 2};
    static const MMChunkySourceToken bad_or[] = {
        SOURCE_NUMBER(1), SOURCE_KIND(ttBOr), SOURCE_KIND(ttModeLong), SOURCE_NUMBER(2), SOURCE_KIND(ttEndChunk)
    };
    static const MMChunkySourceToken align_range[] = {
        SOURCE_KIND(ttAlign), SOURCE_NUMBER(1), SOURCE_KIND(ttEndChunk)
    };
    static const MMChunkySourceToken single[] = {SOURCE_NUMBER(4), SOURCE_KIND(ttEndChunk)};
    static const MMChunkySourceToken file[] = {SOURCE_KIND(ttFile), SOURCE_KIND(ttEndChunk)};
    static const unsigned char long_file[2048] = {0xfe};
    MMChunkySource source;
    ChunkySourceTrace trace;
    MMChunkySourceToken token;
    MMPieceTable payload;
    unsigned char bytes[sizeof(expected)];

    source_init(&source, &trace, valid, SOURCE_COUNT(valid));
    source_start_payload(&trace, &payload);
    CHECK(source_read(&trace, &token, MM_CHUNKY_READ_CLEAN));
    CHECK(mm_chunky_parse_data(&source, &payload, &token) && token.kind == ttEndChunk);
    CHECK(payload.length == sizeof(expected) && mm_piece_table_read(&payload, 0, bytes, sizeof(bytes)) == MM_DATA_OK &&
          !memcmp(bytes, expected, sizeof(expected)));
    CHECK(trace.files == 1 && !trace.file_refs && !trace.error_count && trace.format.number_bytes == 1);
    CHECK(mm_piece_table_dispose(&payload) == MM_DATA_OK && !trace.file_refs);

    source_init(&source, &trace, bad_or, SOURCE_COUNT(bad_or));
    source_start_payload(&trace, &payload);
    CHECK(source_read(&trace, &token, MM_CHUNKY_READ_CLEAN));
    CHECK(mm_chunky_parse_data(&source, &payload, &token) && token.kind == ttError);
    CHECK(!payload.length && trace.index == 4 && trace.format.number_bytes == 4);
    CHECK(mm_piece_table_dispose(&payload) == MM_DATA_OK);

    source_init(&source, &trace, align_range, SOURCE_COUNT(align_range));
    source_start_payload(&trace, &payload);
    CHECK(source_read(&trace, &token, MM_CHUNKY_READ_CLEAN));
    CHECK(mm_chunky_parse_data(&source, &payload, &token) && token.kind == ttEndChunk);
    CHECK(!payload.length && trace.error_count == 1 && trace.errors[0] == ertBodyAlignRange);
    CHECK(mm_piece_table_dispose(&payload) == MM_DATA_OK);

    source_init(&source, &trace, single, SOURCE_COUNT(single));
    source_start_payload(&trace, &payload);
    trace.payload_allocation.fail = 1;
    CHECK(source_read(&trace, &token, MM_CHUNKY_READ_CLEAN));
    CHECK(mm_chunky_parse_data(&source, &payload, &token) && token.kind == ttEndChunk);
    CHECK(!payload.length && trace.error_count == 1 && trace.errors[0] == ertOom);
    CHECK(mm_piece_table_dispose(&payload) == MM_DATA_OK);

    source_init(&source, &trace, single, 1);
    source_start_payload(&trace, &payload);
    CHECK(source_read(&trace, &token, MM_CHUNKY_READ_CLEAN));
    CHECK(mm_chunky_parse_data(&source, &payload, &token) && token.kind == ttError);
    CHECK(!payload.length && !trace.error_count);
    CHECK(mm_piece_table_dispose(&payload) == MM_DATA_OK);

    source_init(&source, &trace, file, SOURCE_COUNT(file));
    trace.file_bytes = long_file;
    trace.file_length = sizeof(long_file);
    source_start_payload(&trace, &payload);
    trace.payload_allocation.fail = 1;
    CHECK(source_read(&trace, &token, MM_CHUNKY_READ_CLEAN));
    CHECK(mm_chunky_parse_data(&source, &payload, &token) && token.kind == ttEndChunk);
    CHECK(trace.files == 1 && !trace.file_refs && !payload.length && trace.error_count == 1 && trace.errors[0] == ertOom);
    CHECK(mm_piece_table_dispose(&payload) == MM_DATA_OK);
}

static void chunky_source_strings(void)
{
    static const unsigned char narrow[] = {2, 'X', 0xe9, 0};
    static const unsigned short wide[] = {2, 'X', 0x263a, 0};
    static const MMChunkySourceToken end[] = {SOURCE_KIND(ttEndChunk)};
    unsigned unit, mode, prefix, start, count;
    ChunkySourceTrace trace;
    MMChunkySource source;
    MMChunkySourceToken token;
    MMPieceTable payload;
    unsigned char bytes[10];
    const unsigned char *counted;

    for (unit = 1; unit <= 2; ++unit)
        for (mode = smStn; mode <= smSt; ++mode)
        {
            counted = unit == 1 ? narrow : (const unsigned char *)wide;
            source_init(&source, &trace, end, SOURCE_COUNT(end));
            source_start_payload(&trace, &payload);
            source.unit_bytes = unit;
            source.native_encoding = unit == 1 ? MM_TEXT_WINDOWS : MM_TEXT_UTF16_LE;
            trace.format.os_kind = unit == 1 ? MM_TEXT_MAC : MM_TEXT_UTF16_BE;
            trace.format.string_mode = mode;
            token.kind = ttString;
            token.number = 0;
            token.text = counted + unit;
            token.length = 2;
            CHECK(mm_chunky_parse_data(&source, &payload, &token) && token.kind == ttEndChunk);
            prefix = mode == smStn ? 2 : 0;
            start = mode == smSz ? unit : 0;
            count = mode == smSz || mode == smSt ? 3 : 4;
            CHECK(!trace.error_count && payload.length == prefix + count * unit);
            CHECK(mm_piece_table_read(&payload, 0, bytes, payload.length) == MM_DATA_OK);
            if (prefix)
                CHECK(bytes[0] == (unsigned char)source.native_encoding && bytes[1] == bytes[0]);
            CHECK(!memcmp(bytes + prefix, counted + start, count * unit));
            CHECK(mm_piece_table_dispose(&payload) == MM_DATA_OK);
        }
}

static int collection_write(void *context, MMU32 offset, const void *bytes, size_t count)
{
    ChunkySourceTrace *trace = context;
    CHECK(offset <= trace->wire_size && count <= trace->wire_size - offset);
    if (trace->fail_save && offset)
        return 0;
    memcpy(trace->wire + offset, bytes, count);
    return 1;
}

static int collection_save(void *context, MMU32 bytes, MMChunkyCollectionWrite write, void *collection)
{
    ChunkySourceTrace *trace = context;
    MMStorageWriter writer;
    CHECK(bytes <= sizeof(trace->wire));
    ++trace->saves;
    trace->wire_size = bytes;
    writer.context = trace;
    writer.length = bytes;
    writer.write_at = collection_write;
    return write(collection, &writer);
}

static void parse_chunky_collection(MMChunkySource *source, ChunkySourceTrace *trace, int kind)
{
    MMChunkyCollectionHost host;
    MMPieceTable payload;
    host.context = trace;
    host.allocator = NULL;
    host.trash_unused = 1;
    host.save = collection_save;
    source_start_payload(trace, &payload);
    mm_chunky_parse_collection(source, &payload, &host, kind);
    CHECK(mm_piece_table_dispose(&payload) == MM_DATA_OK && !trace->file_refs);
}

static void chunky_collections(void)
{
    static const MMChunkySourceToken array[] = {
        SOURCE_KIND(ttOpenParen), SOURCE_NUMBER(3), SOURCE_KIND(ttCloseParen),
        SOURCE_KIND(ttItem), SOURCE_KIND(ttModeByte), SOURCE_NUMBER(1), SOURCE_KIND(ttFree),
        SOURCE_KIND(ttItem), SOURCE_NUMBER(2), SOURCE_KIND(ttAlign), SOURCE_NUMBER(3),
        SOURCE_KIND(ttFree), SOURCE_KIND(ttEndChunk)
    };
    static const unsigned char array_rows[] = {1, 0, 0, 0xa3, 0xa3, 0xa3, 2, 0, 0};
    static const MMChunkySourceToken group[] = {
        SOURCE_KIND(ttOpenParen), SOURCE_NUMBER(0), SOURCE_KIND(ttCloseParen),
        SOURCE_KIND(ttItem), SOURCE_KIND(ttVar), SOURCE_KIND(ttModeByte), SOURCE_NUMBER(0xba),
        SOURCE_KIND(ttFree), SOURCE_KIND(ttItem), SOURCE_KIND(ttVar), SOURCE_NUMBER(0xda),
        SOURCE_NUMBER(0xdb), SOURCE_KIND(ttFree), SOURCE_KIND(ttEndChunk)
    };
    static const MMChunkySourceToken strings[] = {
        SOURCE_KIND(ttOpenParen), SOURCE_NUMBER(4), SOURCE_KIND(ttCloseParen),
        SOURCE_KIND(ttItem), SOURCE_TEXT("east"), SOURCE_KIND(ttModeByte), SOURCE_NUMBER(9),
        SOURCE_KIND(ttFree), SOURCE_KIND(ttItem), SOURCE_TEXT("west"), SOURCE_KIND(ttMacBo),
        SOURCE_KIND(ttMacOsk), SOURCE_KIND(ttEndChunk)
    };
    static const unsigned char table_rows[] = {
        0, 0, 0, 0, 9, 0, 0, 0, 255, 255, 255, 255, 0xa3, 0xa3, 0xa3, 0xa3, 0, 0, 0, 5, 0, 0, 0, 0
    };
    static const unsigned char table_strings[] = {4, 'e', 'a', 's', 't', 4, 'w', 'e', 's', 't'};
    static const MMChunkySourceToken file_row[] = {
        SOURCE_KIND(ttOpenParen), SOURCE_NUMBER(2048), SOURCE_KIND(ttCloseParen),
        SOURCE_KIND(ttItem), SOURCE_KIND(ttFile), SOURCE_KIND(ttEndChunk)
    };
    static const unsigned char long_file[2048] = {0xfe};
    ChunkySourceTrace trace;
    MMChunkySource source;
    MMMemoryStream wire;
    MMCollectionHeader header;
    MMU32 offset;
    MMI32 count;

    source_init(&source, &trace, array, SOURCE_COUNT(array));
    parse_chunky_collection(&source, &trace, ttAl);
    CHECK(!trace.error_count && trace.saves == 1);
    CHECK(mm_memory_stream_init(&wire, trace.wire, trace.wire_size));
    CHECK(mm_collection_header_read(&wire.stream, MM_COLLECTION_ALLOCATED_ARRAY, 1, &header) == MM_STORAGE_OK);
    CHECK(header.width == 3 && header.count == 3 && header.free_count == 1 && header.second_bytes == 1);
    CHECK(!memcmp(trace.wire + header.header_bytes, array_rows, sizeof(array_rows)));
    CHECK(trace.wire[header.header_bytes + header.first_bytes] == 5);

    source_init(&source, &trace, group, SOURCE_COUNT(group));
    parse_chunky_collection(&source, &trace, ttAg);
    CHECK(!trace.error_count && trace.saves == 1);
    CHECK(mm_memory_stream_init(&wire, trace.wire, trace.wire_size));
    CHECK(mm_collection_header_read(&wire.stream, MM_COLLECTION_GROUP, 1, &header) == MM_STORAGE_OK);
    CHECK(!header.width && header.count == 3 && header.free_count == 1 && header.first_bytes == 8);
    CHECK(mm_collection_group_read_row(&wire.stream, &header, 0, &offset, &count) == MM_STORAGE_OK);
    CHECK(!offset && count == 1 && trace.wire[header.header_bytes] == 0xba);
    CHECK(trace.wire[header.header_bytes + 1] == 0xa3 && trace.wire[header.header_bytes + 3] == 0xa3);
    CHECK(mm_collection_group_read_row(&wire.stream, &header, 1, &offset, &count) == MM_STORAGE_ARGUMENT);
    CHECK(mm_collection_group_read_row(&wire.stream, &header, 2, &offset, &count) == MM_STORAGE_OK);
    CHECK(offset == 4 && count == 2 && trace.wire[header.header_bytes + offset] == 0xda);
    CHECK(trace.wire[header.header_bytes + offset + 2] == 0xa3 &&
          trace.wire[header.header_bytes + offset + 3] == 0xa3);

    source_init(&source, &trace, strings, SOURCE_COUNT(strings));
    parse_chunky_collection(&source, &trace, ttAst);
    CHECK(!trace.error_count && trace.saves == 1);
    CHECK(mm_memory_stream_init(&wire, trace.wire, trace.wire_size));
    CHECK(mm_collection_header_read(&wire.stream, MM_COLLECTION_STRINGS, 1, &header) == MM_STORAGE_OK);
    CHECK(header.big_endian && header.system == MM_TEXT_MAC && header.width == 8 &&
          header.count == 3 && header.free_count == 1 && header.first_bytes == sizeof(table_strings));
    CHECK(!memcmp(trace.wire + header.header_bytes, table_strings, sizeof(table_strings)));
    CHECK(!memcmp(trace.wire + header.header_bytes + header.first_bytes, table_rows, sizeof(table_rows)));

    source_init(&source, &trace, array, SOURCE_COUNT(array));
    parse_chunky_collection(&source, &trace, ttGl);
    CHECK(!trace.saves && trace.error_count == 2 && trace.errors[0] == ertBadFree && trace.errors[1] == ertBadFree);

    source_init(&source, &trace, array, SOURCE_COUNT(array));
    trace.fail_save = 1;
    parse_chunky_collection(&source, &trace, ttAl);
    CHECK(trace.saves == 1 && trace.error_count == 1 && trace.errors[0] == ertOom);

    source_init(&source, &trace, file_row, SOURCE_COUNT(file_row));
    trace.file_bytes = long_file;
    trace.file_length = sizeof(long_file);
    trace.fail_read = 1;
    parse_chunky_collection(&source, &trace, ttGl);
    CHECK(trace.files == 1 && !trace.saves && trace.error_count == 1 && trace.errors[0] == ertOpenFile);
}

typedef struct AssemblyFile
{
    unsigned char bytes[4096];
    MMU32 length, flags;
    int refs;
} AssemblyFile;

typedef struct ChunkyAssemblyArchive
{
    MMChunkArchive *owner;
    AssemblyFile file;
} ChunkyAssemblyArchive;

typedef struct ChunkyAssemblyTrace
{
    ChunkySourceTrace source;
    ChunkyAssemblyArchive root;
    AssemblyFile input_file, temp, subfiles[2];
    MMBlockFileServices files;
    const MMScriptHost *script_host;
    const MMBitmapImportHost *bitmap_host;
    const MMPictureImportHost *picture_host;
    int script_errors, script_error;
    int import_refs, path_errors;
    int reject_picture, picture_opens, picture_live, picture_reads;
    int subfile_name, name_requests, subfile_issues;
    int children, released, release_order[2], pack_calls, save_errors;
    int fail_name, fail_open, fail_resize_child, fail_save;
    int destination_creates, destination_releases, destination_deletes, setup_issue, fail_destination;
    int input_refs_at_create, temp_refs_at_create;
    int fail_input_open, fail_input_read, short_translation;
    int fail_destination_resize;
} ChunkyAssemblyTrace;

static MMU32 assembly_errors(void *context)
{
    return ((ChunkyAssemblyTrace *)context)->source.error_count;
}

static void assembly_retain(void *context, void *file)
{
    AssemblyFile *f = file;
    (void)context;
    CHECK(f->refs > 0);
    ++f->refs;
}

static void assembly_release_file(void *context, void *file)
{
    ChunkyAssemblyTrace *trace = context;
    AssemblyFile *f = file;
    CHECK(f->refs > 0);
    if (!--f->refs && f != &trace->root.file && f != &trace->temp && f != &trace->input_file)
    {
        CHECK((f == &trace->subfiles[0] || f == &trace->subfiles[1]) && trace->released < trace->children);
        trace->release_order[trace->released++] = (int)(f - trace->subfiles);
    }
}

static void *assembly_temp_file(void *context)
{
    ChunkyAssemblyTrace *trace = context;
    CHECK(!trace->temp.refs);
    trace->temp.refs = 1;
    trace->temp.length = 0;
    return &trace->temp;
}

static int assembly_read(void *context, void *file, MMU32 offset, void *bytes, size_t count)
{
    const ChunkyAssemblyTrace *trace = context;
    const AssemblyFile *f = file;
    CHECK(f->refs > 0);
    if (f == &trace->input_file && trace->fail_input_read && count > 2)
        return 0;
    if (offset > f->length || count > f->length - offset)
        return 0;
    memcpy(bytes, f->bytes + offset, count);
    return 1;
}

static int assembly_write(void *context, void *file, MMU32 offset, const void *bytes, size_t count)
{
    const ChunkyAssemblyTrace *trace = context;
    AssemblyFile *f = file;
    CHECK(f->refs > 0 && offset <= sizeof(f->bytes) && count <= sizeof(f->bytes) - offset);
    if (trace->import_refs >= 0 && f == &trace->root.file && offset == MM_CHUNK_PREFIX_BYTES)
        CHECK(trace->source.file_refs == trace->import_refs);
    if (trace->fail_save && f == &trace->root.file && !offset)
        return 0;
    memcpy(f->bytes + offset, bytes, count);
    if (offset + count > f->length)
        f->length = offset + (MMU32)count;
    return 1;
}

static int assembly_size(void *context, void *file, MMU32 *bytes)
{
    const AssemblyFile *f = file;
    (void)context;
    CHECK(f->refs > 0);
    *bytes = f->length;
    return 1;
}

static int assembly_resize(void *context, void *file, MMU32 bytes)
{
    const ChunkyAssemblyTrace *trace = context;
    AssemblyFile *f = file;
    CHECK(f->refs > 0 && bytes <= sizeof(f->bytes));
    if (trace->fail_resize_child && f == &trace->subfiles[trace->fail_resize_child - 1] &&
        bytes == MM_CHUNK_PREFIX_BYTES)
        return 0;
    if (trace->fail_destination_resize && f == &trace->root.file && bytes == MM_CHUNK_PREFIX_BYTES)
        return 0;
    if (bytes > f->length)
        memset(f->bytes + f->length, 0, bytes - f->length);
    f->length = bytes;
    return 1;
}

static int assembly_flags(void *context, void *file, MMU32 *flags)
{
    const AssemblyFile *f = file;
    (void)context;
    CHECK(f->refs > 0);
    *flags = f->flags;
    return 1;
}

static const MMChunkOwnerRead *assembly_reader(const ChunkyAssemblyArchive *archive)
{
    return mm_chunk_archive_reader(archive->owner);
}

static void assembly_open(ChunkyAssemblyTrace *trace, ChunkyAssemblyArchive *archive)
{
    const MMChunkOwnerFileIO io = {0};
    const MMChunkWriteOptions write = {65535, MM_TEXT_WINDOWS, 1, NULL};
    MMChunkPayloadServices payloads = {0};
    MMChunkReopenState *state;
    payloads.handles = mm_chunk_handle_services();
    payloads.files = &trace->files;
    archive->owner = mm_chunk_archive_new(0, NULL, &io, &payloads, 32, NULL, &write);
    CHECK(archive->owner);
    state = &assembly_reader(archive)->storage->owner->files;
    state->main_file = &archive->file;
    state->main_end = archive->file.length = MM_CHUNK_PREFIX_BYTES;
    archive->file.flags = MM_FILE_WRITE | MM_FILE_DENY_READ | MM_FILE_DENY_WRITE;
    archive->file.refs = 1;
    CHECK(mm_chunk_reader_create_index(assembly_reader(archive)) == MM_CHUNK_OK);
}

static void assembly_close(ChunkyAssemblyArchive *archive)
{
    CHECK(mm_chunk_archive_close(archive->owner) == MM_CHUNK_OK);
    CHECK(!archive->file.refs);
    archive->owner = NULL;
}

static void assembly_payload_error(void *context, int error, const char *detail)
{
    ChunkyAssemblyTrace *trace = context;
    CHECK(error == ertPackedFile && !strcmp(detail, "bad packed file"));
    source_report(&trace->source, error);
}

static int assembly_pack(void *context, void **handle)
{
    ChunkyAssemblyTrace *trace = context;
    CHECK(*handle && !trace->picture_live);
    ++trace->pack_calls;
    return 0;
}

static void assembly_save_error(void *context, int missing_main)
{
    ChunkyAssemblyTrace *trace = context;
    CHECK(trace->children == trace->released && !missing_main);
    ++trace->save_errors;
}

static void assembly_script_error(void *context, int reason)
{
    ChunkyAssemblyTrace *trace = context;
    ++trace->script_errors;
    trace->script_error = reason;
}

static MMChunkyImportPath assembly_resolve_path(void *context)
{
    ChunkyAssemblyTrace *trace = context;
    MMChunkyImportPath path = {0};
    ++trace->source.files;
    if (trace->source.open_status != MM_CHUNKY_FILE_BAD_PATH)
    {
        path.file = &trace->source;
        path.native = trace;
    }
    return path;
}

static void assembly_path_error(void *context, int error, void *filename)
{
    ChunkyAssemblyTrace *trace = context;
    CHECK(filename == trace && error == ertReadBitmap);
    ++trace->path_errors;
    source_report(&trace->source, error);
}

static const MMBitmapImportHost *assembly_bitmap_host(void *context)
{
    return ((ChunkyAssemblyTrace *)context)->bitmap_host;
}

static int assembly_subfile_name(void *context, void *basis, void *scratch)
{
    ChunkyAssemblyTrace *trace = context;
    CHECK(!basis && scratch == &trace->subfile_name);
    ++trace->name_requests;
    trace->subfile_name = trace->children;
    return !trace->fail_name;
}

static void *assembly_open_file(void *context, void *path, MMU32 flags, int create)
{
    ChunkyAssemblyTrace *trace = context;
    AssemblyFile *file;
    if (!create)
    {
        if (path == &trace->root)
        {
            file = &trace->root.file;
            CHECK(flags == MM_FILE_DENY_WRITE && !file->refs);
            if (trace->fail_open)
                return NULL;
            file->flags = flags;
            file->refs = 1;
            return file;
        }
        CHECK(path == &trace->input_file && flags == MM_FILE_DENY_WRITE && !trace->input_file.refs);
        if (trace->fail_input_open)
            return NULL;
        trace->input_file.refs = 1;
        return &trace->input_file;
    }
    if (trace->fail_open)
        return NULL;
    if (path == &trace->root)
    {
        CHECK(flags == (MM_FILE_WRITE | MM_FILE_DENY_READ | MM_FILE_DENY_WRITE));
        file = &trace->root.file;
    }
    else
    {
        CHECK(path == &trace->subfile_name && trace->subfile_name == trace->children && trace->children < 2 &&
              flags == (MM_FILE_WRITE | MM_FILE_DENY_READ | MM_FILE_DENY_WRITE | MM_FILE_TEMP));
        file = &trace->subfiles[trace->children++];
    }
    CHECK(!file->refs && !file->length);
    file->flags = flags;
    file->refs = 1;
    return file;
}

static void assembly_subfile_issue(void *context, int issue)
{
    ChunkyAssemblyTrace *trace = context;
    CHECK(issue == MM_CONTAINER_CREATE_FAILED);
    ++trace->subfile_issues;
}

static void init_assembly_files(ChunkyAssemblyTrace *trace)
{
    static const MMBlockFileNames names = {
        NULL, NULL, NULL, NULL, NULL, assembly_open_file, assembly_subfile_name, NULL, NULL, NULL
    };
    memset(trace, 0, sizeof(*trace));
    trace->import_refs = -1;
    trace->setup_issue = -1;
    trace->files.context = trace;
    trace->files.retain = assembly_retain;
    trace->files.release = assembly_release_file;
    trace->files.create_temp = assembly_temp_file;
    trace->files.read = assembly_read;
    trace->files.write = assembly_write;
    trace->files.size = assembly_size;
    trace->files.resize = assembly_resize;
    trace->files.get_flags = assembly_flags;
    trace->files.names = &names;
}

static void init_assembly_trace(ChunkyAssemblyTrace *trace)
{
    init_assembly_files(trace);
    assembly_open(trace, &trace->root);
}

#define TEST_ASSEMBLY_CREATOR 0x41534d42UL

static MMChunkyAssemblyHost assembly_host(ChunkyAssemblyTrace *trace)
{
    MMChunkyAssemblyHost host;
    memset(&host, 0, sizeof(host));
    host.context = trace;
    host.payload_files = &trace->source.payload_files;
    host.creator = TEST_ASSEMBLY_CREATOR;
    host.archive_path_scratch = &trace->subfile_name;
    host.error_count = assembly_errors;
    host.error_detail = assembly_payload_error;
    host.pack = assembly_pack;
    host.script_host = trace->script_host;
    host.script_input.context = trace->source.input;
    host.script_input.next = trace->source.input ? mm_chunky_input_script : NULL;
    host.script_options.version = host.script_options.compatible = 10;
    host.script_options.diagnostic = assembly_script_error;
    host.script_options.diagnostic_context = trace;
    host.import_path_context = trace;
    host.resolve_import_path = assembly_resolve_path;
    host.import_path_error = assembly_path_error;
    host.bitmap_host = assembly_bitmap_host;
    host.picture_host = trace->picture_host;
    host.save_error = assembly_save_error;
    host.subfile_issue = assembly_subfile_issue;
    return host;
}

static void compile_assembly(const MMChunkySource *source, ChunkyAssemblyTrace *trace)
{
    const MMChunkyAssemblyHost host = assembly_host(trace);
    mm_chunky_assemble(source, &host, assembly_reader(&trace->root));
    CHECK(trace->children == trace->released && !trace->source.file_refs && !trace->temp.refs && !trace->picture_live);
}

static void check_assembly_saved(const AssemblyFile *file)
{
    MMMemoryStream view;
    MMChunkHeader header;
    CHECK(mm_memory_stream_init(&view, file->bytes, file->length));
    CHECK(mm_chunk_read_header(&view.stream, &header) == MM_CHUNK_OK &&
          header.creator == TEST_ASSEMBLY_CREATOR && header.system == MM_TEXT_WINDOWS);
}

static void assembly_named_open_issue(void *context, int issue)
{
    ChunkyAssemblyTrace *trace = context;
    CHECK(issue == MM_CONTAINER_OPEN_FAILED && !trace->root.file.refs);
    ++trace->subfile_issues;
}

static void chunky_named_archive(void)
{
    ChunkyAssemblyTrace trace;
    MMChunkPayloadServices payloads = {0};
    MMChunkArchiveProfile profile = {0};
    MMChunkySource source;
    const MMChunkOwnerRead *reader;
    MMU32 length;
    payloads.files = &trace.files;
    payloads.handles = mm_chunk_handle_services();
    profile.payloads = &payloads;
    profile.max_name_bytes = 32;
    profile.write.max_references = 65535;
    profile.write.system = MM_TEXT_WINDOWS;

    init_assembly_files(&trace);
    trace.root.owner = mm_chunk_archive_create_named(&profile, &trace.root, 0, &trace, assembly_subfile_issue);
    CHECK(trace.root.owner && trace.root.file.length == MM_CHUNK_PREFIX_BYTES && trace.root.file.refs == 1);
    source_init(&source, &trace.source, NULL, 0);
    compile_assembly(&source, &trace);
    CHECK(!trace.source.error_count && !trace.subfile_issues);
    check_assembly_saved(&trace.root.file);
    assembly_close(&trace.root);

    length = trace.root.file.length;
    trace.root.owner = mm_chunk_archive_open_named(&profile, &trace.root, 0, &trace, assembly_named_open_issue);
    CHECK(trace.root.owner && trace.root.file.refs == 1 && trace.root.file.flags == MM_FILE_DENY_WRITE);
    reader = assembly_reader(&trace.root);
    CHECK(reader->storage->owner->files.index && reader->storage->owner->files.main_end == MM_CHUNK_PREFIX_BYTES);
    assembly_close(&trace.root);
    CHECK(!trace.root.file.refs && !trace.subfile_issues && trace.root.file.length == length);

    trace.fail_open = 1;
    CHECK(!mm_chunk_archive_open_named(&profile, &trace.root, 0, &trace, assembly_named_open_issue));
    CHECK(trace.subfile_issues == 1 && !trace.root.file.refs);
    trace.fail_open = 0;
    trace.root.file.length = MM_CHUNK_PREFIX_BYTES - 1;
    CHECK(!mm_chunk_archive_open_named(&profile, &trace.root, 0, &trace, assembly_named_open_issue));
    CHECK(trace.subfile_issues == 2 && !trace.root.file.refs);

    init_assembly_files(&trace);
    trace.fail_open = 1;
    CHECK(!mm_chunk_archive_create_named(&profile, &trace.root, 0, &trace, assembly_subfile_issue));
    CHECK(trace.subfile_issues == 1 && !trace.root.file.refs);

    init_assembly_files(&trace);
    trace.fail_destination_resize = 1;
    CHECK(!mm_chunk_archive_create_named(&profile, &trace.root, 0, &trace, assembly_subfile_issue));
    CHECK(trace.subfile_issues == 1 && !trace.root.file.refs);
}

static void compile_source_error(void *context, int error)
{
    ChunkyAssemblyTrace *trace = context;
    source_report(&trace->source, error);
}

static void compile_setup_issue(void *context, int issue)
{
    ChunkyAssemblyTrace *trace = context;
    CHECK(trace->setup_issue == -1 && !trace->root.owner);
    trace->setup_issue = issue;
}

static MMChunkyDestination compile_create_destination(void *context, void *path)
{
    ChunkyAssemblyTrace *trace = context;
    MMChunkyDestination destination = {0};
    CHECK(path == &trace->root && !trace->root.owner);
    ++trace->destination_creates;
    trace->input_refs_at_create = trace->input_file.refs;
    trace->temp_refs_at_create = trace->temp.refs;
    if (!trace->fail_destination)
    {
        assembly_open(trace, &trace->root);
        destination.owner = &trace->root;
        destination.reader = assembly_reader(&trace->root);
    }
    return destination;
}

static void compile_release_destination(void *context, void *owner)
{
    ChunkyAssemblyTrace *trace = context;
    CHECK(owner == &trace->root && trace->root.owner && !trace->destination_deletes);
    ++trace->destination_releases;
    assembly_close(&trace->root);
}

static void compile_delete_destination(void *context, void *path)
{
    ChunkyAssemblyTrace *trace = context;
    CHECK(path == &trace->root && !trace->root.owner && !trace->root.file.refs && trace->destination_releases == 1);
    ++trace->destination_deletes;
}

static MMChunkyCompileHost compile_fixture_host(ChunkyAssemblyTrace *trace, unsigned width)
{
    MMChunkyCompileHost host = {0};
    MMChunkySource source;
    source_init(&source, &trace->source, NULL, 0);
    host.assembly = assembly_host(trace);
    host.lexer_allocator = &trace->source.payload_allocator;
    host.unit_bytes = width;
    host.format = trace->source.format;
    host.codes = trace->source.codes;
    host.report = compile_source_error;
    host.setup_error = compile_setup_issue;
    host.create_destination = compile_create_destination;
    host.release_destination = compile_release_destination;
    host.delete_destination = compile_delete_destination;
    return host;
}

static void *compile_transaction(ChunkyAssemblyTrace *trace, const char *text, unsigned width)
{
    const MMChunkyCompileHost host = compile_fixture_host(trace, width);
    MMChunkyCompileWorkspace workspace;
    MMMemoryStream stream;
    void *result;
    CHECK(mm_memory_stream_init(&stream, text, strlen(text)));
    result = mm_chunky_compile(&workspace, &stream.stream, &trace->root, &host);
    CHECK(!workspace.root && !workspace.reader && !workspace.input.base && !workspace.source_file);
    return result;
}

static void chunky_compile_transaction(void)
{
    static const char valid[] = "SET V = 9 CHUNK('DATA', 1) BYTE V ENDCHUNK\n"
                                "CHUNK('GLOP', 1) SCRIPT Return(V + 2); ENDCHUNK\n";
    static const char invalid[] = "SET V = 9 CHUNK('DATA', 1) BYTE 300 ENDCHUNK\n";
    ChunkyAssemblyTrace trace;
    Host scripts;
    MMChunkAccess access;
    MMChunkEntry data;
    MMScriptVM vm;
    MMCompiledScript *script;
    const MMChunkOwnerRead *reader;

    init(&scripts);
    init_assembly_files(&trace);
    trace.script_host = &scripts.host;
    CHECK(compile_transaction(&trace, valid, 1) == &trace.root);
    CHECK(trace.destination_creates == 1 && !trace.destination_releases && !trace.destination_deletes &&
          !trace.source.error_count && trace.setup_issue == -1 && trace.source.payload_allocation.releases == 2);
    check_assembly_saved(&trace.root.file);
    reader = assembly_reader(&trace.root);
    access = mm_chunk_owner_access(reader->storage);
    CHECK(access.count == 2 && mm_chunk_at(&access, 0, &data) == MM_CHUNK_OK &&
          data.type == 0x44415441UL && data.bytes == 1 && trace.root.file.bytes[data.offset] == 9);
    script = mm_script_resource_archive(&access, &reader->payloads, (void *)reader, 0x474c4f50UL, 1, &scripts.host);
    CHECK(script && mm_script_vm_init(&vm, NULL, 1, NULL, NULL, NULL) == MM_STORAGE_OK);
    CHECK(mm_script_vm_attach(&vm, script, 10, 10, NULL, 0));
    mm_script_release(script);
    CHECK(mm_script_vm_resume(&vm) && vm.result == 11);
    mm_script_vm_dispose(&vm);
    assembly_close(&trace.root);
    CHECK(!scripts.collections_live);

    init_assembly_files(&trace);
    CHECK(!compile_transaction(&trace, valid, 3));
    CHECK(!trace.destination_creates && !trace.destination_releases && !trace.destination_deletes &&
          trace.setup_issue == MM_CHUNKY_COMPILE_SOURCE_SETUP);

    init_assembly_files(&trace);
    trace.fail_destination = 1;
    CHECK(!compile_transaction(&trace, valid, 1));
    CHECK(trace.destination_creates == 1 && !trace.destination_releases && !trace.destination_deletes &&
          trace.setup_issue == MM_CHUNKY_COMPILE_DESTINATION_CREATE);

    init_assembly_files(&trace);
    CHECK(!compile_transaction(&trace, invalid, 1));
    CHECK(trace.source.error_count == 1 && trace.source.errors[0] == ertRangeByte &&
          trace.source.payload_allocation.releases == 2 && trace.destination_creates == 1 &&
          trace.destination_releases == 1 && trace.destination_deletes == 1);

    init_assembly_files(&trace);
    trace.fail_save = 1;
    CHECK(!compile_transaction(&trace, "", 1));
    CHECK(trace.save_errors == 1 && trace.source.error_count == 1 && trace.source.errors[0] == ertOom &&
          trace.destination_releases == 1 && trace.destination_deletes == 1);
}

typedef struct CompileDiagnosticLines
{
    unsigned width, count;
    const char *const *expected;
    unsigned expected_count;
} CompileDiagnosticLines;

static void compile_diagnostic_line(void *context, const void *text)
{
    CompileDiagnosticLines *lines = context;
    const char *expected;
    size_t index, length;
    CHECK(lines->count < lines->expected_count);
    expected = lines->expected[lines->count++];
    length = strlen(expected);
    for (index = 0; index <= length; ++index)
    {
        const unsigned actual = lines->width == 1 ? ((const unsigned char *)text)[index]
                                                   : ((const unsigned short *)text)[index];
        CHECK(actual == (unsigned char)expected[index]);
    }
}

static void chunky_compile_diagnostics(void)
{
    static const char input[] = "CHUNK('DATA', 1) ALIGN 1 ENDCHUNK\r\n";
    static const char *const expected[] = {
        "scratch.cht(1:24) : error : Alignment parameter out of range : legal range for alignment is (2, 1024)",
        "Too many errors - compilation aborted"
    };
    unsigned char name[] = "\013scratch.cht";
    unsigned short wide_input[sizeof(input) - 1], wide_name[sizeof(name)];
    unsigned width, index;
    for (index = 0; index < sizeof(input) - 1; ++index)
        wide_input[index] = (unsigned char)input[index];
    for (index = 0; index < sizeof(name); ++index)
        wide_name[index] = name[index];

    for (width = 1; width <= 2; ++width)
    {
        ChunkyAssemblyTrace trace;
        CompileDiagnosticLines lines = {0};
        MMChunkyCompileDiagnostics diagnostics = {0};
        MMChunkyCompileHost host;
        MMChunkyCompileWorkspace workspace;
        MMMemoryStream stream;
        MMU32 count = 100;
        init_assembly_files(&trace);
        host = compile_fixture_host(&trace, width);
        host.report = NULL;
        host.assembly.error_count = NULL;
        host.assembly.error_limit = NULL;
        lines.width = width;
        lines.expected = expected;
        lines.expected_count = sizeof(expected) / sizeof(*expected);
        diagnostics.source_name.buffer = width == 1 ? (void *)name : (void *)wide_name;
        diagnostics.source_name.unit = width;
        diagnostics.error_count = &count;
        diagnostics.context = &lines;
        diagnostics.write_line = compile_diagnostic_line;
        host.diagnostics = &diagnostics;
        CHECK(mm_memory_stream_init(&stream, width == 1 ? (const void *)input : (const void *)wide_input,
                                    (sizeof(input) - 1) * width));
        CHECK(!mm_chunky_compile(&workspace, &stream.stream, &trace.root, &host));
        CHECK(count == 101 && lines.count == lines.expected_count && trace.source.error_count == 0);
        CHECK(trace.destination_releases == 1 && trace.destination_deletes == 1);
    }
}

static MMI32 compile_translate_input(void *context, const void *data, MMU32 bytes,
                                     int encoding, void *output, MMU32 capacity)
{
    const ChunkyAssemblyTrace *trace = context;
    const unsigned char *input = data;
    unsigned char *text = output;
    MMU32 i, units = bytes / 2;
    CHECK(encoding == MM_TEXT_UTF16_LE && !(bytes % 2));
    if (!output)
        return (MMI32)units;
    CHECK(capacity == units);
    for (i = 0; i < units; ++i)
    {
        CHECK(input[i * 2 + 1] == 0);
        text[i] = input[i * 2];
    }
    return (MMI32)units - trace->short_translation;
}

static void *compile_file_transaction(ChunkyAssemblyTrace *trace)
{
    MMChunkyCompileHost host = compile_fixture_host(trace, 1);
    MMChunkyCompileWorkspace workspace;
    MMPieceBlockFiles files = {0};
    MMFileTextConverter converter = {
        NULL, MM_TEXT_WINDOWS, MM_TEXT_WINDOWS, MM_TEXT_UTF16_LE, 0, 1, compile_translate_input
    };
    void *result;
    files.files = &trace->files;
    host.assembly.payload_files = &files;
    converter.context = trace;
    result = mm_chunky_compile_file(&workspace, &trace->input_file, &trace->root, &converter, &host);
    CHECK(!workspace.root && !workspace.reader && !workspace.input.base && !workspace.source_file);
    CHECK(!trace->input_file.refs && !trace->temp.refs);
    return result;
}

static void compile_set_wide_input(AssemblyFile *file, const char *source, MMU32 count)
{
    MMU32 i;
    CHECK(count <= (sizeof(file->bytes) - 2) / 2);
    file->bytes[0] = 0xff;
    file->bytes[1] = 0xfe;
    for (i = 0; i < count; ++i)
    {
        file->bytes[2 + i * 2] = (unsigned char)source[i];
        file->bytes[3 + i * 2] = 0;
    }
    file->length = 2 + count * 2;
}

static void chunky_compile_file_transaction(void)
{
    static const char text[] = "CHUNK('DATA', 1) BYTE 9 ENDCHUNK\n";
    ChunkyAssemblyTrace trace;
    AssemblyFile *source = &trace.input_file;
    MMChunkAccess access;
    MMChunkEntry entry;

    init_assembly_files(&trace);
    compile_set_wide_input(source, text, sizeof(text) - 1);
    CHECK(compile_file_transaction(&trace) == &trace.root);
    CHECK(trace.setup_issue == -1 && trace.destination_creates == 1 && !trace.input_refs_at_create &&
          !trace.temp_refs_at_create && trace.temp.length == sizeof(text) - 1);
    check_assembly_saved(&trace.root.file);
    access = mm_chunk_owner_access(assembly_reader(&trace.root)->storage);
    CHECK(access.count == 1 && mm_chunk_at(&access, 0, &entry) == MM_CHUNK_OK && entry.bytes == 1 &&
          trace.root.file.bytes[entry.offset] == 9);
    assembly_close(&trace.root);

    init_assembly_files(&trace);
    source->length = MM_FILE_PIECE_COPY_LIMIT;
    memset(source->bytes, ' ', source->length);
    memcpy(source->bytes, text, sizeof(text) - 1);
    CHECK(compile_file_transaction(&trace) == &trace.root);
    CHECK(trace.destination_creates == 1 && trace.input_refs_at_create == 1 && !trace.temp.length);
    check_assembly_saved(&trace.root.file);
    assembly_close(&trace.root);

    init_assembly_files(&trace);
    trace.fail_input_open = 1;
    CHECK(!compile_file_transaction(&trace) && trace.setup_issue == MM_CHUNKY_COMPILE_SOURCE_OPEN);
    CHECK(!trace.destination_creates && !trace.destination_deletes);

    init_assembly_files(&trace);
    trace.short_translation = 1;
    compile_set_wide_input(source, text, sizeof(text) - 1);
    CHECK(!compile_file_transaction(&trace) && trace.setup_issue == MM_CHUNKY_COMPILE_SOURCE_TRANSLATION_SIZE);
    CHECK(!trace.destination_creates && !trace.destination_deletes);

    init_assembly_files(&trace);
    source->length = sizeof(text) - 1;
    memcpy(source->bytes, text, source->length);
    trace.fail_input_read = 1;
    CHECK(!compile_file_transaction(&trace) && trace.setup_issue == -1);
    CHECK(!trace.destination_creates && !trace.destination_deletes);

    init_assembly_files(&trace);
    source->length = MM_FILE_PIECE_COPY_LIMIT;
    memset(source->bytes, ' ', source->length);
    trace.fail_destination = 1;
    CHECK(!compile_file_transaction(&trace) && trace.setup_issue == MM_CHUNKY_COMPILE_DESTINATION_CREATE);
    CHECK(trace.destination_creates == 1 && trace.input_refs_at_create == 1 && !trace.destination_deletes);
}

static void *open_compile_archive_file(void *context, void *path, MMU32 flags, int create)
{
    ChunkyAssemblyTrace *trace = context;
    const MMFilenameValue *name = path;
    if (path == &trace->subfile_name)
        return assembly_open_file(context, path, flags, create);
    CHECK(!name->owner && name->path.unit == 1);
    CHECK(!strcmp((const char *)name->path.buffer + 1, create ? "output" : "source"));
    if (create)
        CHECK(!trace->input_file.refs);
    return assembly_open_file(trace, create ? (void *)&trace->root : (void *)&trace->input_file, flags, create);
}

static int remove_compile_archive_file(void *context, const void *path)
{
    ChunkyAssemblyTrace *trace = context;
    CHECK(!strcmp(path, "output") && !trace->root.file.refs);
    ++trace->destination_deletes;
    trace->root.file.length = 0;
    return 1;
}

static int compile_archive_transaction(ChunkyAssemblyTrace *trace, const char *text)
{
    MMChunkyCompileHost host = compile_fixture_host(trace, 1);
    const MMStorageAllocator unavailable = {0};
    MMFileTextConverter converter = {
        NULL, MM_TEXT_WINDOWS, MM_TEXT_WINDOWS, MM_TEXT_UTF16_LE, 0, 1, compile_translate_input
    };
    MMChunkyCompileWorkspace workspace;
    MMPieceBlockFiles files = {0};
    const MMBlockFileNames *file_names = trace->files.names;
    MMBlockFileNames names = *file_names;
    MMFilenameOwned8 source, destination;
    MMFilenameValue src = mm_filename_owned8_view(&source, NULL);
    MMFilenameValue dst = mm_filename_owned8_view(&destination, NULL);
    MMChunkPayloadServices payloads = {0};
    MMChunkArchiveProfile profile = {0};
    MMFilenamePathHost paths = {0};
    MMChunkyArchiveOutput output = {0};
    int result;

    mm_filename_owned_init(&src, NULL);
    mm_filename_owned_init(&dst, NULL);
    src.state->type = dst.state->type = 0;
    mm_string_value_set(&src.path, "source", 6);
    mm_string_value_set(&dst.path, "output", 6);
    if (text)
    {
        trace->input_file.length = (MMU32)strlen(text);
        memcpy(trace->input_file.bytes, text, trace->input_file.length);
    }
    names.open = open_compile_archive_file;
    trace->files.names = &names;
    files.files = &trace->files;
    files.copy_allocator = &unavailable;
    host.lexer_allocator = &unavailable;
    host.assembly.allocator = &unavailable;
    host.assembly.payload_files = &files;
    converter.context = trace;
    payloads.files = &trace->files;
    payloads.handles = mm_chunk_handle_services();
    profile.payloads = &payloads;
    profile.max_name_bytes = 32;
    profile.write.max_references = 65535;
    profile.write.system = MM_TEXT_WINDOWS;
    paths.context = trace;
    paths.remove = remove_compile_archive_file;
    output.profile = &profile;
    output.paths = &paths;
    output.issue = assembly_subfile_issue;
    result = mm_chunky_compile_archive_file(&workspace, &src, &dst, &converter, &host, &output);
    trace->files.names = file_names;
    CHECK(!workspace.root && !workspace.reader && !workspace.input.base && !workspace.source_file);
    CHECK(!trace->input_file.refs && !trace->temp.refs && !trace->root.file.refs);
    CHECK(!trace->destination_creates && !trace->destination_releases);
    return result;
}

static void chunky_compile_archive_transaction(void)
{
    static const char valid[] =
        "SET VALUE = 9 CHUNK('DATA', 1) BYTE VALUE ENDCHUNK\n"
        "CHUNK('LIST', 2) DynamicArray(4) ITEM LONG 42 ENDCHUNK\n"
        "CHUNK('SUBF', 3) SUBFILE CHUNK('DATA', 1) BYTE 8 ENDCHUNK ENDCHUNK\n"
        "CHUNK('DATA', 4) LONER ENDCHUNK\n"
        "ADOPT('DATA', 1, 'LIST', 2, 0) ADOPT('LIST', 2, 'DATA', 4, 0)\n";
    static const char invalid[] = "CHUNK('DATA', 1) BYTE 300 ENDCHUNK\n";
    static const char unsupported[] = "PACKFMT('NONE')\n";
    static const char packed[] =
        "PACKFMT('KCDC')\n"
        "CHUNK('DATA', 1) PACK ZString \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\" ENDCHUNK\n";
    ChunkyAssemblyTrace trace;
    char padded[900];

    init_assembly_files(&trace);
    memset(padded, ' ', sizeof(padded));
    memcpy(padded, valid, sizeof(valid) - 1);
    compile_set_wide_input(&trace.input_file, padded, sizeof(padded));
    CHECK(compile_archive_transaction(&trace, NULL));
    CHECK(trace.setup_issue == -1 && !trace.destination_deletes && !trace.source.error_count &&
          trace.temp.length == sizeof(padded) && trace.root.file.bytes[MM_CHUNK_PREFIX_BYTES] == 9 &&
          trace.children == 1 && trace.released == 1);
    check_assembly_saved(&trace.root.file);

    init_assembly_files(&trace);
    compile_set_wide_input(&trace.input_file, padded, sizeof(padded));
    trace.short_translation = 1;
    CHECK(!compile_archive_transaction(&trace, NULL) && trace.setup_issue == MM_CHUNKY_COMPILE_SOURCE_TRANSLATION_SIZE);
    CHECK(!trace.destination_deletes && !trace.root.file.length);

    init_assembly_files(&trace);
    CHECK(!compile_archive_transaction(&trace, invalid));
    CHECK(trace.setup_issue == -1 && trace.destination_deletes == 1 && !trace.root.file.length);
    CHECK(trace.source.error_count == 1 && trace.source.errors[0] == ertRangeByte);

    init_assembly_files(&trace);
    CHECK(compile_archive_transaction(&trace, packed));
    CHECK(!trace.pack_calls && !memcmp(trace.root.file.bytes + MM_CHUNK_PREFIX_BYTES, "KCDC", 4));
    init_assembly_files(&trace);
    CHECK(compile_archive_transaction(&trace, strchr(packed, '\n') + 1));
    CHECK(!trace.pack_calls && !memcmp(trace.root.file.bytes + MM_CHUNK_PREFIX_BYTES, "KCD2", 4));

    init_assembly_files(&trace);
    CHECK(!compile_archive_transaction(&trace, unsupported));
    CHECK(trace.source.error_count == 1 && trace.source.errors[0] == ertBadPackFmt && trace.destination_deletes == 1);

    init_assembly_files(&trace);
    trace.fail_open = 1;
    CHECK(!compile_archive_transaction(&trace, valid));
    CHECK(trace.setup_issue == MM_CHUNKY_COMPILE_DESTINATION_CREATE && trace.subfile_issues == 1 &&
          !trace.destination_deletes);
}

#define TEST_CHUNK_TAG 0x54455354UL
#define TEST_KEY(number) SOURCE_NUMBER(TEST_CHUNK_TAG), SOURCE_NUMBER(number)
#define TEST_CHUNK(number) SOURCE_KIND(ttChunk), SOURCE_KIND(ttOpenParen), TEST_KEY(number)

static void chunky_assembly(void)
{
    static const MMChunkySourceToken complete[] = {
        TEST_CHUNK(1), SOURCE_TEXT("outer"), SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttPack), SOURCE_KIND(ttSubFile),
        TEST_CHUNK(2), SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttSubFile),
        TEST_CHUNK(3), SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttModeByte), SOURCE_NUMBER(7),
        SOURCE_KIND(ttEndChunk), SOURCE_KIND(ttEndChunk), SOURCE_KIND(ttEndChunk),
        TEST_CHUNK(4), SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttLoner), SOURCE_KIND(ttEndChunk),
        TEST_CHUNK(5), SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttEndChunk),
        SOURCE_KIND(ttAdopt), SOURCE_KIND(ttOpenParen), TEST_KEY(1), TEST_KEY(4), SOURCE_NUMBER(9),
        SOURCE_KIND(ttCloseParen),
        SOURCE_KIND(ttAdopt), SOURCE_KIND(ttOpenParen), TEST_KEY(1), TEST_KEY(5), SOURCE_NUMBER(7),
        SOURCE_KIND(ttCloseParen)
    };
    static const MMChunkySourceToken packed[] = {
        TEST_CHUNK(6), SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttPackedFile), SOURCE_KIND(ttEndChunk)
    };
    static const unsigned char packed_bytes[2048] = {'k', 'a', 'p', 'a', 'x'};
    ChunkyAssemblyTrace trace;
    MMChunkySource source;
    ChunkyAssemblyArchive *root = &trace.root;
    MMChunkOwnerStorage *storage;
    MMChunkAccess access;
    MMChunkEdit edit;
    MMChunkEntry row;
    MMChunkChild child;
    unsigned char name[9];
    MMU32 length;
    init_assembly_trace(&trace);
    storage = assembly_reader(root)->storage;
    edit = mm_chunk_owner_editor(storage, 65535, 1);
    CHECK(mm_chunk_put_bytes(&edit, &trace.files, TEST_CHUNK_TAG, 3, "ok", 2) == MM_CHUNK_OK);
    source_init(&source, &trace.source, complete, SOURCE_COUNT(complete));
    compile_assembly(&source, &trace);
    CHECK(!trace.source.error_count && !trace.save_errors && trace.pack_calls == 1);
    CHECK(trace.name_requests == 2 && !trace.subfile_issues && trace.children == 2 && trace.released == 2 &&
          trace.release_order[0] == 1 && trace.release_order[1] == 0);
    check_assembly_saved(&root->file);
    access = mm_chunk_owner_access(storage);
    CHECK(access.count == 4 && mm_chunk_owner_read_name(storage, TEST_CHUNK_TAG, 1, 32, name, sizeof(name), &length) &&
          length == sizeof(name) && !memcmp(name, "\003\003\005outer", sizeof(name)));
    CHECK(mm_chunk_at(&access, 0, &row) == MM_CHUNK_OK && row.number == 1 && row.child_count == 2 &&
          (row.flags & MM_CHUNK_FOREST) && !(row.flags & MM_CHUNK_PACKED) && row.bytes == 49 &&
          root->file.bytes[row.offset + 48] == 7);
    CHECK(mm_chunk_child_at(&access, 0, 0, &child) == MM_CHUNK_OK && child.number == 5 && child.slot == 7);
    CHECK(mm_chunk_child_at(&access, 0, 1, &child) == MM_CHUNK_OK && child.number == 4 && child.slot == 9);
    CHECK(mm_chunk_at(&access, 1, &row) == MM_CHUNK_OK && row.number == 3 && row.bytes == 2 &&
          !memcmp(root->file.bytes + row.offset, "ok", 2));
    CHECK(mm_chunk_at(&access, 2, &row) == MM_CHUNK_OK && row.number == 4 && row.parent_count == 1 &&
          (row.flags & MM_CHUNK_LONER));
    CHECK(mm_chunk_at(&access, 3, &row) == MM_CHUNK_OK && row.number == 5 && row.parent_count == 1 &&
          !(row.flags & MM_CHUNK_LONER));
    assembly_close(root);

    init_assembly_trace(&trace);
    source_init(&source, &trace.source, complete, 14);
    compile_assembly(&source, &trace);
    CHECK(trace.source.error_count == 1 && trace.source.errors[0] == ertNoEndSubFile);
    CHECK(trace.children == 2 && trace.released == 2 && trace.release_order[0] == 1 && trace.release_order[1] == 0 &&
          !trace.pack_calls && !root->file.bytes[0]);
    assembly_close(root);

    init_assembly_trace(&trace);
    source_init(&source, &trace.source, complete, 8);
    trace.fail_name = 1;
    compile_assembly(&source, &trace);
    CHECK(trace.source.error_count == 1 && trace.source.errors[0] == ertOom);
    CHECK(trace.name_requests == 1 && trace.subfile_issues == 1 && !trace.children && !root->file.bytes[0]);
    assembly_close(root);

    init_assembly_trace(&trace);
    source_init(&source, &trace.source, complete, 8);
    trace.fail_open = 1;
    compile_assembly(&source, &trace);
    CHECK(trace.source.error_count == 1 && trace.source.errors[0] == ertOom);
    CHECK(trace.name_requests == 1 && trace.subfile_issues == 1 && !trace.children && !root->file.bytes[0]);
    assembly_close(root);

    init_assembly_trace(&trace);
    source_init(&source, &trace.source, complete, 14);
    trace.fail_resize_child = 2;
    compile_assembly(&source, &trace);
    CHECK(trace.source.error_count == 2 && trace.source.errors[0] == ertOom && trace.source.errors[1] == ertNoEndSubFile);
    CHECK(trace.name_requests == 2 && trace.subfile_issues == 1 && trace.children == 2 && trace.released == 2 &&
          trace.release_order[0] == 1 && trace.release_order[1] == 0 && !root->file.bytes[0]);
    assembly_close(root);

    init_assembly_trace(&trace);
    source_init(&source, &trace.source, packed, SOURCE_COUNT(packed));
    trace.source.file_bytes = packed_bytes;
    trace.source.file_length = sizeof(packed_bytes);
    compile_assembly(&source, &trace);
    CHECK(trace.source.files == 1 && !trace.source.error_count && !trace.save_errors);
    check_assembly_saved(&root->file);
    access = mm_chunk_owner_access(assembly_reader(root)->storage);
    CHECK(access.count == 1 && mm_chunk_at(&access, 0, &row) == MM_CHUNK_OK && row.number == 6 &&
          (row.flags & MM_CHUNK_PACKED) && row.bytes == sizeof(packed_bytes) - 4 &&
          !memcmp(root->file.bytes + row.offset, packed_bytes + 4, row.bytes));
    assembly_close(root);

    init_assembly_trace(&trace);
    source_init(&source, &trace.source, packed, SOURCE_COUNT(packed));
    trace.source.file_bytes = packed_bytes;
    trace.source.file_length = sizeof(packed_bytes);
    trace.source.fail_read = 1;
    compile_assembly(&source, &trace);
    CHECK(trace.source.files == 1 && trace.source.error_count == 1 && trace.source.errors[0] == ertPackedFile &&
          !trace.save_errors && !root->file.bytes[0]);
    assembly_close(root);

    init_assembly_trace(&trace);
    source_init(&source, &trace.source, NULL, 0);
    trace.fail_save = 1;
    compile_assembly(&source, &trace);
    CHECK(trace.save_errors == 1 && trace.source.error_count == 1 && trace.source.errors[0] == ertOom &&
          !root->file.bytes[0]);
    assembly_close(root);
}

static void chunky_stream_imports(void)
{
    static const MMChunkySourceToken midi_body[] = {
        TEST_CHUNK(1), SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttMidi), SOURCE_KIND(ttEndChunk),
        TEST_CHUNK(2), SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttEndChunk)
    };
    static const MMChunkySourceToken cursor_body[] = {
        TEST_CHUNK(1), SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttCursor), SOURCE_KIND(ttEndChunk)
    };
    static const MMChunkySourceToken bad_cursor_body[] = {
        TEST_CHUNK(1), SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttCursor), SOURCE_NUMBER(7), SOURCE_KIND(ttEndChunk)
    };
    static const unsigned char midi[] = {
        0xff, 'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 100,
        'M', 'T', 'r', 'k', 0, 0, 0, 12, 0, 0x90, 60, 64, 100, 0x80, 60, 0, 0, 0xff, 0x2f, 0
    };
    static const unsigned char track[] = {0, 0x90, 60, 64, 0x83, 0x74, 0x80, 60, 0};
    /* One 16x16 monochrome cursor with hotspot (3, 4) and a one-byte prefix. */
    static const unsigned char cursor[1 + 22 + 48 + 128] = {
        0xff, 0, 0, 2, 0, 1, 0,
        16, 16, 0, 0, 3, 0, 4, 0, 176, 0, 0, 0, 22, 0, 0, 0,
        40, 0, 0, 0, 16, 0, 0, 0, 32, 0, 0, 0, 1, 0, 1, 0
    };
    ChunkyAssemblyTrace trace;
    ChunkyAssemblyArchive *root = &trace.root;
    MMChunkySource source;
    MMChunkAccess access;
    MMChunkEntry entry;
    MMMemoryStream wire;
    MMStudioCursor image;

    init_assembly_trace(&trace);
    source_init(&source, &trace.source, midi_body, SOURCE_COUNT(midi_body));
    trace.source.file_bytes = midi;
    trace.source.file_length = sizeof(midi);
    trace.source.file_offset = 1;
    trace.import_refs = 0;
    compile_assembly(&source, &trace);
    CHECK(trace.source.files == 1 && !trace.source.error_count);
    check_assembly_saved(&root->file);
    access = mm_chunk_owner_access(assembly_reader(root)->storage);
    CHECK(access.count == 2 && mm_chunk_at(&access, 0, &entry) == MM_CHUNK_OK && entry.number == 1 &&
          entry.bytes == sizeof(track) && !memcmp(root->file.bytes + entry.offset, track, sizeof(track)));
    assembly_close(root);

    init_assembly_trace(&trace);
    source_init(&source, &trace.source, cursor_body, SOURCE_COUNT(cursor_body));
    trace.source.file_bytes = cursor;
    trace.source.file_length = sizeof(cursor);
    trace.source.file_offset = 1;
    trace.import_refs = 1;
    compile_assembly(&source, &trace);
    CHECK(trace.source.files == 1 && !trace.source.error_count);
    check_assembly_saved(&root->file);
    access = mm_chunk_owner_access(assembly_reader(root)->storage);
    CHECK(access.count == 1 && mm_chunk_at(&access, 0, &entry) == MM_CHUNK_OK && entry.number == 1);
    CHECK(mm_memory_stream_init(&wire, root->file.bytes + entry.offset, entry.bytes) &&
          mm_studio_cursor_read(&wire.stream, 32, 32, &image) && image.width == 16 && image.hot_x == 3 && image.hot_y == 4);
    assembly_close(root);

    init_assembly_trace(&trace);
    source_init(&source, &trace.source, midi_body, SOURCE_COUNT(midi_body));
    trace.source.open_status = MM_CHUNKY_FILE_BAD_PATH;
    compile_assembly(&source, &trace);
    CHECK(trace.source.files == 1 && trace.source.error_count == 1 && trace.source.errors[0] == ertBodyFile);
    access = mm_chunk_owner_access(assembly_reader(root)->storage);
    CHECK(access.count == 2 && !root->file.bytes[0]);
    assembly_close(root);

    init_assembly_trace(&trace);
    source_init(&source, &trace.source, bad_cursor_body, SOURCE_COUNT(bad_cursor_body));
    compile_assembly(&source, &trace);
    CHECK(trace.source.files == 1 && trace.source.error_count == 2 && trace.source.errors[0] == ertReadCursor &&
          trace.source.errors[1] == ertNeedEndChunk && !root->file.bytes[0]);
    assembly_close(root);
}

static void *assembly_open_bitmap(void *context, void *path, MMU32 flags, int create)
{
    ChunkySourceTrace *trace = context;
    CHECK(path == trace && flags == MM_FILE_DENY_WRITE && !create && !trace->file_refs);
    if (trace->open_status == MM_CHUNKY_FILE_OPEN_FAILED)
        return NULL;
    ++trace->file_refs;
    return trace;
}

static int assembly_bitmap_size(void *context, void *file, MMU32 *bytes)
{
    const ChunkySourceTrace *trace = context;
    CHECK(file == trace && trace->file_refs == 1);
    *bytes = trace->file_length;
    return 1;
}

static void chunky_bitmap_imports(void)
{
    static const MMChunkySourceToken palette[] = {
        TEST_CHUNK(1), SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttPalette), SOURCE_KIND(ttEndChunk)
    };
    static const MMChunkySourceToken missing[] = {
        TEST_CHUNK(1), SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttBitmap), SOURCE_KIND(ttOpenParen), SOURCE_NUMBER(7),
        SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttEndChunk),
        TEST_CHUNK(2), SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttPalette), SOURCE_KIND(ttEndChunk),
        TEST_CHUNK(3), SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttEndChunk)
    };
    static const unsigned char bmp[1082] = {
        'B', 'M', 0x3a, 4, 0, 0, 0, 0, 0, 0, 0x36, 4, 0, 0,
        40, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 8, 0,
        0, 0, 0, 0, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        11, 22, 33
    };
    ChunkyAssemblyTrace trace;
    ChunkyAssemblyArchive *root = &trace.root;
    MMChunkySource source;
    MMBlockFileNames names = {0};
    MMBitmapServices bitmap = {0};
    MMMaskedServices masked = {0};
    MMBitmapImportHost decoder = {NULL, NULL, NULL};
    MMChunkAccess access;
    MMChunkEntry entry;
    MMMemoryStream wire;
    MMCollectionHeader header;

    names.open = assembly_open_bitmap;
    masked.host_big_endian = mm_masked_native_big_endian();
    masked.system = MM_TEXT_WINDOWS;
    decoder.files = &trace.source.payload_services;
    decoder.input = &bitmap;
    decoder.masked = &masked;

    init_assembly_trace(&trace);
    source_init(&source, &trace.source, palette, SOURCE_COUNT(palette));
    trace.bitmap_host = &decoder;
    trace.source.payload_services.names = &names;
    trace.source.payload_services.size = assembly_bitmap_size;
    trace.source.file_bytes = bmp;
    trace.source.file_length = sizeof(bmp);
    trace.import_refs = 0;
    compile_assembly(&source, &trace);
    CHECK(trace.source.files == 1 && !trace.source.error_count && !trace.path_errors);
    check_assembly_saved(&root->file);
    access = mm_chunk_owner_access(assembly_reader(root)->storage);
    CHECK(access.count == 1 && mm_chunk_at(&access, 0, &entry) == MM_CHUNK_OK && entry.number == 1);
    CHECK(mm_memory_stream_init(&wire, root->file.bytes + entry.offset, entry.bytes));
    CHECK(mm_collection_header_read(&wire.stream, MM_COLLECTION_ARRAY, 0, &header) == MM_STORAGE_OK &&
          header.width == 4 && header.count == 256 &&
          !memcmp(root->file.bytes + entry.offset + header.header_bytes, bmp + 54, 1024));
    assembly_close(root);

    init_assembly_trace(&trace);
    source_init(&source, &trace.source, missing, SOURCE_COUNT(missing));
    trace.bitmap_host = &decoder;
    trace.source.payload_services.names = &names;
    trace.source.open_status = MM_CHUNKY_FILE_OPEN_FAILED;
    compile_assembly(&source, &trace);
    CHECK(trace.source.files == 2 && trace.source.error_count == 2 && trace.path_errors == 1 &&
          trace.source.errors[0] == ertReadBitmap && trace.source.errors[1] == ertReadBitmap);
    access = mm_chunk_owner_access(assembly_reader(root)->storage);
    CHECK(access.count == 3 && !root->file.bytes[0]);
    assembly_close(root);
}

static void *assembly_open_picture(void *context, void *filename, MMPixelRect *bounds)
{
    ChunkyAssemblyTrace *trace = filename;
    const MMPixelRect rect = {-6, 2, 20, 34};
    CHECK(context == trace);
    CHECK(!trace->picture_live);
    ++trace->picture_opens;
    if (trace->reject_picture)
    {
        trace->reject_picture = 0;
        return NULL;
    }
    trace->picture_live = 1;
    *bounds = rect;
    return trace;
}

static void assembly_release_picture(void *picture)
{
    ChunkyAssemblyTrace *trace = picture;
    CHECK(trace->picture_live == 1);
    trace->picture_live = 0;
}

static MMU32 assembly_picture_bits(void *picture, void *bytes, MMU32 capacity)
{
    ChunkyAssemblyTrace *trace = picture;
    CHECK(trace->picture_live == 1);
    ++trace->picture_reads;
    if (!bytes)
        return 4;
    CHECK(capacity == 4);
    memcpy(bytes, "META", 4);
    return trace->source.fail_read ? 3 : 4;
}

static void chunky_metafile_imports(void)
{
    static const MMChunkySourceToken nested[] = {
        TEST_CHUNK(1), SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttSubFile),
        TEST_CHUNK(2), SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttPack), SOURCE_KIND(ttMeta), SOURCE_KIND(ttEndChunk),
        SOURCE_KIND(ttEndChunk)
    };
    static const MMChunkySourceToken root_imports[] = {
        TEST_CHUNK(1), SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttMeta), SOURCE_KIND(ttEndChunk),
        TEST_CHUNK(2), SOURCE_KIND(ttCloseParen), SOURCE_KIND(ttMeta), SOURCE_KIND(ttEndChunk)
    };
    ChunkyAssemblyTrace trace;
    ChunkyAssemblyArchive *root = &trace.root;
    MMChunkySource source;
    MMPictureImportHost picture = {0};
    MMChunkAccess access;
    MMChunkEntry entry;
    const unsigned char *record;
    MMPixelRect bounds;
    MMU32 record_bytes = MM_PICTURE_HEADER_BYTES + 4;

    picture.handles = mm_chunk_handle_services();
    picture.open = assembly_open_picture;
    picture.release = assembly_release_picture;
    picture.bits = assembly_picture_bits;
    picture.context = &trace;
    init_assembly_trace(&trace);
    source_init(&source, &trace.source, nested, SOURCE_COUNT(nested));
    trace.picture_host = &picture;
    compile_assembly(&source, &trace);
    CHECK(!trace.source.error_count && trace.source.files == 1 && trace.picture_opens == 1 &&
          trace.picture_reads == 2 && trace.pack_calls == 1 && trace.released == 1);
    check_assembly_saved(&root->file);
    access = mm_chunk_owner_access(assembly_reader(root)->storage);
    CHECK(access.count == 1 && mm_chunk_at(&access, 0, &entry) == MM_CHUNK_OK && entry.number == 1 &&
          (entry.flags & MM_CHUNK_FOREST) && entry.bytes > record_bytes);
    record = root->file.bytes + entry.offset + entry.bytes - record_bytes;
    CHECK(mm_picture_header_decode(record, record_bytes, 0, &bounds) &&
          bounds.left == -6 && bounds.top == 2 && bounds.right == 20 && bounds.bottom == 34 &&
          !memcmp(record + MM_PICTURE_HEADER_BYTES, "META", 4));
    assembly_close(root);

    init_assembly_trace(&trace);
    source_init(&source, &trace.source, root_imports, SOURCE_COUNT(root_imports));
    trace.picture_host = &picture;
    trace.reject_picture = 1;
    compile_assembly(&source, &trace);
    CHECK(trace.source.error_count == 2 && trace.source.errors[0] == ertReadMeta &&
          trace.source.errors[1] == ertSyntax && trace.picture_opens == 2 && !trace.picture_reads &&
          !root->file.bytes[0]);
    assembly_close(root);

    init_assembly_trace(&trace);
    source_init(&source, &trace.source, root_imports, SOURCE_COUNT(root_imports));
    trace.picture_host = &picture;
    trace.source.fail_read = 1;
    compile_assembly(&source, &trace);
    CHECK(trace.source.error_count == 1 && trace.source.errors[0] == ertOom && trace.picture_opens == 2 &&
          trace.picture_reads == 2 && !root->file.bytes[0]);
    assembly_close(root);
}

#undef TEST_CHUNK
#undef TEST_KEY
#undef TEST_CHUNK_TAG
#undef TEST_ASSEMBLY_CREATOR

static void compile_assembly_text(ChunkyAssemblyTrace *trace, const char *text, const MMScriptHost *host)
{
    MMMemoryStream content;
    MMLexer lexer;
    MMChunkyInput input;
    MMChunkySource source;
    source_init(&source, &trace->source, NULL, 0);
    CHECK(mm_memory_stream_init(&content, text, strlen(text)) && mm_lexer_init(&lexer, &content.stream, 1, 1));
    CHECK(mm_chunky_input_init(&input, &lexer, NULL));
    input.format = trace->source.format;
    input.codes = trace->source.codes;
    input.context = &trace->source;
    input.report = source_report;
    source.format = &input.format;
    trace->source.input = &input;
    trace->script_host = host;
    compile_assembly(&source, trace);
    mm_chunky_input_dispose(&input);
    trace->source.input = NULL;
}

static void chunky_body_publishing(void)
{
    static const char valid[] = "CHUNK('DATA', 1) DynamicArray(1) ITEM BYTE 7 ENDCHUNK\n"
                                "CHUNK('GLOP', 1) SCRIPT Return(42); ENDCHUNK\n"
                                "CHUNK('GLOP', 2) SCRIPTPF 31 Return ENDCHUNK\n"
                                "CHUNK('DATA', 2) BYTE 9 ENDCHUNK\n";
    static const char bad_script[] = "CHUNK('GLOP', 1) SCRIPTPF $missing Go ENDCHUNK\n"
                                     "CHUNK('DATA', 2) DynamicArray(1) ITEM BYTE 7 ENDCHUNK\n";
    const MMU32 data_type = 0x44415441UL, script_type = 0x474c4f50UL;
    ChunkyAssemblyTrace trace;
    ChunkyAssemblyArchive *root = &trace.root;
    const MMChunkOwnerRead *reader;
    MMChunkAccess access;
    MMChunkEntry entry;
    MMCollectionHeader collection;
    MMMemoryStream wire;
    MMU32 i, position;
    Host host;

    init(&host);
    init_assembly_trace(&trace);
    compile_assembly_text(&trace, valid, &host.host);
    CHECK(!trace.source.error_count && !trace.script_errors && !trace.save_errors);
    check_assembly_saved(&root->file);
    reader = assembly_reader(root);
    access = mm_chunk_owner_access(reader->storage);
    CHECK(access.count == 4 && mm_chunk_find(&access, data_type, 1, &position) == MM_CHUNK_OK &&
          mm_chunk_at(&access, position, &entry) == MM_CHUNK_OK);
    CHECK(mm_memory_stream_init(&wire, root->file.bytes + entry.offset, entry.bytes));
    CHECK(mm_collection_header_read(&wire.stream, MM_COLLECTION_ARRAY, 0, &collection) == MM_STORAGE_OK &&
          collection.width == 1 && collection.count == 1 && root->file.bytes[entry.offset + collection.header_bytes] == 7);
    CHECK(mm_chunk_find(&access, data_type, 2, &position) == MM_CHUNK_OK &&
          mm_chunk_at(&access, position, &entry) == MM_CHUNK_OK && entry.bytes == 1 && root->file.bytes[entry.offset] == 9);
    for (i = 1; i <= 2; ++i)
    {
        MMScriptVM vm;
        MMCompiledScript *script = mm_script_resource_archive(&access, &reader->payloads, (void *)reader,
                                                               script_type, i, &host.host);
        CHECK(script && mm_script_vm_init(&vm, NULL, 1, NULL, NULL, NULL) == MM_STORAGE_OK);
        CHECK(mm_script_vm_attach(&vm, script, 10, 10, NULL, 0));
        mm_script_release(script);
        CHECK(mm_script_vm_resume(&vm) && vm.result == (i == 1 ? 42 : 31));
        mm_script_vm_dispose(&vm);
    }
    assembly_close(root);
    CHECK(!host.collections_live);

    init_assembly_trace(&trace);
    compile_assembly_text(&trace, bad_script, &host.host);
    CHECK(trace.script_errors == 1 && trace.script_error == MM_SCRIPT_COMPILE_UNDEFINED_LABEL);
    CHECK(trace.source.error_count == 1 && trace.source.errors[0] == ertScript && !root->file.bytes[0]);
    access = mm_chunk_owner_access(assembly_reader(root)->storage);
    CHECK(mm_chunk_find(&access, data_type, 2, &position) == MM_CHUNK_OK &&
          mm_chunk_at(&access, position, &entry) == MM_CHUNK_OK && !entry.bytes);
    assembly_close(root);
    CHECK(!host.collections_live);
}

static int forest_entry(void *context, MMU32 index, MMChunkRecordKey *key, MMU32 *references)
{
    (void)context;
    if (index >= 3)
        return 0;
    key->ctg = 0x54455354UL;
    key->cno = index + 1;
    *references = index == 1;
    return 1;
}

static int forest_tree(void *context, MMChunkRecordKey key, MMU32 offset, MMU32 *bytes)
{
    MMU32 *next_offset = context;
    CHECK(key.ctg == 0x54455354UL && key.cno != 2 && offset == *next_offset);
    *bytes = 3;
    *next_offset += 3;
    return 1;
}

static void chunky_forest_roots(void)
{
    MMChunkyForestHost host;
    MMU32 position = 9, bytes = 0;
    host.context = &position;
    host.entry = forest_entry;
    host.tree = forest_tree;
    CHECK(mm_chunky_write_roots(&host, position, &bytes) && bytes == 6 && position == 15);
    position = 0x7ffffffeUL;
    CHECK(!mm_chunky_write_roots(&host, position, &bytes) && bytes == 6);
}

typedef struct ChunkyByteListing
{
    const char *const *expected;
    size_t expected_count, count;
} ChunkyByteListing;

static void check_byte_line(void *context, const void *line, size_t length, unsigned unit)
{
    ChunkyByteListing *listing = context;
    const char *expected;

    CHECK(unit == 1 && listing->count < listing->expected_count);
    expected = listing->expected[listing->count++];
    CHECK(length == strlen(expected) && !memcmp(line, expected, length));
}

static void chunky_byte_listing(void)
{
    static const unsigned char bytes[] = {0, 31, 32, 39, 92, 126, 127, 128, 255};
    static const char *const expected[] = {
        "\t\tBYTE",
        "\t\t0x00 0x1F 0x20 0x27 0x5C 0x7E 0x7F 0x80    // '?? '\\~?\x80' ",
        "\t\t0xFF " "     " "     " "     " "     " "     " "     " "     " "   // '\xFF' "
    };
    ChunkyByteListing listing = {expected, 3, 0};
    MMMemoryStream memory;

    CHECK(mm_memory_stream_init(&memory, bytes, sizeof(bytes)));
    CHECK(mm_chunky_list_bytes(&memory.stream, 2, check_byte_line, &listing));
    CHECK(listing.count == 3);
    listing.count = 0;
    CHECK(mm_memory_stream_init(&memory, NULL, 0));
    CHECK(mm_chunky_list_bytes(&memory.stream, 2, check_byte_line, &listing));
    CHECK(listing.count == 1);
    listing.count = 0;
    memory.stream.length = 1;
    memory.stream.read_at = NULL;
    CHECK(!mm_chunky_list_bytes(&memory.stream, 2, check_byte_line, &listing));
    CHECK(listing.count == 1);
}

static void chunky_collection_listing(void)
{
    static const char *const expected[] = {
        "PACKFMT (0x4B434431) PACK", "MACBO", "MACOSK", "\tAG(0)", "\tITEM", "\tFREE"
    };
    const unsigned short one = 1;
    unsigned char wire[36] = {0};
    MMCollectionHeader header;
    ChunkyByteListing output = {expected, sizeof(expected) / sizeof(*expected), 0};
    MMChunkyCollectionListing listing = {NULL, check_byte_line, NULL, 1, MM_TEXT_WINDOWS, MM_TEXT_WINDOWS, 1};
    MMChunkyCollectionMode mode = {0, MM_TEXT_WINDOWS};
    MMMemoryStream memory;

    listing.context = &output;
    CHECK(mm_chunky_list_kind(0x47535458UL) == MM_CHUNKY_LIST_GST);
    CHECK(mm_chunky_list_kind(0x41473837UL) == MM_CHUNKY_LIST_AG);
    CHECK(mm_chunky_list_kind(0x53435054UL) == MM_CHUNKY_LIST_NONE);
    memset(&header, 0, sizeof(header));
    header.kind = MM_COLLECTION_GROUP;
    header.big_endian = *(const unsigned char *)&one != 0;
    header.system = MM_TEXT_MAC;
    header.count = 2;
    header.free_count = 1;
    CHECK(mm_collection_header_write(&header, wire, sizeof(wire)) == MM_STORAGE_OK);
    memset(wire + 28, 255, 4);
    CHECK(mm_memory_stream_init(&memory, wire, sizeof(wire)));
    wire[20] = 1;
    CHECK(mm_chunky_list_collection(&memory.stream, MM_CHUNKY_LIST_AG, 1, 0x4B434431UL, &listing, &mode) == MM_STORAGE_ARGUMENT);
    CHECK(output.count == 0 && !mode.foreign_order && mode.system == MM_TEXT_WINDOWS);
    wire[20] = 0;
    CHECK(mm_chunky_list_collection(&memory.stream, MM_CHUNKY_LIST_AG, 1, 0x4B434431UL, &listing, &mode) == MM_STORAGE_OK);
    CHECK(output.count == output.expected_count && mode.foreign_order && mode.system == MM_TEXT_MAC);
}

static void check_wide_collection_line(void *context, const void *line, size_t length, unsigned unit)
{
    static const unsigned short value[] = {'\t', '\t', '"', 0x03a9, '\\', '"', '"'};
    size_t *count = context;

    if (*count == 0)
        CHECK(unit == 1 && length == 7 && !memcmp(line, "\tGST(0)", length));
    else if (*count == 1)
        CHECK(unit == 1 && length == 5 && !memcmp(line, "\tITEM", length));
    else
        CHECK(*count == 2 && unit == 2 && length == sizeof(value) / sizeof(*value) && !memcmp(line, value, sizeof(value)));
    ++*count;
}

static void chunky_wide_collection_listing(void)
{
    static const unsigned short string[] = {2, 0x03a9, '"'};
    const unsigned short one = 1;
    unsigned char wire[20 + sizeof(string) + 4] = {0};
    MMCollectionHeader header;
    MMChunkyCollectionMode mode = {0, MM_TEXT_UTF16_LE};
    MMChunkyCollectionListing listing = {NULL, check_wide_collection_line, NULL, 2, MM_TEXT_UTF16_LE, MM_TEXT_UTF16_LE, 1};
    MMMemoryStream memory;
    size_t lines = 0;

    memset(&header, 0, sizeof(header));
    header.kind = MM_COLLECTION_STRINGS;
    header.big_endian = *(const unsigned char *)&one == 0;
    header.system = listing.native_system;
    header.width = 4;
    header.count = 1;
    header.bytes = sizeof(string);
    header.free_count = -1;
    listing.context = &lines;
    CHECK(mm_collection_header_write(&header, wire, sizeof(wire)) == MM_STORAGE_OK);
    memcpy(wire + 20, string, sizeof(string));
    CHECK(mm_memory_stream_init(&memory, wire, sizeof(wire)));
    CHECK(mm_chunky_list_collection(&memory.stream, MM_CHUNKY_LIST_GST, 0, 0, &listing, &mode) == MM_STORAGE_OK);
    CHECK(lines == 3);
}

static int decompile_entry(void *context, MMU32 position, MMChunkEntry *entry)
{
    static const MMU32 types[] = {0x474c4f50UL, GSTX, 0x54455354UL};
    static const MMU32 numbers[] = {7, 3, 0x80000000UL};
    Host *host = context;

    if (position > 2)
        return 0;
    memset(entry, 0, sizeof(*entry));
    entry->type = types[position];
    entry->number = numbers[position];
    entry->child_count = position == 0 ? 2 : position == 1 ? 1 : 0;
    if (!position && host->packed)
        entry->flags |= MM_CHUNK_PACKED;
    return !(host->missing && position == 2);
}

static int decompile_child(void *context, MMU32 parent, MMU32 position, MMChunkChild *child)
{
    (void)context;
    child->type = parent == 0 && position == 0 ? GSTX : 0x54455354UL;
    child->number = child->type == GSTX ? 3 : 0x80000000UL;
    child->slot = position ? 0xffffffffUL : 0;
    return 1;
}

static int decompile_locate(void *context, MMU32 type, MMU32 number, MMBlockFile *out, int *packed)
{
    Host *host = context;
    if (type == 0x474c4f50UL && number == 7)
    {
        out->file = host;
        out->offset = host->packed ? 48 : 0;
        out->length = host->packed ? 15 : host->decoded_bytes;
        *packed = host->packed;
        ++host->root_lookups;
        return 1;
    }
    if (type == 0x54455354UL && number == 0x80000000UL)
    {
        out->file = host;
        out->offset = out->length = 0;
        *packed = 0;
        return 1;
    }
    CHECK(type == GSTX && number == 3);
    ++host->child_lookups;
    out->file = host;
    out->offset = LITERAL_START;
    out->length = host->literal_bytes;
    *packed = 0;
    return 1;
}

static int decompile_name(void *context, MMU32 type, MMU32 number, void *wire, MMU32 capacity, MMU32 *written)
{
    static const unsigned char name[] = {3, 3, 3, '\t', '"', '\\', 0};
    (void)context;
    if (type != 0x474c4f50UL)
        return 0;
    CHECK(number == 7 && capacity >= sizeof(name));
    memcpy(wire, name, sizeof(name));
    *written = sizeof(name);
    return 1;
}

typedef struct ArchiveListingTrace
{
    ListingTrace text;
    const char *error;
} ArchiveListingTrace;

static void decompile_line(void *context, const void *text, size_t length, unsigned unit)
{
    ArchiveListingTrace *trace = context;
    CHECK(unit == 1);
    listing_text(&trace->text, text, (MMU32)length, 1);
}

static void decompile_fragment(void *context, const void *text, MMU32 length, int end_line)
{
    ArchiveListingTrace *trace = context;
    listing_text(&trace->text, text, length, end_line);
}

static void decompile_error(void *context, const char *message)
{
    ArchiveListingTrace *trace = context;
    CHECK(!trace->error && message);
    trace->error = message;
}

static void chunky_archive_listing(void)
{
    static const char head[] = "BYTE\n\nCHUNK('GLOP', 7, \"\\t\\\"\\\\\")\n";
    static const char body[] = "SCRIPTPF\n@L_0001 \"text\" \n@L_0003 \nENDCHUNK\n\n";
    static const char tail[] = "CHUNK('TEST', -2147483648, \"\")\n\tBYTE\nENDCHUNK\n\n"
                               "ADOPT('GLOP', 7, 'TEST', -2147483648, -1)\n"
                               "ADOPT('GSTX', 3, 'TEST', -2147483648, 0)\n";
    const MMChunkTitleIO names = {NULL, MM_TEXT_WINDOWS, MM_TEXT_UTF16_BE, NULL, decompile_name, NULL, NULL};
    ArchiveListingTrace trace = {0};
    MMChunkyCollectionListing listing = {NULL, decompile_line, NULL, 1, MM_TEXT_WINDOWS, MM_TEXT_WINDOWS, 1};
    MMChunkyScriptListing scripts = {NULL, 0x101d, 0x1015, decompile_fragment, decompile_error};
    MMChunkyDecompile source;
    Host host;
    char expected[512];

    init(&host);
    script_wire(&host, 0, 0, 0);
    word(host.file + 12, 0x101d101dUL, 0);
    word(host.file + 16, ((MMU32)kopPushLocVar << 24) | VM_IMMEDIATES(1), 0);
    word(host.file + 20, 0, 0);
    host.payloads.locate = decompile_locate;
    memset(&source, 0, sizeof(source));
    source.chunks.context = source.archive = &host;
    source.chunks.count = 3;
    source.chunks.entry = decompile_entry;
    source.chunks.child = decompile_child;
    source.payloads = &host.payloads;
    source.names = &names;
    listing.context = &trace;
    source.listing = &listing;
    scripts.host = &host.host;
    source.scripts = &scripts;
    trace.text.unit = 1;

    sprintf(expected, "%s%s%s", head, body, tail);
    CHECK(mm_chunky_decompile(&source) && !strcmp(trace.text.text, expected) && !trace.error);
    CHECK(host.root_lookups == 1 && host.child_lookups == 1 && !host.collections_live);

    trace.text.length = 0;
    host.packed = 1;
    memcpy(host.file + 48, "KCD1", 4);
    word(host.file + 52, host.decoded_bytes, 1);
    sprintf(expected, "%sPACKFMT (0x4B434431) PACK\n%s%s", head, body, tail);
    CHECK(mm_chunky_decompile(&source) && !strcmp(trace.text.text, expected) && !trace.error);
    CHECK(host.root_lookups == 3 && host.child_lookups == 2 && host.decodes == 1 && !host.collections_live);

    trace.text.length = 0;
    host.packed = 0;
    source.scripts = NULL;
    CHECK(mm_chunky_decompile(&source) && strstr(trace.text.text, "\tGL(4)\n") &&
          !strstr(trace.text.text, "SCRIPTPF") && !trace.error);
    CHECK(host.child_lookups == 2 && !host.collections_live);

    trace.text.length = 0;
    source.scripts = &scripts;
    word(host.file + 16, 0x7f, 0);
    CHECK(mm_chunky_decompile(&source) && strstr(trace.text.text, "SCRIPTPF\n@L_0001 \tGL(4)\n"));
    CHECK(trace.error && !strcmp(trace.error, "bad op in script") && !host.collections_live);

    trace.text.length = 0;
    trace.error = NULL;
    word(host.file + 16, ((MMU32)kopPushLocVar << 24) | VM_IMMEDIATES(1), 0);
    host.missing = 1;
    sprintf(expected, "%s%s", head, body);
    CHECK(!mm_chunky_decompile(&source) && !strcmp(trace.text.text, expected) && !trace.error);
}

#undef SOURCE_KIND
#undef SOURCE_NUMBER
#undef SOURCE_TEXT
#undef SOURCE_COUNT

int main(void)
{
    scripts();
    collections();
    runtime();
    execute_scripts();
    runtime_strings();
    execute_string_scripts();
    random_decks();
    execute_random_scripts();
    execute_kidspace_scripts();
    execute_timed_scripts();
    execute_kidspace_objects();
    execute_kidspace_app();
    emit_script();
    compile_postfix();
    compile_infix();
    compile_source_end();
    disassemble_script();
    lexer_tokens();
    chunky_tokens();
    chunky_modes();
    chunky_input();
    chunky_import_paths();
    chunky_file_input();
    chunky_source_headers();
    chunky_source_payload();
    chunky_source_strings();
    chunky_collections();
    chunky_named_archive();
    chunky_compile_transaction();
    chunky_compile_diagnostics();
    chunky_compile_file_transaction();
    chunky_compile_archive_transaction();
    chunky_assembly();
    chunky_stream_imports();
    chunky_bitmap_imports();
    chunky_metafile_imports();
    chunky_body_publishing();
    chunky_forest_roots();
    chunky_byte_listing();
    chunky_collection_listing();
    chunky_wide_collection_listing();
    chunky_archive_listing();
    puts("C89 script resources and bytecode execution passed");
    return 0;
}
