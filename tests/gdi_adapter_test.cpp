/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "graphics_gdi_fill.h"
#include "graphics_gdi_shape.h"
#include "handle_services.h"
#include "picture_gdi.h"
#include "frame.h"
#undef size
ASSERTNAME
void FrameMain(void)
{
}

#ifdef DEBUG
class GdiAdapterTestApp : public ApplicationBase
{
  public:
    void WarnProcApp(PSZS file, long line, PSZS message) override
    {
        std::fprintf(stderr, "%s:%ld: %s\n", file, line, message);
    }

    bool FAssertProcApp(PSZS file, long line, PSZS message, void *, long) override
    {
        WarnProcApp(file, line, message);
        std::exit(1);
    }
};
#endif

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

static void CheckNativeBrushes()
{
    const auto dc = CreateCompatibleDC(nullptr);
    const auto original = CreateSolidBrush(RGB(30, 60, 90));
    const auto white = GetStockObject(WHITE_BRUSH);
    Check(dc && original && SelectObject(dc, original));
    auto port = GraphicsPort::PgptNew(dc);
    LOGBRUSH brush;
    Check(port && GetCurrentObject(dc, OBJ_BRUSH) == white && GetObjectW(original, sizeof(brush), &brush));

    SystemRectangle rectangle{0, 0, 8, 8};
    GraphicsDrawingData drawing{};
    drawing.acrFore = kacrRed;
    port->DrawRcs(&rectangle, &drawing);
    const auto solid = GetCurrentObject(dc, OBJ_BRUSH);
    Check(solid && solid != original && solid != white && GetObjectW(solid, sizeof(brush), &brush) &&
          brush.lbStyle == BS_SOLID && (brush.lbColor & 0x00FFFFFF) == RGB(255, 0, 0));
    port->DrawRcs(&rectangle, &drawing);
    Check(GetCurrentObject(dc, OBJ_BRUSH) == solid);

    drawing.grfgdd = fgddPattern;
    drawing.acrBack = kacrBlue;
    drawing.apt = {{0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55}};
    port->DrawRcs(&rectangle, &drawing);
    const auto pattern = GetCurrentObject(dc, OBJ_BRUSH);
    Check(pattern && pattern != solid && pattern != white && GetObjectW(pattern, sizeof(brush), &brush) &&
          brush.lbStyle == BS_PATTERN);
    port->DrawRcs(&rectangle, &drawing);
    Check(GetCurrentObject(dc, OBJ_BRUSH) == pattern);

    drawing.grfgdd = fgddFill;
    drawing.acrFore = kacrInvert;
    port->DrawRcs(&rectangle, &drawing);
    Check(GetCurrentObject(dc, OBJ_BRUSH) == white);
    drawing.acrFore = kacrGreen;
    port->DrawRcs(&rectangle, &drawing);
    Check(GetCurrentObject(dc, OBJ_BRUSH) != white);
    ReleasePpo(&port);
    Check(GetCurrentObject(dc, OBJ_BRUSH) == original);

    port = GraphicsPort::PgptNew(dc);
    Check(port && GetCurrentObject(dc, OBJ_BRUSH) == white);
    port->DrawRcs(&rectangle, &drawing);
    const auto replacement = GetStockObject(BLACK_BRUSH);
    Check(replacement && SelectObject(dc, replacement));
    ReleasePpo(&port);
    Check(GetCurrentObject(dc, OBJ_BRUSH) == replacement && DeleteObject(original) && DeleteDC(dc));
    std::puts("Native brushes reused matching selections and restored the borrowed DC's brush.");
}

