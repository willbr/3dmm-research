#include "gpu_device.h"
#include "gpu_shaders.h"
#include "legacy_scan.h"
#include "mm/preview_diagnostic_services.h"
#include <SDL3/SDL.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

enum { MaxTriangles = 1024 * 1024, MaxTexels = 16 * 1024 * 1024, MaxTileEntries = 16 * 1024 * 1024 };

typedef struct Vertex
{
    float x, y, z, q;
} Vertex;

typedef struct RasterTriangle
{
    Vertex position[3], varying[3];
    Uint32 texture[4], shade[4];
    MarcusLegacyScan scan;
} RasterTriangle;

typedef struct Parameters
{
    Uint32 width, height, tiles_x, background;
    Uint32 mode, overlay, filter, palette;
    float near_clip, far_clip, tangent_x, tangent_y;
    Uint32 orthographic, opaque_background;
    float ortho_height, wire_width;
    Uint32 first_triangle, padding[3];
} Parameters;

typedef char MarcusGPUTriangleLayout[sizeof(RasterTriangle) == 240 ? 1 : -1];
typedef char MarcusGPUUniformLayout[sizeof(Parameters) == 80 ? 1 : -1];

typedef struct MapEntry
{
    BrRasterMap map;
    Uint32 offset;
} MapEntry;

struct MarcusGPUDevice
{
    SDL_GPUDevice *device;
    SDL_GPUComputePipeline *compute_pipeline;
    SDL_GPUGraphicsPipeline *graphics_pipeline, *strict_pipeline;
    int compute, video, failed;
    MMU32 width, height;
    RasterTriangle *triangles;
    Uint32 *texels;
    MapEntry *maps;
    size_t triangle_count, texel_count, map_count;
    size_t triangle_capacity, texel_capacity, map_capacity, rgba_capacity;
    MarcusRenderOptions options;
    MMPreviewProjection projection;
    Uint32 palette[256];
    int opaque_background, rgba_ready;
    unsigned char *rgba;
};

static int gpu_error(MarcusGPUError *error, int code, const char *message)
{
    error->code = code;
    SDL_strlcpy(error->message, message, sizeof(error->message));
    return 0;
}

static int sdl_failure(MarcusGPUError *error, const char *message)
{
    error->code = MARCUS_GPU_FAILURE;
    SDL_snprintf(error->message, sizeof(error->message), "%s: %s", message, SDL_GetError());
    return 0;
}

static int create_compute(MarcusGPUDevice *gpu, SDL_GPUShaderFormat format, MarcusGPUError *error)
{
    const int dxil = format == SDL_GPU_SHADERFORMAT_DXIL;
    SDL_GPUComputePipelineCreateInfo info = {0};
    info.code = dxil ? compute_dxil.bytes : compute_spv.bytes;
    info.code_size = dxil ? sizeof(compute_dxil.bytes) : sizeof(compute_spv.bytes);
    info.entrypoint = "main";
    info.format = format;
    info.num_readonly_storage_buffers = 3;
    info.num_readwrite_storage_buffers = 1;
    info.num_uniform_buffers = 1;
    info.threadcount_x = info.threadcount_y = 8;
    info.threadcount_z = 1;
    gpu->compute_pipeline = SDL_CreateGPUComputePipeline(gpu->device, &info);
    return gpu->compute_pipeline || sdl_failure(error, "Cannot create BRender compute pipeline");
}

