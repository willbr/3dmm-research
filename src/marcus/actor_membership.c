#include "actor_membership.h"
#include "archive_file.h"
#include "journal_owner.h"
#include "text_edit.h"
#include "mm/preview_draft.h"
#include "mm/archive_reader.h"
#include "mm/font_resource.h"
#include "mm/movie_scene_journal.h"
#include "mm/movie_source_ids.h"
#include <string.h>

typedef char MarcusActorCatalogueNameFits[sizeof(((MarcusProp *)0)->name) <= MM_MOVIE_ACTOR_NAME_BYTES ? 1 : -1];
typedef char MarcusActorTextNameFits[MM_TEXT_NAME_UTF8_BYTES <= MM_MOVIE_ACTOR_NAME_BYTES ? 1 : -1];

int marcus_actor_edit_scene(const MarcusActorEditScene *scene, MMU32 *number)
{
    if (scene->selected < 0 || (size_t)scene->selected >= scene->count)
        return 0;
    *number = (MMU32)scene->rows[scene->selected].chunk;
    return 1;
}

int marcus_actor_edit_publish(MMArchiveMovieIds *ids, const MMPreviewLiveProp *actor, MarcusMembershipJournalOwner *members,
                              MarcusTextJournalOwner *texts, int *object,
                              const MarcusActorEditHost *host)
{
    int selected = -1;
    if (host->publish(host->context, actor, members, texts, &selected) <= 0)
        return 0;
    mm_archive_movie_ids_note_actor(ids, actor->number, actor->actor_id);
    *object = selected;
    return 1;
}

static int publish_insertion(MMArchiveMovieIds *ids, const MMPreviewLiveProp *actor, const char *name,
                             const MMTextAuthorName *styled, MarcusFileLease *file, int *object,
                             const MarcusActorEditHost *host)
{
    MarcusMembershipJournalOwner *members = marcus_membership_owner_create(host->members);
    MarcusTextJournalOwner *texts = NULL;
    MMMovieActorTextEdit text;
    int status = MARCUS_ACTOR_INSERT_MEMORY;

    if (!members || !mm_movie_membership_journal_add_source(marcus_membership_owner_draft(members), actor, name, file))
        goto done;
    if (styled)
    {
        texts = marcus_text_owner_create(host->texts);
        if (!texts)
            goto done;
        text.scene = actor->scene;
        text.actor = actor->number;
        text.source = actor->source;
        text.file = file;
        text.name = *styled;
        text.retail_font = 1;
        text.custom_material = 1;
        if (!mm_movie_text_journal_set(marcus_text_owner_draft(texts), &text))
            goto done;
    }
    status = marcus_actor_edit_publish(ids, actor, members, texts, object, host)
        ? MARCUS_ACTOR_INSERT_OK : MARCUS_ACTOR_INSERT_FAILED;
done:
    marcus_text_owner_release(texts);
    marcus_membership_owner_release(members);
    return status;
}

static int insert_actor(const MarcusActorInsertRequest *req, MMPreviewLiveProp *actor, const char *name,
                        const MMTextAuthorName *styled, MarcusFileLease *file, int *object,
                        const MarcusActorInsertHost *host)
{
    void *context = host->edit.context;
    int status = MARCUS_ACTOR_INSERT_POINT_RANGE;

    if (!mm_archive_movie_ids_peek_actor(req->ids, &actor->number, &actor->actor_id))
        return MARCUS_ACTOR_INSERT_IDS;
    if (host->next_point(context, actor->point) <= 0)
        return MARCUS_ACTOR_INSERT_NO_POINT;
    if (mm_movie_prop_placement_valid(actor->point))
    {
        actor->first = req->scene.frame;
        actor->last = req->scene.last;
        status = publish_insertion(req->ids, actor, name, styled, file, object, &host->edit);
    }
    if (status != MARCUS_ACTOR_INSERT_OK)
        host->reuse_point(context);
    return status;
}

static int find_asset(const MarcusActorInsertRequest *req, MarcusAssetKind kind, unsigned long chunk,
                      const MarcusActorInsertHost *host, const MarcusProp **asset)
{
    const int status = marcus_asset_catalog_resolve(&req->catalogues[kind], req->content, kind, chunk,
                                                     host->catalogue, asset);
    if (status < 0)
        return MARCUS_ACTOR_INSERT_FAILED;
    return status ? MARCUS_ACTOR_INSERT_OK : MARCUS_ACTOR_INSERT_ASSET;
}

