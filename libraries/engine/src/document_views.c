#include "mm/document_views.h"
#include "mm/wide.h"
#include <string.h>
static MMArray array(MMDocumentViews *v)
{
    MMArray a;
    memset(&a, 0, sizeof(a));
    a.storage = &v->storage;
    a.width = sizeof(void *);
    a.count = v->count;
    a.free_count = -1;
    a.trash_unused = v->trash;
    return a;
}
static int result(int storage, const MMDocumentViewServices *s)
{
    int r = s->status ? s->status(s->context) : 1;
    return r < 0 ? r : storage == MM_STORAGE_OK;
}
int mm_document_views_init(MMDocumentViews *v, const MMStorageAllocator *allocator, int trash)
{
    memset(v, 0, sizeof(*v));
    v->trash = trash;
    if (mm_storage_init(&v->storage, allocator) != MM_STORAGE_OK)
        return 0;
    v->storage.min_grow[0] = 128;
    v->storage.min_grow[1] = 16;
    return 1;
}
int mm_document_views_add(MMDocumentViews *v, void *view, const MMDocumentViewServices *s)
{
    MMArray a = array(v);
    int r;
    if (!v->ready)
    {
        r = result(mm_array_reserve(&a, 1, 0), s);
        if (r <= 0)
            return r;
        v->ready = 1;
    }
    r = result(mm_array_insert(&a, a.count, &view, 1), s);
    v->count = a.count;
    if (r < 0)
        return r;
    if (s->validate)
        s->validate(s->context);
    return r;
}
void *mm_document_views_get(const MMDocumentViews *v, MMU32 index)
{
    void *view;
    if (!v->ready || index >= v->count)
        return 0;
    memcpy(&view, v->storage.buffers[0].data + index * sizeof(void *), sizeof(view));
    return view;
}
int mm_document_views_find(const MMDocumentViews *v, void *view, MMI32 *index)
{
    MMU32 i;
    for (i = 0; i < v->count; ++i)
        if (mm_document_views_get(v, i) == view)
        {
            *index = (MMI32)i;
            return 1;
        }
    return 0;
}
void mm_document_views_remove(MMDocumentViews *v, void *view, const MMDocumentViewServices *s)
{
    MMI32 index;
    MMArray a = array(v);
    if (mm_document_views_find(v, view, &index))
    {
        mm_array_delete(&a, (MMU32)index, 1);
        v->count = a.count;
    }
    if (s->validate)
        s->validate(s->context);
}
int mm_document_views_first(MMDocumentViews *v, void *view, const MMDocumentViewServices *s)
{
    MMI32 index;
    MMArray a = array(v);
    if (!mm_document_views_find(v, view, &index))
    {
        if (s->missing)
            s->missing(s->context);
        return 0;
    }
    if (index)
        mm_array_move(&a, (MMU32)index, 0);
    return 1;
}
int mm_document_views_dispose(MMDocumentViews *v, const MMDocumentViewServices *s)
{
    int r = result(mm_storage_dispose(&v->storage), s);
    if (r > 0)
    {
        v->count = 0;
        v->ready = 0;
    }
    return r;
}
int mm_document_view_active(MMDocumentNode *n, void **out, const MMDocumentViewServices *s)
{
    void *view = s->get(s->context, n, 0);
    int r;
    *out = 0;
    if (!view)
        return 0;
    r = s->active(s->context, view);
    if (r > 0)
        *out = view;
    return r;
}
int mm_document_view_activate(MMDocumentNode *n, const MMDocumentViewServices *s)
{
    MMI32 i = 0;
    void *view, *window;
    while ((view = s->get(s->context, n, i++)) != 0)
        if ((window = s->window(s->context, view)) != 0)
            return s->activate_window(s->context, window);
    return 1;
}

#define DISPLAY_TRY(op) do { int status_ = s->call(s->context, op, &q); if (status_ < 0) return status_; } while (0)

int mm_document_display_register(void *view, const MMDocumentDisplayServices *s)
{
    MMDocumentDisplayRequest q;
    int status;
    q.view = view;
    q.related = NULL;
    q.active = 1;
    DISPLAY_TRY(MM_DISPLAY_SET_CREATING);
    status = s->call(s->context, MM_DISPLAY_REGISTER_VIEW, &q);
    if (status <= 0)
        return status;
    q.active = 0;
    DISPLAY_TRY(MM_DISPLAY_SET_CREATING);
    return 1;
}

