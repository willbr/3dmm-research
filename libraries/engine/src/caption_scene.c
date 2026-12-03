#include "mm/caption_scene.h"
#include "mm/caption_raster.h"
#include "mm/preview_media.h"
#include <stdlib.h>
#include <string.h>

enum { CAPTION_SCENE_BUDGET = 128UL * 1024UL * 1024UL };
enum { CAPTION_RASTER_BUDGET = 64UL * 1024UL * 1024UL };

static void clear_caption(MMStoredCaption *caption)
{
    MMCaptionInput *layout = &caption->source.layout;
    size_t i;
    mm_caption_runs_clear(&caption->runs);
    for (i = 0; i < layout->properties; ++i)
        free((void *)caption->properties[i].font.name);
    free(caption->properties);
    free((void *)layout->font.name);
    free((void *)layout->text);
}

static void clear_rows(MMStoredCaption *rows, size_t count)
{
    size_t i;
    for (i = 0; i < count; ++i)
        clear_caption(rows + i);
    free(rows);
}

static void *copy_bytes(const void *bytes, size_t size)
{
    void *copy = malloc(size);
    if (copy)
        memcpy(copy, bytes, size);
    return copy;
}

static void read_property(const void *p, size_t row, MMCaptionProperty *out)
{
    *out = ((const MMCaptionProperty *)p)[row];
}

static int copy_caption(MMStoredCaption *caption, const MMCaptionSource *source)
{
    const MMCaptionInput *value = &source->layout;
    MMCaptionInput *layout = &caption->source.layout;
    size_t i;
    caption->source = *source;
    layout->font.name = NULL;
    layout->text = NULL;
    layout->properties = 0;
    layout->property = read_property;
    layout->property_context = NULL;
    if (value->font.length && !(layout->font.name = copy_bytes(value->font.name, value->font.length)))
        return MM_CAPTION_RUNS_MEMORY;
    if (value->length &&
        (value->length > (size_t)-1 / sizeof(*value->text) ||
         !(layout->text = copy_bytes(value->text, value->length * sizeof(*value->text)))))
        return MM_CAPTION_RUNS_MEMORY;
    if (value->properties)
    {
        if (value->properties > (size_t)-1 / sizeof(*caption->properties) ||
            !(caption->properties = calloc(value->properties, sizeof(*caption->properties))))
            return MM_CAPTION_RUNS_MEMORY;
        layout->property_context = caption->properties;
    }
    for (i = 0; i < value->properties; ++i)
    {
        MMCaptionProperty row;
        value->property(value->property_context, i, &row);
        if (row.font.length)
        {
            row.font.name = copy_bytes(row.font.name, row.font.length);
            if (!row.font.name)
                return MM_CAPTION_RUNS_MEMORY;
        }
        else
            row.font.name = NULL;
        caption->properties[layout->properties++] = row;
    }
    return 0;
}

static void read_row(void *p, size_t i, MMCaptionRowInput *row)
{
    const MMCaptionSource *source = &((const MMStoredCaption *)p)[i].source;
    row->first = source->first;
    row->end = source->end;
    row->bounds = source->layout.box;
    row->chunk = source->chunk;
    row->story = source->story;
}

int mm_caption_scene_init(MMCaptionScene *scene)
{
    memset(scene, 0, sizeof(*scene));
    return mm_caption_presentation_init(&scene->presentation, NULL);
}

void mm_caption_scene_clear_draft(MMCaptionScene *scene)
{
    if (scene->draft)
    {
        clear_caption(scene->draft);
        free(scene->draft);
        scene->draft = NULL;
    }
    scene->presentation.draft_scroll = 0;
}

void mm_caption_scene_clear(MMCaptionScene *scene)
{
    mm_caption_scene_clear_draft(scene);
    clear_rows(scene->rows, scene->count);
    scene->rows = NULL;
    scene->count = scene->capacity = 0;
    mm_caption_presentation_clear(&scene->presentation);
}

void mm_caption_scene_dispose(MMCaptionScene *scene)
{
    mm_caption_scene_clear(scene);
    mm_caption_presentation_dispose(&scene->presentation);
}

int mm_caption_scene_load(MMCaptionScene *scene, size_t count, const void *p, MMCaptionRead *read)
{
    MMStoredCaption *rows = NULL;
    size_t i;
    int status;
    if (count &&
        (count > (size_t)-1 / sizeof(*rows) || !(rows = calloc(count, sizeof(*rows)))))
        return MM_CAPTION_RUNS_MEMORY;
    for (i = 0; i < count; ++i)
    {
        MMCaptionSource source;
        status = read(p, i, &source) ? copy_caption(rows + i, &source) : MM_CAPTION_LAYOUT_FAILED;
        if (status)
        {
            clear_rows(rows, i + 1);
            return status;
        }
    }
    if (!mm_caption_presentation_load(&scene->presentation, count, read_row, rows))
    {
        clear_rows(rows, count);
        return MM_CAPTION_RUNS_MEMORY;
    }
    mm_caption_scene_clear_draft(scene);
    clear_rows(scene->rows, scene->count);
    scene->rows = rows;
    scene->count = scene->capacity = count;
    return 0;
}

