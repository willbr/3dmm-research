#include "mm/studio_sound_browser.h"
#include "mm/movie_session.h"
#include "mm/sound_resource.h"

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
    int status;
    sound.tag.sid = source;
    sound.tag.cache = source == 0 ? cache : NULL;
    sound.tag.type = MM_SOUND_TYPE;
    sound.tag.number = number;
    if (!mm_tag_cache_file(&sound.tag, 1))
        return 0;
    status = SOUND_CALL(FETCH);
    if (status > 0 && sound.preview.sound)
    {
        resource = &mm_sound_owner_state(sound.preview.sound)->resource;
        sound.preview.style = resource->style;
        sound.preview.volume = resource->volume;
        sound.preview.priority = 1;
        status = SOUND_CALL(PLAY_PREVIEW);
    }
    mm_sound_owner_release(sound.preview.sound);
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
        status = SOUND_CALL(COPY);
    status = end_busy(request, status, s);
    return status > 0 ? SOUND_CALL(HIGHLIGHT_COPY) : status;
}

static int probe_import_movie(MMStudioSoundBrowserRequest *request, const MMStudioSoundBrowserServices *s)
{
    MMMovieSessionGraph graph = mm_movie_cache_graph(request->resources);
    MMChunkAccess chunks;
    MMChunkEntry entry;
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
        status = SOUND_CALL(FETCH);
        matches = status > 0 && request->preview.sound &&
                  !mm_sound_owner_state(request->preview.sound)->invalid &&
                  mm_sound_owner_state(request->preview.sound)->resource.style == request->style;
        mm_sound_owner_release(request->preview.sound);
        request->preview.sound = NULL;
        if (status <= 0)
            return status;
        if (matches)
            return SOUND_CALL(LAUNCH_IMPORT);
    }
    return SOUND_CALL(NO_MATCHING_SOUNDS);
}

int mm_studio_sound_choose_file(MMI32 style, MMStudioSoundFileKind kind, const MMStudioSoundBrowserServices *s)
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
            status = SOUND_CALL(IMPORT_FILE);
            if (status > 0)
                status = SOUND_CALL(ADD_FILE_ENTRY);
        }
        else
            status = 0;
    }
    status = end_busy(request, status, s);
    if (sound.resources)
        mm_resource_cache_release(sound.resources);
    return status;
}

#undef SOUND_CALL
#undef SOUND_TRY
