#include "object_clipboard.h"
#include "journal_owner.h"
#include "mm/archive_reader.h"
#include "mm/movie_content_resolver.h"
#include "mm/movie_data.h"
#include "mm/movie_scene_journal.h"
#include "mm/movie_source_ids.h"
#include "mm/native_text.h"

int marcus_actor_clipboard_copy(const MarcusActorCopyRequest *request, int object, const MarcusActorCopyHost *host)
{
    const MarcusActorEditScene *scene = &request->scene;
    MarcusObject selected;
    MarcusArchiveActorCopy copy = {0};

    if (!marcus_actor_edit_scene(scene, &copy.scene) || host->object(host->context, object, &selected) <= 0)
        return MARCUS_ACTOR_CLIPBOARD_SELECTION;
    copy.object = &selected;
    copy.frame = scene->frame;
    copy.first = scene->first;
    copy.last = scene->last;
    copy.members = request->members;
    copy.poses = request->poses;
    copy.texts = request->texts;
    copy.tracks = request->tracks;
    return host->archive(host->context, &copy) > 0 ? MARCUS_ACTOR_CLIPBOARD_OK : MARCUS_ACTOR_CLIPBOARD_FAILED;
}

typedef struct ActorPasteSources
{
    MMMovieGeneratedSources *generated;
    MMMovieSourceIds *ids;
    MMI32 retail;
    int allocation_failure;
} ActorPasteSources;

static int assign_source(void *context, const char *name, MMI32 *id)
{
    ActorPasteSources *sources = (ActorPasteSources *)context;
    const int status = mm_movie_generated_source_assign(sources->generated, sources->ids, sources->retail, name, id);
    sources->allocation_failure = status < 0;
    return status > 0;
}

int marcus_actor_clipboard_paste(const MarcusActorPasteRequest *request, const MarcusArchiveClipboard *clipboard,
                                int *object, const MarcusActorPasteHost *host, MarcusClipboardError *error)
{
    const MarcusActorEditScene *scene = &request->scene;
    MMMovieActorMembership member = {0};
    MarcusActorEditDraft draft;
    ActorPasteSources sources;
    void *file = NULL;
    const char *candidate, *track;

    if (!clipboard || !marcus_actor_edit_scene(scene, &member.actor.scene))
        return MARCUS_ACTOR_CLIPBOARD_DESTINATION;
    if (!mm_archive_movie_ids_peek_actor(request->ids, &member.actor.number, &member.actor.actor_id))
        return MARCUS_ACTOR_CLIPBOARD_IDS;
    if (host->cancel_previews(host->context) <= 0 || host->edit.mount_retail(host->edit.context) <= 0)
        return MARCUS_ACTOR_CLIPBOARD_FAILED;
    sources.retail = *request->retail_source;
    if (!mm_movie_source_ids_take(request->sources, sources.retail, &member.actor.source))
        return MARCUS_ACTOR_CLIPBOARD_SOURCES;
    track = marcus_file_lease_path(host->track);
    candidate = track ? marcus_event_file_stage(host->files, NULL, &file) : NULL;
    if (!candidate)
        return MARCUS_ACTOR_CLIPBOARD_FAILED;

    sources.generated = marcus_file_lease_generated(file);
    sources.ids = request->sources;
    sources.allocation_failure = 0;
    if (!marcus_archive_prepare_paste(clipboard, track, candidate, &member, scene->frame,
                                      sources.retail, &sources, assign_source, host->files->profile, mm_native_text_host(),
                                      MM_MOVIE_CREATOR, error))
        return sources.allocation_failure ? MARCUS_ACTOR_CLIPBOARD_MEMORY : MARCUS_ACTOR_CLIPBOARD_ARCHIVE;
    if (host->edit.begin(host->edit.context, 0, &draft) <= 0)
        return MARCUS_ACTOR_CLIPBOARD_FAILED;
    if (!mm_movie_membership_journal_add_paste(draft.members, &member.actor, member.draft.source.name,
                                               member.draft.source.browser_flags, file))
        return MARCUS_ACTOR_CLIPBOARD_MEMORY;
    return marcus_actor_edit_publish(request->ids, &member.actor, object, &host->edit)
        ? MARCUS_ACTOR_CLIPBOARD_OK : MARCUS_ACTOR_CLIPBOARD_FAILED;
}
