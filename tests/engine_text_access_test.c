#include "mm/text_access.h"
#include "mm/byte_text.h"
#include "mm/document_scroll.h"
#include "mm/graphics_damage.h"
#include "mm/pixel_paint.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void check(int ok, int line)
{
    if (!ok)
    {
        fprintf(stderr, "text access failed at %d\n", line);
        exit(1);
    }
}
#define CHECK(x) check(!!(x), __LINE__)
enum { TEST_CHARACTERS = 2400 };
typedef struct Host
{
    MMTextAccessServices s;
    MMTextCache cache;
    MMPieceTable pieces;
    unsigned short storage[512], alternate[512], text[4096];
    MMI32 characters, fetch_at, fetch_bytes;
    int fetches, caches, reads, lowers, patterns, diagnostics[2], fail_fetch, fail_cache, fail_read, fail_lower,
        fail_pattern, result, alternate_cache, file_refs;
} Host;
static MMU32 at(const void *p, MMI32 i, unsigned unit)
{
    unsigned short v;
    if (unit == 1)
        return ((const unsigned char *)p)[i];
    memcpy(&v, (const unsigned char *)p + 2 * i, 2);
    return v;
}
static void store(void *p, MMI32 i, unsigned unit, MMU32 v)
{
    unsigned short w = (unsigned short)v;
    if (unit == 1)
        ((unsigned char *)p)[i] = (unsigned char)v;
    else
        memcpy((unsigned char *)p + 2 * i, &w, 2);
}
static unsigned classify(void *v, MMU32 ch)
{
    (void)v;
    return ch == '\r'                ? MM_TEXT_CHAR_BREAK | MM_TEXT_CHAR_MAY_BREAK
           : ch == '\n'              ? MM_TEXT_CHAR_IGNORE
           : ch == ' ' || ch == '\t' ? MM_TEXT_CHAR_MAY_BREAK
                                     : 0;
}
static MMU32 lower_value(MMU32 ch)
{
    return ch >= 'A' && ch <= 'Z' ? ch + 32 : ch == 0x141 ? 0x161 : ch;
}
static void retain(void *v, void *file)
{
    Host *h = (Host *)v;
    CHECK(file == h);
    ++h->file_refs;
}
static void release(void *v, void *file)
{
    Host *h = (Host *)v;
    CHECK(file == h && h->file_refs > 0);
    --h->file_refs;
}
static int read_file(void *v, const MMFilePiece *p, void *out)
{
    Host *h = (Host *)v;
    CHECK(p->file == h && p->offset + p->length <= h->characters * h->cache.unit);
    h->fetch_at = p->offset;
    h->fetch_bytes = p->length;
    if (++h->fetches == h->fail_fetch)
        return 0;
    memcpy(out, (const unsigned char *)h->text + p->offset, p->length);
    return 1;
}
static void open_pieces(Host *h)
{
    MMPieceFiles files;
    MMFilePiece piece;
    if (h->pieces.group.storage)
        return;
    memset(&files, 0, sizeof(files));
    files.context = h;
    files.retain = retain;
    files.release = release;
    files.read = read_file;
    CHECK(mm_piece_table_init(&h->pieces, NULL, &files, 0) == MM_DATA_OK);
    piece.file = h;
    piece.offset = 0;
    piece.length = h->characters * h->cache.unit;
    CHECK(mm_piece_table_replace_file(&h->pieces, 0, 0, &piece, 0) == MM_DATA_OK);
}
static void dispose(Host *h)
{
    if (h->pieces.group.storage)
    {
        CHECK(mm_piece_table_dispose(&h->pieces) == MM_DATA_OK);
        CHECK(!h->file_refs);
    }
}
static int fill(Host *h, MMI32 first, MMI32 end)
{
    open_pieces(h);
    return mm_text_cache_fill(&h->cache, first, end, &h->pieces);
}
static int cache(void *v, MMI32 first, MMI32 end)
{
    Host *h = (Host *)v;
    MMI32 i;
    int r;
    if (++h->caches == h->fail_cache)
        return h->result;
    if (h->alternate_cache)
    {
        h->cache.data = h->alternate;
        h->cache.first = first > 2 ? first - 2 : 0;
        h->cache.end = end;
        for (i = h->cache.first; i < end; ++i)
            store(h->cache.data, i - h->cache.first, h->cache.unit, at(h->text, i, h->cache.unit));
        return 1;
    }
    r = fill(h, first, end);
    CHECK(r == MM_DATA_OK || r == MM_DATA_IO);
    return 1;
}
static int character(void *v, MMI32 cp, MMU32 *out)
{
    Host *h = (Host *)v;
    CHECK(cp >= 0 && cp < h->characters);
    if (++h->reads == h->fail_read)
        return h->result;
    return mm_text_access_character(cp, out, &h->s);
}
static int lower(void *v, MMU32 ch, MMU32 *out)
{
    Host *h = (Host *)v;
    if (++h->lowers == h->fail_lower)
        return h->result;
    *out = lower_value(ch);
    return 1;
}
static int lower_pattern(void *v, void *p, MMI32 count)
{
    Host *h = (Host *)v;
    MMI32 i;
    if (++h->patterns == h->fail_pattern)
        return h->result;
    for (i = 0; i < count; ++i)
        store(p, i, h->cache.unit, lower_value(at(p, i, h->cache.unit)));
    return 1;
}
static void diagnostic(void *v, int kind)
{
    Host *h = (Host *)v;
    CHECK(kind == MM_TEXT_ISOLATED_LF || kind == MM_TEXT_NO_FINAL_CR);
    ++h->diagnostics[kind == MM_TEXT_NO_FINAL_CR];
}
static void init(Host *h, unsigned unit)
{
    MMI32 i;
    const unsigned char pattern[] = {'A', 'b', ' ', '\r', '\n', '\n', 'X', '\t', 0, 'q'};
    dispose(h);
    memset(h, 0, sizeof(*h));
    h->cache.data = h->storage;
    h->cache.unit = unit;
    h->characters = TEST_CHARACTERS;
    h->result = -1;
    for (i = 0; i < h->characters; ++i)
        store(h->text, i, unit, pattern[i % 10]);
    store(h->text, h->characters - 1, unit, '\r');
    h->s.context = h;
    h->s.state = &h->cache;
    h->s.cache = cache;
    h->s.character = character;
    h->s.classify = classify;
    h->s.lower = lower;
    h->s.lower_pattern = lower_pattern;
    h->s.diagnostic = diagnostic;
}
static void contents(Host *h)
{
    MMI32 i;
    CHECK(h->cache.first >= 0 && h->cache.end >= h->cache.first && h->cache.end <= h->characters &&
          h->cache.end - h->cache.first <= 512);
    for (i = h->cache.first; i < h->cache.end; ++i)
        CHECK(at(h->cache.data, i - h->cache.first, h->cache.unit) == at(h->text, i, h->cache.unit));
}
static MMU32 random_word(MMU32 *state)
{
    *state = *state * 1664525U + 1013904223U;
    return *state;
}
static void fills(void)
{
    Host h = {0};
    unsigned unit;
    MMI32 a, b, i;
    MMU32 state = 2026, ch;
    for (unit = 1; unit <= 2; ++unit)
    {
        init(&h, unit);
        CHECK(cache(&h, 0, 1) == 1 && h.cache.first == 0 && h.cache.end == 512 && h.fetches == 1);
        CHECK(cache(&h, 20, 40) == 1 && h.fetches == 1);
        CHECK(cache(&h, 500, 700) == 1 && h.cache.first == 188 && h.cache.end == 700 &&
              h.fetch_at == 512 * (MMI32)unit && h.fetch_bytes == 188 * (MMI32)unit);
        contents(&h);
        CHECK(cache(&h, 1000, 1001) == 1 && h.cache.first == 489 && h.cache.end == 1001);
        contents(&h);
        CHECK(cache(&h, 1, 30) == 1 && h.cache.first == 1 && h.cache.end == 513 && h.fetch_at == (MMI32)unit &&
              h.fetch_bytes == 488 * (MMI32)unit);
        contents(&h);
        for (i = 0; i < 1000; ++i)
        {
            a = (MMI32)(random_word(&state) % TEST_CHARACTERS);
            b = a + 1 + (MMI32)(random_word(&state) % (MMU32)(h.characters - a));
            if (b - a > 512)
                b = a + 512;
            CHECK(cache(&h, a, b) == 1 && h.cache.first <= a && h.cache.end >= b);
            contents(&h);
        }
        init(&h, unit);
        h.alternate_cache = 1;
        CHECK(mm_text_access_character(17, &ch, &h.s) == 1 && ch == at(h.text, 17, unit) &&
              h.cache.data == h.alternate);
        {
            unsigned short out[700];
            CHECK(mm_text_access_fetch(0, 700, out, &h.s) == 1 && !memcmp(out, h.text, 700 * unit));
            init(&h, unit);
            memset(out, 0xa3, sizeof(out));
            h.fail_cache = 2;
            CHECK(mm_text_access_fetch(0, 700, out, &h.s) == -1 && !memcmp(out, h.text, 512 * unit));
            CHECK(((unsigned char *)out)[512 * unit] == 0xa3);
            h.caches = 0;
            h.fail_cache = 1;
            ch = 123;
            h.cache.first = h.cache.end = 0;
            CHECK(mm_text_access_character(17, &ch, &h.s) == -1 && ch == 123);
        }
    }
    dispose(&h);
}
static void poisoned(Host *h, MMI32 first, MMI32 end)
{
    MMI32 i;
    unsigned char *bytes = (unsigned char *)h->cache.data;
    CHECK(first >= h->cache.first && end <= h->cache.end);
    for (i = (first - h->cache.first) * h->cache.unit; i < (end - h->cache.first) * (MMI32)h->cache.unit; ++i)
        CHECK(bytes[i] == 0xa3);
}
static void failed_reads(void)
{
    Host h = {0};
    unsigned unit;
    MMU32 ch;
    for (unit = 1; unit <= 2; ++unit)
    {
        init(&h, unit);
        h.fail_fetch = 1;
        CHECK(fill(&h, 1000, 1001) == MM_DATA_IO && h.cache.first == 744 && h.cache.end == 1256);
        poisoned(&h, 744, 1256);
        CHECK(mm_text_access_character(1000, &ch, &h.s) == 1 && ch == (unit == 1 ? 0xa3 : 0xa3a3) && h.fetches == 1);

        init(&h, unit);
        CHECK(fill(&h, 1000, 1001) == MM_DATA_OK);
        h.fail_fetch = 2;
        CHECK(fill(&h, 500, 501) == MM_DATA_IO && h.cache.first == 500 && h.cache.end == 1012);
        poisoned(&h, 500, 744);
        CHECK(!memcmp((unsigned char *)h.cache.data + 244 * unit, (unsigned char *)h.text + 744 * unit, 268 * unit));

        init(&h, unit);
        CHECK(fill(&h, 0, 1) == MM_DATA_OK);
        h.fail_fetch = 2;
        CHECK(fill(&h, 600, 601) == MM_DATA_IO && h.cache.first == 89 && h.cache.end == 601);
        poisoned(&h, 512, 601);
        CHECK(!memcmp(h.cache.data, (unsigned char *)h.text + 89 * unit, 423 * unit));

        init(&h, unit);
        open_pieces(&h);
        CHECK(mm_piece_table_replace(&h.pieces, 800 * unit, unit, (unsigned char *)h.text + 800 * unit, unit) ==
              MM_DATA_OK);
        h.fail_fetch = 1;
        CHECK(fill(&h, 1000, 1001) == MM_DATA_IO && h.cache.first == 744 && h.cache.end == 1256 && h.fetches == 2);
        poisoned(&h, 744, 800);
        CHECK(!memcmp((unsigned char *)h.cache.data + 56 * unit, (unsigned char *)h.text + 800 * unit, 456 * unit));
    }
    dispose(&h);
}
static void invalidations(void)
{
    Host h = {0};
    unsigned unit;
    MMI32 cp, ins, del, old_first, old_end, front, back, expected_first, expected_end, i;
    MMU32 state = 17;
    for (unit = 1; unit <= 2; ++unit)
        for (i = 0; i < 800; ++i)
        {
            init(&h, unit);
            cp = (MMI32)(random_word(&state) % TEST_CHARACTERS);
            CHECK(cache(&h, cp, cp + 1) == 1);
            old_first = h.cache.first;
            old_end = h.cache.end;
            cp = (MMI32)(random_word(&state) % TEST_CHARACTERS);
            del = (MMI32)(random_word(&state) % 60);
            if (del >= TEST_CHARACTERS - cp)
                del = TEST_CHARACTERS - 1 - cp;
            ins = (MMI32)(random_word(&state) % 32);
            expected_first = old_first;
            expected_end = old_end;
            if (old_end > cp && (ins || del))
            {
                if (old_first >= cp + del)
                {
                    expected_first += ins - del;
                    expected_end += ins - del;
                }
                else
                {
                    front = cp > old_first ? cp - old_first : 0;
                    back = old_end > cp + del ? old_end - cp - del : 0;
                    if (!front && !back)
                        expected_first = expected_end = 0;
                    else if (front >= back)
                        expected_end = cp;
                    else
                    {
                        expected_first = cp + ins;
                        expected_end = expected_first + back;
                    }
                }
            }
            memmove((unsigned char *)h.text + (cp + ins) * unit, (unsigned char *)h.text + (cp + del) * unit,
                    (size_t)(TEST_CHARACTERS - cp - del) * unit);
            memset((unsigned char *)h.text + cp * unit, 0, (size_t)ins * unit);
            h.characters += ins - del;
            mm_text_cache_invalidate(&h.cache, cp, ins, del);
            CHECK(h.cache.first == expected_first && h.cache.end == expected_end);
            contents(&h);
        }
    dispose(&h);
}
static void navigation(void)
{
    Host h = {0};
    unsigned unit;
    MMI32 starts[64], words[64], paragraphs = 0, word_count = 0, cp, i, first, end, previous, next, pword, nword, value;
    int j, failure, r;
    const unsigned char text[] = {'A', 'b', ' ', 'C', '\r', '\n', '\n', 'D', '\t', 'E', 0, 'f', '\r', '\r', 'Z', '\r'};
    for (unit = 1; unit <= 2; ++unit)
    {
        init(&h, unit);
        h.characters = sizeof(text);
        starts[0] = 0;
        paragraphs = 1;
        word_count = 0;
        for (cp = 0; cp < h.characters; ++cp)
            store(h.text, cp, unit, text[cp]);
        for (cp = 1; cp < h.characters; ++cp)
            if (text[cp] != '\n')
            {
                i = cp - 1;
                while (i >= 0 && text[i] == '\n')
                    --i;
                if (i >= 0 && text[i] == '\r')
                    starts[paragraphs++] = cp;
            }
        for (cp = 0; cp < h.characters; ++cp)
            if (!classify(&h, text[cp]) && (cp == 0 || classify(&h, text[cp - 1])))
                words[word_count++] = cp;
        for (cp = 0; cp <= h.characters; ++cp)
        {
            first = 0;
            end = h.characters;
            for (i = 0; i < paragraphs; ++i)
            {
                if (starts[i] <= (cp == h.characters ? cp - 1 : cp))
                    first = starts[i];
                else
                {
                    end = starts[i];
                    break;
                }
            }
            CHECK(mm_text_navigate(MM_TEXT_NAV_START, cp, 0, h.characters, &value, &h.s) == 1 && value == first);
            CHECK(mm_text_navigate(MM_TEXT_NAV_END, cp, 0, h.characters, &value, &h.s) == 1 &&
                  value == (cp == h.characters ? h.characters : end));
            CHECK(mm_text_navigate(MM_TEXT_NAV_IS_START, cp, 0, h.characters, &value, &h.s) == 1 &&
                  value == (cp == first && cp < h.characters));
            previous = cp;
            if (previous)
                do
                {
                    --previous;
                } while (previous > 0 && text[previous] == '\n');
            next = cp;
            if (next < h.characters)
            {
                ++next;
                while (next < h.characters && text[next] == '\n')
                    ++next;
            }
            pword = 0;
            nword = h.characters;
            for (i = 0; i < word_count; ++i)
            {
                if (words[i] < cp)
                    pword = words[i];
                if (words[i] > cp && nword == h.characters)
                    nword = words[i];
            }
            CHECK(mm_text_navigate(MM_TEXT_NAV_PREVIOUS, cp, 0, h.characters, &value, &h.s) == 1 && value == previous);
            CHECK(mm_text_navigate(MM_TEXT_NAV_NEXT, cp, 0, h.characters, &value, &h.s) == 1 && value == next);
            CHECK(mm_text_navigate(MM_TEXT_NAV_PREVIOUS, cp, 1, h.characters, &value, &h.s) == 1 && value == pword);
            CHECK(mm_text_navigate(MM_TEXT_NAV_NEXT, cp, 1, h.characters, &value, &h.s) == 1 && value == nword);
        }
        for (j = 0; j < 5; ++j)
            for (failure = 0; failure >= -2; --failure)
            {
                h.fail_read = h.reads + 1;
                h.result = failure;
                value = 123;
                r = mm_text_navigate(j, 3, 0, h.characters, &value, &h.s);
                CHECK(r == failure && value == 123);
            }
        init(&h, unit);
        h.characters = 4;
        store(h.text, 0, unit, '\n');
        store(h.text, 1, unit, '\n');
        store(h.text, 2, unit, 'A');
        store(h.text, 3, unit, '\r');
        CHECK(mm_text_navigate(MM_TEXT_NAV_IS_START, 2, 0, 4, &value, &h.s) == 1 && !value && h.diagnostics[0] == 1);
        h.cache.first = h.cache.end = 0;
        store(h.text, 3, unit, 'B');
        CHECK(mm_piece_table_replace(&h.pieces, 3 * unit, unit, (unsigned char *)h.text + 3 * unit, unit) == MM_DATA_OK);
        CHECK(mm_text_navigate(MM_TEXT_NAV_END, 2, 0, 4, &value, &h.s) == 1 && value == 4 && h.diagnostics[1] == 1);
    }
    dispose(&h);
}
static int naive(Host *h, const void *pattern, MMI32 length, MMI32 first, int sensitive, MMI32 *found)
{
    MMI32 cp, i;
    MMU32 a, b;
    for (cp = first; cp + length <= h->characters; ++cp)
    {
        for (i = 0; i < length; ++i)
        {
            a = at(h->text, cp + i, h->cache.unit);
            b = at(pattern, i, h->cache.unit);
            if (!sensitive)
            {
                a = lower_value(a);
                b = lower_value(b);
            }
            if (a != b)
                break;
        }
        if (i == length)
        {
            *found = cp;
            return 1;
        }
    }
    return 0;
}
static void searches(void)
{
    Host h = {0};
    unsigned unit;
    unsigned short pattern[12], original[12];
    MMU32 state = 91;
    MMI32 n, first, found, a, b, i, iteration;
    int sensitive, expected, r, failure;
    /* Wide values sharing a low byte remain bitmap candidates, but must not
     * compare equal. The coarse bitmap also preserves virtual read order. */
    init(&h, 2);
    h.characters = 5;
    store(h.text, 0, 2, 'B');
    store(h.text, 1, 2, 0x241);
    store(h.text, 2, 2, 0x141);
    store(h.text, 3, 2, 'X');
    store(h.text, 4, 2, '\r');
    store(pattern, 0, 2, 0x141);
    store(pattern, 1, 2, 'X');
    CHECK(mm_text_find(pattern, 2, 2, 0, 5, 1, &a, &b, &h.s) == 1 && a == 2 && b == 4 && h.reads == 4);
    for (unit = 1; unit <= 2; ++unit)
        for (iteration = 0; iteration < 400; ++iteration)
        {
            init(&h, unit);
            h.characters = 80;
            if (unit == 2)
            {
                store(h.text, 8, 2, 0x141);
                store(h.text, 18, 2, 0x241);
            }
            n = 1 + (MMI32)(random_word(&state) % 8);
            first = (MMI32)(random_word(&state) % 81);
            sensitive = (int)(random_word(&state) % 2);
            for (i = 0; i < n; ++i)
                store(pattern, i, unit, at(h.text, (iteration % 3 ? i : (MMI32)(random_word(&state) % 80)), unit));
            memcpy(original, pattern, (size_t)n * unit);
            expected = naive(&h, pattern, n, first, sensitive, &found);
            a = b = 123;
            r = mm_text_find(pattern, n, unit, first, h.characters, sensitive, &a, &b, &h.s);
            CHECK(r == expected && (r ? (a == found && b == found + n) : (a == 123 && b == 123)));
            for (i = 0; i < n; ++i)
                CHECK(at(pattern, i, unit) == (sensitive ? at(original, i, unit) : lower_value(at(original, i, unit))));
        }
    for (unit = 1; unit <= 2; ++unit)
        for (failure = 0; failure >= -2; --failure)
            for (i = 0; i < 3; ++i)
            {
                init(&h, unit);
                store(pattern, 0, unit, 'A');
                store(pattern, 1, unit, 'b');
                a = b = 123;
                h.result = failure;
                if (i == 0)
                    h.fail_pattern = 1;
                else if (i == 1)
                    h.fail_read = 1;
                else
                    h.fail_lower = 1;
                CHECK(mm_text_find(pattern, 2, unit, 0, h.characters, 0, &a, &b, &h.s) == failure && a == 123 &&
                      b == 123);
            }
    dispose(&h);
}
static void byte_line_index(void)
{
    Host h = {0};
    MMByteTextView view;
    MMByteTextRowChanges change;
    MMTextSelection selection = {2, 11, 20, 0};
    MMI32 at, i;
    unsigned short wide[6];
    static const MMI32 starts[] = {0, 0, 0, 0, 4, 4, 4, 4, 8, 8, 10, 10};
    static const char input[] = "A\r\n\nB\nC\r\r\nD";
    init(&h, 1);
    h.characters = sizeof(input) - 1;
    memcpy(h.text, input, sizeof(input) - 1);
    open_pieces(&h);
    CHECK(mm_byte_text_init(&view, NULL, 1));
    for (i = 0; i <= h.characters; ++i)
        CHECK(mm_byte_text_line_start(&view, &h.pieces, i, &at) && at == starts[i]);
    CHECK(!mm_byte_text_line_start(&view, &h.pieces, -1, &at) && at == 10);
    CHECK(!mm_byte_text_line_start(&view, &h.pieces, h.characters + 1, &at) && at == 10);
    wide[3] = 123;
    CHECK(mm_byte_text_next_line(&view, &h.pieces, 0, &at, wide, 3, 2) && at == 4);
    CHECK(wide[0] == 'A' && wide[1] == 13 && wide[2] == 10 && wide[3] == 123);
    CHECK(!mm_byte_text_next_line(&view, &h.pieces, 10, &at, wide, 3, 2) && at == 4 && wide[0] == 'D');
    CHECK(mm_byte_text_read(&h.pieces, 7, 4, wide, 2) == MM_DATA_OK);
    CHECK(wide[0] == 13 && wide[1] == 13 && wide[2] == 10 && wide[3] == 'D');

    CHECK(mm_byte_text_reformat(&view, &h.pieces, 0, 6) && view.lines.count == 4);
    CHECK(mm_byte_text_line_at(&view, -1, 11) == 0 && mm_byte_text_line_at(&view, 4, 11) == 11);
    CHECK(mm_byte_text_line_index(&view, -1, 6) == -1 && mm_byte_text_line_index(&view, 9, 6) == 2);
    CHECK(mm_byte_text_line_at(&view, 1, 11) == 4 && mm_byte_text_line_at(&view, 3, 11) == 10);

    CHECK(mm_piece_table_replace(&h.pieces, 11, 0, "\r", 1) == MM_DATA_OK);
    CHECK(mm_byte_text_refresh_edit(&view, &h.pieces, 6, 11, 1, 0, &selection, NULL, NULL, &change));
    CHECK(change.first == 4 && change.inserted == 1 && !change.deleted && view.lines.count == 5);
    CHECK(mm_byte_text_line_at(&view, 4, 0) == 12 && selection.focus == 11 && selection.timestamp == 20);
    CHECK(mm_piece_table_replace(&h.pieces, 1, 3, NULL, 0) == MM_DATA_OK);
    CHECK(mm_byte_text_refresh_edit(&view, &h.pieces, 6, 1, 0, 3, &selection, NULL, NULL, &change));
    CHECK(change.first == 1 && !change.inserted && change.deleted == 1 && view.lines.count == 4);
    CHECK(selection.anchor == 1 && selection.focus == 8 && selection.timestamp == 0 && !selection.visible);
    CHECK(mm_byte_text_line_at(&view, 1, 0) == 5 && mm_byte_text_line_at(&view, 3, 0) == 9);
    mm_byte_text_set_first_line(&view, 5);
    CHECK(mm_byte_text_reformat(&view, &h.pieces, 0, 2) && view.lines.count == 3);
    CHECK(mm_byte_text_line_at(&view, 0, 0) == 5 && mm_byte_text_line_at(&view, 1, 0) == 7);
    CHECK(mm_byte_text_dispose(&view));
    dispose(&h);
}

