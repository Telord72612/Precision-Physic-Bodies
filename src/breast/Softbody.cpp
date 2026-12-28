// Softbody.cpp - the Havok breast: builds, drives and writes it, and the copies of what it touches
#include "Softbody.h"

#include "BreastFit.h"
#include "BreastFitJob.h"
#include "Engine.h"
#include "ShapeMatch.h"
#include "SkinMesh.h"
#include "../DecalGuard.h"
#include "OwnSkin.h"
#include "SoftbodyData.h"
#include "BreastTuning.h"
#include "../CapFix.h"
#include "../Ini.h"
#include "../PpbApi.h"
#include "../Restraint.h"
#include "../Diag.h"
#include "../Tuning.h"
#include "../HandBox.h"
#include "../Interop.h"
#include "PrivateWorld.h"
#include "../RigWorld.h"
#include "../butt/HavokButt.h"
#include "../lips/HavokLips.h"
#include "../pelvis/HavokPelvis.h"
#include "../FrameLanes.h"
#include "../PpbWorldColliderAPI.h"
#include "../WcBody.h"
#include "../CapsuleDescriptor.h"
#include "../BodyDiskCore.h"
#include "MassModel.h"
#include "MassCapRule.h"
#include "../McwTable.h"
#include "../TestSeq.h"
#include "../PerfCut.h"
#include "../shlong/AgeGuard.h"
#include "CopyDrive.h"

namespace RigWorld { int HeldShareProof(const void* a_hkShape, std::string& a_what, std::string& a_why); bool HeldShareDestroyOk(); }

#include "../TouchReaders.h"

#include <ctime>
#include <fstream>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <optional>
#include <thread>
#include <xmmintrin.h>

namespace PpbBreast::Softbody {

    using Result = Higgs::IHiggsInterface001::CollisionFilterComparisonResult;
    using namespace Engine;
    using BreastFit::kBodies;
    using BreastFit::kCore;
    using BreastFit::kRigBodies;
    using BreastFit::kStages;
    using BreastFit::kStrands;
    using BreastFit::V3;

    bool WouldCollide(std::uint32_t a_infoA, std::uint32_t a_infoB);

    namespace {

        constexpr std::uint32_t kBreastPart  = 25;
        constexpr std::uint32_t kGroupBase   = 0xF200;
        constexpr int           kMaxSlots    = 16;
        constexpr int           kAnchorBody  = 31;
        constexpr float         kSphereHalfM = 0.0005f;
        constexpr float         kTwoPi       = 6.2831853f;
        constexpr const char*   kAutoName    = "Softbody_Havok";
        constexpr float         kExtraCone   = 1.0f;

        constexpr int           kStrutBase   = kRigBodies;
        constexpr int           kStruts      = 4;
        constexpr int           kAllBodies   = kRigBodies + kStruts;

        constexpr int           kWcBody      = kAllBodies;              // 30
        constexpr float         kStrutCone   = 1.4f;
        constexpr float         kStrutTwist  = 1.4f;
        constexpr float         kStrutMass   = 0.2f;
        bool IsStrut(int a_body) { return a_body >= kStrutBase && a_body < kAllBodies; }
        constexpr float         kExtraTwist  = 0.5f;

        constexpr std::uint32_t KeepMask(int a_level) {
            std::uint32_t m = 1u | (1u << kCore);
            for (int k = 1; k <= kStrands; ++k)
                for (int s = 1; s <= kStages; ++s) {
                    const bool keep = a_level == 1 ? ((k + s) & 1) != 0 : ((k + 2 * s) % 4) == 1;
                    if (keep) m |= 1u << (1 + (k - 1) * kStages + (s - 1));
                }
            return m;
        }
        constexpr std::uint32_t kKeepHalf    = KeepMask(1);
        constexpr std::uint32_t kKeepQuarter = KeepMask(2);

        std::atomic<bool>          g_slotLive[kMaxSlots]{};
        std::atomic<std::uint16_t> g_slotOwner[kMaxSlots]{};
        std::atomic<std::uint32_t> g_slotExclude[kMaxSlots]{};
        std::atomic<bool>          g_slotLR[kMaxSlots]{};
        std::atomic<bool>          g_slotSame[kMaxSlots]{};
        bool                       g_slotUsed[kMaxSlots]{};      // main thread only
        std::atomic<std::uint8_t>  g_slotLod[kMaxSlots]{};
        std::atomic<bool>          g_slotQuarter[kMaxSlots]{};
        std::atomic<std::uint32_t> g_slotOff[kMaxSlots]{};
        std::atomic<bool>          g_slotLayB[kMaxSlots]{};
        std::atomic<int>           g_halfMode{ 0 };
        std::atomic<int>           g_hairRatio{ 0 };
        std::atomic<int>           g_hairSplit{ 0 };

        std::atomic<bool>          g_slotWorld[kMaxSlots]{};

        std::atomic<bool>          g_wcHair{ true }, g_wcCloth{ true }, g_wcChains{ true }, g_shellOwnArms{ true },
                                   g_shellOtherArms{ true },
                                   g_shellOwnUpperArms{ true };
        std::atomic<int>           g_wcSkipRows{ 2 };
        std::atomic<std::uint32_t> g_playerGrp{ 0 };

        std::atomic<std::uint32_t> g_pairWc[kMaxSlots][3]{};

        constexpr std::uint32_t    kArmUpperDefault = (1u << 5) | (1u << 11);
        constexpr std::uint32_t    kArmLowDefault   = (1u << 6) | (1u << 7) | (1u << 12) | (1u << 13);
        std::atomic<std::uint32_t> g_slotArmUpper[kMaxSlots]{};
        std::atomic<std::uint32_t> g_slotArmLow[kMaxSlots]{};
        bool IsOwnUpperArm(int a_slot, std::uint32_t a_part) {
            return (g_slotArmUpper[a_slot].load(std::memory_order_relaxed) >> a_part) & 1u;
        }
        bool IsOwnForearmOrHand(int a_slot, std::uint32_t a_part) {
            return (g_slotArmLow[a_slot].load(std::memory_order_relaxed) >> a_part) & 1u;
        }
        constexpr const char* kArmNodes[6] = { "NPC L UpperArm [LUar]", "NPC R UpperArm [RUar]", "NPC L Forearm [LLar]",
                                               "NPC R Forearm [RLar]", "NPC L Hand [LHnd]", "NPC R Hand [RHnd]" };

        constexpr std::uint32_t    kLegDefault = (1u << 8) | (1u << 9) | (1u << 10) | (1u << 14) | (1u << 15) | (1u << 16);
        constexpr const char* kLegNodes[6] = { "NPC L Thigh [LThg]", "NPC R Thigh [RThg]", "NPC L Calf [LClf]",
                                               "NPC R Calf [RClf]", "NPC L Foot [Lft ]", "NPC R Foot [Rft ]" };

        inline bool IsOtherForearmOrHand(std::uint32_t a_part) { return (kArmLowDefault >> a_part) & 1u; }

        std::atomic<bool> g_colWorld{ true }, g_colActors{ true }, g_colOwn{ true }, g_colHands{ true }, g_colHair{ true };

        std::atomic<bool>          g_colWandHead{ true };
        std::atomic<std::uint32_t> g_partWand{ 9 }, g_partHead{ 10 };

        bool IsWandOrHead(std::uint32_t a_part) {
            return a_part != 0 && (a_part == g_partWand.load(std::memory_order_relaxed) || a_part == g_partHead.load(std::memory_order_relaxed));
        }

        constexpr int           kTrStrands   = 8;
        constexpr int           kTrLinks     = 6;
        constexpr std::uint32_t kTrGroupBase = 0xF600;
        std::uint32_t TrHairWord(int a_slot) { return kLayerHiggs | (23u << 8) | ((kTrGroupBase + static_cast<std::uint32_t>(a_slot) * 8u + 7u) << 16); }
        std::uint32_t TrHeadWord(int a_slot) { return kLayerNonCollidable | ((kTrGroupBase + static_cast<std::uint32_t>(a_slot) * 8u) << 16); }
        bool IsTestHair(std::uint32_t a_w) {
            if ((a_w & 0x7F) != kLayerHiggs || ((a_w >> 8) & 0x1F) != 23u) return false;
            const std::uint32_t g = a_w >> 16;
            return g >= kTrGroupBase && g < kTrGroupBase + kMaxSlots * 8u;
        }

        bool IsHandCopyWord(std::uint32_t a_w) {
            if ((a_w & 0x4000u) || (a_w & 0x7F) != kLayerHiggs) return false;
            const std::uint32_t part = (a_w >> 8) & 0x1F;
            return (part >= 2 && part <= 6) || IsWandOrHead(part);
        }
        std::atomic<bool> g_testRigHands{ false };

        std::atomic<std::uint32_t> g_pairTestRig[kMaxSlots]{};

        std::atomic<std::uint32_t> g_pairWorld[kMaxSlots]{}, g_pairActors[kMaxSlots]{}, g_pairHands[kMaxSlots]{}, g_pairHair[kMaxSlots]{},
                                   g_pairBreast[kMaxSlots]{};
        std::atomic<std::uint32_t> g_pairOwn[kMaxSlots][32]{};

        std::atomic<bool>          g_benchCount{ false };
        std::atomic<std::uint64_t> g_benchPair[7]{};

        std::atomic<std::uint64_t> g_benchCalls{ 0 };
        void BenchPair(int a_kind) {
            if (g_benchCount.load(std::memory_order_relaxed)) g_benchPair[a_kind].fetch_add(1, std::memory_order_relaxed);
        }

        std::uint32_t GroupOf(int a_slot, int a_side, int a_body) {
            return kGroupBase + static_cast<std::uint32_t>(a_slot) * 64u + static_cast<std::uint32_t>(a_side) * 32u + static_cast<std::uint32_t>(a_body);
        }
        std::uint32_t BreastWord(int a_slot, int a_side, int a_body) { return kLayerHiggs | (kBreastPart << 8) | (GroupOf(a_slot, a_side, a_body) << 16); }
        std::uint32_t AnchorWord(int a_slot, int a_side) { return kLayerNonCollidable | (GroupOf(a_slot, a_side, kAnchorBody) << 16); }

        bool Decode(std::uint32_t f, int& a_slot, int& a_side, int& a_body) {
            if ((f & 0x7F) != kLayerHiggs || ((f >> 8) & 0x1F) != kBreastPart) return false;
            const std::uint32_t g = f >> 16;
            if (g < kGroupBase || g >= kGroupBase + kMaxSlots * 64u) return false;
            const std::uint32_t x = g - kGroupBase;
            a_slot = static_cast<int>(x >> 6);
            a_side = static_cast<int>((x >> 5) & 1u);
            a_body = static_cast<int>(x & 31u);

            return (a_body < kAllBodies || a_body == kWcBody) && g_slotLive[a_slot].load(std::memory_order_acquire);
        }

        bool IsWcWord(std::uint32_t f) {
            if ((f & 0x7F) != kLayerHiggs || ((f >> 8) & 0x1F) != kBreastPart) return false;
            const std::uint32_t g = f >> 16;
            return g >= kGroupBase && g < kGroupBase + kMaxSlots * 64u && ((g - kGroupBase) & 31u) == static_cast<std::uint32_t>(kWcBody);
        }

        bool IsFleshWord(std::uint32_t f) {
            if ((f & 0x7F) != kLayerHiggs || ((f >> 8) & 0x1F) != kBreastPart) return false;
            const std::uint32_t g = f >> 16;
            return g >= kGroupBase && g < kGroupBase + kMaxSlots * 64u && ((g - kGroupBase) & 31u) != static_cast<std::uint32_t>(kWcBody);
        }

        int Dropped(int a_slot, int a_body) {
            const std::uint32_t bit = 1u << a_body;
            if (g_slotQuarter[a_slot].load(std::memory_order_relaxed) && !(kKeepQuarter & bit)) return 1;
            if (kKeepHalf & bit) return 0;
            const int mode = g_halfMode.load(std::memory_order_relaxed);
            if (mode == 1 || g_slotLod[a_slot].load(std::memory_order_relaxed) == 1) return 1;
            return mode == 2 ? 2 : 0;
        }

        bool HairDropped(int a_body) {
            const int hr = g_hairRatio.load(std::memory_order_relaxed);
            if (hr <= 0) return false;
            return ((hr == 1 ? kKeepHalf : kKeepQuarter) & (1u << a_body)) == 0;
        }

        bool IsStrutAt(int a_slot, int a_body) { return IsStrut(a_body) && !g_slotLayB[a_slot].load(std::memory_order_relaxed); }
        int DroppedAt(int a_slot, int a_body) {
            if (!g_slotLayB[a_slot].load(std::memory_order_relaxed)) return Dropped(a_slot, a_body);
            const std::uint32_t bit = 1u << a_body;
            if (g_slotQuarter[a_slot].load(std::memory_order_relaxed) && !(BreastFit::kTopoKeepQuarter & bit)) return 1;
            if (BreastFit::kTopoKeepHalf & bit) return 0;
            const int mode = g_halfMode.load(std::memory_order_relaxed);
            if (mode == 1 || g_slotLod[a_slot].load(std::memory_order_relaxed) == 1) return 1;
            return mode == 2 ? 2 : 0;
        }
        bool HairDroppedAt(int a_slot, int a_body) {
            if (!g_slotLayB[a_slot].load(std::memory_order_relaxed)) return HairDropped(a_body);
            const int hr = g_hairRatio.load(std::memory_order_relaxed);
            if (hr <= 0) return false;
            return ((hr == 1 ? BreastFit::kTopoKeepHalf : BreastFit::kTopoKeepQuarter) & (1u << a_body)) == 0;
        }
        bool UpperArmShellAt(int a_slot, int a_body) {
            if (!g_slotLayB[a_slot].load(std::memory_order_relaxed)) return a_body == 0 || BreastFit::StageOf(a_body) >= 1;
            return a_body == 0 || (a_body >= 11 && a_body <= 24);
        }

        using Pose = std::array<float, 12>;

        struct Side {
            const SbBreast* def{ nullptr };
            RE::NiPointer<RE::NiNode> node;
            void*  anchor{ nullptr };
            std::array<void*, kAllBodies> bodies{};
            std::array<void*, kAllBodies> joints{};
            std::array<int, kAllBodies>   parent{};
            std::array<V3, kAllBodies>    pivot{};
            std::array<V3, kAllBodies>    centre{};
            std::array<V3, kAllBodies>    axis{};
            std::array<float, kAllBodies> radius{}, half{};
            std::array<V3, kAllBodies>    back{};
            std::string                   shellCapLog;
            std::array<float, kAllBodies> cone{}, twist{};
            std::array<float, kAllBodies> mass{};
            std::array<bool, kAllBodies>  jointed{};
            std::array<bool, kAllBodies>  present{};

            std::vector<V3>    ballC;
            std::vector<float> ballR;
            std::vector<int>   ballOf;
            std::vector<float> ballG;
            float ballGap{ 0.f }, ballS{ 0.f };
            std::string   layer1Log;
            std::uint32_t offMask{ 0 };
            int   ballDropped{ 0 };
            std::string ballWhy;

            ShapeMatch::Rest smRest;
            ShapeMatch::Fit  smFit;
            V3 upA{ 0.f, 0.f, 1.f }, sideA{ 1.f, 0.f, 0.f }, outA{ 0.f, 1.f, 0.f };
            std::array<float, kAllBodies> topW{}, botW{};
            std::array<float, kAllBodies> massPlan{};
            float sizeRatio{ 1.f }, breastMass{ 0.f };

            struct Link { int a, b, type; V3 rel; };
            std::vector<Link> links;

            struct Extra { int a{ -1 }, b{ -1 }, type{ 0 }; float cone{ 1.f }; void* joint{ nullptr }; float rest{ 0.f }; };

            std::vector<Extra> extras;
            float  netMax[3]{};
            std::vector<Pose>  restItems;
            std::vector<Pose>  offsets;
            std::vector<Pose>  written;
            std::string        fitSrc;

            float  nipDevMax{ 0.f }, strandDevMax{ 0.f }, coreDevMax{ 0.f };
            double nipDevSum{ 0.0 };
            int    devN{ 0 };
            float  jigMax{ 0.f }, dentMax{ 0.f }, fitAngMax{ 0.f }, detMin{ 9.f }, detMax{ 0.f };
            int    itMax{ 0 }, fitFrames{ 0 }, fitSkipped{ 0 };
            float  linkMax{ 0.f };
            int    linkFails{ 0 };
            int    linkRigid{ 0 };
            std::string linkWhy;

            bool chain{ false };
            std::array<RE::NiPointer<RE::NiAVObject>, 3> chainNodes;
            std::array<Pose, 3>  chainRest{};
            std::array<Pose, 3>  chainWritten{};
            std::array<V3, 3> ringRestC{};
            bool chainWrote{ false };

            std::array<float, 3> chainScaleOwn{ 1.f, 1.f, 1.f };
            std::array<float, 3> chainScaleWritten{ 1.f, 1.f, 1.f };
            bool  chainScaleWrote{ false };
            float chainTiltMax{ 0.f };
            float chainSpreadMin{ 1.f }, chainSpreadMax{ 1.f };

            bool chainAlso{ false };

            void*  wc{ nullptr };
            bool   wcPresent{ false };
            int    wcN{ 0 };
            std::array<V3, 3>    wcA{}, wcB{};
            std::array<float, 3> wcR{};
            V3     wcBc{};
            std::array<int, 3>   wcRole{};
            float  wcMass{ 0.f };
            std::string wcLog;
            std::string wcListLog;
            float  wcVset[3]{};
            bool   wcVsetOk{ false };
            float  wcLagMax{ 0.f }, wcPushMax{ 0.f };
            float  wcAngMax{ 0.f };
            int    wcFitFrames{ 0 }, wcCoreFrames{ 0 };
            int    wcFitRejected{ 0 };

            void*  wcTpl{ nullptr };
            int    wcTplN{ 0 };
            std::uint32_t wcTplStamp{ 0 };
            bool   wcTplReused{ false };
            CopyHostPose  wcPose{};
            std::uint64_t wcPoseFrame{ 0 };
            double wcRestCom[3]{};
            bool   wcRestComOk{ false };

            void*  pwc{ nullptr };
            float  pwcVset[3]{};
            bool   pwcVsetOk{ false };
            int    pwcN{ 0 };
            float  pwcA[3][3]{}, pwcB[3][3]{}, pwcR[3]{};

            float  outT[3]{}, outQ[4]{ 0.f, 0.f, 0.f, 1.f };
            bool   outOk{ false };

            bool   wcRows{ false };
            int    rowsN{ 0 };
            float  rowsA[3][3]{}, rowsB[3][3]{}, rowsR[3]{};

            float  holdH{ 1.f };
            float  holdS{ 0.f };
            int    holdCapFrames{ 0 };
            float  holdOffMax{ 0.f }, holdCapU{ 0.f };

            bool   slipLatched{ false };
            float  slipPrev[3]{};
            bool   slipPrevOk{ false };
            int    slipBandFrames{ 0 }, slipHomeFrames{ 0 };
            float  slipStepMax{ 0.f };
            int    rollGateFrames{ 0 };
            float  rollDuckCoreMax{ 0.f }, rollDuckShellMax{ 0.f }, rollShareMax{ 0.f };
            float  pushSideMax{ 0.f }, pushUpMax{ 0.f }, pushDownMax{ 0.f }, pushOutMax{ 0.f }, pushInMax{ 0.f };
            int    nearPalm{ 0 }, nearFinger{ 0 }, nearOther{ 0 };

            std::array<float, kAllBodies> softW{};
            float  softStrand[kStrands]{};
            int    softGapN{ 0 }, softGapFloored{ 0 };
            float  softGapMaxU{ 0.f }, softGapTotU{ 0.f };
            int    softLinkN{ 0 };
            float  softLinkMin{ 0.f }, softLinkMax{ 0.f };
            int    softFrames{ 0 }, softMaxN{ 0 }, softGuardFrames{ 0 }, softSolveFail{ 0 };
            float  softCutMax{ 0.f };
            int    locSoftFrames{ 0 }, locTfFrames{ 0 };
            float  locSoftT{ 0.f }, locSoftU{ 0.f }, locTfT{ 0.f }, locTfU{ 0.f };

            float  nipH0U{ 0.f }, nipRtU{ 0.f };
            V3     nipN0{};
            bool   nipOk{ false };
            std::string nipWhy;
            int    nipBehindFr{ 0 }, nipBehindClearFr{ 0 }, nipFlipN{ 0 }, nipHN{ 0 };
            float  nipHMinU{ 0.f };
            float  nipConeMaxDeg{ 0.f }, nipAxMaxDeg{ 0.f };
            int    nipAxInFr{ 0 }, nipTurnN{ 0 };
            int    softCarryFr{ 0 }, softCarryFullFr{ 0 };
            struct Sweep {
                int   fr{ 0 }, palmFr{ 0 }, fingerFr{ 0 }, otherFr{ 0 };
                float vMaxU{ 0.f };
                double vSumU{ 0.0 };
                int   vN{ 0 };
                float coreMaxU{ 0.f };
                int   cutFr{ 0 }, fadeFr{ 0 }, fullFr{ 0 }, cutN{ 0 };
                float cutPct{ 0.f };
                int   letFr{ 0 }, homeFr{ 0 };
                float duckMaxU{ 0.f }, detMin{ 9.f }, dentMaxU{ 0.f };
                int   detN{ 0 };
                float nipHMinU{ 0.f }, coneMaxDeg{ 0.f };
                int   nipHN{ 0 }, nipBehind{ 0 }, flips{ 0 }, turns{ 0 };

                int   capFr{ 0 };
                float capWouldU{ 0.f }, capU{ 0.f };
            };
            Sweep  sw{}, swPend{};
            bool   swOn{ false }, swPendOk{ false };
            float  swS{ 0.f };

            int    rollCapSlipFr{ 0 };
            float  rollCapSlipWouldMax{ 0.f };

            int    freeFr{ 0 };
            float  freeNipMax{ 0.f }, freeCoreMax{ 0.f };

            bool   s1f{ false };
            float  s1fShare{ 0.f };
            float  s1fHeavyF{ 1.f };
            int    s1fWeight{ 0 };
            int    s1fCloth{ 0 };
            std::array<V3, kAllBodies> s1fDl{};
            std::array<std::array<V3, 3>, kAllBodies> s1fBasis{};
            std::array<std::array<float, 3>, kAllBodies> s1fLeashLo{}, s1fLeashHi{};
            std::array<V3, 3> s1fBoxAx{};
            float  s1fBoxLo[3]{}, s1fBoxHi[3]{};
            bool   s1fBoxOn{ false };
            std::array<void*, kAllBodies> s1fTie{}, s1fLeash{};
            void*  s1fBox{ nullptr };
            Engine::TieInfo s1fTieInfo{};
            Engine::TieInfo s1fTieInfo1{};
            MassModel::Tally s1fTally{};
            int    s1fLinks{ 0 };
            std::string s1fWhy;
            float  s1fPrevVS[kAllBodies][3]{};
            bool   s1fPrevOk{ false };
            float  s1fGStand[3]{};
            bool   s1fGStandOk{ false };
            float  s1fGStandTiltDeg{ 0.f };
            std::uint64_t s1fGStandFrame{ 0 };
            bool   s1fGStandSaid{ false };
            float  s1fPinchN{ 0.f }, s1fFingerN{ 0.f };

            float  s1fTieMaxU{ 0.f };
            int    s1fTieMaxI{ -1 }, s1fTieOverFr{ 0 };
            float  s1fLeashMaxU{ 0.f };
            int    s1fLeashMaxI{ -1 }, s1fLeashMaxA{ -1 }, s1fLeashOverFr{ 0 };
            float  s1fBoxOffMax[3]{}, s1fBoxOverMaxU{ 0.f };
            int    s1fBoxEndFr[3]{};
            float  s1fSagU[3]{};
            int    s1fTouchedFr{ 0 }, s1fBothFr{ 0 }, s1fFrames{ 0 };
            int    s1fWcMassFr{ 0 }, s1fWcFitFr{ 0 };

            int    s1fKickFr{ -1 };
            float  s1fKickErr[4]{};
            float  s1fKickDriftU{ 0.f }, s1fKickU{ 0.f };
            std::uint32_t s1fKickGen{ 0 };
            int    s1fKickPend{ 0 };
            int    s1fKickFrames10s{ 900 };

            std::array<void*, kAllBodies> s1fTieMal{};
            std::array<float, kAllBodies> s1fTieStrNow{};
            int    s1fRootBuild{ 0 };
            std::array<void*, kAllBodies> s1fRoot{};
            std::array<void*, kAllBodies> s1fRootMal{};
            std::array<float, kAllBodies> s1fRootStrNow{};
            int    s1fRootHeldFr{ 0 }, s1fRootOffFr{ 0 };
            int    s1fStrWrites{ 0 }, s1fStrRefused{ 0 };

            bool   cl{ false };
            bool   clCaps{ false };
            bool   clBoxOn{ false };
            int    clCloth{ 0 };
            std::array<V3, 3> clBoxAx{};
            float  clBoxLo[3]{}, clBoxHi[3]{};
            std::array<void*, kBodies> clTie{}, clTieMal{};
            void*  clBox{ nullptr };
            MassModel::Tally clTally{};
            std::string clWhy;
            float  clTieStrNow{ 0.f };
            bool   clOn{ false };
            float  clPinchN{ 0.f }, clFingerN{ 0.f };

            int    clFrames{ 0 }, clOnFr{ 0 }, clEdgeOn{ 0 }, clEdgeOff{ 0 }, clWrites{ 0 }, clRefused{ 0 }, clCoreFr{ 0 }, clZetaFr{ 0 };
            float  clTieErrFree{ 0.f }, clTieErrTouch{ 0.f };
            float  clBoxOffMax[3]{}, clBoxOverMaxU{ 0.f };
            int    clSinceOff{ -1 };
            float  clBackVMax{ 0.f };
            float  clBackDMax{ 0.f };

            int    nlbSetFr{ 0 }, nlbSetShellFr{ 0 };
            float  nlbScale{ 1.f }, nlbRScale{ 1.f }, nlbBoundR0{ 0.f };

            bool   nrOn{ false };
            bool   nrDirOk{ false };
            V3     nrDir{};
            float  nrS{ 0.f };
            float  nrL{ 0.f };
            int    nrJoint{ 0 };
            int    nrOther{ -2 };
            float  nrPA[3]{}, nrPB[3]{};
            std::string nrWhy;

            int    nrFrames{ 0 }, nrSw45{ 0 };
            float  nrSwMax{ 0.f }, nrOpenMax{ 0.f };

            std::vector<RE::NiPointer<RE::NiAVObject>> twins;
            RE::NiPointer<RE::NiNode>                  twinAnchor;

            std::vector<RE::NiPointer<RE::NiAVObject>> lay;
            std::vector<int>                           layA, layB;
            std::vector<float>                         layT;
            std::vector<V3>                            layRest;

            bool                          topoB{ false };
            BreastFit::Topology           topo{};
            std::array<int, kAllBodies>   twinOf{};
            std::array<float, kAllBodies> arcW{};
            std::array<float, kAllBodies> gapU{};
            std::vector<int>              itA, itB;
            std::vector<float>            itT;
            std::vector<Pose>             offB;
            int                           nTip{ kStrands };
            int                           tipI[12]{ 3, 6, 9, 12, 15, 18, 21, 24 };
            std::string                   topoLog, gapLog;
            int                           layTouchFr[5]{};
            float                         layDentMax[5]{};
            int                           layLowOutFr{ 0 };
            float                         layLowOutDent{ 0.f };

            std::array<void*, kAllBodies> s1fBack{};

            std::array<Pose, kAllBodies>  live{};
            bool                          liveOk{ false };
        };

        struct CopyCaps {
            float a[kMaxListChildren][3]{}, b[kMaxListChildren][3]{}, r[kMaxListChildren]{};
        };
        struct Copy {
            void*         src{ nullptr };
            void*         bhk{ nullptr };
            int           kind{ 0 };
            int           n{ 0 };
            float         h[3]{};

            std::uint32_t word{ 0 };
            const char*   what{ "" };
            RE::FormID    owner{ 0 };
            bool          seen{ false };
            bool          fixedShape{ false };
            bool          parked{ false };

            std::uint32_t applied{ 0 };
            bool          dyn{ false };
            std::uint32_t gen{ 0 };
            float         massKg{ 0.f };
            float         srcKg{ 0.f };
            bool          massClamped{ false };
            int           hand{ -1 };
            bool          gate{ false };
            int           gateFrames{ 0 };
            bool          ignoreHer{ false };
            float         srcLast[3]{};
            bool          srcLastOk{ false };
            float         devMax{ 0.f };

            int           jumpTestN{ 0 };
            int           jumpFarN{ 0 };
            float         moveMax90M{ 0.f };

            bool          posed{ false };

            float         reach{ 0.f };
            float         gateS{ 0.f };
            bool          gateSOk{ false };
            char          gateHold{ 0 };

            std::uint64_t oneFrame{ 0 };
            bool          onePlaced{ false };
            float         oneOffM{ -1.f };
            float         oneGivenMS{ 0.f };
            float         oneP[3]{};
            float         onePc[3]{};

            std::int32_t  wdJob{ -1 };
            std::uint64_t wdFrame{ 0 };

            const void*   shareShape{ nullptr };
            const void*   shareUser{ nullptr };
            float         bc[3]{};

            std::unique_ptr<CopyCaps> sh{ std::make_unique<CopyCaps>() };
        };

        static_assert(offsetof(Copy, parked) < 64 && offsetof(Copy, seen) < 64 && offsetof(Copy, owner) < 64 && offsetof(Copy, what) < 64 &&
                          offsetof(Copy, applied) < 64,
                      "D4b: the walked fields in the copy record's first line");

        enum GateWhy : int { kGateBorn, kGateJump, kGateUnpark, kGateBack, kGateThaw, kGateReseat, kGateGap, kGateHeldHer, kGateN };
        constexpr const char* kGateName[kGateN] = { "born / remade", "jump", "unparked", "its collision came back", "thaw", "reseat",
                                                    "a frame with no physics", "held-her released" };

        struct ShellSeg {
            float a[3]{}, b[3]{}, r{ 0.f };
            int   side{ 0 }, body{ 0 };
        };
        struct BfwPending;
        struct WdBatch;
        struct Rig {
            RE::FormID    actorId{ 0 };
            std::string   actorName;
            int           slot{ -1 };
            const SoftbodyDef* def{ nullptr };
            bool          viaItem{ true };
            RE::NiPointer<RE::bhkWorld> world;
            const void*   root3D{ nullptr };
            RE::NiPointer<RE::NiAVObject> rootHold;
            RE::NiPointer<RE::NiAVObject> partClone;
            const void*   itemForm{ nullptr };
            const void*   partForm{ nullptr };
            int           bipedIndex{ -1 };
            bool          built{ false }, gaveUp{ false };
            std::vector<Side> sides;
            std::vector<RE::NiPointer<RE::NiAVObject>> excludeNodes;
            float         scale{ 1.f };
            float         lastPos[3]{};
            std::string   lastFail;
            std::uint64_t frames{ 0 };
            bool          firstWriteLogged{ false };
            int           overwritten{ 0 }, reseats{ 0 };
            double        writeUsSum{ 0 }, driveUsSum{ 0 };
            float         writeUsMax{ 0 };
            int           writeN{ 0 }, driveN{ 0 };

            bool          handedCbpc{ false };
            std::vector<std::string> cbpcNodes;
            int           chainOverFrames{ 0 }, chainQuietRounds{ 0 };
            bool          chainQuiet{ false };
            std::string   chainAlsoWhy;
            RE::NiPointer<RE::NiAVObject> ownerNode;
            std::uint32_t armUpper{ 0 }, armLow{ 0 };
            std::uint32_t legMask{ 0 };
            std::string   armLog;

            int           lod{ 0 };
            int           wantLod{ 0 }, wantN{ 0 };
            bool          occSeen{ true }, occInView{ true }, occClear{ true };
            float         occUnseenSec{ 0.f };
            int           occLod{ 0 };
            std::string   occBlocker;

            int           cloth{ 0 }, clothBuilt{ 0 };

            std::uint64_t wornSig{ 0 };
            int           wornN{ 0 };
            std::uint32_t builtGen{ 0 };
            bool          quarter{ false };

            bool          hiddenFit{ false };
            std::uint32_t hiddenGen{ 0 };
            bool          chain{ false };
            std::string   bodyShape;

            void*         priv{ nullptr };
            float         org[3]{};
            std::string   privWhy;

            bool          pcw{ false };
            std::string   pcwWhy;
            int           pcwCarries{ 0 };

            bool          one{ false };

            bool          oneStrip{ false };

            int           oneSrcWords{ 0 }, oneSrcBit7{ 0 }, oneSrcBit13{ 0 };
            const char*   oneSrcBit7What{ nullptr };
            int           oneMarkRewritten{ 0 };

            bool          out{ false };
            std::uint64_t outFrame{ 0 };
            std::chrono::steady_clock::time_point outClock{};
            float         outWcOffMaxU{ 0.f };

            int           outFramesWin{ 0 }, outLeftWin{ 0 }, outBackWin{ 0 }, outFails{ 0 };
            double        outLeaveUsSum{ 0.0 }, outBackUsSum{ 0.0 };
            float         outWcOffMaxWinU{ 0.f };

            int           oneRaisedCopy{ 0 }, oneRaisedShell{ 0 };

            int           keptForced{ 0 }, keptHeavy{ 0 }, keptUnseen{ 0 }, keptDist{ 0 };

            bool          oneCensusDue{ false };

            bool          oneCensusNow{ false };
            std::vector<Copy> copies;

            bool          wdArmed{ false };
            PpbCopyDrive::SlotIndex wdIdx;
            WdBatch*      wdBatch{ nullptr };

            struct WcSpare { void* bhk; int n; };
            std::vector<WcSpare> wcSpare;
            bool          scheduled{ false };
            double        privUsSum{ 0 }, privUsMax{ 0 };
            int           privN{ 0 }, rebases{ 0 }, copyJumps{ 0 }, copyBuilds{ 0 }, copyParks{ 0 }, copyUnparks{ 0 };
            int           copyDropped{ 0 };

            int           npcOffered{ 0 }, npcRefGeneric{ 0 }, npcRefCombat{ 0 };
            bool          npcGateOn{ false }, npcSelfOk{ false };
            int           copyGone{ 0 };
            double        copyUsSum{ 0 }, copyUsMax{ 0 };
            int           copyUsN{ 0 };

            std::uint64_t copyLastFrame{ 0 };
            int           copyRearm{ -1 };
            std::vector<ShellSeg> segs;
            bool          segsOk{ false };

            int           heldHerFrames[2]{};
            int           gateArmed[kGateN]{};
            int           gateCleared{ 0 }, gateFramesMax{ 0 };
            int           gateClearedShallow{ 0 };
            double        gateFramesSum{ 0 };
            int           copyAuthChanges{ 0 }, copyGenRemakes{ 0 }, copyCapped{ 0 }, copyNan{ 0 };
            int           copyCappedTurn{ 0 };
            int           jumpsNpc{ 0 }, jumpsPlayer{ 0 };
            float         ancP[2][3]{}, ancV[2][3]{};
            float         ancP0[2][3]{};

            int           nAnc{ 0 };
            float         copyVmax{ 0.f }, shellVmax{ 0.f };
            double        stepsSum{ 0 };
            int           stepsN{ 0 }, stepsMax{ 0 }, stepsRaised{ 0 };
            float         vFastMax{ 0.f };
            std::vector<float> privSamples, joinSamples;

            RE::NiPointer<RE::NiAVObject> trNode;
            void*         trHead{ nullptr };
            std::vector<void*> trBodies;
            std::vector<std::array<float, 7>> trRel;
            std::array<std::array<float, 3>, kTrStrands> trRoot{};
            std::array<int, kTrStrands> trCount{};
            float         trLinkM{ 0.f }, trRadM{ 0.f };
            int           trJoints{ 0 };
            float         trPenMax{ 0.f }, trStretchMax{ 0.f };
            std::string   trLog;

            bool          rigHost{ false };
            RE::NiPointer<RE::NiAVObject> centre;
            const CopyHostSrc* extra{ nullptr };
            int           nExtra{ 0 };
            int           copySwapped{ 0 };

            bool          extraArms{ false };
            int           copySrcSwitch{ 0 };

            int           softBorn{ 0 };
            float         softOffMaxM{ 0.f };
            int           softQ[11]{}, softQRaw{ 0 }, softMt[8]{}, softMtRaw{ 0 };

            bool          bodyTestOk{ false };

            int           rowsLvl{ 0 };

            const void*   refitGeo{ nullptr };
            std::string   refitShape;
            int           refitVert[2]{ -1, -1 };
            float         refitNip[2][3]{};
            float         refitS[2]{};
            bool          refitUnreadSaid{ false };
            int           refitChecks{ 0 };

            bool          staleFit{ false };
            float         staleMiss{ 0.f };
            std::string   staleLm;
            float         staleLiveS[2]{ -1.f, -1.f }, staleDiskS[2]{ -1.f, -1.f };

            bool          centreWait{ false };
            bool          centreHad[2]{};
            float         centreA[2][3]{}, centreB[2][3]{}, centreR[2]{};

            float         centreCup{ 0.f };

            bool          s1fAny{ false };

            bool          clAny{ false }, clCapsAny{ false }, clBoxAny{ false };

            bool          nrAny{ false };

            std::shared_ptr<BfwPending> bfw;
            bool                        bfwWanted{ false };
            std::string                 bfwWhy;

            bool                        dryUpdate{ false };
            int                         dryCopies{ -1 };

            bool                        ownSkin{ false };

            bool                        layoutB{ false };

            bool                        bfwWorn{ false };
            int                         bfwWornFrom{ 0 }, bfwWornTo{ 0 };
            BreastFitJob::InHash        builtIn{};
            std::uint32_t               ageGen{ AgeGuard::g_genHer.load(std::memory_order_relaxed) };
        };

        std::vector<std::unique_ptr<Rig>> g_rigs;

        std::unordered_map<std::uint64_t, std::string> g_clRefused;

        std::unordered_map<std::uint64_t, std::string> g_nrRefused;

        constexpr int kExtraNipRod = 2;

        std::unordered_map<std::uint64_t, std::string> g_s1fRefused;
        std::uint64_t S1fKey(RE::FormID a_id, std::size_t a_side) { return (static_cast<std::uint64_t>(a_id) << 1) | (a_side & 1u); }

        std::uint32_t g_s1fKickGen = 0;
        float         g_s1fKickU   = 0.f;

        std::unordered_map<RE::FormID, std::string> g_privRefused;

        double g_frameJoinUs = 0.0;

        std::uint32_t g_rebuildGen = 0;
        std::string   g_rebuildWhy;

        bool          g_wcPcwNow       = false;

        int           g_wcRowsNow      = -1;

        int           g_wcFitNow       = -1;
        float         g_wcFitOutUNow   = 0.3f;
        std::uint32_t g_wcTplStampNext = 0;
        std::uint64_t g_wcTplNew = 0, g_wcTplReused = 0, g_wcTplDropped = 0;

        bool WcGuard(const Rig* a_r) {
            return a_r && a_r->built && !a_r->sides.empty() && a_r->slot >= 0 && g_slotWorld[a_r->slot].load(std::memory_order_relaxed);
        }
        bool GameWcAll(const Rig& a_r) {
            for (const auto& sd : a_r.sides)
                if (!sd.wc || !InWorld(sd.wc, a_r.world.get())) return false;
            return true;
        }
        bool TplWcAll(const Rig& a_r) {
            if (a_r.sides.empty()) return false;
            for (const auto& sd : a_r.sides)
                if (!sd.wcTpl || !HkOf(sd.wcTpl)) return false;
            return true;
        }

        bool g_hidden = false;

        std::mutex                     g_bodyChangedMx;
        std::unordered_set<RE::FormID> g_bodyChanged;

        std::unordered_map<RE::FormID, bool> g_skinStale;
        std::uint64_t g_frame = 0;
        std::uint64_t g_leaked = 0;
        std::string   g_jointDefaults;

        using Placement = BreastFitJob::Placement;
        struct FitCache {
            Placement side[2];
            bool      ok[2]{};
        };
        std::unordered_map<RE::FormID, FitCache> g_fitCache;

        constexpr int kPubSlots = 8;
        struct PubCap {
            bool  ok[kPubSlots]{};
            float a[kPubSlots][3]{}, b[kPubSlots][3]{}, r[kPubSlots]{};
            bool  Any() const { for (bool x : ok) if (x) return true; return false; }
        };
        std::mutex                                g_capMx;
        std::unordered_map<std::uint32_t, PubCap> g_capPub;

        void PublishCapsule(std::uint32_t a_id, const PubCap& a_cap) {
            {
                std::lock_guard lk(g_capMx);
                g_capPub[a_id] = a_cap;
            }
            GrabDiag::ForceReDress(a_id);
        }
        void UnpublishCapsule(std::uint32_t a_id, const char* a_why) {
            bool had = false;
            {
                std::lock_guard lk(g_capMx);
                had = g_capPub.erase(a_id) > 0;
            }
            if (!had) return;
            GrabDiag::ForceReDress(a_id);
            if (Tuning::Get().log >= 1.f)
                logger::info("HSB CAPSULE {:08X}: C11 / C12 (+ C19-C24) handed back to PPB's knobs ({})", a_id, a_why ? a_why : "-");
        }

        struct CentrePub {
            bool  ok[2]{};
            float v[2][3]{};
        };
        std::mutex                                   g_centreMx;
        std::unordered_map<std::uint32_t, CentrePub> g_centrePub;

        bool PublishCentre(std::uint32_t a_id, const CentrePub& a_pub) {
            bool moved = false;
            {
                std::lock_guard lk(g_centreMx);
                auto [it, fresh] = g_centrePub.try_emplace(a_id, a_pub);
                if (fresh)
                    moved = a_pub.ok[0] || a_pub.ok[1];
                else {
                    for (int s = 0; s < 2; ++s) {
                        if (it->second.ok[s] != a_pub.ok[s]) moved = true;
                        else if (a_pub.ok[s])
                            for (int k = 0; k < 3; ++k)
                                if (!(std::fabs(it->second.v[s][k] - a_pub.v[s][k]) <= 0.01f)) moved = true;
                    }
                    it->second = a_pub;
                }
            }
            if (moved) GrabDiag::ForceReDress(a_id);
            return moved;
        }
        void UnpublishCentre(std::uint32_t a_id, const char* a_why) {
            bool had = false;
            {
                std::lock_guard lk(g_centreMx);
                if (const auto it = g_centrePub.find(a_id); it != g_centrePub.end()) {
                    had = it->second.ok[0] || it->second.ok[1];
                    g_centrePub.erase(it);
                }
            }
            if (!had) return;
            GrabDiag::ForceReDress(a_id);
            if (Tuning::Get().log >= 1.f)
                logger::info("HSB CENTRE {:08X}: her centre collider is handed back to CapFix's own fit ({})", a_id, a_why ? a_why : "-");
        }

        std::string_view PlainName(std::string_view n) {
            if (n.starts_with("hdtSSEPhysics_AutoRename_")) {
                const auto sp = n.find(' ');
                return sp == std::string_view::npos ? n : n.substr(sp + 1);
            }
            if (n.starts_with("hdtA_") && n.size() > 14 && n[13] == '_') return n.substr(14);
            return n;
        }
        template <class F>
        void Walk(RE::NiAVObject* a_obj, const void* a_skip, F&& a_fn) {
            if (!a_obj || a_obj == a_skip) return;
            if (PpbDecal::SkipFluid(a_obj, 0, "Havok breast build walk")) return;
            a_fn(a_obj);
            if (auto* node = a_obj->AsNode()) {
                for (auto& child : node->GetChildren())
                    if (child) Walk(child.get(), a_skip, a_fn);
            }
        }
        bool IsInside(const RE::NiAVObject* a_obj, const void* a_root) {
            for (auto* p = a_obj; p; p = p->parent)
                if (p == a_root) return true;
            return false;
        }
        float Dist3(const float a[3], const float b[3]) {
            const float d[3] = { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
            return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        }
        float DistV(const V3& a, const V3& b) { return Dist3(a.data(), b.data()); }

        float SkinSpread(const std::array<V3, kBodies>& a_p) {
            V3 c{};
            for (const auto& x : a_p) for (int k = 0; k < 3; ++k) c[k] += x[k] / kBodies;
            double sum = 0.0;
            for (const auto& x : a_p) { const double d = DistV(x, c); sum += d * d; }
            return static_cast<float>(std::sqrt(sum / kBodies));
        }

        struct CoreCap {
            bool        ok{ false };
            V3          a{}, b{};
            float       r{ 0.f }, depth{ 0.f }, tiltDeg{ 0.f }, lift{ 0.f }, wall{ 0.f };
            float       gapTop{ 0.f }, gapBot{ 0.f }, gapNip{ 0.f };
            int         used{ 0 };
            std::string why;
        };
        CoreCap FitCoreCapsule(const std::vector<V3>& a_pts, const V3& a_base, const V3& a_nip, const V3& a_up, const V3& a_top,
                               const std::array<V3, kStrands>& a_roots, float a_gTop, float a_gBot, float a_gNip, float a_back) {
            CoreCap c;
            auto sub = [](const V3& p, const V3& q) { return V3{ p[0] - q[0], p[1] - q[1], p[2] - q[2] }; };
            auto dot = [](const V3& p, const V3& q) { return p[0] * q[0] + p[1] * q[1] + p[2] * q[2]; };
            auto len = [&](const V3& p) { return std::sqrt(dot(p, p)); };
            auto unit = [&](const V3& p) { const float l = len(p); return l > 1e-6f ? V3{ p[0] / l, p[1] / l, p[2] / l } : V3{ 0.f, 0.f, 0.f }; };
            auto at = [](const V3& p, float k, const V3& v) { return V3{ p[0] + k * v[0], p[1] + k * v[1], p[2] + k * v[2] }; };
            const V3 dv = sub(a_nip, a_base);
            c.depth = len(dv);
            if (a_pts.size() < 30) { c.why = "no live skin (default body)"; return c; }
            if (c.depth < 1.f) { c.why = fmt::format("her breast is only {:.2f} u deep", c.depth); return c; }
            const V3 d = unit(dv);
            V3 u = a_up;
            { const float k = dot(u, d); u = unit(V3{ u[0] - k * d[0], u[1] - k * d[1], u[2] - k * d[2] }); }

            V3 cw{};
            for (const auto& r : a_roots) for (int k = 0; k < 3; ++k) cw[k] += r[k] / kStrands;
            double cov[3][3]{};
            for (const auto& r : a_roots)
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j) cov[i][j] += static_cast<double>(r[i] - cw[i]) * (r[j] - cw[j]);
            V3 nw = unit(BreastFit::MinEigVec(cov));
            if (dot(nw, sub(a_nip, cw)) < 0.f) nw = { -nw[0], -nw[1], -nw[2] };

            const V3    e  = unit(sub(a_nip, a_top));
            const float L  = len(sub(a_nip, a_top));
            V3 n;
            { const float k = dot(u, e); n = unit(V3{ -(u[0] - k * e[0]), -(u[1] - k * e[1]), -(u[2] - k * e[2]) }); }
            if (L < 1.f || len(u) < 0.5f || len(n) < 0.5f || len(nw) < 0.5f) { c.why = "her breast's slope / up / chest wall are degenerate"; return c; }
            std::vector<V3> P;
            const size_t stride = (a_pts.size() + 399) / 400;
            for (size_t i = 0; i < a_pts.size(); i += stride) P.push_back(a_pts[i]);
            c.used = static_cast<int>(a_pts.size());

            V3 p1 = std::fabs(nw[0]) < 0.9f ? V3{ 1.f, 0.f, 0.f } : V3{ 0.f, 1.f, 0.f };
            { const float k = dot(p1, nw); p1 = unit(V3{ p1[0] - k * nw[0], p1[1] - k * nw[1], p1[2] - k * nw[2] }); }
            const V3 p2{ nw[1] * p1[2] - nw[2] * p1[1], nw[2] * p1[0] - nw[0] * p1[2], nw[0] * p1[1] - nw[1] * p1[0] };
            std::vector<std::array<float, 3>> proj;
            proj.reserve(P.size());
            for (const auto& p : P) { const V3 q = sub(p, cw); proj.push_back({ dot(q, p1), dot(q, p2), dot(q, nw) }); }
            auto inside = [&](const V3& Q) {
                const V3 q = sub(Q, cw);
                const float qx = dot(q, p1), qy = dot(q, p2), qh = dot(q, nw);
                float bestD2 = 1e18f, bestH = -1e9f;
                for (const auto& pr : proj) {
                    const float d2 = (pr[0] - qx) * (pr[0] - qx) + (pr[1] - qy) * (pr[1] - qy);
                    if (d2 < bestD2) { bestD2 = d2; bestH = pr[2]; }
                }
                return bestD2 <= 1.5f * 1.5f && bestH >= qh;
            };
            auto segInside = [&](const V3& A, const V3& B) {
                return inside(A) && inside(B) && inside(V3{ 0.5f * (A[0] + B[0]), 0.5f * (A[1] + B[1]), 0.5f * (A[2] + B[2]) });
            };

            auto radiusFor = [&](const V3& A, const V3& B, const std::vector<V3>& a_set) {
                const V3 ab = sub(B, A);
                const float abl2 = (std::max)(1e-8f, dot(ab, ab));
                auto distTo = [&](const V3& p, V3& v) {
                    const V3 ap = sub(p, A);
                    const float t = std::clamp(dot(ap, ab) / abl2, 0.f, 1.f);
                    v = { ap[0] - t * ab[0], ap[1] - t * ab[1], ap[2] - t * ab[2] };
                    return len(v);
                };
                float r = 1e9f;
                V3 v;
                for (const auto& p : a_set) {
                    const float dist = distTo(p, v);
                    const float cosT = dist > 1e-6f ? dot(v, u) / dist : 0.f;
                    r = (std::min)(r, dist - (a_gBot + (a_gTop - a_gBot) * 0.5f * (1.f + cosT)));
                }
                r = (std::min)(r, distTo(a_nip, v) - a_gNip);
                return (std::min)(r, (std::min)(dot(sub(A, cw), nw), dot(sub(B, cw), nw)) + a_back);
            };
            struct Best { float score{ -1e18f }, r{ 0.f }; V3 A{}, B{}; float s{ 0.f }, tA{ 0.f }, tB{ 0.f }; } best;
            float bs = 0.5f * c.depth, ba = 0.f, bb = 0.5f * L;
            float ss = 1.2f * c.depth / 6.f, sa = 1.1f * L / 6.f, sb = L / 6.f;
            for (int pass = 0; pass < 3; ++pass) {
                const int   m  = pass == 0 ? 7 : 5;
                const float s0 = pass == 0 ? 0.f : bs - 2.f * ss;
                const float a0 = pass == 0 ? -0.3f * L : ba - 2.f * sa;
                const float b0 = pass == 0 ? 0.f : bb - 2.f * sb;
                for (int i = 0; i < m; ++i)
                    for (int j = 0; j < m; ++j)
                        for (int k = 0; k < m; ++k) {
                            const float sv = (std::max)(0.f, s0 + i * ss), tA = a0 + j * sa, tB = (std::min)(L, b0 + k * sb);
                            if (tB <= tA + 0.05f) continue;
                            const V3 base = at(a_top, sv, n);
                            const V3 A = at(base, tA, e), B = at(base, tB, e);
                            const float r = radiusFor(A, B, P);
                            const float score = r >= 0.5f && segInside(A, B) ? 3.14159265f * r * r * (tB - tA) + 4.18879f * r * r * r
                                                                            : -1.f + (std::min)(r, 0.f);
                            if (score > best.score) best = { score, r, A, B, sv, tA, tB };
                        }
                bs = best.s; ba = best.tA; bb = best.tB;
                ss *= 0.5f; sa *= 0.5f; sb *= 0.5f;
            }
            float r = (std::min)(best.r, radiusFor(best.A, best.B, a_pts));
            V3 A = best.A, B = best.B;
            if (r >= 0.5f && segInside(A, B)) {
                auto fits = [&](float a_k) {
                    const V3 A2 = at(A, -a_k, n), B2 = at(B, -a_k, n);
                    return radiusFor(A2, B2, P) >= r - 1e-4f && segInside(A2, B2);
                };
                const float step = (std::max)(0.05f, (std::min)(0.25f, 0.25f * r));
                float lo = 0.f, hi = -1.f;
                for (float k = step; k <= 2.f * c.depth; k += step) {
                    if (fits(k)) lo = k;
                    else { hi = k; break; }
                }
                if (hi > 0.f)
                    for (int it = 0; it < 12; ++it) {
                        const float mid = 0.5f * (lo + hi);
                        if (fits(mid)) lo = mid;
                        else hi = mid;
                    }
                c.lift = lo;
                A = at(A, -lo, n);
                B = at(B, -lo, n);
                r = (std::min)(r, radiusFor(A, B, a_pts));
            }
            c.a = A;
            c.b = B;
            c.r = r;
            const V3 ab = sub(B, A);
            c.tiltDeg = std::atan2(-dot(ab, u), dot(ab, d)) * 57.2958f;
            c.wall    = (std::min)(dot(sub(A, cw), nw), dot(sub(B, cw), nw)) - r;

            c.gapTop = c.gapBot = 1e9f;
            {
                const float abl2 = (std::max)(1e-8f, dot(ab, ab));
                auto seg = [&](const V3& p, V3& v) {
                    const V3 ap = sub(p, A);
                    const float t = std::clamp(dot(ap, ab) / abl2, 0.f, 1.f);
                    v = { ap[0] - t * ab[0], ap[1] - t * ab[1], ap[2] - t * ab[2] };
                    return len(v);
                };
                V3 v;
                for (const auto& p : a_pts) {
                    const float dist = seg(p, v);
                    if (dist < 1e-6f) continue;
                    const float cosT = dot(v, u) / dist;
                    if (cosT > 0.7f) c.gapTop = (std::min)(c.gapTop, dist - r);
                    if (cosT < -0.7f) c.gapBot = (std::min)(c.gapBot, dist - r);
                }
                c.gapNip = seg(a_nip, v) - r;
            }
            if (c.gapTop > 1e8f) c.gapTop = -1.f;
            if (c.gapBot > 1e8f) c.gapBot = -1.f;
            if (r < 0.5f) { c.why = fmt::format("no room: the biggest capsule with these gaps is r {:.2f} u (PPB's floor 0.5)", r); return c; }
            if (!segInside(A, B)) { c.why = "no capsule found INSIDE her breast with these gaps"; return c; }
            c.ok = true;
            return c;
        }

        V3 ChestWallNormal(const std::array<V3, kStrands>& a_roots, const V3& a_nip) {
            V3 cw{};
            for (const auto& r : a_roots)
                for (int k = 0; k < 3; ++k) cw[k] += r[k] / kStrands;
            double cov[3][3]{};
            for (const auto& r : a_roots)
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j) cov[i][j] += static_cast<double>(r[i] - cw[i]) * (r[j] - cw[j]);
            V3 n = BreastFit::MinEigVec(cov);
            const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (!(l > 1e-6f)) return { 0.f, 1.f, 0.f };
            for (float& x : n) x /= l;
            if (n[0] * (a_nip[0] - cw[0]) + n[1] * (a_nip[1] - cw[1]) + n[2] * (a_nip[2] - cw[2]) < 0.f) n = { -n[0], -n[1], -n[2] };
            return n;
        }

        RE::NiAVObject* Spine2Above(RE::NiAVObject* a_node) {
            for (RE::NiAVObject* p = a_node ? a_node->parent : nullptr; p; p = p->parent)
                if (_stricmp(p->name.c_str(), "NPC Spine2 [Spn2]") == 0) return p;
            return nullptr;
        }

        namespace wcfit {
            constexpr double kOutW      = 10.0;
            constexpr int    kMinFoot   = 50;
            constexpr int    kSearchPts = 256;
            struct Row {
                V3    a{}, b{};
                float r{ 0.f };
            };
            struct RowFit {
                bool        fitted{ false };
                const char* why{ "not run" };
                Row         out{};
                float       move{ 0.f }, turnA{ 0.f }, turnB{ 0.f }, size{ 1.f };
                int         foot{ 0 }, used{ 0 }, evals{ 0 };
            };
            struct Cover {
                int   in{ 0 }, pts{ 0 };
                float outMax{ 0.f }, pastMax{ 0.f };
            };

            inline double SegE(const double p[3], const double A[3], const double B[3], double r) {
                const double ab[3] = { B[0] - A[0], B[1] - A[1], B[2] - A[2] };
                const double l2    = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
                double       t     = l2 > 1e-12 ? ((p[0] - A[0]) * ab[0] + (p[1] - A[1]) * ab[1] + (p[2] - A[2]) * ab[2]) / l2 : 0.0;
                t                  = t < 0.0 ? 0.0 : (t > 1.0 ? 1.0 : t);
                const double d[3]  = { p[0] - A[0] - t * ab[0], p[1] - A[1] - t * ab[1], p[2] - A[2] - t * ab[2] };
                return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) - r;
            }
            inline double RowE(const V3& a_p, const Row& a_w) {
                const double P[3] = { a_p[0], a_p[1], a_p[2] }, A[3] = { a_w.a[0], a_w.a[1], a_w.a[2] }, B[3] = { a_w.b[0], a_w.b[1], a_w.b[2] };
                return SegE(P, A, B, a_w.r);
            }

            inline void Assign(const Row* a_rows, int a_n, const std::vector<V3>& a_pts, std::vector<int>& a_who) {
                a_who.assign(a_pts.size(), -1);
                for (std::size_t i = 0; i < a_pts.size(); ++i) {
                    double best = 1e300;
                    for (int q = 0; q < a_n; ++q) {
                        const double e = RowE(a_pts[i], a_rows[q]);
                        if (std::isfinite(e) && e < best) { best = e; a_who[i] = q; }
                    }
                }
            }

            inline Cover Coverage(const Row* a_rows, int a_n, const std::vector<V3>& a_pts) {
                Cover c;
                for (const auto& p : a_pts) {
                    double e    = 1e300;
                    bool   fine = a_n > 0;
                    for (int q = 0; q < a_n && fine; ++q) {
                        const double eq = RowE(p, a_rows[q]);
                        fine            = std::isfinite(eq);
                        if (eq < e) e = eq;
                    }
                    if (!fine) continue;
                    ++c.pts;
                    if (e > 0.0) c.outMax = (std::max)(c.outMax, static_cast<float>(e));
                    else {
                        ++c.in;
                        c.pastMax = (std::max)(c.pastMax, static_cast<float>(-e));
                    }
                }
                return c;
            }

            inline bool FitRow(const Row& a_in, const std::vector<V3>& a_foot, float a_outU, RowFit& o) {
                o = RowFit{};
                const double A0[3] = { a_in.a[0], a_in.a[1], a_in.a[2] }, B0[3] = { a_in.b[0], a_in.b[1], a_in.b[2] }, r0 = a_in.r;
                const double outU  = std::isfinite(a_outU) && a_outU > 0.f ? static_cast<double>(a_outU) : 0.0;
                for (double v : { A0[0], A0[1], A0[2], B0[0], B0[1], B0[2], r0 })
                    if (!std::isfinite(v)) { o.why = "a start that is not a number"; return false; }
                if (!(r0 > 0.0)) { o.why = "a start without a radius"; return false; }
                std::vector<std::size_t> okIdx;
                okIdx.reserve(a_foot.size());
                for (std::size_t i = 0; i < a_foot.size(); ++i)
                    if (std::isfinite(a_foot[i][0]) && std::isfinite(a_foot[i][1]) && std::isfinite(a_foot[i][2])) okIdx.push_back(i);
                o.foot = static_cast<int>(okIdx.size());
                if (o.foot < kMinFoot) { o.why = "fewer than 50 of her mound points on it"; return false; }
                const double M0[3] = { 0.5 * (A0[0] + B0[0]), 0.5 * (A0[1] + B0[1]), 0.5 * (A0[2] + B0[2]) };
                const double h0[3] = { 0.5 * (A0[0] - B0[0]), 0.5 * (A0[1] - B0[1]), 0.5 * (A0[2] - B0[2]) };
                const double L     = std::sqrt(h0[0] * h0[0] + h0[1] * h0[1] + h0[2] * h0[2]);

                double hu[3] = { 0.0, 0.0, 1.0 };
                if (L > 1e-9) for (int k = 0; k < 3; ++k) hu[k] = h0[k] / L;
                const double ref[3] = { std::fabs(hu[2]) < 0.9 ? 0.0 : 1.0, 0.0, std::fabs(hu[2]) < 0.9 ? 1.0 : 0.0 };
                double       e1[3]  = { hu[1] * ref[2] - hu[2] * ref[1], hu[2] * ref[0] - hu[0] * ref[2], hu[0] * ref[1] - hu[1] * ref[0] };
                const double l1     = std::sqrt(e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2]);
                for (double& v : e1) v /= l1;
                const double e2[3] = { hu[1] * e1[2] - hu[2] * e1[1], hu[2] * e1[0] - hu[0] * e1[2], hu[0] * e1[1] - hu[1] * e1[0] };

                const std::size_t n    = okIdx.size();
                const std::size_t step = (std::max)(std::size_t{ 1 }, (n + static_cast<std::size_t>(kSearchPts) - 1) / static_cast<std::size_t>(kSearchPts));
                std::vector<double> P;
                P.reserve(3 * (n / step + 1));
                for (std::size_t i = 0; i < n; i += step) {
                    const V3& p = a_foot[okIdx[i]];
                    P.insert(P.end(), { static_cast<double>(p[0]), static_cast<double>(p[1]), static_cast<double>(p[2]) });
                }
                o.used = static_cast<int>(P.size() / 3);
                constexpr double kDeg = 3.14159265358979323846 / 180.0;
                const auto rot = [](const double v[3], const double k[3], double a, double out[3]) {
                    const double c = std::cos(a), s = std::sin(a), kv = k[0] * v[0] + k[1] * v[1] + k[2] * v[2];
                    const double x[3] = { k[1] * v[2] - k[2] * v[1], k[2] * v[0] - k[0] * v[2], k[0] * v[1] - k[1] * v[0] };
                    for (int j = 0; j < 3; ++j) out[j] = v[j] * c + x[j] * s + k[j] * kv * (1.0 - c);
                };
                const auto geo = [&](const double x[6], double A[3], double B[3], double& r) {
                    double t[3], h[3];
                    rot(h0, e1, x[3] * kDeg, t);
                    rot(t, e2, x[4] * kDeg, h);
                    for (int k = 0; k < 3; ++k) {
                        A[k] = M0[k] + x[k] + x[5] * h[k];
                        B[k] = M0[k] + x[k] - x[5] * h[k];
                    }
                    r = x[5] * r0;
                };
                const auto cost = [&](const double x[6]) {
                    ++o.evals;
                    if (!(x[5] > 0.3)) return 1e300;
                    double A[3], B[3], r;
                    geo(x, A, B, r);
                    double sum = 0.0;
                    for (std::size_t i = 0; i + 2 < P.size(); i += 3) {
                        const double e = SegE(&P[i], A, B, r);
                        if (e > 0.0) sum += kOutW * e * e;
                        else if (-e > outU) sum += (-e - outU) * (-e - outU);
                    }
                    const double c = sum / static_cast<double>(P.size() / 3);
                    return std::isfinite(c) ? c : 1e300;
                };
                double x[6]    = { 0.0, 0.0, 0.0, 0.0, 0.0, 1.0 };
                double c       = cost(x);
                double step6[6] = { 1.0, 1.0, 1.0, 8.0, 8.0, 0.1 };
                for (int round = 0; round < 5; ++round) {
                    for (int d = 0; d < 6; ++d)
                        for (int sg = 1; sg >= -1; sg -= 2)
                            for (int k = 0; k < 16; ++k) {
                                double x2[6] = { x[0], x[1], x[2], x[3], x[4], x[5] };
                                x2[d] += sg * step6[d];
                                const double c2 = cost(x2);
                                if (c2 < c - 1e-12) { std::memcpy(x, x2, sizeof x); c = c2; }
                                else break;
                            }
                    for (double& s : step6) s *= 0.5;
                }
                double A[3], B[3], r;
                geo(x, A, B, r);
                bool fin = std::isfinite(c) && c < 1e299 && std::isfinite(r) && r > 0.0;
                for (int k = 0; k < 3; ++k) fin = fin && std::isfinite(A[k]) && std::isfinite(B[k]);
                if (!fin) { o.why = "a fit that is not a number"; return false; }
                for (int k = 0; k < 3; ++k) {
                    o.out.a[k] = static_cast<float>(A[k]);
                    o.out.b[k] = static_cast<float>(B[k]);
                }
                o.out.r  = static_cast<float>(r);
                o.move   = static_cast<float>(std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]));
                o.turnA  = static_cast<float>(x[3]);
                o.turnB  = static_cast<float>(x[4]);
                o.size   = static_cast<float>(x[5]);
                o.fitted = true;
                o.why    = "fitted";
                return true;
            }

            inline int FitSide(const Row* a_skin, int a_n, const std::vector<V3>& a_mound, float a_outU, RowFit* a_out) {
                std::vector<int> who;
                Assign(a_skin, a_n, a_mound, who);
                int nFit = 0;
                for (int k = 0; k < a_n; ++k) {
                    std::vector<V3> foot;
                    for (std::size_t i = 0; i < a_mound.size(); ++i)
                        if (who[i] == k) foot.push_back(a_mound[i]);
                    nFit += FitRow(a_skin[k], foot, a_outU, a_out[k]) ? 1 : 0;
                }
                return nFit;
            }

            inline Row OnTop(const Row& a_fit, const Row& a_today, const Row& a_skin) {
                Row o = a_fit;
                for (int c = 0; c < 3; ++c) {
                    o.a[c] += a_today.a[c] - a_skin.a[c];
                    o.b[c] += a_today.b[c] - a_skin.b[c];
                }
                o.r += a_today.r - a_skin.r;
                return o;
            }
        }

        struct BFrame {
            bool  ok{ false };
            V3    Bc{}, c0{}, N{}, d{}, u{}, o{};
            float S{ 0.f };
            std::string why;
        };
        BFrame FrameOf(const Placement& a_p, const std::array<V3, kStrands>& a_roots, const V3& a_up) {
            BFrame f;
            for (const auto& q : a_p.base)
                for (int k = 0; k < 3; ++k) f.Bc[k] += q[k] / kStrands;
            for (const auto& q : a_roots)
                for (int k = 0; k < 3; ++k) f.c0[k] += q[k] / kStrands;
            f.N = a_p.skin[0];
            const V3 dn{ f.N[0] - f.Bc[0], f.N[1] - f.Bc[1], f.N[2] - f.Bc[2] };
            const float depth = std::sqrt(dn[0] * dn[0] + dn[1] * dn[1] + dn[2] * dn[2]);
            if (!(depth >= 0.5f)) { f.why = fmt::format("her breast is only {:.2f} u deep", depth); return f; }
            f.d = { dn[0] / depth, dn[1] / depth, dn[2] / depth };
            auto flatUnit = [&](V3 p, const V3& n1, const V3* n2) {
                float k = p[0] * n1[0] + p[1] * n1[1] + p[2] * n1[2];
                for (int q = 0; q < 3; ++q) p[q] -= k * n1[q];
                if (n2) {
                    k = p[0] * (*n2)[0] + p[1] * (*n2)[1] + p[2] * (*n2)[2];
                    for (int q = 0; q < 3; ++q) p[q] -= k * (*n2)[q];
                }
                const float l = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
                return l > 1e-6f ? V3{ p[0] / l, p[1] / l, p[2] / l } : V3{ 0.f, 0.f, 0.f };
            };
            f.u = flatUnit(a_up, f.d, nullptr);
            f.o = flatUnit(V3{ a_roots[2][0] - f.c0[0], a_roots[2][1] - f.c0[1], a_roots[2][2] - f.c0[2] }, f.d, &f.u);
            const float lu = f.u[0] * f.u[0] + f.u[1] * f.u[1] + f.u[2] * f.u[2], lo = f.o[0] * f.o[0] + f.o[1] * f.o[1] + f.o[2] * f.o[2];
            if (lu < 0.25f || lo < 0.25f) { f.why = "her breast's up / outside directions are degenerate"; return f; }
            const V3 cn{ f.N[0] - f.c0[0], f.N[1] - f.c0[1], f.N[2] - f.c0[2] };
            f.S = a_p.H > 0.5f ? a_p.H : std::sqrt(cn[0] * cn[0] + cn[1] * cn[1] + cn[2] * cn[2]);
            f.ok = true;
            return f;
        }

        struct LocGaps { float top, bottom, inner, outer, front; };
        float LocFrac(const BFrame& a_f, const V3& a_p, const LocGaps& a_g) {
            V3 v{ a_p[0] - a_f.Bc[0], a_p[1] - a_f.Bc[1], a_p[2] - a_f.Bc[2] };
            const float along = v[0] * a_f.d[0] + v[1] * a_f.d[1] + v[2] * a_f.d[2];
            for (int k = 0; k < 3; ++k) v[k] -= along * a_f.d[k];
            const float n = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            if (!(n > 1e-4f)) return a_g.front;
            const float cu = (v[0] * a_f.u[0] + v[1] * a_f.u[1] + v[2] * a_f.u[2]) / n;
            const float co = (v[0] * a_f.o[0] + v[1] * a_f.o[1] + v[2] * a_f.o[2]) / n;
            const float up = (std::max)(cu, 0.f), dn = (std::max)(-cu, 0.f), ou = (std::max)(co, 0.f), in = (std::max)(-co, 0.f);
            return up * up * a_g.top + dn * dn * a_g.bottom + ou * ou * a_g.outer + in * in * a_g.inner;
        }
        LocGaps L2Gaps(const Tuning::Values& a_tv) { return { a_tv.sbBallGapTop, a_tv.sbBallGapBottom, a_tv.sbBallGapInner, a_tv.sbBallGapOuter, a_tv.sbBallGapFront }; }
        LocGaps L3Gaps(const Tuning::Values& a_tv) { return { a_tv.sbL3GapTop, a_tv.sbL3GapBottom, a_tv.sbL3GapInner, a_tv.sbL3GapOuter, a_tv.sbL3GapFront }; }

        constexpr int kL3Roles = Tuning::Values::kL3Roles;
        constexpr const char* kL3RoleName[kL3Roles] = { "CENTRE", "UPPER-INNER", "LOWER", "OUTER" };
        constexpr int kL3DefEnd[kL3Roles][2] = { { 0, 0 }, { 1, 19 }, { 10, 16 }, { 4, 10 } };
        inline int L3Child(int a_role, int a_side) { return a_role == 0 ? 11 + a_side : 17 + 2 * a_role + a_side; }
        inline bool L3OfChild(int a_child, int& a_role, int& a_side) {
            if (a_child == 11 || a_child == 12) { a_role = 0; a_side = a_child - 11; return true; }
            if (a_child >= 19 && a_child <= 24) { a_role = (a_child - 17) / 2; a_side = (a_child - 17) % 2; return true; }
            return false;
        }

        struct Spine2Cap {
            bool        ok{ false };
            int         role{ 0 };
            V3          a{}, b{};
            float       r{ 0.f }, S{ 0.f }, slide{ 0.f }, Lax{ 0.f };
            float       gapTip{ 0.f };
            float       gapTop{ 1e9f }, gapBot{ 1e9f }, gapBotOut{ 1e9f }, gapSide{ 1e9f };
            float       tiltDownDeg{ 0.f }, tiltOutDeg{ 0.f };
            int         inside{ 0 }, mound{ 0 }, endA{ 0 }, endB{ 0 };
            bool        belowMin{ false }, topOver{ false }, defaultBody{ false };
            bool        bodyFrame{ false };
            bool        botOver{ false };
            bool        edited{ false };
            bool        ball{ false };
            float       ballT{ 0.f }, ballUp{ 0.f }, ballOut{ 0.f };
            std::string why;
        };
        namespace l3 {
            inline V3   Sub(const V3& p, const V3& q) { return { p[0] - q[0], p[1] - q[1], p[2] - q[2] }; }
            inline float Dot(const V3& p, const V3& q) { return p[0] * q[0] + p[1] * q[1] + p[2] * q[2]; }
            inline float Len(const V3& p) { return std::sqrt(Dot(p, p)); }
            inline V3   Unit(const V3& p) { const float l = Len(p); return l > 1e-6f ? V3{ p[0] / l, p[1] / l, p[2] / l } : V3{ 0.f, 0.f, 0.f }; }
            inline V3   At(const V3& p, float k, const V3& v) { return { p[0] + k * v[0], p[1] + k * v[1], p[2] + k * v[2] }; }

            inline float SegDist(const V3& p, const V3& A, const V3& B, V3& v) {
                const V3 ab = Sub(B, A), ap = Sub(p, A);
                const float t = std::clamp(Dot(ap, ab) / (std::max)(1e-8f, Dot(ab, ab)), 0.f, 1.f);
                v = { ap[0] - t * ab[0], ap[1] - t * ab[1], ap[2] - t * ab[2] };
                return Len(v);
            }

            float RadiusFor(const V3& A, const V3& B, const std::vector<V3>& a_set, const std::vector<float>& a_gap) {
                float r = 1e9f;
                V3 v;
                for (size_t i = 0; i < a_set.size(); ++i) r = (std::min)(r, SegDist(a_set[i], A, B, v) - a_gap[i]);
                return r;
            }

            void MeasureGaps(Spine2Cap& c, const BFrame& f, const std::vector<V3>& a_set, const Tuning::Values& a_tv) {
                V3 v;
                for (const auto& p : a_set) {
                    const float dist = SegDist(p, c.a, c.b, v);
                    if (dist < 1e-6f) continue;
                    const float g = dist - c.r, cu = Dot(v, f.u) / dist, co = Dot(v, f.o) / dist;
                    if (g < -1e-6f) ++c.inside;
                    if (cu > 0.7f) c.gapTop = (std::min)(c.gapTop, g);
                    if (cu < -0.7f) c.gapBot = (std::min)(c.gapBot, g);
                    if (cu < -0.3f && co > 0.3f) c.gapBotOut = (std::min)(c.gapBotOut, g);
                    if (std::fabs(cu) < 0.3f) c.gapSide = (std::min)(c.gapSide, g);
                }
                c.topOver = c.gapTop < 1e8f && c.gapTop > (std::max)(0.05f, a_tv.sbL3GapTop + 0.02f) * c.S;
                c.botOver = c.gapBot < 1e8f && c.gapBot > (std::max)(0.20f, a_tv.sbL3GapBottom + 0.05f) * c.S;
            }

            void Edit(Spine2Cap& c, const BFrame& f, const Tuning::Values& a_tv, int a_role) {
                auto shift = [&](V3& p, float a_up, float a_out, float a_fwd) {
                    if (a_up == 0.f && a_out == 0.f && a_fwd == 0.f) return;
                    for (int k = 0; k < 3; ++k) p[k] += (a_up * f.u[k] + a_out * f.o[k] + a_fwd * f.d[k]) * 0.01f * c.S;
                    c.edited = true;
                };
                shift(c.a, a_tv.l3AUp[a_role], a_tv.l3AOut[a_role], a_tv.l3AFwd[a_role]);
                shift(c.b, a_tv.l3BUp[a_role], a_tv.l3BOut[a_role], a_tv.l3BFwd[a_role]);
                if (a_tv.l3R[a_role] != 0.f) { c.r = (std::max)(0.1f, c.r * (1.f + 0.01f * a_tv.l3R[a_role])); c.edited = true; }
            }

            std::vector<V3> SkinOf(const Placement& a_p, bool& a_default) {
                a_default = a_p.pts.size() < 30;
                if (!a_default) return a_p.pts;
                return std::vector<V3>(a_p.skin.begin(), a_p.skin.end());
            }

            bool PokeTravel(const V3& a_N, const V3& a_d, const V3& a_A, const V3& a_B, float a_r, float a_tMax, float& a_t) {
                V3   v;
                auto f = [&](float t) { return SegDist(At(a_N, -t, a_d), a_A, a_B, v) - a_r; };
                a_t = 0.f;
                if (!(f(0.f) > 0.f)) return true;
                constexpr float kG = 0.6180340f;
                float lo = 0.f, hi = a_tMax, x1 = hi - kG * (hi - lo), x2 = lo + kG * (hi - lo), f1 = f(x1), f2 = f(x2);
                for (int i = 0; i < 64; ++i) {
                    if (f1 <= f2) { hi = x2; x2 = x1; f2 = f1; x1 = hi - kG * (hi - lo); f1 = f(x1); }
                    else          { lo = x1; x1 = x2; f1 = f2; x2 = lo + kG * (hi - lo); f2 = f(x2); }
                }
                float tm = 0.5f * (lo + hi);
                if (f(tm) > 0.f) {
                    if (f(a_tMax) > 0.f) return false;
                    tm = a_tMax;
                }
                float r0 = 0.f, r1 = tm;
                for (int i = 0; i < 48; ++i) {
                    const float m = 0.5f * (r0 + r1);
                    if (f(m) > 0.f) r0 = m; else r1 = m;
                }
                a_t = r1;
                return true;
            }

            struct CentreFit {
                bool        ok{ false };
                float       s{ 0.f };
                V3          u{};
                bool        met0{ false }, met1{ false };
                float       t0{ 0.f }, t1{ 0.f };
                float       g0{ 0.f }, g1{ 0.f };
                float       guard{ 0.f };
                bool        guardStop{ false };
                bool        domainEnd{ false };
                const char* why{ "" };
            };
            CentreFit CentreSolve(const V3& a_N, const V3& a_d, float a_S, const V3& a_A, const V3& a_B, float a_r, const std::vector<V3>& a_skin, float a_reach,
                                  float a_skinU) {
                CentreFit c;
                if (!(a_S > 0.5f) || !(a_r > 0.f)) { c.why = "no depth / no radius"; return c; }
                if (a_skin.empty()) { c.why = "no mound skin point to guard against - not moved"; return c; }
                const V3 mid{ 0.5f * (a_A[0] + a_B[0]), 0.5f * (a_A[1] + a_B[1]), 0.5f * (a_A[2] + a_B[2]) };
                c.u = Unit(Sub(a_N, mid));
                if (!(Dot(c.u, c.u) > 0.25f)) { c.why = "its middle sits on her nipple"; return c; }
                const float tMax = 2.f * a_S;
                auto travel = [&](float s, float& t) { return PokeTravel(a_N, a_d, At(a_A, s, c.u), At(a_B, s, c.u), a_r, tMax, t); };
                auto gapAt  = [&](float s) {
                    const V3 A = At(a_A, s, c.u), B = At(a_B, s, c.u);
                    V3       v;
                    float    g = 1e9f;
                    for (const auto& q : a_skin) g = (std::min)(g, SegDist(q, A, B, v) - a_r);
                    return g;
                };
                c.met0 = travel(0.f, c.t0);
                c.g0   = gapAt(0.f);
                const float T = a_reach * a_S;
                float lo = -0.5f * a_S, hi = a_S;
                for (int i = 0; i < 40; ++i) {
                    const float m = 0.5f * (lo + hi);
                    float       t = 0.f;
                    if (travel(m, t) && t < T) hi = m; else lo = m;
                }
                float s = 0.5f * (lo + hi);
                c.domainEnd = s < -0.5f * a_S + 0.001f * a_S || s > a_S - 0.001f * a_S;
                c.guard     = (std::min)(a_skinU, c.g0);
                if (gapAt(s) < c.guard) {
                    c.guardStop = true;
                    float lo2 = 0.f, hi2 = s;
                    for (int i = 0; i < 40; ++i) {
                        const float m = 0.5f * (lo2 + hi2);
                        if (gapAt(m) >= c.guard) lo2 = m; else hi2 = m;
                    }
                    s = lo2;
                }
                c.s    = s;
                c.met1 = travel(s, c.t1);
                c.g1   = gapAt(s);
                c.ok   = std::isfinite(c.s) && std::isfinite(c.g1);
                if (!c.ok) c.why = "not a number";
                return c;
            }

            CentreFit CentreAt(const V3& a_N, const V3& a_d, float a_S, const V3& a_A, const V3& a_B, float a_r, const std::vector<V3>& a_skin, float a_s,
                               float a_skinU) {
                CentreFit c;
                if (!(a_S > 0.5f) || !(a_r > 0.f)) { c.why = "no depth / no radius"; return c; }
                if (a_skin.empty()) { c.why = "no mound skin point to guard against - not moved"; return c; }
                if (!std::isfinite(a_s)) { c.why = "its slide is not a number"; return c; }
                const V3 mid{ 0.5f * (a_A[0] + a_B[0]), 0.5f * (a_A[1] + a_B[1]), 0.5f * (a_A[2] + a_B[2]) };
                c.u = Unit(Sub(a_N, mid));
                if (!(Dot(c.u, c.u) > 0.25f)) { c.why = "its middle sits on her nipple"; return c; }
                const float tMax = 2.f * a_S;
                auto travel = [&](float s, float& t) { return PokeTravel(a_N, a_d, At(a_A, s, c.u), At(a_B, s, c.u), a_r, tMax, t); };
                auto gapAt  = [&](float s) {
                    const V3 A = At(a_A, s, c.u), B = At(a_B, s, c.u);
                    V3       v;
                    float    g = 1e9f;
                    for (const auto& q : a_skin) g = (std::min)(g, SegDist(q, A, B, v) - a_r);
                    return g;
                };
                c.met0  = travel(0.f, c.t0);
                c.g0    = gapAt(0.f);
                c.guard = (std::min)(a_skinU, c.g0);
                float s = a_s;
                if (gapAt(s) < c.guard) {
                    c.guardStop = true;
                    float lo2 = 0.f, hi2 = s;
                    for (int i = 0; i < 40; ++i) {
                        const float m = 0.5f * (lo2 + hi2);
                        if (gapAt(m) >= c.guard) lo2 = m; else hi2 = m;
                    }
                    s = lo2;
                }
                c.s    = s;
                c.met1 = travel(s, c.t1);
                c.g1   = gapAt(s);
                c.ok   = std::isfinite(c.s) && std::isfinite(c.g1);
                if (!c.ok) c.why = "not a number";
                return c;
            }

            struct CentreRuleOut {
                CentreFit fit;
                float     base{ 0.f }, extra{ 0.f }, E{ 0.f };
                bool      baseOn{ false }, slide{ false };
            };
            CentreRuleOut CentreRule(const V3& a_N, const V3& a_d, float a_S, const V3& a_A, const V3& a_B, float a_r, const std::vector<V3>& a_skin, float a_reach,
                                     float a_skinU, float a_cup, float a_projS, float a_gain) {
                CentreRuleOut o;
                o.baseOn = a_reach >= 0.05f;
                o.E      = a_cup > 0.f ? a_S - a_projS * a_cup : 0.f;
                o.extra  = (a_cup > 0.f && o.E > 0.f) ? a_gain * o.E : 0.f;
                if (!(std::isfinite(o.extra))) o.extra = std::nanf("");
                if (o.baseOn) {
                    o.fit = CentreSolve(a_N, a_d, a_S, a_A, a_B, a_r, a_skin, a_reach, a_skinU);
                    if (!o.fit.ok) return o;
                    o.base = o.fit.s;
                    if (!(o.extra != 0.f)) {
                        o.slide = true;
                        return o;
                    }
                    const bool dom = o.fit.domainEnd;
                    o.fit          = CentreAt(a_N, a_d, a_S, a_A, a_B, a_r, a_skin, o.base + o.extra, a_skinU);
                    o.fit.domainEnd = dom;
                    o.slide         = o.fit.ok;
                    return o;
                }
                o.fit   = CentreAt(a_N, a_d, a_S, a_A, a_B, a_r, a_skin, o.extra, a_skinU);
                o.slide = o.fit.ok && o.extra != 0.f;
                return o;
            }

            V3 BindBodyToAnchor(const float a_rtT[3], const float a_rtR[9], const float a_bT[3], const float a_bR[9], const float a_p[3], float a_es) {
                float q[3], m[3];
                for (int i = 0; i < 3; ++i) q[i] = a_p[i] / a_es;
                for (int i = 0; i < 3; ++i) m[i] = a_rtT[i] + a_rtR[3 * i] * q[0] + a_rtR[3 * i + 1] * q[1] + a_rtR[3 * i + 2] * q[2] - a_bT[i];
                V3 o{};
                for (int c = 0; c < 3; ++c) o[c] = a_bR[c] * m[0] + a_bR[3 + c] * m[1] + a_bR[6 + c] * m[2];
                return o;
            }

            V3 BindAnchorToBody(const float a_rtR[9], const float a_bR[9], const V3& a_v) {
                float m[3];
                for (int i = 0; i < 3; ++i) m[i] = a_bR[3 * i] * a_v[0] + a_bR[3 * i + 1] * a_v[1] + a_bR[3 * i + 2] * a_v[2];
                V3 o{};
                for (int c = 0; c < 3; ++c) o[c] = a_rtR[c] * m[0] + a_rtR[3 + c] * m[1] + a_rtR[6 + c] * m[2];
                return o;
            }

            float FitCapsuleLM(const std::vector<V3>& a_pts, V3& a_A, V3& a_B, float& a_r, const V3& a_A0, const V3& a_B0, float a_r0, float a_maxMove,
                               float a_rMax, int& a_iters) {
                constexpr double kPrior = 0.3;
                const V3    A0 = a_A0, B0 = a_B0;
                const float r0 = a_r0;
                auto clampMove = [&](V3& p, const V3& p0) {
                    const V3 d = Sub(p, p0);
                    const float l = Len(d);
                    if (l > a_maxMove) p = At(p0, a_maxMove / l, d);
                };
                auto cost = [&](const V3& A, const V3& B, float r, double* a_pts2) {
                    double c = 0.0;
                    V3 v;
                    for (const auto& p : a_pts) {
                        const double e = SegDist(p, A, B, v) - r;
                        c += e * e;
                    }
                    if (a_pts2) *a_pts2 = c;
                    double pr = (r - r0) * (r - r0);
                    for (int k = 0; k < 3; ++k) pr += (A[k] - A0[k]) * (A[k] - A0[k]) + (B[k] - B0[k]) * (B[k] - B0[k]);
                    return c + kPrior * kPrior * pr;
                };
                double ptsCost = 0.0;
                double cur = cost(a_A, a_B, a_r, &ptsCost);
                double lambda = 1e-2;
                a_iters = 0;
                for (int it = 0; it < 60; ++it) {
                    double JtJ[7][7]{}, Jtr[7]{};
                    for (const auto& p : a_pts) {
                        const V3 ab = Sub(a_B, a_A), ap = Sub(p, a_A);
                        const float t = std::clamp(Dot(ap, ab) / (std::max)(1e-8f, Dot(ab, ab)), 0.f, 1.f);
                        const V3 v{ ap[0] - t * ab[0], ap[1] - t * ab[1], ap[2] - t * ab[2] };
                        const float d = Len(v);
                        if (d < 1e-5f) continue;

                        double J[7];
                        for (int k = 0; k < 3; ++k) {
                            const double n = v[k] / d;
                            J[k]     = -n * (1.0 - t);
                            J[3 + k] = -n * t;
                        }
                        J[6] = -1.0;
                        const double res = d - a_r;
                        for (int i = 0; i < 7; ++i) {
                            Jtr[i] += J[i] * res;
                            for (int j = 0; j < 7; ++j) JtJ[i][j] += J[i] * J[j];
                        }
                    }
                    const double p2 = kPrior * kPrior;
                    for (int k = 0; k < 3; ++k) {
                        JtJ[k][k] += p2;         Jtr[k] += p2 * (a_A[k] - A0[k]);
                        JtJ[3 + k][3 + k] += p2; Jtr[3 + k] += p2 * (a_B[k] - B0[k]);
                    }
                    JtJ[6][6] += p2;
                    Jtr[6] += p2 * (a_r - r0);
                    bool   accepted = false;
                    double stepMax  = 0.0;
                    for (int tries = 0; tries < 8 && !accepted; ++tries) {
                        double M[7][8];
                        for (int i = 0; i < 7; ++i) {
                            for (int j = 0; j < 7; ++j) M[i][j] = JtJ[i][j] * (i == j ? 1.0 + lambda : 1.0);
                            M[i][7] = -Jtr[i];
                        }
                        bool ok = true;
                        for (int c = 0; c < 7 && ok; ++c) {
                            int piv = c;
                            for (int i = c + 1; i < 7; ++i) if (std::fabs(M[i][c]) > std::fabs(M[piv][c])) piv = i;
                            if (std::fabs(M[piv][c]) < 1e-12) { ok = false; break; }
                            if (piv != c) for (int j = 0; j < 8; ++j) std::swap(M[c][j], M[piv][j]);
                            for (int i = 0; i < 7; ++i) {
                                if (i == c) continue;
                                const double f = M[i][c] / M[c][c];
                                for (int j = c; j < 8; ++j) M[i][j] -= f * M[c][j];
                            }
                        }
                        if (!ok) break;
                        double dx[7];
                        stepMax = 0.0;
                        for (int i = 0; i < 7; ++i) { dx[i] = M[i][7] / M[i][i]; stepMax = (std::max)(stepMax, std::fabs(dx[i])); }
                        V3 A{ a_A[0] + static_cast<float>(dx[0]), a_A[1] + static_cast<float>(dx[1]), a_A[2] + static_cast<float>(dx[2]) };
                        V3 B{ a_B[0] + static_cast<float>(dx[3]), a_B[1] + static_cast<float>(dx[4]), a_B[2] + static_cast<float>(dx[5]) };
                        float r = std::clamp(a_r + static_cast<float>(dx[6]), 0.2f, a_rMax);
                        clampMove(A, A0);
                        clampMove(B, B0);
                        double pc = 0.0;
                        const double c = cost(A, B, r, &pc);
                        if (std::isfinite(c) && c < cur) {
                            a_A = A; a_B = B; a_r = r;
                            cur = c; ptsCost = pc;
                            lambda = (std::max)(lambda / 3.0, 1e-7);
                            accepted = true;
                            ++a_iters;
                        } else lambda *= 4.0;
                    }
                    if (!accepted || stepMax < 1e-4) break;
                }
                return a_pts.empty() ? 0.f : static_cast<float>(std::sqrt(ptsCost / static_cast<double>(a_pts.size())));
            }
        }

        Spine2Cap FitCentreCapsule(const Placement& a_p, const BFrame& f, const std::array<V3, kStrands>& a_roots, const Tuning::Values& a_tv,
                                   const V3* a_bodyAx) {
            using namespace l3;
            Spine2Cap c;
            c.role = 0;
            c.S = f.S;
            const V3& N = f.N;

            const float back = std::clamp(a_tv.sbCapBackU, 0.f, 12.f), upw = std::clamp(a_tv.sbCapUpU, -6.f, 6.f), inw = std::clamp(a_tv.sbCapInU, -6.f, 6.f);
            c.Lax = std::sqrt(back * back + upw * upw + inw * inw);
            if (c.Lax < 0.05f) { c.why = "sbCapBackU / sbCapUpU / sbCapInU give the axis no length"; return c; }
            V3 fwd = f.d, upB = f.u, outB = f.o;
            if (a_bodyAx && a_tv.sbCapAxisBody >= 0.5f) {
                const V3 X = Unit(a_bodyAx[0]), Y = Unit(a_bodyAx[1]), Z = Unit(a_bodyAx[2]);
                const float sx = Dot(f.o, X) >= 0.f ? 1.f : -1.f;
                if (Len(X) > 0.5f && Len(Y) > 0.5f && Len(Z) > 0.5f && Dot(Y, f.d) > 0.3f && Dot(Z, f.u) > 0.3f) {
                    fwd = Y; upB = Z; outB = { sx * X[0], sx * X[1], sx * X[2] };
                    c.bodyFrame = true;
                }
            }
            const V3 ax = Unit(V3{ back * fwd[0] - upw * upB[0] + inw * outB[0], back * fwd[1] - upw * upB[1] + inw * outB[1],
                                   back * fwd[2] - upw * upB[2] + inw * outB[2] });
            if (Len(ax) < 0.5f) { c.why = "the capsule axis is degenerate"; return c; }
            c.tiltDownDeg = std::atan2(-Dot(ax, upB), Dot(ax, fwd)) * 57.2958f;
            c.tiltOutDeg  = std::asin(std::clamp(Dot(ax, outB), -1.f, 1.f)) * 57.2958f;

            const V3    nw         = ChestWallNormal(a_roots, N);
            const float wallBehind = (std::max)(0.f, a_tv.sbCapWallBehindU), nipExcl = (std::max)(0.f, a_tv.sbCapNipExclU);
            const auto skin = SkinOf(a_p, c.defaultBody);
            std::vector<V3> mound;
            mound.reserve(skin.size());
            for (const auto& p : skin)
                if (Dot(Sub(p, f.c0), nw) > -wallBehind && Len(Sub(p, N)) > nipExcl) mound.push_back(p);
            c.mound = static_cast<int>(mound.size());
            if (mound.size() < 8) { c.why = fmt::format("only {} skin points on her mound (in front of her chest wall, off the nipple)", mound.size()); return c; }
            const LocGaps G = L3Gaps(a_tv);
            const float add = 0.01f * a_tv.l3Gap[0];
            std::vector<float> gap(mound.size());
            for (size_t i = 0; i < mound.size(); ++i) gap[i] = (std::max)(0.f, LocFrac(f, mound[i], G) + add) * f.S;
            std::vector<V3> P;
            std::vector<float> Pg;
            const size_t stride = (mound.size() + 799) / 800;
            for (size_t i = 0; i < mound.size(); i += stride) { P.push_back(mound[i]); Pg.push_back(gap[i]); }

            if (a_tv.sbCapBall >= 0.5f) {
                const float frontGap = (std::max)(0.f, G.front + add) * f.S;
                const float t        = std::clamp(a_tv.sbCapBallT, 0.f, 0.95f);
                const V3    onAxis   = At(f.Bc, t, Sub(N, f.Bc));
                auto ballAt = [&](const V3& C, const std::vector<V3>& a_set, const std::vector<float>& a_gap, V3& a_A, V3& a_B) {
                    a_A = At(C, -0.1f, f.d);
                    a_B = At(C, 0.1f, f.d);
                    const float rSkin  = RadiusFor(a_A, a_B, a_set, a_gap);
                    const float rFront = Dot(Sub(N, a_B), f.d) - frontGap;
                    return (std::min)(rSkin, rFront);
                };
                float bestR = -1e9f, bestUp = 0.f, bestOut = 0.f;
                V3 A{}, B{};
                for (int iu = -4; iu <= 4; ++iu)
                    for (int io = -4; io <= 4; ++io) {
                        const float up = 0.25f * static_cast<float>(iu), ou = 0.25f * static_cast<float>(io);
                        V3 C = onAxis;
                        for (int k = 0; k < 3; ++k) C[k] += up * f.u[k] + ou * f.o[k];
                        const float r = ballAt(C, P, Pg, A, B);
                        if (r > bestR) { bestR = r; bestUp = up; bestOut = ou; }
                    }
                V3 C = onAxis;
                for (int k = 0; k < 3; ++k) C[k] += bestUp * f.u[k] + bestOut * f.o[k];
                const float r = ballAt(C, mound, gap, A, B);
                if (!(r >= 0.3f)) {
                    c.why = fmt::format("no room: the fattest BALL at {:.0f} % of the way to the nipple is r {:.2f} u (< 0.3)", 100.f * t, r);
                    return c;
                }
                c.a = A; c.b = B; c.r = r;
                c.Lax     = 0.2f;
                c.slide   = Dot(Sub(N, B), f.d);
                c.gapTip  = c.slide - r;
                c.ball    = true;
                c.ballT   = t;
                c.ballUp  = bestUp;
                c.ballOut = bestOut;
                Edit(c, f, a_tv, 0);
                MeasureGaps(c, f, mound, a_tv);
                c.ok = true;
                return c;
            }

            const float rMin   = (std::max)(0.3f, a_tv.sbCapMinR);
            const float front  = (std::max)(0.f, G.front + add) * f.S;
            const bool  first  = a_tv.sbCapSlideFirst >= 0.5f;
            float bestR = -1e9f, bestS = 0.2f, anyR = -1e9f, anyS = 0.2f;
            bool  any = false;
            for (int i = 0; i <= 116; ++i) {
                const float s = 0.2f + 0.05f * static_cast<float>(i);
                const V3 B = At(N, -s, ax), A = At(B, -c.Lax, ax);
                const float r = (std::min)(RadiusFor(A, B, P, Pg), s);
                if (r > anyR) { anyR = r; anyS = s; }
                const bool frontOk = !first || s - r >= front;
                if (r >= rMin && frontOk && r > bestR) {
                    bestR = r; bestS = s; any = true;
                    if (first) break;
                }
            }
            if (!any) { bestR = anyR; bestS = anyS; c.belowMin = true; }
            const V3 B = At(N, -bestS, ax), A = At(B, -c.Lax, ax);
            const float r = (std::min)(bestR, RadiusFor(A, B, mound, gap));
            if (!(r >= 0.3f)) { c.why = fmt::format("no room: the fattest capsule on this axis over her mound is r {:.2f} u (< 0.3)", r); return c; }
            c.a = A; c.b = B; c.r = r;
            c.slide  = bestS;
            c.gapTip = bestS - r;
            Edit(c, f, a_tv, 0);
            MeasureGaps(c, f, mound, a_tv);
            c.ok = true;
            return c;
        }

        Spine2Cap FitSectorCapsule(int a_role, const Placement& a_p, const BFrame& f, const std::array<V3, kAllBodies>& a_centre,
                                   const Tuning::Values& a_tv) {
            using namespace l3;
            Spine2Cap c;
            c.role = a_role;
            c.S = f.S;
            auto endOf = [&](float a_knob, int a_def) {
                const int k = static_cast<int>(a_knob + 0.5f);
                return (k >= 1 && k < kBodies) ? k : a_def;
            };
            c.endA = endOf(a_tv.l3EndA[a_role], kL3DefEnd[a_role][0]);
            c.endB = endOf(a_tv.l3EndB[a_role], kL3DefEnd[a_role][1]);
            if (c.endA == c.endB) { c.why = fmt::format("both ends on outer sphere {}", c.endA); return c; }
            const auto skin = SkinOf(a_p, c.defaultBody);
            c.mound = static_cast<int>(skin.size());
            if (skin.size() < 8) { c.why = fmt::format("only {} skin points", skin.size()); return c; }
            const LocGaps G = L3Gaps(a_tv);
            const float add = 0.01f * a_tv.l3Gap[a_role];
            std::vector<float> gap(skin.size());
            for (size_t i = 0; i < skin.size(); ++i) gap[i] = (std::max)(0.f, LocFrac(f, skin[i], G) + add) * f.S;
            c.a = a_centre[c.endA];
            c.b = a_centre[c.endB];
            c.Lax = Len(Sub(c.b, c.a));
            if (c.Lax < 0.05f) { c.why = fmt::format("outer spheres {} and {} sit on one spot", c.endA, c.endB); return c; }
            const float r = RadiusFor(c.a, c.b, skin, gap);
            if (!(r >= 0.3f)) { c.why = fmt::format("no room: her skin allows r {:.2f} u (< 0.3) between outer spheres {} and {}", r, c.endA, c.endB); return c; }
            c.r = r;
            Edit(c, f, a_tv, a_role);
            MeasureGaps(c, f, skin, a_tv);
            c.ok = true;
            return c;
        }

        std::uint32_t WordOfBodyOn(RE::NiAVObject* a_node, bool* a_inWorld) {
            auto* col = a_node ? a_node->collisionObject.get() : nullptr;
            auto* ni  = col ? col->AsBhkNiCollisionObject() : nullptr;
            auto* wo  = ni ? ni->body.get() : nullptr;
            void* hk  = wo ? HkOf(wo) : nullptr;
            if (!hk) return 0;
            auto* rb = static_cast<RE::hkpRigidBody*>(hk);
            if (a_inWorld) *a_inWorld = rb->world != nullptr;
            return rb->collidable.broadPhaseHandle.collisionFilterInfo.filter;
        }
        std::string Lower(std::string s) {
            for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }
        bool ContainsNoCase(const char* a_hay, const char* a_needle) {
            if (!a_hay || !a_needle || !*a_needle) return false;
            for (const char* h = a_hay; *h; ++h) {
                const char* x = h; const char* n = a_needle;
                while (*x && *n && std::tolower(static_cast<unsigned char>(*x)) == std::tolower(static_cast<unsigned char>(*n))) { ++x; ++n; }
                if (!*n) return true;
            }
            return false;
        }
        float BulletToHavokDamping(float a_bullet) {
            return -std::log((std::max)(1e-3f, 1.f - std::clamp(a_bullet, 0.f, 0.999f)));
        }
        void PoseFrom(const float a_r[9], const float a_t[3], Pose& a_out) {
            std::memcpy(a_out.data(), a_r, 9 * sizeof(float));
            a_out[9] = a_t[0]; a_out[10] = a_t[1]; a_out[11] = a_t[2];
        }

        void Compose(const Pose& a_a, const Pose& a_b, Pose& a_out) {
            float R[9], t[3];
            MulRot(a_a.data(), a_b.data(), R);
            MulVec(a_a.data(), a_b.data() + 9, t);
            std::memcpy(a_out.data(), R, sizeof(R));
            a_out[9] = a_a[9] + t[0]; a_out[10] = a_a[10] + t[1]; a_out[11] = a_a[11] + t[2];
        }

        V3 Perp(const V3& a_t) {
            const V3 ref = std::abs(a_t[0]) < 0.9f ? V3{ 1.f, 0.f, 0.f } : V3{ 0.f, 0.f, 1.f };
            const float d = ref[0] * a_t[0] + ref[1] * a_t[1] + ref[2] * a_t[2];
            V3 p{ ref[0] - d * a_t[0], ref[1] - d * a_t[1], ref[2] - d * a_t[2] };
            const float n = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
            for (float& x : p) x /= n;
            return p;
        }

        int ClothClass(RE::Actor* a_actor) {
            auto* b = a_actor->GetBiped(false).get();
            if (!b) return 0;
            auto* item = b->objects[RE::BIPED_OBJECTS::kBody].item;
            auto* armo = item ? item->As<RE::TESObjectARMO>() : nullptr;
            if (!armo || armo == a_actor->GetSkin()) return 0;
            if (armo->IsHeavyArmor()) return 3;
            if (armo->IsLightArmor()) return 2;
            return 1;
        }
        const char* ClothName(int a_c) {
            static const char* k[] = { "naked", "clothing", "light armor", "heavy armor" };
            return k[std::clamp(a_c, 0, 3)];
        }

        std::uint64_t WornSig(RE::Actor* a_actor, int& a_n) {
            a_n     = 0;
            auto* b = a_actor ? a_actor->GetBiped(false).get() : nullptr;
            if (!b) return 1ull;
            std::uint64_t h   = 1469598103934665603ull;
            auto          mix = [&h](std::uint64_t v) {
                for (int i = 0; i < 8; ++i) {
                    h ^= (v >> (8 * i)) & 0xFFull;
                    h *= 1099511628211ull;
                }
            };
            for (int i = 0; i < static_cast<int>(RE::BIPED_OBJECTS::kEditorTotal); ++i) {
                const auto& o    = b->objects[i];
                auto*       armo = o.item ? o.item->As<RE::TESObjectARMO>() : nullptr;
                if (!armo) continue;
                mix(static_cast<std::uint64_t>(i));
                mix(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(armo)));
                mix(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(o.partClone.get())));
                ++a_n;
            }
            return h | 1ull;
        }
        float ClothHzOf(const Tuning::Values& a_tv, int a_c) { return a_c == 1 ? a_tv.sbClothingHz : (a_c >= 2 ? a_tv.sbLightHz : 1.f); }
        float ClothConeOf(const Tuning::Values& a_tv, int a_c) { return a_c == 1 ? a_tv.sbClothingCone : (a_c >= 2 ? a_tv.sbLightCone : 1.f); }
        bool  HeavyFrozen(const Tuning::Values& a_tv, int a_c) { return a_c == 3 && a_tv.sbHeavyFreeze >= 0.5f; }

        float HzOf(const Tuning::Values& a_tv, int a_body) {
            if (IsStrut(a_body)) return a_tv.sbSpokeHz;
            const int st = BreastFit::StageOf(a_body);
            if (a_body == 0 || a_body == kCore || st == 2) return a_tv.sbHubHz;
            return st == 0 ? a_tv.sbSpokeHz : 0.5f * (a_tv.sbHubHz + a_tv.sbSpokeHz);
        }

        float HzOfB(const Tuning::Values& a_tv, const BreastFit::Topology& a_t, int a_body) {
            if (a_body == kCore) return a_tv.sbHubHz;
            const int st = BreastFit::TopoStage(a_t, a_body);
            if (st == 2 || st < 0) return a_tv.sbHubHz;
            return st == 0 ? a_tv.sbSpokeHz : 0.5f * (a_tv.sbHubHz + a_tv.sbSpokeHz);
        }

        const char* LayName(int a_body) {
            static constexpr const char* kN[kAllBodies] = { "N", "D1", "D2", "D3", "D4", "D5", "D6", "D7", "D8", "D9", "D10", "M1", "M2", "M3", "M4", "M5", "M6", "M7",
                                                            "M8", "F1", "F2", "F3", "F4", "F5", "F6", "CORE", "K1", "K2", "K3", "K4" };
            return a_body >= 0 && a_body < kAllBodies ? kN[a_body] : "?";
        }

        constexpr int SmJ(int a_body) { return a_body <= kCore ? a_body : a_body - 1; }
        static_assert(SmJ(0) == 0 && SmJ(kBodies - 1) == kBodies - 1 && SmJ(kAllBodies - 1) == kAllBodies - 2, "SmJ: 0-24 kept, 26-29 -> 25-28");

        inline int S1fN(const Side& a_sd) { return a_sd.topoB ? kAllBodies : kBodies; }
        inline int S1fStage(const Side& a_sd, int a_i) { return a_sd.topoB ? BreastFit::TopoStage(a_sd.topo, a_i) : BreastFit::StageOf(a_i); }
        constexpr int kLayBBase = 14;
        inline int S1fRingBody(const Side& a_sd, int a_stage) {
            if (!a_sd.topoB) return BreastFit::BodyIndex(0, a_stage);
            return a_stage <= 0 ? 1 : a_stage == 1 ? 11 : 19;
        }
        static_assert(kAllBodies == BreastFit::kTopoBodies && kCore == kBodies, "S1fN: the core stands between a layout-B breast's shells");
        static_assert(BreastFit::kTopoBodies == kAllBodies, "a layout-B breast's slots = the rig's 30 (0-24 + 26-29 shells, 25 the core)");

        void ItemPoses(const Side& a_sd, const std::array<Pose, kAllBodies>& a_body, std::vector<Pose>& a_out) {
            const auto& wo = a_sd.def->writeOrder;
            a_out.resize(wo.size());
            for (size_t k = 0; k < wo.size(); ++k) Compose(a_body[wo[k].body], a_sd.offsets[k], a_out[k]);
        }

        void ItemPosesB(const Side& a_sd, const std::array<Pose, kAllBodies>& a_body, std::vector<Pose>& a_out) {
            const auto& wo = a_sd.def->writeOrder;
            a_out.resize(wo.size());
            for (size_t k = 0; k < wo.size(); ++k) {
                Compose(a_body[a_sd.itA[k]], a_sd.offsets[k], a_out[k]);
                const float t = a_sd.itT[k];
                if (!(t > 0.f)) continue;
                Pose pb;
                Compose(a_body[a_sd.itB[k]], a_sd.offB[k], pb);
                if (t >= 0.5f)
                    for (int i = 0; i < 9; ++i) a_out[k][i] = pb[i];
                for (int i = 9; i < 12; ++i) a_out[k][i] = (1.f - t) * a_out[k][i] + t * pb[i];
            }
        }

        int WriteLocals(Side& a_sd, const std::vector<Pose>& a_items, bool a_check) {
            if (a_sd.twins.empty() || !a_sd.twinAnchor) return 0;
            const size_t n     = a_sd.def->writeOrder.size();
            const bool   check = a_check && a_sd.written.size() == n;
            a_sd.written.resize(n);
            int over = 0;
            for (size_t k = 0; k < n && k < a_sd.twins.size(); ++k) {
                auto* tw = a_sd.twins[k].get();
                if (!tw) continue;
                if (check) {
                    const auto& l = tw->local;
                    const auto& p = a_sd.written[k];
                    bool moved = std::abs(l.translate.x - p[9]) + std::abs(l.translate.y - p[10]) + std::abs(l.translate.z - p[11]) > 0.01f ||
                                 std::abs(l.rotate.entry[0][0] - p[0]) + std::abs(l.rotate.entry[1][0] - p[3]) + std::abs(l.rotate.entry[2][0] - p[6]) > 0.002f;

                    if (!moved && tw->parent) {
                        const auto& pw = tw->parent->world;
                        const RE::NiPoint3 exp = pw.rotate * (l.translate * pw.scale) + pw.translate;
                        const auto& wt = tw->world.translate;
                        moved = std::abs(exp.x - wt.x) + std::abs(exp.y - wt.y) + std::abs(exp.z - wt.z) > 0.05f * (std::max)(1.f, pw.scale);
                    }
                    if (moved) ++over;
                }
                NiFromRot(a_items[k].data(), tw->local.rotate);
                tw->local.translate = RE::NiPoint3(a_items[k][9], a_items[k][10], a_items[k][11]);
                tw->local.scale     = 1.f;
                a_sd.written[k]     = a_items[k];
            }
            RE::NiUpdateData ud{};
            a_sd.twinAnchor->UpdateDownwardPass(ud, 0);
            return over;
        }

        void WriteLayoutB(Side& a_sd, const std::array<Pose, kAllBodies>& a_body) {
            for (size_t j = 0; j < a_sd.lay.size(); ++j) {
                auto* nd = a_sd.lay[j].get();
                const int a = a_sd.layA[j], b = a_sd.layB[j];
                if (!nd || !a_sd.present[a] || !a_sd.present[b]) continue;
                float o[12];
                BreastFit::BlendBone(a_body[a].data(), a_body[b].data(), a_sd.centre[a], a_sd.centre[b], a_sd.layRest[j].data(), a_sd.layT[j], o);
                if (!std::isfinite(o[9]) || !std::isfinite(o[10]) || !std::isfinite(o[11])) continue;
                NiFromRot(o, nd->local.rotate);
                nd->local.translate = RE::NiPoint3(o[9], o[10], o[11]);
                nd->local.scale     = 1.f;
            }
        }

        void WriteLayoutRest(Side& a_sd) {
            for (size_t j = 0; j < a_sd.lay.size(); ++j) {
                auto* nd = a_sd.lay[j].get();
                if (!nd) continue;
                const float I[9] = { 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f };
                NiFromRot(I, nd->local.rotate);
                nd->local.translate = RE::NiPoint3(a_sd.layRest[j][0], a_sd.layRest[j][1], a_sd.layRest[j][2]);
                nd->local.scale     = 1.f;
            }
            if (a_sd.twinAnchor) {
                RE::NiUpdateData ud{};
                a_sd.twinAnchor->UpdateDownwardPass(ud, 0);
            }
        }

        constexpr float kChainBindL[3][3] = { { -1.1201f, 3.0908f, -0.5384f }, { -1.3300f, 3.6702f, -0.5245f }, { -1.3142f, 3.6266f, 0.5833f } };

        bool ChainParentPose(const Side& a_sd, float a_R[9], float a_T[3], float& a_S) {
            auto* b1 = a_sd.chainNodes[0].get();
            if (!b1 || !a_sd.node) return false;
            RE::NiAVObject* path[12];
            int np = 0;
            auto* p = b1->parent;
            for (; p && p != a_sd.node.get() && np < 12; p = p->parent) path[np++] = p;
            if (p != a_sd.node.get()) return false;
            for (int m = 0; m < 9; ++m) a_R[m] = (m % 4 == 0) ? 1.f : 0.f;
            a_T[0] = a_T[1] = a_T[2] = 0.f;
            a_S = 1.f;
            for (int i = np - 1; i >= 0; --i) {
                const auto& l = path[i]->local;
                float lr[9], nr[9], d[3];
                RotFromNi(l.rotate, lr);
                const float lt[3] = { l.translate.x * a_S, l.translate.y * a_S, l.translate.z * a_S };
                MulVec(a_R, lt, d);
                a_T[0] += d[0]; a_T[1] += d[1]; a_T[2] += d[2];
                MulRot(a_R, lr, nr);
                std::memcpy(a_R, nr, sizeof(nr));
                a_S *= l.scale;
            }
            return true;
        }

        int WriteChain(Side& a_sd, const std::array<Pose, 3>& a_t, bool a_check, const float* a_scale = nullptr) {
            float PR[9], PT[3], PS = 1.f;
            if (!ChainParentPose(a_sd, PR, PT, PS)) return 0;
            int over = 0;
            const bool hadScale = a_sd.chainScaleWrote;
            for (int i = 0; i < 3; ++i) {
                auto* nd = a_sd.chainNodes[i].get();
                if (!nd) break;
                const float* TR = a_t[i].data();
                const float* TT = a_t[i].data() + 9;
                const float d[3] = { TT[0] - PT[0], TT[1] - PT[1], TT[2] - PT[2] };
                float lr[9], lt[3];
                MulRotT(PR, TR, lr);
                MulVecT(PR, d, lt);
                const float inv = PS > 1e-6f ? 1.f / PS : 1.f;
                lt[0] *= inv; lt[1] *= inv; lt[2] *= inv;
                if (a_check && a_sd.chainWrote) {
                    const auto& l = nd->local;
                    const auto& w = a_sd.chainWritten[i];
                    if (std::abs(l.translate.x - w[9]) + std::abs(l.translate.y - w[10]) + std::abs(l.translate.z - w[11]) > 0.01f ||
                        std::abs(l.rotate.entry[0][0] - w[0]) + std::abs(l.rotate.entry[1][0] - w[3]) + std::abs(l.rotate.entry[2][0] - w[6]) > 0.002f)
                        ++over;
                }
                nd->local.translate = RE::NiPoint3(lt[0], lt[1], lt[2]);
                NiFromRot(lr, nd->local.rotate);
                PoseFrom(lr, lt, a_sd.chainWritten[i]);
                if (a_scale || hadScale) {
                    const float cur = nd->local.scale;

                    if (!hadScale || std::abs(cur - a_sd.chainScaleWritten[i]) > 1e-5f) a_sd.chainScaleOwn[i] = cur;
                    const float f  = a_scale ? a_scale[i] : 1.f;
                    const float fp = (a_scale && i > 0) ? a_scale[i - 1] : 1.f;
                    float want = a_sd.chainScaleOwn[i] * (fp > 1e-3f ? f / fp : 1.f);
                    if (!(want > 0.05f) || !(want < 20.f)) want = a_sd.chainScaleOwn[i];
                    nd->local.scale = want;
                    a_sd.chainScaleWritten[i] = want;
                }

                std::memcpy(PR, TR, sizeof(float) * 9);
                PT[0] = TT[0]; PT[1] = TT[1]; PT[2] = TT[2];
                PS *= nd->local.scale;
            }
            if (a_scale) a_sd.chainScaleWrote = true;
            a_sd.chainWrote = true;
            RE::NiUpdateData ud{};
            a_sd.chainNodes[0]->UpdateDownwardPass(ud, 0);
            return over;
        }

        bool ChainRest(Side& a_sd) {
            float R[9], T[3], S = 1.f;
            if (!ChainParentPose(a_sd, R, T, S)) return false;
            const float mx = a_sd.def->side == 'R' ? -1.f : 1.f;
            for (int i = 0; i < 3; ++i) {
                const float bl[3] = { kChainBindL[i][0] * mx * S, kChainBindL[i][1] * S, kChainBindL[i][2] * S };
                float d[3];
                MulVec(R, bl, d);
                T[0] += d[0]; T[1] += d[1]; T[2] += d[2];
                PoseFrom(R, T, a_sd.chainRest[i]);
                S *= a_sd.chainNodes[i]->local.scale;
            }
            return true;
        }

        void WriteRest(Rig& a_rig) {
            for (auto& sd : a_rig.sides) {
                sd.liveOk = false;
                if (sd.chain) { WriteChain(sd, sd.chainRest, false); continue; }
                if (!sd.lay.empty()) WriteLayoutRest(sd);
                if (sd.def && sd.restItems.size() == sd.def->writeOrder.size()) WriteLocals(sd, sd.restItems, false);
                if (sd.chainAlso) WriteChain(sd, sd.chainRest, false);
            }
        }

        struct Job {
            RE::FormID       actorId{ 0 };
            int              kind{ 0 };
            std::string      from;
            RE::SpellItem*   spell{ nullptr };
            std::uint64_t    sentFrame{ 0 };
            std::atomic<int> state{ 0 };
        };
        std::vector<std::shared_ptr<Job>> g_jobs;

        class JobCallback final : public RE::BSScript::IStackCallbackFunctor {
        public:
            explicit JobCallback(std::shared_ptr<Job> a_job) : _job(std::move(a_job)) {}
            void operator()(RE::BSScript::Variable a_result) override {
                _job->state.store(a_result.IsBool() && a_result.GetBool() ? 2 : 3, std::memory_order_release);
            }
            void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

        private:
            std::shared_ptr<Job> _job;
        };

        std::set<std::pair<RE::FormID, RE::FormID>> g_ourMarks;

        const char* ActorName(RE::FormID a_id) {
            auto* a = RE::TESForm::LookupByID<RE::Actor>(a_id);
            return a && a->GetName() ? a->GetName() : "?";
        }

        void QueueSpellBack(RE::FormID a_actor, RE::SpellItem* a_spell) {
            auto j = std::make_shared<Job>();
            j->actorId = a_actor; j->kind = 2; j->spell = a_spell;
            g_jobs.push_back(std::move(j));
        }

        void QueueCbpc(RE::FormID a_actor, const std::string& a_node, bool a_stop) {
            auto j = std::make_shared<Job>();
            j->actorId = a_actor; j->kind = a_stop ? 3 : 4; j->from = a_node;
            g_jobs.push_back(std::move(j));
        }
        bool JobsPendingFor(RE::FormID a_actor) {
            for (auto& j : g_jobs) if (j->actorId == a_actor) return true;
            return false;
        }

        bool ScriptInstalled(RE::BSScript::Internal::VirtualMachine* a_vm, const char* a_class) {
            static std::unordered_map<std::string, bool> s_known;
            if (const auto it = s_known.find(a_class); it != s_known.end()) return it->second;
            if (!a_vm) return false;
            RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> ti;
            const bool ok = a_vm->GetScriptObjectType1(RE::BSFixedString(a_class), ti) && ti;
            s_known.emplace(a_class, ok);
            if (!ok)
                logger::warn("HSB: the Papyrus script '{}' is not installed - PPB never calls it (CBPC is absent: nothing to stop on a 3BA / CBBE breast chain)", a_class);
            return ok;
        }

        void PumpJobs() {
            if (g_jobs.empty()) return;
            auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
            std::unordered_set<RE::FormID> busy;
            for (auto it = g_jobs.begin(); it != g_jobs.end();) {
                auto& j = **it;
                if (busy.count(j.actorId)) { ++it; continue; }
                const int st = j.state.load(std::memory_order_acquire);
                bool done = false;
                const char* what = j.kind == 2 ? "Actor.RemoveSpell" : j.kind == 3 ? "CBPCPluginScript.StopPhysics" : "CBPCPluginScript.StartPhysics";
                if (st == 0) {
                    auto* actor = RE::TESForm::LookupByID<RE::Actor>(j.actorId);
                    if (!actor || !vm) {
                        logger::warn("HSB CALL {:08X}: {} not sent - {}", j.actorId, what, actor ? "no Papyrus VM" : "she is gone");
                        done = true;
                    } else if (j.kind >= 3 && !ScriptInstalled(vm, "CBPCPluginScript")) {
                        done = true;
                    } else {
                        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb(new JobCallback(*it));
                        j.state.store(1, std::memory_order_release);
                        j.sentFrame = g_frame;
                        bool sent = false;
                        if (j.kind >= 3) {
                            auto* args = RE::MakeFunctionArguments(static_cast<RE::Actor*>(actor), RE::BSFixedString(j.from.c_str()));
                            sent = vm->DispatchStaticCall("CBPCPluginScript", j.kind == 3 ? "StopPhysics" : "StartPhysics", args, cb);
                        } else {
                            auto* policy = vm->GetObjectHandlePolicy();
                            const RE::VMHandle h = policy ? policy->GetHandleForObject(actor->GetFormType(), actor) : 0;
                            if (policy && h != policy->EmptyHandle()) {
                                auto* args = RE::MakeFunctionArguments(static_cast<RE::SpellItem*>(j.spell));
                                sent = vm->DispatchMethodCall(h, "Actor", "RemoveSpell", args, cb);
                            }
                        }
                        if (!sent) {
                            logger::warn("HSB CALL {:08X} '{}': {} could not be called{}", j.actorId, actor->GetName(), what,
                                         j.kind >= 3 ? " - is CBPC (with its CBPCPluginScript Papyrus API) installed?" : "");
                            done = true;
                        }
                    }
                } else if ((st == 2 || st == 3) && j.kind >= 3) {

                    if (Tuning::Get().log >= 1.f)
                        logger::info("HSB CBPC {:08X} '{}': {}('{}') done - CBPC {} this bone on her", j.actorId, ActorName(j.actorId), what, j.from,
                                     j.kind == 3 ? "no longer moves" : "moves again");
                    done = true;
                } else if (st == 2 || st == 3) {

                    if (j.spell) g_ourMarks.erase({ j.actorId, j.spell->GetFormID() });
                    logger::info("HSB MARK {:08X} '{}': {} {}", j.actorId, ActorName(j.actorId), what, st == 2 ? "done - an older PPB's mark is off her" : "answered false - she had no mark any more");
                    done = true;
                } else if (st == 1 && g_frame - j.sentFrame > 900) {
                    logger::warn("HSB CALL {:08X}: {} never answered (900 frames) - dropped", j.actorId, what);
                    done = true;
                }
                if (done) it = g_jobs.erase(it);
                else { busy.insert(j.actorId); ++it; }
            }
        }

        void HandOverCbpc(Rig& a_rig) {
            a_rig.cbpcNodes.clear();
            for (const auto& sd : a_rig.sides)
                if (sd.chain || sd.chainAlso)
                    for (const auto& nd : sd.chainNodes)
                        if (nd) a_rig.cbpcNodes.emplace_back(nd->name.c_str());
            for (const auto& n : a_rig.cbpcNodes) QueueCbpc(a_rig.actorId, n, true);
            a_rig.chainOverFrames = 0; a_rig.chainQuietRounds = 0; a_rig.chainQuiet = false;
            a_rig.handedCbpc = true;
        }
        void HandBackCbpc(Rig& a_rig) {
            if (!a_rig.handedCbpc) return;
            for (const auto& n : a_rig.cbpcNodes) QueueCbpc(a_rig.actorId, n, false);
            a_rig.cbpcNodes.clear();
            a_rig.handedCbpc = false;
        }

        void HandOver(Rig& a_rig) {
            const auto& tv = Tuning::Get();
            bool wantCbpc = a_rig.chain;
            for (const auto& sd : a_rig.sides) wantCbpc |= sd.chainAlso;
            if (tv.sbHandOver < 0.5f) {
                if (wantCbpc && !a_rig.handedCbpc)
                    logger::info("HSB {:08X}: hand-over OFF (sbHandOver 0) - CBPC keeps writing her breast chain", a_rig.actorId);
                return;
            }

            auto* vmHo = RE::BSScript::Internal::VirtualMachine::GetSingleton();
            if (wantCbpc && !a_rig.handedCbpc && !ScriptInstalled(vmHo, "CBPCPluginScript")) wantCbpc = false;
            if (wantCbpc && !a_rig.handedCbpc) {
                HandOverCbpc(a_rig);
            } else if (!wantCbpc && a_rig.handedCbpc) {
                logger::info("HSB {:08X} '{}': this build no longer writes her breast chain - CBPC gets L/R Breast01-03 back", a_rig.actorId, a_rig.actorName);
                HandBackCbpc(a_rig);
            }
        }
        void HandBack(Rig& a_rig) {
            HandBackCbpc(a_rig);
        }

        void WatchRedrive(Rig& a_rig, int a_scanFrames) {
            const bool pending = JobsPendingFor(a_rig.actorId);
            if (a_rig.handedCbpc && !pending) {

                if (!a_rig.chainQuiet && a_rig.chainOverFrames * 2 >= a_scanFrames) {
                    if (++a_rig.chainQuietRounds > 3) {
                        a_rig.chainQuiet = true;
                        logger::warn("HSB {:08X}: her breast chain keeps being moved by something CBPC's StopPhysics does not stop - no more asking "
                                     "(receipt 'bones moved by someone else' keeps counting)", a_rig.actorId);
                    } else {
                        logger::info("HSB {:08X} '{}': her breast chain was moved by someone else ({} of the last {} frames) - stopping CBPC on it again",
                                     a_rig.actorId, a_rig.actorName, a_rig.chainOverFrames, a_scanFrames);
                        for (const auto& n : a_rig.cbpcNodes) QueueCbpc(a_rig.actorId, n, true);
                    }
                } else if (a_rig.chainOverFrames == 0) a_rig.chainQuietRounds = 0;
            }
            a_rig.chainOverFrames = 0;
        }

        bool KeepTenantsOn() { const float v = ObjectHold::g_tune.pcwKeepTenants; return (std::isfinite(v) ? v : 1.f) >= 0.5f; }
        bool WornRefitOn() { const float v = ObjectHold::g_tune.sbWornRefit; return (std::isfinite(v) ? v : 1.f) >= 0.5f; }

        void Teardown(Rig& a_rig, bool a_touchHavok, const char* a_why, bool a_keepHandOver = false) {
            if (a_rig.bfw || a_rig.bfwWanted) {
                a_rig.bfw.reset();
                a_rig.bfwWanted = false;
                a_rig.bfwWhy.clear();
            }
            a_rig.builtIn.ok = false;
            size_t n = 0;
            if (a_rig.priv) {

                PrivateWorld::JoinAll();
                const bool ok = !PrivateWorld::Faulted(a_rig.priv);

                if (a_rig.pcw) PpbButt::NoteWorldLeaving(a_rig.actorId, a_rig.priv, ok);

                const bool keepT = ok && KeepTenantsOn();
                if (a_rig.pcw && !keepT) PpbLips::NoteWorldLeaving(a_rig.actorId, a_rig.priv, ok);
                if (a_rig.pcw && !keepT) PpbPelvis::NoteWorldLeaving(a_rig.actorId, a_rig.priv, ok);
                if (a_rig.pcw && keepT) {
                    PpbLips::NoteBreastLeaving(a_rig.actorId, a_rig.priv, a_why);
                    PpbPelvis::NoteBreastLeaving(a_rig.actorId, a_rig.priv, a_why);
                }
                auto out = [&](void* a_b) {
                    if (!a_b) return;
                    if (ok) RemoveBodyFromHkpWorld(a_b, a_rig.priv);
                    ++n;
                };
                for (auto& c : a_rig.copies) out(c.bhk);
                for (void* b : a_rig.trBodies) out(b);
                out(a_rig.trHead);
                for (auto& sd : a_rig.sides) {
                    for (void* b : sd.bodies) out(b);
                    out(sd.pwc);
                    out(sd.anchor);
                    sd.anchor = sd.pwc = nullptr;
                    sd.bodies.fill(nullptr);
                    for (auto& x : sd.extras) x.joint = nullptr;
                    sd.joints.fill(nullptr);
                    if (sd.s1f) {

                        sd.s1fTie.fill(nullptr);
                        sd.s1fLeash.fill(nullptr);
                        sd.s1fBox = nullptr;
                        sd.s1fTieMal.fill(nullptr);
                        sd.s1fRoot.fill(nullptr);
                        sd.s1fRootMal.fill(nullptr);
                        sd.s1fBack.fill(nullptr);
                    }
                    if (sd.cl) {

                        sd.clTie.fill(nullptr);
                        sd.clTieMal.fill(nullptr);
                        sd.clBox = nullptr;
                    }
                }

                if (a_rig.pcw) {
                    if (!ok)
                        logger::error("HSB DOWN {:08X} '{}': HER PCW was abandoned (its worker hung) - her breast's {} bodies are LEFT in it (never "
                                      "touched again)", a_rig.actorId, a_rig.actorName, n);
                    RigWorld::ReleaseBreastHold(a_rig.actorId, a_rig.priv, a_why);
                } else if (ok) PrivateWorld::Destroy(a_rig.priv);
                else {
                    logger::error("HSB DOWN {:08X} '{}': her private world was abandoned (its worker hung) - its {} bodies are LEFT in it (never touched "
                                  "again)", a_rig.actorId, a_rig.actorName, n);

                    g_privRefused[a_rig.actorId] = "her private world was abandoned - its worker did not come back from a step";
                }
                a_rig.priv = nullptr;
                a_rig.pcw        = false;
                a_rig.one        = false;
                a_rig.out        = false;
                a_rig.copies.clear();
                a_rig.trBodies.clear();
                a_rig.trRel.clear();
                a_rig.trCount.fill(0);
                a_rig.trJoints = 0;
                a_rig.trHead = nullptr;
                a_rig.trNode.reset();
                a_rig.scheduled = false;
            }
            if (a_rig.built) {
                if (a_touchHavok && a_rig.world) {
                    WorldWriteLock lock(a_rig.world.get());
                    for (auto& sd : a_rig.sides) {
                        for (auto& x : sd.extras)
                            if (x.joint) { DestroyJointLocked(x.joint, sd.bodies[x.a], sd.bodies[x.b]); x.joint = nullptr; }
                        for (int i = 0; i < kAllBodies; ++i)
                            if (sd.joints[i]) DestroyJointLocked(sd.joints[i], sd.bodies[i], sd.parent[i] < 0 ? sd.anchor : sd.bodies[sd.parent[i]]);
                        for (void* b : sd.bodies) if (b) RemoveBodyLocked(b, a_rig.world.get());
                        if (sd.wc) RemoveBodyLocked(sd.wc, a_rig.world.get());
                        if (sd.anchor) RemoveBodyLocked(sd.anchor, a_rig.world.get());
                    }
                }
                for (auto& sd : a_rig.sides) {
                    for (void* b : sd.bodies) n += b ? 1 : 0;
                    n += sd.wc ? 1 : 0;
                    n += sd.anchor ? 1 : 0;
                }
                g_leaked += n;
            }
            WriteRest(a_rig);
            if (!a_keepHandOver) HandBack(a_rig);

            if (!a_keepHandOver) UnpublishCapsule(a_rig.actorId, a_why);

            if (!a_keepHandOver) UnpublishCentre(a_rig.actorId, a_why);
            if (a_rig.slot >= 0) {
                g_slotLive[a_rig.slot].store(false, std::memory_order_release);
                g_slotOwner[a_rig.slot].store(0, std::memory_order_relaxed);
                g_slotExclude[a_rig.slot].store(0, std::memory_order_relaxed);
                g_slotOff[a_rig.slot].store(0, std::memory_order_relaxed);
                g_slotLod[a_rig.slot].store(0, std::memory_order_relaxed);
                g_slotQuarter[a_rig.slot].store(false, std::memory_order_relaxed);
                g_slotWorld[a_rig.slot].store(false, std::memory_order_relaxed);
                g_slotArmUpper[a_rig.slot].store(0, std::memory_order_relaxed);
                g_slotArmLow[a_rig.slot].store(0, std::memory_order_relaxed);
                g_slotLayB[a_rig.slot].store(false, std::memory_order_relaxed);
            }
            a_rig.lod = 0; a_rig.wantN = 0; a_rig.occSeen = true; a_rig.occUnseenSec = 0.f; a_rig.occLod = 0; a_rig.quarter = false;
            if (a_rig.built && Tuning::Get().log >= 1.f)
                logger::info("HSB DOWN {:08X} '{}': {} ({} bodies {} out of the world; {} leaked on purpose so far){}", a_rig.actorId, a_rig.actorName, a_why, n,
                             a_touchHavok ? "taken" : "LEFT (world not trusted)", g_leaked, a_keepHandOver ? " - rebuilt at once, CBPC stays off" : "");
            a_rig.built = false;

            for (auto& sd : a_rig.sides)
                if (sd.wcTpl) {
                    a_rig.wcSpare.push_back({ sd.wcTpl, sd.wcTplN });
                    sd.wcTpl = nullptr;
                }
            a_rig.sides.clear();
            a_rig.excludeNodes.clear();
            a_rig.ownerNode.reset();
            a_rig.world.reset();
        }
        void FreeRig(Rig& a_rig) {
            if (a_rig.slot >= 0) g_slotUsed[a_rig.slot] = false;
            a_rig.slot = -1;

            g_wcTplDropped += a_rig.wcSpare.size();
            a_rig.wcSpare.clear();
        }

        void RetireRig(Rig& a_rig) {
            bool any = a_rig.rootHold || a_rig.partClone || !a_rig.sides.empty() || !a_rig.excludeNodes.empty() || a_rig.ownerNode ||
                       a_rig.trNode || a_rig.centre;
            if (!any || !FrameLanes::HeldListOn()) return;
            FrameLanes::HeldTree t;
            t.root = std::move(a_rig.rootHold);
            t.Take(a_rig.partClone);
            for (auto& sd : a_rig.sides) {
                t.Take(sd.node);
                for (auto& n : sd.chainNodes) t.Take(n);
                for (auto& n : sd.twins) t.Take(n);
                for (auto& n : sd.lay) t.Take(n);
                t.Take(sd.twinAnchor);
            }
            for (auto& n : a_rig.excludeNodes) t.Take(n);
            t.Take(a_rig.ownerNode);
            t.Take(a_rig.trNode);
            t.Take(a_rig.centre);
            FrameLanes::DeferRelease(std::move(t));
        }
        void RefilterRig(Rig& a_rig) {
            if (!a_rig.built || !a_rig.world) return;
            if (a_rig.priv && !PrivateWorld::Faulted(a_rig.priv)) {
                for (auto& sd : a_rig.sides) {
                    for (void* b : sd.bodies) if (b) RefilterInHkpWorld(a_rig.priv, b);
                    if (sd.pwc) RefilterInHkpWorld(a_rig.priv, sd.pwc);
                }
                for (auto& c : a_rig.copies) RefilterInHkpWorld(a_rig.priv, c.bhk);
                for (void* b : a_rig.trBodies) RefilterInHkpWorld(a_rig.priv, b);
            }
            WorldWriteLock lock(a_rig.world.get());
            for (auto& sd : a_rig.sides) {
                for (void* b : sd.bodies) if (b) RefilterLocked(a_rig.world.get(), b);
                if (sd.wc) RefilterLocked(a_rig.world.get(), sd.wc);
            }
        }

        bool Fail(Rig& a_rig, std::string a_why) {
            if (a_why != a_rig.lastFail && Tuning::Get().log >= 1.f)
                logger::info("HSB WAIT {:08X} '{}' softbody={}: {}", a_rig.actorId, a_rig.actorName, a_rig.def->name, a_why);
            a_rig.lastFail = std::move(a_why);
            return false;
        }

        struct PlaceMain {
            bool        read{ false };
            const void* geo{ nullptr };
            std::string geoName;
            int         nipVert[2]{ -1, -1 };
            float       nipple[2][3]{};
            bool        stUse{ false };
            float       stMaxE{ 0.f };
            int         stNPts{ 0 };
            float       stvMiss{ 0.f }, stvTol{ 0.f };
            std::string stvLm;
            int         stvAgrees{ 0 };
            bool        stvClothedKey{ false };
        };
        void PlaceRead(Rig& a_rig, RE::NiAVObject* a_root, RE::NiAVObject* a_clone, std::vector<Side>& a_sides, std::string& a_readSrc, PlaceMain& a_m,
                       BreastFitJob::JobIn& a_in) {
            const auto& tv  = Tuning::Get();
            const auto* def = a_rig.def;
            SkinMesh::BreastRegions reg;
            bool read = false;
            if (tv.sbLiveFit >= 0.5f) {

                std::vector<RE::NiAVObject*> bones[2];
                for (int s = 0; s < 2; ++s) {
                    const auto& sd = a_sides[s];
                    if (sd.chain) {
                        bones[s] = { sd.chainNodes[2].get(), sd.chainNodes[1].get(), sd.chainNodes[0].get() };
                        continue;
                    }
                    const auto& wo = sd.def->writeOrder;

                    const auto& fitB = sd.twins;
                    if (fitB.size() != wo.size()) continue;
                    for (size_t k = 0; k < wo.size(); ++k)
                        if (wo[k].body == 0) bones[s].push_back(fitB[k].get());
                    if (!sd.lay.empty())
                        for (const auto& p : sd.lay) bones[s].push_back(p.get());
                    else
                    for (size_t k = 0; k < wo.size(); ++k)
                        if (wo[k].body != 0) bones[s].push_back(fitB[k].get());
                }
                float uv[2][2];
                for (int s = 0; s < 2; ++s) {
                    const bool right = a_sides[s].def->side == 'R';
                    uv[s][0] = right ? def->nipUV[0] : 1.f - def->nipUV[0];
                    uv[s][1] = def->nipUV[1];
                }

                std::vector<RE::NiAVObject*> alt[2];
                bool haveAlt = tv.sbFitAnyFamily >= 0.5f;
                for (int s = 0; s < 2 && haveAlt; ++s) {
                    const auto& sd = a_sides[s];
                    if (sd.chain || !sd.chainNodes[0] || !sd.chainNodes[1] || !sd.chainNodes[2]) { haveAlt = false; break; }
                    alt[s] = { sd.chainNodes[2].get(), sd.chainNodes[1].get(), sd.chainNodes[0].get() };
                }

                std::string prefer, pick;
                GrabDiag::ReShapeBodyShape(a_rig.actorId, prefer);
                int fam = 0;

                std::uint32_t baseId = 0;
                if (auto* who = RE::TESForm::LookupByID<RE::Actor>(a_rig.actorId); who && who->GetActorBase())
                    baseId = who->GetActorBase()->GetFormID();
                read = SkinMesh::ReadBreastRegions(a_root, a_clone, bones, uv, 0.2f, prefer.c_str(), reg, a_readSrc, &pick, haveAlt ? &alt : nullptr, &fam,
                                                   baseId);
                if (fam == 1) a_readSrc += " [fitted on a shape skinned to her CBBE / 3BA chain - the output rides PPB's own bones (sbFitAnyFamily)]";
                if (tv.log >= 1.f && !pick.empty())
                    logger::info("HSB MESH {:08X} '{}': {}{}", a_rig.actorId, a_rig.actorName, pick,
                                 prefer.empty() ? " | ReShape has no measurement of her yet" : "");
            } else {
                a_readSrc = "sbLiveFit 0";
            }

            std::vector<std::array<float, 3>> stPts[2];
            float       stNip[2][3]{};
            bool        stUse  = false;
            float       stMaxE = 0.f;
            int         stNPts = 0;
            std::string stWhy;
            GrabDiag::StaleSkinView stv;
            if (read && ObjectHold::SbStaleSkinDisk() == 1 && a_rig.cloth == 0 && GrabDiag::ReShapeStaleSkin(a_rig.actorId, stv) && stv.stale && stv.pos) {
                const auto& dp = *stv.pos;
                if (_stricmp(reg.geoName.c_str(), stv.shape) != 0 || reg.geoVerts != stv.n)
                    stWhy = fmt::format("the shape fitted here '{}' {} v is not her body file's '{}' {} v", reg.geoName, reg.geoVerts, stv.shape, stv.n);

                auto at = [&](int a_v, const float* a_live, float* a_disk) -> bool {
                    if (a_v < 0 || a_v >= stv.n || dp.size() < 3ull * static_cast<std::size_t>(a_v) + 3) return false;
                    for (int k = 0; k < 3; ++k) {
                        a_disk[k] = dp[3ull * static_cast<std::size_t>(a_v) + k];
                        const float e = std::abs(a_live[k] - a_disk[k]);
                        if (!std::isfinite(a_disk[k]) || !std::isfinite(e)) return false;
                        stMaxE = (std::max)(stMaxE, e);
                    }
                    ++stNPts;
                    return true;
                };
                for (int s = 0; s < 2 && stWhy.empty(); ++s) {
                    if (reg.ptVert[s].size() != reg.pts[s].size()) { stWhy = "the live read's vertex numbers are incomplete"; break; }
                    stPts[s].resize(reg.pts[s].size());
                    for (std::size_t j = 0; j < reg.pts[s].size() && stWhy.empty(); ++j)
                        if (!at(reg.ptVert[s][j], reg.pts[s][j].data(), stPts[s][j].data()))
                            stWhy = fmt::format("vertex {} is not in her disk record", reg.ptVert[s][j]);
                    if (stWhy.empty() && reg.nipOk[s] && !at(reg.nipVert[s], reg.nipple[s], stNip[s]))
                        stWhy = fmt::format("her nipple vertex {} is not in her disk record", reg.nipVert[s]);
                }
                if (stWhy.empty() && stMaxE > stv.tol) {
                    stUse           = true;
                } else if (tv.log >= 1.f)
                    logger::info("HSB SKIN STALE {:08X} '{}': her DISKREAD check last missed ({:.2f} u at {}) on her naked chest, but {} -> the LIVE fit", a_rig.actorId,
                                 a_rig.actorName, stv.miss, stv.lm,
                                 stWhy.empty() ? fmt::format("her live breast skin agrees with her naked disk record now (max {:.4f} u over {} point(s), the CHECK's "
                                                             "tolerance {:.2f} u: OBody caught up since the check)", stMaxE, stNPts, stv.tol)
                                               : stWhy);
                if (!stUse) { stPts[0].clear(); stPts[1].clear(); }
            }
            a_m.read    = read;
            a_m.geo     = reg.geo;
            a_m.geoName = reg.geoName;
            for (int s = 0; s < 2; ++s) {
                a_m.nipVert[s] = reg.nipVert[s];
                std::memcpy(a_m.nipple[s], reg.nipple[s], sizeof(a_m.nipple[s]));
            }
            a_m.stUse         = stUse;
            a_m.stMaxE        = stMaxE;
            a_m.stNPts        = stNPts;
            a_m.stvMiss       = stv.miss;
            a_m.stvLm         = stv.lm ? stv.lm : "";
            a_m.stvTol        = stv.tol;
            a_m.stvAgrees     = stv.agrees;
            a_m.stvClothedKey = stv.clothedKey;

            a_in                 = BreastFitJob::JobIn{};
            a_in.nSides          = (std::min)(2, static_cast<int>(a_sides.size()));
            a_in.gridOn          = ObjectHold::SbFitGridOn();
            a_in.sbBaseRise      = tv.sbBaseRise;
            a_in.sbLiveFit       = tv.sbLiveFit;
            a_in.sbShellRadius   = tv.sbShellRadius;
            a_in.sbShellLength   = tv.sbShellLength;
            a_in.sbCoreFrac      = tv.sbCoreFrac;
            a_in.sbSphereOverlap = tv.sbSphereOverlap;
            a_in.sbNippleScale   = tv.sbNippleScale;

            a_in.topoWant = a_rig.layoutB && ObjectHold::SbLayoutShellsOn();
            if (a_in.topoWant) {
                for (int r = 0; r < 4; ++r) a_in.topoOut5[r] = ObjectHold::SbLayoutSkinOut(r);
                a_in.topoOut5[4] = ObjectHold::SbLayoutSkinOut(0);
            }
            const auto cached = g_fitCache.find(a_rig.actorId);
            for (int s = 0; s < a_in.nSides; ++s) {
                const auto& bd = *a_sides[s].def;
                auto&       si = a_in.side[s];
                si.roots       = bd.roots;
                si.defRS       = bd.defRS;
                si.defSkin     = bd.defSkin;
                si.defRSNormal = bd.defRSNormal;
                si.defNormal   = bd.defNormal;
                si.defBase     = bd.defBase;
                si.defCoreD    = bd.defCoreD;
                si.uvErr       = reg.uvErr[s];
                si.cacheOk     = cached != g_fitCache.end() && cached->second.ok[s];
                if (si.cacheOk) si.cache = cached->second.side[s];
                if (read && reg.nipOk[s]) {
                    auto toAnchor = [&](const float v[3]) -> V3 {
                        const float d[3] = { v[0] - bd.bindT[0], v[1] - bd.bindT[1], v[2] - bd.bindT[2] };
                        float o[3];
                        MulVecT(bd.bindR, d, o);
                        return { o[0], o[1], o[2] };
                    };
                    si.live  = true;
                    si.stUse = stUse;
                    if (stUse) {
                        si.diskPts.reserve(stPts[s].size());
                        for (const auto& p : stPts[s]) si.diskPts.push_back(toAnchor(p.data()));
                        si.diskNip = toAnchor(stNip[s]);
                    }
                    si.livePts.reserve(reg.pts[s].size());
                    for (const auto& p : reg.pts[s]) si.livePts.push_back(toAnchor(p.data()));
                    si.liveNip = toAnchor(reg.nipple[s]);
                } else if (tv.sbLiveFit >= 0.5f) {
                    si.preWhy = read ? "no nipple: " + reg.nipWhy[s] : a_readSrc;
                }
            }
        }

        void PlaceApply(Rig& a_rig, std::vector<Side>& a_sides, const PlaceMain& a_m, const BreastFitJob::JobIn& a_in, const BreastFitJob::JobOut& a_o,
                        std::array<Placement, 2>& a_out) {
            const auto& tv = Tuning::Get();

            a_rig.refitGeo = nullptr;
            a_rig.refitShape.clear();
            a_rig.refitVert[0] = a_rig.refitVert[1] = -1;
            a_rig.refitUnreadSaid = false;
            a_rig.refitChecks     = 0;
            a_rig.staleFit  = false;
            a_rig.staleMiss = 0.f;
            a_rig.staleLm.clear();
            a_rig.staleLiveS[0] = a_rig.staleLiveS[1] = a_rig.staleDiskS[0] = a_rig.staleDiskS[1] = -1.f;
            if (a_m.stUse) {
                a_rig.staleMiss = a_m.stvMiss;
                a_rig.staleLm   = a_m.stvLm;
            }
            for (int s = 0; s < 2; ++s) {
                auto&       sd = a_sides[s];
                const auto& bd = *sd.def;
                const auto& so = a_o.side[s];
                const auto& si = a_in.side[s];
                for (int pass = 0; pass < 2; ++pass) {
                    const auto& pr = so.pass[pass];
                    if (!pr.ran) continue;
                    if (TestSeq::Running())
                        logger::info("HSB FIT GRID {:08X} '{}' {}: the strand / skin searches {:.0f} us on {} skin points ({})", a_rig.actorId, a_rig.actorName,
                                     bd.side, pr.us, pr.nPts,
                                     pr.grid ? fmt::format("the 1 u bucket grid, {} x {} x {} cells", pr.gridN[0], pr.gridN[1], pr.gridN[2])
                                             : std::string(a_in.gridOn ? "sbFitGrid 1 but no grid (a point not a number): the full scan" : "sbFitGrid 0: the full scan"));
                    if (pass == 0 && !pr.failWhy.empty() && tv.log >= 1.f)
                        logger::warn("HSB SKIN STALE {:08X} '{}' {}: the fit from her naked disk record failed ({}) - her live skin is fitted instead (B59's "
                                     "pass)", a_rig.actorId, a_rig.actorName, bd.side, pr.failWhy);
                }
                a_out[s] = so.place;
                if (so.src == 0) {
                    if (so.fromDisk) {
                        a_rig.staleLiveS[s] = so.staleLiveS;
                        a_rig.staleDiskS[s] = so.staleDiskS;
                        a_rig.staleFit      = true;
                        sd.fitSrc = fmt::format("HER NAKED DISK RECORD (her live skin '{}' is STALE - OBody's clothed key: DISKREAD miss {:.2f} u at {}; the live "
                                                "read's vertex numbers + skin weights, the disk record's positions (max {:.2f} u off the live); nipple uvErr "
                                                "{:.4f}, {} skin points, worst shift from the default body {:.2f} u)", a_m.geoName, a_m.stvMiss, a_m.stvLm, a_m.stMaxE,
                                                si.uvErr, so.place.pts.size(), so.worst);
                    } else
                        sd.fitSrc = fmt::format("HER LIVE SKIN (nipple uvErr {:.4f}, {} skin points, worst shift from the default body {:.2f} u)", si.uvErr,
                                                so.place.pts.size(), so.worst);

                    if (a_m.geo && a_m.nipVert[s] >= 0) {
                        a_rig.refitGeo   = a_m.geo;
                        a_rig.refitShape = a_m.geoName;
                        a_rig.refitVert[s] = a_m.nipVert[s];
                        std::memcpy(a_rig.refitNip[s], a_m.nipple[s], sizeof(a_rig.refitNip[s]));
                        a_rig.refitS[s] = so.place.H;
                    }
                    auto& c = g_fitCache[a_rig.actorId];
                    c.side[s] = a_out[s];
                    c.ok[s] = true;
                    continue;
                }
                if (so.src == 1)
                    sd.fitSrc = fmt::format("her last good live measurement this session ({})", so.why.empty() ? "sbLiveFit 0" : so.why);
                else
                    sd.fitSrc = fmt::format("the DEFAULT body ({})", so.why.empty() ? "sbLiveFit 0" : so.why);
                if (!so.why.empty() && tv.log >= 1.f)
                    logger::warn("HSB FIT {:08X} '{}' {}: her live skin NOT used - {}", a_rig.actorId, a_rig.actorName, bd.side, so.why);
            }
            if (a_rig.staleFit && tv.log >= 1.f) {
                std::string sLive, sDisk;
                for (int s = 0; s < 2 && s < static_cast<int>(a_sides.size()); ++s) {
                    const char sc = a_sides[s].def ? a_sides[s].def->side : '?';
                    sLive += fmt::format("{}{} {}", s ? " / " : "", sc, a_rig.staleLiveS[s] > 0.f ? fmt::format("{:.2f}", a_rig.staleLiveS[s]) : std::string("-"));
                    sDisk += fmt::format("{}{} {}", s ? " / " : "", sc, a_rig.staleDiskS[s] > 0.f ? fmt::format("{:.2f}", a_rig.staleDiskS[s]) : std::string("-"));
                }
                logger::info("HSB SKIN STALE {:08X} '{}': her chest is naked but her live mesh still carries a clothed key (DISKREAD miss {:.2f} u at {}) -> breast "
                             "fitted from her naked disk record (S live {} vs disk {}) | her live breast points max {:.2f} u off the record over {} point(s) (the "
                             "CHECK's tolerance {:.2f} u); her CHECK agreed {} time(s) this session{}; sbStaleSkinDisk 1 (0 = B59: the live fit) | PPB writes "
                             "nothing to the game: the DRAWN skin keeps OBody's shape until OBody updates it (her live nipple is watched: HSB REFIT then rebuilds "
                             "her on it)", a_rig.actorId, a_rig.actorName, a_rig.staleMiss, a_rig.staleLm, sLive, sDisk, a_m.stMaxE, a_m.stNPts, a_m.stvTol, a_m.stvAgrees,
                             a_m.stvClothedKey ? ", OBody's OClothe registered at her last disk read" : "");
            }
        }

        void Place(Rig& a_rig, RE::NiAVObject* a_root, RE::NiAVObject* a_clone, std::vector<Side>& a_sides,
                   std::array<Placement, 2>& a_out, std::string& a_readSrc) {
            PlaceMain            m;
            BreastFitJob::JobIn  in;
            BreastFitJob::JobOut out;
            PlaceRead(a_rig, a_root, a_clone, a_sides, a_readSrc, m, in);
            BreastFitJob::RunFit(in, out);
            PlaceApply(a_rig, a_sides, m, in, out, a_out);
        }

        struct WcAsyncSide {
            bool          want{ false };
            int           n{ 0 }, nPlaced{ 0 };
            int           q[3]{};
            float         bA[3][3]{}, bB[3][3]{}, bR[3]{};
            wcfit::Row    today[3]{}, skin[3]{};
            std::string   skinWhy;
            bool          ran{ false }, failed{ false };
            wcfit::RowFit rf[3]{};
            wcfit::Row    fin[3]{};
            bool          fine[3]{};
            wcfit::Cover  before{}, after{};
            std::size_t   mound{ 0 }, cloud{ 0 };
            std::string   fitWhy;
            double        us{ 0.0 };

            char          sideCh{ 0 };
            float         bindT[3]{}, bindR[9]{};
            bool          mirrored{ false };

            int           ns{ -2 };
            float         sbA[3][3]{}, sbB[3][3]{}, sbR[3]{};
        };
        struct WcAsync {
            bool        on{ false };
            float       outU{ 0.3f }, wallBehind{ 0.f }, nipExcl{ 0.f };
            WcAsyncSide side[2];
            bool        mirror{ false };
        };

        V3 MirrorAnchor(const float a_fT[3], const float a_fR[9], const float a_tT[3], const float a_tR[9], const V3& a_p) {
            const float p[3] = { a_p[0], a_p[1], a_p[2] };
            float       v[3], d[3], o[3];
            MulVec(a_fR, p, v);
            for (int k = 0; k < 3; ++k) v[k] += a_fT[k];
            v[0] = -v[0];
            for (int k = 0; k < 3; ++k) d[k] = v[k] - a_tT[k];
            MulVecT(a_tR, d, o);
            return V3{ o[0], o[1], o[2] };
        }
        wcfit::Row MirrorRow(const float a_fT[3], const float a_fR[9], const float a_tT[3], const float a_tR[9], const wcfit::Row& a_r) {
            return { MirrorAnchor(a_fT, a_fR, a_tT, a_tR, a_r.a), MirrorAnchor(a_fT, a_fR, a_tT, a_tR, a_r.b), a_r.r };
        }

        void WcAsyncCapture(Rig& a_rig, RE::Actor* a_actor, std::vector<Side>& a_sides, bool a_rowsOn, int a_rowsLvl, const Tuning::Values& tv, WcAsync& w) {
            w = WcAsync{};
            if (!ObjectHold::WcBreastFitAsyncOn() || !a_actor) return;
            const bool fitOn = g_wcFitNow >= 0 ? g_wcFitNow == 1 : ObjectHold::WcBreastFitOn();
            if (!fitOn || !a_rowsOn || a_rowsLvl < 2 || !(tv.sbWorld >= 0.5f)) return;
            w.on         = true;
            w.outU       = g_wcFitNow >= 0 ? g_wcFitOutUNow : ObjectHold::WcBreastFitOutU();
            w.wallBehind = (std::max)(0.f, tv.sbCapWallBehindU);
            w.nipExcl    = (std::max)(0.f, tv.sbCapNipExclU);
            w.mirror     = ObjectHold::WcBreastFitMirrorOn();
            for (int s = 0; s < 2 && s < static_cast<int>(a_sides.size()); ++s) {
                auto& sd = a_sides[static_cast<std::size_t>(s)];
                auto& ws = w.side[s];
                if (!sd.def || !sd.node) continue;
                ws.sideCh = sd.def->side;
                std::memcpy(ws.bindT, sd.def->bindT, sizeof ws.bindT);
                std::memcpy(ws.bindR, sd.def->bindR, sizeof ws.bindR);
                float       wA[3][3]{}, wB[3][3]{}, wR[3]{};
                std::string why, how;
                ws.n = WcBody::BreastRowsOf(a_actor, sd.def->side, ws.bA, ws.bB, ws.bR, wA, wB, wR, &why, &how, a_rig.cloth == 0);
                const float           sc  = sd.node->world.scale;
                const RE::NiTransform inv = sd.node->world.Invert();
                for (int q = 0; q < ws.n && q < 3; ++q) {
                    const RE::NiPoint3 pa = inv * RE::NiPoint3(wA[q][0], wA[q][1], wA[q][2]);
                    const RE::NiPoint3 pb = inv * RE::NiPoint3(wB[q][0], wB[q][1], wB[q][2]);
                    const float        r  = sc > 1e-4f ? wR[q] / sc : wR[q];
                    if (!(std::isfinite(r) && r > 0.f && std::isfinite(pa.x + pa.y + pa.z + pb.x + pb.y + pb.z))) continue;
                    const int k   = ws.nPlaced++;
                    ws.today[k]   = { V3{ pa.x, pa.y, pa.z }, V3{ pb.x, pb.y, pb.z }, r };
                    ws.q[k]       = q;
                }
                float       sbA[3][3]{}, sbB[3][3]{}, sbR[3]{}, swA[3][3]{}, swB[3][3]{}, swR[3]{};
                std::string swhy, show;
                const int   ns = ObjectHold::WcBreastRowsBareSkinOn() ? WcBody::BreastRowsOf(a_actor, sd.def->side, sbA, sbB, sbR, swA, swB, swR, &swhy, &show, true) : -1;
                ws.ns = ns;
                std::memcpy(ws.sbA, sbA, sizeof ws.sbA);
                std::memcpy(ws.sbB, sbB, sizeof ws.sbB);
                std::memcpy(ws.sbR, sbR, sizeof ws.sbR);
                if (ns < 0) ws.skinWhy = "wcBreastRowsBareSkin 0: her skin-size rows cannot be read apart from what she wears";
                else if (ns != ws.n) ws.skinWhy = fmt::format("her skin-size read gave {} row(s), today's {}{}", ns, ws.n, swhy.empty() ? std::string() : " (" + swhy + ")");
                static constexpr const char* kRowName[3] = { "LOWER", "UPPER", "UPPER 2" };
                for (int k = 0; k < ws.nPlaced && ws.skinWhy.empty(); ++k) {
                    const int          q  = ws.q[k];
                    const RE::NiPoint3 pa = inv * RE::NiPoint3(swA[q][0], swA[q][1], swA[q][2]);
                    const RE::NiPoint3 pb = inv * RE::NiPoint3(swB[q][0], swB[q][1], swB[q][2]);
                    const float        r  = sc > 1e-4f ? swR[q] / sc : swR[q];
                    if (!(std::isfinite(r) && r > 0.f && std::isfinite(pa.x + pa.y + pa.z + pb.x + pb.y + pb.z))) {
                        ws.skinWhy = fmt::format("her {} row's skin size is not a number", kRowName[q]);
                        break;
                    }
                    ws.skin[k] = { V3{ pa.x, pa.y, pa.z }, V3{ pb.x, pb.y, pb.z }, r };
                }
                ws.want = ws.nPlaced > 0;
            }
        }

        bool WcAsyncMirrorRun(const BreastFitJob::JobIn& a_in, const BreastFitJob::JobOut& a_out, WcAsync& w) {
            if (a_in.nSides < 2) return false;
            int iR = -1, iL = -1;
            for (int s = 0; s < 2; ++s) {
                if (w.side[s].sideCh == 'R') iR = s;
                else if (w.side[s].sideCh == 'L') iL = s;
            }
            if (iR < 0 || iL < 0) return false;
            WcAsyncSide& R = w.side[iR];
            WcAsyncSide& L = w.side[iL];
            if (!R.want || !L.want || !R.skinWhy.empty() || !L.skinWhy.empty() || R.nPlaced <= 0 || R.nPlaced != L.nPlaced) return false;
            for (int k = 0; k < R.nPlaced; ++k)
                if (R.q[k] != L.q[k]) return false;
            const auto      t0 = std::chrono::steady_clock::now();
            std::vector<V3> mound[2];
            std::size_t     cloud[2]{};
            try {
                for (int s = 0; s < 2; ++s) {
                    const BreastFitJob::Placement& pl = a_out.side[s].place;
                    bool       fitDef   = false;
                    const auto fitCloud = l3::SkinOf(pl, fitDef);
                    if (fitDef) return false;
                    cloud[s] = fitCloud.size();
                    V3 c0{};
                    for (const auto& q : a_in.side[s].roots)
                        for (int k = 0; k < 3; ++k) c0[k] += q[k] / kStrands;
                    const V3 N  = pl.skin[0];
                    const V3 nw = ChestWallNormal(a_in.side[s].roots, N);
                    mound[s].reserve(fitCloud.size());
                    for (const auto& p : fitCloud)
                        if (l3::Dot(l3::Sub(p, c0), nw) > -w.wallBehind && l3::Len(l3::Sub(p, N)) > w.nipExcl) mound[s].push_back(p);
                }
                std::vector<V3> pooled = mound[iR];
                pooled.reserve(mound[iR].size() + mound[iL].size());
                for (const auto& p : mound[iL]) pooled.push_back(MirrorAnchor(L.bindT, L.bindR, R.bindT, R.bindR, p));
                wcfit::RowFit rf[3];
                wcfit::FitSide(R.skin, R.nPlaced, pooled, w.outU, rf);
                for (int s = 0; s < 2; ++s) {
                    WcAsyncSide& ws = w.side[s];
                    ws.ran      = true;
                    ws.mirrored = true;
                    ws.cloud    = cloud[s];
                    ws.mound    = mound[s].size();
                    ws.fitWhy.clear();
                    ws.before = wcfit::Coverage(ws.today, ws.nPlaced, mound[s]);
                    wcfit::Row now[3]{};
                    for (int k = 0; k < ws.nPlaced; ++k) now[k] = ws.today[k];
                    for (int k = 0; k < ws.nPlaced; ++k) {
                        ws.rf[k] = rf[k];
                        if (s == iL && rf[k].fitted) ws.rf[k].out = MirrorRow(R.bindT, R.bindR, L.bindT, L.bindR, rf[k].out);
                        if (!ws.rf[k].fitted) continue;
                        const wcfit::Row fin  = wcfit::OnTop(ws.rf[k].out, ws.today[k], ws.skin[k]);
                        bool             fine = std::isfinite(fin.r) && fin.r > 0.f;
                        for (int c = 0; c < 3; ++c) fine = fine && std::isfinite(fin.a[c]) && std::isfinite(fin.b[c]);
                        ws.fin[k]  = fin;
                        ws.fine[k] = fine;
                        if (fine) now[k] = fin;
                    }
                    ws.after = wcfit::Coverage(now, ws.nPlaced, mound[s]);
                }
            } catch (...) {
                R.ran = L.ran = true;
                R.failed = L.failed = true;
            }
            R.us = L.us = 0.5 * std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            return true;
        }

        void WcAsyncRun(const BreastFitJob::JobIn& a_in, const BreastFitJob::JobOut& a_out, WcAsync& w) {
            if (w.mirror && WcAsyncMirrorRun(a_in, a_out, w)) return;
            for (int s = 0; s < a_in.nSides && s < 2; ++s) {
                WcAsyncSide& ws = w.side[s];
                if (!ws.want) continue;
                const auto t0 = std::chrono::steady_clock::now();
                ws.ran        = true;
                try {
                    const BreastFitJob::Placement& pl = a_out.side[s].place;
                    bool       fitDef   = false;
                    const auto fitCloud = l3::SkinOf(pl, fitDef);
                    ws.cloud            = fitCloud.size();
                    ws.fitWhy           = ws.skinWhy;
                    if (ws.fitWhy.empty() && fitDef) ws.fitWhy = "her skin was not read (the default body's 25 layout points)";

                    V3 c0{};
                    for (const auto& q : a_in.side[s].roots)
                        for (int k = 0; k < 3; ++k) c0[k] += q[k] / kStrands;
                    const V3        N  = pl.skin[0];
                    const V3        nw = ChestWallNormal(a_in.side[s].roots, N);
                    std::vector<V3> mound;
                    mound.reserve(fitCloud.size());
                    for (const auto& p : fitCloud)
                        if (l3::Dot(l3::Sub(p, c0), nw) > -w.wallBehind && l3::Len(l3::Sub(p, N)) > w.nipExcl) mound.push_back(p);
                    ws.mound  = mound.size();
                    ws.before = wcfit::Coverage(ws.today, ws.nPlaced, mound);
                    wcfit::Row now[3]{};
                    for (int k = 0; k < ws.nPlaced; ++k) now[k] = ws.today[k];
                    if (ws.fitWhy.empty()) {
                        wcfit::FitSide(ws.skin, ws.nPlaced, mound, w.outU, ws.rf);
                        for (int k = 0; k < ws.nPlaced; ++k) {
                            if (!ws.rf[k].fitted) continue;
                            const wcfit::Row fin  = wcfit::OnTop(ws.rf[k].out, ws.today[k], ws.skin[k]);
                            bool             fine = std::isfinite(fin.r) && fin.r > 0.f;
                            for (int c = 0; c < 3; ++c) fine = fine && std::isfinite(fin.a[c]) && std::isfinite(fin.b[c]);
                            ws.fin[k]  = fin;
                            ws.fine[k] = fine;
                            if (fine) now[k] = fin;
                        }
                    }
                    ws.after = wcfit::Coverage(now, ws.nPlaced, mound);
                } catch (...) {
                    ws.failed = true;
                }
                ws.us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            }
        }

        bool WcAsyncLand(const Rig& a_rig, const WcAsync& w, int s, char a_side, int a_n, const float a_bA[3][3], const float a_bB[3][3], const float a_bR[3],
                         const int* a_rowQ, const char* const* a_rowName, Side& sd, std::string& a_txt, std::string& a_rowsTxt, float a_log) {
            if (!w.on || s < 0 || s > 1) return false;
            const WcAsyncSide& ws = w.side[s];
            const char*        no = nullptr;
            if (!ws.want) no = "her rows were not captured at the measure";
            else if (!ws.ran) no = "the worker did not run her rows' fit";
            else if (ws.failed) no = "her rows' fit FAULTED on the worker";
            else if (ws.n != a_n || ws.nPlaced != sd.wcN) no = "her rows changed since the measure (their count)";
            else {
                for (int k = 0; k < sd.wcN && !no; ++k)
                    if (ws.q[k] != a_rowQ[k]) no = "her rows changed since the measure (which rows)";
                for (int q = 0; q < a_n && q < 3 && !no; ++q)
                    if (std::memcmp(ws.bA[q], a_bA[q], sizeof ws.bA[q]) != 0 || std::memcmp(ws.bB[q], a_bB[q], sizeof ws.bB[q]) != 0 || std::memcmp(&ws.bR[q], &a_bR[q], sizeof(float)) != 0)
                        no = "her rows changed since the measure (her armour fit / her size)";
            }
            if (no) {
                if (a_log >= 1.f && ws.want)
                    logger::info("HSB WCFIT {:08X} '{}' {}: wcBreastFitAsync - {} -> fitted on the main thread now (B97's way)", a_rig.actorId, a_rig.actorName, a_side, no);
                return false;
            }
            std::string rowFitTxt, fittedTxt;
            int         nFit = 0;
            for (int k = 0; k < sd.wcN; ++k) {
                const wcfit::RowFit& rf     = ws.rf[k];
                const char*          rowWhy = rf.fitted ? nullptr : rf.why;
                if (ws.fitWhy.empty() && rf.fitted) {
                    if (ws.fine[k]) {
                        const wcfit::Row& fin = ws.fin[k];
                        sd.wcA[k] = fin.a;
                        sd.wcB[k] = fin.b;
                        sd.wcR[k] = fin.r;
                        ++nFit;
                        fittedTxt += fmt::format(" {}: r {:.2f} u, {:.2f} u long A ({:.2f} {:.2f} {:.2f}) B ({:.2f} {:.2f} {:.2f});", a_rowName[(std::min)(a_rowQ[k], 2)], fin.r,
                                                 l3::Len(l3::Sub(fin.b, fin.a)), fin.a[0], fin.a[1], fin.a[2], fin.b[0], fin.b[1], fin.b[2]);
                    } else
                        rowWhy = "the worn-forward sum is not a number";
                }
                if (!ws.fitWhy.empty()) continue;
                const float wornMove = (std::max)(l3::Len(l3::Sub(ws.today[k].a, ws.skin[k].a)), l3::Len(l3::Sub(ws.today[k].b, ws.skin[k].b)));
                rowFitTxt += fmt::format("{}{} ", rowFitTxt.empty() ? "" : "; ", a_rowName[(std::min)(a_rowQ[k], 2)]);
                rowFitTxt += rowWhy ? fmt::format("KEPT as today ({}; {} point(s))", rowWhy, rf.foot)
                                    : fmt::format("moved {:.2f} u, turned {:+.0f} / {:+.0f} deg, size x{:.3f} (on {} of her points, {} read, {} tries){}", rf.move, rf.turnA, rf.turnB,
                                                  rf.size, rf.foot, rf.used, rf.evals,
                                                  wornMove > 1e-4f || std::fabs(ws.today[k].r - ws.skin[k].r) > 1e-4f
                                                      ? fmt::format(" + her armour's worn-forward on top (ends +{:.2f} u, r {:+.2f} u)", wornMove, ws.today[k].r - ws.skin[k].r)
                                                      : std::string());
            }
            auto pct = [](const wcfit::Cover& a_c) { return a_c.pts > 0 ? 100.f * static_cast<float>(a_c.in) / static_cast<float>(a_c.pts) : 0.f; };
            a_txt = fmt::format("{} {}/{} ({:.0f}%) -> {:.0f}% (her skin out of them max {:.2f} -> {:.2f} u, they stand past her skin max {:.2f} -> {:.2f} u; on the skin her breast "
                                "was fitted on: {} of {} points her mound){}: {} | {:.0f} us ON THE WORKER (wcBreastFitAsync 1: fitted with her breast, placed here)",
                                a_side, ws.before.in, ws.before.pts, pct(ws.before), pct(ws.after), ws.before.outMax, ws.after.outMax, ws.before.pastMax, ws.after.pastMax, ws.mound,
                                ws.cloud, nFit ? "" : " - NOT FITTED", (ws.fitWhy.empty() ? rowFitTxt : "today's rows kept: " + ws.fitWhy) +
                                (ws.mirrored ? std::string(" | THE PAIR FIT (wcBreastFitMirror 1): both breasts' skin pooled, the left = the exact mirror of the right") : std::string()),
                                ws.us);
            if (nFit) a_rowsTxt += " -> FITTED to her breast skin (wcBreastFit 1, on the worker):" + fittedTxt;
            return true;
        }
        struct BfwJob {
            BreastFitJob::JobIn  in;
            BreastFitJob::JobOut out;
            std::atomic<int>     state{ 0 };
            unsigned int         mxcsr{ 0 };
            std::uint32_t        epoch{ 0 };
            double               workerUs{ 0.0 };
            WcAsync              wc;
        };
        struct BfwPending {
            std::shared_ptr<BfwJob> job;
            PlaceMain               m;
            std::string             readSrc;
            const SoftbodyDef*      def{ nullptr };
            bool                    chain{ false }, rowsOn{ false };
            std::string             bodyShape;
            std::size_t             nSides{ 0 };
            bool                    refit{ false };
            std::string             why;
            bool                    superseded{ false };
            bool                    noWorker{ false };
            std::uint32_t           epoch{ 0 };
            std::uint64_t           postFrame{ 0 };
            double                  measureMs{ 0.0 };
            WcAsync                 wcIn;

            bool                    wornOnly{ false };
            int                     wornFrom{ 0 }, wornTo{ 0 };
            BreastFitJob::InHash    inHash{};
        };
        std::atomic<std::uint32_t> g_bfwEpoch{ 0 };
        std::uint64_t              g_bfwFrame = 0;
        bool                       g_bfwBroken = false;
        struct BfwQueue {
            std::mutex                           mx;
            std::condition_variable              cv;
            std::deque<std::shared_ptr<BfwJob>>  q;
            bool                                 started{ false }, failed{ false };
        };
        BfwQueue& BfwQ() {
            static BfwQueue* s_q = new BfwQueue();
            return *s_q;
        }
        void BfwRun(BfwJob* a_j) {
            const auto t0 = std::chrono::steady_clock::now();
            int st = 2;
            try {
                BreastFitJob::RunFit(a_j->in, a_j->out);
                BreastFitJob::RunLayout(a_j->in, a_j->out);
                BreastFitJob::RunTopo(a_j->in, a_j->out);
                if (a_j->wc.on) WcAsyncRun(a_j->in, a_j->out, a_j->wc);
            } catch (...) {
                st = 3;
            }
            a_j->workerUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            a_j->state.store(st, std::memory_order_release);
        }
        void BfwWorkerLoop() {
            auto& Q = BfwQ();
            for (;;) {
                std::shared_ptr<BfwJob> j;
                {
                    std::unique_lock lk(Q.mx);
                    Q.cv.wait(lk, [&] { return !Q.q.empty(); });
                    j = std::move(Q.q.front());
                    Q.q.pop_front();
                }
                if (j->epoch != g_bfwEpoch.load(std::memory_order_acquire)) {
                    j->state.store(4, std::memory_order_release);
                    continue;
                }
                j->state.store(1, std::memory_order_relaxed);
                const unsigned int old = _mm_getcsr();
                _mm_setcsr(j->mxcsr);
                BfwRun(j.get());
                _mm_setcsr(old);
            }
        }
        bool BfwSubmit(std::shared_ptr<BfwJob> a_j) {
            auto& Q = BfwQ();
            {
                std::lock_guard lk(Q.mx);
                if (Q.failed) return false;
                if (!Q.started) {
                    try {
                        std::thread(BfwWorkerLoop).detach();
                        Q.started = true;
                    } catch (...) {
                        Q.failed = true;
                        return false;
                    }
                }
                Q.q.push_back(std::move(a_j));
            }
            Q.cv.notify_one();
            return true;
        }
        std::size_t BfwQueueDepth() {
            auto& Q = BfwQ();
            std::lock_guard lk(Q.mx);
            return Q.q.size();
        }
        bool BfwOn() { return ObjectHold::SbFitWorkerOn() && !g_bfwBroken; }

        void HashMainParts(const BfwPending& a_p, const std::vector<Side>& a_sides, int a_cloth, const WcAsync& a_wc, BreastFitJob::InHash& a_out) {
            BreastFitJob::Fnv mn, bo, cl, wc;
            const PlaceMain&  m = a_p.m;
            mn.B(m.read); mn.P(m.geo); mn.S(m.geoName); mn.I(m.nipVert[0]); mn.I(m.nipVert[1]);
            for (int s = 0; s < 2; ++s)
                for (int k = 0; k < 3; ++k) mn.F(m.nipple[s][k]);
            mn.B(m.stUse); mn.S(a_p.readSrc); mn.P(a_p.def); mn.B(a_p.chain); mn.B(a_p.rowsOn); mn.S(a_p.bodyShape); mn.U(a_p.nSides);
            bo.U(a_sides.size());
            for (const auto& sd : a_sides) {
                bo.P(sd.def); bo.P(sd.node.get());
                for (const auto& n : sd.chainNodes) bo.P(n.get());
                bo.U(sd.twins.size());
                for (const auto& n : sd.twins) bo.P(n.get());
                bo.U(sd.lay.size());
                for (const auto& n : sd.lay) bo.P(n.get());
            }
            cl.I(a_cloth);
            wc.B(a_wc.on); wc.F(a_wc.outU); wc.F(a_wc.wallBehind); wc.F(a_wc.nipExcl); wc.B(a_wc.mirror);
            for (const auto& ws : a_wc.side) {
                wc.B(ws.want); wc.I(ws.n); wc.I(ws.nPlaced);
                for (int q : ws.q) wc.I(q);
                for (int q = 0; q < 3; ++q) {
                    for (int c = 0; c < 3; ++c) { wc.F(ws.bA[q][c]); wc.F(ws.bB[q][c]); wc.F(ws.sbA[q][c]); wc.F(ws.sbB[q][c]); }
                    wc.F(ws.bR[q]); wc.F(ws.sbR[q]);
                }
                wc.S(ws.skinWhy); wc.I(ws.sideCh); wc.I(ws.ns);
                for (float v : ws.bindT) wc.F(v);
                for (float v : ws.bindR) wc.F(v);
            }
            a_out.part[BreastFitJob::kInMain]  = mn.h;
            a_out.part[BreastFitJob::kInBones] = bo.h;
            a_out.part[BreastFitJob::kInCloth] = cl.h;
            a_out.part[BreastFitJob::kInWc]    = wc.h;
        }

        bool BfwPost(Rig& a_rig, RE::NiAVObject* a_root, RE::NiAVObject* a_clone, std::vector<Side>& a_sides, bool a_chain, const std::string& a_bodyShape,
                     bool a_rowsOn, BfwPending& a_p) {
            auto job = std::make_shared<BfwJob>();
            PlaceRead(a_rig, a_root, a_clone, a_sides, a_p.readSrc, a_p.m, job->in);
            job->wc     = std::move(a_p.wcIn);
            job->mxcsr  = _mm_getcsr();
            job->epoch  = g_bfwEpoch.load(std::memory_order_relaxed);
            a_p.def       = a_rig.def;
            a_p.chain     = a_chain;
            a_p.bodyShape = a_bodyShape;
            a_p.rowsOn    = a_rowsOn;
            a_p.nSides    = a_sides.size();
            a_p.epoch     = job->epoch;
            a_p.postFrame = g_bfwFrame;
            BreastFitJob::HashJobIn(job->in, a_p.inHash);
            HashMainParts(a_p, a_sides, a_rig.cloth, job->wc, a_p.inHash);
            a_p.inHash.ok = true;
            if (!BfwSubmit(job)) {
                a_p.noWorker = true;
                return false;
            }
            a_p.job = std::move(job);
            return false;
        }

        bool BfwSameBody(const BfwPending& a_p, const Rig& a_rig, bool a_chain, const std::string& a_bodyShape, bool a_rowsOn, std::size_t a_nSides) {
            return a_p.job && a_p.def == a_rig.def && a_p.chain == a_chain && a_p.bodyShape == a_bodyShape && a_p.rowsOn == a_rowsOn && a_p.nSides == a_nSides &&
                   a_nSides >= 2;
        }

        void RefitTeardown(Rig& a_rig, const char* a_why, bool a_event, bool a_worn = false) {
            if (!BfwOn() || (!a_rig.built && !a_rig.bfw)) {
                Teardown(a_rig, true, a_why, true);
                return;
            }
            if (a_rig.bfw) {
                if (a_event) {
                    a_rig.bfw->superseded = true;
                    a_rig.bfw->why        = a_why ? a_why : "";
                }
                a_rig.bfw->wornOnly = a_rig.bfw->wornOnly && a_worn;
                return;
            }
            a_rig.bfwWorn   = (a_rig.bfwWanted ? a_rig.bfwWorn : true) && a_worn;
            a_rig.bfwWanted = true;
            a_rig.bfwWhy    = a_why ? a_why : "";
        }

        constexpr float kRebaseM   = 32.f;
        constexpr float kTeleportM = 0.5f;
        constexpr float kCopyRangeM = 5.f;

        constexpr float kWcFitTrustU = 4.f;

        void QuatFromRotVec(const float a_v[3], float a_q[4]) {
            const float a = std::sqrt(a_v[0] * a_v[0] + a_v[1] * a_v[1] + a_v[2] * a_v[2]);
            if (a < 1e-7f) { a_q[0] = 0.5f * a_v[0]; a_q[1] = 0.5f * a_v[1]; a_q[2] = 0.5f * a_v[2]; a_q[3] = 1.f; }
            else {
                const float s = std::sin(0.5f * a) / a;
                a_q[0] = a_v[0] * s; a_q[1] = a_v[1] * s; a_q[2] = a_v[2] * s; a_q[3] = std::cos(0.5f * a);
            }
            const float n = std::sqrt(a_q[0] * a_q[0] + a_q[1] * a_q[1] + a_q[2] * a_q[2] + a_q[3] * a_q[3]);
            for (int k = 0; k < 4; ++k) a_q[k] /= n;
        }
        float SegDistM(const float p[3], const float a[3], const float b[3]) {
            const float ab[3]{ b[0] - a[0], b[1] - a[1], b[2] - a[2] }, ap[3]{ p[0] - a[0], p[1] - a[1], p[2] - a[2] };
            const float l2 = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
            const float t  = l2 > 0.f ? std::clamp((ap[0] * ab[0] + ap[1] * ab[1] + ap[2] * ab[2]) / l2, 0.f, 1.f) : 0.f;
            const float d[3]{ a[0] + ab[0] * t - p[0], a[1] + ab[1] * t - p[1], a[2] + ab[2] * t - p[2] };
            return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        }

        float SegSegDist(const float p1[3], const float q1[3], const float p2[3], const float q2[3]) {
            const float d1[3]{ q1[0] - p1[0], q1[1] - p1[1], q1[2] - p1[2] }, d2[3]{ q2[0] - p2[0], q2[1] - p2[1], q2[2] - p2[2] };
            const float r[3]{ p1[0] - p2[0], p1[1] - p2[1], p1[2] - p2[2] };
            auto dot = [](const float* x, const float* y) { return x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; };
            const float a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r);
            constexpr float kEps = 1e-12f;
            float s = 0.f, t = 0.f;
            if (a <= kEps && e <= kEps) { s = t = 0.f; }
            else if (a <= kEps) { s = 0.f; t = std::clamp(f / e, 0.f, 1.f); }
            else {
                const float c = dot(d1, r);
                if (e <= kEps) { t = 0.f; s = std::clamp(-c / a, 0.f, 1.f); }
                else {
                    const float b = dot(d1, d2), den = a * e - b * b;
                    s = den > kEps ? std::clamp((b * f - c * e) / den, 0.f, 1.f) : 0.f;
                    t = (b * s + f) / e;
                    if (t < 0.f) { t = 0.f; s = std::clamp(-c / a, 0.f, 1.f); }
                    else if (t > 1.f) { t = 1.f; s = std::clamp((b - c) / a, 0.f, 1.f); }
                }
            }
            const float c1[3]{ p1[0] + d1[0] * s, p1[1] + d1[1] * s, p1[2] + d1[2] * s }, c2[3]{ p2[0] + d2[0] * t, p2[1] + d2[1] * t, p2[2] + d2[2] * t };
            const float d[3]{ c1[0] - c2[0], c1[1] - c2[1], c1[2] - c2[2] };
            return std::sqrt(dot(d, d));
        }

        constexpr float kNpcArmReachM = 1.5f;
        struct NearActor {
            RE::NiPointer<RE::Actor> actor;
            RE::FormID               id{ 0 };
            float                    pos[3]{};      // game units
            bool                     combat{ false };
            bool                     nonGeneric{ false };
        };
        std::vector<NearActor>         g_near;
        std::unordered_set<RE::FormID> g_highIds;
        bool                           g_nearValid = false;
        int                            g_nearChildren = 0;

        bool NonGeneric(RE::Actor* a_actor) {
            if (!a_actor) return false;
            static RE::TESFaction* s_cur = nullptr;
            static RE::TESFaction* s_pot = nullptr;
            static bool            s_looked = false;
            if (!s_looked) {
                s_looked = true;
                s_cur = RE::TESForm::LookupByID<RE::TESFaction>(0x0005C84E);
                s_pot = RE::TESForm::LookupByID<RE::TESFaction>(0x0005C84D);
                logger::info("HSB COPIES: the B3 type gate's factions - CurrentFollowerFaction {} / PotentialFollowerFaction {}",
                             s_cur ? "found" : "NOT FOUND", s_pot ? "found" : "NOT FOUND");
            }
            if (a_actor->IsPlayerTeammate()) return true;
            if (s_cur && a_actor->IsInFaction(s_cur)) return true;
            if (s_pot && a_actor->IsInFaction(s_pot)) return true;
            auto* base = a_actor->GetActorBase();
            return base && base->IsUnique();
        }

        bool TrHeadPose(const Rig& a_rig, float a_R[9], float a_P[3], float a_q[4]) {
            auto* n = a_rig.trNode.get();
            if (!n) return false;
            RotFromNi(n->world.rotate, a_R);
            QuatFromRot(a_R, a_q);
            a_P[0] = n->world.translate.x * kSkyrimToHavok - a_rig.org[0];
            a_P[1] = n->world.translate.y * kSkyrimToHavok - a_rig.org[1];
            a_P[2] = n->world.translate.z * kSkyrimToHavok - a_rig.org[2];
            return std::isfinite(a_P[0] + a_P[1] + a_P[2]);
        }

        void PlaceTestRigAtRest(Rig& a_rig) {
            float HR[9], HP[3], Hq[4];
            if (!a_rig.trHead || !TrHeadPose(a_rig, HR, HP, Hq)) return;
            SetPose(HkOf(a_rig.trHead), HP, Hq);
            ZeroVelocity(HkOf(a_rig.trHead));
            for (size_t i = 0; i < a_rig.trBodies.size() && i < a_rig.trRel.size(); ++i) {
                const auto& rel = a_rig.trRel[i];
                float o[3], q[4];
                MulVec(HR, rel.data(), o);
                QuatMul(Hq, rel.data() + 3, q);
                const float p[3]{ HP[0] + o[0], HP[1] + o[1], HP[2] + o[2] };
                void* hk = HkOf(a_rig.trBodies[i]);
                SetPose(hk, p, q);
                ZeroVelocity(hk);
            }
        }

        void DropParkedCopies(Rig& a_rig) {
            for (auto it = a_rig.copies.begin(); it != a_rig.copies.end();) {
                if (!it->parked) { ++it; continue; }
                if (it->bhk) {
                    if (a_rig.rigHost) {
                        if (!RetireOwnBody(it->bhk, a_rig.priv)) ++g_leaked;
                    } else {
                        RemoveBodyFromHkpWorld(it->bhk, a_rig.priv);
                        ++g_leaked;
                    }
                }
                ++a_rig.copyDropped;
                it = a_rig.copies.erase(it);
            }
        }

        void ShiftPrivate(Rig& a_rig, const float a_d[3]) {
            DropParkedCopies(a_rig);
            auto shift = [&](void* a_bhk) {
                void* hk = HkOf(a_bhk);
                float R[9], P[3], q[4];
                if (!hk || !BodyTransform(hk, R, P)) return;
                QuatFromRot(R, q);
                const float p[3]{ P[0] - a_d[0], P[1] - a_d[1], P[2] - a_d[2] };
                SetPose(hk, p, q);
            };
            for (auto& sd : a_rig.sides) {
                shift(sd.anchor);
                for (void* b : sd.bodies) if (b) shift(b);
                if (sd.pwc) shift(sd.pwc);
            }
            for (auto& c : a_rig.copies) shift(c.bhk);
            if (a_rig.trHead) shift(a_rig.trHead);
            for (void* b : a_rig.trBodies) shift(b);
        }

        constexpr float kCopyClearU      = 0.5f;
        constexpr float kCopyNominalKg   = 3.f;
        constexpr float kCopyInertiaMult = 8.f;

        constexpr float kCopyMaxLinMS    = 20.f;
        constexpr float kCopyMaxAngRS    = 60.f;
        constexpr float kCopySubstepM    = 0.015f;

        constexpr float kCopyNearM       = 0.6f;

        constexpr float kCopyArmMinM     = 0.05f;

        std::uint32_t g_copyGen = 1;
        float         g_copyMassKnobs[3]{ -1.f, -1.f, -1.f };
        bool          g_copyMassKnobsSet = false;

        struct CopyFrame {
            bool  gate{ false };
            bool  dyn{ false };
            float jumpNpcM{ 0.f };
            float jumpPlayerM{ 0.f };
            float shallowM{ -1.f };
            float slowMS{ 0.f };
            void* heldHk[2]{};
            bool  heldHer[2]{};
            int   rearm{ -1 };
            float heavyKg{ 0.f };

            bool  placeAtRest{ false };

            bool  dry{ false };
        };

        void ClearT3cReceipts(Rig& a_rig) {
            a_rig.heldHerFrames[0] = a_rig.heldHerFrames[1] = 0;
            for (int& g : a_rig.gateArmed) g = 0;
            a_rig.gateCleared = a_rig.gateFramesMax = 0;
            a_rig.gateClearedShallow = 0;
            a_rig.copyCappedTurn     = 0;
            a_rig.gateFramesSum = 0.0;
            a_rig.copyAuthChanges = a_rig.copyGenRemakes = a_rig.copyCapped = a_rig.copyNan = 0;
            a_rig.jumpsNpc = a_rig.jumpsPlayer = 0;
            a_rig.stepsSum = 0.0;
            a_rig.stepsN = a_rig.stepsMax = a_rig.stepsRaised = 0;
            a_rig.vFastMax = 0.f;
            a_rig.privSamples.clear();
            a_rig.joinSamples.clear();
            for (auto& c : a_rig.copies) c.devMax = 0.f;
        }

        std::uint32_t OneWord(const Rig& a_rig, std::uint32_t a_word) {
            if (a_rig.one) return a_word | kPcwOneMark;
            if (a_rig.oneStrip) return a_word & ~kPcwOneMark;
            return a_word;
        }

        void CensusLine(Rig& a_rig, const char* a_whose) {
            std::string tail;
            if (a_rig.oneSrcBit7)
                tail = fmt::format(" | *** a source carries the mark bit: {} - on a host stand-in the bit is cleared on the copy, a tenant reads "
                                   "that word without it", a_rig.oneSrcBit7What ? a_rig.oneSrcBit7What : "?");
            if (a_rig.oneMarkRewritten)
                tail += fmt::format(" | *** {} copy word(s) had to be written AGAIN at birth: the new body did not carry the word it was made with",
                                    a_rig.oneMarkRewritten);
            logger::info("HSB COPIES CENSUS {:08X} '{}' ({}): {} source word(s) read this window; bit 7 (0x80 - the mark of her breast's OWN copies "
                         "at pcwOne 2) set on {} of them, bit 13 (0x2000) on {}{}", a_rig.actorId, a_rig.actorName, a_whose, a_rig.oneSrcWords,
                         a_rig.oneSrcBit7, a_rig.oneSrcBit13, tail);
            a_rig.oneSrcWords = a_rig.oneSrcBit7 = a_rig.oneSrcBit13 = a_rig.oneMarkRewritten = 0;
            a_rig.oneSrcBit7What = nullptr;
        }

        void ApplyCopyWord(Rig& a_rig, Copy& a_c) {
            if (!a_c.bhk) return;
            const std::uint32_t want = OneWord(a_rig, a_c.word | ((a_c.parked || a_c.gate || a_c.ignoreHer) ? 0x4000u : 0u));
            if (want == a_c.applied) return;
            SetFilterWord(HkOf(a_c.bhk), want);
            RefilterInHkpWorld(a_rig.priv, a_c.bhk);
            a_c.applied = want;
        }
        void ArmGate(Rig& a_rig, Copy& a_c, int a_why) {
            if (!a_c.gate) {
                a_c.gate       = true;
                a_c.gateFrames = 0;
            }
            a_c.gateSOk  = false;
            a_c.gateHold = 'f';
            ++a_rig.gateArmed[std::clamp(a_why, 0, kGateN - 1)];
        }

        void SetCopyReach(Copy& a_c) {
            float reach = 0.f;
            if (a_c.kind == 3) {
                reach = std::sqrt(a_c.bc[0] * a_c.bc[0] + a_c.bc[1] * a_c.bc[1] + a_c.bc[2] * a_c.bc[2]) +
                        std::sqrt(a_c.h[0] * a_c.h[0] + a_c.h[1] * a_c.h[1] + a_c.h[2] * a_c.h[2]);
            } else if (a_c.kind == 1) {
                reach = std::sqrt(a_c.h[0] * a_c.h[0] + a_c.h[1] * a_c.h[1] + a_c.h[2] * a_c.h[2]);
            } else if (a_c.sh) {
                const CopyCaps& k = *a_c.sh;
                for (int i = 0; i < a_c.n && i < kMaxListChildren; ++i) {
                    const float la = std::sqrt(k.a[i][0] * k.a[i][0] + k.a[i][1] * k.a[i][1] + k.a[i][2] * k.a[i][2]);
                    const float lb = std::sqrt(k.b[i][0] * k.b[i][0] + k.b[i][1] * k.b[i][1] + k.b[i][2] * k.b[i][2]);
                    reach = (std::max)(reach, (std::max)(la, lb) + (std::max)(0.f, k.r[i]));
                }
            }
            a_c.reach = std::isfinite(reach) ? reach : 0.f;
        }

        int NearestAnchor(const Rig& a_rig, const float a_x[3]) {
            int   best = -1;
            float bd   = 0.f;
            for (int s = 0; s < a_rig.nAnc && s < 2; ++s) {
                const float d = Dist3(a_x, a_rig.ancP[s]);
                if (best < 0 || d < bd) { best = s; bd = d; }
            }
            return best;
        }
        float RelMove(const Rig& a_rig, const float a_xLast[3], const float a_x[3]) {
            const int best = NearestAnchor(a_rig, a_x);
            if (best < 0) return -1.f;
            float e2 = 0.f;
            for (int k = 0; k < 3; ++k) {
                const float e = (a_x[k] - a_xLast[k]) - (a_rig.ancP[best][k] - a_rig.ancP0[best][k]);
                e2 += e * e;
            }
            const float r = std::sqrt(e2);
            return std::isfinite(r) ? r : -1.f;
        }

        void BuildShellSegs(Rig& a_rig) {
            a_rig.segs.clear();
            a_rig.segsOk = true;
            for (size_t s = 0; s < a_rig.sides.size() && s < 2; ++s) {
                const auto& sd = a_rig.sides[s];
                for (int i = 0; i < kAllBodies; ++i) {
                    if (!sd.present[i] || !sd.bodies[i]) continue;
                    void* hk = HkOf(sd.bodies[i]);
                    float R[9], P[3];
                    ShapeRead sr;
                    if (!hk || !BodyTransform(hk, R, P) || !ReadShapeLocal(hk, sr) || sr.kind != 2) continue;
                    for (int j = 0; j < sr.n; ++j) {
                        ShellSeg g;
                        float oa[3], ob[3];
                        MulVec(R, sr.a[j], oa);
                        MulVec(R, sr.b[j], ob);
                        for (int k = 0; k < 3; ++k) {
                            g.a[k] = P[k] + oa[k];
                            g.b[k] = P[k] + ob[k];
                        }
                        g.r    = sr.r[j];
                        g.side = static_cast<int>(s);
                        g.body = i;
                        a_rig.segs.push_back(g);
                    }
                }
            }
        }

        float SegBoxDist(const float a_p[3], const float a_q[3], const float a_h[3]) {
            auto d2 = [&](float t) {
                float s = 0.f;
                for (int k = 0; k < 3; ++k) {
                    const float x = a_p[k] + (a_q[k] - a_p[k]) * t;
                    const float e = (std::max)(0.f, std::fabs(x) - a_h[k]);
                    s += e * e;
                }
                return s;
            };
            float lo = 0.f, hi = 1.f;
            for (int it = 0; it < 40; ++it) {
                const float m1 = lo + (hi - lo) / 3.f, m2 = hi - (hi - lo) / 3.f;
                if (d2(m1) <= d2(m2)) hi = m2;
                else lo = m1;
            }
            return std::sqrt((std::min)(d2(0.5f * (lo + hi)), (std::min)(d2(0.f), d2(1.f))));
        }

        void CopyMeets(const Rig& a_rig, const Copy& a_c, std::uint32_t a_out[2]) {
            a_out[0] = a_out[1] = 0;
            for (size_t s = 0; s < a_rig.sides.size() && s < 2; ++s)
                for (int i = 0; i < kAllBodies; ++i)
                    if (a_rig.sides[s].present[i] && WouldCollide(a_c.word, BreastWord(a_rig.slot, static_cast<int>(s), i))) a_out[s] |= 1u << i;
        }

        constexpr float kClearNone = 1e9f;
        constexpr float kClearDeep = -1e9f;
        float CopyClearance(const Rig& a_rig, const Copy& a_c, const std::uint32_t a_meets[2], const float a_R[9], const float a_P[3], float a_floor) {
            float sMin = kClearNone;
            for (const auto& g : a_rig.segs) {
                if (g.side < 0 || g.side > 1 || !((a_meets[g.side] >> g.body) & 1u)) continue;
                if (a_c.kind == 1 || a_c.kind == 3) {
                    float da[3], db[3], la[3], lb[3];
                    for (int k = 0; k < 3; ++k) {
                        da[k] = g.a[k] - a_P[k];
                        db[k] = g.b[k] - a_P[k];
                    }
                    MulVecT(a_R, da, la);
                    MulVecT(a_R, db, lb);
                    if (a_c.kind == 3)
                        for (int k = 0; k < 3; ++k) {
                            la[k] -= a_c.bc[k];
                            lb[k] -= a_c.bc[k];
                        }
                    const float d = SegBoxDist(la, lb, a_c.h);

                    const float s = !std::isfinite(d) ? kClearDeep : (d <= 0.f ? kClearDeep : d - g.r);
                    sMin = (std::min)(sMin, std::isfinite(s) ? s : kClearDeep);
                    if (sMin < a_floor) return sMin;
                } else {
                    if (!a_c.sh) return kClearDeep;
                    const CopyCaps& ck = *a_c.sh;
                    for (int i = 0; i < a_c.n && i < kMaxListChildren; ++i) {
                        float oa[3], ob[3], A[3], B[3];
                        MulVec(a_R, ck.a[i], oa);
                        MulVec(a_R, ck.b[i], ob);
                        for (int k = 0; k < 3; ++k) {
                            A[k] = a_P[k] + oa[k];
                            B[k] = a_P[k] + ob[k];
                        }
                        const float s = SegSegDist(A, B, g.a, g.b) - ck.r[i] - g.r;
                        sMin = (std::min)(sMin, std::isfinite(s) ? s : kClearDeep);
                        if (sMin < a_floor) return sMin;
                    }
                }
            }
            return sMin;
        }

        struct CopySplitState {
            bool              on{ false };
            std::uint64_t     t0{ 0 };
            std::uint64_t     readTicks{ 0 };
            std::uint64_t     offered{ 0 }, synced{ 0 };
            PpbMcw::FrameKeys keys;
        };
        CopySplitState g_cs;

        struct CopySplitScope {
            bool on;
            CopySplitScope(bool a_host, void* a_hk) : on(a_host && g_cs.on) {
                if (!on) return;
                if (a_hk) {
                    ++g_cs.offered;
                    g_cs.keys.Put(reinterpret_cast<std::uintptr_t>(a_hk), 0u, nullptr);
                }
                g_cs.t0 = PpbMcw::Ticks();
            }
            ~CopySplitScope() {
                if (on && g_cs.t0) {
                    g_cs.readTicks += PpbMcw::Ticks() - g_cs.t0;
                    g_cs.t0 = 0;
                }
            }
            CopySplitScope(const CopySplitScope&)            = delete;
            CopySplitScope& operator=(const CopySplitScope&) = delete;
        };

        struct WdBatch {
            std::vector<PpbCopyDrive::Job> jobs;
            std::vector<PpbCopyDrive::Out> outs;
            std::uint64_t frame{ 0 };
            std::uint64_t epoch{ 0 };
            unsigned int  mxcsr{ 0 };
            double        workerUs{ 0.0 };
            bool          pending{ false };
            bool          handed{ false };
            bool          dead{ false };
        };
        struct WdSnap {
            const void*   hk{ nullptr };
            std::int8_t   shape{ -1 }, pose{ -1 }, vel{ -1 }, wc{ -1 };
            ShapeRead     sr;
            float         R[9]{}, P[3]{}, v[3]{}, w[3]{};
            std::uint32_t word{ 0 };
            float         cl[4]{};
        };
        constexpr std::uint32_t kWdChunk = 256;
        struct WdState {
            bool                                   on{ false };
            bool                                   world{ false };
            PpbCopyDrive::SlotIndex                idx;
            std::vector<std::unique_ptr<WdSnap[]>> blocks;
            std::uint32_t                          n{ 0 };
            WorkDriveStats                         st{};
        };
        WdState g_wd;

        bool      g_leanShape = false;
        ShapeRead g_srLean;

        void CapsFrom(Copy& a_c, const ShapeRead& a_sr) {
            if (!a_c.sh) a_c.sh = std::make_unique<CopyCaps>();
            CopyCaps& k = *a_c.sh;
            if (!g_leanShape) {
                std::memcpy(k.a, a_sr.a, sizeof(k.a));
                std::memcpy(k.b, a_sr.b, sizeof(k.b));
                std::memcpy(k.r, a_sr.r, sizeof(k.r));
                return;
            }
            const int m = a_sr.fromBounds ? kMaxListChildren : std::clamp(a_sr.n, 0, kMaxListChildren);
            for (int i = 0; i < kMaxListChildren; ++i) {
                const bool in = i < m;
                for (int q = 0; q < 3; ++q) {
                    k.a[i][q] = in ? a_sr.a[i][q] : 0.f;
                    k.b[i][q] = in ? a_sr.b[i][q] : 0.f;
                }
                k.r[i] = in ? a_sr.r[i] : 0.f;
            }
        }
        WdSnap& WdRowAt(std::uint32_t a_at) { return g_wd.blocks[a_at / kWdChunk][a_at % kWdChunk]; }
        WdSnap& WdRow(void* a_hk) {
            ++g_wd.st.reads;
            if (const std::int64_t i = g_wd.idx.Find(a_hk); i >= 0) {
                ++g_wd.st.hits;
                return WdRowAt(static_cast<std::uint32_t>(i));
            }
            const std::uint32_t at = g_wd.n++;
            if (at / kWdChunk >= g_wd.blocks.size()) g_wd.blocks.push_back(std::make_unique<WdSnap[]>(kWdChunk));
            WdSnap& e = WdRowAt(at);
            e.hk    = a_hk;
            e.shape = e.pose = e.vel = e.wc = -1;
            g_wd.idx.Put(a_hk, at);
            ++g_wd.st.distinct;
            return e;
        }

        bool WdPose(void* a_hk, float a_R[9], float a_P[3]) {
            WdSnap& e = WdRow(a_hk);
            if (e.pose < 0) e.pose = BodyTransform(a_hk, e.R, e.P) ? 1 : 0;
            if (!e.pose) return false;
            std::memcpy(a_R, e.R, sizeof(e.R));
            std::memcpy(a_P, e.P, sizeof(e.P));
            return true;
        }

        const WdSnap* WdReadAll(void* a_hk, bool a_posed) {
            WdSnap& e = WdRow(a_hk);
            if (e.shape < 0) e.shape = (g_leanShape ? ReadShapeLocalFast(a_hk, e.sr) : ReadShapeLocal(a_hk, e.sr)) ? 1 : 0;
            if (!e.shape) return nullptr;
            if (!a_posed) {
                if (e.pose < 0) e.pose = BodyTransform(a_hk, e.R, e.P) ? 1 : 0;
                if (!e.pose) return nullptr;
                if (e.vel < 0) e.vel = GetVelocity(a_hk, e.v, e.w) ? 1 : 0;
                if (!e.vel) return nullptr;
            }
            if (e.wc < 0) {
                e.word = static_cast<RE::hkpRigidBody*>(a_hk)->collidable.broadPhaseHandle.collisionFilterInfo.filter;
                alignas(16) float cl[4];
                _mm_store_ps(cl, static_cast<RE::hkpRigidBody*>(a_hk)->motion.motionState.sweptTransform.centerOfMassLocal.quad);
                std::memcpy(e.cl, cl, sizeof(e.cl));
                e.wc = 1;
            }
            return &e;
        }

        struct WdOps {
            static void  QuatFromRot(const float m[9], float q[4]) { Engine::QuatFromRot(m, q); }
            static void  QuatFromRotVec(const float a_v[3], float a_q[4]) { ::PpbBreast::Softbody::QuatFromRotVec(a_v, a_q); }
            static void  QuatMul(const float a[4], const float b[4], float o[4]) { Engine::QuatMul(a, b, o); }
            static void  RotFromQuat(const float q[4], float m[9]) { Engine::RotFromQuat(q, m); }
            static void  MulVec(const float m[9], const float v[3], float o[3]) { Engine::MulVec(m, v, o); }
            static float Dist3(const float a[3], const float b[3]) { return ::PpbBreast::Softbody::Dist3(a, b); }
            static bool  BodyTransform(void* hk, float r[9], float p[3]) { return Engine::BodyTransform(hk, r, p); }
            static void  SetPose(void* hk, const float p[3], const float q[4]) { Engine::SetPose(hk, p, q); }
            static void  ZeroVelocity(void* hk) { Engine::ZeroVelocity(hk); }
            static void  KeyframeTo(void* hk, const float p[3], const float q[4], float inv) { Engine::KeyframeTo(hk, p, q, inv); }
        };
        static_assert(PpbCopyDrive::kTeleportM == kTeleportM && PpbCopyDrive::kCopyNearM == kCopyNearM, "CopyDrive.h's constants are this file's");

        void WdRun(WdBatch& a_b, bool a_onlyNotRan) {
            const unsigned int old = _mm_getcsr();
            _mm_setcsr(a_b.mxcsr);
            const std::size_t n = (std::min)(a_b.jobs.size(), a_b.outs.size());
            for (std::size_t i = 0; i < n; ++i)
                if (!a_onlyNotRan || !(a_b.outs[i].flags & PpbCopyDrive::kOutRan)) PpbCopyDrive::Drive<WdOps>(a_b.jobs[i], a_b.outs[i]);
            _mm_setcsr(old);
        }

        bool WdDefer(Rig& a_rig, Copy* c, void* a_hk, const char* a_what, float a_dt, float a_inv, RE::FormID a_owner, int a_hand, const CopyFrame& a_cf,
                     const CopyHostPose* a_pose, bool a_soft, const ShapeRead& sr, const float R[9], const float P[3], const float v[3], const float w[3],
                     std::uint32_t word, const float a_cl[4], int a_kindNow, const void* a_gShape) {

            const bool held    = a_hk == a_cf.heldHk[0] || a_hk == a_cf.heldHk[1];
            const bool npcBody = a_owner != 0 && !held;
            const bool wantDyn = (a_cf.dyn || (a_rig.rigHost && a_soft)) && npcBody;
            const bool gone    = c && c->bhk && (!HkOf(c->bhk) || static_cast<void*>(static_cast<RE::hkpRigidBody*>(HkOf(c->bhk))->world) != a_rig.priv);
            const bool kindChg = c && c->bhk && (c->kind != a_kindNow || (a_kindNow == 2 && c->n != sr.n) || (a_kindNow == 3 && c->shareShape != a_gShape));
            const bool authChg = c && c->bhk && c->dyn != wantDyn;
            const bool genChg  = c && c->bhk && wantDyn && c->dyn && c->gen != g_copyGen;
            const bool rebuild = !c || !c->bhk || gone || kindChg || authChg || genChg;

            const char why = !c ? 'b' : (rebuild ? 'r' : ((wantDyn || c->dyn) ? 'd' : (c->parked ? 'u'
                           : ((!a_rig.rigHost || a_cf.gate || a_rig.nAnc != 1) ? 'o' : (OneWord(a_rig, word) != c->applied ? 'w' : 0)))));
            if (why) {
                ++(why == 'b' ? g_wd.st.inBirth : why == 'r' ? g_wd.st.inRemake : why == 'd' ? g_wd.st.inDyn : why == 'u' ? g_wd.st.inUnpark
                   : why == 'w' ? g_wd.st.inWord : g_wd.st.inOther);
                return false;
            }
            {
                void* hc = HkOf(c->bhk);
                if (a_kindNow == 3) {
                } else if (sr.kind == 1) {
                    bool diff = false;
                    for (int k = 0; k < 3; ++k) diff |= std::abs(sr.h[k] - c->h[k]) > 0.0005f;
                    if (diff && SetBoxHalfExtents(hc, sr.h)) {
                        std::memcpy(c->h, sr.h, sizeof(c->h));
                        SetCopyReach(*c);
                    }
                } else if (!c->fixedShape) {
                    bool diff = false;
                    if (!c->sh) c->sh = std::make_unique<CopyCaps>();
                    const CopyCaps& ck = *c->sh;
                    for (int i = 0; i < sr.n && !diff; ++i) {
                        diff |= std::abs(sr.r[i] - ck.r[i]) > 0.0002f;
                        for (int k = 0; k < 3; ++k) diff |= std::abs(sr.a[i][k] - ck.a[i][k]) > 0.0002f || std::abs(sr.b[i][k] - ck.b[i][k]) > 0.0002f;
                    }
                    if (diff) {
                        if (RewriteCapsules(hc, sr.n, sr.a, sr.b, sr.r)) {
                            CapsFrom(*c, sr);
                            SetCopyReach(*c);
                        } else c->kind = 0;
                    }
                }
                c->word = word;
            }
            c->seen  = true;
            c->what  = a_what;
            c->owner = a_owner;
            c->hand  = a_hand;
            const bool srcChg = c->posed != (a_pose != nullptr);
            c->posed = a_pose != nullptr;
            if (srcChg) {
                c->srcLastOk = false;
                ++a_rig.copySrcSwitch;
            }
            float moveM = -1.f;
            if (c->srcLastOk) {
                const float xNow[3]{ P[0] - a_rig.org[0], P[1] - a_rig.org[1], P[2] - a_rig.org[2] };
                const float xLast[3]{ c->srcLast[0] - a_rig.org[0], c->srcLast[1] - a_rig.org[1], c->srcLast[2] - a_rig.org[2] };
                moveM = RelMove(a_rig, xLast, xNow);
                if (moveM < 0.f) {
                    const float absM = Dist3(P, c->srcLast);
                    moveM = std::isfinite(absM) ? absM : -1.f;
                }
            }
            const float jumpM    = npcBody ? a_cf.jumpNpcM : a_cf.jumpPlayerM;
            const bool  srcJump  = jumpM > 0.f && moveM >= 0.f && a_cf.rearm < 0 && moveM > jumpM;
            const bool  oneFirst = a_rig.oneStrip && c->oneFrame != g_frame;
            if (oneFirst) {
                c->oneFrame  = g_frame;
                c->onePlaced = false;
            }
            std::memcpy(c->srcLast, P, sizeof(c->srcLast));
            c->srcLastOk = true;
            c->ignoreHer = false;
            if (moveM >= 0.f && a_cf.rearm < 0) c->moveMax90M = (std::max)(c->moveMax90M, moveM / (std::max)(1.f, a_dt * 90.f));
            if (a_rig.oneStrip) std::memcpy(c->oneP, P, sizeof(c->oneP));
            c->gate = false;
            ApplyCopyWord(a_rig, *c);

            WdBatch& b = *a_rig.wdBatch;
            PpbCopyDrive::Job j{};
            j.hk = HkOf(c->bhk);
            std::memcpy(j.R, R, sizeof(j.R));
            std::memcpy(j.P, P, sizeof(j.P));
            std::memcpy(j.v, v, sizeof(j.v));
            std::memcpy(j.w, w, sizeof(j.w));
            for (int k = 0; k < 3; ++k) j.cl[k] = a_pose ? 0.f : a_cl[k];
            std::memcpy(j.c, sr.c, sizeof(j.c));
            std::memcpy(j.org, a_rig.org, sizeof(j.org));
            std::memcpy(j.anc, a_rig.ancP[0], sizeof(j.anc));
            std::memcpy(j.ancV, a_rig.ancV[0], sizeof(j.ancV));
            j.dt    = a_dt;
            j.inv   = a_inv;
            j.nAnc  = a_rig.nAnc;
            j.flags = ((srcJump || a_cf.rearm >= 0 || srcChg) ? PpbCopyDrive::kForcePlace : 0u) | (a_cf.placeAtRest ? PpbCopyDrive::kPlaceAtRest : 0u) |
                      (oneFirst ? PpbCopyDrive::kOneFirst : 0u) | (a_rig.oneStrip ? PpbCopyDrive::kOneStrip : 0u) |
                      ((c->applied & 0x4000u) ? PpbCopyDrive::kApplied14 : 0u) | (a_kindNow == 1 ? PpbCopyDrive::kBox : 0u) |
                      (srcJump ? PpbCopyDrive::kSrcJump : 0u) | (npcBody ? PpbCopyDrive::kNpcBody : 0u);
            c->wdJob   = static_cast<std::int32_t>(b.jobs.size());
            c->wdFrame = b.frame;
            b.jobs.push_back(j);
            ++g_wd.st.jobs;
            return true;
        }

        bool HeldOwnShapeOn() { return !(ObjectHold::g_tune.heldOwnShape <= 0.5f); }

        void StandInNear(const Copy& a_c, const float a_R[9], const float a_p[3], float a_io[3]) {
            if (a_c.kind != 2 || a_c.n < 2 || a_c.hand >= 0 || !a_c.sh) return;
            const CopyCaps& ck = *a_c.sh;
            const int       nc = (std::min)(a_c.n, static_cast<int>(kMaxListChildren));
            const float     d[3] = { a_p[0] - a_io[0], a_p[1] - a_io[1], a_p[2] - a_io[2] };
            float           l[3], best = 1e18f, q[3]{};
            bool            any = false;
            MulVecT(a_R, d, l);
            for (int j = 0; j < nc; ++j) {
                float ab[3], al[3], L2 = 0.f, da = 0.f, e2 = 0.f, p[3];
                for (int k = 0; k < 3; ++k) { ab[k] = ck.b[j][k] - ck.a[j][k]; al[k] = l[k] - ck.a[j][k]; L2 += ab[k] * ab[k]; da += al[k] * ab[k]; }
                const float t = L2 > 1e-12f ? std::clamp(da / L2, 0.f, 1.f) : 0.f;
                for (int k = 0; k < 3; ++k) { p[k] = ck.a[j][k] + t * ab[k]; e2 += (l[k] - p[k]) * (l[k] - p[k]); }
                if (!(e2 < best)) continue;
                best = e2;
                std::memcpy(q, p, sizeof q);
                any = true;
            }
            if (!any) return;
            float w[3];
            MulVec(a_R, q, w);
            for (int k = 0; k < 3; ++k) a_io[k] += w[k];
        }
        std::vector<const void*> g_shareNo;
        std::vector<void*>       g_shareBodies;
        bool ShareRefused(const void* a_s) { return std::find(g_shareNo.begin(), g_shareNo.end(), a_s) != g_shareNo.end(); }
        void ShareRefuse(const Rig& a_rig, const void* a_s, const char* a_what, const std::string& a_why) {
            g_shareNo.push_back(a_s);
            logger::warn("HELD OWN SHAPE {:08X} '{}' ({}): the {} at 0x{:X} keeps the BOX of its bounds, as before - {} (said once per shape; heldOwnShape {})", a_rig.actorId,
                         a_rig.actorName, a_rig.rigHost ? "her PCW's stand-in" : "her breast's copy", a_what, reinterpret_cast<std::uintptr_t>(a_s), a_why,
                         ObjectHold::g_tune.heldOwnShape);
        }

        struct ShareAsk { bool share, list, say; };
        inline ShareAsk ShareAskRule(bool a_listed, bool a_gate, int a_proof) {
            if (a_listed) return { false, false, false };
            if (!a_gate) return { false, false, true };
            if (a_proof == 0) return { true, false, false };
            if (a_proof == 2) return { false, true, true };
            return { false, false, true };
        }

        std::vector<std::pair<std::uint32_t, const void*>> g_shareSaid;
        void ShareNotNow(const Rig& a_rig, const void* a_s, const char* a_what, const std::string& a_why) {
            const auto key = std::make_pair(static_cast<std::uint32_t>(a_rig.actorId), a_s);
            if (std::find(g_shareSaid.begin(), g_shareSaid.end(), key) != g_shareSaid.end()) return;
            g_shareSaid.push_back(key);
            logger::info("HELD OWN SHAPE {:08X} '{}' ({}): the {} at 0x{:X} keeps the BOX of its bounds THIS TIME - {} (asked again at its next copy; said once for her and this "
                         "shape; heldOwnShape {})", a_rig.actorId, a_rig.actorName, a_rig.rigHost ? "her PCW's stand-in" : "her breast's copy", a_what,
                         reinterpret_cast<std::uintptr_t>(a_s), a_why, ObjectHold::g_tune.heldOwnShape);
        }

        bool HeldShareAsk(const Rig& a_rig, const void* a_shape, const char* a_what, std::string& a_cls) {
            if (!a_shape) return false;
            const bool  listed = ShareRefused(a_shape);
            bool        gate   = false;
            int         proof  = 1;
            std::string why;
            if (!listed) {
                auto* const her = a_rig.actorId ? RE::TESForm::LookupByID<RE::Actor>(a_rig.actorId) : nullptr;
                auto* const you = RE::PlayerCharacter::GetSingleton();
                gate = her && you && !PpbApi::IsExcludedActor(her) && !PpbApi::IsExcludedActor(you);
                if (gate) proof = RigWorld::HeldShareProof(a_shape, a_cls, why);
                else why = "the adult gate (her or you) did not answer yes";
            }
            const ShareAsk o = ShareAskRule(listed, gate, proof);
            if (o.list) ShareRefuse(a_rig, a_shape, a_what, "its shape is not proven: " + why);
            else if (o.say) ShareNotNow(a_rig, a_shape, a_what, why);
            return o.share;
        }

        bool HeldShareMake(Rig& a_rig, Copy& a_c, const void* a_shape, std::uint32_t a_born, const float a_now[3], const float a_q[4], const ShapeRead& a_sr, const char* a_what,
                           const std::string& a_cls) {
            RoomBodyDesc d;
            d.hkShape    = const_cast<void*>(a_shape);
            d.filterInfo = a_born & ~0x4080u;
            std::memcpy(d.posM, a_now, sizeof(d.posM));
            std::memcpy(d.quat, a_q, sizeof(d.quat));
            d.friction    = 0.5f;
            d.restitution = 0.f;
            d.quality     = kQualityKeyframed;
            RoomBodyMade m;
            void* const  b  = CreateRoomBodyDetached(d, m);
            std::string  no = !b ? std::string(m.refused ? m.refused : "the room's make gave no body") : (m.refused ? std::string(m.refused) : std::string());
            if (b && no.empty()) {
                void* const hb = HkOf(b);
                if (hb) SetFilterWord(hb, a_born);
                if (!hb || static_cast<RE::hkpRigidBody*>(hb)->collidable.broadPhaseHandle.collisionFilterInfo.filter != a_born) no = "its word did not read back";
                else if (!AddBodyToHkpWorld(a_rig.priv, b)) no = "it could not be added to her world";
            }
            if (!no.empty()) {
                if (b) {
                    g_shareBodies.push_back(b);
                    if (!RetireOwnBody(b, nullptr)) ++g_leaked;
                }
                ShareRefuse(a_rig, a_shape, a_what, "its body was refused: " + no);
                return false;
            }
            g_shareBodies.push_back(b);
            a_c.bhk        = b;
            a_c.shareShape = a_shape;
            a_c.shareUser  = m.userAtBirth;
            const float toU = 1.f / kSkyrimToHavok;
            logger::info("HELD OWN SHAPE {:08X} '{}' ({}): your {} now stands ON ITS OWN COLLISION: {} (the game's shape 0x{:X}, shared as the room shares a loose thing's; its "
                         "counts {} / {} before -> {} / {} after) | it replaces the BOX of its bounds {:.2f} x {:.2f} x {:.2f} u | word 0x{:08X}, keyframed, its body 0x{:X} "
                         "(heldOwnShape {})",
                         a_rig.actorId, a_rig.actorName, a_rig.rigHost ? "her PCW's stand-in" : "her breast's copy", a_what, a_cls, reinterpret_cast<std::uintptr_t>(a_shape),
                         m.shapeHavok[0], m.shapeWrap[0], m.shapeHavok[1], m.shapeWrap[1], 2.f * a_sr.h[0] * toU, 2.f * a_sr.h[1] * toU, 2.f * a_sr.h[2] * toU, a_born,
                         reinterpret_cast<std::uintptr_t>(b), ObjectHold::g_tune.heldOwnShape);
            return true;
        }

        std::size_t g_copyNext  = 0;
        int         g_copySmall = 0;
        void SyncCopy(Rig& a_rig, void* a_hk, const char* a_what, float a_dt, float a_inv, RE::FormID a_owner, int a_hand, const CopyFrame& a_cf,
                      const CopyHostPose* a_pose = nullptr, bool a_soft = false) {
            const auto& tv = Tuning::Get();
            Copy* c = nullptr;

            const bool    wd    = a_rig.wdArmed;
            const WdSnap* wdRow = nullptr;
            if (wd) {
                const std::int64_t i = a_rig.wdIdx.Find(a_hk);
                c = i >= 0 ? &a_rig.copies[static_cast<std::size_t>(i)] : nullptr;
            } else if (g_copySmall) {
                Copy* next = nullptr;
                for (std::size_t i = g_copyNext, e = (std::min)(g_copyNext + 4, a_rig.copies.size()); i < e && !next; ++i)
                    if (a_rig.copies[i].src == a_hk) next = &a_rig.copies[i];
                if (g_copySmall == 1) c = next;
                if (!c)
                    for (auto& x : a_rig.copies)
                        if (x.src == a_hk) { c = &x; break; }
                if (g_copySmall == 2) PerfCut::Count(PerfCut::kSmall, 1, next && next != c ? 1 : 0, next ? 1 : 0, 0, 0, 16u);
                if (c) g_copyNext = static_cast<std::size_t>(c - a_rig.copies.data()) + 1;
            } else
            for (auto& x : a_rig.copies)
                if (x.src == a_hk) { c = &x; break; }
            if (c && c->seen) return;
            std::optional<ShapeRead> srOwn;

            const bool lean1 = g_leanShape;
            if (!wd && !lean1) srOwn.emplace();
            float R[9], P[3], v[3], w[3];
            if (wd) {
                if (!(wdRow = WdReadAll(a_hk, a_pose != nullptr))) return;
                if (!a_pose) {
                    std::memcpy(R, wdRow->R, sizeof(R));
                    std::memcpy(P, wdRow->P, sizeof(P));
                    std::memcpy(v, wdRow->v, sizeof(v));
                    std::memcpy(w, wdRow->w, sizeof(w));
                }
            } else
            if (!(lean1 ? ReadShapeLocalFast(a_hk, g_srLean) : ReadShapeLocal(a_hk, *srOwn)) || (!a_pose && (!BodyTransform(a_hk, R, P) || !GetVelocity(a_hk, v, w)))) return;
            const ShapeRead& sr = wd ? wdRow->sr : (lean1 ? g_srLean : *srOwn);
            if (a_pose) {
                std::memcpy(R, a_pose->R, sizeof(R));
                std::memcpy(P, a_pose->P, sizeof(P));
                std::memcpy(v, a_pose->v, sizeof(v));
                std::memcpy(w, a_pose->w, sizeof(w));
            }
            const std::uint32_t word = wd ? wdRow->word : static_cast<RE::hkpRigidBody*>(a_hk)->collidable.broadPhaseHandle.collisionFilterInfo.filter;

            if (a_rig.one || a_rig.oneStrip) {
                ++a_rig.oneSrcWords;
                if (word & kPcwOneMark) {
                    ++a_rig.oneSrcBit7;
                    a_rig.oneSrcBit7What = a_what;
                }
                if (word & 0x2000u) ++a_rig.oneSrcBit13;
            }

            int         kindNow = sr.kind;
            const void* gShape  = nullptr;
            std::string gCls;
            if (sr.kind == 1 && sr.fromBounds && a_owner == 0 && !a_pose && (a_hk == a_cf.heldHk[0] || a_hk == a_cf.heldHk[1]) && HeldOwnShapeOn()) {
                gShape = static_cast<const RE::hkpRigidBody*>(a_hk)->collidable.shape;
                if (c && c->bhk && c->kind == 3 && c->shareShape == gShape) kindNow = 3;
                else if (HeldShareAsk(a_rig, gShape, a_what, gCls)) kindNow = 3;
            }

            if (wd) {
                if (g_cs.t0) {
                    g_cs.readTicks += PpbMcw::Ticks() - g_cs.t0;
                    g_cs.t0 = 0;
                    ++g_cs.synced;
                }
                if (WdDefer(a_rig, c, a_hk, a_what, a_dt, a_inv, a_owner, a_hand, a_cf, a_pose, a_soft, sr, R, P, v, w, word, wdRow->cl, kindNow, gShape)) return;
            }

            float q[4], dq[4], qt[4], Rt[9];
            QuatFromRot(R, q);
            const float rv[3]{ w[0] * a_dt, w[1] * a_dt, w[2] * a_dt };
            QuatFromRotVec(rv, dq);
            QuatMul(dq, q, qt);
            RotFromQuat(qt, Rt);
            float off[3]{}, offT[3]{};
            if (kindNow == 1) { MulVec(R, sr.c, off); MulVec(Rt, sr.c, offT); }

            alignas(16) float cl[4];
            if (wd) std::memcpy(cl, wdRow->cl, sizeof(cl));
            else
            _mm_store_ps(cl, static_cast<RE::hkpRigidBody*>(a_hk)->motion.motionState.sweptTransform.centerOfMassLocal.quad);
            if (g_cs.t0) {
                g_cs.readTicks += PpbMcw::Ticks() - g_cs.t0;
                g_cs.t0 = 0;
                ++g_cs.synced;
            }
            if (a_pose) cl[0] = cl[1] = cl[2] = 0.f;
            float clR[3], clRt[3];
            MulVec(R, cl, clR);
            MulVec(Rt, cl, clRt);
            const float now[3]{ P[0] + off[0] - a_rig.org[0], P[1] + off[1] - a_rig.org[1], P[2] + off[2] - a_rig.org[2] };
            float tgt[3];
            for (int k = 0; k < 3; ++k) {
                tgt[k] = P[k] + v[k] * a_dt + (clR[k] - clRt[k]) + offT[k] - a_rig.org[k];
                if (!std::isfinite(tgt[k])) return;
            }

            const bool held    = a_hk == a_cf.heldHk[0] || a_hk == a_cf.heldHk[1];
            const bool npcBody = a_owner != 0 && !held;

            const bool wantDyn = (a_cf.dyn || (a_rig.rigHost && a_soft)) && npcBody;

            const bool gone    = c && c->bhk && (!HkOf(c->bhk) || static_cast<void*>(static_cast<RE::hkpRigidBody*>(HkOf(c->bhk))->world) != a_rig.priv);
            const bool kindChg = c && c->bhk && (c->kind != kindNow || (kindNow == 2 && c->n != sr.n) || (kindNow == 3 && c->shareShape != gShape));

            const bool authChg = c && c->bhk && c->dyn != wantDyn;
            const bool genChg  = c && c->bhk && wantDyn && c->dyn && c->gen != g_copyGen;
            const bool rebuild = !c || !c->bhk || gone || kindChg || authChg || genChg;
            if (!c) {
                a_rig.copies.emplace_back();
                c = &a_rig.copies.back();
                c->src = a_hk;
                if (wd) a_rig.wdIdx.Put(a_hk, static_cast<std::uint32_t>(a_rig.copies.size() - 1));
            }

            bool placed = false;
            if (rebuild) {
                if (c->bhk) {
                    if (a_rig.rigHost) {
                        if (!RetireOwnBody(c->bhk, a_rig.priv)) ++g_leaked;
                    } else {
                        RemoveBodyFromHkpWorld(c->bhk, a_rig.priv);
                        ++g_leaked;
                    }
                    if (!gone && !kindChg) ++(authChg ? a_rig.copyAuthChanges : a_rig.copyGenRemakes);
                }
                c->bhk = nullptr;

                float srcKg = 0.f, massKg = 1.f, inertia = 0.01f;
                bool  clamped = false;
                if (wantDyn) {
                    float invI[3];
                    if (!ReadBackMass(a_hk, srcKg, invI) || !std::isfinite(srcKg) || !(srcKg > 0.f)) srcKg = 0.f;
                    const float heavy = a_cf.heavyKg > 0.f ? a_cf.heavyKg : 1.f;
                    const float lo    = (std::max)(0.01f, tv.sbCopyMassMin * heavy);
                    const float hi    = (std::max)(lo, tv.sbCopyMassMax * heavy);
                    const float want  = (srcKg > 0.f ? srcKg : kCopyNominalKg) * tv.sbCopyMassScale;
                    massKg  = std::isfinite(want) ? std::clamp(want, lo, hi) : lo;
                    clamped = massKg != want;
                    if (sr.kind == 1) {
                        const float hx2 = sr.h[0] * sr.h[0], hy2 = sr.h[1] * sr.h[1], hz2 = sr.h[2] * sr.h[2];
                        inertia = kCopyInertiaMult * massKg / 3.f * (std::max)({ hy2 + hz2, hx2 + hz2, hx2 + hy2 });
                    } else {
                        float reach = 0.f, rMax = 0.f;
                        for (int i = 0; i < sr.n; ++i) {
                            const float la = std::sqrt(sr.a[i][0] * sr.a[i][0] + sr.a[i][1] * sr.a[i][1] + sr.a[i][2] * sr.a[i][2]);
                            const float lb = std::sqrt(sr.b[i][0] * sr.b[i][0] + sr.b[i][1] * sr.b[i][1] + sr.b[i][2] * sr.b[i][2]);
                            reach = (std::max)(reach, (std::max)(la, lb));
                            rMax  = (std::max)(rMax, sr.r[i]);
                        }
                        const float L = 2.f * reach;
                        inertia = kCopyInertiaMult * massKg * (L * L / 12.f + rMax * rMax / 4.f);
                    }
                    if (!std::isfinite(inertia) || !(inertia > 1e-5f)) inertia = (std::max)(1e-5f, 1e-3f * massKg);
                }
                const std::uint32_t born = OneWord(a_rig, word | (a_cf.gate ? 0x4000u : 0u));
                if (kindNow == 3) {
                    if (!HeldShareMake(a_rig, *c, gShape, born, now, q, sr, a_what, gCls)) { c->kind = 0; c->parked = false; return; }
                } else if (sr.kind == 1) {
                    BoxDesc d;
                    std::memcpy(d.posM, now, sizeof(now));
                    std::memcpy(d.quat, q, sizeof(q));
                    std::memcpy(d.halfM, sr.h, sizeof(sr.h));
                    d.filterInfo = born;
                    if (wantDyn) {
                        d.dynamic            = true;
                        d.massKg             = massKg;
                        d.inertiaIsoKgM2     = inertia;
                        d.maxLinearVelocity  = kCopyMaxLinMS;
                        d.maxAngularVelocity = kCopyMaxAngRS;
                    }
                    c->bhk = CreateBoxBodyInHkpWorld(a_rig.priv, d);
                } else {
                    BodyDesc d;
                    std::memcpy(d.posM, now, sizeof(now));
                    std::memcpy(d.quat, q, sizeof(q));
                    d.customEnds = true;
                    std::memcpy(d.endA, sr.a[0], sizeof(d.endA));
                    std::memcpy(d.endB, sr.b[0], sizeof(d.endB));
                    d.radiusM            = sr.r[0];
                    d.nExtra             = sr.n - 1;
                    d.extraA             = sr.a + 1;
                    d.extraB             = sr.b + 1;
                    d.extraR             = sr.r + 1;
                    d.keyframed          = !wantDyn;
                    d.comAtOrigin        = true;
                    d.inertiaIsoKgM2     = wantDyn ? inertia : 0.01f;
                    d.massKg             = wantDyn ? massKg : 1.f;
                    d.gravityFactor      = 0.f;
                    d.linearDamping      = 0.f;
                    d.angularDamping     = 0.f;
                    d.friction           = 0.5f;
                    d.restitution        = 0.f;
                    d.maxLinearVelocity  = wantDyn ? kCopyMaxLinMS : 200.f;
                    d.maxAngularVelocity = wantDyn ? kCopyMaxAngRS : 500.f;
                    d.filterInfo         = born;
                    c->bhk = CreateCapsuleBodyInHkpWorld(a_rig.priv, d);
                    c->fixedShape = TakeListShapeReport().fellBack > 0;
                }
                if (!c->bhk) { c->kind = 0; c->parked = false; return; }

                if (a_rig.one)
                    if (void* hb = HkOf(c->bhk); hb && static_cast<RE::hkpRigidBody*>(hb)->collidable.broadPhaseHandle.collisionFilterInfo.filter != born) {
                        SetFilterWord(hb, born);
                        RefilterInHkpWorld(a_rig.priv, c->bhk);
                        ++a_rig.oneMarkRewritten;
                    }
                c->kind   = kindNow;
                c->n      = sr.n;
                std::memcpy(c->h, sr.h, sizeof(c->h));
                if (kindNow == 3) std::memcpy(c->bc, sr.c, sizeof(c->bc));
                else c->shareShape = c->shareUser = nullptr;
                CapsFrom(*c, sr);
                SetCopyReach(*c);
                c->word        = word;
                c->applied     = born;
                c->dyn         = wantDyn;
                c->gen         = g_copyGen;
                c->massKg      = wantDyn ? massKg : 0.f;
                c->srcKg       = srcKg;
                c->massClamped = wantDyn && clamped;
                if (c->parked) ++a_rig.copyUnparks;
                c->parked    = false;
                c->gate      = false;
                c->ignoreHer = false;
                c->srcLastOk = false;
                ++a_rig.copyBuilds;
                if (a_cf.gate) ArmGate(a_rig, *c, kGateBorn);

                if (a_rig.rigHost && wantDyn) {
                    ++a_rig.softBorn;
                    void* const hb = HkOf(c->bhk);
                    const int   qb = QualityByte(hb);
                    const int   mb = hb ? static_cast<int>(static_cast<const RE::hkpRigidBody*>(hb)->motion.type.get()) : -1;
                    if (qb >= -1 && qb <= 9) ++a_rig.softQ[qb + 1];
                    else ++a_rig.softQRaw;
                    if (mb >= 0 && mb <= 7) ++a_rig.softMt[mb];
                    else ++a_rig.softMtRaw;
                }
            } else {
                void* hc = HkOf(c->bhk);
                if (kindNow == 3) {
                } else if (sr.kind == 1) {
                    bool diff = false;
                    for (int k = 0; k < 3; ++k) diff |= std::abs(sr.h[k] - c->h[k]) > 0.0005f;
                    if (diff && SetBoxHalfExtents(hc, sr.h)) {
                        std::memcpy(c->h, sr.h, sizeof(c->h));
                        SetCopyReach(*c);
                    }
                } else if (!c->fixedShape) {
                    bool diff = false;
                    if (!c->sh) c->sh = std::make_unique<CopyCaps>();
                    const CopyCaps& ck = *c->sh;
                    for (int i = 0; i < sr.n && !diff; ++i) {
                        diff |= std::abs(sr.r[i] - ck.r[i]) > 0.0002f;
                        for (int k = 0; k < 3; ++k) diff |= std::abs(sr.a[i][k] - ck.a[i][k]) > 0.0002f || std::abs(sr.b[i][k] - ck.b[i][k]) > 0.0002f;
                    }
                    if (diff) {
                        if (RewriteCapsules(hc, sr.n, sr.a, sr.b, sr.r)) {
                            CapsFrom(*c, sr);
                            SetCopyReach(*c);
                        } else c->kind = 0;
                    }
                }

                const bool unpark = c->parked;
                const bool back   = (c->word & 0x4000u) && !(word & 0x4000u);
                c->word = word;
                if (unpark) {
                    c->parked    = false;
                    c->srcLastOk = false;
                    ++a_rig.copyUnparks;
                    SetPose(hc, now, q);
                    ZeroVelocity(hc);
                    placed = true;
                    if (a_cf.gate) ArmGate(a_rig, *c, kGateUnpark);
                } else if (back && a_cf.gate) {
                    ArmGate(a_rig, *c, kGateBack);
                }
            }
            c->seen  = true;
            c->what  = a_what;
            c->owner = a_owner;
            c->hand  = a_hand;

            const bool srcChg = !rebuild && c->posed != (a_pose != nullptr);
            c->posed = a_pose != nullptr;
            if (srcChg) {
                c->srcLastOk = false;
                ++a_rig.copySrcSwitch;
            }
            void* hc = HkOf(c->bhk);

            float moveM = -1.f;
            if (c->srcLastOk) {
                const float xNow[3]{ P[0] - a_rig.org[0], P[1] - a_rig.org[1], P[2] - a_rig.org[2] };
                const float xLast[3]{ c->srcLast[0] - a_rig.org[0], c->srcLast[1] - a_rig.org[1], c->srcLast[2] - a_rig.org[2] };
                moveM = RelMove(a_rig, xLast, xNow);
                if (moveM < 0.f) {
                    const float absM = Dist3(P, c->srcLast);
                    moveM = std::isfinite(absM) ? absM : -1.f;
                }
            }

            if (a_cf.dry && !c->dyn && !a_cf.gate) {
                std::memcpy(c->srcLast, P, sizeof(P));
                c->srcLastOk = true;
                c->ignoreHer = false;
                c->gate      = false;
                ApplyCopyWord(a_rig, *c);
                ++a_rig.dryCopies;
                return;
            }
            float Rc[9], Pc[3];
            const bool  readable = BodyTransform(hc, Rc, Pc);
            const float jumpM    = npcBody ? a_cf.jumpNpcM : a_cf.jumpPlayerM;
            const bool  offFar   = !readable || Dist3(Pc, tgt) > kTeleportM;
            const bool  srcJump  = jumpM > 0.f && moveM >= 0.f && a_cf.rearm < 0 && moveM > jumpM;

            if (a_rig.oneStrip && c->oneFrame != g_frame) {
                c->oneFrame  = g_frame;
                c->onePlaced = false;
                c->oneOffM   = readable ? Dist3(Pc, now) : -1.f;
                std::memcpy(c->onePc, readable ? Pc : now, sizeof(c->onePc));
            }
            if (offFar || srcJump || a_cf.rearm >= 0 || srcChg) {
                SetPose(hc, now, q);
                ZeroVelocity(hc);
                if (offFar || srcJump) {
                    ++a_rig.copyJumps;
                    if (!offFar) ++(npcBody ? a_rig.jumpsNpc : a_rig.jumpsPlayer);
                }
                const bool bornNow = rebuild && !(offFar || srcJump);
                if (a_cf.gate && !bornNow) ArmGate(a_rig, *c, (offFar || srcJump) ? kGateJump : a_cf.rearm);
                std::memcpy(Pc, now, sizeof(Pc));
                RotFromQuat(q, Rc);
                placed = true;
            }
            std::memcpy(c->srcLast, P, sizeof(P));
            c->srcLastOk = true;

            const bool ign = a_cf.gate && a_hand >= 0 && a_hand < 2 && a_cf.heldHer[a_hand];
            if (c->ignoreHer && !ign && a_cf.gate) ArmGate(a_rig, *c, kGateHeldHer);
            c->ignoreHer = ign;
            float vCmd[3]{};
            if (!c->dyn) {

                if (a_rig.rigHost) {
                    c->devMax = (std::max)(c->devMax, Dist3(Pc, now));

                    if (srcJump) ++c->jumpTestN;
                    else if (offFar) ++c->jumpFarN;
                    if (moveM >= 0.f && a_cf.rearm < 0) c->moveMax90M = (std::max)(c->moveMax90M, moveM / (std::max)(1.f, a_dt * 90.f));
                }

                if (!(a_cf.placeAtRest && placed)) {
                    KeyframeTo(hc, tgt, qt, a_inv);
                    for (int k = 0; k < 3; ++k) vCmd[k] = (tgt[k] - Pc[k]) * a_inv;
                }
            } else {

                const float g       = std::clamp(tv.sbCopyWeld, 0.05f, 1.f);
                const float vMax    = (std::max)(0.5f, tv.sbCopyVelMax);
                const float corrCap = (std::min)((std::max)(0.f, tv.sbCopyVelAdd), vMax);
                float vHer[3]{};
                if (const int ai = NearestAnchor(a_rig, now); ai >= 0 && std::isfinite(a_rig.ancV[ai][0]) && std::isfinite(a_rig.ancV[ai][1]) &&
                                                              std::isfinite(a_rig.ancV[ai][2]))
                    std::memcpy(vHer, a_rig.ancV[ai], sizeof(vHer));
                float nv[3], nw[3], cv[3], cw[3], c2 = 0.f, e2 = 0.f, r2 = 0.f, cw2 = 0.f, w2 = 0.f;
                bool  capped = false;
                for (int k = 0; k < 3; ++k) {
                    const float e = now[k] - Pc[k];
                    cv[k] = g * e * a_inv;
                    c2 += cv[k] * cv[k];
                    e2 += e * e;
                }
                if (!(c2 <= corrCap * corrCap)) {
                    const float sc = corrCap / std::sqrt(c2);
                    for (float& x : cv) x *= sc;
                    capped = true;
                }
                for (int k = 0; k < 3; ++k) {
                    nv[k] = (tgt[k] - now[k]) * a_inv + cv[k];
                    const float d = nv[k] - vHer[k];
                    r2 += d * d;
                }
                if (!(r2 <= vMax * vMax)) {
                    const float sc = vMax / std::sqrt(r2);
                    for (int k = 0; k < 3; ++k) nv[k] = vHer[k] + (nv[k] - vHer[k]) * sc;
                    capped = true;
                }
                if (capped) ++a_rig.copyCapped;
                float Qc[4], eq[4], ea[3];
                QuatFromRot(Rc, Qc);
                const float QcInv[4] = { -Qc[0], -Qc[1], -Qc[2], Qc[3] };
                QuatMul(q, QcInv, eq);
                QuatRotVec(eq, ea);
                const float arm     = (std::isfinite(c->reach) && c->reach > kCopyArmMinM) ? c->reach : kCopyArmMinM;
                const float corrCapW = corrCap / arm;
                for (int k = 0; k < 3; ++k) {
                    cw[k] = g * ea[k] * a_inv;
                    cw2 += cw[k] * cw[k];
                }
                if (!(cw2 <= corrCapW * corrCapW)) {
                    const float sc = corrCapW / std::sqrt(cw2);
                    for (float& x : cw) x *= sc;
                    ++a_rig.copyCappedTurn;
                }
                for (int k = 0; k < 3; ++k) {
                    nw[k] = w[k] + cw[k];
                    w2 += nw[k] * nw[k];
                }
                const float wCap = 0.95f * kCopyMaxAngRS;
                if (w2 > wCap * wCap) {
                    const float sc = wCap / std::sqrt(w2);
                    for (float& x : nw) x *= sc;
                }
                bool fin = true;
                for (int k = 0; k < 3; ++k) fin = fin && std::isfinite(nv[k]) && std::isfinite(nw[k]);
                if (fin) {
                    SetVelocity(hc, nv, nw);
                    std::memcpy(vCmd, nv, sizeof(vCmd));
                    c->devMax = (std::max)(c->devMax, std::sqrt(e2));
                } else {
                    SetPose(hc, now, q);
                    ZeroVelocity(hc);
                    ++a_rig.copyNan;
                    if (a_cf.gate) ArmGate(a_rig, *c, kGateJump);
                    std::memcpy(Pc, now, sizeof(Pc));
                    RotFromQuat(q, Rc);
                }

                if (a_rig.rigHost) a_rig.softOffMaxM = (std::max)(a_rig.softOffMaxM, std::sqrt(e2));
            }

            if (a_rig.oneStrip) {
                c->onePlaced  = c->onePlaced || placed;
                c->oneGivenMS = std::sqrt(vCmd[0] * vCmd[0] + vCmd[1] * vCmd[1] + vCmd[2] * vCmd[2]);
                std::memcpy(c->oneP, P, sizeof(c->oneP));
            }

            if (!a_cf.gate) c->gate = false;
            if (c->gate) {
                if (!a_rig.segsOk) BuildShellSegs(a_rig);
                std::uint32_t meets[2];
                CopyMeets(a_rig, *c, meets);
                const float margin    = kCopyClearU * kSkyrimToHavok;
                const bool  shallowOn = a_cf.shallowM >= 0.f;
                const float floorM    = shallowOn ? (std::min)(margin, -a_cf.shallowM) : margin;
                float s = CopyClearance(a_rig, *c, meets, Rc, Pc, floorM);
                if (s >= floorM) s = (std::min)(s, CopyClearance(a_rig, *c, meets, Rt, tgt, floorM));
                const bool clear   = s >= margin;
                const bool shallow = shallowOn && s >= -a_cf.shallowM;
                const bool still   = moveM >= 0.f && moveM <= a_cf.slowMS * a_dt;
                const bool notDeep = c->gateSOk && s >= c->gateS;
                if (clear || (shallow && still && notDeep)) {
                    c->gate = false;
                    ++a_rig.gateCleared;
                    if (!clear) ++a_rig.gateClearedShallow;
                    a_rig.gateFramesSum += c->gateFrames;
                    a_rig.gateFramesMax = (std::max)(a_rig.gateFramesMax, c->gateFrames);
                    c->gateHold = 0;
                } else {
                    ++c->gateFrames;
                    c->gateHold = !shallow ? 'd' : (!c->gateSOk ? 'f' : (!still ? 'm' : 'g'));
                }
                c->gateS   = s;
                c->gateSOk = true;
            }
            ApplyCopyWord(a_rig, *c);

            if (!(a_rig.rigHost && g_copySmall == 1) && !(c->applied & 0x4000u) && a_rig.nAnc > 0) {
                float best = 1e9f, rel = 0.f;
                for (int s = 0; s < a_rig.nAnc && s < 2; ++s) {
                    const float d = Dist3(Pc, a_rig.ancP[s]);
                    if (d < best) {
                        best = d;
                        float r2 = 0.f;
                        for (int k = 0; k < 3; ++k) {
                            const float x = vCmd[k] - a_rig.ancV[s][k];
                            r2 += x * x;
                        }
                        rel = std::sqrt(r2);
                    }
                }
                if (std::isfinite(rel) && best < kCopyNearM + rel * a_dt) a_rig.copyVmax = (std::max)(a_rig.copyVmax, rel);
            }
        }

        bool HeldIsActor(Higgs::IHiggsInterface001* a_h, bool a_left, void* a_hk) {
            if (!IsLikelyPointer(a_hk)) return true;
            const std::uint32_t layer = static_cast<RE::hkpRigidBody*>(a_hk)->collidable.broadPhaseHandle.collisionFilterInfo.filter & 0x7Fu;
            if (layer == 8 || layer == 32 || layer == 33) return true;
            auto* ref = a_h->GetGrabbedObject(a_left);
            return ref && ref->As<RE::Actor>() != nullptr;
        }

        void UpdateCopies(Rig& a_rig, RE::Actor* a_actor, float a_dt, float a_inv) {
            const auto& tv = Tuning::Get();
            for (auto& c : a_rig.copies) c.seen = false;
            g_copyNext  = 0;
            g_copySmall = PerfCut::Mode(ObjectHold::g_tune.perfSmall);

            if (a_rig.wdArmed) {
                a_rig.wdIdx.Begin();
                for (std::size_t i = 0; i < a_rig.copies.size(); ++i) a_rig.wdIdx.Put(a_rig.copies[i].src, static_cast<std::uint32_t>(i));
            }
            a_rig.npcOffered = a_rig.npcRefGeneric = a_rig.npcRefCombat = 0;
            a_rig.npcGateOn = tv.sbOtherArmsGate >= 0.5f;
            a_rig.npcSelfOk = false;

            a_rig.segsOk   = false;
            a_rig.copyVmax = 0.f;
            {

                const float mk[3]{ tv.sbCopyMassScale, tv.sbCopyMassMin, tv.sbCopyMassMax };
                if (std::memcmp(mk, g_copyMassKnobs, sizeof(mk)) != 0) {
                    if (g_copyMassKnobsSet) ++g_copyGen;
                    std::memcpy(g_copyMassKnobs, mk, sizeof(mk));
                    g_copyMassKnobsSet = true;
                }
            }
            CopyFrame cf;

            cf.gate = !a_rig.rigHost && tv.sbCopyGate >= 0.5f;
            cf.dyn  = !a_rig.rigHost && tv.sbCopyDynamic >= 0.5f;
            cf.dry  = a_rig.dryUpdate;
            if (cf.gate || a_rig.rigHost) {
                const float frames = (std::max)(1.f, a_dt * 90.f);
                cf.jumpNpcM        = tv.sbCopyJumpU * kSkyrimToHavok * frames;
                cf.jumpPlayerM     = tv.sbCopyJumpPlayerU * kSkyrimToHavok * frames;

                if (a_rig.rigHost) {
                    const float ju = ObjectHold::RigWorldJumpU(), jp = ObjectHold::RigWorldJumpPlayerU();
                    if (ju >= 0.f) cf.jumpNpcM    = ju * kSkyrimToHavok * frames;
                    if (jp >= 0.f) cf.jumpPlayerM = jp * kSkyrimToHavok * frames;
                    cf.placeAtRest = ObjectHold::RigWorldPlaceAtRestOn();
                }

                const float slowU    = tv.sbCopyGateSlowU, shallowU = tv.sbCopyGateShallowU;
                if (cf.gate && std::isfinite(slowU) && slowU > 0.f && std::isfinite(shallowU) && shallowU >= 0.f) {
                    cf.shallowM = shallowU * kSkyrimToHavok;
                    cf.slowMS   = slowU * kSkyrimToHavok;
                }
            }

            if (a_rig.copyLastFrame != 0 && g_frame > a_rig.copyLastFrame + 1 && a_rig.copyRearm < 0) a_rig.copyRearm = kGateGap;
            a_rig.copyLastFrame = g_frame;

            cf.rearm            = (cf.gate || a_rig.rigHost) ? a_rig.copyRearm : -1;
            a_rig.copyRearm     = -1;
            for (const auto& sd : a_rig.sides)
                for (int i = 0; i < kBodies; ++i)
                    if (sd.present[i]) cf.heavyKg = (std::max)(cf.heavyKg, sd.s1f ? sd.mass[i] * sd.s1fHeavyF : sd.mass[i]);
            for (const auto& sd : a_rig.sides)
                if (sd.topoB)
                    for (int i = kCore + 1; i < kAllBodies; ++i)
                        if (sd.present[i]) cf.heavyKg = (std::max)(cf.heavyKg, sd.s1f ? sd.mass[i] * sd.s1fHeavyF : sd.mass[i]);

            auto*               higgs  = Interop::GetHiggs();
            const std::uint16_t herGrp = a_rig.slot >= 0 ? g_slotOwner[a_rig.slot].load(std::memory_order_relaxed) : 0;
            for (int s = 0; s < 2; ++s) {
                const bool left = s == 1;
                void* held = higgs ? HkOf(higgs->GetGrabbedRigidBody(left)) : nullptr;
                cf.heldHk[s] = held;
                bool her = false;
                if (held) {
                    auto* ref = higgs->GetGrabbedObject(left);
                    her = a_actor && ref == static_cast<RE::TESObjectREFR*>(a_actor);
                    if (!her) {
                        const std::uint32_t hw    = static_cast<RE::hkpRigidBody*>(held)->collidable.broadPhaseHandle.collisionFilterInfo.filter;
                        const std::uint32_t layer = hw & 0x7Fu;
                        her = herGrp != 0 && (layer == 8 || layer == 32 || layer == 33) && static_cast<std::uint16_t>(hw >> 16) == herGrp;
                    }
                }
                if (her) ++a_rig.heldHerFrames[s];
                cf.heldHer[s] = her;
            }

            const bool host = a_rig.rigHost;
            if (host || tv.sbPrivCopies >= 0.5f) {
                void* gw = GetHkpWorld(a_rig.world.get());

                const auto& bn = (host ? a_rig.centre.get() : static_cast<RE::NiAVObject*>(a_rig.sides[0].node.get()))->world.translate;
                const float her[3]{ bn.x * kSkyrimToHavok, bn.y * kSkyrimToHavok, bn.z * kSkyrimToHavok };

                auto offer = [&](void* a_hk, const char* a_what, RE::FormID a_owner, int a_hand, const CopyHostPose* a_pose = nullptr, bool a_soft = false) {
                    const CopySplitScope mcwSplit(host, a_hk);
                    if (!IsLikelyPointer(a_hk) || (!a_pose && static_cast<void*>(static_cast<RE::hkpRigidBody*>(a_hk)->world) != gw)) return;
                    float R[9], P[3];
                    if (a_pose ? !(Dist3(a_pose->P, her) <= kCopyRangeM)
                               : (!(a_rig.wdArmed ? WdPose(a_hk, R, P) : BodyTransform(a_hk, R, P)) || Dist3(P, her) > kCopyRangeM)) return;
                    SyncCopy(a_rig, a_hk, a_what, a_dt, a_inv, a_owner, a_hand, cf, a_pose, a_soft);
                };
                const bool playerSet = !host || ObjectHold::RigWorldPlayerSetOn();
                if (higgs && playerSet)
                    for (int s = 0; s < 2; ++s) {
                        const bool left = s == 1;
                        if (HandBox::HandUntrusted(s)) {
                            HandBox::NoteAwayDrop(s, 4);
                            continue;
                        }
                        offer(HkOf(higgs->GetHandRigidBody(left)), "HIGGS hand", 0, s);

                        offer(HkOf(higgs->GetWeaponRigidBody(left)), "HIGGS weapon", 0, -1);
                        void* held = cf.heldHk[s];
                        if (held && !HeldIsActor(higgs, left, held)) offer(held, "held object", 0, -1);
                        else if (held && cf.dyn && tv.sbShellOtherArms >= 0.5f) {

                            auto*               ref   = higgs->GetGrabbedObject(left);
                            const std::uint32_t hw    = static_cast<RE::hkpRigidBody*>(held)->collidable.broadPhaseHandle.collisionFilterInfo.filter;
                            const std::uint32_t layer = hw & 0x7Fu;
                            auto* const         limbOf = ref ? ref->As<RE::Actor>() : nullptr;
                            if (ref && ref != static_cast<RE::TESObjectREFR*>(a_actor) && (layer == 8 || layer == 32 || layer == 33) &&
                                limbOf && !PpbApi::IsExcludedActor(limbOf) && !PpbApi::IsChildActor(limbOf) &&
                                static_cast<std::uint16_t>(hw >> 16) != herGrp && IsOtherForearmOrHand((hw >> 8) & 0x1Fu))
                                offer(held, "held NPC limb", ref->GetFormID(), -1);
                        }
                    }
                void* boxes[16]{};

                const int nb = playerSet ? HandBox::PlayerBoxBodies(boxes, 16, a_actor) : 0;
                for (int i = 0; i < nb; ++i) {
                    void* hk = HkOf(boxes[i]);
                    offer(hk, "PPB box", 0, HandBox::HandOfBody(hk));
                }

                if (a_actor && (!host || (ObjectHold::RigWorldArmsOn() && !a_rig.extraArms))) {
                    for (int slot = 0; slot < 2; ++slot)
                        for (int s = 0; s < 2; ++s) offer(GrabDiag::SlotBodyRaw(a_actor, slot, s == 1), "her arm", a_rig.actorId, -1);

                    if (host || tv.sbShellOwnUpperArms >= 0.5f)
                        for (int s = 0; s < 2; ++s) offer(GrabDiag::SlotBodyRaw(a_actor, 2, s == 1), "her upper arm", a_rig.actorId, -1);
                }

                if (!host && g_nearValid && tv.sbShellOtherArms >= 0.5f) {
                    const bool gate       = a_rig.npcGateOn;
                    const bool selfGen    = gate && !(a_actor && NonGeneric(a_actor));
                    const bool selfCombat = gate && a_actor && a_actor->IsInCombat();
                    a_rig.npcSelfOk = !selfGen && !selfCombat;
                    const float reachU = (kCopyRangeM + kNpcArmReachM) / kSkyrimToHavok;
                    for (const auto& na : g_near) {
                        if (na.id == a_rig.actorId || !na.actor) continue;
                        const float d[3]{ na.pos[0] - bn.x, na.pos[1] - bn.y, na.pos[2] - bn.z };
                        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > reachU * reachU) continue;
                        const bool generic = gate && (selfGen || !na.nonGeneric);
                        const bool combat  = gate && !generic && (selfCombat || na.combat);
                        if (generic) { ++a_rig.npcRefGeneric; continue; }
                        if (combat) { ++a_rig.npcRefCombat; continue; }
                        ++a_rig.npcOffered;
                        for (int slot = 0; slot < 2; ++slot)
                            for (int s = 0; s < 2; ++s) offer(GrabDiag::SlotBodyRaw(na.actor.get(), slot, s == 1), "NPC arm", na.id, -1);
                    }
                }

                if (host && a_rig.extra)
                    for (int i = 0; i < a_rig.nExtra; ++i) offer(a_rig.extra[i].hk, a_rig.extra[i].what, a_rig.actorId, -1, a_rig.extra[i].pose, a_rig.extra[i].soft);
            }

            for (auto it = a_rig.copies.begin(); it != a_rig.copies.end();) {
                if (it->seen) { ++it; continue; }
                if (!it->bhk) { it = a_rig.copies.erase(it); continue; }
                if (!it->parked) {
                    it->parked = true;
                    ApplyCopyWord(a_rig, *it);
                    ZeroVelocity(HkOf(it->bhk));
                    ++a_rig.copyParks;
                }
                ++it;
            }

            if (g_nearValid)
                for (auto it = a_rig.copies.begin(); it != a_rig.copies.end();) {
                    if (!it->parked || it->owner == 0 || it->owner == a_rig.actorId || g_highIds.count(it->owner)) { ++it; continue; }
                    if (it->bhk) {
                        if (a_rig.rigHost) {
                            if (!RetireOwnBody(it->bhk, a_rig.priv)) ++g_leaked;
                        } else {
                            RemoveBodyFromHkpWorld(it->bhk, a_rig.priv);
                            ++g_leaked;
                        }
                    }
                    ++a_rig.copyGone;
                    it = a_rig.copies.erase(it);
                }
        }

        void DriveTestRig(Rig& a_rig, float a_inv) {
            float HR[9], HP[3], Hq[4];
            if (!a_rig.trHead || !TrHeadPose(a_rig, HR, HP, Hq)) return;

            float wa[6][3]{}, wb[6][3]{}, wr[6]{};
            int nw = 0;
            for (auto& sd : a_rig.sides) {
                float R[9], P[3];
                if (!sd.pwc || !BodyTransform(HkOf(sd.pwc), R, P)) continue;
                for (int q = 0; q < sd.pwcN && nw < 6; ++q, ++nw) {
                    float oa[3], ob[3];
                    MulVec(R, sd.pwcA[q], oa);
                    MulVec(R, sd.pwcB[q], ob);
                    for (int k = 0; k < 3; ++k) { wa[nw][k] = P[k] + oa[k]; wb[nw][k] = P[k] + ob[k]; }
                    wr[nw] = sd.pwcR[q];
                }
            }
            float AR[9], AP[3];
            const bool headOk = BodyTransform(HkOf(a_rig.trHead), AR, AP);
            const float rest = 0.5f * a_rig.trLinkM;
            float pen = 0.f, stretch = 0.f;
            size_t first = 0;
            for (int k = 0; k < kTrStrands && headOk; first += static_cast<size_t>(a_rig.trCount[static_cast<size_t>(k)]), ++k) {
                float prevEnd[3];
                MulVec(AR, a_rig.trRoot[static_cast<size_t>(k)].data(), prevEnd);
                for (int c = 0; c < 3; ++c) prevEnd[c] += AP[c];
                for (int j = 0; j < a_rig.trCount[static_cast<size_t>(k)]; ++j) {
                    const size_t i = first + static_cast<size_t>(j);
                    if (i >= a_rig.trBodies.size()) break;
                    float R[9], P[3];
                    if (!BodyTransform(HkOf(a_rig.trBodies[i]), R, P)) break;
                    const float lm[3]{ rest, 0.f, 0.f }, le[3]{ a_rig.trLinkM, 0.f, 0.f };
                    float m[3], e[3];
                    MulVec(R, lm, m);
                    MulVec(R, le, e);
                    for (int c = 0; c < 3; ++c) { m[c] += P[c]; e[c] += P[c]; }
                    stretch = (std::max)(stretch, std::abs(Dist3(prevEnd, m) - rest));
                    for (int q = 0; q < nw; ++q) pen = (std::max)(pen, wr[q] + a_rig.trRadM - SegDistM(m, wa[q], wb[q]));
                    std::memcpy(prevEnd, e, sizeof(e));
                }
            }
            a_rig.trPenMax     = (std::max)(a_rig.trPenMax, pen * kHavokToSkyrim);
            a_rig.trStretchMax = (std::max)(a_rig.trStretchMax, stretch * kHavokToSkyrim);
            KeyframeTo(HkOf(a_rig.trHead), HP, Hq, a_inv);
        }

        void BuildTestRig(Rig& a_rig, RE::NiAVObject* a_root) {
            a_rig.trLog.clear();
            a_rig.trJoints = 0;
            a_rig.trCount.fill(0);
            if (!a_rig.priv) return;
            bool pwcAll = !a_rig.sides.empty();
            for (const auto& sd : a_rig.sides) pwcAll &= sd.pwc != nullptr;
            if (!pwcAll) { a_rig.trLog = "NOT built - a private World Collider could not be made"; return; }
            auto* head = a_root ? a_root->GetObjectByName(RE::BSFixedString("NPC Head [Head]")) : nullptr;
            if (!head) { a_rig.trLog = "NOT built - she has no 'NPC Head [Head]' node"; return; }
            a_rig.trNode.reset(head);
            float HR[9], HP[3], Hq[4];
            if (!TrHeadPose(a_rig, HR, HP, Hq)) { a_rig.trLog = "NOT built - her head pose is not a number"; return; }

            float mid[3]{}, across[3]{};
            for (const auto& sd : a_rig.sides) {
                const float sgn = sd.def->side == 'R' ? 1.f : -1.f;
                mid[0] += sd.node->world.translate.x / static_cast<float>(a_rig.sides.size());
                mid[1] += sd.node->world.translate.y / static_cast<float>(a_rig.sides.size());
                mid[2] += sd.node->world.translate.z / static_cast<float>(a_rig.sides.size());
                across[0] += sgn * sd.node->world.translate.x;
                across[1] += sgn * sd.node->world.translate.y;
            }
            const float H[3]{ head->world.translate.x, head->world.translate.y, head->world.translate.z };
            float F[3]{ mid[0] - H[0], mid[1] - H[1], 0.f };
            float fl = std::sqrt(F[0] * F[0] + F[1] * F[1]);
            if (fl < 1.f) { a_rig.trLog = "NOT built - her breasts are not in front of her head"; return; }
            F[0] /= fl; F[1] /= fl;
            const float width = std::clamp(std::sqrt(across[0] * across[0] + across[1] * across[1]) + 8.f, 8.f, 40.f);
            const float S[3]{ -F[1], F[0], 0.f };
            const float drop  = H[2] - mid[2];
            const float linkU = std::clamp(drop * 1.6f / static_cast<float>(kTrLinks), 2.f, 12.f);
            a_rig.trLinkM = linkU * kSkyrimToHavok;
            a_rig.trRadM  = 0.6f * kSkyrimToHavok;

            const float m[9]{ F[0], -F[1], 0.f, F[1], F[0], 0.f, 0.f, 0.f, 1.f };
            float qF[4];
            QuatFromRot(m, qF);
            const int slot = a_rig.slot;
            BodyDesc hd;
            std::memcpy(hd.posM, HP, sizeof(HP));
            std::memcpy(hd.quat, Hq, sizeof(Hq));
            hd.lengthM    = 0.05f * kSkyrimToHavok;
            hd.radiusM    = 0.5f * kSkyrimToHavok;
            hd.massKg     = 1.f;
            hd.keyframed  = true;
            hd.filterInfo = TrHeadWord(slot);
            a_rig.trHead  = CreateCapsuleBodyInHkpWorld(a_rig.priv, hd);
            if (!a_rig.trHead) { a_rig.trLog = "NOT built - the head anchor could not be made"; return; }
            const float HqInv[4]{ -Hq[0], -Hq[1], -Hq[2], Hq[3] };
            const float rest = 0.5f * a_rig.trLinkM;
            int fails = 0;
            for (int k = 0; k < kTrStrands; ++k) {
                const float t = -0.5f * width + width * static_cast<float>(k) / static_cast<float>(kTrStrands - 1);
                const float rootU[3]{ H[0] + S[0] * t, H[1] + S[1] * t, H[2] - 3.f };
                const float rootM[3]{ rootU[0] * kSkyrimToHavok - a_rig.org[0], rootU[1] * kSkyrimToHavok - a_rig.org[1],
                                      rootU[2] * kSkyrimToHavok - a_rig.org[2] };
                const float dr[3]{ rootM[0] - HP[0], rootM[1] - HP[1], rootM[2] - HP[2] };
                MulVecT(HR, dr, a_rig.trRoot[static_cast<size_t>(k)].data());
                void* prev = a_rig.trHead;
                float prevPivot[3];
                std::memcpy(prevPivot, a_rig.trRoot[static_cast<size_t>(k)].data(), sizeof(prevPivot));
                for (int j = 0; j < kTrLinks; ++j) {
                    BodyDesc d;
                    for (int c = 0; c < 3; ++c) d.posM[c] = rootM[c] + F[c] * a_rig.trLinkM * static_cast<float>(j);
                    std::memcpy(d.quat, qF, sizeof(qF));
                    d.customEnds         = true;
                    d.endB[0]            = a_rig.trLinkM;
                    d.lengthM            = a_rig.trLinkM;
                    d.radiusM            = a_rig.trRadM;
                    d.massKg             = 0.02f;
                    d.linearDamping      = 0.1f;
                    d.angularDamping     = 0.3f;
                    d.gravityFactor      = 1.f;
                    d.friction           = 0.3f;
                    d.restitution        = 0.f;
                    d.maxLinearVelocity  = 30.f;
                    d.maxAngularVelocity = 60.f;
                    d.filterInfo         = TrHairWord(slot);
                    void* b = CreateCapsuleBodyInHkpWorld(a_rig.priv, d);
                    if (!b) { ++fails; break; }
                    const float pivB[3]{ rest, 0.f, 0.f };
                    std::string why;
                    void* jw = MakeDistanceLink(HkOf(prev), HkOf(b), prevPivot, pivB, rest, 0u, &why, 1.f);
                    if (!jw || !AddJointToHkpWorld(a_rig.priv, jw, prev, b)) {

                        RemoveBodyFromHkpWorld(b, a_rig.priv);
                        ++fails;
                        break;
                    }
                    ++a_rig.trJoints;
                    a_rig.trBodies.push_back(b);
                    std::array<float, 7> rel{};
                    const float dp[3]{ d.posM[0] - HP[0], d.posM[1] - HP[1], d.posM[2] - HP[2] };
                    MulVecT(HR, dp, rel.data());
                    QuatMul(HqInv, qF, rel.data() + 3);
                    a_rig.trRel.push_back(rel);
                    ++a_rig.trCount[static_cast<size_t>(k)];
                    prev = b;
                    prevPivot[0] = a_rig.trLinkM; prevPivot[1] = prevPivot[2] = 0.f;
                }
            }
            int whole = 0;
            for (int x : a_rig.trCount) whole += x == kTrLinks ? 1 : 0;
            a_rig.trLog = fmt::format("{} strands x {} capsules ({} made + linked, {} links, {} of {} strands whole, {} failed - a strand stops at its first "
                                      "failure), link {:.1f} u, r {:.1f} u, roots across {:.1f} u at her head, born pointing to her front and swinging down "
                                      "onto her PRIVATE World Colliders | labelled Havok hair row 7 (group 0x{:04X}) | the hand copies {} it (sbTestRigHands)",
                                      kTrStrands, kTrLinks, a_rig.trBodies.size(), a_rig.trJoints, whole, kTrStrands, fails, linkU, 0.6f, width,
                                      kTrGroupBase + static_cast<std::uint32_t>(slot) * 8u + 7u,
                                      g_testRigHands.load(std::memory_order_relaxed) ? "PUSH" : "pass through");
        }

        bool BorrowPcw(Rig& a_rig) {
            if (!RigWorld::PcwOn()) return false;
            void*       world = nullptr;
            float       org[3]{};
            std::string why;
            if (!RigWorld::HoldForBreast(a_rig.actorId, &world, org, &why) || !world) {
                a_rig.pcwWhy = why.empty() ? std::string("the host handed out no world") : why;
                return false;
            }
            a_rig.priv = world;
            a_rig.pcw  = true;
            a_rig.one  = RigWorld::PcwLevel() == 2;
            if (a_rig.one) a_rig.oneCensusDue = true;
            std::memcpy(a_rig.org, org, sizeof(a_rig.org));

            if (a_rig.one && Tuning::Get().sbTestRig >= 0.5f) {
                static bool s_said = false;
                if (!s_said) {
                    s_said = true;
                    logger::warn("HSB: sbTestRig {:g} with pcwOne 2 - the breast's test rig is not supported in a one-world (its private "
                                 "World Collider would be a second breast stand-in for her rigs, and it cannot leave and return): set "
                                 "sbTestRig 0", Tuning::Get().sbTestRig);
                }
            }
            return true;
        }

        float SlipSizeF(float a_S) {
            const float e = ObjectHold::SbSlipSize();
            if (!(e > 0.f) || !std::isfinite(a_S) || a_S < 0.5f) return 1.f;
            const float f = std::pow(std::clamp(a_S / ObjectHold::SbHoldRefU(), 0.5f, 1.f), e);
            return (std::isfinite(f) && f > 0.f && f < 1.f) ? f : 1.f;
        }

        void S1fPlan(Rig& a_rig, const std::array<Placement, 2>& a_place, const BreastFit::TopoFit* a_topoF, float a_sm) {
            const auto& tv = Tuning::Get();
            std::string why;
            const bool  tieEng   = Engine::S1fTieEngineCheck(&why);
            const std::string tieWhy = why;
            const bool  slideEng = Engine::S1fSlideEngineCheck(&why);
            const std::string slideWhy = why;
            const float share = ObjectHold::SbMassShare();
            MassModel::LeashKeys lk;
            lk.outS = ObjectHold::SbLeashS(0); lk.inS = ObjectHold::SbLeashS(1); lk.tanS = ObjectHold::SbLeashS(2); lk.nipInS = ObjectHold::SbLeashS(3);
            MassModel::BoxKeys bk;
            bk.sideS = ObjectHold::SbBoxS(0); bk.upS = ObjectHold::SbBoxS(1); bk.downS = ObjectHold::SbBoxS(2); bk.outS = ObjectHold::SbBoxS(3);
            bk.inS = ObjectHold::SbBoxS(4); bk.light = ObjectHold::SbBoxLight(); bk.clothing = ObjectHold::SbBoxClothing();
            for (std::size_t s = 0; s < a_rig.sides.size() && s < 2; ++s) {
                auto& sd = a_rig.sides[s];
                sd.s1f = false;
                sd.s1fWhy.clear();
                const auto ref = g_s1fRefused.find(S1fKey(a_rig.actorId, s));
                bool legacy = tv.sbRingJoints >= 0.5f || tv.sbStarJoints >= 0.5f || tv.sbNipplePinned >= 0.5f;
                for (int i = kStrutBase; !sd.topoB && i < kAllBodies; ++i) legacy = legacy || sd.present[i];
                bool layHole = sd.topoB && !a_topoF;
                for (int i = 0; sd.topoB && i < kAllBodies; ++i) layHole = layHole || (i != kCore && (!sd.topo.shell(i) || !sd.present[i]));
                for (const auto& x : sd.extras) legacy = legacy || x.type < 5;
                if (!a_rig.pcw || !a_rig.priv) sd.s1fWhy = "she is not in HER PCW (S1F's listener, caps and copies live only there)";
                else if (!sd.present[kCore]) sd.s1fWhy = "no mass body: her core ball list was not built (" + sd.ballWhy + ")";
                else if (!(sd.breastMass > 0.f)) sd.s1fWhy = "sbBreastMass 0 (the XML's masses): S1F needs her breast's mass";
                else if (legacy) sd.s1fWhy = "a legacy joint knob is on (sbRingJoints / sbStarJoints / sbNipplePinned / sbStrutStage): S1F builds only the ring + star links";
                else if (layHole) sd.s1fWhy = "a layout-B piece is missing: never a half model";
                else if (!(ObjectHold::SbTieStrength() > 0.f) || !(ObjectHold::SbTieNipple() > 0.f)) sd.s1fWhy = "sbTieStrength / sbTieNipple is 0: S1F needs its skin tie";
                else if (!tieEng) sd.s1fWhy = "the tie's engine check failed: " + tieWhy;
                else if (!slideEng) sd.s1fWhy = "the slide joint's engine check failed: " + slideWhy;
                else if (ref != g_s1fRefused.end()) sd.s1fWhy = "her S1F build failed earlier this session (" + ref->second + ") - TODAY's breast until a REBUILD key / the master's flip / a game load";
                else if (!(std::isfinite(sd.holdS) && sd.holdS >= 0.5f)) sd.s1fWhy = fmt::format("her depth S reads {:.2f} u", sd.holdS);
                if (!sd.s1fWhy.empty()) continue;

                bool ok = true;
                const V3& org = sd.centre[kCore];
                for (int i = 0; i < S1fN(sd) && ok; ++i) {
                    if (i == kCore) continue;
                    for (int k = 0; k < 3; ++k) sd.s1fDl[i][k] = sd.centre[i][k] - org[k];
                    V3 n = i == 0 ? sd.outA : sd.topoB ? a_topoF[s].normal[i] : a_place[s].normal[i];
                    float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                    if (!(l > 1e-6f) || !std::isfinite(l)) { n = sd.outA; l = 1.f; }
                    for (float& x : n) x /= l;
                    if (n[0] * sd.s1fDl[i][0] + n[1] * sd.s1fDl[i][1] + n[2] * sd.s1fDl[i][2] < 0.f) for (float& x : n) x = -x;
                    V3 t1 = Perp(n);
                    const V3 t2{ n[1] * t1[2] - n[2] * t1[1], n[2] * t1[0] - n[0] * t1[2], n[0] * t1[1] - n[1] * t1[0] };
                    sd.s1fBasis[i] = { n, t1, t2 };
                    float lo[3], hi[3];
                    MassModel::LeashRows(sd.holdS * a_sm, i == 0, lk, lo, hi);
                    for (int k = 0; k < 3; ++k) {
                        sd.s1fLeashLo[i][k] = lo[k];
                        sd.s1fLeashHi[i][k] = hi[k];
                        ok = ok && std::isfinite(lo[k]) && std::isfinite(hi[k]) && lo[k] < hi[k] && std::isfinite(n[k]) && std::isfinite(t1[k]) && std::isfinite(t2[k]);
                    }
                }
                {
                    const V3& u = sd.upA;
                    const V3& o = sd.outA;
                    const V3  sv{ u[1] * o[2] - u[2] * o[1], u[2] * o[0] - u[0] * o[2], u[0] * o[1] - u[1] * o[0] };
                    sd.s1fBoxAx = { sv, u, o };
                    sd.s1fCloth = a_rig.cloth;
                    sd.s1fBoxOn = MassModel::BoxRows(sd.holdS * a_sm, a_rig.cloth, bk, sd.s1fBoxLo, sd.s1fBoxHi);
                    const float dsu = sv[0] * u[0] + sv[1] * u[1] + sv[2] * u[2], duo = u[0] * o[0] + u[1] * o[1] + u[2] * o[2];
                    const float ls = std::sqrt(sv[0] * sv[0] + sv[1] * sv[1] + sv[2] * sv[2]);
                    ok = ok && std::abs(dsu) < 1e-3f && std::abs(duo) < 1e-3f && std::abs(ls - 1.f) < 1e-3f;
                    for (int k = 0; k < 3; ++k) ok = ok && std::isfinite(sd.s1fBoxLo[k]) && std::isfinite(sd.s1fBoxHi[k]) && sd.s1fBoxLo[k] < sd.s1fBoxHi[k];
                }
                if (!ok) { sd.s1fWhy = "her breast's frames are not a number / not orthonormal"; continue; }

                sd.s1f       = true;
                sd.s1fShare  = share;
                sd.s1fHeavyF = 1.f / (1.f - share);
                sd.s1fWeight = ObjectHold::SbRealWeight();
                if (!sd.topoB && ObjectHold::SbShellBallOn()) sd.back.fill(V3{ 0.f, 0.f, 0.f });
                for (int i = 0; i < S1fN(sd); ++i) {
                    if (i == kCore) continue;
                    sd.massPlan[i] *= 1.f - share;
                    sd.jointed[i] = false;
                }
                sd.s1fTally  = MassModel::Tally{};
                sd.s1fLinks  = 0;
                sd.s1fPrevOk = false;
                sd.s1fGStandOk = false;
                sd.s1fGStandSaid = false;
                sd.s1fKickGen  = g_s1fKickGen;
                sd.s1fKickFr   = -1;
                sd.s1fKickPend = 0;
                sd.s1fTie.fill(nullptr);
                sd.s1fLeash.fill(nullptr);
                sd.s1fBox = nullptr;
                sd.s1fTieMal.fill(nullptr);
                sd.s1fTieStrNow.fill(0.f);
                sd.s1fRootBuild = ObjectHold::SbRootBuild();
                sd.s1fRoot.fill(nullptr);
                sd.s1fRootMal.fill(nullptr);
                sd.s1fRootStrNow.fill(0.f);
                sd.s1fBack.fill(nullptr);

                sd.nlbScale   = ObjectHold::SbMassBallScale();
                sd.nlbRScale  = ObjectHold::SbMassBallRScale();
                sd.nlbBoundR0 = sd.radius[kCore];
                if (sd.nlbScale != 1.f || sd.nlbRScale != 1.f) {
                    const V3 org = sd.centre[kCore];
                    float bound = 0.f;
                    for (std::size_t q = 0; q < sd.ballC.size() && q < sd.ballR.size(); ++q) {
                        MassModel::ScaleBall(sd.ballC[q].data(), sd.ballR[q], org.data(), sd.nlbScale, sd.nlbRScale, tv.sbBallMinChildU);
                        bound = (std::max)(bound, DistV(sd.ballC[q], org) + sd.ballR[q]);
                    }
                    if (std::isfinite(bound) && bound > 0.f) sd.radius[kCore] = bound;
                }
                a_rig.s1fAny = true;
            }
        }

        void ClassicPlan(Rig& a_rig, float a_sm) {
            std::string why;
            const bool  tieKey   = ObjectHold::SbClassicTie() > 0.f;
            const bool  boxKey   = ObjectHold::SbClassicBoxOn();
            const bool  tieEng   = !tieKey || Engine::S1fTieEngineCheck(&why);
            const std::string tieWhy = why;
            const bool  slideEng = !boxKey || Engine::S1fSlideEngineCheck(&why);
            const std::string slideWhy = why;
            MassModel::BoxKeys bk;
            bk.sideS = ObjectHold::SbBoxS(0); bk.upS = ObjectHold::SbBoxS(1); bk.downS = ObjectHold::SbBoxS(2); bk.outS = ObjectHold::SbBoxS(3);
            bk.inS = ObjectHold::SbBoxS(4); bk.light = ObjectHold::SbBoxLight(); bk.clothing = ObjectHold::SbBoxClothing();
            for (std::size_t s = 0; s < a_rig.sides.size() && s < 2; ++s) {
                auto& sd = a_rig.sides[s];
                sd.cl = false;
                sd.clWhy.clear();
                const auto ref = g_clRefused.find(S1fKey(a_rig.actorId, s));
                if (!a_rig.pcw || !a_rig.priv) sd.clWhy = "she is not in HER PCW (Classic's touch gate reads his hand copies there; the caps' listener lives only there)";
                else if (!sd.present[kCore]) sd.clWhy = "no core: her core ball list was not built (" + sd.ballWhy + ")";
                else if (!tieEng) sd.clWhy = "the tie's engine check failed: " + tieWhy;
                else if (!slideEng) sd.clWhy = "the slide joint's engine check failed: " + slideWhy;
                else if (ref != g_clRefused.end()) sd.clWhy = "her Classic build failed earlier this session (" + ref->second + ") - TODAY's breast until a REBUILD key / the master's flip / a game load";
                else if (!(std::isfinite(sd.holdS) && sd.holdS >= 0.5f)) sd.clWhy = fmt::format("her depth S reads {:.2f} u", sd.holdS);
                if (!sd.clWhy.empty()) continue;
                bool ok = true;
                {
                    const V3& u = sd.upA;
                    const V3& o = sd.outA;
                    const V3  sv{ u[1] * o[2] - u[2] * o[1], u[2] * o[0] - u[0] * o[2], u[0] * o[1] - u[1] * o[0] };
                    sd.clBoxAx = { sv, u, o };
                    sd.clCloth = a_rig.cloth;
                    sd.clBoxOn = boxKey && MassModel::BoxRows(sd.holdS * a_sm, a_rig.cloth, bk, sd.clBoxLo, sd.clBoxHi);
                    if (sd.clBoxOn) {
                        const float dsu = sv[0] * u[0] + sv[1] * u[1] + sv[2] * u[2], duo = u[0] * o[0] + u[1] * o[1] + u[2] * o[2];
                        const float ls = std::sqrt(sv[0] * sv[0] + sv[1] * sv[1] + sv[2] * sv[2]);
                        ok = std::abs(dsu) < 1e-3f && std::abs(duo) < 1e-3f && std::abs(ls - 1.f) < 1e-3f;
                        for (int k = 0; k < 3; ++k) ok = ok && std::isfinite(sd.clBoxLo[k]) && std::isfinite(sd.clBoxHi[k]) && sd.clBoxLo[k] < sd.clBoxHi[k];
                    }
                }
                for (int i = 0; i < kBodies && ok; ++i)
                    for (int k = 0; k < 3; ++k) ok = ok && std::isfinite(sd.centre[i][k]) && std::isfinite(sd.centre[kCore][k]);
                if (!ok) { sd.clWhy = "her breast's frames are not a number / not orthonormal"; continue; }
                sd.cl          = true;
                sd.clCaps      = ObjectHold::SbClassicCapsOn();
                sd.clTally     = MassModel::Tally{};
                sd.clTie.fill(nullptr);
                sd.clTieMal.fill(nullptr);
                sd.clBox       = nullptr;
                sd.clTieStrNow = 0.f;
                sd.clOn        = false;
                sd.clSinceOff  = -1;
                sd.clPinchN = sd.clFingerN = 0.f;
                a_rig.clAny = true;
                if (sd.clCaps) a_rig.clCapsAny = true;
                if (sd.clBoxOn) a_rig.clBoxAny = true;
            }
        }

        void S1fLeashCoord(const Side& a_sd, int a_i, const float a_Rm[9], const float a_Pm[3], const float a_Ps[3], float a_sm, float a_co[3]) {
            float dl[3] = { a_sd.s1fDl[a_i][0] * a_sm, a_sd.s1fDl[a_i][1] * a_sm, a_sd.s1fDl[a_i][2] * a_sm }, r[3];
            MulVec(a_Rm, dl, r);
            const float d[3] = { a_Ps[0] - a_Pm[0] - r[0], a_Ps[1] - a_Pm[1] - r[1], a_Ps[2] - a_Pm[2] - r[2] };
            for (int k = 0; k < 3; ++k) {
                float ax[3];
                MulVec(a_Rm, a_sd.s1fBasis[a_i][k].data(), ax);
                a_co[k] = d[0] * ax[0] + d[1] * ax[1] + d[2] * ax[2];
            }
        }
        void S1fBoxCoord(const Side& a_sd, const float a_Ra[9], const float a_Pa[3], const float a_Pm[3], float a_sm, float a_co[3]) {
            const float c[3] = { a_sd.centre[kCore][0] * a_sm, a_sd.centre[kCore][1] * a_sm, a_sd.centre[kCore][2] * a_sm };
            float r[3];
            MulVec(a_Ra, c, r);
            const float d[3] = { a_Pm[0] - a_Pa[0] - r[0], a_Pm[1] - a_Pa[1] - r[1], a_Pm[2] - a_Pa[2] - r[2] };
            for (int k = 0; k < 3; ++k) {
                float ax[3];
                MulVec(a_Ra, a_sd.s1fBoxAx[k].data(), ax);
                a_co[k] = d[0] * ax[0] + d[1] * ax[1] + d[2] * ax[2];
            }
        }

        void ClBoxCoord(const Side& a_sd, const float a_Ra[9], const float a_Pa[3], const float a_Pm[3], float a_sm, float a_co[3]) {
            const float c[3] = { a_sd.centre[kCore][0] * a_sm, a_sd.centre[kCore][1] * a_sm, a_sd.centre[kCore][2] * a_sm };
            float r[3];
            MulVec(a_Ra, c, r);
            const float d[3] = { a_Pm[0] - a_Pa[0] - r[0], a_Pm[1] - a_Pa[1] - r[1], a_Pm[2] - a_Pa[2] - r[2] };
            for (int k = 0; k < 3; ++k) {
                float ax[3];
                MulVec(a_Ra, a_sd.clBoxAx[k].data(), ax);
                a_co[k] = d[0] * ax[0] + d[1] * ax[1] + d[2] * ax[2];
            }
        }

        float ClTieErrU(const Side& a_sd, int a_i, const float a_Rc[9], const float a_Pc[3], const float a_Pi[3], float a_sm) {
            const float dl[3] = { (a_sd.centre[a_i][0] - a_sd.centre[kCore][0]) * a_sm, (a_sd.centre[a_i][1] - a_sd.centre[kCore][1]) * a_sm,
                                  (a_sd.centre[a_i][2] - a_sd.centre[kCore][2]) * a_sm };
            float r[3];
            MulVec(a_Rc, dl, r);
            const float d[3] = { a_Pi[0] - a_Pc[0] - r[0], a_Pi[1] - a_Pc[1] - r[1], a_Pi[2] - a_Pc[2] - r[2] };
            const float e = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) / a_sm;
            return std::isfinite(e) ? e : -1.f;
        }

        void ClassicBuildLines(Rig& a_rig, float a_sm) {
            const float toU = 1.f / a_sm;
            const auto& tv  = Tuning::Get();
            for (const auto& sd : a_rig.sides) {
                if (!sd.cl) {
                    logger::info("HSB CLASSIC {:08X} '{}' {}: TODAY's Havok breast (sbClassic 1 asked Classic: {})", a_rig.actorId, a_rig.actorName, sd.def->side,
                                 sd.clWhy.empty() ? std::string("?") : sd.clWhy);
                    continue;
                }
                float tieRes = 0.f, boxOver = 0.f, Rc[9], Pc[3], Ra[9], Pa[3];
                const bool cOk = BodyTransform(HkOf(sd.bodies[kCore]), Rc, Pc), aOk = BodyTransform(HkOf(sd.anchor), Ra, Pa);
                for (int i = 0; cOk && i < kBodies; ++i) {
                    if (!sd.clTie[i]) continue;
                    float R[9], P[3];
                    if (!BodyTransform(HkOf(sd.bodies[i]), R, P)) continue;
                    tieRes = (std::max)(tieRes, ClTieErrU(sd, i, Rc, Pc, P, a_sm));
                }
                if (cOk && aOk && sd.clBox) {
                    float co[3];
                    ClBoxCoord(sd, Ra, Pa, Pc, a_sm, co);
                    for (int k = 0; k < 3; ++k) boxOver = (std::max)(boxOver, (std::max)(sd.clBoxLo[k] - co[k], co[k] - sd.clBoxHi[k]) * toU);
                }
                int today = 0;
                for (const auto& x : sd.extras) today += x.joint ? 1 : 0;
                for (void* j : sd.joints) today += j ? 1 : 0;
                const auto& T = sd.clTally;
                MassModel::BoxKeys bk;
                bk.light = ObjectHold::SbBoxLight();
                bk.clothing = ObjectHold::SbBoxClothing();
                logger::info("HSB CLASSIC {:08X} '{}' {}: CLASSIC BUILT (sbMassModel 0, sbClassic 1) = TODAY's breast untouched (its shells, strands, links, springs; "
                             "core list {} children, bounding r {:.2f} u, {:.2f} kg) | TIES {} of {} shell -> today's core (S1F's tie: the game's ball socket in PPB's "
                             "malleable): {:.3f} while anything touches the breast (sbClassicTie), {:.3f} untouched (sbClassicTieFree) - now {:.3f}, written per frame | "
                             "BOX {} of {} on today's core (piece = her anchor; clothing {} x{:.2f} on every row but in): side +-{:.2f}, up +{:.2f}, down -{:.2f}, out "
                             "+{:.2f}, in -{:.2f} u | CAPS {} (fingertip {:.1f} N, pinch {:.2f} x the box's in-end force; the core's contact report: delay {}, keys {}) | "
                             "the core tether's zeta {:.2f} -> at least {:.2f} while its ties are on | CONSTRAINTS today's {} + Classic {} = {} | REST RESIDUALS (u): "
                             "ties {:.4f}, box overrun {:.4f}",
                             a_rig.actorId, a_rig.actorName, sd.def->side, sd.ballC.size(), sd.radius[kCore], sd.mass[kCore], T.tiesMade, T.tiesWant,
                             ObjectHold::SbClassicTie(), ObjectHold::SbClassicTieFree(), sd.clTieStrNow, T.boxMade, T.boxWant, ClothName(sd.clCloth),
                             MassModel::BoxClothFactor(sd.clCloth, bk), sd.clBoxHi[0] * toU, sd.clBoxHi[1] * toU, -sd.clBoxLo[1] * toU, sd.clBoxHi[2] * toU,
                             -sd.clBoxLo[2] * toU, sd.clCaps ? "ON" : "off (sbClassicCaps 0)", ObjectHold::SbCapFingerN(), ObjectHold::SbCapPinch(),
                             ContactDelayOf(HkOf(sd.bodies[kCore])), ContactKeysOf(HkOf(sd.bodies[kCore])), (std::max)(0.f, tv.sbBallDamping),
                             ObjectHold::SbClassicCoreZeta(), today, T.tiesMade + T.boxMade, today + T.tiesMade + T.boxMade, tieRes, boxOver);
            }
        }

        std::string S1fLayBText(const Side& sd, float a_sm) {
            if (!sd.s1f) return fmt::format("NOT BUILT on the layout-B pieces ({}) - today's springs on them", sd.s1fWhy.empty() ? std::string("?") : sd.s1fWhy);
            int   tieK = 0, leashK = 0, rootK = 0, backK = 0;
            float skirtKg = 0.f, backRes = 0.f, Rm[9], Pm[3];
            const bool mOk = BodyTransform(HkOf(sd.bodies[kCore]), Rm, Pm);
            for (int i = 0; i < kAllBodies; ++i) {
                if (!sd.topo.shell(i)) continue;
                if (sd.topo.ring[i] == BreastFit::kRingSkirt) {
                    tieK += sd.s1fTie[i] ? 1 : 0; leashK += sd.s1fLeash[i] ? 1 : 0; rootK += sd.s1fRoot[i] ? 1 : 0; backK += sd.s1fBack[i] ? 1 : 0;
                    skirtKg += sd.mass[i];
                }
                float R[9], P[3], a[3], b[3];
                if (!sd.s1fBack[i] || !mOk || !BodyTransform(HkOf(sd.bodies[i]), R, P)) continue;
                const float la[3] = { sd.back[i][0] * a_sm, sd.back[i][1] * a_sm, sd.back[i][2] * a_sm };
                const float lb[3] = { (sd.s1fDl[i][0] + sd.back[i][0]) * a_sm, (sd.s1fDl[i][1] + sd.back[i][1]) * a_sm, (sd.s1fDl[i][2] + sd.back[i][2]) * a_sm };
                MulVec(R, la, a);
                MulVec(Rm, lb, b);
                const float d[3] = { P[0] + a[0] - Pm[0] - b[0], P[1] + a[1] - Pm[1] - b[1], P[2] + a[2] - Pm[2] - b[2] };
                backRes = (std::max)(backRes, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) / a_sm);
            }
            const auto& T = sd.s1fTally;
            return fmt::format("STIFF BUILT on the layout-B pieces (B110, sbMassLayB 1; 29 pieces, shapes untouched): {} of {} ties, {} of {} leashes, {} of {} root ties, {} of {} "
                               "back-end ties (base + skirt capsules -> the mass body at the base ring's strength), box {} of {}, {} ring + star links | the skirt K1-K4: ties {}, "
                               "leashes {}, root ties {}, back-end ties {}, {:.2f} kg | the mass body {:.2f} kg | back ends off their tied spots {:.4f} u | the adult gate passed (PpbApi::IsExcludedActor)",
                               T.tiesMade, T.tiesWant, T.leashMade, T.leashWant, T.rootMade, T.rootWant, T.backMade, T.backWant, T.boxMade, T.boxWant, sd.s1fLinks, tieK, leashK,
                               rootK, backK, skirtKg, sd.mass[kCore], backRes);
        }
        void S1fBuildLines(Rig& a_rig, float a_sm) {
            const float toU = 1.f / a_sm;
            for (const auto& sd : a_rig.sides) {
                if (!sd.s1f) {
                    logger::info("HSB MASS {:08X} '{}' {}: TODAY's Havok breast (sbMassModel 1 asked S1F: {})", a_rig.actorId, a_rig.actorName, sd.def->side,
                                 sd.s1fWhy.empty() ? std::string("?") : sd.s1fWhy);
                    continue;
                }
                float tieRes = 0.f, rodRes = 0.f, leashOver = 0.f, boxOver = 0.f, Rm[9], Pm[3], Ra[9], Pa[3];
                const bool mOk = BodyTransform(HkOf(sd.bodies[kCore]), Rm, Pm), aOk = BodyTransform(HkOf(sd.anchor), Ra, Pa);
                for (int i = 0; mOk && i < S1fN(sd); ++i) {
                    if (i == kCore) continue;
                    float R[9], P[3], co[3];
                    if (!BodyTransform(HkOf(sd.bodies[i]), R, P)) continue;
                    S1fLeashCoord(sd, i, Rm, Pm, P, a_sm, co);
                    tieRes = (std::max)(tieRes, std::sqrt(co[0] * co[0] + co[1] * co[1] + co[2] * co[2]) * toU);
                    for (int k = 0; k < 3; ++k)
                        leashOver = (std::max)(leashOver, (std::max)(sd.s1fLeashLo[i][k] - co[k], co[k] - sd.s1fLeashHi[i][k]) * toU);
                }
                for (const auto& x : sd.extras) {
                    if (x.type < 5 || !x.joint) continue;
                    float Ra2[9], Pa2[3], Rb2[9], Pb2[3];
                    if (!BodyTransform(HkOf(sd.bodies[x.a]), Ra2, Pa2) || !BodyTransform(HkOf(sd.bodies[x.b]), Rb2, Pb2)) continue;
                    const float d[3] = { Pa2[0] - Pb2[0], Pa2[1] - Pb2[1], Pa2[2] - Pb2[2] };
                    rodRes = (std::max)(rodRes, std::abs(std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) - x.rest * a_sm) * toU);
                }
                if (mOk && aOk) {
                    float co[3];
                    S1fBoxCoord(sd, Ra, Pa, Pm, a_sm, co);
                    for (int k = 0; k < 3; ++k) boxOver = (std::max)(boxOver, (std::max)(sd.s1fBoxLo[k] - co[k], co[k] - sd.s1fBoxHi[k]) * toU);
                }
                float mK = 0.f, inv[3]{};
                ReadBackMass(HkOf(sd.bodies[kCore]), mK, inv);
                float skin = 0.f;
                for (int i = 0; i < S1fN(sd); ++i) skin += i == kCore ? 0.f : sd.mass[i];
                const auto& T  = sd.s1fTally;
                const auto& t0 = sd.s1fTieInfo;
                const auto& t1 = sd.s1fTieInfo1;
                const int   total = T.tiesMade + T.leashMade + T.boxMade + sd.s1fLinks;
                const int   nSh   = sd.topoB ? kAllBodies - 1 : kBodies;
                const int   exp   = sd.topoB ? 2 * nSh + 1 + sd.s1fLinks : 83;
                logger::info("HSB MASS {:08X} '{}' {}: S1F BUILT (sbMassModel 1) | the MASS BODY = her core ball list ({} children, bounding r {:.2f} u): {:.2f} kg "
                             "(read back {:.2f}) = {:.0f} % of her breast {:.2f} kg, inertia 0.4 m R^2 x sbMassInertiaMult {:g} (inv {:.1f}), Havok gravity factor "
                             "{} | {} SHELLS {:.2f} kg ({}), gravity 0, no strand joint{} | TIES {} of {} = the game's OWN hkpBallAndSocketConstraintData in PPB's "
                             "malleable (vtable rva {:X}; ball socket solving-method byte {} = {}, stabilization byte {}, memSizeAndFlags 0x{:X}; strength read back "
                             "nipple {:.3f} / shell {:.3f} = sbTieNipple {:g} / sbTieStrength {:g}) | LEASHES {} of {} (HC's slide, PPB magic 'PPSL'; piece = the "
                             "mass body): n -{:.2f} / +{:.2f} u, tangents +-{:.2f} u; nipple n -{:.2f} / +{:.2f} u, tangents +-{:.2f} u | BOX {} of {} (piece = her "
                             "anchor; RIGHT-handed side = up x out; clothing {} x{:.2f} on every row but in): side +-{:.2f}, up +{:.2f}, down -{:.2f}, out +{:.2f}, "
                             "in -{:.2f} u | ring + star LINKS {} (as today) | CONSTRAINTS {} ({} expected) | slide data kept this session {} ({:.1f} KB; never "
                             "freed, as every PPB joint in a PCW) | the mass body's contact report read back: delay {} (0 = every point every step), keys {} | "
                             "REST RESIDUALS (u): ties {:.4f}, rods {:.4f}, leash overrun {:.4f}, box overrun {:.4f}",
                             a_rig.actorId, a_rig.actorName, sd.def->side, sd.ballC.size(), sd.radius[kCore], sd.mass[kCore], mK, 100.f * sd.s1fShare,
                             sd.breastMass, ObjectHold::SbMassInertiaMult(), inv[0], sd.s1fWeight == 1 ? "0 (REAL WEIGHT: applied by the drive)" : "as today (sbRealWeight 0)",
                             nSh, skin, sd.topoB ? "her layout-B pieces, shapes untouched: base / middle / skirt capsules, front balls" : ObjectHold::SbShellBallOn() ? "balls: no capsule back ends" : "today's capsule back ends",
                             ObjectHold::SbShellFriction() > 0.f ? fmt::format(", friction {:.2f}", ObjectHold::SbShellFriction()) : std::string(", friction as today"),
                             T.tiesMade, T.tiesWant, t1.malleableVtRva, t1.solvingMethod, t1.solvingMethod == 1 ? "METHOD_OLD (the bench's)" : (t1.solvingMethod == 0 ? "STABILIZED" : "?"),
                             t1.stabEnabled, t1.memSize, t0.strengthRead, t1.strengthRead, ObjectHold::SbTieNipple(), ObjectHold::SbTieStrength(), T.leashMade, T.leashWant,
                             -sd.s1fLeashLo[1][0] * toU, sd.s1fLeashHi[1][0] * toU, sd.s1fLeashHi[1][1] * toU, -sd.s1fLeashLo[0][0] * toU, sd.s1fLeashHi[0][0] * toU,
                             sd.s1fLeashHi[0][1] * toU, T.boxMade, T.boxWant, ClothName(sd.s1fCloth),
                             MassModel::BoxClothFactor(sd.s1fCloth, MassModel::BoxKeys{ 0.f, 0.f, 0.f, 0.f, 0.f, ObjectHold::SbBoxLight(), ObjectHold::SbBoxClothing() }),
                             sd.s1fBoxHi[0] * toU, sd.s1fBoxHi[1] * toU, -sd.s1fBoxLo[1] * toU, sd.s1fBoxHi[2] * toU, -sd.s1fBoxLo[2] * toU, sd.s1fLinks, total, exp,
                             Engine::S1fSlideObjectsKept(), Engine::S1fSlideObjectsKept() * Engine::S1fSlideObjectBytes() / 1024.0,
                             ContactDelayOf(HkOf(sd.bodies[kCore])), ContactKeysOf(HkOf(sd.bodies[kCore])), tieRes, rodRes, leashOver, boxOver);

                float rootRes = 0.f;
                if (aOk)
                    for (int i = 1; i < S1fN(sd); ++i) {
                        if (!sd.s1fRoot[i]) continue;
                        float Ps[3], Rs[9];
                        if (!BodyTransform(HkOf(sd.bodies[i]), Rs, Ps)) continue;
                        const float c[3] = { sd.centre[i][0] * a_sm, sd.centre[i][1] * a_sm, sd.centre[i][2] * a_sm };
                        float r[3];
                        MulVec(Ra, c, r);
                        const float d[3] = { Ps[0] - Pa[0] - r[0], Ps[1] - Pa[1] - r[1], Ps[2] - Pa[2] - r[2] };
                        rootRes = (std::max)(rootRes, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) * toU);
                    }
                logger::info("HSB MASS SOFT {:08X} '{}' {}: (B63) ties per ring base {:.3f} / middle {:.3f} / tip {:.3f} / nipple {:.3f} (sbTieBase / Mid / Tip, 0 = "
                             "sbTieStrength; written LIVE) | ROOTED BASE sbRootBuild {} -> {} of {} root ties (shell -> her anchor at its rest spot, the same tie "
                             "kind), strength base {:.3f} / middle {:.3f} (live), let go while his hand is at the breast: {} | rest residual of the root ties "
                             "{:.4f} u | the mass body's jiggle x{:.2f} (sbMassHzMult, live) | CONSTRAINTS with the root ties {} ({} expected) | (B64 NLB) the touched "
                             "shell's tie {:.3f} (sbTieTouchSet, live; 0 = its ring's) | THE CORE SCALE: centres x{:.2f} (sbMassBallScale), radii x{:.2f} "
                             "(sbMassBallRScale) -> {} balls r {:.2f}..{:.2f} u, bounding r {:.2f} u (was {:.2f}){}",
                             a_rig.actorId, a_rig.actorName, sd.def->side, sd.s1fTieStrNow[S1fRingBody(sd, 0)], sd.s1fTieStrNow[S1fRingBody(sd, 1)],
                             sd.s1fTieStrNow[S1fRingBody(sd, 2)], sd.s1fTieStrNow[0], sd.s1fRootBuild, T.rootMade, T.rootWant, ObjectHold::SbRootTie(0),
                             ObjectHold::SbRootTie(1), ObjectHold::SbRootTouchOffOn() ? "yes" : "no (always on)", rootRes, ObjectHold::SbMassHzMult(),
                             total + T.rootMade + T.backMade, exp + T.rootWant + T.backWant, ObjectHold::SbTieTouchSet(), sd.nlbScale, sd.nlbRScale, sd.ballR.size(),
                             sd.ballR.empty() ? 0.f : *std::min_element(sd.ballR.begin(), sd.ballR.end()),
                             sd.ballR.empty() ? 0.f : *std::max_element(sd.ballR.begin(), sd.ballR.end()), sd.radius[kCore], sd.nlbBoundR0,
                             sd.nlbScale <= 0.75f ? " - BX1: x0.75 TORE on the bench (stiff S1F); watch the leash / box" : "");
                if (sd.topoB) logger::info("HSB MASS LAYB {:08X} '{}' {}: {}", a_rig.actorId, a_rig.actorName, sd.def->side, S1fLayBText(sd, a_sm));
            }
            float gp[3]{}, gg[3]{};
            const bool pOk = WorldGravity(a_rig.priv, gp), gOk = WorldGravity(GetHkpWorld(a_rig.world.get()), gg);
            logger::info("HSB GRAV {:08X} '{}': her PCW's gravity {} m/s^2 (the world that integrates the mass body - USED), the game world's {} | sbRealWeight "
                         "{} | g_stand (gravity in her anchor frame as she STANDS) = cached at her first upright drive frame (her up within 35 deg of the "
                         "world's, not sitting, not ragdolled) - until then the mass body carries NO weight term (the weightless model)",
                         a_rig.actorId, a_rig.actorName, pOk ? fmt::format("({:.3f} {:.3f} {:.3f})", gp[0], gp[1], gp[2]) : std::string("unread"),
                         gOk ? fmt::format("({:.3f} {:.3f} {:.3f})", gg[0], gg[1], gg[2]) : std::string("unread"), ObjectHold::SbRealWeight());
        }

        void NipRodPlan(Rig& a_rig, float a_sm, bool a_firmNipSoft = false) {
            a_rig.nrAny = false;
            for (auto& sd : a_rig.sides) {
                sd.nrOn    = false;
                sd.nrJoint = 0;
                sd.nrOther = -2;
                sd.nrL     = 0.f;
                sd.nrWhy.clear();
                sd.nrFrames = sd.nrSw45 = 0;
                sd.nrSwMax = sd.nrOpenMax = 0.f;
            }
            const float rodS = ObjectHold::SbNipRodS();
            if (!(rodS > 0.f)) return;
            const int jmAll = ObjectHold::SbNipRodJoint();
            for (std::size_t s = 0; s < a_rig.sides.size(); ++s) {
                auto& sd = a_rig.sides[s];
                const int jm = (a_firmNipSoft && sd.s1f && sd.topoB && jmAll == 2) ? 1 : jmAll;
                const auto ref = g_nrRefused.find(S1fKey(a_rig.actorId, s));
                if (ref != g_nrRefused.end()) {
                    sd.nrWhy = "its long-nipple build failed earlier this session (" + ref->second + ") - the BALL nipple until a long-nipple key change / a game load";
                    continue;
                }
                if (!sd.present[0]) { sd.nrWhy = "no nipple body"; continue; }
                if (sd.offMask & 1u) { sd.nrWhy = "the nipple is OFF (it collides with nothing)"; continue; }
                if (!sd.nrDirOk) { sd.nrWhy = "no breast frame (her axis / depth not read)"; continue; }
                const float L = rodS * sd.nrS;
                if (!(L > 0.1f) || !std::isfinite(L)) { sd.nrWhy = fmt::format("its rod would be {:.2f} u long", L); continue; }
                if (jm == 2 && !sd.present[kCore]) { sd.nrWhy = "no core / mass body for its deep joint (" + sd.ballWhy + ")"; continue; }
                const V3 deep{ sd.centre[0][0] - L * sd.nrDir[0], sd.centre[0][1] - L * sd.nrDir[1], sd.centre[0][2] - L * sd.nrDir[2] };
                int other = -2;
                if (jm == 1) {
                    float bd = 1e9f;
                    if (sd.topoB) {
                        for (int i = 1; i < kAllBodies; ++i) {
                            if (!sd.topo.shell(i) || sd.topo.ring[i] != BreastFit::kRingBase || !sd.present[i]) continue;
                            const float d = DistV(sd.centre[i], deep);
                            if (d < bd) { bd = d; other = i; }
                        }
                    } else
                    for (int k = 0; k < kStrands; ++k) {
                        const int i = BreastFit::BodyIndex(k, 0);
                        if (!sd.present[i]) continue;
                        const float d = DistV(sd.centre[i], deep);
                        if (d < bd) { bd = d; other = i; }
                    }
                    if (other < 0) { sd.nrWhy = "no base shell for its deep joint"; continue; }
                } else if (jm == 2) {
                    other = kCore;
                }
                for (int q = 0; q < 3; ++q) sd.back[0][q] = -L * sd.nrDir[q];
                sd.nrL     = L;
                sd.nrOn    = true;
                sd.nrJoint = jm;
                sd.nrOther = other;
                a_rig.nrAny = true;
                if (jm > 0) {
                    Side::Extra x;
                    x.a    = 0;
                    x.b    = other;
                    x.type = kExtraNipRod;
                    x.cone = ObjectHold::SbNipRodCone();
                    x.rest = L;
                    sd.extras.push_back(x);
                    for (int q = 0; q < 3; ++q) {
                        sd.nrPA[q] = sd.back[0][q] * a_sm;
                        sd.nrPB[q] = (deep[q] - sd.centre[other][q]) * a_sm;
                    }
                }
            }
        }

        void NipRodBuildLines(const Rig& a_rig) {
            const float sm = a_rig.scale * kSkyrimToHavok;
            for (const auto& sd : a_rig.sides) {
                if (!sd.nrOn) {
                    logger::info("HSB NIPROD {:08X} '{}' {}: the BALL nipple kept - {}", a_rig.actorId, a_rig.actorName, sd.def->side,
                                 sd.nrWhy.empty() ? std::string("?") : sd.nrWhy);
                    continue;
                }
                const float m   = sd.mass[0];
                const float r   = sd.radius[0];
                const float iso = (0.4f * m * r * r + m * sd.nrL * sd.nrL / 3.f) * sm * sm;
                const char* model = sd.s1f ? "S1F / New (its mass body)" : sd.cl ? "Classic" : "today's breast";
                logger::info("HSB NIPROD {:08X} '{}' {}: THE LONG NIPPLE ({}) - a capsule {:.2f} u long ({:.2f} x her depth S {:.2f} u), r {:.2f} u, from its front ball "
                             "straight back along her breast axis, a rod's inertia {:.3g} kg m2 (0.4 m r2 + m L2 / 3, m {:.3f} kg) | deep joint: {}",
                             a_rig.actorId, a_rig.actorName, sd.def->side, model, sd.nrL, sd.nrS > 0.f ? sd.nrL / sd.nrS : 0.f, sd.nrS, r, iso, m,
                             sd.nrJoint == 0 ? std::string("none (sbNipRodJoint 0: the rod alone)")
                                             : fmt::format("{} (body {}) at the rod's deep end, cone {:.2f} rad, twist +-{:.2f}, tau {:.2f}, ball socket {} - MADE",
                                                           sd.nrJoint == 1 ? (sd.s1f && sd.topoB && ObjectHold::SbNipRodJoint() == 2 ? "the nearest BASE piece - a FIRM breast's nipple on SOFT's seat (sbFirmNipSoft 1)" : "the nearest BASE shell") : "the CORE", sd.nrOther, ObjectHold::SbNipRodCone(), kExtraTwist,
                                                           ObjectHold::SbNipRodTau(),
                                                           ObjectHold::SbNipRodSoft() < 0.999f ? fmt::format("soft x{:.2f} (malleable)", ObjectHold::SbNipRodSoft()) : std::string("hard")));
            }
        }

        template <class SkinnedTo>
        bool OwnSkinGate(std::vector<Side>& a_sides, const std::unordered_map<std::string, RE::NiNode*>& a_byName, SkinnedTo&& a_skinnedTo, std::string& a_rcpt, bool& a_layGate) {
            a_layGate = false;
            a_rcpt    = "OWN SKIN (sbOwnSkin 2)";
            if (a_sides.size() != 2) {
                a_rcpt += fmt::format(": {} breast(s) in the data file (2 needed): not her own skin", a_sides.size());
                return false;
            }
            const RE::NiAVObject* key[2]{};
            const char*           keyName[2]{};
            bool                  skinned[2]{};
            std::string           said[2];
            for (int s = 0; s < 2; ++s) {
                const auto& wo = a_sides[s].def->writeOrder;
                for (size_t k = 0; k < wo.size() && !keyName[s]; ++k)
                    if (wo[k].body == 0) keyName[s] = wo[k].bone.c_str();
                if (keyName[s])
                    if (const auto f = a_byName.find(keyName[s]); f != a_byName.end()) key[s] = f->second;
            }
            for (int s = 0; s < 2; ++s) {
                if (!keyName[s]) { said[s] = "no nipple bone in the data file"; continue; }
                if (!key[s]) { said[s] = fmt::format("{} NOT in her 3D (nothing she wears hangs on it)", keyName[s]); continue; }
                if (s == 1 && !skinned[0]) { said[s] = fmt::format("{} found / not tested", keyName[s]); continue; }
                skinned[s] = a_skinnedTo(key[s]);
                said[s]    = fmt::format("{} found / {}", keyName[s], skinned[s] ? "SKINNED" : "her body is NOT skinned to it");
            }
            a_rcpt += fmt::format(": {}, {}", said[0], said[1]);
            if (!skinned[0] || !skinned[1]) {
                a_rcpt += " -> not her own skin";
                return false;
            }

            const bool opt  = OwnSkin::LayoutB();
            bool       layB = false;
            if (opt) {
                OwnSkin::LayoutBone   lb0;
                const RE::NiAVObject* d1 = nullptr;
                if (OwnSkin::LayoutBoneOf(0, 1, lb0))
                    if (const auto f = a_byName.find(lb0.name); f != a_byName.end()) d1 = f->second;
                layB = d1 && a_skinnedTo(d1);
                a_rcpt += layB ? std::string(" | LAYOUT-B GATE (sbLayout 1, her body on PPB_BrL_D1): required per breast = the anchor + the nipple twin + the 28 layout-B "
                                             "bones; the 24 old A / B / C twins OPTIONAL")
                               : fmt::format(" | CLASSIC GATE (sbLayout 1, her body NOT on PPB_BrL_D1 - {}): required per breast = the anchor + the nipple bone + a body-size skin on each "
                                             "ring (A base, B middle, C tip); of the 24 A / B / C bones those in her 3D are written",
                                             d1 ? "found, her body not skinned to it" : "not in her 3D");
            }
            RE::NiNode*                  anc[2]{};
            std::vector<RE::NiAVObject*> tw[2];
            for (int s = 0; s < 2; ++s) {
                const auto& sd = a_sides[s];
                const auto& bd = *sd.def;
                const char* an = OwnSkin::AnchorName(bd.side);
                const auto  fa = a_byName.find(an);
                std::string why;
                if (fa == a_byName.end()) why = fmt::format("no '{}' in her skeleton", an);
                else {
                    anc[s]        = fa->second;
                    const auto& l = anc[s]->local;
                    bool ident    = anc[s]->parent == sd.node.get() && std::abs(l.scale - 1.f) < 1e-4f &&
                                 std::abs(l.translate.x) + std::abs(l.translate.y) + std::abs(l.translate.z) < 1e-4f;
                    for (int i = 0; i < 3; ++i)
                        for (int j = 0; j < 3; ++j) ident = ident && std::abs(l.rotate.entry[i][j] - (i == j ? 1.f : 0.f)) < 1e-5f;
                    if (!ident) why = fmt::format("'{}' is not an identity child of '{}'", an, bd.anchor);
                }
                for (size_t k = 0; k < bd.writeOrder.size() && why.empty(); ++k) {
                    const auto f = a_byName.find(bd.writeOrder[k].bone);
                    if (f == a_byName.end() || f->second->parent != anc[s]) {
                        if (opt && bd.writeOrder[k].body != 0) {
                            tw[s].push_back(nullptr);
                            continue;
                        }
                        why = fmt::format("'{}' is not a child of '{}' in her 3D", bd.writeOrder[k].bone, an);
                    } else
                        tw[s].push_back(f->second);
                }
                for (int r = 0; opt && !layB && r < kStages && why.empty(); ++r) {
                    bool on = false;
                    for (size_t k = 0; k < tw[s].size() && !on; ++k) on = tw[s][k] && BreastFit::StageOf(bd.writeOrder[k].body) == r && a_skinnedTo(tw[s][k]);
                    if (!on) why = fmt::format("no body-size skin of hers hangs on the {} ring of '{}'", r == 0 ? "base (A)" : r == 1 ? "middle (B)" : "tip (C)", an);
                }
                if (layB && why.empty()) {
                    const int ms  = bd.side == 'R' ? 1 : 0;
                    int       old = 0;
                    for (const auto* p : tw[s]) old += p ? 1 : 0;
                    for (int j = 1; j < 29 && why.empty(); ++j) {
                        OwnSkin::LayoutBone lb;
                        if (!OwnSkin::LayoutBoneOf(ms, j, lb)) why = "the layout-B bone table is not there";
                        else if (const auto f = a_byName.find(lb.name); f == a_byName.end() || f->second->parent != anc[s])
                            why = fmt::format("layout B: '{}' is not a child of '{}' in her skeleton", lb.name, an);
                    }
                    if (why.empty())
                        a_rcpt += fmt::format(" | {} breast: '{}' + its nipple twin + the 28 layout-B bones FOUND, the old A / B / C twins {} of {} (optional)", bd.side, an,
                                              old - 1, tw[s].size() - 1);
                }
                if (!why.empty()) {
                    a_rcpt += fmt::format(" | {} breast: {} -> not her own skin (never a half lattice)", bd.side, why);
                    return false;
                }
            }
            for (int s = 0; s < 2; ++s) {
                auto& sd = a_sides[s];
                sd.twinAnchor.reset(anc[s]);
                sd.twins.assign(tw[s].size(), nullptr);
                for (size_t k = 0; k < tw[s].size(); ++k) sd.twins[k].reset(tw[s][k]);
            }
            a_layGate = layB;
            if (layB)
                a_rcpt += " -> HER OWN SKIN ON PPB's LAYOUT-B BONES (the old twins found are written too; the absent ones stay null - never written)";
            else
            a_rcpt += fmt::format(" | {} + {} twins under their identity anchors -> HER OWN SKIN: the lattice on PPB_Br*",
                                  std::count_if(tw[0].begin(), tw[0].end(), [](const RE::NiAVObject* p) { return p != nullptr; }),
                                  std::count_if(tw[1].begin(), tw[1].end(), [](const RE::NiAVObject* p) { return p != nullptr; }));
            return true;
        }

        void LayoutBResolve(std::vector<Side>& a_sides, const std::unordered_map<std::string, RE::NiNode*>& a_byName, RE::NiAVObject* a_root, RE::NiAVObject* a_clone,
                            std::string& a_rcpt) {
            OwnSkin::LayoutBone   lb;
            const RE::NiAVObject* d1 = nullptr;
            if (OwnSkin::LayoutBoneOf(0, 1, lb))
                if (const auto f = a_byName.find(lb.name); f != a_byName.end()) d1 = f->second;
            if (!d1 || !SkinMesh::BodySkinnedTo(a_root, a_clone, d1, nullptr)) {
                a_rcpt += fmt::format(" | LAYOUT (sbLayout 1): her skin is NOT on PPB's layout-B bones ({} {}) - today's 25-bone lattice", lb.name ? lb.name : "PPB_BrL_D1",
                                      d1 ? "found, her body not skinned to it" : "NOT in her skeleton");
                return;
            }
            std::string why;
            for (auto& sd : a_sides) { sd.lay.clear(); sd.layA.clear(); sd.layB.clear(); sd.layT.clear(); sd.layRest.clear(); }
            for (size_t s = 0; s < a_sides.size() && why.empty(); ++s) {
                auto&     sd = a_sides[s];
                const int ms = sd.def->side == 'R' ? 1 : 0;
                for (int j = 1; j < 29 && why.empty(); ++j) {
                    if (!OwnSkin::LayoutBoneOf(ms, j, lb)) { why = "the layout-B table is not there"; break; }
                    const auto f = a_byName.find(lb.name);
                    if (f == a_byName.end() || !sd.twinAnchor || f->second->parent != sd.twinAnchor.get()) {
                        why = fmt::format("'{}' is not a child of '{}' in her skeleton", lb.name, OwnSkin::AnchorName(sd.def->side));
                        break;
                    }
                    int   a = 0, b = 0;
                    float t = 0.f;
                    BreastFit::ClassicBlendOf(lb.ring, lb.sig, a, b, t);
                    sd.lay.emplace_back(f->second);
                    sd.layA.push_back(a);
                    sd.layB.push_back(b);
                    sd.layT.push_back(t);
                    sd.layRest.push_back(V3{ lb.rest[0], lb.rest[1], lb.rest[2] });
                }
            }
            if (!why.empty() || a_sides.size() != 2) {
                for (auto& sd : a_sides) { sd.lay.clear(); sd.layA.clear(); sd.layB.clear(); sd.layT.clear(); sd.layRest.clear(); }
                a_rcpt += fmt::format(" | LAYOUT (sbLayout 1): her skin IS on PPB's layout-B bones but {} -> today's 25-bone lattice (her D / M / F / K bones are NOT driven: "
                                      "never a half layout)", why.empty() ? std::string("she has not 2 breasts") : why);
                return;
            }
            a_rcpt += fmt::format(" | LAYOUT B (sbLayout 1): her skin on PPB's layout-B bones -> L {} + R {} bones (D1-D10, M1-M8, F1-F6, K1-K4) written from TODAY's "
                                  "8 / 8 / 8 shells, each from the two of its stage nearest by angle (D / K the base, M the middle, F the tip; BL1's blend writer), the "
                                  "nipples = today's twins | the 10 / 8 / 6 + 4 shells of their own: not in B76",
                                  a_sides[0].lay.size(), a_sides[1].lay.size());
        }
        bool Build(Rig& a_rig, RE::Actor* a_actor, RE::NiAVObject* a_root, RE::NiAVObject* a_clone, int a_bfwMode = 0, BfwPending* a_pend = nullptr) {
            const auto  t0  = std::chrono::steady_clock::now();
            const auto& tv  = Tuning::Get();
            const auto* def = a_rig.def;
            a_rig.bodyTestOk = false;

            const int  rowsLvl = g_wcRowsNow >= 0 ? g_wcRowsNow : ObjectHold::WcBreastRows();
            const bool rowsOn  = rowsLvl >= 1 && WcBody::HasBreastRows(a_actor);
            a_rig.rowsLvl      = rowsOn ? rowsLvl : 0;

            auto* cell  = a_actor->GetParentCell();
            auto* world = cell ? cell->GetbhkWorld() : nullptr;
            if (!world) return Fail(a_rig, "she has no physics world yet");

            std::unordered_map<std::string, RE::NiNode*> byName;

            const bool  ownDrive = OwnSkin::DriveOn();
            int         softSeen = 0, softRenamed = 0;
            std::string softRenamedFirst;
            {
                std::unordered_set<std::string> want;
                for (const auto& b : def->breasts) {
                    want.insert(b.anchor);
                }
                for (const auto& e : def->excludes) want.insert(e);
                for (const char* a : kArmNodes) want.insert(a);
                for (const auto& b : def->breasts)
                    for (int i = 1; i <= 3; ++i) want.insert(fmt::format("{} Breast0{}", b.side, i));

                if (ownDrive)
                    for (const auto& b : def->breasts) {
                        want.insert(OwnSkin::AnchorName(b.side));
                        for (const auto& w : b.writeOrder) want.insert(w.bone);
                    }
                if (ownDrive && OwnSkin::LayoutB())
                    for (int ms = 0; ms < 2; ++ms)
                        for (int j = 1; j < 29; ++j) {
                            OwnSkin::LayoutBone lb;
                            if (OwnSkin::LayoutBoneOf(ms, j, lb)) want.insert(lb.name);
                        }
                Walk(a_root, a_clone, [&](RE::NiAVObject* o) {
                    if (ownDrive)
                        if (const char* raw = o->name.c_str(); raw && std::strstr(raw, "Soft_")) {
                            if (std::strncmp(raw, "Soft_", 5) == 0) ++softSeen;
                            else if (!softRenamed++)
                                softRenamedFirst = fmt::format("'{}' under '{}'", raw, o->parent ? o->parent->name.c_str() : "nothing");
                        }
                    auto* nd = o->AsNode();
                    if (!nd) return;
                    std::string n(PlainName(o->name.c_str()));
                    if (want.count(n) && !byName.count(n)) byName.emplace(std::move(n), nd);
                });
            }
            std::vector<Side> sides(def->breasts.size());
            for (size_t s = 0; s < def->breasts.size(); ++s) {
                const auto& bd = def->breasts[s];
                auto& sd = sides[s];
                sd.def = &bd;
                const auto a = byName.find(bd.anchor);
                if (a == byName.end()) return Fail(a_rig, fmt::format("no '{}' in her skeleton", bd.anchor));
                sd.node.reset(a->second);
            }

            const RE::NiAVObject* ownKey = nullptr;
            if (!sides.empty())
                for (const auto& w : sides[0].def->writeOrder)
                    if (w.body == 0)
                        if (const auto f = byName.find(w.bone); f != byName.end()) ownKey = f->second;
            std::string bodyShape;
            bool chain = false;

            bool            ownSkin = false;
            std::string     ownRcpt;
            bool            layGate = false;
            if (ownDrive) {
                std::string ownShape;
                ownSkin = OwnSkinGate(sides, byName,
                                      [&](const RE::NiAVObject* a_bone) {
                                          std::string sh;
                                          const bool  ok = SkinMesh::BodySkinnedTo(a_root, a_clone, a_bone, &sh);
                                          if (ok && ownShape.empty()) ownShape = sh;
                                          return ok;
                                      },
                                      ownRcpt, layGate);
                if (ownSkin) bodyShape = ownShape;

                if (ownSkin && OwnSkin::LayoutB()) LayoutBResolve(sides, byName, a_root, a_clone, ownRcpt);

                if (ownSkin && layGate && (sides.size() != 2 || sides[0].lay.empty() || sides[1].lay.empty())) {
                    for (auto& sd : sides) {
                        sd.twins.clear();
                        sd.twinAnchor.reset();
                        sd.lay.clear(); sd.layA.clear(); sd.layB.clear(); sd.layT.clear(); sd.layRest.clear();
                    }
                    ownSkin = false;
                    bodyShape.clear();
                    ownRcpt += " | LAYOUT-B GATE: her layout-B bones were not taken -> NOT her own skin (the chain, as before: never a half layout)";
                }

                std::string kids;
                int         nKids = 0;
                if (auto* pre = sides[0].node.get())
                    for (auto& c : pre->GetChildren())
                        if (c && nKids++ < 8) kids += fmt::format(" '{}'", c->name.c_str());
                ownRcpt += fmt::format(" | GT's bones in her 3D (PPB uses none): {} object(s) named 'Soft_*', {} with 'Soft_' inside a longer name{} | her '{}' holds {} child(ren):{}{}", softSeen,
                                       softRenamed, softRenamed ? " (first " + softRenamedFirst + ")" : std::string(), sides[0].def->anchor, nKids, kids,
                                       nKids > 8 ? " ..." : "");
            }
            if (!ownSkin) {
                int chainMissing = 0;
                std::string firstChain;
                for (auto& sd : sides)
                    for (int i = 0; i < 3; ++i) {
                        const std::string nm = fmt::format("{} Breast0{}", sd.def->side, i + 1);
                        const auto f = byName.find(nm);
                        if (f == byName.end()) { if (!chainMissing++) firstChain = nm; continue; }
                        sd.chainNodes[i].reset(f->second);
                    }
                if (chainMissing && !ownKey)
                    return Fail(a_rig, fmt::format("neither PPB's own breast bones nor the CBBE / 3BA breast chain ({} missing, first '{}') is in her 3D: nothing she wears hangs on a breast bone - ",
                                                   chainMissing, firstChain) + SkinMesh::BodyCensus(a_root, a_clone, nullptr, 0) +
                                                   (ownRcpt.empty() ? std::string() : " | " + ownRcpt));
                if (chainMissing || !SkinMesh::BodySkinnedTo(a_root, a_clone, sides[0].chainNodes[2].get(), &bodyShape)) {

                    const RE::NiAVObject* tested[2] = { ownKey, chainMissing ? nullptr : sides[0].chainNodes[2].get() };
                    std::string           why       = SkinMesh::BodyCensus(a_root, a_clone, tested, 2);
                    if (chainMissing)
                        why = fmt::format("her 3D holds PPB's own breast bones but not the CBBE / 3BA chain ({} missing, first '{}'); {}", chainMissing, firstChain, why);
                    return Fail(a_rig, "no readable body mesh (4000+ vertices) skinned to PPB's own breast bones or to the CBBE / 3BA breast chain was "
                                       "found on her (yet) - " + why + (ownRcpt.empty() ? std::string() : " | " + ownRcpt));
                }
                chain = true;
            }
            a_rig.chain = chain;
            a_rig.bodyShape = bodyShape;
            a_rig.bodyTestOk = true;
            if (chain) {
                for (auto& sd : sides) {
                    sd.chain = true;
                    auto* b1 = sd.chainNodes[0].get();
                    auto* b2 = sd.chainNodes[1].get();
                    auto* b3 = sd.chainNodes[2].get();
                    if (b2->parent != b1 || b3->parent != b2)
                        return Fail(a_rig, fmt::format("her {} Breast01 -> 02 -> 03 is not one chain", sd.def->side));
                    if (!ChainRest(sd))
                        return Fail(a_rig, fmt::format("'{}' does not hang under '{}'", b1->name.c_str(), sd.def->anchor));
                }
            }

            a_rig.chainAlsoWhy.clear();
            if (!chain && (tv.sbChainAlso >= 0.5f || tv.sbFitAnyFamily >= 0.5f)) {
                std::string why;
                for (auto& sd : sides) {
                    for (int i = 0; i < 3; ++i) {
                        const auto f = byName.find(fmt::format("{} Breast0{}", sd.def->side, i + 1));
                        sd.chainNodes[i].reset(f == byName.end() ? nullptr : f->second);
                    }
                    auto* b1 = sd.chainNodes[0].get();
                    auto* b2 = sd.chainNodes[1].get();
                    auto* b3 = sd.chainNodes[2].get();
                    if (why.empty() && (!b1 || !b2 || !b3)) why = fmt::format("no {} Breast01 / 02 / 03 in her skeleton", sd.def->side);
                    else if (why.empty() && (b2->parent != b1 || b3->parent != b2)) why = fmt::format("her {} Breast01 -> 02 -> 03 is not one chain", sd.def->side);
                    if (!why.empty()) break;
                }
                if (why.empty() && tv.sbChainAlso >= 0.5f)
                    for (auto& sd : sides)
                        if (!ChainRest(sd)) { why = fmt::format("'{}' does not hang under '{}'", sd.chainNodes[0]->name.c_str(), sd.def->anchor); break; }
                if (!why.empty()) {
                    for (auto& sd : sides) sd.chainNodes = {};
                } else if (tv.sbChainAlso >= 0.5f) {
                    for (auto& sd : sides) sd.chainAlso = true;
                }
                if (tv.sbChainAlso >= 0.5f) a_rig.chainAlsoWhy = why;
                if (!why.empty() && tv.log >= 1.f)
                    logger::info("HSB {:08X} '{}': her CBBE / 3BA chain cannot be used next to PPB's own bones ({}) - PPB's bones alone are written", a_rig.actorId,
                                 a_rig.actorName, why);
            }

            a_rig.ownSkin = ownSkin;
            a_rig.layoutB = ownSkin && !sides.empty() && !sides[0].lay.empty();
            const float scale = sides[0].node->world.scale;
            if (scale <= 0.01f) return Fail(a_rig, fmt::format("her chest is hidden (scale {:.3f})", scale));
            for (auto& sd : sides)
                if (std::abs(sd.node->world.scale - scale) > 0.01f * scale) return Fail(a_rig, "her two breast nodes have different scales");

            std::uint16_t owner = 0;
            std::uint32_t mask  = 0;
            std::string   excl;
            a_rig.excludeNodes.clear();
            for (const auto& e : def->excludes) {
                const auto f = byName.find(e);
                bool inWorld = false;
                const std::uint32_t word = f == byName.end() ? 0u : WordOfBodyOn(f->second, &inWorld);
                if (f != byName.end()) a_rig.excludeNodes.emplace_back(f->second);
                if (!word) { excl += fmt::format(" '{}' (no ragdoll body)", e); continue; }
                const std::uint32_t part = (word >> 8) & 0x1F;
                mask |= 1u << part;
                if (!owner) { owner = static_cast<std::uint16_t>(word >> 16); a_rig.ownerNode.reset(f->second); }
                excl += fmt::format(" '{}' = part {}{}", e, part, inWorld ? "" : " (not in the world now)");
            }

            if (!owner)
                Walk(a_root, a_clone, [&](RE::NiAVObject* o) {
                    if (owner) return;
                    const std::uint32_t w = WordOfBodyOn(o, nullptr);
                    const std::uint32_t layer = w & 0x7F;
                    if (w && (layer == 8 || layer == 32 || layer == 33)) { owner = static_cast<std::uint16_t>(w >> 16); a_rig.ownerNode.reset(o); }
                });

            std::uint32_t armUpper = 0, armLow = 0;
            int armFound = 0;
            for (int k = 0; k < 6; ++k) {
                const auto f = byName.find(kArmNodes[k]);
                const std::uint32_t w = f == byName.end() ? 0u : WordOfBodyOn(f->second, nullptr);
                const std::uint32_t layer = w & 0x7F;
                if (!w || !(layer == 8 || layer == 32 || layer == 33) || static_cast<std::uint16_t>(w >> 16) != owner) continue;
                (k < 2 ? armUpper : armLow) |= 1u << ((w >> 8) & 0x1F);
                ++armFound;
            }
            const bool armFromHer = armFound == 6 && (armUpper & armLow) == 0 && !(armUpper & mask) && !(armLow & mask);
            if (!armFromHer) { armUpper = kArmUpperDefault; armLow = kArmLowDefault; }
            a_rig.armUpper = armUpper;
            a_rig.armLow   = armLow;
            a_rig.armLog   = armFromHer ? std::string("from her ragdoll") : fmt::format("the DEFAULT layout ({} of 6 arm bodies of her group resolved)", armFound);

            std::uint32_t legs = 0;
            int legFound = 0;
            for (int k = 0; k < 6; ++k) {
                const auto f = byName.find(kLegNodes[k]);
                const std::uint32_t w = f == byName.end() ? 0u : WordOfBodyOn(f->second, nullptr);
                const std::uint32_t layer = w & 0x7F;
                if (!w || !(layer == 8 || layer == 32 || layer == 33) || static_cast<std::uint16_t>(w >> 16) != owner) continue;
                legs |= 1u << ((w >> 8) & 0x1F);
                ++legFound;
            }
            const bool legFromHer = legFound == 6 && !(legs & (armUpper | armLow | mask));
            a_rig.legMask = legFromHer ? legs : kLegDefault;
            a_rig.armLog += legFromHer ? std::string(", legs from her ragdoll") : fmt::format(", legs the DEFAULT layout ({} of 6 resolved)", legFound);

            static std::unordered_set<RE::FormID> tabled;
            if (tabled.insert(a_rig.actorId).second && tv.log >= 1.f) {
                std::string tab;
                int nb = 0;
                Walk(a_root, a_clone, [&](RE::NiAVObject* o) {
                    bool in = false;
                    const std::uint32_t w = WordOfBodyOn(o, &in);
                    if (!w) return;
                    ++nb;
                    tab += fmt::format(" [{}: layer {} part {} group {:04X}{}]", o->name.c_str(), w & 0x7F, (w >> 8) & 0x1F, w >> 16, in ? "" : " OUT");
                });
                logger::info("HSB RAGDOLL {:08X} '{}': {} bodies:{}", a_rig.actorId, a_rig.actorName, nb, tab);
            }

            std::array<Placement, 2> place{};
            std::string readSrc;

            const BreastFitJob::JobOut* bfwOut = nullptr;
            if (a_bfwMode == 1) {
                WcAsyncCapture(a_rig, a_actor, sides, rowsOn, rowsLvl, tv, a_pend->wcIn);
                return BfwPost(a_rig, a_root, a_clone, sides, chain, bodyShape, rowsOn, *a_pend);
            }
            if (a_bfwMode == 2) {
                if (!BfwSameBody(*a_pend, a_rig, chain, bodyShape, rowsOn, sides.size()))
                    return Fail(a_rig, "her body changed while her fit ran on the worker - she is measured again");
                readSrc = a_pend->readSrc;
                PlaceApply(a_rig, sides, a_pend->m, a_pend->job->in, a_pend->job->out, place);
                bfwOut = &a_pend->job->out;
            } else
                Place(a_rig, a_root, a_clone, sides, place, readSrc);
            const int   mode      = tv.sbConeMode >= -0.5f ? (tv.sbConeMode >= 0.5f ? 1 : 0) : def->coneMode;
            const float clothCone = ClothConeOf(tv, a_rig.cloth);
            const float ang = def->xmlAngLimit, slide = def->xmlSlideU, star = def->xmlStarAng;
            auto linkCone = [&](float a_lever) { return mode ? ang + std::atan(slide / (std::max)(0.1f, a_lever)) : ang; };
            std::string fitLog;

            std::string coreLog[2];
            RE::NiAVObject* spine2 = nullptr;

            const bool capOn = tv.sbCapPublish >= 0.5f && !rowsOn;
            PubCap      capNew;
            std::string capLog, capOffLog;
            bool        capFrameOk = false, capRejected = false;
            float       capP[3]{}, capR[9]{};
            if (capOn) {
                bool poseOk = false;
                {
                    WorldReadLock lock(world);
                    poseOk = GrabDiag::SlotBodyPoseU(a_actor, 6, capP, capR);
                }
                bool finite = poseOk;
                for (float x : capP) finite &= std::isfinite(x);
                for (float x : capR) finite &= std::isfinite(x);
                auto* s2 = Spine2Above(sides[0].node.get());
                if (!finite) {
                    capOffLog = "no readable ragdoll body on her spine2";
                } else if (!s2) {
                    capOffLog = "no 'NPC Spine2 [Spn2]' above her breast node";
                } else {
                    const auto& nt = s2->world;
                    float NR[9], t[3], Rnb[9];
                    RotFromNi(nt.rotate, NR);
                    const float d[3] = { capP[0] - nt.translate.x, capP[1] - nt.translate.y, capP[2] - nt.translate.z };
                    MulVecT(NR, d, t);
                    for (float& x : t) x /= (std::max)(1e-4f, nt.scale);
                    MulRotT(NR, capR, Rnb);
                    const float turn = std::acos(std::clamp(0.5f * (Rnb[0] + Rnb[4] + Rnb[8] - 1.f), -1.f, 1.f)) * 57.2958f;
                    const float mag = std::sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);

                    std::string verdict;
                    if (mag >= 2.f && mag <= 8.f && turn < 20.f) {
                        capFrameOk = true;
                        verdict = "a rest pose (2-8 u, < 20 deg) - accepted";
                    } else {
                        capRejected = true;
                        verdict = fmt::format("REJECTED: {:.2f} u / {:.1f} deg from her spine2 node is not a rest pose (2-8 u and < 20 deg expected: "
                                              "pushed, ragdolled or held right now?) - her last capsules stay", mag, turn);
                    }
                    capOffLog = fmt::format("node->body offset ({:.2f} {:.2f} {:.2f}) u at scale 1 = {:.2f} u, turned {:.1f} deg - {}", t[0], t[1], t[2], mag, turn, verdict);
                }
            }

            BreastFit::Topology   topoT{};
            BreastFit::TopoFit    topoF[2]{};
            BreastFit::TopoShapes topoS[2]{};
            bool                  topoB = false;
            int                   topoWk = 0, topoMn = 0;
            if (a_rig.layoutB) {
                std::string why;
                const int   strutAsk = std::clamp(static_cast<int>(tv.sbStrutStage + 0.5f), 0, kStages);
                const float out5[5]  = { ObjectHold::SbLayoutSkinOut(0), ObjectHold::SbLayoutSkinOut(1), ObjectHold::SbLayoutSkinOut(2), ObjectHold::SbLayoutSkinOut(3),
                                         ObjectHold::SbLayoutSkinOut(0) };

                if (!ObjectHold::SbLayoutShellsOn()) why = "sbLayoutShells 0";
                else if (strutAsk > 0) why = fmt::format("sbStrutStage {} (the support bars use bodies 26-29 = the skirt's)", strutAsk);
                else if (sides.size() != 2) why = "she has not 2 breasts";
                else {
                    topoT = BreastFit::TopoB();
                    for (int s = 0; s < 2 && why.empty(); ++s) {
                        const auto& sd = sides[s];
                        const int   ms = sd.def->side == 'R' ? 1 : 0;
                        if (sd.lay.size() != 28) why = fmt::format("her {} breast holds {} layout-B bones (28 needed)", sd.def->side, sd.lay.size());
                        for (int jj = 1; jj < 29 && why.empty(); ++jj) {
                            OwnSkin::LayoutBone lb;
                            if (!OwnSkin::LayoutBoneOf(ms, jj, lb)) why = "the layout-B bone table is not there";
                            else if (!topoT.shell(lb.body) || lb.body == 0 || topoT.ring[lb.body] != lb.ring || std::abs(topoT.sig[lb.body] - lb.sig) > 1e-4)
                                why = fmt::format("'{}' (body {} ring {} angle {:.3f}) is not a shell of the plan", lb.name ? lb.name : "?", lb.body, lb.ring, lb.sig);
                        }
                        if (!why.empty()) break;
                        if (place[s].pts.empty()) { why = fmt::format("her {} breast's skin was not read (the default body)", sd.def->side); break; }

                        const BreastFitJob::SideOut* wo = nullptr;
                        if (bfwOut && a_pend && a_pend->job && bfwOut->side[s].topoRan) {
                            const auto& ji  = a_pend->job->in;
                            const auto  eqf = [](float a_x, float a_y) { return std::memcmp(&a_x, &a_y, sizeof(float)) == 0; };
                            bool        same = ji.topoWant && eqf(ji.sbBaseRise, tv.sbBaseRise) && eqf(ji.sbShellRadius, tv.sbShellRadius) &&
                                        eqf(ji.sbSphereOverlap, tv.sbSphereOverlap) && eqf(ji.sbNippleScale, tv.sbNippleScale) && ji.side[s].roots == sd.def->roots;
                            for (int r = 0; r < 5; ++r) same = same && eqf(ji.topoOut5[r], out5[r]);
                            if (same) wo = &bfwOut->side[s];
                        }
                        if (wo) {
                            topoF[s] = wo->topoF;
                            ++topoWk;
                        } else {
                            topoF[s] = BreastFit::FindSkinPointsTopo(place[s].pts, place[s].skin[0], sd.def->roots, topoT, tv.sbBaseRise);
                            ++topoMn;
                        }
                        if (!topoF[s].ok) { why = fmt::format("her {} breast's layout-B fit failed: {}", sd.def->side, topoF[s].why); break; }
                        topoS[s] = wo ? wo->topoS : BreastFit::LayoutTopo(topoF[s], topoT, place[s].pts, tv.sbShellRadius, tv.sbSphereOverlap, tv.sbNippleScale, out5);
                        if (TestSeq::Running())
                            logger::info("HSB BFW TOPO PARITY {:08X} '{}' {}: the layout-B fit {:016X} ({})", a_rig.actorId, a_rig.actorName, sd.def->side,
                                         BreastFitJob::HashTopo(topoF[s], topoS[s]), wo ? "the WORKER's fit" : "the MAIN thread's fit");
                        for (int i = 0; i < kAllBodies && why.empty(); ++i) {
                            if (!topoT.shell(i)) continue;
                            bool fin = std::isfinite(topoS[s].radius[i]) && topoS[s].radius[i] > 0.f;
                            for (int k = 0; k < 3; ++k)
                                fin = fin && std::isfinite(topoS[s].centre[i][k]) && std::isfinite(topoF[s].start[i][k]) && std::isfinite(topoF[s].root[i][k]);
                            if (!fin) why = fmt::format("her {} breast's shell {} is not a number", sd.def->side, LayName(i));
                        }
                    }
                }
                topoB = why.empty();
                if (topoWk + topoMn)
                    ownRcpt += fmt::format(" | the layout-B fit: {} breast(s) on PPB's breast-fit WORKER, {} on the main thread{}", topoWk, topoMn,
                                           topoMn ? (bfwOut ? " (a number changed since the read)" : " (sbFitWorker 0 or the worker off)") : "");
                ownRcpt += topoB ? fmt::format(" | LAYOUT B PIECES (sbLayoutShells 1): the 10 / 8 / 6 + 4 shells of her layout-B bones (29 per breast, the skirt on bodies 26-29, "
                                               "no support bars), each D / M / F / K bone on ITS OWN shell, the A / B / C bones in her 3D blended from them; stick-out base {:.2f} / middle {:.2f} "
                                               "/ front {:.2f} / nipple {:.2f} / skirt {:.2f} u; his depth dials {} - see HSB LAYOUT / HSB SKINGAP",
                                               out5[0], out5[1], out5[2], out5[3], out5[4],
                                               ObjectHold::SbLayoutDepthDialsOn() ? "ON TOP (sbLayoutDepthDials 1)" : "OFF (sbLayoutDepthDials 0)")
                                 : fmt::format(" | LAYOUT B: today's 8 / 8 / 8 shells, her layout-B bones blended from them (B76) - {}", why);
                if (topoB) {
                    const int   bm  = Ini::FeatureBreastModel();
                    const bool  s1k = ObjectHold::SbMassModel() == 1;
                    const bool  clk = !s1k && ObjectHold::SbClassicOn();
                    const float rod = ObjectHold::SbNipRodS();
                    const int   jm  = ObjectHold::SbNipRodJoint();
                    ownRcpt += fmt::format(" | THE BREAST MODEL ON THE LAYOUT-B PIECES (B77; iBreastModel {} = {}): layout B REPLACED today's 8 / 8 / 8 strand pieces{} | the "
                                           "nipple: {} | Classic: {} | S1F: {}",
                                           bm, bm == 1 ? "SOFT" : bm == 2 ? "STIFF" : "today's / none", s1k && !ObjectHold::SbMassLayBOn() ? " and S1F" : "",
                                           rod > 0.f ? fmt::format("HIS LONG NIPPLE KEPT (sbNipRod x S {:.2f}, its deep joint {} - HSB NIPROD says how it was built)", rod,
                                                                   jm == 1 ? "on the nearest BASE piece D1-D10" : jm == 2 ? "on the core" : "none (sbNipRodJoint 0)")
                                                     : std::string("layout B's own ball nipple (sbNipRod 0)"),
                                           clk ? "KEPT (sbClassic 1): its ties on N + D1-D10 + M1-M8 + F1-F6 (25 of the 29 pieces; the skirt K1-K4 NOT tied - Classic holds 25 "
                                                 "ties), its box, caps and core damping as built - see HSB CLASSIC"
                                               : s1k ? "waits for sbMassModel 0 (as before)" : "off (sbClassic 0)",
                                           s1k && ObjectHold::SbMassLayBOn() ? "ASKED on the layout-B pieces (B110, sbMassLayB 1) - its counts per breast stand at the end of this line" :
                                           s1k ? "NOT BUILT on the layout-B pieces (sbMassModel 1: its shells-as-balls would change the pieces' shapes; its ties, leashes, root ties "
                                                 "and per-ring keys count today's 25 bodies 8 / 8 / 8; the skirt has no slot) - today's springs on them"
                                               : "off (sbMassModel 0)");
                }
            }
            std::string wcFitTxt[2];

            struct MirrorKeep {
                bool          have{ false };
                int           n{ 0 }, q[3]{};
                wcfit::RowFit rf[3];
                float         bindT[3]{}, bindR[9]{};
            } mirrorKeep;
            for (int s = 0; s < 2; ++s) {
                auto& sd = sides[s];
                const auto& bd = *sd.def;

                const float coreFallback = bd.defCoreD > 0.f ? bd.defCoreD : 0.55f * place[s].H;
                const auto shp = bfwOut ? bfwOut->side[s].shp
                                        : BreastFit::Layout(place[s].skin, place[s].normal, bd.roots, tv.sbShellRadius, 0.5f * tv.sbShellLength, place[s].pts,
                                                            tv.sbCoreFrac, coreFallback, tv.sbSphereOverlap, tv.sbNippleScale);
                if (TestSeq::Running())
                    logger::info("HSB BFW PARITY {:08X} '{}' {}: placement + shapes {:016X} ({})", a_rig.actorId, a_rig.actorName, bd.side,
                                 BreastFitJob::Hash(place[s], shp), bfwOut ? "the WORKER's fit" : "the MAIN thread's fit");
                for (int i = 0; i < kBodies; ++i) {
                    sd.centre[i] = shp.centre[i];
                    sd.axis[i]   = shp.axis[i];
                    sd.radius[i] = shp.radius[i];
                    sd.half[i]   = shp.half[i];
                }
                sd.centre[kCore] = shp.core;
                sd.axis[kCore]   = { 0.f, 0.f, 0.f };
                sd.radius[kCore] = shp.coreR;
                sd.half[kCore]   = 0.f;

                sd.topoB = topoB;
                if (topoB) {
                    sd.topo = topoT;
                    for (int i = 0; i < kAllBodies; ++i) {
                        if (!topoT.shell(i)) continue;
                        sd.centre[i] = topoS[s].centre[i];
                        sd.axis[i]   = { 0.f, 0.f, 0.f };
                        sd.radius[i] = topoS[s].radius[i];
                        sd.half[i]   = 0.f;
                        sd.twinOf[i] = BreastFit::TopoClassicTwin(topoT, i);
                    }
                    BreastFit::TopoArcWeights(topoT, sd.arcW.data());
                    sd.nTip = BreastFit::TopoRing(topoT, BreastFit::kRingTip, sd.tipI);
                }

                std::string depthLog;
                if (sd.topoB) {
                    if (ObjectHold::SbLayoutDepthDialsOn()) {
                        float dial[3][8];
                        for (int st = 0; st < kStages; ++st)
                            for (int k = 0; k < kStrands; ++k) dial[st][k] = Tuning::DepthOf(tv, st, k);
                        const V3 nw = ChestWallNormal(bd.roots, place[s].skin[0]);
                        for (int i = 1; i < kAllBodies; ++i) {
                            if (!sd.topo.shell(i)) continue;
                            const float dd = BreastFit::TopoDepthAt(sd.topo, i, dial);
                            if (dd == 0.f || !std::isfinite(dd)) continue;
                            for (int q = 0; q < 3; ++q) sd.centre[i][q] -= dd * nw[q];
                            depthLog += fmt::format("{}{} {:+.2f}", depthLog.empty() ? "" : ", ", LayName(i), dd);
                        }
                        if (!depthLog.empty()) depthLog = "his dials ON TOP of the stick-out (sbLayoutDepthDials 1), each layout-B shell at its own angle: " + depthLog;
                    } else
                        depthLog = "his dials OFF under the layout-B shells (sbLayoutDepthDials 0) - the stick-out alone";
                } else
                {
                    const V3 nw = ChestWallNormal(bd.roots, place[s].skin[0]);
                    for (int st = 0; st < kStages; ++st)
                        for (int k = 0; k < kStrands; ++k) {
                            const float dd = Tuning::DepthOf(tv, st, k);
                            if (dd == 0.f) continue;
                            const int i = BreastFit::BodyIndex(k, st);
                            for (int q = 0; q < 3; ++q) sd.centre[i][q] -= dd * nw[q];
                            depthLog += fmt::format("{}sbDepth{}{} {:+.2f} (body {})", depthLog.empty() ? "" : ", ", Tuning::DepthRingName(st),
                                                    Tuning::DepthDirName(k), dd, i);
                        }
                }

                const BFrame bf = FrameOf(place[s], bd.roots, sd.upA);
                sd.layer1Log.clear();
                sd.offMask = 0;
                for (int i = 0; i < kBodies; ++i) {
                    const float up = tv.sphUp[i], ou = tv.sphOut[i], fw = tv.sphFwd[i], rr = tv.sphR[i];
                    if (tv.sphOff[i] >= 0.5f) sd.offMask |= 1u << i;
                    if (!bf.ok || (up == 0.f && ou == 0.f && fw == 0.f && rr == 0.f)) continue;
                    for (int q = 0; q < 3; ++q) sd.centre[i][q] += (up * bf.u[q] + ou * bf.o[q] + fw * bf.d[q]) * 0.01f * bf.S;
                    if (rr != 0.f) sd.radius[i] = (std::max)(0.1f, sd.radius[i] * (1.f + 0.01f * rr));
                    sd.layer1Log += fmt::format("{}{:02} ({}): up {:+g} out {:+g} fwd {:+g} % S, r {:+g} %", sd.layer1Log.empty() ? "" : ", ", i,
                                                i == 0 ? std::string("nipple") : fmt::format("strand {} stage {}", BreastFit::StrandOf(i) + 1, BreastFit::StageOf(i) + 1),
                                                up, ou, fw, rr);
                }
                for (int i = 0; i < kBodies; ++i)
                    if (sd.offMask & (1u << i)) sd.layer1Log += fmt::format("{}{:02} OFF (collides with nothing)", sd.layer1Log.empty() ? "" : ", ", i);
                if (sd.topoB && !sd.layer1Log.empty())
                    sd.layer1Log += " | (LAYOUT-B shells: the edits act by BODY number - 01-10 = D1-D10, 11-18 = M1-M8, 19-24 = F1-F6; the skirt K1-K4 (26-29) takes none; "
                                    "the 'strand / stage' names above are today's)";

                sd.back.fill(V3{ 0.f, 0.f, 0.f });
                sd.shellCapLog.clear();
                if (sd.topoB) {
                    const float backU[2]  = { tv.sbShellBackBase, tv.sbShellBackMid };
                    const float inU[2]    = { tv.sbShellInBase, tv.sbShellInMid };
                    const float pivF[2]   = { tv.sbShellPivotBase, tv.sbShellPivotMid };
                    const char* ringNm[2] = { "base ring + skirt", "middle ring" };
                    for (int st = 0; st < 2; ++st) {
                        if (!(backU[st] > 0.f)) continue;
                        if (!bf.ok) {
                            sd.shellCapLog += fmt::format("{}{}: no breast frame ({}) - balls kept", sd.shellCapLog.empty() ? "" : " | ", ringNm[st], bf.why);
                            continue;
                        }
                        float lmin = 1e9f, lmax = 0.f;
                        int   nc = 0;
                        for (int i = 1; i < kAllBodies; ++i) {
                            if (BreastFit::TopoStage(sd.topo, i) != st) continue;
                            const V3& c = sd.centre[i];
                            const V3 v{ c[0] - bf.Bc[0], c[1] - bf.Bc[1], c[2] - bf.Bc[2] };
                            const float along = v[0] * bf.d[0] + v[1] * bf.d[1] + v[2] * bf.d[2];
                            V3 rin{ -(v[0] - along * bf.d[0]), -(v[1] - along * bf.d[1]), -(v[2] - along * bf.d[2]) };
                            const float rl = std::sqrt(rin[0] * rin[0] + rin[1] * rin[1] + rin[2] * rin[2]);
                            for (float& x : rin) x = rl > 1e-4f ? x / rl : 0.f;
                            for (int q = 0; q < 3; ++q) sd.back[i][q] = -backU[st] * bf.d[q] + inU[st] * rin[q];
                            const float L = std::sqrt(sd.back[i][0] * sd.back[i][0] + sd.back[i][1] * sd.back[i][1] + sd.back[i][2] * sd.back[i][2]);
                            lmin = (std::min)(lmin, L);
                            lmax = (std::max)(lmax, L);
                            ++nc;
                        }
                        sd.shellCapLog += fmt::format("{}{}: {} capsules {:.1f} u back + {:.1f} u toward her breast axis (length {:.2f}-{:.2f} u), "
                                                      "turning {:.0f} % of the way from today's pivot to the back end (sbShellPivot{})",
                                                      sd.shellCapLog.empty() ? "" : " | ", ringNm[st], nc, backU[st], inU[st], lmin, lmax,
                                                      100.f * std::clamp(pivF[st], 0.f, 1.f), st == 0 ? "Base" : "Mid");
                    }
                } else
                {
                    const float backU[2]  = { tv.sbShellBackBase, tv.sbShellBackMid };
                    const float inU[2]    = { tv.sbShellInBase, tv.sbShellInMid };
                    const float pivF[2]   = { tv.sbShellPivotBase, tv.sbShellPivotMid };
                    const char* ringNm[2] = { "base", "middle" };
                    for (int st = 0; st < 2; ++st) {
                        if (!(backU[st] > 0.f)) continue;
                        if (!bf.ok) {
                            sd.shellCapLog += fmt::format("{}{} ring: no breast frame ({}) - balls kept", sd.shellCapLog.empty() ? "" : " | ", ringNm[st], bf.why);
                            continue;
                        }
                        float lmin = 1e9f, lmax = 0.f;
                        for (int k = 0; k < kStrands; ++k) {
                            const int i = BreastFit::BodyIndex(k, st);
                            const V3& c = sd.centre[i];
                            const V3 v{ c[0] - bf.Bc[0], c[1] - bf.Bc[1], c[2] - bf.Bc[2] };
                            const float along = v[0] * bf.d[0] + v[1] * bf.d[1] + v[2] * bf.d[2];
                            V3 rin{ -(v[0] - along * bf.d[0]), -(v[1] - along * bf.d[1]), -(v[2] - along * bf.d[2]) };
                            const float rl = std::sqrt(rin[0] * rin[0] + rin[1] * rin[1] + rin[2] * rin[2]);
                            for (float& x : rin) x = rl > 1e-4f ? x / rl : 0.f;
                            for (int q = 0; q < 3; ++q) sd.back[i][q] = -backU[st] * bf.d[q] + inU[st] * rin[q];
                            const float L = std::sqrt(sd.back[i][0] * sd.back[i][0] + sd.back[i][1] * sd.back[i][1] + sd.back[i][2] * sd.back[i][2]);
                            lmin = (std::min)(lmin, L);
                            lmax = (std::max)(lmax, L);
                        }
                        sd.shellCapLog += fmt::format("{}{} ring: 8 capsules {:.1f} u back + {:.1f} u toward her breast axis (length {:.2f}-{:.2f} u), "
                                                      "turning {:.0f} % of the way from today's pivot to the back end (sbShellPivot{})",
                                                      sd.shellCapLog.empty() ? "" : " | ", ringNm[st], backU[st], inU[st], lmin, lmax,
                                                      100.f * std::clamp(pivF[st], 0.f, 1.f), st == 0 ? "Base" : "Mid");
                    }
                }

                sd.nrDirOk = false;
                if (ObjectHold::SbNipRodS() > 0.f && bf.ok) {
                    sd.nrDir   = bf.d;
                    sd.nrS     = bf.S;
                    sd.nrDirOk = true;
                }

                sd.softW.fill(0.f);
                for (float& x : sd.softStrand) x = 0.f;
                if (bf.ok) {
                    const float tipF = ObjectHold::SbSoftTip();
                    for (int k = 0; k < kStrands; ++k) {
                        float v[3] = { bd.roots[k][0] - bf.c0[0], bd.roots[k][1] - bf.c0[1], bd.roots[k][2] - bf.c0[2] };
                        const float al = v[0] * bf.d[0] + v[1] * bf.d[1] + v[2] * bf.d[2];
                        for (int q = 0; q < 3; ++q) v[q] -= al * bf.d[q];
                        const float nv = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
                        if (!(nv > 1e-4f)) continue;
                        const float cu = (v[0] * bf.u[0] + v[1] * bf.u[1] + v[2] * bf.u[2]) / nv;
                        const float co = (v[0] * bf.o[0] + v[1] * bf.o[1] + v[2] * bf.o[2]) / nv;
                        const float sw = std::clamp((std::max)((std::max)(0.f, -cu), (std::max)(0.f, co) * (1.f - (std::max)(0.f, cu))), 0.f, 1.f);
                        if (!std::isfinite(sw)) continue;
                        sd.softStrand[k] = sw;
                        for (int st = 0; st < kStages; ++st) sd.softW[BreastFit::BodyIndex(k, st)] = st == 2 ? sw * tipF : sw;
                    }
                }
                if (sd.topoB) {
                    sd.softW.fill(0.f);
                    if (bf.ok) {
                        const float tipF = ObjectHold::SbSoftTip();
                        for (int i = 1; i < kAllBodies; ++i) {
                            if (!sd.topo.shell(i)) continue;
                            const V3& rt = topoF[s].root[i];
                            float v[3] = { rt[0] - bf.c0[0], rt[1] - bf.c0[1], rt[2] - bf.c0[2] };
                            const float al = v[0] * bf.d[0] + v[1] * bf.d[1] + v[2] * bf.d[2];
                            for (int q = 0; q < 3; ++q) v[q] -= al * bf.d[q];
                            const float nv = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
                            if (!(nv > 1e-4f)) continue;
                            const float cu = (v[0] * bf.u[0] + v[1] * bf.u[1] + v[2] * bf.u[2]) / nv;
                            const float co = (v[0] * bf.o[0] + v[1] * bf.o[1] + v[2] * bf.o[2]) / nv;
                            const float sw = std::clamp((std::max)((std::max)(0.f, -cu), (std::max)(0.f, co) * (1.f - (std::max)(0.f, cu))), 0.f, 1.f);
                            if (!std::isfinite(sw)) continue;
                            sd.softW[i] = BreastFit::TopoStage(sd.topo, i) == 2 ? sw * tipF : sw;
                        }
                    }
                }
                sd.softGapN = sd.softGapFloored = sd.softLinkN = 0;
                sd.softGapMaxU = sd.softGapTotU = sd.softLinkMin = sd.softLinkMax = 0.f;
                sd.ballC.clear(); sd.ballR.clear(); sd.ballOf.clear(); sd.ballG.clear();
                sd.ballDropped = 0;
                sd.ballWhy.clear();
                sd.ballS   = place[s].H;
                sd.ballGap = 0.f;
                if (tv.sbBall < 0.5f) {
                    sd.ballWhy = "sbBall 0";
                } else if (!(sd.ballS > 0.5f)) {
                    sd.ballWhy = fmt::format("her depth reads {:.2f} u", sd.ballS);
                } else if (!bf.ok) {
                    sd.ballWhy = fmt::format("her breast frame is unreadable ({})", bf.why);
                } else {
                    const LocGaps G2 = L2Gaps(tv);
                    const float   softU = ObjectHold::SbSoftUnder(), softG = ObjectHold::SbSoftGapS();
                    if (sd.topoB)
                        for (int i = 0; i < kAllBodies; ++i) {
                            if (!sd.topo.shell(i)) continue;
                            const bool ed = i < kBodies;
                            if (ed && tv.ballOff[i] >= 0.5f) { ++sd.ballDropped; continue; }
                            const float frac = (std::max)(0.f, (i == 0 ? G2.front : LocFrac(bf, sd.centre[i], G2)) + (ed ? 0.01f * tv.ballGap[i] : 0.f));
                            float       rc   = sd.radius[i] - frac * sd.ballS;
                            float       fOut = frac;
                            const float extra = softU * softG * sd.softW[i];
                            if (extra > 0.f && std::isfinite(extra) && rc >= tv.sbBallMinChildU) {
                                const float rcS = sd.radius[i] - (frac + extra) * sd.ballS;
                                if (rcS >= tv.sbBallMinChildU) rc = rcS;
                                else {
                                    rc = tv.sbBallMinChildU;
                                    ++sd.softGapFloored;
                                }
                                fOut = (sd.radius[i] - rc) / sd.ballS;
                                ++sd.softGapN;
                                sd.softGapMaxU = (std::max)(sd.softGapMaxU, (fOut - frac) * sd.ballS);
                                sd.softGapTotU = (std::max)(sd.softGapTotU, fOut * sd.ballS);
                            }
                            if (!(rc >= tv.sbBallMinChildU)) { ++sd.ballDropped; continue; }
                            sd.ballC.push_back(sd.centre[i]);
                            sd.ballR.push_back(rc);
                            sd.ballOf.push_back(i);
                            sd.ballG.push_back(fOut);
                            sd.ballGap += fOut * sd.ballS;
                        }
                    else
                    for (int i = 0; i < kBodies; ++i) {
                        if (tv.ballOff[i] >= 0.5f) { ++sd.ballDropped; continue; }
                        const float frac = (std::max)(0.f, (i == 0 ? G2.front : LocFrac(bf, sd.centre[i], G2)) + 0.01f * tv.ballGap[i]);
                        float       rc   = sd.radius[i] - frac * sd.ballS;
                        float       fOut = frac;

                        const float extra = softU * softG * sd.softW[i];
                        if (extra > 0.f && std::isfinite(extra) && rc >= tv.sbBallMinChildU) {
                            const float rcS = sd.radius[i] - (frac + extra) * sd.ballS;
                            if (rcS >= tv.sbBallMinChildU) rc = rcS;
                            else {
                                rc = tv.sbBallMinChildU;
                                ++sd.softGapFloored;
                            }
                            fOut = (sd.radius[i] - rc) / sd.ballS;
                            ++sd.softGapN;
                            sd.softGapMaxU = (std::max)(sd.softGapMaxU, (fOut - frac) * sd.ballS);
                            sd.softGapTotU = (std::max)(sd.softGapTotU, fOut * sd.ballS);
                        }
                        if (!(rc >= tv.sbBallMinChildU)) { ++sd.ballDropped; continue; }
                        sd.ballC.push_back(sd.centre[i]);
                        sd.ballR.push_back(rc);
                        sd.ballOf.push_back(i);
                        sd.ballG.push_back(fOut);
                        sd.ballGap += fOut * sd.ballS;
                    }
                    if (!sd.ballC.empty()) sd.ballGap /= static_cast<float>(sd.ballC.size());
                    if (sd.ballC.size() < 3)
                        sd.ballWhy = fmt::format("only {} of 25 outer spheres are thicker than their gap + sbBallMinChildU {:.2f} u (3 needed)",
                                                 sd.ballC.size(), tv.sbBallMinChildU);
                }
                if (sd.ballWhy.empty()) {
                    V3 org{};
                    for (const auto& p : sd.ballC) for (int k = 0; k < 3; ++k) org[k] += p[k] / static_cast<float>(sd.ballC.size());
                    float bound = 0.f;
                    for (size_t q = 0; q < sd.ballC.size(); ++q) bound = (std::max)(bound, DistV(sd.ballC[q], org) + sd.ballR[q]);
                    sd.centre[kCore] = org;
                    sd.axis[kCore]   = { 0.f, 0.f, 0.f };
                    sd.radius[kCore] = bound;
                    sd.half[kCore]   = 0.f;
                }
                V3 c0{};
                for (const auto& r : bd.roots)
                    for (int k = 0; k < 3; ++k) c0[k] += r[k] / kStrands;

                float wholeSwing = 0.f;
                if (sd.topoB) {
                    const V3&   N  = sd.centre[0];
                    const float L  = (std::max)(0.5f, DistV(N, c0));
                    double      er = 0.0;
                    for (int k = 0; k < kStrands; ++k) er += ang * DistV(N, bd.roots[k]) / kStrands;
                    for (int i = 1; i < kAllBodies; ++i)
                        if (sd.arcW[i] > 0.f) er += (BreastFit::TopoStage(sd.topo, i) == 2 ? star : ang) * sd.arcW[i] * DistV(N, sd.centre[i]);
                    const double e = er + 3.0 * slide;
                    wholeSwing = static_cast<float>(std::atan((mode ? e : er) / L));
                } else
                {
                    const V3& N = sd.centre[0];
                    const float L = (std::max)(0.5f, DistV(N, c0));
                    double er = 0.0;
                    for (int k = 0; k < kStrands; ++k)
                        er += ang * (DistV(N, bd.roots[k]) + DistV(N, sd.centre[BreastFit::BodyIndex(k, 0)]) + DistV(N, sd.centre[BreastFit::BodyIndex(k, 1)])) +
                              star * DistV(N, sd.centre[BreastFit::BodyIndex(k, 2)]);
                    er /= kStrands;
                    const double e = er + 3.0 * slide;
                    wholeSwing = static_cast<float>(std::atan((mode ? e : er) / L));
                }

                const bool withBall = sd.ballWhy.empty();
                const bool nipplePinned = tv.sbNipplePinned >= 0.5f;
                sd.present.fill(false);
                for (int i = 0; i < kBodies; ++i) sd.present[i] = true;
                sd.present[kCore] = withBall;
                if (sd.topoB)
                    for (int i = kCore + 1; i < kAllBodies; ++i) sd.present[i] = sd.topo.shell(i);
                sd.links.clear();
                sd.extras.clear();
                auto addLink = [&](int a, int b, int type) {
                    sd.links.push_back({ a, b, type, V3{ sd.centre[b][0] - sd.centre[a][0], sd.centre[b][1] - sd.centre[a][1], sd.centre[b][2] - sd.centre[a][2] } });
                };
                const bool ringJoints = tv.sbRingJoints >= 0.5f;
                if (sd.topoB) {
                    int       ra[32], rb[32];
                    const int nr = BreastFit::TopoRingRods(sd.topo, 3, ra, rb);
                    for (int q = 0; q < nr; ++q) {
                        if (ringJoints) sd.extras.push_back({ ra[q], rb[q], 0 });
                        else addLink(ra[q], rb[q], 0);
                    }
                } else
                for (int st = 0; st < kStages; ++st)
                    for (int k = 0; k < kStrands; ++k) {
                        const int a = BreastFit::BodyIndex(k, st), b = BreastFit::BodyIndex((k + 1) % kStrands, st);
                        if (ringJoints) sd.extras.push_back({ a, b, 0 });
                        else addLink(a, b, 0);
                    }

                const bool starJoints = tv.sbStarJoints >= 0.5f;
                if (sd.topoB) {
                    for (int k = 0; starJoints && k < sd.nTip; ++k) sd.extras.push_back({ sd.tipI[k], 0, 1 });
                } else
                for (int k = 0; starJoints && k < kStrands; ++k) sd.extras.push_back({ BreastFit::BodyIndex(k, kStages - 1), 0, 1 });

                for (auto& x : sd.extras) x.cone = std::clamp(kExtraCone * tv.sbConeMult * clothCone, 0.05f, 1.5f);

                const int ringsOn = std::clamp(static_cast<int>(tv.sbRingLinkRings + 0.5f), 0, kStages);
                if (sd.topoB) {

                    if (tv.sbRingLinks >= 0.5f) {
                        int       ra[32], rb[32];
                        const int nr = BreastFit::TopoRingRods(sd.topo, ringsOn, ra, rb);
                        for (int q = 0; q < nr; ++q) sd.extras.push_back({ ra[q], rb[q], 5 });
                    }
                    if (tv.sbStarLinks >= 0.5f)
                        for (int k = 0; k < sd.nTip; ++k) sd.extras.push_back({ sd.tipI[k], 0, 6 });
                } else {
                if (tv.sbRingLinks >= 0.5f)
                    for (int st = kStages - ringsOn; st < kStages; ++st)
                        for (int k = 0; k < kStrands; ++k)
                            sd.extras.push_back({ BreastFit::BodyIndex(k, st), BreastFit::BodyIndex((k + 1) % kStrands, st), 5 });
                if (tv.sbStarLinks >= 0.5f)
                    for (int k = 0; k < kStrands; ++k) sd.extras.push_back({ BreastFit::BodyIndex(k, kStages - 1), 0, 6 });
                }
                for (auto& x : sd.extras)
                    if (x.type >= 5) x.rest = DistV(sd.centre[x.a], sd.centre[x.b]);
                sd.extras.erase(std::remove_if(sd.extras.begin(), sd.extras.end(), [](const Side::Extra& x) { return x.type >= 5 && x.rest < 0.05f; }),
                                sd.extras.end());
                sd.parent[0]     = -1;   sd.pivot[0]     = c0; sd.cone[0]     = wholeSwing;
                sd.parent[kCore] = -1;   sd.pivot[kCore] = c0; sd.cone[kCore] = wholeSwing;
                sd.jointed.fill(true);
                sd.jointed[0]     = nipplePinned;
                sd.jointed[kCore] = false;
                sd.twist.fill(def->xmlAngLimit * tv.sbTwistMult);

                const int strutStage = std::clamp(static_cast<int>(tv.sbStrutStage + 0.5f), 0, kStages);
                for (int q = 0; strutStage > 0 && q < kStruts; ++q) {
                    const int i = kStrutBase + q;
                    const int a = BreastFit::BodyIndex(q, strutStage - 1), b = BreastFit::BodyIndex(q + kStrands / 2, strutStage - 1);
                    const V3& ca = sd.centre[a];
                    const V3& cb = sd.centre[b];
                    V3 d{ cb[0] - ca[0], cb[1] - ca[1], cb[2] - ca[2] };
                    const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    if (len < 0.5f) continue;
                    for (float& v : d) v /= len;
                    sd.present[i] = true;
                    sd.centre[i]  = { 0.5f * (ca[0] + cb[0]), 0.5f * (ca[1] + cb[1]), 0.5f * (ca[2] + cb[2]) };
                    sd.axis[i]    = d;
                    sd.half[i]    = 0.5f * len;
                    sd.radius[i]  = (std::min)(tv.sbStrutRadius, 1.5f);
                    sd.parent[i]  = a;
                    sd.pivot[i]   = ca;
                    sd.cone[i]    = kStrutCone;
                    sd.twist[i]   = kStrutTwist;
                    sd.jointed[i] = true;
                    sd.extras.push_back({ i, b, 4, kStrutCone });
                }

                {
                    const float hs = ObjectHold::SbHoldSize(), hr = ObjectHold::SbHoldRefU(), S = place[s].H;
                    sd.holdS = std::isfinite(S) ? S : 0.f;
                    sd.holdH = 1.f;
                    if (hs > 0.f && std::isfinite(S) && S >= 0.5f) {
                        const float h = std::pow(std::clamp(S / hr, 0.5f, 1.f), hs);
                        if (std::isfinite(h) && h > 0.f && h < 1.f) sd.holdH = h;
                    }
                }
                const float holdH = sd.holdH;
                auto linkConeH = [&](float a_lever) { return mode ? ang + std::atan(slide * holdH / (std::max)(0.1f, a_lever)) : ang; };

                if (sd.topoB)

                    for (int i = 1; i < kAllBodies; ++i) {
                        if (!sd.topo.shell(i)) continue;
                        const int st = BreastFit::TopoStage(sd.topo, i);
                        sd.parent[i] = sd.topo.parent[i];
                        sd.pivot[i]  = sd.parent[i] < 0 ? topoF[s].start[i] : sd.centre[sd.parent[i]];
                        if (st < 2) {
                            const V3& bk = sd.back[i];
                            const float fr = std::clamp(st == 0 ? tv.sbShellPivotBase : tv.sbShellPivotMid, 0.f, 1.f);
                            if (fr > 0.f && (bk[0] != 0.f || bk[1] != 0.f || bk[2] != 0.f))
                                for (int q = 0; q < 3; ++q) sd.pivot[i][q] += fr * (sd.centre[i][q] + bk[q] - sd.pivot[i][q]);
                        }
                        sd.cone[i] = linkCone(DistV(sd.centre[i], sd.pivot[i])) * tv.sbStrandCone;
                        if (holdH < 1.f)
                            sd.cone[i] = st == 0 ? sd.cone[i] * holdH : linkConeH(DistV(sd.centre[i], sd.pivot[i])) * tv.sbStrandCone;
                    }
                else
                for (int k = 0; k < kStrands; ++k)
                    for (int st = 0; st < kStages; ++st) {
                        const int i = BreastFit::BodyIndex(k, st);
                        sd.parent[i] = st == 0 ? -1 : BreastFit::BodyIndex(k, st - 1);
                        sd.pivot[i]  = st == 0 ? place[s].base[k] : sd.centre[sd.parent[i]];

                        if (st < 2) {
                            const V3& bk = sd.back[i];
                            const float fr = std::clamp(st == 0 ? tv.sbShellPivotBase : tv.sbShellPivotMid, 0.f, 1.f);
                            if (fr > 0.f && (bk[0] != 0.f || bk[1] != 0.f || bk[2] != 0.f))
                                for (int q = 0; q < 3; ++q) sd.pivot[i][q] += fr * (sd.centre[i][q] + bk[q] - sd.pivot[i][q]);
                        }
                        sd.cone[i]   = linkCone(DistV(sd.centre[i], sd.pivot[i])) * tv.sbStrandCone;

                        if (holdH < 1.f)
                            sd.cone[i] = st == 0 ? sd.cone[i] * holdH : linkConeH(DistV(sd.centre[i], sd.pivot[i])) * tv.sbStrandCone;
                    }
                for (int i = 0; i < kAllBodies; ++i)
                    if (!IsStrut(i)) sd.cone[i] = std::clamp(sd.cone[i] * tv.sbConeMult * clothCone, 0.01f, 1.5f);
                if (sd.topoB)
                    for (int i = kCore + 1; i < kAllBodies; ++i) sd.cone[i] = std::clamp(sd.cone[i] * tv.sbConeMult * clothCone, 0.01f, 1.5f);

                if (sd.topoB && (sd.chain || sd.chainAlso))
                    for (int r = 0; r < 3; ++r) {
                        V3 c{};
                        for (int i = 1; i < kAllBodies; ++i)
                            if (sd.arcW[i] > 0.f && BreastFit::TopoStage(sd.topo, i) == r)
                                for (int k = 0; k < 3; ++k) c[k] += sd.arcW[i] * sd.centre[i][k];
                        if (r == 2)
                            for (int k = 0; k < 3; ++k) c[k] = (8.f * c[k] + sd.centre[0][k]) / 9.f;
                        sd.ringRestC[r] = c;
                    }
                else
                if (sd.chain || sd.chainAlso)
                    for (int r = 0; r < 3; ++r) {
                        V3 c{};
                        int nm = 0;
                        auto add = [&](int i) { for (int k = 0; k < 3; ++k) c[k] += sd.centre[i][k]; ++nm; };
                        for (int k = 0; k < kStrands; ++k) add(BreastFit::BodyIndex(k, r));
                        if (r == 2) add(0);
                        for (float& x : c) x /= static_cast<float>(nm);
                        sd.ringRestC[r] = c;
                    }

                const size_t n = sd.chain ? 0 : bd.writeOrder.size();
                sd.restItems.resize(n);
                sd.offsets.resize(n);
                for (size_t k = 0; k < n; ++k) {
                    const auto& bone = bd.bones[bd.writeOrder[k].boneIdx];
                    const auto& c = sd.centre[bd.writeOrder[k].body];
                    PoseFrom(bone.r, bone.t, sd.restItems[k]);
                    const float off[3] = { bone.t[0] - c[0], bone.t[1] - c[1], bone.t[2] - c[2] };
                    PoseFrom(bone.r, off, sd.offsets[k]);
                }
                if (sd.topoB) {

                    sd.itA.assign(n, 0);
                    sd.itB.assign(n, 0);
                    sd.itT.assign(n, 0.f);
                    sd.offB.resize(n);
                    for (size_t k = 0; k < n; ++k) {
                        const int cb = bd.writeOrder[k].body;
                        int       a = 0, b = 0;
                        float     t = 0.f;
                        if (cb > 0 && cb < kBodies) BreastFit::TopoBlendOf(sd.topo, BreastFit::StageOf(cb), static_cast<double>(BreastFit::StrandOf(cb)), a, b, t);
                        const auto& bone = bd.bones[bd.writeOrder[k].boneIdx];
                        const auto& ca   = sd.centre[a];
                        const auto& cbb  = sd.centre[b];
                        const float offA[3] = { bone.t[0] - ca[0], bone.t[1] - ca[1], bone.t[2] - ca[2] };
                        const float offB[3] = { bone.t[0] - cbb[0], bone.t[1] - cbb[1], bone.t[2] - cbb[2] };
                        PoseFrom(bone.r, offA, sd.offsets[k]);
                        PoseFrom(bone.r, offB, sd.offB[k]);
                        sd.itA[k] = a;
                        sd.itB[k] = b;
                        sd.itT[k] = t;
                    }
                    const int ms = bd.side == 'R' ? 1 : 0;
                    for (size_t j = 0; j < sd.lay.size() && j < sd.layA.size() && j < sd.layB.size() && j < sd.layT.size(); ++j) {
                        OwnSkin::LayoutBone lb;
                        if (!OwnSkin::LayoutBoneOf(ms, static_cast<int>(j) + 1, lb) || !sd.topo.shell(lb.body)) continue;
                        sd.layA[j] = sd.layB[j] = lb.body;
                        sd.layT[j] = 0.f;
                    }
                }

                {
                    auto norm = [](V3 v) {
                        const float n = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
                        if (n > 1e-6f) for (float& x : v) x /= n;
                        return v;
                    };
                    auto dot = [](const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
                    const V3& nip = place[s].skin[0];
                    const V3  out = norm({ nip[0] - c0[0], nip[1] - c0[1], nip[2] - c0[2] });
                    const V3& top = bd.roots[0];
                    const V3& bot = bd.roots[kStrands / 2];
                    V3 up{ top[0] - bot[0], top[1] - bot[1], top[2] - bot[2] };
                    const float du = dot(up, out);
                    up = norm({ up[0] - du * out[0], up[1] - du * out[1], up[2] - du * out[2] });
                    sd.outA  = out;
                    sd.upA   = up;
                    sd.sideA = { out[1] * up[2] - out[2] * up[1], out[2] * up[0] - out[0] * up[2], out[0] * up[1] - out[1] * up[0] };
                    float upness[kStrands];
                    for (int k = 0; k < kStrands; ++k) {
                        V3 r{ bd.roots[k][0] - c0[0], bd.roots[k][1] - c0[1], bd.roots[k][2] - c0[2] };
                        const float dr = dot(r, out);
                        r = norm({ r[0] - dr * out[0], r[1] - dr * out[1], r[2] - dr * out[2] });
                        upness[k] = dot(r, up);
                    }
                    sd.topW.fill(0.f);
                    sd.botW.fill(0.f);
                    for (int k = 0; k < kStrands; ++k)
                        for (int st = 0; st < kStages; ++st) {
                            sd.topW[BreastFit::BodyIndex(k, st)] = (std::max)(0.f, upness[k]);
                            sd.botW[BreastFit::BodyIndex(k, st)] = (std::max)(0.f, -upness[k]);
                        }

                    sd.massPlan.fill(0.f);
                    sd.sizeRatio  = 1.f;
                    sd.breastMass = 0.f;
                    if (tv.sbBreastMass > 0.f) {
                        const float sHer = place[s].sizeSpread, sDef = SkinSpread(bd.defRS);
                        sd.sizeRatio  = sDef > 0.1f ? sHer / sDef : 1.f;
                        sd.breastMass = tv.sbBreastMass * std::clamp(sd.sizeRatio * sd.sizeRatio * sd.sizeRatio, 0.4f, 2.5f);
                        float fac[kStrands], fsum = 0.f;
                        for (int k = 0; k < kStrands; ++k) { fac[k] = 1.f - 0.2f * upness[k]; fsum += fac[k]; }
                        for (int k = 0; k < kStrands; ++k) fac[k] *= kStrands / fsum;

                        static constexpr float kShare[kStages] = { 0.40f, 0.35f, 0.225f };
                        sd.massPlan[0] = 0.025f * sd.breastMass;
                        for (int k = 0; k < kStrands; ++k)
                            for (int st = 0; st < kStages; ++st) sd.massPlan[BreastFit::BodyIndex(k, st)] = sd.breastMass * kShare[st] / kStrands * fac[k];
                    }
                }
                if (sd.topoB) {

                    float upB[kAllBodies]{};
                    const V3& oA = sd.outA;
                    const V3& uA = sd.upA;
                    for (int i = 1; i < kAllBodies; ++i) {
                        if (!sd.topo.shell(i)) continue;
                        V3 r{ topoF[s].root[i][0] - c0[0], topoF[s].root[i][1] - c0[1], topoF[s].root[i][2] - c0[2] };
                        const float dr = r[0] * oA[0] + r[1] * oA[1] + r[2] * oA[2];
                        for (int q = 0; q < 3; ++q) r[q] -= dr * oA[q];
                        const float rn = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
                        if (rn > 1e-6f) for (float& x : r) x /= rn;
                        upB[i] = r[0] * uA[0] + r[1] * uA[1] + r[2] * uA[2];
                    }
                    sd.topW.fill(0.f);
                    sd.botW.fill(0.f);
                    for (int i = 1; i < kAllBodies; ++i)
                        if (sd.topo.shell(i)) {
                            sd.topW[i] = (std::max)(0.f, upB[i]);
                            sd.botW[i] = (std::max)(0.f, -upB[i]);
                        }
                    sd.massPlan.fill(0.f);
                    if (tv.sbBreastMass > 0.f) {
                        float mp[kAllBodies];
                        BreastFit::TopoMasses(sd.topo, upB, sd.breastMass, mp);
                        for (int i = 0; i < kAllBodies; ++i) sd.massPlan[i] = mp[i];
                    }
                }
                if (sd.topoB) {
                    static constexpr const char* kRn[5] = { "base", "middle", "front", "nipple", "skirt" };
                    float gMin[5], gMax[5], rMin[5], rMax[5], mSum[5]{};
                    int   nR[5]{};
                    for (int r = 0; r < 5; ++r) { gMin[r] = rMin[r] = 1e9f; gMax[r] = rMax[r] = -1e9f; }
                    std::string lowOut;
                    for (int i = 0; i < kAllBodies; ++i) {
                        if (!sd.topo.shell(i)) continue;
                        const auto& c    = sd.centre[i];
                        double      dmin = 1e300;
                        for (const auto& p : place[s].pts) {
                            const double dx = p[0] - c[0], dy = p[1] - c[1], dz = p[2] - c[2];
                            dmin = (std::min)(dmin, dx * dx + dy * dy + dz * dz);
                        }
                        sd.gapU[i] = static_cast<float>(std::sqrt(dmin)) - sd.radius[i];
                        const int r = sd.topo.ring[i];
                        gMin[r] = (std::min)(gMin[r], sd.gapU[i]);
                        gMax[r] = (std::max)(gMax[r], sd.gapU[i]);
                        rMin[r] = (std::min)(rMin[r], sd.radius[i]);
                        rMax[r] = (std::max)(rMax[r], sd.radius[i]);
                        mSum[r] += sd.massPlan[i];
                        ++nR[r];
                        if ((i >= 3 && i <= 7) || i >= 26)
                            lowOut += fmt::format("{}{} r {:.2f} gap {:+.2f}", lowOut.empty() ? "" : ", ", LayName(i), sd.radius[i], sd.gapU[i]);
                    }
                    std::string rings, gaps;
                    for (int r = 0; r < 5; ++r) {
                        if (!nR[r]) continue;
                        rings += fmt::format("{}{} {} r {:.2f}-{:.2f} u {:.3f} kg", rings.empty() ? "" : ", ", kRn[r], nR[r], rMin[r], rMax[r], mSum[r]);
                        gaps += fmt::format("{}{} {:+.2f}..{:+.2f}", gaps.empty() ? "" : ", ", kRn[r], gMin[r], gMax[r]);
                    }
                    int nJ = 0, nRod = 0, nStar = 0;
                    for (int i = 0; i < kAllBodies; ++i) nJ += sd.present[i] && sd.jointed[i] && i != kCore ? 1 : 0;
                    for (const auto& x : sd.extras) { nRod += x.type == 5 ? 1 : 0; nStar += x.type == 6 ? 1 : 0; }
                    sd.topoLog = fmt::format("THE 10 / 8 / 6 + 4 SHELLS (sbLayoutShells 1; 29 shells, the core on body 25, the skirt K1-K4 on 26-29, no support bars): {} | {} "
                                             "joints (D + K on the anchor at their own start, M on the nearest D, F on the nearest M: a tree) + {} ring rods (D / M / F closed "
                                             "+ the skirt's arc + K -> its nearest D) + {} star rods (F -> the nipple) | breast {:.2f} kg (her size {:.2f}x) | each D / M / F / K "
                                             "bone rides ITS OWN shell; an A / B / C bone in her 3D blended from the two shells of its ring around its angle",
                                             rings, nJ, nRod, nStar, sd.breastMass, sd.sizeRatio);
                    sd.gapLog = fmt::format("final gap UNDER her skin per ring (u at scale 1; - = sticks OUT): {} | asked: base / skirt {:+.2f}, middle {:+.2f}, front {:+.2f}, "
                                            "nipple {:+.2f} OUT (sbLayoutSkinOut*) | {} | the lower-outer quarter: {} | over her {} skin points",
                                            gaps, ObjectHold::SbLayoutSkinOut(0), ObjectHold::SbLayoutSkinOut(1), ObjectHold::SbLayoutSkinOut(2), ObjectHold::SbLayoutSkinOut(3),
                                            depthLog.empty() ? std::string("his dials: none set") : depthLog, lowOut, place[s].pts.size());
                }

                float poke = -9.f, coneMin = 9.f, coneMax = 0.f;
                for (int i = 0; i < kBodies; ++i) {
                    poke = (std::max)(poke, shp.poke[i]);
                    if (i) { coneMin = (std::min)(coneMin, sd.cone[i]); coneMax = (std::max)(coneMax, sd.cone[i]); }
                }
                const V3& N = place[s].skin[0];
                fitLog += fmt::format(" | {}: {}; nipple at ({:.2f} {:.2f} {:.2f}) on {} = {:.2f} u in front of the base ring centre (default body {:.2f} u, "
                                      "nipple moved {:.2f} u); outer capsules r {:.2f} u x {:.2f} u long along the strands{}; CORE (stuffing) r {:.2f} u "
                                      "(room inside the capsules {:.2f} u, {:.0f} % of {:.2f} u to her skin{}; {:.2f} u out from the base centre, {:.2f} u below "
                                      "the nipple line) {}; swing limits: strand links {:.1f}-{:.1f} deg; net: {} closing ragdoll joints{}{}{} + {} springs (skin links: see HSB 0.5.1); "
                                      "the nipple {}; support bars: {}",
                                      bd.side, sd.fitSrc, N[0], N[1], N[2], bd.anchor, place[s].H, DistV(bd.defSkin[0], c0), DistV(N, bd.defSkin[0]),
                                      sd.radius[1], 2.f * sd.half[1],
                                      place[s].pts.empty() ? std::string(" (default body: not checked against her skin)")
                                                           : fmt::format(", worst sticking out of her skin after the push-in {:+.3f} u", poke),
                                      shp.coreR, shp.coreRoom, tv.sbCoreFrac * 100.f, shp.coreD, place[s].pts.empty() ? " - default body" : "",
                                      shp.coreT * place[s].H, shp.coreV,
                                      withBall ? "NOT built (0.4.x stuffing) - the CORE is the 2026-09-28 list-shape BALL, see HSB BALL" : "NOT built (0.4.x stuffing; no BALL either - see HSB BALL)",
                                      coneMin * 57.2958f, coneMax * 57.2958f,
                                      std::count_if(sd.extras.begin(), sd.extras.end(), [](const Side::Extra& x) { return x.type < 5; }),
                                      starJoints ? ", 8 tips on the nipple" : "", "",
                                      tv.sbRingJoints >= 0.5f ? ", 24 RIGID ring joints" : "", sd.links.size(),
                                      nipplePinned ? fmt::format("PINNED at the base centre (swing {:.1f} deg)", sd.cone[0] * 57.2958f)
                                                   : std::string("FREE: it hangs on the 8 strands"),
                                      strutStage ? fmt::format("4 across the {} ring (r {:.2f} u, {:.2f}-{:.2f} u long)",
                                                               strutStage == 1 ? "base" : (strutStage == 2 ? "middle" : "tip"), sd.radius[kStrutBase],
                                                               2.f * sd.half[kStrutBase + 2], 2.f * sd.half[kStrutBase])
                                                 : std::string("none (sbStrutStage 0)"));
                {
                    std::string mv;
                    for (int k = 0; k < kStrands; ++k) mv += fmt::format("{}{:.2f}", k ? " " : "", place[s].baseMoved[k]);
                    fitLog += fmt::format("; STRAND STARTS {} (moved off GT's roots: {} u)", place[s].baseLive ? fmt::format("on her breast base (rise {:.2f})", tv.sbBaseRise)
                                                                                                       : std::string("= the data file's default body"), mv);

                    fitLog += fmt::format("; DEPTH {}", depthLog.empty() ? std::string("none (every sbDepth* 0)") : depthLog + " u deeper into her chest");
                }

                if (tv.sbCoreLog >= 0.5f && !rowsOn) {
                    V3 base{};
                    for (const auto& p : place[s].base) for (int k = 0; k < 3; ++k) base[k] += p[k] / kStrands;
                    const auto cc = FitCoreCapsule(place[s].pts, base, place[s].skin[0], sd.upA, place[s].base[0], bd.roots, tv.sbCoreGapTop,
                                                   tv.sbCoreGapBottom, tv.sbCoreGapNipple, tv.sbCoreBack);
                    auto f3 = [](const V3& p) { return fmt::format("({:.2f} {:.2f} {:.2f})", p[0], p[1], p[2]); };
                    if (!cc.ok) {
                        coreLog[s] = fmt::format(" | {}: NOT computed - {}", bd.side, cc.why);
                    } else {
                        std::string s2 = " | her Spine2 frame: NOT resolved (no 'NPC Spine2 [Spn2]' above her breast node)";
                        spine2 = nullptr;
                        for (RE::NiAVObject* p = sd.node ? sd.node->parent : nullptr; p; p = p->parent)
                            if (_stricmp(p->name.c_str(), "NPC Spine2 [Spn2]") == 0) { spine2 = p; break; }
                        if (spine2 && sd.node) {
                            const RE::NiTransform inv = spine2->world.Invert();
                            auto toS2 = [&](const V3& p) {
                                const RE::NiPoint3 w = sd.node->world * RE::NiPoint3(p[0], p[1], p[2]);
                                const RE::NiPoint3 l = inv * w;
                                return V3{ l.x, l.y, l.z };
                            };
                            const V3    A2    = toS2(cc.a);
                            const V3    B2    = toS2(cc.b);
                            const float r2    = cc.r * sd.node->world.scale / (std::max)(1e-4f, spine2->world.scale);
                            const bool  plusX = A2[0] + B2[0] > 0.f;
                            const char* blk   = plusX ? "C11" : "C12";

                            s2 = fmt::format(" | HER SPINE2 NODE FRAME (unscaled; +Y front, +Z up; NOT the knob frame - see HSB CAPSULE): A {} B {} r {:.2f} | "
                                             "node-frame {} (the {}X breast): capSpine2{}AX {:.4f} capSpine2{}AY {:.4f} capSpine2{}AZ {:.4f} capSpine2{}BX {:.4f} "
                                             "capSpine2{}BY {:.4f} capSpine2{}BZ {:.4f} capSpine2{}R {:.4f}",
                                             f3(A2), f3(B2), r2, blk, plusX ? "+" : "-", blk, A2[0], blk, A2[1], blk, A2[2], blk, B2[0], blk, B2[1], blk,
                                             B2[2], blk, r2);
                        }
                        const float segLen = DistV(cc.a, cc.b);
                        const std::string shape = segLen < 0.5f * cc.r ? fmt::format("a near-ball ({:.2f} u between its ends)", segLen)
                                                                       : fmt::format("a tube {:.2f} u between its ends, tilted {:+.0f} deg down vs base->nipple",
                                                                                     segLen, cc.tiltDeg);
                        coreLog[s] = fmt::format(" | {}: r {:.2f} u, {}, pressed {:.2f} u toward the upper slope; gaps it leaves: top {:.2f} u (wanted "
                                                 "{:.2f}), bottom {:.2f} u ({:.2f}), nipple {:.2f} u ({:.2f}); deepest point {:+.2f} u vs her chest wall "
                                                 "(limit -{:.2f}); breast {:.2f} u deep, {} skin points; breast frame ({}): A {} B {}{}",
                                                 bd.side, cc.r, shape, cc.lift, cc.gapTop, tv.sbCoreGapTop, cc.gapBot, tv.sbCoreGapBottom, cc.gapNip,
                                                 tv.sbCoreGapNipple, cc.wall, tv.sbCoreBack, cc.depth, cc.used, bd.anchor, f3(cc.a), f3(cc.b), s2);
                    }
                }

                std::array<V3, kAllBodies> cvC = sd.centre;
                if (sd.topoB)
                    for (int st = 0; st < kStages; ++st)
                        for (int k = 0; k < kStrands; ++k) {
                            int   a = 0, b = 0;
                            float t = 0.f;
                            BreastFit::TopoBlendOf(sd.topo, st, static_cast<double>(k), a, b, t);
                            for (int q = 0; q < 3; ++q) cvC[BreastFit::BodyIndex(k, st)][q] = (1.f - t) * sd.centre[a][q] + t * sd.centre[b][q];
                        }

                if (capOn) {
                    const int sideIdx = bd.side == 'R' ? 0 : 1;

                    V3   bodyAx[3]{};
                    bool haveAx = false;
                    if (capFrameOk && sd.node) {
                        float NRb[9], Rb[9];
                        RotFromNi(sd.node->world.rotate, NRb);
                        MulRotT(NRb, capR, Rb);
                        haveAx = true;
                        for (int k = 0; k < 3; ++k) {
                            bodyAx[k] = { Rb[0 * 3 + k], Rb[1 * 3 + k], Rb[2 * 3 + k] };
                            for (float x : bodyAx[k]) haveAx &= std::isfinite(x);
                        }
                    }
                    static constexpr const char* kRoleKey[kL3Roles] = { "Centre", "UpIn", "Low", "Out" };
                    const BFrame bf3 = FrameOf(place[s], bd.roots, sd.upA);
                    for (int role = 0; role < kL3Roles; ++role) {
                        const int  child = L3Child(role, sideIdx);
                        const std::string blk = fmt::format("C{} {}", child, kL3RoleName[role]);
                        if (tv.l3Off[role] >= 0.5f) { capLog += fmt::format(" | {} = {}: OFF (sbL3{}Off 1)", bd.side, blk, kRoleKey[role]); continue; }
                        if (!bf3.ok) { capLog += fmt::format(" | {} = {}: NOT computed - {}", bd.side, blk, bf3.why); continue; }
                        const auto cf = role == 0 ? FitCentreCapsule(place[s], bf3, bd.roots, tv, haveAx ? bodyAx : nullptr)
                                                  : FitSectorCapsule(role, place[s], bf3, cvC, tv);
                        if (!cf.ok) {
                            capLog += fmt::format(" | {} = {}: NOT computed - {}", bd.side, blk, cf.why);
                            continue;
                        }

                        auto pct = [&](float g) { return cf.S > 1e-3f ? 100.f * g / cf.S : 0.f; };
                        auto gap = [&](float g) { return g > 1e8f ? std::string("n/a") : fmt::format("{:+.2f} u ({:+.0f} % S)", g, pct(g)); };
                        std::string how;
                        if (role == 0 && cf.ball)
                            how = fmt::format("a BALL {:.2f} u across (sbCapBall 1) at {:.0f} % of the way from her base-ring centre to the nipple "
                                              "(sbCapBallT), moved {:+.2f} u up / {:+.2f} u out to where it is fattest; front EDGE {:.2f} u = {:.0f} % of her "
                                              "depth S {:.2f} u behind the nipple tip (rule sbL3GapFront {:.0f} %)",
                                              2.f * cf.r, 100.f * cf.ballT, cf.ballUp, cf.ballOut, cf.gapTip, pct(cf.gapTip), cf.S, 100.f * tv.sbL3GapFront);
                        else if (role == 0)
                            how = fmt::format("front END {:.2f} u behind the nipple tip on the axis -> front EDGE {:.2f} u = {:.0f} % of her depth S {:.2f} u (rule "
                                              "sbL3GapFront {:.0f} %, {} slide{}); axis back/up/in {:.1f}/{:.1f}/{:.1f} u along {} = tilt down {:.1f} deg, out {:.1f} "
                                              "deg, {:.2f} u between its ends",
                                              cf.slide, cf.gapTip, pct(cf.gapTip), cf.S, 100.f * tv.sbL3GapFront,
                                              tv.sbCapSlideFirst >= 0.5f ? "the FIRST reaching sbCapMinR" : "the fattest",
                                              cf.belowMin ? fmt::format(" - BELOW sbCapMinR {:.2f}: no slide reached it, the fattest taken anyway", tv.sbCapMinR) : std::string(),
                                              tv.sbCapBackU, tv.sbCapUpU, tv.sbCapInU,
                                              cf.bodyFrame ? "HER BODY" : (tv.sbCapAxisBody >= 0.5f ? "her breast's axis (her body pose unreadable)" : "her breast's axis"),
                                              cf.tiltDownDeg, cf.tiltOutDeg, cf.Lax);
                        else
                            how = fmt::format("across her breast from outer sphere {:02} to {:02}{}, {:.2f} u long", cf.endA, cf.endB,
                                              (tv.l3EndA[role] >= 0.5f || tv.l3EndB[role] >= 0.5f) ? " (EDITED ends)" : "", cf.Lax);
                        const std::string fitTxt = fmt::format(
                            "r {:.2f} u{}; {}; gaps over her skin ({} points{}): top {}{}, bottom {}{}, bottom-outer {}, sides {}, points INSIDE it {}{}; "
                            "breast frame ({}): A ({:.2f} {:.2f} {:.2f}) B ({:.2f} {:.2f} {:.2f}) (u at scale 1)",
                            cf.r, cf.edited ? " (LIVE-EDITED)" : "", how, cf.mound, cf.defaultBody ? ", the DEFAULT body's layout points - not her live skin" : "",
                            gap(cf.gapTop), cf.topOver ? " *** TOP GAP OVER 5 %" : "", gap(cf.gapBot),
                            cf.botOver ? " *** BOTTOM GAP OVER 20 %" : "", gap(cf.gapBotOut), gap(cf.gapSide), cf.inside,
                            cf.inside ? " *** it pokes out of her skin" : "", bd.anchor, cf.a[0], cf.a[1], cf.a[2], cf.b[0], cf.b[1], cf.b[2]);
                        if (!capFrameOk) {
                            capLog += fmt::format(" | {} = {}: fitted r {:.2f} u ({}) - NOT converted (her spine2 body frame: see below)", bd.side, blk, cf.r, fitTxt);
                            continue;
                        }
                        auto toBody = [&](const V3& p) {
                            const RE::NiPoint3 w = sd.node->world * RE::NiPoint3(p[0], p[1], p[2]);
                            const float d[3] = { w.x - capP[0], w.y - capP[1], w.z - capP[2] };
                            V3 l{};
                            MulVecT(capR, d, l.data());
                            return l;
                        };
                        const V3    A = toBody(cf.a), B = toBody(cf.b);
                        const float r = cf.r * sd.node->world.scale;
                        bool finite = std::isfinite(r);
                        for (int k = 0; k < 3; ++k) finite &= std::isfinite(A[k]) && std::isfinite(B[k]);
                        const bool sideOk = (A[0] + B[0] > 0.f) == (sideIdx == 0);
                        const int  q      = role * 2 + sideIdx;
                        if (finite && sideOk) {
                            capNew.ok[q] = true;
                            std::memcpy(capNew.a[q], A.data(), sizeof(capNew.a[q]));
                            std::memcpy(capNew.b[q], B.data(), sizeof(capNew.b[q]));
                            capNew.r[q] = r;
                        }
                        capLog += fmt::format(" | {} = {}{}: A ({:.2f} {:.2f} {:.2f}) B ({:.2f} {:.2f} {:.2f}) r {:.2f} (her spine2 body frame, game u at her "
                                              "size) - {}", bd.side, blk,
                                              !finite ? " NOT published (not a number)" : (sideOk ? "" : " NOT published (it landed on the wrong X side of her spine2 body)"),
                                              A[0], A[1], A[2], B[0], B[1], B[2], r, fitTxt);
                    }
                }

                sd.wcPresent = false;
                sd.wcN       = 0;
                sd.wcLog.clear();
                if (tv.sbWorld >= 0.5f) {
                    const BFrame bfw = FrameOf(place[s], bd.roots, sd.upA);
                    if (!sd.present[kCore]) {
                        sd.wcLog = fmt::format(" NOT built - there is no core to weld it to ({})", sd.ballWhy.empty() ? std::string("sbBall off") : sd.ballWhy);
                    } else if (!bfw.ok) {
                        sd.wcLog = fmt::format(" NOT built - {}", bfw.why);
                    } else if (rowsOn) {

                        sd.wcRows = true;
                        sd.rowsN  = 0;
                        static constexpr const char* kRowName[3] = { "LOWER", "UPPER", "UPPER 2" };
                        if (rowsLvl >= 2) {
                            float       bA[3][3]{}, bB[3][3]{}, bR[3]{}, wA[3][3]{}, wB[3][3]{}, wR[3]{};
                            std::string why, how;
                            int         rowQ[3]{};
                            const int   n   = WcBody::BreastRowsOf(a_actor, bd.side, bA, bB, bR, wA, wB, wR, &why, &how,
                                                                   a_rig.cloth == 0);
                            const float sc  = sd.node->world.scale;
                            const RE::NiTransform inv = sd.node->world.Invert();
                            std::string rowsTxt;
                            for (int q = 0; q < n && q < 3; ++q) {
                                const RE::NiPoint3 pa = inv * RE::NiPoint3(wA[q][0], wA[q][1], wA[q][2]);
                                const RE::NiPoint3 pb = inv * RE::NiPoint3(wB[q][0], wB[q][1], wB[q][2]);
                                const float        r  = sc > 1e-4f ? wR[q] / sc : wR[q];
                                if (!(std::isfinite(r) && r > 0.f && std::isfinite(pa.x + pa.y + pa.z + pb.x + pb.y + pb.z))) continue;
                                const int k = sd.wcN;
                                sd.wcA[k] = V3{ pa.x, pa.y, pa.z };
                                sd.wcB[k] = V3{ pb.x, pb.y, pb.z };
                                sd.wcR[k] = r;
                                sd.wcRole[static_cast<size_t>(k)] = q == 0 ? 3 : 4;
                                rowQ[k] = q;
                                std::memcpy(sd.rowsA[k], bA[q], sizeof sd.rowsA[k]);
                                std::memcpy(sd.rowsB[k], bB[q], sizeof sd.rowsB[k]);
                                sd.rowsR[k] = bR[q];
                                ++sd.wcN;
                                rowsTxt += fmt::format(" {}: r {:.2f} u, {:.2f} u long A ({:.2f} {:.2f} {:.2f}) B ({:.2f} {:.2f} {:.2f});", kRowName[q], r,
                                                       l3::Len(l3::Sub(sd.wcB[k], sd.wcA[k])), pa.x, pa.y, pa.z, pb.x, pb.y, pb.z);
                            }
                            sd.rowsN = sd.wcN;

                            const bool wcAsyncLanded = a_bfwMode == 2 && a_pend && a_pend->job && sd.wcN > 0 &&
                                                       WcAsyncLand(a_rig, a_pend->job->wc, s, bd.side, n, bA, bB, bR, rowQ, kRowName, sd, wcFitTxt[s], rowsTxt, tv.log);
                            if (wcAsyncLanded && ObjectHold::WcBreastFitMirrorOn() && !mirrorKeep.have && a_pend->job->wc.side[s].fitWhy.empty()) {
                                const WcAsyncSide& ws = a_pend->job->wc.side[s];
                                mirrorKeep.have = true;
                                mirrorKeep.n    = sd.wcN;
                                for (int k = 0; k < sd.wcN && k < 3; ++k) { mirrorKeep.q[k] = rowQ[k]; mirrorKeep.rf[k] = ws.rf[k]; }
                                std::memcpy(mirrorKeep.bindT, bd.bindT, sizeof mirrorKeep.bindT);
                                std::memcpy(mirrorKeep.bindR, bd.bindR, sizeof mirrorKeep.bindR);
                            }
                            if (!wcAsyncLanded && sd.wcN > 0 && (g_wcFitNow >= 0 ? g_wcFitNow == 1 : ObjectHold::WcBreastFitOn())) {
                                const float fitOutU = g_wcFitNow >= 0 ? g_wcFitOutUNow : ObjectHold::WcBreastFitOutU();
                                const auto  fitT0   = std::chrono::steady_clock::now();
                                std::string fitWhy;
                                wcfit::Row  today[3]{}, skinRow[3]{};
                                for (int k = 0; k < sd.wcN; ++k) today[k] = { sd.wcA[k], sd.wcB[k], sd.wcR[k] };

                                float       sbA[3][3]{}, sbB[3][3]{}, sbR[3]{}, swA[3][3]{}, swB[3][3]{}, swR[3]{};
                                std::string swhy, show;
                                const int   ns = ObjectHold::WcBreastRowsBareSkinOn() ? WcBody::BreastRowsOf(a_actor, bd.side, sbA, sbB, sbR, swA, swB, swR, &swhy, &show, true) : -1;
                                if (ns < 0) fitWhy = "wcBreastRowsBareSkin 0: her skin-size rows cannot be read apart from what she wears";
                                else if (ns != n) fitWhy = fmt::format("her skin-size read gave {} row(s), today's {}{}", ns, n, swhy.empty() ? std::string() : " (" + swhy + ")");
                                for (int k = 0; k < sd.wcN && fitWhy.empty(); ++k) {
                                    const int          q  = rowQ[k];
                                    const RE::NiPoint3 pa = inv * RE::NiPoint3(swA[q][0], swA[q][1], swA[q][2]);
                                    const RE::NiPoint3 pb = inv * RE::NiPoint3(swB[q][0], swB[q][1], swB[q][2]);
                                    const float        r  = sc > 1e-4f ? swR[q] / sc : swR[q];
                                    if (!(std::isfinite(r) && r > 0.f && std::isfinite(pa.x + pa.y + pa.z + pb.x + pb.y + pb.z))) {
                                        fitWhy = fmt::format("her {} row's skin size is not a number", kRowName[q]);
                                        break;
                                    }
                                    skinRow[k] = { V3{ pa.x, pa.y, pa.z }, V3{ pb.x, pb.y, pb.z }, r };
                                }

                                bool       fitDef   = false;
                                const auto fitCloud = l3::SkinOf(place[s], fitDef);
                                if (fitWhy.empty() && fitDef) fitWhy = "her skin was not read (the default body's 25 layout points)";
                                std::vector<V3> mound;
                                {
                                    const V3    nw = ChestWallNormal(bd.roots, bfw.N);
                                    const float wb = (std::max)(0.f, tv.sbCapWallBehindU), ne = (std::max)(0.f, tv.sbCapNipExclU);
                                    mound.reserve(fitCloud.size());
                                    for (const auto& p : fitCloud)
                                        if (l3::Dot(l3::Sub(p, bfw.c0), nw) > -wb && l3::Len(l3::Sub(p, bfw.N)) > ne) mound.push_back(p);
                                }
                                const wcfit::Cover before = wcfit::Coverage(today, sd.wcN, mound);
                                std::string        rowFitTxt, fittedTxt;
                                int                nFit = 0;
                                if (fitWhy.empty()) {
                                    wcfit::RowFit rfs[3];

                                    bool mirrored = ObjectHold::WcBreastFitMirrorOn() && mirrorKeep.have && mirrorKeep.n == sd.wcN;
                                    for (int k = 0; k < sd.wcN && mirrored; ++k) mirrored = mirrorKeep.q[k] == rowQ[k];
                                    if (mirrored) {
                                        for (int k = 0; k < sd.wcN; ++k) {
                                            rfs[k] = mirrorKeep.rf[k];
                                            if (rfs[k].fitted) rfs[k].out = MirrorRow(mirrorKeep.bindT, mirrorKeep.bindR, bd.bindT, bd.bindR, mirrorKeep.rf[k].out);
                                        }
                                        rowFitTxt = "THE EXACT MIRROR of her other breast's fit (wcBreastFitMirror 1): ";
                                    } else
                                        wcfit::FitSide(skinRow, sd.wcN, mound, fitOutU, rfs);
                                    if (!mirrored && ObjectHold::WcBreastFitMirrorOn() && !mirrorKeep.have) {
                                        mirrorKeep.have = true;
                                        mirrorKeep.n    = sd.wcN;
                                        for (int k = 0; k < sd.wcN && k < 3; ++k) { mirrorKeep.q[k] = rowQ[k]; mirrorKeep.rf[k] = rfs[k]; }
                                        std::memcpy(mirrorKeep.bindT, bd.bindT, sizeof mirrorKeep.bindT);
                                        std::memcpy(mirrorKeep.bindR, bd.bindR, sizeof mirrorKeep.bindR);
                                    }
                                    for (int k = 0; k < sd.wcN; ++k) {
                                        const wcfit::RowFit& rf     = rfs[k];
                                        const char*          rowWhy = rf.fitted ? nullptr : rf.why;
                                        if (rf.fitted) {
                                            const wcfit::Row fin  = wcfit::OnTop(rf.out, today[k], skinRow[k]);
                                            bool             fine = std::isfinite(fin.r) && fin.r > 0.f;
                                            for (int c = 0; c < 3; ++c) fine = fine && std::isfinite(fin.a[c]) && std::isfinite(fin.b[c]);
                                            if (fine) {
                                                sd.wcA[k] = fin.a;
                                                sd.wcB[k] = fin.b;
                                                sd.wcR[k] = fin.r;
                                                ++nFit;
                                                fittedTxt += fmt::format(" {}: r {:.2f} u, {:.2f} u long A ({:.2f} {:.2f} {:.2f}) B ({:.2f} {:.2f} {:.2f});", kRowName[(std::min)(rowQ[k], 2)],
                                                                         fin.r, l3::Len(l3::Sub(fin.b, fin.a)), fin.a[0], fin.a[1], fin.a[2], fin.b[0], fin.b[1], fin.b[2]);
                                            } else
                                                rowWhy = "the worn-forward sum is not a number";
                                        }
                                        const float wornMove = (std::max)(l3::Len(l3::Sub(today[k].a, skinRow[k].a)), l3::Len(l3::Sub(today[k].b, skinRow[k].b)));
                                        rowFitTxt += fmt::format("{}{} ", rowFitTxt.empty() ? "" : "; ", kRowName[(std::min)(rowQ[k], 2)]);
                                        rowFitTxt += rowWhy ? fmt::format("KEPT as today ({}; {} point(s))", rowWhy, rf.foot)
                                                            : fmt::format("moved {:.2f} u, turned {:+.0f} / {:+.0f} deg, size x{:.3f} (on {} of her points, {} read, {} tries){}", rf.move,
                                                                          rf.turnA, rf.turnB, rf.size, rf.foot, rf.used, rf.evals,
                                                                          wornMove > 1e-4f || std::fabs(today[k].r - skinRow[k].r) > 1e-4f
                                                                              ? fmt::format(" + her armour's worn-forward on top (ends +{:.2f} u, r {:+.2f} u)", wornMove, today[k].r - skinRow[k].r)
                                                                              : std::string());
                                    }
                                }
                                wcfit::Row now[3]{};
                                for (int k = 0; k < sd.wcN; ++k) now[k] = { sd.wcA[k], sd.wcB[k], sd.wcR[k] };
                                const wcfit::Cover after = wcfit::Coverage(now, sd.wcN, mound);
                                const double       fitUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - fitT0).count();
                                auto pct = [](const wcfit::Cover& a_c) { return a_c.pts > 0 ? 100.f * static_cast<float>(a_c.in) / static_cast<float>(a_c.pts) : 0.f; };
                                wcFitTxt[s] = fmt::format("{} {}/{} ({:.0f}%) -> {:.0f}% (her skin out of them max {:.2f} -> {:.2f} u, they stand past her skin max {:.2f} -> {:.2f} u; "
                                                          "on the skin her breast was fitted on: {} of {} points her mound){}: {} | {:.0f} us",
                                                          bd.side, before.in, before.pts, pct(before), pct(after), before.outMax, after.outMax, before.pastMax, after.pastMax,
                                                          mound.size(), fitCloud.size(), nFit ? "" : " - NOT FITTED", fitWhy.empty() ? rowFitTxt : "today's rows kept: " + fitWhy,
                                                          fitUs);
                                if (nFit) rowsTxt += " -> FITTED to her breast skin (wcBreastFit 1):" + fittedTxt;
                            }
                            if (sd.wcN > 0) {

                                bool        defBody    = false;
                                const auto  cloud      = l3::SkinOf(place[s], defBody);
                                const V3    nwWall     = ChestWallNormal(bd.roots, bfw.N);
                                const float wallBehind = (std::max)(0.f, tv.sbCapWallBehindU), nipExcl = (std::max)(0.f, tv.sbCapNipExclU);
                                std::vector<V3> skin;
                                skin.reserve(cloud.size());
                                for (const auto& p : cloud)
                                    if (l3::Dot(l3::Sub(p, bfw.c0), nwWall) > -wallBehind && l3::Len(l3::Sub(p, bfw.N)) > nipExcl) skin.push_back(p);
                                V3                 v{};
                                std::vector<int>   nearN(static_cast<size_t>(sd.wcN), 0);
                                std::vector<float> pastMax(static_cast<size_t>(sd.wcN), 0.f);
                                int   outside  = 0;
                                float floatSum = 0.f, floatMax = 0.f, sinkMax = 0.f;
                                for (const auto& p : skin) {
                                    float e    = 1e9f;
                                    int   best = -1;
                                    for (int q = 0; q < sd.wcN; ++q) {
                                        const float eq = l3::SegDist(p, sd.wcA[q], sd.wcB[q], v) - sd.wcR[q];
                                        if (eq < e) { e = eq; best = q; }
                                    }
                                    if (!(best >= 0) || !std::isfinite(e)) continue;
                                    ++nearN[static_cast<size_t>(best)];
                                    if (e > 0.f) { ++outside; sinkMax = (std::max)(sinkMax, e); }
                                    else {
                                        floatSum += -e;
                                        floatMax = (std::max)(floatMax, -e);
                                        pastMax[static_cast<size_t>(best)] = (std::max)(pastMax[static_cast<size_t>(best)], -e);
                                    }
                                }
                                std::string fin;
                                for (int q = 0; q < sd.wcN; ++q)
                                    fin += fmt::format(" | {}: FINAL r {:.2f} u, stands past her skin max {:.2f} u over the {} mound point(s) nearest it",
                                                       kRowName[(std::min)(q, 2)], sd.wcR[q], pastMax[static_cast<size_t>(q)], nearN[static_cast<size_t>(q)]);
                                const size_t inN = skin.size() >= static_cast<size_t>(outside) ? skin.size() - static_cast<size_t>(outside) : 0;
                                sd.wcBc = bfw.Bc;
                                sd.wcLog = fmt::format(" | HER ROWS (wcBreastRows 2, riding her breast):{} (breast frame, u at scale 1) | from {} | her depth S {:.2f} u{} "
                                                       "| over her {} MOUND skin points (of {}{}): {} inside it (it stands past them avg {:.2f} / max {:.2f} u), {} "
                                                       "outside it (max {:.2f} u)",
                                                       rowsTxt, how, bfw.S, fin, skin.size(), cloud.size(), defBody ? ", the DEFAULT body's layout points" : "", inN,
                                                       inN ? floatSum / static_cast<float>(inN) : 0.f, floatMax, outside, sinkMax);
                            } else {
                                sd.wcLog = fmt::format(" | her rows could not be placed ({}) - this build FALLS BACK to wcBreastRows 1: her rows on her chest",
                                                       why.empty() ? std::string("no row") : why);
                            }
                        } else {
                            sd.wcLog = " | wcBreastRows 1: her World Collider = her rows on her chest (her Spine2 core template) - no breast World Collider body";
                        }
                        sd.wcPresent = sd.wcN > 0;
                    } else {
                        Tuning::Values tw = tv;
                        tw.sbL3GapTop = tw.sbL3GapInner = tw.sbL3GapOuter = tw.sbL3GapFront = tv.sbWcGap;
                        tw.sbL3GapBottom = tv.sbWcGapBottom;
                        for (int r = 0; r < kL3Roles; ++r) {
                            tw.l3Off[r] = tw.l3Gap[r] = tw.l3R[r] = tw.l3EndA[r] = tw.l3EndB[r] = 0.f;
                            tw.l3AUp[r] = tw.l3AOut[r] = tw.l3AFwd[r] = tw.l3BUp[r] = tw.l3BOut[r] = tw.l3BFwd[r] = 0.f;
                        }
                        tw.sbCapBall       = 0.f;
                        tw.sbCapAxisBody   = 0.f;
                        tw.sbCapSlideFirst = 1.f;
                        tw.sbCapBackU      = std::clamp(0.5f * bfw.S, 1.f, 12.f);
                        tw.sbCapUpU        = 0.f;
                        tw.sbCapInU        = 0.f;
                        tw.sbCapMinR       = tv.sbWcCentreR * bfw.S;
                        tw.l3EndA[2] = 7.f;  tw.l3EndB[2] = 13.f;
                        const int wantWc = std::clamp(static_cast<int>(tv.sbWcShape + 0.5f), 1, 3);
                        static constexpr const char* kWcName[3] = { "CENTRE", "UPPER-INNER", "LOWER-OUTER" };
                        auto gapTxt = [](float g) { return g > 1e8f ? std::string("n/a") : fmt::format("{:+.2f}", g); };
                        int wcRole[3]{};
                        for (int c = 0; c < wantWc; ++c) {
                            const auto cf = c == 0 ? FitCentreCapsule(place[s], bfw, bd.roots, tw, nullptr)
                                                   : FitSectorCapsule(c == 1 ? 1 : 2, place[s], bfw, cvC, tw);
                            if (!cf.ok) {
                                sd.wcLog += fmt::format(" | {}: NOT fitted - {}", kWcName[c], cf.why);
                                continue;
                            }
                            sd.wcA[sd.wcN] = cf.a;
                            sd.wcB[sd.wcN] = cf.b;
                            sd.wcR[sd.wcN] = cf.r;
                            wcRole[sd.wcN] = c;
                            sd.wcRole[static_cast<size_t>(sd.wcN)] = c;
                            ++sd.wcN;
                            sd.wcLog += fmt::format(" | {}: r {:.2f} u, {:.2f} u between its ends{} A ({:.2f} {:.2f} {:.2f}) B ({:.2f} {:.2f} {:.2f}); gaps over her "
                                                    "skin ({} points{}): top {} bottom {} side {} u, points INSIDE it {}",
                                                    kWcName[c], cf.r, cf.Lax, c == 0 && cf.belowMin ? " (no slide reached sbWcCentreR: the fattest)" : "",
                                                    cf.a[0], cf.a[1], cf.a[2], cf.b[0], cf.b[1], cf.b[2], cf.mound,
                                                    cf.defaultBody ? ", the DEFAULT body's layout points" : "", gapTxt(cf.gapTop), gapTxt(cf.gapBot),
                                                    gapTxt(cf.gapSide), cf.inside);
                        }

                        bool defBody = false;
                        auto        cloud      = l3::SkinOf(place[s], defBody);
                        const V3    nwWall     = ChestWallNormal(bd.roots, bfw.N);
                        const float wallBehind = (std::max)(0.f, tv.sbCapWallBehindU), nipExcl = (std::max)(0.f, tv.sbCapNipExclU);

                        struct WornKept { V3 p; int shape; };
                        constexpr int kWornDirs = 6 * 9 * 9;
                        struct WornState {
                            int                        level{ 1 };
                            V3                         c{};
                            float                      reach{ 2.f }, farU{ 0.f }, r{ 0.f };
                            bool                       hasBip{ false }, has3D{ false }, skinOnly{ true };
                            std::string                item;
                            SkinMesh::WornPoints       worn;
                            std::vector<WornKept>      kept;
                            std::array<int, kWornDirs> outer;
                            int                        dirs{ 0 };
                            bool                       used{ false };
                            std::string                keptWhy;
                            std::array<float, 3>       firstR{};
                        };
                        std::unique_ptr<WornState> wornS;
                        if (tv.sbWcWorn >= 0.5f && sd.wcN > 0) {
                            wornS = std::make_unique<WornState>();
                            WornState& ws = *wornS;
                            ws.level  = std::clamp(static_cast<int>(tv.sbWcWorn + 0.5f), 1, 4);
                            ws.c      = sd.centre[kCore];
                            ws.reach  = std::isfinite(tv.sbWcWornReachU) ? std::clamp(tv.sbWcWornReachU, 0.f, 6.f) : 2.f;
                            ws.firstR = sd.wcR;

                            for (const auto& mp : cloud)
                                if (l3::Dot(l3::Sub(mp, bfw.c0), nwWall) > -wallBehind && l3::Len(l3::Sub(mp, bfw.N)) > nipExcl)
                                    ws.farU = (std::max)(ws.farU, l3::Len(l3::Sub(mp, ws.c)));
                            ws.r = ws.farU + ws.reach;

                            auto* wornBip  = a_actor->GetBiped(false).get();
                            auto* wornForm = wornBip ? wornBip->objects[RE::BIPED_OBJECTS::kBody].item : nullptr;
                            auto* worn3D   = wornBip ? wornBip->objects[RE::BIPED_OBJECTS::kBody].partClone.get() : nullptr;
                            auto* wornArmo = wornForm ? wornForm->As<RE::TESObjectARMO>() : nullptr;
                            const char* wornNm = wornForm ? wornForm->GetName() : nullptr;
                            ws.hasBip   = wornBip != nullptr;
                            ws.has3D    = worn3D != nullptr;
                            ws.skinOnly = !wornArmo || wornArmo == a_actor->GetSkin();
                            ws.item     = fmt::format("'{}' ({:08X})", wornNm && *wornNm ? wornNm : "no name", wornForm ? wornForm->GetFormID() : 0u);

                            float wornCm[3];
                            MulVec(bd.bindR, ws.c.data(), wornCm);
                            for (int k = 0; k < 3; ++k) wornCm[k] += bd.bindT[k];

                            const float wornMix = ObjectHold::WcWornMixShare();
                            const bool  wornXf  = ObjectHold::WcWornShapeXfOn();
                            if (worn3D) SkinMesh::ReadWornPoints(worn3D, wornCm, wornCm, ws.r, ws.worn, wornXf);

                            if (ws.level >= 4) {
                                std::vector<SkinMesh::WornPiece> others;
                                SkinMesh::WornPieces(a_actor, worn3D, others);
                                for (auto& piece : others) {
                                    SkinMesh::WornOnBody ob;
                                    SkinMesh::ReadWornOnBody(piece.d3.get(), wornCm, ws.r, ob, false, wornMix, wornXf);
                                    ws.worn.drawn += ob.worn.drawn;
                                    ws.worn.unread += ob.worn.unread;
                                    ws.worn.away += ob.worn.away;
                                    for (auto& sh : ob.worn.shapes) ws.worn.shapes.push_back(std::move(sh));
                                }
                                ws.item += fmt::format(" + {} other piece(s) she wears (sbWcWorn 4: their shapes on her body bones)", others.size());
                                if (wornMix > 0.f || wornXf) {
                                    int mixed = 0, moved = 0;
                                    for (const auto& sh : ws.worn.shapes) {
                                        mixed += sh.mixTotal > 0 ? 1 : 0;
                                        moved += sh.moved ? 1 : 0;
                                    }
                                    ws.item += fmt::format(" [wcWornMixShare {:.2f}: {} mixed shape(s) read; wcWornShapeXf {}: {} shape(s) read through their own NIF offset]",
                                                           wornMix, mixed, wornXf ? 1 : 0, moved);
                                }
                                SkinMesh::RetireWornPieces(others);
                            }

                            const auto wornDirOf = [](const V3& a_d) -> int {
                                const float ax = std::fabs(a_d[0]), ay = std::fabs(a_d[1]), az = std::fabs(a_d[2]);
                                int   face = 0;
                                float m = ax, e1 = a_d[1], e2 = a_d[2];
                                if (ax >= ay && ax >= az) face = a_d[0] >= 0.f ? 0 : 1;
                                else if (ay >= az) { face = a_d[1] >= 0.f ? 2 : 3; m = ay; e1 = a_d[0]; e2 = a_d[2]; }
                                else { face = a_d[2] >= 0.f ? 4 : 5; m = az; e1 = a_d[0]; e2 = a_d[1]; }
                                const auto cell = [m](float a_x) { return std::clamp(static_cast<int>((std::atan(a_x / m) * 1.2732395f + 1.f) * 4.5f), 0, 8); };
                                return face * 81 + cell(e1) * 9 + cell(e2);
                            };
                            std::array<float, kWornDirs> wornOuterLen{};
                            ws.outer.fill(-1);
                            for (size_t i = 0; i < ws.worn.shapes.size(); ++i)
                                for (const auto& mv : ws.worn.shapes[i].pts) {
                                    const float dm[3] = { mv[0] - bd.bindT[0], mv[1] - bd.bindT[1], mv[2] - bd.bindT[2] };
                                    V3 bp{};
                                    MulVecT(bd.bindR, dm, bp.data());
                                    if (!std::isfinite(bp[0]) || !std::isfinite(bp[1]) || !std::isfinite(bp[2])) continue;
                                    if (!(l3::Dot(l3::Sub(bp, bfw.c0), nwWall) > -wallBehind)) continue;
                                    const V3    rel = l3::Sub(bp, ws.c);
                                    const float len = l3::Len(rel);
                                    if (!(len <= ws.r) || len < 1e-4f) continue;
                                    const size_t dir = static_cast<size_t>(wornDirOf(rel));
                                    if (ws.outer[dir] < 0 || len > wornOuterLen[dir]) {
                                        ws.outer[dir]     = static_cast<int>(ws.kept.size());
                                        wornOuterLen[dir] = len;
                                    }
                                    ws.kept.push_back({ bp, static_cast<int>(i) });
                                }
                            for (int o : ws.outer) ws.dirs += o >= 0 ? 1 : 0;

                            if (ws.level >= 2) {
                                if (!ws.has3D || ws.worn.shapes.empty() || ws.kept.empty()) ws.keptWhy = "what she wears on her body could not be measured";
                                else if (ws.dirs < 12) ws.keptWhy = fmt::format("fewer than 12 directions hold a point ({})", ws.dirs);
                                else if (ws.level == 2 && !defBody) ws.keptWhy = "sbWcWorn 2 is for a wearer whose live skin could NOT be read, and hers was read";
                                else {
                                    std::vector<V3> wornCloud;
                                    wornCloud.reserve(static_cast<size_t>(ws.dirs));
                                    for (int o : ws.outer)
                                        if (o >= 0) wornCloud.push_back(ws.kept[static_cast<size_t>(o)].p);
                                    cloud   = std::move(wornCloud);
                                    ws.used = true;
                                }
                            }
                        }
                        std::vector<V3> skin;
                        if (sd.wcN > 0) {
                            skin.reserve(cloud.size());
                            for (const auto& p : cloud)
                                if (l3::Dot(l3::Sub(p, bfw.c0), nwWall) > -wallBehind && l3::Len(l3::Sub(p, bfw.N)) > nipExcl) skin.push_back(p);
                        }
                        V3 v{};

                        if (sd.wcN > 0 && tv.sbWcCover > 0.001f) {

                            std::vector<V3> mine[3];
                            auto assign = [&]() {
                                for (auto& m : mine) m.clear();
                                for (const auto& p : skin) {
                                    int   best  = -1;
                                    float bestE = 1e9f;
                                    for (int q = 0; q < sd.wcN; ++q) {
                                        const float e = l3::SegDist(p, sd.wcA[q], sd.wcB[q], v) - sd.wcR[q];
                                        if (e < bestE) { bestE = e; best = q; }
                                    }
                                    if (best >= 0 && std::isfinite(bestE)) mine[best].push_back(p);
                                }
                            };
                            const std::array<V3, 3> A0 = sd.wcA, B0 = sd.wcB;
                            const std::array<float, 3> R0 = sd.wcR;
                            float rms[3]{}, rFit[3]{};
                            int   its[3]{};
                            bool  fitted[3]{};
                            constexpr size_t kMinFitPts = 8;
                            for (int round = 0; round < 3; ++round) {
                                assign();
                                for (int q = 0; q < sd.wcN; ++q) {
                                    if (mine[q].size() < kMinFitPts) continue;
                                    int n = 0;
                                    rms[q]    = l3::FitCapsuleLM(mine[q], sd.wcA[q], sd.wcB[q], sd.wcR[q], A0[q], B0[q], R0[q], bfw.S, 1.5f * bfw.S, n);
                                    its[q]   += n;
                                    rFit[q]   = sd.wcR[q];
                                    fitted[q] = true;
                                }
                            }
                            assign();
                            std::vector<float> own[3];
                            for (int q = 0; q < sd.wcN; ++q) {
                                own[q].reserve(mine[q].size());
                                for (const auto& p : mine[q]) {
                                    const float d = l3::SegDist(p, sd.wcA[q], sd.wcB[q], v);
                                    if (std::isfinite(d)) own[q].push_back(d);
                                }
                            }
                            const float cover = std::clamp(tv.sbWcCover, 0.f, 1.f);
                            const float out   = std::clamp(tv.sbWcOutside, 0.f, 0.5f) * bfw.S;
                            std::string grow;
                            for (int q = 0; q < sd.wcN; ++q) {
                                auto&       d  = own[q];
                                const float r0 = R0[q];
                                if (d.size() < 4) {
                                    sd.wcA[q] = A0[q]; sd.wcB[q] = B0[q]; sd.wcR[q] = r0;
                                    grow += fmt::format(" | {}: kept r {:.2f} u (only {} skin points are nearest to it)", kWcName[wcRole[q]], r0, d.size());
                                    continue;
                                }
                                std::sort(d.begin(), d.end());
                                const float  want = std::ceil(cover * static_cast<float>(d.size())) - 1.f;
                                const size_t k    = (std::min)(d.size() - 1, static_cast<size_t>((std::max)(0.f, want)));

                                float        r1   = fitted[q] ? d[k] + out : (std::max)(r0, d[k] + out);
                                const float  lim  = 1.5f * bfw.S;
                                const bool   capd = r1 > lim;
                                if (capd) r1 = fitted[q] ? lim : (std::max)(r0, lim);
                                if (!std::isfinite(r1) || r1 <= 0.f) r1 = r0;
                                sd.wcR[q] = r1;
                                grow += fmt::format(" | {}: {} r {:.2f} -> {:.2f} u ({} skin points nearest it){}", kWcName[wcRole[q]],
                                                    fitted[q] ? fmt::format("FITTED (ends moved {:.2f} / {:.2f} u, fit r {:.2f} u, rms {:.2f} u, {} steps) then",
                                                                            l3::Len(l3::Sub(sd.wcA[q], A0[q])), l3::Len(l3::Sub(sd.wcB[q], B0[q])), rFit[q], rms[q], its[q])
                                                              : std::string("not fitted (too few points)"),
                                                    r0, r1, d.size(), capd ? " CAPPED at 1.5 x S" : "");
                            }
                            sd.wcLog += fmt::format(" | 105 % FIT, T2c REFIT (sbWcCover {:.2f}, sbWcOutside {:.3f} x S = {:.2f} u){}", cover, tv.sbWcOutside, out, grow);
                        }

                        const float wcScale = std::isfinite(tv.sbWcScale) ? std::clamp(tv.sbWcScale, 0.2f, 1.5f) : 1.f;
                        if (sd.wcN > 0 && wcScale != 1.f) {
                            const V3 oc = sd.centre[kCore];
                            for (int q = 0; q < sd.wcN; ++q) {
                                for (int k = 0; k < 3; ++k) {
                                    sd.wcA[q][k] = oc[k] + wcScale * (sd.wcA[q][k] - oc[k]);
                                    sd.wcB[q][k] = oc[k] + wcScale * (sd.wcB[q][k] - oc[k]);
                                }
                                sd.wcR[q] *= wcScale;
                            }
                        }

                        std::string moved;
                        for (int q = 0; q < sd.wcN; ++q) {
                            const int role = wcRole[q];
                            const float upU  = role == 0 ? tv.sbWcCentreUpU : role == 1 ? tv.sbWcUpperUpU : tv.sbWcLowerUpU;
                            const float outU = role == 0 ? tv.sbWcCentreOutU : role == 1 ? tv.sbWcUpperOutU : tv.sbWcLowerOutU;
                            const float fwdU = role == 0 ? tv.sbWcCentreFwdU : role == 1 ? tv.sbWcUpperFwdU : tv.sbWcLowerFwdU;
                            if (!std::isfinite(upU) || !std::isfinite(outU) || !std::isfinite(fwdU) || (upU == 0.f && outU == 0.f && fwdU == 0.f)) continue;
                            V3 off{ 0.f, 0.f, 0.f };
                            off = l3::At(off, upU, bfw.u);
                            off = l3::At(off, outU, bfw.o);
                            off = l3::At(off, fwdU, bfw.d);
                            sd.wcA[q] = l3::At(sd.wcA[q], 1.f, off);
                            sd.wcB[q] = l3::At(sd.wcB[q], 1.f, off);
                            moved += fmt::format(" {} up {:+.2f} out {:+.2f} fwd {:+.2f} u;", kWcName[role], upU, outU, fwdU);
                        }
                        if (!moved.empty()) sd.wcLog += " | MOVED (sbWc<Capsule>Up/Out/FwdU, after the size dial):" + moved;
                        sd.wcBc = bfw.Bc;

                        if (sd.wcN > 0) {
                            std::vector<int> nearN(static_cast<size_t>(sd.wcN), 0);
                            std::vector<float> pastMax(static_cast<size_t>(sd.wcN), 0.f);
                            int   outside  = 0;
                            float floatSum = 0.f, floatMax = 0.f, sinkMax = 0.f;
                            for (const auto& p : skin) {
                                float e = 1e9f;
                                int   best = -1;
                                for (int q = 0; q < sd.wcN; ++q) {
                                    const float eq = l3::SegDist(p, sd.wcA[q], sd.wcB[q], v) - sd.wcR[q];
                                    if (eq < e) { e = eq; best = q; }
                                }
                                if (!(best >= 0) || !std::isfinite(e)) continue;
                                ++nearN[static_cast<size_t>(best)];
                                if (e > 0.f) { ++outside; sinkMax = (std::max)(sinkMax, e); }
                                else {
                                    floatSum += -e;
                                    floatMax = (std::max)(floatMax, -e);
                                    pastMax[static_cast<size_t>(best)] = (std::max)(pastMax[static_cast<size_t>(best)], -e);
                                }
                            }
                            std::string caps;
                            float behindMax = -1e9f;
                            for (int q = 0; q < sd.wcN; ++q) {
                                const float dA = l3::Dot(l3::Sub(sd.wcA[q], bfw.Bc), bfw.d), dB = l3::Dot(l3::Sub(sd.wcB[q], bfw.Bc), bfw.d);
                                const float behind = sd.wcR[q] - (std::min)(dA, dB);
                                behindMax = (std::max)(behindMax, behind);
                                caps += fmt::format(" | {}: FINAL r {:.2f} u, length {:.2f} u (end to end), reaches {:+.2f} u BEHIND her chest-wall plane (- = in "
                                                    "front), stands past her skin max {:.2f} u over the {} mound point(s) nearest it",
                                                    kWcName[wcRole[q]], sd.wcR[q], l3::Len(l3::Sub(sd.wcB[q], sd.wcA[q])), behind, pastMax[static_cast<size_t>(q)],
                                                    nearN[static_cast<size_t>(q)]);
                            }
                            const size_t inN = skin.size() >= static_cast<size_t>(outside) ? skin.size() - static_cast<size_t>(outside) : 0;
                            sd.wcLog += fmt::format(" | SIZE sbWcScale {:.2f}{} (about her core's rest centre ({:.2f} {:.2f} {:.2f}), breast frame, u at scale 1){} | "
                                                    "deepest reach behind her chest-wall plane {:+.2f} u | over her {} MOUND skin points (of {}{}; the {:.1f} u nipple "
                                                    "protrusion + the skin {:.1f} u behind her chest wall not counted): {} inside it (it stands past them avg {:.2f} / "
                                                    "max {:.2f} u), {} outside it (max {:.2f} u)",
                                                    wcScale, wcScale == 1.f ? " (the fit as it is)" : "", sd.centre[kCore][0], sd.centre[kCore][1], sd.centre[kCore][2],
                                                    caps, behindMax, skin.size(), cloud.size(), defBody ? ", the DEFAULT body's layout points" : "", nipExcl,
                                                    wallBehind, inN, inN ? floatSum / static_cast<float>(inN) : 0.f, floatMax, outside, sinkMax);
                        }

                        if (wornS && tv.log >= 1.f) {
                            const WornState& ws = *wornS;
                            const char* fitOf = defBody ? "the DEFAULT body's layout points" : "HER LIVE SKIN";

                            std::string did;
                            if (ws.level < 2) did = "measured only - her World Collider is unchanged";
                            else if (ws.used) {
                                std::string caps;
                                for (int q = 0; q < sd.wcN; ++q)
                                    caps += fmt::format("{}{} r {:.2f} -> {:.2f} u", caps.empty() ? "" : ", ", kWcName[wcRole[q]], ws.firstR[static_cast<size_t>(q)],
                                                        sd.wcR[static_cast<size_t>(q)]);
                                did = fmt::format("her World Collider was fitted to the outermost surface ({} direction(s)): {} (before = each capsule's skin-tight "
                                                  "first fit, after = its final radius)", ws.dirs, caps);
                            } else
                                did = fmt::format("kept as fitted to {}: {}", defBody ? "the default body" : "her live skin", ws.keptWhy);

                            const bool wornFirst = s == 0 || sides[0].wcN == 0;
                            if (!ws.has3D || ws.worn.shapes.empty()) {
                                if (wornFirst)
                                    logger::info("HSB WC WORN {:08X} '{}': not measured - {}{}", a_rig.actorId, a_rig.actorName,
                                                 !ws.has3D ? std::string(ws.hasBip ? "the item in her body slot has no worn 3D" : "she has no biped data: no worn 3D to read")
                                                 : ws.skinOnly ? fmt::format("she wears nothing on her body but her skin, and no shape of it could be read ({} drawn "
                                                                             "skinned shape(s) met, {} parked more than 200 u away)", ws.worn.drawn, ws.worn.away)
                                                               : fmt::format("no drawn shape of {} could be read ({} drawn skinned shape(s) met, {} parked more than "
                                                                             "200 u away)", ws.item, ws.worn.drawn, ws.worn.away),
                                                 ws.level >= 2 ? fmt::format(" | sbWcWorn {}: her World Collider is kept as it was fitted, on both sides", ws.level)
                                                               : std::string());
                            } else if (ws.kept.empty() || ws.dirs < 12) {
                                logger::info("HSB WC WORN {:08X} '{}' {}: not measured - {} ({} drawn shape(s), {} read; {} point(s) kept within {:.2f} u of her "
                                             "breast's centre = her farthest mound point {:.2f} u + sbWcWornReachU {:.1f} u){}",
                                             a_rig.actorId, a_rig.actorName, bd.side,
                                             ws.kept.empty() ? fmt::format("no drawn shape of {} stands over her mound", ws.item)
                                                             : fmt::format("fewer than 12 directions hold a point ({} of {})", ws.dirs, kWornDirs),
                                             ws.worn.drawn, ws.worn.shapes.size(), ws.kept.size(), ws.r, ws.farU, ws.reach,
                                             ws.level >= 2 ? fmt::format(" | sbWcWorn {}: {}", ws.level, did) : std::string());
                            } else {
                                struct WornStat { int n{ 0 }; double sum{ 0.0 }; float most{ -1e9f }; int dirs{ 0 }; };
                                std::vector<WornStat> wornStat(ws.worn.shapes.size());
                                const auto wornDist = [&](const V3& a_p) {
                                    float e = 1e9f;
                                    for (int q = 0; q < sd.wcN; ++q) e = (std::min)(e, l3::SegDist(a_p, sd.wcA[q], sd.wcB[q], v) - sd.wcR[q]);
                                    return e;
                                };
                                for (const auto& kp : ws.kept) {
                                    const float e = wornDist(kp.p);
                                    if (!std::isfinite(e)) continue;
                                    auto& st = wornStat[static_cast<size_t>(kp.shape)];
                                    ++st.n;
                                    st.sum += e;
                                    st.most = (std::max)(st.most, e);
                                }
                                int    outN = 0;
                                double outSum = 0.0;
                                float  outMost = -1e9f;
                                for (int o : ws.outer) {
                                    if (o < 0) continue;
                                    const auto& kp = ws.kept[static_cast<size_t>(o)];
                                    const float e  = wornDist(kp.p);
                                    if (!std::isfinite(e)) continue;
                                    ++outN;
                                    outSum += e;
                                    outMost = (std::max)(outMost, e);
                                    ++wornStat[static_cast<size_t>(kp.shape)].dirs;
                                }
                                std::string over, byShape;
                                int listed = 0, more = 0;
                                for (size_t i = 0; i < wornStat.size(); ++i) {
                                    const auto& st = wornStat[i];
                                    if (!st.n) continue;
                                    if (listed >= 8) { ++more; continue; }
                                    ++listed;
                                    over += fmt::format("{}'{}' {} of {} points, standing avg {:+.2f} / most {:+.2f} u OUTSIDE her World Collider (- = inside)",
                                                        over.empty() ? "" : "; ", ws.worn.shapes[i].name, st.n, ws.worn.shapes[i].verts,
                                                        st.sum / static_cast<double>(st.n), st.most);
                                    if (st.dirs) byShape += fmt::format("{}'{}' {}", byShape.empty() ? "" : ", ", ws.worn.shapes[i].name, st.dirs);
                                }
                                if (more) over += fmt::format("; + {} more shape(s)", more);
                                logger::info("HSB WC WORN {:08X} '{}' {}: what she wears on her body: {}, {} drawn shape(s){} | over her mound, within {:.1f} u of "
                                             "her breast (no farther than {:.2f} u from her breast's centre): {} | THE OUTERMOST SURFACE ({} directions from her "
                                             "breast's centre): avg {:+.2f} / most {:+.2f} u outside her World Collider; outermost by shape: {} | {} {} | "
                                             "sbWcWorn {}: {}",
                                             a_rig.actorId, a_rig.actorName, bd.side, ws.item, ws.worn.drawn,
                                             ws.worn.unread ? fmt::format(" ({} of them could not be read)", ws.worn.unread) : std::string(), ws.reach, ws.r, over,
                                             outN, outN ? outSum / static_cast<double>(outN) : 0.0, outMost, byShape.empty() ? std::string("none") : byShape,
                                             ws.used ? "without sbWcWorn her World Collider is fitted to" : "her World Collider was fitted to", fitOf, ws.level, did);
                            }
                        }
                        sd.wcPresent = sd.wcN > 0;
                        if (!sd.wcPresent) sd.wcLog = " NOT built - no capsule could be fitted" + sd.wcLog;
                        else sd.wcLog = fmt::format(" her depth S {:.2f} u, gaps {:.1f} % S ({:.1f} % at the bottom)", bfw.S, 100.f * tv.sbWcGap,
                                                    100.f * tv.sbWcGapBottom) + sd.wcLog;
                    }
                }
                if (sd.topoB) {
                    if (tv.log >= 2.f)
                        for (int i = 0; i < kAllBodies; ++i) if (sd.present[i])
                            logger::info("HSB FIT {:08X} {} body {:2} ({}): centre ({:.2f} {:.2f} {:.2f}) r {:.2f} gap {:+.2f} under her skin, joint to {} at ({:.2f} {:.2f} "
                                         "{:.2f}) swing {:.1f} deg", a_rig.actorId, bd.side, i, LayName(i), sd.centre[i][0], sd.centre[i][1], sd.centre[i][2], sd.radius[i],
                                         sd.gapU[i], !sd.jointed[i] ? std::string("NOTHING (free)") : (sd.parent[i] < 0 ? std::string("the anchor") : std::string(LayName(sd.parent[i]))),
                                         sd.pivot[i][0], sd.pivot[i][1], sd.pivot[i][2], sd.cone[i] * 57.2958f);
                } else
                if (tv.log >= 2.f)
                    for (int i = 0; i < kAllBodies; ++i) if (sd.present[i])
                        logger::info("HSB FIT {:08X} {} body {:2} ({}): centre ({:.2f} {:.2f} {:.2f}) r {:.2f} half {:.2f} axis ({:.2f} {:.2f} {:.2f}) "
                                     "joint to {} at ({:.2f} {:.2f} {:.2f}) swing {:.1f} deg",
                                     a_rig.actorId, bd.side, i,
                                     i == 0 ? std::string("nipple") : (i == kCore ? std::string("CORE") : fmt::format("strand {} stage {}", BreastFit::StrandOf(i) + 1, BreastFit::StageOf(i) + 1)),
                                     sd.centre[i][0], sd.centre[i][1], sd.centre[i][2], sd.radius[i], sd.half[i], sd.axis[i][0], sd.axis[i][1], sd.axis[i][2],
                                     !sd.jointed[i] ? std::string("NOTHING (free)")
                                                    : (sd.parent[i] < 0 ? std::string("the anchor") : (sd.parent[i] == kCore ? std::string("the core") : fmt::format("body {}", sd.parent[i]))),
                                     sd.pivot[i][0], sd.pivot[i][1], sd.pivot[i][2], sd.cone[i] * 57.2958f);
            }

            if (tv.log >= 1.f && (!wcFitTxt[0].empty() || !wcFitTxt[1].empty()))
                logger::info("HSB WCFIT {:08X} '{}' {}{}{}", a_rig.actorId, a_rig.actorName, wcFitTxt[0], !wcFitTxt[0].empty() && !wcFitTxt[1].empty() ? " | " : "",
                             wcFitTxt[1]);

            const int slot = a_rig.slot;
            g_slotOwner[slot].store(owner, std::memory_order_relaxed);

            g_slotExclude[slot].store(mask ? mask : 0xFFFFFFFFu, std::memory_order_relaxed);
            g_slotLR[slot].store(tv.sbBreastVsBreast >= -0.5f ? tv.sbBreastVsBreast >= 0.5f : def->breastVsBreast, std::memory_order_relaxed);
            g_slotSame[slot].store(def->sameBreast, std::memory_order_relaxed);
            g_slotQuarter[slot].store(false, std::memory_order_relaxed);
            {
                std::uint32_t off = 0;
                for (const auto& sd : a_rig.sides) off |= sd.offMask;
                g_slotOff[slot].store(off, std::memory_order_relaxed);
            }
            a_rig.quarter = false;
            g_pairWorld[slot] = 0; g_pairActors[slot] = 0; g_pairHands[slot] = 0; g_pairHair[slot] = 0; g_pairBreast[slot] = 0;
            for (auto& c : g_pairOwn[slot]) c = 0;
            for (auto& c : g_pairWc[slot]) c = 0;
            g_pairTestRig[slot] = 0;

            if (rowsOn && rowsLvl >= 2) {
                bool allRows = !sides.empty();
                for (const auto& sd : sides) allRows &= sd.wcRows && sd.wcN > 0;
                if (!allRows)
                    for (auto& sd : sides)
                        if (sd.wcRows && sd.wcN > 0) {
                            sd.wcLog = " FELL BACK to wcBreastRows 1 - her other breast's rows could not be placed: both on her chest |" + sd.wcLog;
                            sd.wcN       = 0;
                            sd.rowsN     = 0;
                            sd.wcPresent = false;
                        }
            }
            bool wcAll = tv.sbWorld >= 0.5f && !sides.empty();
            for (const auto& sd : sides) wcAll &= sd.wcPresent || sd.wcRows;
            if (!wcAll)
                for (auto& sd : sides) {
                    if (sd.wcPresent) sd.wcLog = " DROPPED - her other breast has no World Collider, so both keep today's rules (as at sbWorld 0) |" + sd.wcLog;
                    sd.wcPresent = false;
                }
            g_slotWorld[slot].store(wcAll, std::memory_order_relaxed);
            g_slotArmUpper[slot].store(a_rig.armUpper, std::memory_order_relaxed);
            g_slotArmLow[slot].store(a_rig.armLow, std::memory_order_relaxed);
            g_slotLayB[slot].store(!sides.empty() && sides[0].topoB, std::memory_order_relaxed);
            g_slotLive[slot].store(true, std::memory_order_release);

            a_rig.sides = std::move(sides);
            a_rig.world.reset(world);
            a_rig.scale = scale;
            a_rig.clothBuilt = a_rig.cloth;

            a_rig.priv = nullptr;
            a_rig.privWhy.clear();
            a_rig.pcw = false;
            a_rig.one = false;
            a_rig.out = false;
            a_rig.pcwWhy.clear();
            a_rig.pcwCarries = 0;
            a_rig.copies.clear();
            a_rig.privUsSum = a_rig.privUsMax = 0.0;
            a_rig.privN = a_rig.rebases = a_rig.copyJumps = a_rig.copyBuilds = a_rig.copyParks = a_rig.copyUnparks = 0;
            a_rig.copyDropped = 0;
            a_rig.copyGone = 0;
            a_rig.copyUsSum = a_rig.copyUsMax = 0.0;

            a_rig.copyLastFrame = 0;
            a_rig.copyRearm     = -1;
            a_rig.segs.clear();
            a_rig.segsOk = false;
            ClearT3cReceipts(a_rig);
            a_rig.copyUsN = 0;
            a_rig.npcOffered = a_rig.npcRefGeneric = a_rig.npcRefCombat = 0;
            if (tv.sbWorld >= 1.5f) {
                std::string why;
                const auto refused = g_privRefused.find(a_rig.actorId);
                if (!wcAll) why = "not every breast of hers has a World Collider (HSB WC says why) - built as sbWorld 0 instead";

                else if (ObjectHold::PcwBreastGameOn())
                    why = ObjectHold::g_tune.pcwBreastGame > 0.5f ? "pcwab's PCW-off window (pcwBreastGame 1) - built in the game's world, as with 'PCW (beta)' unticked"
                                                                  : "the PCW is off (its start check has not passed: the PCW CHECK lines) - built in the game's world, as with 'PCW (beta)' unticked";
                else if (refused != g_privRefused.end())
                    why = "her private world failed earlier this session (" + refused->second + ") - built as sbWorld 1 from then on (a game load or a "
                          "REBUILD key tries it again)";
                else if (!PrivateWorld::Available(PrivateWorld::WorkerThreads(tv.sbPrivThreads), &why)) why = "the private world is not available: " + why;

                else if (BorrowPcw(a_rig)) {}
                else if (!(a_rig.priv = PrivateWorld::Create(&why))) why = "her private world could not be made: " + why;
                a_rig.privWhy = why;
                if (a_rig.priv && !a_rig.pcw) {

                    PrivateWorld::SetOwner(a_rig.priv, a_rig.actorId);
                    const auto& t = a_rig.sides[0].node->world.translate;
                    a_rig.org[0] = t.x * kSkyrimToHavok; a_rig.org[1] = t.y * kSkyrimToHavok; a_rig.org[2] = t.z * kSkyrimToHavok;
                }
            }

            void* const priv = a_rig.priv;
            const float zero3[3]{ 0.f, 0.f, 0.f };
            const float* O = priv ? a_rig.org : zero3;
            const float sm = scale * kSkyrimToHavok;

            a_rig.s1fAny = false;
            for (auto& sd : a_rig.sides) sd.s1f = false;

            const bool s1fKey    = ObjectHold::SbMassModel() == 1;

            const bool s1fLayB   = s1fKey && topoB && ObjectHold::SbMassLayBOn() && !PpbApi::IsExcludedActor(a_actor);
            const bool s1fMaster = s1fKey && (!topoB || s1fLayB);
            if (s1fMaster) S1fPlan(a_rig, place, s1fLayB ? topoF : nullptr, sm);

            a_rig.clAny = a_rig.clCapsAny = a_rig.clBoxAny = false;
            for (auto& sd : a_rig.sides) sd.cl = false;
            const bool clMaster = !s1fKey && ObjectHold::SbClassicOn();
            if (clMaster) ClassicPlan(a_rig, sm);

            const bool firmNipSoft = s1fKey && a_rig.s1fAny && ObjectHold::SbFirmNipSoftOn() && !PpbApi::IsExcludedActor(a_actor);
            NipRodPlan(a_rig, sm, firmNipSoft);
            int want = 0, wantJoints = 0, madeBodies = 0, madeJoints = 0, madeAnchors = 0;
            ListShapeReport coreLr;
            {
                WorldWriteLock lock(world);
                for (size_t s = 0; s < a_rig.sides.size(); ++s) {
                    auto& sd = a_rig.sides[s];
                    const auto& bd = *sd.def;
                    for (int i = 0; i < kAllBodies; ++i) want += sd.present[i] ? 1 : 0;
                    for (int i = 0; i < kAllBodies; ++i) if (sd.present[i]) wantJoints += sd.jointed[i] ? 1 : 0;
                    wantJoints += static_cast<int>(sd.extras.size());
                    float NR[9], Nq[4];
                    RotFromNi(sd.node->world.rotate, NR);
                    QuatFromRot(NR, Nq);
                    const float NP[3] = { sd.node->world.translate.x * kSkyrimToHavok - O[0], sd.node->world.translate.y * kSkyrimToHavok - O[1],
                                          sd.node->world.translate.z * kSkyrimToHavok - O[2] };
                    BodyDesc ad;
                    std::memcpy(ad.posM, NP, sizeof(NP));
                    std::memcpy(ad.quat, Nq, sizeof(Nq));
                    ad.lengthM    = 0.05f * kSkyrimToHavok;
                    ad.radiusM    = 0.5f * kSkyrimToHavok;
                    ad.massKg     = 1.f;
                    ad.keyframed  = true;
                    ad.filterInfo = AnchorWord(slot, static_cast<int>(s));
                    sd.anchor = priv ? CreateCapsuleBodyInHkpWorld(priv, ad) : CreateCapsuleBodyLocked(world, ad);
                    madeAnchors += sd.anchor ? 1 : 0;
                    sd.bodies.fill(nullptr);
                    sd.joints.fill(nullptr);
                    for (int i = 0; sd.anchor && i < kAllBodies; ++i) if (sd.present[i]) {
                        float o[3];
                        const float t[3] = { sd.centre[i][0] * sm, sd.centre[i][1] * sm, sd.centre[i][2] * sm };
                        MulVec(NR, t, o);

                        float exA[kMaxListChildren][3]{}, exB[kMaxListChildren][3]{}, exR[kMaxListChildren]{};
                        BodyDesc d;
                        d.posM[0] = NP[0] + o[0]; d.posM[1] = NP[1] + o[1]; d.posM[2] = NP[2] + o[2];
                        std::memcpy(d.quat, Nq, sizeof(Nq));
                        d.customEnds = true;
                        if (sd.back[i][0] != 0.f || sd.back[i][1] != 0.f || sd.back[i][2] != 0.f) {

                            d.endA[0] = d.endA[1] = d.endA[2] = 0.f;
                            for (int k = 0; k < 3; ++k) d.endB[k] = sd.back[i][k] * sm;
                        } else if (sd.half[i] > 1e-4f) {
                            for (int k = 0; k < 3; ++k) { d.endA[k] = -sd.half[i] * sd.axis[i][k] * sm; d.endB[k] = sd.half[i] * sd.axis[i][k] * sm; }
                        } else {
                            d.endA[0] = -kSphereHalfM; d.endB[0] = kSphereHalfM;
                        }
                        d.comAtOrigin        = true;
                        d.radiusM            = sd.radius[i] * sm;
                        d.inertiaMult        = tv.sbInertiaMult;
                        if (IsStrut(i) && !sd.topoB) {

                            const float L = 2.f * sd.half[i];
                            d.massKg         = kStrutMass * tv.sbMassMult;
                            d.inertiaIsoKgM2 = (std::max)(kStrutMass * L * L / 12.f, 0.05f) * sm * sm;
                            d.gravityFactor  = 0.1f * tv.sbGravityMult;
                        } else if (i == kCore) {

                            const int   n    = static_cast<int>(sd.ballC.size());
                            const auto& org  = sd.centre[kCore];
                            const auto& bone = bd.bones[bd.boneOfBody[BreastFit::BodyIndex(0, 0)]];
                            auto child = [&](int q, float a_a[3], float a_b[3]) {
                                const float c[3] = { (sd.ballC[q][0] - org[0]) * sm, (sd.ballC[q][1] - org[1]) * sm, (sd.ballC[q][2] - org[2]) * sm };
                                a_a[0] = c[0] - kSphereHalfM; a_a[1] = c[1]; a_a[2] = c[2];
                                a_b[0] = c[0] + kSphereHalfM; a_b[1] = c[1]; a_b[2] = c[2];
                            };
                            child(0, d.endA, d.endB);
                            d.radiusM = sd.ballR[0] * sm;
                            const int nx = std::clamp(n - 1, 0, kMaxListChildren - 1);
                            for (int q = 0; q < nx; ++q) { child(q + 1, exA[q], exB[q]); exR[q] = sd.ballR[q + 1] * sm; }
                            d.nExtra = nx;
                            d.extraA = exA;
                            d.extraB = exB;
                            d.extraR = exR;
                            const float sizeFac = std::clamp(sd.sizeRatio * sd.sizeRatio * sd.sizeRatio, 0.4f, 2.5f);
                            d.massKg         = tv.sbBallMass * sizeFac * tv.sbMassMult;

                            d.inertiaIsoKgM2 = (std::max)(0.4f * d.massKg * sd.radius[i] * sd.radius[i] * sm * sm, 1e-6f) *
                                               std::clamp(tv.sbBallInertiaMult, 1.f, 1000.f);
                            d.linearDamping  = BulletToHavokDamping(bone.linDampB) * tv.sbBodyDamping;
                            d.angularDamping = BulletToHavokDamping(bone.angDampB) * tv.sbBodyDamping;
                            d.gravityFactor  = bone.gravityFactor * tv.sbGravityMult;
                            if (sd.s1f) {

                                d.massKg         = sd.s1fShare * sd.breastMass * tv.sbMassMult;
                                d.inertiaIsoKgM2 = (std::max)(0.4f * d.massKg * sd.radius[i] * sd.radius[i] * sm * sm, 1e-6f) * ObjectHold::SbMassInertiaMult();
                                if (sd.s1fWeight == 1) d.gravityFactor = 0.f;
                            }
                        } else {
                            const auto& bone = bd.bones[bd.boneOfBody[sd.topoB ? sd.twinOf[i] : i]];
                            if (sd.massPlan[i] > 0.f) {

                                d.massKg         = sd.massPlan[i] * tv.sbMassMult;
                                d.inertiaIsoKgM2 = 0.4f * d.massKg * sd.radius[i] * sd.radius[i] * sm * sm;
                            } else {
                                d.massKg         = bone.mass * tv.sbMassMult;
                                d.inertiaIsoKgM2 = bone.inertia * sm * sm;
                            }
                            d.linearDamping      = BulletToHavokDamping(bone.linDampB) * tv.sbBodyDamping;
                            d.angularDamping     = BulletToHavokDamping(bone.angDampB) * tv.sbBodyDamping;
                            d.gravityFactor      = bone.gravityFactor * tv.sbGravityMult;
                            if (sd.s1f) d.gravityFactor = 0.f;

                            if (i == 0 && sd.nrOn)
                                d.inertiaIsoKgM2 = (0.4f * d.massKg * sd.radius[0] * sd.radius[0] + d.massKg * sd.nrL * sd.nrL / 3.f) * sm * sm;
                        }
                        d.friction           = def->friction;
                        if (sd.s1f && (i < kBodies || (sd.topoB && i != kCore)) && ObjectHold::SbShellFriction() > 0.f) d.friction = ObjectHold::SbShellFriction();
                        d.restitution        = tv.sbRestitution >= -0.5f ? tv.sbRestitution : def->restitution;
                        d.maxLinearVelocity  = tv.maxLinVel;
                        d.maxAngularVelocity = tv.maxAngVel;
                        d.filterInfo         = BreastWord(slot, static_cast<int>(s), i);
                        sd.mass[i]   = (std::max)(0.001f, d.massKg);
                        if ((sd.s1f || (sd.cl && sd.clCaps)) && i == kCore && priv) {

                            void* b = CreateCapsuleBodyDetached(d);
                            if (b) {
                                const int keys = ContactKeysOf(HkOf(b));
                                if (!SetContactReport(HkOf(b), 0, static_cast<std::uint8_t>(keys < 0 ? 0 : keys)) || !AddBodyToHkpWorld(priv, b)) b = nullptr;
                            }
                            sd.bodies[i] = b;
                        } else
                        sd.bodies[i] = priv ? CreateCapsuleBodyInHkpWorld(priv, d) : CreateCapsuleBodyLocked(world, d);
                        madeBodies += sd.bodies[i] ? 1 : 0;
                    }
                }
                coreLr = TakeListShapeReport();

                for (size_t s = 0; s < a_rig.sides.size(); ++s) {
                    auto& sd = a_rig.sides[s];
                    sd.wc       = nullptr;
                    sd.wcTpl    = nullptr;
                    sd.wcVsetOk = false;
                    if (!sd.wcPresent || !sd.anchor) continue;
                    ++want;
                    float NR[9], Nq[4];
                    RotFromNi(sd.node->world.rotate, NR);
                    QuatFromRot(NR, Nq);
                    const float NP[3] = { sd.node->world.translate.x * kSkyrimToHavok, sd.node->world.translate.y * kSkyrimToHavok,
                                          sd.node->world.translate.z * kSkyrimToHavok };
                    const auto& org = sd.centre[kCore];
                    float o[3];
                    const float t[3] = { org[0] * sm, org[1] * sm, org[2] * sm };
                    MulVec(NR, t, o);
                    auto rel = [&](const V3& p, float a_out[3]) { for (int k = 0; k < 3; ++k) a_out[k] = (p[k] - org[k]) * sm; };
                    float exA[2][3]{}, exB[2][3]{}, exR[2]{};
                    float bound = 0.f;
                    for (int q = 0; q < sd.wcN; ++q) {
                        float la = 0.f, lb = 0.f;
                        for (int k = 0; k < 3; ++k) {
                            la += (sd.wcA[q][k] - org[k]) * (sd.wcA[q][k] - org[k]);
                            lb += (sd.wcB[q][k] - org[k]) * (sd.wcB[q][k] - org[k]);
                        }
                        bound = (std::max)(bound, std::sqrt((std::max)(la, lb)) + sd.wcR[q]);
                    }
                    BodyDesc d;
                    d.posM[0] = NP[0] + o[0]; d.posM[1] = NP[1] + o[1]; d.posM[2] = NP[2] + o[2];
                    std::memcpy(d.quat, Nq, sizeof(Nq));
                    d.customEnds = true;
                    rel(sd.wcA[0], d.endA);
                    rel(sd.wcB[0], d.endB);
                    d.radiusM = sd.wcR[0] * sm;
                    for (int q = 1; q < sd.wcN; ++q) {
                        rel(sd.wcA[q], exA[q - 1]);
                        rel(sd.wcB[q], exB[q - 1]);
                        exR[q - 1] = sd.wcR[q] * sm;
                    }
                    d.nExtra             = sd.wcN - 1;
                    d.extraA             = exA;
                    d.extraB             = exB;
                    d.extraR             = exR;
                    d.comAtOrigin        = true;
                    d.massKg             = tv.sbWcMassKg;
                    d.inertiaIsoKgM2     = (std::max)(0.4f * d.massKg * bound * bound * sm * sm, 1e-6f);
                    d.inertiaMult        = 1.f;
                    d.linearDamping      = 0.f;
                    d.angularDamping     = 0.f;
                    d.gravityFactor      = 0.f;
                    d.friction           = def->friction;
                    d.restitution        = 0.f;
                    d.maxLinearVelocity  = tv.maxLinVel;
                    d.maxAngularVelocity = tv.maxAngVel;
                    d.keyframed          = false;
                    d.filterInfo         = BreastWord(slot, static_cast<int>(s), kWcBody);
                    sd.wcMass = d.massKg;
                    if (g_wcPcwNow) {

                        BodyDesc td = d;
                        td.keyframed      = true;
                        td.massKg         = 1.f;
                        td.inertiaIsoKgM2 = 0.01f;
                        float ra[3][3]{}, rb[3][3]{}, rr[3]{};
                        for (int k = 0; k < 3; ++k) { ra[0][k] = d.endA[k]; rb[0][k] = d.endB[k]; }
                        rr[0] = d.radiusM;
                        for (int q = 1; q < sd.wcN; ++q) {
                            for (int k = 0; k < 3; ++k) { ra[q][k] = exA[q - 1][k]; rb[q][k] = exB[q - 1][k]; }
                            rr[q] = exR[q - 1];
                        }
                        void* use = nullptr;
                        sd.wcTplReused = false;
                        for (auto it = a_rig.wcSpare.begin(); it != a_rig.wcSpare.end(); ++it) {
                            void* shk = it->n == sd.wcN ? HkOf(it->bhk) : nullptr;
                            if (shk && RewriteCapsules(shk, sd.wcN, ra, rb, rr)) {
                                use = it->bhk;
                                a_rig.wcSpare.erase(it);
                                ++g_wcTplReused;
                                sd.wcTplReused = true;
                                break;
                            }
                        }
                        if (!use && (use = CreateCapsuleBodyDetached(td)) != nullptr) ++g_wcTplNew;
                        if (use) SetFilterWord(HkOf(use), d.filterInfo);
                        sd.wcTpl      = use;
                        sd.wcTplN     = use ? sd.wcN : 0;
                        sd.wcTplStamp = ++g_wcTplStampNext;
                        RotFromQuat(d.quat, sd.wcPose.R);
                        for (int k = 0; k < 3; ++k) {
                            sd.wcPose.P[k] = d.posM[k];
                            sd.wcPose.v[k] = sd.wcPose.w[k] = 0.f;
                        }
                        sd.wcPoseFrame = g_frame;
                        madeBodies += use ? 1 : 0;
                    } else {
                        sd.wc     = CreateCapsuleBodyLocked(world, d);
                        madeBodies += sd.wc ? 1 : 0;
                    }
                    const auto r = TakeListShapeReport();
                    sd.wcListLog = d.nExtra == 0 ? std::string("one capsule (no list needed)")
                                 : r.fellBack    ? "*** the list FELL BACK to its first capsule alone: " + r.lastFailure
                                                 : fmt::format("a list of {}", d.nExtra + 1);

                    sd.pwc = nullptr;
                    sd.pwcVsetOk = false;
                    if (priv && tv.sbTestRig >= 0.5f && sd.wc) {
                        for (int k = 0; k < 3; ++k) d.posM[k] -= O[k];
                        sd.pwc  = CreateCapsuleBodyInHkpWorld(priv, d);
                        sd.pwcN = sd.wcN;
                        for (int k = 0; k < 3; ++k) { sd.pwcA[0][k] = d.endA[k]; sd.pwcB[0][k] = d.endB[k]; }
                        sd.pwcR[0] = d.radiusM;
                        for (int q = 1; q < sd.wcN; ++q) {
                            for (int k = 0; k < 3; ++k) { sd.pwcA[q][k] = exA[q - 1][k]; sd.pwcB[q][k] = exB[q - 1][k]; }
                            sd.pwcR[q] = exR[q - 1];
                        }
                        (void)TakeListShapeReport();
                    }
                }

                auto addJoint = [&](void* a_w, void* a_a, void* a_b) -> bool {
                    if (!priv) { AddJointLocked(world, a_w, a_a, a_b); return true; }
                    return AddJointToHkpWorld(priv, a_w, a_a, a_b);
                };
                for (size_t s = 0; madeBodies == want && madeAnchors == static_cast<int>(a_rig.sides.size()) && s < a_rig.sides.size(); ++s) {
                    auto& sd = a_rig.sides[s];
                    for (int i = 0; i < kAllBodies; ++i) if (sd.present[i]) {
                        if (!sd.jointed[i]) continue;

                        const int p = sd.parent[i];
                        const V3& piv = sd.pivot[i];
                        V3 tw{ sd.centre[i][0] - piv[0], sd.centre[i][1] - piv[1], sd.centre[i][2] - piv[2] };
                        const float tl = std::sqrt(tw[0] * tw[0] + tw[1] * tw[1] + tw[2] * tw[2]);
                        if (tl > 1e-4f) for (float& x : tw) x /= tl;
                        else tw = { 0.f, 1.f, 0.f };
                        const V3 pl = Perp(tw);
                        const V3 pc = p < 0 ? V3{ 0.f, 0.f, 0.f } : sd.centre[p];
                        JointDesc j;
                        for (int k = 0; k < 3; ++k) {
                            j.pivotA[k] = (piv[k] - sd.centre[i][k]) * sm;
                            j.pivotB[k] = (piv[k] - pc[k]) * sm;
                            j.twistA[k] = j.twistB[k] = tw[k];
                            j.planeA[k] = j.planeB[k] = pl[k];
                        }
                        j.twistLo  = -sd.twist[i];
                        j.twistHi  = sd.twist[i];
                        j.cone     = sd.cone[i];
                        j.tau      = tv.sbLimitTau;
                        j.friction = tv.sbJointFriction;
                        void* other = p < 0 ? sd.anchor : sd.bodies[p];
                        void* w = MakeRagdollJoint(HkOf(sd.bodies[i]), HkOf(other), j, GroupOf(slot, static_cast<int>(s), 0), &g_jointDefaults);
                        if (!w || !addJoint(w, sd.bodies[i], other)) break;
                        sd.joints[i] = w;
                        ++madeJoints;
                    }

                    for (auto& x : sd.extras) {
                        if (x.type == kExtraNipRod) {

                            void* const ob = x.b >= 0 && x.b < kAllBodies ? sd.bodies[x.b] : nullptr;
                            V3 tw{ -sd.back[0][0], -sd.back[0][1], -sd.back[0][2] };
                            const float tl = std::sqrt(tw[0] * tw[0] + tw[1] * tw[1] + tw[2] * tw[2]);
                            if (tl > 1e-4f) for (float& v : tw) v /= tl;
                            else tw = { 0.f, 1.f, 0.f };
                            const V3 pl = Perp(tw);
                            JointDesc j;
                            for (int k = 0; k < 3; ++k) {
                                j.pivotA[k] = sd.nrPA[k];
                                j.pivotB[k] = sd.nrPB[k];
                                j.twistA[k] = j.twistB[k] = tw[k];
                                j.planeA[k] = j.planeB[k] = pl[k];
                            }
                            j.twistLo  = -kExtraTwist;
                            j.twistHi  = kExtraTwist;
                            j.cone     = x.cone;
                            j.tau      = ObjectHold::SbNipRodTau();
                            j.friction = 0.f;
                            const float soft = ObjectHold::SbNipRodSoft();
                            std::string why;
                            void* w = nullptr;
                            if (!ob || !sd.bodies[0]) why = "the nipple or its partner body was not made";
                            else if (soft < 0.999f) w = MakeRagdollJointSoft(HkOf(sd.bodies[0]), HkOf(ob), j, GroupOf(slot, static_cast<int>(s), 0), soft, &why);
                            else {
                                w = MakeRagdollJoint(HkOf(sd.bodies[0]), HkOf(ob), j, GroupOf(slot, static_cast<int>(s), 0), &g_jointDefaults);
                                if (!w) why = "the ragdoll joint could not be made";
                            }
                            if (w && !addJoint(w, sd.bodies[0], ob)) {
                                why = "her world refused the joint (its wrapper leaked)";
                                w   = nullptr;
                            }
                            if (!w) {
                                if (sd.nrWhy.empty()) sd.nrWhy = why;
                                --wantJoints;
                                continue;
                            }
                            x.joint = w;
                            ++madeJoints;
                            continue;
                        }
                        if (x.type >= 5) {

                            const float zero[3]{ 0.f, 0.f, 0.f };
                            std::string why;

                            float strength = x.type == 5 ? tv.sbRingLinkStrength : tv.sbStarLinkStrength;

                            if (x.type == 5 && x.a >= 0 && x.a < (sd.topoB ? kAllBodies : kBodies) && x.b >= 0 && x.b < (sd.topoB ? kAllBodies : kBodies)) {
                                const float cut = ObjectHold::SbSoftUnder() * (1.f - ObjectHold::SbSoftLinkMult()) * (std::min)(sd.softW[x.a], sd.softW[x.b]);
                                if (cut > 0.f && cut < 1.f && std::isfinite(cut)) {
                                    strength *= 1.f - cut;
                                    sd.softLinkMin = sd.softLinkN ? (std::min)(sd.softLinkMin, strength) : strength;
                                    sd.softLinkMax = sd.softLinkN ? (std::max)(sd.softLinkMax, strength) : strength;
                                    ++sd.softLinkN;
                                }
                            }
                            void* w = MakeDistanceLink(HkOf(sd.bodies[x.a]), HkOf(sd.bodies[x.b]), zero, zero, x.rest * sm,
                                                       GroupOf(slot, static_cast<int>(s), 0), &why, strength);
                            if (!w) {
                                ++sd.linkFails;
                                if (sd.linkWhy.empty()) sd.linkWhy = why;
                                --wantJoints;
                                continue;
                            }
                            if (!why.empty()) {
                                ++sd.linkRigid;
                                if (sd.linkWhy.empty()) sd.linkWhy = why;
                            }
                            if (!addJoint(w, sd.bodies[x.a], sd.bodies[x.b])) {
                                ++sd.linkFails;
                                if (sd.linkWhy.empty()) sd.linkWhy = "her private world refused the link (a body not in it)";
                                --wantJoints;
                                continue;
                            }
                            x.joint = w;
                            ++madeJoints;
                            continue;
                        }
                        const V3& ca = sd.centre[x.a];
                        const V3& cb = sd.centre[x.b];
                        const V3 mid = x.type == 4 ? cb : V3{ 0.5f * (ca[0] + cb[0]), 0.5f * (ca[1] + cb[1]), 0.5f * (ca[2] + cb[2]) };
                        V3 tw{ ca[0] - cb[0], ca[1] - cb[1], ca[2] - cb[2] };
                        const float tl = std::sqrt(tw[0] * tw[0] + tw[1] * tw[1] + tw[2] * tw[2]);
                        if (tl > 1e-4f) for (float& v : tw) v /= tl;
                        else tw = { 0.f, 1.f, 0.f };
                        const V3 pl = Perp(tw);
                        JointDesc j;
                        for (int k = 0; k < 3; ++k) {
                            j.pivotA[k] = (mid[k] - ca[k]) * sm;
                            j.pivotB[k] = (mid[k] - cb[k]) * sm;
                            j.twistA[k] = j.twistB[k] = tw[k];
                            j.planeA[k] = j.planeB[k] = pl[k];
                        }
                        j.twistLo  = x.type == 4 ? -kStrutTwist : -kExtraTwist;
                        j.twistHi  = x.type == 4 ? kStrutTwist : kExtraTwist;
                        j.cone     = x.cone;
                        j.tau      = tv.sbLimitTau;
                        j.friction = tv.sbJointFriction;
                        void* w = MakeRagdollJoint(HkOf(sd.bodies[x.a]), HkOf(sd.bodies[x.b]), j, GroupOf(slot, static_cast<int>(s), 0), &g_jointDefaults);
                        if (!w || !addJoint(w, sd.bodies[x.a], sd.bodies[x.b])) break;
                        x.joint = w;
                        ++madeJoints;
                    }
                    if (sd.s1f) {

                        for (const auto& x : sd.extras) if (x.type >= 5 && x.joint) ++sd.s1fLinks;
                        auto& T = sd.s1fTally;
                        T = MassModel::Tally{};
                        const int ff = ObjectHold::SbMassForceFail();
                        void* const mass = sd.bodies[kCore];
                        const std::uint32_t grp = GroupOf(slot, static_cast<int>(s), 0);
                        auto note = [&](const std::string& a_w) { if (sd.s1fWhy.empty()) sd.s1fWhy = a_w; };

                        for (int i = 0; i < S1fN(sd); ++i) {
                            if (i == kCore) continue;
                            ++T.tiesWant;
                            if (ff == 1 && i == 0) { T.forced = true; note("sbMassForceFail 1 - the first tie refused on purpose"); continue; }
                            const float zero[3]{ 0.f, 0.f, 0.f };
                            const float pB[3] = { sd.s1fDl[i][0] * sm, sd.s1fDl[i][1] * sm, sd.s1fDl[i][2] * sm };
                            std::string why;
                            Engine::TieInfo ti;

                            const float tieS = MassModel::TieWant(i == 0 ? ObjectHold::SbTieNipple() : ObjectHold::SbTieRing(S1fStage(sd, i)));
                            void* w = MakeTie(HkOf(sd.bodies[i]), HkOf(mass), zero, pB, tieS, grp, &ti, &why);
                            if (!w) { note("a tie: " + why); continue; }
                            if (!addJoint(w, sd.bodies[i], mass)) { note("her PCW refused a tie"); continue; }
                            sd.s1fTie[i] = w;
                            sd.s1fTieMal[i]    = ti.malleable;
                            sd.s1fTieStrNow[i] = tieS;
                            ++T.tiesMade;
                            if (i == 0) sd.s1fTieInfo = ti;
                            if (i == 1) sd.s1fTieInfo1 = ti;
                        }

                        for (int i = 0; i < S1fN(sd); ++i) {
                            if (i == kCore) continue;
                            ++T.leashWant;
                            if (ff == 2 && i == 0) { T.forced = true; note("sbMassForceFail 2 - the first leash refused on purpose"); continue; }
                            SlideBoxDesc L;
                            for (int k = 0; k < 3; ++k) {
                                L.pivotPiece[k]  = sd.s1fDl[i][k] * sm;
                                L.pivotParent[k] = 0.f;
                                L.lo[k] = sd.s1fLeashLo[i][k];
                                L.hi[k] = sd.s1fLeashHi[i][k];
                                for (int c = 0; c < 3; ++c) L.axPiece[k][c] = L.axParent[k][c] = sd.s1fBasis[i][k][c];
                            }
                            std::string why;
                            void* w = MakeSlideBox(HkOf(mass), HkOf(sd.bodies[i]), L, grp, &why);
                            if (!w) { note("a leash: " + why); continue; }
                            if (!addJoint(w, sd.bodies[i], mass)) { note("her PCW refused a leash"); continue; }
                            sd.s1fLeash[i] = w;
                            ++T.leashMade;
                        }

                        if (sd.s1fBoxOn) {
                            ++T.boxWant;
                            if (ff == 3) { T.forced = true; note("sbMassForceFail 3 - the box refused on purpose"); }
                            else {
                                SlideBoxDesc B;
                                for (int k = 0; k < 3; ++k) {
                                    B.pivotPiece[k]  = sd.centre[kCore][k] * sm;
                                    B.pivotParent[k] = 0.f;
                                    B.lo[k] = sd.s1fBoxLo[k];
                                    B.hi[k] = sd.s1fBoxHi[k];
                                    for (int c = 0; c < 3; ++c) B.axPiece[k][c] = B.axParent[k][c] = sd.s1fBoxAx[k][c];
                                }
                                std::string why;
                                void* w = MakeSlideBox(HkOf(sd.anchor), HkOf(mass), B, grp, &why);
                                if (!w) note("the box: " + why);
                                else if (!addJoint(w, mass, sd.anchor)) note("her PCW refused the box");
                                else { sd.s1fBox = w; ++T.boxMade; }
                            }
                        }

                        if (sd.s1fRootBuild >= 1) {
                            for (int i = 1; i < S1fN(sd); ++i) {
                                if (i == kCore) continue;
                                const int st = S1fStage(sd, i);
                                if (st < 0 || st > (sd.s1fRootBuild >= 2 ? 1 : 0)) continue;
                                ++T.rootWant;
                                const float zero[3]{ 0.f, 0.f, 0.f };
                                const float pB[3] = { sd.centre[i][0] * sm, sd.centre[i][1] * sm, sd.centre[i][2] * sm };
                                const float rs    = MassModel::TieWant(ObjectHold::SbRootTie(st));
                                std::string why;
                                Engine::TieInfo ti;
                                void* w = MakeTie(HkOf(sd.bodies[i]), HkOf(sd.anchor), zero, pB, rs, grp, &ti, &why);
                                if (!w) { note("a root tie: " + why); continue; }
                                if (!addJoint(w, sd.bodies[i], sd.anchor)) { note("her PCW refused a root tie"); continue; }
                                sd.s1fRoot[i]       = w;
                                sd.s1fRootMal[i]    = ti.malleable;
                                sd.s1fRootStrNow[i] = rs;
                                ++T.rootMade;
                            }
                        }

                        for (int i = 1; sd.topoB && i < kAllBodies; ++i) {
                            if (i == kCore || S1fStage(sd, i) != 0) continue;
                            ++T.backWant;
                            const float bl2 = sd.back[i][0] * sd.back[i][0] + sd.back[i][1] * sd.back[i][1] + sd.back[i][2] * sd.back[i][2];
                            if (!(bl2 > 1e-6f)) { note("a base / skirt capsule has no back end (sbShellBackBase 0)"); continue; }
                            const float pA[3] = { sd.back[i][0] * sm, sd.back[i][1] * sm, sd.back[i][2] * sm };
                            const float pB[3] = { (sd.s1fDl[i][0] + sd.back[i][0]) * sm, (sd.s1fDl[i][1] + sd.back[i][1]) * sm, (sd.s1fDl[i][2] + sd.back[i][2]) * sm };
                            std::string why;
                            Engine::TieInfo ti;
                            void* w = MakeTie(HkOf(sd.bodies[i]), HkOf(mass), pA, pB, MassModel::TieWant(ObjectHold::SbTieRing(0)), grp, &ti, &why);
                            if (!w) { note("a back-end tie: " + why); continue; }
                            if (!addJoint(w, sd.bodies[i], mass)) { note("her PCW refused a back-end tie"); continue; }
                            sd.s1fBack[i] = w;
                            ++T.backMade;
                        }
                    }
                    if (sd.cl) {

                        auto& T = sd.clTally;
                        T = MassModel::Tally{};
                        void* const core = sd.bodies[kCore];
                        const std::uint32_t grp = GroupOf(slot, static_cast<int>(s), 0);
                        auto note = [&](const std::string& a_w) { if (sd.clWhy.empty()) sd.clWhy = a_w; };
                        const float free0 = MassModel::ClassicTieWant(false, ObjectHold::SbClassicTie(), ObjectHold::SbClassicTieFree());
                        if (!core || !sd.anchor) { T.forced = true; note("her core / anchor body was not made"); }
                        else if (ObjectHold::SbClassicTie() > 0.f) {
                            for (int i = 0; i < kBodies; ++i) {
                                ++T.tiesWant;
                                const float zero[3]{ 0.f, 0.f, 0.f };
                                const float pB[3] = { (sd.centre[i][0] - sd.centre[kCore][0]) * sm, (sd.centre[i][1] - sd.centre[kCore][1]) * sm,
                                                      (sd.centre[i][2] - sd.centre[kCore][2]) * sm };
                                std::string why;
                                Engine::TieInfo ti;
                                void* w = MakeTie(HkOf(sd.bodies[i]), HkOf(core), zero, pB, MassModel::TieWant(free0), grp, &ti, &why);
                                if (!w) { note("a tie: " + why); continue; }
                                if (!addJoint(w, sd.bodies[i], core)) { note("her PCW refused a tie"); continue; }
                                sd.clTie[i]    = w;
                                sd.clTieMal[i] = ti.malleable;
                                if (!Engine::SetTieStrength(ti.malleable, free0)) { note("a tie's strength could not be written (its malleable's vtable)"); continue; }
                                ++T.tiesMade;
                            }
                            sd.clTieStrNow = free0;
                        }
                        if (sd.clBoxOn && core && sd.anchor) {
                            ++T.boxWant;
                            SlideBoxDesc B;
                            for (int k = 0; k < 3; ++k) {
                                B.pivotPiece[k]  = sd.centre[kCore][k] * sm;
                                B.pivotParent[k] = 0.f;
                                B.lo[k] = sd.clBoxLo[k];
                                B.hi[k] = sd.clBoxHi[k];
                                for (int c = 0; c < 3; ++c) B.axPiece[k][c] = B.axParent[k][c] = sd.clBoxAx[k][c];
                            }
                            std::string why;
                            void* w = MakeSlideBox(HkOf(sd.anchor), HkOf(core), B, grp, &why);
                            if (!w) note("the box: " + why);
                            else if (!addJoint(w, core, sd.anchor)) note("her PCW refused the box");
                            else { sd.clBox = w; ++T.boxMade; }
                        }
                    }
                }
            }
            a_rig.built = true;
            if (madeAnchors != static_cast<int>(a_rig.sides.size()) || madeBodies != want || madeJoints != wantJoints) {
                const bool        wasPriv = a_rig.priv != nullptr;
                const bool        wasPcw  = a_rig.pcw;
                const std::string what    = fmt::format("only {} of {} bodies, {} of {} joints and {} anchors were made", madeBodies, want, madeJoints,
                                                        wantJoints, madeAnchors);
                Teardown(a_rig, true, what.c_str());
                if (wasPcw) {

                    RigWorld::RefuseBreastHold(a_rig.actorId, ("her breast's build in her PCW failed inside Havok: " + what).c_str());
                    logger::error("HSB PCW {:08X} '{}': her build in HER PCW failed inside Havok ({}) - she is built in a private world of her "
                                  "breast's own at the next scan", a_rig.actorId, a_rig.actorName, what);
                    return Fail(a_rig, "the build in her PCW failed - built in a private world of her breast's own next");
                }
                if (wasPriv) {

                    g_privRefused[a_rig.actorId] = "her private build failed inside Havok: " + what;
                    logger::error("HSB PRIVATE {:08X} '{}': her private build failed inside Havok ({}) - she is built in the GAME's world (sbWorld 1) at "
                                  "the next scan", a_rig.actorId, a_rig.actorName, what);
                    return Fail(a_rig, "the private build failed - built as sbWorld 1 next");
                }
                a_rig.gaveUp = true;
                logger::error("HSB GAVE UP {:08X} '{}': the build failed inside Havok - not retried until her 3D or the item changes", a_rig.actorId, a_rig.actorName);
                return Fail(a_rig, "build failed");
            }

            if (a_rig.s1fAny) {
                std::string bad;
                for (std::size_t s = 0; s < a_rig.sides.size(); ++s) {
                    const auto& sd = a_rig.sides[s];
                    if (!sd.s1f || (sd.topoB ? MassModel::WholeLayB(sd.s1fTally, kAllBodies - 1, kLayBBase, sd.s1fRootBuild >= 1) : MassModel::Whole(sd.s1fTally))) continue;
                    const auto& T = sd.s1fTally;
                    const std::string why = fmt::format("{} of {} ties, {} of {} leashes, {} of {} box{} made - {}", T.tiesMade, T.tiesWant, T.leashMade, T.leashWant,
                                                        T.boxMade, T.boxWant, (T.rootWant > 0 ? fmt::format(", {} of {} root ties (B63)", T.rootMade, T.rootWant) : std::string()) +
                                                            (sd.topoB ? fmt::format(", {} of {} back-end ties (B110)", T.backMade, T.backWant) : std::string()),
                                                        sd.s1fWhy.empty() ? std::string("?") : sd.s1fWhy);
                    g_s1fRefused[S1fKey(a_rig.actorId, s)] = why;
                    logger::error("HSB MASS {:08X} '{}' {}: the S1F build is NOT WHOLE ({}) - torn down before any step; this breast is built as TODAY's "
                                  "at the next scan (never a half model, never a rigid tie)", a_rig.actorId, a_rig.actorName, sd.def->side, why);
                    bad += fmt::format("{}{}", bad.empty() ? "" : ", ", sd.def->side);
                }

                bool half = false;
                for (std::size_t s = 0; s < a_rig.sides.size(); ++s)
                    half = half || (a_rig.sides[s].topoB && (!a_rig.sides[s].s1f || g_s1fRefused.contains(S1fKey(a_rig.actorId, s))));
                for (std::size_t s = 0; half && s < a_rig.sides.size(); ++s) {
                    const auto& sd = a_rig.sides[s];
                    if (!sd.topoB || g_s1fRefused.contains(S1fKey(a_rig.actorId, s))) continue;
                    g_s1fRefused[S1fKey(a_rig.actorId, s)] = sd.s1f ? std::string("her other breast could not be built STIFF: one kind of breast on a woman (B110)") : sd.s1fWhy;
                    logger::error("HSB MASS {:08X} '{}' {}: {} - both her breasts are built as TODAY's at the next scan", a_rig.actorId, a_rig.actorName, sd.def->side,
                                  g_s1fRefused[S1fKey(a_rig.actorId, s)]);
                    bad += fmt::format("{}{}", bad.empty() ? "" : ", ", sd.def->side);
                }
                if (!bad.empty()) {
                    Teardown(a_rig, true, ("S1F not whole on " + bad + " - rebuilt as today's breast").c_str(), true);
                    return Fail(a_rig, "S1F not whole on " + bad + " - that breast is rebuilt as TODAY's at the next scan");
                }
            }

            if (a_rig.clAny) {
                std::string bad;
                for (std::size_t s = 0; s < a_rig.sides.size(); ++s) {
                    const auto& sd = a_rig.sides[s];
                    if (!sd.cl || MassModel::ClassicWhole(sd.clTally)) continue;
                    const auto& T = sd.clTally;
                    const std::string why = fmt::format("{} of {} ties, {} of {} box made - {}", T.tiesMade, T.tiesWant, T.boxMade, T.boxWant,
                                                        sd.clWhy.empty() ? std::string("?") : sd.clWhy);
                    g_clRefused[S1fKey(a_rig.actorId, s)] = why;
                    logger::error("HSB CLASSIC {:08X} '{}' {}: the Classic build is NOT WHOLE ({}) - torn down before any step; this breast is built as "
                                  "TODAY's at the next scan (never a half Classic)", a_rig.actorId, a_rig.actorName, sd.def->side, why);
                    bad += fmt::format("{}{}", bad.empty() ? "" : ", ", sd.def->side);
                }
                if (!bad.empty()) {
                    Teardown(a_rig, true, ("Classic not whole on " + bad + " - rebuilt as today's breast").c_str(), true);
                    return Fail(a_rig, "Classic not whole on " + bad + " - that breast is rebuilt as TODAY's at the next scan");
                }
            }

            if (a_rig.nrAny) {
                std::string bad;
                for (std::size_t s = 0; s < a_rig.sides.size(); ++s) {
                    const auto& sd = a_rig.sides[s];
                    if (!sd.nrOn || sd.nrJoint == 0) continue;
                    bool made = false;
                    for (const auto& x : sd.extras) made = made || (x.type == kExtraNipRod && x.joint != nullptr);
                    if (made) continue;
                    const std::string why = sd.nrWhy.empty() ? std::string("?") : sd.nrWhy;
                    g_nrRefused[S1fKey(a_rig.actorId, s)] = why;
                    logger::error("HSB NIPROD {:08X} '{}' {}: the long nipple's deep joint was NOT made ({}) - torn down before any step; this breast keeps the BALL "
                                  "nipple at the next scan (never a rod without its joint)", a_rig.actorId, a_rig.actorName, sd.def->side, why);
                    bad += fmt::format("{}{}", bad.empty() ? "" : ", ", sd.def->side);
                }
                if (!bad.empty()) {
                    Teardown(a_rig, true, ("the long nipple not whole on " + bad + " - rebuilt with the ball nipple").c_str(), true);
                    return Fail(a_rig, "the long nipple not whole on " + bad + " - that breast keeps the ball nipple at the next scan");
                }
                NipRodBuildLines(a_rig);
            } else if (ObjectHold::SbNipRodS() > 0.f) {
                NipRodBuildLines(a_rig);
            }
            for (auto& sd : a_rig.sides)
                if (sd.linkFails)
                    logger::error("HSB LINKS {:08X} '{}' {}: {} skin link(s) could NOT be made - {} - the breast runs without them", a_rig.actorId,
                                  a_rig.actorName, sd.def->side, sd.linkFails, sd.linkWhy);

            if (tv.sbWorld >= 1.5f) {
                if (a_rig.priv) {
                    if (tv.sbTestRig >= 0.5f) BuildTestRig(a_rig, a_root);

                    const std::string whose =
                        a_rig.one ? fmt::format("HER PCW - pcwOne 2: the ONE world of this NPC, made and owned by PPB's rig world host - her "
                                                "rigs live in it when a rig plugin hosts her; her breast meets none of them (its own copies "
                                                "carry mark 0x{:02X}); origin = her Spine2 ({:.1f} {:.1f} {:.1f} u), shifted beyond {:.0f} m "
                                                "and carried by the host; the host books its ONE step with the larger of the rigs' and her "
                                                "breast's small-step counts; {}",
                                                kPcwOneMark, a_rig.org[0] / kSkyrimToHavok, a_rig.org[1] / kSkyrimToHavok,
                                                a_rig.org[2] / kSkyrimToHavok, kRebaseM,
                                                kOneBreastLeaves ? "a frozen breast leaves it and returns at rest"
                                                                 : "nothing of her breast ever leaves it: her breast is kept awake while a "
                                                                   "tenant is awake in it, and sleeps IN PLACE when her whole world sleeps")
                      : a_rig.pcw ? fmt::format("HER PCW - pcwOne 1: made and owned by PPB's rig world host, not by her breast; origin = her Spine2 "
                                                "({:.1f} {:.1f} {:.1f} u), shifted beyond {:.0f} m and carried by the host, never re-centred by her "
                                                "breast; the host books its ONE step with the small-step count her breast asks for, and ends it "
                                                "after her breast took its bodies out",
                                                a_rig.org[0] / kSkyrimToHavok, a_rig.org[1] / kSkyrimToHavok, a_rig.org[2] / kSkyrimToHavok, kRebaseM)
                                  : fmt::format("origin = her right anchor, re-based beyond {:.0f} m", kRebaseM);

                    logger::info("HSB PRIVATE {:08X} '{}': sbWorld 2 - her shells, core, bars, anchors and joints are in her OWN Havok world {} ({}"
                                 "), stepped on PPB's worker threads between two frames ({}); her World Colliders stay in the "
                                 "game's world for the Havok rigs only (hair, cloth, VRCD chains) and FOLLOW her breast - they never push it | copied into it "
                                 "every frame (sbPrivCopies {:g}): the player's HIGGS hands, HIGGS weapons and HELD objects (never an actor's body), PPB's finger "
                                 "boxes / wand / head box, her own forearms + hands{}, other NPCs' forearms + hands ({}); a source past {:.0f} m or unseen = its "
                                 "copy PARKED (inert), dropped at her world's next re-base (an NPC's: also once that NPC leaves the high process) | substeps "
                                 "{}ceil(dt x {:g}) <= {:g}{}",
                                 a_rig.actorId, a_rig.actorName, a_rig.priv, whose, PrivateWorld::Describe(), tv.sbPrivCopies,
                                 tv.sbShellOwnUpperArms >= 0.5f ? " + upper arms (sbShellOwnUpperArms 1: the middle + tip rings and the nipple only)"
                                                                : " (her upper arms not: sbShellOwnUpperArms 0)",
                                 tv.sbShellOtherArms < 0.5f ? std::string("NONE: sbShellOtherArms 0")
                                                            : fmt::format("within {:.1f} m of her breast, gate sbOtherArmsGate {:g}{}", kCopyRangeM + kNpcArmReachM,
                                                                          tv.sbOtherArmsGate,
                                                                          tv.sbOtherArmsGate >= 0.5f ? ": both of them a teammate / follower / potential follower / unique "
                                                                                                       "NPC, neither in combat; children never"
                                                                                                     : ": every NPC in range; children never"),
                                 kCopyRangeM, ::PhysSteps::FrameMode() == 2 ? "2 of frame / 2 (3 of frame / 3 over 1 / physStepsThreeBelowFps) - physSteps 2; at physSteps 0: " : "", tv.sbPrivStepHz, tv.sbPrivMaxSteps,

                                 fmt::format(" (+ the speed rule: up to {:g} so nothing travels more than {:.1f} cm per substep{}) | T3c COPIES: player-driven (HIGGS "
                                             "hands / weapons / held object, PPB's boxes / wand / head box, an NPC limb while held) KEYFRAMED; NPC bodies (her forearms "
                                             "/ hands / upper arms, other NPCs' forearms / hands) {} | gate {}",
                                             tv.sbPrivMaxStepsFast, 100.f * kCopySubstepM, tv.sbPrivMaxStepsFast < 0.5f ? " - OFF: sbPrivMaxStepsFast 0" : "",
                                             tv.sbCopyDynamic >= 0.5f
                                                 ? fmt::format("DYNAMIC + welded (sbCopyWeld {:.2f}; mass = the source's x sbCopyMassScale {:g}, clamped to {:g}-{:g} x "
                                                               "her heaviest shell; inertia {:g}x a solid capsule's; speed = the source's own + a correction <= {:g} "
                                                               "m/s = min(sbCopyVelAdd, sbCopyVelMax), never faster than sbCopyVelMax {:g} m/s RELATIVE TO HER; its "
                                                               "spin's correction <= that / its reach (>= {:.0f} cm))",
                                                               tv.sbCopyWeld, tv.sbCopyMassScale, tv.sbCopyMassMin, tv.sbCopyMassMax, kCopyInertiaMult,
                                                               (std::min)((std::max)(0.f, tv.sbCopyVelAdd), (std::max)(0.5f, tv.sbCopyVelMax)),
                                                               (std::max)(0.5f, tv.sbCopyVelMax), 100.f * kCopyArmMinM)
                                                 : std::string("KEYFRAMED too (sbCopyDynamic 0 - the A/B)"),
                                             tv.sbCopyGate >= 0.5f
                                                 ? fmt::format("ON (a new / remade / unparked / jumped copy, one whose collision came back, and every copy after a thaw / "
                                                               "reseat / a frame with no physics stays NON-COLLIDING until {:.1f} u clear of her shells{}; jump = an NPC "
                                                               "body's source moving > {:g} u, a player-driven one's > {:g} u per 1/90 s RELATIVE TO HER (her nearest breast "
                                                               "anchor's move this frame taken out); held her: the holding hand's copies ignore her while it holds her, then the gate)",
                                                               kCopyClearU,
                                                               tv.sbCopyGateSlowU > 0.f
                                                                   ? fmt::format(" OR only up to {:g} u inside them, not getting deeper and its source moving < {:g} u/s "
                                                                                 "relative to her", tv.sbCopyGateShallowU, tv.sbCopyGateSlowU)
                                                                   : std::string(" (the shallow + still release OFF: sbCopyGateSlowU 0)"),
                                                               tv.sbCopyJumpU, tv.sbCopyJumpPlayerU)
                                                 : std::string("OFF (sbCopyGate 0: a copy jumps at 0.5 m only, never held off)")) +
                                     (tv.sbTestRig >= 0.5f ? " | TEST RIG: " + a_rig.trLog : std::string()));

                    if (!a_rig.pcw && !a_rig.pcwWhy.empty())
                        logger::warn("HSB PCW {:08X} '{}': pcwOne {} asked for HER PCW - her breast is built in a private world of its OWN instead "
                                     "({}), exactly as with pcwOne 0 - {}", a_rig.actorId, a_rig.actorName, RigWorld::PcwLevel(), a_rig.priv,
                                     a_rig.pcwWhy);
                } else {
                    if (ObjectHold::PcwBreastGameOn())
                        logger::info("HSB PRIVATE {:08X} '{}': in the GAME's world, the PCW is off - {}", a_rig.actorId, a_rig.actorName, a_rig.privWhy);
                    else
                        logger::warn("HSB PRIVATE {:08X} '{}': sbWorld 2 asked, built in the GAME's world instead - {}", a_rig.actorId, a_rig.actorName, a_rig.privWhy);
                }
            }

            {
                const auto& lr = coreLr;
                for (const auto& sd : a_rig.sides) {
                    if (!sd.present[kCore]) {
                        if (tv.log >= 1.f)
                            logger::info("HSB BALL {:08X} '{}' {}: NOT built - {}", a_rig.actorId, a_rig.actorName, sd.def->side, sd.ballWhy);
                        continue;
                    }
                    float rMin = 99.f, rMax = 0.f;
                    for (float r : sd.ballR) { rMin = (std::min)(rMin, r); rMax = (std::max)(rMax, r); }
                    const float sizeFac = std::clamp(sd.sizeRatio * sd.sizeRatio * sd.sizeRatio, 0.4f, 2.5f);
                    std::string kids;
                    for (size_t q = 0; q < sd.ballOf.size(); ++q)
                        kids += fmt::format("{}{:02} {:.0f}%", q ? " " : "", sd.ballOf[q], q < sd.ballG.size() ? 100.f * sd.ballG[q] : 0.f);
                    logger::info("HSB BALL {:08X} '{}' {}: {} children (r {:.2f}..{:.2f} u) concentric with her skin spheres{}, surface under the skin BY LOCATION "
                                 "(mean {:.2f} u; her depth S {:.2f} u = HSB FIT's 'in front of the base ring centre'): [{}]; origin ({:.2f} {:.2f} {:.2f}) bounding "
                                 "r {:.2f} u (breast frame, u at scale 1) | mass {:.2f} kg (sbBallMass {:.1f} x size^3 {:.2f} x sbMassMult {:.2f}) | list shapes this "
                                 "build: {} built, {} fell back to ONE capsule{} | list self-check: {} | knobs: sbBallGapTop {:.0f} / Bottom {:.0f} / Inner {:.0f} / "
                                 "Outer {:.0f} / Front {:.0f} % S, sbBallHz {:.2f}, sbBallDamping {:.2f}, sbBallCarry {:.2f}, sbBallInertiaMult {:.0f} | no joint, no "
                                 "link: the 25 rest spots follow it (Drive), it never pushes back; collides with your hands / held objects / PPB's hand box{} "
                                 "ONLY (never her body, the world, other actors or its own spheres)",
                                 a_rig.actorId, a_rig.actorName, sd.def->side, sd.ballC.size(), rMin, rMax,
                                 sd.ballDropped ? fmt::format(" ({} dropped: thinner than sbBallMinChildU {:.2f} u or sbBallNNOff)", sd.ballDropped, tv.sbBallMinChildU) : std::string(),
                                 sd.ballGap, sd.ballS, kids, sd.centre[kCore][0], sd.centre[kCore][1], sd.centre[kCore][2], sd.radius[kCore],
                                 sd.mass[kCore], tv.sbBallMass, sizeFac, tv.sbMassMult, lr.built, lr.fellBack,
                                 lr.fellBack ? fmt::format(" *** that ball is its child 0 ALONE (one sphere r {:.2f} u on shell body {}): {}", sd.ballR[0], sd.ballOf[0],
                                                           lr.lastFailure)
                                             : std::string(),
                                 lr.first.empty() ? "ok (already read out on an earlier build this session)" : lr.first, 100.f * tv.sbBallGapTop,
                                 100.f * tv.sbBallGapBottom, 100.f * tv.sbBallGapInner, 100.f * tv.sbBallGapOuter, 100.f * tv.sbBallGapFront, tv.sbBallHz,
                                 tv.sbBallDamping, tv.sbBallCarry, tv.sbBallInertiaMult,
                                 g_slotWorld[slot].load(std::memory_order_relaxed) ? " (sbWorld 1: Havok hair meets the World Collider instead)" : " and Havok hair");

                    if (sd.softGapN > 0 && tv.log >= 1.f)
                        logger::info("HSB BALL {:08X} '{}' {}: soft gap (sbSoftUnder {:.2f}, sbSoftGapS {:.2f}): +{:.0f} % S x the region weight on {} children "
                                     "(the largest +{:.2f} u; the deepest soft gap now {:.2f} u = the dent before the inner shell), {} floored at sbBallMinChildU {:.2f} u (never dropped)",
                                     a_rig.actorId, a_rig.actorName, sd.def->side, ObjectHold::SbSoftUnder(), ObjectHold::SbSoftGapS(),
                                     100.f * ObjectHold::SbSoftUnder() * ObjectHold::SbSoftGapS(), sd.softGapN, sd.softGapMaxU,
                                     sd.softGapTotU, sd.softGapFloored, tv.sbBallMinChildU);
                }
            }

            if (tv.sbWorld >= 0.5f) {
                const bool t2 = g_slotWorld[slot].load(std::memory_order_relaxed);
                for (const auto& sd : a_rig.sides) {
                    if (!sd.wc && !sd.wcTpl) {
                        logger::info("HSB WC {:08X} '{}' {}: NO World Collider -{} | {}", a_rig.actorId, a_rig.actorName, sd.def->side,
                                     sd.wcLog.empty() ? std::string(" the body was not made") : sd.wcLog,
                                     t2 && sd.wcRows && sd.wcN == 0
                                         ? "her World Collider = her rows on her chest (wcBreastRows 1): her Spine2 core template carries them, her shells meet the "
                                           "player only, her breast stays in her PCW"
                                     : t2 ? "*** the filter is in sbWorld 1 for her but this breast has no World Collider - report this"
                                        : "her breasts run on TODAY's rules (as at sbWorld 0): the shells meet hair, the world, other actors as before");
                        continue;
                    }
                    if (sd.wcTpl) {
                        logger::info("HSB WC {:08X} '{}' {}: WORLD COLLIDER (a PCW template, rigs only) made - {} capsule(s) in ONE template in NO world (filter "
                                     "body {}; {}, she holds {} spare(s); session: new {} re-used {} dropped {}) | posed every frame on her breast's FITTED "
                                     "pose (the core's when no fit is trusted), offered to her PCW and her neighbours' PCWs only - NO game-world body "
                                     "(wcBreastPcw 1) | it NEVER pushes the breast |{} | shape: {} | it meets in a PCW: Havok hair {} (rows < {:g} skipped), "
                                     "Havok cloth {} - VRCD chain links: none (no game-world body) | her ragdoll parts: upper arms 0x{:08X}, forearms + "
                                     "hands 0x{:08X}, legs 0x{:08X} ({}) | the shells + core meet: the player's hands / weapon / held object / boxes / wand / head "
                                     "box + her forearms / hands ({}) + her upper arms ({}) + other actors' forearms / hands ({}){}",
                                     a_rig.actorId, a_rig.actorName, sd.def->side, sd.wcN, kWcBody, sd.wcTplReused ? "re-used" : "new", a_rig.wcSpare.size(),
                                     g_wcTplNew, g_wcTplReused, g_wcTplDropped, sd.wcLog, sd.wcListLog, tv.sbWcHair >= 0.5f ? "yes" : "no (sbWcHair 0)",
                                     tv.sbWcSkipRows, tv.sbWcCloth >= 0.5f ? "yes" : "no (sbWcCloth 0)", a_rig.armUpper, a_rig.armLow, a_rig.legMask,
                                     a_rig.armLog, tv.sbShellOwnArms >= 0.5f ? "sbShellOwnArms 1" : "sbShellOwnArms 0: not",
                                     tv.sbShellOwnUpperArms >= 0.5f ? "sbShellOwnUpperArms 1: the middle + tip rings and the nipple" : "sbShellOwnUpperArms 0: not",
                                     tv.sbShellOtherArms >= 0.5f ? "sbShellOtherArms 1" : "sbShellOtherArms 0: never",
                                     a_rig.priv ? " - in her PRIVATE world all of them as COPIES (HSB PRIVATE)" : "");
                        continue;
                    }
                    logger::info("HSB WC {:08X} '{}' {}: WORLD COLLIDER (follower, rigs only) built - {} capsule(s) in ONE dynamic body (filter body {}), "
                                 "{:.1f} kg, no gravity | it FOLLOWS her breast: kept on the shells' fitted pose every frame (position + turn, the jiggle "
                                 "included; the core's pose when the shape memory has no fit), sbWcWeld {:.2f} | it NEVER pushes the breast |{} | shape: {} | "
                                 "it meets: Havok hair {} (rows < {:g} skipped), Havok cloth {}, VRCD chain links {} - NOTHING else (never her body, other "
                                 "actors, the player, other World Colliders, the world, loose clutter) | her ragdoll parts: upper arms 0x{:08X}, forearms + "
                                 "hands 0x{:08X}, legs 0x{:08X} ({}) | the shells + core meet: the player's hands / weapon / held object / boxes / wand / head "
                                 "box + her forearms / hands ({}) + her upper arms ({}) + other actors' forearms / hands ({}){}",
                                 a_rig.actorId, a_rig.actorName, sd.def->side, sd.wcN, kWcBody, sd.wcMass, tv.sbWcWeld, sd.wcLog, sd.wcListLog,
                                 tv.sbWcHair >= 0.5f ? "yes" : "no (sbWcHair 0)", tv.sbWcSkipRows, tv.sbWcCloth >= 0.5f ? "yes" : "no (sbWcCloth 0)",
                                 tv.sbWcChains >= 0.5f ? "yes" : "no (sbWcChains 0)", a_rig.armUpper, a_rig.armLow, a_rig.legMask, a_rig.armLog,
                                 tv.sbShellOwnArms >= 0.5f ? "sbShellOwnArms 1" : "sbShellOwnArms 0: not",
                                 tv.sbShellOwnUpperArms >= 0.5f ? "sbShellOwnUpperArms 1: the middle + tip rings and the nipple" : "sbShellOwnUpperArms 0: not",
                                 tv.sbShellOtherArms >= 0.5f ? "sbShellOtherArms 1" : "sbShellOtherArms 0: never",
                                 a_rig.priv ? " - in her PRIVATE world all of them as COPIES (HSB PRIVATE)" : "");
                }

                const Side* sR = nullptr;
                const Side* sL = nullptr;
                for (const auto& sd : a_rig.sides) {
                    if ((!sd.wc && !sd.wcTpl) || sd.wcN <= 0 || !sd.node) continue;
                    (sd.def->side == 'R' ? sR : sL) = &sd;
                }
                if (sR && sL) {
                    auto W = [](const Side& a_s, const V3& a_p, float a_out[3]) {
                        const RE::NiPoint3 w = a_s.node->world * RE::NiPoint3(a_p[0], a_p[1], a_p[2]);
                        a_out[0] = w.x; a_out[1] = w.y; a_out[2] = w.z;
                    };
                    float bcR[3], bcL[3];
                    W(*sR, sR->wcBc, bcR);
                    W(*sL, sL->wcBc, bcL);
                    const float m[3]{ 0.5f * (bcR[0] + bcL[0]), 0.5f * (bcR[1] + bcL[1]), 0.5f * (bcR[2] + bcL[2]) };
                    float n[3]{ bcR[0] - bcL[0], bcR[1] - bcL[1], bcR[2] - bcL[2] };
                    const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                    static constexpr const char* kCapNm[5] = { "CENTRE", "UPPER-INNER", "LOWER-OUTER", "LOWER", "UPPER" };
                    auto nm = [&](const Side& a_s, int a_q) { return a_q >= 0 && a_q < a_s.wcN ? kCapNm[std::clamp(a_s.wcRole[static_cast<size_t>(a_q)], 0, 4)] : "-"; };
                    float best = 1e9f;
                    int   bi = -1, bj = -1;
                    std::string pairs;
                    for (int i = 0; i < sL->wcN; ++i)
                        for (int j = 0; j < sR->wcN; ++j) {
                            float la[3], lb[3], ra[3], rb[3];
                            W(*sL, sL->wcA[i], la); W(*sL, sL->wcB[i], lb);
                            W(*sR, sR->wcA[j], ra); W(*sR, sR->wcB[j], rb);
                            const float c = SegSegDist(la, lb, ra, rb) - sL->wcR[i] * sL->node->world.scale - sR->wcR[j] * sR->node->world.scale;
                            pairs += fmt::format("{}L {} x R {} {:+.2f}", pairs.empty() ? "" : ", ", nm(*sL, i), nm(*sR, j), c);
                            if (c < best) { best = c; bi = i; bj = j; }
                        }
                    std::string mid = "the midplane is undefined (her two base centres coincide)";
                    if (nl > 1e-4f) {
                        for (float& x : n) x /= nl;
                        auto reach = [&](const Side& a_s, float a_sigma) {
                            float lo = 1e9f;
                            for (int q = 0; q < a_s.wcN; ++q) {
                                float a[3], b[3];
                                W(a_s, a_s.wcA[q], a);
                                W(a_s, a_s.wcB[q], b);
                                const float da = a_sigma * ((a[0] - m[0]) * n[0] + (a[1] - m[1]) * n[1] + (a[2] - m[2]) * n[2]);
                                const float db = a_sigma * ((b[0] - m[0]) * n[0] + (b[1] - m[1]) * n[1] + (b[2] - m[2]) * n[2]);
                                lo = (std::min)(lo, (std::min)(da, db) - a_s.wcR[q] * a_s.node->world.scale);
                            }
                            return lo;
                        };
                        mid = fmt::format("each side vs the midplane halfway between her base centres ({:.2f} u apart): R {:+.2f} u, L {:+.2f} u (+ = it "
                                          "stays on its own side, - = it reaches past the midline)", nl, reach(*sR, 1.f), reach(*sL, -1.f));
                    }
                    logger::info("HSB WC {:08X} '{}': L/R MIDLINE OVERLAP (report only - no clamp in this build; sbWcScale {:.2f}): the smallest clearance "
                                 "between her left and right World Colliders = {:+.2f} u (game u at her size; - = they OVERLAP) between L {} and R {} | every "
                                 "pair: {} | {}",
                                 a_rig.actorId, a_rig.actorName, std::isfinite(tv.sbWcScale) ? std::clamp(tv.sbWcScale, 0.2f, 1.5f) : 1.f, best,
                                 nm(*sL, bi), nm(*sR, bj), pairs, mid);
                }
            }

            for (const auto& sd : a_rig.sides) {
                if (!sd.layer1Log.empty())
                    logger::info("HSB LAYER1 {:08X} '{}' {}: outer spheres EDITED live (sbSphereNN*): {}", a_rig.actorId, a_rig.actorName, sd.def->side, sd.layer1Log);
                if (!sd.shellCapLog.empty())
                    logger::info("HSB SHELLCAP {:08X} '{}' {}: {}", a_rig.actorId, a_rig.actorName, sd.def->side, sd.shellCapLog);
            }

            std::string shapeLog;
            for (auto& sd : a_rig.sides) {
                std::vector<double> m(sd.topoB ? kAllBodies - 1 : kBodies);
                std::vector<std::array<double, 3>> r(sd.topoB ? kAllBodies - 1 : kBodies);
                double mt[4]{};
                float rMin[4] = { 99.f, 99.f, 99.f, 99.f }, rMax[4]{};
                if (sd.topoB)
                    for (int i = kCore + 1; i < kAllBodies; ++i) {
                        const int j = SmJ(i);
                        m[j] = sd.mass[i];
                        for (int k = 0; k < 3; ++k) r[j][k] = static_cast<double>(sd.centre[i][k]) * sm;
                        mt[1] += sd.mass[i];
                        rMin[1] = (std::min)(rMin[1], sd.radius[i]);
                        rMax[1] = (std::max)(rMax[1], sd.radius[i]);
                    }
                for (int i = 0; i < kBodies; ++i) {
                    m[i] = sd.mass[i];
                    for (int k = 0; k < 3; ++k) r[i][k] = static_cast<double>(sd.centre[i][k]) * sm;
                    const int g = i == 0 ? 0 : 1 + (sd.topoB ? BreastFit::TopoStage(sd.topo, i) : BreastFit::StageOf(i));
                    mt[g] += sd.mass[i];
                    rMin[g] = (std::min)(rMin[g], sd.radius[i]);
                    rMax[g] = (std::max)(rMax[g], sd.radius[i]);
                }
                ShapeMatch::Prepare(m, r, sd.smRest);
                sd.smFit = {};
                shapeLog += fmt::format(" | {}: rest shape {}; MASS {:.3f} kg ({}: her breast {:.2f}x the default body's size) = nipple {:.3f} + base ring {:.3f} + "
                                        "middle {:.3f} + tips {:.3f}; SPHERES r nipple {:.2f}, base {:.2f}-{:.2f}, middle {:.2f}-{:.2f}, tips {:.2f}-{:.2f} u "
                                        "(overlap {:.2f}, cap {:.2f}); jiggle directions (anchor frame) up ({:.2f} {:.2f} {:.2f}) out ({:.2f} {:.2f} {:.2f})",
                                        sd.def->side, sd.smRest.ok ? "OK" : "FAILED (the 0.4.x springs run instead)", mt[0] + mt[1] + mt[2] + mt[3],
                                        sd.breastMass > 0.f ? fmt::format("sbBreastMass {:.2f}", tv.sbBreastMass) : std::string("the XML's masses"), sd.sizeRatio,
                                        mt[0], mt[1], mt[2], mt[3], rMin[0], rMin[1], rMax[1], rMin[2], rMax[2], rMin[3], rMax[3], tv.sbSphereOverlap,
                                        tv.sbShellRadius, sd.upA[0], sd.upA[1], sd.upA[2], sd.outA[0], sd.outA[1], sd.outA[2]);
            }
            if (s1fMaster && ObjectHold::SbMassLogOn() && tv.log >= 1.f) S1fBuildLines(a_rig, sm);
            if (clMaster && ObjectHold::SbMassLogOn() && tv.log >= 1.f) ClassicBuildLines(a_rig, sm);
            a_rig.builtGen = g_rebuildGen;
            if (a_rig.pcw) {
                PpbLips::NoteHomeStands(a_rig.actorId);
                PpbPelvis::NoteHomeStands(a_rig.actorId);
            }
            WriteRest(a_rig);
            float mNip = 0.f, mBase = 0.f, inv[3]{};
            ReadBackMass(HkOf(a_rig.sides[0].bodies[0]), mNip, inv);
            ReadBackMass(HkOf(a_rig.sides[0].bodies[BreastFit::BodyIndex(0, 0)]), mBase, inv);
            std::memcpy(a_rig.lastPos, &a_rig.sides[0].node->world.translate.x, sizeof(a_rig.lastPos));
            a_rig.frames = 0;
            a_rig.firstWriteLogged = false;
            a_rig.lastFail.clear();

            if (s1fKey && topoB && ObjectHold::SbMassLayBOn()) {
                if (!s1fLayB) ownRcpt += " | S1F: NOT BUILT - the adult gate refused her (PpbApi::IsExcludedActor) - today's springs on the layout-B pieces";
                else for (const auto& sd : a_rig.sides) ownRcpt += fmt::format(" | S1F: {} {}", sd.def->side, S1fLayBText(sd, sm));
            }
            static bool defaultsLogged = false;
            if (!defaultsLogged && !g_jointDefaults.empty()) { defaultsLogged = true; logger::info("HSB {}", g_jointDefaults); }
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            logger::info("HSB BUILD {:08X} '{}' softbody={} ({}): 2 breasts x {} bodies (nipple + {} strands x {}{}) + {} joints + {} anchors in {:.2f} ms; scale {:.3f}; "
                         "slot {} groups 0x{:04X}+; her ragdoll group 0x{:04X}{}; never touched:{}{}; her chest: {} (swing x{:.2f}, spring x{:.2f}); "
                         "mass read back nipple {:.2f} kg, strand base {:.2f} kg; cone mode {}; read: {}; OUTPUT: {}{}",
                         a_rig.actorId, a_rig.actorName, def->name, a_rig.viaItem ? "test item" : "AUTOMATIC", want / (std::max)(1, static_cast<int>(a_rig.sides.size())),
                         kStrands, kStages, std::string(a_rig.sides[0].present[kCore] ? " + the ball" : "") + (a_rig.sides[0].present[kStrutBase] && !a_rig.sides[0].topoB ? " + 4 bars" : ""),
                         madeJoints, madeAnchors, ms,
                         scale, slot, GroupOf(slot, 0, 0), owner, owner ? "" : " (UNKNOWN - her body is ignored)", excl.empty() ? " -" : excl,
                         mask ? "" : " -> NOTHING resolved: her whole body is ignored", ClothName(a_rig.cloth), clothCone, ClothHzOf(tv, a_rig.cloth), mNip, mBase,
                         mode, readSrc,
                         a_rig.chain ? fmt::format("her body '{}' is skinned to the CBBE / 3BA breast CHAIN -> L/R Breast01/02/03 ride the base / middle / "
                                                   "tip ring (CBPC stopped on those 6 bones for her)", a_rig.bodyShape)
                                     : fmt::format("her body '{}' is her OWN SKIN: PPB's own bones per breast (PPB_Br*, those in her 3D) ride their shells; none of GT Softbody's, nothing asked of "
                                                   "FSMP{}", a_rig.bodyShape,
                                                   a_rig.sides[0].chainAlso
                                                       ? " + her CBBE / 3BA CHAIN ALSO driven from the same rings (sbChainAlso: L/R Breast01/02/03 = base / "
                                                         "middle / tip ring; CBPC stopped on those 6 bones - her skin or clothes on the chain follow too)"
                                                       : (a_rig.chainAlsoWhy.empty() ? std::string()
                                                                                     : fmt::format(" (sbChainAlso 1 but her chain is NOT driven: {} - CBPC keeps it)",
                                                                                                   a_rig.chainAlsoWhy))),
                         ownRcpt.empty() ? std::string() : " | " + ownRcpt);

            {
                std::string blk, why;
                Engine::ShapeRead sr;
                float pU[3]{}, rR[9]{};
                const auto* nf = CapsuleDescriptor::NewFamilyOf(a_actor);
                if (!nf) why = "not a rebuilt family (no descriptor)";
                else if (!world) why = "no physics world";
                else {
                    bool ok = false;
                    {
                        WorldReadLock lock(world);
                        void* hk = GrabDiag::SlotBodyRaw(a_actor, 6, false);
                        ok = hk && GrabDiag::SlotBodyPoseU(a_actor, 6, pU, rR) && Engine::ReadShapeLocal(hk, sr);
                    }
                    const int cnt = static_cast<int>(nf->slots[6].count);
                    if (!ok) why = "her Spine2 ragdoll body / its shape could not be read";
                    else if (sr.kind != 2) why = "her Spine2 shape is not a list of capsules";
                    else if (sr.n != cnt || !nf->slots[6].children) why = fmt::format("her Spine2 list holds {} capsule(s), her family's descriptor {}", sr.n, cnt);
                }
                for (size_t s = 0; why.empty() && s < a_rig.sides.size() && s < place.size(); ++s) {
                    const auto& sd = a_rig.sides[s];
                    const auto& bd = def->breasts[s];
                    if (!sd.node) continue;
                    const BFrame bfw = FrameOf(place[s], bd.roots, sd.upA);
                    if (!bfw.ok || !(bfw.S > 0.5f)) {
                        blk += fmt::format(" | {}: no breast frame ({})", bd.side, bfw.why);
                        continue;
                    }
                    bool        defBody    = false;
                    const auto  cloud      = l3::SkinOf(place[s], defBody);
                    const V3    nwWall     = ChestWallNormal(bd.roots, bfw.N);
                    const float wallBehind = (std::max)(0.f, tv.sbCapWallBehindU), nipExcl = (std::max)(0.f, tv.sbCapNipExclU);
                    std::vector<V3> skin;
                    for (const auto& q : cloud)
                        if (l3::Dot(l3::Sub(q, bfw.c0), nwWall) > -wallBehind && l3::Len(l3::Sub(q, bfw.N)) > nipExcl) skin.push_back(q);

                    const RE::NiTransform inv = sd.node->world.Invert();
                    const float           sc  = sd.node->world.scale;
                    V3    ca[3]{}, cb[3]{};
                    float cr[3]{};
                    bool  have[3]{};
                    for (int c = 0; c < sr.n && c < Engine::kMaxListChildren; ++c) {
                        const auto& cd = nf->slots[6].children[c];
                        if (!(cd.flags & CapsuleDescriptor::kCollider) || cd.part != CapsuleDescriptor::BodyPart::Breast || cd.side != bd.side) continue;
                        if (cd.level < 1 || cd.level > 3) continue;
                        const int L = cd.level - 1;
                        float     w[2][3];
                        for (int e = 0; e < 2; ++e) {
                            const float* m = e ? sr.b[c] : sr.a[c];
                            const float  u[3] = { m[0] / kSkyrimToHavok, m[1] / kSkyrimToHavok, m[2] / kSkyrimToHavok };
                            for (int i = 0; i < 3; ++i) w[e][i] = rR[i * 3 + 0] * u[0] + rR[i * 3 + 1] * u[1] + rR[i * 3 + 2] * u[2] + pU[i];
                        }
                        const RE::NiPoint3 pa = inv * RE::NiPoint3(w[0][0], w[0][1], w[0][2]);
                        const RE::NiPoint3 pb = inv * RE::NiPoint3(w[1][0], w[1][1], w[1][2]);
                        const float        r  = (sr.r[c] / kSkyrimToHavok) / (sc > 1e-4f ? sc : 1.f);
                        if (!(std::isfinite(r) && r > 0.f && std::isfinite(pa.x + pa.y + pa.z + pb.x + pb.y + pb.z))) continue;
                        ca[L]   = V3{ pa.x, pa.y, pa.z };
                        cb[L]   = V3{ pb.x, pb.y, pb.z };
                        cr[L]   = r;
                        have[L] = true;
                    }
                    int    nearN[3]{}, poke = 0;
                    float  gMin[3] = { 1e9f, 1e9f, 1e9f };
                    double gSum[3]{};
                    V3     v{};
                    for (const auto& q : skin) {
                        float e    = 1e9f;
                        int   best = -1;
                        for (int L = 0; L < 3; ++L) {
                            if (!have[L]) continue;
                            const float eq = l3::SegDist(q, ca[L], cb[L], v) - cr[L];
                            if (eq < e) { e = eq; best = L; }
                        }
                        if (best < 0 || !std::isfinite(e)) continue;
                        ++nearN[best];
                        gMin[best] = (std::min)(gMin[best], e);
                        gSum[best] += e;
                        if (e < 0.f) ++poke;
                    }
                    static constexpr const char* kLvl[3] = { "Upper", "Middle", "Lower" };
                    std::string t;
                    for (int L = 0; L < 3; ++L) {
                        if (!have[L]) { t += fmt::format(" {}: none;", kLvl[L]); continue; }
                        if (!nearN[L]) { t += fmt::format(" {}: r {:.2f} u, nearest to no mound point;", kLvl[L], cr[L]); continue; }
                        const float avg = static_cast<float>(gSum[L] / nearN[L]);
                        t += fmt::format(" {}: r {:.2f} u, gap to her skin min {:+.2f} / avg {:+.2f} u ({:.0f} / {:.0f} % of her depth) over {} point(s);", kLvl[L], cr[L],
                                         gMin[L], avg, 100.f * gMin[L] / bfw.S, 100.f * avg / bfw.S, nearN[L]);

                        if (L == 2) {
                            float      tIn = 0.f;
                            const bool met = l3::PokeTravel(bfw.N, l3::Unit(l3::Sub(bfw.N, bfw.c0)), ca[L], cb[L], cr[L], 2.f * bfw.S, tIn);
                            t += met ? fmt::format(" straight-in from her nipple meets it after {:.2f} u ({:.0f} % of her depth);", tIn, 100.f * tIn / bfw.S)
                                     : std::string(" straight-in from her nipple never meets it (within 2 x her depth);");
                        }
                    }

                    {
                        double qSum[4]{};
                        int    qN[4]{}, boN = 0, boBehind = 0;
                        float  boPast = 0.f;
                        for (const auto& q : cloud) {
                            const V3    rq   = l3::Sub(q, bfw.c0);
                            const float wall = l3::Dot(rq, nwWall);
                            if (!(l3::Len(l3::Sub(q, bfw.N)) > nipExcl) || !(wall > -(wallBehind + 3.f))) continue;
                            const bool kept = wall > -wallBehind;
                            float      e    = 1e9f;
                            for (int L = 0; L < 3; ++L)
                                if (have[L]) e = (std::min)(e, l3::SegDist(q, ca[L], cb[L], v) - cr[L]);
                            if (!(e < 1e8f) || !std::isfinite(e)) continue;
                            const int qd = (l3::Dot(rq, bfw.u) >= 0.f ? 0 : 2) + (l3::Dot(rq, bfw.o) >= 0.f ? 1 : 0);
                            if (kept) {
                                qSum[qd] += e;
                                ++qN[qd];
                            }
                            if (qd == 3 && e < 0.f) {
                                boPast = (std::max)(boPast, -e);
                                ++boN;
                                if (!kept) ++boBehind;
                            }
                        }
                        auto qa = [&](int a_q) { return qN[a_q] ? fmt::format("{:+.2f}", qSum[a_q] / qN[a_q]) : std::string("-"); };
                        t += fmt::format(" quarters, gap avg: top-inner {} / top-outer {} / bottom-inner {} / bottom-outer {} u; bottom-outer: stands past her skin "
                                         "max {:.2f} u over {} point(s) ({} behind her breast's base plane);", qa(0), qa(1), qa(2), qa(3), boPast, boN, boBehind);
                    }
                    blk += fmt::format(" | {} (depth S {:.2f} u, {} mound point(s){}):{} points it pokes through: {}", bd.side, bfw.S, skin.size(),
                                       defBody ? ", the DEFAULT body's layout points" : "", t, poke);
                }
                logger::info("HSB BLOCKER {:08X} '{}': her ragdoll's Spine2 breast colliders vs her mound skin (u at scale 1; + = under her skin; the old layer 3 "
                             "sat 5-20 % of S under it){}", a_rig.actorId, a_rig.actorName, why.empty() ? blk : " - not measured: " + why);
            }

            CentrePub   centreNew;
            int         centreDo = 0;
            std::string centreSides, centreWhy;
            {
                a_rig.centreWait   = false;
                a_rig.centreHad[0] = a_rig.centreHad[1] = false;
                a_rig.centreCup    = 0.f;
                const int   follow = ObjectHold::SbCentreFollow();
                const float reach = ObjectHold::SbCentreReachS(), skinU = ObjectHold::SbCentreSkinU();
                const float projS = ObjectHold::SbCentreProjS(), gain = ObjectHold::SbCentreProjGain();
                const auto* nf    = CapsuleDescriptor::NewFamilyOf(a_actor);
                int         roleN = 0;
                if (nf && nf->slots[6].children)
                    for (int c = 0; c < static_cast<int>(nf->slots[6].count); ++c) {
                        const auto rl = nf->slots[6].children[c].role;
                        if (rl == CapsuleDescriptor::Role::BreastColliderLowerR || rl == CapsuleDescriptor::Role::BreastColliderLowerL) ++roleN;
                    }
                GrabDiag::CentrePreView pv;
                if (!roleN)
                    centreWhy = "not a rebuilt family with a centre breast collider";
                else if (!GrabDiag::CentrePreSlide(a_rig.actorId, pv)) {
                    centreDo         = 2;
                    a_rig.centreWait = true;
                    centreWhy        = "CapFix has not dressed her yet - her breast is rebuilt once it has (CentreCompare) and her slide solved then";
                } else if (!(std::isfinite(pv.es) && pv.es > 1e-4f)) {
                    centreDo  = 2;
                    centreWhy = fmt::format("her capsule scale at CapFix's last dress is not usable ({}) - her last slide stays", pv.es);
                }
                if (roleN && centreWhy.empty()) {
                    a_rig.centreCup = pv.cup;
                    const auto& rtS2 = BodyDiskCore::kRingRt[2];
                    std::string rule;
                    int         noSlide = 0;
                    for (size_t s = 0; s < a_rig.sides.size() && s < place.size(); ++s) {
                        const auto& sd = a_rig.sides[s];
                        const auto& bd = def->breasts[s];
                        const int   si = bd.side == 'L' ? 1 : 0;
                        std::string w;
                        if (!sd.node)
                            w = "no breast node";
                        else if (!pv.ok[si])
                            w = pv.pinned[si] ? "pinned by a sculpt knob / her npcCap ROLE line - never slid" : "CapFix holds no fit of it";
                        else {
                            a_rig.centreHad[si] = true;
                            for (int k = 0; k < 3; ++k) {
                                a_rig.centreA[si][k] = pv.a[si][k];
                                a_rig.centreB[si][k] = pv.b[si][k];
                            }
                            a_rig.centreR[si] = pv.r[si];
                            const BFrame bfw     = FrameOf(place[s], bd.roots, sd.upA);
                            bool         defBody = false;
                            const auto   cloud   = l3::SkinOf(place[s], defBody);
                            if (!bfw.ok || !(bfw.S > 0.5f))
                                w = fmt::format("no breast frame ({})", bfw.why);
                            else if (defBody)
                                w = "the default body's layout points - not moved (no measured skin to guard against)";
                            else {

                                const V3        nwWall     = ChestWallNormal(bd.roots, bfw.N);
                                const float     wallBehind = (std::max)(0.f, tv.sbCapWallBehindU), nipExcl = (std::max)(0.f, tv.sbCapNipExclU);
                                std::vector<V3> skin;
                                for (const auto& q : cloud)
                                    if (l3::Dot(l3::Sub(q, bfw.c0), nwWall) > -wallBehind && l3::Len(l3::Sub(q, bfw.N)) > nipExcl) skin.push_back(q);

                                V3   e2[2]{};
                                bool fin = std::isfinite(pv.r[si]) && pv.r[si] > 0.f;
                                for (int e = 0; e < 2; ++e) {
                                    e2[e] = l3::BindBodyToAnchor(rtS2.t, rtS2.R, bd.bindT, bd.bindR, e ? pv.b[si] : pv.a[si], pv.es);
                                    fin   = fin && std::isfinite(e2[e][0] + e2[e][1] + e2[e][2]);
                                }
                                const float ra  = pv.r[si] / pv.es;
                                const float cup = pv.cup;
                                const V3    d   = l3::Unit(l3::Sub(bfw.N, bfw.c0));
                                if (!fin)
                                    w = "CapFix's fit is not a number";
                                else {

                                    const l3::CentreRuleOut ro = l3::CentreRule(bfw.N, d, bfw.S, e2[0], e2[1], ra, skin, reach, skinU, cup, projS, gain);
                                    const l3::CentreFit&    cf = ro.fit;
                                    const std::string rl =
                                        cup > 0.f ? fmt::format("her depth S {:.2f} u / her breast height (cup) {:.2f} u = {:.3f}; threshold sbCentreProjS {:.2f} x cup = "
                                                                "{:.2f} u; beyond it {:+.2f} u -> extra {:+.2f} u (x sbCentreProjGain {:.2f})",
                                                                bfw.S, cup, bfw.S / cup, projS, projS * cup, ro.E, ro.extra, gain)
                                                  : fmt::format("her depth S {:.2f} u; NO measured breast height (CapFix's breast group did not resolve for her) -> extra "
                                                                "+0.00 u", bfw.S);
                                    const std::string bs =
                                        ro.baseOn ? fmt::format("base {:+.2f} u (sbCentreReachS {:.3f}: a straight poke meets it after {:.1f} % of S)", ro.base, reach,
                                                                100.f * reach)
                                                  : std::string("base +0.00 u (sbCentreReachS below 0.05: no base - CapFix's fit)");
                                    if (!cf.ok)
                                        w = fmt::format("{}; {}; NOT solved: {}", rl, bs, cf.why);
                                    else {

                                        const V3 sv{ cf.s * cf.u[0], cf.s * cf.u[1], cf.s * cf.u[2] };
                                        const V3 vb = l3::BindAnchorToBody(rtS2.R, bd.bindR, sv);
                                        auto     poke = [&](bool a_met, float a_t) {
                                            return a_met ? fmt::format("{:.2f} u ({:.0f} %)", a_t, 100.f * a_t / bfw.S) : std::string("never (within 2 x her depth)");
                                        };
                                        std::string sl;
                                        if (!ro.slide) {
                                            sl = "NOT slid (no base, nothing beyond the threshold): it stays at CapFix's fit";
                                            ++noSlide;
                                        } else if (!(std::isfinite(vb[0]) && std::isfinite(vb[1]) && std::isfinite(vb[2])))
                                            sl = "its slide is not a number - not slid";
                                        else {
                                            centreNew.ok[si] = true;
                                            for (int k = 0; k < 3; ++k) centreNew.v[si][k] = vb[k];
                                            sl = fmt::format("= slid {:+.2f} u toward her nipple (her Spine2 body {:+.2f} {:+.2f} {:+.2f} u at scale 1)", cf.s, vb[0], vb[1],
                                                             vb[2]);
                                        }
                                        rule += fmt::format(" {}: S {:.2f} u, cup {:.2f} u, threshold {:.2f} u, slide {:+.2f} u{};", bd.side, bfw.S, cup, projS * cup,
                                                            centreNew.ok[si] ? cf.s : 0.f, centreNew.ok[si] ? "" : " (CapFix's fit)");
                                        w = fmt::format("{}; {} {}; her centre collider ({} Lower Breast) r {:.2f} u; a straight poke from her nipple meets it after {} -> "
                                                        "{}; its gap to her mound skin {:+.2f} -> {:+.2f} u over {} point(s) (sbCentreSkinU {:+.2f}{}){}{}; BIND frame",
                                                        rl, bs, sl, si ? "Left" : "Right", ra, poke(cf.met0, cf.t0), poke(cf.met1, cf.t1), cf.g0, cf.g1,
                                                        skin.size(), skinU,
                                                        cf.g0 < skinU ? ": already past it today - never deeper" : (skinU == 0.f ? ": never past her skin" : ""),
                                                        cf.guardStop ? fmt::format("; GUARD STOPPED IT at {} (guard {:+.2f} u)", poke(cf.met1, cf.t1), cf.guard)
                                                                     : std::string(),
                                                        cf.domainEnd ? "; the base at the solver's domain end (-S/2 .. S)" : "");
                                    }
                                }
                            }
                        }
                        if (pv.share[si] >= 2)
                            w += fmt::format("; CapFix REFUSED it at her last dress: {}", pv.share[si] == 2 ? "her Spine2 list is SHARED with " + pv.with
                                                                                                         : std::string("privateShapes 0 and no census note"));
                        centreSides += fmt::format(" | {}: {}", bd.side, w);
                    }
                    if (!rule.empty()) centreSides = " | RULE" + rule + centreSides;
                    if (!follow) {
                        centreDo  = 0;
                        centreWhy = "sbCentreFollow 0 - the centre stays where CapFix fits it";
                    } else {
                        centreDo = (centreNew.ok[0] || centreNew.ok[1]) ? 1 : 0;
                        if (!centreDo && noSlide > 0)
                            centreWhy = "no side has a base or depth beyond sbCentreProjS x her breast height: CapFix's fit stands";
                    }
                }
            }
            logger::info("HSB FIT {:08X} '{}'{}", a_rig.actorId, a_rig.actorName, fitLog);
            for (const auto& sd : a_rig.sides)
                if (sd.topoB) {
                    logger::info("HSB LAYOUT {:08X} '{}' {}: {}", a_rig.actorId, a_rig.actorName, sd.def->side, sd.topoLog);
                    logger::info("HSB SKINGAP {:08X} '{}' {}: {}", a_rig.actorId, a_rig.actorName, sd.def->side, sd.gapLog);
                }
            logger::info("HSB SHAPE {:08X} '{}': shape memory {} (sbShape {:.0f}: jiggle up {:.1f} / down {:.1f} / side {:.1f} / out {:.1f} / in {:.1f} Hz x{:.2f}, "
                         "damping {:.2f} soft / {:.2f} stiff; dent spring {:.1f} Hz damping {:.2f}; beta {:.2f}; top strands x{:.2f}, bottom lift x{:.2f}){}",
                         a_rig.actorId, a_rig.actorName,
                         tv.sbShape < 0.5f ? "OFF (0.4.x springs)"
                                           : (std::any_of(a_rig.sides.begin(), a_rig.sides.end(), [](const Side& a) { return a.smRest.ok; })
                                                  ? "ON" : "ON but NO rest shape could be prepared (the 0.4.x springs run)"),
                         tv.sbShape, tv.sbJiggleUpHz, tv.sbJiggleDownHz,
                         tv.sbJiggleSideHz, tv.sbJiggleOutHz, tv.sbJiggleInHz, tv.sbJiggleMult, tv.sbJiggleDamping, tv.sbJiggleStiffDamping, tv.sbShapeHz,
                         tv.sbShapeDamping, tv.sbShapeBeta, tv.sbTopHz, tv.sbBottomLift, shapeLog);
            {
                const float hs = ObjectHold::SbHoldSize(), hr = ObjectHold::SbHoldRefU(), chs = ObjectHold::SbCoreHoldS();
                std::string hold;

                for (auto& sd : a_rig.sides) {
                    sd.nipOk = false;
                    sd.nipWhy.clear();
                    if (sd.topoB) {
                        bool allB = sd.present[0] && sd.nTip >= 3;
                        for (int k = 0; allB && k < sd.nTip; ++k) allB = sd.present[sd.tipI[k]];
                        if (!allB) { sd.nipWhy = "the nipple or a front shell is not built"; continue; }
                        float ctB[3]{}, n0B[3]{}, rtB = 0.f;
                        for (int k = 0; k < sd.nTip; ++k)
                            for (int j = 0; j < 3; ++j) ctB[j] += sd.centre[sd.tipI[k]][j] / static_cast<float>(sd.nTip);
                        for (int k = 0; k < sd.nTip; ++k) {
                            const auto& a = sd.centre[sd.tipI[k]];
                            const auto& b = sd.centre[sd.tipI[(k + 1) % sd.nTip]];
                            const float pa[3] = { a[0] - ctB[0], a[1] - ctB[1], a[2] - ctB[2] }, pb[3] = { b[0] - ctB[0], b[1] - ctB[1], b[2] - ctB[2] };
                            n0B[0] += pa[1] * pb[2] - pa[2] * pb[1];
                            n0B[1] += pa[2] * pb[0] - pa[0] * pb[2];
                            n0B[2] += pa[0] * pb[1] - pa[1] * pb[0];
                            rtB += std::sqrt(pa[0] * pa[0] + pa[1] * pa[1] + pa[2] * pa[2]) / static_cast<float>(sd.nTip);
                        }
                        const float nlB = std::sqrt(n0B[0] * n0B[0] + n0B[1] * n0B[1] + n0B[2] * n0B[2]);
                        if (!std::isfinite(nlB) || !(nlB > 1e-6f) || !std::isfinite(rtB) || !(rtB > 0.f)) { sd.nipWhy = "the front ring has no plane"; continue; }
                        for (int j = 0; j < 3; ++j) n0B[j] /= nlB;
                        const float dnB[3] = { sd.centre[0][0] - ctB[0], sd.centre[0][1] - ctB[1], sd.centre[0][2] - ctB[2] };
                        float h0B = dnB[0] * n0B[0] + dnB[1] * n0B[1] + dnB[2] * n0B[2];
                        if (h0B < 0.f) {
                            for (int j = 0; j < 3; ++j) n0B[j] = -n0B[j];
                            h0B = -h0B;
                        }
                        if (!std::isfinite(h0B)) { sd.nipWhy = "not a number"; continue; }
                        sd.nipH0U = h0B;
                        sd.nipRtU = rtB;
                        sd.nipN0  = { n0B[0], n0B[1], n0B[2] };
                        sd.nipOk  = h0B >= 0.05f;
                        if (!sd.nipOk) sd.nipWhy = "the nipple stands on its front ring's plane (h0 under 0.05 u)";
                        continue;
                    }
                    bool all = sd.present[0];
                    for (int k = 0; all && k < kStrands; ++k) all = sd.present[BreastFit::BodyIndex(k, 2)];
                    if (!all) { sd.nipWhy = "the nipple or a tip shell is not built"; continue; }
                    float ct[3]{};
                    for (int k = 0; k < kStrands; ++k)
                        for (int j = 0; j < 3; ++j) ct[j] += sd.centre[BreastFit::BodyIndex(k, 2)][j] / static_cast<float>(kStrands);
                    float n0[3]{}, rt = 0.f;
                    for (int k = 0; k < kStrands; ++k) {
                        const auto& a = sd.centre[BreastFit::BodyIndex(k, 2)];
                        const auto& b = sd.centre[BreastFit::BodyIndex((k + 1) % kStrands, 2)];
                        const float pa[3] = { a[0] - ct[0], a[1] - ct[1], a[2] - ct[2] }, pb[3] = { b[0] - ct[0], b[1] - ct[1], b[2] - ct[2] };
                        n0[0] += pa[1] * pb[2] - pa[2] * pb[1];
                        n0[1] += pa[2] * pb[0] - pa[0] * pb[2];
                        n0[2] += pa[0] * pb[1] - pa[1] * pb[0];
                        rt += std::sqrt(pa[0] * pa[0] + pa[1] * pa[1] + pa[2] * pa[2]) / static_cast<float>(kStrands);
                    }
                    const float nl = std::sqrt(n0[0] * n0[0] + n0[1] * n0[1] + n0[2] * n0[2]);
                    if (!std::isfinite(nl) || !(nl > 1e-6f) || !std::isfinite(rt) || !(rt > 0.f)) { sd.nipWhy = "the tip ring has no plane"; continue; }
                    for (int j = 0; j < 3; ++j) n0[j] /= nl;
                    const float dn[3] = { sd.centre[0][0] - ct[0], sd.centre[0][1] - ct[1], sd.centre[0][2] - ct[2] };
                    float h0 = dn[0] * n0[0] + dn[1] * n0[1] + dn[2] * n0[2];
                    if (h0 < 0.f) {
                        for (int j = 0; j < 3; ++j) n0[j] = -n0[j];
                        h0 = -h0;
                    }
                    if (!std::isfinite(h0)) { sd.nipWhy = "not a number"; continue; }
                    sd.nipH0U = h0;
                    sd.nipRtU = rt;
                    sd.nipN0  = { n0[0], n0[1], n0[2] };
                    sd.nipOk  = h0 >= 0.05f;
                    if (!sd.nipOk) sd.nipWhy = "the nipple stands on its tip ring's plane (h0 under 0.05 u)";
                }
                for (const auto& sd : a_rig.sides) {
                    const int   b0 = BreastFit::BodyIndex(0, 0);
                    const float c1 = sd.cone[b0] * 57.29578f, c0 = sd.holdH > 0.f ? c1 / sd.holdH : c1;
                    const float hjE = ObjectHold::SbHoldJiggle();
                    hold += fmt::format(" | {}: her depth {:.2f} u -> h {:.3f}{}", sd.def ? sd.def->side : '?', sd.holdS, sd.holdH,
                                        sd.holdH < 1.f ? fmt::format(" | base stop {:.1f} -> {:.1f} deg (strand 0) | slide {:.2f} -> {:.2f} u | jiggle x{:.3f}{} | "
                                                                     "stiffening {:.2f} -> {:.2f} u (the core's too)",
                                                                     c0, c1, def->xmlSlideU, def->xmlSlideU * sd.holdH,
                                                                     hjE == 0.5f ? 1.f / std::sqrt(sd.holdH) : std::pow(sd.holdH, -hjE),
                                                                     hjE == 0.5f ? std::string() : fmt::format(" (sbHoldJiggle {:.2f})", hjE),
                                                                     tv.sbJiggleFirmU, tv.sbJiggleFirmU * sd.holdH)
                                                       : std::string(" (= today: no stop, slide, jiggle or stiffening changed)"));

                    if (const float su = ObjectHold::SbSoftUnder(); su > 0.f)
                        hold += fmt::format(" | SOFT (sbSoftUnder {:.2f}): bottom / under-arm weights s1 {:.2f} s2 {:.2f} s3 {:.2f} s4 {:.2f} s5 {:.2f} (tips x{:.2f}); "
                                            "s0 {:.2f} s6 {:.2f} s7 {:.2f} (top / inner), nipple 0", su, sd.softStrand[1], sd.softStrand[2], sd.softStrand[3],
                                            sd.softStrand[4], sd.softStrand[5], ObjectHold::SbSoftTip(), sd.softStrand[0], sd.softStrand[6], sd.softStrand[7]);
                    if (chs > 0.f) hold += fmt::format(" | core carry cap {:.2f} u at scale 1 (sbCoreHoldS {:.2f})", chs * sd.holdS, chs);

                    const float fSz = SlipSizeF(sd.holdS);
                    const float sS = ObjectHold::SbCoreSlipS() * fSz, sE = ObjectHold::SbCoreSlipEndS() * fSz, gR = ObjectHold::SbRoll();
                    if (chs > 0.f && sS > 0.f && sE > 0.f)
                        hold += fmt::format(" | release: lets go from {:.2f} u, home at {:.2f} u of core travel", (std::max)(sS, chs) * sd.holdS, sE * sd.holdS);
                    if (chs > 0.f && (gR > 0.f || (sS > 0.f && sE > 0.f)))
                        hold += fmt::format(" | roll: pivot {:.2f} u behind, cap {:.2f} u, hand band +-{:.2f} u", ObjectHold::SbRollPivotS() * fSz * sd.holdS,
                                            ObjectHold::SbRollCapS() * sd.holdS, ObjectHold::SbRollBandS() * fSz * sd.holdS);
                    if (fSz < 1.f)
                        hold += fmt::format(" | SIZE SLIP x{:.3f} (sbSlipSize {:.2f}: the release, the roll's pivot and band sooner for her size)", fSz,
                                            ObjectHold::SbSlipSize());
                    {
                        const float cSl = ObjectHold::SbRollCapSlipS(), cR = ObjectHold::SbRollCapS();
                        if (chs > 0.f && cSl > 0.f && cR > 0.f && cSl < cR && ObjectHold::SbSlipSize() > 0.f && (gR > 0.f || (sS > 0.f && sE > 0.f)))
                            hold += fmt::format(" | ROLL CAP WHILE SLIP {:.2f} u (sbRollCapSlipS {:.2f} x S; sbRollCapS alone {:.2f} u)", cSl * sd.holdS, cSl,
                                                cR * sd.holdS);
                    }

                    if (sd.nipOk)
                        hold += fmt::format(" | nipple +{:.2f} u in front of its tip ring (ring r {:.2f} u, h0/rt {:.2f} - the twin traps an inside-out nipple from "
                                            "0.70 at star 0.30; sbNipFlipGuard {:.2f})", sd.nipH0U, sd.nipRtU, sd.nipRtU > 0.f ? sd.nipH0U / sd.nipRtU : 0.f,
                                            ObjectHold::SbNipFlipGuard());
                    else
                        hold += fmt::format(" | nipple vs its tip ring: unread ({}) - the guard never acts on this side", sd.nipWhy);
                }
                {
                    const float sS = ObjectHold::SbCoreSlipS(), sE = ObjectHold::SbCoreSlipEndS(), gR = ObjectHold::SbRoll();
                    hold += fmt::format(" || SLIP (B55): sbCoreSlipS {:.2f}, sbCoreSlipEndS {:.2f}, sbRoll {:.2f} (pivot {:.2f}, cap {:.2f}, band {:.2f} x S){}", sS, sE, gR,
                                        ObjectHold::SbRollPivotS(), ObjectHold::SbRollCapS(), ObjectHold::SbRollBandS(),
                                        chs > 0.f ? "" : ((gR > 0.f || (sS > 0.f && sE > 0.f)) ? " - INERT: sbCoreHoldS 0 (no release, the roll FORBIDDEN without the core hold)"
                                                                                                 : ""));

                    hold += fmt::format(", sbRollCapSlipS {:.2f} ({})", ObjectHold::SbRollCapSlipS(),
                                        !(ObjectHold::SbRollCapSlipS() > 0.f) ? "off: sbRollCapS alone, B57"
                                        : !(ObjectHold::SbRollCapSlipS() < ObjectHold::SbRollCapS()) ? "not below sbRollCapS: no effect"
                                        : ObjectHold::SbSlipSize() > 0.f ? "the size slip is on: the roll's cap while it is" : "inert: sbSlipSize 0");
                }
                logger::info("HSB HOLD {:08X} '{}': sbHoldSize {:.2f} (ref {:.2f} u = h 1; h = clamp(S / ref, 0.5, 1) ^ sbHoldSize), sbCoreHoldS {:.2f}{}{}",
                             a_rig.actorId, a_rig.actorName, hs, hr, chs, chs > 0.f ? "" : " (0 = the core drags the whole breast, unlimited = today)", hold);
            }
            {
                std::string l51;
                for (const auto& sd : a_rig.sides) {
                    int nRing = 0, nStar = 0;
                    float restMin = 99.f, restMax = 0.f;
                    for (const auto& x : sd.extras)
                        if (x.type >= 5 && x.joint) {
                            (x.type == 5 ? nRing : nStar) += 1;
                            restMin = (std::min)(restMin, x.rest);
                            restMax = (std::max)(restMax, x.rest);
                        }
                    l51 += fmt::format(" | {}: skin links {} ring + {} star (rods {:.2f}-{:.2f} u){}{}; nipple r {:.2f} u", sd.def->side, nRing, nStar,
                                       nRing + nStar ? restMin : 0.f, restMax, sd.linkFails ? fmt::format(", {} FAILED", sd.linkFails) : std::string(),
                                       sd.linkRigid ? fmt::format(", {} fell back to RIGID rods ({})", sd.linkRigid, sd.linkWhy) : std::string(),
                                       sd.radius[0]);
                    if (sd.softLinkN > 0)
                        l51 += fmt::format("; SOFT ring links (sbSoftUnder {:.2f}, sbSoftLinkMult {:.2f}): {} between two soft shells at strength {:.3f}-{:.3f}",
                                           ObjectHold::SbSoftUnder(), ObjectHold::SbSoftLinkMult(), sd.softLinkN, sd.softLinkMin, sd.softLinkMax);
                }
                static const char* kRings[] = { "none", "the tip ring only", "middle + tip rings", "all 3 rings" };

                auto how = [](float a_s) {
                    return a_s >= 0.999f ? std::string("RIGID rods")
                                         : fmt::format("SOFT rods (malleable strength {:.2f} = ~{:.0f} % of a stretch pulled back per physics step)", a_s,
                                                       100.f * (1.f - std::pow(1.f - a_s, 4.f)));
                };
                logger::info("HSB 0.5.1 {:08X} '{}': strand starts on her breast base (sbBaseRise {:.2f}), ring links {} on {} (sbRingLinkRings {:.0f}) = {}, "
                             "star links {} = {}, nipple x{:.2f}, stiffening jiggle sbJiggleFirmU {:.2f} u, skin rotation from the whole breast (sbFitBones) {}{}",
                             a_rig.actorId, a_rig.actorName, tv.sbBaseRise, tv.sbRingLinks >= 0.5f ? "ON" : "OFF",
                             kRings[std::clamp(static_cast<int>(tv.sbRingLinkRings + 0.5f), 0, 3)], tv.sbRingLinkRings, how(tv.sbRingLinkStrength),
                             tv.sbStarLinks >= 0.5f ? "ON" : "OFF", how(tv.sbStarLinkStrength), tv.sbNippleScale, tv.sbJiggleFirmU,
                             tv.sbFitBones >= 0.5f ? "ON" : "off", l51);
            }

            if (tv.sbCoreLog >= 0.5f && !rowsOn)
                logger::info("HSB CORE {:08X} '{}': the PPB breast capsule that fits HER skin (gaps sbCoreGapTop {:.2f} / sbCoreGapBottom {:.2f} / "
                             "sbCoreGapNipple {:.2f} u; no part more than sbCoreBack {:.2f} u behind her chest wall = GT's 8-root plane){}{}",
                             a_rig.actorId, a_rig.actorName, tv.sbCoreGapTop, tv.sbCoreGapBottom, tv.sbCoreGapNipple, tv.sbCoreBack, coreLog[0], coreLog[1]);

            static bool solverLogged = false;
            if (!solverLogged) {
                solverLogged = true;
                const auto* hw = static_cast<const std::uint8_t*>(GetHkpWorld(world));
                if (IsLikelyPointer(hw)) {
                    const float tau  = *reinterpret_cast<const float*>(hw + 0x2C4);
                    const float damp = *reinterpret_cast<const float*>(hw + 0x2C8);
                    const int   its  = *reinterpret_cast<const std::int32_t*>(hw + 0x3D4);
                    const int   mic  = *reinterpret_cast<const std::int32_t*>(hw + 0x3D8);
                    const bool  sane = its >= 1 && its <= 64 && mic >= 1 && mic <= 16 && tau > 0.f && tau <= 2.f && damp > 0.f && damp <= 2.f;
                    logger::info("HSB SOLVER: Skyrim's Havok world solves each constraint in {} passes x {} microstep(s) per physics step, tau {:.2f}, "
                                 "damping {:.2f}{} (the exe's code says 4 / 1 / 0.60 / 1.00) -> a soft link of strength s pulls back 1-(1-s)^passes of a "
                                 "stretch per step", its, mic, tau, damp, sane ? "" : " - IMPLAUSIBLE: the offsets read are wrong, ignore these numbers");
                }
            }

            if (capOn) {
                const bool any = capNew.Any();
                if (any) PublishCapsule(a_rig.actorId, capNew);
                else if (!capRejected) UnpublishCapsule(a_rig.actorId, "her new build has no capsule");
                std::string which;
                for (int q = 0; q < kPubSlots; ++q)
                    if (capNew.ok[q]) which += fmt::format("{}C{}", which.empty() ? "" : " + ", L3Child(q / 2, q % 2));
                if (tv.log >= 1.f)
                    logger::info("HSB CAPSULE {:08X} '{}': {} (LAYER 3; gaps by location sbL3GapTop {:.0f} / Bottom {:.0f} / Inner {:.0f} / Outer {:.0f} / Front "
                                 "{:.0f} % of her depth; centre aimed at her nipple: axis sbCapBackU {:.1f} / sbCapUpU {:.1f} / sbCapInU {:.1f} u, sbCapMinR "
                                 "{:.2f} u; sbCapNipExclU {:.2f}, sbCapWallBehindU {:.2f}; C19-C24 land only on a skeleton carrying them){} | her spine2: {}",
                                 a_rig.actorId, a_rig.actorName,
                                 any ? "PUBLISHED to " + which : (capRejected ? std::string("NOT published - her last capsules stay") : std::string("NOT published - PPB's knobs")),
                                 100.f * tv.sbL3GapTop, 100.f * tv.sbL3GapBottom, 100.f * tv.sbL3GapInner, 100.f * tv.sbL3GapOuter, 100.f * tv.sbL3GapFront,
                                 tv.sbCapBackU, tv.sbCapUpU, tv.sbCapInU, tv.sbCapMinR, tv.sbCapNipExclU, tv.sbCapWallBehindU,
                                 capLog, capOffLog.empty() ? std::string("-") : capOffLog);
            } else {
                UnpublishCapsule(a_rig.actorId, rowsOn ? (rowsLvl >= 2 ? "wcBreastRows 2 - her new breast colliders are her blocker"
                                                                       : "wcBreastRows 1 - her new breast colliders are her blocker")
                                                       : "sbCapPublish 0");
            }
            {

                std::string tail;
                if (centreDo == 1) {
                    const bool moved = PublishCentre(a_rig.actorId, centreNew);
                    tail = moved ? " | PUBLISHED (CapFix writes it at her next dress)" : " | PUBLISHED (unchanged within 0.01 u: no re-dress)";
                } else if (centreDo == 0) {
                    UnpublishCentre(a_rig.actorId, centreWhy.empty() ? "her new build solved no slide" : centreWhy.c_str());
                    tail = " | NOT published - " + (centreWhy.empty() ? std::string("no side solved: CapFix's fit stands") : centreWhy);
                } else
                    tail = " | NOT solved - " + centreWhy;
                logger::info("HSB CENTRE {:08X} '{}': her centre breast collider slides with her breast (sbCentreFollow {}, sbCentreReachS {:.3f}, sbCentreProjS "
                             "{:.3f}, sbCentreProjGain {:.3f}, sbCentreSkinU {:+.2f} u; u at scale 1; solved in her BIND frame; its size stays CapFix's){}{}",
                             a_rig.actorId, a_rig.actorName, ObjectHold::SbCentreFollow(), ObjectHold::SbCentreReachS(), ObjectHold::SbCentreProjS(),
                             ObjectHold::SbCentreProjGain(), ObjectHold::SbCentreSkinU(), centreSides, tail);
            }
            HandOver(a_rig);
            return true;
        }

        void PlaceAtRestLocked(Rig& a_rig, bool a_thaw) {
            const float sm = a_rig.scale * kSkyrimToHavok;

            const bool pv = a_rig.priv && !PrivateWorld::Faulted(a_rig.priv);
            if (a_rig.priv && !pv) return;

            if (pv && a_rig.pcw) a_rig.copyRearm = a_thaw ? kGateThaw : kGateReseat;
            else if (pv && !a_rig.sides.empty()) {
                const auto& t = a_rig.sides[0].node->world.translate;
                const float no[3]{ t.x * kSkyrimToHavok, t.y * kSkyrimToHavok, t.z * kSkyrimToHavok };
                const float d[3]{ no[0] - a_rig.org[0], no[1] - a_rig.org[1], no[2] - a_rig.org[2] };
                DropParkedCopies(a_rig);

                a_rig.copyRearm = a_thaw ? kGateThaw : kGateReseat;
                for (auto& c : a_rig.copies) {
                    float R[9], P[3], q[4];
                    void* hk = HkOf(c.bhk);
                    if (!BodyTransform(hk, R, P)) continue;
                    QuatFromRot(R, q);
                    const float p[3]{ P[0] - d[0], P[1] - d[1], P[2] - d[2] };
                    SetPose(hk, p, q);
                }
                std::memcpy(a_rig.org, no, sizeof(no));
            }
            const float zero3[3]{ 0.f, 0.f, 0.f };
            const float* O = pv ? a_rig.org : zero3;
            for (size_t s = 0; s < a_rig.sides.size(); ++s) {
                auto& sd = a_rig.sides[s];
                float NR[9], Nq[4];
                RotFromNi(sd.node->world.rotate, NR);
                QuatFromRot(NR, Nq);
                const float NP[3] = { sd.node->world.translate.x * kSkyrimToHavok - O[0], sd.node->world.translate.y * kSkyrimToHavok - O[1],
                                      sd.node->world.translate.z * kSkyrimToHavok - O[2] };
                SetPose(HkOf(sd.anchor), NP, Nq);
                ZeroVelocity(HkOf(sd.anchor));
                sd.smFit = {};
                if (sd.s1f) sd.s1fPrevOk = false;
                for (int i = 0; i < kAllBodies; ++i) if (sd.present[i]) {
                    float o[3];
                    const float t[3] = { sd.centre[i][0] * sm, sd.centre[i][1] * sm, sd.centre[i][2] * sm };
                    MulVec(NR, t, o);
                    const float p[3] = { NP[0] + o[0], NP[1] + o[1], NP[2] + o[2] };
                    void* hk = HkOf(sd.bodies[i]);
                    SetPose(hk, p, Nq);
                    if (a_thaw && !pv) {
                        SetFilterWord(hk, BreastWord(a_rig.slot, static_cast<int>(s), i));
                        SetMotionTypeLocked(sd.bodies[i], kMotionTypeDynamic);
                    }
                    ZeroVelocity(hk);
                    if (!a_thaw && !pv) SetActivated(sd.bodies[i], true);
                }
                if (sd.pwc) {
                    float o[3];
                    const float t[3] = { sd.centre[kCore][0] * sm, sd.centre[kCore][1] * sm, sd.centre[kCore][2] * sm };
                    MulVec(NR, t, o);
                    const float p[3] = { NP[0] + o[0], NP[1] + o[1], NP[2] + o[2] };
                    SetPose(HkOf(sd.pwc), p, Nq);
                    ZeroVelocity(HkOf(sd.pwc));
                    sd.pwcVsetOk = false;
                }
                if (sd.wc) {
                    float o[3];
                    const float t[3] = { sd.centre[kCore][0] * sm, sd.centre[kCore][1] * sm, sd.centre[kCore][2] * sm };
                    MulVec(NR, t, o);
                    const float p[3] = { NP[0] + o[0] + O[0], NP[1] + o[1] + O[1], NP[2] + o[2] + O[2] };
                    void* hk = HkOf(sd.wc);
                    SetPose(hk, p, Nq);

                    if (a_thaw && !a_rig.out) {
                        SetFilterWord(hk, BreastWord(a_rig.slot, static_cast<int>(s), kWcBody));
                        SetMotionTypeLocked(sd.wc, kMotionTypeDynamic);
                    }
                    ZeroVelocity(hk);
                    if (!a_thaw) SetActivated(sd.wc, true);
                }
                if (sd.wcTpl) {
                    float o[3];
                    const float t[3] = { sd.centre[kCore][0] * sm, sd.centre[kCore][1] * sm, sd.centre[kCore][2] * sm };
                    MulVec(NR, t, o);
                    RotFromQuat(Nq, sd.wcPose.R);
                    for (int k = 0; k < 3; ++k) {
                        sd.wcPose.P[k] = NP[k] + o[k] + O[k];
                        sd.wcPose.v[k] = sd.wcPose.w[k] = 0.f;
                    }
                    sd.wcPoseFrame = g_frame;
                    if (a_thaw) SetFilterWord(HkOf(sd.wcTpl), BreastWord(a_rig.slot, static_cast<int>(s), kWcBody));
                }
                sd.wcVsetOk = false;
            }
            if (pv) PlaceTestRigAtRest(a_rig);
        }
        void Reseat(Rig& a_rig, const char* a_why) {
            {
                WorldWriteLock lock(a_rig.world.get());
                PlaceAtRestLocked(a_rig, false);
            }
            WriteRest(a_rig);
            std::memcpy(a_rig.lastPos, &a_rig.sides[0].node->world.translate.x, sizeof(a_rig.lastPos));
            ++a_rig.reseats;
            if (Tuning::Get().log >= 1.f) logger::info("HSB RESEAT {:08X}: {} - every breast body put back at rest on her", a_rig.actorId, a_why);
        }

        bool WcRestPlace(const Rig& a_rig, const Side& a_sd, float a_p[3], float a_q[4]) {
            const float sm = a_rig.scale * kSkyrimToHavok;
            float NR[9], o[3];
            RotFromNi(a_sd.node->world.rotate, NR);
            QuatFromRot(NR, a_q);
            const float t[3] = { a_sd.centre[kCore][0] * sm, a_sd.centre[kCore][1] * sm, a_sd.centre[kCore][2] * sm };
            MulVec(NR, t, o);
            a_p[0] = a_sd.node->world.translate.x * kSkyrimToHavok + o[0];
            a_p[1] = a_sd.node->world.translate.y * kSkyrimToHavok + o[1];
            a_p[2] = a_sd.node->world.translate.z * kSkyrimToHavok + o[2];
            return std::isfinite(a_p[0]) && std::isfinite(a_p[1]) && std::isfinite(a_p[2]) && std::isfinite(a_q[0]) && std::isfinite(a_q[1]) &&
                   std::isfinite(a_q[2]) && std::isfinite(a_q[3]);
        }

        void FreezeLeave(Rig& a_rig, const std::string& a_why) {
            const auto t0 = std::chrono::steady_clock::now();
            int nBodies = 0, nAnchors = 0, nJoints = 0, nCopies = 0;
            {
                WorldWriteLock lock(a_rig.world.get());
                for (auto& sd : a_rig.sides) {
                    for (void* w : sd.joints) nJoints += w ? 1 : 0;
                    for (const auto& x : sd.extras) nJoints += x.joint ? 1 : 0;
                    for (void* b : sd.bodies) {
                        if (!b) continue;
                        RemoveBodyFromHkpWorld(b, a_rig.priv);
                        ++nBodies;
                    }
                    if (sd.anchor) {
                        RemoveBodyFromHkpWorld(sd.anchor, a_rig.priv);
                        ++nAnchors;
                    }
                    if (sd.pwc) ZeroVelocity(HkOf(sd.pwc));
                    sd.outOk = false;
                    if (void* hk = HkOf(sd.wc)) {
                        float p[3], q[4];
                        if (WcRestPlace(a_rig, sd, p, q)) {
                            SetPose(hk, p, q);
                            std::memcpy(sd.outT, p, sizeof(p));
                            std::memcpy(sd.outQ, q, sizeof(q));
                            sd.outOk = true;
                        }
                        ZeroVelocity(hk);
                    }
                    sd.wcVsetOk = false;
                }
                for (auto& c : a_rig.copies) {
                    if (!c.bhk || c.parked) continue;
                    c.parked = true;
                    ApplyCopyWord(a_rig, c);
                    ZeroVelocity(HkOf(c.bhk));
                    ++a_rig.copyParks;
                    ++nCopies;
                }

                ZeroVelocity(HkOf(a_rig.trHead));
            }
            const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            a_rig.out          = true;
            a_rig.outFrame     = g_frame;
            a_rig.outClock     = t0;
            a_rig.outWcOffMaxU = 0.f;
            ++a_rig.outLeftWin;
            a_rig.outLeaveUsSum += us;
            WriteRest(a_rig);
            a_rig.lod = 2;
            g_slotLod[a_rig.slot].store(2, std::memory_order_relaxed);
            if (Tuning::Get().log >= 1.f)
                logger::info("HSB LOD {:08X}: FROZEN ({}) - bind shape; pcwOne 2: her {} breast bodies and {} anchors LEFT her world {} with "
                             "their {} joints ({:.0f} us), {} copies made inert; her breast World Collider STAYS on her chest at its rest "
                             "place and keeps colliding", a_rig.actorId, a_why, nBodies, nAnchors, a_rig.priv, nJoints, us, nCopies);
        }

        void DriveOutWc(Rig& a_rig, float a_dt, bool a_jumped) {
            const auto& tv   = Tuning::Get();
            const float toU  = 1.f / (a_rig.scale * kSkyrimToHavok);
            const bool  dtOk = a_dt > 1e-4f && a_dt <= 0.1f;
            ++a_rig.outFramesWin;
            WorldWriteLock lock(a_rig.world.get());
            for (auto& sd : a_rig.sides) {
                void* hw = HkOf(sd.wc);
                if (!hw) continue;
                float T[3], Tq[4];
                if (!WcRestPlace(a_rig, sd, T, Tq)) {
                    ZeroVelocity(hw);
                    sd.outOk = false;
                    continue;
                }
                float Rw[9], Pw[3], Vw[3], Ww[3], nv[3], nw[3];
                bool  set = a_jumped || !dtOk || !sd.outOk || !BodyTransform(hw, Rw, Pw) || !GetVelocity(hw, Vw, Ww);
                if (!set) {
                    const float inv  = 1.f / a_dt;
                    const float weld = std::clamp(tv.sbWcWeld, 0.05f, 1.f);
                    const float cap  = 0.95f * (std::max)(0.5f, tv.maxLinVel);
                    float e2 = 0.f, v2 = 0.f;
                    for (int k = 0; k < 3; ++k) {
                        const float e = T[k] - Pw[k];
                        e2 += e * e;
                        nv[k] = (T[k] - sd.outT[k]) * inv + weld * e * inv;
                        v2 += nv[k] * nv[k];
                    }
                    if (v2 > cap * cap) {
                        const float sc = cap / std::sqrt(v2);
                        for (float& x : nv) x *= sc;
                    }
                    float Qw[4], dq[4], wr[3], eq[4], ea[3];
                    const float lastInv[4] = { -sd.outQ[0], -sd.outQ[1], -sd.outQ[2], sd.outQ[3] };
                    QuatMul(Tq, lastInv, dq);
                    QuatRotVec(dq, wr);
                    QuatFromRot(Rw, Qw);
                    const float QwInv[4] = { -Qw[0], -Qw[1], -Qw[2], Qw[3] };
                    QuatMul(Tq, QwInv, eq);
                    QuatRotVec(eq, ea);
                    for (int k = 0; k < 3; ++k) nw[k] = wr[k] * inv + weld * ea[k] * inv;
                    for (int k = 0; k < 3; ++k)
                        if (!std::isfinite(nv[k]) || !std::isfinite(nw[k])) set = true;
                    if (!set) {
                        const float offU = std::sqrt(e2) * toU;
                        a_rig.outWcOffMaxU    = (std::max)(a_rig.outWcOffMaxU, offU);
                        a_rig.outWcOffMaxWinU = (std::max)(a_rig.outWcOffMaxWinU, offU);
                    }
                }
                if (set) {
                    SetPose(hw, T, Tq);
                    ZeroVelocity(hw);
                } else
                    SetVelocity(hw, nv, nw);
                std::memcpy(sd.outT, T, sizeof(T));
                std::memcpy(sd.outQ, Tq, sizeof(Tq));
                sd.outOk    = true;
                sd.wcVsetOk = false;
            }
        }

        void Freeze(Rig& a_rig, const std::string& a_why) {

            if (kOneBreastLeaves && a_rig.one && a_rig.priv && !PrivateWorld::Faulted(a_rig.priv)) {
                FreezeLeave(a_rig, a_why);
                return;
            }
            {
                WorldWriteLock lock(a_rig.world.get());

                const bool pv = a_rig.priv != nullptr;
                const bool pvOk = pv && !PrivateWorld::Faulted(a_rig.priv);
                for (size_t s = 0; s < a_rig.sides.size(); ++s) {
                    for (void* b : a_rig.sides[s].bodies) {
                        if (!b || (pv && !pvOk)) continue;
                        void* hk = HkOf(b);
                        ZeroVelocity(hk);
                        if (pv) continue;
                        SetFilterWord(hk, AnchorWord(a_rig.slot, static_cast<int>(s)));
                        SetMotionTypeLocked(b, kMotionTypeFixed);
                    }
                    if (pvOk && a_rig.sides[s].pwc) ZeroVelocity(HkOf(a_rig.sides[s].pwc));
                    if (void* b = a_rig.sides[s].wc) {
                        void* hk = HkOf(b);
                        ZeroVelocity(hk);
                        SetFilterWord(hk, AnchorWord(a_rig.slot, static_cast<int>(s)));
                        SetMotionTypeLocked(b, kMotionTypeFixed);
                    }
                    if (void* t = a_rig.sides[s].wcTpl) {
                        SetFilterWord(HkOf(t), AnchorWord(a_rig.slot, static_cast<int>(s)));
                        for (int k = 0; k < 3; ++k) a_rig.sides[s].wcPose.v[k] = a_rig.sides[s].wcPose.w[k] = 0.f;
                    }
                    a_rig.sides[s].wcVsetOk = false;
                }
            }
            WriteRest(a_rig);
            a_rig.lod = 2;
            g_slotLod[a_rig.slot].store(2, std::memory_order_relaxed);
            if (Tuning::Get().log >= 1.f) logger::info("HSB LOD {:08X}: FROZEN ({}) - bind shape, no physics", a_rig.actorId, a_why);
        }
        void Thaw(Rig& a_rig, int a_to, const std::string& a_why) {
            g_slotLod[a_rig.slot].store(static_cast<std::uint8_t>(a_to), std::memory_order_relaxed);

            const bool wasOut = kOneBreastLeaves && a_rig.out;
            std::chrono::steady_clock::time_point t0{};
            int  wantB = 0, backB = 0, wantJ = 0, backJ = 0;
            bool ok = true;
            {
                WorldWriteLock lock(a_rig.world.get());
                if (wasOut) {
                    t0 = std::chrono::steady_clock::now();
                    ok = a_rig.priv && !PrivateWorld::Faulted(a_rig.priv);
                    for (auto& sd : a_rig.sides) {
                        if (!ok) break;
                        if (sd.anchor) {
                            ++wantB;
                            backB += AddBodyToHkpWorld(a_rig.priv, sd.anchor) ? 1 : 0;
                        }
                        for (void* b : sd.bodies) {
                            if (!b) continue;
                            ++wantB;
                            backB += AddBodyToHkpWorld(a_rig.priv, b) ? 1 : 0;
                        }
                    }
                    ok = ok && backB == wantB;
                }
                if (ok) PlaceAtRestLocked(a_rig, true);
                if (wasOut && ok) {
                    for (auto& sd : a_rig.sides) {
                        for (void* w : sd.joints) {
                            if (!w) continue;
                            ++wantJ;
                            backJ += ReAddJointToHkpWorld(a_rig.priv, w) ? 1 : 0;
                        }
                        for (auto& x : sd.extras) {
                            if (!x.joint) continue;
                            ++wantJ;
                            backJ += ReAddJointToHkpWorld(a_rig.priv, x.joint) ? 1 : 0;
                        }
                    }
                    ok = backJ == wantJ;
                }
            }
            if (wasOut && !ok) {
                ++a_rig.outFails;

                RigWorld::NoteBreastReturnFailed();
                void* const world = a_rig.priv;
                logger::warn("HSB PCW {:08X} '{}': {} of {} bodies / {} of {} joints could NOT be put back in her world {} at the thaw ({}) - "
                             "her breast is torn down and rebuilt at the next scan", a_rig.actorId, a_rig.actorName, wantB - backB, wantB,
                             wantJ - backJ, wantJ, world, a_why);
                Teardown(a_rig, true, "her breast could not be put back whole in her world at the thaw - rebuilt at the next scan", true);
                return;
            }

            if (a_rig.priv) RefilterRig(a_rig);
            WriteRest(a_rig);
            std::memcpy(a_rig.lastPos, &a_rig.sides[0].node->world.translate.x, sizeof(a_rig.lastPos));
            a_rig.lod = a_to;
            if (wasOut) {
                const auto   now = std::chrono::steady_clock::now();
                const double us  = std::chrono::duration<double, std::micro>(now - t0).count();
                a_rig.out = false;
                ++a_rig.outBackWin;
                a_rig.outBackUsSum += us;
                if (Tuning::Get().log >= 1.f)
                    logger::info("HSB LOD {:08X}: thawed to {} ({}) - pcwOne 2: {} bodies and {} of {} joints are BACK in her world {} at rest "
                                 "on her ({:.0f} us), out for {} frame(s) = {:.1f} s; her World Collider stood {:.2f} u off its rest place at "
                                 "most", a_rig.actorId, a_to == 0 ? "FULL" : "HALF", a_why, backB, backJ, wantJ, a_rig.priv, us,
                                 g_frame - a_rig.outFrame, std::chrono::duration<double>(now - a_rig.outClock).count(), a_rig.outWcOffMaxU);
            } else if (Tuning::Get().log >= 1.f)
                logger::info("HSB LOD {:08X}: thawed to {} ({})", a_rig.actorId, a_to == 0 ? "FULL" : "HALF", a_why);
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

        float ForceOf(const Tuning::Values& a_tv) { return a_tv.sbLodForce >= -0.5f ? a_tv.sbLodForce : a_tv.lodForce; }
        int DistanceLod(const Rig& a_rig, const Tuning::Values& a_tv, float a_dist) {
            if (ForceOf(a_tv) >= -0.5f) return std::clamp(static_cast<int>(ForceOf(a_tv) + 0.5f), 0, 2);
            if (a_tv.lod < 0.5f) return 0;
            const float full = a_tv.lodFullU, half = (std::max)(a_tv.lodHalfU, a_tv.lodFullU);
            switch (a_rig.lod) {
            case 0:  return a_dist > half * 1.1f ? 2 : (a_dist > full * 1.1f ? 1 : 0);
            case 1:  return a_dist > half * 1.1f ? 2 : (a_dist < full ? 0 : 1);
            default: return a_dist < full ? 0 : (a_dist < half ? 1 : 2);
            }
        }

        void UpdateOcclusion(Rig& a_rig, RE::Actor* a_actor, const float a_c[3], float a_dist, float a_dt, const Tuning::Values& a_tv) {
            if (a_tv.occ < 0.5f) { a_rig.occSeen = true; a_rig.occUnseenSec = 0.f; a_rig.occLod = 0; return; }
            const bool isNear = a_dist < a_tv.occNearU;
            if (auto* cam = RE::Main::WorldRootCamera()) {
                RE::NiBound bnd;
                bnd.center = RE::NiPoint3(a_c[0], a_c[1], a_c[2]);
                bnd.radius = 20.f * a_rig.scale + a_tv.occMarginU;
                a_rig.occInView = RE::NiCamera::BoundInFrustum(bnd, cam);
            } else a_rig.occInView = true;
            const auto every = static_cast<std::uint64_t>((std::max)(1.f, a_tv.occEveryFrames));
            if ((g_frame + static_cast<std::uint64_t>(a_rig.slot) + 3u) % every == 0) {
                float me[3];
                HmdPos(me);
                RE::NiPoint3 target(me[0], me[1], me[2]), hit;
                RE::NiAVObject* blocker = a_actor->CalculateLOS(&target, &hit, 6.2831853f);
                a_rig.occClear = blocker == nullptr;
                a_rig.occBlocker = blocker && blocker->name.c_str() ? blocker->name.c_str() : "";
            }
            const bool seen = isNear || (a_rig.occInView && a_rig.occClear);
            if (seen != a_rig.occSeen && a_tv.log >= 1.f && a_tv.occ >= 1.5f)
                logger::info("HSB OCC {:08X}: {} ({:.0f}u, in view {}, line of sight {}{})", a_rig.actorId, seen ? "SEEN" : "UNSEEN", a_dist,
                             a_rig.occInView ? "yes" : "no", a_rig.occClear ? "clear" : "BLOCKED by ", a_rig.occClear ? "" : a_rig.occBlocker);
            a_rig.occSeen = seen;
            a_rig.occUnseenSec = seen ? 0.f : a_rig.occUnseenSec + std::clamp(a_dt, 0.f, 0.1f);
            a_rig.occLod = seen ? 0 : (a_rig.occUnseenSec >= a_tv.occFreezeSec ? 2 : (a_rig.occUnseenSec >= a_tv.occHalfSec ? 1 : 0));
        }

        int WriteChainFromRings(Rig& a_rig, Side& sd, const std::array<Pose, kAllBodies>& body, float& firstDiff);
        int WriteChainFromRingsB(Rig& a_rig, Side& sd, const std::array<Pose, kAllBodies>& body, float& firstDiff);
        void WriteBones(Rig& a_rig) {
            const auto t0 = std::chrono::steady_clock::now();
            const auto& tv = Tuning::Get();
            const float toU = 1.f / (a_rig.scale * kSkyrimToHavok);
            thread_local std::array<Pose, kAllBodies> body;
            thread_local std::vector<Pose> items;
            int   over = 0;
            int   chainOver = 0;
            float firstDiff = 0.f;
            auto writeChainOf = [&](Side& a_sd) { return a_sd.topoB ? WriteChainFromRingsB(a_rig, a_sd, body, firstDiff) : WriteChainFromRings(a_rig, a_sd, body, firstDiff); };
            for (auto& sd : a_rig.sides) {
                float AR[9], AP[3];
                bool finite = true;
                {

                    WorldReadLock lock(a_rig.priv ? nullptr : a_rig.world.get());
                    finite &= BodyTransform(HkOf(sd.anchor), AR, AP);
                    for (int i = 0; i < kAllBodies && finite; ++i) if (sd.present[i]) {
                        float R[9], P[3];
                        finite &= BodyTransform(HkOf(sd.bodies[i]), R, P);
                        const float d[3] = { P[0] - AP[0], P[1] - AP[1], P[2] - AP[2] };
                        float lt[3];
                        MulRotT(AR, R, body[i].data());
                        MulVecT(AR, d, lt);
                        body[i][9] = lt[0] * toU; body[i][10] = lt[1] * toU; body[i][11] = lt[2] * toU;
                    }
                }
                if (!finite) { Reseat(a_rig, "a body transform was not a number"); return; }
                for (int i = 0; i < kAllBodies; ++i)
                    if (sd.present[i]) sd.live[i] = body[i];
                sd.liveOk = true;

                if (tv.sbFitBones >= 0.5f && tv.sbShape >= 0.5f) {
                    const bool good = sd.smFit.ok;
                    float Rf[9];
                    for (int m = 0; m < 9; ++m) Rf[m] = good ? static_cast<float>(sd.smFit.R[m]) : (m % 4 == 0 ? 1.f : 0.f);
                    for (int i = 0; i < kBodies; ++i)
                        if (sd.present[i]) std::memcpy(body[i].data(), Rf, sizeof(Rf));
                    if (sd.topoB)
                        for (int i = kCore + 1; i < kAllBodies; ++i)
                            if (sd.present[i]) std::memcpy(body[i].data(), Rf, sizeof(Rf));
                }
                for (int i = 0; i < kAllBodies; ++i) if (sd.present[i]) {
                    const float dev = Dist3(body[i].data() + 9, sd.centre[i].data());
                    if (i == 0) { sd.nipDevMax = (std::max)(sd.nipDevMax, dev); sd.nipDevSum += dev; ++sd.devN; }
                    else if (i == kCore) sd.coreDevMax = (std::max)(sd.coreDevMax, dev);
                    else sd.strandDevMax = (std::max)(sd.strandDevMax, dev);
                }
                if (sd.chain) {
                    const int o = writeChainOf(sd);
                    over += o;
                    chainOver += o;
                    continue;
                }
                if (sd.topoB) ItemPosesB(sd, body, items);
                else
                ItemPoses(sd, body, items);
                if (!a_rig.firstWriteLogged)
                    for (size_t k = 0; k < items.size(); ++k) firstDiff = (std::max)(firstDiff, Dist3(items[k].data() + 9, sd.restItems[k].data() + 9));
                if (!sd.lay.empty()) WriteLayoutB(sd, body);
                over += WriteLocals(sd, items, a_rig.frames > 1);
                if (sd.chainAlso) {
                    const int o = writeChainOf(sd);
                    over += o;
                    chainOver += o;
                }
            }
            a_rig.overwritten = (std::max)(a_rig.overwritten, over);
            if (chainOver > 0) ++a_rig.chainOverFrames;
            const float us = static_cast<float>(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count());
            a_rig.writeUsSum += us;
            a_rig.writeUsMax = (std::max)(a_rig.writeUsMax, us);
            ++a_rig.writeN;
            if (!a_rig.firstWriteLogged) {
                a_rig.firstWriteLogged = true;
                int nb = 0;
                std::string own;
                for (const auto& sd : a_rig.sides) {
                    int twN = 0;
                    for (const auto& t : sd.twins) twN += t ? 1 : 0;
                    nb += sd.chain ? 3 : (sd.chainAlso ? 3 : 0) + twN + static_cast<int>(sd.lay.size());
                    if (!sd.twins.empty())
                        own += fmt::format("{}{}: {} PPB_Br* (N / A / B / C) + {} chain", own.empty() ? "" : ", ", sd.def->side, twN, sd.chainAlso ? 3 : 0);
                    if (!sd.lay.empty() && sd.topoB)
                        own += fmt::format(" + {} layout-B (D / M / F / K, each riding ITS OWN shell of the 10 / 8 / 6 + 4)", sd.lay.size());
                    else
                    if (!sd.lay.empty())
                        own += fmt::format(" + {} layout-B (D / M / F / K blended from the 8/8/8 shells)", sd.lay.size());
                }
                logger::info("HSB FIRST WRITE {:08X}: {} bones written from their bodies; max distance from the bind shape {:.3f}u (a fresh build should read "
                             "~0 plus one step of sag) in {:.0f} us{}", a_rig.actorId, nb, firstDiff, us, own.empty() ? std::string() : " | own skin: " + own);
            }
        }

        int WriteChainFromRings(Rig& a_rig, Side& sd, const std::array<Pose, kAllBodies>& body, float& firstDiff) {
            const auto& tv = Tuning::Get();
            {
                {

                    const bool good = tv.sbShape >= 0.5f && sd.smFit.ok;
                    float Rf[9];
                    for (int m = 0; m < 9; ++m) Rf[m] = good ? static_cast<float>(sd.smFit.R[m]) : (m % 4 == 0 ? 1.f : 0.f);

                    const float kTilt = tv.sbChainTilt, kSpread = tv.sbChainSpread;
                    float fs[3] = { 1.f, 1.f, 1.f };
                    std::array<Pose, 3> tgt;
                    for (int r = 0; r < 3; ++r) {
                        float c[3]{};
                        int nm = 0;
                        auto add = [&](int i) { for (int k = 0; k < 3; ++k) c[k] += body[i][9 + k]; ++nm; };
                        for (int k = 0; k < kStrands; ++k) add(BreastFit::BodyIndex(k, r));
                        if (r == 2) add(0);
                        for (float& x : c) x /= static_cast<float>(nm);
                        float Rr[9];
                        std::memcpy(Rr, Rf, sizeof(Rr));
                        float f = 1.f;
                        if (kTilt > 0.f || kSpread > 0.f) {
                            float cn[3]{}, cr[3]{};
                            for (int k = 0; k < kStrands; ++k) {
                                const int i = BreastFit::BodyIndex(k, r);
                                for (int q = 0; q < 3; ++q) { cn[q] += body[i][9 + q]; cr[q] += sd.centre[i][q]; }
                            }
                            for (int q = 0; q < 3; ++q) { cn[q] /= static_cast<float>(kStrands); cr[q] /= static_cast<float>(kStrands); }
                            float nn[3]{}, n0[3]{}, radN = 0.f, radR = 0.f;
                            for (int k = 0; k < kStrands; ++k) {
                                const int i = BreastFit::BodyIndex(k, r), j = BreastFit::BodyIndex((k + 1) % kStrands, r);
                                const float a[3]  = { body[i][9] - cn[0], body[i][10] - cn[1], body[i][11] - cn[2] };
                                const float b[3]  = { body[j][9] - cn[0], body[j][10] - cn[1], body[j][11] - cn[2] };
                                const float a0[3] = { sd.centre[i][0] - cr[0], sd.centre[i][1] - cr[1], sd.centre[i][2] - cr[2] };
                                const float b0[3] = { sd.centre[j][0] - cr[0], sd.centre[j][1] - cr[1], sd.centre[j][2] - cr[2] };
                                nn[0] += a[1] * b[2] - a[2] * b[1];     nn[1] += a[2] * b[0] - a[0] * b[2];     nn[2] += a[0] * b[1] - a[1] * b[0];
                                n0[0] += a0[1] * b0[2] - a0[2] * b0[1]; n0[1] += a0[2] * b0[0] - a0[0] * b0[2]; n0[2] += a0[0] * b0[1] - a0[1] * b0[0];
                                radN += std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
                                radR += std::sqrt(a0[0] * a0[0] + a0[1] * a0[1] + a0[2] * a0[2]);
                            }
                            if (radR > 1e-3f && std::isfinite(radN)) {
                                const float ratio = radN / radR;
                                sd.chainSpreadMin = (std::min)(sd.chainSpreadMin, ratio);
                                sd.chainSpreadMax = (std::max)(sd.chainSpreadMax, ratio);
                                if (kSpread > 0.f) f = std::clamp(1.f + kSpread * (ratio - 1.f), 0.5f, 2.f);
                            }
                            const float ln = std::sqrt(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2]);
                            const float l0 = std::sqrt(n0[0] * n0[0] + n0[1] * n0[1] + n0[2] * n0[2]);
                            if (ln > 1e-6f && l0 > 1e-6f && std::isfinite(ln)) {
                                for (int q = 0; q < 3; ++q) { nn[q] /= ln; n0[q] /= l0; }
                                float nw[3];
                                MulVec(Rf, n0, nw);
                                const float ax[3] = { nw[1] * nn[2] - nw[2] * nn[1], nw[2] * nn[0] - nw[0] * nn[2], nw[0] * nn[1] - nw[1] * nn[0] };
                                const float s  = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
                                const float cd = nw[0] * nn[0] + nw[1] * nn[1] + nw[2] * nn[2];
                                if (cd > 0.f) {
                                    const float ang = std::atan2(s, cd);
                                    sd.chainTiltMax = (std::max)(sd.chainTiltMax, ang * 57.29578f);
                                    if (kTilt > 0.f && s > 1e-6f) {
                                        const float th = ang * kTilt, co = std::cos(th), si = std::sin(th), oc = 1.f - co;
                                        const float x = ax[0] / s, y = ax[1] / s, z = ax[2] / s;
                                        const float D[9] = { co + x * x * oc,     x * y * oc - z * si, x * z * oc + y * si,
                                                             y * x * oc + z * si, co + y * y * oc,     y * z * oc - x * si,
                                                             z * x * oc - y * si, z * y * oc + x * si, co + z * z * oc };
                                        MulRot(D, Rf, Rr);
                                    }
                                }
                            }
                        }
                        fs[r] = f;
                        const float off[3] = { (sd.chainRest[r][9] - sd.ringRestC[r][0]) * f, (sd.chainRest[r][10] - sd.ringRestC[r][1]) * f,
                                               (sd.chainRest[r][11] - sd.ringRestC[r][2]) * f };
                        float ro[3], rr[9];
                        MulVec(Rr, off, ro);
                        MulRot(Rr, sd.chainRest[r].data(), rr);
                        const float t[3] = { c[0] + ro[0], c[1] + ro[1], c[2] + ro[2] };
                        PoseFrom(rr, t, tgt[r]);
                        if (!a_rig.firstWriteLogged) firstDiff = (std::max)(firstDiff, Dist3(tgt[r].data() + 9, sd.chainRest[r].data() + 9));
                    }
                    return WriteChain(sd, tgt, a_rig.frames > 1, kSpread > 0.f ? fs : nullptr);
                }
            }
        }

        int WriteChainFromRingsB(Rig& a_rig, Side& sd, const std::array<Pose, kAllBodies>& body, float& firstDiff) {
            const auto& tv   = Tuning::Get();
            const bool  good = tv.sbShape >= 0.5f && sd.smFit.ok;
            float       Rf[9];
            for (int m = 0; m < 9; ++m) Rf[m] = good ? static_cast<float>(sd.smFit.R[m]) : (m % 4 == 0 ? 1.f : 0.f);
            const float kTilt = tv.sbChainTilt, kSpread = tv.sbChainSpread;
            float       fs[3] = { 1.f, 1.f, 1.f };
            std::array<Pose, 3> tgt;
            static constexpr int kRingOf[3] = { BreastFit::kRingBase, BreastFit::kRingMid, BreastFit::kRingTip };
            for (int r = 0; r < 3; ++r) {
                int       L[12];
                const int m = BreastFit::TopoRing(sd.topo, kRingOf[r], L);
                float     c[3]{};
                for (int q = 0; q < m; ++q)
                    for (int k = 0; k < 3; ++k) c[k] += sd.arcW[L[q]] * body[L[q]][9 + k];
                if (r == 2)
                    for (int k = 0; k < 3; ++k) c[k] = (8.f * c[k] + body[0][9 + k]) / 9.f;
                float Rr[9];
                std::memcpy(Rr, Rf, sizeof(Rr));
                float f = 1.f;
                if ((kTilt > 0.f || kSpread > 0.f) && m >= 3) {
                    float cn[3]{}, cr[3]{};
                    for (int q = 0; q < m; ++q)
                        for (int k = 0; k < 3; ++k) { cn[k] += sd.arcW[L[q]] * body[L[q]][9 + k]; cr[k] += sd.arcW[L[q]] * sd.centre[L[q]][k]; }
                    float nn[3]{}, n0[3]{}, radN = 0.f, radR = 0.f;
                    for (int q = 0; q < m; ++q) {
                        const int   i = L[q], j = L[(q + 1) % m];
                        const float a[3]  = { body[i][9] - cn[0], body[i][10] - cn[1], body[i][11] - cn[2] };
                        const float b[3]  = { body[j][9] - cn[0], body[j][10] - cn[1], body[j][11] - cn[2] };
                        const float a0[3] = { sd.centre[i][0] - cr[0], sd.centre[i][1] - cr[1], sd.centre[i][2] - cr[2] };
                        const float b0[3] = { sd.centre[j][0] - cr[0], sd.centre[j][1] - cr[1], sd.centre[j][2] - cr[2] };
                        nn[0] += a[1] * b[2] - a[2] * b[1];     nn[1] += a[2] * b[0] - a[0] * b[2];     nn[2] += a[0] * b[1] - a[1] * b[0];
                        n0[0] += a0[1] * b0[2] - a0[2] * b0[1]; n0[1] += a0[2] * b0[0] - a0[0] * b0[2]; n0[2] += a0[0] * b0[1] - a0[1] * b0[0];
                        radN += sd.arcW[i] * std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
                        radR += sd.arcW[i] * std::sqrt(a0[0] * a0[0] + a0[1] * a0[1] + a0[2] * a0[2]);
                    }
                    if (radR > 1e-4f && std::isfinite(radN)) {
                        const float ratio = radN / radR;
                        sd.chainSpreadMin = (std::min)(sd.chainSpreadMin, ratio);
                        sd.chainSpreadMax = (std::max)(sd.chainSpreadMax, ratio);
                        if (kSpread > 0.f) f = std::clamp(1.f + kSpread * (ratio - 1.f), 0.5f, 2.f);
                    }
                    const float ln = std::sqrt(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2]);
                    const float l0 = std::sqrt(n0[0] * n0[0] + n0[1] * n0[1] + n0[2] * n0[2]);
                    if (ln > 1e-6f && l0 > 1e-6f && std::isfinite(ln)) {
                        for (int q = 0; q < 3; ++q) { nn[q] /= ln; n0[q] /= l0; }
                        float nw[3];
                        MulVec(Rf, n0, nw);
                        const float ax[3] = { nw[1] * nn[2] - nw[2] * nn[1], nw[2] * nn[0] - nw[0] * nn[2], nw[0] * nn[1] - nw[1] * nn[0] };
                        const float sx = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
                        const float cd = nw[0] * nn[0] + nw[1] * nn[1] + nw[2] * nn[2];
                        if (cd > 0.f) {
                            const float ang = std::atan2(sx, cd);
                            sd.chainTiltMax = (std::max)(sd.chainTiltMax, ang * 57.29578f);
                            if (kTilt > 0.f && sx > 1e-6f) {
                                const float th = ang * kTilt, co = std::cos(th), si = std::sin(th), oc = 1.f - co;
                                const float x = ax[0] / sx, y = ax[1] / sx, z = ax[2] / sx;
                                const float D[9] = { co + x * x * oc,     x * y * oc - z * si, x * z * oc + y * si,
                                                     y * x * oc + z * si, co + y * y * oc,     y * z * oc - x * si,
                                                     z * x * oc - y * si, z * y * oc + x * si, co + z * z * oc };
                                MulRot(D, Rf, Rr);
                            }
                        }
                    }
                }
                fs[r] = f;
                const float off[3] = { (sd.chainRest[r][9] - sd.ringRestC[r][0]) * f, (sd.chainRest[r][10] - sd.ringRestC[r][1]) * f,
                                       (sd.chainRest[r][11] - sd.ringRestC[r][2]) * f };
                float ro[3], rr[9];
                MulVec(Rr, off, ro);
                MulRot(Rr, sd.chainRest[r].data(), rr);
                const float t[3] = { c[0] + ro[0], c[1] + ro[1], c[2] + ro[2] };
                PoseFrom(rr, t, tgt[r]);
                if (!a_rig.firstWriteLogged) firstDiff = (std::max)(firstDiff, Dist3(tgt[r].data() + 9, sd.chainRest[r].data() + 9));
            }
            return WriteChain(sd, tgt, a_rig.frames > 1, kSpread > 0.f ? fs : nullptr);
        }

        bool DriveS1fSide(Rig& a_rig, Side& sd, int a_s, float a_dt, RE::Actor* a_actor, const float NR[9], const float Nq[4], const float NP[3],
                          const float AR[9], const float AP[3], const float Aq[4], const float ws[3], const float vAnc[3], const float* O) {
            const auto& tv      = Tuning::Get();
            const float sm      = a_rig.scale * kSkyrimToHavok;
            const float toU     = 1.f / sm;
            const float inv     = 1.f / a_dt;
            const bool  pv      = a_rig.priv != nullptr;
            const float clothHz = ClothHzOf(tv, a_rig.cloth);
            const float jm      = tv.sbJiggleMult * clothHz;
            const float hjE     = ObjectHold::SbHoldJiggle();
            const float jmS     = sd.holdH < 1.f ? (hjE == 0.5f ? jm / std::sqrt(sd.holdH) : jm * std::pow(sd.holdH, -hjE)) : jm;
            const float firmMS  = (std::max)(0.f, tv.sbJiggleFirmU) * sm * (sd.holdH < 1.f ? sd.holdH : 1.f);
            const float wSk     = kTwoPi * (std::max)(0.f, tv.sbShapeHz), zSk = (std::max)(0.f, tv.sbShapeDamping);
            const float wAng    = kTwoPi * ObjectHold::SbMassTurnHz() * clothHz, zAng = ObjectHold::SbMassTurnDamping();
            auto dot3 = [](const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
            const float AqInv[4] = { -Aq[0], -Aq[1], -Aq[2], Aq[3] };
            float wt[3];
            for (int k = 0; k < 3; ++k) wt[k] = ws[k] * inv;
            float ax[3][3];
            MulVec(AR, sd.upA.data(), ax[0]);
            MulVec(AR, sd.sideA.data(), ax[1]);
            MulVec(AR, sd.outA.data(), ax[2]);

            const int nAll = sd.topoB ? kAllBodies : kRigBodies, nSh = S1fN(sd);
            float P[kAllBodies][3], V[kAllBodies][3], W[kAllBodies][3], Q[kAllBodies][4], Rc[9];
            for (int i = 0; i < nAll; ++i) {
                float R[9];
                if (!sd.present[i] || !BodyTransform(HkOf(sd.bodies[i]), R, P[i]) || !GetVelocity(HkOf(sd.bodies[i]), V[i], W[i])) return false;
                QuatFromRot(R, Q[i]);
                if (i == kCore) std::memcpy(Rc, R, sizeof(Rc));
            }
            const int  b       = a_rig.slot * 2 + a_s;
            const auto prevT   = (b >= 0 && b < MassCap::kMaxBreasts) ? MassCap::g_touchPrev[b].load(std::memory_order_relaxed) : 0u;
            const bool touched = (prevT & MassCap::kTouchAny) != 0;
            if (touched) ++sd.s1fTouchedFr;
            if ((prevT & MassCap::kTouchBoth) == MassCap::kTouchBoth) ++sd.s1fBothFr;
            ++sd.s1fFrames;

            float softT[kAllBodies]{};
            bool  softAny = false;
            float swHandV = -1.f;
            bool  swPalm = false, swFinger = false, swOther = false;
            if (pv) {
                const float U = ObjectHold::SbFitTouchU() * sm;

                const int trim = PerfCut::Mode(ObjectHold::g_tune.perfSmall);
                float     ballC[3]{}, ballR = 0.f;
                if (trim) {
                    int nb = 0;
                    for (int i = 0; i < nSh; ++i)
                        if (i != kCore) { for (int k = 0; k < 3; ++k) ballC[k] += P[i][k]; ++nb; }
                    for (float& x : ballC) x /= static_cast<float>((std::max)(1, nb));
                    for (int i = 0; i < nSh; ++i) {
                        if (i == kCore) continue;
                        const float e[3] = { P[i][0] - ballC[0], P[i][1] - ballC[1], P[i][2] - ballC[2] };
                        const float ba   = sd.topoB ? std::sqrt(sd.back[i][0] * sd.back[i][0] + sd.back[i][1] * sd.back[i][1] + sd.back[i][2] * sd.back[i][2]) * sm : 0.f;
                        ballR = (std::max)(ballR, std::sqrt(dot3(e, e)) + sd.radius[i] * sm + ba);
                    }
                }
                for (const auto& c : a_rig.copies) {
                    if (c.owner != 0 || c.parked || !c.bhk || (c.applied & (1u << 14))) continue;
                    const std::string_view wk = c.what ? c.what : "";
                    if (wk != "HIGGS hand" && wk != "PPB box") continue;
                    bool swVRead = false, swTouch = false;
                    if (!c.sh) continue;
                    const CopyCaps& ck = *c.sh;
                    const int nc = (std::min)(c.n, static_cast<int>(kMaxListChildren));
                    float reach = 0.f;
                    if (c.kind == 1) reach = std::sqrt(c.h[0] * c.h[0] + c.h[1] * c.h[1] + c.h[2] * c.h[2]);
                    else if (c.kind == 2)
                        for (int j = 0; j < nc; ++j)
                            reach = (std::max)(reach, (std::max)(std::sqrt(dot3(ck.a[j], ck.a[j])), std::sqrt(dot3(ck.b[j], ck.b[j]))) + ck.r[j]);
                    if (!(reach > 0.f) || !std::isfinite(reach)) continue;
                    float Rcp[9], Pcp[3];
                    if (!BodyTransform(HkOf(c.bhk), Rcp, Pcp)) continue;
                    bool away = false;
                    if (trim) {
                        const float e[3] = { Pcp[0] - ballC[0], Pcp[1] - ballC[1], Pcp[2] - ballC[2] };
                        const float lim  = ballR + reach + U + 0.01f * kSkyrimToHavok;
                        away = dot3(e, e) > lim * lim;
                        if (away && trim == 1) continue;
                    }
                    for (int i = 0; i < nSh; ++i) {
                        if (i == kCore) continue;
                        const float rad = sd.radius[i] * sm;
                        float d[3] = { P[i][0] - Pcp[0], P[i][1] - Pcp[1], P[i][2] - Pcp[2] };
                        if (sd.topoB) {
                            const float bk[3] = { sd.back[i][0] * sm, sd.back[i][1] * sm, sd.back[i][2] * sm };
                            float Rs[9], ba[3];
                            RotFromQuat(Q[i], Rs);
                            MulVec(Rs, bk, ba);
                            const float l2 = dot3(ba, ba);
                            const float u  = l2 > 1e-12f ? std::clamp(-dot3(d, ba) / l2, 0.f, 1.f) : 0.f;
                            for (int k = 0; k < 3; ++k) d[k] += u * ba[k];
                        }
                        const float lim  = reach + rad + U;
                        if (!(dot3(d, d) <= lim * lim)) continue;
                        if (!swVRead) {
                            swVRead = true;
                            float swVc[3], swWc[3];
                            if (GetVelocity(HkOf(c.bhk), swVc, swWc)) {
                                const float rv[3] = { swVc[0] - vAnc[0], swVc[1] - vAnc[1], swVc[2] - vAnc[2] };
                                const float sp = std::sqrt(dot3(rv, rv)) * toU;
                                if (std::isfinite(sp)) swHandV = (std::max)(swHandV, sp);
                            }
                        }
                        float l[3];
                        MulVecT(Rcp, d, l);
                        float dist = 1e9f;
                        if (c.kind == 1) {
                            float e2 = 0.f;
                            for (int k = 0; k < 3; ++k) {
                                const float e = (std::max)(0.f, std::abs(l[k]) - c.h[k]);
                                e2 += e * e;
                            }
                            dist = std::sqrt(e2);
                        } else
                            for (int j = 0; j < nc; ++j) {
                                const float abv[3] = { ck.b[j][0] - ck.a[j][0], ck.b[j][1] - ck.a[j][1], ck.b[j][2] - ck.a[j][2] };
                                const float al[3]  = { l[0] - ck.a[j][0], l[1] - ck.a[j][1], l[2] - ck.a[j][2] };
                                const float L2     = dot3(abv, abv);
                                const float tt     = L2 > 1e-12f ? std::clamp(dot3(al, abv) / L2, 0.f, 1.f) : 0.f;
                                const float e[3]   = { al[0] - tt * abv[0], al[1] - tt * abv[1], al[2] - tt * abv[2] };
                                dist = (std::min)(dist, std::sqrt(dot3(e, e)) - ck.r[j]);
                            }
                        const float clear = (std::max)(0.f, dist - rad);
                        const float t     = U > 0.f ? std::clamp(1.f - clear / U, 0.f, 1.f) : 0.f;
                        if (std::isfinite(t) && t > softT[i]) {
                            softT[i] = t;
                            softAny  = true;
                        }
                        if (std::isfinite(t) && t > 0.f) swTouch = true;
                    }
                    if (trim == 2) PerfCut::Count(PerfCut::kSmall, 1, away && swVRead ? 1 : 0, 0, 0, away ? 1 : 0, 2u);
                    if (swTouch) {
                        if (wk == "HIGGS hand") swPalm = true;
                        else if (c.hand >= 0) swFinger = true;
                        else swOther = true;
                    }
                }
            }

            bool  swNipOk = false, swNipBehind = false, swNipFlip = false, swNipTurn = false;
            float swNipH = 0.f, swNipCone = 0.f;
            if (sd.nipOk) {
                bool  clearN = pv && !(softT[0] > 0.f);
                float ct[3]{}, vt[3]{}, wt3[3]{};
                const int nTip = sd.nTip;
                for (int k = 0; k < nTip; ++k) {
                    const int ti = sd.tipI[k];
                    if (softT[ti] > 0.f) clearN = false;
                    for (int j = 0; j < 3; ++j) { ct[j] += P[ti][j]; vt[j] += V[ti][j]; wt3[j] += W[ti][j]; }
                }
                for (int j = 0; j < 3; ++j) { ct[j] /= static_cast<float>(nTip); vt[j] /= static_cast<float>(nTip); wt3[j] /= static_cast<float>(nTip); }
                float nn[3]{}, spread = 0.f;
                for (int k = 0; k < nTip; ++k) {
                    const float* pa0 = P[sd.tipI[k]];
                    const float* pb0 = P[sd.tipI[(k + 1) % nTip]];
                    const float pa[3] = { pa0[0] - ct[0], pa0[1] - ct[1], pa0[2] - ct[2] }, pb[3] = { pb0[0] - ct[0], pb0[1] - ct[1], pb0[2] - ct[2] };
                    nn[0] += pa[1] * pb[2] - pa[2] * pb[1];
                    nn[1] += pa[2] * pb[0] - pa[0] * pb[2];
                    nn[2] += pa[0] * pb[1] - pa[1] * pb[0];
                    spread += std::sqrt(dot3(pa, pa)) / static_cast<float>(nTip);
                }
                float nRef[3];
                MulVec(Rc, sd.nipN0.data(), nRef);
                if (dot3(nn, nRef) < 0.f) for (int j = 0; j < 3; ++j) nn[j] = -nn[j];
                const float nl = std::sqrt(dot3(nn, nn));
                if (std::isfinite(nl) && nl > 1e-6f && std::isfinite(spread) && spread >= 0.5f * sd.nipRtU * sm) {
                    for (int j = 0; j < 3; ++j) nn[j] /= nl;
                    const float dn[3] = { P[0][0] - ct[0], P[0][1] - ct[1], P[0][2] - ct[2] };
                    const float h  = dot3(dn, nn);
                    const float dl = std::sqrt(dot3(dn, dn));
                    if (std::isfinite(h)) {
                        const float hU = h * toU;
                        if (sd.nipHN == 0 || hU < sd.nipHMinU) sd.nipHMinU = hU;
                        ++sd.nipHN;
                        swNipOk = true;
                        swNipH  = hU;
                        if (h < 0.f) {
                            ++sd.nipBehindFr;
                            swNipBehind = true;
                            if (clearN) ++sd.nipBehindClearFr;
                        }
                        if (std::isfinite(dl) && dl > 1e-7f) {
                            const float cd = std::acos(std::clamp(h / dl, -1.f, 1.f)) * 57.29578f;
                            if (std::isfinite(cd)) { sd.nipConeMaxDeg = (std::max)(sd.nipConeMaxDeg, cd); swNipCone = cd; }
                        }
                    }
                    float ub[3];
                    {
                        const float* q = Q[0];
                        const float* v = sd.nipN0.data();
                        const float t2[3] = { 2.f * (q[1] * v[2] - q[2] * v[1]), 2.f * (q[2] * v[0] - q[0] * v[2]), 2.f * (q[0] * v[1] - q[1] * v[0]) };
                        ub[0] = v[0] + q[3] * t2[0] + (q[1] * t2[2] - q[2] * t2[1]);
                        ub[1] = v[1] + q[3] * t2[1] + (q[2] * t2[0] - q[0] * t2[2]);
                        ub[2] = v[2] + q[3] * t2[2] + (q[0] * t2[1] - q[1] * t2[0]);
                    }
                    const float ul = std::sqrt(dot3(ub, ub));
                    const float cb = (std::isfinite(ul) && ul > 1e-6f) ? dot3(ub, nn) / ul : std::numeric_limits<float>::quiet_NaN();
                    if (std::isfinite(cb)) {
                        sd.nipAxMaxDeg = (std::max)(sd.nipAxMaxDeg, std::acos(std::clamp(cb, -1.f, 1.f)) * 57.29578f);
                        if (cb < 0.f) ++sd.nipAxInFr;
                    }
                    const float g = ObjectHold::SbNipFlipGuard();
                    if (g > 0.f && clearN) {
                        float Pn[3] = { P[0][0], P[0][1], P[0][2] };
                        float Qn[4] = { Q[0][0], Q[0][1], Q[0][2], Q[0][3] };
                        bool  posFlip = false, turned = false;
                        if (std::isfinite(h) && h < 0.f) {
                            float pt[3];
                            for (int j = 0; j < 3; ++j) pt[j] = P[0][j] - 2.f * g * h * nn[j];
                            if (std::isfinite(pt[0]) && std::isfinite(pt[1]) && std::isfinite(pt[2])) { std::memcpy(Pn, pt, sizeof(pt)); posFlip = true; }
                        }
                        if (std::isfinite(cb) && cb < 0.f) {
                            const float phi = 2.f * g * (std::acos(std::clamp(cb, -1.f, 1.f)) - 1.5707963f);
                            float axv[3] = { ub[1] * nn[2] - ub[2] * nn[1], ub[2] * nn[0] - ub[0] * nn[2], ub[0] * nn[1] - ub[1] * nn[0] };
                            float al = std::sqrt(dot3(axv, axv));
                            if (!(al > 1e-6f)) {
                                const float e[3] = { std::abs(nn[0]) < 0.9f ? 1.f : 0.f, std::abs(nn[0]) < 0.9f ? 0.f : 1.f, 0.f };
                                axv[0] = nn[1] * e[2] - nn[2] * e[1];
                                axv[1] = nn[2] * e[0] - nn[0] * e[2];
                                axv[2] = nn[0] * e[1] - nn[1] * e[0];
                                al = std::sqrt(dot3(axv, axv));
                            }
                            if (std::isfinite(al) && al > 1e-6f && std::isfinite(phi) && phi > 0.f) {
                                const float rv[3] = { axv[0] / al * phi, axv[1] / al * phi, axv[2] / al * phi };
                                float qr[4], qn[4];
                                QuatFromRotVec(rv, qr);
                                QuatMul(qr, Q[0], qn);
                                if (std::isfinite(qn[0]) && std::isfinite(qn[1]) && std::isfinite(qn[2]) && std::isfinite(qn[3])) { std::memcpy(Qn, qn, sizeof(qn)); turned = true; }
                            }
                        }
                        if (posFlip || turned) {
                            SetPose(HkOf(sd.bodies[0]), Pn, Qn);
                            std::memcpy(P[0], Pn, sizeof(Pn));
                            std::memcpy(Q[0], Qn, sizeof(Qn));
                            if (posFlip) { std::memcpy(V[0], vt, sizeof(vt)); ++sd.nipFlipN; swNipFlip = true; }
                            if (turned) { std::memcpy(W[0], wt3, sizeof(wt3)); ++sd.nipTurnN; swNipTurn = true; }
                        }
                    }
                }
            }

            const float tc[3] = { sd.centre[kCore][0] * sm, sd.centre[kCore][1] * sm, sd.centre[kCore][2] * sm };
            float oc[3], on[3], XCc[3], VSc[3];
            MulVec(AR, tc, oc);
            MulVec(NR, tc, on);
            for (int k = 0; k < 3; ++k) { XCc[k] = AP[k] + oc[k]; VSc[k] = (NP[k] + on[k] - XCc[k]) * inv; }

            float gW[3]{};
            const bool gOk = WorldGravity(a_rig.priv, gW);
            if (sd.s1fWeight == 1 && !sd.s1fGStandOk && gOk && a_actor) {
                const float gl = std::sqrt(dot3(gW, gW));
                const float cu = gl > 1e-3f ? -dot3(ax[0], gW) / gl : -1.f;
                auto* const st  = a_actor->AsActorState();
                const bool  sit = !st || st->GetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal || st->GetKnockState() != RE::KNOCK_STATE_ENUM::kNormal;
                const bool  rag = a_actor->IsInRagdollState();
                if (std::isfinite(cu) && cu >= 0.8192f && !sit && !rag) {
                    MulVecT(AR, gW, sd.s1fGStand);
                    sd.s1fGStandOk      = true;
                    sd.s1fGStandTiltDeg = std::acos(std::clamp(cu, -1.f, 1.f)) * 57.29578f;
                    sd.s1fGStandFrame   = g_frame;
                }
            }
            MassModel::LinIn li;
            li.dt = a_dt;
            for (int k = 0; k < 3; ++k) {
                li.e[k] = P[kCore][k] - XCc[k];
                li.u[k] = V[kCore][k] - VSc[k];
                for (int q = 0; q < 3; ++q) li.ax[q][k] = ax[q][k];
            }
            li.upHz = tv.sbJiggleUpHz; li.downHz = tv.sbJiggleDownHz; li.sideHz = tv.sbJiggleSideHz; li.outHz = tv.sbJiggleOutHz; li.inHz = tv.sbJiggleInHz;
            li.inMult  = ObjectHold::SbJiggleInMult();
            li.jmS     = jmS * ObjectHold::SbMassHzMult();
            li.firmMS  = firmMS;
            li.zSoft   = (std::max)(0.f, tv.sbJiggleDamping);
            li.zStiff  = (std::max)(0.f, tv.sbJiggleStiffDamping);
            li.zTouch  = ObjectHold::SbMassTouchZeta();
            li.touched = touched;
            li.weight  = sd.s1fWeight == 1 && sd.s1fGStandOk && gOk;
            if (li.weight) {
                std::memcpy(li.g, gW, sizeof(gW));
                MulVec(AR, sd.s1fGStand, li.gs);
            }
            MassModel::LinOut lo;
            MassModel::MassLinear(li, lo);
            float nvC[3], nwC[3], eqC[4], eaC[3];
            for (int k = 0; k < 3; ++k) nvC[k] = VSc[k] + lo.dv[k];
            QuatMul(Q[kCore], AqInv, eqC);
            QuatRotVec(eqC, eaC);
            MassModel::MassAngular(a_dt, W[kCore], wt, eaC, wAng, zAng, nwC);
            {
                const float es = dot3(li.e, ax[1]) * toU, eu = dot3(li.e, ax[0]) * toU, eo = dot3(li.e, ax[2]) * toU;
                if (std::isfinite(es) && std::isfinite(eu) && std::isfinite(eo)) {
                    sd.pushSideMax = (std::max)(sd.pushSideMax, std::abs(es));
                    sd.pushUpMax   = (std::max)(sd.pushUpMax, eu);
                    sd.pushDownMax = (std::max)(sd.pushDownMax, -eu);
                    sd.pushOutMax  = (std::max)(sd.pushOutMax, eo);
                    sd.pushInMax   = (std::max)(sd.pushInMax, -eo);
                    sd.s1fSagU[0] = es; sd.s1fSagU[1] = eu; sd.s1fSagU[2] = eo;
                }
                float Ra[9], Pa[3], co[3];
                if (BodyTransform(HkOf(sd.anchor), Ra, Pa)) {
                    S1fBoxCoord(sd, Ra, Pa, P[kCore], sm, co);
                    for (int k = 0; k < 3; ++k) {
                        const float lim = co[k] >= 0.f ? sd.s1fBoxHi[k] : -sd.s1fBoxLo[k];
                        const float a   = std::abs(co[k]);
                        if (!std::isfinite(a) || !(lim > 0.f)) continue;
                        sd.s1fBoxOffMax[k] = (std::max)(sd.s1fBoxOffMax[k], a * toU);
                        if (a >= 0.98f * lim) ++sd.s1fBoxEndFr[k];
                        if (a > lim) sd.s1fBoxOverMaxU = (std::max)(sd.s1fBoxOverMaxU, (a - lim) * toU);
                    }
                }
            }

            const int kickI = BreastFit::BodyIndex(0, 0);
            const bool kickNow = sd.def && sd.def->side == 'R' && g_s1fKickGen != 0 && sd.s1fKickGen != g_s1fKickGen;
            float nv[kAllBodies][3], nw[kAllBodies][3];
            std::memcpy(nv[kCore], nvC, sizeof(nvC));
            std::memcpy(nw[kCore], nwC, sizeof(nwC));
            const float QcInv[4] = { -Q[kCore][0], -Q[kCore][1], -Q[kCore][2], Q[kCore][3] };
            float tieMax = 0.f, tieKick = 0.f;
            int   tieI = -1;
            for (int i = 0; i < nSh; ++i) {
                if (i == kCore) continue;
                const float dl[3] = { sd.s1fDl[i][0] * sm, sd.s1fDl[i][1] * sm, sd.s1fDl[i][2] * sm };
                float r[3], vs[3];
                MulVec(Rc, dl, r);
                MassModel::CarriedVel(nvC, nwC, r, vs);
                MassModel::ShellLinear(V[i], vs, sd.s1fPrevVS[i], sd.s1fPrevOk, nv[i]);
                std::memcpy(sd.s1fPrevVS[i], vs, sizeof(vs));
                float eq[4], ea[3];
                QuatMul(Q[i], QcInv, eq);
                QuatRotVec(eq, ea);
                for (int k = 0; k < 3; ++k) nw[i][k] = nwC[k] + MassModel::SpringV(a_dt, W[i][k] - nwC[k], ea[k], wSk, zSk);

                float co[3];
                S1fLeashCoord(sd, i, Rc, P[kCore], P[i], sm, co);
                const float te = std::sqrt(dot3(co, co)) * toU;
                if (std::isfinite(te) && te > tieMax) { tieMax = te; tieI = i; }
                if (i == kickI) tieKick = te;
                if (sd.topoB && std::isfinite(te)) {
                    float& dm = sd.layDentMax[sd.topo.ring[i]];
                    dm = (std::max)(dm, te);
                    if (softT[i] > 0.f) sd.dentMax = (std::max)(sd.dentMax, te);
                    if (i >= 4 && i <= 6) sd.layLowOutDent = (std::max)(sd.layLowOutDent, te);
                }
                for (int k = 0; k < 3; ++k) {
                    const float ov = (std::max)(sd.s1fLeashLo[i][k] - co[k], co[k] - sd.s1fLeashHi[i][k]) * toU;
                    if (std::isfinite(ov) && ov > sd.s1fLeashMaxU) { sd.s1fLeashMaxU = ov; sd.s1fLeashMaxI = i; sd.s1fLeashMaxA = k; }
                    if (std::isfinite(ov) && ov > 1.f) ++sd.s1fLeashOverFr;
                }
            }
            sd.s1fPrevOk = true;

            {
                const bool atHand = softAny || touched;

                const float tts  = ObjectHold::SbTieTouchSet();
                int         nSet = 0;
                for (int i = 0; i < nSh; ++i) {
                    if (!sd.s1fTieMal[i]) continue;
                    float want = MassModel::TieWant(i == 0 ? ObjectHold::SbTieNipple() : ObjectHold::SbTieRing(S1fStage(sd, i)));
                    if (tts > 0.f && softT[i] > 0.f) {
                        want = MassModel::TieWant(tts);
                        ++nSet;
                    }
                    if (want == sd.s1fTieStrNow[i]) continue;
                    if (Engine::SetTieStrength(sd.s1fTieMal[i], want)) { sd.s1fTieStrNow[i] = want; ++sd.s1fStrWrites; }
                    else ++sd.s1fStrRefused;
                }
                if (nSet > 0) {
                    ++sd.nlbSetFr;
                    sd.nlbSetShellFr += nSet;
                }
                if (sd.s1fRootBuild >= 1) {
                    bool held = false;
                    for (int i = 1; i < nSh; ++i) {
                        if (!sd.s1fRootMal[i]) continue;
                        const float want = MassModel::RootWant(ObjectHold::SbRootTie(S1fStage(sd, i) == 0 ? 0 : 1), ObjectHold::SbRootTouchOffOn(), atHand);
                        held = held || want > 0.f;
                        if (want == sd.s1fRootStrNow[i]) continue;
                        if (Engine::SetTieStrength(sd.s1fRootMal[i], want)) { sd.s1fRootStrNow[i] = want; ++sd.s1fStrWrites; }
                        else ++sd.s1fStrRefused;
                    }
                    if (held) ++sd.s1fRootHeldFr;
                    else ++sd.s1fRootOffFr;
                }
            }
            if (tieMax > sd.s1fTieMaxU) { sd.s1fTieMaxU = tieMax; sd.s1fTieMaxI = tieI; }
            if (tieMax > 0.5f) ++sd.s1fTieOverFr;

            if (sd.s1fKickFr >= 0) {
                ++sd.s1fKickFr;
                const int f = sd.s1fKickFr;
                if (f >= 1 && f <= 3) sd.s1fKickErr[f - 1] = tieKick;
                if (f == 10) { sd.s1fKickErr[3] = tieKick; sd.s1fKickPend = 1; }
                if (f > 10) sd.s1fKickDriftU = (std::max)(sd.s1fKickDriftU, tieKick);
                if (f >= 10 + sd.s1fKickFrames10s) { sd.s1fKickPend = 2; sd.s1fKickFr = -1; }
            }
            if (kickNow) {
                sd.s1fKickGen = g_s1fKickGen;
                sd.s1fKickU   = g_s1fKickU;
                float n[3];
                MulVec(Rc, sd.s1fBasis[kickI][0].data(), n);
                for (int k = 0; k < 3; ++k) nv[kickI][k] += g_s1fKickU * sm * inv * n[k];
                sd.s1fKickFr = 0;
                for (float& x : sd.s1fKickErr) x = 0.f;
                sd.s1fKickDriftU = 0.f;
                sd.s1fKickFrames10s = (std::max)(1, static_cast<int>(10.f / a_dt + 0.5f));
            }

            const bool shapeOn = tv.sbShape >= 0.5f;
            bool fit = shapeOn && sd.smRest.ok;
            thread_local std::vector<std::array<double, 3>> pos, vel;
            if (fit) {
                pos.resize(sd.topoB ? kAllBodies - 1 : kBodies);
                vel.resize(pos.size());
                for (int i = 0; i < nSh; ++i) {
                    if (i == kCore) continue;
                    const float d[3] = { P[i][0] - AP[0], P[i][1] - AP[1], P[i][2] - AP[2] };
                    float pa[3], va[3];
                    MulVecT(AR, d, pa);
                    MulVecT(AR, V[i], va);
                    for (int k = 0; k < 3; ++k) { pos[SmJ(i)][k] = pa[k]; vel[SmJ(i)][k] = va[k]; }
                }
                if (sd.smFit.dq0[0] != 0.0 || sd.smFit.dq0[1] != 0.0 || sd.smFit.dq0[2] != 0.0) sd.smFit.dq0[0] = sd.smFit.dq0[1] = sd.smFit.dq0[2] = 0.0;
                ShapeMatch::Solve(sd.smRest, pos, vel, tv.sbShapeBeta, sd.smFit);
                fit = sd.smFit.ok;
                if (!fit) sd.smFit = {};
            }
            if (shapeOn && sd.smRest.ok && !fit) ++sd.fitSkipped;
            if (fit) {
                const auto& F = sd.smFit;
                sd.fitAngMax = (std::max)(sd.fitAngMax, static_cast<float>(2.0 * std::acos((std::min)(1.0, std::abs(F.q[3]))) * 57.29578));
                sd.detMin    = (std::min)(sd.detMin, static_cast<float>(F.det));
                sd.detMax    = (std::max)(sd.detMax, static_cast<float>(F.det));
                sd.itMax     = (std::max)(sd.itMax, F.iters);
                ++sd.fitFrames;
            }
            if (sd.topoB && softAny) {
                int rm = 0;
                for (int i = 0; i < nSh; ++i) if (i != kCore && softT[i] > 0.f) rm |= 1 << sd.topo.ring[i];
                for (int r = 0; r < 5; ++r) if (rm & (1 << r)) ++sd.layTouchFr[r];
                if (softT[4] > 0.f || softT[5] > 0.f || softT[6] > 0.f) ++sd.layLowOutFr;
            }

            if (pv && !softAny) {
                ++sd.freeFr;
                const float m = std::sqrt(dot3(li.e, li.e)) * toU;
                if (std::isfinite(m)) sd.freeCoreMax = (std::max)(sd.freeCoreMax, m);

                if (sd.present[0]) {
                    const float c0[3] = { sd.centre[0][0] * sm, sd.centre[0][1] * sm, sd.centre[0][2] * sm };
                    float o0[3];
                    MulVec(AR, c0, o0);
                    const float e0[3] = { P[0][0] - AP[0] - o0[0], P[0][1] - AP[1] - o0[1], P[0][2] - AP[2] - o0[2] };
                    const float mn = std::sqrt(dot3(e0, e0)) * toU;
                    if (std::isfinite(mn)) sd.freeNipMax = (std::max)(sd.freeNipMax, mn);
                }
            }
            {
                const bool closing = !softAny && sd.swOn;
                if (softAny && !sd.swOn) { sd.sw = {}; sd.swOn = true; }
                auto& ep = sd.sw;
                if (softAny) {
                    ++ep.fr;
                    ep.palmFr += swPalm;
                    ep.fingerFr += swFinger;
                    ep.otherFr += swOther;
                    if (swHandV >= 0.f) { ep.vMaxU = (std::max)(ep.vMaxU, swHandV); ep.vSumU += swHandV; ++ep.vN; }
                    const float m = std::sqrt(dot3(li.e, li.e)) * toU;
                    if (std::isfinite(m)) ep.coreMaxU = (std::max)(ep.coreMaxU, m);
                    ep.dentMaxU = (std::max)(ep.dentMaxU, tieMax);
                    if (fit && std::isfinite(sd.smFit.det)) { ep.detMin = (std::min)(ep.detMin, static_cast<float>(sd.smFit.det)); ++ep.detN; }
                }
                if (softAny || closing) {
                    if (swNipOk) {
                        if (ep.nipHN == 0 || swNipH < ep.nipHMinU) ep.nipHMinU = swNipH;
                        ++ep.nipHN;
                        ep.coneMaxDeg = (std::max)(ep.coneMaxDeg, swNipCone);
                    }
                    ep.nipBehind += swNipBehind;
                    ep.flips += swNipFlip;
                    ep.turns += swNipTurn;
                }
                if (closing) {
                    sd.swOn = false;
                    if (ep.fr >= 5) { sd.swPend = ep; sd.swPendOk = true; sd.swS = sd.holdS; }
                }
            }
            for (const auto& x : sd.extras)
                if (x.type >= 5 && x.joint) {
                    const float d[3] = { P[x.a][0] - P[x.b][0], P[x.a][1] - P[x.b][1], P[x.a][2] - P[x.b][2] };
                    sd.linkMax = (std::max)(sd.linkMax, std::abs(std::sqrt(dot3(d, d)) - x.rest * sm) * toU);
                }

            {
                float T[3], Tq[4], vRef[3], wRef[3];
                bool  onFit = false;
                if (!ObjectHold::SbWcOnMassOn() && fit) {
                    if (!sd.wcRestComOk) {
                        double M = 0.0;
                        for (int k = 0; k < 3; ++k) sd.wcRestCom[k] = 0.0;
                        for (int i = 0; i < nSh; ++i) {
                            if (i == kCore) continue;
                            M += sd.mass[i];
                            for (int k = 0; k < 3; ++k) sd.wcRestCom[k] += static_cast<double>(sd.mass[i]) * sd.centre[i][k] * sm;
                        }
                        if (M > 1e-6) for (int k = 0; k < 3; ++k) sd.wcRestCom[k] /= M;
                        sd.wcRestComOk = M > 1e-6;
                    }
                    if (sd.wcRestComOk) {
                        const auto& F = sd.smFit;
                        const double rel[3] = { sd.centre[kCore][0] * sm - sd.wcRestCom[0] - F.dq0[0], sd.centre[kCore][1] * sm - sd.wcRestCom[1] - F.dq0[1],
                                                sd.centre[kCore][2] * sm - sd.wcRestCom[2] - F.dq0[2] };
                        float xa[3], xw[3];
                        for (int r = 0; r < 3; ++r)
                            xa[r] = static_cast<float>(F.c[r] + F.R[r * 3] * rel[0] + F.R[r * 3 + 1] * rel[1] + F.R[r * 3 + 2] * rel[2]);
                        MulVec(AR, xa, xw);
                        const float qf[4] = { static_cast<float>(F.q[0]), static_cast<float>(F.q[1]), static_cast<float>(F.q[2]), static_cast<float>(F.q[3]) };
                        QuatMul(Aq, qf, Tq);
                        double mS = 0.0, vS[3]{};
                        for (int i = 0; i < nSh; ++i) {
                            if (i == kCore) continue;
                            mS += sd.mass[i];
                            for (int k = 0; k < 3; ++k) vS[k] += static_cast<double>(sd.mass[i]) * nv[i][k];
                        }
                        double wb[3];
                        ShapeMatch::AngularVelocity(F, wb);
                        const float wbf[3] = { static_cast<float>(wb[0]), static_cast<float>(wb[1]), static_cast<float>(wb[2]) };
                        float wbw[3], vA2[3], wA2[3];
                        MulVec(AR, wbf, wbw);
                        if (!GetVelocity(HkOf(sd.anchor), vA2, wA2)) std::memcpy(wA2, wbw, sizeof(wA2));
                        float d2 = 0.f;
                        for (int k = 0; k < 3; ++k) {
                            T[k]    = AP[k] + xw[k] + O[k];
                            vRef[k] = mS > 1e-9 ? static_cast<float>(vS[k] / mS) : nvC[k];
                            wRef[k] = wt[k] + wbw[k] - wA2[k];
                            const float dd = T[k] - (P[kCore][k] + O[k]);
                            d2 += dd * dd;
                        }
                        onFit = d2 * toU * toU <= kWcFitTrustU * kWcFitTrustU;
                    }
                }
                if (!onFit) {
                    for (int k = 0; k < 3; ++k) { T[k] = P[kCore][k] + O[k]; vRef[k] = nvC[k]; wRef[k] = nwC[k]; }
                    std::memcpy(Tq, Q[kCore], sizeof(Tq));
                }
                for (int k = 0; k < 3; ++k)
                    if (!std::isfinite(T[k]) || !std::isfinite(vRef[k]) || !std::isfinite(wRef[k])) return false;
                for (int k = 0; k < 4; ++k)
                    if (!std::isfinite(Tq[k])) return false;
                ++(onFit ? sd.s1fWcFitFr : sd.s1fWcMassFr);
                if (sd.wcTpl) {
                    RotFromQuat(Tq, sd.wcPose.R);
                    for (int k = 0; k < 3; ++k) { sd.wcPose.P[k] = T[k]; sd.wcPose.v[k] = vRef[k]; sd.wcPose.w[k] = wRef[k]; }
                    sd.wcPoseFrame = g_frame;
                    ++(onFit ? sd.wcFitFrames : sd.wcCoreFrames);
                }
                auto weld = [&](void* a_body, const float* a_off, float* a_vset, bool& a_vsetOk) -> bool {
                    void* hw = HkOf(a_body);
                    float Rw[9], Pw[3], Vw[3], Ww[3];
                    if (!BodyTransform(hw, Rw, Pw) || !GetVelocity(hw, Vw, Ww)) { a_vsetOk = false; return false; }
                    const float cap  = 0.95f * (std::max)(0.5f, tv.maxLinVel);
                    const float wl   = std::clamp(tv.sbWcWeld, 0.05f, 1.f);
                    float nvw[3], nww[3], v2 = 0.f, e2 = 0.f;
                    for (int k = 0; k < 3; ++k) {
                        const float e = T[k] - O[k] + a_off[k] - Pw[k];
                        e2 += e * e;
                        nvw[k] = vRef[k] + wl * e * inv;
                        v2 += nvw[k] * nvw[k];
                    }
                    if (v2 > cap * cap) { const float sc = cap / std::sqrt(v2); for (float& x : nvw) x *= sc; }
                    float Qw[4], eq[4], ea[3];
                    QuatFromRot(Rw, Qw);
                    const float QwInv[4] = { -Qw[0], -Qw[1], -Qw[2], Qw[3] };
                    QuatMul(Tq, QwInv, eq);
                    QuatRotVec(eq, ea);
                    for (int k = 0; k < 3; ++k) nww[k] = wRef[k] + wl * ea[k] * inv;
                    for (int k = 0; k < 3; ++k) if (!std::isfinite(nvw[k]) || !std::isfinite(nww[k])) { a_vsetOk = false; return false; }
                    SetVelocity(hw, nvw, nww);
                    std::memcpy(a_vset, nvw, sizeof(nvw));
                    a_vsetOk = true;
                    sd.wcLagMax = (std::max)(sd.wcLagMax, std::sqrt(e2) * toU);
                    return true;
                };
                const float zero3[3]{ 0.f, 0.f, 0.f };
                if (sd.wc && !weld(sd.wc, O, sd.wcVset, sd.wcVsetOk)) return false;
                if (sd.pwc && !weld(sd.pwc, zero3, sd.pwcVset, sd.pwcVsetOk)) return false;
            }

            for (int i = 0; i < nAll; ++i) {
                for (int k = 0; k < 3; ++k)
                    if (!std::isfinite(nv[i][k]) || !std::isfinite(nw[i][k])) return false;
                SetVelocity(HkOf(sd.bodies[i]), nv[i], nw[i]);
                if (pv) {
                    float r2 = 0.f;
                    for (int k = 0; k < 3; ++k) { const float x = nv[i][k] - vAnc[k]; r2 += x * x; }
                    if (std::isfinite(r2)) a_rig.shellVmax = (std::max)(a_rig.shellVmax, std::sqrt(r2));
                }
            }
            KeyframeTo(HkOf(sd.anchor), NP, Nq, inv);

            {
                MassModel::BoxKeys bk;
                bk.light = ObjectHold::SbBoxLight();
                bk.clothing = ObjectHold::SbBoxClothing();
                const float cb = MassModel::BoxClothFactor(a_rig.cloth, bk);
                sd.s1fPinchN  = MassModel::PinchForceN(ObjectHold::SbCapPinch(), sd.mass[kCore], tv.sbJiggleInHz, jmS, ObjectHold::SbBoxS(4), sd.holdS * sm, cb);
                sd.s1fFingerN = ObjectHold::SbCapFingerN();
            }
            return true;
        }

        bool ClCoreBit(const Rig& a_rig, int a_s, const Side& a_sd) {
            if (!a_sd.clCaps) return false;
            const int b = a_rig.slot * 2 + a_s;
            return b >= 0 && b < MassCap::kMaxBreasts && (MassCap::g_touchPrev[b].load(std::memory_order_relaxed) & MassCap::kTouchAny) != 0;
        }

        void ClassicDriveTail(Rig& a_rig, Side& sd, int a_s, bool a_softAny, const float (*a_P)[3], const float (*a_V)[3], const float (*a_XC)[3],
                              const bool* a_ok, const float AR[9], const float AP[3], const float vAnc[3], float a_jmS) {
            const auto& tv      = Tuning::Get();
            const float sm      = a_rig.scale * kSkyrimToHavok;
            const float toU     = 1.f / sm;
            const bool  core    = ClCoreBit(a_rig, a_s, sd);
            const bool  touched = a_softAny || core;
            ++sd.clFrames;
            if (touched) ++sd.clOnFr;
            if (core) ++sd.clCoreFr;
            if (touched && !sd.clOn) ++sd.clEdgeOn;
            if (!touched && sd.clOn) {
                ++sd.clEdgeOff;
                sd.clSinceOff = 0;
            } else if (touched)
                sd.clSinceOff = -1;

            if (sd.clSinceOff >= 0 && a_ok[kCore]) {
                float d2 = 0.f, v2 = 0.f;
                for (int k = 0; k < 3; ++k) {
                    const float d = a_P[kCore][k] - a_XC[kCore][k], v = a_V[kCore][k] - vAnc[k];
                    d2 += d * d;
                    v2 += v * v;
                }
                const float dU = std::sqrt(d2) * toU, vU = std::sqrt(v2) * toU;
                if (std::isfinite(dU)) sd.clBackDMax = (std::max)(sd.clBackDMax, dU);
                if (std::isfinite(vU)) sd.clBackVMax = (std::max)(sd.clBackVMax, vU);
                if (++sd.clSinceOff > 30) sd.clSinceOff = -1;
            }

            {
                float Rc[9], Pc[3];
                if (a_ok[kCore] && BodyTransform(HkOf(sd.bodies[kCore]), Rc, Pc)) {
                    float worst = 0.f;
                    for (int i = 0; i < kBodies; ++i) {
                        if (!a_ok[i] || !sd.clTie[i]) continue;
                        worst = (std::max)(worst, ClTieErrU(sd, i, Rc, Pc, a_P[i], sm));
                    }
                    float& slot = touched ? sd.clTieErrTouch : sd.clTieErrFree;
                    slot = (std::max)(slot, worst);
                    if (sd.clBox) {
                        float co[3];
                        ClBoxCoord(sd, AR, AP, Pc, sm, co);
                        for (int k = 0; k < 3; ++k) {
                            const float off = std::abs(co[k]) * toU, ov = (std::max)(sd.clBoxLo[k] - co[k], co[k] - sd.clBoxHi[k]) * toU;
                            if (std::isfinite(off)) sd.clBoxOffMax[k] = (std::max)(sd.clBoxOffMax[k], off);
                            if (std::isfinite(ov)) sd.clBoxOverMaxU = (std::max)(sd.clBoxOverMaxU, ov);
                        }
                    }
                }
            }

            if (sd.clTally.tiesMade > 0) {
                const float want = MassModel::ClassicTieWant(touched, ObjectHold::SbClassicTie(), ObjectHold::SbClassicTieFree());
                if (want != sd.clTieStrNow) {
                    for (int i = 0; i < kBodies; ++i) {
                        if (!sd.clTieMal[i]) continue;
                        if (Engine::SetTieStrength(sd.clTieMal[i], want)) ++sd.clWrites;
                        else ++sd.clRefused;
                    }
                    sd.clTieStrNow = want;
                }
            }
            sd.clOn = touched;

            if (sd.clCaps) {
                MassModel::BoxKeys bk;
                bk.light    = ObjectHold::SbBoxLight();
                bk.clothing = ObjectHold::SbBoxClothing();
                const float cb = MassModel::BoxClothFactor(a_rig.cloth, bk);
                sd.clPinchN  = MassModel::PinchForceN(ObjectHold::SbCapPinch(), sd.mass[kCore], tv.sbJiggleInHz, a_jmS, ObjectHold::SbBoxS(4), sd.holdS * sm, cb);
                sd.clFingerN = ObjectHold::SbCapFingerN();
            }
        }

        void NipRodGauge(Rig& a_rig, Side& sd, const float AR[9], const float AP[3]) {
            const float sm = a_rig.scale * kSkyrimToHavok;
            if (!(sm > 0.f) || !sd.bodies[0]) return;
            float R0[9], P0[3];
            if (!BodyTransform(HkOf(sd.bodies[0]), R0, P0)) return;
            float c[3]{}, c0[3]{};
            int   n = 0;
            for (int k = 0; k < sd.nTip && k < 12; ++k) {
                const int i = sd.tipI[k];
                if (i < 0 || i >= kAllBodies || !sd.bodies[i]) continue;
                float Ri[9], Pi[3];
                if (!BodyTransform(HkOf(sd.bodies[i]), Ri, Pi)) continue;
                for (int q = 0; q < 3; ++q) { c[q] += Pi[q]; c0[q] += sd.centre[i][q]; }
                ++n;
            }
            if (n < 3) return;
            for (int q = 0; q < 3; ++q) { c[q] /= n; c0[q] /= n; }
            const float dw[3] = { P0[0] - c[0], P0[1] - c[1], P0[2] - c[2] };
            float da[3];
            MulVecT(AR, dw, da);
            const float r0[3] = { sd.centre[0][0] - c0[0], sd.centre[0][1] - c0[1], sd.centre[0][2] - c0[2] };
            const float la = std::sqrt(da[0] * da[0] + da[1] * da[1] + da[2] * da[2]), lr = std::sqrt(r0[0] * r0[0] + r0[1] * r0[1] + r0[2] * r0[2]);
            (void)AP;
            if (la > 1e-6f && lr > 1e-4f) {
                const float cs  = std::clamp((da[0] * r0[0] + da[1] * r0[1] + da[2] * r0[2]) / (la * lr), -1.f, 1.f);
                const float deg = std::acos(cs) * 57.29578f;
                if (std::isfinite(deg)) {
                    ++sd.nrFrames;
                    sd.nrSwMax = (std::max)(sd.nrSwMax, deg);
                    if (deg >= 45.f) ++sd.nrSw45;
                }
            }
            if (sd.nrJoint > 0 && sd.nrOther >= 0 && sd.nrOther < kAllBodies && sd.bodies[sd.nrOther]) {
                float Ro[9], Po[3];
                if (BodyTransform(HkOf(sd.bodies[sd.nrOther]), Ro, Po)) {
                    float a[3], b[3];
                    MulVec(R0, sd.nrPA, a);
                    MulVec(Ro, sd.nrPB, b);
                    const float g[3] = { P0[0] + a[0] - Po[0] - b[0], P0[1] + a[1] - Po[1] - b[1], P0[2] + a[2] - Po[2] - b[2] };
                    const float u = std::sqrt(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]) / sm;
                    if (std::isfinite(u)) sd.nrOpenMax = (std::max)(sd.nrOpenMax, u);
                }
            }
        }

        void NipRodFrameLines(Rig& a_rig, bool a_tick) {
            if (!a_tick) return;
            for (auto& sd : a_rig.sides) {
                if (!sd.nrOn) continue;
                if (TestSeq::Running()) logger::info("HSB NIPROD STATS {:08X} '{}' {}: {} frames | the nipple's swing off its rest (anchor frame) max {:.0f} deg, frames at 45 deg or more {} | the deep "
                             "joint's opening max {:.2f} u{}", a_rig.actorId, a_rig.actorName, sd.def->side, sd.nrFrames, sd.nrSwMax, sd.nrSw45, sd.nrOpenMax,
                             sd.nrJoint == 0 ? " (no deep joint)" : "");
                sd.nrFrames = sd.nrSw45 = 0;
                sd.nrSwMax = sd.nrOpenMax = 0.f;
            }
        }
        bool Drive(Rig& a_rig, float a_dt, RE::Actor* a_actor) {
            const auto t0 = std::chrono::steady_clock::now();
            const auto& tv = Tuning::Get();
            const float sm      = a_rig.scale * kSkyrimToHavok;
            const float toU     = 1.f / sm;
            const float zeta    = (std::max)(0.f, tv.sbDamping);
            const float inv     = 1.f / a_dt;
            const float clothHz = ClothHzOf(tv, a_rig.cloth);
            const bool  shapeOn = tv.sbShape >= 0.5f;
            float w[kAllBodies];
            for (int i = 0; i < kAllBodies; ++i) w[i] = kTwoPi * (std::max)(0.f, HzOf(tv, i) * clothHz);
            const float wNet   = kTwoPi * (std::max)(0.f, tv.sbNetHz * clothHz);

            const float wBall  = kTwoPi * (std::max)(0.f, tv.sbBallHz * clothHz);
            const float zBall  = (std::max)(0.f, tv.sbBallDamping);
            const float carry  = std::clamp(tv.sbBallCarry, 0.f, 1.f);
            const float coreHoldS = ObjectHold::SbCoreHoldS();
            const float wS     = kTwoPi * (std::max)(0.f, tv.sbShapeHz);
            const float zS     = (std::max)(0.f, tv.sbShapeDamping);
            const float jm     = tv.sbJiggleMult * clothHz;
            const float zSoft  = (std::max)(0.f, tv.sbJiggleDamping);
            const float zStiff = (std::max)(0.f, tv.sbJiggleStiffDamping);
            const float firmM  = (std::max)(0.f, tv.sbJiggleFirmU) * sm;
            auto spring = [a_dt](float a_u, float a_e, float a_w, float a_z) {
                return (a_u - a_dt * a_w * a_w * a_e) / (1.f + 2.f * a_z * a_w * a_dt + a_w * a_w * a_dt * a_dt);
            };
            auto dot3 = [](const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };

            auto duckOf = [](float a_d, float a_rho, float a_share, float a_cap) -> float {
                if (!(a_d > 0.f) || !std::isfinite(a_d) || !(a_rho > 0.f) || !(a_share > 0.f) || !(a_cap > 0.f)) return 0.f;
                const float dMax = 0.8f * a_rho;
                float dk;
                if (a_d <= dMax) dk = a_rho - std::sqrt(a_rho * a_rho - a_d * a_d);
                else {
                    const float s = std::sqrt(a_rho * a_rho - dMax * dMax);
                    dk = (a_rho - s) + (a_d - dMax) * (dMax / s);
                }
                dk *= a_share;
                return std::isfinite(dk) && dk > 0.f ? (std::min)(dk, a_cap) : 0.f;
            };
            const float slipHoldS = coreHoldS;
            const float slipSS = ObjectHold::SbCoreSlipS(), slipES = ObjectHold::SbCoreSlipEndS();
            const float rollG  = ObjectHold::SbRoll();
            const float rollPS = ObjectHold::SbRollPivotS(), rollCS = ObjectHold::SbRollCapS(), rollBS = ObjectHold::SbRollBandS();

            const float rollCSlip = ObjectHold::SbRollCapSlipS();
            const bool  capSlipOn = rollCSlip > 0.f && rollCS > 0.f && rollCSlip < rollCS && ObjectHold::SbSlipSize() > 0.f;
            WorldWriteLock lock(a_rig.world.get());

            const bool pv = a_rig.priv != nullptr;
            a_rig.nAnc      = 0;
            a_rig.shellVmax = 0.f;
            if (pv && !a_rig.pcw) {
                const auto& tn = a_rig.sides[0].node->world.translate;
                const float d[3]{ tn.x * kSkyrimToHavok - a_rig.org[0], tn.y * kSkyrimToHavok - a_rig.org[1], tn.z * kSkyrimToHavok - a_rig.org[2] };
                if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > kRebaseM * kRebaseM) {
                    ShiftPrivate(a_rig, d);
                    for (int k = 0; k < 3; ++k) a_rig.org[k] += d[k];
                    ++a_rig.rebases;
                }
            }
            const float zero3[3]{ 0.f, 0.f, 0.f };
            const float* O = pv ? a_rig.org : zero3;
            for (auto& sd : a_rig.sides) {

                const float hjE    = ObjectHold::SbHoldJiggle();
                const float jmS    = sd.holdH < 1.f ? (hjE == 0.5f ? jm / std::sqrt(sd.holdH) : jm * std::pow(sd.holdH, -hjE)) : jm;
                const float firmMS = sd.holdH < 1.f ? firmM * sd.holdH : firmM;

                const float slipF   = SlipSizeF(sd.holdS);
                const float slipSSs = slipF < 1.f ? slipSS * slipF : slipSS, slipESs = slipF < 1.f ? slipES * slipF : slipES;
                const float rollPSs = slipF < 1.f ? rollPS * slipF : rollPS, rollBSs = slipF < 1.f ? rollBS * slipF : rollBS;

                const int nSh = sd.topoB ? kAllBodies : kBodies;
                const int nSm = sd.topoB ? kAllBodies - 1 : kBodies;
                float     wB[kAllBodies]{};
                if (sd.topoB)
                    for (int i = 0; i < kAllBodies; ++i) wB[i] = kTwoPi * (std::max)(0.f, HzOfB(tv, sd.topo, i) * clothHz);
                const float* const wv = sd.topoB ? wB : w;
                float NR[9], Nq[4], AR[9], AP[3], Aq[4];
                RotFromNi(sd.node->world.rotate, NR);
                QuatFromRot(NR, Nq);
                const float NP[3] = { sd.node->world.translate.x * kSkyrimToHavok - O[0], sd.node->world.translate.y * kSkyrimToHavok - O[1],
                                      sd.node->world.translate.z * kSkyrimToHavok - O[2] };
                if (!BodyTransform(HkOf(sd.anchor), AR, AP)) return false;
                QuatFromRot(AR, Aq);

                float vAnc[3]{};
                for (int k = 0; k < 3; ++k) vAnc[k] = (NP[k] - AP[k]) * inv;
                if (pv && a_rig.nAnc < 2) {
                    const int ai = a_rig.nAnc++;
                    std::memcpy(a_rig.ancP[ai], NP, sizeof(NP));
                    std::memcpy(a_rig.ancV[ai], vAnc, sizeof(vAnc));
                    std::memcpy(a_rig.ancP0[ai], AP, sizeof(AP));
                }

                const float AqInv[4] = { -Aq[0], -Aq[1], -Aq[2], Aq[3] };
                float dq[4], ws[3];
                QuatMul(Nq, AqInv, dq);
                QuatRotVec(dq, ws);
                if (sd.nrOn) NipRodGauge(a_rig, sd, AR, AP);

                if (sd.s1f) {
                    if (!DriveS1fSide(a_rig, sd, static_cast<int>(&sd - a_rig.sides.data()), a_dt, a_actor, NR, Nq, NP, AR, AP, Aq, ws, vAnc, O)) return false;
                    continue;
                }

                const bool  clTied = sd.cl && sd.clTally.tiesMade > 0 && (sd.clOn || ClCoreBit(a_rig, static_cast<int>(&sd - a_rig.sides.data()), sd));
                const float zBallS = sd.cl ? MassModel::ClassicZeta(zBall, clTied, ObjectHold::SbClassicCoreZeta()) : zBall;
                if (clTied && zBallS > zBall) ++sd.clZetaFr;

                float P[kAllBodies][3], V[kAllBodies][3], W[kAllBodies][3], XC[kAllBodies][3], VS[kAllBodies][3], Q[kAllBodies][4];
                float nvA[kAllBodies][3], nwA[kAllBodies][3];
                bool  okA[kAllBodies]{};
                for (int i = 0; i < kAllBodies; ++i) if (sd.present[i]) {
                    void* hk = HkOf(sd.bodies[i]);
                    float R[9];
                    if (!BodyTransform(hk, R, P[i]) || !GetVelocity(hk, V[i], W[i])) continue;
                    QuatFromRot(R, Q[i]);
                    const float t[3] = { sd.centre[i][0] * sm, sd.centre[i][1] * sm, sd.centre[i][2] * sm };
                    float oc[3], on[3];
                    MulVec(AR, t, oc);
                    MulVec(NR, t, on);
                    float eq[4], ea[3];
                    QuatMul(Q[i], AqInv, eq);
                    QuatRotVec(eq, ea);
                    float wi = wv[i], zi = zeta;
                    if (i == kCore) {

                        float e2 = 0.f;
                        for (int k = 0; k < 3; ++k) { const float e = P[i][k] - (AP[k] + oc[k]); e2 += e * e; }
                        const float firm = firmMS > 0.f ? std::sqrt(1.f + e2 / (firmMS * firmMS)) : 1.f;
                        wi = wBall * firm;
                        zi = zBallS;
                    }
                    for (int k = 0; k < 3; ++k) {
                        XC[i][k] = AP[k] + oc[k];
                        VS[i][k] = (NP[k] + on[k] - XC[i][k]) * inv;
                        const float wt = ws[k] * inv;
                        nvA[i][k] = VS[i][k] + spring(V[i][k] - VS[i][k], P[i][k] - XC[i][k], wi, zi);
                        nwA[i][k] = wt + spring(W[i][k] - wt, ea[k], wi, zi);
                    }
                    okA[i] = true;
                }

                const float slipSh  = sd.holdS;
                const bool  slipSOk = std::isfinite(slipSh) && slipSh >= 0.5f;
                float slipN[3]{};
                MulVec(AR, sd.outA.data(), slipN);
                {
                    const float nl = std::sqrt(dot3(slipN, slipN));
                    if (std::isfinite(nl) && nl > 0.5f) for (int k = 0; k < 3; ++k) slipN[k] /= nl;
                    else slipN[0] = slipN[1] = slipN[2] = 0.f;
                }
                const bool slipNOk = slipN[0] != 0.f || slipN[1] != 0.f || slipN[2] != 0.f;
                float relF = -1.f;
                float relShare = 0.f;
                float slipShare = 0.f;
                float rollGate = 0.f, rollRho = 0.f, rollCap = 0.f;
                float rollCapW = 0.f;
                float capWouldNow = 0.f;
                float coreOffM = -1.f;
                bool  swLetNow = false, swHomeNow = false;
                if (sd.present[kCore] && okA[kCore]) {
                    float off[3];
                    for (int k = 0; k < 3; ++k) off[k] = P[kCore][k] - XC[kCore][k];
                    {
                        const float om = std::sqrt(dot3(off, off));
                        coreOffM = std::isfinite(om) ? om : -1.f;
                    }
                    {
                        float sx[3], ux[3];
                        MulVec(AR, sd.sideA.data(), sx);
                        MulVec(AR, sd.upA.data(), ux);
                        const float es = dot3(off, sx) * toU, eu = dot3(off, ux) * toU, eo = dot3(off, slipN) * toU;
                        if (slipNOk && std::isfinite(es) && std::isfinite(eu) && std::isfinite(eo)) {
                            sd.pushSideMax = (std::max)(sd.pushSideMax, std::abs(es));
                            sd.pushUpMax   = (std::max)(sd.pushUpMax, eu);
                            sd.pushDownMax = (std::max)(sd.pushDownMax, -eu);
                            sd.pushOutMax  = (std::max)(sd.pushOutMax, eo);
                            sd.pushInMax   = (std::max)(sd.pushInMax, -eo);
                        }
                    }
                    float hBest = 0.f;
                    bool  hAny  = false;
                    if (pv) {
                        const float rB = sd.radius[kCore] * sm, rG = rB + 2.f * sm;
                        float best2 = rG * rG;
                        bool  nP = false, nF = false, nO = false;
                        for (const auto& c : a_rig.copies) {
                            if (c.owner != 0 || c.parked || !c.bhk || (c.applied & (1u << 14))) continue;
                            const std::string_view wk = c.what ? c.what : "";
                            const bool palm = wk == "HIGGS hand";
                            if (!palm && wk != "PPB box") continue;
                            float Rc[9], Pc[3];
                            if (!BodyTransform(HkOf(c.bhk), Rc, Pc)) continue;
                            StandInNear(c, Rc, XC[kCore], Pc);
                            const float dv[3] = { Pc[0] - XC[kCore][0], Pc[1] - XC[kCore][1], Pc[2] - XC[kCore][2] };
                            const float d2 = dot3(dv, dv);
                            if (!std::isfinite(d2)) continue;
                            if (d2 <= rB * rB) {
                                if (palm) nP = true;
                                else if (c.hand >= 0) nF = true;
                                else nO = true;
                            }
                            if (slipNOk && d2 < best2) {
                                best2 = d2;
                                hBest = dot3(dv, slipN);
                                hAny  = true;
                            }
                        }
                        sd.nearPalm += nP;
                        sd.nearFinger += nF;
                        sd.nearOther += nO;
                    }

                    const bool relOn = slipHoldS > 0.f && slipSSs > 0.f && slipESs > 0.f && slipSOk && carry > 0.f;
                    bool relRan = false;
                    if (relOn) {
                        const float D = slipHoldS * slipSh * sm, Dr = (std::max)(slipSSs * slipSh * sm, D), Dz = slipESs * slipSh * sm;
                        const float m = std::sqrt(dot3(off, off));
                        if (D > 0.f && Dz > Dr && std::isfinite(m)) {
                            relRan = true;
                            if (sd.slipLatched && m < D / 3.f) sd.slipLatched = false;
                            if (sd.slipLatched || m >= Dz) {
                                sd.slipLatched = true;
                                relF     = 0.f;
                                relShare = 1.f;
                                ++sd.slipHomeFrames;
                                swHomeNow = true;
                            } else if (m > Dr) {
                                relF     = D * (Dz - m) / ((Dz - Dr) * m);
                                relShare = (m - Dr) / (Dz - Dr);
                                ++sd.slipBandFrames;
                                swLetNow = true;
                            } else {
                                relF = m > D ? D / m : 1.f;
                            }
                            float fo[3];
                            for (int k = 0; k < 3; ++k) fo[k] = relF * off[k];
                            if (sd.slipPrevOk) {
                                const float st[3] = { fo[0] - sd.slipPrev[0], fo[1] - sd.slipPrev[1], fo[2] - sd.slipPrev[2] };
                                const float stU = std::sqrt(dot3(st, st)) * toU;
                                if (std::isfinite(stU)) sd.slipStepMax = (std::max)(sd.slipStepMax, stU);
                            }
                            std::memcpy(sd.slipPrev, fo, sizeof(fo));
                            sd.slipPrevOk = true;
                        }
                    }
                    if (!relRan) {
                        sd.slipLatched = false;
                        sd.slipPrevOk  = false;
                    }

                    const float share = (std::max)(rollG > 0.f && slipHoldS > 0.f ? rollG : 0.f, relShare);
                    if (share > 0.f && hAny && slipSOk && slipNOk && rollPSs > 0.f && rollCS > 0.f && rollBSs > 0.f) {
                        const float b = rollBSs * slipSh * sm;
                        const float gt = std::clamp((hBest + b) / (2.f * b), 0.f, 1.f);
                        rollRho = rollPSs * slipSh * sm;
                        rollCap = rollCS * slipSh * sm;
                        if (capSlipOn) {
                            rollCapW = rollCap;
                            rollCap  = rollCSlip * slipSh * sm;
                        }
                        if (std::isfinite(gt) && gt > 0.f && rollRho >= 0.05f * sm) {
                            rollGate  = gt;
                            slipShare = share;
                            ++sd.rollGateFrames;
                            sd.rollShareMax = (std::max)(sd.rollShareMax, share);
                        }
                    }
                    if (rollGate > 0.f) {
                        const float eo = dot3(off, slipN);
                        const float es[3] = { off[0] - eo * slipN[0], off[1] - eo * slipN[1], off[2] - eo * slipN[2] };
                        const float dk = duckOf(std::sqrt(dot3(es, es)), rollRho, slipShare, rollCap) * rollGate;
                        if (rollCapW > 0.f) {
                            const float dkW = duckOf(std::sqrt(dot3(es, es)), rollRho, slipShare, rollCapW) * rollGate;
                            if (dkW > dk && std::isfinite(dkW)) capWouldNow = (std::max)(capWouldNow, dkW * toU);
                        }
                        if (dk > 0.f) {
                            const float firm = firmMS > 0.f ? std::sqrt(1.f + dot3(off, off) / (firmMS * firmMS)) : 1.f;
                            const float wc   = wBall * firm;
                            for (int k = 0; k < 3; ++k)
                                nvA[kCore][k] = VS[kCore][k] + spring(V[kCore][k] - VS[kCore][k], off[k] + slipN[k] * dk, wc, zBallS);
                            sd.rollDuckCoreMax = (std::max)(sd.rollDuckCoreMax, dk * toU);
                        }
                    }
                }

                float swDuckNow = 0.f, swDentNow = 0.f;
                auto shellDuck = [&](const float* a_e) -> float {
                    if (!(rollGate > 0.f)) return 0.f;
                    const float eo = dot3(a_e, slipN);
                    const float es[3] = { a_e[0] - eo * slipN[0], a_e[1] - eo * slipN[1], a_e[2] - eo * slipN[2] };
                    const float dk = duckOf(std::sqrt(dot3(es, es)), rollRho, slipShare, rollCap) * rollGate;
                    if (dk > 0.f) {
                        sd.rollDuckShellMax = (std::max)(sd.rollDuckShellMax, dk * toU);
                        swDuckNow = (std::max)(swDuckNow, dk * toU);
                    }
                    if (rollCapW > 0.f) {
                        const float dkW = duckOf(std::sqrt(dot3(es, es)), rollRho, slipShare, rollCapW) * rollGate;
                        if (dkW > dk && std::isfinite(dkW)) capWouldNow = (std::max)(capWouldNow, dkW * toU);
                    }
                    return dk;
                };

                if (carry > 0.f && sd.present[kCore] && okA[kCore]) {

                    float capF = 1.f;
                    if (coreHoldS > 0.f && sd.holdS > 0.f) {
                        float off2 = 0.f;
                        for (int k = 0; k < 3; ++k) {
                            const float e = P[kCore][k] - XC[kCore][k];
                            off2 += e * e;
                        }
                        const float offL = std::sqrt(off2), D = coreHoldS * sd.holdS * sm;
                        sd.holdCapU = D * toU;
                        if (std::isfinite(offL)) sd.holdOffMax = (std::max)(sd.holdOffMax, offL * toU);
                        if (std::isfinite(offL) && offL > 1e-6f && D > 0.f && offL > D) {
                            capF = D / offL;
                            ++sd.holdCapFrames;
                        }
                    }

                    const float fC = relF >= 0.f ? relF : capF;
                    for (int i = 0; i < nSh; ++i) if (i != kCore && okA[i]) {
                        const float dl[3] = { (sd.centre[i][0] - sd.centre[kCore][0]) * sm, (sd.centre[i][1] - sd.centre[kCore][1]) * sm,
                                              (sd.centre[i][2] - sd.centre[kCore][2]) * sm };
                        float da[3], dn[3];
                        MulVec(AR, dl, da);
                        MulVec(NR, dl, dn);
                        for (int k = 0; k < 3; ++k) {
                            float xb = P[kCore][k] + da[k];
                            float vb = V[kCore][k] + (dn[k] - da[k]) * inv;
                            if (fC < 1.f) {
                                xb = XC[i][k] + fC * (xb - XC[i][k]);
                                vb = VS[i][k] + fC * (vb - VS[i][k]);
                            }
                            XC[i][k] += carry * (xb - XC[i][k]);
                            VS[i][k] += carry * (vb - VS[i][k]);
                            nvA[i][k] = VS[i][k] + spring(V[i][k] - VS[i][k], P[i][k] - XC[i][k], wv[i], zeta);
                        }
                    }
                }

                float softT[kAllBodies]{};
                bool  softAny = false;

                float swHandV = -1.f;
                bool  swPalm = false, swFinger = false, swOther = false;
                if (pv) {
                    const float U = ObjectHold::SbFitTouchU() * sm;

                    const int trim = PerfCut::Mode(ObjectHold::g_tune.perfSmall);
                    float     ballC[3]{}, ballR = 0.f;
                    if (trim) {
                        int nb = 0;
                        for (int i = 0; i < nSh; ++i)
                            if (okA[i] && i != kCore) { for (int k = 0; k < 3; ++k) ballC[k] += P[i][k]; ++nb; }
                        for (float& x : ballC) x /= static_cast<float>((std::max)(1, nb));
                        for (int i = 0; i < nSh; ++i) {
                            if (!okA[i] || i == kCore) continue;
                            const float e[3] = { P[i][0] - ballC[0], P[i][1] - ballC[1], P[i][2] - ballC[2] };
                            ballR = (std::max)(ballR, std::sqrt(dot3(e, e)) + sd.radius[i] * sm);
                        }
                    }
                    for (const auto& c : a_rig.copies) {
                        if (c.owner != 0 || c.parked || !c.bhk || (c.applied & (1u << 14))) continue;
                        const std::string_view wk = c.what ? c.what : "";
                        if (wk != "HIGGS hand" && wk != "PPB box") continue;
                        bool swVRead = false, swTouch = false;
                        if (!c.sh) continue;
                        const CopyCaps& ck = *c.sh;
                        const int nc = (std::min)(c.n, static_cast<int>(kMaxListChildren));
                        float reach = 0.f;
                        if (c.kind == 1) reach = std::sqrt(c.h[0] * c.h[0] + c.h[1] * c.h[1] + c.h[2] * c.h[2]);
                        else if (c.kind == 2)
                            for (int j = 0; j < nc; ++j)
                                reach = (std::max)(reach, (std::max)(std::sqrt(dot3(ck.a[j], ck.a[j])), std::sqrt(dot3(ck.b[j], ck.b[j]))) + ck.r[j]);
                        if (!(reach > 0.f) || !std::isfinite(reach)) continue;
                        float Rc[9], Pc[3];
                        if (!BodyTransform(HkOf(c.bhk), Rc, Pc)) continue;
                        bool away = false;
                        if (trim) {
                            const float e[3] = { Pc[0] - ballC[0], Pc[1] - ballC[1], Pc[2] - ballC[2] };
                            const float lim  = ballR + reach + U + 0.01f * kSkyrimToHavok;
                            away = dot3(e, e) > lim * lim;
                            if (away && trim == 1) continue;
                        }
                        for (int i = 0; i < nSh; ++i) {
                            if (!okA[i] || i == kCore) continue;
                            const float rad = sd.radius[i] * sm;
                            const float d[3] = { P[i][0] - Pc[0], P[i][1] - Pc[1], P[i][2] - Pc[2] };
                            const float lim  = reach + rad + U;
                            if (!(dot3(d, d) <= lim * lim)) continue;
                            if (!swVRead) {
                                swVRead = true;
                                float swVc[3], swWc[3];
                                if (GetVelocity(HkOf(c.bhk), swVc, swWc)) {
                                    const float rv[3] = { swVc[0] - vAnc[0], swVc[1] - vAnc[1], swVc[2] - vAnc[2] };
                                    const float sp = std::sqrt(dot3(rv, rv)) * toU;
                                    if (std::isfinite(sp)) swHandV = (std::max)(swHandV, sp);
                                }
                            }
                            float l[3];
                            MulVecT(Rc, d, l);
                            float dist = 1e9f;
                            if (c.kind == 1) {
                                float e2 = 0.f;
                                for (int k = 0; k < 3; ++k) {
                                    const float e = (std::max)(0.f, std::abs(l[k]) - c.h[k]);
                                    e2 += e * e;
                                }
                                dist = std::sqrt(e2);
                            } else
                                for (int j = 0; j < nc; ++j) {
                                    const float ab[3] = { ck.b[j][0] - ck.a[j][0], ck.b[j][1] - ck.a[j][1], ck.b[j][2] - ck.a[j][2] };
                                    const float al[3] = { l[0] - ck.a[j][0], l[1] - ck.a[j][1], l[2] - ck.a[j][2] };
                                    const float L2    = dot3(ab, ab);
                                    const float tt    = L2 > 1e-12f ? std::clamp(dot3(al, ab) / L2, 0.f, 1.f) : 0.f;
                                    const float e[3]  = { al[0] - tt * ab[0], al[1] - tt * ab[1], al[2] - tt * ab[2] };
                                    dist = (std::min)(dist, std::sqrt(dot3(e, e)) - ck.r[j]);
                                }
                            const float clear = (std::max)(0.f, dist - rad);
                            const float t     = U > 0.f ? std::clamp(1.f - clear / U, 0.f, 1.f) : 0.f;
                            if (std::isfinite(t) && t > softT[i]) {
                                softT[i] = t;
                                softAny  = true;
                            }
                            if (std::isfinite(t) && t > 0.f) swTouch = true;
                        }
                        if (trim == 2) PerfCut::Count(PerfCut::kSmall, 1, away && swVRead ? 1 : 0, 0, 0, away ? 1 : 0, 4u);
                        if (swTouch) {
                            if (wk == "HIGGS hand") swPalm = true;
                            else if (c.hand >= 0) swFinger = true;
                            else swOther = true;
                        }
                    }
                }
                if (softAny) {

                    int   iMax = -1;
                    float tMax = 0.f, aT = 0.f, aU = 0.f;
                    for (int i = 0; i < nSh; ++i) {
                        if (!okA[i] || i == kCore) continue;
                        const float e[3] = { P[i][0] - XC[i][0], P[i][1] - XC[i][1], P[i][2] - XC[i][2] };
                        const float m    = std::sqrt(dot3(e, e)) * toU;
                        if (!std::isfinite(m)) continue;
                        if (softT[i] > 0.f) {
                            aT = (std::max)(aT, m);
                            if (softT[i] > tMax) { tMax = softT[i]; iMax = i; }
                        } else
                            aU = (std::max)(aU, m);
                    }
                    if (iMax >= 0 && sd.softW[iMax] > 0.f) {
                        ++sd.locSoftFrames;
                        sd.locSoftT = (std::max)(sd.locSoftT, aT);
                        sd.locSoftU = (std::max)(sd.locSoftU, aU);
                    } else if (iMax >= 0) {
                        ++sd.locTfFrames;
                        sd.locTfT = (std::max)(sd.locTfT, aT);
                        sd.locTfU = (std::max)(sd.locTfU, aU);
                    }
                }
                if (sd.topoB && softAny) {
                    int rm = 0;
                    for (int i = 0; i < nSh; ++i)
                        if (i != kCore && softT[i] > 0.f && sd.topo.shell(i)) rm |= 1 << sd.topo.ring[i];
                    for (int r = 0; r < 5; ++r)
                        if (rm & (1 << r)) ++sd.layTouchFr[r];
                    if (softT[4] > 0.f || softT[5] > 0.f || softT[6] > 0.f) ++sd.layLowOutFr;
                }
                if (pv && !softAny) {

                    ++sd.freeFr;
                    const int fb[2] = { 0, kCore };
                    for (int q = 0; q < 2; ++q) {
                        const int i = fb[q];
                        if (!sd.present[i] || !okA[i]) continue;
                        const float e[3] = { P[i][0] - XC[i][0], P[i][1] - XC[i][1], P[i][2] - XC[i][2] };
                        const float m    = std::sqrt(dot3(e, e)) * toU;
                        if (!std::isfinite(m)) continue;
                        if (q == 0) sd.freeNipMax = (std::max)(sd.freeNipMax, m);
                        else        sd.freeCoreMax = (std::max)(sd.freeCoreMax, m);
                    }
                }

                bool  swNipOk = false, swNipBehind = false, swNipFlip = false, swNipTurn = false;
                float swNipH = 0.f, swNipCone = 0.f;
                if (sd.nipOk && okA[0]) {
                    bool  tipsOk = true, clearN = pv && !(softT[0] > 0.f);
                    float ct[3]{}, vt[3]{}, wt3[3]{};
                    for (int k = 0; k < sd.nTip && tipsOk; ++k) {
                        const int ti = sd.tipI[k];
                        if (!okA[ti]) { tipsOk = false; break; }
                        if (softT[ti] > 0.f) clearN = false;
                        for (int j = 0; j < 3; ++j) { ct[j] += P[ti][j]; vt[j] += V[ti][j]; wt3[j] += W[ti][j]; }
                    }
                    if (tipsOk) {
                        for (int j = 0; j < 3; ++j) {
                            ct[j] /= static_cast<float>(sd.nTip);
                            vt[j] /= static_cast<float>(sd.nTip);
                            wt3[j] /= static_cast<float>(sd.nTip);
                        }
                        float nn[3]{}, spread = 0.f;
                        for (int k = 0; k < sd.nTip; ++k) {
                            const float* pa0 = P[sd.tipI[k]];
                            const float* pb0 = P[sd.tipI[(k + 1) % sd.nTip]];
                            const float pa[3] = { pa0[0] - ct[0], pa0[1] - ct[1], pa0[2] - ct[2] }, pb[3] = { pb0[0] - ct[0], pb0[1] - ct[1], pb0[2] - ct[2] };
                            nn[0] += pa[1] * pb[2] - pa[2] * pb[1];
                            nn[1] += pa[2] * pb[0] - pa[0] * pb[2];
                            nn[2] += pa[0] * pb[1] - pa[1] * pb[0];
                            spread += std::sqrt(dot3(pa, pa)) / static_cast<float>(sd.nTip);
                        }
                        float nRef[3];
                        MulVec(AR, sd.nipN0.data(), nRef);
                        if (dot3(nn, nRef) < 0.f) for (int j = 0; j < 3; ++j) nn[j] = -nn[j];
                        const float nl = std::sqrt(dot3(nn, nn));
                        if (std::isfinite(nl) && nl > 1e-6f && std::isfinite(spread) && spread >= 0.5f * sd.nipRtU * sm) {
                            for (int j = 0; j < 3; ++j) nn[j] /= nl;
                            const float dn[3] = { P[0][0] - ct[0], P[0][1] - ct[1], P[0][2] - ct[2] };
                            const float h  = dot3(dn, nn);
                            const float dl = std::sqrt(dot3(dn, dn));
                            if (std::isfinite(h)) {
                                const float hU = h * toU;
                                if (sd.nipHN == 0 || hU < sd.nipHMinU) sd.nipHMinU = hU;
                                ++sd.nipHN;
                                swNipOk = true;
                                swNipH  = hU;
                                if (h < 0.f) {
                                    ++sd.nipBehindFr;
                                    swNipBehind = true;
                                    if (clearN) ++sd.nipBehindClearFr;
                                }
                                if (std::isfinite(dl) && dl > 1e-7f) {
                                    const float cd = std::acos(std::clamp(h / dl, -1.f, 1.f)) * 57.29578f;
                                    if (std::isfinite(cd)) {
                                        sd.nipConeMaxDeg = (std::max)(sd.nipConeMaxDeg, cd);
                                        swNipCone = cd;
                                    }
                                }
                            }

                            float ub[3];
                            {
                                const float* q = Q[0];
                                const float* v = sd.nipN0.data();
                                const float t2[3] = { 2.f * (q[1] * v[2] - q[2] * v[1]), 2.f * (q[2] * v[0] - q[0] * v[2]), 2.f * (q[0] * v[1] - q[1] * v[0]) };
                                ub[0] = v[0] + q[3] * t2[0] + (q[1] * t2[2] - q[2] * t2[1]);
                                ub[1] = v[1] + q[3] * t2[1] + (q[2] * t2[0] - q[0] * t2[2]);
                                ub[2] = v[2] + q[3] * t2[2] + (q[0] * t2[1] - q[1] * t2[0]);
                            }
                            const float ul = std::sqrt(dot3(ub, ub));
                            const float cb = (std::isfinite(ul) && ul > 1e-6f) ? dot3(ub, nn) / ul : std::numeric_limits<float>::quiet_NaN();
                            if (std::isfinite(cb)) {
                                sd.nipAxMaxDeg = (std::max)(sd.nipAxMaxDeg, std::acos(std::clamp(cb, -1.f, 1.f)) * 57.29578f);
                                if (cb < 0.f) ++sd.nipAxInFr;
                            }
                            const float g = ObjectHold::SbNipFlipGuard();
                            if (g > 0.f && clearN) {
                                float Pn[3] = { P[0][0], P[0][1], P[0][2] };
                                float Qn[4] = { Q[0][0], Q[0][1], Q[0][2], Q[0][3] };
                                bool  posFlip = false, turned = false;
                                if (std::isfinite(h) && h < 0.f) {
                                    float pt[3];
                                    for (int j = 0; j < 3; ++j) pt[j] = P[0][j] - 2.f * g * h * nn[j];
                                    if (std::isfinite(pt[0]) && std::isfinite(pt[1]) && std::isfinite(pt[2])) {
                                        std::memcpy(Pn, pt, sizeof(pt));
                                        posFlip = true;
                                    }
                                }
                                if (std::isfinite(cb) && cb < 0.f) {
                                    const float phi = 2.f * g * (std::acos(std::clamp(cb, -1.f, 1.f)) - 1.5707963f);
                                    float ax[3] = { ub[1] * nn[2] - ub[2] * nn[1], ub[2] * nn[0] - ub[0] * nn[2], ub[0] * nn[1] - ub[1] * nn[0] };
                                    float al = std::sqrt(dot3(ax, ax));
                                    if (!(al > 1e-6f)) {
                                        const float e[3] = { std::abs(nn[0]) < 0.9f ? 1.f : 0.f, std::abs(nn[0]) < 0.9f ? 0.f : 1.f, 0.f };
                                        ax[0] = nn[1] * e[2] - nn[2] * e[1];
                                        ax[1] = nn[2] * e[0] - nn[0] * e[2];
                                        ax[2] = nn[0] * e[1] - nn[1] * e[0];
                                        al = std::sqrt(dot3(ax, ax));
                                    }
                                    if (std::isfinite(al) && al > 1e-6f && std::isfinite(phi) && phi > 0.f) {
                                        const float rv[3] = { ax[0] / al * phi, ax[1] / al * phi, ax[2] / al * phi };
                                        float qr[4], qn[4];
                                        QuatFromRotVec(rv, qr);
                                        QuatMul(qr, Q[0], qn);
                                        if (std::isfinite(qn[0]) && std::isfinite(qn[1]) && std::isfinite(qn[2]) && std::isfinite(qn[3])) {
                                            std::memcpy(Qn, qn, sizeof(qn));
                                            turned = true;
                                        }
                                    }
                                }
                                if (posFlip || turned) {
                                    SetPose(HkOf(sd.bodies[0]), Pn, Qn);
                                    std::memcpy(P[0], Pn, sizeof(Pn));
                                    std::memcpy(Q[0], Qn, sizeof(Qn));
                                    if (posFlip) std::memcpy(V[0], vt, sizeof(vt));
                                    if (turned) std::memcpy(W[0], wt3, sizeof(wt3));

                                    float eq[4], ea[3];
                                    QuatMul(Q[0], AqInv, eq);
                                    QuatRotVec(eq, ea);
                                    for (int k = 0; k < 3; ++k) {
                                        nvA[0][k] = VS[0][k] + spring(V[0][k] - VS[0][k], P[0][k] - XC[0][k], wv[0], zeta);
                                        nwA[0][k] = ws[k] * inv + spring(W[0][k] - ws[k] * inv, ea[k], wv[0], zeta);
                                    }
                                    if (posFlip) { ++sd.nipFlipN; swNipFlip = true; }
                                    if (turned) { ++sd.nipTurnN; swNipTurn = true; }
                                }
                            }
                        }
                    }
                }
                bool  swFadeNow = false, swFullNow = false;
                int   swCutNowN = 0;
                float swCutNowPct = 0.f;

                bool fit = shapeOn && sd.smRest.ok;
                for (int i = 0; fit && i < nSh; ++i) fit = i == kCore || okA[i];
                thread_local std::vector<std::array<double, 3>> pos, vel;
                if (fit) {
                    pos.resize(nSm);
                    vel.resize(nSm);
                    for (int i = 0; i < nSh; ++i) if (i != kCore) {
                        const float d[3] = { P[i][0] - AP[0], P[i][1] - AP[1], P[i][2] - AP[2] };
                        float pa[3], va[3];
                        MulVecT(AR, d, pa);
                        MulVecT(AR, V[i], va);
                        for (int k = 0; k < 3; ++k) { pos[SmJ(i)][k] = pa[k]; vel[SmJ(i)][k] = va[k]; }
                    }

                    bool solved = false;
                    if (const float su = ObjectHold::SbSoftUnder(); su > 0.f && softAny && static_cast<int>(sd.smRest.m.size()) == nSm) {
                        thread_local std::vector<double> wts;
                        wts.assign(sd.smRest.m.begin(), sd.smRest.m.end());
                        double cutSum = 0.0;
                        int    nCut   = 0;

                        double carryF = 1.0;
                        if (const float scf = ObjectHold::SbSoftCarry(); scf > 0.f && coreOffM >= 0.f && slipSOk) {
                            const float Dk = (coreHoldS > 0.f ? coreHoldS : 0.25f) * slipSh * sm;
                            const float kk = Dk > 0.f ? std::clamp((coreOffM - 0.5f * Dk) / (0.5f * Dk), 0.f, 1.f) : 0.f;
                            if (std::isfinite(kk) && kk > 0.f) carryF = (std::max)(0.0, 1.0 - static_cast<double>(scf) * static_cast<double>(kk));
                        }
                        int nWould = 0;
                        for (int i = 0; i < nSh; ++i) if (i != kCore) {
                            double cut = wts[SmJ(i)] * static_cast<double>(su * softT[i] * sd.softW[i]);
                            if (cut > 0.0 && std::isfinite(cut)) ++nWould;
                            if (carryF < 1.0) cut *= carryF;
                            if (cut > 0.0 && std::isfinite(cut)) {
                                wts[SmJ(i)] -= cut;
                                cutSum += cut;
                                ++nCut;
                            }
                        }
                        if (nWould > 0 && carryF < 1.0) {
                            ++sd.softCarryFr;
                            swFadeNow = true;
                            if (nCut == 0) {
                                ++sd.softCarryFullFr;
                                swFullNow = true;
                            }
                        }
                        const double Mr = sd.smRest.M;
                        if (nCut > 0 && cutSum > 0.0 && Mr > 0.0) {
                            if (Mr - cutSum < 0.5 * Mr) {
                                const double lam = 0.5 * Mr / cutSum;
                                for (int i = 0; i < nSm; ++i) wts[i] = sd.smRest.m[i] - lam * (sd.smRest.m[i] - wts[i]);
                                cutSum *= lam;
                                ++sd.softGuardFrames;
                            }
                            solved = ShapeMatch::SolveWeighted(sd.smRest, pos, vel, tv.sbShapeBeta, wts, sd.smFit);
                            if (solved) {
                                ++sd.softFrames;
                                sd.softMaxN   = (std::max)(sd.softMaxN, nCut);
                                sd.softCutMax = (std::max)(sd.softCutMax, static_cast<float>(100.0 * cutSum / Mr));
                                swCutNowN   = nCut;
                                swCutNowPct = static_cast<float>(100.0 * cutSum / Mr);
                            } else
                                ++sd.softSolveFail;
                        }
                    }
                    if (!solved) {
                        if (sd.smFit.dq0[0] != 0.0 || sd.smFit.dq0[1] != 0.0 || sd.smFit.dq0[2] != 0.0)
                            sd.smFit.dq0[0] = sd.smFit.dq0[1] = sd.smFit.dq0[2] = 0.0;
                        ShapeMatch::Solve(sd.smRest, pos, vel, tv.sbShapeBeta, sd.smFit);
                    }
                    fit = sd.smFit.ok;
                    if (!fit) sd.smFit = {};
                }
                if (shapeOn && sd.smRest.ok && !fit) ++sd.fitSkipped;

                bool  fitPose = false;
                float qFit[4]{ 0.f, 0.f, 0.f, 1.f }, wFit[3]{};
                if (fit) {
                    const auto& F = sd.smFit;
                    float ax[3][3];
                    MulVec(AR, sd.upA.data(), ax[0]);
                    MulVec(AR, sd.sideA.data(), ax[1]);
                    MulVec(AR, sd.outA.data(), ax[2]);

                    const float qf[4] = { static_cast<float>(F.q[0]), static_cast<float>(F.q[1]), static_cast<float>(F.q[2]), static_cast<float>(F.q[3]) };
                    float qT[4];
                    QuatMul(Aq, qf, qT);
                    const float qTinv[4] = { -qT[0], -qT[1], -qT[2], qT[3] };
                    double wb[3];
                    ShapeMatch::AngularVelocity(F, wb);
                    const float wbf[3] = { static_cast<float>(wb[0]), static_cast<float>(wb[1]), static_cast<float>(wb[2]) };
                    float wbw[3], vAnc[3], wAnc[3];
                    MulVec(AR, wbf, wbw);
                    if (!GetVelocity(HkOf(sd.anchor), vAnc, wAnc)) std::memcpy(wAnc, wbw, sizeof(wAnc));
                    float wT[3];
                    for (int k = 0; k < 3; ++k) wT[k] = ws[k] * inv + wbw[k] - wAnc[k];
                    std::memcpy(qFit, qT, sizeof(qFit));
                    std::memcpy(wFit, wT, sizeof(wFit));
                    fitPose = true;
                    for (int i = 0; i < nSh; ++i) if (i != kCore) {
                        double g[3], vf[3];
                        ShapeMatch::Goal(sd.smRest, F, SmJ(i), pos[SmJ(i)], g, vf);
                        const float ga[3] = { static_cast<float>(g[0]), static_cast<float>(g[1]), static_cast<float>(g[2]) };
                        const float va[3] = { static_cast<float>(vf[0]), static_cast<float>(vf[1]), static_cast<float>(vf[2]) };
                        float gw[3], vfw[3];
                        MulVec(AR, ga, gw);
                        MulVec(AR, va, vfw);
                        for (int k = 0; k < 3; ++k) gw[k] += AP[k];

                        float eJ[3], uJ[3], uJn[3]{};
                        for (int k = 0; k < 3; ++k) { eJ[k] = gw[k] - XC[i][k]; uJ[k] = vfw[k] - VS[i][k]; }
                        const float topM = 1.f + (tv.sbTopHz - 1.f) * sd.topW[i];
                        for (int a = 0; a < 3; ++a) {
                            const float e = dot3(eJ, ax[a]), u = dot3(uJ, ax[a]);
                            float hz, z;
                            if (a == 0) {
                                if (e >= 0.f) { hz = tv.sbJiggleUpHz * (1.f + (tv.sbBottomLift - 1.f) * sd.botW[i]); z = zSoft; }
                                else          { hz = tv.sbJiggleDownHz; z = zStiff; }
                            } else if (a == 1) { hz = tv.sbJiggleSideHz; z = zSoft; }
                            else {
                                if (e >= 0.f) { hz = tv.sbJiggleOutHz; z = zSoft; }
                                else          { hz = tv.sbJiggleInHz; z = zStiff; }
                            }

                            const float firm = firmMS > 0.f ? std::sqrt(1.f + (e / firmMS) * (e / firmMS)) : 1.f;
                            const float u2 = spring(u, e, kTwoPi * (std::max)(0.f, hz * jmS * topM * firm), z);
                            for (int k = 0; k < 3; ++k) uJn[k] += u2 * ax[a][k];
                        }

                        const float eSv[3] = { P[i][0] - gw[0], P[i][1] - gw[1], P[i][2] - gw[2] };
                        const float sdk = shellDuck(eSv);
                        float e2J = 0.f, e2S = 0.f;
                        for (int k = 0; k < 3; ++k) {
                            const float eS = eSv[k];
                            nvA[i][k] = VS[i][k] + uJn[k] + spring(V[i][k] - vfw[k], sdk > 0.f ? eS + slipN[k] * sdk : eS, wS, zS);
                            e2J += eJ[k] * eJ[k];
                            e2S += eS * eS;
                        }

                        float eq[4], ea[3];
                        QuatMul(Q[i], qTinv, eq);
                        QuatRotVec(eq, ea);
                        for (int k = 0; k < 3; ++k) nwA[i][k] = wT[k] + spring(W[i][k] - wT[k], ea[k], wS, zS);
                        sd.jigMax  = (std::max)(sd.jigMax, std::sqrt(e2J) * toU);
                        sd.dentMax = (std::max)(sd.dentMax, std::sqrt(e2S) * toU);
                        swDentNow  = (std::max)(swDentNow, std::sqrt(e2S) * toU);
                        if (sd.topoB && sd.topo.shell(i)) {
                            const float dU = std::sqrt(e2S) * toU;
                            float&      dm = sd.layDentMax[sd.topo.ring[i]];
                            dm = (std::max)(dm, dU);
                            if (i >= 4 && i <= 6) sd.layLowOutDent = (std::max)(sd.layLowOutDent, dU);
                        }
                    }
                    sd.fitAngMax = (std::max)(sd.fitAngMax, static_cast<float>(2.0 * std::acos((std::min)(1.0, std::abs(F.q[3]))) * 57.29578));
                    sd.detMin    = (std::min)(sd.detMin, static_cast<float>(F.det));
                    sd.detMax    = (std::max)(sd.detMax, static_cast<float>(F.det));
                    sd.itMax     = (std::max)(sd.itMax, F.iters);
                    ++sd.fitFrames;
                }

                if (!fit && rollGate > 0.f)
                    for (int i = 0; i < nSh; ++i) if (i != kCore && okA[i]) {
                        const float e0[3] = { P[i][0] - XC[i][0], P[i][1] - XC[i][1], P[i][2] - XC[i][2] };
                        const float sdk = shellDuck(e0);
                        if (sdk > 0.f)
                            for (int k = 0; k < 3; ++k) nvA[i][k] = VS[i][k] + spring(V[i][k] - VS[i][k], e0[k] + slipN[k] * sdk, wv[i], zeta);
                    }
                if (capWouldNow > 0.f) {
                    ++sd.rollCapSlipFr;
                    sd.rollCapSlipWouldMax = (std::max)(sd.rollCapSlipWouldMax, capWouldNow);
                }

                {
                    const bool closing = !softAny && sd.swOn;
                    if (softAny && !sd.swOn) {
                        sd.sw   = {};
                        sd.swOn = true;
                    }
                    auto& ep = sd.sw;
                    if (softAny) {
                        ++ep.fr;
                        ep.palmFr += swPalm;
                        ep.fingerFr += swFinger;
                        ep.otherFr += swOther;
                        if (swHandV >= 0.f) {
                            ep.vMaxU = (std::max)(ep.vMaxU, swHandV);
                            ep.vSumU += swHandV;
                            ++ep.vN;
                        }
                        if (coreOffM >= 0.f) ep.coreMaxU = (std::max)(ep.coreMaxU, coreOffM * toU);
                        if (swCutNowN > 0) {
                            ++ep.cutFr;
                            ep.cutN   = (std::max)(ep.cutN, swCutNowN);
                            ep.cutPct = (std::max)(ep.cutPct, swCutNowPct);
                        }
                        ep.fadeFr += swFadeNow;
                        ep.fullFr += swFullNow;
                        ep.letFr += swLetNow;
                        ep.homeFr += swHomeNow;
                        ep.duckMaxU = (std::max)(ep.duckMaxU, swDuckNow);
                        if (capWouldNow > 0.f) {
                            ++ep.capFr;
                            ep.capWouldU = (std::max)(ep.capWouldU, capWouldNow);
                            ep.capU      = rollCap * toU;
                        }
                        ep.dentMaxU = (std::max)(ep.dentMaxU, swDentNow);
                        if (fit && std::isfinite(sd.smFit.det)) {
                            ep.detMin = (std::min)(ep.detMin, static_cast<float>(sd.smFit.det));
                            ++ep.detN;
                        }
                    }
                    if (softAny || closing) {
                        if (swNipOk) {
                            if (ep.nipHN == 0 || swNipH < ep.nipHMinU) ep.nipHMinU = swNipH;
                            ++ep.nipHN;
                            ep.coneMaxDeg = (std::max)(ep.coneMaxDeg, swNipCone);
                        }
                        ep.nipBehind += swNipBehind;
                        ep.flips += swNipFlip;
                        ep.turns += swNipTurn;
                    }
                    if (closing) {
                        sd.swOn = false;
                        if (ep.fr >= 5) {
                            sd.swPend   = ep;
                            sd.swPendOk = true;
                            sd.swS      = sd.holdS;
                        }
                    }
                }

                for (const auto& x : sd.extras)
                    if (x.type >= 5 && x.joint && okA[x.a] && okA[x.b]) {
                        const float d[3] = { P[x.a][0] - P[x.b][0], P[x.a][1] - P[x.b][1], P[x.a][2] - P[x.b][2] };
                        sd.linkMax = (std::max)(sd.linkMax, std::abs(std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) - x.rest * sm) * toU);
                    }

                for (const auto& L : sd.links) {
                    const float wl = wNet;
                    if (wl <= 0.f || !okA[L.a] || !okA[L.b]) continue;
                    const float den = 1.f + 2.f * zeta * wl * a_dt + wl * wl * a_dt * a_dt;
                    const float rel[3] = { L.rel[0] * sm, L.rel[1] * sm, L.rel[2] * sm };
                    float r0[3];
                    MulVec(AR, rel, r0);
                    const float ma = sd.mass[L.a], mb = sd.mass[L.b], mu = ma * mb / (ma + mb);
                    float e2 = 0.f;
                    for (int c = 0; c < 3; ++c) {
                        const float e  = (P[L.b][c] - P[L.a][c]) - r0[c];
                        const float u  = nvA[L.b][c] - nvA[L.a][c];
                        const float u2 = (u - a_dt * wl * wl * e) / den;
                        const float du = u2 - u;
                        nvA[L.b][c] += du * mu / mb;
                        nvA[L.a][c] -= du * mu / ma;
                        e2 += e * e;
                    }
                    sd.netMax[L.type] = (std::max)(sd.netMax[L.type], std::sqrt(e2) * toU);
                }

                if ((sd.wc || sd.pwc || sd.wcTpl) && !sd.wcRestComOk) {

                    double M = 0.0;
                    for (int k = 0; k < 3; ++k) sd.wcRestCom[k] = 0.0;
                    for (int i = 0; i < nSh; ++i) if (i != kCore) {
                        M += sd.mass[i];
                        for (int k = 0; k < 3; ++k) sd.wcRestCom[k] += static_cast<double>(sd.mass[i]) * sd.centre[i][k] * sm;
                    }
                    if (M > 1e-6) for (int k = 0; k < 3; ++k) sd.wcRestCom[k] /= M;
                    sd.wcRestComOk = M > 1e-6;
                }
                const bool follow = fitPose && sd.wcRestComOk;
                float vRefFit[3]{};
                if (follow) {
                    double mS = 0.0, vS[3]{};
                    for (int i = 0; i < nSh; ++i) {
                        if (!okA[i] || i == kCore) continue;
                        mS += sd.mass[i];
                        for (int k = 0; k < 3; ++k) vS[k] += static_cast<double>(sd.mass[i]) * nvA[i][k];
                    }
                    for (int k = 0; k < 3; ++k) vRefFit[k] = mS > 1e-9 ? static_cast<float>(vS[k] / mS) : nvA[kCore][k];
                }
                auto weldOne = [&](void* a_body, const float* a_off, float* a_vset, bool& a_vsetOk, float& a_lagMax, float& a_angMax, float& a_pushMax,
                                   bool& a_usedFit) -> bool {
                    void* hw = HkOf(a_body);
                    float Rw[9], Pw[3], Vw[3], Ww[3];

                    if (!BodyTransform(hw, Rw, Pw) || !GetVelocity(hw, Vw, Ww)) { a_vsetOk = false; return false; }
                    const float cap = 0.95f * (std::max)(0.5f, tv.maxLinVel);
                    if (a_vsetOk) {
                        float dv2 = 0.f;
                        for (int k = 0; k < 3; ++k) {
                            const float dv = Vw[k] - a_vset[k];
                            dv2 += dv * dv;
                        }
                        a_pushMax = (std::max)(a_pushMax, std::sqrt(dv2) * toU);
                    }
                    float T[3], Tq[4], vRef[3], wRef[3];
                    a_usedFit = false;
                    if (follow) {
                        const auto& F = sd.smFit;

                        const double rel[3] = { sd.centre[kCore][0] * sm - sd.wcRestCom[0] - F.dq0[0], sd.centre[kCore][1] * sm - sd.wcRestCom[1] - F.dq0[1],
                                                sd.centre[kCore][2] * sm - sd.wcRestCom[2] - F.dq0[2] };
                        float xa[3], xw[3];
                        for (int r = 0; r < 3; ++r)
                            xa[r] = static_cast<float>(F.c[r] + F.R[r * 3] * rel[0] + F.R[r * 3 + 1] * rel[1] + F.R[r * 3 + 2] * rel[2]);
                        MulVec(AR, xa, xw);
                        for (int k = 0; k < 3; ++k) {
                            T[k]    = AP[k] + xw[k] + a_off[k];
                            vRef[k] = vRefFit[k];
                            wRef[k] = wFit[k];
                        }
                        std::memcpy(Tq, qFit, sizeof(Tq));

                        bool fin = true;
                        float d2 = 0.f;
                        for (int k = 0; k < 3; ++k) {
                            fin = fin && std::isfinite(T[k]) && std::isfinite(vRef[k]) && std::isfinite(wRef[k]);
                            const float d = T[k] - (P[kCore][k] + a_off[k]);
                            d2 += d * d;
                        }
                        for (int k = 0; k < 4; ++k) fin = fin && std::isfinite(Tq[k]);
                        a_usedFit = fin && d2 * toU * toU <= kWcFitTrustU * kWcFitTrustU;
                    }
                    if (!a_usedFit) {
                        for (int k = 0; k < 3; ++k) {
                            T[k]    = P[kCore][k] + a_off[k];
                            vRef[k] = nvA[kCore][k];
                            wRef[k] = nwA[kCore][k];
                        }
                        std::memcpy(Tq, Q[kCore], sizeof(Tq));
                    }
                    const float weld = std::clamp(tv.sbWcWeld, 0.05f, 1.f);
                    float nv[3], nw[3], e2 = 0.f, v2 = 0.f;
                    for (int k = 0; k < 3; ++k) {
                        const float e = T[k] - Pw[k];
                        e2 += e * e;
                        nv[k] = vRef[k] + weld * e * inv;
                        v2 += nv[k] * nv[k];
                    }
                    if (v2 > cap * cap) {
                        const float sc = cap / std::sqrt(v2);
                        for (float& x : nv) x *= sc;
                    }
                    float Qw[4], eq[4], ea[3];
                    QuatFromRot(Rw, Qw);
                    const float QwInv[4] = { -Qw[0], -Qw[1], -Qw[2], Qw[3] };
                    QuatMul(Tq, QwInv, eq);
                    QuatRotVec(eq, ea);
                    for (int k = 0; k < 3; ++k) nw[k] = wRef[k] + weld * ea[k] * inv;

                    for (int k = 0; k < 3; ++k)
                        if (!std::isfinite(nv[k]) || !std::isfinite(nw[k])) { a_vsetOk = false; return false; }
                    SetVelocity(hw, nv, nw);
                    std::memcpy(a_vset, nv, sizeof(nv));
                    a_vsetOk = true;
                    a_lagMax = (std::max)(a_lagMax, std::sqrt(e2) * toU);
                    a_angMax = (std::max)(a_angMax, std::sqrt(ea[0] * ea[0] + ea[1] * ea[1] + ea[2] * ea[2]) * 57.29578f);
                    return true;
                };

                auto stopOne = [](void* a_body, bool& a_vsetOk) {
                    const float zero[3]{ 0.f, 0.f, 0.f };
                    SetVelocity(HkOf(a_body), zero, zero);
                    a_vsetOk = false;
                };

                auto poseOne = [&](const float* a_off, CopyHostPose& a_pose, bool& a_usedFit) -> bool {
                    float T[3], Tq[4], vRef[3], wRef[3];
                    a_usedFit = false;
                    if (follow) {
                        const auto& F = sd.smFit;

                        const double rel[3] = { sd.centre[kCore][0] * sm - sd.wcRestCom[0] - F.dq0[0], sd.centre[kCore][1] * sm - sd.wcRestCom[1] - F.dq0[1],
                                                sd.centre[kCore][2] * sm - sd.wcRestCom[2] - F.dq0[2] };
                        float xa[3], xw[3];
                        for (int r = 0; r < 3; ++r)
                            xa[r] = static_cast<float>(F.c[r] + F.R[r * 3] * rel[0] + F.R[r * 3 + 1] * rel[1] + F.R[r * 3 + 2] * rel[2]);
                        MulVec(AR, xa, xw);
                        for (int k = 0; k < 3; ++k) {
                            T[k]    = AP[k] + xw[k] + a_off[k];
                            vRef[k] = vRefFit[k];
                            wRef[k] = wFit[k];
                        }
                        std::memcpy(Tq, qFit, sizeof(Tq));

                        bool fin = true;
                        float d2 = 0.f;
                        for (int k = 0; k < 3; ++k) {
                            fin = fin && std::isfinite(T[k]) && std::isfinite(vRef[k]) && std::isfinite(wRef[k]);
                            const float d = T[k] - (P[kCore][k] + a_off[k]);
                            d2 += d * d;
                        }
                        for (int k = 0; k < 4; ++k) fin = fin && std::isfinite(Tq[k]);
                        a_usedFit = fin && d2 * toU * toU <= kWcFitTrustU * kWcFitTrustU;
                    }
                    if (!a_usedFit) {
                        for (int k = 0; k < 3; ++k) {
                            T[k]    = P[kCore][k] + a_off[k];
                            vRef[k] = nvA[kCore][k];
                            wRef[k] = nwA[kCore][k];
                        }
                        std::memcpy(Tq, Q[kCore], sizeof(Tq));
                    }
                    for (int k = 0; k < 3; ++k)
                        if (!std::isfinite(T[k]) || !std::isfinite(vRef[k]) || !std::isfinite(wRef[k])) return false;
                    for (int k = 0; k < 4; ++k)
                        if (!std::isfinite(Tq[k])) return false;
                    RotFromQuat(Tq, a_pose.R);
                    for (int k = 0; k < 3; ++k) {
                        a_pose.P[k] = T[k];
                        a_pose.v[k] = vRef[k];
                        a_pose.w[k] = wRef[k];
                    }
                    return true;
                };
                const bool coreOk = sd.present[kCore] && okA[kCore];
                if (sd.wc) {
                    if (!coreOk) stopOne(sd.wc, sd.wcVsetOk);
                    else {
                        bool usedFit = false;
                        if (!weldOne(sd.wc, O, sd.wcVset, sd.wcVsetOk, sd.wcLagMax, sd.wcAngMax, sd.wcPushMax, usedFit)) return false;
                        ++(usedFit ? sd.wcFitFrames : sd.wcCoreFrames);
                        if (follow && !usedFit) ++sd.wcFitRejected;
                    }
                }
                if (sd.wcTpl) {
                    if (!coreOk) {
                        for (int k = 0; k < 3; ++k) sd.wcPose.v[k] = sd.wcPose.w[k] = 0.f;
                    } else {
                        bool usedFit = false;
                        if (!poseOne(O, sd.wcPose, usedFit)) return false;
                        ++(usedFit ? sd.wcFitFrames : sd.wcCoreFrames);
                        if (follow && !usedFit) ++sd.wcFitRejected;
                    }
                    sd.wcPoseFrame = g_frame;
                }
                if (sd.pwc) {
                    float lag = 0.f, ang = 0.f, push = 0.f;
                    bool  usedFit = false;
                    if (!coreOk) stopOne(sd.pwc, sd.pwcVsetOk);
                    else if (!weldOne(sd.pwc, zero3, sd.pwcVset, sd.pwcVsetOk, lag, ang, push, usedFit)) return false;
                }
                for (int i = 0; i < kAllBodies; ++i) if (sd.present[i])
                    if (okA[i]) {
                        SetVelocity(HkOf(sd.bodies[i]), nvA[i], nwA[i]);
                        if (pv) {
                            float r2 = 0.f;
                            for (int k = 0; k < 3; ++k) {
                                const float x = nvA[i][k] - vAnc[k];
                                r2 += x * x;
                            }
                            if (std::isfinite(r2)) a_rig.shellVmax = (std::max)(a_rig.shellVmax, std::sqrt(r2));
                        }
                    }
                KeyframeTo(HkOf(sd.anchor), NP, Nq, inv);

                if (sd.cl) ClassicDriveTail(a_rig, sd, static_cast<int>(&sd - a_rig.sides.data()), softAny, P, V, XC, okA, AR, AP, vAnc, jmS);
            }

            if (pv) {
                {
                    const auto tc = std::chrono::steady_clock::now();
                    UpdateCopies(a_rig, a_actor, a_dt, inv);
                    const double cu = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - tc).count();
                    a_rig.copyUsSum += cu;
                    a_rig.copyUsMax = (std::max)(a_rig.copyUsMax, cu);
                    ++a_rig.copyUsN;
                }

                if (a_rig.one && a_rig.oneCensusDue) {
                    a_rig.oneCensusDue = false;
                    a_rig.oneCensusNow = true;
                }
                DriveTestRig(a_rig, inv);

                const int base = ::PhysSteps::FrameMode() == 2 ? ::PhysSteps::Private(a_dt)
                                                               : std::clamp(static_cast<int>(std::ceil(a_dt * (std::max)(1.f, tv.sbPrivStepHz) - 1e-3f)), 1,
                                                                            (std::max)(1, static_cast<int>(tv.sbPrivMaxSteps + 0.5f)));

                int         steps   = base;
                const int   fastMax = static_cast<int>(tv.sbPrivMaxStepsFast + 0.5f);
                const float vFast   = (std::max)(a_rig.copyVmax, a_rig.shellVmax);
                if (fastMax > 0 && std::isfinite(vFast)) {
                    const float want = std::ceil(vFast * a_dt / kCopySubstepM - 1e-3f);
                    const int   sp   = want > 64.f ? 64 : static_cast<int>((std::max)(0.f, want));
                    steps = std::clamp((std::max)(base, sp), 1, (std::max)(base, fastMax));
                    if (steps > base) ++a_rig.stepsRaised;

                    if (a_rig.one && steps > base) ++(a_rig.copyVmax >= a_rig.shellVmax ? a_rig.oneRaisedCopy : a_rig.oneRaisedShell);
                    a_rig.vFastMax = (std::max)(a_rig.vFastMax, vFast);
                }
                a_rig.stepsSum += steps;
                ++a_rig.stepsN;
                a_rig.stepsMax = (std::max)(a_rig.stepsMax, steps);

                ::PhysSteps::NotePrivate(steps);
                if (a_rig.pcw) RigWorld::BreastStepWanted(a_rig.actorId, a_rig.priv, a_dt, steps);
                else PrivateWorld::Schedule(a_rig.priv, a_dt, steps);
                a_rig.scheduled = true;
            }
            a_rig.driveUsSum += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            ++a_rig.driveN;
            return true;
        }

        void SweepLine(const Rig& a_rig, const Side& a_sd) {
            const auto& e = a_sd.swPend;
            auto fin = [](float a_v) { return std::isfinite(a_v) ? a_v : 0.f; };
            const float S  = a_sd.swS;
            const float vA = e.vN > 0 ? static_cast<float>(e.vSumU / e.vN) : 0.f;
            logger::info("HSB SWEEP {:08X} '{}' {}: {} fr, {} (palm {} fr, fingers {} fr, wand / head box {} fr) | ball max {:.2f} u{} | cut stood {} fr ({} shells / "
                         "{:.0f} %), faded by the ball {} fr, fully {} (sbSoftCarry {:.2f}) | release: letting go {} / home {} fr (her size x{:.3f}, sbSlipSize {:.2f}) | "
                         "duck shells max {:.2f} u | volume min {} | dent max {:.2f} u | nipple lowest {} (rest +{:.2f}), tip vs her outward normal max {:.0f} deg, "
                         "behind {} fr, set back {}, turned back {} (sbNipFlipGuard {:.2f}) | hold h {:.3f} (sbHoldSize {:.2f})",
                         a_rig.actorId, a_rig.actorName, a_sd.def ? a_sd.def->side : '?', e.fr,
                         e.vN > 0 ? fmt::format("his hand max {:.0f} / avg {:.0f} u/s vs her", fin(e.vMaxU), fin(vA)) : std::string("his hand's speed not read"),
                         e.palmFr, e.fingerFr, e.otherFr, fin(e.coreMaxU),
                         std::isfinite(S) && S >= 0.5f ? fmt::format(" ({:.2f} S, her depth S {:.2f} u)", fin(e.coreMaxU) / S, S) : std::string(),
                         e.cutFr, e.cutN, fin(e.cutPct), e.fadeFr, e.fullFr, ObjectHold::SbSoftCarry(), e.letFr, e.homeFr, SlipSizeF(S), ObjectHold::SbSlipSize(),
                         fin(e.duckMaxU), e.detN > 0 ? fmt::format("{:.2f}", fin(e.detMin)) : std::string("- (no fit)"), fin(e.dentMaxU),
                         e.nipHN > 0 ? fmt::format("{:+.2f} u", fin(e.nipHMinU)) : std::string("not measured"), a_sd.nipH0U, fin(e.coneMaxDeg),
                         e.nipBehind, e.flips, e.turns, ObjectHold::SbNipFlipGuard(), a_sd.holdH, ObjectHold::SbHoldSize());

            if (e.capFr > 0)
                logger::info("HSB ROLL CAP {:08X} '{}' {}: the slip cap held the roll {} of {} fr of this contact - every body pulled in at most {:.2f} u (sbRollCapSlipS "
                             "{:.2f} x her depth S {:.2f} u, the size slip on: sbSlipSize {:.2f}); sbRollCapS {:.2f} alone would have let it reach {:.2f} u | volume "
                             "min {} | dent max {:.2f} u",
                             a_rig.actorId, a_rig.actorName, a_sd.def ? a_sd.def->side : '?', e.capFr, e.fr, fin(e.capU), ObjectHold::SbRollCapSlipS(), fin(S),
                             ObjectHold::SbSlipSize(), ObjectHold::SbRollCapS(), fin(e.capWouldU),
                             e.detN > 0 ? fmt::format("{:.2f}", fin(e.detMin)) : std::string("- (no fit)"), fin(e.dentMaxU));
        }

        std::string StaleFitClause(const Rig& a_rig) {
            GrabDiag::StaleSkinView v;
            const bool have = GrabDiag::ReShapeStaleSkin(a_rig.actorId, v);
            std::string now = !have ? std::string("no disk state for her")
                              : v.off ? std::string("her disk read is OFF / NO")
                              : v.stale ? fmt::format("her live skin STALE now (DISKREAD miss {:.2f} u at {})", v.miss, v.lm)
                                        : fmt::format("her live skin not stale (her CHECK agreed {} time(s))", v.agrees);
            if (have && v.clothedKey) now += ", OBody's OClothe registered at her last disk read";
            if (a_rig.staleFit) {
                std::string sides;
                for (int s = 0; s < 2 && s < static_cast<int>(a_rig.sides.size()); ++s)
                    sides += fmt::format("{}{} disk {:.2f} / live {:.2f}", s ? ", " : "", a_rig.sides[s].def ? a_rig.sides[s].def->side : '?', a_rig.staleDiskS[s],
                                         a_rig.staleLiveS[s]);
                return fmt::format(" | FIT: her NAKED DISK RECORD (S as built: {}; at the build: DISKREAD miss {:.2f} u at {}) | now: {} | sbStaleSkinDisk {}", sides,
                                   a_rig.staleMiss, a_rig.staleLm, now, ObjectHold::SbStaleSkinDisk());
            }
            return fmt::format(" | FIT: {} | now: {} | sbStaleSkinDisk {}", a_rig.refitVert[0] >= 0 || a_rig.refitVert[1] >= 0 ? "her LIVE skin" : "not her live skin "
                               "(the default body / her last good measurement)", now, ObjectHold::SbStaleSkinDisk());
        }
        void Stats(Rig& a_rig) {
            const int s = a_rig.slot;
            std::string own;
            std::uint32_t ownUpper = 0;
            for (int p = 0; p < 32; ++p) {
                const auto c = g_pairOwn[s][p].exchange(0, std::memory_order_relaxed);
                if (c) own += fmt::format(" part {} x{}", p, c);
                if ((a_rig.armUpper >> p) & 1u) ownUpper += c;
            }
            std::string sides;
            for (auto& sd : a_rig.sides) {
                sides += fmt::format(" | {}: nipple off its rest spot avg {:.2f}u max {:.2f}u, the BALL (core) off its rest spot max {:.2f}u, outer parts max {:.2f}u; "
                                     "ring springs stretched max {}", sd.def->side,
                                     sd.devN ? sd.nipDevSum / sd.devN : 0.0, sd.nipDevMax, sd.coreDevMax, sd.strandDevMax,
                                     std::any_of(sd.extras.begin(), sd.extras.end(), [](const Side::Extra& x) { return x.type == 0; })
                                         ? std::string("(rigid joints)") : fmt::format("{:.2f}u", sd.netMax[0]));
                if (sd.fitFrames || sd.fitSkipped)
                    sides += fmt::format("; SHAPE MEMORY {} frames: whole-breast jiggle max {:.2f}u, dents max {:.2f}u, breast turned max {:.1f} deg, volume "
                                         "{:.2f}-{:.2f}x, rotation iterations max {}{}", sd.fitFrames, sd.jigMax, sd.dentMax, sd.fitAngMax,
                                         sd.fitFrames ? sd.detMin : 0.f, sd.detMax, sd.itMax,
                                         sd.fitSkipped ? fmt::format(" ({} frames SKIPPED: a body could not be read or the fit failed)", sd.fitSkipped) : std::string());
                sd.jigMax = sd.dentMax = sd.fitAngMax = sd.detMax = 0.f; sd.detMin = 9.f; sd.itMax = sd.fitFrames = sd.fitSkipped = 0;
                if (sd.holdCapU > 0.f)
                    sides += fmt::format("; the BALL carry capped {} frame(s), core off max {:.2f} u vs cap {:.2f} u (sbCoreHoldS {:.2f} x her depth {:.2f} u; hold h {:.3f})",
                                         sd.holdCapFrames, sd.holdOffMax, sd.holdCapU, ObjectHold::SbCoreHoldS(), sd.holdS, sd.holdH);
                sd.holdCapFrames = 0;
                sd.holdOffMax    = 0.f;

                sides += a_rig.priv ? fmt::format("; FREE MOTION (no hand part of his touching a shell - within sbFitTouchU {:.2f} u): {} fr, the nipple off its "
                                                  "rest spot max {:.2f} u, the BALL max {:.2f} u", ObjectHold::SbFitTouchU(), sd.freeFr, sd.freeNipMax,
                                                  sd.freeCoreMax)
                                    : std::string("; FREE MOTION: not her PCW (no hand copies) - not measured");
                sd.freeFr     = 0;
                sd.freeNipMax = sd.freeCoreMax = 0.f;
                if (sd.topoB) {
                    static constexpr const char* kRn[5] = { "base", "middle", "front", "nipple", "skirt" };
                    std::string rr;
                    for (int r = 0; r < 5; ++r) rr += fmt::format("{}{} {} fr dent {:.2f} u", r ? ", " : "", kRn[r], sd.layTouchFr[r], sd.layDentMax[r]);
                    sides += fmt::format("; LAYOUT B per ring: {} | the lower-outer D4-D6: touched {} fr, dent max {:.2f} u", rr, sd.layLowOutFr, sd.layLowOutDent);
                    for (int r = 0; r < 5; ++r) { sd.layTouchFr[r] = 0; sd.layDentMax[r] = 0.f; }
                    sd.layLowOutFr   = 0;
                    sd.layLowOutDent = 0.f;
                }
                {
                    const float chs3 = ObjectHold::SbCoreHoldS(), sS3k = ObjectHold::SbCoreSlipS(), sE3k = ObjectHold::SbCoreSlipEndS(), g3 = ObjectHold::SbRoll();
                    const float S3 = sd.holdS;

                    const float fS3 = SlipSizeF(S3);
                    const float sS3 = fS3 < 1.f ? sS3k * fS3 : sS3k, sE3 = fS3 < 1.f ? sE3k * fS3 : sE3k;
                    const float pS3 = fS3 < 1.f ? ObjectHold::SbRollPivotS() * fS3 : ObjectHold::SbRollPivotS(), cS3 = ObjectHold::SbRollCapS();
                    const float bS3 = fS3 < 1.f ? ObjectHold::SbRollBandS() * fS3 : ObjectHold::SbRollBandS();
                    if (fS3 < 1.f)
                        sides += fmt::format("; SIZE SLIP (sbSlipSize {:.2f}): her depth {:.2f} u -> the release's shares, the roll's pivot and band x{:.3f}",
                                             ObjectHold::SbSlipSize(), S3, fS3);
                    sides += fmt::format("; CORE PUSH (the core off its rest spot) side max {:.2f} u, up {:.2f} / down {:.2f} u, out {:.2f} / in {:.2f} u | near the "
                                         "core: palm (HIGGS hand) {} fr, finger boxes {} fr, wand / head box {} fr",
                                         sd.pushSideMax, sd.pushUpMax, sd.pushDownMax, sd.pushOutMax, sd.pushInMax, sd.nearPalm, sd.nearFinger, sd.nearOther);
                    const bool relKnobs = sS3 > 0.f && sE3 > 0.f;
                    const float Dr3 = (std::max)(sS3, chs3) * S3, Dz3 = sE3 * S3;
                    if (relKnobs && chs3 <= 0.f)
                        sides += fmt::format("; SLIP-RELEASE INERT (sbCoreSlipS {:.2f}, sbCoreSlipEndS {:.2f} - but sbCoreHoldS 0: no core cap to let go from)", sS3k, sE3k);
                    else if (relKnobs && !(Dz3 > Dr3))
                        sides += fmt::format("; SLIP-RELEASE INERT (sbCoreSlipEndS {:.2f} is not above max(sbCoreSlipS {:.2f}, sbCoreHoldS {:.2f}))", sE3k, sS3k, chs3);
                    else if (relKnobs)
                        sides += fmt::format("; SLIP-RELEASE (sbCoreSlipS {:.2f}, sbCoreSlipEndS {:.2f}: the breast holds at the cap {:.2f} u, lets go from {:.2f} u, is "
                                             "home at {:.2f} u of core travel; latch to {:.2f} u): letting go {} frame(s), released {} frame(s){}, the rest shape's biggest "
                                             "per-frame step {:.2f} u", sS3k, sE3k, chs3 * S3, Dr3, Dz3, chs3 * S3 / 3.f, sd.slipBandFrames, sd.slipHomeFrames,
                                             sd.slipLatched ? " (STILL released now)" : "", sd.slipStepMax);
                    if (g3 > 0.f && chs3 <= 0.f)
                        sides += fmt::format("; ROLL FORBIDDEN (sbRoll {:.2f} but sbCoreHoldS 0 - no roll without the core hold, his rule): inert", g3);
                    else if (g3 > 0.f || (relKnobs && chs3 > 0.f && Dz3 > Dr3))
                        sides += fmt::format("; ROLL{} (sbRoll {:.2f}, pivot {:.2f} u, cap {:.2f} u, band +-{:.2f} u{}): his hand in front {} frame(s), slip share max {:.2f}, "
                                             "duck max core {:.2f} u / shells {:.2f} u{}",
                                             g3 > 0.f ? "" : " (the release's slip only)", g3, pS3 * S3, cS3 * S3, bS3 * S3,
                                             pS3 > 0.f && cS3 > 0.f && bS3 > 0.f ? "" : " - a 0 among pivot / cap / band: NO duck", sd.rollGateFrames,
                                             sd.rollShareMax, sd.rollDuckCoreMax, sd.rollDuckShellMax,
                                             a_rig.priv ? "" : " - NOT her PCW: no hand copies, the gate stays shut");
                    {

                        const float cSl = ObjectHold::SbRollCapSlipS();
                        if (cSl > 0.f && cS3 > 0.f && cSl < cS3 && ObjectHold::SbSlipSize() > 0.f && (g3 > 0.f || (relKnobs && chs3 > 0.f && Dz3 > Dr3)))
                            sides += sd.rollCapSlipFr > 0
                                         ? fmt::format("; ROLL CAP WHILE SLIP (sbRollCapSlipS {:.2f} x her depth = {:.2f} u, sbRollCapS alone {:.2f} u): HELD the duck {} "
                                                       "frame(s), it would have reached {:.2f} u", cSl, cSl * S3, cS3 * S3, sd.rollCapSlipFr, sd.rollCapSlipWouldMax)
                                         : fmt::format("; ROLL CAP WHILE SLIP (sbRollCapSlipS {:.2f} x her depth = {:.2f} u, sbRollCapS alone {:.2f} u): never reached",
                                                       cSl, cSl * S3, cS3 * S3);
                    }
                    sd.rollCapSlipFr       = 0;
                    sd.rollCapSlipWouldMax = 0.f;
                    sd.pushSideMax = sd.pushUpMax = sd.pushDownMax = sd.pushOutMax = sd.pushInMax = 0.f;
                    sd.nearPalm = sd.nearFinger = sd.nearOther = 0;
                    sd.slipBandFrames = sd.slipHomeFrames = 0;
                    sd.slipStepMax = 0.f;
                    sd.rollGateFrames = 0;
                    sd.rollDuckCoreMax = sd.rollDuckShellMax = sd.rollShareMax = 0.f;
                }
                {

                    const float su6 = ObjectHold::SbSoftUnder();
                    if (su6 > 0.f)
                        sides += fmt::format("; SOFT LOCAL (sbSoftUnder {:.2f}, within {:.2f} u): soft shells out of the fit {} frame(s), at most {} at once, mass cut "
                                             "max {:.0f} %{}{}", su6, ObjectHold::SbFitTouchU(), sd.softFrames, sd.softMaxN, sd.softCutMax,
                                             sd.softGuardFrames ? fmt::format(", the half-mass guard {} frame(s)", sd.softGuardFrames) : std::string(),
                                             sd.softSolveFail ? fmt::format(", {} frame(s) kept the whole fit (weights unusable)", sd.softSolveFail) : std::string());
                    if (su6 > 0.f)
                        sides += fmt::format("; carried by the ball (sbSoftCarry {:.2f}): the cut faded {} fr, fully {}", ObjectHold::SbSoftCarry(),
                                             sd.softCarryFr, sd.softCarryFullFr);
                    sd.softCarryFr = sd.softCarryFullFr = 0;
                    if (sd.locSoftFrames || sd.locTfFrames)
                        sides += fmt::format("; PUSH LOCALITY soft: touched max {:.2f} u / untouched max {:.2f} u ({} fr) | top-front: {:.2f} / {:.2f} u ({} fr)",
                                             sd.locSoftT, sd.locSoftU, sd.locSoftFrames, sd.locTfT, sd.locTfU, sd.locTfFrames);
                    sd.softFrames = sd.softMaxN = sd.softGuardFrames = sd.softSolveFail = 0;
                    sd.softCutMax = 0.f;
                    sd.locSoftFrames = sd.locTfFrames = 0;
                    sd.locSoftT = sd.locSoftU = sd.locTfT = sd.locTfU = 0.f;
                }
                {
                    if (sd.nipOk)
                        sides += fmt::format("; NIPPLE vs its tip ring (rest +{:.2f} u, ring r {:.2f} u): behind it {} frame(s) ({} with his hand clear){}; its tip "
                                             "(ring centre -> nipple) vs the breast's outward normal max {:.0f} deg, its body's own axis max {:.0f} deg ({} frame(s) past "
                                             "90 = into the breast); set back {}, turned back {} (sbNipFlipGuard {:.2f})",
                                             sd.nipH0U, sd.nipRtU, sd.nipBehindFr, sd.nipBehindClearFr,
                                             sd.nipHN ? fmt::format(", lowest h {:+.2f} u", sd.nipHMinU) : std::string(", not measured"),
                                             sd.nipConeMaxDeg, sd.nipAxMaxDeg, sd.nipAxInFr, sd.nipFlipN, sd.nipTurnN, ObjectHold::SbNipFlipGuard());
                    else
                        sides += fmt::format("; NIPPLE vs its tip ring: not measured ({})", sd.nipWhy.empty() ? std::string("unread") : sd.nipWhy);
                    sd.nipBehindFr = sd.nipBehindClearFr = sd.nipFlipN = sd.nipHN = sd.nipAxInFr = sd.nipTurnN = 0;
                    sd.nipHMinU = sd.nipConeMaxDeg = sd.nipAxMaxDeg = 0.f;
                }
                if (std::any_of(sd.extras.begin(), sd.extras.end(), [](const Side::Extra& x) { return x.type >= 5 && x.joint; }))
                    sides += fmt::format("; skin links off their length max {:.3f}u", sd.linkMax);
                sd.linkMax = 0.f;
                if (sd.chain || sd.chainAlso) {
                    const auto& ctv = Tuning::Get();
                    const char* also = sd.chainAlso ? " ALSO driven next to the lattice (sbChainAlso)" : "";
                    if (ctv.sbChainTilt > 0.f || ctv.sbChainSpread > 0.f)
                        sides += fmt::format("; 3-BONE CHAIN{} (sbChainTilt {:.2f}, sbChainSpread {:.2f}): a ring tilted max {:.1f} deg off the whole breast, "
                                             "ring size {:.2f}-{:.2f}x of rest", also, ctv.sbChainTilt, ctv.sbChainSpread, sd.chainTiltMax, sd.chainSpreadMin,
                                             sd.chainSpreadMax);
                    else
                        sides += fmt::format("; 3-BONE CHAIN{} (sbChainTilt 0, sbChainSpread 0: each bone rides its ring's mean only)", also);
                    sd.chainTiltMax = 0.f; sd.chainSpreadMin = sd.chainSpreadMax = 1.f;
                }
                if (sd.wc)
                    sides += fmt::format("; WORLD COLLIDER (follower, rigs only): off its target max {:.2f}u / {:.1f} deg, a rig shoved it max {:.1f}u/s, "
                                         "pushed the breast: never (followed the fitted breast {} frame(s), the core {} frame(s) - no fit that frame, "
                                         "or a fit not trusted: {} frame(s) - not a number / more than {:.0f}u from the core)",
                                         sd.wcLagMax, sd.wcAngMax, sd.wcPushMax, sd.wcFitFrames, sd.wcCoreFrames, sd.wcFitRejected, kWcFitTrustU);
                else if (sd.wcTpl)
                    sides += fmt::format("; WORLD COLLIDER (a PCW template, rigs only - no game-world body): posed on the fitted breast {} frame(s), on the core {} "
                                         "frame(s) (no fit that frame, or a fit not trusted: {} frame(s) - not a number / more than {:.0f}u from the core); "
                                         "pushed the breast: never", sd.wcFitFrames, sd.wcCoreFrames, sd.wcFitRejected, kWcFitTrustU);
                sd.wcLagMax = sd.wcPushMax = sd.wcAngMax = 0.f;
                sd.wcFitFrames = sd.wcCoreFrames = sd.wcFitRejected = 0;
                sd.nipDevMax = sd.strandDevMax = sd.coreDevMax = 0.f; sd.nipDevSum = 0.0; sd.devN = 0;
                sd.netMax[0] = sd.netMax[1] = sd.netMax[2] = 0.f;
            }
            if (g_slotWorld[s].load(std::memory_order_relaxed) && TplWcAll(a_rig))
                sides += " | WORLD COLLIDER: no game-world body (wcBreastPcw 1) - her PCW's breast pairs: RIGWORLD STATS";
            else if (g_slotWorld[s].load(std::memory_order_relaxed))
                sides += fmt::format(" | WORLD COLLIDER new contact pairs: hair {} cloth {} chains {}",
                                     g_pairWc[s][0].exchange(0), g_pairWc[s][1].exchange(0), g_pairWc[s][2].exchange(0));
            if (a_rig.priv) {
                int nH = 0, nW = 0, nO = 0, nB = 0, nA = 0, nU = 0, nN = 0, nP = 0, nPN = 0;
                std::unordered_set<RE::FormID> npcOwners;
                for (const auto& c : a_rig.copies) {
                    const std::string_view w = c.what;
                    if (c.parked) { ++nP; nPN += w == "NPC arm" || w == "held NPC limb"; continue; }
                    nH += w == "HIGGS hand"; nW += w == "HIGGS weapon"; nO += w == "held object"; nB += w == "PPB box"; nA += w == "her arm";
                    nU += w == "her upper arm";
                    if (w == "NPC arm" || w == "held NPC limb") { ++nN; npcOwners.insert(c.owner); }
                }
                const auto& stv = Tuning::Get();

                const std::string npc =
                    stv.sbShellOtherArms < 0.5f ? std::string("none (sbShellOtherArms 0)")
                                                : fmt::format("{} NPC arm bodies of {} NPC(s) ({} parked) | last frame: {} NPC(s) in range offered (gate sbOtherArmsGate "
                                                              "{:g}: refused generic {} / combat {}{}){}",
                                                              nN, npcOwners.size(), nPN, a_rig.npcOffered, stv.sbOtherArmsGate, a_rig.npcRefGeneric,
                                                              a_rig.npcRefCombat,
                                                              a_rig.npcGateOn ? (a_rig.npcSelfOk ? "; she passes it" : "; SHE does not pass it (generic or in combat)")
                                                                              : "",
                                                              g_nearValid ? fmt::format(" - {} high actor(s), {} child(ren) skipped", g_highIds.size(), g_nearChildren)
                                                                          : std::string(" - the gather did not run this frame"));
                sides += fmt::format(" | PRIVATE WORLD: step avg {:.0f} us max {:.0f} us over {} frame(s) (on PPB's workers; the last frame waited {:.0f} us "
                                     "for them), refused steps {} (her world, session) | copies now: {} HIGGS hand(s), {} HIGGS weapon(s), {} held object(s), {} "
                                     "PPB box(es), {} of her arm bodies, {} of her upper arm bodies + {} PARKED (out of range / unseen: inert) ({} made, {} parked, "
                                     "{} unparked, {} parked dropped at a re-base, {} parked NPC copies dropped (NPC unloaded), {} jumps) | OTHER NPCs' ARMS: {} | "
                                     "UpdateCopies avg {:.0f} us max {:.0f} us | origin re-based {}x | workers ran on: {}",
                                     a_rig.privN ? a_rig.privUsSum / a_rig.privN : 0.0, a_rig.privUsMax, a_rig.privN, g_frameJoinUs,
                                     PrivateWorld::RefusedStepsOf(a_rig.priv), nH, nW, nO, nB, nA, nU, nP, a_rig.copyBuilds, a_rig.copyParks, a_rig.copyUnparks,
                                     a_rig.copyDropped, a_rig.copyGone, a_rig.copyJumps, npc,
                                     a_rig.copyUsN ? a_rig.copyUsSum / a_rig.copyUsN : 0.0, a_rig.copyUsMax, a_rig.rebases, PrivateWorld::WorkerLps());

                if (a_rig.pcw)
                    sides += fmt::format(" | HER PCW (pcwOne {}): world {} is the rig world host's - its origin (her Spine2) was shifted {}x and "
                                         "carried {}x by the host since her build; her breast re-centres, books and destroys nothing",
                                         a_rig.one ? 2 : 1, a_rig.priv, a_rig.rebases, a_rig.pcwCarries);
                else if (!a_rig.pcwWhy.empty())
                    sides += fmt::format(" | NOT her PCW (pcwOne {} asked): a private world of her breast's own - {}",
                                         RigWorld::PcwLevel() == 2 ? 2 : 1, a_rig.pcwWhy);

                {
                    int kN = 0, dN = 0, kHeld = 0, kNpcKf = 0, gHeld = 0, gLongest = 0;
                    int hDeep = 0, hMoving = 0, hDeeper = 0, hFirst = 0;
                    std::string dyn;
                    for (const auto& c : a_rig.copies) {
                        if (c.gate) {
                            ++gHeld;
                            gLongest = (std::max)(gLongest, c.gateFrames);
                            switch (c.gateHold) {
                            case 'd': ++hDeep; break;
                            case 'm': ++hMoving; break;
                            case 'g': ++hDeeper; break;
                            default: ++hFirst; break;
                            }
                        }
                        if (c.parked) continue;
                        if (c.dyn) {
                            ++dN;
                            dyn += fmt::format("{}{} {:08X} {:.2f} kg (its source {}{}) off its source max {:.2f}u", dyn.empty() ? ": " : "; ", c.what, c.owner,
                                               c.massKg, c.srcKg > 0.f ? fmt::format("{:.2f} kg", c.srcKg) : fmt::format("unreadable -> {:g} kg", kCopyNominalKg),
                                               c.massClamped ? ", CLAMPED" : "", c.devMax / kSkyrimToHavok);
                        } else {
                            ++kN;
                            if (c.owner != 0) ++(stv.sbCopyDynamic >= 0.5f ? kHeld : kNpcKf);
                        }
                    }
                    std::string armed;
                    int armedN = 0;
                    for (int g = 0; g < kGateN; ++g)
                        if (a_rig.gateArmed[g]) {
                            armed += fmt::format("{}{} {}", armed.empty() ? " (" : " / ", kGateName[g], a_rig.gateArmed[g]);
                            armedN += a_rig.gateArmed[g];
                        }
                    if (!armed.empty()) armed += ")";
                    auto p99 = [](std::vector<float> a_v) {
                        if (a_v.empty()) return 0.f;
                        const size_t i = static_cast<size_t>(std::ceil(0.99 * static_cast<double>(a_v.size()))) - 1;
                        std::nth_element(a_v.begin(), a_v.begin() + static_cast<std::ptrdiff_t>(i), a_v.end());
                        return a_v[i];
                    };
                    double jSum = 0.0;
                    float  jMax = 0.f;
                    for (const float x : a_rig.joinSamples) {
                        jSum += x;
                        jMax = (std::max)(jMax, x);
                    }

                    sides += fmt::format(
                        " | T3c COPIES (sbCopyDynamic {:g}, sbCopyGate {:g}): KEYFRAMED (player-driven) {}{} | DYNAMIC (NPC bodies, welded sbCopyWeld {:.2f}, speed "
                        "= the source's own + a correction <= {:.1f} m/s, <= {:.1f} m/s relative to her, the spin's correction <= that / its reach) {}{} | remade "
                        "for a new authority {} / new "
                        "mass settings {} | the weld: correction capped {} time(s) (speed) / {} (spin), not a number {} | jumps by a source moving too far in "
                        "one frame RELATIVE TO HER: NPC bodies {} (> {:g} u) / player-driven {} (> {:g} u) | GATE (non-colliding until clear of her shells by "
                        "{:.1f} u{}): armed {}{}, cleared {} ({} clear / {} shallow + still) after avg {:.1f} max {} frame(s), still held {} (longest {} "
                        "frame(s){}; no time limit) | HELD HER (the holding hand's HIGGS hand + finger boxes ignore her while it holds her, then the gate): "
                        "R {} frame(s), L {} frame(s) | SUBSTEPS avg {:.2f} max {} ({} frame(s) raised by the speed rule, fastest {:.2f} m/s, "
                        "sbPrivMaxStepsFast {:g}) | private step p99 {:.0f} us, join avg {:.1f} us p99 {:.0f} max {:.0f} us",
                        stv.sbCopyDynamic, stv.sbCopyGate, kN,
                        kHeld || kNpcKf ? fmt::format(" (of them {} NPC limb(s) held by a HIGGS hand, {} NPC bodies kept keyframed by sbCopyDynamic 0)", kHeld, kNpcKf)
                                        : std::string(),
                        stv.sbCopyWeld, (std::min)((std::max)(0.f, stv.sbCopyVelAdd), (std::max)(0.5f, stv.sbCopyVelMax)), (std::max)(0.5f, stv.sbCopyVelMax), dN, dyn,
                        a_rig.copyAuthChanges, a_rig.copyGenRemakes, a_rig.copyCapped, a_rig.copyCappedTurn, a_rig.copyNan, a_rig.jumpsNpc,
                        stv.sbCopyJumpU, a_rig.jumpsPlayer, stv.sbCopyJumpPlayerU, kCopyClearU,
                        stv.sbCopyGateSlowU > 0.f ? fmt::format(", or SHALLOW + STILL: <= {:g} u inside, not getting deeper, its source < {:g} u/s vs her",
                                                                stv.sbCopyGateShallowU, stv.sbCopyGateSlowU)
                                                  : std::string(", the shallow + still release OFF: sbCopyGateSlowU 0"),
                        armedN, armed, a_rig.gateCleared, a_rig.gateCleared - a_rig.gateClearedShallow, a_rig.gateClearedShallow,
                        a_rig.gateCleared ? a_rig.gateFramesSum / a_rig.gateCleared : 0.0, a_rig.gateFramesMax, gHeld, gLongest,
                        gHeld ? fmt::format("; held because: not clear / deeper than sbCopyGateShallowU {}, its source moving vs her {}, getting deeper {}, "
                                            "its first frame {}", hDeep, hMoving, hDeeper, hFirst)
                              : std::string(),
                        a_rig.heldHerFrames[0], a_rig.heldHerFrames[1], a_rig.stepsN ? a_rig.stepsSum / a_rig.stepsN : 0.0, a_rig.stepsMax,
                        a_rig.stepsRaised, a_rig.vFastMax, stv.sbPrivMaxStepsFast, p99(a_rig.privSamples),
                        a_rig.joinSamples.empty() ? 0.0 : jSum / static_cast<double>(a_rig.joinSamples.size()), p99(a_rig.joinSamples), jMax);
                    ClearT3cReceipts(a_rig);
                }
                if (a_rig.trHead)
                    sides += fmt::format(" | TEST RIG: hair deepest into her private World Colliders {:.2f} u, links off their rest length max {:.2f} u, "
                                         "hair x her private World Colliders {} new contact pair(s)",
                                         a_rig.trPenMax, a_rig.trStretchMax, g_pairTestRig[s].exchange(0, std::memory_order_relaxed));
                a_rig.privUsSum = a_rig.privUsMax = 0.0;
                a_rig.privN = a_rig.copyBuilds = a_rig.copyParks = a_rig.copyUnparks = a_rig.copyJumps = 0;
                a_rig.copyDropped = 0;
                a_rig.copyGone = 0;
                a_rig.copyUsSum = a_rig.copyUsMax = 0.0;
                a_rig.copyUsN = 0;
                a_rig.trPenMax = a_rig.trStretchMax = 0.f;
            }
            const int hm = g_halfMode.load(std::memory_order_relaxed);
            const char* contacts = a_rig.quarter ? "QUARTER (combat)" : (a_rig.lod == 1 || hm == 1 ? "HALF" : (hm == 2 ? "HALF vs her body" : "all 26"));

            const bool t2s = g_slotWorld[s].load(std::memory_order_relaxed);
            const char* actorsNm = a_rig.priv ? "other NPCs' arms x the shells" : (t2s ? "actors (the player's body + other actors' forearms / hands)" : "actors");
            logger::info("HSB STATS {:08X} '{}' LOD {} contacts {} chest {}{} | write avg {:.0f} us max {:.0f} us, spring avg {:.0f} us | bones moved by someone else: {} | "
                         "reseats {} | new contact pairs: world {} {} {} hands {} hair {} other-breast {} her upper arms x the shells {} her body:{}{}",
                         a_rig.actorId, a_rig.actorName, a_rig.lod == 0 ? "full" : (a_rig.lod == 1 ? "half" : "frozen"), contacts, ClothName(a_rig.cloth), sides,
                         a_rig.writeN ? a_rig.writeUsSum / a_rig.writeN : 0.0, a_rig.writeUsMax,
                         a_rig.driveN ? a_rig.driveUsSum / a_rig.driveN : 0.0, a_rig.overwritten, a_rig.reseats,
                         g_pairWorld[s].exchange(0), actorsNm, g_pairActors[s].exchange(0), g_pairHands[s].exchange(0), g_pairHair[s].exchange(0),
                         g_pairBreast[s].exchange(0), ownUpper, own.empty() ? " none" : own, StaleFitClause(a_rig));
            a_rig.writeUsSum = 0; a_rig.writeUsMax = 0; a_rig.writeN = 0; a_rig.driveUsSum = 0; a_rig.driveN = 0; a_rig.overwritten = 0;

            if (a_rig.one) CensusLine(a_rig, "her breast's own copies");
        }

        bool NameFromModel(const char* a_model, std::string& a_out) {
            static constexpr char kMeshDir[] = "ppb\\havokbreast\\";
            if (!ContainsNoCase(a_model, "havokbreast")) return false;
            std::string low = Lower(a_model);
            std::replace(low.begin(), low.end(), '/', '\\');
            const auto p = low.find(kMeshDir);
            if (p == std::string::npos) return false;
            std::string stem = std::string(a_model).substr(p + (sizeof(kMeshDir) - 1));
            if (const auto s = stem.find_last_of("\\/"); s != std::string::npos) stem = stem.substr(s + 1);
            if (Lower(stem).ends_with(".nif")) stem.resize(stem.size() - 4);
            static std::unordered_map<std::string, bool> exists;
            auto it = exists.find(stem);
            if (it == exists.end()) it = exists.emplace(stem, SoftbodyFileExists(stem)).first;
            if (!it->second) return false;
            a_out = stem;
            return true;
        }
        struct Found {
            RE::NiAVObject* clone{ nullptr };
            const void*     item{ nullptr };
            const void*     part{ nullptr };
            int             bipedIndex{ -1 };
            std::string     name;
        };
        bool FindItemOn(RE::Actor* a_actor, Found& a_out) {
            auto* b = a_actor->GetBiped(false).get();
            if (!b) return false;
            for (int i = 0; i < static_cast<int>(RE::BIPED_OBJECTS::kTotal); ++i) {
                const auto& o = b->objects[i];
                std::string name;
                bool hit = NameFromModel(o.part ? o.part->GetModel() : nullptr, name);
                if (!hit && o.item && !o.part) {

                    if (auto* armo = o.item->As<RE::TESObjectARMO>()) {
                        for (auto* aa : armo->armorAddons) {
                            if (!aa) continue;
                            for (auto& m : aa->bipedModels)
                                if (!hit) hit = NameFromModel(m.GetModel(), name);
                            if (hit) break;
                        }
                    }
                }
                if (!hit) continue;
                a_out.clone      = o.partClone.get();
                a_out.item       = o.item;
                a_out.part       = o.part;
                a_out.bipedIndex = i;
                a_out.name       = std::move(name);
                return true;
            }
            return false;
        }

        std::unordered_set<RE::FormID> g_excluded;
        bool g_excludeRead = false;
        void ReadExcludes() {
            if (g_excludeRead) return;
            g_excludeRead = true;
            std::ifstream f("Data/SKSE/Plugins/PPB/HavokBreast/Softbody_exclude.txt");
            if (!f) return;
            auto* dh = RE::TESDataHandler::GetSingleton();
            std::string line;
            int n = 0, bad = 0;
            while (std::getline(f, line)) {
                if (const auto h = line.find('#'); h != std::string::npos) line.resize(h);
                const auto bar = line.find('|');
                if (bar == std::string::npos) continue;
                std::string plugin = line.substr(0, bar), id = line.substr(bar + 1);
                while (!plugin.empty() && std::isspace(static_cast<unsigned char>(plugin.back()))) plugin.pop_back();
                while (!plugin.empty() && std::isspace(static_cast<unsigned char>(plugin.front()))) plugin.erase(plugin.begin());
                auto* form = dh ? dh->LookupForm(static_cast<RE::FormID>(std::strtoul(id.c_str(), nullptr, 16)), plugin) : nullptr;
                if (form) { g_excluded.insert(form->GetFormID()); ++n; }
                else ++bad;
            }
            logger::info("HSB: automatic mode exclude list - {} NPC(s){}", n, bad ? fmt::format(", {} line(s) not found in the load order", bad) : std::string{});
        }
        struct AutoSeen { const void* root3D{ nullptr }; bool breast{ false }; bool werewolfSaid{ false }; };
        std::unordered_map<RE::FormID, AutoSeen> g_autoSeen;

        bool HasBreastNodes(RE::NiAVObject* a_root) {
            static const RE::BSFixedString kN[2] = { "NPC L PreBreast", "NPC R PreBreast" };
            return a_root->GetObjectByName(kN[0]) && a_root->GetObjectByName(kN[1]);
        }
        bool AutoEligible(RE::Actor* a_actor, RE::NiAVObject* a_root, const float a_me[3], bool a_hasRig, const Tuning::Values& a_tv) {
            auto* npc = a_actor->GetActorBase();
            if (!npc || !npc->IsFemale()) return false;

            if (!PpbApi::IsExcludedActor(a_actor) && Restraint::Covers(a_actor) && GrabDiag::IsWerewolfActor(a_actor))
                if (auto& w = g_autoSeen[a_actor->GetFormID()]; !w.werewolfSaid) {
                    w.werewolfSaid = true;
                    if (a_tv.log >= 1.f)
                        logger::info("HSB {:08X} '{}': a werewolf: left out by design - no Havok breast for her", a_actor->GetFormID(),
                                     a_actor->GetName() ? a_actor->GetName() : "");
                }

            if (PpbApi::IsExcludedActor(a_actor) || !Restraint::Covers(a_actor) || GrabDiag::IsWerewolfActor(a_actor)) return false;
            ReadExcludes();
            if (!g_excluded.empty() && (g_excluded.count(a_actor->GetFormID()) || g_excluded.count(npc->GetFormID()))) return false;
            auto& seen = g_autoSeen[a_actor->GetFormID()];
            if (seen.root3D != a_root || !seen.breast) { seen.root3D = a_root; seen.breast = HasBreastNodes(a_root); }
            if (!seen.breast) return false;
            if (a_tv.lod < 0.5f) return true;

            const auto p = a_actor->GetPosition();
            const float d[3] = { p.x - a_me[0], p.y - a_me[1], p.z - a_me[2] };
            const float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            return dist <= (std::max)(a_tv.lodHalfU, a_tv.lodFullU) * PerfCut::FarK(a_hasRig);
        }

        Rig* FindRig(RE::FormID a_id) {
            for (auto& r : g_rigs) if (r->actorId == a_id) return r.get();
            return nullptr;
        }
        int AllocSlot() {
            for (int i = 0; i < kMaxSlots; ++i)
                if (!g_slotUsed[i]) { g_slotUsed[i] = true; return i; }
            return -1;
        }

        void CleanupMarks() {
            for (const auto& [actorId, spellId] : std::vector<std::pair<RE::FormID, RE::FormID>>(g_ourMarks.begin(), g_ourMarks.end())) {
                if (JobsPendingFor(actorId)) continue;
                auto* a = RE::TESForm::LookupByID<RE::Actor>(actorId);
                auto* s = RE::TESForm::LookupByID<RE::SpellItem>(spellId);
                if (!a || !s) { g_ourMarks.erase({ actorId, spellId }); continue; }
                if (!a->Get3D(false)) continue;
                logger::info("HSB MARK {:08X} '{}': an older PPB gave her GT Softbody's marker spell - taken back (PPB no longer switches GT's physics file)", actorId, a->GetName());
                QueueSpellBack(actorId, s);
            }
        }

        void BfwMeasure(Rig& a_rig, RE::Actor* a_actor, RE::NiAVObject* a_root, RE::NiAVObject* a_clone, bool a_refit, const char* a_why) {
            const auto t0 = std::chrono::steady_clock::now();
            Rig        tmp;
            tmp.actorId   = a_rig.actorId;
            tmp.actorName = a_rig.actorName;
            tmp.def       = a_rig.def;
            tmp.cloth     = a_rig.cloth;
            tmp.viaItem   = a_rig.viaItem;
            tmp.lastFail  = a_rig.lastFail;
            auto pend = std::make_shared<BfwPending>();
            Build(tmp, a_actor, a_root, a_clone, 1, pend.get());
            a_rig.bodyTestOk = tmp.bodyTestOk;
            if (!pend->job) {
                if (pend->noWorker) {
                    g_bfwBroken = true;
                    logger::error("HSB BFW: PPB's breast-fit worker thread could not be started - sbFitWorker is OFF for this session (the fit runs on the main thread, "
                                  "as before)");
                    if (a_refit && a_rig.built) Teardown(a_rig, true, a_why, true);
                    Build(a_rig, a_actor, a_root, a_clone);
                    return;
                }
                a_rig.lastFail = tmp.lastFail;
                if (a_refit && a_rig.built) Teardown(a_rig, true, a_why, true);
                a_rig.bfwWanted = false;
                a_rig.bfwWorn   = false;
                return;
            }
            pend->wornOnly  = a_refit && a_rig.bfwWorn;
            pend->wornFrom  = a_rig.bfwWornFrom;
            pend->wornTo    = a_rig.bfwWornTo;
            a_rig.bfwWorn   = false;
            pend->refit     = a_refit;
            pend->why       = a_why ? a_why : "";
            pend->measureMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (TestSeq::Running()) {
                const auto& in = pend->job->in;
                logger::info("HSB BFW POST {:08X} '{}': her breast fit is on the WORKER ({}) - {} + {} skin point(s), the measure {:.2f} ms on the main thread, {} job(s) "
                             "queued{}", a_rig.actorId, a_rig.actorName, a_refit ? "a REFIT: her breast keeps running until it lands" : "first sight",
                             in.side[0].livePts.size(), in.side[1].livePts.size(), pend->measureMs, BfwQueueDepth(),
                             a_refit ? fmt::format(" | why: {}", pend->why) : std::string());
            }
            a_rig.bfw       = std::move(pend);
            a_rig.bfwWanted = false;
        }

        void BfwDropToToday(Rig& a_rig) {
            const bool        wanted = a_rig.bfwWanted || (a_rig.bfw && a_rig.bfw->refit);
            const std::string why    = a_rig.bfwWanted ? a_rig.bfwWhy : (a_rig.bfw ? a_rig.bfw->why : std::string());
            a_rig.bfw.reset();
            a_rig.bfwWanted = false;
            a_rig.bfwWhy.clear();
            if (wanted && a_rig.built) Teardown(a_rig, true, why.c_str(), true);
        }

        void BfwLandAll() {
            ++g_bfwFrame;
            for (std::size_t i = 0; i < g_rigs.size(); ++i) {
                Rig& r = *g_rigs[i];
                if (!r.bfw) continue;
                const int st = r.bfw->job ? r.bfw->job->state.load(std::memory_order_acquire) : 4;
                if (st < 2) continue;
                std::shared_ptr<BfwPending> p = std::move(r.bfw);
                const bool test = TestSeq::Running();
                auto drop = [&](const char* a_what) {
                    if (test)
                        logger::info("HSB BFW DROP {:08X} '{}': her fit from the worker is NOT applied - {}", r.actorId, r.actorName, a_what);
                };
                if (st == 3) {
                    if (!g_bfwBroken)
                        logger::error("HSB BFW {:08X} '{}': her breast fit FAILED on the worker (an exception) - sbFitWorker is OFF for this session; her breast "
                                      "is built on the main thread, as before", r.actorId, r.actorName);
                    g_bfwBroken = true;
                    if (p->refit) {
                        r.bfwWanted = true;
                        r.bfwWhy    = p->why;
                    }
                    continue;
                }
                if (st == 4 || p->epoch != g_bfwEpoch.load(std::memory_order_relaxed)) { drop("a game load / a release came first"); continue; }
                if (p->superseded) {
                    drop("superseded: her clothing / skin changed again after the measure - she is measured again");
                    if (r.built || p->refit) {
                        r.bfwWanted = true;
                        r.bfwWhy    = p->why;
                        r.bfwWorn   = p->wornOnly;
                    }
                    continue;
                }
                if (!BfwOn()) {
                    drop("sbFitWorker is 0 now");
                    if (p->refit) {
                        r.bfwWanted = true;
                        r.bfwWhy    = p->why;
                    }
                    continue;
                }
                auto* actor = RE::TESForm::LookupByID<RE::Actor>(r.actorId);
                auto* root  = actor ? actor->Get3D(false) : nullptr;
                if (!actor || !root || root != r.root3D || r.gaveUp) { drop("her 3D changed or she is gone (the scan takes it from here)"); continue; }
                RE::NiAVObject* clone = r.viaItem ? r.partClone.get() : nullptr;
                const auto      t0    = std::chrono::steady_clock::now();
                if (p->refit && r.built && p->wornOnly && WornRefitOn()) {
                    std::uint32_t diff = 0;
                    if (BreastFitJob::WornSame(true, p->wornOnly, p->refit, r.built, r.builtIn, p->inHash, &diff)) {
                        logger::info("HSB WORN SAME {:08X} '{}': her worn set changed ({} -> {} armour piece(s)) but her breast reads NOTHING new - her live skin, nipples, fit cache, "
                                     "the shape fitted, the bones resolved, her chest class, the fit keys and her World Collider rows are bit for bit the input her standing breast was "
                                     "built from: NOT rebuilt (sbWornRefit 1; 0 = B82: every clothing change rebuilds)", r.actorId, r.actorName, p->wornFrom, p->wornTo);
                        continue;
                    }
                    std::string dn;
                    for (int q = 0; q < BreastFitJob::kInParts; ++q)
                        if ((diff >> q) & 1u) dn += fmt::format("{}{}", dn.empty() ? "" : ", ", BreastFitJob::InPartName(q));
                    logger::info("HSB WORN CHANGED {:08X} '{}': her worn set changed ({} -> {} armour piece(s)) and her breast reads something new - {}: rebuilt (B82's refit)",
                                 r.actorId, r.actorName, p->wornFrom, p->wornTo,
                                 !r.builtIn.ok ? std::string("her standing breast was not built from a measured input (built on the main thread)") : dn.empty() ? std::string("?") : dn);
                }
                if (p->refit && r.built) Teardown(r, true, p->why.c_str(), true);
                const bool ok = Build(r, actor, root, clone, 2, p.get());
                if (ok && p->inHash.ok && p->job) {
                    r.builtIn = p->inHash;
                    const auto                     c = g_fitCache.find(r.actorId);
                    bool                           okc[2]{};
                    const BreastFitJob::Placement* pc[2]{};
                    for (int s = 0; s < 2; ++s) {
                        okc[s] = c != g_fitCache.end() && c->second.ok[s];
                        pc[s]  = c != g_fitCache.end() ? &c->second.side[s] : nullptr;
                    }
                    r.builtIn.part[BreastFitJob::kInCache] = BreastFitJob::HashCache(okc, pc, p->job->in.nSides);
                }
                if (test)
                    logger::info("HSB BFW LAND {:08X} '{}': her breast {} after {} frame(s) - the worker's fit {:.0f} us OFF the main thread; the land {:.2f} ms + the "
                                 "measure {:.2f} ms on it", r.actorId, r.actorName, ok ? (p->refit ? "SWAPPED in (her old one ran until now)" : "BUILT")
                                                                                     : "NOT built (HSB WAIT says why)",
                                 g_bfwFrame - p->postFrame, p->job->workerUs, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(),
                                 p->measureMs);
            }
        }

        void Scan() {
            auto* pl = RE::ProcessLists::GetSingleton();
            if (!pl) return;
            const auto& tv = Tuning::Get();
            const bool autoOn = tv.sbAuto >= 0.5f;
            const bool itemOn = tv.sbTestItem >= 0.5f;
            float me[3];
            HmdPos(me);

            struct Cand {
                RE::NiPointer<RE::Actor> actor;
                RE::NiAVObject* root{ nullptr };
                Found f;
                bool  viaItem{ false };
                float dist{ 0.f };
            };
            std::vector<Cand> cands;
            std::unordered_set<RE::FormID> seen;
            int nItem = 0, nAuto = 0;
            for (auto& h : pl->highActorHandles) {
                auto ap = h.get();
                auto* actor = ap.get();
                if (!actor || actor->IsPlayerRef() || actor->IsDisabled()) continue;
                auto* root = actor->Get3D(false);
                if (!root) continue;
                Cand c;
                c.viaItem = itemOn && !PpbApi::IsExcludedActor(actor) && FindItemOn(actor, c.f);
                const bool viaAuto = !c.viaItem && autoOn && AutoEligible(actor, root, me, FindRig(actor->GetFormID()) != nullptr, tv);
                if (!c.viaItem && !viaAuto) continue;
                seen.insert(actor->GetFormID());
                (c.viaItem ? nItem : nAuto)++;
                const auto p = actor->GetPosition();
                const float d[3] = { p.x - me[0], p.y - me[1], p.z - me[2] };
                c.dist  = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                c.actor = ap;
                c.root  = root;
                cands.push_back(std::move(c));
            }
            std::stable_sort(cands.begin(), cands.end(), [](const Cand& x, const Cand& y) { return x.dist < y.dist; });

            const int maxBuilds = tv.sbBuildsPerScan >= 0.5f ? static_cast<int>(tv.sbBuildsPerScan + 0.5f) : (1 << 30);
            int builds = 0, waiting = 0, bodyFailed = 0;
            for (auto& c : cands) {
                RE::Actor*      actor   = c.actor.get();
                RE::NiAVObject* root    = c.root;
                const bool      viaItem = c.viaItem;
                Found&          f       = c.f;
                Rig*            rig     = FindRig(actor->GetFormID());
                if (rig && (rig->viaItem != viaItem || rig->root3D != root ||
                            (viaItem && (rig->partClone.get() != f.clone || rig->itemForm != f.item || rig->partForm != f.part)))) {
                    Teardown(*rig, true, rig->viaItem != viaItem ? "the test item came or went" : "her 3D or the item was replaced");
                    FreeRig(*rig);
                    RetireRig(*rig);
                    std::erase_if(g_rigs, [&](auto& r) { return r.get() == rig; });
                    rig = nullptr;
                }
                if (!rig) {
                    const SoftbodyDef* def = FindSoftbody(viaItem ? f.name : std::string(kAutoName));
                    if (!def) continue;
                    auto nr = std::make_unique<Rig>();
                    nr->actorId    = actor->GetFormID();
                    nr->actorName  = actor->GetName() ? actor->GetName() : "";
                    nr->def        = def;
                    nr->viaItem    = viaItem;
                    nr->partClone.reset(viaItem ? f.clone : nullptr);
                    nr->itemForm   = viaItem ? f.item : nullptr;
                    nr->partForm   = viaItem ? f.part : nullptr;
                    nr->root3D     = root;
                    nr->rootHold.reset(root);
                    nr->bipedIndex = viaItem ? f.bipedIndex : -1;
                    nr->slot       = AllocSlot();
                    if (nr->slot < 0) {

                        Rig* victim = nullptr;
                        float vd = -1.f;
                        for (auto& r : g_rigs) {
                            if (r->built || (!r->gaveUp && r->lastFail.empty())) continue;
                            float rd = 1e30f;
                            if (auto* ra = RE::TESForm::LookupByID<RE::Actor>(r->actorId)) {
                                const auto rp = ra->GetPosition();
                                const float dd[3] = { rp.x - me[0], rp.y - me[1], rp.z - me[2] };
                                rd = std::sqrt(dd[0] * dd[0] + dd[1] * dd[1] + dd[2] * dd[2]);
                            }
                            if (rd > vd) { vd = rd; victim = r.get(); }
                        }
                        if (victim) {
                            logger::info("HSB {:08X} '{}': her breasts could not be built ({}) - her slot goes to {:08X} '{}'", victim->actorId,
                                         victim->actorName, victim->gaveUp ? std::string("gave up") : victim->lastFail, nr->actorId, nr->actorName);
                            Teardown(*victim, true, "her slot went to a woman whose breasts can be built");
                            FreeRig(*victim);
                            RetireRig(*victim);
                            std::erase_if(g_rigs, [&](auto& r) { return r.get() == victim; });
                            nr->slot = AllocSlot();
                        }
                    }
                    if (nr->slot < 0) {
                        static bool once = false;
                        if (!once) { once = true; logger::warn("HSB: {} Havok breast rigs already built - no free slot for {:08X} (and any further NPC)", kMaxSlots, nr->actorId); }
                        continue;
                    }
                    if (viaItem)
                        logger::info("HSB FOUND {:08X} '{}' wears the softbody item '{}' (biped slot {}){}", nr->actorId, nr->actorName, def->name, f.bipedIndex,
                                     f.clone ? "" : " - the item has no worn 3D (empty mesh): tracked by its form");
                    else
                        logger::info("HSB FOUND {:08X} '{}' (AUTOMATIC: a woman on a PPB skeleton)",
                                     nr->actorId, nr->actorName);
                    rig = nr.get();
                    g_rigs.push_back(std::move(nr));
                }

                const int cloth = ClothClass(actor);
                if (cloth != rig->cloth) {
                    if (tv.log >= 1.f && rig->built)
                        logger::info("HSB {:08X} '{}': her chest is now {} (was {})", rig->actorId, rig->actorName, ClothName(cloth), ClothName(rig->cloth));
                    rig->cloth = cloth;
                    if (rig->built && ClothConeOf(tv, cloth) != ClothConeOf(tv, rig->clothBuilt))
                        RefitTeardown(*rig, "her clothing changed the swing limits", true);
                    else if (rig->built && rig->s1fAny) {
                        MassModel::BoxKeys bk;
                        bk.light    = ObjectHold::SbBoxLight();
                        bk.clothing = ObjectHold::SbBoxClothing();
                        if (MassModel::BoxClothFactor(cloth, bk) != MassModel::BoxClothFactor(rig->clothBuilt, bk))
                            RefitTeardown(*rig, "her clothing changed the S1F pectoral box", true);
                    } else if (rig->built && rig->clBoxAny) {
                        MassModel::BoxKeys bk;
                        bk.light    = ObjectHold::SbBoxLight();
                        bk.clothing = ObjectHold::SbBoxClothing();
                        if (MassModel::BoxClothFactor(cloth, bk) != MassModel::BoxClothFactor(rig->clothBuilt, bk))
                            RefitTeardown(*rig, "her clothing changed the Classic pectoral box", true);
                    }
                }

                if (OwnSkin::AllLevel() >= 1) {
                    int                 wn      = 0;
                    const std::uint64_t ws      = WornSig(actor, wn);
                    const bool          changed = rig->wornSig != 0 && ws != rig->wornSig;
                    const int           wasN    = rig->wornN;
                    rig->wornSig = ws;
                    rig->wornN   = wn;
                    if (changed && rig->built && !rig->bfwWanted) {
                        const bool wr = WornRefitOn() && BfwOn();
                        if (tv.log >= 1.f)
                            logger::info("HSB {:08X} '{}': her worn set changed ({} -> {} armour piece(s), her chest {}) - {}", rig->actorId, rig->actorName, wasN, wn, ClothName(cloth),
                                         wr ? "measured again: rebuilt only if her breast reads something new (sbWornRefit 1: HSB WORN SAME / CHANGED at the land)"
                                            : "re-resolved: rebuilt at once (B82: every clothing change)");
                        rig->bfwWornFrom = wasN;
                        rig->bfwWornTo   = wn;
                        RefitTeardown(*rig, "her worn set changed (B82: every clothing change re-resolves her outfit's bones)", true, true);
                    }
                    if (changed) {
                        PpbPelvis::NoteWornChanged(rig->actorId);
                        PpbLips::NoteWornChanged(rig->actorId);
                    }
                }
                if (rig->built && rig->builtGen != g_rebuildGen) RefitTeardown(*rig, g_rebuildWhy.c_str(), false);
                if (!BfwOn() && (rig->bfw || rig->bfwWanted)) BfwDropToToday(*rig);
                if (!rig->built) {
                    const bool hiddenCurrent = g_hidden && rig->hiddenFit && rig->hiddenGen == g_rebuildGen;
                    if (!rig->gaveUp && !hiddenCurrent) {
                        if (rig->bfw) ++waiting;
                        else if (builds < maxBuilds) {
                            if (BfwOn()) BfwMeasure(*rig, actor, root, viaItem ? f.clone : nullptr, false, nullptr);
                            else Build(*rig, actor, root, viaItem ? f.clone : nullptr);

                            if (rig->bodyTestOk) ++builds;
                            else ++bodyFailed;
                        }
                        else ++waiting;
                    }
                } else {
                    if (BfwOn() && rig->bfwWanted && !rig->bfw && builds < maxBuilds) {
                        BfwMeasure(*rig, actor, root, viaItem ? f.clone : nullptr, true, rig->bfwWhy.c_str());
                        ++builds;
                    }
                    if (rig->built) WatchRedrive(*rig, static_cast<int>((std::max)(1.f, tv.scanEveryFrames)));
                }
            }
            CleanupMarks();
            for (auto it = g_rigs.begin(); it != g_rigs.end();) {
                if (!seen.count((*it)->actorId)) {
                    Teardown(**it, true, (*it)->viaItem ? "she no longer wears it, or she left" : "she left (or moved too far away / sbAuto 0)");
                    FreeRig(**it);
                    RetireRig(**it);
                    it = g_rigs.erase(it);
                } else ++it;
            }
            int built = 0;
            for (auto& r : g_rigs) built += r->built ? 1 : 0;
            static int last[5] = { -1, -1, -1, -1, -1 };
            const int now[5] = { nItem, nAuto, built, waiting, bodyFailed };
            if (std::memcmp(last, now, sizeof(now)) != 0 && tv.log >= 1.f) {
                std::memcpy(last, now, sizeof(now));
                logger::info("HSB SCAN: {} NPC(s) wearing the test item{}, {} automatic{}, {} built{}{}", nItem, itemOn ? "" : " (sbTestItem 0)", nAuto,
                             autoOn ? "" : " (sbAuto 0)", built,
                             waiting ? fmt::format(", {} waiting for a build (sbBuildsPerScan {:g}, nearest first)", waiting, tv.sbBuildsPerScan) : std::string{},
                             bodyFailed ? fmt::format(", {} body test(s) failed (see HSB WAIT; no build turn spent)", bodyFailed) : std::string{});
            }
        }

        bool StillValid(Rig& a_rig, RE::Actor*& a_actor, const char*& a_why) {
            a_actor = RE::TESForm::LookupByID<RE::Actor>(a_rig.actorId);
            if (!a_actor) { a_why = "she is gone"; return false; }
            auto* root = a_actor->Get3D(false);
            if (root != a_rig.root3D) { a_why = "her 3D changed"; return false; }
            for (auto& sd : a_rig.sides) {
                if (!sd.node || !IsInside(sd.node.get(), root)) { a_why = "her breast node is no longer in her 3D"; return false; }
                if (sd.chain || sd.chainAlso)
                    for (const auto& nd : sd.chainNodes)
                        if (!nd || !IsInside(nd.get(), root)) { a_why = "her breast chain is no longer in her 3D"; return false; }
            }
            if (a_rig.viaItem) {
                auto* b = a_actor->GetBiped(false).get();
                if (!b || a_rig.bipedIndex < 0) { a_why = "no biped"; return false; }
                const auto& o = b->objects[a_rig.bipedIndex];
                if (o.partClone.get() != a_rig.partClone.get() || o.item != a_rig.itemForm || o.part != a_rig.partForm) { a_why = "the item was taken off"; return false; }
            }
            auto* cell = a_actor->GetParentCell();
            if (!cell || cell->GetbhkWorld() != a_rig.world.get()) { a_why = "she moved to another physics world"; return false; }
            if (a_rig.priv) {
                if (PrivateWorld::Faulted(a_rig.priv)) {

                    if (a_rig.pcw) {
                        a_why = "HER PCW was abandoned (its worker hung; left alone) - rebuilt in a private world of her breast's own";
                        return false;
                    }

                    g_privRefused[a_rig.actorId] = "her private world was abandoned - its worker did not come back from a step";
                    a_why = "her private world was abandoned (its worker hung; left alone) - rebuilt in the game's world";
                    return false;
                }
                for (auto& sd : a_rig.sides) {
                    void* hk = HkOf(sd.anchor);

                    if (!a_rig.out && (!hk || static_cast<void*>(static_cast<RE::hkpRigidBody*>(hk)->world) != a_rig.priv)) { a_why = "the bodies left her private world"; return false; }
                    if (sd.wc && !InWorld(sd.wc, a_rig.world.get())) { a_why = "her World Collider left the world"; return false; }
                }
            } else
                for (auto& sd : a_rig.sides)
                    if (!InWorld(sd.anchor, a_rig.world.get())) { a_why = "the bodies left the world"; return false; }
            if (std::abs(a_rig.sides[0].node->world.scale - a_rig.scale) > 0.01f * a_rig.scale) { a_why = "her scale changed"; return false; }
            return true;
        }
    }

    // ────────────────────────────────────────────────────────────────────────
    void NoteBodyChanged(RE::FormID a_actor) {
        std::lock_guard lk(g_bodyChangedMx);
        g_bodyChanged.insert(a_actor);
    }

    int ChestClassOf(RE::Actor* a_actor) {
        return a_actor ? ClothClass(a_actor) : 0;
    }

    void NoteSkinStale(RE::FormID a_actor, bool a_stale) {
        std::lock_guard lk(g_bodyChangedMx);
        g_skinStale[a_actor] = a_stale;
    }

    bool IsBreastChild(int a_child) {
        int role = 0, side = 0;
        return L3OfChild(a_child, role, side);
    }

    bool HasBreastRig(std::uint32_t a_refId) { return FindRig(a_refId) != nullptr; }
    bool RigWritesOwnSkin(std::uint32_t a_refId) {
        const Rig* r = FindRig(a_refId);
        return r && r->built && r->ownSkin;
    }

    bool HasBreastWorldCollider(std::uint32_t a_refId) {
        const Rig* r = FindRig(a_refId);
        return WcGuard(r) && (GameWcAll(*r) || TplWcAll(*r));
    }

    int BreastWorldColliderBodies(std::uint32_t a_refId, void* a_outHk[2]) {
        a_outHk[0] = a_outHk[1] = nullptr;
        const Rig* r = FindRig(a_refId);
        if (!WcGuard(r) || !GameWcAll(*r)) return 0;
        int n = 0;
        for (size_t s = 0; r && s < r->sides.size() && n < 2; ++s)
            if (void* hk = HkOf(r->sides[s].wc)) a_outHk[n++] = hk;
        return n;
    }

    int BreastWcSources(std::uint32_t a_refId, BreastWcSrc a_out[2]) {
        a_out[0] = a_out[1] = BreastWcSrc{};
        const Rig* r = FindRig(a_refId);
        if (!WcGuard(r)) return 0;
        int n = 0;
        if (GameWcAll(*r)) {
            for (size_t s = 0; s < r->sides.size() && n < 2; ++s)
                if (void* hk = HkOf(r->sides[s].wc)) a_out[n++].hk = hk;
            return n;
        }
        if (!TplWcAll(*r)) return 0;
        for (size_t s = 0; s < r->sides.size() && n < 2; ++s) {
            const auto& sd = r->sides[s];
            BreastWcSrc& o = a_out[n++];
            o.hk    = HkOf(sd.wcTpl);
            o.posed = true;
            o.pose  = sd.wcPose;
            o.stamp = sd.wcTplStamp;
            if (sd.wcPoseFrame != g_frame)
                for (int k = 0; k < 3; ++k) o.pose.v[k] = o.pose.w[k] = 0.f;
        }
        return n;
    }

    bool IsBreastWorldColliderWord(std::uint32_t a_word) { return IsWcWord(a_word); }

    int PcwLeave(std::uint32_t a_refId, void* a_hkpWorld, const char* a_why, bool a_keepHandOver) {
        if (!a_hkpWorld) return 0;
        int n = 0;
        for (auto& r : g_rigs) {
            if (!r->pcw || r->priv != a_hkpWorld) continue;
            if (r->actorId != a_refId)
                logger::warn("HSB PCW {:08X} '{}': her breast stands in world {}, which the host holds for {:08X} - taken out all the same",
                             r->actorId, r->actorName, a_hkpWorld, a_refId);

            Teardown(*r, true, a_why ? a_why : "her PCW ends", a_keepHandOver);
            ++n;
        }
        return n;
    }
    int PcwOriginShift(std::uint32_t a_refId, void* a_hkpWorld, const float a_dM[3]) {
        for (auto& r : g_rigs) {
            if (!r->pcw || r->priv != a_hkpWorld || r->actorId != a_refId) continue;

            if (!PrivateWorld::Faulted(r->priv)) PpbButt::NoteWorldShift(a_refId, a_hkpWorld, a_dM);
            if (!PrivateWorld::Faulted(r->priv)) PpbLips::NoteWorldShift(a_refId, a_hkpWorld, a_dM);
            if (!PrivateWorld::Faulted(r->priv)) PpbPelvis::NoteWorldShift(a_refId, a_hkpWorld, a_dM);
            const bool asleep = r->one && r->lod == 2;
            if (!PrivateWorld::Faulted(r->priv)) {
                if (r->out || asleep) DropParkedCopies(*r);
                else ShiftPrivate(*r, a_dM);
            }
            for (int k = 0; k < 3; ++k) r->org[k] += a_dM[k];
            ++r->rebases;
            return r->out ? 2 : (asleep ? 3 : 1);
        }
        return 0;
    }
    void PcwOriginCarry(std::uint32_t a_refId, void* a_hkpWorld, const float a_dM[3]) {
        for (auto& r : g_rigs) {
            if (!r->pcw || r->priv != a_hkpWorld || r->actorId != a_refId) continue;
            for (int k = 0; k < 3; ++k) r->org[k] += a_dM[k];
            r->copyRearm = kGateGap;
            ++r->pcwCarries;

            return;
        }
    }

    bool IsPcwBreastPair(std::uint32_t a_wordA, std::uint32_t a_wordB) {
        return IsFleshWord(a_wordA) || IsFleshWord(a_wordB) || IsTestHair(a_wordA) || IsTestHair(a_wordB);
    }

    namespace {
        bool IsOneOther(std::uint32_t a_w) {
            if (IsTestHair(a_w)) return true;
            if ((a_w & 0x7F) != kLayerNonCollidable) return false;
            const std::uint32_t g = a_w >> 16;
            return (g >= kGroupBase && g < kGroupBase + kMaxSlots * 64u) || (g >= kTrGroupBase && g < kTrGroupBase + kMaxSlots * 8u);
        }
    }
    int OnePairKind(std::uint32_t a_wordA, std::uint32_t a_wordB) {
        const bool ma = (a_wordA & kPcwOneMark) != 0, mb = (a_wordB & kPcwOneMark) != 0;
        const bool fa = !ma && IsFleshWord(a_wordA), fb = !mb && IsFleshWord(a_wordB);
        if (fa && fb) return 1;
        if ((fa && mb) || (fb && ma)) return 2;
        if (ma || mb || fa || fb || IsOneOther(a_wordA) || IsOneOther(a_wordB)) return 3;
        return 0;
    }

    int PcwBreastState(std::uint32_t a_refId, void* a_hkpWorld) {
        if (!a_hkpWorld) return 0;
        for (const auto& r : g_rigs)
            if (r->pcw && r->built && r->priv == a_hkpWorld && r->actorId == a_refId) return r->out ? 2 : 1;
        return 0;
    }

    int PcwBreastBodies(std::uint32_t a_refId, void* a_hkpWorld, void** a_outBhk, int* a_outSide, int* a_outIdx, int a_max) {
        if (!a_hkpWorld) return 0;
        for (const auto& r : g_rigs) {
            if (!r->pcw || !r->built || r->out || r->priv != a_hkpWorld || r->actorId != a_refId) continue;
            int n = 0;
            for (std::size_t s = 0; s < r->sides.size(); ++s)
                for (std::size_t i = 0; i < r->sides[s].bodies.size(); ++i) {
                    void* b = r->sides[s].bodies[i];
                    if (!b) continue;
                    if (n < a_max) {
                        if (a_outBhk) a_outBhk[n] = b;
                        if (a_outSide) a_outSide[n] = static_cast<int>(s);
                        if (a_outIdx) a_outIdx[n] = static_cast<int>(i);
                    }
                    ++n;
                }
            return n;
        }
        return 0;
    }

    std::uint64_t WornSigOf(RE::Actor* a_actor, int* a_n) {
        int                 n = 0;
        const std::uint64_t s = WornSig(a_actor, n);
        if (a_n) *a_n = n;
        return s;
    }
    bool ButtHomeOf(std::uint32_t a_refId, ButtHome& a_out) {
        for (const auto& r : g_rigs) {
            if (r->actorId != a_refId || !r->built || !r->pcw || !r->priv || PrivateWorld::Faulted(r->priv)) continue;
            a_out.world = r->priv;
            std::memcpy(a_out.org, r->org, sizeof(a_out.org));
            a_out.stepping = r->scheduled;
            return true;
        }
        return false;
    }

    bool HisHandNear(std::uint32_t a_refId, void* a_hkpWorld, const float a_pointM[3], float a_radiusM, float a_out[3]) {
        if (!a_hkpWorld || !a_pointM || !a_out || !(a_radiusM > 0.f) || !std::isfinite(a_radiusM)) return false;
        for (const auto& r : g_rigs) {
            if (r->actorId != a_refId || !r->built || !r->pcw || r->priv != a_hkpWorld || PrivateWorld::Faulted(r->priv)) continue;
            float best2 = a_radiusM * a_radiusM;
            bool  any   = false;
            for (const auto& c : r->copies) {
                if (c.owner != 0 || c.parked || !c.bhk || (c.applied & (1u << 14))) continue;
                const std::string_view wk = c.what ? c.what : "";
                if (wk != "HIGGS hand" && wk != "PPB box") continue;
                float Rc[9], Pc[3];
                if (!BodyTransform(HkOf(c.bhk), Rc, Pc)) continue;
                StandInNear(c, Rc, a_pointM, Pc);
                const float dv[3] = { Pc[0] - a_pointM[0], Pc[1] - a_pointM[1], Pc[2] - a_pointM[2] };
                const float d2    = dv[0] * dv[0] + dv[1] * dv[1] + dv[2] * dv[2];
                if (!std::isfinite(d2) || !(d2 < best2)) continue;
                best2 = d2;
                std::memcpy(a_out, Pc, sizeof Pc);
                any = true;
            }
            return any;
        }
        return false;
    }

    int HisHandCopies(std::uint32_t a_refId, void* a_hkpWorld, HandCopy* a_out, int a_max) {
        if (!a_hkpWorld || !a_out || a_max <= 0) return 0;
        for (const auto& r : g_rigs) {
            if (r->actorId != a_refId || !r->built || !r->pcw || r->priv != a_hkpWorld || PrivateWorld::Faulted(r->priv)) continue;
            int n = 0;
            for (const auto& c : r->copies) {
                if (n >= a_max) break;
                if (c.owner != 0 || c.parked || !c.bhk || c.hand < 0 || c.hand > 1) continue;
                const std::string_view wk = c.what ? c.what : "";
                const bool box = wk == "PPB box";
                if (!box && wk != "HIGGS hand") continue;
                a_out[n].bhk  = c.bhk;
                a_out[n].hand = c.hand;
                a_out[n].box  = box;
                ++n;
            }
            return n;
        }
        return 0;
    }
    void PcwCensus(int& a_inPcw, int& a_own, int& a_game) {
        a_inPcw = a_own = a_game = 0;
        for (const auto& r : g_rigs) {
            if (!r->built) continue;
            ++(r->pcw ? a_inPcw : (r->priv ? a_own : a_game));
        }
    }

    void PcwOneBreastRead(std::uint32_t a_refId, void* a_hkpWorld, PcwOneBreast& a_out, bool a_clear) {
        a_out = PcwOneBreast{};
        Rig* r = FindRig(a_refId);
        if (!r || !r->built) return;
        a_out.where = r->pcw ? (r->priv == a_hkpWorld ? (r->out ? 2 : 1) : 5) : (r->priv ? 3 : 4);
        if (a_out.where == 1)
            for (const auto& sd : r->sides) {
                for (void* b : sd.bodies) a_out.bodies += b ? 1 : 0;
                for (void* w : sd.joints) a_out.joints += w ? 1 : 0;
                for (const auto& x : sd.extras) a_out.joints += x.joint ? 1 : 0;
                a_out.anchors += sd.anchor ? 1 : 0;
            }
        for (const auto& c : r->copies) {
            if (!c.bhk) continue;
            ++a_out.copies;
            a_out.copiesInert += c.parked ? 1 : 0;
        }
        if (a_out.where != 1 && a_out.where != 2) return;
        if (r->out) a_out.outForFrames = g_frame - r->outFrame;
        a_out.outFrames   = r->outFramesWin;
        a_out.left        = r->outLeftWin;
        a_out.back        = r->outBackWin;
        a_out.leaveUsSum  = r->outLeaveUsSum;
        a_out.backUsSum   = r->outBackUsSum;
        a_out.wcOffMaxU   = r->outWcOffMaxWinU;
        a_out.raisedCopy  = r->oneRaisedCopy;
        a_out.raisedShell = r->oneRaisedShell;

        a_out.keptForced  = r->keptForced;
        a_out.keptHeavy   = r->keptHeavy;
        a_out.keptUnseen  = r->keptUnseen;
        a_out.keptDist    = r->keptDist;
        a_out.kept        = r->keptForced + r->keptHeavy + r->keptUnseen + r->keptDist;
        if (a_clear) {
            r->outFramesWin = r->outLeftWin = r->outBackWin = 0;
            r->outLeaveUsSum = r->outBackUsSum = 0.0;
            r->outWcOffMaxWinU = 0.f;
            r->oneRaisedCopy = r->oneRaisedShell = 0;
            r->keptForced = r->keptHeavy = r->keptUnseen = r->keptDist = 0;
        }
    }
    int PcwOwnWorldBreasts(std::uint32_t* a_outIds, int a_max) {
        int n = 0;
        for (const auto& r : g_rigs) {
            if (!r->built || !r->priv || r->pcw) continue;
            if (a_outIds && n < a_max) a_outIds[n] = r->actorId;
            ++n;
        }
        return n;
    }

    struct CopyHost {
        Rig  rig;
        bool saidSkip{ false };
        std::uint64_t leaked{ 0 };
    };
    namespace {

        struct HostLeak {
            CopyHost&           h;
            const std::uint64_t before;
            explicit HostLeak(CopyHost& a_h) : h(a_h), before(g_leaked) {}
            ~HostLeak() {
                h.leaked += g_leaked - before;
                g_leaked = before;
            }
            HostLeak(const HostLeak&) = delete;
            HostLeak& operator=(const HostLeak&) = delete;
        };

        void WdSettle(CopyHost& a_h) {
            Rig&     rig = a_h.rig;
            WdBatch* b   = rig.wdBatch;
            if (!b || !b->pending || b->dead) return;
            if (!rig.priv || PrivateWorld::Faulted(rig.priv)) {
                b->dead = true;
                return;
            }
            if (PrivateWorld::WorkersBusy() || PrivateWorld::JoinEpoch() <= b->epoch) return;
            std::uint64_t notRan = 0;
            for (const auto& o : b->outs) notRan += (o.flags & PpbCopyDrive::kOutRan) ? 0u : 1u;
            if (notRan) {
                WdRun(*b, true);
                g_wd.st.runHere += notRan;
            }
            if (b->handed) {
                ++g_wd.st.preSteps;
                g_wd.st.workerUs += b->workerUs;
                g_wd.st.workerUsMax = (std::max)(g_wd.st.workerUsMax, b->workerUs);
            }
            const std::size_t n = (std::min)(b->jobs.size(), b->outs.size());
            for (auto& c : rig.copies) {
                if (c.wdFrame != b->frame || c.wdJob < 0 || static_cast<std::size_t>(c.wdJob) >= n) continue;
                const PpbCopyDrive::Job& j = b->jobs[static_cast<std::size_t>(c.wdJob)];
                const PpbCopyDrive::Out& o = b->outs[static_cast<std::size_t>(c.wdJob)];
                c.wdJob = -1;
                if (!j.hk) continue;
                if (o.flags & PpbCopyDrive::kOutNan) {
                    if (!c.parked) {
                        c.parked = true;
                        ApplyCopyWord(rig, c);
                        ZeroVelocity(HkOf(c.bhk));
                        ++rig.copyParks;
                    }
                    ++g_wd.st.nanParks;
                    continue;
                }
                const bool offFar  = (o.flags & PpbCopyDrive::kOutOffFar) != 0;
                const bool srcJump = (j.flags & PpbCopyDrive::kSrcJump) != 0;
                if (offFar || srcJump) {
                    ++rig.copyJumps;
                    if (!offFar) ++((j.flags & PpbCopyDrive::kNpcBody) ? rig.jumpsNpc : rig.jumpsPlayer);
                }
                c.devMax = (std::max)(c.devMax, o.devM);
                if (srcJump) ++c.jumpTestN;
                else if (offFar) ++c.jumpFarN;
                if (j.flags & PpbCopyDrive::kOneFirst) {
                    c.oneOffM = o.oneOffM;
                    std::memcpy(c.onePc, o.onePc, sizeof(c.onePc));
                }
                if (j.flags & PpbCopyDrive::kOneStrip) {
                    c.onePlaced  = c.onePlaced || (o.flags & PpbCopyDrive::kOutPlaced) != 0;
                    c.oneGivenMS = o.givenMS;
                }
                if (o.flags & PpbCopyDrive::kOutRel) rig.copyVmax = (std::max)(rig.copyVmax, o.rel);
                ++g_wd.st.settled;
            }
            b->pending = false;
        }

        void WdDrop(CopyHost& a_h) {
            WdBatch* b = a_h.rig.wdBatch;
            if (!b || b->dead) return;
            if (!a_h.rig.priv || PrivateWorld::Faulted(a_h.rig.priv)) {
                b->dead = true;
                return;
            }
            b->pending = false;
        }
    }

    namespace {
        OwnFreeCounts g_ownFree;
        bool          g_ownFreeImage = false;
    }
    void SetOwnFreeImage(bool a_ok) { g_ownFreeImage = a_ok; }
    OwnFreeCounts ReadOwnFreeCounts() { return g_ownFree; }
    bool RetireOwnBody(void* a_bhk, void* a_hkpWorld) {
        RemoveBodyFromHkpWorld(a_bhk, a_hkpWorld);

        bool onGame = false;
        if (!g_shareBodies.empty())
            if (auto it = std::find(g_shareBodies.begin(), g_shareBodies.end(), a_bhk); it != g_shareBodies.end()) {
                onGame = true;
                g_shareBodies.erase(it);
            }
        if (!ObjectHold::RigWorldFreeOwnOn()) return false;
        if (onGame && !RigWorld::HeldShareDestroyOk()) {
            static bool s_said = false;
            if (!s_said) {
                s_said = true;
                logger::warn("HELD OWN SHAPE: a held thing's copy on the game's own shape is KEPT, not destroyed - Havok's count-lock mode does not read 1 now (the room's own rule; "
                             "said once, every such copy is kept)");
            }
            return false;
        }
        g_ownFree.on = true;
        const auto t0 = std::chrono::steady_clock::now();
        void* const       hk    = HkOf(a_bhk);
        const RE::hkpShape* shape = hk ? static_cast<const RE::hkpRigidBody*>(hk)->collidable.shape : nullptr;
        void* const       user  = IsLikelyPointer(shape) ? *reinterpret_cast<void* const*>(reinterpret_cast<const char*>(shape) + 0x10) : nullptr;
        RoomBodyDeath     d;
        bool              ok = false;
        if (!g_ownFreeImage) d.step = 9;
        else if (!PrivateWorld::ThreadHasHavokHeap()) d.step = 8;
        else ok = DestroyRoomBody(a_bhk, nullptr, const_cast<RE::hkpShape*>(shape), user, !onGame, d);
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        if (ok) {
            ++g_ownFree.freed;
            g_ownFree.us += us;
            g_ownFree.usMax = (std::max)(g_ownFree.usMax, us);
        } else {
            ++g_ownFree.kept;
            ++g_ownFree.keptStep[std::clamp(d.step, 0, 9)];
        }
        return ok;
    }

    CopyHost* CopyHostCreate(RE::FormID a_actor, const char* a_name) {
        auto* h = new CopyHost();
        h->rig.actorId   = a_actor;
        h->rig.actorName = a_name ? a_name : "?";
        h->rig.rigHost   = true;
        h->rig.slot      = -1;
        return h;
    }
    void CopyHostBind(CopyHost* a_h, void* a_hkpWorld, RE::bhkWorld* a_gameWorld, RE::NiAVObject* a_centre, const float a_orgM[3]) {
        if (!a_h) return;
        a_h->rig.priv = a_hkpWorld;
        a_h->rig.world.reset(a_gameWorld);
        a_h->rig.centre.reset(a_centre);
        std::memcpy(a_h->rig.org, a_orgM, sizeof(a_h->rig.org));
    }
    void CopyHostUpdate(CopyHost* a_h, RE::Actor* a_actor, float a_dt, const CopyHostSrc* a_extra, int a_nExtra, const char* const* a_swapKinds,
                        int a_nSwap, const float a_ancNowM[3], const float a_ancLastM[3], bool a_armsFromExtra, bool a_dry) {
        if (!a_h) return;
        Rig& rig = a_h->rig;
        if (a_dry) rig.dryCopies = -1;

        const char* skip = !rig.priv ? "the carrier has no rig world" : (!rig.world ? "the carrier has no game world" :
                           (!rig.centre ? "the carrier has no centre node" : (!(a_dt > 0.f) ? "the frame time is not above 0" :
                           (PrivateWorld::Faulted(rig.priv) ? "its rig world was abandoned" : nullptr))));
        if (skip) {
            if (!a_h->saidSkip) {
                a_h->saidSkip = true;
                logger::warn("RIGWORLD COPIES {:08X} '{}': the stand-in update was SKIPPED - {} (said once; nothing was touched)", rig.actorId,
                             rig.actorName, skip);
            }
            return;
        }
        a_h->saidSkip = false;
        const HostLeak leak(*a_h);

        WdSettle(*a_h);
        rig.wdArmed = g_wd.on && g_wd.world && !(rig.wdBatch && (rig.wdBatch->pending || rig.wdBatch->dead));
        if (rig.wdArmed) {
            if (!rig.wdBatch) rig.wdBatch = new WdBatch();
            WdBatch& b = *rig.wdBatch;
            b.jobs.clear();
            b.outs.clear();
            b.frame    = g_frame;
            b.epoch    = PrivateWorld::JoinEpoch();
            b.mxcsr    = _mm_getcsr();
            b.workerUs = 0.0;
            b.handed   = false;
            ++g_wd.st.updates;
        } else if (g_wd.on && g_wd.world)
            ++g_wd.st.inOther;
        rig.extra  = a_extra;
        rig.nExtra = a_extra ? (std::max)(0, a_nExtra) : 0;
        rig.extraArms = a_armsFromExtra;

        rig.dryUpdate = a_dry && rig.rigHost && !rig.wdArmed;
        if (rig.dryUpdate) rig.dryCopies = 0;

        rig.oneStrip  = RigWorld::PcwLevel() == 2;

        rig.nAnc = 1;
        for (int k = 0; k < 3; ++k) {
            rig.ancP[0][k]  = a_ancNowM[k] - rig.org[k];
            rig.ancP0[0][k] = a_ancLastM[k] - rig.org[k];
            rig.ancV[0][k]  = (a_ancNowM[k] - a_ancLastM[k]) / a_dt;
        }
        const auto t0 = std::chrono::steady_clock::now();
        {

            WorldReadLock lock(rig.world.get());
            UpdateCopies(rig, a_actor, a_dt, 1.f / a_dt);
        }
        rig.extra  = nullptr;
        rig.nExtra = 0;
        rig.extraArms = false;
        rig.dryUpdate = false;

        if (a_swapKinds && a_nSwap > 0)
            for (auto it = rig.copies.begin(); it != rig.copies.end();) {
                bool swap = false;
                for (int i = 0; it->parked && i < a_nSwap && !swap; ++i) swap = a_swapKinds[i] && std::strcmp(it->what, a_swapKinds[i]) == 0;
                if (!swap) { ++it; continue; }
                if (it->bhk) {
                    if (!RetireOwnBody(it->bhk, rig.priv)) ++g_leaked;
                }
                ++rig.copySwapped;
                it = rig.copies.erase(it);
            }

        if (rig.wdArmed) {
            WdBatch& b = *rig.wdBatch;
            static std::vector<std::uint8_t> alive;
            alive.assign(b.jobs.size(), 0);
            for (const auto& c : rig.copies)
                if (c.wdFrame == b.frame && c.wdJob >= 0 && static_cast<std::size_t>(c.wdJob) < b.jobs.size() && c.bhk && HkOf(c.bhk) == b.jobs[c.wdJob].hk)
                    alive[static_cast<std::size_t>(c.wdJob)] = 1;
            for (std::size_t i = 0; i < b.jobs.size(); ++i)
                if (!alive[i]) b.jobs[i].hk = nullptr;
            b.outs.assign(b.jobs.size(), PpbCopyDrive::Out{});
            b.pending = !b.jobs.empty();
            rig.wdArmed = false;
        }
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        rig.copyUsSum += us;
        rig.copyUsMax = (std::max)(rig.copyUsMax, us);
        ++rig.copyUsN;
    }
    void CopyHostShift(CopyHost* a_h, const float a_dM[3]) {
        if (!a_h) return;
        WdSettle(*a_h);
        const HostLeak leak(*a_h);
        if (a_h->rig.priv && !PrivateWorld::Faulted(a_h->rig.priv)) ShiftPrivate(a_h->rig, a_dM);
        for (int k = 0; k < 3; ++k) a_h->rig.org[k] += a_dM[k];
        ++a_h->rig.rebases;
    }
    void CopyHostCarry(CopyHost* a_h, const float a_dM[3]) {
        if (!a_h) return;
        WdSettle(*a_h);
        for (int k = 0; k < 3; ++k) a_h->rig.org[k] += a_dM[k];
        a_h->rig.copyRearm = kGateGap;
    }
    void CopyHostReplaceAll(CopyHost* a_h) {
        if (a_h) a_h->rig.copyRearm = kGateGap;
    }
    int CopyHostRemoveAll(CopyHost* a_h) {
        if (!a_h) return 0;
        WdSettle(*a_h);
        WdDrop(*a_h);
        const HostLeak leak(*a_h);
        Rig& rig = a_h->rig;

        const bool touch = rig.priv && !PrivateWorld::Faulted(rig.priv);
        int n = 0;
        for (auto& c : rig.copies) {
            if (!c.bhk) continue;
            if (!touch || !RetireOwnBody(c.bhk, rig.priv)) ++g_leaked;
            ++n;
        }
        rig.copies.clear();
        return n;
    }

    int CopyHostRemoveSource(CopyHost* a_h, void* a_hkSource) {
        if (!a_h || !a_hkSource) return 0;
        WdSettle(*a_h);
        const HostLeak leak(*a_h);
        Rig& rig = a_h->rig;
        const bool touch = rig.priv && !PrivateWorld::Faulted(rig.priv);
        for (auto it = rig.copies.begin(); it != rig.copies.end(); ++it) {
            if (it->src != a_hkSource) continue;
            if (it->bhk) {
                if (!touch || !RetireOwnBody(it->bhk, rig.priv)) ++g_leaked;
            }
            rig.copies.erase(it);
            return 1;
        }
        return 0;
    }
    std::uint64_t CopyHostTakeLeaked(CopyHost* a_h) {
        if (!a_h) return 0;
        const std::uint64_t n = a_h->leaked;
        a_h->leaked = 0;
        return n;
    }
    void CopyHostDestroy(CopyHost* a_h) {
        if (!a_h) return;
        if (!a_h->rig.copies.empty())
            logger::warn("RIGWORLD COPIES {:08X} '{}': the carrier is destroyed with {} copies still listed - forgotten, left where they are",
                         a_h->rig.actorId, a_h->rig.actorName, a_h->rig.copies.size());

        if (WdBatch* wb = a_h->rig.wdBatch) {
            WdDrop(*a_h);
            if (!wb->dead) delete wb;
            a_h->rig.wdBatch = nullptr;
        }
        delete a_h;
    }
    int CopyHostList(const CopyHost* a_h, CopyHostItem* a_out, int a_max) {
        if (!a_h) return 0;
        int n = 0;
        for (const auto& c : a_h->rig.copies) {
            if (!c.bhk) continue;
            if (a_out && n < a_max) a_out[n] = { c.what, c.applied, c.bhk, c.parked, c.devMax, c.jumpTestN, c.jumpFarN, c.moveMax90M };
            ++n;
        }
        return n;
    }
    int CopyHostDryCopies(const CopyHost* a_h) { return a_h ? a_h->rig.dryCopies : -1; }
    void CopyHostTakeStats(CopyHost* a_h, CopyHostStats& a_out) {
        a_out = CopyHostStats{};
        if (!a_h) return;
        Rig& rig = a_h->rig;
        for (const auto& c : rig.copies)
            if (c.bhk) ++(c.parked ? a_out.parked : a_out.live);
        a_out.made    = rig.copyBuilds;
        a_out.parks   = rig.copyParks;
        a_out.unparks = rig.copyUnparks;
        a_out.jumps   = rig.copyJumps;
        a_out.swapped = rig.copySwapped;
        a_out.usSum   = rig.copyUsSum;
        a_out.usMax   = rig.copyUsMax;
        a_out.usN     = rig.copyUsN;
        a_out.srcSwitch = rig.copySrcSwitch;
        rig.copySrcSwitch = 0;
        rig.copyBuilds = rig.copyParks = rig.copyUnparks = rig.copyJumps = rig.copySwapped = 0;
        rig.copyUsSum = rig.copyUsMax = 0.0;
        rig.copyUsN   = 0;
        for (auto& c : rig.copies) {
            c.devMax = 0.f;
            c.jumpTestN = c.jumpFarN = 0;
            c.moveMax90M = 0.f;
        }
    }

    void CopySplitBegin(bool a_on) {
        g_cs.on        = a_on;
        g_cs.t0        = 0;
        g_cs.readTicks = g_cs.offered = g_cs.synced = 0;
        if (a_on) g_cs.keys.Begin();
    }
    void CopySplitEnd(CopySplitTake& a_out) {
        a_out = CopySplitTake{};
        if (!g_cs.on) return;
        a_out.offered   = g_cs.offered;
        a_out.unique    = g_cs.keys.Count();
        a_out.synced    = g_cs.synced;
        a_out.readTicks = g_cs.readTicks;
        g_cs.on = false;
        g_cs.t0 = 0;
    }

    void WorkDriveFrame(bool a_on) {
        g_wd.world = false;
        if (a_on && !g_wd.on) {
            g_wd.idx.Begin();
            g_wd.n = 0;
            ++g_wd.st.frames;
        }
        g_wd.on = a_on;
    }
    void WorkDriveWorld(bool a_on) { g_wd.world = a_on && g_wd.on; }

    void SetLeanShape(bool a_on) { g_leanShape = a_on; }
    void* CopyHostPreStepCtx(CopyHost* a_h) {
        WdBatch* b = a_h ? a_h->rig.wdBatch : nullptr;
        if (!b || !b->pending || b->dead || b->jobs.empty() || b->frame != g_frame) return nullptr;
        b->handed = true;
        return b;
    }

    void CopyHostPreStep(void* a_ctx) {
        auto* b = static_cast<WdBatch*>(a_ctx);
        const auto t0 = std::chrono::steady_clock::now();
        WdRun(*b, false);
        b->workerUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
    }
    void CopyHostRunHere(CopyHost* a_h) {
        WdBatch* b = a_h ? a_h->rig.wdBatch : nullptr;
        if (!b || !b->pending || b->dead || b->frame != g_frame) return;
        if (!a_h->rig.priv || PrivateWorld::Faulted(a_h->rig.priv)) return;
        std::uint64_t n = 0;
        for (const auto& o : b->outs) n += (o.flags & PpbCopyDrive::kOutRan) ? 0u : 1u;
        WdRun(*b, true);
        g_wd.st.runHere += n;
        b->handed = false;
    }
    void CopyHostSettle(CopyHost* a_h) {
        if (a_h) WdSettle(*a_h);
    }
    void WorkDriveTotals(WorkDriveStats& a_out) { a_out = g_wd.st; }

    void CopyHostSoftTake(CopyHost* a_h, CopyHostSoft& a_out) {
        a_out = CopyHostSoft{};
        if (!a_h) return;
        Rig& rig = a_h->rig;
        bool kg = false;
        for (const auto& c : rig.copies) {
            if (!c.bhk || !c.dyn) continue;
            ++(c.parked ? a_out.parked : a_out.live);
            a_out.clamped += c.massClamped ? 1 : 0;
            a_out.kgMin = kg ? (std::min)(a_out.kgMin, c.massKg) : c.massKg;
            a_out.kgMax = kg ? (std::max)(a_out.kgMax, c.massKg) : c.massKg;
            kg = true;
        }
        a_out.born       = rig.softBorn;
        a_out.remade     = rig.copyAuthChanges + rig.copyGenRemakes;
        a_out.capped     = rig.copyCapped;
        a_out.cappedTurn = rig.copyCappedTurn;
        a_out.nan        = rig.copyNan;
        a_out.offMaxM    = rig.softOffMaxM;
        std::memcpy(a_out.q, rig.softQ, sizeof(a_out.q));
        std::memcpy(a_out.mt, rig.softMt, sizeof(a_out.mt));
        a_out.qRaw  = rig.softQRaw;
        a_out.mtRaw = rig.softMtRaw;
        rig.softBorn = rig.softQRaw = rig.softMtRaw = 0;
        rig.copyAuthChanges = rig.copyGenRemakes = rig.copyCapped = rig.copyCappedTurn = rig.copyNan = 0;
        rig.softOffMaxM = 0.f;
        std::memset(rig.softQ, 0, sizeof(rig.softQ));
        std::memset(rig.softMt, 0, sizeof(rig.softMt));
    }

    int CopyHostBreastReturn(const CopyHost* a_h, std::uint32_t a_refId, const float a_centreM[3], CopyHostBreastSide a_out[2]) {
        a_out[0] = a_out[1] = CopyHostBreastSide{};
        const Rig* r = a_h ? FindRig(a_refId) : nullptr;
        if (!r || !r->built) return 0;
        const float toU = 1.f / kSkyrimToHavok;
        int n = 0;
        for (const auto& sd : r->sides) {
            void* hk = HkOf(sd.wc ? sd.wc : sd.wcTpl);
            if (!hk || !sd.def || !sd.node) continue;
            CopyHostBreastSide& o = a_out[sd.def->side == 'R' ? 1 : 0];
            for (const auto& c : a_h->rig.copies) {
                if (c.src != hk || !c.bhk || c.oneFrame != g_frame) continue;
                o.have    = true;
                o.placed  = c.onePlaced;
                o.offU    = c.oneOffM < 0.f ? -1.f : c.oneOffM * toU;
                o.givenUS = c.oneGivenMS * toU;
                float p[3], q[4];
                if (WcRestPlace(*r, sd, p, q)) o.srcOffRestU = Dist3(c.oneP, p) * toU;
                for (int k = 0; k < 3; ++k) {
                    o.copyU[k] = (c.onePc[k] + a_h->rig.org[k] - a_centreM[k]) * toU;
                    o.srcU[k]  = (c.oneP[k] - a_centreM[k]) * toU;
                }
                ++n;
                break;
            }
        }
        return n;
    }

    void CopyHostCensusLine(CopyHost* a_h) {
        if (a_h) CensusLine(a_h->rig, "the host's stand-ins");
    }

    bool BreastCapsule(std::uint32_t a_refId, int a_child, float a_a[3], float a_b[3], float* a_r) {
        int role = 0, side = 0;
        if (!L3OfChild(a_child, role, side)) return false;
        const int ci = role * 2 + side;
        std::lock_guard lk(g_capMx);
        const auto it = g_capPub.find(a_refId);
        if (it == g_capPub.end() || !it->second.ok[ci]) return false;
        std::memcpy(a_a, it->second.a[ci], sizeof(float) * 3);
        std::memcpy(a_b, it->second.b[ci], sizeof(float) * 3);
        if (a_r) *a_r = it->second.r[ci];
        return true;
    }

    bool CentreSlide(std::uint32_t a_refId, int a_side, float a_out[3]) {
        if (a_side < 0 || a_side > 1) return false;
        std::lock_guard lk(g_centreMx);
        const auto it = g_centrePub.find(a_refId);
        if (it == g_centrePub.end() || !it->second.ok[a_side]) return false;
        std::memcpy(a_out, it->second.v[a_side], sizeof(float) * 3);
        return true;
    }

    namespace {

        void LogTestItem() {
            auto* dh   = RE::TESDataHandler::GetSingleton();
            auto* armo = dh ? dh->LookupForm<RE::TESObjectARMO>(0x808, "Precision Physic Bodies.esp") : nullptr;
            if (armo)
                logger::info("HSB ITEM: '{}' = {:08X} (the Havok breast test item) - console: prid <her ref id>, then additem {:08X} 1, then equipitem {:08X} 1",
                             armo->GetName(), armo->GetFormID(), armo->GetFormID(), armo->GetFormID());
            else
                logger::warn("HSB ITEM: the test item (Precision Physic Bodies.esp ARMO 0x808) is not in the load order - only sbAuto 1 can give an NPC the Havok breast");
        }
    }

    namespace {
        struct BenchOverride {
            bool on{ false };
            int  hair{ 1 };
            int  hairRatio{ 0 };
            int  halfMode{ 0 };
            int  quarter{ 0 };
            int  lod{ 0 };
            int  hairSplit{ 0 };
        } g_benchOvr;
    }

    static std::uint32_t PlayerGroupFromRagdoll() {
        static const void*                   s_root = nullptr;
        static RE::NiPointer<RE::NiAVObject> s_com;
        auto* pl   = RE::PlayerCharacter::GetSingleton();
        auto* root = pl ? pl->Get3D(false) : nullptr;
        if (!root) { s_root = nullptr; s_com.reset(); return 0; }
        if (root != s_root) {
            s_root = root;
            s_com.reset(root->GetObjectByName(RE::BSFixedString("NPC COM [COM ]")));
        }
        const std::uint32_t w = s_com ? WordOfBodyOn(s_com.get(), nullptr) : 0u;
        const std::uint32_t layer = w & 0x7F;
        return (w && (layer == 8 || layer == 32 || layer == 33)) ? (w >> 16) : 0u;
    }

    __declspec(noinline) static void WcBreastPcwWatch() {
        static bool s_wcSet = false;
        const bool  wcPcw   = ObjectHold::WcBreastPcwOn();
        if (s_wcSet && wcPcw == g_wcPcwNow) return;
        const bool flip = s_wcSet;
        s_wcSet    = true;
        g_wcPcwNow = wcPcw;
        logger::info("HSB WC PCW: wcBreastPcw {} - her breast World Collider is {}", wcPcw ? 1 : 0,
                     wcPcw ? "a TEMPLATE in no world, posed into the PCWs that hold her (no game-world body)" : "a dynamic body in the game's world (stage 2b)");
        if (flip && Tuning::Get().sbWorld >= 0.5f && !g_rigs.empty())
            ReleaseAll(true, wcPcw ? "wcBreastPcw 1 - every Havok breast is rebuilt: her breast World Collider becomes a template posed into the PCWs"
                                   : "wcBreastPcw 0 - every Havok breast is rebuilt: her breast World Collider is a game-world body again (stage 2b)");
    }

    __declspec(noinline) static void WcBreastRowsWatch() {
        static bool s_rowsSet = false;
        const int   lvl       = ObjectHold::WcBreastRows();
        if (s_rowsSet && lvl == g_wcRowsNow) return;
        const bool flip = s_rowsSet;
        s_rowsSet   = true;
        g_wcRowsNow = lvl;
        logger::info("HSB WC ROWS: wcBreastRows {} - {}", lvl,
                     lvl >= 2   ? "a Havok-breast wearer's World Collider = her family's WcBreastUpper / WcBreastLower rows RIDING her breast (grown with her armour, "
                                  "proportionally; no auto-fit, no layer-3 Spine2 blockers: her new breast colliders are her blocker + touch surface; legacy "
                                  "families keep the old World Collider)"
                     : lvl == 1 ? "a Havok-breast wearer's World Collider = her rows FIXED to her chest in her Spine2 core template (no breast World Collider "
                                  "body; no auto-fit, no layer-3 Spine2 blockers; legacy families keep the old World Collider)"
                                : "the pre-B53 breast World Collider (the auto-fit) + the old layer-3 Spine2 blockers, for every Havok-breast wearer");
        if (flip && !g_rigs.empty())
            ReleaseAll(true, lvl >= 2   ? "wcBreastRows 2 - every Havok breast is rebuilt: her breast World Collider = her rows riding her breast"
                             : lvl == 1 ? "wcBreastRows 1 - every Havok breast is rebuilt: her rows on her chest, no breast World Collider body"
                                        : "wcBreastRows 0 - every Havok breast is rebuilt: the pre-B53 breast World Collider + layer 3");
    }

    __declspec(noinline) static void HoldWatch() {
        static bool  s_set = false;
        static float s_hs = 0.f, s_hr = 0.f;
        const float  hs = ObjectHold::SbHoldSize(), hr = ObjectHold::SbHoldRefU();
        if (s_set && hs == s_hs && hr == s_hr) return;
        const bool flip = s_set;
        s_set = true;
        s_hs  = hs;
        s_hr  = hr;
        logger::info("HSB HOLD: sbHoldSize {:.2f}, sbHoldRefU {:.2f} u - {}", hs, hr,
                     hs > 0.f ? "every Havok breast's stops, slide, jiggle and stiffening follow her depth (h = clamp(S / ref, 0.5, 1) ^ sbHoldSize; h 1 at and above "
                                "the reference: never looser than today)"
                              : "the hold is today's for every size");
        if (flip && !g_rigs.empty())
            ReleaseAll(true, "sbHoldSize / sbHoldRefU changed - every Havok breast is rebuilt with its new hold");
    }

    __declspec(noinline) static void WcBreastFitWatch() {
        static bool s_set = false;
        const int   on    = ObjectHold::WcBreastFitOn() ? 1 : 0;
        const float ou    = ObjectHold::WcBreastFitOutU();
        if (s_set && on == g_wcFitNow && ou == g_wcFitOutUNow) return;
        const bool flip = s_set && (on != g_wcFitNow || on == 1);
        s_set          = true;
        g_wcFitNow     = on;
        g_wcFitOutUNow = ou;
        logger::info("HSB WCFIT: wcBreastFit {} (wcBreastFitOutU {:.2f} u) - {}", on, ou,
                     on ? "a Havok-breast wearer's breast rows (wcBreastRows 2) are FITTED at each build to the skin her Havok breast is fitted on (moved, turned, "
                          "one size factor per row; her skin poking out of them weighs 10x, they may stand past her skin up to wcBreastFitOutU for free); her armour's "
                          "worn-forward on top; HSB WCFIT says before -> after"
                        : "her breast rows as stamped from her Spine2 template (B96)");
        if (flip && !g_rigs.empty())
            ReleaseAll(true, on ? "wcBreastFit 1 / wcBreastFitOutU changed - every Havok breast is rebuilt: her breast rows fitted to her breast skin"
                                : "wcBreastFit 0 - every Havok breast is rebuilt: her breast rows as stamped (B96)");
    }

    __declspec(noinline) static void BreastModelWatch() {
        static bool s_set = false;
        static int  s_m   = 0;
        const int   m     = Ini::FeatureBreastModel();
        if (s_set && m == s_m) return;
        const bool first = !s_set;
        s_set = true;
        s_m   = m;
        if (first && m == 0) return;
        struct Kv { const char* k; float v; };

        static constexpr Kv kToday[]   = { { "sbMassModel", 0.f }, { "sbClassic", 0.f }, { "sbClassicTie", 0.05f }, { "sbClassicCoreZeta", 4.f }, { "sbClassicBox", 1.f },
                                           { "sbClassicCaps", 1.f }, { "sbClassicTieFree", 0.f }, { "sbRootBuild", 0.f }, { "sbRootTie", 0.1f }, { "sbRootTouchOff", 1.f },
                                           { "sbMassHzMult", 1.f }, { "sbTieMid", 0.f }, { "sbTieTip", 0.f }, { "sbTieNipple", 0.06f }, { "sbTieTouchSet", 0.f },
                                           { "sbMassBallRScale", 1.f }, { "sbNipRod", 0.f }, { "sbNipRodJoint", 0.f }, { "sbNipRodCone", 0.35f }, { "sbNipRodTau", 1.f },
                                           { "sbNipRodSoft", 1.f } };
        static constexpr Kv kClassic[] = { { "sbMassModel", 0.f }, { "sbClassic", 1.f }, { "sbClassicTie", 0.03f }, { "sbClassicCoreZeta", 2.f }, { "sbClassicBox", 1.f },
                                           { "sbClassicCaps", 1.f }, { "sbClassicTieFree", 0.f }, { "sbRootBuild", 0.f }, { "sbRootTie", 0.1f }, { "sbRootTouchOff", 1.f },
                                           { "sbMassHzMult", 1.f }, { "sbTieMid", 0.f }, { "sbTieTip", 0.f }, { "sbTieNipple", 0.06f }, { "sbTieTouchSet", 0.f },
                                           { "sbMassBallRScale", 1.f }, { "sbNipRod", 0.32f }, { "sbNipRodJoint", 1.f }, { "sbNipRodCone", 0.35f }, { "sbNipRodTau", 1.f },
                                           { "sbNipRodSoft", 1.f } };
        static constexpr Kv kNew[]     = { { "sbMassModel", 1.f }, { "sbClassic", 0.f }, { "sbClassicTie", 0.05f }, { "sbClassicCoreZeta", 4.f }, { "sbClassicBox", 1.f },
                                           { "sbClassicCaps", 1.f }, { "sbClassicTieFree", 0.f }, { "sbRootBuild", 1.f }, { "sbRootTie", 0.3f }, { "sbRootTouchOff", 1.f },
                                           { "sbMassHzMult", 0.7f }, { "sbTieMid", 0.1f }, { "sbTieTip", 0.1f }, { "sbTieNipple", 0.04f }, { "sbTieTouchSet", 0.05f },
                                           { "sbMassBallRScale", 0.8f }, { "sbNipRod", 0.32f }, { "sbNipRodJoint", 2.f }, { "sbNipRodCone", 0.35f }, { "sbNipRodTau", 1.f },
                                           { "sbNipRodSoft", 1.f } };
        static_assert(std::size(kToday) == std::size(kClassic) && std::size(kClassic) == std::size(kNew), "the three models write the SAME key set");
        const Kv*   kv = m == 1 ? kClassic : (m == 2 ? kNew : kToday);
        const int   n  = static_cast<int>(std::size(kToday));
        std::string list, bad, kept;
        for (int i = 0; i < n; ++i) {
            bool         fk = false;
            const bool   ok = ObjectHold::TunePresetWrite(kv[i].k, kv[i].v, &fk);
            std::string& to = !ok ? bad : (fk ? kept : list);
            to += fmt::format("{}{} {:g}", to.empty() ? "" : ", ", kv[i].k, kv[i].v);
        }
        logger::info("HSB MODEL: PPB_Options.ini iBreastModel {} = {} - {}: {}{} (Havok breast {}; held test knobs keep their test values)", m,
                     m == 1 ? "SOFT (the official Classic soft + the long nipple on the nearest base shell)"
                     : m == 2 ? "STIFF (the official New + the long nipple on the core)" : "TODAY's breast (the rod off)",
                     first ? "at its first read" : "CHANGED", list,
                     (bad.empty() ? std::string() : " | NOT written (unknown / snapshotted): " + bad) +
                         (kept.empty() ? std::string() : " | KEPT at HIS PPB_tuning.txt line (B79: his file wins over the model; the model's value shown): " + kept),
                     Ini::FeatureHavokBreast() ? "on" : "off (bHavokBreast 0: nothing is built)");
    }

    __declspec(noinline) static void BfwWatch() {
        static bool  s_set  = false;
        static bool  s_on   = false;
        static float s_ping = 0.f;
        const bool   on     = ObjectHold::SbFitWorkerOn();
        const float  ping   = ObjectHold::SbFitWorkerPing();
        if (!s_set) {
            s_set  = true;
            s_on   = on;
            s_ping = ping;
            if (on)
                logger::info("HSB BFW: sbFitWorker 1 at its first read - every Havok breast fit (her skin's strand bases, skin points, normals, layout) runs on "
                             "PPB's breast-fit WORKER thread; her skin is read and her breast built on the main thread");
            return;
        }
        if (on == s_on && ping == s_ping) return;
        const std::string why = fmt::format("sbFitWorker {} -> {}{}", s_on ? 1 : 0, on ? 1 : 0,
                                            ping == s_ping ? std::string() : fmt::format(" (sbFitWorkerPing {:g} -> {:g})", s_ping, ping));
        logger::info("HSB BFW: {} - every Havok breast is rebuilt in place ({})", why,
                     on ? "her fit on the WORKER: a standing breast keeps running until its new fit lands" : "her fit on the MAIN thread, as before");
        s_on   = on;
        s_ping = ping;
        RebuildInPlace(why.c_str());
    }

    __declspec(noinline) static void LayoutWatch() {
        if (!OwnSkin::LayoutB()) return;
        static bool  s_set = false;
        static float s_v[6]{};
        const float  v[6] = { ObjectHold::SbLayoutShellsOn() ? 1.f : 0.f, ObjectHold::SbLayoutSkinOut(0), ObjectHold::SbLayoutSkinOut(1), ObjectHold::SbLayoutSkinOut(2),
                              ObjectHold::SbLayoutSkinOut(3), ObjectHold::SbLayoutDepthDialsOn() ? 1.f : 0.f };
        auto line = [&](const char* a_what) {
            logger::info("HSB LAYOUT: {} | sbLayoutShells {:g} ({}), stick-out base / skirt {:.2f} middle {:.2f} front {:.2f} nipple {:.2f} u (sbLayoutSkinOut*), "
                         "sbLayoutDepthDials {:g} ({})", a_what, v[0], v[0] > 0.5f ? "the 10 / 8 / 6 + 4 shells" : "today's 8 / 8 / 8 shells + the blend (B76)", v[1], v[2],
                         v[3], v[4], v[5], v[5] > 0.5f ? "his depth dials on top" : "his depth dials off");
        };
        if (!s_set) {
            s_set = true;
            for (int i = 0; i < 6; ++i) s_v[i] = v[i];
            line("the layout-B keys at their first read (a woman on PPB's layout-B bones is built with them)");
            return;
        }
        bool same = true;
        for (int i = 0; i < 6; ++i) same = same && s_v[i] == v[i];
        if (same) return;
        for (int i = 0; i < 6; ++i) s_v[i] = v[i];
        line("a layout-B key CHANGED - every Havok breast is rebuilt in place");
        RebuildInPlace("a layout-B key changed (sbLayoutShells / sbLayoutSkinOut* / sbLayoutDepthDials)");
    }
    __declspec(noinline) static void NipRodWatch() {
        static bool  s_set = false;
        static float s_v[5]{};
        const float  rod = ObjectHold::SbNipRodS();
        const bool   on  = rod > 0.f;
        const float  v[5] = { rod, on ? static_cast<float>(ObjectHold::SbNipRodJoint()) : 0.f, on ? ObjectHold::SbNipRodCone() : 0.f,
                              on ? ObjectHold::SbNipRodTau() : 0.f, on ? ObjectHold::SbNipRodSoft() : 0.f };
        auto line = [&](const char* a_what) {
            logger::info("HSB NIPROD: sbNipRod {:.2f} - {}{}", rod, a_what,
                         on ? fmt::format(" | deep joint {} (cone {:.2f} rad, tau {:.2f}, ball socket {}) | the 11-13 model 0.32; as benched Classic soft -> 1, New -> 2",
                                          v[1] < 0.5f ? "none" : v[1] < 1.5f ? "1 = the nearest BASE shell" : "2 = the CORE", v[2], v[3],
                                          v[4] < 0.999f ? fmt::format("soft x{:.2f}", v[4]) : std::string("hard"))
                            : std::string());
        };
        if (!s_set) {
            s_set = true;
            for (int i = 0; i < 5; ++i) s_v[i] = v[i];
            if (on) line("THE LONG NIPPLE for every Havok breast built from now on");
            return;
        }
        bool same = true;
        for (int i = 0; i < 5; ++i) same = same && s_v[i] == v[i];
        if (same) return;
        for (int i = 0; i < 5; ++i) s_v[i] = v[i];
        line(on ? "a long-nipple key changed - every Havok breast is rebuilt" : "the long nipple OFF - every Havok breast is rebuilt with the ball nipple");
        g_nrRefused.clear();
        if (!g_rigs.empty()) ReleaseAll(true, on ? "a long-nipple key changed - every Havok breast is rebuilt" : "sbNipRod 0 - every Havok breast is rebuilt with the ball nipple");
    }

    __declspec(noinline) static void FirmNipSoftWatch() {
        static bool s_set = false, s_on = false;
        const bool  on = ObjectHold::SbFirmNipSoftOn();
        if (s_set && on == s_on) return;
        const bool flip = s_set;
        s_set = true;
        s_on  = on;
        if (!flip && !on) return;
        const bool firm = ObjectHold::SbMassModel() == 1;
        logger::info("HSB FIRMNIP: sbFirmNipSoft {} - {}{}", on ? 1 : 0,
                     on ? "a FIRM breast on the layout-B pieces puts its long nipple's deep end on the nearest base piece D1-D10, as SOFT does (its rod, tie, leash and the "
                          "whole breast's bounce stay firm's); the 25-piece STIFF breast is not changed"
                        : "a FIRM breast's long nipple has its deep end on the mass body again (B110)",
                     !flip ? " (at its first read)" : firm ? " - every Havok breast is rebuilt" : " - nothing rebuilt (sbMassModel 0: no FIRM breast reads it)");
        if (flip && firm && !g_rigs.empty())
            ReleaseAll(true, on ? "sbFirmNipSoft 1 - every Havok breast is rebuilt: a FIRM nipple on SOFT's seat" : "sbFirmNipSoft 0 - every Havok breast is rebuilt: a FIRM nipple on the mass body (B110)");
    }

    __declspec(noinline) static void ClassicWatch() {
        static bool s_set = false;
        static int  s_c   = 0;
        static int  s_k[3]{};
        const int   c     = ObjectHold::SbClassicOn() ? 1 : 0;
        auto keys = [](int a_k[3]) {
            const int v[3] = { ObjectHold::SbClassicTie() > 0.f ? 1 : 0, ObjectHold::SbClassicBoxOn() ? 1 : 0, ObjectHold::SbClassicCapsOn() ? 1 : 0 };
            bool same = true;
            for (int i = 0; i < 3; ++i) {
                same   = same && a_k[i] == v[i];
                a_k[i] = v[i];
            }
            return same;
        };
        auto line = [](const char* a_what) {
            logger::info("HSB CLASSIC: sbClassic {} - {}{}", ObjectHold::SbClassicOn() ? 1 : 0, a_what,
                         ObjectHold::SbClassicOn()
                             ? fmt::format(" | ties {:.3f} touched / {:.3f} free (live), today's core zeta at least {:.1f} while tied (live), box {} (rows side {:.2f} up "
                                           "{:.2f} down {:.2f} out {:.2f} in {:.2f} S, light x{:.2f}, clothing x{:.2f}), caps {} (fingertip {:.1f} N, pinch {:.2f} x the "
                                           "box's in-end force) | sbMassModel {}{}",
                                           ObjectHold::SbClassicTie(), ObjectHold::SbClassicTieFree(), ObjectHold::SbClassicCoreZeta(),
                                           ObjectHold::SbClassicBoxOn() ? "on" : "off", ObjectHold::SbBoxS(0), ObjectHold::SbBoxS(1), ObjectHold::SbBoxS(2),
                                           ObjectHold::SbBoxS(3), ObjectHold::SbBoxS(4), ObjectHold::SbBoxLight(), ObjectHold::SbBoxClothing(),
                                           ObjectHold::SbClassicCapsOn() ? "on" : "off", ObjectHold::SbCapFingerN(), ObjectHold::SbCapPinch(), ObjectHold::SbMassModel(),
                                           ObjectHold::SbMassModel() == 1 ? " (S1F is on: every breast is S1F, Classic waits for sbMassModel 0)" : "")
                             : std::string());
        };
        if (!s_set) {
            s_set = true;
            s_c   = c;
            if (c == 1) {
                keys(s_k);
                line("CLASSIC (today's breast + a tie from every shell to its core while anything touches it, the box, the caps, a damped core) for every "
                     "breast built at sbMassModel 0 from now on");
            }
            return;
        }
        if (c != s_c) {
            s_c = c;
            if (c == 1) keys(s_k);
            line(c == 1 ? "CLASSIC ON - every Havok breast is rebuilt (Classic where sbMassModel is 0)" : "CLASSIC OFF - every Havok breast is rebuilt as TODAY's breast");
            g_clRefused.clear();
            if (!g_rigs.empty()) ReleaseAll(true, c == 1 ? "sbClassic 1 - every Havok breast is rebuilt as Classic" : "sbClassic 0 - every Havok breast is rebuilt as today's");
            return;
        }
        if (c == 0) return;
        if (!keys(s_k)) {
            line("a REBUILD key of Classic changed - every Havok breast is rebuilt");
            g_clRefused.clear();
            if (!g_rigs.empty()) ReleaseAll(true, "a REBUILD key of Classic changed - every Havok breast is rebuilt");
        }
    }

    __declspec(noinline) static void MassWatch() {
        static bool  s_set = false;
        static int   s_m   = 0;
        static float s_k[23]{};
        static float s_kick = 0.f;
        const int    m     = ObjectHold::SbMassModel();
        auto rebuildKeys = [](float a_k[23]) {
            const auto& g = ObjectHold::g_tune;

            const float v[23] = { g.sbMassShare, g.sbMassInertiaMult, g.sbShellBall, 0.f, 0.f, g.sbLeashOutS, g.sbLeashInS, g.sbLeashTanS,
                                  g.sbLeashNipS, g.sbBoxSideS, g.sbBoxUpS, g.sbBoxDownS, g.sbBoxOutS, g.sbBoxInS, g.sbBoxLight, g.sbBoxClothing, g.sbRealWeight,
                                  g.sbShellFriction, g.sbMassForceFail, g.sbRootBuild, g.sbMassBallRScale, g.sbMassBallScale, ObjectHold::SbMassLayBOn() ? 1.f : 0.f };
            bool same = true;
            for (int i = 0; i < 23; ++i) {
                same = same && (a_k[i] == v[i] || (a_k[i] != a_k[i] && v[i] != v[i]));
                a_k[i] = v[i];
            }
            return same;
        };
        auto line = [](const char* a_what) {
            logger::info("HSB MASS: sbMassModel {} - {}{}", ObjectHold::SbMassModel(), a_what,
                         ObjectHold::SbMassModel() == 1
                             ? fmt::format(" | share {:.2f}, ties {:.2f} / nipple {:.2f}, leash out {:.2f} in {:.2f} tan {:.2f} nip {:.2f} S, box side {:.2f} up {:.2f} "
                                           "down {:.2f} out {:.2f} in {:.2f} S (light x{:.2f}, clothing x{:.2f}), sbRealWeight {}, shells {}, friction {:.2f}, "
                                           "in x{:.2f}, turn {:.1f} Hz z {:.2f}, touch zeta {:.1f}, caps: pinch {:.2f} x the box's in-end force, fingertip {:.1f} N, WC on the "
                                           "mass body {}, receipts {}{} | (B63 soft) ties base / mid / tip {:.3f} / {:.3f} / {:.3f}, root build {} (base {:.3f} / "
                                           "middle {:.3f}, let go at his hand {}), mass jiggle x{:.2f} | (B64 NLB) touched-shell tie {:.3f}, core balls radii x{:.2f}, "
                                           "core scale x{:.2f} | (B110) on the layout-B pieces {}",
                                           ObjectHold::SbMassShare(), ObjectHold::SbTieStrength(), ObjectHold::SbTieNipple(), ObjectHold::SbLeashS(0),
                                           ObjectHold::SbLeashS(1), ObjectHold::SbLeashS(2), ObjectHold::SbLeashS(3), ObjectHold::SbBoxS(0), ObjectHold::SbBoxS(1),
                                           ObjectHold::SbBoxS(2), ObjectHold::SbBoxS(3), ObjectHold::SbBoxS(4), ObjectHold::SbBoxLight(), ObjectHold::SbBoxClothing(),
                                           ObjectHold::SbRealWeight(), ObjectHold::SbShellBallOn() ? "balls" : "today's capsules", ObjectHold::SbShellFriction(),
                                           ObjectHold::SbJiggleInMult(), ObjectHold::SbMassTurnHz(), ObjectHold::SbMassTurnDamping(), ObjectHold::SbMassTouchZeta(),
                                           ObjectHold::SbCapPinch(), ObjectHold::SbCapFingerN(), ObjectHold::SbWcOnMassOn() ? 1 : 0, ObjectHold::SbMassLogOn() ? 1 : 0,
                                           ObjectHold::SbMassForceFail() ? fmt::format(" | DEV sbMassForceFail {}", ObjectHold::SbMassForceFail()) : std::string(),
                                           ObjectHold::SbTieRing(0), ObjectHold::SbTieRing(1), ObjectHold::SbTieRing(2), ObjectHold::SbRootBuild(),
                                           ObjectHold::SbRootTie(0), ObjectHold::SbRootTie(1), ObjectHold::SbRootTouchOffOn() ? 1 : 0, ObjectHold::SbMassHzMult(),
                                           ObjectHold::SbTieTouchSet(), ObjectHold::SbMassBallRScale(), ObjectHold::SbMassBallScale(),
                                           ObjectHold::SbMassLayBOn() ? "YES (sbMassLayB 1)" : "no (sbMassLayB 0: plain springs there, B109)")
                             : std::string());
        };
        if (!s_set) {
            s_set  = true;
            s_m    = m;
            s_kick = m == 1 ? ObjectHold::SbMassKick() : 0.f;
            if (m == 1) {
                rebuildKeys(s_k);
                line("the Havok breast S1F (one mass body = her core ball list, a tied ball skin, a leash per shell, a pectoral box, real weight) for every "
                     "breast built in HER PCW from now on");
            }
            return;
        }
        if (m != s_m) {
            s_m = m;
            if (m == 1) { rebuildKeys(s_k); s_kick = ObjectHold::SbMassKick(); }
            line(m == 1 ? "S1F ON - every Havok breast is rebuilt as S1F (in HER PCW)" : "S1F OFF - every Havok breast is rebuilt as TODAY's breast");
            g_s1fRefused.clear();
            if (!g_rigs.empty()) ReleaseAll(true, m == 1 ? "sbMassModel 1 - every Havok breast is rebuilt as S1F" : "sbMassModel 0 - every Havok breast is rebuilt as today's");
            return;
        }
        if (m == 0) return;
        if (!rebuildKeys(s_k)) {
            line("a REBUILD key of S1F changed - every Havok breast is rebuilt");
            g_s1fRefused.clear();
            if (!g_rigs.empty()) ReleaseAll(true, "a REBUILD key of S1F changed - every Havok breast is rebuilt");
        }
        const float kk = ObjectHold::SbMassKick();
        if (kk != s_kick) {
            if (kk > 0.f) {
                ++g_s1fKickGen;
                g_s1fKickU = kk;
                logger::info("HSB TIE KICK: sbMassKick {:.2f} u - the next drive of every S1F rig kicks its right breast's strand-1 base shell by {:.2f} u in one "
                             "frame along its skin normal (kick #{})", kk, kk, g_s1fKickGen);
            }
            s_kick = kk;
        }
    }

    static void MassCapPublish() {
        bool any = false;
        for (const auto& r : g_rigs)
            if (r->built && (r->s1fAny || r->clCapsAny) && r->pcw && r->priv && r->slot >= 0) { any = true; break; }
        if (!any) {
            if (MassCap::g_tab.load(std::memory_order_relaxed)) {
                MassCap::g_tab.store(nullptr, std::memory_order_release);
                MassCap::g_cur = -1;
                for (int bb = 0; bb < MassCap::kMaxBreasts; ++bb) {
                    MassCap::g_touchNow[bb].store(0, std::memory_order_relaxed);
                    MassCap::g_touchPrev[bb].store(0, std::memory_order_relaxed);
                }
            }
            return;
        }
        const int    nx = MassCap::g_cur == 0 ? 1 : 0;
        MassCap::Tab& t = MassCap::g_buf[nx];
        std::memset(&t, 0, sizeof(t));
        auto put = [&](const void* a_hk, std::uint32_t a_v) {
            const std::uintptr_t p = reinterpret_cast<std::uintptr_t>(a_hk);
            if (!p || t.n >= MassCap::kMaxEntries) return;
            for (std::uint32_t i = MassCap::Slot(p);; i = (i + 1) & (MassCap::kSlots - 1)) {
                if (t.key[i] == p) return;
                if (t.key[i] == 0) { t.key[i] = p; t.val[i] = a_v; ++t.n; return; }
            }
        };
        for (const auto& r : g_rigs) {
            if (!r->built || !(r->s1fAny || r->clCapsAny) || !r->pcw || !r->priv || r->slot < 0) continue;
            for (std::size_t s = 0; s < r->sides.size() && s < 2; ++s) {
                const auto& sd = r->sides[s];
                const bool  clPub = sd.cl && sd.clCaps;
                if (!(sd.s1f || clPub) || !sd.bodies[kCore]) continue;
                const int bi = r->slot * 2 + static_cast<int>(s);
                if (bi < 0 || bi >= MassCap::kMaxBreasts) continue;
                put(HkOf(sd.bodies[kCore]), MassCap::kKindMass | (static_cast<std::uint32_t>(bi) << 8));
                t.world[bi]   = r->priv;
                t.pinchN[bi]  = sd.s1f ? sd.s1fPinchN : sd.clPinchN;
                t.fingerN[bi] = sd.s1f ? sd.s1fFingerN : sd.clFingerN;
                t.live |= 1u << bi;
            }
            for (const auto& c : r->copies) {
                if (c.owner != 0 || c.parked || !c.bhk || c.hand < 0 || c.hand > 1) continue;
                const std::string_view wk = c.what ? c.what : "";
                const bool box = wk == "PPB box";
                if (!box && wk != "HIGGS hand") continue;
                put(HkOf(c.bhk), MassCap::kKindHand | (static_cast<std::uint32_t>(c.hand) << 8) | (box ? MassCap::kFingerBit : 0u));
            }
        }
        for (int bb = 0; bb < MassCap::kMaxBreasts; ++bb)
            if (!(t.live & (1u << bb))) {
                MassCap::g_touchNow[bb].store(0, std::memory_order_relaxed);
                MassCap::g_touchPrev[bb].store(0, std::memory_order_relaxed);
            }
        MassCap::g_cur = nx;
        MassCap::g_tab.store(&t, std::memory_order_release);
    }

    static void S1fFrameLines(Rig& a_rig, bool a_statsNow) {
        const auto& tv = Tuning::Get();
        if (!ObjectHold::SbMassLogOn() || tv.log < 1.f) return;
        for (std::size_t s = 0; s < a_rig.sides.size() && s < 2; ++s) {
            auto& sd = a_rig.sides[s];
            if (!sd.s1f) continue;
            if (sd.s1fKickPend == 1)
                logger::info("HSB TIE KICK {:08X} '{}' {}: its strand-1 base shell was kicked {:.2f} u in one frame along its skin normal (tie strength {:.3f}) - "
                             "its tie error after 1 / 2 / 3 / 10 frames: {:.4f} / {:.4f} / {:.4f} / {:.4f} u (the bench at 0.3: ~0.007 u after one step; at 0.05 "
                             "it must take visibly longer - QA1 Q1.3)",
                             a_rig.actorId, a_rig.actorName, sd.def->side, sd.s1fKickU, sd.s1fTieInfo1.strengthRead, sd.s1fKickErr[0], sd.s1fKickErr[1],
                             sd.s1fKickErr[2], sd.s1fKickErr[3]);
            else if (sd.s1fKickPend == 2)
                logger::info("HSB TIE KICK {:08X} '{}' {}: after it, for 10 s, that shell's tie error stayed at most {:.4f} u (no drift = the tie holds)",
                             a_rig.actorId, a_rig.actorName, sd.def->side, sd.s1fKickDriftU);
            sd.s1fKickPend = 0;
            if (sd.s1fGStandOk && !sd.s1fGStandSaid) {
                sd.s1fGStandSaid = true;
                logger::info("HSB GRAV {:08X} '{}' {}: g_stand CACHED at frame {} (her first upright drive frame: her up {:.1f} deg off the world's, standing, not "
                             "ragdolled) = ({:.3f} {:.3f} {:.3f}) m/s^2 in her anchor frame - the real weight acts from now (standing = the weightless model)",
                             a_rig.actorId, a_rig.actorName, sd.def->side, sd.s1fGStandFrame, sd.s1fGStandTiltDeg, sd.s1fGStand[0], sd.s1fGStand[1], sd.s1fGStand[2]);
            }
            if (!a_statsNow) continue;
            const int bi = a_rig.slot * 2 + static_cast<int>(s);
            std::string cap = "no table";
            if (bi >= 0 && bi < MassCap::kMaxBreasts) {
                auto&       C  = MassCap::g_cnt[bi];
                const auto* tb = MassCap::g_tab.load(std::memory_order_relaxed);
                const auto  pts = C.pts.exchange(0), hp = C.handPts.exchange(0), cp = C.capped.exchange(0), rc = C.recapped.exchange(0), rl = C.released.exchange(0);
                const auto  toi = C.toi.exchange(0), oe = C.otherEv.exchange(0), pp = C.pinchPts.exchange(0), fp = C.fingerPts.exchange(0);
                const auto  rn = C.ratioN.exchange(0), ro = C.ratioOver.exchange(0);
                const float ip = std::bit_cast<float>(C.impMaxBits[0].exchange(0)), iF = std::bit_cast<float>(C.impMaxBits[1].exchange(0));
                const float pImp = tb ? tb->pinchImp[bi] : 0.f, fImp = tb ? tb->fingerImp[bi] : 0.f;
                cap = fmt::format("points {} ({} with his hand copies), capped {} (re-capped {}), released {}, TOI {} + other events {} never written, pinch points {}, "
                                  "fingertip points {} | codes now: pinch {} ({:.0f} N -> {:.4f} N s / substep), fingertip {} ({:.1f} N -> {:.4f} N s) at a {:.3f} ms "
                                  "substep | the largest impulse / its cap: pinch {:.2f}, fingertip {:.2f}; reads above 1.005 x the cap {} of {}",
                                  pts, hp, cp, rc, rl, toi, oe, pp, fp, tb ? tb->pinchCode[bi] : 0, sd.s1fPinchN, pImp, tb ? tb->fingerCode[bi] : 0, sd.s1fFingerN, fImp,
                                  tb ? tb->dtSub[bi] * 1000.f : 0.f, pImp > 0.f ? ip / pImp : 0.f, fImp > 0.f ? iF / fImp : 0.f, ro, rn);
            }
            static constexpr const char* kRow[3] = { "n", "t1", "t2" };
            logger::info("HSB MASS STATS {:08X} '{}' {}: {} frames, the mass body touched {} (both his hands {}) | TIE worst {:.3f} u (shell {}), frames > 0.5 u {} | LEASH worst "
                         "overrun {:.3f} u (shell {}, row {}), shell-frames > 1 u {} | BOX offset max side {:.2f} / up {:.2f} / out {:.2f} u, frames at a row end {} / {} / "
                         "{}, worst overrun {:.3f} u | GRAV {} | sag now side {:+.2f} up {:+.2f} out {:+.2f} u | CAP {} | WC on the mass body {} fr, on the fit {} fr",
                         a_rig.actorId, a_rig.actorName, sd.def->side, sd.s1fFrames, sd.s1fTouchedFr, sd.s1fBothFr, sd.s1fTieMaxU, sd.s1fTieMaxI, sd.s1fTieOverFr,
                         sd.s1fLeashMaxU, sd.s1fLeashMaxI, sd.s1fLeashMaxA >= 0 ? kRow[sd.s1fLeashMaxA] : "-", sd.s1fLeashOverFr, sd.s1fBoxOffMax[0],
                         sd.s1fBoxOffMax[1], sd.s1fBoxOffMax[2], sd.s1fBoxEndFr[0], sd.s1fBoxEndFr[1], sd.s1fBoxEndFr[2], sd.s1fBoxOverMaxU,
                         sd.s1fWeight != 1 ? std::string("sbRealWeight 0 (today's gravity factor)")
                         : sd.s1fGStandOk ? fmt::format("real weight ON (g_stand cached at frame {}, tilt {:.1f} deg)", sd.s1fGStandFrame, sd.s1fGStandTiltDeg)
                                          : std::string("real weight WAITING - g_stand not cached (she has not stood upright since her build): weightless"),
                         sd.s1fSagU[0], sd.s1fSagU[1], sd.s1fSagU[2], cap, sd.s1fWcMassFr, sd.s1fWcFitFr);

            logger::info("HSB MASS SOFT STATS {:08X} '{}' {}: ties now base {:.3f} / middle {:.3f} / tip {:.3f} / nipple {:.3f} | root ties ({}): held {} fr, let go "
                         "{} fr (his hand at the breast), base now {:.3f} | live strength writes {} (refused {}) | mass jiggle x{:.2f} | (B64 NLB) touched-shell "
                         "tie {:.3f}: {} fr, {} shell-frames",
                         a_rig.actorId, a_rig.actorName, sd.def->side, sd.s1fTieStrNow[S1fRingBody(sd, 0)], sd.s1fTieStrNow[S1fRingBody(sd, 1)],
                         sd.s1fTieStrNow[S1fRingBody(sd, 2)], sd.s1fTieStrNow[0],
                         sd.s1fRootBuild >= 1 ? fmt::format("sbRootBuild {}, {} built", sd.s1fRootBuild, sd.s1fTally.rootMade) : std::string("none: sbRootBuild 0"),
                         sd.s1fRootHeldFr, sd.s1fRootOffFr, sd.s1fRootStrNow[S1fRingBody(sd, 0)], sd.s1fStrWrites, sd.s1fStrRefused,
                         ObjectHold::SbMassHzMult(), ObjectHold::SbTieTouchSet(), sd.nlbSetFr, sd.nlbSetShellFr);
            sd.s1fRootHeldFr = sd.s1fRootOffFr = sd.s1fStrWrites = sd.s1fStrRefused = 0;
            sd.nlbSetFr = sd.nlbSetShellFr = 0;
            sd.s1fTieMaxU = sd.s1fLeashMaxU = sd.s1fBoxOverMaxU = 0.f;
            sd.s1fTieMaxI = sd.s1fLeashMaxI = sd.s1fLeashMaxA = -1;
            sd.s1fTieOverFr = sd.s1fLeashOverFr = sd.s1fTouchedFr = sd.s1fBothFr = sd.s1fFrames = sd.s1fWcMassFr = sd.s1fWcFitFr = 0;
            for (int k = 0; k < 3; ++k) { sd.s1fBoxOffMax[k] = 0.f; sd.s1fBoxEndFr[k] = 0; }
        }
    }

    static void ClassicFrameLines(Rig& a_rig, bool a_statsNow) {
        const auto& tv = Tuning::Get();
        if (!a_statsNow || !ObjectHold::SbMassLogOn() || tv.log < 1.f) return;
        for (std::size_t s = 0; s < a_rig.sides.size() && s < 2; ++s) {
            auto& sd = a_rig.sides[s];
            if (!sd.cl) continue;
            const int bi = a_rig.slot * 2 + static_cast<int>(s);
            std::string cap = sd.clCaps ? "no table" : "off (sbClassicCaps 0)";
            if (sd.clCaps && bi >= 0 && bi < MassCap::kMaxBreasts) {
                auto&       C  = MassCap::g_cnt[bi];
                const auto* tb = MassCap::g_tab.load(std::memory_order_relaxed);
                const auto  pts = C.pts.exchange(0), hp = C.handPts.exchange(0), cp = C.capped.exchange(0), rc = C.recapped.exchange(0), rl = C.released.exchange(0);
                const auto  toi = C.toi.exchange(0), oe = C.otherEv.exchange(0), pp = C.pinchPts.exchange(0), fp = C.fingerPts.exchange(0);
                const auto  rn = C.ratioN.exchange(0), ro = C.ratioOver.exchange(0);
                const float ip = std::bit_cast<float>(C.impMaxBits[0].exchange(0)), iF = std::bit_cast<float>(C.impMaxBits[1].exchange(0));
                const float pImp = tb ? tb->pinchImp[bi] : 0.f, fImp = tb ? tb->fingerImp[bi] : 0.f;
                cap = fmt::format("points {} ({} with his hand copies), capped {} (re-capped {}), released {}, TOI {} + other events {} never written, pinch points {}, "
                                  "fingertip points {} | codes now: pinch {} ({:.0f} N -> {:.4f} N s / substep), fingertip {} ({:.1f} N -> {:.4f} N s) at a {:.3f} ms "
                                  "substep | the largest impulse / its cap: pinch {:.2f}, fingertip {:.2f}; reads above 1.005 x the cap {} of {}",
                                  pts, hp, cp, rc, rl, toi, oe, pp, fp, tb ? tb->pinchCode[bi] : 0, sd.clPinchN, pImp, tb ? tb->fingerCode[bi] : 0, sd.clFingerN, fImp,
                                  tb ? tb->dtSub[bi] * 1000.f : 0.f, pImp > 0.f ? ip / pImp : 0.f, fImp > 0.f ? iF / fImp : 0.f, ro, rn);
            }
            logger::info("HSB CLASSIC STATS {:08X} '{}' {}: {} frames, TIED (touched) {} fr - tie-on edges {}, let-go edges {}; today's core touched (listener) {} fr, "
                         "its zeta raised {} fr | ties {} at {:.3f} now (touched {:.3f} / free {:.3f}), strength writes {} (refused {}) | TIE worst untouched {:.3f} u / "
                         "touched {:.3f} u | BOX offset max side {:.2f} / up {:.2f} / out {:.2f} u, worst overrun {:.3f} u | SPRING-BACK after a let-go (30 frames): "
                         "core off its rest spot max {:.2f} u, its speed vs her anchor max {:.1f} u/s | CAP {}",
                         a_rig.actorId, a_rig.actorName, sd.def->side, sd.clFrames, sd.clOnFr, sd.clEdgeOn, sd.clEdgeOff, sd.clCoreFr, sd.clZetaFr, sd.clTally.tiesMade,
                         sd.clTieStrNow, ObjectHold::SbClassicTie(), ObjectHold::SbClassicTieFree(), sd.clWrites, sd.clRefused, sd.clTieErrFree, sd.clTieErrTouch,
                         sd.clBoxOffMax[0], sd.clBoxOffMax[1], sd.clBoxOffMax[2], sd.clBoxOverMaxU, sd.clBackDMax, sd.clBackVMax, cap);
            sd.clFrames = sd.clOnFr = sd.clEdgeOn = sd.clEdgeOff = sd.clWrites = sd.clRefused = sd.clCoreFr = sd.clZetaFr = 0;
            sd.clTieErrFree = sd.clTieErrTouch = sd.clBoxOverMaxU = sd.clBackDMax = sd.clBackVMax = 0.f;
            for (int k = 0; k < 3; ++k) sd.clBoxOffMax[k] = 0.f;
        }
    }

    __declspec(noinline) static void SoftWatch() {
        static bool  s_set = false;
        static float s_su = 0.f, s_sg = 0.f, s_sl = 0.f, s_st = 0.f;
        const float  su = ObjectHold::SbSoftUnder(), sg = ObjectHold::SbSoftGapS(), sl = ObjectHold::SbSoftLinkMult(), st = ObjectHold::SbSoftTip();
        if (s_set && su == s_su && sg == s_sg && sl == s_sl && st == s_st) return;
        const bool flip = s_set;
        s_set = true;
        s_su  = su;
        s_sg  = sg;
        s_sl  = sl;
        s_st  = st;
        logger::info("HSB SOFT: sbSoftUnder {:.2f}, sbSoftGapS {:.2f}, sbSoftLinkMult {:.2f}, sbSoftTip {:.2f} - {}", su, sg, sl, st,
                     su > 0.f ? "the bottom + under-arm shells (the region map) dent locally: a touched one leaves the shape fit (live, within sbFitTouchU), "
                                "a deeper gap to the inner shell there, softer ring links between two of them; top / inner / front untouched"
                              : "every shell as t1 (no soft region)");
        if (flip && !g_rigs.empty())
            ReleaseAll(true, "sbSoftUnder / sbSoftGapS / sbSoftLinkMult / sbSoftTip changed - every Havok breast is rebuilt with its new soft underside");
    }

    __declspec(noinline) static void CentreWatch() {
        static bool  s_set = false;
        static int   s_f   = 0;
        static float s_r = 0.f, s_g = 0.f, s_p = 0.f, s_k = 0.f;
        const int    f = ObjectHold::SbCentreFollow();
        const float  r = ObjectHold::SbCentreReachS(), g = ObjectHold::SbCentreSkinU();
        const float  p = ObjectHold::SbCentreProjS(), k = ObjectHold::SbCentreProjGain();
        if (s_set && f == s_f && r == s_r && g == s_g && p == s_p && k == s_k) return;
        const bool  flip = s_set;
        std::string what;
        if (flip) {
            if (f != s_f) what += fmt::format(" sbCentreFollow {} -> {};", s_f, f);
            if (r != s_r) what += fmt::format(" sbCentreReachS {:.3f} -> {:.3f};", s_r, r);
            if (p != s_p) what += fmt::format(" sbCentreProjS {:.3f} -> {:.3f};", s_p, p);
            if (k != s_k) what += fmt::format(" sbCentreProjGain {:.3f} -> {:.3f};", s_k, k);
            if (g != s_g) what += fmt::format(" sbCentreSkinU {:+.2f} -> {:+.2f};", s_g, g);
        }
        s_set = true;
        s_f   = f;
        s_r   = r;
        s_g   = g;
        s_p   = p;
        s_k   = k;
        logger::info("HSB CENTRE: sbCentreFollow {}, sbCentreReachS {:.3f}{}, sbCentreProjS {:.3f}, sbCentreProjGain {:.3f}, sbCentreSkinU {:+.2f} u - {}{}", f, r,
                     r < 0.05f ? " (no base)" : "", p, k, g,
                     f ? "her CENTRE breast collider (BreastColliderLower R / L) slides toward her nipple at every Havok-breast build by base + "
                         "sbCentreProjGain x (her depth S - sbCentreProjS x her breast height) when that is above 0 (base = where a straight poke from her "
                         "nipple meets it after sbCentreReachS x S; none below 0.05), solved in her BIND frame, never closer to her mound skin than "
                         "sbCentreSkinU; its size stays CapFix's (her breast height); the two back colliders untouched"
                       : "her centre breast collider stays where CapFix fits it (B60-4 s1)",
                     flip ? " | changed:" + what : std::string());
        if (flip && !g_rigs.empty()) {
            const std::string why = "the centre's knobs changed (" + what + " ) - every Havok breast is rebuilt and its centre solved again";
            ReleaseAll(true, why.c_str());
        }
    }

    __declspec(noinline) static void WcBreastRowsCompare() {
        constexpr float kRowsTolU = 0.25f, kRowsTolRU = 0.10f;
        for (auto& r : g_rigs) {
            if (!r->built || r->rowsLvl < 2) continue;
            auto* a = RE::TESForm::LookupByID<RE::Actor>(r->actorId);
            if (!a) continue;
            std::string why;

            bool fellBack = false, allPlaceable = true;
            int  sidesRows = 0;
            for (const auto& sd : r->sides) {
                if (!sd.wcRows || !sd.def) continue;
                ++sidesRows;
                if (sd.rowsN > 0) continue;
                fellBack = true;
                float bA[3][3]{}, bB[3][3]{}, bR[3]{}, wA[3][3]{}, wB[3][3]{}, wR[3]{};
                const int n  = WcBody::BreastRowsOf(a, sd.def->side, bA, bB, bR, wA, wB, wR, nullptr, nullptr, r->cloth == 0);
                bool      ok = n > 0;
                for (int q = 0; q < n && ok; ++q)
                    for (int c = 0; c < 3; ++c) ok = ok && std::isfinite(wA[q][c]) && std::isfinite(wB[q][c]) && std::isfinite(wR[q]) && wR[q] > 0.f;
                allPlaceable = allPlaceable && ok;
            }
            if (fellBack) {
                if (!(allPlaceable && sidesRows == static_cast<int>(r->sides.size()))) continue;
                why = "her rows can be placed now (her build had fallen back to wcBreastRows 1)";
            }
            for (const auto& sd : r->sides) {
                if (!why.empty()) break;
                if (!sd.wcRows || !sd.def || sd.rowsN <= 0) continue;
                float bA[3][3]{}, bB[3][3]{}, bR[3]{}, wA[3][3]{}, wB[3][3]{}, wR[3]{};
                const int n = WcBody::BreastRowsOf(a, sd.def->side, bA, bB, bR, wA, wB, wR, nullptr, nullptr, r->cloth == 0);
                if (n != sd.rowsN) { why = fmt::format("{}: {} row(s) -> {}", sd.def->side, sd.rowsN, n); break; }
                for (int q = 0; q < n && why.empty(); ++q) {
                    float dA = 0.f, dB = 0.f;
                    for (int c = 0; c < 3; ++c) {
                        dA += (bA[q][c] - sd.rowsA[q][c]) * (bA[q][c] - sd.rowsA[q][c]);
                        dB += (bB[q][c] - sd.rowsB[q][c]) * (bB[q][c] - sd.rowsB[q][c]);
                    }
                    if (std::sqrt(dA) > kRowsTolU || std::sqrt(dB) > kRowsTolU || std::fabs(bR[q] - sd.rowsR[q]) > kRowsTolRU)
                        why = fmt::format("{} row {}: r {:.2f} -> {:.2f} u, ends moved {:.2f} / {:.2f} u", sd.def->side, q, sd.rowsR[q], bR[q], std::sqrt(dA),
                                          std::sqrt(dB));
                }
                if (!why.empty()) break;
            }
            if (why.empty()) continue;
            if (Tuning::Get().log >= 1.f)
                logger::info("HSB {:08X} '{}': her breast rows changed ({}; her armour fit / breast group) - her breasts are rebuilt on her new rows", r->actorId,
                             r->actorName, why);
            RefitTeardown(*r, "her breast rows changed (wcBreastRows 2)", false);
        }
    }

    __declspec(noinline) static void CentreCompare() {
        if (ObjectHold::SbCentreFollow() != 1) return;
        constexpr float kCentreTolU = 0.05f;
        for (auto& rp : g_rigs) {
            Rig& r = *rp;
            if (!r.built || !(r.centreWait || r.centreHad[0] || r.centreHad[1])) continue;
            GrabDiag::CentrePreView pv;
            if (!GrabDiag::CentrePreSlide(r.actorId, pv)) continue;
            std::string why;
            for (int s = 0; s < 2 && why.empty(); ++s) {
                const char* sn = s ? "L" : "R";
                if (!pv.ok[s]) continue;
                if (!r.centreHad[s]) {
                    if (r.centreWait) why = fmt::format("{}: CapFix has dressed her now (her build had no fit of her centre collider to solve on)", sn);
                    continue;
                }
                float dm = 0.f;
                for (int k = 0; k < 3; ++k) {
                    dm = (std::max)(dm, std::fabs(pv.a[s][k] - r.centreA[s][k]));
                    dm = (std::max)(dm, std::fabs(pv.b[s][k] - r.centreB[s][k]));
                }
                dm = (std::max)(dm, std::fabs(pv.r[s] - r.centreR[s]));
                if (!(dm <= kCentreTolU))
                    why = fmt::format("{}: CapFix's fit of her centre collider moved {:.2f} u since her build (her group fit / scale; CapFix's tolerance {:.2f} u)", sn,
                                      dm, kCentreTolU);
            }

            if (why.empty() && (r.centreHad[0] || r.centreHad[1]) && ObjectHold::SbCentreProjGain() > 0.f && !(std::fabs(pv.cup - r.centreCup) <= kCentreTolU))
                why = fmt::format("her breast height (CapFix's cup) moved {:.2f} -> {:.2f} u since her build (the middle-ground rule reads it; tolerance {:.2f} u)",
                                  r.centreCup, pv.cup, kCentreTolU);
            if (why.empty()) continue;
            if (Tuning::Get().log >= 1.f)
                logger::info("HSB CENTRE {:08X} '{}': {} - her breasts are rebuilt in place and her centre's slide solved again", r.actorId, r.actorName, why);
            RefitTeardown(r, "her centre collider's CapFix fit changed (HSB CENTRE)", false);
        }
    }

    struct RefitCost {
        std::uint64_t checks{ 0 }, frames{ 0 }, nodes{ 0 }, resolved{ 0 }, unread{ 0 }, rebuilt{ 0 };
        int           nodesMax{ 0 }, womenMaxFrame{ 0 }, nodesMaxFrame{ 0 };
    };
    static RefitCost              g_refitCost;
    constexpr std::uint64_t       kRefitCostEveryN = 300;
    __declspec(noinline) static void LiveSkinCompare() {
        constexpr float kRefitTolU = 0.25f;
        const bool      say        = Tuning::Get().log >= 1.f;
        int             frameWomen = 0, frameNodes = 0;
        for (auto& rp : g_rigs) {
            Rig& r = *rp;
            if (!r.built || !r.refitGeo || (r.refitVert[0] < 0 && r.refitVert[1] < 0)) continue;
            auto* a = RE::TESForm::LookupByID<RE::Actor>(r.actorId);
            auto* root = a ? a->Get3D(false) : nullptr;
            if (!root || root != r.root3D) continue;
            float       now[2][3]{};
            std::string why;
            SkinMesh::ReadCost rc;
            const int   got = SkinMesh::ReadVertsOf(root, r.partClone.get(), r.refitGeo, r.refitVert, now, &why, &rc);
            ++frameWomen;
            frameNodes += rc.nodes;
            ++g_refitCost.checks;
            g_refitCost.nodes += static_cast<std::uint64_t>(rc.nodes);
            g_refitCost.resolved += static_cast<std::uint64_t>(rc.resolved);
            g_refitCost.nodesMax = (std::max)(g_refitCost.nodesMax, rc.nodes);
            if (!got) ++g_refitCost.unread;
            const bool  first = r.refitChecks++ == 0;
            if (first && say) {
                std::string sides;
                for (int s = 0; s < 2 && s < static_cast<int>(r.sides.size()); ++s)
                    sides += r.refitVert[s] < 0 ? fmt::format("{}{}: not on her live skin - not watched", s ? " | " : "", r.sides[s].def->side)
                                                : fmt::format("{}{}: nipple vertex {} at ({:.2f} {:.2f} {:.2f}), her depth S {:.2f} u", s ? " | " : "",
                                                              r.sides[s].def->side, r.refitVert[s], r.refitNip[s][0], r.refitNip[s][1], r.refitNip[s][2],
                                                              r.refitS[s]);
                logger::info("HSB REFIT WATCH {:08X} '{}': her breast was fitted on her LIVE skin '{}' (model space = her bind: only a morph moves it) - {} "
                             "| compared on the scan clock: a move > {:.2f} u rebuilds her on her live skin (OBody / RaceMenu changed it after the fit){}{}",
                             r.actorId, r.actorName, r.refitShape, sides, kRefitTolU, got ? "" : fmt::format(" | NOT READABLE right now: {}", why),
                             r.staleFit ? fmt::format(" | (B60-2 s4) her breast itself was fitted from her NAKED DISK RECORD (her live skin stale: DISKREAD miss "
                                                      "{:.2f} u at {}): the nipple above is where her STALE live skin has it - OBody's late update moves it",
                                                      r.staleMiss, r.staleLm)
                                        : std::string());
            }
            if (!got) {
                if (say && !first && !r.refitUnreadSaid)
                    logger::info("HSB REFIT WATCH {:08X} '{}': her fit shape '{}' cannot be read now ({}) - nothing compared until it can (said once per build)",
                                 r.actorId, r.actorName, r.refitShape, why);
                r.refitUnreadSaid = true;
                continue;
            }
            int   side = -1;
            float moved = 0.f, d[3]{};
            for (int s = 0; s < 2; ++s) {
                if (!(got & (1 << s)) || r.refitVert[s] < 0) continue;
                const float v[3] = { now[s][0] - r.refitNip[s][0], now[s][1] - r.refitNip[s][1], now[s][2] - r.refitNip[s][2] };
                const float m    = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
                if (std::isfinite(m) && m > moved) {
                    moved = m;
                    side  = s;
                    std::memcpy(d, v, sizeof(d));
                }
            }
            if (side < 0 || !(moved > kRefitTolU)) continue;
            if (say)
                logger::info("HSB REFIT {:08X} '{}' {}: her live nipple moved {:.2f} u since her build (model space dx {:+.2f} dy {:+.2f} dz {:+.2f}; her depth S at "
                             "the build {:.2f} u; tolerance {:.2f} u - a measurement, no timer) on '{}' after {} compare(s) - OBody / RaceMenu changed her skin "
                             "after the fit (e.g. OBody's clothed preset removed): her breasts are rebuilt on her live skin (the new HSB FIT / HOLD lines say "
                             "her new S)", r.actorId, r.actorName, side < static_cast<int>(r.sides.size()) ? r.sides[side].def->side : '?', moved, d[0], d[1],
                             d[2], r.refitS[side], kRefitTolU, r.refitShape, r.refitChecks);
            ++g_refitCost.rebuilt;
            RefitTeardown(r, "her live breast skin changed since her build (HSB REFIT)", false);
        }

        if (frameWomen > 0) {
            ++g_refitCost.frames;
            g_refitCost.womenMaxFrame = (std::max)(g_refitCost.womenMaxFrame, frameWomen);
            g_refitCost.nodesMaxFrame = (std::max)(g_refitCost.nodesMaxFrame, frameNodes);
        }
        if (g_refitCost.checks >= kRefitCostEveryN) {
            const RefitCost& k = g_refitCost;
            if (say)
                logger::info("HSB REFIT WATCH COST: the last {} compare(s) of a watched woman's live skin, on {} scan frame(s): {} node(s) of her 3D met "
                             "(each after its decal test) = {:.0f} per compare, the most {} in one compare; {} shape(s) resolved (its buffer checked "
                             "readable with VirtualQuery, its layout verified); {} not readable; {} rebuilt | the busiest scan frame: {} woman(women) "
                             "compared, {} node(s) met | counted, not timed - nothing changes",
                             k.checks, k.frames, k.nodes, static_cast<double>(k.nodes) / static_cast<double>(k.checks), k.nodesMax, k.resolved, k.unread,
                             k.rebuilt, k.womenMaxFrame, k.nodesMaxFrame);
            g_refitCost = RefitCost{};
        }
    }

    __declspec(noinline) static void StaleNotesDrain() {
        std::unordered_map<RE::FormID, bool> notes;
        {
            std::lock_guard lk(g_bodyChangedMx);
            notes.swap(g_skinStale);
        }
        const bool say = Tuning::Get().log >= 1.f;
        for (const auto& [id, stale] : notes) {
            Rig* r = FindRig(id);
            if (!r || !r->built) continue;
            if (!stale) {
                if (!r->staleFit) continue;
                if (say)
                    logger::info("HSB SKIN STALE {:08X} '{}': her live mesh agrees with her disk record again - her breast (fitted from the disk record) is rebuilt "
                                 "on her live skin", r->actorId, r->actorName);
                RefitTeardown(*r, "her live skin agrees with her disk record again (HSB SKIN STALE cleared)", true);
                continue;
            }
            if (ObjectHold::SbStaleSkinDisk() != 1 || r->staleFit) continue;
            GrabDiag::StaleSkinView v;
            if (!GrabDiag::ReShapeStaleSkin(id, v) || !v.stale || !v.pos) continue;
            float worst = -1.f;
            int   side  = -1;
            bool  shapeOk = r->refitGeo && _stricmp(r->refitShape.c_str(), v.shape) == 0;
            for (int s = 0; s < 2 && shapeOk; ++s) {
                const int vv = r->refitVert[s];
                if (vv < 0) continue;
                if (vv >= v.n || v.pos->size() < 3ull * static_cast<std::size_t>(vv) + 3) { shapeOk = false; break; }
                for (int k = 0; k < 3; ++k) {
                    const float e = std::abs(r->refitNip[s][k] - (*v.pos)[3ull * static_cast<std::size_t>(vv) + k]);
                    if (std::isfinite(e) && e > worst) { worst = e; side = s; }
                }
            }
            if (!shapeOk || side < 0) {
                if (say)
                    logger::info("HSB SKIN STALE {:08X} '{}': her live skin is stale (DISKREAD miss {:.2f} u at {}) but her breast's fit is not on her body file's "
                                 "shape '{}' (fitted on '{}', {}) - kept; her next fit decides", r->actorId, r->actorName, v.miss, v.lm, v.shape, r->refitShape,
                                 r->refitVert[0] < 0 && r->refitVert[1] < 0 ? "no side on her live skin" : "her nipple vertex is not in her disk record");
                continue;
            }
            if (worst > v.tol) {
                if (say)
                    logger::info("HSB SKIN STALE {:08X} '{}': her live skin is stale (DISKREAD miss {:.2f} u at {}) and her breast was fitted on it ({} nipple {:.2f} u "
                                 "off her naked disk record; the CHECK's tolerance {:.2f} u) -> rebuilt from her naked disk record", r->actorId, r->actorName, v.miss,
                                 v.lm, side < static_cast<int>(r->sides.size()) && r->sides[side].def ? r->sides[side].def->side : '?', worst, v.tol);
                RefitTeardown(*r, "her live skin is stale: her breast is refitted from her naked disk record (HSB SKIN STALE)", true);
            } else if (say)
                logger::info("HSB SKIN STALE {:08X} '{}': her live skin is stale now (DISKREAD miss {:.2f} u at {}) but her breast's fit already is her naked shape "
                             "(its nipple {:.4f} u off her naked disk record; the CHECK's tolerance {:.2f} u: fitted before OBody's key stuck) - kept, not rebuilt",
                             r->actorId, r->actorName, v.miss, v.lm, worst, v.tol);
        }
    }

    __declspec(noinline) static void StaleSkinWatch() {
        static int s_k = -1;
        const int  k   = ObjectHold::SbStaleSkinDisk();
        if (k == s_k) return;
        const bool flip = s_k >= 0;
        s_k = k;
        int n = 0;
        if (flip)
            for (auto& rp : g_rigs) {
                Rig& r = *rp;
                if (!r.built) continue;
                GrabDiag::StaleSkinView v;
                const bool staleNow = GrabDiag::ReShapeStaleSkin(r.actorId, v) && v.stale;
                if (!r.staleFit && !staleNow) continue;
                ++n;
                RefitTeardown(r, k ? "sbStaleSkinDisk 1 - her stale live skin: refitted from her naked disk record" : "sbStaleSkinDisk 0 - B59: refitted on her live skin",
                              true);
            }
        logger::info("HSB STALE SKIN: sbStaleSkinDisk {} - {}{}", k,
                     k ? "a CHECK miss on a naked chest = OBody's clothed key stuck on her live mesh: her Havok breast fits from her strictly-naked disk record "
                         "(PPB writes nothing to the game)"
                       : "B59: her Havok breast always fits on her live skin",
                     flip ? fmt::format(" | flipped: {} breast(s) rebuilt in place", n) : std::string());
    }

    static void OnFrameImpl(float a_dt, std::uint64_t a_frame) {
        g_frame = a_frame;

        static bool s_first = true;
        if (s_first || g_frame % 90 == 1) {
            const bool first = s_first;
            s_first = false;
            if (Tuning::MaybeReload(first)) ReleaseAll(true, "a tuning key that shapes the bodies changed - rebuilding");
            if (first) {
                if (Tuning::Get().sbTestItem >= 0.5f) LogTestItem();
                logger::info("HSB: PPB's Havok breast is {} (PPB_Options.ini bHavokBreast={}; sbEnabled {:g}, sbAuto {:g}, sbTestItem {:g})",
                             Ini::FeatureHavokBreast() ? "INSTALLED" : "OFF - not chosen in the installer", Ini::FeatureHavokBreast() ? 1 : 0,
                             Tuning::Get().sbEnabled, Tuning::Get().sbAuto, Tuning::Get().sbTestItem);
            }
        }

        {
            static bool s_pcwSet = false;
            static int  s_pcw    = 0;
            static bool s_game   = false;
            const int   pcw      = RigWorld::PcwLevel();
            const bool  game     = ObjectHold::PcwBreastGameOn();
            if (!s_pcwSet) {
                s_pcwSet = true;
                s_pcw    = pcw;
                s_game   = game;
            } else if (pcw != s_pcw || game != s_game) {
                const bool gameFlip = game != s_game;
                s_pcw  = pcw;
                s_game = game;
                if (Tuning::Get().sbWorld >= 1.5f && !g_rigs.empty())
                    ReleaseAll(true, gameFlip ? (game ? "the PCW goes off (pcwab's window, or its start check: the PCW CHECK lines) - every Havok breast is rebuilt in the game's world"
                                                      : "the PCW is on again (pcwab's window ended, or its start check passed) - every Havok breast is rebuilt where sbWorld and pcwOne say")
                                   : pcw == 2 ? "pcwOne 2 - every Havok breast is rebuilt in HER PCW, the ONE world her rigs live in too"
                                   : (pcw == 1 ? "pcwOne 1 - every Havok breast is rebuilt in HER PCW (the rig world host's world)"
                                               : "pcwOne 0 - every Havok breast is rebuilt in a private world of its own"));
            }
        }
        WcBreastPcwWatch();
        WcBreastRowsWatch();
        WcBreastFitWatch();
        HoldWatch();
        StaleSkinWatch();
        SoftWatch();
        CentreWatch();
        BreastModelWatch();
        ClassicWatch();
        BfwWatch();
        NipRodWatch();
        FirmNipSoftWatch();
        LayoutWatch();
        MassWatch();

        if (MassCap::g_tab.load(std::memory_order_relaxed))
            for (int bb = 0; bb < MassCap::kMaxBreasts; ++bb)
                MassCap::g_touchPrev[bb].store(MassCap::g_touchNow[bb].exchange(0, std::memory_order_relaxed), std::memory_order_relaxed);
        const auto& tv = Tuning::Get();
        const bool cw = tv.sbCollideWorld >= 0.5f, ca = tv.sbCollideActors >= 0.5f, co = tv.sbCollideOwn >= 0.5f, ch = tv.sbCollideHands >= 0.5f,
                   ci = g_benchOvr.on ? g_benchOvr.hair != 0 : tv.sbCollideHair >= 0.5f;
        const int  hr = g_benchOvr.on ? g_benchOvr.hairRatio : std::clamp(static_cast<int>(tv.sbHairRatio + 0.5f), 0, 2);
        const int  hs = g_benchOvr.on ? g_benchOvr.hairSplit : 0;

        const bool          cwh = tv.sbCollideWandHead >= 0.5f;
        const std::uint32_t pw  = ObjectHold::PlayerWandPart() & 0x1Fu, ph = ObjectHold::HeadBoxPart() & 0x1Fu;
        const bool ruleChanged = cw != g_colWorld.load(std::memory_order_relaxed) || ca != g_colActors.load(std::memory_order_relaxed) ||
                                 co != g_colOwn.load(std::memory_order_relaxed) || ch != g_colHands.load(std::memory_order_relaxed) ||
                                 ci != g_colHair.load(std::memory_order_relaxed) || hr != g_hairRatio.load(std::memory_order_relaxed) ||
                                 hs != g_hairSplit.load(std::memory_order_relaxed) || cwh != g_colWandHead.load(std::memory_order_relaxed) ||
                                 pw != g_partWand.load(std::memory_order_relaxed) || ph != g_partHead.load(std::memory_order_relaxed);
        g_colWandHead.store(cwh, std::memory_order_relaxed);
        g_partWand.store(pw, std::memory_order_relaxed);
        g_partHead.store(ph, std::memory_order_relaxed);
        g_hairSplit.store(hs, std::memory_order_relaxed);
        g_colWorld.store(cw, std::memory_order_relaxed);
        g_colActors.store(ca, std::memory_order_relaxed);
        g_colOwn.store(co, std::memory_order_relaxed);
        g_colHands.store(ch, std::memory_order_relaxed);
        g_colHair.store(ci, std::memory_order_relaxed);
        g_hairRatio.store(hr, std::memory_order_relaxed);

        const bool wcH = tv.sbWcHair >= 0.5f, wcC = tv.sbWcCloth >= 0.5f, wcCh = tv.sbWcChains >= 0.5f, shOA = tv.sbShellOwnArms >= 0.5f,
                   shOt = tv.sbShellOtherArms >= 0.5f,
                   shOU = tv.sbShellOwnUpperArms >= 0.5f;
        const int           wcSR = std::clamp(static_cast<int>(tv.sbWcSkipRows + 0.5f), 0, 8);
        std::uint32_t pgrp = HandBox::PlayerGroupLive() & 0xFFFFu;
        if (!pgrp) pgrp = PlayerGroupFromRagdoll() & 0xFFFFu;
        const bool wcChanged = wcH != g_wcHair.load(std::memory_order_relaxed) || wcC != g_wcCloth.load(std::memory_order_relaxed) ||
                               wcCh != g_wcChains.load(std::memory_order_relaxed) || shOA != g_shellOwnArms.load(std::memory_order_relaxed) ||
                               wcSR != g_wcSkipRows.load(std::memory_order_relaxed) || pgrp != g_playerGrp.load(std::memory_order_relaxed) ||
                               shOt != g_shellOtherArms.load(std::memory_order_relaxed) || shOU != g_shellOwnUpperArms.load(std::memory_order_relaxed);
        g_shellOtherArms.store(shOt, std::memory_order_relaxed);
        g_shellOwnUpperArms.store(shOU, std::memory_order_relaxed);
        g_wcHair.store(wcH, std::memory_order_relaxed);
        g_wcCloth.store(wcC, std::memory_order_relaxed);
        g_wcChains.store(wcCh, std::memory_order_relaxed);
        g_shellOwnArms.store(shOA, std::memory_order_relaxed);
        g_wcSkipRows.store(wcSR, std::memory_order_relaxed);
        g_playerGrp.store(pgrp, std::memory_order_relaxed);

        const bool trh = tv.sbTestRigHands >= 0.5f;
        const bool trhChanged = trh != g_testRigHands.load(std::memory_order_relaxed);
        g_testRigHands.store(trh, std::memory_order_relaxed);
        if (tv.sbWorld >= 1.5f && std::any_of(g_rigs.begin(), g_rigs.end(), [](const auto& r) { return r->priv != nullptr; }))
            PrivateWorld::Available(PrivateWorld::WorkerThreads(tv.sbPrivThreads), nullptr);
        const int hm = g_benchOvr.on ? g_benchOvr.halfMode : std::clamp(static_cast<int>(tv.collideEveryOther + 0.5f), 0, 2);
        const bool halfChanged = hm != g_halfMode.load(std::memory_order_relaxed);
        g_halfMode.store(hm, std::memory_order_relaxed);
        for (auto& r : g_rigs) {
            if (!r->built) continue;
            if (halfChanged && r->lod != 2) { RefilterRig(*r); continue; }
            const bool lr = tv.sbBreastVsBreast >= -0.5f ? tv.sbBreastVsBreast >= 0.5f : r->def->breastVsBreast;
            if (lr != g_slotLR[r->slot].load(std::memory_order_relaxed)) { g_slotLR[r->slot].store(lr, std::memory_order_relaxed); RefilterRig(*r); }
            else if (ruleChanged || (wcChanged && g_slotWorld[r->slot].load(std::memory_order_relaxed)) || (trhChanged && !r->trBodies.empty()))
                RefilterRig(*r);
        }
        PumpJobs();
        const bool shipped = Ini::FeatureHavokBreast();
        if (!shipped || tv.enabled < 0.5f || tv.sbEnabled < 0.5f) {
            if (!g_rigs.empty()) ReleaseAll(true, !shipped ? "PPB_Options.ini bHavokBreast=0" : (tv.enabled < 0.5f ? "enabled 0" : "sbEnabled 0"));
            {
                std::lock_guard lk(g_bodyChangedMx);
                g_bodyChanged.clear();
                g_skinStale.clear();
            }

            const auto everyOff = static_cast<std::uint64_t>((std::max)(1.f, tv.scanEveryFrames));
            if (!g_ourMarks.empty() && g_frame % everyOff == everyOff / 2) CleanupMarks();
            return;
        }

        if (g_hidden) {
            {
                std::unordered_set<RE::FormID> changed;
                {
                    std::lock_guard lk(g_bodyChangedMx);
                    changed.swap(g_bodyChanged);
                }
                for (const auto id : changed)
                    if (auto* r = FindRig(id)) r->hiddenFit = false;
                {
                    std::unordered_map<RE::FormID, bool> notes;
                    {
                        std::lock_guard lk(g_bodyChangedMx);
                        notes.swap(g_skinStale);
                    }
                    for (const auto& kv : notes)
                        if (auto* r = FindRig(kv.first)) r->hiddenFit = false;
                }
            }
            for (auto& r : g_rigs)
                if (r->built) {
                    r->hiddenFit = true;
                    r->hiddenGen = r->builtGen;
                    Teardown(*r, true, "hsb - the breast spheres are HIDDEN (console); her spine2 breast capsules stay", true);
                }
            const auto everyH = static_cast<std::uint64_t>((std::max)(1.f, tv.scanEveryFrames));
            if (g_frame % everyH == everyH / 2) Scan();
            return;
        }
        {
            std::unordered_set<RE::FormID> changed;
            {
                std::lock_guard lk(g_bodyChangedMx);
                changed.swap(g_bodyChanged);
            }
            for (const auto id : changed)
                if (auto* r = FindRig(id); r && r->built) {
                    if (tv.log >= 1.f)
                        logger::info("HSB {:08X} '{}': PPB re-measured her body (ReShape latch) - her breasts are rebuilt on her new skin", r->actorId, r->actorName);
                    RefitTeardown(*r, "PPB re-measured her body", true);
                }
        }
        StaleNotesDrain();
        const auto every = static_cast<std::uint64_t>((std::max)(1.f, tv.scanEveryFrames));
        BfwLandAll();
        if (g_frame % every == every / 2) Scan();
        if (g_frame % every == every / 4 && g_wcRowsNow >= 2) WcBreastRowsCompare();
        if (g_frame % every == every / 4) CentreCompare();
        if (g_frame % every == (3 * every) / 4) LiveSkinCompare();

        g_near.clear();
        g_highIds.clear();
        g_nearValid    = false;
        g_nearChildren = 0;
        if (tv.sbPrivCopies >= 0.5f && tv.sbShellOtherArms >= 0.5f &&
            std::any_of(g_rigs.begin(), g_rigs.end(), [](const auto& r) { return r->built && r->priv != nullptr; }))
            if (auto* pl = RE::ProcessLists::GetSingleton()) {

                std::vector<std::array<float, 3>> wearers;
                for (const auto& r : g_rigs)
                    if (r->built && r->priv && !r->sides.empty() && r->sides[0].node) {
                        const auto& t = r->sides[0].node->world.translate;
                        wearers.push_back({ t.x, t.y, t.z });
                    }
                const float reachU = (kCopyRangeM + kNpcArmReachM) / kSkyrimToHavok;
                const bool  gate   = tv.sbOtherArmsGate >= 0.5f;
                for (auto& h : pl->highActorHandles) {
                    auto ap = h.get();
                    auto* a = ap.get();
                    if (!a || a->IsPlayerRef()) continue;
                    if (GrabDiag::IsWerewolfActor(a)) continue;
                    g_highIds.insert(a->GetFormID());
                    if (a->IsDisabled() || !a->Get3D(false)) continue;
                    const auto p = a->GetPosition();
                    bool inReach = false;
                    for (const auto& w : wearers) {
                        const float d[3]{ p.x - w[0], p.y - w[1], p.z - w[2] };
                        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] <= reachU * reachU) { inReach = true; break; }
                    }
                    if (!inReach) continue;
                    if (a->IsChild() || PpbApi::IsExcludedActor(a)) { ++g_nearChildren; continue; }
                    NearActor na;
                    na.actor = ap;
                    na.id    = a->GetFormID();
                    na.pos[0] = p.x; na.pos[1] = p.y; na.pos[2] = p.z;
                    na.combat     = a->IsInCombat();
                    na.nonGeneric = gate && NonGeneric(a);
                    g_near.push_back(std::move(na));
                }
                g_nearValid = true;
            }

        for (auto& rp : g_rigs) {
            Rig& rig = *rp;
            if (!rig.built) continue;
            RE::Actor* actor = nullptr;
            const char* why  = nullptr;
            if (!StillValid(rig, actor, why)) { Teardown(rig, true, why); continue; }
            ++rig.frames;
            if (rig.priv && rig.scheduled) {
                const double us = PrivateWorld::StepUsOf(rig.priv);
                rig.privUsSum += us;
                rig.privUsMax = (std::max)(rig.privUsMax, us);
                ++rig.privN;

                if (rig.privSamples.size() < 8192) rig.privSamples.push_back(static_cast<float>(us));
                if (rig.joinSamples.size() < 8192) rig.joinSamples.push_back(static_cast<float>(g_frameJoinUs));
                rig.scheduled = false;
            }

            if (rig.ownerNode) {
                const auto owner = static_cast<std::uint16_t>(WordOfBodyOn(rig.ownerNode.get(), nullptr) >> 16);
                if (owner && owner != g_slotOwner[rig.slot].load(std::memory_order_relaxed)) {
                    g_slotOwner[rig.slot].store(owner, std::memory_order_relaxed);
                    RefilterRig(rig);
                    if (tv.log >= 1.f) logger::info("HSB {:08X}: her ragdoll group is now 0x{:04X} - breasts re-filtered", rig.actorId, owner);
                }
            }
            if (const std::uint32_t ageGen = AgeGuard::g_genHer.load(std::memory_order_acquire); ageGen != rig.ageGen) {
                rig.ageGen = ageGen;
                RefilterRig(rig);
            }

            {
                const bool q = g_benchOvr.on ? g_benchOvr.quarter != 0 : (tv.sbCombatQuarter >= 0.5f && actor->IsInCombat());
                if (q != rig.quarter) {
                    rig.quarter = q;
                    g_slotQuarter[rig.slot].store(q, std::memory_order_relaxed);
                    if (rig.lod != 2) RefilterRig(rig);
                    if (tv.log >= 1.f)
                        logger::info("HSB {:08X} '{}': {}{}", rig.actorId, rig.actorName, g_benchOvr.on ? "[hsbperf bench, not combat] " : "", q ? "IN COMBAT - quarter contacts (the core, the nipple and 6 of 24 outer capsules per breast; your hands still meet all)"
                                                                                           : "out of combat - contacts back");
                }
            }
            const auto& np = rig.sides[0].node->world.translate;
            const float pos[3] = { np.x, np.y, np.z };

            {
                float c[3] = { 0.f, 0.f, 0.f }, me[3];
                for (auto& sd : rig.sides) { c[0] += sd.node->world.translate.x; c[1] += sd.node->world.translate.y; c[2] += sd.node->world.translate.z; }
                for (float& x : c) x /= static_cast<float>(rig.sides.size());
                HmdPos(me);
                const float dist = Dist3(me, c);
                const int distLod = g_benchOvr.on ? g_benchOvr.lod : DistanceLod(rig, tv, dist);
                UpdateOcclusion(rig, actor, c, dist, a_dt, tv);
                const bool forced = g_benchOvr.on || ForceOf(tv) >= -0.5f;
                const bool occApplies = tv.occ >= 1.5f && tv.lod >= 0.5f && !forced;
                const bool heavy = !forced && HeavyFrozen(tv, rig.cloth);
                int want = occApplies ? (std::max)(distLod, rig.occLod) : distLod;
                if (heavy) want = 2;

                bool kept = false;
                const bool tenant = !kOneBreastLeaves && rig.one && (want == 2 || rig.lod == 2) && RigWorld::TenantAwake(rig.priv);
                if (tenant && want == 2) {
                    kept = true;
                    want = 0;
                    ++(forced ? rig.keptForced : (heavy ? rig.keptHeavy : ((occApplies && rig.occLod > distLod) ? rig.keptUnseen : rig.keptDist)));
                    if (forced) {
                        static bool s_said = false;
                        if (!s_said) {
                            s_said = true;
                            logger::warn("HSB {:08X} '{}': a forced FROZEN ({}) is NOT applied at pcwOne 2 while a tenant is awake in her "
                                         "world - her breast is kept awake for her rigs (in HER PCW her breast never sleeps on its own). "
                                         "With her rigs hosted and awake, hsbperf's FROZEN phase and hwlod / sbLodForce 2 measure an AWAKE "
                                         "breast (said once)", rig.actorId, rig.actorName, g_benchOvr.on ? "hsbperf bench" : "hwlod / sbLodForce");
                        }
                    }
                }
                if (want != rig.lod) {
                    if (want == rig.wantLod) ++rig.wantN;
                    else { rig.wantLod = want; rig.wantN = 1; }
                } else rig.wantN = 0;

                const bool wake  = tenant && rig.lod == 2;
                const bool guard = rig.wantN >= 3 || forced;
                if (want != rig.lod && (guard || wake)) {
                    std::string why = forced ? std::string(g_benchOvr.on ? "forced (hsbperf bench)" : "forced (hwlod / sbLodForce)")
                                    : heavy ? std::string("heavy armor on her chest")
                                    : (occApplies && rig.occLod > distLod) ? fmt::format("unseen for {:.1f}s", rig.occUnseenSec)
                                                                           : fmt::format("{:.0f}u from you", dist);

                    if (kept)
                        why = fmt::format("kept awake for her rigs (her own rule: {}) - pcwOne 2: in HER PCW her breast never sleeps on "
                                          "its own", why);

                    else if (wake && !guard)
                        why = fmt::format("woken at once for her rigs - a tenant is awake in HER PCW, so her own rule's 3 frames running "
                                          "were not waited for (her own rule says awake too: {}) - pcwOne 2: in HER PCW her breast never "
                                          "sleeps on its own", why);
                    rig.wantN = 0;
                    if (want == 2) Freeze(rig, why);
                    else if (rig.lod == 2) {
                        Thaw(rig, want, why);

                        if (!rig.built) continue;
                    } else {
                        rig.lod = want;
                        g_slotLod[rig.slot].store(static_cast<std::uint8_t>(want), std::memory_order_relaxed);
                        RefilterRig(rig);
                        if (tv.log >= 1.f) logger::info("HSB LOD {:08X}: {} ({})", rig.actorId, want == 0 ? "FULL" : "HALF - 12 of 24 outer capsules per breast meet only your hands", why);
                    }
                }

                if (kOneBreastLeaves && rig.lod == 2 && rig.out) DriveOutWc(rig, a_dt, Dist3(pos, rig.lastPos) > tv.snapDistU);
                if (rig.lod == 2) { std::memcpy(rig.lastPos, pos, sizeof(pos)); continue; }
            }

            if (Dist3(pos, rig.lastPos) > tv.snapDistU) { Reseat(rig, fmt::format("her chest jumped {:.0f}u in one frame", Dist3(pos, rig.lastPos)).c_str()); continue; }
            if (a_dt > 0.1f) { Reseat(rig, fmt::format("a {:.2f} s frame", a_dt).c_str()); continue; }
            if (tv.sbWrite >= 0.5f) WriteBones(rig);
            if (!rig.built) continue;
            if (a_dt > 1e-4f && !Drive(rig, a_dt, actor)) { Reseat(rig, "an anchor or World Collider pose / speed was not a number"); continue; }
            std::memcpy(rig.lastPos, pos, sizeof(pos));

            if (rig.oneCensusNow) {
                rig.oneCensusNow = false;
                if (tv.log >= 1.f) CensusLine(rig, "her breast's own copies");
            }

            for (auto& sdw : rig.sides)
                if (sdw.swPendOk) {
                    sdw.swPendOk = false;
                    if (tv.log >= 1.f) SweepLine(rig, sdw);
                }
            if (tv.log >= 1.f && tv.statsEveryFrames >= 1.f && rig.frames % static_cast<std::uint64_t>(tv.statsEveryFrames) == 0) Stats(rig);
            if (rig.s1fAny)
                S1fFrameLines(rig, tv.log >= 1.f && tv.statsEveryFrames >= 1.f && rig.frames % static_cast<std::uint64_t>(tv.statsEveryFrames) == 0);
            if (rig.clAny)
                ClassicFrameLines(rig, tv.log >= 1.f && tv.statsEveryFrames >= 1.f && rig.frames % static_cast<std::uint64_t>(tv.statsEveryFrames) == 0);
            if (rig.nrAny)
                NipRodFrameLines(rig, tv.log >= 1.f && tv.statsEveryFrames >= 1.f && rig.frames % static_cast<std::uint64_t>(tv.statsEveryFrames) == 0);
        }
        MassCapPublish();
    }

    namespace {
        struct BenchPhase {
            const char* name;
            const char* what;
            bool        hide;
            int         hair, hairRatio, halfMode, quarter, lod;
            int         hairSplit;
        };

        constexpr BenchPhase kBenchPhases[] = {
            { "FULL",       "today's breast, every contact on (the baseline)",                                 false, 1, 0, 0, 0, 0, 0 },
            { "HIDDEN",     "the breast spheres out of the world (the zero line)",                             true,  1, 0, 0, 0, 0, 0 },
            { "FROZEN",     "in the world, frozen at rest (no contacts, no solve)",                            false, 1, 0, 0, 0, 2, 0 },
            { "HAIR-OFF",   "no sphere meets hair",                                                            false, 0, 0, 0, 0, 0, 0 },
            { "HAIR-HALF",  "the nipple + 12 of 24 outer spheres meet hair (sbHairRatio 1); hands meet all",  false, 1, 1, 0, 0, 0, 0 },
            { "HAIR-QTR",   "the nipple + 6 of 24 outer spheres meet hair (sbHairRatio 2); hands meet all",   false, 1, 2, 0, 0, 0, 0 },
            { "CORE-NOHR",  "the CORE meets no hair; the 25 shell spheres keep today's hair rule",            false, 1, 0, 0, 0, 0, 1 },
            { "SHELL-NOHR", "the 25 SHELL spheres meet no hair; the core keeps hair",                         false, 1, 0, 0, 0, 0, 2 },
            { "BODY-HALF",  "12 of 24 outer spheres ignore her own body (sbCollideEveryOther 2)",             false, 1, 0, 2, 0, 0, 0 },
            { "HALF",       "12 of 24 outer spheres meet only your hands (the LOD half level)",               false, 1, 0, 0, 0, 1, 0 },
            { "QUARTER",    "18 of 24 outer spheres meet only your hands, 6 keep everything (combat quarter)", false, 1, 0, 0, 1, 0, 0 },
            { "FULL-2",     "the baseline again (the drift / noise check)",                                    false, 1, 0, 0, 0, 0, 0 },
        };
        constexpr int    kBenchN        = static_cast<int>(sizeof(kBenchPhases) / sizeof(kBenchPhases[0]));
        constexpr int    kBenchHidden   = 1;
        constexpr int    kFrameBuckets  = 400;
        constexpr double kFrameBucketMs = 0.25;

        struct BenchResult {
            bool               done{ false };
            double             seconds{ 0 };
            Diag::BenchNumbers d{};

            std::uint64_t      frames{ 0 };
            double             frameSumMs{ 0 }, frameMaxMs{ 0 };
            std::uint64_t      frameHist[kFrameBuckets + 1]{};
            int                hitches{ 0 };

            double             codeSumUs{ 0 }, codeMaxUs{ 0 };

            double             privSumUs{ 0 }, privMaxUs{ 0 }, joinSumUs{ 0 }, joinMaxUs{ 0 };

            std::uint64_t      pairs[7]{}, calls{ 0 };

            int                rigsStart{ 0 }, rigsEnd{ 0 }, rigsMin{ 1 << 20 }, frozenEnd{ 0 };
            float              nearestU{ 0 }, movedU{ 0 };
            int                paused{ 0 }, reseats{ 0 };
            bool               rigsLate{ false };
        };
        struct BenchState {
            bool          running{ false };
            int           phase{ 0 };
            bool          measuring{ false };
            double        phaseClock{ 0 }, measureClock{ 0 };
            double        settleS{ 3 }, measureS{ 15 };
            bool          savedHidden{ false };
            int           wearers{ 0 };
            std::string   who, started;
            float         hmd0[3]{};
            std::chrono::steady_clock::time_point last{};
            bool          haveLast{ false };
            std::uint64_t pairBase[7]{}, callBase{ 0 };
            int           reseatBase{ 0 };
            BenchResult   res[kBenchN];
        };
        BenchState g_bench;

        void BenchNotify(const std::string& a_msg) {
            auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
            if (!vm) return;
            auto* args = RE::MakeFunctionArguments(std::string(a_msg));
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
            vm->DispatchStaticCall("Debug", "Notification", args, cb);
            delete args;
        }

        int BenchCensus(int* a_frozen, float* a_nearest, int* a_reseats, std::string* a_who) {
            float me[3];
            HmdPos(me);
            int n = 0, frozen = 0, reseats = 0;
            float nearest = 0.f;
            for (const auto& r : g_rigs) {
                if (!r->built || r->sides.empty() || !r->sides[0].node) continue;
                const auto& t = r->sides[0].node->world.translate;
                const float c[3] = { t.x, t.y, t.z };
                const float d = Dist3(me, c);
                nearest = n == 0 ? d : (std::min)(nearest, d);
                ++n;
                frozen += r->lod == 2 ? 1 : 0;
                reseats += r->reseats;
                if (a_who)
                    *a_who += fmt::format("{}'{}' {:08X} ({:.0f}u = {:.1f} m, {})", a_who->empty() ? "" : ", ", r->actorName, r->actorId, d,
                                          d * 0.01428f, r->chain ? "3BA chain" : "lattice");
            }
            if (a_frozen) *a_frozen = frozen;
            if (a_nearest) *a_nearest = nearest;
            if (a_reseats) *a_reseats = reseats;
            return n;
        }

        void BenchApply(int a_phase) {
            const auto& p = kBenchPhases[a_phase];
            g_benchOvr.on        = true;
            g_benchOvr.hair      = p.hair;
            g_benchOvr.hairRatio = p.hairRatio;
            g_benchOvr.halfMode  = p.halfMode;
            g_benchOvr.quarter   = p.quarter;
            g_benchOvr.lod       = p.lod;
            g_benchOvr.hairSplit = p.hairSplit;
            g_hidden             = p.hide;
            auto& B = g_bench;
            B.phase        = a_phase;
            B.measuring    = false;
            B.phaseClock   = 0;
            B.measureClock = 0;
            logger::info("HSB BENCH phase {}/{} {}: {} - settling {:.0f} s, then measuring {:.0f} s", a_phase + 1, kBenchN, p.name, p.what,
                         B.settleS, B.measureS);
            BenchNotify(fmt::format("PPB bench {}/{}: {}", a_phase + 1, kBenchN, p.name));
        }

        void BenchWindowStart() {
            auto& B = g_bench;
            auto& r = B.res[B.phase];
            Diag::BenchWindowStart();
            for (int k = 0; k < 7; ++k) B.pairBase[k] = g_benchPair[k].load(std::memory_order_relaxed);
            B.callBase  = g_benchCalls.load(std::memory_order_relaxed);
            r.rigsStart = BenchCensus(nullptr, &r.nearestU, &B.reseatBase, nullptr);
            HmdPos(B.hmd0);
            B.measuring    = true;
            B.measureClock = 0;
        }
        void BenchWindowEnd() {
            auto& B = g_bench;
            auto& r = B.res[B.phase];
            Diag::BenchWindowRead(r.d);
            for (int k = 0; k < 7; ++k) r.pairs[k] = g_benchPair[k].load(std::memory_order_relaxed) - B.pairBase[k];
            r.calls = g_benchCalls.load(std::memory_order_relaxed) - B.callBase;
            int reseats = 0;
            r.rigsEnd = BenchCensus(&r.frozenEnd, nullptr, &reseats, nullptr);
            r.reseats = (std::max)(0, reseats - B.reseatBase);
            r.seconds = B.measureClock;
            r.done    = true;
            B.measuring = false;
        }

        double FrameP95(const BenchResult& r) {
            if (!r.frames) return 0.0;
            const auto target = static_cast<std::uint64_t>(static_cast<double>(r.frames) * 0.95);
            std::uint64_t acc = 0;
            for (int i = 0; i <= kFrameBuckets; ++i) {
                acc += r.frameHist[i];
                if (acc >= target) return i >= kFrameBuckets ? kFrameBuckets * kFrameBucketMs : (i + 1) * kFrameBucketMs;
            }
            return r.frameMaxMs;
        }

        double PhysPerFrame(const BenchResult& r) {
            const std::uint64_t f = r.d.frames ? r.d.frames : r.frames;
            return f ? r.d.meanMs * static_cast<double>(r.d.steps) / static_cast<double>(f) : 0.0;
        }
        double TwoStepPct(const BenchResult& r) {
            if (!r.d.frames) return 0.0;
            std::uint64_t two = 0;
            for (int i = 2; i < 6; ++i) two += r.d.spf[i];
            return 100.0 * static_cast<double>(two) / static_cast<double>(r.d.frames);
        }

        void BenchReport(const std::string& a_end) {
            const auto& B = g_bench;
            std::vector<std::string> L;
            L.push_back(fmt::format("==================== PPB hsbperf - THE HAVOK BREAST BENCH - {} - {} ====================", B.started, a_end));
            L.push_back(fmt::format("PPB.dll compiled {} {} | {} wearer(s) at the start: {}", __DATE__, __TIME__, B.wearers, B.who));
            L.push_back(fmt::format("each phase: settle {:.0f} s + measure {:.0f} s (paused frames skipped). A Havok 'step' = one hkpWorld step "
                                    "(0xDFB722: EVERY Havok body in the cell, not only ours) - the breast's cost is a phase MINUS HIDDEN.",
                                    B.settleS, B.measureS));

            if (Tuning::Get().sbWorld >= 1.5f)
                L.push_back("sbWorld 2 = T3, THE PRIVATE WORLD: the shells + core + bars step in each wearer's OWN Havok world on PPB's worker threads - the "
                            "'Havok step' columns are the GAME's world only (its World Colliders); the private steps + the frame's wait for them are in "
                            "the PRIVATE table below");
            L.push_back(Tuning::Get().sbWorld >= 0.5f
                            ? fmt::format("sbWorld 1 = T2, THE WORLD COLLIDER (sbWcShape {:g}, sbWcScale {:g}; T3b: a FOLLOWER that meets the Havok rigs only): "
                                          "the shells + core meet only the player + her arms + other actors' forearms / hands - in the pair table below 'hair' "
                                          "is the WORLD COLLIDER's hair + cloth, 'world' its VRCD chain links + the shells' plain held clutter, 'actors' and "
                                          "'herbody' the shells' (the player's body / other actors' forearms / hands; her forearms / hands / upper arms); "
                                          "'corehr' must read 0",
                                          Tuning::Get().sbWcShape, Tuning::Get().sbWcScale)
                            : std::string("sbWorld 0 = today's breast (no World Collider)"));
            L.push_back("phase      | Havok step ms: mean    p50    p95    p99    max | phys ms/frame | 2+ steps % | frame ms: mean    p95    max hitch "
                        "| breast code us/frame (max) | seconds");
            for (int i = 0; i < kBenchN; ++i) {
                const auto& r = B.res[i];
                if (!r.done) { L.push_back(fmt::format("{:<10} | not measured", kBenchPhases[i].name)); continue; }
                const double fm = r.frames ? r.frameSumMs / static_cast<double>(r.frames) : 0.0;
                const double cu = r.frames ? r.codeSumUs / static_cast<double>(r.frames) : 0.0;
                L.push_back(fmt::format("{:<10} |              {:6.3f} {:6.2f} {:6.2f} {:6.2f} {:6.2f} |        {:6.3f} |     {:6.1f} |       {:6.2f} {:6.2f} {:6.1f} {:5d} "
                                        "|        {:7.1f} ({:7.0f}) | {:5.1f}",
                                        kBenchPhases[i].name, r.d.meanMs, r.d.p50, r.d.p95, r.d.p99, r.d.maxMs, PhysPerFrame(r), TwoStepPct(r), fm,
                                        FrameP95(r), r.frameMaxMs, r.hitches, cu, r.codeMaxUs, r.seconds));
            }
            L.push_back("phase      | Havok contacts per s: points    new  added removed dropped | breast filter ADMITTED per s: world actors herbody  hands   hair breast "
                        "corehr | calls/s | conditions   (hair = hair x the 25 shell spheres, corehr = hair x the core)");
            for (int i = 0; i < kBenchN; ++i) {
                const auto& r = B.res[i];
                if (!r.done) continue;
                const double s = (std::max)(r.seconds, 1e-3);
                std::string f = fmt::format("rigs {}->{}", r.rigsStart, r.rigsEnd);
                if (!kBenchPhases[i].hide && r.rigsMin < r.rigsStart) f += fmt::format(" (min {}: a rig was rebuilt or lost mid-window)", r.rigsMin);
                if (r.frozenEnd) f += fmt::format(", {} frozen", r.frozenEnd);
                f += fmt::format(", nearest {:.0f}u", r.nearestU);
                if (r.movedU > 40.f) f += fmt::format(", !! YOU MOVED {:.0f}u", r.movedU);
                if (r.hitches) f += fmt::format(", {} hitch(es)", r.hitches);
                if (r.paused) f += fmt::format(", {} paused frames skipped", r.paused);
                if (r.reseats) f += fmt::format(", {} reseat(s)", r.reseats);
                if (r.rigsLate) f += ", !! the rigs were not all back after the settle (+10 s)";
                L.push_back(fmt::format("{:<10} |                     {:7.0f} {:6.0f} {:6.1f} {:7.1f} {:7.1f} |                              {:6.0f} {:6.0f}  {:6.0f} {:6.0f} "
                                        "{:6.0f} {:6.0f} {:6.0f} | {:7.0f} | {}",
                                        kBenchPhases[i].name, r.d.contactPoints / s, r.d.newPoints / s, r.d.added / s, r.d.removed / s, r.d.dropped / s,
                                        r.pairs[0] / s, r.pairs[1] / s, r.pairs[2] / s, r.pairs[3] / s, r.pairs[4] / s, r.pairs[5] / s, r.pairs[6] / s,
                                        r.calls / s, f));
            }
            if (Tuning::Get().sbWorld >= 1.5f) {
                L.push_back("phase      | PRIVATE worlds: step us/frame (all worlds) mean    max | the frame waited for the workers us mean    max");
                for (int i = 0; i < kBenchN; ++i) {
                    const auto& r = B.res[i];
                    if (!r.done) continue;
                    const double n = static_cast<double>((std::max)(r.frames, std::uint64_t{ 1 }));
                    L.push_back(fmt::format("{:<10} |                                     {:7.0f} {:6.0f} |                                  {:7.1f} {:6.0f}",
                                            kBenchPhases[i].name, r.privSumUs / n, r.privMaxUs, r.joinSumUs / n, r.joinMaxUs));
                }
            }
            const auto& z  = B.res[kBenchHidden];
            const auto& f0 = B.res[0];
            if (z.done && f0.done) {
                const double w    = static_cast<double>((std::max)(1, B.wearers));
                const double full = PhysPerFrame(f0) - PhysPerFrame(z);

                const double fullStep = f0.d.meanMs - z.d.meanMs;
                L.push_back(fmt::format("THE BREAST'S COST vs HIDDEN (the zero line) - FULL costs {:+.3f} ms per Havok step (= {:+.3f} per wearer; the steadier "
                                        "number) and {:+.3f} ms of physics per frame ({:+.3f} per wearer):",
                                        fullStep, fullStep / w, full, full / w));
                for (int i = 0; i < kBenchN; ++i) {
                    if (i == kBenchHidden || !B.res[i].done) continue;
                    const auto& r = B.res[i];
                    const double c  = PhysPerFrame(r) - PhysPerFrame(z);
                    const double cs = r.d.meanMs - z.d.meanMs;
                    L.push_back(fmt::format("  {:<10} step mean {:+.3f} ms | {} | per frame {:+.3f} ms ({:+.3f} per wearer){}", kBenchPhases[i].name, cs,
                                            fullStep > 0.01 ? fmt::format("keeps {:3.0f} % of FULL's cost per step (saves {:3.0f} %)", 100.0 * cs / fullStep,
                                                                          100.0 * (1.0 - cs / fullStep))
                                                            : std::string("FULL's step cost is too small to compare"),
                                            c, c / w,
                                            full > 0.01 ? fmt::format(" = {:.0f} % of FULL's per-frame cost", 100.0 * c / full) : std::string()));
                }
                if (B.res[kBenchN - 1].done) {
                    const auto&  f2        = B.res[kBenchN - 1];
                    const double drift     = PhysPerFrame(f2) - PhysPerFrame(f0);
                    const double driftStep = f2.d.meanMs - f0.d.meanMs;
                    L.push_back(fmt::format("NOISE: FULL-2 minus FULL = {:+.3f} ms per step ({:.0f} % of FULL's step cost) | {:+.3f} ms/frame ({:.0f} % of FULL's "
                                            "per-frame cost) - a saving smaller than this is noise, not a result",
                                            driftStep, fullStep > 0.01 ? 100.0 * std::abs(driftStep) / fullStep : 0.0, drift,
                                            full > 0.01 ? 100.0 * std::abs(drift) / full : 0.0));
                }
            }
            L.push_back("CSV,phase,seconds,steps,frames,stepMean,stepP50,stepP95,stepP99,stepMax,physPerFrame,twoStepPct,frameMean,frameP95,frameMax,hitches,"
                        "codeUs,contactPts_s,newPts_s,added_s,removed_s,dropped_s,world_s,actors_s,herbody_s,hands_s,hair_s,breast_s,calls_s,rigsStart,rigsEnd,movedU,"
                        "corehair_s");
            for (int i = 0; i < kBenchN; ++i) {
                const auto& r = B.res[i];
                if (!r.done) continue;
                const double s = (std::max)(r.seconds, 1e-3);
                L.push_back(fmt::format("CSV,{},{:.2f},{},{},{:.4f},{:.3f},{:.3f},{:.3f},{:.3f},{:.4f},{:.2f},{:.3f},{:.3f},{:.2f},{},{:.1f},{:.1f},{:.1f},{:.2f},{:.2f},"
                                        "{:.2f},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f},{},{},{:.0f},{:.1f}",
                                        kBenchPhases[i].name, r.seconds, r.d.steps, r.d.frames, r.d.meanMs, r.d.p50, r.d.p95, r.d.p99, r.d.maxMs,
                                        PhysPerFrame(r), TwoStepPct(r), r.frames ? r.frameSumMs / static_cast<double>(r.frames) : 0.0, FrameP95(r),
                                        r.frameMaxMs, r.hitches, r.frames ? r.codeSumUs / static_cast<double>(r.frames) : 0.0, r.d.contactPoints / s,
                                        r.d.newPoints / s, r.d.added / s, r.d.removed / s, r.d.dropped / s, r.pairs[0] / s, r.pairs[1] / s,
                                        r.pairs[2] / s, r.pairs[3] / s, r.pairs[4] / s, r.pairs[5] / s, r.calls / s, r.rigsStart, r.rigsEnd, r.movedU,
                                        r.pairs[6] / s));
            }
            L.push_back("==================== end of the bench ====================");
            for (const auto& s : L) logger::info("HSB BENCH {}", s);
            if (auto dir = SKSE::log::log_directory()) {
                const auto path = *dir / "PPB_bench.log";
                std::ofstream f(path, std::ios::app);
                if (f) {
                    for (const auto& s : L) f << s << '\n';
                    f << '\n';
                    logger::info("HSB BENCH: appended to {}", path.string());
                } else logger::warn("HSB BENCH: could not open {} - the results are in PPB.log only", path.string());
            }
        }

        void BenchStop(const std::string& a_end, bool a_report) {
            auto& B = g_bench;
            if (!B.running) return;
            B.measuring = false;
            g_benchCount.store(false, std::memory_order_relaxed);
            Diag::BenchDisarm();
            g_benchOvr = BenchOverride{};
            g_hidden   = B.savedHidden;
            B.running  = false;
            if (a_report) BenchReport(a_end);
            logger::info("HSB BENCH {} - every forced state is back to the tuning file's (hidden {})", a_end, g_hidden ? "yes" : "no");
        }
        void BenchAbort(const char* a_why, bool a_notify) {
            if (!g_bench.running) return;
            BenchStop(fmt::format("ABORTED ({})", a_why), true);
            if (a_notify) BenchNotify("PPB bench stopped - partial results in PPB_bench.log");
        }

        bool BenchStart(std::string& a_msg) {
            const auto& tv = Tuning::Get();
            if (tv.enabled < 0.5f || tv.sbEnabled < 0.5f) {
                a_msg = "PPB hsbperf: the Havok breast is switched off (enabled / sbEnabled 0) - nothing to measure.";
                return false;
            }
            if (g_hidden) {
                a_msg = "PPB hsbperf: the breast spheres are HIDDEN ('hsb') - type 'hsb' to show them, then 'hsbperf'.";
                return false;
            }
            std::string who;
            const int n = BenchCensus(nullptr, nullptr, nullptr, &who);
            if (n == 0) {
                a_msg = "PPB hsbperf: no Havok breast is built right now - stand near a wearer, look at her, then 'hsbperf'.";
                return false;
            }
            if (!Diag::BenchArm()) {
                a_msg = "PPB hsbperf: the console 'perf' is armed - type 'perf' to finish it first, then 'hsbperf'.";
                return false;
            }
            auto& B = g_bench;
            B             = BenchState{};
            B.running     = true;
            B.wearers     = n;
            B.who         = who;
            B.settleS     = std::clamp(static_cast<double>(tv.sbBenchSettleS), 1.0, 20.0);
            B.measureS    = std::clamp(static_cast<double>(tv.sbBenchSeconds), 5.0, 120.0);
            B.savedHidden = g_hidden;
            {
                char ts[32] = {};
                const std::time_t t = std::time(nullptr);
                std::tm lt{};
                localtime_s(&lt, &t);
                std::strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &lt);
                B.started = ts;
            }
            g_benchCount.store(true, std::memory_order_relaxed);
            const double total = kBenchN * (B.settleS + B.measureS);
            logger::info("HSB BENCH STARTED {}: {} phases x ({:.0f} s settle + {:.0f} s measure) = about {:.1f} min; {} wearer(s): {}", B.started,
                         kBenchN, B.settleS, B.measureS, total / 60.0, n, who);
            BenchApply(0);
            a_msg = fmt::format("PPB hsbperf STARTED: {} phases, about {:.0f} min. Stand still 1-2 m from her, keep her in view, hands away from her. "
                                "'hsbperf' again = stop. Results: PPB_bench.log",
                                kBenchN, std::ceil(total / 60.0));
            return true;
        }

        void BenchTick() {
            auto& B = g_bench;
            if (!B.running) return;
            {
                const auto& tv = Tuning::Get();
                if (tv.enabled < 0.5f || tv.sbEnabled < 0.5f) { BenchAbort("the Havok breast was switched off", true); return; }
            }
            const auto   now     = std::chrono::steady_clock::now();
            const bool   had     = B.haveLast;
            const double frameMs = had ? std::chrono::duration<double, std::milli>(now - B.last).count() : 0.0;
            B.last     = now;
            B.haveLast = true;
            if (auto* ui = RE::UI::GetSingleton(); ui && ui->GameIsPaused()) {
                if (B.measuring) ++B.res[B.phase].paused;
                B.haveLast = false;
                return;
            }
            if (!had) return;
            const double dt = (std::min)(frameMs, 250.0) / 1000.0;
            B.phaseClock += dt;
            auto& r = B.res[B.phase];
            if (!B.measuring) {
                const bool rigsBack = kBenchPhases[B.phase].hide || BenchCensus(nullptr, nullptr, nullptr, nullptr) >= B.wearers;
                if (B.phaseClock >= B.settleS && (rigsBack || B.phaseClock >= B.settleS + 10.0)) {
                    r.rigsLate = !rigsBack;
                    BenchWindowStart();
                }
                return;
            }
            B.measureClock += dt;
            ++r.frames;
            r.frameSumMs += frameMs;
            r.frameMaxMs = (std::max)(r.frameMaxMs, frameMs);
            ++r.frameHist[std::clamp(static_cast<int>(frameMs / kFrameBucketMs), 0, kFrameBuckets)];
            if (frameMs > 50.0) ++r.hitches;
            float me[3];
            HmdPos(me);
            r.movedU  = (std::max)(r.movedU, Dist3(me, B.hmd0));
            r.rigsMin = (std::min)(r.rigsMin, BenchCensus(nullptr, nullptr, nullptr, nullptr));
            if (B.measureClock < B.measureS) return;
            BenchWindowEnd();
            {
                const double s = (std::max)(r.seconds, 1e-3);
                logger::info("HSB BENCH {} measured: Havok step mean {:.3f} ms (p95 {:.2f}), physics {:.3f} ms/frame, frame {:.2f} ms, breast code "
                             "{:.1f} us/frame, admitted per s: hair x shell {:.0f} hair x core {:.0f} her-body {:.0f} hands {:.0f} ({} frames, {:.1f} s, "
                             "rigs {}->{})",
                             kBenchPhases[B.phase].name, r.d.meanMs, r.d.p95, PhysPerFrame(r), r.frames ? r.frameSumMs / static_cast<double>(r.frames) : 0.0,
                             r.frames ? r.codeSumUs / static_cast<double>(r.frames) : 0.0, r.pairs[4] / s, r.pairs[6] / s, r.pairs[2] / s, r.pairs[3] / s,
                             r.frames, r.seconds, r.rigsStart, r.rigsEnd);
            }
            if (B.phase + 1 >= kBenchN) {
                BenchStop("FINISHED", true);
                BenchNotify("PPB bench done - results in PPB_bench.log");
            } else BenchApply(B.phase + 1);
        }
    }

    void BenchToggle(char* a_out, std::size_t a_outSz) {
        std::string msg;
        if (g_bench.running) {
            BenchStop("STOPPED by 'hsbperf' (partial)", true);
            msg = "PPB hsbperf STOPPED - the phases measured so far are in PPB_bench.log; everything the bench forced is back.";
        } else BenchStart(msg);
        logger::info("HSB BENCH: {}", msg);
        if (a_out && a_outSz) std::snprintf(a_out, a_outSz, "%s", msg.c_str());
        else BenchNotify(msg);
    }
    bool BenchRunning() { return g_bench.running; }

    void OnFrame(float a_dt, std::uint64_t a_frame, bool a_deferStart, const double* a_joinedUs) {

        const double joinUs = a_joinedUs ? *a_joinedUs : PrivateWorld::JoinAll();
        g_frameJoinUs = joinUs;
        BenchTick();
        const bool timed = g_bench.running && g_bench.measuring;
        double privUs = 0.0;
        for (const auto& r : g_rigs)
            if (r->priv && r->scheduled) privUs += PrivateWorld::StepUsOf(r->priv);
        const auto t0    = std::chrono::steady_clock::now();
        OnFrameImpl(a_dt, a_frame);
        if (timed && g_bench.running && g_bench.measuring) {
            const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            auto& r = g_bench.res[g_bench.phase];
            r.codeSumUs += us;
            r.codeMaxUs = (std::max)(r.codeMaxUs, us);
            r.privSumUs += privUs;
            r.privMaxUs = (std::max)(r.privMaxUs, privUs);
            r.joinSumUs += joinUs;
            r.joinMaxUs = (std::max)(r.joinMaxUs, joinUs);
        }

        static float s_benchNow = -1.f;
        const float  bn         = Tuning::Get().sbBenchNow;
        if (s_benchNow < -0.5f) s_benchNow = bn;
        else if (bn != s_benchNow) {
            const bool up = bn >= 0.5f && s_benchNow < 0.5f;
            s_benchNow = bn;
            if (up && !g_bench.running) BenchToggle(nullptr, 0);
        }

        g_near.clear();
        g_nearValid = false;

        if (!a_deferStart) PrivateWorld::StartAll();
    }

    double LastJoinUs() { return g_frameJoinUs; }

    namespace {
        template <bool kCount>
        inline void Count(std::atomic<std::uint32_t>& a_c) {
            if constexpr (kCount) a_c.fetch_add(1, std::memory_order_relaxed);
        }
        template <bool kCount>
        inline void BenchK(int a_kind) {
            if constexpr (kCount) BenchPair(a_kind);
        }
    }
    template <bool kCount>
    static Result FilterImpl(std::uint32_t a_infoA, std::uint32_t a_infoB) {
        int sa = -1, da = 0, ba = 0, sb = -1, db = 0, bb = 0;
        const bool oa = Decode(a_infoA, sa, da, ba);
        const bool ob = Decode(a_infoB, sb, db, bb);
        if (!oa && !ob) return Result::Continue;
        if constexpr (kCount)
            if (g_benchCount.load(std::memory_order_relaxed)) g_benchCalls.fetch_add(1, std::memory_order_relaxed);

        if (oa && ba < kBodies && ((g_slotOff[sa].load(std::memory_order_relaxed) >> ba) & 1u)) return Result::Ignore;
        if (ob && bb < kBodies && ((g_slotOff[sb].load(std::memory_order_relaxed) >> bb) & 1u)) return Result::Ignore;
        if (oa && ob) {

            if (ba == kWcBody || bb == kWcBody) return Result::Ignore;
            if (IsStrutAt(sa, ba) || IsStrutAt(sb, bb)) return Result::Ignore;

            if (ba == kCore || bb == kCore) return Result::Ignore;
            if ((DroppedAt(sa, ba) == 1) || (DroppedAt(sb, bb) == 1)) return Result::Ignore;
            if (sa != sb) {

                if (g_slotWorld[sa].load(std::memory_order_relaxed) || g_slotWorld[sb].load(std::memory_order_relaxed)) return Result::Ignore;
                if (!g_colActors.load(std::memory_order_relaxed)) return Result::Ignore;
                Count<kCount>(g_pairActors[sa]);
                BenchK<kCount>(1);
                return Result::Collide;
            }
            if (da == db) {
                if (!g_slotSame[sa].load(std::memory_order_relaxed)) return Result::Ignore;
                BenchK<kCount>(5);
                return Result::Collide;
            }
            if (!g_slotLR[sa].load(std::memory_order_relaxed)) return Result::Ignore;
            Count<kCount>(g_pairBreast[sa]);
            BenchK<kCount>(5);
            return Result::Collide;
        }
        const std::uint32_t other = oa ? a_infoB : a_infoA;
        const int slot = oa ? sa : sb;

        if (AgeGuard::HerNever(other, g_slotOwner[slot].load(std::memory_order_relaxed))) return Result::Ignore;
        if ((oa ? ba : bb) == kWcBody) {

            if (other & 0x4000u) return Result::Ignore;
            const std::uint32_t layer = other & 0x7F;
            if (layer == kLayerHiggs) {
                const std::uint32_t part = (other >> 8) & 0x1F;
                if (part != 23 && part != 26) return Result::Ignore;

                if (!(part == 23 ? g_wcHair : g_wcCloth).load(std::memory_order_relaxed)) return Result::Ignore;
                if (static_cast<int>((other >> 16) & 7u) < g_wcSkipRows.load(std::memory_order_relaxed)) return Result::Ignore;
                Count<kCount>(g_pairWc[slot][part == 23 ? 0 : 1]);
                BenchK<kCount>(4);
                return Result::Collide;
            }
            if ((layer == 4 || layer == 5 || layer == 10) && (other & 0x8000u)) {
                if (!g_wcChains.load(std::memory_order_relaxed)) return Result::Ignore;
                Count<kCount>(g_pairWc[slot][2]);
                BenchK<kCount>(0);
                return Result::Collide;
            }
            return Result::Ignore;
        }

        const bool t2 = g_slotWorld[slot].load(std::memory_order_relaxed);
        if (IsStrutAt(slot, oa ? ba : bb)) {
            if ((other & 0x4000u) || (other & 0x7F) != kLayerHiggs || !g_colHands.load(std::memory_order_relaxed)) return Result::Ignore;
            const std::uint32_t part = (other >> 8) & 0x1F;
            if (part < 2 || part > 6) return Result::Ignore;
            Count<kCount>(g_pairHands[slot]);
            BenchK<kCount>(3);
            return Result::Collide;
        }
        if ((oa ? ba : bb) == kCore) {

            if ((other & 0x4000u) || (other & 0x7F) != kLayerHiggs) return Result::Ignore;
            const std::uint32_t part = (other >> 8) & 0x1F;
            if (part >= 2 && part <= 6) {
                if (!g_colHands.load(std::memory_order_relaxed)) return Result::Ignore;
                Count<kCount>(g_pairHands[slot]);
                BenchK<kCount>(3);
                return Result::Collide;
            }
            if (IsWandOrHead(part)) {
                if (!g_colWandHead.load(std::memory_order_relaxed)) return Result::Ignore;
                Count<kCount>(g_pairHands[slot]);
                BenchK<kCount>(3);
                return Result::Collide;
            }
            if (part == 23) {

                if (t2 || !g_colHair.load(std::memory_order_relaxed) || g_hairSplit.load(std::memory_order_relaxed) == 1) return Result::Ignore;
                Count<kCount>(g_pairHair[slot]);
                BenchK<kCount>(6);
                return Result::Collide;
            }
            return Result::Ignore;
        }
        const int drop = DroppedAt(slot, oa ? ba : bb);

        if (other & 0x4000u) return Result::Ignore;
        switch (other & 0x7F) {
        case 1: case 2: case 3: case 4: case 5: case 9: case 10: case 13: case 14: case 19: case 20: case 26: case 28:

            if (t2) {
                const std::uint32_t layer = other & 0x7F;
                if ((layer != 4 && layer != 5 && layer != 10) || (other & 0x8000u)) return Result::Ignore;
            }
            if (drop == 1 || !g_colWorld.load(std::memory_order_relaxed)) return Result::Ignore;
            Count<kCount>(g_pairWorld[slot]);
            BenchK<kCount>(0);
            return Result::Collide;
        case 8: case 32: case 33: {
            const std::uint16_t owner = g_slotOwner[slot].load(std::memory_order_relaxed);
            const std::uint16_t group = static_cast<std::uint16_t>(other >> 16);
            if (owner == 0) return Result::Ignore;
            if (group == owner) {
                if (drop) return Result::Ignore;
                const std::uint32_t part = (other >> 8) & 0x1F;
                if ((g_slotExclude[slot].load(std::memory_order_relaxed) >> part) & 1u) return Result::Ignore;

                if (t2) {
                    const int  b      = oa ? ba : bb;
                    const bool lowArm = IsOwnForearmOrHand(slot, part) && g_shellOwnArms.load(std::memory_order_relaxed);
                    const bool upArm  = IsOwnUpperArm(slot, part) && g_shellOwnUpperArms.load(std::memory_order_relaxed) &&
                                        UpperArmShellAt(slot, b);
                    if (!lowArm && !upArm) return Result::Ignore;
                }
                if (!g_colOwn.load(std::memory_order_relaxed)) return Result::Ignore;
                Count<kCount>(g_pairOwn[slot][part]);
                BenchK<kCount>(2);
                return Result::Collide;
            }

            if (t2) {
                const std::uint32_t pg     = g_playerGrp.load(std::memory_order_relaxed);
                const bool          player = pg != 0 && group == pg;

                if (!player && !(g_shellOtherArms.load(std::memory_order_relaxed) && IsOtherForearmOrHand((other >> 8) & 0x1F)))
                    return Result::Ignore;
            }
            if (drop == 1 || !g_colActors.load(std::memory_order_relaxed)) return Result::Ignore;
            Count<kCount>(g_pairActors[slot]);
            BenchK<kCount>(1);
            return Result::Collide;
        }
        case kLayerHiggs: {
            const std::uint32_t part = (other >> 8) & 0x1F;

            if (part >= 2 && part <= 6) {
                if (!g_colHands.load(std::memory_order_relaxed)) return Result::Ignore;
                Count<kCount>(g_pairHands[slot]);
                BenchK<kCount>(3);
                return Result::Collide;
            }

            if (IsWandOrHead(part)) {
                if (!g_colWandHead.load(std::memory_order_relaxed)) return Result::Ignore;
                Count<kCount>(g_pairHands[slot]);
                BenchK<kCount>(3);
                return Result::Collide;
            }
            if (part == 23) {

                if (t2 || drop == 1 || !g_colHair.load(std::memory_order_relaxed) || HairDroppedAt(slot, oa ? ba : bb) ||
                    g_hairSplit.load(std::memory_order_relaxed) == 2)
                    return Result::Ignore;
                Count<kCount>(g_pairHair[slot]);
                BenchK<kCount>(4);
                return Result::Collide;
            }
            return Result::Ignore;
        }
        default:
            return Result::Ignore;
        }
    }

    Result Filter(std::uint32_t a_infoA, std::uint32_t a_infoB) { return FilterImpl<true>(a_infoA, a_infoB); }

    bool WouldCollide(std::uint32_t a_infoA, std::uint32_t a_infoB) { return FilterImpl<false>(a_infoA, a_infoB) == Result::Collide; }

    bool PrivatePairCollides(std::uint32_t a_infoA, std::uint32_t a_infoB) {

        {
            int sl = -1, sd = 0, bd = 0;
            const bool wa = Decode(a_infoA, sl, sd, bd) && bd == kWcBody;
            if (wa || (Decode(a_infoB, sl, sd, bd) && bd == kWcBody)) {
                const std::uint32_t other = wa ? a_infoB : a_infoA;
                if (!IsTestHair(other) || (other & 0x4000u) || !g_wcHair.load(std::memory_order_relaxed)) return false;
                if (static_cast<int>((other >> 16) & 7u) < g_wcSkipRows.load(std::memory_order_relaxed)) return false;
                g_pairTestRig[sl].fetch_add(1, std::memory_order_relaxed);
                return true;
            }
        }
        const Result r = Filter(a_infoA, a_infoB);
        if (r != Result::Continue) return r == Result::Collide;
        if (!g_testRigHands.load(std::memory_order_relaxed)) return false;
        return (IsTestHair(a_infoA) && IsHandCopyWord(a_infoB)) || (IsTestHair(a_infoB) && IsHandCopyWord(a_infoA));
    }

    void RebuildInPlace(const char* a_why) {
        g_rebuildWhy = a_why ? a_why : "rebuild";
        ++g_rebuildGen;
    }

    bool ToggleHidden() {
        g_hidden = !g_hidden;
        size_t built = 0;
        for (const auto& r : g_rigs) built += r->built ? 1 : 0;
        logger::info("HSB: `hsb` (console) - the breast spheres are now {} ({} built rig(s){})", g_hidden ? "HIDDEN" : "SHOWN", built,
                     g_hidden ? " go out of the world next frame; the spine2 breast capsules they published stay - read them with the Collision Visualizer. "
                                "A live edit (sbL3* / sbSphere* / sbBall*) still refits them: each NPC is built once, published, and hidden again"
                              : "; the hidden ones are rebuilt at the next scan");
        return g_hidden;
    }
    bool IsHidden() { return g_hidden; }

    void ReleaseAll(bool a_touchHavok, const char* a_why) {
        g_bfwEpoch.fetch_add(1, std::memory_order_release);
        PrivateWorld::JoinAll();
        for (auto& r : g_rigs) {
            Teardown(*r, a_touchHavok, a_why);
            FreeRig(*r);
            RetireRig(*r);
        }
        g_rigs.clear();
        g_privRefused.clear();
        g_s1fRefused.clear();
        g_clRefused.clear();
        g_nrRefused.clear();
        if (RigWorld::PcwOn()) RigWorld::ForgetBreastRefusals();

        g_near.clear();
        g_highIds.clear();
        g_nearValid = false;
    }

    void OnGameReset() {
        BenchAbort("a game load", false);

        if (!g_jobs.empty()) logger::info("HSB: game load - {} queued CBPC / spell job(s) dropped", g_jobs.size());
        g_jobs.clear();
        g_autoSeen.clear();

        g_fitCache.clear();
        g_privRefused.clear();
        g_s1fRefused.clear();
        g_clRefused.clear();
        g_nrRefused.clear();
        g_near.clear();
        g_highIds.clear();
        g_nearValid = false;

        {
            std::lock_guard lk(g_capMx);
            g_capPub.clear();
        }
        {
            std::lock_guard lk(g_centreMx);
            g_centrePub.clear();
        }
    }

    namespace {
        constexpr std::uint32_t kRecMarks = 'HSBM';
        constexpr std::uint32_t kRecVersion = 1;
    }
    void Save(SKSE::SerializationInterface* a_intfc) {
        if (!a_intfc->OpenRecord(kRecMarks, kRecVersion)) return;
        const auto n = static_cast<std::uint32_t>(g_ourMarks.size());
        a_intfc->WriteRecordData(n);
        for (const auto& [actorId, spellId] : g_ourMarks) {
            a_intfc->WriteRecordData(actorId);
            a_intfc->WriteRecordData(spellId);
        }
    }
    void Load(SKSE::SerializationInterface* a_intfc) {
        std::uint32_t type = 0, version = 0, length = 0;
        while (a_intfc->GetNextRecordInfo(type, version, length)) {
            if (type != kRecMarks || version != kRecVersion) continue;
            std::uint32_t n = 0;
            if (!a_intfc->ReadRecordData(n)) break;
            for (std::uint32_t i = 0; i < n; ++i) {
                RE::FormID a = 0, s = 0, na = 0, ns = 0;
                if (!a_intfc->ReadRecordData(a) || !a_intfc->ReadRecordData(s)) break;
                if (a_intfc->ResolveFormID(a, na) && a_intfc->ResolveFormID(s, ns)) g_ourMarks.insert({ na, ns });
            }
            logger::info("HSB: co-save - {} NPC(s) carry a marker spell an older PPB gave them: taken back when they are near", g_ourMarks.size());
        }
    }
    void Revert(SKSE::SerializationInterface*) {
        g_ourMarks.clear();
    }

    static_assert(TouchReaders::kContract == 1);
    int ReadLiveShells(std::uint32_t a_actorId, LivePiece* a_out, int a_max) {
        auto* a   = RE::TESForm::LookupByID<RE::Actor>(a_actorId);
        auto* you = RE::PlayerCharacter::GetSingleton();
        if (!a || !you || PpbApi::IsExcludedActor(a) || PpbApi::IsExcludedActor(you)) return 0;
        const Rig*  r    = FindRig(a_actorId);
        const void* root = a->Get3D(false);
        if (!r || !r->built || !a_out || !root || root != r->root3D) return 0;
        int n = 0;
        for (const auto& sd : r->sides) {
            const RE::NiNode* nd = sd.node.get();
            if (!nd || !nd->parent || !sd.def) continue;
            const RE::NiTransform& W = nd->world;
            const float            s = W.scale;
            if (!std::isfinite(s) || !(s > 0.01f)) continue;
            const float t[3] = { W.translate.x, W.translate.y, W.translate.z };
            const bool  live = sd.liveOk && r->lod != 2;
            LivePiece   pc[kAllBodies];
            int         m     = 0;
            bool        whole = true;
            for (int i = 0; i < kAllBodies && whole; ++i) {
                if (!sd.present[i] || i == kCore || (i > kCore && !sd.topoB)) continue;
                const Pose& L = sd.live[i];
                float       p[3], q[3];
                for (int k = 0; k < 3; ++k) {
                    p[k] = live ? L[9 + k] : sd.centre[i][k];
                    q[k] = p[k] + (live ? L[3 * k] * sd.back[i][0] + L[3 * k + 1] * sd.back[i][1] + L[3 * k + 2] * sd.back[i][2] : sd.back[i][k]);
                }
                LivePiece& o = pc[m++];
                o.body    = static_cast<std::uint8_t>(i);
                o.layoutB = sd.topoB;
                o.side    = sd.def->side;
                o.r       = sd.radius[i] * s;
                float sum = o.r;
                for (int k = 0; k < 3; ++k) {
                    o.a[k] = t[k] + (W.rotate.entry[k][0] * p[0] + W.rotate.entry[k][1] * p[1] + W.rotate.entry[k][2] * p[2]) * s;
                    o.b[k] = t[k] + (W.rotate.entry[k][0] * q[0] + W.rotate.entry[k][1] * q[1] + W.rotate.entry[k][2] * q[2]) * s;
                    sum += o.a[k] + o.b[k];
                }
                whole = std::isfinite(sum) && o.r > 0.f;
            }
            if (!whole || n + m > a_max) continue;
            for (int i = 0; i < m; ++i) a_out[n++] = pc[i];
        }
        return n;
    }

    int ReadShellPlaces(std::uint32_t a_actorId, TouchReaders::PiecePlace* a_out, int a_max) {
        auto* a   = RE::TESForm::LookupByID<RE::Actor>(a_actorId);
        auto* you = RE::PlayerCharacter::GetSingleton();
        if (!a || !you || PpbApi::IsExcludedActor(a) || PpbApi::IsExcludedActor(you)) return 0;
        const Rig*  r    = FindRig(a_actorId);
        const void* root = a->Get3D(false);
        if (!r || !r->built || !a_out || !root || root != r->root3D || r->lod == 2) return 0;
        int n = 0;
        for (const auto& sd : r->sides) {
            const RE::NiNode* nd = sd.node.get();
            if (!nd || !nd->parent || !sd.def || !sd.liveOk) continue;
            const float s = nd->world.scale;
            if (!std::isfinite(s) || !(s > 0.01f)) continue;
            TouchReaders::PiecePlace pc[kAllBodies];
            int                      m     = 0;
            bool                     whole = true;
            for (int i = 0; i < kAllBodies && whole; ++i) {
                if (!sd.present[i] || i == kCore || (i > kCore && !sd.topoB)) continue;
                const Pose&               L = sd.live[i];
                TouchReaders::PiecePlace& o = pc[m++];
                o.side  = static_cast<std::uint8_t>(sd.def->side == 'L' ? 1 : 0);
                o.piece = static_cast<std::uint8_t>(i);
                o.epoch = reinterpret_cast<std::uintptr_t>(r->root3D);
                for (int k = 0; k < 3; ++k) o.p[k] = L[9 + k] * s;
                whole = std::isfinite(o.p[0] + o.p[1] + o.p[2]);
            }
            if (!whole || n + m > a_max) continue;
            for (int i = 0; i < m; ++i) a_out[n++] = pc[i];
        }
        return n;
    }

}

#include "../PpbCheckParts.h"
namespace PpbBreast::Softbody {
    void CheckOf(RE::Actor* a, PpbCheckRule::Say& o) {
        namespace C = PpbCheckRule;
        o               = C::Say{};
        auto* npc       = a ? a->GetActorBase() : nullptr;
        if (!npc || !npc->IsFemale() || PpbApi::IsExcludedActor(a) || GrabDiag::IsWerewolfActor(a)) return;
        const auto& tv = Tuning::Get();
        if (!Ini::FeatureHavokBreast() || tv.enabled < 0.5f || tv.sbEnabled < 0.5f || tv.sbAuto < 0.5f || g_hidden) { o.why = C::Why::kOff; o.raw = g_hidden ? "hsb" : ""; return; }
        if (const Rig* r = FindRig(a->GetFormID())) {
            o.raw = r->lastFail;
            o.why = r->built ? C::Why::kHavok : r->gaveUp ? C::Why::kRefused : C::FromText(r->lastFail, r->lastFail.empty() || r->bfw ? C::Why::kWaiting : C::Why::kRefused);
            return;
        }
        ReadExcludes();
        if (g_excluded.count(a->GetFormID()) || g_excluded.count(npc->GetFormID())) { o.why = C::Why::kOff; o.raw = "named in Softbody_exclude.txt"; return; }
        auto* root = a->Get3D(false);
        if (!root || !HasBreastNodes(root)) { o.why = C::Why::kMesh; o.raw = "her 3D has no NPC L / R PreBreast"; return; }
        if (!FindSoftbody(kAutoName)) { o.why = C::Why::kRefused; o.raw = "the breast data file Softbody_Havok.hsb was not taken (the SBDATA line of PPB.log says why)"; return; }
        float me[3];
        HmdPos(me);
        const auto p = a->GetPosition();
        o.atU = std::sqrt((p.x - me[0]) * (p.x - me[0]) + (p.y - me[1]) * (p.y - me[1]) + (p.z - me[2]) * (p.z - me[2]));
        o.toU = (std::max)(tv.lodHalfU, tv.lodFullU) * PerfCut::FarK(false);
        o.why = tv.lod >= 0.5f && o.atU > o.toU ? C::Why::kFar : std::all_of(std::begin(g_slotUsed), std::end(g_slotUsed), [](bool b) { return b; }) ? C::Why::kFull : C::Why::kWaiting;
    }
}
