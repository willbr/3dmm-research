#include "legacy_scan.h"
#include "mm/wide.h"
#include <SDL3/SDL_stdinc.h>
#include <string.h>

typedef char MarcusLegacyScanLayout[sizeof(MarcusLegacyScan) == 112 ? 1 : -1];

typedef struct ScanVertex
{
    MMI32 x, y;
    MMU32 parameter[4];
} ScanVertex;

static void swap_vertices(const ScanVertex **a, const ScanVertex **b)
{
    const ScanVertex *temp = *a;
    *a = *b;
    *b = temp;
}

static void order_vertices(const ScanVertex **a, const ScanVertex **b, const ScanVertex **c, int textured)
{
    /* awtmi.h and ti8_piz.asm use different tie ordering. */
    if ((*a)->y > (*b)->y)
    {
        if ((*c)->y < (*b)->y || (!textured && (*c)->y == (*b)->y))
            swap_vertices(a, c);
        else if ((*a)->y <= (*c)->y)
            swap_vertices(a, b);
        else
        {
            swap_vertices(a, b);
            swap_vertices(b, c);
        }
    }
    else if ((*b)->y > (*c)->y)
    {
        swap_vertices(b, c);
        if ((*a)->y > (*b)->y)
            swap_vertices(a, b);
    }
}

static MMI32 gradient(MMI32 dx, MMI32 dy)
{
    return dy ? mm_signed_word((MMU32)dx * (65536u / (MMU32)dy)) : 0;
}

static MMU32 divide_gradient(Sint64 numerator, MMI32 divisor, int textured)
{
    Uint64 magnitude;
    MMU32 denominator, value;
    if (textured)
    {
        const Sint64 quotient = numerator / divisor;
        return quotient < (-2147483647L - 1) || quotient > 2147483647L ? 0u : (MMU32)quotient;
    }
    magnitude = numerator < 0 ? (Uint64)-numerator : (Uint64)numerator;
    denominator = divisor < 0 ? 0u - (MMU32)divisor : (MMU32)divisor;
    if ((magnitude >> 32) >= denominator)
        return (MMU32)magnitude;
    value = (MMU32)(magnitude / denominator);
    return (numerator < 0) != (divisor < 0) ? 0u - value : value;
}

static int signed_fixed(float value)
{
    return value >= -32768.0f && value < 32768.0f;
}

static int read_vertices(const BrRasterTriangle *triangle, ScanVertex vertices[3])
{
    unsigned i;
    for (i = 0; i < 3; ++i)
    {
        ScanVertex *vertex = &vertices[i];
        if (triangle->raster_mode)
        {
            vertex->x = triangle->fixed_vertices[i].x;
            vertex->y = triangle->fixed_vertices[i].y;
            vertex->parameter[0] = (MMU32)triangle->fixed_vertices[i].z;
            vertex->parameter[1] = (MMU32)triangle->fixed_vertices[i].intensity;
            vertex->parameter[2] = (MMU32)triangle->fixed_vertices[i].u;
            vertex->parameter[3] = (MMU32)triangle->fixed_vertices[i].v;
        }
        else
        {
            const BrRasterVertex *source = &triangle->vertices[i];
            if (!signed_fixed(source->x) || !signed_fixed(source->y) ||
                !signed_fixed(source->intensity) || !signed_fixed(source->u) || !signed_fixed(source->v) ||
                !(source->z >= 0.0f && source->z < 65536.0f))
                return 0;
            vertex->x = (MMI32)(source->x * 65536);
            vertex->y = (MMI32)(source->y * 65536);
            vertex->parameter[0] = (MMU32)((double)source->z * 65536);
            vertex->parameter[1] = (MMU32)(MMI32)(source->intensity * 65536);
            vertex->parameter[2] = (MMU32)(MMI32)(source->u * 65536);
            vertex->parameter[3] = (MMU32)(MMI32)(source->v * 65536);
        }
    }
    return 1;
}

void marcus_prepare_scan(const BrRasterTriangle *triangle, MarcusLegacyScan *scan)
{
    const int textured = triangle->texture.pixels != NULL;
    ScanVertex vertices[3];
    const ScanVertex *a = &vertices[0], *b = &vertices[1], *c = &vertices[2];
    MMI32 x0, x1, x2, y0, y1, y2, long_x, long_y, top_x, top_y, divisor;
    MMI32 long_gradient, top_gradient, bottom_gradient;
    int long_left;
    unsigned i;

    memset(scan, 0, sizeof(*scan));
    if (triangle->raster_mode == 3 || (!triangle->raster_mode && (triangle->flags & 0x20)) ||
        !read_vertices(triangle, vertices))
    {
        scan->y[3] = -1;
        return;
    }
    order_vertices(&a, &b, &c, textured);
    x0 = a->x >> 16; x1 = b->x >> 16; x2 = c->x >> 16;
    y0 = a->y >> 16; y1 = b->y >> 16; y2 = c->y >> 16;
    long_x = x2 - x0; long_y = y2 - y0; top_x = x1 - x0; top_y = y1 - y0;
    divisor = mm_signed_word((MMU32)top_x * long_y - (MMU32)long_x * top_y);
    if (!long_y || !divisor)
        return;

    long_gradient = gradient(long_x, long_y);
    top_gradient = gradient(top_x, top_y);
    bottom_gradient = gradient(x2 - x1, y2 - y1);
    long_left = textured ? ((top_y && top_gradient >= long_gradient) ||
                            (y2 != y1 && bottom_gradient < long_gradient)) : divisor > 0;
    scan->y[0] = y0; scan->y[1] = y1; scan->y[2] = y2; scan->y[3] = 1 | (long_left ? 2 : 0);
    scan->edges[0] = x0; scan->edges[1] = long_gradient;
    scan->edges[2] = x1; scan->edges[3] = top_gradient;
    scan->bottom[0] = bottom_gradient;
    for (i = 0; i < 4; ++i)
    {
        const MMI32 ab = mm_signed_word(b->parameter[i] - a->parameter[i]);
        const MMI32 ac = mm_signed_word(c->parameter[i] - a->parameter[i]);
        const MMU32 dx = divide_gradient((Sint64)ab * long_y - (Sint64)ac * top_y, divisor, textured);
        const MMU32 dy = divide_gradient((Sint64)ac * top_x - (Sint64)ab * long_x, divisor, textured);
        const MMI32 signed_dx = mm_signed_word(dx);
        const MMU32 half = textured ? (MMU32)(signed_dx / 2) : (MMU32)(signed_dx >> 1) + (dx & 1u);
        scan->parameter[i][0] = a->parameter[i] + half;
        scan->parameter[i][1] = dx;
        scan->parameter[i][2] = (MMU32)(long_gradient >> 16) * dx + dy;
    }
}
