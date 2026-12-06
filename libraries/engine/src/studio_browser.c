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

#undef BROWSER_CALL
