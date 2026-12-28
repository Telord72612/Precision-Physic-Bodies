// CumHitRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstdint>

namespace CumHitRule {

    enum Part : int { kNone = -1, kHead = 0, kUpper = 1, kSpine1 = 2, kSpine0 = 3, kPelvis = 4, kNeck = 5, kBreastR = 6, kBreastL = 7, kArm = 8, kLeg = 9, kFoot = 10, kPartCount = 11 };
    enum Spot : int { kSpotNone = 0, kSpotEye0 = 1, kSpotEye1 = 2, kSpotMouth = 3, kSpotHand = 4, kSpotVagina = 5, kSpotAnus = 6 };
    struct Cap {
        float a[3]{}, b[3]{}, r{ 0.f };
        int   part{ kNone };
    };

    inline float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
    inline bool  Fin3(const float a[3]) { return std::isfinite(a[0]) && std::isfinite(a[1]) && std::isfinite(a[2]); }

    inline float PtSeg2(const float p[3], const float a[3], const float b[3], float q[3]) {
        const float ab[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
        const float ap[3] = { p[0] - a[0], p[1] - a[1], p[2] - a[2] };
        const float l2    = Dot(ab, ab);
        float       s     = l2 > 1e-12f ? Dot(ap, ab) / l2 : 0.f;
        s                 = s < 0.f ? 0.f : (s > 1.f ? 1.f : s);
        for (int i = 0; i < 3; ++i) q[i] = a[i] + ab[i] * s;
        const float d[3] = { p[0] - q[0], p[1] - q[1], p[2] - q[2] };
        return Dot(d, d);
    }
    inline void Lerp3(const float a[3], const float b[3], float t, float o[3]) {
        for (int i = 0; i < 3; ++i) o[i] = a[i] + (b[i] - a[i]) * t;
    }

    inline float Gap(const float p0[3], const float p1[3], const Cap& c, float dr, float t) {
        float p[3], q[3];
        Lerp3(p0, p1, t, p);
        return std::sqrt(PtSeg2(p, c.a, c.b, q)) - (c.r + dr);
    }

    inline bool Enter(const float p0[3], const float p1[3], const Cap& c, float dr, float* a_t, float a_hit[3], float a_axis[3]) {
        if (!Fin3(p0) || !Fin3(p1) || !Fin3(c.a) || !Fin3(c.b) || !std::isfinite(c.r) || !(c.r > 0.f) || !std::isfinite(dr)) return false;
        float lo = 0.f, hi = 1.f;
        for (int k = 0; k < 48; ++k) {
            const float m1 = lo + (hi - lo) / 3.f, m2 = hi - (hi - lo) / 3.f;
            if (Gap(p0, p1, c, dr, m1) <= Gap(p0, p1, c, dr, m2)) hi = m2;
            else lo = m1;
        }
        const float tm = 0.5f * (lo + hi);
        if (Gap(p0, p1, c, dr, tm) > 0.f) return false;
        float t = 0.f;
        if (Gap(p0, p1, c, dr, 0.f) > 0.f) {
            float a = 0.f, b = tm;
            for (int k = 0; k < 40; ++k) {
                const float m = 0.5f * (a + b);
                if (Gap(p0, p1, c, dr, m) > 0.f) a = m;
                else b = m;
            }
            t = b;
        }
        float p[3], q[3];
        Lerp3(p0, p1, t, p);
        PtSeg2(p, c.a, c.b, q);
        float       n[3] = { p[0] - q[0], p[1] - q[1], p[2] - q[2] };
        const float nl   = std::sqrt(Dot(n, n));
        for (int i = 0; i < 3; ++i) {
            a_hit[i]  = nl > 1e-6f ? q[i] + n[i] / nl * c.r : p[i];
            a_axis[i] = q[i];
        }
        *a_t = t;
        return true;
    }

    inline int First(const float p0[3], const float p1[3], const Cap* a_caps, int a_n, float dr, float* a_t, float a_hit[3], float a_axis[3]) {
        int   best  = -1;
        float bestT = 2.f;
        for (int i = 0; i < a_n; ++i) {
            float t, h[3], ax[3];
            if (!Enter(p0, p1, a_caps[i], dr, &t, h, ax) || !(t < bestT)) continue;
            best  = i;
            bestT = t;
            for (int k = 0; k < 3; ++k) { a_hit[k] = h[k]; a_axis[k] = ax[k]; }
        }
        if (best >= 0) *a_t = bestT;
        return best;
    }

    inline int Pass(const float p[3], const float v[3], float g, float a_lenU, float a_stepU, const Cap* a_caps, int a_n, float dr, float* a_pathU, float a_hit[3],
                    float a_axis[3], float a_q0[3]) {
        const float sp = std::sqrt(Dot(v, v));
        if (!Fin3(p) || !Fin3(v) || !std::isfinite(g) || !(sp > 1e-3f) || !(a_lenU > 0.f) || !(a_stepU > 0.f) || !std::isfinite(a_lenU)) return -1;
        const float dt     = a_stepU / sp;
        const int   guard  = static_cast<int>(a_lenU / a_stepU) * 4 + 4;
        float       s      = 0.f, t = 0.f;
        float       q0[3]  = { p[0], p[1], p[2] };
        for (int k = 0; k < guard && s < a_lenU; ++k) {
            const float t1    = t + dt;
            const float q1[3] = { p[0] + v[0] * t1, p[1] + v[1] * t1, p[2] + v[2] * t1 - 0.5f * g * t1 * t1 };
            const float d[3]  = { q1[0] - q0[0], q1[1] - q0[1], q1[2] - q0[2] };
            const float l     = std::sqrt(Dot(d, d));
            float       tt;
            const int   i = First(q0, q1, a_caps, a_n, dr, &tt, a_hit, a_axis);
            if (i >= 0) {
                *a_pathU = s + tt * l;
                for (int c = 0; c < 3; ++c) a_q0[c] = q0[c];
                return i;
            }
            s += l;
            t = t1;
            for (int c = 0; c < 3; ++c) q0[c] = q1[c];
        }
        return -1;
    }

    inline constexpr float kNearU = 8.f;
    inline int Nearest(const float p[3], const float v[3], float g, float a_lenU, float a_stepU, const Cap* a_caps, int a_n, float dr, float* a_gapU, float* a_pathU, float a_hit[3], float a_axis[3], float a_q0[3]) {
        const float sp = std::sqrt(Dot(v, v));
        if (!Fin3(p) || !Fin3(v) || !std::isfinite(g) || !(sp > 1e-3f) || !(a_lenU >= 0.f) || !(a_stepU > 0.f) || !std::isfinite(a_lenU)) return -1;
        const int   n     = static_cast<int>(a_lenU / a_stepU) + 1;
        const float dt    = a_lenU / (static_cast<float>(n) * sp);
        float       q0[3] = { p[0], p[1], p[2] }, s = 0.f;
        int         best  = -1;
        for (int k = 0; k <= n; ++k) {
            const float t     = dt * static_cast<float>(k);
            const float q1[3] = { p[0] + v[0] * t, p[1] + v[1] * t, p[2] + v[2] * t - 0.5f * g * t * t };
            const float d[3]  = { q1[0] - q0[0], q1[1] - q0[1], q1[2] - q0[2] };
            s += std::sqrt(Dot(d, d));
            for (int i = 0; i < a_n; ++i) {
                const Cap& c = a_caps[i];
                if (!Fin3(c.a) || !Fin3(c.b) || !(c.r > 0.f) || !std::isfinite(c.r)) continue;
                float       q[3];
                const float l = std::sqrt(PtSeg2(q1, c.a, c.b, q)), gap = l - (c.r + dr);
                if (!std::isfinite(gap) || (best >= 0 && !(gap < *a_gapU))) continue;
                best     = i;
                *a_gapU  = gap;
                *a_pathU = s;
                for (int j = 0; j < 3; ++j) {
                    a_axis[j] = q[j];
                    a_hit[j]  = l > 1e-6f ? q[j] + (q1[j] - q[j]) / l * c.r : q1[j];
                    a_q0[j]   = q0[j];
                }
            }
            for (int j = 0; j < 3; ++j) q0[j] = q1[j];
        }
        return best;
    }

    inline bool AtBumper(const float p[3], const float dir[3], float ax, float ay, float a_footZ, float a_topZ, float a_bumperU, float* a_d) {
        if (!Fin3(p) || !Fin3(dir) || !(a_bumperU > 0.f)) return false;
        const float dx = ax - p[0], dy = ay - p[1];
        const float d  = std::sqrt(dx * dx + dy * dy);
        *a_d           = d;
        return d <= a_bumperU && p[2] > a_footZ + 2.f && p[2] < a_topZ && (dx * dir[0] + dy * dir[1]) > 0.f;
    }

    inline bool Front(const float a_hit[3], const float a_axis[3], const float a_fwd[3]) {
        const float d[3] = { a_hit[0] - a_axis[0], a_hit[1] - a_axis[1], a_hit[2] - a_axis[2] };
        return Dot(d, a_fwd) >= 0.f;
    }

    inline bool PastAlong(const float p[3], const float from[3], const float to[3], float a_frac) {
        const float ab[3] = { to[0] - from[0], to[1] - from[1], to[2] - from[2] };
        const float ap[3] = { p[0] - from[0], p[1] - from[1], p[2] - from[2] };
        const float l2    = Dot(ab, ab);
        return l2 > 1e-6f && Dot(ap, ab) / l2 >= a_frac;
    }
    inline bool Near(const float p[3], const float q[3], float u) {
        const float d[3] = { p[0] - q[0], p[1] - q[1], p[2] - q[2] };
        return u > 0.f && Dot(d, d) <= u * u;
    }

    inline int FaceSpot(const float q0[3], const float a_hit[3], const float eye[2][3], bool eyeOk, const float mouth[3], bool mouthOk, float eyeU, float mouthU, float* a_d) {
        float q[3];
        int   spot = kSpotNone;
        float best = 1e30f;
        if (eyeOk && eyeU > 0.f)
            for (int s = 0; s < 2; ++s) {
                const float d = std::sqrt(PtSeg2(eye[s], q0, a_hit, q));
                if (d <= eyeU && d < best) { best = d; spot = s == 0 ? kSpotEye0 : kSpotEye1; }
            }
        if (spot == kSpotNone && mouthOk && mouthU > 0.f) {
            const float d = std::sqrt(PtSeg2(mouth, q0, a_hit, q));
            if (d <= mouthU) { best = d; spot = kSpotMouth; }
        }
        *a_d = spot == kSpotNone ? -1.f : best;
        return spot;
    }

    inline const char* Area(int part, bool front, int spot) {
        switch (part) {
        case kHead: return spot == kSpotMouth ? "mouth" : "face";
        case kUpper: return front ? "chest" : "";
        case kBreastR:
        case kBreastL: return "chest";
        case kSpine1: return front ? "belly" : "";
        case kSpine0: return front ? "belly" : "butt";
        case kPelvis: return front ? (spot == kSpotVagina ? "vagina" : "belly") : (spot == kSpotAnus ? "rectum" : "butt");
        case kArm: return spot == kSpotHand ? "hands" : "";
        case kLeg: return "thighs";
        case kFoot: return "feet";
        default: return "";
        }
    }

    inline const char* Name(int part, bool front, int spot) {
        switch (part) {
        case kHead: return spot == kSpotEye0 || spot == kSpotEye1 ? "eye" : spot == kSpotMouth ? "mouth" : "face";
        case kNeck: return "neck";
        case kUpper: return front ? "chest" : "upper back";
        case kBreastR:
        case kBreastL: return "breast";
        case kSpine1:
        case kSpine0: return front ? "belly" : "lower back";
        case kPelvis: return front ? (spot == kSpotVagina ? "vagina" : "belly") : (spot == kSpotAnus ? "anus" : "butt");
        case kArm: return spot == kSpotHand ? "hand" : "arm";
        case kLeg: return "leg";
        case kFoot: return "foot";
        default: return "?";
        }
    }

    inline void FaceDist(const float q0[3], const float a_hit[3], const float eye[2][3], bool eyeOk, const float mouth[3], bool mouthOk, float* a_dEye, int* a_eyeIdx,
                         float* a_dMouth) {
        float q[3];
        *a_dEye    = -1.f;
        *a_eyeIdx  = -1;
        *a_dMouth  = -1.f;
        if (eyeOk)
            for (int s = 0; s < 2; ++s) {
                const float d = std::sqrt(PtSeg2(eye[s], q0, a_hit, q));
                if (std::isfinite(d) && (*a_eyeIdx < 0 || d < *a_dEye)) { *a_dEye = d; *a_eyeIdx = s; }
            }
        if (mouthOk) {
            const float d = std::sqrt(PtSeg2(mouth, q0, a_hit, q));
            if (std::isfinite(d)) *a_dMouth = d;
        }
    }

    inline bool EyeShuts(int spot) { return spot == kSpotEye0 || spot == kSpotEye1; }
    inline bool MouthOpens(int part, bool front, int spot, bool a_faceAll) { return spot == kSpotMouth || (a_faceAll && part == kHead && front); }

    inline const char* Word(int part, bool front, int spot) { return part == kHead && !front && spot == kSpotNone ? "head" : Name(part, front, spot); }
    inline const char* Mark(int part, bool front, int spot) { return part == kHead && !front && spot == kSpotNone ? "" : Area(part, front, spot); }

    inline int SpotToTell(int spot, bool closedVaginal, bool closedAnal) { return (spot == kSpotVagina && closedVaginal) || (spot == kSpotAnus && closedAnal) ? static_cast<int>(kSpotNone) : spot; }
    inline constexpr float kFwd[5][3] = { { -0.0106033f, 0.9999434f, 0.0009515f }, { -0.0000026f, 0.9910335f, 0.1336138f }, { -0.0000013f, 0.9942499f, -0.1070841f },
                                          { -0.0000012f, 0.9990496f, 0.0435874f }, { 0.0000001f, 1.0000000f, -0.0000002f } };
}
