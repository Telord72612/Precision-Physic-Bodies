// AimGuide.h - rules and helpers without a Havok body of their own
#pragma once

#include <algorithm>
#include <cmath>

namespace AimGuide {
    constexpr float kPi = 3.14159265358979f;

    inline float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
    inline float Len(const float a[3]) { return std::sqrt(Dot(a, a)); }
    inline void  Cross(const float a[3], const float b[3], float o[3]) {
        o[0] = a[1] * b[2] - a[2] * b[1];
        o[1] = a[2] * b[0] - a[0] * b[2];
        o[2] = a[0] * b[1] - a[1] * b[0];
    }
    inline bool Unit(const float a[3], float o[3]) {
        const float l = Len(a);
        if (!(l > 1e-9f) || !std::isfinite(l)) return false;
        for (int k = 0; k < 3; ++k) o[k] = a[k] / l;
        return true;
    }
    inline bool Finite3(const float a[3]) { return std::isfinite(a[0]) && std::isfinite(a[1]) && std::isfinite(a[2]); }

    inline void RotAbout(const float n[3], float t, const float v[3], float o[3]) {
        const float c = std::cos(t), s = std::sin(t), d = Dot(n, v);
        float x[3];
        Cross(n, v, x);
        for (int k = 0; k < 3; ++k) o[k] = v[k] * c + x[k] * s + n[k] * d * (1.f - c);
    }

    inline void RotMat(const float n[3], float t, float R[9]) {
        const float c = std::cos(t), s = std::sin(t), C = 1.f - c;
        R[0] = c + n[0] * n[0] * C;        R[1] = n[0] * n[1] * C - n[2] * s; R[2] = n[0] * n[2] * C + n[1] * s;
        R[3] = n[1] * n[0] * C + n[2] * s; R[4] = c + n[1] * n[1] * C;        R[5] = n[1] * n[2] * C - n[0] * s;
        R[6] = n[2] * n[0] * C - n[1] * s; R[7] = n[2] * n[1] * C + n[0] * s; R[8] = c + n[2] * n[2] * C;
    }

    inline bool Arc(const float a[3], const float b[3], float o_axis[3], float& o_ang) {
        float x[3];
        Cross(a, b, x);
        const float s = Len(x), c = Dot(a, b);
        o_ang = std::atan2(s, c);
        if (!(s > 1e-7f) || !std::isfinite(o_ang)) { o_axis[0] = o_axis[1] = 0.f; o_axis[2] = 1.f; o_ang = 0.f; return false; }
        for (int k = 0; k < 3; ++k) o_axis[k] = x[k] / s;
        return true;
    }

    inline int   ModeOf(float a_v) { if (!std::isfinite(a_v)) return 1; return a_v < 0.5f ? 0 : (a_v < 1.5f ? 1 : 2); }
    inline bool  Active(int a_mode, bool a_held) { return a_mode == 1 || (a_mode == 2 && !a_held); }

    constexpr float kReachDefU = 3.6f;
    inline float ReachOf(float a_v) { return std::isfinite(a_v) ? (std::max)(0.f, a_v) : kReachDefU; }

    constexpr float kConeDefDeg = 60.f;
    inline bool  ConeSet(float a_v) { return !std::isfinite(a_v) || a_v >= 1.f; }
    inline float ConeOf(float a_v, float a_baseDeg) { return !std::isfinite(a_v) ? kConeDefDeg : (a_v >= 1.f ? (std::min)(a_v, 175.f) : a_baseDeg); }

    inline float PlaneOf(float a_v, float a_baseDeg, float a_planeRad) { return ConeSet(a_v) ? (std::max)(a_planeRad, (std::min)(ConeOf(a_v, a_baseDeg) * kPi / 180.f, 1.5f)) : a_planeRad; }

    inline float Depth01(float a_inU, float a_ringU) {
        if (!(a_inU > 0.f)) return 0.f;
        if (!(a_ringU > 1e-6f)) return 1.f;
        const float w = a_inU / a_ringU;
        return std::isfinite(w) ? std::clamp(w, 0.f, 1.f) : 1.f;
    }

    inline float Share(bool a_inside, float a_distU, float a_radialU, float a_depth01, float a_reachU) {
        if (!(a_reachU > 0.f) || !std::isfinite(a_distU) || !std::isfinite(a_radialU) || !std::isfinite(a_depth01)) return 0.f;
        if (!a_inside) return std::clamp(1.f - a_distU / a_reachU, 0.f, 1.f);
        return std::clamp(1.f - (a_radialU / a_reachU) * (1.f - std::clamp(a_depth01, 0.f, 1.f)), 0.f, 1.f);
    }

