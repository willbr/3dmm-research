/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/settings_ini.h"
#include "mm/text.h"
#include <stdlib.h>
#include <string.h>

typedef struct MMIniEntry { MMIniText section, key, value; } MMIniEntry;

struct MMIniDocument
{
    MMIniEntry *entries;
    size_t count, capacity;
};

int mm_ini_next_line(const char *input, size_t size, size_t *position, MMIniText *line)
{
    const char *newline;
    if (*position >= size)
        return 0;
    line->data = input + *position;
    newline = memchr(line->data, '\n', size - *position);
    line->length = newline ? (size_t)(newline - line->data) : size - *position;
    if (line->length && line->data[line->length - 1] == '\r')
        --line->length;
    if (!*position && line->length >= 3 && !memcmp(line->data, "\xef\xbb\xbf", 3))
    {
        line->data += 3;
        line->length -= 3;
    }
    *position = newline ? (size_t)(newline - input) + 1 : size;
    return 1;
}

static int space(char ch)
{
    return ch == ' ' || ch == '\t' || ch == '\r';
}

static MMIniText trim(MMIniText text)
{
    while (text.length && space(*text.data))
    {
        ++text.data;
        --text.length;
    }
    while (text.length && space(text.data[text.length - 1]))
        --text.length;
    return text;
}

static unsigned char fold(unsigned char ch)
{
    return ch >= 'A' && ch <= 'Z' ? (unsigned char)(ch + ('a' - 'A')) : ch;
}

static int compare_text(MMIniText first, MMIniText second)
{
    size_t i, common = first.length < second.length ? first.length : second.length;
    for (i = 0; i < common; ++i)
    {
        int difference = (int)fold((unsigned char)first.data[i]) - (int)fold((unsigned char)second.data[i]);
        if (difference)
            return difference;
    }
    return first.length < second.length ? -1 : first.length != second.length;
}

static int compare_entry(const void *first, const void *second)
{
    const MMIniEntry *a = first, *b = second;
    int section = compare_text(a->section, b->section);
    return section ? section : compare_text(a->key, b->key);
}

static int add_entry(MMIniDocument *document, MMIniEntry entry)
{
    if (document->count == document->capacity)
    {
        MMIniEntry *entries;
        size_t capacity = document->capacity ? document->capacity * 2 : 16;
        if (capacity < document->capacity || capacity > (size_t)-1 / sizeof(*entries))
            return 0;
        entries = realloc(document->entries, capacity * sizeof(*entries));
        if (!entries)
            return 0;
        document->entries = entries;
        document->capacity = capacity;
    }
    document->entries[document->count++] = entry;
    return 1;
}

MMIniDocument *mm_ini_parse(const char *input, size_t size)
{
    MMIniDocument *document;
    MMIniEntry entry;
    MMIniText line;
    size_t position = 0, i;
    if (size && (!input || memchr(input, '\0', size)))
        return NULL;
    document = calloc(1, sizeof(*document));
    if (!document)
        return NULL;
    entry.section.data = NULL;
    entry.section.length = 0;
    while (mm_ini_next_line(input, size, &position, &line))
    {
        const char *equals;
        line = trim(line);
        if (!line.length || line.data[0] == ';' || line.data[0] == '#')
            continue;
        if (line.data[0] == '[' && line.data[line.length - 1] == ']')
        {
            ++line.data;
            line.length -= 2;
            entry.section = trim(line);
            continue;
        }
        equals = memchr(line.data, '=', line.length);
        if (!entry.section.length || !equals)
            goto invalid;
        entry.key.data = line.data;
        entry.key.length = (size_t)(equals - line.data);
        entry.key = trim(entry.key);
        entry.value.data = equals + 1;
        entry.value.length = line.length - (size_t)(entry.value.data - line.data);
        entry.value = trim(entry.value);
        if (!entry.key.length || !add_entry(document, entry))
            goto invalid;
    }
    if (document->count > 1)
    {
        qsort(document->entries, document->count, sizeof(entry), compare_entry);
        for (i = 1; i < document->count; ++i)
            if (!compare_entry(document->entries + i - 1, document->entries + i))
                goto invalid;
    }
    return document;

invalid:
    mm_ini_destroy(document);
    return NULL;
}

void mm_ini_destroy(MMIniDocument *document)
{
    if (document)
    {
        free(document->entries);
        free(document);
    }
}

static int get(const MMIniDocument *document, const char *section, const char *key, MMIniText *value)
{
    MMIniEntry entry;
    const MMIniEntry *found;
    if (!document->count)
        return 0;
    entry.section.data = section;
    entry.section.length = strlen(section);
    entry.key.data = key;
    entry.key.length = strlen(key);
    found = bsearch(&entry, document->entries, document->count, sizeof(entry), compare_entry);
    if (!found)
        return 0;
    *value = found->value;
    return 1;
}

MMIniStatus mm_ini_get_typed(const MMIniDocument *document, const char *section, const char *key,
                             MMIniText *value, MMIniText *type)
{
    size_t length;
    char *types;
    int found;
    if (!get(document, section, key, value))
        return MM_INI_MISSING;
    length = strlen(section);
    if (length > (size_t)-1 - sizeof(".Types"))
        return MM_INI_ERROR;
    types = malloc(length + sizeof(".Types"));
    if (!types)
        return MM_INI_ERROR;
    memcpy(types, section, length);
    memcpy(types + length, ".Types", sizeof(".Types"));
    found = get(document, types, key, type);
    free(types);
    return found ? MM_INI_FOUND : MM_INI_ERROR;
}

static int validate_scalar(void *context, const unsigned short *units, size_t count)
{
    (void)context;
    (void)units;
    (void)count;
    return 1;
}

int mm_ini_decode_string(MMIniText value, char **output, size_t *length)
{
    char *text, ch;
    size_t i, used = 0;
    if (value.length < 2 || value.data[0] != '"' || value.data[value.length - 1] != '"')
        return 0;
    text = malloc(value.length - 1);
    if (!text)
        return 0;
    for (i = 1; i < value.length - 1; ++i)
    {
        ch = value.data[i];
        if (ch == '\\')
        {
            if (++i == value.length - 1)
                goto invalid;
            ch = value.data[i];
            if (ch == 'n')
                ch = '\n';
            else if (ch == 'r')
                ch = '\r';
            else if (ch != '\\' && ch != '"')
                goto invalid;
        }
        else if (ch == '"')
            goto invalid;
        text[used++] = ch;
    }
    if (mm_text_decode_utf8(text, used, NULL, validate_scalar) != 1)
        goto invalid;
    text[used] = '\0';
    *output = text;
    *length = used;
    return 1;

invalid:
    free(text);
    return 0;
}
