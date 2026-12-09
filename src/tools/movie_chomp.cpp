#include "movie_chomp.h"
#include "handle_services.h"
#include "movie_archive_host.h"
#include "mm/actor_persistence.h"
#include "mm/chunky_decompile.h"
#include "mm/movie_listing.h"
#include "mm/movie_session.h"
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

static bool DumpMovieTable(MMChunkOwnerRead *reader, MMU32 movie, MMMovieListingTable kind, PMSNK errors)
{
    const MMStringReadProfile text = {sizeof(achar), koskCur, KauaiArchiveConvertText, nullptr};
    const bool sources = kind == MM_MOVIE_LIST_SOURCES;
    puts(sources ? "\tsource_list = {" : "\trollcall = {");
    const int result = mm_movie_list_table(reader, movie, kind, &text,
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

struct EventListingOutput
{
    bool structured;
    bool beganGroup;
};

static const char *SceneEventName(MMI32 kind)
{
    switch (kind)
    {
    case MM_SCENE_ADD_ACTOR: return "sevtAddActr";
    case MM_SCENE_ADD_TEXT: return "sevtAddTbox";
    case MM_SCENE_SET_BACKGROUND: return "sevtSetBkgd";
    case MM_SCENE_CHANGE_CAMERA: return "sevtChngCamera";
    case MM_SCENE_PLAY_SOUND: return "sevtPlaySnd";
    case MM_SCENE_PAUSE: return "sevtPause";
    }
    return "unknown";
}

static void DumpStartEvent(void *context, const MMMovieSceneEvent *event)
{
    const auto &output = *static_cast<const EventListingOutput *>(context);
    const char *indent = output.structured ? "\t\t\t\t" : "\t";
    printf("%sSceneEvent(\n", indent);
    printf("%s\tnfrm=%d,\n", indent, static_cast<int>(event->frame));
    printf("%s\tsevt=%s%s\n", indent, SceneEventName(event->kind), event->kind == MM_SCENE_ADD_TEXT ? "" : ",");
    switch (event->kind)
    {
    case MM_SCENE_SET_BACKGROUND: {
        MMTag tag;
        mm_movie_scene_event_tag(event, &tag);
        String name;
        name.FFormatSz(PszLit("%f"), static_cast<LegacyUlong>(tag.type));
        char text[kcchTotSz];
        name.GetSzs(text);
        printf("%s\tTAG(\n", indent);
        printf("%s\t\tcno=%u,\n", indent, static_cast<unsigned>(tag.number));
        printf("%s\t\tctg='%s',\n", indent, text);
        printf("%s\t\tsig=%ld\n", indent, static_cast<long>(tag.sid));
        printf("%s\t)\n", indent);
        break;
    }
    case MM_SCENE_CHANGE_CAMERA:
        printf("%s\tiangle=%ld\n", indent, static_cast<long>(mm_signed_word(mm_movie_scene_event_word(event, 0))));
        break;
    case MM_SCENE_ADD_ACTOR:
    case MM_SCENE_ADD_TEXT:
        if (output.structured)
            printf("%s\tchid=%u\n", indent, static_cast<unsigned>(mm_movie_scene_event_word(event, 0)));
        break;
    }
    printf("%s)\n", indent);
}

static void DumpEventGroupLength(void *context, MMU32 count)
{
    auto &output = *static_cast<EventListingOutput *>(context);
    if (output.structured && output.beganGroup)
        printf("                        ");
    printf("%s// length: %u\n", output.structured ? " " : "", static_cast<unsigned>(count));
    output.beganGroup = true;
}

static void DumpFrameEvent(void *context, const MMMovieSceneEvent *event)
{
    const auto &output = *static_cast<const EventListingOutput *>(context);
    const char *indent = output.structured ? "                                " : "\t";
    const char *field = output.structured ? "                                        " : "\t\t";
    printf("%sFrameEvent(\n", indent);
    printf("%snfrm=%d,\n", field, static_cast<int>(event->frame));
    printf("%ssevt=%d,\n", field, static_cast<int>(event->kind));
    if (output.structured && event->kind == MM_SCENE_CHANGE_CAMERA)
        printf("%ssevtChngCamera angle=%ld\n", field, static_cast<long>(mm_signed_word(mm_movie_scene_event_word(event, 0))));
    else
        printf("%s%s\n", output.structured ? field : "", SceneEventName(event->kind));
    printf("%s)\n", indent);
}

static void ReportEventGroupError(PMSNK errors, bool start)
{
    if (errors)
        errors->ReportLine(start ? PszLit("Couldn't read scene start events") : PszLit("Couldn't read scene frame events"));
}

static bool DumpSceneEventGroups(MMChunkOwnerRead *reader, MMU32 number, PMSNK errors)
{
    EventListingOutput output = {true, false};
    const MMMovieEventListing starts = {&output, nullptr, DumpStartEvent};
    const MMMovieEventListing frames = {&output, DumpEventGroupLength, DumpFrameEvent};
    printf("\t\t\tscene_events = [\n");
    const bool startOk = mm_movie_list_scene_events(reader, number, 1, &starts) == MM_MOVIE_OK;
    printf("\t\t\t]\n");
    printf("                        frame_events = [");
    const bool frameOk = mm_movie_list_scene_events(reader, number, 0, &frames) == MM_MOVIE_OK;
    if (output.beganGroup)
        printf("                        ");
    printf("]\n");
    if (!startOk)
        ReportEventGroupError(errors, true);
    if (!frameOk)
        ReportEventGroupError(errors, false);
    return startOk && frameOk;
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


static int AuthoredByteOrder(int bigEndian)
{
    const unsigned short native = 1;
    const bool nativeBig = *reinterpret_cast<const unsigned char *>(&native) == 0;
    return (bigEndian != 0) == nativeBig ? kboCur : kboOther;
}

struct SceneListingOutput
{
    PChunkyFile archive;
    PMSNK output;
    PMSNK errors;
    bool eventsValid;
};

static void DumpListedScene(void *context, MMU32 number, const MMSceneHeader *header)
{
    auto &listing = *static_cast<SceneListingOutput *>(context);
    printf("\t\tScene(\n");
    printf("\t\t\tbo=%d,\n", AuthoredByteOrder(header->big_endian));
    printf("\t\t\tosk=%d,\n", header->system);
    printf("\t\t\tnfrmFirst=%d,\n", static_cast<int>(header->first_frame));
    printf("\t\t\tnfrmLast=%d,\n", static_cast<int>(header->last_frame));
    printf("\t\t\ttrans=%d\n", static_cast<int>(header->transition));
    if (!DumpSceneEventGroups(listing.archive->ReadOwner(), number, listing.errors))
        listing.eventsValid = false;
    DumpSceneActors(listing.archive, listing.output, listing.errors, number);
    printf("\t\t)\n");
}

bool MovieDecompiler::FDecompileMovie(PChunkyFile pcflSrc, PMSNK pmsnk, PMSNK pmsnkError)
{
    auto reader = pcflSrc->ReadOwner();
    const auto graph = mm_movie_owner_graph(reader);
    MMU32 movie = 0xffffffffUL;
    MMMovieHeader header;
    if (mm_movie_graph_root(&graph, nullptr, &movie, &header) != MM_MOVIE_OK)
    {
        pmsnkError->ReportLine(PszLit("Couldn't read movie header"));
        return false;
    }

    String movie_name;
    pcflSrc->FGetName(kctgMvie, movie, &movie_name);

    printf("Movie(\n");
    printf("\tname=\"%s\",\n", movie_name.Psz());
    printf("\tbo=%d,\n", AuthoredByteOrder(header.big_endian));
    printf("\tosk=%d,\n", header.system);
    printf("\tdver={swCur=%d, swBack=%d}\n", header.current_version, header.backward_version);

    const bool sources = DumpMovieTable(reader, movie, MM_MOVIE_LIST_SOURCES, pmsnkError);
    const bool rollcall = DumpMovieTable(reader, movie, MM_MOVIE_LIST_ROLLCALL, pmsnkError);

    SceneListingOutput listing = {pcflSrc, pmsnk, pmsnkError, true};
    printf("\tscenes = [\n");
    const bool scenes = mm_movie_list_scenes(reader, movie, DumpListedScene, &listing) == MM_MOVIE_OK;
    printf("\t]\n)\n");
    if (!scenes)
        pmsnkError->ReportLine(PszLit("Couldn't read scene header"));
    return sources && rollcall && scenes && listing.eventsValid;
}

namespace {

struct MovieBodyOutput
{
    PChunkyFile archive;
    PMSNK errors;
};

MMChunkyBodyResult DumpMovieBody(void *context, const MMChunkEntry *entry)
{
    const auto &body = *static_cast<const MovieBodyOutput *>(context);
    auto archive = body.archive;
    DataBlock blck;
    const auto ctg = entry->type;
    const auto load = [&] { return archive->FFind(ctg, entry->number, &blck); };

    switch (ctg)
    {
    case kctgThumbMbmp:
        printf("PACK BITMAP( 0, 0, 0 ) \"thumbnail.mbmp\"\n");
        return MM_CHUNKY_BODY_WRITTEN;

    case kctgScen: {
        MMSceneHeader header;
        if (mm_movie_list_scene_header(archive->ReadOwner(), entry->number, &header) != MM_MOVIE_OK)
            return MM_CHUNKY_BODY_STOP;
        printf("\tScene(\n");
        printf("\t\tbo=%d,\n", kboCur);
        printf("\t\tosk=%d,\n", header.system);
        printf("\t\tnfrmFirst=%d,\n", static_cast<int>(header.first_frame));
        printf("\t\tnfrmLast=%d,\n", static_cast<int>(header.last_frame));
        printf("\t\ttrans=%d\n", static_cast<int>(header.transition));
        printf("\t)\n");
        return MM_CHUNKY_BODY_WRITTEN;
    }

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
    case kctgStartGg: {
        const bool start = ctg == kctgStartGg;
        EventListingOutput output = {false, false};
        const MMMovieEventListing listing = {&output, DumpEventGroupLength, start ? DumpStartEvent : DumpFrameEvent};
        if (mm_movie_list_event_chunk(archive->ReadOwner(), entry->number, start, &listing) == MM_MOVIE_OK)
            return MM_CHUNKY_BODY_WRITTEN;
        ReportEventGroupError(body.errors, start);
        return MM_CHUNKY_BODY_ERROR;
    }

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
    MovieBodyOutput body = {pcflSrc, pmsnkError};
    const MMChunkyDecompileHooks hooks = {&body, DumpMovieBody};
    _chse.Init(pmsnk, pmsnkError);
    _fError = !_chse.FDumpArchive(pcflSrc->ReadOwner(), &hooks, false);
    _chse.Uninit();
    return !_fError;
}
