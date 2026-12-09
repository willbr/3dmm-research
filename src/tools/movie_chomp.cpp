#include "movie_chomp.h"
#include "handle_services.h"
#include "movie_archive_host.h"
#include "mm/actor_persistence.h"
#include "mm/chunky_decompile.h"
#include "mm/movie_table_listing.h"
#include "mm/wide.h"
#include "actor.h"

ASSERTNAME

using namespace ActorEvent;

/*

SCEN
|-- THUM
|-- GGST SceneEvents
|-- GGFT FrameEvents
|-- ACTR
    |-- PATH
    |-- GGAE ActorEvents

*/

const ChunkNumber movie_chunk_number = 0;

void __cdecl FrameMain(void) {
    return;
}

#ifdef DEBUG

/***************************************************************************
    Assert the validity of the World.
***************************************************************************/
void MovieDecompiler::AssertValid(ulong grf)
{
    // MovieDecompiler_PAR::AssertValid(fobjAllocated);
}


void MovieDecompiler::MarkMem(void)
{
    // AssertThis(0);
    // MovieDecompiler_PAR::MarkMem();
}

#endif // DEBUG


/***************************************************************************
    Main routine for the stand-alone chunky compiler.  Returns non-zero
    iff there's an error.
***************************************************************************/
int __cdecl main(int cpszs, char *prgpszs[])
{
    Filename fniSrc, fniDst;
    PChunkyFile pcfl;
    String stn;
    char *pszs;
    MessageSinkIO mssioError(stderr);
    bool fCompile = fTrue;
    bool fCompileMovie = fFalse;

// #ifdef UNICODE
//     fprintf(stderr, "\nMicrosoft (R) Chunky File Compiler (Unicode; " Debug("Debug; ") __DATE__ "; " __TIME__ ")\n");
// #else  //! UNICODE
//     fprintf(stderr, "\nMicrosoft (R) Chunky File Compiler (Ansi; " Debug("Debug; ") __DATE__ "; " __TIME__ ")\n");
// #endif //! UNICODE
    // fprintf(stderr, "Copyright (C) Microsoft Corp 1995. All rights reserved.\n\n");

    for (prgpszs++; --cpszs > 0; prgpszs++)
    {
        pszs = *prgpszs;
        if (pszs[0] == '-' || pszs[0] == '/')
        {
            // option
            switch (pszs[1])
            {
            case 'c':
            case 'C':
                fCompile = fTrue;
                break;

            case 'd':
            case 'D':
                fCompile = fFalse;
                break;

            case 'm':
            case 'M':
                fCompileMovie = fTrue;
                break;

            default:
                fprintf(stderr, "Bad command line option\n\n");
                goto LUsage;
            }

            if (pszs[2] != 0)
            {
                fprintf(stderr, "Bad command line option\n\n");
                goto LUsage;
            }
            continue;
        }

        if (fniDst.Ftg() != ftgNil)
        {
            fprintf(stderr, "Too many files specified\n\n");
            goto LUsage;
        }
        stn.SetSzs(pszs);
        if (!fniDst.FBuildFromPath(&stn))
        {
            fprintf(stderr, "Bad file name\n\n");
            goto LUsage;
        }
        if (fniSrc.Ftg() == ftgNil)
        {
            fniSrc = fniDst;
            fniDst.SetNil();
        }
    }

    if (fniSrc.Ftg() == ftgNil)
    {
        fprintf(stderr, "Missing source file name\n\n");
        goto LUsage;
    }

    if (fCompile)
    {
        Compiler chcm;

        if (fniDst.Ftg() == ftgNil)
        {
            fprintf(stderr, "Missing destination file name\n\n");
            goto LUsage;
        }
        pcfl = chcm.PcflCompile(&fniSrc, &fniDst, &mssioError);
        const bool compiled = pcfl != nullptr;
        ReleasePpo(&pcfl);
        FileObject::ShutDown();
        return !compiled;
    }
    else
    {
        bool fRet;
        MovieDecompiler chdc;

        if (pvNil == (pcfl = ChunkyFile::PcflOpen(&fniSrc, fcflNil)))
        {
            fprintf(stderr, "Couldn't open source file as a chunky file\n\n");
            goto LUsage;
        }

        if (fniDst.Ftg() == ftgNil)
        {
            MessageSinkIO mssioDump(stdout);
            fRet = chdc.FDecompileMovie(pcfl, &mssioDump, &mssioError);
        }
        else
        {
            MessageSinkFile msfilDump;
            if (!msfilDump.FCreate(&fniDst))
            {
                fprintf(stderr, "Couldn't create destination file\n\n");
                fRet = false;
            }
            else
                fRet = chdc.FDecompileMovie(pcfl, &msfilDump, &mssioError);
        }

        ReleasePpo(&pcfl);
        FileObject::ShutDown();
        return !fRet;
    }

    // print usage
LUsage:
    fprintf(stderr, "%s",
            "Usage:\n"
            "   chomp [/c] <srcTextFile> <dstChunkFile>  - compile chunky file\n"
            "   chomp /d <srcChunkFile> [<dstTextFile>]  - decompile chunky file\n\n");

    FileObject::ShutDown();
    return 1;
}

