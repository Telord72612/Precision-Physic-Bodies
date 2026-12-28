// HavokTail.cpp - the Havok tail
#include "HavokTail.h"
#include "../breast/BreastCommon.h"
#include "../breast/Engine.h"
#include "../Tuning.h"
#include "../CapFix.h"
#include "../CapsuleDescriptor.h"
#include "../Interop.h"
#include "../PpbApi.h"
#include "../NpcFingerTest.h"
#include "../DismemberGuard.h"
#include "../FrameLanes.h"
#include "../PpbWorldColliderAPI.h"
#include "../AirMovers.h"
#include "../DecalGuard.h"
#include "../EpochRule.h"
#include "../Ini.h"
#include "../PerfCut.h"
#include "TailWeather.h"

#include <xmmintrin.h>

namespace PpbTail {
    namespace {
        namespace E = PpbBreast::Engine;

#include "../WorldColliderData.inc"

        constexpr int           kLinks     = 5;
        constexpr int           kMaxTails  = 32;
        constexpr std::uint32_t kGroupBase = 0xF800;
        constexpr std::uint32_t kPart      = 15;
        constexpr std::uint32_t kLayerHiggs = 56;
        constexpr float         kS2H       = E::kSkyrimToHavok;
        constexpr float         kH2S       = E::kHavokToSkyrim;
        constexpr float         kTwoPi     = 6.28318531f;
        constexpr float         kDeg       = 0.0174532925f;
        constexpr const char*   kBoneName[kLinks] = { "TailBone01", "TailBone02", "TailBone03", "TailBone04", "TailBone05" };
        constexpr float         kMassShare[kLinks] = { 0.27f, 0.23f, 0.20f, 0.17f, 0.13f };
        constexpr float         kMinLinkKg = 2.f;
        constexpr float         kTargetWMax = 15.f;
        constexpr float         kReseatJumpU = 60.f;
        constexpr float         kReseatDtS = 0.1f;
        constexpr int           kReachFrames = 90;
        constexpr float         kReachDeg = 1.f;
        constexpr const char*   kSpeciesName[3] = { "Argonian", "Khajiit", "CrbTail (half-dragon)" };

        constexpr float         kBindLocal01[9] = { 1.f, 0.f, 0.f, 0.f, 0.f, -1.f, 0.f, 1.f, 0.f };
        constexpr float         kIdent[9]       = { 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f };
        constexpr float         kDistDeg = 10.f;
        constexpr float         kBackDeg = 3.f;
        constexpr float         kFsmpTurnDps = 573.f;
        constexpr float         kTurnCarryDpsDef = 573.f;

        constexpr int           kRestModeDef  = 1;
        constexpr float         kRestAvgSDef  = 3.f;

        constexpr float         kRestTableDeg[3][kLinks][3] = {
            { { 52.f, 0.f, 0.f }, { 28.f, 0.f, 0.f }, { 3.f, 0.f, 0.f }, { -5.f, 0.f, 0.f }, { -15.f, 0.f, 0.f } },
            { { 52.f, 0.f, 0.f }, { 28.f, 0.f, 0.f }, { 3.f, 0.f, 0.f }, { -5.f, 0.f, 0.f }, { -15.f, 0.f, 0.f } },
            { { 52.f, 0.f, 0.f }, { 28.f, 0.f, 0.f }, { 3.f, 0.f, 0.f }, { -5.f, 0.f, 0.f }, { -15.f, 0.f, 0.f } } };

        constexpr float         kKhaFixedDeg[kLinks][3] = { { 51.5f, -16.f, -1.f }, { 25.5f, 12.f, 19.f }, { 1.f, -8.5f, -2.f }, { -4.f, 7.f, -1.5f },
                                                            { 0.f, 0.f, 0.f } };
        constexpr int           kRestModeKhaFixed = 3;
        constexpr float         kKhaRestModeDef   = 2.f;
        constexpr int           kAnimRestFrames = 90;
        constexpr float         kAnimRestDeg    = 3.f;
        constexpr float         kStillUps       = 5.f;
        constexpr float         kStillDps       = 5.f;
        constexpr int           kRestQuietMin   = 30;
        constexpr int           kTwcCostEvery   = 30;

        constexpr int           kKinds = 6;
        constexpr const char*   kKindName[kKinds] = { "your hands", "your wand / head box", "the world", "her own limbs", "other actors", "another tail" };

        constexpr std::uint32_t kLimbsDefault = (1u << 5) | (1u << 6) | (1u << 7) | (1u << 11) | (1u << 12) | (1u << 13) | (1u << 8) | (1u << 9) |
                                                (1u << 10) | (1u << 14) | (1u << 15) | (1u << 16);

        constexpr std::uint32_t GroupOf(int a_slot, int a_k) { return kGroupBase + static_cast<std::uint32_t>(a_slot) * 8u + static_cast<std::uint32_t>(a_k); }
        constexpr std::uint32_t LinkWord(int a_slot, int a_k) { return kLayerHiggs | (kPart << 8) | (GroupOf(a_slot, a_k) << 16); }
        constexpr std::uint32_t AnchorWord(int a_slot) { return E::kLayerNonCollidable | (GroupOf(a_slot, 5) << 16); }

        constexpr bool IsTailWord(std::uint32_t a_w) {
            if ((a_w & 0x7Fu) != kLayerHiggs || ((a_w >> 8) & 0x1Fu) != kPart) return false;
            const std::uint32_t g = a_w >> 16;
            return g >= kGroupBase && g < kGroupBase + kMaxTails * 8u && ((g - kGroupBase) & 7u) < static_cast<std::uint32_t>(kLinks);
        }
        static_assert(GroupOf(kMaxTails - 1, 7) <= 0xF8FFu, "the tail groups stay inside 0xF800-0xF8FF");
        static_assert(IsTailWord(LinkWord(0, 0)) && IsTailWord(LinkWord(kMaxTails - 1, kLinks - 1)) && !IsTailWord(AnchorWord(0)) &&
                      !IsTailWord(LinkWord(0, 0) & ~(kPart << 8)), "the tail word decodes");
        static_assert((LinkWord(kMaxTails - 1, 4) & 0xC000u) == 0u, "bits 14 / 15 of a tail word stay clear");

        std::atomic<bool>          g_everBuilt{ false };
        std::atomic<bool>          g_slotLive[kMaxTails]{};
        std::atomic<std::uint32_t> g_slotId[kMaxTails]{};
        std::atomic<std::uint32_t> g_slotOwner[kMaxTails]{};
        std::atomic<std::uint32_t> g_slotOwn[kMaxTails]{};
        std::atomic<bool>          g_colHands{ true }, g_colWand{ true }, g_colWorld{ true }, g_colOwn{ true }, g_colActors{ true }, g_rootWorld{ false },
                                   g_ownRoot{ false };
        std::atomic<std::uint32_t> g_partWand{ 9 }, g_partHead{ 10 };
        std::atomic<std::uint32_t> g_pair[kMaxTails][kKinds]{};
        std::atomic<bool>          g_seamWanted{ false };
        std::atomic<int>           g_live{ 0 };

        struct Seam {
            std::mutex    mx;
            std::uint32_t id{ 0 };
            const void*   skel{ nullptr };
            int           idx[kLinks]{ -1, -1, -1, -1, -1 };
            std::uint64_t fires{ 0 };
            bool          tqOk[kLinks]{};
            float         tq[kLinks][4]{};
            int           mode{ 0 };
            bool          wqOk[kLinks]{};
            float         wq[kLinks][4]{};
            float         proofRad{ 0.f };
            std::uint64_t writes{ 0 };

            bool            prArmed{ false };
            bool            prDone{ false };
            RE::NiAVObject* prNode[kLinks]{};
            bool            prWrote[kLinks]{};
            RE::NiMatrix3   prW[kLinks]{};
            bool            prHeld[kLinks]{};
            bool            prAnimOk[kLinks]{};
            float           prAnimDeg[kLinks]{};
            float           prWorldDeg{ 0.f };

            RE::NiMatrix3   prWw[kLinks]{};
            bool            prWwOk[kLinks]{};
            float           prWwDeg[kLinks]{};

            bool            psWrote[kLinks]{};
            float           psQ[kLinks][4]{};
            float           psTq[kLinks][4]{};
        };
        Seam g_seam[kMaxTails];

        struct Link {
            void* bhk{ nullptr };
            void* joint{ nullptr };
            float massKg{ 0.f };
            float comM[3]{};
            int   nCaps{ 0 };

            void* rd{ nullptr };
            float pivB[3]{};
            float relB[9]{};
            float relNow[9]{};
            bool  centred{ false };
            float inertia{ 0.f };
            float radU{ 0.f };
        };
        struct WcTpl {
            void* bhk{ nullptr };
            void* hk{ nullptr };
            int   nCaps{ 0 };
            float rMaxU{ 0.f };
            bool  offeredEver{ false };
            bool  posed{ false };
            float R[9]{};
            float P[3]{};
        };
        struct Rig {
            bool                                       used{ false };
            int                                        slot{ -1 };
            std::uint32_t                              id{ 0 };
            std::string                                name;
            int                                        species{ 0 };
            CapsuleDescriptor::Family                  fam{ CapsuleDescriptor::Family::Unknown };
            std::string                                famKey;
            RE::NiPointer<RE::NiAVObject>              root;
            RE::NiPointer<RE::NiAVObject>              anc;
            RE::NiPointer<RE::NiAVObject>              comNode;
            RE::NiPointer<RE::NiAVObject>              bone[kLinks];
            std::vector<RE::NiPointer<RE::NiAVObject>> mids[kLinks];
            RE::NiPointer<RE::bhkWorld>                world;
            void*                                      anchor{ nullptr };
            Link                                       link[kLinks];
            std::uint32_t                              group{ 0 };
            float                                      buildScale{ 1.f };
            float                                      tipU[3]{};
            RE::NiMatrix3                              rest[kLinks]{};
            float                                      tgtL[kLinks][9]{};
            RE::NiMatrix3                              lastW[kLinks]{};
            bool                                       wrote[kLinks]{};
            bool                                       track[kLinks]{};
            std::uint64_t                              seamFires{ 0 };
            float                                      prevTq[kLinks][4]{};
            bool                                       havePrevTq{ false };
            float                                      prevAncU[3]{};
            bool                                       havePrevAnc{ false };
            int                                        frames{ 0 };
            int                                        mode{ 0 };
            float                                      recoverT{ 0.f };
            bool                                       firstWriteSaid{ false };

            int                                        owN[kLinks]{}, owDiff[kLinks]{};
            float                                      owRestDegMax[kLinks]{}, owPpbDegMax[kLinks]{};
            bool                                       owSaid{ false };

            int                                        rcN{ 0 }, rcNoPass{ 0 }, rcKey{ -1 };
            bool                                       rcFirstSaid{ false };
            int                                        rcReached[kLinks]{}, rcRaced[kLinks]{}, rcLost[kLinks]{}, rcLostAnim[kLinks]{}, rcNoPassHeld[kLinks]{};
            float                                      rcAnimDegMax[kLinks]{}, rcAnimDegSum[kLinks]{};
            int                                        rcAnimN[kLinks]{};
            int                                        rcSeamN[kLinks]{}, rcSeamOk[kLinks]{};
            float                                      rcSeamDegMax[kLinks]{}, rcSeamAnimDegMax[kLinks]{};
            float                                      rcWorldDegMax{ 0.f }, rcCtlWorldDegMax{ 0.f };
            int                                        rcWorldOver{ 0 }, rcCtlN{ 0 };
            int                                        rcWwN[kLinks]{}, rcWwPpb[kLinks]{};
            float                                      rcWwDegMax[kLinks]{};

            float                                      stGapMax[kLinks]{}, stAnimSwingMax[kLinks]{}, stAnimTwistMax[kLinks]{}, stPushMax[kLinks]{};
            int                                        stAtLimit[kLinks]{};
            float                                      bornDegMax{ 0.f };
            int                                        jointsProven{ 0 };
            bool                                       geoSaid{ false };

            int    stN{ 0 };
            float  stDegMax[kLinks]{}, stDegSum[kLinks]{}, stTipMax{ 0.f }, stTipSum{ 0.f }, stOffMax{ 0.f };
            int    stStale{ 0 }, stCanary{ 0 }, stCaps{ 0 }, stReseats{ 0 }, stLimp{ 0 }, stWrites{ 0 };
            double stWriteUs{ 0.0 }, stWriteMax{ 0.0 }, stDriveUs{ 0.0 }, stDriveMax{ 0.0 };
            std::uint64_t stSeamFires0{ 0 }, stSeamWrites0{ 0 };

            float  aimRel[kLinks][9]{};

            bool   aimOk{ false };
            float  droopDeg[kLinks]{};
            float  errDeg[kLinks]{};
            float  shareErr{ 0.f }, shareDamp{ 0.f };
            int    drvSaid{ -1 };
            float  biasSaid{ -1.f };
            float  dynT{ 0.f };

            int    dyN{ 0 };
            float  bendSum[kLinks][3]{}, bendExt[kLinks][3]{}, droopSum[kLinks]{};
            float  tipBelowSum{ 0.f }, tipBelowMin{ 1e9f }, tipFeetMin{ 1e9f };
            int    stSkipped{ 0 };
            float  stShareErrMax{ 0.f }, stShareDampMax{ 0.f };
            bool   epOn{ false }, epRel{ false };
            float  epRelT{ 0.f }, epN0[3]{}, epPrevD{ 0.f }, epPrevDd{ 0.f }, epOver{ 0.f };
            int    epSwings{ 0 };
            int    stDist{ 0 }, stBackN{ 0 }, stSwingsSum{ 0 };
            float  stBackSum{ 0.f }, stBackMax{ 0.f }, stOverMax{ 0.f };

            double phN{ 0.0 }, phX{ 0.0 }, phY{ 0.0 }, phXX{ 0.0 }, phYY{ 0.0 }, phXY{ 0.0 }, phD{ 0.0 }, phDD{ 0.0 }, phDY{ 0.0 };
            float  phPrevX{ 0.f }, phPrevY{ 0.f }, phXu{ 0.f }, phYu{ 0.f };
            bool   phHave{ false };

            float  stTurnMaxDps{ 0.f }, stTurnCarriedDeg{ 0.f };
            int    stTurnOver{ 0 }, stTurnCarried{ 0 };

            int    airFrames{ 0 }, airPushes{ 0 }, airSkipped{ 0 };
            int    airByKind[PpbAirLaw::kKindCount]{};
            float  airDvMax{ 0.f }, airKMax{ 0.f };

            float  restAvgQ[kLinks][4]{};
            bool   restAvgOk[kLinks]{};
            int    restAvgN[kLinks]{};
            int    restModeSaid{ -1 };

            int    anN{ 0 }, anAimN{ 0 };
            float  anBindSum[kLinks][3]{}, anBindExt[kLinks][3]{}, anAimSum[kLinks][3]{}, anAimExt[kLinks][3]{};

            int    arN{ 0 };
            float  arSum[kLinks][3]{}, arMin[kLinks][3]{}, arMax[kLinks][3]{}, arSaid[kLinks][3]{};
            bool   arSaidOk{ false };
            float  arPrevA[9]{};
            bool   arPrevAOk{ false };

            float  errVec[kLinks][3]{};
            float  qbSum[kLinks][3]{}, qbPrev[kLinks][3]{};
            int    qbN{ 0 };
            bool   qbPrevOk{ false };
            int    qbSkip{ kReachFrames };
            int    restModeWas{ -1 };
        };
        Rig g_rig[kMaxTails];

        struct Twc {
            std::uint32_t                 id{ 0 };
            std::string                   name;
            int                           species{ 0 };
            CapsuleDescriptor::Family     fam{ CapsuleDescriptor::Family::Unknown };
            std::string                   famKey;
            RE::NiPointer<RE::NiAVObject> root;
            RE::NiPointer<RE::NiAVObject> bone[kLinks];
            std::uint32_t                 group{ 0 };
            float                         buildScale{ 1.f };
            WcTpl                         wc[kLinks];
            int                           wcRows{ 0 }, wcBones{ 0 };
            int                           ride{ -1 };
            std::uint64_t                 frames{ 0 };

            std::uint32_t                 wcPcwOwner{ 0 }, wcPcwGen{ 0 };
            int                           wcOffered{ 0 }, wcLive{ 0 }, wcListed{ 0 };
            int                           stWcFrames{ 0 }, stWcLiveMin{ 1 << 30 }, stWcLiveMax{ 0 };
            int                           stPosedMin{ kLinks }, stPoseN{ 0 };
            int                           ghosts{ 0 };
            std::vector<std::pair<std::uint32_t, std::uint32_t>> saidPcw;
            std::vector<std::uint32_t>    nbrSeen;
        };
        std::vector<std::unique_ptr<Twc>>                       g_twc;
        std::unordered_map<std::uint32_t, const void*>         g_twcRefused;
        std::unordered_map<std::uint32_t, std::uint64_t>       g_twcRefusedEp;
        std::unordered_set<std::uint64_t>                       g_twcSkipSaid;
        std::unordered_map<std::uint32_t, std::pair<const void*, std::string>> g_twcWaitSaid;
        std::chrono::steady_clock::time_point                   g_twcLastScan{};
        int                                                     g_twcRouteWas = -1;
        std::uint64_t                                           g_twcTplMade = 0;

        constexpr std::uint32_t kPartTailWc = 18;
        static_assert(kPartTailWc != kPart && kPartTailWc != PPBWC::kPartTorso && !PPBWC::IsBodyRegionPart(kPartTailWc) && kPartTailWc != PPBWC::kPartLegSet &&
                          kPartTailWc != PPBWC::kPartArms && kPartTailWc != PPBWC::kPartLegs && kPartTailWc != PPBWC::kPartFeet && kPartTailWc != 25u &&
                          kPartTailWc != 27u && !(kPartTailWc >= 23u && kPartTailWc <= 26u),
                      "her tail World Collider's own part (route W-b) is none of PPB's / the Havok Converter's other layer-56 parts");

        constexpr std::uint32_t TwcPartOf(int a_route) { return a_route == 2 ? kPartTailWc : PPBWC::kPartTorso; }

        std::uint32_t g_twcPart = PPBWC::kPartTorso;

        std::uint32_t TwcWord(std::uint32_t a_group) { return PPBWC::kLayer | (g_twcPart << 8) | ((a_group & 0xFFFFu) << 16); }

        const char* TwcPartText() { return g_twcPart == kPartTailWc ? "her TAIL's own word, route W-b: only a rig that answers part 18 meets her tail" : "her TORSO word: what meets her hips meets her tail"; }

        struct TwcCost {
            double    rigUs{ 0.0 }, rigMax{ 0.0 };
            int       rigScans{ 0 };
            int       scans{ 0 };
            double    us{ 0.0 }, usMax{ 0.0 };
            long long entries{ 0 }, walked{ 0 }, tested{ 0 }, built{ 0 };
            int       entriesMax{ 0 }, walkedMax{ 0 };
        };
        TwcCost                                                 g_twcCost;
        Twc* FindTwc(std::uint32_t a_id) {
            for (auto& e : g_twc)
                if (e && e->id == a_id) return e.get();
            return nullptr;
        }

        std::unordered_map<std::uint32_t, const void*>       g_refused;
        std::unordered_map<std::uint32_t, std::uint64_t>     g_refusedEp;
        std::unordered_set<std::uint64_t>                     g_skipSaid;
        std::unordered_map<std::uint32_t, const void*>       g_foundSaid;

        std::unordered_map<std::uint32_t, std::pair<const void*, std::string>> g_waitSaid;

        std::unordered_map<std::uint32_t, const void*>       g_farSaid;
        std::vector<std::pair<std::uint32_t, void*>>          g_wcRetired;
        std::uint64_t                                         g_frame = 0;
        std::chrono::steady_clock::time_point                 g_lastScan{};
        std::string                                           g_jointDefaults;
        bool                                                  g_wasOn = false, g_proofWas = false;
        int                                                   g_seatWas = -1;
        float                                                 g_rebuildSig[17]{};
        bool                                                  g_rebuildSigSet = false;

        float Num(float a_v, float a_def) { return std::isfinite(a_v) ? a_v : a_def; }
        bool  On(float a_v, bool a_def) { return std::isfinite(a_v) ? a_v >= 0.5f : a_def; }

        constexpr float kRangeDefU = 7000.f;
        bool HtOn() { return On(ObjectHold::g_tune.htEnabled, true) && Ini::FeatureHavokTail(); }

        std::string HtOffWhy() {
            const bool tune = On(ObjectHold::g_tune.htEnabled, true), feat = Ini::FeatureHavokTail();
            if (!tune && !feat) return "htEnabled 0 + bHavokTail=0 (PPB_Options.ini)";
            if (!feat) return "bHavokTail=0 (PPB_Options.ini)";
            return tune ? std::string("on") : std::string("htEnabled 0");
        }
        float Dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
        float Len3(const float a[3]) { return std::sqrt(Dot3(a, a)); }
        void  Cross3(const float a[3], const float b[3], float o[3]) {
            o[0] = a[1] * b[2] - a[2] * b[1];
            o[1] = a[2] * b[0] - a[0] * b[2];
            o[2] = a[0] * b[1] - a[1] * b[0];
        }
        float Dist3(const float a[3], const float b[3]) {
            const float d[3] = { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
            return Len3(d);
        }
        bool Finite(const float* a_p, int a_n) {
            for (int i = 0; i < a_n; ++i)
                if (!std::isfinite(a_p[i])) return false;
            return true;
        }

        bool GoodRot(const float m[9]) {
            if (!Finite(m, 9)) return false;
            const float det = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
            return det > 0.9f && det < 1.1f;
        }
        bool SameRot(const RE::NiMatrix3& a, const RE::NiMatrix3& b) {
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c)
                    if (!(a.entry[r][c] == b.entry[r][c])) return false;
            return true;
        }
        float AngleDeg(const float a[9], const float b[9]) {
            float m[9];
            E::MulRotT(a, b, m);
            const float c = std::clamp((m[0] + m[4] + m[8] - 1.f) * 0.5f, -1.f, 1.f);
            return std::acos(c) / kDeg;
        }
        void RotX(float a_rad, float o[9]) {
            const float c = std::cos(a_rad), s = std::sin(a_rad);
            const float m[9] = { 1.f, 0.f, 0.f, 0.f, c, -s, 0.f, s, c };
            std::memcpy(o, m, sizeof(m));
        }
        void QuatConj(const float q[4], float o[4]) { o[0] = -q[0]; o[1] = -q[1]; o[2] = -q[2]; o[3] = q[3]; }

        void SwingTwistDeg(const float a_zero[9], const float a_rel[9], float& a_swing, float& a_twist) {
            float D[9], q[4];
            E::MulRotT(a_zero, a_rel, D);
            a_swing = std::acos(std::clamp(D[8], -1.f, 1.f)) / kDeg;
            E::QuatFromRot(D, q);
            float tw = 2.f * std::atan2(q[2], q[3]);
            if (tw > 3.14159265f) tw -= kTwoPi;
            if (tw < -3.14159265f) tw += kTwoPi;
            a_twist = tw / kDeg;
        }

        RE::hkpRagdollConstraintData* RagdollData(void* a_joint) {
            auto* inst = static_cast<RE::hkpConstraintInstance*>(E::InstanceOfJoint(a_joint));
            auto* d    = inst && E::IsLikelyPointer(inst->data) ? inst->data : nullptr;
            return d && d->GetType() == E::kConstraintTypeRagdoll ? static_cast<RE::hkpRagdollConstraintData*>(d) : nullptr;
        }
        void Col3(const RE::hkVector4& a_v, float o[3]) {
            alignas(16) float f[4];
            _mm_store_ps(f, a_v.quad);
            o[0] = f[0]; o[1] = f[1]; o[2] = f[2];
        }
        bool SetJointZero(Link& l, const float a_rel[9]) {
            auto* d = static_cast<RE::hkpRagdollConstraintData*>(l.rd);
            if (!d || !GoodRot(a_rel)) return false;
            const float tw[3] = { a_rel[2], a_rel[5], a_rel[8] };
            const float pl[3] = { a_rel[1], a_rel[4], a_rel[7] };
            float cr[3];
            Cross3(tw, pl, cr);
            if (!Finite(cr, 3)) return false;
            auto& R = d->atoms.transforms.transformB.rotation;
            R.col0 = RE::hkVector4(tw[0], tw[1], tw[2], 0.f);
            R.col1 = RE::hkVector4(pl[0], pl[1], pl[2], 0.f);
            R.col2 = RE::hkVector4(cr[0], cr[1], cr[2], 0.f);
            std::memcpy(l.relNow, a_rel, sizeof(l.relNow));
            return true;
        }

        struct Xf { float R[9]{ 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f }; float t[3]{}; float s{ 1.f }; };
        Xf WorldXf(const RE::NiAVObject* a_n) {
            Xf x;
            E::RotFromNi(a_n->world.rotate, x.R);
            x.t[0] = a_n->world.translate.x; x.t[1] = a_n->world.translate.y; x.t[2] = a_n->world.translate.z;
            x.s = a_n->world.scale;
            return x;
        }
        Xf LocalXf(const RE::NiAVObject* a_n) {
            Xf x;
            E::RotFromNi(a_n->local.rotate, x.R);
            x.t[0] = a_n->local.translate.x; x.t[1] = a_n->local.translate.y; x.t[2] = a_n->local.translate.z;
            x.s = a_n->local.scale;
            return x;
        }
        Xf Mul(const Xf& p, const Xf& l) {
            Xf o;
            E::MulRot(p.R, l.R, o.R);
            const float v[3] = { l.t[0] * p.s, l.t[1] * p.s, l.t[2] * p.s };
            float w[3];
            E::MulVec(p.R, v, w);
            o.t[0] = p.t[0] + w[0]; o.t[1] = p.t[1] + w[1]; o.t[2] = p.t[2] + w[2];
            o.s = p.s * l.s;
            return o;
        }

        Rig* FindRig(std::uint32_t a_id) {
            for (auto& r : g_rig)
                if (r.used && r.id == a_id) return &r;
            return nullptr;
        }
        int FreeSlot() {
            for (int s = 0; s < kMaxTails; ++s)
                if (!g_rig[s].used) return s;
            return -1;
        }

