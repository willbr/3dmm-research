/* Preview caption and audio loader control over typed storage/file services. */
#ifndef MM_ENGINE_PREVIEW_MEDIA_H
#define MM_ENGINE_PREVIEW_MEDIA_H
#include "preview_metadata.h"
#include "caption_layout.h"
#include "movie_session.h"
#include "movie_audio.h"
#include "midi.h"
#include "sound_resource.h"
#include "text_store.h"
#include "wave.h"
#ifdef __cplusplus
extern "C"
{
#endif
    typedef struct MMPreviewCaptionData
    {
        MMI32 first, end, left, top, right, bottom, font_size, bytes, encoding;
        MMU32 background, properties, arguments;
        int story, has_arguments, property_swap;
    } MMPreviewCaptionData;
    typedef struct MMPreviewTextProperty
    {
        MMU32 position, kind, value;
    } MMPreviewTextProperty;
    typedef struct MMPreviewCaptionServices
    {
        void *context, *input;
        const MMStorageAllocator *allocator;
        int (*create)(void *, void **);
        int (*box)(void *, void *, MMU32, MMPreviewCaptionData *);
        int (*rich_text)(void *, void *, MMPreviewCaptionData *);
        void (*release)(void *, void *);
        void (*publish)(void *, const MMPreviewCaptionData *);
        int (*font)(void *, void *);
        int (*read_text)(void *, void *, void *, MMU32);
        int (*utf16)(void *, const void *, MMU32, int, unsigned short *, MMU32, MMU32 *count);
        int (*text_buffer)(void *, MMU32 count, unsigned short **);
        void (*property)(void *, void *, MMU32 index, MMU32 words[2]);
        void (*argument_info)(void *, void *, MMU32 index, MMI32 *bytes, int *free_entry);
        void (*argument)(void *, void *, MMU32 index, void *);
        int (*append)(void *, const MMPreviewTextProperty *, const void *font_data, MMU32 font_bytes);
        MMU32 (*position)(void *, MMU32 index);
        void (*swap)(void *, MMU32, MMU32);
    } MMPreviewCaptionServices;
    typedef struct MMPreviewOwnedCaption
    {
        MMPreviewCaptionData data;
        MMU32 chunk, length;
        MMCaptionFont font;
        unsigned short *text;
        MMCaptionProperty *properties;
        size_t property_count, property_capacity;
    } MMPreviewOwnedCaption;
    typedef struct MMPreviewCaptionCodec
    {
        void *context;
        /* Load the default font. Convert a property argument to a borrowed
         * font view, or read the loaded default when wire bytes are null. */
        int (*load_font)(void *, const MMReadStream *, MMU32 offset);
        int (*font)(void *, const void *wire, MMU32 bytes, MMCaptionFont *);
        int (*utf16)(void *, const void *, MMU32, int, unsigned short *, MMU32, MMU32 *);
        /* Optional conversion of the prepared body's counted default font.
         * Without it, font(NULL) still reads the caller's loaded default. */
        int (*body_font)(void *, const MMMovieTitle *, MMCaptionFont *);
    } MMPreviewCaptionCodec;
    typedef struct MMPreviewCaptionText
    {
        const MMTextHost *encoding;
        void *context;
        /* Reports invalid serialized strings and malformed UTF-16 names. */
        void (*bad_string)(void *);
        MMMovieTitle font;
        int system, swapped_unicode;
        char utf8[MM_STRING_UTF8_MAX];
    } MMPreviewCaptionText;
    /* Binds the caller's scratch state for the duration of a decode. Set the
     * optional diagnostics before binding. Returned font views expire at the
     * next font conversion. The encoding host supplies native code pages. */
    MMPreviewCaptionCodec mm_preview_caption_text_codec(MMPreviewCaptionText *, unsigned unit, int system,
                                                        int swapped_unicode, const MMTextHost *);
    /* Stored playback projects font names through the retail Windows code
     * page. Counted Unicode records use the byte order of their marker. */
    MMPreviewCaptionCodec mm_preview_stored_caption_codec(MMPreviewCaptionText *, const MMTextHost *);
    typedef struct MMPreviewOwnedPresentationOutput
    {
        void *context;
        void (*reset)(void *), (*transition)(void *, MMI32);
        /* The row is borrowed. To take ownership, move the row and zero it
         * before returning. Other callbacks borrow their inputs. */
        int (*caption)(void *, MMPreviewOwnedCaption *);
        int (*pause)(void *, MMI32 frame, MMI32 kind, MMI32 delay_ticks);
        int (*cue)(void *, const MMPreviewCue *);
        const MMPreviewActorEventEdits *actor_events;
    } MMPreviewOwnedPresentationOutput;
    typedef struct MMPreviewAudioServices
    {
        void *context;
        const MMStorageAllocator *allocator;
        void (*reset)(void *), (*silent)(void *);
        void (*publish)(void *, MMU32 type, MMU32 number, int midi);
        int (*wave_buffer)(void *, MMU32, unsigned char **);
        int (*event)(void *, MMU32 timestamp, MMU32 message);
    } MMPreviewAudioServices;
    typedef struct MMPreviewOwnedAudio
    {
        MMWaveBuffer payload; /* WAVE bytes or aligned MMMovieAudioEvent values. */
        MMU32 type, number, wave_bytes;
        size_t event_count;
        MMI32 source;
        int midi, silent;
    } MMPreviewOwnedAudio;
    /* Bind a zeroed or previously used owner. Each read replaces its C-heap
     * payload. The descriptor retains a partial result on failure. */
    MMPreviewAudioServices mm_preview_owned_audio_services(MMPreviewOwnedAudio *);
    typedef int MMPreviewWaveMeasure(void *, const unsigned char *, size_t, double *);
    /* Describe audio read or left partial by the media loader. An unsuccessful
     * read keeps the resolved key and skips duration measurement. A null
     * callback identifies sampled audio without measuring it. A WAVE callback
     * borrows the bytes and returns positive on success, zero for unavailable
     * audio, or a negative failure to propagate. Otherwise return 1. */
    int mm_preview_owned_audio_timing(const MMPreviewOwnedAudio *, int available, void *, MMPreviewWaveMeasure *,
                                      MMMovieAudioTiming *);
    void mm_preview_owned_audio_dispose(MMPreviewOwnedAudio *);
    typedef struct MMPreviewSoundServices
    {
        void *context;
        void (*source)(void *, MMI32);
        int (*resolve)(void *, MMI32 source, MMU32 type, MMU32 number, MMMovieSessionGraph *);
    } MMPreviewSoundServices;
    enum
    {
        MM_PREVIEW_SOUND_NOT_READY = -3,
        MM_PREVIEW_SOUND_MISSING = -4
    };
    /* Calls are synchronous and non-reentrant. Fallible effects return 1/0, -1 for
     * allocation exceptions, -2 for other exceptions; typed getters never throw.
     * C releases caption input and temporary buffers on every exit. Output is a fresh
     * native descriptor, published progressively; failures retain completed prefixes.
     * Text is capped at 1 MiB; UTF-16 positions and original argument/ternary policies
     * are retained. Property sorting is stable and does not fail when scratch fails.
     * Audio admits one MSND envelope, up to 64 MiB decoded payload, and the shared C
     * MIDI parser. Parser exhaustion (including malformed tails) remains success.
     * Event/time budgets precede channel filtering. MIDI scratch allocation failure
     * returns decode failure like the original SDK payload factory; caption scratch
     * failure returns -1 like its former output vectors. Public sound remapping gives
     * scene children precedence over the first movie child and publishes source only
     * after decoding succeeds. Silent cues bypass readiness and source publication. */
    int mm_preview_caption(MMU32 number, const MMPreviewCaptionServices *);
    /* Convert a private, edited body with C text collections. Text can be the
     * original encoded stream or a draft UTF-16 view. */
    int mm_preview_caption_body(const MMTextBoxState *, const MMRichTextState *, const MMReadStream *text,
                                int encoding, const MMPreviewCaptionServices *);
    void mm_preview_owned_caption_dispose(MMPreviewOwnedCaption *);
    /* Decode a saved TBOX into a zeroed owner. The graph supplies stored TEXT
     * bytes even when the entry is flagged packed. */
    int mm_preview_caption_graph_owned(const MMMovieSessionGraph *, MMU32 chunk,
                                       const MMPreviewCaptionCodec *, MMPreviewOwnedCaption *);
    /* Decode and offer one stored caption to a presentation sink. */
    int mm_preview_presentation_caption(const MMMovieSessionGraph *, MMU32 chunk, const MMPreviewCaptionCodec *,
                                         const MMPreviewOwnedPresentationOutput *);
    int mm_preview_scene_captions(const MMMovieSessionGraph *, MMU32 scene, const MMPreviewCaptionCodec *,
                                  const MMPreviewOwnedPresentationOutput *);
    /* Decode a prepared body into a zeroed owner. Dispose the owner after any result. */
    int mm_preview_caption_body_owned(const MMTextBoxState *, const MMRichTextState *, const MMReadStream *text,
                                      int encoding, const MMPreviewCaptionCodec *, MMPreviewOwnedCaption *);
    /* Decode the authored scene through C-owned caption storage. The codec
     * and output callbacks must not throw or re-enter. */
    int mm_preview_presentation_owned(const MMMovieSessionGraph *, MMU32 scene,
                                      int sound_sheet, int include_captions, const MMPreviewCaptionCodec *,
                                      const MMMovieSessionGraph *frames, MMU32 group,
                                      const MMPreviewOwnedPresentationOutput *);
    int mm_preview_audio(const MMMovieSessionGraph *, MMU32 type, MMU32 number, const MMPreviewAudioServices *);
    MMU32 mm_preview_sound_origin(const MMPreviewCue *, MMU32 current_scene);
    int mm_preview_sound(const MMPreviewCue *, int ready, MMU32 current_scene, const MMChunkAccess *movie,
                         MMU32 *resolved_number, const MMPreviewSoundServices *, const MMPreviewAudioServices *);
#ifdef __cplusplus
}
#endif
#endif
