#include "mm/caption_layout.h"
#include "mm/caption_render.h"
#include "mm/graphics_damage.h"
#include "mm/rich_text_cache.h"
#include "mm/rich_text_layout.h"
#include "mm/rich_text_view.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(e) do { if (!(e)) { printf("layout check failed at %d: %s\n", __LINE__, #e); return 1; } } while (0)
typedef struct Host
{
    unsigned short text[512], buffer[128];
    MMI32 length, styleLimit, objectWidth, offset, ascent, descent;
    MMRichTextParagraph paragraph;
    MMRichTextLine line;
    unsigned published;
    int calls, failAt, object, invalid;
    MMI32 width, documentY, previousAt;
    int hitFailure, lineCalls, widthCalls, previousCalls, splitStyle;
} Host;
static int provide(void *context, MMRichTextOperation op, MMRichTextRequest *q)
{
    Host *h = (Host *)context;
    MMI32 i;
    if (++h->calls == h->failAt) return -73;
    switch (op)
    {
    case MM_RICH_COPY_STYLE: case MM_RICH_SET_FONT: case MM_RICH_WARM_FONT: break;
    case MM_RICH_OFFSET: q->value = h->offset; break;
    case MM_RICH_FLAGS: q->flags = mm_rich_text_flags(q->character); break;
    case MM_RICH_LENGTH: q->value = h->length; break;
    case MM_RICH_PARAGRAPH_START:
        q->value = q->cp == 0 || (q->cp < h->length && h->text[q->cp - 1] == '\r'); break;
    case MM_RICH_FETCH:
        if (q->cp < 0 || q->count < 0 || q->cp + q->count > h->length) return -74;
        memcpy(q->characters, h->text + q->cp, q->count * sizeof(unsigned short)); break;
    case MM_RICH_MEASURE:
        q->left = 0; q->right = q->count * 6;
        q->top = -h->ascent; q->bottom = h->descent;
        /* Also validate every measured prefix is initialized. */
        for (i = 0; i < q->count; ++i)
            if (((unsigned short *)q->characters)[i] == 0xdead) return -75;
        break;
    case MM_RICH_OBJECT:
        q->value = h->object; q->left = 0; q->right = h->objectWidth;
        q->top = -23; q->bottom = 8; break;
    case MM_RICH_FETCH_STYLE:
        q->value = h->splitStyle && q->cp >= h->styleLimit ? h->length : h->styleLimit;
        break;
    case MM_RICH_FETCH_PARAGRAPH: q->paragraph = h->paragraph; q->value = h->length; break;
    case MM_RICH_PUBLISH:
        if (q->published & 1)
        { h->line.xpLeft = q->line.xpLeft; h->line.ccp = q->line.ccp; h->line.dyp = q->line.dyp; }
        if (q->published & 2)
        { h->line.cpMin = q->line.cpMin; h->line.dypTot = q->line.dypTot; h->line.dypAscent = q->line.dypAscent; }
        h->published = q->published; break;
    case MM_RICH_INVALID_STYLE: h->invalid++; break;
    }
    return 0;
}
static MMRichTextProvider setup(Host *h, const char *text)
{
    MMRichTextProvider p;
    unsigned i;
    memset(h, 0, sizeof(*h));
    h->length = (MMI32)strlen(text); h->styleLimit = h->length;
    for (i = 0; i < (unsigned)h->length; ++i) h->text[i] = (unsigned char)text[i];
    for (i = 0; i < 128; ++i) h->buffer[i] = 0xdead;
    h->ascent = 13; h->descent = 3; h->objectWidth = 11;
    h->paragraph.tab = 18; h->paragraph.lineScale = h->paragraph.afterScale = 256;
    h->line.cpMin = h->line.dypTot = h->line.dypAscent = -99;
    p.context = h; p.call = provide; p.characters = h->buffer; p.unitBytes = 2;
    return p;
}

static int find_hit_line(void *context, MMI32 y, MMRichTextLine *line)
{
    Host *h = context;
    h->documentY = y;
    ++h->lineCalls;
    *line = h->line;
    return h->hitFailure == 1 ? -91 : 0;
}

static int hit_width(void *context, MMI32 *width)
{
    Host *h = context;
    ++h->widthCalls;
    *width = h->width;
    return h->hitFailure == 2 ? -92 : 0;
}

static int hit_previous(void *context, MMI32 cp, MMI32 *previous)
{
    Host *h = context;
    ++h->previousCalls;
    h->previousAt = cp;
    if (cp > 0)
        --cp;
    while (cp > 0 && (mm_rich_text_flags(h->text[cp]) & MM_RICH_IGNORE))
        --cp;
    *previous = cp;
    return h->hitFailure == 3 ? -93 : 0;
}

static int test_rich_text_hits(void)
{
    static const struct
    {
        MMI32 x, character;
        int closest;
    } cases[] = {{1, 0, 0}, {3, 0, 1}, {4, 1, 1}, {7, 1, 0}, {9, 1, 1}, {10, 2, 1}, {13, 2, 0}, {40, 3, 1}};
    Host h;
    MMRichTextHitServices host = {NULL, find_hit_line, hit_width, hit_previous};
    MMRichTextProvider p = setup(&h, "ABC\r\n");
    MMI32 character;
    unsigned i;
    host.context = &h;
    h.width = 60;
    h.styleLimit = 1;
    h.splitStyle = 1;
    CHECK(!mm_rich_text_line(&p, h.width, 0, 30));
    h.calls = 0;
    character = -1;
    CHECK(mm_rich_text_hit_point(&p, &host, 11, -1, 40, 25, 14, 3, 0, &character) == 0);
    CHECK(mm_rich_text_hit_point(&p, &host, 11, 40, 40, 25, 14, 3, 0, &character) == 0);
    CHECK(!h.lineCalls && !h.widthCalls && !h.calls && character == -1);
    CHECK(mm_rich_text_hit_point(&p, &host, 11, 5, 40, 25, 14, 3, 0, &character) == 0);
    CHECK(h.lineCalls == 1 && h.documentY == 30 && !h.widthCalls && !h.calls && character == 0);
    CHECK(mm_rich_text_hit_line(&p, &host, &h.line, 10, 14, 3, 1, &character) == 1 && character == 0);
    CHECK(!h.widthCalls && !h.calls);

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
    {
        character = -1;
        CHECK(mm_rich_text_hit_line(&p, &host, &h.line, 11 + cases[i].x, 14, 3, cases[i].closest, &character) == 1);
        CHECK(character == cases[i].character);
    }
    CHECK(mm_rich_text_hit_line(&p, &host, &h.line, 71, 14, 3, 0, &character) == 1);
    CHECK(character == 3 && h.previousAt == h.length);
    h.widthCalls = 0;
    CHECK(mm_rich_text_hit_point(&p, &host, 11, 24, 40, 25, 14, 3, 0, &character) == 1);
    CHECK(character == h.length - 1 && !h.widthCalls && h.documentY == 49);

    character = -1;
    h.hitFailure = 1;
    CHECK(mm_rich_text_hit_point(&p, &host, 20, 5, 40, 25, 14, 3, 1, &character) == -91 && character == -1);
    h.hitFailure = 2;
    CHECK(mm_rich_text_hit_line(&p, &host, &h.line, 20, 14, 3, 1, &character) == -92 && character == -1);
    h.hitFailure = 3;
    CHECK(mm_rich_text_hit_line(&p, &host, &h.line, 90, 14, 3, 1, &character) == -93 && character == -1);
    h.hitFailure = h.calls = 0;
    h.failAt = 1;
    CHECK(mm_rich_text_hit_line(&p, &host, &h.line, 20, 14, 3, 1, &character) == -73 && character == -1);

    p = setup(&h, "\001X\r");
    h.object = 1;
    h.width = 60;
    CHECK(!mm_rich_text_line(&p, h.width, 0, 0));
    CHECK(mm_rich_text_hit_line(&p, &host, &h.line, 8, 0, 0, 0, &character) == 1 && character == 0);
    CHECK(mm_rich_text_hit_line(&p, &host, &h.line, 8, 0, 0, 1, &character) == 1 && character == 1);
    return 0;
}

