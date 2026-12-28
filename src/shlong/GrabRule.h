// GrabRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstdint>

namespace GrabRule {
    enum End : int { kEndNone = 0, kEndOpened = 1, kEndSlid = 2, kEndHiggs = 3, kEndMenu = 4, kEndScene = 5, kEndSoft = 6, kEndRigDown = 7, kEndOff = 8,
                     kEndTip = 9,
                     kEndWeapon = 10 };
    inline const char* EndName(int e)
    {
        switch (e) {
        case kEndOpened:  return "opened";
        case kEndSlid:    return "slid off";
        case kEndHiggs:   return "higgs";
        case kEndMenu:    return "menu";
        case kEndScene:   return "scene";
        case kEndSoft:    return "soft";
        case kEndRigDown: return "rig down";
        case kEndOff:     return "off";
        case kEndTip:     return "slid off the tip";
        case kEndWeapon:  return "a weapon in that hand";
        }
        return "";
    }
    constexpr int kMissEnd = 2;

    enum Verdict : int { kFar = 0, kFingersOnly = 1, kThumbOnly = 2, kSameSide = 3, kNotCurled = 4, kAround = 5,

                         kSelected = 6, kClosed = 7, kPastTip = 8 };
    inline const char* VerdictName(int v)
    {
        switch (v) {
        case kFingersOnly: return "fingers on it, thumb not";
        case kThumbOnly:   return "thumb on it, fingers not";
        case kSameSide:    return "fingers and thumb on the same side";
        case kNotCurled:   return "fingers not curled";
        case kAround:      return "AROUND it";
        case kSelected:    return "palm on it, hand open";
        case kClosed:      return "palm on it, hand closed";
        case kPastTip:     return "palm past its tip";
        }
        return "far";
    }
    struct State {
        bool          cand   = false;
        bool          on     = false;
        int           miss   = 0;
        int           lastFail = kEndNone;
        std::uint64_t candMs = 0, onMs = 0;

        bool          armed  = false;
    };
    struct In {
        bool          enabled  = false;
        int           gate     = kEndNone;
        float         dF = 1e9f, dT = 1e9f;
        bool          opposite = false;
        float         curlDeg  = 0.f, curlMin = 35.f;
        float         touchU   = 1.f, exitU = 1.75f;
        std::uint32_t dwellMs  = 250;
        std::uint64_t nowMs    = 0;
    };
    struct Out {
        int   edge  = 0;
        int   why   = kEndNone;
        float heldS = 0.f;
        int   verdict = kFar;
        bool  candStart = false, candDrop = false;
    };
    inline int VerdictOf(const In& in, float lim)
    {
        const bool f = in.dF <= lim, t = in.dT <= lim;
        if (!f && !t) return kFar;
        if (f && !t) return kFingersOnly;
        if (!f && t) return kThumbOnly;
        if (!in.opposite) return kSameSide;
        if (!(in.curlDeg >= in.curlMin)) return kNotCurled;
        return kAround;
    }
    inline Out Step(State& s, const In& in)
    {
        Out o;
        const auto stop = [&](int why) {
            if (s.on) {
                o.edge  = -1;
                o.why   = why;
                o.heldS = static_cast<float>(in.nowMs - s.onMs) / 1000.f;
            } else if (s.cand)
                o.candDrop = true;
            s = State{};
        };
        if (!in.enabled) { o.verdict = VerdictOf(in, in.touchU); stop(kEndOff); return o; }
        const float lim = (s.cand || s.on) ? in.exitU : in.touchU;
        o.verdict = VerdictOf(in, lim);
        if (in.gate != kEndNone) { stop(in.gate); return o; }
        if (o.verdict == kAround) {
            s.miss = 0;
            if (!s.cand && !s.on) { s.cand = true; s.candMs = in.nowMs; o.candStart = true; }
            if (!s.on && in.nowMs - s.candMs >= in.dwellMs) {
                s.on   = true;
                s.onMs = in.nowMs;
                o.edge = +1;
            }
            return o;
        }
        if (s.cand || s.on) {
            s.lastFail = (o.verdict == kFar || o.verdict == kFingersOnly || o.verdict == kThumbOnly) ? kEndSlid : kEndOpened;
            if (++s.miss >= kMissEnd) stop(s.lastFail);
        }
        return o;
    }

    constexpr float kPalmBlend = 0.45f;