static int create_graphics(MarcusGPUDevice *gpu, SDL_GPUShaderFormat format, MarcusGPUError *error)
{
    const int dxil = format == SDL_GPU_SHADERFORMAT_DXIL;
    SDL_GPUDevice *device = gpu->device;
    SDL_GPUShaderCreateInfo shader = {0};
    SDL_GPUGraphicsPipelineCreateInfo info = {0};
    SDL_GPUColorTargetDescription targets[2] = {{0}};

    if (!SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_R32_UINT, SDL_GPU_TEXTURETYPE_2D,
                                      SDL_GPU_TEXTUREUSAGE_COLOR_TARGET) ||
        !SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTURETYPE_2D,
                                      SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET))
        return gpu_error(error, MARCUS_GPU_UNSUPPORTED, "GPU does not support the indexed colour and depth targets.");
    shader.code = dxil ? vertex_dxil.bytes : vertex_spv.bytes;
    shader.code_size = dxil ? sizeof(vertex_dxil.bytes) : sizeof(vertex_spv.bytes);
    shader.entrypoint = "main";
    shader.format = format;
    shader.stage = SDL_GPU_SHADERSTAGE_VERTEX;
    shader.num_storage_buffers = 1;
    shader.num_uniform_buffers = 1;
    info.vertex_shader = SDL_CreateGPUShader(device, &shader);
    if (!info.vertex_shader)
        return sdl_failure(error, "Cannot create GPU vertex shader");
    shader.code = dxil ? fragment_dxil.bytes : fragment_spv.bytes;
    shader.code_size = dxil ? sizeof(fragment_dxil.bytes) : sizeof(fragment_spv.bytes);
    shader.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    shader.num_storage_buffers = 3;
    info.fragment_shader = SDL_CreateGPUShader(device, &shader);
    if (!info.fragment_shader)
    {
        sdl_failure(error, "Cannot create GPU fragment shader");
        SDL_ReleaseGPUShader(device, info.vertex_shader);
        return 0;
    }

    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
    info.depth_stencil_state.enable_depth_test = 1;
    info.depth_stencil_state.enable_depth_write = 1;
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
    targets[0].format = SDL_GPU_TEXTUREFORMAT_R32_UINT;
    targets[1].format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    targets[1].blend_state.enable_blend = 1;
    targets[1].blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    targets[1].blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    targets[1].blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    targets[1].blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    targets[1].blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    targets[1].blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    info.target_info.color_target_descriptions = targets;
    info.target_info.num_color_targets = 2;
    info.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    info.target_info.has_depth_stencil_target = 1;
    gpu->graphics_pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    if (gpu->graphics_pipeline)
    {
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
        gpu->strict_pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    }
    if (!gpu->strict_pipeline)
        sdl_failure(error, "Cannot create SDL GPU graphics pipeline");
    SDL_ReleaseGPUShader(device, info.vertex_shader);
    SDL_ReleaseGPUShader(device, info.fragment_shader);
    return gpu->strict_pipeline != NULL;
}

MarcusGPUDevice *marcus_gpu_create(int compute, MarcusGPUError *error)
{
    MarcusGPUDevice *gpu = calloc(1, sizeof(*gpu));
    SDL_GPUShaderFormat format;
    if (!gpu)
    {
        gpu_error(error, MARCUS_GPU_MEMORY, "Cannot allocate a GPU renderer.");
        return NULL;
    }
    gpu->compute = compute;
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
        sdl_failure(error, "Cannot initialize GPU video");
    else
    {
        gpu->video = 1;
        gpu->device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL, 0, NULL);
        if (!gpu->device)
            sdl_failure(error, "Cannot create an SDL GPU device");
        else
        {
            format = SDL_GetGPUShaderFormats(gpu->device) & SDL_GPU_SHADERFORMAT_DXIL
                ? SDL_GPU_SHADERFORMAT_DXIL : SDL_GPU_SHADERFORMAT_SPIRV;
            if (compute ? create_compute(gpu, format, error) : create_graphics(gpu, format, error))
                return gpu;
        }
    }
    marcus_gpu_destroy(gpu);
    return NULL;
}

void marcus_gpu_destroy(MarcusGPUDevice *gpu)
{
    if (!gpu)
        return;
    if (gpu->compute_pipeline)
        SDL_ReleaseGPUComputePipeline(gpu->device, gpu->compute_pipeline);
    if (gpu->graphics_pipeline)
        SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->graphics_pipeline);
    if (gpu->strict_pipeline)
        SDL_ReleaseGPUGraphicsPipeline(gpu->device, gpu->strict_pipeline);
    if (gpu->device)
        SDL_DestroyGPUDevice(gpu->device);
    if (gpu->video)
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    free(gpu->triangles);
    free(gpu->texels);
    free(gpu->maps);
    free(gpu->rgba);
    free(gpu);
}

void marcus_gpu_configure(MarcusGPUDevice *gpu, const MarcusRenderOptions *options)
{
    gpu->options = *options;
}

void marcus_gpu_frame(MarcusGPUDevice *gpu, const MMPreviewProjection *projection,
                      const unsigned char *palette, int opaque)
{
    unsigned i;
    gpu->projection = *projection;
    gpu->opaque_background = opaque != 0;
    for (i = 0; i < 256; ++i)
        gpu->palette[i] = (Uint32)palette[i * 4] | ((Uint32)palette[i * 4 + 1] << 8) |
                          ((Uint32)palette[i * 4 + 2] << 16) | 0xff000000u;
}