static void CheckBorrowedPen()
{
    const auto dc = CreateCompatibleDC(nullptr);
    const auto original = CreatePen(PS_SOLID, 3, RGB(30, 50, 70));
    const auto replacement = CreatePen(PS_SOLID, 2, RGB(70, 50, 30));
    Check(dc && original && replacement);
    const auto stock = SelectObject(dc, original);
    Check(stock && stock != HGDI_ERROR);

    auto port = GraphicsPort::PgptNew(dc);
    Check(port && GetCurrentObject(dc, OBJ_PEN) == GetStockObject(NULL_PEN));
    LOGPEN pen;
    Check(GetObjectW(original, sizeof(pen), &pen) && pen.lopnWidth.x == 3);
    ReleasePpo(&port);
    Check(GetCurrentObject(dc, OBJ_PEN) == original);

    port = GraphicsPort::PgptNew(dc);
    Check(port && SelectObject(dc, replacement) == GetStockObject(NULL_PEN));
    ReleasePpo(&port);
    Check(GetCurrentObject(dc, OBJ_PEN) == replacement && SelectObject(dc, stock) == replacement);
    Check(DeleteObject(original) && DeleteObject(replacement) && DeleteDC(dc));
}

static void CheckNativeFillPasses()
{
    struct FillTrace
    {
        HDC dc;
        std::vector<int> operations;
        COLORREF background;
    } trace{CreateCompatibleDC(nullptr), {}, 0};
    Check(trace.dc);
    MMGdiBrushSelection selection{};
    const MMGdiFillServices services{
        &trace, [](void *, MMU32 colour) { return colour; },
        [](void *, int, int selected) { Check(selected); },
        [](void *context) {
            auto &trace = *static_cast<FillTrace *>(context);
            trace.operations.push_back(GetROP2(trace.dc));
            trace.background = GetBkColor(trace.dc) & 0x00FFFFFF;
        }};
    const auto check = [&](const MMPixelColorBrush &brush, const std::vector<int> &operations) {
        trace.operations.clear();
        mm_gdi_fill(&selection, trace.dc, &brush, &services);
        Check(trace.operations == operations);
    };
    const MMPixelColorInk clear{0, MM_PIXEL_CLEAR}, invert{0, MM_PIXEL_INVERT};
    const MMPixelColorInk red{RGB(255, 0, 0), MM_PIXEL_COLOR}, blue{RGB(0, 0, 255), MM_PIXEL_COLOR};
    MMPixelColorBrush brush{red, blue, {0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55}};
    check(brush, {R2_COPYPEN});
    Check(trace.background == blue.rgb);
    brush.background = invert;
    check(brush, {R2_XORPEN, R2_MERGENOTPEN, R2_MASKPEN});
    Check(trace.background == red.rgb && selection.key.pattern[0] == 0x55 && selection.key.pattern[1] == 0xAA);
    brush.background = clear;
    check(brush, {R2_MERGENOTPEN, R2_MASKPEN});
    Check(trace.background == red.rgb);
    brush.foreground = invert;
    check(brush, {R2_XORPEN});
    brush.foreground = clear;
    check(brush, {});
    brush.background = invert;
    std::memset(brush.pattern, 0, sizeof(brush.pattern));
    check(brush, {R2_XORPEN});
    Check(selection.brush == GetStockObject(WHITE_BRUSH));
    mm_gdi_brush_clear(&selection, trace.dc);
    Check(DeleteDC(trace.dc));
}

static void CheckNativeShapeEdges()
{
    const MMPixelRect rectangle{-3, -2, 13, 14};
    for (const bool oval : {false, true})
    {
        MMGdiShape shape{};
        Check(mm_gdi_shape_rect_oval(&shape, &rectangle, oval, true, 0, 0) == MM_GDI_SHAPE_EMPTY);
        Check(shape.kind == MM_GDI_SHAPE_NONE);

        Check(mm_gdi_shape_rect_oval(&shape, &rectangle, oval, true, 2, 3) == MM_GDI_SHAPE_READY);
        Check(shape.kind == MM_GDI_SHAPE_REGION);
        const auto ring = static_cast<HRGN>(shape.geometry.region);
        RECT bounds;
        Check(GetRgnBox(ring, &bounds) == COMPLEXREGION && bounds.left == -3 && bounds.top == -2 &&
              bounds.right == (oval ? 12 : 13) && bounds.bottom == (oval ? 13 : 14));
        Check(PtInRegion(ring, 5, -1) && !PtInRegion(ring, 5, 6) && !PtInRegion(ring, 13, 6));
        mm_gdi_shape_clear(&shape);

        Check(mm_gdi_shape_rect_oval(&shape, &rectangle, oval, true, 8, 0) == MM_GDI_SHAPE_READY);
        Check(shape.kind == (oval ? MM_GDI_SHAPE_OVAL : MM_GDI_SHAPE_RECTANGLE));
        const auto edges = shape.geometry.rectangle;
        Check(edges.left == -3 && edges.top == -2 && edges.right == 14 && edges.bottom == 15);
        mm_gdi_shape_clear(&shape);
    }
}

