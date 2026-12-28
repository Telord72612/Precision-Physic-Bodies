// TouchSurface.cpp - what a hand can touch: the live physics parts first, the fixed capsules where none stands
#include "PCH.h"
#include "TouchSurface.h"

#include "BodyPartSurface.h"
#include "CapFix.h"
#include "CapsuleDescriptor.h"
#include "EyeTouch.h"
#include "PpbApi.h"
#include "PpbTouchAPI.h"
#include "StrandRule.h"
#include "Tuning.h"
#include "pelvis/PelvisRule.h"
#include "tail/HavokTail.h"

#include <cmath>
#include <cstring>
#include <memory>
#include <unordered_map>

namespace TouchSurface {

    namespace {
        namespace CD = CapsuleDescriptor;
        namespace PR = PpbPelvis::Rule;
        namespace SB = PpbBreast::Softbody;
#include "TouchParts.inc"
        static_assert(TouchReaders::kContract == 1);
        static_assert(kLiveEyesBit == PPBAPI::kLiveEyes);
        constexpr int kRoles = static_cast<int>(sizeof(kRolePart) / sizeof(kRolePart[0]));
        constexpr int kShells = 19;

        bool AdultsOnly(RE::Actor* a)
        {
            auto* const you = RE::PlayerCharacter::GetSingleton();
            return a && you && !PpbApi::IsExcludedActor(a) && !PpbApi::IsExcludedActor(you);
        }

        struct FamTable {
            struct At { std::int16_t slot{ -1 }, child{ -1 }; } at[kRoles];
            CD::PartSet  set[kRoles]{};
            CD::Role     outer[2][kShells]{};
            std::int16_t collider[2][2][4];
        };
        const FamTable& TableOf(const CD::FamilyDesc* f)
        {
            static std::unordered_map<const CD::FamilyDesc*, std::unique_ptr<FamTable>> s_t;
            auto& e = s_t[f];
            if (e) return *e;
            e = std::make_unique<FamTable>();
            for (auto& p : e->collider) for (auto& s : p) for (auto& l : s) l = -1;
            static constexpr int kSlot[5] = { 3, 6, 11, PPBAPI::kSlotGen, PPBAPI::kSlotTail };
            for (int slot : kSlot) {
                const int end = CD::PartAddressEnd(f, slot);
                for (int c = 0; c < end; ++c) {
                    CD::PartRef pr;
                    if (!CD::PartAt(f, slot, false, c, pr)) continue;
                    const int r = static_cast<int>(pr.cap->role);
                    if (r <= 0 || r >= kRoles || e->at[r].slot >= 0) continue;
                    e->at[r].slot  = static_cast<std::int16_t>(slot);
                    e->at[r].child = static_cast<std::int16_t>(c);
                    e->set[r]      = pr.cap->set;
                }
            }
            int n[2]{};
            for (int p = 0; p < f->partCount; ++p) {
                if (f->parts[p].part != CD::BodyPart::Butt) continue;
                for (int i = 0; i < f->parts[p].count; ++i) {
                    const CD::PartCapsule& c = f->parts[p].caps[i];
                    const int              s = c.side == 'L' ? 1 : (c.side == 'R' ? 0 : -1);
                    if (s < 0 || c.set != CD::PartSet::ButtOuterShell || n[s] >= kShells) continue;
                    e->outer[s][n[s]++] = c.role;
                }
            }
            for (int w = 0; w < 2; ++w) {
                const CD::SlotDesc& sd = f->slots[w ? 11 : 6];
                for (int c = 0; sd.children && c < sd.count; ++c) {
                    const CD::ChildDesc& cd = sd.children[c];
                    if (!(cd.flags & CD::kCollider) || cd.part != (w ? CD::BodyPart::Butt : CD::BodyPart::Breast) || cd.level < 1 || cd.level > 3) continue;
                    e->collider[w][cd.side == 'L' ? 1 : 0][cd.level] = static_cast<std::int16_t>(c);
                }
            }
            return *e;
        }