static int test_rich_text_caret_measurement(void)
{
    static const MMI32 expected[] = {22, 40, 46, 57, 63, 69, 69, 69, 69};
    Host h;
    MMRichTextProvider p = setup(&h, "\tA\001 B\r\nZ\r");
    MMI32 x;
    unsigned cp;
    int calls, fail;
    h.paragraph.indent = 1;
    h.paragraph.justification = 2;
    h.object = 1;
    h.styleLimit = 2;
    h.splitStyle = 1;
    for (cp = 0; cp < sizeof(expected) / sizeof(expected[0]); ++cp)
    {
        h.calls = 0;
        CHECK(!mm_rich_text_measure_caret(&p, 0, (MMI32)cp, 4, &x));
        CHECK(x == expected[cp]);
    }
    calls = h.calls;
    for (fail = 1; fail <= calls; ++fail)
    {
        h.calls = 0;
        h.failAt = fail;
        x = -1;
        CHECK(mm_rich_text_measure_caret(&p, 0, 8, 4, &x) == -73 && x == -1);
    }

    p = setup(&h, "X\r\001\r");
    h.paragraph.indent = 3;
    h.object = 1;
    h.objectWidth = 0x01000001L;
    CHECK(!mm_rich_text_measure_caret(&p, 2, 2, 4, &x) && x == 22);
    x = -1;
    CHECK(mm_rich_text_measure_caret(&p, 2, 3, 4, &x) == MM_RICH_RUN_STALLED && x == -1);
    h.styleLimit = 2;
    CHECK(mm_rich_text_measure_caret(&p, 2, 3, 4, &x) == MM_RICH_RUN_STALLED && x == -1 && h.invalid == 1);
    return 0;
}

typedef struct DrawProbe
{
    char order[16];
    int count, fail_object, fail_background;
} DrawProbe;

static int record_draw(DrawProbe *probe, char operation)
{
    if (probe->count >= (int)sizeof(probe->order) - 1)
        return -81;
    probe->order[probe->count++] = operation;
    return 0;
}

static int find_draw_line(void *context, MMI32 index, MMRichTextLine *line)
{
    static const MMRichTextLine lines[] = {{0, 0, 5, 0, 16, 12}, {5, 16, 4, 3, 18, 10}};
    if (index < 0 || index >= 2)
        return -82;
    *line = lines[index];
    return record_draw(context, (char)('0' + index));
}

static int draw_background(void *context)
{
    DrawProbe *probe = context;
    int status = record_draw(probe, 'b');
    return status < 0 ? status : probe->fail_background;
}

static int draw_text(void *context, void *characters, MMI32 count, MMI32 x, MMI32 baseline)
{
    unsigned short ch = *(unsigned short *)characters;
    if (count != 1 || baseline != 26 || (ch == 'A' && x != 7) || (ch == 'B' && x != 24) ||
        (ch != 'A' && ch != 'B'))
        return -83;
    return record_draw(context, (char)ch);
}

static int draw_object(void *context, MMI32 character, MMI32 x, MMI32 baseline)
{
    DrawProbe *probe = context;
    int status;
    if (character != 6 || x != 13 || baseline != 26)
        return -84;
    status = record_draw(probe, 'o');
    return status < 0 ? status : probe->fail_object;
}

static int draw_extra(void *context, MMRichTextLine *line, MMI32 y)
{
    if (line->cpMin != 5 || y != 16)
        return -85;
    return record_draw(context, 'e');
}

static int test_rich_text_drawing(void)
{
    Host h;
    DrawProbe probe;
    MMRichTextProvider p = setup(&h, "HEAD\rA\001B\rTAIL\r");
    MMRichTextDrawRange range = {0, 3, 0, 100, 4, 0, 16, 34};
    MMRichTextDrawServices host = {NULL, find_draw_line, draw_background, draw_text, draw_object, draw_extra};
    host.context = &probe;
    range.document_length = h.length;
    h.object = 1;
    h.styleLimit = 6;
    h.splitStyle = 1;

    memset(&probe, 0, sizeof(probe));
    CHECK(!mm_rich_text_draw_lines(&p, &range, &host));
    CHECK(!strcmp(probe.order, "0b01AoBe"));

    memset(&probe, 0, sizeof(probe));
    probe.fail_object = -86;
    CHECK(mm_rich_text_draw_lines(&p, &range, &host) == -86);
    CHECK(!strcmp(probe.order, "0b01Ao"));

    memset(&probe, 0, sizeof(probe));
    probe.fail_background = -87;
    CHECK(mm_rich_text_draw_lines(&p, &range, &host) == -87);
    CHECK(!strcmp(probe.order, "0b"));
    return 0;
}

typedef struct CaptionRuns
{
    MMI32 x[4], baseline[4];
    unsigned short characters[4];
    MMCaptionStyle style[4];
    int count, fail_at;
} CaptionRuns;

static void caption_property(void *context, size_t index, MMCaptionProperty *out)
{
    static const MMCaptionProperty properties[] = {
        {1, 3, 0x11020304U, {NULL, 0}},
        {0, 2, 1, {"Alt\0X", 5}},
        {1, 2, 0, {NULL, 0}},
        {0, 1, 0xfff6fd05U, {NULL, 0}},
        {1, 1, 0x01050202U, {NULL, 0}},
        {0, 4, 2, {NULL, 0}},
        {0, 128, 0x0101fff3U, {NULL, 0}},
        {0, 129, 1, {NULL, 0}},
        {0, 130, 2, {NULL, 0}}
    };
    (void)context;
    *out = properties[index];
}

static int caption_set_font(void *context, const MMCaptionStyle *style)
{
    (void)context;
    (void)style;
    return 0;
}

static int caption_measure(void *context, const unsigned short *text, MMI32 count,
                           MMI32 *width, MMI32 *top, MMI32 *bottom)
{
    (void)context;
    (void)text;
    *width = 4 * count;
    *top = -6;
    *bottom = 2;
    return 0;
}

static int caption_emit(void *context, const MMCaptionStyle *style, const unsigned short *text,
                        MMI32 count, MMI32 x, MMI32 baseline)
{
    CaptionRuns *runs = (CaptionRuns *)context;
    int i = runs->count;
    if (i == runs->fail_at || i >= 4 || count != 1)
        return -70;
    runs->x[i] = x;
    runs->baseline[i] = baseline;
    runs->characters[i] = text[0];
    runs->style[i] = *style;
    ++runs->count;
    return 0;
}

static int test_caption_layout(void)
{
    static const unsigned short text[] = {'A', 'B', '\r', '\n', 'C', '\t', 'D'};
    MMCaptionLayoutInput input = {text, 7, 40, 12, {"Base", 4}, 9};
    MMCaptionLayoutServices services = {NULL, caption_property, caption_set_font, caption_measure, caption_emit, NULL};
    CaptionRuns runs;
    MMI32 height = -1;
    services.context = &runs;
    runs.count = 0;
    runs.fail_at = -1;
    CHECK(!mm_caption_layout(&input, &services, &height));
    CHECK(height == 27 && runs.count == 4);
    CHECK(runs.characters[0] == 'A' && runs.characters[1] == 'B' &&
          runs.characters[2] == 'C' && runs.characters[3] == 'D');
    CHECK(runs.x[0] == 32 && runs.x[1] == 36 && runs.x[2] == 31 && runs.x[3] == 36);
    CHECK(runs.baseline[0] == 6 && runs.baseline[1] == 11 && runs.baseline[2] == 22 && runs.baseline[3] == 22);
    CHECK(runs.style[0].pixels == 4 && runs.style[0].flags == 5 && runs.style[0].offset == -3 &&
          runs.style[0].font.length == 5 && !memcmp(runs.style[0].font.name, "Alt\0X", 5) &&
          runs.style[0].foreground == 0x01000000U && runs.style[0].background == 1);
    CHECK(runs.style[1].pixels == 255 && runs.style[1].flags == 2 && runs.style[1].offset == 2 &&
          runs.style[1].font.length == 4 && !memcmp(runs.style[1].font.name, "Base", 4) &&
          runs.style[1].foreground == 0x12020304U && runs.style[1].background == 1);
    runs.count = 0;
    runs.fail_at = 1;
    height = -1;
    CHECK(mm_caption_layout(&input, &services, &height) == -70 && runs.count == 1 && height == -1);
    input.length = 0;
    input.text = NULL;
    input.properties = 0;
    runs.count = 0;
    CHECK(!mm_caption_layout(&input, &services, &height) && height == 8 && !runs.count);
    return 0;
}

