// LipRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstdint>

#if defined(_MSC_VER)
#define LIPRULE_INLINE __forceinline
#else
#define LIPRULE_INLINE inline
#endif

namespace PpbLips::Rule {

    constexpr int kLips  = 12;
    constexpr int kSlots = 15;
    constexpr int kRods  = 12;

    constexpr int kShaftBody = 2 * kLips;
    static_assert(kShaftBody < 32, "his shaft's copy stays inside her slot's 32 groups");

    constexpr std::uint32_t kLayer     = 56;
    constexpr std::uint32_t kPart      = 8;
    constexpr std::uint32_t kGroupBase = 0xFE00;
    constexpr std::uint32_t kPcwOneMark = 0x80u;
    constexpr std::uint32_t GroupOf(int a_slot, int a_body) { return kGroupBase + static_cast<std::uint32_t>(a_slot) * 32u + static_cast<std::uint32_t>(a_body); }
    constexpr std::uint32_t Word(int a_slot, int a_body) { return kLayer | (kPart << 8) | (GroupOf(a_slot, a_body) << 16); }
    LIPRULE_INLINE constexpr bool IsLipWord(std::uint32_t a_w) {
        if ((a_w & 0x7Fu) != kLayer || ((a_w >> 8) & 0x1Fu) != kPart) return false;
        const std::uint32_t g = a_w >> 16;
        return g >= kGroupBase && g < kGroupBase + static_cast<std::uint32_t>(kSlots) * 32u;
    }
    LIPRULE_INLINE constexpr int SlotOfWord(std::uint32_t a_w) { return static_cast<int>(((a_w >> 16) - kGroupBase) >> 5); }
    LIPRULE_INLINE constexpr int BodyOfWord(std::uint32_t a_w) { return static_cast<int>(((a_w >> 16) - kGroupBase) & 31u); }

    struct SlotState {
        bool          live{ false };
        bool          host{ false };
        std::uint32_t owner{ 0 };
        std::uint32_t hands{ 0 };
        bool          shaft{ false };
        std::uint32_t finger{ 0 };
    };
    struct Global {
        std::uint32_t partWand{ 9 }, partHead{ 10 };
        std::uint32_t heldWord[2]{};
        std::uint32_t refusedParts{ 0 };
    };
    constexpr std::uint32_t kOtherHands = (1u << 7) | (1u << 13);

    LIPRULE_INLINE constexpr int RuleOther(const SlotState& a_s, const Global& a_g, std::uint32_t a_o) {
        if (a_o & 0x4000u) return 2;
        if (!a_s.live) return 2;
        const std::uint32_t layer = a_o & 0x7Fu;
        const std::uint32_t part  = (a_o >> 8) & 0x1Fu;
        switch (layer) {
        case 56:
            if (part == 4u && a_s.finger != 0u) return 2;
            if (part >= 2u && part <= 6u) return ((a_g.refusedParts >> part) & 1u) ? 2 : 1;

            if (part != 0u && part == a_g.partWand) return a_s.shaft ? 2 : 1;
            if (part != 0u && part == a_g.partHead) return 1;
            return 2;
        case 4: case 5: case 10: case 19: case 20: case 26: case 28:
            if ((layer == 4u || layer == 5u || layer == 10u) && (a_o & 0x8000u)) return 2;
            if (a_o != 0u && (a_o == a_g.heldWord[0] || a_o == a_g.heldWord[1])) return 1;
            return 2;
        case 8: case 32: case 33: {
            if (a_s.owner == 0) return 2;
            if ((a_o >> 16) == a_s.owner) return ((a_s.hands >> part) & 1u) ? 1 : 2;
            return ((kOtherHands >> part) & 1u) ? 1 : 2;
        }
        default:
            return 2;
        }
    }

    LIPRULE_INLINE constexpr int DecideSelf(std::uint32_t a_self, std::uint32_t a_other, bool a_levelTwo, const SlotState& a_s, const Global& a_g) {
        if (BodyOfWord(a_self) >= kLips) return 2;
        if (a_levelTwo) {
            if (a_other & kPcwOneMark) return RuleOther(a_s, a_g, a_other & ~kPcwOneMark);
            if (a_s.host) return RuleOther(a_s, a_g, a_other);
            return 2;
        }
        return RuleOther(a_s, a_g, a_other);
    }

    LIPRULE_INLINE constexpr int Decide(bool a_any, const SlotState* a_slots, const Global& a_g, std::uint32_t a_wordA, std::uint32_t a_wordB, bool a_levelTwo) {
        if (!a_any) return 0;
        const bool la = IsLipWord(a_wordA), lb = IsLipWord(a_wordB);
        if (!la && !lb) return 0;
        if (la && lb) return 2;
        const std::uint32_t self = la ? a_wordA : a_wordB, other = la ? a_wordB : a_wordA;
        const int           slot = SlotOfWord(self);
        if (slot < 0 || slot >= kSlots) return 2;
        return DecideSelf(self, other, a_levelTwo, a_slots[slot], a_g);
    }

