/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Reviewed:
    Copyright (c) Microsoft Corporation

    Windows specific picture (metafile) routines.

***************************************************************************/
#include "frame.h"
#include "handle_services.h"
#include "picture_gdi.h"
ASSERTNAME

/***************************************************************************
    Constructor for a picture.
***************************************************************************/
Picture::Picture(void)
{
    _hpic = hNil;
    _rc.Zero();
}

/***************************************************************************
    Destructor for a picture.
***************************************************************************/
Picture::~Picture(void)
{
    AssertBaseThis(0);
    mm_gdi_metafile_release(_hpic);
}

/***************************************************************************
    Read a picture from a chunky file.  This routine only reads or converts
    OS specific representations with the given chid value.
***************************************************************************/
PPicture Picture::PpicFetch(PChunkyFile pcfl, ChunkTagOrType ctg, ChunkNumber cno, ChildChunkID chid)
{
    AssertPo(pcfl, 0);
    DataBlock blck;
    ChildChunkIdentification kid;

    if (!pcfl->FFind(ctg, cno))
        return pvNil;
    if (pcfl->FGetKidChidCtg(ctg, cno, chid, kctgMeta, &kid) && pcfl->FFind(kid.cki.ctg, kid.cki.cno, &blck))
    {
        return PpicRead(&blck);
    }

    // REVIEW shonk: convert another type to a MetaFile...
    return pvNil;
}

/***************************************************************************
    Read a picture from a chunky file.  This routine only reads a system
    specific pict (Mac PICT or Windows MetaFile) and its header.
***************************************************************************/
PPicture Picture::PpicRead(PDataBlock pblck)
{
    AssertPo(pblck, fblckReadable);
    PictureData data;
    if (!data.FRead(pblck)) return pvNil;
    auto handle = static_cast<HPIC>(mm_gdi_metafile_from_bits(data.Payload(), data.PayloadBytes()));
    if (!handle) return pvNil;
    PPicture picture = NewObj Picture;
    if (!picture) { mm_gdi_metafile_release(handle); return pvNil; }
    picture->_hpic = handle;
    picture->_rc = data.Bounds();
    picture->_stored.Swap(data);
    return picture;
}

/***************************************************************************
    Return the total size on file.
***************************************************************************/
LegacyLong Picture::CbOnFile(void)
{
    AssertThis(0);
    if (_stored.CbOnFile())
        return _stored.CbOnFile();
    const auto bytes = mm_gdi_metafile_bits(_hpic, nullptr, 0);
    return bytes <= kcbMax - PictureData::HeaderBytes ? bytes + PictureData::HeaderBytes : 0;
}

/***************************************************************************
    Write the meta file (and its header) to the given DataBlock.
***************************************************************************/
bool Picture::FWrite(PDataBlock pblck)
{
    AssertThis(0);
    if (_stored.CbOnFile())
        return _stored.FWrite(pblck);
    const auto count = mm_gdi_metafile_bits(_hpic, nullptr, 0);
    if (!count || count > kcbMax - PictureData::HeaderBytes)
        return fFalse;
    HQ bytes;
    if (!FAllocHq(&bytes, count, fmemNil, mprNormal))
        return fFalse;
    void *payload = QvFromHq(bytes);
    const bool success = mm_gdi_metafile_bits(_hpic, payload, count) == count && _stored.FInit(_rc, payload, count);
    FreePhq(&bytes);
    return success && _stored.FWrite(pblck);
}

/***************************************************************************
    Static method to read the file as a native picture (EMF or WMF file).
***************************************************************************/
PPicture Picture::PpicReadNative(Filename *pfni)
{
    AssertPo(pfni, ffniFile);
    void *picture;
    switch (pfni->Ftg())
    {
    case kftgMeta:
    {
        auto file = FileObject::PfilOpen(pfni);
        if (!file)
            return pvNil;
        const auto stream = file->ReadStream();
        picture = mm_gdi_metafile_open_wmf(&stream, KauaiCopyAllocator());
        ReleasePpo(&file);
        break;
    }
    case kftgEnhMeta:
    {
        String path;
        pfni->GetStnPath(&path);
        picture = mm_gdi_metafile_open_emf(path.Psz(), sizeof(achar));
        break;
    }
    default:
        return pvNil;
    }

    MMPixelRect bounds;
    if (!picture || !mm_gdi_metafile_bounds(picture, &bounds))
    {
        mm_gdi_metafile_release(picture);
        return pvNil;
    }
    RC rectangle(bounds.left, bounds.top, bounds.right, bounds.bottom);
    auto result = PpicNew(static_cast<HPIC>(picture), &rectangle);
    if (!result)
        mm_gdi_metafile_release(picture);
    return result;
}
