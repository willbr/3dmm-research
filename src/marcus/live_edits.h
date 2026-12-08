#ifndef MARCUS_LIVE_EDITS_H
#define MARCUS_LIVE_EDITS_H
#include "journal_ref.h"
#include "live_document.h"
#include "mm/movie_scene_journal.h"
#include "storyboard.h"
#include "timing_request.h"
#include <map>
#include <memory>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>
struct MarcusEditFile
{
    using Payload = std::shared_ptr<MarcusMovieFile>;
    using Lease = std::unique_ptr<MarcusFileLease, decltype(&marcus_file_lease_release)>;

    static const MMMovieEditFileServices *Services()
    {
        return marcus_file_lease_services();
    }
    template <class T> static Lease Hold(const std::shared_ptr<T> &file)
    {
        if (!file)
            return {nullptr, marcus_file_lease_release};
        using Reference = std::shared_ptr<T>;
        auto *lease = marcus_file_lease_create(new Reference(file),
            [](void *p) noexcept { delete static_cast<Reference *>(p); });
        if (!lease)
            throw std::bad_alloc();
        return {lease, marcus_file_lease_release};
    }
    static const Payload &File(const void *p)
    {
        static const Payload empty;
        const auto *payload = static_cast<const Payload *>(marcus_file_lease_payload(p));
        return payload ? *payload : empty;
    }
    static Lease Retain(const MarcusFileLease *lease)
    {
        return {static_cast<MarcusFileLease *>(marcus_file_lease_pin(lease)), marcus_file_lease_release};
    }
};
#endif
