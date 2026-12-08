#include "mm/document_lifecycle.h"
#include "mm/document_panes.h"
#include "mm/document_scroll.h"
#include "mm/rich_text_view.h"
#include "mm/byte_text.h"
#include "mm/text_selection.h"
#include "mm/graphics_coordinates.h"
#include "mm/graphics_damage.h"
#include "mm/graphics_draw.h"
#include "mm/graphics_tree.h"
#include "mm/graphics_window.h"
#include "mm/native_control.h"
#include "mm/scrollbar.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void check(int ok, int line)
{
    if (!ok)
    {
        fprintf(stderr, "document lifecycle failed at %d\n", line);
        exit(1);
    }
}
#define CHECK(x) check(!!(x), __LINE__)
typedef struct Owner Owner;
typedef struct View
{
    Owner *owner;
    void *window;
} View;
struct Owner
{
    MMDocumentNode node;
    int id, refs, dead, present, count, dirty, answer, saved, named, choose;
    View *views[4];
};
typedef struct Host
{
    MMDocumentRegistry registry;
    MMDocumentLifecycleServices s;
    Owner nodes[8];
    View views[4];
    int window, used, ordinal, seen, result, partial, target_name, selected, adopt, force;
    int diagnostics[7], errors;
    char log[8192], fail;
    MMDocumentNode *clipboard;
} Host;
static Owner *owner(MMDocumentNode *n)
{
    Owner *o = (Owner *)n->owner;
    CHECK(o && !o->dead);
    return o;
}
static int effect(Host *h, char tag, MMDocumentNode *n)
{
    CHECK(h->used < 8189);
    h->log[h->used++] = tag;
    h->log[h->used++] = n ? (char)('0' + owner(n)->id) : '.';
    h->log[h->used] = 0;
    return h->fail == tag && ++h->seen == h->ordinal ? h->result : 1;
}
static MMI32 drop(void *v, MMDocumentNode *n)
{
    Host *h = (Host *)v;
    effect(h, '-', n);
    return --owner(n)->refs;
}
static int retain(void *v, MMDocumentNode *n)
{
    Host *h = (Host *)v;
    int r = effect(h, '+', n);
    if (r > 0 || h->partial)
        ++owner(n)->refs;
    return r;
}
static int release(void *v, MMDocumentNode *n)
{
    Host *h = (Host *)v;
    int r = effect(h, 'R', n);
    return r > 0 ? mm_document_release(n, &h->s) : r;
}
static int destroy(void *v, MMDocumentNode *n)
{
    Host *h = (Host *)v;
    Owner *o = owner(n);
    int r = effect(h, 'X', n);
    CHECK(n->freeing && !n->child && !o->count);
    if (r > 0)
    {
        r = mm_document_finish(&h->registry, n, &h->s);
        if (r > 0)
            o->dead = 1;
    }
    return r;
}
static int undo(void *v, MMDocumentNode *n)
{
    return effect((Host *)v, 'U', n);
}
static int present(void *v, MMDocumentNode *n)
{
    (void)v;
    return owner(n)->present;
}
static MMI32 count(void *v, MMDocumentNode *n)
{
    (void)v;
    return owner(n)->count;
}
static void *view(void *v, MMDocumentNode *n, MMI32 index)
{
    Owner *o = owner(n);
    (void)v;
    CHECK(index >= 0 && index < o->count);
    return o->views[index];
}
static void *window(void *v, void *p)
{
    (void)v;
    return ((View *)p)->window;
}
static int release_view(void *v, void *p)
{
    Host *h = (Host *)v;
    Owner *o = p == &h->window ? h->views[0].owner : ((View *)p)->owner;
    int i, removed = 0, r = effect(h, p == &h->window ? 'W' : 'V', &o->node);
    if (r <= 0)
        return r;
    for (i = 0; i < o->count;)
    {
        if ((p == &h->window && o->views[i]->window == p) || o->views[i] == p)
        {
            --o->count;
            memmove(o->views + i, o->views + i + 1, (size_t)(o->count - i) * sizeof(o->views[0]));
            ++removed;
        }
        else
            ++i;
    }
    CHECK(removed);
    while (removed--)
    {
        r = mm_document_release(&o->node, &h->s);
        if (r <= 0)
            return r;
    }
    return 1;
}
static int close_views(void *v, MMDocumentNode *n)
{
    Host *h = (Host *)v;
    int r = effect(h, 'L', n);
    return r > 0 ? mm_document_close_views(n, &h->s) : r;
}
static int dispose_views(void *v, MMDocumentNode *n)
{
    Host *h = (Host *)v;
    int r = effect(h, 'F', n);
    if (r > 0)
        owner(n)->present = 0;
    return r;
}
static int clipboard(void *v, MMDocumentNode *n)
{
    Host *h = (Host *)v;
    int r = effect(h, 'C', n);
    return r > 0 ? h->clipboard == n : r;
}
static int clear_clipboard(void *v)
{
    Host *h = (Host *)v;
    MMDocumentNode *n = h->clipboard;
    int r = effect(h, 'B', n);
    if (r <= 0)
        return r;
    h->clipboard = 0;
    return mm_document_release(n, &h->s);
}
static int dirty(void *v, MMDocumentNode *n)
{
    Host *h = (Host *)v;
    int r = effect(h, 'D', n);
    if (r < 0 || !owner(n)->dirty)
        return r < 0 ? r : 0;
    r = mm_document_internal(n, &h->s);
    return r < 0 ? r : !r;
}
static int query_save(void *v, MMDocumentNode *n, int force)
{
    Host *h = (Host *)v;
    int r = effect(h, 'Q', n);
    h->force = force;
    return r > 0 ? owner(n)->answer : r;
}
static int save(void *v, MMDocumentNode *n)
{
    Host *h = (Host *)v;
    int r = effect(h, 'S', n);
    return r > 0 ? owner(n)->saved : r;
}
static int query_close(void *v, MMDocumentNode *n, MMU32 flags)
{
    Host *h = (Host *)v;
    int r = effect(h, 'q', n);
    return r > 0 ? mm_document_query_close(n, flags, &h->s) : r;
}
static int match(void *v, MMDocumentNode *n)
{
    Host *h = (Host *)v;
    int r = effect(h, 'M', n);
    return r > 0 ? owner(n)->named && owner(n)->id == h->target_name : r;
}
static int current_name(void *v, MMDocumentNode *n)
{
    Host *h = (Host *)v;
    int r = effect(h, 'N', n);
    if (r > 0 && owner(n)->named)
        h->selected = owner(n)->id;
    return r > 0 ? owner(n)->named : r;
}
static int choose_name(void *v, MMDocumentNode *n)
{
    Host *h = (Host *)v;
    int r = effect(h, 'H', n);
    if (r > 0 && owner(n)->choose)
        h->selected = owner(n)->id;
    return r > 0 ? owner(n)->choose : r;
}
static int write_name(void *v, MMDocumentNode *n, int adopt)
{
    Host *h = (Host *)v;
    int r = effect(h, 'T', n);
    CHECK(h->selected == owner(n)->id);
    h->adopt = adopt;
    return r > 0 ? owner(n)->saved : r;
}
static int update_name(void *v, MMDocumentNode *n)
{
    return effect((Host *)v, 'A', n);
}
static void error(void *v)
{
    ++((Host *)v)->errors;
    effect((Host *)v, 'E', 0);
}
static void diagnostic(void *v, int kind)
{
    Host *h = (Host *)v;
    CHECK(kind >= 0 && kind < 7);
    ++h->diagnostics[kind];
    effect(h, '!', 0);
}
static void init(Host *h, int count_nodes)
{
    int i;
    memset(h, 0, sizeof(*h));
    h->ordinal = 1;
    h->selected = -1;
    for (i = 0; i < count_nodes; ++i)
    {
        Owner *o = &h->nodes[i];
        o->id = i;
        o->refs = o->dirty = o->answer = o->saved = o->choose = 1;
        mm_document_register(&h->registry, &o->node, o, i ? &h->nodes[0].node : 0, 0);
    }
    h->s.context = h;
    h->s.drop_reference = drop;
    h->s.retain = retain;
    h->s.release = release;
    h->s.destroy = destroy;
    h->s.dispose_undo = undo;
    h->s.views_present = present;
    h->s.view_count = count;
    h->s.view = view;
    h->s.window = window;
    h->s.release_view = release_view;
    h->s.close_views = close_views;
    h->s.dispose_views = dispose_views;
    h->s.clipboard = clipboard;
    h->s.clear_clipboard = clear_clipboard;
    h->s.dirty = dirty;
    h->s.query_save = query_save;
    h->s.save = save;
    h->s.query_close = query_close;
    h->s.match_name = match;
    h->s.current_name = current_name;
    h->s.choose_name = choose_name;
    h->s.write_name = write_name;
    h->s.update_name = update_name;
    h->s.save_error = error;
    h->s.diagnostic = diagnostic;
}
static void reset(Host *h, char fail, int result)
{
    h->used = h->seen = 0;
    h->log[0] = 0;
    h->fail = fail;
    h->result = result;
    h->ordinal = 1;
}
static void set_views_for(Host *h, int id)
{
    Owner *o = &h->nodes[id];
    int i;
    o->present = 1;
    o->count = 3;
    o->refs += 3;
    for (i = 0; i < 3; ++i)
    {
        h->views[i].owner = o;
        h->views[i].window = i < 2 ? &h->window : 0;
        o->views[i] = &h->views[i];
    }
}
static void set_views(Host *h)
{
    set_views_for(h, 0);
}
static void ownership(void)
{
    Host h;
    int result;
    init(&h, 3);
    h.nodes[2].refs = 2;
    CHECK(mm_document_release(&h.nodes[0].node, &h.s) == 1);
    CHECK(h.nodes[0].dead && h.nodes[1].dead && h.nodes[2].dead && !h.registry.first);
    CHECK(h.diagnostics[MM_DOC_CHILD_RETAINED] == 3);
    CHECK(strstr(h.log, "U0L2") && strstr(h.log, "X2C2F2L1") && strstr(h.log, "X1C1F1X0C0F0"));
    init(&h, 2);
    set_views_for(&h, 1);
    --h.nodes[1].refs;
    CHECK(mm_document_release(&h.nodes[0].node, &h.s) == 1 && h.nodes[0].dead && h.nodes[1].dead);
    CHECK(!h.diagnostics[MM_DOC_CHILD_RETAINED] && strstr(h.log, "L1+1W1"));
    init(&h, 1);
    h.nodes[0].refs = 2;
    CHECK(mm_document_release(&h.nodes[0].node, &h.s) == 1 && h.nodes[0].refs == 1 && !h.nodes[0].node.freeing);
    CHECK(!strcmp(h.log, "-0"));
    init(&h, 1);
    h.clipboard = &h.nodes[0].node;
    CHECK(mm_document_release(h.clipboard, &h.s) == 1 && h.nodes[0].dead && !h.clipboard);
    CHECK(h.nodes[0].refs == 1 && strstr(h.log, "C0!.+0+0B0-0F0"));
    CHECK(h.diagnostics[MM_DOC_CLIPBOARD_RELEASE] == 1);
    init(&h, 1);
    set_views(&h);
    --h.nodes[0].refs;
    CHECK(mm_document_close_views(&h.nodes[0].node, &h.s) == 1 && h.nodes[0].dead);
    CHECK(strstr(h.log, "+0W0-0-0V0-0R0-0U0X0C0F0"));
    init(&h, 1);
    CHECK(mm_document_close_views(&h.nodes[0].node, &h.s) == 1 && !h.used);
    h.nodes[0].present = 1;
    CHECK(mm_document_close_views(&h.nodes[0].node, &h.s) == 1 && !strcmp(h.log, "+0R0-0"));
    for (result = -1; result >= -2; --result)
    {
        init(&h, 2);
        reset(&h, 'U', result);
        CHECK(mm_document_release(&h.nodes[0].node, &h.s) == result);
        CHECK(!h.nodes[0].refs && h.nodes[0].node.freeing && !h.nodes[0].dead && !h.nodes[1].dead);
        init(&h, 2);
        reset(&h, 'L', result);
        CHECK(mm_document_release(&h.nodes[0].node, &h.s) == result && h.nodes[1].refs == 1);
        init(&h, 2);
        reset(&h, 'R', result);
        CHECK(mm_document_release(&h.nodes[0].node, &h.s) == result && h.nodes[1].refs == 1);
        init(&h, 1);
        set_views(&h);
        reset(&h, 'W', result);
        CHECK(mm_document_close_views(&h.nodes[0].node, &h.s) == result && h.nodes[0].refs == 4);
        CHECK(h.nodes[0].count == 3 && strstr(h.log, "W0R0-0"));
        reset(&h, 0, 0);
        CHECK(mm_document_close_views(&h.nodes[0].node, &h.s) == 1 &&
              h.nodes[0].refs == 1 && !h.nodes[0].count);
        init(&h, 1);
        h.clipboard = &h.nodes[0].node;
        reset(&h, 'B', result);
        CHECK(mm_document_release(h.clipboard, &h.s) == result && h.nodes[0].refs == 2);
        CHECK(!h.nodes[0].dead && h.registry.first == h.clipboard);
    }
}
static void queries(void)
{
    Host h;
    MMDocumentNode *found;
    int result, kind;
    init(&h, 3);
    CHECK(mm_document_query_close(&h.nodes[0].node, 0, &h.s) == 1);
    CHECK(!strcmp(h.log, "D2C2Q2S2D1C1Q1S1D0C0Q0S0"));
    h.nodes[2].answer = 2;
    reset(&h, 0, 0);
    CHECK(!mm_document_query_close(&h.nodes[0].node, MM_DOC_FORCE, &h.s) && h.force == 1);
    CHECK(!strchr(h.log, 'S'));
    CHECK(mm_document_query_close(&h.nodes[0].node, MM_DOC_FORCE | MM_DOC_ASSUME_YES, &h.s) == 1);
    h.nodes[2].answer = 0;
    h.nodes[1].saved = 0;
    CHECK(!mm_document_query_close(&h.nodes[0].node, 0, &h.s));
    CHECK(mm_document_query_close(&h.nodes[0].node, MM_DOC_FORCE, &h.s) == 1);
    h.nodes[1].node.internal = 1;
    reset(&h, 0, 0);
    CHECK(mm_document_query_close(&h.nodes[0].node, 0, &h.s) == 1 && !strstr(h.log, "C1"));
    h.clipboard = &h.nodes[0].node;
    CHECK(mm_document_internal(h.clipboard, &h.s) == 1);
    init(&h, 1);
    set_views(&h);
    CHECK(mm_document_query_window(&h.nodes[0].node, &h.window, &h.s) == 1 && strstr(h.log, "q0"));
    reset(&h, 0, 0);
    CHECK(mm_document_query_window(&h.nodes[0].node, &h, &h.s) == 1 && !h.used);
    h.nodes[0].count = 0;
    CHECK(mm_document_query_window(&h.nodes[0].node, &h.window, &h.s) == 1 && h.diagnostics[MM_DOC_NO_VIEWS] == 1);
    for (kind = MM_DOC_SAVE; kind <= MM_DOC_SAVE_COPY; ++kind)
    {
        init(&h, 1);
        CHECK(mm_document_save(&h.nodes[0].node, kind, &h.s) == 1 && h.adopt == (kind != MM_DOC_SAVE_COPY));
        CHECK((strchr(h.log, 'A') != 0) == (kind != MM_DOC_SAVE_COPY));
    }
    init(&h, 1);
    h.nodes[0].named = 1;
    CHECK(mm_document_save(&h.nodes[0].node, MM_DOC_SAVE, &h.s) == 1 && !strcmp(h.log, "N0T0A0"));
    for (result = 0; result >= -2; --result)
    {
        init(&h, 1);
        reset(&h, 'T', result);
        CHECK(mm_document_save(&h.nodes[0].node, MM_DOC_SAVE, &h.s) == result && h.errors == !result);
        CHECK(!strchr(h.log, 'A'));
        init(&h, 1);
        reset(&h, 'H', result);
        CHECK(mm_document_save(&h.nodes[0].node, MM_DOC_SAVE_AS, &h.s) == result && !h.errors && !strchr(h.log, 'T'));
        init(&h, 1);
        reset(&h, 'q', result);
        CHECK(mm_document_query_all(&h.registry, 0, &h.s) == result);
        init(&h, 1);
        reset(&h, 'M', result);
        found = &h.nodes[0].node;
        CHECK(mm_document_find(&h.registry, &found, &h.s) == result && !found);
    }
    init(&h, 1);
    CHECK(!mm_document_save(&h.nodes[0].node, 3, &h.s) && h.diagnostics[MM_DOC_BAD_SAVE] == 1);
    h.target_name = 0;
    h.nodes[0].named = 1;
    CHECK(mm_document_find(&h.registry, &found, &h.s) == 1 && found == &h.nodes[0].node);
    init(&h, 3);
    CHECK(mm_document_unlink(&h.registry, &h.nodes[2].node));
    mm_document_register(&h.registry, &h.nodes[2].node, &h.nodes[2], 0, 0);
    CHECK(mm_document_unlink(&h.registry, &h.nodes[1].node));
    mm_document_register(&h.registry, &h.nodes[1].node, &h.nodes[1], 0, 0);
    CHECK(mm_document_query_all(&h.registry, 0, &h.s) == 1);
    CHECK(strstr(h.log, "q1") && strstr(h.log, "q2") && strstr(h.log, "q0"));
    CHECK(strstr(h.log, "q1") < strstr(h.log, "q2") && strstr(h.log, "q2") < strstr(h.log, "q0"));
    reset(&h, 0, 0);
    h.nodes[2].answer = 2;
    CHECK(!mm_document_query_all(&h.registry, 0, &h.s) && !strstr(h.log, "q0"));
    h.nodes[2].named = 1;
    h.target_name = 2;
    reset(&h, 0, 0);
    CHECK(mm_document_find(&h.registry, &found, &h.s) == 1 && found == &h.nodes[2].node);
    CHECK(!strcmp(h.log, "M1M2"));
    for (result = -1; result >= -2; --result)
    {
        const char *tags = "DQS";
        int i;
        for (i = 0; tags[i]; ++i)
        {
            init(&h, 3);
            reset(&h, tags[i], result);
            CHECK(mm_document_query_close(&h.nodes[0].node, MM_DOC_FORCE, &h.s) == result);
            CHECK(!strstr(h.log, "D1"));
        }
    }
}
typedef struct Model
{
    int children[25][24], count[25], parent[24], alive[24];
    MMDocumentNode nodes[24];
    MMDocumentRegistry registry;
    int ids[64], flags[64], used;
} Model;
static unsigned random_value(unsigned *r)
{
    *r = *r * 1664525UL + 1013904223UL;
    return *r;
}
static void expected(Model *m, int id, int root, int skip, int backwards)
{
    int i, at = m->used++;
    m->ids[at] = id;
    m->flags[at] = MM_DOC_TREE_PRE | (id == root ? MM_DOC_TREE_ROOT : 0) | (!m->count[id] ? MM_DOC_TREE_POST : 0);
    if (m->count[id] && id != skip)
    {
        for (i = 0; i < m->count[id]; ++i)
            expected(m, m->children[id][backwards ? m->count[id] - i - 1 : i], root, skip, backwards);
        at = m->used++;
        m->ids[at] = id;
        m->flags[at] = MM_DOC_TREE_POST | (id == root ? MM_DOC_TREE_ROOT : 0);
    }
}
static void compare_tree(Model *m, int root, int skip)
{
    MMDocumentTree t;
    MMDocumentNode *out = 0, *sentinel;
    MMU32 flags, input = 0;
    int i = 0;
    m->used = 0;
    expected(m, root, root, skip, 0);
    mm_document_tree_init(&t, &m->nodes[root]);
    while (mm_document_tree_next(&t, &out, &flags, input))
    {
        CHECK(i < m->used && out == &m->nodes[m->ids[i]] && flags == (MMU32)m->flags[i]);
        input = out == &m->nodes[skip < 0 ? 0 : skip] && skip >= 0 ? MM_DOC_TREE_SKIP : 0;
        ++i;
    }
    CHECK(i == m->used && flags == 0);
    sentinel = out;
    CHECK(!mm_document_tree_next(&t, &out, &flags, 0) && out == sentinel && !flags);
}

static void *walk_child(void *node, int backwards)
{
    MMDocumentNode *child = ((MMDocumentNode *)node)->child;
    if (backwards && child)
        while (child->sibling)
            child = child->sibling;
    return child;
}

static void *walk_sibling(void *node, int backwards)
{
    MMDocumentNode *sibling = ((MMDocumentNode *)node)->sibling;
    if (backwards)
    {
        MMDocumentNode *parent = ((MMDocumentNode *)node)->parent;
        CHECK(parent != 0);
        sibling = parent->child;
        if (sibling == node)
            return 0;
        while (sibling && sibling->sibling != node)
            sibling = sibling->sibling;
    }
    return sibling;
}

static void *walk_parent(void *node)
{
    return ((MMDocumentNode *)node)->parent;
}

static const MMTreeWalkLinks walk_links = {walk_child, walk_sibling, walk_parent};

static void compare_backwards(Model *m, int root, int skip)
{
    MMTreeWalk tree;
    void *out = 0, *sentinel;
    MMU32 flags, input = 0;
    int i = 0;
    m->used = 0;
    expected(m, root, root, skip, 1);
    mm_tree_walk_init(&tree, &m->nodes[root], 1);
    while (mm_tree_walk_next(&tree, &walk_links, &out, &flags, input))
    {
        CHECK(i < m->used && out == &m->nodes[m->ids[i]] && flags == (MMU32)m->flags[i]);
        input = skip >= 0 && out == &m->nodes[skip] ? MM_TREE_WALK_SKIP : 0;
        ++i;
    }
    CHECK(i == m->used && flags == 0);
    sentinel = out;
    CHECK(!mm_tree_walk_next(&tree, &walk_links, &out, &flags, 0) && out == sentinel && !flags);
}

static void live_links(void)
{
    MMDocumentRegistry registry = {0};
    MMDocumentNode root, old_child, added;
    MMTreeWalk tree;
    void *out;
    MMU32 flags;
    mm_document_register(&registry, &root, 0, 0, 0);
    mm_document_register(&registry, &old_child, 0, &root, 0);
    mm_tree_walk_init(&tree, &root, 1);
    CHECK(mm_tree_walk_next(&tree, &walk_links, &out, &flags, 0));
    CHECK(out == &root && flags == (MM_TREE_WALK_ROOT | MM_TREE_WALK_PRE));
    CHECK(mm_document_unlink(&registry, &old_child));
    mm_document_register(&registry, &added, 0, &root, 0);
    CHECK(mm_tree_walk_next(&tree, &walk_links, &out, &flags, 0));
    CHECK(out == &added && flags == (MM_TREE_WALK_PRE | MM_TREE_WALK_POST));
    CHECK(mm_tree_walk_next(&tree, &walk_links, &out, &flags, 0));
    CHECK(out == &root && flags == (MM_TREE_WALK_ROOT | MM_TREE_WALK_POST));
    CHECK(!mm_tree_walk_next(&tree, &walk_links, &out, &flags, 0) && out == &root && !flags);
}

