// ShaftSegs.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>

namespace ShaftSegs {
    constexpr int kCaps = 6;
    struct Caps {
        int   n{ 0 };
        bool  hard{ false };
        float a[kCaps][3]{}, b[kCaps][3]{};
        float r[kCaps]{};
    };
    inline bool Good(const Caps& c) {
        if (c.n != kCaps) return false;
        for (int k = 0; k < kCaps; ++k) {
            if (!(c.r[k] > 0.f) || !std::isfinite(c.r[k])) return false;
            for (int j = 0; j < 3; ++j)
                if (!std::isfinite(c.a[k][j]) || !std::isfinite(c.b[k][j])) return false;
        }
        return true;
    }

    inline int Fold(const Caps& c, float o_a[2][3], float o_b[2][3], float& o_r) {
        if (!Good(c)) return 0;
        float r = c.r[0];
        for (int k = 1; k < kCaps - 1; ++k) r = c.r[k] < r ? c.r[k] : r;
        constexpr int L = kCaps - 1;
        const float d[3] = { c.a[L][0] - c.b[L][0], c.a[L][1] - c.b[L][1], c.a[L][2] - c.b[L][2] };
        const float dl   = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        const float k    = dl > 1e-4f ? (c.r[L] - r) / dl : 0.f;
        for (int j = 0; j < 3; ++j) {
            const float mid = 0.5f * (c.a[1][j] + c.b[2][j]);
            o_a[0][j] = c.b[0][j];
            o_b[0][j] = mid;
            o_a[1][j] = mid;
            o_b[1][j] = c.a[L][j] + d[j] * k;
        }
        o_r = r;
        return 2;
    }
}