static void byte_edit_redraw(void)
{
    static const struct
    {
        MMByteTextRowChanges change;
        int active, invalidate;
        MMI32 top, bottom, scroll;
    } cases[] = {
        {{3, 2, 2}, 0, 1, 16, 40, 0},
        {{3, 2, 1}, 0, 1, 16, 45, 0},
        {{3, 2, 2}, 1, 1, 16, 40, 0},
        {{3, 2, 1}, 1, 1, 16, 32, 8},
        {{3, 1, 2}, 1, 1, 16, 32, -8},
        {{6, 2, 1}, 1, 1, 40, 56, 0},
        {{0, 2, 0}, 1, 0, 0, 0, 16},
        {{0, 0, 0}, 0, 1, 0, 0, 0},
        {{0, 0, 0}, 1, 0, 0, 0, 0}
    };
    MMPixelRect view = {3, 5, 103, 45};
    MMTextRedraw redraw;
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
    {
        mm_byte_text_edit_redraw(&cases[i].change, &view, 6, 8, cases[i].active, &redraw);
        CHECK(redraw.invalidate.left == view.left && redraw.invalidate.right == view.right);
        CHECK(redraw.invalidate.top == cases[i].top && redraw.invalidate.bottom == cases[i].bottom);
        CHECK(redraw.invalidate_needed == cases[i].invalidate && redraw.reset_column == cases[i].active);
        CHECK(redraw.invalidate_mode == (cases[i].active ? MM_GRAPHICS_DAMAGE_DRAW : MM_GRAPHICS_DAMAGE_DEFAULT));
        CHECK(redraw.scroll_y == cases[i].scroll);
        CHECK(redraw.scroll_mode == (cases[i].scroll ? MM_GRAPHICS_DAMAGE_DRAW : MM_GRAPHICS_DAMAGE_NONE));
        if (redraw.scroll_y)
        {
            CHECK(redraw.scroll.left == view.left && redraw.scroll.right == view.right);
            CHECK(redraw.scroll.top == cases[i].bottom && redraw.scroll.bottom == view.bottom);
        }
    }
    view.right = view.left;
    mm_byte_text_edit_redraw(&cases[3].change, &view, 6, 8, 1, &redraw);
    CHECK(redraw.scroll_y == 8 && !redraw.invalidate_needed && redraw.reset_column);
}
static void byte_vertical_scroll(void)
{
    static const char input[] = "A\r\nBB\rC\r\n\nDD\rE\rF\rG\r";
    static const struct
    {
        MMI32 action, value, whole, first, delta;
    } steps[] = {
        {MM_DOC_SCROLL_LINE_UP, 0, 3, 0, 0},
        {MM_DOC_SCROLL_LINE_DOWN, 0, 3, 3, 7},
        {MM_DOC_SCROLL_PAGE_DOWN, 0, 3, 10, 14},
        {MM_DOC_SCROLL_PAGE_UP, 0, 3, 3, -14},
        {MM_DOC_SCROLL_PAGE_UP, 0, 3, 0, -7},
        {MM_DOC_SCROLL_PAGE_DOWN, 0, 1, 3, 7},
        {MM_DOC_SCROLL_TO_VALUE, 8, 3, 6, 7},
        {MM_DOC_SCROLL_TO_VALUE, 8, 3, 6, 0},
        {MM_DOC_SCROLL_TO_VALUE, 999, 3, 17, 21},
        {MM_DOC_SCROLL_PAGE_DOWN, 0, 3, 19, 7},
        {MM_DOC_SCROLL_LINE_DOWN, 0, 3, 19, 0},
        {MM_DOC_SCROLL_TO_VALUE, 999, 3, 17, -7},
        {MM_DOC_SCROLL_TO_VALUE, -5, 3, 0, -21}
    };
    Host h = {0};
    MMByteTextView view;
    MMI32 first = -1, delta = -1;
    unsigned i;
    init(&h, 1);
    h.characters = sizeof(input) - 1;
    memcpy(h.text, input, sizeof(input) - 1);
    open_pieces(&h);
    CHECK(mm_byte_text_init(&view, NULL, 1));
    CHECK(mm_byte_text_scroll(&view, &h.pieces, MM_DOC_SCROLL_TO_VALUE, 8, 0, 0, 7, &first, &delta) == 1);
    CHECK(first == 6 && delta == 0 && view.lines.count == 1);
    CHECK(mm_byte_text_scroll(&view, &h.pieces, MM_DOC_SCROLL_TO_VALUE, 0, 0, 0, 7, &first, &delta) == 1);
    CHECK(first == 0 && delta == 0 && view.lines.count == 1);
    CHECK(mm_byte_text_reformat(&view, &h.pieces, 0, 3));
    CHECK(mm_byte_text_scroll_max(&view, &h.pieces, 3) == 17);
    first = delta = -1;
    CHECK(!mm_byte_text_scroll(&view, &h.pieces, MM_DOC_SCROLL_NONE, 0, 3, 3, 7, &first, &delta));
    CHECK(first == -1 && delta == -1);
    for (i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i)
    {
        CHECK(mm_byte_text_scroll(&view, &h.pieces, steps[i].action, steps[i].value, 3, steps[i].whole, 7,
                                  &first, &delta) == 1);
        CHECK(first == steps[i].first && delta == steps[i].delta);
        CHECK(mm_byte_text_line_at(&view, 0, -1) == first);
        CHECK(mm_byte_text_scroll_max(&view, &h.pieces, 3) == 17);
    }
    CHECK(mm_piece_table_replace(&h.pieces, 0, 19, NULL, 0) == MM_DATA_OK);
    mm_byte_text_invalidate(&view, 0, 0, 19);
    CHECK(mm_byte_text_reformat(&view, &h.pieces, 0, 3) && view.lines.count == 1);
    CHECK(mm_byte_text_scroll_max(&view, &h.pieces, 3) == 0);
    CHECK(mm_byte_text_scroll(&view, &h.pieces, MM_DOC_SCROLL_TO_VALUE, 999, 3, 3, 7, &first, &delta) == 1);
    CHECK(first == 0 && delta == 0);
    CHECK(mm_byte_text_dispose(&view));
    dispose(&h);
}
typedef struct ByteSelectionProbe
{
    MMDocumentScroll target;
    MMI32 focus, focus_x, anchor_x, measured[2];
    unsigned count, fail_at, applied;
    int apply_error;
} ByteSelectionProbe;

