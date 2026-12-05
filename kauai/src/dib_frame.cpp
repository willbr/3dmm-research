/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "dib_frame.h"

namespace KauaiPixels
{
bool DibFrameBytes(const void *header, std::size_t available, std::size_t &requiredBytes)
{
    MMDibInfo info;
    if (!mm_dib_info(header, available, &info))
        return false;
    requiredBytes = info.bytes;
    return true;
}

bool DibFrame::Read(const void *data, std::size_t bytes)
{
    return mm_dib_frame_read(&storage, data, bytes) != 0;
}
} // namespace KauaiPixels