        bool Grounded(RE::Actor* a) {
            if (!a || a->IsInRagdollState()) return false;
            auto* st = a->AsActorState();
            if (!st || st->GetKnockState() != RE::KNOCK_STATE_ENUM::kNormal) return false;
            auto* cc = a->GetCharController();
            if (!cc) return false;
            if (static_cast<int>(cc->context.currentState) != 0) return false;
            return cc->surfaceInfo.supportedState.get() == RE::hkpSurfaceInfo::SupportedState::kSupported;
        }
        std::uint32_t WordOfHk(const void* a_hk) {
            return a_hk ? static_cast<const RE::hkpRigidBody*>(a_hk)->collidable.broadPhaseHandle.collisionFilterInfo.filter : 0u;
        }
        std::uint32_t WordOfNode(RE::NiAVObject* a_node) {
            auto* col = a_node ? a_node->collisionObject.get() : nullptr;
            auto* ni  = col ? col->AsBhkNiCollisionObject() : nullptr;
            auto* wo  = ni ? ni->body.get() : nullptr;
            return WordOfHk(wo ? E::HkOf(wo) : nullptr);
        }
        std::string PartsText(std::uint32_t a_mask) {
            static constexpr const char* kName[17] = { "neck", "head", "COM / Spine0", "Spine1", "Spine2", "upper arm L", "forearm L", "hand L", "thigh L",
                                                       "calf L", "foot L", "upper arm R", "forearm R", "hand R", "thigh R", "calf R", "foot R" };
            std::string s;
            for (int i = 0; i < 32; ++i)
                if ((a_mask >> i) & 1u) s += fmt::format("{}{}", s.empty() ? "" : ", ", i < 17 ? std::string(kName[i]) : fmt::format("part {}", i));
            return s.empty() ? std::string("none") : s;
        }
        bool LogOn() { return Num(ObjectHold::g_tune.htLog, 1.f) >= 1.f; }

        struct Feel { float hz, damp, tip, hold, cone, twist, mass, angD, linD, fric; };
        bool KhajiitFeel(int a_species) { return a_species == 1 || (a_species == 2 && On(ObjectHold::g_tune.htCrbFeel, false)); }
        Feel FeelOf(int a_species) {
            const auto& t = ObjectHold::g_tune;
            if (KhajiitFeel(a_species))
                return { Num(t.htKhaHz, 1.6f), Num(t.htKhaDamp, 9.f), Num(t.htKhaTipSoft, 0.5f), Num(t.htKhaHoldUp, 0.9f), Num(t.htKhaCone, 55.f),
                         Num(t.htKhaTwist, 15.f), Num(t.htKhaMass, 12.f), Num(t.htKhaAngDamp, 0.15f), Num(t.htKhaLinDamp, 0.1f), Num(t.htKhaFriction, 0.f) };
            return { Num(t.htArgHz, 3.5f), Num(t.htArgDamp, 25.f), Num(t.htArgTipSoft, 0.4f), Num(t.htArgHoldUp, 1.f), Num(t.htArgCone, 40.f),
                     Num(t.htArgTwist, 10.f), Num(t.htArgMass, 15.f), Num(t.htArgAngDamp, 0.3f), Num(t.htArgLinDamp, 0.1f), Num(t.htArgFriction, 0.05f) };
        }

        struct DynFeel { float hz, fall, zeta, carry, droopHz, droopTip, weight, rootDroop, curl, bias; };
        bool    DynOn() { return On(ObjectHold::g_tune.htDrive, true); }
        DynFeel DynFeelOf(int a_species) {
            const auto& t = ObjectHold::g_tune;
            const bool  k = KhajiitFeel(a_species);
            DynFeel f{ Num(k ? t.htKhaSwingHz : t.htArgSwingHz, k ? 2.f : 2.4f), Num(k ? t.htKhaSwingFall : t.htArgSwingFall, 0.7f),
                       Num(k ? t.htKhaSwingDamp : t.htArgSwingDamp, k ? 0.25f : 0.3f), Num(k ? t.htKhaSwingCarry : t.htArgSwingCarry, 0.f),
                       Num(k ? t.htKhaDroopHz : t.htArgDroopHz, k ? 1.4f : 2.2f), Num(k ? t.htKhaDroopTip : t.htArgDroopTip, k ? 0.3f : 0.2f),
                       Num(k ? t.htKhaWeight : t.htArgWeight, 1.f), Num(k ? t.htKhaRootDroop : t.htArgRootDroop, 0.f),
                       Num(k ? t.htKhaCurl : t.htArgCurl, 0.f), Num(k ? t.htKhaAnimBias : t.htArgAnimBias, 0.f) };
            f.hz      = (std::max)(0.f, f.hz);
            f.fall    = (std::max)(0.f, f.fall);
            f.zeta    = (std::max)(0.f, f.zeta);
            f.carry   = (std::max)(0.f, f.carry);
            f.droopHz = (std::max)(0.f, f.droopHz);
            f.weight  = (std::max)(0.f, f.weight);
            f.bias    = std::clamp(f.bias, 0.f, 1.f);
            return f;
        }
        float JointHz(const DynFeel& f, int a_k) { return f.hz * std::pow(f.fall, static_cast<float>(a_k)); }
        float PostureHz(const DynFeel& f, int a_k) { return f.droopHz * (1.f - f.droopTip * static_cast<float>(a_k) / 4.f); }

        std::string DriveText(int a_species) {
            const auto& t = ObjectHold::g_tune;
            if (!DynOn())
                return "THE DRIVE: htDrive 0 = B57's (toward the ANIMATED pose in the world, every frame: the Hz / alpha rate / tip / hold-up above)";
            const DynFeel f = DynFeelOf(a_species);
            std::string hz;
            for (int k = 0; k < kLinks; ++k) hz += fmt::format("{}{:.2f}", k ? "/" : "", JointHz(f, k));
            const float turn = Num(t.htTurnCarryDps, kTurnCarryDpsDef);
            return fmt::format("THE DRIVE: htDrive 1 = THE DYNAMIC TAIL (B58-2: a muscle per joint toward her own bind shape relative to the parent link + "
                               "a droop from her tail's real weight; no animation target; the Hz / alpha rate / tip / hold-up above act at htDrive 0 only) - "
                               "{} set: muscles {} Hz (x {:.2f} per joint), damping ratio {:.2f}, carry {:.2f}, droop posture {:.2f} Hz taper {:.2f}, weight "
                               "{:.2f}, root droop {:+.1f} deg, curl {:+.1f} deg, animation hint {:.2f} | sharp-turn rule {}",
                               KhajiitFeel(a_species) ? "the KHAJIIT" : "the ARGONIAN", hz, f.fall, f.zeta, f.carry, f.droopHz, f.droopTip, f.weight,
                               f.rootDroop, f.curl, f.bias,
                               turn > 0.f ? fmt::format("ON: her hips' turn above {:.0f} deg/s carried rigidly (htTurnCarryDps)", turn)
                                          : std::string("off (htTurnCarryDps 0)"));
        }

        void RotFromRotVec(const float a_v[3], float o[9]) {
            const float a = Len3(a_v);
            if (!(a > 1e-9f)) { std::memcpy(o, kIdent, sizeof(kIdent)); return; }
            const float s = std::sin(0.5f * a) / a;
            const float q[4] = { a_v[0] * s, a_v[1] * s, a_v[2] * s, std::cos(0.5f * a) };
            E::RotFromQuat(q, o);
        }

        void ErrOf(const float a_aim[9], const float a_body[9], float o[3]) {
            float qa[4], qb[4], qi[4], dq[4];
            E::QuatFromRot(a_aim, qa);
            E::QuatFromRot(a_body, qb);
            QuatConj(qb, qi);
            E::QuatMul(qa, qi, dq);
            E::QuatRotVec(dq, o);
        }

        int RestMode() {
            const float v = ObjectHold::g_tune.htRestMode;
            if (!std::isfinite(v)) return kRestModeDef;
            return v < 0.5f ? 0 : v < 1.5f ? 1 : 2;
        }

        bool KhaRestOwn(int a_species) {
            if (!KhajiitFeel(a_species)) return false;
            const float u = ObjectHold::g_tune.htKhaRestMode;
            return !std::isfinite(u) || u >= -0.5f;
        }

        int RestModeOf(int a_species) {
            if (KhaRestOwn(a_species)) {
                const float v = Num(ObjectHold::g_tune.htKhaRestMode, kKhaRestModeDef);
                return v < 0.5f ? 0 : v < 1.5f ? 1 : kRestModeKhaFixed;
            }
            return RestMode();
        }

        float RestAvgS() {
            const float v = ObjectHold::g_tune.htRestAvgS;
            return (std::isfinite(v) && v > 0.f) ? v : kRestAvgSDef;
        }
        const char* RestModeName(int a_m) {
            return a_m == 0 ? "the BIND (B58)" : a_m == 1 ? "the ANIMATION's slow neutral"
                 : a_m == kRestModeKhaFixed ? "the KHAJIIT's FIXED shape (her standing tail relative to each parent link; the animation never read)"
                 : "the provisional TABLE";
        }

        void RotFromDRT(const float a_drt[3], float o[9]) {
            float z[3] = { std::tan(a_drt[1] * kDeg), -std::tan(a_drt[0] * kDeg), 1.f };
            const float n = Len3(z);
            if (!(n > 1e-6f) || !Finite(z, 3) || !std::isfinite(a_drt[2])) { std::memcpy(o, kIdent, sizeof(kIdent)); return; }
            for (float& c : z) c /= n;
            float qs[4] = { -z[1], z[0], 0.f, 1.f + z[2] };
            const float qn = std::sqrt(qs[0] * qs[0] + qs[1] * qs[1] + qs[3] * qs[3]);
            if (!(qn > 1e-6f)) { std::memcpy(o, kIdent, sizeof(kIdent)); return; }
            for (float& c : qs) c /= qn;
            const float h     = 0.5f * a_drt[2] * kDeg;
            const float qt[4] = { 0.f, 0.f, std::sin(h), std::cos(h) };
            float q[4];
            E::QuatMul(qs, qt, q);
            E::RotFromQuat(q, o);
            if (!GoodRot(o)) std::memcpy(o, kIdent, sizeof(kIdent));
        }

        void ShapeDRT(const float a_zero[9], const float a_rel[9], float o[3]) {
            float D[9], sw = 0.f, tw = 0.f;
            E::MulRotT(a_zero, a_rel, D);
            SwingTwistDeg(a_zero, a_rel, sw, tw);
            o[0] = std::atan2(-D[5], D[8]) / kDeg;
            o[1] = std::atan2(D[2], D[8]) / kDeg;
            o[2] = tw;
        }

        void BindRel(const std::vector<RE::NiPointer<RE::NiAVObject>>& a_mids, int a_k, float o[9]) {
            float M[9], tmp[9];
            std::memcpy(M, kIdent, sizeof(M));
            for (auto& m : a_mids) {
                float l[9];
                E::RotFromNi(m->local.rotate, l);
                if (!GoodRot(l)) continue;
                E::MulRot(M, l, tmp);
                std::memcpy(M, tmp, sizeof(M));
            }
            E::MulRot(M, a_k == 0 ? kBindLocal01 : kIdent, o);
        }

        void TableRest(int a_species, int a_k, const float a_MB[9], float o[9]) {
            float T[9];
            RotFromDRT(kRestTableDeg[(a_species >= 0 && a_species < 3) ? a_species : 0][a_k], T);
            E::MulRot(a_MB, T, o);
            if (!GoodRot(o)) std::memcpy(o, a_MB, sizeof(float) * 9);
        }

        void SeedRest(Rig& r, int a_k, const float a_MB[9]) {
            if (r.restAvgOk[a_k]) return;
            float S[9];
            TableRest(r.species, a_k, a_MB, S);
            E::QuatFromRot(S, r.restAvgQ[a_k]);
            r.restAvgOk[a_k] = Finite(r.restAvgQ[a_k], 4);
        }

        void RestBase(Rig& r, int a_k, int a_mode, const float a_MB[9], float o[9]) {
            if (a_mode == kRestModeKhaFixed) {
                if (r.species != 1) { TableRest(r.species, a_k, a_MB, o); return; }
                float T[9];
                RotFromDRT(kKhaFixedDeg[a_k], T);
                E::MulRot(a_MB, T, o);
                if (!GoodRot(o)) std::memcpy(o, a_MB, sizeof(float) * 9);
                return;
            }
            if (a_mode == 0) { std::memcpy(o, a_MB, sizeof(float) * 9); return; }
            if (a_mode == 2) { TableRest(r.species, a_k, a_MB, o); return; }

            if (a_k == kLinks - 1) { std::memcpy(o, a_MB, sizeof(float) * 9); return; }
            SeedRest(r, a_k, a_MB);
            if (r.restAvgOk[a_k]) {
                E::RotFromQuat(r.restAvgQ[a_k], o);
                if (GoodRot(o)) return;
            }
            std::memcpy(o, a_MB, sizeof(float) * 9);
        }

        struct Found {
            RE::NiAVObject*                      root{ nullptr };
            RE::NiAVObject*                      anc{ nullptr };
            RE::NiAVObject*                      bone[kLinks]{};
            std::vector<RE::NiAVObject*>         mids[kLinks];
            const CapsuleDescriptor::FamilyDesc* fam{ nullptr };
            const CapsuleDescriptor::PartDesc*   part{ nullptr };
            int                                  species{ -1 };
            std::string                          shapes;
        };
        enum Why : int { kWhyNone = 0, kWhyWerewolf, kWhyDismember, kWhyChain, kWhyNotWorn, kWhySmp, kWhyAddOn, kWhyCollision, kWhyCut, kWhyNoWorld,
                         kWhyNoGroup, kWhyFull, kWhyGaveUp, kWhyChild };
        template <class F>
        void WalkDrawn(RE::NiAVObject* a_o, int a_depth, F&& a_fn) {
            if (!a_o || a_depth > 40 || a_o->flags.any(RE::NiAVObject::Flag::kHidden)) return;

            if (PpbDecal::SkipDecal(a_o, 0, "tail WORN check")) return;
            if (auto* g = a_o->AsGeometry()) {
                if (g->GetGeometryRuntimeData().shaderProperty.get()) a_fn(g);
                return;
            }
            if (auto* n = a_o->AsNode())
                for (auto& c : n->GetChildren()) WalkDrawn(c.get(), a_depth + 1, a_fn);
        }
        bool StartsWith(const char* a_s, const char* a_p) { return a_s && a_p && std::strncmp(a_s, a_p, std::strlen(a_p)) == 0; }
        bool IsHex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

        bool AddOnTailBone(const char* a_nm) {
            if (!a_nm || !*a_nm) return false;
            const char* p = a_nm;
            bool renamed = false;
            if (const char* ar = std::strstr(p, "AutoRename_"))
                if (const char* sp = std::strchr(ar, ' '); sp && sp[1]) { p = sp + 1; renamed = true; }
            if (p[0] == 'h' && p[1] == 'd' && p[2] == 't' && (p[3] == 'A' || p[3] == 'H') && p[4] == '_') {
                int n = 0;
                while (n < 8 && IsHex(p[5 + n])) ++n;
                if (n == 8 && p[13] == '_' && p[14]) { p += 14; renamed = true; }
            }
            if (p[0] == 'H' && p[1] == 'P') {
                int n = 0;
                while (n < 6 && IsHex(p[2 + n])) ++n;
                if (n == 6 && p[8] == '_' && p[9]) { p += 9; renamed = true; }
            }
            static constexpr const char* kAddOn[] = { "HDT TailBone", "HDTS TailBone", "Mal_Tail", "EllxeTailBone", "pp1 " };
            for (const char* a : kAddOn)
                if (StartsWith(p, a)) return true;
            return renamed && StartsWith(p, "Tail");
        }

        struct TailNames {
            std::uint64_t sig{ 0 };
            bool          have{ false };
            std::string   addOn, shape;
        };
        std::unordered_map<std::uint32_t, TailNames> g_tailNames;
        void TailWalkFast(std::uint32_t a_id, Found& f, bool& a_rootSk, bool& a_tipSk, std::string& a_addOn, std::string& a_addOnShape) {
            static std::vector<RE::BSGeometry*> drawn;
            drawn.clear();
            std::uint64_t sig = 1469598103934665603ull;
            const auto    mix = [&sig](std::uint64_t a_u) { sig = (sig ^ a_u) * 1099511628211ull; sig ^= sig >> 29; };
            WalkDrawn(f.root, 0, [&](RE::BSGeometry* g) {
                auto* si = g->GetGeometryRuntimeData().skinInstance.get();
                const auto* sd = si ? si->skinData.get() : nullptr;
                const std::uint32_t n = sd ? sd->bones : 0;
                if (!si || !si->bones || n == 0 || n >= 512) return;
                drawn.push_back(g);
                mix(reinterpret_cast<std::uintptr_t>(g));
                mix(n);
                bool r = false, tp = false;
                for (std::uint32_t i = 0; i < n; ++i) {
                    const RE::NiAVObject* b = si->bones[i];
                    mix(reinterpret_cast<std::uintptr_t>(b));
                    if (!b) continue;
                    r  = r || b == f.bone[0];
                    tp = tp || b == f.bone[4];
                }
                a_rootSk = a_rootSk || r;
                a_tipSk  = a_tipSk || tp;
                if (r && tp) f.shapes += fmt::format("{}'{}'", f.shapes.empty() ? "" : ", ", g->name.c_str() ? g->name.c_str() : "?");
            });
            TailNames& k = g_tailNames[a_id];
            if (!(a_rootSk && a_tipSk) && k.have && k.sig == sig) {
                a_addOn      = k.addOn;
                a_addOnShape = k.shape;
                return;
            }
            for (RE::BSGeometry* g : drawn) {
                auto* si = g->GetGeometryRuntimeData().skinInstance.get();
                const std::uint32_t n = si->skinData.get()->bones;
                for (std::uint32_t i = 0; i < n; ++i) {
                    const RE::NiAVObject* b = si->bones[i];
                    if (!b) continue;
                    const char* bn = PpbDecal::SafeNodeName(b);
                    if (!bn) { PpbDecal::NoteBadBoneName(a_id, g, static_cast<int>(i), "tail WORN check"); continue; }
                    if (a_addOn.empty() && AddOnTailBone(bn)) { a_addOn = bn; a_addOnShape = g->name.c_str() ? g->name.c_str() : "?"; }
                }
            }
            k.sig   = sig;
            k.have  = true;
            k.addOn = a_addOn;
            k.shape = a_addOnShape;
        }

        bool Eligible(RE::Actor* a, Found& f, int& a_code, std::string& a_why, bool a_forWc = false) {
            a_code = kWhyNone;
            const auto& t = ObjectHold::g_tune;
            f = Found{};
            f.root = a->Get3D(false);
            if (!f.root) return false;
            if (PpbApi::IsExcludedActor(a)) { a_code = kWhyChild; a_why = "a child or a mannequin"; return false; }

            bool unknown = false;
            f.fam = CapsuleDescriptor::NewFamilyOf(a, &unknown);
            if (!f.fam) return false;
            using CF = CapsuleDescriptor::Family;
            f.species = (f.fam->id == CF::ArgonianF || f.fam->id == CF::ArgonianM) ? 0 : (f.fam->id == CF::KhajiitF || f.fam->id == CF::KhajiitM) ? 1
                      : f.fam->id == CF::HumanF ? 2 : -1;
            if (f.species < 0) return false;
            const int bits = static_cast<int>(Num(t.htSpecies, 7.f) + 0.5f);
            if (!a_forWc && !((bits >> f.species) & 1)) return false;
            f.part = CapsuleDescriptor::BodyPartOf(a, CapsuleDescriptor::BodyPart::Tail);
            if (!f.part || f.part->count == 0) return false;

            if (GrabDiag::IsWerewolfActor(a)) { a_code = kWhyWerewolf; a_why = "a werewolf (its skeleton's own ragdoll tail owns the chain)"; return false; }

            if (DismemberGuard::IsExcluded(a)) { a_code = kWhyDismember; a_why = "the dismember guard excludes her (dismembered / an NGD head clone)"; return false; }

            for (int k = 0; k < kLinks; ++k) {
                f.bone[k] = f.root->GetObjectByName(RE::BSFixedString(kBoneName[k]));
                if (!f.bone[k]) { a_code = kWhyChain; a_why = fmt::format("no '{}' node on her skeleton", kBoneName[k]); return false; }
            }
            f.anc = f.bone[0]->parent;
            if (!f.anc) { a_code = kWhyChain; a_why = "'TailBone01' hangs from nothing"; return false; }
            for (int k = 1; k < kLinks; ++k) {
                std::vector<RE::NiAVObject*> up;
                RE::NiAVObject* p = f.bone[k]->parent;
                int hops = 0;
                while (p && p != f.bone[k - 1] && hops < 3) { up.push_back(p); p = p->parent; ++hops; }
                if (p != f.bone[k - 1]) {
                    a_code = kWhyChain;
                    a_why  = fmt::format("'{}' does not hang from '{}' within 3 nodes", kBoneName[k], kBoneName[k - 1]);
                    return false;
                }
                f.mids[k].assign(up.rbegin(), up.rend());
            }

            bool rootSk = false, tipSk = false;
            std::string addOn, addOnShape;
            const int nameMode = PerfCut::Mode(t.perfSmall2);
            if (nameMode == 1) TailWalkFast(a->GetFormID(), f, rootSk, tipSk, addOn, addOnShape);
            else
            WalkDrawn(f.root, 0, [&](RE::BSGeometry* g) {
                auto* si = g->GetGeometryRuntimeData().skinInstance.get();
                const auto* sd = si ? si->skinData.get() : nullptr;
                const std::uint32_t n = sd ? sd->bones : 0;
                if (!si || !si->bones || n == 0 || n >= 512) return;
                bool r = false, tp = false;
                for (std::uint32_t i = 0; i < n; ++i) {
                    const RE::NiAVObject* b = si->bones[i];
                    if (!b) continue;
                    r  = r || b == f.bone[0];
                    tp = tp || b == f.bone[4];

                    const char* bn = PpbDecal::SafeNodeName(b);
                    if (!bn) { PpbDecal::NoteBadBoneName(a->GetFormID(), g, static_cast<int>(i), "tail WORN check"); continue; }
                    if (addOn.empty() && AddOnTailBone(bn)) { addOn = bn; addOnShape = g->name.c_str() ? g->name.c_str() : "?"; }
                }
                rootSk = rootSk || r;
                tipSk  = tipSk || tp;
                if (r && tp) f.shapes += fmt::format("{}'{}'", f.shapes.empty() ? "" : ", ", g->name.c_str() ? g->name.c_str() : "?");
            });
            if (nameMode == 2) {
                Found f2;
                f2.root = f.root;
                for (int k = 0; k < kLinks; ++k) f2.bone[k] = f.bone[k];
                bool        r2 = false, t2 = false;
                std::string a2, s2;
                TailWalkFast(a->GetFormID(), f2, r2, t2, a2, s2);
                const bool answer = r2 == rootSk && t2 == tipSk && a2.empty() == addOn.empty();
                const bool words  = f2.shapes == f.shapes && a2 == addOn && s2 == addOnShape;
                PerfCut::Count(PerfCut::kSmall2, 1, answer ? 0u : 1u, 0, 1, 0, 2u);
                PerfCut::Count(PerfCut::kSmall2, 1, words ? 0u : 1u, 0, 0, 0, 4u);
            }
            if (!rootSk || !tipSk) {

                if (!addOn.empty()) {
                    a_code = kWhyAddOn;
                    a_why  = fmt::format("her tail is on another chain - '{}' on '{}' (an SMP / Havok Converter tail = a Havok Rig: the Converter's, not "
                                         "PPB's body tail; a drawn skinned shape binds TailBone01: {}, TailBone05: {})", addOn, addOnShape,
                                         rootSk ? "yes" : "no", tipSk ? "yes" : "no");
                    return false;
                }
                a_code = kWhyNotWorn;
                a_why  = fmt::format("no tail is worn (a drawn skinned shape binds TailBone01: {}, TailBone05: {}) - no tail = nothing", rootSk ? "yes" : "no",
                                     tipSk ? "yes" : "no");
                return false;
            }
            const int tbl = NpcFinger::GarmentTable(a->GetFormID(), 0);
            if (tbl == 1 || tbl == 2 || tbl == 6) {
                a_code = kWhySmp;
                a_why  = fmt::format("an SMP tail rig owns her tail (table {}): the Havok Converter's, not ours", tbl);
                return false;
            }
            if (!addOn.empty()) {
                a_code = kWhyAddOn;
                a_why  = fmt::format("an add-on / SMP / converter tail is drawn on her ('{}' on '{}'): the Havok Converter's, not ours", addOn, addOnShape);
                return false;
            }

            for (int k = 0; k < kLinks; ++k)
                if (f.bone[k]->collisionObject.get()) {
                    a_code = kWhyCollision;
                    a_why  = fmt::format("'{}' carries a collision object (the skeleton's own tail body owns the chain)", kBoneName[k]);
                    return false;
                }

            const float herS = f.root->world.scale > 1e-6f ? f.root->world.scale : 1.f;
            if (!(f.bone[1]->world.scale > 0.1f * herS)) {
                a_code = kWhyCut;
                a_why  = fmt::format("her tail is CUT ('TailBone02' at {:.3f} of her size)", f.bone[1]->world.scale / herS);
                return false;
            }
            auto* cell = a->GetParentCell();
            if (!cell || !cell->GetbhkWorld()) { a_code = kWhyNoWorld; a_why = "she is in no physics world"; return false; }
            return true;
        }
        void SaySkip(RE::Actor* a, int a_code, const std::string& a_why) {
            if (a_code == kWhyNone || !LogOn()) return;
            const std::uint64_t key = (static_cast<std::uint64_t>(a->GetFormID()) << 8) | static_cast<std::uint64_t>(a_code);
            if (!g_skipSaid.insert(key).second) return;
            logger::info("HTAIL SKIP {:08X} '{}': {}", a->GetFormID(), a->GetName() ? a->GetName() : "", a_why);
        }

