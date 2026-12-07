#include "mm/studio_browser.h"
#include "mm/graphics_tree.h"
#include "mm/movie_rollcall.h"
#include "mm/sound_resource.h"
#include "mm/studio_text_control.h"
#include "mm/string_wire.h"
#include "mm/wide.h"
#include <limits.h>

static long page_boundary(long index, long step)
{
    return index > 0 && step > 0 ? index - index % step : 0;
}

void mm_studio_browser_layout(MMStudioBrowserState *browser, long count)
{
    long step = browser->scroll_step > 0 ? browser->scroll_step : browser->capacity;
    long last;
    if (count <= 0 || step <= 0 || browser->capacity <= 0)
    {
        browser->first = 0;
        return;
    }
    if (!browser->keep_visible_selection || browser->scroll_step <= 0)
        browser->first = page_boundary(browser->first, step);
    if (browser->first < 0)
        browser->first = 0;
    if (browser->first >= count)
        browser->first = page_boundary(count - 1, step);

    if (!browser->wrap && browser->scroll_step > 0)
    {
        last = count - browser->capacity;
        if (last < 0)
            browser->first = 0;
        else if (browser->first > last)
            browser->first = last + (browser->first - last) % step;
    }
}

int mm_studio_browser_scroll_visible(const MMStudioBrowserState *browser, long count)
{
    return browser->capacity > 0 && count > browser->capacity;
}

void mm_studio_browser_step(MMStudioBrowserState *browser, long count, int forward)
{
    long step;
    if (count <= 0 || browser->capacity <= 0 || browser->first < 0)
    {
        browser->first = 0;
        return;
    }
    if (forward)
    {
        step = browser->scroll_step > 0 ? browser->scroll_step : browser->capacity;
        if (browser->wrap || browser->first < count - browser->capacity)
            browser->first = step < count - browser->first ? browser->first + step : 0;
        else if (browser->first >= count)
            browser->first = 0;
    }
    else if (browser->first == 0)
    {
        if (browser->wrap)
            browser->first = page_boundary(count, browser->capacity);
    }
    else
    {
        step = browser->scroll_step > 0 ? browser->scroll_step : browser->visible;
        browser->first = step < browser->first ? browser->first - step : 0;
    }
}

void mm_studio_browser_reveal_selection(MMStudioBrowserState *browser, long selection)
{
    browser->selection = selection;
    if (selection >= 0 && (!browser->keep_visible_selection || selection < browser->first ||
                           selection - browser->first >= browser->capacity))
        browser->first = selection;
}

int mm_studio_browser_frame_override(const MMStudioBrowserState *browser, long frame, long *control)
{
    if (browser->first < 0 || browser->override_index < browser->first ||
        frame != browser->override_index - browser->first)
        return 0;
    *control = browser->override_control;
    return 1;
}

int mm_studio_browser_create_text_rows(const MMStudioBrowserState *browser, long first_parent,
                                      MMI32 inset_x, MMI32 inset_y, const MMStudioBrowserTextRowServices *s)
{
    MMStudioBrowserTextRow row = {0};
    long frame;
    int status;

    if (browser->capacity <= 0)
        return 1;
    if (first_parent > LONG_MAX - (browser->capacity - 1))
        return 0;

    row.absolute.left = inset_x;
    row.absolute.top = inset_y;
    row.absolute.right = mm_signed_word(0U - (MMU32)inset_x);
    row.absolute.bottom = mm_signed_word(0U - (MMU32)inset_y);
    row.relative.right = row.relative.bottom = MM_GRAPHICS_RELATIVE_ONE;
    row.horizontal = MM_FONT_ALIGN_LEFT;
    row.vertical = MM_FONT_ALIGN_TOP;
    for (frame = 0; frame < browser->capacity; ++frame)
    {
        row.parent = first_parent + frame;
        row.control = MM_STUDIO_TEXT_AUTO_CONTROL_ID;
        mm_studio_browser_frame_override(browser, frame, &row.control);
        status = s->create(s->context, &row);
        if (status <= 0)
            return status;
    }
    return 1;
}

int mm_studio_browser_label_font(const MMStringTable *labels, long index, MMI32 *font)
{
    return labels && index >= 0 && (unsigned long)index < labels->count &&
           mm_strings_get_extra(labels, (MMU32)index, font, sizeof(*font));
}