        std::uint32_t SetBit(CD::PartSet s)
        {
            switch (s) {
            case CD::PartSet::MouthLipsUpper:
            case CD::PartSet::MouthLipsLower:      return 1u << 0;
            case CD::PartSet::VaginalLipLeft:
            case CD::PartSet::VaginalLipRight:     return 1u << 1;
            case CD::PartSet::VaginalClitoris:     return 1u << 2;
            case CD::PartSet::VaginalEntranceRing: return 1u << 3;
            case CD::PartSet::VaginalHalfwayRing:  return 1u << 4;
            case CD::PartSet::VaginalDeepRing:     return 1u << 5;
            case CD::PartSet::AnalOpening:         return 1u << 6;
            case CD::PartSet::AnalEntrance:        return 1u << 7;
            case CD::PartSet::AnalDeep:            return 1u << 8;
            case CD::PartSet::ShlongShaft:         return 1u << 9;
            default:                               return 0u;
            }
        }

        int LevelOf(CD::Role r)
        {
            const int w = kRolePart[static_cast<int>(r)].where;
            return w == PPBAPI::kWhereUpper ? 1 : (w == PPBAPI::kWhereLower ? 3 : 2);
        }

        bool FrontOnly(CD::Role r)
        {
            static const auto s_base = [] {
                std::array<bool, kRoles> t{};
                for (int i = 0; i < kRoles; ++i) {
                    const char* nm = CD::RoleName(static_cast<CD::Role>(i));
                    t[static_cast<std::size_t>(i)] = nm && std::strncmp(nm, "BreastBase", 10) == 0;
                }
                return t;
            }();
            return s_base[static_cast<std::size_t>(r)];
        }

        struct Buf {
            struct One { CD::Role role; float a[3], b[3], r; };
            One p[64];
            int n = 0;
            void Add(CD::Role a_role, const float a[3], const float b[3], float r)
            {
                if (n >= 64 || a_role == CD::Role::None || !(r > 0.f) || !std::isfinite(r)) return;
                for (int k = 0; k < 3; ++k)
                    if (!std::isfinite(a[k]) || !std::isfinite(b[k])) return;
                One& o = p[n++];
                o.role = a_role;
                std::memcpy(o.a, a, sizeof o.a);
                std::memcpy(o.b, FrontOnly(a_role) ? a : b, sizeof o.b);
                o.r = r;
            }
        };
        void ReadBreasts(std::uint32_t a_id, Buf o[2])
        {
            o[0].n = o[1].n = 0;
            static SB::LivePiece s_p[SB::kMaxLivePieces];
            const int n = (std::min)(SB::ReadLiveShells(a_id, s_p, SB::kMaxLivePieces), SB::kMaxLivePieces);
            for (int i = 0; i < n; ++i) {
                const SB::LivePiece& q = s_p[i];
                const int s = q.side == 'L' ? 1 : (q.side == 'R' ? 0 : -1);
                if (s < 0 || q.body >= 30) continue;
                o[s].Add((q.layoutB ? (s ? kBreastPieceB_L : kBreastPieceB_R) : (s ? kBreastPieceClassic_L : kBreastPieceClassic_R))[q.body], q.a, q.b, q.r);
            }
        }
        void ReadButt(std::uint32_t a_id, const FamTable& t, Buf o[2])
        {
            o[0].n = o[1].n = 0;
            static PpbButt::LivePad s_p[PpbButt::kMaxLivePads];
            const int n = (std::min)(PpbButt::ReadLivePads(a_id, s_p, PpbButt::kMaxLivePads), PpbButt::kMaxLivePads);
            for (int i = 0; i < n; ++i) {
                const PpbButt::LivePad& q = s_p[i];
                if (q.cheek > 1 || (q.row < 0 ? q.pad >= kShells : q.row >= kShells)) continue;
                o[q.cheek].Add(q.row < 0 ? (q.cheek ? kButtPiece_L : kButtPiece_R)[q.pad] : t.outer[q.cheek][q.row], q.a, q.b, q.r);
            }
        }
        void ReadLips(std::uint32_t a_id, Buf& o)
        {
            o.n = 0;
            float a[12][3], b[12][3], r[12];
            if (!PpbLips::ReadLiveLips(a_id, a, b, r)) return;
            for (int k = 0; k < 12; ++k) o.Add(kLipPiece[k], a[k], b[k], r[k]);
        }
        CD::Role SensorRole(int a_ring, int a_i)
        {
            static const auto s_r = [] {
                std::array<std::array<CD::Role, 4>, 3> t{};
                static constexpr const char* kRing[3] = { "VagMiddleRing", "VagDeepRing", "AnalDeepRing" };
                static constexpr char        kAt[4]   = { 'F', 'R', 'B', 'L' };
                for (std::size_t g = 0; g < 3; ++g)
                    for (std::size_t i = 0; i < 4; ++i) t[g][i] = CD::RoleByName((std::string(kRing[g]) + kAt[i]).c_str());
                return t;
            }();
            return s_r[static_cast<std::size_t>(a_ring)][static_cast<std::size_t>(a_i)];
        }
        CD::Role BarRole(int a_k)
        {
            static const auto s_r = [] {
                std::array<CD::Role, PR::kBodies> t{};
                for (int k = 0; k < PR::kBodies; ++k) t[static_cast<std::size_t>(k)] = PR::kRole[k] ? CD::RoleByName(PR::kRole[k]) : CD::Role::None;
                return t;
            }();
            return s_r[static_cast<std::size_t>(a_k)];
        }
        static_assert(PR::kBodies == 29 && sizeof(kOpeningPiece) / sizeof(kOpeningPiece[0]) == 29);
        void ReadOpenings(std::uint32_t a_id, Buf o[2])
        {
            o[0].n = o[1].n = 0;
            PpbPelvis::LiveOpenings lo;
            if (!PpbPelvis::ReadLiveOpenings(a_id, lo)) return;
            for (int k = 0; k < PR::kBodies; ++k) {
                const int w = PR::OpeningOf(k);
                if (!((lo.built >> k) & 1u) || lo.dark[w] || (lo.men && w == 0)) continue;
                o[w].Add(lo.inner ? kOpeningPiece[k] : BarRole(k), lo.a[k], lo.b[k], lo.r[k]);
            }
            for (int g = 0; g < 3; ++g) {
                const int w = g == 2 ? 1 : 0;
                if (!lo.sensors[w] || lo.dark[w] || (lo.men && w == 0)) continue;
                for (int i = 0; i < 4; ++i) o[w].Add(SensorRole(g, i), lo.sa[g][i], lo.sb[g][i], lo.sr[g][i]);
            }
        }