        void RefilterAll() {
            for (auto& r : g_rig) {
                if (!r.used || !r.world) continue;
                E::WorldWriteLock lock(r.world.get());
                for (auto& l : r.link)
                    if (l.bhk) E::RefilterLocked(r.world.get(), l.bhk);
            }
        }
        bool MirrorKnobs() {
            const auto& t = ObjectHold::g_tune;
            const bool          h = On(t.htCollideHands, true), w = On(t.htCollideWand, true), wo = On(t.htCollideWorld, true), o = On(t.htCollideOwn, true),
                                ac = On(t.htCollideActors, true), rw = On(t.htRootWorld, false), orr = On(t.htOwnRoot, false);
            const std::uint32_t pw = ObjectHold::PlayerWandPart() & 0x1Fu, ph = ObjectHold::HeadBoxPart() & 0x1Fu;
            const bool changed = h != g_colHands.load(std::memory_order_relaxed) || w != g_colWand.load(std::memory_order_relaxed) ||
                                 wo != g_colWorld.load(std::memory_order_relaxed) || o != g_colOwn.load(std::memory_order_relaxed) ||
                                 ac != g_colActors.load(std::memory_order_relaxed) || rw != g_rootWorld.load(std::memory_order_relaxed) ||
                                 orr != g_ownRoot.load(std::memory_order_relaxed) || pw != g_partWand.load(std::memory_order_relaxed) ||
                                 ph != g_partHead.load(std::memory_order_relaxed);
            g_colHands.store(h, std::memory_order_relaxed);
            g_colWand.store(w, std::memory_order_relaxed);
            g_colWorld.store(wo, std::memory_order_relaxed);
            g_colOwn.store(o, std::memory_order_relaxed);
            g_colActors.store(ac, std::memory_order_relaxed);
            g_rootWorld.store(rw, std::memory_order_relaxed);
            g_ownRoot.store(orr, std::memory_order_relaxed);
            g_partWand.store(pw, std::memory_order_relaxed);
            g_partHead.store(ph, std::memory_order_relaxed);
            return changed;
        }

        int RebuildSig(float a_out[17]) {
            const auto& t = ObjectHold::g_tune;
            const float v[17] = { t.htMaxLin, t.htMaxAng, t.htInertiaMult, t.htArgCone, t.htKhaCone, t.htArgTwist, t.htKhaTwist, t.htArgMass, t.htKhaMass,
                                  t.htArgAngDamp, t.htKhaAngDamp, t.htArgLinDamp, t.htKhaLinDamp, t.htArgFriction, t.htKhaFriction, t.htCrbFeel, t.htSpecies };
            std::memcpy(a_out, v, sizeof(v));
            return 17;
        }
        constexpr const char* kRebuildKey[17] = { "htMaxLin", "htMaxAng", "htInertiaMult", "htArgCone", "htKhaCone", "htArgTwist", "htKhaTwist", "htArgMass",
                                                  "htKhaMass", "htArgAngDamp", "htKhaAngDamp", "htArgLinDamp", "htKhaLinDamp", "htArgFriction", "htKhaFriction",
                                                  "htCrbFeel", "htSpecies" };

        int BuildTailWc(Twc& e, RE::NiAVObject* const* a_bone, std::string& a_say) {
            const WcData::FamilyData* fd = WcData::FamilyDataOf(e.fam);
            if (!fd || fd->tailRows == 0) { a_say = "her family's World Collider table carries no tail row"; return 0; }
            if (!e.group) { a_say = "her ragdoll group reads 0 (a template never carries group 0)"; return 0; }
            const std::uint32_t word = TwcWord(e.group);
            int rows = 0, bones = 0;
            for (int bi = 0; bi < fd->boneCount; ++bi) {
                const WcData::Bone& b = fd->bones[bi];
                if (b.frame != WcData::Frame::Node || b.node >= WcData::kNodeCount) continue;
                const char* nn = WcData::kNodes[b.node].name;
                int k = -1;
                for (int j = 0; j < kLinks; ++j)
                    if (nn && std::strcmp(nn, kBoneName[j]) == 0) k = j;
                if (k < 0 || e.wc[k].bhk || !a_bone[k]) continue;
                const float s = a_bone[k]->world.scale;
                static float exA[E::kMaxListChildren][3], exB[E::kMaxListChildren][3], exR[E::kMaxListChildren];
                std::memset(exA, 0, sizeof(exA));
                std::memset(exB, 0, sizeof(exB));
                std::memset(exR, 0, sizeof(exR));
                E::BodyDesc d;
                int n = 0;
                float rMax = 0.f;
                for (int i = 0; i < b.count && n < E::kMaxListChildren; ++i) {
                    const WcData::Row& row = fd->rows[b.first + i];
                    if (row.owner != CapsuleDescriptor::BodyPart::Tail) continue;
                    float ea[3], eb[3];
                    for (int c = 0; c < 3; ++c) { ea[c] = row.a[c] * s * kS2H; eb[c] = row.b[c] * s * kS2H; }
                    const float rm = row.r * s * kS2H;
                    rMax = (std::max)(rMax, row.r * s);
                    if (n == 0) {
                        std::memcpy(d.endA, ea, sizeof(ea));
                        std::memcpy(d.endB, eb, sizeof(eb));
                        d.radiusM = rm;
                    } else {
                        std::memcpy(exA[n - 1], ea, sizeof(ea));
                        std::memcpy(exB[n - 1], eb, sizeof(eb));
                        exR[n - 1] = rm;
                    }
                    ++n;
                }
                if (n == 0) continue;
                d.customEnds     = true;
                d.nExtra         = n - 1;
                d.extraA         = n > 1 ? exA : nullptr;
                d.extraB         = n > 1 ? exB : nullptr;
                d.extraR         = n > 1 ? exR : nullptr;
                d.keyframed      = true;
                d.comAtOrigin    = true;
                d.massKg         = 1.f;
                d.inertiaIsoKgM2 = 0.01f;
                d.filterInfo     = word;
                void* bhk = E::CreateCapsuleBodyDetached(d);
                if (!bhk) continue;
                e.wc[k].bhk   = bhk;
                e.wc[k].hk    = E::HkOf(bhk);
                e.wc[k].nCaps = n;
                e.wc[k].rMaxU = rMax;
                rows += n;
                ++bones;
            }
            const E::ListShapeReport lr = E::TakeListShapeReport();
            e.wcRows  = rows;
            e.wcBones = bones;
            a_say = fmt::format("{} row(s) on {} bone(s) = templates in NO world, word layer 56 part {} group 0x{:04X} ({}){}", rows, bones, g_twcPart,
                                e.group & 0xFFFFu, TwcPartText(),
                                lr.fellBack ? fmt::format(" | *** a list FELL BACK to its first capsule: {}", lr.lastFailure) : std::string());
            return rows;
        }

        void TwcReleaseNodes(Twc& e) {
            if (FrameLanes::HeldListOn()) {
                FrameLanes::HeldTree t;
                t.root = std::move(e.root);
                for (auto& b : e.bone) t.Take(b);
                FrameLanes::DeferRelease(std::move(t));
            }
            for (auto& b : e.bone) b.reset();
            e.root.reset();
        }

        void TwcDown(std::size_t a_i, const char* a_why, bool a_say) {
            if (a_i >= g_twc.size() || !g_twc[a_i]) return;
            Twc& e = *g_twc[a_i];
            int retired = 0, made = 0;
            for (auto& w : e.wc) {
                made += w.hk ? 1 : 0;
                if (w.hk && w.offeredEver) {
                    g_wcRetired.push_back({ e.id, w.hk });
                    ++retired;
                }
                w = WcTpl{};
            }
            if (a_say && LogOn())
                logger::info("TAILWC DOWN {:08X} '{}': {} - {} template(s) retired ({} of them had been offered to her own PCW: those copies leave it at its "
                             "next update; a neighbour's PCW drops its copies by state); her nodes let go", e.id, e.name, a_why, made, retired);
            TwcReleaseNodes(e);
            g_twc.erase(g_twc.begin() + static_cast<std::ptrdiff_t>(a_i));
        }
        void TwcDownAll(const char* a_why, bool a_say) {
            while (!g_twc.empty()) TwcDown(g_twc.size() - 1, a_why, a_say);
        }

        int TwcRideNow(std::uint32_t a_id, bool a_htOn, bool a_write) {
            if (!a_htOn || !FindRig(a_id)) return 0;
            return a_write ? 1 : 2;
        }
        std::string TwcRideText(const Twc& e, int a_ride, bool a_htOn, bool a_seatB) {
            if (a_ride == 1)
                return a_seatB ? std::string("the Havok tail's links (the bones its rig writes; seat B: one frame late)")
                               : std::string("the Havok tail's links (the bones its rig writes)");
            if (a_ride == 2) return "the drawn bones = the animation (her Havok tail stands but htWrite 0 writes no bone)";
            const int bits = static_cast<int>(Num(ObjectHold::g_tune.htSpecies, 7.f) + 0.5f);
            const std::string why = !a_htOn ? HtOffWhy()
                                    : !((bits >> e.species) & 1) ? fmt::format("htSpecies {} leaves her species off", bits)
                                    : std::string("not built now: out of htRangeU, every slot taken, a WAIT or a rebuild - the HTAIL lines say which");
            return fmt::format("the animation (no Havok tail on her: {})", why);
        }

        void TwcScan(int a_route) {
            auto* pl = RE::ProcessLists::GetSingleton();
            if (!pl) return;
            const auto& t     = ObjectHold::g_tune;
            const bool  htOn  = HtOn();
            const bool  write = On(t.htWrite, true);
            const bool  seatB = On(t.htSeat, false);

            const int entries0 = static_cast<int>(g_twc.size());
            int walked = 0;
            g_twcCost.entries += entries0;
            g_twcCost.entriesMax = (std::max)(g_twcCost.entriesMax, entries0);
            for (std::size_t i = 0; i < g_twc.size();) {
                Twc& e = *g_twc[i];
                auto* a = RE::TESForm::LookupByID<RE::Actor>(e.id);
                std::string why;
                if (!a || a->IsDisabled()) why = "she is gone";
                else {
                    Found f;
                    int code = 0;
                    std::string w;
                    ++g_twcCost.tested;
                    if (!Eligible(a, f, code, w, true)) why = w.empty() ? std::string("her tail family is off or she wears no tail now") : w;
                    else if (f.root != e.root.get()) why = "her 3D was replaced";
                    else {
                        bool same = true;
                        for (int k = 0; k < kLinks; ++k) same = same && f.bone[k] == e.bone[k].get();
                        const float sc = f.bone[0]->world.scale;
                        if (!same) why = "her tail nodes changed";
                        else if (e.buildScale > 1e-6f && std::fabs(sc / e.buildScale - 1.f) > 0.02f)
                            why = fmt::format("her size changed ({:.3f} -> {:.3f}): made again at the next scan", e.buildScale, sc);
                    }
                }
                if (!why.empty()) {
                    TwcDown(i, why.c_str(), true);
                    continue;
                }
                const std::uint32_t comW = WordOfHk(GrabDiag::SlotBodyRaw(a, 11, false));
                const std::uint32_t lay = comW & 0x7Fu, grp = comW >> 16;
                if (comW && (lay == 8 || lay == 32 || lay == 33) && grp != 0 && grp != e.group) {
                    const std::uint32_t was  = e.group;
                    const std::uint32_t word = TwcWord(grp);
                    e.group = grp;
                    int n = 0;
                    for (auto& w : e.wc)
                        if (w.hk) {
                            E::SetFilterWord(w.hk, word);
                            ++n;
                        }
                    if (LogOn())
                        logger::info("TAILWC GROUP {:08X} '{}': her ragdoll group 0x{:04X} -> 0x{:04X} - {} template(s) carry the new word now (in no world: no "
                                     "lock; each copy takes it at its next sync)", e.id, e.name, was & 0xFFFFu, grp & 0xFFFFu, n);
                }
                ++i;
            }
            if (a_route != 1 && a_route != 2) return;
            for (auto& h : pl->highActorHandles) {
                ++walked;
                auto ap = h.get();
                RE::Actor* a = ap.get();
                if (!a || a->IsPlayerRef() || a->IsDisabled() || !a->Get3D(false)) continue;
                const std::uint32_t id = a->GetFormID();
                if (FindTwc(id)) continue;
                if (auto it = g_twcRefused.find(id); it != g_twcRefused.end()) {

                    const std::uint64_t ep   = PpbEpoch::Of(id, a->Get3D(), nullptr, "the tail World Collider");
                    const bool          same = it->second == static_cast<const void*>(a->Get3D(false));
                    if (EpochRule::CaughtNote(same, g_twcRefusedEp[id], ep)) PpbEpoch::Caught("the tail World Collider's refusal", id, it->second, g_twcRefusedEp[id], ep);
                    if (EpochRule::Same(same, g_twcRefusedEp[id], ep)) continue;
                    g_twcRefused.erase(it);
                    g_twcRefusedEp.erase(id);
                }
                Found f;
                int code = 0;
                std::string why;
                ++g_twcCost.tested;
                if (!Eligible(a, f, code, why, true)) {

                    const std::uint64_t key = (static_cast<std::uint64_t>(id) << 8) | static_cast<std::uint64_t>(code);
                    if (code != kWhyNone && !(code == kWhyNotWorn && f.species == 2) && LogOn() && g_twcSkipSaid.insert(key).second)
                        logger::info("TAILWC SKIP {:08X} '{}': {} - no tail World Collider on her", id, a->GetName() ? a->GetName() : "", why);
                    continue;
                }

                const std::uint32_t comW = WordOfHk(GrabDiag::SlotBodyRaw(a, 11, false));
                const std::uint32_t lay = comW & 0x7Fu, grp = comW >> 16;
                if (!comW || !(lay == 8 || lay == 32 || lay == 33) || grp == 0) {
                    const std::string w = "her COM ragdoll body is not in a world now (no group - a template never carries group 0): tried again every second";
                    auto it = g_twcWaitSaid.find(id);
                    const bool say = it == g_twcWaitSaid.end() || it->second.first != static_cast<const void*>(f.root) || it->second.second != w;
                    if (say) {
                        g_twcWaitSaid[id] = { static_cast<const void*>(f.root), w };
                        if (LogOn()) logger::info("TAILWC WAIT {:08X} '{}': {} (said once - again only when this changes)", id, a->GetName() ? a->GetName() : "", w);
                    }
                    continue;
                }
                auto up = std::make_unique<Twc>();
                Twc& e = *up;
                e.id         = id;
                e.name       = a->GetName() ? a->GetName() : "";
                e.species    = f.species;
                e.fam        = f.fam->id;
                e.famKey     = f.fam->key ? f.fam->key : "?";
                e.group      = grp;
                e.buildScale = f.bone[0]->world.scale;
                std::string say;
                if (BuildTailWc(e, f.bone, say) <= 0) {
                    g_twcRefused[id] = static_cast<const void*>(f.root);
                    g_twcRefusedEp[id] = PpbEpoch::Of(id, a->Get3D(), nullptr, "the tail World Collider");
                    if (LogOn()) logger::info("TAILWC SKIP {:08X} '{}': {} - refused on this 3D (tried again when her 3D changes)", id, e.name, say);
                    continue;
                }
                e.root.reset(f.root);
                for (int k = 0; k < kLinks; ++k) e.bone[k].reset(f.bone[k]);
                g_twcTplMade += static_cast<std::uint64_t>(e.wcBones);
                e.ride = TwcRideNow(id, htOn, write);
                g_twcWaitSaid.erase(id);
                if (LogOn())
                    logger::info("TAILWC BUILD {:08X} '{}' {} {}: {} - rides the drawn tail: {} - offered to her PCW while she has one + neighbours' PCWs within "
                                 "6.5 m (pcwOthers {}, pcwOthersTail {}) | Havok tail or not (htEnabled / htDrive / htSpecies do not touch it; htWcRoute 0 = "
                                 "none) | {} template(s) made this session (never freed - PPB's convention)", id, e.name, e.famKey, kSpeciesName[e.species],
                                 say, TwcRideText(e, e.ride, htOn, seatB), ObjectHold::PcwOthersLevel(), ObjectHold::PcwOthersTailOn() ? 1 : 0, g_twcTplMade);
                g_twc.push_back(std::move(up));
                ++g_twcCost.built;
            }
            g_twcCost.walked += walked;
            g_twcCost.walkedMax = (std::max)(g_twcCost.walkedMax, walked);
        }

        void TwcStatsLine(Twc& e, bool a_htOn, bool a_seatB) {
            int posed = 0;
            for (const auto& w : e.wc) posed += (w.hk && w.posed) ? 1 : 0;
            std::string pcw = e.stWcFrames > 0
                                  ? fmt::format("HER PCW {:08X} gen {} on {} update(s): offered {}, copies standing {}..{} ({} listed now)", e.wcPcwOwner,
                                                e.wcPcwGen, e.stWcFrames, e.wcOffered, e.stWcLiveMin, e.stWcLiveMax, e.wcListed)
                                  : std::string("HER PCW: none this window (no PCW of hers: no Havok Converter lease, no breast hold - no copy of hers there)");
            std::string nb;
            for (std::size_t i = 0; i < e.nbrSeen.size(); ++i) nb += fmt::format("{}{:08X}", i ? ", " : "", e.nbrSeen[i]);
            if (LogOn())
                logger::info("TAILWC STATS {:08X} '{}': templates posed {}/{} now (min {} over {} frame(s)), {} row(s) | rides {} | {} | neighbours' PCWs this "
                             "window {}{}{} (pcwOthers {}, pcwOthersTail {}) | tail ghosts {}", e.id, e.name, posed, e.wcBones,
                             e.stPoseN ? e.stPosedMin : posed, e.stPoseN, e.wcRows, TwcRideText(e, e.ride, a_htOn, a_seatB), pcw, e.nbrSeen.size(),
                             nb.empty() ? "" : " [", nb.empty() ? std::string() : nb + "]", ObjectHold::PcwOthersLevel(),
                             ObjectHold::PcwOthersTailOn() ? 1 : 0, e.ghosts);
            e.stWcFrames  = 0;
            e.stWcLiveMin = 1 << 30;
            e.stWcLiveMax = 0;
            e.stPosedMin  = kLinks;
            e.stPoseN     = 0;
            e.nbrSeen.clear();
        }

        void TwcPose(bool a_htOn, bool a_write, bool a_seatB) {
            if (g_twc.empty()) return;
            const int every = static_cast<int>(Num(ObjectHold::g_tune.htStatsEveryFrames, 900.f));
            for (std::size_t i = 0; i < g_twc.size();) {
                Twc& e = *g_twc[i];
                auto* a = RE::TESForm::LookupByID<RE::Actor>(e.id);
                if (!a || a->IsDisabled() || a->Get3D(false) != e.root.get()) {
                    TwcDown(i, "her 3D is gone or was replaced", true);
                    continue;
                }
                ++e.frames;
                int posed = 0;
                for (int k = 0; k < kLinks; ++k) {
                    WcTpl& w = e.wc[k];
                    w.posed = false;
                    if (!w.hk || !e.bone[k]) continue;
                    E::RotFromNi(e.bone[k]->world.rotate, w.R);
                    const auto& tr = e.bone[k]->world.translate;
                    w.P[0] = tr.x * kS2H; w.P[1] = tr.y * kS2H; w.P[2] = tr.z * kS2H;
                    w.posed = GoodRot(w.R) && Finite(w.P, 3);
                    posed += w.posed ? 1 : 0;
                }
                e.stPosedMin = (std::min)(e.stPosedMin, posed);
                ++e.stPoseN;
                const int ride = TwcRideNow(e.id, a_htOn, a_write);
                if (ride != e.ride) {
                    e.ride = ride;
                    if (LogOn()) logger::info("TAILWC RIDE {:08X} '{}': now rides {}", e.id, e.name, TwcRideText(e, ride, a_htOn, a_seatB));
                }
                if (every > 0 && (g_frame % static_cast<std::uint64_t>(every)) == static_cast<std::uint64_t>(e.id % static_cast<std::uint32_t>(every)))
                    TwcStatsLine(e, a_htOn, a_seatB);
                ++i;
            }
        }

        void ReleaseRefs(Rig& r) {
            if (FrameLanes::HeldListOn()) {
                FrameLanes::HeldTree t;
                t.root = std::move(r.root);
                t.Take(r.anc);
                t.Take(r.comNode);
                for (auto& b : r.bone) t.Take(b);
                for (auto& v : r.mids)
                    for (auto& m : v) t.Take(m);
                FrameLanes::DeferRelease(std::move(t));
            }
            for (auto& v : r.mids) v.clear();
            for (auto& b : r.bone) b.reset();
            r.anc.reset();
            r.comNode.reset();
            r.root.reset();
        }
        void ReachLine(Rig& r, const char* a_when, bool a_seatB, bool a_proof);
        void Teardown(Rig& r, const char* a_why, bool a_say) {
            if (!r.used) return;
            if (a_say && r.rcN > 0 && r.rcKey >= 0) ReachLine(r, "at her teardown", (r.rcKey & 1) != 0, (r.rcKey & 2) != 0);
            const int s = r.slot;
            {
                std::lock_guard<std::mutex> lk(g_seam[s].mx);
                g_seam[s].id   = 0;
                g_seam[s].mode = 0;
                g_seam[s].skel = nullptr;
                for (bool& b : g_seam[s].wqOk) b = false;
                for (bool& b : g_seam[s].tqOk) b = false;

                g_seam[s].prArmed = g_seam[s].prDone = false;
                for (int k = 0; k < kLinks; ++k) { g_seam[s].prNode[k] = nullptr; g_seam[s].prWrote[k] = false; g_seam[s].psWrote[k] = false; }
            }
            int removed = 0;
            if (r.world) {
                E::WorldWriteLock lock(r.world.get());
                for (int k = kLinks - 1; k >= 0; --k) {
                    Link& l = r.link[k];
                    void* parent = k == 0 ? r.anchor : r.link[k - 1].bhk;
                    if (l.joint && l.bhk && parent) E::DestroyJointLocked(l.joint, l.bhk, parent);
                    l.joint = nullptr;
                }
                for (auto& l : r.link)
                    if (l.bhk) { E::RemoveBodyLocked(l.bhk, r.world.get()); ++removed; l.bhk = nullptr; }
                if (r.anchor) { E::RemoveBodyLocked(r.anchor, r.world.get()); ++removed; r.anchor = nullptr; }
            }

            g_slotLive[s].store(false, std::memory_order_relaxed);
            g_slotId[s].store(0, std::memory_order_relaxed);
            g_slotOwner[s].store(0, std::memory_order_relaxed);
            g_slotOwn[s].store(0, std::memory_order_relaxed);
            for (auto& c : g_pair[s]) c.store(0, std::memory_order_relaxed);

            int restored = 0, first = -1;
            for (int k = 0; k < kLinks; ++k)
                if (r.wrote[k] && r.bone[k] && SameRot(r.bone[k]->local.rotate, r.lastW[k])) {
                    r.bone[k]->local.rotate = r.rest[k];
                    ++restored;
                    if (first < 0) first = k;
                }
            if (first >= 0) {
                RE::NiUpdateData ud{};
                r.bone[first]->UpdateDownwardPass(ud, 0);
            }

            if (a_say && LogOn())
                logger::info("HTAIL DOWN {:08X} '{}': {} - {} bodies out of her world, {} bone(s) back at their build local; table 5 may take her chain again{}",
                             r.id, r.name, a_why, removed, restored,
                             FindTwc(r.id) ? " | her tail World Collider stays (TAILWC: it rides the animation now)" : "");

            ReleaseRefs(r);
            r.world.reset();
            const int slot = r.slot;
            r      = Rig{};
            r.slot = slot;
            g_live.fetch_sub(1, std::memory_order_relaxed);
        }
        void ReleaseAllImpl(const char* a_why) {
            for (auto& r : g_rig)
                if (r.used) Teardown(r, a_why, true);
        }