    inline void TargetPoint(const float a_mouth[3], const float a_end[3], float a_depth01, float o[3]) {
        const float w = std::isfinite(a_depth01) ? std::clamp(a_depth01, 0.f, 1.f) : 1.f;
        for (int k = 0; k < 3; ++k) o[k] = a_mouth[k] + (a_end[k] - a_mouth[k]) * w;
    }

    struct Win {
        float y[3]{ 0.f, 1.f, 0.f }, x[3]{ 1.f, 0.f, 0.f };
        float coneRad{ 0.5236f }, planeRad{ 0.2618f };
    };
    constexpr float kWinEps = 1e-4f;
    inline bool InWin(const Win& w, const float a_y[3]) {
        const float c = std::clamp(Dot(a_y, w.y), -1.f, 1.f);
        if (!(std::acos(c) <= w.coneRad + kWinEps)) return false;
        const float s = std::clamp(Dot(a_y, w.x), -1.f, 1.f);
        return std::fabs(std::asin(s)) <= w.planeRad + kWinEps;
    }

    inline bool InWinStrict(const Win& w, const float a_y[3]) {
        const float c = std::clamp(Dot(a_y, w.y), -1.f, 1.f);
        if (!(std::acos(c) <= w.coneRad)) return false;
        const float s = std::clamp(Dot(a_y, w.x), -1.f, 1.f);
        return std::fabs(std::asin(s)) <= w.planeRad;
    }

    inline int WinBreak(const Win& w, const float a_y[3]) {
        const float c = std::clamp(Dot(a_y, w.y), -1.f, 1.f);
        if (!(std::acos(c) <= w.coneRad + kWinEps)) return 1;
        const float s = std::clamp(Dot(a_y, w.x), -1.f, 1.f);
        return std::fabs(std::asin(s)) <= w.planeRad + kWinEps ? 0 : 2;
    }

    enum Limit : int { kLimNone = 0, kLimCone = 1, kLimPlanes = 2, kLimGrip = 3, kLimStartOut = 4, kLimNoTurn = 5 };
    inline const char* LimitText(int a_l) {
        switch (a_l) {
        case kLimNone:     return "all of it";
        case kLimCone:     return "stopped at your base's cone (the joint's own limit)";
        case kLimPlanes:   return "stopped at your base's side planes (the joint's own limit)";
        case kLimGrip:     return "stopped where your shaft would leave your grip (your hand wins)";
        case kLimStartOut: return "none: your shaft already stands past its base's limits (your hand / a push holds it there)";
        default:           return "none needed";
        }
    }
    struct TurnOut {
        float axis[3]{ 0.f, 0.f, 1.f };
        float wantRad{ 0.f };
        float askRad{ 0.f };
        float turnRad{ 0.f };
        int   limit{ kLimNoTurn };
        bool  ok{ false };
    };

    inline TurnOut Turn(const float a_dir[3], const float a_want[3], float a_share, const float a_y[3], const Win& a_w, const float* a_grip, float a_room) {
        TurnOut o;
        float d[3], v[3], y[3];
        if (!Unit(a_dir, d) || !Unit(a_want, v) || !Unit(a_y, y) || !std::isfinite(a_share)) return o;
        if (!Arc(d, v, o.axis, o.wantRad)) { o.limit = kLimNoTurn; return o; }
        o.askRad = o.wantRad * std::clamp(a_share, 0.f, 1.f);
        if (!(o.askRad > 1e-6f)) { o.limit = kLimNoTurn; return o; }
        if (!InWin(a_w, y)) { o.limit = kLimStartOut; return o; }

        float tGrip = o.askRad;
        bool  gripCut = false;
        if (a_grip) {
            const float gn = Dot(a_grip, o.axis);
            const float gp[3] = { a_grip[0] - gn * o.axis[0], a_grip[1] - gn * o.axis[1], a_grip[2] - gn * o.axis[2] };
            const float gl = Len(gp);
            const float room = std::isfinite(a_room) ? (std::max)(0.f, a_room) : 0.f;
            if (gl > 1e-7f && room < 2.f * gl) {
                const float tm = 2.f * std::asin(std::clamp(room / (2.f * gl), 0.f, 1.f));
                if (tm < tGrip) { tGrip = tm; gripCut = true; }
            }
        }

        auto inside = [&](float t) {
            float yt[3];
            RotAbout(o.axis, t, y, yt);
            return InWinStrict(a_w, yt);
        };
        float t = tGrip;
        int   lim = gripCut ? kLimGrip : kLimNone;
        constexpr int kSteps = 32;
        float lastOk = 0.f;
        for (int i = 1; i <= kSteps; ++i) {
            const float ti = tGrip * static_cast<float>(i) / static_cast<float>(kSteps);
            if (inside(ti)) { lastOk = ti; continue; }
            float lo = lastOk, hi = ti;
            for (int k = 0; k < 24; ++k) {
                const float mid = 0.5f * (lo + hi);
                if (inside(mid)) lo = mid; else hi = mid;
            }
            float yh[3];
            RotAbout(o.axis, hi, y, yh);
            t   = lo;
            lim = WinBreak(a_w, yh) == 2 ? kLimPlanes : kLimCone;
            break;
        }
        o.turnRad = t;
        o.limit   = lim;
        o.ok      = t > 1e-6f;
        return o;
    }