    enum Partner : int { kPNone = -1, kPFinger = 0, kPHiggsR = 1, kPHiggsL = 2, kPHiggsOther = 3, kPWand = 4, kPHead = 5, kPHeld = 6, kPHerHand = 7, kPNpcHand = 8, kPOther = 9,
                         kPShaft = 10 };
    constexpr int PartnerOf(std::uint32_t a_o, std::uint32_t a_owner, std::uint32_t a_partWand, std::uint32_t a_partHead) {
        const std::uint32_t w = a_o & ~kPcwOneMark, layer = w & 0x7Fu, part = (w >> 8) & 0x1Fu;
        if (layer == 56u) {
            if (part == 4u) return kPFinger;
            if (part == 3u) return kPHiggsR;
            if (part == 5u) return kPHiggsL;
            if (part == 2u || part == 6u) return kPHiggsOther;
            if (part != 0u && part == a_partWand) return kPWand;
            if (part != 0u && part == a_partHead) return kPHead;
            if (part == kPart && IsLipWord(w) && BodyOfWord(w) == kShaftBody) return kPShaft;
            if (part == kPart && IsLipWord(w) && BodyOfWord(w) > kShaftBody && BodyOfWord(w) <= kShaftBody + 4) return kPFinger;
            return kPOther;
        }
        if (layer == 4u || layer == 5u || layer == 10u || layer == 19u || layer == 20u || layer == 26u || layer == 28u) return kPHeld;
        if (layer == 8u || layer == 32u || layer == 33u) return (a_owner != 0u && (w >> 16) == a_owner) ? kPHerHand : kPNpcHand;
        return kPOther;
    }
    constexpr const char* PartnerName(int a_p) {
        return a_p == kPFinger ? "his finger box" : a_p == kPHiggsR ? "his right HIGGS hand / weapon" : a_p == kPHiggsL ? "his left HIGGS hand / weapon"
             : a_p == kPHiggsOther ? "a HIGGS hand body" : a_p == kPWand ? "his wand / Havok shaft (stand-in)" : a_p == kPHead ? "his head box (the kiss)" : a_p == kPHeld ? "his held object"
             : a_p == kPHerHand ? "her own hand" : a_p == kPNpcHand ? "another NPC's hand" : a_p == kPOther ? "another body" : a_p == kPShaft ? "his Havok shaft" : "-";
    }

    constexpr int GaugeSrcOf(int a_p) {
        return a_p == kPHead ? 1 : (a_p == kPWand || a_p == kPShaft) ? 2 : a_p == kPHeld ? 4 : (a_p < 0 ? -1 : 0);
    }

    constexpr bool IsUpper(int a_k) { return a_k < 6; }
    constexpr bool IsCorner(int a_k) { return a_k == 0 || a_k == 5 || a_k == 6 || a_k == 11; }
    constexpr float kWinAgainstU = 0.05f, kWinFwdU = 0.15f, kWinBackU = 0.35f, kWinSideU = 0.3f, kWinCornerSideU = 0.6f;
    struct Window { float ax[3][3]; float lo[3]; float hi[3]; };
    inline bool MakeWindow(int a_k, const float a_dir[3], float a_winU, float a_upS, Window& a_out) {
        float a1[3] = { a_dir[0], a_dir[1], a_dir[2] };
        float l     = std::sqrt(a1[0] * a1[0] + a1[1] * a1[1] + a1[2] * a1[2]);
        if (!(l > 1e-6f)) return false;
        for (float& v : a1) v /= l;
        float       a2[3] = { 0.f, 1.f, 0.f };
        const float d12   = a1[1];
        for (int j = 0; j < 3; ++j) a2[j] -= d12 * a1[j];
        l = std::sqrt(a2[0] * a2[0] + a2[1] * a2[1] + a2[2] * a2[2]);
        if (!(l > 1e-6f)) return false;
        for (float& v : a2) v /= l;
        const float a3[3] = { a1[1] * a2[2] - a1[2] * a2[1], a1[2] * a2[0] - a1[0] * a2[2], a1[0] * a2[1] - a1[1] * a2[0] };
        for (int j = 0; j < 3; ++j) { a_out.ax[0][j] = a1[j]; a_out.ax[1][j] = a2[j]; a_out.ax[2][j] = a3[j]; }
        const float w = (std::isfinite(a_winU) && a_winU > 0.f) ? a_winU : 1.5f;
        const float s = (std::isfinite(a_upS) && a_upS > 0.f) ? a_upS : 0.5f;
        a_out.lo[0] = -kWinAgainstU;
        a_out.hi[0] = IsUpper(a_k) ? w * s : w;
        a_out.lo[1] = -kWinBackU;
        a_out.hi[1] = kWinFwdU;
        const float sd = IsCorner(a_k) ? kWinCornerSideU : kWinSideU;
        a_out.lo[2] = -sd;
        a_out.hi[2] = sd;
        return true;
    }

