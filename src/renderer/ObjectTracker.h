#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

namespace reDS
{

struct CapturedFrame3D;

struct TrackedObject
{
    uint32_t objectId = 0;
    uint64_t materialSig = 0;
    glm::vec3 centroid{0.0f};
    glm::vec3 prevCentroid{0.0f};
    glm::vec3 velocity{0.0f};
    glm::vec3 boundsMin{0.0f};
    glm::vec3 boundsMax{0.0f};
    uint32_t polyCount = 0;
    bool matchedPrev = false;
    bool exactPolyCountMatch = false;
    std::vector<uint32_t> polyIndices;
};

class ObjectTracker
{
public:
    void Reset();
    void TrackFrame(const CapturedFrame3D& curFrame, float focusZ);

    // Returns object-level prev->cur translation delta for the polygon at polyIdx (if tracked & matched).
    bool GetPolyObjectDelta(size_t polyIdx, glm::vec3& outPrevToCurDelta) const;

    // Returns object index, prev->cur translation delta, and exact polyCount match flag.
    bool GetPolyObjectInfo(size_t polyIdx, int32_t& outObjIdx, glm::vec3& outPrevToCurDelta, bool& outExactPolyCount) const;

    uint32_t TrackedObjectCount() const { return static_cast<uint32_t>(curObjects_.size()); }
    uint32_t MatchedObjectCount() const { return matchedCount_; }
    const std::vector<TrackedObject>& CurrentObjects() const { return curObjects_; }

private:
    std::vector<TrackedObject> prevObjects_;
    std::vector<TrackedObject> curObjects_;
    std::vector<int32_t> polyToObject_;
    uint32_t nextObjectId_ = 1;
    uint32_t matchedCount_ = 0;
};

} // namespace reDS
