/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "embedded_midi.h"
#include "compressed_audio_licenses.h"
#include <string.h>

#ifdef STUDIO_BUNDLED_MIDI
#include "studio_midi_licenses.h"
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
extern const unsigned char StudioSoundFontStart[];
#endif
#endif

#define NOTICE(path, data) {path, sizeof(path) - 1, data, sizeof(data) - 1}
static const MMIsoCacheSupplement notices[] = {
#ifdef STUDIO_BUNDLED_MIDI
    NOTICE("licenses/generaluser-gs-LICENSE.txt", StudioMIDIBankLicense),
    NOTICE("licenses/tinysoundfont-LICENSE.txt", StudioMIDICodeLicense),
    NOTICE("licenses/tinysoundfont-PATCHES.md", StudioMIDIPatches),
#endif
    NOTICE("licenses/audio-codecs-LICENSE.txt", CompressedAudioLicenses)
};
#undef NOTICE

enum { NoticeCount = sizeof(notices) / sizeof(notices[0]) };
typedef char StudioIsoAssetCapacityCheck[NoticeCount + 1 <= STUDIO_ISO_ASSET_CAPACITY ? 1 : -1];

size_t studio_bundled_iso_assets(MMIsoCacheSupplement *files)
{
    size_t count = 0;
#ifdef STUDIO_BUNDLED_MIDI
    static const char name[] = "assets/GeneralUserGS.sf2";
#ifdef _WIN32
    HMODULE module = GetModuleHandleW(NULL);
    HRSRC resource = FindResourceW(module, MAKEINTRESOURCEW(30001), MAKEINTRESOURCEW(10));
    const unsigned char *bank = resource ? LockResource(LoadResource(module, resource)) : NULL;
    const size_t bytes = resource ? SizeofResource(module, resource) : 0;
#else
    const unsigned char *bank = StudioSoundFontStart;
    const size_t bytes = STUDIO_MIDI_BANK_BYTES;
#endif
    if (!bank || !bytes)
        return 0;
    files[0].name = name;
    files[0].name_length = sizeof(name) - 1;
    files[0].data = bank;
    files[0].bytes = bytes;
    count = 1;
#endif
    memcpy(files + count, notices, sizeof(notices));
    return count + NoticeCount;
}