static int byte_selection_measure(void *context, MMI32 at, MMI32 *x)
{
    ByteSelectionProbe *probe = context;
    CHECK(probe->count < 2);
    probe->measured[probe->count++] = at;
    *x = at == probe->focus ? probe->focus_x : probe->anchor_x;
    return probe->count == probe->fail_at ? -2 : 1;
}

static int byte_selection_apply(void *context, MMI32 horizontal, MMI32 vertical, MMI32 x, MMI32 y)
{
    ByteSelectionProbe *probe = context;
    CHECK(horizontal == MM_DOC_SCROLL_TO_VALUE && vertical == MM_DOC_SCROLL_TO_VALUE && probe->count == 2);
    ++probe->applied;
    probe->target.horizontal = x;
    probe->target.vertical = y;
    return probe->apply_error ? probe->apply_error : 1;
}

static void byte_selection_scroll(void)
{
    static const char input[] = "A\r\nBB\rC\r\n\nDD\rE\rF\rG\r";
    static const struct
    {
        MMI32 first, horizontal, visible, whole, width, anchor, focus;
        MMI32 anchor_x, focus_x, result, x, byte, measured_anchor;
    } cases[] = {
        {0, 0, 3, 3, 70, 1, 7, 15, 25, 0, -1, -1, 1},
        {6, 0, 3, 3, 70, 4, 7, 15, 25, 1, 0, 3, 4},
        {0, 0, 3, 3, 70, 10, 11, 15, 25, 1, 0, 3, 10},
        {0, 0, 3, 3, 70, 0, 18, 15, 25, 1, 0, 13, 18},
        {13, 0, 3, 3, 70, 18, 1, 15, 25, 1, 0, 0, 1},
        {13, 0, 3, 3, 70, 0, 16, 15, 25, 0, -1, -1, 16},
        {0, 0, 3, 3, 70, 0, 10, 15, 25, 0, -1, -1, 0},
        {0, 0, 0, 0, 70, 1, 7, 15, 25, 1, 0, 6, 7},
        {0, 0, 3, 3, 20, 0, 1, 5, 85, 1, 65, 0, 0},
        {0, 40, 3, 3, 20, 1, 0, 85, 5, 1, 5, 0, 1}
    };
    Host h = {0};
    MMByteTextView view;
    MMDocumentScroll position;
    MMPixelRect bounds = {0, 0, 70, 35};
    ByteSelectionProbe probe = {0};
    unsigned i;
    init(&h, 1);
    h.characters = sizeof(input) - 1;
    memcpy(h.text, input, sizeof(input) - 1);
    open_pieces(&h);
    CHECK(mm_byte_text_init(&view, NULL, 1));
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
    {
        position.vertical = cases[i].first;
        position.horizontal = cases[i].horizontal;
        bounds.right = cases[i].width;
        probe.focus = cases[i].focus;
        probe.focus_x = cases[i].focus_x - position.horizontal;
        probe.anchor_x = cases[i].anchor_x - position.horizontal;
        probe.count = probe.applied = 0;
        probe.target.horizontal = probe.target.vertical = -1;
        mm_byte_text_set_first_line(&view, position.vertical);
        CHECK(mm_byte_text_reformat(&view, &h.pieces, 0, cases[i].visible));
        CHECK(mm_byte_text_reformat(&view, &h.pieces, cases[i].visible, cases[i].visible));
        CHECK(mm_document_scroll_byte_selection(&view, &h.pieces, cases[i].visible, cases[i].whole, &position,
                                                cases[i].anchor, cases[i].focus, &bounds, byte_selection_measure,
                                                &probe, byte_selection_apply) == cases[i].result);
        CHECK(probe.target.horizontal == cases[i].x && probe.target.vertical == cases[i].byte);
        CHECK(probe.applied == (unsigned)cases[i].result);
        CHECK(probe.count == 2 && probe.measured[0] == cases[i].focus && probe.measured[1] == cases[i].measured_anchor);
        CHECK(mm_byte_text_line_at(&view, 0, -1) == cases[i].first);
    }

    probe.target.horizontal = probe.target.vertical = -1;
    probe.count = probe.applied = 0;
    probe.fail_at = 2;
    CHECK(mm_document_scroll_byte_selection(&view, &h.pieces, 3, 3, &position, 1, 0, &bounds,
                                            byte_selection_measure, &probe, byte_selection_apply) == -2);
    CHECK(probe.count == 2 && !probe.applied && probe.target.horizontal == -1 && probe.target.vertical == -1);
    probe.count = 0;
    CHECK(!mm_document_scroll_byte_selection(&view, &h.pieces, 3, 3, &position, 1, h.characters + 1, &bounds,
                                             byte_selection_measure, &probe, byte_selection_apply));
    CHECK(!probe.count && !probe.applied && probe.target.horizontal == -1 && probe.target.vertical == -1);

    probe.fail_at = 0;
    probe.apply_error = -3;
    CHECK(mm_document_scroll_byte_selection(&view, &h.pieces, 3, 3, &position, 1, 0, &bounds,
                                            byte_selection_measure, &probe, byte_selection_apply) == -3);
    CHECK(probe.applied == 1 && probe.target.horizontal == 5 && probe.target.vertical == 0);
    CHECK(mm_byte_text_dispose(&view));
    dispose(&h);
}
typedef struct ByteHitProbe
{
    unsigned unit, fonts, runs, fail_at;
} ByteHitProbe;

