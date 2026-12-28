// EntryRule.h - rules and helpers without a Havok body of their own
#pragma once

#include <cstdint>

namespace EntryRule {

    constexpr std::uint32_t kSideBehind = 1;
    constexpr std::uint32_t kSideFront  = 2;

    constexpr std::uint32_t kSign = 0x80000000u;
    [[nodiscard]] constexpr bool Finite(std::uint32_t a_b) { return ((a_b >> 23) & 0xFFu) != 0xFFu; }

    [[nodiscard]] constexpr bool Neg(std::uint32_t a_b) { return a_b > kSign && a_b <= 0xFF800000u; }

    [[nodiscard]] constexpr std::uint32_t Key(std::uint32_t a_b) { return (a_b & kSign) ? ~a_b : (a_b | kSign); }

    constexpr std::int32_t kBad = -0x7FFFFFFF - 1;
    [[nodiscard]] constexpr std::int32_t Q14(std::uint32_t a_b) {
        const std::uint32_t e = (a_b >> 23) & 0xFFu;
        if (e >= 128u) return kBad;
        if (e < 113u) return 0;
        const std::int32_t m = static_cast<std::int32_t>(((a_b & 0x7FFFFFu) | 0x800000u) >> (136u - e));
        return (a_b & kSign) ? -m : m;
    }

    struct N3 {
        std::int32_t x{ 0 }, y{ 0 }, z{ 0 };
    };
    constexpr std::uint64_t kOk  = std::uint64_t{ 1 } << 48;
    constexpr std::uint64_t kThr = std::uint64_t{ 1 } << 49;
    constexpr std::uint64_t kN48 = (std::uint64_t{ 1 } << 48) - 1;
    [[nodiscard]] constexpr std::uint64_t Pack(N3 a_n) {
        return static_cast<std::uint64_t>(static_cast<std::uint16_t>(a_n.x)) | (static_cast<std::uint64_t>(static_cast<std::uint16_t>(a_n.y)) << 16) |
               (static_cast<std::uint64_t>(static_cast<std::uint16_t>(a_n.z)) << 32);
    }
    [[nodiscard]] constexpr N3 Unpack(std::uint64_t a_p) {
        return N3{ static_cast<std::int16_t>(static_cast<std::uint16_t>(a_p & 0xFFFFu)), static_cast<std::int16_t>(static_cast<std::uint16_t>((a_p >> 16) & 0xFFFFu)),
                   static_cast<std::int16_t>(static_cast<std::uint16_t>((a_p >> 32) & 0xFFFFu)) };
    }
    [[nodiscard]] constexpr std::int64_t Dot(N3 a_a, N3 a_b) {
        return static_cast<std::int64_t>(a_a.x) * a_b.x + static_cast<std::int64_t>(a_a.y) * a_b.y + static_cast<std::int64_t>(a_a.z) * a_b.z;
    }

    constexpr std::int64_t kLen2Lo = (std::int64_t{ 1 } << 28) * 9025 / 10000;
    constexpr std::int64_t kLen2Hi = (std::int64_t{ 1 } << 28) * 11025 / 10000;

    [[nodiscard]] constexpr bool Normal(const std::uint32_t a_nd[4], std::uint32_t a_ri, N3& a_out) {
        const std::uint32_t s = a_ri == 0 ? kSign : 0u;
        const std::int32_t  x = Q14(a_nd[0] ^ s), y = Q14(a_nd[1] ^ s), z = Q14(a_nd[2] ^ s);
        if (x == kBad || y == kBad || z == kBad) return false;
        const N3           n{ x, y, z };
        const std::int64_t l2 = Dot(n, n);
        if (l2 < kLen2Lo || l2 > kLen2Hi) return false;
        a_out = n;
        return true;
    }

    constexpr std::int64_t kOpp = -(std::int64_t{ 1 } << 27);
    [[nodiscard]] constexpr bool Opposes(N3 a_m, std::uint64_t a_face) { return (a_face & kOk) != 0 && Dot(a_m, Unpack(a_face)) < kOpp; }

