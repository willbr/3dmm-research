/* Licensed under the MIT License. */
#include "mm/nick_fixup_manifest.h"
#include "mm/nick_sources.h"
#include "nick_images.h"
#include <stdlib.h>
#include <string.h>

#define MM_NICK_FIXUP_MAX_IMAGE_BYTES (128UL * 1024 * 1024)
#define MM_NICK_FIXUP_MAX_RESIDUAL_BYTES (512UL * 1024 * 1024)

struct MMNickFixupPlan
{
    size_t count;
    MMNickFixupImage *images;
    unsigned short *ordered;
    char state_digest[MM_SHA256_TEXT_BYTES];
};

static int equals(MMNickFixupText value, const char *literal)
{
    return value.text && value.length == strlen(literal) && !memcmp(value.text, literal, value.length);
}

static int hexadecimal(const char *text, MMU32 *value)
{
    unsigned i;
    MMU32 number = 0;
    for (i = 0; i < 8; ++i)
    {
        unsigned digit;
        if (text[i] >= '0' && text[i] <= '9')
            digit = (unsigned)(text[i] - '0');
        else if (text[i] >= 'a' && text[i] <= 'f')
            digit = (unsigned)(text[i] - 'a') + 10;
        else
            return 0;
        number = (number << 4) | digit;
    }
    *value = number;
    return 1;
}

static int valid_name(MMNickFixupText name)
{
    MMU32 type, number;
    const char *text = name.text;
    return name.length == MM_NICK_IMAGE_NAME_BYTES - 1 && text && text[0] >= '0' &&
           text[0] - '0' < MM_NICK_ARCHIVE_COUNT && text[1] == '-' && text[10] == '-' &&
           !memcmp(text + 19, ".bin", 4) && hexadecimal(text + 2, &type) && mm_nick_is_image_type(type) &&
           hexadecimal(text + 11, &number);
}

static void copy_text(char *out, MMNickFixupText text)
{
    memcpy(out, text.text, text.length);
    out[text.length] = '\0';
}

MMNickFixupResult mm_nick_fixup_plan_open(const MMNickFixupFields *fields, MMNickFixupPlan **out)
{
    MMNickFixupText text;
    MMNickFixupPlan *plan;
    size_t count;
    void *context = fields->context;
    int status = fields->text(context, 0, MM_NICK_FIXUP_SCHEMA, &text);
    if (status <= 0 || !equals(text, "3dmm-nick-image-fixups-1"))
        return status < 0 ? MM_NICK_FIXUP_HOST_ERROR : MM_NICK_FIXUP_HEADER_ERROR;
    status = fields->text(context, 0, MM_NICK_FIXUP_RULES, &text);
    if (status <= 0 || !equals(text, "nick-chunk-rules-1-pencil-palette"))
        return status < 0 ? MM_NICK_FIXUP_HOST_ERROR : MM_NICK_FIXUP_HEADER_ERROR;
    status = fields->image_count(context, &count);
    if (status <= 0 || !count || count > MM_NICK_FIXUP_MAX_IMAGES)
        return status < 0 ? MM_NICK_FIXUP_HOST_ERROR : MM_NICK_FIXUP_HEADER_ERROR;
    status = fields->text(context, 0, MM_NICK_FIXUP_STATE_DIGEST, &text);
    if (status <= 0 || !mm_sha256_text_valid(text.text, text.length))
        return status < 0 ? MM_NICK_FIXUP_HOST_ERROR : MM_NICK_FIXUP_HEADER_ERROR;
    plan = (MMNickFixupPlan *)calloc(1, sizeof(*plan));
    if (!plan)
        return MM_NICK_FIXUP_MEMORY;
    plan->count = count;
    copy_text(plan->state_digest, text);
    *out = plan;
    return MM_NICK_FIXUP_OK;
}

static size_t image_position(const MMNickFixupPlan *plan, const char *name, size_t count, int *found)
{
    size_t first = 0, last = count;
    while (first < last)
    {
        size_t middle = first + (last - first) / 2;
        if (strcmp(plan->images[plan->ordered[middle]].name, name) < 0)
            first = middle + 1;
        else
            last = middle;
    }
    *found = first < count && !strcmp(plan->images[plan->ordered[first]].name, name);
    return first;
}

