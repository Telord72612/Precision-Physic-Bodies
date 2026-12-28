// AgeGuard.h - the question every adult feature asks first
#pragma once

#include <atomic>
#include <cstdint>

#if defined(_MSC_VER)
#    define AGEGUARD_INLINE __forceinline
#else
#    define AGEGUARD_INLINE inline
#endif

namespace AgeGuard {
    enum Class : std::uint8_t { kUnknown = 0, kAdult = 1, kNever = 2 };

    inline std::atomic<std::uint8_t>  g_class[65536]{};
    inline std::atomic<std::uint32_t> g_ask[16]{};
    inline std::atomic<bool>          g_askFull{ false };
    inline std::atomic<std::uint32_t> g_gen{ 0 };
    inline std::atomic<std::uint32_t> g_hisPart{ 9 };
    inline std::atomic<bool>          g_around{ true };
    inline std::atomic<std::uint32_t> g_no{ 0 };
    inline std::atomic<std::uint32_t> g_noOwner{ 0 };

    constexpr bool IsActorWord(std::uint32_t a_w) {
        const std::uint32_t layer = a_w & 0x7Fu;
        if (layer == 8u || layer == 30u || layer == 32u || layer == 33u) return true;
        if (layer != 56u) return false;
        constexpr std::uint32_t kParts = (7u << 11) | (31u << 18) | (1u << 28) | (1u << 30);
        return ((kParts >> ((a_w >> 8) & 0x1Fu)) & 1u) != 0u;
    }

    constexpr bool Refused(std::uint32_t a_other, std::uint8_t a_class) {
        return IsActorWord(a_other) ? a_class != kAdult : ((a_other & 0x7Fu) != 56u && a_class == kNever);
    }

    AGEGUARD_INLINE void Ask(std::uint32_t a_group) {
        for (auto& s : g_ask) {
            std::uint32_t v = s.load(std::memory_order_relaxed);
            if (v == 0u && s.compare_exchange_strong(v, a_group, std::memory_order_relaxed)) return;
            if (v == a_group) return;
        }
        g_askFull.store(true, std::memory_order_relaxed);
    }
    AGEGUARD_INLINE bool Refuse(std::uint32_t a_other) {
        const std::uint32_t g = a_other >> 16;
        const std::uint8_t  c = g_class[g].load(std::memory_order_relaxed);
        if (!Refused(a_other, c)) return false;
        if (c == kUnknown && g != 0u) Ask(g);
        g_no.fetch_add(1, std::memory_order_relaxed);
        if (c == kUnknown) g_noOwner.fetch_add(1, std::memory_order_relaxed);
        return true;
    }

    inline std::atomic<bool>          g_you{ false };
    inline std::atomic<std::uint32_t> g_headPart{ 10 };
    inline std::atomic<std::uint32_t> g_genHer{ 0 };

    constexpr std::uint32_t kHerAsk = 0x10000u;
    constexpr bool IsYourPart(std::uint32_t a_w, std::uint32_t a_genital, std::uint32_t a_head) {
        if ((a_w & 0x7Fu) != 56u) return false;
        const std::uint32_t p = (a_w >> 8) & 0x1Fu;
        return (p >= 2u && p <= 6u) || (p != 0u && (p == a_genital || p == a_head));
    }

    AGEGUARD_INLINE bool HerNever(std::uint32_t a_other, std::uint32_t a_owner) {
        const std::uint32_t g    = a_other >> 16;
        const std::uint8_t  c    = g_class[g].load(std::memory_order_relaxed);
        const bool          your = IsYourPart(a_other, g_hisPart.load(std::memory_order_relaxed), g_headPart.load(std::memory_order_relaxed));
        const bool          own  = g != 0u && g == a_owner;
        if (your ? g_you.load(std::memory_order_relaxed) : own ? c != kNever : !Refused(a_other, c)) return false;
        if (!your && !own && c == kUnknown && g != 0u) Ask(g | kHerAsk);
        g_no.fetch_add(1, std::memory_order_relaxed);
        if (!your && c == kUnknown) g_noOwner.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    constexpr bool IsHis(std::uint32_t a_w, std::uint32_t a_part) { return (a_w & 0x7Fu) == 56u && a_part != 0u && ((a_w >> 8) & 0x1Fu) == a_part; }

    AGEGUARD_INLINE bool HisNever(std::uint32_t a_a, std::uint32_t a_b) {
        const std::uint32_t p = g_hisPart.load(std::memory_order_relaxed);
        const bool          a = IsHis(a_a, p), b = IsHis(a_b, p);
        if (a == b) return false;
        return Refuse(a ? a_b : a_a);
    }

    struct Book {
        std::uint16_t adult[65536]{}, never[65536]{};
        std::uint8_t  asked[65536]{};
        std::uint8_t  askedHer[65536]{};
        void          Bump() { g_gen.fetch_add(1, std::memory_order_release); }
        void          BumpHer() { g_genHer.fetch_add(1, std::memory_order_release); }
        void          Show(std::uint32_t g) {
            const std::uint8_t now = never[g] ? kNever : adult[g] ? kAdult : kUnknown, was = g_class[g].load(std::memory_order_relaxed);
            if (now == was || g == 0u) return;
            g_class[g].store(now, std::memory_order_relaxed);

            if (now == kAdult ? (asked[g] != 0u || was == kNever) : now == kNever) Bump();

            if (now == kAdult ? (askedHer[g] != 0u || was == kNever) : (now == kNever && was == kAdult)) BumpHer();
            if (now == kAdult) asked[g] = askedHer[g] = 0;
        }
        void Take(std::uint32_t g, std::uint8_t a_as, int a_d) {
            if (g == 0u || a_as == kUnknown) return;
            auto& n = a_as == kAdult ? adult[g] : never[g];
            if (a_d > 0) ++n;
            else if (n) --n;
            Show(g);
        }
        void Asked(std::uint32_t g, bool a_her) {
            if (g_class[g].load(std::memory_order_relaxed) == kAdult) a_her ? BumpHer() : Bump();
            else (a_her ? askedHer : asked)[g] = 1;
        }
        void Clear() {
            for (std::uint32_t g = 0; g < 65536u; ++g) {
                adult[g] = never[g] = 0;
                asked[g] = askedHer[g] = 0;
                g_class[g].store(kUnknown, std::memory_order_relaxed);
            }
            for (auto& s : g_ask) s.store(0u, std::memory_order_relaxed);
            g_askFull.store(false, std::memory_order_relaxed);
            g_around.store(true, std::memory_order_relaxed);
            g_you.store(false, std::memory_order_relaxed);
            Bump();
            BumpHer();
        }
    };

    constexpr float kDropBodyU = 80.f;

    constexpr float kFluidReachU = 350.f;
    inline float DropReach(float) { return kFluidReachU; }
    inline bool DropNear(const float a_p[3], const float a_feet[3], float a_reachU) {
        const float lo = a_feet[2] - 20.f, hi = a_feet[2] + 150.f;
        const float z  = a_p[2] < lo ? lo - a_p[2] : (a_p[2] > hi ? a_p[2] - hi : 0.f);
        const float x = a_p[0] - a_feet[0], y = a_p[1] - a_feet[1];
        return !(x * x + y * y + z * z > a_reachU * a_reachU);
    }
}
