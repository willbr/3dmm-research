#include "object_clipboard.h"
#include "mm/archive_reader.h"
#include "mm/movie_content_resolver.h"
#include "mm/movie_scene_journal.h"
#include "mm/movie_source_ids.h"

static int current_scene(const MarcusClipboardScene *scene)
{
    return scene->selected >= 0 && (size_t)scene->selected < scene->count;
}

int marcus_actor_clipboard_copy(const MarcusActorCopyRequest *request, int object, const MarcusActorCopyHost *host)
{
    const MarcusClipboardScene *scene = &request->scene;
    MarcusObject selected;
    MarcusArchiveActorCopy copy = {0};

    if (!current_scene(scene) || host->object(host->context, object, &selected) <= 0)
        return MARCUS_ACTOR_CLIPBOARD_SELECTION;
    copy.object = &selected;
    copy.scene = (MMU32)scene->rows[scene->selected].chunk;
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
    const MarcusClipboardScene *scene = &request->scene;
    MMMovieActorMembership member = {0};
    MarcusActorPasteArchive archive;
    MarcusActorPasteDraft draft;
    ActorPasteSources sources;

    if (!clipboard || !current_scene(scene))
        return MARCUS_ACTOR_CLIPBOARD_DESTINATION;
    if (!mm_archive_movie_ids_peek_actor(request->ids, &member.actor.number, &member.actor.actor_id))
        return MARCUS_ACTOR_CLIPBOARD_IDS;
    if (host->cancel_previews(host->context) <= 0 || host->mount_retail(host->context) <= 0)
        return MARCUS_ACTOR_CLIPBOARD_FAILED;
    member.actor.scene = (MMU32)scene->rows[scene->selected].chunk;
    sources.retail = *request->retail_source;
    if (!mm_movie_source_ids_take(request->sources, sources.retail, &member.actor.source))
        return MARCUS_ACTOR_CLIPBOARD_SOURCES;
    if (host->archive(host->context, &archive) <= 0)
        return MARCUS_ACTOR_CLIPBOARD_FAILED;

    sources.generated = archive.generated;
    sources.ids = request->sources;
    sources.allocation_failure = 0;
    if (!marcus_archive_prepare_paste(clipboard, archive.track, archive.candidate, &member, scene->frame,
                                      sources.retail, &sources, assign_source, &archive.profile, archive.text,
                                      archive.creator, error))
        return sources.allocation_failure ? MARCUS_ACTOR_CLIPBOARD_MEMORY : MARCUS_ACTOR_CLIPBOARD_ARCHIVE;
    if (host->begin(host->context, &draft) <= 0)
        return MARCUS_ACTOR_CLIPBOARD_FAILED;
    if (!mm_movie_membership_journal_add_paste(draft.members, &member.actor, member.draft.source.name,
                                               member.draft.source.browser_flags, draft.lease))
        return MARCUS_ACTOR_CLIPBOARD_MEMORY;
    return host->commit(host->context, &member.actor, object) > 0 ? MARCUS_ACTOR_CLIPBOARD_OK : MARCUS_ACTOR_CLIPBOARD_FAILED;
}