int mm_studio_browser_draw_label(const MMStringTable *labels, const MMArray *thumbnails, long index,
                                MMStudioBrowserLabelKind kind, const MMStudioBrowserLabelServices *s)
{
    unsigned short storage[MM_STRING_MAX + 2];
    MMStringValue label = {0};
    const void *text;
    MMU32 count, label_index;
    MMI32 font = 0;
    int status;

    if (index < 0 || !labels)
        return 0;
    if (kind == MM_STUDIO_BROWSER_LABEL_NAMED)
    {
        const MMBrowserThumbnailRow *row;
        if (!thumbnails || (unsigned long)index >= thumbnails->count || thumbnails->width != sizeof(*row))
            return 0;
        row = mm_array_at(thumbnails, (MMU32)index);
        if (!row)
            return 0;
        label_index = row->label_index;
    }
    else
    {
        if ((unsigned long)index >= labels->count)
            return 0;
        label_index = (MMU32)index;
    }
    if (!mm_strings_get(labels, label_index, &text, &count) ||
        (kind == MM_STUDIO_BROWSER_LABEL_FONT && !mm_studio_browser_label_font(labels, index, &font)))
        return 0;
    label.buffer = storage;
    label.unit = labels->unit_bytes;
    mm_string_value_set(&label, text, (MMI32)count);
    status = s->set_text(s->context, &label);
    if (kind == MM_STUDIO_BROWSER_LABEL_NAMED && status == 0)
        return 1;
    if (status <= 0 || kind != MM_STUDIO_BROWSER_LABEL_FONT)
        return status;
    return s->set_font(s->context, font, MM_FONT_ALIGN_LEFT, MM_FONT_ALIGN_MIDDLE);
}

int mm_studio_browser_clear_label(const MMStudioBrowserLabelServices *s)
{
    return s->set_text(s->context, NULL);
}

#define POPUP_OPEN(operation) s->effect(s->context, MM_STUDIO_BROWSER_POPUP_##operation, &policy)

int mm_studio_browser_open_popup(MMStudioBrowserPopupKind kind, const MMStudioBrowserPopupOpenServices *s)
{
    static const MMStudioBrowserPopupOpenPolicy policy = {0, 1, -1000};
    int status = POPUP_OPEN(BUILD);
    if (status > 0)
        status = POPUP_OPEN(ALLOCATE);
    if (status <= 0)
        return status;

    if (kind == MM_STUDIO_BROWSER_POPUP_FONT)
        status = POPUP_OPEN(RETAIN_LABELS);
    if (status > 0)
        status = POPUP_OPEN(BIND_GRAPHICS);
    if (status > 0)
        status = POPUP_OPEN(INITIALIZE);
    if (status > 0)
        status = POPUP_OPEN(REGISTER);
    if (status > 0)
        status = POPUP_OPEN(DRAW);
    if (status > 0 && kind != MM_STUDIO_BROWSER_POPUP_FONT)
        status = POPUP_OPEN(BIND_COMMAND);
    if (status > 0)
        status = POPUP_OPEN(RESIZE);
    if (status <= 0)
    {
        int released = POPUP_OPEN(RELEASE);
        if (status == 0 && released < 0)
            return released;
    }
    return status;
}

#undef POPUP_OPEN

MMStudioBrowserPopupKind mm_studio_browser_popup_kind(MMU32 root)
{
    return root == MM_STUDIO_BROWSER_STYLE_ROOT ? MM_STUDIO_BROWSER_POPUP_STYLE : MM_STUDIO_BROWSER_POPUP_THUMBNAILS;
}

int mm_studio_browser_resize_popup(long count, long capacity, int anchor_bottom, MMStudioBrowserPopupKind kind,
                                   const MMStudioBrowserPopupServices *s)
{
    MMPixelRect row, absolute;
    MMU32 height;
    int status;

    if (count > capacity)
        return 1;
    status = s->measure(s->context, kind == MM_STUDIO_BROWSER_POPUP_FONT, &row, &absolute);
    if (status <= 0)
        return status;
    height = (MMU32)count * ((MMU32)row.bottom - (MMU32)row.top) + (MMU32)row.top * 2U;
    if (anchor_bottom)
        absolute.top = mm_signed_word((MMU32)absolute.bottom - height);
    else
        absolute.bottom = mm_signed_word((MMU32)absolute.top + height);
    return s->position(s->context, &absolute);
}

