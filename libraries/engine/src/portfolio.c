/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/portfolio.h"
#include "mm/scene_thumbnail.h"
#include "mm/string_wire.h"

#define DIALOG_CALL(action, value) s->effect(s->context, MM_PORTFOLIO_##action, dialog, value)

int mm_portfolio_choose_dialog(const MMPortfolioDialog *dialog, const MMPortfolioDialogServices *s)
{
    int status, stopped, inactive;
    status = DIALOG_CALL(PREPARE, 0);
    if (status <= 0)
        return status;
    status = DIALOG_CALL(STOP_MOVIE_SOUNDS, 0);
    if (status < 0)
        return status;
    status = DIALOG_CALL(ENSURE_INTERACTIVE, 0);
    if (status < 0)
        return status;
    status = DIALOG_CALL(SET_ACTIVE, 1);
    if (status < 0)
        return status;

    status = DIALOG_CALL(CHOOSE, 0);
    stopped = DIALOG_CALL(STOP_DIALOG_SOUNDS, 0);
    inactive = DIALOG_CALL(SET_ACTIVE, 0);
    if (status < 0)
        return status;
    if (stopped < 0)
        return stopped;
    if (inactive < 0)
        return inactive;

    stopped = DIALOG_CALL(CLOSED, status > 0);
    if (stopped < 0)
        return stopped;
    stopped = DIALOG_CALL(RESULT, status > 0);
    return stopped < 0 ? stopped : status;
}

int mm_portfolio_open_command(MMI32 kind, int midi, int users_directory, const MMPortfolioOpenDialogs *profiles,
                              const MMPortfolioDialogServices *s)
{
    MMPortfolioDialog request;
    const MMPortfolioDialog *dialog = &request;
    int status;
    switch (kind)
    {
    case MM_PORTFOLIO_OPEN_MOVIE: request = profiles->movie; break;
    case MM_PORTFOLIO_OPEN_SOUND: request = midi ? profiles->midi : profiles->wave; break;
    case MM_PORTFOLIO_OPEN_TEXTURE: request = profiles->texture; break;
    default: return 0;
    }
    request.users_directory = users_directory;
    status = mm_portfolio_choose_dialog(dialog, s);
    if (status > 0)
        status = DIALOG_CALL(REMEMBER, 0);
    return status < 0 ? status : 1;
}

#undef DIALOG_CALL

MMMaskedOwner *mm_portfolio_preview(void *selection, MMU32 previews, const MMPortfolioPreviewServices *services)
{
    MMMaskedOwner *bitmap = NULL;
    MMResourceCache *cache;
    MMChunkAccess chunks;
    MMU32 thumbnail;
    if (!selection)
        return NULL;
    if (previews & MM_PORTFOLIO_PREVIEW_MOVIE)
    {
        cache = services->open_movie(selection);
        if (cache)
        {
            chunks = mm_resource_cache_chunks(cache);
            if (mm_movie_first_scene_thumbnail(&chunks, &thumbnail) == MM_CHUNK_OK)
                bitmap = mm_resource_cache_fetch_owned_chunk(cache, MM_SCENE_THUMBNAIL_TYPE, thumbnail,
                                                              services->thumbnail_reader, mm_masked_owner_services());
            mm_resource_cache_release(cache);
        }
    }
    if (!bitmap && (previews & MM_PORTFOLIO_PREVIEW_BITMAP))
        bitmap = services->import_bitmap(selection);
    return bitmap;
}

typedef union PortfolioName
{
    unsigned char narrow[MM_STRING_MAX + 2];
    unsigned short wide[MM_STRING_MAX + 2];
} PortfolioName;

int mm_portfolio_append_extension(const MMStringValue *path, const void *extension, MMI32 count)
{
    static const unsigned char narrow_dot = '.';
    static const unsigned short wide_dot = '.';
    PortfolioName name;
    MMStringValue copy = *path;
    const void *dot = path->unit == 1 ? (const void *)&narrow_dot : (const void *)&wide_dot;
    copy.buffer = &name;
    mm_string_value_copy(&copy, path->buffer);
    if (!mm_string_value_append(&copy, dot, 1) || !mm_string_value_append(&copy, extension, count))
        return 0;
    mm_string_value_copy(path, copy.buffer);
    return 1;
}

void mm_portfolio_remove_extension(const MMStringValue *leaf)
{
    const unsigned char *narrow = leaf->buffer;
    const unsigned short *wide = leaf->buffer;
    MMI32 index = leaf->unit == 1 ? narrow[0] : wide[0];
    while (index > 0)
    {
        if ((leaf->unit == 1 ? narrow[index] : wide[index]) == '.')
        {
            mm_string_value_delete(leaf, index - 1, MM_STRING_MAX);
            return;
        }
        --index;
    }
}