typedef struct CaptionStops
{
    MMCaptionCaretStop stops[12];
    int count, measured, fail;
} CaptionStops;

static int caret_advance(void *context, const unsigned short *text, MMI32 count, MMI32 *advance)
{
    CaptionStops *stops = (CaptionStops *)context;
    CHECK(count == 1 && text[0] == 'A');
    ++stops->measured;
    if (stops->fail)
        return -77;
    *advance = 6;
    return 0;
}

static int caret_stop(void *context, const MMCaptionCaretStop *value, int replace)
{
    CaptionStops *stops = (CaptionStops *)context;
    CHECK(stops->count < 12 && (!replace || stops->count));
    if (!replace)
        ++stops->count;
    stops->stops[stops->count - 1] = *value;
    return 0;
}

static int test_caption_carets(void)
{
    static const unsigned short text[] = {'A', 0x03a9, '\r', '\n', 0xd83c, 0xdfac, '\t', 'B'};
    static const MMI32 expected[] = {0, 1, 3, -1, 4, -1, 8, 9, 10};
    CaptionStops host = {0};
    MMCaptionLayoutRun run = {text, 0, 2, 4, 10, 23, 4, 16};
    MMCaptionCaretBuilder builder = {NULL, 8, 100, 40, -1, 0};
    MMCaptionCaretServices services = {NULL, caret_advance, caret_stop};
    MMI32 offsets[9];
    builder.offsets = offsets;
    services.context = &host;
    mm_caption_caret_offsets(text, 8, offsets);
    CHECK(!memcmp(offsets, expected, sizeof(offsets)));
    CHECK(!mm_caption_caret_run(&builder, &run, &services));
    CHECK(host.measured == 1 && host.count == 4);
    CHECK(host.stops[0].offset == 0 && host.stops[0].x == 124 && host.stops[0].y == 49);
    CHECK(host.stops[1].offset == 1 && host.stops[1].x == 130 && host.stops[1].height == 16);
    CHECK(host.stops[2].offset == 3 && host.stops[2].x == 137 && host.stops[3].offset == 4);
    run.text = text + 4;
    run.first = 4; run.drawn = 2; run.end = 6;
    run.x = 30; run.right = 40;
    CHECK(!mm_caption_caret_run(&builder, &run, &services));
    CHECK(host.measured == 1 && host.count == 5 && host.stops[3].x == 144 && host.stops[4].offset == 8);
    run.text = text + 6;
    run.first = 6; run.drawn = 0; run.end = 7;
    run.x = 0; run.right = 18; run.top = 20;
    CHECK(!mm_caption_caret_run(&builder, &run, &services));
    CHECK(host.count == 7 && host.stops[5].offset == 8 && host.stops[5].y == 65 && host.stops[6].x == 132);
    run.text = text;
    run.first = 0; run.drawn = 2; run.end = 2;
    host.fail = 1;
    CHECK(mm_caption_caret_run(&builder, &run, &services) == -77 && host.count == 8 && host.measured == 2);
    CHECK(mm_caption_scroll_to_caret(0, 100, 40, 80, 65, 16) == 6);
    CHECK(mm_caption_scroll_to_caret(45, 100, 40, 80, 65, 16) == 20);
    CHECK(mm_caption_scroll_to_caret(45, 30, 40, 80, 65, 16) == 0);
    return 0;
}

typedef struct LineCacheProbe
{
    MMI32 length;
    unsigned lengths, formats, invalid, resizes;
    unsigned fail_format;
    int fail_resize;
} LineCacheProbe;

static int cache_length(void *context, MMI32 *length)
{
    LineCacheProbe *probe = context;
    ++probe->lengths;
    *length = probe->length;
    return 0;
}

static int cache_format(void *context, MMI32 cp, MMI32 top, MMRichTextLine *line)
{
    LineCacheProbe *probe = context;
    if (++probe->formats == probe->fail_format)
        return -81;
    line->cpMin = cp;
    line->dypTot = top;
    line->ccp = probe->length - cp < 3 ? probe->length - cp : 3;
    line->dyp = 10 + cp / 3;
    line->xpLeft = cp - 4;
    line->dypAscent = line->dyp - 3;
    return 0;
}

static int cache_invalid(void *context)
{
    LineCacheProbe *probe = context;
    ++probe->invalid;
    return 0;
}

static void *cache_resize(void *context, void *data, MMU32 old_bytes, MMU32 new_bytes, int priority)
{
    LineCacheProbe *probe = context;
    (void)old_bytes;
    (void)priority;
    ++probe->resizes;
    return probe->fail_resize ? NULL : realloc(data, new_bytes);
}

static void cache_release(void *context, void *data, MMU32 bytes)
{
    (void)context;
    (void)bytes;
    free(data);
}

static int test_rich_text_line_cache(void)
{
    LineCacheProbe probe = {0};
    MMRichTextCacheServices host = {NULL, cache_length, cache_format, cache_invalid};
    MMRichTextLineCache cache = {0};
    MMRichTextLine line, stale = {99, 99, 3, -2, 10, 7};
    MMI32 index;
    host.context = &probe;
    CHECK(mm_rich_text_cache_init(&cache, NULL, 1) == MM_STORAGE_OK);
    CHECK(!mm_rich_text_cache_lookup(&cache, MM_RICH_CACHE_BY_HEIGHT, 0, 1, &host, &line, &index));
    CHECK(index == -1 && line.ccp == 0 && probe.lengths == 1 && !probe.formats);
    probe.length = 11;
    CHECK(!mm_rich_text_cache_lookup(&cache, MM_RICH_CACHE_BY_CHARACTER, 4, 0, &host, &line, &index));
    CHECK(index == 0 && line.ccp == 0 && probe.lengths == 1 && !probe.formats);
    CHECK(!mm_rich_text_cache_lookup(&cache, MM_RICH_CACHE_BY_CHARACTER, 4, 1, &host, &line, &index));
    CHECK(index == 1 && line.cpMin == 3 && line.dypTot == 10 && line.ccp == 3 && line.dyp == 11);
    CHECK(cache.valid == 2 && cache.rows.count == 2 && probe.lengths == 2 && probe.formats == 2);
    CHECK(!mm_rich_text_cache_lookup(&cache, MM_RICH_CACHE_BY_HEIGHT, 9, 1, &host, &line, &index));
    CHECK(index == 0 && line.cpMin == 0 && line.dypAscent == 7 && probe.lengths == 2);

    CHECK(mm_rich_text_cache_insert(&cache, 0, &stale) == MM_STORAGE_OK && cache.valid == 0);
    CHECK(!mm_rich_text_cache_lookup(&cache, MM_RICH_CACHE_BY_INDEX, 1, 1, &host, &line, &index));
    CHECK(index == 1 && line.cpMin == 3 && line.dypTot == 10 && cache.valid == 2 && probe.formats == 2);
    CHECK(mm_rich_text_cache_read(&cache, 2, &line) == MM_STORAGE_OK && line.cpMin == 3 && line.dypTot == 10);
    CHECK(!mm_rich_text_cache_lookup(&cache, MM_RICH_CACHE_BY_HEIGHT, 20, 0, &host, NULL, &index));
    CHECK(index == 2 && cache.valid == 3 && probe.lengths == 2 && probe.formats == 2);
    CHECK(mm_rich_text_cache_read(&cache, 2, &line) == MM_STORAGE_OK && line.cpMin == 6 && line.dypTot == 20);
    CHECK(mm_rich_text_cache_delete(&cache, 0) == MM_STORAGE_OK && cache.valid == 0);
    CHECK(!mm_rich_text_cache_lookup(&cache, MM_RICH_CACHE_BY_INDEX, 40, 1, &host, &line, &index));
    CHECK(index == 3 && line.cpMin == 9 && line.dypTot == 33 && line.ccp == 2 && cache.valid == 4);

    CHECK(mm_rich_text_cache_put(&cache, 1, &stale) == MM_STORAGE_OK && cache.valid == 1);
    cache.valid = 2;
    CHECK(!mm_rich_text_cache_lookup(&cache, MM_RICH_CACHE_BY_CHARACTER, 4, 1, &host, &line, &index));
    CHECK(probe.invalid == 1 && index == 1 && line.cpMin == 3 && line.dypTot == 10 && cache.valid == 2);
    CHECK(!mm_rich_text_cache_lookup(&cache, MM_RICH_CACHE_BY_HEIGHT, 1000, 1, &host, &line, &index));
    CHECK(index == 3 && line.cpMin == 9 && line.dypTot == 32 && probe.formats == 4);
    CHECK(mm_rich_text_cache_dispose(&cache) == MM_STORAGE_OK);
    return 0;
}