    inline float Along(const Window& a_w, int a_i, const float a_off[3]) { return a_off[0] * a_w.ax[a_i][0] + a_off[1] * a_w.ax[a_i][1] + a_off[2] * a_w.ax[a_i][2]; }

    inline bool AtStop(const Window& a_w, const float a_off[3], float a_tolU) {
        for (int i = 0; i < 3; ++i) {
            const float d = Along(a_w, i, a_off);
            if (d >= a_w.hi[i] - a_tolU || d <= a_w.lo[i] + a_tolU) return true;
        }
        return false;
    }

    constexpr int kRodA[kRods] = { 0, 1, 2, 3, 4, 6, 7, 8, 9, 10, 0, 5 };
    constexpr int kRodB[kRods] = { 1, 2, 3, 4, 5, 7, 8, 9, 10, 11, 6, 11 };
    constexpr float kRodStrength = 0.1f;

    inline float SpringV(float a_dt, float a_u, float a_e, float a_w, float a_z) {
        return (a_u - a_dt * a_w * a_w * a_e) / (1.f + 2.f * a_z * a_w * a_dt + a_w * a_w * a_dt * a_dt);
    }

    inline float DriveAxis(float a_dt, float a_V, float a_VS, float a_VSlast, float a_e, float a_w, float a_z) {
        return a_VS + SpringV(a_dt, a_V - a_VSlast, a_e, a_w, a_z);
    }
    constexpr float kTwoPi   = 6.28318531f;
    constexpr float kAngHz   = 6.f, kZeta = 1.f;

    constexpr float kHoldU  = 0.05f;
    constexpr float kSnapU  = 0.02f;
    constexpr float kReseatU = 4.f;

    inline float Len3(const float a_v[3]) { return std::sqrt(a_v[0] * a_v[0] + a_v[1] * a_v[1] + a_v[2] * a_v[2]); }

    inline bool Pushed(const float a_off[kLips][3], bool a_overlap) {
        if (a_overlap) return true;
        for (int k = 0; k < kLips; ++k)
            if (Len3(a_off[k]) > kHoldU) return true;
        return false;
    }

    inline bool RestSnap(const float a_off[kLips][3], bool a_overlap) {
        if (a_overlap) return false;
        for (int k = 0; k < kLips; ++k)
            if (!(Len3(a_off[k]) < kSnapU)) return false;
        return true;
    }

    inline bool NeedReseat(const float a_off[kLips][3]) {
        for (int k = 0; k < kLips; ++k) {
            const float l = Len3(a_off[k]);
            if (!std::isfinite(l) || l > kReseatU) return true;
        }
        return false;
    }

    inline std::uint8_t CapCode(const float a_tab[256], float a_v) {
        if (!(a_v > 0.f) || !std::isfinite(a_v)) return 0;
        if (!(a_v > a_tab[1])) return 1;
        if (!(a_v <= a_tab[255])) return 255;
        int lo = 1, hi = 255;
        while (hi - lo > 1) {
            const int mid = (lo + hi) / 2;
            (a_tab[mid] >= a_v ? hi : lo) = mid;
        }
        return static_cast<std::uint8_t>(hi);
    }

    constexpr std::uint32_t kTouchAny = 1u, kTouchOverlap = 2u, kTouchImpulse = 4u;

    LIPRULE_INLINE constexpr std::uint32_t TouchBits(std::uint32_t a_distBits, std::uint32_t a_impBits) {
        std::uint32_t b = kTouchAny;
        if ((a_distBits & 0x80000000u) && (a_distBits & 0x7FFFFFFFu)) b |= kTouchOverlap;
        if (!(a_impBits & 0x80000000u) && (a_impBits & 0x7FFFFFFFu) && (a_impBits & 0x7F800000u) != 0x7F800000u) b |= kTouchImpulse;
        return b;
    }

    LIPRULE_INLINE constexpr std::uint32_t OverlapBits(std::uint32_t a_distBits) { return (a_distBits & 0x80000000u) ? (a_distBits & 0x7FFFFFFFu) : 0u; }

    LIPRULE_INLINE constexpr int CapWrite(bool a_mf, std::uint8_t a_have, std::uint8_t a_code) {
        if (!a_mf) return -1;
        if (a_have == a_code) return -1;
        return a_code;
    }

    constexpr bool IsCentre(int a_k) { return a_k == 2 || a_k == 3 || a_k == 8 || a_k == 9; }

    inline float Ellipse(float a_x, float a_X) {
        const float r = a_x / a_X, q = 1.f - r * r;
        return q > 0.f ? std::sqrt(q) : 0.f;
    }
    inline float UpShareOf(int a_k, float a_x, float a_xCentre, float a_X) {
        if (IsCentre(a_k)) return 1.f;
        if (!(a_X > 0.f) || !std::isfinite(a_x) || !std::isfinite(a_xCentre)) return 1.f;
        const float wc = Ellipse(std::fabs(a_xCentre), a_X);
        if (!(wc > 1e-6f)) return 1.f;
        const float s = Ellipse(std::fabs(a_x), a_X) / wc;
        return s > 1.f ? 1.f : s;
    }

