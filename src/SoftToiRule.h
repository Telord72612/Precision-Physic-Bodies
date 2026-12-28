// SoftToiRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cstdint>

namespace SoftToiRule {

    constexpr std::uint32_t kSideBehind  = 1;
    constexpr std::uint32_t kSideFront   = 2;
    constexpr std::uint32_t kSideInside  = 3;
    constexpr std::uint32_t kSideOutside = 4;
    constexpr std::uint8_t  kPairSoft    = 3;

    enum : std::uint32_t { kClsBehind = 0, kClsInside = 1, kClsFront = 2, kClsOutside = 3, kClsNotRead = 4, kClsN = 5 };
    [[nodiscard]] constexpr std::uint32_t Class(std::uint32_t a_side) {
        return a_side == kSideBehind ? kClsBehind : a_side == kSideInside ? kClsInside : a_side == kSideFront ? kClsFront : a_side == kSideOutside ? kClsOutside : kClsNotRead;
    }
    [[nodiscard]] constexpr bool IsExit(std::uint32_t a_cls) { return a_cls == kClsBehind || a_cls == kClsInside; }

    enum : std::uint8_t { kActNone = 0, kActLet = 1, kActWould = 2, kActKeep = 3 };
    [[nodiscard]] constexpr std::uint8_t Act(bool a_toi, std::uint8_t a_set, std::uint8_t a_mode, std::uint8_t a_now, bool a_away, std::uint32_t a_cls) {
        if (!a_toi || a_now != kPairSoft || !a_away) return kActNone;
        if (a_set == 0) return kActKeep;
        if (a_set == 1 && !IsExit(a_cls)) return kActKeep;
        return a_mode == 2 ? kActLet : (a_mode == 1 ? kActWould : kActKeep);
    }

    [[nodiscard]] constexpr bool NeedSide(bool a_toi, std::uint8_t a_set, std::uint8_t a_now, bool a_away) {
        return a_toi && a_set >= 1 && a_now == kPairSoft && a_away;
    }

    [[nodiscard]] constexpr int Setting(float a_v) { return !(a_v == a_v) ? 1 : (a_v > 1.5f ? 2 : (a_v > 0.5f ? 1 : 0)); }
}
