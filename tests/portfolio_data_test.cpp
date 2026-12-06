/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "portfolio_data.h"
#include "mm/portfolio.h"
#if defined(_WINDOWS_) || defined(_INC_WINDOWS)
#error Portfolio data tests must run without the Windows SDK
#endif
ASSERTNAME
void WarnProc(schar *, LegacyLong, schar *)
{
}
bool FAssertProc(schar *file, LegacyLong line, schar *message, void *, LegacyLong)
{
    std::fprintf(stderr, "%s:%" LEGACY_PRId ": %s\n", file, line, message);
    std::exit(1);
}
static void Check(bool value, int line)
{
    if (!value)
    {
        std::fprintf(stderr, "Portfolio data check failed at %d\n", line);
        std::exit(1);
    }
}
#define CHECK(value) Check(value, __LINE__)

struct DialogTrace
{
    int prepare = 1;
    int choose = 1;
    int active = 0;
    int remembered = 0;
    MMPortfolioDialog dialog{};
    std::vector<MMPortfolioDialogEffect> effects;

    static int Effect(void *context, MMPortfolioDialogEffect effect, const MMPortfolioDialog *dialog, int value)
    {
        auto &trace = *static_cast<DialogTrace *>(context);
        trace.effects.push_back(effect);
        switch (effect)
        {
        case MM_PORTFOLIO_PREPARE:
            trace.dialog = *dialog;
            return trace.prepare;
        case MM_PORTFOLIO_SET_ACTIVE:
            CHECK(trace.active != value);
            trace.active = value;
            break;
        case MM_PORTFOLIO_CHOOSE:
            CHECK(trace.active);
            return trace.choose;
        case MM_PORTFOLIO_STOP_DIALOG_SOUNDS:
            CHECK(trace.active);
            break;
        case MM_PORTFOLIO_CLOSED:
        case MM_PORTFOLIO_RESULT:
            CHECK(!trace.active && value == (trace.choose > 0));
            break;
        case MM_PORTFOLIO_REMEMBER:
            CHECK(!trace.active && trace.choose > 0);
            ++trace.remembered;
            break;
        default: break;
        }
        return 1;
    }
};

