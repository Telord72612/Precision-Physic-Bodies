// MouthManyRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cstdint>

namespace MouthManyRule {
    inline constexpr int   kSlots       = 16;
    inline constexpr int   kCands       = 32;
    inline constexpr int   kGrace       = 3;
    inline constexpr float kRadiusU     = 210.f;
    inline constexpr float kManyCompiled = 1.f;

    constexpr bool  Finite(float v) { return v == v && v < 3.0e38f && v > -3.0e38f; }
    constexpr bool  ManyOn(float a_k) { return Finite(a_k) ? a_k > 0.5f : kManyCompiled > 0.5f; }
    constexpr float RadiusU(float a_k) { return (Finite(a_k) && a_k >= 0.f) ? a_k : kRadiusU; }
    constexpr bool  Inside(float a_d2, float a_r) { return a_d2 == a_d2 && a_d2 >= 0.f && a_d2 <= a_r * a_r; }

    struct Cand { const void* who = nullptr; std::uint32_t fid = 0; float d2 = 0.f; };

    struct Slot { const void* who = nullptr; std::uint32_t fid = 0; int missed = 0; bool seen = false; int cand = -1; float d2 = 0.f; };
    enum Why : int { kWhyNone = 0, kWhyLeft = 1, kWhyNewFid = 2, kWhyAll = 3 };

    struct Close { int slot = -1; std::uint32_t fid = 0; int why = kWhyNone; };
    struct Plan {
        Close close[kSlots];
        int   nClose  = 0;
        int   enter[kSlots];
        int   nEnter  = 0;
        int   refused = 0;
        int   seen    = 0;
        int   nearest = -1;
    };

    inline void Step(Slot (&a_s)[kSlots], const Cand* a_c, int a_nc, Plan& a_p)
    {
        a_p = Plan{};
        if (a_nc > kCands) a_nc = kCands;
        if (a_nc < 0 || !a_c) a_nc = 0;
        bool taken[kCands] = {};
        for (auto& s : a_s) { s.seen = false; s.cand = -1; }
        for (int i = 0; i < kSlots; ++i) {
            if (!a_s[i].fid) continue;
            for (int k = 0; k < a_nc; ++k)
                if (!taken[k] && a_c[k].fid == a_s[i].fid) {
                    taken[k] = true;
                    a_s[i].seen = true; a_s[i].cand = k; a_s[i].who = a_c[k].who; a_s[i].missed = 0; a_s[i].d2 = a_c[k].d2;
                    break;
                }
        }
        for (int i = 0; i < kSlots; ++i) {
            if (!a_s[i].fid || a_s[i].seen) continue;
            for (int k = 0; k < a_nc; ++k)
                if (!taken[k] && a_c[k].fid && a_c[k].who == a_s[i].who && a_c[k].fid != a_s[i].fid) {
                    bool served = false;
                    for (int j = 0; j < kSlots && !served; ++j) served = a_s[j].fid == a_c[k].fid;
                    if (served) continue;
                    taken[k] = true;
                    a_p.close[a_p.nClose++] = Close{ i, a_s[i].fid, kWhyNewFid };
                    a_s[i] = Slot{ a_c[k].who, a_c[k].fid, 0, true, k, a_c[k].d2 };
                    a_p.enter[a_p.nEnter++] = i;
                    break;
                }
        }
        for (int i = 0; i < kSlots; ++i) {
            if (!a_s[i].fid || a_s[i].seen) continue;
            if (++a_s[i].missed >= kGrace) {
                a_p.close[a_p.nClose++] = Close{ i, a_s[i].fid, kWhyLeft };
                a_s[i] = Slot{};
            }
        }
        for (int k = 0; k < a_nc; ++k) {
            if (taken[k] || !a_c[k].fid) continue;
            bool served = false;
            for (int j = 0; j < kSlots && !served; ++j) served = a_s[j].fid == a_c[k].fid;
            if (served) { taken[k] = true; continue; }
            int f = -1;
            for (int j = 0; j < kSlots && f < 0; ++j) if (!a_s[j].fid) f = j;
            if (f < 0) { ++a_p.refused; continue; }
            taken[k] = true;
            a_s[f] = Slot{ a_c[k].who, a_c[k].fid, 0, true, k, a_c[k].d2 };
            a_p.enter[a_p.nEnter++] = f;
        }
        for (int i = 0; i < kSlots; ++i) {
            if (!a_s[i].seen) continue;
            ++a_p.seen;
            if (a_p.nearest < 0 || a_s[i].d2 < a_s[a_p.nearest].d2) a_p.nearest = i;
        }
    }