static void take_caption(MMStoredCaption *row, MMPreviewOwnedCaption *caption)
{
    const MMPreviewCaptionData *data = &caption->data;
    MMCaptionInput *layout;
    row->source.first = data->first;
    row->source.end = data->end;
    row->source.chunk = caption->chunk;
    row->source.background = data->background;
    row->source.story = data->story;
    row->properties = caption->properties;
    layout = &row->source.layout;
    layout->box.left = data->left;
    layout->box.top = data->top;
    layout->box.right = data->right;
    layout->box.bottom = data->bottom;
    layout->pixels = data->font_size;
    layout->font = caption->font;
    layout->text = caption->text;
    layout->length = caption->length;
    layout->properties = caption->property_count;
    layout->property_context = row->properties;
    layout->property = read_property;
    memset(caption, 0, sizeof(*caption));
}

int mm_caption_scene_take(MMCaptionScene *scene, MMPreviewOwnedCaption *caption)
{
    MMStoredCaption *row;
    if (scene->count == scene->capacity)
    {
        const size_t limit = (size_t)-1 / sizeof(*scene->rows);
        size_t capacity = scene->capacity;
        if (capacity == limit)
            return -1;
        capacity = capacity ? (capacity <= limit / 2 ? 2 * capacity : limit) : 8;
        row = realloc(scene->rows, capacity * sizeof(*row));
        if (!row)
            return -1;
        scene->rows = row;
        scene->capacity = capacity;
    }
    row = &scene->rows[scene->count++];
    memset(row, 0, sizeof(*row));
    take_caption(row, caption);
    return 1;
}

int mm_caption_scene_publish(MMCaptionScene *scene, MMI32 frame)
{
    if (!mm_caption_presentation_load(&scene->presentation, scene->count, read_row, scene->rows))
        return MM_CAPTION_RUNS_MEMORY;
    mm_caption_presentation_observe(&scene->presentation, frame);
    return 0;
}

static int publish_draft(MMCaptionScene *scene, MMStoredCaption *draft, int status,
                         const MMCaptionFonts *fonts)
{
    const MMI32 scroll = scene->presentation.draft_scroll;
    const MMTextBoxBounds *box;
    mm_caption_scene_clear_draft(scene);
    scene->draft = draft;
    if (!status)
        status = mm_caption_runs_layout(&scene->draft->runs, &scene->draft->source.layout, fonts,
                                            &scene->mask_bytes, CAPTION_SCENE_BUDGET, 1);
    if (status)
        mm_caption_scene_clear_draft(scene);
    else
    {
        box = &draft->source.layout.box;
        mm_caption_presentation_draft(&scene->presentation, scroll, draft->runs.height, box->top, box->bottom);
    }
    return status;
}

int mm_caption_scene_draft(MMCaptionScene *scene, const MMCaptionSource *source, const MMCaptionFonts *fonts)
{
    MMStoredCaption *draft = calloc(1, sizeof(*draft));
    const int status = draft ? copy_caption(draft, source) : MM_CAPTION_RUNS_MEMORY;
    return publish_draft(scene, draft, status, fonts);
}

int mm_caption_scene_draft_owned(MMCaptionScene *scene, MMPreviewOwnedCaption *source,
                                    const MMCaptionFonts *fonts)
{
    MMStoredCaption *draft = calloc(1, sizeof(*draft));
    if (draft)
        take_caption(draft, source);
    return publish_draft(scene, draft, draft ? 0 : MM_CAPTION_RUNS_MEMORY, fonts);
}

int mm_caption_scene_layout(MMCaptionScene *scene, MMStoredCaption *caption, const MMCaptionFonts *fonts)
{
    return mm_caption_runs_layout(&caption->runs, &caption->source.layout, fonts,
                                      &scene->mask_bytes, CAPTION_SCENE_BUDGET, 0);
}

int mm_caption_scene_measure(const MMCaptionSource *source, const MMCaptionFonts *fonts, MMI32 *height)
{
    size_t bytes = 0;
    MMCaptionRuns runs = {0};
    const int status = mm_caption_runs_layout(&runs, &source->layout, fonts, &bytes, CAPTION_SCENE_BUDGET, 0);
    if (!status)
        *height = runs.height;
    mm_caption_runs_clear(&runs);
    return status;
}

