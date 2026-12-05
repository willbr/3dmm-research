/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Reviewed:
    Copyright (c) Microsoft Corporation

    Macintosh picture routines.

***************************************************************************/
#include "frame.h"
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
    if (hNil != _hpic)
        KillPicture(_hpic);
}

/***************************************************************************
    Read a picture from a chunky file.  This routine only reads or converts
    OS specific representations with the given chid value.
***************************************************************************/
PPicture Picture::PpicFetch(PChunkyFile pcfl, ChunkTagOrType ctg, ChunkNumber cno, ChildChunkID chid)
{
    AssertPo(pcfl, 0);
    ChildChunkIdentification kid;
    DataBlock blck;

    if (!pcfl->FFind(ctg, cno))
        return pvNil;
    if (pcfl->FGetKidChidCtg(ctg, cno, chid, kctgMacPict, &kid) && pcfl->FFind(kid.cki.ctg, kid.cki.cno, &blck))
    {
        return PpicRead(&blck);
    }

    // REVIEW shonk: convert another type to a Mac Pict...
    return pvNil;
}

/***************************************************************************
    Read a picture from a chunky file.  This routine only reads a system
    specific pict (Mac PICT or Windows MetaFile) and its header.
***************************************************************************/
PPicture Picture::PpicRead(PDataBlock pblck)
{
    AssertPo(pblck, fblckReadable);
    HPIC hpic;
    byte header[MM_PICTURE_HEADER_BYTES];
    MMPixelRect bounds;
    PPicture ppic;
    bool fT;

    if (!pblck->FUnpackData() || pblck->Cb() <= MM_PICTURE_HEADER_BYTES + size(Picture) ||
        !pblck->FReadRgb(header, sizeof(header), 0) ||
        !mm_picture_header_decode(header, pblck->Cb(), true, &bounds))
    {
        return pvNil;
    }
    const LegacyLong payload = pblck->Cb() - MM_PICTURE_HEADER_BYTES;
    if (hNil == (hpic = (HPIC)NewHandle(payload)))
        return pvNil;
    HLock((HN)hpic);
    fT = pblck->FReadRgb(*hpic, payload, MM_PICTURE_HEADER_BYTES);
    HUnlock((HN)hpic);
    if (!fT || pvNil == (ppic = NewObj Picture))
    {
        KillPicture(hpic);
        return pvNil;
    }

    ppic->_hpic = hpic;
    ppic->_rc.Set(bounds.left, bounds.top, bounds.right, bounds.bottom);
    AssertPo(ppic, 0);
    return ppic;
}

/***************************************************************************
    Return the total size on file.
***************************************************************************/
LegacyLong Picture::CbOnFile(void)
{
    AssertThis(0);
    return GetHandleSize((HN)_hpic) + MM_PICTURE_HEADER_BYTES;
}

/***************************************************************************
    Write the meta file (and its header) to the given DataBlock.
***************************************************************************/
bool Picture::FWrite(PDataBlock pblck)
{
    AssertThis(0);
    AssertPo(pblck, 0);
    LegacyLong cb;
    bool fT;
    byte header[MM_PICTURE_HEADER_BYTES];
    achar ch;

    cb = GetHandleSize((HN)_hpic);
    const MMPixelRect bounds{_rc.xpLeft, _rc.ypTop, _rc.xpRight, _rc.ypBottom};
    if (cb <= 0 || cb > MM_STORAGE_LIMIT - MM_PICTURE_HEADER_BYTES || cb + MM_PICTURE_HEADER_BYTES != pblck->Cb() ||
        !mm_picture_header_encode(header, pblck->Cb(), true, &bounds))
        return fFalse;

    ch = HGetState((HN)_hpic);
    HLock((HN)_hpic);
    fT = pblck->FWriteRgb(header, sizeof(header), 0) && pblck->FWriteRgb(*_hpic, cb, MM_PICTURE_HEADER_BYTES);
    HSetState((HN)_hpic, ch);
    return fT;
}

/***************************************************************************
    Static method to read the file as a native picture (PICT file on Mac).
***************************************************************************/
PPicture Picture::PpicReadNative(Filename *pfni)
{
    AssertPo(pfni, ffniFile);
    PFileObject pfil;
    FilePosition fpMac;
    HPIC hpic;
    PPicture ppic;
    bool fT;
    SystemRectangle rcs;

    if (pfni->Ftg() != kftgPict || pvNil == (pfil = FileObject::PfilOpen(pfni)))
    {
        return pvNil;
    }

    if (512 + size(Picture) >= (fpMac = pfil->FpMac()))
        goto LFail;

    if (hNil == (hpic = (HPIC)NewHandle(fpMac - 512)))
    {
    LFail:
        ReleasePpo(&pfil);
        return pvNil;
    }

    HLock((HN)hpic);
    fT = pfil->FReadRgb(*hpic, fpMac - 512, 512);
    rcs = (*hpic)->picFrame;
    HUnlock((HN)hpic);
    ReleasePpo(&pfil);
    if (!fT || pvNil == (ppic = NewObj Picture))
    {
        DisposHandle((HN)hpic);
        return pvNil;
    }

    ppic->_hpic = hpic;
    ppic->_rc = RC(rcs);
    AssertPo(ppic, 0);
    return ppic;
}
