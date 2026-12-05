/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "palette_state.h"
#include <cstdio>
#include <cstring>
#include "frame.h"
#undef size
ASSERTNAME
void FrameMain(void)
{
}

static bool NativePaletteSelection()
{
    MMGdiPalette palette{};
    if (!mm_gdi_palette_ensure_identity(&palette, nullptr))
        return false;
    const auto identity = static_cast<HPALETTE>(palette.identity);
    PALETTEENTRY entries[256];
    if (GetPaletteEntries(identity, 0, 256, entries) != 256)
        return false;
    for (unsigned i = 0; i < 256; ++i)
        if (entries[i].peRed != i || entries[i].peGreen || entries[i].peBlue || entries[i].peFlags != PC_EXPLICIT)
            return false;

    unsigned char colours[1024]{};
    colours[17 * 4] = 21;
    colours[17 * 4 + 1] = 43;
    colours[17 * 4 + 2] = 65;
    palette.logical = identity;
    palette.device_indexed = 1;
    palette.generation = 1;
    MMGdiPaletteTarget unavailable{};
    MMGdiPortPalette port{};
    const auto indexed = static_cast<MMU32>(AbstractColor(byte(17)).LwGet());
    const auto rgb = static_cast<MMU32>(AbstractColor(65, 43, 21).LwGet());
    if (mm_gdi_palette_colour(&palette, &port, colours, 256, indexed) != PALETTEINDEX(17) ||
        mm_gdi_palette_reference(&palette, &port, colours, 256, indexed) != 1 ||
        mm_gdi_palette_colour(&palette, &port, colours, 256, rgb) != PALETTERGB(65, 43, 21) ||
        mm_gdi_palette_reference(&palette, &port, colours, 256, rgb) != 2)
        return false;
    mm_gdi_palette_sync(&port, &unavailable, &palette, colours, 256);
    if (!port.map_indices || mm_gdi_palette_colour(&palette, &port, colours, 256, indexed) != RGB(65, 43, 21) ||
        mm_gdi_palette_reference(&palette, &port, colours, 256, indexed) != 0 ||
        mm_gdi_palette_colour(&palette, &port, colours, 17, indexed) != PALETTEINDEX(17) ||
        mm_gdi_palette_reference(&palette, &port, colours, 256, MM_PIXEL_LOGICAL_CLEAR) != 0 ||
        mm_gdi_palette_reference(&palette, &port, colours, 256, MM_PIXEL_LOGICAL_INVERT) != 0)
        return false;

    unsigned char cpuTable[64]{}, privateTable[64]{};
    privateTable[0] = 123;
    MMGdiPaletteTarget cpu{nullptr, 4, 1, 0, cpuTable};
    mm_gdi_palette_private(&port, &cpu, &palette, privateTable, 16);
    ++palette.generation;
    mm_gdi_palette_sync(&port, &cpu, &palette, colours, 256);
    if (!port.private_table || cpuTable[0] != 123)
        return false;
    mm_gdi_palette_private(&port, &cpu, &palette, nullptr, 0);
    mm_gdi_palette_sync(&port, &cpu, &palette, colours, 256);
    return !port.private_table && !std::memcmp(cpuTable, colours, sizeof(cpuTable)) && DeleteObject(identity);
}

int main()
{
#ifndef KAUAI_SDL3
    vwig.hdcApp = GetDC(nullptr);
    if (!vwig.hdcApp || (GetDeviceCaps(vwig.hdcApp, RASTERCAPS) & RC_PALETTE))
        return 1; // This oracle compares the original truecolor-display policy.
#endif
    if (!NativePaletteSelection())
        return 1;
    auto requested = DynamicArray::PglNew(sizeof(Color), 300);
    if (!requested)
        return 1;
    KauaiPixels::PaletteState portable;
    Color input[300];
    int cases = 0;
    for (unsigned flags = 0; flags < 8; ++flags)
    {
        // Seed every entry before testing retained/reserved slots.
        if (!requested->FSetIvMac(256))
            return 1;
        for (int i = 0; i < 300; ++i)
        {
            input[i] = {static_cast<byte>(i * 17), static_cast<byte>(i * 37), static_cast<byte>(i * 73), 123};
            if (i < 256)
                requested->Put(i, &input[i]);
        }
        portable.Set(input, 256, KauaiPixels::paletteIdentity);
        GraphicsPort::SetActiveColors(requested, fpalIdentity);
        for (int iteration = 0; iteration <= 300; ++iteration)
        {
            const int count = (iteration * 97) % 301;
            if (!requested->FSetIvMac(count))
                return 1;
            for (int i = 0; i < count; ++i)
            {
                input[i] = {static_cast<byte>(i * 17 + iteration), static_cast<byte>(i * 37 + flags),
                            static_cast<byte>(i * 73 + iteration), 231};
                requested->Put(i, &input[i]);
            }
            portable.Set(input, count, flags);
            GraphicsPort::SetActiveColors((!count && (flags & 1)) ? nullptr : requested, flags);
            auto observed = GraphicsPort::PglclrGetPalette();
            if (!observed || observed->IvMac() != static_cast<long>(portable.Count()) ||
                (portable.Count() &&
                 std::memcmp(observed->QvGet(0), portable.Colors(), portable.Count() * sizeof(Color))))
            {
                std::fprintf(stderr, "Palette mismatch: flags=%u input=%d case=%d\n", flags, count, cases);
                return 1;
            }
            ReleasePpo(&observed);
            ++cases;
        }
    }
    ReleasePpo(&requested);
#ifndef KAUAI_SDL3
    ReleaseDC(nullptr, vwig.hdcApp);
    vwig.hdcApp = nullptr;
#else
    if (vwig.hdcApp)
        return 1;
#endif
    std::printf(
        "Palette adapter: %d sequential palette updates matched, covering all flags and input lengths 0..300.\n",
        cases);
}
