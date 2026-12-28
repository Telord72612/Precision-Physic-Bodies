// HoodRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>

namespace PpbPelvis::HoodRule {
    constexpr float kInsideU = 0.5f;

    inline bool AwayPlace(const float a_hA[3], const float a_hB[3], float a_hr, const float a_bA[3], const float a_bB[3], float a_br, float o_A[3], float o_B[3], float& o_deep) {
        float hl = 0.f, bl = 0.f;
        for (int k = 0; k < 3; ++k) { hl += (a_hB[k] - a_hA[k]) * (a_hB[k] - a_hA[k]); bl += (a_bB[k] - a_bA[k]) * (a_bB[k] - a_bA[k]); }
        hl     = std::sqrt(hl);
        bl     = std::sqrt(bl);
        o_deep = a_br - a_hr;
        if (!std::isfinite(hl) || !std::isfinite(bl) || !std::isfinite(o_deep) || !(hl > 0.02f) || !(bl >= hl) || !(a_hr > 0.f) || !(o_deep >= kInsideU)) return false;
        for (int k = 0; k < 3; ++k) {
            const float c = 0.5f * (a_bA[k] + a_bB[k]), u = 0.5f * hl * (a_bB[k] - a_bA[k]) / bl;
            o_A[k]        = c - u;
            o_B[k]        = c + u;
        }
        return true;
    }
}
