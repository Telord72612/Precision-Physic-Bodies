// HavokButt.cpp - the Havok butt
#include "HavokButt.h"
#include "../SceneGate.h"
#include "ButtModel.h"
#include "../breast/BreastCommon.h"
#include "../breast/Engine.h"
#include "../breast/Softbody.h"
#include "../breast/BreastTuning.h"
#include "../breast/PrivateWorld.h"
#include "../Tuning.h"
#include "../CapFix.h"
#include "../BodyDiskCore.h"
#include "../CapsuleDescriptor.h"
#include "../Interop.h"
#include "../PpbApi.h"
#include "../TouchReaders.h"
#include "../Restraint.h"
#include "../DismemberGuard.h"
#include "../FrameLanes.h"
#include "../WcBody.h"
#include "../TestSeq.h"
#include "../Ini.h"
#include "../RigWorld.h"
#include "../PushStep.h"
#include "../breast/OwnSkin.h"
#include "../breast/MassCapRule.h"
#include "../breast/ShapeMatch.h"
#include "../HandBox.h"
#include "../PerfCut.h"
#include "../shlong/AgeGuard.h"
#include "../breast/SkinMesh.h"

namespace PpbButt {
    namespace {
        namespace E  = PpbBreast::Engine;
        namespace M  = Model;
        namespace SB = PpbBreast::Softbody;
        using M::kShells;
        constexpr float kU2M = E::kSkyrimToHavok;

        constexpr std::uint32_t kLayer     = 56;
        constexpr std::uint32_t kPart      = 14;
        constexpr std::uint32_t kGroupBase = 0xFA00;
        constexpr int           kMaxSlots  = 16;
        constexpr int           kMassBody  = kShells;   // 19
        constexpr int           kAnchorBody = kShells + 1;
        constexpr int           kQualityDebris = 2;
        constexpr int           kInnerBody  = kShells + 2;
        constexpr std::uint32_t GroupOf(int a_slot, int a_cheek, int a_body) {
            return kGroupBase + static_cast<std::uint32_t>(a_slot) * 64u + static_cast<std::uint32_t>(a_cheek) * 32u + static_cast<std::uint32_t>(a_body);
        }
        constexpr std::uint32_t Word(int a_slot, int a_cheek, int a_body) { return kLayer | (kPart << 8) | (GroupOf(a_slot, a_cheek, a_body) << 16); }

#pragma code_seg(push, ".hbutt")
        inline bool IsButtWord(std::uint32_t a_w) {
            if ((a_w & 0x7Fu) != kLayer || ((a_w >> 8) & 0x1Fu) != kPart) return false;
            const std::uint32_t g = a_w >> 16;
            return g >= kGroupBase && g < kGroupBase + static_cast<std::uint32_t>(kMaxSlots) * 64u;
        }
        inline int SlotOfWord(std::uint32_t a_w) { return static_cast<int>(((a_w >> 16) - kGroupBase) >> 6); }

        std::atomic<bool>          g_any{ false };
        std::atomic<bool>          g_slotLive[kMaxSlots]{};
        std::atomic<std::uint32_t> g_slotOwner[kMaxSlots]{};
        std::atomic<std::uint32_t> g_slotArms[kMaxSlots]{};
        std::atomic<bool>          g_seat{ true }, g_ownArms{ true };
        std::atomic<std::uint32_t> g_partWand{ 9 }, g_partHead{ 10 };
        constexpr std::uint32_t    kArmLowDefault = (1u << 6) | (1u << 7) | (1u << 12) | (1u << 13);
        bool                       g_slotUsed[kMaxSlots]{};
        std::atomic<bool>          g_slotHost[kMaxSlots]{};
        std::atomic<std::uint32_t> g_slotCore[kMaxSlots]{};
        std::atomic<std::uint32_t> g_slotInner[kMaxSlots]{};

        int RuleOther(int a_slot, std::uint32_t a_self, std::uint32_t a_other) {

            if (AgeGuard::HerNever(a_other, g_slotOwner[a_slot].load(std::memory_order_relaxed))) return 2;

            const std::uint32_t body = ((a_self >> 16) - kGroupBase) & 31u;
            if (body == static_cast<std::uint32_t>(kMassBody)) {
                const std::uint32_t cheek = (((a_self >> 16) - kGroupBase) >> 5) & 1u;
                if (!((g_slotCore[a_slot].load(std::memory_order_relaxed) >> cheek) & 1u)) return 2;
                if ((a_other & 0x7Fu) != 56u || (a_other & 0x4000u) || !g_slotLive[a_slot].load(std::memory_order_relaxed)) return 2;
                const std::uint32_t part = (a_other >> 8) & 0x1Fu;
                if (part >= 2u && part <= 6u) return 1;
                if (part != 0u && (part == g_partWand.load(std::memory_order_relaxed) || part == g_partHead.load(std::memory_order_relaxed))) return 1;
                return 2;
            }
            if (body == static_cast<std::uint32_t>(kAnchorBody)) return 2;

            if (body == static_cast<std::uint32_t>(kInnerBody)) {
                const std::uint32_t cheek = (((a_self >> 16) - kGroupBase) >> 5) & 1u;
                if (!((g_slotInner[a_slot].load(std::memory_order_relaxed) >> cheek) & 1u)) return 2;
                if ((a_other & 0x7Fu) != 56u || (a_other & 0x4000u) || !g_slotLive[a_slot].load(std::memory_order_relaxed)) return 2;
                const std::uint32_t part = (a_other >> 8) & 0x1Fu;
                if (part >= 2u && part <= 6u) return 1;
                if (part != 0u && (part == g_partWand.load(std::memory_order_relaxed) || part == g_partHead.load(std::memory_order_relaxed))) return 1;
                return 2;
            }
            const std::uint32_t layer = a_other & 0x7Fu;
            if (layer == 40u || layer == 44u) return 2;
            if (a_other & 0x4000u) return 2;
            if (!g_slotLive[a_slot].load(std::memory_order_relaxed)) return 2;
            switch (layer) {
            case 1: case 2: case 3: case 9: case 13: case 14:
                return g_seat.load(std::memory_order_relaxed) ? 1 : 2;
            case 17:
                return (g_seat.load(std::memory_order_relaxed) && (a_other >> 16) == 1u) ? 1 : 2;
            case 4: case 5: case 10: case 19: case 20: case 26: case 28:
                if ((layer == 4u || layer == 5u || layer == 10u) && (a_other & 0x8000u)) return 2;
                return 1;
            case 8: case 32: case 33: {
                const std::uint32_t owner = g_slotOwner[a_slot].load(std::memory_order_relaxed);
                if (owner == 0) return 2;
                const std::uint32_t part = (a_other >> 8) & 0x1Fu;
                if ((a_other >> 16) == owner)
                    return (g_ownArms.load(std::memory_order_relaxed) && ((g_slotArms[a_slot].load(std::memory_order_relaxed) >> part) & 1u)) ? 1 : 2;
                return ((kArmLowDefault >> part) & 1u) ? 1 : 2;
            }
            case 56: {
                const std::uint32_t part = (a_other >> 8) & 0x1Fu;
                if (part >= 2u && part <= 6u) return 1;
                if (part != 0u && (part == g_partWand.load(std::memory_order_relaxed) || part == g_partHead.load(std::memory_order_relaxed))) return 1;
                return 2;
            }
            default:
                return 2;
            }
        }

        inline bool WorldLayer(std::uint32_t a_layer) {
            switch (a_layer) {
            case 1: case 2: case 3: case 4: case 5: case 9: case 10: case 13: case 14: case 17: case 19: case 20: case 26: case 28: return true;
            default: return false;
            }
        }
#pragma code_seg(pop)

        constexpr float kButtRestT[3] = { 0.f, 0.f, 0.f };
        constexpr float kRearRestT[3] = { 0.f, -2.309f, 0.f };
        constexpr float kIdent[9]     = { 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f };

        struct Joint { void* w{ nullptr }; void* a{ nullptr }; void* b{ nullptr }; };

        struct OutBone {
            RE::NiPointer<RE::NiAVObject> node;
            std::string                   name;
            bool                          restOk{ false };
            float                         ownScale{ 1.f };
            float                         liveT[3]{}, liveTurn{ 0.f }, liveS{ 1.f };
            bool                          wrote{ false };
            float                         wT[3]{}, wC0[3]{}, wS{ 1.f };
            int                           other{ 0 };
            float                         moveMaxU{ 0.f }, turnMaxDeg{ 0.f }, sMin{ 1.f }, sMax{ 1.f };
        };
        struct Cheek {
            bool                          built{ false };
            M::Plan                       plan;
            void*                         mass{ nullptr };
            std::array<void*, kShells>    shell{};
            std::vector<Joint>            joints;
            int                           nJoint{ 0 }, nRod{ 0 };
            OutBone                       bone;
            OutBone                       rear;
            bool                          rearOn{ false };
            float                         squash{ 1.f };

            float dispMaxU{ 0.f }, dentMaxU{ 0.f }, squashMin{ 1.f };
            int   reseats{ 0 };
            float lastDispU{ 0.f };

            float axMin[3]{ 0.f, 0.f, 0.f }, axMax[3]{ 0.f, 0.f, 0.f };
            float padDentTopU{ 0.f };
            int   padDentTopRow{ -1 };

            float     fitS[3]{ 1.f, 1.f, 1.f };
            bool      fitOk{ false };
            M::FitOut fit;

            bool                                               own{ false }, ownSoft{ false }, ownWrote{ false };
            RE::NiPointer<RE::NiNode>                          ownAnchor;
            std::array<RE::NiPointer<RE::NiAVObject>, kShells> ownNode{};
            float                                              ownRest[kShells][3]{}, ownShare[kShells]{}, ownPatch[kShells][3]{};
            float                                              ownSlider{ 1.f };
            float                                              ownW[kShells][3]{};
            int                                                ownOther{ 0 }, nLeash{ 0 }, nSoft{ 0 };
            std::string                                        ownWhy;
            float                                              padPatch[3]{};

            float                                              ownDent[3]{}, ownMove[3]{};

            int                                                netRow{ 0 }, netCol{ 0 }, netEdge{ 0 }, netSkip{ 0 };
            float                                              netK{ 0.f }, netEdgeK{ 0.f };

            float sizeU{ 1.f }, sbU{ 0.f }, reachU{ 0.f };
            int   slipFrames{ 0 }, slipDuckRow{ -1 };
            float slipGateMax{ 0.f }, slipEsMaxU{ 0.f }, slipDuckMU{ 0.f }, slipDuckSU{ 0.f };
            float firmMax{ 1.f }, firmAtU{ 0.f };
            float outOuterU{ 0.f }, outTopU{ 0.f }, outRestU{ 0.f };

            bool                     core{ false };
            std::string              coreWhy;
            int                      coreQ{ -128 }, coreN{ 0 };
            float                    coreGapU[3]{}, coreRMin{ 0.f }, coreRMax{ 0.f }, corePairU{ 0.f }, corePinchN{ 0.f };
            void*                    anchor{ nullptr };
            std::array<void*, kShells> rootMal{};
            std::array<float, kShells> rootStr{};
            int                      nRoot{ 0 };
            bool                     box{ false };
            float                    boxLo[3]{}, boxHi[3]{};
            int                      coreFrames{ 0 }, coreTouchFr{ 0 }, coreBothFr{ 0 }, coreTzFr{ 0 }, rootOffFr{ 0 }, rootHeldFr{ 0 };

            bool                       v2{ false }, placed{ false }, inner{ false };
            std::string                v2Why;
            M::Inner                   ip;
            std::array<void*, kShells> innerB{};
            int                        nInnerJ{ 0 }, nInnerRing{ 0 }, innerQ{ -128 }, nRim{ 0 };
            float                      v2DentMax{ 0.f }, budgetU[kShells]{}, outRoomU[kShells]{}, inRoomU[kShells]{}, tanU[kShells]{};
            float                      plGapMin{ 0.f }, plGapMed{ 0.f }, plGapMax{ 0.f }, plOffMax{ 0.f };
            int                        plN{ 0 };

            bool                       ancOk[kShells]{};
            float                      ancM[kShells][3]{}, ancNM[kShells][3]{};
            float                      psB[3]{}, psA[3]{};
            bool                       psOn{ false }, tchOn{ false }, tchSaid{ false };
            float                      tchDepMax{ 0.f };

            float                      nbOwn[kShells]{};
            bool                       shSaid{ false }, nbRefused{ false };

            float                      axA[3]{}, axB[3]{}, innerSink[3]{}, ringLocal{ 0.f }, wcFitU{ 0.f }, wcFitDeg{ 0.f };
            int                        axFrames{ 0 }, axClamped{ 0 }, innerTouchFr{ 0 }, innerTzFr{ 0 };

            bool                                  wcFitOk{ false };
            PpbBreast::ShapeMatch::Rest           wcRest;
            PpbBreast::ShapeMatch::Fit            wcFit;
            float                                 wcRestC[3]{};
            std::vector<std::array<double, 3>>    wcPos, wcVel;

            int                                   nTop{ 0 }, nHip{ 0 };
            float                                 zTop[M::kEdgeMaxPts][3]{}, zHip[M::kEdgeMaxPts][3]{};
            float                                 gTop{ 0.f }, gHip{ 0.f };

            float                                 tethL[kShells]{};
            int                                   nTether{ 0 }, tethAtLFr{ 0 }, tethTopPad{ -1 }, tBoxEdgeFr{ 0 }, wcRideFr{ 0 }, wcTrustFr{ 0 };
            float                                 tBoxU{ 0.f }, tethTopU{ 0.f }, tBoxSide{ 0.f }, tBoxUp{ 0.f }, tBoxOut{ 0.f }, wcRawMaxU{ 0.f };

            float                                 nbOwnS[kShells]{};
            bool                                  clampWas[kShells]{};
            int                                   axFlip{ 0 }, axFlipN[kShells]{}, shRaiseFr{ 0 }, shRestFr{ 0 }, shSnapFr{ 0 };
            float                                 shRestMaxU{ 0.f }, shSnapMaxU{ 0.f };
            bool                                  shTouchWas{ false };

            std::uint64_t                         ctFrame{ 0 };
            bool                                  ctOk{ false }, ctTouch{ false };
            float                                 ctX{ 0.f }, ctY{ 0.f }, ctDx{ 0.f }, ctOwn{ 0.f }, ctMass{ 0.f };

            float                                 cleftPass[kShells]{};
            int                                   cleftN{ 0 };
            bool                                  cleftDone{ false }, cleftSaid{ false };

            float                                 liveC[kShells][3]{}, liveAx[kShells][3]{};
            bool                                  liveOk{ false };
        };
        struct Rig {
            RE::FormID                    id{ 0 };
            std::string                   name;
            int                           slot{ -1 };
            const void*                   root3D{ nullptr };
            RE::NiPointer<RE::NiAVObject> rootHold;
            RE::NiPointer<RE::NiAVObject> comNode;
            bool                          offOk{ false };
            float                         offR[9]{}, offP[3]{};
            int                           home{ 0 };
            std::uint32_t                 hullVer{ 0 };
            RE::NiPointer<RE::bhkWorld>   world;
            void*                         priv{ nullptr };
            float                         org[3]{};
            float                         gW[3]{ 0.f, 0.f, -9.8f };
            Cheek                         ck[2];
            bool                          handed{ false };
            std::vector<std::string>      cbpcNodes;
            bool                          prevOk{ false };
            float                         prevRA[9]{}, prevPA[3]{};
            bool                          needReseat{ true };
            std::uint64_t                 builtFrame{ 0 };
            std::uint32_t                 builtGen{ 0 };
            std::string                   refused;
            std::uint64_t                 retryAt{ 0 };
            int                           buildTries{ 0 };
            double                        driveUsSum{ 0.0 };
            int                           driveN{ 0 }, frozenFrames{ 0 };

            bool                          prevOffOk{ false }, prevLOk{ false };
            float                         prevOffR[9]{}, prevOffP[3]{}, prevLR[9]{}, prevLP[3]{};
            int                           carries{ 0 };
            float                         carryMaxU{ 0.f }, carryMaxDeg{ 0.f };

            bool                          ibInit{ false }, ibOpen{ false }, ibSawDrive{ false };
            std::uint32_t                 ibEpochSeen{ 0 }, ibEndSeen{ 0 };
            int                           ibFrames{ 0 }, ibWindows{ 0 }, ibFramesWin{ 0 };
            float                         ibMaxU{ 0.f }, ibMaxDeg{ 0.f }, ibSumU{ 0.f }, ibMassOpenU{ 0.f }, ibMassMaxU{ 0.f };

            bool                          stInit{ false }, stPending{ false }, prevTROk{ false };
            std::uint32_t                 stEpochSeen{ 0 };
            float                         prevTR[9]{};
            int                           stCarried{ 0 };
            float                         stMaxU{ 0.f }, stMaxDeg{ 0.f };

            std::uint32_t                 fitSeq{ 0 };

            int                           sitFrames{ 0 }, seatPairsMax{ 0 };
            float                         seatDentMaxU{ 0.f }, seatLiftMaxU{ 0.f }, seatSquashMin{ 1.f };

            bool                          rdInit{ false }, rdWas{ false };
            int                           rdLeft{ 0 }, rdCarried{ 0 }, rdEdges{ 0 };
            float                         rdMaxU{ 0.f }, rdMaxDeg{ 0.f };

            std::uint32_t                 edgeSeq{ 0 };
            bool                          edgeOk[2]{};
            M::EdgeOut                    edgeTop[2], edgeHip[2];

            bool                          ownBuilt{ false }, skinWatch{ false };
            const void*                   ownGeo{ nullptr };
            int                           watchV[2]{ -1, -1 };
            float                         watchP[2][3]{};

            int                           deepMode{ 0 };
            std::uint32_t                 deepSeq{ 0 };
            float                         deepEs{ 0.f };
            M::DeepOut                    deepOut;
            float                         edgeDeep[2]{};
            float                         rtDt{ 0.f };

            float                         ctGap{ 0.f };
            std::uint64_t                 ctGapFrame{ 0 };
            std::uint32_t                 ageGen{ AgeGuard::g_genHer.load(std::memory_order_relaxed) };
        };
        std::vector<std::unique_ptr<Rig>> g_rigs;
        std::uint64_t g_frame = 0, g_nextScan = 0;
        std::uint32_t g_gen = 1;
        std::uint64_t g_builds = 0, g_refusals = 0, g_leaked = 0;
        std::string   g_jointDefaults;
        bool          g_onWas = false;

        inline bool Log() { return TestSeq::Running(); }

        float F(float v, float d) { return std::isfinite(v) ? v : d; }
        float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
        bool  ModelOn() { return ObjectHold::HbModelOn(); }
        bool  HomeRigsOn() { return F(ObjectHold::g_tune.hbHomeRigs, 0.f) >= 0.5f; }
        float BoneGain() { const float g = F(ObjectHold::g_tune.hbBoneGain, 1.f); return g >= 0.f ? g : 1.f; }
        float TiltGain() { const float g = F(ObjectHold::g_tune.hbTiltGain, 1.f); return g >= 0.f ? g : 1.f; }
        bool  CarryOn() { return F(ObjectHold::g_tune.hbCarry, 1.f) >= 0.5f; }
        bool  IdleCarryOn() { return F(ObjectHold::g_tune.hbIdleCarry, 1.f) >= 0.5f; }

        float FoldGain() { const float g = F(ObjectHold::g_tune.hbFoldGain, 1.f); return g >= 0.f ? g : BoneGain(); }
        float LatGain() { const float g = F(ObjectHold::g_tune.hbGainLat, 1.5f); return g >= 0.f ? g : BoneGain(); }
        int   PadRule() { return F(ObjectHold::g_tune.hbPadRule, 1.f) >= 0.5f ? 1 : 0; }
        bool  StumbleCarryOn() { return F(ObjectHold::g_tune.hbStumbleCarry, 1.f) >= 0.5f; }
        bool  BlockerFitOn() { return F(ObjectHold::g_tune.hbBlockerFit, 1.f) >= 0.5f; }
        float BlockerRoomU() { return F(ObjectHold::g_tune.hbBlockerRoomU, 1.f); }
        float UnderInU() { return F(ObjectHold::g_tune.hbUnderButtInU, 0.f); }
        int   PadCount() { return static_cast<int>(std::lround(Clamp(F(ObjectHold::g_tune.hbPads, 7.f), 1.f, static_cast<float>(kShells)))); }
        float PadOutU() { return F(ObjectHold::g_tune.hbPadOutU, 0.f); }
        bool  RearOn() { return F(ObjectHold::g_tune.hbRearThigh, 1.f) >= 0.5f; }
        M::Params ReadParams() {
            const auto& t = ObjectHold::g_tune;
            const M::Params d{};
            M::Params p;
            p.massKg    = Clamp(F(t.hbMassKg, d.massKg), 0.1f, 200.f);
            p.coreShare = Clamp(F(t.hbCoreShare, d.coreShare), 0.05f, 0.95f);
            p.hzUp      = (std::max)(0.05f, F(t.hbHzUp, d.hzUp));
            p.hzDn      = (std::max)(0.05f, F(t.hbHzDn, d.hzDn));
            p.hzSide    = (std::max)(0.05f, F(t.hbHzSide, d.hzSide));
            p.hzOut     = (std::max)(0.05f, F(t.hbHzOut, d.hzOut));
            p.hzIn      = (std::max)(0.05f, F(t.hbHzIn, d.hzIn));
            p.zeta      = (std::max)(0.f, F(t.hbZeta, d.zeta));
            p.zeta45    = (std::max)(0.f, F(t.hbZeta45, d.zeta45));
            p.hzRot     = (std::max)(0.05f, F(t.hbHzRot, d.hzRot));
            p.zetaRot   = (std::max)(0.f, F(t.hbZetaRot, d.zetaRot));
            p.cone      = Clamp(F(t.hbCone, d.cone), 0.01f, 3.f);
            p.twist     = Clamp(F(t.hbTwist, d.twist), 0.01f, 1.5f);
            p.tau       = Clamp(F(t.hbTau, d.tau), 0.f, 1.f);
            p.ring      = Clamp(F(t.hbRing, d.ring), 0.f, 1.f);
            p.shapeHz   = (std::max)(0.05f, F(t.hbShapeHz, d.shapeHz));
            p.shapeZeta = (std::max)(0.f, F(t.hbShapeZeta, d.shapeZeta));
            p.shellGrav = Clamp(F(t.hbShellGrav, d.shellGrav), 0.f, 2.f);
            p.friction  = Clamp(F(t.hbFriction, d.friction), 0.f, 2.f);
            p.squash    = (std::max)(0.f, F(t.hbSquash, d.squash));
            p.byE       = F(t.hbSpringByE, 1.f);
            p.hzLat     = F(t.hbHzLat, 0.f);
            p.hzMed     = F(t.hbHzMed, 0.f);
            return p;
        }
        float ReseatU() { return (std::max)(1.f, F(ObjectHold::g_tune.hbReseatU, 20.f)); }

        int   OwnPadCount() { return static_cast<int>(std::lround(Clamp(F(ObjectHold::g_tune.hbOwnPads, 19.f), 1.f, static_cast<float>(kShells)))); }
        bool  OwnSoftOn() { return F(ObjectHold::g_tune.hbOwnSoft, 1.f) >= 0.5f; }
        float OwnTie(int a_cls) {
            const auto& t = ObjectHold::g_tune;
            return Clamp(a_cls == M::kClassSoft ? F(t.hbOwnTieSoft, 0.15f) : (a_cls == M::kClassMed ? F(t.hbOwnTieMed, 0.3f) : F(t.hbOwnTieFirm, 0.6f)), 0.f, 1.f);
        }
        float OwnRoomU(int a_cls) {
            const auto& t = ObjectHold::g_tune;
            return a_cls == M::kClassSoft ? F(t.hbOwnRoomSoftU, 2.5f) : (a_cls == M::kClassMed ? F(t.hbOwnRoomMedU, 1.8f) : F(t.hbOwnRoomFirmU, 0.9f));
        }
        float OwnShapeHz(int a_cls) {
            const auto& t = ObjectHold::g_tune;
            return (std::max)(0.05f, a_cls == M::kClassSoft ? F(t.hbOwnShapeHzSoft, 8.f) : (a_cls == M::kClassMed ? F(t.hbOwnShapeHzMed, 12.f) : F(t.hbOwnShapeHzFirm, 16.f)));
        }
        float OwnG(float a_v) { const float g = F(a_v, 1.f); return g >= 0.f ? g : 1.f; }
        float OwnHold(float a_v, float a_d) { const float h = F(a_v, a_d); return h >= 0.f ? h : a_d; }
        bool  DeepOn() { return F(ObjectHold::g_tune.hbBlockerDeep, 1.f) >= 0.5f; }

        bool  RagdollCarryOn() { return F(ObjectHold::g_tune.hbRagdollCarry, 0.f) >= 0.5f; }
        bool  OwnPadFitOn() { return F(ObjectHold::g_tune.hbOwnPadFit, 0.f) >= 0.5f; }
        float OwnTurn() { return Clamp(F(ObjectHold::g_tune.hbOwnTurn, 1.f), 0.f, 1.f); }

        float OwnNetK() {
            const float v = F(ObjectHold::g_tune.hbOwnNetK, 0.f);
            return v > 0.f ? (std::min)(v, 1.f) : 0.f;
        }
        float OwnNetEdgeK() {
            const float v = F(ObjectHold::g_tune.hbOwnNetEdgeK, 0.f);
            return v > 0.f ? (std::min)(v, 1.f) : OwnNetK();
        }

        float Slip() { const float v = F(ObjectHold::g_tune.hbSlip, 0.f); return v > 0.f ? v : 0.f; }
        float SlipS(float a_v, float a_d) { const float v = F(a_v, a_d); return v > 0.f ? v : 0.f; }
        float FirmU() { const float v = F(ObjectHold::g_tune.hbFirmU, 0.f); return v > 0.f ? v : 0.f; }

        bool  CoreOn() { return F(ObjectHold::g_tune.hbOwnCore, 0.f) >= 0.5f; }
        float CoreGapU() { return F(ObjectHold::g_tune.hbOwnCoreGapU, 0.f); }
        float CoreFingerN() { return M::CoreFingerN(F(ObjectHold::g_tune.hbCoreCapFingerN, 2.f)); }
        float CorePinchK() { const float v = F(ObjectHold::g_tune.hbCoreCapPinch, 0.5f); return v > 0.f ? v : 0.f; }
        float CoreTouchZeta() { const float v = F(ObjectHold::g_tune.hbCoreTouchZeta, 2.f); return v > 0.f ? v : 0.f; }
        bool  CoreRootOn() { return F(ObjectHold::g_tune.hbCoreRoot, 0.f) >= 0.5f; }
        float CoreRootTie() { return PpbBreast::MassModel::TieWant(F(ObjectHold::g_tune.hbCoreRootTie, 0.3f)); }
        bool  CoreBoxOn() { return F(ObjectHold::g_tune.hbCoreBox, 0.f) >= 0.5f; }

        bool  V2On() { return F(ObjectHold::g_tune.hbLayoutV2, 0.f) >= 0.5f; }
        bool  V2PlaceOn() { return F(ObjectHold::g_tune.hbOwnPlace, 1.f) >= 0.5f; }
        bool  V2InnerOn() { return F(ObjectHold::g_tune.hbInner, 1.f) >= 0.5f; }
        int   V2Axial() { const float v = F(ObjectHold::g_tune.hbOwnAxial, 2.f); return v >= 2.5f ? 3 : (v >= 1.5f ? 2 : (v >= 0.5f ? 1 : 0)); }
        float PlaceSkinU() { return F(ObjectHold::g_tune.hbPlaceSkinU, -1.f); }
        float NeighbourShareK() { const float v = F(ObjectHold::g_tune.hbNeighbourShare, 0.f); return v > 0.f ? v : 0.f; }
        bool  SkinComposedOn() { return F(ObjectHold::g_tune.hbSkinComposed, 0.f) >= 0.5f; }
        bool  OwnRebuildOn() { return F(ObjectHold::g_tune.hbOwnRebuild, 0.f) >= 0.5f; }

        int   DeepSolveMode() { const float v = F(ObjectHold::g_tune.hbDeepSolve, 0.f); return v >= 1.5f ? 2 : (v >= 0.5f ? 1 : 0); }
        bool  ShareSignedOn() { return F(ObjectHold::g_tune.hbShareSigned, 0.f) >= 0.5f; }
        bool  RestTraceOn() { return F(ObjectHold::g_tune.hbRestTrace, 0.f) >= 0.5f; }
        bool  ShareTouchOnlyOn() { return F(ObjectHold::g_tune.hbShareTouchOnly, 0.f) >= 0.5f; }

        float CleftHold() { return OwnHold(ObjectHold::g_tune.hbOwnCleftHold, 1.f); }
        bool  CleftPairOn() { return F(ObjectHold::g_tune.hbCleftPair, 0.f) >= 0.5f; }
        bool  CleftTraceOn() { return F(ObjectHold::g_tune.hbCleftTrace, 0.f) >= 0.5f; }

        float CleftOpenK() { const float v = F(ObjectHold::g_tune.hbCleftOpen, 0.f); return v > 0.f ? v : 0.f; }

        bool  SpinTraceOn() { return F(ObjectHold::g_tune.hbSpinTrace, 0.f) >= 0.5f; }
        float ShellSpinDamp() { const float v = F(ObjectHold::g_tune.hbShellSpinDamp, 0.f); return v > 0.f ? v : 0.f; }
        float SpinDampHz() { const float v = F(ObjectHold::g_tune.hbSpinDampHz, 0.f); return v > 0.f ? v : 0.f; }

        bool  PadCleft(const M::Plan& a_pl, int a_i) { const char* b = M::PadBand(a_pl, a_i); return b && b[0] && b[1] == '1' && b[2] == 0; }
        constexpr float kSkinSigU = 0.75f;
        constexpr float kPatch0U = 0.75f, kPatch1U = 2.25f;
        float V2TanU() { const float v = F(ObjectHold::g_tune.hbOwnLeashTanU, 0.2f); return v > 0.f ? v : M::kLeashTanU; }
        float V2LockRad() { const float v = F(ObjectHold::g_tune.hbOwnLockRad, 0.f); return v > 0.f ? v : 0.f; }
        float V2RimHold() { const float v = F(ObjectHold::g_tune.hbOwnRimHold, 0.3f); return v >= 0.f ? v : 0.3f; }
        float InnerMassShare() { return F(ObjectHold::g_tune.hbInnerMassShare, 0.7f); }
        float InnerShare() { return F(ObjectHold::g_tune.hbInnerShare, 0.15f); }
        float InnerTie(int a_cls) {
            const auto& t = ObjectHold::g_tune;
            return Clamp(a_cls == M::kClassSoft ? F(t.hbInnerTieSoft, 0.08f) : (a_cls == M::kClassMed ? F(t.hbInnerTieMed, 0.12f) : F(t.hbInnerTieFirm, 0.25f)), 0.f, 1.f);
        }
        float InnerRoomU(int a_cls) {
            const auto& t = ObjectHold::g_tune;
            return a_cls == M::kClassSoft ? F(t.hbInnerRoomSoftU, 2.5f) : (a_cls == M::kClassMed ? F(t.hbInnerRoomMedU, 2.f) : F(t.hbInnerRoomFirmU, 1.f));
        }
        float InnerTanU() { const float v = F(ObjectHold::g_tune.hbInnerTanU, 0.2f); return v > 0.f ? v : 0.2f; }
        float InnerHz(int a_cls) {
            const auto& t = ObjectHold::g_tune;
            return (std::max)(0.05f, a_cls == M::kClassSoft ? F(t.hbInnerHzSoft, 6.f) : (a_cls == M::kClassMed ? F(t.hbInnerHzMed, 8.f) : F(t.hbInnerHzFirm, 12.f)));
        }
        float InnerZeta() { return (std::max)(0.f, F(ObjectHold::g_tune.hbInnerZeta, 1.f)); }
        float InnerRingK() { const float v = F(ObjectHold::g_tune.hbInnerRingK, 0.6f); return v > 0.f ? (std::min)(v, 1.f) : 0.f; }
        float InnerGapMul() { const float v = F(ObjectHold::g_tune.hbInnerGapMul, 1.f); return v >= 0.f ? v : 1.f; }
        bool  InnerCapsOn() { return F(ObjectHold::g_tune.hbInnerCaps, 1.f) >= 0.5f; }
        bool  EdgeOn() { return F(ObjectHold::g_tune.hbBlockerEdge, 1.f) >= 0.5f; }
        bool  GradOn() { return F(ObjectHold::g_tune.hbGradient, 1.f) >= 0.5f; }
        float DentLoU() { return F(ObjectHold::g_tune.hbDentMaxU, 1.f); }
        float DentHiU() { return F(ObjectHold::g_tune.hbDentMaxHiU, 1.5f); }
        float DentTopS() { return F(ObjectHold::g_tune.hbDentTopS, 0.15f); }
        float DentOuterS() { const float v = F(ObjectHold::g_tune.hbDentOuterS, 0.4f); return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }
        bool  WcFitOn() { return F(ObjectHold::g_tune.hbWcFit, 1.f) >= 0.5f; }

        bool  TetherOn() { return F(ObjectHold::g_tune.hbTether, 0.f) >= 0.5f; }
        float TetherU() { const float v = F(ObjectHold::g_tune.hbTetherU, 1.25f); return v > 0.f ? v : 0.f; }
        float TetherLoS() { return Clamp(F(ObjectHold::g_tune.hbTetherLoS, 0.5f), 0.f, 1.f); }
        float TetherCheekU() { const float v = F(ObjectHold::g_tune.hbTetherCheekU, 2.f); return v > 0.f ? v : 0.f; }
        bool  WcFitTurnFromMass() { return F(ObjectHold::g_tune.hbWcFitTurn, 1.f) < 0.5f; }
        float WcFitTrustU() { const float v = F(ObjectHold::g_tune.hbWcFitTrustU, 0.f); return v > 0.f ? v : 0.f; }

        constexpr static int kOwnBits = 15 + 21 + 4 + 1 + 1 + 1;
        std::array<std::uint32_t, kOwnBits> OwnRebuildBits() {
            const auto& t = ObjectHold::g_tune;
            const bool  core = CoreOn();
            const bool  v2   = V2On();
            const bool  teth = v2 && TetherOn();
            const float v[kOwnBits] = { t.hbOwnPads, t.hbOwnSoft, t.hbOwnTieSoft, t.hbOwnTieMed, t.hbOwnTieFirm, t.hbOwnRoomSoftU, t.hbOwnRoomMedU, t.hbOwnRoomFirmU,
                                        t.hbOwnPadFit, t.hbOwnNetK, t.hbOwnNetEdgeK, core ? 1.f : 0.f, core ? CoreGapU() : 0.f, (core && CoreRootOn()) ? 1.f : 0.f,
                                        (core && CoreBoxOn()) ? 1.f : 0.f,
                                        v2 ? 1.f : 0.f, v2 ? t.hbOwnPlace : 0.f, v2 ? t.hbInner : 0.f, v2 ? t.hbOwnLeashTanU : 0.f, v2 ? t.hbOwnLockRad : 0.f,
                                        v2 ? t.hbInnerMassShare : 0.f, v2 ? t.hbInnerShare : 0.f, v2 ? t.hbInnerTieSoft : 0.f, v2 ? t.hbInnerTieMed : 0.f,
                                        v2 ? t.hbInnerTieFirm : 0.f, v2 ? t.hbInnerRoomSoftU : 0.f, v2 ? t.hbInnerRoomMedU : 0.f, v2 ? t.hbInnerRoomFirmU : 0.f,
                                        v2 ? t.hbInnerTanU : 0.f, v2 ? t.hbInnerRingK : 0.f, v2 ? t.hbInnerGapMul : 0.f, v2 ? t.hbGradient : 0.f, v2 ? t.hbDentMaxU : 0.f,
                                        v2 ? t.hbDentMaxHiU : 0.f, v2 ? t.hbDentTopS : 0.f, v2 ? t.hbDentOuterS : 0.f,
                                        teth ? 1.f : 0.f, teth ? t.hbTetherU : 0.f, teth ? t.hbTetherLoS : 0.f, teth ? t.hbTetherCheekU : 0.f,
                                        v2 ? PlaceSkinU() : -1.f, (v2 && SkinComposedOn()) ? 1.f : 0.f, v2 ? ShellSpinDamp() : 0.f };
            std::array<std::uint32_t, kOwnBits> b{};
            for (int i = 0; i < kOwnBits; ++i) std::memcpy(&b[i], &v[i], sizeof(float));
            return b;
        }

