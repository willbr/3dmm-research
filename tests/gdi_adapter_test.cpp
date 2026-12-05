/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "frame.h"
ASSERTNAME
void WarnProc(schar *file, LegacyLong line, schar *message)
{
    std::fprintf(stderr, "%s:%" LEGACY_PRId ": %s\n", file, line, message);
}
bool FAssertProc(schar *file, LegacyLong line, schar *message, void *, LegacyLong)
{
    WarnProc(file, line, message);
    std::exit(1);
}
static void CheckAtLine(bool condition, int line)
{
    if (!condition)
    {
        std::fprintf(stderr, "GDI adapter check failed at line %d.\n", line);
        std::exit(1);
    }
}
#define Check(condition) CheckAtLine((condition), __LINE__)

static void CheckNativeRegions()
{
    RC rectangle(0, 0, 10, 20);
    PRegion region = Region::PregnNew(&rectangle);
    Check(region != nullptr);
    RECT bounds;
    auto cached = region->HrgnEnsure();
    Check(GetRgnBox(cached, &bounds) == SIMPLEREGION && bounds.right == 10);
    region->Offset(20000, -30000);
    region->Offset(50000, -40000);
    auto independent = region->HrgnCreate();
    Check(independent && independent != cached && GetRgnBox(independent, &bounds) == SIMPLEREGION &&
          bounds.left == 70000 && bounds.top == -70000);
    Check(DeleteObject(independent));
    Check(region->HrgnEnsure() == cached && GetRgnBox(cached, &bounds) == SIMPLEREGION &&
          bounds.left == 70000 && bounds.top == -70000);
    region->Scale(2, 1, 1, 1);
    Check(GetRgnBox(region->HrgnEnsure(), &bounds) == SIMPLEREGION && bounds.left == 140000 && bounds.right == 140020);
    region->Scale(0, 1, 0, 1);
    Check(GetRgnBox(region->HrgnEnsure(), &bounds) == NULLREGION);

    RC outer(2, 3, 12, 14), hole(5, 7, 10, 11);
    region->SetRc(&outer);
    Check(region->FDiffRc(&hole));
    cached = region->HrgnEnsure();
    struct NativeRectangles
    {
        RGNDATAHEADER header;
        RECT rectangles[4];
    } native{};
    const RECT expected[] = {{2, 3, 12, 7}, {2, 7, 5, 11}, {10, 7, 12, 11}, {2, 11, 12, 14}};
    Check(GetRegionData(cached, sizeof(native), reinterpret_cast<RGNDATA *>(&native)) == sizeof(native) &&
          native.header.nCount == 4 && !std::memcmp(native.rectangles, expected, sizeof(expected)));
    region->SetRc(&outer);
#ifdef DEBUG
    const auto handles = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    vmutxMem.Enter();
    vdmglob.dmaglPv.cactDo = 0;
    vdmglob.dmaglPv.cactFail = 1;
    vmutxMem.Leave();
    Check(!region->HrgnEnsure() && vpers->FIn(ercOomPv));
    Check(GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS) == handles);
    vpers->Flush(ercOomPv);
#endif
    cached = region->HrgnEnsure();
    Check(GetRgnBox(cached, &bounds) == SIMPLEREGION && bounds.left == 2 && bounds.bottom == 14);
    ReleasePpo(&region);
    std::puts("Native regions preserved band order, offset reuse, invalidation and allocation retry.");
}

int main()
{
    CheckNativeRegions();

    RC rectangle(0, 0, 10, 20);
    HDC recording = CreateEnhMetaFileA(nullptr, nullptr, nullptr, nullptr);
    Check(recording != nullptr);
    Check(Rectangle(recording, 0, 0, 10, 20));
    HENHMETAFILE native = CloseEnhMetaFile(recording);
    PPicture picture = Picture::PpicNew(native, &rectangle);
    Check(picture != pvNil);
    PChunkyFile file = ChunkyFile::PcflCreateTemp();
    ChunkNumber first, second;
    DataBlock block, copy;
    Check(file && file->FAdd(picture->CbOnFile(), kctgMeta, &first, &block) && picture->FWrite(&block));
    PPicture loaded = Picture::PpicRead(&block);
    Check(loaded && loaded->CbOnFile() == block.Cb());
    Check(file->FAdd(loaded->CbOnFile(), kctgMeta, &second, &copy) && loaded->FWrite(&copy));
    std::vector<byte> before(block.Cb()), after(copy.Cb());
    Check(block.FReadRgb(before.data(), block.Cb(), 0) && copy.FReadRgb(after.data(), copy.Cb(), 0));
    Check(before == after); // Loading through GDI must not canonicalize stored bytes.
    ReleasePpo(&picture);
    ReleasePpo(&loaded);
    ReleasePpo(&file);
    return 0;
}