static int byte_hit_font(void *context)
{
    ByteHitProbe *probe = context;
    ++probe->fonts;
    return 1;
}

static int byte_hit_width(void *context, void *text, MMI32 count, MMI32 *width)
{
    ByteHitProbe *probe = context;
    MMI32 i;
    CHECK(count > 0);
    for (i = 0; i < count; ++i)
    {
        const MMU32 ch = at(text, i, probe->unit);
        CHECK(ch != 9 && ch != 10 && ch != 13);
    }
    *width = count * 6;
    return ++probe->runs == probe->fail_at ? -3 : 1;
}

static void byte_hits(void)
{
    static const char input[] = "AB\tC\r\n\nD\nE\rF";
    static const struct
    {
        MMI32 x, y, byte;
    } cases[] = {
        {-50, 0, 0}, {-1, 2, 0}, {0, 2, 1}, {6, 2, 2}, {13, 2, 3}, {100, 2, 4},
        {3, 10, 8}, {4, 10, 9}, {99, 10, 10}, {99, 21, 12}, {99, 30, 12}, {99, -10, 0}, {99, -1, 4}
    };
    Host h = {0};
    MMByteTextView view;
    ByteHitProbe probe = {0};
    MMByteTextMetrics metrics = {NULL, -3, 18, 1, byte_hit_font, byte_hit_width};
    unsigned short text[MM_BYTE_TEXT_CACHE_BYTES];
    MMI32 first, count, result;
    unsigned i, unit;
    init(&h, 1);
    h.characters = sizeof(input) - 1;
    memcpy(h.text, input, sizeof(input) - 1);
    open_pieces(&h);
    CHECK(mm_byte_text_init(&view, NULL, 1));
    CHECK(mm_byte_text_reformat(&view, &h.pieces, 0, 3) && view.lines.count == 3);
    metrics.context = &probe;
    for (unit = 1; unit <= 2; ++unit)
    {
        probe.unit = metrics.unit = unit;
        for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
        {
            CHECK(mm_byte_text_hit_point(&view, &h.pieces, cases[i].x, cases[i].y, 10, text, &metrics, &result) == 1);
            CHECK(result == cases[i].byte);
        }
        CHECK(mm_byte_text_read_line(&view, &h.pieces, 0, text, MM_BYTE_TEXT_CACHE_BYTES, unit, &first, &count) ==
              MM_DATA_OK);
        CHECK(first == 0 && count == 7 && at(text, 2, unit) == 9 && at(text, 6, unit) == 10);
        CHECK(mm_byte_text_measure(&metrics, text, count, &result) == 1 && result == 21);
        CHECK(mm_byte_text_hit_line(&view, &h.pieces, 1, 9, 4, text, &metrics, &result) == 1 && result == 9);
        CHECK(mm_byte_text_hit_line(&view, &h.pieces, 1, 12, 99, text, &metrics, &result) == 1 && result == 12);
    }
    CHECK(probe.fonts > 0 && probe.runs > 0);
    result = -1;
    probe.fail_at = probe.runs + 1;
    CHECK(mm_byte_text_hit_point(&view, &h.pieces, 11, 0, 10, text, &metrics, &result) == -3 && result == -1);
    CHECK(!mm_byte_text_hit_point(&view, &h.pieces, 11, 0, 0, text, &metrics, &result) && result == -1);
    CHECK(!mm_byte_text_hit_line(&view, &h.pieces, 1, -1, 11, text, &metrics, &result) && result == -1);
    CHECK(mm_byte_text_dispose(&view));
    dispose(&h);

    init(&h, 1);
    h.characters = MM_BYTE_TEXT_CACHE_BYTES + 2;
    memset(h.text, 'W', h.characters);
    open_pieces(&h);
    CHECK(mm_byte_text_init(&view, NULL, 0));
    CHECK(mm_byte_text_reformat(&view, &h.pieces, 0, 1));
    probe.fail_at = 0;
    CHECK(mm_byte_text_hit_point(&view, &h.pieces, 10000, 0, 12, text, &metrics, &result) == 1);
    CHECK(result == MM_BYTE_TEXT_CACHE_BYTES);
    CHECK(mm_byte_text_hit_line(&view, &h.pieces, 1, MM_BYTE_TEXT_CACHE_BYTES + 1, 10000, text, &metrics, &result) == 1);
    CHECK(result == MM_BYTE_TEXT_CACHE_BYTES);
    CHECK(mm_byte_text_dispose(&view));
    dispose(&h);
}