static void graphs(void)
{
    Model m;
    MMDocumentNode *anchor, *n, *next;
    MMDocumentTree t;
    MMU32 flags;
    unsigned rng = 941, round;
    int i, j, parent, sibling, at, root, slot;
    for (round = 0; round < 80; ++round)
    {
        memset(&m, 0, sizeof(m));
        for (i = 0; i < 24; ++i)
        {
            j = i ? (int)(random_value(&rng) % (unsigned)i) : 0;
            sibling = (int)(random_value(&rng) & 1);
            anchor = i && i % 5 ? &m.nodes[j] : 0;
            parent = !anchor ? 24 : sibling ? m.parent[j] : j;
            m.parent[i] = parent;
            at = 0;
            if (anchor && sibling)
            {
                while (m.children[parent][at] != j)
                    ++at;
                ++at;
            }
            for (slot = m.count[parent]; slot > at; --slot)
                m.children[parent][slot] = m.children[parent][slot - 1];
            m.children[parent][at] = i;
            ++m.count[parent];
            m.alive[i] = 1;
            mm_document_register(&m.registry, &m.nodes[i], &m.nodes[i], anchor, sibling);
        }
        for (parent = 0; parent <= 24; ++parent)
        {
            n = parent == 24 ? m.registry.first : m.nodes[parent].child;
            for (i = 0; i < m.count[parent]; ++i)
            {
                CHECK(n == &m.nodes[m.children[parent][i]]);
                CHECK(n->parent == (parent == 24 ? 0 : &m.nodes[parent]));
                n = n->sibling;
            }
            CHECK(!n);
        }
        for (root = 0; root < 24; ++root)
        {
            int skip = (int)(random_value(&rng) % 24);
            compare_tree(&m, root, -1);
            compare_tree(&m, root, root);
            compare_tree(&m, root, skip);
            compare_backwards(&m, root, -1);
            compare_backwards(&m, root, root);
            compare_backwards(&m, root, skip);
        }
        for (i = 23; i >= 0; --i)
        {
            n = &m.nodes[i];
            next = n->sibling;
            CHECK(mm_document_unlink(&m.registry, n) == 1 && n->sibling == next);
            CHECK(!mm_document_unlink(&m.registry, n));
            parent = m.parent[i];
            for (at = 0; m.children[parent][at] != i; ++at)
                ;
            for (slot = at + 1; slot < m.count[parent]; ++slot)
                m.children[parent][slot - 1] = m.children[parent][slot];
            --m.count[parent];
            m.alive[i] = 0;
            CHECK(m.registry.first == (m.count[24] ? &m.nodes[m.children[24][0]] : 0));
            for (j = 0; j < i; ++j)
                CHECK(m.nodes[j].child == (m.count[j] ? &m.nodes[m.children[j][0]] : 0));
        }
        CHECK(!m.registry.first);
    }
    mm_document_tree_init(&t, 0);
    n = &m.nodes[0];
    CHECK(!mm_document_tree_next(&t, &n, &flags, 0) && n == &m.nodes[0] && !flags);
}
static void graphics_links(void)
{
    MMGraphicsTree tree = {0};
    MMGraphicsTreeNode screen, peer, child, second, front, grandchild, detached;
    MMGraphicsTreeNode *previous;
    int owner;

    mm_graphics_tree_link(&tree, &screen, &owner, 0, 0);
    mm_graphics_tree_link(&tree, &peer, 0, &screen, 1);
    mm_graphics_tree_link(&tree, &child, 0, &screen, 0);
    mm_graphics_tree_link(&tree, &second, 0, &child, 1);
    mm_graphics_tree_link(&tree, &front, 0, &screen, 0);
    mm_graphics_tree_link(&tree, &grandchild, 0, &front, 0);
    CHECK(tree.first_root == &screen && screen.owner == &owner && !screen.parent && !peer.parent);
    CHECK(screen.next_sibling == &peer && !peer.next_sibling);
    CHECK(screen.first_child == &front && front.next_sibling == &child && child.next_sibling == &second);
    CHECK(front.parent == &screen && child.parent == &screen && second.parent == &screen);
    CHECK(front.first_child == &grandchild && grandchild.parent == &front);
    CHECK(mm_graphics_tree_last_child(&screen) == &second && !mm_graphics_tree_last_child(&peer));
    CHECK(mm_graphics_tree_previous(&tree, &front, &previous) && !previous);
    CHECK(mm_graphics_tree_previous(&tree, &second, &previous) && previous == &child);

    CHECK(mm_graphics_tree_move(&tree, &front, &grandchild) == MM_GRAPHICS_TREE_WRONG_PARENT);
    CHECK(mm_graphics_tree_move(&tree, &front, &front) == MM_GRAPHICS_TREE_UNCHANGED);
    CHECK(mm_graphics_tree_move(&tree, &child, &front) == MM_GRAPHICS_TREE_UNCHANGED);
    CHECK(mm_graphics_tree_move(&tree, &front, &second) == MM_GRAPHICS_TREE_MOVED);
    CHECK(screen.first_child == &child && second.next_sibling == &front && !front.next_sibling);
    CHECK(front.first_child == &grandchild && grandchild.parent == &front);
    CHECK(mm_graphics_tree_move(&tree, &front, 0) == MM_GRAPHICS_TREE_MOVED);
    CHECK(screen.first_child == &front && front.next_sibling == &child && child.next_sibling == &second);

    mm_graphics_tree_link(&tree, &detached, 0, &front, 1);
    CHECK(mm_graphics_tree_unlink(&tree, &detached));
    CHECK(detached.parent == &screen && detached.next_sibling == &child);
    CHECK(mm_graphics_tree_move(&tree, &front, &detached) == MM_GRAPHICS_TREE_MISSING_NODE);
    CHECK(mm_graphics_tree_move(&tree, &detached, &front) == MM_GRAPHICS_TREE_MISSING_NODE);
    previous = &peer;
    CHECK(!mm_graphics_tree_previous(&tree, &detached, &previous) && previous == &peer);
    CHECK(!mm_graphics_tree_unlink(&tree, &detached) && front.next_sibling == &child);

    CHECK(mm_graphics_tree_move(&tree, &screen, &peer) == MM_GRAPHICS_TREE_MOVED);
    CHECK(tree.first_root == &peer && peer.next_sibling == &screen && !screen.next_sibling);
    CHECK(mm_graphics_tree_previous(&tree, &screen, &previous) && previous == &peer);
    CHECK(mm_graphics_tree_move(&tree, &screen, 0) == MM_GRAPHICS_TREE_MOVED);
    CHECK(tree.first_root == &screen && screen.next_sibling == &peer);
    CHECK(mm_graphics_tree_unlink(&tree, &screen) && tree.first_root == &peer && screen.next_sibling == &peer);
    CHECK(mm_graphics_tree_unlink(&tree, &peer) && !tree.first_root);
}

typedef struct LookupOwner
{
    MMGraphicsTreeNode node;
    char name;
    int id;
} LookupOwner;

typedef struct LookupProbe
{
    int requested, count;
    char visits[12];
} LookupProbe;

static int lookup_id(const MMGraphicsTreeNode *node, void *key)
{
    LookupProbe *probe = key;
    const LookupOwner *owner = node->owner;
    CHECK(probe->count < 11);
    probe->visits[probe->count++] = owner->name;
    probe->visits[probe->count] = '\0';
    return owner->id == probe->requested;
}

static void graphics_lookup(void)
{
    static const int ids[] = {10, 20, 30, 20, 90};
    MMGraphicsTree tree = {0};
    LookupOwner owners[5];
    LookupOwner *root = &owners[0], *back = &owners[1], *front = &owners[2], *leaf = &owners[3], *peer = &owners[4];
    LookupProbe probe = {0};
    int index;
    for (index = 0; index < 5; ++index)
    {
        LookupOwner *owner = &owners[index];
        MMGraphicsTreeNode *anchor = index == 3 ? &front->node : index ? &root->node : NULL;
        mm_graphics_tree_link(&tree, &owner->node, owner, anchor, owner == peer);
        owner->name = "rbflp"[index];
        owner->id = ids[index];
        CHECK(owner->node.grid == index + 1);
    }

    probe.requested = 10;
    CHECK(mm_graphics_tree_find(&root->node, MM_GRAPHICS_SEARCH_SUBTREE, lookup_id, &probe) == &root->node);
    CHECK(!strcmp(probe.visits, "r"));
    probe.count = 0;
    CHECK(mm_graphics_tree_find(&leaf->node, MM_GRAPHICS_SEARCH_PARENTS, lookup_id, &probe) == &root->node);
    CHECK(!strcmp(probe.visits, "fr"));

    probe.count = 0;
    probe.requested = 20;
    CHECK(mm_graphics_tree_find(&root->node, MM_GRAPHICS_SEARCH_SUBTREE, lookup_id, &probe) == &leaf->node);
    CHECK(!strcmp(probe.visits, "rfl"));
    probe.count = 0;
    CHECK(mm_graphics_tree_find(&root->node, MM_GRAPHICS_SEARCH_CHILDREN, lookup_id, &probe) == &back->node);
    CHECK(!strcmp(probe.visits, "fb"));

    probe.count = 0;
    probe.requested = 90;
    CHECK(!mm_graphics_tree_find(&root->node, MM_GRAPHICS_SEARCH_SUBTREE, lookup_id, &probe));
    CHECK(!strcmp(probe.visits, "rflfbr"));
    CHECK(!mm_graphics_tree_find(NULL, MM_GRAPHICS_SEARCH_SUBTREE, lookup_id, &probe));
    CHECK(probe.count == 6);

    CHECK(mm_graphics_tree_move(&tree, &front->node, &back->node) == MM_GRAPHICS_TREE_MOVED);
    probe.count = 0;
    probe.requested = 20;
    CHECK(mm_graphics_tree_find(&root->node, MM_GRAPHICS_SEARCH_SUBTREE, lookup_id, &probe) == &back->node);
    CHECK(!strcmp(probe.visits, "rb"));
    CHECK(mm_graphics_tree_find_grid(&root->node, 4) == &leaf->node);
    CHECK(!mm_graphics_tree_find_grid(&back->node, 4));
    CHECK(mm_graphics_tree_unlink(&tree, &leaf->node) && !mm_graphics_tree_find_grid(&root->node, 4));
    mm_graphics_tree_link(&tree, &leaf->node, leaf, &front->node, 0);
    CHECK(leaf->node.grid == 6 && mm_graphics_tree_find_grid(&root->node, 6) == &leaf->node);
}

typedef struct GraphicsLifetime GraphicsLifetime;
typedef struct GraphicsOwner
{
    MMGraphicsTreeNode node;
    MMReference refs;
    GraphicsLifetime *host;
    char id;
} GraphicsOwner;

struct GraphicsLifetime
{
    MMGraphicsTree tree;
    GraphicsOwner root, child, peer;
    char trace[80];
    int used, fail_child;
};

static void graphics_trace(GraphicsOwner *owner, char action)
{
    GraphicsLifetime *host = owner->host;
    CHECK(host->used + 2 < (int)sizeof(host->trace));
    host->trace[host->used++] = action;
    host->trace[host->used++] = owner->id;
    host->trace[host->used] = 0;
}

static int graphics_invalidate(void *context, void *owner)
{
    (void)context;
    CHECK(((GraphicsOwner *)owner)->node.freeing);
    graphics_trace(owner, 'i');
    return 1;
}

static void graphics_cleanup_issue(void *owner, int issue)
{
    (void)owner;
    (void)issue;
    CHECK(0);
}

static void graphics_release_port(void *pointer)
{
    GraphicsOwner *owner = pointer;
    MMGraphicsTreeNode *previous;
    CHECK(!mm_graphics_tree_previous(&owner->host->tree, &owner->node, &previous));
    CHECK(owner != &owner->host->child && !owner->node.first_child);
    graphics_trace(owner, 'p');
}

static void graphics_destroy_window(void *owner) { graphics_trace(owner, 'w'); }
static void graphics_dispose_variables(void *owner) { graphics_trace(owner, 'v'); }
static void graphics_release_cursor(void *owner) { graphics_trace(owner, 'c'); }

static int graphics_destroy(void *context, void *pointer)
{
    static const MMGraphicsCleanupServices cleanup = {graphics_cleanup_issue, graphics_release_port,
        graphics_destroy_window, graphics_dispose_variables, graphics_release_cursor};
    GraphicsOwner *owner = pointer;
    GraphicsLifetime *host = context;
    graphics_trace(owner, 'd');
    mm_graphics_tree_finish(&host->tree, &owner->node, &cleanup);
    return 1;
}

static int graphics_release(void *, void *);

static void graphics_forget_window(void *context, void *pointer)
{
    GraphicsOwner *owner = pointer;
    (void)context;
    graphics_trace(owner, 'f');
    owner->node.binding.handle = NULL;
}

static const MMGraphicsReleaseServices graphics_services = {graphics_invalidate, graphics_release,
    graphics_destroy, graphics_forget_window};

static int graphics_release(void *context, void *pointer)
{
    GraphicsOwner *owner = pointer;
    GraphicsLifetime *host = context;
    graphics_trace(owner, 'r');
    if (owner == &host->child && host->fail_child)
        return -7;
    return mm_graphics_tree_release(&owner->node, &owner->refs, &graphics_services, context);
}

static void graphics_owner_init(GraphicsLifetime *host, GraphicsOwner *owner, char id, void *port, int window,
                                MMGraphicsTreeNode *anchor, int sibling)
{
    mm_graphics_tree_link(&host->tree, &owner->node, owner, anchor, sibling);
    owner->host = host;
    if (port)
        owner->node.binding.port = port;
    owner->node.binding.handle = window ? owner : NULL;
    owner->id = id;
    mm_reference_init(&owner->refs);
}

static void graphics_lifetime(void)
{
    GraphicsLifetime host;
    memset(&host, 0, sizeof(host));
    graphics_owner_init(&host, &host.root, 'a', &host.root, 1, 0, 0);
    graphics_owner_init(&host, &host.child, 'b', NULL, 0, &host.root.node, 0);
    mm_reference_add(&host.root.refs);
    mm_reference_add(&host.child.refs);
    CHECK(mm_graphics_tree_release(&host.root.node, &host.root.refs, &graphics_services, &host) == 1);
    CHECK(host.root.refs.count == 1 && !host.root.node.freeing && !host.used);
    host.fail_child = 1;
    CHECK(mm_graphics_tree_release(&host.root.node, &host.root.refs, &graphics_services, &host) == -7);
    CHECK(host.root.refs.count == 0 && host.root.node.freeing && host.child.refs.count == 2);
    CHECK(host.root.node.first_child == &host.child.node && !strcmp(host.trace, "iarb"));
    host.fail_child = 0;
    CHECK(mm_graphics_tree_release(&host.root.node, &host.root.refs, &graphics_services, &host) == 1);
    CHECK(host.root.refs.count == 0 && !host.tree.first_root);
    CHECK(!strcmp(host.trace, "iarb" "iarbrb" "dbvbcb" "dapawavaca"));

    memset(&host, 0, sizeof(host));
    graphics_owner_init(&host, &host.root, 'a', &host.root, 1, 0, 0);
    graphics_owner_init(&host, &host.child, 'b', NULL, 0, &host.root.node, 0);
    graphics_owner_init(&host, &host.peer, 'c', &host.peer, 1, &host.root.node, 1);
    mm_reference_add(&host.root.refs);
    CHECK(mm_graphics_tree_shutdown(&host.tree, &graphics_services, &host) == 1 && !host.tree.first_root);
    CHECK(!strcmp(host.trace, "fara" "faraia" "rbdbvbcb" "dapavaca" "fcrcicdcpcvccc"));
}

typedef struct WindowProbe WindowProbe;
typedef struct WindowToken
{
    WindowProbe *probe;
    MMGraphicsTreeNode *bound;
} WindowToken;

struct WindowProbe
{
    MMGraphicsTree tree;
    MMGraphicsTreeNode screen, child;
    WindowToken windows[3], ports[3];
    int used, created, port_status, refresh_status;
    char trace[24];
};

static void window_event(WindowProbe *probe, char event)
{
    CHECK(probe->used < 23);
    probe->trace[probe->used++] = event;
    probe->trace[probe->used] = '\0';
}

static int window_new_port(void *context, void *window, void **port)
{
    WindowProbe *probe = context;
    CHECK(!((WindowToken *)window)->bound);
    window_event(probe, 'P');
    if (probe->port_status > 0)
    {
        CHECK(probe->created < 3);
        probe->ports[probe->created].probe = probe;
        *port = &probe->ports[probe->created++];
    }
    return probe->port_status;
}

static void window_release_port(void *port) { window_event(((WindowToken *)port)->probe, 'L'); }

static void window_bind(void *owner, void *window)
{
    WindowToken *token = window;
    MMGraphicsTreeNode *node = owner;
    CHECK(node->binding.handle == window && node->binding.port);
    token->bound = node;
    window_event(token->probe, 'B');
}

static void window_unbind(void *window)
{
    WindowToken *token = window;
    CHECK(token->bound->binding.handle == window);
    token->bound = NULL;
    window_event(token->probe, 'U');
}

static int window_refresh(void *context, void *owner)
{
    WindowProbe *probe = context;
    MMGraphicsTreeNode *node = owner;
    CHECK(((WindowToken *)node->binding.handle)->bound == node);
    window_event(probe, 'R');
    return probe->refresh_status;
}

static int screen_create(void *context, MMGraphicsTreeNode **node)
{
    WindowProbe *probe = context;
    window_event(probe, 'S');
    *node = &probe->screen;
    mm_graphics_tree_link(&probe->tree, *node, *node, NULL, 0);
    return 1;
}

static void screen_release(void *context, void *owner)
{
    WindowProbe *probe = context;
    CHECK(owner == &probe->screen && !probe->screen.binding.handle);
    window_event(probe, 'F');
    CHECK(mm_graphics_tree_unlink(&probe->tree, owner));
}

static int mdi_create(void *context, void *title, void **window)
{
    WindowProbe *probe = context;
    CHECK(probe == title);
    window_event(probe, 'W');
    *window = &probe->windows[2];
    return 1;
}

static void mdi_destroy(void *window)
{
    WindowToken *token = window;
    CHECK(!token->bound);
    window_event(token->probe, 'X');
}

static void graphics_window(void)
{
    static const MMGraphicsWindowServices host = {window_new_port, window_release_port, window_bind,
        window_unbind, window_refresh};
    static const MMGraphicsScreenServices screen = {screen_create, screen_release};
    static const MMGraphicsMdiServices mdi = {mdi_create, mdi_destroy};
    WindowProbe probe = {0};
    long mode = MM_GRAPHICS_DAMAGE_SYSTEM;
    int index;
    for (index = 0; index < 3; ++index)
        probe.windows[index].probe = &probe;
    CHECK(!mm_graphics_window_open_screen(NULL, 1, MM_GRAPHICS_DAMAGE_MARK, &mode, &host, &screen, &probe));
    CHECK(mode == MM_GRAPHICS_DAMAGE_SYSTEM && !probe.used && !probe.tree.first_root);

    CHECK(!mm_graphics_window_open_screen(&probe.windows[0], 1, MM_GRAPHICS_DAMAGE_MARK, &mode, &host, &screen, &probe));
    CHECK(mode == MM_GRAPHICS_DAMAGE_MARK && !strcmp(probe.trace, "SPF") && !probe.tree.first_root);
    probe.used = 0;
    probe.port_status = probe.refresh_status = 1;
    CHECK(mm_graphics_window_open_screen(&probe.windows[0], 1, MM_GRAPHICS_DAMAGE_DEFAULT, &mode, &host, &screen, &probe));
    CHECK(mode == MM_GRAPHICS_DAMAGE_MARK && !strcmp(probe.trace, "SPBR"));
    CHECK(mm_graphics_window_find(probe.tree.first_root, &probe.windows[0]) == &probe.screen);

    mm_graphics_tree_link(&probe.tree, &probe.child, &probe.child, &probe.screen, 0);
    CHECK(mm_graphics_window_attach(&probe.child, NULL, &host, &probe));
    CHECK(mm_graphics_tree_port(&probe.child) == &probe.ports[0] && !strcmp(probe.trace, "SPBR"));
    probe.used = 0;
    probe.port_status = 0;
    CHECK(!mm_graphics_window_attach(&probe.screen, &probe.windows[1], &host, &probe));
    CHECK(!strcmp(probe.trace, "LUP") && !probe.screen.binding.handle && !mm_graphics_tree_port(&probe.child));
    CHECK(!mm_graphics_window_find(probe.tree.first_root, &probe.windows[0]));
    probe.used = 0;
    probe.port_status = 1;
    CHECK(mm_graphics_window_attach(&probe.screen, &probe.windows[1], &host, &probe));
    CHECK(!strcmp(probe.trace, "PBR") && mm_graphics_tree_port(&probe.child) == &probe.ports[1]);

    probe.used = 0;
    probe.port_status = 0;
    CHECK(!mm_graphics_window_open_mdi(&probe.child, &probe, &host, &mdi, &probe));
    CHECK(!strcmp(probe.trace, "WPX") && !probe.child.binding.handle && !mm_graphics_tree_port(&probe.child));
    probe.used = 0;
    probe.port_status = 1;
    probe.refresh_status = -4;
    CHECK(mm_graphics_window_open_mdi(&probe.child, &probe, &host, &mdi, &probe) == -4);
    CHECK(!strcmp(probe.trace, "WPBR") && probe.child.binding.handle == &probe.windows[2]);
    mm_graphics_window_forget(&probe.child, &host);
    CHECK(!probe.child.binding.handle && probe.child.binding.port == &probe.ports[2]);
    mm_graphics_window_drop_port(&probe.child, &host);
    CHECK(!strcmp(probe.trace, "WPBRUL") && !probe.child.binding.port);
    CHECK(mm_graphics_window_attach(&probe.screen, NULL, &host, &probe));
    CHECK(!strcmp(probe.trace, "WPBRULLU"));
}

typedef struct ActivationProbe
{
    MMGraphicsTree tree;
    MMGraphicsTreeNode *expected_front;
    int used, active;
    char trace[10], fail;
} ActivationProbe;

static void activation_missing(void *owner) { (void)owner; CHECK(0); }

static int activation_changed(void *context, void *owner, int active)
{
    ActivationProbe *probe = context;
    char event = *(const char *)owner;
    CHECK(probe->tree.first_root == probe->expected_front && active == probe->active && probe->used < 9);
    probe->trace[probe->used++] = event;
    probe->trace[probe->used] = '\0';
    return event == probe->fail ? -5 : 1;
}