int mm_document_display_activate(void *view, int was_active, int active, const MMDocumentDisplayServices *s)
{
    MMDocumentDisplayRequest q;
    void *mdi;
    active = active != 0;
    if ((was_active != 0) == active)
        return 0;
    q.view = view;
    q.related = NULL;
    q.active = 0;
    if (active)
    {
        DISPLAY_TRY(MM_DISPLAY_FIND_ACTIVE);
        if (q.related)
        {
            q.view = q.related;
            DISPLAY_TRY(MM_DISPLAY_APPLY_ACTIVE);
            DISPLAY_TRY(MM_DISPLAY_STORE_ACTIVE);
        }
        q.view = view;
        DISPLAY_TRY(MM_DISPLAY_FIND_MDI);
        mdi = q.related;
        if (mdi)
        {
            while (q.view != mdi)
            {
                DISPLAY_TRY(MM_DISPLAY_RAISE);
                DISPLAY_TRY(MM_DISPLAY_READ_PARENT);
                q.view = q.related;
            }
        }
        q.view = view;
        DISPLAY_TRY(MM_DISPLAY_MAKE_FIRST);
    }
    q.active = active;
    DISPLAY_TRY(MM_DISPLAY_APPLY_ACTIVE);
    DISPLAY_TRY(MM_DISPLAY_STORE_ACTIVE);
    return 1;
}

int mm_document_display_handlers(void *view, int active, const MMDocumentDisplayServices *s)
{
    MMDocumentDisplayRequest q;
    q.view = view;
    q.related = NULL;
    q.active = active != 0;
    DISPLAY_TRY(MM_DISPLAY_REMOVE_HANDLER);
    if (active)
        DISPLAY_TRY(MM_DISPLAY_ADD_HANDLER);
    return 1;
}

int mm_document_display_create(void *view, const MMDocumentDisplayServices *s)
{
    MMDocumentDisplayRequest q;
    int status;
    if (!view)
        return 0;
    q.view = view;
    q.related = NULL;
    q.active = 1;
    status = s->call(s->context, MM_DISPLAY_INIT_VIEW, &q);
    if (status > 0 && s->prepare)
        status = s->prepare(s->context, view);
    if (status < 0)
        return status;
    if (!status)
    {
        DISPLAY_TRY(MM_DISPLAY_RELEASE_VIEW);
        return 0;
    }
    DISPLAY_TRY(MM_DISPLAY_ACTIVATE_VIEW);
    return 1;
}

int mm_document_display_destroy(void *view, const MMDocumentDisplayServices *s)
{
    MMDocumentDisplayRequest q;
    q.view = view;
    q.related = NULL;
    q.active = 0;
    DISPLAY_TRY(MM_DISPLAY_UNLINK_VIEW);
    DISPLAY_TRY(MM_DISPLAY_READ_ACTIVE);
    if (q.active)
    {
        DISPLAY_TRY(MM_DISPLAY_FIND_MDI);
        if (q.related)
            DISPLAY_TRY(MM_DISPLAY_ACTIVATE_NEXT);
    }
    DISPLAY_TRY(MM_DISPLAY_RELEASE_DOCUMENT);
    return 1;
}

int mm_document_display_activate_next(MMGraphicsTreeNode *window, void *closing, const MMDocumentDisplayServices *s)
{
    MMDocumentDisplayRequest q;
    MMTreeWalk walk;
    void *node;
    MMU32 flags;
    int status;
    if (window->freeing)
        return 0;
    q.related = NULL;
    q.active = 1;
    mm_tree_walk_init(&walk, window, 0);
    while (mm_tree_walk_next(&walk, &mm_graphics_tree_walk_links, &node, &flags, 0))
    {
        q.view = ((MMGraphicsTreeNode *)node)->owner;
        status = s->call(s->context, MM_DISPLAY_IS_VIEW, &q);
        if (status < 0)
            return status;
        if (status && q.view != closing)
        {
            DISPLAY_TRY(MM_DISPLAY_ACTIVATE_VIEW);
            return 1;
        }
    }
    return 0;
}

#undef DISPLAY_TRY

#define MDI_CALL(op) services->call(services->context, op, &request)

int mm_document_mdi_create(void *document, void **window, const MMDocumentMdiServices *services)
{
    static const MMDocumentMdiOperation steps[] = {
        MM_MDI_GET_TITLE, MM_MDI_ATTACH, MM_MDI_ADD_SIZE_BOX, MM_MDI_ADD_MAIN_WINDOW
    };
    MMDocumentMdiRequest request = {0};
    unsigned i;
    int status;
    *window = NULL;
    request.document = document;
    status = MDI_CALL(MM_MDI_ALLOCATE);
    if (status <= 0)
        return status;
    if (!request.window)
        return 0;

    request.absolute.right = request.absolute.bottom = 1;
    request.relative.right = request.relative.bottom = MM_GRAPHICS_RELATIVE_ONE;
    for (i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i)
    {
        status = MDI_CALL(steps[i]);
        if (status < 0)
            return status;
        if (!status)
        {
            status = MDI_CALL(MM_MDI_RELEASE);
            return status < 0 ? status : 0;
        }
    }
    *window = request.window;
    return 1;
}

int mm_document_mdi_active(void **window, const MMDocumentMdiServices *services)
{
    MMDocumentMdiRequest request = {0};
    int status;
    *window = NULL;
    status = MDI_CALL(MM_MDI_FIND_ACTIVE);
    if (status <= 0)
        return status;
    if (!request.window)
        return 0;
    status = MDI_CALL(MM_MDI_IS_WINDOW);
    if (status > 0)
        *window = request.window;
    return status;
}

