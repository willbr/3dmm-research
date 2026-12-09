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
#include "mm/file_owner.h"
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
    return (_stored.CbOnFile() || _stored.FCapture(_rc, _hpic, mm_gdi_metafile_bits)) && _stored.FWrite(pblck);
}

static void *OpenNativeMetafile(void *filename, MMPixelRect *bounds)
{
    auto pfni = static_cast<PFilename>(filename);
    AssertPo(pfni, ffniFile);
    void *picture = nullptr;
    switch (pfni->Ftg())
    {
    case kftgMeta:
    {
        auto path = pfni->CoreValue();
        MMBlockFileView file{KauaiWorkingFileServices(), {}};
        if (!mm_block_file_open_extent(file.files, &path, MM_FILE_DENY_WRITE, &file.extent))
            return nullptr;
        MMReadStream stream;
        if (mm_block_file_reader(&file, &stream) == MM_DATA_OK)
            picture = mm_gdi_metafile_open_wmf(&stream, KauaiCopyAllocator());
        file.files->release(file.files->context, file.extent.file);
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
        return nullptr;
    }

    if (picture && !mm_gdi_metafile_bounds(picture, bounds))
    {
        mm_gdi_metafile_release(picture);
        return nullptr;
    }
    return picture;
}

/***************************************************************************
    Static method to read the file as a native picture (EMF or WMF file).
***************************************************************************/
PPicture Picture::PpicReadNative(Filename *pfni)
{
    MMPixelRect bounds;
    auto picture = OpenNativeMetafile(pfni, &bounds);
    if (!picture)
        return pvNil;
    RC rectangle(bounds.left, bounds.top, bounds.right, bounds.bottom);
    auto result = PpicNew(static_cast<HPIC>(picture), &rectangle);
    if (!result)
        mm_gdi_metafile_release(picture);
    return result;
}

int KauaiImportPictureArchive(PFilename filename, const MMArchiveWriter *archive, MMChunkRecordKey key,
                              const MMArchivePayloadOptions &options)
{
    const MMPictureImportHost host{KauaiHandleServices(), 0, OpenNativeMetafile, mm_gdi_metafile_release,
                                   mm_gdi_metafile_bits};
    return mm_picture_import_archive(&host, filename, archive, key, &options);
}
