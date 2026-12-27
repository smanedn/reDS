#include "renderer/ObjectTracker.h"
#include "core/GeometryCapture.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace reDS
{

void ObjectTracker::Reset()
{
    prevObjects_.clear();
    curObjects_.clear();
    polyToObject_.clear();
    nextObjectId_ = 1;
    matchedCount_ = 0;
}

void ObjectTracker::TrackFrame(const CapturedFrame3D& curFrame, float focusZ)
{
    prevObjects_ = std::move(curObjects_);
    curObjects_.clear();
    polyToObject_.assign(curFrame.polygons.size(), -1);
    matchedCount_ = 0;

    if (curFrame.polygons.empty())
        return;

    const float clusterRadius = std::clamp(focusZ * 0.24f, 1.2f, 6.0f);
    const float maxObjDisp = std::clamp(focusZ * 0.14f, 1.2f, 4.5f);

    // Group perspective non-shadow polygons into spatial clusters per material signature (meshGroupHash)
    std::unordered_map<uint64_t, std::vector<uint32_t>> clustersBySig;
    clustersBySig.reserve(64);

    for (uint32_t pi = 0; pi < static_cast<uint32_t>(curFrame.polygons.size()); ++pi)
    {
        const auto& poly = curFrame.polygons[pi];
        if (!poly.isPerspective || poly.isShadowMask || poly.isShadow || poly.numVerts < 3)
            continue;

        glm::vec3 pMin = poly.verts[0].viewPos;
        glm::vec3 pMax = poly.verts[0].viewPos;
        glm::vec3 pCenter(0.0f);
        for (uint32_t k = 0; k < poly.numVerts; ++k)
        {
            const glm::vec3& vp = poly.verts[k].viewPos;
            if (!std::isfinite(vp.x) || !std::isfinite(vp.y) || !std::isfinite(vp.z))
                continue;
            pMin = glm::min(pMin, vp);
            pMax = glm::max(pMax, vp);
            pCenter += vp;
        }
        pCenter /= static_cast<float>(poly.numVerts);

        auto& list = clustersBySig[poly.meshGroupHash];
        int32_t bestObjIdx = -1;
        float bestDist = clusterRadius;
        for (uint32_t oi : list)
        {
            const auto& obj = curObjects_[oi];
            float d = glm::length(pCenter - obj.centroid);
            if (d < bestDist)
            {
                bestDist = d;
                bestObjIdx = static_cast<int32_t>(oi);
            }
        }

        if (bestObjIdx < 0)
        {
            TrackedObject obj{};
            obj.objectId = nextObjectId_++;
            obj.materialSig = poly.meshGroupHash;
            obj.centroid = pCenter;
            obj.prevCentroid = pCenter;
            obj.boundsMin = pMin;
            obj.boundsMax = pMax;
            obj.polyCount = 1;
            obj.polyIndices.push_back(pi);
            uint32_t newIdx = static_cast<uint32_t>(curObjects_.size());
            curObjects_.push_back(std::move(obj));
            list.push_back(newIdx);
            polyToObject_[pi] = static_cast<int32_t>(newIdx);
        }
        else
        {
            auto& obj = curObjects_[bestObjIdx];
            float n = static_cast<float>(obj.polyCount);
            obj.centroid = (obj.centroid * n + pCenter) / (n + 1.0f);
            obj.prevCentroid = obj.centroid;
            obj.boundsMin = glm::min(obj.boundsMin, pMin);
            obj.boundsMax = glm::max(obj.boundsMax, pMax);
            obj.polyCount++;
            obj.polyIndices.push_back(pi);
            polyToObject_[pi] = bestObjIdx;
        }
    }

    if (prevObjects_.empty() || curObjects_.empty())
        return;

    // Index previous frame objects by materialSig
    std::unordered_map<uint64_t, std::vector<uint32_t>> prevBySig;
    prevBySig.reserve(prevObjects_.size());
    for (uint32_t i = 0; i < static_cast<uint32_t>(prevObjects_.size()); ++i)
        prevBySig[prevObjects_[i].materialSig].push_back(i);

    std::vector<uint8_t> prevUsed(prevObjects_.size(), 0);

    // Greedy lowest-cost matching using velocity prediction
    for (auto& cur : curObjects_)
    {
        auto it = prevBySig.find(cur.materialSig);
        if (it == prevBySig.end()) continue;

        int32_t bestPrev = -1;
        float bestCost = 1e9f;
        for (uint32_t pi : it->second)
        {
            if (prevUsed[pi]) continue;
            const auto& prev = prevObjects_[pi];
            if (prev.polyCount == 0) continue;

            float ratio = static_cast<float>(cur.polyCount) / static_cast<float>(prev.polyCount);
            if (ratio < 0.55f || ratio > 1.85f) continue;

            glm::vec3 predicted = prev.centroid + prev.velocity;
            float distPred = glm::length(cur.centroid - predicted);
            float distRaw = glm::length(cur.centroid - prev.centroid);
            float dist = std::min(distPred, distRaw);
            if (dist >= maxObjDisp) continue;

            float cost = dist + std::fabs(1.0f - ratio) * 0.5f;
            if (cost < bestCost)
            {
                bestCost = cost;
                bestPrev = static_cast<int32_t>(pi);
            }
        }

        if (bestPrev >= 0)
        {
            prevUsed[bestPrev] = 1;
            const auto& prev = prevObjects_[bestPrev];
            cur.objectId = prev.objectId;
            cur.prevCentroid = prev.centroid;
            cur.velocity = cur.centroid - prev.centroid;
            cur.matchedPrev = true;
            cur.exactPolyCountMatch = (prev.polyCount == cur.polyCount);
            ++matchedCount_;
        }
    }
}

bool ObjectTracker::GetPolyObjectDelta(size_t polyIdx, glm::vec3& outPrevToCurDelta) const
{
    if (polyIdx >= polyToObject_.size())
        return false;
    int32_t oi = polyToObject_[polyIdx];
    if (oi < 0 || static_cast<size_t>(oi) >= curObjects_.size())
        return false;
    const auto& obj = curObjects_[oi];
    if (!obj.matchedPrev)
        return false;
    outPrevToCurDelta = obj.velocity;
    return true;
}

bool ObjectTracker::GetPolyObjectInfo(size_t polyIdx, int32_t& outObjIdx, glm::vec3& outPrevToCurDelta, bool& outExactPolyCount) const
{
    if (polyIdx >= polyToObject_.size())
        return false;
    int32_t oi = polyToObject_[polyIdx];
    if (oi < 0 || static_cast<size_t>(oi) >= curObjects_.size())
        return false;
    const auto& obj = curObjects_[oi];
    if (!obj.matchedPrev)
        return false;
    outObjIdx = oi;
    outPrevToCurDelta = obj.velocity;
    outExactPolyCount = obj.exactPolyCountMatch;
    return true;
}

} // namespace reDS
