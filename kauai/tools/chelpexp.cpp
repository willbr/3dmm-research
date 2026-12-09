/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Copyright (c) Microsoft Corporation

    Routines to export help topics to chomp input format.

***************************************************************************/
#include "kidframe.h"
#include "chelpexp.h"
#include "mm/string_table.h"
#include <cstring>
#include <memory>
ASSERTNAME

static bool _FWriteHelpChunk(PChunkyFile pcfl, PSourceEmitter pchse, ChildChunkIdentification *pkid, ChunkIdentification *pckiPar);
static bool _FWriteHelpPropAg(PChunkyFile pcfl, PSourceEmitter pchse, ChildChunkIdentification *pkid, ChunkIdentification *pckiPar);
static void _AppendHelpStnLw(PString pstn, const MMStringTable &symbols, MMU32 istn, MMU32 lw);

namespace {

bool NativeBigEndian()
{
    const unsigned short one = 1;
    return reinterpret_cast<const byte *>(&one)[0] == 0;
}

size_t TranslateHelpString(void *, const void *input, size_t bytes, int system, void *output, size_t capacity)
{
    return CchTranslateRgb(const_cast<void *>(input), bytes, system, static_cast<achar *>(output), capacity);
}

class HelpStrings
{
  public:
    MMStringTable table{};
    bool foreignOrder = false;

    HelpStrings() { mm_storage_init(&_storage, nullptr); }
    ~HelpStrings() { mm_storage_dispose(&_storage); }
    HelpStrings(const HelpStrings &) = delete;
    HelpStrings &operator=(const HelpStrings &) = delete;

    bool Read(DataBlock &block)
    {
        const MMStringReadProfile profile = {sizeof(achar), koskCur, TranslateHelpString, nullptr};
        MMCollectionHeader header;
        MMBlockIO io;
        MMReadStream stream;
        if (mm_owned_block_decoded_stream(block.CoreBlock(), nullptr, nullptr, &io, &stream) != MM_DATA_OK ||
            mm_collection_header_read(&stream, MM_COLLECTION_STRINGS, false, &header) != MM_STORAGE_OK ||
            mm_strings_read(&table, &_storage, &stream, &header, &profile) != MM_STORAGE_OK)
            return false;
        foreignOrder = (header.big_endian != 0) != NativeBigEndian();
        return true;
    }

  private:
    MMCollectionStorage _storage;
};

} // namespace

