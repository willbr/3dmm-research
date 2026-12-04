#include "preview_presentation.h"
#include "mm/archive_reader.h"
#include "mm/movie_scene_journal.h"
#include "mm/native_caption.h"
#include "mm/preview_frame.h"
#include "mm/preview_session.h"
#include "mm/template_create.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#undef size
#include "preview_admission_fixture.h"
#include "text_box_archive_fixture.h"
#include "scene_archive_fixture.h"
ASSERTNAME
struct MediaTrace : AdmissionTrace
{
    MediaTrace() : AdmissionTrace("MM_PREVIEW_MEDIA_SNAPSHOT")
    {
    }
    bool Text(const std::string &s)
    {
        unsigned n = unsigned(s.size());
        return Record(&n, 4) && Record(s.data(), n);
    }
    bool Audio(bool ok, const MM::PreviewAudio &a)
    {
        const unsigned values[] = {ok,     a.asset.type, a.asset.number,          unsigned(a.source),
                                   a.midi, a.silent,     unsigned(a.wave.size()), unsigned(a.events.size())};
        if (!Record(values, sizeof(values)) || !Record(a.wave.data(), a.wave.size()))
            return false;
        for (const auto &e : a.events)
        {
            const unsigned v[] = {e.milliseconds, e.message};
            if (!Record(v, sizeof(v)))
                return false;
        }
        return true;
    }
    bool Caption(bool ok, const MM::PreviewPresentation &p)
    {
        const unsigned values[] = {ok, unsigned(p.transition), unsigned(p.captions.size()), unsigned(p.sounds.size()),
                                   unsigned(p.pauses.size())};
        if (!Record(values, sizeof(values)))
            return false;
        for (const auto &c : p.captions)
        {
            const unsigned v[] = {unsigned(c.firstFrame),
                                  unsigned(c.endFrame),
                                  unsigned(c.left),
                                  unsigned(c.top),
                                  unsigned(c.right),
                                  unsigned(c.bottom),
                                  unsigned(c.fontSize),
                                  c.story,
                                  c.background,
                                  unsigned(c.text.size()),
                                  unsigned(c.properties.size())};
            if (!Record(v, sizeof(v)) || !Text(c.font) || !Record(c.text.data(), c.text.size() * 2))
                return false;
            for (const auto &property : c.properties)
            {
                const unsigned q[] = {property.kind, property.position, property.value};
                if (!Record(q, sizeof(q)) || !Text(property.font))
                    return false;
            }
        }
        return true;
    }
};
static bool Add(PChunkyFile file, ChunkTagOrType type, const std::vector<byte> &bytes, ChunkNumber *number)
{
    return file->FAddPv(const_cast<byte *>(bytes.data()), LegacyLong(bytes.size()), type, number);
}
static bool CheckPreviewProviders(const char *resources, const char *movie, const char *backgrounds,
                                  const char *templates, const char *definitions, const char *working,
                                  ChunkyResourceFile &owner)
{
    MM::Preview preview;
    MM::Error error;
    const MM::Id scene{MM_SCENE_CHUNK, 0};
    const MM::Id actorTemplate{kctgTmpl, 0x2010};
    const MMMovieSceneJournal journal{};
    MMMovieSceneJournal emptyOrder{};
    emptyOrder.order.ready = 1;
    MM::PreviewView view;
    view.width = view.height = 64;
    MM::PreviewImage before, after;
    const auto fileActors = [&] {
        return preview.NativeSession().live.actor_view == mm_preview_frame_file_actor_view;
    };
    const auto open = [&] {
        return preview.Open(movie, resources, error) && preview.AddContent(1, backgrounds, error) &&
               preview.AddContent(1, definitions, error);
    };
    const auto writer = owner.ArchiveWriter();
    unsigned char header[MM_TEMPLATE_HEADER_BYTES];
    MMTemplateState original{};
    int read = 0;
    if (mm_resource_cache_visit_payload(owner.CoreCache(), actorTemplate.type, actorTemplate.number, nullptr, nullptr,
        [](void *p, const MMReadStream *stream) {
            return mm_read_exact(stream, 0, p, MM_TEMPLATE_HEADER_BYTES);
        }, header, &read) != MM_CHUNK_OK || !read || !mm_template_decode_header(header, writer.big_endian, &original))
        return false;
    const auto stage = [&](const MMTemplateState &state) {
        mm_template_encode_header(header, writer.big_endian, writer.system, &state);
        return mm_chunk_put_payload(&writer, actorTemplate.type, actorTemplate.number, sizeof(header),
            [](void *p, const MMStorageWriter *output) {
                return output->write_at(output->context, 0, p, MM_TEMPLATE_HEADER_BYTES);
            }, header) == MM_CHUNK_OK;
    };
    auto edited = original;
    edited.flags ^= MM_TEMPLATE_PROP;
    const auto actorProp = [&](bool prop) {
        MM::PreviewObject actor;
        return preview.ObjectAt(0, actor) && actor.templateAsset == actorTemplate && actor.prop == prop;
    };
    const bool prop = (original.flags & MM_TEMPLATE_PROP) != 0;
    if (!open() || !preview.AddContent(1, templates, error) ||
        !preview.Select(scene, error) || !fileActors() ||
        !preview.SelectMovieScene(scene.number, journal, nullptr, error, true) || !fileActors() ||
        !actorProp(prop) || !preview.Render(view, before, error))
    {
        std::fprintf(stderr, "Stored files did not use native Preview admission: %s\n", error.message.c_str());
        return false;
    }
    if (!stage(edited) || !preview.AddContent(1, working, error) || !fileActors() ||
        preview.SelectMovieScene(scene.number, emptyOrder, nullptr, error, true) || !fileActors() ||
        !preview.Render(view, after, error) || before.rgba != after.rgba ||
        !preview.SelectMovieScene(scene.number, journal, nullptr, error, true) || !fileActors() ||
        !actorProp(prop) || !preview.Render(view, after, error) || before.rgba != after.rgba)
    {
        std::fprintf(stderr, "Preview changed its current frame or content priority: %s\n", error.message.c_str());
        return false;
    }
    if (!open() || !preview.AddContent(1, working, error) || !preview.AddContent(1, templates, error) ||
        !preview.SelectMovieScene(scene.number, journal, nullptr, error, true) || !fileActors() || !actorProp(!prop) ||
        !stage(original) || !preview.Select(scene, error) || !fileActors() || !actorProp(prop) ||
        !stage(edited) || !preview.Open(working, resources, error) || !preview.Select(actorTemplate, error) ||
        !fileActors() || preview.Info().prop == prop || !preview.SetPose(0, 0, error) || !preview.Render(view, after, error))
    {
        std::fprintf(stderr, "Native Preview did not read the current working template: %s\n", error.message.c_str());
        return false;
    }
    return true;
}
static bool CheckSharedArchive(Filename &filename, const std::string &path, ChunkNumber number,
                               const std::vector<byte> &stored)
{
    auto working = ChunkyResourceFile::PcrfOpenWorking(&filename, false);
    if (!working)
        return false;
    auto writer = working->ArchiveWriter();
    std::vector<byte> staged = {4, 9, 16};
    const auto write = [](void *context, const MMStorageWriter *output) -> int {
        const auto bytes = static_cast<const std::vector<byte> *>(context);
        return output->write_at(output->context, 0, bytes->data(), bytes->size());
    };
    MM::Archive preview, inspector, live;
    MM::Error error;
    bool ok = mm_chunk_put_payload(&writer, kctgWave, number, staged.size(), write, &staged) == MM_CHUNK_OK &&
              preview.OpenForPreview(path, error) && live.Open(path, error) && inspector.OpenForInspection(path, error);
    ReleasePpo(&working);
    const auto read = [&](MM::Archive &archive, const std::vector<byte> &expected) {
        const auto &chunks = archive.Chunks();
        for (std::size_t index = 0; index < chunks.size(); ++index)
            if (chunks[index].id == MM::Id{kctgWave, number})
            {
                MM::PayloadPage page;
                return archive.ReadPayload(index, 0, 64, page, error) && page.bytes == expected;
            }
        return false;
    };
    return ok && read(preview, staged) && read(live, staged) && read(inspector, stored);
}
static bool Caption(PChunkyFile file, int kind, ChunkNumber *scene)
{
    RichTextData text;
    MMTextBoxState box = {};
    ChunkIdentification rich;
    std::vector<byte> bytes = {'A', 0, 'B', '\r'};
    if (kind == 1)
    {
        bytes = {'A', 0, 0x3d, 0xd8, 0, 0xde, 'B', 0};
        text.textOsk = 0x0505;
    }
    if (kind == 4 || kind == 5)
        text.textOsk = 0x1111;
    if (kind == 5)
        bytes.clear();
    if (kind == 9)
    {
        bytes = {0, 'A', 0, 'B', 0, 'C', 0, 'D'};
        text.textOsk = 0x0404;
        text.propertyBo = kboOther;
    }
    text.fontName.SetSzs(PszLit("Arial"));
    text.defaults.dypFont = 16;
    text.defaults.dxpDef = 32;
    text.defaults.lwAcrBack = 0xfe00006c;
    text.text.pfil = FileObject::PfilCreateTemp();
    text.text.cb = LegacyLong(bytes.size());
    MMTextCollectionConfig config = {};
    config.swapped_payload = kind == 9;
    text.properties = mm_text_collection_new(MM_TEXT_PROPERTIES, &config);
    if (!text.text.pfil || !text.properties || !text.text.pfil->FSetFpMac(text.text.cb) ||
        (!bytes.empty() && !text.text.FWriteRgb(bytes.data(), text.text.cb, 0)))
        return false;
    std::vector<RichTextPropertyEntry> entries = {{0x03000002, 0x010000ff}, {0x01000000, 1}, {0x03000002, 0x0100ff00}};
    if (kind == 2)
        entries.push_back({0x01000005, 1});
    if (kind == 1 || kind == 3 || kind == 6 || kind == 7)
        entries.push_back({0x02000000, 1});
    if (kind == 5)
        entries = {{0x01000000, 1}};
    if (kind == 8)
    {
        entries.push_back({0x02000002, 0});
        entries.push_back({0x02000002, -1});
    }
    if (kind == 1 || kind == 6 || kind == 7)
    {
        String font;
        font.SetSzs(PszLit("Courier New"));
        std::vector<byte> argument(6 + font.CbData(), 0);
        font.GetData(argument.data() + 6);
        if (kind == 6)
            argument.resize(5);
        if (kind == 7)
        {
            argument.resize(7);
            argument[6] = 0xff;
        }
        text.arguments = mm_text_collection_new(MM_TEXT_ARGUMENTS, nullptr);
        if (!mm_text_collection_add_argument(text.arguments, argument.data(), argument.size(), 0x02000001, nullptr))
            return false;
    }
    for (auto entry : entries)
        if (!text.FAddProperty(entry))
            return false;
    if (kind == 11 && !TextBoxArchiveFixture::AddLittleEndianFont(text))
        return false;
    box.first = -3;
    box.end = 7;
    box.story = true;
    TextBoxArchiveFixture::SetBounds(box, -8, -4, 24, 32);
    ChunkNumber number;
    auto metadata = SceneArchiveFixture::State();
    metadata.firstFrame = -3;
    metadata.lastFrame = 6;
    metadata.transition = transFadeToWhite;
    if (!text.FWrite(file, &rich) || !file->FAdd(0, kctgTbox, &number) || !TextBoxArchiveFixture::Write(file, number, box) ||
        !file->FAdoptChild(kctgTbox, number, rich.ctg, rich.cno, 0) || !SceneArchiveFixture::Create(file, scene, metadata) ||
        !file->FAdoptChild(kctgScen, *scene, kctgTbox, number, 0))
        return false;
    if (kind == 11 && !TextBoxArchiveFixture::SetBigEndianDefaultFont(file, rich))
        return false;
    if (kind == 10)
    {
        ChildChunkIdentification raw;
        if (!file->FGetKidChidCtg(rich.ctg, rich.cno, 0, kctgText, &raw))
            return false;
        file->SetPacked(raw.cki.ctg, raw.cki.cno, true);
    }
    auto starts = GeneralGroup::PggNew(sizeof(SceneEvent));
    auto frames = GeneralGroup::PggNew(sizeof(SceneEvent));
    SceneEvent event = {-3, sevtAddTbox};
    MMU32 slot = 0;
    bool ok = starts && frames && starts->FInsert(0, sizeof(slot), &slot, &event) &&
              SceneArchiveFixture::WriteEvents(file, *scene, frames, starts);
    ReleasePpo(&starts);
    ReleasePpo(&frames);
    return ok;
}
static bool CheckStoredFontOrders(const MM::PreviewPresentation &presentation)
{
    if (presentation.captions.size() != 1 || presentation.captions.front().font != "Arial")
        return false;
    for (const auto &property : presentation.captions.front().properties)
        if (property.kind == 2 && property.position == 2 && property.font == "Courier New")
            return true;
    return false;
}
static bool CheckPreparedFont()
{
    const unsigned short name[] = {0xd83d, 0xde00, 0, 'A'};
    const char captionText[] = "Text";
    MMTextBoxState box{};
    MMRichTextState body{};
    MMMemoryStream stream{};
    MMTextCollectionConfig config{};
    MM::PreviewCaption caption;
    if (!mm_rich_text_init(&body, 2, MM_TEXT_UTF16_LE) ||
        !mm_memory_stream_init(&stream, captionText, sizeof(captionText) - 1))
        return false;
    body.properties = mm_text_collection_new(MM_TEXT_PROPERTIES, &config);
    const std::string expected("\xf0\x9f\x98\x80\0A", 6);
    const bool ok = body.properties && mm_movie_title_set(&body.font, name, 4) &&
                    MM::ReadCaptionData(box, body, stream.stream, MM_TEXT_WINDOWS, caption) &&
                    caption.font == expected && mm_movie_title_set(&body.font, name, 1) &&
                    !MM::ReadCaptionData(box, body, stream.stream, MM_TEXT_WINDOWS, caption) &&
                    caption.font == expected;
    mm_text_collection_dispose(body.properties);
    return ok;
}
int main(int argc, char **argv)
{
    if (argc != 2 && argc != 8)
        return 2;
    String path;
    path.SetSzs(argv[1]);
    Filename filename;
    if (!filename.FBuildFromPath(&path))
        return 1;
    auto file = ChunkyFile::PcflCreate(&filename, fcflWriteEnable);
    if (!file)
        return 1;
    MediaTrace trace;
    if (!trace.file)
        return 1;
    const auto audio = [&](ChunkTagOrType type, ChunkNumber number, bool expected) {
        MM::PreviewAudio out;
        out.source = 77;
        out.silent = true;
        out.wave = {1, 2, 3};
        bool ok = MM::Internal::ReadAudio(file, type, number, out);
        if (ok != expected)
            std::fprintf(stderr, "Audio case %08X/%u returned %d\n", unsigned(type), unsigned(number), ok);
        return ok == expected && trace.Audio(ok, out);
    };
    ChunkNumber wave, midi, empty, malformed, late, parent;
    std::vector<byte> raw = {1, 2, 3, 0, 0xff},
                      events = {0, 0x90, 60,   100, 10,   61, 90,   0,  0xc0, 5, 0,    0xff, 0x51, 3,
                                7, 0xa1, 0x20, 0,   0xf8, 5,  0x80, 60, 0,    0, 0xff, 0x2f, 0};
    if (!Add(file, kctgWave, raw, &wave) || !audio(kctgWave, wave, true) || !Add(file, kctgMidi, events, &midi) ||
        !audio(kctgMidi, midi, true) || !Add(file, kctgMidi, {}, &empty) || !audio(kctgMidi, empty, true) ||
        !Add(file, kctgMidi, {0, 0x90, 60, 100, 0x81}, &malformed) || !audio(kctgMidi, malformed, true) ||
        !audio(kctgWave, 0xfffffff0U, false))
        return 1;
    byte encoded[5];
    unsigned n = mm_midi_encode_time(86400000, encoded);
    std::vector<byte> timed(encoded, encoded + n);
    timed.insert(timed.end(), {0, 0x90, 60, 100, 1, 0xff, 0x51, 3, 7, 0xa1, 0x20});
    // The first delta is followed directly by a status byte.
    timed.erase(timed.begin() + n);
    if (!Add(file, kctgMidi, timed, &late) || !audio(kctgMidi, late, false))
        return 1;
    for (int kind = 0; kind < 7; ++kind)
    {
        std::vector<byte> header(16, 0);
        header[0] = 1;
        if (kind == 1)
            header[12] = 1;
        if (kind == 2)
        {
            header[0] = 0;
            header[1] = 1;
        }
        if (kind == 3)
        {
            header[0] = 0x22;
            header[1] = 0x33;
        }
        if (kind == 4)
            header.resize(15);
        if (!Add(file, kctgMsnd, header, &parent))
            return 1;
        if (kind != 5 &&
            !file->FAdoptChild(kctgMsnd, parent, kind == 6 ? kctgMidi : kctgWave, kind == 6 ? midi : wave, 0))
            return 1;
        if (!audio(kctgMsnd, parent, kind != 3 && kind != 4))
            return 1;
    }
    const std::vector<byte> packedWave(4096, 0x57);
    ChunkNumber packedNumber, packedParent;
    std::vector<byte> packedHeader(16, 0);
    packedHeader[0] = 1;
    MM::PreviewAudio packedAudio;
    if (!Add(file, kctgWave, packedWave, &packedNumber) || !file->FPackData(kctgWave, packedNumber) ||
        !file->FPacked(kctgWave, packedNumber) || !Add(file, kctgMsnd, packedHeader, &packedParent) ||
        !file->FAdoptChild(kctgMsnd, packedParent, kctgWave, packedNumber, 0) ||
        !MM::Internal::ReadAudio(file, kctgMsnd, packedParent, packedAudio) || packedAudio.wave != packedWave)
        return 1;
    for (int kind = 0; kind < 10; ++kind)
    {
        ChunkNumber scene;
        if (!Caption(file, kind, &scene))
            return 1;
        MM::PreviewPresentation out;
        bool ok = MM::Internal::ReadPresentation(file, scene, out);
        bool expected = kind == 0 || kind == 1 || kind == 5 || kind == 8 || kind == 9;
        if (ok != expected)
        {
            std::fprintf(stderr, "Caption case %d returned %d\n", kind, ok);
            return 1;
        }
        if (!trace.Caption(ok, out))
            return 1;
    }
    // Caption TEXT uses its stored bytes. Other caption chunks use decoded payloads.
    ChunkNumber rawTextScene;
    MM::PreviewPresentation rawText;
    if (!Caption(file, 10, &rawTextScene) || !MM::Internal::ReadPresentation(file, rawTextScene, rawText) ||
        rawText.captions.size() != 1 || rawText.captions.front().text != std::vector<std::uint16_t>{'A', 0, 'B', '\r'})
        return 1;
    ChunkNumber fontScene;
    MM::PreviewPresentation fontOrders;
    if (!Caption(file, 11, &fontScene) || !MM::Internal::ReadPresentation(file, fontScene, fontOrders) ||
        !CheckStoredFontOrders(fontOrders))
        return 1;
    bool ok = file->FSave(kctgSoc);
    ReleasePpo(&file);
    if (!ok || !trace.Finish("media", 1275, 0x1B3D6107U))
        return 1;
    // Exercise the same packed-flag quirk from a physical archive reader.
    auto source = FileObject::PfilOpen(&filename);
    if (!source)
        return 1;
    const auto stream = source->ReadStream();
    const unsigned short one = 1;
    MMChunkPolicy policy = {0, *reinterpret_cast<const unsigned char *>(&one) == 0, kcbMaxDataStn};
#ifdef CHUNK_BIG_INDEX
    policy.expanded_runtime = 1;
#endif
    MMArchiveReaderOptions options = {};
    options.max_packed_bytes = 64u << 20;
    MMArchiveReader *reader = nullptr;
    if (mm_archive_reader_open_stream(&stream, &policy, &options, &reader) == MM_ARCHIVE_READ_OK)
    {
        const auto graph = mm_archive_reader_graph(reader);
        MM::PreviewPresentation presentation;
        MM::PreviewPresentation missingStored;
        auto decodedOnly = graph;
        decodedOnly.stored = nullptr;
        ok = MM::Internal::ReadPresentation(graph, rawTextScene, presentation) &&
             presentation.captions.size() == 1 && presentation.captions.front().text == rawText.captions.front().text &&
             !MM::Internal::ReadPresentation(decodedOnly, rawTextScene, missingStored) &&
             missingStored.captions.empty() && MM::Internal::ReadPresentation(graph, fontScene, presentation) &&
             CheckStoredFontOrders(presentation);
    }
    else
        ok = false;
    mm_archive_reader_close(reader);
    ReleasePpo(&source);
    if (!ok || !CheckSharedArchive(filename, argv[1], wave, raw) || !CheckPreparedFont())
        return 1;
    if (argc == 8)
    {
        Filename mount;
        path.SetSzs(argv[7]);
        if (!mount.FBuildFromPath(&path))
            return 1;
        auto working = ChunkyResourceFile::PcrfOpenWorking(&mount, false);
        if (!working)
            return 1;
        ok = CheckPreviewProviders(argv[2], argv[3], argv[4], argv[5], argv[6], argv[7], *working);
        ReleasePpo(&working);
        if (!ok)
            return 1;
    }
    std::puts("Preview media: envelope/MIDI boundaries, malformed tails, caption text/properties and failure prefixes "
              "passed.");
    return 0;
}