static void graphics_activation(void)
{
    static const MMGraphicsActivationServices host = {activation_missing, activation_changed};
    ActivationProbe probe = {0};
    MMGraphicsTreeNode root, peer, back, front, leaf;
    mm_graphics_tree_link(&probe.tree, &peer, "p", NULL, 0);
    mm_graphics_tree_link(&probe.tree, &root, "r", &peer, 1);
    mm_graphics_tree_link(&probe.tree, &back, "b", &root, 0);
    mm_graphics_tree_link(&probe.tree, &front, "f", &root, 0);
    mm_graphics_tree_link(&probe.tree, &leaf, "l", &front, 0);
    probe.expected_front = &root;
    probe.active = 1;
    CHECK(mm_graphics_window_activate(&probe.tree, &root, 1, &host, &probe) == 1);
    CHECK(!strcmp(probe.trace, "rbfl") && root.next_sibling == &peer);

    CHECK(mm_graphics_tree_move(&probe.tree, &peer, NULL) == MM_GRAPHICS_TREE_MOVED);
    probe.expected_front = &peer;
    probe.active = probe.used = 0;
    CHECK(mm_graphics_window_activate(&probe.tree, &root, 0, &host, &probe) == 1);
    CHECK(!strcmp(probe.trace, "rbfl") && peer.next_sibling == &root);

    probe.used = 0;
    probe.fail = 'b';
    CHECK(mm_graphics_window_activate(&probe.tree, &root, 0, &host, &probe) == -5);
    CHECK(!strcmp(probe.trace, "rb"));
}

typedef struct GraphicsLayout
{
    MMGraphicsTree tree;
    MMGraphicsTreeNode nodes[4];
    MMPixelRect invalidated[2];
    int invalidations, unavailable;
    char events[10];
    int used;
} GraphicsLayout;

static void layout_event(GraphicsLayout *host, char event)
{
    CHECK(host->used + 1 < (int)sizeof(host->events));
    host->events[host->used++] = event;
    host->events[host->used] = 0;
}

static int layout_invalidate(void *context, void *owner)
{
    GraphicsLayout *host = context;
    MMGraphicsTreeNode *node = owner;
    CHECK(host->invalidations < 2);
    host->invalidated[host->invalidations++] = node->bounds.current;
    layout_event(host, 'I');
    return 1;
}

static int layout_window(void *context, void *owner, MMPixelRect *window)
{
    GraphicsLayout *host = context;
    static const MMPixelRect client = {0, 0, 240, 200};
    if (owner != &host->nodes[3])
        return MM_GRAPHICS_NO_WINDOW;
    if (host->unavailable)
        return MM_GRAPHICS_WINDOW_UNAVAILABLE;
    *window = client;
    return MM_GRAPHICS_WINDOW_BOUNDS;
}

static int layout_changed(void *context, void *owner)
{
    GraphicsLayout *host = context;
    static const char ids[] = "RCGW";
    MMGraphicsTreeNode *node = owner;
    layout_event(host, ids[node - host->nodes]);
    return 1;
}

static int layout_rect(const MMPixelRect *rect, MMI32 left, MMI32 top, MMI32 right, MMI32 bottom)
{
    return rect->left == left && rect->top == top && rect->right == right && rect->bottom == bottom;
}

typedef struct PaneProbe
{
    MMDocumentPaneTree tree;
    MMPixelRect placed[3];
    MMPixelPoint limits[3], size;
    MMI32 ids[3];
    char trace[16];
    int count;
} PaneProbe;

static MMPixelPoint pane_size(void *context) { return ((PaneProbe *)context)->size; }

static void pane_event(PaneProbe *probe, char event)
{
    CHECK(probe->count < 15);
    probe->trace[probe->count++] = event;
    probe->trace[probe->count] = '\0';
}

static int pane_minimum(void *context, void *view, MMPixelPoint *result)
{
    PaneProbe *probe = context;
    unsigned index = (unsigned)(*(const char *)view - 'a');
    CHECK(index < 3);
    pane_event(probe, *(const char *)view);
    *result = probe->limits[index];
    return 1;
}

static int pane_removed(void *context, void *view, int release)
{
    PaneProbe *probe = context;
    unsigned index = (unsigned)(*(const char *)view - 'a');
    CHECK(index < 3 && mm_document_pane_at(&probe->tree, probe->ids[index]) == NULL);
    CHECK(mm_document_panes_valid(&probe->tree));
    pane_event(probe, release ? 'x' : 'p');
    return 1;
}

static int pane_place(void *context, void *view, const MMPixelRect *rect)
{
    PaneProbe *probe = context;
    unsigned index = (unsigned)(*(const char *)view - 'a');
    CHECK(index < 3);
    pane_event(probe, "ABC"[index]);
    probe->placed[index] = *rect;
    return 1;
}

static void document_pane_layout(void)
{
    static const MMDocumentPaneLayoutServices host = {pane_size, pane_minimum, pane_removed, pane_place};
    PaneProbe probe = {0};
    MMI32 root, branch;
    MMPixelRect bounds, divider;
    MMPixelPoint scrollbar = {17, 16};
    char pending[] = "b";
    CHECK(mm_document_panes_init(&probe.tree, NULL, 1));
    CHECK(mm_document_pane_add(&probe.tree, "a", MM_DOCUMENT_PANE_NONE, 0, 0, 65536, &probe.ids[0], &root));
    CHECK(mm_document_pane_add(&probe.tree, "c", probe.ids[0], 1, 1, 32768, &probe.ids[2], &root));
    CHECK(mm_document_pane_add(&probe.tree, "b", probe.ids[2], 0, 0, 16384, &probe.ids[1], &branch));
    CHECK(mm_document_panes_valid(&probe.tree) && mm_document_panes_count(&probe.tree) == 3);
    probe.size.x = 85;
    probe.size.y = 49;
    probe.limits[0].x = 20;
    probe.limits[0].y = 15;
    probe.limits[1].x = 15;
    probe.limits[1].y = 20;
    probe.limits[2].x = 30;
    probe.limits[2].y = 10;

    CHECK(mm_document_panes_layout(&probe.tree, root, NULL, &host, &probe) == 1 && !strcmp(probe.trace, "abcABC"));
    CHECK(layout_rect(&probe.placed[0], 0, 0, 65536, 32768));
    CHECK(layout_rect(&probe.placed[1], 0, 32768, 16384, 65536));
    CHECK(layout_rect(&probe.placed[2], 16384, 32768, 65536, 65536));
    CHECK(mm_document_pane_edge(&probe.tree, probe.ids[0]) == root);
    CHECK(mm_document_pane_edge(&probe.tree, probe.ids[1]) == branch);
    CHECK(mm_document_pane_edge(&probe.tree, probe.ids[2]) == MM_DOCUMENT_PANE_NONE);
    mm_document_pane_divider(mm_document_pane_at(&probe.tree, branch), probe.size, scrollbar, &bounds, &divider);
    CHECK(layout_rect(&bounds, 0, 24, 85, 49) && layout_rect(&divider, 4, 24, 21, 49));

    probe.size.x = 48;
    probe.count = 0;
    CHECK(mm_document_panes_layout(&probe.tree, root, NULL, &host, &probe) == 1 && !strcmp(probe.trace, "abxcC"));
    CHECK(layout_rect(&probe.placed[2], 0, 32768, 65536, 65536));

    probe.size.x = 10;
    probe.size.y = 5;
    mm_document_pane_at(&probe.tree, root)->divider = 0;
    probe.count = 0;
    CHECK(mm_document_panes_layout(&probe.tree, root, NULL, &host, &probe) == 1 && !strcmp(probe.trace, "axcC"));
    CHECK(probe.tree.root == probe.ids[2] && layout_rect(&probe.placed[2], 0, 0, 65536, 65536));
    CHECK(mm_document_panes_valid(&probe.tree) && mm_document_panes_count(&probe.tree) == 1);
    CHECK(mm_document_pane_add(&probe.tree, pending, probe.ids[2], 1, 0, 65536, &probe.ids[1], &root));
    probe.size.x = 85;
    probe.size.y = 49;
    probe.count = 0;
    CHECK(mm_document_panes_layout(&probe.tree, root, pending, &host, &probe) == 1 && !strcmp(probe.trace, "cbpcC"));
    CHECK(probe.tree.root == probe.ids[2] && mm_document_panes_count(&probe.tree) == 1);
    CHECK(mm_document_panes_dispose(&probe.tree));
}

typedef struct PaneAllocatorProbe
{
    unsigned fail_bytes, failures, active;
} PaneAllocatorProbe;

static void *pane_allocate(void *context, void *old, MMU32 old_size, MMU32 size, int priority)
{
    PaneAllocatorProbe *probe = context;
    void *data;
    (void)priority;
    if (size == probe->fail_bytes)
    {
        ++probe->failures;
        return NULL;
    }
    data = malloc(size);
    CHECK(data != NULL);
    if (old)
    {
        memcpy(data, old, old_size);
        free(old);
    }
    else
        ++probe->active;
    return data;
}

static void pane_free(void *context, void *data, MMU32 size)
{
    PaneAllocatorProbe *probe = context;
    (void)size;
    CHECK(probe->active > 0);
    --probe->active;
    free(data);
}

static void document_pane_registration(void)
{
    PaneAllocatorProbe probe = {0};
    MMStorageAllocator allocator = {NULL, pane_allocate, pane_free};
    MMDocumentPaneTree tree;
    int views[6];
    MMI32 ids[6], starts[6], start, index;
    int i;
    allocator.context = &probe;
    CHECK(mm_document_panes_init(&tree, &allocator, 1));
    tree.storage.min_grow[0] = tree.storage.min_grow[1] = 0;

    index = 99;
    start = 98;
    probe.fail_bytes = 1;
    CHECK(!mm_document_pane_add(&tree, &views[0], MM_DOCUMENT_PANE_NONE, 0, 0, 65536, &index, &start));
    CHECK(probe.failures == 1 && probe.active == 1 && index == 99 && start == 98);
    CHECK(mm_document_panes_valid(&tree) && mm_document_panes_count(&tree) == 0);
    probe.fail_bytes = 0;
    CHECK(mm_document_pane_add(&tree, &views[0], MM_DOCUMENT_PANE_NONE, 0, 0, 65536, &ids[0], &starts[0]));
    CHECK(ids[0] == 0 && starts[0] == 0);

    probe.fail_bytes = 3 * sizeof(MMDocumentPane);
    CHECK(!mm_document_pane_add(&tree, &views[1], ids[0], 1, 0, 32768, &index, &start));
    CHECK(probe.failures == 2 && index == 99 && start == 98 && tree.root == 0);
    CHECK(mm_document_panes_valid(&tree) && mm_document_panes_count(&tree) == 1);
    probe.fail_bytes = 0;
    for (i = 1; i < 4; ++i)
    {
        CHECK(mm_document_pane_add(&tree, &views[i], ids[i - 1], 1, i % 2, 32768, &ids[i], &starts[i]));
        CHECK(ids[i] == 2 * i && starts[i] == ids[i] - 1);
    }

    mm_document_pane_at(&tree, ids[3])->bounds.right = 65536;
    probe.fail_bytes = 2;
    CHECK(!mm_document_pane_add(&tree, &views[4], ids[3], 0, 0, 32768, &index, &start));
    CHECK(probe.failures == 3 && index == 99 && start == 98 && tree.root == starts[1]);
    CHECK(tree.storage.buffers[0].capacity == 9 * sizeof(MMDocumentPane));
    CHECK(mm_document_panes_valid(&tree) && mm_document_panes_count(&tree) == 4);
    for (i = 0; i < 4; ++i)
        CHECK(mm_document_pane_at(&tree, ids[i])->view == &views[i]);
    CHECK(mm_document_pane_at(&tree, ids[3])->bounds.right == 65536);
    CHECK(mm_document_pane_at(&tree, ids[3])->parent == starts[3]);

    probe.fail_bytes = 0;
    CHECK(mm_document_pane_add(&tree, &views[4], ids[3], 0, 0, 32768, &ids[4], &starts[4]));
    CHECK(mm_document_panes_valid(&tree) && mm_document_panes_count(&tree) == 5);
    CHECK(mm_document_pane_at(&tree, starts[4])->left == ids[4]);
    CHECK(!mm_document_pane_remove(&tree, ids[3], &views[4], &start) && start == 98);
    CHECK(mm_document_pane_remove(&tree, ids[1], &views[1], &start) && start == starts[3]);
    CHECK(mm_document_pane_at(&tree, starts[3])->parent == starts[1]);
    CHECK(!mm_document_pane_at(&tree, ids[1]) && !mm_document_pane_at(&tree, starts[2]));
    CHECK(mm_document_pane_add(&tree, &views[5], ids[0], 0, 0, 32768, &ids[5], &starts[5]));
    CHECK(starts[5] == ids[1] && ids[5] == starts[2]);
    CHECK(!mm_document_pane_remove(&tree, ids[1], &views[1], &start) && start == starts[3]);
    CHECK(mm_document_panes_valid(&tree) && mm_document_panes_count(&tree) == 5);
    CHECK(mm_document_pane_remove(&tree, ids[4], &views[4], &start) && start == ids[3]);
    CHECK(mm_document_pane_remove(&tree, ids[3], &views[3], &start) && start == ids[2]);
    CHECK(mm_document_pane_remove(&tree, ids[2], &views[2], &start) && start == starts[5]);
    CHECK(mm_document_pane_remove(&tree, ids[0], &views[0], &start) && start == ids[5]);
    CHECK(mm_document_pane_remove(&tree, ids[5], &views[5], &start) && start == MM_DOCUMENT_PANE_NONE);
    CHECK(mm_document_panes_valid(&tree) && mm_document_panes_count(&tree) == 0 && tree.slots == 0);
    CHECK(mm_document_pane_add(&tree, &views[0], MM_DOCUMENT_PANE_NONE, 0, 0, 65536, &index, &start));
    CHECK(index == ids[0] && start == index && mm_document_panes_valid(&tree));
    CHECK(mm_document_panes_dispose(&tree) && probe.active == 0 && mm_document_panes_count(&tree) == 0);
}

typedef struct PaneLifecycleProbe
{
    MMDocumentPaneServices services;
    MMGraphicsTreeNode window;
    MMReference references;
    char calls[16];
    int count, refuse_at, fail_at, scroll, creating, released, disposed;
    int split;
} PaneLifecycleProbe;

static int pane_lifecycle_call(void *context, MMDocumentPaneOperation op, const MMDocumentPaneRequest *request)
{
    static const char marks[] = "ircnvmbsdg!tx";
    PaneLifecycleProbe *probe = context;
    char mark = marks[op];
    CHECK(request->owner == probe && probe->count < 15);
    if (request->vertical && (op == MM_PANE_NEW_SCROLLBAR || op == MM_PANE_NEW_SPLITTER))
        mark = op == MM_PANE_NEW_SCROLLBAR ? 'B' : 'S';
    probe->calls[probe->count++] = mark;
    probe->calls[probe->count] = 0;
    if (probe->count == probe->fail_at)
        return -61;
    if (probe->count == probe->refuse_at)
        return 0;
    switch (op)
    {
    case MM_PANE_INIT_OWNER:
        if (probe->scroll)
            return mm_document_pane_scroll_init(request->owner, request->split, request->flags, request->relative,
                                                 &probe->services);
        return mm_document_pane_window_init(request->owner, &probe->services);
    case MM_PANE_RELEASE_OWNER:
        CHECK(probe->creating);
        probe->released = 1;
        break;
    case MM_PANE_SET_CREATING:
        probe->creating = request->creating;
        break;
    case MM_PANE_NEW_INITIAL:
        CHECK(probe->creating && !request->split && request->flags == 0 && request->relative == 65536);
        break;
    case MM_PANE_VERIFY_INITIAL:
        CHECK(probe->creating);
        break;
    case MM_PANE_REGISTER:
        CHECK(probe->creating && request->split == &probe->split && request->flags == 5 && request->relative == 12345);
        break;
    case MM_PANE_DISPOSE_TREE:
        CHECK(probe->window.freeing && !probe->disposed);
        probe->disposed = 1;
        break;
    case MM_PANE_RELEASE_GRAPHICS:
        CHECK(probe->disposed == (probe->references.count <= 1));
        probe->released = 1;
        break;
    default:
        break;
    }
    return 1;
}

static void pane_lifecycle_setup(PaneLifecycleProbe *probe)
{
    memset(probe, 0, sizeof(*probe));
    probe->services.context = probe;
    probe->services.call = pane_lifecycle_call;
    probe->window.owner = probe;
    probe->references.count = 1;
}

static void document_pane_lifetimes(void)
{
    static const char scroll[] = "icmBSbsdgc";
    PaneLifecycleProbe probe;
    int step;
    pane_lifecycle_setup(&probe);
    CHECK(mm_document_pane_create(NULL, NULL, 0, 0, &probe.services) == 0 && !probe.count);
    CHECK(mm_document_pane_create(&probe, NULL, 0, 0, &probe.services) == 1 && !strcmp(probe.calls, "icnvc"));
    CHECK(!probe.creating && !probe.released);
    pane_lifecycle_setup(&probe);
    probe.refuse_at = 3;
    CHECK(mm_document_pane_create(&probe, NULL, 0, 0, &probe.services) == 0 && !strcmp(probe.calls, "icnr"));
    CHECK(probe.released);

    pane_lifecycle_setup(&probe);
    probe.scroll = 1;
    CHECK(mm_document_pane_create(&probe, &probe.split, 5, 12345, &probe.services) == 1 && !strcmp(probe.calls, scroll));
    CHECK(!probe.creating && !probe.released);
    for (step = 3; step < (int)strlen(scroll); ++step)
    {
        pane_lifecycle_setup(&probe);
        probe.scroll = 1;
        probe.refuse_at = step;
        CHECK(mm_document_pane_create(&probe, &probe.split, 5, 12345, &probe.services) == 0);
        CHECK(probe.count == step + 1 && !memcmp(probe.calls, scroll, step) && probe.calls[step] == 'r');
        CHECK(probe.released && probe.creating);
    }
    for (step = 1; step <= (int)strlen(scroll); ++step)
    {
        pane_lifecycle_setup(&probe);
        probe.scroll = 1;
        probe.fail_at = step;
        CHECK(mm_document_pane_create(&probe, &probe.split, 5, 12345, &probe.services) == -61);
        CHECK(probe.count == step && !memcmp(probe.calls, scroll, step) && !probe.released);
    }

    pane_lifecycle_setup(&probe);
    probe.references.count = 2;
    CHECK(mm_document_pane_window_release(&probe.window, &probe.references, &probe.services) == 1);
    CHECK(!strcmp(probe.calls, "x") && !probe.window.freeing && !probe.disposed && probe.released);
    pane_lifecycle_setup(&probe);
    CHECK(mm_document_pane_window_release(&probe.window, &probe.references, &probe.services) == 1);
    CHECK(!strcmp(probe.calls, "tx") && probe.window.freeing && probe.disposed && probe.released);
    pane_lifecycle_setup(&probe);
    probe.window.freeing = 1;
    probe.fail_at = 2;
    CHECK(mm_document_pane_window_release(&probe.window, &probe.references, &probe.services) == -61);
    CHECK(!strcmp(probe.calls, "!t") && !probe.disposed && !probe.released);
}

static void document_pane_registration_guards(void)
{
    MMDocumentPaneTree tree;
    int left = 0, right = 0, other = 0;
    MMI32 first = MM_DOCUMENT_PANE_NONE, second = MM_DOCUMENT_PANE_NONE, start;
    CHECK(mm_document_panes_init(&tree, NULL, 1));
    CHECK(mm_document_pane_register(&tree, &left, NULL, MM_DOCUMENT_PANE_NONE, 0, 0, 65536, &first, &start) == 1);
    CHECK(mm_document_pane_register(&tree, &left, &other, first, 0, 0, 32768, &first, &start) == 0);
    CHECK(mm_document_pane_register(&tree, &right, &other, first, 0, 0, 32768, &second, &start) == -1);
    CHECK(second == MM_DOCUMENT_PANE_NONE && mm_document_panes_count(&tree) == 1);
    CHECK(mm_document_pane_register(&tree, &right, &left, first, 1, 0, 32768, &second, &start) == 1);
    CHECK(mm_document_pane_unregister(&tree, &other, 0, &second, &start) == -1);
    CHECK(mm_document_pane_unregister(&tree, &right, 1, &second, &start) == 0 && second != MM_DOCUMENT_PANE_NONE);
    CHECK(mm_document_pane_unregister(&tree, &right, 0, &second, &start) == 1 && start == first);
    CHECK(second == MM_DOCUMENT_PANE_NONE && mm_document_panes_count(&tree) == 1);
    CHECK(mm_document_pane_unregister(&tree, &right, 0, &second, &start) == 0);
    CHECK(mm_document_panes_dispose(&tree));
}

static void document_split_drag(void)
{
    MMPixelRect pane = {0, 0, 101, 60}, bounds = {0, 25, 85, 49}, divider = {0, 28, 85, 36};
    MMPixelRect limits = {9, 20, 15, 38}, absolute, relative;
    MMPixelPoint minimum = {12, 14}, pointer = {8, 25}, splitter = {8, 6}, scrollbar = {17, 16};
    MMDocumentSplitDrag drag;
    MMI32 position = -1;

    mm_document_pane_control(MM_DOCUMENT_SPLIT_VERTICAL, scrollbar, splitter, &absolute, &relative);
    CHECK(layout_rect(&absolute, -17, 0, 0, 6) && layout_rect(&relative, 65536, 0, 65536, 0));
    mm_document_pane_limits(&limits, scrollbar, splitter);
    CHECK(layout_rect(&limits, 42, 38, 42, 54));

    CHECK(mm_document_split_begin(&pane, minimum, pointer, splitter, 0, &drag));
    CHECK(layout_rect(&drag.outline, 0, 0, 8, 60) && drag.limits.initial == 8 && drag.limits.minimum == 8);
    CHECK(drag.limits.limit == 102 && drag.limits.solid_minimum == 12 && drag.limits.solid_limit == 90);
    CHECK(!mm_document_split_result(&drag, 11, 0, &position) && position == -1);
    CHECK(mm_document_split_result(&drag, 12, 0, &position) && position == 12L * 65536L / 101L + 1L);
    minimum.y = 30;
    CHECK(!mm_document_split_begin(&pane, minimum, pointer, splitter, 1, &drag));

    minimum.y = 5;
    pointer.y = 35;
    CHECK(mm_document_split_move_begin(&bounds, &divider, minimum, pointer, 1, &drag));
    CHECK(drag.limits.minimum == 32 && drag.limits.limit == 49);
    CHECK(drag.limits.solid_minimum == 29 && drag.limits.solid_limit == 44);
    CHECK(!mm_document_split_result(&drag, 35, 1, &position));
    CHECK(mm_document_split_result(&drag, 28, 1, &position) && !position);
    CHECK(mm_document_split_result(&drag, 44, 1, &position) && position == 65536);
    CHECK(mm_document_split_result(&drag, 40, 1, &position) && position == 16L * 65536L / 24L + 1L);
}