    [[nodiscard]] constexpr std::uint32_t AddF32(std::uint32_t a_a, std::uint32_t a_b) {
        std::uint32_t ma = a_a & 0x7FFFFFFFu, mb = a_b & 0x7FFFFFFFu;
        if (ma < mb) {
            const std::uint32_t t = a_a; a_a = a_b; a_b = t;
            const std::uint32_t u = ma; ma = mb; mb = u;
        }
        const std::uint32_t sa = a_a >> 31, sb = a_b >> 31;
        std::int32_t        ea = static_cast<std::int32_t>(ma >> 23), eb = static_cast<std::int32_t>(mb >> 23);
        std::uint64_t       fa = ma & 0x7FFFFFu, fb = mb & 0x7FFFFFu;
        if (ea) fa |= 0x800000u; else ea = 1;
        if (eb) fb |= 0x800000u; else eb = 1;
        fa <<= 32;
        fb <<= 32;
        const std::int32_t sh = ea - eb;
        if (sh > 0) {
            if (sh >= 63) fb = fb ? 1u : 0u;
            else {
                const std::uint64_t lost = fb & ((std::uint64_t{ 1 } << sh) - 1u);
                fb = (fb >> sh) | (lost ? 1u : 0u);
            }
        }
        std::uint64_t f = sa == sb ? fa + fb : fa - fb;
        if (f == 0) return sa == sb ? (sa << 31) : 0u;
        std::int32_t e = ea;
        std::int32_t p = 63;
        while (!((f >> p) & 1u)) --p;
        if (p > 55) {
            const std::int32_t  s    = p - 55;
            const std::uint64_t lost = f & ((std::uint64_t{ 1 } << s) - 1u);
            f = (f >> s) | (lost ? 1u : 0u);
            e += s;
        } else if (p < 55) {
            std::int32_t s = 55 - p;
            if (e - s < 1) s = e - 1;
            f <<= s;
            e -= s;
        }
        std::uint64_t       keep = f >> 32;
        const std::uint64_t rem  = f & 0xFFFFFFFFu;
        if (rem > 0x80000000u || (rem == 0x80000000u && (keep & 1u))) {
            ++keep;
            if (keep == 0x1000000u) {
                keep >>= 1;
                ++e;
            }
        }
        if (e >= 255) return (sa << 31) | 0x7F800000u;
        if (!(keep & 0x800000u)) e = 0;
        return (sa << 31) | (static_cast<std::uint32_t>(e) << 23) | static_cast<std::uint32_t>(keep & 0x7FFFFFu);
    }

    [[nodiscard]] constexpr bool RadiusOk(std::uint32_t a_b) { return Finite(a_b) && (a_b & 0x7FFFFFFFu) == a_b; }

    [[nodiscard]] constexpr bool TurnDist(std::uint32_t a_d, std::uint32_t a_rA, std::uint32_t a_rB, std::uint32_t& a_out) {
        if (!Finite(a_d) || !RadiusOk(a_rA) || !RadiusOk(a_rB)) return false;
        const std::uint32_t r = AddF32(a_rA, a_rB);
        if (!Finite(r)) return false;
        const std::uint32_t r2 = AddF32(r, r);
        if (!Finite(r2)) return false;
        const std::uint32_t o = AddF32(a_d ^ kSign, r2 ^ kSign);
        if (!Finite(o)) return false;
        a_out = o;
        return true;
    }

    constexpr std::uint32_t kBin05 = 0x3BEA161Eu;
    constexpr std::uint32_t kBin1  = 0x3C6A161Eu;
    constexpr std::uint32_t kBin2  = 0x3CEA161Eu;
    [[nodiscard]] constexpr std::uint32_t DepthBin(std::uint32_t a_dTurned) {
        if (!(a_dTurned & kSign)) return 0;
        const std::uint32_t m = a_dTurned & 0x7FFFFFFFu;
        return m < kBin05 ? 0u : (m < kBin1 ? 1u : (m < kBin2 ? 2u : 3u));
    }