MMStoredCaption *mm_caption_scene_row(MMCaptionScene *scene, size_t row)
{
    return row ? scene->rows + row - 1 : scene->draft;
}

typedef struct CaptionMeasurePass
{
    MMCaptionScene *scene;
    const MMCaptionFonts *fonts;
    int status;
} CaptionMeasurePass;

static int measure_row(void *p, size_t row, MMI32 *height)
{
    CaptionMeasurePass *pass = p;
    MMStoredCaption *caption = mm_caption_scene_row(pass->scene, row);
    pass->status = mm_caption_scene_layout(pass->scene, caption, pass->fonts);
    if (pass->status)
        return 0;
    *height = caption->runs.height;
    return 1;
}

int mm_caption_scene_measure_scroll(MMCaptionScene *scene, MMI32 frame, const MMCaptionFonts *fonts,
                                        int *needs_scroll)
{
    CaptionMeasurePass pass;
    pass.scene = scene;
    pass.fonts = fonts;
    pass.status = MM_CAPTION_LAYOUT_FAILED;
    if (!mm_caption_presentation_measure(&scene->presentation, frame, needs_scroll, &pass, measure_row))
        return pass.status;
    return 0;
}

const MMCaptionCaretStop *mm_caption_scene_stops(const MMCaptionScene *scene, int *count, int *scroll)
{
    const MMStoredCaption *draft = scene->draft;
    *scroll = scene->presentation.draft_scroll;
    *count = draft ? (int)draft->runs.stop_count : 0;
    return *count ? mm_caption_runs_stops(&draft->runs) : NULL;
}

int mm_caption_scene_caret(MMCaptionScene *scene, MMI32 offset)
{
    const MMStoredCaption *draft = scene->draft;
    return draft && mm_caption_runs_caret(&draft->runs, &scene->presentation, offset,
                                              draft->source.layout.box.top, draft->source.layout.box.bottom);
}

typedef struct CaptionPaintPass
{
    MMCaptionScene *scene;
    const MMCaptionScenePaint *paint;
    int status;
} CaptionPaintPass;

static MMU32 paint_colour(void *p, MMU32 colour)
{
    const MMCaptionScenePaint *paint = ((const CaptionPaintPass *)p)->paint;
    return paint->colour(paint->palette, colour);
}

static int paint_raster(void *p, const MMCaptionRun *run, int scale, MMCaptionRaster *out)
{
    CaptionPaintPass *pass = p;
    const int status = mm_caption_raster_get(pass->paint->rasters, run, scale, CAPTION_RASTER_BUDGET,
                                                  pass->paint->fonts, out);
    switch (status)
    {
    case MM_CAPTION_RASTER_OK: return 1;
    case MM_CAPTION_RASTER_MEMORY: pass->status = MM_CAPTION_RUNS_MEMORY; break;
    case MM_CAPTION_RASTER_METRICS: pass->status = MM_CAPTION_SCENE_RASTER_METRICS; break;
    case MM_CAPTION_RASTER_SOURCE: pass->status = MM_CAPTION_SCENE_RASTER_SOURCE; break;
    default: pass->status = MM_CAPTION_LAYOUT_FAILED; break;
    }
    return 0;
}

static int paint_row(void *p, size_t row, MMI32 scroll, MMCaptionCanvas *canvas)
{
    CaptionPaintPass *pass = p;
    MMStoredCaption *caption = mm_caption_scene_row(pass->scene, row);
    const MMTextBoxBounds *box = &caption->source.layout.box;
    MMCaptionPaintServices services = {NULL, paint_colour, paint_raster};
    if (!mm_caption_box_visible(box))
        return 1;
    pass->status = mm_caption_scene_layout(pass->scene, caption, pass->paint->fonts);
    if (pass->status)
        return 0;
    services.context = pass;
    return mm_caption_runs_paint(&caption->runs, canvas, box, scroll, caption->source.background, &services);
}

int mm_caption_scene_paint(MMCaptionScene *scene, MMI32 frame, const MMU32 *hidden, int edit_draft,
                               const MMCaptionOutput *output, const MMCaptionScenePaint *paint)
{
    CaptionPaintPass pass;
    int status;
    pass.scene = scene;
    pass.paint = paint;
    pass.status = MM_CAPTION_LAYOUT_FAILED;
    status = mm_caption_presentation_paint(&scene->presentation, frame, hidden, edit_draft && scene->draft,
                                          output, &pass, paint_row);
    if (status == MM_CAPTION_PAINT_MEMORY)
        return MM_CAPTION_RUNS_MEMORY;
    return status == MM_CAPTION_PAINT_OK ? 0 : pass.status;
}