        bool Build(Rig& r, RE::Actor* a, const Found& f, int a_slot, std::string& a_why) {
            const auto& t   = ObjectHold::g_tune;
            const Feel  fe  = FeelOf(f.species);
            auto*       cell  = a->GetParentCell();
            RE::bhkWorld* world = cell ? cell->GetbhkWorld() : nullptr;
            if (!world) { a_why = "she is in no physics world"; return false; }

            const std::uint32_t comW = WordOfHk(GrabDiag::SlotBodyRaw(a, 11, false));
            const std::uint32_t comL = comW & 0x7Fu;
            if (!comW || !(comL == 8 || comL == 32 || comL == 33) || (comW >> 16) == 0) { a_why = "her COM ragdoll body is not in a world now (no group)"; return false; }
            const std::uint32_t grp = comW >> 16;
            std::uint32_t limbs = 0;
            int got = 0;
            for (int slot : { 0, 1, 2, 8, 9, 10 })
                for (int side = 0; side < 2; ++side) {
                    const std::uint32_t w = WordOfHk(GrabDiag::SlotBodyRaw(a, slot, side == 1));
                    const std::uint32_t l = w & 0x7Fu;
                    if (!w || !(l == 8 || l == 32 || l == 33) || (w >> 16) != grp) continue;
                    limbs |= 1u << ((w >> 8) & 0x1Fu);
                    ++got;
                }
            const bool limbsHers = got == 12;
            if (!limbsHers) limbs = kLimbsDefault;

            struct Cap { float a[3], b[3], r; };
            std::vector<Cap> caps[kLinks];
            for (int i = 0; i < f.part->count; ++i) {
                const CapsuleDescriptor::PartRide* rd = CapsuleDescriptor::RideOf(f.fam, f.part, i);
                const char* nn = rd ? CapsuleDescriptor::RideNodeName(rd->node) : nullptr;
                int k = -1;
                for (int j = 0; j < kLinks && nn; ++j)
                    if (std::strcmp(nn, kBoneName[j]) == 0) k = j;
                if (k < 0) continue;
                Cap c;
                std::memcpy(c.a, rd->a, sizeof(c.a));
                std::memcpy(c.b, rd->b, sizeof(c.b));
                c.r = f.part->caps[i].r;
                caps[k].push_back(c);
            }
            for (int k = 0; k < kLinks; ++k)
                if (caps[k].empty() || static_cast<int>(caps[k].size()) > E::kMaxListChildren) {
                    a_why = fmt::format("'{}' carries {} of his capsules (1..{} expected)", kBoneName[k], caps[k].size(), E::kMaxListChildren);
                    return false;
                }

            Xf W[kLinks];
            for (int k = 0; k < kLinks; ++k) W[k] = WorldXf(f.bone[k]);
            const Xf A = WorldXf(f.anc);
            for (int k = 0; k < kLinks; ++k)
                if (!GoodRot(W[k].R) || !Finite(W[k].t, 3)) { a_why = fmt::format("'{}' is not a proper pose now", kBoneName[k]); return false; }
            if (!GoodRot(A.R) || !Finite(A.t, 3)) { a_why = "her tail's parent node is not a proper pose now"; return false; }

            const float massAll = (std::max)(0.f, fe.mass);

            static float exA[kLinks][E::kMaxListChildren][3], exB[kLinks][E::kMaxListChildren][3], exR[kLinks][E::kMaxListChildren];
            std::memset(exA, 0, sizeof(exA));
            std::memset(exB, 0, sizeof(exB));
            std::memset(exR, 0, sizeof(exR));
            E::BodyDesc d[kLinks];
            for (int k = 0; k < kLinks; ++k) {
                const float s = W[k].s;
                float com[3]{}, zLo = 1e9f, zHi = -1e9f;
                const int n = static_cast<int>(caps[k].size());
                for (int i = 0; i < n; ++i) {
                    float ea[3], eb[3];
                    for (int c = 0; c < 3; ++c) { ea[c] = caps[k][i].a[c] * s * kS2H; eb[c] = caps[k][i].b[c] * s * kS2H; }
                    const float rm = caps[k][i].r * s * kS2H;
                    r.link[k].radU = (std::max)(i == 0 ? 0.f : r.link[k].radU, caps[k][i].r * s);
                    for (int c = 0; c < 3; ++c) com[c] += 0.5f * (ea[c] + eb[c]) / static_cast<float>(n);
                    zLo = (std::min)({ zLo, ea[2], eb[2] });
                    zHi = (std::max)({ zHi, ea[2], eb[2] });
                    if (i == 0) {
                        std::memcpy(d[k].endA, ea, sizeof(ea));
                        std::memcpy(d[k].endB, eb, sizeof(eb));
                        d[k].radiusM = rm;
                    } else {
                        std::memcpy(exA[k][i - 1], ea, sizeof(ea));
                        std::memcpy(exB[k][i - 1], eb, sizeof(eb));
                        exR[k][i - 1] = rm;
                    }
                    if (k == kLinks - 1)
                        for (const float* e : { caps[k][i].a, caps[k][i].b })
                            if (e[2] * s > r.tipU[2]) for (int c = 0; c < 3; ++c) r.tipU[c] = e[c] * s;
                }
                const float m  = (std::max)(kMinLinkKg, massAll * kMassShare[k]);
                const float L  = (std::max)(zHi - zLo, 0.01f);
                float q[4];
                E::QuatFromRot(W[k].R, q);
                d[k].posM[0] = W[k].t[0] * kS2H; d[k].posM[1] = W[k].t[1] * kS2H; d[k].posM[2] = W[k].t[2] * kS2H;
                std::memcpy(d[k].quat, q, sizeof(q));
                d[k].customEnds         = true;
                d[k].nExtra             = n - 1;
                d[k].extraA             = n > 1 ? exA[k] : nullptr;
                d[k].extraB             = n > 1 ? exB[k] : nullptr;
                d[k].extraR             = n > 1 ? exR[k] : nullptr;
                d[k].customCom          = true;
                std::memcpy(d[k].comM, com, sizeof(com));
                d[k].massKg             = m;
                d[k].inertiaIsoKgM2     = (std::max)(m * L * L / 12.f, 1e-5f);
                d[k].inertiaMult        = (std::max)(0.01f, Num(t.htInertiaMult, 2.f));
                d[k].linearDamping      = (std::max)(0.f, fe.linD);
                d[k].angularDamping     = (std::max)(0.f, fe.angD);
                d[k].gravityFactor      = 1.f;
                d[k].friction           = 0.3f;
                d[k].restitution        = 0.f;
                d[k].maxLinearVelocity  = (std::max)(0.5f, Num(t.htMaxLin, 10.f));
                d[k].maxAngularVelocity = (std::max)(0.5f, Num(t.htMaxAng, 20.f));
                d[k].filterInfo         = LinkWord(a_slot, k);
                d[k].keyframed          = false;
                r.link[k].massKg = m;
                r.link[k].nCaps  = n;
                r.link[k].inertia = d[k].inertiaIsoKgM2 * d[k].inertiaMult;
                std::memcpy(r.link[k].comM, com, sizeof(com));
            }
            E::BodyDesc da;
            {
                float q[4];
                E::QuatFromRot(A.R, q);
                da.posM[0] = A.t[0] * kS2H; da.posM[1] = A.t[1] * kS2H; da.posM[2] = A.t[2] * kS2H;
                std::memcpy(da.quat, q, sizeof(q));
                da.lengthM    = 0.05f * kS2H;
                da.radiusM    = 0.5f * kS2H;
                da.massKg     = 1.f;
                da.keyframed  = true;
                da.filterInfo = AnchorWord(a_slot);
            }

            g_slotOwner[a_slot].store(grp, std::memory_order_relaxed);
            g_slotOwn[a_slot].store(limbs, std::memory_order_relaxed);
            g_slotId[a_slot].store(a->GetFormID(), std::memory_order_relaxed);
            g_slotLive[a_slot].store(true, std::memory_order_relaxed);
            g_everBuilt.store(true, std::memory_order_relaxed);
            r.used  = true;
            r.slot  = a_slot;
            r.id    = a->GetFormID();
            r.name  = a->GetName() ? a->GetName() : "";
            r.world.reset(world);
            g_live.fetch_add(1, std::memory_order_relaxed);
            int madeB = 0, madeJ = 0;
            float bornMax = 0.f;
            {
                E::WorldWriteLock lock(world);
                r.anchor = E::CreateCapsuleBodyLocked(world, da);
                madeB += r.anchor ? 1 : 0;
                for (int k = 0; r.anchor && k < kLinks; ++k) {
                    r.link[k].bhk = E::CreateCapsuleBodyLocked(world, d[k]);
                    if (!r.link[k].bhk) break;
                    ++madeB;
                }

                const float coneR = std::clamp(fe.cone, 1.f, 175.f) * kDeg, twR = std::clamp(fe.twist, 0.f, 175.f) * kDeg;
                for (int k = 0; madeB == 1 + kLinks && k < kLinks; ++k) {
                    const Xf&  P  = k == 0 ? A : W[k - 1];
                    void*      pb = k == 0 ? r.anchor : r.link[k - 1].bhk;
                    E::JointDesc j;
                    const float dp[3] = { (W[k].t[0] - P.t[0]) * kS2H, (W[k].t[1] - P.t[1]) * kS2H, (W[k].t[2] - P.t[2]) * kS2H };
                    E::MulVecT(P.R, dp, j.pivotB);
                    j.pivotA[0] = j.pivotA[1] = j.pivotA[2] = 0.f;
                    float rel[9];
                    E::MulRotT(P.R, W[k].R, rel);
                    const float z[3] = { 0.f, 0.f, 1.f }, y[3] = { 0.f, 1.f, 0.f };
                    std::memcpy(j.twistA, z, sizeof(z));
                    std::memcpy(j.planeA, y, sizeof(y));
                    E::MulVec(rel, z, j.twistB);
                    E::MulVec(rel, y, j.planeB);
                    j.twistLo  = -twR;
                    j.twistHi  = twR;
                    j.cone     = coneR;
                    j.friction = (std::max)(0.f, fe.fric);
                    void* w = E::MakeRagdollJoint(E::HkOf(r.link[k].bhk), E::HkOf(pb), j, GroupOf(a_slot, 0), g_jointDefaults.empty() ? &g_jointDefaults : nullptr);
                    if (!w) break;
                    E::AddJointLocked(world, w, r.link[k].bhk, pb);
                    r.link[k].joint = w;
                    ++madeJ;

                    std::memcpy(r.link[k].pivB, j.pivotB, sizeof(j.pivotB));
                    std::memcpy(r.link[k].relB, rel, sizeof(rel));
                    std::memcpy(r.link[k].relNow, rel, sizeof(rel));
                    r.link[k].centred = false;
                    r.link[k].rd      = nullptr;
                    if (auto* rd = RagdollData(w)) {
                        const auto& TA = rd->atoms.transforms.transformA;
                        const auto& TB = rd->atoms.transforms.transformB;
                        float a0[3], a1[3], at[3], b0[3], b1[3], bt[3];
                        Col3(TA.rotation.col0, a0); Col3(TA.rotation.col1, a1); Col3(TA.translation, at);
                        Col3(TB.rotation.col0, b0); Col3(TB.rotation.col1, b1); Col3(TB.translation, bt);
                        float dev = 0.f;
                        for (int c = 0; c < 3; ++c) {
                            dev = (std::max)({ dev, std::fabs(a0[c] - z[c]), std::fabs(a1[c] - y[c]), std::fabs(at[c] - j.pivotA[c]),
                                               std::fabs(b0[c] - j.twistB[c]), std::fabs(b1[c] - j.planeB[c]), std::fabs(bt[c] - j.pivotB[c]) });
                        }
                        if (std::isfinite(dev) && dev < 1e-3f) {
                            r.link[k].rd = rd;
                            ++r.jointsProven;
                        }
                    }
                }

                for (int k = 0; k < kLinks && r.link[k].bhk; ++k) {
                    float R[9], P[3];
                    if (E::BodyTransform(E::HkOf(r.link[k].bhk), R, P)) {
                        const float pu[3] = { P[0] * kH2S, P[1] * kH2S, P[2] * kH2S };
                        bornMax = (std::max)(bornMax, Dist3(pu, W[k].t));
                        r.bornDegMax = (std::max)(r.bornDegMax, AngleDeg(R, W[k].R));
                    }
                }
            }
            const E::ListShapeReport lr = E::TakeListShapeReport();
            if (madeB != 1 + kLinks || madeJ != kLinks) {
                const std::string what = fmt::format("only {} of {} bodies and {} of {} joints were made", madeB, 1 + kLinks, madeJ, kLinks);
                Teardown(r, what.c_str(), true);
                a_why = "the build failed inside Havok (" + what + ")";
                return false;
            }

            r.species    = f.species;
            r.fam        = f.fam->id;
            r.famKey     = f.fam->key ? f.fam->key : "?";
            r.group      = grp;
            r.root.reset(f.root);
            r.anc.reset(f.anc);
            if (const char* cn = GrabDiag::SlotNodeName(11, false)) r.comNode.reset(f.root->GetObjectByName(RE::BSFixedString(cn)));
            for (int k = 0; k < kLinks; ++k) {
                r.bone[k].reset(f.bone[k]);
                r.mids[k].clear();
                for (auto* m : f.mids[k]) r.mids[k].emplace_back(m);
                r.rest[k] = f.bone[k]->local.rotate;
                E::RotFromNi(f.bone[k]->local.rotate, r.tgtL[k]);
                r.wrote[k] = false;
            }
            r.buildScale = f.bone[0]->world.scale;
            r.mode       = 0;
            {
                std::lock_guard<std::mutex> lk(g_seam[a_slot].mx);
                g_seam[a_slot].id   = r.id;
                g_seam[a_slot].skel = nullptr;
                g_seam[a_slot].mode = 0;
                for (int k = 0; k < kLinks; ++k) { g_seam[a_slot].idx[k] = -1; g_seam[a_slot].tqOk[k] = false; g_seam[a_slot].wqOk[k] = false; }
                g_seam[a_slot].prArmed = g_seam[a_slot].prDone = false;
                for (int k = 0; k < kLinks; ++k) { g_seam[a_slot].prNode[k] = nullptr; g_seam[a_slot].prWrote[k] = false; g_seam[a_slot].psWrote[k] = false; }
                r.seamFires = g_seam[a_slot].fires;
            }

            std::string wcSay;
            const int route = static_cast<int>(Num(t.htWcRoute, 1.f) + 0.5f);

            if (route != 1 && route != 2) wcSay = fmt::format("none (htWcRoute {})", route);
            else if (const Twc* tw = FindTwc(r.id))
                wcSay = fmt::format("TAILWC's ({} row(s) on {} bone(s){}) - it rides the bones this rig writes", tw->wcRows, tw->wcBones,
                                    route == 2 ? ", layer 56 part 18 = route W-b" : "");
            else wcSay = "TAILWC's - not made yet (its own 1 Hz scan makes it; then it rides the bones this rig writes)";
            const int tbl5 = NpcFinger::GarmentTable(r.id, 0);
            if (LogOn()) {
                std::string capsTxt, kgTxt;
                for (int k = 0; k < kLinks; ++k) {
                    capsTxt += fmt::format("{}{}", k ? "/" : "", r.link[k].nCaps);
                    kgTxt   += fmt::format("{}{:.1f}", k ? "/" : "", r.link[k].massKg);
                }
                logger::info("HTAIL BUILD {:08X} '{}' {} {}: 5 links, his capsules {} on TailBone01..05, {} kg, COM mid-link | cone {:.0f} deg, twist +-{:.0f} "
                             "deg, joint friction {:.2f} | drive {:.2f} Hz, alpha rate {:.1f}/s, tip x{:.2f}, hold-up {:.2f} | layer 56 part 15 groups "
                             "0x{:04X}-0x{:04X}, world {} | anchor on '{}' | her group 0x{:04X}; her parts the links 2-5 meet: {} ({}); never her trunk | born "
                             "at the bones: max {:.2f} u (body frame = bone frame) | scale {:.3f} | table 5: {} | her World Collider: {}{} | {}",
                             r.id, r.name, r.famKey, kSpeciesName[r.species], capsTxt, kgTxt, std::clamp(fe.cone, 1.f, 175.f),
                             std::clamp(fe.twist, 0.f, 175.f), fe.fric, fe.hz, fe.damp, 1.f - fe.tip, fe.hold, GroupOf(a_slot, 0), GroupOf(a_slot, 5),
                             fmt::ptr(world), f.anc->name.c_str() ? f.anc->name.c_str() : "?", grp, PartsText(limbs),
                             limbsHers ? "read from her ragdoll" : fmt::format("the DEFAULT layout, {} of 12 resolved", got), bornMax, r.buildScale,
                             tbl5 == 5 ? "her table-5 touch rig is RETIRED (destroyed at NpcFinger's next frame, its probe stands down for her)" : "none on her",
                             wcSay, lr.fellBack ? fmt::format(" | *** a link's capsule list FELL BACK to its first capsule: {}", lr.lastFailure) : std::string(),
                             DriveText(r.species));
                if (!g_jointDefaults.empty()) {
                    static bool said = false;
                    if (!said) { said = true; logger::info("HTAIL joints: {}", g_jointDefaults); }
                }
            }
            TailWx::OnBuild(a_slot, r.id, r.name.c_str(), kSpeciesName[r.species], LogOn());
            return true;
        }

        void Scan() {
            auto* pl = RE::ProcessLists::GetSingleton();
            auto* pc = RE::PlayerCharacter::GetSingleton();
            if (!pl || !pc) return;
            const auto& t = ObjectHold::g_tune;
            const auto  me = pc->GetPosition();
            const float range = (std::max)(0.f, Num(t.htRangeU, kRangeDefU));
            auto distOf = [&](RE::Actor* a) {
                const auto p = a->GetPosition();
                const float d[3] = { p.x - me.x, p.y - me.y, p.z - me.z };
                return Len3(d);
            };

            for (auto& r : g_rig) {
                if (!r.used) continue;
                auto* a = RE::TESForm::LookupByID<RE::Actor>(r.id);
                if (!a || a->IsDisabled()) { Teardown(r, "she is gone", true); continue; }
                Found f;
                int code = 0;
                std::string why;
                if (!Eligible(a, f, code, why)) { Teardown(r, why.empty() ? "her tail family / species is off" : why.c_str(), true); continue; }
                if (f.root != r.root.get()) { Teardown(r, "her 3D was replaced", true); continue; }
                bool same = f.anc == r.anc.get();
                for (int k = 0; k < kLinks; ++k) same = same && f.bone[k] == r.bone[k].get();
                if (!same) { Teardown(r, "her tail nodes changed", true); continue; }
                const float sc = f.bone[0]->world.scale;
                if (r.buildScale > 1e-6f && std::fabs(sc / r.buildScale - 1.f) > 0.02f) {
                    const std::string w = fmt::format("her size changed ({:.3f} -> {:.3f}): rebuilt at the next scan", r.buildScale, sc);
                    Teardown(r, w.c_str(), true);
                    continue;
                }
                if (distOf(a) > range * 1.25f) { Teardown(r, "out of range (htRangeU x 1.25)", true); continue; }
            }

            struct Cand { RE::NiPointer<RE::Actor> a; Found f; float d; };
            std::vector<Cand> cands;
            for (auto& h : pl->highActorHandles) {
                auto ap = h.get();
                RE::Actor* a = ap.get();
                if (!a || a->IsPlayerRef() || a->IsDisabled() || !a->Get3D(false)) continue;
                const std::uint32_t id = a->GetFormID();
                if (FindRig(id)) continue;
                if (auto it = g_refused.find(id); it != g_refused.end()) {

                    const std::uint64_t ep   = PpbEpoch::Of(id, a->Get3D(), nullptr, "the Havok tail");
                    const bool          same = it->second == static_cast<const void*>(a->Get3D(false));
                    if (EpochRule::CaughtNote(same, g_refusedEp[id], ep)) PpbEpoch::Caught("the Havok tail's refusal", id, it->second, g_refusedEp[id], ep);
                    if (EpochRule::Same(same, g_refusedEp[id], ep)) continue;
                    g_refused.erase(it);
                    g_refusedEp.erase(id);
                }
                const float dist = distOf(a);
                if (dist > range) {

                    if (LogOn())
                        if (const Twc* e = FindTwc(id)) {
                            const int bits = static_cast<int>(Num(t.htSpecies, 7.f) + 0.5f);
                            const void* r3 = a->Get3D(false);
                            auto it = g_farSaid.find(id);
                            if (((bits >> e->species) & 1) && (it == g_farSaid.end() || it->second != r3)) {
                                g_farSaid[id] = r3;
                                logger::info("HTAIL FAR {:08X} '{}' {} ({}): a worn vanilla tail, {:.0f} u ({:.0f} m) from you > htRangeU {:.0f} u - no Havok "
                                             "tail on her now, her tail rides the animation (her tail World Collider stands either way) | said once per 3D; "
                                             "again after she was built", id, e->name, e->famKey, kSpeciesName[e->species], dist, dist / 69.99f, range);
                            }
                        }
                    continue;
                }
                Cand c;
                int code = 0;
                std::string why;
                if (!Eligible(a, c.f, code, why)) {

                    if (!(code == kWhyNotWorn && c.f.species == 2)) SaySkip(a, code, why);
                    continue;
                }
                c.a = ap;
                c.d = dist;
                cands.push_back(std::move(c));
            }
            std::stable_sort(cands.begin(), cands.end(), [](const Cand& x, const Cand& y) { return x.d < y.d; });
            for (auto& c : cands) {
                RE::Actor* a = c.a.get();
                const int  slot = FreeSlot();
                if (slot < 0) { SaySkip(a, kWhyFull, fmt::format("every one of the {} tail slots is taken (the nearest tails first)", kMaxTails)); break; }
                if (LogOn()) {
                    auto it = g_foundSaid.find(a->GetFormID());
                    if (it == g_foundSaid.end() || it->second != static_cast<const void*>(c.f.root)) {
                        g_foundSaid[a->GetFormID()] = c.f.root;
                        logger::info("HTAIL FOUND {:08X} '{}' {} ({}): her tail = {} - skinned to TailBone01 (root) AND TailBone05 (tip), from NiSkinData::bones; "
                                     "no SMP / add-on / converter tail; no collision object on TailBone01..05 | {:.0f} u ({:.0f} m) from you, htRangeU {:.0f} u",
                                     a->GetFormID(), a->GetName() ? a->GetName() : "", c.f.fam->key ? c.f.fam->key : "?", kSpeciesName[c.f.species], c.f.shapes,
                                     c.d, c.d / 69.99f, range);
                    }
                }
                std::string why;
                Rig& r = g_rig[slot];
                r = Rig{};
                r.slot = slot;
                if (!Build(r, a, c.f, slot, why)) {

                    const bool gaveUp = why.rfind("the build failed inside Havok", 0) == 0;
                    if (gaveUp) {
                        g_refused[a->GetFormID()]   = c.f.root;
                        g_refusedEp[a->GetFormID()] = PpbEpoch::Of(a->GetFormID(), a->Get3D(), nullptr, "the Havok tail");
                    }

                    bool say = true;
                    if (!gaveUp) {
                        auto it = g_waitSaid.find(a->GetFormID());
                        say = it == g_waitSaid.end() || it->second.first != static_cast<const void*>(c.f.root) || it->second.second != why;
                        if (say) g_waitSaid[a->GetFormID()] = { static_cast<const void*>(c.f.root), why };
                    }
                    if (say && LogOn())
                        logger::info("HTAIL {} {:08X} '{}': {}{}", gaveUp ? "GAVE UP" : "WAIT", a->GetFormID(), a->GetName() ? a->GetName() : "", why,
                                     gaveUp ? std::string() : std::string(" (said once - again only when this changes)"));
                    if (r.used) Teardown(r, why.c_str(), false);
                    r      = Rig{};
                    r.slot = slot;
                } else {
                    g_waitSaid.erase(a->GetFormID());
                    g_farSaid.erase(a->GetFormID());
                }
            }
        }

        void Reseat(Rig& r, const Xf a_Wt[kLinks], const Xf& a_A, const char* a_why) {
            float q[4];
            E::QuatFromRot(a_A.R, q);
            const float pa[3] = { a_A.t[0] * kS2H, a_A.t[1] * kS2H, a_A.t[2] * kS2H };
            E::SetPose(E::HkOf(r.anchor), pa, q);
            E::ZeroVelocity(E::HkOf(r.anchor));
            for (int k = 0; k < kLinks; ++k) {
                void* hk = E::HkOf(r.link[k].bhk);
                Xf    w  = a_Wt[k];
                if (!GoodRot(w.R) || !Finite(w.t, 3)) w = WorldXf(r.bone[k].get());
                E::QuatFromRot(w.R, q);
                const float p[3] = { w.t[0] * kS2H, w.t[1] * kS2H, w.t[2] * kS2H };
                E::SetPose(hk, p, q);
                E::ZeroVelocity(hk);
                E::SetActivated(r.link[k].bhk, true);
            }
            r.havePrevTq = false;
            ++r.stReseats;
            if (LogOn() && Num(ObjectHold::g_tune.htLog, 1.f) >= 2.f) logger::info("HTAIL RESEAT {:08X} '{}': {}", r.id, r.name, a_why);
        }

        void UpdateMode(Rig& r, RE::Actor* a, float a_dt) {
            const bool limpOn = On(ObjectHold::g_tune.htLimp, true);
            auto* st = a->AsActorState();
            const auto life  = st ? st->GetLifeState() : RE::ACTOR_LIFE_STATE::kAlive;
            const int  knock = st ? static_cast<int>(st->GetKnockState()) : 0;
            const bool dead  = life == RE::ACTOR_LIFE_STATE::kDead || life == RE::ACTOR_LIFE_STATE::kDying;
            const bool rag   = a->IsInRagdollState();
            const bool want  = limpOn && (dead || rag || knock != 0);
            if (want) {
                if (r.mode != 1 && LogOn())
                    logger::info("HTAIL LIMP {:08X} '{}' ({}) - the drive lets go: real gravity, the tail drops and lies where it falls", r.id, r.name,
                                 dead ? "dead" : rag ? "ragdolled" : fmt::format("knock state {}", knock));
                r.mode = 1;
                return;
            }
            if (r.mode == 1) {
                if (!limpOn || Grounded(a)) {
                    r.mode     = 2;
                    r.recoverT = 0.f;
                    if (LogOn())
                        logger::info("HTAIL RECOVER {:08X} '{}': she stands again - the drive ramps back over {:.2f} s", r.id, r.name,
                                     (std::max)(0.f, Num(ObjectHold::g_tune.htRecoverS, 0.6f)));
                }
                return;
            }
            if (r.mode == 2) {
                r.recoverT += (std::max)(0.f, a_dt);
                if (r.recoverT >= (std::max)(0.f, Num(ObjectHold::g_tune.htRecoverS, 0.6f))) r.mode = 0;
            }
        }
        float RampOf(const Rig& r) {
            if (r.mode == 1) return 0.f;
            if (r.mode == 2) {
                const float s = (std::max)(0.f, Num(ObjectHold::g_tune.htRecoverS, 0.6f));
                return s > 1e-4f ? std::clamp(r.recoverT / s, 0.f, 1.f) : 1.f;
            }
            return 1.f;
        }

        std::string OwText(const Rig& r) {
            std::string s;
            for (int k = 0; k < kLinks; ++k)
                s += fmt::format("{}{} {}/{} ({:.1f} / {:.1f} deg)", k ? ", " : "", kBoneName[k] + 8, r.owDiff[k], r.owN[k], r.owRestDegMax[k], r.owPpbDegMax[k]);
            return s;
        }

        std::string JointsText(const Rig& r) {
            std::string s;
            for (int k = 0; k < kLinks; ++k)
                s += fmt::format("{}{}: gap {:.2f} u, at limit {}, anim vs build zero {:.0f}/{:.0f} deg, push {:.3f} m/s", k ? "; " : "", k + 1, r.stGapMax[k],
                                 r.stAtLimit[k], r.stAnimSwingMax[k], r.stAnimTwistMax[k], r.stPushMax[k]);
            return s;
        }

        void GeometryLine(Rig& r) {
            r.geoSaid = true;
            if (!LogOn()) return;
            const Feel  fe = FeelOf(r.species);
            const auto& t  = ObjectHold::g_tune;
            std::string links;
            for (int k = 0; k < kLinks; ++k) {
                const float* c = r.link[k].comM;
                links += fmt::format("{}{} pivot {:.2f} u from TailBone{:02d}'s origin in its parent, COM {:.2f} u along / {:.2f} u off the bone axis",
                                     k ? "; " : "", k + 1, Len3(r.link[k].pivB) * kH2S, k + 1, c[2] * kH2S, std::sqrt(c[0] * c[0] + c[1] * c[1]) * kH2S);
            }
            logger::info("HTAIL GEOMETRY {:08X} '{}' (once per tail): the bodies were born ON the bones (frames {:.2f} deg max; each pivot = TailBone0k's own "
                         "origin, the joint frame = the bone frame by construction) | links: {} | joints {} of {} with their frames proven (read back as built; "
                         "only those are re-centred) | window: cone {:.0f} deg, twist +-{:.0f} deg, centred on {} | hold-up once per link: {} | so far: {}",
                         r.id, r.name, r.bornDegMax, links, r.jointsProven, kLinks, std::clamp(fe.cone, 1.f, 175.f), std::clamp(fe.twist, 0.f, 175.f),
                         !On(t.htJointCentre, true) ? "the pose at the build (htJointCentre 0 = B56)"
                         : DynOn() ? "each joint's AIM, every frame (htJointCentre 1 + htDrive 1 = B58-2: her rest shape + the animation hint, without the droop)"
                                   : "the ANIMATED pose of each joint, every frame (htJointCentre 1)",
                         On(t.htHoldOnce, true) ? "yes (htHoldOnce 1: no push between a joint's ends)" : "NO (htHoldOnce 0 = B56: joints 2-5 pushed apart by g x dt x hold-up every frame)",
                         JointsText(r));
        }

