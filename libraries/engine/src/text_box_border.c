#include "mm/text_box_border.h"
#include "mm/text_box_edit.h"
#include "mm/scene_content.h"
#include "mm/wide.h"

#define TRY(effect) do { int status_ = (effect); if (status_ < 0) return status_; } while (0)
#define CALL(op) services->call(services->context, op, &request)

static MMI32 add(MMI32 a, MMI32 b)
{
    return mm_signed_word((MMU32)a + (MMU32)b);
}

static MMI32 subtract(MMI32 a, MMI32 b)
{
    return mm_signed_word((MMU32)a - (MMU32)b);
}

static MMI32 bound(MMI32 value, MMI32 low, MMI32 limit)
{
    return value < low ? low : value >= limit ? subtract(limit, 1) : value;
}

static int empty(const MMTextBoxBounds *rect)
{
    return rect->left >= rect->right || rect->top >= rect->bottom;
}

static int equal(const MMTextBoxBounds *a, const MMTextBoxBounds *b)
{
    return empty(a) ? empty(b) :
           a->left == b->left && a->top == b->top && a->right == b->right && a->bottom == b->bottom;
}

void mm_text_box_border_geometry(const MMTextBoxBounds *source, MMTextBoxBounds *outline, MMTextBoxBounds handles[8])
{
    static const unsigned columns[] = {0, 1, 2, 0, 2, 0, 1, 2};
    static const unsigned rows[] = {0, 0, 0, 1, 1, 2, 2, 2};
    MMI32 x[3], y[3];
    unsigned i;
    enum { inset = MM_BOX_BORDER_WIDTH / 2 };
    x[0] = source->left;
    x[1] = subtract(subtract(source->right, source->left), MM_BOX_BORDER_WIDTH) / 2;
    x[2] = subtract(source->right, MM_BOX_BORDER_WIDTH);
    y[0] = source->top;
    y[1] = subtract(subtract(source->bottom, source->top), MM_BOX_BORDER_WIDTH) / 2;
    y[2] = subtract(source->bottom, MM_BOX_BORDER_WIDTH);
    outline->left = add(source->left, inset);
    outline->top = add(source->top, inset);
    outline->right = subtract(source->right, inset);
    outline->bottom = subtract(source->bottom, inset);
    for (i = 0; i < 8; ++i)
    {
        handles[i].left = x[columns[i]];
        handles[i].top = y[rows[i]];
        handles[i].right = add(handles[i].left, MM_BOX_BORDER_WIDTH);
        handles[i].bottom = add(handles[i].top, MM_BOX_BORDER_WIDTH);
    }
}

MMTextBoxHandle mm_text_box_border_handle(const MMTextBoxBounds *local, MMI32 x, MMI32 y)
{
    int left = x < MM_BOX_BORDER_WIDTH;
    int top = y < MM_BOX_BORDER_WIDTH;
    int right = x > subtract(local->right, MM_BOX_BORDER_WIDTH);
    int bottom = y > subtract(local->bottom, MM_BOX_BORDER_WIDTH);
    MMI32 width = subtract(local->right, local->left), height = subtract(local->bottom, local->top);
    if (left && top) return MM_BOX_HANDLE_UP_LEFT;
    if (right && bottom) return MM_BOX_HANDLE_DOWN_RIGHT;
    if (right && top) return MM_BOX_HANDLE_UP_RIGHT;
    if (left && bottom) return MM_BOX_HANDLE_DOWN_LEFT;
    if (x >= subtract(width, MM_BOX_BORDER_WIDTH) / 2 && x <= add(width, MM_BOX_BORDER_WIDTH) / 2)
    {
        if (top) return MM_BOX_HANDLE_UP;
        if (bottom) return MM_BOX_HANDLE_DOWN;
    }
    if (y >= subtract(height, MM_BOX_BORDER_WIDTH) / 2 && y <= add(height, MM_BOX_BORDER_WIDTH) / 2)
    {
        if (left) return MM_BOX_HANDLE_LEFT;
        if (right) return MM_BOX_HANDLE_RIGHT;
    }
    return MM_BOX_HANDLE_MOVE;
}

