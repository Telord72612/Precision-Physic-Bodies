// WcBody.cpp - the World Colliders: a simple stand-in body per NPC, fitted to what she wears (reFit)
#include "PCH.h"
#include "WcBody.h"
#include "LegSet.h"
#include "FrameLanes.h"
#include "PpbWorldColliderAPI.h"
#include "Tuning.h"
#include "CapFix.h"
#include "PivFix.h"
#include "Interop.h"
#include "Restraint.h"
#include "PpbApi.h"
#include "breast/Engine.h"
#include "breast/Softbody.h"
#include "breast/SkinMesh.h"
#include "HopLog.h"
#include "PPBHook.h"
#include "tail/HavokTail.h"
#include "RigWorld.h"
#include "V7Rule.h"
#include "V8Rule.h"
#include "WcEpFit.h"
#include "PerfCut.h"
namespace PpbShlong { bool OCumReads(); }

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <condition_variable>
#include <functional>
#include <thread>
#include <excpt.h>

namespace logger = SKSE::log;

#include "WcCoreFit.h"
#include "CapsuleDescriptor.h"
#include "DressGate.h"
#include "BodyDiskCore.h"
#include "TestSeq.h"
#include "HipRideRule.h"
#include "BodyFollowRule.h"

namespace WcBody {
    namespace {
        namespace E = PpbBreast::Engine;
        namespace R = WcCoreRef;
        using E::kSkyrimToHavok;

        using WcCoreFit::kBodies;
        constexpr int kNeck = kBodies;

        constexpr float kNeckPadU = 1.f;
        constexpr int kAll  = kBodies + 1;
        using WcCoreFit::kMaxChild;
        using WcCoreFit::HerList;
        using WcCoreFit::Fitted;
        using WcCoreFit::CapStat;
        using WcCoreFit::BodyFit;
        using WcCoreFit::Len;
        using WcCoreFit::Dist3;

#include "WorldColliderData.inc"
        static_assert(WcData::kMaxRowsPerBone + 4   + 1   <= E::kMaxListChildren,
                      "a DATA-built World Collider body must fit ONE list shape (WG1 6.6)");
        constexpr int kRouteLegacy = 1, kRouteData = 2;
        bool          g_dataOff[WcData::kFamilyCount]{};

        int g_kidsNow = 0;
        bool KidNow(RE::Actor* a) { return g_kidsNow >= 1 && PpbApi::IsChildActor(a); }

        const WcData::FamilyData* DataFamilyOf(RE::Actor* a_actor) {
            bool unknown = false;
            const CapsuleDescriptor::FamilyDesc* nf = a_actor ? CapsuleDescriptor::NewFamilyOf(a_actor, &unknown) : nullptr;
            const WcData::FamilyData*            wf = nf ? WcData::FamilyDataOf(nf->id) : nullptr;
            if (!wf) return nullptr;
            if (wf->child) { if (g_kidsNow < 1) return nullptr; }
            else if (!(nf->famFlags & CapsuleDescriptor::kFamRtBaked)) return nullptr;
            const std::ptrdiff_t i = wf - WcData::kFamilies;
            return (i >= 0 && i < WcData::kFamilyCount && !g_dataOff[i]) ? wf : nullptr;
        }
        constexpr int   kRegions    = static_cast<int>(PPBWC::kRegionCount);
        constexpr float kJumpU      = 100.f;
        constexpr float kLongFrameS = 0.1f;
        constexpr float kMaxLinMS   = 60.f;
        constexpr float kMaxAngRS   = 100.f;
        constexpr std::uint64_t kScanEvery  = 30;
        constexpr std::uint64_t kCheckEvery = 90;

        constexpr float kTolEndU   = 0.5f;
        constexpr float kTolRFrac  = 0.02f;
        constexpr float kQuietUps   = 5.f;

        struct Def {
            int         region;
            int         slot;
            const char* node;
            const char* label;
        };
        constexpr Def kDef[kAll] = {
            { PPBWC::kRegionHead, 3, "NPC Head [Head]", "head" },
            { PPBWC::kRegionUpperBody, 6, "NPC Spine2 [Spn2]", "spine2" },
            { PPBWC::kRegionTorso, 5, "NPC Spine1 [Spn1]", "spine1" },
            { PPBWC::kRegionTorso, 4, "NPC Spine [Spn0]", "spine0" },
            { PPBWC::kRegionTorso, 11, "NPC COM [COM ]", "pelvis" },
            { PPBWC::kRegionUpperBody, 7, "NPC Neck [Neck]", "neck" },
        };

        static_assert(kRegions == 7 && PPBWC::kRegionNeck == 3 && PPBWC::kPartNeck == 22, "WC API v4: region 3 = the neck, part 22; 7 regions");
        static_assert(PPBWC::kRegionArms == 4 && PPBWC::kRegionLegs == 5 && PPBWC::kRegionFeet == 6 && PPBWC::kPartArms == 11 && PPBWC::kPartLegs == 12 &&
                          PPBWC::kPartFeet == 13, "WC API v4: regions 4 / 5 / 6 = arms / legs / feet on parts 11 / 12 / 13");
        constexpr std::uint32_t kRegionPart[kRegions] = { PPBWC::kPartHead, PPBWC::kPartUpperBody, PPBWC::kPartTorso, PPBWC::kPartNeck,
                                                          PPBWC::kPartArms, PPBWC::kPartLegs, PPBWC::kPartFeet };
        const char* const       kRegionName[kRegions] = { "head", "upper body", "torso + hips", "neck", "arms", "legs", "feet" };

        struct LimbRegionRow {
            int           region;
            std::uint32_t part;
            const char*   name;
            int           nSlots;
            int           slot[3];
        };
        constexpr LimbRegionRow kLimbRegions[] = {
            { 4, 11u, "arms", 3, { 2, 1, 0 } },
            { 5, 12u, "legs", 2, { 8, 9, -1 } },
            { 6, 13u, "feet", 1, { 10, -1, -1 } },   // foot
        };
        constexpr int kLimbRegionCount = static_cast<int>(std::size(kLimbRegions));

        constexpr bool LimbRegionsAreTheHeaders() {
            for (int r = 0; r < kLimbRegionCount; ++r)
                if (kLimbRegions[r].region != static_cast<int>(PPBWC::kRegionArms) + r || kLimbRegions[r].part != PPBWC::kPartArms + static_cast<std::uint32_t>(r))
                    return false;
            return kLimbRegionCount == 3 && static_cast<int>(PPBWC::kRegionCount) == static_cast<int>(PPBWC::kRegionArms) + kLimbRegionCount;
        }
        static_assert(LimbRegionsAreTheHeaders(), "kLimbRegions row r = WC API v4 region kRegionArms + r, part kPartArms + r");

        constexpr int LimbBodyCount() {
            int n = 0;
            for (const auto& r : kLimbRegions) n += 2 * r.nSlots;
            return n;
        }
        constexpr int kLimbs = LimbBodyCount();
        struct LimbDef {
            int  row;
            int  slot;
            bool left;
        };
        constexpr std::array<LimbDef, kLimbs> MakeLimbDefs() {
            std::array<LimbDef, kLimbs> d{};
            std::size_t                 n = 0;
            for (int r = 0; r < kLimbRegionCount; ++r)
                for (int side = 0; side < 2; ++side)
                    for (int j = 0; j < kLimbRegions[r].nSlots; ++j) d[n++] = LimbDef{ r, kLimbRegions[r].slot[j], side == 1 };
            return d;
        }
        constexpr std::array<LimbDef, kLimbs> kLimbDef = MakeLimbDefs();
        static_assert(kLimbs == 12 && kLimbRegionCount == 3, "part 1a: 12 limb bodies (upper arm, forearm, hand, thigh, calf, foot; R + L) in 3 regions");

        constexpr const char* LimbBoneName(int a_slot) {
            return a_slot == 0 ? "hand" : a_slot == 1 ? "forearm" : a_slot == 2 ? "upper arm" : a_slot == 8 ? "thigh" : a_slot == 9 ? "calf" : a_slot == 10 ? "foot" : "?";
        }

        constexpr bool LimbPartsFree() {
            for (const auto& r : kLimbRegions)
                if (r.part == 0u || r.part > 0x1Fu || (r.part >= 19u && r.part <= 28u) || r.part == PPBWC::kPartLegSet || PPBWC::IsBodyRegionPart(r.part))
                    return false;
            return true;
        }
        static_assert(LimbPartsFree(), "a limb World Collider part must be a free layer-56 part");

        static_assert(V7Rule::kPartLegsB == 1u && !PPBWC::IsBodyRegionPart(V7Rule::kPartLegsB) && !PPBWC::IsLimbRegionPart(V7Rule::kPartLegsB) &&
                          V7Rule::kPartLegsB != PPBWC::kPartLegSet && V7Rule::kPartLegs == PPBWC::kPartLegs && V7Rule::kPartTorso == PPBWC::kPartTorso,
                      "the legs-B part is a free layer-56 part; V7Rule's legs / torso parts = the WC API's");

        constexpr bool LimbWordOf(std::uint32_t a_part, std::uint32_t a_group, std::uint32_t& a_word) {
            if (a_group == 0u || a_group > 0xFFFFu || a_part == 0u || a_part > 0x1Fu) return false;
            a_word = PPBWC::kLayer | (a_part << 8) | (a_group << 16);
            return true;
        }

        static_assert(WcBody::kLimbBodies == kLimbs, "WcBody.h kLimbBodies = this file's kLimbs (12) - RigWorld's static buffers are sized by it");

        std::uint32_t LimbPartOf(int a_i) {
            const LimbDef& d = kLimbDef[static_cast<std::size_t>(a_i)];
            return V7Rule::LimbPart(kLimbRegions[d.row].part, d.row, d.slot, RigWorld::TagBOn());
        }
        static_assert(V7Rule::LimbPart(11u, 0, 0, true) == 16u && V7Rule::LimbPart(11u, 0, 1, true) == 16u && V7Rule::LimbPart(11u, 0, 2, true) == 11u &&
                          V7Rule::LimbPart(12u, 1, 8, true) == 12u && V7Rule::LimbPart(11u, 0, 0, false) == 11u, "the v7 limb part rule: forearm + hand only");
        bool g_tagBWas = false;

        std::uint32_t g_hipKey = 0, g_hipKeyWas = 0;
        bool          g_hipEdge = false, g_hipUnbuiltSaid = false;
        int           g_hipCoreTwins = 0;

        constexpr bool SameCStr(const char* a_x, const char* a_y) {
            for (;; ++a_x, ++a_y) {
                if (*a_x != *a_y) return false;
                if (!*a_x) return true;
            }
        }
        constexpr int LimbBindRowOf(const LimbDef& a_d) {
            const char* nm = nullptr;
            for (const auto& n : WcData::kNodes)
                if (n.slot == a_d.slot && n.left == a_d.left) nm = n.name;
            if (!nm) return -1;
            for (int r = 0; r < WcCoreFit::kWornLimbN; ++r)
                if (SameCStr(nm, WcCoreFit::kWornBindLimbNode[r])) return r;
            return -1;
        }
        constexpr std::array<int, kLimbs> MakeLimbBindRows() {
            std::array<int, kLimbs> rows{};
            for (int i = 0; i < kLimbs; ++i) rows[static_cast<std::size_t>(i)] = LimbBindRowOf(kLimbDef[static_cast<std::size_t>(i)]);
            return rows;
        }
        constexpr std::array<int, kLimbs> kLimbBindRow = MakeLimbBindRows();
        constexpr bool LimbBindRowsOk() {
            for (int i = 0; i < kLimbs; ++i) {
                if (kLimbBindRow[static_cast<std::size_t>(i)] < 0) return false;
                for (int j = 0; j < i; ++j)
                    if (kLimbBindRow[static_cast<std::size_t>(j)] == kLimbBindRow[static_cast<std::size_t>(i)]) return false;
            }
            return true;
        }
        static_assert(WcCoreFit::kWornLimbN == kLimbs, "one bind row per limb body (LB1 sec. 6: 12)");
        static_assert(LimbBindRowsOk(), "every limb body has its OWN bind row, matched by its node's exact name");

        constexpr std::uint8_t LimbKindOf(int a_i) {
            const int row = kLimbDef[static_cast<std::size_t>(a_i)].row;
            return row == 0 ? WcCoreFit::kWlkArm : row == 1 ? WcCoreFit::kWlkLeg : WcCoreFit::kWlkFoot;
        }

        struct Pose {
            float R[9]{};
            float P[3]{};
            float s{ 1.f };
        };
        Pose PoseOf(const RE::NiAVObject* a_n) {
            Pose p;
            E::RotFromNi(a_n->world.rotate, p.R);
            p.P[0] = a_n->world.translate.x;
            p.P[1] = a_n->world.translate.y;
            p.P[2] = a_n->world.translate.z;
            p.s    = a_n->world.scale;
            return p;
        }
        void ToLocal(const Pose& a_p, const float a_w[3], float a_out[3]) {
            const float d[3] = { a_w[0] - a_p.P[0], a_w[1] - a_p.P[1], a_w[2] - a_p.P[2] };
            E::MulVecT(a_p.R, d, a_out);
        }

        RE::hkpRigidBody* RagdollBody(RE::Actor* a_actor, int a_slot) {
            return static_cast<RE::hkpRigidBody*>(GrabDiag::SlotBodyRaw(a_actor, a_slot, false));
        }
        bool ReadList(RE::hkpRigidBody* a_hk, HerList& a_out) {
            a_out = HerList{};
            auto* col = a_hk ? a_hk->GetCollidableRW() : nullptr;
            const RE::hkpShape* shape = col ? col->shape : nullptr;
            if (!shape || shape->type != RE::hkpShapeType::kList) return false;
            auto* list = static_cast<const RE::hkpListShape*>(shape);
            a_out.n = (std::min)(static_cast<int>(list->childInfo.size()), kMaxChild);
            a_out.listPtr = list;
            a_out.child15 = a_out.n > 15 ? static_cast<const void*>(list->childInfo[15].shape) : nullptr;
            constexpr float kToU = 1.f / kSkyrimToHavok;
            int good = 0;
            for (int c = 0; c < a_out.n; ++c) {
                const RE::hkpShape* ch = list->childInfo[c].shape;
                if (!ch || ch->type != RE::hkpShapeType::kCapsule) continue;
                auto* cap = static_cast<const RE::hkpCapsuleShape*>(ch);
                alignas(16) float va[4], vb[4];
                _mm_store_ps(va, cap->vertexA.quad);
                _mm_store_ps(vb, cap->vertexB.quad);
                const float a[3] = { va[0] * kToU, va[1] * kToU, va[2] * kToU };
                const float b[3] = { vb[0] * kToU, vb[1] * kToU, vb[2] * kToU };
                good += WcCoreFit::SetChild(a_out, c, a, b, cap->radius * kToU) ? 1 : 0;
            }
            return good > 0;
        }

        void PelvisFollowUp(RE::Actor* a_actor, HerList& h) {
            if (!a_actor || !GrabDiag::PelvisFollowAny()) return;
            for (int c = 0; c < h.n; ++c) {
                if (!h.ok[c]) continue;
                float a[3], b[3];
                if (!GrabDiag::PelvisFollowUnturn(a_actor->GetFormID(), c, h.a[c], h.b[c], a, b)) continue;
                WcCoreFit::SetChild(h, c, a, b, h.r[c]);
            }
        }

        void BodyFollowUp(RE::Actor* a_actor, int a_slot, bool a_left, HerList& h) {
            if (!a_actor || !GrabDiag::BodyFollowAny()) return;
            for (int c = 0; c < h.n; ++c) {
                if (!h.ok[c]) continue;
                float a[3], b[3];
                if (!GrabDiag::BodyFollowUnturn(a_actor->GetFormID(), a_slot, a_left, c, h.a[c], h.b[c], a, b)) continue;
                WcCoreFit::SetChild(h, c, a, b, h.r[c]);
            }
        }

        void HoodUp(RE::Actor* a_actor, HerList& h) {
            if (!a_actor || !GrabDiag::HoodAwayAny()) return;
            for (int c = 0; c < h.n; ++c) {
                float a[3], b[3];
                if (!h.ok[c] || !GrabDiag::HoodHome(a_actor->GetFormID(), c, h.a[c], h.b[c], a, b)) continue;
                WcCoreFit::SetChild(h, c, a, b, h.r[c]);
            }
        }

        void DressGateUp(RE::Actor* a_actor, HerList& h) {
            if (!a_actor || !DressGate::AnyHeld(a_actor)) return;
            for (int c = 0; c < h.n; ++c) {
                if (!h.ok[c]) continue;
                float dz = 0.f;
                if (!DressGate::HeldDrop(a_actor, c, h.a[c][2], h.b[c][2], &dz)) continue;
                const float a[3] = { h.a[c][0], h.a[c][1], h.a[c][2] + dz };
                const float b[3] = { h.b[c][0], h.b[c][1], h.b[c][2] + dz };
                WcCoreFit::SetChild(h, c, a, b, h.r[c]);
            }
        }

        struct ChestNote {
            bool                 asked{ false };
            bool                 ok{ false };
            bool                 bar{ false };
            bool                 haveC{ false };
            WcCoreFit::ChestLine line;
            float                gapU{ 0.f };
            float                gapC{ 0.f };
            float                Cn[3]{};
            float                A[3]{}, B[3]{}, r{ 0.f };
            std::string          why;

            bool                 rides{ false };
            float                offR[9]{}, offP[3]{};
            float                seenR[9]{}, seenP[3]{};

            bool                 placedOk{ false };
            float                placedR[9]{}, placedP[3]{};
        };

        struct WornNote {
            int                level{ 0 };
            float              reach{ 0.f };
            std::uint64_t      sig{ 0 };
            int                pieces{ 0 }, shapes{ 0 };
            bool               fitted{ false };
            std::string        why;
            std::string        counted;

            WcCoreFit::HeapGrid<float, kAll, WcCoreFit::kMaxFit>              r{};
            WcCoreFit::HeapGrid<WcCoreFit::WornHit, kAll, WcCoreFit::kMaxFit> hit{};
            float              scale[kAll]{};
            double             us{ 0.0 };

            int                path{ 0 };
            int                syncWhy{ 0 };
            bool               ptsReused{ false }, ptsKept{ false }, mathReused{ false };
            int                decVerts{ 0 };
            double             decUs{ 0.0 }, snapUs{ 0.0 }, mathUs{ 0.0 }, savedUs{ 0.0 }, ageMs{ 0.0 };
            std::uint64_t      ageFrames{ 0 };

            int                                 skinMode{ 0 };
            float                               sinkW{ 0.f };
            WcCoreFit::HeapGrid<WcCoreFit::WornMadeCap, kAll, WcCoreFit::kMaxFit> made{};
            std::vector<WcCoreFit::WornMadeCap> shell;
            std::string                         v4Text;

            int                                 f6{ 0 };
            float                               grooveU{ 0.f };
            int                                 plate{ 1 };
            int                                 data{ 0 };

            int                                 fwd{ 0 };

            float                               mixShare{ 0.f };
            int                                 shapeXf{ 0 };
            float                               topDrop{ 0.f };

            int                                 stepRule{ 0 };

            int                                 capOwn{ 0 };

            float                               growShare{ 1.f };

            int                                 rigUnder{ 0 }, beltBand{ 0 };
            float                               beltBandU{ 0.f };

            std::uint32_t                       hug{ 0 };
        };
        struct Geometry {
            BodyFit body[kAll];
            bool    wearer{ false };
            float   scale{ 1.f };

            bool      headThird{ false };
            float     chestProud{ 0.f };
            ChestNote chest;
            bool        neckAsked{ false }, neckRead{ false }, neck{ false };
            std::string neckWhy;
            WornNote    worn;

            bool              rebuilt{ false };
            WcCoreFit::Layout lay[kBodies]{};
            int               bustCh[2]{ WcCoreFit::kBreastR, WcCoreFit::kBreastL };

            bool              data{ false };
            WcCoreFit::HeapGrid<std::uint8_t, kAll, WcCoreFit::kMaxFit> dataKind{};
            WcCoreFit::HeapGrid<bool, kAll, WcCoreFit::kMaxFit>         dataTarget{};
            const char*       famKey{ "?" };
            std::string       dataText;
            std::string       dataWhy;

            std::uint32_t     rsSeq{ 0 };
            std::uint32_t     grpSeq{ 0 };
            std::uint32_t     comBits{ 0 };

            int               bustMode{ 0 };
            int               bustN{ 0 };
            bool              bustSide{ false };
            char              bustSideOf[6]{};
            float             bustA[6][3]{}, bustB[6][3]{}, bustR[6]{};
            int               bustCap[6]{ -1, -1, -1, -1, -1, -1 };

            WcCoreFit::HeapGrid<bool, kAll, WcCoreFit::kMaxFit> dataShare{};

            std::uint32_t     buttVer{ 0 };
            float             buttOutU{ 0.f };

            float             buttDressOutU{ 0.f };
            int               buttBody{ -1 };
            int               buttCi[2]{ -1, -1 };
            float             buttRow[2][7]{};
            float             buttSkin[2][7]{};
            float             buttK[2][4]{};
            std::shared_ptr<const BodyDiskCore::ButtHull> buttHull;
            std::uint32_t     buttHullVer{ 0 };

            std::uint32_t     waistStamp{ 0 }, waistReady{ 0 };

            std::uint32_t     hugReady{ 0 };
            std::uint64_t     hugHash{ 0 };
            std::uint32_t     hugCap[kAll]{};
            std::uint32_t     hugBust{ 0 };

            std::uint32_t     epStamp{ 0 };
        };

        bool ReadNeck(RE::hkpRigidBody* a_hk, HerList& a_out) {
            if (ReadList(a_hk, a_out)) return true;
            a_out = HerList{};
            auto* col = a_hk ? a_hk->GetCollidableRW() : nullptr;
            const RE::hkpShape* shape = col ? col->shape : nullptr;
            if (!shape || shape->type != RE::hkpShapeType::kCapsule) return false;
            auto* cap = static_cast<const RE::hkpCapsuleShape*>(shape);
            alignas(16) float va[4], vb[4];
            _mm_store_ps(va, cap->vertexA.quad);
            _mm_store_ps(vb, cap->vertexB.quad);
            constexpr float kToU = 1.f / kSkyrimToHavok;
            const float a[3] = { va[0] * kToU, va[1] * kToU, va[2] * kToU }, b[3] = { vb[0] * kToU, vb[1] * kToU, vb[2] * kToU };
            a_out.n = 1;
            return WcCoreFit::SetChild(a_out, 0, a, b, cap->radius * kToU);
        }

        bool FitNeck(BodyFit& f, std::string& a_why) {
            const HerList& h = f.her;
            f.caps.clear();
            f.skipped.clear();
            f.family = "her own neck list (copied AS IT STANDS)";
            f.resid = 0.f;
            f.generic = false;
            f.herN = h.n;
            f.breastOut = 0;
            f.skin = 0;
            for (int i = 0; i < h.n && i < WcCoreFit::kMaxChild && static_cast<int>(f.caps.size()) < WcCoreFit::kMaxFit; ++i) {
                if (!h.ok[i] || h.seed[i]) continue;
                Fitted fc;
                std::memcpy(fc.a, h.a[i], sizeof fc.a);
                std::memcpy(fc.b, h.b[i], sizeof fc.b);
                fc.r = h.r[i];
                fc.copyOf = i;
                fc.kind = i == 0 ? "neck back" : (i == 1 ? "neck front" : "neck");
                if (!(fc.r >= 0.2f && fc.r < 40.f) || Len(fc.a) > 80.f || Len(fc.b) > 80.f || Dist3(fc.a, fc.b) < WcCoreFit::kMinCapLenU) {
                    f.skipped += fmt::format("{}'{}' (her C{}, r {:.2f})", f.skipped.empty() ? "" : ", ", fc.kind, i, fc.r);
                    continue;
                }
                f.caps.push_back(fc);
                f.skin |= 1ULL << i;
            }
            if (f.caps.empty()) { a_why = "her neck list carries no usable capsule"; return false; }
            return true;
        }

        std::uint64_t WornSig(RE::Actor* a_actor, int& a_pieces, int& a_shapes, bool a_mix) {
            std::vector<PpbBreast::SkinMesh::WornPiece> pc;
            PpbBreast::SkinMesh::WornPieces(a_actor, nullptr, pc);
            std::uint64_t h = 1469598103934665603ULL;
            a_pieces = static_cast<int>(pc.size());
            a_shapes = 0;
            for (auto& p : pc) {
                const int           before = a_shapes;
                const std::uint64_t h2     = PpbBreast::SkinMesh::WornSigOf(p.d3.get(), (h ^ p.id) * 1099511628211ULL, a_shapes, a_mix);
                if (a_shapes > before) h = h2;
            }
            PpbBreast::SkinMesh::RetireWornPieces(pc);
            return h;
        }

        WcCoreFit::Layout LayoutOf(const CapsuleDescriptor::FamilyDesc* a_nf, int a_slot, HerList& a_her) {
            WcCoreFit::Layout                   L;
            const CapsuleDescriptor::SlotDesc& sd = a_nf->slots[a_slot];
            if (a_slot == 3) a_her.child15 = nullptr;
            for (int c = 0; sd.children && c < static_cast<int>(sd.count) && c < a_her.n && c < 64; ++c) {
                const CapsuleDescriptor::ChildDesc& cd = sd.children[c];
                a_her.seed[c] = (cd.flags & (CapsuleDescriptor::kSeed | CapsuleDescriptor::kPad)) != 0;
                if (a_slot == 3 && !a_her.child15 && (cd.flags & CapsuleDescriptor::kSeed) && a_her.listPtr)
                    a_her.child15 = static_cast<const RE::hkpListShape*>(a_her.listPtr)->childInfo[c].shape;
                if ((cd.flags & CapsuleDescriptor::kCollider) && cd.part == CapsuleDescriptor::BodyPart::Breast) L.breast |= 1ULL << c;
                switch (cd.role) {
                case CapsuleDescriptor::Role::BreastColliderLowerR: L.bustR  = c; break;
                case CapsuleDescriptor::Role::BreastColliderLowerL: L.bustL  = c; break;
                case CapsuleDescriptor::Role::ButtColliderMiddleR:  L.cheekR = c; break;
                case CapsuleDescriptor::Role::ButtColliderMiddleL:  L.cheekL = c; break;
                default: break;
                }
            }

            L.argonian = a_nf->id == CapsuleDescriptor::Family::ArgonianF || a_nf->id == CapsuleDescriptor::Family::ArgonianM;
            return L;
        }
        bool Capture(RE::Actor* a_actor, bool a_male, bool a_beast, bool a_wearer, Geometry& g, std::string& a_why) {
            g        = std::move(*std::make_unique<Geometry>());
            g.wearer = a_wearer;
            g.scale  = ObjectHold::WcBodyScale();
            g.headThird  = ObjectHold::WcHeadThirdOn();
            g.chestProud = ObjectHold::WcChestProudU();
            WcCoreFit::Extras x;
            x.headThird = g.headThird;
            const char* censusName = (ObjectHold::ShapeCensusOn() && a_actor) ? a_actor->GetDisplayFullName() : nullptr;

            bool layUnknown = false;
            const CapsuleDescriptor::FamilyDesc* lnf = a_actor ? CapsuleDescriptor::NewFamilyOf(a_actor, &layUnknown) : nullptr;
            g.rebuilt = lnf != nullptr;
            for (int k = 0; k < kBodies; ++k) {
                if (!ReadList(RagdollBody(a_actor, kDef[k].slot), g.body[k].her)) {
                    a_why = fmt::format("her {} ragdoll body carries no capsule list PPB can read (not a PPB list yet?)", kDef[k].label);
                    return false;
                }
                if (kDef[k].slot == 11) PelvisFollowUp(a_actor, g.body[k].her);
                if (kDef[k].slot == 4) BodyFollowUp(a_actor, 4, false, g.body[k].her);
                if (kDef[k].slot == 6) BodyFollowUp(a_actor, 6, false, g.body[k].her);
                if (kDef[k].slot == 11) HoodUp(a_actor, g.body[k].her);
                if (kDef[k].slot == 11) DressGateUp(a_actor, g.body[k].her);
                if (lnf) g.lay[k] = LayoutOf(lnf, kDef[k].slot, g.body[k].her);
                if (!WcCoreFit::FitBody(k, a_male, a_beast, a_wearer, g.scale, x, g.body[k], a_why, lnf ? &g.lay[k] : nullptr)) return false;

                if (censusName) GrabDiag::ShapeCensusNote(a_actor->GetFormID(), kDef[k].slot, g.body[k].her.listPtr, g.body[k].her.child15, censusName);
            }
            if (lnf) { g.bustCh[0] = g.lay[1].bustR; g.bustCh[1] = g.lay[1].bustL; }

            g.neckAsked = ObjectHold::WcNeckOn();
            if (g.neckAsked) {
                if (!ReadNeck(RagdollBody(a_actor, kDef[kNeck].slot), g.body[kNeck].her))
                    g.neckWhy = "her neck ragdoll body carries no capsule (list) PPB can read";
                else
                    g.neckRead = FitNeck(g.body[kNeck], g.neckWhy);
                if (lnf && g.neckRead)
                    for (auto& nc : g.body[kNeck].caps) {
                        const CapsuleDescriptor::ChildDesc* cd = CapsuleDescriptor::ChildIn(lnf, 7, false, nc.copyOf);
                        if (cd && cd->name) nc.kind = cd->name;
                    }
                if (censusName && g.body[kNeck].her.listPtr)
                    GrabDiag::ShapeCensusNote(a_actor->GetFormID(), kDef[kNeck].slot, g.body[kNeck].her.listPtr, nullptr, censusName);
                g.neck = g.neckRead;

                if (g.neckRead) {
                    for (auto& c : g.body[kNeck].caps) c.r += kNeckPadU;
                    g.body[kNeck].family = "her own neck list (copied AS IT STANDS) + 1 u on every radius";
                }
            }

            g.worn.level = KidNow(a_actor) ? 0 : ObjectHold::WcWornLevel();
            if (g.worn.level > 0) {
                g.worn.reach = ObjectHold::WcWornReachU();
                if (g.worn.level >= 4) {
                    g.worn.skinMode = ObjectHold::WcWornSkinOn() ? 1 : 0;
                    g.worn.sinkW    = ObjectHold::WcWornSinkW();
                    g.worn.f6       = ObjectHold::WcWornF6();
                    g.worn.grooveU  = ObjectHold::WcWornGrooveU();
                    g.worn.plate    = ObjectHold::WcWornPlate();
                    g.worn.fwd      = ObjectHold::WcWornForward();
                    g.worn.data     = (DataFamilyOf(a_actor) && ObjectHold::WcWornDataOn()) ? 1 : 0;
                    g.worn.mixShare = ObjectHold::WcWornMixShare();
                    g.worn.shapeXf  = ObjectHold::WcWornShapeXfOn() ? (ObjectHold::WcWornShapeXfTrunkOn() ? (ObjectHold::WcWornShapeXfVoteOn() ? 3 : 2) : 1) : 0;
                    g.worn.topDrop  = ObjectHold::WcWornChainTopDropU();
                    g.worn.stepRule = ObjectHold::WcWornStepRule();
                    g.worn.capOwn   = ObjectHold::WcWornCapOwn();
                    g.worn.growShare = ObjectHold::WcWornGrowShare();
                    g.worn.rigUnder  = ObjectHold::WcWornRigUnderOn() ? 1 : 0;
                    g.worn.beltBand  = ObjectHold::WcWornBeltBandOn() ? 1 : 0;
                    g.worn.beltBandU = g.worn.beltBand ? ObjectHold::WcWornBeltBandU() : 0.f;
                    g.worn.hug       = RigWorld::HugActMaskOf(a_actor ? a_actor->GetFormID() : 0u);
                }
                g.worn.sig   = WornSig(a_actor, g.worn.pieces, g.worn.shapes, g.worn.mixShare > 0.f);
            }

            for (int k = 0; k < kBodies; ++k) {
                BodyFit& f = g.body[k];
                if (!f.addOn) continue;
                auto* base = a_actor ? a_actor->GetActorBase() : nullptr;
                int   n    = 0;
                float ca[3], cb[3], cr = 0.f;
                for (int c = 0; base && c < kMaxChild; ++c) n += ObjectHold::NpcCapOverride(base->GetFormID(), kDef[k].slot, c, ca, cb, &cr) ? 1 : 0;
                if (base) n += ObjectHold::NpcCapRoleCount(base->GetFormID(), kDef[k].slot);
                f.addOnNpcCap = n;
            }
            return true;
        }

        std::int8_t g_thighRank[WcData::kFamilyCount][64];
        bool        g_thighRanked = false;
        int ThighRankOf(const WcData::FamilyData* a_wf, int a_row) {
            if (!g_thighRanked || !a_wf || a_wf->child || a_row < 0 || a_row >= 64) return -1;
            const std::ptrdiff_t i = a_wf - WcData::kFamilies;
            return (i >= 0 && i < WcData::kFamilyCount) ? g_thighRank[i][a_row] : -1;
        }

        int OwnerOf(const WcData::Row& a_row) {
            return a_row.owner == CapsuleDescriptor::BodyPart::None     ? V8Rule::kOwnerNone
                 : a_row.owner == CapsuleDescriptor::BodyPart::Breast   ? V8Rule::kOwnerBreast
                 : a_row.owner == CapsuleDescriptor::BodyPart::Butt     ? V8Rule::kOwnerButt
                 : a_row.owner == CapsuleDescriptor::BodyPart::Tail     ? V8Rule::kOwnerTail
                 : a_row.owner == CapsuleDescriptor::BodyPart::Shlong   ? V8Rule::kOwnerShlong
                                                                        : V8Rule::kOwnerOther;
        }

        std::uint32_t HugClassOfRow(const WcData::FamilyData* a_wf, int a_row) {
            if (!a_wf || a_row < 0 || a_row >= a_wf->rowCount) return 0u;
            const WcData::Row& row = a_wf->rows[a_row];
            const int          slot = WcData::kNodes[row.node].slot;
            return V8Rule::HugClassOf(slot, OwnerOf(row), row.side, (row.flags & WcData::kGrowShare) != 0, slot == 8 ? ThighRankOf(a_wf, a_row) : -1, a_wf->child);
        }

        std::uint64_t HugAsksOf(RE::Actor* a_actor, const WcData::FamilyData* a_wf, bool a_kid, std::vector<RigWorld::HugAsk>* a_out) {
            if (a_out) a_out->clear();
            if (!a_actor || !a_wf || a_wf->child || a_kid) return 0;
            std::uint64_t h = 0;
            RigWorld::HugRowsOf(a_actor->GetFormID(), a_out, &h);

            const int lv = ObjectHold::RwHugRowsFitLevel();
            const int st = V8Rule::SkinFitAllowed(lv) ? ObjectHold::RwHugFitStyle() : 0;
            if (h) h = ((h ^ static_cast<std::uint64_t>(lv + 1 + 16 * st)) * 1099511628211ull) | 1ull;
            return h;
        }
        const RigWorld::HugAsk* HugAskFor(const std::vector<RigWorld::HugAsk>& a_asks, const char* a_roleId) {
            for (const auto& a : a_asks)
                if (V8Rule::NameIs(a.name, a_roleId)) return &a;
            return nullptr;
        }

        void SayNotHugRows(const WcData::FamilyData* a_wf, const std::vector<RigWorld::HugAsk>& a_asks) {
            static std::unordered_set<std::string> s_said;
            for (const auto& a : a_asks) {
                int ri = -1;
                for (int r = 0; r < a_wf->rowCount && ri < 0; ++r)
                    if (V8Rule::NameIs(a.name, a_wf->rows[r].roleId)) ri = r;
                if (ri >= 0 && HugClassOfRow(a_wf, ri) != 0u) continue;
                const std::string key = fmt::format("{}|{}", a_wf->key, a.name);
                if (!s_said.insert(key).second) continue;
                logger::warn("HUGROW: '{}' (inset {:.2f}) is not a hug row of {} - {} - ignored (said once per family and name)", a.name, a.insetU, a_wf->key,
                             ri >= 0 ? "a row of hers PPB could not class (its thigh rank is not known)" : "her family's table carries no such row");
            }
        }

        std::string HugRowText(const char* a_role, std::uint32_t a_cls, float a_inset, int a_hslot, bool a_fit, const GrabDiag::WcRowNote& n, float a_rNow) {
            std::string s = fmt::format("{} ({}, inset {:.2f} u): never grown{}", a_role, V8Rule::ClassName(a_cls), a_inset,
                                        a_cls == V8Rule::kClsButt ? " or dressed onto her armour" : a_cls == V8Rule::kClsBreast ? " (her bare-chest size)" : "");
            if (n.skinTried) {
                s += n.skinFit ? fmt::format(" - FITTED to her skin ({}, style {}) r {:.2f} -> {:.2f} bind, her skin most-out {:+.2f} -> {:+.2f} u, her footprint {:.2f} u under "
                                             "its surface (p50)", BodyDiskCore::SkinKindName(n.skinKind), n.skinStyle, n.skinDataR, n.skinFitR, n.skinOutData, n.skinOut, n.skinIn) +
                                     (n.skinStyle == 2 ? fmt::format(" (AT HER SKIN {:.2f}, her ragdoll floor {:.2f}: {})", n.skinSkinR, n.skinFloorR,
                                                                     BodyDiskCore::SkinFloorHitText(n.skinFloorHit))
                                                       : std::string())
                       : n.skinLast ? fmt::format(" - skin fit ({}, style {}) not landed ({}): standing on its last fit r {:.2f} bind ({})",
                                                  BodyDiskCore::SkinKindName(n.skinKind), n.skinStyle, n.skinWhy ? n.skinWhy : "?", n.lastR, n.lastSrc ? n.lastSrc : "?")
                               : fmt::format(" - skin fit ({}, style {}) not landed ({}): its naked size", BodyDiskCore::SkinKindName(n.skinKind), n.skinStyle,
                                             n.skinWhy ? n.skinWhy : "?");
            } else if (a_cls == V8Rule::kClsButt && a_fit) {
                s += n.buttFit ? fmt::format(" - FITTED (back) x{:.3f}, outside her outline {:+.2f} u bind, her back within 0.5 u {:.0f} %", n.buttS, n.buttOut, n.buttContact)
                       : n.buttLast ? fmt::format(" - not fitted yet ({}): standing on its last fit r {:.2f} bind ({})", n.buttWhy ? n.buttWhy : "?", n.lastR,
                                                  n.lastSrc ? n.lastSrc : "?")
                               : fmt::format(" - not fitted ({}): its group row", n.buttWhy ? n.buttWhy : "?");
            } else if (a_fit && a_hslot >= 0) {
                if (n.hipNamed && n.hipFit)
                    s += fmt::format(" - FITTED ({}, hip slot {}) r {:.2f} -> {:.2f} bind, outside her outline {:+.2f} -> {:+.2f} u, its footprint within 0.5 u {:.0f} -> {:.0f} %",
                                     V8Rule::HipSlotIsFront(a_hslot) ? "front" : "side", a_hslot, n.hipDataR, n.hipFitR, n.hipOutData, n.hipFitR > 0.f ? n.hipOut : 0.f,
                                     n.hipContactData, n.hipContactFit);
                else
                    s += n.hipLast ? fmt::format(" - not fitted yet ({}): standing on its last fit r {:.2f} bind ({})", n.hipWhy ? n.hipWhy : "?", n.lastR,
                                                 n.lastSrc ? n.lastSrc : "?")
                                   : fmt::format(" - not fitted yet ({}): its naked size", n.hipWhy ? n.hipWhy : (n.hipPending ? "fitting on the worker" : "?"));
            } else if (a_hslot >= 0 || a_cls == V8Rule::kClsButt) {
                s += fmt::format(" - kept from growing only (rwHugRowsFit {})", ObjectHold::RwHugRowsFitLevel());
            } else if (a_cls == V8Rule::kClsHead) {
                s += " - nothing to change: PPB never grows her head rows";
            } else {
                s += " - kept from growing only (PPB holds no outline there)";
            }
            return s + fmt::format(" | r now {:.2f} u", a_rNow);
        }
        void SayHugRows(RE::Actor* a_actor, const char* a_part, const std::string& a_txt) {
            if (a_txt.empty()) return;
            const char*       nm   = a_actor ? a_actor->GetName() : nullptr;
            const std::string line = fmt::format("HUGROW {:08X} '{}' {} (RWAPI v8 slot 21, rwHugRowsFit {}): {}", a_actor ? a_actor->GetFormID() : 0u, nm ? nm : "?",
                                                 a_part, ObjectHold::RwHugRowsFitLevel(), a_txt);
            if (TestSeq::Running()) logger::info("{}", line);
            else logger::debug("{}", line);
        }

        struct HugTook {
            char         name[24];
            std::uint8_t taken;
        };
        struct HugTookRec {
            std::uint64_t        coreHash{ 0 }, limbHash{ 0 };
            std::vector<HugTook> core, limb;
        };
        std::unordered_map<std::uint32_t, HugTookRec> g_hugTook;

        bool HugButtPending(const char* a_why) { return a_why && std::strncmp(a_why, "fitting on the worker", 21) == 0; }
        void HugTookAdd(std::vector<HugTook>& a_v, const char* a_role, std::uint32_t a_cls, int a_hslot, bool a_fit, const GrabDiag::WcRowNote& n) {
            HugTook t{};
            std::strncpy(t.name, a_role ? a_role : "", sizeof t.name - 1);
            t.taken = static_cast<std::uint8_t>(V8Rule::TakenOf(a_cls, a_hslot, a_fit, n.hipNamed && n.hipFit, n.hipPending, n.buttFit, HugButtPending(n.buttWhy),
                                                                n.skinTried, n.skinFit, n.skinPending));
            a_v.push_back(t);
        }
        void HugTookCommit(RE::Actor* a_actor, bool a_limb, std::uint64_t a_hash, std::vector<HugTook>& a_v) {
            if (!a_actor) return;
            const std::uint32_t id = a_actor->GetFormID();
            if (!a_hash) {
                const auto it = g_hugTook.find(id);
                if (it == g_hugTook.end()) return;
                (a_limb ? it->second.limbHash : it->second.coreHash) = 0;
                (a_limb ? it->second.limb : it->second.core).clear();
                if (!it->second.coreHash && !it->second.limbHash) g_hugTook.erase(it);
                return;
            }
            HugTookRec& r = g_hugTook[id];
            (a_limb ? r.limbHash : r.coreHash) = a_hash;
            (a_limb ? r.limb : r.core)         = std::move(a_v);
        }
        constexpr std::uint32_t kHugReadyCore = 0xCF0u;
        constexpr std::uint32_t kHugReadyLimb = 0x30Fu;

        std::uint32_t HugReadyOf(RE::Actor* a_actor, bool a_limb) {
            return (GrabDiag::WcHugFitReady(a_actor) & (a_limb ? kHugReadyLimb : kHugReadyCore)) | GrabDiag::WcSkinFitStamp(a_actor, a_limb);
        }

        bool FamMale(const WcData::FamilyData* a_wf) {
            const char*       k = a_wf ? a_wf->key : nullptr;
            const std::size_t n = k ? std::strlen(k) : 0;
            return n >= 2 && k[n - 2] == '_' && k[n - 1] == 'M';
        }

        bool SkinFloorWanted(int a_skind) {
            return a_skind > 0 && a_skind != BodyDiskCore::kSkinTrunkFront && a_skind != BodyDiskCore::kSkinTrunkSide && ObjectHold::RwHugFitStyle() == 2;
        }
        const char* FloorNameOf(const CapsuleDescriptor::FamilyDesc* a_f, int a_slot, bool a_left, int a_c) {
            if (!a_f || a_slot < 0 || a_slot > 11 || a_c < 0) return nullptr;
            const CapsuleDescriptor::SlotDesc& sd = a_left ? a_f->slotsL[a_slot] : a_f->slots[a_slot];
            return (sd.children && a_c < static_cast<int>(sd.count)) ? sd.children[a_c].name : nullptr;
        }
        __declspec(noinline) BodyDiskCore::SkinFloor SkinFloorOfList(const HerList& a_h, const float a_rowA[3], const float a_rowB[3], RE::Actor* a_actor) {
            bool ok[kMaxChild]{};
            for (int c = 0; c < a_h.n && c < kMaxChild; ++c) ok[c] = a_h.ok[c] && !a_h.seed[c];
            return BodyDiskCore::SkinFloorOf(a_rowA, a_rowB, a_h.n < kMaxChild ? a_h.n : kMaxChild, a_h.a, a_h.b, a_h.r, ok, GrabDiag::CapsuleScaleOf(a_actor));
        }
        int HipRankOf(const WcData::FamilyData* a_wf, int a_row);

        void EpRowsOf(const WcData::FamilyData* a_wf, const std::vector<RigWorld::HugAsk>& a_hug, std::vector<GrabDiag::EpRowIn>& a_out) {
            a_out.clear();
            if (!a_wf || a_wf->child) return;
            struct Bn { int slot; bool left; };
            static constexpr Bn kBones[6] = { { 4, false }, { 5, false }, { 6, false }, { 11, false }, { 8, false }, { 8, true } };
            for (const Bn& bn : kBones) {
                const WcData::Bone* bo = WcData::BoneOf(*a_wf, bn.slot, bn.left);
                for (int i = 0; bo && i < bo->count; ++i) {
                    const int          ri    = bo->first + i;
                    const WcData::Row& row   = a_wf->rows[ri];
                    const int          owner = row.owner == CapsuleDescriptor::BodyPart::None ? 0 : row.owner == CapsuleDescriptor::BodyPart::Breast ? 1
                                             : row.owner == CapsuleDescriptor::BodyPart::Butt ? 2 : -1;
                    if (owner < 0) continue;
                    GrabDiag::EpRowIn e;
                    e.row    = ri;
                    e.slot   = bn.slot;
                    e.region = row.region;
                    e.owner  = owner;
                    e.side   = row.side;
                    e.role   = row.roleId;
                    std::memcpy(e.a, row.a, sizeof e.a);
                    std::memcpy(e.b, row.b, sizeof e.b);
                    e.r = row.r;
                    int kind = -1;
                    if (bn.slot == 4 && owner == 0) kind = row.side == 'C' ? WcEpFit::kCentreV : (row.side == 'R' && (row.flags & WcData::kGrowShare)) ? WcEpFit::kSide : -1;
                    else if (bn.slot == 5 && owner == 0 && row.side == 'R') kind = WcEpFit::kSide;
                    else if (bn.slot == 11 && owner == 0 && row.region == BodyScale::kWaist && row.side == 'C') kind = WcEpFit::kCentreBar;
                    else if (bn.slot == 11 && owner == 2 && row.side == 'R') kind = WcEpFit::kButt;
                    else if (bn.slot == 8 && !bn.left && owner == 0 && row.side == 'R' && HipRankOf(a_wf, ri) >= 0) kind = WcEpFit::kSide;
                    e.kind = kind;
                    if (kind >= 0 && !a_hug.empty())
                        if (const RigWorld::HugAsk* h = HugAskFor(a_hug, row.roleId)) e.inset = V8Rule::InsetOf(h->insetU);
                    a_out.push_back(e);
                }
            }

            const auto bindOf = [](int a_slot, char a_side, const float p[3], float o[3]) {
                const BodyDiskCore::RingFrame& f = a_slot == 11 ? BodyDiskCore::kRingRt[3] : a_slot == 4 ? BodyDiskCore::kRingRt[0] : a_slot == 5 ? BodyDiskCore::kRingRt[1]
                                                 : a_slot == 6 ? BodyDiskCore::kRingRt[2] : BodyDiskCore::kThighRt[a_side == 'L' ? 1 : 0];
                BodyDiskCore::RingToBind(f, p, o);
            };
            for (auto& e : a_out) {
                if (e.kind < 0 || e.side != 'R') continue;
                float RA[3], RB[3];
                bindOf(e.slot, 'R', e.a, RA);
                bindOf(e.slot, 'R', e.b, RB);
                double bd = 1e30;
                for (const auto& f : a_out) {
                    if (f.side != 'L' || f.slot != e.slot || f.owner != e.owner) continue;
                    if (e.slot == 4 && (a_wf->rows[f.row].flags & WcData::kGrowShare) == 0) continue;
                    if (e.slot == 11 && e.owner == 0) continue;
                    if (e.slot == 8 && HipRankOf(a_wf, f.row) != HipRankOf(a_wf, e.row)) continue;
                    float LA[3], LB[3];
                    bindOf(f.slot, 'L', f.a, LA);
                    bindOf(f.slot, 'L', f.b, LB);
                    const double d = std::sqrt((RA[0] + LA[0]) * (RA[0] + LA[0]) + (RA[1] - LA[1]) * (RA[1] - LA[1]) + (RA[2] - LA[2]) * (RA[2] - LA[2])) +
                                     std::sqrt((RB[0] + LB[0]) * (RB[0] + LB[0]) + (RB[1] - LB[1]) * (RB[1] - LB[1]) + (RB[2] - LB[2]) * (RB[2] - LB[2]));
                    if (d < bd) { bd = d; e.twinRow = f.row; }
                }
            }
        }
        bool CaptureData(RE::Actor* a_actor, const WcData::FamilyData* a_wf, bool a_wearer, Geometry& g, std::string& a_why) {
            const bool kid = KidNow(a_actor);
            g            = std::move(*std::make_unique<Geometry>());
            g.wearer     = a_wearer;
            g.scale      = ObjectHold::WcBodyScale();
            g.headThird  = ObjectHold::WcHeadThirdOn();
            g.chestProud = ObjectHold::WcChestProudU();
            g.rebuilt    = true;
            g.data       = true;
            g.famKey     = a_wf->key;

            if (a_actor) {
                GrabDiag::WcGroupNote gn;
                GrabDiag::WcGroupOf(a_actor->GetFormID(), gn);
                g.rsSeq   = GrabDiag::ReShapeSeqOf(a_actor->GetFormID());
                g.grpSeq  = gn.seq;
                g.comBits = GrabDiag::WcComBits(a_actor);
                g.buttVer = GrabDiag::WcButtStamp(a_actor, &g.buttOutU, &g.buttDressOutU);
                g.waistStamp = GrabDiag::WcWaistStamp(a_actor, &g.waistReady);
            }

            std::vector<RigWorld::HugAsk> hugAsks;
            g.hugHash = HugAsksOf(a_actor, a_wf, kid, &hugAsks);
            std::string hugTxt;
            std::vector<HugTook> hugTook;
            if (!hugAsks.empty()) SayNotHugRows(a_wf, hugAsks);
            bool unknown = false;
            const CapsuleDescriptor::FamilyDesc* lnf = a_actor ? CapsuleDescriptor::NewFamilyOf(a_actor, &unknown) : nullptr;
            if (!lnf || lnf->id != a_wf->id) { a_why = "her rebuilt family did not resolve to the table's"; return false; }

            const bool epOn = !kid && ObjectHold::WcEpFitOn();
            if (a_actor) {
                std::vector<GrabDiag::EpRowIn> epRows;
                if (epOn) EpRowsOf(a_wf, hugAsks, epRows);
                GrabDiag::WcEpFitEnsure(a_actor, epRows.data(), static_cast<int>(epRows.size()), a_wf->key, static_cast<int>(a_wf->rowCount));
            }
            g.neckAsked = ObjectHold::WcNeckOn();

            const int bustMode = kid ? 0 : ObjectHold::WcBreastRows();
            g.bustMode = 0;
            g.bustN    = 0;
            g.bustSide = false;
            GrabDiag::WcRowNote nAny, nCom, nBreast, nButt;
            bool  haveAny = false, haveCom = false, haveBreast = false, haveButt = false, breastRows = false, buttRows = false;
            GrabDiag::WcRowNote nButt2;
            bool  haveButt2 = false;
            float qReg[BodyScale::kRegionCount]{}, headRatio = 1.f;
            bool  qSeen[BodyScale::kRegionCount]{};
            int   ringMode = 0;
            bool  ringProfAny = false;
            for (int k = 0; k < kAll; ++k) {
                BodyFit&  f    = g.body[k];
                const int slot = kDef[k].slot;
                if (k < kBodies) {
                    if (!ReadList(RagdollBody(a_actor, slot), f.her)) {
                        a_why = fmt::format("her {} ragdoll body carries no capsule list PPB can read", kDef[k].label);
                        return false;
                    }
                    if (slot == 11) PelvisFollowUp(a_actor, f.her);
                    if (slot == 4) BodyFollowUp(a_actor, 4, false, f.her);
                    if (slot == 6) BodyFollowUp(a_actor, 6, false, f.her);
                    if (slot == 11) HoodUp(a_actor, f.her);
                    if (slot == 11) DressGateUp(a_actor, f.her);
                    g.lay[k] = LayoutOf(lnf, slot, f.her);
                } else {
                    if (!g.neckAsked) continue;
                    ReadNeck(RagdollBody(a_actor, slot), f.her);
                }
                f.caps.clear();
                f.skipped.clear();
                f.family    = "her family's World Collider rows (WorldColliderData.inc), sized like her ragdoll capsules";
                f.resid     = 0.f;
                f.generic   = false;
                f.herN      = f.her.n;
                f.breastOut = 0;
                f.skin      = 0;
                const WcData::Bone* bo = WcData::BoneOf(*a_wf, slot, false);
                int top[2] = { -1, -1 };
                for (int i = 0; k == 1 && bo && i < bo->count; ++i) {
                    const WcData::Row& row = a_wf->rows[bo->first + i];
                    if (row.owner != CapsuleDescriptor::BodyPart::None) continue;
                    const auto zOf = [&](int a_i) { return a_wf->rows[bo->first + a_i].a[2] + a_wf->rows[bo->first + a_i].b[2]; };
                    if (top[0] < 0 || zOf(i) > zOf(top[0])) { top[1] = top[0]; top[0] = i; }
                    else if (top[1] < 0 || zOf(i) > zOf(top[1])) top[1] = i;
                }
                for (int i = 0; bo && i < bo->count; ++i) {
                    const WcData::Row& row   = a_wf->rows[bo->first + i];
                    const int          owner = row.owner == CapsuleDescriptor::BodyPart::None ? 0 : row.owner == CapsuleDescriptor::BodyPart::Breast ? 1
                                             : row.owner == CapsuleDescriptor::BodyPart::Butt ? 2 : -1;
                    if (owner < 0) continue;
                    if (owner != 0 && kid) continue;
                    breastRows = breastRows || owner == 1;
                    buttRows   = buttRows || owner == 2;
                    if (owner == 1 && a_wearer && bustMode < 1) continue;
                    Fitted fc;
                    std::memcpy(fc.a, row.a, sizeof fc.a);
                    std::memcpy(fc.b, row.b, sizeof fc.b);
                    fc.r      = row.r;
                    fc.kind   = row.roleId;
                    fc.copyOf = -1;
                    GrabDiag::WcRowNote rn;

                    const int waistSlot = (!kid && slot == 4 && owner == 0 && (row.flags & WcData::kGrowShare) && (row.side == 'R' || row.side == 'L'))
                                              ? (row.side == 'L' ? 5 : 4) : -1;

                    const std::uint32_t     hcls  = hugAsks.empty() ? 0u : V8Rule::HugClassOf(slot, owner, row.side, (row.flags & WcData::kGrowShare) != 0, -1, kid);
                    const RigWorld::HugAsk* hask  = hcls ? HugAskFor(hugAsks, row.roleId) : nullptr;
                    const int               hslot = hask ? V8Rule::NamedHipSlot(hcls, row.side, -1, waistSlot, -1) : -1;

                    const int               skind = (hask && V8Rule::SkinFitAllowed(ObjectHold::RwHugRowsFitLevel())) ? V8Rule::SkinKindOf(hcls, FamMale(a_wf)) : 0;
                    const bool              hfit  = hask && V8Rule::FitAllowed(ObjectHold::RwHugRowsFitLevel(), hslot, owner == 2) && skind == 0;
                    const int               hipSl = (hfit && hslot >= 0) ? hslot : waistSlot;

                    BodyDiskCore::SkinFloor sfl;
                    const char*             sfn = nullptr;
                    if (SkinFloorWanted(skind)) {
                        sfl = SkinFloorOfList(f.her, row.a, row.b, a_actor);
                        sfn = sfl.child >= 0 ? FloorNameOf(lnf, slot, false, sfl.child) : nullptr;
                    }
                    if (!GrabDiag::WcRowSize(a_actor, slot, row.region, owner, row.side, fc.a, fc.b, fc.r, &rn, hipSl, hipSl >= 0 ? row.roleId : nullptr, false, hfit,
                                             hask ? V8Rule::OutUOf(hask->insetU) : 0.f, skind, skind ? ObjectHold::RwHugFitStyle() : 0, hcls, row.roleId, sfl.r, sfn,
                                             epOn ? bo->first + i : -1)) {
                        a_why = "no actor";
                        return false;
                    }
                    fc.r *= g.scale;

                    const float d[3] = { fc.b[0] - fc.a[0], fc.b[1] - fc.a[1], fc.b[2] - fc.a[2] };
                    bool        ok   = std::isfinite(fc.r) && fc.r >= 0.2f && fc.r < 40.f && Len(d) >= WcCoreFit::kMinCapLenU;
                    for (int c = 0; c < 3; ++c) ok = ok && std::isfinite(fc.a[c]) && std::isfinite(fc.b[c]);
                    if (owner == 1 && a_wearer && bustMode >= 1) {
                        if (!ok || Len(fc.a) > 80.f || Len(fc.b) > 80.f || g.bustN >= 6) {
                            f.skipped += fmt::format("{}'{}' (r {:.2f})", f.skipped.empty() ? "" : ", ", row.roleId, fc.r);
                            continue;
                        }
                        const int j = g.bustN++;
                        g.bustSideOf[j] = row.side;
                        std::memcpy(g.bustA[j], fc.a, sizeof fc.a);
                        std::memcpy(g.bustB[j], fc.b, sizeof fc.b);
                        g.bustR[j]   = fc.r;
                        g.bustCap[j] = -1;
                        g.bustSide   = true;
                        if (hask) {
                            g.hugBust |= 1u << j;
                            hugTxt += fmt::format("{}{}", hugTxt.empty() ? "" : " | ", HugRowText(row.roleId, hcls, hask->insetU, hslot, hfit, rn, fc.r));
                            HugTookAdd(hugTook, row.roleId, hcls, hslot, hfit, rn);
                        }
                        if (!haveBreast) { nBreast = rn; haveBreast = true; }
                        continue;
                    }
                    if (!ok || Len(fc.a) > 80.f || Len(fc.b) > 80.f || static_cast<int>(f.caps.size()) >= WcCoreFit::kMaxFit) {
                        f.skipped += fmt::format("{}'{}' (r {:.2f})", f.skipped.empty() ? "" : ", ", row.roleId, fc.r);
                        continue;
                    }
                    const int ci = static_cast<int>(f.caps.size());
                    g.dataKind[k][ci] = k == 1 ? (owner == 1 ? (row.side == 'L' ? WcCoreFit::kWkBustL : WcCoreFit::kWkBustR)
                                                 : (i == top[0] || i == top[1]) ? WcCoreFit::kWkGirdle : WcCoreFit::kWkRib)
                                      : k == 2 ? WcCoreFit::kWkMiddle : k == 3 ? WcCoreFit::kWkLower : k == kNeck ? WcCoreFit::kWkNeck : WcCoreFit::kWkOther;
                    g.dataTarget[k][ci] = (row.flags & WcData::kArmourShell) != 0;
                    g.dataShare[k][ci]  = (row.flags & WcData::kGrowShare) != 0;
                    if (owner == 1 && bustMode >= 1 && g.bustN < 6) {
                        g.dataTarget[k][ci] = true;
                        const int j = g.bustN++;
                        g.bustSideOf[j] = row.side;
                        std::memcpy(g.bustA[j], fc.a, sizeof fc.a);
                        std::memcpy(g.bustB[j], fc.b, sizeof fc.b);
                        g.bustR[j]   = fc.r;
                        g.bustCap[j] = ci;
                    }
                    f.caps.push_back(fc);
                    if (hask) {
                        g.hugCap[k] |= 1u << ci;
                        hugTxt += fmt::format("{}{}", hugTxt.empty() ? "" : " | ", HugRowText(row.roleId, hcls, hask->insetU, hslot, hfit, rn, fc.r));
                        HugTookAdd(hugTook, row.roleId, hcls, hslot, hfit, rn);
                    }

                    if (owner == 2 && !hask && ((g.buttVer >> 30) & 1u) != 0u && rn.buttFit && rn.buttHull && (row.side == 'R' || row.side == 'L')) {
                        const int si = row.side == 'L' ? 1 : 0;
                        g.buttBody   = k;
                        g.buttCi[si] = ci;
                        std::memcpy(g.buttRow[si], rn.buttData, sizeof g.buttRow[si]);
                        std::memcpy(g.buttSkin[si], rn.buttSkin, sizeof g.buttSkin[si]);
                        std::memcpy(g.buttK[si], rn.buttK, sizeof g.buttK[si]);
                        g.buttHull    = rn.buttHull;
                        g.buttHullVer = rn.buttHullVer;
                    }

                    if (!haveAny) { nAny = rn; haveAny = true; }
                    const bool com = slot == 11 && row.region == BodyScale::kWaist && owner == 0;
                    if (com && !haveCom) { nCom = rn; haveCom = true; }
                    if (owner == 1 && !haveBreast) { nBreast = rn; haveBreast = true; }
                    if (owner == 2 && !haveButt) { nButt = rn; haveButt = true; }
                    else if (owner == 2 && !haveButt2) { nButt2 = rn; haveButt2 = true; }
                    if (!com && owner == 0 && row.region >= 0 && row.region < BodyScale::kRegionCount && !qSeen[row.region]) {
                        qSeen[row.region] = true;
                        qReg[row.region]  = rn.q;
                    }
                    if (slot == 3) headRatio = rn.headRatio;
                    if (rn.ring) { ringMode = rn.ring; ringProfAny = ringProfAny || rn.ringProf; }
                }
                if (k == kNeck) {
                    g.neckRead = !f.caps.empty();
                    g.neck     = g.neckRead;
                    if (!g.neck) g.neckWhy = "her family's table carries no usable neck row";
                } else if (f.caps.empty()) {
                    a_why = fmt::format("her family's table gave her {} no usable row", kDef[k].label);
                    return false;
                }
            }
            g.bustCh[0] = g.lay[1].bustR;
            g.bustCh[1] = g.lay[1].bustL;

            g.worn.level = KidNow(a_actor) ? 0 : ObjectHold::WcWornLevel();
            if (g.worn.level > 0) {
                g.worn.reach = ObjectHold::WcWornReachU();
                if (g.worn.level >= 4) {
                    g.worn.skinMode = ObjectHold::WcWornSkinOn() ? 1 : 0;
                    g.worn.sinkW    = ObjectHold::WcWornSinkW();
                    g.worn.f6       = ObjectHold::WcWornF6();
                    g.worn.grooveU  = ObjectHold::WcWornGrooveU();
                    g.worn.plate    = ObjectHold::WcWornPlate();
                    g.worn.fwd      = ObjectHold::WcWornForward();
                    g.worn.data     = ObjectHold::WcWornDataOn() ? 1 : 0;
                    g.worn.mixShare = ObjectHold::WcWornMixShare();
                    g.worn.shapeXf  = ObjectHold::WcWornShapeXfOn() ? (ObjectHold::WcWornShapeXfTrunkOn() ? (ObjectHold::WcWornShapeXfVoteOn() ? 3 : 2) : 1) : 0;
                    g.worn.topDrop  = ObjectHold::WcWornChainTopDropU();
                    g.worn.stepRule = ObjectHold::WcWornStepRule();
                    g.worn.capOwn   = ObjectHold::WcWornCapOwn();
                    g.worn.growShare = ObjectHold::WcWornGrowShare();
                    g.worn.rigUnder  = ObjectHold::WcWornRigUnderOn() ? 1 : 0;
                    g.worn.beltBand  = ObjectHold::WcWornBeltBandOn() ? 1 : 0;
                    g.worn.beltBandU = g.worn.beltBand ? ObjectHold::WcWornBeltBandU() : 0.f;
                    g.worn.hug       = RigWorld::HugActMaskOf(a_actor ? a_actor->GetFormID() : 0u);
                }
                g.worn.sig = WornSig(a_actor, g.worn.pieces, g.worn.shapes, g.worn.mixShare > 0.f);
            }
            const auto qTxt = [&](int a_r) { return qSeen[a_r] ? fmt::format("x{:.3f}", qReg[a_r]) : std::string("-"); };

            const std::string com = !haveCom ? std::string("com: no WcCom row")
                                  : !nCom.aboutSpn0 ? std::string(ObjectHold::ComReShapeOn() ? "com: anchor (comReShapeMen 0)" : "com: anchor (comReShape 0)")
                                  : !nCom.qOk ? std::string("com: anchor (waist not latched)")
                                              : fmt::format("com x{:.3f} (waist, about Spn0{})", nCom.q, nCom.kept ? "; KEPT full read" : "");
            const auto grp = [](const char* a_what, bool a_rows, bool a_have, const GrabDiag::WcRowNote& a_n) {
                return !a_rows || !a_have ? fmt::format("{} group: none", a_what)
                     : !a_n.groupDressed  ? fmt::format("{} group: not dressed yet", a_what)
                                          : fmt::format("{} group k {:.3f} T ({:+.2f} {:+.2f} {:+.2f}){}", a_what, a_n.groupK, a_n.groupT[0], a_n.groupT[1], a_n.groupT[2],
                                                        a_n.bigR != 1.f ? fmt::format(" radii x{:.3f} (breastBigR {:.2f})", a_n.groupK * a_n.bigR,
                                                                                      ObjectHold::BreastBigR())
                                                                        : std::string());
            };

            const auto buttTxt = [&]() {
                if (!buttRows || !haveButt || !ObjectHold::WcButtFitOn()) return grp("butt", buttRows, haveButt, nButt);
                const auto one = [](const GrabDiag::WcRowNote& a_n) {
                    return a_n.buttFit ? fmt::format("{} x{:.3f} moved ({:+.2f} {:+.2f} {:+.2f}) u turned {:+.1f}/{:+.1f} deg, out {:+.2f} u, {:.0f} % on her", a_n.buttSide ? a_n.buttSide : '?',
                                                     a_n.buttS, a_n.buttT[0], a_n.buttT[1], a_n.buttT[2], a_n.buttPitch, a_n.buttYaw, a_n.buttOut, a_n.buttContact)
                                       : fmt::format("{} NOT fitted ({})", a_n.buttSide ? a_n.buttSide : '?', a_n.buttWhy ? a_n.buttWhy : "?");
                };
                if (!nButt.buttFit && (!haveButt2 || !nButt2.buttFit))
                    return grp("butt", buttRows, haveButt, nButt) + fmt::format(" (wcButtFit 1: {})", one(nButt));
                return fmt::format("butt rows FITTED to her body (wcButtFit 1, out {:.2f} u): {}{}", ObjectHold::WcButtFitOutU(), one(nButt),
                                   haveButt2 ? ", " + one(nButt2) : std::string());
            };
            g.bustMode = breastRows ? bustMode : 0;

            const int         spn   = ObjectHold::ComReShapeSpineMode();
            const std::string comB3 = !haveCom || !nCom.aboutSpn0 || !nCom.qOk || spn == 0 ? com
                                    : fmt::format("com x{:.3f} (waist, {}{})", nCom.q, spn == 2 ? "from the spine: back + sides held" : "in the horizontal plane about Spn0",
                                                  nCom.kept ? "; KEPT full read" : "");
            const std::string bustTxt = !breastRows || bustMode < 1 ? std::string()
                                      : fmt::format(" - {} (wcBreastRows {}: grown with what she wears, proportionally)",
                                                    a_wearer ? "her rows RIDE her Havok breast (her breast World Collider), out of her core" : "her rows in her Spine2 core",
                                                    bustMode);
            g.dataText = fmt::format("es x{:.4f} ({}) | q chest {} belly {} waist {} head x{:.3f} | {} | {} | {}", nAny.es, nAny.esSrc,
                                     qTxt(BodyScale::kChest), qTxt(BodyScale::kBelly), qTxt(BodyScale::kWaist), headRatio, comB3,
                                     breastRows && a_wearer && bustMode < 1 ? std::string("breast group: none (a Havok breast wearer - her breast's own World Collider)")
                                                                            : grp("breast", breastRows, haveBreast, nBreast) + bustTxt,
                                     buttTxt());
            if (ringMode)
                g.dataText += fmt::format(" | rings: front x her front ratio, sides {}, back {} (spineReShapeSides {}, spineReShapeBack {})",
                                          ringMode >= 2 ? (ringProfAny ? "MEASURED per end (her disk ring profile)" : "held (no disk ring profile)") : "held",
                                          ObjectHold::SpineReShapeBackOn() && ringProfAny ? "measured" : "held", ringMode,
                                          ObjectHold::SpineReShapeBackOn() ? 1 : 0);

            if (a_actor) {
                g.buttVer    = GrabDiag::WcButtStamp(a_actor, &g.buttOutU, &g.buttDressOutU);
                g.waistStamp = GrabDiag::WcWaistStamp(a_actor, &g.waistReady);

                g.hugReady = g.hugHash ? HugReadyOf(a_actor, false) : 0u;
                g.epStamp  = GrabDiag::WcEpStamp(a_actor);
            }
            SayHugRows(a_actor, "her core", hugTxt);
            HugTookCommit(a_actor, false, g.hugHash, hugTook);
            return true;
        }

        struct Offset {
            float R[9]{ 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f };
            float P[3]{};
        };
        bool OffsetOf(RE::Actor* a_actor, int a_k, const RE::NiAVObject* a_node, Offset& a_out) {
            auto* hk = RagdollBody(a_actor, kDef[a_k].slot);
            float Rb[9], pm[3];
            if (!hk || !a_node || !E::BodyTransform(hk, Rb, pm)) return false;
            const Pose  n     = PoseOf(a_node);
            const float pb[3] = { pm[0] / kSkyrimToHavok, pm[1] / kSkyrimToHavok, pm[2] / kSkyrimToHavok };
            E::MulRotT(n.R, Rb, a_out.R);
            ToLocal(n, pb, a_out.P);
            for (float v : a_out.R) if (!std::isfinite(v)) return false;
            for (float v : a_out.P) if (!std::isfinite(v)) return false;
            return Len(a_out.P) < 60.f;
        }

        void TargetOf(const Pose& a_n, const Offset& a_o, float a_R[9], float a_P[3]) {
            E::MulRot(a_n.R, a_o.R, a_R);
            float d[3];
            E::MulVec(a_n.R, a_o.P, d);
            for (int i = 0; i < 3; ++i) a_P[i] = a_n.P[i] + d[i];
        }

        bool SameOffset(const Offset& x, const Offset& y) {
            if (Dist3(x.P, y.P) > kTolEndU) return false;
            float d = 0.f;
            for (int i = 0; i < 9; ++i) d = (std::max)(d, std::abs(x.R[i] - y.R[i]));
            return d * 30.f <= kTolEndU;
        }

        void Reframe(const Offset& a_from, const Offset& a_to, const float a_x[3], float a_out[3]) {
            float n[3];
            E::MulVec(a_from.R, a_x, n);
            for (int i = 0; i < 3; ++i) n[i] += a_from.P[i];
            WcCoreFit::NodeToBody(a_to.R, a_to.P, n, a_out);
        }

        bool ChestAnchors(RE::Actor* a_actor, bool a_male, bool a_beast, const RE::NiAVObject* a_node, const Offset& a_off, ChestNote& n) {
            if (a_beast) { n.why = "a beast skeleton (her trunk frame was not measured)"; return false; }
            if (a_male) { n.why = "a male (his ReShape table has no breast landmark)"; return false; }
            float brUp[3], chest[3];
            if (!a_actor || !a_node || !GrabDiag::ReShapeUpperChestPoint(a_actor->GetFormID(), brUp, chest)) {
                n.why = "her ReShape measure has no upper-breast point (not measured yet, her landmark set was dropped, or her body does not "
                        "share the CBBE UV layout)";
                return false;
            }
            const float scale = a_node->world.scale;
            if (!WcCoreFit::ChestLineOf(brUp, scale, a_off.R, a_off.P, n.line, n.why)) return false;
            if (chest[1] != 0.f || chest[2] != 0.f) {
                WcCoreFit::ChestNodePoint(chest, scale, n.Cn);
                n.haveC = std::isfinite(n.Cn[0]) && std::isfinite(n.Cn[1]) && std::isfinite(n.Cn[2]);
            }
            return true;
        }

        void FitChest(RE::Actor* a_actor, bool a_male, bool a_beast, const RE::NiAVObject* a_node, const Offset& a_off, Geometry& g) {
            ChestNote& n = g.chest;
            n            = ChestNote{};
            n.asked      = true;
            BodyFit& f   = g.body[1];
            if (f.generic && !g.rebuilt) { n.why = "her Spine2 list matches no reference (the GENERIC fit keeps today's shape)"; return; }
            if (!ChestAnchors(a_actor, a_male, a_beast, a_node, a_off, n)) return;
            n.ok   = true;
            n.gapU = WcCoreFit::FittedGap(f, n.line.U);
            if (n.haveC) {
                float cb[3];
                WcCoreFit::NodeToBody(a_off.R, a_off.P, n.Cn, cb);
                n.gapC = WcCoreFit::FittedGap(f, cb);
            }
            if (!(g.chestProud > 0.f)) { n.why = "wcChestProudU is below 0 = MEASURE ONLY"; return; }
            WcCoreFit::Extras x;
            x.headThird = g.headThird;
            x.chest     = true;
            std::memcpy(x.U, n.line.U, sizeof x.U);
            std::memcpy(x.T, n.line.T, sizeof x.T);
            x.proudU = g.chestProud;
            x.barR   = WcCoreFit::kChestBarR * a_node->world.scale;
            BodyFit     t = f;
            std::string why;
            if (!WcCoreFit::FitBody(1, a_male, a_beast, g.wearer, g.scale, x, t, why, g.rebuilt ? &g.lay[1] : nullptr)) {
                n.why = "her Spine2 re-fit with it failed (" + why + ")";
                return;
            }
            for (const auto& c : t.caps)
                if (c.placed) {
                    n.bar = true;
                    std::memcpy(n.A, c.a, sizeof n.A);
                    std::memcpy(n.B, c.b, sizeof n.B);
                    n.r = c.r;
                }
            if (!n.bar) {
                n.why = "it came out invalid and was left out" + (t.skipped.empty() ? std::string() : " - " + t.skipped);
                return;
            }

            n.placedOk = true;
            std::memcpy(n.placedR, a_off.R, sizeof n.placedR);
            std::memcpy(n.placedP, a_off.P, sizeof n.placedP);
            if (g.data) {
                for (const auto& c : t.caps)
                    if (c.placed && static_cast<int>(f.caps.size()) < WcCoreFit::kMaxFit) {
                        g.dataKind[1][f.caps.size()]   = WcCoreFit::kWkSternum;
                        g.dataTarget[1][f.caps.size()] = true;
                        f.caps.push_back(c);
                        break;
                    }
            } else
            f = std::move(t);

            if (ObjectHold::WcChestRideOn() && ObjectHold::WcBodyKeepOffsetOn()) {
                Offset k;
                if (KeptOffset(a_actor, kDef[1].slot, false, k.R, k.P) && std::memcmp(k.R, a_off.R, sizeof k.R) == 0 &&
                    std::memcmp(k.P, a_off.P, sizeof k.P) == 0) {
                    n.rides = true;
                    std::memcpy(n.offR, a_off.R, sizeof n.offR);
                    std::memcpy(n.offP, a_off.P, sizeof n.offP);
                    std::memcpy(n.seenR, a_off.R, sizeof n.seenR);
                    std::memcpy(n.seenP, a_off.P, sizeof n.seenP);
                }
            }
        }

        struct RideSeen {
            bool   on{ false };
            Offset fk;
            bool   seated{ false };
        };
        bool CaptureNow(RE::Actor* a_actor, bool a_male, bool a_beast, bool a_wearer, const RE::NiAVObject* a_spine2, const Offset& a_off1,
                        const ChestNote& a_stands, RideSeen& a_ride, Geometry& g, std::string& a_why) {
            if (!Capture(a_actor, a_male, a_beast, a_wearer, g, a_why)) return false;
            if (g.chestProud != 0.f) {
                Offset o = a_off1;
                if (ObjectHold::WcBodyKeepOffsetOn()) {
                    Offset k;
                    if (KeptOffset(a_actor, kDef[1].slot, false, k.R, k.P)) o = k;
                }
                if (a_stands.rides && ObjectHold::WcChestRideOn()) {
                    a_ride.on = true;
                    a_ride.fk = o;
                    std::memcpy(o.R, a_stands.offR, sizeof o.R);
                    std::memcpy(o.P, a_stands.offP, sizeof o.P);
                } else if (a_stands.placedOk && a_stands.bar && ObjectHold::WcChestRideOn() && ObjectHold::WcBodyKeepOffsetOn() &&
                           !ObjectHold::ActorRagdollAttached(a_actor)) {

                    a_ride.seated = true;
                    std::memcpy(o.R, a_stands.placedR, sizeof o.R);
                    std::memcpy(o.P, a_stands.placedP, sizeof o.P);
                }
                FitChest(a_actor, a_male, a_beast, a_spine2, o, g);
            }
            return true;
        }

        bool OffsetOn(void* a_hk, const RE::NiAVObject* a_node, Offset& a_out) {
            float Rb[9], pm[3];
            if (!a_hk || !a_node || !E::BodyTransform(a_hk, Rb, pm)) return false;
            const Pose  n     = PoseOf(a_node);
            const float pb[3] = { pm[0] / kSkyrimToHavok, pm[1] / kSkyrimToHavok, pm[2] / kSkyrimToHavok };
            E::MulRotT(n.R, Rb, a_out.R);
            ToLocal(n, pb, a_out.P);
            for (float v : a_out.R) if (!std::isfinite(v)) return false;
            for (float v : a_out.P) if (!std::isfinite(v)) return false;
            return Len(a_out.P) < 60.f;
        }

        constexpr int kKeepSlots = 12;
        struct KeptBody {
            bool   have{ false };
            bool   cand{ false };
            Offset off, c;
        };
        struct Kept {
            RE::FormID base{ 0 }, race{ 0 };
            bool       female{ false };
            KeptBody   b[kKeepSlots][2];
        };
        std::unordered_map<RE::FormID, Kept> g_kept;
        Kept* KeptFor(RE::Actor* a_actor, bool a_make) {
            if (!a_actor) return nullptr;
            auto* nb = a_actor->GetActorBase();
            auto* rc = a_actor->GetRace();
            const RE::FormID base = nb ? nb->GetFormID() : 0, race = rc ? rc->GetFormID() : 0;
            const bool       female = nb && nb->IsFemale();
            auto it = g_kept.find(a_actor->GetFormID());
            if (it != g_kept.end() && (it->second.base != base || it->second.race != race || it->second.female != female)) {
                g_kept.erase(it);
                it = g_kept.end();
            }
            if (it == g_kept.end()) {
                if (!a_make) return nullptr;
                it = g_kept.emplace(a_actor->GetFormID(), Kept{}).first;
                it->second.base   = base;
                it->second.race   = race;
                it->second.female = female;
            }
            return &it->second;
        }

        int BodyStateNow(const RE::NiAVObject* a_node, void* a_bhkWorld) {
            bool  synced = false;
            void* hk = BodyOn(a_node, &synced);
            void* gw = E::GetHkpWorld(a_bhkWorld);
            if (!hk || !gw || static_cast<void*>(static_cast<RE::hkpRigidBody*>(hk)->world) != gw) return 0;
            return synced ? 1 : 2;
        }

        bool SameSize(const Geometry& x, const Geometry& y) {
            if (x.wearer != y.wearer) return false;

            if (x.headThird != y.headThird || x.chestProud != y.chestProud || x.scale != y.scale) return false;
            if (x.neckAsked != y.neckAsked || x.neckRead != y.neckRead) return false;
            if (x.worn.level != y.worn.level || x.worn.reach != y.worn.reach || x.worn.sig != y.worn.sig) return false;
            if ((x.worn.level >= 4 || y.worn.level >= 4) && (x.worn.skinMode != y.worn.skinMode || x.worn.sinkW != y.worn.sinkW ||
                                                            x.worn.f6 != y.worn.f6 || x.worn.grooveU != y.worn.grooveU ||
                                                            x.worn.plate != y.worn.plate ||   x.worn.data != y.worn.data ||   x.worn.fwd != y.worn.fwd ||
                                                            x.worn.mixShare != y.worn.mixShare || x.worn.shapeXf != y.worn.shapeXf || x.worn.topDrop != y.worn.topDrop ||
                                                            x.worn.stepRule != y.worn.stepRule ||   x.worn.capOwn != y.worn.capOwn ||
                                                            x.worn.growShare != y.worn.growShare ||
                                                            x.worn.rigUnder != y.worn.rigUnder || x.worn.beltBand != y.worn.beltBand ||
                                                          x.worn.beltBandU != y.worn.beltBandU ||   x.worn.hug != y.worn.hug)) return false;
            for (int k = 0; k < kBodies + (x.neckRead ? 1 : 0); ++k) {
                const auto& p = x.body[k];
                const auto& q = y.body[k];
                if (p.family != q.family || p.generic != q.generic || p.caps.size() != q.caps.size()) return false;
                for (size_t i = 0; i < p.caps.size(); ++i) {
                    const auto& u = p.caps[i];
                    const auto& v = q.caps[i];
                    if (u.copyOf != v.copyOf) return false;
                    if (std::abs(u.r - v.r) > kTolRFrac * (std::max)(u.r, v.r) + 0.02f) return false;
                    if (Dist3(u.a, v.a) > kTolEndU || Dist3(u.b, v.b) > kTolEndU) return false;
                }
            }
            return true;
        }

        std::string DataStaleWhy(RE::Actor* a_actor, const Geometry& t) {
            if (!a_actor) return std::string();
            GrabDiag::WcGroupNote gn;
            GrabDiag::WcGroupOf(a_actor->GetFormID(), gn);
            const std::uint32_t rs = GrabDiag::ReShapeSeqOf(a_actor->GetFormID());
            const std::uint32_t cb = GrabDiag::WcComBits(a_actor);
            if (rs != t.rsSeq) return fmt::format("her ReShape record changed (seq {} -> {})", t.rsSeq, rs);
            if (gn.seq != t.grpSeq) return fmt::format("her breast / butt group changed (seq {} -> {})", t.grpSeq, gn.seq);
            if ((cb & 1u) != (t.comBits & 1u)) return fmt::format("comReShape {} -> {}", t.comBits & 1u, cb & 1u);
            if (((cb >> 2) & 3u) != ((t.comBits >> 2) & 3u)) return fmt::format("comReShapeSpine {} -> {}", (t.comBits >> 2) & 3u, (cb >> 2) & 3u);
            if (cb != t.comBits) return fmt::format("comReShapeMen {} -> {}", (t.comBits >> 1) & 1u, (cb >> 1) & 1u);
            {
                float               ou = 0.f, ou2 = 0.f;
                const std::uint32_t bv = GrabDiag::WcButtStamp(a_actor, &ou, &ou2);
                if ((bv >> 31) != (t.buttVer >> 31)) return fmt::format("wcButtFit {} -> {}", t.buttVer >> 31, bv >> 31);

                if (((bv >> 30) & 1u) != ((t.buttVer >> 30) & 1u)) return fmt::format("wcButtDress {} -> {}", (t.buttVer >> 30) & 1u, (bv >> 30) & 1u);
                if (bv != t.buttVer) return fmt::format("her butt outline changed (ver {} -> {})", t.buttVer & 0x3FFFFFFFu, bv & 0x3FFFFFFFu);
                if (ou != t.buttOutU) return fmt::format("wcButtFitOutU {:.2f} -> {:.2f}", t.buttOutU, ou);
                if (ou2 != t.buttDressOutU) return fmt::format("wcButtDressOutU {:.2f} -> {:.2f}", t.buttDressOutU, ou2);
            }
            {
                std::uint32_t       wr = 0;
                const std::uint32_t wv = GrabDiag::WcWaistStamp(a_actor, &wr);
                if ((wv >> 31) != (t.waistStamp >> 31)) return fmt::format("her waist side pair's fit {} -> {} (wcHipFit 2 / her hip-band vote)", t.waistStamp >> 31, wv >> 31);
                if (wv != t.waistStamp) return fmt::format("her hip outline changed for her waist side pair (ver {} -> {})", t.waistStamp & 0x3FFFFFFFu, wv & 0x3FFFFFFFu);
                if (wr != t.waistReady) return fmt::format("the fit worker answered her waist side pair (rows 0x{:X} -> 0x{:X})", t.waistReady, wr);
            }
            {
                const WcData::FamilyData* hwf = DataFamilyOf(a_actor);
                const std::uint64_t       hh  = HugAsksOf(a_actor, hwf, KidNow(a_actor), nullptr);
                if (hh != t.hugHash) return hh ? std::string("her hug rows changed (RWAPI v8 slot 21)") : std::string("her hug rows ended (RWAPI v8 slot 21)");
                const std::uint32_t hr = t.hugHash ? HugReadyOf(a_actor, false) : 0u;
                if (hr != t.hugReady) return fmt::format("the fit worker answered her named hug rows (0x{:X} -> 0x{:X})", t.hugReady, hr);
            }
            {
                const std::uint32_t es = GrabDiag::WcEpStamp(a_actor);
                if (es != t.epStamp)
                    return fmt::format("her endpoint fit {} (wcEpFit; stamp {:08X} -> {:08X})", (es >> 31) != (t.epStamp >> 31) ? (es ? "switched on" : "switched off") : "changed or landed",
                                       t.epStamp, es);
            }

            if (t.bustMode != 0 || t.bustN != 0 || (t.data && t.rebuilt)) {
                const WcData::FamilyData* wf = DataFamilyOf(a_actor);
                const bool hasRows = wf && !wf->child && wf->breastRows > 0 && !KidNow(a_actor);
                const int  now     = hasRows ? ObjectHold::WcBreastRows() : 0;
                if (now != t.bustMode) return fmt::format("wcBreastRows {} -> {}", t.bustMode, now);
            }
            return std::string();
        }

        std::uint32_t WordOfBodyOn(RE::NiAVObject* a_node) {
            auto* col = a_node ? a_node->collisionObject.get() : nullptr;
            auto* ni  = col ? col->AsBhkNiCollisionObject() : nullptr;
            auto* wo  = ni ? ni->body.get() : nullptr;
            void* hk  = wo ? E::HkOf(wo) : nullptr;
            if (!hk) return 0;
            return static_cast<RE::hkpRigidBody*>(hk)->collidable.broadPhaseHandle.collisionFilterInfo.filter;
        }
        std::uint32_t WordOf(int a_region, std::uint32_t a_group) {
            return PPBWC::kLayer | (kRegionPart[a_region] << 8) | ((a_group & 0xFFFFu) << 16);
        }

        constexpr int RegionOfPart(std::uint32_t a_part) {
            return a_part == PPBWC::kPartHead ? 0 : a_part == PPBWC::kPartUpperBody ? 1 : a_part == PPBWC::kPartTorso ? 2 : a_part == PPBWC::kPartNeck ? 3
                 : a_part == PPBWC::kPartArms ? 4 : a_part == PPBWC::kPartLegs ? 5 : a_part == PPBWC::kPartFeet ? 6 : -1;
        }

        constexpr bool NeckOwnPartOf(std::uint32_t a_askedMask, bool a_knob) { return a_knob && ((a_askedMask >> PPBWC::kRegionNeck) & 1u) != 0u; }

        constexpr std::uint32_t CoreWordOf(bool a_isNeck, std::uint32_t a_regionPart, std::uint32_t a_group, bool a_neckOwn) {
            return PPBWC::kLayer | ((a_isNeck && a_neckOwn ? PPBWC::kPartNeck : a_regionPart) << 8) | ((a_group & 0xFFFFu) << 16);
        }

        constexpr bool NeckAskRefused(std::uint32_t a_region, bool a_knob) { return a_region == PPBWC::kRegionNeck && !a_knob; }

        constexpr std::uint32_t NeckRegionState(bool a_hasNeckBody, std::uint32_t a_neckPartNow) {
            return !a_hasNeckBody ? static_cast<std::uint32_t>(PPBWC::kLegSetNone)
                 : a_neckPartNow == PPBWC::kPartNeck ? static_cast<std::uint32_t>(PPBWC::kLegSetReady) : static_cast<std::uint32_t>(PPBWC::kLegSetBuilding);
        }

        constexpr int CountRegionOf(bool a_isNeck, int a_defRegion, std::uint32_t a_neckPartNow) {
            return a_isNeck && a_neckPartNow == PPBWC::kPartNeck ? static_cast<int>(PPBWC::kRegionNeck) : a_defRegion;
        }

        constexpr bool StaleSweepReads(std::uint64_t a_key) { return (a_key & 7u) != static_cast<std::uint64_t>(PPBWC::kRegionNeck); }

        constexpr std::uint32_t LimbRegionState(std::uint32_t a_core, int a_level, bool a_asked, int a_nOffer, int a_nListed, int a_nLive, bool a_far) {
            if (a_core == static_cast<std::uint32_t>(PPBWC::kLegSetNone) || a_level < 2 || !a_asked || a_nOffer <= 0)
                return static_cast<std::uint32_t>(PPBWC::kLegSetNone);
            if (a_core == static_cast<std::uint32_t>(PPBWC::kLegSetBuilding)) return static_cast<std::uint32_t>(PPBWC::kLegSetBuilding);
            if (a_nListed >= a_nOffer && (a_far || a_nLive >= a_nOffer)) return static_cast<std::uint32_t>(PPBWC::kLegSetReady);
            return static_cast<std::uint32_t>(PPBWC::kLegSetBuilding);
        }

        constexpr const char* LimbRegionWhy(std::uint32_t a_core, int a_level, bool a_asked, int a_nOffer, int a_nListed, int a_nLive, bool a_far) {
            return a_core == static_cast<std::uint32_t>(PPBWC::kLegSetNone)     ? "her core is none"
                 : a_level < 2                                                  ? "wcLimbs is below 2: offered to no world"
                 : !a_asked                                                     ? "no rig read this region"
                 : a_nOffer <= 0                                                ? "she carries no posed limb World Collider here"
                 : a_core == static_cast<std::uint32_t>(PPBWC::kLegSetBuilding) ? "her core is building"
                 : a_nListed < a_nOffer                                         ? "her copies are being made in HER PCW"
                 : a_far                                                        ? "every copy is listed in HER PCW, parked by the far vote"
                 : a_nLive < a_nOffer                                           ? "her copies are listed, not all standing yet"
                                                                                : "every copy stands in HER PCW";
        }

        bool IsInside(const RE::NiAVObject* a_obj, const void* a_root) {
            for (auto* p = a_obj; p; p = p->parent)
                if (p == a_root) return true;
            return false;
        }

        struct WornDecShape {
            std::string                       name;
            int                               verts{ 0 };
            std::vector<std::array<float, 3>> pts;
            bool                              skin{ false };

            int                               mixKept{ 0 }, mixTotal{ 0 };
            std::string                       mixBones;
            bool                              hasXf{ false }, moved{ false };
            float                             xf[3]{};
            int                               rawNear{ 0 }, movedNear{ 0 };

            bool                              trunk{ false };
            int                               rawTrunk{ 0 }, movedTrunk{ 0 };
            float                             rawMinZ{ 0.f }, movedMinZ{ 0.f };

            bool                              vote{ false };
            int                               skinXf{ 0 };
            float                             skinT[3]{}, skinS{ 1.f }, skinRotOff{ 0.f };
            std::string                       skinWhy;
            bool                              ownOn{ false };
            float                             ownT[3]{};
            int                               skinAgree{ -1 };
            float                             skinMinZ{ 0.f }, skinMaxZ{ 0.f };

            std::uint32_t                     piece{ 0 };
            std::string                       pieceName;
        };
        struct WornDecode {
            std::uint64_t             key{ 0 };
            float                     c0[3]{}, r{ 0.f };
            std::vector<WornDecShape> shapes;
            int                       off{ 0 };
            std::string               offNames;
            int                       verts{ 0 };
            double                    us{ 0.0 };
            bool                      skinRead{ false };

            bool                              rigRead{ false };
            std::vector<std::array<float, 3>> rigPts;
            int                               rigShapes{ 0 };
        };

        struct WornLimbJob {
            std::vector<WcCoreFit::WornCap> caps;
            float                           c0[3]{}, r{ 0.f };
            float                           lo[3]{}, hi[3]{};
            int                             row[WcCoreFit::kWornLimbN]{};
            float                           scale[WcCoreFit::kWornLimbN]{};
            float                           offR[WcCoreFit::kWornLimbN][9]{};
            float                           offP[WcCoreFit::kWornLimbN][3]{};
        };

        void LimbJobBounds(WornLimbJob& a_l, float a_reach) {
            float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
            for (const auto& c : a_l.caps)
                for (int j = 0; j < 3; ++j) {
                    lo[j] = (std::min)(lo[j], (std::min)(c.a[j], c.b[j]) - c.r);
                    hi[j] = (std::max)(hi[j], (std::max)(c.a[j], c.b[j]) + c.r);
                }
            float d2 = 0.f;
            for (int j = 0; j < 3; ++j) {
                lo[j] -= a_reach;
                hi[j] += a_reach;
                a_l.c0[j] = 0.5f * (lo[j] + hi[j]);
                d2 += (hi[j] - lo[j]) * (hi[j] - lo[j]);
            }
            a_l.r = 0.5f * std::sqrt(d2);
            std::memcpy(a_l.lo, lo, sizeof lo);
            std::memcpy(a_l.hi, hi, sizeof hi);
        }

        struct WornButtJob {
            int           on{ 0 };
            float         dressOutU{ 0.f };
            float         fitOutU{ 0.f };
            int           body{ -1 };
            int           ci[2]{ -1, -1 };
            float         row[2][7]{}, skin[2][7]{}, k[2][4]{};
            float         bodyScale{ 1.f };
            std::uint32_t hullVer{ 0 };
        };
        static_assert(sizeof(WornButtJob) == 44 * 4, "WornButtJob: 44 four-byte fields, no padding (the reuse test memcmp's it)");

        struct WornJob {
            std::shared_ptr<const WornDecode> dec;
            std::vector<WcCoreFit::WornCap>   caps;
            float                             c0[3]{}, r{ 0.f };
            float                             lo[3]{}, hi[3]{};
            float                             reach{ 0.f };
            int                               level{ 0 };
            WcCoreFit::HeapGrid<float, kAll, WcCoreFit::kMaxFit> baseR{};
            float                             scale[kAll]{};

            bool                              wearer{ false }, male{ false };
            int                               skinMode{ 0 };
            float                             sinkW{ 0.f };
            float                             offR[kAll][9]{}, offP[kAll][3]{};
            int                               f6{ 0 };
            float                             grooveU{ 0.f };
            int                               plate{ 1 };

            std::shared_ptr<const WornLimbJob> limb;

            bool                              bustRows{ false };
            int                               bustMode{ 0 };
            int                               fwd{ 0 };

            float                             mixShare{ 0.f };
            int                               shapeXf{ 0 };
            float                             topDrop{ 0.f };
            int                               stepRule{ 0 };
            int                               capOwn{ 0 };
            std::vector<const char*>          capRole;
            float                             growShare{ 1.f };

            WornButtJob                                   butt;
            std::shared_ptr<const BodyDiskCore::ButtHull> buttHull;
            std::uint32_t                                 buttId{ 0 };
            std::string                                   buttName;

            int                                           rigUnder{ 0 }, beltBand{ 0 };
            float                                         beltBandU{ 0.f };
            std::uint32_t                                 a2Id{ 0 };
            std::string                                   a2Name;
            std::uint32_t                                 hug{ 0 };
        };
        struct WornAnswer {

            WcCoreFit::HeapGrid<WcCoreFit::WornHit, kAll, WcCoreFit::kMaxFit> hit{};
            WcCoreFit::HeapGrid<float, kAll, WcCoreFit::kMaxFit>              r{};
            std::vector<int>   nearN;
            int                pts{ 0 };
            double             us{ 0.0 };
            std::uint32_t      fault{ 0 };
            WcCoreFit::WornMade made;

            std::shared_ptr<const WcCoreFit::WornLimbMade> limb;

            struct ButtDressNote {
                bool        tried{ false }, fitted{ false }, made{ false };
                const char* why{ "not run" };
                int         window{ 0 }, outside{ 0 }, added{ 0 }, skinLeft{ 0 }, virtLeft{ 0 }, slabs{ 0 }, samples{ 0 }, evals{ 0 };
                std::string shapes, virtNames;
                float       rSkin{ 0.f }, r{ 0.f }, s{ 1.f }, t[3]{}, pitch{ 0.f }, yaw{ 0.f };
                float       outSkin{ 0.f }, outFit{ 0.f }, contactSkin{ 0.f }, contactFit{ 0.f };
                float       rGameSkin{ 0.f }, rGame{ 0.f };
                double      us{ 0.0 };
            } buttDress[2];

            int         rigPts{ 0 }, rigShapes{ 0 }, rigDrop{ 0 }, rigOf{ 0 }, beltDrop{ 0 };
            std::string beltNames;
        };

        void WornGrow(const WornJob& a_j, WornAnswer& a_a) {
            for (auto& row : a_a.r)
                for (float& v : row) v = 0.f;
            for (const auto& c : a_j.caps) {
                if (!c.target || c.body < 0 || c.body >= kAll || c.cap < 0 || c.cap >= WcCoreFit::kMaxFit) continue;
                const WcCoreFit::WornHit& h = a_a.hit[c.body][c.cap];
                if (a_j.level >= 2 && h.n > 0 && (c.body != kNeck || a_j.level >= 3))
                    a_a.r[c.body][c.cap] = a_j.baseR[c.body][c.cap] + h.most * a_j.scale[c.body];
            }
        }

        void ButtDressMath(const WornJob& a_j, WornAnswer& a_a) {
            static_assert(sizeof(std::array<float, 3>) == 3 * sizeof(float), "a decoded point = 3 packed floats (BodyDiskCore::ButtDressShape::xyz)");
            const WornDecode* d = a_j.dec.get();
            std::vector<BodyDiskCore::ButtDressShape> sh;
            if (d) {
                sh.reserve(d->shapes.size());
                for (const auto& s : d->shapes) sh.push_back({ s.name.c_str(), s.skin, s.pts.empty() ? nullptr : s.pts.data()->data(), s.pts.size() });
            }
            const int k = a_j.butt.body;
            for (int side = 0; side < 2; ++side) {
                auto& nt = a_a.buttDress[side];
                nt       = WornAnswer::ButtDressNote{};
                const int ci = a_j.butt.ci[side];
                if (!a_j.buttHull || k < 0 || k >= kAll || k == kNeck || ci < 0 || ci >= WcCoreFit::kMaxFit) continue;
                nt.tried      = true;
                const auto t0 = std::chrono::steady_clock::now();
                BodyDiskCore::ButtDressIn in;
                std::memcpy(in.a, a_j.butt.row[side], sizeof in.a);
                std::memcpy(in.b, a_j.butt.row[side] + 3, sizeof in.b);
                in.r = a_j.butt.row[side][6];
                std::memcpy(in.skinA, a_j.butt.skin[side], sizeof in.skinA);
                std::memcpy(in.skinB, a_j.butt.skin[side] + 3, sizeof in.skinB);
                in.skinR  = a_j.butt.skin[side][6];
                in.minOut = a_j.butt.fitOutU;
                in.outU   = a_j.butt.dressOutU;
                in.side   = side ? -1 : 1;
                BodyDiskCore::ButtDressOut o;
                BodyDiskCore::ButtDressSide(*a_j.buttHull, sh, in, o);
                const float* K = a_j.butt.k[side];
                nt.why         = o.why;
                nt.window      = o.window;
                nt.outside     = o.outside;
                nt.added       = o.added;
                nt.skinLeft    = o.skinLeft;
                nt.virtLeft    = o.virtLeft;
                nt.slabs       = o.slabs;
                nt.samples     = o.samples;
                nt.rSkin       = in.skinR;
                nt.rGameSkin   = (in.skinR * K[3]) * a_j.butt.bodyScale;
                nt.outSkin     = o.outSkin;
                nt.contactSkin = o.contactSkin;
                {
                    std::vector<std::pair<int, std::size_t>> top;
                    for (std::size_t q = 0; q < o.perShape.size(); ++q)
                        if (o.perShape[q] > 0) top.push_back({ o.perShape[q], q });
                    std::sort(top.begin(), top.end(), [](const auto& x, const auto& y) { return x.first > y.first || (x.first == y.first && x.second < y.second); });
                    for (std::size_t q = 0; q < top.size() && q < 3; ++q)
                        nt.shapes += fmt::format("{}'{}' {}", nt.shapes.empty() ? "" : ", ", d->shapes[top[q].second].name, top[q].first);
                    if (top.size() > 3) nt.shapes += fmt::format(" (+ {} more)", top.size() - 3);
                    for (std::size_t q = 0; q < o.virtShape.size(); ++q)
                        if (o.virtShape[q] > 0) nt.virtNames += fmt::format("{}'{}' {}", nt.virtNames.empty() ? "" : ", ", d->shapes[q].name, o.virtShape[q]);
                }
                if (o.fitted) {
                    const BodyDiskCore::ButtFitOut& f = o.fit;
                    nt.fitted     = true;
                    nt.r          = f.r;
                    nt.s          = f.s;
                    nt.pitch      = f.pitch;
                    nt.yaw        = f.yaw;
                    nt.outFit     = f.outFit;
                    nt.contactFit = f.contactFit;
                    nt.evals      = f.evals;
                    for (int q = 0; q < 3; ++q) nt.t[q] = f.t[q];

                    float rt[2][3], body[2][3];
                    BodyDiskCore::RingFromBind(BodyDiskCore::kRingRt[3], f.a, rt[0]);
                    BodyDiskCore::RingFromBind(BodyDiskCore::kRingRt[3], f.b, rt[1]);
                    for (int e = 0; e < 2; ++e) {
                        body[e][0] = rt[e][0] * K[0];
                        body[e][1] = rt[e][1] * K[1];
                        body[e][2] = rt[e][2] * K[2];
                    }
                    const float bodyR = (f.r * K[3]) * a_j.butt.bodyScale;
                    const float s     = a_j.scale[k];
                    WcCoreFit::WornMadeCap m;
                    WcCoreFit::BodyToBind(k, a_j.offR[k], a_j.offP[k], s, body[0], m.a);
                    WcCoreFit::BodyToBind(k, a_j.offR[k], a_j.offP[k], s, body[1], m.b);
                    m.r     = bodyR / s;
                    bool ok = s > 0.f && std::isfinite(s) && std::isfinite(m.r) && m.r > 0.f;
                    for (int q = 0; q < 3; ++q) ok = ok && std::isfinite(m.a[q]) && std::isfinite(m.b[q]);
                    m.valid  = ok;
                    nt.rGame = bodyR;
                    if (ok) {
                        a_a.made.cap[k][ci] = m;
                        nt.made             = true;
                    } else
                        nt.why = "a non-finite capsule in her body frame";
                }
                nt.us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            }
        }

        void FitWornMath4(const WornJob& a_j, WornAnswer& a_a) {
            const float       r2 = a_j.r * a_j.r;
            const WornDecode* d  = a_j.dec.get();
            const size_t      ns = d ? d->shapes.size() : 0u;
            a_a.nearN.assign(ns, 0);
            std::vector<std::vector<std::array<float, 3>>> per(ns);
            std::vector<WcCoreFit::WornShapeIn>            in(ns);
            int n = 0;
            for (size_t s = 0; s < ns; ++s) {
                for (const auto& q : d->shapes[s].pts) {
                    const float e = (q[0] - a_j.c0[0]) * (q[0] - a_j.c0[0]) + (q[1] - a_j.c0[1]) * (q[1] - a_j.c0[1]) + (q[2] - a_j.c0[2]) * (q[2] - a_j.c0[2]);
                    if (!(e <= r2)) continue;
                    ++a_a.nearN[s];
                    if (q[0] >= a_j.lo[0] && q[0] <= a_j.hi[0] && q[1] >= a_j.lo[1] && q[1] <= a_j.hi[1] && q[2] >= a_j.lo[2] && q[2] <= a_j.hi[2]) {
                        per[s].push_back(q);
                        ++n;
                    }
                }
                in[s].pts  = &per[s];
                in[s].skin = d->shapes[s].skin;
            }
            a_a.pts = n;
            for (auto& row : a_a.hit)
                for (auto& h : row) h = WcCoreFit::WornHit{};
            for (auto& row : a_a.r)
                for (float& v : row) v = 0.f;
            WcCoreFit::WornFit4(a_j.caps, in, a_j.reach, a_j.sinkW, a_j.skinMode != 0, a_j.wearer, a_j.male, a_a.made, a_j.f6, a_j.grooveU, a_j.plate, a_j.fwd,
                                a_j.topDrop, a_j.stepRule, a_j.capOwn, a_j.growShare);
            if (a_j.butt.on) ButtDressMath(a_j, a_a);
        }

        __declspec(noinline) void FitLimbMath(const WornJob& a_j, WornAnswer& a_a) {
            const WornLimbJob& L  = *a_j.limb;
            const float        r2 = L.r * L.r;
            const WornDecode*  d  = a_j.dec.get();
            const size_t       ns = d ? d->shapes.size() : 0u;
            std::vector<std::vector<std::array<float, 3>>> per(ns);
            std::vector<WcCoreFit::WornShapeIn>            in(ns);
            for (size_t s = 0; s < ns; ++s) {
                for (const auto& q : d->shapes[s].pts) {
                    const float e = (q[0] - L.c0[0]) * (q[0] - L.c0[0]) + (q[1] - L.c0[1]) * (q[1] - L.c0[1]) + (q[2] - L.c0[2]) * (q[2] - L.c0[2]);
                    if (!(e <= r2)) continue;
                    if (q[0] >= L.lo[0] && q[0] <= L.hi[0] && q[1] >= L.lo[1] && q[1] <= L.hi[1] && q[2] >= L.lo[2] && q[2] <= L.hi[2]) per[s].push_back(q);
                }
                in[s].pts  = &per[s];
                in[s].skin = d->shapes[s].skin;
            }
            std::vector<WcCoreFit::WornCap> set = L.caps;
            WcCoreFit::WornLimbStandIns(a_j.caps, a_a.made, set);
            auto m = std::make_shared<WcCoreFit::WornLimbMade>();
            WcCoreFit::WornFitLimbs(set, in, a_j.reach, a_j.sinkW, a_j.skinMode != 0, *m, a_j.stepRule, a_j.capOwn);
            a_a.limb = std::move(m);
        }

        void FitWornMathCore(const WornJob& a_j, WornAnswer& a_a);

        constexpr float kRigLatU = 1.f, kRigCellU = 1.5f, kBandWrapU = 3.f, kBandZLo = 50.f, kBandZHi = 82.f, kBandZPadU = 1.f;
        __declspec(noinline) std::unique_ptr<WornJob> WornRigFilter(const WornJob& a_j, WornAnswer& a_a) {
            const WornDecode& d = *a_j.dec;
            auto              nd = std::make_shared<WornDecode>(d);
            const auto&       rig = d.rigPts;
            a_a.rigPts    = static_cast<int>(rig.size());
            a_a.rigShapes = d.rigShapes;
            if (a_j.beltBand && !rig.empty() && a_j.beltBandU > 0.f) {
                std::unordered_map<std::uint32_t, std::array<float, 4>> box;
                for (const auto& s : nd->shapes)
                    for (const auto& q : s.pts) {
                        auto [it, fresh] = box.try_emplace(s.piece, std::array<float, 4>{ 1e30f, -1e30f, 1e30f, -1e30f });
                        auto& b = it->second;
                        b[0] = (std::min)(b[0], q[2]); b[1] = (std::max)(b[1], q[2]); b[2] = (std::min)(b[2], q[0]); b[3] = (std::max)(b[3], q[0]);
                    }
                for (const auto& [piece, b] : box) {
                    if (!(b[1] - b[0] <= a_j.beltBandU) || !(b[2] < -kBandWrapU) || !(b[3] > kBandWrapU) || b[1] < kBandZLo || b[0] > kBandZHi) continue;
                    bool rigAt = false;
                    for (const auto& q : rig)
                        if (q[2] >= b[0] - kBandZPadU && q[2] <= b[1] + kBandZPadU) { rigAt = true; break; }
                    if (!rigAt) continue;
                    for (auto& s : nd->shapes)
                        if (s.piece == piece && !s.pts.empty()) {
                            if (a_a.beltNames.size() < 160) a_a.beltNames += fmt::format("{}'{}' ({:.1f} u tall)", a_a.beltNames.empty() ? "" : ", ", s.pieceName.empty() ? s.name : s.pieceName, b[1] - b[0]);
                            s.pts.clear();
                        }
                    ++a_a.beltDrop;
                }
            }
            if (a_j.rigUnder && !rig.empty()) {
                std::unordered_map<std::int64_t, std::vector<int>> grid;
                const auto cell = [](float v) { return static_cast<std::int64_t>(std::floor(v / kRigCellU)); };
                const auto key  = [](std::int64_t x, std::int64_t y, std::int64_t z) { return (x & 0x1FFFFF) | ((y & 0x1FFFFF) << 21) | ((z & 0x1FFFFF) << 42); };
                for (int i = 0; i < static_cast<int>(rig.size()); ++i) grid[key(cell(rig[i][0]), cell(rig[i][1]), cell(rig[i][2]))].push_back(i);
                std::vector<const WcCoreFit::WornCap*> skin;
                for (const auto& c : a_j.caps) skin.push_back(&c);
                if (a_j.limb)
                    for (const auto& c : a_j.limb->caps) skin.push_back(&c);
                for (auto& s : nd->shapes) {
                    std::vector<std::array<float, 3>> keep;
                    keep.reserve(s.pts.size());
                    for (const auto& p : s.pts) {
                        ++a_a.rigOf;

                        float bestD = 1e30f, S[3] = { 0.f, 0.f, 0.f };
                        for (const auto* c : skin) {
                            const float ab[3] = { c->b[0] - c->a[0], c->b[1] - c->a[1], c->b[2] - c->a[2] };
                            const float l2    = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
                            float       u     = l2 > 1e-8f ? ((p[0] - c->a[0]) * ab[0] + (p[1] - c->a[1]) * ab[1] + (p[2] - c->a[2]) * ab[2]) / l2 : 0.f;
                            u                 = u < 0.f ? 0.f : (u > 1.f ? 1.f : u);
                            const float x[3]  = { c->a[0] + u * ab[0], c->a[1] + u * ab[1], c->a[2] + u * ab[2] };
                            const float v[3]  = { p[0] - x[0], p[1] - x[1], p[2] - x[2] };
                            const float L     = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
                            const float dd    = L - c->r;
                            if (dd < bestD && L > 1e-6f) {
                                bestD = dd;
                                for (int k = 0; k < 3; ++k) S[k] = x[k] + v[k] / L * c->r;
                            }
                        }
                        bool under = false;
                        if (bestD > 0.f && bestD < 1e29f) {
                            const float sp[3] = { p[0] - S[0], p[1] - S[1], p[2] - S[2] };
                            const float l2    = sp[0] * sp[0] + sp[1] * sp[1] + sp[2] * sp[2];
                            const float lo[3] = { (std::min)(S[0], p[0]) - kRigLatU, (std::min)(S[1], p[1]) - kRigLatU, (std::min)(S[2], p[2]) - kRigLatU };
                            const float hi[3] = { (std::max)(S[0], p[0]) + kRigLatU, (std::max)(S[1], p[1]) + kRigLatU, (std::max)(S[2], p[2]) + kRigLatU };
                            for (std::int64_t cx = cell(lo[0]); !under && cx <= cell(hi[0]); ++cx)
                                for (std::int64_t cy = cell(lo[1]); !under && cy <= cell(hi[1]); ++cy)
                                    for (std::int64_t cz = cell(lo[2]); !under && cz <= cell(hi[2]); ++cz) {
                                        const auto g = grid.find(key(cx, cy, cz));
                                        if (g == grid.end()) continue;
                                        for (int qi : g->second) {
                                            const auto& q   = rig[static_cast<std::size_t>(qi)];
                                            const float w[3] = { q[0] - S[0], q[1] - S[1], q[2] - S[2] };
                                            const float t    = l2 > 1e-8f ? (w[0] * sp[0] + w[1] * sp[1] + w[2] * sp[2]) / l2 : -1.f;
                                            if (!(t > 0.f && t < 1.f)) continue;
                                            const float e[3] = { w[0] - t * sp[0], w[1] - t * sp[1], w[2] - t * sp[2] };
                                            if (e[0] * e[0] + e[1] * e[1] + e[2] * e[2] <= kRigLatU * kRigLatU) { under = true; break; }
                                        }
                                    }
                        }
                        if (under) ++a_a.rigDrop;
                        else keep.push_back(p);
                    }
                    s.pts = std::move(keep);
                }
            }
            auto j2 = std::make_unique<WornJob>(a_j);
            j2->dec = nd;
            return j2;
        }
        void FitWornMath(const WornJob& a_j, WornAnswer& a_a) {
            if ((a_j.rigUnder || a_j.beltBand) && a_j.dec && a_j.dec->rigRead) {
                const std::unique_ptr<WornJob> f = WornRigFilter(a_j, a_a);
                FitWornMathCore(*f, a_a);
                return;
            }
            FitWornMathCore(a_j, a_a);
        }
        void FitWornMathCore(const WornJob& a_j, WornAnswer& a_a) {
            if (a_j.level >= 4) { FitWornMath4(a_j, a_a); if (a_j.limb) FitLimbMath(a_j, a_a); return; }
            std::vector<std::array<float, 3>> pts;
            const float                       r2 = a_j.r * a_j.r;
            const WornDecode*                 d  = a_j.dec.get();
            a_a.nearN.assign(d ? d->shapes.size() : 0u, 0);
            for (size_t s = 0; d && s < d->shapes.size(); ++s)
                for (const auto& q : d->shapes[s].pts) {
                    const float e = (q[0] - a_j.c0[0]) * (q[0] - a_j.c0[0]) + (q[1] - a_j.c0[1]) * (q[1] - a_j.c0[1]) + (q[2] - a_j.c0[2]) * (q[2] - a_j.c0[2]);
                    if (!(e <= r2)) continue;
                    ++a_a.nearN[s];
                    if (q[0] >= a_j.lo[0] && q[0] <= a_j.hi[0] && q[1] >= a_j.lo[1] && q[1] <= a_j.hi[1] && q[2] >= a_j.lo[2] && q[2] <= a_j.hi[2]) pts.push_back(q);
                }
            a_a.pts = static_cast<int>(pts.size());
            std::vector<WcCoreFit::WornHit> hit;
            WcCoreFit::WornCount(a_j.caps, pts, a_j.reach, hit);
            for (auto& row : a_a.hit)
                for (auto& h : row) h = WcCoreFit::WornHit{};
            for (size_t i = 0; i < a_j.caps.size(); ++i) {
                const auto& c = a_j.caps[i];
                if (!c.target || c.body < 0 || c.body >= kAll || c.cap < 0 || c.cap >= WcCoreFit::kMaxFit) continue;
                a_a.hit[c.body][c.cap] = hit[i];
            }
            WornGrow(a_j, a_a);
        }

        bool SameWornCaps(const std::vector<WcCoreFit::WornCap>& a_x, const std::vector<WcCoreFit::WornCap>& a_y) {
            if (a_x.size() != a_y.size()) return false;
            for (size_t i = 0; i < a_x.size(); ++i) {
                const auto& u = a_x[i];
                const auto& v = a_y[i];
                if (u.body != v.body || u.cap != v.cap || u.target != v.target || !(u.r == v.r) || u.share != v.share) return false;
                for (int c = 0; c < 3; ++c)
                    if (!(u.a[c] == v.a[c]) || !(u.b[c] == v.b[c])) return false;
            }
            return true;
        }

        bool SphereHolds(const WornDecode& a_d, const float a_c[3], float a_r) {
            const float dx = a_c[0] - a_d.c0[0], dy = a_c[1] - a_d.c0[1], dz = a_c[2] - a_d.c0[2];
            return std::sqrt(dx * dx + dy * dy + dz * dz) + a_r <= a_d.r - 0.01f;
        }

        void LimbDecodeSphere(const WornJob& a_j, float a_pad, float a_c0[3], float& a_r) {
            const WornLimbJob& L    = *a_j.limb;
            const float        d[3] = { L.c0[0] - a_j.c0[0], L.c0[1] - a_j.c0[1], L.c0[2] - a_j.c0[2] };
            const float        len  = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (len + L.r <= a_j.r) {
                std::memcpy(a_c0, a_j.c0, 3 * sizeof(float));
                a_r = a_j.r + a_pad;
                return;
            }
            if (len + a_j.r <= L.r) {
                std::memcpy(a_c0, L.c0, 3 * sizeof(float));
                a_r = L.r + a_pad;
                return;
            }
            const float R = 0.5f * (len + a_j.r + L.r);
            const float t = (R - a_j.r) / len;
            for (int j = 0; j < 3; ++j) a_c0[j] = a_j.c0[j] + d[j] * t;
            a_r = R + a_pad;
        }

        bool ButtWindowSphere(const WornJob& a_j, int a_side, float a_pad, float a_c[3], float& a_r) {
            if (!a_j.butt.on || a_side < 0 || a_side > 1 || a_j.butt.ci[a_side] < 0) return false;
            const float* w  = a_j.butt.row[a_side];
            float        d2 = 0.f;
            for (int q = 0; q < 3; ++q) {
                a_c[q] = 0.5f * (w[q] + w[3 + q]);
                d2 += (w[3 + q] - w[q]) * (w[3 + q] - w[q]);
            }
            a_r = 0.5f * std::sqrt(d2) + w[6] + BodyDiskCore::kButtDressWinU + 0.05f + a_pad;
            return std::isfinite(a_r) && std::isfinite(a_c[0]) && std::isfinite(a_c[1]) && std::isfinite(a_c[2]);
        }

        void ButtDecodeSphere(const WornJob& a_j, float a_pad, float a_c0[3], float& a_r) {
            for (int side = 0; side < 2; ++side) {
                float c[3], r = 0.f;
                if (!ButtWindowSphere(a_j, side, a_pad, c, r)) continue;
                const float d[3] = { c[0] - a_c0[0], c[1] - a_c0[1], c[2] - a_c0[2] };
                const float len  = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                if (len + r <= a_r) continue;
                if (len + a_r <= r) {
                    std::memcpy(a_c0, c, 3 * sizeof(float));
                    a_r = r;
                    continue;
                }
                const float R = 0.5f * (len + a_r + r);
                const float t = (R - a_r) / len;
                for (int j = 0; j < 3; ++j) a_c0[j] += d[j] * t;
                a_r = R;
            }
        }

        bool ButtWindowsHeld(const WornDecode& a_d, const WornJob& a_j) {
            for (int side = 0; side < 2; ++side) {
                float c[3], r = 0.f;
                if (ButtWindowSphere(a_j, side, 0.f, c, r) && !SphereHolds(a_d, c, r)) return false;
            }
            return true;
        }

        struct FwSlot {
            std::uint32_t            id{ 0 };
            std::uint64_t            seq{ 0 };
            std::shared_ptr<WornJob> job;
        };
        struct FwDone {
            std::uint32_t            id{ 0 };
            std::uint64_t            seq{ 0 };
            std::shared_ptr<WornJob> job;
            WornAnswer               ans;
        };
        struct Fw {
            std::mutex                 mx;
            std::condition_variable    cv;
            std::deque<FwSlot>         q;
            std::vector<FwDone>        done;
            std::atomic<bool>          ready{ false };
            std::atomic<std::uint64_t> replaced{ 0 };
            std::atomic<bool>          dead{ false };

            std::deque<std::pair<std::function<void()>, std::function<void()>>> side;
        };
        std::atomic<Fw*> g_fw{ nullptr };

        int FwFilter(unsigned long a_code, std::uint32_t* a_out) {
            *a_out = a_code ? static_cast<std::uint32_t>(a_code) : 1u;
            return EXCEPTION_EXECUTE_HANDLER;
        }
        bool FwMathSeh(const WornJob* a_j, WornAnswer* a_a) {
            __try {
                FitWornMath(*a_j, *a_a);
                return true;
            } __except (FwFilter(GetExceptionCode(), &a_a->fault)) {
                return false;
            }
        }

        bool FwSideSeh(std::function<void()>* a_f) {
            __try {
                (*a_f)();
                return true;
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                return false;
            }
        }
        void FwMain(Fw* a_fw) {
            try {
                for (;;) {
                    FwSlot s;
                    std::pair<std::function<void()>, std::function<void()>> sj;
                    {
                        std::unique_lock lk(a_fw->mx);
                        a_fw->cv.wait(lk, [a_fw] { return !a_fw->q.empty() || !a_fw->side.empty(); });
                        if (!a_fw->q.empty()) {
                            s = std::move(a_fw->q.front());
                            a_fw->q.pop_front();
                        } else {
                            sj = std::move(a_fw->side.front());
                            a_fw->side.pop_front();
                        }
                    }
                    if (sj.first) {
                        if (!FwSideSeh(&sj.first) && sj.second) sj.second();
                        continue;
                    }
                    auto    dHeap = std::make_unique<FwDone>();
                    FwDone& d     = *dHeap;
                    d.id  = s.id;
                    d.seq = s.seq;
                    const auto t0 = std::chrono::steady_clock::now();
                    if (s.job) FwMathSeh(s.job.get(), &d.ans);
                    d.ans.us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
                    d.job    = std::move(s.job);
                    {
                        std::lock_guard lk(a_fw->mx);
                        a_fw->done.push_back(std::move(d));
                    }
                    a_fw->ready.store(true, std::memory_order_release);
                }
            } catch (...) {
            }
            a_fw->dead.store(true, std::memory_order_release);
        }

        Fw* FwGet(bool* a_started) {
            static bool s_failed = false;
            if (Fw* f = g_fw.load(std::memory_order_acquire)) return f->dead.load(std::memory_order_acquire) ? nullptr : f;
            if (s_failed) return nullptr;
            auto* f = new Fw();
            try {
                std::thread(FwMain, f).detach();
            } catch (...) {
                s_failed = true;
                delete f;
                return nullptr;
            }
            g_fw.store(f, std::memory_order_release);
            if (a_started) *a_started = true;
            return f;
        }

        void FwPost(Fw* a_fw, std::uint32_t a_id, std::uint64_t a_seq, std::shared_ptr<WornJob> a_job) {
            std::shared_ptr<WornJob> old;
            {
                std::lock_guard lk(a_fw->mx);
                bool put = false;
                for (auto& s : a_fw->q)
                    if (s.id == a_id) {
                        old   = std::move(s.job);
                        s.seq = a_seq;
                        s.job = std::move(a_job);
                        put   = true;
                        a_fw->replaced.fetch_add(1, std::memory_order_relaxed);
                        break;
                    }
                if (!put) a_fw->q.push_back(FwSlot{ a_id, a_seq, std::move(a_job) });
            }
            a_fw->cv.notify_one();
        }

        void FwTake(Fw* a_fw, std::vector<FwDone>& a_out) {
            if (!a_fw->ready.exchange(false, std::memory_order_acq_rel)) return;
            std::lock_guard lk(a_fw->mx);
            for (auto& d : a_fw->done) a_out.push_back(std::move(d));
            a_fw->done.clear();
        }

        std::size_t FwDrain(Fw* a_fw) {
            std::deque<FwSlot>  q;
            std::vector<FwDone> d;
            std::deque<std::pair<std::function<void()>, std::function<void()>>> sq;
            {
                std::lock_guard lk(a_fw->mx);
                q.swap(a_fw->q);
                d.swap(a_fw->done);
                sq.swap(a_fw->side);
            }
            return q.size() + d.size() + sq.size();
        }

        struct LimbCap {
            float       a[3]{}, b[3]{};
            float       r{ 0.f };
            const char* role{ "" };
            int         hipSlot{ -1 };

            bool        top1{ false };
            float       baseA[3]{}, baseB[3]{}, baseR{ 0.f };

            std::int8_t hipRank{ -1 };
            bool        hug{ false };

            bool        nameBury{ false };

            bool        hugLast{ false };
        };
        struct LimbSpare {
            void* bhk{ nullptr };
            int   n{ 0 };
        };
        constexpr std::uint8_t kLimbFromNone = 255;
        struct LimbBody {

            RE::NiPointer<RE::NiAVObject> ride;
            Offset                        off;
            std::uint8_t                  from{ kLimbFromNone };
            std::uint32_t                 bipedPart{ 0 };
            int                           nCaps{ 0 };
            LimbCap                       cap[WcData::kMaxRowsPerBone];
            std::string                   skipped;
            std::string                   why;

            void*                         tpl{ nullptr };
            int                           tplCaps{ 0 };
            std::vector<LimbSpare>        spare;
            PpbBreast::Softbody::CopyHostPose pose{};
            bool                          posed{ false };
            float                         lastP[3]{};
            float                         speedU{ 1e9f };
            Offset                        glFrom;
            double                        glT0{ 0.0 };

            void*                         ghost{ nullptr };
            void*                         ghostOf{ nullptr };
            std::uint32_t                 ghostStamp{ 0 };
            std::uint32_t                 tplStamp{ 0 };

            bool                          poseOk{ false };

            void*                         twin{ nullptr };
            int                           twinCaps{ 0 };
            std::uint32_t                 twinMask{ 0 };
            std::uint32_t                 twinStamp{ 0 };
            std::vector<LimbSpare>        twinSpare;
            bool                          hipWhole{ false };

            bool                          rideOn{ false };
            std::uint64_t                 rideSaid{ 0 };
            std::int8_t                   rideMeas[WcData::kMaxRowsPerBone]{};
            float                         rideMTop[WcData::kMaxRowsPerBone]{}, rideMLow[WcData::kMaxRowsPerBone]{};
            const char*                   rideWhy[WcData::kMaxRowsPerBone]{};
            std::uint32_t                 rideMStamp{ 0 };
            float                         rideGA[WcData::kMaxRowsPerBone][3]{}, rideGB[WcData::kMaxRowsPerBone][3]{};
            std::int8_t                   rideGhost{ 0 };
        };

        struct LimbSig {
            int                       level{ 0 };
            int                       route{ 0 };
            const WcData::FamilyData* fam{ nullptr };
            float                     es{ 0.f }, qArm{ 1.f }, qThigh{ 1.f }, rb{ 1.f };
            bool                      qArmOk{ false }, qThighOk{ false };

            bool                      wornLimbs{ false };
            float                     reach{ 0.f };
            std::uint64_t             wornSig{ 0 };
            bool                      hipRows{ false };
            int                       stepRule{ 0 };
            int                       capOwn{ 0 };

            std::uint32_t             hipStamp{ 0 }, hipReady{ 0 };
            float                     hipOutU{ 0.f };

            bool                      hipAll{ false }, top1{ false };
            float                     buryS{ 0.f };

            std::uint64_t             hugHash{ 0 };
            std::uint32_t             hugReady{ 0 };
            bool                      topByName{ false };
        };
        struct LimbSet {
            LimbBody      body[kLimbs];
            std::uint32_t mask[kLimbRegionCount]{};
            LimbSig       sig;
            const char*   famKey{ "?" };
            bool          seat{ true };
            std::uint64_t poseFrame{ 0 };
            std::string   wornText;
        };

        struct Prep {
            const void*                   root3D{ nullptr };
            RE::NiPointer<RE::NiAVObject> rootHold;
            RE::NiPointer<RE::bhkWorld>   world;
            RE::NiPointer<RE::NiAVObject> ride[kAll];
            RE::NiPointer<RE::NiAVObject> groupNode;
            Geometry                      geo;
            Offset                        off[kAll];
            std::uint32_t                 group{ 0 }, mask[kRegions]{};
            bool                          male{ false }, beast{ false };
            std::string                   maskTxt, missing;
            double                        measureUs{ 0.0 };
            int                           kept{ 0 };
            std::uint32_t                 neckPart{ 0 }, maskNoNeck{ 0 };
            int                           neckFrom{ 0 };

            bool                          wornDefer{ false };
            std::shared_ptr<WornJob>      wornJob;

            Geometry                      tgeo;
            int                           route{ 0 };

            std::uint8_t                  offFrom[kAll]{};

            std::unique_ptr<LimbSet>      limbs;
        };
        struct Set {
            RE::FormID                    id{ 0 };
            std::string                   name;
            const void*                   root3D{ nullptr };
            RE::NiPointer<RE::NiAVObject> rootHold;
            RE::NiPointer<RE::bhkWorld>   world;
            RE::NiPointer<RE::NiAVObject> ride[kAll];
            RE::NiPointer<RE::NiAVObject> groupNode;
            void*                         body[kAll]{};
            Geometry                      geo;
            Offset                        off[kAll];
            std::uint32_t                 group{ 0 }, mask[kRegions]{}, generation{ 0 }, down{ 0 };
            bool                          male{ false }, beast{ false };
            float                         lastP[kAll][3]{};
            float                         speedU{ 1e9f };
            bool                          seat{ true };
            std::uint32_t                 neckPart{ 0 };

            Offset                        glFrom[kAll];
            double                        glT0[kAll]{};

            std::uint32_t                 neckPartNow{ 0 };

            Geometry                      tgeo;
            int                           route{ 0 };
            int                           tplCaps[kAll]{};

            struct Spare {
                void* bhk{ nullptr };
                int   n{ 0 };
            };
            std::vector<Spare>            spare[kAll];

            PpbBreast::Softbody::CopyHostPose pose[kAll]{};
            bool                          posed[kAll]{};
            std::uint64_t                 poseFrame{ 0 };
            std::uint8_t                  offFrom[kAll]{};

            void*                         ghost[kAll]{};
            void*                         ghostOf[kAll]{};
            std::uint32_t                 ghostStamp[kAll]{};
            std::uint32_t                 tplStamp[kAll]{};
            RE::NiPointer<RE::bhkWorld>   ghostWorld;

            std::unique_ptr<LimbSet>      limbs;

            void*                         bGhost[2]{};
            void*                         bGhostOf[2]{};
            std::uint32_t                 bGhostStamp[2]{};

            void*                         tGhost[5]{};
            void*                         tGhostOf[5]{};

            bool                          seatedChest{ false };

            void*                         twin[kAll]{};
            int                           twinCaps[kAll]{};
            std::uint32_t                 twinMask[kAll]{};
            std::uint32_t                 twinStamp[kAll]{};
            std::vector<Spare>            twinSpare[kAll];
            bool                          hipWhole[kAll]{};

            Offset                        poseOff[kAll];

            std::uint64_t                 askCore{ 0 }, askAll{ 0 }, allFrame{ 0 }, cmpCore{ 0 }, cmpAll{ 0 };
            bool                          settled{ false };
        };
        int CoreCaps(const Geometry& g) {
            int n = 0;
            for (int k = 0; k < kBodies + (g.neck ? 1 : 0); ++k) n += static_cast<int>(g.body[k].caps.size());
            return n;
        }
        int HerCaps(const Geometry& g) {
            int n = 0;
            for (int k = 0; k < kBodies + (g.neck ? 1 : 0); ++k) n += g.body[k].herN;
            return n;
        }

        std::vector<std::unique_ptr<Set>>             g_sets;
        std::deque<RE::FormID>                        g_queue;
        std::unordered_map<RE::FormID, std::uint32_t> g_gen;
        std::unordered_map<RE::FormID, std::string>   g_waitSaid;

        struct NoBone { const void* root{ nullptr }; const char* node{ nullptr }; };
        std::unordered_map<RE::FormID, NoBone>        g_noBone;
        std::uint64_t g_frame = 0;
        std::uint64_t g_nBuilt = 0, g_nRebuilt = 0, g_nResized = 0, g_nRemoved = 0, g_nRefiltered = 0, g_nReseated = 0, g_leaked = 0;
        double        g_driveUsSum = 0.0, g_driveUsMax = 0.0;
        std::uint64_t g_driveN = 0;
        bool          g_wasOn = false, g_saidOff = false, g_askedSeen = false;
        int           g_listFellBack = 0;
        std::string   g_listFailure;

        int           g_limbsNow = 0;
        bool          g_limbsSeen = false, g_limbsLive = false;
        std::uint64_t g_limbNew = 0, g_limbRewritten = 0, g_limbReused = 0, g_limbDropped = 0, g_limbRemade = 0, g_limbReseated = 0;
        constexpr int kLimbsBuilt = 2;
        std::unordered_map<RE::FormID, std::size_t> g_limbSaid;
        std::unordered_map<RE::FormID, std::size_t> g_kidSaid;

        std::vector<RE::FormID> g_earlyIds;
        std::uint64_t           g_nEarly     = 0;
        bool                    g_earlyOn    = false;
        bool                    g_earlySaid  = false;
        const char*             g_earlySince = "this session began";

        std::atomic<bool>          g_live{ false };
        std::atomic<std::uint64_t> g_apiCalls{ 0 };

        std::atomic<std::uint32_t> g_askedMask{ 0 };
        std::atomic<bool>          g_refilterAsked{ false };

        bool                       g_neckOwn = false, g_neckKnobWas = true, g_neckEdge = false;
        std::atomic<bool>          g_neckRefusedSaid{ false };
        std::atomic<std::uint64_t> g_neckRefused{ 0 };

        std::atomic<std::uint32_t> g_regionParts[kRegions]{};
        std::atomic<std::uint64_t> g_askWc[kRegions]{};
        std::atomic<std::uint64_t> g_askPrec[kRegions]{};
        std::string AskedText() {
            const std::uint32_t m = g_askedMask.load(std::memory_order_relaxed);
            if (!m) return LegSet::RigAsked() ? "a rig asked for the interface but read NO region yet - every rig x region pair is IGNORED"
                                              : "NOT asked yet - every pair with a region is IGNORED";
            std::string t = "region(s) READ by a rig (their rig x region pairs go to the rig):";
            for (int r = 0; r < kRegions; ++r)
                if (m & (1u << r)) t += fmt::format(" {}", kRegionName[r]);
            return t;
        }
        std::mutex                 g_pubMx;
        std::unordered_map<std::uint64_t, PPBWC::BodyRegionSet> g_pub;
        static_assert(kRegions <= 8, "Key packs the region in 3 bits");
        std::uint64_t Key(RE::FormID a_id, int a_region) { return (static_cast<std::uint64_t>(a_id) << 3) | static_cast<std::uint64_t>(a_region); }

        std::uint32_t BodyWordOf(int a_k, std::uint32_t a_group) {
            return CoreWordOf(a_k == kNeck, kRegionPart[kDef[a_k].region], a_group, g_neckOwn);
        }

        std::string CallerModuleName() {
            HMODULE self = nullptr;
            ::GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                 reinterpret_cast<LPCSTR>(&CallerModuleName), &self);
            void*          frames[16]{};
            const unsigned n = ::RtlCaptureStackBackTrace(0, 16, frames, nullptr);
            for (unsigned i = 0; i < n; ++i) {
                HMODULE m = nullptr;
                if (!::GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                          reinterpret_cast<LPCSTR>(frames[i]), &m) || !m || m == self)
                    continue;
                char path[MAX_PATH]{};
                if (!::GetModuleFileNameA(m, path, MAX_PATH)) return "a module without a file name";
                const std::string s(path);
                const auto        cut = s.find_last_of("\\/");
                return cut == std::string::npos ? s : s.substr(cut + 1);
            }
            return "unknown (no other module on the caller's stack)";
        }

        void NeckAskReceipt(bool a_granted, std::uint32_t a_size) {
            const std::string who = CallerModuleName();
            if (a_granted)
                logger::info("WCBODY: a rig READ the NECK region (slot 02, region 3) - asked by {} (its BodyRegionSet {} bytes) of PPB's World Collider "
                             "API version {} - GRANTED (wcNeckPart 1): her NECK World Collider now carries its OWN part {} (was {}, inside the upper body "
                             "region) - every built neck is re-tagged at PPB's next World Collider frame, every later one is born with it; from now on PPB "
                             "hands every rig x neck pair (layer 56 parts 23 / 24 / 26 x part {}) to the rig (law L1, per region)",
                             who, a_size, PPBWC::kVersion, PPBWC::kPartNeck, PPBWC::kPartUpperBody, PPBWC::kPartNeck);
            else
                logger::info("WCBODY: a rig asked for the NECK region (slot 02, region 3) - asked by {} (its BodyRegionSet {} bytes) of PPB's World "
                             "Collider API version {} - REFUSED by the knob wcNeckPart 0: answered `false`, exactly as a v2 PPB; her neck stays on part {} "
                             "inside the upper body region (said once until the knob is 1 again; the census counts the refusals)",
                             who, a_size, PPBWC::kVersion, PPBWC::kPartUpperBody);
        }

        void LimbAskReceipt(std::uint32_t a_region, std::uint32_t a_size) {
            const int         row = static_cast<int>(a_region) - static_cast<int>(PPBWC::kRegionArms);
            const char* const nm  = (row >= 0 && row < kLimbRegionCount) ? kLimbRegions[row].name : "?";
            const char* const one = row == 0 ? "arm" : row == 1 ? "leg" : row == 2 ? "foot" : "?";
            logger::info("WCBODY: a rig READ the {} region (slot 02, region {}) - asked by {} (its BodyRegionSet {} bytes) - her {} World Colliders are offered "
                         "to her PCW and her neighbours' while wcLimbs is 2 (now {}); no body re-tagged (their words are fixed at birth)",
                         nm, a_region, CallerModuleName(), a_size, one, ObjectHold::WcLimbsLevel());
        }

        std::string NeckCensusText(std::uint64_t a_asks) {
            const bool          asked   = ((g_askedMask.load(std::memory_order_relaxed) >> PPBWC::kRegionNeck) & 1u) != 0u;
            const std::uint64_t refused = g_neckRefused.load(std::memory_order_relaxed);
            if (!asked && !refused) return std::string();
            std::size_t n22 = 0, n20 = 0;
            for (const auto& sp : g_sets)
                if (sp->body[kNeck]) ++(sp->neckPartNow == PPBWC::kPartNeck ? n22 : n20);
            return fmt::format(" | the neck's own part (WC API v3): {} - necks on part 22: {}, on part 20: {}; a Havok rig piece x a part-22 neck {} "
                               "in 10 s; region 3 refused {} time(s) so far (wcNeckPart 0)",
                               g_neckOwn ? "ON (a rig READ region 3, wcNeckPart 1)" : (asked ? "OFF (a rig read region 3, wcNeckPart 0)" : "OFF (never granted)"),
                               n22, n20, a_asks, refused);
        }

        bool          g_leanFind  = false;
        std::uint64_t g_setsEpoch = 0;

        bool          g_rideLeft[2]{ true, true };
        bool          g_rideEach = true, g_rideSaw[2]{};

        int                        g_askMode  = 0;
        bool                       g_askOpen  = false, g_askQuiet = false;
        float                      g_askDt    = 0.f;
        std::vector<RE::FormID>    g_setIds;
        std::uint64_t              g_setIdsEpoch = ~0ull;
        void NeedCore(Set& s);
        void NeedAll(Set& s);
        struct SetMemo { RE::FormID id{ 0 }; Set* set{ nullptr }; std::uint64_t epoch{ 0 }; };
        SetMemo       g_setMemo;
        Set* FindSet(RE::FormID a_id) {
            if (g_askMode == 1) {
                const SetMemo& m = g_setMemo;
                if (m.set && m.id == a_id && m.epoch == g_setsEpoch && m.set->id == a_id) return m.set;
                if (g_setIdsEpoch != g_setsEpoch) {
                    g_setIds.clear();
                    for (const auto& s : g_sets) g_setIds.push_back(s->id);
                    g_setIdsEpoch = g_setsEpoch;
                }
                for (std::size_t i = 0; i < g_setIds.size(); ++i)
                    if (g_setIds[i] == a_id) {
                        g_setMemo = SetMemo{ a_id, g_sets[i].get(), g_setsEpoch };
                        return g_sets[i].get();
                    }
                return nullptr;
            }
            if (g_leanFind) {
                const SetMemo& m = g_setMemo;
                if (m.set && m.id == a_id && m.epoch == g_setsEpoch && m.set->id == a_id) return m.set;
                for (auto& s : g_sets)
                    if (s->id == a_id) {
                        g_setMemo = SetMemo{ a_id, s.get(), g_setsEpoch };
                        return s.get();
                    }
                return nullptr;
            }
            for (auto& s : g_sets) if (s->id == a_id) return s.get();
            return nullptr;
        }

        struct LimbTally {
            int           nOffer{ 0 };
            std::uint32_t parts{ 0 }, caps{ 0 };
            float         maxR{ 0.f };
        };
        LimbTally LimbTallyOf(const Set* a_s, int a_region) {
            LimbTally      t;
            const LimbSet* L   = a_s ? a_s->limbs.get() : nullptr;
            const int      row = a_region - static_cast<int>(PPBWC::kRegionArms);
            if (!L || row < 0 || row >= kLimbRegionCount) return t;
            for (int i = 0; i < kLimbs; ++i) {
                const LimbBody& b = L->body[i];
                if (kLimbDef[static_cast<std::size_t>(i)].row != row || !b.tpl || !b.poseOk) continue;
                ++t.nOffer;
                if (b.bipedPart > 0u && b.bipedPart < 32u) t.parts |= 1u << b.bipedPart;
                t.caps += static_cast<std::uint32_t>(b.tplCaps);
                if (b.twin) {
                    ++t.nOffer;
                    t.caps += static_cast<std::uint32_t>(b.twinCaps);
                }
                for (int c = 0; c < b.nCaps && c < WcData::kMaxRowsPerBone; ++c) t.maxR = (std::max)(t.maxR, b.cap[c].r);
            }
            return t;
        }

        bool LimbAskedOf(int a_region) { return ((g_askedMask.load(std::memory_order_relaxed) >> a_region) & 1u) != 0u; }
        PPBWC::BodyRegionSet Fill(std::uint32_t a_state, int a_region, const Set* a_s, std::uint32_t a_gen, const LimbStand& a_ls) {
            PPBWC::BodyRegionSet g{};
            g.size       = sizeof(g);
            g.state      = a_state;
            g.region     = static_cast<std::uint32_t>(a_region);
            g.layer      = PPBWC::kLayer;
            g.part       = kRegionPart[a_region];
            g.generation = a_gen;

            if (a_region == static_cast<int>(PPBWC::kRegionNeck))
                g.state = a_state == PPBWC::kLegSetReady
                              ? (a_s ? NeckRegionState(a_s->body[kNeck] != nullptr, a_s->neckPartNow) : static_cast<std::uint32_t>(PPBWC::kLegSetNone))
                              : (a_state == PPBWC::kLegSetBuilding && !ObjectHold::WcNeckOn() ? static_cast<std::uint32_t>(PPBWC::kLegSetNone) : a_state);

            if (a_region >= static_cast<int>(PPBWC::kRegionArms)) {
                const int       li = a_region - static_cast<int>(PPBWC::kRegionArms);
                const LimbTally t  = LimbTallyOf(a_s, a_region);
                g.state = a_s ? LimbRegionState(a_state, g_limbsNow, LimbAskedOf(a_region), t.nOffer, a_ls.listed[li], a_ls.live[li], a_ls.farParked)
                              : static_cast<std::uint32_t>(PPBWC::kLegSetNone);
                if (a_s) {
                    g.group      = a_s->group;
                    g.generation = a_s->generation;
                    g.down       = a_s->down;
                }
                if (g.state != static_cast<std::uint32_t>(PPBWC::kLegSetNone)) {
                    g.partsMask  = t.parts;
                    g.capsules   = t.caps;
                    g.maxRadiusU = t.maxR;
                }
                g.pcwGeneration = a_ls.pcwGen;
                return g;
            }
            if (a_s) {
                g.partsMask  = a_s->mask[a_region];
                g.group      = a_s->group;
                g.generation = a_s->generation;
                g.down       = a_s->down;
                for (int k = 0; k < kAll; ++k) {
                    if (k == kNeck && !a_s->body[kNeck]) continue;
                    if (CountRegionOf(k == kNeck, kDef[k].region, a_s->neckPartNow) != a_region) continue;
                    g.capsules += static_cast<std::uint32_t>(a_s->tgeo.body[k].caps.size());
                    for (const auto& c : a_s->tgeo.body[k].caps) g.maxRadiusU = (std::max)(g.maxRadiusU, c.r);
                }
            }
            g.pcwGeneration = a_ls.pcwGen;
            return g;
        }

        struct PubNote {
            std::uint32_t state{ 0 };
            int           tenantBodies{ 0 };
            std::uint32_t limb[kLimbRegionCount]{};
        };
        std::unordered_map<RE::FormID, PubNote> g_pubNote;

        __declspec(noinline) void LimbEdges(PubNote& a_n, RE::FormID a_id, std::uint32_t a_core, const PPBWC::BodyRegionSet* a_g, const Set* a_s,
                                            const LimbStand& a_ls) {
            for (int li = 0; li < kLimbRegionCount; ++li) {
                const int r = static_cast<int>(PPBWC::kRegionArms) + li;
                if (!LimbAskedOf(r)) continue;
                const std::uint32_t now = a_core != static_cast<std::uint32_t>(PPBWC::kLegSetNone) ? a_g[r].state : static_cast<std::uint32_t>(PPBWC::kLegSetNone);
                if (now == a_n.limb[li]) continue;
                a_n.limb[li]      = now;
                const LimbTally t = LimbTallyOf(a_s, r);
                logger::info("WCAPI {:08X}: {} {} ({}) | her templates there {}, her copies in HER PCW listed {} live {}{}", a_id, kLimbRegions[li].name,
                             now == PPBWC::kLegSetReady ? "ready" : now == PPBWC::kLegSetBuilding ? "building" : "none",
                             LimbRegionWhy(a_core, g_limbsNow, true, t.nOffer, a_ls.listed[li], a_ls.live[li], a_ls.farParked), t.nOffer, a_ls.listed[li],
                             a_ls.live[li], a_ls.farParked ? " (far-parked)" : "");
            }
        }
        bool SamePub(const PPBWC::BodyRegionSet& a_x, const PPBWC::BodyRegionSet& a_y) {
            return a_x.size == a_y.size && a_x.state == a_y.state && a_x.region == a_y.region && a_x.partsMask == a_y.partsMask &&
                   a_x.group == a_y.group && a_x.layer == a_y.layer && a_x.part == a_y.part && a_x.generation == a_y.generation &&
                   a_x.down == a_y.down && a_x.capsules == a_y.capsules && a_x.maxRadiusU == a_y.maxRadiusU &&
                   a_x.pcwGeneration == a_y.pcwGeneration;
        }
        void Unpublish(RE::FormID a_id) {
            std::lock_guard lk(g_pubMx);
            for (int r = 0; r < kRegions; ++r) g_pub.erase(Key(a_id, r));
        }

        void PublishPartMasks() {
            std::uint32_t m[kRegions]{};
            for (const auto& s : g_sets)
                for (int r = 0; r < kRegions; ++r) m[r] |= s->mask[r];
            for (int r = 0; r < kRegions; ++r) g_regionParts[r].store(m[r], std::memory_order_relaxed);
        }

        void HmdPos(float a_out[3]) {
            a_out[0] = a_out[1] = a_out[2] = 0.f;
            auto* pl = RE::PlayerCharacter::GetSingleton();
            auto* vr = pl ? pl->GetVRNodeData() : nullptr;
            if (auto* hmd = vr ? vr->UprightHmdNode.get() : nullptr) {
                a_out[0] = hmd->world.translate.x; a_out[1] = hmd->world.translate.y; a_out[2] = hmd->world.translate.z;
            } else if (pl) {
                const auto pp = pl->GetPosition();
                a_out[0] = pp.x; a_out[1] = pp.y; a_out[2] = pp.z + 120.f;
            }
        }
        bool Wanted(RE::Actor* a_actor) {

            if (g_kidsNow < 1) return a_actor && !a_actor->IsPlayerRef() && !a_actor->IsDisabled() && !PpbApi::IsExcludedActor(a_actor) && Restraint::Covers(a_actor) && !GrabDiag::IsWerewolfActor(a_actor);
            return a_actor && !a_actor->IsPlayerRef() && !a_actor->IsDisabled() && !PpbApi::IsMannequinActor(a_actor) && Restraint::OnPpbSkeleton(a_actor) && !GrabDiag::IsWerewolfActor(a_actor);
        }
        void WaitOnce(RE::FormID a_id, RE::Actor* a_actor, const std::string& a_why) {
            auto& last = g_waitSaid[a_id];
            if (last == a_why) return;
            last = a_why;
            if (ObjectHold::WcBodyLogOn())
                logger::info("WCBODY WAIT {:08X} '{}': {} - she stays `building` (a rig keeps its own colliders for her meanwhile)", a_id,
                             a_actor ? a_actor->GetName() : "?", a_why);
        }

        void M1Said(RE::FormID a_id) {
            static std::unordered_set<RE::FormID> s_said;
            if (s_said.insert(a_id).second)
                logger::info("WCBODY {:08X}: a second build of hers in one frame skipped (her fit worker's answer had just arrived)", a_id);
        }
        bool IsMale(RE::Actor* a_actor) {
            auto* base = a_actor ? a_actor->GetActorBase() : nullptr;
            return base && !base->IsFemale();
        }

        const WcCoreFit::WornMadeCap* WornMadeOf(const Geometry& g, int a_k, int a_i) {
            if (g.worn.level < 4 || a_k < 0 || a_k >= kAll || a_k == kNeck || a_i < 0 || a_i >= WcCoreFit::kMaxFit) return nullptr;
            const WcCoreFit::WornMadeCap& m = g.worn.made[a_k][a_i];
            return m.valid ? &m : nullptr;
        }
        int WornShellN(const Geometry& g, int a_k) { return (g.worn.level >= 4 && a_k == 1) ? static_cast<int>(g.worn.shell.size()) : 0; }

        float WornR(const Geometry& g, int a_k, size_t a_i) {
            if (g.worn.level >= 4) {
                const float r4 = g.body[a_k].caps[a_i].r;
                const WcCoreFit::WornMadeCap* m = a_i < static_cast<size_t>(WcCoreFit::kMaxFit) ? WornMadeOf(g, a_k, static_cast<int>(a_i)) : nullptr;
                return m ? m->r : r4;
            }
            const float r = g.body[a_k].caps[a_i].r;
            if (g.worn.level < 2 || a_k < 0 || a_k >= kAll || a_i >= static_cast<size_t>(WcCoreFit::kMaxFit) || (a_k == kNeck && g.worn.level < 3)) return r;
            const float w = g.worn.r[a_k][a_i];
            return w > r ? w : r;
        }

        void FitWorn(RE::Actor* a_actor, Prep& p) {
            WornNote&  w  = p.geo.worn;
            const auto t0 = std::chrono::steady_clock::now();
            std::vector<WcCoreFit::WornCap> caps;
            float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
            for (int k = 0; k < kAll; ++k) {
                if (k == kNeck && !p.geo.neck) continue;
                const RE::NiAVObject* node = p.ride[k].get();
                const float           s    = node ? node->world.scale : 0.f;
                if (!(s > 0.01f) || !std::isfinite(s)) {
                    w.why = fmt::format("her '{}' has no usable scale", kDef[k].node);
                    return;
                }
                w.scale[k]     = s;
                const auto& cs = p.geo.body[k].caps;
                for (size_t i = 0; i < cs.size() && i < static_cast<size_t>(WcCoreFit::kMaxFit); ++i) {
                    WcCoreFit::WornCap c;
                    WcCoreFit::BodyToBind(k, p.off[k].R, p.off[k].P, s, cs[i].a, c.a);
                    WcCoreFit::BodyToBind(k, p.off[k].R, p.off[k].P, s, cs[i].b, c.b);
                    c.r      = cs[i].r / s;
                    c.body   = k;
                    c.cap    = static_cast<int>(i);
                    c.target = WcCoreFit::IsWornTarget(k);
                    if (c.target)
                        for (int j = 0; j < 3; ++j) {
                            lo[j] = (std::min)(lo[j], (std::min)(c.a[j], c.b[j]) - c.r);
                            hi[j] = (std::max)(hi[j], (std::max)(c.a[j], c.b[j]) + c.r);
                        }
                    caps.push_back(c);
                }

                if (k == 1 && p.geo.wearer) {
                    const auto& h = p.geo.body[1].her;
                    for (int ch : { p.geo.bustCh[0], p.geo.bustCh[1] }) {
                        if (ch < 0 || ch >= h.n || !h.ok[ch]) continue;
                        WcCoreFit::WornCap c;
                        WcCoreFit::BodyToBind(1, p.off[1].R, p.off[1].P, s, h.a[ch], c.a);
                        WcCoreFit::BodyToBind(1, p.off[1].R, p.off[1].P, s, h.b[ch], c.b);
                        c.r    = h.r[ch] / s;
                        c.body = -2;
                        caps.push_back(c);
                    }
                }
            }
            for (const auto& l : WcCoreFit::kWornLimb) {
                WcCoreFit::WornCap c;
                std::memcpy(c.a, l.a, sizeof c.a);
                std::memcpy(c.b, l.b, sizeof c.b);
                c.r    = l.r;
                c.body = -1;
                caps.push_back(c);
            }
            if (!(hi[0] > lo[0])) {
                w.why = "she carries no chest capsule to fit";
                return;
            }

            const float reach = w.reach;
            float       c0[3], d2 = 0.f;
            for (int j = 0; j < 3; ++j) {
                lo[j] -= reach;
                hi[j] += reach;
                c0[j] = 0.5f * (lo[j] + hi[j]);
                d2 += (hi[j] - lo[j]) * (hi[j] - lo[j]);
            }
            std::vector<PpbBreast::SkinMesh::WornPiece> pc;
            PpbBreast::SkinMesh::WornPieces(a_actor, nullptr, pc);
            std::vector<std::array<float, 3>> pts;
            int         counted = 0, off = 0;
            std::string names, offNames;
            for (auto& piece : pc) {
                PpbBreast::SkinMesh::WornOnBody ob;
                PpbBreast::SkinMesh::ReadWornOnBody(piece.d3.get(), c0, 0.5f * std::sqrt(d2), ob);
                off += ob.offBody;
                if (!ob.offBodyNames.empty()) offNames += (offNames.empty() ? "" : ", ") + ob.offBodyNames;
                for (auto& sh : ob.worn.shapes) {
                    ++counted;
                    if (counted <= 8)
                        names += fmt::format("{}'{}' {} v ({} near her trunk)", names.empty() ? "" : ", ", sh.name, sh.verts, sh.pts.size());
                    for (const auto& q : sh.pts)
                        if (q[0] >= lo[0] && q[0] <= hi[0] && q[1] >= lo[1] && q[1] <= hi[1] && q[2] >= lo[2] && q[2] <= hi[2]) pts.push_back(q);
                }
            }
            PpbBreast::SkinMesh::RetireWornPieces(pc);
            if (counted > 8) names += fmt::format(" (+ {} more)", counted - 8);
            std::vector<WcCoreFit::WornHit> hit;
            WcCoreFit::WornCount(caps, pts, reach, hit);
            for (size_t i = 0; i < caps.size(); ++i) {
                const auto& c = caps[i];
                if (!c.target || c.body < 0 || c.body >= kAll || c.cap < 0 || c.cap >= WcCoreFit::kMaxFit) continue;
                w.hit[c.body][c.cap] = hit[i];
                if (w.level >= 2 && hit[i].n > 0 && (c.body != kNeck || w.level >= 3))
                    w.r[c.body][c.cap] = p.geo.body[c.body].caps[static_cast<size_t>(c.cap)].r + hit[i].most * w.scale[c.body];
            }
            w.counted = fmt::format("read: {}{}", names.empty() ? std::string("no shape near her trunk") : names,
                                    off ? fmt::format(" | left out, a bone that is not her body's (cloth / hair physics, a body copy): {} shape(s) - {}", off, offNames)
                                        : std::string());
            w.fitted  = true;
            w.us      = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        }

        struct WornKept {
            std::shared_ptr<const WornDecode> dec;
            bool                              hasAns{ false };
            std::vector<WcCoreFit::WornCap>   caps;
            float                             reach{ 0.f };
            WornAnswer                        ans;

            bool                              level4{ false };
            int                               skinMode{ 0 };
            float                             sinkW{ 0.f };
            int                               f6{ 0 };
            float                             grooveU{ 0.f };
            int                               plate{ 1 };
            std::vector<WcCoreFit::WornCap>   limbCaps;
            int                               fwd{ 0 };

            float                             topDrop{ 0.f };
            int                               stepRule{ 0 };
            int                               capOwn{ 0 };
            float                             growShare{ 1.f };
            int                               rigUnder{ 0 }, beltBand{ 0 };
            float                             beltBandU{ 0.f };
            std::uint32_t                     hug{ 0 };
            WornButtJob                       butt;

        };
        std::unordered_map<RE::FormID, WornKept> g_wornKept;

        std::unordered_map<RE::FormID, std::array<std::string, 2>> g_buttDressSaid;

        constexpr float kWornKeepPadU = 4.f;

        struct WornStats {
            std::uint64_t fits{ 0 }, sync{ 0 }, posted{ 0 }, postedBirth{ 0 }, applied{ 0 }, appliedBirth{ 0 }, failed{ 0 };
            std::uint64_t dropArrive{ 0 }, dropStale{ 0 }, answers{ 0 }, ptsRead{ 0 }, ptsReused{ 0 }, ansReused{ 0 }, ageSum{ 0 }, ageMax{ 0 };
            double        snapUs{ 0.0 }, snapMax{ 0.0 }, mathFrameUs{ 0.0 }, workerUs{ 0.0 }, workerMax{ 0.0 }, savedUs{ 0.0 };
            std::uint64_t rebuiltAsync{ 0 };
            bool          Any() const { return fits || answers || dropArrive || dropStale; }
        };
        WornStats g_ws;
        bool      g_fwSaid = false;

        std::uint8_t WornKindOf(int a_k, const char* a_kind) {
            if (a_k == kNeck) return WcCoreFit::kWkNeck;
            if (!a_kind) return WcCoreFit::kWkOther;
            static constexpr struct { const char* name; std::uint8_t kind; } kMap[] = {
                { "rib cage", WcCoreFit::kWkRib }, { "shoulder girdle", WcCoreFit::kWkGirdle }, { "bust R", WcCoreFit::kWkBustR }, { "bust L", WcCoreFit::kWkBustL },
                { WcCoreFit::kSternumKind, WcCoreFit::kWkSternum }, { "middle spine", WcCoreFit::kWkMiddle }, { "lower spine", WcCoreFit::kWkLower },
            };
            for (const auto& e : kMap)
                if (std::strcmp(a_kind, e.name) == 0) return e.kind;
            return WcCoreFit::kWkOther;
        }

        bool WornCapsB26(Prep& p, Geometry& a_geo, WornJob& a_j) {
            WornNote& w = a_geo.worn;
            float     lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
            for (int k = 0; k < kAll; ++k) {
                if (k == kNeck && !a_geo.neck) continue;
                const RE::NiAVObject* node = p.ride[k].get();
                const float           s    = node ? node->world.scale : 0.f;
                if (!(s > 0.01f) || !std::isfinite(s)) {
                    w.why = fmt::format("her '{}' has no usable scale", kDef[k].node);
                    return false;
                }
                w.scale[k]     = s;
                a_j.scale[k]   = s;
                const auto& cs = a_geo.body[k].caps;
                for (size_t i = 0; i < cs.size() && i < static_cast<size_t>(WcCoreFit::kMaxFit); ++i) {
                    WcCoreFit::WornCap c;
                    WcCoreFit::BodyToBind(k, p.off[k].R, p.off[k].P, s, cs[i].a, c.a);
                    WcCoreFit::BodyToBind(k, p.off[k].R, p.off[k].P, s, cs[i].b, c.b);
                    c.r      = cs[i].r / s;
                    c.body   = k;
                    c.cap    = static_cast<int>(i);
                    c.target = a_geo.data ? a_geo.dataTarget[k][i] : WcCoreFit::IsWornTarget(k);

                    if (c.target && w.hug &&
                        (V7Rule::HugCoversCore(w.hug, k == kNeck ? 3 : static_cast<int>(kDef[k].region), k == kNeck ? 7 : static_cast<int>(kDef[k].slot)) ||
                         ((w.hug & V7Rule::kHugHips) && a_geo.data && a_geo.dataShare[k][i])))
                        c.target = false;

                    if (c.target && a_geo.data && i < 32u && ((a_geo.hugCap[k] >> i) & 1u)) c.target = false;
                    if (c.target)
                        for (int j = 0; j < 3; ++j) {
                            lo[j] = (std::min)(lo[j], (std::min)(c.a[j], c.b[j]) - c.r);
                            hi[j] = (std::max)(hi[j], (std::max)(c.a[j], c.b[j]) + c.r);
                        }
                    if (w.level >= 4) c.kind = a_geo.data ? a_geo.dataKind[k][i] : WornKindOf(k, cs[i].kind);
                    if (c.target && a_geo.data && a_geo.dataShare[k][i]) c.share = 1;

                    if (!c.target && kDef[k].slot == 11) c.own = WcCoreFit::kWorPelvis;
                    a_j.baseR[k][i] = cs[i].r;
                    a_j.caps.push_back(c);
                    a_j.capRole.push_back(a_geo.data ? cs[i].kind : nullptr);
                }
                if (k == 1 && a_geo.data && a_geo.bustSide && a_geo.bustN > 0) {

                    const int n1 = static_cast<int>(cs.size());
                    for (int j = 0; j < a_geo.bustN; ++j) {
                        const int ci = n1 + j;
                        a_geo.bustCap[j] = ci < WcCoreFit::kMaxFit ? ci : -1;
                        if (a_geo.bustCap[j] < 0) continue;
                        WcCoreFit::WornCap c;
                        WcCoreFit::BodyToBind(1, p.off[1].R, p.off[1].P, s, a_geo.bustA[j], c.a);
                        WcCoreFit::BodyToBind(1, p.off[1].R, p.off[1].P, s, a_geo.bustB[j], c.b);
                        c.r      = a_geo.bustR[j] / s;
                        c.body   = 1;
                        c.cap    = ci;
                        c.target = !((a_geo.hugBust >> j) & 1u);
                        for (int q = 0; q < 3; ++q) {
                            lo[q] = (std::min)(lo[q], (std::min)(c.a[q], c.b[q]) - c.r);
                            hi[q] = (std::max)(hi[q], (std::max)(c.a[q], c.b[q]) + c.r);
                        }
                        if (w.level >= 4) c.kind = a_geo.bustSideOf[j] == 'L' ? WcCoreFit::kWkBustL : WcCoreFit::kWkBustR;
                        a_j.baseR[1][ci] = a_geo.bustR[j];
                        a_j.caps.push_back(c);
                        a_j.capRole.push_back(nullptr);
                    }
                } else if (k == 1 && a_geo.wearer) {
                    const auto& h = a_geo.body[1].her;
                    for (int ch : { a_geo.bustCh[0], a_geo.bustCh[1] }) {
                        if (ch < 0 || ch >= h.n || !h.ok[ch]) continue;
                        WcCoreFit::WornCap c;
                        WcCoreFit::BodyToBind(1, p.off[1].R, p.off[1].P, s, h.a[ch], c.a);
                        WcCoreFit::BodyToBind(1, p.off[1].R, p.off[1].P, s, h.b[ch], c.b);
                        c.r    = h.r[ch] / s;
                        c.body = -2;
                        a_j.caps.push_back(c);
                        a_j.capRole.push_back(nullptr);
                    }
                }
            }
            for (size_t li = 0; li < std::size(WcCoreFit::kWornLimb); ++li) {
                const auto&        l = WcCoreFit::kWornLimb[li];
                WcCoreFit::WornCap c;
                std::memcpy(c.a, l.a, sizeof c.a);
                std::memcpy(c.b, l.b, sizeof c.b);
                c.r    = l.r;
                c.body = -1;
                if (li >= 4) c.own = WcCoreFit::kWorThighStandIn;
                a_j.caps.push_back(c);
                a_j.capRole.push_back(nullptr);
            }
            if (!(hi[0] > lo[0])) {
                w.why = "she carries no chest capsule to fit";
                return false;
            }
            a_j.bustRows = a_geo.data && a_geo.bustMode >= 1 && a_geo.bustN > 0;
            a_j.bustMode = a_geo.bustMode;
            const float reach = w.reach;
            float       d2    = 0.f;
            for (int j = 0; j < 3; ++j) {
                lo[j] -= reach;
                hi[j] += reach;
                a_j.c0[j] = 0.5f * (lo[j] + hi[j]);
                d2 += (hi[j] - lo[j]) * (hi[j] - lo[j]);
            }
            a_j.r = 0.5f * std::sqrt(d2);
            std::memcpy(a_j.lo, lo, sizeof lo);
            std::memcpy(a_j.hi, hi, sizeof hi);
            a_j.reach = reach;
            a_j.level = w.level;
            if (w.level >= 4) {

                a_j.wearer   = a_geo.wearer && !(a_geo.data && a_geo.bustSide && a_geo.bustN > 0);
                a_j.male     = p.male;
                a_j.skinMode = w.skinMode;
                a_j.sinkW    = w.sinkW;
                a_j.f6       = w.f6;
                a_j.grooveU  = w.grooveU;
                a_j.plate    = w.plate;
                a_j.fwd      = w.fwd;
                a_j.mixShare = w.mixShare;
                a_j.shapeXf  = w.shapeXf;
                a_j.topDrop  = w.topDrop;
                a_j.stepRule = w.stepRule;
                a_j.capOwn   = w.capOwn;
                a_j.growShare = w.growShare;
                a_j.rigUnder  = w.rigUnder;
                a_j.beltBand  = w.beltBand;
                a_j.beltBandU = w.beltBandU;
                a_j.hug       = w.hug;
                for (int k = 0; k < kAll; ++k) {
                    std::memcpy(a_j.offR[k], p.off[k].R, sizeof a_j.offR[k]);
                    std::memcpy(a_j.offP[k], p.off[k].P, sizeof a_j.offP[k]);
                }

                if (a_geo.data && ((a_geo.buttVer >> 30) & 1u) != 0u && a_geo.buttHull && a_geo.buttBody >= 0 && a_geo.buttBody < kAll &&
                    (a_geo.buttCi[0] >= 0 || a_geo.buttCi[1] >= 0)) {
                    WornButtJob& b = a_j.butt;
                    b.on           = 1;
                    b.dressOutU    = a_geo.buttDressOutU;
                    b.fitOutU      = a_geo.buttOutU;
                    b.body         = a_geo.buttBody;
                    b.bodyScale    = a_geo.scale;
                    b.hullVer      = a_geo.buttHullVer;
                    for (int s2 = 0; s2 < 2; ++s2) {
                        b.ci[s2] = a_geo.buttCi[s2];
                        std::memcpy(b.row[s2], a_geo.buttRow[s2], sizeof b.row[s2]);
                        std::memcpy(b.skin[s2], a_geo.buttSkin[s2], sizeof b.skin[s2]);
                        std::memcpy(b.k[s2], a_geo.buttK[s2], sizeof b.k[s2]);
                    }
                    a_j.buttHull = a_geo.buttHull;
                }
            }
            return true;
        }

        __declspec(noinline) std::string ForwardReceipt(const WornJob& a_j, const WcCoreFit::WornMade& m) {
            if (m.ft.empty() && m.shellFt.empty()) return {};
            const float sc = a_j.scale[1];
            std::string t  = fmt::format(" | forward (wcWornForward {} = {}; game u, + = proud of her armour):", a_j.fwd,
                                         a_j.fwd >= 1 ? "each chest capsule MOVED by her armour's measured forward offset + THICKENED to its measured "
                                                        "thickness, never below skin size; no ratio"
                                                      : "B53's growth ships; the measure is printed, not applied");
            std::string fell;
            int         nT = 0;
            auto        g4 = [](const float a_g[4], float a_s) { return fmt::format("{:+.2f}/{:+.2f}/{:+.2f}/{:+.2f}", a_g[0] * a_s, a_g[1] * a_s, a_g[2] * a_s, a_g[3] * a_s); };
            for (const auto& c : a_j.caps) {
                if (m.ft.empty() || c.body < 1 || c.body > 3 || c.cap < 0 || c.cap >= WcCoreFit::kMaxFit) continue;
                const WcCoreFit::WornFtNote& f  = m.ft[WcCoreFit::WornFtAt(c.body, c.cap)];
                const float                  st = a_j.scale[c.body];
                if (!f.tried) continue;
                const bool  row = c.kind == WcCoreFit::kWkBustR || c.kind == WcCoreFit::kWkBustL;
                const char* kn  = WcCoreFit::kWornKindName[c.kind < 9 ? c.kind : 0];
                auto rule = [&](int a_r) {
                    if (f.walked[a_r]) return std::string("walked past the reach - kept as captured");
                    if (!f.placed[a_r]) return std::string("not a number");
                    float d[3];
                    for (int q = 0; q < 3; ++q) d[q] = 0.5f * (f.a[a_r][q] + f.b[a_r][q]) - 0.5f * (c.a[q] + c.b[q]);
                    return fmt::format("move {:.2f} u (fwd {:+.2f} up {:+.2f} side {:+.2f}), r {:.2f} -> {:.2f} ({:+.2f})",
                                       std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) * st, d[1] * st, d[2] * st, d[0] * st, f.r0 * st, f.r[a_r] * st,
                                       (f.r[a_r] - f.r0) * st);
                };
                t += fmt::format("{} {} {} #{}: NEW {} | rule 0 {} | gap to her armour p10/p50/p90/max NEW {} vs rule 0 {}", nT ? " ;" : "", kDef[c.body].label, kn,
                                 c.cap, rule(1), rule(0), g4(f.gA[1], st), g4(f.gA[0], st));
                if (row) t += fmt::format(" vs B53 x{:.3f} (r {:.2f}) {}", f.f53, f.r0 * f.f53 * st, g4(f.gA[2], st));
                t += fmt::format(" | her bare skin p10 NEW {:+.2f} vs rule 0 {:+.2f}", f.gB[1][0] * st, f.gB[0][0] * st);
                if (row) t += fmt::format(" vs B53 {:+.2f}", f.gB[2][0] * st);
                t += fmt::format(" ({} armour + {} bare cells)", f.nArm, f.nBare);
                if (f.nFront > 0)
                    t += fmt::format(" | front sector (the shell's) p50/p90/max NEW {:+.2f}/{:+.2f}/{:+.2f} vs rule 0 {:+.2f}/{:+.2f}/{:+.2f} ({} cells)", f.gF[1][0] * st,
                                     f.gF[1][1] * st, f.gF[1][2] * st, f.gF[0][0] * st, f.gF[0][1] * st, f.gF[0][2] * st, f.nFront);
                if (f.why != 0)
                    fell += fmt::format("{}{} #{} (its measure is not a number: today's rule stands{})", fell.empty() ? "" : ", ", kn, c.cap,
                                        row ? ", its breast takes B53's factor" : "");
                ++nT;
            }
            if (!nT) t += " no Spine2 / Spine1 / Spine0 target measured";
            const size_t ns = (std::min)(m.shellFt.size(), m.shell.size());
            if (ns > 0) {
                t += " | shell:";
                for (size_t i = 0; i < ns; ++i) {
                    const WcCoreFit::WornShellFt& sf = m.shellFt[i];
                    const WcCoreFit::WornMadeCap& s  = m.shell[i];
                    const bool                    ch = static_cast<int>(i) < m.chainN;
                    const int                     no = ch ? static_cast<int>(i) + 1 : static_cast<int>(i) - m.chainN + 1;
                    t += fmt::format("{} {} {} (bind z {:.1f}..{:.1f}, r {:.2f})", i ? " ;" : "", ch ? "chain" : "plate", no, (std::min)(s.a[2], s.b[2]),
                                     (std::max)(s.a[2], s.b[2]), s.r * sc);
                    if (ch) t += fmt::format(": lean {:+.2f} (bulge {:+.2f}), lift {:+.2f},", sf.lean, sf.bulge * sc, sf.lift * sc);
                    const std::string g0 = fmt::format("{:+.2f}/{:+.2f}/{:+.2f}", sf.g0[0] * sc, sf.g0[1] * sc, sf.g0[2] * sc);
                    if (sf.why == 0 && sf.n == 0) t += " not measured (no wide map of what she wears)";
                    else if (sf.why == 1) t += " no wide-map cell where it is the frontmost collider - not moved";
                    else if (sf.why == 2) t += fmt::format(" over its {} frontmost cells gap p50/p90/max {} - its minimum at the grid's end (+-{:.2f}) - not moved", sf.n, g0, a_j.reach * sc);
                    else if (sf.why == 3) t += fmt::format(" over its {} frontmost cells: not a number - not moved", sf.n);
                    else
                        t += fmt::format(" over its {} frontmost cells gap p50/p90/max {} -> move {:+.2f} {} -> {:+.2f}/{:+.2f}/{:+.2f}", sf.n, g0, sf.dy * sc,
                                         sf.applied ? "APPLIED" : "(measured, not applied)", sf.g1[0] * sc, sf.g1[1] * sc, sf.g1[2] * sc);
                    if (sf.why != 0) fell += fmt::format("{}{} {} (why {})", fell.empty() ? "" : ", ", ch ? "chain" : "plate", no, sf.why);
                }
            }
            t += fmt::format(" | fell back: {}", fell.empty() ? std::string("none") : fell);
            return t;
        }

        template <class F>
        std::string WornEndReceipt(const WcCoreFit::WornMadeNote& a_nt, float a_sc, const char* a_nameA, const char* a_nameB, F a_shape) {
            std::string t;
            for (int e = 0; e < 2; ++e) {
                const float ext = e ? a_nt.extB : a_nt.extA;
                if (!(ext > 0.5f)) continue;
                const WornDecShape* s  = a_shape(a_nt.capTop[e]);
                const std::string   pc = !s ? std::string("none")
                                            : fmt::format("'{}' {} ({}{:08X})", s->name, a_nt.capTopN[e], s->pieceName.empty() ? std::string() : "'" + s->pieceName + "' ",
                                                          s->piece);
                t += fmt::format(" [{} end +{:.2f} u: its cap owns {} armour point(s), cells {} fitted / {} armour, top piece {}, smallest step gain {}]",
                                 e ? a_nameB : a_nameA, ext * a_sc, a_nt.capPts[e], a_nt.capExp[e], a_nt.capArm[e], pc,
                                 a_nt.capGain[e] < 0.0 ? std::string("none") : fmt::format("{:.1e}", a_nt.capGain[e]));
            }
            if (a_nt.ownDropped > 0) t += fmt::format(" [wcWornCapOwn 1: {} end-cap point(s) dropped]", a_nt.ownDropped);
            return t;
        }

        __declspec(noinline) std::string ButtDressReceipt(const WornJob& a_j, const WornAnswer& a_a) {
            std::string seg = fmt::format(" | butt rows ON HER ARMOUR (wcButtDress 1, out {:.2f} u, joins past {:.2f} u):", a_j.butt.dressOutU, a_j.butt.fitOutU);
            for (int side = 0; side < 2; ++side) {
                const auto& nt = a_a.buttDress[side];
                const char  sd = side ? 'L' : 'R';
                if (!nt.tried) {
                    seg += fmt::format(" {} not dressed (no fitted skin row)", sd);
                    continue;
                }
                const std::string left = (nt.virtLeft || nt.skinLeft)
                                           ? fmt::format("; left out: {}{}{}", nt.virtNames.empty() ? std::string() : nt.virtNames + " (an SMP collision body: not armour)",
                                                         nt.virtLeft && nt.skinLeft ? ", " : "",
                                                         nt.skinLeft ? fmt::format("{} point(s) on skin copies", nt.skinLeft) : std::string())
                                           : std::string();
                std::string line;
                if (nt.made) {
                    line = fmt::format("BUTTDRESS {:08X} '{}' {}: ON HER ARMOUR (wcButtDress 1, out {:.2f} u) - {} of {} armour point(s) within {:.0f} u of her butt row stand "
                                       "more than {:.2f} u outside her skin outline ({}{}) | skin fit r {:.2f} -> dressed r {:.2f} bind (x{:.3f} of the data row), moved "
                                       "({:+.2f} {:+.2f} {:+.2f}) u, turned {:+.1f} / {:+.1f} deg | outside her dressed outline: skin fit {:+.2f} -> dressed {:+.2f} u bind | "
                                       "her dressed back within 0.5 u: skin fit {:.0f} % -> dressed {:.0f} % | game r {:.2f} -> {:.2f} u ({:+.2f}) | dressed outline {} slabs, "
                                       "{} samples | {} evals",
                                       a_j.buttId, a_j.buttName, sd, a_j.butt.dressOutU, nt.added, nt.window, BodyDiskCore::kButtDressWinU, a_j.butt.fitOutU, nt.shapes,
                                       left, nt.rSkin, nt.r, nt.s, nt.t[0], nt.t[1], nt.t[2], nt.pitch, nt.yaw, nt.outSkin, nt.outFit, nt.contactSkin, nt.contactFit,
                                       nt.rGameSkin, nt.rGame, nt.rGame - nt.rGameSkin, nt.slabs, nt.samples, nt.evals);
                    seg += fmt::format(" {} r {:.2f} -> {:.2f} u ({} armour point(s))", sd, nt.rGameSkin, nt.rGame, nt.added);
                } else if (nt.added == 0) {
                    line = fmt::format("BUTTDRESS {:08X} '{}' {}: SKIN SIZE - nothing she wears stands more than {:.2f} u outside her skin outline within {:.0f} u of her butt "
                                       "row ({} armour point(s) there, {} outside her skin at all{}) - her skin fit stands (r {:.2f} u)",
                                       a_j.buttId, a_j.buttName, sd, a_j.butt.fitOutU, BodyDiskCore::kButtDressWinU, nt.window, nt.outside, left, nt.rGameSkin);
                    seg += fmt::format(" {} skin size ({} point(s) near, none out)", sd, nt.window);
                } else {
                    line = fmt::format("BUTTDRESS {:08X} '{}' {}: NOT fitted ({}) - {} of {} armour point(s) within {:.0f} u stand more than {:.2f} u outside her skin outline "
                                       "({}{}) - her skin fit stands (r {:.2f} u)",
                                       a_j.buttId, a_j.buttName, sd, nt.why ? nt.why : "?", nt.added, nt.window, BodyDiskCore::kButtDressWinU, a_j.butt.fitOutU, nt.shapes,
                                       left, nt.rGameSkin);
                    seg += fmt::format(" {} NOT fitted ({})", sd, nt.why ? nt.why : "?");
                }
                auto& said = g_buttDressSaid[a_j.buttId][static_cast<std::size_t>(side)];
                if (said != line) {
                    said = line;
                    logger::info("{} | {:.0f} us in the armour fit's maths", line, nt.us);
                }
            }
            return seg;
        }
        void WornFill4(WornNote& w, const WornJob& a_j, const WornAnswer& a_a) {
            if ((a_j.rigUnder || a_j.beltBand) && a_j.a2Id)
                logger::info("WCWORN A2 {:08X} '{}': Havok rig cloth read: {} point(s) from {} shape(s) | rule 1 (wcWornRigUnder {}): {} of {} armour point(s) left "
                             "out - rig cloth between her skin and them | rule 2 (wcWornBeltBand {}, {:.1f} u): {} thin band piece(s) left out{}",
                             a_j.a2Id, a_j.a2Name, a_a.rigPts, a_a.rigShapes, a_j.rigUnder, a_a.rigDrop, a_a.rigOf, a_j.beltBand, a_j.beltBandU, a_a.beltDrop,
                             a_a.beltNames.empty() ? std::string() : " - " + a_a.beltNames);
            const WcCoreFit::WornMade& m = a_a.made;
            auto finite = [](const WcCoreFit::WornMadeCap& c) {
                bool ok = std::isfinite(c.r) && c.r > 0.f;
                for (int i = 0; i < 3; ++i) ok = ok && std::isfinite(c.a[i]) && std::isfinite(c.b[i]);
                return ok;
            };
            for (int k = 0; k < kAll; ++k)
                for (int i = 0; i < WcCoreFit::kMaxFit; ++i) {
                    WcCoreFit::WornMadeCap& o = w.made[k][i];
                    o                         = WcCoreFit::WornMadeCap{};
                    const WcCoreFit::WornMadeCap& c = m.cap[k][i];
                    if (!c.valid || k == kNeck) continue;
                    WcCoreFit::BindToBody(k, a_j.offR[k], a_j.offP[k], a_j.scale[k], c.a, o.a);
                    WcCoreFit::BindToBody(k, a_j.offR[k], a_j.offP[k], a_j.scale[k], c.b, o.b);
                    o.r     = c.r * a_j.scale[k];
                    o.valid = finite(o);
                }

            std::string bustGrow;
            if (a_j.bustRows) {
                for (int side = 0; side < 2; ++side) {
                    const std::uint8_t want = side ? WcCoreFit::kWkBustL : WcCoreFit::kWkBustR;
                    bool  fellBack = false;
                    float f53 = 1.f;
                    if (a_j.fwd >= 1 && !m.ft.empty()) {
                        int nMeas = 0;
                        for (const auto& c : a_j.caps) {
                            if (c.body != 1 || !c.target || c.cap < 0 || c.cap >= WcCoreFit::kMaxFit || c.kind != want) continue;
                            const WcCoreFit::WornFtNote& fn = m.ft[WcCoreFit::WornFtAt(1, c.cap)];
                            if (fn.tried && fn.why != 0) fellBack = true;
                            if (fn.tried) f53 = (std::max)(f53, fn.f53);
                            ++nMeas;
                        }
                        if (!fellBack) {
                            if (nMeas) bustGrow += fmt::format("{}{} MOVED + THICKENED by the measure ({} row(s))", bustGrow.empty() ? "" : ", ", side ? "L" : "R", nMeas);
                            continue;
                        }
                    }
                    float f = 1.f, ctr[3]{};
                    int   nRows = 0;
                    for (const auto& c : a_j.caps) {
                        if (c.body != 1 || !c.target || c.cap < 0 || c.cap >= WcCoreFit::kMaxFit || c.kind != want) continue;
                        const WcCoreFit::WornMadeNote& nt = m.note[1][c.cap];
                        if (nt.placed && !nt.walked && nt.r0 > 0.f && m.cap[1][c.cap].valid && std::isfinite(nt.r)) f = (std::max)(f, nt.r / nt.r0);
                        for (int q = 0; q < 3; ++q) ctr[q] += 0.5f * (c.a[q] + c.b[q]);
                        ++nRows;
                    }
                    if (!nRows) continue;
                    if (fellBack) f = f53;
                    for (float& v : ctr) v /= static_cast<float>(nRows);
                    for (const auto& c : a_j.caps) {
                        if (c.body != 1 || !c.target || c.cap < 0 || c.cap >= WcCoreFit::kMaxFit || c.kind != want) continue;
                        WcCoreFit::WornMadeCap& o = w.made[1][c.cap];
                        o = WcCoreFit::WornMadeCap{};
                        if (!(f > 1.0001f)) continue;
                        float ga[3], gb[3];
                        for (int q = 0; q < 3; ++q) {
                            ga[q] = ctr[q] + (c.a[q] - ctr[q]) * f;
                            gb[q] = ctr[q] + (c.b[q] - ctr[q]) * f;
                        }
                        WcCoreFit::BindToBody(1, a_j.offR[1], a_j.offP[1], a_j.scale[1], ga, o.a);
                        WcCoreFit::BindToBody(1, a_j.offR[1], a_j.offP[1], a_j.scale[1], gb, o.b);
                        o.r     = c.r * f * a_j.scale[1];
                        o.valid = finite(o);
                    }
                    bustGrow += fmt::format("{}{} x{:.3f} ({} row(s){})", bustGrow.empty() ? "" : ", ", side ? "L" : "R", f, nRows,
                                            fellBack ? "; B53's factor - a row's measure was not a number" : (a_j.fwd >= 1 ? "; forward: NOT measured - B53's growth stands" : ""));
                }
            }
            w.shell.clear();
            for (const auto& c : m.shell) {
                if (!c.valid) continue;
                WcCoreFit::WornMadeCap o;
                WcCoreFit::BindToBody(1, a_j.offR[1], a_j.offP[1], a_j.scale[1], c.a, o.a);
                WcCoreFit::BindToBody(1, a_j.offR[1], a_j.offP[1], a_j.scale[1], c.b, o.b);
                o.r     = c.r * a_j.scale[1];
                o.valid = finite(o);
                if (o.valid) w.shell.push_back(o);
            }

            const auto& sh   = a_j.dec->shapes;
            auto        name = [&sh](int s) { return s >= 0 && s < static_cast<int>(sh.size()) ? sh[static_cast<size_t>(s)].name : std::string("?"); };
            std::string t;
            for (const auto& c : a_j.caps) {
                if (c.body < 0 || c.body >= kAll || c.cap < 0 || c.cap >= WcCoreFit::kMaxFit) continue;
                const WcCoreFit::WornMadeNote& nt = m.note[c.body][c.cap];
                if (!nt.tried) continue;
                const float sc = a_j.scale[c.body];
                const char* kn = WcCoreFit::kWornKindName[c.kind < 9 ? c.kind : 0];

                const std::size_t ci   = static_cast<std::size_t>(&c - a_j.caps.data());
                const char*       role = ci < a_j.capRole.size() ? a_j.capRole[ci] : nullptr;
                const std::string rl   = role && *role ? fmt::format(" {}", role) : std::string();
                if (nt.walked) {
                    t += fmt::format(" | {} {}{}: AS CAPTURED, r {:.2f} u - the placement walked {:.2f} u off her captured axis, past the reach {:.2f} u (it would "
                                     "have made r {:.2f} u) - kept as captured (R-a)",
                                     kDef[c.body].label, kn, rl, nt.r0 * sc, std::hypot(nt.shift1, nt.shift2) * sc, a_j.reach * sc, nt.walkR * sc);
                    continue;
                }
                if (!nt.placed || !w.made[c.body][c.cap].valid) {
                    t += fmt::format(" | {} {}{}: AS CAPTURED, r {:.2f} u - {} exposed cell(s), none covered by what she wears", kDef[c.body].label, kn, rl, nt.r0 * sc,
                                     nt.exposed);
                    continue;
                }
                std::string top;
                for (int q = 0; q < 3; ++q)
                    if (nt.top[q] >= 0) top += fmt::format("{}{} {}", top.empty() ? "" : ", ", name(nt.top[q]), nt.topN[q]);

                const bool  gird = c.kind == WcCoreFit::kWkGirdle;
                const float dx = std::abs(c.a[0] - c.b[0]), dy = std::abs(c.a[1] - c.b[1]), dz = std::abs(c.a[2] - c.b[2]);
                const int   ax   = gird ? -1 : (dz >= dx && dz >= dy) ? 2 : dx >= dy ? 0 : 1;
                const bool  aHi  = gird ? std::abs(c.a[0]) <= std::abs(c.b[0]) : c.a[ax < 0 ? 2 : ax] >= c.b[ax < 0 ? 2 : ax];
                const char* hiN  = gird ? "neck" : ax == 2 ? "top" : ax == 0 ? "right" : "front";
                const char* loN  = gird ? "shoulder" : ax == 2 ? "bottom" : ax == 0 ? "left" : "back";
                const char* nA   = aHi ? hiN : loN;
                const char* nB   = aHi ? loN : hiN;
                t += fmt::format(" | {} {}{}: {} cells (armour {}: {}; bare {}) | stand p50 / p90 {:.2f} / {:.2f} u | made r {:.2f} -> {:.2f} u, moved {:.2f} u, ends "
                                 "{} +{:.2f} / {} +{:.2f} u | float / sink p10 / p50 / p90 {:+.2f} / {:+.2f} / {:+.2f} u",
                                 kDef[c.body].label, kn, rl, nt.exposed, nt.armour, top, nt.bare, nt.stand50 * sc, nt.stand90 * sc, nt.r0 * sc, nt.r * sc,
                                 std::hypot(nt.shift1, nt.shift2) * sc, nA, nt.extA * sc, nB, nt.extB * sc, nt.fs10 * sc, nt.fs50 * sc, nt.fs90 * sc);

                if (nt.shareRow)
                    t += nt.share < 1.f
                             ? fmt::format(" [growth share {:.2f} (wcWornGrowShare): the fit found r {:.2f} -> {:.2f} u, moved {:.2f} u, ends {} +{:.2f} / {} +{:.2f} u; "
                                           "made = captured + {:.2f} x that]", nt.share, nt.r0 * sc, nt.fullR * sc, std::hypot(nt.fullSh1, nt.fullSh2) * sc, nA,
                                           nt.fullExtA * sc, nB, nt.fullExtB * sc, nt.share)
                             : fmt::format(" [growth share {:.2f} (wcWornGrowShare): the whole growth]", nt.share);
                t += WornEndReceipt(nt, sc, nA, nB, [&sh](int a_s) { return a_s >= 0 && a_s < static_cast<int>(sh.size()) ? &sh[static_cast<size_t>(a_s)] : nullptr; });
            }
            static const char* const kShellWhy[6] = { "", "a man (no front shell in nov5e)", "no bust capsule", "no shoulder girdle",
                                                      "her centre column has under 4 bands", "an OPEN cleavage" };
            static const char* const kPlateWhy[6] = { "", "a wearer (her breast's own World Collider covers there)", "no apex", "under 6 map cells above the apex",
                                                      "no gain over the rest of the collider", "no plate (wcWornPlate 0)" };
            if (m.shellWhy == 5)
                t += m.f6Groove > 0.f ? fmt::format(" | shell: none - a groove {:.2f} bind deep, over wcWornGrooveU {:.2f} (his F6): no sternum chain, no plate - "
                                                    "the rib cage and girdle keep the front", -m.bridge, m.f6Groove)
                                      : fmt::format(" | shell: none - {} - her centre and her cups are not one piece ({} of {} bands; his F6): no sternum chain, "
                                                    "no plate - the rib cage and girdle keep the front", kShellWhy[5], m.f6Same, m.f6Bands);
            else if (m.shellWhy > 0 && m.shellWhy < 6)
                t += fmt::format(" | shell: none - {}", kShellWhy[m.shellWhy]);
            else {
                t += fmt::format(" | shell (bind u; x{:.2f} in game): chain front {:.2f} -> {:.2f} -> {:.2f} ({} capsule(s), apex z {:.1f}{})", a_j.scale[1], m.chainY0,
                                 m.chainApexY, m.chainY1, m.chainN, m.apexZ,
                                 !m.bridgeOk ? std::string() : m.bridge >= 0.f ? fmt::format(", bridged +{:.2f}", m.bridge) : fmt::format(", dip {:.2f}", -m.bridge));
                if (m.topDropped)
                    t += fmt::format(", its TOP DROPPED {:.2f} (wcWornChainTopDropU) from bind z {:.2f} to {:.2f}: its end ball's top {:.2f} -> {:.2f} (game x{:.2f})",
                                     m.topDrop, m.chainTopZ0, m.chainTopZ, m.topBall0, m.topBall, a_j.scale[1]);
                else if (m.topDrop > 0.f)
                    t += fmt::format(", its top NOT dropped (wcWornChainTopDropU {:.2f}: no upper chain capsule)", m.topDrop);
                if (m.f6Bands > 0) t += fmt::format(", one piece across centre + cups in {} of {} bands", m.f6Same, m.f6Bands);
                auto fr = [](float a_v) { return a_v > -1e29f ? fmt::format("{:.2f}", a_v) : std::string("-"); };
                t += m.plateWhy == 0 && m.plateLevel == 2
                         ? fmt::format(" ; plate (wcWornPlate 2): r {:.2f} half {:.2f} bend {:.2f} ({} capsule(s)) at z {:.2f}, front at x 0 / +-6 / +-10: {} / {} / "
                                       "{}, float p50 / p90 {:+.2f} / {:+.2f} over its {} cell(s)", m.plateR, m.plateH, m.plateBend, m.plateCaps, m.plateZc,
                                       fr(m.plateFront[0]), fr(m.plateFront[1]), fr(m.plateFront[2]), m.plateF50, m.plateF90, m.plateN)
                     : m.plateWhy == 0 ? fmt::format(" ; plate r {:.2f} half {:.2f} at z {:.2f}", m.plateR, m.plateH, m.plateZc)
                                       : fmt::format(" ; plate: none - {}", kPlateWhy[m.plateWhy > 0 && m.plateWhy < 6 ? m.plateWhy : 0]);
            }
            if (m.a1Ok) {
                static const char* const kZx[4] = { "centre", "cups", "outer", "side" };
                static const char* const kZz[3] = { "below", "apex..z1", "above" };
                auto kindOf = [](int a_k) { return a_k == 9 ? "chain" : a_k == 10 ? "plate" : a_k == 11 ? "breast WC" : WcCoreFit::kWornKindName[(a_k >= 0 && a_k < 9) ? a_k : 0]; };
                auto piece  = [&name](int a_s) { return a_s < 0 ? std::string("none") : name(a_s); };
                t += fmt::format(" | front (A1, bind u; + = collider proud of the outermost piece{}):", m.a1NoApex ? "; no apex: the zones split at z0" : "");
                for (int zx = 0; zx < 4; ++zx)
                    for (int zz = 0; zz < 3; ++zz) {
                        const int i = zx * 3 + zz;
                        if (!m.a1N[i]) continue;
                        t += fmt::format(" {} {} {:+.2f}/{:+.2f}/{:+.2f} @{} '{}' (n {});", kZx[zx], kZz[zz], m.a1P50[i], m.a1P90[i], m.a1Max[i], kindOf(m.a1KindAt[i]),
                                         piece(m.a1PieceAt[i]), m.a1N[i]);
                    }
                t += fmt::format(" | no-armour cells {}, max +{:.2f} | plate yc {:.2f}, ym {:.2f} ('{}'), apex piece '{}'", m.a1NoArmN, m.a1NoArmMax, m.plateYc, m.a1Ym,
                                 piece(m.a1YmPiece), piece(m.a1ApexPiece));
            }
            t += ForwardReceipt(a_j, m);
            std::string skin;
            for (const auto& s : sh)
                if (s.skin) skin += fmt::format("{}'{}'", skin.empty() ? "" : ", ", s.name);
            t += skin.empty() ? std::string(" | skin copies: none read")
                              : (a_j.skinMode ? std::string(" | skin copies FOLLOWED (wcWornSkin 1): ") : std::string(" | skin copies left out: ")) + skin;
            t += fmt::format(" | {} point(s) counted", m.counted);
            if (m.capOwn)
                t += fmt::format(", wcWornCapOwn 1: {} end-cap point(s) dropped (within the reach of her pelvis / thigh stand-in: nobody's)", m.ownDropped);
            if (a_j.bustRows)
                t += a_j.fwd >= 1
                         ? fmt::format(" | breast rows (wcBreastRows {}): {} - wcWornForward 1: each row MOVED rigidly by her armour's measured offset + "
                                       "THICKENED to its measured thickness (no ratio, never lengthened, never below skin size); x = B53's factor where it fell back",
                                       a_j.bustMode, bustGrow.empty() ? std::string("none") : bustGrow)
                         : fmt::format(" | breast rows (wcBreastRows {}): {} - PROPORTIONAL (each breast's rows scaled together about their centre by the largest "
                                       "made / captured radius; x1.000 = skin size)", a_j.bustMode, bustGrow.empty() ? std::string("none") : bustGrow);
            if (a_j.butt.on) t += ButtDressReceipt(a_j, a_a);
            w.v4Text = std::move(t);
        }

        void WornFill(WornNote& w, const WornJob& a_j, const WornAnswer& a_a) {
            for (const auto& c : a_j.caps) {
                if (!c.target || c.body < 0 || c.body >= kAll || c.cap < 0 || c.cap >= WcCoreFit::kMaxFit) continue;
                w.hit[c.body][c.cap] = a_a.hit[c.body][c.cap];
                w.r[c.body][c.cap]   = a_a.r[c.body][c.cap];
            }
            std::string names;
            int         counted = 0, skipped = 0;
            int         skId = 0, skNot = 0, skBad = 0, skNone = 0;
            const auto& sh      = a_j.dec->shapes;

            auto skinTxt = [](const WornDecShape& a) -> std::string {
                if (a.skinXf == 1 && !a.ownOn) return std::string();
                const char* used = a.moved ? "MOVED by its own NIF offset" : "RAW";
                if (a.skinXf == 0) return fmt::format(" [skin xf unread ({}); reading used: {}]", a.skinWhy, used);
                if (a.skinXf < 0) return fmt::format(" [skin xf INVALID ({}); reading used: {}]", a.skinWhy, used);
                const std::string own = a.ownOn ? fmt::format(", own offset ({:.2f} {:.2f} {:.2f}) {}", a.ownT[0], a.ownT[1], a.ownT[2],
                                                              a.skinAgree == 1 ? "agrees" : "DISAGREES")
                                                : std::string(", own offset NONE");
                return fmt::format(" [skin xf ({:.2f} {:.2f} {:.2f}) s {:.3f}{} valid{}{}{}; reading used: {}]", a.skinT[0], a.skinT[1], a.skinT[2], a.skinS,
                                   a.skinRotOff > 1e-4f ? fmt::format(" rot off {:.4f}", a.skinRotOff) : std::string(), a.skinXf == 1 ? " (identity)" : "", own,
                                   a.skinXf == 2 && a.skinMinZ < a.skinMaxZ ? fmt::format("; through its inverse bind z {:.1f} .. {:.1f}", a.skinMinZ, a.skinMaxZ)
                                                                            : std::string(),
                                   used);
            };
            for (size_t s = 0; s < sh.size(); ++s) {
                ++counted;
                if (sh[s].skinXf == 1) ++skId;
                else if (sh[s].skinXf == 2) ++skNot;
                else if (sh[s].skinXf < 0) ++skBad;
                else ++skNone;

                const bool always = sh[s].hasXf || sh[s].ownOn || sh[s].skinXf == 2;
                if (counted > 8 && !always) {
                    ++skipped;
                    continue;
                }
                const int nearS = s < a_a.nearN.size() ? a_a.nearN[s] : 0;
                if (sh[s].mixTotal <= 0 && !sh[s].hasXf && !(a_j.shapeXf && sh[s].rawNear == 0)) {
                    names += fmt::format("{}'{}' {} v ({} near her trunk)", names.empty() ? "" : ", ", sh[s].name, sh[s].verts, nearS) + skinTxt(sh[s]);
                    continue;
                }

                std::string t = fmt::format("{}'{}' ", names.empty() ? "" : ", ", sh[s].name);
                if (sh[s].mixTotal > 0)
                    t += fmt::format("{} of {} v ({} on {} left out: wcWornMixShare {:.2f})", sh[s].mixKept, sh[s].mixTotal, sh[s].mixTotal - sh[s].mixKept,
                                     sh[s].mixBones.empty() ? std::string("a foreign bone") : sh[s].mixBones, a_j.mixShare);
                else
                    t += fmt::format("{} v", sh[s].verts);
                if (sh[s].trunk && sh[s].vote)
                    t += fmt::format(" own NIF offset ({:.2f} {:.2f} {:.2f}) {} (vote: moved {} vs raw {} on her TRUNK; lowest bind z raw {:.1f} -> moved {:.1f}{})",
                                     sh[s].xf[0], sh[s].xf[1], sh[s].xf[2], sh[s].moved ? "MOVED by it" : "NOT used", sh[s].movedTrunk, sh[s].rawTrunk,
                                     sh[s].rawMinZ, sh[s].movedMinZ,
                                     sh[s].moved ? "" : sh[s].movedTrunk == 0 ? ": moved, none on her trunk either"
                                                      : !(sh[s].movedTrunk > sh[s].rawTrunk) ? ": the vote - as many or more of its RAW points on her trunk"
                                                      : !(sh[s].rawMinZ < -5.f) ? ": its raw points stand in her own space (the capes / skirts guard)"
                                                                                : ": moved, it would reach under her soles");
                else if (sh[s].trunk)
                    t += fmt::format(" own NIF offset ({:.2f} {:.2f} {:.2f}) {} (near her TRUNK: raw {}, moved {}; lowest point bind z raw {:.1f} -> moved {:.1f}{})",
                                     sh[s].xf[0], sh[s].xf[1], sh[s].xf[2], sh[s].moved ? "MOVED by it" : "NOT used", sh[s].rawTrunk, sh[s].movedTrunk,
                                     sh[s].rawMinZ, sh[s].movedMinZ,
                                     sh[s].moved ? "" : sh[s].rawTrunk > 0 ? ": raw points already on her trunk"
                                                      : sh[s].movedTrunk == 0 ? ": moved, none on her trunk either"
                                                                              : !(sh[s].rawMinZ < -5.f) ? ": its raw points stand in her own space (the capes / skirts guard)"
                                                                                                        : ": moved, it would reach under her soles");
                else if (sh[s].moved)
                    t += fmt::format(" MOVED by its own NIF offset ({:.2f} {:.2f} {:.2f}) (raw read 0 near, moved {})", sh[s].xf[0], sh[s].xf[1], sh[s].xf[2], sh[s].movedNear);
                else if (sh[s].hasXf)
                    t += fmt::format(" own NIF offset ({:.2f} {:.2f} {:.2f}) NOT used (raw read {} near, moved {})", sh[s].xf[0], sh[s].xf[1], sh[s].xf[2], sh[s].rawNear,
                                     sh[s].movedNear);
                else if (a_j.shapeXf && sh[s].rawNear == 0)
                    t += " own offset: NONE in game (identity to its piece's root)";
                names += t + fmt::format(" ({} near her trunk)", nearS) + skinTxt(sh[s]);
            }
            if (skipped > 0) names += fmt::format(" (+ {} more)", skipped);
            const int off = a_j.dec->off;

            const std::string sphere = a_j.shapeXf >= 2 ? fmt::format("trunk sphere bind ({:.1f} {:.1f} {:.1f}) r {:.1f} (reach {:.1f}; wcWornShapeXfVote {}) | ",
                                                                      a_j.c0[0], a_j.c0[1], a_j.c0[2], a_j.r, a_j.reach, a_j.shapeXf == 3 ? 1 : 0)
                                                        : std::string();
            const std::string skinSum = sh.empty() ? std::string()
                                                   : fmt::format(" | skin xf (AF2 Fix 2 phase A, LOG ONLY - never used): identity {}, not identity {}, INVALID {}, "
                                                                 "unread {} of {} read shape(s)", skId, skNot, skBad, skNone, counted);
            w.counted = sphere + fmt::format("read: {}{}", names.empty() ? std::string("no shape near her trunk") : names,
                                             off ? fmt::format(" | left out, a bone that is not her body's (cloth / hair physics, a body copy): {} shape(s) - {}", off, a_j.dec->offNames)
                                                 : std::string()) + skinSum;
            if (a_j.level >= 4) WornFill4(w, a_j, a_a);
            w.fitted  = true;
        }
        std::string LimbName(int a_i);

        __declspec(noinline) void LimbWornRefused(LimbSet& a_l, const std::string& a_why) {
            a_l.wornText = "skin size - her armour fit refused (" + a_why + ")";
        }

        bool TopInPelvis(const WcCoreFit::WornCap& a_c, const std::vector<WcCoreFit::WornCap>& a_torso) {
            const float* top = a_c.a[2] >= a_c.b[2] ? a_c.a : a_c.b;
            int comK = -1;
            for (int k = 0; k < kBodies; ++k)
                if (kDef[k].slot == 11) comK = k;
            if (comK < 0) return false;
            for (const auto& t : a_torso) {
                if (t.body != comK || !(t.r > 0.f)) continue;
                const float ab[3] = { t.b[0] - t.a[0], t.b[1] - t.a[1], t.b[2] - t.a[2] };
                const float ap[3] = { top[0] - t.a[0], top[1] - t.a[1], top[2] - t.a[2] };
                const float l2    = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
                float       u     = l2 > 1e-8f ? (ap[0] * ab[0] + ap[1] * ab[1] + ap[2] * ab[2]) / l2 : 0.f;
                u                 = u < 0.f ? 0.f : (u > 1.f ? 1.f : u);
                const float d[3]  = { ap[0] - u * ab[0], ap[1] - u * ab[1], ap[2] - u * ab[2] };
                if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < t.r * t.r) return true;
            }
            return false;
        }
        __declspec(noinline) void LimbWornCaps(Prep& p, WornJob& a_j) {
            LimbSet& L  = *p.limbs;
            auto     lj = std::make_shared<WornLimbJob>();
            for (int i = 0; i < kLimbs; ++i) {
                const LimbBody& b = L.body[i];
                lj->row[i]        = -1;
                if (!b.ride || b.from == kLimbFromNone || b.nCaps <= 0) continue;
                const float s = b.ride->world.scale;
                if (!(s > 0.01f) || !std::isfinite(s)) continue;
                const int row = kLimbBindRow[static_cast<std::size_t>(i)];
                lj->row[i]    = row;
                lj->scale[i]  = s;
                std::memcpy(lj->offR[i], b.off.R, sizeof lj->offR[i]);
                std::memcpy(lj->offP[i], b.off.P, sizeof lj->offP[i]);
                for (int c = 0; c < b.nCaps; ++c) {
                    WcCoreFit::WornCap w;

                    const LimbCap& lc = b.cap[c];
                    WcCoreFit::LimbToBind(row, b.off.R, b.off.P, s, lc.top1 ? lc.baseA : lc.a, w.a);
                    WcCoreFit::LimbToBind(row, b.off.R, b.off.P, s, lc.top1 ? lc.baseB : lc.b, w.b);
                    w.r      = (lc.top1 ? lc.baseR : lc.r) / s;
                    w.body   = i;
                    w.cap    = c;
                    w.target = true;
                    w.kind   = LimbKindOf(i);

                    if (lc.hug) w.target = false;
                    if (lc.nameBury) w.target = false;
                    if (V7Rule::HugCoversLimb(a_j.hug, kLimbRegions[kLimbDef[static_cast<std::size_t>(i)].row].region, kLimbDef[static_cast<std::size_t>(i)].slot)) w.target = false;

                    if (L.sig.hipRows && kLimbDef[static_cast<std::size_t>(i)].slot == 8 && !lc.top1 &&
                        (TopInPelvis(w, a_j.caps) || (L.sig.hipAll && b.cap[c].hipSlot >= 0))) {
                        w.target = false;
                        w.own    = WcCoreFit::kWorHipRow;
                    }
                    lj->caps.push_back(w);
                }
            }
            if (lj->caps.empty()) {
                L.wornText = "skin size - none of her limbs has a template to fit";
                return;
            }
            LimbJobBounds(*lj, a_j.reach);
            a_j.limb   = std::move(lj);
            L.wornText = "skin size - her limb armour fit gave no answer yet";
        }

        __declspec(noinline) void LimbFill(LimbSet& L, const WornJob& a_j, const WornAnswer& a_a) {
            const WornLimbJob& lj = *a_j.limb;

            std::size_t nT = 0;
            for (const auto& c : lj.caps) nT += c.target ? 1u : 0u;
            if (!a_a.limb || a_a.limb->cap.size() != nT || a_a.limb->note.size() != nT) {
                L.wornText = "skin size - her limb armour fit gave no answer";
                return;
            }
            const WcCoreFit::WornLimbMade& m = *a_a.limb;
            int   placed = 0, walked = 0, grown = 0, hipKept = 0;
            int   top1Refit = 0, top1Buried = 0;
            int   top1Hug = 0;
            int   top1Named = 0;
            float most[kLimbs]{};
            float moveMost[kLimbs]{}, extTopMost[kLimbs]{}, extLowMost[kLimbs]{};

            int         mostRow[kLimbs], moveRow[kLimbs], extTopRow[kLimbs], extLowRow[kLimbs];
            std::string hipPer[kLimbs];
            for (int i = 0; i < kLimbs; ++i) mostRow[i] = moveRow[i] = extTopRow[i] = extLowRow[i] = -1;

            std::string topPer[kLimbs], lowPer[kLimbs], capTxt;
            const std::vector<WornDecShape>* dsh = a_j.dec ? &a_j.dec->shapes : nullptr;
            auto shape = [dsh](int a_s) -> const WornDecShape* { return dsh && a_s >= 0 && a_s < static_cast<int>(dsh->size()) ? &(*dsh)[static_cast<size_t>(a_s)] : nullptr; };
            std::size_t t = 0;
            for (std::size_t k = 0; k < lj.caps.size(); ++k) {
                const WcCoreFit::WornCap& c  = lj.caps[k];
                if (!c.target) {
                    ++hipKept;

                    if (c.body >= 0 && c.body < kLimbs && c.cap >= 0 && c.cap < L.body[c.body].nCaps && L.body[c.body].cap[c.cap].top1)
                        ++(L.body[c.body].cap[c.cap].nameBury ? top1Named : top1Hug);
                    continue;
                }
                const std::size_t         tk = t++;
                const int                 i  = c.body;
                const int                 ci = c.cap;
                if (i < 0 || i >= kLimbs || ci < 0 || ci >= L.body[i].nCaps || lj.row[i] < 0) continue;
                const WcCoreFit::WornMadeNote& nt = m.note[tk];
                const WcCoreFit::WornMadeCap&  mc = m.cap[tk];
                if (nt.walked) {
                    ++walked;
                    continue;
                }
                if (!mc.valid) continue;
                const float s = lj.scale[i];
                float       A[3], B[3];
                WcCoreFit::BindToLimb(lj.row[i], lj.offR[i], lj.offP[i], s, mc.a, A);
                WcCoreFit::BindToLimb(lj.row[i], lj.offR[i], lj.offP[i], s, mc.b, B);
                LimbCap&    cap = L.body[i].cap[ci];

                if (cap.top1) {
                    const bool aTop1 = c.a[2] >= c.b[2];
                    const bool needs = nt.r > nt.r0 || std::hypot(nt.shift1, nt.shift2) > 0.005f || (aTop1 ? nt.extA : nt.extB) > 0.005f ||
                                       (aTop1 ? nt.extB : nt.extA) > 0.005f;
                    if (!needs) {
                        ++top1Buried;
                        continue;
                    }
                    ++top1Refit;
                }
                const float r   = (std::max)(mc.r * s, cap.top1 ? cap.baseR : cap.r);
                bool        ok  = std::isfinite(r) && r > 0.f;
                for (int q = 0; q < 3; ++q) ok = ok && std::isfinite(A[q]) && std::isfinite(B[q]);
                if (!ok) continue;
                std::memcpy(cap.a, A, sizeof cap.a);
                std::memcpy(cap.b, B, sizeof cap.b);
                cap.r = r;
                ++placed;
                if (nt.r > nt.r0) {
                    ++grown;
                    const float grow = (nt.r - nt.r0) * s;
                    if (grow > most[i]) mostRow[i] = ci;
                    most[i] = (std::max)(most[i], grow);
                }

                const bool  aTop = c.a[2] >= c.b[2];
                const float mv   = std::hypot(nt.shift1, nt.shift2) * s;
                const float eTop = (aTop ? nt.extA : nt.extB) * s;
                const float eLow = (aTop ? nt.extB : nt.extA) * s;
                if (mv > moveMost[i]) moveRow[i] = ci;
                if (eTop > extTopMost[i]) extTopRow[i] = ci;
                if (eLow > extLowMost[i]) extLowRow[i] = ci;
                moveMost[i]     = (std::max)(moveMost[i], mv);
                extTopMost[i]   = (std::max)(extTopMost[i], eTop);
                extLowMost[i]   = (std::max)(extLowMost[i], eLow);
                if (kLimbDef[static_cast<std::size_t>(i)].slot == 8) hipPer[i] += fmt::format(" C{} +{:.2f}", ci, eTop);
                else {
                    topPer[i] += fmt::format(" C{} +{:.2f}", ci, eTop);
                    lowPer[i] += fmt::format(" C{} +{:.2f}", ci, eLow);
                }
                {
                    const bool        th = kLimbDef[static_cast<std::size_t>(i)].slot == 8;
                    const char*       nT = th ? "hip" : "top";
                    const char*       nL = th ? "knee" : "low";
                    const std::string er = WornEndReceipt(nt, s, aTop ? nT : nL, aTop ? nL : nT, shape);
                    if (!er.empty()) capTxt += fmt::format("{}{} [C{}]{}", capTxt.empty() ? "" : " ;", LimbName(i), ci, er);
                }
            }
            std::string per;
            for (int i = 0; i < kLimbs; ++i) {
                const bool moved = moveMost[i] > 0.005f || extTopMost[i] > 0.005f || extLowMost[i] > 0.005f;
                if (!(most[i] > 0.f) && !moved) continue;
                const bool thigh = kLimbDef[static_cast<std::size_t>(i)].slot == 8;
                const auto rowTag = [](int a_c) { return a_c >= 0 ? fmt::format(" [C{}]", a_c) : std::string(); };
                const bool byRow = !thigh && !topPer[i].empty() && (extTopMost[i] > 0.25f || extLowMost[i] > 0.25f);
                per += fmt::format("{}{} +{:.2f}{} (moved {:.2f}{}, ends {} +{:.2f}{} / {} +{:.2f}{}{}{})", per.empty() ? "" : ", ", LimbName(i), most[i], rowTag(mostRow[i]),
                                   moveMost[i], rowTag(moveRow[i]), thigh ? "hip" : "top", extTopMost[i], rowTag(extTopRow[i]), thigh ? "knee" : "low", extLowMost[i],
                                   rowTag(extLowRow[i]), thigh && !hipPer[i].empty() ? ", hip by row" + hipPer[i] : std::string(),
                                   byRow ? ", top by row" + topPer[i] + ", low by row" + lowPer[i] : std::string());
            }
            L.wornText = fmt::format("FIT (wcWornLimbs 1, wcWorn 4, reach {:.1f} bind u, wcWornStepRule {}, wcWornCapOwn {}): {} of {} capsule(s) placed on what she wears, {} grown{}{} | {} point(s) "
                                     "counted{}{}", a_j.reach, a_j.stepRule, a_j.capOwn, placed, lj.caps.size(), grown,
                                     per.empty() ? std::string(" - her armour stands within her limbs' size") : " (most per limb, u: " + per + ")",
                                     walked ? fmt::format(", {} walked off past the reach (kept as sized)", walked) : std::string(), m.counted,
                                     m.skinLeft ? fmt::format(", {} skin copy shape(s) left out (wcWornSkin 0)", m.skinLeft) : std::string(),
                                     hipKept ? fmt::format(", hip rows at skin size {} (wcWornHipRows 1: a thigh row whose top end lies inside her pelvis "
                                                           "World Collider)", hipKept)
                                             : std::string());
            if (m.capOwn)
                L.wornText += fmt::format(" | wcWornCapOwn 1: {} end-cap point(s) dropped (within the reach of her pelvis / hip rows: nobody's)", m.ownDropped);
            if ((top1Refit || top1Buried) && TestSeq::Running())
                L.wornText += fmt::format(" | WcThighPart1 (wcHipTopRule 1): {} ReFit onto her armour (it stands out of the h1 base), {} left BURIED (x{:.2f}: her armour needs none)",
                                          top1Refit, top1Buried, L.sig.buryS);
            if (top1Hug && TestSeq::Running())
                L.wornText += fmt::format(" | WcThighPart1 (wcHipTopRule 1): {} row(s) left BURIED (x{:.2f}) under HC's hug vote 0x{:X} - the hug "
                                          "puts her Havok rig at her skin, a World Collider standing out would fight it", top1Hug, L.sig.buryS, a_j.hug);
            if (top1Named && TestSeq::Running())
                L.wornText += fmt::format(" | WcThighPart1 (wcHipTopRule 1, wcHipTopByName 1): {} row(s) left BURIED (x{:.2f}) - her garment NAMES rows of that thigh, not "
                                          "it: never ReFit onto its mesh (by name)", top1Named, L.sig.buryS);
            if (!capTxt.empty()) L.wornText += " | ends past 0.5 bind u: " + capTxt;
        }

        void FitWornB26(RE::Actor* a_actor, Prep& p, Geometry& a_geo, bool a_async, bool a_reuse) {
            WornNote&  w   = a_geo.worn;
            const auto t0  = std::chrono::steady_clock::now();
            auto       job = std::make_shared<WornJob>();
            if (!WornCapsB26(p, a_geo, *job)) {
                if (p.limbs && a_geo.data && p.limbs->sig.wornLimbs) LimbWornRefused(*p.limbs, w.why);
                return;
            }

            if (p.limbs && a_geo.data && p.limbs->sig.wornLimbs && w.level >= 4) LimbWornCaps(p, *job);
            if (job->butt.on) {
                job->buttId        = a_actor->GetFormID();
                const char* nm     = a_actor->GetName();
                job->buttName      = nm ? nm : "?";
            }
            if (job->rigUnder || job->beltBand) {
                job->a2Id      = a_actor->GetFormID();
                const char* nm = a_actor->GetName();
                job->a2Name    = nm ? nm : "?";
            }
            ++g_ws.fits;
            const RE::FormID id   = a_actor->GetFormID();
            WornKept*        kept = nullptr;
            if (a_reuse) kept = &g_wornKept[id];
            else g_wornKept.erase(id);
            std::vector<PpbBreast::SkinMesh::WornPiece> pc;
            PpbBreast::SkinMesh::WornPieces(a_actor, nullptr, pc);
            std::uint64_t key = 0;
            if (kept) {

                key = 1469598103934665603ULL;
                const bool mix4 = job->level >= 4 && job->mixShare > 0.f;
                for (auto& piece : pc) {
                    key   = (key ^ piece.id) * 1099511628211ULL;
                    key   = (key ^ static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(piece.d3.get()))) * 1099511628211ULL;
                    int n = 0;
                    key   = PpbBreast::SkinMesh::WornMeshKeyOf(piece.d3.get(), key, n, mix4);
                }

                if (job->level >= 4 && (job->mixShare > 0.f || job->shapeXf)) {
                    std::uint32_t ms = 0;
                    std::memcpy(&ms, &job->mixShare, sizeof ms);
                    key = (key ^ (0xA5F10000ULL | ms)) * 1099511628211ULL;
                    key = (key ^ static_cast<std::uint64_t>(0xF1A0u + job->shapeXf)) * 1099511628211ULL;
                }
                if (kept->dec && kept->dec->key == key && SphereHolds(*kept->dec, job->c0, job->r) &&
                    (!job->limb || SphereHolds(*kept->dec, job->limb->c0, job->limb->r)) && (job->level < 4 || kept->dec->skinRead) && (!(job->rigUnder || job->beltBand) || kept->dec->rigRead) &&
                    (!job->butt.on || ButtWindowsHeld(*kept->dec, *job))) {

                    job->dec    = kept->dec;
                    w.ptsReused = true;
                    w.decUs     = kept->dec->us;
                    w.decVerts  = kept->dec->verts;
                    ++g_ws.ptsReused;
                }
            }
            if (!job->dec) {
                const auto td = std::chrono::steady_clock::now();
                auto       d  = std::make_shared<WornDecode>();
                d->key        = key;
                std::memcpy(d->c0, job->c0, sizeof d->c0);
                d->r = kept ? job->r + kWornKeepPadU : job->r;
                if (job->limb) LimbDecodeSphere(*job, kWornKeepPadU, d->c0, d->r);
                if (job->butt.on) ButtDecodeSphere(*job, kept ? kWornKeepPadU : 0.f, d->c0, d->r);
                d->skinRead = job->level >= 4;
                d->rigRead  = job->rigUnder || job->beltBand;
                for (auto& piece : pc) {

                    const RE::TESForm* pieceForm = job->level >= 4 ? RE::TESForm::LookupByID(piece.id) : nullptr;
                    const char*        pieceNm   = pieceForm ? pieceForm->GetName() : nullptr;
                    PpbBreast::SkinMesh::WornOnBody ob;
                    PpbBreast::SkinMesh::ReadWornOnBody(piece.d3.get(), d->c0, d->r, ob, job->level >= 4, job->level >= 4 ? job->mixShare : 0.f,
                                                        job->level >= 4 && job->shapeXf != 0,
                                                        job->level >= 4 && job->shapeXf >= 2 ? job->c0 : nullptr, job->r,
                                                        job->level >= 4 && job->shapeXf == 3,
                                                        d->rigRead);
                    d->off += ob.offBody;
                    if (!ob.rigPts.empty()) d->rigPts.insert(d->rigPts.end(), ob.rigPts.begin(), ob.rigPts.end());
                    d->rigShapes += ob.rigShapes;
                    if (!ob.offBodyNames.empty()) d->offNames += (d->offNames.empty() ? "" : ", ") + ob.offBodyNames;
                    for (auto& sh : ob.worn.shapes) {
                        d->verts += sh.mixTotal > 0 ? sh.mixKept : sh.verts;
                        WornDecShape ds{ std::move(sh.name), sh.verts, std::move(sh.pts), sh.skin };
                        ds.mixKept   = sh.mixKept;
                        ds.mixTotal  = sh.mixTotal;
                        ds.mixBones  = std::move(sh.mixBones);
                        ds.hasXf     = sh.hasXf;
                        ds.moved     = sh.moved;
                        std::memcpy(ds.xf, sh.xf, sizeof ds.xf);
                        ds.rawNear   = sh.rawNear;
                        ds.movedNear = sh.movedNear;
                        ds.trunk      = sh.trunk;
                        ds.rawTrunk   = sh.rawTrunk;
                        ds.movedTrunk = sh.movedTrunk;
                        ds.rawMinZ    = sh.rawMinZ;
                        ds.movedMinZ  = sh.movedMinZ;
                        ds.vote       = sh.vote;
                        ds.skinXf     = sh.skinXf;
                        std::memcpy(ds.skinT, sh.skinT, sizeof ds.skinT);
                        ds.skinS      = sh.skinS;
                        ds.skinRotOff = sh.skinRotOff;
                        ds.skinWhy    = std::move(sh.skinWhy);
                        ds.ownOn      = sh.ownOn;
                        std::memcpy(ds.ownT, sh.ownT, sizeof ds.ownT);
                        ds.skinAgree  = sh.skinAgree;
                        ds.skinMinZ   = sh.skinMinZ;
                        ds.skinMaxZ   = sh.skinMaxZ;
                        ds.piece      = piece.id;
                        ds.pieceName  = pieceNm ? pieceNm : "";
                        d->shapes.push_back(std::move(ds));
                    }
                }
                d->us      = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - td).count();
                w.decUs    = d->us;
                w.decVerts = d->verts;
                w.ptsKept  = kept != nullptr;
                job->dec   = d;
                ++g_ws.ptsRead;
                if (kept) {
                    kept->dec    = std::move(d);
                    kept->hasAns = false;
                    kept->caps.clear();
                }
            }
            PpbBreast::SkinMesh::RetireWornPieces(pc);

            if (kept && w.ptsReused && kept->hasAns && kept->reach == job->reach && SameWornCaps(kept->caps, job->caps) &&
                (!job->limb || (kept->ans.limb && SameWornCaps(kept->limbCaps, job->limb->caps))) &&
                kept->level4 == (job->level >= 4) && (job->level < 4 || (kept->skinMode == job->skinMode && kept->sinkW == job->sinkW && kept->f6 == job->f6 && kept->grooveU == job->grooveU && kept->plate == job->plate && kept->fwd == job->fwd && kept->topDrop == job->topDrop && kept->stepRule == job->stepRule && kept->capOwn == job->capOwn && kept->growShare == job->growShare)) &&
                kept->rigUnder == job->rigUnder && kept->beltBand == job->beltBand && kept->beltBandU == job->beltBandU &&
                kept->hug == job->hug &&
                std::memcmp(&kept->butt, &job->butt, sizeof(WornButtJob)) == 0) {
                auto        aHeap = std::make_unique<WornAnswer>(kept->ans);
                WornAnswer& a     = *aHeap;
                if (job->level < 4) WornGrow(*job, a);
                WornFill(w, *job, a);
                if (job->limb && p.limbs) LimbFill(*p.limbs, *job, a);
                w.path       = a_async ? 2 : 1;
                w.mathReused = true;
                w.mathUs     = kept->ans.us;
                w.snapUs     = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
                w.us         = w.snapUs;
                w.savedUs    = w.decUs + w.mathUs;
                ++g_ws.ansReused;
                g_ws.snapUs += w.snapUs;
                g_ws.snapMax = (std::max)(g_ws.snapMax, w.snapUs);
                g_ws.savedUs += w.savedUs;
                return;
            }
            w.snapUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            g_ws.snapUs += w.snapUs;
            g_ws.snapMax = (std::max)(g_ws.snapMax, w.snapUs);
            if (a_async && p.wornDefer) {
                bool started = false;
                if (FwGet(&started)) {
                    if (started && !g_fwSaid) {
                        g_fwSaid = true;
                        logger::info("WCBODY: the armour fit's WORKER started (wcWornAsync 1) - ONE plain PPB thread, not a PCW worker: PPB's frame code "
                                     "keeps the snapshot (her capsules, what she wears decoded), the worker counts and grows; a RESIZE / BUILD swaps in "
                                     "when its answer lands - the frame never waits for it");
                    }
                    w.path    = 2;
                    p.wornJob = std::move(job);
                    return;
                }
                w.syncWhy = 2;
                if (!g_fwSaid) {
                    g_fwSaid = true;
                    logger::warn("WCBODY: the armour fit's worker could NOT be started (or stopped) - every fit runs its maths on PPB's frame code, "
                                 "as with wcWornAsync 0");
                }
            } else if (a_async)
                w.syncWhy = 1;
            auto        aHeap = std::make_unique<WornAnswer>();
            WornAnswer& a     = *aHeap;
            const auto tm = std::chrono::steady_clock::now();
            FitWornMath(*job, a);
            a.us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - tm).count();
            if (kept && kept->dec == job->dec) {
                kept->caps   = job->caps;
                kept->level4   = job->level >= 4;
                kept->skinMode = job->skinMode;
                kept->sinkW    = job->sinkW;
                kept->f6       = job->f6;
                kept->grooveU  = job->grooveU;
                kept->plate    = job->plate;
                kept->fwd      = job->fwd;
                kept->topDrop  = job->topDrop;
                kept->stepRule = job->stepRule;
                kept->capOwn   = job->capOwn;
                kept->growShare = job->growShare;
                kept->rigUnder  = job->rigUnder;
                kept->beltBand  = job->beltBand;
                kept->beltBandU = job->beltBandU;
                kept->hug       = job->hug;
                kept->butt      = job->butt;
                kept->reach  = job->reach;
                if (job->limb) kept->limbCaps = job->limb->caps;
                else kept->limbCaps.clear();
                kept->ans    = a;
                kept->hasAns = true;
            }
            WornFill(w, *job, a);
            if (job->limb && p.limbs) LimbFill(*p.limbs, *job, a);
            w.path    = 1;
            w.mathUs  = a.us;
            w.us      = w.snapUs + a.us;
            w.savedUs = w.ptsReused ? w.decUs : 0.0;
            ++g_ws.sync;
            g_ws.mathFrameUs += a.us;
            g_ws.savedUs += w.savedUs;
        }

        std::string WornPathText(const WornNote& w) {
            const char* where = w.path == 2      ? "ASYNC (wcWornAsync 1)"
                                : w.syncWhy == 1 ? "SYNC (wcWornAsync 1, but a REBUILT: its swap is due this frame)"
                                : w.syncWhy == 2 ? "SYNC (wcWornAsync 1, but the fit worker cannot work)"
                                                 : "SYNC (wcWornAsync 0)";
            std::string t = fmt::format(" | path {}: snapshot {:.0f} us on PPB's frame code, her points {}", where, w.snapUs,
                                        w.ptsReused ? fmt::format("REUSED - what she wears is unchanged (their read took {:.0f} us, {} vertices)", w.decUs, w.decVerts)
                                                    : fmt::format("READ ({} vertices, {:.0f} us{})", w.decVerts, w.decUs, w.ptsKept ? fmt::format(", {:.0f} u wider, KEPT for her next fit", kWornKeepPadU) : std::string()));
            if (w.mathReused) t += fmt::format(", the maths REUSED too - her capsules and the reach are unchanged (it took {:.0f} us)", w.mathUs);
            else if (w.path == 2) t += fmt::format(", maths {:.0f} us on the fit worker, applied {} frame(s) / {:.1f} ms after the post", w.mathUs, w.ageFrames, w.ageMs);
            else t += fmt::format(", maths {:.0f} us on PPB's frame code", w.mathUs);
            return t + fmt::format(" | PPB's frame code saved ~{:.0f} us against the old path", w.savedUs);
        }

        std::string DescribeWorn(const Geometry& g) {
            const WornNote& w = g.worn;
            std::string     t = fmt::format("worn: wcWorn {} ({}), wcWornReachU {:.1f} | {} piece(s) she wears but her skin, {} shape(s) on her body bones",
                                            w.level, w.level >= 4 ? "THE SURFACE FIT (wcWorn 4), her trunk" : w.level >= 3 ? "THE FIT, her neck too" : w.level >= 2 ? "THE FIT, her trunk" : "MEASURE ONLY", w.reach, w.pieces, w.shapes);
            if (w.level >= 4)
                t += fmt::format(" | wcWornSkin {} ({}), wcWornSinkW {:.2f}", w.skinMode, w.skinMode ? "a skin copy is FOLLOWED as a surface" : "skin copies left out",
                                 w.sinkW);
            if (w.level >= 4)
                t += fmt::format(", wcWornF6 {} ({}), wcWornGrooveU {:.2f}{}", w.f6, w.f6 ? "the sternum chain only over ONE piece" : "off", w.grooveU,
                                 w.f6 && w.grooveU > 0.f ? " (the depth fallback replaces the piece rule)" : "");
            if (w.level >= 4 && w.plate != 1)
                t += fmt::format(", wcWornPlate {} ({})", w.plate, w.plate >= 2 ? "the plate that follows the plate" : "no plate");
            if (w.level >= 4)
                t += fmt::format(", wcWornForward {} ({})", w.fwd, w.fwd >= 1 ? "each chest capsule MOVED + THICKENED by her armour's measure" : "B53's growth");
            if (w.level >= 4)
                t += fmt::format(", wcWornMixShare {:.2f} ({}), wcWornShapeXf {} ({}), wcWornChainTopDropU {:.2f} ({})", w.mixShare,
                                 w.mixShare > 0.f ? "a shape MOSTLY on her body bones is read, its foreign-bone vertices are not" : "one foreign bone = the shape out",
                                 w.shapeXf ? 1 : 0,
                                 w.shapeXf == 3 ? "a shape whose raw points reach under her soles and its moved ones do not, with MORE moved than raw points near her "
                                                  "trunk, is read through its own NIF offset - wcWornShapeXfTrunk 1, wcWornShapeXfVote 1"
                                 : w.shapeXf == 2 ? "a shape with NONE of its raw points near her trunk, its moved points on it and not under her soles, is read through "
                                                  "its own NIF offset - wcWornShapeXfTrunk 1"
                                 : w.shapeXf ? "a shape read nowhere near is read through its own NIF offset" : "raw vertices only", w.topDrop,
                                 w.topDrop > 0.f ? "the sternum chain's top end slid down its line" : "the chain's top as fitted");
            if (w.level >= 4)
                t += fmt::format(", wcWornStepRule {} ({})", w.stepRule,
                                 w.stepRule ? "a search step taken only when it lowers the loss by more than rounding, 1e-9 of it" : "a search step taken on any lower loss");
            if (w.level >= 4)
                t += fmt::format(", wcWornCapOwn {} ({})", w.capOwn,
                                 w.capOwn ? "an armour point in a capsule's end-cap cell within the reach of her pelvis / hip rows / thigh stand-in is nobody's"
                                          : "every armour point is its nearest capsule's, end caps too");
            if (w.level >= 4)
                t += fmt::format(", wcWornGrowShare {:.2f} ({})", w.growShare,
                                 w.growShare < 1.f ? "a row tagged kGrowShare takes this share of the growth its fit found: radius, sideways move, end stretch"
                                                   : "every row takes the whole growth its fit found");
            if (!w.fitted) return t + " | NOT measured: " + (w.why.empty() ? std::string("this capture is not a build's") : w.why);
            t += fmt::format(" | {:.0f} us | {}", w.us, w.counted);
            if (w.level >= 4) {
                t += w.v4Text;
                if (w.path) t += WornPathText(w);
                return t;
            }
            int any = 0;
            for (int k = 0; k < kAll; ++k) {
                if (!WcCoreFit::IsWornTarget(k) || (k == kNeck && !g.neck)) continue;
                for (size_t i = 0; i < g.body[k].caps.size() && i < static_cast<size_t>(WcCoreFit::kMaxFit); ++i) {
                    const auto& h = w.hit[k][i];
                    if (!h.n) continue;
                    ++any;
                    t += fmt::format(" | {} {}: {} pt(s) stand avg {:.2f} / most {:.2f} u outside it", kDef[k].label, g.body[k].caps[i].kind, h.n,
                                     h.sum / static_cast<double>(h.n) * w.scale[k], h.most * w.scale[k]);
                    if (w.level >= 2) t += fmt::format(" -> r {:.2f} -> {:.2f} u", g.body[k].caps[i].r, WornR(g, k, i));
                }
            }
            if (!any) t += " | nothing she wears stands outside her chest capsules within the reach: her core is as captured";
            if (w.path) t += WornPathText(w);
            return t;
        }

        std::string LimbName(int a_i) {
            if (a_i < 0 || a_i >= kLimbs) return "?";
            const LimbDef& d = kLimbDef[static_cast<std::size_t>(a_i)];
            return fmt::format("{} {}", d.left ? "L" : "R", LimbBoneName(d.slot));
        }

        std::int8_t g_hipSlot[WcData::kFamilyCount][64];
        bool        g_hipTop[WcData::kFamilyCount][64]{};
        std::int8_t g_hipRank[WcData::kFamilyCount][64];
        bool        g_hipRanked = false;
        int         g_hipRows[WcData::kFamilyCount]{};
        void BuildHipRows(std::string& a_txt) {
            for (int i = 0; i < WcData::kFamilyCount; ++i) {
                std::memset(g_hipSlot[i], -1, sizeof g_hipSlot[i]);
                std::memset(g_hipTop[i], 0, sizeof g_hipTop[i]);
                std::memset(g_hipRank[i], -1, sizeof g_hipRank[i]);
                std::memset(g_thighRank[i], -1, sizeof g_thighRank[i]);
                const WcData::FamilyData& f = WcData::kFamilies[i];
                if (f.child || f.rowCount > 64) continue;
                const WcData::Bone* com = WcData::BoneOf(f, 11, false);
                if (!com) continue;
                int         n[2] = { 0, 0 };
                std::string names;
                for (int left = 0; left < 2; ++left) {
                    const WcData::Bone* th = WcData::BoneOf(f, 8, left != 0);
                    if (!th) continue;
                    for (int r = 0; r < th->count; ++r) {
                        const int          ri  = th->first + r;
                        const WcData::Row& row = f.rows[ri];
                        if (row.owner != CapsuleDescriptor::BodyPart::None || n[left] >= 2) continue;
                        float A[3], B[3];
                        BodyDiskCore::RingToBind(BodyDiskCore::kThighRt[left], row.a, A);
                        BodyDiskCore::RingToBind(BodyDiskCore::kThighRt[left], row.b, B);
                        const float* top = A[2] >= B[2] ? A : B;
                        bool         in  = false;
                        for (int c = 0; c < com->count && !in; ++c) {
                            const WcData::Row& cr = f.rows[com->first + c];
                            if (cr.region != BodyScale::kWaist || cr.owner != CapsuleDescriptor::BodyPart::None) continue;
                            float CA[3], CB[3];
                            BodyDiskCore::RingToBind(BodyDiskCore::kRingRt[3], cr.a, CA);
                            BodyDiskCore::RingToBind(BodyDiskCore::kRingRt[3], cr.b, CB);
                            const double p[3] = { top[0], top[1], top[2] }, a[3] = { CA[0], CA[1], CA[2] }, b[3] = { CB[0], CB[1], CB[2] };
                            in = BodyDiskCore::ButtSegDist(p, a, b) < static_cast<double>(cr.r);
                        }
                        if (!in) continue;
                        g_hipSlot[i][ri] = static_cast<std::int8_t>(left * 2 + n[left]);
                        ++n[left];
                        names += fmt::format("{}{}", names.empty() ? "" : ", ", row.roleId);
                    }
                }
                g_hipRows[i] = n[0] + n[1];

                for (int left = 0; left < 2; ++left) {
                    const WcData::Bone* th = WcData::BoneOf(f, 8, left != 0);
                    if (!th) continue;

                    if (n[left] != 2) continue;
                    const WcData::Row* butt = nullptr;
                    for (int c = 0; c < com->count && !butt; ++c) {
                        const WcData::Row& cr = f.rows[com->first + c];
                        if (cr.owner == CapsuleDescriptor::BodyPart::Butt && cr.side == (left ? 'L' : 'R')) butt = &cr;
                    }
                    if (!butt) continue;
                    float BA[3], BB[3];
                    BodyDiskCore::RingToBind(BodyDiskCore::kRingRt[3], butt->a, BA);
                    BodyDiskCore::RingToBind(BodyDiskCore::kRingRt[3], butt->b, BB);
                    const double ba[3] = { BA[0], BA[1], BA[2] }, bb[3] = { BB[0], BB[1], BB[2] };
                    int    best = -1;
                    double bd   = 1e30;
                    for (int r = 0; r < th->count; ++r) {
                        const int ri = th->first + r;
                        if (ri >= 64 || g_hipSlot[i][ri] < 0) continue;
                        float A[3], B[3];
                        BodyDiskCore::RingToBind(BodyDiskCore::kThighRt[left], f.rows[ri].a, A);
                        BodyDiskCore::RingToBind(BodyDiskCore::kThighRt[left], f.rows[ri].b, B);
                        const float*  top = A[2] >= B[2] ? A : B;
                        const double  p[3] = { top[0], top[1], top[2] };
                        const double  d    = BodyDiskCore::ButtSegDist(p, ba, bb);
                        if (d < bd) { bd = d; best = ri; }
                    }
                    if (best >= 0) g_hipTop[i][best] = true;
                }

                for (int left = 0; left < 2; ++left) {
                    const WcData::Bone* th = WcData::BoneOf(f, 8, left != 0);
                    if (!th) continue;
                    int   hr[2] = { -1, -1 }, nh = 0;
                    float mz[2] = { 0.f, 0.f };
                    for (int r = 0; r < th->count; ++r) {
                        const int ri = th->first + r;
                        if (ri >= 64 || g_hipSlot[i][ri] < 0) continue;
                        if (nh < 2) {
                            float A[3], B[3];
                            BodyDiskCore::RingToBind(BodyDiskCore::kThighRt[left], f.rows[ri].a, A);
                            BodyDiskCore::RingToBind(BodyDiskCore::kThighRt[left], f.rows[ri].b, B);
                            mz[nh] = 0.5f * (A[2] + B[2]);
                            hr[nh] = ri;
                        }
                        ++nh;
                    }

                    if (nh == 1) { g_hipRank[i][hr[0]] = 1; continue; }
                    if (nh != 2) continue;
                    const int hi = mz[0] >= mz[1] ? 0 : 1;
                    g_hipRank[i][hr[hi]]     = 0;
                    g_hipRank[i][hr[1 - hi]] = 1;
                }

                for (int left = 0; left < 2; ++left) {
                    const WcData::Bone* th = WcData::BoneOf(f, 8, left != 0);
                    if (!th) continue;
                    for (int r = 0; r < th->count; ++r) {
                        const int ri = th->first + r;
                        if (ri >= 64 || f.rows[ri].owner != CapsuleDescriptor::BodyPart::None) continue;
                        float A[3], B[3];
                        BodyDiskCore::RingToBind(BodyDiskCore::kThighRt[left], f.rows[ri].a, A);
                        BodyDiskCore::RingToBind(BodyDiskCore::kThighRt[left], f.rows[ri].b, B);
                        const float mz = 0.5f * (A[2] + B[2]);
                        int         rank = 0;
                        for (int q = 0; q < th->count; ++q) {
                            const int qi = th->first + q;
                            if (qi == ri || qi >= 64 || f.rows[qi].owner != CapsuleDescriptor::BodyPart::None) continue;
                            float QA[3], QB[3];
                            BodyDiskCore::RingToBind(BodyDiskCore::kThighRt[left], f.rows[qi].a, QA);
                            BodyDiskCore::RingToBind(BodyDiskCore::kThighRt[left], f.rows[qi].b, QB);
                            const float qz = 0.5f * (QA[2] + QB[2]);
                            if (qz > mz || (qz == mz && qi < ri)) ++rank;
                        }

                        g_thighRank[i][ri] = static_cast<std::int8_t>(rank + (n[left] == 1 ? 1 : 0));
                    }
                }
                a_txt += fmt::format("{}{} {}{}", a_txt.empty() ? "" : " | ", f.key, g_hipRows[i], names.empty() ? std::string() : " (" + names + ")");
            }
            g_hipRanked   = true;
            g_thighRanked = true;
        }
        int HipSlotOf(const WcData::FamilyData* a_wf, int a_row) {
            if (!a_wf || a_row < 0 || a_row >= 64) return -1;
            const std::ptrdiff_t i = a_wf - WcData::kFamilies;
            return (i >= 0 && i < WcData::kFamilyCount) ? g_hipSlot[i][a_row] : -1;
        }

        bool HipTopOf(const WcData::FamilyData* a_wf, int a_row) {
            if (!a_wf || a_row < 0 || a_row >= 64) return false;
            const std::ptrdiff_t i = a_wf - WcData::kFamilies;
            return i >= 0 && i < WcData::kFamilyCount && g_hipTop[i][a_row];
        }

        int HipRankOf(const WcData::FamilyData* a_wf, int a_row) {
            if (!g_hipRanked || !a_wf || a_wf->child || a_row < 0 || a_row >= 64) return -1;
            const std::ptrdiff_t i = a_wf - WcData::kFamilies;
            return (i >= 0 && i < WcData::kFamilyCount) ? g_hipRank[i][a_row] : -1;
        }

        void BuryCap(float a[3], float b[3], float& r, float s) {
            for (int k = 0; k < 3; ++k) {
                const float c = 0.5f * (a[k] + b[k]);
                a[k] = c + (a[k] - c) * s;
                b[k] = c + (b[k] - c) * s;
            }
            r *= s;
        }

        LimbSig LimbSigOf(RE::Actor* a_actor, const WcData::FamilyData* a_wf, int a_route) {
            LimbSig g;
            g.level = g_limbsNow > 0 ? 1 : 0;
            g.route = a_route;
            g.fam   = a_wf;
            g.rb    = a_actor ? ObjectHold::RaceBiasOf(a_actor->GetRace()) : 1.f;
            for (int arm = 1; arm >= 0; --arm) {
                const int           slot = arm ? 2 : 8;
                const WcData::Bone* bo   = a_wf ? WcData::BoneOf(*a_wf, slot, false) : nullptr;
                if (!bo || !bo->count) continue;
                const WcData::Row& row = a_wf->rows[bo->first];
                float              a[3], b[3], r = row.r;
                std::memcpy(a, row.a, sizeof a);
                std::memcpy(b, row.b, sizeof b);
                GrabDiag::WcRowNote rn;
                if (!GrabDiag::WcRowSize(a_actor, slot, row.region, 0, row.side, a, b, r, &rn)) continue;
                g.es                          = rn.es;
                (arm ? g.qArm : g.qThigh)     = rn.q;
                (arm ? g.qArmOk : g.qThighOk) = rn.qOk;
            }

            g.wornLimbs = ObjectHold::WcWornLimbsOn();
            if (g.wornLimbs && a_actor && ObjectHold::WcWornLevel() >= 4) {
                g.reach    = ObjectHold::WcWornReachU();
                int pieces = 0, shapes = 0;
                g.wornSig  = WornSig(a_actor, pieces, shapes, ObjectHold::WcWornMixShare() > 0.f);
                g.hipRows  = ObjectHold::WcWornHipRowsOn();
                g.stepRule = ObjectHold::WcWornStepRule();
                g.capOwn   = ObjectHold::WcWornCapOwn();
            }
            g.hipStamp = GrabDiag::WcHipStamp(a_actor, &g.hipOutU, &g.hipReady);

            g.hipAll = a_actor && (ObjectHold::WcHipFitLevel() >= 1 || RigWorld::HugHipsFor(a_actor->GetFormID()) || ObjectHold::WcHipFitCoverOn());
            g.top1   = ObjectHold::WcHipTopRuleOn();
            g.buryS  = g.top1 ? ObjectHold::WcHipBuryScale() : 0.f;
            g.hugHash  = HugAsksOf(a_actor, a_wf, a_wf && a_wf->child, nullptr);
            g.hugReady = g.hugHash ? HugReadyOf(a_actor, true) : 0u;
            g.topByName = g.hugHash != 0 && ObjectHold::WcHipTopByNameOn();
            return g;
        }
        bool SameBits(float a_x, float a_y) { return std::memcmp(&a_x, &a_y, sizeof(float)) == 0; }
        bool SameLimbSig(const LimbSig& x, const LimbSig& y) {
            return x.level == y.level && x.route == y.route && x.fam == y.fam && SameBits(x.es, y.es) && SameBits(x.qArm, y.qArm) && x.qArmOk == y.qArmOk &&
                   SameBits(x.qThigh, y.qThigh) && x.qThighOk == y.qThighOk && SameBits(x.rb, y.rb) &&
                   x.wornLimbs == y.wornLimbs && SameBits(x.reach, y.reach) && x.wornSig == y.wornSig &&
                   x.hipRows == y.hipRows &&
                   x.stepRule == y.stepRule &&
                   x.capOwn == y.capOwn &&
                   x.hipStamp == y.hipStamp && x.hipReady == y.hipReady && SameBits(x.hipOutU, y.hipOutU) &&
                   x.hipAll == y.hipAll && x.top1 == y.top1 && SameBits(x.buryS, y.buryS) &&
                   x.hugHash == y.hugHash && x.hugReady == y.hugReady &&
                   x.topByName == y.topByName;
        }

        std::string LimbSigWhy(const LimbSig* a_was, const LimbSig& a_now) {
            const auto q = [](bool a_ok, float a_q) { return a_ok ? fmt::format("x{:.3f}", a_q) : std::string("-"); };
            if (!a_was) return fmt::format("wcLimbs {}: she had no limb World Collider", a_now.level);
            if (a_was->level != a_now.level) return fmt::format("wcLimbs level {} -> {}", a_was->level, a_now.level);
            if (a_was->fam != a_now.fam) return "her family changed";
            if (a_was->route != a_now.route) return "her template route changed";
            if (!SameBits(a_was->es, a_now.es)) return fmt::format("her ReScale es x{:.4f} -> x{:.4f}", a_was->es, a_now.es);
            if (a_was->qArmOk != a_now.qArmOk || !SameBits(a_was->qArm, a_now.qArm))
                return fmt::format("her upper-arm ReShape q {} -> {}", q(a_was->qArmOk, a_was->qArm), q(a_now.qArmOk, a_now.qArm));
            if (a_was->qThighOk != a_now.qThighOk || !SameBits(a_was->qThigh, a_now.qThigh))
                return fmt::format("her thigh ReShape q {} -> {}", q(a_was->qThighOk, a_was->qThigh), q(a_now.qThighOk, a_now.qThigh));
            if (!SameBits(a_was->rb, a_now.rb)) return fmt::format("her race bias x{:.3f} -> x{:.3f}", a_was->rb, a_now.rb);

            if (a_was->wornLimbs != a_now.wornLimbs) return fmt::format("wcWornLimbs {} -> {}", a_was->wornLimbs ? 1 : 0, a_now.wornLimbs ? 1 : 0);
            if (!SameBits(a_was->reach, a_now.reach)) return fmt::format("wcWornReachU {:.2f} -> {:.2f} (her limb armour fit)", a_was->reach, a_now.reach);
            if (a_was->wornSig != a_now.wornSig) return "what she wears changed (her limb armour fit)";
            if (a_was->hipRows != a_now.hipRows) return fmt::format("wcWornHipRows {} -> {}", a_was->hipRows ? 1 : 0, a_now.hipRows ? 1 : 0);
            if (a_was->stepRule != a_now.stepRule) return fmt::format("wcWornStepRule {} -> {} (her limb armour fit)", a_was->stepRule, a_now.stepRule);
            if (a_was->capOwn != a_now.capOwn) return fmt::format("wcWornCapOwn {} -> {} (her limb armour fit)", a_was->capOwn, a_now.capOwn);

            if ((a_was->hipStamp >> 31) != (a_now.hipStamp >> 31)) return fmt::format("wcHipFit {} -> {}", a_was->hipStamp >> 31, a_now.hipStamp >> 31);
            if (!SameBits(a_was->hipOutU, a_now.hipOutU)) return fmt::format("wcHipFitOutU {:.2f} -> {:.2f}", a_was->hipOutU, a_now.hipOutU);
            if (((a_was->hipStamp >> 30) & 1u) != ((a_now.hipStamp >> 30) & 1u))
                return fmt::format("wcHipFitCover {} -> {}", (a_was->hipStamp >> 30) & 1u, (a_now.hipStamp >> 30) & 1u);
            if (a_was->hipStamp != a_now.hipStamp)
                return fmt::format("her hip outline changed (ver {} -> {})", a_was->hipStamp & 0x3FFFFFFFu, a_now.hipStamp & 0x3FFFFFFFu);
            if (a_was->hipReady != a_now.hipReady)
                return fmt::format("the fit worker answered her hip rows (rows 0x{:X} -> 0x{:X})", a_was->hipReady, a_now.hipReady);

            if (a_was->hipAll != a_now.hipAll) return fmt::format("the hip fit for all four rows {} -> {}", a_was->hipAll ? 1 : 0, a_now.hipAll ? 1 : 0);
            if (a_was->top1 != a_now.top1) return fmt::format("wcHipTopRule {} -> {}", a_was->top1 ? 1 : 0, a_now.top1 ? 1 : 0);
            if (!SameBits(a_was->buryS, a_now.buryS)) return fmt::format("wcHipBuryScale {:.2f} -> {:.2f}", a_was->buryS, a_now.buryS);
            if (a_was->hugHash != a_now.hugHash) return a_now.hugHash ? "her hug rows changed (RWAPI v8 slot 21)" : "her hug rows ended (RWAPI v8 slot 21)";
            if (a_was->hugReady != a_now.hugReady) return fmt::format("the fit worker answered her named hug rows (0x{:X} -> 0x{:X})", a_was->hugReady, a_now.hugReady);
            if (a_was->topByName != a_now.topByName) return fmt::format("wcHipTopByName {} -> {} (her garment names rows of her thighs)", a_was->topByName ? 1 : 0, a_now.topByName ? 1 : 0);
            return "her limb signature changed";
        }

        __declspec(noinline) void CaptureLimbs(RE::Actor* a_actor, RE::NiAVObject* a_root, const WcData::FamilyData* a_wf, void* a_world, Prep& p) {
            auto L     = std::make_unique<LimbSet>();
            L->famKey  = a_wf->key;
            L->sig     = LimbSigOf(a_actor, a_wf, kRouteData);

            L->wornText = !L->sig.wornLimbs       ? std::string("skin size (wcWornLimbs 0)")
                        : p.tgeo.worn.level < 4   ? fmt::format("skin size (wcWorn {}: her limbs' armour fit is wcWorn 4's)", p.tgeo.worn.level)
                        : !p.tgeo.worn.data       ? std::string("skin size (wcWornData 0: no armour fit on her data rows)")
                                                  : std::string("skin size - her armour fit did not reach her limbs");
            const bool  keep   = ObjectHold::WcBodyKeepOffsetOn();
            std::string wcPad;
            const bool  mapper = ObjectHold::WcPoseMapperOn() && !a_wf->child;
            const float scale  = ObjectHold::WcBodyScale();

            std::vector<RigWorld::HugAsk> hugAsks;
            HugAsksOf(a_actor, a_wf, a_wf->child, &hugAsks);
            std::string hugTxtL;
            std::vector<HugTook> hugTookL;
            for (int i = 0; i < kLimbs; ++i) {
                LimbBody&           b  = L->body[i];
                const LimbDef&      d  = kLimbDef[static_cast<std::size_t>(i)];
                const char*         nm = GrabDiag::SlotNodeName(d.slot, d.left);
                const WcData::Bone* bo = WcData::BoneOf(*a_wf, d.slot, d.left);
                if (!nm || !bo) {
                    b.why = "her family's table has no row on this bone";
                    continue;
                }
                RE::NiAVObject* n = a_root->GetObjectByName(RE::BSFixedString(nm));
                if (!n) {
                    b.why = fmt::format("her skeleton has no '{}'", nm);
                    continue;
                }
                b.ride.reset(n);

                std::string gateNames;
                int         gateBuried   = 0;
                const char* gateNamedTop = nullptr;
                if (L->sig.topByName && d.slot == 8)
                    for (int r = 0; r < bo->count; ++r) {
                        const WcData::Row& row = a_wf->rows[bo->first + r];
                        if (row.owner != CapsuleDescriptor::BodyPart::None) continue;
                        const std::uint32_t hc = V8Rule::HugClassOf(d.slot, 0, row.side, false, ThighRankOf(a_wf, bo->first + r), a_wf->child);
                        if (hc && HugAskFor(hugAsks, row.roleId)) gateNames += fmt::format("{}{}", gateNames.empty() ? "" : " + ", row.roleId);
                    }
                std::unique_ptr<HerList> floorList;
                for (int r = 0; r < bo->count && b.nCaps < WcData::kMaxRowsPerBone; ++r) {
                    const WcData::Row& row = a_wf->rows[bo->first + r];
                    if (row.owner != CapsuleDescriptor::BodyPart::None) continue;
                    LimbCap c;
                    std::memcpy(c.a, row.a, sizeof c.a);
                    std::memcpy(c.b, row.b, sizeof c.b);
                    c.r    = row.r;
                    c.role = row.roleId;

                    const int           hs      = HipSlotOf(a_wf, bo->first + r);

                    const int               trank = d.slot == 8 ? ThighRankOf(a_wf, bo->first + r) : -1;
                    const std::uint32_t     hcls  = hugAsks.empty() ? 0u : V8Rule::HugClassOf(d.slot, 0, row.side, false, trank, a_wf->child);
                    const RigWorld::HugAsk* hask  = hcls ? HugAskFor(hugAsks, row.roleId) : nullptr;
                    const int               hslot = hask ? V8Rule::NamedHipSlot(hcls, row.side, hs, -1, trank) : -1;

                    const int               skind = (hask && V8Rule::SkinFitAllowed(ObjectHold::RwHugRowsFitLevel())) ? V8Rule::SkinKindOf(hcls, FamMale(a_wf)) : 0;
                    const bool              hfit  = hask && V8Rule::FitAllowed(ObjectHold::RwHugRowsFitLevel(), hslot, false) && skind == 0;
                    const bool          top1    = hs >= 0 && L->sig.top1 && HipTopOf(a_wf, bo->first + r) && !hask;
                    const bool          hipNote = hs >= 0 && (ObjectHold::WcHipFitLevel() >= 1 || RigWorld::HugHipsFor(a_actor->GetFormID()) || top1 ||
                                                              ObjectHold::WcHipFitCoverOn());
                    GrabDiag::WcRowNote hn;

                    BodyDiskCore::SkinFloor sfl;
                    const char*             sfn = nullptr;
                    if (SkinFloorWanted(skind)) {
                        if (!floorList) {
                            floorList = std::make_unique<HerList>();
                            ReadNeck(static_cast<RE::hkpRigidBody*>(GrabDiag::SlotBodyRaw(a_actor, d.slot, d.left)), *floorList);
                            BodyFollowUp(a_actor, d.slot, d.left, *floorList);
                        }
                        sfl = SkinFloorOfList(*floorList, row.a, row.b, a_actor);
                        sfn = sfl.child >= 0 ? FloorNameOf(CapsuleDescriptor::PeekNewFamilyOf(a_actor), d.slot, d.left, sfl.child) : nullptr;
                    }
                    if (!GrabDiag::WcRowSize(a_actor, d.slot, row.region, 0, row.side, c.a, c.b, c.r, (hipNote || hask) ? &hn : nullptr, (hfit && hslot >= 0) ? hslot : hs,
                                             row.roleId, top1, hfit, hask ? V8Rule::OutUOf(hask->insetU) : 0.f, skind, skind ? ObjectHold::RwHugFitStyle() : 0, hcls,
                                             row.roleId, sfl.r, sfn, (ObjectHold::WcEpFitOn() && !a_wf->child) ? bo->first + r : -1)) {
                        b.why = "no actor";
                        break;
                    }
                    c.r *= scale;

                    const float dd[3] = { c.b[0] - c.a[0], c.b[1] - c.a[1], c.b[2] - c.a[2] };
                    bool        ok    = std::isfinite(c.r) && c.r >= 0.2f && c.r < 40.f && Len(dd) >= WcCoreFit::kMinCapLenU;
                    for (int k = 0; k < 3; ++k) ok = ok && std::isfinite(c.a[k]) && std::isfinite(c.b[k]);
                    if (!ok || Len(c.a) > 80.f || Len(c.b) > 80.f) {
                        b.skipped += fmt::format("{}'{}' (r {:.2f})", b.skipped.empty() ? "" : ", ", row.roleId, c.r);
                        continue;
                    }
                    c.hipSlot = hs;
                    c.hug     = hask != nullptr;
                    c.hugLast = hask && (hn.hipLast || hn.skinLast);
                    c.nameBury = top1 && !gateNames.empty();
                    if (c.nameBury) ++gateBuried;
                    if (!gateNames.empty() && hask && HipTopOf(a_wf, bo->first + r)) gateNamedTop = row.roleId;
                    if (hask) hugTxtL += fmt::format("{}{}", hugTxtL.empty() ? "" : " | ", HugRowText(row.roleId, hcls, hask->insetU, hslot, hfit, hn, c.r));
                    if (hask) HugTookAdd(hugTookL, row.roleId, hcls, hslot, hfit, hn);
                    c.hipRank = static_cast<std::int8_t>(HipRankOf(a_wf, bo->first + r));
                    if (top1) {
                        c.top1 = true;
                        std::memcpy(c.baseA, c.a, sizeof c.baseA);
                        std::memcpy(c.baseB, c.b, sizeof c.baseB);
                        c.baseR = c.r;
                        BuryCap(c.a, c.b, c.r, L->sig.buryS);
                    }
                    if (hipNote) {
                        const float es = hn.es > 0.f ? hn.es : 1.f;
                        if (hn.hipPadOk)
                            wcPad += fmt::format("{}{} {}{} data {:+.2f}/{:+.2f} now {:+.2f}/{:+.2f}", wcPad.empty() ? "" : " | ", row.side, row.roleId,
                                                 hn.hipFit ? "*" : "", hn.hipPad[0] * es, hn.hipPad[1] * es, hn.hipPad[2] * es, hn.hipPad[3] * es);
                        else
                            wcPad += fmt::format("{}{} {} ({})", wcPad.empty() ? "" : " | ", row.side, row.roleId, hn.hipWhy ? hn.hipWhy : "no outline measure");
                    }
                    b.cap[b.nCaps++] = c;
                }
                if (!gateNames.empty() && TestSeq::Running()) {
                    const char* an = a_actor->GetName();
                    logger::info("WCBODY HIPGATE {:08X} '{}' {} thigh (wcHipTopByName 1): her garment NAMES {} on this thigh - {}", a_actor->GetFormID(), an ? an : "?",
                                 d.left ? "L" : "R", gateNames,
                                 gateNamedTop ? fmt::format("her {} is NAMED: it stands at her skin (fitted at its inset, never grown, never buried) - the gate leaves it", gateNamedTop)
                                 : gateBuried ? fmt::format("her un-named WcThighPart1 stays BURIED (x{:.2f}) - never ReFit onto that garment's mesh (by name)", L->sig.buryS)
                                              : std::string("no un-named WcThighPart1 under wcHipTopRule on this thigh (nothing for the gate)"));
                }

                if (RE::NiAVObject* bn = GrabDiag::FindBodyNode(a_actor, nm)) {
                    const std::uint32_t w = WordOfBodyOn(bn), layer = w & 0x7Fu, part = (w >> 8) & 0x1Fu;
                    if (w && (layer == 8u || layer == 32u || layer == 33u) && part && (w >> 16) == p.group) {
                        b.bipedPart = part;
                        L->mask[d.row] |= 1u << part;
                    }
                }

                Offset o;
                if (void* hk = GrabDiag::SlotBodyRaw(a_actor, d.slot, d.left); hk && OffsetOn(hk, n, o)) {
                    b.off  = o;
                    b.from = 0;
                }
                Offset     k;
                const bool kept = KeptOffset(a_actor, d.slot, d.left, k.R, k.P);
                if (keep && kept) {
                    b.off  = k;
                    b.from = 1;
                } else if (mapper && !kept && BodyStateNow(n, a_world) == 0) {
                    float       aR[9], aT[3];
                    const float s = n->world.scale;
                    if (ArmIK::ConfAFromBOf(a_actor->GetFormID(), nm, aR, aT) && s > 0.01f && std::isfinite(s)) {
                        std::memcpy(b.off.R, aR, sizeof aR);
                        for (int c = 0; c < 3; ++c) b.off.P[c] = aT[c] * s;
                        b.from = 2;
                    }
                }
                if (b.from == kLimbFromNone) b.why = "no offset: her ragdoll body there is unreadable, none is kept and her skeleton's mapper has none";
                else if (!b.nCaps && b.why.empty()) b.why = "every row of it was left out by the validity test";
            }
            if (!wcPad.empty()) {
                const char* nm = a_actor->GetName();
                if (TestSeq::Running()) logger::info("WCPAD {:08X} '{}' (her naked hip outline, game u; p50 / p90 of the padding at her side - + = the row stands OUT over her outline; "
                             "* = fitted by wcHipFit 1, allowance {:.2f} bind u): {}",
                             a_actor->GetFormID(), nm ? nm : "?", ObjectHold::WcHipFitOutU(), wcPad);
            }

            L->sig.hipStamp = GrabDiag::WcHipStamp(a_actor, &L->sig.hipOutU, &L->sig.hipReady);

            L->sig.hugReady = L->sig.hugHash ? HugReadyOf(a_actor, true) : 0u;
            SayHugRows(a_actor, "her limbs", hugTxtL);
            HugTookCommit(a_actor, true, L->sig.hugHash, hugTookL);
            p.limbs = std::move(L);
        }

        bool Prepare(RE::Actor* a_actor, RE::NiAVObject* a_root, Prep& p, std::string& a_why) {
            p.root3D = a_root;
            p.rootHold.reset(a_root);
            for (int k = 0; k < kBodies; ++k) {
                auto* n = a_root->GetObjectByName(RE::BSFixedString(kDef[k].node));
                if (!n) {
                    a_why = fmt::format("her skeleton has no '{}'", kDef[k].node);
                    g_noBone[a_actor->GetFormID()] = NoBone{ a_root, kDef[k].node };
                    return false;
                }
                p.ride[k].reset(n);
            }
            if (!g_noBone.empty()) g_noBone.erase(a_actor->GetFormID());

            auto* cell  = a_actor->GetParentCell();
            auto* world = cell ? cell->GetbhkWorld() : nullptr;

            p.group = 0;
            for (int k : { 4, 1 }) {
                if (p.group) break;
                if (auto* bn = GrabDiag::FindBodyNode(a_actor, kDef[k].node))
                    if (const std::uint32_t w = WordOfBodyOn(bn); w >> 16) {
                        p.group = w >> 16;
                        p.groupNode.reset(bn);
                    }
            }
            if (!p.group) { a_why = "her trunk carries no ragdoll body yet (no group to carry)"; return false; }

            for (auto& m : p.mask) m = 0;
            p.maskTxt.clear();
            p.missing.clear();
            for (int k = 0; k < kBodies; ++k) {
                auto* bn = GrabDiag::FindBodyNode(a_actor, kDef[k].node);
                const std::uint32_t w = WordOfBodyOn(bn);
                const std::uint32_t layer = w & 0x7Fu, part = (w >> 8) & 0x1Fu;
                if (!bn || !w) { p.missing += fmt::format(" {} (no ragdoll body)", kDef[k].label); continue; }
                if ((layer != 8u && layer != 32u && layer != 33u) || !part || (w >> 16) != p.group) {
                    p.missing += fmt::format(" {} (not her biped body: layer {} part {})", kDef[k].label, layer, part);
                    continue;
                }
                p.mask[kDef[k].region] |= 1u << part;
                p.maskTxt += fmt::format(" {}={}", kDef[k].label, part);
            }
            p.male  = IsMale(a_actor);
            p.beast = GrabDiag::IsBeastActorForNames(a_actor);
            const bool wearer = PpbBreast::Softbody::HasBreastWorldCollider(a_actor->GetFormID());
            if (!Capture(a_actor, p.male, p.beast, wearer, p.geo, a_why)) return false;
            for (int k = 0; k < kBodies; ++k)
                if (!OffsetOf(a_actor, k, p.ride[k].get(), p.off[k])) {
                    a_why = fmt::format("her {} ragdoll body's pose is unreadable (or 60 u off her '{}')", kDef[k].label, kDef[k].node);
                    return false;
                }

            if (p.geo.neck) {
                std::string why;
                auto* nn = a_root->GetObjectByName(RE::BSFixedString(kDef[kNeck].node));
                auto* bn = GrabDiag::FindBodyNode(a_actor, kDef[kNeck].node);
                const std::uint32_t w = WordOfBodyOn(bn), layer = w & 0x7Fu, part = (w >> 8) & 0x1Fu;
                if (!nn) why = fmt::format("her skeleton has no '{}'", kDef[kNeck].node);
                else if (!bn || !w) why = "her neck carries no ragdoll body";
                else if ((layer != 8u && layer != 32u && layer != 33u) || (w >> 16) != p.group)
                    why = fmt::format("her neck body is not her biped body (layer {} part {} group 0x{:04X})", layer, part, w >> 16);
                else if (!OffsetOf(a_actor, kNeck, nn, p.off[kNeck]))
                    why = fmt::format("her neck ragdoll body's pose is unreadable (or 60 u off her '{}')", kDef[kNeck].node);
                if (why.empty()) {
                    p.ride[kNeck].reset(nn);
                    p.neckPart   = part;
                    p.neckFrom   = 0;
                    p.maskNoNeck = p.mask[kDef[kNeck].region];
                    p.mask[kDef[kNeck].region] |= 1u << part;
                    p.mask[PPBWC::kRegionNeck] = 1u << part;
                    p.maskTxt += fmt::format(" neck={}", part);
                } else {
                    p.geo.neck    = false;
                    p.geo.neckWhy = why;
                }
            }

            if (ObjectHold::WcBodyKeepOffsetOn()) {
                p.kept = 0;
                for (int k = 0; k < kBodies; ++k) {
                    Offset o;
                    if (KeptOffset(a_actor, kDef[k].slot, false, o.R, o.P)) {
                        p.off[k] = o;
                        ++p.kept;
                        p.offFrom[k] = 1;
                    }
                }

                if (p.geo.neck) {
                    Offset o;
                    if (KeptOffset(a_actor, kDef[kNeck].slot, false, o.R, o.P)) {
                        p.off[kNeck] = o;
                        p.neckFrom   = 1;
                        p.offFrom[kNeck] = 1;
                    } else if (KeptOffset(a_actor, kDef[1].slot, false, o.R, o.P) && BodyStateNow(p.ride[kNeck].get(), world) == 0) {
                        const Pose ps = PoseOf(p.ride[1].get()), pn = PoseOf(p.ride[kNeck].get());
                        float d[3];
                        E::MulVec(ps.R, o.P, d);
                        Offset f;
                        E::MulVecT(pn.R, d, f.P);
                        p.off[kNeck] = f;
                        p.neckFrom   = 2;
                        p.offFrom[kNeck] = 3;
                    }
                }
            }

            if (ObjectHold::WcPoseMapperOn()) {
                bool                                 unk = false;
                const CapsuleDescriptor::FamilyDesc* mf  = CapsuleDescriptor::NewFamilyOf(a_actor, &unk);
                if (mf && (mf->famFlags & CapsuleDescriptor::kFamRtBaked) && !(mf->famFlags & CapsuleDescriptor::kFamChild))
                    for (int k = 0; k < kAll; ++k) {
                        if (p.offFrom[k] != 0 || (k == kNeck && !p.geo.neck) || !p.ride[k] || BodyStateNow(p.ride[k].get(), world) != 0) continue;
                        Offset kept;
                        if (KeptOffset(a_actor, kDef[k].slot, false, kept.R, kept.P)) continue;
                        float aR[9], aT[3];
                        if (!ArmIK::ConfAFromBOf(a_actor->GetFormID(), kDef[k].node, aR, aT)) continue;
                        const float s = p.ride[k]->world.scale;
                        if (!(s > 0.01f) || !std::isfinite(s)) continue;
                        std::memcpy(p.off[k].R, aR, sizeof aR);
                        for (int c = 0; c < 3; ++c) p.off[k].P[c] = aT[c] * s;
                        p.offFrom[k] = 2;
                    }
            }

            if (p.geo.chestProud != 0.f) FitChest(a_actor, p.male, p.beast, p.ride[1].get(), p.off[1], p.geo);

            const CapsuleDescriptor::FamilyDesc* df = CapsuleDescriptor::DescOf(a_actor);
            p.geo.famKey = df ? df->key : "unknown";
            p.geo.dataWhy.clear();
            const WcData::FamilyData* wf   = DataFamilyOf(a_actor);
            std::string               dwhy;
            const bool                data = wf && CaptureData(a_actor, wf, p.geo.wearer, p.tgeo, dwhy);

            if (g_limbsNow > 0 && data) CaptureLimbs(a_actor, a_root, wf, world, p);

            if (p.geo.worn.level > 0 && !data) {
                const bool async = ObjectHold::WcWornAsyncOn(), reuse = ObjectHold::WcWornReuseOn();
                if (async || reuse || p.geo.worn.level >= 4) FitWornB26(a_actor, p, p.geo, async, reuse);
                else FitWorn(a_actor, p);
            }
            if (data) {
                p.route = kRouteData;
                if (p.tgeo.neck && !p.geo.neck) {
                    p.tgeo.neck    = false;
                    p.tgeo.neckWhy = p.geo.neckWhy;
                }
                if (p.tgeo.chestProud != 0.f) FitChest(a_actor, p.male, p.beast, p.ride[1].get(), p.off[1], p.tgeo);

                if (p.tgeo.worn.level >= 4 && p.tgeo.worn.data) FitWornB26(a_actor, p, p.tgeo, ObjectHold::WcWornAsyncOn(), ObjectHold::WcWornReuseOn());
            }

            if (ObjectHold::WcBodyLogOn()) {
                const auto t0 = std::chrono::steady_clock::now();
                for (auto& b : (data ? p.tgeo : p.geo).body) WcCoreFit::Measure(b);
                p.measureUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            }
            if (!data) {
                p.route = kRouteLegacy;
                if (wf) p.geo.dataWhy = dwhy;
                p.tgeo = p.geo;
            }
            return true;
        }

        bool HasBodies(const Set& s) {
            for (auto* b : s.body) if (b) return true;
            return false;
        }

        template <class T>
        void RetireRefs(T& a_x) {
            bool any = static_cast<bool>(a_x.rootHold) || static_cast<bool>(a_x.groupNode);
            for (const auto& n : a_x.ride) any = any || static_cast<bool>(n);
            if (a_x.limbs)
                for (const auto& lb : a_x.limbs->body) any = any || static_cast<bool>(lb.ride);
            if (!any || !FrameLanes::HeldListOn()) return;
            FrameLanes::HeldTree t;
            t.root = std::move(a_x.rootHold);
            for (auto& n : a_x.ride) t.Take(n);
            t.Take(a_x.groupNode);
            if (a_x.limbs)
                for (auto& lb : a_x.limbs->body) t.Take(lb.ride);
            FrameLanes::DeferRelease(std::move(t));
        }

        void RetireLimbRefs(LimbSet& a_l) {
            bool any = false;
            for (const auto& lb : a_l.body) any = any || static_cast<bool>(lb.ride);
            if (!any || !FrameLanes::HeldListOn()) return;
            FrameLanes::HeldTree t;
            for (auto& lb : a_l.body) t.Take(lb.ride);
            FrameLanes::DeferRelease(std::move(t));
        }

        std::size_t DropLimbTemplates(LimbSet& a_l) {
            std::size_t n = 0;
            for (auto& lb : a_l.body) {
                n += (lb.tpl ? 1u : 0u) + lb.spare.size();
                lb.tpl     = nullptr;
                lb.tplCaps = 0;
                lb.spare.clear();
                n += (lb.twin ? 1u : 0u) + lb.twinSpare.size();
                lb.twin     = nullptr;
                lb.twinCaps = 0;
                lb.twinMask = 0;
                lb.twinSpare.clear();
                lb.hipWhole = false;
                lb.posed  = false;
                lb.poseOk = false;
            }
            g_limbDropped += n;
            g_leaked += n;
            return n;
        }
        void LimbGhostsDrop(Set& s);

        __declspec(noinline) std::size_t DropLimbs(Set& s) {
            if (!s.limbs) return 0;
            LimbGhostsDrop(s);
            const std::size_t n = DropLimbTemplates(*s.limbs);
            RetireLimbRefs(*s.limbs);
            s.limbs.reset();
            return n;
        }

        __declspec(noinline) void AdoptLimbs(Set& s, Prep& p) {
            if (!p.limbs || g_limbsNow <= 0) {
                DropLimbs(s);
                return;
            }
            g_limbsLive = true;
            if (!s.limbs) {
                s.limbs = std::move(p.limbs);
                return;
            }
            LimbSet& dst = *s.limbs;
            LimbSet& src = *p.limbs;
            for (int i = 0; i < kLimbs; ++i) {
                LimbBody& sb = dst.body[i];
                LimbBody& pb = src.body[i];
                std::swap(sb.ride, pb.ride);
                sb.off       = pb.off;
                sb.from      = pb.from;
                sb.bipedPart = pb.bipedPart;
                sb.nCaps     = pb.nCaps;
                for (int c = 0; c < WcData::kMaxRowsPerBone; ++c) sb.cap[c] = pb.cap[c];
                sb.skipped = pb.skipped;
                sb.why     = pb.why;
                sb.glT0    = 0.0;
                sb.speedU  = 1e9f;
            }
            for (int r = 0; r < kLimbRegionCount; ++r) dst.mask[r] = src.mask[r];
            dst.sig    = src.sig;
            dst.famKey = src.famKey;
            dst.wornText = src.wornText;
            dst.seat   = true;
        }

        void Adopt(Set& s, Prep& p) {
            s.root3D = p.root3D;
            std::swap(s.rootHold, p.rootHold);
            for (int k = 0; k < kAll; ++k) std::swap(s.ride[k], p.ride[k]);
            std::swap(s.groupNode, p.groupNode);
            s.geo   = p.geo;
            for (int k = 0; k < kAll; ++k) {
                s.off[k]     = p.off[k];
                s.offFrom[k] = p.offFrom[k];
            }
            s.group = p.group;
            for (int r = 0; r < kRegions; ++r) s.mask[r] = p.mask[r];
            s.male       = p.male;
            s.beast      = p.beast;
            s.neckPart   = p.neckPart;
            s.generation = ++g_gen[s.id];
            s.seat       = true;

            s.route = p.route;
            if (p.route == kRouteData) s.tgeo = std::move(p.tgeo);
            else s.tgeo = s.geo;
            if (p.limbs || s.limbs) AdoptLimbs(s, p);
        }

        std::uint64_t                                 g_tplNew = 0, g_tplDropped = 0, g_tplRewritten = 0, g_tplReused = 0;
        std::unordered_map<RE::FormID, std::size_t>   g_wcpcwSaid;
        struct TplDesc {
            E::BodyDesc                       d;
            std::vector<std::array<float, 3>> exA, exB;
            std::vector<float>                exR;
            int                               n{ 0 };
        };

        void TemplateOf(const Geometry& g, int k, std::uint32_t a_group, TplDesc& t, std::uint32_t a_take = ~0u) {
            const auto&  caps = g.body[k].caps;
            const bool   all  = a_take == ~0u;
            int          tk[32];
            const int    nt   = all ? 0 : V7Rule::TakeList(a_take, static_cast<int>(caps.size()), tk);
            const auto   at   = [&](int a_j) { return all ? a_j : tk[a_j]; };
            E::BodyDesc& d    = t.d;
            d.customEnds = true;
            for (int c = 0; c < 3; ++c) {
                d.endA[c] = caps[static_cast<size_t>(at(0))].a[c] * kSkyrimToHavok;
                d.endB[c] = caps[static_cast<size_t>(at(0))].b[c] * kSkyrimToHavok;
            }
            if (const WcCoreFit::WornMadeCap* m = WornMadeOf(g, k, at(0)))
                for (int c = 0; c < 3; ++c) {
                    d.endA[c] = m->a[c] * kSkyrimToHavok;
                    d.endB[c] = m->b[c] * kSkyrimToHavok;
                }
            d.radiusM = WornR(g, k, static_cast<size_t>(at(0))) * kSkyrimToHavok;

            const int n = all ? static_cast<int>(caps.size()) : nt;
            const int nx = (n > 1 ? n - 1 : 0) + (all ? WornShellN(g, k) : 0);
            auto& exA = t.exA;
            auto& exB = t.exB;
            auto& exR = t.exR;
            exA.assign(static_cast<size_t>(nx), {});
            exB.assign(static_cast<size_t>(nx), {});
            exR.assign(static_cast<size_t>(nx), 0.f);
            for (int i = 1; i < n; ++i) {
                const int ci = at(i);
                for (int c = 0; c < 3; ++c) {
                    exA[i - 1][c] = caps[static_cast<size_t>(ci)].a[c] * kSkyrimToHavok;
                    exB[i - 1][c] = caps[static_cast<size_t>(ci)].b[c] * kSkyrimToHavok;
                }
                if (const WcCoreFit::WornMadeCap* m = WornMadeOf(g, k, ci))
                    for (int c = 0; c < 3; ++c) {
                        exA[i - 1][c] = m->a[c] * kSkyrimToHavok;
                        exB[i - 1][c] = m->b[c] * kSkyrimToHavok;
                    }
                exR[i - 1] = WornR(g, k, static_cast<size_t>(ci)) * kSkyrimToHavok;
            }
            for (int s = 0, s0 = n > 1 ? n - 1 : 0; s0 + s < nx; ++s) {
                const WcCoreFit::WornMadeCap& sc = g.worn.shell[static_cast<size_t>(s)];
                for (int c = 0; c < 3; ++c) {
                    exA[s0 + s][c] = sc.a[c] * kSkyrimToHavok;
                    exB[s0 + s][c] = sc.b[c] * kSkyrimToHavok;
                }
                exR[s0 + s] = sc.r * kSkyrimToHavok;
            }
            d.nExtra             = nx;
            d.extraA             = nx > 0 ? reinterpret_cast<const float(*)[3]>(exA.data()) : nullptr;
            d.extraB             = nx > 0 ? reinterpret_cast<const float(*)[3]>(exB.data()) : nullptr;
            d.extraR             = nx > 0 ? exR.data() : nullptr;
            d.massKg             = 1.f;
            d.comAtOrigin        = true;
            d.inertiaIsoKgM2     = 0.01f;
            d.keyframed          = true;
            d.filterInfo         = BodyWordOf(k, a_group);
            d.maxLinearVelocity  = kMaxLinMS;
            d.maxAngularVelocity = kMaxAngRS;
            t.n                  = 1 + nx;
        }

        const WcData::FamilyData* FamilyOfKey(const char* a_key) {
            for (int i = 0; a_key && i < WcData::kFamilyCount; ++i)
                if (WcData::kFamilies[i].key == a_key) return &WcData::kFamilies[i];
            return nullptr;
        }

        std::uint32_t HipCoreWord(std::uint32_t a_group) { return V7Rule::Word56(V7Rule::HipPart(false, RigWorld::TagBOn()), a_group); }
        static_assert(V7Rule::Word56(21u, 0x1234u) == (PPBWC::kLayer | (PPBWC::kPartTorso << 8) | (0x1234u << 16)),
                      "an untagged hip word = her torso word (CoreWordOf's formula for a non-neck body), bit for bit");

        std::uint32_t CoreBodyWordOf(const Set& s, int k) { return s.hipWhole[k] ? HipCoreWord(s.group) : BodyWordOf(k, s.group); }

        std::uint32_t HipCapMaskOf(const Set& s, int k) {
            if (!(g_hipKey & V7Rule::kHipCore) || (k != 3 && k != 4) || s.route != kRouteData || !s.tgeo.data) return 0u;
            const WcData::FamilyData* wf = FamilyOfKey(s.tgeo.famKey);
            if (!wf || wf->child || WornShellN(s.tgeo, k) > 0) return 0u;
            const int           slot = kDef[k].slot;
            const WcData::Bone* bo   = WcData::BoneOf(*wf, slot, false);
            const auto&         caps = s.tgeo.body[k].caps;
            if (!bo || caps.empty() || caps.size() > 32u) return 0u;
            std::uint32_t m = 0;
            for (std::size_t c = 0; c < caps.size(); ++c)
                for (int i = 0; i < bo->count; ++i) {
                    const WcData::Row& row = wf->rows[bo->first + i];
                    if (caps[c].kind != row.roleId) continue;
                    const int owner = row.owner == CapsuleDescriptor::BodyPart::None ? 0 : row.owner == CapsuleDescriptor::BodyPart::Breast ? 1
                                    : row.owner == CapsuleDescriptor::BodyPart::Butt ? 2 : -1;
                    if (owner >= 0 && (V7Rule::HipClass(slot, owner, (row.flags & WcData::kGrowShare) != 0, row.side, -1) & g_hipKey & V7Rule::kHipCore))
                        m |= 1u << c;
                    break;
                }
            return m;
        }

        void TplLists(const TplDesc& t, std::vector<std::array<float, 3>>& ra, std::vector<std::array<float, 3>>& rb, std::vector<float>& rr) {
            const auto nc = static_cast<std::size_t>(t.n);
            ra.assign(nc, {});
            rb.assign(nc, {});
            rr.assign(nc, 0.f);
            for (int c = 0; c < 3; ++c) {
                ra[0][static_cast<std::size_t>(c)] = t.d.endA[c];
                rb[0][static_cast<std::size_t>(c)] = t.d.endB[c];
            }
            rr[0] = t.d.radiusM;
            for (std::size_t i = 1; i < nc; ++i) {
                ra[i] = t.exA[i - 1];
                rb[i] = t.exB[i - 1];
                rr[i] = t.exR[i - 1];
            }
        }

        template <class SpareT>
        void* NoLeakTemplate(const TplDesc& t, void* a_old, int a_oldN, std::vector<SpareT>& a_spare, int& a_made, int& a_rewritten, int& a_reused) {
            std::vector<std::array<float, 3>> ra, rb;
            std::vector<float>                rr;
            TplLists(t, ra, rb, rr);
            const auto rewrite = [&](void* a_bhk) {
                void* hk = a_bhk ? E::HkOf(a_bhk) : nullptr;
                return hk != nullptr && E::RewriteCapsules(hk, t.n, reinterpret_cast<const float(*)[3]>(ra.data()), reinterpret_cast<const float(*)[3]>(rb.data()),
                                                           rr.data());
            };
            void* use = nullptr;
            if (a_old && a_oldN == t.n && rewrite(a_old)) {
                use = a_old;
                ++a_rewritten;
            } else {
                for (auto it = a_spare.begin(); it != a_spare.end(); ++it)
                    if (it->n == t.n && rewrite(it->bhk)) {
                        use = it->bhk;
                        a_spare.erase(it);
                        ++a_reused;
                        break;
                    }
                if (!use && (use = E::CreateCapsuleBodyDetached(t.d)) != nullptr) ++a_made;
                if (a_old) a_spare.push_back(SpareT{ a_old, a_oldN });
            }
            if (use) E::SetFilterWord(E::HkOf(use), t.d.filterInfo);
            return use;
        }

        __declspec(noinline) void* MakeHipTwin(Set& s, int k, std::uint32_t a_mask, int& a_made, int& a_rewritten, int& a_reused) {
            void* const old  = s.twin[k];
            const int   oldN = s.twinCaps[k];
            if (!a_mask) {
                if (old) s.twinSpare[k].push_back(Set::Spare{ old, oldN });
                s.twin[k]     = nullptr;
                s.twinCaps[k] = 0;
                s.twinMask[k] = 0;
                return nullptr;
            }
            TplDesc t;
            TemplateOf(s.tgeo, k, s.group, t, a_mask);
            t.d.filterInfo  = HipCoreWord(s.group);
            void* const use = NoLeakTemplate(t, old, oldN, s.twinSpare[k], a_made, a_rewritten, a_reused);
            s.twin[k]       = use;
            s.twinCaps[k]   = use ? t.n : 0;
            s.twinMask[k]   = use ? a_mask : 0u;
            if (use) ++s.twinStamp[k];
            return use;
        }

        __declspec(noinline) void HipTwinRefused(const Set& s, const char* a_body) {
            logger::warn("WCBODY HIPAB {:08X} '{}': her {} hip twin could NOT be made (Engine::CreateCapsuleBodyDetached) - its rows stay in her {} template "
                         "(one body, today's word) until the next re-make", s.id, s.name, a_body, a_body);
        }

        std::string HipCoreText(const Set& s) {
            std::string t;
            for (int k = 3; k <= 4; ++k) {
                const std::uint32_t m = s.twin[k] ? s.twinMask[k] : (s.hipWhole[k] ? ~0u : 0u);
                if (!m) continue;
                const auto& caps = s.tgeo.body[k].caps;
                std::string rows;
                for (std::size_t c = 0; c < caps.size() && c < 32u; ++c)
                    if ((m >> c) & 1u) rows += fmt::format("{}{}", rows.empty() ? "" : " + ", caps[c].kind ? caps[c].kind : "?");
                t += fmt::format("{}{} {} -> {} (part {})", t.empty() ? "" : "; ", kDef[k].label, rows, s.twin[k] ? "its own body" : "the whole body",
                                 V7Rule::HipPart(false, RigWorld::TagBOn()));
            }
            return t.empty() ? std::string() : fmt::format(" | hip B (wcHipTagB 0x{:X}): {}", g_hipKey, t);
        }

        std::string LimbHipText(const LimbSet& L) {
            std::string t;
            for (int i = 0; i < kLimbs; ++i) {
                const LimbBody&     b = L.body[i];
                const std::uint32_t m = b.twin ? b.twinMask : (b.hipWhole ? ~0u : 0u);
                if (!m) continue;
                std::string rows;
                for (int c = 0; c < b.nCaps && c < 32; ++c)
                    if ((m >> c) & 1u) rows += fmt::format("{}{}", rows.empty() ? "" : " + ", b.cap[c].role ? b.cap[c].role : "?");
                t += fmt::format("{}{} {} -> {}", t.empty() ? "" : "; ", LimbName(i), rows, b.twin ? "its own body" : "the whole body");
            }
            return t.empty() ? std::string()
                             : fmt::format(" | hip B (wcHipTagB 0x{:X}): {} (part {})", g_hipKey, t, V7Rule::HipPart(true, RigWorld::TagBOn()));
        }

        __declspec(noinline) void KidsEdgeSay(int a_now, int a_was) {
            logger::info("WCKIDS: pcwKids {} (was {}) - {}", a_now, a_was,
                         a_now <= 0   ? "out: no child carries a World Collider, none stands in a PCW (stage 2c exactly)"
                         : a_now == 1 ? "SHADOW: a covered child's World Collider templates from her family's RT rows, posed + receipted (+ her yellow ghosts at "
                                        "wcGhostViz 1), offered to NO world - never an armour fit, a breast / butt row or the mapper pose on a child"
                         : a_now == 2 ? "children IN the PCW, as adults: her own PCW when a rig leases her, her templates in her neighbours' PCWs - never an "
                                        "armour fit, a breast / butt row or the mapper pose on a child"
                                      : "children IN the PCW, as adults + a child PPB does not drive as a crowd stand-in (pcwCreatures 2; his choice) - never an "
                                        "armour fit, a breast / butt row or the mapper pose on a child");
        }

        __declspec(noinline) void KidReceipt(const Set& s) {
            auto* a = RE::TESForm::LookupByID<RE::Actor>(s.id);
            if (!a || !PpbApi::IsChildActor(a)) return;
            int bodies = 0, caps = 0;
            for (int k = 0; k < kAll; ++k) {
                if (!s.body[k]) continue;
                ++bodies;
                caps += s.tplCaps[k];
            }
            const bool        data = s.route == kRouteData;
            const std::string line = fmt::format("KID {} ({}): {} bodies, {} capsules | {} | no armour fit, no breast / butt rows | pcwKids {}: {}",
                                                 s.tgeo.famKey ? s.tgeo.famKey : "legacy",
                                                 data ? "RT rows (her family's re-baked table)" : "LEGACY fit of her own lists", bodies, caps,
                                                 data ? s.tgeo.dataText : std::string("es / q / groups: her live lists (the legacy fit)"), g_kidsNow,
                                                 g_kidsNow == 1 ? "SHADOW - offered to NO world" : "in the PCW");
            const std::size_t h = std::hash<std::string>{}(line);
            auto [it, fresh]    = g_kidSaid.try_emplace(s.id, h);
            if (!fresh && it->second == h) return;
            it->second = h;
            logger::info("WCPCW {:08X} '{}' {}", s.id, s.name, line);
        }

        void TemplateReceipt(const Set& s, const Prep* a_p, int a_new, int a_rewritten, int a_reused) {
            int bodies = 0, caps = 0, nKept = 0, nMapper = 0, nMeasured = 0;
            std::size_t spares = 0;
            for (int k = 0; k < kAll; ++k) {
                spares += s.spare[k].size();
                if (!s.body[k]) continue;
                ++bodies;
                caps += s.tplCaps[k];
                const std::uint8_t f = a_p ? a_p->offFrom[k] : s.offFrom[k];
                ++(f == 2 ? nMapper : (f == 1 || f == 3) ? nKept : nMeasured);
            }
            const Geometry& g    = s.tgeo;
            const bool      data = s.route == kRouteData;
            const char* worn = !data ? "legacy" : g.worn.level < 4 ? "data - no shell below wcWorn 4" : g.worn.data ? "data" : "data off: wcWornData 0";
            const std::string mid = data ? g.dataText
                                         : (g.dataWhy.empty() ? std::string("es / q / groups: her live lists (the legacy fit)")
                                                              : "es / q / groups: her live lists (the legacy fit - her family's rows were refused: " + g.dataWhy + ")");
            const std::string line = fmt::format("family {} {}: {} bodies, {} capsules | {} | worn {} shell {} ({}) | bar {} | pose kept {}/{} mapper {}/{} "
                                                 "measured {}/{} | templates new {} rewritten {} spare {} (she holds {} spare(s)) - in no game world, "
                                                 "offered to her PCW and her neighbours' PCWs",
                                                 g.famKey, data ? "data RT" : "legacy fit", bodies, caps, mid, g.worn.level, WornShellN(g, 1), worn,
                                                 g.chest.bar ? "yes" : "no", nKept, bodies, nMapper, bodies, nMeasured, bodies, a_new, a_rewritten, a_reused,
                                                 spares) +
                                     ((g_hipKey && TestSeq::Running()) ? HipCoreText(s) : std::string());
            const std::size_t h = std::hash<std::string>{}(line);
            auto [it, fresh]    = g_wcpcwSaid.try_emplace(s.id, h);
            if (fresh || it->second != h) {
                it->second = h;
                logger::info("WCPCW {:08X} '{}' {}", s.id, s.name, line);
            }
            if (g_kidsNow >= 1) KidReceipt(s);
        }

        bool MakeTemplates(Set& s, const Prep* a_p) {
            int made = 0, rewritten = 0, reused = 0;
            for (int k = 0; k < kAll; ++k) {
                void* const old  = s.body[k];
                const int   oldN = s.tplCaps[k];
                if (s.tgeo.body[k].caps.empty() || (k == kNeck && !s.tgeo.neck)) {
                    if (old) s.spare[k].push_back(Set::Spare{ old, oldN });
                    s.body[k]    = nullptr;
                    s.tplCaps[k] = 0;
                    if (s.twin[k]) MakeHipTwin(s, k, 0u, made, rewritten, reused);
                    s.hipWhole[k] = false;
                    continue;
                }

                const std::uint32_t hm = HipCapMaskOf(s, k);
                int                 hs = V7Rule::SplitKind(hm, static_cast<int>(s.tgeo.body[k].caps.size()));
                if (hs == 2 && !MakeHipTwin(s, k, hm, made, rewritten, reused)) {
                    hs = 0;
                    HipTwinRefused(s, kDef[k].label);
                }
                if (hs != 2 && s.twin[k]) MakeHipTwin(s, k, 0u, made, rewritten, reused);
                s.hipWhole[k] = hs == 1;
                TplDesc t;
                TemplateOf(s.tgeo, k, s.group, t, hs == 2 ? ~hm : ~0u);
                if (hs == 1) t.d.filterInfo = HipCoreWord(s.group);

                const auto nc = static_cast<std::size_t>(t.n);
                std::vector<std::array<float, 3>> ra(nc), rb(nc);
                std::vector<float>                rr(nc);
                for (int c = 0; c < 3; ++c) {
                    ra[0][static_cast<std::size_t>(c)] = t.d.endA[c];
                    rb[0][static_cast<std::size_t>(c)] = t.d.endB[c];
                }
                rr[0] = t.d.radiusM;
                for (std::size_t i = 1; i < nc; ++i) {
                    ra[i] = t.exA[i - 1];
                    rb[i] = t.exB[i - 1];
                    rr[i] = t.exR[i - 1];
                }
                const auto rewrite = [&](void* a_bhk) {
                    void* hk = a_bhk ? E::HkOf(a_bhk) : nullptr;
                    return hk != nullptr && E::RewriteCapsules(hk, t.n, reinterpret_cast<const float(*)[3]>(ra.data()),
                                                               reinterpret_cast<const float(*)[3]>(rb.data()), rr.data());
                };
                void* use = nullptr;
                if (old && oldN == t.n && rewrite(old)) {
                    use = old;
                    ++rewritten;
                } else {
                    auto& sp = s.spare[k];
                    for (auto it = sp.begin(); it != sp.end(); ++it)
                        if (it->n == t.n && rewrite(it->bhk)) {
                            use = it->bhk;
                            sp.erase(it);
                            ++reused;
                            break;
                        }
                    if (!use && (use = E::CreateCapsuleBodyDetached(t.d)) != nullptr) ++made;
                    if (old) s.spare[k].push_back(Set::Spare{ old, oldN });
                }
                if (use) E::SetFilterWord(E::HkOf(use), t.d.filterInfo);
                s.body[k]    = use;
                s.tplCaps[k] = use ? t.n : 0;
                if (use) ++s.tplStamp[k];
            }
            g_tplNew += static_cast<std::uint64_t>(made);
            g_tplRewritten += static_cast<std::uint64_t>(rewritten);
            g_tplReused += static_cast<std::uint64_t>(reused);

            if (!s.body[kNeck] && s.mask[PPBWC::kRegionNeck] && a_p) {
                s.mask[kDef[kNeck].region] = a_p->maskNoNeck;
                s.mask[PPBWC::kRegionNeck] = 0;
            }

            s.neckPartNow = s.body[kNeck] ? PPBWC::PartOf(BodyWordOf(kNeck, s.group)) : 0u;
            TemplateReceipt(s, a_p, made, rewritten, reused);
            for (int k = 0; k < kBodies; ++k)
                if (!s.body[k]) return false;
            return true;
        }

        std::string LimbOfferText() {
            if (g_limbsNow <= 0) return "offered to NO world (wcLimbs 0)";
            if (g_limbsNow < 2) return "SHADOW: in no game world, offered to NO world";
            std::string r;
            for (int i = 0; i < kLimbRegionCount; ++i)
                if (LimbAskedOf(kLimbRegions[i].region)) r += fmt::format("{}{}", r.empty() ? "" : " ", kLimbRegions[i].name);
            return "in no game world, offered to her PCW + her neighbours' for the regions a rig READ: " + (r.empty() ? std::string("none yet") : r);
        }

        __declspec(noinline) void LimbReceipt(const Set& s, const char* a_what, const std::string& a_why, int a_new, int a_rewritten, int a_reused) {
            const LimbSet*    L   = s.limbs.get();
            const std::string lvl = g_limbsNow > kLimbsBuilt ? fmt::format("wcLimbs {} (runs as {} in this build)", g_limbsNow, kLimbsBuilt)
                                                             : fmt::format("wcLimbs {}", g_limbsNow);
            std::string line;
            if (!L) {
                const std::string why = s.route != kRouteData
                                            ? (s.tgeo.dataWhy.empty() ? std::string("her family carries no World Collider rows - a legacy / unknown family; kids: stage 2d")
                                                                      : "her family's rows were refused: " + s.tgeo.dataWhy)
                                            : std::string("her limb capture did not run");
                line = fmt::format("LIMBS none ({}) - {} | her real limbs stand alone", why, lvl);
            } else {
                int         bodies = 0, caps = 0, nMeas = 0, nKept = 0, nMap = 0;
                std::size_t spares = 0;
                std::string none, skipped, parts;
                for (int i = 0; i < kLimbs; ++i) {
                    const LimbBody& b = L->body[i];
                    spares += b.spare.size();
                    if (!b.skipped.empty()) skipped += fmt::format("{}{}: {}", skipped.empty() ? "" : "; ", LimbName(i), b.skipped);
                    if (!b.tpl) {
                        none += fmt::format("{}{} ({})", none.empty() ? "" : ", ", LimbName(i), b.why.empty() ? std::string("its template could not be made") : b.why);
                        continue;
                    }
                    ++bodies;
                    caps += b.tplCaps;
                    ++(b.from == 2 ? nMap : b.from == 1 ? nKept : nMeas);
                }
                for (int r = 0; r < kLimbRegionCount; ++r) {
                    std::string bip;
                    for (int bit = 1; bit < 32; ++bit)
                        if ((L->mask[r] >> bit) & 1u) bip += fmt::format("{}biped p{}", bip.empty() ? "" : " ", bit);
                    parts += fmt::format(" | {} L56 p{} ({})", kLimbRegions[r].name, kLimbRegions[r].part, bip.empty() ? std::string("no biped part read") : "for her " + bip);
                }
                const LimbSig& g = L->sig;
                const auto     q = [](bool a_ok, float a_q) { return a_ok ? fmt::format("x{:.3f}", a_q) : std::string("- (not latched)"); };
                line = fmt::format("LIMBS {} {}{}: {} bodies, {} capsules | es x{:.4f} | q arm {} thigh {} | race bias x{:.3f} | pose measured {}/{} kept {}/{} "
                                   "mapper {}/{}{} | templates new {} rewritten {} spare {} (she holds {} spare(s)){}{} | worn limbs: {} | {} - {}",
                                   L->famKey, a_what, a_why.empty() ? std::string() : fmt::format(" ({})", a_why), bodies, caps, g.es, q(g.qArmOk, g.qArm),
                                   q(g.qThighOk, g.qThigh), g.rb, nMeas, kLimbs, nKept, kLimbs, nMap, kLimbs, parts, a_new, a_rewritten, a_reused, spares,
                                   none.empty() ? std::string() : " | NO template: " + none, skipped.empty() ? std::string() : " | rows left out: " + skipped,
                                   L->wornText.empty() ? std::string("skin size") : L->wornText, lvl, LimbOfferText()) +
                       ((g_hipKey && TestSeq::Running()) ? LimbHipText(*L) : std::string());
            }
            const std::size_t h = std::hash<std::string>{}(line);
            auto [it, fresh]    = g_limbSaid.try_emplace(s.id, h);
            if (!fresh && it->second == h) return;
            it->second = h;
            logger::info("WCPCW {:08X} '{}' {}", s.id, s.name, line);
        }

        void LimbTemplateOf(const LimbBody& b, std::uint32_t a_word, TplDesc& t, std::uint32_t a_take = ~0u) {
            const bool   all = a_take == ~0u;
            int          tk[32];
            const int    nt  = all ? 0 : V7Rule::TakeList(a_take, b.nCaps, tk);
            const auto   at  = [&](int a_j) { return all ? a_j : tk[a_j]; };
            const int    n  = all ? b.nCaps : nt;
            const int    nx = n - 1;
            E::BodyDesc& d  = t.d;
            d.customEnds = true;
            for (int c = 0; c < 3; ++c) {
                d.endA[c] = b.cap[at(0)].a[c] * kSkyrimToHavok;
                d.endB[c] = b.cap[at(0)].b[c] * kSkyrimToHavok;
            }
            d.radiusM = b.cap[at(0)].r * kSkyrimToHavok;
            t.exA.assign(static_cast<size_t>(nx), {});
            t.exB.assign(static_cast<size_t>(nx), {});
            t.exR.assign(static_cast<size_t>(nx), 0.f);
            for (int c = 1; c < n; ++c) {
                const int ci = at(c);
                for (int k = 0; k < 3; ++k) {
                    t.exA[static_cast<size_t>(c - 1)][static_cast<size_t>(k)] = b.cap[ci].a[k] * kSkyrimToHavok;
                    t.exB[static_cast<size_t>(c - 1)][static_cast<size_t>(k)] = b.cap[ci].b[k] * kSkyrimToHavok;
                }
                t.exR[static_cast<size_t>(c - 1)] = b.cap[ci].r * kSkyrimToHavok;
            }
            d.nExtra             = nx;
            d.extraA             = nx > 0 ? reinterpret_cast<const float(*)[3]>(t.exA.data()) : nullptr;
            d.extraB             = nx > 0 ? reinterpret_cast<const float(*)[3]>(t.exB.data()) : nullptr;
            d.extraR             = nx > 0 ? t.exR.data() : nullptr;
            d.massKg             = 1.f;
            d.comAtOrigin        = true;
            d.inertiaIsoKgM2     = 0.01f;
            d.keyframed          = true;
            d.filterInfo         = a_word;
            d.maxLinearVelocity  = kMaxLinMS;
            d.maxAngularVelocity = kMaxAngRS;
            t.n                  = n;
        }

        std::uint32_t LimbHipMaskOf(const LimbBody& b, int a_i) {
            if (!(g_hipKey & V7Rule::kHipLimb)) return 0u;
            const int slot = kLimbDef[static_cast<std::size_t>(a_i)].slot;
            if (slot != 8 || b.nCaps <= 0 || b.nCaps > 32) return 0u;
            std::uint32_t m = 0;
            for (int c = 0; c < b.nCaps; ++c)
                if (V7Rule::HipClass(slot, 0, false, 'C', b.cap[c].hipRank) & g_hipKey & V7Rule::kHipLimb) m |= 1u << c;
            return m;
        }

        bool LimbHipWordOf(std::uint32_t a_group, std::uint32_t& a_word) { return LimbWordOf(V7Rule::HipPart(true, RigWorld::TagBOn()), a_group, a_word); }

        __declspec(noinline) void* MakeLimbTwin(const Set& s, LimbBody& b, std::uint32_t a_mask, int& a_made, int& a_rewritten, int& a_reused) {
            void* const   old  = b.twin;
            const int     oldN = b.twinCaps;
            std::uint32_t word = 0;
            if (!a_mask || !LimbHipWordOf(s.group, word)) {
                if (old) b.twinSpare.push_back(LimbSpare{ old, oldN });
                b.twin     = nullptr;
                b.twinCaps = 0;
                b.twinMask = 0;
                return nullptr;
            }
            TplDesc t;
            LimbTemplateOf(b, word, t, a_mask);
            void* const use = NoLeakTemplate(t, old, oldN, b.twinSpare, a_made, a_rewritten, a_reused);
            b.twin          = use;
            b.twinCaps      = use ? t.n : 0;
            b.twinMask      = use ? a_mask : 0u;
            if (use) ++b.twinStamp;
            return use;
        }

        __declspec(noinline) void MakeLimbTemplates(Set& s, const char* a_what, const std::string& a_why) {
            LimbSet* L = s.limbs.get();
            if (!L) {
                if (g_limbsNow > 0) LimbReceipt(s, a_what, a_why, 0, 0, 0);
                return;
            }
            int made = 0, rewritten = 0, reused = 0;
            for (int i = 0; i < kLimbs; ++i) {
                LimbBody&     b    = L->body[i];
                void* const   old  = b.tpl;
                const int     oldN = b.tplCaps;
                std::uint32_t word = 0;
                const bool    hasCap = b.ride && b.from != kLimbFromNone && b.nCaps > 0;
                const bool    wok    = hasCap && LimbWordOf(LimbPartOf(i), s.group, word);
                if (!wok) {
                    if (old) b.spare.push_back(LimbSpare{ old, oldN });
                    b.tpl     = nullptr;
                    b.tplCaps = 0;
                    b.posed   = false;
                    b.poseOk  = false;
                    if (hasCap) b.why = fmt::format("no limb word for her group 0x{:04X} (never a group-0 word)", s.group);
                    if (b.twin) MakeLimbTwin(s, b, 0u, made, rewritten, reused);
                    b.hipWhole = false;
                    continue;
                }

                const std::uint32_t hm = LimbHipMaskOf(b, i);
                int                 hs = V7Rule::SplitKind(hm, b.nCaps);
                if (hs == 2 && !MakeLimbTwin(s, b, hm, made, rewritten, reused)) {
                    hs = 0;
                    logger::warn("WCBODY HIPAB {:08X} '{}': her {} hip twin could NOT be made - its rows stay in her {} template (one body, today's word) until the "
                                 "next re-make", s.id, s.name, LimbName(i), LimbName(i));
                }
                if (hs != 2 && b.twin) MakeLimbTwin(s, b, 0u, made, rewritten, reused);
                if (hs == 1 && !LimbHipWordOf(s.group, word)) hs = 0;
                b.hipWhole = hs == 1;
                TplDesc   t;
                LimbTemplateOf(b, word, t, hs == 2 ? ~hm : ~0u);
                const int n = t.n;
                E::BodyDesc& d = t.d;

                const auto                        nc = static_cast<std::size_t>(n);
                std::vector<std::array<float, 3>> ra(nc), rb(nc);
                std::vector<float>                rr(nc);
                for (int c = 0; c < 3; ++c) {
                    ra[0][static_cast<std::size_t>(c)] = d.endA[c];
                    rb[0][static_cast<std::size_t>(c)] = d.endB[c];
                }
                rr[0] = d.radiusM;
                for (std::size_t c = 1; c < nc; ++c) {
                    ra[c] = t.exA[c - 1];
                    rb[c] = t.exB[c - 1];
                    rr[c] = t.exR[c - 1];
                }
                const auto rewrite = [&](void* a_bhk) {
                    void* hk = a_bhk ? E::HkOf(a_bhk) : nullptr;
                    return hk != nullptr && E::RewriteCapsules(hk, n, reinterpret_cast<const float(*)[3]>(ra.data()), reinterpret_cast<const float(*)[3]>(rb.data()),
                                                               rr.data());
                };
                void* use = nullptr;
                if (old && oldN == n && rewrite(old)) {
                    use = old;
                    ++rewritten;
                } else {
                    for (auto it = b.spare.begin(); it != b.spare.end(); ++it)
                        if (it->n == n && rewrite(it->bhk)) {
                            use = it->bhk;
                            b.spare.erase(it);
                            ++reused;
                            break;
                        }
                    if (!use && (use = E::CreateCapsuleBodyDetached(d)) != nullptr) ++made;
                    if (old) b.spare.push_back(LimbSpare{ old, oldN });
                }
                if (use) E::SetFilterWord(E::HkOf(use), word);
                b.tpl     = use;
                b.tplCaps = use ? n : 0;
                if (use) ++b.tplStamp;
                if (!use) {
                    b.posed  = false;
                    b.poseOk = false;
                    b.why    = "its template could not be made (Engine::CreateCapsuleBodyDetached)";
                }
            }
            g_limbNew += static_cast<std::uint64_t>(made);
            g_limbRewritten += static_cast<std::uint64_t>(rewritten);
            g_limbReused += static_cast<std::uint64_t>(reused);
            LimbReceipt(s, a_what, a_why, made, rewritten, reused);
        }

        __declspec(noinline) void RefilterLimbs(Set& s) {
            LimbSet* L = s.limbs.get();
            if (!L) return;
            for (int i = 0; i < kLimbs; ++i) {
                std::uint32_t word = 0;
                if (L->body[i].tpl && (L->body[i].hipWhole ? LimbHipWordOf(s.group, word) : LimbWordOf(LimbPartOf(i), s.group, word)))
                    E::SetFilterWord(E::HkOf(L->body[i].tpl), word);
                if (L->body[i].twin && LimbHipWordOf(s.group, word)) E::SetFilterWord(E::HkOf(L->body[i].twin), word);
            }
        }

        constexpr std::uint32_t kGhostLayer = 63u;
        static_assert(kGhostLayer < 64u && (kGhostLayer & ~0x7Fu) == 0u, "the ghost layer: a layer number (bits 0-6), bit 7 clear");
        bool          g_ghostKnobWas     = false;
        bool          g_ghostClaimRan    = false;
        bool          g_ghostClaimed     = false;
        bool          g_ghostGroupRan    = false;
        std::uint32_t g_ghostGroup       = 0;
        bool          g_ghostRefusing    = false;
        bool          g_ghostRefusedSaid = false;
        std::size_t   g_ghostLive        = 0;
        std::uint64_t g_ghostMade = 0, g_ghostRemoved = 0, g_ghostRefused = 0;

        bool GhostWordOf(std::uint32_t a_group, std::uint32_t& a_word) {
            if (a_group == 0u || a_group > 0xFFFFu) return false;
            a_word = kGhostLayer | (a_group << 16);
            return true;
        }

        RE::bhkCollisionFilter* GhostFilter() {
            auto* f = RE::bhkCollisionFilter::GetSingleton();
            if (!E::IsLikelyPointer(f)) return nullptr;
            REL::Relocation<std::uintptr_t> vt0{ RE::bhkCollisionFilter::VTABLE[0] };
            return *reinterpret_cast<const std::uintptr_t*>(f) == vt0.address() ? f : nullptr;
        }

        bool GhostLayerOk(const RE::bhkCollisionFilter* a_f, std::uint64_t& a_row63, int& a_badRow) {
            a_row63  = a_f->layerBitfields[kGhostLayer];
            a_badRow = -1;
            for (int i = 0; i < 64 && a_badRow < 0; ++i)
                if ((a_f->layerBitfields[i] >> kGhostLayer) & 1ull) a_badRow = i;
            return a_row63 == 0ull && a_badRow < 0;
        }

        bool GhostRowClaimable(const RE::bhkCollisionFilter* a_f, std::string& a_why) {
            const std::uint64_t r = a_f->layerBitfields[kGhostLayer];
            if (r == ~0ull) {
                a_why = "unclaimed: all ones";
                return true;
            }
            if (r == 0ull) {
                a_why = "0: it meets nothing already";
                return true;
            }
            const bool  self  = ((r >> kGhostLayer) & 1ull) != 0ull;
            std::string expl, unex;
            int         nExpl = 0, nUnex = 0;
            for (std::uint32_t b = 0; b < kGhostLayer; ++b) {
                if ((r >> b) & 1ull) continue;
                const std::uint64_t rb = a_f->layerBitfields[b];
                if ((rb >> kGhostLayer) & 1ull) {
                    unex += fmt::format("{}{} [row {} 0x{:016X}]", nUnex ? ", " : "", b, b, rb);
                    ++nUnex;
                } else {
                    expl += fmt::format("{}{} [row {} 0x{:016X}]", nExpl ? ", " : "", b, b, rb);
                    ++nExpl;
                }
            }
            if (self && nUnex == 0) {
                a_why = fmt::format("UNOWNED: bit 63 still set - no plugin defined layer 63's own collision - and each of its {} cleared bit(s) is "
                                    "explained by that layer's own row, bit 63 clear there too (another layer's resync / column clear): {}", nExpl, expl);
                return true;
            }
            a_why = fmt::format("{}{}{}", self ? "" : "bit 63 of row 63 CLEARED: an owner defined layer 63's own collision",
                                nUnex ? fmt::format("{}{} cleared bit(s) NOT explained - that layer's own row still carries bit 63 (row 63 edited "
                                                    "alone): {}", self ? "" : "; ", nUnex, unex) : std::string(),
                                nExpl ? fmt::format("; {} cleared bit(s) explained (bit 63 clear in their own rows): {}", nExpl, expl) : std::string());
            return false;
        }

        __declspec(noinline) void GhostClaimLayer() {
            g_ghostClaimRan = true;
            RE::bhkCollisionFilter* f = GhostFilter();
            if (!f) {
                logger::warn("WCGHOST: wcGhostViz 0 -> 1 - the game's collision filter could not be read (no bhkCollisionFilter singleton, or not the "
                             "game's object) - layer 63 NOT claimed: no debug ghost is made this session");
                return;
            }
            const std::uint64_t was     = f->layerBitfields[kGhostLayer];
            int                 carried = 0;
            std::string         carriers;
            for (int i = 0; i < 64; ++i)
                if ((f->layerBitfields[i] >> kGhostLayer) & 1ull) carriers += fmt::format("{}{}", carried++ ? " " : "", i);
            const std::string carriedList = carried ? fmt::format(" (rows {})", carriers) : std::string();

            std::string why;
            if (!GhostRowClaimable(f, why)) {
                logger::warn("WCGHOST: wcGhostViz 0 -> 1 - row 63 holds 0x{:016X}: another plugin OWNS layer 63 ({}) - NOT claimed, the table untouched, "
                             "no debug ghost this session | {} row(s) carry bit 63{}", was, why, carried, carriedList);
                return;
            }
            f->layerBitfields[kGhostLayer] = 0ull;
            constexpr std::uint64_t kClear = ~(1ull << kGhostLayer);
            for (int i = 0; i < 64; ++i) f->layerBitfields[i] &= kClear;
            g_ghostClaimed = true;
            std::uint64_t now = 0;
            int           bad = -1;
            const bool    ok  = GhostLayerOk(f, now, bad);
            logger::info("WCGHOST: layer 63 CLAIMED for the debug ghosts (wcGhostViz 0 -> 1, the first this session) - row 63 as found 0x{:016X} ({}), "
                         "{} row(s) carried bit 63{} -> row 63 := 0 and bit 63 cleared in all 64 rows -> row 63 now 0x{:016X}, {} | left claimed: never "
                         "restored", was, why, carried, carriedList, now,
                         ok ? std::string("no row carries bit 63") : fmt::format("row {} STILL carries bit 63", bad));
        }
        bool HasGhosts(const Set& s) {
            for (void* g : s.ghost) if (g) return true;
            for (void* g : s.bGhost) if (g) return true;
            for (void* g : s.tGhost) if (g) return true;
            if (s.limbs)
                for (const auto& b : s.limbs->body) if (b.ghost) return true;
            return false;
        }

        void GhostOutLocked(Set& s, int k) {
            if (!s.ghost[k]) return;
            E::RemoveBodyLocked(s.ghost[k], s.ghostWorld.get());
            s.ghost[k]      = nullptr;
            s.ghostOf[k]    = nullptr;
            s.ghostStamp[k] = 0;
            ++g_ghostRemoved;
            if (g_ghostLive) --g_ghostLive;
        }

        void LimbGhostOutLocked(Set& s, LimbBody& b) {
            if (!b.ghost) return;
            E::RemoveBodyLocked(b.ghost, s.ghostWorld.get());
            b.ghost      = nullptr;
            b.ghostOf    = nullptr;
            b.ghostStamp = 0;
            ++g_ghostRemoved;
            if (g_ghostLive) --g_ghostLive;
        }

        void BreastGhostOutLocked(Set& s, int i) {
            if (!s.bGhost[i]) return;
            E::RemoveBodyLocked(s.bGhost[i], s.ghostWorld.get());
            s.bGhost[i]      = nullptr;
            s.bGhostOf[i]    = nullptr;
            s.bGhostStamp[i] = 0;
            ++g_ghostRemoved;
            if (g_ghostLive) --g_ghostLive;
        }

        void TailGhostOutLocked(Set& s, int k) {
            if (!s.tGhost[k]) return;
            E::RemoveBodyLocked(s.tGhost[k], s.ghostWorld.get());
            s.tGhost[k]   = nullptr;
            s.tGhostOf[k] = nullptr;
            ++g_ghostRemoved;
            if (g_ghostLive) --g_ghostLive;
        }
        int TailGhostCount(const Set& s) {
            int n = 0;
            for (void* g : s.tGhost) n += g ? 1 : 0;
            return n;
        }

        void LimbGhostsOutLocked(Set& s) {
            if (!s.limbs) return;
            for (auto& b : s.limbs->body) LimbGhostOutLocked(s, b);
        }

        void LimbGhostsDrop(Set& s) {
            if (!s.ghostWorld || !s.limbs) return;
            bool any = false;
            for (const auto& b : s.limbs->body) any = any || b.ghost != nullptr;
            if (!any) return;
            {
                E::WorldWriteLock lock(s.ghostWorld.get());
                LimbGhostsOutLocked(s);
            }
            if (!HasGhosts(s)) s.ghostWorld.reset();
        }

        void GhostsOut(Set& s) {
            if (!s.ghostWorld) return;
            if (HasGhosts(s)) {
                E::WorldWriteLock lock(s.ghostWorld.get());
                for (int k = 0; k < kAll; ++k) GhostOutLocked(s, k);
                LimbGhostsOutLocked(s);
                for (int i = 0; i < 2; ++i) BreastGhostOutLocked(s, i);
                for (int i = 0; i < 5; ++i) TailGhostOutLocked(s, i);
            }
            s.ghostWorld.reset();
        }

        void GhostsOutAll(const char* a_why) {
            std::vector<void*> worlds;
            for (auto& sp : g_sets)
                if (sp->ghostWorld && std::find(worlds.begin(), worlds.end(), static_cast<void*>(sp->ghostWorld.get())) == worlds.end())
                    worlds.push_back(sp->ghostWorld.get());
            if (worlds.empty()) return;
            const std::uint64_t was = g_ghostRemoved;
            for (void* w : worlds) {
                E::WorldWriteLock lock(w);
                for (auto& sp : g_sets)
                    if (static_cast<void*>(sp->ghostWorld.get()) == w) {
                        for (int k = 0; k < kAll; ++k) GhostOutLocked(*sp, k);
                        LimbGhostsOutLocked(*sp);
                        for (int i = 0; i < 2; ++i) BreastGhostOutLocked(*sp, i);
                        for (int i = 0; i < 5; ++i) TailGhostOutLocked(*sp, i);
                    }
            }
            for (auto& sp : g_sets) sp->ghostWorld.reset();
            logger::info("WCGHOST: every debug ghost taken out of its game world ({}) - {} now, {} so far (forgotten, never freed: PPB's convention)",
                         a_why, g_ghostRemoved - was, g_ghostRemoved);
        }

        void HipRideGhost(LimbBody& b, void* a_hk) {
            if (a_hk && b.nCaps > 0 && b.nCaps <= WcData::kMaxRowsPerBone) {
                float rr[WcData::kMaxRowsPerBone];
                for (int c = 0; c < b.nCaps; ++c) rr[c] = b.cap[c].r * kSkyrimToHavok;
                E::RewriteCapsules(a_hk, b.nCaps, b.rideGA, b.rideGB, rr);
            }
            if (b.rideGhost == 2) b.rideGhost = 0;
        }

        __declspec(noinline) int LimbGhostsLocked(Set& s, void* a_w, const RE::bhkCollisionFilter* a_f) {
            LimbSet* L = s.limbs.get();
            if (!L) return 0;
            int made = 0;
            for (auto& b : L->body) {
                if (b.ghost && (b.ghostOf != b.tpl || b.ghostStamp != b.tplStamp)) LimbGhostOutLocked(s, b);
                if (!b.tpl || !b.posed || b.nCaps <= 0) continue;
                float q[4];
                E::QuatFromRot(b.pose.R, q);
                if (b.ghost) {
                    void* hk = E::HkOf(b.ghost);
                    E::SetPose(hk, b.pose.P, q);
                    E::ZeroVelocity(hk);
                    if (b.rideGhost) HipRideGhost(b, hk);
                    continue;
                }

                std::uint32_t word = 0;
                std::uint64_t r63  = 0;
                int           bd   = -1;
                if (!GhostWordOf(g_ghostGroup, word) || !GhostLayerOk(a_f, r63, bd)) continue;
                TplDesc t;
                LimbTemplateOf(b, word, t);
                for (int c = 0; c < 3; ++c) t.d.posM[c] = b.pose.P[c];
                for (int c = 0; c < 4; ++c) t.d.quat[c] = q[c];
                if (!s.ghostWorld) s.ghostWorld.reset(static_cast<RE::bhkWorld*>(a_w));
                void* g = E::CreateCapsuleBodyLocked(a_w, t.d);
                if (!g) continue;
                b.ghost      = g;
                b.ghostOf    = b.tpl;
                b.ghostStamp = b.tplStamp;
                ++g_ghostMade;
                ++g_ghostLive;
                ++made;
            }
            return made;
        }

        bool LimbNeedsGhost(const LimbSet& a_l) {
            for (const auto& b : a_l.body)
                if (b.tpl && b.posed && !b.ghost) return true;
            return false;
        }

        __declspec(noinline) int BreastGhostsLocked(Set& s, void* a_w, const RE::bhkCollisionFilter* a_f) {
            PpbBreast::Softbody::BreastWcSrc bs[2]{};
            const int n    = PpbBreast::Softbody::BreastWcSources(s.id, bs);
            int       made = 0;
            for (int i = 0; i < 2; ++i) {
                const PpbBreast::Softbody::BreastWcSrc& src = bs[i];
                if (i >= n || !src.hk || !src.posed) {
                    BreastGhostOutLocked(s, i);
                    continue;
                }
                if (s.bGhost[i] && (s.bGhostOf[i] != src.hk || s.bGhostStamp[i] != src.stamp)) BreastGhostOutLocked(s, i);
                float q[4];
                E::QuatFromRot(src.pose.R, q);
                if (s.bGhost[i]) {
                    void* hk = E::HkOf(s.bGhost[i]);
                    E::SetPose(hk, src.pose.P, q);
                    E::ZeroVelocity(hk);
                    continue;
                }

                std::uint32_t word = 0;
                std::uint64_t r63  = 0;
                int           bd   = -1;
                if (!GhostWordOf(g_ghostGroup, word) || !GhostLayerOk(a_f, r63, bd)) continue;
                E::ShapeRead sr;
                if (!E::ReadShapeLocal(src.hk, sr) || sr.kind != 2 || sr.n < 1) continue;
                E::BodyDesc d;
                d.customEnds = true;
                for (int c = 0; c < 3; ++c) {
                    d.endA[c] = sr.a[0][c];
                    d.endB[c] = sr.b[0][c];
                    d.posM[c] = src.pose.P[c];
                }
                for (int c = 0; c < 4; ++c) d.quat[c] = q[c];
                d.radiusM            = sr.r[0];
                d.nExtra             = sr.n - 1;
                d.extraA             = sr.n > 1 ? &sr.a[1] : nullptr;
                d.extraB             = sr.n > 1 ? &sr.b[1] : nullptr;
                d.extraR             = sr.n > 1 ? &sr.r[1] : nullptr;
                d.massKg             = 1.f;
                d.comAtOrigin        = true;
                d.inertiaIsoKgM2     = 0.01f;
                d.keyframed          = true;
                d.filterInfo         = word;
                d.maxLinearVelocity  = kMaxLinMS;
                d.maxAngularVelocity = kMaxAngRS;
                if (!s.ghostWorld) s.ghostWorld.reset(static_cast<RE::bhkWorld*>(a_w));
                void* g = E::CreateCapsuleBodyLocked(a_w, d);
                if (!g) continue;
                s.bGhost[i]      = g;
                s.bGhostOf[i]    = src.hk;
                s.bGhostStamp[i] = src.stamp;
                ++g_ghostMade;
                ++g_ghostLive;
                ++made;
            }
            return made;
        }

        __declspec(noinline) bool BreastNeedsGhost(const Set& s) {
            PpbBreast::Softbody::BreastWcSrc bs[2]{};
            const int n = PpbBreast::Softbody::BreastWcSources(s.id, bs);
            for (int i = 0; i < n && i < 2; ++i)
                if (bs[i].hk && bs[i].posed && !s.bGhost[i]) return true;
            return false;
        }

        __declspec(noinline) int TailGhostsLocked(Set& s, void* a_w, const RE::bhkCollisionFilter* a_f) {
            static PpbTail::WcOffer tp[5];
            PpbTail::WcPosesOf(s.id, tp);
            int made = 0;
            for (int k = 0; k < 5; ++k) {
                const PpbTail::WcOffer& src = tp[k];
                if (!src.hk) {
                    TailGhostOutLocked(s, k);
                    continue;
                }
                if (s.tGhost[k] && s.tGhostOf[k] != src.hk) TailGhostOutLocked(s, k);
                float q[4];
                E::QuatFromRot(src.R, q);
                if (s.tGhost[k]) {
                    void* hk = E::HkOf(s.tGhost[k]);
                    E::SetPose(hk, src.P, q);
                    E::ZeroVelocity(hk);
                    continue;
                }

                std::uint32_t word = 0;
                std::uint64_t r63  = 0;
                int           bd   = -1;
                if (!GhostWordOf(g_ghostGroup, word) || !GhostLayerOk(a_f, r63, bd)) continue;
                E::ShapeRead sr;
                if (!E::ReadShapeLocal(src.hk, sr) || sr.kind != 2 || sr.n < 1) continue;
                E::BodyDesc d;
                d.customEnds = true;
                for (int c = 0; c < 3; ++c) {
                    d.endA[c] = sr.a[0][c];
                    d.endB[c] = sr.b[0][c];
                    d.posM[c] = src.P[c];
                }
                for (int c = 0; c < 4; ++c) d.quat[c] = q[c];
                d.radiusM            = sr.r[0];
                d.nExtra             = sr.n - 1;
                d.extraA             = sr.n > 1 ? &sr.a[1] : nullptr;
                d.extraB             = sr.n > 1 ? &sr.b[1] : nullptr;
                d.extraR             = sr.n > 1 ? &sr.r[1] : nullptr;
                d.massKg             = 1.f;
                d.comAtOrigin        = true;
                d.inertiaIsoKgM2     = 0.01f;
                d.keyframed          = true;
                d.filterInfo         = word;
                d.maxLinearVelocity  = kMaxLinMS;
                d.maxAngularVelocity = kMaxAngRS;
                if (!s.ghostWorld) s.ghostWorld.reset(static_cast<RE::bhkWorld*>(a_w));
                void* g = E::CreateCapsuleBodyLocked(a_w, d);
                if (!g) continue;
                s.tGhost[k]   = g;
                s.tGhostOf[k] = src.hk;
                ++g_ghostMade;
                ++g_ghostLive;
                ++made;
            }
            return made;
        }

        __declspec(noinline) bool TailNeedsGhost(const Set& s) {
            static PpbTail::WcOffer tp[5];
            PpbTail::WcPosesOf(s.id, tp);
            for (int k = 0; k < 5; ++k)
                if (tp[k].hk && !s.tGhost[k]) return true;
            return false;
        }

        struct GhostRide {
            RE::FormID                        id{ 0 };
            int                               n{ 0 };
            std::vector<std::array<float, 3>> ra, rb;
            std::vector<float>                rr;
            bool                              rest{ false };
        };
        std::vector<GhostRide> g_ghostRide;
        void FileGhostRide(RE::FormID a_id, int a_n, const std::vector<std::array<float, 3>>& a_ra, const std::vector<std::array<float, 3>>& a_rb,
                           const std::vector<float>& a_rr, bool a_rest) {
            auto it = std::find_if(g_ghostRide.begin(), g_ghostRide.end(), [&](const GhostRide& g) { return g.id == a_id; });
            if (it == g_ghostRide.end()) {
                g_ghostRide.push_back(GhostRide{});
                it     = g_ghostRide.end() - 1;
                it->id = a_id;
            }
            it->n    = a_n;
            it->ra   = a_ra;
            it->rb   = a_rb;
            it->rr   = a_rr;
            it->rest = a_rest;
        }
        void GhostPass() {
            const bool knob = ObjectHold::WcGhostVizOn();
            const bool edge = knob && !g_ghostKnobWas;
            g_ghostKnobWas  = knob;
            if (!knob && !g_ghostLive) return;
            if (edge && !g_ghostClaimRan) GhostClaimLayer();
            RE::bhkCollisionFilter* f     = (knob && g_ghostClaimed) ? GhostFilter() : nullptr;
            std::uint64_t           row63 = 0;
            int                     bad   = -1;
            const bool              ours  = f != nullptr && GhostLayerOk(f, row63, bad);
            if (knob && g_ghostClaimed && !ours) {
                if (!g_ghostRefusing) ++g_ghostRefused;
                g_ghostRefusing = true;
                if (!g_ghostRefusedSaid) {
                    g_ghostRefusedSaid = true;
                    logger::warn("WCGHOST: layer 63 is not ours any more (row 63 0x{:016X}, bit 63 set in row {}) - ghosts refused: every ghost is taken "
                                 "out and none is made while it stays so (said once per session)", row63, bad < 0 ? std::string("none") : std::to_string(bad));
                }
            } else if (ours)
                g_ghostRefusing = false;
            const bool want = knob && ours;
            struct GJob {
                Set*  s{ nullptr };
                void* w{ nullptr };
                bool  out{ false };
            };
            std::vector<GJob>  gj;
            std::vector<void*> worlds;
            for (auto& sp : g_sets) {
                Set&  s  = *sp;
                void* gw = s.ghostWorld.get();
                void* tw = nullptr;
                if (want) {
                    auto* a    = RE::TESForm::LookupByID<RE::Actor>(s.id);
                    auto* root = a ? a->Get3D(false) : nullptr;
                    auto* cell = root ? a->GetParentCell() : nullptr;
                    tw         = cell ? static_cast<void*>(cell->GetbhkWorld()) : nullptr;
                }
                if (!gw && !tw) continue;
                const bool  out = gw != nullptr && gw != tw;
                void* const w   = out ? gw : tw;
                gj.push_back(GJob{ &s, w, out });
                if (std::find(worlds.begin(), worlds.end(), w) == worlds.end()) worlds.push_back(w);
            }
            if (gj.empty()) return;

            if (want && !g_ghostGroupRan) {
                bool needNew = false;
                for (const auto& j : gj)
                    for (int k = 0; k < kAll && !j.out && !needNew; ++k) needNew = j.s->body[k] && j.s->posed[k] && !j.s->ghost[k];
                for (const auto& j : gj)
                    if (!j.out && !needNew && j.s->limbs) needNew = LimbNeedsGhost(*j.s->limbs);
                for (const auto& j : gj)
                    if (!j.out && !needNew) needNew = BreastNeedsGhost(*j.s);
                for (const auto& j : gj)
                    if (!j.out && !needNew) needNew = TailNeedsGhost(*j.s);
                if (needNew) {
                    g_ghostGroupRan       = true;
                    const std::uint32_t g = f->GetNewSystemGroup();
                    std::uint32_t       w = 0;
                    if (GhostWordOf(g, w)) {
                        g_ghostGroup = g;
                        logger::info("WCGHOST: the debug ghosts' private system group = {} (0x{:04X}; bhkCollisionFilter::GetNewSystemGroup, once this "
                                     "session) - every ghost's word 0x{:08X} = layer 63, part 0, bits 7 / 14 / 15 clear", g, g, w);
                    } else
                        logger::warn("WCGHOST: bhkCollisionFilter::GetNewSystemGroup answered {} (not 1 .. 65535) - no private group: no debug ghost is "
                                     "made this session", g);
                }
            }
            const std::uint64_t removedWas = g_ghostRemoved;
            int                 made       = 0;
            for (void* w : worlds) {
                E::WorldWriteLock lock(w);
                for (auto& j : gj) {
                    if (j.w != w) continue;
                    Set& s = *j.s;
                    if (j.out) {
                        for (int k = 0; k < kAll; ++k) GhostOutLocked(s, k);
                        LimbGhostsOutLocked(s);
                        for (int i = 0; i < 2; ++i) BreastGhostOutLocked(s, i);
                        for (int i = 0; i < 5; ++i) TailGhostOutLocked(s, i);
                        continue;
                    }
                    for (int k = 0; k < kAll; ++k) {
                        if (s.ghost[k] && (s.ghostOf[k] != s.body[k] || s.ghostStamp[k] != s.tplStamp[k])) GhostOutLocked(s, k);
                        if (!s.body[k] || !s.posed[k] || s.tgeo.body[k].caps.empty()) continue;
                        float q[4];
                        E::QuatFromRot(s.pose[k].R, q);
                        if (s.ghost[k]) {
                            void* hk = E::HkOf(s.ghost[k]);
                            E::SetPose(hk, s.pose[k].P, q);
                            E::ZeroVelocity(hk);
                            if (k == 4 && !g_ghostRide.empty()) {
                                auto gr = std::find_if(g_ghostRide.begin(), g_ghostRide.end(), [&](const GhostRide& g) { return g.id == s.id; });
                                if (gr != g_ghostRide.end()) {
                                    if (hk && gr->n > 0 && static_cast<int>(gr->ra.size()) == gr->n)
                                        E::RewriteCapsules(hk, gr->n, reinterpret_cast<const float(*)[3]>(gr->ra.data()), reinterpret_cast<const float(*)[3]>(gr->rb.data()),
                                                           gr->rr.data());
                                    if (gr->rest) g_ghostRide.erase(gr);
                                }
                            }
                            continue;
                        }

                        std::uint32_t word = 0;
                        std::uint64_t r63  = 0;
                        int           bd   = -1;
                        if (!GhostWordOf(g_ghostGroup, word) || !GhostLayerOk(f, r63, bd)) continue;
                        TplDesc t;
                        TemplateOf(s.tgeo, k, s.group, t);
                        t.d.filterInfo = word;
                        for (int c = 0; c < 3; ++c) t.d.posM[c] = s.pose[k].P[c];
                        for (int c = 0; c < 4; ++c) t.d.quat[c] = q[c];
                        if (!s.ghostWorld) s.ghostWorld.reset(static_cast<RE::bhkWorld*>(w));
                        void* g = E::CreateCapsuleBodyLocked(w, t.d);
                        if (!g) continue;
                        s.ghost[k]      = g;
                        s.ghostOf[k]    = s.body[k];
                        s.ghostStamp[k] = s.tplStamp[k];
                        ++g_ghostMade;
                        ++g_ghostLive;
                        ++made;
                    }
                    if (s.limbs) made += LimbGhostsLocked(s, w, f);
                    made += BreastGhostsLocked(s, w, f);
                    made += TailGhostsLocked(s, w, f);
                }
            }

            for (auto& j : gj) {
                if (j.out || !HasGhosts(*j.s)) j.s->ghostWorld.reset();
                PpbTail::NoteGhosts(j.s->id, TailGhostCount(*j.s));
            }
            if (made > 0)
                if (const auto rep = E::TakeListShapeReport(); rep.fellBack > 0)
                    logger::warn("WCGHOST: {} list shape(s) made since the last report fell back to their FIRST capsule (this frame's {} debug ghost(s) "
                                 "among them) - {}", rep.fellBack, made, rep.lastFailure);
            if (made > 0 || g_ghostRemoved != removedWas) {
                std::size_t npcs = 0, tails = 0, tailNpcs = 0;
                for (const auto& sp : g_sets) {
                    npcs += HasGhosts(*sp) ? 1u : 0u;
                    const int tg = TailGhostCount(*sp);
                    tails += static_cast<std::size_t>(tg);
                    tailNpcs += tg > 0 ? 1u : 0u;
                }
                logger::info("WCGHOST: {} debug ghost(s) made, {} taken out this frame - {} standing for {} NPC(s) (layer 63, private group 0x{:04X}; "
                             "KEYFRAMED on her templates' poses, never offered) | (B58-2) of them TAIL World Collider ghosts: {} for {} tailed NPC(s)", made,
                             g_ghostRemoved - removedWas, g_ghostLive, npcs, g_ghostGroup, tails, tailNpcs);
            }
        }

        void DropBodies(Set& s) {
            GhostsOut(s);
            for (int k = 0; k < kAll; ++k) {
                if (s.body[k]) {
                    s.body[k] = nullptr;
                    ++g_leaked;
                    ++g_tplDropped;
                }
                s.tplCaps[k] = 0;
                g_leaked += s.spare[k].size();
                g_tplDropped += s.spare[k].size();
                s.spare[k].clear();
                s.posed[k] = false;

                const std::size_t tw = (s.twin[k] ? 1u : 0u) + s.twinSpare[k].size();
                g_leaked += tw;
                g_tplDropped += tw;
                s.twin[k]     = nullptr;
                s.twinCaps[k] = 0;
                s.twinMask[k] = 0;
                s.twinSpare[k].clear();
                s.hipWhole[k] = false;
            }
            if (s.limbs) DropLimbTemplates(*s.limbs);
        }

        struct WornPend {
            std::uint64_t                         seq{ 0 };
            bool                                  birth{ false };
            std::uint32_t                         gen{ 0 };
            std::unique_ptr<Prep>                 prep;
            std::string                           why, name;
            std::uint64_t                         frame{ 0 };
            std::chrono::steady_clock::time_point t{};
            bool                                  answered{ false };
            FwDone                                done;
            bool                                  limbOnly{ false };
        };
        std::unordered_map<RE::FormID, WornPend> g_wornPend;
        std::uint64_t                            g_wornSeq = 0;

        void WornPark(RE::FormID a_id, bool a_birth, std::uint32_t a_gen, std::unique_ptr<Prep> a_prep, std::string a_why, const std::string& a_name) {
            if (const auto it = g_wornPend.find(a_id); it != g_wornPend.end()) {
                if (it->second.prep) RetireRefs(*it->second.prep);
                g_wornPend.erase(it);
            }
            WornPend& wp = g_wornPend[a_id];
            wp.seq       = ++g_wornSeq;
            wp.birth     = a_birth;
            wp.gen       = a_gen;
            wp.why       = std::move(a_why);
            wp.name      = a_name;
            wp.frame     = g_frame;
            wp.t         = std::chrono::steady_clock::now();
            std::shared_ptr<WornJob> job = std::move(a_prep->wornJob);
            wp.prep                      = std::move(a_prep);
            FwPost(g_fw.load(std::memory_order_acquire), a_id, wp.seq, std::move(job));
            ++(a_birth ? g_ws.postedBirth : g_ws.posted);
        }

        struct WornReAsk {
            std::uint32_t gen{ 0 };
            std::uint64_t seq{ 0 };
            std::string   why;
            bool          rebuilt{ false };
        };
        std::unordered_map<RE::FormID, WornReAsk> g_wornReAsk;
        void WornDrop(RE::FormID a_id, WornPend& a_wp, const char* a_why, bool a_log) {
            const bool reAsk = !a_wp.birth && !a_wp.limbOnly && ObjectHold::WcWornDropReAskOn();
            const bool rebuilt = a_wp.why.find("after a REBUILT") != std::string::npos;
            if (a_log)
                logger::info("WCBODY {:08X} '{}': the armour fit's answer for her {} is DROPPED - {} (job {}, posted {} frame(s) ago); {}", a_id, a_wp.name,
                             a_wp.birth ? "BUILD" : "RESIZE", a_why, a_wp.seq, g_frame - a_wp.frame,
                             a_wp.birth ? "her next scan queues her again"
                             : reAsk    ? fmt::format("her {} core stands; her next size check ASKS AGAIN while that core stands (wcWornDropReAsk 1)",
                                                      rebuilt ? "AS SIZED (a REBUILT's)" : "old")
                                        : std::string("her old core stands; her next size check decides again"));
            if (reAsk) g_wornReAsk[a_id] = WornReAsk{ a_wp.gen, a_wp.seq, a_why ? a_why : "?", rebuilt };
            if (a_wp.prep) RetireRefs(*a_wp.prep);
            ++g_ws.dropStale;
        }

        void WornPoll(bool a_log) {
            Fw* fw = g_fw.load(std::memory_order_acquire);
            if (!fw) return;
            std::vector<FwDone> got;
            FwTake(fw, got);
            for (auto& d : got) {
                ++g_ws.answers;
                g_ws.workerUs += d.ans.us;
                g_ws.workerMax = (std::max)(g_ws.workerMax, d.ans.us);

                if (!d.ans.fault && d.job)
                    if (const auto k = g_wornKept.find(d.id); k != g_wornKept.end() && k->second.dec && k->second.dec == d.job->dec) {
                        k->second.caps   = d.job->caps;
                        k->second.reach  = d.job->reach;
                        k->second.level4   = d.job->level >= 4;
                        k->second.skinMode = d.job->skinMode;
                        k->second.sinkW    = d.job->sinkW;
                        k->second.f6       = d.job->f6;
                        k->second.grooveU  = d.job->grooveU;
                        k->second.plate    = d.job->plate;
                        k->second.fwd      = d.job->fwd;
                        k->second.topDrop  = d.job->topDrop;
                        k->second.stepRule = d.job->stepRule;
                        k->second.capOwn   = d.job->capOwn;
                        k->second.growShare = d.job->growShare;
                        k->second.rigUnder  = d.job->rigUnder;
                        k->second.beltBand  = d.job->beltBand;
                        k->second.beltBandU = d.job->beltBandU;
                        k->second.hug       = d.job->hug;
                        k->second.butt      = d.job->butt;
                        if (d.job->limb) k->second.limbCaps = d.job->limb->caps;
                        else k->second.limbCaps.clear();
                        k->second.ans    = d.ans;
                        k->second.hasAns = true;
                    }
                const auto it = g_wornPend.find(d.id);
                if (it == g_wornPend.end() || it->second.seq != d.seq || it->second.answered) {
                    ++g_ws.dropArrive;
                    if (a_log)
                        logger::info("WCBODY {:08X}: an armour fit answer (job {}) is DROPPED on arrival - a newer job of hers replaced it, or her parked "
                                     "work was dropped (a load, wcBody 0, her core went)", d.id, d.seq);
                    continue;
                }
                it->second.answered = true;
                it->second.done     = std::move(d);
            }
        }

        WornPend* WornResizeAnswer(const Set& s, const void* a_root) {
            const auto it = g_wornPend.find(s.id);
            if (it == g_wornPend.end()) return nullptr;
            WornPend& wp = it->second;
            if (!wp.answered || wp.birth || wp.gen != s.generation || !wp.prep || wp.prep->root3D != a_root || wp.limbOnly) return nullptr;
            return &wp;
        }

        WornPend* LimbOnlyAnswer(const Set& s, const void* a_root) {
            const auto it = g_wornPend.find(s.id);
            if (it == g_wornPend.end()) return nullptr;
            WornPend& wp = it->second;
            if (!wp.limbOnly || !wp.answered || wp.birth || wp.gen != s.generation || !wp.prep || wp.prep->root3D != a_root || !wp.prep->limbs) return nullptr;
            return &wp;
        }

        const WornPend* LimbPendOf(RE::FormID a_id) {
            const auto it = g_wornPend.find(a_id);
            return (it != g_wornPend.end() && it->second.limbOnly) ? &it->second : nullptr;
        }

        void WornApply(WornPend& a_wp) {
            WornNote&     w = (a_wp.prep->route == kRouteData ? a_wp.prep->tgeo : a_wp.prep->geo).worn;
            const FwDone& d = a_wp.done;
            w.mathUs        = d.ans.us;
            w.ageFrames     = g_frame - a_wp.frame;
            w.ageMs         = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a_wp.t).count();
            if (d.ans.fault || !d.job || !d.job->dec) {
                w.fitted = false;
                w.why    = fmt::format("the fit worker FAULTED in her maths (exception 0x{:08X}) - her core as captured (fails closed)", d.ans.fault);
                ++g_ws.failed;
                logger::warn("WCBODY {:08X} '{}': the armour fit's maths FAULTED on the fit worker (exception 0x{:08X}) - her core is built as captured",
                             d.id, a_wp.name, d.ans.fault);
                if (a_wp.prep->limbs && (!d.job || d.job->limb)) a_wp.prep->limbs->wornText = "skin size - the fit worker FAULTED in her maths (fails closed)";
                return;
            }
            WornFill(w, *d.job, d.ans);
            if (d.job->limb && a_wp.prep->limbs) LimbFill(*a_wp.prep->limbs, *d.job, d.ans);
            w.us      = w.snapUs + d.ans.us;
            w.savedUs = d.ans.us + (w.ptsReused ? w.decUs : 0.0);
            g_ws.savedUs += w.savedUs;
            g_ws.ageSum += w.ageFrames;
            g_ws.ageMax = (std::max)(g_ws.ageMax, w.ageFrames);
            ++(a_wp.birth ? g_ws.appliedBirth : g_ws.applied);
        }

        void WornSweep(bool a_log) {
            const Fw*  fw   = g_fw.load(std::memory_order_acquire);
            const bool dead = fw && fw->dead.load(std::memory_order_acquire);
            for (auto it = g_wornPend.begin(); it != g_wornPend.end();) {
                WornPend&   wp  = it->second;
                const Set*  s   = wp.birth ? nullptr : FindSet(it->first);
                const char* why = wp.answered                                    ? "it arrived, but her core / 3D / world changed since the post"
                                  : !wp.birth && (!s || s->generation != wp.gen) ? "her core swapped or went before it arrived"
                                  : dead                                         ? "the fit worker stopped"
                                                                                 : nullptr;
                if (!why) {
                    ++it;
                    continue;
                }
                WornDrop(it->first, wp, why, a_log);
                it = g_wornPend.erase(it);
            }
        }

        void WornDropAll(const char* a_why) {
            const std::size_t n = g_wornPend.size(), k = g_wornKept.size();
            for (auto& e : g_wornPend)
                if (e.second.prep) RetireRefs(*e.second.prep);
            g_wornPend.clear();
            g_wornKept.clear();
            g_wornReAsk.clear();
            g_buttDressSaid.clear();
            std::size_t q = 0;
            if (Fw* fw = g_fw.load(std::memory_order_acquire)) q = FwDrain(fw);
            if (n || k || q)
                logger::info("WCBODY: the armour fit's parked work dropped ({}) - {} NPC(s) waiting for the fit worker, {} NPC(s)' kept points, {} job(s) / "
                             "answer(s) in the worker's queue", a_why, n, k, q);
        }

        void WornCensus() {
            Fw* fw = g_fw.load(std::memory_order_acquire);
            if (!fw && g_wornKept.empty() && g_wornPend.empty() && !g_ws.Any()) return;
            if (!ObjectHold::WcWornReuseOn()) g_wornKept.clear();
            for (auto it = g_wornKept.begin(); it != g_wornKept.end();)
                it = (!FindSet(it->first) && !g_wornPend.count(it->first)) ? g_wornKept.erase(it) : std::next(it);
            const std::uint64_t rep = fw ? fw->replaced.exchange(0, std::memory_order_relaxed) : 0;
            if (!g_ws.Any() && !rep) return;
            const WornStats&    s   = g_ws;
            const std::uint64_t app = s.applied + s.appliedBirth;
            logger::info("WCBODY armour fit, 10 s (wcWornAsync {} / wcWornReuse {}): {} fit(s) - {} SYNC on PPB's frame code, {} posted to the fit worker ({} "
                         "resize(s) + {} build(s)), {} applied ({} resize(s) + {} build(s); after {:.1f} frame(s) avg, {} max), {} failed | dropped: {} replaced "
                         "in its queue by a newer job of hers, {} superseded on arrival, {} not applied (her core / 3D / world changed) | PPB's frame code paid "
                         "{:.0f} us in snapshots (max {:.0f}) + {:.0f} us of SYNC maths; the worker {:.0f} us of maths (max {:.0f}) | the frame code saved ~{:.0f} "
                         "us against the old path | her points: {} read, {} reused; {} answer(s) reused | {} NPC(s) keep their points, {} wait for an answer{}{}",
                         ObjectHold::WcWornAsyncOn() ? 1 : 0, ObjectHold::WcWornReuseOn() ? 1 : 0, s.fits, s.sync, s.posted + s.postedBirth, s.posted,
                         s.postedBirth, app, s.applied, s.appliedBirth, app ? static_cast<double>(s.ageSum) / static_cast<double>(app) : 0.0, s.ageMax,
                         s.failed, rep, s.dropArrive, s.dropStale, s.snapUs, s.snapMax, s.mathFrameUs, s.workerUs, s.workerMax, s.savedUs, s.ptsRead,
                         s.ptsReused, s.ansReused, g_wornKept.size(), g_wornPend.size(),
                         s.rebuiltAsync ? fmt::format(" | REBUILT async {} posted (wcWornRebuiltAsync 1: her core + limbs stood AS SIZED meanwhile)", s.rebuiltAsync)
                                        : std::string(),
                         fw && fw->dead.load(std::memory_order_acquire) ? " | the fit worker STOPPED: every fit runs its maths on the frame" : "");
            g_ws = WornStats{};
        }

        double GlideNowS() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
        Offset OffsetInUse(const Set& s, int k, float a_glideS, double a_nowS) {
            if (!(a_glideS > 0.f) || !(s.glT0[k] > 0.0)) return s.off[k];
            const double e = (a_nowS - s.glT0[k]) / static_cast<double>(a_glideS);
            if (!(e < 1.0)) return s.off[k];
            const float t = e > 0.0 ? static_cast<float>(e) : 0.f;
            Offset o;
            for (int c = 0; c < 3; ++c) o.P[c] = s.glFrom[k].P[c] + (s.off[k].P[c] - s.glFrom[k].P[c]) * t;
            float q0[4], q1[4], q[4];
            E::QuatFromRot(s.glFrom[k].R, q0);
            E::QuatFromRot(s.off[k].R, q1);
            E::NlerpQuat(q0, q1, t, q);
            E::RotFromQuat(q, o.R);
            return o;
        }

        void PoseSet(Set& s, float a_dt, int a_only = -1) {
            const float  glideS = ObjectHold::RigWorldOffsetBlendS();
            const double glideNowS = glideS > 0.f ? GlideNowS() : 0.0;
            const bool  longFrame = !(a_dt > 1e-4f) || a_dt > kLongFrameS;
            const float inv       = longFrame ? 0.f : 1.f / a_dt;
            float       fastest   = (s.seat || longFrame) ? 1e9f : 0.f;

            const bool pelvAny = ArmIK::TurnMirrorPelvisWcAny();

            const bool pfAny = GrabDiag::PelvisFollowAny();
            for (int k = 0; k < kAll; ++k) {
                if (a_only >= 0 && k != a_only) continue;
                s.posed[k] = false;
                auto* n = s.ride[k].get();
                if (!n || !s.body[k]) continue;
                const Pose ps = PoseOf(n);
                float      tR[9], tP[3];
                const Offset oiu = OffsetInUse(s, k, glideS, glideNowS);
                TargetOf(ps, oiu, tR, tP);
                s.poseOff[k] = oiu;
                if (pfAny && kDef[k].slot == 11) {
                    float Pw[9], pw[3];
                    if (GrabDiag::PelvisFollowWc(s.id, s.root3D, s.tplCaps[k], Pw, pw)) {
                        float R2[9], P2[3];
                        E::MulRot(Pw, tR, R2);
                        E::MulVec(Pw, tP, P2);
                        std::memcpy(tR, R2, sizeof tR);
                        for (int c = 0; c < 3; ++c) tP[c] = P2[c] + pw[c];
                    }
                }
                if (pelvAny && kDef[k].slot == 11) {
                    float Rw[9], tw[3];
                    if (ArmIK::TurnMirrorPelvisWc(s.id, s.root3D, Rw, tw)) {
                        float R2[9], P2[3];
                        E::MulRot(Rw, tR, R2);
                        E::MulVec(Rw, tP, P2);
                        std::memcpy(tR, R2, sizeof tR);
                        for (int c = 0; c < 3; ++c) tP[c] = P2[c] + tw[c];
                    }
                }
                bool target = true;
                for (float x : tR) target = target && std::isfinite(x);
                for (float x : tP) target = target && std::isfinite(x);
                if (target) {
                    std::memcpy(s.pose[k].R, tR, sizeof(tR));
                    for (int c = 0; c < 3; ++c) {
                        s.pose[k].P[c] = tP[c] * kSkyrimToHavok;
                        s.pose[k].v[c] = s.pose[k].w[c] = 0.f;
                    }
                    s.posed[k] = true;
                }
                if (a_only >= 0) return;
                const float dx = ps.P[0] - s.lastP[k][0], dy = ps.P[1] - s.lastP[k][1], dz = ps.P[2] - s.lastP[k][2];
                const float d2   = dx * dx + dy * dy + dz * dz;
                const bool  jump = d2 > kJumpU * kJumpU;
                if (s.seat || longFrame || jump) fastest = 1e9f;
                else fastest = (std::max)(fastest, std::sqrt(d2) * inv);
                std::memcpy(s.lastP[k], ps.P, sizeof(ps.P));
            }
            if (a_only >= 0) return;
            s.speedU    = fastest;
            s.seat      = false;
            s.poseFrame = g_frame;
        }

        Offset LimbOffsetInUse(const LimbBody& b, float a_glideS, double a_nowS) {
            if (!(a_glideS > 0.f) || !(b.glT0 > 0.0)) return b.off;
            const double e = (a_nowS - b.glT0) / static_cast<double>(a_glideS);
            if (!(e < 1.0)) return b.off;
            const float t = e > 0.0 ? static_cast<float>(e) : 0.f;
            Offset      o;
            for (int c = 0; c < 3; ++c) o.P[c] = b.glFrom.P[c] + (b.off.P[c] - b.glFrom.P[c]) * t;
            float q0[4], q1[4], q[4];
            E::QuatFromRot(b.glFrom.R, q0);
            E::QuatFromRot(b.off.R, q1);
            E::NlerpQuat(q0, q1, t, q);
            E::RotFromQuat(q, o.R);
            return o;
        }

        __declspec(noinline) void PoseLimbs(Set& s, float a_dt, int a_part = 0, bool a_gap = false) {
            LimbSet* L = s.limbs.get();
            if (!L) return;
            const float  glideS    = ObjectHold::RigWorldOffsetBlendS();
            const double glideNowS = glideS > 0.f ? GlideNowS() : 0.0;
            const bool   longFrame = !(a_dt > 1e-4f) || a_dt > kLongFrameS;
            const float  inv       = longFrame ? 0.f : 1.f / a_dt;
            for (int i = 0; i < kLimbs; ++i) {
                if (a_part != 0 && (kLimbDef[static_cast<std::size_t>(i)].slot == 8) != (a_part == 1)) continue;
                LimbBody& b = L->body[i];
                b.posed     = false;
                auto* n     = b.ride.get();
                if (!n || !b.tpl || !IsInside(n, s.root3D)) {
                    b.speedU = 1e9f;
                    if (a_gap && n && b.tpl && b.poseOk) {
                        float gR[9], gP[3];
                        TargetOf(PoseOf(n), LimbOffsetInUse(b, glideS, glideNowS), gR, gP);
                        bool fin = true;
                        for (float x : gR) fin = fin && std::isfinite(x);
                        for (float x : gP) fin = fin && std::isfinite(x);
                        if (fin) {
                            std::memcpy(b.pose.R, gR, sizeof(gR));
                            for (int c = 0; c < 3; ++c) b.pose.P[c] = gP[c] * kSkyrimToHavok;
                        }
                    }
                    continue;
                }
                const Pose ps = PoseOf(n);
                float      tR[9], tP[3];
                TargetOf(ps, LimbOffsetInUse(b, glideS, glideNowS), tR, tP);
                bool target = true;
                for (float x : tR) target = target && std::isfinite(x);
                for (float x : tP) target = target && std::isfinite(x);
                if (target) {
                    std::memcpy(b.pose.R, tR, sizeof(tR));
                    for (int c = 0; c < 3; ++c) {
                        b.pose.P[c] = tP[c] * kSkyrimToHavok;
                        b.pose.v[c] = b.pose.w[c] = 0.f;
                    }
                    b.posed  = true;
                    b.poseOk = true;
                }
                const float dx = ps.P[0] - b.lastP[0], dy = ps.P[1] - b.lastP[1], dz = ps.P[2] - b.lastP[2];
                const float d2 = dx * dx + dy * dy + dz * dz;
                b.speedU       = (L->seat || longFrame || d2 > kJumpU * kJumpU) ? 1e9f : std::sqrt(d2) * inv;
                std::memcpy(b.lastP, ps.P, sizeof(ps.P));
            }
            if (a_part != 1) L->seat = false;
            L->poseFrame = g_frame;
        }

        __declspec(noinline) void ReMeasureLimbs(RE::Actor* a_actor, Set& s, void* a_world, bool a_log) {
            LimbSet* L = s.limbs.get();
            if (!L || !a_actor || !ObjectHold::ActorRagdollAttached(a_actor) || Interop::IsActorGrabbedByPlayer(a_actor)) return;
            const float gs      = ObjectHold::RigWorldOffsetBlendS();
            int         changed = 0;
            for (int i = 0; i < kLimbs; ++i) {
                LimbBody& b = L->body[i];
                if (!b.tpl || !b.ride || !(b.speedU < kQuietUps) || BodyStateNow(b.ride.get(), a_world) != 2) continue;
                Offset o;
                void*  hk = BodyOn(b.ride.get(), nullptr);
                if (!hk || !OffsetOn(hk, b.ride.get(), o) || SameOffset(o, b.off)) continue;
                if (gs > 0.f) {
                    const double ns = GlideNowS();
                    b.glFrom        = LimbOffsetInUse(b, gs, ns);
                    b.glT0          = ns;
                }
                b.off  = o;
                b.from = 0;
                ++changed;
            }
            if (!changed) return;
            g_limbReseated += static_cast<std::uint64_t>(changed);
            if (a_log)
                logger::info("WCPCW {:08X} '{}': {} LIMB offset(s) re-measured in place while she stood still (driven, attached, not held; her riding nodes and "
                             "those limbs < {:.0f} u/s) - her limb templates follow them from this frame, no re-make; her OWN offsets (the kept memory untouched)",
                             s.id, s.name, changed, kQuietUps);
        }

        __declspec(noinline) void DropAllLimbs(const char* a_why) {
            std::size_t npcs = 0, tpls = 0;
            for (auto& sp : g_sets)
                if (sp->limbs) {
                    ++npcs;
                    tpls += DropLimbs(*sp);
                }
            std::size_t pend = 0;
            for (auto it = g_wornPend.begin(); it != g_wornPend.end();)
                if (it->second.limbOnly) {
                    if (it->second.prep) RetireRefs(*it->second.prep);
                    it = g_wornPend.erase(it);
                    ++pend;
                } else
                    ++it;
            g_limbsLive = false;
            if (npcs || pend)
                logger::info("WCPCW: {} - every limb World Collider DROPPED: {} NPC(s), {} template(s) + spare(s) (never freed: {} so far){}", a_why, npcs, tpls,
                             g_limbDropped, pend ? fmt::format("; {} limb-only re-make(s) waiting for the fit worker dropped", pend) : std::string());
        }

        float TurnDegOf(const float a_R[9], const float a_S[9]) {
            float m[9];
            E::MulRotT(a_R, a_S, m);
            const float c = (m[0] + m[4] + m[8] - 1.f) * 0.5f;
            return std::acos((std::max)(-1.f, (std::min)(1.f, c))) * 57.2957795f;
        }

        __declspec(noinline) void LimbCensus() {
            std::size_t npcs = 0, tpls = 0, caps = 0, spares = 0, posed = 0, driven = 0, other = 0;
            double      sumU = 0.0, sumDeg = 0.0;
            float       maxU = 0.f, maxDeg = 0.f;
            std::string worst;
            for (const auto& sp : g_sets) {
                const LimbSet* L = sp->limbs.get();
                if (!L) continue;
                ++npcs;
                auto* a    = RE::TESForm::LookupByID<RE::Actor>(sp->id);
                auto* cell = a ? a->GetParentCell() : nullptr;
                void* w    = cell ? static_cast<void*>(cell->GetbhkWorld()) : nullptr;
                for (int i = 0; i < kLimbs; ++i) {
                    const LimbBody& b = L->body[i];
                    tpls += b.tpl ? 1u : 0u;
                    caps += static_cast<std::size_t>(b.tplCaps);
                    spares += b.spare.size();
                    if (!b.tpl || !b.posed || L->poseFrame != g_frame || !b.ride) continue;
                    ++posed;
                    void* hk = BodyStateNow(b.ride.get(), w) == 2 ? BodyOn(b.ride.get(), nullptr) : nullptr;
                    float R[9], pm[3];
                    if (!hk || !E::BodyTransform(hk, R, pm)) {
                        ++other;
                        continue;
                    }
                    const float d[3] = { (b.pose.P[0] - pm[0]) / kSkyrimToHavok, (b.pose.P[1] - pm[1]) / kSkyrimToHavok, (b.pose.P[2] - pm[2]) / kSkyrimToHavok };
                    const float du = Len(d), dg = TurnDegOf(b.pose.R, R);
                    if (!std::isfinite(du) || !std::isfinite(dg)) {
                        ++other;
                        continue;
                    }
                    ++driven;
                    sumU += du;
                    sumDeg += dg;
                    if (du > maxU) {
                        maxU  = du;
                        worst = fmt::format("{:08X} '{}' {}", sp->id, sp->name, LimbName(i));
                    }
                    maxDeg = (std::max)(maxDeg, dg);
                }
            }
            logger::info("WCPCW limbs census: wcLimbs {}{} | {} NPC(s) carry {} limb template(s), {} capsules, {} posed this frame - {} | made {} rewritten {} "
                         "spare {} (re-used {}) dropped {} (never freed) | limb-only re-makes {} | limb offsets re-measured {}",
                         g_limbsNow, g_limbsNow > kLimbsBuilt ? fmt::format(" (runs as {} in this build)", kLimbsBuilt) : std::string(),
                         npcs, tpls, caps, posed, LimbOfferText(), g_limbNew, g_limbRewritten, spares, g_limbReused, g_limbDropped, g_limbRemade, g_limbReseated);
            if (posed)
                logger::info("WCPCW limbs pose (10 s): her limb templates vs her ragdoll body, this frame - where DRIVEN ({}): avg {:.2f} / max {:.2f} u{}, avg {:.1f} / "
                             "max {:.1f} deg | not driven (away / synced - the game holds it on her node: no compare) {}",
                             driven, driven ? sumU / static_cast<double>(driven) : 0.0, maxU, worst.empty() ? std::string() : " (" + worst + ")",
                             driven ? sumDeg / static_cast<double>(driven) : 0.0, maxDeg, other);
        }

        __declspec(noinline) std::unique_ptr<Prep> LimbDecide(RE::Actor* a_actor, RE::NiAVObject* a_root, const Set& s, bool& a_swap, std::string& a_why) {
            const WcData::FamilyData* lwf = DataFamilyOf(a_actor);
            if (!lwf) return nullptr;
            const LimbSig   now = LimbSigOf(a_actor, lwf, s.route);
            const WornPend* lp  = LimbPendOf(s.id);
            if (lp && lp->prep && lp->prep->limbs && SameLimbSig(now, lp->prep->limbs->sig)) return nullptr;
            if (s.limbs && SameLimbSig(now, s.limbs->sig)) return nullptr;
            auto p       = std::make_unique<Prep>();
            p->wornDefer = true;
            std::string why;
            if (Prepare(a_actor, a_root, *p, why) && p->limbs) {
                a_swap = true;
                a_why  = LimbSigWhy(s.limbs ? &s.limbs->sig : nullptr, now);
            }
            return p;
        }

        __declspec(noinline) void LimbPark(const Set& s, std::unique_ptr<Prep> a_prep, std::string a_why) {
            WornPark(s.id, false, s.generation, std::move(a_prep), std::move(a_why), s.name);
            g_wornPend[s.id].limbOnly = true;
        }

        __declspec(noinline) bool LimbAnswerTake(const Set& s, const void* a_root, std::unique_ptr<Prep>& a_prep, std::string& a_why) {
            WornPend* lp = LimbOnlyAnswer(s, a_root);
            if (!lp) return false;
            WornApply(*lp);
            a_why  = std::move(lp->why);
            a_prep = std::move(lp->prep);
            g_wornPend.erase(s.id);
            return true;
        }

        static_assert(sizeof(Prep) == 23008, "CloneForFit copies EVERY Prep member: a member added to Prep changes this size - add it to CloneForFit first");
        __declspec(noinline) std::unique_ptr<Prep> CloneForFit(const Prep& p) {
            auto c        = std::make_unique<Prep>();
            c->root3D     = p.root3D;
            c->rootHold   = p.rootHold;
            c->world      = p.world;
            for (int k = 0; k < kAll; ++k) c->ride[k] = p.ride[k];
            c->groupNode  = p.groupNode;
            c->geo        = p.geo;
            for (int k = 0; k < kAll; ++k) c->off[k] = p.off[k];
            c->group      = p.group;
            for (int r = 0; r < kRegions; ++r) c->mask[r] = p.mask[r];
            c->male       = p.male;
            c->beast      = p.beast;
            c->maskTxt    = p.maskTxt;
            c->missing    = p.missing;
            c->measureUs  = p.measureUs;
            c->kept       = p.kept;
            c->neckPart   = p.neckPart;
            c->maskNoNeck = p.maskNoNeck;
            c->neckFrom   = p.neckFrom;
            c->wornDefer  = p.wornDefer;
            c->wornJob    = p.wornJob;
            c->tgeo       = p.tgeo;
            c->route      = p.route;
            for (int k = 0; k < kAll; ++k) c->offFrom[k] = p.offFrom[k];
            if (p.limbs) c->limbs = std::make_unique<LimbSet>(*p.limbs);
            return c;
        }

        __declspec(noinline) void RebuiltAsyncSplit(Prep& p, std::unique_ptr<Prep>& a_clone) {
            a_clone = CloneForFit(p);
            p.wornJob.reset();
            static constexpr const char* kAsSized = "AS SIZED - her armour fit went to the fit worker (wcWornRebuiltAsync 1)";
            p.tgeo.worn.why = kAsSized;
            if (p.route != kRouteData) p.geo.worn.why = kAsSized;
            if (p.limbs) p.limbs->wornText = kAsSized;
        }

        __declspec(noinline) void RebuiltAsyncPark(const Set& s, std::unique_ptr<Prep>& a_clone) {
            const double snapUs = (a_clone->route == kRouteData ? a_clone->tgeo : a_clone->geo).worn.snapUs;
            WornPark(s.id, false, s.generation, std::move(a_clone), "her armour fit after a REBUILT (wcWornRebuiltAsync 1)", s.name);
            if (!g_wornReAsk.empty()) g_wornReAsk.erase(s.id);
            ++g_ws.rebuiltAsync;
            const auto it = g_wornPend.find(s.id);
            logger::info("WCBODY {:08X} '{}': REBUILT went ASYNC (wcWornRebuiltAsync 1) - her new core + limbs stand AS SIZED from this frame; her armour fit = "
                         "job {} on the fit worker (snapshot {:.0f} us on PPB's frame code)", s.id, s.name, it != g_wornPend.end() ? it->second.seq : 0, snapUs);
        }

        std::string StandsFor(const Geometry& g) {
            std::string t = fmt::format("{} core capsules stand for {} of her capsules (", CoreCaps(g), HerCaps(g));
            for (int k = 0; k < kBodies; ++k)
                t += fmt::format("{}{} {}", k ? ", " : "", kDef[k].label, g.body[k].herN);
            if (g.neck) t += fmt::format(", neck {}", g.body[kNeck].herN);
            t += ")";
            if (g.body[1].breastOut)
                t += fmt::format(" - of them {} Spine2 breast children her Havok breast's own World Collider (part 25) covers", g.body[1].breastOut);
            return t;
        }
        std::string DescribeBody(const Geometry& g, int a_k) {
            const BodyFit& f = g.body[a_k];
            std::string t = fmt::format("{} [{} capsule(s) for her {}: {}{}]", kDef[a_k].label, f.caps.size(), f.herN,
                                        f.generic ? (g.rebuilt ? "GENERIC fit (a REBUILT capsule layout - never compared with today's reference lists, WP3b) on "
                                                               : "GENERIC fit (no reference list matches hers) on ")
                                                  : "sized from ", f.family);
            if (!f.generic) t += fmt::format(" (her list {:.2f} u from it)", f.resid);
            if (f.addOn) {
                std::string sl;
                int         na = 0;
                for (int b = 0; b < 64;) {
                    if (!((f.addOn >> b) & 1u)) { ++b; continue; }
                    int e = b;
                    while (e + 1 < 64 && ((f.addOn >> (e + 1)) & 1u)) ++e;
                    sl += fmt::format("{}C{}{}", sl.empty() ? "" : ", ", b, e > b ? fmt::format("-C{}", e) : std::string());
                    na += e - b + 1;
                    b = e + 1;
                }
                t += fmt::format(" | {} ADD-ON capsule(s) of hers in the reference's buried seed slots ({}) - horns / antlers / ears (npcCap): left out of "
                                 "the match and the fit (with them her list stood {:.2f} u from it - over the 6 u limit) | her list shape 0x{:X} (its C15 0x{:X}){}",
                                 na, sl, f.residWith, reinterpret_cast<std::uintptr_t>(f.her.listPtr), reinterpret_cast<std::uintptr_t>(f.her.child15),
                                 f.addOnNpcCap == 0  ? std::string(" | no npcCap entry of hers for this slot: a shared-shape leak, or baked into her own "
                                                                   "skeleton NIF (Yvanni's horns) - her list shape above tells which")
                                 : f.addOnNpcCap > 0 ? fmt::format(" | her own npcCap entries for this slot: {}", f.addOnNpcCap)
                                                     : std::string());
            }
            for (size_t i = 0; i < f.caps.size(); ++i) {
                const Fitted& c = f.caps[i];
                const float   d[3] = { c.b[0] - c.a[0], c.b[1] - c.a[1], c.b[2] - c.a[2] };
                int nm = 0;
                for (int b = 0; b < 64; ++b) nm += (c.members >> b) & 1u ? 1 : 0;
                t += fmt::format(" | {} r {:.2f} len {:.2f}", c.kind, c.r, Len(d));
                if (c.copyOf >= 0) t += fmt::format(" = her C{} AS IT STANDS", c.copyOf);
                else if (c.placed)
                    t += " (PLACED on her measured SKIN line U -> T, see the `chest:` line - NOT sized from her capsules: its `float` is how "
                         "far her skin there stands outside her own capsules, nothing to fix)";
                else t += fmt::format(" ({} of her capsules size it, axial x{:.3f} radial x{:.3f})", nm, c.ka, c.kr);
                if (f.measured) {
                    const CapStat& s = f.stat[i];
                    t += fmt::format(" - her skin outside it (sink) avg {:.2f} max {:.2f} u ({} pts)", s.SinkMean(), s.sinkMax, s.nSink);
                    if (c.copyOf < 0) t += fmt::format(", it stands outside her (float) avg {:.2f} max {:.2f} u", s.FloatMean(), s.floatMax);
                }
            }
            if (!f.skipped.empty())
                t += " | SKIPPED (an invalid copy - the body keeps its other capsules): " + f.skipped;

            constexpr float kPlan[kBodies][2] = { { 0.08f, 0.06f }, { 0.54f, 0.38f }, { 0.44f, 0.25f }, { 0.43f, 0.37f }, { 0.28f, 0.11f } };
            if (f.measured && a_k < kBodies)
                t += fmt::format(" || {}: sink avg {:.2f} max {:.2f}, float avg {:.2f} max {:.2f} u (the plan for this body alone: {:.2f} / {:.2f})",
                                 kDef[a_k].label, f.whole.SinkMean(), f.whole.sinkMax, f.whole.FloatMean(), f.whole.floatMax, kPlan[a_k][0],
                                 kPlan[a_k][1]);
            return t;
        }

        std::string KnobsText(bool a_headThird, float a_chestProud, bool a_chestRide = false) {
            std::string t;
            if (a_headThird) t += " | wcHeadThird 1";
            if (a_chestProud > 0.f) t += fmt::format(" | wcChestProudU {:.2f}", a_chestProud);
            else if (a_chestProud < 0.f) t += " | wcChestProudU -1 (measure only)";
            if (a_chestRide) t += " | wcChestRide 1";
            return t;
        }

        std::string DescribeChest(const Geometry& g, bool a_ride) {
            const ChestNote& n = g.chest;
            std::string t = "chest: ";
            if (n.line.read) {
                t += fmt::format("her measured upper-breast edge on her centreline U ({:.2f} {:.2f}) and breastbone top T ({:.2f} {:.2f}) in her "
                                 "Spine2 node frame, leans {:.1f} deg",
                                 n.line.Un[1], n.line.Un[2], n.line.Tn[1], n.line.Tn[2], n.line.leanDeg);
                if (n.ok) {
                    t += fmt::format(" | at U her skin stands {:+.2f} u outside region 20's two capsules (= how deep an amulet sits there today)", n.gapU);
                    if (n.haveC)
                        t += fmt::format("; at her measured sternum point between her breasts ({:.2f} {:.2f}) {:+.2f} u", n.Cn[1], n.Cn[2], n.gapC);
                }
                t += " | ";
            }
            if (n.bar)
                t += fmt::format("sternum capsule: A ({:.2f} {:.2f} {:.2f}) B ({:.2f} {:.2f} {:.2f}) r {:.2f} in her body frame, its ridge {:.2f} u "
                                 "outside that line (wcChestProudU {:.2f})",
                                 n.A[0], n.A[1], n.A[2], n.B[0], n.B[1], n.B[2], n.r, g.chestProud, g.chestProud);
            else
                t += "NO sternum capsule: " + n.why;

            if (a_ride && n.bar)
                t += n.rides ? " | wcChestRide 1: placed with her KEPT chest-body offset of THIS build - the bar RIDES her chest body: a "
                               "later shift of that offset does not re-place it (no RESIZED)"
                             : " | wcChestRide 1: NOT riding yet - this build had no KEPT chest-body offset to place it with (her first "
                               "seconds, or wcBodyKeepOffset 0): a shift of her offset still re-places it (one RESIZED), as with wcChestRide 0 - "
                               "EXCEPT while she is not attached (B59-1: sitting / leaning / ragdoll / AI off - no offset can be kept then): her size "
                               "check places it with THIS build's own offset, so a seated offset shift never resizes her (WCBODY SEATED)";
            return t;
        }

        void RideReceipt(RE::Actor* a_actor, Set& s, const Offset& a_fk, bool a_log) {
            ChestNote& n = s.geo.chest;
            Offset     placed, seen;
            std::memcpy(placed.R, n.offR, sizeof placed.R);
            std::memcpy(placed.P, n.offP, sizeof placed.P);
            std::memcpy(seen.R, n.seenR, sizeof seen.R);
            std::memcpy(seen.P, n.seenP, sizeof seen.P);
            float moved = 0.f, off = 0.f;
            for (const float* x : { n.A, n.B }) {
                float was[3], now[3];
                Reframe(placed, seen, x, was);
                Reframe(placed, a_fk, x, now);
                moved = (std::max)(moved, Dist3(was, now));
                off   = (std::max)(off, Dist3(x, now));
            }
            if (!(moved > kTolEndU)) return;
            std::memcpy(n.seenR, a_fk.R, sizeof n.seenR);
            std::memcpy(n.seenP, a_fk.P, sizeof n.seenP);
            if (!a_log) return;
            Offset     k;
            const bool kept = ObjectHold::WcBodyKeepOffsetOn() && KeptOffset(a_actor, kDef[1].slot, false, k.R, k.P);
            logger::info("WCBODY {:08X} '{}' chest: her chest body's {} moved {:.2f} u - the bar rides it, NOT re-placed (wcChestRide 1); it "
                         "stands up to {:.2f} u off her measured skin line until her next rebuild",
                         s.id, s.name, kept ? "kept place" : "place in use", moved, off);
        }
        void LogGeometry(const Set& s, const char* a_what, const std::string& a_why, const Prep* a_p) {
            const bool ride = ObjectHold::WcChestRideOn();
            const Geometry& g = s.tgeo;
            logger::info("WCPCW {:08X} '{}': TEMPLATES {} gen {}{} - THE CORE WORLD COLLIDER (in no game world, posed into her PCW): {} | wcBodyScale {:.2f} | head part {} mask 0x{:X}, upper body "
                         "part {} mask 0x{:X}, torso + hips part {} mask 0x{:X} | group 0x{:04X} | {}{} | {} | body offsets max {:.2f} u{}{}{}{}",
                         s.id, s.name, a_what, s.generation, a_why.empty() ? std::string() : fmt::format(" ({})", a_why), StandsFor(g),
                         g.scale, kRegionPart[0], s.mask[0], kRegionPart[1], s.mask[1], kRegionPart[2], s.mask[2], s.group,
                         s.male ? "male" : "female", s.beast ? " beast" : "",
                         g.wearer && g.data && g.bustSide
                             ? "her Havok breast's World Collider = her breast rows (wcBreastRows 2, riding her breast): Spine2 + the front shell fit her armour "
                               "around them; her rows grow with it, proportionally"
                         : g.wearer ? "her Havok breast's World Collider exists: Spine2's core capsules never cover her bust (that World Collider does)"
                                      : (s.male ? "no bust (male)" : "no Havok breast World Collider: her two breast capsules ride along AS THEY STAND (bust, plan E4)"),
                         [&s] {
                             float lag = 0.f;
                             for (const auto& o : s.off) lag = (std::max)(lag, Len(o.P));
                             return lag;
                         }(),

                         a_p && a_p->kept > 0 ? fmt::format(" ({} of {} are the KEPT offsets - measured while her body was driven and she "
                                                            "stood still - not this moment's: wcBodyKeepOffset 1)", a_p->kept, kBodies)
                                              : std::string(),
                         a_p && !a_p->missing.empty() ? " | NOT in a mask:" + a_p->missing : std::string(),
                         a_p && a_p->measureUs > 0.0 ? fmt::format(" | receipt {:.0f} us", a_p->measureUs) : std::string(),

                         KnobsText(g.headThird, g.chestProud, ride) + (g.neckAsked ? " | wcNeck 1" : ""));
            for (int k = 0; k < kBodies; ++k) logger::info("WCPCW {:08X}   {}", s.id, DescribeBody(g, k));

            if (g.neckAsked) {
                if (g.neck)

                    logger::info("WCPCW {:08X}   {} | rides '{}' in the {}, her neck's ragdoll part {} in its mask - a rig that "
                                 "reads region {} meets this keyframed neck instead of her real one | placed with her {}",
                                 s.id, DescribeBody(g, kNeck), kDef[kNeck].node,
                                 s.neckPartNow == PPBWC::kPartNeck
                                     ? fmt::format("NECK region (part {}: its OWN part since a rig READ region 3 - WC API v3)", PPBWC::kPartNeck)
                                     : fmt::format("UPPER BODY region (part {})", kRegionPart[kDef[kNeck].region]),
                                 s.neckPart, s.neckPartNow == PPBWC::kPartNeck ? "3 (and 20, whose mask keeps her neck's bit)" : "20",
                                 !a_p ? "neck offset" : a_p->neckFrom == 1 ? "KEPT neck offset"
                                 : a_p->neckFrom == 2 ? "Spine2's KEPT shift (her neck has none kept yet and her ragdoll is away)" : "neck offset of this moment");
                else
                    logger::info("WCPCW {:08X}   neck: NO stand-in - {} (wcNeck 1) - her real neck stays as it is, a rig keeps meeting it; region 20 = "
                                 "her Spine2 alone", s.id, g.neckWhy);
            }

            if (g.chest.asked) logger::info("WCPCW {:08X}   {}", s.id, DescribeChest(g, ride));

            if (g.worn.level > 0) logger::info("WCPCW {:08X}   {}", s.id, DescribeWorn(g));

            CapStat w;
            for (int k = 0; k < kBodies + (g.neck ? 1 : 0); ++k) {
                const auto& b = g.body[k];
                w.sinkW += b.whole.sinkW; w.sinkSum += b.whole.sinkSum; w.sinkMax = (std::max)(w.sinkMax, b.whole.sinkMax);
                w.floatW += b.whole.floatW; w.floatSum += b.whole.floatSum; w.floatMax = (std::max)(w.floatMax, b.whole.floatMax);
            }
            if (g.body[0].measured)
                logger::info("WCPCW {:08X}   whole core vs her capsules, each body alone: sink avg {:.2f} max {:.2f} u, float avg {:.2f} max {:.2f} u "
                             "(plan 06 'slightly inside, balanced': these 5 bodies alone ~0.4 / ~0.3 u; with her neighbours counted - Spine1 over "
                             "Spine0's top, the arms' shoulder caps - the whole body 0.20 / 0.14 u)",
                             s.id, w.SinkMean(), w.sinkMax, w.FloatMean(), w.floatMax);
        }

        void Scan() {
            auto* pl = RE::ProcessLists::GetSingleton();
            if (!pl) return;
            float me[3];
            HmdPos(me);
            struct Cand { RE::FormID id; float d; };
            std::vector<Cand> cands;

            for (auto& h : pl->highActorHandles) {
                auto  ap = h.get();
                auto* a  = ap.get();

                if (a && a->Get3D(false) && !a->IsDisabled() && !PpbApi::IsExcludedActor(a) && Restraint::Covers(a) && GrabDiag::IsWerewolfActor(a)) {
                    constexpr const char* kWhy = "a werewolf: left out by design";
                    if (auto& said = g_waitSaid[a->GetFormID()]; said != kWhy) {
                        said = kWhy;
                        if (ObjectHold::WcBodyLogOn())
                            logger::info("WCBODY {:08X} '{}': {} - no core World Collider for her; her three regions answer `none` (a rig keeps its own colliders)",
                                         a->GetFormID(), a->GetName(), kWhy);
                    }
                }
                if (!a || !a->Get3D(false) || !Wanted(a)) continue;
                const RE::FormID id = a->GetFormID();
                if (FindSet(id)) continue;
                const auto  p = a->GetPosition();
                const float d[3] = { p.x - me[0], p.y - me[1], p.z - me[2] };
                cands.push_back({ id, Len(d) });
            }
            std::stable_sort(cands.begin(), cands.end(), [](const Cand& x, const Cand& y) { return x.d < y.d; });
            g_queue.clear();
            for (const auto& c : cands) g_queue.push_back(c.id);

        }

        void ReleaseAll(const char* a_why) {

            GhostsOutAll(a_why);
            const std::size_t n = g_sets.size();
            g_nRemoved += n;
            for (auto& s : g_sets) RetireRefs(*s);
            for (auto& s : g_sets) DropBodies(*s);
            WornDropAll(a_why);
            g_sets.clear();
            ++g_setsEpoch;
            g_rideLeft[0] = g_rideLeft[1] = true;
            g_queue.clear();
            PublishPartMasks();
            {
                std::lock_guard lk(g_pubMx);
                g_pub.clear();
            }
            if (n) logger::info("WCPCW: every core World Collider template DROPPED - {} NPC(s) ({}); {} template(s) dropped so far (never freed, PPB's "
                                "convention)", n, a_why, g_leaked);
        }
    }  // namespace

    // ────────────────────────────────────────────────────────────────────────
    bool Live() { return g_live.load(std::memory_order_relaxed); }

    bool RegionAsked(std::uint32_t a_part) {
        const int r = RegionOfPart(a_part);
        return r >= 0 && (g_askedMask.load(std::memory_order_relaxed) & (1u << r)) != 0;
    }

    void NoteFilterAsk(std::uint32_t a_infoA, std::uint32_t a_infoB) {

        if (!g_live.load(std::memory_order_relaxed)) return;
        const std::uint32_t la = a_infoA & 0x7Fu, lb = a_infoB & 0x7Fu;
        const std::uint32_t pa = (a_infoA >> 8) & 0x1Fu, pb = (a_infoB >> 8) & 0x1Fu;
        const bool ra = la == PPBWC::kLayer && (pa == 23u || pa == 26u);
        const bool rb = lb == PPBWC::kLayer && (pb == 23u || pb == 26u);
        if (ra == rb) return;
        const std::uint32_t lo = ra ? lb : la, po = ra ? pb : pa;
        if (lo == PPBWC::kLayer) {
            const int r = RegionOfPart(po);
            if (r >= 0) g_askWc[r].fetch_add(1, std::memory_order_relaxed);
            return;
        }
        if (lo != 8u && lo != 32u && lo != 33u) return;
        for (int r = 0; r < kRegions; ++r)
            if ((g_regionParts[r].load(std::memory_order_relaxed) >> po) & 1u) {
                g_askPrec[r].fetch_add(1, std::memory_order_relaxed);
                return;
            }
    }

    std::uint32_t DownOf(RE::Actor* a_actor) {
        if (!a_actor) return 0;
        if (a_actor->IsInRagdollState()) return 1;
        if (auto* st = a_actor->AsActorState(); st && static_cast<int>(st->GetKnockState()) != 0) return 1;
        const auto l = a_actor->GetLifeState();
        return (l == RE::ACTOR_LIFE_STATE::kDead || l == RE::ACTOR_LIFE_STATE::kDying) ? 1u : 0u;
    }

    bool GetBodyRegion(std::uint32_t a_actorFormId, std::uint32_t a_region, PPBWC::BodyRegionSet* a_out) {
        if (!a_out || a_out->size < 2 * sizeof(std::uint32_t) || a_region >= PPBWC::kRegionCount) return false;

        if (NeckAskRefused(a_region, ObjectHold::WcNeckPartOn())) {
            g_neckRefused.fetch_add(1, std::memory_order_relaxed);
            if (!g_neckRefusedSaid.exchange(true, std::memory_order_relaxed)) NeckAskReceipt(false, a_out->size);
            return false;
        }
        g_apiCalls.fetch_add(1, std::memory_order_relaxed);
        if (const std::uint32_t bit = 1u << a_region; !(g_askedMask.fetch_or(bit, std::memory_order_acq_rel) & bit)) {

            if (a_region >= PPBWC::kRegionArms)
                LimbAskReceipt(a_region, a_out->size);
            else {
                g_refilterAsked.store(true, std::memory_order_release);
                if (a_region == PPBWC::kRegionNeck) NeckAskReceipt(true, a_out->size);
                else
                    logger::info("WCBODY: a rig READ the {} region (slot 02) - from now on PPB hands every rig x {} pair (layer 56 parts 23 / 24 / 26 x "
                                 "part {}) to the rig (law L1, per region)", kRegionName[a_region], kRegionName[a_region], kRegionPart[a_region]);
            }
        }
        PPBWC::BodyRegionSet g = Fill(PPBWC::kLegSetNone, static_cast<int>(a_region), nullptr, 0, LimbStand{});
        {
            std::lock_guard lk(g_pubMx);
            if (const auto it = g_pub.find(Key(a_actorFormId, static_cast<int>(a_region))); it != g_pub.end()) g = it->second;
        }
        const std::uint32_t n = (std::min)(a_out->size, static_cast<std::uint32_t>(sizeof(g)));
        g.size = n;
        std::memcpy(a_out, &g, n);
        return true;
    }

    void ClearOnLoad() {
        ReleaseAll("a game is being loaded");
        g_waitSaid.clear();
        g_noBone.clear();
        g_earlySaid  = false;
        g_earlySince = "a game load";
        g_wcpcwSaid.clear();
        g_pubNote.clear();
        g_limbSaid.clear();
        g_kidSaid.clear();
        g_ghostRide.clear();
        g_hugTook.clear();
    }

    void HugTakenOf(std::uint32_t a_actorFormId, const char* const* a_names, std::uint32_t a_count, HugTakenCount& a_out) {
        a_out = HugTakenCount{};
        if (!a_count || !a_names) return;
        RE::Actor* const          a  = a_actorFormId ? RE::TESForm::LookupByID<RE::Actor>(a_actorFormId) : nullptr;
        const WcData::FamilyData* wf = a ? DataFamilyOf(a) : nullptr;
        if (!wf || wf->child || KidNow(a)) {
            a_out.ignored = a_count;
            a_out.noRows  = true;
            return;
        }
        const std::uint64_t now = HugAsksOf(a, wf, false, nullptr);
        const auto          it  = g_hugTook.find(a_actorFormId);
        const HugTookRec*   rec = it != g_hugTook.end() ? &it->second : nullptr;
        for (std::uint32_t i = 0; i < a_count; ++i) {
            const char* nm = a_names[i];
            int         ri = -1;
            for (int r = 0; nm && r < wf->rowCount && ri < 0; ++r)
                if (V8Rule::NameIs(nm, wf->rows[r].roleId)) ri = r;
            if (ri < 0 || HugClassOfRow(wf, ri) == 0u) {
                ++a_out.ignored;
                continue;
            }
            const WcData::Row& row = wf->rows[ri];
            const int          own = OwnerOf(row);
            if (own == V8Rule::kOwnerTail || own == V8Rule::kOwnerShlong) {
                ++a_out.kept;
                continue;
            }
            const int  slot = WcData::kNodes[row.node].slot;
            const bool limb = slot == 0 || slot == 1 || slot == 2 || (slot >= 8 && slot <= 10);
            if (limb && g_limbsNow <= 0) {
                ++a_out.kept;
                continue;
            }
            const std::uint64_t made = !rec ? 0u : (limb ? rec->limbHash : rec->coreHash);
            if (!now || made != now) {
                ++a_out.waiting;
                continue;
            }
            int t = V8Rule::kTakenKept;
            for (const auto& x : (limb ? rec->limb : rec->core))
                if (V8Rule::NameIs(x.name, row.roleId)) {
                    t = x.taken;
                    break;
                }
            ++(t == V8Rule::kTakenFitted ? a_out.fitted : t == V8Rule::kTakenFitting ? a_out.fitting : a_out.kept);
        }
    }

    bool PostFitJob(std::function<void()> a_job, std::function<void()> a_onFault) {
        bool started = false;
        Fw*  f       = FwGet(&started);
        if (!f || !a_job) return false;
        if (started)
            logger::info("WCBODY: the armour fit's WORKER started by a World Collider row fit (B67: wcHipFit / wcButtFitWorker) - ONE plain PPB thread, not a "
                         "PCW worker; the fits' maths run there, their answers land on PPB's frame code");
        {
            std::lock_guard lk(f->mx);
            f->side.emplace_back(std::move(a_job), std::move(a_onFault));
        }
        f->cv.notify_one();
        return true;
    }
    void DataSelfCheck() {
        {
            std::string hip;
            BuildHipRows(hip);
            logger::info("WCDATA hip rows (B67 wcHipFit, by DATA: a thigh row whose top end lies inside her WcCom; B99: a side with ONE = rank 1, WcThighPart2): {}", hip);
        }
        int         off = 0;
        std::string offTxt;
        for (int i = 0; i < WcData::kFamilyCount; ++i) {
            const WcData::FamilyData&            f   = WcData::kFamilies[i];
            const CapsuleDescriptor::FamilyDesc* d   = CapsuleDescriptor::DescOfFamily(f.id);
            const char*                          key = CapsuleDescriptor::FamilyKey(f.id);
            std::string                          why;
            if (!d) why = "the descriptor has no such family";
            else if (!key || std::strcmp(key, f.key) != 0) why = fmt::format("FamilyKey '{}' != the table's '{}'", key ? key : "?", f.key);
            else if (((d->famFlags & CapsuleDescriptor::kFamRtBaked) != 0) != (f.bodyFrame == WcData::Frame::RT)) why = "kFamRtBaked vs the table's body frame";
            else if (((d->famFlags & CapsuleDescriptor::kFamChild) != 0) != f.child) why = "kFamChild vs the table's child flag";
            for (int b = 0; why.empty() && b < f.boneCount; ++b) {
                const WcData::Node& nd = WcData::kNodes[f.bones[b].node];
                const char*         nm = nd.slot >= 0 ? GrabDiag::SlotNodeName(nd.slot, nd.left) : CapsuleDescriptor::RideNodeName(nd.rideNode);
                if (!nm || std::strcmp(nm, nd.name) != 0) why = fmt::format("its node '{}' is '{}' in PPB", nd.name, nm ? nm : "(none)");
            }
            int nWcCom = 0;
            if (const WcData::Bone* com = WcData::BoneOf(f, 11, false))
                for (int r = 0; r < com->count; ++r) {
                    const WcData::Row& row = f.rows[com->first + r];
                    nWcCom += (row.region == BodyScale::kWaist && row.owner == CapsuleDescriptor::BodyPart::None) ? 1 : 0;
                }
            if (!why.empty()) {
                g_dataOff[i] = true;
                ++off;
                offTxt += fmt::format("{}{}: {}", offTxt.empty() ? "" : "; ", f.key, why);
                logger::warn("WCDATA {}: DISABLED - {} (her NPCs take the LEGACY World Collider template)", f.key, why);
            }
            if (f.child)
                logger::info("WCDATA {}: {} rows on {} bones (md5 {:.8}), built in 2a: 0 (a child family - kids are not in 2a), carried: {}, WcCom rows: {}",
                             f.key, f.rowCount, f.boneCount, f.srcMd5, f.rowCount, nWcCom);
            else
                logger::info("WCDATA {}: {} rows on {} bones (md5 {:.8}), built in 2a: {}, carried: {}, WcCom rows: {}", f.key, f.rowCount, f.boneCount,
                             f.srcMd5, f.coreRows, f.rowCount - f.coreRows, nWcCom);
        }
        if (!off)
            logger::info("WCDATA self-check OK - {} families, {} rows: every family matches the descriptor (key, frame, child flag, its riding node names; its "
                         "WcCom rows counted); the {} adult families build their core World Colliders from these rows - 2a: as TEMPLATES, offered to her PCW and her neighbours'",
                         WcData::kFamilyCount, WcData::kRowTotal, [] { int n = 0; for (const auto& f : WcData::kFamilies) n += f.child ? 0 : 1; return n; }());
        else
            logger::warn("WCDATA self-check: {} famil{} DISABLED ({})", off, off == 1 ? "y" : "ies", offTxt);
    }

    void SetLeanFind(bool a_on) {
        if (a_on == g_leanFind) return;
        g_leanFind = a_on;
        g_setMemo  = SetMemo{};
    }
    int BodiesOf(std::uint32_t a_actorFormId, void* a_outHk[5], std::uint32_t* a_gen) {
        for (int k = 0; k < kBodies; ++k) a_outHk[k] = nullptr;
        if (a_gen) *a_gen = 0;
        const Set* s = FindSet(a_actorFormId);
        if (!s) return 0;
        void* hk[kBodies]{};
        for (int k = 0; k < kBodies; ++k)
            if (!(hk[k] = s->body[k] ? E::HkOf(s->body[k]) : nullptr)) return 0;
        for (int k = 0; k < kBodies; ++k) a_outHk[k] = hk[k];
        if (a_gen) *a_gen = s->generation;
        return kBodies;
    }
    RE::NiAVObject* RideNode(std::uint32_t a_actorFormId, int a_k) {
        const Set* s = FindSet(a_actorFormId);
        return (s && a_k >= 0 && a_k < kBodies) ? s->ride[a_k].get() : nullptr;
    }

    void* NeckBodyOf(std::uint32_t a_actorFormId) {
        const Set* s = FindSet(a_actorFormId);
        return (s && s->body[kNeck]) ? E::HkOf(s->body[kNeck]) : nullptr;
    }

    bool TemplatesReady(std::uint32_t a_actorFormId, const char** a_why) {
        const char* why = nullptr;
        Set*        s   = nullptr;
        if (!ObjectHold::WcBodyOn()) why = "wcBody 0";
        else if (!(s = FindSet(a_actorFormId))) why = "not sized yet";
        else {
            if (g_askMode != 0) NeedCore(*s);
            for (int k = 0; k < kBodies && !why; ++k)
                why = !s->body[k] ? "not sized yet" : (!s->posed[k] || s->poseFrame != g_frame) ? "no ragdoll offset yet" : nullptr;
        }
        if (a_why) *a_why = why ? why : "ready";
        return why == nullptr;
    }

    const char* MissingBone(std::uint32_t a_actorFormId, const void* a_root) {
        if (g_noBone.empty()) return nullptr;
        const auto it = g_noBone.find(a_actorFormId);
        return it != g_noBone.end() && it->second.root == a_root ? it->second.node : nullptr;
    }

    const PpbBreast::Softbody::CopyHostPose* PoseOf(std::uint32_t a_actorFormId, int a_k) {
        Set* s = (a_k >= 0 && a_k < kAll) ? FindSet(a_actorFormId) : nullptr;
        if (s && g_askMode != 0) NeedCore(*s);
        return (s && s->body[a_k] && s->posed[a_k] && s->poseFrame == g_frame) ? &s->pose[a_k] : nullptr;
    }

    bool PoseOffsetOf(std::uint32_t a_actorFormId, int a_k, float a_R[9], float a_P[3]) {
        Set* s = (a_k >= 0 && a_k < kAll) ? FindSet(a_actorFormId) : nullptr;
        if (s && g_askMode != 0) NeedCore(*s);
        if (!s || !s->body[a_k] || !s->posed[a_k] || s->poseFrame != g_frame) return false;
        std::memcpy(a_R, s->poseOff[a_k].R, sizeof(s->poseOff[a_k].R));
        std::memcpy(a_P, s->poseOff[a_k].P, sizeof(s->poseOff[a_k].P));
        return true;
    }

    bool HipTwinsAny() { return g_hipCoreTwins > 0; }
    int  HipTwinsOf(std::uint32_t a_actorFormId, void* a_hk[2], const PpbBreast::Softbody::CopyHostPose* a_pose[2]) {
        a_hk[0] = a_hk[1] = nullptr;
        a_pose[0] = a_pose[1] = nullptr;
        if (g_hipCoreTwins <= 0) return 0;
        Set* s = FindSet(a_actorFormId);
        if (!s) return 0;
        if (g_askMode != 0) NeedCore(*s);
        int n = 0;
        for (int k = 3; k <= 4; ++k) {
            if (!s->twin[k] || !s->body[k] || !s->posed[k] || s->poseFrame != g_frame) continue;
            void* const hk = E::HkOf(s->twin[k]);
            if (!hk) continue;
            a_hk[n]   = hk;
            a_pose[n] = &s->pose[k];
            ++n;
        }
        return n;
    }

    namespace {
        struct ButtRideState {
            RE::FormID                        id{ 0 };
            void*                             body{ nullptr };
            std::uint32_t                     stamp{ 0 };
            int                               n{ 0 };
            std::vector<std::array<float, 3>> ra, rb;
            std::vector<float>                rr;
            int                               ci[2]{ -1, -1 };
            bool                              ridden{ false };

            void*                             twin{ nullptr };
            std::uint32_t                     twinStamp{ 0 };

            float                             topSaid{ -1.f };
            std::uint32_t                     topSaidStamp{ 0 };
        };
        std::vector<ButtRideState> g_buttRide;

        bool ButtRideSplitWrite(const Set& s, const ButtRideState& b, const std::vector<std::array<float, 3>>& a_ra, const std::vector<std::array<float, 3>>& a_rb,
                                const std::vector<float>& a_rr) {
            constexpr int       k  = 4;
            const std::uint32_t tm = s.twinMask[k];
            bool                ok = true;
            for (int part = 0; part < 2; ++part) {
                void* const body = part ? s.twin[k] : s.body[k];
                int         idx[32];
                const int   n    = V7Rule::TakeList(part ? tm : ~tm, b.n, idx);
                bool        holds = false;
                for (int j = 0; j < n; ++j) holds = holds || idx[j] == b.ci[0] || idx[j] == b.ci[1];
                if (!holds || !body || n <= 0) continue;
                std::vector<std::array<float, 3>> ra(static_cast<std::size_t>(n)), rb(static_cast<std::size_t>(n));
                std::vector<float>                rr(static_cast<std::size_t>(n));
                for (int j = 0; j < n; ++j) {
                    ra[static_cast<std::size_t>(j)] = a_ra[static_cast<std::size_t>(idx[j])];
                    rb[static_cast<std::size_t>(j)] = a_rb[static_cast<std::size_t>(idx[j])];
                    rr[static_cast<std::size_t>(j)] = a_rr[static_cast<std::size_t>(idx[j])];
                }
                void* const hk = E::HkOf(body);
                ok = ok && hk && E::RewriteCapsules(hk, n, reinterpret_cast<const float(*)[3]>(ra.data()), reinterpret_cast<const float(*)[3]>(rb.data()), rr.data());
            }
            return ok;
        }
        bool ButtRideRest(Set& s, ButtRideState& b) {
            constexpr int k = 4;
            TplDesc t;
            TemplateOf(s.tgeo, k, s.group, t);
            const auto nc = static_cast<std::size_t>(t.n);
            b.n = t.n;
            b.ra.assign(nc, {});
            b.rb.assign(nc, {});
            b.rr.assign(nc, 0.f);
            for (int c = 0; c < 3; ++c) {
                b.ra[0][static_cast<std::size_t>(c)] = t.d.endA[c];
                b.rb[0][static_cast<std::size_t>(c)] = t.d.endB[c];
            }
            b.rr[0] = t.d.radiusM;
            for (std::size_t i = 1; i < nc; ++i) {
                b.ra[i] = t.exA[i - 1];
                b.rb[i] = t.exB[i - 1];
                b.rr[i] = t.exR[i - 1];
            }

            b.ci[0] = b.ci[1] = -1;
            auto* a = RE::TESForm::LookupByID<RE::Actor>(s.id);
            const WcData::FamilyData* wf = a ? DataFamilyOf(a) : nullptr;
            const WcData::Bone*       bo = wf ? WcData::BoneOf(*wf, 11, false) : nullptr;
            const auto&               caps = s.tgeo.body[k].caps;
            for (int i = 0; bo && i < bo->count; ++i) {
                const WcData::Row& row = wf->rows[bo->first + i];
                if (row.owner != CapsuleDescriptor::BodyPart::Butt || (row.side != 'R' && row.side != 'L')) continue;
                for (std::size_t c = 0; c < caps.size() && c < nc; ++c)
                    if (caps[c].kind == row.roleId) b.ci[row.side == 'L' ? 1 : 0] = static_cast<int>(c);
            }
            return b.ci[0] >= 0 || b.ci[1] >= 0;
        }
    }
    void ButtRide(std::uint32_t a_id, const ButtRideIn& a_in) {
        auto       it  = std::find_if(g_buttRide.begin(), g_buttRide.end(), [&](const ButtRideState& b) { return b.id == a_id; });
        const bool any = a_in.on[0] || a_in.on[1];
        if (!any && it == g_buttRide.end()) return;
        constexpr int k    = 4;
        Set*          s    = FindSet(a_id);
        void*         body = (s && s->route == kRouteData && kDef[k].slot == 11) ? s->body[k] : nullptr;
        if (!body) {
            if (it != g_buttRide.end()) g_buttRide.erase(it);
            return;
        }
        if (it == g_buttRide.end()) {
            g_buttRide.push_back(ButtRideState{});
            it     = g_buttRide.end() - 1;
            it->id = a_id;
        }
        ButtRideState& b = *it;
        if (b.body != body || b.stamp != s->tplStamp[k] || b.twin != s->twin[k] || b.twinStamp != s->twinStamp[k]) {
            b.body      = body;
            b.stamp     = s->tplStamp[k];
            b.twin      = s->twin[k];
            b.twinStamp = s->twinStamp[k];
            b.ridden    = false;
            if (!ButtRideRest(*s, b)) b.n = 0;
        }
        const bool split = s->twin[k] != nullptr && s->twinMask[k] != 0u;
        void* hk = E::HkOf(body);
        if (!hk || b.n <= 0 || static_cast<int>(b.ra.size()) != b.n) {
            if (!any) g_buttRide.erase(it);
            return;
        }
        if (!any) {
            if (b.ridden) {
                if (split) ButtRideSplitWrite(*s, b, b.ra, b.rb, b.rr);
                else E::RewriteCapsules(hk, b.n, reinterpret_cast<const float(*)[3]>(b.ra.data()), reinterpret_cast<const float(*)[3]>(b.rb.data()), b.rr.data());
                if (ObjectHold::WcGhostVizOn()) FileGhostRide(a_id, b.n, b.ra, b.rb, b.rr, true);
            }
            g_buttRide.erase(it);
            return;
        }
        std::vector<std::array<float, 3>> ra = b.ra, rb = b.rb;
        std::vector<float>                rr = b.rr;

        const float topW  = ObjectHold::WcButtTopSpine();
        bool        topOk = false;
        HipRideRule::Frame topM;
        if (topW > 0.f && g_askMode != 0) NeedCore(*s);
        if (topW > 0.f && s->body[3] && s->posed[3] && s->posed[4] && s->poseFrame == g_frame) {
            static const HipRideRule::Frame s_relSp = HipRideRule::RelOf(BodyDiskCore::kRingRt[3].t, BodyDiskCore::kRingRt[3].R, BodyDiskCore::kRingRt[0].t,
                                                                         BodyDiskCore::kRingRt[0].R);
            HipRideRule::Frame T, C;
            std::memcpy(T.R, s->pose[4].R, sizeof T.R);
            std::memcpy(T.P, s->pose[4].P, sizeof T.P);
            std::memcpy(C.R, s->pose[3].R, sizeof C.R);
            std::memcpy(C.P, s->pose[3].P, sizeof C.P);
            auto*       actTop = RE::TESForm::LookupByID<RE::Actor>(a_id);
            const float esTop  = actTop ? GrabDiag::CapsuleScaleOf(actTop) : 1.f;
            topM               = HipRideRule::CarryOf(T, C, s_relSp, (esTop > 0.01f && std::isfinite(esTop) ? esTop : 1.f) * kSkyrimToHavok);
            topOk              = HipRideRule::Finite(topM);
        }
        float topMoved[2] = { 0.f, 0.f };
        for (int s2 = 0; s2 < 2; ++s2) {
            const int ci = b.ci[s2];
            if (!a_in.on[s2] || ci < 0 || ci >= b.n) continue;
            const auto ride = [&](const std::array<float, 3>& a_m, std::array<float, 3>& a_out) {
                float p[3], d[3], t[3];
                for (int c = 0; c < 3; ++c) { p[c] = a_m[static_cast<std::size_t>(c)] / kSkyrimToHavok; d[c] = p[c] - a_in.c[s2][c]; }
                for (int r = 0; r < 3; ++r) t[r] = a_in.Q[s2][r * 3 + 0] * d[0] + a_in.Q[s2][r * 3 + 1] * d[1] + a_in.Q[s2][r * 3 + 2] * d[2];
                for (int c = 0; c < 3; ++c) a_out[static_cast<std::size_t>(c)] = (a_in.x[s2][c] + a_in.s[s2] * t[c]) * kSkyrimToHavok;
            };
            ride(b.ra[static_cast<std::size_t>(ci)], ra[static_cast<std::size_t>(ci)]);
            ride(b.rb[static_cast<std::size_t>(ci)], rb[static_cast<std::size_t>(ci)]);
            if (topOk) {
                const bool aTop = b.ra[static_cast<std::size_t>(ci)][2] >= b.rb[static_cast<std::size_t>(ci)][2];
                auto&      pt   = aTop ? ra[static_cast<std::size_t>(ci)] : rb[static_cast<std::size_t>(ci)];
                const float p0[3] = { pt[0], pt[1], pt[2] };
                float       p1[3];
                HipRideRule::RideEnd(topM, p0, 1.f - topW, p1);
                if (std::isfinite(p1[0]) && std::isfinite(p1[1]) && std::isfinite(p1[2])) {
                    topMoved[s2] = std::sqrt((p1[0] - p0[0]) * (p1[0] - p0[0]) + (p1[1] - p0[1]) * (p1[1] - p0[1]) + (p1[2] - p0[2]) * (p1[2] - p0[2])) / kSkyrimToHavok;
                    pt           = { p1[0], p1[1], p1[2] };
                }
            }
            rr[static_cast<std::size_t>(ci)] = b.rr[static_cast<std::size_t>(ci)] * a_in.s[s2];
        }
        bool ok = true;
        for (std::size_t i = 0; i < ra.size(); ++i)
            for (int c = 0; c < 3; ++c) ok = ok && std::isfinite(ra[i][static_cast<std::size_t>(c)]) && std::isfinite(rb[i][static_cast<std::size_t>(c)]);
        if (ok && (split ? ButtRideSplitWrite(*s, b, ra, rb, rr)
                         : E::RewriteCapsules(hk, b.n, reinterpret_cast<const float(*)[3]>(ra.data()), reinterpret_cast<const float(*)[3]>(rb.data()), rr.data())))
            b.ridden = true;
        if (ok && b.ridden && ObjectHold::WcGhostVizOn()) FileGhostRide(a_id, b.n, ra, rb, rr, false);

        if (TestSeq::Running() && topOk && (b.topSaid != topW || b.topSaidStamp != b.stamp)) {
            b.topSaid      = topW;
            b.topSaidStamp = b.stamp;
            logger::info("WCBODY BUTTTOP {:08X}: her butt World Colliders' TOP ends ride her spine {:.2f} (wcButtTopSpine) - now {:.2f} u (R) / {:.2f} u (L) from the pelvis-only "
                         "place, her Spine0 {:.1f} deg off her pelvis since bind",
                         a_id, topW, topMoved[0], topMoved[1], HipRideRule::TurnDeg(topM));
        }
    }

    namespace {
        constexpr int kHipComK = 4;
        static_assert(kDef[kHipComK].slot == 11, "kDef[4] = her COM template");
        int g_hipRidden = 0;

        bool HipRideBody(void* a_bhk, const LimbBody& b, std::uint32_t a_take, const bool* a_ridden, const float (*a_A)[3], const float (*a_B)[3]) {
            int       idx[32];
            const int n     = V7Rule::TakeList(a_take, b.nCaps, idx);
            bool      holds = false;
            for (int j = 0; j < n; ++j) holds = holds || a_ridden[idx[j]];
            if (!holds) return true;
            void* const hk = a_bhk ? E::HkOf(a_bhk) : nullptr;
            if (!hk || n <= 0 || n > WcData::kMaxRowsPerBone) return false;
            float ra[WcData::kMaxRowsPerBone][3], rb[WcData::kMaxRowsPerBone][3], rr[WcData::kMaxRowsPerBone];
            for (int j = 0; j < n; ++j) {
                const int ci = idx[j];
                for (int c = 0; c < 3; ++c) {
                    ra[j][c] = a_A[ci][c];
                    rb[j][c] = a_B[ci][c];
                }
                rr[j] = b.cap[ci].r * kSkyrimToHavok;
            }
            return E::RewriteCapsules(hk, n, ra, rb, rr);
        }

        const HipRideRule::Frame& HipRel(bool a_left) {
            static const HipRideRule::Frame s_rel[2] = {
                HipRideRule::RelOf(BodyDiskCore::kThighRt[0].t, BodyDiskCore::kThighRt[0].R, BodyDiskCore::kRingRt[3].t, BodyDiskCore::kRingRt[3].R),
                HipRideRule::RelOf(BodyDiskCore::kThighRt[1].t, BodyDiskCore::kThighRt[1].R, BodyDiskCore::kRingRt[3].t, BodyDiskCore::kRingRt[3].R) };
            return s_rel[a_left ? 1 : 0];
        }

        std::string HipShareText(int a_src, int a_meas, const char* a_why) {
            if (a_src == HipRideRule::kSrcDial) return "his dial";
            if (a_src == HipRideRule::kSrcMeasured) return "her skin (measured on her disk body)";
            return fmt::format("HP1 fallback ({})", a_meas == 1 ? "her skin being measured on the fit worker" : (a_why && *a_why ? a_why : "no skin under that end"));
        }

        int HipRideThigh(Set& s, LimbBody& b, int a_i, bool a_on, const HipRideRule::Frame* a_C, float a_es, float a_dialTop, float a_dialLow) {
            namespace H     = HipRideRule;
            const bool left = kLimbDef[static_cast<std::size_t>(a_i)].left;
            const int  nc   = b.nCaps;
            if (nc <= 0 || nc > WcData::kMaxRowsPerBone) {
                b.rideOn = false;
                return 0;
            }
            bool ridden[WcData::kMaxRowsPerBone]{};
            bool any = false;
            for (int c = 0; c < nc; ++c) {
                ridden[c] = b.cap[c].hipRank == 0 || b.cap[c].hipRank == 1;
                any       = any || ridden[c];
            }

            float A[WcData::kMaxRowsPerBone][3]{}, B[WcData::kMaxRowsPerBone][3]{};
            for (int c = 0; c < nc; ++c)
                for (int k = 0; k < 3; ++k) {
                    A[c][k] = b.cap[c].a[k] * kSkyrimToHavok;
                    B[c][k] = b.cap[c].b[k] * kSkyrimToHavok;
                }
            const std::uint32_t mainTake = b.twin ? ~b.twinMask : ~0u;
            if (!(a_on && any && b.tpl)) {
                if (!b.rideOn) return 0;

                if (b.tpl) HipRideBody(b.tpl, b, mainTake, ridden, A, B);
                if (b.twin) HipRideBody(b.twin, b, b.twinMask, ridden, A, B);
                if (b.ghost) {
                    std::memcpy(b.rideGA, A, sizeof(float) * 3 * static_cast<std::size_t>(nc));
                    std::memcpy(b.rideGB, B, sizeof(float) * 3 * static_cast<std::size_t>(nc));
                    b.rideGhost = 2;
                }
                b.rideOn   = false;
                b.rideSaid = 0;
                if (TestSeq::Running())
                    logger::info("WCBODY HIPRIDE OFF {:08X} '{}' {} thigh: her top thigh rows back at REST - rigid on her thigh, as B92 s3 ({})", s.id, s.name,
                                 left ? "L" : "R", !a_on ? "wcHipRide 0 / not ridden" : !any ? "no top thigh row on this thigh now" : "no thigh template");
                return 0;
            }
            if (!b.posed || !a_C) return b.rideOn ? 1 : 0;
            H::Frame T;
            std::memcpy(T.R, b.pose.R, sizeof T.R);
            std::memcpy(T.P, b.pose.P, sizeof T.P);
            const H::Frame M = H::CarryOf(T, *a_C, HipRel(left), a_es * kSkyrimToHavok);
            if (!H::Finite(M)) return b.rideOn ? 1 : 0;

            if (b.rideMStamp != b.tplStamp) {
                b.rideMStamp = b.tplStamp;
                for (int c = 0; c < WcData::kMaxRowsPerBone; ++c) {
                    b.rideMeas[c] = 0;
                    b.rideWhy[c]  = nullptr;
                }
            }
            const bool   needMeas = H::DialIsOwn(a_dialTop) || H::DialIsOwn(a_dialLow);
            const float* RT       = BodyDiskCore::kThighRt[left ? 1 : 0].R;
            float        RA[WcData::kMaxRowsPerBone][3], RB[WcData::kMaxRowsPerBone][3];
            std::memcpy(RA, A, sizeof RA);
            std::memcpy(RB, B, sizeof RB);
            H::Pick pk[WcData::kMaxRowsPerBone]{};
            bool    ok = true;
            for (int c = 0; c < nc && ok; ++c) {
                if (!ridden[c]) continue;
                const LimbCap& lc   = b.cap[c];
                const int      rank = lc.hipRank;
                if (needMeas && (b.rideMeas[c] == 0 || b.rideMeas[c] == 1)) {

                    const float* ea = lc.top1 ? lc.baseA : lc.a;
                    const float* eb = lc.top1 ? lc.baseB : lc.b;
                    const float  er = lc.top1 ? lc.baseR : lc.r;
                    float        pa[3], pb[3], ba[3], bb[3];
                    for (int k = 0; k < 3; ++k) {
                        pa[k] = ea[k] / a_es;
                        pb[k] = eb[k] / a_es;
                    }
                    BodyDiskCore::RingToBind(BodyDiskCore::kThighRt[left ? 1 : 0], pa, ba);
                    BodyDiskCore::RingToBind(BodyDiskCore::kThighRt[left ? 1 : 0], pb, bb);
                    GrabDiag::WcHipShareOut so;
                    const int st  = GrabDiag::WcHipShareOf(s.id, (left ? 2 : 0) + rank, left ? -1 : 1, ba, bb, er / a_es, so);
                    b.rideMeas[c] = static_cast<std::int8_t>(st == 2 ? 2 : (st == 1 ? 1 : 3));
                    b.rideMTop[c] = so.nTop > 0 ? so.wTop : std::nanf("");
                    b.rideMLow[c] = so.nLow > 0 ? so.wLow : std::nanf("");
                    b.rideWhy[c]  = so.why;
                }
                const bool m = b.rideMeas[c] == 2;
                pk[c]        = H::PickOf(rank, a_dialTop, a_dialLow, m && std::isfinite(b.rideMTop[c]), b.rideMTop[c], m && std::isfinite(b.rideMLow[c]), b.rideMLow[c]);
                ok           = H::RideRow(M, RT, A[c], B[c], pk[c].top, pk[c].low, RA[c], RB[c]);
            }
            if (!ok) return b.rideOn ? 1 : 0;
            HipRideBody(b.tpl, b, mainTake, ridden, RA, RB);
            if (b.twin) HipRideBody(b.twin, b, b.twinMask, ridden, RA, RB);
            b.rideOn = true;
            if (b.ghost) {
                std::memcpy(b.rideGA, RA, sizeof(float) * 3 * static_cast<std::size_t>(nc));
                std::memcpy(b.rideGB, RB, sizeof(float) * 3 * static_cast<std::size_t>(nc));
                b.rideGhost = 1;
            }

            if (TestSeq::Running()) {
                std::uint64_t st  = 1469598103934665603ull;
                const auto    mix = [&st](std::uint64_t a_u) {
                    st ^= a_u;
                    st *= 1099511628211ull;
                };
                mix(b.tplStamp);
                mix(b.twinStamp);
                mix(reinterpret_cast<std::uintptr_t>(b.tpl));
                mix(reinterpret_cast<std::uintptr_t>(b.twin));
                for (int c = 0; c < nc; ++c) {
                    if (!ridden[c]) continue;
                    std::uint32_t u0, u1;
                    std::memcpy(&u0, &pk[c].top, 4);
                    std::memcpy(&u1, &pk[c].low, 4);
                    mix((static_cast<std::uint64_t>(u0) << 32) | u1);
                    mix(static_cast<std::uint64_t>(pk[c].srcTop * 16 + pk[c].srcLow * 4 + b.rideMeas[c]) + 64u * static_cast<std::uint64_t>(c));
                }
                if (st == 0) st = 1;
                if (st != b.rideSaid) {
                    b.rideSaid      = st;
                    const float deg = H::TurnDeg(M);
                    for (int c = 0; c < nc; ++c) {
                        if (!ridden[c]) continue;
                        const LimbCap& lc   = b.cap[c];
                        const bool     aTop = H::ATop(RT, A[c], B[c]);
                        const float*   t0   = aTop ? A[c] : B[c];
                        const float*   t1   = aTop ? RA[c] : RB[c];
                        const float*   l0   = aTop ? B[c] : A[c];
                        const float*   l1   = aTop ? RB[c] : RA[c];
                        const float    mt   = std::sqrt((t1[0] - t0[0]) * (t1[0] - t0[0]) + (t1[1] - t0[1]) * (t1[1] - t0[1]) + (t1[2] - t0[2]) * (t1[2] - t0[2])) / kSkyrimToHavok;
                        const float    ml   = std::sqrt((l1[0] - l0[0]) * (l1[0] - l0[0]) + (l1[1] - l0[1]) * (l1[1] - l0[1]) + (l1[2] - l0[2]) * (l1[2] - l0[2])) / kSkyrimToHavok;
                        logger::info("WCBODY HIPRIDE {:08X} '{}' {} top={:.2f} low={:.2f} out={:.2f} | the ride moved its top end {:.2f} u / its low end {:.2f} u from "
                                     "the rigid thigh place, her thigh {:.1f} deg from her pelvis now | top share: {}, low share: {} | r {:.2f} u kept, in her {} | "
                                     "wcHipRideTopW {:g} wcHipRideLowW {:g}{}",
                                     s.id, s.name, lc.role ? lc.role : "?", pk[c].top, pk[c].low, mt, mt, ml, deg,
                                     HipShareText(pk[c].srcTop, b.rideMeas[c], b.rideWhy[c]), HipShareText(pk[c].srcLow, b.rideMeas[c], b.rideWhy[c]), lc.r,
                                     (b.twin && ((b.twinMask >> c) & 1u)) ? "thigh hip twin" : "thigh template", a_dialTop, a_dialLow,
                                     lc.top1 ? " (her WcThighPart1 under wcHipTopRule: buried or ReFit as captured, ridden as it stands)"
                                             : (lc.hug ? (lc.hugLast ? " (NAMED: standing on its last fit until its new fit lands)" : " (NAMED: at her skin)") : ""));
                    }
                }
            }
            return 1;
        }

        int HipRideFrame(Set& s, bool a_on) {
            LimbSet* L = s.limbs.get();
            if (!L) return 0;

            const bool her = a_on && (!s.male || BodyFollowRule::OnOf(ObjectHold::BodyFollowThighTopKnob())) && s.route == kRouteData;
            const bool cOk = s.body[kHipComK] && s.posed[kHipComK] && s.poseFrame == g_frame && L->poseFrame == g_frame;
            HipRideRule::Frame C;
            if (cOk) {
                std::memcpy(C.R, s.pose[kHipComK].R, sizeof C.R);
                std::memcpy(C.P, s.pose[kHipComK].P, sizeof C.P);
            }
            const float es = (L->sig.es > 0.01f && std::isfinite(L->sig.es)) ? L->sig.es : 1.f;
            const float dT = her ? ObjectHold::WcHipRideTopW() : -1.f;
            const float dL = her ? ObjectHold::WcHipRideLowW() : -1.f;
            int         n  = 0;
            for (int i = 0; i < kLimbs; ++i) {
                if (kLimbDef[static_cast<std::size_t>(i)].slot != 8) continue;
                LimbBody& b = L->body[i];
                if (!her && !b.rideOn) continue;
                n += HipRideThigh(s, b, i, her, cOk ? &C : nullptr, es, dT, dL);
            }
            return n;
        }
    }

    namespace {
        constexpr int kWaistK = 3;
        static_assert(kDef[kWaistK].slot == 4, "kDef[3] = her Spine0 template");
        int g_waistRidden = 0;
        struct WaistRideState {
            RE::FormID                         id{ 0 };
            void*                              body{ nullptr };
            std::uint32_t                      stamp{ 0 };
            void*                              twin{ nullptr };
            std::uint32_t                      twinStamp{ 0 };
            int                                n{ 0 };
            std::vector<std::array<float, 3>>  ra, rb;
            std::vector<float>                 rr;
            std::vector<const BodyFollowRule::WcRow*> row;
            int                                nRows{ 0 };
            bool                               ridden{ false };
            std::uint64_t                      said{ 0 };
        };
        std::vector<WaistRideState> g_waistRide;

        bool WaistRideWrite(const Set& s, const WaistRideState& w, const std::vector<std::array<float, 3>>& a_ra, const std::vector<std::array<float, 3>>& a_rb) {
            const std::uint32_t tm    = s.twinMask[kWaistK];
            const bool          split = s.twin[kWaistK] != nullptr && tm != 0u;
            bool                ok    = true;
            for (int part = 0; part < (split ? 2 : 1); ++part) {
                void* const body = part ? s.twin[kWaistK] : s.body[kWaistK];
                int         idx[64];
                const int   n = split ? V7Rule::TakeList(part ? tm : ~tm, w.n, idx) : w.n;
                if (!split)
                    for (int j = 0; j < n && j < 64; ++j) idx[j] = j;
                bool holds = false;
                for (int j = 0; j < n; ++j) holds = holds || w.row[static_cast<std::size_t>(idx[j])] != nullptr;
                if (!holds || !body || n <= 0 || n > 64) continue;
                std::vector<std::array<float, 3>> ra(static_cast<std::size_t>(n)), rb(static_cast<std::size_t>(n));
                std::vector<float>                rr(static_cast<std::size_t>(n));
                for (int j = 0; j < n; ++j) {
                    ra[static_cast<std::size_t>(j)] = a_ra[static_cast<std::size_t>(idx[j])];
                    rb[static_cast<std::size_t>(j)] = a_rb[static_cast<std::size_t>(idx[j])];
                    rr[static_cast<std::size_t>(j)] = w.rr[static_cast<std::size_t>(idx[j])];
                }
                void* const hk = E::HkOf(body);
                ok = ok && hk && E::RewriteCapsules(hk, n, reinterpret_cast<const float(*)[3]>(ra.data()), reinterpret_cast<const float(*)[3]>(rb.data()), rr.data());
            }
            return ok;
        }

        bool WaistRideRest(Set& s, WaistRideState& w) {
            TplDesc t;
            TemplateOf(s.tgeo, kWaistK, s.group, t);
            const auto nc = static_cast<std::size_t>(t.n);
            w.n = t.n;
            w.ra.assign(nc, {});
            w.rb.assign(nc, {});
            w.rr.assign(nc, 0.f);
            w.row.assign(nc, nullptr);
            w.nRows = 0;
            if (nc == 0) return false;
            for (int c = 0; c < 3; ++c) {
                w.ra[0][static_cast<std::size_t>(c)] = t.d.endA[c];
                w.rb[0][static_cast<std::size_t>(c)] = t.d.endB[c];
            }
            w.rr[0] = t.d.radiusM;
            for (std::size_t i = 1; i < nc; ++i) {
                w.ra[i] = t.exA[i - 1];
                w.rb[i] = t.exB[i - 1];
                w.rr[i] = t.exR[i - 1];
            }
            auto*                                a   = RE::TESForm::LookupByID<RE::Actor>(s.id);
            const WcData::FamilyData*            wf  = a ? DataFamilyOf(a) : nullptr;
            const CapsuleDescriptor::FamilyDesc* nf  = a ? CapsuleDescriptor::NewFamilyOf(a) : nullptr;
            const BodyFollowRule::FamilyRows*    fr  = nf ? BodyFollowRule::FamilyOf(nf->id) : nullptr;
            const WcData::Bone*                  bo  = wf ? WcData::BoneOf(*wf, 4, false) : nullptr;
            const auto&                          caps = s.tgeo.body[kWaistK].caps;
            for (int i = 0; bo && fr && i < bo->count; ++i) {
                const WcData::Row&          drow = wf->rows[bo->first + i];
                const BodyFollowRule::WcRow* br  = BodyFollowRule::WcRowOf(fr, drow.roleId);
                if (!br) continue;
                for (std::size_t c = 0; c < caps.size() && c < nc; ++c)
                    if (caps[c].kind == drow.roleId) {
                        w.row[c] = br;
                        ++w.nRows;
                    }
            }
            return w.nRows > 0;
        }

        int WaistRideFrame(Set& s, bool a_on) {
            if (g_rideEach && g_waistRide.size() > 64) {
                g_rideSaw[0] = true;
                g_waistRide.erase(std::remove_if(g_waistRide.begin(), g_waistRide.end(), [](const WaistRideState& w) { return FindSet(w.id) == nullptr; }), g_waistRide.end());
            }
            auto       it   = std::find_if(g_waistRide.begin(), g_waistRide.end(), [&](const WaistRideState& w) { return w.id == s.id; });
            void*      body = (s.route == kRouteData) ? s.body[kWaistK] : nullptr;
            if (!a_on || !body) {
                if (it == g_waistRide.end()) return 0;
                if (it->ridden && body && it->body == body && it->stamp == s.tplStamp[kWaistK] && it->twin == s.twin[kWaistK] && it->twinStamp == s.twinStamp[kWaistK]) {
                    WaistRideWrite(s, *it, it->ra, it->rb);
                    if (TestSeq::Running())
                        logger::info("WCBODY WAISTRIDE OFF {:08X} '{}': her waist World Colliders back at REST - rigid on her Spine0, as B99 ({})", s.id, s.name,
                                     !a_on ? "bodyFollowWaist 0" : "no DATA Spine0 template");
                }
                g_waistRide.erase(it);
                return 0;
            }
            if (it == g_waistRide.end()) {
                g_waistRide.push_back(WaistRideState{});
                it     = g_waistRide.end() - 1;
                it->id = s.id;
                it->body = nullptr;
            }
            WaistRideState& w = *it;
            if (w.body != body || w.stamp != s.tplStamp[kWaistK] || w.twin != s.twin[kWaistK] || w.twinStamp != s.twinStamp[kWaistK]) {
                w.body      = body;
                w.stamp     = s.tplStamp[kWaistK];
                w.twin      = s.twin[kWaistK];
                w.twinStamp = s.twinStamp[kWaistK];
                w.ridden    = false;
                w.said      = 0;
                if (!WaistRideRest(s, w)) w.n = 0;
            }
            if (w.n <= 0 || w.nRows <= 0 || static_cast<int>(w.ra.size()) != w.n) return 0;
            if (!s.posed[kWaistK] || s.poseFrame != g_frame) return w.ridden ? 1 : 0;
            auto*       act = RE::TESForm::LookupByID<RE::Actor>(s.id);
            const float es0 = act ? GrabDiag::CapsuleScaleOf(act) : 1.f;
            const float es  = (es0 > 0.01f && std::isfinite(es0)) ? es0 : 1.f;
            HipRideRule::Frame T;
            std::memcpy(T.R, s.pose[kWaistK].R, sizeof T.R);
            std::memcpy(T.P, s.pose[kWaistK].P, sizeof T.P);

            static const HipRideRule::Frame s_rel[BodyFollowRule::kSrcCount] = {
                HipRideRule::RelOf(BodyDiskCore::kRingRt[0].t, BodyDiskCore::kRingRt[0].R, BodyDiskCore::kRingRt[3].t, BodyDiskCore::kRingRt[3].R),
                HipRideRule::RelOf(BodyDiskCore::kRingRt[0].t, BodyDiskCore::kRingRt[0].R, BodyDiskCore::kRingRt[1].t, BodyDiskCore::kRingRt[1].R),
                HipRideRule::RelOf(BodyDiskCore::kRingRt[0].t, BodyDiskCore::kRingRt[0].R, BodyDiskCore::kThighRt[0].t, BodyDiskCore::kThighRt[0].R),
                HipRideRule::RelOf(BodyDiskCore::kRingRt[0].t, BodyDiskCore::kRingRt[0].R, BodyDiskCore::kThighRt[1].t, BodyDiskCore::kThighRt[1].R) };
            HipRideRule::Frame M[BodyFollowRule::kSrcCount];
            bool               have[BodyFollowRule::kSrcCount]{};
            const auto core = [&](int a_src, int a_k) {
                if (!s.body[a_k] || !s.posed[a_k]) return;
                HipRideRule::Frame C;
                std::memcpy(C.R, s.pose[a_k].R, sizeof C.R);
                std::memcpy(C.P, s.pose[a_k].P, sizeof C.P);
                M[a_src]    = HipRideRule::CarryOf(T, C, s_rel[a_src], es * kSkyrimToHavok);
                have[a_src] = HipRideRule::Finite(M[a_src]);
            };
            core(0, 4);
            core(1, 2);
            if (LimbSet* L = s.limbs.get(); L && L->poseFrame == g_frame)
                for (int i = 0; i < kLimbs; ++i) {
                    const LimbDef& ld = kLimbDef[static_cast<std::size_t>(i)];
                    LimbBody&      lb = L->body[i];
                    if (ld.slot != 8 || !lb.tpl || !lb.posed) continue;
                    const int src = ld.left ? 3 : 2;
                    HipRideRule::Frame C;
                    std::memcpy(C.R, lb.pose.R, sizeof C.R);
                    std::memcpy(C.P, lb.pose.P, sizeof C.P);
                    M[src]    = HipRideRule::CarryOf(T, C, s_rel[src], es * kSkyrimToHavok);
                    have[src] = HipRideRule::Finite(M[src]);
                }
            std::vector<std::array<float, 3>> ra = w.ra, rb = w.rb;
            float movedMax = 0.f;
            bool  ok       = true;
            for (int c = 0; c < w.n && ok; ++c) {
                const BodyFollowRule::WcRow* br = w.row[static_cast<std::size_t>(c)];
                if (!br) continue;
                for (int e = 0; e < 2; ++e) {
                    const BodyFollowRule::EndW* ew = e ? br->b : br->a;
                    const auto&                 p0 = e ? w.rb[static_cast<std::size_t>(c)] : w.ra[static_cast<std::size_t>(c)];
                    const float                 p[3] = { p0[0], p0[1], p0[2] };
                    float acc[3] = { 0.f, 0.f, 0.f }, sw = 0.f;
                    for (int k = 0; k < BodyFollowRule::kEnds; ++k) {
                        const float wk = BodyFollowRule::ShareOk(ew[k]);
                        if (!(wk > 0.f) || !have[ew[k].src]) continue;
                        float mp[3];
                        HipRideRule::Apply(M[ew[k].src].R, p, mp);
                        for (int q = 0; q < 3; ++q) acc[q] += wk * (mp[q] + M[ew[k].src].P[q]);
                        sw += wk;
                    }
                    auto& o = e ? rb[static_cast<std::size_t>(c)] : ra[static_cast<std::size_t>(c)];
                    for (int q = 0; q < 3; ++q) {
                        o[static_cast<std::size_t>(q)] = (1.f - sw) * p[q] + acc[q];
                        ok = ok && std::isfinite(o[static_cast<std::size_t>(q)]);
                    }
                    const float dx = o[0] - p[0], dy = o[1] - p[1], dz = o[2] - p[2];
                    movedMax = (std::max)(movedMax, std::sqrt(dx * dx + dy * dy + dz * dz) / kSkyrimToHavok);
                }
            }
            if (!ok) return w.ridden ? 1 : 0;
            if (WaistRideWrite(s, w, ra, rb)) w.ridden = true;

            if (TestSeq::Running()) {
                std::uint64_t st = 1469598103934665603ull;
                const auto mix = [&st](std::uint64_t a_u) { st ^= a_u; st *= 1099511628211ull; };
                mix(w.stamp);
                mix(w.twinStamp);
                mix(reinterpret_cast<std::uintptr_t>(w.body));
                for (int k = 0; k < BodyFollowRule::kSrcCount; ++k) mix(have[k] ? 1u + static_cast<unsigned>(k) : 0u);
                if (st == 0) st = 1;
                if (st != w.said) {
                    w.said = st;
                    logger::info("WCBODY WAISTRIDE {:08X} '{}': her {} waist World Collider(s) follow her pelvis{} / Spine1{} / thighs{} by her skin's shares (bodyFollowWaist 1) - "
                                 "moved up to {:.2f} u from the rigid Spine0 place now, her Spine0 {:.1f} deg off her pelvis since bind",
                                 s.id, s.name, w.nRows, have[0] ? "" : " (not posed)", have[1] ? "" : " (not posed)", (have[2] || have[3]) ? "" : " (not posed)", movedMax,
                                 have[0] ? HipRideRule::TurnDeg(M[0]) : 0.f);
                }
            }
            return w.ridden ? 1 : 0;
        }
    }

    namespace {
        constexpr int kShoulderK    = 1;
        constexpr int kShoulderList = 3;
        static_assert(kDef[kShoulderK].slot == 6, "kDef[1] = her Spine2 template");
        int                         g_shoulderRidden = 0;
        std::vector<WaistRideState> g_shoulderRide;

        bool ShoulderRideWrite(const Set& s, const WaistRideState& w, const std::vector<std::array<float, 3>>& a_ra, const std::vector<std::array<float, 3>>& a_rb) {
            const std::uint32_t tm    = s.twinMask[kShoulderK];
            const bool          split = s.twin[kShoulderK] != nullptr && tm != 0u;
            bool                ok    = true;
            for (int part = 0; part < (split ? 2 : 1); ++part) {
                void* const body = part ? s.twin[kShoulderK] : s.body[kShoulderK];
                int         idx[64];
                const int   n = split ? V7Rule::TakeList(part ? tm : ~tm, w.n, idx) : w.n;
                if (!split)
                    for (int j = 0; j < n && j < 64; ++j) idx[j] = j;
                bool holds = false;
                for (int j = 0; j < n; ++j) holds = holds || w.row[static_cast<std::size_t>(idx[j])] != nullptr;
                if (!holds || !body || n <= 0 || n > 64) continue;
                std::vector<std::array<float, 3>> ra(static_cast<std::size_t>(n)), rb(static_cast<std::size_t>(n));
                std::vector<float>                rr(static_cast<std::size_t>(n));
                for (int j = 0; j < n; ++j) {
                    ra[static_cast<std::size_t>(j)] = a_ra[static_cast<std::size_t>(idx[j])];
                    rb[static_cast<std::size_t>(j)] = a_rb[static_cast<std::size_t>(idx[j])];
                    rr[static_cast<std::size_t>(j)] = w.rr[static_cast<std::size_t>(idx[j])];
                }
                void* const hk = E::HkOf(body);
                ok = ok && hk && E::RewriteCapsules(hk, n, reinterpret_cast<const float(*)[3]>(ra.data()), reinterpret_cast<const float(*)[3]>(rb.data()), rr.data());
            }
            return ok;
        }

        bool ShoulderRideRest(Set& s, WaistRideState& w) {
            TplDesc t;
            TemplateOf(s.tgeo, kShoulderK, s.group, t);
            const auto nc = static_cast<std::size_t>(t.n);
            w.n = t.n;
            w.ra.assign(nc, {});
            w.rb.assign(nc, {});
            w.rr.assign(nc, 0.f);
            w.row.assign(nc, nullptr);
            w.nRows = 0;
            if (nc == 0) return false;
            for (int c = 0; c < 3; ++c) {
                w.ra[0][static_cast<std::size_t>(c)] = t.d.endA[c];
                w.rb[0][static_cast<std::size_t>(c)] = t.d.endB[c];
            }
            w.rr[0] = t.d.radiusM;
            for (std::size_t i = 1; i < nc; ++i) {
                w.ra[i] = t.exA[i - 1];
                w.rb[i] = t.exB[i - 1];
                w.rr[i] = t.exR[i - 1];
            }
            auto*                                a   = RE::TESForm::LookupByID<RE::Actor>(s.id);
            const WcData::FamilyData*            wf  = a ? DataFamilyOf(a) : nullptr;
            const CapsuleDescriptor::FamilyDesc* nf  = a ? CapsuleDescriptor::NewFamilyOf(a) : nullptr;
            const BodyFollowRule::FamilyRows*    fr  = nf ? BodyFollowRule::FamilyOf(nf->id) : nullptr;
            const WcData::Bone*                  bo  = wf ? WcData::BoneOf(*wf, 6, false) : nullptr;
            const auto&                          caps = s.tgeo.body[kShoulderK].caps;
            for (int i = 0; bo && fr && i < bo->count; ++i) {
                const WcData::Row&           drow = wf->rows[bo->first + i];
                const BodyFollowRule::WcRow* br   = BodyFollowRule::WcRowOf(fr, drow.roleId);
                if (!br) continue;
                for (std::size_t c = 0; c < caps.size() && c < nc; ++c)
                    if (caps[c].kind == drow.roleId) {
                        w.row[c] = br;
                        ++w.nRows;
                    }
            }
            return w.nRows > 0;
        }

        int ShoulderRideFrame(Set& s, bool a_on) {
            if (g_rideEach && g_shoulderRide.size() > 64) {
                g_rideSaw[1] = true;
                g_shoulderRide.erase(std::remove_if(g_shoulderRide.begin(), g_shoulderRide.end(), [](const WaistRideState& w) { return FindSet(w.id) == nullptr; }),
                                     g_shoulderRide.end());
            }
            auto  it   = std::find_if(g_shoulderRide.begin(), g_shoulderRide.end(), [&](const WaistRideState& w) { return w.id == s.id; });
            void* body = (s.route == kRouteData) ? s.body[kShoulderK] : nullptr;
            if (!a_on || !body) {
                if (it == g_shoulderRide.end()) return 0;
                if (it->ridden && body && it->body == body && it->stamp == s.tplStamp[kShoulderK] && it->twin == s.twin[kShoulderK] && it->twinStamp == s.twinStamp[kShoulderK]) {
                    ShoulderRideWrite(s, *it, it->ra, it->rb);
                    logger::info("WCBODY SHOULDERRIDE OFF {:08X} '{}': her chest's shoulder World Colliders back at REST - rigid on her Spine2, as B101 ({})", s.id, s.name,
                                 !a_on ? "bodyFollowShoulder 0" : "no DATA Spine2 template");
                }
                g_shoulderRide.erase(it);
                return 0;
            }
            if (it == g_shoulderRide.end()) {
                g_shoulderRide.push_back(WaistRideState{});
                it       = g_shoulderRide.end() - 1;
                it->id   = s.id;
                it->body = nullptr;
            }
            WaistRideState& w = *it;
            if (w.body != body || w.stamp != s.tplStamp[kShoulderK] || w.twin != s.twin[kShoulderK] || w.twinStamp != s.twinStamp[kShoulderK]) {
                w.body      = body;
                w.stamp     = s.tplStamp[kShoulderK];
                w.twin      = s.twin[kShoulderK];
                w.twinStamp = s.twinStamp[kShoulderK];
                w.ridden    = false;
                w.said      = 0;
                if (!ShoulderRideRest(s, w)) w.n = 0;
            }
            if (w.n <= 0 || w.nRows <= 0 || static_cast<int>(w.ra.size()) != w.n) return 0;
            if (!s.posed[kShoulderK] || s.poseFrame != g_frame) return w.ridden ? 1 : 0;
            float Bm[GrabDiag::kBodyFollowSrc][12];
            bool  have[GrabDiag::kBodyFollowSrc]{};
            if (!GrabDiag::BodyFollowMotion(s.id, kShoulderList, Bm, have)) return w.ridden ? 1 : 0;
            std::vector<std::array<float, 3>> ra = w.ra, rb = w.rb;
            float movedMax = 0.f;
            bool  ok       = true;
            for (int c = 0; c < w.n && ok; ++c) {
                const BodyFollowRule::WcRow* br = w.row[static_cast<std::size_t>(c)];
                if (!br) continue;
                for (int e = 0; e < 2; ++e) {
                    const BodyFollowRule::EndW* ew = e ? br->b : br->a;
                    const auto&                 p0 = e ? w.rb[static_cast<std::size_t>(c)] : w.ra[static_cast<std::size_t>(c)];
                    const float                 p[3] = { p0[0] / kSkyrimToHavok, p0[1] / kSkyrimToHavok, p0[2] / kSkyrimToHavok };
                    float acc[3] = { 0.f, 0.f, 0.f }, sw = 0.f;
                    for (int k = 0; k < BodyFollowRule::kEnds; ++k) {
                        const float wk = BodyFollowRule::ShareOk(ew[k]);
                        if (!(wk > 0.f) || !have[ew[k].src]) continue;
                        const float* B = Bm[ew[k].src];
                        for (int q = 0; q < 3; ++q) acc[q] += wk * (B[q * 3 + 0] * p[0] + B[q * 3 + 1] * p[1] + B[q * 3 + 2] * p[2] + B[9 + q]);
                        sw += wk;
                    }
                    auto& o = e ? rb[static_cast<std::size_t>(c)] : ra[static_cast<std::size_t>(c)];
                    for (int q = 0; q < 3; ++q) {
                        o[static_cast<std::size_t>(q)] = ((1.f - sw) * p[q] + acc[q]) * kSkyrimToHavok;
                        ok = ok && std::isfinite(o[static_cast<std::size_t>(q)]);
                    }
                    const float dx = o[0] - p0[0], dy = o[1] - p0[1], dz = o[2] - p0[2];
                    movedMax = (std::max)(movedMax, std::sqrt(dx * dx + dy * dy + dz * dz) / kSkyrimToHavok);
                }
            }
            if (!ok) return w.ridden ? 1 : 0;
            if (ShoulderRideWrite(s, w, ra, rb)) w.ridden = true;

            std::uint64_t st = 1469598103934665603ull;
            const auto mix = [&st](std::uint64_t a_u) { st ^= a_u; st *= 1099511628211ull; };
            mix(w.stamp);
            mix(w.twinStamp);
            mix(reinterpret_cast<std::uintptr_t>(w.body));
            for (int k = 0; k < GrabDiag::kBodyFollowSrc; ++k) mix(have[k] ? 1u + static_cast<unsigned>(k) : 0u);
            if (st == 0) st = 1;
            if (st != w.said) {
                w.said = st;
                logger::info("WCBODY SHOULDERRIDE {:08X} '{}': her {} chest shoulder World Collider(s) follow her clavicles / arm roll by her skin's shares (bodyFollowShoulder 1, "
                             "the shoulder cap's own motion) - moved up to {:.2f} u from the rigid Spine2 place now",
                             s.id, s.name, w.nRows, movedMax);
            }
            return w.ridden ? 1 : 0;
        }
    }

    namespace {
        std::vector<RE::FormID> g_rideCmp[2];
        std::size_t             g_rideCmpStale[2]{};

        void RideCleanTop(bool a_waist, bool a_shoulder) {
            const int  m      = PerfCut::Mode(ObjectHold::g_tune.perfSmall2);
            const bool run[2] = { a_waist, a_shoulder };
            g_rideEach        = m != 1;
            for (int i = 0; i < 2; ++i) {
                std::vector<WaistRideState>& v = i ? g_shoulderRide : g_waistRide;
                g_rideSaw[i]                   = false;
                g_rideCmpStale[i]              = 0;
                g_rideCmp[i].clear();
                if (!run[i] || m == 0 || v.size() <= 64) continue;
                if (m == 2) {
                    for (const auto& w : v)
                        if (g_rideLeft[i] && !FindSet(w.id)) g_rideCmp[i].push_back(w.id);
                    g_rideCmpStale[i] = g_rideCmp[i].size();
                    for (const auto& w : v)
                        if (std::find(g_rideCmp[i].begin(), g_rideCmp[i].begin() + static_cast<std::ptrdiff_t>(g_rideCmpStale[i]), w.id) ==
                            g_rideCmp[i].begin() + static_cast<std::ptrdiff_t>(g_rideCmpStale[i]))
                            g_rideCmp[i].push_back(w.id);
                    g_rideLeft[i] = false;
                    continue;
                }
                if (!g_rideLeft[i]) continue;
                g_rideLeft[i] = false;
                v.erase(std::remove_if(v.begin(), v.end(), [](const WaistRideState& w) { return FindSet(w.id) == nullptr; }), v.end());
            }
        }

        void RideCleanEnd(bool a_waistOn, bool a_shoulderOn) {
            for (int i = 0; i < 2; ++i) {
                if (g_rideCmp[i].empty() || !(i ? a_shoulderOn : a_waistOn)) continue;
                if (!g_rideSaw[i]) {
                    g_rideLeft[i] = true;
                    continue;
                }
                const std::vector<WaistRideState>& v = i ? g_shoulderRide : g_waistRide;
                const int                          k = i ? kShoulderK : kWaistK;
                std::uint64_t                      n = 0, bad = 0;
                for (std::size_t j = 0; j < g_rideCmp[i].size(); ++j) {
                    const RE::FormID id   = g_rideCmp[i][j];
                    const bool       keep = j >= g_rideCmpStale[i];
                    const bool       have = std::any_of(v.begin(), v.end(), [id](const WaistRideState& w) { return w.id == id; });
                    if (keep && !have) {
                        const Set* s = FindSet(id);
                        if (!s || s->route != kRouteData || !s->body[k]) continue;
                    }
                    ++n;
                    bad += keep != have ? 1u : 0u;
                }
                PerfCut::Count(PerfCut::kSmall2, n, bad, n, 0, 0, 1u);
            }
        }
    }

    namespace {
        constexpr float kAskNearU = 1100.f;
        bool          g_askAllNow = true, g_askNear = false;
        bool          g_askHipRun = false, g_askHipOn = false, g_askWaistRun = false, g_askWaistOn = false, g_askShRun = false, g_askShOn = false;
        float         g_askHim[3]{};
        unsigned      g_askRideWas = ~0u;
        struct AskCount { std::uint64_t frames{ 0 }, people{ 0 }, whole{ 0 }, core{ 0 }, spine{ 0 }, late{ 0 }, lateAll{ 0 }; double lateUs{ 0.0 }; };
        AskCount      g_askN;

        bool SettledNow(const Set& s) {
            for (int k = 0; k < kAll; ++k)
                if (s.body[k] && !s.posed[k]) return false;
            if (const LimbSet* L = s.limbs.get())
                for (const LimbBody& b : L->body)
                    if (b.tpl && (!b.posed || !b.poseOk)) return false;
            return true;
        }

        void AskTop(float a_dt, bool a_census) {
            const int modeWas = g_askMode;
            g_askMode  = PerfCut::Mode(ObjectHold::g_tune.wcOnDemand);
            if (g_askMode != 0 && modeWas == 0)
                for (const auto& s : g_sets) s->settled = false;
            g_askDt    = a_dt;
            g_askOpen  = false;
            g_askQuiet = false;
            const unsigned rides = (g_askHipOn ? 1u : 0u) | (g_askWaistOn ? 2u : 0u) | (g_askShOn ? 4u : 0u);
            const bool     turned = rides != g_askRideWas;
            g_askRideWas = rides;
            if (g_askMode == 0) return;
            const auto* pl = RE::PlayerCharacter::GetSingleton();
            g_askNear = PpbShlong::OCumReads();
            if (pl) {
                const auto p = pl->GetPosition();
                g_askHim[0] = p.x; g_askHim[1] = p.y; g_askHim[2] = p.z;
            }
            g_askAllNow = g_askMode == 2 || !pl || turned || a_census || g_hipEdge || ObjectHold::WcGhostVizOn() || g_ghostLive > 0 || !(ObjectHold::RigWorldOffsetBlendS() <= 0.f) ||
                          RigWorld::AsksEarly();
            ++g_askN.frames;
            g_askN.people += g_sets.size();
            if (g_askMode == 2) {
                std::uint64_t nobody = 0;
                for (const auto& s : g_sets) nobody += s->askCore + 1 != g_frame ? 1u : 0u;
                PerfCut::Count(PerfCut::kWc, 0, 0, g_sets.size());
                PerfCut::g_tally[PerfCut::kWc].d.fetch_add(nobody, std::memory_order_relaxed);
            }
        }

        bool AskWhole(const Set& s, bool a_touched) {
            if (g_askAllNow || a_touched || !s.settled || s.askAll + 1 == g_frame) return true;
            if ((static_cast<std::uint64_t>(s.id) + g_frame + kCheckEvery / 2) % kCheckEvery >= kCheckEvery - 2) return true;
            if (!g_askNear) return false;
            const RE::NiAVObject* n = s.ride[1].get();
            if (!n) return true;
            const float dx = n->world.translate.x - g_askHim[0], dy = n->world.translate.y - g_askHim[1], dz = n->world.translate.z - g_askHim[2];
            return !(dx * dx + dy * dy + dz * dz > kAskNearU * kAskNearU);
        }
        void AskPlaced(Set& s) {
            s.allFrame = g_frame;
            s.settled  = SettledNow(s);
            ++g_askN.whole;
        }
        void PlaceCore(Set& s, float a_dt) {
            PoseSet(s, a_dt);
            if (s.limbs) PoseLimbs(s, a_dt, 1, s.allFrame + 1 != g_frame);
            if (g_askWaistRun) WaistRideFrame(s, g_askWaistOn);
            if (g_askShRun) ShoulderRideFrame(s, g_askShOn);
        }
        void PlaceRest(Set& s, float a_dt) {
            if (s.limbs) PoseLimbs(s, a_dt, 2, s.allFrame + 1 != g_frame);
            if (g_askHipRun && s.limbs) HipRideFrame(s, g_askHipOn);
            s.allFrame = g_frame;
        }
        void PlaceAsked(Set& s, float a_dt) {
            if (s.askCore + 1 == g_frame) {
                PlaceCore(s, a_dt);
                ++g_askN.core;
            } else {
                PoseSet(s, a_dt, 1);
                ++g_askN.spine;
            }
        }

        struct AskShape {
            void* hk{ nullptr };
            int   n{ 0 };
            float v[E::kMaxListChildren][7]{};
            void Read(void* a_bhk) {
                static E::ShapeRead sr;
                hk = a_bhk ? E::HkOf(a_bhk) : nullptr;
                n  = 0;
                if (!hk || !E::ReadShapeLocal(hk, sr) || sr.kind != 2) return;
                n = (std::min)(static_cast<int>(sr.n), E::kMaxListChildren);
                for (int c = 0; c < n; ++c) {
                    std::memcpy(v[c], sr.a[c], 12);
                    std::memcpy(v[c] + 3, sr.b[c], 12);
                    v[c][6] = sr.r[c];
                }
            }
            bool Same(const AskShape& a_o) const { return hk == a_o.hk && n == a_o.n && std::memcmp(v, a_o.v, sizeof(v[0]) * static_cast<std::size_t>(n)) == 0; }
            void Back() const {
                float a[E::kMaxListChildren][3], b[E::kMaxListChildren][3], r[E::kMaxListChildren];
                for (int c = 0; c < n; ++c) {
                    std::memcpy(a[c], v[c], 12);
                    std::memcpy(b[c], v[c] + 3, 12);
                    r[c] = v[c][6];
                }
                if (hk && n > 0) E::RewriteCapsules(hk, n, a, b, r);
            }
        };
        void AskCompare(Set& s, bool a_rest) {
            static AskShape was[4], now;
            void* t[4]{};
            LimbSet* const L = s.limbs.get();
            if (!a_rest) { t[0] = s.body[kWaistK]; t[1] = s.twin[kWaistK]; t[2] = s.body[kShoulderK]; t[3] = s.twin[kShoulderK]; }
            else if (L)
                for (int i = 0, j = 0; i < kLimbs && j < 4; ++i)
                    if (kLimbDef[static_cast<std::size_t>(i)].slot == 8) { t[j++] = L->body[i].tpl; t[j++] = L->body[i].twin; }
            for (int j = 0; j < 4; ++j) was[j].Read(t[j]);
            static PpbBreast::Softbody::CopyHostPose pose[kAll], lpose[kLimbs];
            bool   posed[kAll], lposed[kLimbs]{}, lok[kLimbs]{};
            Offset off[kAll];
            float  lastP[kAll][3], speed = s.speedU, lp[kLimbs][3]{}, lsp[kLimbs]{};
            const bool seat = s.seat, lseat = L && L->seat;
            const std::uint64_t all = s.allFrame;
            std::memcpy(pose, s.pose, sizeof pose);
            std::memcpy(posed, s.posed, sizeof posed);
            for (int k = 0; k < kAll; ++k) off[k] = s.poseOff[k];
            std::memcpy(lastP, s.lastP, sizeof lastP);
            for (int i = 0; L && i < kLimbs; ++i) {
                lpose[i]  = L->body[i].pose;
                lposed[i] = L->body[i].posed;
                lok[i]    = L->body[i].poseOk;
                lsp[i]    = L->body[i].speedU;
                std::memcpy(lp[i], L->body[i].lastP, sizeof lp[i]);
            }
            s.allFrame = g_frame - 1;
            if (a_rest) PlaceRest(s, g_askDt);
            else PlaceCore(s, g_askDt);
            std::uint64_t nc = 0, bc = 0, bo = 0, nl = 0, bl = 0, nr = 0, br = 0;
            for (int k = 0; !a_rest && k < kAll; ++k) {
                ++nc;
                bc += s.posed[k] != posed[k] || (posed[k] && std::memcmp(&s.pose[k], &pose[k], sizeof pose[k]) != 0) ? 1u : 0u;
                bo += posed[k] && (std::memcmp(s.poseOff[k].R, off[k].R, sizeof off[k].R) != 0 || std::memcmp(s.poseOff[k].P, off[k].P, sizeof off[k].P) != 0) ? 1u : 0u;
            }
            for (int i = 0; L && i < kLimbs; ++i) {
                if ((kLimbDef[static_cast<std::size_t>(i)].slot == 8) == a_rest) continue;
                ++nl;
                bl += L->body[i].posed != lposed[i] || L->body[i].poseOk != lok[i] || (lok[i] && std::memcmp(&L->body[i].pose, &lpose[i], sizeof lpose[i]) != 0) ? 1u : 0u;
            }
            for (int j = 0; j < 4; ++j) {
                if (!t[j]) continue;
                now.Read(t[j]);
                ++nr;
                if (!now.Same(was[j])) {
                    ++br;
                    was[j].Back();
                }
            }
            std::memcpy(s.pose, pose, sizeof pose);
            std::memcpy(s.posed, posed, sizeof posed);
            for (int k = 0; k < kAll; ++k) s.poseOff[k] = off[k];
            std::memcpy(s.lastP, lastP, sizeof lastP);
            for (int i = 0; L && i < kLimbs; ++i) {
                L->body[i].pose   = lpose[i];
                L->body[i].posed  = lposed[i];
                L->body[i].poseOk = lok[i];
                L->body[i].speedU = lsp[i];
                std::memcpy(L->body[i].lastP, lp[i], sizeof lp[i]);
            }
            s.speedU   = speed;
            s.seat     = seat;
            s.allFrame = all;
            if (L) L->seat = lseat;
            PerfCut::Count(PerfCut::kWc, nc, bc, 0, a_rest ? 0u : 1u, a_rest ? 1u : 0u, 1u);
            PerfCut::Count(PerfCut::kWc, nl, bl, 0, 0, 0, 2u);
            PerfCut::Count(PerfCut::kWc, nr, br, 0, 0, 0, 4u);
            PerfCut::Count(PerfCut::kWc, nc, bo, 0, 0, 0, 16u);
        }

        void NeedCore(Set& s) {
            if (g_askQuiet) return;
            s.askCore = g_frame;
            if (g_askMode == 2) {
                if (g_askOpen && s.cmpCore != g_frame && s.poseFrame == g_frame) {
                    s.cmpCore = g_frame;
                    AskCompare(s, false);
                }
                return;
            }
            if (!g_askOpen || s.poseFrame == g_frame) return;
            const auto t0 = std::chrono::steady_clock::now();
            PlaceCore(s, g_askDt);
            ++g_askN.late;
            g_askN.lateUs += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        }

        void NeedAll(Set& s) {
            if (g_askQuiet) return;
            NeedCore(s);
            s.askAll = g_frame;
            if (g_askMode == 2) {
                if (g_askOpen && s.cmpAll != g_frame && s.allFrame == g_frame) {
                    s.cmpAll = g_frame;
                    AskCompare(s, true);
                }
                return;
            }
            if (!g_askOpen || s.allFrame == g_frame) return;
            const auto t0 = std::chrono::steady_clock::now();
            PlaceRest(s, g_askDt);
            ++g_askN.lateAll;
            g_askN.lateUs += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        }
        std::string AskText() {
            if (g_askMode == 0 || !g_askN.frames) return std::string();
            const double f = static_cast<double>(g_askN.frames);
            std::string  t = fmt::format(" | (B114) placed on demand (wcOnDemand {}), per frame: of {:.1f} people {:.1f} whole, {:.1f} her core, {:.1f} her Spine2 alone; at somebody's first ask later "
                                         "in the frame {:.2f} core + {:.2f} limbs, {:.1f} us", g_askMode, static_cast<double>(g_askN.people) / f, static_cast<double>(g_askN.whole) / f,
                                         static_cast<double>(g_askN.core) / f, static_cast<double>(g_askN.spine) / f, static_cast<double>(g_askN.late) / f,
                                         static_cast<double>(g_askN.lateAll) / f, g_askN.lateUs / f);
            g_askN = AskCount{};
            return t;
        }
    }
    void FrameEnd() {
        g_askOpen  = false;
        g_askQuiet = false;
    }
    void AskQuiet(bool a_on) { g_askQuiet = a_on; }
    int  AskMode() { return g_askMode; }

    int LimbsOf(std::uint32_t a_actorFormId, LimbOffer* a_out, int a_max, bool a_places) {
        Set*           s = (a_out && a_max > 0) ? FindSet(a_actorFormId) : nullptr;
        const LimbSet* L = s ? s->limbs.get() : nullptr;
        if (!L) return 0;
        if (g_askMode != 0 && a_places) NeedAll(*s);
        int n = 0;
        for (int i = 0; i < kLimbs && n < a_max; ++i) {
            const LimbBody& b = L->body[i];
            if (!b.tpl || !b.poseOk) continue;
            void* const hk = E::HkOf(b.tpl);
            if (!hk) continue;
            a_out[n++] = LimbOffer{ hk, &b.pose, static_cast<std::uint32_t>(kLimbRegions[kLimbDef[static_cast<std::size_t>(i)].row].region),
                                    b.posed && L->poseFrame == g_frame };

            if (b.twin && n < a_max)
                if (void* const th = E::HkOf(b.twin))
                    a_out[n++] = LimbOffer{ th, &b.pose, static_cast<std::uint32_t>(kLimbRegions[kLimbDef[static_cast<std::size_t>(i)].row].region),
                                            b.posed && L->poseFrame == g_frame };
        }
        return n;
    }

    bool LimbRegionOffered(std::uint32_t a_region) {
        return g_limbsNow >= 2 && a_region >= PPBWC::kRegionArms && a_region < PPBWC::kRegionCount && LimbAskedOf(static_cast<int>(a_region));
    }
    bool LimbOfferAny() { return g_limbsNow >= 2 && (g_askedMask.load(std::memory_order_relaxed) & (7u << PPBWC::kRegionArms)) != 0u; }

    void PublishPcwState(std::uint32_t a_actorFormId, std::uint32_t a_state, const char* a_why, int a_tenantBodies, const LimbStand& a_ls) {
        const RE::FormID    id = a_actorFormId;
        const std::uint32_t st = (a_state == PPBWC::kLegSetReady || a_state == PPBWC::kLegSetBuilding) ? a_state : static_cast<std::uint32_t>(PPBWC::kLegSetNone);
        PPBWC::BodyRegionSet g[kRegions]{};
        const Set*           s = nullptr;
        if (st != PPBWC::kLegSetNone) {
            s                       = FindSet(id);
            const auto          it  = g_gen.find(id);
            const std::uint32_t gen = s ? s->generation : (it == g_gen.end() ? 0u : it->second);
            for (int r = 0; r < kRegions; ++r) g[r] = Fill(st, r, s, gen, a_ls);
        }
        {
            std::lock_guard lk(g_pubMx);
            if (st == PPBWC::kLegSetNone) {
                for (int r = 0; r < kRegions; ++r) g_pub.erase(Key(id, r));
            } else {
                bool same = true;
                for (int r = 0; r < kRegions && same; ++r) {
                    const auto f = g_pub.find(Key(id, r));
                    same = f != g_pub.end() && SamePub(f->second, g[r]);
                }
                if (!same)
                    for (int r = 0; r < kRegions; ++r) g_pub[Key(id, r)] = g[r];
            }
        }
        PubNote& n = g_pubNote[id];
        const std::uint32_t was = n.state;
        n.state        = st;
        n.tenantBodies = a_tenantBodies;
        if (was != st)
            logger::info("WCAPI {:08X}: {} ({}) | tenant bodies of hers in her PCW {}", id,
                         st == PPBWC::kLegSetReady ? "ready" : st == PPBWC::kLegSetBuilding ? "building" : "none", a_why ? a_why : "-", a_tenantBodies);

        if ((g_askedMask.load(std::memory_order_relaxed) >> PPBWC::kRegionArms) != 0u) LimbEdges(n, id, st, g, s, a_ls);
        if (st == PPBWC::kLegSetNone) g_pubNote.erase(id);
    }

    void* BodyOn(const RE::NiAVObject* a_node, bool* a_synced) {
        if (a_synced) *a_synced = false;
        auto* col = a_node ? a_node->collisionObject.get() : nullptr;
        auto* ni  = col ? col->AsBhkNiCollisionObject() : nullptr;
        auto* wo  = ni ? ni->body.get() : nullptr;

        auto* rb  = wo ? wo->AsBhkRigidBody() : nullptr;
        void* hk  = rb ? E::HkOf(rb) : nullptr;
        if (hk && static_cast<void*>(rb->GetRigidBody()) != hk) hk = nullptr;
        if (hk && a_synced)
            *a_synced = (ni->flags.underlying() & static_cast<std::uint32_t>(RE::bhkNiCollisionObject::Flag::kSyncOnUpdate)) != 0;
        return hk;
    }
    bool MeasureOffset(const RE::NiAVObject* a_node, void* a_hk, float a_R[9], float a_P[3]) {
        Offset o;
        if (!OffsetOn(a_hk, a_node, o)) return false;
        std::memcpy(a_R, o.R, sizeof(o.R));
        std::memcpy(a_P, o.P, sizeof(o.P));
        return true;
    }
    void OffsetTarget(const RE::NiAVObject* a_node, const float a_R[9], const float a_P[3], float a_outR[9], float a_outP[3]) {
        Offset o;
        std::memcpy(o.R, a_R, sizeof(o.R));
        std::memcpy(o.P, a_P, sizeof(o.P));
        TargetOf(PoseOf(a_node), o, a_outR, a_outP);
    }
    bool KeptOffset(RE::Actor* a_actor, int a_slot, bool a_left, float a_R[9], float a_P[3]) {
        if (a_slot < 0 || a_slot >= kKeepSlots) return false;
        const Kept* k = KeptFor(a_actor, false);
        if (!k) return false;
        const KeptBody& b = k->b[a_slot][a_left ? 1 : 0];
        if (!b.have) return false;
        std::memcpy(a_R, b.off.R, sizeof(b.off.R));
        std::memcpy(a_P, b.off.P, sizeof(b.off.P));
        return true;
    }
    int KeepOffset(RE::Actor* a_actor, int a_slot, bool a_left, const float a_R[9], const float a_P[3]) {
        if (a_slot < 0 || a_slot >= kKeepSlots) return 0;
        Kept* k = KeptFor(a_actor, true);
        if (!k) return 0;
        KeptBody& b = k->b[a_slot][a_left ? 1 : 0];
        Offset o;
        std::memcpy(o.R, a_R, sizeof(o.R));
        std::memcpy(o.P, a_P, sizeof(o.P));
        const bool twice = b.cand && SameOffset(o, b.c);
        b.c    = o;
        b.cand = true;
        if (!twice) return 0;
        if (b.have && SameOffset(o, b.off)) return 1;
        b.off  = o;
        b.have = true;
        return 2;
    }
    float QuietUps() { return kQuietUps; }

    bool HasBreastRows(RE::Actor* a_actor) {
        if (!a_actor || PpbApi::IsChildActor(a_actor)) return false;
        const WcData::FamilyData* wf = DataFamilyOf(a_actor);
        if (!wf || wf->child || wf->breastRows == 0) return false;
        const WcData::Bone* bo = WcData::BoneOf(*wf, 6, false);
        for (int i = 0; bo && i < bo->count; ++i)
            if (wf->rows[bo->first + i].owner == CapsuleDescriptor::BodyPart::Breast) return true;
        return false;
    }

    int BreastRowsOf(RE::Actor* a_actor, char a_side, float a_bodyA[3][3], float a_bodyB[3][3], float a_bodyR[3], float a_worldA[3][3], float a_worldB[3][3],
                     float a_worldR[3], std::string* a_why, std::string* a_how, bool a_bare) {
        auto say = [&](const char* w) { if (a_why) *a_why = w; return 0; };
        if (!HasBreastRows(a_actor)) return say("her family's table carries no breast row (or she is a child)");
        const WcData::FamilyData* wf = DataFamilyOf(a_actor);
        struct R { float a[3], b[3], r; };
        R   rows[3]{};
        int n = 0;
        bool grown = false;
        bool bareSkip = false;
        const bool bare = a_bare && ObjectHold::WcBreastRowsBareSkinOn();
        const Set* s = FindSet(a_actor->GetFormID());
        const bool fromSet = s && s->route == kRouteData && s->tgeo.data && s->tgeo.bustMode >= 1 && s->tgeo.bustN > 0;
        if (fromSet) {
            const Geometry& g = s->tgeo;
            for (int j = 0; j < g.bustN && n < 3; ++j) {
                if (g.bustSideOf[j] != a_side) continue;
                R x;
                std::memcpy(x.a, g.bustA[j], sizeof x.a);
                std::memcpy(x.b, g.bustB[j], sizeof x.b);
                x.r = g.bustR[j];
                if (const WcCoreFit::WornMadeCap* m = WornMadeOf(g, 1, g.bustCap[j])) {
                    if (bare) bareSkip = true;
                    else {
                        std::memcpy(x.a, m->a, sizeof x.a);
                        std::memcpy(x.b, m->b, sizeof x.b);
                        x.r   = m->r;
                        grown = true;
                    }
                }
                rows[n++] = x;
            }
        } else {
            const WcData::Bone* bo = WcData::BoneOf(*wf, 6, false);
            for (int i = 0; bo && i < bo->count && n < 3; ++i) {
                const WcData::Row& row = wf->rows[bo->first + i];
                if (row.owner != CapsuleDescriptor::BodyPart::Breast || row.side != a_side) continue;
                R x;
                std::memcpy(x.a, row.a, sizeof x.a);
                std::memcpy(x.b, row.b, sizeof x.b);
                x.r = row.r;
                if (!GrabDiag::WcRowSize(a_actor, 6, row.region, 1, row.side, x.a, x.b, x.r, nullptr)) continue;
                x.r *= ObjectHold::WcBodyScale();
                bool ok = std::isfinite(x.r) && x.r >= 0.2f && x.r < 40.f;
                for (int c = 0; c < 3; ++c) ok = ok && std::isfinite(x.a[c]) && std::isfinite(x.b[c]);
                if (ok) rows[n++] = x;
            }
        }
        if (!n) return say("no breast row of that side could be sized");
        std::sort(rows, rows + n, [](const R& x, const R& y) { return x.a[2] + x.b[2] < y.a[2] + y.b[2]; });

        float       tR[9], tP[3];
        const char* poseFrom = nullptr;
        if (s && s->body[1] && s->posed[1]) {
            std::memcpy(tR, s->pose[1].R, sizeof tR);
            for (int c = 0; c < 3; ++c) tP[c] = s->pose[1].P[c] / kSkyrimToHavok;
            poseFrom = "her Spine2 template's pose";
        } else if (s && s->ride[1]) {
            TargetOf(PoseOf(s->ride[1].get()), s->off[1], tR, tP);
            poseFrom = "her Set's Spine2 node o its offset";
        } else {
            RE::NiAVObject* root = a_actor->Get3D();
            const char*     nm   = GrabDiag::SlotNodeName(6, false);
            RE::NiAVObject* node = root && nm ? root->GetObjectByName(RE::BSFixedString(nm)) : nullptr;
            if (!node) return say("her skeleton has no Spine2 node");
            Offset o;
            bool   have = false;
            if (KeptOffset(a_actor, 6, false, o.R, o.P)) { have = true; poseFrom = "her Spine2 node o her KEPT offset"; }
            else if (void* hk = GrabDiag::SlotBodyRaw(a_actor, 6, false); hk && OffsetOn(hk, node, o)) { have = true; poseFrom = "her Spine2 node o this moment's offset"; }
            else {
                float       aR[9], aT[3];
                const float sc = node->world.scale;
                if (ObjectHold::WcPoseMapperOn() && ArmIK::ConfAFromBOf(a_actor->GetFormID(), nm, aR, aT) && sc > 0.01f && std::isfinite(sc)) {
                    std::memcpy(o.R, aR, sizeof aR);
                    for (int c = 0; c < 3; ++c) o.P[c] = aT[c] * sc;
                    have     = true;
                    poseFrom = "her Spine2 node o her skeleton's mapper";
                }
            }
            if (!have) return say("no Spine2 offset yet (none kept, her ragdoll body unreadable, no mapper)");
            TargetOf(PoseOf(node), o, tR, tP);
        }
        for (float v : tR) if (!std::isfinite(v)) return say("her Spine2 pose is not a number");
        for (float v : tP) if (!std::isfinite(v)) return say("her Spine2 pose is not a number");
        for (int q = 0; q < n; ++q) {
            std::memcpy(a_bodyA[q], rows[q].a, sizeof rows[q].a);
            std::memcpy(a_bodyB[q], rows[q].b, sizeof rows[q].b);
            a_bodyR[q] = rows[q].r;
            float d[3];
            E::MulVec(tR, rows[q].a, d);
            for (int c = 0; c < 3; ++c) a_worldA[q][c] = tP[c] + d[c];
            E::MulVec(tR, rows[q].b, d);
            for (int c = 0; c < 3; ++c) a_worldB[q][c] = tP[c] + d[c];
            a_worldR[q] = rows[q].r;
        }
        if (a_how)
            *a_how = fmt::format("{} ({}), {}", fromSet ? "her World Collider's rows" : "her family's rows sized now (no World Collider set yet)",
                                 grown ? "GROWN with what she wears"
                                       : bareSkip ? "skin size: her chest bare - wcBreastRowsBareSkin 1 (what she wears would have grown them)" : "skin size",
                                 poseFrom ? poseFrom : "?");
        return n;
    }

    void LogFeatures() {

        for (int i = 0; i < WcCoreFit::kMaxChild; ++i)
            if (WcCoreFit::IsBreastChildIndex(i) != PpbBreast::Softbody::IsBreastChild(i)) {
                logger::warn("WCBODY: the core World Collider's breast-child table disagrees with the Havok breast's at Spine2 C{} - its Spine2 "
                             "fit may cover / miss a breast child (WcCoreFit.h IsBreastChildIndex vs Softbody IsBreastChild)", i);
                break;
            }
        logger::info("PPB FEATURES: body world collider regions = {} [PPB_tuning.txt wcBody] = THE CORE WORLD COLLIDER (2026-10-02): per NPC a few "
                     "FITTED capsules that stand for her head / Spine2 / Spine1 / Spine0 / pelvis capsules for the Havok rigs (head 2 - beast 3, "
                     "Spine2 2 + a non-wearer's two breast capsules, Spine1 1, Spine0 1, pelvis 1 + her two butt cheeks as they stand), sized "
                     "per NPC from {} reference bodies (perf plan 06 / R5 route b2), wcBodyScale {:.2f} | head part {}, upper body part {}, "
                     "torso + hips part {} | world collider API version {} (slot 02 GetBodyRegion) - met ONLY by a Havok rig that asked for "
                     "the interface; the RIG drops her parts in `partsMask` (the contract's L2 / L3){}",
                     ObjectHold::WcBodyOn() ? "ON" : "OFF", std::size(R::kBodies), ObjectHold::WcBodyScale(), PPBWC::kPartHead,
                     PPBWC::kPartUpperBody, PPBWC::kPartTorso, PPBWC::kVersion,

                     [] {
                         std::string t = KnobsText(ObjectHold::WcHeadThirdOn(), ObjectHold::WcChestProudU());
                         if (!t.empty())
                             t += " (candidate F: wcHeadThird 1 = a human female head carries a third capsule, `occiput`, the back of her "
                                  "skull; wcChestProudU above 0 = a measured woman's Spine2 carries a `sternum` capsule up her breastbone, "
                                  "its ridge that far outside her skin line, -1 = the `chest:` measure only)";

                         if (ObjectHold::WcChestRideOn())
                             t += KnobsText(false, 0.f, true) +
                                  " (candidate G: a sternum capsule placed with her KEPT chest-body offset RIDES her chest body - the 1 Hz "
                                  "size check places it with the offset it was BUILT with, so a shift of that offset alone no longer "
                                  "RESIZES her; it may stand 0.5-2 u off her measured skin line until her next rebuild)";

                         if (ObjectHold::WcNeckOn())
                             t += " | wcNeck 1: her neck World Collider = her family's sculpted WcNeck data row, no pad (DATA route: the rebuilt adult "
                                  "families) or a copy of her own neck capsules + 1 u (LEGACY route: every other family incl. the kids, or a refused data route)";

                         if (ObjectHold::WcNeckOn())
                             t += fmt::format(" | wcNeckPart {} (WC API v3): her neck's copy takes its OWN part {} (region 3 `neck`) only once a rig "
                                              "READS region 3 through slot 02 - until then part 20, as v2{}", ObjectHold::WcNeckPartOn() ? 1 : 0,
                                              PPBWC::kPartNeck, ObjectHold::WcNeckPartOn() ? "" : " (0: region 3 is answered `false`, as a v2 PPB)");

                         t += fmt::format(" | 2a: core WCs = PCW templates, no game-world WC - her six core bodies are DETACHED templates in no world, "
                                          "posed every frame on her node o her ragdoll offset (the mapper fallback wcPoseMapper {}) and offered to HER PCW and "
                                          "her neighbours' PCWs (her neck to neighbours: pcwOthersNeck {}); slot 02 `ready` = they stand in HER PCW, "
                                          "published by PPB's PCW host every frame | wcBuildingEarly {}: inert on 2a (the host's per-frame state subsumes it)",
                                          ObjectHold::WcPoseMapperOn() ? 1 : 0, ObjectHold::PcwOthersNeckOn() ? 1 : 0, ObjectHold::WcBuildingEarlyOn() ? 1 : 0);

                         t += fmt::format(" | wcGhostViz {}: debug ghosts = a KEYFRAMED copy of every NPC's own core World Collider templates in her cell's "
                                          "game world on PPB's layer 63 (a private system group; the Collision Visualizer draws them yellow - collviz_vr.ini "
                                          "layerColors 63:ffff00), never offered to anything; layer 63 claimed at the knob's first 0 -> 1 of the session "
                                          "(row 63 := 0, bit 63 cleared in all 64 rows, never restored){}", ObjectHold::WcGhostVizOn() ? 1 : 0,
                                          ObjectHold::WcGhostVizOn() ? "" : " - 0: none, the layer table untouched");

                         if (const int lv = ObjectHold::WcLimbsLevel(); lv > 0)
                             t += fmt::format(" | wcLimbs {}{}: the LIMB World Colliders (stage 2b) - a rebuilt adult's (DATA route) 12 keyframed list "
                                              "templates on her arms (L56 p11), legs (p12) and feet (p13), sized from her family's limb rows like her ragdoll "
                                              "capsules, posed every frame on her node o her ragdoll offset, receipted (WCPCW ... LIMBS) - {}; wcWornLimbs {}: {}; "
                                              "with wcGhostViz 1 her limb templates get yellow debug ghosts too (layer 63, never offered)", lv,
                                              lv > kLimbsBuilt ? fmt::format(" (runs as {} in this build)", kLimbsBuilt) : std::string(),
                                              lv >= 2 ? "at 2 offered to her PCW (RW API v5 kinds 15 / 16 / 17) and her neighbours' PCWs for each region a rig READ "
                                                        "(slot 02, WC API v4 regions 4 / 5 / 6) - none before such a read"
                                                      : "at 1 SHADOW: in no game world, offered to NO world",
                                              ObjectHold::WcWornLimbsOn() ? 1 : 0,
                                              ObjectHold::WcWornLimbsOn() ? "they GROW WITH HER ARMOUR at wcWorn 4 (a second job on the torso fit's decoded points: "
                                                                            "every piece drawn on her limb bones, within wcWornReachU, never below their size)"
                                                                          : "skin size");

                         if (ObjectHold::WcWornRebuiltAsyncOn())
                             t += fmt::format(" | wcWornRebuiltAsync 1: a REBUILT (her 3D swapped while loaded) stands AS SIZED from its frame and her armour fit "
                                              "goes to the fit worker, its answer landing through the RESIZE path a few frames later (needs wcWornAsync 1: "
                                              "now {})", ObjectHold::WcWornAsyncOn() ? 1 : 0);
                         return t;
                     }());
    }

    static void SeatMark(RigWorld::SeatFrame* a_sf, double& a_t, double RigWorld::SeatFrame::*a_part) {
        if (!a_sf) return;
        const double n = RigWorld::SeatsNowUs();
        a_sf->*a_part += n - a_t;
        a_t = n;
    }
    void OnFrame(float a_dt) {
        ++g_frame;
        if (!ObjectHold::WcBodyOn()) {
            if (!g_sets.empty()) ReleaseAll("wcBody 0");
            if (!g_wornPend.empty() || !g_wornKept.empty()) WornDropAll("wcBody 0");
            g_queue.clear();
            {
                std::lock_guard lk(g_pubMx);
                g_pub.clear();
            }
            if (g_wasOn && !g_saidOff) logger::info("WCBODY: OFF (wcBody 0) - no NPC carries a core World Collider; every rig keeps its own colliders");
            g_wasOn   = false;
            g_saidOff = true;
            return;
        }
        if (!g_wasOn) {
            g_wasOn   = true;
            g_saidOff = false;
            logger::info("WCBODY: ON (wcBody 1) - every NPC PPB covers gets her CORE World Collider (head / upper body / torso + hips), nearest "
                         "first, {} per frame, wcBodyScale {:.2f} | {}",
                         ObjectHold::WcBodyBuildsPerFrame(), ObjectHold::WcBodyScale(), AskedText());
        }

        g_limbsNow = ObjectHold::WcLimbsLevel();
        if (g_limbsNow > 0) g_limbsSeen = true;
        else if (g_limbsLive) DropAllLimbs("wcLimbs 0");

        {
            const std::uint32_t raw = ObjectHold::WcHipTagBBits();
            const std::uint32_t key = raw & V7Rule::kHipBuilt;
            if ((raw & ~V7Rule::kHipBuilt) != 0u && !g_hipUnbuiltSaid) {
                g_hipUnbuiltSaid = true;
                logger::warn("WCBODY HIPAB: wcHipTagB {} names bit(s) 0x{:X} this build does not have - IGNORED (built: 0x{:X} = 1 pelvis, 2 waist side pair, 4 butt "
                             "rows, 8 waist front, 16 top thigh row, 32 second thigh row); said once", raw, raw & ~V7Rule::kHipBuilt, V7Rule::kHipBuilt);
            }
            g_hipEdge = key != g_hipKey;
            if (g_hipEdge) {
                g_hipKeyWas = g_hipKey;
                g_hipKey    = key;
            }
        }

        if (const bool tag = RigWorld::TagBOn(); tag != g_tagBWas) {
            g_tagBWas = tag;
            int relabelled = 0;
            for (auto& sp : g_sets)
                if (sp && sp->limbs) {
                    RefilterLimbs(*sp);
                    ++relabelled;
                }
            int hipCore = 0;
            for (auto& sp : g_sets)
                for (int k = 3; sp && k <= 4; ++k) {
                    if (sp->twin[k]) {
                        E::SetFilterWord(E::HkOf(sp->twin[k]), HipCoreWord(sp->group));
                        ++hipCore;
                    }
                    if (sp->hipWhole[k] && sp->body[k]) {
                        E::SetFilterWord(E::HkOf(sp->body[k]), HipCoreWord(sp->group));
                        ++hipCore;
                    }
                }
            logger::info("WCBODY TAGS: her forearm + hand World Colliders carry layer-56 part {} now ({}) - {} NPC(s) with limb templates re-labelled in place; "
                         "each copy takes its word at its next update{}", tag ? V7Rule::kPartArmsB : 11u, tag ? "B: a rig set to A ignores them" : "A again, as v6",
                         relabelled,
                         g_hipKey ? fmt::format(" | wcHipTagB 0x{:X}: {} core hip body(ies) on part {}, her thigh hip bodies on part {}", g_hipKey, hipCore,
                                                V7Rule::HipPart(false, tag), V7Rule::HipPart(true, tag))
                                  : std::string());
        }

        {
            const int k = ObjectHold::PcwKidsLevel();
            if (k != g_kidsNow) KidsEdgeSay(k, g_kidsNow);
            g_kidsNow = k;
        }
        const auto now = std::chrono::steady_clock::now();
        static auto s_lastCensus = now;
        const bool log = ObjectHold::WcBodyLogOn();

        const bool asked       = LegSet::RigAsked();
        bool       refilterAll = (asked && !g_askedSeen) | g_refilterAsked.exchange(false, std::memory_order_acq_rel);
        g_askedSeen            = asked;

        {
            const bool knob = ObjectHold::WcNeckPartOn();
            if (knob && !g_neckKnobWas) g_neckRefusedSaid.store(false, std::memory_order_relaxed);
            g_neckKnobWas  = knob;
            const bool own = NeckOwnPartOf(g_askedMask.load(std::memory_order_acquire), knob);
            g_neckEdge     = own != g_neckOwn;
            if (g_neckEdge) {
                g_neckOwn   = own;
                refilterAll = true;
            }
        }

        if (g_frame % kScanEvery == (2 * kScanEvery) / 3) HopLog::NoteSrc(HopLog::kSrcWcScan, 1);
        if (g_frame % kScanEvery == (2 * kScanEvery) / 3) Scan();

        {
            const bool early = ObjectHold::WcBuildingEarlyOn();
            if (early != g_earlyOn) {
                g_earlyOn = early;
                if (early) {
                    if (g_earlySaid) g_earlySince = "the knob turned on";
                    g_earlySaid = false;
                }
            }

        }

        RigWorld::SeatFrame* const sf = RigWorld::SeatsRec();
        if (sf) sf->covered = static_cast<std::uint32_t>(g_sets.size());

        enum class Act { Keep, Remove, Swap };
        struct Job {
            Set*        s{ nullptr };
            Act         act{ Act::Keep };
            bool        requeue{ false };
            bool        resize{ false };
            bool        refilter{ false };
            bool        failed{ false };
            bool        downChanged{ false };
            std::uint32_t neckWas{ 0 };
            std::string why;
            std::unique_ptr<Prep> prep;
            bool                  limbSwap{ false };
            std::string           limbWhy;
            std::unique_ptr<Prep> fitClone;
        };
        const double     sfLoop0 = sf ? RigWorld::SeatsNowUs() : 0.0;
        std::vector<Job> jobs;
        jobs.reserve(g_sets.size());

        if (g_fw.load(std::memory_order_relaxed)) WornPoll(log);
        for (auto& sp : g_sets) {
            Set& s = *sp;
            Job  j;
            j.s = &s;
            j.neckWas = s.neckPartNow;
            auto* a    = RE::TESForm::LookupByID<RE::Actor>(s.id);
            auto* root = a ? a->Get3D(false) : nullptr;
            auto* cell = a ? a->GetParentCell() : nullptr;
            auto* w    = cell ? cell->GetbhkWorld() : nullptr;
            if (!a) { j.act = Act::Remove; j.why = "she is gone"; }
            else if (!root) { j.act = Act::Remove; j.why = "her 3D unloaded"; }

            else if (root != s.root3D && !Wanted(a)) { j.act = Act::Remove; j.why = "her 3D changed and PPB no longer covers her (race / skeleton / disabled)"; }
            else if (root != s.root3D) { j.act = Act::Swap; j.why = "her 3D changed"; }

            else if (WornPend* wp = g_wornPend.empty() ? nullptr : WornResizeAnswer(s, root)) {
                WornApply(*wp);
                if (!g_wornReAsk.empty()) g_wornReAsk.erase(s.id);
                j.act    = Act::Swap;
                j.resize = true;
                j.why    = std::move(wp->why);
                j.prep   = std::move(wp->prep);
                g_wornPend.erase(s.id);
            }
            else if ((static_cast<std::uint64_t>(s.id) + g_frame + kCheckEvery / 2) % kCheckEvery == 0) {
                HopLog::NoteSrc(HopLog::kSrcWcCheck, 1);
                const double sfC0 = sf ? RigWorld::SeatsNowUs() : 0.0;
                double       sfT  = sfC0;
                if (!Wanted(a)) { j.act = Act::Remove; j.why = "PPB no longer covers her (race / skeleton / disabled)"; }
                else {
                    for (int k = 0; k < kBodies && j.act == Act::Keep; ++k)
                        if (!s.ride[k] || !IsInside(s.ride[k].get(), root)) { j.act = Act::Swap; j.why = "her trunk / head nodes left her 3D"; }

                    if (j.act == Act::Keep && s.body[kNeck] && (!s.ride[kNeck] || !IsInside(s.ride[kNeck].get(), root))) { j.act = Act::Swap; j.why = "her neck node left her 3D"; }

                    if (j.act == Act::Keep && !DownOf(a)) {
                        auto        ngHeap = std::make_unique<Geometry>();
                        Geometry&   ng     = *ngHeap;
                        std::string why;
                        const bool  wearer = PpbBreast::Softbody::HasBreastWorldCollider(s.id);

                        RideSeen rs;

                        if (sf) sfT = RigWorld::SeatsNowUs();
                        std::string dataWhy = s.route == kRouteData ? DataStaleWhy(a, s.tgeo) : std::string();
                        SeatMark(sf, sfT, &RigWorld::SeatFrame::wcStampsUs);

                        std::string reAskWhy;
                        if (!g_wornReAsk.empty())
                            if (const auto ra = g_wornReAsk.find(s.id); ra != g_wornReAsk.end()) {
                                const auto pend = g_wornPend.find(s.id);
                                if (!ObjectHold::WcWornDropReAskOn()) g_wornReAsk.erase(ra);
                                else if (pend == g_wornPend.end() || pend->second.limbOnly)
                                    reAskWhy = fmt::format("her armour fit's answer (job {}{}, posted at gen {}; now gen {}) was DROPPED ({}) - ASKED AGAIN "
                                                           "(wcWornDropReAsk 1)", ra->second.seq, ra->second.rebuilt ? ", after a REBUILT" : "", ra->second.gen,
                                                           s.generation, ra->second.why);
                            }
                        bool reAskNow = false;
                        bool resizeIt = CaptureNow(a, s.male, s.beast, wearer, s.ride[1].get(), s.off[1], s.geo.chest, rs, ng, why);
                        SeatMark(sf, sfT, &RigWorld::SeatFrame::wcCaptureUs);

                        if (rs.seated != s.seatedChest) {
                            s.seatedChest = rs.seated;
                            if (log)
                                logger::info("WCBODY SEATED {:08X} '{}': {}", s.id, s.name,
                                             rs.seated ? "she is NOT attached (furniture / a lean / ragdoll / AI off: no offset is ever kept for her then) and her chest "
                                                         "capsule does not ride - her size check places it with the offset ITS BUILD placed it with: a shift of her "
                                                         "seated offset no longer RESIZES her core (B59-1; RD10 sec. 6 - France / Mina / Nuai re-sized every few "
                                                         "seconds while seated, each time her whole Havok breast was rebuilt)"
                                                       : "attached again (or her capsule rides now) - her size check places her chest capsule as before (F-k / "
                                                         "candidate G)");
                        }
                        if (resizeIt && SameSize(ng, s.geo) && dataWhy.empty()) {
                            reAskNow = !reAskWhy.empty();
                            resizeIt = reAskNow;
                        }
                        if (resizeIt) {
                            j.prep = std::make_unique<Prep>();
                            j.prep->wornDefer = true;
                            if (Prepare(a, root, *j.prep, why)) {
                                j.act    = Act::Swap;
                                j.resize = true;
                                if (!g_wornReAsk.empty()) g_wornReAsk.erase(s.id);
                                j.why    = reAskNow ? reAskWhy
                                         : ng.wearer != s.geo.wearer ? (ng.wearer ? std::string("her Havok breast's World Collider now exists")
                                                                                  : std::string("her Havok breast's World Collider is gone"))
                                         : ng.headThird != s.geo.headThird ? fmt::format("wcHeadThird {} -> {}", s.geo.headThird ? 1 : 0, ng.headThird ? 1 : 0)
                                         : ng.neckAsked != s.geo.neckAsked ? fmt::format("wcNeck {} -> {}", s.geo.neckAsked ? 1 : 0, ng.neckAsked ? 1 : 0)
                                         : ng.chestProud != s.geo.chestProud ? fmt::format("wcChestProudU {:.2f} -> {:.2f}", s.geo.chestProud, ng.chestProud)

                                         : ng.worn.level != s.geo.worn.level ? fmt::format("wcWorn {} -> {}", s.geo.worn.level, ng.worn.level)
                                         : ng.worn.reach != s.geo.worn.reach ? fmt::format("wcWornReachU {:.2f} -> {:.2f}", s.geo.worn.reach, ng.worn.reach)

                                         : ng.worn.skinMode != s.geo.worn.skinMode ? fmt::format("wcWornSkin {} -> {}", s.geo.worn.skinMode, ng.worn.skinMode)
                                         : ng.worn.sinkW != s.geo.worn.sinkW ? fmt::format("wcWornSinkW {:.2f} -> {:.2f}", s.geo.worn.sinkW, ng.worn.sinkW)

                                         : ng.worn.f6 != s.geo.worn.f6 ? fmt::format("wcWornF6 {} -> {}", s.geo.worn.f6, ng.worn.f6)
                                         : ng.worn.grooveU != s.geo.worn.grooveU ? fmt::format("wcWornGrooveU {:.2f} -> {:.2f}", s.geo.worn.grooveU, ng.worn.grooveU)
                                         : ng.worn.plate != s.geo.worn.plate ? fmt::format("wcWornPlate {} -> {}", s.geo.worn.plate, ng.worn.plate)
                                         : ng.worn.fwd != s.geo.worn.fwd ? fmt::format("wcWornForward {} -> {}", s.geo.worn.fwd, ng.worn.fwd)

                                         : ng.worn.mixShare != s.geo.worn.mixShare ? fmt::format("wcWornMixShare {:.2f} -> {:.2f}", s.geo.worn.mixShare, ng.worn.mixShare)
                                         : ng.worn.shapeXf != s.geo.worn.shapeXf
                                             ? ((ng.worn.shapeXf != 0) == (s.geo.worn.shapeXf != 0)
                                                    ? ((ng.worn.shapeXf >= 2) == (s.geo.worn.shapeXf >= 2)
                                                           ? fmt::format("wcWornShapeXfVote {} -> {}", s.geo.worn.shapeXf == 3 ? 1 : 0, ng.worn.shapeXf == 3 ? 1 : 0)
                                                           : fmt::format("wcWornShapeXfTrunk {} -> {}", s.geo.worn.shapeXf >= 2 ? 1 : 0, ng.worn.shapeXf >= 2 ? 1 : 0))
                                                    : fmt::format("wcWornShapeXf {} -> {}", s.geo.worn.shapeXf ? 1 : 0, ng.worn.shapeXf ? 1 : 0))
                                         : ng.worn.topDrop != s.geo.worn.topDrop ? fmt::format("wcWornChainTopDropU {:.2f} -> {:.2f}", s.geo.worn.topDrop, ng.worn.topDrop)
                                         : ng.worn.stepRule != s.geo.worn.stepRule ? fmt::format("wcWornStepRule {} -> {}", s.geo.worn.stepRule, ng.worn.stepRule)
                                         : ng.worn.capOwn != s.geo.worn.capOwn ? fmt::format("wcWornCapOwn {} -> {}", s.geo.worn.capOwn, ng.worn.capOwn)
                                         : ng.worn.growShare != s.geo.worn.growShare ? fmt::format("wcWornGrowShare {:.2f} -> {:.2f}", s.geo.worn.growShare, ng.worn.growShare)
                                         : ng.worn.rigUnder != s.geo.worn.rigUnder ? fmt::format("wcWornRigUnder {} -> {}", s.geo.worn.rigUnder, ng.worn.rigUnder)
                                         : ng.worn.beltBand != s.geo.worn.beltBand ? fmt::format("wcWornBeltBand {} -> {}", s.geo.worn.beltBand, ng.worn.beltBand)
                                         : ng.worn.beltBandU != s.geo.worn.beltBandU ? fmt::format("wcWornBeltBandU {:.2f} -> {:.2f}", s.geo.worn.beltBandU, ng.worn.beltBandU)
                                         : ng.worn.hug != s.geo.worn.hug ? fmt::format("hug vote 0x{:03X} -> 0x{:03X}", s.geo.worn.hug, ng.worn.hug)
                                         : ng.worn.data != s.geo.worn.data ? fmt::format("wcWornData {} -> {}", s.geo.worn.data, ng.worn.data)
                                         : ng.worn.sig != s.geo.worn.sig ? std::string("what she wears changed (wcWorn)")
                                         : (std::abs(ng.scale - s.geo.scale) > 1e-4f ? fmt::format("wcBodyScale {:.2f} -> {:.2f}", s.geo.scale, ng.scale)
                                         : !dataWhy.empty() ? dataWhy
                                                            : std::string("her capsules changed (size / shape / a re-dress)"));
                            }
                        }
                        SeatMark(sf, sfT, &RigWorld::SeatFrame::wcPrepUs);

                        if (rs.on && j.act == Act::Keep) RideReceipt(a, s, rs.fk, log);

                        if (j.act == Act::Keep && s.speedU < kQuietUps) {
                            const bool keep = ObjectHold::WcBodyKeepOffsetOn();
                            const bool file = keep && ObjectHold::ActorRagdollAttached(a) && !Interop::IsActorGrabbedByPlayer(a);
                            int changed = 0;
                            for (int k = 0; k < kAll; ++k) {
                                if (k == kNeck && !s.body[kNeck]) continue;
                                const int state = keep ? BodyStateNow(s.ride[k].get(), w) : 2;
                                if (keep && state == 0) continue;
                                Offset o;
                                if (OffsetOf(a, k, s.ride[k].get(), o) && !SameOffset(o, s.off[k])) {

                                    if (const float gs = ObjectHold::RigWorldOffsetBlendS(); gs > 0.f) {
                                        const double ns = GlideNowS();
                                        s.glFrom[k] = OffsetInUse(s, k, gs, ns);
                                        s.glT0[k]   = ns;
                                    }
                                    s.off[k] = o;
                                    ++changed;
                                }
                                if (file && state == 2) {
                                    Offset m;
                                    if (OffsetOf(a, k, s.ride[k].get(), m)) KeepOffset(a, kDef[k].slot, false, m.R, m.P);
                                }
                            }
                            if (changed) {
                                ++g_nReseated;
                                if (log) logger::info("WCBODY {:08X} '{}': {} body offset(s) re-measured while she stood still (her riding nodes "
                                                      "< {:.0f} u/s) - the core follows them from this frame, no rebuild",
                                                      s.id, s.name, changed, kQuietUps);
                            }

                            if (s.limbs) ReMeasureLimbs(a, s, w, log);
                        }
                        SeatMark(sf, sfT, &RigWorld::SeatFrame::wcRemeasureUs);

                        if (j.act == Act::Keep && !j.prep && g_limbsNow > 0 && s.route == kRouteData) j.prep = LimbDecide(a, root, s, j.limbSwap, j.limbWhy);
                        SeatMark(sf, sfT, &RigWorld::SeatFrame::wcLimbsUs);
                    }
                }
                if (sf) {
                    const double d = RigWorld::SeatsNowUs() - sfC0;
                    ++sf->wcChecks;
                    sf->wcCheckUs += d;
                    sf->wcCheckMaxUs = (std::max)(sf->wcCheckMaxUs, d);
                }
            }

            if (j.act == Act::Swap && j.resize && j.prep && j.prep->wornJob) {
                WornPark(s.id, false, s.generation, std::move(j.prep), std::move(j.why), s.name);
                j.act    = Act::Keep;
                j.resize = false;
                j.why.clear();
            }

            if (j.limbSwap && j.prep && j.prep->wornJob) {
                LimbPark(s, std::move(j.prep), std::move(j.limbWhy));
                j.limbSwap = false;
            }

            if (g_limbsNow > 0 && j.act == Act::Keep && !j.limbSwap && !j.prep && !g_wornPend.empty()) j.limbSwap = LimbAnswerTake(s, root, j.prep, j.limbWhy);
            if (j.act == Act::Swap && !j.resize) {
                std::string why;
                j.prep = std::make_unique<Prep>();

                j.prep->wornDefer = ObjectHold::WcWornRebuiltAsyncOn();
                if (!Prepare(a, root, *j.prep, why)) {
                    j.act     = Act::Remove;
                    j.why    += fmt::format("; her new body is not ready ({})", why);
                    j.requeue = true;
                } else if (j.prep->wornJob)
                    RebuiltAsyncSplit(*j.prep, j.fitClone);
            }
            if (j.act == Act::Keep && s.groupNode) {
                const std::uint32_t g = WordOfBodyOn(s.groupNode.get()) >> 16;
                if (g && g != s.group) {
                    s.generation = ++g_gen[s.id];
                    if (log) logger::info("WCBODY {:08X} '{}': her ragdoll group is now 0x{:04X} (was 0x{:04X}) - her core World Collider carries it, re-filtered, gen {}",
                                          s.id, s.name, g, s.group, s.generation);
                    s.group    = g;
                    j.refilter = true;
                }
            }
            if (j.act == Act::Keep && a) {
                const std::uint32_t dn = DownOf(a);
                if (dn != s.down) { s.down = dn; j.downChanged = true; }
            }
            if (j.act == Act::Keep && refilterAll) j.refilter = true;
            jobs.push_back(std::move(j));
        }
        if (sf) sf->wcLoopUs += RigWorld::SeatsNowUs() - sfLoop0;

        const double sfBuild0 = sf ? RigWorld::SeatsNowUs() : 0.0;
        struct Build {
            RE::FormID  id{ 0 };
            std::string name;
            Prep        prep;
            bool        ok{ false };
        };
        std::vector<Build> builds;

        if (!g_wornPend.empty())
            for (auto it = g_wornPend.begin(); it != g_wornPend.end();) {
                WornPend& wp = it->second;
                if (!wp.birth || !wp.answered) {
                    ++it;
                    continue;
                }
                auto*       a    = RE::TESForm::LookupByID<RE::Actor>(it->first);
                auto*       root = a ? a->Get3D(false) : nullptr;
                const char* bad  = !root ? "her 3D unloaded" : !Wanted(a) ? "PPB no longer covers her" : (!wp.prep || root != wp.prep->root3D) ? "her 3D changed"
                                 : FindSet(it->first) ? "she carries a core already" : nullptr;
                if (bad) {
                    WornDrop(it->first, wp, bad, log);
                    it = g_wornPend.erase(it);
                    continue;
                }
                WornApply(wp);
                auto   bHeap = std::make_unique<Build>();
                Build& b     = *bHeap;
                b.id   = it->first;
                b.name = std::move(wp.name);
                b.prep = std::move(*wp.prep);
                builds.push_back(std::move(b));
                it = g_wornPend.erase(it);
            }
        for (int budget = ObjectHold::WcBodyBuildsPerFrame(); budget > 0 && !g_queue.empty();) {
            const RE::FormID id = g_queue.front();
            g_queue.pop_front();
            if (FindSet(id)) continue;
            if (std::any_of(builds.begin(), builds.end(), [id](const Build& x) { return x.id == id; })) { M1Said(id); continue; }

            if (!g_wornPend.empty() && g_wornPend.count(id)) continue;
            auto* a    = RE::TESForm::LookupByID<RE::Actor>(id);
            auto* root = a ? a->Get3D(false) : nullptr;
            if (!root || !Wanted(a)) { Unpublish(id); continue; }
            --budget;
            auto   bHeap = std::make_unique<Build>();
            Build& b     = *bHeap;
            b.id   = id;
            b.name = a->GetName();
            b.prep.wornDefer = true;
            std::string why;
            if (!Prepare(a, root, b.prep, why)) { WaitOnce(id, a, why); RetireRefs(b.prep); continue; }
            if (b.prep.wornJob) {

                WornPark(id, true, 0, std::make_unique<Prep>(std::move(b.prep)), std::string(), b.name);
                continue;
            }
            builds.push_back(std::move(b));
        }

        if (sf) sf->wcBuildsUs += RigWorld::SeatsNowUs() - sfBuild0;
        std::vector<std::unique_ptr<Set>> born;
        const auto          t0      = std::chrono::steady_clock::now();
        const std::uint64_t madeWas = g_tplNew;
        const std::uint64_t limbMadeWas = g_limbNew;
        int                 hipRemade   = 0;

        const bool          hipRideOn   = ObjectHold::WcHipRideOn();
        const bool          hipRideRun  = hipRideOn || g_hipRidden > 0;
        int                 hipRidden   = 0;

        const bool          waistOn     = BodyFollowRule::OnOf(ObjectHold::BodyFollowWaistKnob());
        const bool          waistRun    = waistOn || g_waistRidden > 0;
        int                 waistRidden = 0;

        const bool          shoulderOn     = BodyFollowRule::OnOf(ObjectHold::BodyFollowShoulderKnob());
        const bool          shoulderRun    = shoulderOn || g_shoulderRidden > 0;
        int                 shoulderRidden = 0;
        RideCleanTop(waistRun, shoulderRun);
        g_askHipRun = hipRideRun; g_askHipOn = hipRideOn; g_askWaistRun = waistRun; g_askWaistOn = waistOn; g_askShRun = shoulderRun; g_askShOn = shoulderOn;
        AskTop(a_dt, now - s_lastCensus >= std::chrono::seconds(10));
        int askPassed = 0;
        for (auto& j : jobs) {
            Set& s = *j.s;
            if (j.act == Act::Remove) {
                DropBodies(s);
                continue;
            }
            if (j.act == Act::Swap) {
                if (!j.prep) {
                    DropBodies(s);
                    j.failed = true;
                    j.why += " - no prep";
                    continue;
                }
                Adopt(s, *j.prep);
                if (!MakeTemplates(s, j.prep.get())) {
                    DropBodies(s);
                    j.failed = true;
                    j.why += " - her templates could not be made";
                    continue;
                }
                if (s.limbs || g_limbsNow > 0) MakeLimbTemplates(s, j.resize ? "RESIZED" : "REMADE", j.why);
                if (j.fitClone) RebuiltAsyncPark(s, j.fitClone);
            } else if (j.refilter) {
                for (int k = 0; k < kAll; ++k) {
                    if (s.body[k]) E::SetFilterWord(E::HkOf(s.body[k]), CoreBodyWordOf(s, k));
                    if (s.twin[k]) E::SetFilterWord(E::HkOf(s.twin[k]), HipCoreWord(s.group));
                }
                s.neckPartNow = s.body[kNeck] ? PPBWC::PartOf(BodyWordOf(kNeck, s.group)) : 0u;
                ++g_nRefiltered;
                if (s.limbs) RefilterLimbs(s);
            }

            if (j.limbSwap && j.act == Act::Keep && j.prep) {
                AdoptLimbs(s, *j.prep);
                MakeLimbTemplates(s, "RE-MADE (limbs only)", j.limbWhy);
                ++g_limbRemade;
            }

            if (g_hipEdge && j.act == Act::Keep && s.route == kRouteData) {
                if (!MakeTemplates(s, nullptr)) {
                    DropBodies(s);
                    j.failed = true;
                    j.why += " - her templates could not be re-made (wcHipTagB)";
                    continue;
                }
                if (s.limbs) MakeLimbTemplates(s, "RE-MADE (wcHipTagB)", fmt::format("wcHipTagB 0x{:X} -> 0x{:X}", g_hipKeyWas, g_hipKey));
                ++hipRemade;
            }
            if (g_askMode == 1 && !AskWhole(s, j.act == Act::Swap || j.limbSwap)) {
                PlaceAsked(s, a_dt);
                ++askPassed;
                continue;
            }
            PoseSet(s, a_dt);
            if (s.limbs) PoseLimbs(s, a_dt, 0, g_askMode == 1 && s.allFrame + 1 != g_frame);
            if (hipRideRun && s.limbs) hipRidden += HipRideFrame(s, hipRideOn);
            if (waistRun) waistRidden += WaistRideFrame(s, waistOn);
            if (shoulderRun) shoulderRidden += ShoulderRideFrame(s, shoulderOn);
            if (g_askMode != 0) AskPlaced(s);
        }
        for (auto& b : builds) {
            auto s  = std::make_unique<Set>();
            s->id   = b.id;
            s->name = b.name;
            Adopt(*s, b.prep);
            if (!MakeTemplates(*s, &b.prep)) {
                DropBodies(*s);
                RetireRefs(*s);
                continue;
            }
            if (s->limbs || g_limbsNow > 0) MakeLimbTemplates(*s, "MADE", std::string());
            PoseSet(*s, a_dt);
            if (s->limbs) PoseLimbs(*s, a_dt);
            if (hipRideRun && s->limbs) hipRidden += HipRideFrame(*s, hipRideOn);
            if (waistRun) waistRidden += WaistRideFrame(*s, waistOn);
            if (shoulderRun) shoulderRidden += ShoulderRideFrame(*s, shoulderOn);
            if (g_askMode != 0) AskPlaced(*s);
            b.ok = true;
            born.push_back(std::move(s));
        }
        RideCleanEnd(waistOn, shoulderOn);
        if (askPassed) {
            waistRidden    = (std::max)(waistRidden, g_waistRidden);
            shoulderRidden = (std::max)(shoulderRidden, g_shoulderRidden);
            hipRidden      = (std::max)(hipRidden, g_hipRidden);
        }
        g_askOpen = g_askMode != 0;
        if (waistRun) g_waistRidden = waistRidden;
        if (shoulderRun) g_shoulderRidden = shoulderRidden;
        if (hipRideRun) g_hipRidden = hipRidden;
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        if (sf) sf->wcPassUs += us;
        if (!jobs.empty() || !builds.empty()) {
            g_driveUsSum += us;
            g_driveUsMax = (std::max)(g_driveUsMax, us);
            ++g_driveN;
        }

        if (g_tplNew != madeWas || g_limbNew != limbMadeWas)
            if (const auto rep = E::TakeListShapeReport(); rep.fellBack > 0) {
                g_listFellBack += rep.fellBack;
                g_listFailure = rep.lastFailure;
                logger::warn("WCPCW: {} template(s) could NOT get their capsule list and carry their FIRST capsule only - {}", rep.fellBack, rep.lastFailure);
            }

        bool masksChanged = !born.empty();
        for (auto& j : jobs) {
            Set& s = *j.s;
            if (j.act == Act::Remove || j.failed) {
                if (log) logger::info("WCPCW {:08X} '{}': templates DROPPED ({}){}", s.id, s.name, j.why, j.requeue || j.failed ? " - she is queued again" : "");
                Unpublish(s.id);
                ++g_nRemoved;
                masksChanged = true;
            } else if (j.act == Act::Swap) {
                ++(j.resize ? g_nResized : g_nRebuilt);
                masksChanged = true;
                if (log) LogGeometry(s, j.resize ? "RESIZED" : "REMADE", j.why, j.prep.get());
            }
        }

        int neckMoved = 0;
        for (auto& j : jobs) {
            if (j.act == Act::Remove || j.failed || !j.neckWas) continue;
            const Set& s = *j.s;
            if (!s.neckPartNow || j.neckWas == s.neckPartNow) continue;
            ++neckMoved;
            logger::info("WCBODY {:08X} '{}': her NECK World Collider's word changed - part {} -> {} (layer 56, her group 0x{:04X}, gen {} kept){}",
                         s.id, s.name, j.neckWas, s.neckPartNow, s.group, s.generation,
                         s.neckPartNow == PPBWC::kPartNeck ? " - its OWN part: a rig READ the neck region (WC API v3)"
                                                            : " - back inside the upper body region (wcNeckPart 0)");
        }

        for (auto& sp : g_sets)
            if (!HasBodies(*sp)) RetireRefs(*sp);
        const std::size_t setsWas = g_sets.size();
        g_sets.erase(std::remove_if(g_sets.begin(), g_sets.end(), [](const std::unique_ptr<Set>& s) { return !HasBodies(*s); }), g_sets.end());
        ++g_setsEpoch;
        if (g_sets.size() != setsWas) g_rideLeft[0] = g_rideLeft[1] = true;
        for (auto& b : builds)
            if (!b.ok) {
                auto* a = RE::TESForm::LookupByID<RE::Actor>(b.id);
                WaitOnce(b.id, a, "her World Collider templates could not be made");
            }
        for (auto& s : born) {
            ++g_nBuilt;
            if (auto* a = RE::TESForm::LookupByID<RE::Actor>(s->id)) s->down = DownOf(a);
            g_waitSaid.erase(s->id);
            if (log) {
                const Build* b = nullptr;
                for (auto& x : builds) if (x.id == s->id) b = &x;
                LogGeometry(*s, "MADE", std::string(), b ? &b->prep : nullptr);
            }
            g_sets.push_back(std::move(s));
            ++g_setsEpoch;
        }
        if (masksChanged) PublishPartMasks();

        if (g_hipKey || g_hipCoreTwins) {
            int n = 0;
            for (const auto& sp : g_sets) n += (sp->twin[3] ? 1 : 0) + (sp->twin[4] ? 1 : 0);
            g_hipCoreTwins = n;
        }
        if (g_hipEdge) {
            static constexpr const char* kBitName[6] = { "pelvis row", "waist side pair", "butt rows", "waist front row", "top thigh row", "second thigh row" };
            std::string names;
            for (int bit = 0; bit < 6; ++bit)
                if ((g_hipKey >> bit) & 1u) names += fmt::format("{}{}", names.empty() ? "" : " + ", kBitName[bit]);
            logger::info("WCBODY HIPAB: wcHipTagB 0x{:X} -> 0x{:X} ({}) - {} NPC(s) re-made this frame: the named rows of a rebuilt adult (women and men) stand in a "
                         "template of their OWN beside their bone's (core rows part {}, thigh rows part {} now - 21 / 12 while the tags are off); {} core hip twin(s) "
                         "stand; children and legacy families keep one body per bone",
                         g_hipKeyWas, g_hipKey, names.empty() ? std::string("none: one body per bone, as B69") : names, hipRemade,
                         V7Rule::HipPart(false, RigWorld::TagBOn()), V7Rule::HipPart(true, RigWorld::TagBOn()), g_hipCoreTwins);
        }
        if (g_neckEdge) {
            std::size_t necks = 0;
            for (const auto& sp : g_sets) necks += sp->body[kNeck] ? 1u : 0u;
            if (g_neckOwn)
                logger::info("WCBODY: her NECK World Collider's OWN part is ON - part {}, region 3 `neck` (a rig READ the neck region, wcNeckPart 1): "
                             "{} neck(s) re-tagged / rebuilt {} -> {} this frame, {} NPC(s) carry a neck now; every neck built from now on is born "
                             "with {} (WC API v3)", PPBWC::kPartNeck, neckMoved, PPBWC::kPartUpperBody, PPBWC::kPartNeck, necks, PPBWC::kPartNeck);
            else
                logger::info("WCBODY: her NECK World Collider's own part is OFF (wcNeckPart 0) - {} neck(s) put back on part {} inside the upper "
                             "body region this frame, {} NPC(s) carry a neck now; slot 02 answers region 3 `false` (as a v2 PPB) until the knob is 1 "
                             "again", neckMoved, PPBWC::kPartUpperBody, necks);
        }

        const double sfG0 = sf ? RigWorld::SeatsNowUs() : 0.0;
        GhostPass();
        if (sf) sf->wcGhostUs += RigWorld::SeatsNowUs() - sfG0;

        if (!g_wornPend.empty()) WornSweep(log);

        for (auto& j : jobs) {
            if (j.prep) RetireRefs(*j.prep);
            if (j.fitClone) RetireRefs(*j.fitClone);
        }
        for (auto& b : builds) RetireRefs(b.prep);

        if (now - s_lastCensus >= std::chrono::seconds(10)) {
            s_lastCensus = now;
            static bool s_saidEmpty = false;
            const bool  empty = g_sets.empty() && g_queue.empty();
            std::uint64_t askWc[kRegions], askPrec[kRegions];
            for (int r = 0; r < kRegions; ++r) {
                askWc[r]   = g_askWc[r].exchange(0, std::memory_order_relaxed);
                askPrec[r] = g_askPrec[r].exchange(0, std::memory_order_relaxed);
            }
            if (!empty || !s_saidEmpty) {
                s_saidEmpty = empty;
                std::size_t core = 0, her = 0, down = 0, generic = 0;
                for (const auto& s : g_sets) {
                    core += static_cast<std::size_t>(CoreCaps(s->tgeo));
                    her += static_cast<std::size_t>(HerCaps(s->tgeo));
                    down += s->down ? 1u : 0u;
                    for (const auto& b : s->tgeo.body) generic += b.generic ? 1u : 0u;
                }
                logger::info("WCBODY census: {} NPC(s) carry the CORE World Collider ({} templates in no game world, {} core capsules standing for {} of "
                             "their capsules{}), {} down, {} queued | rig interface {} | filter asks in 10 s, a Havok rig piece (hair 23 / cloth 26) x "
                             "the core World Collider: head {} / upper body {} / torso + hips {} (handed to the rig) vs x an NPC's own ragdoll parts "
                             "those regions stand for: head {} / upper body {} / torso + hips {} (a rig that READ the region IGNORES these - see "
                             "HavokPatcher's HWIG STATS 'her body: part N xM' for what it met) | {} API call(s) | built {}, rebuilt {}, resized {}, "
                             "removed {}, re-filtered {}, offsets re-measured {} | {} template(s) dropped so far (never freed){} | the template pass "
                             "{:.1f} us/frame avg, {:.1f} max{}{}{}",
                             g_sets.size(), g_sets.size() * kBodies + [] { std::size_t n = 0; for (const auto& sp : g_sets) n += sp->body[kNeck] ? 1u : 0u; return n; }(), core, her,
                             generic ? fmt::format("; {} body/bodies on the GENERIC fit", generic) : std::string(), down, g_queue.size(), AskedText(),
                             askWc[0], askWc[1], askWc[2], askPrec[0], askPrec[1], askPrec[2], g_apiCalls.load(std::memory_order_relaxed), g_nBuilt,
                             g_nRebuilt, g_nResized, g_nRemoved, g_nRefiltered, g_nReseated, g_leaked,
                             g_listFellBack ? fmt::format(" | {} list fall-back(s), last: {}", g_listFellBack, g_listFailure) : std::string(),
                             g_driveN ? g_driveUsSum / static_cast<double>(g_driveN) : 0.0, g_driveUsMax, AskText(),

                             (g_earlyOn || g_nEarly) ? fmt::format(" | `building` answered early {} time(s) so far (wcBuildingEarly {})", g_nEarly,
                                                                   g_earlyOn ? 1 : 0)
                                                     : std::string(),

                             NeckCensusText(askWc[PPBWC::kRegionNeck]));
                {

                    std::size_t npcs = 0, tpls = 0, spares = 0;
                    for (const auto& sp : g_sets) {
                        std::size_t n = 0;
                        for (void* b : sp->body) n += b ? 1u : 0u;
                        npcs += n ? 1u : 0u;
                        tpls += n;
                        for (const auto& v : sp->spare) spares += v.size();
                    }
                    std::size_t lone = 0;
                    std::string loneIds;
                    for (const auto& [id, pn] : g_pubNote)
                        if (pn.state == PPBWC::kLegSetReady && pn.tenantBodies == 0 && lone++ < 4) loneIds += fmt::format("{}{:08X}", loneIds.empty() ? "" : " ", id);

                    std::string hip;
                    if (g_hipKey) {
                        std::size_t coreTw = 0, coreWhole = 0, limbTw = 0, limbWhole = 0, twSpares = 0;
                        for (const auto& sp : g_sets) {
                            for (int k = 0; k < kAll; ++k) {
                                coreTw += sp->twin[k] ? 1u : 0u;
                                coreWhole += sp->hipWhole[k] ? 1u : 0u;
                                twSpares += sp->twinSpare[k].size();
                            }
                            if (sp->limbs)
                                for (const auto& lb : sp->limbs->body) {
                                    limbTw += lb.twin ? 1u : 0u;
                                    limbWhole += lb.hipWhole ? 1u : 0u;
                                    twSpares += lb.twinSpare.size();
                                }
                        }
                        hip = fmt::format(" | hip B (wcHipTagB 0x{:X}): {} core twin(s) + {} whole core body(ies) on part {}, {} thigh twin(s) + {} whole thigh(s) on part {}, "
                                          "{} twin spare(s)", g_hipKey, coreTw, coreWhole, V7Rule::HipPart(false, RigWorld::TagBOn()), limbTw, limbWhole,
                                          V7Rule::HipPart(true, RigWorld::TagBOn()), twSpares);
                    }
                    logger::info("WCPCW census: {} NPC(s), {} templates (in no game world) | templates made {} rewritten {} spare {} (re-used {}) dropped {} "
                                 "(never freed) | ready with no tenant body of hers: {} NPC(s){}{}", npcs, tpls, g_tplNew, g_tplRewritten, spares,
                                 g_tplReused, g_tplDropped, lone, lone ? fmt::format(" [{}{}]", loneIds, lone > 4 ? " ..." : "") : std::string(), hip);
                }

                if (g_limbsSeen) LimbCensus();

                if (g_ghostClaimRan || g_ghostMade || g_ghostLive) {
                    std::size_t gnpc = 0;
                    for (const auto& sp : g_sets) gnpc += HasGhosts(*sp) ? 1u : 0u;
                    logger::info("WCGHOST census: wcGhostViz {} | {} debug ghost(s) standing for {} NPC(s) in their cells' game worlds | made {} taken "
                                 "out {} (never freed) | refused {} time(s) (layer 63 not ours) | layer 63 {} | private group {}",
                                 ObjectHold::WcGhostVizOn() ? 1 : 0, g_ghostLive, gnpc, g_ghostMade, g_ghostRemoved, g_ghostRefused,
                                 g_ghostClaimed ? "claimed (never restored)" : "NOT claimed",
                                 g_ghostGroup ? fmt::format("0x{:04X}", g_ghostGroup) : std::string(g_ghostGroupRan ? "NONE (refused)" : "not taken yet"));
                }
                g_driveUsSum = 0.0;
                g_driveUsMax = 0.0;
                g_driveN     = 0;
            }
            WornCensus();
            GrabDiag::WcSkinFitCensus();
        }
    }

}

#include "PpbCheckParts.h"
namespace WcBody {
    int DataKindsOff() {
        int n = 0;
        for (const bool off : g_dataOff) n += off ? 1 : 0;
        return n;
    }
}
