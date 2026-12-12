// Headless insertion/native round-trip checks; no application window or UI input.
#include "player.h"
#include "actor_membership.h"
#include "archive_file.h"
#include "journal_owner.h"
#include "mm/archive_reader.h"
#include "mm/chunk_copy.h"
#include "mm/movie_scene_journal.h"
#include "mm/movie_source_ids.h"
#include "storyboard.h"
#include "preview_process.h"
#include "preview_worker.h"
#include "text_edit.h"
#include "text_preview.h"
#include "text_preview_host.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <cmath>
#include <iomanip>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

static bool CheckInsertionRollback()
{
    struct Probe
    {
        int cursor = 0, published = 0;
        float point = 32701.f;
        bool accept = false;
    } probe;
    MarcusAssetCatalogAccess catalogue{};
    const MarcusActorInsertHost host{
        {&probe, nullptr, nullptr, [](void *) { return 1; },
         [](void *p, const MMPreviewLiveProp *actor, MarcusMembershipJournalOwner *members,
            MarcusTextJournalOwner *, int *object) {
             auto &probe = *static_cast<Probe *>(p);
             const auto member = mm_movie_membership_journal_find(marcus_membership_owner_read(members),
                                                                   actor->scene, actor->number);
             ++probe.published;
             *object = 3;
             return probe.accept && member && member->actor.scene == 9 && member->actor.number == 11 &&
                    member->actor.actor_id == 19 && member->actor.first == 4 && member->actor.last == 6 &&
                    member->actor.point[0] == 8.f ? 1 : 0;
         }},
        &catalogue,
        [](void *p, float point[3]) {
            auto &probe = *static_cast<Probe *>(p);
            point[0] = probe.point + static_cast<float>(probe.cursor++);
            point[1] = point[2] = 0.f;
            return 1;
        },
        [](void *p) { --static_cast<Probe *>(p)->cursor; }};
    char content[] = "fixture";
    MarcusProp asset{"Prop", 32};
    MarcusAssetCatalog catalogues[MARCUS_ASSET_KIND_COUNT]{};
    catalogues[MARCUS_ASSET_PROP] = {&asset, content, 1};
    MarcusScene scene{};
    scene.chunk = 9;
    MMArchiveMovieIds ids{0, 11, 19, 0, 0};
    const MMI32 retail = 2;
    const MarcusActorInsertRequest request{{&scene, 1, 0, 4, 2, 6}, &ids, nullptr, nullptr, &retail, catalogues, content};
    int object = -1;
    if (marcus_actor_insert_template(&request, asset.chunk, 0, &object, &host) != MARCUS_ACTOR_INSERT_POINT_RANGE ||
        probe.cursor != 0 || probe.published != 0 || object != -1)
        return false;
    probe.point = 8.f;
    if (marcus_actor_insert_template(&request, asset.chunk, 0, &object, &host) != MARCUS_ACTOR_INSERT_FAILED ||
        probe.cursor != 0 || probe.published != 1 || object != -1 || ids.next_actor_chunk != 11 || ids.next_actor_id != 19)
        return false;
    probe.accept = true;
    return marcus_actor_insert_template(&request, asset.chunk, 0, &object, &host) == MARCUS_ACTOR_INSERT_OK &&
        probe.cursor == 1 && probe.published == 2 && object == 3 && ids.next_actor_chunk == 12 && ids.next_actor_id == 20;
}

static bool CheckTextInsertionLease()
{
    struct Probe
    {
        MMMovieSourceIds sources{};
        MarcusMembershipJournalOwner *saved = nullptr;
        char *path = nullptr;
        bool accept = false;
        ~Probe()
        {
            SDL_free(path);
            marcus_membership_owner_release(saved);
            mm_movie_source_ids_clear(&sources, nullptr);
        }
    } probe;
    if (!mm_movie_source_ids_init(&probe.sources, nullptr))
        return false;
    MarcusAssetCatalogAccess catalogue{marcus_archive_profile(), MM_ARCHIVE_READ_OK};
    const MarcusActorInsertHost host{
        {&probe, nullptr, nullptr, [](void *) { return 1; },
         [](void *p, const MMPreviewLiveProp *actor, MarcusMembershipJournalOwner *members,
            MarcusTextJournalOwner *, int *object) {
             auto &probe = *static_cast<Probe *>(p);
             const auto entry = mm_movie_membership_journal_find(marcus_membership_owner_read(members),
                                                                  actor->scene, actor->number);
             SDL_free(probe.path);
             const auto path = entry ? marcus_file_lease_path(entry->draft.source.file) : nullptr;
             probe.path = path ? SDL_strdup(path) : nullptr;
             if (!probe.accept || !probe.path)
                 return 0;
             marcus_membership_owner_retain(members);
             probe.saved = members;
             *object = 0;
             return 1;
         }},
        &catalogue,
        [](void *, float point[3]) { point[0] = point[1] = point[2] = 0.f; return 1; },
        [](void *) {}};
    char content[] = "fixture";
    MarcusProp font{"Font", 32};
    MarcusAssetCatalog catalogues[MARCUS_ASSET_KIND_COUNT]{};
    catalogues[MARCUS_ASSET_FONT] = {&font, content, 1};
    MarcusText options{};
    std::strcpy(options.text, "Lease test");
    options.font = font.chunk;
    MarcusScene scene{};
    scene.chunk = 9;
    MMArchiveMovieIds ids{0, 11, 19, 0, 0};
    const MMI32 retail = 2;
    const MarcusActorInsertRequest request{{&scene, 1, 0, 4, 2, 6}, &ids, &probe.sources, nullptr,
        &retail, catalogues, content};
    int object = -1, name, draft;
    if (marcus_actor_insert_text(&request, &options, &object, &host, &name, &draft) != MARCUS_ACTOR_INSERT_FAILED ||
        object != -1 || !probe.path || std::filesystem::exists(std::filesystem::u8path(probe.path).parent_path()))
        return false;
    probe.accept = true;
    if (marcus_actor_insert_text(&request, &options, &object, &host, &name, &draft) != MARCUS_ACTOR_INSERT_OK ||
        object != 0 || !probe.saved)
        return false;
    auto archive = mm_native_private_archive_open_utf8(probe.path, MM_PRIVATE_ARCHIVE_READ, &catalogue.profile);
    if (!archive)
        return false;
    mm_private_archive_close(archive);
    marcus_membership_owner_release(probe.saved);
    probe.saved = nullptr;
    return !std::filesystem::exists(std::filesystem::u8path(probe.path).parent_path());
}

static bool CheckTextReadBoundary()
{
    const std::string prefix(198, 'A');
    std::string wording = prefix + "\xe2\x82\xac";
    MMMovieTextDescription description{wording.data(), wording.size(), 2, 1, 9};
    MarcusText result{};
    marcus_publish_text_description(&description, 2, &result);
    if (result.text != prefix || result.font_source != -1)
        return false;
    wording = prefix + "\xc3\xa9";
    description.utf8 = wording.data();
    description.bytes = wording.size();
    marcus_publish_text_description(&description, 3, &result);
    return result.text == wording && result.font == 9 && result.font_source == 2 && result.shape == 1;
}