static void graphics_layout(void)
{
    static const MMGraphicsBoundsServices services = {layout_invalidate, layout_window, layout_changed};
    static const MMPixelRect root_position = {10, 20, 111, 101}, child_position = {-2, 3, 12, -5};
    static const MMPixelRect child_relative = {-32768L, 0, 65536L, 65536L}, grandchild_position = {0, -8, 0, 10};
    static const MMPixelRect full = {0, 0, 65536L, 65536L}, outside = {200, 300, 221, 322};
    GraphicsLayout host;
    MMGraphicsTreeNode *root, *child, *grandchild, *window;
    memset(&host, 0, sizeof(host));
    root = &host.nodes[0];
    child = &host.nodes[1];
    grandchild = &host.nodes[2];
    window = &host.nodes[3];
    mm_graphics_tree_link(&host.tree, root, root, 0, 0);
    mm_graphics_tree_link(&host.tree, child, child, root, 0);
    mm_graphics_tree_link(&host.tree, grandchild, grandchild, child, 0);
    mm_graphics_tree_link(&host.tree, window, window, child, 1);
    mm_graphics_bounds_set(&root->bounds, &root_position, &full);
    mm_graphics_bounds_set(&child->bounds, &child_position, &child_relative);
    mm_graphics_bounds_set(&grandchild->bounds, &grandchild_position, &full);
    mm_graphics_bounds_set(&window->bounds, &outside, &full);
    CHECK(mm_graphics_tree_update_bounds(root, &services, &host) == 1);
    CHECK(!strcmp(host.events, "IIRCGW") && host.invalidations == 2);
    CHECK(layout_rect(&host.invalidated[0], 0, 0, 0, 0));
    CHECK(layout_rect(&host.invalidated[1], 10, 20, 111, 101));
    CHECK(layout_rect(&child->bounds.current, -52, 3, 113, 76));
    CHECK(layout_rect(&child->bounds.visible, 0, 3, 101, 76));
    CHECK(layout_rect(&grandchild->bounds.current, 0, -8, 165, 83));
    CHECK(layout_rect(&grandchild->bounds.visible, 52, 0, 153, 73));
    CHECK(layout_rect(&window->bounds.current, 0, 0, 240, 200));
    CHECK(layout_rect(&window->bounds.visible, 0, 0, 240, 200));

    host.invalidations = host.used = 0;
    host.unavailable = 1;
    mm_graphics_bounds_set(&child->bounds, &outside, 0);
    CHECK(mm_graphics_tree_update_bounds(root, &services, &host) == 1);
    CHECK(!strcmp(host.events, "IIRCG"));
    CHECK(layout_rect(&window->bounds.current, 0, 0, 240, 200));
    CHECK(layout_rect(&child->bounds.visible, 0, 0, 0, 0));
    CHECK(layout_rect(&grandchild->bounds.visible, 0, 0, 0, 0));

    host.invalidations = host.used = 0;
    mm_graphics_bounds_maximize(&child->bounds);
    CHECK(mm_graphics_tree_update_bounds(child, &services, &host) == 1);
    CHECK(!strcmp(host.events, "IICG"));
    CHECK(layout_rect(&child->bounds.absolute, 0, 0, 0, 0));
    CHECK(layout_rect(&child->bounds.relative, 0, 0, 65536L, 65536L));
    CHECK(layout_rect(&child->bounds.current, 0, 0, 101, 81));
    CHECK(layout_rect(&child->bounds.visible, 0, 0, 101, 81));
}

typedef struct CoordinateOwner
{
    MMGraphicsTreeNode node;
    const void *port;
    int window, canvas, maps, reject_map;
} CoordinateOwner;

static const void *coordinate_port(void *owner) { return ((CoordinateOwner *)owner)->port; }
static int coordinate_has_window(void *owner) { return ((CoordinateOwner *)owner)->window; }
static int coordinate_is_canvas(void *owner) { return ((CoordinateOwner *)owner)->canvas; }

static void coordinate_native_desktop(void *owner, MMPixelPoint *offset)
{
    CHECK(((CoordinateOwner *)owner)->window);
    offset->x += 100;
    offset->y += 200;
}

static int coordinate_canvas_map(void *pointer, int to_desktop, float *x, float *y)
{
    CoordinateOwner *owner = pointer;
    CHECK(owner->canvas && owner->window);
    if (++owner->maps == owner->reject_map)
        return 0;
    if (to_desktop)
    {
        *x = 100.25f + 1.5f * *x;
        *y = 200.25f + 1.5f * *y;
    }
    else
    {
        *x = (*x - 100.25f) / 1.5f;
        *y = (*y - 200.25f) / 1.5f;
    }
    return 1;
}

static void graphics_coordinates(void)
{
    static const MMGraphicsCoordinateServices host = {coordinate_port, coordinate_has_window,
        coordinate_native_desktop, coordinate_is_canvas, coordinate_canvas_map};
    static const MMPixelRect leaf_current = {7, 5, 17, 35}, leaf_visible = {8, 6, 16, 29};
    static const MMPixelRect source = {2, 3, 4, 7};
    MMGraphicsTree tree = {0};
    CoordinateOwner owners[4];
    MMGraphicsTreeNode *leaf;
    MMPixelPoint point;
    MMPixelRect rect;
    int i;
    memset(owners, 0, sizeof(owners));
    for (i = 0; i < 4; ++i)
    {
        mm_graphics_tree_link(&tree, &owners[i].node, &owners[i], i ? &owners[i - 1].node : 0, 0);
        owners[i].port = &owners[i < 2 ? 0 : 2];
    }
    leaf = &owners[3].node;
    owners[0].window = 1;
    owners[1].node.bounds.current.left = 17;
    owners[1].node.bounds.current.top = -9;
    owners[2].node.bounds.current.left = -4;
    owners[2].node.bounds.current.top = 21;
    leaf->bounds.current = leaf_current;
    leaf->bounds.visible = leaf_visible;

    CHECK(mm_graphics_coordinates_window(leaf, &host, &point) == &owners[0]);
    CHECK(point.x == 20 && point.y == 17);
    CHECK(mm_graphics_coordinates_window(leaf, &host, 0) == &owners[0]);
    CHECK(!mm_graphics_coordinates_bounds(leaf, 0, MM_GRAPHICS_LOCAL, &host, &rect));
    CHECK(layout_rect(&rect, 0, 0, 10, 30));
    CHECK(!mm_graphics_coordinates_bounds(leaf, 0, MM_GRAPHICS_PARENT, &host, &rect));
    CHECK(layout_rect(&rect, 7, 5, 17, 35));
    CHECK(!mm_graphics_coordinates_bounds(leaf, 0, MM_GRAPHICS_PORT, &host, &rect));
    CHECK(layout_rect(&rect, 7, 5, 17, 35));
    CHECK(mm_graphics_coordinates_bounds(leaf, 1, MM_GRAPHICS_WINDOW, &host, &rect) == &owners[0]);
    CHECK(layout_rect(&rect, 21, 18, 29, 41));

    point.x = 2;
    point.y = 3;
    CHECK(mm_graphics_coordinates_point(leaf, MM_GRAPHICS_LOCAL, MM_GRAPHICS_DESKTOP, &host, &point));
    CHECK(point.x == 122 && point.y == 220);
    CHECK(mm_graphics_coordinates_point(leaf, MM_GRAPHICS_DESKTOP, MM_GRAPHICS_LOCAL, &host, &point));
    CHECK(point.x == 2 && point.y == 3);

    owners[0].canvas = 1;
    CHECK(mm_graphics_coordinates_point(leaf, MM_GRAPHICS_LOCAL, MM_GRAPHICS_DESKTOP, &host, &point));
    CHECK(point.x == 134 && point.y == 231);
    CHECK(mm_graphics_coordinates_point(leaf, MM_GRAPHICS_DESKTOP, MM_GRAPHICS_LOCAL, &host, &point));
    CHECK(point.x == 2 && point.y == 3);
    CHECK(mm_graphics_coordinates_bounds(leaf, 0, MM_GRAPHICS_DESKTOP, &host, &rect) == &owners[0]);
    CHECK(layout_rect(&rect, 120, 217, 130, 247));

    rect = source;
    CHECK(mm_graphics_coordinates_rect(leaf, MM_GRAPHICS_LOCAL, MM_GRAPHICS_DESKTOP, &host, &rect));
    CHECK(layout_rect(&rect, 134, 231, 137, 237));
    owners[0].reject_map = owners[0].maps + 2;
    rect = source;
    CHECK(!mm_graphics_coordinates_rect(leaf, MM_GRAPHICS_LOCAL, MM_GRAPHICS_DESKTOP, &host, &rect));
    CHECK(layout_rect(&rect, 2, 3, 4, 7));

    owners[0].window = 0;
    owners[0].node.bounds.current.left = 100;
    owners[0].node.bounds.current.top = 50;
    CHECK(!mm_graphics_coordinates_window(leaf, &host, &point));
    CHECK(point.x == 120 && point.y == 67);
}

typedef struct HitOwner
{
    MMGraphicsTreeNode node;
    char *trace;
    char bounds_event, shape_event;
    MMPixelPoint expected;
    int in_bounds, contains;
} HitOwner;

static void hit_event(HitOwner *owner, MMPixelPoint point, char event)
{
    size_t length = strlen(owner->trace);
    CHECK(length < 15);
    CHECK(point.x == owner->expected.x && point.y == owner->expected.y);
    owner->trace[length] = event;
    owner->trace[length + 1] = '\0';
}

static int hit_bounds(void *pointer, MMPixelPoint point)
{
    HitOwner *owner = pointer;
    hit_event(owner, point, owner->bounds_event);
    return owner->in_bounds;
}

static int hit_shape(void *pointer, MMPixelPoint point)
{
    HitOwner *owner = pointer;
    hit_event(owner, point, owner->shape_event);
    return owner->contains;
}

static void graphics_hit_test(void)
{
    static const MMGraphicsHitServices host = {hit_bounds, hit_shape, 0};
    static const MMPixelPoint input = {23, 34};
    static const MMPixelPoint origins[] = {{10, 20}, {3, 4}, {5, 6}, {2, -1}};
    static const MMPixelPoint expected[] = {{13, 14}, {10, 10}, {8, 8}, {6, 9}};
    static const int parents[] = {-1, 0, 0, 2};
    MMGraphicsTree tree = {0};
    HitOwner owners[4];
    HitOwner *root = &owners[0], *back = &owners[1], *front = &owners[2], *leaf = &owners[3];
    MMPixelPoint result = {0, 0};
    char trace[16] = "";
    int index;
    for (index = 0; index < 4; ++index)
    {
        HitOwner *owner = &owners[index];
        MMGraphicsTreeNode *parent = parents[index] < 0 ? 0 : &owners[parents[index]].node;
        mm_graphics_tree_link(&tree, &owner->node, owner, parent, 0);
        owner->node.bounds.current.left = origins[index].x;
        owner->node.bounds.current.top = origins[index].y;
        owner->trace = trace;
        owner->bounds_event = "RBFL"[index];
        owner->shape_event = "rbfl"[index];
        owner->expected = expected[index];
        owner->in_bounds = owner->contains = 1;
    }

    CHECK(mm_graphics_hit_test(&root->node, input, &host, &result) == leaf);
    CHECK(result.x == 6 && result.y == 9 && !strcmp(trace, "RFLl"));

    CHECK(mm_graphics_tree_move(&tree, &back->node, 0) == MM_GRAPHICS_TREE_MOVED);
    trace[0] = '\0';
    CHECK(mm_graphics_hit_test(&root->node, input, &host, &result) == back);
    CHECK(result.x == 10 && result.y == 10 && !strcmp(trace, "RBb"));

    front->in_bounds = back->contains = 0;
    trace[0] = '\0';
    CHECK(mm_graphics_hit_test(&root->node, input, &host, &result) == front);
    CHECK(result.x == 8 && result.y == 8 && !strcmp(trace, "RBbFf"));

    front->contains = 0;
    trace[0] = '\0';
    CHECK(mm_graphics_hit_test(&root->node, input, &host, 0) == root);
    CHECK(!strcmp(trace, "RBbFfr"));

    root->contains = 0;
    trace[0] = '\0';
    CHECK(!mm_graphics_hit_test(&root->node, input, &host, &result));
    CHECK(result.x == 8 && result.y == 8 && !strcmp(trace, "RBbFfr"));
}

typedef struct DrawOwner
{
    MMGraphicsTreeNode node;
    const void *port;
    int index;
} DrawOwner;

typedef struct DrawProbe
{
    MMGraphicsDrawFrame frames[7];
    char order[8];
    int drawn, abort, allocated, deny_allocations;
} DrawProbe;

static const void *draw_port(void *owner) { return ((DrawOwner *)owner)->port; }

static int draw_node(void *context, void *owner, const MMGraphicsDrawFrame *frame, MMU32 flags)
{
    DrawProbe *probe = context;
    int index = ((DrawOwner *)owner)->index;
    CHECK(probe->drawn < 7 && flags);
    probe->frames[index] = *frame;
    probe->order[probe->drawn++] = "rblpghf"[index];
    probe->order[probe->drawn] = '\0';
    return probe->abort ? -1 : index == 1;
}

static void *draw_allocate(void *context, void *old, MMU32 old_size, MMU32 size, int priority)
{
    DrawProbe *probe = context;
    int fresh = old == NULL;
    void *result;
    (void)old_size;
    (void)priority;
    if (probe->deny_allocations)
        return NULL;
    result = realloc(old, size);
    if (result && fresh)
        ++probe->allocated;
    return result;
}

static void draw_release(void *context, void *data, MMU32 size)
{
    DrawProbe *probe = context;
    (void)size;
    CHECK(probe->allocated > 0);
    --probe->allocated;
    free(data);
}

static void graphics_draw(void)
{
    static const MMGraphicsDrawServices host = {draw_port, draw_node};
    static const MMPixelRect positions[] = {{10, 20, 50, 50}, {18, 1, 28, 12}, {1, 1, 6, 6},
        {2, 2, 6, 6}, {1, 1, 3, 3}, {9, 2, 16, 7}, {2, 3, 14, 16}};
    static const int parents[] = {-1, 0, 1, 0, 3, 0, 0};
    static const MMPixelRect dest = {50, 60, 130, 120}, clip = {0, 0, 26, 12};
    static const MMPixelRect first = {0, 0, 7, 8}, second = {20, 1, 25, 9};
    static const MMPixelRect front_visible = {5, 6, 12, 14};
    MMGraphicsTree tree = {0};
    DrawOwner owners[7];
    DrawProbe probe = {0};
    MMStorageAllocator allocator;
    MMRegion region = {0};
    MMGraphicsDrawFrame *front = &probe.frames[6];
    int index;
    allocator.context = &probe;
    allocator.resize = draw_allocate;
    allocator.release = draw_release;
    for (index = 0; index < 7; ++index)
    {
        DrawOwner *owner = &owners[index];
        MMGraphicsTreeNode *parent = parents[index] < 0 ? NULL : &owners[parents[index]].node;
        mm_graphics_tree_link(&tree, &owner->node, owner, parent, 0);
        owner->index = index;
        owner->port = &owners[index == 3 ? 3 : 0];
        owner->node.bounds.current = owner->node.bounds.visible = positions[index];
    }
    owners[6].node.bounds.visible = front_visible;
    CHECK(mm_graphics_draw_tree(tree.first_root, &dest, &clip, NULL, NULL,
                                 MM_GRAPHICS_DRAW_AUTO_VISIBLE, &host, &probe) == MM_GRAPHICS_DRAW_DONE);
    CHECK(!strcmp(probe.order, "rbhf"));
    CHECK(layout_rect(&front->source, 0, 0, 12, 13));
    CHECK(layout_rect(&front->destination, 54, 66, 78, 92));
    CHECK(front->use_visible && layout_rect(&front->clip, 3, 3, 10, 9));

    probe.drawn = 0;
    mm_region_set_rect(&region, &first);
    CHECK(mm_region_apply_rect(&region, MM_REGION_UNION, &second, NULL, 0, NULL) == MM_REGION_UPDATED);
    CHECK(mm_graphics_draw_tree(tree.first_root, &dest, NULL, &region, &allocator,
                                 MM_GRAPHICS_DRAW_USE_VISIBLE, &host, &probe) == MM_GRAPHICS_DRAW_DONE);
    CHECK(!strcmp(probe.order, "rbf") && !probe.allocated);
    CHECK(front->use_visible && layout_rect(&front->visible, 3, 3, 5, 5));
    CHECK(layout_rect(&front->clip, 0, 0, 5, 5));

    probe.drawn = 0;
    probe.abort = 1;
    CHECK(mm_graphics_draw_tree(tree.first_root, NULL, NULL, &region, &allocator,
                                 MM_GRAPHICS_DRAW_USE_VISIBLE, &host, &probe) == MM_GRAPHICS_DRAW_HOST_ERROR);
    CHECK(!strcmp(probe.order, "r") && !probe.allocated);

    probe.drawn = 0;
    probe.deny_allocations = 1;
    CHECK(mm_graphics_draw_tree(tree.first_root, NULL, NULL, &region, &allocator,
                                 MM_GRAPHICS_DRAW_USE_VISIBLE, &host, &probe) == MM_GRAPHICS_DRAW_REGION_FAILED);
    CHECK(!probe.drawn && !probe.allocated);
    mm_region_set_rect(&region, NULL);
}

typedef struct DamageProbe
{
    MMGraphicsTreeNode window, child, front;
    MMPixelRect dirty_mark, dirty_system, areas[16];
    MMPixelPoint delta;
    int count, backend, allow_clip;
    long mode;
    char events[17];
} DamageProbe;

static int damage_has_window(void *owner) { return ((MMGraphicsTreeNode *)owner)->parent == NULL; }
static long damage_mode(void *owner)
{
    MMGraphicsTreeNode *node = owner;
    DamageProbe *probe = (node->parent ? node->parent : node)->owner;
    return probe->mode;
}

static void damage_event(DamageProbe *probe, char event, const MMPixelRect *area)
{
    CHECK(probe->count < 16);
    if (area)
        probe->areas[probe->count] = *area;
    probe->events[probe->count++] = event;
    probe->events[probe->count] = '\0';
}

static void damage_read(void *owner, int layer, MMPixelRect *result)
{
    DamageProbe *probe = owner;
    int marks = layer == MM_GRAPHICS_DAMAGE_MARK;
    damage_event(probe, marks ? 'm' : 'n', NULL);
    *result = marks ? probe->dirty_mark : probe->dirty_system;
}

static void damage_change(void *owner, int action, const MMPixelRect *area)
{
    damage_event(owner, "RMUIVFPW"[action], area);
}

static int damage_backend(void *owner) { return ((DamageProbe *)owner)->backend; }

static int damage_clip(void *owner, MMPixelRect *area)
{
    DamageProbe *probe = owner;
    damage_event(probe, 'C', area);
    return probe->allow_clip;
}

static int damage_move(void *owner, int backend, const MMPixelRect *area, MMPixelPoint delta)
{
    DamageProbe *probe = owner;
    CHECK(backend == probe->backend);
    damage_event(probe, 'S', area);
    probe->delta = delta;
    return 1;
}

static void graphics_damage(void)
{
    static const MMGraphicsCoordinateServices coordinates = {0, damage_has_window, 0, 0, 0};
    static const MMGraphicsDamageServices host = {&coordinates, damage_mode, damage_read, damage_change,
        damage_backend, damage_clip, damage_move};
    static const MMPixelRect root_bounds = {0, 0, 100, 80}, child_bounds = {10, 20, 40, 50};
    static const MMPixelRect visible = {12, 21, 39, 48}, clip = {0, 0, 14, 14};
    static const MMPixelRect old_mark = {12, 22, 18, 25}, old_system = {0, 0, 20, 30};
    static const MMPixelRect outside_mark = {4, 5, 6, 7}, above = {15, 25, 30, 28};
    static const MMPixelPoint delta = {4, 3};
    const long fallback = MM_GRAPHICS_DAMAGE_DRAW;
    MMGraphicsTree tree = {0};
    DamageProbe probe = {0};
    MMPixelRect result, first, second;
    mm_graphics_tree_link(&tree, &probe.window, &probe, NULL, 0);
    mm_graphics_tree_link(&tree, &probe.child, &probe.child, &probe.window, 0);
    probe.window.bounds.current = probe.window.bounds.visible = root_bounds;
    probe.child.bounds.current = child_bounds;
    probe.child.bounds.visible = visible;
    probe.mode = MM_GRAPHICS_DAMAGE_DEFAULT;

    CHECK(mm_graphics_damage_invalidate(&probe.child, &clip, MM_GRAPHICS_DAMAGE_DEFAULT, fallback, &host));
    CHECK(!strcmp(probe.events, "R") && layout_rect(&probe.areas[0], 12, 21, 24, 34));
    mm_graphics_damage_validate(&probe.child, &clip, MM_GRAPHICS_DAMAGE_DRAW, fallback, &host);
    CHECK(!strcmp(probe.events, "RUV"));

    probe.count = 0;
    probe.dirty_mark = outside_mark;
    probe.dirty_system = old_system;
    CHECK(mm_graphics_damage_bounds(&probe.child, &result, MM_GRAPHICS_DAMAGE_DRAW, fallback, &host));
    CHECK(!strcmp(probe.events, "mn") && layout_rect(&result, -6, -15, 10, 10));

    probe.count = 0;
    probe.dirty_mark = old_mark;
    probe.backend = MM_GRAPHICS_SCROLL_SDL;
    CHECK(mm_graphics_damage_scroll(&probe.child, &clip, delta, MM_GRAPHICS_DAMAGE_DEFAULT, fallback,
                                    &first, &second, &host));
    CHECK(!strcmp(probe.events, "mUMSMMFP") && probe.delta.x == 4 && probe.delta.y == 3);
    CHECK(layout_rect(&probe.areas[1], 12, 22, 18, 25) && layout_rect(&probe.areas[2], 16, 25, 22, 28));
    CHECK(layout_rect(&first, 2, 1, 6, 14) && layout_rect(&second, 6, 1, 14, 4));

    probe.count = 0;
    probe.backend = MM_GRAPHICS_SCROLL_WIN;
    CHECK(mm_graphics_damage_scroll(&probe.child, &clip, delta, MM_GRAPHICS_DAMAGE_MARK, fallback,
                                    NULL, NULL, &host));
    CHECK(!strcmp(probe.events, "mUMSMMVV"));

    probe.count = 0;
    probe.backend = MM_GRAPHICS_SCROLL_MAC;
    probe.allow_clip = 1;
    CHECK(mm_graphics_damage_scroll(&probe.child, &clip, delta, MM_GRAPHICS_DAMAGE_NONE, fallback,
                                    NULL, NULL, &host));
    CHECK(!strcmp(probe.events, "mUMCSnVI"));

    probe.count = 0;
    probe.allow_clip = 0;
    CHECK(mm_graphics_damage_scroll(&probe.child, &clip, delta, MM_GRAPHICS_DAMAGE_DRAW, fallback,
                                    &first, &second, &host));
    CHECK(!strcmp(probe.events, "mUMCUVR"));
    CHECK(layout_rect(&first, 2, 1, 14, 14) && layout_rect(&second, 0, 0, 0, 0));

    probe.count = 0;
    mm_graphics_tree_link(&tree, &probe.front, &probe.front, &probe.window, 0);
    probe.front.bounds.current = probe.front.bounds.visible = above;
    CHECK(mm_graphics_damage_scroll(&probe.child, &clip, delta, MM_GRAPHICS_DAMAGE_DRAW, fallback,
                                    &first, &second, &host));
    CHECK(!strcmp(probe.events, "UVR"));
    CHECK(layout_rect(&first, 2, 1, 14, 14) && layout_rect(&second, 0, 0, 0, 0));
}