    constexpr float kBackGrowU = 0.25f;
    inline float BackStopOf(int a_k, float a_vertU, float a_backU, float a_sideU) {
        if (!(a_backU > 0.f) || !std::isfinite(a_backU)) return kWinBackU;
        if (!IsCorner(a_k) || !std::isfinite(a_sideU) || !(a_sideU > a_backU)) return a_backU;
        float t = std::fabs(a_vertU) / kBackGrowU;
        if (!(t >= 0.f)) t = 0.f;
        if (t > 1.f) t = 1.f;
        return a_backU + (a_sideU - a_backU) * t;
    }

    inline float BackLimitLive(float a_want, float a_prev, float a_depthNow) {
        if (!(a_prev > 0.f) || !std::isfinite(a_prev) || a_want >= a_prev) return a_want;
        float d = std::isfinite(a_depthNow) ? a_depthNow : a_prev;
        if (d > a_prev) d = a_prev;
        return d > a_want ? d : a_want;
    }

    struct WinOpt {
        float        upU{ 0.f };
        float        againstU{ 0.f };
        float        backU{ 0.f };
        float        inU{ 0.f };
        const float* skinN{ nullptr };
        const float* toMouth{ nullptr };
    };
    inline bool MakeWindowEx(int a_k, const float a_dir[3], float a_winU, float a_upS, const WinOpt& a_o, Window& a_out) {
        float a1[3] = { a_dir[0], a_dir[1], a_dir[2] };
        float l     = std::sqrt(a1[0] * a1[0] + a1[1] * a1[1] + a1[2] * a1[2]);
        if (!(l > 1e-6f)) return false;
        for (float& v : a1) v /= l;
        float a2[3] = { 0.f, 1.f, 0.f };
        if (IsCorner(a_k) && a_o.skinN) {
            float n[3] = { a_o.skinN[0], a_o.skinN[1], a_o.skinN[2] };
            l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (!(l > 1e-6f)) return false;
            for (float& v : n) v /= l;
            const float d = a1[0] * n[0] + a1[1] * n[1] + a1[2] * n[2];
            for (int j = 0; j < 3; ++j) a1[j] -= d * n[j];
            l = std::sqrt(a1[0] * a1[0] + a1[1] * a1[1] + a1[2] * a1[2]);
            if (!(l > 1e-6f)) return false;
            for (float& v : a1) v /= l;
            for (int j = 0; j < 3; ++j) a2[j] = n[j];
        } else {
            const float d12 = a1[1];
            for (int j = 0; j < 3; ++j) a2[j] -= d12 * a1[j];
            l = std::sqrt(a2[0] * a2[0] + a2[1] * a2[1] + a2[2] * a2[2]);
            if (!(l > 1e-6f)) return false;
            for (float& v : a2) v /= l;
        }
        const float a3[3] = { a1[1] * a2[2] - a1[2] * a2[1], a1[2] * a2[0] - a1[0] * a2[2], a1[0] * a2[1] - a1[1] * a2[0] };
        for (int j = 0; j < 3; ++j) { a_out.ax[0][j] = a1[j]; a_out.ax[1][j] = a2[j]; a_out.ax[2][j] = a3[j]; }
        const float w = (std::isfinite(a_winU) && a_winU > 0.f) ? a_winU : 1.5f;
        const float s = (std::isfinite(a_upS) && a_upS > 0.f) ? a_upS : 0.5f;
        a_out.lo[0] = (std::isfinite(a_o.againstU) && a_o.againstU > 0.f) ? -a_o.againstU : -kWinAgainstU;
        a_out.hi[0] = IsUpper(a_k) ? ((std::isfinite(a_o.upU) && a_o.upU > 0.f) ? a_o.upU : w * s) : w;
        a_out.lo[1] = (std::isfinite(a_o.backU) && a_o.backU > 0.f) ? -a_o.backU : -kWinBackU;
        a_out.hi[1] = kWinFwdU;
        const float sd = IsCorner(a_k) ? kWinCornerSideU : kWinSideU;
        a_out.lo[2] = -sd;
        a_out.hi[2] = sd;
        if (IsCorner(a_k) && a_o.toMouth && std::isfinite(a_o.inU) && a_o.inU > 0.f) {
            const float d = a3[0] * a_o.toMouth[0] + a3[1] * a_o.toMouth[1] + a3[2] * a_o.toMouth[2];
            if (d > 0.f) a_out.hi[2] = a_o.inU;
            else a_out.lo[2] = -a_o.inU;
        }
        return true;
    }

    inline int InwardSign(const Window& a_w, int a_k, const float a_toMouth[3]) {
        if (!IsCorner(a_k) || !a_toMouth) return 0;
        const float d = a_w.ax[2][0] * a_toMouth[0] + a_w.ax[2][1] * a_toMouth[1] + a_w.ax[2][2] * a_toMouth[2];
        return d > 0.f ? 1 : -1;
    }