        std::array<std::uint32_t, 13> RebuildBits() {
            const auto& t = ObjectHold::g_tune;
            const float v[13] = { t.hbMassKg, t.hbCoreShare, t.hbCone, t.hbTwist, t.hbTau, t.hbRing, t.hbShellGrav, t.hbFriction, t.hbPing,
                                  t.hbPads, t.hbPadOutU, t.hbRearThigh, t.hbPadRule };
            std::array<std::uint32_t, 13> b{};
            for (int i = 0; i < 13; ++i) std::memcpy(&b[i], &v[i], sizeof(float));
            return b;
        }

        struct Kv { const char* k; float v; };
        constexpr Kv kMedium[] = { { "hbModel", 1.f }, { "hbMassKg", 14.f }, { "hbCoreShare", 0.8f }, { "hbHzUp", 2.5f }, { "hbHzDn", 6.5f }, { "hbHzSide", 3.5f },
                                   { "hbHzOut", 7.f }, { "hbHzIn", 10.f }, { "hbZeta", 0.5f }, { "hbZeta45", 0.6f }, { "hbHzRot", 10.f }, { "hbZetaRot", 0.4f },
                                   { "hbCone", 0.2f }, { "hbTwist", 0.17f }, { "hbTau", 0.8f }, { "hbRing", 0.2f }, { "hbShapeHz", 12.f }, { "hbShapeZeta", 0.7f },
                                   { "hbShellGrav", 0.1f }, { "hbFriction", 0.5f }, { "hbSeat", 1.f }, { "hbSquash", 0.3f }, { "hbReseatU", 20.f },
                                   { "hbOwnArms", 1.f },
                                   { "hbHomeRigs", 1.f },

                                   { "hbBoneGain", 4.f }, { "hbPads", 7.f }, { "hbPadOutU", 0.f }, { "hbRearThigh", 1.f },
                                   { "hbTiltGain", 1.f }, { "hbSpringByE", 1.f }, { "hbCarry", 1.f }, { "hbHzLat", 3.f }, { "hbHzMed", 8.f }, { "hbIdleCarry", 1.f },
                                   { "hbBlockerPullU", 0.2f },

                                   { "hbFoldGain", 1.f }, { "hbGainLat", 1.5f }, { "hbPadRule", 1.f }, { "hbStumbleCarry", 1.f }, { "hbBlockerFit", 1.f },
                                   { "hbBlockerRoomU", 1.f },

                                   { "hbUnderButtInU", 2.6f } };

        constexpr Kv kMediumOwn[] = { { "hbOwnPads", 19.f }, { "hbOwnSoft", 1.f }, { "hbOwnTieSoft", 0.34f }, { "hbOwnTieMed", 0.45f }, { "hbOwnTieFirm", 0.6f },
                                      { "hbOwnRoomSoftU", 1.2f }, { "hbOwnRoomMedU", 0.9f }, { "hbOwnRoomFirmU", 0.5f }, { "hbOwnShapeHzSoft", 8.f },
                                      { "hbOwnShapeHzMed", 12.f }, { "hbOwnShapeHzFirm", 16.f }, { "hbOwnGain", 1.f }, { "hbOwnGainLat", 1.f }, { "hbOwnTilt", 1.f },
                                      { "hbOwnHipHold", 0.4f }, { "hbOwnTopHold", 0.6f }, { "hbBlockerDeep", 1.f }, { "hbBlockerDeepMidU", 1.2f },
                                      { "hbBlockerDeepLowU", 2.f } };
        __declspec(noinline) void FeatureWatch() {
            static bool s_set = false, s_on = false;
            const bool  on = Ini::FeatureHavokButt();
            if (s_set && on == s_on) return;
            const bool first = !s_set;
            s_set = true;
            s_on  = on;

            int         ok = 0, bad = 0, kept = 0;
            std::string keptList;
            const auto  put = [&](const char* a_k, float a_v) {
                bool fk = false;
                if (!ObjectHold::TunePresetWrite(a_k, a_v, &fk)) { ++bad; return; }
                if (fk) {
                    ++kept;
                    keptList += fmt::format("{}{}", keptList.empty() ? "" : ", ", a_k);
                } else
                    ++ok;
            };
            if (on) {
                for (const auto& kv : kMedium) put(kv.k, kv.v);
                if (PpbBreast::OwnSkin::ButtOn())
                    for (const auto& kv : kMediumOwn) put(kv.k, kv.v);
            } else
                put("hbModel", 0.f);
            if (first || Log())
                logger::info("HBUTT MODEL: PPB_Options.ini bHavokButt {} {} - {} ({} key(s) written{}{})", on ? 1 : 0, first ? "at its first read" : "CHANGED",
                             on ? "the MEDIUM Havok butt (hbModel 1 + his medium preset)" : "hbModel 0: no Havok butt", ok,
                             bad ? fmt::format(", {} NOT written (unknown / snapshotted)", bad) : std::string(),
                             kept ? fmt::format(", {} KEPT at HIS PPB_tuning.txt line (B79: his file wins over the preset): {}", kept, keptList) : std::string());
        }

        struct FitPub { bool ok[2]{}; float x[2]{}; };
        std::mutex                                g_fitMx;
        std::unordered_map<std::uint32_t, FitPub> g_fitPub;
        bool PublishFit(std::uint32_t a_id, const FitPub& a_pub, float a_es) {
            bool moved = false;
            std::lock_guard lk(g_fitMx);
            auto [it, fresh] = g_fitPub.try_emplace(a_id, a_pub);
            if (fresh) return a_pub.ok[0] || a_pub.ok[1];
            for (int s = 0; s < 2; ++s)
                moved = moved || it->second.ok[s] != a_pub.ok[s] || (a_pub.ok[s] && !(std::fabs(it->second.x[s] - a_pub.x[s]) * a_es <= 0.01f));
            it->second = a_pub;
            return moved;
        }
        void WithdrawFit(std::uint32_t a_id) {
            bool had = false;
            {
                std::lock_guard lk(g_fitMx);
                const auto it = g_fitPub.find(a_id);
                if (it != g_fitPub.end()) {
                    had = it->second.ok[0] || it->second.ok[1];
                    g_fitPub.erase(it);
                }
            }
            if (had) GrabDiag::ForceReDress(a_id);
        }

        std::mutex                               g_underMx;
        std::unordered_map<std::uint32_t, float> g_underPub;
        bool PublishUnder(std::uint32_t a_id, bool a_on, float a_u) {
            std::lock_guard lk(g_underMx);
            const auto it = g_underPub.find(a_id);
            if (!a_on) {
                if (it == g_underPub.end()) return false;
                g_underPub.erase(it);
                return true;
            }
            if (it != g_underPub.end() && std::memcmp(&it->second, &a_u, sizeof a_u) == 0) return false;
            g_underPub[a_id] = a_u;
            return true;
        }
        bool UnderOn(std::uint32_t a_id) {
            std::lock_guard lk(g_underMx);
            return g_underPub.find(a_id) != g_underPub.end();
        }
        void WithdrawUnder(std::uint32_t a_id) {
            if (PublishUnder(a_id, false, 0.f)) GrabDiag::ForceReDress(a_id);
        }

        std::mutex                                              g_deepMx;
        std::unordered_map<std::uint32_t, std::array<float, 2>> g_deepPub;
        bool PublishDeep(std::uint32_t a_id, bool a_on, float a_mid, float a_low) {
            std::lock_guard lk(g_deepMx);
            const auto it = g_deepPub.find(a_id);
            if (!a_on) {
                if (it == g_deepPub.end()) return false;
                g_deepPub.erase(it);
                return true;
            }
            const std::array<float, 2> v{ a_mid, a_low };
            if (it != g_deepPub.end() && std::memcmp(it->second.data(), v.data(), sizeof(float) * 2) == 0) return false;
            g_deepPub[a_id] = v;
            return true;
        }
        void WithdrawDeep(std::uint32_t a_id) {
            if (PublishDeep(a_id, false, 0.f, 0.f)) GrabDiag::ForceReDress(a_id);
        }

        std::mutex                                              g_edgeMx;
        std::unordered_map<std::uint32_t, std::array<float, 4>> g_edgePub;
        bool PublishEdge(std::uint32_t a_id, bool a_on, const std::array<float, 4>& a_v) {
            std::lock_guard lk(g_edgeMx);
            const auto it = g_edgePub.find(a_id);
            if (!a_on) {
                if (it == g_edgePub.end()) return false;
                g_edgePub.erase(it);
                return true;
            }
            if (it != g_edgePub.end() && std::memcmp(it->second.data(), a_v.data(), sizeof(float) * 4) == 0) return false;
            g_edgePub[a_id] = a_v;
            return true;
        }
        void WithdrawEdge(std::uint32_t a_id) {
            if (PublishEdge(a_id, false, {})) GrabDiag::ForceReDress(a_id);
        }

        Rig* FindRig(RE::FormID a_id) {
            for (auto& r : g_rigs) if (r->id == a_id) return r.get();
            return nullptr;
        }
        int AllocSlot() {
            for (int i = 0; i < kMaxSlots; ++i)
                if (!g_slotUsed[i]) { g_slotUsed[i] = true; return i; }
            return -1;
        }
        std::uint32_t WordOfBody(void* a_hk) {
            auto* rb = static_cast<RE::hkpRigidBody*>(a_hk);
            return rb ? rb->collidable.broadPhaseHandle.collisionFilterInfo.filter : 0u;
        }
        void PlayerPos(float a_out[3]) {
            a_out[0] = a_out[1] = a_out[2] = 0.f;
            if (auto* pl = RE::PlayerCharacter::GetSingleton()) {
                const auto p = pl->GetPosition();
                a_out[0] = p.x; a_out[1] = p.y; a_out[2] = p.z;
                if (PerfCut::FarStop()) {
                    a_out[2] += 120.f;
                    auto* vr = pl->GetVRNodeData();
                    if (auto* hmd = vr ? vr->UprightHmdNode.get() : nullptr) {
                        a_out[0] = hmd->world.translate.x; a_out[1] = hmd->world.translate.y; a_out[2] = hmd->world.translate.z;
                    }
                }
            }
        }
        float RangeU(bool a_hasRig) {
            const auto& bt = PpbBreast::Tuning::Get();
            return (std::max)(bt.lodHalfU, bt.lodFullU) * PerfCut::FarK(a_hasRig);
        }
        float DistTo(RE::Actor* a, const float a_me[3]) {
            const auto p = a->GetPosition();
            const float d[3] = { p.x - a_me[0], p.y - a_me[1], p.z - a_me[2] };
            return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        }

        const CapsuleDescriptor::PartDesc* ButtPartOf(RE::Actor* a) {
            auto* npc = a ? a->GetActorBase() : nullptr;
            if (!npc || !npc->IsFemale()) return nullptr;
            if (PpbApi::IsExcludedActor(a) || PpbApi::IsChildActor(a) || !Restraint::Covers(a) || GrabDiag::IsWerewolfActor(a) || DismemberGuard::IsExcluded(a))
                return nullptr;
            bool unknown = false;
            if (!CapsuleDescriptor::NewFamilyOf(a, &unknown) || unknown) return nullptr;
            const auto* pd = CapsuleDescriptor::BodyPartOf(a, CapsuleDescriptor::BodyPart::Butt);
            return (pd && pd->count == 4 * kShells && pd->caps) ? pd : nullptr;
        }

        bool AnchorPose(const Rig& r, float a_R[9], float a_P[3], float a_offR[9], float a_offP[3], bool& a_offOk) {
            a_offOk = false;
            if (const auto* p = WcBody::PoseOf(r.id, 4)) {
                std::memcpy(a_R, p->R, sizeof(p->R));
                for (int k = 0; k < 3; ++k) a_P[k] = p->P[k] / kU2M;
                a_offOk = WcBody::PoseOffsetOf(r.id, 4, a_offR, a_offP);
            } else if (r.comNode && r.offOk) {
                WcBody::OffsetTarget(r.comNode.get(), r.offR, r.offP, a_R, a_P);
                std::memcpy(a_offR, r.offR, sizeof(r.offR));
                std::memcpy(a_offP, r.offP, sizeof(r.offP));
                a_offOk = true;
            } else
                return false;
            bool ok = M::Finite3(a_P);
            for (int k = 0; k < 9; ++k) ok = ok && std::isfinite(a_R[k]);
            return ok;
        }
        bool AnchorPose(const Rig& r, float a_R[9], float a_P[3]) {
            float oR[9], oP[3];
            bool  oOk = false;
            return AnchorPose(r, a_R, a_P, oR, oP, oOk);
        }

        bool PadKeep(const Rig& r, Cheek& c, int i, const float a_uC[3], const float a_ax[3]) {
            if (!r.comNode) return false;
            const RE::NiTransform& W = r.comNode->world;
            if (!std::isfinite(W.scale) || !(W.scale > 0.01f)) return false;
            const float d[3] = { a_uC[0] - W.translate.x, a_uC[1] - W.translate.y, a_uC[2] - W.translate.z };
            for (int k = 0; k < 3; ++k) {
                c.liveC[i][k]  = (W.rotate.entry[0][k] * d[0] + W.rotate.entry[1][k] * d[1] + W.rotate.entry[2][k] * d[2]) / W.scale;
                c.liveAx[i][k] = W.rotate.entry[0][k] * a_ax[0] + W.rotate.entry[1][k] * a_ax[1] + W.rotate.entry[2][k] * a_ax[2];
            }
            return M::Finite3(c.liveC[i]) && M::Finite3(c.liveAx[i]);
        }
        void PadsAtRest(const Rig& r, Cheek& c, const float RA[9], const float PA[3]) {
            bool ok = c.plan.nPad > 0;
            for (int i = 0; ok && i < c.plan.nPad && i < kShells; ++i) {
                float o[3], ax[3];
                M::MulV(RA, c.plan.sC[i], o);
                M::MulV(RA, c.plan.sAx[i], ax);
                for (int k = 0; k < 3; ++k) o[k] += PA[k];
                ok = PadKeep(r, c, i, o, ax);
            }
            c.liveOk = ok;
        }

        void IbClose(Rig& r, const char* a_why) {
            if (!r.ibOpen) return;
            r.ibOpen = false;
            if (Log())
                logger::info("HBUTT IDLECARRY {:08X} '{}' CLOSE ({}): {} frame(s) carried, her pose on her root moved <= {:.2f} u / {:.1f} deg in one frame ({:.2f} u in "
                             "all) | mass off its rest at open {:.2f} / max inside {:.2f} / at close R {:.2f} L {:.2f} u | test-only",
                             r.id, r.name, a_why ? a_why : "?", r.ibFrames, r.ibMaxU, r.ibMaxDeg, r.ibSumU, r.ibMassOpenU, r.ibMassMaxU, r.ck[0].lastDispU,
                             r.ck[1].lastDispU);
        }
        void IbUpdate(Rig& r, RE::Actor* a) {
            const std::uint32_t ep = PushStep::IdleBreakEpoch(r.id), endEp = PushStep::IdleBreakEndEpoch(r.id);
            if (!r.ibInit) {
                r.ibInit      = true;
                r.ibEpochSeen = ep;
                r.ibEndSeen   = endEp;
                return;
            }
            if (ep != r.ibEpochSeen) {
                if (r.ibOpen) IbClose(r, "another idle break of hers - opened again");
                r.ibEpochSeen = ep;
                r.ibEndSeen   = endEp;
                r.ibOpen      = true;
                r.ibSawDrive  = false;
                r.ibFrames    = 0;
                r.ibMaxU = r.ibMaxDeg = r.ibSumU = 0.f;
                r.ibMassOpenU = (std::max)(r.ck[0].lastDispU, r.ck[1].lastDispU);
                r.ibMassMaxU  = r.ibMassOpenU;
                ++r.ibWindows;
                if (Log())
                    logger::info("HBUTT IDLECARRY {:08X} '{}' OPEN: her graph took PPB's idle break (epoch {}) - her butt moves with her pose on her root until a state "
                                 "ends it (hbIdleCarry 1) | mass off its rest R {:.2f} / L {:.2f} u | test-only",
                                 r.id, r.name, ep, r.ck[0].lastDispU, r.ck[1].lastDispU);
                return;
            }
            if (!r.ibOpen) return;
            const char* why     = nullptr;
            const bool  driving = PushStep::IsDrivingActor(r.id);
            if (driving) r.ibSawDrive = true;
            else if (r.ibSawDrive) why = "her walk stopped";
            if (!why && endEp != r.ibEndSeen) why = "the push ended with no walk";
            if (!why && a) {
                static const RE::BSFixedString kAnimDrivenVar("bAnimationDriven");
                bool animD = false;
                if (a->GetGraphVariableBool(kAnimDrivenVar, animD) && animD) why = "her graph owns her again";
            }
            if (!why && a && !driving && a->IsMoving()) why = "she walks on her own";
            if (!why && a) {
                auto* st = a->AsActorState();
                if (a->IsInRagdollState() || (st && st->GetKnockState() != RE::KNOCK_STATE_ENUM::kNormal)) why = "she is down";
            }
            if (!why && !a) why = "she is gone";
            if (why) IbClose(r, why);
        }

        void IbOpenStumble(Rig& r, std::uint32_t a_epoch) {
            if (r.ibOpen) IbClose(r, "PPB's stumble - opened again");
            r.ibOpen     = true;
            r.ibSawDrive = false;
            r.ibFrames   = 0;
            r.ibMaxU = r.ibMaxDeg = r.ibSumU = 0.f;
            r.ibMassOpenU = (std::max)(r.ck[0].lastDispU, r.ck[1].lastDispU);
            r.ibMassMaxU  = r.ibMassOpenU;
            ++r.ibWindows;
            if (Log())
                logger::info("HBUTT IDLECARRY {:08X} '{}' OPEN: PPB's stumble turned her heading (stumble epoch {}) - her butt moves with her pose on her root until a "
                             "state ends it (hbIdleCarry 1) | mass off its rest R {:.2f} / L {:.2f} u | test-only",
                             r.id, r.name, a_epoch, r.ck[0].lastDispU, r.ck[1].lastDispU);
        }

        void ToHome(const Rig& r, const float a_u[3], float a_m[3]) {
            for (int k = 0; k < 3; ++k) a_m[k] = a_u[k] * kU2M - (r.home >= 2 ? r.org[k] : 0.f);
        }
        void FromHome(const Rig& r, const float a_m[3], float a_u[3]) {
            for (int k = 0; k < 3; ++k) a_u[k] = (a_m[k] + (r.home >= 2 ? r.org[k] : 0.f)) / kU2M;
        }

        float OutlineAt(const void* a_ctx, const float a_p[3]) {
            const auto* h = static_cast<const BodyDiskCore::ButtHull*>(a_ctx);
            if (!h) return std::nanf("");
            float b[3];
            BodyDiskCore::RingToBind(BodyDiskCore::kRingRt[3], a_p, b);
            const int k = static_cast<int>(std::nearbyint((b[2] - BodyDiskCore::kButtZ0) / BodyDiskCore::kButtSlab));
            if (k < 0 || k >= BodyDiskCore::kButtNSlab || h->eCount[k] <= 0) return std::nanf("");
            float m = -1e30f;
            for (int e = h->eFirst[k], e1 = h->eFirst[k] + h->eCount[k]; e < e1; ++e)
                m = (std::max)(m, h->ex[static_cast<std::size_t>(e)] * b[0] + h->ey[static_cast<std::size_t>(e)] * b[1] - h->eoff[static_cast<std::size_t>(e)]);
            return m;
        }

        struct CbpcJob {
            RE::FormID       actorId{ 0 };
            bool             stop{ true };
            std::string      node;
            std::uint64_t    sentFrame{ 0 };
            std::atomic<int> state{ 0 };
        };
        std::vector<std::shared_ptr<CbpcJob>> g_jobs;
        class CbpcCallback final : public RE::BSScript::IStackCallbackFunctor {
        public:
            explicit CbpcCallback(std::shared_ptr<CbpcJob> a_j) : _j(std::move(a_j)) {}
            void operator()(RE::BSScript::Variable) override { _j->state.store(2, std::memory_order_release); }
            void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}
        private:
            std::shared_ptr<CbpcJob> _j;
        };
        bool CbpcInstalled() {
            static int s_known = -1;
            if (s_known >= 0) return s_known == 1;
            auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
            if (!vm) return false;
            RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> ti;
            s_known = (vm->GetScriptObjectType1(RE::BSFixedString("CBPCPluginScript"), ti) && ti) ? 1 : 0;
            return s_known == 1;
        }
        void QueueCbpc(RE::FormID a_id, const std::string& a_node, bool a_stop) {
            auto j     = std::make_shared<CbpcJob>();
            j->actorId = a_id;
            j->stop    = a_stop;
            j->node    = a_node;
            g_jobs.push_back(std::move(j));
        }
        void PumpJobs() {
            if (g_jobs.empty()) return;
            auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
            std::unordered_set<RE::FormID> busy;
            for (auto it = g_jobs.begin(); it != g_jobs.end();) {
                auto& j = **it;
                if (busy.count(j.actorId)) { ++it; continue; }
                const int st   = j.state.load(std::memory_order_acquire);
                bool      done = false;
                if (st == 0) {
                    auto* actor = RE::TESForm::LookupByID<RE::Actor>(j.actorId);
                    if (!actor || !vm || !CbpcInstalled()) done = true;
                    else {
                        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb(new CbpcCallback(*it));
                        j.state.store(1, std::memory_order_release);
                        j.sentFrame = g_frame;
                        auto* args  = RE::MakeFunctionArguments(static_cast<RE::Actor*>(actor), RE::BSFixedString(j.node.c_str()));
                        if (!vm->DispatchStaticCall("CBPCPluginScript", j.stop ? "StopPhysics" : "StartPhysics", args, cb)) done = true;
                    }
                } else if (st == 2) {
                    if (Log()) logger::info("HBUTT CBPC {:08X}: {}('{}') done", j.actorId, j.stop ? "StopPhysics" : "StartPhysics", j.node);
                    done = true;
                } else if (st == 1 && g_frame - j.sentFrame > 900)
                    done = true;
                if (done) it = g_jobs.erase(it);
                else { busy.insert(j.actorId); ++it; }
            }
        }

        void WriteBoneRest(OutBone& b, const float a_restT[3]) {
            if (!b.node || !b.restOk || !b.wrote) return;
            b.node->local.translate = RE::NiPoint3(a_restT[0], a_restT[1], a_restT[2]);
            E::NiFromRot(kIdent, b.node->local.rotate);
            b.node->local.scale = b.ownScale;
            RE::NiUpdateData ud{};
            b.node->UpdateDownwardPass(ud, 0);
            b.wrote = false;
        }

        void WriteOwnRest(Cheek& c) {
            if (!c.ownWrote || !c.ownAnchor) return;
            for (int row = 0; row < kShells; ++row) {
                auto& n = c.ownNode[row];
                if (!n) continue;
                E::NiFromRot(kIdent, n->local.rotate);
                n->local.translate = RE::NiPoint3(c.ownRest[row][0], c.ownRest[row][1], c.ownRest[row][2]);
                n->local.scale     = 1.f;
            }
            E::NiFromRot(kIdent, c.ownAnchor->local.rotate);
            c.ownAnchor->local.translate = RE::NiPoint3(0.f, 0.f, 0.f);
            c.ownAnchor->local.scale     = 1.f;
            RE::NiUpdateData ud{};
            c.ownAnchor->UpdateDownwardPass(ud, 0);
            c.ownWrote = false;
        }
        void WriteRest(Cheek& c) {
            WriteBoneRest(c.bone, kButtRestT);
            WriteBoneRest(c.rear, kRearRestT);
            WriteOwnRest(c);
            c.squash = 1.f;
        }

        void CheckOther(OutBone& b) {
            if (!b.node || !b.wrote) return;
            const auto& l = b.node->local;
            if (std::abs(l.translate.x - b.wT[0]) + std::abs(l.translate.y - b.wT[1]) + std::abs(l.translate.z - b.wT[2]) > 0.01f ||
                std::abs(l.rotate.entry[0][0] - b.wC0[0]) + std::abs(l.rotate.entry[1][0] - b.wC0[1]) + std::abs(l.rotate.entry[2][0] - b.wC0[2]) > 0.002f)
                ++b.other;
            if (std::abs(l.scale - b.wS) > 1e-5f && l.scale > 0.f && std::isfinite(l.scale)) b.ownScale = l.scale;
        }

        void PutBone(OutBone& b, const float a_R[9], const float a_T[3], float a_S, const float a_restT[3]) {
            E::NiFromRot(a_R, b.node->local.rotate);
            b.node->local.translate = RE::NiPoint3(a_T[0], a_T[1], a_T[2]);
            b.node->local.scale     = a_S;
            RE::NiUpdateData ud{};
            b.node->UpdateDownwardPass(ud, 0);
            b.wrote = true;
            for (int k = 0; k < 3; ++k) b.wT[k] = a_T[k];
            b.wC0[0] = b.node->local.rotate.entry[0][0];
            b.wC0[1] = b.node->local.rotate.entry[1][0];
            b.wC0[2] = b.node->local.rotate.entry[2][0];
            b.wS     = a_S;
            const float d[3] = { a_T[0] - a_restT[0], a_T[1] - a_restT[1], a_T[2] - a_restT[2] };
            b.moveMaxU   = (std::max)(b.moveMaxU, M::Len(d));
            b.turnMaxDeg = (std::max)(b.turnMaxDeg, M::AngleDeg(a_R));
            const float sr = b.ownScale > 0.f ? a_S / b.ownScale : 1.f;
            b.sMin = (std::min)(b.sMin, sr);
            b.sMax = (std::max)(b.sMax, sr);
        }

        void TakeBone(OutBone& b, RE::NiAVObject* a_node, const char* a_name) {
            if (b.node.get() != a_node) { b.node.reset(a_node); b.restOk = false; }
            b.name = a_name;
            if (!a_node) return;
            const auto& l = a_node->local;
            b.liveT[0] = l.translate.x;
            b.liveT[1] = l.translate.y;
            b.liveT[2] = l.translate.z;
            float R[9];
            E::RotFromNi(l.rotate, R);
            b.liveTurn = M::AngleDeg(R);
            b.liveS    = l.scale;
            if (!b.restOk) { b.ownScale = (l.scale > 0.f && std::isfinite(l.scale)) ? l.scale : 1.f; b.restOk = true; }
            b.wrote = false;
        }

        void BodiesOut(Rig& r, bool a_touch) {
            int n = 0;
            for (auto& c : r.ck) {
                if (!c.built && !c.mass) continue;
                n += (c.mass ? 1 : 0) + (c.anchor ? 1 : 0);
                for (void* b : c.shell) n += b ? 1 : 0;
                for (void* b : c.innerB) n += b ? 1 : 0;
            }
            if (r.slot >= 0) g_slotCore[r.slot].store(0, std::memory_order_release);
            if (r.slot >= 0) g_slotInner[r.slot].store(0, std::memory_order_release);
            if (r.home >= 2 && r.priv) {
                const bool ok = a_touch && !PpbBreast::PrivateWorld::Faulted(r.priv);
                if (ok) {
                    PpbBreast::PrivateWorld::JoinAll();
                    for (auto& c : r.ck) {
                        for (void* b : c.innerB) if (b) E::RemoveBodyFromHkpWorld(b, r.priv);
                        for (void* b : c.shell) if (b) E::RemoveBodyFromHkpWorld(b, r.priv);
                        if (c.anchor) E::RemoveBodyFromHkpWorld(c.anchor, r.priv);
                        if (c.mass) E::RemoveBodyFromHkpWorld(c.mass, r.priv);
                    }
                }
            } else if (r.home == 1 && r.world && a_touch) {
                E::WorldWriteLock lock(r.world.get());
                for (auto& c : r.ck) {
                    for (auto& j : c.joints) if (j.w) E::DestroyJointLocked(j.w, j.a, j.b);
                    for (void* b : c.innerB) if (b) E::RemoveBodyLocked(b, r.world.get());
                    for (void* b : c.shell) if (b) E::RemoveBodyLocked(b, r.world.get());
                    if (c.anchor) E::RemoveBodyLocked(c.anchor, r.world.get());
                    if (c.mass) E::RemoveBodyLocked(c.mass, r.world.get());
                }
            }
            g_leaked += static_cast<std::uint64_t>(n);
            for (auto& c : r.ck) {
                c.built = false;
                c.liveOk = false;
                c.innerB.fill(nullptr);
                c.inner = c.v2 = c.placed = false;
                c.wcFitOk = false;
                c.mass  = nullptr;
                c.shell.fill(nullptr);
                c.joints.clear();
                c.nJoint = c.nRod = 0;
                c.core   = false;
                c.anchor = nullptr;
                c.rootMal.fill(nullptr);
                c.nRoot  = 0;
                c.box    = false;
            }
        }
        void SlotOff(Rig& r) {
            if (r.slot < 0) return;
            g_slotLive[r.slot].store(false, std::memory_order_release);
            g_slotOwner[r.slot].store(0, std::memory_order_relaxed);
            g_slotArms[r.slot].store(0, std::memory_order_relaxed);
            g_slotHost[r.slot].store(false, std::memory_order_relaxed);
            g_slotCore[r.slot].store(0, std::memory_order_relaxed);
            g_slotInner[r.slot].store(0, std::memory_order_relaxed);
            g_slotUsed[r.slot] = false;
            r.slot = -1;
        }
        void GiveBack(Rig& r) {
            for (auto& c : r.ck) WriteRest(c);
            for (const auto& n : r.cbpcNodes) QueueCbpc(r.id, n, false);
            r.cbpcNodes.clear();
            r.handed = false;
            for (auto& c : r.ck) {
                c.bone.restOk = false;
                c.rear.restOk = false;
            }
        }
        void Teardown(Rig& r, bool a_touch, bool a_keepHandOver, const char* a_why) {
            const bool was = r.home != 0;
            BodiesOut(r, a_touch);
            WcBody::ButtRideIn off{};
            WcBody::ButtRide(r.id, off);
            for (auto& c : r.ck) WriteRest(c);
            if (!a_keepHandOver && r.handed) GiveBack(r);
            SlotOff(r);
            if (was && Log())
                logger::info("HBUTT DOWN {:08X} '{}': {}{}", r.id, r.name, a_why ? a_why : "?", a_keepHandOver ? " (rebuilt at once; CBPC stays off)" : "");
            r.home   = 0;
            r.priv   = nullptr;
            r.world.reset();
            r.prevOk = false;
            r.needReseat = true;
            IbClose(r, "a teardown / rebuild / load");
            r.ibInit    = false;
            r.prevOffOk = false;
            r.prevLOk   = false;
            r.stInit    = false;
            r.stPending = false;
            r.prevTROk  = false;
            r.rdInit    = false;
            r.rdLeft    = 0;
        }
        void RetireRig(Rig& r) {
            WithdrawFit(r.id);
            WithdrawUnder(r.id);
            WithdrawDeep(r.id);
            WithdrawEdge(r.id);
            if (!FrameLanes::HeldListOn()) return;
            FrameLanes::HeldTree t;
            t.root = std::move(r.rootHold);
            t.Take(r.comNode);
            for (auto& c : r.ck) {
                t.Take(c.bone.node);
                t.Take(c.rear.node);
                t.Take(c.ownAnchor);
                for (auto& n : c.ownNode) t.Take(n);
            }
            FrameLanes::DeferRelease(std::move(t));
        }

        inline bool CanTouch(const Rig& r, bool a_rigHost) { return !(r.home >= 2 && !a_rigHost); }

        bool RigsHomeNow(std::uint32_t a_id, void** a_world) {
            if (!HomeRigsOn()) return false;
            void* w = nullptr;
            float o[3]{};
            bool  st = false;
            if (!RigWorld::ButtRigHomeOf(a_id, &w, o, &st) || !w || PpbBreast::PrivateWorld::Faulted(w)) return false;
            if (a_world) *a_world = w;
            return true;
        }
        std::string RowsOf(const M::Plan& a_pl) {
            std::string t;
            for (int i = 0; i < a_pl.nPad; ++i) t += fmt::format("{}{}", i ? "," : "", a_pl.row[i]);
            return t;
        }
        std::string HomeText(const Rig& r) {
            if (r.home == 2) return fmt::format("her breast's PCW (origin {:.2f} {:.2f} {:.2f} m)", r.org[0], r.org[1], r.org[2]);
            if (r.home == 3) return fmt::format("her RIGS' PCW (origin {:.2f} {:.2f} {:.2f} m; hbHomeRigs 1)", r.org[0], r.org[1], r.org[2]);
            return r.home == 1 ? std::string("her GAME world") : std::string("none");
        }

        void CoreUnpublish() {
            if (!PpbBreast::MassCap::g_tabButt.load(std::memory_order_relaxed)) return;
            PpbBreast::MassCap::g_tabButt.store(nullptr, std::memory_order_release);
            PpbBreast::MassCap::g_curButt = -1;
            for (int bb = PpbBreast::MassCap::kButtBase; bb < PpbBreast::MassCap::kMaxMass; ++bb) {
                PpbBreast::MassCap::g_touchNow[bb].store(0, std::memory_order_relaxed);
                PpbBreast::MassCap::g_touchPrev[bb].store(0, std::memory_order_relaxed);
            }
        }
        void ReleaseAll(const char* a_why, bool a_rigHost) {
            for (auto& r : g_rigs) {
                Teardown(*r, CanTouch(*r, a_rigHost), false, a_why);
                RetireRig(*r);
            }
            g_rigs.clear();
            g_any.store(false, std::memory_order_relaxed);
            CoreUnpublish();
        }

        std::string CoreText(const Cheek& c) {
            if (!c.core) return fmt::format(" | core: NOT built ({})", c.coreWhy.empty() ? std::string("?") : c.coreWhy);
            const float g1 = CoreGapU();
            return fmt::format(" | core (hbOwnCore 1, STIFF = the stiff breast's): the mass carries his {} inner capsules as ONE list ({}), r {:.2f} .. {:.2f} u, paired within "
                               "{:.2f} u, friction 0, no TOI (quality DEBRIS: read back {}), meets his hands only | caps in her PCW: fingertip {:.1f} N / pinch {:.2f} (~{:.0f} N) per "
                               "point | touch zeta {:.1f}{}{}",
                               c.coreN, g1 > 0.f ? fmt::format("one gap {:.2f} u x her size", g1)
                                                 : fmt::format("gap per class s / m / f {:.2f} / {:.2f} / {:.2f} u", c.coreGapU[0], c.coreGapU[1], c.coreGapU[2]),
                               c.coreRMin, c.coreRMax, c.corePairU, c.coreQ, CoreFingerN(), CorePinchK(), c.corePinchN, CoreTouchZeta(),
                               c.nRoot ? fmt::format(" | TEST root ties: {} edge shells x {:.2f} to her keyframed anchor (let go while his hand is near / the mass touched)", c.nRoot,
                                                     CoreRootTie())
                                       : std::string(),
                               c.box ? fmt::format(" | TEST box: side {:.2f} / up {:.2f} / down {:.2f} / out {:.2f} / in {:.2f} u (the stiff breast's pectoral box x Sb)", c.boxHi[0] / kU2M,
                                                   c.boxHi[1] / kU2M, -c.boxLo[1] / kU2M, c.boxHi[2] / kU2M, -c.boxLo[2] / kU2M)
                                     : std::string());
        }

