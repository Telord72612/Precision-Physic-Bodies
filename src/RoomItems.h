// RoomItems.h - rules and helpers without a Havok body of their own
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace PpbRoomItems {

    struct Row {
        std::uintptr_t body{ 0 }, shape{ 0 };
        std::uint32_t  word{ 0 };
        int            motion{ 0 };
        bool           pose{ false }, bounds{ false }, inside{ false }, frOk{ false };
        float          P[3]{}, R[9]{}, distM{ 0.f }, distXZM{ 0.f };
    };
    struct Ent {
        void*          hk{ nullptr };
        const void*    bhk{ nullptr };
        std::uintptr_t gameBody{ 0 }, shape{ 0 };
        std::uint32_t  gameWord{ 0 };
        const char*    leave{ nullptr };
        bool           self{ false }, stuck{ false }, in{ false }, landOn{ false };
        std::uint8_t   mvCls{ 0 };
        float          gameP[3]{}, gameQ[4]{};
    };
    struct Seen {
        std::uintptr_t body{ 0 }, shape{ 0 };
        std::uint32_t  word{ 0 };
    };
    struct Verdict {
        const char* leave{ nullptr };
        bool        replace{ false };
        bool        placed{ false };
        float       P[3]{}, Q[4]{}, R[9]{};
    };
    struct Leaves { const char *gone, *change, *fixed, *klass, *held, *pose, *reach; };
    struct Knobs {
        int            level{ 0 }, landWas{ 0 }, moveWas{ 0 };
        float          reachM{ 0.f };
        std::uintptr_t held[2]{ 0, 0 };
        std::uint64_t  staticLayers{ 0 };
        bool           seenOk{ false };
        float          org[3]{};
    };
    struct Counts {
        int nKept{ 0 }, nReplace{ 0 }, nLeave{ 0 }, leaveWhy[8]{}, nAll{ 0 }, nOff{ 0 }, nLayer{ 0 }, nNotFixed{ 0 }, nMvChar{ 0 }, nMvHeld{ 0 }, nNoPose{ 0 },
            nReach{ 0 }, nSeen{ 0 }, nCand{ 0 }, nPlaced{ 0 };
    };

    [[nodiscard]] inline int HeldBy(std::uintptr_t a_body, const std::uintptr_t a_held[2]) {
        if (!a_body) return 0;
        return a_body == a_held[0] ? 1 : (a_body == a_held[1] ? 2 : 0);
    }

    template <class Ops>
    void Items(const Knobs& k, const Leaves& L, const Row* a_rows, std::uint32_t a_nb, const Ent* a_ents, std::uint32_t a_ne, const Seen* a_seen,
               std::uint32_t a_nSeen, Verdict* a_verdict, std::uint8_t* a_owned, Seen* a_seenNew, std::uint32_t& a_nSeenNew, std::uint32_t* a_cand,
               Counts& c) {
        c          = Counts{};
        a_nSeenNew = 0;
        for (std::uint32_t i = 0; i < a_nb; ++i) a_owned[i] = 0;

        for (std::uint32_t j = 0; j < a_ne; ++j) {
            const Ent& e = a_ents[j];
            Verdict&   v = a_verdict[j];
            v            = Verdict{};
            if (e.self) continue;
            std::uint32_t at = a_nb;
            for (std::uint32_t i = 0; i < a_nb; ++i)
                if (a_rows[i].body == e.gameBody) {
                    at = i;
                    break;
                }
            if (e.stuck || e.leave) {
                if (at < a_nb) a_owned[at] = 1;
                continue;
            }
            if (at == a_nb) {
                v.leave = L.gone;
                ++c.nLeave;
                ++c.leaveWhy[0];
                continue;
            }
            const Row& b = a_rows[at];
            if (b.shape != e.shape || b.word != e.gameWord) {
                v.leave = L.change;
                ++c.nLeave;
                ++c.leaveWhy[1];
                continue;
            }
            a_owned[at] = 1;

            const char* why = nullptr;
            int         w   = 0;
            if (e.mvCls == 0 ? b.motion != 5 : Ops::ClassOf(b.motion, Ops::LooseLayer(b.word), k.moveWas) != e.mvCls) {
                why = e.mvCls == 0 ? L.fixed : L.klass;
                w   = e.mvCls == 0 ? 2 : 6;
            } else if (e.mvCls != 0 && HeldBy(b.body, k.held) != 0) {
                why = L.held;
                w   = 7;
            } else if (!b.pose || !b.bounds) {
                why = L.pose;
                w   = 4;
            } else if (e.landOn ? !(b.distXZM <= k.reachM) : !(b.inside || b.distM <= k.reachM)) {
                why = L.reach;
                w   = 5;
            }
            if (why) {
                v.leave = why;
                ++c.nLeave;
                ++c.leaveWhy[w];
                continue;
            }
            ++c.nKept;
            float q[4];
            Ops::QuatFromRot(b.R, q);
            bool moved = false;
            for (int m = 0; m < 3; ++m) moved = moved || b.P[m] != e.gameP[m];
            for (int m = 0; m < 4; ++m) moved = moved || q[m] != e.gameQ[m];
            if (moved && e.mvCls == 0) {
                std::memcpy(v.P, b.P, sizeof(v.P));
                std::memcpy(v.Q, q, sizeof(v.Q));
                if (e.landOn) std::memcpy(v.R, b.R, sizeof(v.R));
                v.replace = true;
                ++c.nReplace;
            }
        }

        for (std::uint32_t i = 0; i < a_nb; ++i) {
            if (a_owned[i]) continue;
            const Row& b = a_rows[i];
            ++c.nAll;
            const std::uint32_t layer = b.word & 0x7Fu;
            if (b.word & 0x4000u) {
                ++c.nOff;
                continue;
            }
            const bool isLand  = k.landWas >= 1 && layer == 17u && (b.word >> 16) == 1u;
            const bool isLoose = k.moveWas >= 2 && Ops::LooseLayer(b.word);
            if (!isLand && !isLoose && (layer >= 64u || !((k.staticLayers >> layer) & 1ull))) {
                ++c.nLayer;
                continue;
            }
            int mv = 0;
            if (b.motion != 5 || isLoose) {
                mv = Ops::ClassOf(b.motion, isLoose, k.moveWas);
                if (mv == 0) {
                    ++c.nNotFixed;
                    if (b.motion == 7 && k.moveWas >= 2) ++c.nMvChar;
                    continue;
                }
                if (HeldBy(b.body, k.held) != 0) {
                    ++c.nMvHeld;
                    continue;
                }
            }
            if (!b.bounds) {
                ++c.nNoPose;
                continue;
            }
            if (isLand ? !(b.distXZM <= k.reachM) : !(b.inside || b.distM <= k.reachM)) {
                ++c.nReach;
                continue;
            }
            if (!b.pose || !b.frOk) {
                ++c.nNoPose;
                continue;
            }
            if (k.seenOk) {
                const Seen* const end = a_seen + a_nSeen;
                const Seen* const it  = std::lower_bound(a_seen, end, b.body, [](const Seen& a_s, std::uintptr_t a_body) { return a_s.body < a_body; });
                if (it != end && it->body == b.body && it->shape == b.shape && it->word == b.word) {
                    a_seenNew[a_nSeenNew++] = Seen{ b.body, b.shape, b.word };
                    ++c.nSeen;
                    continue;
                }
            }
            a_cand[c.nCand++] = i;
        }

        std::sort(a_seenNew, a_seenNew + a_nSeenNew, [](const Seen& a_l, const Seen& a_r) { return a_l.body < a_r.body; });
    }

    template <class Ops>
    void RePlace(const Knobs& k, const Ent* a_ents, std::uint32_t a_ne, Verdict* a_verdict, Counts& c) {
        for (std::uint32_t j = 0; j < a_ne; ++j) {
            const Ent& e = a_ents[j];
            Verdict&   v = a_verdict[j];
            if (!v.replace || !e.in || !e.hk || e.self || e.stuck || e.leave || v.leave) continue;
            const float p[3]{ v.P[0] - k.org[0], v.P[1] - k.org[1], v.P[2] - k.org[2] };
            Ops::SetPose(e.hk, p, v.Q);
            Ops::ZeroVelocity(e.hk);
            v.placed = true;
            ++c.nPlaced;
        }
    }
}