        void ReachLine(Rig& r, const char* a_when, bool a_seatB, bool a_proof) {
            if (!LogOn() || r.rcN <= 0) return;
            std::string node, seam;
            for (int k = 0; k < kLinks; ++k) {
                const int nn = r.rcReached[k] + r.rcRaced[k] + r.rcLost[k];
                if (nn > 0)
                    node += fmt::format("{}{} reached {} raced {} LOST {}{} | node-vs-animation {:.1f} max / {:.1f} mean deg", node.empty() ? "" : "; ", kBoneName[k],
                                        r.rcReached[k], r.rcRaced[k], r.rcLost[k],
                                        r.rcLost[k] ? fmt::format(" ({} by the animation's own value)", r.rcLostAnim[k]) : std::string(),
                                        r.rcAnimDegMax[k], r.rcAnimN[k] ? r.rcAnimDegSum[k] / r.rcAnimN[k] : 0.f);
                if (r.rcSeamN[k] > 0)
                    seam += fmt::format("{}{} {} of {} within {:.0f} deg of what the seam wrote (max {:.1f} deg; node-vs-animation max {:.1f} deg)",
                                        seam.empty() ? "" : "; ", kBoneName[k], r.rcSeamOk[k], r.rcSeamN[k], kReachDeg, r.rcSeamDegMax[k], r.rcSeamAnimDegMax[k]);
            }
            int lost = 0, held = 0, seamN = 0, seamOk = 0;
            for (int k = 0; k < kLinks; ++k) { lost += r.rcLost[k]; held += r.rcReached[k] + r.rcRaced[k]; seamN += r.rcSeamN[k]; seamOk += r.rcSeamOk[k]; }

            std::string ww;
            for (int k = 0; k < kLinks; ++k)
                if (r.rcWwN[k] > 0) ww += fmt::format("{}{} {}/{} (max {:.1f} deg off PPB's)", ww.empty() ? "" : ", ", kBoneName[k] + 8, r.rcWwPpb[k], r.rcWwN[k], r.rcWwDegMax[k]);
            if (!ww.empty())
                node += fmt::format(" | (B57T) her bones' WORLD at that pass = what the opened render skins: still PPB's (within 0.5 deg) {} - the LOCAL verdict above "
                                    "says only whether PPB's locals survived", ww);
            const char* verdict = (held + lost + seamN) == 0 ? "NO SAMPLE (no pre-drive pass for her, nothing handed to the seam)"
                                  : (lost == 0 && seamOk == seamN) ? "REACHED: still PPB's rotation inside the physics update (after the scene render opened)"
                                  : (held == 0 && seamOk == 0) ? "NOT REACHED: re-written before her first pre-drive pass - the render saw another writer's rotation"
                                                               : "MIXED (see per bone)";
            logger::info("HTAIL REACH {:08X} '{}' seat {}{} ({}) over {} frame(s): {} | node writes: {} | seam writes: {} | world vs parent world x local max {:.2f} deg ({} "
                         "pass(es) over 1 deg = a world written directly) | CONTROL right after PPB's write: world vs parent world x local max {:.3f} deg over {} "
                         "frame(s) (must be ~0) | frames with no pre-drive pass {} (of those, held to the callback per bone {}/{}/{}/{}/{}) | other writers since "
                         "PPB's write (re-written / written, value vs build local / vs PPB, deg): {}",
                         r.id, r.name, a_seatB ? "B" : "A", a_proof ? " PROOF" : "", a_when, r.rcN, verdict, node.empty() ? "none" : node, seam.empty() ? "none" : seam,
                         r.rcWorldDegMax, r.rcWorldOver, r.rcCtlWorldDegMax, r.rcCtlN, r.rcNoPass, r.rcNoPassHeld[0], r.rcNoPassHeld[1], r.rcNoPassHeld[2],
                         r.rcNoPassHeld[3], r.rcNoPassHeld[4], OwText(r));
            r.rcN = r.rcNoPass = r.rcWorldOver = r.rcCtlN = 0;
            r.rcWorldDegMax = r.rcCtlWorldDegMax = 0.f;
            for (int k = 0; k < kLinks; ++k) {
                r.rcReached[k] = r.rcRaced[k] = r.rcLost[k] = r.rcLostAnim[k] = r.rcNoPassHeld[k] = r.rcAnimN[k] = r.rcSeamN[k] = r.rcSeamOk[k] = 0;
                r.rcAnimDegMax[k] = r.rcAnimDegSum[k] = r.rcSeamDegMax[k] = r.rcSeamAnimDegMax[k] = 0.f;
                r.rcWwN[k] = r.rcWwPpb[k] = 0;
                r.rcWwDegMax[k] = 0.f;
            }
        }

        std::string DynStatsText(Rig& r) {
            const auto& t = ObjectHold::g_tune;
            std::string s;
            if (r.dyN <= 0)
                s = fmt::format("(TL3) dynamic: no dynamic frame this window (htDrive {}{})", DynOn() ? 1 : 0, r.mode == 1 ? ", limp" : "");
            else {
                const float n = static_cast<float>(r.dyN);
                std::string bend, droop;
                for (int k = 0; k < kLinks; ++k) {
                    bend += fmt::format("{}{}: down {:+.1f}/{:+.1f} right {:+.1f}/{:+.1f} twist {:+.1f}/{:+.1f}", k ? "; " : "", k + 1, r.bendSum[k][0] / n,
                                        r.bendExt[k][0], r.bendSum[k][1] / n, r.bendExt[k][1], r.bendSum[k][2] / n, r.bendExt[k][2]);
                    droop += fmt::format("{}{:.1f}", k ? "/" : "", r.droopSum[k] / n);
                }

                std::string ph = "- (she did not turn / move enough this window)";
                if (r.phN >= 30.0) {
                    const double N = r.phN;
                    const double cxx = r.phXX - r.phX * r.phX / N, cyy = r.phYY - r.phY * r.phY / N, cxy = r.phXY - r.phX * r.phY / N;
                    const double cdd = r.phDD - r.phD * r.phD / N, cdy = r.phDY - r.phD * r.phY / N;
                    if (cxx > 1e-6 && cdd > 1e-6 && cyy >= 0.0) {
                        const double phi = std::atan2(-cdy * std::sqrt(cxx), cxy * std::sqrt(cdd)) / kDeg;
                        ph = fmt::format("{:+.0f} deg (tip yaw x{:.2f} her hips', {} moving frame(s); B57 / carry 1 ~ 0-20, M'rissi-like ~ 90-110)", phi,
                                         std::sqrt(cyy / cxx), static_cast<int>(N));
                    }
                }
                const float turn = Num(t.htTurnCarryDps, kTurnCarryDpsDef);

                std::string restOff;
                if (r.qbN > 0)
                    for (int k = 0; k < kLinks; ++k) {
                        const float m[3] = { r.qbSum[k][0] / r.qbN, r.qbSum[k][1] / r.qbN, r.qbSum[k][2] / r.qbN };
                        restOff += fmt::format("{}{:.1f}", k ? "/" : "", Len3(m));
                    }
                s = fmt::format("(TL3) dynamic over {} frame(s): bend off her REST shape per joint, signed in the parent's frame (mean/extreme deg; down + / "
                                "up -, her right + / left -, twist) {} | droop target per joint (mean deg) {} | tip below her '{}' node mean {:.1f} / min {:.1f} u, "
                                "above her feet min {:.1f} u | disturbances (a joint > {:.0f} deg off WHERE IT RESTS) {}: back within {:.0f} deg of where it rests after {} | swings after a "
                                "release {} | overshoot max {:.1f} deg | tip behind her hips {} | skipped joints (not a number) {} | spring shares max: error {:.3f}, "
                                "damping {:.3f} (< 1) | her hips' turn max {:.0f} deg/s, {} frame(s) above {:.0f} deg/s, sharp-turn rule {} | (B59-1) where each joint "
                                "rests = its quiet offset off the aim WITH the droop, deg per joint {} ({} quiet frame(s) this window; the base in use: {})",
                                r.dyN, bend, droop, r.anc ? r.anc->name.c_str() : "?", r.tipBelowSum / n, r.tipBelowMin, r.tipFeetMin, kDistDeg, r.stDist,
                                kBackDeg,
                                r.stBackN ? fmt::format("{:.2f} mean / {:.2f} max s ({} back)", r.stBackSum / r.stBackN, r.stBackMax, r.stBackN)
                                          : std::string("- (none back this window)"),
                                r.stBackN ? fmt::format("{:.1f} mean", static_cast<float>(r.stSwingsSum) / r.stBackN) : std::string("-"), r.stOverMax, ph,
                                r.stSkipped, r.stShareErrMax, r.stShareDampMax, r.stTurnMaxDps, r.stTurnOver, kFsmpTurnDps,
                                turn > 0.f ? fmt::format("{:.0f} deg/s: {} frame(s) carried, {:.0f} deg in all", turn, r.stTurnCarried, r.stTurnCarriedDeg)
                                           : std::string("off (htTurnCarryDps 0)"),
                                restOff.empty() ? std::string("- (none quiet yet)") : restOff, r.qbN,
                                r.qbPrevOk ? "the last window's" : r.qbN >= kRestQuietMin ? "this window's" : "none yet - still learning (no disturbance started)");
            }

            if (r.qbN >= kRestQuietMin) {
                for (int k = 0; k < kLinks; ++k)
                    for (int c = 0; c < 3; ++c) r.qbPrev[k][c] = r.qbSum[k][c] / static_cast<float>(r.qbN);
                r.qbPrevOk = true;
            }
            r.qbN = 0;
            for (int k = 0; k < kLinks; ++k)
                for (int c = 0; c < 3; ++c) r.qbSum[k][c] = 0.f;
            r.dyN = 0;
            for (int k = 0; k < kLinks; ++k) {
                for (int c = 0; c < 3; ++c) r.bendSum[k][c] = r.bendExt[k][c] = 0.f;
                r.droopSum[k] = 0.f;
            }
            r.tipBelowSum = 0.f;
            r.tipBelowMin = r.tipFeetMin = 1e9f;
            r.stSkipped = r.stDist = r.stBackN = r.stSwingsSum = r.stTurnOver = r.stTurnCarried = 0;
            r.stShareErrMax = r.stShareDampMax = r.stBackSum = r.stBackMax = r.stOverMax = r.stTurnMaxDps = r.stTurnCarriedDeg = 0.f;
            r.phN = r.phX = r.phY = r.phXX = r.phYY = r.phXY = r.phD = r.phDD = r.phDY = 0.0;
            return s;
        }

        std::string WcStatsText(Rig& r) {
            const Twc* tw = FindTwc(r.id);
            if (!tw)
                return fmt::format("her World Collider: none in TAILWC now (htWcRoute {} / no tail row / not made yet)",
                                   static_cast<int>(Num(ObjectHold::g_tune.htWcRoute, 1.f) + 0.5f));
            int posed = 0;
            for (const auto& w : tw->wc) posed += (w.hk && w.posed) ? 1 : 0;
            return fmt::format("her World Collider: TAILWC's - templates posed {}/{} on the bones this rig writes, tail ghosts {} (where its copies stand: "
                               "the TAILWC STATS line)", posed, tw->wcBones, tw->ghosts);
        }

        std::string AirStatsText(Rig& r) {
            constexpr const char* kN[PpbAirLaw::kKindCount] = { "other", "missile", "arrow", "flame", "cone", "beam", "lobber", "barrier", "blast", "splash" };
            const float share = PpbAir::TailShare();
            std::string s;
            if (r.airPushes <= 0)
                s = share > 0.f ? fmt::format("spell air: none felt this window (pjAirWind 1, x pjAirTail {:.2f}{})", share,
                                              DynOn() ? "" : " - htDrive 0: the air is felt at htDrive 1 only")
                                : std::string("spell air: off (pjAirWind 0)");
            else {
                std::string by;
                for (int i = 1; i < PpbAirLaw::kKindCount; ++i)
                    if (r.airByKind[i]) by += fmt::format("{}{} {}", by.empty() ? "" : ", ", kN[i], r.airByKind[i]);
                s = fmt::format("spell air: {} frame(s) pushed, {} link push(es), max dv {:.1f} u/s, catch k max {:.3f} (< 1), skipped (not a number) {} - by "
                                "kind: {} (x pjAirTail {:.2f})", r.airFrames, r.airPushes, r.airDvMax, r.airKMax, r.airSkipped, by, share);
            }
            r.airFrames = r.airPushes = r.airSkipped = 0;
            for (int& n : r.airByKind) n = 0;
            r.airDvMax = r.airKMax = 0.f;
            return s;
        }

        std::string ShapeText(const float a_sum[kLinks][3], const float a_ext[kLinks][3], int a_n) {
            std::string s;
            const float n = static_cast<float>((std::max)(1, a_n));
            for (int k = 0; k < kLinks; ++k)
                s += fmt::format("{}{}: down {:+.1f}/{:+.1f} right {:+.1f}/{:+.1f} twist {:+.1f}/{:+.1f}", k ? "; " : "", k + 1, a_sum[k][0] / n, a_ext[k][0],
                                 a_sum[k][1] / n, a_ext[k][1], a_sum[k][2] / n, a_ext[k][2]);
            return s;
        }

        std::string RestNowText(Rig& r, int a_mode) {
            const DynFeel df = DynFeelOf(r.species);
            std::string   s;
            for (int k = 0; k < kLinks; ++k) {
                float MB[9], base[9], v[3];
                BindRel(r.mids[k], k, MB);
                RestBase(r, k, a_mode, MB, base);
                ShapeDRT(MB, base, v);
                s += fmt::format("{}{}: {:+.1f}/{:+.1f}/{:+.1f}", k ? "; " : "", k + 1, v[0], v[1], v[2]);
            }

            if (a_mode == kRestModeKhaFixed || KhaRestOwn(r.species))
                return fmt::format("htKhaRestMode {} = {} - per joint vs her bind (down/right/twist deg) {} | + trims: root droop {:+.1f}, curl {:+.1f} each (+ = down){}",
                                   a_mode == kRestModeKhaFixed ? 2 : a_mode, RestModeName(a_mode), s, df.rootDroop, df.curl,
                                   a_mode == 1 ? fmt::format(" | htRestAvgS {:.2f} s, fed {}/{}/{}/{}/{} animated frame(s) so far; joint 5 (TailBone05, never "
                                                             "animated) rests at its BIND (B60-1)", RestAvgS(), r.restAvgN[0],
                                                             r.restAvgN[1], r.restAvgN[2], r.restAvgN[3], r.restAvgN[4])
                                               : std::string());
            return fmt::format("htRestMode {} = {} - per joint vs her bind (down/right/twist deg) {} | + trims: root droop {:+.1f}, curl {:+.1f} each (+ = down){}",
                               a_mode, RestModeName(a_mode), s, df.rootDroop, df.curl,
                               a_mode == 1 ? fmt::format(" | htRestAvgS {:.2f} s, fed {}/{}/{}/{}/{} animated frame(s) so far; joint 5 (TailBone05, never "
                                                         "animated) rests at its BIND (B60-1)", RestAvgS(), r.restAvgN[0],
                                                         r.restAvgN[1], r.restAvgN[2], r.restAvgN[3], r.restAvgN[4])
                                           : std::string());
        }

        std::string AnimStatsText(Rig& r) {
            const int   mode = RestModeOf(r.species);
            std::string s    = fmt::format("(B59-1) rest: {} | the ANIMATION's shape per joint, SIGNED in its parent's frame (mean/extreme deg; down + / her "
                                           "right + / twist) over {} frame(s): vs her BIND aim {} | vs the AIM in force (rest + trims + hint, no droop; {} "
                                           "frame(s)) {}",
                                           RestNowText(r, mode), r.anN, r.anN ? ShapeText(r.anBindSum, r.anBindExt, r.anN) : std::string("-"), r.anAimN,
                                           r.anAimN ? ShapeText(r.anAimSum, r.anAimExt, r.anAimN) : std::string("-"));
            r.anN = r.anAimN = 0;
            for (int k = 0; k < kLinks; ++k)
                for (int c = 0; c < 3; ++c) r.anBindSum[k][c] = r.anBindExt[k][c] = r.anAimSum[k][c] = r.anAimExt[k][c] = 0.f;
            return s;
        }

        void AnimShape(Rig& r, float a_dt, const Xf& A, const float a_rel[kLinks][9], const float a_bind[kLinks][9], const bool a_ok[kLinks],
                       float a_ancSpeedU, int a_restMode) {
            float turnDps = 1e9f;
            if (r.arPrevAOk && a_dt > 1e-4f) {
                const float d = AngleDeg(r.arPrevA, A.R);
                if (std::isfinite(d)) turnDps = d / a_dt;
            }
            std::memcpy(r.arPrevA, A.R, sizeof(r.arPrevA));
            r.arPrevAOk = GoodRot(A.R);
            bool  all = true;
            float sb[kLinks][3]{};
            for (int k = 0; k < kLinks && all; ++k) {
                all = a_ok[k];
                if (all) ShapeDRT(a_bind[k], a_rel[k], sb[k]);
                all = all && Finite(sb[k], 3);
            }
            if (!all) { r.arN = 0; return; }
            ++r.anN;
            for (int k = 0; k < kLinks; ++k)
                for (int c = 0; c < 3; ++c) {
                    r.anBindSum[k][c] += sb[k][c];
                    if (std::fabs(sb[k][c]) > std::fabs(r.anBindExt[k][c])) r.anBindExt[k][c] = sb[k][c];
                }
            if (r.aimOk) {
                float sa[kLinks][3]{};
                bool  ok = true;
                for (int k = 0; k < kLinks && ok; ++k) {
                    ShapeDRT(r.aimRel[k], a_rel[k], sa[k]);
                    ok = Finite(sa[k], 3);
                }
                if (ok) {
                    ++r.anAimN;
                    for (int k = 0; k < kLinks; ++k)
                        for (int c = 0; c < 3; ++c) {
                            r.anAimSum[k][c] += sa[k][c];
                            if (std::fabs(sa[k][c]) > std::fabs(r.anAimExt[k][c])) r.anAimExt[k][c] = sa[k][c];
                        }
                }
            }
            const bool still = r.mode == 0 && a_ancSpeedU < kStillUps && turnDps < kStillDps;
            if (!still) { r.arN = 0; return; }
            for (int k = 0; k < kLinks; ++k)
                for (int c = 0; c < 3; ++c) {
                    if (r.arN == 0) { r.arSum[k][c] = 0.f; r.arMin[k][c] = r.arMax[k][c] = sb[k][c]; }
                    r.arSum[k][c] += sb[k][c];
                    r.arMin[k][c] = (std::min)(r.arMin[k][c], sb[k][c]);
                    r.arMax[k][c] = (std::max)(r.arMax[k][c], sb[k][c]);
                }
            if (++r.arN < kAnimRestFrames) return;
            float mean[kLinks][3], moved = 0.f;
            for (int k = 0; k < kLinks; ++k)
                for (int c = 0; c < 3; ++c) {
                    mean[k][c] = r.arSum[k][c] / static_cast<float>(r.arN);
                    if (r.arSaidOk) moved = (std::max)(moved, std::fabs(mean[k][c] - r.arSaid[k][c]));
                }
            const int n = r.arN;
            r.arN = 0;
            if (r.arSaidOk && !(moved > kAnimRestDeg)) return;
            const bool first = !r.arSaidOk;
            std::memcpy(r.arSaid, mean, sizeof(mean));
            r.arSaidOk = true;
            if (!LogOn()) return;
            std::string sh, tab;
            for (int k = 0; k < kLinks; ++k) {
                sh += fmt::format("{}{}: down {:+.1f} ({:+.1f}..{:+.1f}) right {:+.1f} ({:+.1f}..{:+.1f}) twist {:+.1f} ({:+.1f}..{:+.1f})", k ? "; " : "", k + 1,
                                  mean[k][0], r.arMin[k][0], r.arMax[k][0], mean[k][1], r.arMin[k][1], r.arMax[k][1], mean[k][2], r.arMin[k][2], r.arMax[k][2]);
                const float* t = kRestTableDeg[(r.species >= 0 && r.species < 3) ? r.species : 0][k];
                tab += fmt::format("{}{:+.0f}/{:+.0f}/{:+.0f}", k ? "; " : "", t[0], t[1], t[2]);
            }
            logger::info("HTAIL ANIMREST {:08X} '{}' {}: {} - the ANIMATION's own tail shape while she stood STILL ({} frames in a row: hips < {:.0f} u/s, "
                         "turning < {:.0f} deg/s), per joint SIGNED in its parent's frame vs her BIND aim, mean (sway min..max) deg, down + / her right + / "
                         "twist: {} | the rest in force: {} | htRestMode 2's table now (PROVISIONAL - copy the means above to refine it): {} | said again only "
                         "when a mean moves > {:.0f} deg (a change, never a clock)",
                         r.id, r.name, kSpeciesName[r.species], first ? "FIRST" : fmt::format("CHANGED ({:.1f} deg on its largest axis)", moved), n, kStillUps,
                         kStillDps, sh, RestNowText(r, a_restMode), tab, kAnimRestDeg);
        }
        void StatsLine(Rig& r, bool a_seatB, bool a_proof) {
            if (!LogOn() || r.stN <= 0) return;
            std::uint32_t pairs[kKinds];
            for (int i = 0; i < kKinds; ++i) pairs[i] = g_pair[r.slot][i].exchange(0, std::memory_order_relaxed);
            std::string deg, pr;
            for (int k = 0; k < kLinks; ++k) deg += fmt::format("{}{:.1f}/{:.1f}", k ? " " : "", r.stDegMax[k], r.stDegSum[k] / r.stN);
            for (int i = 0; i < kKinds; ++i) pr += fmt::format("{}{} {}", i ? ", " : "", kKindName[i], pairs[i]);
            std::uint64_t fires = 0, writes = 0;
            {
                std::lock_guard<std::mutex> lk(g_seam[r.slot].mx);
                fires  = g_seam[r.slot].fires;
                writes = g_seam[r.slot].writes;
            }
            const std::string dynTxt = DynStatsText(r);
            const std::string wcTxt  = WcStatsText(r);
            const std::string airTxt = AirStatsText(r);
            const std::string anTxt  = AnimStatsText(r) + TailWx::StatsText(r.slot);
            logger::info("HTAIL STATS {:08X} '{}' {} over {} frame(s): deg off the animated target per link (max/mean) {} | tip off max {:.2f} / mean {:.2f} u | "
                         "pairs admitted: {} | anim stale {} | TailBone05 re-written by another writer {} (never a stand-down since B56T) | limp frames {} | write {:.1f} / max {:.1f} us ({} frames "
                         "written), drive {:.1f} / max {:.1f} us | speed-cap hits {} | reseats {} | body-vs-bone max {:.2f} u | seat {} (seam fires {}, seam "
                         "writes {}) | (B57T) hold-up once {}, window on {} | joints {} | (B58-2) drive htDrive {} | {} | {} | (B58-3) {} | {}",
                         r.id, r.name, r.mode == 1 ? "LIMP" : r.mode == 2 ? "RECOVER" : "ALIVE", r.stN, deg, r.stTipMax, r.stTipSum / r.stN, pr, r.stStale,
                         r.stCanary, r.stLimp, r.stWrites ? r.stWriteUs / r.stWrites : 0.0, r.stWriteMax, r.stWrites, r.stDriveUs / r.stN, r.stDriveMax,
                         r.stCaps, r.stReseats, r.stOffMax, a_seatB ? "B (pose-track seam)" : "A (frame callback)", fires - r.stSeamFires0,
                         writes - r.stSeamWrites0, On(ObjectHold::g_tune.htHoldOnce, true) ? 1 : 0,
                         On(ObjectHold::g_tune.htJointCentre, true) ? (DynOn() ? "the muscles' aim (htDrive 1)" : "the animation") : "the build pose",
                         JointsText(r), DynOn() ? 1 : 0, dynTxt, wcTxt, airTxt, anTxt);
            r.stN = 0;
            for (int k = 0; k < kLinks; ++k) r.stDegMax[k] = r.stDegSum[k] = 0.f;
            for (int k = 0; k < kLinks; ++k) {
                r.stGapMax[k] = r.stAnimSwingMax[k] = r.stAnimTwistMax[k] = r.stPushMax[k] = 0.f;
                r.stAtLimit[k] = 0;
            }
            r.stTipMax = r.stTipSum = r.stOffMax = 0.f;
            r.stStale = r.stCanary = r.stCaps = r.stReseats = r.stLimp = r.stWrites = 0;
            r.stWriteUs = r.stWriteMax = r.stDriveUs = r.stDriveMax = 0.0;
            r.stSeamFires0  = fires;
            r.stSeamWrites0 = writes;
            ReachLine(r, "this STATS window", a_seatB, a_proof);
            for (int k = 0; k < kLinks; ++k) { r.owN[k] = r.owDiff[k] = 0; r.owRestDegMax[k] = r.owPpbDegMax[k] = 0.f; }
        }