int marcus_gpu_begin(MarcusGPUDevice *gpu, MMU32 width, MMU32 height, MarcusGPUError *error)
{
    gpu->width = gpu->height = 0;
    gpu->failed = gpu->rgba_ready = 0;
    gpu->triangle_count = gpu->texel_count = gpu->map_count = 0;
    if (gpu->maps)
        memset(gpu->maps, 0, gpu->map_capacity * sizeof(*gpu->maps));
    if (!width || !height || width > MM_PREVIEW_MAX_DIMENSION || height > MM_PREVIEW_MAX_DIMENSION)
        return gpu_error(error, MARCUS_GPU_GEOMETRY, "GPU frame dimensions exceed the preview limit.");
    gpu->width = width;
    gpu->height = height;
    return 1;
}

static void *reserve(void *items, size_t *capacity, size_t item_size, size_t count, size_t limit)
{
    size_t next;
    void *grown;
    if (count <= *capacity)
        return items;
    if (count > limit)
        return NULL;
    next = *capacity ? *capacity : 256;
    while (next < count && next <= limit / 2)
        next *= 2;
    if (next < count)
        next = count;
    grown = realloc(items, next * item_size);
    if (grown)
        *capacity = next;
    return grown;
}

static MapEntry *map_slot(MapEntry *table, size_t capacity, const BrRasterMap *map)
{
    int dimensions[3];
    size_t slot, mask = capacity - 1;
    Uint32 hash = SDL_murmur3_32(&map->pixels, sizeof(map->pixels), 0);
    dimensions[0] = map->width;
    dimensions[1] = map->height;
    dimensions[2] = map->stride;
    slot = SDL_murmur3_32(dimensions, sizeof(dimensions), hash) & mask;
    while (table[slot].map.pixels)
    {
        const BrRasterMap *key = &table[slot].map;
        if (key->pixels == map->pixels && key->width == map->width &&
            key->height == map->height && key->stride == map->stride)
            break;
        slot = (slot + 1) & mask;
    }
    return &table[slot];
}

static int grow_map_table(MarcusGPUDevice *gpu)
{
    const size_t capacity = gpu->map_capacity ? gpu->map_capacity * 2 : 64;
    MapEntry *table = calloc(capacity, sizeof(*table));
    size_t i;
    if (!table)
        return 0;
    for (i = 0; i < gpu->map_capacity; ++i)
        if (gpu->maps[i].map.pixels)
            *map_slot(table, capacity, &gpu->maps[i].map) = gpu->maps[i];
    free(gpu->maps);
    gpu->maps = table;
    gpu->map_capacity = capacity;
    return 1;
}

static int copy_map(MarcusGPUDevice *gpu, const BrRasterMap *map, Uint32 *offset)
{
    MapEntry *slot;
    size_t size;
    Uint32 *texels, *target;
    int x, y;
    if (!map->pixels)
        return 1;
    if (map->width <= 0 || map->height <= 0)
        return 0;
    if (gpu->map_capacity)
    {
        slot = map_slot(gpu->maps, gpu->map_capacity, map);
        if (slot->map.pixels)
        {
            *offset = slot->offset;
            return 1;
        }
    }
    if ((size_t)map->width > (MaxTexels - gpu->texel_count) / (size_t)map->height)
        return 0;
    if (gpu->map_count >= gpu->map_capacity / 2 && !grow_map_table(gpu))
        return 0;
    size = (size_t)map->width * map->height;
    texels = reserve(gpu->texels, &gpu->texel_capacity, sizeof(*texels),
                     gpu->texel_count + size, MaxTexels + 256);
    if (!texels)
        return 0;
    gpu->texels = texels;
    target = texels + gpu->texel_count;
    for (y = 0; y < map->height; ++y)
    {
        const unsigned char *row = map->pixels + (ptrdiff_t)y * map->stride;
        for (x = 0; x < map->width; ++x)
            *target++ = row[x];
    }
    slot = map_slot(gpu->maps, gpu->map_capacity, map);
    slot->map = *map;
    slot->offset = *offset = (Uint32)gpu->texel_count;
    gpu->texel_count += size;
    ++gpu->map_count;
    return 1;
}

void marcus_gpu_triangle(MarcusGPUDevice *gpu, const BrRasterTriangle *input)
{
    RasterTriangle *triangles, *out;
    unsigned i;
    if (gpu->failed)
        return;
    triangles = reserve(gpu->triangles, &gpu->triangle_capacity, sizeof(*triangles),
                        gpu->triangle_count + 1, MaxTriangles);
    if (!triangles)
    {
        gpu->failed = 1;
        return;
    }
    gpu->triangles = triangles;
    out = &triangles[gpu->triangle_count];
    memset(out, 0, sizeof(*out));
    if (!copy_map(gpu, &input->texture, &out->texture[0]) || !copy_map(gpu, &input->shade, &out->shade[0]))
    {
        gpu->failed = 1;
        return;
    }
    out->texture[1] = input->texture.pixels ? input->texture.width : 0;
    out->texture[2] = input->texture.height;
    out->texture[3] = input->flags;
    out->shade[1] = input->shade.pixels ? input->shade.width : 0;
    out->shade[2] = input->shade.height;
    marcus_prepare_scan(input, &out->scan);
    for (i = 0; i < 3; ++i)
    {
        const BrRasterVertex *v = &input->vertices[i];
        const float q = v->w > 0 ? 1.f / v->w : 1.f;
        const float perspective = (input->flags & 0x20) ? q : 1.f;
        out->position[i].x = v->x;
        out->position[i].y = v->y;
        out->position[i].z = v->z;
        out->position[i].q = q;
        out->varying[i].x = v->u * perspective;
        out->varying[i].y = v->v * perspective;
        out->varying[i].z = v->intensity;
    }
    ++gpu->triangle_count;
}

