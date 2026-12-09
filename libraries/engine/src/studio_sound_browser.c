#include "mm/studio_sound_browser.h"
#include "mm/movie_session.h"
#include "mm/sound_resource.h"
#include "mm/string_wire.h"

#define SOUND_CALL(operation) s->effect(s->context, MM_STUDIO_SOUND_BROWSER_##operation, request)
#define SOUND_TRY(operation) do { status = SOUND_CALL(operation); if (status < 0) return status; } while (0)

static int sound_style_valid(MMI32 style)
{
    return style >= MM_SOUND_STYLE_EFFECT && style <= MM_SOUND_STYLE_MUSIC;
}

int mm_studio_sound_preview(MMI32 source, MMU32 number, MMResourceCache *cache,
                            const MMStudioSoundBrowserServices *s)
{
    MMStudioSoundBrowserRequest sound = {0};
    MMStudioSoundBrowserRequest *request = &sound;
    const MMSoundResource *resource;
    MMSoundOwner *owner;
    int status;
    sound.tag.sid = source;
    sound.tag.cache = source == 0 ? cache : NULL;
    sound.tag.type = MM_SOUND_TYPE;
    sound.tag.number = number;
    if (!mm_tag_cache_file(&sound.tag, 1))
        return 0;
    status = mm_sound_lookup_status(&sound.tag, NULL, &s->lookup, &owner);
    if (status > 0)
    {
        resource = &mm_sound_owner_state(owner)->resource;
        sound.preview.sound = owner;
        sound.preview.style = resource->style;
        sound.preview.volume = resource->volume;
        sound.preview.priority = 1;
        status = SOUND_CALL(PLAY_PREVIEW);
    }
    mm_sound_owner_release(owner);
    return status;
}

static int choose_tool_tag(MMStudioSoundBrowserRequest *request, const MMStudioSoundBrowserServices *s)
{
    int status, loop;
    request->value = MM_STUDIO_SOUND_LOOP_BUTTON;
    SOUND_TRY(READ_BUTTON);
    loop = status == MM_STUDIO_SOUND_BUTTON_SELECTED;
    request->value = MM_STUDIO_SOUND_ATTACH_BUTTON;
    SOUND_TRY(READ_BUTTON);
    if (!loop && (status != MM_STUDIO_SOUND_BUTTON_SELECTED || request->style == MM_SOUND_STYLE_MUSIC))
    {
        request->value = MM_STUDIO_SOUND_ONCE_BUTTON;
        SOUND_TRY(READ_BUTTON);
        if (status == MM_STUDIO_SOUND_BUTTON_IDLE)
            SOUND_TRY(QUEUE_PLAY_ONCE);
    }
    return SOUND_CALL(SET_TOOL_TAG);
}

int mm_studio_sound_choose(MMI32 style, MMI32 source, MMU32 number, MMResourceCache **cache,
                           const MMStudioSoundBrowserServices *s)
{
    MMStudioSoundBrowserRequest sound = {0};
    MMStudioSoundBrowserRequest *request = &sound;
    int status;
    SOUND_TRY(FIND_VIEW);
    if (!status)
        return 0;
    sound.style = style;
    sound.tag.sid = source;
    sound.tag.type = MM_SOUND_TYPE;
    sound.tag.number = number;
    if (source == 0)
    {
        sound.resources = *cache;
        status = SOUND_CALL(ENSURE_CACHE);
        *cache = sound.resources;
        if (status <= 0)
            return status;
        if (!sound.resources || !mm_tag_open(&sound.tag, sound.resources, NULL, s->tags))
            return 0;
    }
    status = choose_tool_tag(request, s);
    mm_tag_close(&sound.tag, s->tags);
    return status;
}

static int end_busy(MMStudioSoundBrowserRequest *request, int status, const MMStudioSoundBrowserServices *s)
{
    int closed;
    request->value = 0;
    closed = SOUND_CALL(BUSY);
    return status < 0 || closed > 0 ? status : closed;
}

static int copy_sound(void *context, const MMMovieSoundServices *movie)
{
    MMStudioSoundBrowserRequest *request = context;
    return mm_movie_sound_copy(request->resources, request->tag.number, &request->tag.number, movie);
}

int mm_studio_sound_copy_choice(MMI32 style, MMI32 source, MMU32 number, MMResourceCache *cache,
                                const MMStudioSoundBrowserServices *s)
{
    MMStudioSoundBrowserRequest sound = {0};
    MMStudioSoundBrowserRequest *request = &sound;
    int status;
    if (!sound_style_valid(style) || !cache)
        return 0;
    sound.style = style;
    sound.resources = cache;
    sound.tag.sid = source;
    sound.tag.type = MM_SOUND_TYPE;
    sound.tag.number = number;
    sound.value = 1;
    status = SOUND_CALL(BUSY);
    if (!status)
        return 0;
    if (status > 0)
        status = s->with_sound_save(s->context, copy_sound, request);
    status = end_busy(request, status, s);
    return status > 0 ? SOUND_CALL(HIGHLIGHT_COPY) : status;
}