    struct Mem {
        std::uint64_t face{ 0 };
        std::uint64_t best{ 0 };
        std::uint32_t key{ 0xFFFFFFFFu };
        std::uint8_t  st{ 0 };
    };
    constexpr std::uint8_t kStTurning = 1, kStFront = 2;

    constexpr std::uint32_t kArrDropped = 1, kArrWasTurning = 2;
    [[nodiscard]] constexpr std::uint32_t Arrive(Mem& a_m, std::uint32_t a_seen, std::uint32_t a_frame) {
        if (!(a_seen + 1u < a_frame)) return 0;
        const std::uint32_t r = ((a_m.face & kOk) ? kArrDropped : 0u) | ((a_m.st & kStTurning) ? kArrWasTurning : 0u);
        a_m = Mem{};
        return r;
    }

    [[nodiscard]] constexpr std::uint32_t WalkStart(Mem& a_m) {
        std::uint32_t r = 0;
        if (a_m.best & kThr) {
            a_m.face = (a_m.best & kN48) | kOk;
            r        = 2;
        } else if (a_m.best & kOk) {
            r        = (a_m.face & kOk) ? 0u : 1u;
            a_m.face = (a_m.best & kN48) | kOk;
        }
        a_m.best = 0;
        a_m.key  = 0xFFFFFFFFu;
        return r;
    }

    [[nodiscard]] constexpr bool NeedSide(std::uint8_t a_mode, bool a_mesh, bool a_mf, bool a_normal, bool a_oppose, std::uint32_t a_key, const Mem& a_m) {
        return a_mode >= 1 && a_mesh && a_mf && a_normal && (a_oppose || (!(a_m.best & kThr) && a_key < a_m.key));
    }

    constexpr void Note(Mem& a_m, bool a_oppose, std::uint32_t a_side, N3 a_n, std::uint32_t a_key) {
        if (a_side != kSideFront) return;
        if (a_oppose) {
            a_m.best = Pack(a_n) | kOk | kThr;
            return;
        }
        if (a_m.face & kOk) a_m.st |= kStFront;
        if (!(a_m.best & kThr) && a_key < a_m.key) {
            a_m.best = Pack(a_n) | kOk;
            a_m.key  = a_key;
        }
    }

    enum : std::uint8_t { kNo = 0, kTurn = 1, kKeepFront = 2, kKeepThrough = 3, kKeepNotRead = 4 };

    [[nodiscard]] constexpr bool Candidate(std::uint8_t a_mode, bool a_mesh, bool a_mf, bool a_normal, bool a_oppose, bool a_away) {
        return a_mode >= 1 && a_mesh && a_mf && a_normal && a_oppose && a_away;
    }
    [[nodiscard]] constexpr std::uint8_t Decide(bool a_cand, bool a_thrWalk, std::uint32_t a_side) {
        if (!a_cand) return kNo;
        if (a_side == kSideFront) return kKeepFront;
        if (a_thrWalk) return kKeepThrough;
        if (a_side != kSideBehind) return kKeepNotRead;
        return kTurn;
    }

    [[nodiscard]] constexpr std::uint32_t WalkEnd(Mem& a_m, bool a_turnedWalk) {
        std::uint32_t r = 0;
        if (a_turnedWalk && !(a_m.st & kStTurning)) r = 1;
        else if (!a_turnedWalk && (a_m.st & kStTurning)) r = (a_m.st & kStFront) ? 2u : 3u;
        a_m.st = static_cast<std::uint8_t>(a_turnedWalk ? kStTurning : 0u);
        return r;
    }

    [[nodiscard]] constexpr int Setting(float a_v) { return !(a_v == a_v) ? 0 : (a_v > 0.5f ? 1 : 0); }
}
