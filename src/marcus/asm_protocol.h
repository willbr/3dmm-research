#ifndef MARCUS_ASM_PROTOCOL_H
#define MARCUS_ASM_PROTOCOL_H
#include "asm_wire.h"
#include "mm/preview_render.h"
#include <algorithm>
#include <cstdint>
namespace MarcusASM
{
// ASM6 also requires actor-capable live insertion. Older helpers use the same
// wire sizes but reject actor templates as if every added object were a prop.
using PropOffset = MMMovieActorPlacement;
using Request = MarcusASMRequest;
using Reply = MarcusASMReply;
inline void SetRevision(Request &request, std::uint64_t revision)
{
    request.edit_revision_low = static_cast<MMU32>(revision);
    request.edit_revision_high = static_cast<MMU32>(revision >> 32);
}
inline std::uint64_t Revision(const Request &request)
{
    return (std::uint64_t(request.edit_revision_high) << 32) | request.edit_revision_low;
}
inline Request Encode(int scene, int frame, const MMPreviewView &v)
{
    Request r{};
    r.magic = MARCUS_ASM_MAGIC;
    r.last_frame = -1;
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
inline MMPreviewView Decode(const Request &r)
{
    MMPreviewView v{};
    v.width = r.width;
    v.height = r.height;
    v.yaw = r.yaw;
    v.pitch = r.pitch;
    v.zoom = r.zoom;
    v.roll = r.roll;
    v.vertical_fov = r.fov;
    v.near_clip = r.near_clip;
    v.position[0] = r.x;
    v.position[1] = r.y;
    v.position[2] = r.z;
    v.object = r.orbit_object;
    v.display = r.display_mode;
    v.axis = r.axis_view;
    v.authored = (r.flags & 1) != 0;
    v.output_resolution = (r.flags & 2) != 0;
    v.free_camera = (r.flags & 4) != 0;
    v.frame_camera = (r.flags & 8) != 0;
    v.stable_orbit = (r.flags & 16) != 0;
    v.depth = (r.flags & 32) != 0;
    v.fit_depth = (r.flags & 64) != 0;
    v.orthographic = (r.flags & 128) != 0;
    return v;
}
inline MarcusASMProjection Encode(const MMPreviewProjection &v)
{
    MarcusASMProjection out{};
    out.valid = v.valid;
    std::copy_n(v.transform, 12, out.transform);
    out.vertical_fov = v.vertical_fov;
    out.aspect = v.aspect;
    out.near_clip = v.near_clip;
    out.far_clip = v.far_clip;
    out.display_depth = v.display_depth;
    out.orthographic = v.orthographic;
    out.ortho_height = v.ortho_height;
    return out;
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
