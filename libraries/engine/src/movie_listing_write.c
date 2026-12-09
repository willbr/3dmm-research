/* Movie Chomp listing adapted from Kauai's chunky decompiler.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/movie_listing.h"
#include "mm/chunky_decompile.h"
#include "mm/string_ops.h"
#include "mm/template_create.h"
#include "mm/wide.h"
#include <string.h>

typedef struct MovieOutput
{
    MMChunkOwnerRead *reader;
    const MMMovieListingWriter *writer;
    int valid, failed;
} MovieOutput;

static void print(MovieOutput *out, const char *format, ...)
{
    va_list args;
    if (out->failed)
        return;
    va_start(args, format);
    out->failed = !out->writer->format(out->writer->context, format, args);
    va_end(args);
}

static void issue(MovieOutput *out, const char *message)
{
    if (out->writer->diagnostic)
        out->writer->diagnostic(out->writer->context, message);
}

static void invalid(MovieOutput *out, const char *message)
{
    out->valid = 0;
    issue(out, message);
}

static int begin(MovieOutput *out, MMChunkOwnerRead *reader, const MMMovieListingWriter *writer)
{
    if (!reader || !writer || !writer->format || !writer->titles || !writer->titles->read ||
        (writer->text.unit != 1 && writer->text.unit != 2))
        return 0;
    out->reader = reader;
    out->writer = writer;
    out->valid = 1;
    out->failed = 0;
    return 1;
}

static void display_text(const MovieOutput *out, const void *input, MMU32 count, unsigned unit,
                          int escape, char text[MM_STRING_MAX + 1])
{
    unsigned short buffer[MM_STRING_MAX + 2];
    MMStringValue value = {NULL, 0, NULL, NULL};
    value.buffer = buffer;
    value.unit = unit;
    mm_string_value_set(&value, input, (MMI32)count);
    if (escape)
        mm_string_value_expand(&value);
    mm_string_to_ansi(&value, out->writer->native_text, text);
}

static void tag_text(const MovieOutput *out, MMU32 tag, char text[MM_STRING_MAX + 1])
{
    unsigned short wide[4];
    unsigned i, byte;
    for (i = 4; i > 0; --i, tag >>= 8)
    {
        byte = (unsigned)(tag & 255);
        wide[i - 1] = (unsigned short)(byte ? byte : 1);
    }
    if (out->writer->text.unit == 2)
        display_text(out, wide, 4, 2, 0, text);
    else
    {
        for (i = 0; i < 4; ++i)
            text[i] = (char)wide[i];
        text[4] = '\0';
    }
}

static void table_name(MovieOutput *out, const MMMovieListingRow *row)
{
    char text[MM_STRING_MAX + 1];
    display_text(out, row->name, row->units, out->writer->text.unit, 1, text);
    print(out, "\t\tITEM(\"%s\"", text);
}

static void source_row(void *context, const MMMovieListingRow *row)
{
    MovieOutput *out = context;
    table_name(out, row);
    if (row->has_extra)
        print(out, ", %ld", (long)row->source_id);
    print(out, ")\n");
}

static void rollcall_row(void *context, const MMMovieListingRow *row)
{
    MovieOutput *out = context;
    const MMMovieActor *actor = &row->actor;
    char tag[MM_STRING_MAX + 1];
    table_name(out, row);
    if (row->has_extra)
    {
        tag_text(out, actor->template_type, tag);
        print(out, ", {\n\t\t\tarid=%ld,\n\t\t\tcactRef=%ld,\n\t\t\tgrfbrws=%lu,\n"
                   "\t\t\tTAG(\n\t\t\t\ttagTmpl.cno=%ld,\n\t\t\t\ttagTmpl='%s',\n"
                   "\t\t\t\ttagTmpl._pcrfPad=%lu,\n\t\t\t\ttagTmpl.sid=%ld\n\t\t\t)}\n",
              (long)actor->actor_id, (long)actor->reference_count, (unsigned long)actor->browser_flags,
              (long)mm_signed_word(actor->template_number), tag, (unsigned long)row->reserved, (long)actor->source_id);
    }
    print(out, "\t\t)\n");
}

static void movie_table(MovieOutput *out, MMU32 movie, MMMovieListingTable table)
{
    int status, sources = table == MM_MOVIE_LIST_SOURCES;
    print(out, sources ? "\tsource_list = {\n" : "\trollcall = {\n");
    status = mm_movie_list_table(out->reader, movie, table, &out->writer->text,
                                 sources ? source_row : rollcall_row, out);
    print(out, "\t}\n");
    if (status == MM_CHUNK_OK || (sources && status == MM_CHUNK_NOT_FOUND))
        return;
    invalid(out, status == MM_CHUNK_NOT_FOUND ? "Couldn't read movie roll call" :
                                               "File corrupt or not the requested collection");
}

typedef struct EventOutput
{
    MovieOutput *out;
    int structured, began_group;
} EventOutput;

static const char *scene_event_name(MMI32 kind)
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

static void start_event(void *context, const MMMovieSceneEvent *event)
{
    const EventOutput *listing = context;
    MovieOutput *out = listing->out;
    const char *indent = listing->structured ? "\t\t\t\t" : "\t";
    print(out, "%sSceneEvent(\n%s\tnfrm=%ld,\n%s\tsevt=%s%s\n", indent, indent, (long)event->frame,
          indent, scene_event_name(event->kind), event->kind == MM_SCENE_ADD_TEXT ? "" : ",");
    switch (event->kind)
    {
    case MM_SCENE_SET_BACKGROUND: {
        MMTag tag;
        char text[MM_STRING_MAX + 1];
        mm_movie_scene_event_tag(event, &tag);
        tag_text(out, tag.type, text);
        print(out, "%s\tTAG(\n%s\t\tcno=%lu,\n%s\t\tctg='%s',\n%s\t\tsig=%ld\n%s\t)\n",
              indent, indent, (unsigned long)tag.number, indent, text, indent, (long)tag.sid, indent);
        break;
    }
    case MM_SCENE_CHANGE_CAMERA:
        print(out, "%s\tiangle=%ld\n", indent, (long)mm_signed_word(mm_movie_scene_event_word(event, 0)));
        break;
    case MM_SCENE_ADD_ACTOR:
    case MM_SCENE_ADD_TEXT:
        if (listing->structured)
            print(out, "%s\tchid=%lu\n", indent, (unsigned long)mm_movie_scene_event_word(event, 0));
        break;
    }
    print(out, "%s)\n", indent);
}

static void event_group_length(void *context, MMU32 count)
{
    EventOutput *listing = context;
    if (listing->structured && listing->began_group)
        print(listing->out, "                        ");
    print(listing->out, "%s// length: %lu\n", listing->structured ? " " : "", (unsigned long)count);
    listing->began_group = 1;
}

static void frame_event(void *context, const MMMovieSceneEvent *event)
{
    const EventOutput *listing = context;
    MovieOutput *out = listing->out;
    const char *indent = listing->structured ? "                                " : "\t";
    const char *field = listing->structured ? "                                        " : "\t\t";
    print(out, "%sFrameEvent(\n%snfrm=%ld,\n%ssevt=%ld,\n", indent, field, (long)event->frame,
          field, (long)event->kind);
    if (listing->structured && event->kind == MM_SCENE_CHANGE_CAMERA)
        print(out, "%ssevtChngCamera angle=%ld\n", field, (long)mm_signed_word(mm_movie_scene_event_word(event, 0)));
    else
        print(out, "%s%s\n", listing->structured ? field : "", scene_event_name(event->kind));
    print(out, "%s)\n", indent);
}

static const char *event_error(int start)
{
    return start ? "Couldn't read scene start events" : "Couldn't read scene frame events";
}

static void scene_events(MovieOutput *out, MMU32 number)
{
    EventOutput events = {NULL, 1, 0};
    MMMovieEventListing starts = {NULL, NULL, start_event};
    MMMovieEventListing frames = {NULL, event_group_length, frame_event};
    int start, frame;
    events.out = out;
    starts.context = &events;
    frames.context = &events;
    print(out, "\t\t\tscene_events = [\n");
    start = mm_movie_list_scene_events(out->reader, number, 1, &starts);
    print(out, "\t\t\t]\n                        frame_events = [");
    frame = mm_movie_list_scene_events(out->reader, number, 0, &frames);
    print(out, "%s]\n", events.began_group ? "                        " : "");
    if (start != MM_MOVIE_OK)
        invalid(out, event_error(1));
    if (frame != MM_MOVIE_OK)
        invalid(out, event_error(0));
}

static void actor_event(MovieOutput *out, const MMActorEventTable *events, MMU32 index)
{
    MMActorEvent event;
    const int indent = 48, detail = 56;
    mm_actor_events_get_fixed(events, index, &event);
    print(out, "%*sActorEvent(\n%*s\tnfrm=%ld,\n%*s\trtel.irpt=%ld,\n%*s\trtel.dwrOffset=%ld,\n%*s\trtel.dnfrm=%ld,\n",
          indent, "", indent, "", (long)event.nfrm, indent, "", (long)event.rtel.irpt,
          indent, "", (long)event.rtel.dwrOffset, indent, "", (long)event.rtel.dnfrm);
    switch (event.aet)
    {
    case MM_ACTOR_ACTION: {
        MMI32 action[2];
        mm_actor_events_get_payload(events, index, action);
        print(out, "%*sAction(\n%*s\tanid=%ld,\n%*s\tceln=%ld\n%*s)\n",
              detail, "", detail, "", (long)action[0], detail, "", (long)action[1], detail, "");
        break;
    }
    case MM_ACTOR_ADD:
    case MM_ACTOR_MOVE: {
        const int add = event.aet == MM_ACTOR_ADD;
        MMI32 translation[3];
        memcpy(translation, mm_actor_events_payload(events, index, NULL), sizeof(translation));
        print(out, "%*s%s(\n%*s\t%s=%ld%s\n%*s\t%s=%ld%s\n%*s\t%s=%ld\n%*s)\n",
              detail, "", add ? "Add" : "Move",
              detail, "", add ? "dxr" : "dxyz.dxr", (long)translation[0], add ? "," : "",
              detail, "", add ? "dyr" : "dxyz.dxr", (long)translation[1], add ? "," : "",
              detail, "", add ? "dzr" : "dxyz.dxr", (long)translation[2], detail, "");
        break;
    }
    case MM_ACTOR_REMOVE: print(out, "%*sRemove()\n", detail, ""); break;
    case MM_ACTOR_COSTUME: print(out, "%*sCostume()\n", detail, ""); break;
    case MM_ACTOR_ROTATE_FORWARD: print(out, "%*sRotF(bmat34fwd)\n", detail, ""); break;
    case MM_ACTOR_ROTATE_HERE: print(out, "%*sRotH(bmat34fwd)\n", detail, ""); break;
    case MM_ACTOR_STRETCH: print(out, "%*sPull()\n", detail, ""); break;
    case MM_ACTOR_SIZE: print(out, "%*sSize()\n", detail, ""); break;
    case MM_ACTOR_STEP: print(out, "%*sStep()\n", detail, ""); break;
    case MM_ACTOR_FREEZE: print(out, "%*sFreeze()\n", detail, ""); break;
    case MM_ACTOR_TWEAK: print(out, "%*sTweak()\n", detail, ""); break;
    case MM_ACTOR_SOUND: print(out, "%*sSound()\n", detail, ""); break;
    }
    print(out, "%*s)\n", indent, "");
}

static void actor_event_group(void *context, const MMActorEventTable *events)
{
    MovieOutput *out = context;
    const MMI32 count = mm_actor_events_count(events);
    MMI32 index;
    print(out, "%*s// length: %ld\n", 48, "", (long)count);
    for (index = 0; index < count; ++index)
        actor_event(out, events, (MMU32)index);
}

static void route_points(MovieOutput *out, const MMActorPath *path, int detached)
{
    const char *indent = detached ? "\t" : "                                                ";
    const MMI32 count = mm_actor_path_count(path);
    MMI32 index;
    if (!detached)
        print(out, "%*s\t//length of path: %ld\n", 40, "", (long)count);
    for (index = 0; index < count; ++index)
    {
        MMActorRoutePoint point;
        mm_actor_path_get(path, index, &point);
        if (detached)
            print(out, "\t// %ld\n", (long)index);
        print(out, "%sRouteDistancePoint(\n%s\t{x=%ld, y=%ld, z=%ld},\n%s\tdwr=%ld\n%s)\n",
              indent, indent, (long)point.xyz.dxr, (long)point.xyz.dyr, (long)point.xyz.dzr,
              indent, (long)point.dwr, indent);
    }
}

static void actor_route(void *context, const MMActorPath *path)
{
    route_points(context, path, 0);
}

static void detached_route(void *context, const MMActorPath *path)
{
    route_points(context, path, 1);
}

static void actor(void *context, MMU32 number)
{
    MovieOutput *out = context;
    int path, events;
    print(out, "\t\t\t\tActor(\n%*spath = [\n", 40, "");
    path = mm_movie_list_actor_path(out->reader, number, 0, actor_route, out);
    print(out, "%*s]\n\t\t\t\t\tactor_events = [\n", 40, "");
    events = mm_movie_list_actor_events(out->reader, number, actor_event_group, out);
    print(out, "\t\t\t\t\t]\n\t\t\t\t)\n");
    if (path != MM_MOVIE_OK)
        invalid(out, "Couldn't read actor route");
    if (events != MM_MOVIE_OK)
        invalid(out, "Couldn't read actor events");
}

enum { native_order = 1, other_order = 0x0100 };

static int authored_order(int big_endian)
{
    const unsigned short one = 1;
    const int native_big = *(const unsigned char *)&one == 0;
    return (big_endian != 0) == native_big ? native_order : other_order;
}

static void scene(void *context, MMU32 number, const MMSceneHeader *header)
{
    MovieOutput *out = context;
    int actors;
    print(out, "\t\tScene(\n\t\t\tbo=%d,\n\t\t\tosk=%d,\n\t\t\tnfrmFirst=%ld,\n\t\t\tnfrmLast=%ld,\n\t\t\ttrans=%ld\n",
          authored_order(header->big_endian), header->system,
          (long)header->first_frame, (long)header->last_frame, (long)header->transition);
    scene_events(out, number);
    print(out, "\t\t\tactors = [\n");
    actors = mm_movie_list_scene_actors(out->reader, number, actor, out);
    print(out, "\t\t\t]\n");
    if (actors != MM_MOVIE_OK)
        invalid(out, "Couldn't read scene actors");
    print(out, "\t\t)\n");
}

int mm_movie_write_summary(MMChunkOwnerRead *reader, const MMMovieListingWriter *writer)
{
    MovieOutput out;
    MMMovieSessionGraph graph;
    MMU32 movie = 0xffffffffUL;
    MMMovieHeader header;
    MMMovieTitle title;
    char text[MM_STRING_MAX + 1];
    int scenes;
    if (!begin(&out, reader, writer))
        return 0;
    graph = mm_movie_owner_graph(reader);
    if (mm_movie_graph_root(&graph, NULL, &movie, &header) != MM_MOVIE_OK)
    {
        issue(&out, "Couldn't read movie header");
        return 0;
    }
    mm_movie_title_init(&title, writer->text.unit);
    mm_chunk_title_read(&title, reader, MM_MOVIE_CHUNK, movie, writer->titles);
    display_text(&out, mm_movie_title_text(&title), title.count, title.unit, 0, text);
    print(&out, "Movie(\n\tname=\"%s\",\n\tbo=%d,\n\tosk=%d,\n\tdver={swCur=%d, swBack=%d}\n",
          text, authored_order(header.big_endian), header.system, header.current_version, header.backward_version);
    movie_table(&out, movie, MM_MOVIE_LIST_SOURCES);
    movie_table(&out, movie, MM_MOVIE_LIST_ROLLCALL);
    print(&out, "\tscenes = [\n");
    scenes = mm_movie_list_scenes(reader, movie, scene, &out);
    print(&out, "\t]\n)\n");
    if (scenes != MM_MOVIE_OK)
        invalid(&out, "Couldn't read scene header");
    return out.valid && !out.failed;
}

static void chunky_line(void *context, const void *text, size_t count, unsigned unit)
{
    MovieOutput *out = context;
    unsigned short wide[MM_CHUNKY_LISTING_LINE_LIMIT];
    char ansi[MM_STRING_MAX + 1];
    size_t i;
    if (unit == 1 && out->writer->text.unit == 2)
    {
        for (i = 0; i < count; ++i)
            wide[i] = ((const unsigned char *)text)[i];
        text = wide;
        unit = 2;
    }
    display_text(out, text, (MMU32)count, unit, 0, ansi);
    print(out, "%s\n", ansi);
}

static void chunky_issue(void *context, MMChunkyDecompileIssue error)
{
    if (error == MM_CHUNKY_DECOMPILE_PAYLOAD)
        issue(context, "Dumping chunk failed");
}

static size_t chunky_convert(void *context, const void *input, size_t bytes, int system,
                             void *output, size_t capacity)
{
    const MovieOutput *out = context;
    const MMStringReadProfile *text = &out->writer->text;
    return text->convert(text->context, input, bytes, system, output, capacity);
}

static MMChunkyBodyResult chunky_body(void *context, const MMChunkEntry *entry)
{
    MovieOutput *out = context;
    MMChunkOwnerRead *reader = out->reader;
    const MMMovieSessionGraph graph = mm_movie_owner_graph(reader);
    if (out->failed)
        return MM_CHUNKY_BODY_ERROR;
    switch (entry->type)
    {
    case MM_SCENE_THUMBNAIL_CHUNK:
        print(out, "PACK BITMAP( 0, 0, 0 ) \"thumbnail.mbmp\"\n");
        return MM_CHUNKY_BODY_WRITTEN;

    case MM_SCENE_CHUNK: {
        MMSceneHeader header;
        if (mm_movie_list_scene_header(reader, entry->number, &header) != MM_MOVIE_OK)
            return MM_CHUNKY_BODY_STOP;
        print(out, "\tScene(\n\t\tbo=%d,\n\t\tosk=%d,\n\t\tnfrmFirst=%ld,\n\t\tnfrmLast=%ld,\n\t\ttrans=%ld\n\t)\n",
              native_order, header.system, (long)header.first_frame, (long)header.last_frame, (long)header.transition);
        return MM_CHUNKY_BODY_WRITTEN;
    }

    case MM_ACTOR_ROUTE_CHUNK:
        if (mm_movie_list_actor_path(reader, entry->number, 1, detached_route, out) == MM_MOVIE_OK)
            return MM_CHUNKY_BODY_WRITTEN;
        issue(out, "Couldn't read actor route");
        return MM_CHUNKY_BODY_ERROR;

    case MM_ACTOR_EVENTS_CHUNK:
        if (mm_movie_list_actor_event_chunk(reader, entry->number, actor_event_group, out) == MM_MOVIE_OK)
            return MM_CHUNKY_BODY_WRITTEN;
        issue(out, "Couldn't read actor events");
        return MM_CHUNKY_BODY_ERROR;

    case MM_ACTOR_CHUNK: {
        MMActorHeader actor_header;
        char tag[MM_STRING_MAX + 1];
        if (mm_movie_actor_header(&graph, entry->number, &actor_header) != MM_MOVIE_OK)
            return MM_CHUNKY_BODY_ERROR;
        tag_text(out, actor_header.template_type, tag);
        print(out, "\tActor(\n\t\tbo=%d,\n\t\tosk=%d,\n\t\tRoutePoint(\n"
                   "\t\t\tdxyzFullRte.dxr=%ld,\n\t\t\tdxyzFullRte.dyr=%ld,\n\t\t\tdxyzFullRte.dzr=%ld\n\t\t)\n"
                   "\t\tarid=%ld,\n\t\tnfrmFirst=%ld,\n\t\tnfrmLast=%ld,\n",
              (int)actor_header.order, (int)actor_header.system,
              (long)mm_signed_word(actor_header.translation[0]), (long)mm_signed_word(actor_header.translation[1]),
              (long)mm_signed_word(actor_header.translation[2]), (long)actor_header.actor_id,
              (long)actor_header.first_frame, (long)actor_header.last_frame);
        print(out, "\t\tTAG(\n\t\t\ttagTmpl.cno=%ld,\n\t\t\ttagTmpl='%s',\n"
                   "\t\t\ttagTmpl._pcrfPad=%lu,\n\t\t\ttagTmpl.sid=%ld\n\t\t)\n\t)\n",
              (long)mm_signed_word(actor_header.template_number), tag,
              (unsigned long)actor_header.wire_pointer_pad, (long)actor_header.source_id);
        return MM_CHUNKY_BODY_WRITTEN;
    }

    case MM_MOVIE_CHUNK: {
        MMMovieHeader header;
        MMU32 number = entry->number;
        if (mm_movie_graph_root(&graph, NULL, &number, &header) != MM_MOVIE_OK)
            return MM_CHUNKY_BODY_ERROR;
        print(out, "\tMovie(\n\t\tbo=%d,\n\t\tosk=%d,\n\t\tdver={swCur=%d, swBack=%d}\n\t)\n",
              authored_order(header.big_endian), header.system, header.current_version, header.backward_version);
        return MM_CHUNKY_BODY_WRITTEN;
    }

    case MM_SCENE_FRAME_GROUP:
    case MM_SCENE_START_GROUP: {
        const int start = entry->type == MM_SCENE_START_GROUP;
        EventOutput events = {NULL, 0, 0};
        MMMovieEventListing listing = {NULL, event_group_length, NULL};
        events.out = out;
        listing.context = &events;
        listing.event = start ? start_event : frame_event;
        if (mm_movie_list_event_chunk(reader, entry->number, start, &listing) == MM_MOVIE_OK)
            return MM_CHUNKY_BODY_WRITTEN;
        issue(out, event_error(start));
        return MM_CHUNKY_BODY_ERROR;
    }

    case MM_TMPL:
        print(out, "4 char tag %ld\n", (long)mm_signed_word(entry->type));
        return MM_CHUNKY_BODY_FALLBACK;
    }
    return MM_CHUNKY_BODY_FALLBACK;
}

int mm_movie_write_chunks(MMChunkOwnerRead *reader, const MMMovieListingWriter *writer)
{
    MovieOutput out;
    MMChunkyCollectionListing listing;
    MMChunkyDecompileHooks hooks = {NULL, chunky_body};
    MMChunkyDecompile source;
    if (!begin(&out, reader, writer))
        return 0;
    listing.context = &out;
    listing.write_line = chunky_line;
    listing.convert_string = writer->text.convert ? chunky_convert : NULL;
    listing.native_unit = writer->text.unit;
    listing.native_system = writer->text.system;
    listing.windows_system = writer->text.unit == 2 ? MM_TEXT_UTF16_LE : MM_TEXT_WINDOWS;
    listing.windows_is_native = writer->windows_is_native;
    source.chunks = mm_chunk_owner_access(reader->storage);
    source.archive = reader;
    source.payloads = &reader->payloads;
    source.names = writer->titles;
    source.listing = &listing;
    hooks.context = &out;
    source.hooks = &hooks;
    source.scripts = NULL;
    source.issue = chunky_issue;
    return mm_chunky_decompile(&source) && !out.failed;
}