const unsigned char *marcus_gpu_rgba(const MarcusGPUDevice *gpu)
{
    return gpu->rgba_ready ? gpu->rgba : NULL;
}

static int tile_coordinate(float pixel, int tiles)
{
    if (pixel < 0)
        return -1;
    if (pixel >= tiles * 16)
        return tiles;
    return (int)(pixel / 16);
}

static int bin_triangles(const MarcusGPUDevice *gpu, int columns, int rows, Uint32 *cursor, Uint32 *entries)
{
    Uint32 i, count = 0;
    for (i = 0; i < gpu->triangle_count; ++i)
    {
        const Vertex *p = gpu->triangles[i].position;
        int x0, y0, x1, y1, x, y;
        if (SDL_isnanf(p[0].x) || SDL_isnanf(p[1].x) || SDL_isnanf(p[2].x) ||
            SDL_isnanf(p[0].y) || SDL_isnanf(p[1].y) || SDL_isnanf(p[2].y))
            continue;
        x0 = SDL_max(0, tile_coordinate(SDL_min(p[0].x, SDL_min(p[1].x, p[2].x)), columns));
        y0 = SDL_max(0, tile_coordinate(SDL_min(p[0].y, SDL_min(p[1].y, p[2].y)), rows));
        x1 = SDL_min(columns - 1, tile_coordinate(SDL_max(p[0].x, SDL_max(p[1].x, p[2].x)), columns));
        y1 = SDL_min(rows - 1, tile_coordinate(SDL_max(p[0].y, SDL_max(p[1].y, p[2].y)), rows));
        if (x0 > x1 || y0 > y1)
            continue;
        count += (Uint32)(x1 - x0 + 1) * (Uint32)(y1 - y0 + 1);
        if (count > MaxTileEntries)
            return -1;
        for (y = y0; y <= y1; ++y)
            for (x = x0; x <= x1; ++x)
            {
                const Uint32 position = cursor[y * columns + x]++;
                if (entries)
                    entries[position] = i;
            }
    }
    return (int)count;
}

static int collect_bins(const MarcusGPUDevice *gpu, Uint32 **bins, Uint32 *bytes, MarcusGPUError *error)
{
    const int columns = (gpu->width + 15) / 16, rows = (gpu->height + 15) / 16;
    const int tiles = columns * rows;
    Uint32 *cursor = calloc(tiles, sizeof(*cursor));
    Uint32 *result;
    Uint32 offset = tiles + 1;
    int entries, i;
    if (!cursor)
        return gpu_error(error, MARCUS_GPU_MEMORY, "Cannot allocate GPU tile counters.");
    entries = bin_triangles(gpu, columns, rows, cursor, NULL);
    if (entries < 0)
    {
        free(cursor);
        return gpu_error(error, MARCUS_GPU_GEOMETRY, "GPU tile budget exceeded.");
    }
    result = malloc((offset + entries) * sizeof(*result));
    if (!result)
    {
        free(cursor);
        return gpu_error(error, MARCUS_GPU_MEMORY, "Cannot allocate GPU tile entries.");
    }
    for (i = 0; i < tiles; ++i)
    {
        const Uint32 count = cursor[i];
        result[i] = cursor[i] = offset;
        offset += count;
    }
    result[tiles] = offset;
    bin_triangles(gpu, columns, rows, cursor, result);
    free(cursor);
    *bins = result;
    *bytes = offset * sizeof(*result);
    return 1;
}

enum { TriangleBuffer, TexelBuffer, BinOrSeedBuffer, ResultBuffer, BufferCount };

typedef struct Upload
{
    const void *data;
    Uint32 size;
    SDL_GPUTransferBuffer *transfer;
} Upload;