static void CheckDialogDispatch()
{
    const MMPortfolioOpenDialogs profiles{
        {11, 21, 31, MM_PORTFOLIO_PREVIEW_MOVIE, 41, 1, 0},
        {12, 22, 32, MM_PORTFOLIO_PREVIEW_MOVIE | MM_PORTFOLIO_PREVIEW_SOUND, 42, 1, 0},
        {12, 22, 33, MM_PORTFOLIO_PREVIEW_MOVIE | MM_PORTFOLIO_PREVIEW_SOUND, 42, 1, 0},
        {13, 23, 34, MM_PORTFOLIO_PREVIEW_BITMAP, 0xffffffffu, 1, 0}
    };
    const std::vector<MMPortfolioDialogEffect> modal{
        MM_PORTFOLIO_PREPARE, MM_PORTFOLIO_STOP_MOVIE_SOUNDS, MM_PORTFOLIO_ENSURE_INTERACTIVE,
        MM_PORTFOLIO_SET_ACTIVE, MM_PORTFOLIO_CHOOSE, MM_PORTFOLIO_STOP_DIALOG_SOUNDS, MM_PORTFOLIO_SET_ACTIVE
    };
    auto reported = modal;
    reported.push_back(MM_PORTFOLIO_CLOSED);
    reported.push_back(MM_PORTFOLIO_RESULT);
    auto remembered = reported;
    remembered.push_back(MM_PORTFOLIO_REMEMBER);

    DialogTrace trace;
    const MMPortfolioDialogServices services{&trace, DialogTrace::Effect};
    CHECK(mm_portfolio_open_command(MM_PORTFOLIO_OPEN_MOVIE, 0, 1, &profiles, &services) == 1);
    CHECK(trace.effects == remembered && trace.remembered == 1);
    CHECK(trace.dialog.title == 11 && trace.dialog.filter_label == 21 && trace.dialog.filter_pattern == 31 &&
          trace.dialog.sound == 41 && trace.dialog.open && trace.dialog.users_directory);

    trace = {};
    trace.choose = 0;
    CHECK(mm_portfolio_open_command(MM_PORTFOLIO_OPEN_SOUND, 1, 0, &profiles, &services) == 1);
    CHECK(trace.effects == reported && trace.remembered == 0);
    CHECK(trace.dialog.filter_pattern == 32 && !trace.dialog.users_directory &&
          trace.dialog.previews == (MM_PORTFOLIO_PREVIEW_MOVIE | MM_PORTFOLIO_PREVIEW_SOUND));

    trace = {};
    trace.choose = -7;
    CHECK(mm_portfolio_open_command(MM_PORTFOLIO_OPEN_SOUND, 0, 0, &profiles, &services) == -7);
    CHECK(trace.effects == modal && !trace.active && trace.remembered == 0);
    CHECK(trace.dialog.filter_pattern == 33);

    trace = {};
    trace.prepare = 0;
    CHECK(mm_portfolio_open_command(MM_PORTFOLIO_OPEN_TEXTURE, 0, 0, &profiles, &services) == 1);
    CHECK((trace.effects == std::vector<MMPortfolioDialogEffect>{MM_PORTFOLIO_PREPARE}));
    CHECK(trace.dialog.previews == MM_PORTFOLIO_PREVIEW_BITMAP && trace.dialog.sound == 0xffffffffu);
    trace.effects.clear();
    CHECK(mm_portfolio_open_command(47, 0, 0, &profiles, &services) == 0 && trace.effects.empty());

    const MMPortfolioDialog save{14, 21, 31, MM_PORTFOLIO_PREVIEW_MOVIE, 43, 0, 0};
    trace = {};
    CHECK(mm_portfolio_choose_dialog(&save, &services) == 1);
    CHECK(trace.effects == reported && !trace.dialog.open && trace.remembered == 0);
    trace = {};
    trace.choose = 0;
    CHECK(mm_portfolio_choose_dialog(&save, &services) == 0 && trace.effects == reported);
}

