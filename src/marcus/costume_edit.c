#include "costume_edit.h"
#include "archive_file.h"
#include "journal_owner.h"
#include "mm/movie_scene_journal.h"
#include "mm/preview_frame.h"
#include "mm/preview_objects.h"
#include "mm/preview_session.h"
#include <limits.h>

enum { MARCUS_COSTUME_MAX_CHOICES = 512 };

typedef struct CostumeRows
{
    int count, index;
    MarcusCostume row;
} CostumeRows;

static int capture_row(void *context, const MMPreviewCostumeEntry *entry)
{
    CostumeRows *rows = (CostumeRows *)context;
    if (rows->count == INT_MAX)
        return 0;
    if (rows->count == rows->index)
    {
        rows->row.body_set = entry->choice.set;
        rows->row.costume = entry->choice.id;
        rows->row.selected = entry->selected;
        rows->row.accessory = entry->accessory;
    }
    ++rows->count;
    return 1;
}

int marcus_costume_catalogue(const MMPreviewSession *session, int object, int row, MarcusCostume *costume)
{
    CostumeRows rows;
    rows.count = 0;
    rows.index = costume ? row : -1;
    if (object < 0 || !session->live.status.ready ||
        !mm_preview_frame_actor_costumes(session, (MMU32)object, &rows, capture_row))
        return MARCUS_COSTUME_CATALOGUE;
    if (costume)
    {
        if (row < 0 || row >= rows.count)
            return MARCUS_COSTUME_ROW;
        *costume = rows.row;
    }
    return rows.count;
}

static void read_choice(const void *context, size_t i, MMPreviewCostumeChoice *choice)
{
    const MarcusCostume *entry = (const MarcusCostume *)context + i;
    choice->set = entry->body_set;
    choice->id = entry->costume;
}

static void read_change(const void *context, size_t i, MMPreviewCostumeChoice *choice)
{
    *choice = ((const MMPreviewCostumeChoice *)context)[i];
}

int marcus_costume_choice_view(const MarcusCostume *entries, int count, MMPreviewCostumeEdits *view)
{
    if (count < 0 || count > MARCUS_COSTUME_MAX_CHOICES || (count && !entries))
        return 0;
    view->context = entries;
    view->count = (size_t)count;
    view->get = read_choice;
    return 1;
}

int marcus_apply_costume_edit(const MarcusCostumeEdit *request, int object, const MarcusCostume *entries, int count,
                              const MarcusActorTrackHost *host, int *write_status)
{
    MMPreviewCostumeChoice choices[MARCUS_COSTUME_MAX_CHOICES], changes[MARCUS_COSTUME_MAX_CHOICES];
    MMPreviewCostumeEdits input, edit;
    MMMovieActorTrackEdit track = {0};
    MMPreviewTrackDraftArchive archive;
    const MMMovieActorTrackEdit *prior;
    const MMPreviewActorInfo *actor;
    const MMPrivateArchiveProfile profile = marcus_archive_profile();
    size_t i;
    int status;

    if (!marcus_costume_choice_view(entries, count, &input) || !marcus_actor_edit_scene(&request->scene, &track.scene))
        return MARCUS_TRACK_FAILED;
    if (object < 0 || (MMU32)object >= request->objects->count)
        return MARCUS_COSTUME_SELECTION;
    actor = mm_preview_object_rows_data(request->objects) + object;
    if (actor->text || !actor->visible)
        return MARCUS_COSTUME_SELECTION;
    track.actor = actor->number;
    track.last = actor->last;
    if (!request->session->live.status.ready ||
        !mm_preview_frame_actor_costumes(request->session, (MMU32)object, NULL, NULL))
        return MARCUS_COSTUME_CATALOGUE;
    for (i = 0; i < input.count; ++i)
        input.get(input.context, i, &choices[i]);
    edit.context = changes;
    edit.get = read_change;
    if (!mm_preview_frame_prepare_actor_costumes(request->session, (MMU32)object, choices, input.count,
                                                changes, &edit.count))
        return MARCUS_COSTUME_CHOICE;
    if (!edit.count)
        return MARCUS_TRACK_OK;

    if (host->cancel_previews(host->context) <= 0)
        return MARCUS_TRACK_FAILED;
    prior = mm_movie_track_journal_find(host->tracks, track.scene, track.actor);
    track.with_route = prior && prior->with_route;
    track.file = marcus_stage_actor_track(host->temporary_parent, &profile, &archive);
    if (!track.file)
        return MARCUS_TRACK_FAILED;
    *write_status = mm_preview_frame_write_actor_costumes(request->session, (MMU32)object, &edit, &archive,
                                                          track.with_route, host->diagnostic);
    status = *write_status > 0 ? marcus_publish_actor_track(request->sources, request->retail_source, &track, NULL, host)
                               : MARCUS_TRACK_WRITE;
    marcus_file_lease_release(track.file);
    return status;
}