static int probe_import_movie(MMStudioSoundBrowserRequest *request, const MMStudioSoundBrowserServices *s)
{
    MMMovieSessionGraph graph = mm_movie_cache_graph(request->resources);
    MMChunkAccess chunks;
    MMChunkEntry entry;
    MMSoundOwner *sound;
    MMU32 index;
    int status, matches;
    status = mm_movie_graph_root(&graph, NULL, NULL, NULL);
    if (status != MM_MOVIE_OK)
    {
        request->value = status;
        return SOUND_CALL(REPORT_OPEN_FAILURE);
    }
    chunks = mm_resource_cache_chunks(request->resources);
    status = mm_chunk_find(&chunks, MM_SOUND_TYPE, 0, &index);
    if (status != MM_CHUNK_OK && status != MM_CHUNK_NOT_FOUND)
        return 0;
    request->tag.cache = request->resources;
    for (; index < chunks.count; ++index)
    {
        if (mm_chunk_at(&chunks, index, &entry) != MM_CHUNK_OK)
            return 0;
        if (entry.type != MM_SOUND_TYPE)
            break;
        request->tag.number = entry.number;
        status = mm_sound_lookup_status(&request->tag, request->resources, &s->lookup, &sound);
        matches = status > 0 && !mm_sound_owner_state(sound)->invalid &&
                  mm_sound_owner_state(sound)->resource.style == request->style;
        mm_sound_owner_release(sound);
        if (status <= 0)
            return status;
        if (matches)
            return SOUND_CALL(LAUNCH_IMPORT);
    }
    return SOUND_CALL(NO_MATCHING_SOUNDS);
}

typedef struct BrowserSoundImport
{
    MMStudioSoundBrowserRequest *request;
    MMSoundFileImport file;
} BrowserSoundImport;

static int import_sound(void *context, const MMMovieSoundServices *movie)
{
    BrowserSoundImport *input = context;
    MMStudioSoundBrowserRequest *request = input->request;
    return mm_movie_sound_import(&input->file, request->style, &request->tag.number, movie);
}

int mm_studio_sound_choose_file(MMI32 style, MMStudioSoundFileKind kind, const MMFilenameValue *file,
                               const MMFilenameValueHost *filenames, const MMStudioSoundBrowserServices *s)
{
    MMStudioSoundBrowserRequest sound = {0};
    MMStudioSoundBrowserRequest *request = &sound;
    int status;
    if (!sound_style_valid(style))
        return 0;
    sound.style = style;
    sound.tag.type = MM_SOUND_TYPE;
    sound.value = 1;
    status = SOUND_CALL(BUSY);
    if (!status)
        return 0;
    if (status > 0 && kind == MM_STUDIO_SOUND_FILE_MOVIE)
    {
        status = SOUND_CALL(OPEN_MOVIE);
        if (status > 0)
            status = probe_import_movie(request, s);
    }
    else if (status > 0)
    {
        if ((kind == MM_STUDIO_SOUND_FILE_MIDI) == (style == MM_SOUND_STYLE_MUSIC))
        {
            BrowserSoundImport input = {0};
            input.request = request;
            status = s->open_sound_file(s->context, &input.file);
            if (status > 0)
                status = s->with_sound_save(s->context, import_sound, &input);
            if (status > 0)
            {
                unsigned short counted[MM_STRING_MAX + 2];
                MMStringValue name = {0};
                name.buffer = counted;
                name.unit = file->path.unit;
                mm_filename_get_leaf(file, filenames, &name);
                sound.name = &name;
                status = SOUND_CALL(ADD_FILE_ENTRY);
                sound.name = NULL;
            }
        }
        else
            status = 0;
    }
    status = end_busy(request, status, s);
    if (sound.resources)
        mm_resource_cache_release(sound.resources);
    return status;
}

static int remove_list_entry(long count, MMStudioSoundBrowserRequest *request, const MMStudioSoundBrowserServices *s)
{
    int status;
    SOUND_TRY(REMOVE_ROW);
    --count;
    for (; request->index < count; ++request->index)
    {
        SOUND_TRY(READ_ROW);
        if (!status)
            return 0;
        --request->name_index;
        SOUND_TRY(SET_NAME_INDEX);
    }
    return 1;
}