static int test_rich_text_cache_failures(void)
{
    LineCacheProbe probe = {0};
    MMStorageAllocator allocator = {NULL, cache_resize, cache_release};
    MMRichTextCacheServices host = {NULL, cache_length, cache_format, cache_invalid};
    MMRichTextLineCache cache = {0};
    MMRichTextLine line;
    MMI32 index, height = -8;
    unsigned resizes;
    allocator.context = host.context = &probe;
    CHECK(mm_rich_text_cache_init(&cache, &allocator, 0) == MM_STORAGE_OK);
    CHECK(!mm_rich_text_view_natural_height(&cache, &host, &height) && height == 0);
    probe.length = 11;
    CHECK(!mm_rich_text_cache_lookup(&cache, MM_RICH_CACHE_BY_INDEX, 0, 1, &host, &line, &index));
    CHECK(mm_storage_resize_exact(&cache.storage, 0, cache.rows.width, MM_STORAGE_NORMAL) == MM_STORAGE_OK);
    resizes = probe.resizes;
    probe.fail_resize = 1;
    CHECK(!mm_rich_text_cache_lookup(&cache, MM_RICH_CACHE_BY_INDEX, 3, 1, &host, &line, &index));
    CHECK(index == 3 && line.cpMin == 9 && line.dypTot == 33 && line.ccp == 2 && probe.formats == 4);
    CHECK(cache.rows.count == 1 && cache.valid == 1 && probe.resizes - resizes == 2);
    CHECK(!mm_rich_text_view_natural_height(&cache, &host, &height) && height == 46);
    CHECK(cache.rows.count == 1 && cache.valid == 1);

    probe.fail_resize = 0;
    probe.fail_format = probe.formats + 2;
    height = -8;
    CHECK(mm_rich_text_view_natural_height(&cache, &host, &height) == -81);
    CHECK(height == -8 && cache.rows.count == 2 && cache.valid == 2);
    probe.fail_format = 0;
    CHECK(!mm_rich_text_cache_lookup(&cache, MM_RICH_CACHE_BY_HEIGHT, 80, 1, &host, &line, &index));
    CHECK(index == 3 && line.cpMin == 9 && line.dypTot == 33 && cache.valid == 4);
    CHECK(mm_rich_text_cache_dispose(&cache) == MM_STORAGE_OK && !cache.rows.storage);
    return 0;
}

static const MMRichTextLine old_reflow_rows[] = {
    {0, 0, 4, 5, 10, 8}, {4, 10, 4, 6, 12, 9}, {8, 22, 4, 8, 14, 10},
    {12, 36, 4, 9, 16, 12}, {16, 52, 2, 10, 9, 6}
};

static const MMRichTextLine new_reflow_rows[] = {
    {0, 0, 3, -3, 9, 7}, {3, 9, 4, 1, 14, 11}, {7, 23, 3, 2, 11, 8},
    {10, 34, 4, 8, 14, 10}, {14, 48, 4, 9, 16, 12}, {18, 64, 2, 10, 9, 6}
};

typedef struct ReflowProbe
{
    LineCacheProbe cache;
    const MMTextCaretColumn *view_column;
    unsigned paragraphs, allocation_checks;
    int allocation_error;
} ReflowProbe;

static int reflow_length(void *context, MMI32 *length)
{
    ReflowProbe *probe = context;
    if (probe->view_column && probe->view_column->valid)
        return -85;
    return cache_length(&probe->cache, length);
}

static int reflow_format(void *context, MMI32 cp, MMI32 top, MMRichTextLine *line)
{
    ReflowProbe *probe = context;
    unsigned i;
    ++probe->cache.formats;
    for (i = 0; i < sizeof(new_reflow_rows) / sizeof(new_reflow_rows[0]); ++i)
        if (new_reflow_rows[i].cpMin == cp && new_reflow_rows[i].dypTot == top)
        {
            *line = new_reflow_rows[i];
            return 0;
        }
    return -82;
}

static int reflow_paragraph(void *context, MMI32 cp, int *start)
{
    ReflowProbe *probe = context;
    ++probe->paragraphs;
    if (cp != 4)
        return -83;
    *start = 0;
    return 0;
}

static int reflow_allocation(void *context)
{
    ReflowProbe *probe = context;
    ++probe->allocation_checks;
    return probe->allocation_error;
}

static int seed_reflow_cache(MMRichTextLineCache *cache, ReflowProbe *probe, MMI32 count)
{
    MMStorageAllocator allocator = {NULL, cache_resize, cache_release};
    MMI32 i;
    allocator.context = &probe->cache;
    CHECK(mm_rich_text_cache_init(cache, &allocator, 1) == MM_STORAGE_OK);
    for (i = 0; i < count; ++i)
        CHECK(mm_rich_text_cache_insert(cache, i, &old_reflow_rows[i]) == MM_STORAGE_OK);
    cache->valid = count;
    return 0;
}