/***************************************************************************
    Export the help topics in their textual representation for compilation
    by chomp.
    REVIEW shonk: this code is a major hack and very fragile.
***************************************************************************/
bool FExportHelpText(PChunkyFile pcfl, PMSNK pmsnk)
{
    AssertPo(pcfl, 0);

    DataBlock blck;
    long icki;
    ChunkIdentification cki, ckiPar;
    ChildChunkIdentification kid;
    ChunkGraphEnumerator cge;
    ulong grfcge;
    SourceEmitter chse;
    String stn, stnT;
    bool fRet = fFalse;

    chse.Init(pmsnk);

    chse.DumpSz(PszLit("#undef __HELP_NAME"));
    chse.DumpSz(PszLit("#undef __HELP_SYMBOL"));
    chse.DumpSz(PszLit("#undef __HELP_PACK"));
    chse.DumpSz(PszLit("#undef __HELP_PACK2"));

    chse.DumpSz(PszLit("#ifdef NO_HELP_NAMES"));
    chse.DumpSz(PszLit("#define __HELP_NAME(name) \"\""));
    chse.DumpSz(PszLit("#else"));
    chse.DumpSz(PszLit("#define __HELP_NAME(name) name"));
    chse.DumpSz(PszLit("#endif"));

    chse.DumpSz(PszLit("#ifdef NO_HELP_SYMBOLS"));
    chse.DumpSz(PszLit("#define __HELP_SYMBOL(stuff)"));
    chse.DumpSz(PszLit("#else"));
    chse.DumpSz(PszLit("#define __HELP_SYMBOL(stuff) stuff"));
    chse.DumpSz(PszLit("#endif"));

    chse.DumpSz(PszLit("#ifdef PACK_HELP"));
    chse.DumpSz(PszLit("#define __HELP_PACK PACK"));
    chse.DumpSz(PszLit("#else"));
    chse.DumpSz(PszLit("#define __HELP_PACK"));
    chse.DumpSz(PszLit("#endif"));

    chse.DumpSz(PszLit("#ifdef HELP_SINGLE_CHUNK"));
    chse.DumpSz(PszLit("#define __HELP_PACK2"));
    chse.DumpSz(PszLit("#else"));
    chse.DumpSz(PszLit("#define __HELP_PACK2 __HELP_PACK"));
    chse.DumpSz(PszLit("#endif"));

    for (icki = 0; pcfl->FGetCkiCtg(kctgHelpTopic, icki, &cki); icki++)
    {
        HelpStrings symbols;
        // read the string table if it's there
        if (pcfl->FGetKidChidCtg(cki.ctg, cki.cno, 0, kctgGst, &kid) &&
            (!pcfl->FFind(kid.cki.ctg, kid.cki.cno, &blck) || !symbols.Read(blck) ||
             (symbols.table.count != 5 && symbols.table.count != 6)))
        {
            goto LFail;
        }

        // read the topic
        MMBlockIO io;
        MMReadStream stream;
        unsigned char record[sizeof(TopicFile)];
        MMHelpTopic topic;
        if (!pcfl->FFind(cki.ctg, cki.cno, &blck) ||
            mm_owned_block_decoded_stream(blck.CoreBlock(), nullptr, nullptr, &io, &stream) != MM_DATA_OK ||
            stream.length != sizeof(record) || !mm_read_exact(&stream, 0, record, sizeof(record)) ||
            !mm_help_topic_decode(&topic, record, sizeof(record), NativeBigEndian()))
            goto LFail;

        // dump the htop's cno definition
        chse.DumpSz(PszLit(""));
        stn.FFormatSz(PszLit("SET _help_%x_%x="), cki.ctg, cki.cno);
        _AppendHelpStnLw(&stn, symbols.table, 1, cki.cno);
        chse.DumpSz(stn.Psz());

        // dump the single chunk prefix
        pcfl->FGetName(cki.ctg, cki.cno, &stnT);
        stnT.FExpandControls();
        chse.DumpSz(PszLit(""));
        chse.DumpSz(PszLit("#ifdef HELP_SINGLE_CHUNK"));
        stn.FFormatSz(PszLit("CHUNK('%f', _help_%x_%x, __HELP_NAME(\"%s\")) __HELP_PACK"), cki.ctg, cki.ctg, cki.cno,
                      &stnT);
        chse.DumpSz(stn.Psz());
        chse.DumpSz(PszLit("SUBFILE"));
        chse.DumpSz(PszLit("#endif //HELP_SINGLE_CHUNK"));
        stn.FAppendCh(ChLit('2'));

        // dump the TopicFile
        chse.DumpSz(PszLit(""));
        chse.DumpSz(stn.Psz());

        stn = PszLit("\tBO OSK LONG");
        _AppendHelpStnLw(&stn, symbols.table, 0, topic.balloon);
        _AppendHelpStnLw(&stn, symbols.table, 2, topic.hid);
        _AppendHelpStnLw(&stn, symbols.table, 3, topic.target);
        _AppendHelpStnLw(&stn, symbols.table, 4, topic.script);
        stnT.FFormatSz(PszLit(" 0x%x 0x%x 0x%x"), static_cast<LegacyUlong>(topic.width),
                       static_cast<LegacyUlong>(topic.height), static_cast<LegacyUlong>(topic.sound_type));
        stn.FAppendStn(&stnT);
        _AppendHelpStnLw(&stn, symbols.table, 5, topic.sound_number);
        chse.DumpSz(stn.Psz());

        chse.DumpSz(PszLit("ENDCHUNK"));

        // dump child chunks
        cge.Init(pcfl, cki.ctg, cki.cno);
        while (cge.FNextKid(&kid, &ckiPar, &grfcge, fcgeNil))
        {
            if (fcgeError & grfcge)
                goto LFail;

            if ((fcgeRoot & grfcge) || !(fcgePre & grfcge))
                continue;

            chse.DumpSz(PszLit(""));
            if (kid.cki.ctg == kctgTxtPropArgs)
            {
                // special handling of argument AllocatedGroup
                if (!_FWriteHelpPropAg(pcfl, &chse, &kid, &ckiPar))
                    goto LFail;
            }
            else
            {
                if (kid.cki.ctg == kctgGst)
                {
                    // put "#ifndef NO_HELP_SYMBOLS" before it
                    chse.DumpSz(PszLit("#ifndef NO_HELP_SYMBOLS"));
                }
                if (!_FWriteHelpChunk(pcfl, &chse, &kid, &ckiPar))
                    goto LFail;
                if (kid.cki.ctg == kctgGst)
                {
                    // put "#endif //!NO_HELP_SYMBOLS" after it
                    chse.DumpSz(PszLit("#endif //!NO_HELP_SYMBOLS"));
                }
            }
        }

        chse.DumpSz(PszLit(""));
        chse.DumpSz(PszLit("#ifdef HELP_SINGLE_CHUNK"));
        chse.DumpSz(PszLit("ENDCHUNK"));
        chse.DumpSz(PszLit("#endif //HELP_SINGLE_CHUNK"));
        chse.DumpSz(PszLit(""));
    }

    fRet = fTrue;

LFail:
    chse.Uninit();

    return fRet;
}

