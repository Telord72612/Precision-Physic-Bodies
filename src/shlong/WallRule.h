// WallRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#if defined(_MSC_VER)
#    define WALLRULE_INLINE __forceinline
#else
#    define WALLRULE_INLINE inline
#endif

namespace WallRule {

    inline bool KeyOn(float a_v) { return !std::isfinite(a_v) || a_v >= 0.5f; }

    enum Cap : int { kPerineum = 0, kPerineumR, kInner, kInnerR, kInnerL, kInnerMidR, kInnerMidL, kWall };

    WALLRULE_INLINE constexpr bool Has(std::uint64_t a_firm, std::uint32_t a_child) { return a_child < 64u && ((a_firm >> a_child) & 1ull) != 0ull; }

    constexpr float kDeepU = 0.1f;
    struct Latch {
        std::uint64_t firm{ 0 };
        void Step(std::uint64_t a_wall, std::uint64_t a_deep) { firm = (firm | (a_wall & ~a_deep)) & a_wall; }
    };

    inline float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
    inline void  Cross(const float a[3], const float b[3], float o[3]) {
        o[0] = a[1] * b[2] - a[2] * b[1];
        o[1] = a[2] * b[0] - a[0] * b[2];
        o[2] = a[0] * b[1] - a[1] * b[0];
    }

    inline float SegSeg(const float a_p1[3], const float a_q1[3], const float a_p2[3], const float a_q2[3]) {
        float d1[3], d2[3], r[3];
        for (int i = 0; i < 3; ++i) { d1[i] = a_q1[i] - a_p1[i]; d2[i] = a_q2[i] - a_p2[i]; r[i] = a_p1[i] - a_p2[i]; }
        const float a = Dot(d1, d1), e = Dot(d2, d2), f = Dot(d2, r);
        const auto  c01 = [](float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); };
        float       s = 0.f, t = 0.f;
        if (a > 1e-12f && e > 1e-12f) {
            const float c = Dot(d1, r), b = Dot(d1, d2), den = a * e - b * b;
            s = den > 1e-9f * a * e ? c01((b * f - c * e) / den) : 0.f;
            t = (b * s + f) / e;
            if (t < 0.f) { t = 0.f; s = c01(-c / a); }
            else if (t > 1.f) { t = 1.f; s = c01((b - c) / a); }
        } else if (a > 1e-12f) s = c01(-Dot(d1, r) / a);
        else if (e > 1e-12f) t = c01(f / e);
        float dd = 0.f;
        for (int i = 0; i < 3; ++i) { const float x = (a_p1[i] + d1[i] * s) - (a_p2[i] + d2[i] * t); dd += x * x; }
        return std::isfinite(dd) ? std::sqrt(dd) : 1e30f;
    }

    struct Passing {
        bool  have{ false }, on{ false };
        float c[3]{};
        float d{ 0.f };
        void  Forget() { *this = Passing{}; }

        bool Step(const float a_p[3], const float a_q[3], const float a_a[3], const float a_b[3], float o_was[3], float o_now[3]) {
            float d1[3], d2[3], w[3], n[3], x[3];
            for (int i = 0; i < 3; ++i) { d1[i] = a_q[i] - a_p[i]; d2[i] = a_b[i] - a_a[i]; w[i] = a_a[i] - a_p[i]; }
            Cross(d1, d2, n);
            const float nn = Dot(n, n);
            if (!(nn > 1e-9f * Dot(d1, d1) * Dot(d2, d2)) || !std::isfinite(nn)) { have = false; return false; }
            Cross(w, d2, x);
            const float s = Dot(x, n) / nn;
            Cross(w, d1, x);
            const float u  = Dot(x, n) / nn;
            const float ln = std::sqrt(nn);
            for (float& v : n) v /= ln;
            if (have && Dot(n, c) < 0.f)
                for (float& v : n) v = -v;
            const float dn  = Dot(w, n);
            const bool  onN = s > 0.f && s < 1.f && u > 0.f && u < 1.f;
            const bool  hit = have && on && onN && ((dn > 0.f) != (d > 0.f));
            if (hit)
                for (int i = 0; i < 3; ++i) { o_was[i] = -d * c[i]; o_now[i] = -dn * n[i]; }
            have = true;
            on   = onN;
            d    = dn;
            for (int i = 0; i < 3; ++i) c[i] = n[i];
            return hit;
        }
    };
}