static void CheckMetafileReplay()
{
    RC bounds(0, 0, 16, 16);
    auto recording = GraphicsPort::PgptNewPic(&bounds);
    Check(recording);
    SystemRectangle left{0, 0, 8, 16}, right{8, 0, 16, 16};
    GraphicsDrawingData drawing{};
    drawing.acrFore = kacrRed;
    recording->DrawRcs(&left, &drawing);
    drawing.acrFore = kacrBlue;
    recording->DrawRcs(&right, &drawing);
    auto picture = recording->PpicRelease();
    Check(picture);

    MMGdiOffscreen target{};
    const MMPixelRect pixels{0, 0, 16, 16};
    Check(mm_gdi_offscreen_open(&target, nullptr, &pixels, 32, nullptr, 0, nullptr));
    Check(mm_gdi_dib_select(&target.dib, target.dc));
    const auto dc = static_cast<HDC>(target.dc);
    Check(PatBlt(dc, 0, 0, 16, 16, BLACKNESS));
    auto port = GraphicsPort::PgptNew(dc);
    Check(port);
    const auto brush = GetCurrentObject(dc, OBJ_BRUSH);
    const COLORREF ink = RGB(20, 40, 60), background = RGB(60, 40, 20);
    Check(SetTextColor(dc, ink) != CLR_INVALID && SetBkColor(dc, background) != CLR_INVALID);
    Check(SetROP2(dc, R2_XORPEN));

    RC clip(2, 2, 14, 14);
    drawing.prcsClip = &clip;
    SystemRectangle destination{0, 0, 16, 16};
    port->DrawPic(picture, &destination, &drawing);
    RECT actual;
    Check(GetClipBox(dc, &actual) == SIMPLEREGION && actual.left == 2 && actual.top == 2 &&
          actual.right == 14 && actual.bottom == 14);
    Check(GetTextColor(dc) == ink && GetBkColor(dc) == background && GetROP2(dc) == R2_XORPEN &&
          GetCurrentObject(dc, OBJ_BRUSH) == brush);
    Check(SelectClipRgn(dc, nullptr) != ERROR);
    Check(GetPixel(dc, 4, 8) == RGB(255, 0, 0) && GetPixel(dc, 12, 8) == RGB(0, 0, 255));
    Check(GetPixel(dc, 1, 8) == RGB(0, 0, 0) && GetPixel(dc, 14, 8) == RGB(0, 0, 0));
    ReleasePpo(&port);
    mm_gdi_offscreen_close(&target);
    ReleasePpo(&picture);

    recording = GraphicsPort::PgptNewPic(&bounds);
    Check(recording);
    ReleasePpo(&recording);
}

static std::vector<byte> NativeMetafileBits(HENHMETAFILE picture)
{
    const auto size = GetEnhMetaFileBits(picture, 0, nullptr);
    Check(size != 0);
    std::vector<byte> bytes(size);
    Check(GetEnhMetaFileBits(picture, size, bytes.data()) == size);
    return bytes;
}