/***************************************************************************
    Dump a chunk as text to the given chse.
***************************************************************************/
bool _FWriteHelpChunk(PChunkyFile pcfl, PSourceEmitter pchse, ChildChunkIdentification *pkid, ChunkIdentification *pckiPar)
{
    AssertPo(pcfl, 0);
    AssertPo(pchse, 0);
    AssertVarMem(pkid);
    AssertVarMem(pckiPar);

    String stn;
    String stnT;
    DataBlock blck;

    if (!pcfl->FFind(pkid->cki.ctg, pkid->cki.cno, &blck))
        return fFalse;

    // dump the CHUNK declaration
    pchse->DumpSz(PszLit("SET _help_cno++"));
    stn.FFormatSz(PszLit("SET _help_%x_%x=_help_cno"), pkid->cki.ctg, pkid->cki.cno);
    pchse->DumpSz(stn.Psz());
    pcfl->FGetName(pkid->cki.ctg, pkid->cki.cno, &stnT);
    stnT.FExpandControls();
    stn.FFormatSz(PszLit("CHUNK('%f', _help_cno, __HELP_NAME(\"%s\")) __HELP_PACK2"), pkid->cki.ctg, &stnT);
    pchse->DumpSz(stn.Psz());

    // dump the PARENT declaration
    stn.FFormatSz(PszLit("PARENT('%f', _help_%x_%x, 0x%x)"), pckiPar->ctg, pckiPar->ctg, pckiPar->cno, pkid->chid);
    pchse->DumpSz(stn.Psz());

    if (pkid->cki.ctg == kctgGst)
    {
        HelpStrings strings;
        const bool fPacked = blck.FPacked();
        if (!strings.Read(blck))
            return fFalse;

        if (fPacked)
            pchse->DumpSz(PszLit("PACK"));

        if (strings.foreignOrder)
            pchse->DumpSz(MacWin(PszLit("WINBO"), PszLit("MACBO")));

        pchse->DumpStringTable(strings.table);
        if (strings.foreignOrder)
            pchse->DumpSz(MacWin(PszLit("MACBO"), PszLit("WINBO")));
    }
    else
    {
        // dump the data
        pchse->DumpBlck(&blck);
    }

    // dump the ENDCHUNK
    pchse->DumpSz(PszLit("ENDCHUNK"));
    return fTrue;
}

