// MassCapRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <atomic>
#include <cstdint>

namespace PpbBreast::MassCap {

    constexpr int           kMaxBreasts = 32;

    constexpr int           kButtBase   = 32;
    constexpr int           kMaxMass    = 64;
    constexpr std::uint32_t kBits       = 9;
    constexpr std::uint32_t kSlots      = 1u << kBits;
    constexpr int           kMaxEntries = 256;

    constexpr std::uint32_t kKindMass   = 1u;
    constexpr std::uint32_t kKindHand   = 2u;
    constexpr std::uint32_t kFingerBit  = 1u << 16;

    constexpr std::uint32_t kTouchR     = 1u, kTouchL = 2u, kTouchAny = 4u, kTouchBoth = 3u;

    struct Tab {
        std::uintptr_t key[kSlots];
        std::uint32_t  val[kSlots];

        void*          world[kMaxMass];
        float          pinchN[kMaxMass];
        float          fingerN[kMaxMass];
        std::uint8_t   pinchCode[kMaxMass];
        std::uint8_t   fingerCode[kMaxMass];
        std::uint32_t  pinchOverBits[kMaxMass];
        std::uint32_t  fingerOverBits[kMaxMass];
        float          dtSub[kMaxMass];
        float          pinchImp[kMaxMass];
        float          fingerImp[kMaxMass];
        std::uint64_t  live;
        int            n;
    };

    [[nodiscard]] inline std::uint32_t Slot(std::uintptr_t a_p) {
        return static_cast<std::uint32_t>((static_cast<std::uint64_t>(a_p >> 4) * 0x9E3779B97F4A7C15ull) >> (64u - kBits));
    }
    [[nodiscard]] inline std::uint32_t Find(const Tab& a_t, const void* a_hk) {
        const std::uintptr_t p = reinterpret_cast<std::uintptr_t>(a_hk);
        if (!p) return 0;
        for (std::uint32_t i = Slot(p), n = 0; n < kSlots; i = (i + 1) & (kSlots - 1), ++n) {
            const std::uintptr_t k = a_t.key[i];
            if (k == p) return a_t.val[i];
            if (k == 0) return 0;
        }
        return 0;
    }
    [[nodiscard]] inline std::uint32_t KindOf(std::uint32_t a_v) { return a_v & 3u; }
    [[nodiscard]] inline std::uint32_t IdxOf(std::uint32_t a_v) { return (a_v >> 8) & 0xFFu; }

    [[nodiscard]] inline std::uint32_t TouchBits(std::uint32_t a_other) {
        return kTouchAny | (KindOf(a_other) == kKindHand ? (IdxOf(a_other) == 0 ? kTouchR : kTouchL) : 0u);
    }

    [[nodiscard]] inline std::uint8_t CapWant(std::uint32_t a_other, std::uint32_t a_prevBits, std::uint8_t a_pinch, std::uint8_t a_finger) {
        if (KindOf(a_other) != kKindHand) return 0;
        const std::uint8_t p = (a_prevBits & kTouchBoth) == kTouchBoth ? a_pinch : std::uint8_t{ 0 };
        const std::uint8_t f = (a_other & kFingerBit) ? a_finger : std::uint8_t{ 0 };
        if (!p) return f;
        if (!f) return p;
        return p < f ? p : f;
    }

    [[nodiscard]] inline bool OverBits(std::uint32_t a_impBits, std::uint32_t a_overBits) {
        return a_overBits != 0 && (a_impBits & 0x80000000u) == 0 && a_impBits > a_overBits;
    }

    inline Tab                        g_buf[2]{};
    inline int                        g_cur = -1;
    inline std::atomic<const Tab*>    g_tab{ nullptr };
    inline std::atomic<std::uint32_t> g_touchNow[kMaxMass]{};
    inline std::atomic<std::uint32_t> g_touchPrev[kMaxMass]{};

    inline Tab                        g_bufButt[2]{};
    inline int                        g_curButt = -1;
    inline std::atomic<const Tab*>    g_tabButt{ nullptr };
    struct Count {
        std::atomic<std::uint64_t> pts{ 0 }, handPts{ 0 }, capped{ 0 }, recapped{ 0 }, released{ 0 }, toi{ 0 }, otherEv{ 0 };
        std::atomic<std::uint64_t> pinchPts{ 0 }, fingerPts{ 0 }, ratioN{ 0 }, ratioOver{ 0 };
        std::atomic<std::uint32_t> impMaxBits[2]{};
    };
    inline Count g_cnt[kMaxMass]{};

    inline std::atomic<int> g_onceSt{ 0 };
    struct OnceRec {
        std::uintptr_t props{ 0 }, mass{ 0 }, other{ 0 };
        std::uint32_t  b{ 0 }, otherVal{ 0 }, prevBits{ 0 }, impBits2{ 0 };
        std::uint8_t   code{ 0 }, flagsWas{ 0 }, flagsNow{ 0 }, type{ 0 }, have2{ 0 }, type2{ 0 };
    };
    inline OnceRec g_once{};

    template <class Rec, class List>
    Rec* PickHostWorld(const List& a_worlds, const void* a_world) {
        if (!a_world) return nullptr;
        Rec* any = nullptr;
        for (const auto& up : a_worlds) {
            Rec* const r = up.get();
            if (!r || r->dead || r->world != a_world) continue;
            if (r->pcw || r->hold) return r;
            if (!any) any = r;
        }
        return any;
    }

}