static int refresh_list_entry(long stock_count, int invalid, MMI32 style, MMStudioSoundBrowserRequest *request,
                              const MMStudioSoundBrowserServices *s)
{
    long count;
    int status;
    SOUND_TRY(LIST_COUNT);
    count = request->index;
    for (request->index = stock_count; request->index < count; ++request->index)
    {
        SOUND_TRY(READ_ROW);
        if (!status)
            return 0;
        if (request->row_number == request->tag.number)
            return invalid ? remove_list_entry(count, request, s) : 1;
    }
    if (!invalid && style == request->style)
    {
        unsigned short counted[MM_STRING_MAX + 2];
        MMStringValue name = {0};
        name.buffer = counted;
        name.unit = s->name_unit;
        if (mm_resource_cache_name_value(request->tag.cache, request->tag.type, request->tag.number, &name))
        {
            request->name = &name;
            status = SOUND_CALL(ADD_ARCHIVE_ENTRY);
            request->name = NULL;
            if (status < 0)
                return status;
        }
    }
    return 1;
}

int mm_studio_sound_refresh(MMI32 style, MMResourceCache *cache, long stock_count,
                            const MMStudioSoundBrowserServices *s)
{
    MMStudioSoundBrowserRequest sound = {0};
    MMStudioSoundBrowserRequest *request = &sound;
    const MMChunkAccess chunks = mm_resource_cache_chunks(cache);
    MMChunkEntry entry;
    MMSoundOwner *owner;
    MMU32 row;
    int status;
    status = mm_chunk_find(&chunks, MM_SOUND_TYPE, 0, &row);
    if (status != MM_CHUNK_OK && status != MM_CHUNK_NOT_FOUND)
        return 0;
    sound.style = style;
    sound.tag.cache = cache;
    sound.tag.type = MM_SOUND_TYPE;
    for (; row < chunks.count; ++row)
    {
        if (mm_chunk_at(&chunks, row, &entry) != MM_CHUNK_OK)
            return 0;
        if (entry.type != MM_SOUND_TYPE)
            break;
        sound.tag.number = entry.number;
        status = mm_sound_lookup_status(&sound.tag, NULL, &s->lookup, &owner);
        if (status > 0)
        {
            const MMSoundState *state = mm_sound_owner_state(owner);
            status = refresh_list_entry(stock_count, state->invalid, state->resource.style, request, s);
        }
        else if (!status)
            status = 1;
        mm_sound_owner_release(owner);
        if (status <= 0)
            return status;
    }
    return 1;
}

static int redraw_after_delete(MMU32 deleted, long *selected, long *first, MMStudioSoundBrowserRequest *request,
                               const MMStudioSoundBrowserServices *s)
{
    int status;
    SOUND_TRY(LIST_COUNT);
    if (*first >= request->index)
        --*first;
    if (*first < 0)
        *first = 0;
    *selected = -1;
    SOUND_TRY(READ_TOOL_TAG);
    if (request->tag.sid == 0 && request->tag.number == deleted)
    {
        request->tag.sid = -1;
        SOUND_TRY(SET_TOOL_TAG);
    }
    else if (request->tag.sid != -1)
    {
        SOUND_TRY(FIND_TOOL_ROW);
        *selected = request->index;
    }
    return SOUND_CALL(REDRAW_AFTER_DELETE);
}

int mm_studio_sound_delete(MMI32 style, MMResourceCache *cache, long stock_count, long *selected, long *first,
                           const MMStudioSoundBrowserServices *s)
{
    MMStudioSoundBrowserRequest sound = {0};
    MMStudioSoundBrowserRequest *request = &sound;
    MMSoundOwner *owner;
    int status;
    if (!cache || *selected < stock_count)
        return 0;
    SOUND_TRY(FIND_VIEW);
    if (!status)
        return 0;
    sound.index = *selected;
    SOUND_TRY(CONFIRM_DELETE);
    if (!status || *selected != sound.index)
        return 0;
    SOUND_TRY(READ_ROW);
    if (!status)
        return 0;
    sound.tag.cache = cache;
    sound.tag.type = MM_SOUND_TYPE;
    sound.tag.number = sound.row_number;
    status = mm_sound_lookup_status(&sound.tag, NULL, &s->lookup, &owner);
    if (status <= 0)
        return status;
    sound.preview.sound = owner;
    status = SOUND_CALL(INVALIDATE);
    mm_sound_owner_release(owner);
    if (status < 0)
        return status;
    status = mm_studio_sound_refresh(style, cache, stock_count, s);
    if (status < 0)
        return status;
    if (!status)
        return SOUND_CALL(CLOSE);
    return redraw_after_delete(sound.tag.number, selected, first, request, s);
}

#undef SOUND_CALL
#undef SOUND_TRY