int mm_text_box_border_cursor(int tool, const MMTextBoxBounds *local, MMI32 x, MMI32 y)
{
    static const int cursors[] = {
        MM_BOX_TOOL_VERTICAL, MM_BOX_TOOL_RISING, MM_BOX_TOOL_HORIZONTAL, MM_BOX_TOOL_FALLING,
        MM_BOX_TOOL_VERTICAL, MM_BOX_TOOL_RISING, MM_BOX_TOOL_HORIZONTAL, MM_BOX_TOOL_FALLING, MM_BOX_TOOL_MOVE
    };
    if (tool == MM_BOX_TOOL_DELETE || mm_text_box_tool_clipboard(tool) != MM_BOX_CLIP_UNKNOWN)
        return tool;
    return cursors[mm_text_box_border_handle(local, x, y)];
}

int mm_text_box_border_hits(int tool, int text_mode, int selected)
{
    return mm_text_box_tool_hits(tool, text_mode) &&
           (selected || (tool != MM_BOX_TOOL_STORY && tool != MM_BOX_TOOL_CREDIT));
}

static void offset(MMTextBoxBounds *rect, MMI32 x, MMI32 y)
{
    rect->left = add(rect->left, x);
    rect->top = add(rect->top, y);
    rect->right = add(rect->right, x);
    rect->bottom = add(rect->bottom, y);
}

static MMI32 pin_axis(MMI32 start, MMI32 end, MMI32 low, MMI32 high)
{
    MMI32 pin_start = subtract(low, start), pin_end = subtract(high, end);
    if (pin_end > 0)
        pin_end = 0;
    return pin_start > pin_end ? pin_start : pin_end;
}

static void drag_bounds(MMTextBoxBorder *border, const MMTextBoxBorderInput *input, MMTextBoxBounds *rect)
{
    const MMTextBoxBounds *limit = &input->workspace;
    MMI32 x = subtract(input->parent_x, border->previous_x);
    MMI32 y = subtract(input->parent_y, border->previous_y);
    MMTextBoxBounds previous = *rect;
    switch (border->handle)
    {
    case MM_BOX_HANDLE_DOWN:
    case MM_BOX_HANDLE_DOWN_RIGHT:
    case MM_BOX_HANDLE_DOWN_LEFT:
        rect->bottom = bound(add(previous.bottom, y), add(rect->top, MM_BOX_BORDER_MIN_HEIGHT), add(limit->bottom, 1));
        border->previous_y = add(border->previous_y, subtract(rect->bottom, previous.bottom));
        break;
    case MM_BOX_HANDLE_UP:
    case MM_BOX_HANDLE_UP_RIGHT:
    case MM_BOX_HANDLE_UP_LEFT:
        rect->top = bound(add(previous.top, y), limit->top, add(subtract(rect->bottom, MM_BOX_BORDER_MIN_HEIGHT), 1));
        border->previous_y = add(border->previous_y, subtract(rect->top, previous.top));
        break;
    default:
        break;
    }
    switch (border->handle)
    {
    case MM_BOX_HANDLE_RIGHT:
    case MM_BOX_HANDLE_DOWN_RIGHT:
    case MM_BOX_HANDLE_UP_RIGHT:
        rect->right = bound(add(previous.right, x), add(rect->left, MM_BOX_BORDER_MIN_WIDTH), add(limit->right, 1));
        border->previous_x = add(border->previous_x, subtract(rect->right, previous.right));
        break;
    case MM_BOX_HANDLE_LEFT:
    case MM_BOX_HANDLE_DOWN_LEFT:
    case MM_BOX_HANDLE_UP_LEFT:
        rect->left = bound(add(previous.left, x), limit->left, add(subtract(rect->right, MM_BOX_BORDER_MIN_WIDTH), 1));
        border->previous_x = add(border->previous_x, subtract(rect->left, previous.left));
        break;
    case MM_BOX_HANDLE_MOVE:
        offset(rect, x, y);
        offset(rect, pin_axis(rect->left, rect->right, limit->left, limit->right),
                     pin_axis(rect->top, rect->bottom, limit->top, limit->bottom));
        border->previous_x = add(border->previous_x, subtract(rect->left, previous.left));
        border->previous_y = add(border->previous_y, subtract(rect->top, previous.top));
        break;
    default:
        break;
    }
}

