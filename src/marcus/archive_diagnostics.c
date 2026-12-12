#include "archive_diagnostics.h"
#include "camera_reframe.h"
#include "caption_catalog.h"
#include "mm/actor_archive.h"
#include "mm/caption_edit.h"
#include "mm/movie_scene_journal.h"
#include "mm/scene_data.h"
#include "mm/scene_reframe.h"
#include "mm/text.h"

#define MESSAGE_COUNT(table) (sizeof(table) / sizeof(*(table)))
#define CHECK_MESSAGES(table, last) typedef char table ## _size[MESSAGE_COUNT(table) == (last) + 1 ? 1 : -1]

static const char *const movie_sources[] = {
    NULL,
    "Cannot read movie content sources.",
    "The movie content source table is invalid.",
    "This movie has no available content source IDs.",
    "Cannot allocate the movie content sources.",
    "Cannot write movie content sources.",
    "Cannot link movie content sources.",
    "The copied object uses an unknown content source."
};
CHECK_MESSAGES(movie_sources, MM_MOVIE_SOURCE_EDIT_UNKNOWN);

static const char *const scenes[] = {
    NULL,
    "Cannot create the movie header.",
    "Cannot retain the movie's scene order.",
    "This movie has no available scene slots.",
    "Cannot create the new scene.",
    "Cannot add the new scene to the movie."
};
CHECK_MESSAGES(scenes, MM_MOVIE_SCENE_ARCHIVE_LINK);

static const char *const scene_frames[] = {
    NULL,
    "Cannot read scene metadata.",
    "The scene range must retain its original frames.",
    "Cannot read scene frame events.",
    "Cannot decode scene frame events.",
    "Cannot insert the scene camera change.",
    "Cannot write the edited scene frame events.",
    "Cannot link the edited scene frame events.",
    "Cannot write the extended scene."
};
CHECK_MESSAGES(scene_frames, MM_SCENE_ARCHIVE_EDIT_WRITE_SCENE);

static const char *const actor_edits[] = {
    NULL,
    "The selected object does not belong to this scene.",
    "Cannot read the object placement.",
    "The object placement or shape is out of range.",
    "Cannot write the object placement.",
    "Cannot retain the object animation.",
    "Cannot save the object's appearance.",
    "Cannot read the object's animation events.",
    "Cannot edit the object's animation events.",
    "Cannot write the object's animation events.",
    "Cannot link the object's animation events.",
    "Cannot link the moved object."
};
CHECK_MESSAGES(actor_edits, MM_ACTOR_EDIT_ARCHIVE_LINK_ACTOR);

static const char *const actor_registration[] = {
    NULL,
    "No available child slots for the pasted object.",
    "Cannot read the scene's object list.",
    "The scene start events are invalid.",
    "Cannot register the scene object.",
    "Cannot link scene start events.",
    "Cannot read the movie roll call.",
    "The movie roll call is invalid.",
    "Cannot write the movie roll call.",
    "Cannot allocate the scene object listing."
};
CHECK_MESSAGES(actor_registration, MM_ACTOR_REGISTER_MEMORY);

static const char *const actor_author[] = {
    NULL,
    "Cannot read the selected prop template.",
    "The selected object template is invalid.",
    "The prop insertion frame is outside this scene.",
    "The object position is outside the native coordinate range.",
    NULL,
    NULL,
    "Cannot embed the 3D text template.",
    "Cannot write the 3D text font reference.",
    "Cannot read the edited text actor.",
    "Cannot write the actor instance.",
    "The new object ID is already in use.",
    "Cannot link the embedded 3D text template.",
    "Cannot write the object's stationary track.",
    "Cannot copy the text appearance.",
    "Cannot embed the text appearance.",
    NULL,
    NULL
};
CHECK_MESSAGES(actor_author, MM_ACTOR_AUTHOR_REGISTER);

static const char *const text_names[] = {
    NULL,
    "Enter some text first.",
    "3D text needs 1 to 50 characters, including at least one visible character.",
    "Enter valid UTF-8 for 3D text.",
    "Use a single line of characters supported by the original 3D fonts."
};
CHECK_MESSAGES(text_names, MM_TEXT_NAME_CHARACTERS);