        std::string OwnBuildText(const Cheek& c, bool a_ownSkin, float a_size) {
            if (!a_ownSkin) return std::string();
            if (!c.built) return std::string();
            if (!c.own) return fmt::format(" | own skin: NOT on this cheek - {} (today's cheek; its PPB_Bt* bones are the follow writer's)", c.ownWhy);
            int         ncls[3]{}, res = 0;
            std::string rows;
            for (int i = 0; i < c.plan.nPad; ++i) {
                ++ncls[M::PadClass(c.plan, i)];
                rows += fmt::format("{}{}", i ? "," : "", c.plan.row[i]);
            }
            for (const auto& n : c.ownNode) res += n ? 1 : 0;
            const auto& t = ObjectHold::g_tune;
            return fmt::format(" | own skin: {} shells of his 19 (rows {}; hbOwnPads {}) each driving its own PPB_Bt bone, classes soft/med/firm {}/{}/{}, deep joints {} ({} soft; "
                               "ties {:.2f}/{:.2f}/{:.2f}), leashes {} (in {:.2f}/{:.2f}/{:.2f} u x her size {:.3f}, out {:.1f}, tangents {:.1f} u), PPB_Bt resolved {}/19 | anchor "
                               "scale {:.3f} (her NPC Butt {:.3f}) | pad <-> patch at rest: soft {:.2f} / med {:.2f} / firm {:.2f} u | deep pull Mid {:.2f} Low {:.2f} u (hbBlockerDeep {:.0f}; "
                               "both cheeks soft)",
                               c.plan.nPad, rows, OwnPadCount(), ncls[0], ncls[1], ncls[2], c.ownSoft ? "SOFT" : "HARD (hbOwnSoft 0)", c.nSoft, OwnTie(0), OwnTie(1), OwnTie(2),
                               c.nLeash, OwnRoomU(0), OwnRoomU(1), OwnRoomU(2), a_size, M::kLeashOutU, M::kLeashTanU, res, c.ownSlider, c.bone.ownScale, c.padPatch[0],
                               c.padPatch[1], c.padPatch[2], F(t.hbBlockerDeepMidU, 1.2f), F(t.hbBlockerDeepLowU, 2.f), F(t.hbBlockerDeep, 1.f)) +

                   (c.netK > 0.f ? fmt::format(" | THE NET (hbOwnNetK {:.2f}): {} rods = {} row + {} column (his grid), {} across a class border at {:.2f}{} - the nearest-3 "
                                               "ring rods not built",
                                               c.netK, c.nRod, c.netRow, c.netCol, c.netEdge, c.netEdgeK,
                                               c.netSkip ? fmt::format(", {} row rod(s) SKIPPED (a missing shell)", c.netSkip) : std::string())
                                 : fmt::format(" | ring rods: {} nearest-3 (hbRing; hbOwnNetK 0 = no net)", c.nRod)) +

                   fmt::format(" | slip: her cheek depth Sb {:.2f} u, the hand gate looks {:.2f} u round her mass's rest (hbSlip {:.2f}; her breast's PCW only)", c.sbU,
                               c.reachU + 2.f, Slip()) +

                   (CoreOn() ? CoreText(c) : std::string());
        }

        void OwnRoomLog(const Rig& r, int s) {
            const Cheek& c = r.ck[s];
            if (!c.own || !c.built) return;
            GrabDiag::ButtBlockerPreView pv;
            if (!GrabDiag::ButtBlockerPre(r.id, pv) || !pv.ok[s][0] || !pv.ok[s][1] || !pv.ok[s][2]) {
                logger::info("HBUTT ROOM {:08X} '{}' {}: her blockers are not recorded yet (CapFix's next dress) | test-only", r.id, r.name, s ? "LEFT" : "RIGHT");
                return;
            }
            float dy[3] = { 0.f, 0.f, 0.f };
            for (int q = 1; q < 3; ++q) {
                float v = 0.f;
                if (BlockerDeepOf(r.id, q, &v) && std::isfinite(v)) dy[q] = v * pv.es;
            }
            M::Cap blk[3];
            for (int q = 0; q < 3; ++q) {
                std::memcpy(blk[q].a, pv.a[s][q], sizeof blk[q].a);
                std::memcpy(blk[q].b, pv.b[s][q], sizeof blk[q].b);
                blk[q].a[1] += dy[q];
                blk[q].b[1] += dy[q];
                blk[q].r = pv.r[s][q];
            }
            std::string t;
            const bool  rbOn = c.v2 && DeepSolveMode() > 0;
            std::string tb;
            float       vb[kShells]{};
            int         nb = 0;
            for (int i = 0; i < c.plan.nPad; ++i) {
                float tip[3], in[3];
                for (int k = 0; k < 3; ++k) {
                    tip[k] = c.plan.sC[i][k] + c.plan.sAx[i][k] * (c.plan.sHl[i] + c.plan.sR[i]);
                    in[k]  = -c.plan.sAx[i][k];
                }
                double best = 1e300;
                for (const auto& cap : blk) {
                    double t0, t1;
                    if (M::SweepSphere(tip, in, 0.f, cap, t0, t1) && t1 >= 0.0) best = (std::min)(best, (std::max)(0.0, t0));
                }
                t += fmt::format("{}{} {}", i ? ", " : "", M::PadBand(c.plan, i), best < 1e299 ? fmt::format("{:.2f}", best) : std::string("-"));
                if (rbOn && best < 1e299) {
                    const float x = static_cast<float>(best) - c.budgetU[i];
                    tb += fmt::format("{}{} {:+.2f}", tb.empty() ? "" : ", ", M::PadBand(c.plan, i), x);
                    if (nb < kShells) vb[nb++] = x;
                }
            }
            logger::info("HBUTT ROOM {:08X} '{}' {}: from her skin tip of each own-skin shell straight in to her first blocker (the deep pull Mid {:.2f} / Low {:.2f} u at her "
                         "size): {} | test-only",
                         r.id, r.name, s ? "LEFT" : "RIGHT", dy[1], dy[2], t);
            if (rbOn && nb > 0) {
                std::sort(vb, vb + nb);
                logger::info("HBUTT ROOM {:08X} '{}' {}: room - budget per shell (u; + = his hand can go that far past the shell's max dent before a blocker stops it): {} | "
                             "median {:+.2f}, largest {:+.2f} | test-only",
                             r.id, r.name, s ? "LEFT" : "RIGHT", tb, 0.5f * (vb[(nb - 1) / 2] + vb[nb / 2]), vb[nb - 1]);
            }
        }

        struct V2Build {
            bool        on{ false }, placed{ false }, inner{ false };
            std::string why;
            M::Inner    ip;
            float       dentMax{ 0.f }, budget[kShells]{}, outRoom[kShells]{}, inRoom[kShells]{}, tan[kShells]{};
            int         nRim{ 0 }, nPl{ 0 };
            float       gapMin{ 0.f }, gapMed{ 0.f }, gapMax{ 0.f }, offMax{ 0.f };
            int         nTop{ 0 }, nHip{ 0 };
            bool        ancOk[kShells]{}, psOn{ false };
            float       ancM[kShells][3]{}, ancNM[kShells][3]{}, psB[3]{}, psA[3]{};
            float       zTop[M::kEdgeMaxPts][3]{}, zHip[M::kEdgeMaxPts][3]{}, gTop{ 0.f }, gHip{ 0.f };
        };

        void AncToCom(const RE::NiTransform& a_aw, const float RA[9], const float PA[3], const float a_p[3], bool a_dir, float a_out[3]) {
            float AR[9], pw[3], dw[3];
            E::RotFromNi(a_aw.rotate, AR);
            M::MulV(AR, a_p, pw);
            if (a_dir) {
                M::MulVT(RA, pw, a_out);
                return;
            }
            dw[0] = a_aw.translate.x + a_aw.scale * pw[0] - PA[0];
            dw[1] = a_aw.translate.y + a_aw.scale * pw[1] - PA[1];
            dw[2] = a_aw.translate.z + a_aw.scale * pw[2] - PA[2];
            M::MulVT(RA, dw, a_out);
        }
        bool V2Plan(const PpbBreast::OwnSkin::ButtSide& v, RE::NiNode* a_anc, const float RA[9], const float PA[3], M::Plan& pl, float a_size, const M::Params& p,
                    bool a_breastPcw, V2Build& o, std::string& a_why) {
            o    = V2Build{};
            o.on = true;
            if (!a_anc) { a_why = "THE HAVOK BUTT v2: no PPB_Bt anchor"; return false; }
            const RE::NiTransform& aw = a_anc->world;

            if (v.v5 && !V2PlaceOn()) { a_why = "her skin is on map v5 (his refit): its bones need hbOwnPlace 1 (the skin-carried placement)"; return false; }
            if (V2PlaceOn() && !v.v5) o.why += " | hbOwnPlace 1 needs map v5 (sbButtMapV 5): BuildPlan's place (today's rows)";
            if (V2PlaceOn() && v.v5) {
                float           dp[kShells][3], sp[kShells][3], rr[kShells];
                M::RowMeta      meta[kShells];
                std::vector<float> gaps;
                float           hpK[kShells][3], hnK[kShells][3];
                std::vector<float> psB, psA;
                const float     psU = PlaceSkinU();
                for (int i = 0; i < kShells; ++i) {
                    if (!v.ancOk[i]) { a_why = fmt::format("THE SKIN-CARRIED PLACEMENT: row {} ({}) has no anchor on her mesh", i, v.band[i]); return false; }
                    float hp[3], hn[3];
                    AncToCom(aw, RA, PA, v.anc[i], false, hp);
                    AncToCom(aw, RA, PA, v.ancN[i], true, hn);
                    if (!M::PlaceCarried(hp, hn, v.refN[i], a_size, v.capD[i], v.capS[i], v.capR[i], dp[i], sp[i], rr[i])) {
                        a_why = fmt::format("THE SKIN-CARRIED PLACEMENT: row {} ({}) could not be carried onto her (a normal opposite / not a number)", i, v.band[i]);
                        return false;
                    }
                    for (int k = 0; k < 3; ++k) { hpK[i][k] = hp[k]; hnK[i][k] = hn[k]; }
                    if (psU >= -0.5f) {
                        float hb = 0.f, ha = 0.f;
                        if (M::PlaceOnSkin(dp[i], sp[i], rr[i], hp, hn, psU, &hb, &ha)) { psB.push_back(hb); psA.push_back(ha); }
                    }
                    meta[i].cls  = v.cls[i];
                    meta[i].hip  = v.hip[i];
                    meta[i].top  = v.top[i];
                    meta[i].rim  = v.rim[i];
                    meta[i].grad = M::GradOf(v.skin[i]);
                    std::memcpy(meta[i].band, v.band[i], 4);

                    float ax[3], tip[3], d[3];
                    M::Sub(sp[i], dp[i], ax);
                    const float L = M::Len(ax);
                    const float nl = M::Len(hn);
                    for (int k = 0; k < 3; ++k) tip[k] = sp[i][k] + (L > 0.f ? ax[k] / L : 0.f) * rr[i];
                    M::Sub(tip, hp, d);
                    gaps.push_back(nl > 0.f ? M::Dot(d, hn) / nl : 0.f);
                    o.offMax = (std::max)(o.offMax, std::sqrt((std::max)(0.f, M::Dot(d, d) - (nl > 0.f ? (M::Dot(d, hn) / nl) * (M::Dot(d, hn) / nl) : 0.f))));
                }
                M::Plan tmp;
                if (!M::PlanCarried(pl, kShells, dp, sp, rr, meta, p, tmp)) {
                    a_why = fmt::format("THE SKIN-CARRIED PLACEMENT refused ({})", tmp.why ? tmp.why : "?");
                    return false;
                }
                pl       = tmp;
                o.placed = true;
                for (int i = 0; i < kShells; ++i) {
                    o.ancOk[i] = true;
                    const float nl = M::Len(hnK[i]);
                    for (int k = 0; k < 3; ++k) { o.ancM[i][k] = hpK[i][k] - pl.c[k]; o.ancNM[i][k] = nl > 0.f ? hnK[i][k] / nl : 0.f; }
                }
                if (!psB.empty()) {
                    std::sort(psB.begin(), psB.end());
                    std::sort(psA.begin(), psA.end());
                    o.psOn   = true;
                    o.psB[0] = psB.front(); o.psB[1] = psB[psB.size() / 2]; o.psB[2] = psB.back();
                    o.psA[0] = psA.front(); o.psA[1] = psA[psA.size() / 2]; o.psA[2] = psA.back();
                }
                o.nPl    = static_cast<int>(gaps.size());
                std::sort(gaps.begin(), gaps.end());
                o.gapMin = gaps.front();
                o.gapMax = gaps.back();
                o.gapMed = gaps[gaps.size() / 2];
            }
            for (int i = 0; i < pl.nPad; ++i)
                if (!pl.meta) pl.grad[i] = (pl.row[i] >= 0 && pl.row[i] < kShells) ? M::GradOf(v.skin[pl.row[i]]) : 0.f;

            const bool innerAsk = V2InnerOn() && a_breastPcw;
            if (V2InnerOn() && !a_breastPcw) o.why += " | hbInner 1: her home is not her breast's PCW (the caps run only there) - no inner layer, the axial write on the mass";
            if (GradOn()) o.dentMax = M::DentMaxU(a_size, DentLoU(), DentHiU());
            const auto rooms = [&](bool a_split) -> bool {
                o.nRim = 0;
                for (int i = 0; i < pl.nPad; ++i) {
                    const bool rim = M::PadRim(pl, i);
                    o.tan[i]       = rim ? M::kLeashTanU : V2TanU();
                    o.nRim += rim ? 1 : 0;
                    const int cls = M::PadClass(pl, i);
                    if (GradOn()) {
                        o.budget[i]  = M::DentBudgetU(pl.grad[i], o.dentMax, DentTopS());
                        o.outRoom[i] = a_split ? o.budget[i] * DentOuterS() : o.budget[i];
                        o.inRoom[i]  = a_split ? o.budget[i] - o.outRoom[i] : 0.f;
                    } else {
                        o.outRoom[i] = OwnRoomU(cls) * a_size;
                        o.inRoom[i]  = a_split ? InnerRoomU(cls) * a_size : 0.f;
                        o.budget[i]  = o.outRoom[i] + o.inRoom[i];
                    }
                    if (!std::isfinite(o.outRoom[i]) || !std::isfinite(o.inRoom[i]) || o.outRoom[i] < 0.f || o.inRoom[i] < 0.f) return false;
                }
                return true;
            };
            if (!rooms(innerAsk)) { a_why = "THE HAVOK BUTT v2: a dent budget is not a number"; return false; }

            int capLoad = kShells + 24;
            for (const auto& rr : g_rigs) {
                bool capped = false;
                for (const auto& cc : rr->ck) {
                    if (cc.built && cc.inner) { capLoad += cc.plan.nPad; capped = true; }
                    if (cc.built && cc.core) { capLoad += 1; capped = true; }
                }
                capLoad += capped ? 24 : 0;
            }
            if (innerAsk && capLoad > PpbBreast::MassCap::kMaxEntries) {
                o.why += fmt::format(" | THE INNER LAYER: the butt's cap table would hold {} entries (at most {}) - no inner layer, the axial write on the mass", capLoad,
                                     PpbBreast::MassCap::kMaxEntries);
                if (!rooms(false)) { a_why = "THE HAVOK BUTT v2: a dent budget is not a number"; return false; }
            } else if (innerAsk) {
                float gap[kShells]{};
                for (int i = 0; i < pl.nPad; ++i) gap[i] = o.outRoom[i] * InnerGapMul();
                int        pa[M::kMaxNet > M::kMaxRings ? M::kMaxNet : M::kMaxRings]{}, pb[M::kMaxNet > M::kMaxRings ? M::kMaxNet : M::kMaxRings]{};
                int        np = 0;
                M::Net     net;
                const bool useNet = OwnNetK() > 0.f && M::NetPlan(pl, net);
                if (useNet)
                    for (int q = 0; q < net.n; ++q) { pa[np] = net.a[q]; pb[np] = net.b[q]; ++np; }
                else if (p.ring > 0.f)
                    for (int q = 0; q < pl.nRing; ++q) { pa[np] = pl.ringA[q]; pb[np] = pl.ringB[q]; ++np; }
                if (!M::InnerPlan(pl, gap, M::kInnerRU * a_size, p.massKg, InnerMassShare(), InnerShare(), pa, pb, np, o.ip)) {
                    o.why += fmt::format(" | THE INNER LAYER could not be planned ({}) - the axial write on the mass", o.ip.why ? o.ip.why : "?");
                    if (!rooms(false)) { a_why = "THE HAVOK BUTT v2: a dent budget is not a number"; return false; }
                } else
                    o.inner = true;
            }

            if (v.v5) {
                float gs = 0.f;
                for (int q = 0; q < v.nTop && q < M::kEdgeMaxPts; ++q) { AncToCom(aw, RA, PA, v.zTop[q], false, o.zTop[o.nTop++]); gs += M::GradOf(v.zTopRef[q]); }
                o.gTop = o.nTop ? gs / static_cast<float>(o.nTop) : 0.f;
                gs     = 0.f;
                for (int q = 0; q < v.nHip && q < M::kEdgeMaxPts; ++q) { AncToCom(aw, RA, PA, v.zHip[q], false, o.zHip[o.nHip++]); gs += M::GradOf(v.zHipRef[q]); }
                o.gHip = o.nHip ? gs / static_cast<float>(o.nHip) : 0.f;
            }
            return true;
        }

        void V2BuildLog(const Rig& r, int s) {
            const Cheek& c  = r.ck[s];
            const char*  sd = s ? "LEFT" : "RIGHT";
            if (c.placed)
                logger::info("HBUTT PLACE {:08X} '{}' {}: his refit (map v5) CARRIED onto HER skin - {} of {} shells on her own anchor point (her normal, her size {:.3f}) | his "
                             "capsule's outermost point vs her skin along her normal: min {:+.2f} / median {:+.2f} / max {:+.2f} u (+ = pokes out: his sculpt's stick-out) | off "
                             "her anchor sideways max {:.2f} u{} | test-only",
                             r.id, r.name, sd, c.plN, c.plan.nPad, c.sizeU, c.plGapMin, c.plGapMed, c.plGapMax, c.plOffMax, c.inner ? " | the inner layer rides the same anchors (InnerPlan)" : "");
            if (c.placed && c.psOn)
                logger::info("HBUTT PLACE {:08X} '{}' {}: ON HER SKIN (hbPlaceSkinU {:.2f}) - each shell moved along its axis (or her normal) so its OUTERMOST point along her "
                             "normal stands {:.2f} u out of her skin: before min {:+.2f} / median {:+.2f} / max {:+.2f} u -> after {:+.2f} / {:+.2f} / {:+.2f} u (the inner layer "
                             "planned behind the moved shells) | test-only",
                             r.id, r.name, sd, PlaceSkinU(), PlaceSkinU(), c.psB[0], c.psB[1], c.psB[2], c.psA[0], c.psA[1], c.psA[2]);
            {
                float bMin = 1e9f, bMax = 0.f, gMin = 1e9f, gMax = -1e9f;
                std::string rows;
                for (int i = 0; i < c.plan.nPad; ++i) {
                    bMin = (std::min)(bMin, c.budgetU[i]);
                    bMax = (std::max)(bMax, c.budgetU[i]);
                    gMin = (std::min)(gMin, c.plan.grad[i]);
                    gMax = (std::max)(gMax, c.plan.grad[i]);
                    rows += fmt::format("{}{} g {:.2f}: {:.2f} ({:.2f}+{:.2f})", i ? ", " : "", M::PadBand(c.plan, i), c.plan.grad[i], c.budgetU[i], c.outRoomU[i], c.inRoomU[i]);
                }
                logger::info("HBUTT DENT {:08X} '{}' {}: {} | per shell (g: budget (outer + inner) u): {} | tangents {:.2f} u, {} rim-side row(s) at {:.2f} | test-only", r.id, r.name, sd,
                             GradOn() ? fmt::format("HIS GRADIENT (hbGradient 1): his max dent {:.2f} u (hbDentMaxU {:.2f} x her size {:.3f}, within {:.2f} .. {:.2f}), the top / outer "
                                                    "edge {:.0f} % of it (hbDentTopS), the outer leash {:.0f} % (hbDentOuterS) - budgets {:.2f} .. {:.2f} u over g {:.2f} .. {:.2f}",
                                                    c.v2DentMax, DentLoU(), c.sizeU, DentLoU(), DentHiU(), 100.f * DentTopS(), 100.f * DentOuterS(), bMin, bMax, gMin, gMax)
                                      : std::string("the CLASS rooms (hbGradient 0: hbOwnRoom*U / hbInnerRoom*U x her size)"),
                             rows, V2TanU(), c.nRim, M::kLeashTanU);
            }
            if (c.inner) {
                float iMin = 1e9f, iMax = 0.f, gMin = 1e9f, gMax = 0.f;
                for (int i = 0; i < c.plan.nPad; ++i) {
                    iMin = (std::min)(iMin, c.inRoomU[i]);
                    iMax = (std::max)(iMax, c.inRoomU[i]);
                    gMin = (std::min)(gMin, c.ip.gapU[i]);
                    gMax = (std::max)(gMax, c.ip.gapU[i]);
                }
                logger::info("HBUTT INNER BUILD {:08X} '{}' {}: THE INNER LAYER - {} inner shells ({:.3f} kg each, r {:.2f} u), each behind its outer by {:.2f} .. {:.2f} u (x "
                             "hbInnerGapMul {:.2f}), ties s/m/f {:.2f}/{:.2f}/{:.2f}, in-travel {:.2f} .. {:.2f} u, tangents {:.2f} u | {} joints + leashes, {} ring rods (hbInnerRingK "
                             "{:.2f}; never to a firm one) | friction 0, quality DEBRIS read back {} | the mass {:.2f} kg meets nothing, the outer {:.3f} kg each hangs on its inner | "
                             "caps {} (fingertip {:.1f} N / pinch {:.2f} / touch zeta {:.1f}){} | test-only",
                             r.id, r.name, sd, c.plan.nPad, c.ip.inKg, c.ip.iR[0], gMin, gMax, InnerGapMul(), InnerTie(0), InnerTie(1), InnerTie(2), iMin, iMax, InnerTanU(),
                             c.nInnerJ, c.nInnerRing, InnerRingK(), c.innerQ, c.ip.massKg, c.ip.outKg, InnerCapsOn() ? "ON (her breast's PCW listener)" : "OFF (hbInnerCaps 0)",
                             CoreFingerN(), CorePinchK(), CoreTouchZeta(), c.v2Why.empty() ? std::string() : " |" + c.v2Why);
            } else if (!c.v2Why.empty())
                logger::info("HBUTT INNER BUILD {:08X} '{}' {}: no inner layer -{} | test-only", r.id, r.name, sd, c.v2Why);

            if (c.nTether > 0) {
                std::vector<float> Ls;
                for (int i = 0; i < c.plan.nPad; ++i)
                    if (c.tethL[i] > 0.f) Ls.push_back(c.tethL[i]);
                std::sort(Ls.begin(), Ls.end());
                const std::size_t nS = Ls.size();
                logger::info("HBUTT TETHER {:08X} '{}' {}: his tether (hbTether 1) - {} shell tips on her keyframed anchor, OUT only (in free), L min / median / max {:.2f} / {:.2f} / "
                             "{:.2f} u (hbTetherU {:.2f} x her size {:.3f} x ({:.2f} + {:.2f} g)) | {} | slide joints made {} (kept ~{:.2f} KB each, never freed) | test-only",
                             r.id, r.name, sd, nS, nS ? Ls.front() : 0.f, nS ? Ls[nS / 2] : 0.f, nS ? Ls.back() : 0.f, TetherU(), c.sizeU, TetherLoS(), 1.f - TetherLoS(),
                             c.tBoxU > 0.f ? fmt::format("the cheek box side / up / down / out +-{:.2f} u, in free (hbTetherCheekU {:.2f} x her size)", c.tBoxU, TetherCheekU())
                                           : std::string("no cheek box (hbTetherCheekU 0)"),
                             c.nTether, static_cast<double>(E::S1fSlideObjectBytes()) / 1024.0);
            }
        }

        std::string WcFitText(const Cheek& c) {
            const bool  turnM = WcFitTurnFromMass();
            const float tr    = WcFitTrustU();
            if (!turnM && !(tr > 0.f) && c.wcRideFr == 0) return std::string();
            return fmt::format(" | turn {} (hbWcFitTurn {}) | trust {}: rode {} fr, laid back {} fr (largest fit offset {:.2f} u)", turnM ? "from the mass" : "the fit's",
                               turnM ? 0 : 1, tr > 0.f ? fmt::format("{:.2f} x her size {:.3f} = {:.2f} u", tr, c.sizeU, tr * c.sizeU) : std::string("none (hbWcFitTrustU 0)"),
                               c.wcRideFr, c.wcTrustFr, c.wcRawMaxU);
        }