int marcus_actor_insert_template(const MarcusActorInsertRequest *req, unsigned long chunk, int character,
                                 int *object, const MarcusActorInsertHost *host)
{
    MMPreviewLiveProp actor = {0};
    const MarcusProp *asset;
    const int status = find_asset(req, character ? MARCUS_ASSET_ACTOR : MARCUS_ASSET_PROP, chunk, host, &asset);

    if (status != MARCUS_ACTOR_INSERT_OK)
        return status;
    if (!marcus_actor_edit_scene(&req->scene, &actor.scene))
        return MARCUS_ACTOR_INSERT_SCENE;
    actor.source = *req->retail_source;
    actor.template_number = (MMU32)asset->chunk;
    if (host->edit.mount_retail(host->edit.context) <= 0)
        return MARCUS_ACTOR_INSERT_FAILED;
    return insert_actor(req, &actor, asset->name, NULL, NULL, object, host);
}

int marcus_actor_insert_text(const MarcusActorInsertRequest *req, const MarcusText *options, int *object,
                             const MarcusActorInsertHost *host, int *name_status, int *draft_status)
{
    const MMPrivateArchiveProfile *profile = &host->catalogue->profile;
    MMPreviewLiveProp actor = {0};
    MMTextDescriptor descriptor = {0};
    MMTextAuthorName name;
    const MarcusProp *font;
    MMMaterialAppearance requested;
    const MMMaterialAppearance *appearance;
    MMTag preset = {0};
    MarcusFileLease *file;
    int status;

    *draft_status = MM_PREVIEW_DRAFT_OK;
    if (!marcus_actor_edit_scene(&req->scene, &actor.scene))
        return MARCUS_ACTOR_INSERT_SCENE;
    if (host->edit.mount_retail(host->edit.context) <= 0)
        return MARCUS_ACTOR_INSERT_FAILED;
    status = find_asset(req, MARCUS_ASSET_FONT, options->font, host, &font);
    if (status != MARCUS_ACTOR_INSERT_OK)
        return status;
    if (!mm_movie_source_ids_take(req->sources, *req->retail_source, &actor.source))
        return MARCUS_ACTOR_INSERT_SOURCE;
    *name_status = mm_text_author_prepare_name(options->text, &name);
    if (*name_status != MM_TEXT_NAME_OK)
        return MARCUS_ACTOR_INSERT_TEXT_NAME;
    if (options->shape < 0 || options->shape >= MM_TEXT_SHAPE_COUNT)
        return MARCUS_ACTOR_INSERT_TEXT_SHAPE;
    descriptor.shape = options->shape;
    descriptor.font.type = MM_FONT_TYPE;
    descriptor.font.sid = *req->retail_source;
    descriptor.font.number = (MMU32)font->chunk;
    file = marcus_archive_stage_text(NULL, profile, &name, &descriptor);
    if (!file)
        return MARCUS_ACTOR_INSERT_TEXT_TEMPLATE;
    appearance = marcus_text_request_appearance(&options->appearance, *req->retail_source, &requested, &preset);
    if (appearance)
    {
        if (!mm_material_appearance_valid(appearance))
        {
            status = MARCUS_ACTOR_INSERT_TEXT_MATERIAL;
            goto done;
        }
        *draft_status = marcus_store_text_material(req->session, profile, file, -1, appearance,
                                                   preset.type ? &preset : NULL);
        if (*draft_status != MM_PREVIEW_DRAFT_OK)
        {
            status = MARCUS_ACTOR_INSERT_FAILED;
            goto done;
        }
    }
    status = insert_actor(req, &actor, name.utf8, appearance ? &name : NULL, file, object, host);
done:
    marcus_file_lease_release(file);
    return status;
}

int marcus_add_text(MarcusPlayer *player, const char *text, unsigned long font, int shape)
{
    MarcusText options = {0};
    size_t length;

    if (!text || (length = strlen(text)) >= sizeof(options.text))
        return -1;
    memcpy(options.text, text, length + 1);
    options.font = font;
    options.font_source = -1;
    options.shape = shape;
    return marcus_add_text_options(player, &options);
}