static const char *const clipboard_actors[] = {
    NULL,
    "Cannot copy the object's native track.",
    "The pasted object track would exceed the frame range.",
    "The embedded template is missing.",
    "Cannot read the copied 3D text font.",
    "Invalid copied 3D text font.",
    "Cannot write the copied 3D text font.",
    "The copied object is missing an embedded asset.",
    "No available child slots for the pasted object.",
    "Cannot retain the object's embedded asset.",
    "Cannot link the copied actor sound.",
    "The copied object uses an unknown content source.",
    "Cannot write the pasted object ID.",
    "Cannot read the object's animation events.",
    "Cannot write the pasted animation events.",
    "Cannot allocate the copied sound links."
};
CHECK_MESSAGES(clipboard_actors, MM_ACTOR_ARCHIVE_MEMORY);

static const char *const captions[] = {
    NULL,
    "Cannot read the scene's text box list.",
    "The scene's text box list is invalid.",
    "Cannot allocate the scene's text box list.",
    "Cannot resolve or link a native 2D text box.",
    "The selected 2D text box has changed.",
    "Cannot save the native 2D text.",
    "Cannot save the scene's text box list."
};
CHECK_MESSAGES(captions, MM_SCENE_ARCHIVE_TEXT_WRITE_START);

static const char *const caption_edits[] = {
    NULL,
    "The 2D text width and height must be between 1 and 4096 pixels.",
    "The 2D text position or frame range is out of range.",
    "Choose a visible frame range within the scene.",
    "2D font size must be between 4 and 255 pixels.",
    "Choose left, center or right alignment.",
    "Cannot allocate the 2D text formatting.",
    "Cannot retain the 2D text formatting.",
    "Cannot retain the first characters' formatting.",
    NULL,
    "Enter text for the new box within the length limit.",
    "Cannot allocate the 2D text properties.",
    "This font name cannot be represented in a native 3DMM text box.",
    "Enter a font family of 1 to 255 characters in UTF-8.",
    "The 2D text is too long to edit.",
    "Cannot read the 2D text.",
    "Cannot decode the 2D text encoding.",
    "Enter valid UTF-8 within the 2D text length limit.",
    "Cannot apply the 2D text formatting.",
    "Cannot copy the selected 2D text box.",
    "Cannot allocate a new 2D text box.",
    "Cannot save the native 2D text.",
    "Cannot save the native 2D text box.",
    "Cannot read the authored text box.",
    "Cannot prepare the 2D text preview.",
    "Cannot allocate the 2D text preview."
};
CHECK_MESSAGES(caption_edits, MM_CAPTION_EDIT_PREVIEW_MEMORY);

static const char *const reframes[] = {
    NULL,
    "The work and movie cameras need valid perspective lenses.",
    "The camera transform would move an object out of range.",
    "This scene has no objects to transform.",
    "Cannot allocate the reframed object tracks.",
    "Cannot read an object for the camera transform.",
    "Cannot copy an object and retain its content.",
    "Cannot read an object track for the camera transform.",
    "Invalid object entrance for the camera transform.",
    "Invalid object position on its track.",
    "Invalid object subroute.",
    "Cannot insert the reframed animation events.",
    "Cannot write the reframed object track.",
    "Cannot link the reframed object."
};
CHECK_MESSAGES(reframes, MM_SCENE_REFRAME_LINK);

static const char *edit_error(const char *const *messages, size_t count, int status)
{
    if (status < 0 || (size_t)status >= count)
        return "Unexpected archive edit status.";
    return messages[status];
}

const char *marcus_scene_archive_error(int status)
{
    return edit_error(scenes, MESSAGE_COUNT(scenes), status);
}

const char *marcus_movie_source_error(int status)
{
    return edit_error(movie_sources, MESSAGE_COUNT(movie_sources), status);
}

const char *marcus_scene_frame_error(int status)
{
    return edit_error(scene_frames, MESSAGE_COUNT(scene_frames), status);
}

static const char *actor_edit_error(int status)
{
    return edit_error(actor_edits, MESSAGE_COUNT(actor_edits), status);
}

static const char *actor_registration_error(int status)
{
    return edit_error(actor_registration, MESSAGE_COUNT(actor_registration), status);
}

const char *marcus_actor_author_error(int status, int detail)
{
    switch (status)
    {
    case MM_ACTOR_AUTHOR_ROOT: return marcus_scene_archive_error(detail);
    case MM_ACTOR_AUTHOR_SOURCE: return marcus_movie_source_error(detail);
    case MM_ACTOR_AUTHOR_MATERIAL_EVENTS: return actor_edit_error(detail);
    case MM_ACTOR_AUTHOR_REGISTER: return actor_registration_error(detail);
    default: return edit_error(actor_author, MESSAGE_COUNT(actor_author), status);
    }
}