typedef struct GPUFrame
{
    SDL_GPUBuffer *buffers[BufferCount];
    Upload uploads[BufferCount];
    SDL_GPUTransferBuffer *download;
    SDL_GPUTexture *colour, *rgba, *depth;
    SDL_GPUCommandBuffer *commands;
    Uint32 *seed, *bins;
} GPUFrame;

static void release_frame(SDL_GPUDevice *device, GPUFrame *frame)
{
    unsigned i;
    if (frame->commands)
        SDL_CancelGPUCommandBuffer(frame->commands);
    for (i = 0; i < BufferCount; ++i)
    {
        if (frame->buffers[i])
            SDL_ReleaseGPUBuffer(device, frame->buffers[i]);
        if (frame->uploads[i].transfer)
            SDL_ReleaseGPUTransferBuffer(device, frame->uploads[i].transfer);
    }
    if (frame->download)
        SDL_ReleaseGPUTransferBuffer(device, frame->download);
    if (frame->colour)
        SDL_ReleaseGPUTexture(device, frame->colour);
    if (frame->rgba)
        SDL_ReleaseGPUTexture(device, frame->rgba);
    if (frame->depth)
        SDL_ReleaseGPUTexture(device, frame->depth);
    free(frame->seed);
    free(frame->bins);
}

static void seed_pixels(const MarcusGPUDevice *gpu, const MMPreviewBuffer *buffer, Uint32 *seed)
{
    MMU32 x, y;
    for (y = 0; y < gpu->height; ++y)
    {
        const unsigned char *colour = buffer->colour + (ptrdiff_t)y * buffer->colour_stride;
        const unsigned char *depth = buffer->depth + (ptrdiff_t)y * buffer->depth_stride;
        for (x = 0; x < gpu->width; ++x)
        {
            Uint16 z;
            memcpy(&z, depth + x * 2, sizeof(z));
            *seed++ = ((Uint32)z << 8) | colour[x];
        }
    }
}

static int prepare_uploads(MarcusGPUDevice *gpu, const MMPreviewBuffer *buffer, GPUFrame *frame,
                           Uint32 pixel_bytes, MarcusGPUError *error)
{
    Uint32 *texels = reserve(gpu->texels, &gpu->texel_capacity, sizeof(*texels),
                             gpu->texel_count + 256, MaxTexels + 256);
    if (!texels)
        return gpu_error(error, MARCUS_GPU_MEMORY, "Cannot allocate GPU palette storage.");
    gpu->texels = texels;
    memcpy(texels + gpu->texel_count, gpu->palette, sizeof(gpu->palette));
    frame->seed = calloc((size_t)gpu->width * gpu->height * (gpu->compute ? 2 : 1), sizeof(*frame->seed));
    if (!frame->seed)
        return gpu_error(error, MARCUS_GPU_MEMORY, "Cannot allocate GPU frame input.");
    seed_pixels(gpu, buffer, frame->seed);
    frame->uploads[TriangleBuffer].data = gpu->triangles;
    frame->uploads[TriangleBuffer].size = (Uint32)(gpu->triangle_count * sizeof(*gpu->triangles));
    frame->uploads[TexelBuffer].data = texels;
    frame->uploads[TexelBuffer].size = (Uint32)((gpu->texel_count + 256) * sizeof(*texels));
    if (gpu->compute)
    {
        if (!collect_bins(gpu, &frame->bins, &frame->uploads[BinOrSeedBuffer].size, error))
            return 0;
        frame->uploads[BinOrSeedBuffer].data = frame->bins;
        frame->uploads[ResultBuffer].data = frame->seed;
        frame->uploads[ResultBuffer].size = pixel_bytes * 2;
    }
    else
    {
        frame->uploads[BinOrSeedBuffer].data = frame->seed;
        frame->uploads[BinOrSeedBuffer].size = pixel_bytes;
    }
    return 1;
}

static SDL_GPUTransferBuffer *transfer_buffer(SDL_GPUDevice *device, Uint32 size, SDL_GPUTransferBufferUsage usage)
{
    SDL_GPUTransferBufferCreateInfo info = {0};
    info.size = SDL_max(128u, size);
    info.usage = usage;
    return SDL_CreateGPUTransferBuffer(device, &info);
}