static int test_rich_text_reflow(void)
{
    MMRichTextReflowServices host = {{NULL, reflow_length, reflow_format, NULL}, reflow_paragraph, reflow_allocation};
    MMRichTextLineCache cache = {0};
    MMRichTextViewport viewport;
    MMRichTextReflow damage;
    MMRichTextLine row;
    ReflowProbe probe;
    MMTextCaretColumn column = {19, 1};
    int mode, clear;
    host.cache.context = &probe;
    for (mode = 0; mode < 4; ++mode)
    {
        memset(&probe, 0, sizeof(probe));
        probe.cache.length = 20;
        CHECK(!seed_reflow_cache(&cache, &probe, 5));
        viewport.index = mode == 1 ? 3 : 0;
        viewport.character = mode == 1 ? 12 : 0;
        viewport.top = mode == 1 ? 36 : 0;
        if (mode >= 2)
        {
            CHECK(mm_storage_resize_exact(&cache.storage, 0, 5 * cache.rows.width, MM_STORAGE_NORMAL) == MM_STORAGE_OK);
            probe.cache.fail_resize = 1;
        }

        damage.top = damage.inserted_height = damage.deleted_height = -1;
        probe.allocation_error = mode == 3 ? -84 : 0;
        probe.view_column = &column;
        column.valid = 1;
        clear = -1;
        CHECK(mm_rich_text_view_reflow(&cache, &viewport, 5, 2, 0, mode & 2, &clear, &column, &host, &damage) ==
              probe.allocation_error);
        CHECK(clear == (mode >= 2) && !column.valid && column.x == 19);
        CHECK(probe.paragraphs == 1);
        CHECK(mm_rich_text_cache_read(&cache, 0, &row) == MM_STORAGE_OK && row.ccp == 3 && row.dyp == 9);
        if (mode == 0)
        {
            CHECK(cache.rows.count == 6 && cache.valid == 3 && probe.cache.formats == 4);
            CHECK(damage.top == 0 && damage.inserted_height == 34 && damage.deleted_height == 22);
            CHECK(mm_rich_text_cache_read(&cache, 3, &row) == MM_STORAGE_OK && row.cpMin == 8 && row.xpLeft == 8);
        }
        else if (mode == 1)
        {
            CHECK(cache.rows.count == 6 && cache.valid == 5 && probe.cache.formats == 4);
            CHECK(viewport.index == 4 && viewport.character == 14 && viewport.top == 48);
            CHECK(damage.top == 0 && damage.inserted_height == 0 && damage.deleted_height == 0);
        }
        else if (mode == 2)
        {
            CHECK(cache.rows.count == 5 && cache.valid == 5 && probe.cache.formats == 6 && probe.allocation_checks == 3);
            CHECK(damage.top == 0 && damage.inserted_height == 0x7fff && damage.deleted_height == 61);
            CHECK(mm_rich_text_cache_read(&cache, 4, &row) == MM_STORAGE_OK && row.cpMin == 14 && row.dypTot == 48);
        }
        else
        {
            CHECK(cache.rows.count == 5 && cache.valid == 2 && probe.allocation_checks == 1);
            CHECK(viewport.index == 0 && viewport.character == 0 && viewport.top == 0);
            CHECK(damage.top == -1 && damage.inserted_height == -1 && damage.deleted_height == -1);
        }
        CHECK(mm_rich_text_cache_dispose(&cache) == MM_STORAGE_OK);
    }

    memset(&probe, 0, sizeof(probe));
    probe.cache.length = 19;
    CHECK(!seed_reflow_cache(&cache, &probe, 1));
    CHECK(!mm_rich_text_cache_reflow(&cache, 9, 1, 0, &host, &viewport, &damage));
    CHECK(!cache.rows.count && !cache.valid && !probe.cache.formats && !probe.paragraphs);
    CHECK(damage.top == 0 && damage.deleted_height == 10 && damage.inserted_height == 0x7fff);
    CHECK(mm_rich_text_cache_dispose(&cache) == MM_STORAGE_OK);
    return 0;
}

static int test_rich_text_reflow_redraw(void)
{
    static const struct
    {
        MMRichTextReflow damage;
        int active, clear, mark;
        MMI32 top, bottom, scroll_y, scroll_top;
        int redraw, mode;
    } cases[] = {
        {{8, 5, 10}, 0, 0, 0, 8, 90, 0, 0, 1, MM_GRAPHICS_DAMAGE_DEFAULT},
        {{4, 8, 8}, 0, 0, 0, 4, 12, 0, 0, 1, MM_GRAPHICS_DAMAGE_DEFAULT},
        {{4, 8, 8}, 1, 0, 0, 4, 12, 0, 0, 1, MM_GRAPHICS_DAMAGE_DRAW},
        {{-4, 5, 2}, 1, 1, 0, -4, 90, 0, 0, 1, MM_GRAPHICS_DAMAGE_MARK},
        {{8, 10, 5}, 1, 0, 0, 8, 13, 5, 13, 1, MM_GRAPHICS_DAMAGE_DRAW},
        {{-12, 3, 20}, 1, 0, 1, -12, 0, -17, 0, 1, MM_GRAPHICS_DAMAGE_MARK},
        {{8, 0, 0}, 1, 0, 0, 8, 8, 0, 0, 0, MM_GRAPHICS_DAMAGE_DRAW}
    };
    MMPixelRect view = {2, 0, 102, 90};
    MMRichTextRedraw redraw;
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
    {
        mm_rich_text_reflow_redraw(&cases[i].damage, &view, cases[i].active, cases[i].clear, cases[i].mark, &redraw);
        CHECK(redraw.invalidate.left == view.left && redraw.invalidate.right == view.right);
        CHECK(redraw.invalidate.top == cases[i].top && redraw.invalidate.bottom == cases[i].bottom);
        CHECK(redraw.invalidate_needed == cases[i].redraw && redraw.invalidate_mode == cases[i].mode);
        CHECK(redraw.reset_column == cases[i].active);
        CHECK(redraw.scroll_y == cases[i].scroll_y);
        if (redraw.scroll_y)
        {
            CHECK(redraw.scroll.left == view.left && redraw.scroll.right == view.right);
            CHECK(redraw.scroll.top == cases[i].scroll_top && redraw.scroll.bottom == view.bottom);
            CHECK(redraw.scroll_mode == cases[i].mode);
        }
    }
    return 0;
}

typedef struct ViewDamageProbe
{
    MMRichTextEditLayout layout;
    MMPixelRect scroll, dirty;
    MMI32 delta;
    int calls, fail_at, draw_mode, scroll_mode, clear_after_reflow;
    char trace[5];
} ViewDamageProbe;

static int view_damage_record(ViewDamageProbe *probe, char effect)
{
    if (probe->calls >= 4)
        return -89;
    probe->trace[probe->calls++] = effect;
    probe->trace[probe->calls] = 0;
    return probe->calls == probe->fail_at ? -88 : 1;
}

static int view_damage_reflow(void *context, MMI32 at, MMI32 inserted, MMI32 deleted, MMRichTextReflow *damage)
{
    ViewDamageProbe *probe = context;
    if (at != 5 || inserted != 2 || deleted != 1)
        return -89;
    probe->layout.bounds.right = 90;
    probe->layout.bounds.bottom = 83;
    probe->layout.active = 1;
    probe->layout.clear = probe->clear_after_reflow;
    damage->top = 8;
    damage->inserted_height = 10;
    damage->deleted_height = 5;
    return view_damage_record(probe, 'r');
}

static int view_damage_layout(void *context, MMRichTextEditLayout *layout)
{
    ViewDamageProbe *probe = context;
    *layout = probe->layout;
    return view_damage_record(probe, 'l');
}

static int view_damage_scroll(void *context, const MMPixelRect *rect, MMI32 delta, int mode)
{
    ViewDamageProbe *probe = context;
    probe->scroll = *rect;
    probe->delta = delta;
    probe->scroll_mode = mode;
    return view_damage_record(probe, 's');
}

static int view_damage_invalidate(void *context, const MMPixelRect *rect, int mode)
{
    ViewDamageProbe *probe = context;
    probe->dirty = *rect;
    probe->draw_mode = mode;
    return view_damage_record(probe, 'i');
}

static int test_rich_view_edit_damage(void)
{
    static const MMTextRedrawServices redraw = {view_damage_scroll, view_damage_invalidate};
    static const MMRichTextEditDamageServices services = {view_damage_reflow, view_damage_layout, &redraw};
    static const char *const traces[] = {"rlsi", "r", "rl", "rls", "rlsi"};
    MMTextCaretColumn column = {23, 1};
    ViewDamageProbe probe;
    int fail;
    for (fail = 0; fail <= 4; ++fail)
    {
        memset(&probe, 0, sizeof(probe));
        probe.fail_at = fail;
        column.valid = 1;
        CHECK(mm_rich_text_view_reflow_and_redraw(5, 2, 1, &column, &services, &probe) == (fail ? -88 : 1));
        CHECK(!strcmp(probe.trace, traces[fail]) && column.valid == (fail != 0) && column.x == 23);
        if (!fail)
        {
            CHECK(probe.scroll.top == 13 && probe.scroll.bottom == 83 && probe.scroll.right == 90 && probe.delta == 5);
            CHECK(probe.dirty.top == 8 && probe.dirty.bottom == 13 && probe.dirty.right == 90);
            CHECK(probe.scroll_mode == MM_GRAPHICS_DAMAGE_DRAW && probe.draw_mode == MM_GRAPHICS_DAMAGE_DRAW);
        }
    }
    memset(&probe, 0, sizeof(probe));
    probe.clear_after_reflow = 1;
    CHECK(mm_rich_text_view_reflow_and_redraw(5, 2, 1, &column, &services, &probe) == 1);
    CHECK(!strcmp(probe.trace, "rli") && !column.valid && probe.draw_mode == MM_GRAPHICS_DAMAGE_MARK);
    CHECK(probe.dirty.top == 8 && probe.dirty.bottom == 83 && probe.dirty.right == 90);
    return 0;
}

