// CanalEndVeto.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstdint>

#if defined(_MSC_VER)
#    define CANALEND_INLINE __forceinline
#else
#    define CANALEND_INLINE inline
#endif

namespace CanalEndVeto {

    inline int  ModeOf(float a_v) { return !std::isfinite(a_v) ? 1 : (a_v < 0.5f ? 0 : (a_v < 1.5f ? 1 : (a_v < 2.5f ? 2 : 3))); }

    inline bool ReachKeyOn(float a_v) { return !std::isfinite(a_v) || a_v >= 0.5f; }
    inline float ReachU(bool a_real, float a_guideReachU, float a_lenSumU, float a_tipLenU) {
        const float l = a_real && std::isfinite(a_tipLenU) && a_tipLenU > 0.f ? a_tipLenU : a_lenSumU;
        return a_guideReachU < l ? l : a_guideReachU;
    }

    constexpr int kTipChild = 5, kGlansChild = 4;
    constexpr int kFive = 5;
    constexpr std::uint32_t RodMask(int a_mode) { return a_mode == kFive ? 0x3Fu : (a_mode <= 0 ? 0u : (a_mode == 1 ? (1u << kTipChild) : ((1u << kTipChild) | (1u << kGlansChild)))); }

    enum Hers : int { kRoofInnerR = 0, kRoofInnerL = 1, kWaist = 2, kRoofOuterR = 3, kRoofOuterL = 4, kBellyCom = 5, kBellySpineR = 6, kBellySpineL = 7, kHers = 8 };
    constexpr int HersCount(int a_mode) { return a_mode == kFive ? 5 : (a_mode <= 0 ? 0 : (a_mode < 3 ? 3 : static_cast<int>(kHers))); }

    inline bool  FiveOn(float a_v) { return !std::isfinite(a_v) || a_v >= 0.5f; }

    inline float DeepOf(float a_v) { return !std::isfinite(a_v) ? 0.5f : (a_v < 0.f ? 0.f : (a_v > 1.f ? 1.f : a_v)); }

    inline bool  DeepNow(int a_mode, bool a_armed, float a_inTipU, float a_lenU, float a_share) { return a_mode != kFive || a_armed || a_inTipU >= a_share * a_lenU; }

    enum Verdict : int { kNotOurs = 0, kPass = 1, kBackOn = 2 };

    struct Pairs { std::uint64_t com{ 0 }; std::uint32_t spine{ 0 }, rod{ 0 }; };
    CANALEND_INLINE constexpr bool Has(const Pairs& a_p, std::uintptr_t a_com, std::uintptr_t a_spine, std::uintptr_t a_other, std::uint32_t a_mine, std::uint32_t a_hers) {
        if (a_mine > 31u || ((a_p.rod >> a_mine) & 1u) == 0u) return false;
        return (a_other == a_com && a_hers < 64u && ((a_p.com >> a_hers) & 1ull) != 0ull) || (a_other == a_spine && a_hers < 32u && ((a_p.spine >> a_hers) & 1u) != 0u);
    }

    CANALEND_INLINE constexpr int Decide(const Pairs& a_now, const Pairs& a_ever, std::uintptr_t a_com, std::uintptr_t a_spine, std::uintptr_t a_other, std::uint32_t a_mine,
                                         std::uint32_t a_hers) {
        if (a_other == 0u) return kNotOurs;
        if (Has(a_now, a_com, a_spine, a_other, a_mine, a_hers)) return kPass;
        return Has(a_ever, a_com, a_spine, a_other, a_mine, a_hers) ? kBackOn : kNotOurs;
    }

    struct Line { float inBase{ 0.f }, inTip{ 0.f }, offBase[2]{}, offTip[2]{}; };

    inline float CrossU(const Line& a_l) {
        const float v[6] = { a_l.inBase, a_l.inTip, a_l.offBase[0], a_l.offBase[1], a_l.offTip[0], a_l.offTip[1] };
        for (float x : v)
            if (!std::isfinite(x)) return -1.f;
        float o[2] = { a_l.offTip[0], a_l.offTip[1] };
        if (a_l.inTip > 0.f) {
            if (!(a_l.inBase < 0.f)) return -1.f;
            const float t = -a_l.inBase / (a_l.inTip - a_l.inBase);
            for (int k = 0; k < 2; ++k) o[k] = a_l.offBase[k] + t * (a_l.offTip[k] - a_l.offBase[k]);
        }
        return std::sqrt(o[0] * o[0] + o[1] * o[1]);
    }
    constexpr float kStayInU = -0.5f;
    constexpr float kStayWall = 2.f;
    inline bool ArmNow(bool a_inside, float a_crossU, float a_wallU) { return a_inside && a_crossU >= 0.f && a_crossU <= a_wallU; }
    inline bool StayNow(float a_inTipU, float a_crossU, float a_wallU) { return a_inTipU >= kStayInU && a_crossU >= 0.f && a_crossU <= kStayWall * a_wallU; }
}