/***************************************************************************
    Write the property AllocatedGroup.  This requires special processing
***************************************************************************/
bool _FWriteHelpPropAg(PChunkyFile pcfl, PSourceEmitter pchse, ChildChunkIdentification *pkid, ChunkIdentification *pckiPar)
{
    AssertPo(pcfl, 0);
    AssertPo(pchse, 0);
    AssertVarMem(pkid);
    AssertVarMem(pckiPar);

    String stn, stnT, stnT2;
    DataBlock blck;
    MMBlockIO io;
    MMReadStream stream;
    MMTextCollection *decoded = nullptr;
    int bo, osk;
    if (!pcfl->FFind(pkid->cki.ctg, pkid->cki.cno, &blck) ||
        mm_owned_block_decoded_stream(blck.CoreBlock(), nullptr, nullptr, &io, &stream) != MM_DATA_OK ||
        mm_text_collection_read(MM_TEXT_ARGUMENTS, &stream, &decoded, &bo, &osk, nullptr) != 1)
        return fFalse;
    const std::unique_ptr<MMTextCollection, decltype(&mm_text_collection_dispose)>
        args(decoded, mm_text_collection_dispose);
    if (bo != kboCur || osk != koskCur)
        return fFalse;

    // dump the CHUNK declaration
    pchse->DumpSz(PszLit("SET _help_cno++"));
    stn.FFormatSz(PszLit("SET _help_%x_%x=_help_cno"), pkid->cki.ctg, pkid->cki.cno);
    pchse->DumpSz(stn.Psz());
    pcfl->FGetName(pkid->cki.ctg, pkid->cki.cno, &stnT);
    stnT.FExpandControls();
    stn.FFormatSz(PszLit("CHUNK('%f', _help_cno, __HELP_NAME(\"%s\")) __HELP_PACK2"), pkid->cki.ctg, &stnT);
    pchse->DumpSz(stn.Psz());

    // dump the PARENT declaration
    stn.FFormatSz(PszLit("PARENT('%f', _help_%x_%x, 0x%x)"), pckiPar->ctg, pckiPar->ctg, pckiPar->cno, pkid->chid);
    pchse->DumpSz(stn.Psz());

    // dump the AllocatedGroup declaration
    pchse->DumpSz(PszLit("AllocatedGroup(4)"));

    // dump the items
    const MMGroup *group = mm_text_collection_argument_group(args.get());
    for (MMU32 iv = 0; iv < group->count; ++iv)
    {
        MMGroupLocation location;
        const int slot = mm_group_read_slot(group, iv, &location);
        if (slot == MM_GROUP_SLOT_INVALID)
            return fFalse;
        if (slot == MM_GROUP_SLOT_FREE)
        {
            pchse->DumpSz(PszLit("\tFREE"));
            continue;
        }

        const MMU32 lw = mm_text_collection_argument_ref(args.get(), iv);
        stn.FFormatSz(PszLit("\tITEM LONG 0x%x"), static_cast<LegacyUlong>(lw));
        pchse->DumpSz(stn.Psz());

        MMI32 cb;
        const auto *rgb = static_cast<const byte *>(mm_text_collection_argument(args.get(), iv, &cb));
        if (!cb)
            continue;

        LegacyLong ib, cbRead;
        auto *symbolBytes = const_cast<byte *>(rgb); // String::FSetData borrows its input.
        ChunkIdentification cki;
        switch (B3Lw(lw))
        {
        case 64: // sprmGroup
            if (cb <= size(byte) + size(ChunkNumber))
                goto LWriteCore;
            if (cb > 2 * kcbMaxDataStn)
            {
                Bug("bad group data");
                goto LWriteCore;
            }

            ib = size(byte) + size(ChunkNumber);
            if (!stnT.FSetData(symbolBytes + ib, cb - ib) || stnT.Cch() == 0)
            {
                Bug("bad group data");
                goto LWriteCore;
            }

            stn.FFormatSz(PszLit("\t\tVAR BYTE %d LONG %s __HELP_SYMBOL( String \""),
                          static_cast<LegacyLong>(rgb[0]), &stnT);
            stnT.FExpandControls();
            stn.FAppendStn(&stnT);
            stn.FAppendSz(PszLit("\" )"));
            pchse->DumpSz(stn.Psz());
            break;

        case 192: // sprmObject
            if (cb <= size(ChunkIdentification))
                goto LWriteCore;

            // an object
            std::memcpy(&cki, rgb, sizeof(cki));
            switch (cki.ctg)
            {
            default:
                goto LWriteCore;

            case kctgMbmp:
                ib = size(ChunkIdentification);
                if (ib >= cb)
                    goto LWriteCore;
                if ((cb -= ib) > kcbMaxDataStn)
                {
                    Bug("bad picture data");
                    goto LWriteCore;
                }
                if (!stnT.FSetData(symbolBytes + ib, cb) || stnT.Cch() == 0)
                {
                    Bug("bad picture data 2");
                    goto LWriteCore;
                }
                stn.FFormatSz(PszLit("\t\tVAR LONG '%f' %s __HELP_SYMBOL( String \""), cki.ctg, &stnT);
                stnT.FExpandControls();
                stn.FAppendStn(&stnT);
                stn.FAppendSz(PszLit("\" )"));
                pchse->DumpSz(stn.Psz());
                break;

            case kctgGokd:
                ib = size(ChunkIdentification) + size(LegacyLong);
                if (ib >= cb)
                    goto LWriteCore;
                if ((cb -= ib) > 2 * kcbMaxDataStn)
                {
                    Bug("bad button data");
                    goto LWriteCore;
                }
                if (!stnT.FSetData(symbolBytes + ib, cb, &cbRead) || cbRead >= cb ||
                    !stnT2.FSetData(symbolBytes + ib + cbRead, cb - cbRead))
                {
                    Bug("bad picture data 2");
                    goto LWriteCore;
                }
                stn.FFormatSz(PszLit("\t\tVAR LONG '%f' "), cki.ctg);
                if (stnT.Cch() > 0)
                {
                    stn.FAppendStn(&stnT);
                    stnT.FExpandControls();
                }
                else
                {
                    stnT.FFormatSz(PszLit("0x%x"), cki.cno);
                    stn.FAppendStn(&stnT);
                    stnT.SetNil();
                }
                stn.FAppendCh(kchSpace);
                if (stnT2.Cch() > 0)
                {
                    stn.FAppendStn(&stnT2);
                    stnT2.FExpandControls();
                }
                else
                {
                    LegacyLong detail;
                    std::memcpy(&detail, rgb + sizeof(cki), sizeof(detail));
                    stnT2.FFormatSz(PszLit("0x%x"), static_cast<LegacyUlong>(detail));
                    stn.FAppendStn(&stnT2);
                    stnT2.SetNil();
                }
                stn.FAppendSz(PszLit(" __HELP_SYMBOL( String "));
                if (stnT.Cch() > 0)
                {
                    stn.FAppendCh(ChLit('"'));
                    stn.FAppendStn(&stnT);
                    stn.FAppendSz(PszLit("\" "));
                }
                if (stnT2.Cch() > 0)
                {
                    if (stnT.Cch() > 0)
                        stn.FAppendSz(PszLit("; "));
                    stn.FAppendCh(ChLit('"'));
                    stn.FAppendStn(&stnT2);
                    stn.FAppendSz(PszLit("\" "));
                }
                stn.FAppendCh(ChLit(')'));
                pchse->DumpSz(stn.Psz());
                break;
            }
            break;

        default:
        LWriteCore:
            // just write the data
            pchse->DumpSz(PszLit("\t\tVAR"));
            pchse->DumpRgb(rgb, cb, 3);
            break;
        }
    }

    // dump the ENDCHUNK
    pchse->DumpSz(PszLit("ENDCHUNK"));

    return fTrue;
}

/***************************************************************************
    Append a string or number.
***************************************************************************/
void _AppendHelpStnLw(PString pstn, const MMStringTable &symbols, MMU32 istn, MMU32 lw)
{
    AssertPo(pstn, 0);
    String stn;
    const void *text;
    MMU32 length;
    if (!mm_strings_get(&symbols, istn, &text, &length) || !length)
        stn.FFormatSz(PszLit(" 0x%x"), static_cast<LegacyUlong>(lw));
    else
    {
        pstn->FAppendCh(kchSpace);
        stn.SetRgch(const_cast<achar *>(static_cast<const achar *>(text)), length);
    }
    pstn->FAppendStn(&stn);
}
