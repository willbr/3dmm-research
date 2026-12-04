#ifndef MM_PREVIEW_ADMISSION_HOST_H
#define MM_PREVIEW_ADMISSION_HOST_H
// Translate C admission diagnostics into the public Preview error.
struct Preview::Impl::AdmissionHost
{
    Impl *impl;
    Error *error;
    std::string actorError;
    bool missingBackground = false;
    MMPreviewAdmission State(Id asset) const
    {
        MMPreviewAdmission p = {};
        p.live = &impl->live;
        p.type = asset.type;
        p.number = asset.number;
        p.cache = impl->session.cache != nullptr;
        return p;
    }
    void ReadAssetDiagnostics(int result)
    {
        missingBackground = impl->session.has_missing_resource != 0;
        if (result == MM_PREVIEW_ADMIT_ACTOR_LOAD)
            actorError = impl->MissingResource("Cannot load the actor route, events or template.");
    }
    bool Result(const MMPreviewAdmission &p, int r)
    {
        if (r == MM_PREVIEW_ADMIT_MEMORY)
            return Fail(*error, ErrorCode::out_of_memory, "Insufficient memory to load preview asset.");
        if (p.mark_chunk)
        {
            error->hasChunk = true;
            error->chunk = {p.type, p.number};
        }
        if (p.seek_status != MM_PREVIEW_LIVE_OK)
            return LiveHost{nullptr, impl, error}.FrameResult(p.seek_status);
        switch (r)
        {
        case MM_PREVIEW_ADMIT_OK:
            return true;
        case MM_PREVIEW_ADMIT_CACHE:
            return Fail(*error, ErrorCode::invalid_argument, "Open preview resources first.");
        case MM_PREVIEW_ADMIT_VIRTUAL_BACKGROUND:
            return Fail(*error, ErrorCode::decode_failed, "Cannot load the new scene background.");
        case MM_PREVIEW_ADMIT_SCENE_HEADER:
            return Fail(*error, ErrorCode::decode_failed, "Cannot read the scene header.");
        case MM_PREVIEW_ADMIT_START_MISSING:
            return Fail(*error, ErrorCode::decode_failed, "Scene start events are missing.");
        case MM_PREVIEW_ADMIT_START_READ:
            return Fail(*error, ErrorCode::decode_failed, "Cannot read scene start events.");
        case MM_PREVIEW_ADMIT_ACTOR_CHILD:
            return Fail(*error, ErrorCode::decode_failed,
                        ("Scene references missing actor child " + std::to_string(p.detail) + ".").c_str());
        case MM_PREVIEW_ADMIT_BACKGROUND:
            return Fail(*error, ErrorCode::decode_failed,
                        missingBackground ? impl->MissingResource().c_str() : "Cannot load scene background.");
        case MM_PREVIEW_ADMIT_FRAME_MISSING:
            return Fail(*error, ErrorCode::decode_failed, "Scene frame events are missing.");
        case MM_PREVIEW_ADMIT_FRAME_READ:
            return Fail(*error, ErrorCode::decode_failed, "Cannot read scene frame events.");
        case MM_PREVIEW_ADMIT_CAPTION:
            return Fail(*error, ErrorCode::decode_failed, "Cannot read a scene caption.");
        case MM_PREVIEW_ADMIT_ACTOR_HEADER:
            return Fail(*error, ErrorCode::decode_failed, "Cannot read the actor header.");
        case MM_PREVIEW_ADMIT_OFFSTAGE:
            return Fail(*error, ErrorCode::unsupported_format,
                        "This actor has no on-stage frames. Select its template to inspect its geometry.");
        case MM_PREVIEW_ADMIT_ACTOR_LOAD:
            return Fail(*error, ErrorCode::decode_failed, actorError.c_str());
        case MM_PREVIEW_ADMIT_EXTERNAL:
            return false;
        case MM_PREVIEW_ADMIT_UNSUPPORTED:
            return Fail(*error, ErrorCode::unsupported_format, "This chunk does not yet have a 3D preview.");
        case MM_PREVIEW_ADMIT_POSE_RANGE:
            return Fail(*error, ErrorCode::invalid_argument, "Action or cel is out of range.");
        case MM_PREVIEW_ADMIT_POSE:
            return Fail(*error, ErrorCode::decode_failed, "Cannot apply this action pose.");
        default:
            return bool(*error) ? false
                                : Fail(*error, ErrorCode::decode_failed,
                                       "The engine could not load this asset and its pose dependencies.");
        }
    }
};
#endif
