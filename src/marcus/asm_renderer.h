#ifndef MARCUS_ASM_RENDERER_H
#define MARCUS_ASM_RENDERER_H
#include "asm_protocol.h"
#include "mm/archive.h"
#include <memory>
#include <string>
struct MarcusPlayer;
struct MarcusSceneRenderSnapshot;
struct MMPreviewOwnedFrame;
// Geometry only: captions, scrolling, audio and transitions stay in the host.
bool MarcusRenderLocalWorld(MarcusPlayer *, const MMPreviewView &, MMPreviewOwnedFrame &, MM::Error &);
bool MarcusApplyPropOffsets(MarcusPlayer *, const MMMovieActorPlacement *, std::size_t count, MM::Error &);
class MarcusASMRenderer
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    static bool Available(MM::Error &);
    MarcusASMRenderer(const MarcusSceneRenderSnapshot &, const std::string &resources);
    ~MarcusASMRenderer();
    bool Render(int scene, int frame, const MMPreviewView &, MMPreviewOwnedFrame &, MM::Error &,
                const MMMovieActorPlacement *, std::uint32_t count, std::shared_ptr<const MarcusSceneRenderSnapshot>,
                bool resetOrbit);
};
#endif