    constexpr float kRingS[kRods] = { 0.266f, 0.022f, 0.018f, 0.022f, 0.266f, 0.08f, 0.048f, 0.16f, 0.048f, 0.08f, 0.052f, 0.052f };
    inline float RingTieStrength(int a_i, float a_ringK) {
        if (a_i < 0 || a_i >= kRods || !(a_ringK > 0.f) || !std::isfinite(a_ringK)) return 0.f;
        const float s = kRingS[a_i] * (a_ringK > 1.f ? 1.f : a_ringK);
        return s > 1.f ? 1.f : s;
    }

    inline float RingAgainstU(int a_k, float a_dropFullU) {
        if (!IsUpper(a_k) || !std::isfinite(a_dropFullU)) return 0.f;
        return a_dropFullU > kWinAgainstU ? a_dropFullU : kWinAgainstU;
    }

    inline float OpenMatch(const float a_body[kLips][3], const float a_dropFull[kLips]) {
        float a = 0.f;
        for (int k = 6; k < kLips; ++k) {
            const float dr = a_dropFull[k];
            if (!(dr > 0.05f)) continue;
            const float d = -a_body[k][2];
            if (!(d > 0.f)) continue;
            const float r = d / dr;
            if (r > a) a = r;
        }
        return a > 1.f ? 1.f : a;
    }

    inline float KissRide(float a_prev, float a_written, float a_match, bool a_kiss) {
        float r = a_written - a_match;
        if (!(r > 0.f)) r = 0.f;
        if (a_kiss) return r;
        if (!(a_prev > 0.f)) return 0.f;
        return r < a_prev ? r : a_prev;
    }

    constexpr bool IsObjectPartner(int a_p, bool a_wpnR, bool a_wpnL) { return a_p == kPHeld || (a_p == kPHiggsR && a_wpnR) || (a_p == kPHiggsL && a_wpnL); }

    inline float HeldShareOf(float a_key) { return (std::isfinite(a_key) && a_key > 0.f && a_key < 1.f) ? a_key : 1.f; }

    constexpr bool HeldHalvedNow(bool a_ownFull, bool a_touchBox, bool a_srcBox) { return !a_ownFull || (a_touchBox && !a_srcBox); }

    inline bool OwnFullKeyOn(float a_key) { return !std::isfinite(a_key) || a_key > 0.5f || a_key < -0.5f; }

    constexpr bool HeldHalvedBox(bool a_ownFull, bool a_touchBox, bool a_ownBox) { return !a_ownFull || a_touchBox || a_ownBox; }

    inline bool BoxHalfKeyOn(float a_key) { return !std::isfinite(a_key) || a_key > 0.5f || a_key < -0.5f; }

    constexpr float kBoxTol = 0.05f;
    inline bool HullIsBox(const float (*a_v)[3], int a_n) {
        if (!a_v || a_n != 8) return false;
        float c[3] = { 0.f, 0.f, 0.f }, h[8][3], len = 0.f;
        for (int i = 0; i < 8; ++i)
            for (int j = 0; j < 3; ++j) c[j] += a_v[i][j] / 8.f;
        for (int i = 0; i < 8; ++i) {
            for (int j = 0; j < 3; ++j) h[i][j] = a_v[i][j] - c[j];
            const float l = std::sqrt(h[i][0] * h[i][0] + h[i][1] * h[i][1] + h[i][2] * h[i][2]);
            if (!std::isfinite(l) || !(l > 1e-6f)) return false;
            if (l > len) len = l;
        }
        const float tol = kBoxTol * len;
        const auto  off = [](float x, float y, float z) { return std::sqrt(x * x + y * y + z * z); };
        int  dg[4]{}, nd = 0;
        bool used[8]{};
        for (int i = 0; i < 8; ++i) {
            if (off(h[i][0], h[i][1], h[i][2]) < len - tol) return false;
            if (used[i]) continue;
            int o = -1;
            for (int k = i + 1; k < 8 && o < 0; ++k)
                if (!used[k] && off(h[i][0] + h[k][0], h[i][1] + h[k][1], h[i][2] + h[k][2]) <= tol) o = k;
            if (o < 0 || nd >= 4) return false;
            used[i] = used[o] = true;
            dg[nd++]          = i;
        }
        if (nd != 4) return false;
        for (int s = 0; s < 8; ++s) {
            const float a = (s & 1) ? -1.f : 1.f, b = (s & 2) ? -1.f : 1.f, d = (s & 4) ? -1.f : 1.f;
            float       q[3];
            for (int j = 0; j < 3; ++j) q[j] = h[dg[0]][j] - (a * h[dg[1]][j] + b * h[dg[2]][j] + d * h[dg[3]][j]);
            if (off(q[0], q[1], q[2]) <= tol) return true;
        }
        return false;
    }

    struct Stops { float lo[3]; float hi[3]; };
    inline void StopsOf(const Window& a_w, Stops& a_s) {
        for (int i = 0; i < 3; ++i) { a_s.lo[i] = -a_w.lo[i]; a_s.hi[i] = a_w.hi[i]; }
    }