typedef struct ViewLimitProbe
{
    MMI32 width, length;
    int calls;
    char failure, trace[3];
} ViewLimitProbe;

static int view_limit_record(ViewLimitProbe *probe, char effect)
{
    if (probe->calls >= 2)
        return -90;
    probe->trace[probe->calls++] = effect;
    probe->trace[probe->calls] = 0;
    return probe->failure == effect ? -89 : 1;
}

static int view_limit_width(void *context, MMI32 *width)
{
    ViewLimitProbe *probe = context;
    *width = probe->width;
    return view_limit_record(probe, 'w');
}

static int view_limit_bounds(void *context, MMPixelRect *bounds)
{
    static const MMPixelRect rect = {11, 5, 75, 80};
    *bounds = rect;
    return view_limit_record(context, 'b');
}

static int view_limit_length(void *context, MMI32 *length)
{
    ViewLimitProbe *probe = context;
    *length = probe->length;
    return view_limit_record(probe, 'l');
}

static int test_rich_view_scroll_limits(void)
{
    static const MMRichTextViewLimitServices services = {view_limit_width, view_limit_bounds, view_limit_length};
    ViewLimitProbe probe = {200, 9, 0, 0, {0}};
    MMI32 limit = -5;
    CHECK(mm_rich_text_view_natural_width(200, 9) == 218);
    CHECK(mm_rich_text_view_scroll_limit(MM_DOC_SCROLL_HORIZONTAL, 9, &services, &probe, &limit) == 1);
    CHECK(!strcmp(probe.trace, "wb") && limit == 154);

    probe.width = 40;
    probe.calls = 0;
    CHECK(mm_rich_text_view_scroll_limit(MM_DOC_SCROLL_HORIZONTAL, 9, &services, &probe, &limit) == 1);
    CHECK(!strcmp(probe.trace, "wb") && !limit);
    probe.calls = 0;
    CHECK(mm_rich_text_view_scroll_limit(MM_DOC_SCROLL_VERTICAL, 9, &services, &probe, &limit) == 1);
    CHECK(!strcmp(probe.trace, "l") && limit == 8);
    probe.length = 1;
    probe.calls = 0;
    CHECK(mm_rich_text_view_scroll_limit(MM_DOC_SCROLL_VERTICAL, 9, &services, &probe, &limit) == 1);
    CHECK(!strcmp(probe.trace, "l") && !limit);

    limit = -5;
    probe.calls = 0;
    probe.failure = 'w';
    CHECK(mm_rich_text_view_scroll_limit(MM_DOC_SCROLL_HORIZONTAL, 9, &services, &probe, &limit) == -89);
    CHECK(!strcmp(probe.trace, "w") && limit == -5);
    probe.calls = 0;
    probe.failure = 'b';
    CHECK(mm_rich_text_view_scroll_limit(MM_DOC_SCROLL_HORIZONTAL, 9, &services, &probe, &limit) == -89);
    CHECK(!strcmp(probe.trace, "wb") && limit == -5);
    probe.calls = 0;
    probe.failure = 'l';
    CHECK(mm_rich_text_view_scroll_limit(MM_DOC_SCROLL_VERTICAL, 9, &services, &probe, &limit) == -89);
    CHECK(!strcmp(probe.trace, "l") && limit == -5);
    return 0;
}

typedef struct ViewCaretProbe
{
    MMRichTextViewport viewport;
    MMDocumentScroll scroll;
    int lines, measures, line_status, measure_status;
} ViewCaretProbe;

static int view_caret_line(void *context, MMI32 character, MMRichTextLine *line)
{
    static const MMRichTextLine row = {4, 37, 5, 11, 16, 10};
    ViewCaretProbe *probe = context;
    ++probe->lines;
    if (character != 7)
        return -90;
    *line = row;
    probe->viewport.top = 43;
    probe->scroll.horizontal = 19;
    return probe->line_status;
}

static int view_caret_measure(void *context, MMI32 first, MMI32 character, MMI32 *offset)
{
    ViewCaretProbe *probe = context;
    ++probe->measures;
    if (first != 4 || character != 7)
        return -90;
    *offset = 21;
    return probe->measure_status;
}

static int test_rich_view_caret_position(void)
{
    static const MMRichTextCaretServices services = {view_caret_line, view_caret_measure};
    ViewCaretProbe probe = {0};
    MMRichTextCaretPosition caret = {0};
    CHECK(mm_rich_text_view_caret(7, NULL, NULL, 1, &services, &probe, &caret) == 0);
    CHECK(caret.line_found && caret.top == 37 && caret.bottom == 53 && caret.x == 32 && caret.baseline == 47);
    CHECK(probe.lines == 1 && probe.measures == 1);

    probe.viewport.top = 0;
    probe.scroll.horizontal = 0;
    CHECK(mm_rich_text_view_caret(7, &probe.viewport, &probe.scroll, 1, &services, &probe, &caret) == 0);
    CHECK(caret.line_found && caret.top == -6 && caret.bottom == 10 && caret.x == 13 && caret.baseline == 4);
    CHECK(probe.lines == 2 && probe.measures == 2);

    caret.x = -100;
    CHECK(mm_rich_text_view_caret(7, &probe.viewport, &probe.scroll, 0, &services, &probe, &caret) == 0);
    CHECK(caret.line_found && caret.top == -6 && caret.bottom == 10 && caret.x == -100 && caret.baseline == 4);
    CHECK(probe.lines == 3 && probe.measures == 2);

    probe.measure_status = -88;
    caret.top = caret.bottom = caret.baseline = -100;
    CHECK(mm_rich_text_view_caret(7, &probe.viewport, &probe.scroll, 1, &services, &probe, &caret) == -88);
    CHECK(caret.line_found && caret.top == -6 && caret.bottom == 10 && caret.x == -100 && caret.baseline == -100);
    CHECK(probe.lines == 4 && probe.measures == 3);

    probe.line_status = -89;
    CHECK(mm_rich_text_view_caret(7, NULL, NULL, 1, &services, &probe, &caret) == -89);
    CHECK(!caret.line_found && caret.top == -6 && caret.bottom == 10 && caret.x == -100 && caret.baseline == -100);
    CHECK(probe.lines == 5 && probe.measures == 3);
    return 0;
}

typedef struct LineTextFormatProbe
{
    const MMLineTextFormat *format;
    MMI32 space_width, expected_tabs;
    int measure_status, length_status, reflow_status;
    int measures, lengths, reflows;
} LineTextFormatProbe;

static int line_text_measure(void *context, MMI32 id, MMU32 style, MMI32 size, MMI32 *width, MMI32 *height)
{
    LineTextFormatProbe *probe = context;
    ++probe->measures;
    if (id != 7 || style || size != 13 || height)
        return -90;
    *width = probe->space_width;
    return probe->measure_status;
}

static int line_text_length(void *context, MMI32 *length)
{
    LineTextFormatProbe *probe = context;
    ++probe->lengths;
    if (probe->format->tab_count != probe->expected_tabs)
        return -90;
    *length = 9;
    return probe->length_status;
}

static int line_text_reflow(void *context, MMI32 at, MMI32 inserted, MMI32 deleted)
{
    LineTextFormatProbe *probe = context;
    ++probe->reflows;
    if (at || inserted != 9 || deleted != 9 || probe->format->tab_count != probe->expected_tabs)
        return -90;
    return probe->reflow_status;
}

