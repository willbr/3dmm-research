#include "mm/text_document.h"
#include "mm/document_lifecycle.h"

int mm_text_document_set_background(MMU32 previous, MMU32 color, MMU32 flags,
                                    const MMTextDocumentBackgroundServices *s)
{
    int status;
    if (previous == color)
        return 1;
    s->store(s->context, color);
    status = s->mark_dirty(s->context);
    if (status > 0 && (flags & (MM_DOC_UPDATE_VIEWS | MM_DOC_INVALIDATE_VIEWS)))
        status = s->invalidate_all(s->context);
    return status;
}

int mm_text_document_set_width(MMI32 previous, MMI32 width, const MMTextDocumentWidthServices *s)
{
    MMI32 characters;
    int status;
    if (previous == width)
        return 1;
    s->store(s->context, width);
    status = s->mark_dirty(s->context);
    if (status > 0)
        status = s->hide_selection(s->context);
    if (status > 0)
        status = s->characters(s->context, &characters);
    if (status > 0)
        status = s->invalidate(s->context, 0, characters, characters);
    return status;
}

int mm_text_document_notify_edit(int raw, MMI32 at, MMI32 inserted, MMI32 deleted, MMU32 flags,
                                 const MMTextDocumentViewServices *s)
{
    int update = raw || (flags & MM_DOC_UPDATE_VIEWS);
    MMI32 index;
    void *view;
    int matches, status = s->mark_dirty(s->context);
    if (status <= 0 || (!raw && flags == 0))
        return status;

    for (index = 0;; ++index)
    {
        status = s->lookup(s->context, index, &view);
        if (status <= 0)
            return status < 0 ? status : 1;
        matches = update ? s->matches(s->context, view) : 0;
        if (matches < 0)
            return matches;
        if (matches > 0)
            status = s->reformat(s->context, view, at, inserted, deleted);
        else if (!raw)
            status = s->invalidate(s->context, view);
        else
            continue;
        if (status <= 0)
            return status;
    }
}

static int active_text_view(const MMTextDocumentSelectionServices *s, void *context, void **view)
{
    int status = s->active(context, view);
    return status > 0 ? s->matches(context, *view) : status;
}

int mm_text_document_hide_selection(const MMTextDocumentSelectionServices *s, void *context)
{
    void *view;
    int status = active_text_view(s, context, &view);
    return status > 0 ? s->hide(context, view) : status;
}

int mm_text_document_set_selection(const MMTextDocumentSelectionServices *s, void *context, MMI32 anchor,
                                   MMI32 focus, MMI32 damage_mode)
{
    void *view;
    int status = active_text_view(s, context, &view);
    return status > 0 ? s->set(context, view, anchor, focus, damage_mode) : status;
}

int mm_text_document_show_selection(const MMTextDocumentSelectionServices *s, void *context)
{
    void *view;
    int status = active_text_view(s, context, &view);
    return status > 0 ? s->show(context, view) : status;
}