static int select_caption(void *caption, const MMSceneContentServices *scene, void *context)
{
    (void)context;
    if (scene->selection.owner->selected_text != caption)
        mm_scene_select_text(caption, &scene->selection);
    return 1;
}

static int caption_index(void *caption, const MMSceneContentServices *scene, void *context)
{
    *(MMI32 *)context = mm_scene_caption_index(scene->events.owner, caption);
    return 1;
}

static int read_index(MMTextBoxBorderRequest *request, const MMTextBoxBorderServices *services)
{
    if (services->with_scene)
        return services->with_scene(services->context, caption_index, &request->index);
    return services->call(services->context, MM_BOX_BORDER_INDEX, request);
}

static int remove_caption(void *caption, const MMSceneContentServices *scene, void *context)
{
    (void)context;
    return mm_scene_text_remove_undo(caption, scene);
}

static int add_undo(const MMTextBoxBounds *original, const MMTextBoxBorderServices *services)
{
    MMTextBoxBorderRequest request = {0};
    int result = 0;
    TRY(CALL(MM_BOX_BORDER_NEW_UNDO));
    if (request.undo)
    {
        TRY(read_index(&request, services));
        request.bounds = *original;
        result = CALL(MM_BOX_BORDER_ADD_UNDO);
        TRY(result);
    }
    if (!result)
    {
        TRY(CALL(MM_BOX_BORDER_UNDO_ERROR));
        TRY(CALL(MM_BOX_BORDER_CLEAR_UNDO));
    }
    if (request.undo)
        TRY(CALL(MM_BOX_BORDER_RELEASE_UNDO));
    return 1;
}

static int press(MMTextBoxBorder *border, MMI32 *pressed_index, const MMTextBoxBorderInput *input,
                 const MMTextBoxBorderServices *services)
{
    MMTextBoxBorderRequest request = {0};
    int selected;
    TRY(CALL(MM_BOX_BORDER_EXPECT_CAPTURE));
    if (services->with_scene)
        TRY(services->with_scene(services->context, select_caption, NULL));
    else
    {
        selected = CALL(MM_BOX_BORDER_SELECTED);
        TRY(selected);
        if (!selected)
            TRY(CALL(MM_BOX_BORDER_SELECT));
    }
    TRY(read_index(&request, services));
    *pressed_index = request.index;
    request.value = 1;
    TRY(CALL(MM_BOX_BORDER_CLICK));
    TRY(CALL(MM_BOX_BORDER_TOOL));
    if (request.value == MM_BOX_TOOL_DELETE)
    {
        TRY(CALL(MM_BOX_BORDER_DELETE_SOUND));
        if (services->with_scene)
            TRY(services->with_scene(services->context, remove_caption, NULL));
        else
            TRY(CALL(MM_BOX_BORDER_REMOVE));
        return 1;
    }
    if (mm_text_box_tool_clipboard(request.value) == MM_BOX_CLIP_UNKNOWN)
    {
        TRY(CALL(MM_BOX_BORDER_LOCAL));
        border->handle = mm_text_box_border_handle(&request.bounds, input->x, input->y);
        TRY(CALL(MM_BOX_BORDER_PARENT));
        border->original = request.bounds;
        border->previous_x = input->parent_x;
        border->previous_y = input->parent_y;
        TRY(CALL(MM_BOX_BORDER_HIDE_CURSOR));
    }
    TRY(CALL(MM_BOX_BORDER_CAPTURE));
    return 1;
}

