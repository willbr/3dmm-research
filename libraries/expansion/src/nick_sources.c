/* Licensed under the MIT License. */
#include "nick_catalogue.h"
#include "mm/sha256.h"
#include <string.h>

const NickArchiveNames mm_nick_archives[MM_NICK_ARCHIVE_COUNT] = {
    {"ACTOR.NTH", "NICKACTOR.3TH", MM_NICK_UNCHANGED},
    {"BKGDS.3CN", "NICKBKGDS.3CN", MM_NICK_BACKGROUND_CONTENT},
    {"BKGDS.NTH", "NICKBKGDS.3TH", MM_NICK_BACKGROUND_BROWSER},
    {"MTRL.NTH", "NICKMTRL.3TH", MM_NICK_MATERIAL_BROWSER},
    {"MTRLS.3CN", "NICKMTRLS.3CN", MM_NICK_MATERIAL_CONTENT},
    {"PROP.NTH", "NICKPROP.3TH", MM_NICK_PROP_BROWSER},
    {"SNDS.3CN", "NICKSNDS.3CN", MM_NICK_UNCHANGED},
    {"SOUND.NTH", "NICKSOUND.3TH", MM_NICK_SOUND_BROWSER},
    {"TDFS.3CN", "NICKTDFS.3CN", MM_NICK_UNCHANGED},
    {"TMPLS.3CN", "NICKTMPLS.3CN", MM_NICK_TEMPLATE_CONTENT}};

MMNickInput mm_nick_input(size_t index)
{
    static const char base_key[] = "BASE/3DMOVIE.CHK";
    MMNickInput input;
    if (index == MM_NICK_BASE_INPUT)
    {
        input.directory = "3DMOVIE";
        input.leaf = base_key + sizeof("BASE/") - 1;
        input.key = base_key;
    }
    else
    {
        input.directory = "NICK3D";
        input.leaf = index == MM_NICK_PALETTE_INPUT ? "NICK3D.CHK" : mm_nick_archives[index].disc;
        input.key = input.leaf;
    }
    return input;
}

const char *mm_nick_output_name(size_t index)
{
    return mm_nick_archives[index].expansion;
}

static size_t input_index(const char *key, size_t length)
{
    size_t index;
    if (!key)
        return MM_NICK_INPUT_COUNT;
    for (index = 0; index < MM_NICK_INPUT_COUNT; ++index)
    {
        const char *expected = mm_nick_input(index).key;
        if (strlen(expected) == length && !memcmp(key, expected, length))
            break;
    }
    return index;
}

int mm_nick_verify_sources(const MMNickSourceBytes sources[MM_NICK_INPUT_COUNT], const MMNickSourceDigest *manifest,
                           size_t count)
{
    unsigned char seen[MM_NICK_INPUT_COUNT] = {0};
    size_t row;
    if (count != MM_NICK_INPUT_COUNT)
        return 0;
    for (row = 0; row < count; ++row)
    {
        const MMNickSourceDigest *entry = &manifest[row];
        size_t index = input_index(entry->key, entry->key_length);
        char digest[MM_SHA256_TEXT_BYTES];
        if (index == MM_NICK_INPUT_COUNT || seen[index] || !mm_sha256_text_valid(entry->digest, entry->digest_length))
            return 0;
        seen[index] = 1;
        memcpy(digest, entry->digest, sizeof(digest) - 1);
        digest[sizeof(digest) - 1] = '\0';
        if ((!sources[index].data && sources[index].size) ||
            !mm_sha256_matches(sources[index].data, sources[index].size, digest))
            return 0;
    }
    return 1;
}