static int allocate_buffers(const MarcusGPUDevice *gpu, GPUFrame *frame, Uint32 pixel_bytes, MarcusGPUError *error)
{
    SDL_GPUDevice *device = gpu->device;
    const SDL_GPUBufferUsageFlags read =
        gpu->compute ? SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ : SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
    const unsigned count = gpu->compute ? BufferCount : ResultBuffer;
    unsigned i;
    for (i = 0; i < count; ++i)
    {
        SDL_GPUBufferCreateInfo info = {0};
        Upload *upload = &frame->uploads[i];
        void *mapped;
        info.size = SDL_max(128u, upload->size);
        info.usage = i == ResultBuffer ? SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE : read;
        frame->buffers[i] = SDL_CreateGPUBuffer(device, &info);
        if (!frame->buffers[i])
            return sdl_failure(error, "Cannot allocate GPU buffers");
        if (!upload->size)
            continue;
        upload->transfer = transfer_buffer(device, upload->size, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD);
        mapped = upload->transfer ? SDL_MapGPUTransferBuffer(device, upload->transfer, 0) : NULL;
        if (!mapped)
            return sdl_failure(error, "Cannot map GPU upload");
        memcpy(mapped, upload->data, upload->size);
        SDL_UnmapGPUTransferBuffer(device, upload->transfer);
    }
    frame->download = transfer_buffer(device, pixel_bytes * 2, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD);
    return frame->download || sdl_failure(error, "Cannot allocate GPU download buffer");
}

static int allocate_targets(const MarcusGPUDevice *gpu, GPUFrame *frame, MarcusGPUError *error)
{
    SDL_GPUTextureCreateInfo info = {0};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R32_UINT;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = gpu->width;
    info.height = gpu->height;
    info.layer_count_or_depth = info.num_levels = 1;
    info.sample_count = SDL_GPU_SAMPLECOUNT_1;
    frame->colour = SDL_CreateGPUTexture(gpu->device, &info);
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    frame->rgba = SDL_CreateGPUTexture(gpu->device, &info);
    info.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    frame->depth = SDL_CreateGPUTexture(gpu->device, &info);
    return (frame->colour && frame->rgba && frame->depth) || sdl_failure(error, "Cannot allocate GPU render targets");
}

static void set_parameters(const MarcusGPUDevice *gpu, Parameters *parameters)
{
    const float tangent = SDL_tanf(gpu->projection.vertical_fov * .00872664626f);
    parameters->width = gpu->width;
    parameters->height = gpu->height;
    parameters->tiles_x = (gpu->width + 15) / 16;
    parameters->mode = gpu->options.display_mode;
    parameters->overlay = gpu->options.wire_overlay;
    parameters->filter = gpu->options.texture_filter;
    parameters->palette = (Uint32)gpu->texel_count;
    parameters->near_clip = gpu->projection.near_clip;
    parameters->far_clip = gpu->projection.far_clip;
    parameters->tangent_x = tangent * gpu->projection.aspect;
    parameters->tangent_y = tangent;
    parameters->orthographic = gpu->projection.orthographic;
    parameters->opaque_background = gpu->opaque_background;
    parameters->ortho_height = gpu->projection.ortho_height;
    parameters->wire_width = (float)(1 << gpu->options.antialias) * .7f;
}

static int upload_frame(GPUFrame *frame, MarcusGPUError *error)
{
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(frame->commands);
    unsigned i;
    if (!copy)
        return sdl_failure(error, "Cannot begin GPU upload pass");
    for (i = 0; i < BufferCount; ++i)
    {
        const Upload *upload = &frame->uploads[i];
        if (upload->transfer)
        {
            SDL_GPUTransferBufferLocation source = {0};
            SDL_GPUBufferRegion target = {0};
            source.transfer_buffer = upload->transfer;
            target.buffer = frame->buffers[i];
            target.size = upload->size;
            SDL_UploadToGPUBuffer(copy, &source, &target, 0);
        }
    }
    SDL_EndGPUCopyPass(copy);
    return 1;
}

static int dispatch_compute(const MarcusGPUDevice *gpu, GPUFrame *frame, const Parameters *parameters,
                            MarcusGPUError *error)
{
    SDL_GPUStorageBufferReadWriteBinding output = {0};
    SDL_GPUComputePass *pass;
    output.buffer = frame->buffers[ResultBuffer];
    pass = SDL_BeginGPUComputePass(frame->commands, NULL, 0, &output, 1);
    if (!pass)
        return sdl_failure(error, "Cannot begin GPU compute pass");
    SDL_BindGPUComputePipeline(pass, gpu->compute_pipeline);
    SDL_BindGPUComputeStorageBuffers(pass, 0, frame->buffers, 3);
    SDL_PushGPUComputeUniformData(frame->commands, 0, parameters, sizeof(*parameters));
    SDL_DispatchGPUCompute(pass, (gpu->width + 7) / 8, (gpu->height + 7) / 8, 1);
    SDL_EndGPUComputePass(pass);
    return 1;
}