        bool Build(Rig& r, RE::Actor* a, RE::NiAVObject* a_root, bool a_rigHost, std::string& a_why, bool& a_hard) {
            namespace CD = CapsuleDescriptor;
            a_hard = true;
            ++r.buildTries;
            const CD::PartDesc* pd = ButtPartOf(a);
            if (!pd) { a_why = "not an adult rebuilt woman (no butt part set)"; return false; }

            M::Cap outer[2][kShells]{}, inner[2][kShells]{};
            int    nO[2]{}, nI[2]{};
            for (int i = 0; i < pd->count; ++i) {
                const CD::PartCapsule& pc = pd->caps[i];
                const int s = pc.side == 'L' ? 1 : (pc.side == 'R' ? 0 : -1);
                if (s < 0) continue;
                const bool out = pc.set == CD::PartSet::ButtOuterShell, in = pc.set == CD::PartSet::ButtInnerShell;
                if (!out && !in) continue;
                int& n = out ? nO[s] : nI[s];
                if (n >= kShells) { a_why = "more than 19 shells on one side"; return false; }
                M::Cap& c = (out ? outer[s] : inner[s])[n++];
                std::memcpy(c.a, pc.a, sizeof c.a);
                std::memcpy(c.b, pc.b, sizeof c.b);
                c.r = pc.r;
            }
            if (nO[0] != kShells || nO[1] != kShells || nI[0] != kShells || nI[1] != kShells) { a_why = "her family's butt set is not 19 + 19 per side"; return false; }

            GrabDiag::WcGroupNote gn;
            const bool dressed = GrabDiag::WcGroupOf(a->GetFormID(), gn) && gn.buttDressed;
            float ka[3] = { 1.f, 1.f, 1.f }, kb[3] = { 0.f, 0.f, 0.f }, kr = 1.f;
            if (!GrabDiag::WcRowSize(a, 11, BodyScale::kButt, 0, 'R', ka, kb, kr, nullptr) || !M::Finite3(ka) || !(ka[0] > 0.f) || !(ka[1] > 0.f) ||
                !(ka[2] > 0.f) || !(kr > 0.f)) {
                a_why  = "her size could not be read";
                a_hard = false;
                return false;
            }
            const M::Params p = ReadParams();
            M::GroupFit g[2];
            for (int s = 0; s < 2; ++s) {
                g[s].sx = s ? -1.f : 1.f;
                for (int k = 0; k < 3; ++k) g[s].K[k] = ka[k];
                g[s].K[3] = kr;
                if (dressed) {
                    g[s].k   = gn.buttK;
                    g[s].tOk = gn.buttOk;
                    std::memcpy(g[s].T, gn.buttT, sizeof g[s].T);
                    g[s].cOk = gn.buttCOk[s];
                    std::memcpy(g[s].c, gn.buttC[s], sizeof g[s].c);
                }
            }

            std::uint32_t hullVer = 0;
            const auto    hull    = GrabDiag::ButtHullOf(a->GetFormID(), &hullVer);
            M::Outline    ol{};
            if (hull) {
                ol.ctx = hull.get();
                ol.at  = &OutlineAt;
            }
            const int   nPad = PadCount();
            const float outU = PadOutU();
            const int   padRule = PadRule();

            r.comNode.reset(a_root->GetObjectByName(RE::BSFixedString("NPC COM [COM ]")));
            r.offOk = false;
            if (r.comNode) {
                void* hkCom = GrabDiag::SlotBodyRaw(a, 11, false);
                r.offOk = (hkCom && WcBody::MeasureOffset(r.comNode.get(), hkCom, r.offR, r.offP)) || WcBody::KeptOffset(a, 11, false, r.offR, r.offP);
            }
            float RA[9], PA[3];
            if (!AnchorPose(r, RA, PA)) {
                a_why  = "no anchor (her COM World Collider is not posed and her COM body offset is unreadable)";
                a_hard = false;
                return false;
            }

            auto* cell = a->GetParentCell();
            RE::bhkWorld* gw = cell ? cell->GetbhkWorld() : nullptr;
            SB::ButtHome h{};
            const bool breastPcw = a_rigHost && SB::ButtHomeOf(a->GetFormID(), h) && h.world && !PpbBreast::PrivateWorld::Faulted(h.world);
            void* rigW = nullptr;
            float rigOrg[3]{};
            bool  rigStep = false;
            const bool rigPcw = !breastPcw && a_rigHost && HomeRigsOn() && RigWorld::ButtRigHomeOf(a->GetFormID(), &rigW, rigOrg, &rigStep) && rigW &&
                                !PpbBreast::PrivateWorld::Faulted(rigW);
            const bool pcw = breastPcw || rigPcw;
            if (!pcw && !gw) {
                a_why  = "she is in no physics world";
                a_hard = false;
                return false;
            }

            const char* kBone[2] = { "NPC R Butt", "NPC L Butt" };
            const char* kRear[2] = { "NPC R RearThigh", "NPC L RearThigh" };
            RE::NiAVObject* bone[2]{};
            RE::NiAVObject* rear[2]{};
            M::Plan plan[2];
            bool want[2]{};
            std::string sideWhy[2];
            const bool rearAsk = RearOn();
            for (int s = 0; s < 2; ++s) {
                bone[s] = a_root->GetObjectByName(RE::BSFixedString(kBone[s]));
                rear[s] = rearAsk ? a_root->GetObjectByName(RE::BSFixedString(kRear[s])) : nullptr;
                if (rear[s] && !rear[s]->parent) rear[s] = nullptr;
                if (!bone[s] || !bone[s]->parent) { sideWhy[s] = fmt::format("no '{}' bone in her skeleton", kBone[s]); continue; }
                if (!M::BuildPlan(outer[s], inner[s], g[s], p, nPad, hull ? &ol : nullptr, outU, plan[s], padRule)) { sideWhy[s] = plan[s].why ? plan[s].why : "plan refused"; continue; }
                want[s] = true;
            }
            if (!want[0] && !want[1]) { a_why = sideWhy[0] + " / " + sideWhy[1]; return false; }

            PpbBreast::OwnSkin::ButtView bv;
            const bool      ownSkin = PpbBreast::OwnSkin::ButtOf(a_root, &bv) && bv.own;

            PpbBreast::OwnSkin::ButtSkinRec skr;
            if (ownSkin && V2On() && SkinComposedOn()) {
                PpbBreast::OwnSkin::ButtSkinNow(a->GetFormID(), a_root, bv, skr);
                if (Log())
                    for (int s = 0; s < 2; ++s) {
                        if (!skr.used[s]) {
                            logger::info("HBUTT SKIN {:08X} '{}' {} cheek: hbSkinComposed 1 but {} - its anchors stay the FILE's (B85) | test-only", r.id, r.name,
                                         s ? "LEFT" : "RIGHT", skr.why[s]);
                            continue;
                        }
                        logger::info("HBUTT SKIN {:08X} '{}' {} cheek: hbSkinComposed 1 - her {} anchors + {} zone points taken on her DRAWN skin '{}' ({} v: SKEE's morphed "
                                     "copy = her RaceMenu / OBody morphs as drawn - the Havok breast's source){} | the FILE's anchors vs her drawn skin along her normal: min / "
                                     "median / max {:+.2f} / {:+.2f} / {:+.2f} u (+ = her drawn skin OUT of the file's: what B85 placed on), the largest move {:.2f} u | PPB's "
                                     "skin now vs her drawn skin: {} | {} vertices read + {} plane fits in {:.0f} us on the main thread at her build (one build per frame; "
                                     "the per-file UV search stays on the loader thread) | test-only",
                                     r.id, r.name, s ? "LEFT" : "RIGHT", skr.rows[s], skr.zones[s], skr.shape, skr.verts,
                                     skr.stale ? fmt::format(" - from her NAKED DISK RECORD at the same vertices (her live skin is STALE: DISKREAD miss {:.2f} u at {}; the "
                                                             "breast's rule)", skr.stMiss, skr.stLm)
                                               : std::string(),
                                     skr.shift[s][0], skr.shift[s][1], skr.shift[s][2], skr.moveMax[s],
                                     skr.stale ? fmt::format("her disk record vs her drawn skin along her normal {:+.2f} / {:+.2f} / {:+.2f} u (OBody's late key)",
                                                             skr.staleGap[s][0], skr.staleGap[s][1], skr.staleGap[s][2])
                                               : std::string("0.00 u (read from it)"),
                                     skr.nRead, skr.rows[0] + skr.rows[1], skr.us);
                    }
            }
            r.ownBuilt  = ownSkin;
            r.ownGeo    = ownSkin ? bv.geo : nullptr;
            r.skinWatch = false;
            for (int s = 0; s < 2; ++s) {
                r.watchV[s] = skr.used[s] ? skr.watchV[s] : -1;
                for (int i = 0; i < 3; ++i) r.watchP[s][i] = skr.watchP[s][i];
                r.skinWatch = r.skinWatch || r.watchV[s] >= 0;
            }

            const bool coreAsk = ownSkin && CoreOn();
            const bool rootAsk = coreAsk && CoreRootOn(), boxAsk = coreAsk && CoreBoxOn();

            const bool v2Ask = ownSkin && V2On();

            const bool tetherAsk = v2Ask && TetherOn() && (TetherU() > 0.f || TetherCheekU() > 0.f);
            V2Build    v2b[2];
            bool            ownTry[2]{};
            M::Plan         ownPlan[2];
            std::string     ownWhy[2];
            RE::NiNode*     ownAnc[2]{};
            RE::NiAVObject* ownNd[2][kShells]{};
            int             ownPads    = 0;
            bool            ownSoftAsk = false;
            float           sizeU[2]   = { 1.f, 1.f };
            if (ownSkin) {
                ownPads    = OwnPadCount();
                ownSoftAsk = OwnSoftOn();
                for (int s = 0; s < 2; ++s) {
                    if (!want[s]) { ownWhy[s] = sideWhy[s]; continue; }
                    const auto& v = bv.side[s];
                    if (!v.resolved) { ownWhy[s] = v.why; continue; }
                    RE::NiAVObject* an = v.anchor ? a_root->GetObjectByName(RE::BSFixedString(v.anchor)) : nullptr;
                    ownAnc[s] = an ? an->AsNode() : nullptr;
                    bool all  = ownAnc[s] != nullptr;
                    for (int row = 0; row < kShells && all; ++row) {
                        ownNd[s][row] = v.name[row] ? a_root->GetObjectByName(RE::BSFixedString(v.name[row])) : nullptr;
                        all           = ownNd[s][row] && ownNd[s][row]->parent == ownAnc[s];
                    }
                    if (!all) { ownWhy[s] = "her PPB_Bt* nodes are not found again by name under their anchor"; continue; }
                    if (!M::BuildPlan(outer[s], inner[s], g[s], p, ownPads, hull ? &ol : nullptr, outU, ownPlan[s], padRule)) {
                        ownWhy[s] = ownPlan[s].why ? ownPlan[s].why : "the own-skin plan was refused";
                        continue;
                    }

                    if (OwnPadFitOn()) {
                        const RE::NiTransform& aw = ownAnc[s]->world;
                        float                  AR[9];
                        E::RotFromNi(aw.rotate, AR);
                        float patchA[kShells][3]{};
                        bool  have[kShells]{};
                        for (int i = 0; i < ownPlan[s].nPad && i < kShells; ++i) {
                            const int row = ownPlan[s].row[i];
                            float     pw[3], dw[3];
                            M::MulV(AR, v.patch[row], pw);
                            dw[0] = aw.translate.x + aw.scale * pw[0] - PA[0];
                            dw[1] = aw.translate.y + aw.scale * pw[1] - PA[1];
                            dw[2] = aw.translate.z + aw.scale * pw[2] - PA[2];
                            M::MulVT(RA, dw, patchA[i]);
                            have[i] = M::Finite3(patchA[i]);
                        }
                        M::FitRec fr;
                        const bool fitOk = M::PadFit(ownPlan[s], patchA, have, fr);
                        if (Log()) {
                            float bMax[3]{}, aMax[3]{};
                            int   nC[3]{};
                            std::string rows;
                            for (int i = 0; i < ownPlan[s].nPad && i < kShells; ++i) {
                                const int cls = M::ClassOf(ownPlan[s].row[i]);
                                bMax[cls] = (std::max)(bMax[cls], fr.before[i]);
                                aMax[cls] = (std::max)(aMax[cls], fr.after[i]);
                                nC[cls] += fr.moved[i] ? 1 : 0;
                                rows += fmt::format("{}{} {:.2f}->{:.2f}", i ? ", " : "", M::kRowBand[ownPlan[s].row[i]], fr.before[i], fr.after[i]);
                            }
                            logger::info("HBUTT FIT {:08X} '{}' {}: hbOwnPadFit 1 - {} | each shell's SKIN TIP vs its patch centre (her PPB_Bt anchor now, u): soft / med / "
                                         "firm before max {:.2f} / {:.2f} / {:.2f}, after max {:.2f} / {:.2f} / {:.2f} (moved {} / {} / {}) | {} | test-only",
                                         r.id, r.name, s ? "LEFT" : "RIGHT", fitOk ? fmt::format("{} of {} shells moved ON their patch (axis kept, ring rods re-measured)",
                                                                                                 fr.n, ownPlan[s].nPad)
                                                                                     : std::string("REFUSED (a moved shell not within 80 u of her COM / not a number) - "
                                                                                                   "today's place"),
                                         bMax[0], bMax[1], bMax[2], aMax[0], aMax[1], aMax[2], nC[0], nC[1], nC[2], rows);
                        }
                    }
                    sizeU[s]  = g[s].k * g[s].K[3];

                    if (v2Ask) {
                        if (!V2Plan(v, ownAnc[s], RA, PA, ownPlan[s], sizeU[s], p, breastPcw, v2b[s], ownWhy[s])) continue;
                    } else if (v.v5) {
                        ownWhy[s] = "her skin is on map v5 (his refit, sbButtMapV 5): its bones need hbLayoutV2 1 (the skin-carried placement)";
                        continue;
                    }
                    ownTry[s] = true;
                }
            }
            const int slot = AllocSlot();
            if (slot < 0) {
                a_why  = "16 Havok butts stand already";
                a_hard = false;
                return false;
            }
            r.slot    = slot;
            r.hullVer = hull ? hullVer : 0u;
            r.home    = breastPcw ? 2 : (rigPcw ? 3 : 1);
            r.priv    = breastPcw ? h.world : (rigPcw ? rigW : nullptr);
            if (breastPcw) std::memcpy(r.org, h.org, sizeof r.org);
            else if (rigPcw) std::memcpy(r.org, rigOrg, sizeof r.org);
            else std::memset(r.org, 0, sizeof r.org);
            r.world.reset(gw);

            {
                float gv[3];
                if (E::WorldGravity(pcw ? r.priv : E::GetHkpWorld(gw), gv) && M::Len(gv) > 0.1f) std::memcpy(r.gW, gv, sizeof gv);
                else { r.gW[0] = 0.f; r.gW[1] = 0.f; r.gW[2] = -9.8f; }
            }

            std::uint32_t owner = WordOfBody(GrabDiag::SlotBodyRaw(a, 11, false)) >> 16;
            std::uint32_t arms  = 0;
            for (int sl = 0; sl < 2; ++sl)
                for (int lf = 0; lf < 2; ++lf) {
                    const std::uint32_t w = WordOfBody(GrabDiag::SlotBodyRaw(a, sl, lf != 0));
                    if (w) arms |= 1u << ((w >> 8) & 0x1Fu);
                }
            if (!arms) arms = kArmLowDefault;
            g_slotOwner[slot].store(owner, std::memory_order_relaxed);
            g_slotArms[slot].store(arms, std::memory_order_relaxed);
            g_slotHost[slot].store(r.home == 3, std::memory_order_relaxed);
            g_any.store(true, std::memory_order_relaxed);
            g_slotLive[slot].store(true, std::memory_order_release);

            const auto& bt = PpbBreast::Tuning::Get();
            float qA[4];
            E::QuatFromRot(RA, qA);
            const auto bodyIn = [&](const E::BodyDesc& d) -> void* { return pcw ? E::CreateCapsuleBodyInHkpWorld(r.priv, d) : E::CreateCapsuleBodyLocked(gw, d); };
            const auto jointIn = [&](void* w, void* ba, void* bb) -> bool {
                if (pcw) return E::AddJointToHkpWorld(r.priv, w, ba, bb);
                E::AddJointLocked(gw, w, ba, bb);
                return true;
            };
            std::string lineWhy[2];
            {
                std::optional<E::WorldWriteLock> lock;
                if (!pcw) lock.emplace(gw);
                for (int s = 0; s < 2; ++s) {
                    if (!want[s]) continue;

                    for (int att = ownTry[s] ? 0 : 1; att < 2; ++att) {
                    Cheek&         c  = r.ck[s];
                    const M::Plan& pl = att == 0 ? ownPlan[s] : plan[s];
                    c.plan            = pl;
                    c.own             = att == 0;
                    c.ownSoft         = att == 0 && ownSoftAsk;
                    c.nLeash = c.nSoft = 0;
                    c.netRow = c.netCol = c.netEdge = c.netSkip = 0;
                    c.netK = c.netEdgeK = 0.f;
                    c.core   = false;
                    c.coreWhy.clear();
                    c.coreQ  = -128;
                    c.coreN  = 0;
                    c.anchor = nullptr;
                    c.rootMal.fill(nullptr);
                    c.rootStr.fill(0.f);
                    c.nRoot  = 0;
                    c.box    = false;
                    std::fill(std::begin(c.tethL), std::end(c.tethL), 0.f);
                    c.nTether = 0;
                    c.tBoxU   = 0.f;

                    const V2Build& vb = v2b[s];
                    c.v2       = att == 0 && vb.on;
                    c.placed   = c.v2 && vb.placed;
                    c.inner    = c.v2 && vb.inner;
                    c.v2Why    = c.v2 ? vb.why : std::string();
                    c.innerB.fill(nullptr);
                    c.nInnerJ  = c.nInnerRing = 0;
                    c.innerQ   = -128;
                    c.nRim     = c.v2 ? vb.nRim : 0;
                    c.plN      = c.placed ? vb.nPl : 0;
                    c.plGapMin = vb.gapMin;
                    c.plGapMed = vb.gapMed;
                    c.plGapMax = vb.gapMax;
                    c.plOffMax = vb.offMax;
                    std::memcpy(c.ancOk, vb.ancOk, sizeof c.ancOk);
                    std::memcpy(c.ancM, vb.ancM, sizeof c.ancM);
                    std::memcpy(c.ancNM, vb.ancNM, sizeof c.ancNM);
                    c.psOn = c.placed && vb.psOn;
                    std::memcpy(c.psB, vb.psB, sizeof c.psB);
                    std::memcpy(c.psA, vb.psA, sizeof c.psA);
                    c.tchOn = c.tchSaid = false;
                    c.shSaid = c.nbRefused = false;
                    if (c.inner) c.ip = vb.ip;
                    c.v2DentMax = vb.dentMax;
                    for (int i = 0; i < kShells; ++i) {
                        c.budgetU[i]  = vb.budget[i];
                        c.outRoomU[i] = vb.outRoom[i];
                        c.inRoomU[i]  = vb.inRoom[i];
                        c.tanU[i]     = vb.tan[i];
                    }
                    c.nTop = c.v2 ? vb.nTop : 0;
                    c.nHip = c.v2 ? vb.nHip : 0;
                    std::memcpy(c.zTop, vb.zTop, sizeof c.zTop);
                    std::memcpy(c.zHip, vb.zHip, sizeof c.zHip);
                    c.gTop = vb.gTop;
                    c.gHip = vb.gHip;

                    float pu[3], pc[3], pm[3];
                    M::MulV(RA, pl.c, pc);
                    for (int k = 0; k < 3; ++k) pu[k] = PA[k] + pc[k];
                    ToHome(r, pu, pm);
                    E::BodyDesc md;
                    std::memcpy(md.posM, pm, sizeof pm);
                    std::memcpy(md.quat, qA, sizeof qA);
                    md.customEnds = true;
                    for (int k = 0; k < 3; ++k) { md.endA[k] = pl.mA[k] * kU2M; md.endB[k] = pl.mB[k] * kU2M; }
                    md.radiusM            = pl.mR * kU2M;
                    md.comAtOrigin        = true;
                    md.massKg             = c.inner ? c.ip.massKg : pl.massKg;
                    md.inertiaIsoKgM2     = (std::max)(c.inner ? c.ip.massI : pl.massI, 1e-6f);
                    md.gravityFactor      = 0.f;
                    md.linearDamping      = 0.f;
                    md.angularDamping     = 0.f;
                    md.friction           = p.friction;
                    md.restitution        = 0.f;
                    md.maxLinearVelocity  = bt.maxLinVel;
                    md.maxAngularVelocity = bt.maxAngVel;
                    md.filterInfo         = Word(slot, s, kMassBody);

                    std::string coreFail;

                    const bool  coreTry = att == 0 && coreAsk && breastPcw && !c.inner && !c.placed;
                    if (att == 0 && coreAsk && !breastPcw) c.coreWhy = rigPcw ? "her home is her RIGS' PCW: no caps outside her breast's PCW - the own cheek as B80"
                                                                              : "her home is her GAME world: no caps outside her breast's PCW - the own cheek as B80";
                    if (att == 0 && coreAsk && breastPcw && (c.inner || c.placed))
                        c.coreWhy = c.inner ? "hbInner 1: the stiff core's caps / DEBRIS / friction 0 are on THE INNER LAYER - the mass meets nothing (B82 step 2)"
                                            : "his refit carried onto her (hbOwnPlace 1): the stiff core pairs today's rows - not built (B82 step 2)";
                    M::Core cp;
                    float   cA[kShells][3]{}, cB[kShells][3]{}, cR[kShells]{};
                    if (coreTry) {
                        float       gap[kShells]{};
                        const float g1 = CoreGapU();
                        for (int i = 0; i < pl.nPad; ++i) gap[i] = (g1 > 0.f ? g1 : OwnRoomU(M::ClassOf(pl.row[i]))) * sizeU[s];
                        if (!M::CorePlan(outer[s], inner[s], g[s], pl, gap, cp) || cp.n < 1 || cp.n > kShells)
                            coreFail = fmt::format("the core could not be planned ({})", cp.why ? cp.why : "no member");
                        else {
                            for (int i = 0; i < cp.n; ++i) {
                                for (int k = 0; k < 3; ++k) { cA[i][k] = cp.a[i][k] * kU2M; cB[i][k] = cp.b[i][k] * kU2M; }
                                cR[i] = cp.r[i] * kU2M;
                            }
                            for (int k = 0; k < 3; ++k) { md.endA[k] = cA[0][k]; md.endB[k] = cB[0][k]; }
                            md.radiusM  = cR[0];
                            md.nExtra   = cp.n - 1;
                            md.extraA   = cA + 1;
                            md.extraB   = cB + 1;
                            md.extraR   = cR + 1;
                            md.friction = 0.f;
                        }
                    }
                    if (coreTry && coreFail.empty()) {
                        (void)E::TakeListShapeReport();
                        g_slotCore[slot].fetch_or(1u << s, std::memory_order_release);
                        void* const                mb = E::CreateCapsuleBodyDetached(md);
                        const E::ListShapeReport   lr = E::TakeListShapeReport();
                        void* const                hk = mb ? E::HkOf(mb) : nullptr;
                        if (!hk) coreFail = "its mass body could not be made";
                        else if (lr.fellBack > 0 || lr.built < 1)
                            coreFail = fmt::format("its list was refused ({})", lr.lastFailure.empty() ? std::string("no list made") : lr.lastFailure);
                        else if (!E::SetQualityByte(hk, kQualityDebris)) coreFail = "its quality byte did not read back DEBRIS before its add";
                        else {
                            const int keys = E::ContactKeysOf(hk);
                            if (!E::SetContactReport(hk, 0, static_cast<std::uint8_t>(keys < 0 ? 0 : keys))) coreFail = "its contact report could not be written";
                            else if (!E::AddBodyToHkpWorld(r.priv, mb)) coreFail = "her PCW refused its mass body";
                            else {
                                c.mass  = mb;
                                c.coreQ = E::QualityByte(hk);
                                if (c.coreQ != kQualityDebris) coreFail = fmt::format("its quality byte reads {} after its add (DEBRIS 2 asked)", c.coreQ);
                                else c.core = true;
                            }
                        }
                        if (!c.core) g_slotCore[slot].fetch_and(~(1u << s), std::memory_order_release);
                        else {
                            c.coreN   = cp.n;
                            c.corePairU = cp.pairU;
                            c.coreRMin = c.coreRMax = cp.r[0];
                            for (int i = 0; i < cp.n; ++i) { c.coreRMin = (std::min)(c.coreRMin, cp.r[i]); c.coreRMax = (std::max)(c.coreRMax, cp.r[i]); }
                            for (int q = 0; q < 3; ++q) c.coreGapU[q] = OwnRoomU(q) * sizeU[s];
                            c.corePinchN = M::CorePinchN(CorePinchK(), pl.massKg, p.hzIn, M::CheekDepthU(pl) * kU2M);
                        }
                    }
                    if (!coreTry) c.mass = bodyIn(md);
                    bool whole = c.mass != nullptr && coreFail.empty();
                    if (!coreFail.empty()) lineWhy[s] = "THE STIFF CORE: " + coreFail;
                    else if (!c.mass) lineWhy[s] = "the mass body was refused";

                    for (int i = 0; whole && i < pl.nPad; ++i) {
                        float su[3], so[3], sm[3];
                        M::MulV(RA, pl.sC[i], so);
                        for (int k = 0; k < 3; ++k) su[k] = PA[k] + so[k];
                        ToHome(r, su, sm);
                        E::BodyDesc d;
                        std::memcpy(d.posM, sm, sizeof sm);
                        std::memcpy(d.quat, qA, sizeof qA);
                        d.customEnds = true;
                        for (int k = 0; k < 3; ++k) {
                            d.endA[k] = -pl.sAx[i][k] * pl.sHl[i] * kU2M;
                            d.endB[k] = pl.sAx[i][k] * pl.sHl[i] * kU2M;
                        }
                        d.radiusM            = pl.sR[i] * kU2M;
                        d.comAtOrigin        = true;
                        d.massKg             = c.inner ? c.ip.outKg : pl.shellKg;
                        d.inertiaIsoKgM2     = (std::max)(c.inner ? c.ip.oI[i] : pl.shellI[i], 1e-7f);
                        d.gravityFactor      = p.shellGrav;
                        d.linearDamping      = 0.f;
                        d.angularDamping     = (c.v2 && c.own) ? ShellSpinDamp() : 0.f;
                        d.friction           = p.friction;
                        d.restitution        = 0.f;
                        d.maxLinearVelocity  = bt.maxLinVel;
                        d.maxAngularVelocity = bt.maxAngVel;
                        d.filterInfo         = Word(slot, s, i);
                        c.shell[i]           = bodyIn(d);
                        if (!c.shell[i]) { whole = false; lineWhy[s] = fmt::format("pad {} was refused", i); }
                    }

                    if (whole && c.inner) {
                        g_slotInner[slot].fetch_or(1u << s, std::memory_order_release);
                        for (int i = 0; whole && i < pl.nPad; ++i) {
                            float iu[3], io[3], im[3];
                            M::MulV(RA, c.ip.iC[i], io);
                            for (int k = 0; k < 3; ++k) iu[k] = PA[k] + io[k];
                            ToHome(r, iu, im);
                            E::BodyDesc d;
                            std::memcpy(d.posM, im, sizeof im);
                            std::memcpy(d.quat, qA, sizeof qA);
                            d.customEnds = true;
                            for (int k = 0; k < 3; ++k) {
                                d.endA[k] = -c.ip.iAx[i][k] * c.ip.iHl[i] * kU2M;
                                d.endB[k] = c.ip.iAx[i][k] * c.ip.iHl[i] * kU2M;
                            }
                            d.radiusM            = c.ip.iR[i] * kU2M;
                            d.comAtOrigin        = true;
                            d.massKg             = c.ip.inKg;
                            d.inertiaIsoKgM2     = (std::max)(c.ip.iI[i], 1e-7f);
                            d.gravityFactor      = p.shellGrav;
                            d.linearDamping      = 0.f;
                            d.angularDamping     = ShellSpinDamp();
                            d.friction           = 0.f;
                            d.restitution        = 0.f;
                            d.maxLinearVelocity  = bt.maxLinVel;
                            d.maxAngularVelocity = bt.maxAngVel;
                            d.filterInfo         = Word(slot, s, kInnerBody);
                            void* const ib = E::CreateCapsuleBodyDetached(d);
                            void* const hk = ib ? E::HkOf(ib) : nullptr;
                            if (!hk) { whole = false; lineWhy[s] = fmt::format("THE INNER LAYER: inner {} could not be made", i); break; }
                            if (!E::SetQualityByte(hk, kQualityDebris)) { whole = false; lineWhy[s] = fmt::format("THE INNER LAYER: inner {}'s quality did not read back DEBRIS", i); break; }
                            const int keys = E::ContactKeysOf(hk);
                            if (!E::SetContactReport(hk, 0, static_cast<std::uint8_t>(keys < 0 ? 0 : keys))) { whole = false; lineWhy[s] = fmt::format("THE INNER LAYER: inner {}'s contact report", i); break; }
                            if (!E::AddBodyToHkpWorld(r.priv, ib)) { whole = false; lineWhy[s] = fmt::format("THE INNER LAYER: her PCW refused inner {}", i); break; }
                            c.innerB[i] = ib;
                            const int q = E::QualityByte(hk);
                            c.innerQ    = (std::max)(c.innerQ, q);
                            if (q != kQualityDebris) { whole = false; lineWhy[s] = fmt::format("THE INNER LAYER: inner {}'s quality reads {} after its add (DEBRIS 2 asked)", i, q); break; }
                        }
                    }

                    const float v2Lock = c.v2 ? V2LockRad() : 0.f;
                    for (int i = 0; whole && i < pl.nPad; ++i) {
                        void* const  par = c.inner ? c.innerB[i] : c.mass;
                        E::JointDesc j;
                        float pl3[3];
                        M::Perp(pl.sAx[i], pl3);
                        for (int k = 0; k < 3; ++k) {
                            j.pivotA[k] = pl.pivS[i][k] * kU2M;
                            j.pivotB[k] = (c.inner ? c.ip.oPivI[i][k] : pl.pivM[i][k]) * kU2M;
                            j.twistA[k] = j.twistB[k] = pl.sAx[i][k];
                            j.planeA[k] = j.planeB[k] = pl3[k];
                        }
                        j.twistLo  = v2Lock > 0.f ? -v2Lock : -p.twist;
                        j.twistHi  = v2Lock > 0.f ? v2Lock : p.twist;
                        j.cone     = v2Lock > 0.f ? v2Lock : p.cone;
                        j.tau      = p.tau;
                        j.friction = 0.f;

                        const float tie = c.ownSoft ? OwnTie(M::PadClass(pl, i)) : 1.f;
                        std::string jwhy;
                        void* w = (c.ownSoft && tie < 0.999f) ? E::MakeRagdollJointSoft(E::HkOf(c.shell[i]), E::HkOf(par), j, GroupOf(slot, s, 0), tie, &jwhy)
                                                              : E::MakeRagdollJoint(E::HkOf(c.shell[i]), E::HkOf(par), j, GroupOf(slot, s, 0), &g_jointDefaults);
                        if (!w || !jointIn(w, c.shell[i], par)) {
                            whole = false;
                            lineWhy[s] = fmt::format("pad {}'s deep joint was refused{}", i, jwhy.empty() ? std::string() : " (" + jwhy + ")");
                            break;
                        }
                        c.joints.push_back({ w, c.shell[i], par });
                        ++c.nJoint;
                        if (c.ownSoft && tie < 0.999f) ++c.nSoft;
                    }

                    for (int i = 0; whole && c.inner && i < pl.nPad; ++i) {
                        E::JointDesc j;
                        float pl3[3];
                        M::Perp(c.ip.iAx[i], pl3);
                        for (int k = 0; k < 3; ++k) {
                            j.pivotA[k] = c.ip.iPivS[i][k] * kU2M;
                            j.pivotB[k] = c.ip.iPivM[i][k] * kU2M;
                            j.twistA[k] = j.twistB[k] = c.ip.iAx[i][k];
                            j.planeA[k] = j.planeB[k] = pl3[k];
                        }
                        j.twistLo  = -p.twist;
                        j.twistHi  = p.twist;
                        j.cone     = p.cone;
                        j.tau      = p.tau;
                        j.friction = 0.f;
                        const float tie = InnerTie(M::PadClass(pl, i));
                        std::string jwhy;
                        void* w = tie < 0.999f ? E::MakeRagdollJointSoft(E::HkOf(c.innerB[i]), E::HkOf(c.mass), j, GroupOf(slot, s, 0), tie, &jwhy)
                                               : E::MakeRagdollJoint(E::HkOf(c.innerB[i]), E::HkOf(c.mass), j, GroupOf(slot, s, 0), &g_jointDefaults);
                        if (!w || !jointIn(w, c.innerB[i], c.mass)) {
                            whole      = false;
                            lineWhy[s] = fmt::format("THE INNER LAYER: inner {}'s deep joint was refused{}", i, jwhy.empty() ? std::string() : " (" + jwhy + ")");
                            break;
                        }
                        c.joints.push_back({ w, c.innerB[i], c.mass });
                        ++c.nInnerJ;
                        E::SlideBoxDesc L;
                        float           lo[3], hi[3], B[3][3];
                        M::LeashBasis(c.ip.iAx[i], B);
                        if (!M::LeashWindowT(c.inRoomU[i], 1.f, M::kInnerOutU, InnerTanU(), lo, hi)) { whole = false; lineWhy[s] = fmt::format("THE INNER LAYER: inner {}'s leash window is not a number / empty", i); break; }
                        for (int k = 0; k < 3; ++k) {
                            L.pivotPiece[k]  = c.ip.iRest[i][k] * kU2M;
                            L.pivotParent[k] = 0.f;
                            L.lo[k]          = lo[k];
                            L.hi[k]          = hi[k];
                            for (int q = 0; q < 3; ++q) L.axPiece[k][q] = L.axParent[k][q] = B[k][q];
                        }
                        std::string lwhy;
                        void* lw = E::MakeSlideBox(E::HkOf(c.mass), E::HkOf(c.innerB[i]), L, GroupOf(slot, s, 0), &lwhy);
                        if (!lw || !jointIn(lw, c.innerB[i], c.mass)) { whole = false; lineWhy[s] = fmt::format("THE INNER LAYER: inner {}'s leash was refused ({})", i, lwhy); break; }
                        c.joints.push_back({ lw, c.innerB[i], c.mass });
                        ++c.nInnerJ;
                    }

                    const float netK = c.own ? OwnNetK() : 0.f;
                    if (whole && netK > 0.f) {
                        M::Net      net;
                        const float edgeK = OwnNetEdgeK();
                        if (!M::NetPlan(pl, net)) {
                            whole      = false;
                            lineWhy[s] = "the net could not be planned (fewer than 2 shells, a row not of his names, or a value that is not a number)";
                        }
                        for (int q = 0; whole && q < net.n; ++q) {
                            static constexpr float kZero[3] = { 0.f, 0.f, 0.f };
                            std::string why;
                            void* ba = c.shell[net.a[q]], *bb = c.shell[net.b[q]];
                            void* w  = E::MakeDistanceLink(E::HkOf(ba), E::HkOf(bb), kZero, kZero, net.L[q] * kU2M, GroupOf(slot, s, 0), &why, net.edge[q] ? edgeK : netK);
                            if (!w || !jointIn(w, ba, bb)) { whole = false; lineWhy[s] = fmt::format("net rod {} was refused ({})", q, why); break; }
                            c.joints.push_back({ w, ba, bb });
                            ++c.nRod;
                        }
                        if (whole) {
                            c.netRow   = net.nRow;
                            c.netCol   = net.nCol;
                            c.netEdge  = net.nEdge;
                            c.netSkip  = net.nSkip;
                            c.netK     = netK;
                            c.netEdgeK = edgeK;
                        }
                    }

                    for (int q = 0; whole && netK <= 0.f && q < pl.nRing && p.ring > 0.f; ++q) {
                        static constexpr float kZero[3] = { 0.f, 0.f, 0.f };
                        std::string why;
                        void* ba = c.shell[pl.ringA[q]], *bb = c.shell[pl.ringB[q]];
                        void* w  = E::MakeDistanceLink(E::HkOf(ba), E::HkOf(bb), kZero, kZero, pl.ringL[q] * kU2M, GroupOf(slot, s, 0), &why, p.ring);
                        if (!w || !jointIn(w, ba, bb)) { whole = false; lineWhy[s] = fmt::format("ring rod {} was refused ({})", q, why); break; }
                        c.joints.push_back({ w, ba, bb });
                        ++c.nRod;
                    }

                    for (int i = 0; whole && c.ownSoft && i < pl.nPad; ++i) {
                        void* const     par = c.inner ? c.innerB[i] : c.mass;
                        E::SlideBoxDesc L;
                        float           lo[3], hi[3], B[3][3];
                        M::LeashBasis(pl.sAx[i], B);
                        const bool winOk = c.v2 ? M::LeashWindowT(c.outRoomU[i], 1.f, M::kLeashOutU, c.tanU[i], lo, hi)
                                                : M::LeashWindow(OwnRoomU(M::ClassOf(pl.row[i])), sizeU[s], lo, hi);
                        if (!winOk) { whole = false; lineWhy[s] = fmt::format("pad {}'s leash window is not a number / empty", i); break; }
                        for (int k = 0; k < 3; ++k) {
                            L.pivotPiece[k]  = (c.inner ? c.ip.oRestI[i][k] : pl.rest[i][k]) * kU2M;
                            L.pivotParent[k] = 0.f;
                            L.lo[k]          = lo[k];
                            L.hi[k]          = hi[k];
                            for (int q = 0; q < 3; ++q) L.axPiece[k][q] = L.axParent[k][q] = B[k][q];
                        }
                        std::string lwhy;
                        void* w = E::MakeSlideBox(E::HkOf(par), E::HkOf(c.shell[i]), L, GroupOf(slot, s, 0), &lwhy);
                        if (!w || !jointIn(w, c.shell[i], par)) { whole = false; lineWhy[s] = fmt::format("pad {}'s leash was refused ({})", i, lwhy); break; }
                        c.joints.push_back({ w, c.shell[i], par });
                        ++c.nLeash;
                    }

                    for (int q = 0; whole && c.inner && q < c.ip.nRing && InnerRingK() > 0.f; ++q) {
                        static constexpr float kZero[3] = { 0.f, 0.f, 0.f };
                        std::string why;
                        void* ba = c.innerB[c.ip.ringI[q]], *bb = c.shell[c.ip.ringO[q]];
                        void* w  = E::MakeDistanceLink(E::HkOf(ba), E::HkOf(bb), kZero, kZero, c.ip.ringL[q] * kU2M, GroupOf(slot, s, 0), &why, InnerRingK());
                        if (!w || !jointIn(w, ba, bb)) { whole = false; lineWhy[s] = fmt::format("THE INNER LAYER: ring rod {} was refused ({})", q, why); break; }
                        c.joints.push_back({ w, ba, bb });
                        ++c.nInnerRing;
                    }

                    if (whole && ((c.core && (rootAsk || boxAsk)) || (c.v2 && tetherAsk))) {
                        E::BodyDesc ad;
                        std::memcpy(ad.posM, pm, sizeof pm);
                        std::memcpy(ad.quat, qA, sizeof qA);
                        ad.lengthM    = 0.05f * kU2M;
                        ad.radiusM    = 0.5f * kU2M;
                        ad.massKg     = 1.f;
                        ad.keyframed  = true;
                        ad.filterInfo = Word(slot, s, kAnchorBody);
                        c.anchor      = bodyIn(ad);
                        if (!c.anchor) {
                            whole      = false;
                            lineWhy[s] = (c.core && (rootAsk || boxAsk)) ? "THE STIFF CORE: its TEST anchor was refused" : "HIS TETHER: her keyframed anchor was refused";
                        }
                    }
                    for (int i = 0; whole && c.anchor && rootAsk && i < pl.nPad; ++i) {
                        if (!M::RootEdge(pl.row[i])) continue;
                        static constexpr float kZero[3] = { 0.f, 0.f, 0.f };
                        float pB[3];
                        for (int k = 0; k < 3; ++k) pB[k] = (pl.sC[i][k] - pl.c[k]) * kU2M;
                        const float     rs = CoreRootTie();
                        E::TieInfo      ti;
                        std::string     why;
                        void* w = E::MakeTie(E::HkOf(c.shell[i]), E::HkOf(c.anchor), kZero, pB, rs, GroupOf(slot, s, 0), &ti, &why);
                        if (!w || !ti.malleable || !jointIn(w, c.shell[i], c.anchor)) {
                            whole      = false;
                            lineWhy[s] = fmt::format("THE STIFF CORE: TEST root tie of pad {} was refused ({})", i, why.empty() ? std::string("no malleable / her PCW refused it") : why);
                            break;
                        }
                        c.joints.push_back({ w, c.shell[i], c.anchor });
                        c.rootMal[i] = ti.malleable;
                        c.rootStr[i] = rs;
                        ++c.nRoot;
                    }
                    if (whole && c.anchor && boxAsk) {
                        E::SlideBoxDesc B;
                        float           ax[3][3];
                        std::string     why;
                        if (!M::CoreBox(M::CheekDepthU(pl) * kU2M, B.lo, B.hi, ax)) { whole = false; lineWhy[s] = "THE STIFF CORE: its TEST box has no rows (Sb not a number)"; }
                        else {
                            for (int k = 0; k < 3; ++k) {
                                B.pivotPiece[k] = B.pivotParent[k] = 0.f;
                                for (int q = 0; q < 3; ++q) B.axPiece[k][q] = B.axParent[k][q] = ax[k][q];
                            }
                            void* w = E::MakeSlideBox(E::HkOf(c.anchor), E::HkOf(c.mass), B, GroupOf(slot, s, 0), &why);
                            if (!w || !jointIn(w, c.mass, c.anchor)) { whole = false; lineWhy[s] = fmt::format("THE STIFF CORE: its TEST box was refused ({})", why); }
                            else {
                                c.joints.push_back({ w, c.mass, c.anchor });
                                c.box = true;
                                std::memcpy(c.boxLo, B.lo, sizeof c.boxLo);
                                std::memcpy(c.boxHi, B.hi, sizeof c.boxHi);
                            }
                        }
                    }

                    if (whole && c.v2 && tetherAsk && c.anchor) {
                        static constexpr float kUp[3] = { 0.f, 0.f, 1.f };
                        const float            tU = TetherU(), loS = TetherLoS();
                        for (int i = 0; whole && tU > 0.f && i < pl.nPad; ++i) {
                            const float     L = M::TetherL(pl.grad[i], sizeU[s], tU, loS);
                            E::SlideBoxDesc T;
                            float           B[3][3];
                            if (!M::TetherBasis(pl.sAx[i], kUp, B) || !M::TetherWindow(L * kU2M, T.lo, T.hi)) {
                                whole      = false;
                                lineWhy[s] = fmt::format("HIS TETHER: shell {}'s window is not a number / empty (L {:.3f} u)", i, L);
                                break;
                            }
                            const float ext = pl.sHl[i] + pl.sR[i];
                            for (int k = 0; k < 3; ++k) {
                                T.pivotPiece[k]  = (pl.sC[i][k] + pl.sAx[i][k] * ext - pl.c[k]) * kU2M;
                                T.pivotParent[k] = pl.sAx[i][k] * ext * kU2M;
                                for (int q = 0; q < 3; ++q) T.axPiece[k][q] = T.axParent[k][q] = B[k][q];
                            }
                            std::string why;
                            void* w = E::MakeSlideBox(E::HkOf(c.anchor), E::HkOf(c.shell[i]), T, GroupOf(slot, s, 0), &why);
                            if (!w || !jointIn(w, c.shell[i], c.anchor)) {
                                whole      = false;
                                lineWhy[s] = fmt::format("HIS TETHER: shell {}'s tether was refused ({})", i, why);
                                break;
                            }
                            c.joints.push_back({ w, c.shell[i], c.anchor });
                            c.tethL[i] = L;
                            ++c.nTether;
                        }
                        const float lcU = TetherCheekU() * sizeU[s];
                        if (whole && lcU > 0.f) {
                            E::SlideBoxDesc B;
                            float           ax[3][3];
                            std::string     why;
                            if (!M::TetherBox(lcU * kU2M, B.lo, B.hi, ax)) { whole = false; lineWhy[s] = "HIS TETHER: the cheek box has no rows (not a number)"; }
                            else {
                                for (int k = 0; k < 3; ++k) {
                                    B.pivotPiece[k] = B.pivotParent[k] = 0.f;
                                    for (int q = 0; q < 3; ++q) B.axPiece[k][q] = B.axParent[k][q] = ax[k][q];
                                }
                                void* w = E::MakeSlideBox(E::HkOf(c.anchor), E::HkOf(c.mass), B, GroupOf(slot, s, 0), &why);
                                if (!w || !jointIn(w, c.mass, c.anchor)) { whole = false; lineWhy[s] = fmt::format("HIS TETHER: the cheek box was refused ({})", why); }
                                else {
                                    c.joints.push_back({ w, c.mass, c.anchor });
                                    c.tBoxU = lcU;
                                    ++c.nTether;
                                }
                            }
                        }
                    }
                    if (whole) {
                        c.built = true;
                        break;
                    }

                    g_slotCore[slot].fetch_and(~(1u << s), std::memory_order_release);
                    g_slotInner[slot].fetch_and(~(1u << s), std::memory_order_release);
                    if (pcw) {
                        for (void* b : c.innerB) if (b) E::RemoveBodyFromHkpWorld(b, r.priv);
                        for (void* b : c.shell) if (b) E::RemoveBodyFromHkpWorld(b, r.priv);
                        if (c.anchor) E::RemoveBodyFromHkpWorld(c.anchor, r.priv);
                        if (c.mass) E::RemoveBodyFromHkpWorld(c.mass, r.priv);
                    } else {
                        for (auto& jj : c.joints) if (jj.w) E::DestroyJointLocked(jj.w, jj.a, jj.b);
                        for (void* b : c.shell) if (b) E::RemoveBodyLocked(b, gw);
                        if (c.anchor) E::RemoveBodyLocked(c.anchor, gw);
                        if (c.mass) E::RemoveBodyLocked(c.mass, gw);
                    }
                    c.mass = nullptr;
                    c.shell.fill(nullptr);
                    c.innerB.fill(nullptr);
                    c.inner = c.v2 = c.placed = false;
                    c.joints.clear();
                    c.nJoint = c.nRod = 0;
                    c.core   = false;
                    c.anchor = nullptr;
                    c.rootMal.fill(nullptr);
                    c.nRoot  = 0;
                    c.box    = false;
                    ++g_leaked;
                    if (att == 0) {
                        ownWhy[s] = lineWhy[s];
                        lineWhy[s].clear();
                        c.own = c.ownSoft = false;
                    }
                    }
                }
            }
            const bool any = r.ck[0].built || r.ck[1].built;
            if (!any) {
                SlotOff(r);
                r.home = 0;
                r.priv = nullptr;
                r.world.reset();
                a_why = fmt::format("not whole: R {} / L {}", lineWhy[0].empty() ? sideWhy[0] : lineWhy[0], lineWhy[1].empty() ? sideWhy[1] : lineWhy[1]);
                return false;
            }

            for (int s = 0; s < 2; ++s) {
                Cheek& c = r.ck[s];
                if (!c.built) continue;
                TakeBone(c.bone, bone[s], kBone[s]);
                for (int k = 0; k < 3; ++k) c.fitS[k] = g[s].k * g[s].K[k];
                c.sizeU  = g[s].k * g[s].K[3];
                c.sbU    = M::CheekDepthU(c.plan);
                c.reachU = M::CheekReachU(c.plan);
                c.fitOk = false;
                c.rearOn = rear[s] != nullptr;
                if (c.rearOn) TakeBone(c.rear, rear[s], kRear[s]);
                c.squash = 1.f;
                PadsAtRest(r, c, RA, PA);

                c.ownWhy = ownSkin && !c.own ? ownWhy[s] : std::string();
                c.ownWrote = false;
                c.ownOther = 0;
                for (int k = 0; k < 3; ++k) c.ownDent[k] = c.ownMove[k] = c.padPatch[k] = 0.f;
                if (c.own) {
                    const auto& v = bv.side[s];
                    c.ownAnchor.reset(ownAnc[s]);
                    float shareSum = 0.f;
                    for (int row = 0; row < kShells; ++row) {
                        c.ownNode[row].reset(ownNd[s][row]);
                        for (int k = 0; k < 3; ++k) { c.ownRest[row][k] = v.rest[row][k]; c.ownPatch[row][k] = v.patch[row][k]; }
                        c.ownShare[row] = v.share[row];
                        shareSum += v.share[row];
                    }
                    const float sMean = shareSum / static_cast<float>(kShells);
                    c.ownSlider       = 1.f + sMean * (c.bone.ownScale - 1.f);
                    if (!(std::isfinite(c.ownSlider) && c.ownSlider > 0.f)) c.ownSlider = 1.f;
                    const RE::NiTransform& aw = ownAnc[s]->world;
                    float                  AR[9];
                    const float            at[3] = { aw.translate.x, aw.translate.y, aw.translate.z };
                    E::RotFromNi(aw.rotate, AR);
                    for (int i = 0; i < c.plan.nPad; ++i) {
                        const int row = c.plan.row[i];
                        float tipA[3], tipW[3], pw[3];
                        for (int k = 0; k < 3; ++k) tipA[k] = c.plan.sC[i][k] + c.plan.sAx[i][k] * c.plan.sHl[i];
                        M::MulV(RA, tipA, tipW);
                        M::MulV(AR, c.ownPatch[row], pw);
                        float d[3];
                        for (int k = 0; k < 3; ++k) d[k] = (PA[k] + tipW[k]) - (at[k] + aw.scale * pw[k]);
                        const int cls = M::PadClass(c.plan, i);
                        c.padPatch[cls] = (std::max)(c.padPatch[cls], M::Len(d));
                    }
                } else {
                    c.ownAnchor.reset();
                    for (auto& n : c.ownNode) n.reset();
                }

                c.wcFitOk = false;
                for (auto& z : c.axA) z = 0.f;
                for (auto& z : c.axB) z = 0.f;
                for (auto& z : c.innerSink) z = 0.f;
                c.ringLocal = c.wcFitU = c.wcFitDeg = 0.f;
                c.axFrames = c.axClamped = c.innerTouchFr = c.innerTzFr = 0;
                c.tethAtLFr = c.tBoxEdgeFr = c.wcRideFr = c.wcTrustFr = 0;
                c.tethTopPad = -1;
                c.tethTopU = c.tBoxSide = c.tBoxUp = c.tBoxOut = c.wcRawMaxU = 0.f;
                c.axFlip = c.shRaiseFr = c.shRestFr = c.shSnapFr = 0;
                for (int& x : c.axFlipN) x = 0;
                for (bool& x : c.clampWas) x = false;
                c.shRestMaxU = c.shSnapMaxU = 0.f;
                c.shTouchWas = false;
                c.cleftDone = c.cleftSaid = false;
                c.cleftN    = 0;
                for (float& x : c.cleftPass) x = 0.f;
                if (c.v2) {
                    std::vector<double>                m;
                    std::vector<std::array<double, 3>> q;
                    m.push_back(c.inner ? c.ip.massKg : c.plan.massKg);
                    q.push_back({ c.plan.c[0], c.plan.c[1], c.plan.c[2] });
                    for (int i = 0; c.inner && i < c.plan.nPad; ++i) {
                        m.push_back(c.ip.inKg);
                        q.push_back({ c.ip.iC[i][0], c.ip.iC[i][1], c.ip.iC[i][2] });
                    }
                    for (int i = 0; i < c.plan.nPad; ++i) {
                        m.push_back(c.inner ? c.ip.outKg : c.plan.shellKg);
                        q.push_back({ c.plan.sC[i][0], c.plan.sC[i][1], c.plan.sC[i][2] });
                    }
                    double M0 = 0.0, cc[3] = { 0.0, 0.0, 0.0 };
                    for (std::size_t j = 0; j < m.size(); ++j) {
                        M0 += m[j];
                        for (int k = 0; k < 3; ++k) cc[k] += m[j] * q[j][static_cast<std::size_t>(k)];
                    }
                    for (int k = 0; k < 3; ++k) c.wcRestC[k] = M0 > 0.0 ? static_cast<float>(cc[k] / M0) : c.plan.c[k];
                    c.wcFit   = PpbBreast::ShapeMatch::Fit{};
                    c.wcFitOk = PpbBreast::ShapeMatch::Prepare(m, q, c.wcRest) && c.wcRest.ok;
                    c.wcPos.assign(m.size(), {});
                    c.wcVel.assign(m.size(), {});
                }
            }

            for (int s = 0; s < 2; ++s) {
                const Cheek& c = r.ck[s];
                if (!c.built) continue;
                const std::string* names[2] = { &c.bone.name, c.rearOn ? &c.rear.name : nullptr };
                for (const std::string* nm : names) {
                    if (!nm || nm->empty()) continue;
                    if (std::find(r.cbpcNodes.begin(), r.cbpcNodes.end(), *nm) != r.cbpcNodes.end()) continue;
                    if (CbpcInstalled()) QueueCbpc(r.id, *nm, true);
                    r.cbpcNodes.push_back(*nm);
                    r.handed = true;
                }
                if (!c.rearOn)
                    for (auto it = r.cbpcNodes.begin(); it != r.cbpcNodes.end();) {
                        if (*it == kRear[s]) {
                            if (auto* rn = a_root->GetObjectByName(RE::BSFixedString(kRear[s]))) {
                                rn->local.translate = RE::NiPoint3(kRearRestT[0], kRearRestT[1], kRearRestT[2]);
                                E::NiFromRot(kIdent, rn->local.rotate);
                                RE::NiUpdateData ud{};
                                rn->UpdateDownwardPass(ud, 0);
                            }
                            QueueCbpc(r.id, *it, false);
                            it = r.cbpcNodes.erase(it);
                        } else
                            ++it;
                    }
            }
            r.builtFrame = g_frame;
            r.builtGen   = g_gen;
            r.prevOk     = false;
            r.needReseat = false;
            r.prevOffOk  = false;
            r.prevLOk    = false;
            r.ibOpen     = false;
            r.ibInit     = false;
            r.stInit     = false;
            r.stPending  = false;
            r.prevTROk   = false;
            r.rdInit     = false;
            r.rdLeft     = 0;
            r.fitSeq     = 0;
            ++g_builds;
            if (Log())
                for (int s = 0; s < 2; ++s) {
                    const Cheek&   c  = r.ck[s];
                    const M::Plan& pl = c.plan;
                    std::string    rows, downs;
                    float          tLo = 1e9f, tHi = -1e9f;
                    for (int i = 0; i < pl.nPad; ++i) {
                        rows += fmt::format("{}{}", i ? "," : "", pl.row[i]);
                        if (pl.down[i]) downs += fmt::format("{}{}", downs.empty() ? "" : ",", pl.row[i]);
                        if (pl.mapped[i]) { tLo = (std::min)(tLo, pl.mapT[i]); tHi = (std::max)(tHi, pl.mapT[i]); }
                    }
                    const auto bTxt = [](const OutBone& b, const char* a_rest) {
                        return fmt::format("{} at the build (what CBPC showed): moved ({:+.2f} {:+.2f} {:+.2f}) u, turned {:.1f} deg, scale {:.3f} -> its rest = her SKELETON's ({}, her scale {:.3f})",
                                           b.name, b.liveT[0], b.liveT[1], b.liveT[2], b.liveTurn, b.liveS, a_rest, b.ownScale);
                    };
                    logger::info("HBUTT BUILD {:08X} '{}' {} cheek: {} - {} | mass {:.2f} kg {} + {} pads "
                                 "of his 19 (rows {}; hbPadRule {}) {:.3f} kg each | pads ON HER MESH: {} of {} mapped onto her naked outline (hbPadOutU {:.2f}{}){} | {} deep joints + {} "
                                 "ring rods (all or nothing) | home {} | group {} k {:.3f} | slot {} | {} | fold: {}{}{}",
                                 r.id, r.name, s ? "LEFT" : "RIGHT", c.built ? "BUILT" : "NOT built", c.built ? std::string("whole") : (lineWhy[s].empty() ? sideWhy[s] : lineWhy[s]),
                                 pl.massKg,
                                 c.core ? fmt::format("(THE STIFF CORE: his {} inner capsules as ONE list on it, inertia {:.4f}; meets his hands only)", c.coreN, pl.massI)
                                        : fmt::format("(ONE capsule, his 19 inner shells' centre, inertia {:.4f}; meets nothing)", pl.massI),
                                 pl.nPad, rows, padRule, pl.shellKg, pl.nMapped, pl.nPad, outU,
                                 hull ? fmt::format("; her disk outline ver {}", hullVer) : std::string("; NO outline yet - his sculpt's place"),
                                 pl.nMapped ? fmt::format(", shifts {:+.2f} .. {:+.2f} u along their axes", tLo, tHi) : std::string(),
                                 c.nJoint, c.nRod, HomeText(r), dressed ? "dressed" : "not dressed yet", g[s].k, slot,
                                 c.built ? bTxt(c.bone, "no move, no turn") : std::string("-"),
                                 c.rearOn ? bTxt(c.rear, "(0 -2.31 0), no turn") + fmt::format(", driven by the down-facing pads (rows {}) x hbFoldGain", downs)
                                          : (rearAsk ? std::string("no NPC RearThigh bone - CBPC keeps nothing there") : std::string("hbRearThigh 0 - CBPC keeps her fold")),
                                 pl.swapped ? fmt::format(" | {} pad(s) read surface-first", pl.swapped) : std::string(), OwnBuildText(c, ownSkin, sizeU[s]));
                    if (ownSkin) OwnRoomLog(r, s);
                    if (c.built && c.v2) V2BuildLog(r, s);
                }
            return true;
        }

