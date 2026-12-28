// HipRideRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstdint>

namespace HipRideRule {

    constexpr float kFallTop[2] = { 0.16f, 0.30f };
    constexpr float kFallLow[2] = { 0.88f, 0.99f };
    constexpr float kFallFor(bool a_top, int a_rank) { return a_rank == 1 ? (a_top ? kFallTop[1] : kFallLow[1]) : (a_top ? kFallTop[0] : kFallLow[0]); }

    enum Src : int { kSrcFallback = 0, kSrcMeasured = 1, kSrcDial = 2 };
    constexpr const char* kSrcName[3] = { "HP1 fallback", "her skin", "his dial" };

    constexpr bool DialIsOwn(float a_v) { return !(a_v >= 0.f); }

    struct Pick {
        float top{ 1.f }, low{ 1.f };
        int   srcTop{ kSrcFallback }, srcLow{ kSrcFallback };
    };

    inline Pick PickOf(int a_rank, float a_dialTop, float a_dialLow, bool a_topMeasured, float a_mTop, bool a_lowMeasured, float a_mLow) {
        Pick p;
        if (!DialIsOwn(a_dialTop)) {
            p.top    = a_dialTop;
            p.srcTop = kSrcDial;
        } else if (a_topMeasured && std::isfinite(a_mTop)) {
            p.top    = a_mTop;
            p.srcTop = kSrcMeasured;
        } else {
            p.top    = kFallFor(true, a_rank);
            p.srcTop = kSrcFallback;
        }
        if (!DialIsOwn(a_dialLow)) {
            p.low    = a_dialLow;
            p.srcLow = kSrcDial;
        } else if (a_lowMeasured && std::isfinite(a_mLow)) {
            p.low    = a_mLow;
            p.srcLow = kSrcMeasured;
        } else {
            p.low    = kFallFor(false, a_rank);
            p.srcLow = kSrcFallback;
        }
        return p;
    }

    struct Frame {
        float R[9]{ 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f };
        float P[3]{};
    };
    inline void Mul(const float a[9], const float b[9], float o[9]) {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) o[3 * i + j] = a[3 * i] * b[j] + a[3 * i + 1] * b[3 + j] + a[3 * i + 2] * b[6 + j];
    }
    inline void MulT(const float a[9], const float b[9], float o[9]) {
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) o[3 * i + j] = a[i] * b[j] + a[3 + i] * b[3 + j] + a[6 + i] * b[6 + j];
    }
    inline void Apply(const float R[9], const float v[3], float o[3]) {
        for (int i = 0; i < 3; ++i) o[i] = R[3 * i] * v[0] + R[3 * i + 1] * v[1] + R[3 * i + 2] * v[2];
    }
    inline void ApplyT(const float R[9], const float v[3], float o[3]) {
        for (int i = 0; i < 3; ++i) o[i] = R[i] * v[0] + R[3 + i] * v[1] + R[6 + i] * v[2];
    }

    inline Frame RelOf(const float a_tT[3], const float a_RT[9], const float a_tC[3], const float a_RC[9]) {
        Frame f;
        MulT(a_RC, a_RT, f.R);
        const float d[3] = { a_tT[0] - a_tC[0], a_tT[1] - a_tC[1], a_tT[2] - a_tC[2] };
        ApplyT(a_RC, d, f.P);
        return f;
    }

    inline Frame CarryOf(const Frame& a_T, const Frame& a_C, const Frame& a_rel, float a_k) {
        Frame m;
        float cr[9];
        Mul(a_C.R, a_rel.R, cr);
        MulT(a_T.R, cr, m.R);
        const float kp[3] = { a_rel.P[0] * a_k, a_rel.P[1] * a_k, a_rel.P[2] * a_k };
        float       ck[3];
        Apply(a_C.R, kp, ck);
        const float d[3] = { ck[0] + a_C.P[0] - a_T.P[0], ck[1] + a_C.P[1] - a_T.P[1], ck[2] + a_C.P[2] - a_T.P[2] };
        ApplyT(a_T.R, d, m.P);
        return m;
    }

    inline void RideEnd(const Frame& a_M, const float a_p[3], float a_w, float a_out[3]) {
        float mp[3];
        Apply(a_M.R, a_p, mp);
        for (int c = 0; c < 3; ++c) a_out[c] = a_w * a_p[c] + (1.f - a_w) * (mp[c] + a_M.P[c]);
    }

    inline bool ATop(const float a_RT[9], const float a[3], const float b[3]) {
        return a_RT[6] * a[0] + a_RT[7] * a[1] + a_RT[8] * a[2] >= a_RT[6] * b[0] + a_RT[7] * b[1] + a_RT[8] * b[2];
    }

    inline float TurnDeg(const Frame& a_M) {
        float c = (a_M.R[0] + a_M.R[4] + a_M.R[8] - 1.f) * 0.5f;
        c       = c < -1.f ? -1.f : (c > 1.f ? 1.f : c);
        return std::acos(c) * 57.2957795f;
    }

    inline bool Finite(const Frame& a_f) {
        bool ok = true;
        for (float x : a_f.R) ok = ok && std::isfinite(x);
        for (float x : a_f.P) ok = ok && std::isfinite(x);
        return ok;
    }

    inline bool RideRow(const Frame& a_M, const float a_RT[9], const float a[3], const float b[3], float a_wTop, float a_wLow, float a_outA[3], float a_outB[3]) {
        const bool aTop = ATop(a_RT, a, b);
        RideEnd(a_M, a, aTop ? a_wTop : a_wLow, a_outA);
        RideEnd(a_M, b, aTop ? a_wLow : a_wTop, a_outB);
        bool ok = true;
        for (int c = 0; c < 3; ++c) ok = ok && std::isfinite(a_outA[c]) && std::isfinite(a_outB[c]);
        return ok;
    }
}