static void draw_vertices(GPUFrame *frame, SDL_GPURenderPass *pass, SDL_GPUGraphicsPipeline *pipeline,
                          const Parameters *parameters, Uint32 vertices)
{
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_BindGPUVertexStorageBuffers(pass, 0, frame->buffers, 1);
    SDL_BindGPUFragmentStorageBuffers(pass, 0, frame->buffers, 3);
    SDL_PushGPUVertexUniformData(frame->commands, 0, parameters, sizeof(*parameters));
    SDL_PushGPUFragmentUniformData(frame->commands, 0, parameters, sizeof(*parameters));
    SDL_DrawGPUPrimitives(pass, vertices, 1, 0, 0);
}

static int draw_graphics(const MarcusGPUDevice *gpu, GPUFrame *frame, Parameters *parameters, MarcusGPUError *error)
{
    SDL_GPUColorTargetInfo targets[2] = {{0}};
    SDL_GPUDepthStencilTargetInfo depth = {0};
    SDL_GPURenderPass *pass;
    Uint32 first, end;
    targets[0].texture = frame->colour;
    targets[1].texture = frame->rgba;
    targets[0].load_op = targets[1].load_op = SDL_GPU_LOADOP_CLEAR;
    targets[0].store_op = targets[1].store_op = SDL_GPU_STOREOP_STORE;
    depth.texture = frame->depth;
    depth.clear_depth = 1;
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    pass = SDL_BeginGPURenderPass(frame->commands, targets, 2, &depth);
    if (!pass)
        return sdl_failure(error, "Cannot begin GPU render pass");
    parameters->background = 1;
    draw_vertices(frame, pass, gpu->graphics_pipeline, parameters, 3);
    parameters->background = 0;
    /* Preserve draw order and BRender's equal-depth rule for each primitive. */
    for (first = 0; first < gpu->triangle_count; first = end)
    {
        const int strict = gpu->triangles[first].texture[1] == 0;
        end = first + 1;
        while (end < gpu->triangle_count && (gpu->triangles[end].texture[1] == 0) == strict)
            ++end;
        parameters->first_triangle = first;
        draw_vertices(frame, pass, strict ? gpu->strict_pipeline : gpu->graphics_pipeline,
                      parameters, (end - first) * 6);
    }
    SDL_EndGPURenderPass(pass);
    return 1;
}

static int download_frame(const MarcusGPUDevice *gpu, GPUFrame *frame, Uint32 pixel_bytes, MarcusGPUError *error)
{
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(frame->commands);
    SDL_GPUFence *fence;
    int waited;
    if (!copy)
        return sdl_failure(error, "Cannot begin GPU download pass");
    if (gpu->compute)
    {
        SDL_GPUBufferRegion source = {0};
        SDL_GPUTransferBufferLocation target = {0};
        source.buffer = frame->buffers[ResultBuffer];
        source.size = pixel_bytes * 2;
        target.transfer_buffer = frame->download;
        SDL_DownloadFromGPUBuffer(copy, &source, &target);
    }
    else
    {
        SDL_GPUTextureRegion source = {0};
        SDL_GPUTextureTransferInfo target = {0};
        source.texture = frame->colour;
        source.w = gpu->width;
        source.h = gpu->height;
        source.d = 1;
        target.transfer_buffer = frame->download;
        target.pixels_per_row = gpu->width;
        target.rows_per_layer = gpu->height;
        SDL_DownloadFromGPUTexture(copy, &source, &target);
        source.texture = frame->rgba;
        target.offset = pixel_bytes;
        SDL_DownloadFromGPUTexture(copy, &source, &target);
    }
    SDL_EndGPUCopyPass(copy);
    fence = SDL_SubmitGPUCommandBufferAndAcquireFence(frame->commands);
    frame->commands = NULL;
    if (!fence)
        return sdl_failure(error, "Cannot submit GPU frame");
    waited = SDL_WaitForGPUFences(gpu->device, 1, &fence, 1);
    if (!waited)
        sdl_failure(error, "Cannot wait for GPU frame");
    SDL_ReleaseGPUFence(gpu->device, fence);
    return waited;
}