        struct BodyState { float R[9]{}, P[3]{}, v[3]{}, w[3]{}; bool ok{ false }; };
        bool ReadBody(void* a_bhk, BodyState& o) {
            void* hk = a_bhk ? E::HkOf(a_bhk) : nullptr;
            o.ok = hk && E::BodyTransform(hk, o.R, o.P) && E::GetVelocity(hk, o.v, o.w) && M::Finite3(o.P) && M::Finite3(o.v);
            return o.ok;
        }
        void PlaceAtRest(Rig& r, Cheek& c, const float RA[9], const float PA[3], const float a_vM[3]) {
            float q[4];
            E::QuatFromRot(RA, q);
            const float zero[3] = { 0.f, 0.f, 0.f };
            auto put = [&](void* a_bhk, const float a_local[3]) {
                void* hk = a_bhk ? E::HkOf(a_bhk) : nullptr;
                if (!hk) return;
                float o[3], u[3], m[3];
                M::MulV(RA, a_local, o);
                for (int k = 0; k < 3; ++k) u[k] = PA[k] + o[k];
                ToHome(r, u, m);
                E::SetPose(hk, m, q);
                E::SetVelocity(hk, a_vM, zero);
            };
            put(c.mass, c.plan.c);
            if (c.anchor) put(c.anchor, c.plan.c);
            for (int i = 0; i < c.plan.nPad; ++i) put(c.shell[i], c.plan.sC[i]);
            for (int i = 0; c.inner && i < c.plan.nPad; ++i) put(c.innerB[i], c.ip.iC[i]);
            ++c.reseats;
        }

        void CarryBodies(Rig& r, const float Rc[9], const float tc[3]) {
            auto one = [&](void* a_bhk) {
                void* hk = a_bhk ? E::HkOf(a_bhk) : nullptr;
                if (!hk) return;
                float R[9], P[3], v[3], w[3];
                if (!E::BodyTransform(hk, R, P) || !E::GetVelocity(hk, v, w)) return;
                float u[3], u2[3], m[3], R2[9], v2[3], w2[3], q[4];
                FromHome(r, P, u);
                M::MulV(Rc, u, u2);
                for (int k = 0; k < 3; ++k) u2[k] += tc[k];
                ToHome(r, u2, m);
                M::MulM(Rc, R, R2);
                M::MulV(Rc, v, v2);
                M::MulV(Rc, w, w2);
                if (!M::Finite3(m) || !M::Finite3(v2) || !M::Finite3(w2)) return;
                E::QuatFromRot(R2, q);
                E::SetPose(hk, m, q);
                E::SetVelocity(hk, v2, w2);
            };
            for (auto& c : r.ck) {
                if (!c.built) continue;
                one(c.mass);
                one(c.anchor);
                for (int i = 0; i < c.plan.nPad; ++i) one(c.shell[i]);
                for (void* b : c.innerB) one(b);
            }
        }

        void FitRig(Rig& r) {
            if (!BlockerFitOn()) { WithdrawFit(r.id); r.fitSeq = 0; return; }
            GrabDiag::ButtBlockerPreView pv;
            if (!GrabDiag::ButtBlockerPre(r.id, pv) || pv.seq == r.fitSeq) return;
            r.fitSeq = pv.seq;
            FitPub      pub;
            const float roomU = BlockerRoomU();
            for (int s = 0; s < 2; ++s) {
                Cheek& c = r.ck[s];
                c.fitOk  = false;
                if (!c.built || !pv.ok[s][0] || !pv.ok[s][1] || !pv.ok[s][2] || !(pv.es > 0.f) || !std::isfinite(pv.es)) continue;
                M::Cap blk[3];
                for (int q = 0; q < 3; ++q) {
                    std::memcpy(blk[q].a, pv.a[s][q], sizeof blk[q].a);
                    std::memcpy(blk[q].b, pv.b[s][q], sizeof blk[q].b);
                    blk[q].r = pv.r[s][q];
                }
                if (!M::BlockerFit(c.plan, blk, s ? -1.f : 1.f, c.fitS, roomU, c.fit)) continue;
                c.fitOk     = true;
                pub.ok[s]   = c.fit.dx > 0.f;
                pub.x[s]    = c.fit.dx / pv.es;
            }
            const bool moved = PublishFit(r.id, pub, pv.es);
            if (moved) GrabDiag::ForceReDress(r.id);
            if (Log())
                for (int s = 0; s < 2; ++s) {
                    const Cheek& c = r.ck[s];
                    if (!c.fitOk) continue;
                    std::string probes;
                    for (int q = 0; q < M::kFitProbes; ++q)
                        probes += fmt::format("{}{} {}: first pad at {:.2f}, her upper blocker {}, her middle / lower {} -> room {} -> {}", q ? " | " : "", q ? "finger" : "palm",
                                              c.fit.use[q] ? "decides" : "(not hers)", c.fit.tPad[q],
                                              c.fit.tUp[q] < M::kHandNone ? fmt::format("{:.2f}", c.fit.tUp[q]) : std::string("not on its line"),
                                              c.fit.tOther[q] < M::kHandNone ? fmt::format("{:.2f}", c.fit.tOther[q]) : std::string("not on its line"),
                                              c.fit.roomBefore[q] < M::kHandNone ? fmt::format("{:+.2f}", c.fit.roomBefore[q]) : std::string("-"),
                                              c.fit.roomAfter[q] < M::kHandNone ? fmt::format("{:+.2f} u", c.fit.roomAfter[q]) : std::string("-"));
                    logger::info("HBUTT FIT {:08X} '{}' {} cheek: her Upper Butt blocker pulled {:.2f} u toward her hip at her size ({:.3f} u scale-free, es {:.3f}; "
                                 "hbBlockerRoomU {:.2f}) {} | the in-to-out pushes low in her cleft (her pads rows {}): {} | test-only",
                                 r.id, r.name, s ? "LEFT" : "RIGHT", c.fit.dx, c.fit.dx / pv.es, pv.es, roomU,
                                 moved ? "- CapFix re-dresses her" : "- unchanged (no re-dress)", RowsOf(c.plan), probes);
                }
        }

        void UnderRig(Rig& r) {
            const float u  = UnderInU();
            const bool  on = r.home != 0 && (r.ck[0].built || r.ck[1].built) && u != 0.f;
            if (!PublishUnder(r.id, on, u)) return;
            GrabDiag::ForceReDress(r.id);
            if (Log())
                logger::info("HBUTT UNDER {:08X} '{}': her thigh's Under Butt {} - CapFix re-dresses her | test-only", r.id, r.name,
                             on ? fmt::format("moved {:.2f} u into her thigh (scale-free, x her size; tilted 30 deg up her thigh toward her hip - hbUnderButtInU)", u)
                                : std::string("back at its place (her butt is not built here, or hbUnderButtInU 0)"));
        }

        bool SkinTouch(const Cheek& c, int i, const BodyState& m, const float mU[3], float a_nIn[3], float* a_depth) {
            const float rf    = ObjectHold::HandBoxIdxHalfT() / kU2M;
            const float reach = c.budgetU[i] > 0.f ? c.budgetU[i] : 1.f;
            bool        any   = false;
            for (int h = 0; h < 2; ++h)
                for (int b = 0; b < 4; ++b) {
                    float cw[3], tw[3], d[3], pa[3], pb[3], nIn[3], dep = 0.f;
                    if (!HandBox::BoxCenterWorldU(h, b, cw) || !HandBox::TipWorldU(h, b, tw)) continue;
                    M::Sub(cw, mU, d);
                    M::MulVT(m.R, d, pa);
                    M::Sub(tw, mU, d);
                    M::MulVT(m.R, d, pb);
                    if (!M::FingerOnSkin(pa, pb, rf, c.plan.rest[i], c.plan.sAx[i], c.plan.sHl[i], c.plan.sR[i], reach, c.ancM, c.ancNM, c.ancOk, kShells,
                                         kSkinSigU * (c.sizeU > 0.f ? c.sizeU : 1.f), kPatch0U * (c.sizeU > 0.f ? c.sizeU : 1.f),
                                         kPatch1U * (c.sizeU > 0.f ? c.sizeU : 1.f), nIn, &dep, nullptr)) continue;
                    if (!any || dep > *a_depth) {
                        *a_depth = dep;
                        for (int k = 0; k < 3; ++k) a_nIn[k] = nIn[k];
                        any = true;
                    }
                }
            return any;
        }

        struct FingerSet {
            int   n{ 0 };
            float c[8][3]{}, t[8][3]{};
        };
        struct TouchNow {
            bool  any{ false }, on[kShells]{};
            float n[kShells][3]{}, d[kShells]{};
        };
        FingerSet g_fingers;
        int       g_touchOnce = 0;
        void FingersNow(FingerSet& f) {
            f.n = 0;
            for (int h = 0; h < 2; ++h)
                for (int b = 0; b < 4; ++b)
                    if (HandBox::BoxCenterWorldU(h, b, f.c[f.n]) && HandBox::TipWorldU(h, b, f.t[f.n])) ++f.n;
        }

        void TouchAll(const FingerSet& f, const Cheek& c, const BodyState& m, const float mU[3], const BodyState* sh, TouchNow& o) {
            if (f.n == 0) return;
            const int   np = c.plan.nPad;
            const float rf = ObjectHold::HandBoxIdxHalfT() / kU2M;
            float       C[3]{};
            int         nAsk = 0;
            for (int i = 0; i < np; ++i) {
                if (!sh[i].ok || !c.ancOk[i]) continue;
                for (int k = 0; k < 3; ++k) C[k] += c.plan.rest[i][k];
                ++nAsk;
            }
            if (!nAsk) return;
            for (float& x : C) x /= static_cast<float>(nAsk);
            float bound = 0.f;
            for (int i = 0; i < np; ++i) {
                if (!sh[i].ok || !c.ancOk[i]) continue;
                float d[3];
                M::Sub(c.plan.rest[i], C, d);
                const float reach = c.budgetU[i] > 0.f ? c.budgetU[i] : 1.f;
                bound = (std::max)(bound, M::Len(d) + M::Len(c.plan.sAx[i]) * std::fabs(c.plan.sHl[i]) + c.plan.sR[i] + rf + reach);
            }
            bound += 0.01f;
            float pa[8][3], pb[8][3];
            int   nu = 0;
            for (int q = 0; q < f.n; ++q) {
                float d[3], a[3], b[3];
                M::Sub(f.c[q], mU, d);
                M::MulVT(m.R, d, a);
                M::Sub(f.t[q], mU, d);
                M::MulVT(m.R, d, b);
                float e[3], w[3];
                M::Sub(b, a, e);
                M::Sub(C, a, w);
                const float ee = M::Dot(e, e);
                float       t  = ee > 1e-12f ? M::Dot(e, w) / ee : 0.f;
                t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
                float s = 0.f;
                for (int k = 0; k < 3; ++k) {
                    const float x = w[k] - t * e[k];
                    s += x * x;
                }
                if (s > bound * bound) continue;
                std::memcpy(pa[nu], a, sizeof a);
                std::memcpy(pb[nu], b, sizeof b);
                ++nu;
            }
            if (!nu) return;
            for (int i = 0; i < np; ++i) {
                if (!sh[i].ok || !c.ancOk[i]) continue;
                const float reach = c.budgetU[i] > 0.f ? c.budgetU[i] : 1.f;
                bool        any   = false;
                for (int u = 0; u < nu; ++u) {
                    float nIn[3], dep = 0.f;
                    if (!M::FingerOnSkin(pa[u], pb[u], rf, c.plan.rest[i], c.plan.sAx[i], c.plan.sHl[i], c.plan.sR[i], reach, c.ancM, c.ancNM, c.ancOk, kShells,
                                         kSkinSigU * (c.sizeU > 0.f ? c.sizeU : 1.f), kPatch0U * (c.sizeU > 0.f ? c.sizeU : 1.f),
                                         kPatch1U * (c.sizeU > 0.f ? c.sizeU : 1.f), nIn, &dep, nullptr)) continue;
                    if (!any || dep > o.d[i]) {
                        o.d[i] = dep;
                        for (int k = 0; k < 3; ++k) o.n[i][k] = nIn[k];
                        any = true;
                    }
                }
                o.on[i] = any;
                o.any   = o.any || any;
            }
        }

        bool FingerAt(const TouchNow* tn, const Cheek& c, int i, const BodyState& m, const float mU[3], float a_nIn[3], float* a_depth) {
            if (!tn) return SkinTouch(c, i, m, mU, a_nIn, a_depth);
            const bool on = tn->on[i];
            if (g_touchOnce != 2) {
                if (on) {
                    for (int k = 0; k < 3; ++k) a_nIn[k] = tn->n[i][k];
                    *a_depth = tn->d[i];
                }
                return on;
            }
            const bool was = SkinTouch(c, i, m, mU, a_nIn, a_depth);
            const bool bad = was != on || (was && (std::memcmp(a_nIn, tn->n[i], sizeof tn->n[i]) != 0 || std::memcmp(a_depth, &tn->d[i], sizeof(float)) != 0));
            PerfCut::Count(PerfCut::kTouch, 1, bad ? 1 : 0, was ? 1 : 0);
            return was;
        }

        void RestLine(const Rig& r, const Cheek& c, const float RA[9], const float restU[3], const float mU[3], int a_row, int a_pad, float a_move, const float* a_a,
                      const float* a_b, const float* a_s, const float* a_o, const int* a_by) {
            int                 cls[6]{}, shells = 0, clamped = 0;
            const std::uint32_t owner = g_slotOwner[r.slot].load(std::memory_order_relaxed);
            const std::uint32_t pw = g_partWand.load(std::memory_order_relaxed), ph = g_partHead.load(std::memory_order_relaxed);
            for (int i = 0; i < c.plan.nPad; ++i) {
                if (c.clampWas[i]) ++clamped;
                auto* rb = static_cast<RE::hkpRigidBody*>(c.shell[i] ? E::HkOf(c.shell[i]) : nullptr);
                if (!rb) continue;
                bool any = false;
                for (const auto& en : rb->collidable.collisionEntries) {
                    const auto* pc = en.partner;
                    const auto  pv = reinterpret_cast<std::uintptr_t>(pc);
                    if (pv < 0x10000u || (pv & 7u) != 0u || pv > 0x00007FFFFFFFFFFFull) continue;
                    const std::uint32_t f = pc->broadPhaseHandle.collisionFilterInfo.filter, layer = f & 0x7Fu, part = (f >> 8) & 0x1Fu;
                    int k = 5;
                    if (layer == 56u && ((part >= 2u && part <= 6u) || (part != 0u && (part == pw || part == ph)))) k = 2;
                    else if (layer == 8u || layer == 32u || layer == 33u) k = (owner != 0u && (f >> 16) == owner) ? 0 : 1;
                    else if (layer == 1u || layer == 2u || layer == 3u || layer == 9u || layer == 13u || layer == 14u || layer == 17u) k = 3;
                    else if (layer == 4u || layer == 5u || layer == 10u || layer == 19u || layer == 20u || layer == 26u || layer == 28u) k = 4;
                    ++cls[k];
                    any = true;
                }
                if (any) ++shells;
            }
            float dU[3], dA[3];
            M::Sub(mU, restU, dU);
            M::MulVT(RA, dU, dA);
            const int   by  = a_row >= 0 ? a_by[a_row] : -1;
            std::string who = by >= 0 ? fmt::format("by {}", M::PadBand(c.plan, by)) : (by == -2 ? std::string("his finger") : std::string("none"));
            logger::info("HBUTT REST {:08X} '{}' {} f{} dt {:.1f} ms | mass side / up / out {:+.3f} / {:+.3f} / {:+.3f} u | bone moved most: {} {:.3f} u (its shell: slide {:+.3f}, "
                         "sink {:+.3f}, raise {:.3f} {}, own {:+.3f}) | on the clamp {} | touching: {} shell(s) - her arm {}, another's arm {}, his hand {}, seat {}, clutter {}, "
                         "other {} | test-only",
                         r.id, r.name, &c == &r.ck[1] ? "LEFT" : "RIGHT", g_frame, r.rtDt * 1000.f, dA[0], dA[2], -dA[1],
                         a_pad >= 0 ? M::PadBand(c.plan, a_pad) : "-", a_move, a_row >= 0 ? a_a[a_row] : 0.f, a_row >= 0 ? a_b[a_row] : 0.f, a_row >= 0 ? a_s[a_row] : 0.f, who,
                         a_row >= 0 ? a_o[a_row] : 0.f, clamped, shells, cls[0], cls[1], cls[2], cls[3], cls[4], cls[5]);
        }

        void CleftLine(Rig& r) {
            const Cheek& R = r.ck[0];
            const Cheek& L = r.ck[1];
            if (R.ctFrame != g_frame || L.ctFrame != g_frame || !R.ctOk || !L.ctOk) return;
            const float gap = R.ctX - L.ctX;
            const float dg  = r.ctGapFrame + 1 == g_frame ? gap - r.ctGap : 0.f;
            r.ctGap         = gap;
            r.ctGapFrame    = g_frame;
            logger::info("HBUTT CLEFT {:08X} '{}' f{} dt {:.1f} ms | her crack edges across her (+ = her right): R {:+.3f} (moved {:+.4f}) / L {:+.3f} (moved {:+.4f}) u, in-out "
                         "R {:+.3f} / L {:+.3f} | the line between them: gap {:+.3f} u, this frame {:+.4f} u (~{:.3f} u of line slide at a 10 deg crease) | mass side R {:+.3f} / L "
                         "{:+.3f} u | the crack shells' own slide R {:+.3f} / L {:+.3f} u | his finger on R {} / L {} | hbOwnCleftHold {:.2f}, hbCleftPair {} | test-only",
                         r.id, r.name, g_frame, r.rtDt * 1000.f, R.ctX, R.ctDx, L.ctX, L.ctDx, R.ctY, L.ctY, gap, dg, std::fabs(dg) * 5.671f, R.ctMass, L.ctMass, R.ctOwn,
                         L.ctOwn, R.ctTouch ? 1 : 0, L.ctTouch ? 1 : 0, CleftHold(), CleftPairOn() ? 1 : 0);
        }

        bool NeighbourPass(Rig& r, Cheek& c, const float RA[9], const float restU[3], const BodyState& m, const float mU[3], const BodyState* sh, const BodyState* a_in, int axial,
                           float g, float gl, float gt, float hip, float top, float rimHold, float a_share, M::Net& a_net, float* a_tgt, int* a_by, const TouchNow* tn) {

            if (tn && g_touchOnce != 2 && ShareTouchOnlyOn() && !tn->any) return false;
            if (!M::NetPlan(c.plan, a_net)) {
                if (!c.nbRefused && Log())
                    logger::info("HBUTT SHARE {:08X} '{}' {} cheek: no grid of his bone names on this plan - hbNeighbourShare not applied (B84's write) | test-only", r.id, r.name,
                                 &c == &r.ck[1] ? "LEFT" : "RIGHT");
                c.nbRefused = true;
                return false;
            }
            for (int i = 0; i < kShells; ++i) c.nbOwn[i] = 0.f;
            for (float& x : c.nbOwnS) x = 0.f;

            const bool touchOnly = ShareTouchOnlyOn();
            bool       fingerOn  = false;
            for (int i = 0; i < c.plan.nPad; ++i) {
                if (!sh[i].ok || !c.ancOk[i]) continue;
                const bool  isTop = M::PadTop(c.plan, i), isHip = M::PadHip(c.plan, i), isRim = M::PadRim(c.plan, i);
                const float gg = g * (isTop ? top : 1.f), ggl = gl * (isHip ? hip : 1.f) * (isRim ? rimHold : 1.f);
                float       sU[3]{}, iU[3]{}, aS = 0.f, bS = 0.f, s3 = 0.f, n3[3]{}, d3 = 0.f, Rrel[9], pRest[3], pM2[3];
                FromHome(r, sh[i].P, sU);
                const bool onInner = axial >= 2 && c.inner && a_in && a_in[i].ok;
                if (onInner) FromHome(r, a_in[i].P, iU);
                const bool t3 = axial == 3 && FingerAt(tn, c, i, m, mU, n3, &d3);
                if (touchOnly && !fingerOn) {
                    float nT[3], dT = 0.f;
                    fingerOn = t3 || (axial != 3 && c.ancOk[i] && FingerAt(tn, c, i, m, mU, nT, &dT));
                }
                if (axial == 3) {
                    if (!M::PadMotionSurface(onInner ? 2 : 1, RA, restU, m.R, mU, sh[i].R, sU, c.plan.rest[i], c.plan.sAx[i], c.plan.sHl[i] + c.plan.sR[i], c.outRoomU[i],
                                             M::kLeashOutU, onInner ? a_in[i].R : nullptr, onInner ? iU : nullptr, onInner ? c.ip.iRest[i] : nullptr,
                                             onInner ? c.ip.oRestI[i] : nullptr, c.inRoomU[i], M::kInnerOutU, gg, ggl, gt, t3, n3, d3, c.budgetU[i], Rrel, pRest, pM2,
                                             &aS, &bS, &s3)) continue;
                } else if (!M::PadMotionAxial(onInner ? 2 : 1, RA, restU, m.R, mU, sh[i].R, sU, c.plan.rest[i], c.plan.sAx[i], c.plan.sHl[i] + c.plan.sR[i], c.outRoomU[i],
                                              M::kLeashOutU, onInner ? a_in[i].R : nullptr, onInner ? iU : nullptr, onInner ? c.ip.iRest[i] : nullptr,
                                              onInner ? c.ip.oRestI[i] : nullptr, c.inRoomU[i], M::kInnerOutU, gg, ggl, gt, Rrel, pRest, pM2, &aS, &bS)) continue;
                const float nIn[3] = { -c.ancNM[i][0], -c.ancNM[i][1], -c.ancNM[i][2] };
                const float own    = t3 ? s3 : (aS + bS) * M::Dot(c.plan.sAx[i], nIn);
                c.nbOwn[i]         = std::isfinite(own) && own > 0.f ? own : 0.f;
                c.nbOwnS[i]        = std::isfinite(own) ? own : 0.f;
            }
            if (tn && g_touchOnce == 2 && touchOnly) PerfCut::Count(PerfCut::kTouch, 1, tn->any != fingerOn ? 1 : 0, 0, 1, 0, 2u);
            if (touchOnly && !fingerOn) return false;
            M::NeighbourShare(a_net, c.plan.nPad, c.nbOwn, a_share, a_tgt, a_by);
            return true;
        }