typedef struct ByteNavigationProbe
{
    MMTextSelectionRange range;
    int calls, fail_at;
} ByteNavigationProbe;

static int byte_key_select(void *context, MMI32 anchor, MMI32 focus)
{
    ByteNavigationProbe *probe = context;
    CHECK(probe->calls == 0);
    if (++probe->calls == probe->fail_at)
        return -4;
    probe->range.anchor = anchor;
    probe->range.focus = focus;
    return 1;
}

static int byte_key_reveal(void *context)
{
    ByteNavigationProbe *probe = context;
    CHECK(probe->calls == 1);
    return ++probe->calls == probe->fail_at ? -4 : 1;
}

static void byte_keyboard_navigation(void)
{
    static const MMTextNavigationEffects effects = {byte_key_select, byte_key_reveal};
    static const char input[] = "AB\tC\r\n\nD\nE\rF";
    static const struct
    {
        int key, command, shift, cached, remains_cached;
        MMI32 whole, anchor, focus, next_anchor, next_focus, column_x;
    } cases[] = {
        {MM_TEXT_KEY_LEFT, 0, 0, 1, 0, 7, 7, 7, 4, 4, 17},
        {MM_TEXT_KEY_RIGHT, 0, 1, 1, 0, 7, 1, 4, 1, 7, 17},
        {MM_TEXT_KEY_RIGHT, 1, 0, 1, 0, 7, 7, 7, 9, 9, 17},
        {MM_TEXT_KEY_RIGHT, 0, 0, 0, 0, 7, 9, 7, 9, 9, 17},
        {MM_TEXT_KEY_LEFT, 0, 0, 0, 0, 7, 0, 0, -1, -1, 17},
        {MM_TEXT_KEY_HOME, 0, 0, 1, 0, 7, 5, 5, 0, 0, 17},
        {MM_TEXT_KEY_END, 0, 0, 1, 0, 7, 2, 2, 4, 4, 17},
        {MM_TEXT_KEY_END, 0, 0, 1, 0, 7, 5, 5, 5, 5, 17},
        {MM_TEXT_KEY_END, 0, 0, 1, 0, 7, 11, 11, 12, 12, 17},
        {MM_TEXT_KEY_END, 1, 0, 1, 0, 7, 2, 12, 12, 12, 17},
        {MM_TEXT_KEY_HOME, 1, 1, 0, 0, 7, 11, 7, 11, 0, 17},
        {MM_TEXT_KEY_DOWN, 0, 0, 0, 1, 7, 2, 2, 10, 10, 17},
        {MM_TEXT_KEY_DOWN, 0, 1, 1, 1, 7, 2, 10, 2, 12, 17},
        {MM_TEXT_KEY_UP, 0, 1, 1, 1, 7, 2, 12, 2, 10, 17},
        {MM_TEXT_KEY_PAGE_DOWN, 0, 0, 0, 1, 1, 2, 2, 10, 10, 17},
        {MM_TEXT_KEY_PAGE_DOWN, 0, 0, 0, 1, 3, 2, 2, 12, 12, 17},
        {MM_TEXT_KEY_PAGE_DOWN, 0, 0, 0, 0, 4, 2, 2, 12, 12, 17},
        {MM_TEXT_KEY_PAGE_UP, 0, 0, 1, 1, 3, 12, 12, 2, 2, 17},
        {MM_TEXT_KEY_UP, 0, 0, 0, 0, 7, 2, 2, 0, 0, 17},
        {MM_TEXT_KEY_DOWN, 0, 0, 0, 0, 7, 12, 12, 12, 12, 11}
    };
    Host h = {0};
    MMByteTextView view;
    ByteHitProbe probe = {0};
    MMByteTextMetrics metrics = {NULL, -3, 18, 1, byte_hit_font, byte_hit_width};
    MMByteTextNavigationLayout layout = {1, 0, 8, NULL, NULL};
    unsigned short text[MM_BYTE_TEXT_CACHE_BYTES];
    MMTextSelection selection = {0};
    MMTextCaretColumn column;
    ByteNavigationProbe navigation = {0};
    unsigned i, unit;
    init(&h, 1);
    h.characters = sizeof(input) - 1;
    memcpy(h.text, input, h.characters);
    open_pieces(&h);
    CHECK(mm_byte_text_init(&view, NULL, 1));
    CHECK(mm_byte_text_reformat(&view, &h.pieces, 0, 1));
    metrics.context = &probe;
    layout.characters = text;
    layout.metrics = &metrics;
    for (unit = 1; unit <= 2; ++unit)
    {
        probe.unit = metrics.unit = unit;
        for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
        {
            probe.fonts = 0;
            layout.whole = cases[i].whole;
            selection.anchor = cases[i].anchor;
            selection.focus = cases[i].focus;
            column.valid = cases[i].cached;
            column.x = 17;
            navigation.calls = 0;
            CHECK(mm_byte_text_navigate(&view, &h.pieces, &layout, &selection, &column, cases[i].key,
                                        cases[i].command, cases[i].shift, &effects, &navigation) == 1);
            CHECK(navigation.calls == 2 && navigation.range.anchor == cases[i].next_anchor &&
                  navigation.range.focus == cases[i].next_focus);
            CHECK(column.valid == cases[i].remains_cached && column.x == cases[i].column_x);
            if (cases[i].key < MM_TEXT_KEY_UP)
                CHECK(!probe.fonts);
        }
    }

    selection.anchor = selection.focus = 2;
    navigation.calls = 0;
    navigation.range.anchor = navigation.range.focus = -1;
    column.valid = 0;
    probe.fail_at = probe.runs + 1;
    CHECK(mm_byte_text_navigate(&view, &h.pieces, &layout, &selection, &column, MM_TEXT_KEY_DOWN,
                                0, 0, &effects, &navigation) == -3);
    CHECK(!navigation.calls && navigation.range.anchor == -1 && navigation.range.focus == -1 && !column.valid);
    column.valid = 1;
    column.x = 17;
    probe.fail_at = probe.runs + 1;
    CHECK(mm_byte_text_navigate(&view, &h.pieces, &layout, &selection, &column, MM_TEXT_KEY_DOWN,
                                0, 0, &effects, &navigation) == -3);
    CHECK(!navigation.calls && navigation.range.anchor == -1 && navigation.range.focus == -1 &&
          column.valid && column.x == 17);

    CHECK(!mm_byte_text_navigate(&view, &h.pieces, &layout, &selection, &column, MM_TEXT_KEY_NONE,
                                0, 0, &effects, &navigation));
    CHECK(!navigation.calls && column.valid);
    navigation.fail_at = 1;
    CHECK(mm_byte_text_navigate(&view, &h.pieces, &layout, &selection, &column, MM_TEXT_KEY_HOME,
                                1, 0, &effects, &navigation) == -4);
    CHECK(navigation.calls == 1 && navigation.range.anchor == -1 && navigation.range.focus == -1 && !column.valid);
    navigation.calls = 0;
    navigation.fail_at = 2;
    CHECK(mm_byte_text_navigate(&view, &h.pieces, &layout, &selection, &column, MM_TEXT_KEY_HOME,
                                1, 0, &effects, &navigation) == -4);
    CHECK(navigation.calls == 2 && navigation.range.anchor == 0 && navigation.range.focus == 0);
    CHECK(mm_byte_text_dispose(&view));
    dispose(&h);
}