    inline void RotVec(const TurnOut& a_t, float o[3]) {
        for (int k = 0; k < 3; ++k) o[k] = a_t.ok ? a_t.axis[k] * a_t.turnRad : 0.f;
    }

    inline bool SwingErr(const float a_P0[3], const float a_X[3], const float a_H[3], const float a_e0[3], float o_e[3]) {
        float v[3], w[3];
        for (int c = 0; c < 3; ++c) { v[c] = a_X[c] - a_P0[c]; w[c] = a_H[c] - a_P0[c]; }
        const float lv = Len(v), lw = Len(w);
        if (!(lv > 1e-4f) || !(lw > 1e-4f)) return false;
        float ax[3];
        Cross(v, w, ax);
        const float sn = Len(ax), ang = std::atan2(sn, Dot(v, w));
        const float vh[3] = { v[0] / lv, v[1] / lv, v[2] / lv };
        const float tw = Dot(a_e0, vh);
        for (int c = 0; c < 3; ++c) o_e[c] = (sn > 1e-9f ? ax[c] / sn * ang : 0.f) + tw * vh[c];
        return Finite3(o_e);
    }

    constexpr float kHeldDefU = 4.f;
    inline float HeldOf(float a_v) { return std::isfinite(a_v) ? (std::max)(0.f, a_v) : kHeldDefU; }
    inline float HeldRoom(float a_held, float a_own) { return a_held > 0.f ? (std::max)(a_held, a_own) : a_own; }

    inline float WinOver(const Win& w, const float a_y[3]) {
        const float c = std::clamp(Dot(a_y, w.y), -1.f, 1.f), s = std::clamp(Dot(a_y, w.x), -1.f, 1.f);
        return (std::max)(std::acos(c) - w.coneRad, std::fabs(std::asin(s)) - w.planeRad);
    }

    inline TurnOut TurnHeld(const float a_dir[3], const float a_want[3], float a_share, const float a_y[3], const Win& a_w, const float a_grip[3], float a_room) {
        TurnOut o;
        float d[3], v[3], y[3];
        if (!Unit(a_dir, d) || !Unit(a_want, v) || !Unit(a_y, y) || !std::isfinite(a_share) || !Finite3(a_grip)) return o;
        if (!Arc(d, v, o.axis, o.wantRad)) { o.limit = kLimNoTurn; return o; }
        o.askRad = o.wantRad * std::clamp(a_share, 0.f, 1.f);
        if (!(o.askRad > 1e-6f)) { o.limit = kLimNoTurn; return o; }
        const float over0 = (std::max)(0.f, WinOver(a_w, y));
        if (!std::isfinite(over0)) return o;
        float tGrip = o.askRad;
        bool  gripCut = false;
        const float gn = Dot(a_grip, o.axis);
        const float gp[3] = { a_grip[0] - gn * o.axis[0], a_grip[1] - gn * o.axis[1], a_grip[2] - gn * o.axis[2] };
        const float gl = Len(gp);
        const float room = std::isfinite(a_room) ? (std::max)(0.f, a_room) : 0.f;
        if (gl > 1e-7f && room < 2.f * gl) {
            const float tm = 2.f * std::asin(std::clamp(room / (2.f * gl), 0.f, 1.f));
            if (tm < tGrip) { tGrip = tm; gripCut = true; }
        }
        auto inside = [&](float t) {
            float yt[3];
            RotAbout(o.axis, t, y, yt);
            return WinOver(a_w, yt) <= over0;
        };
        float t = tGrip;
        int   lim = gripCut ? kLimGrip : kLimNone;
        constexpr int kSteps = 32;
        float lastOk = 0.f;
        for (int i = 1; i <= kSteps; ++i) {
            const float ti = tGrip * static_cast<float>(i) / static_cast<float>(kSteps);
            if (inside(ti)) { lastOk = ti; continue; }
            float lo = lastOk, hi = ti;
            for (int k = 0; k < 24; ++k) {
                const float mid = 0.5f * (lo + hi);
                if (inside(mid)) lo = mid; else hi = mid;
            }
            float yh[3];
            RotAbout(o.axis, hi, y, yh);
            t   = lo;
            lim = (over0 > 0.f && !(lo > 1e-6f)) ? kLimStartOut : (WinBreak(a_w, yh) == 2 ? kLimPlanes : kLimCone);
            break;
        }
        o.turnRad = t;
        o.limit   = lim;
        o.ok      = t > 1e-6f;
        return o;
    }