long mm_studio_browser_find_popup(MMStudioBrowserPopupKind kind, const MMArray *rows, MMBrowserThumbnailKey key,
                                  MMI32 value, MMI32 source, int *warn)
{
    long index;
    *warn = 0;
    if (kind == MM_STUDIO_BROWSER_POPUP_STYLE)
        return mm_browser_thumbnail_find_style(rows, (MMU32)value);
    index = mm_browser_thumbnail_find(rows, key, value, source);
    *warn = index == MM_STUDIO_BROWSER_NONE && value != MM_STUDIO_BROWSER_NONE;
    return index;
}

int mm_studio_browser_popup_payload(MMStudioBrowserPopupKind kind, const MMArray *rows, const MMStringTable *labels,
                                    long index, long source, MMStudioBrowserPopupPayload *payload)
{
    switch (kind)
    {
    case MM_STUDIO_BROWSER_POPUP_THUMBNAILS:
        payload->first = mm_signed_word((MMU32)index);
        payload->second = mm_signed_word((MMU32)source);
        return 1;
    case MM_STUDIO_BROWSER_POPUP_STYLE:
    {
        const MMBrowserThumbnailRow *row;
        if (!rows || index < 0 || (unsigned long)index >= rows->count || rows->width != sizeof(*row))
            return 0;
        row = mm_array_at(rows, (MMU32)index);
        if (!row)
            return 0;
        payload->first = mm_signed_word(row->tag.type);
        payload->second = mm_signed_word(row->tag.number);
        return 1;
    }
    case MM_STUDIO_BROWSER_POPUP_FONT:
        if (!mm_studio_browser_label_font(labels, index, &payload->first))
            return 0;
        payload->second = 0;
        return 1;
    }
    return 0;
}

int mm_studio_browser_draw_graphic(const MMStudioBrowserState *browser, MMU32 number, MMI32 offset_x, MMI32 offset_y,
                                  int center, const MMStudioBrowserGraphicServices *s)
{
    MMPixelRect rect, parent;
    long control;
    const long *id = mm_studio_browser_frame_override(browser, browser->visible, &control) ? &control : NULL;
    int status = s->create(s->context, number, id, &rect, center ? &parent : NULL);
    MMU32 x = (MMU32)offset_x, y = (MMU32)offset_y;
    if (status <= 0)
        return status;
    if (center)
    {
        MMI32 dx = 0, dy = 0;
        MMU32 widths = (MMU32)rect.right - (MMU32)rect.left - (MMU32)parent.right + (MMU32)parent.left;
        MMU32 heights = (MMU32)rect.bottom - (MMU32)rect.top - (MMU32)parent.bottom + (MMU32)parent.top;
        mm_word_divide(mm_signed_word(widths), 2, 0, &dx);
        mm_word_divide(mm_signed_word(heights), 2, 0, &dy);
        x -= (MMU32)dx;
        y -= (MMU32)dy;
    }
    rect.left = mm_signed_word((MMU32)rect.left + x);
    rect.top = mm_signed_word((MMU32)rect.top + y);
    rect.right = mm_signed_word((MMU32)rect.right + (center ? 0U - x : x));
    rect.bottom = mm_signed_word((MMU32)rect.bottom + (center ? 0U - y : y));
    return s->position(s->context, &rect);
}

static long rollcall_help_slot(long frame, int props, const MMStudioBrowserRollCallServices *s)
{
    return mm_signed_word((MMU32)(props ? s->prop_help : s->actor_help) + (MMU32)frame);
}

