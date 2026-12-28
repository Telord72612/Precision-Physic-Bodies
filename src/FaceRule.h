// FaceRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace FaceRule {

    enum Node : int { kHmd = 0, kUpright = 1, kUprightTie = 2, kYawFlat = 3, kYawNone = 4, kNodeCount = 5 };
    inline constexpr const char* kNodeName[kNodeCount] = {
        "hmd", "upright (no sane +0x570)", "upright (the two headset nodes disagreed >= 45 deg)", "yaw (head straight up / down)", "yaw (no headset node)" };
    inline constexpr const char* kNodeShort[kNodeCount] = { "hmd", "upright", "upright", "yaw", "yaw" };

    inline bool NodeSane(float nx, float ny, float nz, float px, float py, float pz)
    {
        if (!std::isfinite(nx) || !std::isfinite(ny) || !std::isfinite(nz)) return false;
        const float dx = nx - px, dy = ny - py, dz = nz - pz;
        return std::sqrt(dx * dx + dy * dy) < 300.f && dz > -50.f && dz < 250.f;
    }

    inline bool NodesDisagree(float hx, float hy, float ux, float uy)
    {
        const float hl = std::sqrt(hx * hx + hy * hy), ul = std::sqrt(ux * ux + uy * uy);
        if (!(hl > 0.31f && ul > 0.31f)) return false;
        return (hx * ux + hy * uy) / (hl * ul) <= 0.7071f;   // cos 45
    }

    inline bool FlatForward(float colX, float colY, float& fx, float& fy)
    {
        const float l = std::sqrt(colX * colX + colY * colY);
        if (!(l > 0.25f)) return false;
        fx = colX / l; fy = colY / l;
        return true;
    }

    inline void YawForward(float yaw, float& fx, float& fy) { fx = std::sin(yaw); fy = std::cos(yaw); }

    inline float ViewAngleDeg(float ox, float oy, float fx, float fy, float frontU, float px, float py, float* distU = nullptr)
    {
        const float cx = ox + fx * frontU, cy = oy + fy * frontU;
        const float dx = px - cx, dy = py - cy;
        const float l = std::sqrt(dx * dx + dy * dy);
        if (distU) *distU = l;
        if (!(l >= 1e-3f)) return 180.f;
        const float c = std::clamp((dx * fx + dy * fy) / l, -1.f, 1.f);
        return std::acos(c) * 57.29578f;
    }
    inline bool InCone(float angleDeg, float coneDeg) { return angleDeg <= coneDeg; }

    struct Look {
        double firstS   = -1.0;
        double lastS    = -1.0;
        float  angleDeg = 0.f;
        float  distU    = 0.f;
        float  headU    = 0.f;
        int    node     = kHmd;
        bool   inView   = true;
        bool   held     = false;
        bool   saidKept = false;
        std::uint8_t saidRefused = 0;
    };
    enum Event : int { kRefresh = 0, kNewIn = 1, kNewOut = 2, kNewHeld = 3, kHeldNow = 4, kKeptIn = 5 };

    inline Event Step(Look& r, double nowS, double holdS, float angleDeg, float distU, float headU, int node, float coneDeg, bool heldNow, bool heldIn, bool* resetLift)
    {
        if (resetLift) *resetLift = false;
        const bool fresh = r.lastS < 0.0 || (nowS - r.lastS) > holdS;
        if (fresh) {
            const bool wasOut = r.lastS >= 0.0 && !r.inView;
            r = Look{};
            r.firstS = nowS; r.lastS = nowS;
            r.angleDeg = angleDeg; r.distU = distU; r.headU = headU; r.node = node;
            r.held   = heldIn && heldNow;
            r.inView = r.held || InCone(angleDeg, coneDeg);
            if (resetLift) *resetLift = r.inView && wasOut;
            return r.held ? kNewHeld : r.inView ? kNewIn : kNewOut;
        }
        r.lastS = nowS;
        if (!r.inView && heldIn && heldNow) {
            r.inView = true; r.held = true;
            if (resetLift) *resetLift = true;
            return kHeldNow;
        }
        if (r.inView && !r.held && !r.saidKept && !InCone(angleDeg, coneDeg)) {
            r.saidKept = true;
            return kKeptIn;
        }
        return kRefresh;
    }

    inline bool Refuses(const Look* r, bool guardOn) { return guardOn && r && !r->inView; }
}
