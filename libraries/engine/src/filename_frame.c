/* Plain filename enumeration frames converted from Kauai filename.cpp/fni.h.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/filename_frame.h"
#include <string.h>
static void initialize(const MMFilenameEnumFrame *v, MMFilenameFrameMetadata *metadata)
{
    mm_filename_owned_init(&v->name,NULL);
    mm_reference_init(&metadata->references);metadata->debug.kind=MM_OBJECT_DEBUG_LOCAL;
    memset(v->cursor,0,sizeof(*v->cursor));memset(v->entry,0,1024*v->name.path.unit);
}
void mm_filename_frame8_init(MMFilenameFrame8 *s)
{ MMFilenameEnumFrame v=mm_filename_frame8_view(s);initialize(&v,&s->metadata); }
void mm_filename_frame16_init(MMFilenameFrame16 *s)
{ MMFilenameEnumFrame v=mm_filename_frame16_view(s);initialize(&v,&s->metadata); }
MMFilenameEnumFrame mm_filename_frame8_view(MMFilenameFrame8 *s)
{
    MMFilenameEnumFrame v;v.record=s;v.cursor=&s->cursor;v.name=mm_filename_owned8_view(&s->name,NULL);v.entry=s->entry;return v;
}
MMFilenameEnumFrame mm_filename_frame16_view(MMFilenameFrame16 *s)
{
    MMFilenameEnumFrame v;v.record=s;v.cursor=&s->cursor;v.name=mm_filename_owned16_view(&s->name,NULL);v.entry=s->entry;return v;
}
MMFilenameMetadataView mm_filename_frame_metadata(MMFilenameFrameMetadata *s)
{ MMFilenameMetadataView v;v.references=&s->references;v.debug=&s->debug;return v; }
void mm_filename_frame_copy_name(const MMFilenameValue *out, const MMFilenameMetadataView *om,
                                 const MMFilenameValue *in, const MMFilenameMetadataView *im,
                                 const MMFilenameOwnedHost *h)
{
    if(om && im) {
        if(om->references && im->references)*om->references=*im->references;
        if(om->debug && im->debug)*om->debug=*im->debug;
    }
    mm_filename_owned_copy(out,in,1,h);
}

int mm_filename_scan_init(MMFilenameScan *scan, unsigned unit)
{
    MMU32 bytes;
    if (unit == 1)
    {
        mm_filename_frame8_init(&scan->storage.narrow);
        scan->frame = mm_filename_frame8_view(&scan->storage.narrow);
        bytes = sizeof(scan->storage.narrow);
    }
    else if (unit == 2)
    {
        mm_filename_frame16_init(&scan->storage.wide);
        scan->frame = mm_filename_frame16_view(&scan->storage.wide);
        bytes = sizeof(scan->storage.wide);
    }
    else
        return 0;
    return mm_filename_enum_construct(&scan->enumeration, bytes, NULL, NULL, 0);
}

int mm_filename_scan_begin(MMFilenameScan *scan, const MMFilenameEnumHost *host,
                           const MMFilenameValue *directory, MMI32 type)
{
    return mm_filename_enum_init(&scan->enumeration, host, &scan->frame, directory,
                                  directory ? &type : NULL, directory ? 1 : 0, 0);
}

int mm_filename_scan_next(MMFilenameScan *scan, const MMFilenameEnumHost *host, const MMFilenameValue *output)
{
    union
    {
        MMFilenameOwned8 narrow;
        MMFilenameOwned16 wide;
    } storage;
    MMFilenameValue scratch = output->path.unit == 1 ? mm_filename_owned8_view(&storage.narrow, NULL) :
                                                       mm_filename_owned16_view(&storage.wide, NULL);
    mm_filename_owned_init(&scratch, NULL);
    return mm_filename_enum_next(&scan->enumeration, host, &scan->frame, output, NULL, 0, &scratch);
}

void mm_filename_scan_close(MMFilenameScan *scan, const MMFilenameEnumHost *host)
{
    mm_filename_enum_free(&scan->enumeration, host, &scan->frame);
}