int mm_studio_browser_draw_rollcall(const MMStudioBrowserState *browser, const MMRollCallTable *table, int props,
                                    MMI32 thumbnail, MMI32 inset_x, MMI32 inset_y,
                                    const MMStudioBrowserRollCallServices *s)
{
    unsigned short storage[MM_STRING_MAX + 2];
    MMStringValue name = {0};
    const void *text;
    MMU32 count;
    MMI32 actor, refs;
    MMTag tag;
    long control;
    int status;
    MMI32 row = mm_movie_rollcall_browser_row(table, props, thumbnail, NULL);

    if (!mm_movie_rollcall_get(table, row, &actor, &text, &count, &refs, &tag))
        return 0;
    name.buffer = storage;
    name.unit = table->unit;
    if (mm_movie_rollcall_name(table, actor, &text, &count))
        mm_string_value_set(&name, text, (MMI32)count);
    else
        mm_string_value_clear(&name);
    if (mm_movie_rollcall_has(table, row, MM_MOVIE_TEXT))
    {
        const long *id = mm_studio_browser_frame_override(browser, browser->visible, &control) ? &control : NULL;
        status = s->text(s->context, id, MM_FONT_ALIGN_MIDDLE, &name);
        if (status < 0)
            return status;
    }
    else
    {
        status = mm_studio_browser_draw_graphic(browser, tag.number, inset_x, inset_y, 1, s->graphic);
        if (status <= 0)
            return status;
    }
    return s->help(s->context, rollcall_help_slot(browser->visible, props, s), &name);
}

int mm_studio_browser_clear_rollcall_help(long frame, int props, const MMStudioBrowserRollCallServices *s)
{
    return s->help(s->context, rollcall_help_slot(frame, props, s), NULL);
}

#define BROWSER_CALL(operation) s->effect(s->context, MM_STUDIO_BROWSER_##operation, &request)

int mm_studio_browser_draw(MMStudioBrowserState *browser, long count, const MMStudioBrowserServices *s)
{
    MMStudioBrowserRequest request = {0};
    int status, visible;
    mm_studio_browser_layout(browser, count);
    browser->visible = 0;
    for (request.frame = 0; request.frame < browser->capacity; ++request.frame)
    {
        visible = request.frame < count - browser->first;
        request.thumbnail = visible ? browser->first + request.frame : MM_STUDIO_BROWSER_NONE;
        request.frame_state = !visible ? MM_STUDIO_BROWSER_HIDDEN :
                              request.thumbnail == browser->selection ? MM_STUDIO_BROWSER_SELECTED :
                              MM_STUDIO_BROWSER_ENABLED;
        status = BROWSER_CALL(DRAW_FRAME);
        if (status < 0)
            return status;
        if (visible)
            ++browser->visible;
    }
    request.page = 1;
    request.pages = 1;
    if (browser->capacity > 0 && count > 0)
    {
        request.page += browser->first / browser->capacity;
        request.pages += (count - 1) / browser->capacity;
    }
    return BROWSER_CALL(SHOW_PAGE);
}

int mm_studio_browser_select_frame(MMStudioBrowserState *browser, long frame, const MMStudioBrowserServices *s)
{
    MMStudioBrowserRequest request = {0};
    int status;
    if (frame < 0 || frame >= browser->visible)
        return 0;
    if (browser->selection >= browser->first && browser->selection - browser->first < browser->visible)
    {
        request.frame = browser->selection - browser->first;
        request.frame_state = MM_STUDIO_BROWSER_ENABLED;
        status = BROWSER_CALL(CHANGE_HIGHLIGHT);
        if (status < 0)
            return status;
    }
    browser->selection = browser->first + frame;
    request.frame = frame;
    request.frame_state = MM_STUDIO_BROWSER_SELECTED;
    status = BROWSER_CALL(CHANGE_HIGHLIGHT);
    if (status < 0)
        return status;
    if (status == MM_STUDIO_BROWSER_HIGHLIGHT_REJECTED)
    {
        browser->selection = MM_STUDIO_BROWSER_NONE;
        return 0;
    }
    request.thumbnail = browser->selection;
    return BROWSER_CALL(PREVIEW);
}

int mm_studio_browser_select_thumbnail(MMStudioBrowserState *browser, long thumbnail, long source, int highlight, int refresh,
                                       const MMStudioBrowserServices *s)
{
    MMStudioBrowserRequest request = {0};
    int status;
    if (refresh)
    {
        status = BROWSER_CALL(REFRESH);
        if (status <= 0)
            return status;
    }
    request.thumbnail = MM_STUDIO_BROWSER_NONE;
    if (highlight)
    {
        request.thumbnail = thumbnail;
        request.source = source;
        status = BROWSER_CALL(RESOLVE_THUMBNAIL);
        if (status < 0)
            return status;
    }
    browser->selection = request.thumbnail;
    browser->first = page_boundary(browser->selection, browser->capacity);
    return 1;
}