        void ReadManShaft(std::uint32_t a_id, Buf& o, bool& a_stands)
        {
            static constexpr CD::Role kShaft[6] = { CD::Role::ShaftBase, CD::Role::ShaftLower, CD::Role::ShaftLowerMiddle, CD::Role::ShaftUpperMiddle, CD::Role::ShaftUpper, CD::Role::ShaftTip };
            o.n = 0;
            PpbShlong::LiveShaft s;
            a_stands = PpbShlong::ReadShaft(a_id, s) && s.state != PPBAPI::kShaftNone;
            if (!a_stands || s.player || s.futa || s.n != 6) return;
            for (int k = 0; k < 6; ++k) o.Add(kShaft[k], s.a[k], s.b[k], s.r[k]);
        }

        bool Reached(const Near& a_near, const Buf& a_b)
        {
            if (a_b.n <= 0 || !a_near.gap) return false;
            float c[3]{}, r = 0.f;
            for (int i = 0; i < a_b.n; ++i)
                for (int k = 0; k < 3; ++k) c[k] += 0.5f * (a_b.p[i].a[k] + a_b.p[i].b[k]) / static_cast<float>(a_b.n);
            for (int i = 0; i < a_b.n; ++i)
                for (int e = 0; e < 2; ++e) {
                    const float* q  = e ? a_b.p[i].b : a_b.p[i].a;
                    const float  dx = q[0] - c[0], dy = q[1] - c[1], dz = q[2] - c[2];
                    r = (std::max)(r, std::sqrt(dx * dx + dy * dy + dz * dz) + a_b.p[i].r);
                }
            for (int i = 0; i < a_near.n; ++i)
                if (a_near.gap(a_near.ctx, i, c, c) <= r + a_near.reachU) return true;
            return false;
        }