int mm_document_mdi_activate(void *window, int active, const MMDocumentMdiServices *services)
{
    MMDocumentMdiRequest request = {0};
    int status;
    request.window = window;
    request.active = active != 0;
    status = MDI_CALL(MM_MDI_FIND_DISPLAY);
    if (status <= 0)
        return status;
    if (!request.display)
        return 0;
    status = MDI_CALL(MM_MDI_DISPLAY_IS_ACTIVE);
    if (status < 0)
        return status;
    if ((status != 0) == request.active)
        return 0;
    return MDI_CALL(MM_MDI_ACTIVATE_DISPLAY);
}

int mm_document_mdi_close(void *window, const MMDocumentMdiServices *services)
{
    MMDocumentMdiRequest request = {0};
    int status;
    request.window = window;
    status = MDI_CALL(MM_MDI_QUERY_CLOSE);
    if (status < 0)
        return status;
    return status ? MDI_CALL(MM_MDI_RELEASE) : MDI_CALL(MM_MDI_CANCEL_CLOSE);
}

#undef MDI_CALL

int mm_document_titles(MMDocumentNode *n, const MMDocumentViewServices *s)
{
    MMDocumentTree t;
    MMU32 flags;
    MMI32 i;
    void *view, *window;
    int r;
    mm_document_tree_init(&t, n);
    while (mm_document_tree_next(&t, &n, &flags, 0))
    {
        if (!(flags & MM_DOC_TREE_PRE))
            continue;
        r = s->read_name(s->context, n);
        if (r <= 0)
            return r;
        for (i = 0; (view = s->get(s->context, n, i++)) != 0;)
            if ((window = s->window(s->context, view)) != 0)
            {
                r = s->set_title(s->context, window);
                if (r <= 0)
                    return r;
            }
    }
    return 1;
}
MMI32 mm_document_untitled(MMDocumentRegistry *registry, MMDocumentNode *n)
{
    if (!n->untitled)
    {
        registry->untitled = mm_signed_word((MMU32)registry->untitled + 1);
        n->untitled = registry->untitled;
    }
    return n->untitled;
}
int mm_document_name(MMDocumentRegistry *registry, MMDocumentNode *n, const MMDocumentViewServices *s)
{
    int r = s->clipboard(s->context, n);
    if (r < 0)
        return r;
    if (r)
        return s->emit_name(s->context, MM_DOC_NAME_CLIPBOARD, 0);
    r = s->current_name(s->context, n);
    if (r < 0)
        return r;
    return s->emit_name(s->context, r ? MM_DOC_NAME_FILE : MM_DOC_NAME_UNTITLED,
                        r ? 0 : mm_document_untitled(registry, n));
}

static int document_can_paste(const MMDocumentEditServices *s)
{
    int result = s->clipboard_empty(s->context);
    if (result)
        return result < 0 ? result : 0;
    result = s->clipboard_is_self(s->context);
    return result < 0 ? result : !result;
}

int mm_document_edit_enabled(int command, const MMDocumentEditServices *s)
{
    int result;
    switch (command)
    {
    case MM_DOC_COMMAND_SAVE:
        return s->dirty(s->context);
    case MM_DOC_COMMAND_CUT:
    case MM_DOC_COMMAND_COPY:
    case MM_DOC_COMMAND_CLEAR:
        return s->copy(s->context, 0);
    case MM_DOC_COMMAND_PASTE:
    case MM_DOC_COMMAND_PASTE_SPECIAL:
        result = document_can_paste(s);
        return result <= 0 ? result : s->paste(s->context, 0, command);
    case MM_DOC_COMMAND_UNDO:
    case MM_DOC_COMMAND_REDO:
        return s->has_history(s->context, command == MM_DOC_COMMAND_REDO);
    default:
        s->unknown(s->context);
        return 0;
    }
}

int mm_document_edit_clipboard(int command, const MMDocumentEditServices *s)
{
    void *document = 0;
    int result = 0;
    switch (command)
    {
    case MM_DOC_COMMAND_CUT:
    case MM_DOC_COMMAND_COPY:
        result = s->copy(s->context, &document);
        if (result <= 0)
            return result < 0 ? result : 1;
        result = s->publish(s->context, document);
        if (result < 0)
            return result;
        result = s->release(s->context, document);
        if (result < 0)
            return result;
        if (command == MM_DOC_COMMAND_COPY)
            break;
        /* Fall through after publishing a successful cut. */
    case MM_DOC_COMMAND_CLEAR:
        result = s->clear(s->context);
        break;
    case MM_DOC_COMMAND_PASTE:
    case MM_DOC_COMMAND_PASTE_SPECIAL:
        result = document_can_paste(s);
        if (result > 0)
            result = s->paste(s->context, 1, command);
        break;
    }
    return result < 0 ? result : 1;
}