    inline bool PalmFrame(const float w[3], const float i[3], const float m[3], bool a_left, float oP[3], float oN[3])
    {
        const float a[3] = { i[0] - w[0], i[1] - w[1], i[2] - w[2] }, b[3] = { m[0] - w[0], m[1] - w[1], m[2] - w[2] };
        float n[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
        if (a_left) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
        const float la = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]), lb = std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
        const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (!(la > 0.f) || !(lb > 0.f) || !(nl > 1e-4f * la * lb) || !std::isfinite(nl)) return false;
        for (int c = 0; c < 3; ++c) {
            oP[c] = w[c] + b[c] * kPalmBlend;
            oN[c] = n[c] / nl;
        }
        return std::isfinite(oP[0]) && std::isfinite(oP[1]) && std::isfinite(oP[2]) && std::isfinite(oN[0]) && std::isfinite(oN[1]) && std::isfinite(oN[2]);
    }

    inline void SegNearest(const float a[3], const float b[3], const float p[3], float& o_t, float& o_tRaw, float o_c[3])
    {
        const float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
        const float dd = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        o_tRaw = dd > 1e-20f ? ((p[0] - a[0]) * d[0] + (p[1] - a[1]) * d[1] + (p[2] - a[2]) * d[2]) / dd : 0.f;
        o_t = o_tRaw < 0.f ? 0.f : (o_tRaw > 1.f ? 1.f : o_tRaw);
        for (int c = 0; c < 3; ++c) o_c[c] = a[c] + d[c] * o_t;
    }
    struct PalmGeo {
        float dP = 1e9f;
        int   cap = -1;
        bool  pastTip = false;
        float side = 0.f;
        float palmToAxis = 0.f;
        float T[3]{};

        float X[3]{};
        int   capX = -1;
        float axisToT = 0.f;
        bool  ok = false;
    };

    inline PalmGeo PalmShaft(const float P[3], const float n[3], const float (*a_A)[3], const float (*a_B)[3], const float* a_R, int a_n, float a_seat)
    {
        PalmGeo g;
        if (a_n <= 0) return g;
        float best = 1e30f, cBest[3]{}, tRawBest = 0.f;
        for (int k = 0; k < a_n; ++k) {
            float t, tr, c[3];
            SegNearest(a_B[k], a_A[k], P, t, tr, c);
            const float dx = P[0] - c[0], dy = P[1] - c[1], dz = P[2] - c[2];
            const float d = std::sqrt(dx * dx + dy * dy + dz * dz) - a_R[k];
            if (!(d < best)) continue;
            best = d;
            g.cap = k;
            tRawBest = tr;
            for (int c2 = 0; c2 < 3; ++c2) cBest[c2] = c[c2];
        }
        if (g.cap < 0) return g;
        g.dP = best;
        g.pastTip = g.cap == a_n - 1 && tRawBest > 1.f;
        g.palmToAxis = best + a_R[g.cap];
        const float v[3] = { cBest[0] - P[0], cBest[1] - P[1], cBest[2] - P[2] };
        g.side = g.palmToAxis > 1e-12f ? (n[0] * v[0] + n[1] * v[1] + n[2] * v[2]) / g.palmToAxis : 0.f;
        const float lift = a_R[g.cap] + a_seat;
        for (int c = 0; c < 3; ++c) g.T[c] = P[c] + n[c] * lift;
        float bestX = 1e30f;
        for (int k = 0; k < a_n; ++k) {
            float t, tr, c[3];
            SegNearest(a_B[k], a_A[k], g.T, t, tr, c);
            const float dx = g.T[0] - c[0], dy = g.T[1] - c[1], dz = g.T[2] - c[2];
            const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (!(d < bestX)) continue;
            bestX = d;
            g.capX = k;
            for (int c2 = 0; c2 < 3; ++c2) g.X[c2] = c[c2];
        }
        g.axisToT = bestX;
        bool fin = g.capX >= 0 && std::isfinite(g.dP) && std::isfinite(g.palmToAxis) && std::isfinite(g.side) && std::isfinite(g.axisToT);
        for (int c = 0; c < 3; ++c) fin = fin && std::isfinite(g.T[c]) && std::isfinite(g.X[c]);
        g.ok = fin;
        return g;
    }
    struct PalmIn {
        bool          enabled  = false;
        int           gate     = kEndNone;
        float         dP       = 1e9f;
        bool          pastTip  = false;
        bool          needCurl = true;
        float         curlDeg  = 0.f, curlMin = 60.f;
        float         reachU   = 5.6f;
        std::uint64_t nowMs    = 0;

        bool          wrapOn   = false;
        float         wrapMean = 0.f;
        float         vrikMean = 1.f;

        bool          behind   = false;

        bool          gated    = false;

        bool          needOpen = false;
    };
    inline int PalmVerdictOf(const PalmIn& in)
    {
        if (!(in.dP <= in.reachU)) return in.pastTip ? kPastTip : kFar;
        if (in.wrapOn && in.needCurl && in.vrikMean <= in.wrapMean) return kClosed;
        if (in.needCurl && !(in.curlDeg >= in.curlMin)) return kSelected;
        return kClosed;
    }
    inline const char* PalmVerdictName(int v)
    {
        switch (v) {
        case kSelected: return "palm on it, hand open";
        case kClosed:   return "palm on it, hand closed";
        case kPastTip:  return "palm past its tip";
        }
        return "palm far";
    }

    inline Out PalmStep(State& s, const PalmIn& in)
    {
        Out o;
        const auto stop = [&](int why) {
            if (s.on) {
                o.edge  = -1;
                o.why   = why;
                o.heldS = static_cast<float>(in.nowMs - s.onMs) / 1000.f;
            } else if (s.cand)
                o.candDrop = true;
            s = State{};
        };
        o.verdict = PalmVerdictOf(in);
        if (!in.enabled) { stop(kEndOff); return o; }
        if (in.gate != kEndNone) { stop(in.gate); return o; }
        if (s.cand && !s.on) { s.cand = false; s.miss = 0; o.candDrop = true; }
        if (o.verdict == kClosed) {
            s.miss = 0;
            if (!s.on && !in.behind && !in.gated && (!in.needOpen || s.armed)) {
                s.on   = true;
                s.onMs = s.candMs = in.nowMs;
                o.edge = +1;
            }
            s.armed = false;
            return o;
        }
        if (s.on) {
            s.lastFail = o.verdict == kSelected ? kEndOpened : (o.verdict == kPastTip ? kEndTip : kEndSlid);
            if (++s.miss >= kMissEnd) stop(s.lastFail);
        }
        s.armed = in.needOpen && !s.on && o.verdict == kSelected;
        return o;
    }

    inline int PlayerHandGate(int a_menuScene, bool a_higgsHolds, bool a_weapon)
    {
        return a_menuScene != kEndNone ? a_menuScene : (a_higgsHolds ? kEndHiggs : (a_weapon ? kEndWeapon : kEndNone));
    }

    inline int NpcHandGate(int a_menuScene, bool a_weapon, bool a_higgsHoldsHim)
    {
        return a_menuScene != kEndNone ? a_menuScene : (a_weapon ? kEndWeapon : (a_higgsHoldsHim ? kEndNone : kEndHiggs));
    }

    inline bool NpcHandFree(int a_menuScene, bool a_weapon, bool a_higgsBusy) { return a_menuScene == kEndNone && !a_weapon && !a_higgsBusy; }

    inline bool PreGrabMeasure(bool a_player, bool a_keyOn, int a_gameGate, bool a_free) { return !a_player && a_keyOn && a_gameGate == kEndHiggs && a_free; }

    inline bool PalmNear(bool a_ok, float a_dU, float a_reachU, int a_gate, bool a_pre, bool a_hard)
    {
        if (!a_ok || !(a_dU <= a_reachU)) return false;
        return a_gate == kEndNone || (a_pre && a_hard);
    }

    inline bool EarlyHolds(bool a_keyOn, bool a_near0, bool a_near1) { return a_keyOn && (a_near0 || a_near1); }

    inline bool NodeWanted(bool a_keyOn, bool a_player, bool a_near, int a_gameGate) { return a_keyOn && !a_player && a_near && a_gameGate == kEndHiggs; }

    enum Fing : int { kFingNone = 0, kFingWrap = 1, kFingProbe = 2 };
    inline int FingDesired(int a_mode, bool a_wanted, bool a_handOn, bool a_palmMode)
    {
        if (a_mode == 2) return kFingProbe;
        return (a_mode == 1 && a_wanted && a_handOn && a_palmMode) ? kFingWrap : kFingNone;
    }

    inline float Mean3(float a, float b, float c) { return (a + b + c) / 3.f; }

    inline void SeatPoint(const float P[3], const float X[3], const float T[3], float o[3])
    {
        for (int c = 0; c < 3; ++c) o[c] = P[c] + (X[c] - T[c]);
    }

    inline bool ChildLocal(const float a_pR[9], const float a_pT[3], float a_pS, const float a_wR[9], const float a_wT[3], float o_R[9], float o_T[3], float& o_S)
    {
        if (!(a_pS > 1e-6f) || !std::isfinite(a_pS)) return false;
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) o_R[r * 3 + c] = a_pR[0 * 3 + r] * a_wR[0 * 3 + c] + a_pR[1 * 3 + r] * a_wR[1 * 3 + c] + a_pR[2 * 3 + r] * a_wR[2 * 3 + c];
        const float d[3] = { a_wT[0] - a_pT[0], a_wT[1] - a_pT[1], a_wT[2] - a_pT[2] };
        for (int r = 0; r < 3; ++r) o_T[r] = (a_pR[0 * 3 + r] * d[0] + a_pR[1 * 3 + r] * d[1] + a_pR[2 * 3 + r] * d[2]) / a_pS;
        o_S = 1.f / a_pS;
        bool fin = std::isfinite(o_S);
        for (int i = 0; i < 9; ++i) fin = fin && std::isfinite(o_R[i]);
        for (int i = 0; i < 3; ++i) fin = fin && std::isfinite(o_T[i]);
        return fin;
    }

    inline bool HiggsPalm(const float a_R[9], const float a_t[3], float a_s, const float a_pos[3], const float a_vec[3], bool a_left, float oP[3], float oN[3])
    {
        const float p[3] = { a_left ? -a_pos[0] : a_pos[0], a_pos[1], a_pos[2] };
        const float v[3] = { a_left ? -a_vec[0] : a_vec[0], a_vec[1], a_vec[2] };
        float n[3];
        for (int r = 0; r < 3; ++r) {
            oP[r] = (a_R[r * 3 + 0] * p[0] + a_R[r * 3 + 1] * p[1] + a_R[r * 3 + 2] * p[2]) * a_s + a_t[r];
            n[r]  = a_R[r * 3 + 0] * v[0] + a_R[r * 3 + 1] * v[1] + a_R[r * 3 + 2] * v[2];
        }
        const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (!(l > 1e-6f) || !std::isfinite(l)) return false;
        for (int c = 0; c < 3; ++c) oN[c] = n[c] / l;
        return std::isfinite(oP[0]) && std::isfinite(oP[1]) && std::isfinite(oP[2]) && std::isfinite(oN[0]) && std::isfinite(oN[1]) && std::isfinite(oN[2]);
    }

    inline bool GripAxisLocal(const float a_R[9], const float w[3], const float i[3], const float m[3], const float k[3], float o[3])
    {
        const float fw[3] = { m[0] - w[0], m[1] - w[1], m[2] - w[2] }, xw[3] = { i[0] - k[0], i[1] - k[1], i[2] - k[2] };
        float f[3], x[3];
        for (int c = 0; c < 3; ++c) {
            f[c] = a_R[0 * 3 + c] * fw[0] + a_R[1 * 3 + c] * fw[1] + a_R[2 * 3 + c] * fw[2];
            x[c] = a_R[0 * 3 + c] * xw[0] + a_R[1 * 3 + c] * xw[1] + a_R[2 * 3 + c] * xw[2];
        }
        const float ff = f[0] * f[0] + f[1] * f[1] + f[2] * f[2];
        if (!(ff > 1e-12f) || !std::isfinite(ff)) return false;
        const float d = (x[0] * f[0] + x[1] * f[1] + x[2] * f[2]) / ff;
        for (int c = 0; c < 3; ++c) x[c] -= d * f[c];
        const float lx = std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
        if (!(lx > 1e-6f) || !std::isfinite(lx)) return false;
        for (int c = 0; c < 3; ++c) o[c] = x[c] / lx;
        return true;
    }

    inline float WristSign(const float g[3], const float a[3]) { return (g[0] * a[0] + g[1] * a[1] + g[2] * a[2]) >= 0.f ? 1.f : -1.f; }

    inline void AxisAngleRot(const float k[3], float a_rad, float o[9])
    {
        const float c = std::cos(a_rad), s = std::sin(a_rad), u = 1.f - c;
        o[0] = c + u * k[0] * k[0];        o[1] = u * k[0] * k[1] - s * k[2]; o[2] = u * k[0] * k[2] + s * k[1];
        o[3] = u * k[1] * k[0] + s * k[2]; o[4] = c + u * k[1] * k[1];        o[5] = u * k[1] * k[2] - s * k[0];
        o[6] = u * k[2] * k[0] - s * k[1]; o[7] = u * k[2] * k[1] + s * k[0]; o[8] = c + u * k[2] * k[2];
    }

    inline bool WristTurn(const float g[3], const float a[3], float a_sign, float a_t, float o[9], float& o_deg)
    {
        const float lg = std::sqrt(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]), la = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
        if (!(lg > 1e-6f) || !(la > 1e-6f) || !std::isfinite(lg) || !std::isfinite(la)) return false;
        const float sg = a_sign < 0.f ? -1.f : 1.f;
        const float u[3] = { g[0] / lg, g[1] / lg, g[2] / lg }, w[3] = { a[0] * sg / la, a[1] * sg / la, a[2] * sg / la };
        float k[3] = { u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0] };
        const float s = std::sqrt(k[0] * k[0] + k[1] * k[1] + k[2] * k[2]), c = u[0] * w[0] + u[1] * w[1] + u[2] * w[2];
        float ang = std::atan2(s, c);
        if (s > 1e-7f) {
            for (float& e : k) e /= s;
        } else if (c > 0.f) {
            ang = 0.f;
            k[0] = 1.f; k[1] = k[2] = 0.f;
        } else {
            const float e[3] = { std::fabs(u[0]) < 0.9f ? 1.f : 0.f, std::fabs(u[0]) < 0.9f ? 0.f : 1.f, 0.f };
            k[0] = u[1] * e[2] - u[2] * e[1]; k[1] = u[2] * e[0] - u[0] * e[2]; k[2] = u[0] * e[1] - u[1] * e[0];
            const float lk = std::sqrt(k[0] * k[0] + k[1] * k[1] + k[2] * k[2]);
            for (float& q : k) q /= lk;
            ang = 3.14159265f;
        }
        const float t = std::isfinite(a_t) ? (a_t < 0.f ? 0.f : (a_t > 1.f ? 1.f : a_t)) : 1.f;
        AxisAngleRot(k, ang * t, o);
        o_deg = ang * 57.2957795f;
        bool fin = std::isfinite(o_deg);
        for (int i = 0; i < 9; ++i) fin = fin && std::isfinite(o[i]);
        return fin;
    }

    inline void TurnLocal(const float a_P[9], const float a_Rd[9], const float a_L[9], float o[9])
    {
        float m1[9], m2[9];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) m1[r * 3 + c] = a_Rd[r * 3 + 0] * a_P[0 * 3 + c] + a_Rd[r * 3 + 1] * a_P[1 * 3 + c] + a_Rd[r * 3 + 2] * a_P[2 * 3 + c];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) m2[r * 3 + c] = m1[r * 3 + 0] * a_L[0 * 3 + c] + m1[r * 3 + 1] * a_L[1 * 3 + c] + m1[r * 3 + 2] * a_L[2 * 3 + c];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) o[r * 3 + c] = a_P[0 * 3 + r] * m2[0 * 3 + c] + a_P[1 * 3 + r] * m2[1 * 3 + c] + a_P[2 * 3 + r] * m2[2 * 3 + c];
    }

    inline float WristLerp(std::uint64_t a_now, std::uint64_t a_start, float a_lerpS)
    {
        if (!(a_lerpS > 0.f) || !std::isfinite(a_lerpS)) return 1.f;
        if (a_now <= a_start) return 0.f;
        const double t = static_cast<double>(a_now - a_start) / (static_cast<double>(a_lerpS) * 1000.0);
        return t >= 1.0 ? 1.f : static_cast<float>(t);
    }

    inline bool FingRefitDue(std::uint64_t a_now, std::uint64_t a_last, float a_hz)
    {
        if (!(a_hz > 0.f) || !std::isfinite(a_hz) || a_now < a_last) return false;
        return static_cast<double>(a_now - a_last) * static_cast<double>(a_hz) >= 1000.0;
    }

    inline void FingBlend(const float a_from[5], const float a_fit[5], std::uint64_t a_now, std::uint64_t a_fitMs, float a_hz, bool a_snap, float o[5])
    {
        double t = 1.0;
        if (!a_snap && a_hz > 0.f && std::isfinite(a_hz)) t = a_now <= a_fitMs ? 0.0 : static_cast<double>(a_now - a_fitMs) * static_cast<double>(a_hz) / 1000.0;
        for (int i = 0; i < 5; ++i) o[i] = t >= 1.0 ? a_fit[i] : (t <= 0.0 ? a_from[i] : a_from[i] + (a_fit[i] - a_from[i]) * static_cast<float>(t));
    }

    inline bool GripAxisTilt(const float a_R[9], const float w[3], const float i[3], const float m[3], bool a_left, const float a_g[3], float a_deg, float o[3], float& o_boneDeg)
    {
        float P[3], nw[3], n[3];
        if (!std::isfinite(a_deg) || !PalmFrame(w, i, m, a_left, P, nw)) return false;
        for (int r = 0; r < 3; ++r) n[r] = a_R[0 * 3 + r] * nw[0] + a_R[1 * 3 + r] * nw[1] + a_R[2 * 3 + r] * nw[2];
        const float g[3]  = { a_g[0], a_g[1], a_g[2] };
        const float gn    = g[0] * n[0] + g[1] * n[1] + g[2] * n[2];
        const float g0[3] = { g[0] - gn * n[0], g[1] - gn * n[1], g[2] - gn * n[2] };
        const float l0    = std::sqrt(g0[0] * g0[0] + g0[1] * g0[1] + g0[2] * g0[2]);
        if (!(l0 > 1e-6f) || !std::isfinite(l0)) return false;
        const float th = a_deg * 0.017453292f, cs = std::cos(th), sn = std::sin(th);
        for (int k = 0; k < 3; ++k) o[k] = cs * g0[k] / l0 - sn * n[k];
        const float q = -gn < -1.f ? -1.f : (-gn > 1.f ? 1.f : -gn);
        o_boneDeg = std::asin(q) * 57.2957795f;
        return std::isfinite(o[0]) && std::isfinite(o[1]) && std::isfinite(o[2]) && std::isfinite(o_boneDeg);
    }

    inline float ThumbOwnValue(float a_raw0)
    {
        if (!std::isfinite(a_raw0)) return a_raw0;
        const float v = a_raw0 < 0.f ? 1.f : a_raw0;
        return v < 0.2f ? 0.2f : v;
    }

    inline float ThumbRangeMax(float a_v, bool a_posed) { return a_posed ? a_v : 1.f; }

    inline bool FingSetSaid(bool a_wasWrap, bool a_wasPosed, bool a_posed) { return !a_wasWrap || a_wasPosed != a_posed; }

    inline bool OwnLineLocal(const float a_R[9], const float a[3], float a_sign, float o[3])
    {
        float l[3];
        for (int c = 0; c < 3; ++c) l[c] = a_R[0 * 3 + c] * a[0] + a_R[1 * 3 + c] * a[1] + a_R[2 * 3 + c] * a[2];
        const float n = std::sqrt(l[0] * l[0] + l[1] * l[1] + l[2] * l[2]);
        if (!(n > 1e-6f) || !std::isfinite(n)) return false;
        const float s = a_sign < 0.f ? -1.f : 1.f;
        for (int c = 0; c < 3; ++c) o[c] = s * l[c] / n;
        return std::isfinite(o[0]) && std::isfinite(o[1]) && std::isfinite(o[2]);
    }

    inline bool PassEarlyKey(bool a_player, bool a_ownOn, bool a_menOn) { return a_player ? a_ownOn : a_menOn; }

    inline float PullRampT(bool a_on, std::uint64_t a_now, std::uint64_t a_start, float a_lerpS) { return a_on ? WristLerp(a_now, a_start, a_lerpS) : 1.f; }

    inline void PullRampTarget(const float X[3], const float T[3], float a_t, float o[3])
    {
        const float t = std::isfinite(a_t) ? (a_t < 0.f ? 0.f : (a_t > 1.f ? 1.f : a_t)) : 1.f;
        for (int c = 0; c < 3; ++c) o[c] = X[c] + (T[c] - X[c]) * t;
    }

    struct Pose {
        bool  ok = false, rollOk = false;
        int   cap = -1, tipSide = 0;
        float slant = 0.f, tilt = 0.f, roll = 0.f;
        float crossT = 0.f, crossF = 0.f, crossN = 0.f;
        float dWeb = 0.f, dIdx = 0.f, dPinky = 0.f, dHeel = 0.f, dPalm = 0.f;
    };
    inline float SurfDist(const float q[3], const float (*a_A)[3], const float (*a_B)[3], const float* a_R, int a_n)
    {
        float best = 3.0e38f;
        for (int k = 0; k < a_n; ++k) {
            float t, tr, c[3];
            SegNearest(a_B[k], a_A[k], q, t, tr, c);
            const float d = std::sqrt((q[0] - c[0]) * (q[0] - c[0]) + (q[1] - c[1]) * (q[1] - c[1]) + (q[2] - c[2]) * (q[2] - c[2])) - a_R[k];
            if (d < best) best = d;
        }
        return best;
    }
    inline Pose PoseOf(const float w[3], const float t0[3], const float i[3], const float m[3], const float k[3], bool a_left, const float (*a_A)[3], const float (*a_B)[3],
                       const float* a_R, int a_n)
    {
        Pose o;
        float P[3], N[3];
        if (a_n <= 0 || !PalmFrame(w, i, m, a_left, P, N)) return o;
        const float fw[3] = { m[0] - w[0], m[1] - w[1], m[2] - w[2] };
        const float fn = fw[0] * N[0] + fw[1] * N[1] + fw[2] * N[2];
        float F[3] = { fw[0] - fn * N[0], fw[1] - fn * N[1], fw[2] - fn * N[2] };
        const float lf = std::sqrt(F[0] * F[0] + F[1] * F[1] + F[2] * F[2]);
        if (!(lf > 1e-6f) || !std::isfinite(lf)) return o;
        for (float& c : F) c /= lf;
        float T[3] = { N[1] * F[2] - N[2] * F[1], N[2] * F[0] - N[0] * F[2], N[0] * F[1] - N[1] * F[0] };
        const float ik[3] = { i[0] - k[0], i[1] - k[1], i[2] - k[2] };
        if (T[0] * ik[0] + T[1] * ik[1] + T[2] * ik[2] < 0.f) for (float& c : T) c = -c;
        float best = 3.0e38f;
        for (int c = 0; c < a_n; ++c) {
            float t, tr, q[3];
            SegNearest(a_B[c], a_A[c], P, t, tr, q);
            const float d = std::sqrt((P[0] - q[0]) * (P[0] - q[0]) + (P[1] - q[1]) * (P[1] - q[1]) + (P[2] - q[2]) * (P[2] - q[2])) - a_R[c];
            if (d < best) { best = d; o.cap = c; }
        }
        if (o.cap < 0) return o;
        o.dPalm = best;
        float a[3] = { a_A[o.cap][0] - a_B[o.cap][0], a_A[o.cap][1] - a_B[o.cap][1], a_A[o.cap][2] - a_B[o.cap][2] };
        const float la = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
        if (!(la > 1e-6f) || !std::isfinite(la)) return o;
        for (float& c : a) c /= la;
        const float pb[3] = { P[0] - a_B[o.cap][0], P[1] - a_B[o.cap][1], P[2] - a_B[o.cap][2] };
        const float s = pb[0] * a[0] + pb[1] * a[1] + pb[2] * a[2];
        const float X[3] = { a_B[o.cap][0] + a[0] * s, a_B[o.cap][1] + a[1] * s, a_B[o.cap][2] + a[2] * s };
        const float aT = a[0] * T[0] + a[1] * T[1] + a[2] * T[2], aF = a[0] * F[0] + a[1] * F[1] + a[2] * F[2];
        o.slant   = std::atan2(aF, std::fabs(aT)) * 57.2957795f;
        o.tipSide = aT > 1e-6f ? 1 : (aT < -1e-6f ? -1 : 0);
        const float sg = o.tipSide < 0 ? -1.f : 1.f;
        const float dn = -(a[0] * N[0] + a[1] * N[1] + a[2] * N[2]) * sg;
        o.tilt = std::asin(dn < -1.f ? -1.f : (dn > 1.f ? 1.f : dn)) * 57.2957795f;
        const float v[3] = { P[0] - X[0], P[1] - X[1], P[2] - X[2] };
        const float lv = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        const float na = N[0] * a[0] + N[1] * a[1] + N[2] * a[2];
        float np[3] = { N[0] - na * a[0], N[1] - na * a[1], N[2] - na * a[2] };
        const float lnp = std::sqrt(np[0] * np[0] + np[1] * np[1] + np[2] * np[2]);
        if (lv > 1e-6f && lnp > 1e-6f && std::isfinite(lv) && std::isfinite(lnp)) {
            const float u[3] = { -v[0] / lv, -v[1] / lv, -v[2] / lv };
            for (float& c : np) c /= lnp;
            const float cx[3] = { u[1] * np[2] - u[2] * np[1], u[2] * np[0] - u[0] * np[2], u[0] * np[1] - u[1] * np[0] };
            o.roll   = std::atan2(cx[0] * a[0] + cx[1] * a[1] + cx[2] * a[2], u[0] * np[0] + u[1] * np[1] + u[2] * np[2]) * 57.2957795f;
            o.rollOk = std::isfinite(o.roll);
        }
        const float c[3] = { X[0] - P[0], X[1] - P[1], X[2] - P[2] };
        o.crossT = c[0] * T[0] + c[1] * T[1] + c[2] * T[2];
        o.crossF = c[0] * F[0] + c[1] * F[1] + c[2] * F[2];
        o.crossN = c[0] * N[0] + c[1] * N[1] + c[2] * N[2];
        const float web[3] = { (t0[0] + i[0]) * 0.5f, (t0[1] + i[1]) * 0.5f, (t0[2] + i[2]) * 0.5f };
        o.dWeb   = SurfDist(web, a_A, a_B, a_R, a_n);
        o.dIdx   = SurfDist(i, a_A, a_B, a_R, a_n);
        o.dPinky = SurfDist(k, a_A, a_B, a_R, a_n);
        o.dHeel  = SurfDist(w, a_A, a_B, a_R, a_n);
        o.ok = std::isfinite(o.slant) && std::isfinite(o.tilt) && std::isfinite(o.crossT) && std::isfinite(o.crossF) && std::isfinite(o.crossN) && o.dWeb < 1.0e38f &&
               o.dIdx < 1.0e38f && o.dPinky < 1.0e38f && o.dHeel < 1.0e38f;
        return o;
    }

    enum GateWhy : int { kGateNone = 0, kGateSlant = 1, kGateTilt = 2, kGateFar = 3 };

    inline int GateOf(const Pose& p, float a_deg, float a_reachU, float a_toU, float a_midSlant = 0.f, float a_midTilt = 0.f)
    {
        if (!p.ok) return kGateNone;
        if (std::isfinite(a_deg) && a_deg > 0.f) {
            if (std::fabs(p.slant - (std::isfinite(a_midSlant) ? a_midSlant : 0.f)) > a_deg) return kGateSlant;
            if (std::fabs(p.tilt - (std::isfinite(a_midTilt) ? a_midTilt : 0.f)) > a_deg) return kGateTilt;
        }
        if (std::isfinite(a_reachU) && a_reachU > 0.f && std::isfinite(p.dPalm) && std::isfinite(a_toU) && p.dPalm * a_toU > a_reachU) return kGateFar;
        return kGateNone;
    }
    inline const char* GateWhyName(int a_why)
    {
        switch (a_why) {
        case kGateSlant: return "your shaft lies too far off your hand's line along your fingers (slant)";
        case kGateTilt:  return "your shaft lies too far off your hand's line out of your palm (tilt)";
        case kGateFar:   return "your palm stands beyond HIGGS's reach of its surface";
        }
        return "passed";
    }

    inline bool TurnSplit(const float a_Rd[9], const float a[3], const float N[3], float& o_roll, float& o_yaw, float& o_pitch)
    {
        const float la = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
        if (!(la > 1e-6f) || !std::isfinite(la)) return false;
        const float e1[3] = { a[0] / la, a[1] / la, a[2] / la };
        const float ne = N[0] * e1[0] + N[1] * e1[1] + N[2] * e1[2];
        float e2[3] = { N[0] - ne * e1[0], N[1] - ne * e1[1], N[2] - ne * e1[2] };
        const float l2 = std::sqrt(e2[0] * e2[0] + e2[1] * e2[1] + e2[2] * e2[2]);
        if (!(l2 > 1e-6f) || !std::isfinite(l2)) return false;
        for (float& c : e2) c /= l2;
        const float e3[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
        const float tr = a_Rd[0] + a_Rd[4] + a_Rd[8];
        const float cs = (tr - 1.f) * 0.5f;
        const float th = std::acos(cs < -1.f ? -1.f : (cs > 1.f ? 1.f : cs));
        float k[3] = { a_Rd[7] - a_Rd[5], a_Rd[2] - a_Rd[6], a_Rd[3] - a_Rd[1] };
        const float lk = std::sqrt(k[0] * k[0] + k[1] * k[1] + k[2] * k[2]);
        float w[3] = { 0.f, 0.f, 0.f };
        if (lk > 1e-6f) {
            for (int c = 0; c < 3; ++c) w[c] = k[c] / lk * th;
        } else if (th > 1.5707963f) {
            const float d[3] = { (a_Rd[0] + 1.f) * 0.5f, (a_Rd[4] + 1.f) * 0.5f, (a_Rd[8] + 1.f) * 0.5f };
            int m = 0;
            if (d[1] > d[m]) m = 1;
            if (d[2] > d[m]) m = 2;
            const float km = std::sqrt(d[m] > 0.f ? d[m] : 0.f);
            if (km > 1e-6f) {
                float ax[3];
                ax[m] = km;
                for (int c = 0; c < 3; ++c)
                    if (c != m) ax[c] = (a_Rd[m * 3 + c] + a_Rd[c * 3 + m]) * 0.25f / km;
                for (int c = 0; c < 3; ++c) w[c] = ax[c] * th;
            }
        }
        o_roll  = (w[0] * e1[0] + w[1] * e1[1] + w[2] * e1[2]) * 57.2957795f;
        o_yaw   = (w[0] * e2[0] + w[1] * e2[1] + w[2] * e2[2]) * 57.2957795f;
        o_pitch = (w[0] * e3[0] + w[1] * e3[1] + w[2] * e3[2]) * 57.2957795f;
        return std::isfinite(o_roll) && std::isfinite(o_yaw) && std::isfinite(o_pitch);
    }

    inline bool SwingInBody(const float a_aim[3], const float a_now[3], const float a_body[9], float& o_right, float& o_up)
    {
        float b0[3], b1[3];
        for (int c = 0; c < 3; ++c) {
            b0[c] = a_body[0 * 3 + c] * a_aim[0] + a_body[1 * 3 + c] * a_aim[1] + a_body[2 * 3 + c] * a_aim[2];
            b1[c] = a_body[0 * 3 + c] * a_now[0] + a_body[1 * 3 + c] * a_now[1] + a_body[2 * 3 + c] * a_now[2];
        }
        const float l0 = std::sqrt(b0[0] * b0[0] + b0[1] * b0[1] + b0[2] * b0[2]), l1 = std::sqrt(b1[0] * b1[0] + b1[1] * b1[1] + b1[2] * b1[2]);
        if (!(l0 > 1e-6f) || !(l1 > 1e-6f) || !std::isfinite(l0) || !std::isfinite(l1)) return false;
        float yaw = (std::atan2(b1[0], b1[1]) - std::atan2(b0[0], b0[1])) * 57.2957795f;
        if (yaw > 180.f) yaw -= 360.f;
        if (yaw <= -180.f) yaw += 360.f;
        const float z0 = b0[2] / l0, z1 = b1[2] / l1;
        o_right = yaw;
        o_up    = (std::asin(z1 < -1.f ? -1.f : (z1 > 1.f ? 1.f : z1)) - std::asin(z0 < -1.f ? -1.f : (z0 > 1.f ? 1.f : z0))) * 57.2957795f;
        return std::isfinite(o_right) && std::isfinite(o_up);
    }

    struct ThumbTally {
        int   fits = 0, open = 0, closed = 0, cross = 0, jumps = 0;
        float last = 0.f;
        bool  has  = false;
    };
    inline void ThumbCount(ThumbTally& t, float a_raw0, float a_value)
    {
        ++t.fits;
        if (a_raw0 < 0.f) ++t.open;
        else if (a_raw0 == 0.f) ++t.closed;
        else if (a_raw0 > 0.f) ++t.cross;
        if (std::isfinite(a_value)) {
            if (t.has && std::fabs(a_value - t.last) >= 0.6f) ++t.jumps;
            t.last = a_value;
            t.has  = true;
        }
    }

    struct LagRun {
        float holdMax = 0.f, pendMax = 0.f;
        int   pendN = 0;
    };
    inline void LagStep(LagRun& L, float a_lag, bool a_closed)
    {
        if (!std::isfinite(a_lag)) return;
        if (a_closed) {
            if (L.pendN > 0 && L.pendMax > L.holdMax) L.holdMax = L.pendMax;
            L.pendMax = 0.f;
            L.pendN   = 0;
            if (a_lag > L.holdMax) L.holdMax = a_lag;
        } else {
            if (a_lag > L.pendMax) L.pendMax = a_lag;
            ++L.pendN;
        }
    }

    struct Stroke {
        bool          live    = false;
        int           dir     = 0;
        double        start   = 0.0;
        double        ext     = 0.0;
        double        extQ    = 0.0;
        std::uint64_t t0      = 0;
        std::uint64_t tExt    = 0;
        std::uint64_t tNear   = 0;
        int           strokes = 0;
        double        creditMs = 0.0;
    };
    inline void StrokeBegin(Stroke& k, double g, std::uint64_t now)
    {
        k = Stroke{};
        k.live  = true;
        k.start = k.ext = k.extQ = g;
        k.t0 = k.tExt = k.tNear = now;
    }

    inline double StrokeStep(Stroke& k, double g, double strokeU, std::uint64_t now)
    {
        if (!k.live || !std::isfinite(g) || !(strokeU > 0.0)) return 0.0;
        const double q = 0.25 * strokeU;
        if (k.dir == 0) {
            if (std::fabs(g - k.start) < q) k.t0 = now;
            if (std::fabs(g - k.start) >= strokeU) {
                k.dir = g > k.start ? 1 : -1;
                k.ext = k.extQ = g;
                k.tExt = k.tNear = now;
            }
            return 0.0;
        }
        double credit = 0.0;
        if ((g - k.ext) * k.dir > 0.0) {
            k.ext = g;
            if ((g - k.extQ) * k.dir >= q) { k.extQ = g; k.tExt = now; }
        }
        if (std::fabs(g - k.ext) < q) k.tNear = now;
        if ((k.ext - g) * k.dir >= strokeU) {
            if (std::fabs(k.ext - k.start) >= strokeU && k.tExt > k.t0) credit = static_cast<double>(k.tExt - k.t0);
            ++k.strokes;
            k.creditMs += credit;
            k.start = k.ext;
            k.t0    = k.tNear;
            k.dir   = -k.dir;
            k.ext = k.extQ = g;
            k.tExt  = now;
            k.tNear = now;
        }
        return credit;
    }

    inline double StrokeEnd(Stroke& k, double strokeU)
    {
        double credit = 0.0;
        if (k.live && k.dir != 0 && std::fabs(k.ext - k.start) >= strokeU && k.tExt > k.t0) {
            credit = static_cast<double>(k.tExt - k.t0);
            ++k.strokes;
            k.creditMs += credit;
        }
        k.live = false;
        return credit;
    }

    enum HoldWhy : int { kHoldNone = 0, kHoldButtonUp = 1, kHoldGrabEnded = 2, kHoldPastRange = 3, kHoldOff = 4, kHoldNotRead = 5,
                         kHoldPastTravel = 6, kHoldLegsCannot = 7,
                         kHoldTooFar = 8,
                         kHoldSeated = 9 };
    inline const char* HoldWhyName(int a_why)
    {
        switch (a_why) {
        case kHoldButtonUp:  return "the button up";
        case kHoldGrabEnded: return "the grab ended";
        case kHoldPastRange: return "past the bend's range - the hold let go (pull again to lock)";
        case kHoldOff:       return "hsHold 0 / the guards could not be set";
        case kHoldNotRead:   return "your pelvis / thighs / the shaft's base not read";
        case kHoldPastTravel: return "past the travel limit - your hips reached hsHoldTravelU, the hold let go (pull again to lock)";
        case kHoldLegsCannot: return "your legs cannot carry your hips there (feet planted, no leg straighter than VRIK's) - the hold let go (pull again to lock)";
        case kHoldTooFar:     return "your controller left your hand behind (farther than hsHoldStickU from the stuck hand, HIGGS's own rule) - the hold let go (pull again to lock)";
        case kHoldSeated:     return "you sit / ride - no shaft hold while seated, your pelvis stays in the seat (the grab goes on; stand and pull again to lock)";
        }
        return "";
    }
    struct HoldState {
        bool          on       = false;
        bool          grabWas  = false;
        std::uint32_t pullUsed = 0;
    };
    struct HoldIn {
        bool          enabled = false;
        bool          grabOn  = false;
        bool          down    = false;
        std::uint32_t pulls   = 0;
        bool          pastRange = false;
        bool          notRead   = false;
        int           travelWhy = 0;
    };
    struct HoldOut { int edge = 0; int why = kHoldNone; };
    inline HoldOut HoldStep(HoldState& s, const HoldIn& in)
    {
        HoldOut o;
        const auto off = [&](int why) {
            if (s.on) { o.edge = -1; o.why = why; }
            s.on = false;
        };
        if (!in.enabled || !in.grabOn) {
            off(!in.grabOn ? kHoldGrabEnded : kHoldOff);
            s.grabWas  = in.grabOn;
            s.pullUsed = in.pulls;
            return o;
        }
        if (!s.grabWas) { s.grabWas = true; s.pullUsed = in.pulls; }
        if (s.on) {
            if (!in.down) off(kHoldButtonUp);
            else if (in.notRead) { off(kHoldNotRead); s.pullUsed = in.pulls; }
            else if (in.pastRange) { off(kHoldPastRange); s.pullUsed = in.pulls; }
            else if (in.travelWhy != 0) { off(in.travelWhy); s.pullUsed = in.pulls; }
            return o;
        }
        if (in.down && in.pulls != s.pullUsed) {
            s.on       = true;
            s.pullUsed = in.pulls;
            o.edge     = +1;
        }
        return o;
    }

    inline void RotAxis(const float k[3], float a_th, float R[9])
    {
        const float c = std::cos(a_th), s = std::sin(a_th), t = 1.f - c;
        R[0] = t * k[0] * k[0] + c;        R[1] = t * k[0] * k[1] - s * k[2]; R[2] = t * k[0] * k[2] + s * k[1];
        R[3] = t * k[0] * k[1] + s * k[2]; R[4] = t * k[1] * k[1] + c;        R[5] = t * k[1] * k[2] - s * k[0];
        R[6] = t * k[0] * k[2] - s * k[1]; R[7] = t * k[1] * k[2] + s * k[0]; R[8] = t * k[2] * k[2] + c;
    }

    inline int HoldBendSolve(const float O[3], const float k[3], const float P0[3], const float T[3], float a_s0, float a_prev, float a_max, float& o_th)
    {
        o_th = 0.f;
        const double d[3] = { P0[0] - O[0], P0[1] - O[1], P0[2] - O[2] }, q[3] = { T[0] - O[0], T[1] - O[1], T[2] - O[2] };
        const double kn = std::sqrt(static_cast<double>(k[0]) * k[0] + static_cast<double>(k[1]) * k[1] + static_cast<double>(k[2]) * k[2]);
        if (!(kn > 1e-6) || !std::isfinite(kn) || !std::isfinite(a_s0) || !(a_s0 > 0.f) || !std::isfinite(a_prev) || !std::isfinite(a_max)) return -1;
        const double K[3] = { k[0] / kn, k[1] / kn, k[2] / kn };
        const double qk = q[0] * K[0] + q[1] * K[1] + q[2] * K[2], kd = K[0] * d[0] + K[1] * d[1] + K[2] * d[2];
        const double qd = q[0] * d[0] + q[1] * d[1] + q[2] * d[2];
        const double kxd[3] = { K[1] * d[2] - K[2] * d[1], K[2] * d[0] - K[0] * d[2], K[0] * d[1] - K[1] * d[0] };
        const double A = qd - qk * kd, B = q[0] * kxd[0] + q[1] * kxd[1] + q[2] * kxd[2], C = qk * kd;
        const double D = 0.5 * ((q[0] * q[0] + q[1] * q[1] + q[2] * q[2]) + (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) - static_cast<double>(a_s0) * a_s0) - C;
        const double M = std::sqrt(A * A + B * B);
        if (!std::isfinite(M) || !std::isfinite(D)) return -1;
        const double phi = std::atan2(B, A);
        const auto wrap = [](double x) { while (x > 3.14159265358979) x -= 6.28318530717959; while (x <= -3.14159265358979) x += 6.28318530717959; return x; };
        if (!(M > 1e-9) || std::fabs(D) > M) {
            const double th = wrap(M > 1e-9 ? (D > M ? phi : phi + 3.14159265358979) : static_cast<double>(a_prev));
            o_th = static_cast<float>(th < -a_max ? -a_max : (th > a_max ? a_max : th));
            return 1;
        }
        const double ac = std::acos(D / M);
        const double r1 = wrap(phi + ac), r2 = wrap(phi - ac);
        const double th = std::fabs(wrap(r1 - a_prev)) <= std::fabs(wrap(r2 - a_prev)) ? r1 : r2;
        if (std::fabs(th) > static_cast<double>(a_max)) {
            o_th = static_cast<float>(th < 0.0 ? -a_max : a_max);
            return 1;
        }
        o_th = static_cast<float>(th);
        return 0;
    }

    constexpr int kTravelLegs = 2;
    struct TravelOut {
        float v[3]{};
        float len   = 0.f;
        int   tight = 0;
        int   cand  = 0;
    };
    inline int TravelSolve(const float a_pb[3], float a_s0, const float a_hf[kTravelLegs][3], TravelOut& o)
    {
        o = TravelOut{};
        const auto dot = [](const double a[3], const double b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
        const auto fin = [](const double a[3]) { return std::isfinite(a[0]) && std::isfinite(a[1]) && std::isfinite(a[2]); };
        const auto cross = [](const double a[3], const double b[3], double r[3]) {
            r[0] = a[1] * b[2] - a[2] * b[1]; r[1] = a[2] * b[0] - a[0] * b[2]; r[2] = a[0] * b[1] - a[1] * b[0];
        };
        double c1[3], hf[kTravelLegs][3], r2[kTravelLegs];
        for (int i = 0; i < 3; ++i) {
            c1[i] = a_pb[i];
            for (int j = 0; j < kTravelLegs; ++j) hf[j][i] = a_hf[j][i];
        }
        if (!fin(c1) || !std::isfinite(a_s0) || !(a_s0 > 0.f)) return -1;
        for (int j = 0; j < kTravelLegs; ++j) {
            if (!fin(hf[j])) return -1;
            r2[j] = std::sqrt(dot(hf[j], hf[j]));
            if (!(r2[j] > 1e-3)) return -1;
        }
        const double r1 = a_s0, tol = 1e-3;
        double best = 0.0, bv[3] = { 0.0, 0.0, 0.0 };
        int    bc = 0;
        const auto take = [&](const double v[3], int a_c) {
            if (!fin(v)) return;
            for (int j = 0; j < kTravelLegs; ++j) {
                const double d[3] = { v[0] - hf[j][0], v[1] - hf[j][1], v[2] - hf[j][2] };
                if (!(std::sqrt(dot(d, d)) <= r2[j] + tol)) return;
            }
            const double n = std::sqrt(dot(v, v));
            if (bc == 0 || n < best) { best = n; bv[0] = v[0]; bv[1] = v[1]; bv[2] = v[2]; bc = a_c; }
        };

        const double L1 = std::sqrt(dot(c1, c1));
        if (L1 > 1e-9) {
            const double f = 1.0 - r1 / L1, v[3] = { c1[0] * f, c1[1] * f, c1[2] * f };
            take(v, 1);
        }
        if (bc == 0) {
            const double e = 0.5 * (dot(c1, c1) - r1 * r1);
            double n[kTravelLegs][3];
            for (int j = 0; j < kTravelLegs; ++j)
                for (int i = 0; i < 3; ++i) n[j][i] = c1[i] - hf[j][i];

            for (int j = 0; j < kTravelLegs; ++j) {
                const double nn = dot(n[j], n[j]);
                if (!(nn > 1e-12)) continue;
                const double s = (dot(c1, n[j]) - e) / nn;
                const double m[3] = { c1[0] - s * n[j][0], c1[1] - s * n[j][1], c1[2] - s * n[j][2] };
                const double cm[3] = { c1[0] - m[0], c1[1] - m[1], c1[2] - m[2] };
                const double rho2 = r1 * r1 - dot(cm, cm);
                if (!(rho2 >= 0.0)) continue;
                const double t = e / nn;
                double dir[3] = { t * n[j][0] - m[0], t * n[j][1] - m[1], t * n[j][2] - m[2] };
                double dl = std::sqrt(dot(dir, dir));
                if (!(dl > 1e-9)) {
                    const double ax[3] = { std::fabs(n[j][0]) <= std::fabs(n[j][1]) && std::fabs(n[j][0]) <= std::fabs(n[j][2]) ? 1.0 : 0.0,
                                           std::fabs(n[j][1]) < std::fabs(n[j][0]) && std::fabs(n[j][1]) <= std::fabs(n[j][2]) ? 1.0 : 0.0,
                                           std::fabs(n[j][2]) < std::fabs(n[j][0]) && std::fabs(n[j][2]) < std::fabs(n[j][1]) ? 1.0 : 0.0 };
                    cross(n[j], ax, dir);
                    dl = std::sqrt(dot(dir, dir));
                    if (!(dl > 1e-12)) continue;
                }
                const double rho = std::sqrt(rho2);
                const double v[3] = { m[0] + rho * dir[0] / dl, m[1] + rho * dir[1] / dl, m[2] + rho * dir[2] / dl };
                take(v, 2 + j);
            }

            double Lv[3];
            cross(n[0], n[1], Lv);
            const double LL = dot(Lv, Lv);
            if (LL > 1e-12) {
                double a1[3], a2[3];
                cross(n[1], Lv, a1);
                cross(Lv, n[0], a2);
                const double p0[3] = { e * (a1[0] + a2[0]) / LL, e * (a1[1] + a2[1]) / LL, e * (a1[2] + a2[2]) / LL };
                const double Ll = std::sqrt(LL), u[3] = { Lv[0] / Ll, Lv[1] / Ll, Lv[2] / Ll };
                const double w[3] = { p0[0] - c1[0], p0[1] - c1[1], p0[2] - c1[2] };
                const double b = dot(w, u), disc = b * b - (dot(w, w) - r1 * r1);
                if (disc >= 0.0) {
                    const double sq = std::sqrt(disc);
                    for (int sg = -1; sg <= 1; sg += 2) {
                        const double t = -b + sg * sq, v[3] = { p0[0] + t * u[0], p0[1] + t * u[1], p0[2] + t * u[2] };
                        take(v, 4);
                    }
                }
            }
        }
        if (bc == 0) return 1;
        for (int i = 0; i < 3; ++i) o.v[i] = static_cast<float>(bv[i]);
        o.len  = static_cast<float>(best);
        o.cand = bc;
        for (int j = 0; j < kTravelLegs; ++j) {
            const double d[3] = { bv[0] - hf[j][0], bv[1] - hf[j][1], bv[2] - hf[j][2] };
            if (best > tol && std::sqrt(dot(d, d)) >= r2[j] - tol) o.tight |= 1 << j;
        }
        return 0;
    }

    inline int LegSolve(const float a_h[3], const float a_k[3], const float a_f[3], const float a_hn[3], const float a_pole[3], float o_qt[9], float o_qc[9], float o_kn[3])
    {
        const auto dot = [](const double a[3], const double b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
        const auto cross = [](const double a[3], const double b[3], double r[3]) {
            r[0] = a[1] * b[2] - a[2] * b[1]; r[1] = a[2] * b[0] - a[0] * b[2]; r[2] = a[0] * b[1] - a[1] * b[0];
        };
        const auto frameMap = [&](const double x0[3], const double y0[3], const double x1[3], const double y1[3], float Q[9]) {
            double z0[3], z1[3];
            cross(x0, y0, z0);
            cross(x1, y1, z1);
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c) Q[r * 3 + c] = static_cast<float>(x1[r] * x0[c] + y1[r] * y0[c] + z1[r] * z0[c]);
        };
        const auto shortest = [&](const double u[3], const double w[3], float Q[9]) {
            double ax[3];
            cross(u, w, ax);
            const double s = std::sqrt(dot(ax, ax)), c = dot(u, w);
            if (!(s > 1e-12)) {
                for (int i = 0; i < 9; ++i) Q[i] = (i % 4 == 0) ? 1.f : 0.f;
                return c > 0.0;
            }
            const float k[3] = { static_cast<float>(ax[0] / s), static_cast<float>(ax[1] / s), static_cast<float>(ax[2] / s) };
            RotAxis(k, static_cast<float>(std::atan2(s, c)), Q);
            return true;
        };
        double H[3], K[3], F[3], Hn[3], Pl[3];
        for (int i = 0; i < 3; ++i) { H[i] = a_h[i]; K[i] = a_k[i]; F[i] = a_f[i]; Hn[i] = a_hn[i]; Pl[i] = a_pole[i]; }
        for (int i = 0; i < 3; ++i)
            if (!std::isfinite(H[i]) || !std::isfinite(K[i]) || !std::isfinite(F[i]) || !std::isfinite(Hn[i]) || !std::isfinite(Pl[i])) return -1;
        const double tk[3] = { K[0] - H[0], K[1] - H[1], K[2] - H[2] }, kf[3] = { F[0] - K[0], F[1] - K[1], F[2] - K[2] };
        const double a = std::sqrt(dot(tk, tk)), b = std::sqrt(dot(kf, kf));
        if (!(a > 1e-4) || !(b > 1e-4)) return -1;
        const double cv[3] = { F[0] - Hn[0], F[1] - Hn[1], F[2] - Hn[2] };
        const double c = std::sqrt(dot(cv, cv));
        if (!(c > 1e-6)) return -1;
        const double ch[3] = { cv[0] / c, cv[1] / c, cv[2] / c };
        int    ret = 0;
        double ce  = c;
        if (ce > a + b) { ce = a + b; ret = 1; }
        if (ce < std::fabs(a - b) + 1e-6) { ce = std::fabs(a - b) + 1e-6; ret = 1; }
        double p[3], tc = dot(tk, ch);
        for (int i = 0; i < 3; ++i) p[i] = tk[i] - tc * ch[i];
        if (!(std::sqrt(dot(p, p)) > 1e-4 * a)) {
            tc = dot(Pl, ch);
            for (int i = 0; i < 3; ++i) p[i] = Pl[i] - tc * ch[i];
        }
        const double pl = std::sqrt(dot(p, p));
        if (!(pl > 1e-9)) return -1;
        double cosA = (a * a + ce * ce - b * b) / (2.0 * a * ce);
        cosA = cosA < -1.0 ? -1.0 : (cosA > 1.0 ? 1.0 : cosA);
        const double sinA = std::sqrt(1.0 - cosA * cosA > 0.0 ? 1.0 - cosA * cosA : 0.0);
        double Kn[3];
        for (int i = 0; i < 3; ++i) Kn[i] = Hn[i] + a * (cosA * ch[i] + sinA * p[i] / pl);
        const double e1[3] = { tk[0] / a, tk[1] / a, tk[2] / a }, g[3] = { kf[0] / b, kf[1] / b, kf[2] / b };
        const double e1n[3] = { (Kn[0] - Hn[0]) / a, (Kn[1] - Hn[1]) / a, (Kn[2] - Hn[2]) / a };
        double gn[3] = { F[0] - Kn[0], F[1] - Kn[1], F[2] - Kn[2] };
        const double gl = std::sqrt(dot(gn, gn));
        if (!(gl > 1e-6)) return -1;
        for (double& x : gn) x /= gl;
        double nb[3], nbn[3];
        cross(e1, g, nb);
        cross(e1n, gn, nbn);
        const double nl = std::sqrt(dot(nb, nb)), nln = std::sqrt(dot(nbn, nbn));
        if (nl > 1e-6 && nln > 1e-6) {
            for (int i = 0; i < 3; ++i) { nb[i] /= nl; nbn[i] /= nln; }
            frameMap(e1, nb, e1n, nbn, o_qt);
            frameMap(g, nb, gn, nbn, o_qc);
        } else if (!shortest(e1, e1n, o_qt) || !shortest(g, gn, o_qc))
            return -1;
        for (int i = 0; i < 3; ++i) o_kn[i] = static_cast<float>(Kn[i]);
        for (int i = 0; i < 9; ++i)
            if (!std::isfinite(o_qt[i]) || !std::isfinite(o_qc[i])) return -1;
        return ret;
    }

    constexpr int kFireMaxPairs = 64;
    struct FireTrack {
        bool          live = false;
        int           dir  = 0;
        double        turn = 0.0, ext = 0.0;
        double        lo = 0.0, hi = 0.0;
        int           legs = 0;
        int           n    = 0;
        std::uint64_t pairMs[kFireMaxPairs]{};
        double        legU[2]{};
    };
    inline void FireBegin(FireTrack& f, double g)
    {
        f.live = std::isfinite(g);
        f.dir  = 0;
        f.turn = f.ext = f.lo = f.hi = g;
        f.legs = 0;
    }
    enum FireEv : int { kFireNone = 0, kFireLeg = 1, kFirePair = 2, kFireFire = 3 };

    inline int FireStep(FireTrack& f, double g, double a_legU, std::uint64_t a_now, int a_need, std::uint64_t a_windowMs, int& o_pairs)
    {
        o_pairs = 0;
        if (!f.live || !std::isfinite(g) || !(a_legU > 0.0) || a_need < 1) return kFireNone;
        int ev = kFireNone;
        if (f.dir == 0) {
            if (g < f.lo) f.lo = g;
            if (g > f.hi) f.hi = g;
            if (g - f.lo >= a_legU) { f.dir = 1; f.turn = f.lo; f.ext = g; ev = kFireLeg; }
            else if (f.hi - g >= a_legU) { f.dir = -1; f.turn = f.hi; f.ext = g; ev = kFireLeg; }
            if (ev == kFireLeg) { f.legU[0] = f.legU[1]; f.legU[1] = std::fabs(f.ext - f.turn); }
        } else {
            if ((g - f.ext) * f.dir > 0.0) f.ext = g;
            if ((f.ext - g) * f.dir >= a_legU) {
                f.legU[0] = f.legU[1];
                f.legU[1] = std::fabs(f.ext - f.turn);
                f.turn    = f.ext;
                f.dir     = -f.dir;
                f.ext     = g;
                ev        = kFireLeg;
            }
        }

        int keep = 0;
        for (int i = 0; i < f.n; ++i)
            if (a_now - f.pairMs[i] <= a_windowMs) f.pairMs[keep++] = f.pairMs[i];
        f.n = keep;
        if (ev == kFireLeg && ++f.legs >= 2) {
            f.legs = 0;
            if (f.n == kFireMaxPairs) {
                for (int i = 1; i < f.n; ++i) f.pairMs[i - 1] = f.pairMs[i];
                --f.n;
            }
            f.pairMs[f.n++] = a_now;
            ev = kFirePair;
            if (f.n >= a_need) {
                o_pairs = f.n;
                f.n     = 0;
                return kFireFire;
            }
        }
        o_pairs = f.n;
        return ev;
    }

    template <class Ok>
    inline float StuckBisect(const float a_A[3], const float a_B[3], Ok&& a_ok, float o[3])
    {
        const float A[3] = { a_A[0], a_A[1], a_A[2] }, d[3] = { a_B[0] - a_A[0], a_B[1] - a_A[1], a_B[2] - a_A[2] };
        if (a_ok(a_B)) {
            for (int c = 0; c < 3; ++c) o[c] = a_B[c];
            return 1.f;
        }
        float lo = 0.f, hi = 1.f, P[3];
        for (int it = 0; it < 14; ++it) {
            const float mid = 0.5f * (lo + hi);
            for (int c = 0; c < 3; ++c) P[c] = A[c] + mid * d[c];
            if (a_ok(P)) lo = mid;
            else hi = mid;
        }
        for (int c = 0; c < 3; ++c) o[c] = A[c] + lo * d[c];
        return lo;
    }

    struct GapMean5 {
        float v[5]{};
        int   i = 0;
    };
    inline float GapMeanStep(GapMean5& g, float a_gap)
    {
        g.v[g.i] = a_gap;
        g.i      = (g.i + 1) % 5;
        return (g.v[0] + g.v[1] + g.v[2] + g.v[3] + g.v[4]) / 5.f;
    }
    enum StuckMode : int { kStuckFollow = 0, kStuckFrozen = 1, kStuckBack = 2 };
    struct StuckState {
        int           mode = kStuckFollow;
        float         L0[3]{};
        std::uint64_t backMs = 0;
        GapMean5      gm;
        float         gapMax = 0.f;
    };
    struct StuckOut {
        int   edge = 0;
        bool  keep = false;
        bool  moved = false;
        bool  aimed = false;
        float T[3]{};
        float gap = 0.f, mean = 0.f;
    };

    template <class Ok>
    inline StuckOut StuckStep(StuckState& s, const float a_C[3], const float a_S[3], const float a_last[3], const float a_ball[3], std::uint64_t a_now, float a_lerpS,
                              float a_stickU, bool a_mean, Ok&& ok, const float* a_aim = nullptr)
    {
        StuckOut   o;
        const bool okC = ok(a_C);
        if (s.mode == kStuckFollow) {
            for (int c = 0; c < 3; ++c) o.T[c] = a_C[c];
            if (okC) return o;

            const bool   aimC = a_aim && ok(a_aim);
            const float* A    = aimC ? nullptr : (ok(a_last) ? a_last : (ok(a_ball) ? a_ball : nullptr));
            if (aimC) {
                for (int c = 0; c < 3; ++c) o.T[c] = a_aim[c];
                o.aimed = true;
            } else if (!A) {
                o.keep = true;
                for (int c = 0; c < 3; ++c) o.T[c] = a_last[c];
            } else
                StuckBisect(A, a_C, ok, o.T);
            s      = StuckState{};
            s.mode = kStuckFrozen;
            o.edge = +1;
        } else {
            float S[3] = { a_S[0], a_S[1], a_S[2] };
            if (a_aim && s.mode == kStuckFrozen && ok(a_aim)) {
                for (int c = 0; c < 3; ++c) S[c] = a_aim[c];
                o.aimed = true;
            } else if (!ok(S)) {
                if (ok(a_ball)) {
                    StuckBisect(a_ball, a_S, ok, S);
                    o.moved = true;
                } else
                    o.keep = true;
            }
            if (s.mode == kStuckFrozen && okC && !o.keep) {
                s.mode = kStuckBack;
                for (int c = 0; c < 3; ++c) s.L0[c] = S[c];
                s.backMs = a_now;
                o.edge   = +2;
            }
            if (s.mode == kStuckBack && !o.keep) {
                const float f = WristLerp(a_now, s.backMs, a_lerpS);
                float       Tl[3];
                for (int c = 0; c < 3; ++c) Tl[c] = s.L0[c] + f * (a_C[c] - s.L0[c]);
                const float t = StuckBisect(S, Tl, ok, S);
                if (f >= 1.f) {
                    if (t >= 1.f && okC) {
                        s.mode = kStuckFollow;
                        for (int c = 0; c < 3; ++c) o.T[c] = a_C[c];
                        o.edge = -1;
                        return o;
                    }
                    s.mode = kStuckFrozen;
                }
            }
            for (int c = 0; c < 3; ++c) o.T[c] = S[c];
        }
        const float g[3] = { a_C[0] - o.T[0], a_C[1] - o.T[1], a_C[2] - o.T[2] };
        o.gap  = std::sqrt(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);
        o.mean = a_mean ? GapMeanStep(s.gm, o.gap) : o.gap;
        if (o.gap > s.gapMax) s.gapMax = o.gap;
        if (a_stickU > 0.f && o.mean > a_stickU) o.edge = -2;
        return o;
    }

    inline bool HoldPivotNow(const float O[3], const float k[3], const float P0[3], float a_th, const float* a_v, float o[3])
    {
        const float kn = std::sqrt(k[0] * k[0] + k[1] * k[1] + k[2] * k[2]);
        if (!(kn > 1e-6f) || !std::isfinite(kn) || !std::isfinite(a_th)) return false;
        const float K[3] = { k[0] / kn, k[1] / kn, k[2] / kn }, d[3] = { P0[0] - O[0], P0[1] - O[1], P0[2] - O[2] };
        float R[9];
        RotAxis(K, a_th, R);
        for (int c = 0; c < 3; ++c) o[c] = O[c] + R[3 * c] * d[0] + R[3 * c + 1] * d[1] + R[3 * c + 2] * d[2] + (a_v ? a_v[c] : 0.f);
        return std::isfinite(o[0]) && std::isfinite(o[1]) && std::isfinite(o[2]);
    }

    inline void StuckAimPoint(const float a_piv[3], const float a_C[3], const float a_last[3], float a_s0, float o[3])
    {
        float d[3] = { a_C[0] - a_piv[0], a_C[1] - a_piv[1], a_C[2] - a_piv[2] };
        float l    = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (!(l > 1e-3f)) {
            for (int c = 0; c < 3; ++c) d[c] = a_last[c] - a_piv[c];
            l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        }
        if (!(l > 1e-3f) || !std::isfinite(l)) { d[0] = 0.f; d[1] = 0.f; d[2] = 1.f; l = 1.f; }
        for (int c = 0; c < 3; ++c) o[c] = a_piv[c] + a_s0 * d[c] / l;
    }
}