        std::uint32_t Append(const Buf& a_b, const FamTable& t, int a_slot, Set& o, std::uint8_t* a_up)
        {
            std::uint32_t sets = 0;
            for (int i = 0; i < a_b.n && o.n < Set::kMax; ++i) {
                const int r = static_cast<int>(a_b.p[i].role);
                if (t.at[r].slot != a_slot) continue;
                Piece& q = o.p[o.n++];
                q.slot  = t.at[r].slot;
                q.child = t.at[r].child;
                std::memcpy(q.a, a_b.p[i].a, sizeof q.a);
                std::memcpy(q.b, a_b.p[i].b, sizeof q.b);
                q.r    = a_b.p[i].r;
                q.live = true;
                sets |= SetBit(t.set[r]);
                if (a_up) *a_up = static_cast<std::uint8_t>(*a_up | (1u << LevelOf(a_b.p[i].role)));
            }
            return sets;
        }

        int AppendStatic(RE::Actor* a, const CD::FamilyDesc* nf, int a_slot, std::uint32_t a_gone, int a_max, Set& o)
        {
            BodyPartSurface::Cap cp[96];
            const int n  = BodyPartSurface::Collect(a, nf, a_slot, cp, (std::min)(a_max, 96));
            int       in = 0;
            for (int i = 0; i < n && o.n < Set::kMax; ++i) {
                if (a_gone) {
                    CD::PartRef pr;
                    if (CD::PartAt(nf, a_slot, false, cp[i].child, pr) && (SetBit(pr.cap->set) & a_gone)) continue;
                }
                Piece& q = o.p[o.n++];
                q.slot  = cp[i].slot;
                q.child = cp[i].child;
                std::memcpy(q.a, cp[i].a, sizeof q.a);
                std::memcpy(q.b, cp[i].b, sizeof q.b);
                q.r    = cp[i].r;
                q.live = false;
                ++in;
            }
            return in;
        }

        bool Nearest(const Buf& a_b, CD::Role a_role, const Near* a_near, float& a_best, float o_a[3], float o_b[3], float& o_r)
        {
            bool any = false;
            for (int i = 0; i < a_b.n; ++i) {
                if (a_b.p[i].role != a_role) continue;
                float d = 0.f;
                if (a_near && a_near->gap && a_near->n > 0) {
                    d = 1e30f;
                    for (int k = 0; k < a_near->n; ++k) d = (std::min)(d, a_near->gap(a_near->ctx, k, a_b.p[i].a, a_b.p[i].b) - a_b.p[i].r);
                }
                if (any && !(d < a_best)) continue;
                any    = true;
                a_best = d;
                std::memcpy(o_a, a_b.p[i].a, sizeof a_b.p[i].a);
                std::memcpy(o_b, a_b.p[i].b, sizeof a_b.p[i].b);
                o_r = a_b.p[i].r;
            }
            return any;
        }
    }  // namespace

    bool LiveOn() { return !(ObjectHold::g_tune.apiLiveSurface <= 0.5f); }

    bool AddressOf(const CD::FamilyDesc* a_nf, int a_role, int& a_slot, int& a_child)
    {
        if (!a_nf || a_role <= 0 || a_role >= kRoles) return false;
        const auto& at = TableOf(a_nf).at[a_role];
        if (at.slot < 0) return false;
        a_slot  = at.slot;
        a_child = at.child;
        return true;
    }