    inline void HeldWant(const Stops& a_base, bool a_obj, float a_share, Stops& a_out) {
        const float s = a_obj ? HeldShareOf(a_share) : 1.f;
        for (int i = 0; i < 3; ++i) { a_out.lo[i] = a_base.lo[i] * s; a_out.hi[i] = a_base.hi[i] * s; }
    }

    inline void StopsLive(const Window& a_w, const Stops& a_want, const Stops& a_prev, const float a_off[3], Stops& a_out) {
        for (int i = 0; i < 3; ++i) {
            const float d = Along(a_w, i, a_off);
            a_out.hi[i] = BackLimitLive(a_want.hi[i], a_prev.hi[i], d);
            a_out.lo[i] = BackLimitLive(a_want.lo[i], a_prev.lo[i], -d);
        }
    }

    inline Window WithStops(const Window& a_w, const Stops& a_s) {
        Window w = a_w;
        for (int i = 0; i < 3; ++i) { w.lo[i] = -a_s.lo[i]; w.hi[i] = a_s.hi[i]; }
        return w;
    }

    LIPRULE_INLINE constexpr int LipPagePair(std::uint32_t a_wordA, std::uint32_t a_wordB, bool a_live) {
        if (!a_live || ((a_wordA | a_wordB) & 0x4000u)) return 2;
        if (SlotOfWord(a_wordA) != SlotOfWord(a_wordB)) return 2;
        const int ba = BodyOfWord(a_wordA), bb = BodyOfWord(a_wordB);
        return ((ba < kLips && bb == kShaftBody) || (bb < kLips && ba == kShaftBody)) ? 1 : 2;
    }

    LIPRULE_INLINE constexpr int DecideB101(bool a_any, const SlotState* a_slots, const Global& a_g, const bool* a_live, std::uint32_t a_wordA, std::uint32_t a_wordB,
                                            bool a_levelTwo) {
        if (!a_any) return 0;
        const bool la = IsLipWord(a_wordA), lb = IsLipWord(a_wordB);
        if (!la && !lb) return 0;
        if (la && lb) return LipPagePair(a_wordA, a_wordB, a_live[SlotOfWord(a_wordA)]);
        return Decide(a_any, a_slots, a_g, a_wordA, a_wordB, a_levelTwo);
    }

    inline bool ShaftKeyOn(float a_key) { return (std::isfinite(a_key) ? a_key : 1.f) >= 0.5f; }

    constexpr float kShaftJumpU = 30.f;

    inline bool Key1On(float a_key) { return !std::isfinite(a_key) || a_key >= 0.5f; }

    constexpr int kFingerBody0 = kShaftBody + 1, kFingerCopies = 4, kBonesPerFinger = 3, kCopyCapsMax = 9;
    static_assert(kFingerBody0 + kFingerCopies <= 32, "his finger copies stay inside her slot's 32 groups");
    static_assert(kFingerBody0 == kShaftBody + 1 && kFingerCopies == 4, "PartnerOf (above) names exactly these four bodies his finger");
    constexpr int           CopyHand(int a_c) { return a_c & 1; }
    constexpr int           CopySet(int a_c) { return a_c >> 1; }
    constexpr int           CopyCaps(int a_c) { return CopySet(a_c) == 0 ? kBonesPerFinger : 3 * kBonesPerFinger; }
    constexpr std::uint32_t kAllLips = (1u << kLips) - 1u;

    LIPRULE_INLINE constexpr int FingerCopyOfPair(std::uint32_t a_a, std::uint32_t a_b) {
        const int ca = BodyOfWord(a_a) - kFingerBody0, cb = BodyOfWord(a_b) - kFingerBody0;
        if (ca >= 0 && ca < kFingerCopies) return ca;
        return (cb >= 0 && cb < kFingerCopies) ? cb : -1;
    }

    LIPRULE_INLINE constexpr int FingerPair(std::uint32_t a_a, std::uint32_t a_b, std::uint32_t a_mask) {
        if ((a_a | a_b) & 0x4000u) return 2;
        if (SlotOfWord(a_a) != SlotOfWord(a_b)) return 2;
        const int ba = BodyOfWord(a_a), bb = BodyOfWord(a_b), k = ba < bb ? ba : bb;
        return (k < kLips && ((a_mask >> k) & 1u)) ? 1 : 2;
    }

    LIPRULE_INLINE constexpr int DecideB114(bool a_any, const SlotState* a_slots, const Global& a_g, const bool* a_live, const std::uint32_t (*a_masks)[kFingerCopies], std::uint32_t a_wordA,
                                            std::uint32_t a_wordB, bool a_levelTwo) {
        if (a_any && IsLipWord(a_wordA) && IsLipWord(a_wordB)) {
            const int c = FingerCopyOfPair(a_wordA, a_wordB);
            if (c >= 0) return FingerPair(a_wordA, a_wordB, a_masks[SlotOfWord(a_wordA)][c]);
        }
        return DecideB101(a_any, a_slots, a_g, a_live, a_wordA, a_wordB, a_levelTwo);
    }

