/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "video_stream_host.h"
#include "mm/native_avi_stream.h"
#include "mm/wide.h"
#include <new>
#include "frame.h"
ASSERTNAME
namespace KauaiVideo
{
namespace
{
const MMNativeAviServices services{
    nullptr,
    [](void *source) -> void * {
        String path;
        static_cast<Filename *>(source)->GetStnPath(&path);
        PAVIFILE file = nullptr;
        return AVIFileOpen(&file, path.Psz(), OF_READ | OF_SHARE_DENY_WRITE, nullptr) == 0 ? file : nullptr;
    },
    [](void *file) -> void * {
        PAVISTREAM stream = nullptr;
        return AVIFileGetStream(static_cast<PAVIFILE>(file), &stream, streamtypeVIDEO, 0) == 0 ? stream : nullptr;
    },
    [](void *stream) -> void * { return AVIStreamGetFrameOpen(static_cast<PAVISTREAM>(stream), nullptr); },
    [](void *file, MMI32 *width, MMI32 *height) -> int {
        AVIFILEINFO description;
        if (AVIFileInfo(static_cast<PAVIFILE>(file), &description, sizeof(description)) != 0)
            return 0;
        *width = mm_signed_word(description.dwWidth);
        *height = mm_signed_word(description.dwHeight);
        return 1;
    },
    [](void *stream) -> MMI32 { return AVIStreamLength(static_cast<PAVISTREAM>(stream)); },
    [](void *stream) -> MMI32 { return AVIStreamStart(static_cast<PAVISTREAM>(stream)); },
    [](void *) -> void * { return DrawDibOpen(); },
    [](void *drawing) { DrawDibClose(static_cast<HDRAWDIB>(drawing)); },
    [](void *decoder) { AVIStreamGetFrameClose(static_cast<PGETFRAME>(decoder)); },
    [](void *stream) { AVIStreamRelease(static_cast<PAVISTREAM>(stream)); },
    [](void *file) { AVIFileRelease(static_cast<PAVIFILE>(file)); },
    [](void *stream, MMI32 sample) -> MMI32 { return AVIStreamSampleToTime(static_cast<PAVISTREAM>(stream), sample); },
    [](void *stream, MMI32 time) -> MMI32 { return AVIStreamTimeToSample(static_cast<PAVISTREAM>(stream), time); },
    [](void *decoder, MMI32 sample) { return AVIStreamGetFrame(static_cast<PGETFRAME>(decoder), sample); }};

class AviStreamHost final : public StreamHost
{
    MMNativeAviStream avi{};

  public:
    AviStreamHost()
    {
        AVIFileInit();
    }
    ~AviStreamHost() override
    {
        mm_native_avi_close(&avi, &services);
        AVIFileExit();
    }
    bool Open(Filename *filename) override
    {
        return mm_native_avi_open(&avi, &services, filename) != 0;
    }
    StreamInfo Info() const override
    {
        return {avi.frames, avi.width, avi.height};
    }
    LegacyLong TimeForFrame(LegacyLong frame) override
    {
        return mm_native_avi_time_for_frame(&avi, &services, frame);
    }
    LegacyLong FrameForTime(LegacyUlong milliseconds) override
    {
        return mm_native_avi_frame_for_time(&avi, &services, milliseconds);
    }
    bool DrawFrame(LegacyLong frame, GraphicsEnvironment *environment, RC *rectangle) override
    {
        if (!environment || !rectangle)
            return false;
        auto pixels = static_cast<BITMAPINFOHEADER *>(mm_native_avi_frame(&avi, &services, frame));
        if (!pixels)
            return false;
        environment->DrawDib(static_cast<HDRAWDIB>(avi.drawing), pixels, rectangle);
        return true;
    }
};
} // namespace
StreamHost *NewStreamHost()
{
    return new (std::nothrow) AviStreamHost;
}
} // namespace KauaiVideo
