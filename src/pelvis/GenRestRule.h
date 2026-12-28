// GenRestRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>

namespace PpbPelvis::GenRest {

    struct Frame {
        float R[9]{ 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f };
        float t[3]{};
        float s{ 1.f };
    };

    inline bool ScaleOk(float a_s) { return std::isfinite(a_s) && a_s > 0.01f; }

    inline bool LocalOf(const float a_file[3], const Frame& a_pel, const Frame& a_par, float o_local[3]) {
        if (!ScaleOk(a_pel.s) || !ScaleOk(a_par.s)) return false;
        float W[3], d[3], l[3];
        for (int i = 0; i < 3; ++i)
            W[i] = a_pel.t[i] + a_pel.s * (a_pel.R[3 * i] * a_file[0] + a_pel.R[3 * i + 1] * a_file[1] + a_pel.R[3 * i + 2] * a_file[2]);
        for (int i = 0; i < 3; ++i) d[i] = W[i] - a_par.t[i];
        for (int j = 0; j < 3; ++j) l[j] = (a_par.R[j] * d[0] + a_par.R[3 + j] * d[1] + a_par.R[6 + j] * d[2]) / a_par.s;
        for (const float v : l)
            if (!std::isfinite(v)) return false;
        for (int j = 0; j < 3; ++j) o_local[j] = l[j];
        return true;
    }

    inline float MovedU(const float a_was[3], const float a_now[3], const Frame& a_pel, const Frame& a_par) {
        const float d[3] = { a_now[0] - a_was[0], a_now[1] - a_was[1], a_now[2] - a_was[2] };
        const float m    = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) * a_par.s / a_pel.s;
        return std::isfinite(m) ? m : -1.f;
    }
}