    struct FingerSize { float base, mid, tip, reachM, reachF; };
    constexpr FingerSize kFingerSize[4] = { { 0.80f, 0.71f, 0.71f, 1.45f, 1.68f },
                                            { 0.78f, 0.70f, 0.70f, 1.35f, 1.59f },
                                            { 0.76f, 0.65f, 0.65f, 1.08f, 1.31f },
                                            { 0.69f, 0.62f, 0.62f, 1.20f, 1.47f } };

    constexpr float kStraightCos = 0.99027f, kBentCos = 0.90631f, kSlideMax = 0.95f;
    inline void FingerCapsules(const float a_j[3][3], const float a_z[3], const FingerSize& a_f, float a_scale, bool a_female, float (*a_a)[3], float (*a_b)[3], float* a_r) {
        const float s = (std::isfinite(a_scale) && a_scale > 0.f) ? a_scale : 1.f;
        const float d[3] = { a_j[2][0] - a_j[1][0], a_j[2][1] - a_j[1][1], a_j[2][2] - a_j[1][2] }, l = Len3(d);
        a_r[0] = a_f.tip * s;
        a_r[1] = a_f.mid * s;
        a_r[2] = a_f.base * s;
        float e = (a_female ? a_f.reachF : a_f.reachM) * l - a_r[0];
        if (!(e > 0.f)) e = 0.f;
        float w = l > 1e-6f ? ((d[0] * a_z[0] + d[1] * a_z[1] + d[2] * a_z[2]) / l - kBentCos) / (kStraightCos - kBentCos) : 0.f;
        w       = !(w > 0.f) ? 0.f : (w > kSlideMax ? kSlideMax : w);
        for (int j = 0; j < 3; ++j) {
            const float q = a_j[2][j] - d[j] * w;
            a_a[0][j] = q;
            a_b[0][j] = a_j[2][j] + a_z[j] * e;
            a_a[1][j] = a_j[1][j];
            a_b[1][j] = q;
            a_a[2][j] = a_j[0][j];
            a_b[2][j] = a_j[1][j];
        }
    }

    inline float CapGap(const float a_p1[3], const float a_q1[3], float a_r1, const float a_p2[3], const float a_q2[3], float a_r2) {
        float d1[3], d2[3], r[3];
        for (int j = 0; j < 3; ++j) { d1[j] = a_q1[j] - a_p1[j]; d2[j] = a_q2[j] - a_p2[j]; r[j] = a_p1[j] - a_p2[j]; }
        const float a = d1[0] * d1[0] + d1[1] * d1[1] + d1[2] * d1[2], e = d2[0] * d2[0] + d2[1] * d2[1] + d2[2] * d2[2], f = d2[0] * r[0] + d2[1] * r[1] + d2[2] * r[2];
        const auto  cl = [](float x) { return x < 0.f ? 0.f : (x > 1.f ? 1.f : x); };
        float       s = 0.f, t = 0.f;
        if (a <= 1e-9f) t = e <= 1e-9f ? 0.f : cl(f / e);
        else {
            const float c = d1[0] * r[0] + d1[1] * r[1] + d1[2] * r[2];
            if (e <= 1e-9f) s = cl(-c / a);
            else {
                const float b = d1[0] * d2[0] + d1[1] * d2[1] + d1[2] * d2[2], den = a * e - b * b;
                s = den > 1e-9f ? cl((b * f - c * e) / den) : 0.f;
                t = (b * s + f) / e;
                if (t < 0.f) { t = 0.f; s = cl(-c / a); }
                else if (t > 1.f) { t = 1.f; s = cl((b - c) / a); }
            }
        }
        const float o[3] = { a_p1[0] + d1[0] * s - a_p2[0] - d2[0] * t, a_p1[1] + d1[1] * s - a_p2[1] - d2[1] * t, a_p1[2] + d1[2] * s - a_p2[2] - d2[2] * t };
        return Len3(o) - a_r1 - a_r2;
    }

    constexpr float kFingerClearU = 0.05f;
    constexpr float kFingerNearU  = 40.f;
    constexpr float kFingerSameU  = 0.01f;
    inline std::uint32_t OutsideMask(std::uint32_t a_prev, const float (*a_a)[3], const float (*a_b)[3], const float* a_r, int a_n, const float a_la[kLips][3], const float a_lb[kLips][3],
                                     const float a_lr[kLips]) {
        std::uint32_t m = a_prev & kAllLips;
        for (int k = 0; k < kLips; ++k) {
            if ((m >> k) & 1u) continue;
            bool out = true;
            for (int i = 0; i < a_n && out; ++i) out = CapGap(a_a[i], a_b[i], a_r[i], a_la[k], a_lb[k], a_lr[k]) > kFingerClearU;
            if (out) m |= 1u << k;
        }
        return m;
    }

