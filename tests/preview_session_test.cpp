#include "mm/preview.h"
#include "mm/movie_scene_journal.h"
#include "mm/scene_events.h"
#include <cstdio>
#include <cstdlib>
#include <new>
#include <utility>
#include "preview_admission_fixture.h"
int main(int argc, char **argv)
{
    if (argc != 6)
        return 2;
    MM::Preview first, second;
    MM::Error error;
    AdmissionTrace trace("MM_PREVIEW_SESSION_SNAPSHOT");
    if (!trace.file)
        return 1;
    const auto result = [&](bool actual, bool expected, const MM::Preview &p) {
        if (actual != expected)
            std::fprintf(stderr, "Session result: %s\n", error.message.c_str());
        return actual == expected && trace.Error(actual, error, p);
    };
    MM::PreviewView view;
    view.width = view.height = 64;
    view.stableOrbit = true;
    MM::PreviewImage image, before;
    const auto render = [&] { return result(first.Render(view, image, error), true, first) && trace.Image(image); };
    const auto sources = [&] {
        return result(first.AddContent(1, argv[4], error), true, first) &&
               result(first.AddContent(1, argv[3], error), true, first) &&
               result(first.AddContent(1, argv[5], error), true, first);
    };
    if (!result(first.AddContent(1, argv[3], error), false, first) ||
        !result(first.OpenEmpty("missing-preview-resources.chk", error), false, first) ||
        !result(first.OpenEmpty(argv[1], error), true, first) ||
        !result(first.Select({0x544d504c, 0x2010}, error), false, first) ||
        !result(first.AddContent(0, argv[3], error), false, first) ||
        !result(first.AddContent(-1, argv[3], error), false, first) ||
        !result(first.AddContent(1, "missing-preview-content.3cn", error), false, first) ||
        !result(second.OpenEmpty(argv[1], error), false, second) ||
        !result(first.Open(argv[3], argv[1], error), true, first) ||
        !result(first.Select({0x544d504c, 0x2010}, error), true, first) || !render())
        return 1;
    before = image;
    bool prepared = false;
    if (first.OpenPrepared(argv[2], argv[1], error, true, &prepared,
            [](void *p, MMArchiveReader *reader, MM::Error &failure) {
                *static_cast<bool *>(p) = reader != nullptr;
                failure.message = "Preparation rejected the movie.";
                return false;
            }) || !prepared || error.message != "Preparation rejected the movie." ||
        !first.Render(view, image, error) || image.rgba != before.rgba)
        return 1;
    const auto prepare = [](void *, MMArchiveReader *, MM::Error &) -> bool { throw std::bad_alloc(); };
    if (first.OpenPrepared("missing-preview-movie.3mm", argv[1], error, true, nullptr, prepare) ||
        error.code != MM::ErrorCode::open_failed)
        return 1;
    try
    {
        first.OpenPrepared(argv[2], argv[1], error, true, nullptr, prepare);
        return 1;
    }
    catch (const std::bad_alloc &)
    {
        if (!first.Render(view, image, error) || image.rgba != before.rgba)
            return 1;
    }
    MM::Preview candidate;
    const auto *placeholder = &candidate.Info();
    struct Admission
    {
        MM::Preview &preview;
        char **assets;
        bool ready = false;
        bool accept = false;
        const MM::PreviewInfo *info = nullptr;
    } staged{candidate, argv + 3};
    const auto admit = [](void *p, MM::Error &failure) {
        auto &staged = *static_cast<Admission *>(p);
        staged.ready = staged.preview.AddContent(1, staged.assets[1], failure) &&
                       staged.preview.AddContent(1, staged.assets[0], failure) &&
                       staged.preview.AddContent(1, staged.assets[2], failure) &&
                       staged.preview.Select({0x5343454e, 0}, failure);
        if (staged.ready && !staged.accept)
            failure.message = "Rejected after mounting and selecting the candidate.";
        if (staged.ready && staged.accept)
            staged.info = &staged.preview.Info();
        return staged.ready && staged.accept;
    };
    if (first.OpenStaged(argv[2], argv[1], error, true, &staged, nullptr, candidate, admit) ||
        !staged.ready || &candidate.Info() != placeholder ||
        error.message != "Rejected after mounting and selecting the candidate." ||
        !first.Render(view, image, error) || image.rgba != before.rgba)
    {
        std::fprintf(stderr, "Staged scene rollback failed: %s\n", error.message.c_str());
        return 1;
    }
    if (!result(first.Open(argv[3], "missing-preview-resources.chk", error), false, first) || !render() ||
        image.rgba != before.rgba)
        return 1;
    MM::Archive rejected;
    if (!rejected.OpenForPreview(argv[2], error) ||
        first.Open(std::move(rejected), "missing-preview-resources.chk", error) ||
        rejected.Reader() || !rejected.Path().empty() || !rejected.Chunks().empty() ||
        !first.Render(view, image, error) || image.rgba != before.rgba)
        return 1;
    MM::Archive unopened, wireMovie;
    MM::MovieDirectory directory;
    if (!result(first.Open(std::move(unopened), argv[1], error), false, first) || !render() ||
        image.rgba != before.rgba || !result(second.OpenEmpty("missing-preview-resources.chk", error), false, second) ||
        !wireMovie.OpenForPreview(argv[2], error) || !wireMovie.ReadMovieDirectory(directory, error) ||
        directory.hasRoot || !result(first.Open(std::move(wireMovie), argv[1], error), true, first) ||
        wireMovie.Reader() || !wireMovie.Path().empty() || !wireMovie.Chunks().empty() ||
        !result(first.Select({0x5343454e, 0}, error), false, first) ||
        !result(first.AddContent(2, argv[3], error), true, first) || !sources() ||
        !result(first.AddContent(1, argv[3], error), true, first) ||
        !result(first.AddContent(1, "missing-preview-content.3cn", error), false, first) ||
        !result(first.Select({0x5343454e, 0}, error), true, first) || !render())
        return 1;
    MM::Archive movie;
    if (!movie.OpenForPreview(argv[2], error) || !result(first.Open(std::move(movie), argv[1], error, true), true, first) ||
        !result(first.Select({0x5343454e, 0}, error), false, first) || !sources() ||
        !result(first.Select({0x5343454e, 0}, error), true, first) || !render())
        return 1;
    first.ClearScene();
    if (!result(first.Render(view, image, error), false, first))
        return 1;
    first.Close();
    if (!result(second.OpenEmpty(argv[1], error), true, second) ||
        !result(first.OpenEmpty(argv[1], error), false, first))
        return 1;
    second.Close();
    if (!result(first.OpenEmpty(argv[1], error), true, first) ||
        !result(first.AddContent(1, argv[3], error), true, first))
        return 1;
    if (!trace.Finish("session", 89578, 0x34267E40U))
        return 1;
    staged.accept = true;
    if (!first.OpenStaged(argv[2], argv[1], error, true, &staged, nullptr, candidate, admit) ||
        &candidate.Info() != placeholder || &first.Info() != staged.info || !first.Info().actors ||
        !first.Render(view, image, error) || !image.coveredPixels)
    {
        std::fprintf(stderr, "Staged scene publication failed: %s\n", error.message.c_str());
        return 1;
    }
    first.Close();
    MM::Preview stored(true);
    const MM::Id scene{MM_SCENE_CHUNK, 0};
    const MMMovieSceneJournal journal{};
    MMMovieSceneJournal emptyOrder{};
    emptyOrder.order.ready = 1;
    if (!stored.Open(argv[2], argv[1], error) ||
        !stored.AddContent(1, argv[4], error) || !stored.AddContent(1, argv[3], error) ||
        !stored.AddContent(1, argv[5], error) || !stored.Select(scene, error) || !stored.Info().actors ||
        !stored.SelectMovieScene(scene.number, journal, nullptr, error, true) || !stored.Info().actors ||
        stored.SelectMovieScene(scene.number, emptyOrder, nullptr, error) || error.code != MM::ErrorCode::decode_failed ||
        !stored.Select(scene, error) || !stored.Info().actors)
    {
        std::fprintf(stderr, "Switching between stored movie and asset previews failed: %s\n", error.message.c_str());
        return 1;
    }
    stored.Close();
    const auto utf8Scene = std::string(argv[2]) + "-\xe6\xbc\xa2";
    const auto utf8Background = utf8Scene + ".3cn";
    std::int32_t source;
    std::string mounted;
    if (!first.Open(utf8Scene, utf8Scene + ".chk", error) || !first.AddContent(1, utf8Background, error) ||
        !first.AddContent(1, argv[3], error) || !first.AddContent(1, argv[5], error) ||
        !first.ContentArchive(0, source, mounted) || source != 1 || mounted != utf8Background ||
        !first.Select(scene, error) || !first.Render(view, before, error) || !before.coveredPixels ||
        first.Open(utf8Scene, utf8Scene + ".missing", error) || error.code != MM::ErrorCode::open_failed ||
        !first.Render(view, image, error) || image.rgba != before.rgba)
    {
        std::fprintf(stderr, "Live-aware UTF-8 Preview or failed replacement failed: %s\n", error.message.c_str());
        return 1;
    }
    std::puts(
        "Preview session: replacement isolation, source ordering/duplicates, runtime ownership and restart passed.");
    return 0;
}
