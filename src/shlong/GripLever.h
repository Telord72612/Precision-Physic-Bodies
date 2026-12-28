// GripLever.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>

namespace GripLever {
    inline float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
    inline void  Cross(const float a[3], const float b[3], float o[3]) { o[0] = a[1] * b[2] - a[2] * b[1]; o[1] = a[2] * b[0] - a[0] * b[2]; o[2] = a[0] * b[1] - a[1] * b[0]; }
    inline float Len(const float a[3]) { return std::sqrt(Dot(a, a)); }
    inline bool  Unit(const float a[3], float o[3]) {
        const float l = Len(a);
        if (!(l > 1e-9f) || !std::isfinite(l)) return false;
        for (int c = 0; c < 3; ++c) o[c] = a[c] / l;
        return true;
    }
    inline bool Finite3(const float a[3]) { return std::isfinite(a[0]) && std::isfinite(a[1]) && std::isfinite(a[2]); }

    inline float Share(float a_leverM, float a_rM) {
        if (!std::isfinite(a_leverM) || !std::isfinite(a_rM) || !(a_rM > 0.f)) return 1.f;
        const float s = a_leverM / (2.f * a_rM);
        return s <= 0.f ? 0.f : (s >= 1.f ? 1.f : s);
    }

    inline bool HandFrame(const float W[3], const float M[3], const float N[3], float o_c[3][3]) {
        float x[3] = { M[0] - W[0], M[1] - W[1], M[2] - W[2] }, z[3];
        if (!Unit(x, x) || !Unit(N, z)) return false;
        const float d = Dot(z, x);
        for (int c = 0; c < 3; ++c) z[c] -= d * x[c];
        if (!Unit(z, z)) return false;
        float y[3];
        Cross(z, x, y);
        for (int c = 0; c < 3; ++c) { o_c[0][c] = x[c]; o_c[1][c] = y[c]; o_c[2][c] = z[c]; }
        return Finite3(o_c[0]) && Finite3(o_c[1]) && Finite3(o_c[2]);
    }
    inline void ToLocal(const float a_c[3][3], const float w[3], float o[3]) { for (int k = 0; k < 3; ++k) o[k] = Dot(a_c[k], w); }
    inline void ToWorld(const float a_c[3][3], const float l[3], float o[3]) { for (int c = 0; c < 3; ++c) o[c] = l[0] * a_c[0][c] + l[1] * a_c[1][c] + l[2] * a_c[2][c]; }

    inline void SwingApply(const float u[3], const float v[3], const float a[3], float o[3]) {
        float k[3];
        Cross(u, v, k);
        const float sn = Len(k), cs = Dot(u, v);
        if (!(sn > 1e-9f)) {
            for (int c = 0; c < 3; ++c) o[c] = cs >= 0.f ? a[c] : -a[c];
            return;
        }
        for (int c = 0; c < 3; ++c) k[c] /= sn;
        const float ang = std::atan2(sn, cs), ca = std::cos(ang), sa = std::sin(ang), kd = Dot(k, a);
        float kx[3];
        Cross(k, a, kx);
        for (int c = 0; c < 3; ++c) o[c] = a[c] * ca + kx[c] * sa + k[c] * kd * (1.f - ca);
    }

    inline bool Slerp(const float a[3], const float b[3], float s, float o[3]) {
        const float cs = std::fmax(-1.f, std::fmin(1.f, Dot(a, b)));
        const float th = std::acos(cs);
        if (!(th > 1e-6f)) { for (int c = 0; c < 3; ++c) o[c] = a[c]; return true; }
        if (th > 3.1415f) { const float m[3] = { a[0] * (1.f - s) + b[0] * s, a[1] * (1.f - s) + b[1] * s, a[2] * (1.f - s) + b[2] * s }; return Unit(m, o); }
        const float sn = std::sin(th), wa = std::sin((1.f - s) * th) / sn, wb = std::sin(s * th) / sn;
        const float m[3] = { a[0] * wa + b[0] * wb, a[1] * wa + b[1] * wb, a[2] * wa + b[2] * wb };
        return Unit(m, o);
    }
    struct Out {
        bool  ok{ false };
        float share{ 1.f };
        float X[3]{}, H[3]{};
        float dir[3]{};
        float lineDeg{ 0.f };
    };

    inline Out Lever(const float P0[3], const float a[3], const float X[3], const float H[3], const float lineW[3], bool a_lineOk, float rM) {
        Out o;
        float v[3], w[3];
        for (int c = 0; c < 3; ++c) { v[c] = X[c] - P0[c]; w[c] = H[c] - P0[c]; }
        const float lever = Dot(v, a), leverH = Dot(w, a);
        o.share = std::fmin(Share(lever, rM), Share(leverH, rM));
        if (o.share >= 1.f || !a_lineOk || !Finite3(lineW)) {
            for (int c = 0; c < 3; ++c) { o.X[c] = X[c]; o.H[c] = H[c]; }
            o.share = 1.f;
            o.ok = Finite3(o.X) && Finite3(o.H);
            return o;
        }
        float dSw[3];
        float uv[3], uw[3];
        if (o.share > 0.f && Unit(v, uv) && Unit(w, uw)) SwingApply(uv, uw, a, dSw);
        else for (int c = 0; c < 3; ++c) dSw[c] = lineW[c];
        if (!Slerp(lineW, dSw, o.share, o.dir)) return o;
        const float L = 2.f * rM;
        for (int c = 0; c < 3; ++c) { o.X[c] = P0[c] + a[c] * L; o.H[c] = P0[c] + o.dir[c] * L; }
        o.lineDeg = std::acos(std::fmax(-1.f, std::fmin(1.f, Dot(lineW, a)))) * 57.2957795f;
        o.ok = Finite3(o.X) && Finite3(o.H) && Finite3(o.dir);
        return o;
    }
}