typedef struct PaintProbe
{
    char trace[20], text[4];
    MMPixelRect fills[6];
    MMPixelPoint points[4];
    unsigned count, runs, fill_count, fail_at;
} PaintProbe;

static int paint_trace(PaintProbe *probe, char event)
{
    CHECK(probe->count + 1 < sizeof(probe->trace));
    probe->trace[probe->count++] = event;
    probe->trace[probe->count] = 0;
    return probe->count == probe->fail_at ? -3 : 1;
}

static int paint_font(void *context)
{
    return paint_trace(context, 'f');
}

static int paint_measure(void *context, void *text, MMI32 count, MMI32 *width)
{
    (void)text;
    CHECK(count == 1);
    *width = 6;
    return paint_trace(context, 'm');
}

static int paint_fill(void *context, const MMPixelRect *rect)
{
    PaintProbe *probe = context;
    CHECK(probe->fill_count < 6);
    probe->fills[probe->fill_count++] = *rect;
    return paint_trace(probe, 'b');
}

static int paint_run(void *context, void *text, MMI32 count, MMI32 x, MMI32 y)
{
    PaintProbe *probe = context;
    CHECK(count == 1 && probe->runs < 4);
    probe->text[probe->runs] = *(char *)text;
    probe->points[probe->runs].x = x;
    probe->points[probe->runs++].y = y;
    return paint_trace(probe, 'd');
}

static int paint_selection(void *context)
{
    return paint_trace(context, 's');
}

static void byte_draw(void)
{
    static const char input[] = "A\tB\r\nC";
    static const MMByteTextPaint paint = {paint_fill, paint_run, paint_selection};
    static const MMPixelRect view_bounds = {0, 0, 30, 35};
    static const MMPixelRect fills[] = {{11, 0, 23, 10}, {29, 0, 40, 10}, {11, 10, 40, 20}, {8, 20, 30, 31}};
    static const MMPixelPoint points[] = {{5, 0}, {23, 0}, {5, 10}};
    MMPixelRect clip = {8, 3, 40, 31};
    Host h = {0};
    MMByteTextView view;
    PaintProbe probe = {0};
    MMByteTextMetrics metrics = {NULL, 5, 18, 1, paint_font, paint_measure};
    unsigned short text[MM_BYTE_TEXT_CACHE_BYTES];
    init(&h, 1);
    h.characters = sizeof(input) - 1;
    memcpy(h.text, input, sizeof(input) - 1);
    open_pieces(&h);
    CHECK(mm_byte_text_init(&view, NULL, 1));
    CHECK(mm_byte_text_reformat(&view, &h.pieces, 0, 4) && view.lines.count == 2);
    metrics.context = &probe;
    CHECK(mm_byte_text_draw(&view, &h.pieces, &view_bounds, &clip, 10, text, &metrics, &paint, 1) == 1);
    CHECK(!strcmp(probe.trace, "fmdbmdbmdbbs"));
    CHECK(probe.runs == 3 && !memcmp(probe.text, "ABC", 3) && !memcmp(probe.points, points, sizeof(points)));
    CHECK(probe.fill_count == 4 && !memcmp(probe.fills, fills, sizeof(fills)));

    memset(&probe, 0, sizeof(probe));
    metrics.origin = -12;
    clip.bottom = 9;
    CHECK(mm_byte_text_draw(&view, &h.pieces, &view_bounds, &clip, 10, text, &metrics, &paint, 0) == 1);
    CHECK(!strcmp(probe.trace, "fmmdbb") && probe.runs == 1 && probe.text[0] == 'B');
    CHECK(probe.points[0].x == 6 && probe.points[0].y == 0);
    CHECK(probe.fills[0].left == 12 && probe.fills[0].right == 40);
    CHECK(probe.fills[1].top == 10 && probe.fills[1].bottom == 9);

    memset(&probe, 0, sizeof(probe));
    clip.top = 23;
    clip.bottom = 33;
    CHECK(mm_byte_text_draw(&view, &h.pieces, &view_bounds, &clip, 10, text, &metrics, &paint, 0) == 1);
    CHECK(!strcmp(probe.trace, "fb") && probe.fills[0].top == 20 && probe.fills[0].bottom == 33);

    memset(&probe, 0, sizeof(probe));
    clip.left = view_bounds.right;
    CHECK(mm_byte_text_draw(&view, &h.pieces, &view_bounds, &clip, 10, text, &metrics, &paint, 1) == 1);
    CHECK(!probe.count);

    clip.left = 8;
    clip.top = 3;
    metrics.origin = 5;
    probe.fail_at = 3;
    CHECK(mm_byte_text_draw(&view, &h.pieces, &view_bounds, &clip, 10, text, &metrics, &paint, 1) == -3);
    CHECK(!strcmp(probe.trace, "fmd") && probe.runs == 1 && !probe.fill_count);
    CHECK(mm_byte_text_dispose(&view));
    dispose(&h);
}

static void byte_cache_windows(void)
{
    Host h = {0};
    MMByteTextView view;
    unsigned char ch = 0;
    init(&h, 1);
    open_pieces(&h);
    CHECK(mm_byte_text_init(&view, NULL, 0));
    CHECK(mm_byte_text_fetch(&view, &h.pieces, 0, &ch) && ch == 'A' && h.fetches == 1);
    CHECK(!mm_byte_text_fetch(&view, &h.pieces, h.characters, &ch) && ch == 'A' && h.fetches == 1);
    CHECK(mm_byte_text_fetch(&view, &h.pieces, 700, &ch) && h.fetch_at == 512 && h.fetch_bytes == 444);
    CHECK(view.cache_first == 444 && view.cache_end == 956 && !memcmp(view.cache, (char *)h.text + 444, 512));
    CHECK(mm_byte_text_fetch(&view, &h.pieces, 400, &ch) && h.fetch_at == 144 && h.fetch_bytes == 300);
    CHECK(view.cache_first == 144 && view.cache_end == 656 && !memcmp(view.cache, (char *)h.text + 144, 512));
    mm_byte_text_invalidate(&view, 50, 2, 1);
    CHECK(view.cache_first == 145 && view.cache_end == 657);
    mm_byte_text_invalidate(&view, 657, 1, 0);
    CHECK(view.cache_first == 0 && view.cache_end == 0);
    h.fail_fetch = h.fetches + 1;
    CHECK(mm_byte_text_fetch(&view, &h.pieces, 1000, &ch) && ch == 0xa3);
    CHECK(view.cache_first == 744 && view.cache_end == 1256);
    CHECK(mm_byte_text_dispose(&view));
    dispose(&h);
}
static void *resize_lines(void *v, void *old, MMU32 before, MMU32 after, int priority)
{
    (void)before;
    (void)priority;
    return *(int *)v ? NULL : realloc(old, after);
}
static void free_lines(void *v, void *p, MMU32 bytes)
{
    (void)v;
    (void)bytes;
    free(p);
}

