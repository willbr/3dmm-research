#include <exception>
#include <memory>
#include <utility>
#include "preview_presentation.h"
#include "preview_audio_output.h"
#include "engine_movie_graph.h"
#include "mm/caption_edit.h"
#include "mm/native_caption.h"
#include "mm/native_text.h"
#include "mm/preview_media.h"
#undef size
#include "preview_cue_view.h"
ASSERTNAME
namespace MM
{
namespace Internal
{
namespace
{
template <class F> int StoreCaption(std::exception_ptr &exception, F effect)
{
    try { return effect(); }
    catch (...) { exception = std::current_exception(); return -2; }
}
MMPreviewCaptionCodec CaptionServices(MMPreviewCaptionText &text)
{
    text.bad_string = [](void *) { PushErc(ercStnRead); Warn("bad String data"); };
    return mm_preview_caption_text_codec(&text, sizeof(achar), koskCur, MacWin(koskUniWin, koskUniMac),
                                         mm_native_text_host());
}

PreviewCaption PublicCaption(const MMPreviewOwnedCaption &source)
{
    const auto &d = source.data;
    PreviewCaption result;
    result.firstFrame = d.first;
    result.endFrame = d.end;
    result.left = d.left;
    result.top = d.top;
    result.right = d.right;
    result.bottom = d.bottom;
    result.story = d.story != 0;
    result.fontSize = d.font_size;
    result.background = d.background;
    result.chunk = source.chunk;
    if (source.font.length)
        result.font.assign(source.font.name, source.font.length);
    if (source.length)
        result.text.assign(source.text, source.text + source.length);
    result.properties.reserve(source.property_count);
    for (std::size_t i = 0; i < source.property_count; ++i)
    {
        const auto &p = source.properties[i];
        PreviewTextProperty property{p.position, p.kind, p.value, {}};
        if (p.font.length)
            property.font.assign(p.font.name, p.font.length);
        result.properties.push_back(std::move(property));
    }
    return result;
}

struct PresentationAdapter
{
    const PreviewPresentationOutput &output;
    std::exception_ptr exception;
};
} // namespace

PreviewPresentationOutput PresentationCollector(PreviewPresentation &out)
{
    return {&out,
        [](void *p) { *static_cast<PreviewPresentation *>(p) = {}; },
        [](void *p, MMI32 transition) { static_cast<PreviewPresentation *>(p)->transition = transition; },
        [](void *p, PreviewCaption &caption) {
            static_cast<PreviewPresentation *>(p)->captions.push_back(std::move(caption));
            return 1;
        },
        [](void *p, MMI32 frame, MMI32 kind, MMI32 duration) {
            static_cast<PreviewPresentation *>(p)->pauses.push_back({frame, kind, duration});
            return 1;
        },
        [](void *p, const MMPreviewCue *cue) {
            static_cast<PreviewPresentation *>(p)->sounds.push_back(PreviewCue(*cue));
            return 1;
        }};
}

bool ReadPresentation(const MMMovieSessionGraph &graph, ChunkNumber scene,
                      const MMPreviewOwnedPresentationOutput &out, bool soundSheet, bool includeCaptions)
{
    static_assert(witNil == 0 && witLim == 4, "Preview pause admission");
    MMPreviewCaptionText text{};
    const auto codec = CaptionServices(text);
    const int result = mm_preview_presentation_owned(&graph, scene, soundSheet, includeCaptions, &codec, &out);
    if (result == -1) throw std::bad_alloc();
    return result > 0;
}

bool ReadPresentation(const MMMovieSessionGraph &graph, ChunkNumber scene,
                      const PreviewPresentationOutput &out, bool soundSheet, bool includeCaptions)
{
    PresentationAdapter output{out, {}};
    const MMPreviewOwnedPresentationOutput services{
        &output,
        [](void *p) {
            const auto &out = static_cast<PresentationAdapter *>(p)->output;
            out.reset(out.context);
        },
        [](void *p, MMI32 transition) {
            const auto &out = static_cast<PresentationAdapter *>(p)->output;
            out.transition(out.context, transition);
        },
        [](void *p, MMPreviewOwnedCaption *source) {
            auto &host = *static_cast<PresentationAdapter *>(p);
            return StoreCaption(host.exception, [&] {
                auto caption = PublicCaption(*source);
                return host.output.caption(host.output.context, caption);
            });
        },
        [](void *p, MMI32 frame, MMI32 kind, MMI32 duration) {
            auto &host = *static_cast<PresentationAdapter *>(p);
            return StoreCaption(host.exception, [&] { return host.output.pause(host.output.context, frame, kind, duration); });
        },
        [](void *p, const MMPreviewCue *cue) {
            auto &host = *static_cast<PresentationAdapter *>(p);
            return StoreCaption(host.exception, [&] { return host.output.cue(host.output.context, cue); });
        }};
    const bool result = ReadPresentation(graph, scene, services, soundSheet, includeCaptions);
    if (output.exception) std::rethrow_exception(output.exception);
    return result;
}
bool ReadPresentation(const MMMovieSessionGraph &graph, ChunkNumber scene,
                      PreviewPresentation &out, bool soundSheet, bool includeCaptions)
{
    return ReadPresentation(graph, scene, PresentationCollector(out), soundSheet, includeCaptions);
}
bool ReadPresentation(PChunkyFile file, ChunkNumber scene, PreviewPresentation &out, bool soundSheet, bool includeCaptions)
{
    return ReadPresentation(EngineMovieGraph::FromFile(file), scene, out, soundSheet, includeCaptions);
}
bool ReadAudio(PChunkyFile file, ChunkTagOrType type, ChunkNumber number, PreviewAudio &out)
{
    AudioOutput output{out, {}};
    const auto services = output.Services();
    const auto graph = EngineMovieGraph::FromFile(file);
    const int result = mm_preview_audio(&graph, type, number, &services);
    if (output.exception) std::rethrow_exception(output.exception);
    return result > 0;
}
} // namespace Internal

bool ReadCaptionData(const MMTextBoxState &box, const MMRichTextState &text, const MMReadStream &stream, int encoding,
                     MMPreviewOwnedCaption &out)
{
    MMPreviewCaptionText codecText{};
    MMPreviewOwnedCaption caption{};
    const std::unique_ptr<MMPreviewOwnedCaption, decltype(&mm_preview_owned_caption_dispose)>
        owner(&caption, mm_preview_owned_caption_dispose);
    const auto codec = Internal::CaptionServices(codecText);
    const int result = mm_preview_caption_body_owned(&box, &text, &stream, encoding, &codec, &caption);
    if (result == -1) throw std::bad_alloc();
    if (result <= 0)
        return false;
    out = caption;
    caption = {};
    return true;
}

bool ReadCaptionData(const MMTextBoxState &box, const MMRichTextState &text, const MMReadStream &stream, int encoding,
                     PreviewCaption &out)
{
    MMPreviewOwnedCaption caption{};
    const std::unique_ptr<MMPreviewOwnedCaption, decltype(&mm_preview_owned_caption_dispose)>
        owner(&caption, mm_preview_owned_caption_dispose);
    if (!ReadCaptionData(box, text, stream, encoding, caption))
        return false;
    caption.chunk = out.chunk;
    out = Internal::PublicCaption(caption);
    return true;
}

int DraftCaptionData(const MMCaptionDraftSource &source, const MMCaptionEditInput &value,
                     const MMCaptionEditInput *before, MMPreviewOwnedCaption &out)
{
    MMPreviewCaptionText text{};
    const auto codec = Internal::CaptionServices(text);
    const int status = mm_caption_edit_draft(&source, &value, before, &codec, &out);
    if (status == MM_CAPTION_EDIT_PREVIEW_MEMORY) throw std::bad_alloc();
    return status;
}
} // namespace MM
