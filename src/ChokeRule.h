// ChokeRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cstdint>

namespace ChokeRule {
    enum End : int { kEndNone = 0, kEndLetGo = 1, kEndLost = 2, kEndGone = 3, kEndOff = 4 };
    inline const char* EndName(int e)
    {
        switch (e) {
        case kEndLetGo: return "letgo";
        case kEndLost:  return "lost";
        case kEndGone:  return "gone";
        case kEndOff:   return "off";
        }
        return "";
    }
    constexpr int kNeck = 3;
    constexpr int kMissEnd = 2;

    struct State {
        bool          cand   = false;
        bool          on     = false;
        int           miss   = 0;
        std::uint64_t candMs = 0;
        std::uint64_t onMs   = 0;
    };
    struct In {
        bool          enabled = false;
        bool          allowed = false;
        bool          grab    = false;
        float         d[kNeck] = { 1e9f, 1e9f, 1e9f };
        float         touchU  = 1.f;
        float         exitU   = 1.75f;
        std::uint32_t dwellMs = 250;

        bool          orderGate = false;
        bool          orderOk   = true;
        std::uint64_t nowMs   = 0;
    };
    struct Out {
        int   edge  = 0;
        int   why   = kEndNone;
        float heldS = 0.f;
    };

    inline int ReachMask(const float d[kNeck], float lim)
    {
        int m = 0;
        for (int i = 0; i < kNeck; ++i)
            if (d[i] <= lim) m |= 1 << i;
        return m;
    }
    inline Out Step(State& s, const In& in)
    {
        Out o;
        const auto stop = [&](int why) {
            if (s.on) {
                o.edge  = -1;
                o.why   = why;
                o.heldS = static_cast<float>(in.nowMs - s.onMs) / 1000.f;
            }
            s = State{};
        };
        if (!in.enabled) { stop(kEndOff);   return o; }
        if (!in.allowed) { stop(kEndGone);  return o; }
        if (!in.grab)    { stop(kEndLetGo); return o; }
        const float lim = (s.cand || s.on) ? in.exitU : in.touchU;
        if (ReachMask(in.d, lim) == 7) {
            s.miss = 0;
            if (!s.cand && !s.on) { s.cand = true; s.candMs = in.nowMs; }
            if (!s.on && in.nowMs - s.candMs >= in.dwellMs && (!in.orderGate || in.orderOk)) {
                s.on   = true;
                s.onMs = in.nowMs;
                o.edge = +1;
            }
            return o;
        }
        if ((s.cand || s.on) && ++s.miss >= kMissEnd) stop(kEndLost);
        return o;
    }

    inline bool PalmOk(bool nearestIsFront, float dFront, float touchU, const float halfExt[3])
    {
        float h = halfExt[0];
        if (halfExt[1] < h) h = halfExt[1];
        if (halfExt[2] < h) h = halfExt[2];
        return nearestIsFront && dFront <= touchU + h;
    }

    constexpr int kFing        = 4;
    constexpr int kOrderThumb  = 1;
    constexpr int kOrderFinger = 2;
    constexpr int kOrderPalm   = 4;
    inline int ThumbOwn(int hand)  { return hand ? 2 : 1; }
    inline int FingerOwn(int hand) { return hand ? 1 : 2; }

    inline bool OnOwn(const float d[kNeck], int own, float reach)
    {
        if (!(d[own] <= reach)) return false;
        for (int j = 0; j < kNeck; ++j)
            if (j != own && !(d[own] <= d[j])) return false;
        return true;
    }

    inline bool AtFront(const float d[kNeck]) { return d[0] <= d[1] && d[0] <= d[2]; }
    struct OrderIn {
        int   hand      = 0;
        bool  thumbLive = false;
        float thumb[kNeck] = { 1e9f, 1e9f, 1e9f };
        bool  fingLive[kFing] = {};
        float fing[kFing][kNeck] = { { 1e9f, 1e9f, 1e9f }, { 1e9f, 1e9f, 1e9f }, { 1e9f, 1e9f, 1e9f }, { 1e9f, 1e9f, 1e9f } };
        bool  palmLive  = false;
        float palm[kNeck] = { 1e9f, 1e9f, 1e9f };
        float touchU    = 1.f;
    };
    struct OrderOut {
        int fail   = 0;
        int finger = -1;
        int shown  = -1;
    };
    inline OrderOut Order(const OrderIn& in)
    {
        OrderOut o;
        const int tOwn = ThumbOwn(in.hand), fOwn = FingerOwn(in.hand);
        if (!(in.thumbLive && OnOwn(in.thumb, tOwn, in.touchU))) o.fail |= kOrderThumb;
        float bestOn = 0.f, bestM = 0.f;
        for (int k = 0; k < kFing; ++k) {
            if (!in.fingLive[k]) continue;
            const float* d = in.fing[k];
            if (OnOwn(d, fOwn, in.touchU) && (o.finger < 0 || d[fOwn] < bestOn)) { o.finger = k; bestOn = d[fOwn]; }

            float oth = 1e30f;
            for (int j = 0; j < kNeck; ++j)
                if (j != fOwn && d[j] < oth) oth = d[j];
            const float a = d[fOwn] - in.touchU, b = d[fOwn] - oth;
            const float m = a > b ? a : b;
            if (o.shown < 0 ? (m == m) : (m < bestM)) { o.shown = k; bestM = m; }
        }
        if (o.finger < 0) o.fail |= kOrderFinger;
        else              o.shown = o.finger;
        if (!(in.palmLive && AtFront(in.palm))) o.fail |= kOrderPalm;
        return o;
    }
}
