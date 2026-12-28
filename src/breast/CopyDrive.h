// CopyDrive.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace PpbCopyDrive {

    constexpr float kTeleportM = 0.5f;
    constexpr float kCopyNearM = 0.6f;

    enum : std::uint32_t {
        kForcePlace  = 1u << 0,
        kPlaceAtRest = 1u << 1,
        kOneFirst    = 1u << 2,
        kOneStrip    = 1u << 3,
        kApplied14   = 1u << 4,
        kBox         = 1u << 5,
        kSrcJump     = 1u << 6,
        kNpcBody     = 1u << 7,
    };
    struct Job {
        void*         hk;
        float         R[9], P[3];
        float         v[3], w[3];
        float         cl[3];
        float         c[3];
        float         org[3];
        float         anc[3];
        float         ancV[3];
        float         dt, inv;
        std::uint32_t flags;
        std::int32_t  nAnc;
    };

    enum : std::uint32_t {
        kOutRan      = 1u << 0,
        kOutNan      = 1u << 1,
        kOutReadable = 1u << 2,
        kOutOffFar   = 1u << 3,
        kOutPlaced   = 1u << 4,
        kOutRel      = 1u << 5,
    };
    struct Out {
        std::uint32_t flags;
        float         devM;
        float         oneOffM;
        float         onePc[3];
        float         givenMS;
        float         rel;
    };

    template <class Ops>
    void Drive(const Job& a_j, Out& a_o) {
        a_o = Out{};
        a_o.flags = kOutRan;
        const float* R = a_j.R;
        const float* P = a_j.P;
        const float* v = a_j.v;
        const float* w = a_j.w;
        const float  a_dt = a_j.dt, a_inv = a_j.inv;

        float q[4], dq[4], qt[4], Rt[9];
        Ops::QuatFromRot(R, q);
        const float rv[3]{ w[0] * a_dt, w[1] * a_dt, w[2] * a_dt };
        Ops::QuatFromRotVec(rv, dq);
        Ops::QuatMul(dq, q, qt);
        Ops::RotFromQuat(qt, Rt);
        float off[3]{}, offT[3]{};
        if (a_j.flags & kBox) { Ops::MulVec(R, a_j.c, off); Ops::MulVec(Rt, a_j.c, offT); }
        float cl[3]{ a_j.cl[0], a_j.cl[1], a_j.cl[2] };
        float clR[3], clRt[3];
        Ops::MulVec(R, cl, clR);
        Ops::MulVec(Rt, cl, clRt);
        const float now[3]{ P[0] + off[0] - a_j.org[0], P[1] + off[1] - a_j.org[1], P[2] + off[2] - a_j.org[2] };
        float tgt[3];
        for (int k = 0; k < 3; ++k) {
            tgt[k] = P[k] + v[k] * a_dt + (clR[k] - clRt[k]) + offT[k] - a_j.org[k];
            if (!std::isfinite(tgt[k])) {
                a_o.flags |= kOutNan;
                Ops::ZeroVelocity(a_j.hk);
                return;
            }
        }
        void* const hc = a_j.hk;
        float Rc[9], Pc[3];
        const bool readable = Ops::BodyTransform(hc, Rc, Pc);
        const bool offFar   = !readable || Ops::Dist3(Pc, tgt) > kTeleportM;
        if (readable) a_o.flags |= kOutReadable;
        if (offFar) a_o.flags |= kOutOffFar;
        if (a_j.flags & kOneFirst) {
            a_o.oneOffM = readable ? Ops::Dist3(Pc, now) : -1.f;
            std::memcpy(a_o.onePc, readable ? Pc : now, sizeof(a_o.onePc));
        }
        bool placed = false;
        if (offFar || (a_j.flags & kForcePlace)) {
            Ops::SetPose(hc, now, q);
            Ops::ZeroVelocity(hc);
            std::memcpy(Pc, now, sizeof(Pc));
            placed = true;
            a_o.flags |= kOutPlaced;
        }

        a_o.devM = Ops::Dist3(Pc, now);
        float vCmd[3]{};
        if (!((a_j.flags & kPlaceAtRest) && placed)) {
            Ops::KeyframeTo(hc, tgt, qt, a_inv);
            for (int k = 0; k < 3; ++k) vCmd[k] = (tgt[k] - Pc[k]) * a_inv;
        }
        if (a_j.flags & kOneStrip) a_o.givenMS = std::sqrt(vCmd[0] * vCmd[0] + vCmd[1] * vCmd[1] + vCmd[2] * vCmd[2]);

        if (!(a_j.flags & kApplied14) && a_j.nAnc > 0) {
            float best = 1e9f, rel = 0.f;
            for (int s = 0; s < a_j.nAnc && s < 1; ++s) {
                const float d = Ops::Dist3(Pc, a_j.anc);
                if (d < best) {
                    best = d;
                    float r2 = 0.f;
                    for (int k = 0; k < 3; ++k) {
                        const float x = vCmd[k] - a_j.ancV[k];
                        r2 += x * x;
                    }
                    rel = std::sqrt(r2);
                }
            }
            if (std::isfinite(rel) && best < kCopyNearM + rel * a_dt) {
                a_o.flags |= kOutRel;
                a_o.rel = rel;
            }
        }
    }

    struct SlotIndex {
        struct Slot { const void* key{ nullptr }; std::uint32_t at{ 0 }; std::uint32_t stamp{ 0 }; };
        std::vector<Slot>                                  slot;
        std::vector<std::pair<const void*, std::uint32_t>> live;
        std::uint32_t bits{ 0 }, stamp{ 0 };
        static std::uint32_t Hash(const void* a_p, std::uint32_t a_bits) {
            std::uint64_t x = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(a_p));
            x ^= x >> 33;
            x *= 0xff51afd7ed558ccdull;
            x ^= x >> 33;
            return static_cast<std::uint32_t>(x >> (64 - a_bits));
        }

        void Begin() {
            if (++stamp == 0) {
                for (auto& s : slot) s = Slot{};
                stamp = 1;
            }
            live.clear();
        }

        std::int64_t Find(const void* a_key) const {
            if (slot.empty() || !a_key) return -1;
            const std::uint32_t mask = (1u << bits) - 1u;
            for (std::uint32_t s = Hash(a_key, bits);; s = (s + 1u) & mask) {
                const Slot& e = slot[s];
                if (e.stamp != stamp) return -1;
                if (e.key == a_key) return static_cast<std::int64_t>(e.at);
            }
        }

        void Put(const void* a_key, std::uint32_t a_at) {
            if (!a_key) return;
            if (slot.empty() || 2u * (static_cast<std::uint32_t>(live.size()) + 1u) > (1u << bits)) {
                const std::uint32_t nb = slot.empty() ? 8u : bits + 1u;
                slot.assign(std::size_t{ 1 } << nb, Slot{});
                bits = nb;
                if (stamp == 0) stamp = 1;
                const auto old = live;
                live.clear();
                for (const auto& [k, at] : old) Ins(k, at);
            }
            Ins(a_key, a_at);
        }
    private:
        void Ins(const void* a_key, std::uint32_t a_at) {
            const std::uint32_t mask = (1u << bits) - 1u;
            for (std::uint32_t s = Hash(a_key, bits);; s = (s + 1u) & mask) {
                Slot& e = slot[s];
                if (e.stamp != stamp) {
                    e = Slot{ a_key, a_at, stamp };
                    live.emplace_back(a_key, a_at);
                    return;
                }
                if (e.key == a_key) return;
            }
        }
    };
}