void mm_studio_browser_configure(MMStudioBrowserState *browser, int wrap, long scroll_step)
{
    browser->scroll_step = scroll_step;
    browser->wrap = wrap;
    browser->keep_visible_selection = 0;
}

int mm_studio_browser_initialize(MMStudioBrowserState *browser, MMStudioBrowserContext *context, long id,
                                 long selection, long first, const MMStudioBrowserServices *s)
{
    MMStudioBrowserRequest request = {0};
    long count;
    int status;
    if (context)
        context->id = id;
    request.thumbnail = selection;
    request.frame = first;
    status = BROWSER_CALL(MEASURE);
    if (status <= 0)
        return status;
    count = request.count;
    browser->selection = selection;
    browser->visible = 0;
    browser->capacity = request.capacity;
    request.enabled = mm_studio_browser_scroll_visible(browser, count);
    status = BROWSER_CALL(SHOW_ARROWS);
    if (status < 0)
        return status;
    if (first != MM_STUDIO_BROWSER_NONE)
        browser->first = first;

    status = BROWSER_CALL(READ_OVERRIDE);
    if (status < 0)
        return status;
    if (status > 0)
    {
        browser->override_control = MM_STUDIO_BROWSER_NONE;
        browser->override_index = MM_STUDIO_BROWSER_NONE;
        if (request.thumbnail >= 0)
        {
            browser->override_control = request.control;
            status = BROWSER_CALL(RESOLVE_THUMBNAIL);
            if (status < 0)
                return status;
            browser->override_index = request.thumbnail;
            browser->first = browser->override_index;
        }
    }
    mm_studio_browser_layout(browser, count);
    return 1;
}

int mm_studio_browser_initialize_list(MMStudioBrowserState *browser, MMStudioBrowserContext *context, long id,
                                      MMU32 root_number, long thumbnail, long source, long *stock_count,
                                      const MMStudioBrowserServices *s)
{
    MMStudioBrowserRequest request = {0};
    long default_thumbnail = 0, default_source = 0, selection, first = MM_STUDIO_BROWSER_NONE;
    int status, reuse = context && context->id && context->has_stock && context->root_number == root_number;

    if (reuse)
    {
        request.count = context->stock_count;
        status = BROWSER_CALL(RESTORE_STOCK);
        if (status <= 0)
            return status;
        *stock_count = context->stock_count;
        browser->first = context->first;
    }
    else
    {
        status = BROWSER_CALL(NEW_STOCK);
        if (status <= 0)
            return status;
        default_thumbnail = request.thumbnail;
        default_source = request.source;
    }
    request.enabled = !reuse;
    status = BROWSER_CALL(LOAD_STOCK);
    if (status <= 0)
        return status;
    if (request.count == 0)
    {
        status = BROWSER_CALL(EMPTY_STOCK);
        return status < 0 ? status : 0;
    }
    if (!reuse)
    {
        request.source = default_source;
        status = BROWSER_CALL(SORT_STOCK);
        if (status <= 0)
            return status;
        *stock_count = request.count;
    }

    if (context)
    {
        request.enabled = !reuse;
        status = BROWSER_CALL(BIND_CONTEXT);
        if (status <= 0)
            return status;
        context->root_number = root_number;
        if (!reuse)
            context->has_stock = 0;
    }

    status = BROWSER_CALL(REFRESH);
    if (status < 0)
        return status;
    request.thumbnail = thumbnail;
    request.source = source;
    status = BROWSER_CALL(RESOLVE_THUMBNAIL);
    if (status < 0)
        return status;
    selection = request.thumbnail;
    if (!reuse)
    {
        first = selection;
        if (selection == MM_STUDIO_BROWSER_NONE)
        {
            request.thumbnail = default_thumbnail;
            request.source = default_source;
            status = BROWSER_CALL(RESOLVE_THUMBNAIL);
            if (status < 0)
                return status;
            first = request.thumbnail;
        }
    }
    return mm_studio_browser_initialize(browser, context, id, selection, first, s);
}