// Movie/scene wire definitions come from the shared core headers.
typedef SceneEvent *PSEV;
const auto kbomLong = 0xC0000000;

RTCLASS(MovieDecompiler)

static void DumpMovieTableName(const MMMovieListingRow &row)
{
    String name;
    name.SetRgch(const_cast<achar *>(static_cast<const achar *>(row.name)), row.units);
    name.FExpandControls();
    char text[kcchTotSz];
    name.GetSzs(text);
    printf("\t\tITEM(\"%s\"", text);
}

static void DumpSourceRow(void *, const MMMovieListingRow *row)
{
    DumpMovieTableName(*row);
    if (row->has_extra)
        printf(", %ld", static_cast<long>(row->source_id));
    puts(")");
}

static void DumpRollcallRow(void *, const MMMovieListingRow *row)
{
    DumpMovieTableName(*row);
    if (row->has_extra)
    {
        const auto &actor = row->actor;
        String templateTag;
        templateTag.FFormatSz(PszLit("%f"), static_cast<LegacyUlong>(actor.template_type));
        char tag[kcchTotSz];
        templateTag.GetSzs(tag);
        printf(", {\n");
        printf("\t\t\tarid=%d,\n", static_cast<int>(actor.actor_id));
        printf("\t\t\tcactRef=%d,\n", static_cast<int>(actor.reference_count));
        printf("\t\t\tgrfbrws=%u,\n", static_cast<unsigned>(actor.browser_flags));
        printf("\t\t\tTAG(\n");
        printf("\t\t\t\ttagTmpl.cno=%d,\n", static_cast<int>(mm_signed_word(actor.template_number)));
        printf("\t\t\t\ttagTmpl='%s',\n", tag);
        printf("\t\t\t\ttagTmpl._pcrfPad=%u,\n", static_cast<unsigned>(row->reserved));
        printf("\t\t\t\ttagTmpl.sid=%d\n", static_cast<int>(actor.source_id));
        printf("\t\t\t)}\n");
    }
    puts("\t\t)");
}

static bool DumpMovieTable(MMChunkOwnerRead *reader, MMMovieListingTable kind, PMSNK errors)
{
    const MMStringReadProfile text = {sizeof(achar), koskCur, KauaiArchiveConvertText, nullptr};
    const bool sources = kind == MM_MOVIE_LIST_SOURCES;
    puts(sources ? "\tsource_list = {" : "\trollcall = {");
    const int result = mm_movie_list_table(reader, movie_chunk_number, kind, &text,
                                          sources ? DumpSourceRow : DumpRollcallRow, nullptr);
    puts("\t}");
    if (result == MM_CHUNK_OK || (sources && result == MM_CHUNK_NOT_FOUND))
        return true;
    if (result == MM_CHUNK_NOT_FOUND)
        errors->ReportLine(PszLit("Couldn't read movie roll call"));
    else
        errors->ReportLine(PszLit("File corrupt or not the requested collection"));
    return false;
}

