// RmTag.h - rules and helpers without a Havok body of their own
#pragma once

#include <excpt.h>

#include <cstdint>
#include <cstring>

namespace RmTag {

    inline constexpr int kMaxTags = 32;
    enum class Say : int { kNone = 0, kFollows, kNever, kOnTop };
    constexpr const char* SayText(Say a_s) {
        return a_s == Say::kFollows ? "FOLLOWS" : a_s == Say::kNever ? "NEVER FOLLOWS" : a_s == Say::kOnTop ? "ADDED ON TOP" : "no prediction";
    }

    constexpr std::int32_t Diff32(std::uint64_t a_a, std::uint64_t a_b) { return static_cast<std::int32_t>(static_cast<std::uint32_t>(a_a) - static_cast<std::uint32_t>(a_b)); }
    constexpr bool Before32(std::uint64_t a_a, std::uint64_t a_b) { return Diff32(a_a, a_b) < 0; }
    constexpr bool Before64(std::uint64_t a_a, std::uint64_t a_b) { return a_a < a_b; }
    constexpr bool OrdersAgree(std::uint64_t a_a, std::uint64_t a_b) { return Before32(a_a, a_b) == Before64(a_a, a_b); }

    constexpr bool Finds(const std::uint64_t* a_key, int a_n, std::uint64_t a_want) {
        int lo = 0, hi = a_n - 1;
        while (hi >= lo) {
            const int m = (lo + hi) >> 1;
            if (a_key[m] == a_want) return true;
            if (a_key[m] < a_want) lo = m + 1;
            else hi = m - 1;
        }
        return false;
    }

    struct Tags {
        bool          ok{ false };
        int           n{ 0 };
        int           tri{ -1 }, shape{ -1 };
        int           nShape{ 0 };
        std::uint64_t key[kMaxTags]{};
        const void*   triObj{ nullptr };
    };
    constexpr Say Predict(const Tags& a_t) {
        if (!a_t.ok || a_t.tri < 0 || a_t.shape < 0) return Say::kNone;
        if (!Finds(a_t.key, a_t.n, a_t.key[a_t.tri])) return Say::kNever;
        if (!Finds(a_t.key, a_t.n, a_t.key[a_t.shape])) return Say::kOnTop;
        return Say::kFollows;
    }

    inline bool Plausible(const void* a_p) { const auto a = reinterpret_cast<std::uintptr_t>(a_p); return a >= 0x10000ull && a < 0x00007FFFFFFF0000ull; }

    inline int ReadFilter(unsigned long a_c) { return (a_c == 0xC0000005ul || a_c == 0xC0000006ul || a_c == 0x80000002ul) ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH; }

    inline bool Read(const void* a_shape, Tags& o) {
        __try {
            if (!Plausible(a_shape)) return false;
            const auto* s    = static_cast<const unsigned char*>(a_shape);
            const auto  n    = *reinterpret_cast<const std::uint16_t*>(s + 0x28);
            const auto* list = *reinterpret_cast<const unsigned char* const* const*>(s + 0x20);
            if (n > kMaxTags) return false;
            o.n = n;
            if (n == 0) { o.ok = true; return true; }
            if (!Plausible(list)) return false;
            for (int i = 0; i < n; ++i) {
                const unsigned char* e = list[i];
                if (!Plausible(e)) return false;
                const char* nm = *reinterpret_cast<const char* const*>(e + 0x10);
                if (!Plausible(nm)) return false;
                o.key[i] = reinterpret_cast<std::uint64_t>(nm);
                if (std::strcmp(nm, "BODYTRI") == 0) { if (o.tri < 0) { o.tri = i; o.triObj = e; } }
                else if (std::strcmp(nm, "SHAPEDATA") == 0) { if (o.shape < 0) o.shape = i; ++o.nShape; }
            }
            o.ok = true;
            return true;
        } __except (ReadFilter(GetExceptionCode())) {
            o.ok = false;
            return false;
        }
    }

    enum class Was : int { kNewMesh = 0, kSameValues, kSameShape, kFollowed, kNotMorphed, kOnTop };

    constexpr Was Outcome(bool a_sameMesh, bool a_values, bool a_moved, bool a_agrees) {
        if (!a_sameMesh) return Was::kNewMesh;
        if (!a_values) return Was::kSameValues;
        if (a_agrees) return a_moved ? Was::kFollowed : Was::kSameShape;
        return a_moved ? Was::kOnTop : Was::kNotMorphed;
    }

    constexpr bool Late(Was a_last, bool a_sameMesh, bool a_values, bool a_moved) { return a_last == Was::kNotMorphed && a_sameMesh && !a_values && a_moved; }
    constexpr const char* WasText(Was a_w) {
        return a_w == Was::kNewMesh     ? "new mesh, not a test"
             : a_w == Was::kSameValues  ? "not a test: her RaceMenu values did not change"
             : a_w == Was::kSameShape   ? "not a test: the new values give the same shape at the points read"
             : a_w == Was::kFollowed    ? "FOLLOWED"
             : a_w == Was::kNotMorphed  ? "NOT RE-MORPHED (her live points did not move)"
                                        : "ON TOP (her live points moved, to the wrong place)";
    }
    constexpr bool        IsTest(Was a_w) { return a_w == Was::kFollowed || a_w == Was::kNotMorphed || a_w == Was::kOnTop; }
    constexpr const char* Verdict(Say a_s, Was a_w) {
        if (!IsTest(a_w) || a_s == Say::kNone) return "-";
        const bool held = (a_s == Say::kFollows && a_w == Was::kFollowed) || (a_s == Say::kNever && a_w == Was::kNotMorphed) || (a_s == Say::kOnTop && a_w == Was::kOnTop);
        return held ? "HELD" : "WRONG";
    }

    static_assert(OrdersAgree(0x1D010000000ull, 0x1D020000000ull) && !OrdersAgree(0x1D010000000ull, 0x1D0B0000000ull) && !OrdersAgree(0x1D0B0000000ull, 0x1D010000000ull));
}