    void Collect(RE::Actor* a, const CD::FamilyDesc* nf, const Near& a_near, Set& o)
    {
        o.n = o.genFrom = o.genCnt = o.tailFrom = o.tailCnt = 0;
        o.live = o.stands = 0;
        o.shaftUp = false;
        for (int s = 0; s < 12; ++s) o.from[s] = o.cnt[s] = 0;
        for (int s = 0; s < 2; ++s) o.breastUp[s] = o.buttUp[s] = 0;
        if (!nf || !AdultsOnly(a)) return;
        const bool          on = LiveOn();
        const std::uint32_t id = a->GetFormID();
        const FamTable&     t  = TableOf(nf);
        static Buf s_br[2], s_bt[2], s_lip, s_op[2], s_sh;
        s_br[0].n = s_br[1].n = s_bt[0].n = s_bt[1].n = s_lip.n = s_op[0].n = s_op[1].n = s_sh.n = 0;
        if (on) {
            bool shaft = false;
            ReadBreasts(id, s_br);
            ReadButt(id, t, s_bt);
            ReadLips(id, s_lip);
            ReadOpenings(id, s_op);
            ReadManShaft(id, s_sh, shaft);
            o.stands = (s_br[0].n + s_br[1].n > 0 ? PPBAPI::kLiveBreast : 0u) | (s_bt[0].n + s_bt[1].n > 0 ? PPBAPI::kLiveButt : 0u) | (s_lip.n > 0 ? PPBAPI::kLiveLips : 0u) |
                       (s_op[0].n > 0 ? PPBAPI::kLiveVaginal : 0u) | (s_op[1].n > 0 ? PPBAPI::kLiveAnal : 0u) | (shaft ? PPBAPI::kLiveShaft : 0u) |
                       (PpbTail::Owns(id) ? PPBAPI::kLiveTail : 0u) | (EyeTouch::Reads(id) ? PPBAPI::kLiveEyes : 0u);
        }
        int cap = 96;
        for (int s = 0; s < 12; ++s) {
            o.from[s] = o.n;
            std::uint32_t gone = 0;
            if (s == 3 && Reached(a_near, s_lip)) {
                gone |= Append(s_lip, t, s, o, nullptr);
                o.live |= PPBAPI::kLiveLips;
            }
            if (s == 6)
                for (int w = 0; w < 2; ++w)
                    if (Reached(a_near, s_br[w])) {
                        (void)Append(s_br[w], t, s, o, &o.breastUp[w]);
                        o.live |= PPBAPI::kLiveBreast;
                    }
            if (s == 11) {
                for (int w = 0; w < 2; ++w)
                    if (Reached(a_near, s_bt[w])) {
                        (void)Append(s_bt[w], t, s, o, &o.buttUp[w]);
                        o.live |= PPBAPI::kLiveButt;
                    }
                for (int w = 0; w < 2; ++w)
                    if (Reached(a_near, s_op[w])) {
                        gone |= Append(s_op[w], t, s, o, nullptr);
                        o.live |= w ? PPBAPI::kLiveAnal : PPBAPI::kLiveVaginal;
                    }
            }
            cap -= AppendStatic(a, nf, s, gone, cap, o);
            o.cnt[s] = o.n - o.from[s];
        }
        o.genFrom = o.n;
        std::uint32_t gone = 0;
        if (Reached(a_near, s_sh)) {
            gone      = Append(s_sh, t, PPBAPI::kSlotGen, o, nullptr);
            o.shaftUp = gone != 0;
            if (o.shaftUp) o.live |= PPBAPI::kLiveShaft;
        }
        const int g = AppendStatic(a, nf, PPBAPI::kSlotGen, gone, 16, o);
        o.genCnt   = o.n - o.genFrom;
        o.tailFrom = o.n;
        (void)AppendStatic(a, nf, PPBAPI::kSlotTail, 0, 32 - g, o);
        o.tailCnt = o.n - o.tailFrom;
    }