void DumpSceneEvents(PChunkyFile pcfl, PMSNK pmsnk, PMSNK pmsnkError, ChunkNumber cno)
{
    ChildChunkIdentification kid;
    printf("\t\t\tscene_events = [\n");

    //
    // Count the number of scenes in the movie
    //
    ChildChunkID chid;
    for (chid = 0; pcfl->FGetKidChidCtg(kctgScen, cno, chid, kctgStartGg, &kid); chid++)
    {
        printf("\t\t\t\tSceneEvent()\n");
        // SceneOnFile scenh;
        // DataBlock data_block; 
        // pcfl->FFind(kctgScen, kid.cki.cno, &data_block);

        // if ( !data_block.FReadRgb(&scenh, size(SceneOnFile), 0)) {
        //     goto LFail;
        // }
    }
    printf("\t\t\t]\n");
}

void DumpFrameEvent(PChunkyFile pcfl, PMSNK pmsnk, PMSNK pmsnkError, PGeneralGroup pggsevFrm, long isevFrm)
{
    long indent = 32;
    SceneEvent sev;

    sev = *(PSEV)pggsevFrm->QvFixedGet(isevFrm);

    printf("%*.s" "FrameEvent(\n", indent, "");
    indent += 8;
    printf("%*.s" "nfrm=%d,\n", indent, "", sev.nfrm);
    printf("%*.s" "sevt=%d,\n", indent, "", sev.sevt);

    switch (sev.sevt)
    {
    case sevtPlaySnd: {
        // PSceneSoundEvent psse;

        // printf("sevtPlaySnd\n");

        // psse = SceneSoundEvent::PsseDupFromGg(pggsevFrm, isevFrm);
        // if (pvNil == psse)
        // {
        //     goto LFail;
        // }
        printf("%*.s" "sevtPlaySnd\n", indent, "");
        break;
    }

    case sevtChngCamera: {
        long iangle = 99;
        iangle = *(long*)pggsevFrm->QvGet(isevFrm);
        printf("%*.s" "sevtChngCamera angle=%d\n", indent, "", iangle);
        break;
    }

    case sevtPause: {
        // SceneEventPause sevp;
        // sevp = *(*SceneEventPause)pggsevFrm->QvGet(isevFrm);
        printf("%*.s" "sevtPause\n", indent, "");
        break;
    }

    case sevtAddActr:
    case sevtSetBkgd:
    case sevtAddTbox:
    default:
        Assert(0, "Bad event in frame event list");
        break;
    }

    indent -= 8;
    
    printf("%*.s" ")\n", indent, "");
}


void DumpFrameEvents(PChunkyFile pcfl, PMSNK pmsnk, PMSNK pmsnkError, ChunkNumber cno)
{
    ChildChunkIdentification kid;
    long indent = 24;

    printf("%*.s" "frame_events = [", indent, "");

    for (ChildChunkID chid = 0; pcfl->FGetKidChidCtg(kctgScen, cno, chid, kctgFrmGg, &kid); chid++)
    {
        PGeneralGroup pggsevFrm = pvNil;
        DataBlock data_block; 

        pcfl->FFind(kctgFrmGg, kid.cki.cno, &data_block);
        short bo;

        pggsevFrm = GeneralGroup::PggRead(&data_block, &bo);
        if (pggsevFrm == pvNil)
        {
            Bug("fail");
            return;
        }

        printf(" // length: %d\n", pggsevFrm->IvMac());

        for (long isevFrm = 0; isevFrm < pggsevFrm->IvMac(); isevFrm++)
        {
            DumpFrameEvent(pcfl, pmsnk, pmsnkError, pggsevFrm, isevFrm);
        }
        printf("%*.s" "", indent, "");
    }
    printf("]\n");
}

