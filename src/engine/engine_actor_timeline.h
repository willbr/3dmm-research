/* Studio's diagnostic reporting for the C89 actor timeline. */
#pragma once
#include "mm/actor_timeline.h"
namespace EngineActorTimeline
{
inline void Diagnostic(void *, int fault)
{
    ASSERTNAME
    if (fault == MM_ACTOR_LIFETIME_INCOMPLETE)
    {
        PushErc(ercSocBadFrameSlider);
        return;
    }
#ifdef DEBUG
    if (const auto *message = mm_actor_timeline_assertion(fault))
    {
        Bug(message);
    }
#endif
}
} // namespace EngineActorTimeline
