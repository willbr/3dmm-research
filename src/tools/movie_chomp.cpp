#include "movie_chomp.h"
#include "chcm.h"
#include "mssio.h"
#include "movie_archive_host.h"
#include "private_archive_host.h"
#include "mm/actor_motion.h"
#include "mm/chunky_decompile.h"
#include "mm/movie_listing.h"
#include "mm/movie_session.h"
#include "mm/movie_title.h"
#include "mm/template_create.h"
#include "mm/wide.h"
#include <stdio.h>
#include <cstring>

ASSERTNAME
using namespace Chunky;

/*

SCEN
|-- THUM
|-- GGST SceneEvents
|-- GGFT FrameEvents
|-- ACTR
    |-- PATH
    |-- GGAE ActorEvents

*/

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
        const bool compiled = chcm.FCompileFile(&fniSrc, &fniDst, &mssioError);
        FileObject::ShutDown();
        return !compiled;
    }
    else
    {
        const auto profile = KauaiChunkArchiveProfile();
        auto source = fniSrc.CoreValue();
        auto archive = mm_chunk_archive_open_named(&profile, &source, 0, nullptr, KauaiReportChunkConstructionIssue);
        if (!archive)
        {
            fprintf(stderr, "Couldn't open source file as a chunky file\n\n");
            goto LUsage;
        }

        MovieDecompiler chdc;
        MessageSinkFile destination;
        const bool ready = fniDst.Ftg() == ftgNil || destination.FCreate(&fniDst);
        if (!ready)
            fprintf(stderr, "Couldn't create destination file\n\n");
        const bool listed = ready && chdc.FDecompileMovie(mm_chunk_archive_reader(archive), &mssioError);
        destination.SetFile(nullptr);

        const bool closed = mm_chunk_archive_close(archive) == MM_CHUNK_OK;
        FileObject::ShutDown();
        return !(listed && closed);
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

static void DumpActorEvent(const MMActorEventTable *events, MMU32 index)
{
    MMActorEvent event;
    mm_actor_events_get_fixed(events, index, &event);
    const int indent = 48;
    const int detail = indent + 8;
    printf("%*sActorEvent(\n", indent, "");
    printf("%*s\tnfrm=%d,\n", indent, "", static_cast<int>(event.nfrm));
    printf("%*s\trtel.irpt=%d,\n", indent, "", static_cast<int>(event.rtel.irpt));
    printf("%*s\trtel.dwrOffset=%ld,\n", indent, "", static_cast<long>(event.rtel.dwrOffset));
    printf("%*s\trtel.dnfrm=%d,\n", indent, "", static_cast<int>(event.rtel.dnfrm));

    switch (event.aet)
    {
    case MM_ACTOR_ACTION: {
        MMI32 action[2];
        mm_actor_events_get_payload(events, index, action);
        printf("%*sAction(\n", detail, "");
        printf("%*s\tanid=%d,\n", detail, "", static_cast<int>(action[0]));
        printf("%*s\tceln=%d\n", detail, "", static_cast<int>(action[1]));
        printf("%*s)\n", detail, "");
        break;
    }
    case MM_ACTOR_ADD:
    case MM_ACTOR_MOVE: {
        const bool add = event.aet == MM_ACTOR_ADD;
        MMI32 translation[3];
        std::memcpy(translation, mm_actor_events_payload(events, index, nullptr), sizeof(translation));
        printf("%*s%s(\n", detail, "", add ? "Add" : "Move");
        printf("%*s\t%s=%ld%s\n", detail, "", add ? "dxr" : "dxyz.dxr", static_cast<long>(translation[0]), add ? "," : "");
        printf("%*s\t%s=%ld%s\n", detail, "", add ? "dyr" : "dxyz.dxr", static_cast<long>(translation[1]), add ? "," : "");
        printf("%*s\t%s=%ld\n", detail, "", add ? "dzr" : "dxyz.dxr", static_cast<long>(translation[2]));
        printf("%*s)\n", detail, "");
        break;
    }
    case MM_ACTOR_REMOVE: printf("%*sRemove()\n", detail, ""); break;
    case MM_ACTOR_COSTUME: printf("%*sCostume()\n", detail, ""); break;
    case MM_ACTOR_ROTATE_FORWARD: printf("%*sRotF(bmat34fwd)\n", detail, ""); break;
    case MM_ACTOR_ROTATE_HERE: printf("%*sRotH(bmat34fwd)\n", detail, ""); break;
    case MM_ACTOR_STRETCH: printf("%*sPull()\n", detail, ""); break;
    case MM_ACTOR_SIZE: printf("%*sSize()\n", detail, ""); break;
    case MM_ACTOR_STEP: printf("%*sStep()\n", detail, ""); break;
    case MM_ACTOR_FREEZE: printf("%*sFreeze()\n", detail, ""); break;
    case MM_ACTOR_TWEAK: printf("%*sTweak()\n", detail, ""); break;
    case MM_ACTOR_SOUND: printf("%*sSound()\n", detail, ""); break;
    }
    printf("%*s)\n", indent, "");
}

static void DumpActorEventGroup(void *, const MMActorEventTable *events)
{
    const MMI32 count = mm_actor_events_count(events);
    printf("%*s// length: %d\n", 48, "", static_cast<int>(count));
    for (MMI32 index = 0; index < count; ++index)
        DumpActorEvent(events, index);
}

static void DumpActorRoute(void *context, const MMActorPath *path)
{
    const bool detached = *static_cast<const bool *>(context);
    const char *indent = detached ? "\t" : "                                                ";
    const MMI32 count = mm_actor_path_count(path);
    if (!detached)
        printf("%*s\t//length of path: %d\n", 40, "", static_cast<int>(count));
    for (MMI32 index = 0; index < count; ++index)
    {
        MMActorRoutePoint point;
        mm_actor_path_get(path, index, &point);
        if (detached)
            printf("\t// %d\n", static_cast<int>(index));
        printf("%sRouteDistancePoint(\n", indent);
        printf("%s\t{x=%d, y=%d, z=%d},\n", indent,
               static_cast<int>(point.xyz.dxr), static_cast<int>(point.xyz.dyr), static_cast<int>(point.xyz.dzr));
        printf("%s\tdwr=%d\n", indent, static_cast<int>(point.dwr));
        printf("%s)\n", indent);
    }
}

static void ReportActorTrackError(PMSNK errors, bool path)
{
    if (errors)
        errors->ReportLine(path ? PszLit("Couldn't read actor route") : PszLit("Couldn't read actor events"));
}

struct ActorListingOutput
{
    MMChunkOwnerRead *reader;
    PMSNK errors;
    bool valid;
};

static void DumpListedActor(void *context, MMU32 number)
{
    auto &output = *static_cast<ActorListingOutput *>(context);
    printf("\t\t\t\tActor(\n");
    printf("%*spath = [\n", 40, "");
    bool detached = false;
    const bool path = mm_movie_list_actor_path(output.reader, number, 0, DumpActorRoute, &detached) == MM_MOVIE_OK;
    printf("%*s]\n", 40, "");
    printf("\t\t\t\t\tactor_events = [\n");
    const bool events = mm_movie_list_actor_events(output.reader, number, DumpActorEventGroup, nullptr) == MM_MOVIE_OK;
    printf("\t\t\t\t\t]\n\t\t\t\t)\n");
    if (!path)
        ReportActorTrackError(output.errors, true);
    if (!events)
        ReportActorTrackError(output.errors, false);
    output.valid = output.valid && path && events;
}

static bool DumpSceneActors(MMChunkOwnerRead *reader, MMU32 scene, PMSNK errors)
{
    ActorListingOutput output = {reader, errors, true};
    printf("\t\t\tactors = [\n");
    const bool actors = mm_movie_list_scene_actors(reader, scene, DumpListedActor, &output) == MM_MOVIE_OK;
    printf("\t\t\t]\n");
    if (!actors)
        errors->ReportLine(PszLit("Couldn't read scene actors"));
    return actors && output.valid;
}

static int AuthoredByteOrder(int bigEndian)
{
    const unsigned short native = 1;
    const bool nativeBig = *reinterpret_cast<const unsigned char *>(&native) == 0;
    return (bigEndian != 0) == nativeBig ? kboCur : kboOther;
}

struct SceneListingOutput
{
    MMChunkOwnerRead *reader;
    PMSNK errors;
    bool contentsValid;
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
    const bool events = DumpSceneEventGroups(listing.reader, number, listing.errors);
    const bool actors = DumpSceneActors(listing.reader, number, listing.errors);
    listing.contentsValid = listing.contentsValid && events && actors;
    printf("\t\t)\n");
}

bool MovieDecompiler::FDecompileMovie(MMChunkOwnerRead *reader, PMSNK pmsnkError)
{
    const auto graph = mm_movie_owner_graph(reader);
    MMU32 movie = 0xffffffffUL;
    MMMovieHeader header;
    if (mm_movie_graph_root(&graph, nullptr, &movie, &header) != MM_MOVIE_OK)
    {
        pmsnkError->ReportLine(PszLit("Couldn't read movie header"));
        return false;
    }

    MMMovieTitle title;
    const auto titles = KauaiChunkOwnerTitleIO();
    mm_movie_title_init(&title, sizeof(achar));
    mm_chunk_title_read(&title, reader, MM_MOVIE_CHUNK, movie, &titles);
    String movieName;
    movieName.SetRgch(static_cast<achar *>(static_cast<void *>(title.text)), title.count);
    char text[kcchTotSz];
    movieName.GetSzs(text);

    printf("Movie(\n");
    printf("\tname=\"%s\",\n", text);
    printf("\tbo=%d,\n", AuthoredByteOrder(header.big_endian));
    printf("\tosk=%d,\n", header.system);
    printf("\tdver={swCur=%d, swBack=%d}\n", header.current_version, header.backward_version);

    const bool sources = DumpMovieTable(reader, movie, MM_MOVIE_LIST_SOURCES, pmsnkError);
    const bool rollcall = DumpMovieTable(reader, movie, MM_MOVIE_LIST_ROLLCALL, pmsnkError);

    SceneListingOutput listing = {reader, pmsnkError, true};
    printf("\tscenes = [\n");
    const bool scenes = mm_movie_list_scenes(reader, movie, DumpListedScene, &listing) == MM_MOVIE_OK;
    printf("\t]\n)\n");
    if (!scenes)
        pmsnkError->ReportLine(PszLit("Couldn't read scene header"));
    return sources && rollcall && scenes && listing.contentsValid;
}

namespace {

struct MovieBodyOutput
{
    MMChunkOwnerRead *reader;
    PMSNK errors;
};

MMChunkyBodyResult DumpMovieBody(void *context, const MMChunkEntry *entry)
{
    const auto &body = *static_cast<const MovieBodyOutput *>(context);
    auto reader = body.reader;
    const auto graph = mm_movie_owner_graph(reader);
    const auto ctg = entry->type;

    switch (ctg)
    {
    case MM_SCENE_THUMBNAIL_CHUNK:
        printf("PACK BITMAP( 0, 0, 0 ) \"thumbnail.mbmp\"\n");
        return MM_CHUNKY_BODY_WRITTEN;

    case MM_SCENE_CHUNK: {
        MMSceneHeader header;
        if (mm_movie_list_scene_header(reader, entry->number, &header) != MM_MOVIE_OK)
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

    case MM_ACTOR_ROUTE_CHUNK: {
        bool detached = true;
        if (mm_movie_list_actor_path(reader, entry->number, 1, DumpActorRoute, &detached) == MM_MOVIE_OK)
            return MM_CHUNKY_BODY_WRITTEN;
        ReportActorTrackError(body.errors, true);
        return MM_CHUNKY_BODY_ERROR;
    }

    case MM_ACTOR_EVENTS_CHUNK:
        if (mm_movie_list_actor_event_chunk(reader, entry->number, DumpActorEventGroup, nullptr) == MM_MOVIE_OK)
            return MM_CHUNKY_BODY_WRITTEN;
        ReportActorTrackError(body.errors, false);
        return MM_CHUNKY_BODY_ERROR;

    case MM_ACTOR_CHUNK: {
        MMActorHeader actf;
        if (mm_movie_actor_header(&graph, entry->number, &actf) != MM_MOVIE_OK)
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

    case MM_MOVIE_CHUNK: {
        MMMovieHeader header;
        MMU32 number = entry->number;
        if (mm_movie_graph_root(&graph, nullptr, &number, &header) != MM_MOVIE_OK)
            return MM_CHUNKY_BODY_ERROR;
        printf("\tMovie(\n");
        printf("\t\tbo=%d,\n", AuthoredByteOrder(header.big_endian));
        printf("\t\tosk=%d,\n", header.system);
        printf("\t\tdver={swCur=%d, swBack=%d}\n", header.current_version, header.backward_version);
        printf("\t)\n");
        return MM_CHUNKY_BODY_WRITTEN;
    }

    case MM_SCENE_FRAME_GROUP:
    case MM_SCENE_START_GROUP: {
        const bool start = ctg == MM_SCENE_START_GROUP;
        EventListingOutput output = {false, false};
        const MMMovieEventListing listing = {&output, DumpEventGroupLength, start ? DumpStartEvent : DumpFrameEvent};
        if (mm_movie_list_event_chunk(reader, entry->number, start, &listing) == MM_MOVIE_OK)
            return MM_CHUNKY_BODY_WRITTEN;
        ReportEventGroupError(body.errors, start);
        return MM_CHUNKY_BODY_ERROR;
    }

    case MM_TMPL:
        printf("4 char tag %d\n", ctg);
        return MM_CHUNKY_BODY_FALLBACK;
    }
    return MM_CHUNKY_BODY_FALLBACK;
}

} // namespace

bool MovieDecompiler::FDecompile(MMChunkOwnerRead *reader, PMSNK pmsnk, PMSNK pmsnkError)
{
    AssertThis(0);
    MovieBodyOutput body = {reader, pmsnkError};
    const MMChunkyDecompileHooks hooks = {&body, DumpMovieBody};
    _chse.Init(pmsnk, pmsnkError);
    _fError = !_chse.FDumpArchive(reader, &hooks, false);
    _chse.Uninit();
    return !_fError;
}