        void DynLine(Rig& r, float a_dt, bool a_dyn) {
            const auto& t = ObjectHold::g_tune;
            if (!a_dyn) {
                const Feel fe = FeelOf(r.species);
                logger::info("HTAIL DYN {:08X} '{}' {}: drive htDrive 0 = B57's - the world drive toward the ANIMATED pose ({:.2f} Hz, alpha rate {:.1f}/s, tip "
                             "x{:.2f}, hold-up {:.2f}; the window on {}) - the dynamic tail is OFF (the A/B)", r.id, r.name, kSpeciesName[r.species], fe.hz,
                             fe.damp, 1.f - fe.tip, fe.hold, On(t.htJointCentre, true) ? "the animation" : "the build pose");
                return;
            }
            const DynFeel df = DynFeelOf(r.species);
            std::string joints, cme;
            for (int k = 0; k < kLinks; ++k) {
                joints += fmt::format("{}{}: {:.2f} Hz, posture {:.2f} Hz, droop now {:.1f} deg", k ? "; " : "", k + 1, JointHz(df, k), PostureHz(df, k),
                                      r.droopDeg[k]);
                if (k == 0) continue;
                float M[9], tmp[9];
                std::memcpy(M, kIdent, sizeof(M));
                for (auto& m : r.mids[k]) {
                    float l[9];
                    E::RotFromNi(m->local.rotate, l);
                    E::MulRot(M, l, tmp);
                    std::memcpy(M, tmp, sizeof(M));
                }
                cme += fmt::format("{}{:.1f}", k > 1 ? "/" : "", AngleDeg(M, kIdent));
            }
            const float turn = Num(t.htTurnCarryDps, kTurnCarryDpsDef);
            logger::info("HTAIL DYN {:08X} '{}' {}: drive htDrive 1 = THE DYNAMIC TAIL (B58-2 - TL3 Option A as amended by TL4: a muscle per joint relative to "
                         "its parent link, no animation target, Havok's own velocities kept) | rest: joint 1 = TailBone01's bind in '{}' (rows (1 0 0)(0 0 -1)"
                         "(0 1 0), read on the 5 PPB skeletons) {:+.1f} deg root droop; joints 2-5 = her live CME nodes x identity (their angle off identity "
                         "{} deg) {:+.1f} deg curl each (+ = down) | animation hint {:.2f}{} | {} set: damping ratio {:.2f}, carry {:.2f} (0 = M'rissi's: "
                         "the pieces after a joint are moved, never turned), weight {:.2f} | per joint: {} | window: {} (joints proven {} of 5) | per-frame "
                         "shares at dt {:.1f} ms: error max {:.3f}, damping max {:.3f} (both < 1 by construction) | hold-up once per link x the ramp | "
                         "sharp-turn rule {}{} | (B59-1) REST SOURCE (what the muscles rest toward; the 'rest:' clause above = the BIND it is measured from): {}",
                         r.id, r.name, kSpeciesName[r.species], r.anc ? r.anc->name.c_str() : "?", df.rootDroop, cme, df.curl, df.bias,
                         df.bias > 0.f ? " (the muscles aim that share toward each joint's ANIMATED shape relative to its parent)"
                                       : " (0 = the animation is never read for the drive)",
                         KhajiitFeel(r.species) ? "the KHAJIIT" : "the ARGONIAN", df.zeta, df.carry, df.weight, joints,
                         On(t.htJointCentre, true) ? "each joint's cone / twist centred on its AIM every frame (htJointCentre 1)"
                                                   : "the pose at the build (htJointCentre 0)",
                         r.jointsProven, a_dt * 1000.f, r.shareErr, r.shareDamp,
                         turn > 0.f ? fmt::format("ON above {:.0f} deg/s (htTurnCarryDps)", turn) : std::string("off (htTurnCarryDps 0)"),
                         r.mode == 1 ? " | LIMP now (the drive lets go; the muscles start when she stands)" : r.mode == 2 ? " | RECOVER now (the muscles ramp in)" : "",
                         RestNowText(r, RestModeOf(r.species)));
        }

        void DynReceipts(Rig& r, RE::Actor* a, const Xf& A, const float RA[9], const float PA[3], const float RB[kLinks][9], const float PB[kLinks][3],
                         const float sDroop[kLinks][3], const float Rs[kLinks][9], float a_dt, float a_ancSpeedU) {
            ++r.dyN;
            for (int k = 0; k < kLinks; ++k) {
                float relS[9], D[9], sw = 0.f, tw = 0.f;
                E::MulRotT(k == 0 ? RA : RB[k - 1], RB[k], relS);
                E::MulRotT(r.aimRel[k], relS, D);
                SwingTwistDeg(r.aimRel[k], relS, sw, tw);
                const float v[3] = { std::atan2(-D[5], D[8]) / kDeg, std::atan2(D[2], D[8]) / kDeg, tw };
                for (int c = 0; c < 3; ++c) {
                    if (!std::isfinite(v[c])) continue;
                    r.bendSum[k][c] += v[c];
                    if (std::fabs(v[c]) > std::fabs(r.bendExt[k][c])) r.bendExt[k][c] = v[c];
                }
                r.droopSum[k] += r.droopDeg[k];
            }

            {
                const float rp[3] = { (PB[4][0] - PA[0]) * kH2S, (PB[4][1] - PA[1]) * kH2S, (PB[4][2] - PA[2]) * kH2S };
                float rl[3], ps[3], tl[3];
                E::MulVecT(RA, rp, rl);
                E::MulVec(A.R, rl, ps);
                E::MulVec(Rs[4], r.tipU, tl);
                const float tz    = A.t[2] + ps[2] + tl[2];
                const float below = A.t[2] - tz, feet = tz - a->GetPosition().z;
                if (std::isfinite(below) && std::isfinite(feet)) {
                    r.tipBelowSum += below;
                    r.tipBelowMin = (std::min)(r.tipBelowMin, below);
                    r.tipFeetMin  = (std::min)(r.tipFeetMin, feet);
                }
            }

            float tipSim[3], te[3];
            {
                const float tu[3] = { r.tipU[0] * kS2H, r.tipU[1] * kS2H, r.tipU[2] * kS2H };
                float Ra[9], Rd[9], t1[9], P[3], tl[3];
                RotFromRotVec(sDroop[0], Rd);
                E::MulRot(RA, r.aimRel[0], t1);
                E::MulRot(Rd, t1, Ra);
                std::memcpy(P, PB[0], sizeof(P));
                for (int k = 1; k < kLinks; ++k) {
                    float pv[3];
                    E::MulVec(Ra, r.link[k].pivB, pv);
                    for (int c = 0; c < 3; ++c) P[c] += pv[c];
                    RotFromRotVec(sDroop[k], Rd);
                    E::MulRot(Ra, r.aimRel[k], t1);
                    E::MulRot(Rd, t1, Ra);
                }
                E::MulVec(Ra, tu, tl);
                float ts[3];
                E::MulVec(RB[4], tu, ts);
                for (int c = 0; c < 3; ++c) {
                    tipSim[c] = PB[4][c] + ts[c];
                    te[c]     = (tipSim[c] - (P[c] + tl[c])) * kH2S;
                }
            }
            {
                float pv[kLinks][3];
                for (int k = 0; k < kLinks; ++k) std::memcpy(pv[k], r.link[k].pivB, sizeof(pv[k]));
                TailWx::NoteTip(r.slot, te, RA, r.aimRel, sDroop, PB[0], pv, r.tipU, RB[4], PB[4]);
            }
            r.dynT += a_dt;

            const bool haveBase = r.qbPrevOk || r.qbN >= kRestQuietMin;
            float      base[kLinks][3]{};
            for (int k = 0; k < kLinks; ++k)
                for (int c = 0; c < 3; ++c)
                    base[k][c] = r.qbPrevOk ? r.qbPrev[k][c] : r.qbN > 0 ? r.qbSum[k][c] / static_cast<float>(r.qbN) : 0.f;
            float emax = 0.f;
            for (int k = 0; k < kLinks; ++k) {
                const float d[3] = { r.errVec[k][0] - base[k][0], r.errVec[k][1] - base[k][1], r.errVec[k][2] - base[k][2] };
                const float dl   = Len3(d);
                if (std::isfinite(dl)) emax = (std::max)(emax, dl);
            }
            if (!haveBase && !r.epOn) emax = 0.f;
            if (Finite(te, 3) && std::isfinite(emax)) {
                if (emax > kDistDeg) {
                    if (!r.epOn) {
                        r.epOn = true;
                        ++r.stDist;
                    }
                    r.epRel = false;
                } else if (r.epOn) {
                    if (!r.epRel) {
                        r.epRel  = true;
                        r.epRelT = r.dynT;
                        const float n = Len3(te);
                        for (int c = 0; c < 3; ++c) r.epN0[c] = n > 1e-4f ? te[c] / n : 0.f;
                        r.epPrevD  = n;
                        r.epPrevDd = 0.f;
                        r.epSwings = 0;
                        r.epOver   = 0.f;
                    } else {
                        const float d = Dot3(te, r.epN0), dd = d - r.epPrevD;
                        if (r.epPrevDd != 0.f && dd * r.epPrevDd < 0.f && std::fabs(r.epPrevD) > 1.f) ++r.epSwings;
                        if (dd != 0.f) r.epPrevDd = dd;
                        r.epPrevD = d;
                        if (d < 0.f) r.epOver = (std::max)(r.epOver, emax);
                    }
                    if (emax <= kBackDeg) {
                        const float back = r.dynT - r.epRelT;
                        ++r.stBackN;
                        r.stBackSum += back;
                        r.stBackMax = (std::max)(r.stBackMax, back);
                        r.stOverMax = (std::max)(r.stOverMax, r.epOver);
                        r.stSwingsSum += r.epSwings;
                        r.epOn = false;
                    }
                }
            }

            if (r.qbSkip > 0) --r.qbSkip;
            else if (!r.epOn && Finite(&r.errVec[0][0], kLinks * 3)) {
                for (int k = 0; k < kLinks; ++k)
                    for (int c = 0; c < 3; ++c) r.qbSum[k][c] += r.errVec[k][c];
                ++r.qbN;
            }

            {
                const float dA[3] = { -A.R[1], -A.R[4], -A.R[7] };
                const float tv[3] = { tipSim[0] - PB[0][0], tipSim[1] - PB[0][1], tipSim[2] - PB[0][2] };
                const float x = std::atan2(dA[1], dA[0]), y = std::atan2(tv[1], tv[0]);
                if (std::isfinite(x) && std::isfinite(y)) {
                    if (!r.phHave) {
                        r.phHave  = true;
                        r.phPrevX = x;
                        r.phPrevY = y;
                        r.phXu = r.phYu = 0.f;
                    } else if (a_dt > 1e-4f) {
                        const float dx = std::remainder(x - r.phPrevX, kTwoPi), dy = std::remainder(y - r.phPrevY, kTwoPi);
                        r.phPrevX = x;
                        r.phPrevY = y;
                        r.phXu += dx;
                        r.phYu += dy;
                        const float xd = dx / kDeg / a_dt;
                        if (std::fabs(xd) > 5.f || a_ancSpeedU > 20.f) {
                            const double X = r.phXu / kDeg, Y = r.phYu / kDeg, Dd = xd;
                            r.phN += 1.0;
                            r.phX += X;
                            r.phY += Y;
                            r.phXX += X * X;
                            r.phYY += Y * Y;
                            r.phXY += X * Y;
                            r.phD += Dd;
                            r.phDD += Dd * Dd;
                            r.phDY += Dd * Y;
                        }
                    }
                }
            }
            r.stShareErrMax  = (std::max)(r.stShareErrMax, r.shareErr);
            r.stShareDampMax = (std::max)(r.stShareDampMax, r.shareDamp);
        }

