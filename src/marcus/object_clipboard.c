#include "object_clipboard.h"
#include "archive_diagnostics.h"
#include "journal_owner.h"
#include "mm/archive_reader.h"
#include "mm/movie_content_resolver.h"
#include "mm/movie_data.h"
#include "mm/movie_scene_journal.h"
#include "mm/movie_source_ids.h"
#include "mm/native_path.h"
#include "mm/native_text.h"
#include <stdlib.h>

struct MarcusObjectClipboard
{
    MarcusFileLease *file;
    MarcusArchiveClipboard *track;
};

void marcus_object_clipboard_destroy(MarcusObjectClipboard *clipboard)
{
    if (clipboard)
    {
        marcus_archive_clipboard_destroy(clipboard->track);
        marcus_file_lease_release(clipboard->file);
        free(clipboard);
    }
}

MarcusObjectClipboard *marcus_actor_clipboard_copy(const MarcusActorCopyRequest *request, int object, void *context,
    int (*read_object)(void *, int, MarcusObject *), const char **diagnostic)
{
    const MMPrivateArchiveProfile profile = marcus_archive_profile();
    const MarcusActorEditScene *scene = &request->scene;
    MarcusObject selected;
    MarcusArchiveActorCopy copy = {0};
    MarcusArchiveDrafts drafts;
    MarcusArchiveCopyResult error;
    MarcusObjectClipboard *clipboard;
    char *templates;

    *diagnostic = NULL;
    if (!marcus_actor_edit_scene(scene, &copy.scene) || read_object(context, object, &selected) <= 0)
    {
        *diagnostic = "Select an object to copy.";
        return NULL;
    }
    clipboard = calloc(1, sizeof(*clipboard));
    if (!clipboard)
        return NULL;
    templates = mm_native_child_path_utf8(request->content_directory, "tmpls.3cn");
    if (!templates)
        goto fail;
    if (marcus_stage_lease(MARCUS_WORKING_MOVIE, NULL, NULL, NULL, &clipboard->file) != MM_VMM_OK)
    {
        *diagnostic = "Cannot prepare the actor clipboard file.";
        goto fail;
    }
    drafts.profile = &profile;
    drafts.text = mm_native_text_host();
    copy.movie = marcus_file_lease_movie_paths(request->archive)->path;
    copy.templates = templates;
    copy.object = &selected;
    copy.frame = scene->frame;
    copy.first = scene->first;
    copy.last = scene->last;
    copy.members = request->members;
    copy.poses = request->poses;
    copy.texts = request->texts;
    copy.tracks = request->tracks;
    clipboard->track = marcus_archive_copy_object(marcus_file_lease_path(clipboard->file), &copy, &drafts, &profile,
                                                   MM_MOVIE_CREATOR, &error);
    if (clipboard->track)
    {
        free(templates);
        return clipboard;
    }
    *diagnostic = marcus_archive_actor_copy_error(&error);
fail:
    free(templates);
    marcus_object_clipboard_destroy(clipboard);
    return NULL;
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

static int paste_failed(const char **diagnostic, const char *message)
{
    *diagnostic = message;
    return MARCUS_ACTOR_CLIPBOARD_FAILED;
}

int marcus_actor_clipboard_paste(const MarcusActorPasteRequest *request, const MarcusObjectClipboard *clipboard,
                                int *object, const MarcusActorPasteHost *host, const char **diagnostic)
{
    const MMPrivateArchiveProfile profile = marcus_archive_profile();
    const MarcusActorEditScene *scene = &request->scene;
    MMMovieActorMembership member = {0};
    MarcusMembershipJournalOwner *members = NULL;
    MarcusClipboardError error = {0};
    ActorPasteSources sources;
    MarcusFileLease *file;
    int result = MARCUS_ACTOR_CLIPBOARD_FAILED;

    *diagnostic = NULL;
    if (!clipboard || !marcus_actor_edit_scene(scene, &member.actor.scene))
        return paste_failed(diagnostic, "Copy an object and open a destination scene first.");
    if (!mm_archive_movie_ids_peek_actor(request->ids, &member.actor.number, &member.actor.actor_id))
        return paste_failed(diagnostic, "No object IDs are available.");
    if (host->cancel_previews(host->context) <= 0 || host->edit.mount_retail(host->edit.context) <= 0)
        return MARCUS_ACTOR_CLIPBOARD_FAILED;
    sources.retail = *request->retail_source;
    if (!mm_movie_source_ids_take(request->sources, sources.retail, &member.actor.source))
        return paste_failed(diagnostic, "No pasted actor source IDs are available.");
    if (marcus_stage_lease(MARCUS_WORKING_MOVIE, NULL, NULL, NULL, &file) != MM_VMM_OK)
        return MARCUS_ACTOR_CLIPBOARD_FAILED;

    sources.generated = marcus_file_lease_generated(file);
    sources.ids = request->sources;
    sources.allocation_failure = 0;
    if (!marcus_archive_prepare_paste(clipboard->track, marcus_file_lease_path(clipboard->file),
                                      marcus_file_lease_path(file), &member, scene->frame, sources.retail,
                                      &sources, assign_source, &profile, mm_native_text_host(), MM_MOVIE_CREATOR, &error))
    {
        if (sources.allocation_failure)
            result = MARCUS_ACTOR_CLIPBOARD_MEMORY;
        else
            *diagnostic = marcus_archive_clipboard_error(&error);
        goto done;
    }
    members = marcus_membership_owner_create(host->edit.members);
    if (!members || !mm_movie_membership_journal_add_paste(marcus_membership_owner_draft(members),
                                               &member.actor, member.draft.source.name,
                                               member.draft.source.browser_flags, file))
        result = MARCUS_ACTOR_CLIPBOARD_MEMORY;
    else if (marcus_actor_edit_publish(request->ids, &member.actor, members, NULL, object, &host->edit))
        result = MARCUS_ACTOR_CLIPBOARD_OK;
done:
    marcus_membership_owner_release(members);
    marcus_file_lease_release(file);
    return result;
}