void DumpActorEvent(PChunkyFile pcfl, PMSNK pmsnk, PMSNK pmsnkError, PGeneralGroup pggaev, long iaev)
{
    // long iaev;
    // PGeneralGroup pggaev = pvNil;
    Base aev;
    long indent = 48;

    pggaev->GetFixed(iaev, &aev);

    printf("%*.sActorEvent(\n", indent, "");
    printf("%*.s\tnfrm=%d,\n", indent, "", aev.nfrm);
    printf("%*.s\trtel.irpt=%d,\n", indent, "", aev.rtel.irpt);
    printf("%*.s\trtel.dwrOffset=%ld,\n", indent, "", aev.rtel.dwrOffset);
    printf("%*.s\trtel.dnfrm=%d,\n", indent, "", aev.rtel.dnfrm);

    indent += 8;

    switch (aev.aet)
    {
    case aetActn:
        Action aevactn;
        ulong grfactn;
        pggaev->Get(iaev, &aevactn);
        printf("%*.sAction(\n", indent, "");
        printf("%*.s\tanid=%d,\n", indent, "", aevactn.anid);
        printf("%*.s\tceln=%d\n", indent, "", aevactn.celn);
        printf("%*.s)\n", indent, "");
        break;

    case aetAdd:
        Add aevadd;
        RouteDistancePoint rpt;

        // Set the translation for the subroute
        pggaev->Get(iaev, &aevadd);
        printf("%*.sAdd(\n", indent, "");
        printf("%*.s\tdxr=%ld,\n", indent, "", aevadd.dxr);
        printf("%*.s\tdyr=%ld,\n", indent, "", aevadd.dyr);
        printf("%*.s\tdzr=%ld\n", indent, "", aevadd.dzr);
        printf("%*.s)\n", indent, "");
        break;

    case aetRem:
        printf("%*.sRemove()\n", indent, "");
        break;

    case aetCost:
        Costume aevcost;
        pggaev->Get(iaev, &aevcost);
        printf("%*.sCostume()\n", indent, "");
        break;

    case aetRotF: {
        BMAT34 bmat34fwd;
        // Actors are xformed in _FDoFrm, Rotate or Scale
        pggaev->Get(iaev, &bmat34fwd);
        printf("%*.sRotF(bmat34fwd)\n", indent, "");
        break;
    }

    case aetRotH: {
        BMAT34 bmat34fwd;
        // Actors are xformed in _FDoFrm, Rotate or Scale
        pggaev->Get(iaev, &bmat34fwd);
        printf("%*.sRotH(bmat34fwd)\n", indent, "");
        break;
    }

    case aetPull: {
        // Actors are xformed in _FDoFrm, Rotate or Scale
        Stretch stretch;
        pggaev->Get(iaev, &stretch);
        printf("%*.sPull()\n", indent, "");
        break;
    }

    case aetSize: {
        // Actors are xformed in _FDoFrm, Rotate or Scale
        BRS scale;
        pggaev->Get(iaev, &scale);
        printf("%*.sSize()\n", indent, "");
        break;
    }

    case aetStep: { // Exists for timing control (eg walk in place)
        BRS dwrStep;
        pggaev->Get(iaev, &dwrStep);
        // Force the location to the step event
        // Avoids incorrect event ordering on static segments
        if (rZero == dwrStep)
        {
            // _rtelCur = aev.rtel;
            // _GetXyzFromRtel(&_rtelCur, &_xyzCur);
        }
        printf("%*.sStep()\n", indent, "");
        break;
    }

    case aetFreeze: {
        int32_t fFrozen; //_fFrozen is a bit
        pggaev->Get(iaev, &fFrozen);
        // _fFrozen = FPure(fFrozen);
        printf("%*.sFreeze()\n", indent, "");
        break;
    }

    case aetTweak: {
        RoutePoint xyzCur;
        pggaev->Get(iaev, &xyzCur);
        // The actual locating of the actor is done in _FDoFrm or FTweakRoute
        printf("%*.sTweak()\n", indent, "");
        break;
    }

    case aetSnd:
        printf("%*.sSound()\n", indent, "");
        break;

    

    case aetMove: {
        RoutePoint dxyz;
        pggaev->Get(iaev, &dxyz);
        printf("%*.sMove(\n", indent, "");
        printf("%*.s\tdxyz.dxr=%ld\n", indent, "", dxyz.dxr);
        printf("%*.s\tdxyz.dxr=%ld\n", indent, "", dxyz.dyr);
        printf("%*.s\tdxyz.dxr=%ld\n", indent, "", dxyz.dzr);
        printf("%*.s)\n", indent, "");
        break;
    }


    default:
        printf("%*.sUnknown ActorEventType\n", indent, "");
    }

    indent -= 8;

    printf("%*.s)\n", indent, "");

}