    bool ReadAddressU(RE::Actor* a, const CD::FamilyDesc* nf, int a_slot, bool a_left, int a_child, const Near* a_near, float o_a[3], float o_b[3], float* o_r)
    {
        if (!nf || !AdultsOnly(a)) return false;
        CD::PartRef pr;
        if (LiveOn() && CD::PartAt(nf, a_slot, a_left, a_child, pr)) {
            const std::uint32_t id   = a->GetFormID();
            const CD::Role      role = pr.cap->role;
            static Buf s_b[2];
            s_b[0].n = s_b[1].n = 0;
            switch (pr.part->part) {
            case CD::BodyPart::Breast:  ReadBreasts(id, s_b); break;
            case CD::BodyPart::Butt:    ReadButt(id, TableOf(nf), s_b); break;
            case CD::BodyPart::Mouth:   ReadLips(id, s_b[0]); break;
            case CD::BodyPart::Vaginal:
            case CD::BodyPart::Anal:    ReadOpenings(id, s_b); break;
            case CD::BodyPart::Shlong:  { bool st = false; ReadManShaft(id, s_b[0], st); break; }
            default: break;
            }
            float best = 0.f, r = 0.f, A[3], B[3], best2 = 0.f, r2 = 0.f, A2[3], B2[3];
            bool  ok = Nearest(s_b[0], role, a_near, best, A, B, r);
            if (Nearest(s_b[1], role, a_near, best2, A2, B2, r2) && (!ok || best2 < best)) {
                ok = true;
                r  = r2;
                std::memcpy(A, A2, sizeof A);
                std::memcpy(B, B2, sizeof B);
            }
            if (ok) {
                std::memcpy(o_a, A, sizeof A);
                std::memcpy(o_b, B, sizeof B);
                if (o_r) *o_r = r;
                return true;
            }

            const int w = pr.part->part == CD::BodyPart::Breast ? 0 : (pr.part->part == CD::BodyPart::Butt ? 1 : -1);
            if (w >= 0) {
                const int c = TableOf(nf).collider[w][pr.cap->side == 'L' ? 1 : 0][LevelOf(role)];
                float     rc = 0.f;
                if (c >= 0 && GrabDiag::ReadCapsuleWorldUSide(a, w ? 11 : 6, false, c, o_a, o_b, &rc)) {
                    if (o_r) *o_r = rc;
                    return true;
                }
            }
        }
        return BodyPartSurface::ReadAddressU(a, nf, a_slot, a_left, a_child, o_a, o_b, o_r);
    }

    std::uint32_t LiveParts(RE::Actor* a)
    {
        if (!LiveOn() || !AdultsOnly(a)) return 0;
        const std::uint32_t id = a->GetFormID();
        std::uint32_t       o  = (PpbTail::Owns(id) ? PPBAPI::kLiveTail : 0u) | (EyeTouch::Reads(id) ? PPBAPI::kLiveEyes : 0u) |
                          (PpbShlong::ShaftStateAny(id) != PPBAPI::kShaftNone ? PPBAPI::kLiveShaft : 0u);
        const CD::FamilyDesc* nf = CD::NewFamilyOf(a);
        if (!nf) return o;
        static Buf s_b[2];
        ReadBreasts(id, s_b);
        if (s_b[0].n + s_b[1].n > 0) o |= PPBAPI::kLiveBreast;
        ReadButt(id, TableOf(nf), s_b);
        if (s_b[0].n + s_b[1].n > 0) o |= PPBAPI::kLiveButt;
        ReadLips(id, s_b[0]);
        if (s_b[0].n > 0) o |= PPBAPI::kLiveLips;
        ReadOpenings(id, s_b);
        if (s_b[0].n > 0) o |= PPBAPI::kLiveVaginal;
        if (s_b[1].n > 0) o |= PPBAPI::kLiveAnal;
        return o;
    }

    int MouthStageOf(RE::Actor* a, const float a_tip[3])
    {
        if (!a_tip || !std::isfinite(a_tip[0]) || !std::isfinite(a_tip[1]) || !std::isfinite(a_tip[2]) || !AdultsOnly(a)) return 0;
        const CD::FamilyDesc* nf = CD::NewFamilyOf(a);
        int   s0 = 0, c0 = 0, s1 = 0, c1 = 0;
        float e0[3], e1[3], er = 0.f, d0[3], d1[3], dr = 0.f;
        if (!nf || !AddressOf(nf, static_cast<int>(CD::Role::MouthSensorEntrance), s0, c0) || !AddressOf(nf, static_cast<int>(CD::Role::MouthSensorDeep), s1, c1) ||
            !BodyPartSurface::ReadAddressU(a, nf, s0, false, c0, e0, e1, &er) || !BodyPartSurface::ReadAddressU(a, nf, s1, false, c1, d0, d1, &dr))
            return 0;
        return StrandRule::AtMouthBack(d0, d1, dr, a_tip) ? 2 : (StrandRule::InMouth(e0, e1, er, d0, d1, dr, a_tip) ? 1 : 0);
    }

}
