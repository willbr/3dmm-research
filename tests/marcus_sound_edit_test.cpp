// Native sound authoring, save and undo checks; no application UI.
#include "player.h"
#include "playback.h"
#include "storyboard.h"
#include "sound_recording.h"
#include "sound_edit_core.h"
#include "mm/movie_source_ids.h"
#include "mm/preview.h"
#include "mm/preview_scene_sound.h"
#include "mm/sound_resource.h"
#include <SDL3/SDL.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <tuple>
#include <vector>
#include "soc_core.h"
#include "actor_track_fixture.h"
#include "handle_services.h"
#undef size
ASSERTNAME
namespace {
void Require(bool ok, const char *message, MarcusPlayer *p = nullptr)
{ if (!ok) throw std::runtime_error(std::string(message) + (p ? std::string(": ") + marcus_error(p) : "")); }
void AuditionDiagnostics()
{
    MM::Preview preview;
    auto session = &preview.NativeSession();
    MarcusPlayback playback(session);
    MMPreviewCue cue{};
    cue.type = MM_SOUND_TYPE;
    cue.volume = 65536;
    MM::Error error;
    Require(!playback.Audition(cue, error) && error.code == MM::ErrorCode::invalid_argument &&
                error.message == "Select a scene before reading its sounds.", "Report the unavailable movie sound");
    error.message = "Earlier movie error.";
    Require(!playback.Audition(cue, error) && error.message == "Earlier movie error.", "Preserve the earlier diagnostic");
    error = {};
    cue.silent = 1;
    Require(playback.Audition(cue, error) && !error, "The rejected audition consumed its audio diagnostic");
}

void CheckAuditionLease(const std::string &wave, const std::string &midi)
{
    struct Probe
    {
        MMMovieSourceIds sources{};
        MarcusFileRef mounted{nullptr, marcus_file_lease_release};
        char *path = nullptr;
        MMI32 source = 0;
        int plays = 0;
        bool accept = false;
        ~Probe()
        {
            SDL_free(path);
            mm_movie_source_ids_clear(&sources, nullptr);
        }
    } probe;
    Require(mm_movie_source_ids_init(&probe.sources, nullptr), "Initialize audition source IDs");
    const MarcusSoundPreviewHost host{&probe, nullptr, nullptr,
        [](void *context, MMI32 source, MarcusFileLease *file) {
            auto &probe = *static_cast<Probe *>(context);
            SDL_PathInfo info;
            SDL_free(probe.path);
            probe.path = SDL_strdup(marcus_file_lease_path(file));
            if (!probe.path || !SDL_GetPathInfo(probe.path, &info) || info.type != SDL_PATHTYPE_FILE || !probe.accept)
                return 0;
            probe.source = source;
            probe.mounted.reset(static_cast<MarcusFileLease *>(marcus_file_lease_pin(file)));
            return 1;
        }, [](void *context, const MMPreviewCue *cue) {
            auto &probe = *static_cast<Probe *>(context);
            SDL_PathInfo info;
            ++probe.plays;
            return cue->source == probe.source && cue->type == MM_SOUND_TYPE && cue->number == 0 &&
                cue->style == MARCUS_SOUND_MUSIC && cue->volume == 65536 && SDL_GetPathInfo(probe.path, &info) ? 1 : 0;
        }};
    const char *message;
    Require(marcus_sound_preview_file(wave.c_str(), MARCUS_SOUND_EFFECT, 65536, &probe.sources, 2, &host, &message) ==
                MARCUS_SOUND_PREVIEW_FAILED && !message && !probe.plays && probe.path &&
                !std::filesystem::exists(std::filesystem::u8path(probe.path).parent_path()),
            "Rejected audition mount releases the staged WAV workspace");
    probe.accept = true;
    Require(marcus_sound_preview_file(midi.c_str(), MARCUS_SOUND_MUSIC, 65536, &probe.sources, 2, &host, &message) ==
                MARCUS_SOUND_PREVIEW_OK && !message && probe.plays == 1 && probe.mounted &&
                std::filesystem::is_regular_file(std::filesystem::u8path(probe.path)),
            "Installed audition source retains the staged MIDI archive through playback");
    probe.mounted.reset();
    Require(!std::filesystem::exists(std::filesystem::u8path(probe.path).parent_path()),
            "Releasing the mounted audition source removes the workspace");
}

void Word(std::vector<unsigned char> &b, unsigned v, int n)
{ for (int i = 0; i < n; ++i) b.push_back(static_cast<unsigned char>(v >> (i * 8))); }
void Wave(const std::string &path, unsigned frames = 4800)
{
    std::vector<unsigned char> b = {'R','I','F','F'};
    Word(b, 36 + frames * 2, 4); b.insert(b.end(), {'W','A','V','E','f','m','t',' '});
    Word(b, 16, 4); Word(b, 1, 2); Word(b, 1, 2); Word(b, 48000, 4); Word(b, 96000, 4);
    Word(b, 2, 2); Word(b, 16, 2); b.insert(b.end(), {'d','a','t','a'}); Word(b, frames * 2, 4);
    for (unsigned i = 0; i < frames; ++i) Word(b, static_cast<unsigned short>(short(std::sin(i * .06) * 12000)), 2);
    std::ofstream out(path, std::ios::binary); out.write(reinterpret_cast<char *>(b.data()), b.size());
}
void Midi(const std::string &path)
{
    const unsigned char b[] = {'M','T','h','d',0,0,0,6,0,0,0,1,0,96,'M','T','r','k',0,0,0,12,
        0,0x90,60,100,96,0x80,60,0,0,0xff,0x2f,0};
    std::ofstream out(path, std::ios::binary); out.write(reinterpret_cast<const char *>(b), sizeof(b));
}
std::vector<unsigned char> Bytes(const std::string &path)
{ std::ifstream in(path, std::ios::binary); return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()}; }
// Attach both a motion-cel binding and an ordinary sound to the inserted actor.
void ActorSounds(const std::string &path)
{
    String s; s.SetSzs(const_cast<char *>(path.c_str())); Filename name;
    Require(name.FBuildFromPath(&s), "Actor fixture path");
    auto file = ChunkyFile::PcflOpen(&name, fcflWriteEnable); Require(file != nullptr, "Open actor fixture");
    ChunkIdentification scene; ChildChunkIdentification actor, events, sound;
    Require(file->FGetCkiCtg(kctgScen, 0, &scene) && file->FGetKidChidCtg(kctgScen, scene.cno, 0, kctgActr, &actor) &&
        file->FGetKidChidCtg(kctgActr, actor.cki.cno, 0, kctgGgae, &events) &&
        file->FGetKidChidCtg(kctgScen, scene.cno, 0, kctgMsnd, &sound), "Actor fixture links");
    DataBlock block; Require(file->FFind(kctgGgae, events.cki.cno, &block), "Read actor events");
    const auto allocator = CollectionAllocator();
    MMActorEventFactory groups = {&allocator, DebugShip(1, 0)};
    MMActorEventTable *rows;
    Require(mm_actor_block_events(block.CoreBlock(), nullptr, KauaiDecodeBlockHandle, &groups, &rows) == MM_MOVIE_OK,
            "Decode actor events");
    ActorTrack track;
    track.AdoptEvents(rows);
    ActorEvent::Base event = {}; event.aet = ActorEvent::aetSnd; event.nfrm = 1;
    // Insertion's first event supplies the unchanged route/cel position.
    ActorEvent::Base add; mm_actor_events_get_fixed(track.Events(), 0, &add); event.rtel = add.rtel;
    MMActorSound cue = {}; cue.style = stySpeech; cue.volume = 65536; cue.cel = ivNil;
    cue.child = sound.chid; cue.tag = {0, nullptr, kctgMsnd, sound.cki.cno};
    Require(mm_actor_events_insert(track.Events(), mm_actor_events_count(track.Events()), sizeof(cue), &cue, &event), "Insert actor sound");
    cue.style = stySfx; cue.cel = 0;
    Require(mm_actor_events_insert(track.Events(), mm_actor_events_count(track.Events()), sizeof(cue), &cue, &event), "Insert motion binding");
    auto wire = mm_actor_encode_events(track.Events());
    Require(wire && file->FPut(mm_actor_events_wire_size(wire), kctgGgae, events.cki.cno, &block) && mm_actor_write_events_block(wire, koskCur, 0, block.CoreBlock()) && file->FSave(kctgSoc), "Save actor fixture");
    mm_actor_events_release(wire); block.Free(); ReleasePpo(&file);
}
Filename NativeFilename(const std::filesystem::path &path)
{
    auto bytes = path.u8string();
    String text;
    text.SetSzs(bytes.data());
    Filename name;
    Require(name.FBuildFromPath(&text), "Build source collision fixture path");
    return name;
}
void ReservePreviewSource(const std::filesystem::path &movie, const std::filesystem::path &collision)
{
    auto name = NativeFilename(movie);
    auto file = ChunkyFile::PcflOpen(&name, fcflWriteEnable);
    Require(file != nullptr, "Open preview source fixture");
    ChunkIdentification root;
    ChildChunkIdentification source;
    DataBlock block;
    Require(file->FGetCkiCtg(kctgMvie, 0, &root) && file->FGetKidChidCtg(kctgMvie, root.cno, 1, kctgGst, &source) &&
        file->FFind(kctgGst, source.cki.cno, &block), "Read source table for the preview fixture");
    auto table = StringTable_GST::PgstRead(&block);
    Require(table && table->CbExtra() == sizeof(LegacyLong), "Decode the preview source rows");
    String title;
    title.SetSzs(PszLit("3D Movie Maker/3DMOVIE"));
    LegacyLong reserved = 0x7ffffffeL;
    Require(table->FAddStn(&title, &reserved) && file->FPut(table->CbOnFile(), kctgGst, source.cki.cno, &block) &&
        table->FWrite(&block) && file->FSave(kctgSoc), "Declare the first generated source ID");
    ReleasePpo(&table); block.Free(); ReleasePpo(&file);

    std::filesystem::remove(collision);
    auto collisionName = NativeFilename(collision);
    file = ChunkyFile::PcflCreate(&collisionName, fcflWriteEnable);
    Require(file != nullptr, "Create the occupied source archive");
    char invalidSound = 0;
    ChunkNumber number;
    Require(file->FAddPv(&invalidSound, sizeof(invalidSound), kctgMsnd, &number) && number == 0 &&
        file->FSave(kctgSoc), "Put an invalid sound at the preview sound's chunk number");
    ReleasePpo(&file);
}
}
int main(int argc, char **argv)
{
    if (argc != 4) return 2;
    auto p = std::unique_ptr<MarcusPlayer, decltype(&marcus_destroy)>(marcus_create(), marcus_destroy);
    auto check = [&](bool ok, const char *message) { Require(ok, message, p.get()); };
    try {
        AuditionDiagnostics();
        const auto dir = std::filesystem::u8path(argv[3]); std::filesystem::create_directories(dir);
        const auto wave = (dir / "Test tone.wav").u8string(), midi = (dir / "Test music.mid").u8string();
        const auto saved = (dir / "sound.3mm").u8string(), actorMovie = (dir / "actor.3mm").u8string();
        Wave(wave); Midi(midi);
        CheckAuditionLease(wave, midi);
        check(marcus_add_scene(p.get(), 11, argv[1], argv[2]), "New scene");
        {
            const auto collision = dir / "reserved-sound-source";
            std::filesystem::create_directories(collision);
            const auto content = collision / "content", movie = collision / "movie.3mm";
            std::filesystem::create_directories(content);
            std::filesystem::copy_file(std::filesystem::u8path(argv[2]) / "bkgds.3cn", content / "bkgds.3cn",
                                       std::filesystem::copy_options::overwrite_existing);
            check(marcus_save_copy(p.get(), movie.u8string().c_str()), "Save a native preview fixture");
            ReservePreviewSource(movie, content / "occupied.3cn");
            check(marcus_open(p.get(), movie.u8string().c_str(), argv[1], content.u8string().c_str()),
                  "Open a movie with the first generated source ID already declared");
            check(marcus_audition_sound_file(p.get(), wave.c_str(), MARCUS_SOUND_EFFECT, 65536),
                  "Preview the imported sound using an unused source ID");
            p.reset();
            p.reset(marcus_create());
            check(marcus_add_scene(p.get(), 11, argv[1], argv[2]), "New scene for sound editing");
        }
        {
            const auto previewPath = (dir / "Preview tone.wav").u8string(); Wave(previewPath, 48000);
            const auto revision = marcus_document(p.get());
            check(!marcus_sound_preview_playing(p.get()) && marcus_audition_sound_file(p.get(), previewPath.c_str(), MARCUS_SOUND_EFFECT, 65536) &&
                marcus_sound_preview_playing(p.get()), "Preview state follows playback start");
            check(!marcus_audition_sound_file(p.get(), previewPath.c_str(), MARCUS_SOUND_EFFECT, 65537) &&
                  !marcus_audition_sound_file(p.get(), previewPath.c_str(), MARCUS_SOUND_MUSIC, 65536) &&
                  marcus_sound_preview_playing(p.get()) && marcus_document(p.get()) == revision,
                  "Invalid preview requests leave the active audition and document intact");
            marcus_stop_sound_preview(p.get());
            check(!marcus_sound_preview_playing(p.get()), "Preview state follows manual stop");
            check(marcus_audition_sound_file(p.get(), previewPath.c_str(), MARCUS_SOUND_EFFECT, 65536), "Restart preview");
            const auto deadline = SDL_GetTicks() + 4000;
            MarcusPlaybackState state = {};
            while (marcus_sound_preview_playing(p.get()) && SDL_GetTicks() < deadline) {
                check(marcus_update(p.get(), 0, 0, 5, 0, &state), "Advance preview while movie is paused"); SDL_Delay(5);
            }
            check(!marcus_sound_preview_playing(p.get()) && marcus_document(p.get()) == revision, "Preview state resets at natural completion without document changes");
            check(marcus_audition_sound_file(p.get(), previewPath.c_str(), MARCUS_SOUND_EFFECT, 65536) &&
                  marcus_sound_preview_playing(p.get()), "Start a new preview before playing the movie");
            check(marcus_update(p.get(), 1, 0, 0, 0, &state) && !marcus_sound_preview_playing(p.get()),
                  "Starting the movie cancels the preview");
            check(marcus_update(p.get(), 0, 0, 0, 0, &state) && marcus_document(p.get()) == revision,
                  "Preview cancellation leaves the document unchanged");
        }
        {
            const auto revision = marcus_document(p.get());
            const auto libraryPath = (std::filesystem::u8path(argv[2]) / "snds.3cn").u8string();
            const auto originalLibrary = Bytes(libraryPath);
            const int count = marcus_sound_asset_count(p.get());
            check(count > 0, "List original sound library");
            int first[3] = {-1, -1, -1}, counts[3] = {};
            MarcusSoundAsset previous = {};
            for (int i = 0; i < count; ++i) {
                MarcusSoundAsset asset = {}; check(marcus_sound_asset(p.get(), i, &asset) && asset.name[0], "Read named original sound");
                check(asset.style >= MARCUS_SOUND_EFFECT && asset.style <= MARCUS_SOUND_MUSIC, "Valid library category");
                if (i && previous.style == asset.style) {
                    const int order = SDL_strcasecmp(previous.name, asset.name);
                    check(order < 0 || (order == 0 && previous.chunk < asset.chunk), "Stable name order within a sound category");
                } else if (i) {
                    check(previous.style < asset.style, "Sound categories appear in native order");
                }
                previous = asset;
                const int style = asset.style - MARCUS_SOUND_EFFECT; ++counts[style];
                if (first[style] < 0) first[style] = i;
            }
            check(first[0] >= 0 && first[1] >= 0 && first[2] >= 0 && marcus_document(p.get()) == revision, "Effects, speech and music available without editing scene");
            std::printf("Built-in sounds: %d effects, %d speech, %d music.\n", counts[0], counts[1], counts[2]);
            for (int i = 0; i < 3; ++i) {
                MarcusSoundAsset asset = {}; marcus_sound_asset(p.get(), first[i], &asset);
                MarcusWaveformColumn peaks[32] = {}; MarcusWaveformInfo audio = {};
                check(marcus_sound_asset_waveform(p.get(), first[i], 32, peaks, &audio) &&
                    audio.kind == (i == 2 ? MARCUS_WAVEFORM_MIDI : MARCUS_WAVEFORM_SAMPLED), "Decode original library sound");
                check(marcus_audition_sound_asset(p.get(), first[i], 32768) && marcus_document(p.get()) == revision, "Preview library without scene cue");
                marcus_stop_sound_preview(p.get());
            }
            MarcusSoundOptions options = {1, 32768, MARCUS_SOUND_EFFECT, 0, 1};
            check(marcus_add_sound_asset(p.get(), count, &options) < 0 && marcus_document(p.get()) == revision, "Reject missing library entry without edit");
            for (int i = 0; i < 3; ++i) {
                options.style = MARCUS_SOUND_EFFECT + i;
                check(marcus_add_sound_asset(p.get(), first[i], &options) >= 0, "Add built-in scene sound");
            }
            const auto copy = (dir / "built-in.3mm").u8string();
            check(marcus_save_copy(p.get(), copy.c_str()), "Save embedded original sounds");
            for (int i = 0; i < 3; ++i) check(marcus_undo(p.get()), "Undo built-in cue addition");
            MarcusInfo info = {}; check(marcus_info(p.get(), &info) && !info.sound_count, "Undo returns to empty sound scene");
            check(marcus_open(p.get(), copy.c_str(), argv[1], argv[2]) && marcus_info(p.get(), &info) && info.sound_count == 3, "Reopen original sounds");
            for (int i = 0; i < info.sound_count; ++i) {
                MarcusSound sound = {}; MarcusSoundAsset asset = {};
                check(marcus_sound(p.get(), i, &sound), "Read saved built-in cue");
                marcus_sound_asset(p.get(), first[sound.style - MARCUS_SOUND_EFFECT], &asset);
                check(sound.source_id == 0 && std::string(sound.name) == asset.name && marcus_audition_sound(p.get(), i, 32768), "Original name and audio embedded in native movie");
                marcus_stop_sound_preview(p.get());
            }
            check(Bytes(libraryPath) == originalLibrary, "Original sound library stays read-only");
            p.reset(); p.reset(marcus_create());
            check(marcus_add_scene(p.get(), 11, argv[1], argv[2]), "New scene after sound library checks");
        }
        {
            auto recording = std::unique_ptr<MarcusSoundRecording, decltype(&sound_recording_destroy)>(sound_recording_create(), sound_recording_destroy);
            check(recording && !sound_recording_stop(recording.get()) && !sound_recording_start(recording.get(), 180001), "Reject missing take and excessive recording limit");
            const auto revision = marcus_document(p.get());
            check(sound_recording_start(recording.get(), 60), "Start dummy microphone capture");
            const auto deadline = SDL_GetTicks() + 3000;
            int status;
            do { SDL_Delay(2); status = sound_recording_poll(recording.get()); } while (status == 1 && SDL_GetTicks() < deadline);
            check(status == 0 && marcus_document(p.get()) == revision, "Automatic recording cap leaves movie unchanged");
            const std::string firstTake = sound_recording_path(recording.get());
            const auto firstPath = std::filesystem::u8path(firstTake);
            check(!firstTake.empty() && std::filesystem::exists(firstPath), "Completed recording has a private WAV");
            check(!sound_recording_start(recording.get(), 0) && firstTake == sound_recording_path(recording.get()), "Failed restart retains completed take");
            check(sound_recording_start(recording.get(), 2000) && !std::filesystem::exists(firstPath), "New take discards previous temporary audio");
            SDL_Delay(100);
            check(sound_recording_stop(recording.get()) && sound_recording_poll(recording.get()) == 0, "Stop microphone manually");
            MarcusWaveformColumn peaks[16] = {}; double seconds = 0;
            check(sound_recording_waveform(recording.get(), 16, peaks, &seconds) && seconds > .02 && seconds < 2, "Decode captured PCM and waveform");
            for (const auto &peak : peaks) check(!peak.minimum && !peak.maximum, "Dummy microphone records silence");
            const std::string take = sound_recording_path(recording.get());
            MarcusSoundOptions recorded = {1, 65536, MARCUS_SOUND_SPEECH, 0, 1};
            const int index = marcus_add_sound(p.get(), take.c_str(), &recorded);
            check(index >= 0, "Add recorded take as speech");
            recording.reset(); check(!std::filesystem::exists(std::filesystem::u8path(take)), "Discard private capture after embedding");
            check(marcus_audition_sound(p.get(), index, 65536), "Embedded recording plays without temporary WAV");
            marcus_stop_sound_preview(p.get());
            const auto copy = (dir / "recorded.3mm").u8string();
            check(marcus_save_copy(p.get(), copy.c_str()), "Save native recorded sound");
            MarcusInfo info = {}; MarcusSound sound = {};
            check(marcus_undo(p.get()) && marcus_info(p.get(), &info) && !info.sound_count, "Undo recorded cue");
            check(marcus_open(p.get(), copy.c_str(), argv[1], argv[2]), "Reopen recorded speech");
            check(marcus_info(p.get(), &info) && info.sound_count == 1 && marcus_sound(p.get(), 0, &sound), "Read reopened recorded cue");
            check(sound.style == MARCUS_SOUND_SPEECH && std::string(sound.name) == "Recording.wav", "Native movie retains recorded speech");
            p.reset(); p.reset(marcus_create());
            check(marcus_add_scene(p.get(), 11, argv[1], argv[2]), "New scene after recording checks");
        }
        MarcusProp actor = {}; check(marcus_actor_count(p.get(), argv[2]) > 0 && marcus_actor(p.get(), 0, &actor), "Actor catalogue");
        check(marcus_add_actor(p.get(), actor.chunk) == 0, "Insert actor");
        MarcusObject before = {}; check(marcus_object(p.get(), 0, &before), "Actor before");
        check(marcus_move_object(p.get(), 0, before.x + 2, before.y, before.z), "Move actor");
        for (int i = 0; i < 3; ++i) check(marcus_add_frame(p.get(), 1), "Extend scene");
        MarcusSoundOptions options = {1, 32768, MARCUS_SOUND_EFFECT, 0, 1};
        auto revision = marcus_document(p.get());
        check(marcus_add_sound(p.get(), "missing-sound.wav", &options) < 0 && marcus_document(p.get()) == revision, "Failed import is atomic");
        check(marcus_audition_sound_file(p.get(), wave.c_str(), options.style, options.volume), "Preview file");
        check(marcus_document(p.get()) == revision, "Preview leaves movie unchanged"); marcus_stop_sound_preview(p.get());
        const int first = marcus_add_sound(p.get(), wave.c_str(), &options);
        check(first >= 0, "Import WAV");
        MarcusSound sound = {}; MarcusObject after = {}; MarcusInfo info = {};
        check(marcus_sound(p.get(), first, &sound) && std::string(sound.name) == "Test tone.wav" && sound.volume == 32768 && sound.frame == 1, "Imported name and settings");
        check(marcus_object(p.get(), 0, &after) && after.x == before.x + 2 && after.actor_id == before.actor_id &&
            after.chunk == before.chunk, "Scene sound import retains the live actor and its placement");
        check(marcus_info(p.get(), &info) && info.frame == 4 && info.last_frame == 4, "Sound edit retains frame range and selection");
        MarcusWaveformInfo audio = {}; MarcusWaveformColumn peaks[16] = {};
        check(marcus_sound_waveform(p.get(), first, 0, .01, 16, peaks, &audio) && audio.kind == MARCUS_WAVEFORM_SAMPLED && std::abs(audio.seconds - .1) < .001, "Embedded WAV decodes");
        check(marcus_audition_sound(p.get(), first, 16384), "Preview existing");
        MarcusPlaybackState playback = {}; check(marcus_update(p.get(), 0, 0, 20, 0, &playback), "Audition while paused"); marcus_stop_sound_preview(p.get());
        revision = marcus_document(p.get());
        check(marcus_set_sound(p.get(), first, &options) && marcus_document(p.get()) == revision, "Unchanged sound is no-op");
        auto invalid = options; invalid.frame = 9;
        check(!marcus_set_sound(p.get(), first, &invalid) && marcus_document(p.get()) == revision, "Reject out of scene timing");
        invalid = options; invalid.style = MARCUS_SOUND_MUSIC;
        check(!marcus_set_sound(p.get(), first, &invalid) && marcus_document(p.get()) == revision, "Reject sampled resource as MIDI");
        const int queued = marcus_add_sound(p.get(), wave.c_str(), &options);
        check(queued >= 0 && marcus_info(p.get(), &info) && info.sound_count == 2 && marcus_sound(p.get(), queued, &sound) && sound.queue, "Queue a second cue");
        options.frame = 2; options.volume = 16384; options.style = MARCUS_SOUND_SPEECH; options.loop = 1;
        check(marcus_set_sound(p.get(), queued, &options), "Edit queued group");
        for (int i = 0; i < 2; ++i) check(marcus_sound(p.get(), i, &sound) && sound.frame == 2 && sound.volume == 16384 && sound.style == MARCUS_SOUND_SPEECH && sound.loop, "Shared packet settings retained");
        check(marcus_remove_sound(p.get(), 1) && marcus_info(p.get(), &info) && info.sound_count == 1, "Remove only queued sound");
        check(marcus_undo(p.get()) && marcus_info(p.get(), &info) && info.sound_count == 2, "Undo removal");
        check(marcus_undo(p.get()) && marcus_sound(p.get(), 0, &sound) && sound.frame == 1 && sound.volume == 32768 && !sound.loop, "Undo group settings");
        check(marcus_undo(p.get()) && marcus_info(p.get(), &info) && info.sound_count == 1, "Undo queued import");
        check(marcus_save_copy(p.get(), actorMovie.c_str()), "Save actor fixture");
        check(marcus_undo(p.get()) && marcus_info(p.get(), &info) && !info.sound_count && info.object_count == 1 && info.last_frame == 4, "Undo sound to live unsaved scene");
        for (int i = 0; i < 3; ++i) check(marcus_undo(p.get()), "Undo earlier frame edit");
        check(marcus_undo(p.get()) && marcus_object(p.get(), 0, &after) && after.x == before.x, "Undo actor move before sound import");
        check(marcus_open(p.get(), actorMovie.c_str(), argv[1], argv[2]), "Reopen sound movie");
        MarcusProp font = {}; check(marcus_font_count(p.get(), argv[2]) > 0 && marcus_font(p.get(), 0, &font), "Font catalogue");
        const int text = marcus_add_text(p.get(), "Sound edit", font.chunk, 1);
        check(text >= 0, "Insert text before sound edit");
        MarcusImage image = {}; check(marcus_render(p.get(), 320, 180, 1, 0, 0, 1, &image), "Render before sound edit");
        const std::vector<unsigned char> originalPixels(image.rgba, image.rgba + image.pitch * image.height);
        options = {2, 49152, MARCUS_SOUND_MUSIC, 1, 0};
        check(marcus_add_sound(p.get(), midi.c_str(), &options) >= 0, "Import MIDI music");
        check(marcus_render(p.get(), 320, 180, 1, 0, 0, 1, &image) &&
            originalPixels == std::vector<unsigned char>(image.rgba, image.rgba + image.pitch * image.height), "Sound edit preserves actor/text render");
        check(marcus_save_copy(p.get(), saved.c_str()), "Save imported sounds");
        const auto original = Bytes(saved);
        std::filesystem::remove(wave); std::filesystem::remove(midi);
        check(marcus_open(p.get(), saved.c_str(), argv[1], argv[2]) && marcus_info(p.get(), &info) && info.sound_count == 2, "Reopen embedded sounds without original files");
        for (int i = 0; i < info.sound_count; ++i) {
            check(marcus_sound(p.get(), i, &sound), "Reopened sound");
            if (sound.style == MARCUS_SOUND_MUSIC) check(sound.loop && sound.volume == 49152 && marcus_audition_sound(p.get(), i, 49152), "Retained MIDI plays");
        }
        marcus_stop_sound_preview(p.get());
        check(marcus_remove_sound(p.get(), 0) && Bytes(saved) == original, "Editing leaves input file untouched");
        ActorSounds(actorMovie);
        check(marcus_open(p.get(), actorMovie.c_str(), argv[1], argv[2]) && marcus_info(p.get(), &info), "Open actor sound fixture");
        auto actorCues = [&] {
            std::vector<std::tuple<long, long, long, long, long>> cues;
            MarcusInfo current = {};
            check(marcus_info(p.get(), &current), "Read actor sound sheet");
            for (int i = 0; i < current.sound_count; ++i) {
                MarcusSound cue = {};
                check(marcus_sound(p.get(), i, &cue), "Read a sound sheet cue");
                if (cue.actor_sound)
                    cues.emplace_back(cue.frame, cue.actor_id, cue.style, cue.volume, cue.motion_cel);
            }
            return cues;
        };
        const auto originalActorCues = actorCues();
        check(originalActorCues.size() == 2, "Fixture has ordinary and motion actor cues");
        check(marcus_add_scene(p.get(), 11, argv[1], argv[2]) && marcus_select_scene(p.get(), 0) && marcus_seek(p.get(), 1),
            "Keep a new unsaved scene after the actor's scene");
        MarcusCostume costume = {};
        bool alternate = false;
        for (int i = 0, count = marcus_costume_count(p.get(), 0); i < count; ++i)
            if (marcus_costume(p.get(), 0, i, &costume) && !costume.selected) { alternate = true; break; }
        check(alternate && marcus_set_costumes(p.get(), 0, &costume, 1), "Publish an edited actor event track");
        check(actorCues() == originalActorCues, "The live event draft retains the actor's sound sheet");
        MarcusMovieTime pending{};
        check(marcus_movie_time_async(p.get(), &pending) == 0 && marcus_undo(p.get()),
            "Undo an unsaved actor draft while its timing helper is pending");
        auto finishTiming = [&] {
            MarcusMovieTime time{};
            int status = marcus_movie_time_async(p.get(), &time);
            check(status == 0, "Start an isolated timing read for the live scene order");
            const auto deadline = SDL_GetTicks() + 15000;
            while (status == 0 && SDL_GetTicks() < deadline) {
                SDL_Delay(5);
                status = marcus_movie_time_async(p.get(), &time);
            }
            check(status == 1 && actorCues() == originalActorCues && marcus_info(p.get(), &info) &&
                info.scene == 0 && info.scene_count == 2 && info.frame == 1,
                "The background result keeps the live frame and both actor cues");
            return time.duration_seconds;
        };
        const auto originalDuration = finishTiming();
        check(marcus_set_costumes(p.get(), 0, &costume, 1), "Reapply the actor event draft");
        check(std::abs(finishTiming() - originalDuration) < 1e-6, "The unsaved actor draft preserves movie timing");
        const auto costumedMovie = (dir / "costumed-sound.3mm").u8string();
        check(marcus_save_copy(p.get(), costumedMovie.c_str()) && marcus_undo(p.get()) && actorCues() == originalActorCues,
            "Undo restores the original actor timing");
        MarcusMovieTime reopened{};
        check(marcus_open(p.get(), costumedMovie.c_str(), argv[1], argv[2]) && actorCues() == originalActorCues &&
            marcus_movie_time(p.get(), &reopened) && std::abs(reopened.duration_seconds - originalDuration) < 1e-6,
            "Reopened costume draft agrees with live actor timing");
        check(marcus_open(p.get(), actorMovie.c_str(), argv[1], argv[2]) && marcus_info(p.get(), &info), "Return to actor sound editing");
        int edited = 0;
        for (int i = 0; i < info.sound_count; ++i) {
            check(marcus_sound(p.get(), i, &sound), "Actor fixture cue"); if (!sound.actor_sound) continue;
            const auto unchangedDocument = marcus_document(p.get());
            options = {sound.frame, sound.volume, int(sound.style), int(sound.loop), int(sound.queue)};
            check(marcus_set_sound(p.get(), i, &options) && marcus_document(p.get()) == unchangedDocument &&
                !marcus_can_undo(p.get()), "Unchanged actor sound preserves the document and undo history");
            options = {sound.frame, 22222, int(sound.style), 1, int(sound.queue)};
            check(marcus_set_sound(p.get(), i, &options) && marcus_sound(p.get(), i, &sound) && sound.volume == 22222 && sound.loop, "Edit actor volume and loop retaining binding");
            check(marcus_undo(p.get()), "Undo actor sound edit"); ++edited;
        }
        check(edited >= 2, "Both ordinary and motion actor sound bindings edited");
        const std::unique_ptr<MarcusObjectClipboard, decltype(&marcus_object_clipboard_destroy)> copy(
            marcus_copy_object(p.get(), 0), marcus_object_clipboard_destroy);
        check(bool(copy), "Copy actor with embedded sounds");
        Wave(wave);
        MarcusStoryboard board; board.angles[0].pixels[500] = 1;
        check(MarcusApplyStoryboard(p.get(), board, true, 0, argv[1], argv[2]), "Add storyboard before sound import");
        const int pasted = marcus_paste_object(p.get(), copy.get());
        MarcusObject duplicate = {};
        check(pasted >= 0 && marcus_object(p.get(), pasted, &duplicate) && marcus_is_storyboard(p.get()) &&
            marcus_info(p.get(), &info), "Paste actor into a new storyboard scene");
        auto pastedCues = [&](MarcusPlayer *player, int expected = 2, int *ordinary = nullptr) {
            MarcusInfo state{};
            Require(marcus_info(player, &state), "Read the pasted actor's scene", player);
            int copiedSounds = 0, motionCue = -1;
            for (int i = 0; i < state.sound_count; ++i) {
                Require(marcus_sound(player, i, &sound), "Read pasted actor sound", player);
                if (sound.actor_sound && sound.actor_id == duplicate.actor_id) {
                    Require(marcus_sound_waveform(player, i, 0, .01, 16, peaks, &audio) &&
                        audio.kind == MARCUS_WAVEFORM_SAMPLED, "Pasted actor sound resolves the new scene child", player);
                    if (sound.motion) motionCue = i;
                    else if (ordinary) *ordinary = i;
                    ++copiedSounds;
                }
            }
            Require(copiedSounds == expected && motionCue >= 0, "Read the expected bindings on the pasted actor", player);
            return motionCue;
        };
        const int liveMotionCue = pastedCues(p.get());
        const auto initialX = duplicate.x;
        check(marcus_tweak_object_path(p.get(), pasted, 2, 0, 0) && marcus_object(p.get(), pasted, &duplicate) &&
            std::abs(duplicate.x - initialX - 2) < .001f, "Edit a live pasted actor with embedded sounds");
        pastedCues(p.get());
        check(marcus_set_costumes(p.get(), pasted, &costume, 1), "Edit the live pasted actor's costume");
        const auto pastedTrackBundle = (dir / "pasted-actor-route-and-sound.vmm").u8string();
        const auto pastedTrackChunk = duplicate.chunk;
        int ordinary = -1;
        pastedCues(p.get(), 2, &ordinary);
        check(ordinary >= 0 && marcus_remove_sound(p.get(), ordinary) && marcus_object(p.get(), pasted, &duplicate) &&
            duplicate.chunk == pastedTrackChunk && std::abs(duplicate.x - initialX - 2) < .001f,
            "Remove the ordinary cue while preserving the actor's identity and pending route");
        pastedCues(p.get(), 1);
        check(marcus_save_copy(p.get(), pastedTrackBundle.c_str()) && marcus_undo(p.get()),
            "Save and undo the removal of the ordinary cue");
        pastedCues(p.get());
        const auto livePasteDocument = marcus_document(p.get());
        const std::unique_ptr<MarcusObjectClipboard, decltype(&marcus_object_clipboard_destroy)> copiedPaste(
            marcus_copy_object(p.get(), pasted), marcus_object_clipboard_destroy);
        check(copiedPaste && marcus_document(p.get()) == livePasteDocument &&
            marcus_undo(p.get()) && marcus_undo(p.get()),
            "Copy a live pasted actor with its edited route and events and preserve the source history");
        const auto pastedBundle = (dir / "pasted-actor-sounds.vmm").u8string();
        check(marcus_save_copy(p.get(), pastedBundle.c_str()), "Save copied actor sounds in the storyboard bundle");
        check(marcus_sound(p.get(), liveMotionCue, &sound), "Read the live motion cue for editing");
        options = {sound.frame, 22222, int(sound.style), 1, int(sound.queue)};
        check(marcus_set_sound(p.get(), liveMotionCue, &options) && marcus_sound(p.get(), liveMotionCue, &sound) &&
            sound.volume == 22222 && sound.loop && marcus_undo(p.get()),
            "Edit a pasted sound after its destination archive assigns new sound links");
        pastedCues(p.get());
        check(marcus_undo(p.get()), "Undo the pasted actor and both of its sounds together");
        options = {1, 65536, MARCUS_SOUND_EFFECT, 0, 1};
        check(marcus_add_sound(p.get(), wave.c_str(), &options) >= 0 && marcus_is_storyboard(p.get()), "Storyboard remains editable after sound import");
        MarcusStoryboard restored; check(MarcusGetStoryboard(p.get(), restored) && restored.angles[0].pixels == board.angles[0].pixels, "Retain editable painted pixels");
        const auto bundle = (dir / "sound-board.vmm").u8string();
        check(marcus_save_copy(p.get(), bundle.c_str()) && marcus_open(p.get(), bundle.c_str(), argv[1], argv[2]), "Save and reopen sound storyboard bundle");
        check(marcus_select_scene(p.get(), 1) && marcus_is_storyboard(p.get()) && marcus_info(p.get(), &info) && info.sound_count > 0 &&
            MarcusGetStoryboard(p.get(), restored) && restored.angles[0].pixels == board.angles[0].pixels, "Bundled storyboard retains sound and painted pixels");
        check(marcus_open(p.get(), pastedTrackBundle.c_str(), argv[1], argv[2]) && marcus_select_scene(p.get(), 1) &&
            marcus_object(p.get(), 0, &duplicate) && std::abs(duplicate.x - initialX - 2) < .001f,
            "Reopen the saved sound removal with the edited route");
        pastedCues(p.get(), 1);
        check(marcus_open(p.get(), pastedBundle.c_str(), argv[1], argv[2]) && marcus_select_scene(p.get(), 1),
            "Reopen the pasted actor's storyboard");
        pastedCues(p.get());
        check(marcus_add_scene(p.get(), 11, argv[1], argv[2]) && marcus_select_scene(p.get(), 0),
            "Leave later scenes for the background timing reader");
        const int timedPaste = marcus_paste_object(p.get(), copiedPaste.get());
        check(timedPaste >= 0 && marcus_object(p.get(), timedPaste, &duplicate) &&
            std::abs(duplicate.x - initialX - 2) < .001f, "Paste the earlier route into the destination scene");
        bool costumeCopied = false;
        for (int i = 0, count = marcus_costume_count(p.get(), timedPaste); i < count; ++i)
        {
            MarcusCostume choice{};
            if (marcus_costume(p.get(), timedPaste, i, &choice) && choice.body_set == costume.body_set &&
                choice.costume == costume.costume && choice.selected)
                costumeCopied = true;
        }
        check(costumeCopied, "Pasting again retains the copied costume");
        check(marcus_tweak_object_path(p.get(), timedPaste, 0, 0, 2),
            "Keep a live animation draft in the scene for background timing");
        const int timedMotion = pastedCues(p.get());
        check(marcus_sound(p.get(), timedMotion, &sound), "Read the motion cue on the pasted track");
        options = {sound.frame, 25000, int(sound.style), int(sound.loop), int(sound.queue)};
        check(marcus_set_sound(p.get(), timedMotion, &options), "Edit the motion cue on the pasted track");
        int timing = marcus_movie_time_async(p.get(), &pending);
        check(timing == 0, "Start background timing with a live pasted actor");
        const auto deadline = SDL_GetTicks() + 15000;
        while (timing == 0 && SDL_GetTicks() < deadline) {
            SDL_Delay(5);
            timing = marcus_movie_time_async(p.get(), &pending);
        }
        check(timing == 1, "The background timing reader resolves the animated actor's draft");
        check(marcus_sound(p.get(), pastedCues(p.get()), &sound) && sound.volume == 25000,
            "The background result contains the edited motion cue");

        p.reset(); p.reset(marcus_create());
        const auto carriedMovie = (dir / "carried-actor-sound.3mm").u8string();
        Wave(wave, 96000);
        check(marcus_add_scene(p.get(), 11, argv[1], argv[2]) && marcus_add_actor(p.get(), actor.chunk) == 0,
            "Set up a short scene with an actor");
        options = {1, 65536, MARCUS_SOUND_EFFECT, 0, 0};
        check(marcus_add_sound(p.get(), wave.c_str(), &options) >= 0 && marcus_save_copy(p.get(), carriedMovie.c_str()),
            "Save a sample long enough to carry across the cut");
        ActorSounds(carriedMovie);
        check(marcus_open(p.get(), carriedMovie.c_str(), argv[1], argv[2]) && marcus_add_scene(p.get(), 11, argv[1], argv[2]) &&
            marcus_movie_time(p.get(), &pending), "Schedule the actor sample across a scene cut");
        auto carriedCue = [&](bool fromActor = true) {
            check(marcus_info(p.get(), &info) && info.scene == 1 && info.frame == 1 && info.object_count == 0,
                "Keep the playhead and roster in the destination scene");
            for (int i = 0; i < info.sound_count; ++i)
                if (marcus_sound(p.get(), i, &sound) && bool(sound.actor_sound) == fromActor && sound.carried && !sound.motion)
                    return i;
            return -1;
        };
        int carried = carriedCue();
        check(carried >= 0 && sound.origin_scene == 0 && sound.origin_frame == 1, "Find the carried actor cue and its origin");
        options = {1, 20000, int(sound.style), int(sound.loop), int(sound.queue)};
        check(marcus_set_sound(p.get(), carried, &options) && (carried = carriedCue()) >= 0 && sound.volume == 20000,
            "Edit the authored cue from the destination scene");
        check(marcus_remove_sound(p.get(), carried) && carriedCue() < 0,
            "Remove the authored cue from the destination scene");
        check(marcus_undo(p.get()) && carriedCue() >= 0 && sound.volume == 20000,
            "One undo restores the edited cue in the destination scene");
        check(marcus_undo(p.get()) && carriedCue() >= 0 && sound.volume == 65536,
            "The next undo restores the original cue in the destination scene");

        Midi(midi);
        check(marcus_add_scene(p.get(), 11, argv[1], argv[2]), "Add a later unsaved scene");
        options = {1, 29000, MARCUS_SOUND_MUSIC, 1, 0};
        check(marcus_add_sound(p.get(), midi.c_str(), &options) >= 0 && marcus_select_scene(p.get(), 1),
            "Keep an imported MIDI draft in the later scene");
        carried = carriedCue(false);
        check(carried >= 0 && sound.origin_scene == 0, "Find a scene sound carried from a saved scene");
        options = {1, 16000, MARCUS_SOUND_EFFECT, 0, 0};
        check(marcus_set_sound(p.get(), carried, &options) && carriedCue(false) >= 0 && sound.volume == 16000,
            "Edit the scene sound from its destination without leaving the destination scene");

        timing = marcus_movie_time_async(p.get(), &pending);
        check(timing == 0, "Start the timing helper with saved and unsaved scene sound drafts");
        const auto sceneDeadline = SDL_GetTicks() + 15000;
        while (timing == 0 && SDL_GetTicks() < sceneDeadline) {
            SDL_Delay(5);
            timing = marcus_movie_time_async(p.get(), &pending);
        }
        check(timing == 1 && carriedCue(false) >= 0 && sound.volume == 16000,
            "The timing helper retains the edited carried sound");
        check(marcus_select_scene(p.get(), 2) && marcus_info(p.get(), &info), "Open the later scene after background timing");
        int musicCue = -1;
        for (int i = 0; i < info.sound_count; ++i)
            if (marcus_sound(p.get(), i, &sound) && sound.origin_scene == 2 && sound.style == MARCUS_SOUND_MUSIC)
                musicCue = i;
        check(musicCue >= 0 && marcus_sound(p.get(), musicCue, &sound) && sound.volume == 29000 && sound.loop,
            "The timing helper reads the later unsaved MIDI cue");
        MarcusAudioStats voicesBefore{}, voicesAfter{};
        check(marcus_audio_stats(p.get(), &voicesBefore) && marcus_update(p.get(), 1, 0, 0, 0, &playback) &&
            marcus_audio_stats(p.get(), &voicesAfter) && voicesAfter.midi_sounds == voicesBefore.midi_sounds + 1 &&
            marcus_update(p.get(), 0, 0, 0, 0, &playback), "Playback starts the imported MIDI from the live frame events");

        const auto sceneDraftMovie = (dir / "carried-scene-sound-edit.3mm").u8string();
        check(marcus_select_scene(p.get(), 1) && (carried = carriedCue(false)) >= 0 &&
            marcus_remove_sound(p.get(), carried) && carriedCue(false) < 0, "Remove the scene cue from across the cut");
        check(marcus_save_copy(p.get(), sceneDraftMovie.c_str()) && marcus_undo(p.get()) &&
            carriedCue(false) >= 0 && sound.volume == 16000, "Save the removal and undo it at the same playhead");
        std::filesystem::remove(midi);
        check(marcus_open(p.get(), sceneDraftMovie.c_str(), argv[1], argv[2]) && marcus_select_scene(p.get(), 1) &&
            carriedCue(false) < 0 && carriedCue() >= 0, "Reopen the scene cue removal with actor cues still present");
        check(marcus_select_scene(p.get(), 2) && marcus_info(p.get(), &info), "Read the later saved scene");
        musicCue = -1;
        for (int i = 0; i < info.sound_count; ++i)
            if (marcus_sound(p.get(), i, &sound) && sound.origin_scene == 2 && sound.style == MARCUS_SOUND_MUSIC)
                musicCue = i;
        check(musicCue >= 0 && marcus_sound(p.get(), musicCue, &sound) && sound.source_id == 0 &&
            marcus_audition_sound(p.get(), musicCue, sound.volume), "The saved MIDI is embedded and plays after the input is removed");
        std::puts("Sound import/edit/queue/remove/audition, native save, actor binding and undo checks passed.");
        return 0;
    } catch (const std::exception &e) { std::fprintf(stderr, "%s\n", e.what()); return 1; }
}