        void FrameRig(Rig& r, float a_dt, bool a_seatB, bool a_proof, float a_proofRad, bool a_write) {
            auto* a = RE::TESForm::LookupByID<RE::Actor>(r.id);
            if (!a || a->IsDisabled() || a->Get3D(false) != r.root.get()) { Teardown(r, "her 3D is gone or was replaced", true); return; }
            auto* cell = a->GetParentCell();
            if ((cell ? cell->GetbhkWorld() : nullptr) != r.world.get()) { Teardown(r, "her physics world changed (a cell change)", true); return; }
            ++r.frames;

            if (r.comNode) {
                const std::uint32_t w = WordOfNode(r.comNode.get()), lay = w & 0x7Fu;
                if (w && (lay == 8 || lay == 32 || lay == 33) && (w >> 16) != 0 && (w >> 16) != r.group) {
                    const std::uint32_t was = r.group;
                    r.group = w >> 16;
                    g_slotOwner[r.slot].store(r.group, std::memory_order_relaxed);
                    {
                        E::WorldWriteLock lock(r.world.get());
                        for (auto& l : r.link)
                            if (l.bhk) E::RefilterLocked(r.world.get(), l.bhk);
                    }

                    if (LogOn())
                        logger::info("HTAIL {:08X} '{}': her ragdoll group 0x{:04X} -> 0x{:04X} - her tail re-filtered; her World Collider: TAILWC's (it "
                                     "follows the group at its own 1 Hz scan)", r.id, r.name, was & 0xFFFFu, r.group & 0xFFFFu);
                }
            }
            UpdateMode(r, a, a_dt);
            const auto& t = ObjectHold::g_tune;

            for (int k = 0; k < kLinks; ++k) {
                if (!r.wrote[k]) continue;
                ++r.owN[k];
                const RE::NiMatrix3& L = r.bone[k]->local.rotate;
                if (SameRot(L, r.lastW[k])) continue;
                ++r.owDiff[k];
                if (k == kLinks - 1) ++r.stCanary;
                float m[9], w[9], b[9];
                E::RotFromNi(L, m);
                E::RotFromNi(r.lastW[k], w);
                E::RotFromNi(r.rest[k], b);
                r.owRestDegMax[k] = (std::max)(r.owRestDegMax[k], AngleDeg(m, b));
                r.owPpbDegMax[k]  = (std::max)(r.owPpbDegMax[k], AngleDeg(m, w));
            }
            if (!r.owSaid && r.owN[kLinks - 1] >= kReachFrames) {
                r.owSaid = true;
                if (LogOn())
                    logger::info("HTAIL OTHER WRITER {:08X} '{}': between PPB's write and its next callback her tail bones were re-written (re-written / written, "
                                 "the value left vs her build local / vs PPB's write, deg): {} - B55 stood a tail down for TailBone05's share; B56T keeps the "
                                 "tail (that value is the bone's target, PPB writes after it) - the HTAIL REACH line says whether PPB's write is drawn",
                                 r.id, r.name, OwText(r));
            }

            {
                const int key = (a_seatB ? 1 : 0) + (a_proof ? 2 : 0);
                if (key != r.rcKey) {
                    if (r.rcKey >= 0) ReachLine(r, "before the setting changed", (r.rcKey & 1) != 0, (r.rcKey & 2) != 0);
                    r.rcKey       = key;
                    r.rcFirstSaid = false;
                }
                bool armed = false, done = false, wrote[kLinks]{}, held[kLinks]{}, animOk[kLinks]{}, psW[kLinks]{}, wwOk[kLinks]{};
                float animDeg[kLinks]{}, worldDeg = 0.f, psQ[kLinks][4]{}, psTq[kLinks][4]{}, wwDeg[kLinks]{};
                RE::NiMatrix3 W[kLinks]{};
                {
                    std::lock_guard<std::mutex> lk(g_seam[r.slot].mx);
                    Seam& sm = g_seam[r.slot];
                    armed    = sm.prArmed;
                    done     = sm.prDone;
                    worldDeg = sm.prWorldDeg;
                    for (int k = 0; k < kLinks; ++k) {
                        wrote[k]  = sm.prWrote[k];
                        W[k]      = sm.prW[k];
                        held[k]   = sm.prHeld[k];
                        animOk[k] = sm.prAnimOk[k];
                        animDeg[k] = sm.prAnimDeg[k];
                        wwOk[k]   = sm.prWwOk[k];
                        wwDeg[k]  = sm.prWwDeg[k];
                        sm.prWwOk[k] = false;
                        psW[k]    = sm.psWrote[k];
                        std::memcpy(psQ[k], sm.psQ[k], sizeof(psQ[k]));
                        std::memcpy(psTq[k], sm.psTq[k], sizeof(psTq[k]));
                        sm.prWrote[k] = false;
                        sm.psWrote[k] = false;
                    }
                    sm.prArmed = sm.prDone = false;
                }
                bool any = false;
                for (int k = 0; k < kLinks; ++k) {
                    const RE::NiMatrix3& L = r.bone[k]->local.rotate;
                    if (armed && wrote[k]) {
                        any = true;
                        const bool heldNow = SameRot(L, W[k]);
                        if (!done)
                            r.rcNoPassHeld[k] += heldNow ? 1 : 0;
                        else {
                            if (held[k]) ++(heldNow ? r.rcReached[k] : r.rcRaced[k]);
                            else {
                                ++r.rcLost[k];
                                if (animOk[k] && animDeg[k] < 0.5f) ++r.rcLostAnim[k];
                            }
                            if (animOk[k]) {
                                r.rcAnimDegMax[k] = (std::max)(r.rcAnimDegMax[k], animDeg[k]);
                                r.rcAnimDegSum[k] += animDeg[k];
                                ++r.rcAnimN[k];
                            }
                            if (wwOk[k]) {
                                ++r.rcWwN[k];
                                r.rcWwPpb[k] += wwDeg[k] <= 0.5f ? 1 : 0;
                                r.rcWwDegMax[k] = (std::max)(r.rcWwDegMax[k], wwDeg[k]);
                            }
                        }
                    }
                    if (psW[k]) {
                        any = true;
                        float m[9], s[9], a[9];
                        E::RotFromNi(L, m);
                        E::RotFromQuat(psQ[k], s);
                        E::RotFromQuat(psTq[k], a);
                        const float d = AngleDeg(m, s);
                        ++r.rcSeamN[k];
                        r.rcSeamOk[k] += d <= kReachDeg ? 1 : 0;
                        r.rcSeamDegMax[k]     = (std::max)(r.rcSeamDegMax[k], d);
                        r.rcSeamAnimDegMax[k] = (std::max)(r.rcSeamAnimDegMax[k], AngleDeg(m, a));
                    }
                }
                if (any) {
                    ++r.rcN;
                    if (armed && !done) ++r.rcNoPass;
                    if (done) {
                        r.rcWorldDegMax = (std::max)(r.rcWorldDegMax, worldDeg);
                        r.rcWorldOver += worldDeg > 1.f ? 1 : 0;
                    }
                }
                if (!r.rcFirstSaid && r.rcN >= kReachFrames) {
                    r.rcFirstSaid = true;
                    ReachLine(r, "the first window of this setting", a_seatB, a_proof);
                }
            }

            bool fired = false;
            bool fresh[kLinks]{};
            if (a_seatB) {
                std::lock_guard<std::mutex> lk(g_seam[r.slot].mx);
                Seam& sm = g_seam[r.slot];
                fired = sm.fires != r.seamFires;
                r.seamFires = sm.fires;
                for (int k = 0; k < kLinks; ++k) {
                    r.track[k] = sm.skel && sm.idx[k] >= 0;
                    if (fired && r.track[k] && sm.tqOk[k]) {
                        float m[9];
                        E::RotFromQuat(sm.tq[k], m);
                        if (GoodRot(m)) { std::memcpy(r.tgtL[k], m, sizeof(m)); fresh[k] = true; }
                    }
                }
            }
            for (int k = 0; k < kLinks; ++k) {
                if (a_seatB && fired && r.track[k]) continue;
                const RE::NiMatrix3& L = r.bone[k]->local.rotate;
                if (r.wrote[k] && SameRot(L, r.lastW[k])) { r.stStale += k < kLinks - 1 ? 1 : 0; continue; }
                float m[9];
                E::RotFromNi(L, m);
                if (GoodRot(m)) { std::memcpy(r.tgtL[k], m, sizeof(m)); fresh[k] = true; }
            }

            const Xf A = WorldXf(r.anc.get());
            Xf Wt[kLinks];
            {
                Xf P = A;
                for (int k = 0; k < kLinks; ++k) {
                    if (k) {
                        P = Wt[k - 1];
                        for (auto& m : r.mids[k]) P = Mul(P, LocalXf(m.get()));
                    }
                    Xf L = LocalXf(r.bone[k].get());
                    std::memcpy(L.R, r.tgtL[k], sizeof(L.R));
                    Wt[k] = Mul(P, L);
                }
            }
            bool targetsOk = GoodRot(A.R) && Finite(A.t, 3);
            for (int k = 0; k < kLinks; ++k) targetsOk = targetsOk && GoodRot(Wt[k].R) && Finite(Wt[k].t, 3);
            const bool jump = r.havePrevAnc && Dist3(A.t, r.prevAncU) > kReseatJumpU;
            const float ancSpeedU = (r.havePrevAnc && a_dt > 1e-4f) ? Dist3(A.t, r.prevAncU) / a_dt : 0.f;
            std::memcpy(r.prevAncU, A.t, sizeof(A.t));
            r.havePrevAnc = true;

            const int restMode = RestModeOf(r.species);
            if (restMode != r.restModeWas) {
                if (r.restModeWas >= 0) {
                    r.qbSkip   = kReachFrames;
                    r.qbN      = 0;
                    r.qbPrevOk = false;
                    r.epOn     = false;
                    for (int k = 0; k < kLinks; ++k)
                        for (int c = 0; c < 3; ++c) r.qbSum[k][c] = 0.f;
                }
                r.restModeWas = restMode;
            }
            float relA[kLinks][9]{}, bindA[kLinks][9]{};
            bool  relAOk[kLinks]{};
            for (int k = 0; k < kLinks; ++k) {
                BindRel(r.mids[k], k, bindA[k]);
                E::MulRotT(k == 0 ? A.R : Wt[k - 1].R, Wt[k].R, relA[k]);
                relAOk[k] = targetsOk && GoodRot(relA[k]) && GoodRot(bindA[k]);
            }
            if (r.mode == 0 && targetsOk && !jump && a_dt > 1e-4f && a_dt <= kReseatDtS) {
                const float b = 1.f - std::exp(-a_dt / RestAvgS());
                if (b > 0.f && b < 1.f)
                    for (int k = 0; k < kLinks; ++k) {
                        if (!fresh[k] || !relAOk[k]) continue;
                        SeedRest(r, k, bindA[k]);
                        if (!r.restAvgOk[k]) continue;
                        float qs[4], qn[4];
                        E::QuatFromRot(relA[k], qs);
                        E::NlerpQuat(r.restAvgQ[k], qs, b, qn);
                        const float nn = std::sqrt(qn[0] * qn[0] + qn[1] * qn[1] + qn[2] * qn[2] + qn[3] * qn[3]);
                        if (!Finite(qn, 4) || !(nn > 0.99f && nn < 1.01f)) continue;
                        std::memcpy(r.restAvgQ[k], qn, sizeof(qn));
                        ++r.restAvgN[k];
                    }
            }

            const bool dyn = DynOn();
            r.aimOk = false;
            float sDroop[kLinks][3]{};

            float RA[9], PA[3], RB[kLinks][9], PB[kLinks][3], VB[kLinks][3], WB[kLinks][3];
            bool  rdOk = false, reseated = false, drove = false;

            static_assert(kMaxTails <= TailWx::kSlots && kLinks == PpbWeatherLaw::kLinks, "the weather's slots / links = the tail's");
            PpbWeatherLaw::DriveFrame wxf;
            TailWx::Begin(wxf, r.slot, a);
            const auto t0 = std::chrono::steady_clock::now();
            {
                E::WorldWriteLock lock(r.world.get());
                const char* why = !targetsOk ? "her tail's pose is not a number this frame" : (a_dt > kReseatDtS ? "a long frame (a load / a menu)"
                                                                                                                 : (jump ? "her tail's parent jumped (a teleport)" : nullptr));
                if (!why) {
                    rdOk = E::BodyTransform(E::HkOf(r.anchor), RA, PA);
                    for (int k = 0; k < kLinks && rdOk; ++k) {
                        rdOk = E::BodyTransform(E::HkOf(r.link[k].bhk), RB[k], PB[k]) && E::GetVelocity(E::HkOf(r.link[k].bhk), VB[k], WB[k]);
                        rdOk = rdOk && GoodRot(RB[k]) && Finite(PB[k], 3) && Finite(VB[k], 3) && Finite(WB[k], 3);
                    }
                    rdOk = rdOk && GoodRot(RA) && Finite(PA, 3);
                    if (!rdOk) why = "a body transform was not a number";
                }
                if (why) {
                    Reseat(r, Wt, A, why);
                    reseated = true;
                } else if (a_dt > 1e-4f) {
                    drove = true;

                    if (dyn) {
                        float qa0[4], qan[4], qi[4], dq[4], rv[3];
                        E::QuatFromRot(RA, qa0);
                        E::QuatFromRot(A.R, qan);
                        QuatConj(qa0, qi);
                        E::QuatMul(qan, qi, dq);
                        E::QuatRotVec(dq, rv);
                        const float ang = Len3(rv);
                        const float dps = std::isfinite(ang) ? ang / kDeg / a_dt : 0.f;
                        r.stTurnMaxDps = (std::max)(r.stTurnMaxDps, dps);
                        r.stTurnOver += dps > kFsmpTurnDps ? 1 : 0;
                        const float lim = Num(t.htTurnCarryDps, kTurnCarryDpsDef);
                        const float allow = lim * kDeg * a_dt;
                        if (lim > 0.f && r.mode != 1 && std::isfinite(ang) && ang > 1e-6f && ang > allow) {
                            const float ex = ang - allow, f = ex / ang;
                            const float sh = std::sin(0.5f * ex) / ang;
                            const float Eq[4] = { rv[0] * sh, rv[1] * sh, rv[2] * sh, std::cos(0.5f * ex) };
                            float ER[9];
                            E::RotFromQuat(Eq, ER);
                            const float mv[3] = { (A.t[0] * kS2H - PA[0]) * f, (A.t[1] * kS2H - PA[1]) * f, (A.t[2] * kS2H - PA[2]) * f };
                            if (GoodRot(ER) && Finite(mv, 3)) {
                                float q[4], R2[9];
                                E::MulRot(ER, RA, R2);
                                const float pa2[3] = { PA[0] + mv[0], PA[1] + mv[1], PA[2] + mv[2] };
                                E::QuatFromRot(R2, q);
                                E::SetPose(E::HkOf(r.anchor), pa2, q);
                                std::memcpy(RA, R2, sizeof(R2));
                                for (int k = 0; k < kLinks; ++k) {
                                    void* hk = E::HkOf(r.link[k].bhk);
                                    const float d[3] = { PB[k][0] - PA[0], PB[k][1] - PA[1], PB[k][2] - PA[2] };
                                    float rd[3], nv[3], nw[3], Rk[9];
                                    E::MulVec(ER, d, rd);
                                    E::MulVec(ER, VB[k], nv);
                                    E::MulVec(ER, WB[k], nw);
                                    E::MulRot(ER, RB[k], Rk);
                                    const float np[3] = { PA[0] + rd[0] + mv[0], PA[1] + rd[1] + mv[1], PA[2] + rd[2] + mv[2] };
                                    E::QuatFromRot(Rk, q);
                                    E::SetPose(hk, np, q);
                                    E::SetVelocity(hk, nv, nw);
                                    std::memcpy(RB[k], Rk, sizeof(Rk));
                                    std::memcpy(PB[k], np, sizeof(np));
                                    std::memcpy(VB[k], nv, sizeof(nv));
                                    std::memcpy(WB[k], nw, sizeof(nw));
                                }
                                std::memcpy(PA, pa2, sizeof(pa2));
                                ++r.stTurnCarried;
                                r.stTurnCarriedDeg += ex / kDeg;
                            }
                        }
                    }

                    float qA[4];
                    E::QuatFromRot(A.R, qA);
                    const float pA[3] = { A.t[0] * kS2H, A.t[1] * kS2H, A.t[2] * kS2H };
                    const float inv   = 1.f / a_dt;
                    E::KeyframeTo(E::HkOf(r.anchor), pA, qA, inv);

                    const Feel  fe     = FeelOf(r.species);
                    const float ramp   = RampOf(r);
                    const float aMax   = std::clamp(Num(t.htAlphaMax, 0.9f), 0.01f, 0.95f);
                    const float alpha  = std::clamp(a_dt * (std::max)(0.f, fe.damp), 0.f, aMax);
                    const float alphaL = std::clamp(a_dt * (std::max)(0.f, Num(t.htLimpDamp, 2.f)), 0.f, aMax);
                    const float maxLin = (std::max)(0.5f, Num(t.htMaxLin, 10.f)), maxAng = (std::max)(0.5f, Num(t.htMaxAng, 20.f));
                    float g[3] = { 0.f, 0.f, 0.f };
                    if (auto* hw = static_cast<RE::hkpWorld*>(E::GetHkpWorld(r.world.get()))) {
                        alignas(16) float gv[4];
                        _mm_store_ps(gv, hw->gravity.quad);
                        if (Finite(gv, 3) && Len3(gv) < 100.f) std::memcpy(g, gv, sizeof(g));
                    }
                    const float hold = (std::max)(0.f, fe.hold) * ramp;

                    const bool holdOnce = On(t.htHoldOnce, true);
                    float vC[kLinks][3], wC[kLinks][3], com[kLinks][3], vK[kLinks][3];
                    for (int k = 0; k < kLinks; ++k) {
                        float cw[3];
                        E::MulVec(RB[k], r.link[k].comM, cw);
                        for (int c = 0; c < 3; ++c) com[k][c] = PB[k][c] + cw[c];
                    }

                    if (!dyn) {
                    for (int k = 0; k < kLinks; ++k) {
                        float qT[4], qB[4], qi[4], dq[4], e[3], ws[3]{};
                        E::QuatFromRot(Wt[k].R, qT);
                        E::QuatFromRot(RB[k], qB);
                        QuatConj(qB, qi);
                        E::QuatMul(qT, qi, dq);
                        E::QuatRotVec(dq, e);
                        if (r.havePrevTq) {
                            float pi[4], d2[4];
                            QuatConj(r.prevTq[k], pi);
                            E::QuatMul(qT, pi, d2);
                            E::QuatRotVec(d2, ws);
                            for (float& x : ws) x *= inv;
                            const float n = Len3(ws);
                            if (n > kTargetWMax) for (float& x : ws) x *= kTargetWMax / n;
                        }
                        std::memcpy(r.prevTq[k], qT, sizeof(qT));
                        if (r.mode == 1) {
                            for (int c = 0; c < 3; ++c) { wC[k][c] = (1.f - alphaL) * WB[k][c]; vC[k][c] = VB[k][c]; vK[k][c] = VB[k][c]; }
                        } else {
                            const float K = kTwoPi * (std::max)(0.f, fe.hz) * (1.f - std::clamp(fe.tip, 0.f, 1.f) * static_cast<float>(k) / 4.f);
                            for (int c = 0; c < 3; ++c) wC[k][c] = (1.f - alpha) * WB[k][c] + alpha * ramp * (ws[c] + K * e[c]);
                            float vp[3];
                            if (k == 0) {
                                for (int c = 0; c < 3; ++c) vp[c] = (Wt[0].t[c] * kS2H - PB[0][c]) * inv;
                                const float n = Len3(vp);
                                if (n > maxLin) for (float& x : vp) x *= maxLin / n;
                            } else {
                                const float rp[3] = { PB[k][0] - com[k - 1][0], PB[k][1] - com[k - 1][1], PB[k][2] - com[k - 1][2] };
                                float x[3];
                                Cross3(wC[k - 1], rp, x);
                                const float* src = holdOnce ? vK[k - 1] : vC[k - 1];
                                for (int c = 0; c < 3; ++c) vp[c] = src[c] + x[c];

                                float mis[3];
                                for (int c = 0; c < 3; ++c) mis[c] = vp[c] - g[c] * a_dt * hold - (vC[k - 1][c] + x[c]);
                                const float pm = Len3(mis);
                                if (std::isfinite(pm)) r.stPushMax[k] = (std::max)(r.stPushMax[k], pm);
                            }
                            const float rc[3] = { com[k][0] - PB[k][0], com[k][1] - PB[k][1], com[k][2] - PB[k][2] };
                            float x[3];
                            Cross3(wC[k], rc, x);
                            for (int c = 0; c < 3; ++c) {
                                vK[k][c] = vp[c] + x[c];
                                vC[k][c] = vK[k][c] - g[c] * a_dt * hold;
                            }
                        }
                        if (Len3(vC[k]) > maxLin || Len3(wC[k]) > maxAng) ++r.stCaps;
                        E::SetVelocity(E::HkOf(r.link[k].bhk), vC[k], wC[k]);
                    }
                    } else {

                    const DynFeel df = DynFeelOf(r.species);
                    TailWx::Links(wxf, com, VB, g);
                    float V[kLinks][3], W[kLinks][3];
                    for (int k = 0; k < kLinks; ++k) {
                        std::memcpy(V[k], VB[k], sizeof(V[k]));
                        std::memcpy(W[k], WB[k], sizeof(W[k]));
                        float qT[4];
                        E::QuatFromRot(Wt[k].R, qT);
                        std::memcpy(r.prevTq[k], qT, sizeof(qT));
                    }
                    r.shareErr = r.shareDamp = 0.f;
                    if (r.mode == 1) {
                        for (int k = 0; k < kLinks; ++k)
                            for (int c = 0; c < 3; ++c) { W[k][c] = (1.f - alphaL) * WB[k][c]; V[k][c] = VB[k][c]; }
                    } else {

                        float WA[3]{}, VA[3]{};
                        if (!E::GetVelocity(E::HkOf(r.anchor), VA, WA) || !Finite(WA, 3)) WA[0] = WA[1] = WA[2] = 0.f;

                        for (int k = 0; k < kLinks; ++k) {
                            float M[9], tmp[9];
                            std::memcpy(M, kIdent, sizeof(M));
                            for (auto& m : r.mids[k]) {
                                float l[9];
                                E::RotFromNi(m->local.rotate, l);
                                if (!GoodRot(l)) continue;
                                E::MulRot(M, l, tmp);
                                std::memcpy(M, tmp, sizeof(M));
                            }
                            float MB[9], D[9], rest[9], base[9];
                            E::MulRot(M, k == 0 ? kBindLocal01 : kIdent, MB);

                            RestBase(r, k, restMode, MB, base);
                            RotX((k == 0 ? df.rootDroop : df.curl) * kDeg, D);
                            E::MulRot(base, D, rest);
                            float* aim = r.aimRel[k];
                            if (df.bias > 0.f) {
                                float relT[9], qr[4], qt[4], qo[4];
                                E::MulRotT(k == 0 ? A.R : Wt[k - 1].R, Wt[k].R, relT);
                                E::QuatFromRot(rest, qr);
                                E::QuatFromRot(relT, qt);
                                E::NlerpQuat(qr, qt, df.bias, qo);
                                E::RotFromQuat(qo, aim);
                                if (!GoodRot(aim)) std::memcpy(aim, rest, sizeof(rest));
                            } else
                                std::memcpy(aim, rest, sizeof(rest));
                        }
                        r.aimOk = true;
                        if (wxf.waterOn) {
                            float pvL[kLinks][3], cmL[kLinks][3];
                            for (int k = 0; k < kLinks; ++k) {
                                std::memcpy(pvL[k], r.link[k].pivB, sizeof(pvL[k]));
                                std::memcpy(cmL[k], r.link[k].comM, sizeof(cmL[k]));
                            }
                            TailWx::Lift(wxf, RA, PB[0], pvL, cmL, r.tipU, ramp, r.mode, RB[4], PB[4], r.aimRel);
                        }
                        if (wxf.on) {
                            float wm[kLinks], wi[kLinks], wpk[kLinks];
                            for (int k = 0; k < kLinks; ++k) {
                                wm[k]  = r.link[k].massKg;
                                wi[k]  = r.link[k].inertia;
                                wpk[k] = kTwoPi * PostureHz(df, k);
                            }
                            TailWx::Droop(wxf, com, PB, RB, wm, wi, wpk, g, df.weight, ramp, r.mode);
                        }

                        for (int k = 0; k < kLinks; ++k) {
                            float tau[3]{}, Isub = 0.f;
                            for (int j = k; j < kLinks; ++j) {
                                const float rr[3] = { com[j][0] - PB[k][0], com[j][1] - PB[k][1], com[j][2] - PB[k][2] };
                                const float F[3]  = { r.link[j].massKg * g[0], r.link[j].massKg * g[1], r.link[j].massKg * g[2] };
                                float x[3];
                                Cross3(rr, F, x);
                                for (int c = 0; c < 3; ++c) tau[c] += x[c];
                                Isub += r.link[j].inertia + r.link[j].massKg * Dot3(rr, rr);
                            }
                            const float wp = kTwoPi * PostureHz(df, k);
                            float*      s  = sDroop[k];
                            if (wp > 1e-3f && Isub > 1e-9f) {
                                const float f = df.weight * ramp / (Isub * wp * wp);
                                for (int c = 0; c < 3; ++c) s[c] = tau[c] * f;
                                const float tz[3] = { RB[k][2], RB[k][5], RB[k][8] };
                                const float st    = Dot3(s, tz);
                                for (int c = 0; c < 3; ++c) s[c] -= st * tz[c];
                                if (wxf.droopOn) for (int c = 0; c < 3; ++c) s[c] += wxf.s[k][c];
                            }
                            if (!Finite(s, 3)) s[0] = s[1] = s[2] = 0.f;
                            r.droopDeg[k] = Len3(s) / kDeg;
                        }

                        for (int k = 0; k < kLinks; ++k) {
                            const float* Rpar = k == 0 ? RA : RB[k - 1];
                            float        Rd[9], P1[9], aimW[9], e[3];
                            RotFromRotVec(sDroop[k], Rd);
                            E::MulRot(Rpar, r.aimRel[k], P1);
                            E::MulRot(Rd, P1, aimW);
                            ErrOf(aimW, RB[k], e);
                            r.errDeg[k] = Len3(e) / kDeg;
                            {
                                float el[3];
                                E::MulVecT(Rpar, e, el);
                                for (int c = 0; c < 3; ++c) r.errVec[k][c] = el[c] / kDeg;
                            }
                            const float* Wpar = k == 0 ? WA : W[k - 1];
                            const float  om   = kTwoPi * JointHz(df, k);
                            const float  den  = 1.f + 2.f * df.zeta * om * a_dt + om * om * a_dt * a_dt;
                            float        du[3];
                            for (int c = 0; c < 3; ++c) {
                                const float u = W[k][c] - Wpar[c];
                                du[c] = ramp * ((u + a_dt * om * om * e[c]) / den - u);
                            }
                            if (!Finite(du, 3) || !(den >= 1.f)) {
                                ++r.stSkipped;
                                continue;
                            }
                            r.shareErr  = (std::max)(r.shareErr, om * om * a_dt * a_dt / den);
                            r.shareDamp = (std::max)(r.shareDamp, (2.f * df.zeta * om * a_dt + om * om * a_dt * a_dt) / den);
                            const float rc[3] = { com[k][0] - PB[k][0], com[k][1] - PB[k][1], com[k][2] - PB[k][2] };
                            float x[3];
                            Cross3(du, rc, x);
                            for (int c = 0; c < 3; ++c) { W[k][c] += du[c]; V[k][c] += x[c]; }
                            if (k + 1 < kLinks) {
                                const float dP[3] = { PB[k + 1][0] - PB[k][0], PB[k + 1][1] - PB[k][1], PB[k + 1][2] - PB[k][2] };
                                float lin[3];
                                Cross3(du, dP, lin);
                                for (int j = k + 1; j < kLinks; ++j) {
                                    const float rj[3] = { com[j][0] - PB[k + 1][0], com[j][1] - PB[k + 1][1], com[j][2] - PB[k + 1][2] };
                                    float cj[3];
                                    Cross3(du, rj, cj);
                                    for (int c = 0; c < 3; ++c) {
                                        W[j][c] += df.carry * du[c];
                                        V[j][c] += lin[c] + df.carry * cj[c];
                                    }
                                }
                            }
                        }

                        for (int k = 0; k < kLinks; ++k)
                            for (int c = 0; c < 3; ++c) V[k][c] -= g[c] * a_dt * ramp;
                    }

                    if (const float airShare = PpbAir::TailShare(); airShare > 0.f) {
                        std::uint32_t                nm = 0;
                        const PpbAirLaw::Mover* const mv = PpbAir::Movers(nm);
                        bool                         pushed = false;
                        for (int k = 0; k < kLinks && nm > 0; ++k) {
                            const float p[3] = { com[k][0] * kH2S, com[k][1] * kH2S, com[k][2] * kH2S };
                            float       v[3] = { V[k][0] * kH2S, V[k][1] * kH2S, V[k][2] * kH2S };
                            if (!Finite(p, 3) || !Finite(v, 3)) { ++r.airSkipped; continue; }
                            const float pr = r.link[k].radU;
                            for (std::uint32_t i = 0; i < nm; ++i) {
                                const PpbAirLaw::Mover& m = mv[i];
                                if (!(m.flags & PpbAirLaw::kFlagAir)) continue;
                                if (m.flags & PpbAirLaw::kFlagHairOnly) continue;
                                const float bd[3] = { p[0] - m.bc[0], p[1] - m.bc[1], p[2] - m.bc[2] };
                                if (Len3(bd) - pr > m.bR) continue;
                                float       dv[3], dist = 0.f;
                                const float kc = PpbAirLaw::AirDv(m, p, v, pr, airShare, dv, &dist);
                                if (!(kc > 0.f)) continue;
                                if (wxf.on && wxf.airCut[k] != 1.f) {
                                    ++wxf.airCutN;
                                    if (!(wxf.airCut[k] > 0.f)) continue;
                                    for (float& x : dv) x *= wxf.airCut[k];
                                }
                                for (int c = 0; c < 3; ++c) {
                                    v[c] += dv[c];
                                    V[k][c] += dv[c] * kS2H;
                                }
                                const float dvl = Len3(dv);
                                ++r.airPushes;
                                ++r.airByKind[m.kind < PpbAirLaw::kKindCount ? m.kind : 0];
                                r.airDvMax = (std::max)(r.airDvMax, dvl);
                                r.airKMax  = (std::max)(r.airKMax, kc);
                                pushed     = true;
                                PpbAir::NotePush(i, r.id, r.name.c_str(), k, dvl, dist, kc);
                            }
                        }
                        if (pushed) ++r.airFrames;
                    }
                    TailWx::AfterAir(wxf, V, W, r.mode, ramp, g, a_dt);

                    for (int k = 0; k < kLinks; ++k) {
                        if (!Finite(V[k], 3) || !Finite(W[k], 3)) {
                            ++r.stSkipped;
                            continue;
                        }
                        if (Len3(V[k]) > maxLin || Len3(W[k]) > maxAng) ++r.stCaps;
                        E::SetVelocity(E::HkOf(r.link[k].bhk), V[k], W[k]);
                    }
                    }

                    {
                        const bool  centre = On(t.htJointCentre, true);
                        const float coneD = std::clamp(fe.cone, 1.f, 175.f), twD = std::clamp(fe.twist, 0.f, 175.f);
                        for (int k = 0; k < kLinks; ++k) {
                            Link&        l   = r.link[k];
                            const float* PtR = k == 0 ? A.R : Wt[k - 1].R;
                            float        relT[9];
                            E::MulRotT(PtR, Wt[k].R, relT);
                            if (l.rd) {
                                if (centre && r.mode != 1) {

                                    if (SetJointZero(l, (dyn && r.aimOk) ? r.aimRel[k] : relT)) l.centred = true;
                                } else if (!centre && l.centred && SetJointZero(l, l.relB))
                                    l.centred = false;
                            }
                            float sw = 0.f, tw = 0.f;
                            SwingTwistDeg(l.relB, relT, sw, tw);
                            if (std::isfinite(sw) && std::isfinite(tw)) {
                                r.stAnimSwingMax[k] = (std::max)(r.stAnimSwingMax[k], sw);
                                r.stAnimTwistMax[k] = (std::max)(r.stAnimTwistMax[k], std::fabs(tw));
                            }
                            const float* PsR = k == 0 ? RA : RB[k - 1];
                            const float* PsP = k == 0 ? PA : PB[k - 1];
                            float        relS[9], pw[3];
                            E::MulRotT(PsR, RB[k], relS);
                            SwingTwistDeg(l.relNow, relS, sw, tw);
                            if (std::isfinite(sw) && std::isfinite(tw) && (sw >= 0.95f * coneD || (twD > 0.f && std::fabs(tw) >= 0.95f * twD))) ++r.stAtLimit[k];
                            E::MulVec(PsR, l.pivB, pw);
                            const float gp[3] = { PsP[0] + pw[0] - PB[k][0], PsP[1] + pw[1] - PB[k][1], PsP[2] + pw[2] - PB[k][2] };
                            const float gu    = Len3(gp) * kH2S;
                            if (std::isfinite(gu)) r.stGapMax[k] = (std::max)(r.stGapMax[k], gu);
                        }
                    }
                    r.havePrevTq = true;
                }
            }
            const double driveUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            TailWx::End(r.slot, wxf);
            if (r.mode == 1) ++r.stLimp;

            const auto t1 = std::chrono::steady_clock::now();
            bool wroteNow = false;
            float Rs[kLinks][9]{};
            bool  simOk = rdOk && !reseated && r.frames >= 2;
            if (simOk) {
                for (int k = 0; k < kLinks; ++k) {
                    float rel[9];
                    E::MulRotT(RA, RB[k], rel);
                    E::MulRot(A.R, rel, Rs[k]);
                    simOk = simOk && GoodRot(Rs[k]);
                }
            }
            int firstWrite = -1;
            bool nodeNow[kLinks]{};
            if (a_proof) {

                float rx[9], l[9];
                RotX(a_proofRad, rx);
                E::MulRot(r.tgtL[2], rx, l);
                const bool viaSeam = a_seatB && fired && r.track[2];
                {
                    std::lock_guard<std::mutex> lk(g_seam[r.slot].mx);
                    g_seam[r.slot].mode     = viaSeam ? 2 : 0;
                    g_seam[r.slot].proofRad = a_proofRad;
                    for (bool& b : g_seam[r.slot].wqOk) b = false;
                }
                for (int k = 0; k < kLinks; ++k)
                    if (k != 2 && r.wrote[k] && SameRot(r.bone[k]->local.rotate, r.lastW[k])) {
                        r.bone[k]->local.rotate = r.rest[k];
                        r.wrote[k] = false;
                        if (firstWrite < 0 || k < firstWrite) firstWrite = k;
                    } else if (k != 2) r.wrote[k] = false;
                if (!viaSeam && GoodRot(l)) {
                    E::NiFromRot(l, r.bone[2]->local.rotate);
                    r.lastW[2] = r.bone[2]->local.rotate;
                    nodeNow[2] = true;
                    r.wrote[2] = true;
                    if (firstWrite < 0 || 2 < firstWrite) firstWrite = 2;
                } else
                    r.wrote[2] = false;
            } else if (a_write && simOk) {

                const bool seam = a_seatB && fired;
                float lV[kLinks][9];
                {
                    Xf P = A, Wv[kLinks];
                    for (int k = 0; k < kLinks; ++k) {
                        if (k) {
                            P = Wv[k - 1];
                            for (auto& m : r.mids[k]) P = Mul(P, LocalXf(m.get()));
                        }
                        E::MulRotT(P.R, Rs[k], lV[k]);
                        Xf L = LocalXf(r.bone[k].get());
                        std::memcpy(L.R, lV[k], sizeof(L.R));
                        Wv[k] = Mul(P, L);
                    }
                }
                bool good = true;
                for (int k = 0; k < kLinks; ++k) good = good && GoodRot(lV[k]);
                if (good) {
                    {
                        std::lock_guard<std::mutex> lk(g_seam[r.slot].mx);
                        Seam& sm = g_seam[r.slot];
                        sm.mode = seam ? 1 : 0;
                        for (int k = 0; k < kLinks; ++k) {
                            sm.wqOk[k] = seam && r.track[k];
                            if (sm.wqOk[k]) E::QuatFromRot(lV[k], sm.wq[k]);
                        }
                    }
                    Xf P = A, Wm[kLinks];
                    for (int k = 0; k < kLinks; ++k) {
                        if (k) {
                            P = Wm[k - 1];
                            for (auto& m : r.mids[k]) P = Mul(P, LocalXf(m.get()));
                        }
                        Xf L = LocalXf(r.bone[k].get());
                        if (!(seam && r.track[k])) {
                            float l[9];
                            E::MulRotT(P.R, Rs[k], l);
                            if (GoodRot(l)) {
                                E::NiFromRot(l, r.bone[k]->local.rotate);
                                r.lastW[k] = r.bone[k]->local.rotate;
                                nodeNow[k] = true;
                                r.wrote[k] = true;
                                std::memcpy(L.R, l, sizeof(L.R));
                                if (firstWrite < 0) firstWrite = k;
                            } else
                                r.wrote[k] = false;
                        } else
                            r.wrote[k] = false;
                        Wm[k] = Mul(P, L);
                    }
                    wroteNow = true;
                }
            } else {

                {
                    std::lock_guard<std::mutex> lk(g_seam[r.slot].mx);
                    g_seam[r.slot].mode = 0;
                }
                if (!a_write)
                    for (int k = 0; k < kLinks; ++k)
                        if (r.wrote[k] && SameRot(r.bone[k]->local.rotate, r.lastW[k])) {
                            r.bone[k]->local.rotate = r.rest[k];
                            r.wrote[k] = false;
                            if (firstWrite < 0) firstWrite = k;
                        }
            }
            if (firstWrite >= 0) {
                RE::NiUpdateData ud{};
                r.bone[firstWrite]->UpdateDownwardPass(ud, 0);
            }

            if (LogOn()) {
                bool  anyNow = false;
                float ctl    = 0.f;
                for (int k = 0; k < kLinks; ++k) {
                    if (!nodeNow[k] || !r.bone[k]->parent) continue;
                    anyNow = true;
                    float pw[9], lc[9], c[9], wd[9];
                    E::RotFromNi(r.bone[k]->parent->world.rotate, pw);
                    E::RotFromNi(r.bone[k]->local.rotate, lc);
                    E::MulRot(pw, lc, c);
                    E::RotFromNi(r.bone[k]->world.rotate, wd);
                    ctl = (std::max)(ctl, AngleDeg(c, wd));
                }
                if (anyNow) {
                    ++r.rcCtlN;
                    r.rcCtlWorldDegMax = (std::max)(r.rcCtlWorldDegMax, ctl);
                }
                std::lock_guard<std::mutex> lk(g_seam[r.slot].mx);
                Seam& sm = g_seam[r.slot];
                sm.prArmed = anyNow;
                sm.prDone  = false;
                for (int k = 0; k < kLinks; ++k) {
                    sm.prNode[k]  = r.bone[k].get();
                    sm.prWrote[k] = nodeNow[k];
                    sm.prWwOk[k]  = false;
                    if (nodeNow[k]) {
                        sm.prW[k]  = r.lastW[k];
                        sm.prWw[k] = r.bone[k]->world.rotate;
                    }
                }
            }
            const double writeUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t1).count();

            if (simOk) {
                ++r.stN;
                for (int k = 0; k < kLinks; ++k) {
                    const float dg = AngleDeg(Rs[k], Wt[k].R);
                    r.stDegMax[k] = (std::max)(r.stDegMax[k], dg);
                    r.stDegSum[k] += dg;

                    const float rp[3] = { (PB[k][0] - PA[0]) * kH2S, (PB[k][1] - PA[1]) * kH2S, (PB[k][2] - PA[2]) * kH2S };
                    float rl[3], ps[3];
                    E::MulVecT(RA, rp, rl);
                    E::MulVec(A.R, rl, ps);
                    const auto& bt = r.bone[k]->world.translate;
                    const float pw[3] = { A.t[0] + ps[0] - bt.x, A.t[1] + ps[1] - bt.y, A.t[2] + ps[2] - bt.z };
                    r.stOffMax = (std::max)(r.stOffMax, Len3(pw));
                }
                {
                    float a1[3], a2[3];
                    E::MulVec(Rs[4], r.tipU, a1);
                    E::MulVec(Wt[4].R, r.tipU, a2);
                    const float dt3[3] = { a1[0] - a2[0], a1[1] - a2[1], a1[2] - a2[2] };
                    const float tip = Len3(dt3);
                    r.stTipMax = (std::max)(r.stTipMax, tip);
                    r.stTipSum += tip;
                }
                r.stDriveUs += driveUs;
                r.stDriveMax = (std::max)(r.stDriveMax, driveUs);

                if (dyn && r.mode != 1 && r.aimOk) DynReceipts(r, a, A, RA, PA, RB, PB, sDroop, Rs, a_dt, ancSpeedU);
                else r.epOn = false;
                if (!r.geoSaid && r.stN >= kReachFrames) GeometryLine(r);
            } else
                r.epOn = false;

            if (drove && LogOn()) {
                const float biasNow = dyn ? DynFeelOf(r.species).bias : 0.f;

                if ((dyn ? 1 : 0) != r.drvSaid || std::fabs(biasNow - r.biasSaid) > 1e-3f || (dyn && restMode != r.restModeSaid)) {
                    DynLine(r, a_dt, dyn);
                    r.drvSaid      = dyn ? 1 : 0;
                    r.biasSaid     = biasNow;
                    r.restModeSaid = restMode;
                }
            }

            if (targetsOk && LogOn()) AnimShape(r, a_dt, A, relA, bindA, relAOk, ancSpeedU, restMode);