typedef struct DocumentScrollProbe
{
    MMDocumentScroll position;
    MMI32 arguments[4], maximum[2], values[2];
    int bars[2], received;
    char trace[10], fail;
    unsigned count;
} DocumentScrollProbe;

static int scroll_trace(DocumentScrollProbe *probe, char event)
{
    CHECK(probe->count < sizeof(probe->trace) - 1);
    probe->trace[probe->count++] = event;
    probe->trace[probe->count] = '\0';
    return probe->fail == event ? -2 : 1;
}

static int document_scroll_apply(void *context, MMI32 horizontal, MMI32 vertical, MMI32 x, MMI32 y)
{
    DocumentScrollProbe *probe = context;
    probe->arguments[0] = horizontal;
    probe->arguments[1] = vertical;
    probe->arguments[2] = x;
    probe->arguments[3] = y;
    ++probe->received;
    return scroll_trace(probe, 'a');
}

static int document_scroll_find(void *context, int axis, void **bar)
{
    DocumentScrollProbe *probe = context;
    int status = scroll_trace(probe, "hv"[axis]);
    *bar = &probe->bars[axis];
    return status < 0 ? status : probe->bars[axis];
}

static int document_scroll_maximum(void *context, int axis, MMI32 *maximum)
{
    DocumentScrollProbe *probe = context;
    *maximum = probe->maximum[axis];
    return scroll_trace(probe, "HV"[axis]);
}

static int document_scroll_update(void *context, void *bar, MMI32 value, MMI32 minimum, MMI32 maximum)
{
    DocumentScrollProbe *probe = context;
    int axis = (int *)bar == &probe->bars[1];
    CHECK(minimum == 0 && maximum == probe->maximum[axis]);
    probe->values[axis] = value;
    if (axis == MM_DOC_SCROLL_VERTICAL)
        probe->position.horizontal = 23;
    return scroll_trace(probe, "xy"[axis]);
}

static void document_scroll_commands(void)
{
    static const MMDocumentScrollBars services = {document_scroll_find, document_scroll_maximum, document_scroll_update};
    DocumentScrollProbe probe = {0};
    const MMI32 vertical = MM_DOC_SCROLL_VERTICAL_CONTROL;
    MMI32 delta = 91;
    CHECK(mm_document_scroll_command(MM_DOC_SCROLL_STEP, vertical, MM_DOC_SCROLL_PAGE_DOWN, &probe, document_scroll_apply));
    CHECK(probe.received == 1 && probe.arguments[0] == 0 && probe.arguments[1] == MM_DOC_SCROLL_PAGE_DOWN);
    CHECK(probe.arguments[2] == 0 && probe.arguments[3] == 0);
    CHECK(mm_document_scroll_command(MM_DOC_SCROLL_STEP, vertical, MM_DOC_SCROLL_TO_VALUE, &probe, document_scroll_apply));
    CHECK(mm_document_scroll_command(0, vertical, MM_DOC_SCROLL_LINE_UP, &probe, document_scroll_apply));
    CHECK(probe.received == 1);
    CHECK(mm_document_scroll_command(MM_DOC_SCROLL_END, vertical, -3, &probe, document_scroll_apply));
    CHECK(probe.received == 2 && probe.arguments[0] == 0 && probe.arguments[1] == MM_DOC_SCROLL_TO_VALUE);
    CHECK(probe.arguments[2] == 0 && probe.arguments[3] == -3);
    probe.fail = 'a';
    CHECK(mm_document_scroll_command(MM_DOC_SCROLL_END, 6, 29, &probe, document_scroll_apply) == -2);
    CHECK(probe.received == 3 && probe.arguments[0] == MM_DOC_SCROLL_TO_VALUE && probe.arguments[1] == 0);
    CHECK(probe.arguments[2] == 29 && probe.arguments[3] == 0);

    probe.fail = 0;
    probe.count = 0;
    probe.position.horizontal = 7;
    probe.position.vertical = 14;
    probe.bars[0] = probe.bars[1] = 1;
    probe.maximum[0] = 100;
    probe.maximum[1] = 35;
    CHECK(mm_document_scroll_bars(&probe.position, &probe, &services) == 1);
    CHECK(!strcmp(probe.trace, "vVyhHx") && probe.values[0] == 23 && probe.values[1] == 14);
    probe.count = 0;
    probe.bars[1] = 0;
    CHECK(mm_document_scroll_bars(&probe.position, &probe, &services) == 1 && !strcmp(probe.trace, "vhHx"));
    probe.count = 0;
    probe.bars[1] = 1;
    probe.fail = 'V';
    CHECK(mm_document_scroll_bars(&probe.position, &probe, &services) == -2 && !strcmp(probe.trace, "vV"));

    probe.count = 0;
    CHECK(!mm_document_scroll_horizontal(&probe.position, MM_DOC_SCROLL_NONE, 67, 0, &probe,
                                         document_scroll_maximum, &delta));
    CHECK(probe.count == 0 && delta == 91 && probe.position.horizontal == 23);
    probe.fail = 'H';
    CHECK(mm_document_scroll_horizontal(&probe.position, MM_DOC_SCROLL_PAGE_DOWN, 67, 0, &probe,
                                        document_scroll_maximum, &delta) == -2);
    CHECK(delta == 91 && probe.position.horizontal == 23);
    probe.fail = 0;
    CHECK(mm_document_scroll_horizontal(&probe.position, MM_DOC_SCROLL_PAGE_DOWN, 67, 0, &probe,
                                        document_scroll_maximum, &delta) == 1);
    CHECK(delta == 60 && probe.position.horizontal == 83);
    CHECK(mm_document_scroll_horizontal(&probe.position, MM_DOC_SCROLL_LINE_UP, 67, 0, &probe,
                                        document_scroll_maximum, &delta) == 1);
    CHECK(delta == -6 && probe.position.horizontal == 77);
    CHECK(mm_document_scroll_horizontal(&probe.position, MM_DOC_SCROLL_TO_VALUE, 67, -2, &probe,
                                        document_scroll_maximum, &delta) == 1);
    CHECK(delta == -77 && probe.position.horizontal == 0);
    probe.position.horizontal = 0x7ffffffdL;
    probe.maximum[0] = 0x7fffffffL;
    CHECK(mm_document_scroll_horizontal(&probe.position, MM_DOC_SCROLL_PAGE_DOWN, 0x7fffffffL, 0, &probe,
                                        document_scroll_maximum, &delta) == 1);
    CHECK(delta == 2 && probe.position.horizontal == 0x7fffffffL && probe.position.vertical == 14);
}

static const MMRichTextScrollLine rich_scroll_lines[] = {
    {0, 0, 0, 9, 2, 5}, {1, 5, 9, 28, 6, 4}, {2, 9, 37, 8, 3, 6}, {3, 15, 45, 15, 8, 7},
    {4, 22, 60, 40, 4, 5}, {5, 27, 100, 10, 1, 8}, {6, 35, 110, 20, 9, 5}
};

typedef struct RichScrollProbe
{
    MMI32 height, key;
    MMRichTextViewport viewport;
    MMDocumentScroll scroll, scrollbar_values;
    MMTextSelectionRange applied_selection;
    MMI32 ruler_x, dx, dy;
    unsigned count, fail_at;
    char trace[16];
} RichScrollProbe;

static int rich_scroll_trace(RichScrollProbe *probe, char event)
{
    CHECK(probe->count < sizeof(probe->trace) - 1);
    probe->trace[probe->count++] = event;
    probe->trace[probe->count] = 0;
    return probe->count == probe->fail_at ? -2 : 1;
}

static int rich_scroll_view_height(void *context, MMI32 *height)
{
    RichScrollProbe *probe = context;
    *height = probe->height;
    return rich_scroll_trace(probe, 'v');
}

static int rich_scroll_lookup(void *context, int lookup, MMI32 key, MMRichTextScrollLine *line)
{
    RichScrollProbe *probe = context;
    unsigned index;
    CHECK(key >= 0);
    probe->key = key;
    for (index = 1; index < sizeof(rich_scroll_lines) / sizeof(rich_scroll_lines[0]); ++index)
    {
        const MMRichTextScrollLine *next = &rich_scroll_lines[index];
        MMI32 limit = lookup == MM_RICH_SCROLL_BY_INDEX ? next->index :
            lookup == MM_RICH_SCROLL_BY_CHARACTER ? next->character : next->top;
        if (key < limit)
            break;
    }
    *line = rich_scroll_lines[index - 1];
    return rich_scroll_trace(probe, "icy"[lookup]);
}

static int rich_view_scroll_bounds(void *context, MMPixelRect *bounds)
{
    bounds->left = 4;
    bounds->top = 0;
    bounds->right = 68;
    bounds->bottom = 40;
    return rich_scroll_trace(context, 'b');
}

static int rich_view_scroll_maximum(void *context, int axis, MMI32 *maximum)
{
    CHECK(axis == MM_DOC_SCROLL_HORIZONTAL);
    *maximum = 100;
    return rich_scroll_trace(context, 'm');
}

static int rich_view_scroll_ruler(void *context, MMI32 x)
{
    RichScrollProbe *probe = context;
    CHECK(x == 12 - probe->scroll.horizontal);
    probe->ruler_x = x;
    return rich_scroll_trace(probe, 'r');
}

static int rich_view_scroll_length(void *context, MMI32 *length)
{
    *length = 40;
    return rich_scroll_trace(context, 'l');
}

static int rich_view_scroll_bars(void *context)
{
    RichScrollProbe *probe = context;
    probe->scrollbar_values = probe->scroll;
    return rich_scroll_trace(probe, 's');
}

static int rich_view_scroll_redraw(void *context, MMI32 dx, MMI32 dy)
{
    RichScrollProbe *probe = context;
    probe->dx = dx;
    probe->dy = dy;
    return rich_scroll_trace(probe, 'd');
}

static void rich_text_view_scroll(void)
{
    static const MMRichTextViewScrollServices host = {
        rich_view_scroll_bounds, rich_view_scroll_maximum, rich_view_scroll_ruler, rich_view_scroll_length,
        {rich_scroll_view_height, rich_scroll_lookup}, {rich_view_scroll_bars, rich_view_scroll_redraw}
    };
    RichScrollProbe probe;
    unsigned failure;
    for (failure = 0; failure <= 7; ++failure)
    {
        memset(&probe, 0, sizeof(probe));
        probe.viewport.index = 1;
        probe.viewport.character = 5;
        probe.viewport.top = 9;
        probe.scroll.horizontal = 10;
        probe.scroll.vertical = 5;
        probe.fail_at = failure;
        CHECK(mm_rich_text_view_scroll(&probe.viewport, &probe.scroll, MM_DOC_SCROLL_TO_VALUE,
                                        MM_DOC_SCROLL_TO_VALUE, 28, 18, 12, &host, &probe) == (failure ? -2 : 1));
        CHECK(probe.count == (failure ? failure : 7) && !strncmp(probe.trace, "bmrlcsd", probe.count));
        CHECK(probe.scroll.horizontal == (failure && failure <= 2 ? 10 : 28));
        if (!failure || failure > 5)
            CHECK(probe.viewport.index == 3 && probe.viewport.character == 15 && probe.viewport.top == 45 &&
                  probe.scroll.vertical == 15 && probe.scrollbar_values.horizontal == 28 &&
                  probe.scrollbar_values.vertical == 15);
        else
            CHECK(probe.viewport.index == 1 && probe.viewport.character == 5 && probe.viewport.top == 9 &&
                  probe.scroll.vertical == 5);
        if (!failure || failure == 7)
            CHECK(probe.dx == 18 && probe.dy == 36);
    }

    memset(&probe, 0, sizeof(probe));
    probe.scroll.horizontal = 100;
    probe.scroll.vertical = 5;
    CHECK(mm_rich_text_view_scroll(&probe.viewport, &probe.scroll, MM_DOC_SCROLL_TO_VALUE, MM_DOC_SCROLL_NONE,
                                    120, 0, 12, &host, &probe) == 1);
    CHECK(!strcmp(probe.trace, "bmrs") && probe.ruler_x == -88 && probe.scrollbar_values.vertical == 5);

    probe.count = 0;
    CHECK(mm_rich_text_view_scroll(&probe.viewport, &probe.scroll, MM_DOC_SCROLL_NONE, MM_DOC_SCROLL_LINE_UP,
                                    0, 0, 12, &host, &probe) == 1);
    CHECK(!strcmp(probe.trace, "bls") && probe.viewport.index == 0 && probe.scrollbar_values.vertical == 0);
}

static void rich_text_vertical_scroll(void)
{
    static const MMRichTextScrollServices host = {rich_scroll_view_height, rich_scroll_lookup};
    static const struct
    {
        MMI32 action, input, height, value, expected, final_key;
        const char *trace;
    } cases[] = {
        {MM_DOC_SCROLL_LINE_UP, 1, 0, 0, 0, 0, "i"},
        {MM_DOC_SCROLL_LINE_DOWN, 1, 0, 0, 2, 2, "i"},
        {MM_DOC_SCROLL_LINE_DOWN, 6, 0, 0, 6, 7, "i"},
        {MM_DOC_SCROLL_PAGE_DOWN, 0, 44, 0, 1, 1, "vyi"},
        {MM_DOC_SCROLL_PAGE_DOWN, 0, 10, 0, 1, 10, "vy"},
        {MM_DOC_SCROLL_PAGE_DOWN, 1, 15, 0, 2, 2, "vyi"},
        {MM_DOC_SCROLL_PAGE_DOWN, 6, 40, 0, 6, 7, "vyi"},
        {MM_DOC_SCROLL_PAGE_UP, 4, 78, 0, 2, 2, "viyi"},
        {MM_DOC_SCROLL_PAGE_UP, 4, 12, 0, 3, 3, "viyi"},
        {MM_DOC_SCROLL_PAGE_UP, 2, 200, 0, 0, 0, "viy"},
        {MM_DOC_SCROLL_TO_VALUE, 0, 0, 18, 3, 18, "c"},
        {MM_DOC_SCROLL_TO_VALUE, 3, 0, -1, 0, 0, "c"},
        {MM_DOC_SCROLL_TO_VALUE, 0, 0, 400, 6, 39, "c"}
    };
    RichScrollProbe probe = {0};
    MMRichTextScrollLine first;
    MMI32 delta;
    unsigned index;
    for (index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index)
    {
        const MMRichTextScrollLine *expected = &rich_scroll_lines[cases[index].expected];
        MMI32 previous_top;
        probe.count = 0;
        probe.height = cases[index].height;
        first = rich_scroll_lines[cases[index].input];
        previous_top = first.top;
        CHECK(mm_document_scroll_rich_text(&first, cases[index].action, cases[index].value, 40,
                                           &host, &probe, &delta) == 1);
        CHECK(first.index == expected->index && first.character == expected->character && first.top == expected->top);
        CHECK(delta == first.top - previous_top && probe.key == cases[index].final_key);
        CHECK(!strcmp(probe.trace, cases[index].trace));
    }

    probe.count = 0;
    first = rich_scroll_lines[0];
    delta = 17;
    CHECK(!mm_document_scroll_rich_text(&first, MM_DOC_SCROLL_PAGE_UP, 0, 40, &host, &probe, &delta));
    CHECK(!mm_document_scroll_rich_text(&first, MM_DOC_SCROLL_LINE_UP, 0, 40, &host, &probe, &delta));
    CHECK(!mm_document_scroll_rich_text(&first, MM_DOC_SCROLL_TO_VALUE, 0, 0, &host, &probe, &delta));
    CHECK(!mm_document_scroll_rich_text(&first, MM_DOC_SCROLL_NONE, 0, 40, &host, &probe, &delta));
    CHECK(!probe.count && first.index == 0 && delta == 17);

    probe.height = 44;
    probe.fail_at = 3;
    CHECK(mm_document_scroll_rich_text(&first, MM_DOC_SCROLL_PAGE_DOWN, 0, 40, &host, &probe, &delta) == -2);
    CHECK(!strcmp(probe.trace, "vyi") && first.index == 0 && first.character == 0 && first.top == 0 && delta == 17);

    probe.count = 0;
    probe.fail_at = 2;
    probe.height = 64;
    first.top = 0x7ffffffeL;
    CHECK(mm_document_scroll_rich_text(&first, MM_DOC_SCROLL_PAGE_DOWN, 0, 40, &host, &probe, &delta) == -2);
    CHECK(!strcmp(probe.trace, "vy") && probe.key == 0x7fffffffL && first.top == 0x7ffffffeL && delta == 17);
}

static int rich_key_length(void *context, MMI32 *length)
{
    *length = 40;
    return rich_scroll_trace(context, 'n');
}

static int rich_key_step(void *context, MMI32 character, int forward, int word, MMI32 *target)
{
    MMI32 step = word ? 4 : 1;
    *target = forward ? character + step : character - step;
    return rich_scroll_trace(context, word ? 'w' : 's');
}

static int rich_key_offset(void *context, MMI32 first, MMI32 character, MMI32 *offset)
{
    *offset = 4 + (character - first) * 6;
    return rich_scroll_trace(context, 'o');
}

static int rich_key_hit(void *context, const MMRichTextScrollLine *line, MMI32 x, MMI32 *target)
{
    RichScrollProbe *probe = context;
    MMI32 column = x <= 0 ? 0 : x / 6;
    if (column >= line->characters)
        column = line->characters - 1;
    *target = line->character + column;
    probe->key = x;
    return rich_scroll_trace(probe, 'h');
}

static int rich_key_select(void *context, MMI32 anchor, MMI32 focus)
{
    RichScrollProbe *probe = context;
    int status = rich_scroll_trace(probe, 's');
    if (status > 0)
    {
        probe->applied_selection.anchor = anchor;
        probe->applied_selection.focus = focus;
    }
    return status;
}

static int rich_key_reveal(void *context)
{
    return rich_scroll_trace(context, 'r');
}

static void rich_text_keyboard_navigation(void)
{
    static const MMRichTextNavigationServices host = {{rich_scroll_view_height, rich_scroll_lookup},
                                                      rich_key_length, rich_key_step, rich_key_offset, rich_key_hit};
    static const MMTextNavigationEffects effects = {rich_key_select, rich_key_reveal};
    static const struct
    {
        int key, command, shift, cached;
        MMI32 anchor, focus, height, next_anchor, next_focus, expected_x;
        const char *trace;
    } cases[] = {
        {MM_TEXT_KEY_HOME, 0, 0, 1, 17, 17, 0, 15, 15, 24, "c"},
        {MM_TEXT_KEY_END, 0, 0, 1, 17, 17, 0, 21, 21, 24, "cs"},
        {MM_TEXT_KEY_HOME, 1, 1, 1, 9, 17, 0, 9, 0, 24, ""},
        {MM_TEXT_KEY_END, 1, 0, 1, 9, 17, 0, 40, 40, 24, "n"},
        {MM_TEXT_KEY_LEFT, 0, 0, 1, 9, 17, 0, 9, 9, 24, "s"},
        {MM_TEXT_KEY_RIGHT, 0, 0, 1, 17, 9, 0, 17, 17, 24, "s"},
        {MM_TEXT_KEY_RIGHT, 1, 0, 1, 17, 9, 0, 13, 13, 24, "w"},
        {MM_TEXT_KEY_LEFT, 1, 1, 1, 9, 17, 0, 9, 13, 24, "w"},
        {MM_TEXT_KEY_END, 0, 0, 1, 17, 21, 0, 17, 17, 24, "cs"},
        {MM_TEXT_KEY_DOWN, 0, 0, 0, 3, 3, 0, 7, 7, 24, "conih"},
        {MM_TEXT_KEY_DOWN, 0, 1, 1, 3, 7, 0, 3, 11, 24, "cnih"},
        {MM_TEXT_KEY_UP, 0, 1, 1, 3, 11, 0, 3, 7, 24, "cih"},
        {MM_TEXT_KEY_PAGE_DOWN, 0, 0, 0, 3, 3, 44, 7, 7, 24, "convyih"},
        {MM_TEXT_KEY_PAGE_DOWN, 0, 0, 0, 17, 17, 2, 24, 24, 24, "convyih"},
        {MM_TEXT_KEY_PAGE_UP, 0, 0, 0, 23, 23, 78, 10, 10, 14, "covyih"},
        {MM_TEXT_KEY_PAGE_UP, 0, 0, 0, 3, 3, 40, 0, 0, 24, "co"},
        {MM_TEXT_KEY_UP, 0, 0, 0, 0, 0, 0, 0, 0, 6, "co"},
        {MM_TEXT_KEY_DOWN, 0, 0, 0, 35, 35, 0, 40, 40, 13, "con"}
    };
    RichScrollProbe probe = {0};
    MMTextCaretColumn column;
    MMTextSelection selection = {0};
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
    {
        size_t prefix = strlen(cases[i].trace);
        probe.count = 0;
        probe.height = cases[i].height;
        probe.trace[0] = 0;
        selection.anchor = cases[i].anchor;
        selection.focus = cases[i].focus;
        column.valid = cases[i].cached;
        column.x = 24;
        CHECK(mm_text_selection_rich_navigate(&selection, &column, cases[i].key, cases[i].command,
                                              cases[i].shift, 7, &host, &effects, &probe) == 1);
        CHECK(probe.applied_selection.anchor == cases[i].next_anchor &&
              probe.applied_selection.focus == cases[i].next_focus);
        CHECK(column.valid == (cases[i].key >= MM_TEXT_KEY_UP) && column.x == cases[i].expected_x);
        CHECK(!strncmp(probe.trace, cases[i].trace, prefix) && !strcmp(probe.trace + prefix, "sr"));
        if (prefix && probe.trace[prefix - 1] == 'h')
            CHECK(probe.key == column.x - 7);
    }

    selection.anchor = selection.focus = 3;
    for (i = 1; i <= 9; ++i)
    {
        probe.count = 0;
        probe.fail_at = i;
        probe.height = 44;
        column.valid = 0;
        probe.applied_selection.anchor = probe.applied_selection.focus = -1;
        CHECK(mm_text_selection_rich_navigate(&selection, &column, MM_TEXT_KEY_PAGE_DOWN, 0, 0, 7,
                                              &host, &effects, &probe) == -2);
        CHECK(probe.count == i && column.valid == (i > 2));
        CHECK(!strncmp(probe.trace, "convyihsr", i));
        CHECK(probe.applied_selection.anchor == (i == 9 ? 7 : -1) &&
              probe.applied_selection.focus == probe.applied_selection.anchor);
    }
    probe.count = 0;
    CHECK(!mm_text_selection_rich_navigate(&selection, &column, MM_TEXT_KEY_NONE, 0, 0, 7,
                                           &host, &effects, &probe));
    CHECK(!probe.count && column.valid && probe.applied_selection.anchor == 7 && probe.applied_selection.focus == 7);
}