void DumpActorEvents(PChunkyFile pcfl, PMSNK pmsnk, PMSNK pmsnkError, ChunkNumber cno)
{
    ChildChunkIdentification kid;
    printf("\t\t\t\t\tactor_events = [\n");

    //
    // Count the number of scenes in the movie
    //
    ChildChunkID chid;
    for (chid = 0; pcfl->FGetKidChidCtg(kctgActr, cno, chid, kctgGgae, &kid); chid++)
    {
        PGeneralGroup pggaev = pvNil;
        DataBlock data_block; 

        pcfl->FFind(kctgGgae, kid.cki.cno, &data_block);
        short bo;

        pggaev = GeneralGroup::PggRead(&data_block, &bo);

        long iaev;
        Base aev;

        printf("%*.s// length: %d\n", 48, "", pggaev->IvMac());

        for (iaev = 0; iaev < pggaev->IvMac(); iaev++)
        {
            

            DumpActorEvent(pcfl, pmsnk, pmsnkError, pggaev, iaev);
        }
    }
    printf("\t\t\t\t\t]\n");
}

static MMActorPath *ReadActorPath(DataBlock &block)
{
    const auto allocator = CollectionAllocator();
    const MMActorPathFactory factory = {&allocator, DebugShip(1, 0)};
    return mm_actor_block_path(block.CoreBlock(), nullptr, KauaiDecodeBlockHandle, &factory);
}

void DumpActorsPath(PChunkyFile pcfl, PMSNK pmsnk, PMSNK pmsnkError, PDataBlock pdata_block)
{
    int indent = 40;

    printf("%*.s" "path = [\n", indent, "");
    MMActorPath *path = ReadActorPath(*pdata_block);
    if (!path)
        return;
    const MMI32 count = mm_actor_path_count(path);
    printf("%*.s" "\t//length of path: %d\n", indent, "", count);

    indent += 8;
    for (MMI32 irdp = 0; irdp < count; ++irdp)
    {
        MMActorRoutePoint rdp;
        mm_actor_path_get(path, irdp, &rdp);
        printf("%*.s" "RouteDistancePoint(\n", indent, "");
        printf("%*.s" "\t{x=%d, y=%d, z=%d},\n", indent, "", rdp.xyz.dxr, rdp.xyz.dyr, rdp.xyz.dzr);
        printf("%*.s" "\tdwr=%d\n", indent, "", rdp.dwr);
        printf("%*.s" ")\n", indent, "");
    }
    mm_actor_path_release(path);
    indent -= 8;
    
    printf("%*.s" "]\n", indent, "");
}

void DumpSceneActors(PChunkyFile pcfl, PMSNK pmsnk, PMSNK pmsnkError, ChunkNumber cno)
{
    ChildChunkIdentification kid;
    printf("\t\t\tactors = [\n");

    //
    // Count the number of scenes in the movie
    //
    ChildChunkID chid;
    for (chid = 0; pcfl->FGetKidChidCtg(kctgScen, cno, chid, kctgActr, &kid); chid++)
    {
        printf("\t\t\t\tActor(\n");
        DataBlock data_block; 
        pcfl->FFind(kctgPath, kid.cki.cno, &data_block);

        DumpActorsPath(pcfl, pmsnk, pmsnkError, &data_block);
        DumpActorEvents(pcfl, pmsnk, pmsnkError, kid.cki.cno);
        printf("\t\t\t\t)\n");
    }
    printf("\t\t\t]\n");
}


void DumpScenes(PChunkyFile pcfl, PMSNK pmsnk, PMSNK pmsnkError)
{
    
    ChildChunkIdentification kid;
    ChunkNumber cno = 0;
    printf("\tscenes = [\n");

    //
    // Count the number of scenes in the movie
    //
    ChildChunkID chid;
    for (chid = 0; pcfl->FGetKidChidCtg(kctgMvie, cno, chid, kctgScen, &kid); chid++)
    {
        SceneOnFile scenh;
        DataBlock data_block; 
        pcfl->FFind(kctgScen, kid.cki.cno, &data_block);

        if ( !data_block.FReadRgb(&scenh, size(SceneOnFile), 0)) {
            goto LFail;
        }

            printf("\t\tScene(\n");
            printf("\t\t\tbo=%d,\n", scenh.bo);
            printf("\t\t\tosk=%d,\n", scenh.osk);
            printf("\t\t\tnfrmFirst=%d,\n", scenh.nfrmFirst);
            printf("\t\t\tnfrmLast=%d,\n", scenh.nfrmLast);
            printf("\t\t\ttrans=%d\n", scenh.trans);
            
            DumpSceneEvents(pcfl, pmsnk, pmsnkError, kid.cki.cno);
            DumpFrameEvents(pcfl, pmsnk, pmsnkError, kid.cki.cno);
            DumpSceneActors(pcfl, pmsnk, pmsnkError, kid.cki.cno);

            printf("\t\t)\n");
    }

LFail:
    puts("\t]");
}