const char *marcus_actor_appearance_error(const MarcusArchiveActorResult *edit)
{
    const char *message;
    if (edit->text == MARCUS_ARCHIVE_TEXT_OPEN)
        return "Cannot open the edited text template.";
    message = marcus_actor_author_error(edit->text, edit->text_detail);
    if (!message)
        message = actor_edit_error(edit->track);
    return message ? message : actor_edit_error(edit->status);
}

const char *marcus_archive_text_name_error(int status)
{
    return edit_error(text_names, MESSAGE_COUNT(text_names), status);
}

const char *marcus_archive_clipboard_error(const MarcusClipboardError *error)
{
    const char *message = error->message;
    if (!message)
        message = marcus_scene_archive_error(error->scene);
    if (!message)
        message = marcus_movie_source_error(error->source);
    if (!message)
        message = edit_error(clipboard_actors, MESSAGE_COUNT(clipboard_actors), error->actor);
    return message ? message : actor_registration_error(error->registration);
}

const char *marcus_archive_actor_copy_error(const MarcusArchiveCopyResult *error)
{
    const char *message = marcus_archive_clipboard_error(&error->transfer);
    if (!message && error->insertion == MM_MOVIE_ACTORS_NAME)
        message = marcus_archive_text_name_error(error->status);
    if (!message && error->insertion == MM_MOVIE_ACTORS_INSERT)
        message = marcus_actor_author_error(error->status, error->detail);
    if (!message)
        message = marcus_actor_appearance_error(&error->pose);
    return message ? message : "Cannot copy the selected actor.";
}

const char *marcus_archive_caption_error(int status)
{
    return edit_error(captions, MESSAGE_COUNT(captions), status);
}

const char *marcus_caption_catalog_error(int status, int detail)
{
    switch (status)
    {
    case MARCUS_CAPTION_CATALOG_OK:
    case MARCUS_CAPTION_CATALOG_NO_CHANGE:
    case MARCUS_CAPTION_CATALOG_CANCELLED:
    case MARCUS_CAPTION_CATALOG_FAILED:
    case MARCUS_CAPTION_CATALOG_MEMORY: return NULL;
    case MARCUS_CAPTION_CATALOG_ARCHIVE: return marcus_archive_caption_error(detail);
    case MARCUS_CAPTION_CATALOG_EDIT: return edit_error(caption_edits, MESSAGE_COUNT(caption_edits), detail);
    case MARCUS_CAPTION_CATALOG_NO_SCENE: return "Open a scene before editing 2D text.";
    case MARCUS_CAPTION_CATALOG_RANGE: return "The scene has too many frames for the 2D text editor.";
    case MARCUS_CAPTION_CATALOG_INPUT: return "Choose a valid 2D text box.";
    case MARCUS_CAPTION_CATALOG_STALE: return "Reopen the 2D text editor for the current scene.";
    case MARCUS_CAPTION_CATALOG_SOURCE: return "No caption source IDs are available.";
    case MARCUS_CAPTION_CATALOG_OPEN: return "Cannot open the movie's 2D text.";
    case MARCUS_CAPTION_CATALOG_SAVE: return "Cannot save the 2D text working copy.";
    case MARCUS_CAPTION_CATALOG_UTF8: return "Cannot encode the 2D text as UTF-8.";
    case MARCUS_CAPTION_CATALOG_TEXT_LIMIT: return "This 2D text cannot fit in the editor.";
    case MARCUS_CAPTION_CATALOG_FONT_LIMIT: return "The 2D text font name is too long.";
    default: return "Cannot read a native 2D text box.";
    }
}

const char *marcus_reframe_error(int status)
{
    switch (status)
    {
    case MARCUS_REFRAME_FAILED:
    case MARCUS_REFRAME_MEMORY: return NULL;
    case MARCUS_REFRAME_VIEW: return "Use the current perspective work view.";
    case MARCUS_REFRAME_CAMERA: return "This scene does not have a perspective movie camera.";
    case MARCUS_REFRAME_SOURCE: return "No actor track source IDs are available.";
    default: return edit_error(reframes, MESSAGE_COUNT(reframes), status);
    }
}
