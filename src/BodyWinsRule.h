// BodyWinsRule.h - rules and helpers without a Havok body of their own
#pragma once

#include "EntryRule.h"

#include <cstdint>

namespace BodyWinsRule {
#if defined(_MSC_VER)
#    define PPB_BW_INLINE __forceinline
#else
#    define PPB_BW_INLINE inline
#endif

    PPB_BW_INLINE std::int32_t BwQ14(std::uint32_t a_b) {
        const std::uint32_t e = (a_b >> 23) & 0xFFu;
        if (e >= 128u) return EntryRule::kBad;
        if (e < 113u) return 0;
        const std::int32_t m = static_cast<std::int32_t>(((a_b & 0x7FFFFFu) | 0x800000u) >> (136u - e));
        return (a_b & EntryRule::kSign) ? -m : m;
    }
    PPB_BW_INLINE std::int64_t BwDot(const EntryRule::N3& a_a, const EntryRule::N3& a_b) {
        return static_cast<std::int64_t>(a_a.x) * a_b.x + static_cast<std::int64_t>(a_a.y) * a_b.y + static_cast<std::int64_t>(a_a.z) * a_b.z;
    }
    PPB_BW_INLINE EntryRule::N3 BwUnpack(std::uint64_t a_p) {
        return EntryRule::N3{ static_cast<std::int16_t>(static_cast<std::uint16_t>(a_p & 0xFFFFu)), static_cast<std::int16_t>(static_cast<std::uint16_t>((a_p >> 16) & 0xFFFFu)),
                              static_cast<std::int16_t>(static_cast<std::uint16_t>((a_p >> 32) & 0xFFFFu)) };
    }
    PPB_BW_INLINE bool BwNormal(const std::uint32_t a_nd[4], std::uint32_t a_ri, EntryRule::N3& a_out) {
        const std::uint32_t s = a_ri == 0 ? EntryRule::kSign : 0u;
        const std::int32_t  x = BwQ14(a_nd[0] ^ s), y = BwQ14(a_nd[1] ^ s), z = BwQ14(a_nd[2] ^ s);
        if (x == EntryRule::kBad || y == EntryRule::kBad || z == EntryRule::kBad) return false;
        const EntryRule::N3 n{ x, y, z };
        const std::int64_t  l2 = BwDot(n, n);
        if (l2 < EntryRule::kLen2Lo || l2 > EntryRule::kLen2Hi) return false;
        a_out = n;
        return true;
    }

    PPB_BW_INLINE bool PackUnit(const std::uint32_t a_bits[3], std::uint64_t& a_out) {
        a_out = 0;
        const std::int32_t x = BwQ14(a_bits[0]), y = BwQ14(a_bits[1]), z = BwQ14(a_bits[2]);
        if (x == EntryRule::kBad || y == EntryRule::kBad || z == EntryRule::kBad) return false;
        const EntryRule::N3 n{ x, y, z };
        const std::int64_t  l2 = BwDot(n, n);
        if (l2 < EntryRule::kLen2Lo || l2 > EntryRule::kLen2Hi) return false;
        a_out = EntryRule::Pack(n) | EntryRule::kOk;
        return true;
    }

    PPB_BW_INLINE std::uint8_t Want(std::uint64_t a_body, std::uint8_t a_code, const std::uint32_t a_nd[4], std::uint32_t a_ri) {
        if (!(a_body & EntryRule::kOk)) return 0;
        EntryRule::N3 m;
        if (!BwNormal(a_nd, a_ri, m)) return 0;
        if (!(BwDot(m, BwUnpack(a_body)) < 0)) return 0;
        return a_code ? a_code : std::uint8_t{ 1 };
    }

    PPB_BW_INLINE std::uint8_t Merge(std::uint8_t a_p1, std::uint8_t a_bw) {
        return !a_bw ? a_p1 : (!a_p1 ? a_bw : (a_bw < a_p1 ? a_bw : a_p1));
    }
#undef PPB_BW_INLINE
}