    inline int ClearAll(Slot (&a_s)[kSlots], Close* a_out)
    {
        int n = 0;
        for (int i = 0; i < kSlots; ++i) {
            if (!a_s[i].fid) continue;
            if (a_out) a_out[n] = Close{ i, a_s[i].fid, kWhyAll };
            ++n;
            a_s[i] = Slot{};
        }
        return n;
    }

    struct Ask { std::uint32_t who = 0; float ask = 0.f; std::uint64_t frame = 0; };
    template <int N> struct AskTableT {
        Ask r[N];
        bool Note(std::uint32_t a_who, float a_ask, std::uint64_t a_stamp) {
            int f = -1;
            for (int i = 0; i < N && f < 0; ++i) if (r[i].who == a_who) f = i;
            for (int i = 0; i < N && f < 0; ++i) if (r[i].who == 0 || r[i].frame != a_stamp) f = i;
            if (f < 0) return false;
            r[f] = Ask{ a_who, a_ask, a_stamp };
            return true;
        }
        bool Known(std::uint32_t a_who, std::uint64_t a_frame, float& a_ask) const {
            if (!a_who) return false;
            for (int i = 0; i < N; ++i)
                if (r[i].who == a_who && r[i].frame == a_frame) { a_ask = r[i].ask; return true; }
            return false;
        }
    };
    using AskTable = AskTableT<kSlots>;

    struct CumMouthReq { std::uint32_t fid = 0; float open = 0.f; std::uint64_t untilMs = 0; float closeS = 0.f; bool jaw = false; };

    constexpr bool CumMouthOver(const CumMouthReq& a_q, std::uint64_t a_now) {
        return !(a_now < a_q.untilMs) && !(a_q.closeS > 0.f && a_now < a_q.untilMs + static_cast<std::uint64_t>(a_q.closeS * 1000.f + 0.5f));
    }
    template <int N> struct CumMouthTableT {
        CumMouthReq r[N];
        bool Put(const CumMouthReq& a_q, bool a_many, std::uint64_t a_now) {
            if (!a_many) { r[0] = a_q; return true; }
            int f = -1;
            for (int i = 0; i < N && f < 0; ++i) if (r[i].fid == a_q.fid) f = i;
            for (int i = 0; i < N && f < 0; ++i) if (r[i].fid == 0 || CumMouthOver(r[i], a_now)) f = i;
            if (f < 0) return false;
            r[f] = a_q;
            return true;
        }
        CumMouthReq* Of(std::uint32_t a_fid, bool a_many) {
            if (!a_fid) return nullptr;
            if (!a_many) return r[0].fid == a_fid ? &r[0] : nullptr;
            for (int i = 0; i < N; ++i) if (r[i].fid == a_fid) return &r[i];
            return nullptr;
        }
    };
    using CumMouthTable = CumMouthTableT<kSlots>;

    template <class T, int N> struct EyeHoldTableT {
        struct Row { std::uint32_t fid = 0; int side = 0; T until{}; };
        Row r[N];
        bool Put(std::uint32_t a_fid, int a_side, T a_until, T a_now, bool a_many) {
            const int s = a_side & 1;
            if (!a_many) { r[s] = Row{ a_fid, s, a_until }; return true; }
            int f = -1;
            for (int i = 0; i < N && f < 0; ++i) if (r[i].fid == a_fid && r[i].side == s) f = i;
            for (int i = 0; i < N && f < 0; ++i) if (r[i].fid == 0 || !(a_now < r[i].until)) f = i;
            if (f < 0) return false;
            r[f] = Row{ a_fid, s, a_until };
            return true;
        }
        bool Held(std::uint32_t a_fid, int a_side, T a_now, bool a_many) const {
            const int s = a_side & 1;
            if (!a_many) return r[s].fid != 0 && r[s].fid == a_fid && r[s].side == s && a_now < r[s].until;
            for (int i = 0; i < N; ++i)
                if (r[i].fid != 0 && r[i].fid == a_fid && r[i].side == s && a_now < r[i].until) return true;
            return false;
        }
    };
}