typedef struct ByteFontProbe
{
    MMI32 width, height;
    int calls, status;
} ByteFontProbe;

static int byte_font_measure_space(void *context, MMI32 id, MMU32 style, MMI32 size, MMI32 *width, MMI32 *height)
{
    ByteFontProbe *probe = context;
    CHECK(id == 5 && style == 0x80000001UL && size == 13);
    ++probe->calls;
    *width = probe->width;
    *height = probe->height;
    return probe->status;
}

static void byte_font_initialization(void)
{
    MMByteTextFont font = {1, 0, 2, 3, 4};
    ByteFontProbe probe = {6, 15, 0, -2};
    CHECK(mm_byte_text_font_init(&font, 5, 0x80000001UL, 13, byte_font_measure_space, &probe) == -2);
    CHECK(probe.calls == 1 && font.id == 1 && !font.style && font.size == 2 && font.line_height == 3 && font.tab_width == 4);

    probe.status = 1;
    CHECK(mm_byte_text_font_init(&font, 5, 0x80000001UL, 13, byte_font_measure_space, &probe) == 1);
    CHECK(probe.calls == 2 && font.id == 5 && font.style == 0x80000001UL && font.size == 13);
    CHECK(font.line_height == 15 && font.tab_width == 24 && mm_byte_text_horizontal_max(&font) == 2400);

    probe.width = 0;
    probe.height = 16;
    CHECK(mm_byte_text_font_init(&font, 5, 0x80000001UL, 13, byte_font_measure_space, &probe) == 1);
    CHECK(probe.calls == 3 && font.line_height == 16 && !font.tab_width && !mm_byte_text_horizontal_max(&font));
}

typedef struct ByteViewProbe
{
    MMByteTextView *view;
    MMI32 warned_lines, parent_lines;
    int register_status, registered, allocation_limit, allocations;
    unsigned count;
    char trace[8];
} ByteViewProbe;

static void byte_view_record(ByteViewProbe *probe, char operation)
{
    CHECK(probe->count < sizeof(probe->trace) - 1);
    probe->trace[probe->count++] = operation;
    probe->trace[probe->count] = 0;
}

static int byte_view_register(void *context)
{
    ByteViewProbe *probe = context;
    byte_view_record(probe, 'r');
    CHECK(!probe->view->lines.count);
    probe->registered = probe->register_status > 0;
    return probe->register_status;
}

static int byte_view_warning(void *context)
{
    ByteViewProbe *probe = context;
    byte_view_record(probe, 'w');
    probe->warned_lines = probe->view->lines.count;
    return 1;
}

static int byte_view_parent_resize(void *context)
{
    ByteViewProbe *probe = context;
    byte_view_record(probe, 'p');
    probe->parent_lines = probe->view->lines.count;
    return 1;
}

static void *byte_view_allocate(void *context, void *old, MMU32 before, MMU32 after, int priority)
{
    ByteViewProbe *probe = context;
    (void)before;
    (void)priority;
    CHECK(probe->registered);
    ++probe->allocations;
    if (probe->allocation_limit >= 0 && probe->allocations > probe->allocation_limit)
        return NULL;
    return realloc(old, after);
}

static void byte_view_lifecycle(void)
{
    static const MMByteTextViewServices services = {byte_view_register, byte_view_warning, byte_view_parent_resize};
    Host h = {0};
    MMByteTextView view = {0};
    MMByteTextViewport viewport = {0};
    ByteViewProbe probe = {0};
    MMStorageAllocator allocator;
    init(&h, 1);
    h.characters = 128;
    memset(h.text, 13, h.characters);
    open_pieces(&h);
    probe.view = &view;
    allocator.context = &probe;
    allocator.resize = byte_view_allocate;
    allocator.release = free_lines;

    probe.register_status = -2;
    CHECK(mm_byte_text_view_init(&view, &h.pieces, &viewport, &allocator, 1, &services, &probe) == -2);
    CHECK(!strcmp(probe.trace, "r") && !probe.allocations && !view.lines.count);

    probe.count = 0;
    probe.register_status = 1;
    CHECK(mm_byte_text_view_init(&view, &h.pieces, &viewport, &allocator, 1, &services, &probe) == 0);
    CHECK(!strcmp(probe.trace, "r") && probe.allocations && !view.lines.count);
    CHECK(mm_byte_text_dispose(&view));

    probe.count = 0;
    CHECK(mm_byte_text_view_resize(&view, &h.pieces, &viewport, 701, 7, &services, &probe) == 1);
    CHECK(!strcmp(probe.trace, "p") && !probe.parent_lines && viewport.visible == 101 && viewport.whole == 100);

    probe.count = probe.allocations = 0;
    probe.allocation_limit = 1;
    CHECK(mm_byte_text_view_init(&view, &h.pieces, &viewport, &allocator, 1, &services, &probe) == 1);
    CHECK(!strcmp(probe.trace, "rw") && probe.warned_lines > 1 && probe.warned_lines < viewport.visible);
    CHECK(mm_byte_text_line_at(&view, probe.warned_lines - 1, -1) == probe.warned_lines - 1);

    probe.count = 0;
    CHECK(mm_byte_text_view_resize(&view, &h.pieces, &viewport, 715, 7, &services, &probe) == 1);
    CHECK(!strcmp(probe.trace, "wp") && probe.warned_lines == probe.parent_lines);
    CHECK(viewport.visible == 103 && viewport.whole == 102 && probe.parent_lines < viewport.visible);

    probe.count = 0;
    probe.allocation_limit = -1;
    CHECK(mm_byte_text_view_resize(&view, &h.pieces, &viewport, 715, 7, &services, &probe) == 1);
    CHECK(!strcmp(probe.trace, "p") && probe.parent_lines == 104 && mm_byte_text_line_at(&view, 103, -1) == 103);

    probe.count = 0;
    CHECK(mm_byte_text_view_resize(&view, &h.pieces, &viewport, 14, 7, &services, &probe) == 1);
    CHECK(!strcmp(probe.trace, "p") && viewport.visible == 2 && viewport.whole == 2 && probe.parent_lines == 3);

    probe.count = 0;
    CHECK(mm_byte_text_view_resize(&view, &h.pieces, &viewport, 0, 7, &services, &probe) == 1);
    CHECK(!strcmp(probe.trace, "p") && viewport.visible == 1 && viewport.whole == 1 && probe.parent_lines == 2);
    CHECK(mm_byte_text_dispose(&view));
    dispose(&h);
}
typedef struct ByteScrollProbe
{
    MMByteTextScrollLayout layout;
    MMDocumentScroll current, warned, bars;
    MMI32 dx, dy;
    unsigned calls, fail_at;
    char trace[8];
} ByteScrollProbe;

static int byte_scroll_trace(ByteScrollProbe *probe, char effect)
{
    CHECK(probe->calls < sizeof(probe->trace) - 1);
    probe->trace[probe->calls++] = effect;
    probe->trace[probe->calls] = 0;
    return probe->calls == probe->fail_at ? -2 : 1;
}

static int byte_scroll_maximum(void *context, int axis, MMI32 *limit)
{
    CHECK(axis == MM_DOC_SCROLL_HORIZONTAL);
    *limit = 100;
    return byte_scroll_trace(context, 'm');
}

static int byte_scroll_layout(void *context, MMByteTextScrollLayout *layout)
{
    ByteScrollProbe *probe = context;
    *layout = probe->layout;
    return byte_scroll_trace(probe, 'l');
}

static int byte_scroll_diagnostic(void *context, MMByteTextScrollDiagnostic kind)
{
    ByteScrollProbe *probe = context;
    if (kind == MM_BYTE_SCROLL_PARTIAL_REFORMAT)
        probe->warned = probe->current;
    return byte_scroll_trace(probe, "hvw"[kind]);
}

static int byte_scroll_bars(void *context)
{
    ByteScrollProbe *probe = context;
    probe->bars = probe->current;
    return byte_scroll_trace(probe, 's');
}

static int byte_scroll_redraw(void *context, MMI32 dx, MMI32 dy)
{
    ByteScrollProbe *probe = context;
    probe->dx = dx;
    probe->dy = dy;
    return byte_scroll_trace(probe, 'd');
}