        void WriteOwn(Rig& r, Cheek& c, const float RA[9], const float restU[3], const BodyState& m, const float mU[3], const BodyState* sh, const float* dent,
                      const BodyState* a_in) {
            if (!c.ownAnchor || !c.ownAnchor->parent) return;
            const auto& t   = ObjectHold::g_tune;
            const float g   = OwnG(t.hbOwnGain), gl = OwnG(t.hbOwnGainLat), gt = OwnG(t.hbOwnTilt);
            const float hip = OwnHold(t.hbOwnHipHold, 0.4f), top = OwnHold(t.hbOwnTopHold, 0.6f);
            const float turn = OwnTurn();

            const int   axial   = c.v2 ? V2Axial() : 0;
            const float rimHold = c.v2 ? V2RimHold() : 1.f;

            const float nShare = axial >= 1 ? NeighbourShareK() : 0.f;
            float       nbT[kShells]{};
            int         nbBy[kShells];
            for (int& x : nbBy) x = -1;
            M::Net      nbNet;

            TouchNow    touch;
            const bool  once = g_touchOnce != 0 && axial >= 1 && (axial == 3 || Log() || (nShare > 0.f && ShareTouchOnlyOn()));
            if (once) TouchAll(g_fingers, c, m, mU, sh, touch);
            const TouchNow* const tn = once ? &touch : nullptr;
            const bool  nbOn = nShare > 0.f && NeighbourPass(r, c, RA, restU, m, mU, sh, a_in, axial, g, gl, gt, hip, top, rimHold, nShare, nbNet, nbT, nbBy, tn);

            const bool  shareSigned = nbOn && ShareSignedOn();
            const bool  rest        = c.v2 && Log() && RestTraceOn();
            bool        anyRaise = false, snapNow = false;
            float       raiseMax = 0.f, snapMax = 0.f, rtMax = 0.f;
            float       rtA[kShells]{}, rtB[kShells]{}, rtS[kShells]{}, rtO[kShells]{};
            int         rtBy[kShells], rtRow = -1;
            for (int& x : rtBy) x = -1;

            if (c.ownWrote) {
                bool moved = false;
                for (int row = 0; row < kShells && !moved; ++row) {
                    const auto& n = c.ownNode[row];
                    if (!n) continue;
                    const auto& l = n->local.translate;
                    moved = std::abs(l.x - c.ownW[row][0]) + std::abs(l.y - c.ownW[row][1]) + std::abs(l.z - c.ownW[row][2]) > 0.01f;
                }
                if (moved) ++c.ownOther;
            }

            const RE::NiTransform& pw = c.ownAnchor->parent->world;
            float                  RP[9];
            E::RotFromNi(pw.rotate, RP);
            const float TP[3] = { pw.translate.x, pw.translate.y, pw.translate.z };
            const float SP    = pw.scale * c.ownSlider;
            int         padOf[kShells];
            for (int& x : padOf) x = -1;
            for (int i = 0; i < c.plan.nPad; ++i) padOf[c.plan.row[i]] = i;
            static constexpr float kZero3[3] = { 0.f, 0.f, 0.f };
            bool                   touchNow = false;

            const float cleftHold = c.v2 ? CleftHold() : 1.f;
            const bool  cTrace    = c.v2 && Log() && CleftTraceOn();
            float       pairW[3]  = { 0.f, 0.f, 0.f };
            bool        pairOk    = false;
            if (c.v2 && CleftPairOn()) {
                const Cheek& o = r.ck[&c == &r.ck[0] ? 1 : 0];
                BodyState    mo;
                if (o.built && o.v2 && o.mass) ReadBody(o.mass, mo);
                if (o.built && o.v2 && o.mass && mo.ok) {
                    float mUo[3]{}, cs[3], co[3], dS[3], dO[3], aS3[3], aO3[3];
                    FromHome(r, mo.P, mUo);
                    M::MulV(RA, c.plan.c, cs);
                    M::MulV(RA, o.plan.c, co);
                    for (int k = 0; k < 3; ++k) {
                        dS[k] = mU[k] - restU[k];
                        dO[k] = mUo[k] - (restU[k] - cs[k] + co[k]);
                    }
                    M::MulVT(RA, dS, aS3);
                    M::MulVT(RA, dO, aO3);
                    const float e[3] = { 0.5f * (aS3[0] + aO3[0]) - aS3[0], 0.f, 0.f };
                    M::MulV(RA, e, pairW);
                    pairOk = M::Finite3(pairW);
                }
            }
            const bool  cleftAny = cleftHold != 1.f || pairOk || cTrace;
            float       ctSx = 0.f, ctSy = 0.f, ctSo = 0.f;
            int         ctN  = 0;
            float       ctOwnR[kShells]{};

            const float openK = c.v2 ? CleftOpenK() : 0.f;
            const float side  = &c == &r.ck[0] ? 1.f : -1.f;
            if (c.v2 && !c.cleftDone) {
                c.cleftDone = true;
                c.cleftN    = 0;
                for (int i = 0; i < c.plan.nPad && i < kShells; ++i) {
                    const float tx = c.plan.sC[i][0] + c.plan.sAx[i][0] * (c.plan.sHl[i] + c.plan.sR[i]);
                    const float p  = std::isfinite(tx) ? -side * tx : 0.f;
                    c.cleftPass[i] = p > 0.f ? p : 0.f;
                    if (c.cleftPass[i] > 0.f) ++c.cleftN;
                }
            }
            if (c.v2 && Log() && !c.cleftSaid && (openK > 0.f || cTrace)) {
                c.cleftSaid = true;
                std::string tl;
                for (int i = 0; i < c.plan.nPad && i < kShells; ++i)
                    if (c.cleftPass[i] > 0.f) tl += fmt::format("{}{} {:.2f}", tl.empty() ? "" : ", ", M::PadBand(c.plan, i), c.cleftPass[i]);
                logger::info("HBUTT CLEFTOPEN {:08X} '{}' {} cheek: her shells whose outermost tip stands PAST her midline on this skin (u): {} ({} of {}) | hbCleftOpen {:.2f}: {} | "
                             "the shells stay (the cheeks never collide) | test-only",
                             r.id, r.name, side > 0.f ? "RIGHT" : "LEFT", tl.empty() ? std::string("none - her crack is open") : tl, c.cleftN, c.plan.nPad, openK,
                             openK > 0.f ? fmt::format("each one's skin bone written {:.2f} x that AWAY from her midline", openK) : std::string("off - nothing moved"));
            }
            const float openW[3] = { RA[0] * side, RA[3] * side, RA[6] * side };
            for (int row = 0; row < kShells; ++row) {
                auto& n = c.ownNode[row];
                if (!n) continue;
                const int  i   = padOf[row];
                const bool has = i >= 0 && sh[i].ok;
                float      sU[3]{};
                if (has) FromHome(r, sh[i].P, sU);

                const bool  isTop = i >= 0 ? M::PadTop(c.plan, i) : M::TopBand(row), isHip = i >= 0 ? M::PadHip(c.plan, i) : M::OuterColumn(row);
                const bool  isRim = i >= 0 && M::PadRim(c.plan, i);
                const bool  isCleft = cleftAny && i >= 0 && PadCleft(c.plan, i);
                const float gg = g * (isTop ? top : 1.f), ggl = gl * (isHip ? hip : 1.f) * (isRim ? rimHold : 1.f) * (isCleft ? cleftHold : 1.f);
                float       Rrel[9], pRest[3], pM2[3], tipA[3]{};
                if (has)
                    for (int k = 0; k < 3; ++k) tipA[k] = c.plan.rest[i][k] + c.plan.sAx[i][k] * (c.plan.sHl[i] + c.plan.sR[i]);
                if (has && axial >= 1) {
                    const bool  onInner = axial >= 2 && c.inner && a_in && a_in[i].ok;
                    float       iU[3]{}, aS = 0.f, bS = 0.f;
                    if (onInner) FromHome(r, a_in[i].P, iU);

                    bool  t3 = false;
                    float n3[3]{}, d3 = 0.f, s3 = 0.f;
                    if ((axial == 3 || Log()) && c.ancOk[i]) t3 = FingerAt(tn, c, i, m, mU, n3, &d3);
                    const bool nbRaise = nbOn && nbBy[i] >= 0 && c.ancOk[i];

                    const float nbDepth = nbRaise ? ((shareSigned && c.nbOwnS[i] < 0.f) ? c.nbOwnS[i] + nShare * c.nbOwn[nbBy[i]] : nbT[i]) : 0.f;
                    if (nbRaise) {
                        float nIn[3];
                        for (int k = 0; k < 3; ++k) nIn[k] = (axial == 3 && t3) ? n3[k] : -c.ancNM[i][k];
                        if (!M::PadMotionSurface(onInner ? 2 : 1, RA, restU, m.R, mU, sh[i].R, sU, c.plan.rest[i], c.plan.sAx[i], c.plan.sHl[i] + c.plan.sR[i], c.outRoomU[i],
                                                 M::kLeashOutU, onInner ? a_in[i].R : nullptr, onInner ? iU : nullptr, onInner ? c.ip.iRest[i] : nullptr,
                                                 onInner ? c.ip.oRestI[i] : nullptr, c.inRoomU[i], M::kInnerOutU, gg, ggl, gt, true, nIn, nbDepth, c.budgetU[i], Rrel, pRest,
                                                 pM2, &aS, &bS, &s3)) continue;
                        if (Log()) {
                            anyRaise = true;
                            raiseMax = (std::max)(raiseMax, s3);
                            if (c.nbOwnS[i] <= -0.02f) { snapNow = true; snapMax = (std::max)(snapMax, -c.nbOwnS[i]); }
                        }
                        if (Log() && !c.shSaid) {
                            c.shSaid  = true;
                            int   nDep = 0;
                            float sum  = 0.f;
                            for (int q = 0; q < nbNet.n; ++q) {
                                const int o = nbNet.a[q] == i ? nbNet.b[q] : (nbNet.b[q] == i ? nbNet.a[q] : -1);
                                if (o >= 0 && c.nbOwn[o] > 0.f) { ++nDep; sum += nShare * c.nbOwn[o]; }
                            }
                            logger::info("HBUTT SHARE {:08X} '{}' {} cheek: shell {} moved {:.2f} u = hbNeighbourShare {:.2f} x its most depressed neighbour {} ({:.2f} u) - "
                                         "its own {:.2f} u | NOT ADDED: {} neighbour(s) depressed, their shares would sum to {:.2f} u | its budget {:.2f} u{} | test-only",
                                         r.id, r.name, &c == &r.ck[1] ? "LEFT" : "RIGHT", M::PadBand(c.plan, i), s3, nShare, M::PadBand(c.plan, nbBy[i]),
                                         c.nbOwn[nbBy[i]], c.nbOwn[i], nDep, sum, c.budgetU[i],
                                         shareSigned ? fmt::format(" | hbShareSigned 1: its own signed move {:+.2f} u - the raise ADDED to it", c.nbOwnS[i]) : std::string());
                        }
                    } else
                    if (axial == 3) {
                        if (!M::PadMotionSurface(onInner ? 2 : 1, RA, restU, m.R, mU, sh[i].R, sU, c.plan.rest[i], c.plan.sAx[i], c.plan.sHl[i] + c.plan.sR[i], c.outRoomU[i],
                                                 M::kLeashOutU, onInner ? a_in[i].R : nullptr, onInner ? iU : nullptr, onInner ? c.ip.iRest[i] : nullptr,
                                                 onInner ? c.ip.oRestI[i] : nullptr, c.inRoomU[i], M::kInnerOutU, gg, ggl, gt, t3, n3, d3, c.budgetU[i], Rrel, pRest, pM2,
                                                 &aS, &bS, &s3)) continue;
                    } else if (!M::PadMotionAxial(onInner ? 2 : 1, RA, restU, m.R, mU, sh[i].R, sU, c.plan.rest[i], c.plan.sAx[i], c.plan.sHl[i] + c.plan.sR[i], c.outRoomU[i],
                                           M::kLeashOutU, onInner ? a_in[i].R : nullptr, onInner ? iU : nullptr, onInner ? c.ip.iRest[i] : nullptr,
                                           onInner ? c.ip.oRestI[i] : nullptr, c.inRoomU[i], M::kInnerOutU, gg, ggl, gt, Rrel, pRest, pM2, &aS, &bS)) continue;
                    if (Log() && t3) {
                        touchNow   = true;
                        const float loc = std::fabs(aS + bS) + (axial == 3 ? s3 : 0.f);
                        if (!c.tchSaid && loc >= 0.05f) {
                            c.tchSaid = true;
                            logger::info("HBUTT TOUCH {:08X} '{}' {} cheek: shell {} (g {:.2f}) - his fingertip {:.2f} u under her skin (along her normal there) when its skin "
                                         "first moved {:.2f} u (hbOwnAxial {}: {}) | its budget {:.2f} u | test-only",
                                         r.id, r.name, &c == &r.ck[1] ? "LEFT" : "RIGHT", M::PadBand(c.plan, i), c.plan.grad[i], d3, loc, axial,
                                         axial == 3 ? "along her skin" : "along its own axis", c.budgetU[i]);
                        }
                    }
                    if (Log()) {
                        const int ca = M::PadClass(c.plan, i);
                        c.axA[ca] = (std::max)(c.axA[ca], std::fabs(aS));
                        c.axB[ca] = (std::max)(c.axB[ca], -bS);
                        const bool clampNow = aS <= -c.outRoomU[i] || (onInner && bS <= -c.inRoomU[i]);
                        if (clampNow) ++c.axClamped;
                        if (clampNow != c.clampWas[i]) { ++c.axFlip; ++c.axFlipN[i]; c.clampWas[i] = clampNow; }
                    }
                    if (rest) { rtA[row] = aS; rtB[row] = bS; rtS[row] = s3; rtO[row] = aS + bS; rtBy[row] = nbRaise ? nbBy[i] : (t3 ? -2 : -1); }
                    if (cTrace) ctOwnR[row] = aS + bS;
                } else if (!M::PadMotion(RA, restU, m.R, mU, has, has ? sh[i].R : kIdent, sU, has ? c.plan.rest[i] : kZero3, gg, ggl, gt, Rrel, pRest, pM2, turn,
                                         has ? tipA : nullptr)) continue;
                if (pairOk && isCleft)
                    for (int k = 0; k < 3; ++k) pM2[k] += pairW[k] * ggl;
                if (openK > 0.f && i >= 0 && c.cleftPass[i] > 0.f)
                    for (int k = 0; k < 3; ++k) pM2[k] += openW[k] * (openK * c.cleftPass[i]);
                float LR[9], LT[3], LS = 1.f;
                if (!M::BoneLocal(RP, TP, SP, kIdent, c.ownRest[row], 1.f, Rrel, pRest, pM2, 1.f, LR, LT, &LS)) continue;
                if (cTrace && isCleft) {
                    float wl[3], w[3], xa[3];
                    M::MulV(RP, LT, wl);
                    for (int k = 0; k < 3; ++k) w[k] = TP[k] + SP * wl[k];
                    M::MulVT(RA, w, xa);
                    ctSx += xa[0];
                    ctSy += xa[1];
                    ctSo += ctOwnR[row];
                    ++ctN;
                }
                E::NiFromRot(LR, n->local.rotate);
                n->local.translate = RE::NiPoint3(LT[0], LT[1], LT[2]);
                n->local.scale     = LS;
                if (rest) {
                    const float dd[3] = { LT[0] - c.ownW[row][0], LT[1] - c.ownW[row][1], LT[2] - c.ownW[row][2] };
                    const float dl    = M::Len(dd);
                    if (dl > rtMax) { rtMax = dl; rtRow = row; }
                }
                for (int k = 0; k < 3; ++k) c.ownW[row][k] = LT[k];
                if (Log()) {
                    const int   cls  = i >= 0 ? M::PadClass(c.plan, i) : M::ClassOf(row);
                    const float d[3] = { LT[0] - c.ownRest[row][0], LT[1] - c.ownRest[row][1], LT[2] - c.ownRest[row][2] };
                    c.ownMove[cls]   = (std::max)(c.ownMove[cls], M::Len(d));
                    if (has) c.ownDent[cls] = (std::max)(c.ownDent[cls], dent[i]);
                    if (has) {
                        float tR[3], tN[3], nW[3], a1[3];
                        M::MulV(RA, tipA, a1);
                        for (int k = 0; k < 3; ++k) tR[k] = restU[k] + a1[k];
                        M::MulV(sh[i].R, c.plan.sAx[i], nW);
                        for (int k = 0; k < 3; ++k) tN[k] = sU[k] + nW[k] * (c.plan.sHl[i] + c.plan.sR[i]);
                        const float out = M::PieceOutside(Rrel, pRest, pM2, tR, tN, nW);
                        if (std::isfinite(out)) {
                            float& mx = isHip ? c.outOuterU : (isTop ? c.outTopU : c.outRestU);
                            mx        = (std::max)(mx, out);
                        }
                    }
                }
            }
            E::NiFromRot(kIdent, c.ownAnchor->local.rotate);
            c.ownAnchor->local.translate = RE::NiPoint3(0.f, 0.f, 0.f);
            c.ownAnchor->local.scale     = c.ownSlider;
            RE::NiUpdateData ud{};
            c.ownAnchor->UpdateDownwardPass(ud, 0);
            if (!touchNow) c.tchSaid = false;

            if ((!touchNow && !anyRaise) || (touchNow && !c.shTouchWas)) c.shSaid = false;
            c.shTouchWas = touchNow;
            if (anyRaise) {
                ++c.shRaiseFr;
                if (!touchNow) { ++c.shRestFr; c.shRestMaxU = (std::max)(c.shRestMaxU, raiseMax); }
            }
            if (snapNow) { ++c.shSnapFr; c.shSnapMaxU = (std::max)(c.shSnapMaxU, snapMax); }
            if (rest && !touchNow) RestLine(r, c, RA, restU, mU, rtRow, rtRow >= 0 ? padOf[rtRow] : -1, rtMax, rtA, rtB, rtS, rtO, rtBy);
            if (cTrace) {
                float dU[3], dA[3];
                M::Sub(mU, restU, dU);
                M::MulVT(RA, dU, dA);
                const float x = ctN > 0 ? ctSx / static_cast<float>(ctN) : 0.f;
                c.ctDx    = (c.ctOk && ctN > 0 && c.ctFrame + 1 == g_frame) ? x - c.ctX : 0.f;
                c.ctOk    = ctN > 0;
                c.ctX     = x;
                c.ctY     = ctN > 0 ? ctSy / static_cast<float>(ctN) : 0.f;
                c.ctOwn   = ctN > 0 ? ctSo / static_cast<float>(ctN) : 0.f;
                c.ctMass  = dA[0];
                c.ctTouch = touchNow;
                c.ctFrame = g_frame;
                if (&c == &r.ck[1]) CleftLine(r);
            }
            c.ownWrote = true;
            if (Log() && axial >= 1) ++c.axFrames;
        }

        void DeepSolveRig(Rig& r, int a_mode) {
            GrabDiag::ButtBlockerPreView pv;
            if (!GrabDiag::ButtBlockerPre(r.id, pv) || !(pv.es > 0.f) || !std::isfinite(pv.es)) return;
            if (r.deepMode == a_mode && pv.seq == r.deepSeq) return;
            r.deepMode = a_mode;
            r.deepSeq  = pv.seq;
            r.deepEs   = pv.es;
            M::DeepIn in[M::kDeepMax]{};
            int       n = 0;
            M::Cap    blk[2][3]{};
            for (int s = 0; s < 2; ++s)
                for (int q = 0; q < 3; ++q) {
                    std::memcpy(blk[s][q].a, pv.a[s][q], sizeof blk[s][q].a);
                    std::memcpy(blk[s][q].b, pv.b[s][q], sizeof blk[s][q].b);
                    blk[s][q].r = pv.r[s][q];
                }
            for (int s = 0; s < 2; ++s) {
                const Cheek& c = r.ck[s];
                if (!pv.ok[s][0] || !pv.ok[s][1] || !pv.ok[s][2]) continue;
                for (int i = 0; i < c.plan.nPad && n < M::kDeepMax; ++i) {
                    if (M::PadHip(c.plan, i) || !(c.budgetU[i] > 0.f)) continue;
                    M::DeepIn& d = in[n++];
                    for (int k = 0; k < 3; ++k) {
                        d.tip[k] = c.plan.sC[i][k] + c.plan.sAx[i][k] * (c.plan.sHl[i] + c.plan.sR[i]);
                        d.in[k]  = -c.plan.sAx[i][k];
                    }
                    d.budget = c.budgetU[i];
                    d.side   = s;
                }
            }
            const auto t0 = std::chrono::steady_clock::now();
            M::DeepSolve(in, n, blk, a_mode, -3.f * pv.es, 4.f * pv.es, 0.1f * pv.es, r.deepOut);
            const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            if (Log()) {
                const float fx[2] = { F(ObjectHold::g_tune.hbBlockerDeepMidU, 1.2f), F(ObjectHold::g_tune.hbBlockerDeepLowU, 2.f) };
                const char* nm[2] = { "Middle", "Lower" };
                std::string t;
                for (int b = 0; b < 2; ++b) {
                    const M::DeepOut& o = r.deepOut;
                    t += fmt::format(" | {} ", nm[b]);
                    t += o.ok[b] ? fmt::format("{:+.2f} u at her size ({:+.3f} scale-free; B86's fixed {:.2f}) over {} shell(s): the {} of room - budget {:+.2f} -> {:+.2f} u",
                                               o.dy[b], o.dy[b] / pv.es, fx[b] * pv.es, o.n[b], a_mode == 2 ? "largest" : "median", o.before[b], o.after[b])
                                 : fmt::format("NOT solved ({}; {} shell(s)) - B86's fixed {:.2f} u stands", o.why[b] ? o.why[b] : "?", o.n[b], fx[b]);
                }
                logger::info("HBUTT DEEPSOLVE {:08X} '{}': hbDeepSolve {} ({}) on her shells as placed (hbSkinComposed {}) and CapFix's record of her blockers (es {:.3f}){} | "
                             "{} shell(s) (the hip column left to the EDGE), {} evaluation(s), {:.0f} us on the main thread | test-only",
                             r.id, r.name, a_mode, a_mode == 2 ? "no push past any budget" : "his hand stops at the shells' max dent on the median", SkinComposedOn() ? 1 : 0,
                             pv.es, t, n, r.deepOut.evals, us);
            }
        }

        void DeepRig(Rig& r) {
            const bool own = r.home != 0 && r.ck[0].built && r.ck[1].built && r.ck[0].own && r.ck[1].own && r.ck[0].ownSoft && r.ck[1].ownSoft;
            bool       on  = false;
            float      mid = 0.f, low = 0.f;
            if (own && DeepOn()) {
                mid = F(ObjectHold::g_tune.hbBlockerDeepMidU, 1.2f);
                low = F(ObjectHold::g_tune.hbBlockerDeepLowU, 2.f);

                const int dm = DeepSolveMode();
                if (dm > 0 && r.ck[0].v2 && r.ck[1].v2) {
                    DeepSolveRig(r, dm);
                    if (r.deepMode == dm && r.deepEs > 0.f) {
                        if (r.deepOut.ok[0]) mid = r.deepOut.dy[0] / r.deepEs;
                        if (r.deepOut.ok[1]) low = r.deepOut.dy[1] / r.deepEs;
                    }
                }
                on  = mid != 0.f || low != 0.f;
            }
            if (!own || !DeepOn() || DeepSolveMode() == 0 || !r.ck[0].v2 || !r.ck[1].v2) r.deepMode = 0;
            if (!PublishDeep(r.id, on, mid, low)) return;
            GrabDiag::ForceReDress(r.id);
            if (Log()) {
                logger::info("HBUTT DEEP {:08X} '{}': her Middle / Lower Butt blockers {} - CapFix re-dresses her | test-only", r.id, r.name,
                             on ? fmt::format("{:.2f} / {:.2f} u deeper into her (scale-free, x her size; hbBlockerDeep 1)", mid, low)
                                : std::string("back at their place (her own-skin butt is not built with soft joints on both cheeks, or hbBlockerDeep 0)"));
                for (int s = 0; s < 2; ++s) OwnRoomLog(r, s);
            }
        }