static MMNickFixupResult load_image(MMNickFixupPlan *plan, const MMNickFixupFields *fields, size_t index)
{
    MMNickFixupImage *image = &plan->images[index];
    void *context = fields->context;
    MMNickFixupText text;
    size_t position;
    int status, found;
    status = fields->text(context, index, MM_NICK_FIXUP_NAME, &text);
    if (status <= 0 || !valid_name(text))
        return status < 0 ? MM_NICK_FIXUP_HOST_ERROR : MM_NICK_FIXUP_IMAGE_ERROR;
    copy_text(image->name, text);
    position = image_position(plan, image->name, index, &found);
    if (found)
        return MM_NICK_FIXUP_IMAGE_ERROR;
    status = fields->image_size(context, index, &image->size);
    if (status <= 0 || !image->size || image->size > MM_NICK_FIXUP_MAX_IMAGE_BYTES)
        return status < 0 ? MM_NICK_FIXUP_HOST_ERROR : MM_NICK_FIXUP_IMAGE_ERROR;
    status = fields->text(context, index, MM_NICK_FIXUP_IMAGE_DIGEST, &text);
    if (status <= 0 || !mm_sha256_text_valid(text.text, text.length))
        return status < 0 ? MM_NICK_FIXUP_HOST_ERROR : MM_NICK_FIXUP_IMAGE_ERROR;
    copy_text(image->digest, text);
    image->mode = MM_NICK_FIXUP_NO_RESIDUAL;
    image->source_digest[0] = image->delta_digest[0] = '\0';
    status = fields->text(context, index, MM_NICK_FIXUP_MODE, &text);
    if (status < 0)
        return MM_NICK_FIXUP_HOST_ERROR;
    if (status)
    {
        if (equals(text, "xor"))
            image->mode = MM_NICK_FIXUP_XOR;
        else if (equals(text, "add"))
            image->mode = MM_NICK_FIXUP_ADD;
        else
            return MM_NICK_FIXUP_RESIDUAL_ERROR;
        status = fields->text(context, index, MM_NICK_FIXUP_SOURCE_DIGEST, &text);
        if (status <= 0 || !mm_sha256_text_valid(text.text, text.length))
            return status < 0 ? MM_NICK_FIXUP_HOST_ERROR : MM_NICK_FIXUP_RESIDUAL_ERROR;
        copy_text(image->source_digest, text);
        status = fields->text(context, index, MM_NICK_FIXUP_DELTA_DIGEST, &text);
        if (status <= 0 || !mm_sha256_text_valid(text.text, text.length))
            return status < 0 ? MM_NICK_FIXUP_HOST_ERROR : MM_NICK_FIXUP_RESIDUAL_ERROR;
        copy_text(image->delta_digest, text);
    }
    memmove(plan->ordered + position + 1, plan->ordered + position, (index - position) * sizeof(*plan->ordered));
    plan->ordered[position] = (unsigned short)index;
    return MM_NICK_FIXUP_OK;
}

MMNickFixupResult mm_nick_fixup_plan_read(MMNickFixupPlan *plan, const MMNickFixupFields *fields, size_t zip_count,
                                          int (*has_member)(void *, const char *), void *zip)
{
    size_t index, expected_members = 1;
    MMU32 remaining = MM_NICK_FIXUP_MAX_RESIDUAL_BYTES;
    plan->images = (MMNickFixupImage *)malloc(plan->count * sizeof(*plan->images));
    plan->ordered = (unsigned short *)malloc(plan->count * sizeof(*plan->ordered));
    if (!plan->images || !plan->ordered)
        return MM_NICK_FIXUP_MEMORY;
    for (index = 0; index < plan->count; ++index)
    {
        MMNickFixupResult result = load_image(plan, fields, index);
        if (result != MM_NICK_FIXUP_OK)
            return result;
    }
    if (!has_member(zip, "manifest.json"))
        return MM_NICK_FIXUP_MEMBERS_ERROR;
    for (index = 0; index < plan->count; ++index)
    {
        const MMNickFixupImage *image = &plan->images[index];
        char member[MM_NICK_ZIP_NAME_BYTES];
        if (image->mode == MM_NICK_FIXUP_NO_RESIDUAL)
            continue;
        mm_nick_fixup_member_name(image, member);
        if (image->size > remaining || !has_member(zip, member))
            return MM_NICK_FIXUP_MEMBERS_ERROR;
        remaining -= image->size;
        ++expected_members;
    }
    return expected_members == zip_count ? MM_NICK_FIXUP_OK : MM_NICK_FIXUP_MEMBERS_ERROR;
}

void mm_nick_fixup_plan_destroy(MMNickFixupPlan *plan)
{
    if (plan)
    {
        free(plan->ordered);
        free(plan->images);
        free(plan);
    }
}

const char *mm_nick_fixup_state_digest(const MMNickFixupPlan *plan)
{
    return plan->state_digest;
}

size_t mm_nick_fixup_image_count(const MMNickFixupPlan *plan)
{
    return plan->count;
}

const MMNickFixupImage *mm_nick_fixup_image_at(const MMNickFixupPlan *plan, size_t index)
{
    return &plan->images[index];
}

int mm_nick_fixup_has_image(const MMNickFixupPlan *plan, const char *name)
{
    int found;
    image_position(plan, name, plan->count, &found);
    return found;
}

void mm_nick_fixup_member_name(const MMNickFixupImage *image, char name[MM_NICK_ZIP_NAME_BYTES])
{
    static const char prefix[] = "images/";
    memcpy(name, prefix, sizeof(prefix) - 1);
    memcpy(name + sizeof(prefix) - 1, image->name, sizeof(image->name));
}