typedef struct RichSelectionProbe
{
    RichScrollProbe lookup;
    MMPixelRect bounds;
    MMDocumentScroll target;
    MMI32 measured[2], measure_override;
    unsigned measurements;
} RichSelectionProbe;

static int rich_selection_lookup(void *context, int lookup, MMI32 key, MMRichTextScrollLine *line)
{
    RichSelectionProbe *probe = context;
    return rich_scroll_lookup(&probe->lookup, lookup, key, line);
}

static int rich_selection_bounds(void *context, MMPixelRect *bounds)
{
    RichSelectionProbe *probe = context;
    *bounds = probe->bounds;
    return rich_scroll_trace(&probe->lookup, 'v');
}

static int rich_selection_measure(void *context, MMI32 line, MMI32 character, MMI32 *offset)
{
    RichSelectionProbe *probe = context;
    CHECK(character >= line && probe->measurements < 2);
    probe->measured[probe->measurements++] = character;
    *offset = probe->measure_override ? probe->measure_override : (character - line) * 10;
    return rich_scroll_trace(&probe->lookup, 'x');
}

static int rich_selection_scroll_apply(void *context, MMI32 horizontal, MMI32 vertical, MMI32 x, MMI32 y)
{
    RichSelectionProbe *probe = context;
    CHECK(horizontal == MM_DOC_SCROLL_TO_VALUE && vertical == MM_DOC_SCROLL_TO_VALUE && probe->measurements == 2);
    probe->target.horizontal = x;
    probe->target.vertical = y;
    return rich_scroll_trace(&probe->lookup, 'a');
}

static void rich_text_show_selection(void)
{
    static const MMRichTextSelectionScrollServices host = {
        rich_selection_lookup, rich_selection_bounds, rich_selection_measure
    };
    static const struct
    {
        MMI32 first, horizontal, width, height, anchor, focus, status, x, character, measured_anchor;
        const char *trace;
    } cases[] = {
        {0, 0, 70, 55, 9, 8, 0, -1, -1, 9, "ccvxx"},
        {2, 0, 70, 55, 3, 6, 1, 0, 0, 3, "ccvxxa"},
        {0, 0, 70, 55, 15, 16, 1, 0, 5, 15, "ccviiixxa"},
        {0, 0, 70, 45, 9, 9, 0, -1, -1, 9, "ccviixx"},
        {0, 0, 70, 12, 0, 23, 1, 0, 22, 23, "ccvixxa"},
        {5, 0, 70, 22, 38, 15, 1, 0, 15, 15, "ccvxxa"},
        {6, 0, 20, 30, 35, 39, 1, 26, 35, 35, "ccvxxa"},
        {6, 20, 20, 30, 39, 35, 1, 6, 35, 39, "ccvxxa"},
        {6, 0, 20, 30, 38, 38, 1, 16, 35, 38, "ccvxxa"},
        {0, 0, 20, 30, 0, 0, 1, -1, 0, 0, "ccvxxa"}
    };
    RichSelectionProbe probe = {0};
    unsigned i;
    probe.bounds.left = 3;
    probe.bounds.top = 7;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
    {
        probe.lookup.count = probe.measurements = 0;
        probe.bounds.right = probe.bounds.left + cases[i].width;
        probe.bounds.bottom = probe.bounds.top + cases[i].height;
        probe.target.horizontal = probe.target.vertical = -1;
        CHECK(mm_document_scroll_rich_selection(&rich_scroll_lines[cases[i].first], cases[i].horizontal,
                                                cases[i].anchor, cases[i].focus, &host, &probe,
                                                rich_selection_scroll_apply) ==
              cases[i].status);
        CHECK(probe.target.horizontal == cases[i].x && probe.target.vertical == cases[i].character);
        CHECK(probe.measurements == 2 && probe.measured[0] == cases[i].focus &&
              probe.measured[1] == cases[i].measured_anchor);
        CHECK(!strcmp(probe.lookup.trace, cases[i].trace));
    }

    probe.bounds.right = 73;
    probe.bounds.bottom = 62;
    probe.target.horizontal = probe.target.vertical = -1;
    probe.lookup.count = probe.measurements = 0;
    probe.lookup.fail_at = 4;
    CHECK(mm_document_scroll_rich_selection(&rich_scroll_lines[0], 0, 15, 16, &host, &probe,
                                            rich_selection_scroll_apply) == -2);
    CHECK(!strcmp(probe.lookup.trace, "ccvi") && probe.target.horizontal == -1 && probe.target.vertical == -1);
    probe.lookup.count = probe.measurements = 0;
    probe.lookup.fail_at = 5;
    CHECK(mm_document_scroll_rich_selection(&rich_scroll_lines[0], 0, 9, 8, &host, &probe,
                                            rich_selection_scroll_apply) == -2);
    CHECK(!strcmp(probe.lookup.trace, "ccvxx") && probe.target.horizontal == -1 && probe.target.vertical == -1);

    probe.lookup.count = probe.measurements = 0;
    probe.lookup.fail_at = 6;
    CHECK(mm_document_scroll_rich_selection(&rich_scroll_lines[2], 0, 3, 6, &host, &probe,
                                            rich_selection_scroll_apply) == -2);
    CHECK(!strcmp(probe.lookup.trace, "ccvxxa") && probe.target.horizontal == 0 && probe.target.vertical == 0);

    probe.lookup.count = probe.measurements = 0;
    probe.lookup.fail_at = 0;
    probe.bounds.left = 0;
    probe.bounds.right = 2;
    probe.measure_override = 0x7fffffffL;
    CHECK(mm_document_scroll_rich_selection(&rich_scroll_lines[6], 0, 35, 35, &host, &probe,
                                            rich_selection_scroll_apply) == 1);
    CHECK(probe.target.horizontal == 0x7fffffffL && probe.target.vertical == 35);
}

typedef struct SelectionPaintProbe
{
    MMTextSelection selection, inverted[2];
    MMU32 now, interval;
    MMI32 mode, from, to;
    unsigned count, inversions, fail_at;
    char trace[8];
} SelectionPaintProbe;

static int selection_paint_trace(SelectionPaintProbe *probe, char event)
{
    CHECK(probe->count < sizeof(probe->trace) - 1);
    probe->trace[probe->count++] = event;
    probe->trace[probe->count] = 0;
    return probe->count == probe->fail_at ? -2 : 1;
}

static int selection_prepare(void *context)
{
    return selection_paint_trace(context, 'p');
}

static int selection_invert(void *context, MMI32 mode)
{
    SelectionPaintProbe *probe = context;
    CHECK(probe->inversions < 2);
    probe->inverted[probe->inversions++] = probe->selection;
    probe->mode = mode;
    return selection_paint_trace(probe, 'i');
}

static int selection_invert_range(void *context, MMI32 from, MMI32 to, MMI32 mode)
{
    SelectionPaintProbe *probe = context;
    CHECK(from == probe->selection.focus);
    probe->from = from;
    probe->to = to;
    probe->mode = mode;
    return selection_paint_trace(probe, 'r');
}

static int selection_now(void *context, MMU32 *now)
{
    SelectionPaintProbe *probe = context;
    *now = probe->now;
    return selection_paint_trace(probe, 't');
}

static int selection_interval(void *context, MMU32 *interval)
{
    SelectionPaintProbe *probe = context;
    *interval = probe->interval;
    return selection_paint_trace(probe, 'b');
}

static void text_selection_paint(void)
{
    static const MMTextSelectionServices host = {
        selection_prepare, selection_invert, selection_invert_range, selection_now, selection_interval
    };
    SelectionPaintProbe probe = {0};
    MMTextSelection *selection = &probe.selection;
    selection->timestamp = 17;
    CHECK(mm_text_selection_will_change(selection, -2, 20, 10));
    CHECK(mm_text_selection_update(selection, -2, 20, 10, MM_GRAPHICS_DAMAGE_DRAW, 0, &host, &probe) == 1);
    CHECK(selection->anchor == 0 && selection->focus == 10 && !selection->timestamp && !probe.count);
    CHECK(!mm_text_selection_will_change(selection, -5, 22, 10));
    CHECK(!mm_text_selection_update(selection, -5, 22, 10, MM_GRAPHICS_DAMAGE_DRAW, 0, &host, &probe));
    CHECK(!probe.count);

    probe.now = 101;
    CHECK(mm_text_selection_idle(selection, 1, MM_GRAPHICS_DAMAGE_DEFAULT, 0, &host, &probe) == 1);
    CHECK(selection->visible && selection->timestamp == 101 && !probe.inverted[0].visible);
    CHECK(!strcmp(probe.trace, "pit") && probe.mode == MM_GRAPHICS_DAMAGE_DRAW);
    probe.count = probe.inversions = 0;
    CHECK(!mm_text_selection_idle(selection, 1, MM_GRAPHICS_DAMAGE_DEFAULT, 0, &host, &probe));
    CHECK(!probe.count);
    CHECK(mm_text_selection_update(selection, 0, 7, 10, MM_GRAPHICS_DAMAGE_DRAW, 1, &host, &probe) == 1);
    CHECK(!strcmp(probe.trace, "pr") && probe.mode == MM_GRAPHICS_DAMAGE_MARK);
    CHECK(probe.from == 10 && probe.to == 7 && selection->focus == 7 && selection->timestamp == 101);

    probe.count = probe.inversions = 0;
    probe.now = 120;
    CHECK(mm_text_selection_update(selection, 7, 7, 10, MM_GRAPHICS_DAMAGE_SYSTEM, 1, &host, &probe) == 1);
    CHECK(!strcmp(probe.trace, "piit") && probe.mode == MM_GRAPHICS_DAMAGE_SYSTEM);
    CHECK(probe.inverted[0].anchor == 0 && probe.inverted[0].focus == 7);
    CHECK(probe.inverted[1].anchor == 7 && probe.inverted[1].focus == 7 && probe.inverted[1].timestamp == 101);
    CHECK(selection->timestamp == 120);

    probe.count = probe.inversions = 0;
    probe.interval = 20;
    probe.now = 140;
    CHECK(!mm_text_selection_idle(selection, 1, MM_GRAPHICS_DAMAGE_DEFAULT, 0, &host, &probe));
    CHECK(selection->visible && !strcmp(probe.trace, "bt"));
    probe.count = 0;
    selection->timestamp = 0xfffffff0UL;
    probe.now = 8;
    CHECK(mm_text_selection_idle(selection, 1, MM_GRAPHICS_DAMAGE_DEFAULT, 0, &host, &probe) == 1);
    CHECK(!selection->visible && selection->timestamp == 8 && !strcmp(probe.trace, "btpit"));

    probe.count = probe.inversions = 0;
    CHECK(mm_text_selection_visibility(selection, 1, MM_GRAPHICS_DAMAGE_DRAW, 0, 0, &host, &probe) == 1);
    probe.count = probe.inversions = 0;
    CHECK(mm_text_selection_idle(selection, 0, MM_GRAPHICS_DAMAGE_DEFAULT, 1, &host, &probe) == 1);
    CHECK(!selection->visible && probe.mode == MM_GRAPHICS_DAMAGE_DEFAULT && !strcmp(probe.trace, "pit"));
    probe.count = probe.inversions = 0;
    CHECK(mm_text_selection_visibility(selection, 1, MM_GRAPHICS_DAMAGE_DRAW, 0, 0, &host, &probe) == 1);
    probe.count = probe.inversions = 0;
    CHECK(mm_text_selection_visibility(selection, 0, MM_GRAPHICS_DAMAGE_DRAW, 0, 1, &host, &probe) == 1);
    CHECK(!selection->visible && !selection->timestamp && !strcmp(probe.trace, "pit"));

    probe.count = probe.inversions = 0;
    CHECK(mm_text_selection_idle(selection, 1, MM_GRAPHICS_DAMAGE_DEFAULT, 0, &host, &probe) == 1);
    probe.count = probe.inversions = 0;
    probe.fail_at = 2;
    CHECK(mm_text_selection_update(selection, 1, 3, 10, MM_GRAPHICS_DAMAGE_DRAW, 0, &host, &probe) == -2);
    CHECK(selection->anchor == 7 && selection->focus == 7 && !strcmp(probe.trace, "pi"));
    probe.count = probe.inversions = 0;
    probe.fail_at = 3;
    CHECK(mm_text_selection_update(selection, 1, 3, 10, MM_GRAPHICS_DAMAGE_DRAW, 0, &host, &probe) == -2);
    CHECK(selection->anchor == 1 && selection->focus == 3 && selection->timestamp == 8 && !strcmp(probe.trace, "pii"));
}

static void text_selection_idle_command(void)
{
    static const MMTextSelectionServices host = {
        selection_prepare, selection_invert, selection_invert_range, selection_now, selection_interval
    };
    SelectionPaintProbe probe = {0};
    MMI32 active = 7;
    probe.selection.anchor = probe.selection.focus = 5;
    probe.selection.visible = 1;
    probe.selection.timestamp = 100;
    probe.interval = 20;
    probe.now = 121;

    CHECK(mm_text_selection_idle_command(&probe.selection, &active, 8, 8, MM_GRAPHICS_DAMAGE_MARK, 0,
                                         &host, &probe) == 0);
    CHECK(!active && !probe.count && probe.selection.visible && probe.selection.timestamp == 100);

    active = 7;
    probe.now = 120;
    CHECK(mm_text_selection_idle_command(&probe.selection, &active, 6, 8, MM_GRAPHICS_DAMAGE_MARK, 0,
                                         &host, &probe) == 0);
    CHECK(!active && !strcmp(probe.trace, "bt") && probe.selection.visible && probe.selection.timestamp == 100);

    active = 7;
    probe.count = 0;
    probe.now = 121;
    CHECK(mm_text_selection_idle_command(&probe.selection, &active, 6, 8, MM_GRAPHICS_DAMAGE_DEFAULT, 1,
                                         &host, &probe) == 1);
    CHECK(!active && !strcmp(probe.trace, "btpit") && !probe.selection.visible && probe.selection.timestamp == 121);
    CHECK(probe.mode == MM_GRAPHICS_DAMAGE_MARK);

    active = 0;
    probe.count = probe.inversions = 0;
    probe.selection.visible = 1;
    CHECK(mm_text_selection_idle_command(&probe.selection, &active, 6, 8, MM_GRAPHICS_DAMAGE_DEFAULT, 1,
                                         &host, &probe) == 1);
    CHECK(!strcmp(probe.trace, "pit") && !probe.selection.visible && probe.mode == MM_GRAPHICS_DAMAGE_DEFAULT);

    active = 9;
    probe.count = 0;
    probe.fail_at = 1;
    CHECK(mm_text_selection_idle_command(&probe.selection, &active, 6, 8, MM_GRAPHICS_DAMAGE_MARK, 0,
                                         &host, &probe) == -2);
    CHECK(active == 9 && !strcmp(probe.trace, "b") && !probe.selection.visible && probe.selection.timestamp == 121);
}

typedef struct TextActivationProbe
{
    int active, calls, fail_at, hidden;
    MMI32 mode;
} TextActivationProbe;

static int text_activate_parent(void *context, int active)
{
    TextActivationProbe *probe = context;
    if (++probe->calls == probe->fail_at)
        return -2;
    probe->active = active;
    return 1;
}

static int text_activate_hide(void *context, MMI32 mode)
{
    TextActivationProbe *probe = context;
    CHECK(!probe->active);
    if (++probe->calls == probe->fail_at)
        return -3;
    ++probe->hidden;
    probe->mode = mode;
    return 1;
}

static void text_view_activation(void)
{
    static const MMTextViewActivationServices host = {text_activate_parent, text_activate_hide};
    TextActivationProbe probe = {0};
    CHECK(mm_text_view_activate(5, MM_GRAPHICS_DAMAGE_SYSTEM, &host, &probe) == 1);
    CHECK(probe.calls == 1 && probe.active == 1 && !probe.hidden);
    CHECK(mm_text_view_activate(0, MM_GRAPHICS_DAMAGE_SYSTEM, &host, &probe) == 1);
    CHECK(probe.calls == 3 && !probe.active && probe.hidden == 1 && probe.mode == MM_GRAPHICS_DAMAGE_SYSTEM);
    CHECK(mm_text_view_activate(0, MM_GRAPHICS_DAMAGE_MARK, &host, &probe) == 1);
    CHECK(probe.calls == 5 && !probe.active && probe.hidden == 2 && probe.mode == MM_GRAPHICS_DAMAGE_MARK);

    probe.fail_at = 6;
    CHECK(mm_text_view_activate(0, MM_GRAPHICS_DAMAGE_SYSTEM, &host, &probe) == -2);
    CHECK(probe.calls == 6 && probe.hidden == 2);
    probe.active = 1;
    probe.fail_at = 8;
    CHECK(mm_text_view_activate(0, MM_GRAPHICS_DAMAGE_SYSTEM, &host, &probe) == -3);
    CHECK(probe.calls == 8 && !probe.active && probe.hidden == 2);
}

typedef struct RichEditViewProbe
{
    MMTextSelection selection;
    MMI32 maximum, tab_character;
    int ruler, attach_on_reflow, fail_at, used, style_valid, skip_apply;
    char trace[8];
} RichEditViewProbe;

static int rich_edit_trace(RichEditViewProbe *probe, char event)
{
    CHECK(probe->used + 1 < (int)sizeof(probe->trace));
    probe->trace[probe->used++] = event;
    probe->trace[probe->used] = 0;
    return probe->used == probe->fail_at ? -2 : 1;
}

static int rich_edit_select(void *context, MMI32 anchor, MMI32 focus)
{
    RichEditViewProbe *probe = context;
    int status = rich_edit_trace(probe, 's');
    CHECK(anchor == 16 && focus == 7);
    if (status > 0)
    {
        probe->selection.anchor = anchor > probe->maximum ? probe->maximum : anchor;
        probe->selection.focus = focus > probe->maximum ? probe->maximum : focus;
    }
    return status;
}

static int rich_edit_reflow(void *context, MMI32 first, MMI32 inserted, MMI32 deleted)
{
    RichEditViewProbe *probe = context;
    int status = rich_edit_trace(probe, 'r');
    CHECK(first == 5 && inserted == 2 && deleted == 4);
    if (status > 0 && probe->attach_on_reflow)
    {
        probe->ruler = 1;
        probe->selection.focus = 4;
    }
    return status;
}

static int rich_edit_has_ruler(void *context)
{
    RichEditViewProbe *probe = context;
    int status = rich_edit_trace(probe, 'p');
    return status > 0 ? probe->ruler : status;
}

static int rich_edit_tab(void *context, MMI32 character)
{
    RichEditViewProbe *probe = context;
    probe->tab_character = character;
    return rich_edit_trace(probe, 't');
}

static int rich_edit_width(void *context)
{
    return rich_edit_trace(context, 'w');
}

static int rich_selection_apply(void *context, MMI32 anchor, MMI32 focus, MMI32 mode)
{
    RichEditViewProbe *probe = context;
    int status = rich_edit_trace(probe, 's');
    CHECK(!probe->style_valid && anchor == 20 && focus == -3 && mode == MM_GRAPHICS_DAMAGE_MARK);
    if (status < 0)
        return status;
    if (probe->skip_apply)
        return 0;
    return mm_text_selection_update(&probe->selection, anchor, focus, probe->maximum, mode, 0, 0, 0);
}

static void rich_selection_update(void)
{
    static const MMRichTextSelectionUpdateServices services = {
        rich_selection_apply, {rich_edit_has_ruler, rich_edit_tab, rich_edit_width}
    };
    RichEditViewProbe probe;
    int failure, status;

    for (failure = 0; failure <= 3; ++failure)
    {
        memset(&probe, 0, sizeof(probe));
        probe.selection.anchor = 4;
        probe.selection.focus = 7;
        probe.maximum = 10;
        probe.tab_character = -1;
        probe.ruler = 1;
        probe.style_valid = 1;
        probe.fail_at = failure;
        status = mm_rich_text_selection_update(&probe.selection, &probe.style_valid, 20, -3, probe.maximum,
                                                MM_GRAPHICS_DAMAGE_MARK, &services, &probe);
        CHECK(status == (failure ? -2 : 1));
        CHECK(!probe.style_valid && probe.used == (failure ? failure : 3));
        CHECK(!strncmp(probe.trace, "spt", probe.used));
        if (failure != 1)
            CHECK(probe.selection.anchor == 10 && probe.selection.focus == 0);
        CHECK(probe.tab_character == (failure == 1 || failure == 2 ? -1 : 0));
    }

    probe.used = 0;
    probe.fail_at = 0;
    probe.style_valid = 1;
    CHECK(mm_rich_text_selection_update(&probe.selection, &probe.style_valid, 22, -4, probe.maximum,
                                        MM_GRAPHICS_DAMAGE_MARK, &services, &probe) == 0);
    CHECK(probe.selection.anchor == 10 && probe.selection.focus == 0 && probe.style_valid && !probe.used);

    probe.selection.anchor = 4;
    probe.selection.focus = 7;
    probe.skip_apply = 1;
    CHECK(mm_rich_text_selection_update(&probe.selection, &probe.style_valid, 20, -3, probe.maximum,
                                        MM_GRAPHICS_DAMAGE_MARK, &services, &probe) == 1);
    CHECK(!probe.style_valid && !strcmp(probe.trace, "spt") && probe.tab_character == 4);
    CHECK(probe.selection.anchor == 4 && probe.selection.focus == 7);
}

