// SolidRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace SolidRule {
    constexpr float kNearU = 0.25f;
    constexpr float kDeepU = 0.5f;
    constexpr int   kRun   = 9;

    struct Hist {
        static constexpr int kN = 81;
        std::uint32_t n[kN]{}, all{ 0 };
        void Add(float a_u) {
            if (!std::isfinite(a_u)) return;
            const float x = a_u <= 0.f ? 0.f : a_u / 0.05f;
            ++n[x >= static_cast<float>(kN - 1) ? kN - 1 : static_cast<int>(x)];
            ++all;
        }

        float Pct(float a_p) const {
            if (!all) return 0.f;
            const auto    want = static_cast<std::uint32_t>(std::ceil(a_p * static_cast<float>(all)));
            std::uint32_t s = 0;
            for (int i = 0; i < kN; ++i) { s += n[i]; if (s >= want && s) return 0.05f * static_cast<float>(i + 1); }
            return 0.05f * static_cast<float>(kN);
        }
    };

    enum Word : int { kNoTouch = 0, kSolid = 1, kNotClear = 2, kNotSolid = 3 };
    inline int WordOf(std::uint32_t a_frames, std::uint32_t a_deep, std::uint32_t a_thru) {
        if (a_thru > 0u) return kNotSolid;
        if (a_frames == 0u) return kNoTouch;

        if (a_deep * 20u > a_frames * 3u) return kNotSolid;
        return a_deep * 20u > a_frames ? kNotClear : kSolid;
    }
    inline const char* WordText(int a_w) { return a_w == kSolid ? "SOLID" : (a_w == kNotSolid ? "NOT SOLID" : (a_w == kNotClear ? "NOT CLEAR" : "no touch")); }
}
