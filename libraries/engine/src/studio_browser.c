#include "mm/studio_browser.h"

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
