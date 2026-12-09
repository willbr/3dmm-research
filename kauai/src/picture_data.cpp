/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */
#include "picture_data.h"
#include "engine_read_stream.h"
#include "handle_services.h"
#include <utility>
ASSERTNAME

void PictureData::Swap(PictureData &other)
{
    std::swap(_record, other._record);
}

bool PictureData::FRead(PDataBlock block, bool bigEndian)
{
    if (!block->FUnpackData())
        return false;
    const auto input = EngineReadStream::FromBlock(*block);
    return mm_picture_data_read(&_record, &input, bigEndian, KauaiHandleServices()) != 0;
}

bool PictureData::FInit(const RC &bounds, const void *payload, LegacyLong count, bool bigEndian)
{
    const MMPixelRect rectangle{bounds.xpLeft, bounds.ypTop, bounds.xpRight, bounds.ypBottom};
    return count > 0 &&
           mm_picture_data_from_payload(&_record, &rectangle, payload, count, bigEndian, KauaiHandleServices()) != 0;
}

bool PictureData::FCapture(const RC &bounds, void *native, MMPictureReadBits bits)
{
    const MMPixelRect rectangle{bounds.xpLeft, bounds.ypTop, bounds.xpRight, bounds.ypBottom};
    return mm_picture_data_capture(&_record, &rectangle, native, bits, 0, KauaiHandleServices()) != 0;
}

bool PictureData::FWrite(PDataBlock block) const
{
    MMBlockIO io;
    MMStorageWriter output;
    return mm_owned_block_io(block->CoreBlock(), &io) == MM_DATA_OK &&
           mm_block_io_writer(&io, &output) == MM_DATA_OK && mm_picture_data_write(&_record, &output) != 0;
}