static void rich_edit_view(void)
{
    static const MMRichTextViewEditServices services = {
        rich_edit_select, rich_edit_reflow, {rich_edit_has_ruler, rich_edit_tab, rich_edit_width}};
    RichEditViewProbe probe;
    int failure;
    for (failure = 0; failure <= 5; ++failure)
    {
        memset(&probe, 0, sizeof(probe));
        probe.selection.anchor = 18;
        probe.selection.focus = 8;
        probe.maximum = 6;
        probe.ruler = 1;
        probe.fail_at = failure;
        CHECK(mm_rich_text_view_after_edit(&probe.selection, 5, 2, 4, &services, &probe) == (failure ? -2 : 1));
        CHECK(probe.used == (failure ? failure : 5) && !strncmp(probe.trace, "srptw", probe.used));
        if (failure != 1)
            CHECK(probe.selection.anchor == 6 && probe.selection.focus == 6);
        if (!failure || failure >= 4)
            CHECK(probe.tab_character == 6);
    }

    memset(&probe, 0, sizeof(probe));
    probe.selection.anchor = 6;
    probe.selection.focus = 5;
    CHECK(mm_rich_text_view_after_edit(&probe.selection, 5, 2, 4, &services, &probe) == 1);
    CHECK(!strcmp(probe.trace, "rp"));

    probe.used = 0;
    probe.attach_on_reflow = 1;
    CHECK(mm_rich_text_view_after_edit(&probe.selection, 5, 2, 4, &services, &probe) == 1);
    CHECK(!strcmp(probe.trace, "rptw") && probe.tab_character == 4);

    probe.used = 0;
    CHECK(mm_text_selection_refresh_ruler(&probe.selection, 0, &services.ruler, &probe) == 1);
    CHECK(!strcmp(probe.trace, "pt") && probe.tab_character == 4);
}

typedef struct PointerSelectionProbe
{
    MMTextSelection selection;
    MMI32 x, y, target;
    int horizontal, vertical, closest, hit_status;
    unsigned count;
    char trace[12];
} PointerSelectionProbe;

static int pointer_selection_trace(PointerSelectionProbe *probe, char event)
{
    CHECK(probe->count + 1 < sizeof(probe->trace));
    probe->trace[probe->count++] = event;
    probe->trace[probe->count] = 0;
    return 1;
}

static int pointer_selection_capture(void *context, int begin)
{
    return pointer_selection_trace(context, begin ? 'b' : 'e');
}

static int pointer_selection_bounds(void *context, MMPixelRect *bounds)
{
    bounds->left = 2;
    bounds->top = 3;
    bounds->right = 20;
    bounds->bottom = 30;
    return pointer_selection_trace(context, 'v');
}

static int pointer_selection_scroll(void *context, int horizontal, int vertical)
{
    PointerSelectionProbe *probe = context;
    probe->horizontal = horizontal;
    probe->vertical = vertical;
    return pointer_selection_trace(probe, 's');
}

static int pointer_selection_hit(void *context, MMI32 x, MMI32 y, int closest, MMI32 *target)
{
    PointerSelectionProbe *probe = context;
    probe->x = x;
    probe->y = y;
    probe->closest = closest;
    *target = probe->target;
    pointer_selection_trace(probe, 'h');
    return probe->hit_status;
}

static int pointer_selection_word(void *context, MMI32 from, int forward, MMI32 *target)
{
    *target = forward ? (from / 5 + 1) * 5 : (from - 1) / 5 * 5;
    return pointer_selection_trace(context, forward ? '+' : '-');
}

static int pointer_selection_set(void *context, MMI32 anchor, MMI32 focus)
{
    PointerSelectionProbe *probe = context;
    probe->selection.anchor = anchor;
    probe->selection.focus = focus;
    return pointer_selection_trace(probe, 't');
}

static int pointer_selection_show(void *context) { return pointer_selection_trace(context, 'o'); }
static int pointer_selection_reveal(void *context) { return pointer_selection_trace(context, 'r'); }

static void text_selection_pointer(void)
{
    MMTextPointerServices host = {pointer_selection_capture, pointer_selection_bounds, pointer_selection_scroll,
        pointer_selection_hit, pointer_selection_word, pointer_selection_set, pointer_selection_show, NULL};
    PointerSelectionProbe probe = {0};
    MMTextSelection *selection = &probe.selection;
    MMTextPointerEvent event = {4, 6, 2, 1, 0, 1};
    MMTextCaretColumn column = {42, 1};
    int word = 0;
    probe.target = 13;
    probe.hit_status = 1;
    CHECK(mm_text_selection_pointer(&event, selection, &word, &column, &host, &probe) == 1);
    CHECK(word && !probe.closest && !column.valid && selection->anchor == 10 && selection->focus == 15);
    CHECK(!strcmp(probe.trace, "bvh-+to"));

    probe.count = 0;
    probe.target = 4;
    event.x = 1;
    event.y = 30;
    event.down = 0;
    CHECK(mm_text_selection_pointer(&event, selection, &word, &column, &host, &probe) == 1);
    CHECK(!strcmp(probe.trace, "vsh-to") && probe.x == 2 && probe.y == 29);
    CHECK(probe.horizontal == MM_DOC_SCROLL_LINE_UP && probe.vertical == MM_DOC_SCROLL_LINE_DOWN);
    CHECK(selection->anchor == 10 && selection->focus == 0);

    probe.count = 0;
    probe.target = 10;
    event.x = 20;
    event.y = 2;
    event.held = 0;
    CHECK(mm_text_selection_pointer(&event, selection, &word, &column, &host, &probe) == 1);
    CHECK(!strcmp(probe.trace, "vsh+toe") && probe.x == 19 && probe.y == 3);
    CHECK(probe.horizontal == MM_DOC_SCROLL_LINE_DOWN && probe.vertical == MM_DOC_SCROLL_LINE_UP);
    CHECK(selection->anchor == 10 && selection->focus == 15);

    probe.count = 0;
    probe.target = 3;
    event.x = 4;
    event.y = 6;
    event.down = event.shift = 1;
    CHECK(mm_text_selection_pointer(&event, selection, &word, &column, &host, &probe) == 1);
    CHECK(!word && probe.closest && selection->anchor == 10 && selection->focus == 3);
    CHECK(!strcmp(probe.trace, "bvhtoe"));

    probe.count = 0;
    column.valid = 1;
    probe.hit_status = 0;
    CHECK(mm_text_selection_pointer(&event, selection, &word, &column, &host, &probe) == 1);
    CHECK(!strcmp(probe.trace, "bvhoe") && column.valid && selection->focus == 3);
    probe.count = 0;
    probe.hit_status = -2;
    CHECK(mm_text_selection_pointer(&event, selection, &word, &column, &host, &probe) == -2);
    CHECK(!strcmp(probe.trace, "bvh") && selection->focus == 3);

    probe.count = 0;
    probe.hit_status = 1;
    event.shift = 0;
    host.step_word = NULL;
    host.reveal = pointer_selection_reveal;
    CHECK(mm_text_selection_pointer(&event, selection, NULL, NULL, &host, &probe) == 1);
    CHECK(!strcmp(probe.trace, "bvhtore") && probe.closest && selection->anchor == 3 && selection->focus == 3);
}

typedef struct SelectionLayoutProbe
{
    MMPixelRect clip;
    MMTextSelectionEdge edges[6];
    MMPixelRect painted[3];
    MMI32 measured[2], run_lengths[2];
    int paint_modes[3];
    unsigned count, measurements, paints, fail_at;
    char trace[9];
} SelectionLayoutProbe;

static int layout_trace(SelectionLayoutProbe *probe, char event)
{
    CHECK(probe->count + 1 < sizeof(probe->trace));
    probe->trace[probe->count++] = event;
    probe->trace[probe->count] = 0;
    return probe->count == probe->fail_at ? -2 : 1;
}

static int layout_bounds(void *context, MMPixelRect *clip)
{
    SelectionLayoutProbe *probe = context;
    *clip = probe->clip;
    return layout_trace(probe, 'b');
}

static int layout_rich_measure(void *context, MMI32 at, MMTextSelectionEdge *edge)
{
    SelectionLayoutProbe *probe = context;
    CHECK(at >= 0 && at < 6 && probe->measurements < 2);
    probe->measured[probe->measurements++] = at;
    *edge = probe->edges[at];
    return layout_trace(probe, 'm');
}

static int layout_width(void *context, MMI32 *width)
{
    *width = 27;
    return layout_trace(context, 'w');
}

static int layout_byte_font(void *context)
{
    return layout_trace(context, 'f');
}

static int layout_byte_measure(void *context, void *text, MMI32 count, MMI32 *width)
{
    SelectionLayoutProbe *probe = context;
    const unsigned short *units = text;
    CHECK(probe->measurements < 2 && count > 0);
    probe->measured[probe->measurements] = units[0];
    probe->run_lengths[probe->measurements++] = count;
    *width = 7 * count;
    return layout_trace(probe, 'm');
}

static int selection_paint(SelectionLayoutProbe *probe, const MMPixelRect *rect, int mode, char action)
{
    CHECK(probe->paints < 3);
    probe->paint_modes[probe->paints] = mode;
    probe->painted[probe->paints++] = *rect;
    return layout_trace(probe, action);
}

static int selection_invert_caret(void *context, const MMPixelRect *rect)
{
    return selection_paint(context, rect, MM_GRAPHICS_DAMAGE_DRAW, 'c');
}

static int selection_highlight_range(void *context, const MMPixelRect *rect)
{
    return selection_paint(context, rect, MM_GRAPHICS_DAMAGE_DRAW, 'h');
}

static int selection_invalidate(void *context, const MMPixelRect *rect, int mode)
{
    return selection_paint(context, rect, mode, 'i');
}

static const MMTextSelectionPaintServices selection_paint_services = {
    selection_invert_caret, selection_highlight_range, selection_invalidate};

static void selection_piece_reference(void *context, void *file)
{
    (void)context;
    (void)file;
}

static void rich_selection_rects(void)
{
    static const MMRichTextSelectionLayout host = {layout_bounds, layout_rich_measure, layout_width};
    static const MMPixelRect expected[] = {{7, 3, 23, 10}, {0, 10, 23, 40}, {0, 40, 30, 45}};
    static const MMPixelRect same_line = {7, 3, 15, 10};
    static const MMPixelRect caret = {0, 10, 1, 22};
    static const MMPixelRect extreme = {0x7ffffffeL, 10, 0x7fffffffL, 22};
    SelectionLayoutProbe probe = {0};
    MMTextSelectionRects result;
    probe.clip.right = 50;
    probe.clip.top = 3;
    probe.clip.bottom = 45;
    probe.edges[0].x = 7;
    probe.edges[0].top = -2;
    probe.edges[0].bottom = 10;
    probe.edges[1] = probe.edges[0];
    probe.edges[1].x = 15;
    probe.edges[2].top = 10;
    probe.edges[2].bottom = 22;
    probe.edges[3].x = 30;
    probe.edges[3].top = 40;
    probe.edges[3].bottom = 54;
    probe.edges[4].top = 45;
    probe.edges[4].bottom = 60;
    probe.edges[5].top = 60;
    probe.edges[5].bottom = 70;

    CHECK(mm_text_selection_rich_rects(3, 0, 1, -4, &host, &probe, &result) == 1);
    CHECK(result.count == 3 && !result.caret && !memcmp(result.rect, expected, sizeof(expected)));
    CHECK(probe.measured[0] == 0 && probe.measured[1] == 3 && !strcmp(probe.trace, "mmbw"));
    probe.count = probe.measurements = 0;
    CHECK(mm_text_selection_rich_rects(0, 1, 0, -4, &host, &probe, &result) == 1);
    CHECK(result.count == 1 && !result.caret && !memcmp(result.rect, &same_line, sizeof(same_line)));
    CHECK(!strcmp(probe.trace, "mmb"));
    probe.count = probe.measurements = 0;
    CHECK(mm_text_selection_rich_rects(2, 2, 1, -4, &host, &probe, &result) == 1);
    CHECK(result.count == 1 && result.caret && !memcmp(result.rect, &caret, sizeof(caret)));
    CHECK(!strcmp(probe.trace, "bm"));

    probe.count = probe.measurements = 0;
    CHECK(mm_text_selection_rich_rects(2, 2, 0, -4, &host, &probe, &result) == 1);
    CHECK(result.count == 0 && !result.caret && !probe.count);
    CHECK(mm_text_selection_rich_rects(4, 5, 1, -4, &host, &probe, &result) == 1);
    CHECK(!result.count && !strcmp(probe.trace, "mmb"));

    probe.count = probe.measurements = 0;
    probe.fail_at = 4;
    result.count = 99;
    CHECK(mm_text_selection_rich_rects(0, 3, 0, -4, &host, &probe, &result) == -2);
    CHECK(result.count == 99 && !strcmp(probe.trace, "mmbw"));

    probe.count = probe.measurements = 0;
    CHECK(mm_text_selection_rich_paint(0, 3, 0, -4, MM_GRAPHICS_DAMAGE_DRAW,
                                      &host, &selection_paint_services, &probe) == -2);
    CHECK(!probe.paints && !strcmp(probe.trace, "mmbw"));
    probe.count = probe.measurements = probe.fail_at = 0;
    CHECK(mm_text_selection_rich_paint(3, 0, 1, -4, MM_GRAPHICS_DAMAGE_DRAW,
                                      &host, &selection_paint_services, &probe) == 1);
    CHECK(probe.paints == 3 && !strcmp(probe.trace, "mmbwhhh") && !memcmp(probe.painted, expected, sizeof(expected)));
    probe.count = probe.measurements = probe.paints = 0;
    probe.fail_at = 6;
    CHECK(mm_text_selection_rich_paint(3, 0, 1, -4, MM_GRAPHICS_DAMAGE_MARK,
                                      &host, &selection_paint_services, &probe) == -2);
    CHECK(probe.paints == 2 && !strcmp(probe.trace, "mmbwii"));
    CHECK(probe.paint_modes[0] == MM_GRAPHICS_DAMAGE_MARK && probe.paint_modes[1] == MM_GRAPHICS_DAMAGE_MARK);
    CHECK(!memcmp(probe.painted, expected, 2 * sizeof(*expected)));
    probe.count = probe.measurements = probe.paints = probe.fail_at = 0;
    CHECK(mm_text_selection_rich_paint(2, 2, 1, -4, MM_GRAPHICS_DAMAGE_DRAW,
                                      &host, &selection_paint_services, &probe) == 1);
    CHECK(probe.paints == 1 && !strcmp(probe.trace, "bmc") && !memcmp(probe.painted, &caret, sizeof(caret)));

    probe.count = probe.measurements = probe.fail_at = 0;
    probe.clip.right = probe.edges[2].x = 0x7fffffffL;
    CHECK(mm_text_selection_rich_rects(2, 2, 1, -4, &host, &probe, &result) == 1);
    CHECK(result.count == 1 && !memcmp(result.rect, &extreme, sizeof(extreme)));
}

static void byte_selection_rects(void)
{
    static const MMPieceFiles files = {NULL, selection_piece_reference, selection_piece_reference, NULL, NULL, NULL, NULL};
    static const char contents[] = "a\tb\rcde\rfgh\rijk";
    static const MMPixelRect expected[] = {{10, 2, 35, 10}, {3, 10, 35, 20}, {3, 20, 17, 26}};
    static const MMPixelRect above[] = {{3, 2, 35, 10}, {3, 10, 10, 20}};
    static const MMPixelRect caret = {9, 2, 11, 10};
    static const MMPixelRect tab_caret = {26, 2, 28, 10};
    static const MMPixelRect missing_tab_caret = {2, 2, 4, 10};
    unsigned short characters[MM_BYTE_TEXT_CACHE_BYTES];
    char long_row[MM_BYTE_TEXT_CACHE_BYTES + 13];
    MMByteTextView text;
    MMPieceTable pieces;
    MMFilePiece unreadable = {NULL, 0, 2048};
    SelectionLayoutProbe probe = {0};
    MMByteTextMetrics metrics = {NULL, 3, 24, 2, layout_byte_font, layout_byte_measure};
    MMByteTextSelectionLayout layout = {NULL, NULL, NULL, layout_bounds, 3, 10};
    MMTextSelectionRects result;
    metrics.context = &probe;
    layout.pieces = &pieces;
    layout.characters = characters;
    layout.metrics = &metrics;
    probe.clip.top = 2;
    probe.clip.right = 35;
    probe.clip.bottom = 26;
    CHECK(mm_piece_table_init(&pieces, NULL, &files, 1) == MM_DATA_OK);
    CHECK(mm_piece_table_replace(&pieces, 0, 0, contents, sizeof(contents) - 1) == MM_DATA_OK);
    CHECK(mm_byte_text_init(&text, NULL, 1));
    CHECK(mm_byte_text_reformat(&text, &pieces, 0, 3) && text.lines.count == 4);

    CHECK(mm_text_selection_byte_rects(&text, 10, 1, 0, &layout, &probe, &result) == 1);
    CHECK(result.count == 3 && !result.caret && !memcmp(result.rect, expected, sizeof(expected)));
    CHECK(probe.measured[0] == 'a' && probe.measured[1] == 'f' && !strcmp(probe.trace, "bfmfm"));
    CHECK(probe.run_lengths[0] == 1 && probe.run_lengths[1] == 2);
    probe.count = probe.measurements = 0;
    CHECK(mm_text_selection_byte_rects(&text, 1, 1, 1, &layout, &probe, &result) == 1);
    CHECK(result.count == 1 && result.caret && !memcmp(result.rect, &caret, sizeof(caret)));
    CHECK(!strcmp(probe.trace, "fmb"));

    probe.count = probe.measurements = 0;
    CHECK(mm_text_selection_byte_paint(&text, 10, 1, 0, 0, &layout, &selection_paint_services, &probe) == 1);
    CHECK(probe.paints == 3 && !strcmp(probe.trace, "bfmfmiii") && !memcmp(probe.painted, expected, sizeof(expected)));
    CHECK(probe.paint_modes[0] == MM_GRAPHICS_DAMAGE_DEFAULT && probe.paint_modes[1] == MM_GRAPHICS_DAMAGE_DEFAULT &&
          probe.paint_modes[2] == MM_GRAPHICS_DAMAGE_DEFAULT);
    probe.count = probe.measurements = probe.paints = 0;
    CHECK(mm_text_selection_byte_paint(&text, 1, 1, 1, 0, &layout, &selection_paint_services, &probe) == 1);
    CHECK(probe.paints == 1 && !strcmp(probe.trace, "fmbi") && !memcmp(probe.painted, &caret, sizeof(caret)));
    CHECK(probe.paint_modes[0] == MM_GRAPHICS_DAMAGE_MARK);
    probe.count = probe.measurements = probe.paints = 0;
    CHECK(mm_text_selection_byte_paint(&text, 1, 1, 1, 1, &layout, &selection_paint_services, &probe) == 1);
    CHECK(probe.paints == 1 && !strcmp(probe.trace, "fmbc") && !memcmp(probe.painted, &caret, sizeof(caret)));
    probe.count = probe.measurements = probe.paints = 0;
    CHECK(mm_text_selection_byte_paint(&text, 12, 12, 1, 1, &layout, &selection_paint_services, &probe) == 1);
    CHECK(!probe.paints && !probe.count);

    probe.count = probe.measurements = 0;
    CHECK(mm_text_selection_byte_rects(&text, 2, 2, 1, &layout, &probe, &result) == 1);
    CHECK(result.count == 1 && result.caret && !memcmp(result.rect, &tab_caret, sizeof(tab_caret)));
    metrics.tab_width = 0;
    probe.count = probe.measurements = 0;
    CHECK(mm_text_selection_byte_rects(&text, 2, 2, 1, &layout, &probe, &result) == 1);
    CHECK(result.count == 1 && result.caret && !memcmp(result.rect, &missing_tab_caret, sizeof(missing_tab_caret)));
    metrics.tab_width = 24;

    probe.count = probe.measurements = 0;
    probe.fail_at = 3;
    result.count = 99;
    CHECK(mm_text_selection_byte_rects(&text, 10, 1, 0, &layout, &probe, &result) == -2);
    CHECK(result.count == 99 && !strcmp(probe.trace, "bfm"));
    probe.fail_at = 0;

    probe.count = probe.measurements = 0;
    CHECK(mm_text_selection_byte_rects(&text, 12, 15, 1, &layout, &probe, &result) == 1);
    CHECK(result.count == 0 && !probe.count);
    CHECK(mm_text_selection_byte_rects(&text, 12, 12, 1, &layout, &probe, &result) == 1);
    CHECK(result.count == 0 && !probe.count);

    CHECK(mm_array_delete(&text.lines, 0, 1) == MM_STORAGE_OK);
    CHECK(mm_text_selection_byte_rects(&text, 0, 9, 0, &layout, &probe, &result) == 1);
    CHECK(result.count == 2 && !memcmp(result.rect, above, sizeof(above)));
    CHECK(probe.measurements == 1 && probe.measured[0] == 'f' && !strcmp(probe.trace, "bfm"));

    memset(long_row, 'z', sizeof(long_row));
    CHECK(mm_piece_table_replace(&pieces, 0, pieces.length, long_row, sizeof(long_row)) == MM_DATA_OK);
    mm_byte_text_set_first_line(&text, 0);
    mm_byte_text_invalidate(&text, 0, sizeof(long_row), sizeof(contents) - 1);
    CHECK(mm_byte_text_reformat(&text, &pieces, 0, 3) && text.lines.count == 1);
    probe.count = probe.measurements = 0;
    probe.clip.right = 4000;
    CHECK(mm_text_selection_byte_rects(&text, sizeof(long_row), sizeof(long_row), 1, &layout, &probe, &result) == 1);
    CHECK(result.count == 1 && result.rect[0].left == 2 + 7 * MM_BYTE_TEXT_CACHE_BYTES);
    CHECK(probe.measurements == 1 && probe.run_lengths[0] == MM_BYTE_TEXT_CACHE_BYTES);

    unreadable.file = &pieces;
    CHECK(mm_piece_table_replace_file(&pieces, 0, pieces.length, &unreadable, 0) == MM_DATA_OK);
    probe.count = probe.measurements = 0;
    CHECK(mm_text_selection_byte_rects(&text, 1, 1, 1, &layout, &probe, &result) == 1);
    CHECK(result.count == 1 && result.caret && !memcmp(result.rect, &caret, sizeof(caret)));
    CHECK(probe.measurements == 1 && probe.measured[0] == 0xa3);
    CHECK(mm_byte_text_dispose(&text));
    CHECK(mm_piece_table_dispose(&pieces) == MM_DATA_OK);
}