            if (wroteNow) {
                ++r.stWrites;
                r.stWriteUs += writeUs;
                r.stWriteMax = (std::max)(r.stWriteMax, writeUs);
                if (!r.firstWriteSaid && LogOn()) {
                    r.firstWriteSaid = true;
                    float off = 0.f;
                    for (int k = 0; k < kLinks; ++k) {
                        const float rp[3] = { (PB[k][0] - PA[0]) * kH2S, (PB[k][1] - PA[1]) * kH2S, (PB[k][2] - PA[2]) * kH2S };
                        float rl[3], ps[3];
                        E::MulVecT(RA, rp, rl);
                        E::MulVec(A.R, rl, ps);
                        const auto& bt = r.bone[k]->world.translate;
                        const float pw[3] = { A.t[0] + ps[0] - bt.x, A.t[1] + ps[1] - bt.y, A.t[2] + ps[2] - bt.z };
                        off = (std::max)(off, Len3(pw));
                    }
                    int nTrack = 0;
                    for (bool b : r.track) nTrack += (a_seatB && fired && b) ? 1 : 0;
                    logger::info("HTAIL FIRST WRITE {:08X} '{}' seat {}: {} bone(s) written at the node{}, body-vs-bone {:.2f} u (rotation only: her "
                                 "translations + scales kept) | (B58-2) drive htDrive {} ({})", r.id, r.name, a_seatB ? "B" : "A", kLinks - nTrack,
                                 nTrack ? fmt::format(", {} handed to the pose-track seam (next frame)", nTrack) : std::string(), off, dyn ? 1 : 0,
                                 dyn ? "THE DYNAMIC TAIL: muscles toward her own bind shape, no animation target" : "B57: the world drive toward the animation");
                }
            }
            const int every = static_cast<int>(Num(t.htStatsEveryFrames, 900.f));
            if (every > 0 && (g_frame % static_cast<std::uint64_t>(every)) == static_cast<std::uint64_t>(r.slot % every)) StatsLine(r, a_seatB, a_proof);
        }
    }   // namespace

    int FilterDecision(std::uint32_t a_infoA, std::uint32_t a_infoB) {
        if (!g_everBuilt.load(std::memory_order_relaxed)) return 0;
        const bool ta = IsTailWord(a_infoA), tb = IsTailWord(a_infoB);
        if (!ta && !tb) return 0;
        const std::uint32_t me    = ta ? a_infoA : a_infoB;
        const std::uint32_t other = ta ? a_infoB : a_infoA;
        const int           slot  = static_cast<int>(((me >> 16) - kGroupBase) >> 3);
        const int           link  = static_cast<int>(((me >> 16) - kGroupBase) & 7u);
        if (ta && tb) {
            const int os = static_cast<int>(((other >> 16) - kGroupBase) >> 3);
            if (os == slot || !g_slotLive[slot].load(std::memory_order_relaxed) || !g_slotLive[os].load(std::memory_order_relaxed)) return 2;
            if (!g_colActors.load(std::memory_order_relaxed)) return 2;
            g_pair[slot][5].fetch_add(1, std::memory_order_relaxed);
            return 1;
        }
        const std::uint32_t layer = other & 0x7Fu;

        if (layer == 40u || layer == 44u) return 2;
        if (other & 0x4000u) return 2;
        if (!g_slotLive[slot].load(std::memory_order_relaxed)) return 2;
        switch (layer) {
        case 1: case 2: case 3: case 4: case 5: case 9: case 10: case 13: case 14: case 19: case 20: case 26: case 28:
            if (!g_colWorld.load(std::memory_order_relaxed)) return 2;
            if (link == 0 && !g_rootWorld.load(std::memory_order_relaxed)) return 2;
            g_pair[slot][2].fetch_add(1, std::memory_order_relaxed);
            return 1;
        case 17:
            if ((other >> 16) != 1u || !g_colWorld.load(std::memory_order_relaxed)) return 2;
            if (link == 0 && !g_rootWorld.load(std::memory_order_relaxed)) return 2;
            g_pair[slot][2].fetch_add(1, std::memory_order_relaxed);
            return 1;
        case 8: case 32: case 33: {
            const std::uint32_t owner = g_slotOwner[slot].load(std::memory_order_relaxed);
            const std::uint32_t grp   = other >> 16;
            if (owner == 0) return 2;
            if (grp == owner) {
                if (link == 0 && !g_ownRoot.load(std::memory_order_relaxed)) return 2;
                if (!g_colOwn.load(std::memory_order_relaxed)) return 2;
                if (!((g_slotOwn[slot].load(std::memory_order_relaxed) >> ((other >> 8) & 0x1Fu)) & 1u)) return 2;
                g_pair[slot][3].fetch_add(1, std::memory_order_relaxed);
                return 1;
            }
            if (!g_colActors.load(std::memory_order_relaxed)) return 2;
            g_pair[slot][4].fetch_add(1, std::memory_order_relaxed);
            return 1;
        }
        case 56: {
            const std::uint32_t part = (other >> 8) & 0x1Fu;
            if (part >= 2 && part <= 6) {
                if (!g_colHands.load(std::memory_order_relaxed)) return 2;
                g_pair[slot][0].fetch_add(1, std::memory_order_relaxed);
                return 1;
            }
            if (part != 0 && (part == g_partWand.load(std::memory_order_relaxed) || part == g_partHead.load(std::memory_order_relaxed))) {
                if (!g_colWand.load(std::memory_order_relaxed)) return 2;
                g_pair[slot][1].fetch_add(1, std::memory_order_relaxed);
                return 1;
            }
            return 2;
        }
        default:
            return 2;
        }
    }

    bool Owns(std::uint32_t a_actorId) {
        if (!a_actorId || g_live.load(std::memory_order_relaxed) <= 0) return false;
        for (int s = 0; s < kMaxTails; ++s)
            if (g_slotId[s].load(std::memory_order_relaxed) == a_actorId && g_slotLive[s].load(std::memory_order_relaxed)) return true;
        return false;
    }

    bool SeamWanted() { return g_seamWanted.load(std::memory_order_relaxed); }

    void OnPoseTrack(std::uint32_t a_actorId, const void* a_skel, void* a_pose, int a_n, void* a_poseLocal, int a_nPL) {
        if (!g_seamWanted.load(std::memory_order_relaxed) || !a_actorId || !a_skel || !a_pose || a_n <= 0) return;
        int s = -1;
        for (int i = 0; i < kMaxTails && s < 0; ++i)
            if (g_slotId[i].load(std::memory_order_relaxed) == a_actorId) s = i;
        if (s < 0) return;
        Seam& sm = g_seam[s];
        std::lock_guard<std::mutex> lk(sm.mx);
        if (sm.id != a_actorId) return;
        const auto* skel = static_cast<const RE::hkaSkeleton*>(a_skel);
        if (sm.skel != a_skel) {
            for (int k = 0; k < kLinks; ++k) {
                sm.idx[k] = -1;
                for (std::int32_t i = 0; i < skel->bones.size(); ++i) {
                    const char* bn = skel->bones[i].name.c_str();
                    if (bn && std::strcmp(bn, kBoneName[k]) == 0) { sm.idx[k] = i; break; }
                }
            }
            sm.skel = a_skel;
        }
        auto* pose = static_cast<RE::hkQsTransform*>(a_pose);
        auto* pl   = static_cast<RE::hkQsTransform*>(a_poseLocal);
        for (int k = 0; k < kLinks; ++k) {
            const int i = sm.idx[k];
            sm.tqOk[k] = i >= 0 && i < a_n;
            if (sm.tqOk[k]) {
                alignas(16) float q[4];
                _mm_store_ps(q, pose[i].rotation.vec.quad);
                std::memcpy(sm.tq[k], q, sizeof(sm.tq[k]));
            }
        }
        ++sm.fires;

        if (sm.prArmed && !sm.prDone) {
            sm.prDone = true;
            float wmax = 0.f;
            for (int k = 0; k < kLinks; ++k) {
                sm.prHeld[k]   = false;
                sm.prAnimOk[k] = false;
                RE::NiAVObject* n = sm.prNode[k];
                if (!sm.prWrote[k] || !n) continue;
                const RE::NiMatrix3& L = n->local.rotate;
                sm.prHeld[k] = SameRot(L, sm.prW[k]);
                float m[9];
                E::RotFromNi(L, m);
                if (sm.tqOk[k]) {
                    float an[9];
                    E::RotFromQuat(sm.tq[k], an);
                    sm.prAnimDeg[k] = AngleDeg(m, an);
                    sm.prAnimOk[k]  = std::isfinite(sm.prAnimDeg[k]);
                }
                if (n->parent) {
                    float pw[9], c[9], wd[9];
                    E::RotFromNi(n->parent->world.rotate, pw);
                    E::MulRot(pw, m, c);
                    E::RotFromNi(n->world.rotate, wd);
                    const float d = AngleDeg(c, wd);
                    if (std::isfinite(d)) wmax = (std::max)(wmax, d);
                }
                {
                    float wn[9], wp[9];
                    E::RotFromNi(n->world.rotate, wn);
                    E::RotFromNi(sm.prWw[k], wp);
                    const float d = AngleDeg(wn, wp);
                    sm.prWwOk[k]  = std::isfinite(d);
                    sm.prWwDeg[k] = sm.prWwOk[k] ? d : 0.f;
                }
            }
            sm.prWorldDeg = wmax;
        }
        auto put = [&](int a_i, const float a_q[4]) {
            pose[a_i].rotation.vec.quad = _mm_setr_ps(a_q[0], a_q[1], a_q[2], a_q[3]);
            if (pl && a_i < a_nPL) pl[a_i].rotation.vec.quad = _mm_setr_ps(a_q[0], a_q[1], a_q[2], a_q[3]);
        };

        auto said = [&](int a_k, const float a_q[4]) {
            sm.psWrote[a_k] = true;
            std::memcpy(sm.psQ[a_k], a_q, sizeof(sm.psQ[a_k]));
            std::memcpy(sm.psTq[a_k], sm.tq[a_k], sizeof(sm.psTq[a_k]));
        };
        if (sm.mode == 1) {
            for (int k = 0; k < kLinks; ++k)
                if (sm.wqOk[k] && sm.tqOk[k]) { put(sm.idx[k], sm.wq[k]); said(k, sm.wq[k]); ++sm.writes; }
        } else if (sm.mode == 2 && sm.tqOk[2]) {
            const float h = 0.5f * sm.proofRad;
            const float rx[4] = { std::sin(h), 0.f, 0.f, std::cos(h) };
            float q[4];
            E::QuatMul(sm.tq[2], rx, q);
            put(sm.idx[2], q);
            said(2, q);
            ++sm.writes;
        }
    }

    int WcOffersOf(std::uint32_t a_actorId, WcOffer* a_out, int a_max) {
        if (!a_out || a_max <= 0 || g_twc.empty()) return 0;
        Twc* e = FindTwc(a_actorId);
        if (!e) return 0;
        int n = 0;
        for (auto& w : e->wc) {
            if (!w.hk || !w.posed || n >= a_max) continue;
            a_out[n].hk = w.hk;
            std::memcpy(a_out[n].R, w.R, sizeof(w.R));
            std::memcpy(a_out[n].P, w.P, sizeof(w.P));
            w.offeredEver = true;
            ++n;
        }
        return n;
    }

    int TakeRetiredWc(std::uint32_t a_actorId, void** a_out, int a_max) {
        if (g_wcRetired.empty() || !a_out) return 0;
        int k = 0;
        for (auto it = g_wcRetired.begin(); it != g_wcRetired.end() && k < a_max;) {
            if (it->first != a_actorId) { ++it; continue; }
            a_out[k++] = it->second;
            it = g_wcRetired.erase(it);
        }
        return k;
    }

    int WcPosesOf(std::uint32_t a_actorId, WcOffer a_out[5]) {
        if (!a_out) return 0;
        for (int k = 0; k < kLinks; ++k) a_out[k].hk = nullptr;
        if (g_twc.empty()) return 0;
        const Twc* e = FindTwc(a_actorId);
        if (!e) return 0;
        int n = 0;
        for (int k = 0; k < kLinks; ++k) {
            const WcTpl& w = e->wc[k];
            if (!w.hk || !w.posed) continue;
            a_out[k].hk = w.hk;
            std::memcpy(a_out[k].R, w.R, sizeof(w.R));
            std::memcpy(a_out[k].P, w.P, sizeof(w.P));
            ++n;
        }
        return n;
    }

    void NoteWcPcw(std::uint32_t a_tailOwner, std::uint32_t a_pcwOwner, std::uint32_t a_gen, int a_offered, int a_live, int a_listed) {
        Twc* e = FindTwc(a_tailOwner);
        if (!e) return;
        const bool own = a_pcwOwner == a_tailOwner;
        if (own) {
            e->wcPcwOwner = a_pcwOwner;
            e->wcPcwGen   = a_gen;
            e->wcOffered  = a_offered;
            if (a_live >= 0) {
                e->wcLive      = a_live;
                e->stWcLiveMin = (std::min)(e->stWcLiveMin, a_live);
                e->stWcLiveMax = (std::max)(e->stWcLiveMax, a_live);
            }
            if (a_listed >= 0) e->wcListed = a_listed;
            ++e->stWcFrames;
        } else if (a_offered > 0 && std::find(e->nbrSeen.begin(), e->nbrSeen.end(), a_pcwOwner) == e->nbrSeen.end())
            e->nbrSeen.push_back(a_pcwOwner);
        if (a_offered <= 0) return;
        auto it = std::find_if(e->saidPcw.begin(), e->saidPcw.end(), [&](const auto& p) { return p.first == a_pcwOwner; });
        if (it != e->saidPcw.end() && it->second == a_gen) return;
        if (it == e->saidPcw.end()) e->saidPcw.push_back({ a_pcwOwner, a_gen });
        else it->second = a_gen;
        if (LogOn())
            logger::info("TAILWC PCW {:08X} '{}' -> PCW of {:08X} gen {} ({}): {} template(s){}", e->id, e->name, a_pcwOwner, a_gen,
                         own ? "HER OWN" : "a NEIGHBOUR's", a_offered,
                         own ? fmt::format(", {} cop(ies) standing there after the update ({} listed)", a_live, a_listed)
                             : std::string(" offered as \"another NPC's tail World Collider\" - (no kind: her copies there are counted in that PCW's RIGWORLD STATS"
                                           " OTHER NPCs segment)"));
    }
    void NoteGhosts(std::uint32_t a_actorId, int a_n) {
        if (Twc* e = FindTwc(a_actorId)) e->ghosts = a_n;
    }

    void ClearOnLoad() {
        ReleaseAllImpl("a game is being loaded");
        TwcDownAll("a game is being loaded", true);
        g_wcRetired.clear();
        g_refused.clear();
        g_refusedEp.clear();
        g_skipSaid.clear();
        g_foundSaid.clear();
        g_waitSaid.clear();
        g_farSaid.clear();
        g_twcRefused.clear();
        g_twcRefusedEp.clear();
        g_twcSkipSaid.clear();
        g_tailNames.clear();
        g_twcWaitSaid.clear();
        g_seamWanted.store(false, std::memory_order_relaxed);
    }

    void OnFrame() {
        const auto& t  = ObjectHold::g_tune;
        const bool  on = HtOn();
        ++g_frame;
        const bool seatB = On(t.htSeat, false);
        const bool write = On(t.htWrite, true);
        const int  route = static_cast<int>(Num(t.htWcRoute, 1.f) + 0.5f);

        if (route != g_twcRouteWas) {
            const bool          builds    = route == 1 || route == 2;
            const bool          wasBuilds = g_twcRouteWas == 1 || g_twcRouteWas == 2;
            const std::uint32_t partWas   = g_twcPart;
            g_twcPart                     = TwcPartOf(route);
            int retagged = 0;
            if (builds && wasBuilds && g_twcPart != partWas)
                for (auto& up : g_twc) {
                    if (!up) continue;
                    const std::uint32_t word = TwcWord(up->group);
                    for (auto& w : up->wc)
                        if (w.hk) {
                            E::SetFilterWord(w.hk, word);
                            ++retagged;
                        }
                }
            if (g_twcRouteWas >= 0 && LogOn()) {
                std::string what;
                if (!builds)
                    what = fmt::format("no tail World Collider anywhere ({} entr(ies) down now){}", g_twc.size(),
                                       route >= 3 ? " - only 1 (route W-a) and 2 (route W-b) build" : "");
                else if (!wasBuilds)
                    what = route == 1 ? std::string("every worn vanilla tail gets its World Collider at the next 1 Hz scan (Havok tail or not)")
                                      : std::string("every worn vanilla tail gets its World Collider at the next 1 Hz scan (Havok tail or not) - on layer 56 "
                                                    "part 18, her tail's own word (route W-b): a rig that does not answer part 18 does not meet her tail (his "
                                                    "order: clothes < tail < furniture - the Havok Converter's rule ranks)");
                else
                    what = fmt::format("{} - {} template(s) of {} entr(ies) re-tagged in place (in no world: no lock; each copy takes the word at its next "
                                       "sync)",
                                       route == 2 ? "her tail World Collider carries layer 56 part 18 (route W-b) - a rig that does not answer part 18 no "
                                                    "longer meets her tail (the order: clothes < tail < furniture - the Havok Converter's rule ranks)"
                                                  : "her tail World Collider carries her TORSO word again (layer 56 part 21, route W-a): what meets her hips "
                                                    "meets her tail",
                                       retagged, g_twc.size());
                logger::info("TAILWC ROUTE: htWcRoute {} -> {}: {}", g_twcRouteWas, route, what);
            }
            if (!builds && !g_twc.empty()) {
                const std::string w = fmt::format("htWcRoute {}", route);
                TwcDownAll(w.c_str(), true);
            }
            g_twcRouteWas = route;
        }
        {

            const auto now = std::chrono::steady_clock::now();
            if (now - g_twcLastScan >= std::chrono::seconds(1)) {
                const bool first = g_twcLastScan == std::chrono::steady_clock::time_point{};
                g_twcLastScan = first ? now - std::chrono::milliseconds(500) : now;
                TwcScan(route);

                const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - now).count();
                ++g_twcCost.scans;
                g_twcCost.us += us;
                g_twcCost.usMax = (std::max)(g_twcCost.usMax, us);
                if (g_twcCost.scans >= kTwcCostEvery) {
                    if (LogOn()) {
                        const double n = static_cast<double>(g_twcCost.scans);
                        auto* pl = RE::ProcessLists::GetSingleton();
                        logger::info("TAILWC SCAN COST over {} scan(s) (said once per {} scans - a count, never a clock): {:.1f} us avg / {:.1f} us max per "
                                     "scan | per scan: {:.1f} TAILWC entr(ies) re-checked (max {}), {:.1f} high-process actor(s) walked (max {}), {:.1f} "
                                     "eligibility test(s) | {} tail World Collider(s) built in these scans, {} standing now, {} high-process actor(s) now | the Havok tails' own 1 Hz scan "
                                     "(B114): {:.1f} us avg / {:.1f} us max over {} scan(s), perfSmall2 {}",
                                     g_twcCost.scans, kTwcCostEvery, g_twcCost.us / n, g_twcCost.usMax, static_cast<double>(g_twcCost.entries) / n,
                                     g_twcCost.entriesMax, static_cast<double>(g_twcCost.walked) / n, g_twcCost.walkedMax,
                                     static_cast<double>(g_twcCost.tested) / n, g_twcCost.built, g_twc.size(),
                                     pl ? static_cast<int>(pl->highActorHandles.size()) : -1, g_twcCost.rigScans ? g_twcCost.rigUs / g_twcCost.rigScans : 0.0, g_twcCost.rigMax,
                                     g_twcCost.rigScans, PerfCut::Mode(t.perfSmall2));
                    }
                    g_twcCost = TwcCost{};
                }
            }
        }
        if (!on) {

            static bool s_offSaid = false;
            if (g_wasOn || !s_offSaid) {
                const bool        was = g_wasOn;
                const std::string why = HtOffWhy();
                g_wasOn  = false;
                s_offSaid = true;
                if (was) {
                    const std::string rel = why + " (the f2 behaviour: rig table 5 takes her chain again)";
                    ReleaseAllImpl(rel.c_str());
                    g_seamWanted.store(false, std::memory_order_relaxed);
                }
                logger::info("HTAIL OFF: {} - no Havok tail is built; rig table 5 as B54 | her tail World Collider stays (TAILWC: {} tailed NPC(s), "
                             "riding the animation now){}", why, g_twc.size(), was ? "" : " | (off from the start)");
            }
            TwcPose(false, write, seatB);
            return;
        }
        const bool proof = On(t.htProof, false);
        if (!g_wasOn) {
            g_wasOn = true;

            const float rangeU = (std::max)(0.f, Num(t.htRangeU, kRangeDefU));
            logger::info("HTAIL ON: htEnabled 1, bHavokTail 1 (PPB_Options.ini), htSpecies {} (1 Argonian, 2 Khajiit, 4 CrbTail), seat {}, proof {}, write {}, "
                         "range {:.0f} u (~{:.0f} m; kept to x 1.25), World Collider route {}, limp {} - touch and collision only (no grab: HIGGS's pick casts "
                         "never see a tail body)",
                         static_cast<int>(Num(t.htSpecies, 7.f) + 0.5f), seatB ? "B" : "A", proof ? 1 : 0, write ? 1 : 0, rangeU, rangeU / 69.99f, route,
                         On(t.htLimp, true) ? 1 : 0);
        }
        if (MirrorKnobs()) RefilterAll();

        {
            float sig[17];
            RebuildSig(sig);
            if (g_rebuildSigSet) {
                for (int i = 0; i < 17; ++i)
                    if (!(sig[i] == g_rebuildSig[i]) && !(std::isnan(sig[i]) && std::isnan(g_rebuildSig[i]))) {
                        if (g_live.load(std::memory_order_relaxed) > 0) {
                            const std::string w = fmt::format("{} changed ({} -> {}): a REBUILD key - every tail is built again at the next scan", kRebuildKey[i],
                                                              g_rebuildSig[i], sig[i]);
                            ReleaseAllImpl(w.c_str());
                        }
                        break;
                    }
            }
            std::memcpy(g_rebuildSig, sig, sizeof(sig));
            g_rebuildSigSet = true;
        }

        if (seatB != (g_seatWas == 1)) {
            if (g_seatWas >= 0 && LogOn())
                logger::info("HTAIL SEAT {}: the bones are written {}", seatB ? "B" : "A",
                             seatB ? "at the pre-drive pose-track seam (TRACK_POSE + poseLocal, next frame; TailBone05 and any bone outside her animation "
                                     "skeleton at the node)" : "at PPB's frame callback (node locals, the breast's seat)");
            g_seatWas = seatB ? 1 : 0;
        }
        const float proofDeg = Num(t.htProofDeg, 30.f);
        if (proof != g_proofWas) {
            g_proofWas = proof;
            if (LogOn())
                logger::info("HTAIL PROOF {}: {}", proof ? "ON" : "OFF",
                             proof ? fmt::format("seat {}: TailBone03 turned {:.0f} deg about its own X on {} tailed NPC(s) - the physics runs, nothing else is "
                                                 "written (visible and steady = this seat works){}", seatB ? "B" : "A", proofDeg,
                                                 g_live.load(std::memory_order_relaxed),
                                                 g_live.load(std::memory_order_relaxed) > 0 ? ""
                                                     : " - *** NO Havok tail is live now: this proof shows nothing (B56T: b55's proof ran on 0 tails)")
                                   : std::string("the Havok tail writes its bones again"));
        }
        const auto now = std::chrono::steady_clock::now();
        if (now - g_lastScan >= std::chrono::seconds(1)) {
            g_lastScan = now;
            Scan();
            const double scanUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - now).count();
            ++g_twcCost.rigScans;
            g_twcCost.rigUs += scanUs;
            g_twcCost.rigMax = (std::max)(g_twcCost.rigMax, scanUs);
        }
        const float dt = RE::GetSecondsSinceLastFrame();
        TailWx::FrameTop(dt, LogOn());
        for (auto& r : g_rig)
            if (r.used) FrameRig(r, dt, seatB, proof, proofDeg * kDeg, write);

        TwcPose(true, write, seatB);

        g_seamWanted.store((seatB || LogOn()) && g_live.load(std::memory_order_relaxed) > 0, std::memory_order_relaxed);
    }
}

#include "../PpbCheckParts.h"
namespace PpbTail {
    void CheckOf(RE::Actor* a, PpbCheckRule::Say& o) {
        namespace C = PpbCheckRule;
        o = C::Say{};
        if (!a || PpbApi::IsExcludedActor(a)) return;
        if (Owns(a->GetFormID())) { o.why = C::Why::kHavok; return; }
        Found f;
        int   code = 0;
        if (!Eligible(a, f, code, o.raw)) {
            const bool human = f.species == 2;
            switch (code) {
            case kWhyNotWorn:  o.why = human ? C::Why::kNotHers : C::Why::kNone; break;
            case kWhyAddOn:    o.why = C::Why::kOtherMod; break;
            case kWhyDismember: o.why = human ? C::Why::kNotHers : C::Why::kDead; break;
            case kWhyChain:    o.why = human ? C::Why::kNotHers : C::Why::kMesh; break;
            case kWhyNone:     o.why = !human && f.root && f.species >= 0 && !((static_cast<int>(Num(ObjectHold::g_tune.htSpecies, 7.f) + 0.5f) >> f.species) & 1) ? C::Why::kOff : C::Why::kNotHers; break;
            default:           o.why = C::Why::kNotHers; break;
            }
            return;
        }
        o.raw.clear();
        if (!HtOn()) { o.why = C::Why::kOff; return; }
        if (const auto it = g_refused.find(a->GetFormID()); it != g_refused.end() && it->second == static_cast<const void*>(f.root)) { o.why = C::Why::kRefused; return; }
        if (auto* pc = RE::PlayerCharacter::GetSingleton()) o.atU = a->GetPosition().GetDistance(pc->GetPosition());
        o.toU = (std::max)(0.f, Num(ObjectHold::g_tune.htRangeU, kRangeDefU));
        if (o.atU > o.toU) { o.why = C::Why::kFar; return; }
        if (const auto it = g_waitSaid.find(a->GetFormID()); it != g_waitSaid.end() && it->second.first == static_cast<const void*>(f.root)) o.raw = it->second.second;
        o.why = FreeSlot() < 0 ? C::Why::kFull : C::Why::kWaiting;
    }
}