        void EdgeRig(Rig& r) {
            const bool v2 = r.home != 0 && r.ck[0].built && r.ck[1].built && r.ck[0].v2 && r.ck[1].v2;
            const bool on = v2 && EdgeOn() && (r.ck[0].nTop + r.ck[0].nHip + r.ck[1].nTop + r.ck[1].nHip) > 0;
            if (!on) {
                if (PublishEdge(r.id, false, {})) GrabDiag::ForceReDress(r.id);
                r.edgeSeq = 0;
                return;
            }
            GrabDiag::ButtBlockerPreView pv;

            float      dNow[2] = { 0.f, 0.f };
            const bool dsOn    = DeepSolveMode() > 0;
            if (dsOn) {
                BlockerDeepOf(r.id, 1, &dNow[0]);
                BlockerDeepOf(r.id, 2, &dNow[1]);
            }
            const bool deepNew = dsOn && std::memcmp(dNow, r.edgeDeep, sizeof dNow) != 0;
            if (!GrabDiag::ButtBlockerPre(r.id, pv) || (pv.seq == r.edgeSeq && !deepNew) || !(pv.es > 0.f) || !std::isfinite(pv.es)) return;
            r.edgeSeq = pv.seq;
            std::memcpy(r.edgeDeep, dNow, sizeof dNow);
            std::array<float, 4> pub{};
            for (int s = 0; s < 2; ++s) {
                const Cheek& c = r.ck[s];
                r.edgeOk[s]    = false;
                if (!pv.ok[s][0] || !pv.ok[s][1] || !pv.ok[s][2]) continue;
                const float sx = s ? -1.f : 1.f;
                M::Cap      blk[3];
                for (int q = 0; q < 3; ++q) {
                    std::memcpy(blk[q].a, pv.a[s][q], sizeof blk[q].a);
                    std::memcpy(blk[q].b, pv.b[s][q], sizeof blk[q].b);
                    blk[q].r = pv.r[s][q];
                }
                float fx = 0.f, dy = 0.f;
                if (BlockerFitOf(r.id, s, &fx) && std::isfinite(fx)) {
                    blk[0].a[0] += sx * pv.es * fx;
                    blk[0].b[0] += sx * pv.es * fx;
                }
                for (int q = 1; q < 3; ++q)
                    if (BlockerDeepOf(r.id, q, &dy) && std::isfinite(dy)) { blk[q].a[1] += pv.es * dy; blk[q].b[1] += pv.es * dy; }
                const float tTop = GradOn() ? M::DentBudgetU(c.gTop, c.v2DentMax, DentTopS()) : 0.f;
                const float tHip = GradOn() ? M::DentBudgetU(c.gHip, c.v2DentMax, DentTopS()) : 0.f;
                static constexpr float kOut[3] = { 0.f, -1.f, 0.f };
                const int   endTop[1] = { -1 };
                const float dirHip[3] = { sx, 0.f, 0.f };
                const int   endHip[2] = { sx * blk[1].a[0] > sx * blk[1].b[0] ? 0 : 1, sx * blk[2].a[0] > sx * blk[2].b[0] ? 0 : 1 };
                const bool  okT = c.nTop >= 4 && M::EdgeSolve(c.zTop, c.nTop, &blk[0], 1, kOut, endTop, tTop, r.edgeTop[s]);
                const bool  okH = c.nHip >= 4 && M::EdgeSolve(c.zHip, c.nHip, &blk[1], 2, dirHip, endHip, tHip, r.edgeHip[s]);
                if (!okT) r.edgeTop[s] = M::EdgeOut{};
                if (!okH) r.edgeHip[s] = M::EdgeOut{};
                pub[static_cast<std::size_t>(s * 2 + 0)] = okT ? r.edgeTop[s].d / pv.es : 0.f;
                pub[static_cast<std::size_t>(s * 2 + 1)] = okH ? r.edgeHip[s].d / pv.es : 0.f;
                r.edgeOk[s] = okT || okH;
            }
            const bool any = pub[0] != 0.f || pub[1] != 0.f || pub[2] != 0.f || pub[3] != 0.f;
            const bool moved = PublishEdge(r.id, any, pub);
            if (moved) GrabDiag::ForceReDress(r.id);
            if (Log())
                for (int s = 0; s < 2; ++s)
                    logger::info("HBUTT EDGE {:08X} '{}' {}: {} | TOP ({} of her skin points): her Upper Butt OUT {:.2f} u - the 25 % room {:.2f} -> {:.2f} u (target {:.2f}: the top's "
                                 "budget, g {:.2f}) | HIP ({} points): her Middle / Lower hip end OUT {:.2f} u - {:.2f} -> {:.2f} u (target {:.2f}, g {:.2f}) | {} | test-only",
                                 r.id, r.name, s ? "LEFT" : "RIGHT", r.edgeOk[s] ? "her top / hip blockers at her skin edge (hbBlockerEdge 1)" : "NOT solved (no zone / no record)",
                                 r.edgeTop[s].n, r.edgeTop[s].d, r.edgeTop[s].before, r.edgeTop[s].after, r.edgeTop[s].target, r.ck[s].gTop, r.edgeHip[s].n,
                                 r.edgeHip[s].d, r.edgeHip[s].before, r.edgeHip[s].after, r.edgeHip[s].target, r.ck[s].gHip,
                                 moved ? "CapFix re-dresses her" : "unchanged (no re-dress)");
        }
        void FrameRig(Rig& r, RE::Actor* a, float a_dt, bool a_stepping, const M::Params& p) {
            float RA[9], PA[3], offR[9]{}, offP[3]{};
            bool  offOk = false;
            if (!AnchorPose(r, RA, PA, offR, offP, offOk)) { Teardown(r, true, false, "her anchor is gone"); return; }
            const bool longFrame = !(a_dt > 1e-4f) || a_dt > 0.1f;
            r.rtDt = a_dt;

            float LR[9]{}, LP[3]{};
            bool  lOk = false;
            float TR[9]{};
            bool  trOk = false;
            if (r.rootHold) {
                const RE::NiTransform& tw = r.rootHold->world;
                E::RotFromNi(tw.rotate, TR);
                const float TP[3] = { tw.translate.x, tw.translate.y, tw.translate.z };
                lOk = M::LOf(TR, TP, RA, PA, LR, LP);
                trOk = true;
                for (int k = 0; k < 9; ++k) trOk = trOk && std::isfinite(TR[k]);
            }
            if (IdleCarryOn())
                IbUpdate(r, a);
            else {
                IbClose(r, "hbIdleCarry 0");
                r.ibInit = false;
            }

            bool fullOn = false;
            if (StumbleCarryOn()) {
                const std::uint32_t se    = PushStep::StumbleEpoch(r.id);
                bool                newEp = false;
                if (!r.stInit) { r.stInit = true; r.stEpochSeen = se; }
                else if (se != r.stEpochSeen) {
                    r.stEpochSeen = se;
                    newEp         = true;
                    if (IdleCarryOn()) IbOpenStumble(r, se);
                }
                fullOn = M::StumblePop(r.stPending, newEp, trOk, TR, r.prevTROk, r.prevTR);
            } else {
                r.stInit    = false;
                r.stPending = false;
            }

            bool rdFull = false;
            if (RagdollCarryOn()) {
                const bool rag = a && a->IsInRagdollState();
                if (!r.rdInit) {
                    r.rdInit = true;
                    r.rdWas  = rag;
                } else {
                    if (r.rdWas && !rag) {
                        r.rdLeft = 2;
                        ++r.rdEdges;
                    }
                    r.rdWas = rag;
                }
                if (r.rdLeft > 0) {
                    --r.rdLeft;
                    rdFull = true;
                }
            } else {
                r.rdInit = false;
                r.rdLeft = 0;
            }
            M::CarryIn ci;
            std::memcpy(ci.RA, RA, sizeof RA);
            std::memcpy(ci.PA, PA, sizeof PA);
            ci.prevOk = r.prevOk;
            std::memcpy(ci.prevRA, r.prevRA, sizeof RA);
            std::memcpy(ci.prevPA, r.prevPA, sizeof PA);
            ci.offOn     = CarryOn();
            ci.offOk     = offOk;
            ci.prevOffOk = r.prevOffOk;
            std::memcpy(ci.offR, offR, sizeof offR);
            std::memcpy(ci.offP, offP, sizeof offP);
            std::memcpy(ci.prevOffR, r.prevOffR, sizeof offR);
            std::memcpy(ci.prevOffP, r.prevOffP, sizeof offP);
            ci.idleOn  = r.ibOpen;
            ci.lOk     = lOk;
            ci.prevLOk = r.prevLOk;
            std::memcpy(ci.LR, LR, sizeof LR);
            std::memcpy(ci.LP, LP, sizeof LP);
            std::memcpy(ci.prevLR, r.prevLR, sizeof LR);
            std::memcpy(ci.prevLP, r.prevLP, sizeof LP);
            ci.fullOn = fullOn || rdFull;
            M::CarryOut co;
            const int carried = M::FrameCarry(ci, co);
            if (carried) {
                std::memcpy(r.prevRA, co.prevRA, sizeof RA);
                std::memcpy(r.prevPA, co.prevPA, sizeof PA);
                if (carried == 3 && !fullOn) {
                    ++r.rdCarried;
                    r.rdMaxU   = (std::max)(r.rdMaxU, co.moveU);
                    r.rdMaxDeg = (std::max)(r.rdMaxDeg, co.turnDeg);
                    if (Log())
                        logger::info("HBUTT CARRY {:08X} '{}': her ragdoll ended - her whole anchor carried in this frame: {:.2f} u / {:.1f} deg (hbRagdollCarry 1; frame {} "
                                     "of the hand-back's 2: every body of her butt moved with her) | test-only",
                                     r.id, r.name, co.moveU, co.turnDeg, 2 - r.rdLeft);
                } else if (carried == 3) {
                    ++r.stCarried;
                    r.stMaxU   = (std::max)(r.stMaxU, co.moveU);
                    r.stMaxDeg = (std::max)(r.stMaxDeg, co.turnDeg);
                    if (Log())
                        logger::info("HBUTT STUMBLE {:08X} '{}': PPB's stumble turned her heading - her whole anchor carried in this frame: {:.2f} u / {:.1f} deg "
                                     "(every body of her butt moved with her; the window of her pose snap {}) | test-only",
                                     r.id, r.name, co.moveU, co.turnDeg, r.ibOpen ? "open" : "not open");
                } else if (carried == 1) {
                    ++r.carries;
                    r.carryMaxU   = (std::max)(r.carryMaxU, co.moveU);
                    r.carryMaxDeg = (std::max)(r.carryMaxDeg, co.turnDeg);
                } else {
                    ++r.ibFrames;
                    ++r.ibFramesWin;
                    r.ibMaxU   = (std::max)(r.ibMaxU, co.moveU);
                    r.ibMaxDeg = (std::max)(r.ibMaxDeg, co.turnDeg);
                    r.ibSumU  += co.moveU;
                }
            }

            const RE::ActorState* ast = a ? a->AsActorState() : nullptr;
            const bool sit = Log() && ast && ast->GetSitSleepState() == RE::SIT_SLEEP_STATE::kIsSitting;

            float wA[3] = { 0.f, 0.f, 0.f };
            bool  motionOk = r.prevOk && !longFrame;
            if (motionOk) {
                float dR[9], rv[3];
                M::MulMMT(RA, r.prevRA, dR);
                M::RotVec(dR, rv);
                for (int k = 0; k < 3; ++k) wA[k] = rv[k] / a_dt;
                motionOk = M::Finite3(wA);
            }
            WcBody::ButtRideIn ride{};
            const float gain = BoneGain();
            const float tiltGain = TiltGain();
            const float latGain  = LatGain();
            const float foldGain = FoldGain();
            const float spinHzF  = SpinDampHz();
            const auto t0 = std::chrono::steady_clock::now();
            {
                std::optional<E::WorldWriteLock> lock;
                if (r.home == 1) lock.emplace(r.world.get());
                if (carried) CarryBodies(r, co.Rc, co.tc);
                float gl = M::Len(r.gW);
                const float gDir[3] = { r.gW[0] / (gl > 0.f ? gl : 1.f), r.gW[1] / (gl > 0.f ? gl : 1.f), r.gW[2] / (gl > 0.f ? gl : 1.f) };
                for (int s = 0; s < 2; ++s) {
                    Cheek& c = r.ck[s];
                    if (!c.built) continue;

                    float o[3], restU[3], vRest[3] = { 0.f, 0.f, 0.f };
                    M::MulV(RA, c.plan.c, o);
                    for (int k = 0; k < 3; ++k) restU[k] = PA[k] + o[k];
                    if (motionOk) {
                        float op[3], prevU[3];
                        M::MulV(r.prevRA, c.plan.c, op);
                        for (int k = 0; k < 3; ++k) {
                            prevU[k] = r.prevPA[k] + op[k];
                            vRest[k] = (restU[k] - prevU[k]) * kU2M / a_dt;
                        }
                        if (!M::Finite3(vRest)) vRest[0] = vRest[1] = vRest[2] = 0.f;
                    }
                    if (!a_stepping) {
                        WriteRest(c);
                        PadsAtRest(r, c, RA, PA);
                        r.needReseat = true;
                        continue;
                    }
                    BodyState m;
                    ReadBody(c.mass, m);
                    float mU[3]{};
                    if (m.ok) FromHome(r, m.P, mU);
                    float dU[3];
                    M::Sub(mU, restU, dU);
                    const bool blow = !m.ok || !(M::Len(dU) <= ReseatU());
                    if (r.needReseat || longFrame || !motionOk || blow) {
                        PlaceAtRest(r, c, RA, PA, vRest);
                        WriteRest(c);
                        PadsAtRest(r, c, RA, PA);
                        if (blow && m.ok && Log())
                            logger::info("HBUTT RESEAT {:08X} '{}' {} cheek: the mass stood {:.1f} u from its rest (hbReseatU {:.0f}) - every body put back at rest",
                                         r.id, r.name, s ? "LEFT" : "RIGHT", M::Len(dU), ReseatU());
                        continue;
                    }
                    c.dispMaxU = (std::max)(c.dispMaxU, M::Len(dU));
                    c.lastDispU = M::Len(dU);
                    if (Log()) {
                        float dAx[3];
                        M::MulVT(RA, dU, dAx);
                        dAx[0] *= s ? -1.f : 1.f;
                        for (int k = 0; k < 3; ++k) {
                            c.axMin[k] = (std::min)(c.axMin[k], dAx[k]);
                            c.axMax[k] = (std::max)(c.axMax[k], dAx[k]);
                        }
                    }
                    if (r.ibOpen) r.ibMassMaxU = (std::max)(r.ibMassMaxU, c.lastDispU);

                    const int nP = c.plan.nPad;
                    float     dent[kShells]{}, down[kShells]{};
                    BodyState sh[kShells];
                    float     foldW[3] = { 0.f, 0.f, 0.f };
                    int       foldN    = 0;
                    int       kept     = 0;
                    for (int i = 0; i < nP; ++i) {
                        ReadBody(c.shell[i], sh[i]);
                        if (!sh[i].ok) continue;
                        float sU[3], ax[3], tip[3], rt[3], nW[3], rl[3];
                        FromHome(r, sh[i].P, sU);
                        M::MulV(sh[i].R, c.plan.sAx[i], ax);
                        kept += PadKeep(r, c, i, sU, ax) ? 1 : 0;
                        for (int k = 0; k < 3; ++k) tip[k] = sU[k] + ax[k] * c.plan.sHl[i];
                        for (int k = 0; k < 3; ++k) rl[k] = c.plan.rest[i][k] + c.plan.sAx[i][k] * c.plan.sHl[i];
                        M::MulV(m.R, rl, rt);
                        for (int k = 0; k < 3; ++k) rt[k] += mU[k];
                        M::MulV(m.R, c.plan.sAx[i], nW);
                        dent[i] = M::Dent(tip, rt, nW);
                        down[i] = M::DownOf(nW, gDir);
                        c.dentMaxU = (std::max)(c.dentMaxU, dent[i]);
                        if (Log() && dent[i] > c.padDentTopU) { c.padDentTopU = dent[i]; c.padDentTopRow = c.plan.row[i]; }
                        if (c.rearOn && c.plan.down[i]) {
                            float tr[3], ta[3];
                            for (int k = 0; k < 3; ++k) tr[k] = c.plan.sC[i][k] + c.plan.sAx[i][k] * c.plan.sHl[i];
                            M::MulV(RA, tr, ta);
                            for (int k = 0; k < 3; ++k) foldW[k] += tip[k] - (PA[k] + ta[k]);
                            ++foldN;
                        }
                    }
                    c.liveOk    = nP > 0 && kept == nP;
                    c.squash    = M::SquashOf(dent, down, nP, c.plan.rRef, p.squash);
                    c.squashMin = (std::min)(c.squashMin, c.squash);

                    if (Log() && c.nTether > 0) {
                        bool atL = false;
                        for (int i = 0; i < nP; ++i) {
                            if (!(c.tethL[i] > 0.f) || !sh[i].ok) continue;
                            float       sU[3], ax[3], tr[3], ta[3], d[3], q[3];
                            const float ext = c.plan.sHl[i] + c.plan.sR[i];
                            FromHome(r, sh[i].P, sU);
                            M::MulV(sh[i].R, c.plan.sAx[i], ax);
                            for (int k = 0; k < 3; ++k) tr[k] = c.plan.sC[i][k] + c.plan.sAx[i][k] * ext;
                            M::MulV(RA, tr, ta);
                            for (int k = 0; k < 3; ++k) d[k] = (sU[k] + ax[k] * ext) - (PA[k] + ta[k]);
                            M::MulVT(RA, d, q);
                            const float out = M::Dot(q, c.plan.sAx[i]);
                            if (out > c.tethL[i] - 0.03f) atL = true;
                            if (out > c.tethTopU) {
                                c.tethTopU   = out;
                                c.tethTopPad = i;
                            }
                        }
                        if (atL) ++c.tethAtLFr;
                        if (c.tBoxU > 0.f) {
                            float dA[3];
                            M::MulVT(RA, dU, dA);
                            const float sd = std::fabs(dA[0]), up = std::fabs(dA[2]), out = -dA[1];
                            c.tBoxSide = (std::max)(c.tBoxSide, sd);
                            c.tBoxUp   = (std::max)(c.tBoxUp, up);
                            c.tBoxOut  = (std::max)(c.tBoxOut, out);
                            if (sd > c.tBoxU - 0.03f || up > c.tBoxU - 0.03f || out > c.tBoxU - 0.03f) ++c.tBoxEdgeFr;
                        }
                    }

                    BodyState inS[kShells];
                    for (int i = 0; c.inner && i < nP; ++i) {
                        ReadBody(c.innerB[i], inS[i]);
                        if (!Log() || !inS[i].ok) continue;
                        float iU[3], d[3], q[3];
                        FromHome(r, inS[i].P, iU);
                        M::Sub(iU, mU, d);
                        M::MulVT(m.R, d, q);
                        for (int k = 0; k < 3; ++k) q[k] -= c.ip.iRest[i][k];
                        const int ca = M::PadClass(c.plan, i);
                        c.innerSink[ca] = (std::max)(c.innerSink[ca], -M::Dot(q, c.ip.iAx[i]));
                    }
                    if (sit) {
                        float dA[3];
                        M::MulVT(RA, dU, dA);
                        r.seatLiftMaxU  = (std::max)(r.seatLiftMaxU, dA[2]);
                        r.seatSquashMin = (std::min)(r.seatSquashMin, c.squash);
                        for (int i = 0; i < nP; ++i) {
                            if (!c.plan.down[i] || !sh[i].ok) continue;
                            r.seatDentMaxU = (std::max)(r.seatDentMaxU, dent[i]);
                            if (auto* rb = static_cast<RE::hkpRigidBody*>(E::HkOf(c.shell[i])))
                                r.seatPairsMax = (std::max)(r.seatPairsMax, static_cast<int>(rb->collidable.collisionEntries.size()));
                        }
                    }

                    float Rrel[9], RrelG[9], mUG[3], sqG = 1.f;
                    M::MulMMT(m.R, RA, Rrel);
                    M::GainMotion3(RA, Rrel, restU, mU, c.squash, gain, tiltGain, latGain, RrelG, mUG, &sqG);
                    if (c.bone.node && c.bone.node->parent && c.bone.restOk) {
                        CheckOther(c.bone);
                        const RE::NiTransform& pw = c.bone.node->parent->world;
                        float RP[9], TP[3] = { pw.translate.x, pw.translate.y, pw.translate.z };
                        E::RotFromNi(pw.rotate, RP);
                        float LR[9], LT[3], LS = 1.f;
                        if (M::BoneLocal(RP, TP, pw.scale, kIdent, kButtRestT, c.bone.ownScale, RrelG, restU, mUG, sqG, LR, LT, &LS)) PutBone(c.bone, LR, LT, LS, kButtRestT);
                    }

                    if (c.rearOn && foldN > 0 && c.rear.node && c.rear.node->parent && c.rear.restOk) {
                        CheckOther(c.rear);
                        for (int k = 0; k < 3; ++k) foldW[k] /= static_cast<float>(foldN);
                        const RE::NiTransform& pw = c.rear.node->parent->world;
                        float RP[9], LT[3];
                        E::RotFromNi(pw.rotate, RP);
                        if (M::RearLocal(RP, pw.scale, kRearRestT, foldW, foldGain, LT)) PutBone(c.rear, kIdent, LT, c.rear.ownScale, kRearRestT);
                    }

                    if (c.own) WriteOwn(r, c, RA, restU, m, mU, sh, dent, c.inner ? inS : nullptr);

                    {
                        float dA[3];
                        M::MulVT(RA, dU, dA);
                        ride.on[s] = true;
                        M::MulMT(RA, m.R, ride.Q[s]);
                        for (int k = 0; k < 3; ++k) {
                            ride.c[s][k] = c.plan.c[k];
                            ride.x[s][k] = c.plan.c[k] + dA[k];
                        }
                        ride.s[s] = c.squash;
                    }

                    if (c.v2 && c.wcFitOk && WcFitOn()) {
                        std::size_t j  = 0;
                        bool        ok = true;
                        const auto  put = [&](const float a_u[3]) {
                            float d[3], q[3];
                            for (int k = 0; k < 3; ++k) d[k] = a_u[k] - PA[k];
                            M::MulVT(RA, d, q);
                            ok = ok && M::Finite3(q) && j < c.wcPos.size();
                            if (j < c.wcPos.size()) c.wcPos[j++] = { q[0], q[1], q[2] };
                        };
                        put(mU);
                        for (int i = 0; c.inner && i < nP; ++i) {
                            float iU[3]{};
                            if (inS[i].ok) FromHome(r, inS[i].P, iU);
                            ok = ok && inS[i].ok;
                            put(iU);
                        }
                        for (int i = 0; i < nP; ++i) {
                            float sU2[3]{};
                            if (sh[i].ok) FromHome(r, sh[i].P, sU2);
                            ok = ok && sh[i].ok;
                            put(sU2);
                        }
                        if (ok && j == c.wcPos.size()) {

                            const bool cOnly = g_touchOnce != 0 && WcFitTurnFromMass();
                            double     cen[3]{};
                            const bool cenOk = cOnly && PpbBreast::ShapeMatch::Centre(c.wcRest, c.wcPos, c.wcVel.size(), cen);
                            float      Q[9]{}, x[3]{};
                            bool       fin = false;
                            if (cOnly && g_touchOnce != 2) {
                                fin = cenOk;
                                for (int k = 0; k < 3; ++k) { x[k] = static_cast<float>(cen[k]); fin = fin && std::isfinite(x[k]); }
                            } else {
                                PpbBreast::ShapeMatch::Solve(c.wcRest, c.wcPos, c.wcVel, 0.0, c.wcFit);
                                fin = c.wcFit.ok;
                                for (int k = 0; k < 9; ++k) { Q[k] = static_cast<float>(c.wcFit.R[k]); fin = fin && std::isfinite(Q[k]); }
                                for (int k = 0; k < 3; ++k) { x[k] = static_cast<float>(c.wcFit.c[k]); fin = fin && std::isfinite(x[k]); }
                                if (cOnly) {
                                    bool f2 = cenOk;
                                    for (int k = 0; k < 3; ++k) f2 = f2 && std::isfinite(static_cast<float>(cen[k]));
                                    PerfCut::Count(PerfCut::kTouch, 1, (f2 != fin || (fin && std::memcmp(cen, c.wcFit.c, sizeof cen) != 0)) ? 1 : 0, 0, 0, 1, 4u);
                                }
                            }
                            if (fin) {

                                const bool  turnM = WcFitTurnFromMass();
                                const float trust = WcFitTrustU() * c.sizeU;
                                if (!turnM) std::memcpy(ride.Q[s], Q, sizeof Q);
                                const float raw[3] = { x[0] - c.wcRestC[0], x[1] - c.wcRestC[1], x[2] - c.wcRestC[2] };
                                const float rawL   = M::Len(raw);
                                const bool  laid   = trust > 0.f && rawL > trust;
                                if (laid)
                                    for (int k = 0; k < 3; ++k) x[k] = c.wcRestC[k] + raw[k] * (trust / rawL);
                                for (int k = 0; k < 3; ++k) {
                                    ride.c[s][k] = c.wcRestC[k];
                                    ride.x[s][k] = x[k];
                                }
                                if (Log()) {
                                    const float dx[3] = { x[0] - c.wcRestC[0], x[1] - c.wcRestC[1], x[2] - c.wcRestC[2] };
                                    c.wcFitU   = (std::max)(c.wcFitU, M::Len(dx));
                                    c.wcFitDeg = (std::max)(c.wcFitDeg, M::AngleDeg(turnM ? ride.Q[s] : Q));
                                    if (turnM || trust > 0.f) {
                                        ++c.wcRideFr;
                                        if (laid) ++c.wcTrustFr;
                                        c.wcRawMaxU = (std::max)(c.wcRawMaxU, rawL);
                                    }
                                }
                            }
                        }
                    }

                    M::MassIn mi;
                    std::memcpy(mi.RA, RA, sizeof RA);
                    float restM[3];
                    ToHome(r, restU, restM);
                    std::memcpy(mi.pRestM, restM, sizeof restM);
                    std::memcpy(mi.vRestMS, vRest, sizeof vRest);
                    std::memcpy(mi.wAnchor, wA, sizeof wA);
                    std::memcpy(mi.gW, r.gW, sizeof r.gW);
                    std::memcpy(mi.pM, m.P, sizeof m.P);
                    std::memcpy(mi.vM, m.v, sizeof m.v);
                    std::memcpy(mi.wM, m.w, sizeof m.w);
                    std::memcpy(mi.RM, m.R, sizeof m.R);
                    mi.dt = a_dt;
                    mi.sx = s ? -1.f : 1.f;
                    M::MassOut mo;

                    const float firmU = FirmU();
                    M::Params   pf    = p;
                    if (firmU > 0.f) pf.firmM = firmU * c.sizeU * kU2M;

                    bool coreTouched = false;
                    if (c.inner && InnerCapsOn()) {
                        const int           bi = PpbBreast::MassCap::kButtBase + r.slot * 2 + s;
                        const std::uint32_t tb = (r.slot >= 0 && bi < PpbBreast::MassCap::kMaxMass) ? PpbBreast::MassCap::g_touchPrev[bi].load(std::memory_order_relaxed) : 0u;
                        coreTouched = (tb & PpbBreast::MassCap::kTouchAny) != 0u;
                        M::TouchZeta(pf, coreTouched, CoreTouchZeta());
                        if (Log()) {
                            if (coreTouched) ++c.innerTouchFr;
                            if (coreTouched && CoreTouchZeta() > 0.f) ++c.innerTzFr;
                        }
                    }
                    if (c.core) {
                        const int           bi = PpbBreast::MassCap::kButtBase + r.slot * 2 + s;
                        const std::uint32_t tb = (r.slot >= 0 && bi < PpbBreast::MassCap::kMaxMass) ? PpbBreast::MassCap::g_touchPrev[bi].load(std::memory_order_relaxed) : 0u;
                        coreTouched = (tb & PpbBreast::MassCap::kTouchAny) != 0u;
                        M::TouchZeta(pf, coreTouched, CoreTouchZeta());
                        if (Log()) {
                            ++c.coreFrames;
                            if (coreTouched) ++c.coreTouchFr;
                            if ((tb & PpbBreast::MassCap::kTouchBoth) == PpbBreast::MassCap::kTouchBoth) ++c.coreBothFr;
                            if (coreTouched && CoreTouchZeta() > 0.f) ++c.coreTzFr;
                        }
                    }
                    M::DriveMass(mi, pf, mo);

                    const float slip = c.own ? Slip() : 0.f;
                    float       slipGate = 0.f, slipRho = 0.f, slipCap = 0.f;
                    if (slip > 0.f) {
                        const auto& tk   = ObjectHold::g_tune;
                        const float pivS = SlipS(tk.hbSlipPivotS, 0.5f), capS = SlipS(tk.hbSlipCapS, 0.2f), bandS = SlipS(tk.hbSlipBandS, 0.15f);
                        if (Log()) c.slipEsMaxU = (std::max)(c.slipEsMaxU, std::sqrt(mo.e[0] * mo.e[0] + mo.e[2] * mo.e[2]) / kU2M);
                        float hp[3];
                        if (r.home == 2 && r.priv && c.sbU > 0.f && pivS > 0.f && capS > 0.f && bandS > 0.f &&
                            SB::HisHandNear(r.id, r.priv, restM, (c.reachU + 2.f) * kU2M, hp)) {
                            static constexpr float kOutA[3] = { 0.f, -1.f, 0.f };
                            float                  nW[3];
                            M::MulV(RA, kOutA, nW);
                            const float dv[3] = { hp[0] - restM[0], hp[1] - restM[1], hp[2] - restM[2] };
                            slipGate = M::HandGate(M::Dot(dv, nW), bandS * c.sbU * kU2M);
                            slipRho  = pivS * c.sbU * kU2M;
                            slipCap  = capS * c.sbU * kU2M;
                        }
                    }
                    if (slipGate > 0.f) {
                        const float dkM = M::DuckOf(std::sqrt(mo.e[0] * mo.e[0] + mo.e[2] * mo.e[2]), slipRho, slip, slipCap) * slipGate;
                        if (dkM > 0.f) {
                            mi.duckY = dkM;
                            M::DriveMass(mi, pf, mo);
                            if (Log()) c.slipDuckMU = (std::max)(c.slipDuckMU, dkM / kU2M);
                        }
                        if (Log()) {
                            ++c.slipFrames;
                            c.slipGateMax = (std::max)(c.slipGateMax, slipGate);
                        }
                    }
                    if (Log() && mo.firm > c.firmMax) {
                        c.firmMax = mo.firm;
                        c.firmAtU = std::sqrt(mo.e[0] * mo.e[0] + mo.e[1] * mo.e[1] + mo.e[2] * mo.e[2]) / kU2M;
                    }
                    if (!M::Finite3(mo.v) || !M::Finite3(mo.w)) { r.needReseat = true; continue; }
                    E::SetVelocity(E::HkOf(c.mass), mo.v, mo.w);

                    float vIn[kShells][3]{};

                    const float spinHz = c.v2 ? spinHzF : 0.f;
                    const bool  brake  = spinHz > 0.f;
                    const float kS     = M::SpinBrakeK(spinHz, a_dt);
                    float       wIn[kShells][3]{};
                    for (int i = 0; c.inner && i < nP; ++i) {
                        if (!inS[i].ok) continue;
                        float     restI[3];
                        M::Params pi  = p;
                        pi.shapeHz    = InnerHz(M::PadClass(c.plan, i));
                        pi.shapeZeta  = InnerZeta();
                        for (int k = 0; k < 3; ++k) restI[k] = c.ip.iRest[i][k] * kU2M;
                        M::DriveShell(m.P, m.R, mo.v, mo.w, restI, inS[i].P, inS[i].v, pi, a_dt, vIn[i]);
                        if (brake) M::SpinBrake(mo.w, inS[i].w, kS, wIn[i]);
                        if (M::Finite3(vIn[i])) E::SetVelocity(E::HkOf(c.innerB[i]), vIn[i], brake ? wIn[i] : inS[i].w);
                        else {
                            std::memcpy(vIn[i], inS[i].v, sizeof vIn[i]);
                            if (brake) std::memcpy(wIn[i], inS[i].w, sizeof wIn[i]);
                        }
                    }
                    for (int i = 0; i < nP; ++i) {
                        if (!sh[i].ok) continue;
                        float restM2[3], vS[3];
                        if (c.inner && inS[i].ok) {
                            for (int k = 0; k < 3; ++k) restM2[k] = c.ip.oRestI[i][k] * kU2M;
                            M::Params pc = p;
                            pc.shapeHz   = OwnShapeHz(M::PadClass(c.plan, i));
                            M::DriveShell(inS[i].P, inS[i].R, vIn[i], inS[i].w, restM2, sh[i].P, sh[i].v, pc, a_dt, vS);
                            float wS[3]{};
                            if (brake) M::SpinBrake(wIn[i], sh[i].w, kS, wS);
                            if (M::Finite3(vS)) E::SetVelocity(E::HkOf(c.shell[i]), vS, brake ? wS : sh[i].w);
                            continue;
                        }
                        for (int k = 0; k < 3; ++k) restM2[k] = c.plan.rest[i][k] * kU2M;
                        if (slipGate > 0.f) {
                            float rl[3], off[3], ax[3];
                            M::MulV(m.R, restM2, rl);
                            for (int k = 0; k < 3; ++k) off[k] = sh[i].P[k] - (m.P[k] + rl[k]);
                            M::MulV(m.R, c.plan.sAx[i], ax);
                            const float dk = M::DuckOf(M::SideErr(off, ax), slipRho, slip, slipCap) * slipGate;
                            if (dk > 0.f) {
                                for (int k = 0; k < 3; ++k) restM2[k] -= c.plan.sAx[i][k] * dk;
                                if (Log() && dk / kU2M > c.slipDuckSU) {
                                    c.slipDuckSU  = dk / kU2M;
                                    c.slipDuckRow = c.plan.row[i];
                                }
                            }
                        }
                        if (c.own) {
                            M::Params pc = p;
                            pc.shapeHz   = OwnShapeHz(M::PadClass(c.plan, i));
                            M::DriveShell(m.P, m.R, mo.v, mo.w, restM2, sh[i].P, sh[i].v, pc, a_dt, vS);
                        } else
                            M::DriveShell(m.P, m.R, mo.v, mo.w, restM2, sh[i].P, sh[i].v, p, a_dt, vS);
                        float wS[3]{};
                        if (brake) M::SpinBrake(mo.w, sh[i].w, kS, wS);
                        if (M::Finite3(vS)) E::SetVelocity(E::HkOf(c.shell[i]), vS, brake ? wS : sh[i].w);
                    }

                    if (c.v2 && c.inner && Log() && SpinTraceOn()) {
                        float spInMax = 0.f, spInSum = 0.f, spOutMax = 0.f, spOutSum = 0.f;
                        int   spInN = 0, spOutN = 0, spInAt = -1, spOutAt = -1;
                        for (int i = 0; i < nP; ++i) {
                            if (!inS[i].ok) continue;
                            float dw[3];
                            M::Sub(inS[i].w, m.w, dw);
                            const float wi = M::Len(dw);
                            spInSum += wi;
                            ++spInN;
                            if (spInAt < 0 || wi > spInMax) { spInMax = wi; spInAt = i; }
                            if (!sh[i].ok) continue;
                            M::Sub(sh[i].w, inS[i].w, dw);
                            const float wo = M::Len(dw);
                            spOutSum += wo;
                            ++spOutN;
                            if (spOutAt < 0 || wo > spOutMax) { spOutMax = wo; spOutAt = i; }
                        }
                        float spR[9], spTh[3];
                        M::MulMT(RA, m.R, spR);
                        M::RotVec(spR, spTh);
                        logger::info("HBUTT SPIN {:08X} '{}' {} f{} | inner vs her mass: max {:.2f} rad/s ({}), mean {:.2f} | outer vs its inner: max {:.2f} ({}), mean {:.2f} | "
                                     "the mass turned {:.2f} deg off her anchor | hbSpinDampHz {:.2f}, hbShellSpinDamp {:.2f} | test-only",
                                     r.id, r.name, s ? "LEFT" : "RIGHT", g_frame, spInMax, spInAt >= 0 ? M::PadBand(c.plan, spInAt) : "-", spInN ? spInSum / spInN : 0.f,
                                     spOutMax, spOutAt >= 0 ? M::PadBand(c.plan, spOutAt) : "-", spOutN ? spOutSum / spOutN : 0.f, M::Len(spTh) * 180.f / M::kPi, spinHz,
                                     ShellSpinDamp());
                    }

                    if (c.anchor) {
                        float qN[4];
                        E::QuatFromRot(RA, qN);
                        E::KeyframeTo(E::HkOf(c.anchor), restM, qN, 1.f / a_dt);
                        if (c.nRoot > 0) {
                            float      hp[3];
                            const bool nearH = coreTouched || (r.home == 2 && r.priv && SB::HisHandNear(r.id, r.priv, restM, (c.reachU + 2.f) * kU2M, hp));
                            const float want = nearH ? 0.f : CoreRootTie();
                            for (int i = 0; i < kShells; ++i)
                                if (c.rootMal[i] && c.rootStr[i] != want && E::SetTieStrength(c.rootMal[i], want)) c.rootStr[i] = want;
                            if (Log()) ++(nearH ? c.rootOffFr : c.rootHeldFr);
                        }
                    }
                }
            }
            if (a_stepping) r.needReseat = false;
            WcBody::ButtRide(r.id, ride);
            std::memcpy(r.prevRA, RA, sizeof RA);
            std::memcpy(r.prevPA, PA, sizeof PA);
            r.prevOk = true;
            std::memcpy(r.prevOffR, offR, sizeof offR);
            std::memcpy(r.prevOffP, offP, sizeof offP);
            r.prevOffOk = offOk;
            std::memcpy(r.prevLR, LR, sizeof LR);
            std::memcpy(r.prevLP, LP, sizeof LP);
            r.prevLOk = lOk;
            std::memcpy(r.prevTR, TR, sizeof TR);
            r.prevTROk = trOk;
            if (sit && (r.ck[0].built || r.ck[1].built)) ++r.sitFrames;
            r.driveUsSum += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            ++r.driveN;
            if (!a_stepping) ++r.frozenFrames;
            (void)a;
        }

        std::string BoneWindow(OutBone& b) {
            const std::string t = b.node ? fmt::format("{} written vs its rest: moved <= {:.2f} u, turned <= {:.1f} deg, scale x{:.3f} .. x{:.3f}, someone else moved it {} frame(s)",
                                                       b.name, b.moveMaxU, b.turnMaxDeg, b.sMin, b.sMax, b.other)
                                         : std::string("-");
            b.moveMaxU = b.turnMaxDeg = 0.f;
            b.sMin = b.sMax = 1.f;
            b.other = 0;
            return t;
        }
        void StatsLine(Rig& r) {
            if (!Log()) return;
            std::string cheeks;
            for (int s = 0; s < 2; ++s) {
                Cheek& c = r.ck[s];
                cheeks += fmt::format(" | {} {}: mass moved <= {:.2f} u, deepest dent {:.2f} u, squash >= {:.3f}, {} reseat(s) | {}{}", s ? "L" : "R",
                                      c.built ? "built" : "-", c.dispMaxU, c.dentMaxU, c.squashMin, c.reseats, BoneWindow(c.bone),
                                      c.rearOn ? " | " + BoneWindow(c.rear) : std::string());

                if (c.built)
                    cheeks += fmt::format(" | mass per axis: X {:+.2f} .. {:+.2f}, Y {:+.2f} .. {:+.2f}, Z {:+.2f} .. {:+.2f} u (X + toward her hip, Y + into her, Z + up) | "
                                          "the pad that dented most: {}", c.axMin[0], c.axMax[0], c.axMin[1], c.axMax[1], c.axMin[2], c.axMax[2],
                                          c.padDentTopRow >= 0 ? fmt::format("row {} ({:.2f} u)", c.padDentTopRow, c.padDentTopU) : std::string("none"));
                for (int k = 0; k < 3; ++k) c.axMin[k] = c.axMax[k] = 0.f;
                c.padDentTopU   = 0.f;
                c.padDentTopRow = -1;
                c.dispMaxU = c.dentMaxU = 0.f;
                c.squashMin = 1.f;
                c.reseats   = 0;
            }
            const auto& t = ObjectHold::g_tune;
            logger::info("HBUTT STATS {:08X} '{}': home {} | hbBoneGain {:.2f} (the move) | hbTiltGain {:.2f} (the turn) | hbSpringByE {:.0f} | side Hz lateral {:.2f} / "
                         "medial {:.2f} (hbHzLat {:.2f} / hbHzMed {:.2f}; 0 = hbHzSide {:.2f}) | hbCarry {:.0f}: carried {} time(s) (her COM offset re-measured) | "
                         "hbIdleCarry {:.0f}: idle-break window(s) {}, carried {} frame(s) | hbFoldGain {:.2f} | hbGainLat {:.2f} | hbPadRule {} | hbStumbleCarry {:.0f}: "
                         "carried {} (largest {:.2f} u / {:.1f} deg) | hbBlockerFit {:.0f}: her upper blocker pulled R {} / L {} | hbUnderButtInU {:.2f}: her thigh's "
                         "Under Butt {} | drive {:.1f} us / frame over {} frame(s), "
                         "{} frozen{}{}{}", r.id, r.name,
                         r.home == 2 ? "her breast's PCW" : (r.home == 3 ? "her RIGS' PCW" : (r.home == 1 ? "her GAME world" : "none")), BoneGain(), TiltGain(),
                         F(t.hbSpringByE, 1.f), F(t.hbHzLat, 0.f) > 0.f ? F(t.hbHzLat, 0.f) : F(t.hbHzSide, 3.5f), F(t.hbHzMed, 0.f) > 0.f ? F(t.hbHzMed, 0.f) : F(t.hbHzSide, 3.5f),
                         F(t.hbHzLat, 0.f), F(t.hbHzMed, 0.f), F(t.hbHzSide, 3.5f), F(t.hbCarry, 1.f), r.carries, F(t.hbIdleCarry, 1.f), r.ibWindows, r.ibFramesWin,
                         FoldGain(), LatGain(), PadRule(), F(t.hbStumbleCarry, 1.f), r.stCarried, r.stMaxU, r.stMaxDeg, F(t.hbBlockerFit, 1.f),
                         r.ck[0].fitOk ? fmt::format("{:.2f} u", r.ck[0].fit.dx) : std::string("-"), r.ck[1].fitOk ? fmt::format("{:.2f} u", r.ck[1].fit.dx) : std::string("-"),
                         UnderInU(), UnderOn(r.id) ? "moved into her thigh (published)" : "at its place",
                         r.driveN ? r.driveUsSum / r.driveN : 0.0, r.driveN, r.frozenFrames, cheeks,

                         (RagdollCarryOn() || r.rdCarried) ? fmt::format(" | hbRagdollCarry {:.0f}: her ragdoll ended {} time(s), hand-back frames carried {} (largest "
                                                                         "{:.2f} u / {:.1f} deg)", F(t.hbRagdollCarry, 0.f), r.rdEdges, r.rdCarried, r.rdMaxU,
                                                                         r.rdMaxDeg)
                                                           : std::string(),

                         (FirmU() > 0.f || r.ck[0].firmMax > 1.f || r.ck[1].firmMax > 1.f)
                             ? fmt::format(" | hbFirmU {:.2f}: her mass's springs up to x{:.2f} R (at its largest offset {:.2f} u) / x{:.2f} L ({:.2f} u)", FirmU(), r.ck[0].firmMax,
                                           r.ck[0].firmAtU, r.ck[1].firmMax, r.ck[1].firmAtU)
                             : std::string());
            for (auto& c : r.ck) {
                c.firmMax = 1.f;
                c.firmAtU = 0.f;
            }

            for (int s = 0; s < 2; ++s) {
                Cheek& c = r.ck[s];
                if (!c.built || !c.core || r.slot < 0) continue;
                const int bi = PpbBreast::MassCap::kButtBase + r.slot * 2 + s;
                if (bi >= PpbBreast::MassCap::kMaxMass) continue;
                auto&       C  = PpbBreast::MassCap::g_cnt[bi];
                const auto* tb = PpbBreast::MassCap::g_tabButt.load(std::memory_order_relaxed);
                const auto  pts = C.pts.exchange(0), hp = C.handPts.exchange(0), cp = C.capped.exchange(0), rc = C.recapped.exchange(0), rl = C.released.exchange(0);
                const auto  toi = C.toi.exchange(0), oe = C.otherEv.exchange(0), pp = C.pinchPts.exchange(0), fp = C.fingerPts.exchange(0);
                const auto  rn = C.ratioN.exchange(0), ro = C.ratioOver.exchange(0);
                const float ip = std::bit_cast<float>(C.impMaxBits[0].exchange(0)), iF = std::bit_cast<float>(C.impMaxBits[1].exchange(0));
                const float pImp = tb ? tb->pinchImp[bi] : 0.f, fImp = tb ? tb->fingerImp[bi] : 0.f;
                logger::info("HBUTT CORE {:08X} '{}' {} cheek: THE STIFF CORE (mass index {}) - {} frames, his hand on the mass {} fr (both hands {} fr), touch zeta {:.1f} "
                             "applied {} fr | points {} ({} with his hand copies), capped {} (re-capped {}), released {}, TOI {} + other events {} never written, pinch "
                             "points {}, fingertip points {} | codes now: pinch {} ({:.0f} N -> {:.4f} N s / substep), fingertip {} ({:.1f} N -> {:.4f} N s) at a {:.3f} ms "
                             "substep | the largest impulse / its cap: pinch {:.2f}, fingertip {:.2f}; reads above 1.005 x the cap {} of {} | quality {} (DEBRIS 2: no TOI "
                             "with his hand){} | test-only",
                             r.id, r.name, s ? "LEFT" : "RIGHT", bi, c.coreFrames, c.coreTouchFr, c.coreBothFr, CoreTouchZeta(), c.coreTzFr, pts, hp, cp, rc, rl, toi, oe, pp,
                             fp, tb ? tb->pinchCode[bi] : 0, tb ? tb->pinchN[bi] : 0.f, pImp, tb ? tb->fingerCode[bi] : 0, tb ? tb->fingerN[bi] : 0.f, fImp,
                             tb ? tb->dtSub[bi] * 1000.f : 0.f, pImp > 0.f ? ip / pImp : 0.f, fImp > 0.f ? iF / fImp : 0.f, ro, rn, c.coreQ,
                             c.nRoot ? fmt::format(" | TEST root ties ({}): held {} fr, let go {} fr (his hand near / the mass touched), strength {:.2f}", c.nRoot, c.rootHeldFr,
                                                   c.rootOffFr, CoreRootTie())
                                     : std::string());
                c.coreFrames = c.coreTouchFr = c.coreBothFr = c.coreTzFr = c.rootOffFr = c.rootHeldFr = 0;
            }

            for (int s = 0; s < 2; ++s) {
                Cheek& c = r.ck[s];
                if (!c.built || !c.own) continue;
                logger::info("HBUTT OWN {:08X} '{}' {} cheek: {} shells on PPB's own butt bones ({} joints) | soft / med / firm: deepest shell dent {:.2f} / {:.2f} / {:.2f} u, "
                             "largest bone move {:.2f} / {:.2f} / {:.2f} u, pad <-> patch at the build {:.2f} / {:.2f} / {:.2f} u | another writer moved a PPB_Bt bone {} "
                             "frame(s) | anchor scale {:.3f} | piece outside its skin (B80): outer column max {:.2f} u, top band max {:.2f} u, the rest max {:.2f} u (hbOwnHipHold {:.2f} / "
                             "hbOwnTopHold {:.2f}) | test-only",
                             r.id, r.name, s ? "LEFT" : "RIGHT", c.plan.nPad, c.ownSoft ? "soft + leashed" : "hard", c.ownDent[0], c.ownDent[1], c.ownDent[2], c.ownMove[0],
                             c.ownMove[1], c.ownMove[2], c.padPatch[0], c.padPatch[1], c.padPatch[2], c.ownOther, c.ownSlider, c.outOuterU, c.outTopU, c.outRestU,
                             OwnHold(t.hbOwnHipHold, 0.4f), OwnHold(t.hbOwnTopHold, 0.6f));
                for (int k = 0; k < 3; ++k) c.ownDent[k] = c.ownMove[k] = 0.f;
                c.ownOther = 0;
                c.outOuterU = c.outTopU = c.outRestU = 0.f;

                if (c.v2) {
                    logger::info("HBUTT AXIAL {:08X} '{}' {} cheek: hbOwnAxial {} ({}) - {} frame(s) | soft / med / firm: its slide along its own line max {:.2f} / {:.2f} / {:.2f} u, "
                                 "its inner's sink max {:.2f} / {:.2f} / {:.2f} u | {} frame(s) a clamp held (his max dent) | no turn, no sideways written | rim rows {} at "
                                 "hbOwnRimHold {:.2f} | test-only",
                                 r.id, r.name, s ? "LEFT" : "RIGHT", V2Axial(),
                                 V2Axial() == 2 ? (c.inner ? "the inner-layer write" : "asked 2, no inner layer: on the mass") : (V2Axial() == 1 ? "on the mass" : "hbOwnTurn as B81"),
                                 c.axFrames, c.axA[0], c.axA[1], c.axA[2], c.axB[0], c.axB[1], c.axB[2], c.axClamped, c.nRim, V2RimHold());
                    {
                        int top = -1;
                        for (int i = 0; i < c.plan.nPad; ++i)
                            if (c.axFlipN[i] > 0 && (top < 0 || c.axFlipN[i] > c.axFlipN[top])) top = i;
                        logger::info("HBUTT CLAMP {:08X} '{}' {} cheek (10 s): his max dent's clamp switched on / off {} time(s){} | the neighbour share raised a shell in {} "
                                     "frame(s), {} of them with no finger of his on this cheek (largest raise then {:.2f} u) | outward snaps {} frame(s) (a raised shell moving "
                                     "OUT >= 0.02 u - hbShareSigned {}: {}; largest {:.2f} u) | test-only",
                                     r.id, r.name, s ? "LEFT" : "RIGHT", c.axFlip,
                                     top >= 0 ? fmt::format(" (most: shell {} {} time(s))", M::PadBand(c.plan, top), c.axFlipN[top]) : std::string(), c.shRaiseFr, c.shRestFr,
                                     c.shRestMaxU, c.shSnapFr, ShareSignedOn() ? 1 : 0, ShareSignedOn() ? "its move kept, the raise added" : "B86: the raise erases that move",
                                     c.shSnapMaxU);
                        c.axFlip = c.shRaiseFr = c.shRestFr = c.shSnapFr = 0;
                        for (int& x : c.axFlipN) x = 0;
                        c.shRestMaxU = c.shSnapMaxU = 0.f;
                    }
                    if (c.inner)
                        logger::info("HBUTT INNER {:08X} '{}' {} cheek: THE INNER LAYER - inner sink on the mass max soft / med / firm {:.2f} / {:.2f} / {:.2f} u | his hand on an inner "
                                     "{} frame(s), touch zeta {:.1f} applied {} frame(s) | the World Collider's fit moved <= {:.2f} u / turned <= {:.1f} deg (hbWcFit {}){} | test-only",
                                     r.id, r.name, s ? "LEFT" : "RIGHT", c.innerSink[0], c.innerSink[1], c.innerSink[2], c.innerTouchFr, CoreTouchZeta(), c.innerTzFr,
                                     c.wcFitU, c.wcFitDeg, WcFitOn() ? 1 : 0, WcFitText(c));
                    else if (c.wcFitOk)
                        logger::info("HBUTT WCFIT {:08X} '{}' {} cheek: the World Collider's fit of the whole cheek moved <= {:.2f} u / turned <= {:.1f} deg (hbWcFit {}){} | test-only",
                                     r.id, r.name, s ? "LEFT" : "RIGHT", c.wcFitU, c.wcFitDeg, WcFitOn() ? 1 : 0, WcFitText(c));
                    for (int k = 0; k < 3; ++k) c.axA[k] = c.axB[k] = c.innerSink[k] = 0.f;
                    c.axFrames = c.axClamped = c.innerTouchFr = c.innerTzFr = 0;

                    if (c.nTether > 0) {
                        logger::info("HBUTT TETHER {:08X} '{}' {} cheek (10 s): his tether - shells at their L {} frame(s) (largest tip out past its rest {:.2f} u, row {}) | the "
                                     "cheek box at its edge {} frame(s) (the mass off its rest max side / up / out {:.2f} / {:.2f} / {:.2f} u; box {}) | test-only",
                                     r.id, r.name, s ? "LEFT" : "RIGHT", c.tethAtLFr, c.tethTopU, c.tethTopPad >= 0 ? M::PadBand(c.plan, c.tethTopPad) : "-", c.tBoxEdgeFr,
                                     c.tBoxSide, c.tBoxUp, c.tBoxOut, c.tBoxU > 0.f ? fmt::format("+-{:.2f} u", c.tBoxU) : std::string("none"));
                        c.tethAtLFr = c.tBoxEdgeFr = 0;
                        c.tethTopPad = -1;
                        c.tethTopU = c.tBoxSide = c.tBoxUp = c.tBoxOut = 0.f;
                    }
                    c.wcRideFr = c.wcTrustFr = 0;
                    c.wcRawMaxU = 0.f;
                    c.wcFitU = c.wcFitDeg = 0.f;
                }

                if (Slip() > 0.f || c.slipFrames > 0)
                    logger::info("HBUTT SLIP {:08X} '{}' {} cheek: hbSlip {:.2f} (pivot {:.2f} / cap {:.2f} / band {:.2f} x Sb {:.2f} u) - his hand in front {} frame(s) (gate max {:.2f}), "
                                 "the mass dragged sideways max {:.2f} u, ducked max {:.2f} u, a shell ducked max {:.2f} u (row {}), friction {:.2f}{} | test-only",
                                 r.id, r.name, s ? "LEFT" : "RIGHT", Slip(), SlipS(t.hbSlipPivotS, 0.5f), SlipS(t.hbSlipCapS, 0.2f), SlipS(t.hbSlipBandS, 0.15f), c.sbU,
                                 c.slipFrames, c.slipGateMax, c.slipEsMaxU, c.slipDuckMU, c.slipDuckSU, c.slipDuckRow >= 0 ? M::kRowBand[c.slipDuckRow] : "-",
                                 Clamp(F(t.hbFriction, 0.5f), 0.f, 2.f),
                                 r.home == 2 ? "" : " | NOT her breast's PCW: his hand is not read here - no duck (home 1 / 3)");
                c.slipFrames = c.slipDuckRow = 0;
                c.slipDuckRow = -1;
                c.slipGateMax = c.slipEsMaxU = c.slipDuckMU = c.slipDuckSU = 0.f;
            }

            if (r.carries)
                logger::info("HBUTT CARRY {:08X} '{}': her COM offset re-measured / glided {} time(s) in 10 s - each carried with her butt's bodies in that frame "
                             "(largest change {:.2f} u / {:.1f} deg) - never seen as her motion | test-only",
                             r.id, r.name, r.carries, r.carryMaxU, r.carryMaxDeg);

            if (r.sitFrames) {
                const int  room    = ObjectHold::RigWorldRoomLevel();
                const bool reached = r.seatPairsMax > 0 && r.seatDentMaxU > 0.05f;
                logger::info("HBUTT SEAT {:08X} '{}': she SAT {} frame(s) of the 10 s | her home {} - the seat there = {} | her DOWN-facing pads: partner pair(s) <= {} "
                             "(Havok agents: the seat's pieces, her own hands, his hand), deepest dent {:.2f} u, squash >= {:.3f}, the mass pushed up <= {:.2f} u | THE SEAT "
                             "REACHED HER BUTT: {} (yes = a down pad had a partner AND dented more than 0.05 u while she sat - his hands off her) | test-only",
                             r.id, r.name, r.sitFrames, HomeText(r),
                             r.home == 1 ? std::string("her game world's own furniture and ground")
                                         : (room >= 1 ? fmt::format("the room's pieces of her PCW (rigWorldRoom {})", room)
                                                      : std::string("NONE - her PCW holds no room (rigWorldRoom 0): no seat for her butt")),
                             r.seatPairsMax, r.seatDentMaxU, r.seatSquashMin, r.seatLiftMaxU, reached ? "YES" : "NO");
            }
            r.driveUsSum   = 0.0;
            r.driveN       = 0;
            r.frozenFrames = 0;
            r.carries      = 0;
            r.carryMaxU = r.carryMaxDeg = 0.f;
            r.ibWindows = r.ibFramesWin = 0;
            r.stCarried = 0;
            r.stMaxU = r.stMaxDeg = 0.f;
            r.rdCarried = r.rdEdges = 0;
            r.rdMaxU = r.rdMaxDeg = 0.f;
            r.sitFrames = r.seatPairsMax = 0;
            r.seatDentMaxU = r.seatLiftMaxU = 0.f;
            r.seatSquashMin = 1.f;
        }

