#ifndef MARCUS_ASM_PROTOCOL_H
#define MARCUS_ASM_PROTOCOL_H
#include "asm_wire.h"
#include "mm/preview_render.h"
#include <algorithm>
#include <cstdint>
namespace MarcusASM
{
using Request = MarcusASMRequest;
using Reply = MarcusASMReply;
inline Request Encode(int scene, int frame, const MMPreviewView &v)
{
    Request r{};
    r.magic = MARCUS_ASM_MAGIC;
    r.scene = scene;
    r.frame = frame;
    r.width = v.width;
    r.height = v.height;
    r.yaw = v.yaw;
    r.pitch = v.pitch;
    r.zoom = v.zoom;
    r.roll = v.roll;
    r.fov = v.vertical_fov;
    r.near_clip = v.near_clip;
    r.x = v.position[0];
    r.y = v.position[1];
    r.z = v.position[2];
    r.orbit_object = v.object;
    r.display_mode = v.display;
    r.axis_view = v.axis;
    r.flags = unsigned(v.authored != 0) | unsigned(v.output_resolution != 0) << 1 | unsigned(v.free_camera != 0) << 2 |
              unsigned(v.frame_camera != 0) << 3 | unsigned(v.stable_orbit != 0) << 4 | unsigned(v.depth != 0) << 5 |
              unsigned(v.fit_depth != 0) << 6 | unsigned(v.orthographic != 0) << 7;
    return r;
}
inline MMPreviewProjection Decode(const MarcusASMProjection &v)
{
    MMPreviewProjection out{};
    out.valid = v.valid != 0;
    std::copy_n(v.transform, 12, out.transform);
    out.vertical_fov = v.vertical_fov;
    out.aspect = v.aspect;
    out.near_clip = v.near_clip;
    out.far_clip = v.far_clip;
    out.display_depth = v.display_depth;
    out.orthographic = v.orthographic != 0;
    out.ortho_height = v.ortho_height;
    return out;
}
} // namespace MarcusASM
#endif