/***************************************************************************
    Decompile a chunky file.
***************************************************************************/
bool MovieDecompiler::FDecompileMovie(PChunkyFile pcflSrc, PMSNK pmsnk, PMSNK pmsnkError)
{
    DataBlock data_block;
    MovieFilePrefix mfp;
    if (!pcflSrc->FFind(kctgMvie, movie_chunk_number, &data_block) ||
        !data_block.FUnpackData() || data_block.Cb() < sizeof(mfp) ||
        !data_block.FReadRgb(&mfp, sizeof(mfp), 0))
    {
        pmsnkError->ReportLine(PszLit("Couldn't read movie header"));
        return false;
    }

    String movie_name;
    pcflSrc->FGetName(kctgMvie, movie_chunk_number, &movie_name);

    printf("Movie(\n");
    printf("\tname=\"%s\",\n", movie_name.Psz());
    printf("\tbo=%d,\n", mfp.bo);
    printf("\tosk=%d,\n", mfp.osk);
    printf("\tdver={swCur=%d, swBack=%d}\n", mfp.dver._swCur, mfp.dver._swBack);

    const bool sources = DumpMovieTable(pcflSrc->ReadOwner(), MM_MOVIE_LIST_SOURCES, pmsnkError);
    const bool rollcall = DumpMovieTable(pcflSrc->ReadOwner(), MM_MOVIE_LIST_ROLLCALL, pmsnkError);

    DumpScenes(pcflSrc, pmsnk, pmsnkError);

    printf(")\n");

    return sources && rollcall;
}