    inline float Chord(const TurnOut& a_t, const float a_grip[3]) {
        if (!a_t.ok) return 0.f;
        float g[3];
        RotAbout(a_t.axis, a_t.turnRad, a_grip, g);
        const float e[3] = { g[0] - a_grip[0], g[1] - a_grip[1], g[2] - a_grip[2] };
        return Len(e);
    }

    inline bool AxisAt(const float a_P0[3], const float (*a_A)[3], const float (*a_B)[3], int a_n, float a_dist, float o[3]) {
        if (a_n <= 0 || !std::isfinite(a_dist)) return false;
        const auto dist = [&](const float p[3]) { const float e[3] = { p[0] - a_P0[0], p[1] - a_P0[1], p[2] - a_P0[2] }; return Len(e); };
        for (int k = 0; k < a_n; ++k) {
            const float d0 = dist(a_B[k]), d1 = dist(a_A[k]);
            if (k == 0 && a_dist <= d0) { for (int c = 0; c < 3; ++c) o[c] = a_B[0][c]; return Finite3(o); }
            if (!(d1 >= a_dist)) continue;
            float lo = 0.f, hi = 1.f;
            for (int i = 0; i < 20; ++i) {
                const float m = 0.5f * (lo + hi);
                const float p[3] = { a_B[k][0] + (a_A[k][0] - a_B[k][0]) * m, a_B[k][1] + (a_A[k][1] - a_B[k][1]) * m, a_B[k][2] + (a_A[k][2] - a_B[k][2]) * m };
                if (dist(p) < a_dist) lo = m; else hi = m;
            }
            for (int c = 0; c < 3; ++c) o[c] = a_B[k][c] + (a_A[k][c] - a_B[k][c]) * hi;
            return Finite3(o);
        }
        for (int c = 0; c < 3; ++c) o[c] = a_A[a_n - 1][c];
        return Finite3(o);
    }

    inline float HandPart(const float a_h[3], const float a_s[3], const float a_axis[3], float a_max) {
        float h[3], s[3], n[3], ang = 0.f;
        if (!(a_max > 0.f) || !std::isfinite(a_max) || !Unit(a_h, h) || !Unit(a_s, s) || !Finite3(a_axis) || !Arc(h, s, n, ang)) return 0.f;
        const float p = ang * Dot(n, a_axis);
        return std::isfinite(p) ? std::clamp(p, 0.f, a_max) : 0.f;
    }

    inline void TurnPts(const float a_P0[3], const float a_axis[3], float a_ang, float (*io)[3], int a_n) {
        for (int k = 0; k < a_n; ++k) {
            const float v[3] = { io[k][0] - a_P0[0], io[k][1] - a_P0[1], io[k][2] - a_P0[2] };
            float       w[3];
            RotAbout(a_axis, a_ang, v, w);
            for (int c = 0; c < 3; ++c) io[k][c] = a_P0[c] + w[c];
        }
    }

    inline bool KeyOn(float a_v) { return std::isfinite(a_v) ? a_v >= 0.5f : true; }

    inline bool InHole(float a_inU, float a_ringU, float a_radial, float a_open, float a_tipR) {
        if (!std::isfinite(a_inU) || !std::isfinite(a_radial) || !std::isfinite(a_open) || !std::isfinite(a_tipR)) return false;
        if (std::isfinite(a_ringU) && a_inU > a_ringU) return true;
        return a_radial <= (std::max)(0.f, a_open) + (std::max)(0.f, a_tipR);
    }

    inline float LineDepth(const float a_mouth[3], const float a_end[3], const float a_P0[3], float a_len) {
        const float d[3] = { a_end[0] - a_mouth[0], a_end[1] - a_mouth[1], a_end[2] - a_mouth[2] };
        float       u[3];
        if (!Unit(d, u) || !std::isfinite(a_len) || !Finite3(a_mouth) || !Finite3(a_P0)) return 0.f;
        const float w[3] = { a_mouth[0] - a_P0[0], a_mouth[1] - a_P0[1], a_mouth[2] - a_P0[2] };
        const float b = Dot(u, w), c = Dot(w, w) - a_len * a_len, disc = b * b - c;
        const float s = disc >= 0.f ? -b + std::sqrt(disc) : -b;
        const float ln = Len(d);
        return std::isfinite(s) ? (std::min)(s, ln) : 0.f;
    }

    inline void LeadPoint(const float a_mouth[3], const float a_end[3], float a_s, float o[3]) {
        const float d[3] = { a_end[0] - a_mouth[0], a_end[1] - a_mouth[1], a_end[2] - a_mouth[2] };
        float       u[3];
        const bool  ok = Unit(d, u) && std::isfinite(a_s);
        for (int k = 0; k < 3; ++k) o[k] = a_mouth[k] + (ok ? u[k] * a_s : 0.f);
    }
}