int main(int argc, char **argv)
{
    if (argc != 4) return 2;
    auto player = std::unique_ptr<MarcusPlayer, decltype(&marcus_destroy)>(marcus_create(), marcus_destroy);
    auto require = [&](bool ok, const char *message) {
        if (!ok) throw std::runtime_error(std::string(message) + ": " + marcus_error(player.get()));
    };
    try
    {
        require(CheckInsertionRollback(), "Retry after placement or publication failure with the same point and actor IDs");
        require(CheckTextInsertionLease(), "Retain the 3D text archive only while an accepted journal owns it");
        require(CheckTextReadBoundary(), "Keep complete UTF-8 characters at the 200-byte text boundary");
        require(marcus_add_scene(player.get(), 11, argv[1], argv[2]), "Create black scene");
        MarcusInfo before = {}, after = {};
        require(marcus_info(player.get(), &before), "Read empty scene");
        const auto document = marcus_document(player.get());
        require(marcus_actor_count(player.get(), argv[2]) > 0 && marcus_font_count(player.get(), argv[2]) > 0,
            "List original actors and 3D fonts");
        require(marcus_document(player.get()) == document, "Listing does not modify the movie");
        MarcusProp actor = {}, font = {};
        require(marcus_actor(player.get(), 0, &actor) && marcus_font(player.get(), 0, &font), "Read catalogue entries");
        require(marcus_add_actor(player.get(), 0xffffffffUL) < 0 && marcus_add_text(player.get(), "", font.chunk, 0) < 0 &&
            marcus_add_text(player.get(), "Text", 0xffffffffUL, 0) < 0 &&
            marcus_add_text(player.get(), std::string(51, 'A').c_str(), font.chunk, 0) < 0 &&
            marcus_add_text(player.get(), "Text", font.chunk, 10) < 0 &&
            marcus_add_text(player.get(), "\xf0\x9f\x98\x80", font.chunk, 0) < 0, "Reject unavailable and unsupported insertions");
        require(marcus_document(player.get()) == document, "Invalid insertions leave the document unchanged");
        MarcusImage image = {};
        require(marcus_render(player.get(), 320, 180, 1, 0, 0, 1, &image), "Render empty scene");
        const std::vector<unsigned char> empty(image.rgba, image.rgba + image.pitch * image.height);
        const int actorIndex = marcus_add_actor(player.get(), actor.chunk);
        MarcusObject actorObject = {};
        require(actorIndex >= 0 && marcus_object(player.get(), actorIndex, &actorObject) &&
            actorObject.visible && !actorObject.prop && !actorObject.text, "Insert and select actor");
        require(marcus_render(player.get(), 320, 180, 1, 0, 0, 1, &image) &&
            std::memcmp(empty.data(), image.rgba, empty.size()) != 0, "Inserted actor is visible in the shot");
        using Clipboard = std::unique_ptr<MarcusObjectClipboard, decltype(&marcus_object_clipboard_destroy)>;
        const auto copyRevision = marcus_document(player.get());
        Clipboard invalidCopy(marcus_copy_object(player.get(), -1), marcus_object_clipboard_destroy);
        require(!invalidCopy && std::string(marcus_error(player.get())) == "Select an object to copy.",
            "Report the missing clipboard selection");
        require(marcus_paste_object(player.get(), nullptr) < 0 &&
            std::string(marcus_error(player.get())) == "Copy an object and open a destination scene first." &&
            marcus_document(player.get()) == copyRevision && marcus_info(player.get(), &after) && after.object_count == 1,
            "Rejected clipboard operations preserve the live document");
        Clipboard actorCopy(marcus_copy_object(player.get(), actorIndex), marcus_object_clipboard_destroy);
        require(actorCopy && marcus_document(player.get()) == copyRevision, "Copy actor without editing the movie");
        const int duplicate = marcus_paste_object(player.get(), actorCopy.get());
        MarcusObject pasted = {};
        require(duplicate >= 0 && marcus_object(player.get(), duplicate, &pasted) && pasted.visible &&
            pasted.actor_id != actorObject.actor_id && pasted.template_chunk == actorObject.template_chunk &&
            pasted.x == actorObject.x && pasted.y == actorObject.y && pasted.z == actorObject.z,
            "Paste an independent actor with the same placement and template");
        if (std::getenv("MARCUS_ASM_WORKER"))
            require(marcus_set_renderer(player.get(), MARCUS_RENDERER_BRENDER_ASM) &&
                marcus_render(player.get(), 320, 180, 1, 0, 0, 1, &image) &&
                marcus_set_renderer(player.get(), MARCUS_RENDERER_BRENDER),
                "Render the live paste through the assembly worker");
        const auto firstPaste = pasted.actor_id;
        const auto another = marcus_paste_object(player.get(), actorCopy.get());
        require(another >= 0 && marcus_object(player.get(), another, &pasted) && pasted.actor_id != firstPaste &&
            pasted.x == actorObject.x && pasted.y == actorObject.y && pasted.z == actorObject.z,
            "Reuse the clipboard without changing its track or sharing the new actor's identity");
        require(marcus_undo(player.get()) && marcus_info(player.get(), &after) && after.object_count == 2 &&
            marcus_object(player.get(), duplicate, &pasted) && pasted.actor_id == firstPaste &&
            marcus_undo(player.get()) && marcus_info(player.get(), &after) && after.object_count == 1,
            "Undo removes only the pasted actor");
        require(marcus_add_frame(player.get(), 1), "Append second frame");
        const char *words = "Caf\xc3\xa9";
        const int textIndex = marcus_add_text(player.get(), words, font.chunk, 0);
        MarcusObject textObject = {};
        require(textIndex >= 0 && marcus_object(player.get(), textIndex, &textObject) &&
            textObject.visible && textObject.text && textObject.first_frame == 2, "Insert 3D text at current frame");
        MarcusObject beforeText = {};
        require(marcus_seek(player.get(), 1) && marcus_object(player.get(), textIndex, &beforeText) && !beforeText.visible,
            "Text is off stage before its insertion frame");
        require(marcus_seek(player.get(), 2), "Return to text insertion frame");
        MarcusText settings = {};
        require(marcus_text(player.get(), textIndex, &settings) && std::string(settings.text) == words &&
            settings.font == font.chunk && settings.font_source == -1 && settings.shape == 0, "Read newly inserted text settings");
        const auto unchangedDocument = marcus_document(player.get());
        require(marcus_set_text(player.get(), textIndex, &settings) && marcus_document(player.get()) == unchangedDocument,
            "Saving identical text settings makes no edit");
        auto invalid = settings; invalid.shape = 10;
        require(!marcus_set_text(player.get(), textIndex, &invalid) && marcus_document(player.get()) == unchangedDocument,
            "Invalid text edit leaves the object unchanged");
        auto liveEdit = settings; std::strcpy(liveEdit.text, "Live edit"); liveEdit.shape = 1;
        require(marcus_set_text(player.get(), textIndex, &liveEdit) && marcus_text(player.get(), textIndex, &settings) &&
            std::string(settings.text) == "Live edit" && settings.shape == 1, "Edit a newly inserted text in place");
        MarcusObject liveObject = {};
        require(marcus_object(player.get(), textIndex, &liveObject) && liveObject.chunk == textObject.chunk &&
            liveObject.actor_id == textObject.actor_id && liveObject.first_frame == textObject.first_frame,
            "Editing preserves the existing object's identity and entrance");
        require(marcus_undo(player.get()) && marcus_text(player.get(), textIndex, &settings) && std::string(settings.text) == words,
            "Undo restores the new text's original template");
        require(marcus_move_object(player.get(), textIndex, textObject.x + 2, textObject.y, textObject.z), "Move new 3D text");
        MarcusProp otherFont = font;
        marcus_font(player.get(), 1, &otherFont);
        require(marcus_add_text(player.get(), "Arc", otherFont.chunk, 7) >= 0, "Insert a second embedded text template");
        require(marcus_render(player.get(), 320, 180, 1, 0, 0, 1, &image), "Render moved text before save");
        const std::vector<unsigned char> savedPixels(image.rgba, image.rgba + image.pitch * image.height);
        require(marcus_save_copy(player.get(), argv[3]), "Save actor and embedded 3D text");
        require(marcus_undo(player.get()) && marcus_undo(player.get()) && marcus_undo(player.get()) && marcus_info(player.get(), &after) && after.object_count == 1,
            "Undo both text insertions and movement");
        require(marcus_add_text(player.get(), "Again", font.chunk, 7) >= 0, "Insert another text shape after undo");
        require(marcus_open(player.get(), argv[3], argv[1], argv[2]), "Reopen native movie");
        require(marcus_seek(player.get(), 2) && marcus_info(player.get(), &after) && after.object_count == 3,
            "Native movie retains all inserted objects");
        bool foundActor = false, foundText = false, foundOther = false;
        for (int i = 0; i < after.object_count; ++i)
        {
            MarcusObject object = {};
            require(marcus_object(player.get(), i, &object), "Read reopened object");
            if (object.text)
            {
                if (std::string(object.name) == words) foundText = object.visible && object.first_frame == 2;
                if (std::string(object.name) == "Arc") foundOther = object.visible && object.first_frame == 2;
            }
            else foundActor = object.visible && !object.prop;
        }
        require(foundActor && foundText && foundOther, "Native text retains its UTF-8 display name and actor kind");
        require(marcus_render(player.get(), 320, 180, 1, 0, 0, 1, &image), "Render reopened native text and actor");
        require(savedPixels.size() == std::size_t(image.pitch) * image.height &&
            std::memcmp(savedPixels.data(), image.rgba, savedPixels.size()) == 0, "Native round trip preserves actor and text pixels");
        int editIndex = -1;
        for (int i = 0; i < after.object_count; ++i)
        {
            MarcusObject object = {};
            if (marcus_object(player.get(), i, &object) && std::string(object.name) == words) editIndex = i;
        }
        require(editIndex >= 0 && marcus_text(player.get(), editIndex, &settings), "Read saved text's editable settings");
        require(std::string(settings.text) == words && settings.shape == 0 && settings.font == font.chunk,
            "Saved text restores wording, font and shape");
        MarcusObject original = {}; MarcusObjectShape shape = {};
        require(marcus_object(player.get(), editIndex, &original) && marcus_object_shape(player.get(), editIndex, &shape, nullptr, nullptr),
            "Read imported text placement and transform");
        shape.scale[0] = 1.25f; shape.scale[1] = .85f;
        require(marcus_set_object_shape(player.get(), editIndex, &shape), "Resize text before editing");
        require(marcus_render(player.get(), 320, 180, 1, 0, 0, 1, &image), "Render text before editing");
        const std::vector<unsigned char> beforeEdit(image.rgba, image.rgba + image.pitch * image.height);
        auto editedText = settings; std::strcpy(editedText.text, "Edited"); editedText.font = otherFont.chunk; editedText.shape = 1;
        require(marcus_set_text(player.get(), editIndex, &editedText), "Edit reopened text wording, font and shape");
        MarcusObject updated = {}; MarcusObjectShape updatedShape = {};
        require(marcus_object(player.get(), editIndex, &updated) && updated.actor_id == original.actor_id &&
            updated.chunk == original.chunk && updated.first_frame == original.first_frame && updated.last_frame == original.last_frame &&
            updated.action == original.action && updated.cel == original.cel && updated.x == original.x && updated.y == original.y && updated.z == original.z &&
            std::string(updated.name) == "Edited", "Text edit retains placement, identity and animation");
        require(marcus_object_shape(player.get(), editIndex, &updatedShape, nullptr, nullptr) &&
            std::memcmp(&shape, &updatedShape, sizeof(shape)) == 0, "Text edit retains rotation and scale");
        require(marcus_render(player.get(), 320, 180, 1, 0, 0, 1, &image), "Render edited text");
        const std::vector<unsigned char> editedPixels(image.rgba, image.rgba + image.pitch * image.height);
        require(beforeEdit != editedPixels, "Editing changes the visible lettering");
        const auto editedPath = (std::filesystem::u8path(argv[3]).parent_path() / "edited-text.3mm").u8string();
        require(marcus_save_copy(player.get(), editedPath.c_str()), "Save edited text and transforms");
        require(marcus_undo(player.get()) && marcus_text(player.get(), editIndex, &settings) && std::string(settings.text) == words &&
            settings.shape == 0 && settings.font == font.chunk, "One undo restores wording, font and shape");
        require(marcus_render(player.get(), 320, 180, 1, 0, 0, 1, &image) &&
            beforeEdit == std::vector<unsigned char>(image.rgba, image.rgba + image.pitch * image.height), "Text undo restores exact pixels");
        require(marcus_open(player.get(), editedPath.c_str(), argv[1], argv[2]) && marcus_seek(player.get(), 2), "Reopen edited text");
        require(marcus_info(player.get(), &after) && after.object_count == 3, "Editing never inserts an extra object");
        bool editedFound = false, otherUnchanged = false;
        for (int i = 0; i < after.object_count; ++i)
        {
            MarcusObject object = {};
            require(marcus_object(player.get(), i, &object), "Read saved text edit");
            if (std::string(object.name) == "Edited")
            {
                require(marcus_text(player.get(), i, &settings) && std::string(settings.text) == "Edited" &&
                    settings.shape == 1 && settings.font == otherFont.chunk, "Native save retains edited text settings");
                editedFound = true;
            }
            if (std::string(object.name) == "Arc") otherUnchanged = true;
        }
        require(editedFound && otherUnchanged && marcus_render(player.get(), 320, 180, 1, 0, 0, 1, &image) &&
            editedPixels == std::vector<unsigned char>(image.rgba, image.rgba + image.pitch * image.height),
            "Edited text native round trip preserves exact pixels and other objects");
        const int materialCount = marcus_material_count(player.get(), argv[2]);
        require(materialCount > 0, "List native materials");
        MarcusTextMaterial pattern = {}, plain = {};
        bool hasPattern = false, hasPlain = false;
        for (int i = 0; i < materialCount && (!hasPattern || !hasPlain); ++i)
        {
            MarcusProp entry = {}; MarcusTextMaterial material = {};
            require(marcus_material(player.get(), i, &entry) && marcus_text_material_preset(player.get(), entry.chunk, &material) &&
                material.enabled && material.preset && material.source == -1 && material.chunk == entry.chunk,
                "Read native material preset with its retail identity");
            if (material.textured) { pattern = material; hasPattern = true; }
            else { plain = material; hasPlain = true; }
        }
        require(hasPattern && hasPlain, "Native catalogue has solid colours and patterns");
        auto missing = pattern;
        require(!marcus_text_material_preset(player.get(), 0xffffffffUL, &missing) && missing.chunk == pattern.chunk,
            "A missing preset leaves the previous material identity available");
        editIndex = -1;
        for (int i = 0; i < after.object_count; ++i)
        {
            MarcusObject object = {}; marcus_object(player.get(), i, &object);
            if (std::string(object.name) == "Edited") editIndex = i;
        }
        require(editIndex >= 0 && marcus_text(player.get(), editIndex, &settings), "Read text material");
        auto appearanceEdit = settings; appearanceEdit.appearance = pattern;
        auto &material = appearanceEdit.appearance;
        material.ambient = .22f; material.diffuse = .7f; material.specular = .15f; material.shininess = 37;
        material.mapping[0] = .8f; material.mapping[1] = .6f; material.mapping[2] = -.6f; material.mapping[3] = .8f;
        material.mapping[4] = .125f; material.mapping[5] = -.25f;
        require(marcus_set_text(player.get(), editIndex, &appearanceEdit), "Apply text lighting and transformed pattern");
        MarcusText readAppearance = {};
        auto appearanceMatches = [&](const MarcusTextMaterial &value) {
            if (!value.textured || std::abs(value.ambient - material.ambient) > .00002f ||
                std::abs(value.diffuse - material.diffuse) > .00002f || std::abs(value.specular - material.specular) > .00002f ||
                std::abs(value.shininess - material.shininess) > .00002f) return false;
            for (int i = 0; i < 6; ++i) if (std::abs(value.mapping[i] - material.mapping[i]) > .00002f) return false;
            return true;
        };
        require(marcus_text(player.get(), editIndex, &readAppearance) && appearanceMatches(readAppearance.appearance), "Material properties match native precision");
        const auto materialDocument = marcus_document(player.get());
        require(marcus_set_text(player.get(), editIndex, &readAppearance) && marcus_document(player.get()) == materialDocument, "Unchanged appearance is a no-op");
        auto invalidMaterial = readAppearance; invalidMaterial.appearance.ambient = 2;
        require(!marcus_set_text(player.get(), editIndex, &invalidMaterial) && marcus_document(player.get()) == materialDocument, "Reject invalid material without changing the movie");
        require(marcus_render(player.get(), 320, 180, 1, 0, 0, 1, &image), "Render textured text");
        const std::vector<unsigned char> materialPixels(image.rgba, image.rgba + image.pitch * image.height);
        require(materialPixels != editedPixels, "Changing appearance changes the rendered word");
        require(marcus_select_scene(player.get(), 0) && marcus_seek(player.get(), 2) &&
            marcus_text(player.get(), editIndex, &readAppearance) && appearanceMatches(readAppearance.appearance) &&
            std::strcmp(readAppearance.text, appearanceEdit.text) == 0 &&
            marcus_render(player.get(), 320, 180, 1, 0, 0, 1, &image) &&
            materialPixels == std::vector<unsigned char>(image.rgba, image.rgba + image.pitch * image.height),
            "Scene selection restores the edited text and transformed pattern");
        MarcusObjectShape clipboardShape{};
        require(marcus_object_shape(player.get(), editIndex, &clipboardShape, nullptr, nullptr),
            "Read the text shape before copying unsaved edits");
        clipboardShape.scale[2] = 1.375f;
        require(marcus_set_object_shape(player.get(), editIndex, &clipboardShape), "Resize live text before copying it");
        MarcusBounds copiedBounds{};
        require(marcus_object_bounds(player.get(), editIndex, &copiedBounds) && copiedBounds.valid,
            "Read the transformed text bounds before copying");
        const auto clipboardDocument = marcus_document(player.get());
        Clipboard textCopy(marcus_copy_object(player.get(), editIndex), marcus_object_clipboard_destroy);
        require(textCopy && marcus_document(player.get()) == clipboardDocument && marcus_undo(player.get()),
            "Copy the pending material and pose without publishing a document edit");
        const auto materialPath = (std::filesystem::u8path(argv[3]).parent_path() / "material-text.3mm").u8string();
        require(marcus_save_copy(player.get(), materialPath.c_str()), "Save material and texture placement");
        MarcusObject textBefore = {}, textAfter = {};
        auto animatedText = readAppearance;
        std::strcpy(animatedText.text, "Animated");
        auto unavailableFont = animatedText;
        unavailableFont.font_source = 123456789;
        const auto pendingTextDocument = marcus_document(player.get());
        require(!marcus_set_text(player.get(), editIndex, &unavailableFont) &&
            marcus_document(player.get()) == pendingTextDocument,
            "Reject a different non-retail font while retaining the current text revision");
        animatedText.appearance = {};
        require(marcus_set_text(player.get(), editIndex, &animatedText) &&
            marcus_object(player.get(), editIndex, &textBefore) &&
            marcus_tweak_object_path(player.get(), editIndex, 1, 0, 0) &&
            marcus_object(player.get(), editIndex, &textAfter) && textAfter.actor_id == textBefore.actor_id &&
            std::abs(textAfter.x - textBefore.x - 1) < .001f &&
            marcus_text(player.get(), editIndex, &readAppearance) && appearanceMatches(readAppearance.appearance) &&
            std::strcmp(readAppearance.text, animatedText.text) == 0,
            "Committing a text path edit retains its pending wording and transformed pattern");
        require(marcus_undo(player.get()) && marcus_object(player.get(), editIndex, &textAfter) &&
            textAfter.x == textBefore.x && marcus_text(player.get(), editIndex, &readAppearance) &&
            appearanceMatches(readAppearance.appearance) && std::strcmp(readAppearance.text, animatedText.text) == 0,
            "Undo the path edit while retaining its pending appearance");
        require(marcus_undo(player.get()) && marcus_text(player.get(), editIndex, &readAppearance) &&
            std::strcmp(readAppearance.text, appearanceEdit.text) == 0 && appearanceMatches(readAppearance.appearance),
            "Undo the wording change while retaining the original pattern edit");
        require(marcus_undo(player.get()) && marcus_render(player.get(), 320, 180, 1, 0, 0, 1, &image) &&
            editedPixels == std::vector<unsigned char>(image.rgba, image.rgba + image.pitch * image.height), "Undo restores the original material pixels");
        require(marcus_open(player.get(), materialPath.c_str(), argv[1], argv[2]) && marcus_seek(player.get(), 2), "Reopen text appearance");
        for (int i = 0; i < 3; ++i)
        {
            MarcusObject object = {}; marcus_object(player.get(), i, &object);
            if (std::string(object.name) == "Edited") editIndex = i;
        }
        require(marcus_text(player.get(), editIndex, &settings) && appearanceMatches(settings.appearance) &&
            marcus_render(player.get(), 320, 180, 1, 0, 0, 1, &image) && materialPixels ==
            std::vector<unsigned char>(image.rgba, image.rgba + image.pitch * image.height), "Native material round trip preserves properties and exact pixels");
        player.reset(marcus_create());
        require(marcus_add_scene(player.get(), 11, argv[1], argv[2]), "Open a new destination movie");
        const int pastedText = marcus_paste_object(player.get(), textCopy.get());
        MarcusText pastedSettings = {};
        require(pastedText >= 0 && marcus_object(player.get(), pastedText, &pasted) && pasted.visible && pasted.first_frame == 1 &&
            marcus_text(player.get(), pastedText, &pastedSettings) && std::string(pastedSettings.text) == "Edited" &&
            pastedSettings.font == otherFont.chunk && appearanceMatches(pastedSettings.appearance),
            "Paste rebases the entrance and keeps the embedded text, font and material");
        MarcusBounds pastedBounds{};
        require(marcus_object_bounds(player.get(), pastedText, &pastedBounds) && pastedBounds.valid,
            "Read the pasted geometry after undo and reload in the source document");
        for (int i = 0; i < 24; ++i)
            require(std::abs(pastedBounds.corners[i] - copiedBounds.corners[i]) < .002f,
                "Paste preserves the copied text geometry and placement");
        const auto clipboardPath = (std::filesystem::u8path(argv[3]).parent_path() / "clipboard-text.3mm").u8string();
        require(marcus_save_copy(player.get(), clipboardPath.c_str()) &&
            marcus_open(player.get(), clipboardPath.c_str(), argv[1], argv[2]) &&
            marcus_text(player.get(), 0, &pastedSettings) && appearanceMatches(pastedSettings.appearance),
            "Pasted text preserves its material after native save and reopen");
        require(marcus_open(player.get(), materialPath.c_str(), argv[1], argv[2]) && marcus_seek(player.get(), 2),
            "Return to the source movie after paste");
        const auto previewDocument = marcus_document(player.get());
        auto previewFile = MarcusPrepareTextPreview(player.get(), editIndex, settings);
        require(bool(previewFile) && marcus_document(player.get()) == previewDocument, "Prepare preview without changing the movie");
        const std::string previewPath = marcus_file_lease_path(previewFile.get());
        const auto preview = RunPreviewWorker(previewPath, argv[1], [] { return false; }, "20 -10 1",
            false, {}, false, false, true);
        require(preview.error.empty() && preview.width == 480 && preview.height == 360 && !preview.rgba.empty(), "Text preview renders existing font and material independently");
        {
            const auto folder = std::filesystem::u8path(argv[3]).parent_path();
            const auto utf8Path = folder / std::filesystem::u8path("text preview - Caf\xc3\xa9.chk");
            std::filesystem::copy_file(std::filesystem::u8path(previewPath), utf8Path, std::filesystem::copy_options::overwrite_existing);
            const std::unique_ptr<char, decltype(&SDL_free)> executable(marcus_preview_executable(), SDL_free);
            require(bool(executable), "Find the text preview helper");
            const char *args[]{executable.get(), previewPath.c_str(), argv[1], "--text-live", nullptr};
            const std::unique_ptr<SDL_Process, decltype(&marcus_preview_process_close)> worker(
                marcus_preview_process_start(args, 1, 1), marcus_preview_process_close);
            require(bool(worker), "Launch the native text preview session");
            const auto ask = [&](const std::string &command) {
                return RequestPreviewWorker(worker.get(), command, true, [] { return false; });
            };
            const auto load = [&](const std::filesystem::path &path) {
                std::ostringstream command;
                command << "load " << std::quoted(path.u8string()) << " 20 -10 1 480 360\n";
                return ask(command.str());
            };
            const auto missing = load(folder / "unavailable-preview-asset.chk");
            require(!missing.error.empty(), "A missing replacement reports a local error");
            const auto retained = ask("view 20 -10 1 480 360\n");
            const auto reloaded = load(utf8Path);
            require(retained.error.empty() && retained.rgba == preview.rgba && reloaded.error.empty() &&
                    reloaded.rgba == preview.rgba && marcus_document(player.get()) == previewDocument,
                    "Failed replacement retains the prior text and a UTF-8 replacement renders the same pixels");
            const auto invalidCamera = ask("view 20 -10 1 -1 360\n");
            const auto decimalCamera = ask("view +2.0e1-1.0e1 +1.0 480 360\n");
            require(invalidCamera.error == "Invalid text preview camera." && decimalCamera.error.empty() &&
                    decimalCamera.rgba == preview.rgba,
                    "An out-of-range camera gets an error and the stream continues with decimal fields");
        }
        {
            auto inherited = settings;
            inherited.appearance = {};
            inherited.appearance.preset = 1;
            inherited.appearance.chunk = 0xffffffffUL;
            const auto draft = MarcusPrepareTextPreview(player.get(), editIndex, inherited);
            require(bool(draft), "Prepare the current object's material with the appearance override disabled");
            const auto rendered = RunPreviewWorker(marcus_file_lease_path(draft.get()), argv[1], [] { return false; },
                "20 -10 1", false, {}, false, false, true);
            require(rendered.error.empty() && rendered.width == preview.width && rendered.height == preview.height &&
                rendered.rgba == preview.rgba && marcus_document(player.get()) == previewDocument,
                "A disabled appearance retains the live material and document");
        }
        // Exercise the C worker boundary without creating a dialog or UI context.
        auto textPreview = std::unique_ptr<MarcusTextPreview, decltype(&text_preview_destroy)>(
            text_preview_create(), text_preview_destroy);
        auto unterminated = settings;
        std::memset(unterminated.text, 'A', sizeof(unterminated.text));
        require(textPreview && !text_preview_start(textPreview.get(), player.get(), editIndex, &unterminated, argv[1],
            20, -10, 1) && text_preview_error(textPreview.get())[0] && marcus_document(player.get()) == previewDocument,
            "Reject an unterminated preview name without changing the movie");
        require(textPreview && text_preview_start(textPreview.get(), player.get(), editIndex, &settings, argv[1],
            -90, 20, 2), "Start a cancellable C text preview");
        text_preview_stop(textPreview.get());
        MarcusImage previewImage = {};
        require(text_preview_poll(textPreview.get(), &previewImage) == 0, "Cancelled preview does not publish an image");
        require(text_preview_start(textPreview.get(), player.get(), editIndex, &settings, argv[1], 20, -10, 1),
            "Restart C text preview after cancellation");
        const auto previewDeadline = SDL_GetTicks() + 20000;
        int previewReady = 0;
        while (!(previewReady = text_preview_poll(textPreview.get(), &previewImage)) && SDL_GetTicks() < previewDeadline)
            SDL_Delay(5);
        require(previewReady == 1 && previewImage.width == preview.width && previewImage.height == preview.height &&
            previewImage.pitch == preview.width * 4 &&
            std::memcmp(previewImage.rgba, preview.rgba.data(), preview.rgba.size()) == 0 &&
            marcus_document(player.get()) == previewDocument, "C preview preserves exact pixels and the live document");
        require(text_preview_poll(textPreview.get(), &previewImage) == 0, "C preview publishes a completed image only once");
        const auto angled = RunPreviewWorker(previewPath, argv[1], [] { return false; }, "-25 10 1.5",
            false, {}, false, false, true);
        require(angled.error.empty() && angled.rgba != preview.rgba, "Reference orbit produces a different view");
        const auto waitPreview = [&] {
            const auto deadline = SDL_GetTicks() + 20000;
            int ready = 0;
            while (!(ready = text_preview_poll(textPreview.get(), &previewImage)) && SDL_GetTicks() < deadline)
                SDL_Delay(1);
            return ready;
        };
        // Warm camera requests reuse the renderer and template; no UI is created.
        const auto warmStart = SDL_GetTicksNS();
        for (int i = 0; i < 20; ++i)
        {
            const bool alternate = (i % 2) == 0;
            require(text_preview_view(textPreview.get(), alternate ? -25.f : 20.f, alternate ? 10.f : -10.f,
                alternate ? 1.5f : 1.f), "Queue a camera request on the existing text session");
            const auto &expected = alternate ? angled : preview;
            require(waitPreview() == 1 && std::memcmp(previewImage.rgba, expected.rgba.data(), expected.rgba.size()) == 0,
                "Persistent camera views retain exact one-shot pixels, including reset");
        }
        const double warmSeconds = (SDL_GetTicksNS() - warmStart) / 1000000000.0;
        std::printf("Persistent text preview: 20 warm views in %.3f s (%.1f views/s).\n", warmSeconds, 20 / warmSeconds);
        for (int i = 0; i < 100; ++i) text_preview_view(textPreview.get(), float(i), 0, 1);
        require(text_preview_view(textPreview.get(), -25, 10, 1.5f), "Coalesce a burst to its final camera request");
        bool finalView = false;
        const auto burstDeadline = SDL_GetTicks() + 20000;
        while (!finalView && SDL_GetTicks() < burstDeadline)
        {
            const int ready = text_preview_poll(textPreview.get(), &previewImage);
            require(ready >= 0, "Coalesced camera transport remains valid");
            finalView = ready == 1 && std::memcmp(previewImage.rgba, angled.rgba.data(), angled.rgba.size()) == 0;
            if (!finalView) SDL_Delay(1);
        }
        require(finalView, "The final camera in a burst is eventually rendered");
        require(text_preview_view(textPreview.get(), 0, 0, 0) && waitPreview() == -1 && text_preview_error(textPreview.get())[0],
            "Invalid camera receives a bounded failure response");
        require(text_preview_view(textPreview.get(), 20, -10, 1) && waitPreview() == 1 &&
            std::memcmp(previewImage.rgba, preview.rgba.data(), preview.rgba.size()) == 0,
            "A camera error does not destroy the loaded renderer");
        require(text_preview_view(textPreview.get(), -25, 10, 1.5f) &&
            text_preview_start(textPreview.get(), player.get(), editIndex, &settings, argv[1], 20, -10, 1) &&
            waitPreview() == 1 && std::memcmp(previewImage.rgba, preview.rgba.data(), preview.rgba.size()) == 0 &&
            marcus_document(player.get()) == previewDocument, "Replacing a session rejects stale in-flight images");
        const auto missingResources = (std::filesystem::u8path(argv[3]).parent_path() / "unavailable-preview-resources.chk").u8string();
        require(text_preview_start(textPreview.get(), player.get(), editIndex, &settings, missingResources.c_str(),
            20, -10, 1) && waitPreview() == -1 && text_preview_error(textPreview.get())[0],
            "Changing resources cannot reuse the previous renderer");
        require(text_preview_start(textPreview.get(), player.get(), editIndex, &settings, argv[1], 20, -10, 1) &&
            waitPreview() == 1 && std::memcmp(previewImage.rgba, preview.rgba.data(), preview.rgba.size()) == 0,
            "Valid resources recover after a failed renderer replacement");
        require(text_preview_start(textPreview.get(), player.get(), editIndex, &settings, argv[1], 20, -10, 0) &&
            waitPreview() == -1 && text_preview_error(textPreview.get())[0] &&
            text_preview_view(textPreview.get(), 20, -10, 1) && waitPreview() == 1 &&
            std::memcmp(previewImage.rgba, preview.rgba.data(), preview.rgba.size()) == 0,
            "A new draft with a rejected camera remains available for the corrected view");
        // Gallery samples use native font/shape/material variants, never the live object.
        for (int kind = 0; kind < 3; ++kind)
        {
            auto sample = settings;
            std::strcpy(sample.text, kind == 0 ? "Once upon a time..." : kind == 1 ? "Caf\xc3\xa9" : "My words");
            sample.shape = kind == 1 ? 3 : 0;
            sample.appearance = kind == 2 ? pattern : plain;
            if (kind == 0) { sample.font = otherFont.chunk; sample.font_source = -1; }
            auto sampleFile = MarcusPrepareTextPreview(player.get(), -1, sample);
            require(bool(sampleFile), "Prepare a private gallery sample");
            const auto reference = RunPreviewWorker(marcus_file_lease_path(sampleFile.get()), argv[1], [] { return false; },
                "20 -10 1", false, {}, false, false, true);
            require(reference.error.empty() && !reference.rgba.empty() &&
                text_preview_start(textPreview.get(), player.get(), -1, &sample, argv[1], 20, -10, 1) &&
                waitPreview() == 1 && std::memcmp(previewImage.rgba, reference.rgba.data(), reference.rgba.size()) == 0 &&
                marcus_document(player.get()) == previewDocument,
                "Persistent gallery template loads preserve exact font/shape/material pixels and document identity");
        }
        auto detailedSample = settings;
        std::strcpy(detailedSample.text, "The quick brown fox jumped over the lazy dog.");
        require(!text_preview_start_sized(textPreview.get(), player.get(), -1, &detailedSample, argv[1], 20, -10, 1, 0, 720) &&
            !text_preview_start_sized(textPreview.get(), player.get(), -1, &detailedSample, argv[1], 20, -10, 1, 1025, 720),
            "Detailed preview sizes remain within the bounded transport limits");
        require(text_preview_start_sized(textPreview.get(), player.get(), -1, &detailedSample, argv[1], 20, -10, 1, 960, 720) &&
            waitPreview() == 1 && previewImage.width == 960 && previewImage.height == 720 && previewImage.pitch == 960 * 4,
            "Gallery renders provide native high-resolution pixels for long wording");
        size_t covered = 0;
        for (int y = 0; y < previewImage.height; ++y)
            for (int x = 0; x < previewImage.width; ++x)
                if (previewImage.rgba[y * previewImage.pitch + x * 4 + 3]) ++covered;
        require(covered > 0 && covered < size_t(960 * 720) / 2 && marcus_document(player.get()) == previewDocument,
            "Detailed previews retain transparent trim margins without changing the movie");
        require(text_preview_view(textPreview.get(), -25, 10, 1.5f) && waitPreview() == 1 &&
            previewImage.width == 960 && previewImage.height == 720,
            "Camera updates retain the session's chosen resolution");
        require(text_preview_start(textPreview.get(), player.get(), editIndex, &settings, argv[1], 20, -10, 1) &&
            waitPreview() == 1 && previewImage.width == 480 && previewImage.height == 360 &&
            std::memcmp(previewImage.rgba, preview.rgba.data(), preview.rgba.size()) == 0,
            "Returning to ordinary previews preserves their original pixels and dimensions");
        text_preview_stop(textPreview.get());
        text_preview_stop(textPreview.get());
        require(text_preview_poll(textPreview.get(), &previewImage) == 0 && !text_preview_view(textPreview.get(), 0, 0, 1),
            "Stopped preview publishes no stale image and rejects camera requests");
        auto wording = settings; std::strcpy(wording.text, "Pattern");
        require(marcus_set_text(player.get(), editIndex, &wording) && marcus_text(player.get(), editIndex, &readAppearance) &&
            appearanceMatches(readAppearance.appearance), "Changing wording retains an imported patterned material");
        require(marcus_undo(player.get()), "Undo wording change");
        auto restyled = settings; restyled.appearance = plain;
        const auto restyledPath = (std::filesystem::u8path(argv[3]).parent_path() / "restyled-text.3mm").u8string();
        require(marcus_set_text(player.get(), editIndex, &restyled) && marcus_save_copy(player.get(), restyledPath.c_str()),
            "Replace a material embedded by an earlier save");
        require(marcus_open(player.get(), restyledPath.c_str(), argv[1], argv[2]) && marcus_seek(player.get(), 2) &&
            marcus_text(player.get(), editIndex, &readAppearance) && !readAppearance.appearance.textured &&
            readAppearance.appearance.index_base == plain.index_base, "Replacement material survives native reopen");
        auto styledNew = settings; std::strcpy(styledNew.text, "Styled"); styledNew.appearance = plain;
        MarcusObject retainedText{};
        require(marcus_object(player.get(), editIndex, &retainedText) && marcus_set_orbit_target(player.get(), editIndex) &&
            marcus_render(player.get(), 320, 180, 0, 25, -10, 1.2f, &image), "Frame existing text before insertion");
        const auto heldCamera = image.projection;
        const int styled = marcus_add_text_options(player.get(), &styledNew);
        require(styled >= 0 && marcus_text(player.get(), styled, &readAppearance) && !readAppearance.appearance.textured,
            "Create text with a chosen solid material");
        require(marcus_undo(player.get()) && marcus_info(player.get(), &after) && after.object_count == 3,
            "Creating styled text is one undo step");
        MarcusObject afterUndo{};
        require(after.frame == 2 && marcus_object(player.get(), editIndex, &afterUndo) &&
            afterUndo.actor_id == retainedText.actor_id && std::strcmp(afterUndo.name, retainedText.name) == 0 &&
            marcus_render(player.get(), 320, 180, 0, 25, -10, 1.2f, &image) &&
            std::equal(heldCamera.transform, heldCamera.transform + 12, image.projection.transform),
            "Undo styled insertion retains the existing actor, name, frame and inspection camera");
        const auto styledPath = (std::filesystem::u8path(argv[3]).parent_path() / "styled-new-text.3mm").u8string();
        require(marcus_add_text_options(player.get(), &styledNew) >= 0 && marcus_save_copy(player.get(), styledPath.c_str()) &&
            marcus_open(player.get(), styledPath.c_str(), argv[1], argv[2]) && marcus_seek(player.get(), 2) &&
            marcus_info(player.get(), &after) && after.object_count == 4, "Save and reopen styled new text");
        bool styledFound = false;
        for (int i = 0; i < after.object_count; ++i)
        {
            MarcusObject object = {}; marcus_object(player.get(), i, &object);
            if (std::string(object.name) != "Styled") continue;
            require(marcus_text(player.get(), i, &readAppearance) && !readAppearance.appearance.textured &&
                readAppearance.appearance.index_base == plain.index_base, "New text retains its chosen native material");
            styledFound = true;
        }
        require(styledFound, "Find the newly styled text after reopen");
        int animated = -1;
        for (int i = 0; i < after.object_count; ++i)
        {
            MarcusObject value = {};
            if (marcus_object(player.get(), i, &value) && value.actor_id == actorObject.actor_id) animated = i;
        }
        MarcusObject atStart = {}, atEdit = {};
        require(animated >= 0 && marcus_object(player.get(), animated, &atStart), "Find actor to animate");
        const int actionCount = marcus_object_action_count(player.get(), animated);
        MarcusObjectAction action = {};
        int chosen = -1;
        for (int i = 0; i < actionCount; ++i)
            if (i != atStart.action && marcus_object_action(player.get(), i, &action) && action.cels > 1)
            { chosen = i; break; }
        require(chosen >= 0 && action.name[0], "List the selected actor's actions and cels");
        const auto actionPreviewDocument = marcus_document(player.get());
        MarcusImage actionPreview = {};
        require(marcus_render(player.get(), 320, 180, 1, 0, 0, 1, &image), "Render the scene before previewing an action");
        const std::vector<unsigned char> scenePixels(image.rgba, image.rgba + image.pitch * image.height);
        require(marcus_action_preview(player.get(), animated, chosen, 0, 1, 25, -10, 1, 160, 180, &actionPreview),
            "Render the first cel of an isolated action preview");
        const auto firstProjection = actionPreview.projection;
        const std::vector<unsigned char> firstCel(actionPreview.rgba, actionPreview.rgba + actionPreview.pitch * actionPreview.height);
        require(marcus_action_preview(player.get(), animated, chosen, 1, 1, 25, -10, 1, 160, 180, &actionPreview) &&
            std::memcmp(firstCel.data(), actionPreview.rgba, firstCel.size()) != 0,
            "Advancing the preview changes the rendered pose");
        for (int i = 0; i < 12; ++i)
            require(std::abs(firstProjection.transform[i] - actionPreview.projection.transform[i]) < .0001f,
                "Action cels share stable preview framing");
        require(marcus_render(player.get(), 320, 180, 1, 0, 0, 1, &image) &&
            std::memcmp(scenePixels.data(), image.rgba, scenePixels.size()) == 0 &&
            marcus_document(player.get()) == actionPreviewDocument && marcus_info(player.get(), &after) && after.frame == 2,
            "The isolated action preview leaves the scene image and playhead unchanged");
        const auto beforeCelEnd = after.last_frame;
        require(!marcus_set_object_action(player.get(), animated, chosen, action.cels, 0) &&
            marcus_document(player.get()) == actionPreviewDocument && marcus_info(player.get(), &after) &&
            after.frame == 2 && after.last_frame == beforeCelEnd && marcus_object(player.get(), animated, &atEdit) &&
            atEdit.action == atStart.action && atEdit.cel == atStart.cel,
            "A rejected cel leaves the actor, playhead, and scene range unchanged");
        require(marcus_set_object_action(player.get(), animated, chosen, 0, 0) &&
            marcus_add_frame(player.get(), 1) && marcus_object(player.get(), animated, &atEdit) &&
            atEdit.action == chosen && atEdit.cel == 1 && atEdit.x == atStart.x,
            "A non-frozen action progresses in place after the end of the path");
        require(marcus_undo(player.get()) && marcus_seek(player.get(), 2), "Undo the added frame");
        require(marcus_set_object_action(player.get(), animated, chosen, 1, 1) &&
            marcus_object(player.get(), animated, &atEdit) && atEdit.action == chosen && atEdit.cel == 1 &&
            atEdit.chunk == atStart.chunk && marcus_info(player.get(), &after) && after.frame == 2,
            "Set an action and frozen cel on the same actor at the playhead");
        require(marcus_seek(player.get(), 1) && marcus_object(player.get(), animated, &atEdit) &&
            atEdit.action == atStart.action, "An action edit leaves earlier frames alone");
        MarcusObjectShape animatedShape = {};
        MarcusBounds beforeTweak = {}, afterTweak = {};
        require(marcus_seek(player.get(), 2) &&
            marcus_object_shape(player.get(), animated, &animatedShape, nullptr, nullptr),
            "Read the actor's editable shape");
        animatedShape.scale[0] = 1.5f;
        require(marcus_set_object_shape(player.get(), animated, &animatedShape) &&
            marcus_object_bounds(player.get(), animated, &beforeTweak) && beforeTweak.valid,
            "Resize the actor before editing the native path");
        require(marcus_tweak_object_path(player.get(), animated, 2, 0, 0) &&
            marcus_object(player.get(), animated, &atEdit) && std::abs(atEdit.x - atStart.x - 2) < .001f,
            "Tweak the path position at the current frame");
        require(marcus_object_bounds(player.get(), animated, &afterTweak) && afterTweak.valid,
            "Read the bounds after the path edit");
        for (int i = 0; i < 24; ++i)
            require(std::abs(afterTweak.corners[i] - beforeTweak.corners[i] - (i % 3 == 0 ? 2.f : 0.f)) < .01f,
                "The path edit retains pending size edits");
        require(marcus_undo(player.get()) && marcus_object(player.get(), animated, &atEdit) && atEdit.x == atStart.x &&
            marcus_info(player.get(), &after),
            "Undo restores the actor's path position");
        const auto routeLast = atEdit.last_frame;
        const auto routeEnd = after.last_frame;
        const auto routeDocument = marcus_document(player.get());
        const MarcusPathPoint badPoints[] = {{20, 0, 0}, {70000.f, 0, 0}};
        require(!marcus_record_object_path(player.get(), animated, badPoints, 2, 1) &&
            marcus_document(player.get()) == routeDocument && marcus_info(player.get(), &after) &&
            after.frame == 2 && after.last_frame == routeEnd && marcus_object(player.get(), animated, &atEdit) &&
            atEdit.x == atStart.x && atEdit.last_frame == routeLast,
            "An invalid route leaves no partially applied path or scene extension");
        const MarcusPathPoint points[] = {{20, 0, 0}, {40, 0, 0}, {60, 0, 10}};
        require(marcus_record_object_path(player.get(), animated, points, 3, 1) &&
            marcus_info(player.get(), &after) && after.last_frame > 2,
            "Record a native path and extend the scene");
        const auto endpoint = after.last_frame;
        require(marcus_seek(player.get(), endpoint) && marcus_object(player.get(), animated, &atEdit) &&
            atEdit.chunk == atStart.chunk && atEdit.x > atStart.x + 10, "The live recorded path moves the actor over time");
        require(marcus_seek(player.get(), 2), "Return to the start of the edited route");
        Clipboard actionCopy(marcus_copy_object(player.get(), animated), marcus_object_clipboard_destroy);
        require(bool(actionCopy), "Copy the actor with its unsaved route and frozen cel");
        const int copiedRoute = marcus_paste_object(player.get(), actionCopy.get());
        MarcusObject copiedEndpoint{};
        require(copiedRoute >= 0 && marcus_seek(player.get(), endpoint) &&
            marcus_object(player.get(), copiedRoute, &copiedEndpoint) && copiedEndpoint.x == atEdit.x &&
            copiedEndpoint.y == atEdit.y && copiedEndpoint.z == atEdit.z && copiedEndpoint.action == chosen,
            "Paste keeps the unsaved route and action through the extended scene");
        const auto copiedActorId = copiedEndpoint.actor_id;
        require(marcus_tweak_object_path(player.get(), copiedRoute, 2, 0, 0) &&
            marcus_object(player.get(), copiedRoute, &copiedEndpoint) && std::abs(copiedEndpoint.x - atEdit.x - 2) < .001f,
            "Edit the pasted route before saving");
        if (std::getenv("MARCUS_ASM_WORKER"))
            require(marcus_set_renderer(player.get(), MARCUS_RENDERER_BRENDER_ASM) &&
                marcus_render(player.get(), 320, 180, 1, 0, 0, 1, &image) &&
                marcus_set_renderer(player.get(), MARCUS_RENDERER_BRENDER),
                "Render the edited route at its endpoint through the assembly worker");
        const auto animationPath = (std::filesystem::u8path(argv[3]).parent_path() / "animated-actor.3mm").u8string();
        require(marcus_save_copy(player.get(), animationPath.c_str()) &&
            marcus_open(player.get(), animationPath.c_str(), argv[1], argv[2]) && marcus_seek(player.get(), endpoint),
            "Save and reopen the edited native action and path");
        MarcusObject reopenedPath = {};
        require(marcus_object(player.get(), animated, &reopenedPath) && reopenedPath.actor_id == atStart.actor_id &&
            reopenedPath.x == atEdit.x && reopenedPath.y == atEdit.y && reopenedPath.z == atEdit.z &&
            reopenedPath.action == chosen, "Reopened action and route retain object identity, position and action");
        require(marcus_object(player.get(), copiedRoute, &pasted) && pasted.actor_id == copiedActorId &&
            pasted.x == copiedEndpoint.x && pasted.last_frame == copiedEndpoint.last_frame,
            "The saved pasted actor retains its edited endpoint and lifetime");
        const MarcusPathPoint detour[] = {{0, 4, 0}, {4, 4, 0}};
        require(marcus_seek(player.get(), 25) && marcus_record_object_path(player.get(), animated, detour, 2, 0) &&
            marcus_info(player.get(), &after) && after.last_frame > endpoint &&
            marcus_seek(player.get(), after.last_frame) && marcus_object(player.get(), animated, &atEdit) &&
            std::abs(atEdit.x - reopenedPath.x) < .01f && std::abs(atEdit.z - reopenedPath.z) < .01f,
            "Rejoin the remaining path and keep its endpoint inside the scene");
        require(marcus_undo(player.get()) && marcus_seek(player.get(), endpoint), "Undo the rejoined path");
        MarcusProp prop = {};
        require(marcus_prop_count(player.get(), argv[2]) > 0 && marcus_prop(player.get(), 0, &prop),
            "Find a prop to animate");
        const int movingProp = marcus_add_prop(player.get(), prop.chunk);
        MarcusObject stationary = {}, movedProp = {};
        const MarcusPathPoint propPoints[] = {{0, 0, 15}, {0, 0, 40}};
        require(movingProp >= 0 && marcus_object(player.get(), movingProp, &stationary) &&
            marcus_record_object_path(player.get(), movingProp, propPoints, 2, 1) &&
            marcus_info(player.get(), &after) && after.last_frame > endpoint &&
            marcus_seek(player.get(), after.last_frame) && marcus_object(player.get(), movingProp, &movedProp) &&
            movedProp.z > stationary.z + 10, "Record a multi-frame path for a stationary prop");
        require(marcus_undo(player.get()) && marcus_info(player.get(), &after) && after.last_frame == endpoint &&
            after.frame == endpoint && marcus_object(player.get(), movingProp, &movedProp) &&
            movedProp.chunk == stationary.chunk && movedProp.z == stationary.z,
            "Undo restores the original track, playhead and scene range");

        require(marcus_open(player.get(), materialPath.c_str(), argv[1], argv[2]) && marcus_seek(player.get(), 2) &&
            marcus_object(player.get(), editIndex, &original) && std::strcmp(original.name, "Edited") == 0 &&
            marcus_text(player.get(), editIndex, &settings), "Find the patterned text and retail font for an embedded fixture");
        const auto retailFontNumber = settings.font;
        const auto embeddedDir = std::filesystem::u8path(argv[3]).parent_path() / "embedded-font";
        std::filesystem::create_directories(embeddedDir);
        const auto embedded = embeddedDir / "original.3mm";
        const auto editedEmbedded = (embeddedDir / "edited.3mm").u8string();
        std::filesystem::copy_file(std::filesystem::u8path(materialPath), embedded, std::filesystem::copy_options::overwrite_existing);
        {
            auto movie = MarcusOpenArchive(embedded, MM_PRIVATE_ARCHIVE_EDIT);
            auto fonts = MarcusOpenArchive(std::filesystem::u8path(argv[2]) / "tdfs.3cn", MM_PRIVATE_ARCHIVE_READ);
            require(movie && fonts, "Open native movie and retail font archives");
            MMChunkFileCopy binding;
            const auto source = mm_private_archive_copy_endpoint(fonts.get(), &binding);
            constexpr MMU32 movieCreator = 0x534f4320UL;
            require(mm_private_archive_bind_font(movie.get(), &source, static_cast<MMU32>(original.template_chunk),
                                                 static_cast<MMU32>(settings.font)) == MM_CHUNK_OK &&
                mm_private_archive_save(movie.get(), movieCreator), "Embed the 3D font and bind it to the saved template");
        }
        const auto embeddedPath = embedded.u8string();
        require(marcus_open(player.get(), embeddedPath.c_str(), argv[1], argv[2]) && marcus_seek(player.get(), 2) &&
            marcus_text(player.get(), editIndex, &settings) && settings.font_source == 0,
            "Read the embedded font from the live object");
        auto localWording = settings;
        std::strcpy(localWording.text, "Embedded");
        localWording.appearance = {};
        require(marcus_set_text(player.get(), editIndex, &localWording) &&
            marcus_text(player.get(), editIndex, &readAppearance) && readAppearance.font_source == settings.font_source &&
            readAppearance.font == settings.font && appearanceMatches(readAppearance.appearance) &&
            marcus_save_copy(player.get(), editedEmbedded.c_str()) && marcus_undo(player.get()) &&
            marcus_text(player.get(), editIndex, &readAppearance) && std::strcmp(readAppearance.text, settings.text) == 0,
            "Edit and undo wording using the embedded font and patterned material");
        require(marcus_open(player.get(), editedEmbedded.c_str(), argv[1], argv[2]) && marcus_seek(player.get(), 2) &&
            marcus_text(player.get(), editIndex, &readAppearance) && std::strcmp(readAppearance.text, localWording.text) == 0 &&
            readAppearance.font_source == 0 && readAppearance.font == settings.font && appearanceMatches(readAppearance.appearance),
            "Reopen edited text with the embedded font and patterned material");

        const auto embeddedPreviewDocument = marcus_document(player.get());
        auto localSample = readAppearance;
        localSample.appearance = {};
        auto retailSample = localSample;
        retailSample.font_source = -1;
        retailSample.font = retailFontNumber;
        const auto retailDraft = MarcusPrepareTextPreview(player.get(), editIndex, retailSample);
        require(bool(retailDraft), "Prepare the equivalent retail-font preview with the same material");
        const auto retailImage = RunPreviewWorker(marcus_file_lease_path(retailDraft.get()), argv[1], [] { return false; },
            "20 -10 1", false, {}, false, false, true);
        require(retailImage.error.empty() && !retailImage.rgba.empty() &&
            text_preview_start(textPreview.get(), player.get(), editIndex, &localSample, argv[1], 20, -10, 1) &&
            waitPreview() == 1 && previewImage.width == retailImage.width && previewImage.height == retailImage.height &&
            std::memcmp(previewImage.rgba, retailImage.rgba.data(), retailImage.rgba.size()) == 0 &&
            marcus_document(player.get()) == embeddedPreviewDocument,
            "An isolated embedded-font preview matches its retail font and retains the live material");
        std::puts("Actor and 3D text insertion, native action and path authoring, save/reopen and undo passed.");
        return 0;
    }
    catch (const std::exception &error) { std::fprintf(stderr, "%s\n", error.what()); return 1; }
}