namespace {

MMChunkyBodyResult DumpMovieBody(void *context, const MMChunkEntry *entry)
{
    auto archive = static_cast<PChunkyFile>(context);
    DataBlock blck;
    const auto ctg = entry->type;
    const auto load = [&] { return archive->FFind(ctg, entry->number, &blck); };

    SceneOnFile scenh;
    short bo;
    PGeneralGroup pggsevFrm;
    long isevFrm;
    SceneEvent sev;
    PGeneralGroup pggsevStart;
    long isevStart;

    switch (ctg)
    {
    case kctgThumbMbmp:
        printf("PACK BITMAP( 0, 0, 0 ) \"thumbnail.mbmp\"\n");
        return MM_CHUNKY_BODY_WRITTEN;

    case kctgScen:
        if (!load() || !blck.FReadRgb(&scenh, size(SceneOnFile), 0))
            return MM_CHUNKY_BODY_STOP;

        //
        // Check header for byte swapping
        //
        if (scenh.bo == kboOther)
        {
            SwapBytesBom(&scenh, kbomScenh);
        }
        else
        {
            Assert(scenh.bo == kboCur, "Bad Chunky file");
        }

        // printf("block size: %ld\n", blck.Cb());
        // printf("block size: %ld\n", size(SceneOnFile));

        printf("\tScene(\n");
        printf("\t\tbo=%d,\n", scenh.bo);
        printf("\t\tosk=%d,\n", scenh.osk);
        printf("\t\tnfrmFirst=%d,\n", scenh.nfrmFirst);
        printf("\t\tnfrmLast=%d,\n", scenh.nfrmLast);
        printf("\t\ttrans=%d\n", scenh.trans);
        printf("\t)\n");

        return MM_CHUNKY_BODY_WRITTEN;

    case kctgPath: {
        if (!load())
            return MM_CHUNKY_BODY_ERROR;
        MMActorPath *path = ReadActorPath(blck);
        if (!path)
            return MM_CHUNKY_BODY_ERROR;
        const MMI32 count = mm_actor_path_count(path);
        for (MMI32 irdp = 0; irdp < count; ++irdp)
        {
            MMActorRoutePoint rdp;
            mm_actor_path_get(path, irdp, &rdp);
            printf("\t// %d\n", irdp);
            printf("\tRouteDistancePoint(\n");
            printf("\t\t{x=%d, y=%d, z=%d},\n", rdp.xyz.dxr, rdp.xyz.dyr, rdp.xyz.dzr);
            printf("\t\tdwr=%d\n", rdp.dwr);
            printf("\t)\n");
        }
        mm_actor_path_release(path);
        return MM_CHUNKY_BODY_WRITTEN;
    }

    case kctgGgae:
        Bug("TODO");
        return MM_CHUNKY_BODY_WRITTEN;

    case kctgActr: {
        MMActorHeader actf;
        if (!load() || !mm_actor_block_header(blck.CoreBlock(), nullptr, KauaiDecodeBlockHandle, &actf))
            return MM_CHUNKY_BODY_ERROR;

        printf("\tActor(\n");
        printf("\t\tbo=%d,\n", actf.order);
        printf("\t\tosk=%d,\n", actf.system);

        printf("\t\tRoutePoint(\n");
        printf("\t\t\tdxyzFullRte.dxr=%ld,\n", static_cast<long>(mm_signed_word(actf.translation[0])));
        printf("\t\t\tdxyzFullRte.dyr=%ld,\n", static_cast<long>(mm_signed_word(actf.translation[1])));
        printf("\t\t\tdxyzFullRte.dzr=%ld\n", static_cast<long>(mm_signed_word(actf.translation[2])));
        printf("\t\t)\n");

        printf("\t\tarid=%d,\n", actf.actor_id);
        printf("\t\tnfrmFirst=%d,\n", actf.first_frame);
        printf("\t\tnfrmLast=%d,\n", actf.last_frame);

        printf("\t\tTAG(\n");
        printf("\t\t\ttagTmpl.cno=%d,\n", mm_signed_word(actf.template_number));

        String template_tag;
        template_tag.FFormatSz(PszLit("%f"), actf.template_type);
        printf("\t\t\ttagTmpl='%s',\n", template_tag.Psz());

        printf("\t\t\ttagTmpl._pcrfPad=%u,\n", actf.wire_pointer_pad);
        printf("\t\t\ttagTmpl.sid=%d\n", actf.source_id);
        printf("\t\t)\n");

        printf("\t)\n");
        return MM_CHUNKY_BODY_WRITTEN;
    }

    case kctgMvie: {
        MovieFilePrefix mfp;
        if (!load())
            return MM_CHUNKY_BODY_ERROR;
        blck.FReadRgb(&mfp, size(MovieFilePrefix), 0);
        printf("\tMovie(\n");
        printf("\t\tbo=%d,\n", mfp.bo);
        printf("\t\tosk=%d,\n", mfp.osk);
        printf("\t\tdver={swCur=%d, swBack=%d}\n", mfp.dver._swCur, mfp.dver._swBack);
        printf("\t)\n");
        return MM_CHUNKY_BODY_WRITTEN;
    }

    case kctgFrmGg:
        if (!load() || pvNil == (pggsevFrm = GeneralGroup::PggRead(&blck, &bo)))
        {
            printf("fail\n");
            return MM_CHUNKY_BODY_STOP;
        }

        printf("// length: %d\n", pggsevFrm->IvMac());
        for (isevFrm = 0; isevFrm < pggsevFrm->IvMac(); isevFrm++)
        {
            // pggsevFrm->Get(isevFrm, &sev);
            sev = *(PSEV)pggsevFrm->QvFixedGet(isevFrm);

            printf("\tFrameEvent(\n");
            printf("\t\tnfrm=%d,\n", sev.nfrm);
            printf("\t\tsevt=%d,\n", sev.sevt);

            switch (sev.sevt)
            {
            case sevtPlaySnd: {
                // PSceneSoundEvent psse;

                // printf("sevtPlaySnd\n");

                // psse = SceneSoundEvent::PsseDupFromGg(pggsevFrm, isevFrm);
                // if (pvNil == psse)
                // {
                //     return MM_CHUNKY_BODY_STOP;
                // }
                printf("sevtPlaySnd\n");
                break;
            }

            case sevtChngCamera: {
                // long iangle;
                // iangle = *(*long)pggsevFrm->QvGet(isevFrm);
                printf("sevtChngCamera\n");
                break;
            }

            case sevtPause: {
                // SceneEventPause sevp;
                // sevp = *(*SceneEventPause)pggsevFrm->QvGet(isevFrm);
                printf("sevtPause\n");
                break;
            }

            case sevtAddActr:
            case sevtSetBkgd:
            case sevtAddTbox:
            default:
                Assert(0, "Bad event in frame event list");
                break;
            }

            printf("\t)\n");
            // printf("\t// %d\n", irdp);
            // printf("\tRouteDistancePoint(\n");
            // printf("\t\t{x=%d, y=%d, z=%d}\n", rdp.xyz.dxr, rdp.xyz.dyr, rdp.xyz.dzr);
            // printf("\t\tdwr=%d;\n", rdp.dwr);
            // printf("\t)\n");
        }

        ReleasePpo(&pggsevFrm);
        return MM_CHUNKY_BODY_WRITTEN;

    case kctgStartGg:
        if (!load() || pvNil == (pggsevStart = GeneralGroup::PggRead(&blck, &bo)))
        {
            printf("fail\n");
            return MM_CHUNKY_BODY_STOP;
        }

        printf("// length: %d\n", pggsevStart->IvMac());
        for (isevStart = 0; isevStart < pggsevStart->IvMac(); isevStart++)
        {
            // pggsevFrm->Get(isevStart, &sev);
            sev = *(PSEV)pggsevStart->QvFixedGet(isevStart);
            printf("\tSceneEvent(\n");
            printf("\t\tnfrm=%d,\n", sev.nfrm);

            switch (sev.sevt) {
                case sevtAddActr:
                    printf("\t\tsevt=sevtAddActr,\n");
                    break;

                case sevtSetBkgd: {
                    printf("\t\tsevt=sevtSetBkgd,\n");
                    TAG tag;
                    tag = *(PTAG)pggsevStart->QvGet(isevStart);
                    printf("\t\tTAG(\n");
                    printf("\t\t\tcno=%u,\n", tag.cno);

                    String background_tag;
                    background_tag.FFormatSz(PszLit("%f"), tag.ctg);
                    printf("\t\t\tctg='%s',\n", background_tag.Psz());

                    printf("\t\t\tpcrf=%p,\n", static_cast<void *>(tag.cache));
                    printf("\t\t\tsig=%lu\n", tag.sid);
                    printf("\t\t)\n");

                    break;
                }

                case sevtChngCamera: {
                    int32_t iangle;
                    iangle = *(int32_t*)pggsevStart->QvGet(isevStart);
                    printf("\t\tsevt=sevtChngCamera,\n");
                    printf("\t\tiangle=%d\n", iangle);
                    break;
                }

                case sevtAddTbox:
                    printf("\t\tsevt=sevtAddTbox\n");
                    break;

                case sevtPause:
                case sevtPlaySnd:
                default:
                    Assert(0, "Bad event in frame event list");
                    break;
            }

            printf("\t)\n");
        //     // printf("\t// %d\n", irdp);
        //     // printf("\tRouteDistancePoint(\n");
        //     // printf("\t\t{x=%d, y=%d, z=%d}\n", rdp.xyz.dxr, rdp.xyz.dyr, rdp.xyz.dzr);
        //     // printf("\t\tdwr=%d;\n", rdp.dwr);
        //     // printf("\t)\n");
        }

        ReleasePpo(&pggsevStart);
        return MM_CHUNKY_BODY_WRITTEN;

    case kctgTmpl:
        printf("4 char tag %d\n", ctg);
        return MM_CHUNKY_BODY_FALLBACK;
    }
    return MM_CHUNKY_BODY_FALLBACK;
}

} // namespace

bool MovieDecompiler::FDecompile(PChunkyFile pcflSrc, PMSNK pmsnk, PMSNK pmsnkError)
{
    AssertThis(0);
    AssertPo(pcflSrc, 0);
    const MMChunkyDecompileHooks hooks = {pcflSrc, DumpMovieBody};
    _chse.Init(pmsnk, pmsnkError);
    _fError = !_chse.FDumpArchive(pcflSrc->ReadOwner(), &hooks, false);
    _chse.Uninit();
    return !_fError;
}