    inline void QuatMulR(const float a[4], const float b[4], float o[4]) {
        o[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
        o[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
        o[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
        o[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
    }
    inline void StepAhead(const float a_P1[3], const float a_q1[4], const float a_P0[3], const float a_q0[4], float a_rt, float a_P[3], float a_q[4]) {
        const float rt = (std::isfinite(a_rt) && a_rt > 0.f) ? a_rt : 1.f;
        for (int j = 0; j < 3; ++j) a_P[j] = a_P1[j] + (a_P1[j] - a_P0[j]) * rt;
        for (int j = 0; j < 4; ++j) a_q[j] = a_q1[j];
        const float inv[4] = { -a_q0[0], -a_q0[1], -a_q0[2], a_q0[3] };
        float       d[4];
        QuatMulR(a_q1, inv, d);
        const float sg = d[3] < 0.f ? -1.f : 1.f, v[3] = { d[0] * sg, d[1] * sg, d[2] * sg }, n = Len3(v);
        if (!(n > 1e-7f)) return;
        const float half = std::atan2(n, d[3] * sg) * rt, k = std::sin(half) / n, qd[4] = { v[0] * k, v[1] * k, v[2] * k, std::cos(half) };
        QuatMulR(qd, a_q1, a_q);
    }

    inline int RideMode(float a_key) { return !std::isfinite(a_key) ? 1 : (a_key >= 1.5f ? 2 : (a_key >= 0.5f ? 1 : 0)); }
    constexpr bool RideNow(int a_mode, bool a_known, float a_ask, float a_match, bool a_finger) { return a_mode == 2 || (a_mode == 1 && (!a_known || !a_finger || a_ask > a_match)); }

    constexpr bool LowerMaker(bool a_was, const int a_part[kLips]) {
        bool finger = false, other = false;
        for (int k = 6; k < kLips; ++k) {
            finger = finger || a_part[k] == kPFinger;
            other  = other || (a_part[k] != kPFinger && a_part[k] != kPNone);
        }
        return other ? false : (finger ? true : a_was);
    }

    inline void NoKick(const float a_V[3], const float a_VSlast[3], const float a_e[3], float a_o[3]) {
        const float l = Len3(a_e);
        if (!(l > 1e-7f)) {
            for (int j = 0; j < 3; ++j) a_o[j] = a_V[j];
            return;
        }
        float u = 0.f;
        for (int j = 0; j < 3; ++j) u += (a_V[j] - a_VSlast[j]) * a_e[j] / l;
        const float keep = u < 0.f ? u : 0.f;
        for (int j = 0; j < 3; ++j) a_o[j] = a_VSlast[j] + keep * a_e[j] / l;
    }

    LIPRULE_INLINE constexpr bool PartnerCounts(bool a_real, std::uint32_t a_bits) { return !a_real || (a_bits & (kTouchOverlap | kTouchImpulse)) != 0u; }

    constexpr float kBounceU = 0.10f, kJumpU = 0.25f;
    struct BounceTrack {
        int   dir{ 0 }, n{ 0 };
        float leg{ 0.f }, h1[3]{}, h2[3]{};
        bool  t1{ false }, t2{ false };
    };
    inline void BounceStep(BounceTrack& a_t, const float a_p[3], bool a_touch, int& a_bounces, int& a_jumps) {
        if (a_t.n == 0) a_t.leg = a_p[2];
        else {
            const float z = a_p[2];
            if (a_t.dir >= 0) {
                if (z > a_t.leg) a_t.leg = z;
                else if (a_t.leg - z > kBounceU) { if (a_t.dir > 0) ++a_bounces; a_t.dir = -1; a_t.leg = z; }
            }
            if (a_t.dir <= 0) {
                if (z < a_t.leg) a_t.leg = z;
                else if (z - a_t.leg > kBounceU) { if (a_t.dir < 0) ++a_bounces; a_t.dir = 1; a_t.leg = z; }
            }
        }
        if (a_t.n >= 2 && (a_touch || a_t.t1 || a_t.t2)) {
            const float d[3] = { a_t.h2[0] - 2.f * a_t.h1[0] + a_p[0], a_t.h2[1] - 2.f * a_t.h1[1] + a_p[1], a_t.h2[2] - 2.f * a_t.h1[2] + a_p[2] };
            if (Len3(d) > kJumpU) ++a_jumps;
        }
        for (int j = 0; j < 3; ++j) { a_t.h2[j] = a_t.h1[j]; a_t.h1[j] = a_p[j]; }
        a_t.t2 = a_t.t1;
        a_t.t1 = a_touch;
        if (a_t.n < 2) ++a_t.n;
    }

    inline int StepsOf(float a_dt, float a_hz, float a_max) {
        const int hi = a_max >= 1.f ? static_cast<int>(a_max + 0.5f) : 1, n = static_cast<int>(std::ceil(a_dt * (a_hz > 1.f ? a_hz : 1.f) - 1e-3f));
        return n < 1 ? 1 : (n > hi ? hi : n);
    }
}