int mm_studio_browser_trim_stock(MMArray *rows, MMStringTable *labels, long stock_count)
{
    if (stock_count < 0 || (unsigned long)stock_count > rows->count ||
        mm_array_set_count(rows, (MMU32)stock_count) != MM_STORAGE_OK)
        return 0;
    while (labels && labels->count > (MMU32)stock_count)
        if (!mm_strings_delete(labels, labels->count - 1))
            return 0;
    return 1;
}

int mm_studio_browser_release(const MMStudioBrowserState *browser, MMStudioBrowserContext *context,
                              long stock_count, const MMStudioBrowserServices *s)
{
    MMStudioBrowserRequest request = {0};
    int status;
    if (context)
    {
        context->first = browser->first;
        request.count = stock_count;
        request.enabled = !context->has_stock;
        status = BROWSER_CALL(SAVE_STOCK);
        if (status < 0)
            return status;
        if (status > 0)
        {
            context->stock_count = stock_count;
            context->has_stock = 1;
        }
    }
    status = BROWSER_CALL(MINIMIZE_CACHE);
    if (status < 0)
        return status;
    return BROWSER_CALL(RELEASE_GRAPHICS);
}

int mm_studio_browser_finish(const MMStudioBrowserState *browser, int accept, int named,
                             const MMStudioBrowserServices *s)
{
    MMStudioBrowserRequest request = {0};
    int status, end_status;
    if (accept)
    {
        if (named && browser->selection == MM_STUDIO_BROWSER_NONE)
        {
            status = BROWSER_CALL(CLEAR_TOOL_TAG);
            if (status < 0)
                return status;
        }
        status = BROWSER_CALL(HIDE_CAST);
        if (status < 0)
            return status;
        if (browser->selection != MM_STUDIO_BROWSER_NONE)
        {
            request.thumbnail = browser->selection;
            request.source = MM_STUDIO_BROWSER_NONE;
            status = BROWSER_CALL(READ_SELECTION);
            if (status < 0)
                return status;
            request.enabled = 1;
            status = BROWSER_CALL(BUSY);
            if (status < 0)
                return status;
            status = BROWSER_CALL(APPLY_SELECTION);
            request.enabled = 0;
            end_status = BROWSER_CALL(BUSY);
            if (status < 0 || end_status < 0)
                return status < 0 ? status : end_status;
        }
    }
    else
    {
        status = BROWSER_CALL(STOP_AUDIO);
        if (status < 0)
            return status;
    }
    status = BROWSER_CALL(DISMISS);
    if (status <= 0 || !accept || !named)
        return status;
    return BROWSER_CALL(STOP_AUDIO);
}

#undef BROWSER_CALL

#define BKTH 0x424b5448UL
#define CATH 0x43415448UL
#define PRTH 0x50525448UL
#define TMTH 0x544d5448UL
#define SFTH 0x53465448UL
#define SVTH 0x53565448UL
#define SMTH 0x534d5448UL