static void CheckPixels(PMaskedBitmapMBMP bitmap, const byte *expected)
{
    CHECK(bitmap != nullptr);
    RC bounds;
    GetMaskedBitmapBounds(bitmap, &bounds);
    CHECK(bounds.Dxp() == 3 && bounds.Dyp() == 2);
    byte decoded[8] = {};
    DrawMaskedBitmap(bitmap, decoded, 4, 2, -bounds.xpLeft, -bounds.ypTop);
    CHECK(std::memcmp(decoded, expected, 8) == 0);
    ReleaseMaskedBitmap(&bitmap);
}
int main(int argc, char **argv)
{
    if (argc != 2)
        return 2;
    CheckDialogDispatch();
    String base;
    base.SetSzs(argv[1]);
    String path = base;
    CHECK(path.FAppendSz(PszLit(".3mm")));
    Filename movie;
    CHECK(movie.FBuildFromPath(&path));
    auto file = ChunkyFile::PcflCreate(&movie, fcflWriteEnable);
    CHECK(file);
    ChunkNumber movieNumber, sceneNumber, thumbNumber;
    DataBlock block;
    CHECK(file->FAdd(0, 'MVIE', &movieNumber));
    CHECK(file->FAddChild('MVIE', movieNumber, 0, 0, 'SCEN', &sceneNumber));
    byte pixels[8] = {1, 2, 3, 0, 4, 0, 6, 0};
    RC bounds(0, 0, 3, 2);
    auto bitmap = NewMaskedBitmap(pixels, 4, 2, &bounds, 1, 1, 0);
    CHECK(bitmap);
    CHECK(file->FAddChild('SCEN', sceneNumber, 0, MaskedBitmapSize(bitmap), 'THUM', &thumbNumber, &block));
    CHECK(WriteMaskedBitmap(bitmap, &block) && file->FSave('SOC '));
    block.Free();
    ReleaseMaskedBitmap(&bitmap);
    ReleasePpo(&file);
    PushErc(ercFniDelete); // An unrelated queued error must survive probing.
    const auto previous = vpers;
    const auto errorCount = vpers->Cerc();
    CheckPixels(StudioPortfolio::LoadPreview(&movie, fpfPortPrevMovie), pixels);
    CheckPixels(StudioPortfolio::LoadPreviewPath(&path, fpfPortPrevMovie | fpfPortPrevTexture), pixels);
    CHECK(!StudioPortfolio::LoadPreview(&movie, fpfPortPrevSound));
    CHECK(!StudioPortfolio::LoadPreview(&movie, fpfNil));
    path = base;
    CHECK(path.FAppendSz(PszLit(".bmp")));
    Filename texture;
    CHECK(texture.FBuildFromPath(&path));
    auto palette = DynamicArray::PglNew(sizeof(Color));
    CHECK(palette);
    for (int i = 0; i < 256; ++i)
    {
        Color color = {static_cast<byte>(i), static_cast<byte>(i), static_cast<byte>(i), 0};
        CHECK(palette->FPush(&color));
    }
    CHECK(FWriteBitmap(&texture, pixels, palette, 3, 2, true));
    ReleasePpo(&palette);
    // Movie probing may fail first; bitmap fallback must still work and leave
    // the caller's error stack and prior errors untouched.
    CheckPixels(StudioPortfolio::LoadPreview(&texture, fpfPortPrevMovie | fpfPortPrevTexture), pixels);
    CHECK(!StudioPortfolio::LoadPreview(&texture, fpfPortPrevMovie));
    path = base;
    CHECK(path.FAppendSz(PszLit(".missing")));
    CHECK(!StudioPortfolio::LoadPreviewPath(&path, fpfPortPrevMovie | fpfPortPrevTexture));
    CHECK(vpers == previous && vpers->Cerc() == errorCount);
    CHECK(vpers->FIn(ercFniDelete));
    CHECK(vpers->FPop());
    String name;
    name.SetSz(PszLit("movie.other"));
    CHECK(StudioPortfolio::AppendSaveExtension(&name, PszLit("3mm"), false));
    CHECK(name.FEqualSz(PszLit("movie.other")));
    CHECK(StudioPortfolio::AppendSaveExtension(&name, PszLit("3mm"), true));
    CHECK(name.FEqualSz(PszLit("movie.other.3mm")));
    StudioPortfolio::RemoveSaveExtension(&name);
    CHECK(name.FEqualSz(PszLit("movie.other")));
    name.SetSz(PszLit("movie"));
    StudioPortfolio::RemoveSaveExtension(&name);
    CHECK(name.FEqualSz(PszLit("movie")));
    achar longName[kcchMaxStn];
    for (auto &unit : longName)
        unit = ChLit('x');
    name.SetRgch(longName, kcchMaxStn);
    String unchanged = name;
    CHECK(!StudioPortfolio::AppendSaveExtension(&name, PszLit("3mm"), true));
    CHECK(name.FEqual(&unchanged));

    unsigned short wide[257] = {};
    unsigned short stem[252];
    for (auto &unit : stem)
        unit = 0x03c0;
    const unsigned short extension[] = {'3', 'm', 'm'};
    const MMStringValue wideName = {wide, sizeof(*wide)};
    mm_string_value_set(&wideName, stem, 252);
    CHECK(!mm_portfolio_append_extension(&wideName, extension, 3));
    CHECK(mm_string_value_equal(&wideName, stem, 252));
    mm_string_value_set(&wideName, stem, 251);
    CHECK(mm_portfolio_append_extension(&wideName, extension, 3));
    CHECK(wide[0] == 255 && wide[252] == '.' && wide[253] == '3' && wide[255] == 'm' && wide[256] == 0);
    mm_portfolio_remove_extension(&wideName);
    CHECK(mm_string_value_equal(&wideName, stem, 251));

    CHECK(movie.FDelete() && texture.FDelete());
    std::puts("Portfolio data: dialog dispatch, movie thumbnail pixels, BMP fallback, quiet failures, legacy save suffixes and "
              "transactional overflow passed without UI/SDK services.");
}