static int drag(MMTextBoxBorder *border, const MMTextBoxBorderInput *input, int held,
                const MMTextBoxBorderServices *services)
{
    MMTextBoxBorderRequest request = {0};
    MMTextBoxBounds previous;
    int minimized;
    TRY(CALL(MM_BOX_BORDER_PARENT));
    previous = request.bounds;
    drag_bounds(border, input, &request.bounds);
    request.x = border->previous_x;
    request.y = border->previous_y;
    TRY(CALL(MM_BOX_BORDER_WARP));
    if (!equal(&request.bounds, &previous))
    {
        minimized = CALL(MM_BOX_BORDER_MINIMIZED);
        TRY(minimized);
        if (!minimized)
        {
            if (services->with_runtime)
            {
                TRY(CALL(MM_BOX_BORDER_POSITION_VIEW));
                TRY(services->with_runtime(services->context, mm_text_box_apply_bounds, &request.bounds));
            }
            else
                TRY(CALL(MM_BOX_BORDER_SET_BOUNDS));
        }
    }
    if (!held && !border->floating)
    {
        /* The original release compares parent-space start to local bounds. */
        TRY(CALL(MM_BOX_BORDER_LOCAL));
        if (!equal(&border->original, &request.bounds))
            TRY(add_undo(&border->original, services));
        TRY(read_index(&request, services));
        request.value = 0;
        TRY(CALL(MM_BOX_BORDER_CLICK));
        TRY(CALL(MM_BOX_BORDER_END_CAPTURE));
        TRY(CALL(MM_BOX_BORDER_SHOW_CURSOR));
    }
    return 1;
}

int mm_text_box_border_track(MMTextBoxBorder *border, MMI32 *pressed_index, const MMTextBoxBorderInput *input,
                             const MMTextBoxBorderServices *services)
{
    MMTextBoxBorderRequest request = {0};
    int action, held = (input->pointer & MM_BOX_POINTER_HELD) != 0;
    if (border->floating && held)
    {
        border->floating = 0;
        TRY(CALL(MM_BOX_BORDER_END_CAPTURE));
        TRY(CALL(MM_BOX_BORDER_SHOW_CURSOR));
        TRY(read_index(&request, services));
        request.value = 1;
        TRY(CALL(MM_BOX_BORDER_CLICK));
        return 1;
    }
    if (input->pointer & MM_BOX_POINTER_DOWN)
        return press(border, pressed_index, input, services);
    TRY(CALL(MM_BOX_BORDER_TOOL));
    if (request.value == MM_BOX_TOOL_DELETE)
        return 1;
    action = mm_text_box_tool_clipboard(request.value);
    request.value = 1;
    TRY(CALL(MM_BOX_BORDER_EXPECT_CAPTURE));
    if (action == MM_BOX_CLIP_UNKNOWN)
        return drag(border, input, held, services);
    if (!held)
    {
        request.index = *pressed_index;
        request.value = 0;
        if (action == MM_BOX_CLIP_PASTE)
        {
            TRY(CALL(MM_BOX_BORDER_CLICK));
            TRY(CALL(MM_BOX_BORDER_END_CAPTURE));
        }
        else
        {
            request.value = action;
            TRY(CALL(MM_BOX_BORDER_CLIPBOARD));
            TRY(CALL(MM_BOX_BORDER_END_CAPTURE));
            request.index = *pressed_index;
            request.value = 0;
            TRY(CALL(MM_BOX_BORDER_CLICK));
        }
    }
    return 1;
}

int mm_text_box_border_attach(MMTextBoxBorder *border, const MMTextBoxBorderServices *services)
{
    MMTextBoxBorderRequest request = {0};
    border->floating = 1;
    border->handle = MM_BOX_HANDLE_MOVE;
    TRY(CALL(MM_BOX_BORDER_PARENT));
    border->original = request.bounds;
    request.x = border->previous_x = request.bounds.left;
    request.y = border->previous_y = request.bounds.top;
    TRY(CALL(MM_BOX_BORDER_ENABLE_MOVE));
    TRY(CALL(MM_BOX_BORDER_WARP));
    TRY(CALL(MM_BOX_BORDER_HIDE_CURSOR));
    TRY(CALL(MM_BOX_BORDER_CAPTURE));
    return 1;
}