static int test_line_text_format(void)
{
    static const MMLineTextTabServices services = {line_text_length, line_text_reflow};
    MMLineTextFormat format = {0};
    MMTextCharacterCache character;
    MMTextParagraphCache paragraph;
    LineTextFormatProbe probe = {NULL, 8, 0, -73, 1, 1, 0, 0, 0};
    probe.format = &format;
    CHECK(mm_line_text_format_init(&format, 7, 0x80000001UL, 13, MM_LINE_TEXT_DEFAULT_TABS,
                                   line_text_measure, &probe) == -73);
    CHECK(probe.measures == 1 && !format.font_id && !format.tab_count);
    probe.measure_status = 1;
    CHECK(mm_line_text_format_init(&format, 7, 0x80000001UL, 13, MM_LINE_TEXT_DEFAULT_TABS,
                                   line_text_measure, &probe) == 1);
    CHECK(probe.measures == 2 && format.font_id == 7 && format.font_size == 13 && format.style == 0x80000001UL);
    CHECK(format.space_width == 8 && format.tab_count == 4 && mm_line_text_tab_width(&format) == 32);
    mm_line_text_fetch_character(&format, 7, &character);
    mm_line_text_fetch_paragraph(&format, 7, &paragraph);
    CHECK(!character.first && character.end == 7 && !paragraph.first && paragraph.end == 7);
    CHECK(character.value.style == 0x80000001UL && character.value.font == 7 && character.value.height == 13);
    CHECK(!character.value.offset && character.value.foreground == 0x01000000UL &&
          character.value.background == 0x01ffffffUL);
    CHECK(!paragraph.value.justification && !paragraph.value.indent && paragraph.value.tab == 32);
    CHECK(paragraph.value.line == 256 && paragraph.value.after == 256 &&
          !paragraph.value.extra_line && !paragraph.value.extra_after);

    CHECK(mm_line_text_set_tab_width(&format, 39, &services, &probe) == 0);
    CHECK(!probe.lengths && !probe.reflows);
    probe.expected_tabs = 5;
    CHECK(mm_line_text_set_tab_width(&format, 47, &services, &probe) == 1);
    CHECK(probe.lengths == 1 && probe.reflows == 1 && mm_line_text_tab_width(&format) == 40);

    probe.expected_tabs = 4094;
    CHECK(mm_line_text_set_tab_width(&format, 32767, &services, &probe) == 1);
    CHECK(probe.lengths == 2 && probe.reflows == 2 && mm_line_text_tab_width(&format) == 32752);

    probe.expected_tabs = 1;
    probe.reflow_status = -74;
    CHECK(mm_line_text_set_tab_width(&format, -7, &services, &probe) == -74);
    CHECK(probe.lengths == 3 && probe.reflows == 3 && format.tab_count == 1);
    CHECK(mm_line_text_set_tab_width(&format, 8, &services, &probe) == 0 && probe.reflows == 3);

    probe.expected_tabs = 3;
    probe.length_status = -75;
    CHECK(mm_line_text_set_tab_width(&format, 24, &services, &probe) == -75);
    CHECK(probe.lengths == 4 && probe.reflows == 3 && format.tab_count == 3);

    CHECK(mm_line_text_format_init(&format, 7, 0, 13, MM_STORAGE_LIMIT, line_text_measure, &probe) == 1);
    CHECK(format.tab_count == MM_STORAGE_LIMIT - 1 && mm_line_text_tab_width(&format) == -8);
    mm_line_text_fetch_paragraph(&format, 1, &paragraph);
    CHECK(!paragraph.first && paragraph.end == 1 && paragraph.value.tab == -8);
    probe.space_width = 0;
    CHECK(mm_line_text_format_init(&format, 7, 0, 13, 4, line_text_measure, &probe) == 1);
    CHECK(mm_line_text_set_tab_width(&format, 12, &services, &probe) == 0);
    CHECK(probe.lengths == 4 && format.tab_count == 4 && !mm_line_text_tab_width(&format));
    return 0;
}

typedef struct ViewLifecycle
{
    MMRichTextLineCache cache;
    MMRichTextViewOperation calls[12];
    MMI32 width, length, reflow_length;
    int count, fail_at, allow_register, allow_port, allow_formatter, formatter, port_refs;
} ViewLifecycle;

static int view_lifecycle_call(void *context, MMRichTextViewOperation op, MMRichTextViewRequest *q)
{
    ViewLifecycle *test = context;
    test->calls[test->count++] = op;
    if (test->count == test->fail_at)
        return -73;
    switch (op)
    {
    case MM_RICH_VIEW_REGISTER: return test->allow_register;
    case MM_RICH_VIEW_NEW_PORT:
        if (q->bounds.left || q->bounds.top || q->bounds.right != 1 || q->bounds.bottom != 1 || q->value != 8)
            return -74;
        /* The two port paths both grant the initializer a reference. */
        /* fall through */
    case MM_RICH_VIEW_RETAIN_PORT:
        if (test->cache.rows.storage != &test->cache.storage)
            return -75;
        if (test->allow_port)
        {
            q->port = &test->port_refs;
            ++test->port_refs;
        }
        break;
    case MM_RICH_VIEW_NEW_FORMATTER:
        if (q->port != &test->port_refs || test->port_refs != 1)
            return -76;
        if (test->allow_formatter)
        {
            test->formatter = 1;
            ++test->port_refs;
        }
        break;
    case MM_RICH_VIEW_RELEASE_PORT:
        if (q->port != &test->port_refs)
            return -77;
        --test->port_refs;
        break;
    case MM_RICH_VIEW_HAS_FORMATTER:
        if (test->port_refs != test->formatter)
            return -78;
        return test->formatter;
    case MM_RICH_VIEW_WIDTH: q->value = test->width; break;
    case MM_RICH_VIEW_LENGTH: q->value = test->length; break;
    case MM_RICH_VIEW_REFLOW: test->reflow_length = q->value; break;
    case MM_RICH_VIEW_RELEASE_FORMATTER:
        if (test->formatter)
            --test->port_refs;
        test->formatter = 0;
        break;
    default: break;
    }
    return 1;
}

static void init_view_lifecycle(ViewLifecycle *test)
{
    memset(test, 0, sizeof(*test));
    test->allow_register = test->allow_port = test->allow_formatter = 1;
    test->width = 100;
    test->length = 17;
}