static const MMStudioBrowserLaunch launch_routes[MM_STUDIO_LAUNCH_COUNT] = {
    {MM_STUDIO_BROWSER_BACKGROUNDS, MM_BROWSER_THUMBNAIL_BY_CHUNK, BKTH, 0, 0, 0, 0, 0, 0, 0, 0},
    {MM_STUDIO_BROWSER_CAMERAS, MM_BROWSER_THUMBNAIL_BY_CHILD, BKTH, CATH, 0, 0, 0, 0, 0, 0, 0},
    {MM_STUDIO_BROWSER_TEMPLATES, MM_BROWSER_THUMBNAIL_BY_CHUNK, PRTH, 0, 0, 1, 0, 0, 0, 0, 0},
    {MM_STUDIO_BROWSER_TEMPLATES, MM_BROWSER_THUMBNAIL_BY_CHUNK, TMTH, 0, 0, 0, 0, 0, 0, 0, 0},
    {MM_STUDIO_BROWSER_ACTIONS, MM_BROWSER_THUMBNAIL_BY_INDEX, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {MM_STUDIO_BROWSER_SCENE_SORTER, MM_BROWSER_THUMBNAIL_BY_INDEX, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {MM_STUDIO_BROWSER_SOUNDS, MM_BROWSER_THUMBNAIL_BY_CHUNK, SFTH, 0, MM_SOUND_STYLE_EFFECT, 0, 0, 0, 0, 0, 0},
    {MM_STUDIO_BROWSER_SOUNDS, MM_BROWSER_THUMBNAIL_BY_CHUNK, SVTH, 0, MM_SOUND_STYLE_SPEECH, 0, 0, 0, 0, 0, 0},
    {MM_STUDIO_BROWSER_SOUNDS, MM_BROWSER_THUMBNAIL_BY_CHUNK, SMTH, 0, MM_SOUND_STYLE_MUSIC, 0, 0, 0, 0, 0, 0},
    {MM_STUDIO_BROWSER_IMPORT_SOUNDS, MM_BROWSER_THUMBNAIL_BY_CHUNK, SFTH, 0, MM_SOUND_STYLE_EFFECT, 0, 0, 0, 0, 0, 0},
    {MM_STUDIO_BROWSER_IMPORT_SOUNDS, MM_BROWSER_THUMBNAIL_BY_CHUNK, SVTH, 0, MM_SOUND_STYLE_SPEECH, 0, 0, 0, 0, 0, 0},
    {MM_STUDIO_BROWSER_IMPORT_SOUNDS, MM_BROWSER_THUMBNAIL_BY_CHUNK, SMTH, 0, MM_SOUND_STYLE_MUSIC, 0, 0, 0, 0, 0, 0},
    {MM_STUDIO_BROWSER_ROLL_CALL, MM_BROWSER_THUMBNAIL_BY_INDEX, PRTH, 0, 0, 1, 0, 0, 0, 0, 0},
    {MM_STUDIO_BROWSER_ROLL_CALL, MM_BROWSER_THUMBNAIL_BY_INDEX, TMTH, 0, 0, 0, 0, 0, 0, 0, 0}
};

#define LAUNCH_CALL(action) s->effect(s->context, MM_STUDIO_LAUNCH_##action, request)

static int launch_selection(const MMStudioBrowserLaunchServices *s, MMStudioBrowserLaunchRequest *request)
{
    MMStudioBrowserLaunch *browser = &request->browser;
    int status;
    switch (browser->family)
    {
    case MM_STUDIO_BROWSER_BACKGROUNDS:
    case MM_STUDIO_BROWSER_CAMERAS:
        status = LAUNCH_CALL(HAS_SCENE);
        if (status <= 0)
            return status == 0 && browser->family == MM_STUDIO_BROWSER_BACKGROUNDS ? 1 : status;
        status = LAUNCH_CALL(READ_BACKGROUND);
        if (status <= 0)
            return status;
        browser->source = request->tag.sid;
        if (browser->family == MM_STUDIO_BROWSER_CAMERAS)
        {
            browser->root_number = request->background_number;
            browser->selection = request->camera;
        }
        else
            browser->selection = mm_signed_word(request->background_number);
        break;
    case MM_STUDIO_BROWSER_TEMPLATES:
        browser->source = 0;
        return LAUNCH_CALL(CHECK_TEMPLATE_SCENE);
    case MM_STUDIO_BROWSER_ACTIONS:
        status = LAUNCH_CALL(READ_ACTION);
        if (status <= 0)
            return status;
        browser->selection = request->action;
        browser->first = request->action;
        break;
    default:
        break;
    }
    return 1;
}

static int launch_browser(const MMStudioBrowserLaunchServices *s, MMStudioBrowserLaunchRequest *request)
{
    MMStudioBrowserFamily family = request->browser.family;
    int status, has_context = 0;
    int cached = family == MM_STUDIO_BROWSER_BACKGROUNDS || family == MM_STUDIO_BROWSER_CAMERAS ||
                 family == MM_STUDIO_BROWSER_TEMPLATES || family == MM_STUDIO_BROWSER_SOUNDS;
    if (cached)
    {
        has_context = LAUNCH_CALL(FIND_CONTEXT);
        if (has_context < 0)
            return has_context;
    }
    status = launch_selection(s, request);
    if (status <= 0)
        return status;

    status = LAUNCH_CALL(CREATE);
    if (status <= 0)
        return status;
    if (cached && !has_context)
    {
        has_context = LAUNCH_CALL(NEW_CONTEXT);
        if (has_context < 0)
            return has_context;
    }

    if (family == MM_STUDIO_BROWSER_SOUNDS)
    {
        status = LAUNCH_CALL(READ_SOUND_TOOL);
        if (status <= 0)
            return status;
        if (request->tag.sid != MM_STUDIO_BROWSER_NONE)
        {
            request->browser.selection = mm_signed_word(request->tag.number);
            request->browser.source = request->tag.sid;
        }
    }
    if (family == MM_STUDIO_BROWSER_ACTIONS)
    {
        status = LAUNCH_CALL(PREPARE_ACTIONS);
        if (status <= 0)
            return status;
    }
    if (family == MM_STUDIO_BROWSER_ROLL_CALL)
    {
        status = LAUNCH_CALL(PREPARE_ROLL_CALL);
        if (status <= 0)
            return status;
    }
    status = LAUNCH_CALL(INITIALIZE);
    if (status <= 0)
        return status;
    status = LAUNCH_CALL(DRAW);
    if (status < 0)
        return status;
    if (has_context)
    {
        status = LAUNCH_CALL(SAVE_CONTEXT);
        if (status <= 0)
            return status;
    }
    if (family == MM_STUDIO_BROWSER_ROLL_CALL)
        return LAUNCH_CALL(PUBLISH_ROLL_CALL);
    return 1;
}

static int launch_cleanup(const MMStudioBrowserLaunchServices *s, MMStudioBrowserLaunchRequest *request,
                          MMStudioBrowserLaunchEffect effect, int result)
{
    int status = s->effect(s->context, effect, request);
    return result >= 0 && status < 0 ? status : result;
}

static int finish_launch(const MMStudioBrowserLaunchServices *s, MMStudioBrowserLaunchRequest *request, int result,
                         int notify)
{
    int launched = result > 0;
    result = launch_cleanup(s, request, MM_STUDIO_LAUNCH_DROP_CONTEXT, result);
    if (!launched)
        result = launch_cleanup(s, request, MM_STUDIO_LAUNCH_DROP_BROWSER, result);
    if (notify)
    {
        request->enabled = launched;
        result = launch_cleanup(s, request, MM_STUDIO_LAUNCH_VISIBLE, result);
    }
    request->enabled = 0;
    return launch_cleanup(s, request, MM_STUDIO_LAUNCH_BUSY, result);
}

int mm_studio_browser_launch(long id, long product_source, const long ids[MM_STUDIO_LAUNCH_COUNT],
                             const MMStudioBrowserLaunchServices *s)
{
    MMStudioBrowserLaunchRequest storage = {0};
    MMStudioBrowserLaunchRequest *request = &storage;
    int kind, status;
    request->browser.id = id;
    request->enabled = 1;
    status = LAUNCH_CALL(BUSY);
    if (status <= 0)
        return status;
    status = LAUNCH_CALL(HAS_MOVIE);
    if (status > 0)
        status = LAUNCH_CALL(PREPARE_CONTEXTS);
    if (status <= 0)
        return finish_launch(s, request, status, 1);

    for (kind = 0; kind < MM_STUDIO_LAUNCH_COUNT && ids[kind] != id; ++kind)
        ;
    if (kind == MM_STUDIO_LAUNCH_COUNT)
    {
        status = LAUNCH_CALL(UNKNOWN);
        return finish_launch(s, request, status < 0 ? status : 0, 1);
    }
    request->browser = launch_routes[kind];
    request->browser.id = id;
    request->browser.root_number = MM_BROWSER_THUMBNAIL_ANY;
    request->browser.selection = MM_STUDIO_BROWSER_NONE;
    request->browser.first = MM_STUDIO_BROWSER_NONE;
    request->browser.source = product_source;
    if (request->browser.family == MM_STUDIO_BROWSER_SCENE_SORTER)
    {
        status = LAUNCH_CALL(OPEN_SORTER);
        if (status == 0)
            status = LAUNCH_CALL(SORTER_ERROR);
        return finish_launch(s, request, status < 0 ? status : 1, 0);
    }
    status = launch_browser(s, request);
    return finish_launch(s, request, status, 1);
}

#undef LAUNCH_CALL