static void scrollbar_geometry(void)
{
    static const MMPixelPoint sizes[] = {{17, 23}, {0, 0}, {1, 1}};
    const MMI32 edge = MM_GRAPHICS_RELATIVE_ONE;
    unsigned metric;
    MMU32 shown, bars;
    for (metric = 0; metric < sizeof(sizes) / sizeof(sizes[0]); ++metric)
    {
        MMPixelPoint size = sizes[metric];
        MMPixelRect absolute, relative;
        for (shown = 0; shown < 16; ++shown)
        {
            MMU32 flags = shown << 4;
            MMI32 left = shown & 1 ? 0 : 1, right = shown & 2 ? 0 : 1;
            MMI32 top = shown & 4 ? 0 : 1, bottom = shown & 8 ? 0 : 1;

            mm_scrollbar_standard_bounds(flags | MM_SCROLLBAR_VERTICAL, size, 5, &absolute, &relative);
            CHECK(layout_rect(&absolute, right - size.x, 5 - top, right, bottom + 1 - size.y));
            CHECK(layout_rect(&relative, edge, 0, edge, edge));
            mm_scrollbar_standard_bounds(flags | MM_SCROLLBAR_HORIZONTAL, size, 7, &absolute, &relative);
            CHECK(layout_rect(&absolute, 7 - left, bottom - size.y, right + 1 - size.x, bottom));
            CHECK(layout_rect(&relative, 0, edge, edge, edge));

            for (bars = 0; bars < 4; ++bars)
            {
                mm_scrollbar_client_bounds(flags | bars, size, &absolute, &relative);
                CHECK(layout_rect(&absolute, 0, 0, bars & 1 ? right - size.x : 0, bars & 2 ? bottom - size.y : 0));
                CHECK(layout_rect(&relative, 0, 0, edge, edge));
            }
        }
        mm_scrollbar_size_box_bounds(size, &absolute, &relative);
        CHECK(layout_rect(&absolute, 1 - size.x, 1 - size.y, 1, 1));
        CHECK(layout_rect(&relative, edge, edge, edge, edge));
    }
}

static void scrollbar_values(void)
{
    MMScrollbar bar = {0};
    const MMI32 lowest = -0x7fffffffL - 1, highest = 0x7fffffffL;
    CHECK(!mm_scrollbar_set_value(&bar, 100) && mm_scrollbar_thumb(&bar) == 0);
    CHECK(mm_scrollbar_set_range(&bar, 100, 7, -7));
    CHECK(bar.minimum == 7 && bar.maximum == 7 && bar.value == 7);
    CHECK(mm_scrollbar_thumb(&bar) == 0 && mm_scrollbar_track_value(&bar, 10000) == 7);
    CHECK(!mm_scrollbar_set_range(&bar, -30, 7, 6));

    CHECK(mm_scrollbar_set_range(&bar, 0, -1, 2));
    CHECK(mm_scrollbar_thumb(&bar) == 6666 && mm_scrollbar_track_value(&bar, 6666) == -1);
    CHECK(mm_scrollbar_track_value(&bar, 6667) == 0);
    CHECK(mm_scrollbar_track_value(&bar, -10) == -1 && mm_scrollbar_track_value(&bar, 24000) == 2);
    CHECK(mm_scrollbar_set_value(&bar, 200) && bar.value == 2 && mm_scrollbar_thumb(&bar) == MM_SCROLLBAR_THUMB_MAX);
    CHECK(!mm_scrollbar_set_value(&bar, 2));

    CHECK(mm_scrollbar_set_range(&bar, 0, lowest, highest));
    CHECK(mm_scrollbar_thumb(&bar) == 10000 && mm_scrollbar_track_value(&bar, 10000) == -1);
    CHECK(mm_scrollbar_set_value(&bar, -1) && mm_scrollbar_thumb(&bar) == 9999);
    CHECK(mm_scrollbar_track_value(&bar, 0) == lowest && mm_scrollbar_track_value(&bar, MM_SCROLLBAR_THUMB_MAX) == highest);
}

static void scrollbar_tracking(void)
{
    static const MMI32 steps[] = {MM_DOC_SCROLL_LINE_UP, MM_DOC_SCROLL_LINE_DOWN,
        MM_DOC_SCROLL_PAGE_UP, MM_DOC_SCROLL_PAGE_DOWN};
    MMScrollbar bar = {0};
    MMScrollbarCommand command;
    MMI32 event;
    CHECK(mm_scrollbar_set_range(&bar, -1, -7, 13));
    CHECK(mm_scrollbar_track(&bar, MM_SCROLLBAR_THUMB_POSITION, 15000, &command));
    CHECK(command.id == MM_DOC_SCROLL_END && command.argument == 8 && command.track_value == 0);
    /* Until enqueue completes, a release still sees the stored value. */
    CHECK(mm_scrollbar_track(&bar, MM_SCROLLBAR_END, 0, &command));
    CHECK(command.id == MM_DOC_SCROLL_END && command.argument == -1);
    mm_scrollbar_end_sent(&bar);
    CHECK(!mm_scrollbar_track(&bar, 99, 0, &command) && command.argument == -1);
    CHECK(!mm_scrollbar_track(&bar, MM_SCROLLBAR_END, 0, &command));

    CHECK(mm_scrollbar_track(&bar, MM_SCROLLBAR_TOP, 0, &command));
    CHECK(command.id == MM_DOC_SCROLL_END && command.argument == -7);
    mm_scrollbar_end_sent(&bar);
    CHECK(mm_scrollbar_track(&bar, MM_SCROLLBAR_BOTTOM, 0, &command));
    CHECK(command.id == MM_DOC_SCROLL_END && command.argument == 13);
    mm_scrollbar_end_sent(&bar);
    CHECK(!mm_scrollbar_track(&bar, MM_SCROLLBAR_END, 0, &command));

    CHECK(mm_scrollbar_track(&bar, MM_SCROLLBAR_THUMB_TRACK, 9999, &command));
    CHECK(command.id == MM_DOC_SCROLL_STEP && command.argument == MM_DOC_SCROLL_TO_VALUE && command.track_value == 2);
    CHECK(mm_scrollbar_track(&bar, MM_SCROLLBAR_END, 0, &command));
    CHECK(command.id == MM_DOC_SCROLL_END && command.argument == -1 && command.track_value == 0);
    mm_scrollbar_end_sent(&bar);
    for (event = MM_SCROLLBAR_LINE_UP; event <= MM_SCROLLBAR_PAGE_DOWN; ++event)
    {
        CHECK(mm_scrollbar_track(&bar, event, 0, &command));
        CHECK(command.id == MM_DOC_SCROLL_STEP && command.argument == steps[event] && command.track_value == 0);
    }
    CHECK(mm_scrollbar_set_value(&bar, 13));
    CHECK(mm_scrollbar_track(&bar, MM_SCROLLBAR_END, 0, &command));
    CHECK(command.id == MM_DOC_SCROLL_END && command.argument == 13);
}

typedef struct ScrollPointerProbe
{
    MMScrollbar bar;
    MMI32 part, final_value;
    int reports, steps, ends, fail_step, fail_sample;
    char trace[24];
    unsigned count;
} ScrollPointerProbe;

static void pointer_step(ScrollPointerProbe *p, char step)
{
    CHECK(p->count < sizeof(p->trace) - 1);
    p->trace[p->count++] = step;
    p->trace[p->count] = '\0';
}

static MMI32 pointer_hit(void *context, MMPixelPoint point)
{
    ScrollPointerProbe *p = context;
    pointer_step(p, 'h');
    if (point.x == 1)
        return p->part;
    if (point.x == 3)
        return MM_DOC_SCROLL_TO_VALUE;
    return MM_DOC_SCROLL_NONE;
}

static int pointer_sample(void *context, MMPixelPoint *point)
{
    static const MMI32 samples[] = {2, 3, 1};
    ScrollPointerProbe *p = context;
    pointer_step(p, 'm');
    if (p->fail_sample)
        return -2;
    if (p->reports == 3)
        return 0;
    point->x = samples[p->reports++];
    return 1;
}

static void pointer_highlight(void *context, MMI32 action)
{
    ScrollPointerProbe *p = context;
    CHECK(action == MM_DOC_SCROLL_NONE || action == p->part);
    pointer_step(p, action == MM_DOC_SCROLL_NONE ? '-' : '+');
}

static MMI32 pointer_thumb(void *context, MMPixelPoint point)
{
    CHECK(point.x == 3 && point.y == 5);
    pointer_step(context, 't');
    return 12345;
}

static int pointer_send(void *context, const MMScrollbarCommand *command)
{
    ScrollPointerProbe *p = context;
    CHECK(!command->track_value);
    if (command->id == MM_DOC_SCROLL_STEP)
    {
        CHECK(command->argument == p->part);
        pointer_step(p, 's');
        if (p->fail_step)
            return -3;
        ++p->steps;
        mm_scrollbar_set_value(&p->bar, p->bar.value + 3);
    }
    else
    {
        CHECK(command->id == MM_DOC_SCROLL_END);
        ++p->ends;
        p->final_value = command->argument;
        pointer_step(p, 'e');
    }
    return 1;
}

static void scrollbar_pointer_tracking(void)
{
    static const MMScrollbarPointerServices host = {pointer_hit, pointer_sample, pointer_highlight,
        pointer_thumb, pointer_send};
    static const MMPixelPoint button = {1, 5}, outside = {2, 5}, thumb = {3, 5};
    MMI32 action;
    for (action = MM_DOC_SCROLL_PAGE_UP; action <= MM_DOC_SCROLL_LINE_DOWN; ++action)
    {
        ScrollPointerProbe p = {0};
        CHECK(mm_scrollbar_set_range(&p.bar, 10, -100, 100));
        p.part = action;
        CHECK(mm_scrollbar_track_pointer(&p.bar, button, &host, &p) == 1);
        CHECK(!strcmp(p.trace, "hh+smh-mh-mh+sm-e") && p.steps == 2 && p.ends == 1 && p.final_value == 16);
    }
    {
        ScrollPointerProbe p = {0};
        CHECK(mm_scrollbar_set_range(&p.bar, 10, -100, 100));
        CHECK(mm_scrollbar_track_pointer(&p.bar, outside, &host, &p) == 1 && !strcmp(p.trace, "h"));
        CHECK(mm_scrollbar_track_pointer(&p.bar, thumb, &host, &p) == 1);
        CHECK(!strcmp(p.trace, "hhte") && p.steps == 0 && p.ends == 1 && p.final_value == 23);
        CHECK(p.bar.value == 10);

        p.count = p.ends = 0;
        p.part = MM_DOC_SCROLL_LINE_DOWN;
        p.fail_sample = 1;
        CHECK(mm_scrollbar_track_pointer(&p.bar, button, &host, &p) == -2 && !strcmp(p.trace, "hh+sm-"));
        CHECK(!p.ends);
        p.count = 0;
        p.fail_step = 1;
        CHECK(mm_scrollbar_track_pointer(&p.bar, button, &host, &p) == -3 && !strcmp(p.trace, "hh+s-"));
        CHECK(!p.ends);
    }
}

typedef struct ControlProbe
{
    MMNativeControlBinding binding;
    const MMNativeControlServices *host;
    char trace[12];
    unsigned count;
    int reject;
} ControlProbe;

typedef struct ControlHandleProbe
{
    ControlProbe *owner;
    int registered, destroyed;
} ControlHandleProbe;

static void record_control(ControlProbe *probe, char step)
{
    CHECK(probe->binding.handle == NULL);
    CHECK(probe->count < sizeof(probe->trace) - 1);
    probe->trace[probe->count++] = step;
    probe->trace[probe->count] = '\0';
}

static int bind_control(void *owner, void *handle)
{
    ControlProbe *probe = owner;
    ControlHandleProbe *native = handle;
    CHECK(native->owner == probe && !native->registered && !native->destroyed);
    record_control(probe, 'B');
    native->registered = !probe->reject;
    return native->registered;
}

static void unbind_control(void *handle)
{
    ControlHandleProbe *native = handle;
    CHECK(native->registered && !native->destroyed);
    record_control(native->owner, 'U');
    native->registered = 0;
}

static void destroy_control(void *owner, void *handle)
{
    ControlProbe *probe = owner;
    ControlHandleProbe *native = handle;
    CHECK(native->owner == probe && !native->registered && !native->destroyed);
    record_control(probe, 'D');
    native->destroyed = 1;
    mm_native_control_release(&probe->binding, probe, probe->host);
}

static void native_control_binding(void)
{
    static const MMNativeControlServices host = {bind_control, unbind_control, destroy_control};
    ControlProbe probe = {0};
    ControlHandleProbe rejected = {0}, first = {0}, second = {0};
    rejected.owner = first.owner = second.owner = &probe;
    probe.host = &host;
    CHECK(mm_native_control_attach(&probe.binding, &probe, NULL, &host) == 1);
    mm_native_control_release(&probe.binding, &probe, &host);
    CHECK(probe.count == 0 && probe.binding.handle == NULL);

    probe.reject = 1;
    CHECK(!mm_native_control_attach(&probe.binding, &probe, &rejected, &host));
    CHECK(!strcmp(probe.trace, "BD") && rejected.destroyed && probe.binding.handle == NULL);
    probe.reject = 0;
    CHECK(mm_native_control_attach(&probe.binding, &probe, &first, &host));
    CHECK(first.registered && probe.binding.handle == &first);
    CHECK(!mm_native_control_attach(&probe.binding, &probe, &second, &host));
    CHECK(!second.registered && !second.destroyed && probe.binding.handle == &first);
    mm_native_control_release(&probe.binding, &probe, &host);
    mm_native_control_release(&probe.binding, &probe, &host);
    CHECK(!strcmp(probe.trace, "BDBUD") && first.destroyed && probe.binding.handle == NULL);
    CHECK(mm_native_control_attach(&probe.binding, &probe, &second, &host));
    mm_native_control_release(&probe.binding, &probe, &host);
    CHECK(!strcmp(probe.trace, "BDBUDBUD") && second.destroyed && probe.binding.handle == NULL);
}

typedef struct ControlDrawProbe
{
    MMNativeControlBinding control;
    MMPixelRect current;
    MMI32 maximum, thumb;
    int fail, active, visible, retire_on_move;
    int validate_result;
    char trace[16];
    unsigned count;
} ControlDrawProbe;

static void control_step(ControlDrawProbe *p, char step)
{
    CHECK(p->count < sizeof(p->trace) - 1);
    p->trace[p->count++] = step;
    p->trace[p->count] = '\0';
}

static void current_control_bounds(void *handle, MMPixelRect *bounds)
{
    ControlDrawProbe *p = handle;
    control_step(p, 'b');
    *bounds = p->current;
}

static int begin_control_draw(void *context, int direct)
{
    ControlDrawProbe *p = context;
    CHECK(!p->active);
    control_step(p, direct ? 'd' : 'l');
    if (p->fail)
        return -2;
    p->active = 1;
    return 1;
}

static int begin_control_local(void *context) { return begin_control_draw(context, 0); }

static void hide_control(void *handle)
{
    ControlDrawProbe *p = handle;
    CHECK(p->active);
    control_step(p, 'h');
    p->visible = 0;
}

static void place_control(void *handle, const MMPixelRect *bounds)
{
    ControlDrawProbe *p = handle;
    control_step(p, 'm');
    p->current = *bounds;
    if (p->retire_on_move)
        p->control.handle = NULL;
}

static void restore_control(void *context)
{
    ControlDrawProbe *p = context;
    CHECK(p->active);
    p->active = 0;
    control_step(p, 'r');
}

static void invalidate_control(void *handle) { control_step(handle, 'i'); }

static int control_visible(void *handle)
{
    ControlDrawProbe *p = handle;
    CHECK(p->active);
    control_step(p, 'v');
    return p->visible;
}

static void show_control(void *handle)
{
    ControlDrawProbe *p = handle;
    CHECK(p->active && !p->visible);
    p->visible = 1;
    control_step(p, 's');
}

static void draw_control(void *handle)
{
    ControlDrawProbe *p = handle;
    CHECK(p->active);
    control_step(p, 'p');
}

static int copy_control(void *context)
{
    ControlDrawProbe *p = context;
    CHECK(!p->active);
    control_step(p, 'c');
    return 1;
}

static void native_control_display(void)
{
    static const MMNativeControlResizeServices win = {NULL, NULL, NULL, place_control, NULL, invalidate_control};
    static const MMNativeControlResizeServices mac = {current_control_bounds, begin_control_local, hide_control,
        place_control, restore_control, NULL};
    static const MMNativeControlDrawServices widget = {begin_control_draw, control_visible, show_control,
        draw_control, restore_control, copy_control};
    static const MMNativeControlDrawServices icon = {begin_control_draw, NULL, NULL,
        draw_control, restore_control, copy_control};
    static const MMPixelRect bounds = {4, 5, 24, 8};
    ControlDrawProbe p = {0};
    CHECK(mm_native_control_resize(&p.control, &bounds, &win, &p) == 1);
    CHECK(mm_native_control_draw(NULL, 1, &widget, &p) == 1 && p.count == 0);
    p.control.handle = &p;
    CHECK(mm_native_control_resize(&p.control, &bounds, &win, &p) == 1);
    CHECK(mm_native_control_resize(&p.control, &bounds, &win, &p) == 1 && !strcmp(p.trace, "mimi"));
    p.retire_on_move = 1;
    CHECK(mm_native_control_resize(&p.control, &bounds, &win, &p) == 1 && !strcmp(p.trace, "mimim"));

    p.count = 0;
    p.control.handle = &p;
    p.retire_on_move = 0;
    p.visible = 1;
    CHECK(mm_native_control_resize(&p.control, &bounds, &mac, &p) == 1 && !strcmp(p.trace, "b"));
    p.current.top = 8;
    p.fail = 1;
    CHECK(mm_native_control_resize(&p.control, &bounds, &mac, &p) == -2 && !strcmp(p.trace, "bbl"));
    CHECK(p.visible && p.current.top == 8);
    p.fail = 0;
    p.count = 0;
    CHECK(mm_native_control_resize(&p.control, &bounds, &mac, &p) == 1 && !strcmp(p.trace, "blhmr"));
    CHECK(!p.visible && !p.active && layout_rect(&p.current, 4, 5, 24, 8));
    p.count = 0;
    CHECK(mm_native_control_draw(&p, 1, &widget, &p) == 1 && !strcmp(p.trace, "dvsr"));
    CHECK(mm_native_control_draw(&p, 0, &widget, &p) == 1 && !strcmp(p.trace, "dvsrlvprc"));
    CHECK(mm_native_control_draw(&p, 0, &icon, &p) == 1 && !strcmp(p.trace, "dvsrlvprclprc"));
    p.count = 0;
    p.fail = 1;
    CHECK(mm_native_control_draw(&p, 1, &widget, &p) == -2 && !strcmp(p.trace, "d"));
}

static void control_maximum(void *handle, MMI32 maximum)
{
    ControlDrawProbe *p = handle;
    CHECK(p->active);
    p->maximum = maximum;
    control_step(p, 'm');
}

static void control_thumb(void *handle, MMI32 thumb)
{
    ControlDrawProbe *p = handle;
    CHECK(p->active && p->maximum == MM_SCROLLBAR_THUMB_MAX);
    p->thumb = thumb;
    control_step(p, 't');
}

static int activation_visible(void *handle)
{
    ControlDrawProbe *p = handle;
    CHECK(!p->active);
    control_step(p, 'v');
    return p->visible;
}

static int validate_control(void *context)
{
    ControlDrawProbe *p = context;
    CHECK(!p->active);
    control_step(p, 'q');
    return p->validate_result;
}

static int invalidate_control_refresh(void *context)
{
    ControlDrawProbe *p = context;
    CHECK(!p->active);
    control_step(p, 'i');
    return 1;
}

static void native_control_activation(void)
{
    static const MMNativeScrollbarActivationServices services = {begin_control_local, control_maximum,
        control_thumb, restore_control, activation_visible, {validate_control, invalidate_control_refresh}};
    ControlDrawProbe p = {0};
    MMScrollbar bar = {0};
    p.validate_result = 1;
    CHECK(mm_native_control_activate_scrollbar(&p, &bar, 1, &services, &p) == 1 && p.count == 0);
    CHECK(mm_scrollbar_set_range(&bar, 25, -50, 50));
    CHECK(mm_native_control_activate_scrollbar(NULL, &bar, 1, &services, &p) == 1 && p.count == 0);
    CHECK(mm_native_control_activate_scrollbar(&p, &bar, 1, &services, &p) == 1);
    CHECK(!strcmp(p.trace, "lmtrvqi") && p.maximum == MM_SCROLLBAR_THUMB_MAX && p.thumb == 15000);

    p.count = 0;
    p.visible = 1;
    CHECK(mm_native_control_activate_scrollbar(&p, &bar, 0, &services, &p) == 1);
    CHECK(!strcmp(p.trace, "lmrv") && p.maximum == 0 && p.thumb == 15000);
    CHECK(bar.minimum == -50 && bar.maximum == 50 && bar.value == 25);

    p.count = 0;
    p.visible = 0;
    CHECK(mm_native_control_activate_scrollbar(&p, &bar, 0, &services, &p) == 1 && !strcmp(p.trace, "lmrvqi"));

    p.count = 0;
    p.fail = 1;
    CHECK(mm_native_control_activate_scrollbar(&p, &bar, 1, &services, &p) == -2 && !strcmp(p.trace, "l"));
    CHECK(p.maximum == 0);
    p.fail = 0;
    p.count = 0;
    CHECK(mm_native_control_refresh(&services.refresh, &p) == 1 && !strcmp(p.trace, "qi"));
    p.count = 0;
    p.validate_result = -3;
    CHECK(mm_native_control_activate_scrollbar(&p, &bar, 1, &services, &p) == -3);
    CHECK(!strcmp(p.trace, "lmtrvq") && !p.active);
}

int main(void)
{
    graphs();
    live_links();
    graphics_links();
    graphics_lookup();
    graphics_lifetime();
    graphics_window();
    graphics_activation();
    document_pane_layout();
    document_pane_lifetimes();
    document_pane_registration_guards();
    document_pane_registration();
    document_split_drag();
    document_scroll_commands();
    rich_text_vertical_scroll();
    rich_text_view_scroll();
    rich_text_keyboard_navigation();
    rich_text_show_selection();
    text_selection_paint();
    text_selection_idle_command();
    text_view_activation();
    rich_selection_update();
    rich_edit_view();
    text_selection_pointer();
    rich_selection_rects();
    byte_selection_rects();
    scrollbar_geometry();
    scrollbar_values();
    scrollbar_tracking();
    scrollbar_pointer_tracking();
    native_control_binding();
    native_control_display();
    native_control_activation();
    graphics_layout();
    graphics_coordinates();
    graphics_hit_test();
    graphics_draw();
    graphics_damage();
    ownership();
    queries();
    puts("document lifecycle tests passed");
    return 0;
}