static void CheckMetafileImport(std::vector<byte> &wire, FileType type, HENHMETAFILE expected)
{
    Filename path;
    Check(path.FGetTemp() && path.FChangeFtg(type));
    auto file = FileObject::PfilCreate(&path);
    Check(file && file->FWriteRgb(wire.data(), static_cast<LegacyLong>(wire.size()), 0));
    ReleasePpo(&file);
    auto registered = path.CoreValue();
    registered.owner = nullptr;
    const auto host = mm_gdi_metafile_import_host(KauaiWorkingFileServices());
    MMPixelRect registeredBounds;
    auto native = static_cast<HENHMETAFILE>(host.open(host.context, &registered, &registeredBounds));
    auto picture = Picture::PpicReadNative(&path);
    if (!expected)
    {
        Check(!native && !picture && path.FDelete());
        return;
    }

    ENHMETAHEADER header;
    Check(picture && GetEnhMetaFileHeader(expected, sizeof(header), &header));
    RC bounds;
    picture->GetRc(&bounds);
    RC points(LwMulDiv(header.rclFrame.left, 72, 2540), LwMulDiv(header.rclFrame.top, 72, 2540),
              LwMulDiv(header.rclFrame.right, 72, 2540), LwMulDiv(header.rclFrame.bottom, 72, 2540));
    const auto expectedBits = NativeMetafileBits(expected);
    Check(bounds == points && NativeMetafileBits(picture->Hpic()) == expectedBits);
    Check(native && NativeMetafileBits(native) == expectedBits && registeredBounds.left == points.xpLeft &&
          registeredBounds.top == points.ypTop && registeredBounds.right == points.xpRight &&
          registeredBounds.bottom == points.ypBottom);
    host.release(native);
    ReleasePpo(&picture);
    Check(path.FDelete());
}

static void CheckNativePictureImport()
{
    RECT frame{-337, -567, 2752, 4477};
    const auto emfRecording = CreateEnhMetaFileA(nullptr, nullptr, &frame, nullptr);
    Check(emfRecording && Rectangle(emfRecording, 0, 0, 10, 20));
    const auto emf = CloseEnhMetaFile(emfRecording);
    Check(emf);
    auto emfBytes = NativeMetafileBits(emf);
    CheckMetafileImport(emfBytes, kftgEnhMeta, emf);
    Check(DeleteEnhMetaFile(emf));

    const auto wmfRecording = CreateMetaFileA(nullptr);
    Check(wmfRecording && Rectangle(wmfRecording, -10, 2, 45, 61));
    const auto wmf = CloseMetaFile(wmfRecording);
    Check(wmf);
    const auto size = GetMetaFileBitsEx(wmf, 0, nullptr);
    Check(size > 18);
    std::vector<byte> wmfBytes(size);
    Check(GetMetaFileBitsEx(wmf, size, wmfBytes.data()) == size && DeleteMetaFile(wmf));
    const auto converted = SetWinMetaFileBits(size, wmfBytes.data(), nullptr, nullptr);
    Check(converted);
    CheckMetafileImport(wmfBytes, kftgMeta, converted);
    std::vector<byte> placeable(22);
    placeable[0] = 0xD7;
    placeable[1] = 0xCD;
    placeable[2] = 0xC6;
    placeable[3] = 0x9A;
    placeable.insert(placeable.end(), wmfBytes.begin(), wmfBytes.end());
    CheckMetafileImport(placeable, kftgMeta, converted);
    Check(DeleteEnhMetaFile(converted));

    wmfBytes[9] |= 0x80;
    CheckMetafileImport(wmfBytes, kftgMeta, nullptr);
    placeable.pop_back();
    CheckMetafileImport(placeable, kftgMeta, nullptr);
}

int main()
{
#ifdef DEBUG
    auto app = NewObj GdiAdapterTestApp;
    Check(app != nullptr);
#endif
    CheckNativeRegions();
    CheckNativeBrushes();
    CheckBorrowedPen();
    CheckNativeFillPasses();
    CheckNativeShapeEdges();
    CheckMetafileReplay();
    CheckNativePictureImport();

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
#ifdef DEBUG
    ReleasePpo(&app);
#endif
    return 0;
}
