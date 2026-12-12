#include "preview_input.h"
#include <SDL3/SDL_stdinc.h>
#include <ctype.h>
#include <float.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

static int get_character(MarcusPreviewInput *input)
{
    if (input->stream)
        return fgetc(input->stream);
    return *input->text ? (unsigned char)*input->text++ : EOF;
}

static void put_back(MarcusPreviewInput *input, int ch)
{
    if (ch != EOF)
    {
        if (input->stream)
            ungetc(ch, input->stream);
        else
            --input->text;
    }
}

static int first_character(MarcusPreviewInput *input)
{
    int ch;
    do { ch = get_character(input); } while (isspace(ch));
    return ch;
}

static int digit(int ch)
{
    return ch >= '0' && ch <= '9';
}

static int read_integer(MarcusPreviewInput *input, Uint64 max, Uint64 min_magnitude, Uint64 *result, int *negative)
{
    int ch = first_character(input), valid = 1;
    Uint64 value = 0, limit;
    *negative = ch == '-';
    if (ch == '+' || ch == '-')
        ch = get_character(input);
    limit = *negative ? min_magnitude : max;
    if (!digit(ch))
        valid = 0;
    while (digit(ch))
    {
        const unsigned part = (unsigned)(ch - '0');
        if (value > limit / 10 || (value == limit / 10 && part > limit % 10))
            valid = 0;
        if (valid)
            value = value * 10 + part;
        ch = get_character(input);
    }
    put_back(input, ch);
    *result = value;
    return valid;
}

static Sint64 signed_value(Uint64 magnitude, int negative)
{
    return magnitude && negative ? -(Sint64)(magnitude - 1) - 1 : (Sint64)magnitude;
}

static int read_pair(MarcusPreviewInput *input, int *slot, Sint64 *value)
{
    const Uint64 maximum = ((Uint64)1 << 63) - 1;
    Uint64 magnitude;
    int negative;
    if (!read_integer(input, INT_MAX, (Uint64)INT_MAX + 1, &magnitude, &negative))
        return 0;
    *slot = (int)signed_value(magnitude, negative);
    if (!read_integer(input, maximum, maximum + 1, &magnitude, &negative))
        return 0;
    *value = signed_value(magnitude, negative);
    return 1;
}

int marcus_preview_read_position(void *context, int *scene, long *frame, int *fits)
{
    Sint64 value;
    if (!read_pair(context, scene, &value))
        return MARCUS_PREVIEW_END;
    *fits = value >= LONG_MIN && value <= LONG_MAX;
    *frame = *fits ? (long)value : 0;
    return MARCUS_PREVIEW_REQUEST;
}

int marcus_preview_read_model(MarcusPreviewInput *input, MMU32 *chunk, int *fits)
{
    Sint64 value;
    int slot;
    if (!read_pair(input, &slot, &value))
        return MARCUS_PREVIEW_END;
    *fits = value >= 0 && value <= (Sint64)0xffffffffUL;
    *chunk = *fits ? (MMU32)value : 0;
    return MARCUS_PREVIEW_REQUEST;
}

static int append_character(MarcusPreviewInput *input, MarcusPreviewToken *token, int ch)
{
    if (token->length == token->capacity)
    {
        const size_t capacity = token->capacity ? token->capacity * 2 : 64;
        char *text = capacity > token->capacity ? realloc(token->text, capacity) : NULL;
        if (!text)
        {
            input->memory = 1;
            return 0;
        }
        token->text = text;
        token->capacity = capacity;
    }
    token->text[token->length++] = (char)ch;
    return 1;
}

static int read_word(MarcusPreviewInput *input, int ch, MarcusPreviewToken *token, int quoted)
{
    token->length = 0;
    if (quoted && ch == '"')
    {
        while ((ch = get_character(input)) != '"')
        {
            if (ch == '\\')
                ch = get_character(input);
            if (ch == EOF || !append_character(input, token, ch))
                return 0;
        }
    }
    else
    {
        if (ch == EOF)
            return 0;
        do
        {
            if (!append_character(input, token, ch))
                return 0;
            ch = get_character(input);
        } while (ch != EOF && !isspace(ch));
        put_back(input, ch);
    }
    return append_character(input, token, 0);
}

static int read_digits(MarcusPreviewInput *input, int *ch)
{
    while (digit(*ch))
    {
        if (!append_character(input, &input->token, *ch))
            return 0;
        *ch = get_character(input);
    }
    return 1;
}

static int read_sign(MarcusPreviewInput *input, int *ch)
{
    if (*ch == '+' || *ch == '-')
    {
        if (!append_character(input, &input->token, *ch))
            return 0;
        *ch = get_character(input);
    }
    return 1;
}

static int read_float(MarcusPreviewInput *input, float *output)
{
    int ch = first_character(input);
    size_t start, end;
    double value;
    input->token.length = 0;
    if (!read_sign(input, &ch))
        return 0;
    start = input->token.length;
    if (!read_digits(input, &ch))
        return 0;
    end = input->token.length;
    if (ch == '.')
    {
        if (!append_character(input, &input->token, ch))
            return 0;
        ch = get_character(input);
        if (!read_digits(input, &ch))
            return 0;
        end = input->token.length - 1;
    }
    if (start == end)
        return 0;
    if (ch == 'e' || ch == 'E')
    {
        if (!append_character(input, &input->token, ch))
            return 0;
        ch = get_character(input);
        if (!read_sign(input, &ch) || !digit(ch) || !read_digits(input, &ch))
            return 0;
    }
    put_back(input, ch);
    if (!append_character(input, &input->token, 0))
        return 0;
    value = strtod(input->token.text, NULL);
    if (value < -FLT_MAX || value > FLT_MAX)
        return 0;
    *output = (float)value;
    return 1;
}

int marcus_preview_read_view(MarcusPreviewInput *input, MarcusThumbnailView *view)
{
    return read_float(input, &view->yaw) && read_float(input, &view->pitch) && read_float(input, &view->zoom);
}

static int read_dimension(MarcusPreviewInput *input, MMU32 *output)
{
    Uint64 value;
    int negative;
    if (!read_integer(input, 0xffffffffUL, 0xffffffffUL, &value, &negative))
        return 0;
    *output = negative ? 0U - (MMU32)value : (MMU32)value;
    return 1;
}

int marcus_preview_read_text(MarcusPreviewInput *input, MarcusPreviewTextRequest *request)
{
    const int ch = first_character(input);
    if (ch == EOF)
        return MARCUS_PREVIEW_END;
    if (!read_word(input, ch, &input->token, 0))
        return MARCUS_PREVIEW_INVALID;
    if (input->token.length != sizeof("view"))
        return MARCUS_PREVIEW_INVALID;
    request->load_path = NULL;
    if (!strcmp(input->token.text, "load"))
    {
        if (!read_word(input, first_character(input), &input->path, 1))
            return MARCUS_PREVIEW_INVALID;
        request->load_path = input->path.text;
    }
    else if (strcmp(input->token.text, "view"))
        return MARCUS_PREVIEW_INVALID;
    if (!marcus_preview_read_view(input, &request->view) || !read_dimension(input, &request->view.width) ||
        !read_dimension(input, &request->view.height))
        return MARCUS_PREVIEW_INVALID;
    return MARCUS_PREVIEW_REQUEST;
}

void marcus_preview_input_dispose(MarcusPreviewInput *input)
{
    free(input->token.text);
    free(input->path.text);
}