        void CorePublish(const M::Params& a_p) {
            namespace MC = PpbBreast::MassCap;
            bool any = false;
            for (const auto& r : g_rigs)
                if (r->home == 2 && r->priv && r->slot >= 0)
                    for (const auto& c : r->ck) any = any || (c.built && c.core && c.mass) || (c.built && c.inner && InnerCapsOn());
            if (!any) { CoreUnpublish(); return; }
            const int nx = MC::g_curButt == 0 ? 1 : 0;
            MC::Tab&  t  = MC::g_bufButt[nx];
            std::memset(&t, 0, sizeof(t));
            auto put = [&](const void* a_hk, std::uint32_t a_v) {
                const std::uintptr_t p = reinterpret_cast<std::uintptr_t>(a_hk);
                if (!p || t.n >= MC::kMaxEntries) return;
                for (std::uint32_t i = MC::Slot(p);; i = (i + 1) & (MC::kSlots - 1)) {
                    if (t.key[i] == p) return;
                    if (t.key[i] == 0) { t.key[i] = p; t.val[i] = a_v; ++t.n; return; }
                }
            };
            for (const auto& r : g_rigs) {
                if (r->home != 2 || !r->priv || r->slot < 0) continue;
                bool has = false;
                for (int s = 0; s < 2; ++s) {
                    const Cheek& c = r->ck[s];
                    const bool   innerCap = c.built && c.inner && InnerCapsOn();
                    if (!innerCap && (!c.built || !c.core || !c.mass)) continue;
                    const int bi = MC::kButtBase + r->slot * 2 + s;
                    if (bi < MC::kButtBase || bi >= MC::kMaxMass) continue;
                    if (innerCap)
                        for (void* b : c.innerB) {
                            if (b) put(E::HkOf(b), MC::kKindMass | (static_cast<std::uint32_t>(bi) << 8));
                        }
                    else
                        put(E::HkOf(c.mass), MC::kKindMass | (static_cast<std::uint32_t>(bi) << 8));
                    t.world[bi]   = r->priv;
                    t.pinchN[bi]  = M::CorePinchN(CorePinchK(), innerCap ? c.ip.massKg : c.plan.massKg, a_p.hzIn, c.sbU * kU2M);
                    t.fingerN[bi] = CoreFingerN();
                    t.live |= 1ull << bi;
                    has = true;
                }
                if (!has) continue;
                SB::HandCopy hc[64];
                const int    nh = SB::HisHandCopies(r->id, r->priv, hc, 64);
                for (int i = 0; i < nh; ++i)
                    put(E::HkOf(hc[i].bhk), MC::kKindHand | (static_cast<std::uint32_t>(hc[i].hand) << 8) | (hc[i].box ? MC::kFingerBit : 0u));
            }
            for (int bb = MC::kButtBase; bb < MC::kMaxMass; ++bb)
                if (!(t.live & (1ull << bb))) {
                    MC::g_touchNow[bb].store(0, std::memory_order_relaxed);
                    MC::g_touchPrev[bb].store(0, std::memory_order_relaxed);
                }
            MC::g_curButt = nx;
            MC::g_tabButt.store(&t, std::memory_order_release);
        }

        bool StillValid(Rig& r, RE::Actor*& a, const float a_me[3], bool a_rigHost, const char*& a_why, bool& a_keep) {
            a_keep = false;
            a      = RE::TESForm::LookupByID<RE::Actor>(r.id);
            if (!a || a->IsDisabled()) { a_why = "she is gone"; return false; }
            if (a->Get3D(false) != r.root3D) { a_why = "her 3D changed"; return false; }
            if (!ButtPartOf(a)) { a_why = "no longer an adult rebuilt woman PPB covers"; return false; }
            if (SceneGate::ButtStandsDown(a)) { a_why = "she is in an OStim / SexLab scene: PPA owns her butt bones (hbScene 1) - built again after it"; return false; }
            if (DistTo(a, a_me) > RangeU(true)) { a_why = "out of range"; return false; }
            {
                std::uint32_t v = 0;
                (void)GrabDiag::ButtHullOf(r.id, &v);
                if (v != r.hullVer) { a_why = "her naked outline changed: built again on it"; a_keep = true; return false; }
            }
            if (r.home == 1) {
                auto* cell = a->GetParentCell();
                if (!cell || cell->GetbhkWorld() != r.world.get()) { a_why = "she moved to another physics world"; return false; }
                SB::ButtHome h{};
                if (a_rigHost && SB::ButtHomeOf(r.id, h) && h.world) { a_why = "her breast's PCW stands now: built again there"; a_keep = true; return false; }
                if (a_rigHost && RigsHomeNow(r.id, nullptr)) { a_why = "her rigs' PCW stands now: built again there"; a_keep = true; return false; }
            } else if (r.home == 3) {
                SB::ButtHome h{};
                if (a_rigHost && SB::ButtHomeOf(r.id, h) && h.world) { a_why = "her breast's PCW stands now: built again there"; a_keep = true; return false; }
                void* w = nullptr;
                if (!a_rigHost || !RigsHomeNow(r.id, &w) || w != r.priv) {
                    a_why  = "her rigs' PCW is not hers any more: built again in her new home";
                    a_keep = true;
                    return false;
                }
            } else if (r.home == 2) {
                SB::ButtHome h{};
                if (!a_rigHost || !SB::ButtHomeOf(r.id, h) || h.world != r.priv || PpbBreast::PrivateWorld::Faulted(r.priv)) {
                    a_why = "her breast's PCW is not hers any more: built again in her new home";
                    a_keep = true;
                    return false;
                }
            }

            if (OwnRebuildOn() && PpbBreast::OwnSkin::ButtOn() && (g_frame + static_cast<std::uint64_t>(r.slot < 0 ? 0 : r.slot)) % 30 == 0) {
                PpbBreast::OwnSkin::ButtView bv;
                const bool own = PpbBreast::OwnSkin::ButtOf(a->Get3D(false), &bv) && bv.own;
                if (own != r.ownBuilt || (own && bv.geo != r.ownGeo)) {
                    a_why  = own ? (r.ownBuilt ? "her body shape changed since her build: built again on it (hbOwnRebuild)"
                                               : "her skin turned PPB's own butt skin since her build (undressed): built again on it (hbOwnRebuild)")
                                 : "her drawn body is no longer PPB's own butt skin (dressed): built again (hbOwnRebuild)";
                    a_keep = true;
                    return false;
                }
                if (own && r.skinWatch) {
                    int   vv[2], ss[2], nv = 0;
                    float now[2][3]{};
                    for (int s = 0; s < 2; ++s)
                        if (r.watchV[s] >= 0) { vv[nv] = r.watchV[s]; ss[nv] = s; ++nv; }
                    std::string wy;
                    if (nv > 0 && PpbBreast::SkinMesh::ReadVertsList(a->Get3D(false), r.ownGeo, vv, nv, now, &wy) == nv) {
                        float moved = 0.f;
                        for (int i = 0; i < nv; ++i) {
                            const float d[3] = { now[i][0] - r.watchP[ss[i]][0], now[i][1] - r.watchP[ss[i]][1], now[i][2] - r.watchP[ss[i]][2] };
                            const float m    = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                            if (std::isfinite(m) && m > moved) moved = m;
                        }
                        if (moved > 0.25f) {
                            if (Log())
                                logger::info("HBUTT REBUILD {:08X} '{}': her drawn skin at a butt anchor moved {:.2f} u since her build (model space: only a morph moves it - "
                                             "OBody / RaceMenu; tolerance 0.25 u = the breast's REFIT, a measurement, no timer) - built again on it (hbOwnRebuild) | test-only",
                                             r.id, r.name, moved);
                            a_why  = "her drawn skin moved since her build (OBody / RaceMenu): built again on it (hbOwnRebuild)";
                            a_keep = true;
                            return false;
                        }
                    }
                }
            }
            return true;
        }
    }  // namespace

    // ════════════════════════════════════════════════════════════════════════════════════════════════════════════════════════════════════
    void OnFrame(float a_dt, bool a_rigHost) {
        ++g_frame;

        if (a_rigHost && PpbBreast::MassCap::g_tabButt.load(std::memory_order_relaxed))
            for (int bb = PpbBreast::MassCap::kButtBase; bb < PpbBreast::MassCap::kMaxMass; ++bb)
                PpbBreast::MassCap::g_touchPrev[bb].store(PpbBreast::MassCap::g_touchNow[bb].exchange(0, std::memory_order_relaxed), std::memory_order_relaxed);
        FeatureWatch();
        PumpJobs();
        const bool on = ModelOn();
        if (on != g_onWas) {
            if (Log())
                logger::info("HBUTT: hbModel {} - {}", on ? 1 : 0, on ? "THE HAVOK BUTT ON (one bone per cheek, B69): every adult rebuilt woman near you gets it (her breast's PCW, else her rigs' PCW at hbHomeRigs 1, else her game world)"
                                                                   : "OFF: CBPC moves every butt again");
            g_onWas    = on;
            g_nextScan = g_frame;
        }
        if (!on) {
            if (!g_rigs.empty()) ReleaseAll("hbModel 0", a_rigHost);
            return;
        }

        {
            const bool          seat = F(ObjectHold::g_tune.hbSeat, 1.f) >= 0.5f, arms = F(ObjectHold::g_tune.hbOwnArms, 1.f) >= 0.5f;
            const std::uint32_t pw = ObjectHold::PlayerWandPart() & 0x1Fu, ph = ObjectHold::HeadBoxPart() & 0x1Fu;
            const bool changed = seat != g_seat.load(std::memory_order_relaxed) || arms != g_ownArms.load(std::memory_order_relaxed) ||
                                 pw != g_partWand.load(std::memory_order_relaxed) || ph != g_partHead.load(std::memory_order_relaxed);
            g_seat.store(seat, std::memory_order_relaxed);
            g_ownArms.store(arms, std::memory_order_relaxed);
            g_partWand.store(pw, std::memory_order_relaxed);
            g_partHead.store(ph, std::memory_order_relaxed);

            if (const std::uint32_t ageGen = AgeGuard::g_genHer.load(std::memory_order_acquire); !g_rigs.empty())
                for (auto& r : g_rigs) {
                    if (!r->home || !CanTouch(*r, a_rigHost) || (!changed && r->ageGen == ageGen)) continue;
                    r->ageGen = ageGen;
                    std::optional<E::WorldWriteLock> lock;
                    if (r->home == 1) lock.emplace(r->world.get());
                    for (auto& c : r->ck) {
                        if (!c.built) continue;
                        auto refilter = [&](void* b) {
                            if (!b) return;
                            if (r->home >= 2) E::RefilterInHkpWorld(r->priv, b);
                            else E::RefilterLocked(r->world.get(), b);
                        };
                        refilter(c.mass);
                        for (void* b : c.shell) refilter(b);
                        for (void* b : c.innerB) refilter(b);
                    }
                }
        }

        static std::array<std::uint32_t, 13> s_bits{};
        static bool                           s_bitsSet = false;
        const auto bits = RebuildBits();
        if (!s_bitsSet || bits != s_bits) {
            if (s_bitsSet) {
                ++g_gen;
                if (Log()) logger::info("HBUTT: a REBUILD key changed (mass / share / cone / twist / tau / ring / pad gravity / friction / hbPing / hbPads / hbPadOutU / hbRearThigh / hbPadRule) - every butt rebuilt");
                for (auto& r : g_rigs) {
                    if (r->home) Teardown(*r, CanTouch(*r, a_rigHost), true, "a REBUILD key changed");
                    r->refused.clear();
                    r->retryAt = 0;
                }
            }
            s_bits    = bits;
            s_bitsSet = true;
        }

        if (PpbBreast::OwnSkin::ButtOn()) {
            static std::array<std::uint32_t, kOwnBits> s_ob{};
            static bool                           s_obSet = false;
            const auto                            ob      = OwnRebuildBits();
            if (!s_obSet || ob != s_ob) {
                if (s_obSet) {
                    ++g_gen;
                    if (Log()) logger::info("HBUTT: an own-skin REBUILD key changed (hbOwnPads / hbOwnSoft / hbOwnTie* / hbOwnRoom* / hbOwnPadFit / hbOwnNetK / hbOwnNetEdgeK / hbOwnCore / hbOwnCoreGapU / hbCoreRoot / hbCoreBox) - every butt rebuilt");
                    for (auto& r : g_rigs) {
                        if (r->home) Teardown(*r, CanTouch(*r, a_rigHost), true, "an own-skin REBUILD key changed");
                        r->refused.clear();
                        r->retryAt = 0;
                    }
                }
                s_ob    = ob;
                s_obSet = true;
            }
        }

        {
            static float s_fitOn = std::numeric_limits<float>::quiet_NaN(), s_fitRoom = std::numeric_limits<float>::quiet_NaN();
            const float fitOn = BlockerFitOn() ? 1.f : 0.f, fitRoom = BlockerRoomU();
            if (!(fitOn == s_fitOn) || std::memcmp(&fitRoom, &s_fitRoom, sizeof fitRoom) != 0)
                for (auto& r : g_rigs) r->fitSeq = 0;
            s_fitOn   = fitOn;
            s_fitRoom = fitRoom;
        }
        float me[3];
        PlayerPos(me);
        const M::Params p = ReadParams();

        g_touchOnce = g_rigs.empty() ? 0 : PerfCut::Mode(ObjectHold::g_tune.hbTouchOnce);
        if (g_touchOnce) FingersNow(g_fingers);

        for (auto it = g_rigs.begin(); it != g_rigs.end();) {
            Rig& r = **it;
            RE::Actor* a = nullptr;
            const char* why = nullptr;
            bool keep = false;
            if (r.home && !StillValid(r, a, me, a_rigHost, why, keep)) {
                Teardown(r, CanTouch(r, a_rigHost), keep, why);
                if (!keep) { RetireRig(r); it = g_rigs.erase(it); continue; }
            }
            if (r.home) {
                SB::ButtHome h{};
                bool stepping = true;
                if (r.home == 2) {
                    SB::ButtHomeOf(r.id, h);
                    stepping = h.stepping;
                    if (std::memcmp(h.org, r.org, sizeof r.org) != 0) {
                        std::memcpy(r.org, h.org, sizeof r.org);
                        r.needReseat = true;
                    }
                } else if (r.home == 3) {
                    void* w = nullptr;
                    float o[3]{};
                    bool  st = false;
                    if (RigWorld::ButtRigHomeOf(r.id, &w, o, &st) && w == r.priv) {
                        stepping = st;
                        if (std::memcmp(o, r.org, sizeof r.org) != 0) {
                            std::memcpy(r.org, o, sizeof r.org);
                            r.needReseat = true;
                        }
                    } else
                        stepping = false;
                }
                FrameRig(r, a, a_dt, stepping, p);
                if (r.home) FitRig(r);
            }
            UnderRig(r);
            DeepRig(r);
            EdgeRig(r);
            ++it;
        }

        bool built = false;
        for (auto& rp : g_rigs) {
            Rig& r = *rp;
            if (r.home || !r.refused.empty() || g_frame < r.retryAt) continue;
            auto* a = RE::TESForm::LookupByID<RE::Actor>(r.id);
            if (!a || a->IsDisabled() || a->Get3D(false) != r.root3D || DistTo(a, me) > RangeU(true) || SceneGate::ButtStandsDown(a)) continue;
            std::string why;
            bool        hard = true;
            if (!Build(r, a, a->Get3D(false), a_rigHost, why, hard)) {
                if (hard) {
                    r.refused = why;
                    ++g_refusals;
                } else
                    r.retryAt = g_frame + 30;
                if (Log())
                    logger::info("HBUTT {} {:08X} '{}': {}{}", hard ? "REFUSED" : "WAIT", r.id, r.name, why,
                                 hard ? " (not tried again until a key change or a load)" : " (tried again at the next scan)");
                if (r.handed) GiveBack(r);
            }
            built = true;
            break;
        }

        for (auto it = g_rigs.begin(); it != g_rigs.end();) {
            Rig& r = **it;
            if (r.home) { ++it; continue; }
            auto* a = RE::TESForm::LookupByID<RE::Actor>(r.id);
            if (a && !a->IsDisabled() && a->Get3D(false) == r.root3D && DistTo(a, me) <= RangeU(true)) { ++it; continue; }
            if (r.handed) {
                for (const auto& n : r.cbpcNodes) QueueCbpc(r.id, n, false);
                r.handed = false;
            }
            RetireRig(r);
            it = g_rigs.erase(it);
        }
        if (!built && g_frame >= g_nextScan) {
            g_nextScan = g_frame + 30;
            auto* pl = RE::ProcessLists::GetSingleton();
            RE::Actor*      best  = nullptr;
            RE::NiAVObject* bestR = nullptr;
            float           bestD = 0.f;
            int             live  = 0;
            for (auto& r : g_rigs) live += r->home ? 1 : 0;
            if (pl && live < kMaxSlots)
                for (auto& hnd : pl->highActorHandles) {
                    auto ap = hnd.get();
                    auto* a = ap.get();
                    if (!a || a->IsPlayerRef() || a->IsDisabled() || FindRig(a->GetFormID())) continue;
                    auto* root = a->Get3D(false);
                    if (!root) continue;
                    const float d = DistTo(a, me);
                    if (d > RangeU(false) || (best && d >= bestD)) continue;
                    if (!ButtPartOf(a)) continue;
                    if (SceneGate::ButtStandsDown(a)) continue;
                    best  = a;
                    bestR = root;
                    bestD = d;
                }
            if (best) {
                auto r      = std::make_unique<Rig>();
                r->id       = best->GetFormID();
                r->name     = best->GetName() ? best->GetName() : "";
                r->root3D   = bestR;
                r->rootHold.reset(bestR);
                std::string why;
                bool        hard = true;
                if (!Build(*r, best, bestR, a_rigHost, why, hard)) {
                    if (hard) {
                        r->refused = why;
                        ++g_refusals;
                    } else
                        r->retryAt = g_frame + 30;
                    if (Log())
                        logger::info("HBUTT {} {:08X} '{}': {}{}", hard ? "REFUSED" : "WAIT", r->id, r->name, why,
                                     hard ? " (not tried again until a key change or a load)" : " (tried again at the next scan)");
                }
                g_rigs.push_back(std::move(r));
                g_nextScan = g_frame + 1;
            }
        }

        static auto s_last = std::chrono::steady_clock::now();
        if (Log()) {
            const auto now = std::chrono::steady_clock::now();
            if (now - s_last >= std::chrono::seconds(10)) {
                s_last = now;
                for (auto& r : g_rigs) StatsLine(*r);
            }
        }
        bool anyLive = false;
        for (auto& r : g_rigs) anyLive = anyLive || r->home != 0;
        if (!anyLive) g_any.store(false, std::memory_order_relaxed);
        CorePublish(p);
    }

#pragma code_seg(push, ".hbutt")
    int FilterDecision(std::uint32_t a_infoA, std::uint32_t a_infoB) {
        if (!g_any.load(std::memory_order_relaxed)) return 0;
        const bool ba = IsButtWord(a_infoA), bb = IsButtWord(a_infoB);
        if (!ba && !bb) return 0;
        if (ba && bb) return 2;
        return RuleOther(SlotOfWord(ba ? a_infoA : a_infoB), ba ? a_infoA : a_infoB, ba ? a_infoB : a_infoA);
    }
    int PcwPairDecision(std::uint32_t a_wordA, std::uint32_t a_wordB, bool a_levelTwo) {
        if (!g_any.load(std::memory_order_relaxed)) return 0;
        const bool ba = IsButtWord(a_wordA), bb = IsButtWord(a_wordB);
        if (!ba && !bb) return 0;
        if (ba && bb) return 2;
        const std::uint32_t other = ba ? a_wordB : a_wordA, self = ba ? a_wordA : a_wordB;
        const int           slot  = SlotOfWord(self);
        if (a_levelTwo) {

            if (other & SB::kPcwOneMark) return RuleOther(slot, self, other & ~SB::kPcwOneMark);

            if (g_slotHost[slot].load(std::memory_order_relaxed)) return RuleOther(slot, self, other);
            return WorldLayer(other & 0x7Fu) ? RuleOther(slot, self, other) : 2;
        }
        return RuleOther(slot, self, other);
    }
#pragma code_seg(pop)

    void NoteWorldLeaving(std::uint32_t a_actorId, void* a_hkpWorld, bool a_ok) {
        if (g_rigs.empty() || !a_hkpWorld) return;
        for (auto& r : g_rigs)
            if (r->home >= 2 && r->priv == a_hkpWorld) {
                if (r->id != a_actorId && Log())
                    logger::info("HBUTT {:08X}: her butt stood in world {} that {:08X}'s breast leaves - taken out all the same", r->id, a_hkpWorld, a_actorId);
                Teardown(*r, a_ok, true, r->home == 3 ? (a_ok ? "her rigs' PCW ends" : "her rigs' PCW was abandoned (bodies left, never touched)")
                                                      : (a_ok ? "her breast leaves her PCW" : "her PCW was abandoned (bodies left, never touched)"));
            }
    }
    void NoteWorldShift(std::uint32_t a_actorId, void* a_hkpWorld, const float a_dM[3]) {
        if (g_rigs.empty() || !a_hkpWorld || PpbBreast::PrivateWorld::Faulted(a_hkpWorld)) return;
        for (auto& r : g_rigs) {
            if (r->home < 2 || r->priv != a_hkpWorld || r->id != a_actorId) continue;
            auto shift = [&](void* a_bhk) {
                void* hk = a_bhk ? E::HkOf(a_bhk) : nullptr;
                float R[9], P[3], q[4];
                if (!hk || !E::BodyTransform(hk, R, P)) return;
                E::QuatFromRot(R, q);
                const float np[3] = { P[0] - a_dM[0], P[1] - a_dM[1], P[2] - a_dM[2] };
                E::SetPose(hk, np, q);
            };
            for (auto& c : r->ck) {
                if (!c.built) continue;
                shift(c.mass);
                shift(c.anchor);
                for (void* b : c.shell) shift(b);
                for (void* b : c.innerB) shift(b);
            }
            for (int k = 0; k < 3; ++k) r->org[k] += a_dM[k];
        }
    }

    void ClearOnLoad() {
        {
            std::lock_guard lk(g_fitMx);
            g_fitPub.clear();
        }
        {
            std::lock_guard lk(g_underMx);
            g_underPub.clear();
        }
        {
            std::lock_guard lk(g_deepMx);
            g_deepPub.clear();
        }
        {
            std::lock_guard lk(g_edgeMx);
            g_edgePub.clear();
        }
        g_jobs.clear();
        for (auto& r : g_rigs) {
            r->handed = false;
            r->cbpcNodes.clear();
            Teardown(*r, true, true, "a game is being loaded");
        }
        g_rigs.clear();
        g_any.store(false, std::memory_order_relaxed);
        g_nextScan = 0;
        CoreUnpublish();
    }

    bool UnderButtInOf(std::uint32_t a_refId, float* a_inFree) {
        if (!a_inFree) return false;
        std::lock_guard lk(g_underMx);
        const auto it = g_underPub.find(a_refId);
        if (it == g_underPub.end()) return false;
        *a_inFree = it->second;
        return true;
    }

    bool BlockerFitOf(std::uint32_t a_refId, int a_side, float* a_xFree) {
        if (a_side < 0 || a_side > 1 || !a_xFree) return false;
        std::lock_guard lk(g_fitMx);
        const auto it = g_fitPub.find(a_refId);
        if (it == g_fitPub.end() || !it->second.ok[a_side]) return false;
        *a_xFree = it->second.x[a_side];
        return true;
    }

    int LiveCount() {
        int n = 0;
        for (auto& r : g_rigs) n += (r->ck[0].built ? 1 : 0) + (r->ck[1].built ? 1 : 0);
        return n;
    }

    bool BlockerDeepOf(std::uint32_t a_refId, int a_which, float* a_dyFree) {
        if (a_which < 1 || a_which > 2 || !a_dyFree) return false;
        std::lock_guard lk(g_deepMx);
        const auto it = g_deepPub.find(a_refId);
        if (it == g_deepPub.end()) return false;
        *a_dyFree = it->second[a_which - 1];
        return *a_dyFree != 0.f;
    }

    bool BlockerEdgeOf(std::uint32_t a_refId, int a_side, int a_which, float* a_dFree) {
        if (a_side < 0 || a_side > 1 || a_which < 0 || a_which > 2 || !a_dFree) return false;
        std::lock_guard lk(g_edgeMx);
        const auto it = g_edgePub.find(a_refId);
        if (it == g_edgePub.end()) return false;
        *a_dFree = it->second[static_cast<std::size_t>(a_side * 2 + (a_which == 0 ? 0 : 1))];
        return *a_dFree != 0.f && std::isfinite(*a_dFree);
    }

    bool BuiltFor(std::uint32_t a_actorId, int a_side) {
        if (a_side < 0 || a_side > 1) return false;
        for (const auto& r : g_rigs)
            if (r->id == a_actorId) return r->home != 0 && r->ck[a_side].built && r->ck[a_side].own;
        return false;
    }

    bool HomeIn(const void* a_hkpWorld) {
        if (!a_hkpWorld) return false;
        for (const auto& r : g_rigs)
            if (r->home >= 2 && r->priv == a_hkpWorld) return true;
        return false;
    }

    static_assert(TouchReaders::kContract == 1);
    int ReadLivePads(std::uint32_t a_actorId, LivePad* a_out, int a_max) {
        auto* a   = RE::TESForm::LookupByID<RE::Actor>(a_actorId);
        auto* you = RE::PlayerCharacter::GetSingleton();
        if (!a || !you || PpbApi::IsExcludedActor(a) || PpbApi::IsExcludedActor(you)) return 0;
        const Rig*  r    = FindRig(a_actorId);
        const void* root = a->Get3D(false);
        if (!r || r->home == 0 || !a_out || !root || root != r->root3D || !r->comNode || !r->comNode->parent) return 0;
        const RE::NiTransform& W = r->comNode->world;
        const float            t[3] = { W.translate.x, W.translate.y, W.translate.z };
        if (!std::isfinite(W.scale) || !(W.scale > 0.01f)) return 0;
        int n = 0;
        for (int s = 0; s < 2; ++s) {
            const Cheek& c = r->ck[s];
            if (!c.built || !c.liveOk || c.plan.nPad <= 0 || c.plan.nPad > kShells || n + c.plan.nPad > a_max) continue;
            LivePad pd[kShells];
            bool    whole = true;
            for (int i = 0; i < c.plan.nPad && whole; ++i) {
                LivePad&    o  = pd[i];
                const float hl = c.plan.sHl[i];
                o.cheek = static_cast<std::uint8_t>(s);
                o.pad   = static_cast<std::uint8_t>(i);
                o.row   = c.plan.meta ? static_cast<std::int8_t>(-1) : static_cast<std::int8_t>(c.plan.row[i]);
                o.r     = c.plan.sR[i];
                float sum = o.r;
                for (int k = 0; k < 3; ++k) {
                    const auto& e  = W.rotate.entry[k];
                    const float m  = t[k] + (e[0] * c.liveC[i][0] + e[1] * c.liveC[i][1] + e[2] * c.liveC[i][2]) * W.scale;
                    const float ax = e[0] * c.liveAx[i][0] + e[1] * c.liveAx[i][1] + e[2] * c.liveAx[i][2];
                    o.a[k] = m + ax * hl;
                    o.b[k] = m - ax * hl;
                    sum += o.a[k] + o.b[k];
                }
                whole = std::isfinite(sum) && o.r > 0.f;
            }
            for (int i = 0; i < c.plan.nPad && whole; ++i) a_out[n++] = pd[i];
        }
        return n;
    }

    int ReadPadPlaces(std::uint32_t a_actorId, TouchReaders::PiecePlace* a_out, int a_max) {
        auto* a   = RE::TESForm::LookupByID<RE::Actor>(a_actorId);
        auto* you = RE::PlayerCharacter::GetSingleton();
        if (!a || !you || PpbApi::IsExcludedActor(a) || PpbApi::IsExcludedActor(you)) return 0;
        const Rig*  r    = FindRig(a_actorId);
        const void* root = a->Get3D(false);
        if (!r || r->home == 0 || !a_out || !root || root != r->root3D || !r->comNode || !r->comNode->parent) return 0;
        const float sc = r->comNode->world.scale;
        if (!std::isfinite(sc) || !(sc > 0.01f)) return 0;
        int n = 0;
        for (int s = 0; s < 2; ++s) {
            const Cheek& c = r->ck[s];
            if (!c.built || !c.liveOk || c.plan.nPad <= 0 || c.plan.nPad > kShells || n + c.plan.nPad > a_max) continue;
            TouchReaders::PiecePlace pd[kShells];
            bool                     whole = true;
            for (int i = 0; i < c.plan.nPad && whole; ++i) {
                TouchReaders::PiecePlace& o = pd[i];
                o.side  = static_cast<std::uint8_t>(s);
                o.piece = static_cast<std::uint8_t>(i);
                o.epoch = reinterpret_cast<std::uintptr_t>(r->root3D);
                for (int k = 0; k < 3; ++k) o.p[k] = c.liveC[i][k] * sc;
                whole = std::isfinite(o.p[0] + o.p[1] + o.p[2]);
            }
            for (int i = 0; i < c.plan.nPad && whole; ++i) a_out[n++] = pd[i];
        }
        return n;
    }
}

#include "../PpbCheckParts.h"
namespace PpbButt {
    void CheckOf(RE::Actor* a, PpbCheckRule::Say& o) {
        namespace C = PpbCheckRule;
        o         = C::Say{};
        auto* npc = a ? a->GetActorBase() : nullptr;
        if (!npc || !npc->IsFemale() || PpbApi::IsExcludedActor(a) || GrabDiag::IsWerewolfActor(a)) return;
        if (!ModelOn()) { o.why = C::Why::kOff; return; }
        if (DismemberGuard::IsExcluded(a)) { o.why = C::Why::kDead; return; }
        if (!ButtPartOf(a)) { o.why = C::Why::kKind; return; }
        const Rig* r = nullptr;
        for (const auto& x : g_rigs)
            if (x->id == a->GetFormID()) r = x.get();
        if (r && r->home) { o.why = C::Why::kHavok; return; }
        if (SceneGate::ButtStandsDown(a)) { o.why = C::Why::kScene; return; }
        float me[3];
        PlayerPos(me);
        o.atU = DistTo(a, me);
        o.toU = RangeU(false);
        if (o.atU > o.toU) { o.why = C::Why::kFar; return; }
        o.raw = r ? r->refused : std::string();
        o.why = !o.raw.empty() ? C::Why::kRefused : !r && std::all_of(std::begin(g_slotUsed), std::end(g_slotUsed), [](bool b) { return b; }) ? C::Why::kFull : C::Why::kWaiting;
    }
}
