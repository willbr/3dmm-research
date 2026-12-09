/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */
#ifndef PICTURE_DATA_H
#define PICTURE_DATA_H
#include "kauai_core.h"
#include "mm/picture_data.h"

// Stored native picture envelope: four signed 32-bit bounds and a 32-bit
// total byte count, followed by opaque native bytes. Windows META uses little
// endian; historical Mac PICT uses big endian. No GDI decoding takes place.
class PictureData
{
    MMPictureData _record{};

  public:
    static constexpr LegacyLong HeaderBytes = MM_PICTURE_HEADER_BYTES;
    PictureData() = default;
    ~PictureData()
    {
        mm_picture_data_clear(&_record);
    }
    PictureData(const PictureData &) = delete;
    PictureData &operator=(const PictureData &) = delete;
    void Swap(PictureData &other);
    bool FRead(PDataBlock block, bool bigEndian = false);
    bool FInit(const RC &bounds, const void *payload, LegacyLong count, bool bigEndian = false);
    bool FCapture(const RC &bounds, void *native, MMPictureReadBits);
    bool FWrite(PDataBlock block) const;
    LegacyLong CbOnFile() const
    {
        return _record.length;
    }
    RC Bounds() const
    {
        const auto &bounds = _record.bounds;
        return RC(bounds.left, bounds.top, bounds.right, bounds.bottom);
    }
    const byte *Payload() const
    {
        return _record.handle ? static_cast<const byte *>(QvFromHq(_record.handle)) + HeaderBytes : pvNil;
    }
    LegacyLong PayloadBytes() const
    {
        return _record.length ? _record.length - HeaderBytes : 0;
    }
};
#endif