static int test_rich_view_lifecycle(void)
{
    static const MMRichTextViewOperation formatting[] = {
        MM_RICH_VIEW_REGISTER, MM_RICH_VIEW_NEW_PORT, MM_RICH_VIEW_NEW_FORMATTER, MM_RICH_VIEW_RELEASE_PORT,
        MM_RICH_VIEW_HAS_FORMATTER, MM_RICH_VIEW_WIDTH, MM_RICH_VIEW_LENGTH, MM_RICH_VIEW_REFLOW
    };
    MMStorageAllocator allocator = {NULL, cache_resize, cache_release};
    MMRichTextViewServices services;
    ViewLifecycle test;
    int i;
    services.context = &test;
    services.call = view_lifecycle_call;

    init_view_lifecycle(&test);
    CHECK(mm_rich_text_view_init(&test.cache, &allocator, 1, 1, &services) == 1);
    CHECK(test.count == 8 && test.formatter && test.port_refs == 1 && test.reflow_length == 17);
    CHECK(test.cache.rows.trash_unused);
    for (i = 0; i < test.count; ++i)
        CHECK(test.calls[i] == formatting[i]);
    test.count = 0;
    CHECK(mm_rich_text_view_dispose(&test.cache, &services) == 1 && !test.formatter && !test.port_refs);
    CHECK(test.count == 1 && test.calls[0] == MM_RICH_VIEW_RELEASE_FORMATTER);

    init_view_lifecycle(&test);
    test.width = 0;
    CHECK(mm_rich_text_view_init(&test.cache, &allocator, 0, 0, &services) == 1);
    CHECK(test.count == 6 && test.calls[1] == MM_RICH_VIEW_RETAIN_PORT && !test.reflow_length);
    CHECK(mm_rich_text_view_dispose(&test.cache, &services) == 1 && !test.port_refs);

    init_view_lifecycle(&test);
    test.allow_register = 0;
    CHECK(mm_rich_text_view_init(&test.cache, &allocator, 0, 0, &services) == 0 && test.count == 1);
    CHECK(!test.cache.rows.storage);
    test.count = 0;
    test.allow_register = 1;
    test.allow_port = 0;
    CHECK(mm_rich_text_view_init(&test.cache, &allocator, 0, 1, &services) == 0 && test.count == 2);
    CHECK(mm_rich_text_view_dispose(&test.cache, &services) == 1);
    test.count = 0;
    test.allow_port = 1;
    test.allow_formatter = 0;
    CHECK(mm_rich_text_view_init(&test.cache, &allocator, 0, 1, &services) == 0);
    CHECK(test.count == 5 && test.calls[3] == MM_RICH_VIEW_RELEASE_PORT && !test.port_refs);
    CHECK(mm_rich_text_view_dispose(&test.cache, &services) == 1);
    for (i = 1; i <= 8; ++i)
    {
        init_view_lifecycle(&test);
        test.fail_at = i;
        CHECK(mm_rich_text_view_init(&test.cache, &allocator, 0, 1, &services) == -73);
        CHECK(test.count == i && !memcmp(test.calls, formatting, i * sizeof(*formatting)));
        CHECK(!test.reflow_length);
        test.count = test.fail_at = 0;
        CHECK(mm_rich_text_view_dispose(&test.cache, &services) == 1);
    }

    return 0;
}

int main(void)
{
    Host h;
    MMRichTextProvider p;
    MMRichTextRun r;
    int i, maximum, status;
    MMU32 ch;
    CHECK(!test_caption_layout());
    CHECK(!test_caption_carets());
    CHECK(!test_rich_text_hits());
    CHECK(!test_rich_text_caret_measurement());
    CHECK(!test_rich_text_drawing());
    CHECK(!test_rich_text_line_cache());
    CHECK(!test_rich_text_cache_failures());
    CHECK(!test_rich_text_reflow());
    CHECK(!test_rich_text_reflow_redraw());
    CHECK(!test_rich_view_edit_damage());
    CHECK(!test_rich_view_scroll_limits());
    CHECK(!test_rich_view_caret_position());
    CHECK(!test_line_text_format());
    CHECK(!test_rich_view_lifecycle());
    for (ch = 0; ch < 65536U; ++ch)
    {
        MMU32 expected = ch == '\r' ? 22 : ch == '\n' ? 24 : ch == '\t' ? 52 :
                         ch == ' ' ? 5 : ch < 32 || ch == 127 ? 16 : 0;
        CHECK(mm_rich_text_flags(ch) == expected);
    }
    p = setup(&h, "AA BB\r\n");
    CHECK(!mm_rich_text_line(&p, 18, 0, 7));
    CHECK(h.line.ccp == 3 && h.line.dyp == 16 && h.line.dypAscent == 13 && h.line.dypTot == 7);
    CHECK(!mm_rich_text_line(&p, 18, 3, 23));
    CHECK(h.line.ccp == 4 && h.line.dypTot == 23);
    p = setup(&h, "\tA\r"); h.paragraph.justification = 2;
    h.paragraph.lineScale = 128; h.paragraph.extraLine = 3;
    h.paragraph.afterScale = 512; h.paragraph.extraAfter = 1;
    CHECK(!mm_rich_text_line(&p, 100, 0, 0));
    CHECK(h.line.xpLeft == 38 && h.line.ccp == 3 && h.line.dyp == 23);
    p = setup(&h, "A\r"); h.paragraph.lineScale = -129; h.paragraph.extraLine = 10;
    CHECK(!mm_rich_text_line(&p, 100, 0, 0)); CHECK(h.line.dyp == 2);
    /* Signed short spacing wraps before the paragraph multiplier. */
    h.paragraph.lineScale = 256; h.paragraph.extraLine = 32760;
    h.paragraph.afterScale = -256;
    CHECK(!mm_rich_text_line(&p, 100, 0, 0)); CHECK(h.line.dyp == 32760);
    h.paragraph.extraLine = 0; h.paragraph.afterScale = 256;
    /* Large multipliers must use the full product before division. */
    h.ascent = 32765; h.descent = 2; h.paragraph.lineScale = 2147483647L; h.paragraph.extraLine = 200;
    CHECK(!mm_rich_text_line(&p, 100, 0, 0)); CHECK(h.line.dyp == 72);
    h.paragraph.lineScale = (-2147483647L - 1);
    CHECK(!mm_rich_text_line(&p, 100, 0, 0)); CHECK(h.line.dyp == 200);
    p = setup(&h, "\1\nA\r"); h.object = 1;
    memset(&r, 0, sizeof(r));
    CHECK(!mm_rich_text_run_init(&r, &p, &h.paragraph, 0, h.length, 0, 5, 5));
    CHECK(!mm_rich_text_run_next(&r, 0)); CHECK(r.data.cpLim == 0 && !r.object);
    CHECK(!mm_rich_text_run_next(&r, 1));
    CHECK(r.object && r.lineBreak && r.data.cpLim == 2 && r.data.xpLim == 11 && r.ascent == 23);
    /* Object flags survive reinitialization followed by an empty next call. */
    CHECK(!mm_rich_text_run_init(&r, &p, &h.paragraph, 4, 4, 0, 5, 5));
    CHECK(!r.lineBreak && r.object);
    CHECK(!mm_rich_text_run_next(&r, 0)); CHECK(r.object);
    p = setup(&h, "\t\tA\r");
    memset(&r, 0, sizeof(r));
    CHECK(!mm_rich_text_run_init(&r, &p, &h.paragraph, 0, h.length, 0, 1, 1));
    CHECK(!mm_rich_text_run_next(&r, 1));
    CHECK(r.data.cpLim == 1 && r.data.xpLim == 18 && r.data.xpLimDraw == 0 && r.lineBreak);
    p = setup(&h, "");
    h.length = h.styleLimit = 260;
    for (i = 0; i < 260; ++i) h.text[i] = i < 127 ? 0x3a9 : i < 259 ? '\n' : '\r';
    memset(&r, 0, sizeof(r));
    CHECK(!mm_rich_text_run_init(&r, &p, &h.paragraph, 0, 128, 0, 10000, 10000));
    CHECK(!mm_rich_text_run_next(&r, 1));
    CHECK(r.data.cpLim == 259 && r.data.cpLimDraw == 127);
    /* Errors stop immediately, preserve the exact callback error and never
     * publish a completed line. Exercise every callback of a successful line. */
    p = setup(&h, "AV AV\r"); CHECK(!mm_rich_text_line(&p, 18, 0, 7)); maximum = h.calls;
    for (i = 1; i <= maximum; ++i)
    {
        p = setup(&h, "AV AV\r"); h.failAt = i;
        status = mm_rich_text_line(&p, 18, 0, 7);
        CHECK(status == -73 && h.calls == i && h.published != 3);
        CHECK(h.line.cpMin == -99 && h.line.dypAscent == -99);
    }
    p = setup(&h, "A\r"); h.styleLimit = 0;
    CHECK(!mm_rich_text_line(&p, 100, 0, 0));
    CHECK(h.invalid == 1 && h.line.ccp == 0 && h.line.dyp == 1 && h.line.dypAscent == 1);
    p.unitBytes = 4; memset(&r, 0, sizeof(r));
    CHECK(mm_rich_text_run_init(&r, &p, &h.paragraph, 0, 0, 0, 0, 0) < 0);
    puts("C89 rich-text runs, wrapping, spacing, objects, UTF-16, failures and flags passed");
    return 0;
}
