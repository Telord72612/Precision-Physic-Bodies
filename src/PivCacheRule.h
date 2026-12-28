// PivCacheRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstdint>

namespace PivCacheRule {
    struct Owner {
        std::uint32_t id{ 0 };
        const void*   skel{ nullptr };
        const void*   root{ nullptr };
        const void*   rag{ nullptr };
    };

    enum Verdict : int { kKeep = 0, kOtherActor = 1, kOtherSkeleton = 2, kOther3D = 3 };

    inline Verdict Judge(const Owner& a_card, const Owner& a_now) {
        if (a_card.id != a_now.id) return kOtherActor;
        if (a_card.skel != a_now.skel) return kOtherSkeleton;
        if (a_now.root != nullptr && a_card.root != a_now.root) return kOther3D;
        return kKeep;
    }

    inline const char* VerdictText(Verdict a_v) {
        switch (a_v) {
        case kOtherActor:    return "another actor's";
        case kOtherSkeleton: return "her FormID but another animation skeleton's";
        case kOther3D:       return "her FormID and skeleton but another 3D's";
        default:             return "hers";
        }
    }

    inline bool IsHerOldCard(const Owner& a_card, std::uint32_t a_id, const void* a_root) {
        return a_root != nullptr && a_card.id == a_id && a_card.root != a_root;
    }

    constexpr float kBandLoU = 10.f;
    constexpr float kBandHiU = 45.f;

    inline float UnscaledLen(const float a_u[3], float a_scale) {
        const float len = std::sqrt(a_u[0] * a_u[0] + a_u[1] * a_u[1] + a_u[2] * a_u[2]);
        if (!std::isfinite(len) || !std::isfinite(a_scale) || !(a_scale > 1.0e-3f)) return std::nanf("");
        return len / a_scale;
    }

    inline bool OutOfBand(const float a_u[3], float a_scale) {
        const float d = UnscaledLen(a_u, a_scale);
        return !(d >= kBandLoU && d <= kBandHiU);
    }
}