static void drop(int slot, const MMTextDocumentObjects *o)
{
    void *p = o->get(o->context, slot);
    if (p)
    {
        o->release(o->context, slot, p);
        o->set(o->context, slot, 0);
    }
}
void mm_text_document_dispose(int rich, const MMTextDocumentObjects *o)
{
    if (rich)
    {
        drop(MM_TEXT_OWNER_PROPERTIES, o);
        drop(MM_TEXT_OWNER_ARGUMENTS, o);
        drop(MM_TEXT_OWNER_ARCHIVE, o);
    }
    else
    {
        drop(MM_TEXT_OWNER_STREAM, o);
        drop(MM_TEXT_OWNER_FILE, o);
    }
}
int mm_text_base_load(int encoding, const MMTextBaseServices *s)
{
    const MMTextDocumentObjects *o = &s->objects;
    MMTextLocation location;
    MMPieceTable *pieces;
    MMFilePiece piece;
    int r;
    location.file = o->get(o->context, MM_TEXT_OWNER_FILE);
    if (!location.file)
        return 1;
    location.bytes = s->file_bytes(s->context, location.file);
    if (!location.bytes)
        return 1;
    location.offset = 0;
    o->retain(o->context, MM_TEXT_OWNER_FILE, location.file);
    r = s->translate(s->context, &location, encoding);
    if (r > 0 && location.bytes)
    {
        pieces = s->pieces(o->get(o->context, MM_TEXT_OWNER_STREAM));
        piece.file = location.file;
        piece.offset = location.offset;
        piece.length = (MMU32)location.bytes;
        r = mm_piece_table_replace_file_from(pieces, 0, pieces->length, &piece, 0, s->files) == MM_DATA_OK;
    }
    if (location.file)
        o->release(o->context, MM_TEXT_OWNER_FILE, location.file);
    return r;
}
static int load_raw(const MMTextBaseServices *s)
{
    const MMTextDocumentObjects *o = &s->objects;
    MMFilePiece piece;
    MMI32 bytes;
    piece.file = o->get(o->context, MM_TEXT_OWNER_FILE);
    if (!piece.file)
        return 1;
    bytes = s->file_bytes(s->context, piece.file);
    if (bytes <= 0)
        return 1;
    piece.offset = 0;
    piece.length = (MMU32)bytes;
    return mm_piece_table_replace_file_from(s->pieces(o->get(o->context, MM_TEXT_OWNER_STREAM)), 0, 0, &piece, 0,
                                            s->files) == MM_DATA_OK;
}
int mm_text_base_init(int profile, const MMTextDocumentConfig *c, void *name, void *stream, int encoding,
                      const MMTextBaseServices *s)
{
    const MMTextDocumentObjects *o = &s->objects;
    MMPieceTable *pieces;
    void *owner = 0;
    int r, raw = profile == MM_TEXT_RAW;
    unsigned char cr[2];
    if (!raw && (c->unit != 1 && c->unit != 2))
        return 0;
    if (name)
    {
        r = s->open(s->context, name, &owner);
        o->set(o->context, MM_TEXT_OWNER_FILE, owner);
        if (r <= 0)
            return r;
    }
    if (stream)
    {
        if (!raw && encoding != c->system)
        {
            s->diagnostic(s->context, MM_TEXT_DOC_ENCODING);
            return 0;
        }
        if (!raw && s->pieces(stream)->length % c->unit)
        {
            s->diagnostic(s->context, MM_TEXT_DOC_PARTIAL_CHAR);
            return 0;
        }
        o->retain(o->context, MM_TEXT_OWNER_STREAM, stream);
        o->set(o->context, MM_TEXT_OWNER_STREAM, stream);
    }
    else
    {
        owner = 0;
        r = s->new_stream(s->context, &owner);
        o->set(o->context, MM_TEXT_OWNER_STREAM, owner);
        if (r <= 0)
            return r;
        r = raw ? load_raw(s) : s->load(s->context, encoding);
        if (r <= 0)
            return r;
    }
    if (raw)
        return 1;
    /* A virtual load hook may replace the published stream. */
    pieces = s->pieces(o->get(o->context, MM_TEXT_OWNER_STREAM));
    cr[0] = 13;
    cr[1] = 0;
    if (c->unit == 2 && c->big)
    {
        cr[0] = 0;
        cr[1] = 13;
    }
    return mm_piece_table_replace(pieces, pieces->length, 0, cr, c->unit) == MM_DATA_OK;
}
int mm_text_rich_init(const MMTextDocumentConfig *c, void *name, MMU32 type, const MMTextRichInitServices *s)
{
    const MMTextDocumentObjects *o = &s->objects;
    void *owner = 0;
    MMTextChunk chunk;
    int r;
    if (name)
    {
        r = s->open(s->context, name, &owner);
        if (r > 0)
        {
            r = s->first(s->context, owner, type, &chunk);
            if (r > 0)
                r = s->read(s->context, owner, &chunk);
        }
        if (r <= 0)
        {
            if (owner)
                o->release(o->context, MM_TEXT_OWNER_ARCHIVE, owner);
            if (!r)
                s->error(s->context, MM_TEXT_DOC_READ);
            return r;
        }
        o->set(o->context, MM_TEXT_OWNER_ARCHIVE, owner);
        return 1;
    }
    r = s->base(s->context);
    if (r <= 0)
        return r;
    r = s->properties(s->context, 8, &owner);
    o->set(o->context, MM_TEXT_OWNER_PROPERTIES, owner);
    if (r <= 0)
        return r;
    s->min_grow(s->context, owner, 10);
    return s->font(s->context, c->system, 12);
}
int mm_text_document_create(void **out, int read_error, const MMTextFactoryServices *s)
{
    void *p = 0;
    int r;
    *out = 0;
    r = s->create(s->context, &p);
    if (r > 0)
    {
        r = s->init(s->context, p);
        if (!r && read_error)
            s->read_error(s->context);
    }
    if (r <= 0)
    {
        if (p)
            s->release(s->context, p);
        return r;
    }
    *out = p;
    return 1;
}
static int slot(int profile)
{
    return profile == MM_TEXT_RICH ? MM_TEXT_OWNER_ARCHIVE : MM_TEXT_OWNER_FILE;
}
int mm_text_document_name(int profile, void *name, const MMTextFileServices *s)
{
    void *owner = s->objects.get(s->objects.context, slot(profile));
    if (!owner || (profile != MM_TEXT_RICH && s->is_temp(s->context, profile, owner)))
        return 0;
    return s->name(s->context, profile, owner, name);
}
static int save_stream(const MMTextDocumentConfig *c, void *temporary, int adopt, const MMTextFileServices *s)
{
    const MMTextDocumentObjects *o = &s->objects;
    MMPieceTable *pieces = s->pieces(o->get(o->context, MM_TEXT_OWNER_STREAM));
    MMOwnedBlock block;
    MMBlockFile location;
    MMFilePiece piece;
    MMBlockIO io;
    unsigned char bom[2];
    unsigned sentinel = c ? c->unit : 0;
    int ok = 1;
    if (pieces->length < sentinel || mm_owned_block_init(&block, s->handles, s->files) != MM_DATA_OK)
        return 0;
    location.file = temporary;
    location.offset = 0;
    location.length = sentinel == 2 ? pieces->length : pieces->length - sentinel;
    if (mm_owned_block_set_file(&block, &location, 0) != MM_DATA_OK)
        return 0;
    if (sentinel == 2)
    {
        bom[c->big ? 1 : 0] = 0xff;
        bom[c->big ? 0 : 1] = 0xfe;
        ok = mm_owned_block_io(&block, &io) == MM_DATA_OK && mm_block_write(&io, 0, bom, 2, 0) == MM_DATA_OK &&
             mm_block_move_min(&block.view, 2) == MM_DATA_OK;
    }
    if (ok)
        ok = mm_piece_table_write(pieces, 0, &block, s->copy_allocator) == MM_DATA_OK;
    piece.file = temporary;
    piece.offset = block.view.start;
    piece.length = block.view.length;
    mm_owned_block_clear(&block);
    if (ok && adopt)
        mm_piece_table_replace_file_from(pieces, 0, piece.length, &piece, 0, s->files);
    return ok;
}
int mm_text_document_save(int profile, const MMTextDocumentConfig *c, void *name, void *fallback, int adopt,
                          const MMTextFileServices *s)
{
    const MMTextDocumentObjects *o = &s->objects;
    void *current, *temporary = 0;
    int r, kind = slot(profile);
    if (profile != MM_TEXT_RAW && (c->unit != 1 && c->unit != 2))
        return 0;
    if (!name)
    {
        current = o->get(o->context, kind);
        if (!current)
        {
            s->diagnostic(s->context, MM_TEXT_DOC_NO_FILE);
            return 0;
        }
        r = s->name(s->context, profile, current, fallback);
        if (r <= 0)
            return r;
        name = fallback;
        adopt = 1;
    }
    r = s->create(s->context, profile, name, &temporary);
    if (r <= 0)
        goto fail;
    if (profile == MM_TEXT_RICH)
    {
        r = s->chunk(s->context, temporary, adopt);
        if (r <= 0)
            goto fail;
        r = s->save(s->context, temporary);
        if (r <= 0)
            goto fail;
    }
    else
    {
        r = save_stream(profile == MM_TEXT_RAW ? NULL : c, temporary, adopt, s);
        if (!r)
            goto fail;
    }
    r = s->rename(s->context, profile, temporary, name);
    if (r <= 0)
        goto fail;
    s->keep(s->context, profile, temporary);
    if (adopt)
    {
        drop(kind, o);
        o->set(o->context, kind, temporary);
        s->clean(s->context);
    }
    else
        o->release(o->context, kind, temporary);
    return 1;
fail:
    if (temporary)
        o->release(o->context, kind, temporary);
    if (!r && profile == MM_TEXT_RICH)
        s->error(s->context, MM_TEXT_DOC_SAVE);
    return r;
}