static void byte_index_failure(void)
{
    static const MMByteTextScrollServices services = {
        byte_scroll_maximum, byte_scroll_layout, byte_scroll_diagnostic, {byte_scroll_bars, byte_scroll_redraw}
    };
    Host h = {0};
    ByteScrollProbe probe = {0};
    MMByteTextView view;
    MMStorageAllocator allocator;
    int fail = 0;
    MMI32 i, partial;
    init(&h, 1);
    h.characters = 128;
    memset(h.text, 13, h.characters);
    open_pieces(&h);
    allocator.context = &fail;
    allocator.resize = resize_lines;
    allocator.release = free_lines;
    CHECK(mm_byte_text_init(&view, &allocator, 1));
    CHECK(mm_byte_text_reformat(&view, &h.pieces, 0, 3));
    probe.layout.pieces = &h.pieces;
    probe.layout.visible = probe.layout.whole = 100;
    probe.layout.line_height = 7;
    probe.current.horizontal = 6;
    fail = 1;
    CHECK(mm_byte_text_view_scroll(&view, &probe.current, 64, MM_DOC_SCROLL_TO_VALUE, MM_DOC_SCROLL_LINE_DOWN,
                                  20, 0, &services, &probe) == 1);
    CHECK(!strcmp(probe.trace, "mlwsd") && probe.warned.horizontal == 20 && probe.warned.vertical == 1);
    CHECK(probe.bars.horizontal == 20 && probe.bars.vertical == 1 && probe.dx == 14 && probe.dy == 7);
    partial = view.lines.count;
    CHECK(partial > 1 && partial < 100);
    for (i = 0; i < partial; ++i)
        CHECK(mm_byte_text_line_at(&view, i, -1) == i + 1);
    fail = 0;
    probe.calls = 0;
    CHECK(mm_byte_text_view_scroll(&view, &probe.current, 64, MM_DOC_SCROLL_NONE, MM_DOC_SCROLL_LINE_DOWN,
                                  0, 0, &services, &probe) == 1);
    CHECK(!strcmp(probe.trace, "lsd") && probe.bars.vertical == 2 && probe.dx == 0 && probe.dy == 7);
    CHECK(view.lines.count == 101);
    CHECK(mm_byte_text_line_at(&view, 100, -1) == 102);

    probe.calls = 0;
    CHECK(mm_byte_text_view_scroll(&view, &probe.current, 64, 87, 88, 0, 0, &services, &probe) == 1);
    CHECK(!strcmp(probe.trace, "hlvs") && probe.bars.horizontal == 20 && probe.bars.vertical == 2);

    probe.calls = 0;
    CHECK(mm_byte_text_view_scroll(&view, &probe.current, 64, MM_DOC_SCROLL_NONE, MM_DOC_SCROLL_NONE,
                                  0, 0, &services, &probe) == 1);
    CHECK(!strcmp(probe.trace, "s"));

    probe.calls = 0;
    probe.fail_at = 2;
    CHECK(mm_byte_text_view_scroll(&view, &probe.current, 64, MM_DOC_SCROLL_TO_VALUE, MM_DOC_SCROLL_LINE_DOWN,
                                  40, 0, &services, &probe) == -2);
    CHECK(!strcmp(probe.trace, "ml") && probe.current.horizontal == 40 && probe.current.vertical == 2);
    CHECK(mm_byte_text_dispose(&view));
    dispose(&h);
}

static int refuse_selection_update(void *context)
{
    (void)context;
    return -2;
}

typedef struct ByteRefreshProbe
{
    MMByteTextView *view;
    MMTextCaretColumn *column;
    MMPixelRect dirty;
    MMI32 warned_rows;
    int invalidate_mode;
    unsigned calls;
    char stop, trace[5];
} ByteRefreshProbe;

static int byte_refresh_record(ByteRefreshProbe *probe, char effect)
{
    CHECK(probe->calls + 1 < sizeof(probe->trace));
    CHECK(probe->column->valid);
    probe->trace[probe->calls++] = effect;
    probe->trace[probe->calls] = 0;
    return probe->stop == effect ? -2 : 1;
}

static int byte_refresh_warn(void *context)
{
    ByteRefreshProbe *probe = context;
    probe->warned_rows = probe->view->lines.count;
    return byte_refresh_record(probe, 'w');
}

static int byte_refresh_layout(void *context, MMByteTextEditLayout *layout)
{
    static const MMByteTextEditLayout active = {{0, 0, 80, 710}, 100, 7, 1};
    *layout = active;
    return byte_refresh_record(context, 'l');
}

static int byte_refresh_scroll(void *context, const MMPixelRect *rect, MMI32 delta, int mode)
{
    CHECK(rect->top == 14 && delta == -7 && mode == MM_GRAPHICS_DAMAGE_DRAW);
    return byte_refresh_record(context, 's');
}

static int byte_refresh_invalidate(void *context, const MMPixelRect *rect, int mode)
{
    ByteRefreshProbe *probe = context;
    probe->dirty = *rect;
    probe->invalidate_mode = mode;
    return byte_refresh_record(probe, 'i');
}

static void byte_refresh_failure(void)
{
    static const MMTextSelectionServices selection_services = {refuse_selection_update, NULL, NULL, NULL, NULL};
    static const MMTextRedrawServices redraw_services = {byte_refresh_scroll, byte_refresh_invalidate};
    static const MMByteTextViewEditServices services = {
        &selection_services, byte_refresh_warn, byte_refresh_layout, &redraw_services};
    Host h = {0};
    MMByteTextView view;
    MMTextSelection selection = {4, 8, 15, 1};
    MMTextCaretColumn column = {17, 1};
    ByteRefreshProbe probe = {0};
    MMTextRedraw redraw = {0};
    int fail = 0;
    MMStorageAllocator allocator;
    MMI32 cache_first, cache_end, partial;
    init(&h, 1);
    h.characters = 128;
    memset(h.text, 13, h.characters);
    open_pieces(&h);
    allocator.context = &fail;
    allocator.resize = resize_lines;
    allocator.release = free_lines;
    probe.view = &view;
    probe.column = &column;
    CHECK(mm_byte_text_init(&view, &allocator, 1));
    CHECK(mm_byte_text_reformat(&view, &h.pieces, 0, 3));
    cache_first = view.cache_first;
    cache_end = view.cache_end;
    CHECK(mm_piece_table_replace(&h.pieces, 1, 0, "x", 1) == MM_DATA_OK);
    CHECK(mm_byte_text_view_after_edit(&view, &h.pieces, 100, 1, 1, 0, &selection, &column, &services, &probe) == -2);
    CHECK(selection.anchor == 4 && selection.focus == 8 && selection.timestamp == 15);
    CHECK(!probe.calls && column.valid && view.lines.count == 4);
    CHECK(view.cache_first == cache_first && view.cache_end == cache_end);

    selection.visible = 0;
    fail = 1;
    CHECK(mm_byte_text_view_after_edit(&view, &h.pieces, 100, 1, 1, 0, &selection, &column, &services, &probe) == 1);
    CHECK(selection.anchor == 5 && selection.focus == 9 && selection.timestamp == 0);
    CHECK(!strcmp(probe.trace, "wli") && !column.valid && column.x == 17);
    CHECK(probe.invalidate_mode == MM_GRAPHICS_DAMAGE_DRAW && probe.dirty.top == 7 && probe.dirty.bottom == 14);
    partial = view.lines.count;
    CHECK(probe.warned_rows == partial);
    CHECK(partial > 4 && partial < 101 && mm_byte_text_line_at(&view, partial - 1, -1) == partial);

    CHECK(mm_piece_table_replace(&h.pieces, 1, 1, "y", 1) == MM_DATA_OK);
    column.valid = 1;
    probe.calls = 0;
    probe.stop = 'w';
    CHECK(mm_byte_text_view_after_edit(&view, &h.pieces, 100, 1, 1, 1, &selection, &column, &services, &probe) == -2);
    CHECK(!strcmp(probe.trace, "w") && column.valid && probe.warned_rows == (MMI32)view.lines.count);
    CHECK((MMI32)view.lines.count == partial && mm_byte_text_line_at(&view, partial - 1, -1) == partial);

    fail = 0;
    CHECK(mm_byte_text_reformat(&view, &h.pieces, partial - 1, 100) && view.lines.count == 101);
    CHECK(mm_byte_text_line_at(&view, 100, -1) == 101);
    CHECK(mm_byte_text_dispose(&view));
    dispose(&h);

    redraw.scroll.top = 14;
    redraw.scroll_y = -7;
    redraw.scroll_mode = MM_GRAPHICS_DAMAGE_DRAW;
    redraw.invalidate_needed = redraw.reset_column = 1;
    redraw.invalidate_mode = MM_GRAPHICS_DAMAGE_DEFAULT;
    probe.calls = 0;
    probe.stop = 's';
    CHECK(mm_text_redraw_apply(&redraw, &column, &redraw_services, &probe) == -2);
    CHECK(!strcmp(probe.trace, "s") && column.valid);
    probe.calls = 0;
    probe.stop = 'i';
    CHECK(mm_text_redraw_apply(&redraw, &column, &redraw_services, &probe) == -2);
    CHECK(!strcmp(probe.trace, "si") && column.valid);
    probe.calls = 0;
    probe.stop = 0;
    CHECK(mm_text_redraw_apply(&redraw, &column, &redraw_services, &probe) == 1);
    CHECK(!strcmp(probe.trace, "si") && !column.valid && probe.invalidate_mode == MM_GRAPHICS_DAMAGE_DEFAULT);
}
int main(void)
{
    fills();
    failed_reads();
    invalidations();
    navigation();
    searches();
    byte_line_index();
    byte_edit_redraw();
    byte_vertical_scroll();
    byte_selection_scroll();
    byte_hits();
    byte_keyboard_navigation();
    byte_draw();
    byte_cache_windows();
    byte_index_failure();
    byte_font_initialization();
    byte_view_lifecycle();
    byte_refresh_failure();
    puts("Text access checks passed");
    return 0;
}