static int read_pixels(MarcusGPUDevice *gpu, const MMPreviewBuffer *buffer, SDL_GPUTransferBuffer *transfer,
                       MarcusGPUError *error)
{
    const Uint32 *pixels = SDL_MapGPUTransferBuffer(gpu->device, transfer, 0);
    const Uint32 *rgba;
    unsigned char *target = gpu->rgba;
    MMU32 x, y;
    if (!pixels)
        return sdl_failure(error, "Cannot read GPU frame");
    rgba = pixels + (size_t)gpu->width * gpu->height;
    for (y = 0; y < gpu->height; ++y)
    {
        unsigned char *colour = buffer->colour + (ptrdiff_t)y * buffer->colour_stride;
        unsigned char *depth = buffer->depth + (ptrdiff_t)y * buffer->depth_stride;
        for (x = 0; x < gpu->width; ++x)
        {
            const Uint32 value = *pixels++;
            const Uint16 z = (Uint16)(value >> 8);
            const Uint32 pixel = *rgba++;
            const unsigned alpha = pixel >> 24;
            unsigned channel;
            colour[x] = (unsigned char)value;
            memcpy(depth + x * 2, &z, sizeof(z));
            for (channel = 0; channel < 3; ++channel)
                target[channel] = alpha ? (unsigned char)SDL_min(255u, ((pixel >> (channel * 8)) & 255u) * 255 / alpha) : 0;
            target[3] = (unsigned char)alpha;
            target += 4;
        }
    }
    SDL_UnmapGPUTransferBuffer(gpu->device, transfer);
    gpu->rgba_ready = 1;
    return 1;
}

int marcus_gpu_end(MarcusGPUDevice *gpu, const MMPreviewBuffer *buffer, MarcusGPUError *error)
{
    const Uint32 pixel_bytes = gpu->width * gpu->height * 4;
    const size_t max_rgba = (size_t)MM_PREVIEW_MAX_DIMENSION * MM_PREVIEW_MAX_DIMENSION * 4;
    GPUFrame frame = {0};
    Parameters parameters = {0};
    unsigned char *rgba;
    int ok = 0;

    if (gpu->failed || !pixel_bytes)
        return gpu_error(error, MARCUS_GPU_GEOMETRY, "Cannot collect GPU geometry: memory or scene budget exceeded.");
    rgba = reserve(gpu->rgba, &gpu->rgba_capacity, sizeof(*rgba), pixel_bytes, max_rgba);
    if (!rgba)
        return gpu_error(error, MARCUS_GPU_MEMORY, "Cannot allocate GPU frame output.");
    gpu->rgba = rgba;
    if (!prepare_uploads(gpu, buffer, &frame, pixel_bytes, error) ||
        !allocate_buffers(gpu, &frame, pixel_bytes, error) ||
        (!gpu->compute && !allocate_targets(gpu, &frame, error)))
        goto done;
    frame.commands = SDL_AcquireGPUCommandBuffer(gpu->device);
    if (!frame.commands)
    {
        sdl_failure(error, "Cannot acquire GPU command buffer");
        goto done;
    }
    set_parameters(gpu, &parameters);
    if (upload_frame(&frame, error) &&
        (gpu->compute ? dispatch_compute(gpu, &frame, &parameters, error) :
                        draw_graphics(gpu, &frame, &parameters, error)) &&
        download_frame(gpu, &frame, pixel_bytes, error))
        ok = read_pixels(gpu, buffer, frame.download, error);
done:
    release_frame(gpu->device, &frame);
    return ok;
}

static void begin_frame(void *context)
{
    MarcusRasterHost *host = context;
    host->begun = 1;
    memset(&host->error, 0, sizeof(host->error));
    mm_preview_actor_diagnostics()->begin(NULL);
}

static int healthy_frame(void *context)
{
    (void)context;
    return mm_preview_actor_diagnostics()->healthy(NULL);
}

static int begin_raster(void *context, const MMPreviewProjection *projection, const unsigned char *palette,
                        int opaque, MMU32 width, MMU32 height)
{
    MarcusRasterHost *host = context;
    marcus_gpu_frame(host->gpu, projection, palette, opaque);
    return marcus_gpu_begin(host->gpu, width, height, &host->error);
}

static void raster_triangle(void *context, const BrRasterTriangle *triangle)
{
    MarcusRasterHost *host = context;
    marcus_gpu_triangle(host->gpu, triangle);
}

static int end_raster(void *context, const MMPreviewBuffer *buffer)
{
    MarcusRasterHost *host = context;
    return marcus_gpu_end(host->gpu, buffer, &host->error);
}

static const unsigned char *raster_rgba(void *context)
{
    MarcusRasterHost *host = context;
    return marcus_gpu_rgba(host->gpu);
}

MMPreviewFrameHost marcus_raster_host(MarcusRasterHost *host, MarcusGPUDevice *gpu)
{
    MMPreviewFrameHost services = {0};
    memset(host, 0, sizeof(*host));
    host->gpu = gpu;
    services.context = host;
    services.begin = begin_frame;
    services.healthy = healthy_frame;
    if (gpu)
    {
        services.raster_begin = begin_raster;
        services.triangle = raster_triangle;
        services.raster_end = end_raster;
        services.raster_rgba = raster_rgba;
    }
    return services;
}
