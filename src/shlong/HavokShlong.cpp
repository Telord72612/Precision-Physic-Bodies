// HavokShlong.cpp - the Havok shaft of the player and of NPCs
#include "HavokShlong.h"
#include "../SceneGate.h"
#include "../breast/BreastCommon.h"
#include "../breast/Engine.h"
#include "../Tuning.h"
#include "../PerfCut.h"
#include "../CapFix.h"
#include "../CapsuleDescriptor.h"
#include "../PpbApi.h"
#include "../DismemberGuard.h"
#include "../GenitalProbe.h"
#include "../HandBox.h"
#include "../NpcFingerTest.h"
#include "../PpbRigWorldAPI.h"
#include "../FrameLanes.h"
#include "../FsmpLink.h"
#include "../Ini.h"
#include "../GameFile.h"
#include "../Interop.h"
#include "../HiggsInterface.h"
#include "ShlongTipFit.h"
#include "SwapSave.h"
#include <fstream>
#include "GrabRule.h"
#include "FingerWrap.h"
#include "../AirMovers.h"
#include "../WcBody.h"
#include "../breast/Softbody.h"
#include "CumHitRule.h"
#include "TouchBook.h"
#include "RigidRule.h"
#include "../TouchReaders.h"
#include "../DressGate.h"
#include "../EyeTouch.h"
#include "../BodyPartSurface.h"
#include "MouthShift.h"
#include "AimGuide.h"
#include "../pelvis/HavokPelvis.h"
#include "GripLever.h"
#include "AgeGuard.h"
#include "../EpochRule.h"
#include "CanalEndVeto.h"
#include "SolidRule.h"
#include "WallRule.h"
#include "../breast/PrivateWorld.h"
#include "RE/H/hkpContactListener.h"
#include "RE/H/hkpContactPointEvent.h"
#include <random>

#include <xmmintrin.h>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace PpbShlong {
    namespace {
        namespace E = PpbBreast::Engine;
        constexpr float kS2H = E::kSkyrimToHavok;
        constexpr float kH2S = E::kHavokToSkyrim;
        constexpr float kDeg = 0.017453292f;
        constexpr float kTwoPi = 6.2831853f;
        constexpr int   kLinks = 6;
        constexpr int   kMaxSlots = 32;
        constexpr std::uint32_t kLayerHiggs = 56;
        constexpr std::uint32_t kPart       = 7;
        constexpr std::uint32_t kGroupBase  = 0xF900;
        constexpr std::uint32_t kGroupHi    = 0xF9FF;
        constexpr int   kBodyAnchor = 0, kBodyScrot = 7;
        constexpr float kFlacSumU  = 4.8635f;
        constexpr float kErectSumU = 7.0635f;
        constexpr float kJumpU     = 30.f;
        constexpr float kMaxLinMs  = 10.f, kMaxAngRs = 20.f;

        constexpr const char* kGenName[kLinks + 1] = { "NPC GenitalsBase [GenBase]", "NPC Genitals01 [Gen01]", "NPC Genitals02 [Gen02]",
                                                       "NPC Genitals03 [Gen03]", "NPC Genitals04 [Gen04]", "NPC Genitals05 [Gen05]",
                                                       "NPC Genitals06 [Gen06]" };
        constexpr const char* kScrotName = "NPC GenitalsScrotum [GenScrot]";

        constexpr float kRowA[kLinks][3] = { { 0.09712f, 0.84052f, 0.20983f }, { 0.08194f, 1.03366f, 0.2175f }, { 0.08203f, 1.13261f, 0.21587f },
                                             { 0.0801f, 1.26261f, 0.22004f }, { 0.0799f, 1.10864f, 0.22011f }, { 0.07845f, 0.7774f, 0.21658f } };
        constexpr float kRowB[kLinks][3] = { { 0.09756f, -0.75551f, 0.214f }, { 0.08214f, -0.56237f, 0.21313f }, { 0.08218f, -0.46343f, 0.22085f },
                                             { 0.08034f, -0.33343f, 0.21518f }, { 0.08005f, -0.4874f, 0.22124f }, { 0.08022f, -0.81862f, 0.225f } };
        constexpr float kRowR = 1.0262f;

        constexpr std::uint32_t GroupOf(int a_slot, int a_body) { return kGroupBase + static_cast<std::uint32_t>(a_slot) * 8u + static_cast<std::uint32_t>(a_body); }
        constexpr std::uint32_t NpcWord(int a_slot, int a_body) { return kLayerHiggs | (kPart << 8) | (GroupOf(a_slot, a_body) << 16); }
        constexpr std::uint32_t AnchorWord(int a_slot) { return E::kLayerNonCollidable | (GroupOf(a_slot, kBodyAnchor) << 16); }

        constexpr bool IsNpcWord(std::uint32_t a_w) {
            if ((a_w & 0x7Fu) != kLayerHiggs || ((a_w >> 8) & 0x1Fu) != kPart) return false;
            const std::uint32_t g = a_w >> 16;
            return g >= kGroupBase && g < kGroupBase + kMaxSlots * 8u;
        }
        static_assert(GroupOf(kMaxSlots - 1, 7) == kGroupHi, "the shlong groups are exactly 0xF900-0xF9FF");
        static_assert(IsNpcWord(NpcWord(0, 1)) && IsNpcWord(NpcWord(kMaxSlots - 1, 7)) && !IsNpcWord(AnchorWord(0)), "the shlong word decodes");
        static_assert((NpcWord(kMaxSlots - 1, 7) & 0xC000u) == 0u, "bits 14 / 15 of a shlong word stay clear");

        std::atomic<bool>          g_everBuilt{ false };
        std::atomic<bool>          g_slotLive[kMaxSlots]{};
        std::atomic<std::uint32_t> g_slotId[kMaxSlots]{};
        std::atomic<std::uint32_t> g_slotOwner[kMaxSlots]{};
        std::atomic<std::uint32_t> g_slotOwn[kMaxSlots]{};
        std::atomic<std::uint64_t> g_touchState[kMaxSlots]{};
        std::atomic<std::uint32_t> g_playerWord{ 0 };
        std::atomic<std::uint32_t> g_playerGrp{ 0 };
        std::atomic<std::uint32_t> g_partWand{ 9 }, g_partHead{ 10 };
        std::atomic<std::uint32_t> g_pairs[kMaxSlots][4]{};

        float Num(float a_v, float a_def) { return std::isfinite(a_v) ? a_v : a_def; }
        bool  On(float a_v, bool a_def) { return std::isfinite(a_v) ? a_v > 0.5f : a_def; }
        const ObjectHold::GrabTune& T() { return ObjectHold::g_tune; }
        bool  ModelOn() { return Num(T().hsModel, 1.f) >= 0.5f; }
        bool  LogOn() { return Num(T().hsLog, 0.f) >= 0.5f; }
        bool  PlayerOn() { return ObjectHold::PlayerShaftChosen(); }

        float HsFriction() { return std::clamp(Num(T().hsFriction, 0.f), 0.f, 2.f); }

        float RodKg() { return std::clamp(Num(T().hsRodKg, 6.f), 2.f, 60.f); }
        std::string FricText(bool a_player) {
            if (!a_player) return std::string("0.30 (a man's shaft: hsFriction is yours only)");
            const float f = HsFriction();
            return fmt::format("{:.2f} (hsFriction; vs her pelvis' 2.5 = {:.2f}: Havok mixes the square root of the product{}; B106 0.05 = 0.35, B105 0.30 = 0.87)", f,
                               std::sqrt(f * 2.5f), f > 0.f ? "" : " - NO friction at all");
        }

        int   GuideMode() { return AimGuide::ModeOf(T().hsGuide); }
        float GuideReachU() { return AimGuide::ReachOf(T().hsGuideReachU); }
        float GuideConeDeg(float a_baseDeg) { return AimGuide::ConeOf(T().hsGuideConeDeg, a_baseDeg); }
        float GuidePlaneRad(float a_baseDeg, float a_planeRad) { return AimGuide::PlaneOf(T().hsGuideConeDeg, a_baseDeg, a_planeRad); }
        float GuideHeldU() { return AimGuide::HeldOf(T().hsGuideHeld); }

        bool  GuideMidOn() { return AimGuide::KeyOn(T().hsGuideMid); }
        bool  GuideInHoleOn() { return Num(T().hsGuideInHole, 0.f) >= 0.5f; }
        bool  GuideLineOn() { return AimGuide::KeyOn(T().hsGuideLine); }
        bool  BaseLineOn() { return Num(T().hsGrabBaseLine, 1.f) >= 0.5f; }

        bool  PassFiveOn() { return CanalEndVeto::FiveOn(T().hsPassFive); }
        float PassDeep() { return CanalEndVeto::DeepOf(T().hsPassDeep); }
        bool  FurnSolidOn() { return Num(T().hsFurnSolid, 1.f) >= 0.5f; }
        bool  SoftPushOn() { return Num(T().hsSoftPush, 1.f) >= 0.5f && !PassFiveOn(); }
        namespace CEV = CanalEndVeto;
        bool  SoftReachOn() { return CEV::ReachKeyOn(T().hsSoftPushReach); }
        int   EndVetoMode() { return PassFiveOn() ? CEV::kFive : CEV::ModeOf(T().hsCanalEndVeto); }
        namespace WR = WallRule;
        bool  WallFirmOn() { return WR::KeyOn(T().hsWallFirm); }
        bool  GuideByLineOn() { return Num(T().hsGuideByLine, 1.f) >= 0.5f; }

        bool  ScenePerActorOn() { return Num(T().hsScenePerActor, 1.f) >= 0.5f; }
        bool  OwnProofOn() { return Num(T().hsOwnProof, 1.f) >= 0.5f; }
        int   RestModeNow() { const float v = Num(T().hsRestMode, 0.f); return v < 0.5f ? 0 : (v < 1.5f ? 1 : 2); }
        float RestAvgS() { const float v = Num(T().hsRestAvgS, 3.f); return v > 0.f ? v : 3.f; }
        bool  HoldWindowsOn() { return Num(T().hsHoldWindows, 0.f) >= 0.5f; }
        float TouchYield() { return std::clamp(Num(T().hsTouchYield, 1.f), 0.f, 1.f); }
        bool  GapByVelocity() { return Num(T().hsGapMode, 0.f) >= 0.5f; }
        bool  Log2() { return Num(T().hsLog, 0.f) >= 1.5f; }
        std::atomic<bool>          g_grabShield{ false };
        std::atomic<bool>          g_countPlayer{ false };
        std::atomic<std::uint32_t> g_playerPairs[4]{};
        float Dot4(const float a[4], const float b[4]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]; }

        bool  HardRigidOn() { return Num(T().hsHardRigid, 1.f) >= 0.5f; }
        float RigidAtS() { return Num(T().hsRigidAtS, 0.8f); }

        bool  RigidByLevel() { return Num(T().hsRigidByLevel, 1.f) >= 0.5f; }
        int   RigidOnLvl() { return static_cast<int>(std::floor(Num(T().hsRigidOnLvl, 4.f) + 0.5f)); }
        int   RigidOffLvl() { return static_cast<int>(std::floor(Num(T().hsRigidOffLvl, 2.f) + 0.5f)); }
        float RigidOffS() { return RigidRule::OffPoint(Num(T().hsRigidOffS, 0.5f)); }
        bool  RigidBaseVel() { return Num(T().hsRigidBaseVel, 1.f) >= 0.5f; }
        bool  TouchRealOn() { return Num(T().hsTouchReal, 1.f) >= 0.5f; }
        float SoftBrake() { const float v = Num(T().hsSoftBrake, 1.5f); return v > 0.f ? v : 0.f; }
        bool  ScrotFsmpOn() { return Num(T().hsScrotFsmp, 1.f) >= 0.5f && Num(T().hsFsmpBlind, 2.f) < 0.5f; }
        bool  RestBaseOn() { return Num(T().hsRestBase, 1.f) >= 0.5f; }

        int   FsmpBlind() { return Num(T().hsFsmpBlind, 2.f) < 0.5f ? 0 : 2; }
        bool  FsmpReswapOn() { return Num(T().hsFsmpReswap, 1.f) >= 0.5f; }
        bool  StateHudOn() { return Num(T().hsStateHud, 0.f) >= 0.5f; }

        constexpr const char* kXmlOrig  = "SKSE\\Plugins\\hdtSkinnedMeshConfigs\\MaleGenitals.xml";
        constexpr const char* kXmlNone  = "SKSE\\Plugins\\PPB\\HavokShlong\\MaleGenitals_ppb_none.xml";
        constexpr const char* kXmlGone  = "SKSE\\Plugins\\PPB\\HavokShlong\\MaleGenitals_ppb_still.xml";

        float Dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
        float Len3(const float a[3]) { return std::sqrt(Dot3(a, a)); }
        void  Cross3(const float a[3], const float b[3], float o[3]) {
            o[0] = a[1] * b[2] - a[2] * b[1];
            o[1] = a[2] * b[0] - a[0] * b[2];
            o[2] = a[0] * b[1] - a[1] * b[0];
        }
        bool Finite(const float* p, int n) {
            for (int i = 0; i < n; ++i) if (!std::isfinite(p[i])) return false;
            return true;
        }
        float Lerp(float a, float b, float t) { return a + (b - a) * t; }
        float Smooth(float s) { s = std::clamp(s, 0.f, 1.f); return s * s * (3.f - 2.f * s); }
        void QuatConj(const float q[4], float o[4]) { o[0] = -q[0]; o[1] = -q[1]; o[2] = -q[2]; o[3] = q[3]; }

        void ErrOf(const float a_aim[9], const float a_body[9], float o[3]) {
            float qa[4], qb[4], qi[4], dq[4];
            E::QuatFromRot(a_aim, qa);
            E::QuatFromRot(a_body, qb);
            QuatConj(qb, qi);
            E::QuatMul(qa, qi, dq);
            E::QuatRotVec(dq, o);
        }

        void SwingTwistY(const float a_zero[9], const float a_rel[9], float& a_swingDeg, float& a_twistDeg) {
            const float y0[3] = { a_zero[1], a_zero[4], a_zero[7] }, y1[3] = { a_rel[1], a_rel[4], a_rel[7] };
            const float c = std::clamp(Dot3(y0, y1), -1.f, 1.f);
            a_swingDeg = std::acos(c) / kDeg;
            float d[9];
            E::MulRotT(a_zero, a_rel, d);
            a_twistDeg = std::atan2(d[2] - d[6], d[0] + d[8]) / kDeg;
            if (!std::isfinite(a_twistDeg)) a_twistDeg = 0.f;
        }
        void Col(const RE::hkVector4& a_v, float o[3]) {
            alignas(16) float f[4];
            _mm_store_ps(f, a_v.quad);
            o[0] = f[0]; o[1] = f[1]; o[2] = f[2];
        }
        std::uint32_t WordOfHk(const void* a_hk) {
            return a_hk ? static_cast<const RE::hkpRigidBody*>(a_hk)->collidable.broadPhaseHandle.collisionFilterInfo.filter : 0u;
        }
        std::uint64_t NowMs() {
            return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
        }
        RE::hkpRagdollConstraintData* RagdollData(void* a_joint) {
            auto* inst = static_cast<RE::hkpConstraintInstance*>(E::InstanceOfJoint(a_joint));
            auto* d    = inst && E::IsLikelyPointer(inst->data) ? inst->data : nullptr;
            return d && d->GetType() == E::kConstraintTypeRagdoll ? static_cast<RE::hkpRagdollConstraintData*>(d) : nullptr;
        }
        bool GoodRot(const float m[9]) {
            if (!Finite(m, 9)) return false;
            const float c0[3] = { m[0], m[3], m[6] }, c1[3] = { m[1], m[4], m[7] };
            return std::fabs(Len3(c0) - 1.f) < 0.05f && std::fabs(Len3(c1) - 1.f) < 0.05f && std::fabs(Dot3(c0, c1)) < 0.05f;
        }

        int   TipFitMode() { const float v = Num(T().hsTipFit, 2.f); return v < 0.5f ? 0 : (v < 1.5f ? 1 : 2); }
        float TipFitInset() { return (std::max)(0.f, Num(T().hsTipFitInsetU, 0.1f)); }
        float SegHzHardK() { return Num(T().hsSegHzHard, -1.f); }
        float SegZetaHardK() { return Num(T().hsSegZetaHard, -1.f); }
        bool  YieldBaseOnly() { return Num(T().hsYieldBaseOnly, 0.f) >= 0.5f; }
        bool  ChainLockAim() { return Num(T().hsChainLockAim, 0.f) >= 0.5f; }

        int   GrabMode() { const float v = Num(T().hsGrab, 3.f); return v < 0.5f ? 0 : (v < 1.5f ? 1 : (v < 2.5f ? 2 : 3)); }
        float GrabCurlDeg() { return Num(T().hsGrabCurlDeg, 60.f); }
        float GrabHz() { return (std::max)(0.f, Num(T().hsGrabHz, 8.f)); }
        float GrabZeta() { return (std::max)(0.f, Num(T().hsGrabZeta, 0.9f)); }
        float GrabStrokeU() { return (std::max)(0.f, Num(T().hsGrabStrokeU, 1.f)); }
        std::atomic<bool> g_grabIgnore{ false };

        bool  TwistHoldOn() { return Num(T().hsTwistHold, 1.f) >= 0.5f; }

        bool  HiggsHeldIgnoreOn() { return Num(T().hsHiggsHeldIgnore, 1.f) >= 0.5f; }

        int   NpcGrabMode() { const float v = Num(T().hsGrabNpc, 2.f); return v < 0.5f ? 0 : (v < 1.5f ? 2 : 3); }
        int   NpcGrabKey() { const int m = NpcGrabMode(); return m >= 3 ? 2 : (m > 0 ? 1 : 0); }

        std::atomic<std::uint32_t> g_handIgnMask{ 0 };
        constexpr unsigned int     kHiggsNodeNameBuild = 1101000;

        float GrabPalmUKey() { return Num(T().hsGrabPalmU, -1.f); }
        float GrabSeatU() { return Num(T().hsGrabSeatU, 0.f); }

        int   FingersMode() { const float v = Num(T().hsGrabFingers, 1.f); return v < 0.5f ? 0 : (v < 1.5f ? 1 : 2); }
        bool  GrabNodeOn() { return Num(T().hsGrabNode, 1.f) >= 0.5f; }
        bool  PassEarlyOn() { return Num(T().hsGrabPassEarly, 0.f) >= 0.5f; }

        bool  NpcPullOn() { return Num(T().hsGrabNpcPull, 1.f) >= 0.5f; }
        bool  WristOn() { return Num(T().hsGrabWrist, 1.f) >= 0.5f; }
        bool  SeatHiggsOn() { return Num(T().hsGrabSeatHiggs, 1.f) >= 0.5f; }
        float FingHz() { return Num(T().hsGrabFingHz, 4.f); }
        bool  FingSnap() { return Num(T().hsGrabFingSnap, 0.f) >= 0.5f; }
        bool  SideTestOn() { return Num(T().hsGrabSide, 1.f) >= 0.5f; }

        bool  ThumbPoseOn() { return Num(T().hsGrabThumbPose, 1.f) >= 0.5f; }
        bool  ThumbOwnPath() { return Num(T().hsGrabThumbCurve, 1.f) >= 0.5f; }
        float WristTiltDeg() { return Num(T().hsGrabWristTiltDeg, 0.f); }

        bool  WristLineOwn() { return Num(T().hsGrabWristLine, 1.f) >= 0.5f; }
        bool  PassEarlyOwnOn() { return Num(T().hsGrabPassEarlyOwn, 0.f) >= 0.5f; }
        bool  PullRampOn() { return Num(T().hsGrabPullRamp, 1.f) >= 0.5f; }
        bool  PassEarlyFor(bool a_player) { return GrabRule::PassEarlyKey(a_player, PassEarlyOwnOn(), PassEarlyOn()); }

        int   FeedVelMode() { const float v = Num(T().hsGrabFeedVel, 2.f); return v < 0.5f ? 0 : (v < 1.5f ? 1 : 2); }
        bool  FeedVelFor(bool a_player) { const int m = FeedVelMode(); return a_player ? m >= 1 : m >= 2; }
        int   TipAlongMode() { const float v = Num(T().hsTipFitAlong, 1.f); return v < 0.5f ? 0 : (v < 1.5f ? 1 : 2); }
        bool  TipAlongFor(bool a_player) { const int m = TipAlongMode(); return a_player ? m >= 1 : m >= 2; }
        bool  TipThinOn() { return Num(T().hsTipFitThin, 1.f) >= 0.5f; }
        bool  PpbSkelOnly() { return Num(T().hsPpbSkelOnly, 1.f) >= 0.5f; }
        bool  TipAsyncOn() { return Num(T().hsTipFitAsync, 1.f) >= 0.5f; }

        bool  TipFlatOn() { return Num(T().hsTipFitFlat, 1.f) >= 0.5f; }
        std::string FitKey(const std::string& a_p1, bool a_flat) { return BodyDiskCore::Lower(a_p1) + (a_flat ? "" : "|b99"); }
        std::string FitKeyPath(const std::string& a_key) { const std::size_t b = a_key.find('|'); return b == std::string::npos ? a_key : a_key.substr(0, b); }
        float UsSince(std::chrono::steady_clock::time_point a_t0) {
            return static_cast<float>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - a_t0).count()) / 1000.f;
        }

        constexpr float kHiggsLerpDefS = 0.1f;
        float g_higgsLerpS  = -1.f;
        bool  g_higgsLerpOk = false;

        float g_higgsPalmPos[3]{ 0.f, -2.4f, 6.f }, g_higgsPalmVec[3]{ -0.018f, -0.965f, 0.261f };
        bool  g_higgsPalmRead = false;
        int   g_higgsPalmIniN = 0;
        void HiggsPalmRead() {
            if (g_higgsPalmRead) return;
            g_higgsPalmRead = true;
            char        exe[MAX_PATH]{};
            const DWORD n = ::GetModuleFileNameA(nullptr, exe, MAX_PATH);
            if (n == 0 || n >= MAX_PATH) return;
            std::string path(exe, n);
            const auto  cut = path.find_last_of("\\/");
            if (cut == std::string::npos) return;
            path = path.substr(0, cut + 1) + "Data\\SKSE\\Plugins\\higgs_vr.ini";
            static const char* const kK[6] = { "PalmPositionX", "PalmPositionY", "PalmPositionZ", "PalmVectorX", "PalmVectorY", "PalmVectorZ" };
            float* const dst[6] = { &g_higgsPalmPos[0], &g_higgsPalmPos[1], &g_higgsPalmPos[2], &g_higgsPalmVec[0], &g_higgsPalmVec[1], &g_higgsPalmVec[2] };
            for (int i = 0; i < 6; ++i) {
                char        buf[64]{};
                const DWORD l = ::GetPrivateProfileStringA("Settings", kK[i], "", buf, sizeof(buf), path.c_str());
                if (l == 0) continue;
                char*       e = nullptr;
                const float f = std::strtof(buf, &e);
                if (e == buf || !std::isfinite(f)) continue;
                *dst[i] = f;
                ++g_higgsPalmIniN;
            }
        }
        constexpr float kHiggsNearDefM = 0.08f;
        float g_higgsNearM = -1.f;
        bool  g_higgsNearOk = false;
        bool  g_reachSaid = false;

        void PalmReachRead() {
            if (g_higgsNearM < 0.f) {
                double v = 0.0;
                auto*  hig = Interop::GetHiggs();
                g_higgsNearOk = hig && hig->GetSettingDouble("NearCastRadius", v) && std::isfinite(v) && v > 0.0;
                g_higgsNearM  = g_higgsNearOk ? static_cast<float>(v) : kHiggsNearDefM;
                double lv = 0.0;
                g_higgsLerpOk = hig && hig->GetSettingDouble("physicsGrabLerpHandTimeMin", lv) && std::isfinite(lv) && lv >= 0.0;
                g_higgsLerpS  = g_higgsLerpOk ? static_cast<float>(lv) : kHiggsLerpDefS;
            }
            HiggsPalmRead();
            if (!g_reachSaid && LogOn()) {
                g_reachSaid = true;
                logger::info("HSHL GRAB REACH: the palm rule's reach = {:.2f} u ({}) - HIGGS's NearCastRadius {:.4f} m {} [hsGrabPalmU {:.2f}]",
                             GrabPalmUKey() >= 0.f ? GrabPalmUKey() : g_higgsNearM * kH2S, GrabPalmUKey() >= 0.f ? "hsGrabPalmU" : "HIGGS's own pick radius", g_higgsNearM,
                             g_higgsNearOk ? "(read through HIGGS's settings API)" : "(HIGGS's setting not readable: his higgs_vr.ini's 0.08 m)", GrabPalmUKey());
                logger::info("HSHL GRAB HIGGS: HIGGS's palm point {:.2f} / {:.2f} / {:.2f} and palm vector {:.3f} / {:.3f} / {:.3f} (hand space, the left hand's x mirrored) - {} "
                             "of 6 values from his higgs_vr.ini (the rest HIGGS's shipped) [hsGrabSeatHiggs {}] | HIGGS's lerp of a hand onto a grab {:.2f} s ({}) = your drawn "
                             "wrist's lerp-in [hsGrabWrist {}]", g_higgsPalmPos[0], g_higgsPalmPos[1], g_higgsPalmPos[2], g_higgsPalmVec[0], g_higgsPalmVec[1], g_higgsPalmVec[2],
                             g_higgsPalmIniN, SeatHiggsOn() ? 1 : 0, g_higgsLerpS, g_higgsLerpOk ? "physicsGrabLerpHandTimeMin, read through HIGGS's settings API"
                                                                                                 : "HIGGS's setting not readable: his higgs_vr.ini's 0.1 s", WristOn() ? 1 : 0);
            }
        }
        float PalmReachU() {
            const float k = GrabPalmUKey();
            if (k >= 0.f) return k;
            return (g_higgsNearM >= 0.f ? g_higgsNearM : kHiggsNearDefM) * kH2S;
        }
        const char* PalmReachName() {
            return GrabPalmUKey() >= 0.f ? "hsGrabPalmU" : (g_higgsNearOk ? "HIGGS NearCastRadius" : "his higgs_vr.ini's 0.08 m (HIGGS's setting not readable)");
        }

        struct FitRes {
            bool                   ok{ false }, along{ false };
            std::string            why, alongWhy;
            ShlongTipFit::FitOut   fo, fo97;
            ShlongTipFit::AlongRow ar[ShlongTipFit::kRows];
            ShlongTipFit::Scales   sc;
        };
        struct FitLand {
            std::uint32_t ticket{ 0 };
            RE::FormID    id{ 0 };
            std::string   key;
            bool          decodeOnly{ false }, meshOk{ false };
            std::string   meshWhy;
            std::shared_ptr<const ShlongTipFit::Mesh> mesh;
            FitRes        res;
            float         decodeUs{ 0.f }, fitUs{ 0.f };
            std::size_t   bytes{ 0 };
        };

        struct HitBody { RE::FormID her{ 0 }; int slot{ -1 }; bool left{ false }; int kind{ 0 }; std::uint32_t part{ 0 }; std::string herName, bodyName; };
        struct HitOne {
            std::uint64_t key{ 0 };
            RE::FormID    her{ 0 };
            int           cap{ -1 }, child{ -1 };
            std::uint64_t startMs{ 0 }, sayMs{ 0 };
            float         deepMax{ -1.0e9f }, deepSec{ -1.0e9f };
            int           reads{ 0 };
            bool          seen{ false };
            std::string   text;
        };

        struct Link {
            void*                         bhk{ nullptr };
            void*                         joint{ nullptr };
            RE::hkpRagdollConstraintData* rd{ nullptr };
            float comM[3]{};
            float rowA[3]{}, rowB[3]{};
            float rowR{ kRowR };
            float lenPrev0{ 0.f }, lenNext0{ 0.f };
            float lenPrevW{ 0.f }, lenNextW{ 0.f };
            float animR[9]{ 1, 0, 0, 0, 1, 0, 0, 0, 1 };
            float wroteR[9]{};
            bool  wrote{ false };
            float massKg{ 0.f };
        };
        struct Rig {
            RE::FormID    id{ 0 };
            std::string   name;
            bool          used{ false }, built{ false }, player{ false }, futa{ false }, pcw{ false };
            int           slot{ -1 };

            RE::NiPointer<RE::bhkWorld> world;
            std::uint32_t wgen{ 0 };
            float         org[3]{};
            const void*   root3D{ nullptr };
            RE::NiPointer<RE::NiAVObject> rootHold;

            RE::NiPointer<RE::NiAVObject> gen[kLinks + 1];
            RE::NiPointer<RE::NiAVObject> par[kLinks + 1];
            RE::NiPointer<RE::NiAVObject> scr, scrPar;

            void* anchor{ nullptr };
            Link  link[kLinks];
            void* scrAnchor{ nullptr };
            void* scrBody{ nullptr };
            void* scrJoint{ nullptr };
            RE::hkpRagdollConstraintData* scrRd{ nullptr };
            float scrAnimR[9]{ 1, 0, 0, 0, 1, 0, 0, 0, 1 }, scrWroteR[9]{};
            bool  scrWrote{ false };

            float sNow{ 0.f }, lenSum{ 0.f }, lenLo{ kFlacSumU }, lenHi{ kErectSumU };
            float lastAnc[3]{};
            bool  lastAncOk{ false };
            std::uint32_t owner{ 0 }, limbs{ 0 };

            int   frames{ 0 }, writes{ 0 }, gaps{ 0 }, reseats{ 0 }, nanSkip{ 0 }, liveOk{ 0 };
            float coneMin{ 999.f }, coneMax{ 0.f }, sMin{ 9.f }, sMax{ -1.f }, gapMaxU{ 0.f };
            std::uint64_t lastLogMs{ 0 };
            std::string   notBuilt;

            float restQ[kLinks][4]{};
            float fixQ[kLinks][4]{};
            bool  restInit{ false };
            float winPrev[kLinks]{ -1.f, -1.f, -1.f, -1.f, -1.f, -1.f };
            float twPrev[kLinks]{ -1.f, -1.f, -1.f, -1.f, -1.f, -1.f };
            float plPrev{ -1.f };
            float aimPrevQ[kLinks][4]{};
            bool  aimPrevOk{ false };
            float offAimMax[kLinks]{}, aimMoveMax[kLinks]{}, aimMoveSum[kLinks]{};
            int   touchFrames[kLinks]{}, gapVel{ 0 };

            void* rod{ nullptr };
            void* rodJoint{ nullptr };
            RE::hkpRagdollConstraintData* rodRd{ nullptr };
            bool  rigidOn{ false }, rodFailed{ false };
            RigidRule::Mem rigidMem{};
            float rodCom[3]{}, rodPivB[3]{};
            float rodA[kLinks][3]{}, rodB[kLinks][3]{}, rodR[kLinks]{};
            float rodWinPrev{ -1.f }, rodTwPrev{ -1.f }, rodPlPrev{ -1.f };
            int   rigidFrames{ 0 }, rigidSwaps{ 0 }, rodGaps{ 0 }, rodTouchFrames{ 0 };
            float rodOffAimMax{ 0.f }, rodGapMaxU{ 0.f };
            float rigidLoc[kLinks][9]{};

            bool  scrParked{ false };
            float prevAnim0[9]{ 1, 0, 0, 0, 1, 0, 0, 0, 1 };
            float animMove0Max{ 0.f };
            int   animMove0Frames{ 0 }, realTouch[kLinks]{}, rodRealTouch{ 0 };
            std::unordered_map<std::uint32_t, int> partners;

            int   hudState{ -1 };
            bool  reswapArmed{ false };

            bool  chainHard{ false };
            bool  lockOk{ false };
            float lockRel[kLinks][9]{};
            GrabRule::State grab[2];
            int   grabVerdict[2]{ -1, -1 };
            int   grabCap[2]{ -1, -1 };
            float gripH[2][3]{}, gripX[2][3]{};
            bool  gripOk[2]{};
            bool  grabHeld{ false };
            int   grabHand{ -1 };
            bool  grabRod{ false };
            std::uint64_t grabStartMs{ 0 };
            GrabRule::Stroke stroke;
            float grabErrMax{ 0.f };
            int   grabFrames{ 0 };

            float twAimMax[kLinks]{};
            float rodTwAimMax{ 0.f };
            bool  higgsHand[2]{};
            bool  higgsHandWas[2]{};
            std::string higgsNode;
            bool  ignOn{ false };
            bool  ignReach{ true };
            int   ignClear{ 0 };

            bool  grabPalm{ false };
            float palmAxisU[2]{}, palmLagU[2]{};
            float palmStartU{ 0.f };
            float palmAxisMaxU{ 0.f }, palmLagMaxU{ 0.f };
            float palmLagHoldMaxU{ 0.f };
            std::uint64_t palmLogMs{ 0 };
            float higgsFing[2][5]{};
            bool  higgsFingOk[2]{};

            bool  p2Near[2]{};
            std::uint64_t p2NearFrame[2]{};
            bool  p2Free[2]{};
            bool  higgsBusy[2]{};
            std::string higgsNodeRaw[2];
            bool  nodeWant[2]{};
            float nodeT[2][3]{}, nodeR[2][9]{};
            int   nodeCap[2]{ -1, -1 };
            RE::NiPointer<RE::NiAVObject> grabNode[2];
            bool  nodeNamed[2]{};
            bool  nodeAtGrab[2]{};

            std::uint64_t poseLogMs{ 0 };
            float swingAim[3]{}, swingNow[3]{};
            std::uint64_t swingFrame{ 0 };
            std::uint64_t firstNextMs{ 0 };
            int   firstN{ 99 };
            float com0[3]{};
            bool  com0Ok{ false };
            GrabRule::LagRun lagRun;

            float grabTgt[3]{};
            bool  grabTgtOk{ false };
            float feedD[3]{};
            bool  feedOk{ false }, feedFresh{ false };
            std::uint64_t feedHold{ 0 };
            float feedSpinMax{ 0.f };
            int   feedFrames{ 0 };
            int   fitState{ 0 };
            std::uint32_t fitTicket{ 0 };
            std::uint64_t fitPostFrame{ 0 }, fitLandFrame{ 0 };
            float fitCaptureUs{ 0.f }, fitReadUs{ 0.f };
            std::shared_ptr<FitLand> fitLand;
            std::uint64_t hitLogMs{ 0 };
            std::unordered_map<std::uintptr_t, HitBody> hitBody;
            std::vector<HitOne> hits;

            float rfAngNow[kLinks]{}, rfAngMax[kLinks]{};
            float rfTipNow{ 0.f }, rfTipMax{ 0.f };
            float rfPivNow{ 0.f }, rfPivMax{ 0.f };
            std::uint32_t rfFrames{ 0 };

            bool          guideOn{ false }, guideIn{ false };
            std::uint32_t guideHer{ 0 };
            int           guideKind{ -1 };
            std::string   guideHerName;
            std::uint64_t guideOnMs{ 0 };
            std::uint32_t guideOnFrames{ 0 };
            std::uint32_t gwNear{ 0 }, gwIn{ 0 }, gwHeld{ 0 }, gwEdges{ 0 }, gwLim[6]{};
            float         gwTurnSum{ 0.f }, gwTurnMax{ 0.f }, gwWantMax{ 0.f }, gwDistMin{ 1e9f }, gwInMax{ -1e9f };
            std::uint32_t gwSaidHer{ 0 }, gwSaidMask{ 0 }, gwSaid{ 0 };
            int           gwSaidKind{ -1 };

            std::uint64_t ghKey{ 0 }, ghKeyPrev{ 0 };
            float         ghTgt[3]{}, ghCmp[3]{};
            float         ghShare{ 0.f }, ghDepth{ 0.f }, ghOm[3]{};
            int           ghStamp{ -9 };
            std::uint64_t ghHold{ 0 };
            std::uint32_t ghHer{ 0 };
            int           ghFrame{ -9 };
            float         ghAx[3]{}, ghTurn{ 0.f }, ghPart{ 0.f };
            float         ghOffU{ 0.f }, ghOffMaxU{ 0.f };
            float         gwHOffSum{ 0.f }, gwHOffMax{ 0.f }, gwHAskMax{ 0.f };
            std::uint32_t gwHOffN{ 0 }, gwHN{ 0 }, gwHLim[6]{};

            float         gripF[2][3][3]{};
            bool          gripFOk[2]{};
            float         blLine[3]{};
            std::uint64_t blHold{ 0 };
            float         drvX[3]{};
            bool          drvXOk{ false };
            float         blShareMin{ 1.f }, blLineMax{ 0.f };
            std::uint32_t blFrames{ 0 };
            void*         spLis{ nullptr };
            bool          spRefused{ false };

            std::uint32_t ageGen{ 0 };
            int           rodKeys{ 0 };

            float         tsA[kLinks][3]{}, tsB[kLinks][3]{}, tsR[kLinks]{};
            bool          tsOk{ false };
            int           tsScrN{ 0 };
            float         tsScrA[5][3]{}, tsScrB[5][3]{}, tsScrR[5]{};
            float         tsSA[5][3]{}, tsSB[5][3]{}, tsSR[5]{};
            bool          tsSOk{ false };
            int           tState{ 0 };

            float         rodKg{ 0.f };
            float         rodKgNo{ 0.f };
        };
        static_assert(kLinks == 6, "winPrev / twPrev seed six joints");
        Rig  g_rigs[kMaxSlots];
        std::atomic<int> g_live{ 0 };
        std::uint64_t    g_frame = 0;

        Rig* FindRig(RE::FormID a_id) {
            for (auto& r : g_rigs) if (r.used && r.id == a_id) return &r;
            return nullptr;
        }
        int FreeSlot() {
            for (int s = 0; s < kMaxSlots; ++s) if (!g_rigs[s].used) return s;
            return -1;
        }
        void SayOnce(Rig& r, const std::string& a_why) {
            if (r.notBuilt == a_why) return;
            r.notBuilt = a_why;
            if (LogOn()) logger::info("HSHL {:08X} '{}': NOT built - {}", r.id, r.name, a_why);
        }

        struct Job {
            RE::FormID       actorId{ 0 };
            int              kind{ 0 };
            bool             scr{ false };
            std::string      a, b;
            std::uint64_t    sentFrame{ 0 };
            std::atomic<int> state{ 0 };
            std::atomic<int> answer{ -1 };

            bool                       proof{ false };
            std::atomic<std::uint32_t> boolN{ 0 }, boolTrue{ 0 }, boolMask{ 0 };

            bool                 back{ false };
            int                  calls{ 0 }, trues{ 0 };
            std::shared_ptr<int> ledger;
            std::string          why;
        };
        std::vector<std::shared_ptr<Job>> g_jobs;
        std::unordered_map<RE::FormID, bool> g_scrFsmp;
        bool ScrotRefused(RE::FormID a_id) { const auto it = g_scrFsmp.find(a_id); return it != g_scrFsmp.end() && it->second; }
        struct Owned { bool smp{ false }, cbpc{ false }, scr{ false }; const void* smpRoot{ nullptr }; };
        std::unordered_map<RE::FormID, Owned> g_owned;

        struct Swapped { std::string to; std::shared_ptr<int> ledger; };
        std::unordered_map<RE::FormID, Swapped> g_swapped;
        std::unordered_set<RE::FormID> g_savedStill;
        class JobCallback final : public RE::BSScript::IStackCallbackFunctor {
        public:
            explicit JobCallback(std::shared_ptr<Job> a_j) : _j(std::move(a_j)) {}
            void operator()(RE::BSScript::Variable a_v) override {
                _j->answer.store(a_v.IsBool() ? (a_v.GetBool() ? 1 : 0) : -1, std::memory_order_relaxed);
                if (_j->proof) {
                    std::uint32_t n = 0xFFFFFFFFu, tr = 0, mask = 0;
                    if (a_v.IsArray())
                        if (const auto arr = a_v.GetArray()) {
                            n = static_cast<std::uint32_t>(arr->size());
                            for (std::uint32_t i = 0; i < n; ++i) {
                                const auto& v = (*arr)[i];
                                if (v.IsBool() && v.GetBool()) {
                                    ++tr;
                                    if (i < 32u) mask |= 1u << i;
                                }
                            }
                        }
                    _j->boolN.store(n, std::memory_order_relaxed);
                    _j->boolTrue.store(tr, std::memory_order_relaxed);
                    _j->boolMask.store(mask, std::memory_order_relaxed);
                }
                _j->state.store(2, std::memory_order_release);
            }
            void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}
        private:
            std::shared_ptr<Job> _j;
        };
        bool ScriptInstalled(RE::BSScript::Internal::VirtualMachine* a_vm, const char* a_class) {
            static std::unordered_map<std::string, bool> s_known;
            if (const auto it = s_known.find(a_class); it != s_known.end()) return it->second;
            if (!a_vm) return false;
            RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> ti;
            const bool ok = a_vm->GetScriptObjectType1(RE::BSFixedString(a_class), ti) && ti;
            s_known.emplace(a_class, ok);
            if (!ok) logger::info("HSHL: the Papyrus script '{}' is not installed - PPB never calls it (nothing to hand over there)", a_class);
            return ok;
        }
        void Queue(RE::FormID a_id, int a_kind, const std::string& a_a, const std::string& a_b, bool a_scr = false) {
            auto j     = std::make_shared<Job>();
            j->actorId = a_id;
            j->kind    = a_kind;
            j->a       = a_a;
            j->b       = a_b;
            j->scr     = a_scr;
            j->proof   = a_kind <= 1 && OwnProofOn();
            g_jobs.push_back(std::move(j));
        }

        const char* NameOf(RE::FormID a_id) {
            auto* a = RE::TESForm::LookupByID<RE::Actor>(a_id);
            return a && a->GetName() ? a->GetName() : "?";
        }
        void QueueSwap(RE::FormID a_id, const std::string& a_from, const std::string& a_to, bool a_back, std::shared_ptr<int> a_ledger, const std::string& a_why) {
            auto j     = std::make_shared<Job>();
            j->actorId = a_id;
            j->kind    = 4;
            j->a       = a_from;
            j->b       = a_to;
            j->back    = a_back;
            j->ledger  = std::move(a_ledger);
            j->why     = a_why;
            g_jobs.push_back(std::move(j));
        }

        void SendSwap(RE::FormID a_id, const std::string& a_why) {
            auto& s = g_swapped[a_id];
            if (!s.ledger) s.ledger = std::make_shared<int>(0);
            s.to = kXmlNone;
            if (g_savedStill.erase(a_id)) QueueSwap(a_id, kXmlGone, kXmlNone, false, s.ledger, "this save still held PPB's old still file (gone since B127)");
            QueueSwap(a_id, kXmlOrig, kXmlNone, false, s.ledger, a_why);
        }

        void GiveBackSwap(RE::FormID a_id) {
            const auto it = g_swapped.find(a_id);
            if (it == g_swapped.end()) return;
            QueueSwap(a_id, it->second.to, kXmlOrig, true, it->second.ledger, std::string());
            g_swapped.erase(it);
        }

        bool PumpSwap(const std::shared_ptr<Job>& a_sp, RE::BSScript::Internal::VirtualMachine* a_vm, int a_st) {
            Job& j = *a_sp;
            if (a_st == 0) {
                auto* actor = RE::TESForm::LookupByID<RE::Actor>(j.actorId);
                if (!actor || !a_vm || !ScriptInstalled(a_vm, "DynamicHDT")) {
                    if (LogOn())
                        logger::info("HSHL FSMP SWAP {:08X}: '{}' -> '{}' NOT sent - {}", j.actorId, j.a, j.b,
                                     !actor ? "he is gone" : (!a_vm ? "no Papyrus VM" : "DynamicHDT is not installed"));
                    if (!j.back && j.ledger) *j.ledger += j.trues;
                    return true;
                }
                RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb(new JobCallback(a_sp));
                j.state.store(1, std::memory_order_release);
                j.sentFrame = g_frame;
                ++j.calls;

                auto* args = RE::MakeFunctionArguments(static_cast<RE::Actor*>(actor), RE::BSFixedString(j.a.c_str()), RE::BSFixedString(j.b.c_str()), j.calls == 1, false);
                if (!a_vm->DispatchStaticCall("DynamicHDT", "SwapPhysicsFile", args, cb)) {
                    if (LogOn()) logger::info("HSHL FSMP SWAP {:08X} '{}': '{}' -> '{}' could not be called", j.actorId, NameOf(j.actorId), j.a, j.b);
                    if (!j.back && j.ledger) *j.ledger += j.trues;
                    return true;
                }
                return false;
            }
            if (a_st == 2) {
                if (j.answer.load(std::memory_order_relaxed) == 1) {
                    ++j.trues;
                    j.state.store(0, std::memory_order_release);
                    return false;
                }
                if (!j.back && j.ledger) *j.ledger += j.trues;
                if (LogOn())
                    logger::info("HSHL FSMP SWAP {:08X} '{}': '{}' -> '{}' (persisted): {} worn item(s) switched{} in {} call(s){}{}", j.actorId, NameOf(j.actorId), j.a,
                                 j.b, j.trues, j.back ? " BACK" : "", j.calls,
                                 j.back ? fmt::format(" - his forward swaps had switched {}", j.ledger ? *j.ledger : 0) : std::string(),
                                 j.why.empty() ? std::string() : " | " + j.why);
                return true;
            }
            if (a_st == 1 && g_frame - j.sentFrame > 900) {
                if (!j.back && j.ledger) *j.ledger += j.trues + 1;
                if (LogOn()) logger::info("HSHL FSMP SWAP {:08X}: '{}' -> '{}' never answered (900 frames) - dropped", j.actorId, j.a, j.b);
                return true;
            }
            return false;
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
                if (j.kind == 4) {
                    if (PumpSwap(*it, vm, st)) it = g_jobs.erase(it);
                    else { busy.insert(j.actorId); ++it; }
                    continue;
                }
                const char* what = j.kind == 0 ? "DynamicHDT.TogglePhysics(off)" : j.kind == 1 ? "DynamicHDT.TogglePhysics(on)"
                                 : (j.kind == 2 ? "CBPCPluginScript.StopPhysics" : "CBPCPluginScript.StartPhysics");
                if (st == 0) {
                    auto* actor = RE::TESForm::LookupByID<RE::Actor>(j.actorId);
                    if (!actor || !vm) done = true;
                    else if ((j.kind <= 1 && !ScriptInstalled(vm, "DynamicHDT")) || (j.kind >= 2 && !ScriptInstalled(vm, "CBPCPluginScript"))) done = true;
                    else {
                        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb(new JobCallback(*it));
                        j.state.store(1, std::memory_order_release);
                        j.sentFrame = g_frame;
                        bool sent = false;
                        if (j.kind <= 1) {

                            std::vector<RE::BSFixedString> bones;
                            for (int k = 1; k <= kLinks; ++k) bones.emplace_back(kGenName[k]);
                            if (j.scr) bones.emplace_back(kScrotName);
                            auto* args = RE::MakeFunctionArguments(static_cast<RE::Actor*>(actor), std::move(bones), j.kind == 1);
                            sent = vm->DispatchStaticCall("DynamicHDT", "TogglePhysics", args, cb);
                        } else {
                            auto* args = RE::MakeFunctionArguments(static_cast<RE::Actor*>(actor), RE::BSFixedString(j.a.c_str()));
                            sent = vm->DispatchStaticCall("CBPCPluginScript", j.kind == 2 ? "StopPhysics" : "StartPhysics", args, cb);
                        }
                        if (!sent) done = true;
                    }
                } else if (st == 2) {
                    if (LogOn())
                        logger::info("HSHL OWN {:08X}: {}('{}'{}) done", j.actorId, what, j.kind <= 1 ? "Gen01..Gen06" : j.a.c_str(),
                                     j.kind <= 1 && j.scr ? " + GenScrot" : "");
                    if (j.proof && LogOn()) {
                        const std::uint32_t n = j.boolN.load(std::memory_order_relaxed);
                        if (n == 0xFFFFFFFFu)
                            logger::info("HSHL OWNPROOF {:08X}: {} answered no Bool[] (not a list) - FSMP's hand-over NOT proven by its answer", j.actorId, what);
                        else
                            logger::info("HSHL OWNPROOF {:08X}: {} answered {} value(s), {} true (one bit per bone in the order sent, Gen01 first{}: 0x{:X}) - {}",
                                         j.actorId, what, n, j.boolTrue.load(std::memory_order_relaxed), j.scr ? ", GenScrot last" : "",
                                         j.boolMask.load(std::memory_order_relaxed),
                                         n > 0 && j.boolTrue.load(std::memory_order_relaxed) == n ? "every bone accepted" : "NOT every bone accepted");
                    }
                    if (j.proof && j.kind == 0 && j.scr) {
                        const std::uint32_t n = j.boolN.load(std::memory_order_relaxed);
                        g_scrFsmp[j.actorId] = n != 0xFFFFFFFFu && n > static_cast<std::uint32_t>(kLinks) &&
                                               !((j.boolMask.load(std::memory_order_relaxed) >> kLinks) & 1u);
                    }
                    done = true;
                } else if (st == 1 && g_frame - j.sentFrame > 900)
                    done = true;
                if (done) it = g_jobs.erase(it);
                else { busy.insert(j.actorId); ++it; }
            }
        }

        void TakeOver(Rig& r, RE::Actor* a) {
            auto& o = g_owned[r.id];
            const auto* root = a ? a->Get3D(false) : nullptr;
            const bool newRoot = o.smpRoot != root;
            const bool scr = r.scrBody != nullptr;
            const int  blind = FsmpBlind();
            if (blind == 0) GiveBackSwap(r.id);
            else if (On(T().hsSmpSwap, true)) SendSwap(r.id, std::string());
            if (blind == 0 && On(T().hsSmpSwap, true) && (!o.smp || newRoot || scr != o.scr)) {
                Queue(r.id, 0, std::string(), std::string(), scr);
                o.smp = true;
                o.scr = scr;
            }
            if (On(T().hsCbpcStop, true) && (!o.cbpc || newRoot)) {
                for (int k = 1; k <= kLinks; ++k) Queue(r.id, 2, kGenName[k], std::string());
                o.cbpc = true;
            }
            o.smpRoot = root;
        }
        void HandBack(RE::FormID a_id) {
            g_scrFsmp.erase(a_id);
            GiveBackSwap(a_id);
            auto it = g_owned.find(a_id);
            if (it == g_owned.end()) return;
            if (it->second.smp) Queue(a_id, 1, std::string(), std::string(), it->second.scr);
            if (it->second.cbpc)
                for (int k = 1; k <= kLinks; ++k) Queue(a_id, 3, kGenName[k], std::string());
            g_owned.erase(it);
        }

        bool ActorInScene(RE::Actor* a) {
            static bool            s_res    = false;
            static RE::TESFaction* s_ostim  = nullptr;
            static RE::TESFaction* s_sexlab = nullptr;
            if (!s_res)
                if (auto* dh = RE::TESDataHandler::GetSingleton()) {
                    s_ostim  = dh->LookupForm<RE::TESFaction>(0xECA, "OStim.esp");
                    s_sexlab = dh->LookupForm<RE::TESFaction>(0xE50F, "SexLab.esm");
                    s_res    = true;
                }
            if (!a) return false;
            const bool isPc = a->IsPlayerRef();
            if (s_ostim && a->GetFactionRank(s_ostim, isPc) >= 0) return true;
            if (s_sexlab && a->GetFactionRank(s_sexlab, isPc) >= 1) return true;
            return false;
        }

        void SavedStillTick() {
            if (g_savedStill.empty()) return;
            for (auto it = g_savedStill.begin(); it != g_savedStill.end();) {
                auto* a = RE::TESForm::LookupByID<RE::Actor>(*it);
                const bool his = FindRig(*it) && FsmpBlind() > 0 && On(T().hsSmpSwap, true);
                if (!a || !a->Get3D(false) || ActorInScene(a) || his) { ++it; continue; }
                QueueSwap(*it, kXmlGone, kXmlOrig, true, nullptr, "this save still held PPB's old still file (gone since B127) and no Havok shaft stands on him");
                it = g_savedStill.erase(it);
            }
        }

        std::unordered_map<RE::FormID, std::string> g_waitSaid;
        void Wait(RE::Actor* a, const std::string& a_why) {
            if (!a || !Log2()) return;
            const RE::FormID id = a->GetFormID();
            auto it = g_waitSaid.find(id);
            if (it != g_waitSaid.end() && it->second == a_why) return;
            g_waitSaid[id] = a_why;
            logger::info("HSHL WAIT {:08X} '{}' ({}): no Havok shlong - {}", id, a->GetName() ? a->GetName() : "", a->IsPlayerRef() ? "the player" : "an NPC", a_why);
        }
        void WaitClear(RE::FormID a_id) { g_waitSaid.erase(a_id); }

        struct Found {
            RE::NiAVObject* root{ nullptr };
            RE::NiAVObject* gen[kLinks + 1]{};
            RE::NiAVObject* par[kLinks + 1]{};
            RE::NiAVObject* scr{ nullptr };
            RE::NiAVObject* scrPar{ nullptr };
            bool futa{ false };
            const CapsuleDescriptor::FamilyDesc* fam{ nullptr };
            const CapsuleDescriptor::PartDesc*   part{ nullptr };
        };

        bool Eligible(RE::Actor* a, Found& f, std::string& a_why) {
            f = Found{};
            if (!a) return false;
            f.root = a->Get3D(false);
            if (!f.root) { a_why = "no 3D"; return false; }
            if (PpbApi::IsExcludedActor(a)) { a_why = "a child or a mannequin - never"; return false; }
            if (GrabDiag::IsWerewolfActor(a)) { a_why = "a werewolf"; return false; }
            if (DismemberGuard::IsExcluded(a)) { a_why = "the dismember guard excludes him"; return false; }
            if (auto* st = a->AsActorState()) {
                const auto life = st->GetLifeState();
                if (life == RE::ACTOR_LIFE_STATE::kDead || life == RE::ACTOR_LIFE_STATE::kDying) { a_why = "dead or dying"; return false; }
            }
            auto* base = a->GetActorBase();
            const bool female = base && base->GetSex() == RE::SEX::kFemale;

            const int show = GenitalProbe::ShowingMode();
            if (female) {
                if (!On(T().hsFuta, true)) { a_why = "a woman (hsFuta 0)"; return false; }
                if (show >= 1) {
                    if (!GenitalProbe::IsExposed(a)) { a_why = fmt::format("no shlong mesh showing in her slot 52 [hsShowingCheck {}]", show); return false; }
                } else if (!GenitalProbe::HasVisibleGenGeometry(a)) { a_why = "no visible geometry under her Gen chain"; return false; }
                f.futa = true;
            } else if (!GenitalProbe::IsExposed(a)) {
                a_why = show >= 1 ? fmt::format("not showing (no mesh weighted to Gen06 drawn in his slot 52) [hsShowingCheck {}]", show) : std::string("not exposed (TNG slot 52)");
                return false;
            }
            bool unknown = false;

            if (PpbSkelOnly() && !a->IsPlayerRef() && CapsuleDescriptor::FamilyOf(a) == CapsuleDescriptor::Family::Unknown) {
                a_why = "not on a PPB skeleton (or his family not resolved yet) [hsPpbSkelOnly 1]";
                return false;
            }
            f.fam = CapsuleDescriptor::NewFamilyOf(a, &unknown);
            if (f.fam && !f.futa) f.part = CapsuleDescriptor::BodyPartOf(a, CapsuleDescriptor::BodyPart::Shlong);
            for (int k = 0; k <= kLinks; ++k) {
                f.gen[k] = f.root->GetObjectByName(RE::BSFixedString(kGenName[k]));
                if (!f.gen[k]) { a_why = fmt::format("no '{}' node", kGenName[k]); return false; }
                f.par[k] = f.gen[k]->parent;
                if (!f.par[k]) { a_why = fmt::format("'{}' hangs from nothing", kGenName[k]); return false; }
            }

            for (int k = 2; k <= kLinks; ++k) {
                RE::NiAVObject* p = f.gen[k]->parent;
                bool ok = false;
                for (int up = 0; up < 3 && p; ++up, p = p->parent)
                    if (p == f.gen[k - 1]) { ok = true; break; }
                if (!ok) { a_why = fmt::format("'{}' does not hang from '{}'", kGenName[k], kGenName[k - 1]); return false; }
            }
            if (!f.futa) {
                f.scr = f.root->GetObjectByName(RE::BSFixedString(kScrotName));
                f.scrPar = f.scr ? f.scr->parent : nullptr;
                if (!f.scrPar) f.scr = nullptr;
            }
            return true;
        }

        struct Xf { float R[9]{ 1, 0, 0, 0, 1, 0, 0, 0, 1 }; float t[3]{}; float s{ 1.f }; };
        Xf WorldXf(const RE::NiAVObject* a_n) {
            Xf x;
            E::RotFromNi(a_n->world.rotate, x.R);
            x.t[0] = a_n->world.translate.x; x.t[1] = a_n->world.translate.y; x.t[2] = a_n->world.translate.z;
            x.s = a_n->world.scale;
            return x;
        }

        bool RelPos(const RE::NiAVObject* a_anc, const RE::NiAVObject* a_n, float o[3]) {
            float p[3] = { 0.f, 0.f, 0.f };
            const RE::NiAVObject* n = a_n;
            for (int guard = 0; n && n != a_anc && guard < 6; ++guard, n = n->parent) {
                float R[9], q[3];
                E::RotFromNi(n->local.rotate, R);
                const float s = n->local.scale;
                const float ps[3] = { p[0] * s, p[1] * s, p[2] * s };
                E::MulVec(R, ps, q);
                p[0] = q[0] + n->local.translate.x; p[1] = q[1] + n->local.translate.y; p[2] = q[2] + n->local.translate.z;
            }
            if (n != a_anc) return false;
            std::memcpy(o, p, sizeof(p));
            return Finite(o, 3);
        }

        bool RelRot(const RE::NiAVObject* a_anc, const RE::NiAVObject* a_n, float o[9]) {
            float M[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
            const RE::NiAVObject* n = a_n;
            for (int guard = 0; n && n != a_anc && guard < 6; ++guard, n = n->parent) {
                float R[9], tmp[9];
                E::RotFromNi(n->local.rotate, R);
                E::MulRot(R, M, tmp);
                std::memcpy(M, tmp, sizeof(M));
            }
            if (n != a_anc) return false;
            std::memcpy(o, M, sizeof(M));
            return GoodRot(o);
        }

        void LagRot(const RE::NiAVObject* a_genK, const RE::NiAVObject* a_parNext, float o[9]) {
            static constexpr float kId[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
            if (a_parNext == a_genK || !RelRot(a_genK, a_parNext, o)) std::memcpy(o, kId, sizeof(kId));
        }
        void ToW(const Rig& r, const float a_gameU[3], float o[3]) {
            o[0] = a_gameU[0] * kS2H - r.org[0];
            o[1] = a_gameU[1] * kS2H - r.org[1];
            o[2] = a_gameU[2] * kS2H - r.org[2];
        }

        PPBRW::IRigWorldInterface1* g_rw = nullptr;
        std::uint32_t               g_tid = 0;
        bool                        g_regFailed = false;

        void* MakeBody(Rig& r, const E::BodyDesc& d, int a_quality) {
            if (!r.pcw) return E::CreateCapsuleBodyLocked(r.world.get(), d);
            void* b = E::CreateCapsuleBodyDetached(d);
            if (!b) return nullptr;
            if (a_quality >= 0) E::SetQualityByte(E::HkOf(b), a_quality);
            if (!g_rw || !g_rw->AddBody(g_tid, r.id, r.wgen, b)) return nullptr;
            return b;
        }
        bool AddJoint(Rig& r, void* a_w, void* a_A, void* a_B) {
            if (!r.pcw) { E::AddJointLocked(r.world.get(), a_w, a_A, a_B); return true; }
            return g_rw && g_rw->AddConstraint(g_tid, r.id, r.wgen, a_w, a_A, a_B);
        }

        void Publish(Rig& r, bool a_live) {
            if (r.slot < 0) return;
            g_slotOwner[r.slot].store(r.owner, std::memory_order_relaxed);
            g_slotOwn[r.slot].store(r.limbs, std::memory_order_relaxed);
            g_slotId[r.slot].store(a_live ? r.id : 0u, std::memory_order_relaxed);
            if (!a_live) g_touchState[r.slot].store(0, std::memory_order_relaxed);
            g_slotLive[r.slot].store(a_live, std::memory_order_relaxed);
        }

        void ReleaseRefs(Rig& r) {
            if (FrameLanes::HeldListOn() && r.rootHold) {
                FrameLanes::HeldTree t;
                t.root = std::move(r.rootHold);
                for (auto& n : r.gen) t.Take(n);
                for (auto& n : r.par) t.Take(n);
                t.Take(r.scr);
                t.Take(r.scrPar);
                for (auto& n : r.grabNode) t.Take(n);
                FrameLanes::DeferRelease(std::move(t));
            }
            for (auto& n : r.grabNode) n.reset();
            for (auto& n : r.gen) n.reset();
            for (auto& n : r.par) n.reset();
            r.scr.reset();
            r.scrPar.reset();
            r.rootHold.reset();
        }

        void RestoreBones(Rig& r) {
            RE::NiAVObject* first = nullptr;
            for (int k = 0; k < kLinks; ++k) {
                Link& l = r.link[k];
                if (!l.wrote || !r.gen[k + 1]) continue;
                float L[9];
                E::RotFromNi(r.gen[k + 1]->local.rotate, L);
                bool same = true;
                for (int i = 0; same && i < 9; ++i) same = std::fabs(L[i] - l.wroteR[i]) < 1e-6f;
                if (same && GoodRot(l.animR)) {
                    E::NiFromRot(l.animR, r.gen[k + 1]->local.rotate);
                    if (!first) first = r.gen[k + 1].get();
                }
                l.wrote = false;
            }
            if (r.scrWrote && r.scr && GoodRot(r.scrAnimR)) {
                float L[9];
                E::RotFromNi(r.scr->local.rotate, L);
                bool same = true;
                for (int i = 0; same && i < 9; ++i) same = std::fabs(L[i] - r.scrWroteR[i]) < 1e-6f;
                if (same) {
                    E::NiFromRot(r.scrAnimR, r.scr->local.rotate);
                    RE::NiUpdateData ud{};
                    r.scr->UpdateDownwardPass(ud, 0);
                }
                r.scrWrote = false;
            }
            if (first) {
                RE::NiUpdateData ud{};
                first->UpdateDownwardPass(ud, 0);
            }
        }
        void GrabRigDown(Rig& r);
        void NpcRigDown(Rig& r);

        void Teardown(Rig& r, const char* a_why) {
            if (r.built) {
                if (!r.pcw) {
                    if (r.world) {
                        E::WorldWriteLock lock(r.world.get());
                        for (int k = 0; k < kLinks; ++k) {
                            void* parent = k == 0 ? r.anchor : r.link[k - 1].bhk;
                            if (r.link[k].joint) E::DestroyJointLocked(r.link[k].joint, r.link[k].bhk, parent);
                        }
                        if (r.scrJoint) E::DestroyJointLocked(r.scrJoint, r.scrBody, r.scrAnchor);
                        if (r.rodJoint) E::DestroyJointLocked(r.rodJoint, r.rod, r.anchor);
                        for (int k = 0; k < kLinks; ++k) if (r.link[k].bhk) E::RemoveBodyLocked(r.link[k].bhk, r.world.get());
                        if (r.anchor) E::RemoveBodyLocked(r.anchor, r.world.get());
                        if (r.scrBody) E::RemoveBodyLocked(r.scrBody, r.world.get());
                        if (r.scrAnchor) E::RemoveBodyLocked(r.scrAnchor, r.world.get());
                        if (r.rod) E::RemoveBodyLocked(r.rod, r.world.get());
                    }
                } else if (g_rw && g_tid) {
                    auto out = [&](void* b) { if (b) g_rw->RemoveBody(g_tid, r.id, b); };
                    for (int k = 0; k < kLinks; ++k) out(r.link[k].bhk);
                    out(r.anchor);
                    out(r.scrBody);
                    out(r.scrAnchor);
                    out(r.rod);
                }
                g_live.fetch_sub(1, std::memory_order_relaxed);
                if (r.player) g_playerWord.store(0, std::memory_order_relaxed);
                if (LogOn())
                    logger::info("HSHL DOWN {:08X} '{}' ({}, {}): {} - {} frames, {} bone writes, {} reseats, {} pivot-gap closes (max {:.2f} u), s {:.2f}..{:.2f}",
                                 r.id, r.name, r.player ? "the player" : (r.futa ? "a futa" : "a male NPC"), r.pcw ? "his PCW" : "the game world", a_why,
                                 r.frames, r.writes, r.reseats, r.gaps, r.gapMaxU, r.sMin > 8.f ? 0.f : r.sMin, r.sMax < 0.f ? 0.f : r.sMax);
            }
            if (r.guideOn && LogOn())
                logger::info("HSHL GUIDE OFF {:08X} '{}' {} (your shaft's rig went down: {}) | it aimed {:.1f} s, {} frame(s)", r.guideHer, r.guideHerName,
                             r.guideKind == 1 ? "anal" : "vaginal", a_why ? a_why : "?", static_cast<float>(NowMs() - r.guideOnMs) / 1000.f, r.guideOnFrames);
            if (r.built) RestoreBones(r);
            if (r.player) GrabRigDown(r);
            else NpcRigDown(r);
            Publish(r, false);
            ReleaseRefs(r);
            r.world.reset();
            r = Rig{};
        }

        void Forget(Rig& r) {
            if (r.built) {
                g_live.fetch_sub(1, std::memory_order_relaxed);
                if (r.player) g_playerWord.store(0, std::memory_order_relaxed);
            }
            if (r.player) GrabRigDown(r);
            else NpcRigDown(r);
            Publish(r, false);
            ReleaseRefs(r);
            r.world.reset();
            r = Rig{};
        }

        void FitRun(const ShlongTipFit::Mesh& a_m, double a_mix, int a_mode, double a_inset, const ShlongTipFit::Rows& a_today, bool a_along,
                    const ShlongTipFit::Scales& a_sc, FitRes& o, bool a_fillThin = false) {
            o    = FitRes{};
            o.sc = a_sc;
            o.ok = ShlongTipFit::Fit(a_m, a_mix, a_mode, a_inset, a_today, o.fo97, o.why);
            if (!o.ok) return;
            o.fo = o.fo97;
            if (!a_along) return;
            if (a_mode != 2) { o.alongWhy = "the fit along the length needs hsTipFit 2 (B97's fit kept)"; return; }
            ShlongTipFit::FitOut fa;
            std::string          w;
            if (ShlongTipFit::FitAlong(a_m, a_mix, a_inset, a_today, a_sc, fa, o.ar, w, a_fillThin)) {
                o.fo    = fa;
                o.along = true;
            } else
                o.alongWhy = "the fit along the length refused (" + w + "): B97's fit kept";
        }

        ShlongTipFit::Scales ScalesOf(const RE::NiAVObject* const a_gen[], const RE::NiAVObject* a_scr) {
            ShlongTipFit::Scales s;
            const auto sc = [](const RE::NiAVObject* n, double d) { return n && std::isfinite(n->world.scale) && n->world.scale > 0.f ? static_cast<double>(n->world.scale) : d; };
            for (int k = 0; k < ShlongTipFit::kRows; ++k) s.gen[k] = sc(a_gen[k + 1], 1.0);
            s.base  = sc(a_gen[0], s.gen[0]);
            s.scrot = sc(a_scr, s.gen[0]);
            s.known = true;
            return s;
        }

        std::string AlongTail(const FitRes& a_fr) {
            if (!a_fr.along) return a_fr.alongWhy.empty() ? std::string() : " | " + a_fr.alongWhy;
            std::string s = fmt::format(" | ALONG ITS LENGTH at the drawn size [hsTipFitAlong {}]: capsule radius B97 -> now (u):", TipAlongMode());
            for (int k = 0; k < ShlongTipFit::kRows; ++k) {
                const double sc = a_fr.sc.gen[k];
                const auto&  ar = a_fr.ar[k];
                s += fmt::format(" G{} {:.2f}{} -> {:.2f}{}", k + 1, a_fr.fo97.rows.r[k] * sc, a_fr.fo97.fitted[k] ? "" : "*", a_fr.fo.rows.r[k] * sc, a_fr.fo.fitted[k] ? "" : "*");
                if (ar.thin) s += " (filled along its length [hsTipFitThin 1])";
                if (ar.n > 0)
                    s += fmt::format(" ({} ring(s) = {} lengths, drawn x{:.3f}, p20 {:.2f} of {:.2f}..{:.2f} unit-u)", ar.n, ar.copies, ar.e, ar.p20, ar.minV, ar.maxV);
                s += k + 1 < ShlongTipFit::kRows ? "," : "";
            }
            s += fmt::format(" | the bones' world scales Gen01..06 {:.3f} {:.3f} {:.3f} {:.3f} {:.3f} {:.3f}, GenBase {:.3f}, GenScrot {:.3f}", a_fr.sc.gen[0], a_fr.sc.gen[1],
                             a_fr.sc.gen[2], a_fr.sc.gen[3], a_fr.sc.gen[4], a_fr.sc.gen[5], a_fr.sc.base, a_fr.sc.scrot);
            return s;
        }

        struct FitJob {
            std::uint32_t ticket{ 0 };
            RE::FormID    id{ 0 };
            std::string   key, p1, p0;
            std::vector<std::uint8_t> b1, b0;
            bool          bytes{ false }, decodeOnly{ false };
            int           slider{ 0 }, mode{ 2 };
            float         wgt{ 0.f };
            double        inset{ 0.1 };
            bool          along{ false }, fillThin{ false };
            ShlongTipFit::Rows   today;
            ShlongTipFit::Scales sc;
            bool          flat{ false };
        };
        struct MeshEntry { int state{ 0 }; std::string why; std::shared_ptr<const ShlongTipFit::Mesh> mesh; };
        std::mutex                                    g_fitMx;
        std::condition_variable                       g_fitCv;
        std::deque<FitJob>                            g_fitQ;
        std::vector<std::shared_ptr<FitLand>>         g_fitOut;
        std::unordered_map<std::string, MeshEntry>    g_fitMesh;
        std::atomic<int>                              g_fitWorker{ 0 };
        std::uint32_t                                 g_fitTicket = 0;
        std::unordered_map<std::uint32_t, std::shared_ptr<FitLand>> g_fitLanded;
        bool                                          g_fitWarm = true;
        void FitWorkerMain() {
            for (;;) {
                FitJob j;
                {
                    std::unique_lock<std::mutex> lk(g_fitMx);
                    g_fitCv.wait(lk, [] { return !g_fitQ.empty(); });
                    j = std::move(g_fitQ.front());
                    g_fitQ.pop_front();
                }
                auto ans        = std::make_shared<FitLand>();
                ans->ticket     = j.ticket;
                ans->id         = j.id;
                ans->key        = j.key;
                ans->decodeOnly = j.decodeOnly;
                try {
                    std::shared_ptr<const ShlongTipFit::Mesh> mesh;
                    std::string                               why;
                    {
                        std::lock_guard<std::mutex> lk(g_fitMx);
                        if (const auto it = g_fitMesh.find(j.key); it != g_fitMesh.end()) {
                            if (it->second.state == 2) mesh = it->second.mesh;
                            else if (it->second.state == 3) why = it->second.why;
                        }
                    }
                    if (!mesh && why.empty() && j.bytes) {
                        const auto t0 = std::chrono::steady_clock::now();
                        auto       m  = std::make_shared<ShlongTipFit::Mesh>();
                        bool       ok = false;
                        if (j.b1.empty()) why = "not found by the game's file system";
                        else ok = ShlongTipFit::LoadMesh(j.b1, j.b0.empty() ? nullptr : &j.b0, *m, why, j.flat);
                        ans->decodeUs = UsSince(t0);
                        ans->bytes    = j.b1.size() + j.b0.size();
                        std::lock_guard<std::mutex> lk(g_fitMx);
                        auto& e = g_fitMesh[j.key];
                        e.state = ok ? 2 : 3;
                        e.why   = why;
                        if (ok) { e.mesh = m; mesh = m; }
                    }
                    if (!mesh && why.empty()) why = "the file's bytes never reached the fit worker";
                    ans->mesh    = mesh;
                    ans->meshOk  = mesh != nullptr;
                    ans->meshWhy = why;
                    if (mesh && !j.decodeOnly) {
                        const auto t1    = std::chrono::steady_clock::now();
                        const bool mixed = (j.slider & 0x02) != 0 && mesh->have0;
                        FitRun(*mesh, mixed ? j.wgt / 100.0 : -1.0, j.mode, j.inset, j.today, j.along, j.sc, ans->res, j.fillThin);
                        ans->fitUs = UsSince(t1);
                    }
                } catch (...) {
                    ans->meshOk  = false;
                    ans->meshWhy = "the fit worker met an exception";
                }
                std::lock_guard<std::mutex> lk(g_fitMx);
                g_fitOut.push_back(std::move(ans));
            }
        }
        bool FitWorkerUp() {
            const int s = g_fitWorker.load(std::memory_order_relaxed);
            if (s != 0) return s > 0;
            try {
                std::thread(FitWorkerMain).detach();
                g_fitWorker.store(1, std::memory_order_relaxed);
            } catch (...) {
                g_fitWorker.store(-1, std::memory_order_relaxed);
            }
            if (LogOn())
                logger::info("HSHL TIPFIT WORKER: {} [hsTipFitAsync 1]", g_fitWorker.load(std::memory_order_relaxed) > 0
                                 ? "the shlong fit worker STARTED - one plain PPB thread: the genital NIF's decode + the capsule fit run there; the bodies are still made on the main thread"
                                 : "the shlong fit worker could NOT be made - every sizing runs inline on the main thread (B97)");
            return g_fitWorker.load(std::memory_order_relaxed) > 0;
        }
        void FitPostJob(FitJob&& a_j) {
            {
                std::lock_guard<std::mutex> lk(g_fitMx);
                g_fitQ.push_back(std::move(a_j));
            }
            g_fitCv.notify_one();
        }
        struct TipFile { bool tried{ false }, ok{ false }; std::string why; ShlongTipFit::Mesh mesh; };
        std::unordered_map<std::string, TipFile> g_tipFiles;
        bool EndsWithI(const std::string& a_s, const char* a_suf) {
            const std::size_t n = std::strlen(a_suf);
            return a_s.size() >= n && BodyDiskCore::Lower(a_s.substr(a_s.size() - n)) == a_suf;
        }
        void TipFitRows(Rig& r, RE::Actor* a, int a_mode, const FitLand* a_land = nullptr) {
            namespace TF = ShlongTipFit;
            const float was = r.link[kLinks - 1].rowA[1] + r.link[kLinks - 1].rowR;
            const auto kept = [&](const std::string& a_style, const std::string& a_why) {
                if (LogOn())
                    logger::info("HSHL TIPFIT {:08X} '{}' style={} tip={:.2f} (was {:.2f}) unit-u past Gen06 - kept today's rows: {} [hsTipFit {}]", r.id, r.name, a_style,
                                 was, was, a_why, a_mode);
            };
            auto* base = a ? a->GetActorBase() : nullptr;
            auto* race = a ? a->GetRace() : nullptr;
            const bool female = base && base->GetSex() == RE::SEX::kFemale;
            const auto sex    = female ? RE::SEXES::kFemale : RE::SEXES::kMale;
            RE::TESObjectARMA* arma = nullptr;
            const char*        from = "";
            if (a)
                if (auto* b = a->GetBiped(false).get()) {
                    arma = b->objects[RE::BIPED_OBJECTS::kModPelvisSecondary].addon;
                    from = "the slot-52 addon in his biped";
                }
            if (!arma && a && race)
                if (auto* skin = a->GetSkin()) {
                    arma = skin->GetArmorAddonByMask(race, RE::BGSBipedObjectForm::BipedObjectSlot::kModPelvisSecondary);
                    from = "his skin's slot-52 addon";
                }
            if (!arma) { kept("stock", "no slot-52 ArmorAddon (in his biped or his skin)"); return; }
            const char* mdl = arma->bipedModels[sex].GetModel();
            if (!mdl || !*mdl) { kept("stock", fmt::format("the slot-52 addon {:08X} has no {} model", arma->GetFormID(), female ? "female" : "male")); return; }
            std::string m = mdl;
            for (char& ch : m) if (ch == '/') ch = '\\';
            std::string p1 = BodyDiskCore::Lower(m).rfind("meshes\\", 0) == 0 ? m : "meshes\\" + m, p0;
            if (EndsWithI(p1, "_1.nif")) { p0 = p1; p0[p0.size() - 5] = '0'; }
            else if (EndsWithI(p1, "_0.nif")) { p0 = p1; p1[p1.size() - 5] = '1'; }
            const std::string style = TF::StyleOf(p1);
            const TF::Mesh*   mesh  = nullptr;
            std::string       meshWhy;
            const auto        tInline = std::chrono::steady_clock::now();
            if (a_land) {
                if (a_land->meshOk && a_land->mesh) mesh = a_land->mesh.get();
                else meshWhy = a_land->meshWhy;
            } else {
                const bool flat = TipFlatOn();
                auto& tf = g_tipFiles[FitKey(p1, flat)];
                if (!tf.tried) {
                    tf.tried = true;
                    std::vector<std::uint8_t> b1, b0;
                    if (!GameFile::Read(p1, b1)) tf.why = "not found by the game's file system";
                    else {
                        const bool h0 = !p0.empty() && GameFile::Read(p0, b0);
                        tf.ok = TF::LoadMesh(b1, h0 ? &b0 : nullptr, tf.mesh, tf.why, flat);
                    }
                }
                if (tf.ok) mesh = &tf.mesh;
                else meshWhy = tf.why;
            }
            if (!mesh) { kept(style, fmt::format("'{}': {}", p1, meshWhy)); return; }
            const int slider = static_cast<int>(static_cast<std::uint8_t>(arma->data.modelRange[sex]));
            float wgt = base ? base->weight : 0.f;
            if (!(wgt >= 0.f)) wgt = 0.f;
            if (wgt > 100.f) wgt = 100.f;
            const bool mixed = (slider & 0x02) != 0 && mesh->have0;
            TF::Rows today;
            for (int k = 0; k < kLinks; ++k) {
                std::memcpy(today.a[k], r.link[k].rowA, 12);
                std::memcpy(today.b[k], r.link[k].rowB, 12);
                today.r[k] = r.link[k].rowR;
            }

            FitRes frInline;
            if (!a_land) {
                const RE::NiAVObject* gn[kLinks + 1];
                for (int k = 0; k <= kLinks; ++k) gn[k] = r.gen[k].get();
                FitRun(*mesh, mixed ? wgt / 100.0 : -1.0, a_mode, TipFitInset(), today, TipAlongFor(r.player), ScalesOf(gn, r.scr.get()), frInline, TipThinOn());
            }
            const FitRes&     fr = a_land ? a_land->res : frInline;
            if (!fr.ok) { kept(style, fmt::format("'{}': {}", p1, fr.why)); return; }
            const TF::FitOut& fo = fr.fo;
            std::string keptWhy;
            for (int k = 0; k < kLinks; ++k) {
                if (!fo.fitted[k]) {
                    if (a_mode == 2 || k == kLinks - 1) keptWhy += fmt::format("{}G{} {}", keptWhy.empty() ? "" : ", ", k + 1, fo.why[k].empty() ? "?" : fo.why[k]);
                    continue;
                }
                std::memcpy(r.link[k].rowA, fo.rows.a[k], 12);
                std::memcpy(r.link[k].rowB, fo.rows.b[k], 12);
                r.link[k].rowR = fo.rows.r[k];
            }
            const float tip = r.link[kLinks - 1].rowA[1] + r.link[kLinks - 1].rowR;
            const float s6  = r.gen[kLinks] ? r.gen[kLinks]->world.scale : 1.f;
            if (LogOn()) {
                std::string rows;
                for (int k = 0; k < kLinks; ++k) rows += fmt::format("{}{:.2f}{}", k ? " " : "", r.link[k].rowR, fo.fitted[k] ? "" : "*");
                logger::info("HSHL TIPFIT {:08X} '{}' style={} tip={:.2f} (was {:.2f}) unit-u past Gen06 (x his Gen06 scale {:.2f} = {:.2f} u, was {:.2f} u) | '{}'{} - {} verts, "
                             "{} shaft, the glans {:.2f} past Gen06 | rows r {} ({} of 6 fitted{}{}) | inset {:.2f}, bind {} (self-check {:.2f} / {:.2f}) | from {} [hsTipFit {}]{}{}",
                             r.id, r.name, style, tip, was, s6, tip * s6, was * s6, p1,
                             mixed ? fmt::format(" (+_0, weight {:.2f})", wgt / 100.f) : std::string(mesh->have0 ? " (_0 not mixed: no weight slider)" : " (no _0)"),
                             mesh->nVerts, mesh->nShaft, fo.tipY, rows, fo.fittedN, keptWhy.empty() ? "" : "; * kept: ", keptWhy, TipFitInset(),
                             mesh->order ? "transposed" : "as stored", mesh->check[0], mesh->check[1], from, a_mode,
                             (mesh->flatRead ? std::string(" | its shaft part is FLAT (under 5 u tall): read by its longest side, weighted to the Gen chain [hsTipFitFlat 1]")
                                             : std::string()) + AlongTail(fr),
                             a_land ? fmt::format(" | SIZED ON THE FIT WORKER: posted at frame {}, landed at frame {} ({} frame(s) later) - there: the NIF's decode {:.0f} us{}, the fit "
                                                  "{:.0f} us; on the main thread: the capture {:.0f} us (of it the file read {:.0f} us){} [hsTipFitAsync 1]",
                                                  r.fitPostFrame, r.fitLandFrame, r.fitLandFrame - r.fitPostFrame, a_land->decodeUs,
                                                  a_land->decodeUs > 0.f ? fmt::format(" ({} KB)", (a_land->bytes + 512) / 1024) : std::string(" (the session's decoded file)"),
                                                  a_land->fitUs, r.fitCaptureUs, r.fitReadUs, r.fitReadUs > 0.f ? "" : " - no read: the file was read before this session")
                                    : (TipAsyncOn() ? fmt::format(" | sized INLINE on the main thread in {:.0f} us (the fit worker is not running) [hsTipFitAsync 1]", UsSince(tInline))
                                                    : std::string()));
            }
        }

        bool GenPaths(RE::Actor* a, std::string& o_p1, std::string& o_p0, int& o_slider, float& o_wgt) {
            auto* base = a ? a->GetActorBase() : nullptr;
            auto* race = a ? a->GetRace() : nullptr;
            const bool female = base && base->GetSex() == RE::SEX::kFemale;
            const auto sex    = female ? RE::SEXES::kFemale : RE::SEXES::kMale;
            RE::TESObjectARMA* arma = nullptr;
            if (a)
                if (auto* b = a->GetBiped(false).get()) arma = b->objects[RE::BIPED_OBJECTS::kModPelvisSecondary].addon;
            if (!arma && a && race)
                if (auto* skin = a->GetSkin()) arma = skin->GetArmorAddonByMask(race, RE::BGSBipedObjectForm::BipedObjectSlot::kModPelvisSecondary);
            if (!arma) return false;
            const char* mdl = arma->bipedModels[sex].GetModel();
            if (!mdl || !*mdl) return false;
            std::string m = mdl;
            for (char& ch : m) if (ch == '/') ch = '\\';
            std::string p1 = BodyDiskCore::Lower(m).rfind("meshes\\", 0) == 0 ? m : "meshes\\" + m, p0;
            if (EndsWithI(p1, "_1.nif")) { p0 = p1; p0[p0.size() - 5] = '0'; }
            else if (EndsWithI(p1, "_0.nif")) { p0 = p1; p1[p1.size() - 5] = '1'; }
            o_slider = static_cast<int>(static_cast<std::uint8_t>(arma->data.modelRange[sex]));
            float wgt = base ? base->weight : 0.f;
            if (!(wgt >= 0.f)) wgt = 0.f;
            if (wgt > 100.f) wgt = 100.f;
            o_wgt = wgt;
            o_p1  = p1;
            o_p0  = p0;
            return true;
        }
        void TodayRows(const Found& f, ShlongTipFit::Rows& o) {
            for (int k = 0; k < kLinks; ++k) {
                std::memcpy(o.a[k], kRowA[k], 12);
                std::memcpy(o.b[k], kRowB[k], 12);
                o.r[k] = kRowR;
            }
            if (!(f.part && f.fam)) return;
            for (int i = 0; i < f.part->count; ++i) {
                const CapsuleDescriptor::PartRide* rd = CapsuleDescriptor::RideOf(f.fam, f.part, i);
                const char* nn = rd ? CapsuleDescriptor::RideNodeName(rd->node) : nullptr;
                if (!nn) continue;
                for (int k = 0; k < kLinks; ++k)
                    if (std::strcmp(nn, kGenName[k + 1]) == 0) {
                        const bool aUp = rd->a[1] >= rd->b[1];
                        std::memcpy(o.a[k], aUp ? rd->a : rd->b, 12);
                        std::memcpy(o.b[k], aUp ? rd->b : rd->a, 12);
                        o.r[k] = f.part->caps[i].r;
                    }
            }
        }

        bool FitPost(Rig& r, RE::Actor* a, const Found& f, int a_mode) {
            if (!FitWorkerUp()) return false;
            const auto t0 = std::chrono::steady_clock::now();
            FitJob j;
            if (!GenPaths(a, j.p1, j.p0, j.slider, j.wgt)) return false;
            j.flat  = TipFlatOn();
            j.key   = FitKey(j.p1, j.flat);
            j.mode  = a_mode;
            j.inset = TipFitInset();
            j.along = TipAlongFor(r.player);
            j.fillThin = TipThinOn();
            TodayRows(f, j.today);
            j.sc = ScalesOf(f.gen, f.scr);
            bool read = false;
            {
                std::lock_guard<std::mutex> lk(g_fitMx);
                auto& e = g_fitMesh[j.key];
                if (e.state == 0) { e.state = 1; read = true; }
            }
            float readUs = 0.f;
            if (read) {
                const auto tr = std::chrono::steady_clock::now();
                GameFile::Read(j.p1, j.b1);
                if (!j.b1.empty() && !j.p0.empty()) GameFile::Read(j.p0, j.b0);
                readUs  = UsSince(tr);
                j.bytes = true;
            }
            if (++g_fitTicket == 0) ++g_fitTicket;
            j.ticket = g_fitTicket;
            j.id     = r.id;
            r.fitState     = 1;
            r.fitTicket    = j.ticket;
            r.fitPostFrame = g_frame;
            r.fitReadUs    = readUs;
            r.root3D       = f.root;
            FitPostJob(std::move(j));
            r.fitCaptureUs = UsSince(t0);
            return true;
        }

        void FitDrain() {
            std::vector<std::shared_ptr<FitLand>> got;
            {
                std::lock_guard<std::mutex> lk(g_fitMx);
                got.swap(g_fitOut);
            }
            for (auto& an : got) {
                if (an->decodeOnly) {
                    if (LogOn())
                        logger::info("HSHL TIPFIT WARM '{}': {} on the fit worker in {:.0f} us ({} KB){}", FitKeyPath(an->key), an->meshOk ? "decoded" : "NOT decoded", an->decodeUs,
                                     (an->bytes + 512) / 1024, an->meshOk && an->mesh ? fmt::format(" - {} verts, {} shaft", an->mesh->nVerts, an->mesh->nShaft) : " - " + an->meshWhy);
                    continue;
                }
                bool waiting = false;
                for (const auto& rr : g_rigs) waiting = waiting || (rr.used && !rr.built && rr.fitState == 1 && rr.fitTicket == an->ticket);
                if (waiting) g_fitLanded[an->ticket] = an;
            }
        }
        bool FitTake(Rig& r) {
            FitDrain();
            const auto it = g_fitLanded.find(r.fitTicket);
            if (it == g_fitLanded.end()) return false;
            r.fitLand      = it->second;
            r.fitState     = 2;
            r.fitLandFrame = g_frame;
            g_fitLanded.erase(it);
            return true;
        }

        bool Build(Rig& r, RE::Actor* a, const Found& f, std::uint32_t a_playerWord) {
            const auto& t = T();
            const auto  tBuild = std::chrono::steady_clock::now();
            r.root3D = f.root;
            r.rootHold.reset(f.root);
            for (int k = 0; k <= kLinks; ++k) { r.gen[k].reset(f.gen[k]); r.par[k].reset(f.par[k]); }
            r.scr.reset(f.scr);
            r.scrPar.reset(f.scrPar);
            r.futa = f.futa;

            const std::uint32_t comW = WordOfHk(GrabDiag::SlotBodyRaw(a, 11, false));
            r.owner = ((comW & 0x7Fu) == 8 || (comW & 0x7Fu) == 32 || (comW & 0x7Fu) == 33) ? (comW >> 16) : 0u;
            r.limbs = 0;
            for (int slot : { 0, 1, 2, 8, 9, 10 })
                for (int side = 0; side < 2; ++side) {
                    const std::uint32_t w = WordOfHk(GrabDiag::SlotBodyRaw(a, slot, side == 1));
                    if (w && r.owner && (w >> 16) == r.owner) r.limbs |= 1u << ((w >> 8) & 0x1Fu);
                }

            for (int k = 0; k < kLinks; ++k) {
                std::memcpy(r.link[k].rowA, kRowA[k], sizeof(kRowA[k]));
                std::memcpy(r.link[k].rowB, kRowB[k], sizeof(kRowB[k]));
                r.link[k].rowR = kRowR;
            }
            std::vector<std::array<float, 7>> scrRows;
            if (f.part && f.fam) {
                for (int i = 0; i < f.part->count; ++i) {
                    const CapsuleDescriptor::PartRide* rd = CapsuleDescriptor::RideOf(f.fam, f.part, i);
                    const char* nn = rd ? CapsuleDescriptor::RideNodeName(rd->node) : nullptr;
                    if (!nn) continue;
                    const float rr = f.part->caps[i].r;
                    if (std::strcmp(nn, kScrotName) == 0) {
                        scrRows.push_back({ rd->a[0], rd->a[1], rd->a[2], rd->b[0], rd->b[1], rd->b[2], rr });
                        continue;
                    }
                    for (int k = 0; k < kLinks; ++k)
                        if (std::strcmp(nn, kGenName[k + 1]) == 0) {
                            const bool aUp = rd->a[1] >= rd->b[1];
                            std::memcpy(r.link[k].rowA, aUp ? rd->a : rd->b, 12);
                            std::memcpy(r.link[k].rowB, aUp ? rd->b : rd->a, 12);
                            r.link[k].rowR = rr;
                        }
                }
            }

            if (const int fitMode = TipFitMode(); fitMode > 0) TipFitRows(r, a, fitMode, r.fitState == 2 && r.fitLand ? r.fitLand.get() : nullptr);
            r.fitLand.reset();
            const float tipExt = std::clamp(Num(t.hsTipExtU, 0.f), 0.f, 60.f);
            r.link[kLinks - 1].rowA[1] += tipExt;

            const Xf A = WorldXf(r.par[1].get());
            Xf W[kLinks];
            for (int k = 0; k < kLinks; ++k) W[k] = WorldXf(r.gen[k + 1].get());
            if (!GoodRot(A.R) || !Finite(A.t, 3)) { SayOnce(r, "the anchor node's pose is not a number"); return false; }
            for (int k = 0; k < kLinks; ++k)
                if (!GoodRot(W[k].R) || !Finite(W[k].t, 3)) { SayOnce(r, fmt::format("'{}' pose is not a number", kGenName[k + 1])); return false; }

            for (int k = 0; k < kLinks; ++k) {
                const auto& lt = r.gen[k + 1]->local.translate;
                r.link[k].lenPrev0 = r.link[k].lenPrevW = std::sqrt(lt.x * lt.x + lt.y * lt.y + lt.z * lt.z);
                float rp[3] = { 0.f, 1.f, 0.f };
                if (k + 1 < kLinks && RelPos(r.gen[k + 1].get(), r.gen[k + 2].get(), rp)) r.link[k].lenNext0 = r.link[k].lenNextW = Len3(rp);
                else r.link[k].lenNext0 = r.link[k].lenNextW = 0.f;
            }
            const float massKg = (std::max)(2.f, Num(t.hsLinkKg, 2.f));
            const float inMult = (std::max)(0.01f, Num(t.hsInertiaMult, 2.f));
            const int   qual   = r.pcw ? std::clamp(static_cast<int>(Num(t.hsQuality, 4.f) + 0.5f), 2, 4) : -1;
            const std::uint32_t linkWord = r.player ? a_playerWord : 0u;
            E::BodyDesc d[kLinks];
            for (int k = 0; k < kLinks; ++k) {
                const float s = W[k].s;
                float ea[3], eb[3];
                for (int c = 0; c < 3; ++c) { ea[c] = r.link[k].rowA[c] * s * kS2H; eb[c] = r.link[k].rowB[c] * s * kS2H; }
                float q[4];
                E::QuatFromRot(W[k].R, q);
                ToW(r, W[k].t, d[k].posM);
                std::memcpy(d[k].quat, q, sizeof(q));
                d[k].customEnds = true;
                std::memcpy(d[k].endA, ea, sizeof(ea));
                std::memcpy(d[k].endB, eb, sizeof(eb));
                d[k].radiusM   = r.link[k].rowR * s * kS2H;
                d[k].customCom = true;
                for (int c = 0; c < 3; ++c) d[k].comM[c] = r.link[k].comM[c] = 0.5f * (ea[c] + eb[c]);
                const float L = (std::max)(Len3(std::array<float, 3>{ ea[0] - eb[0], ea[1] - eb[1], ea[2] - eb[2] }.data()), 0.005f);
                d[k].massKg             = massKg;
                d[k].inertiaIsoKgM2     = (std::max)(massKg * L * L / 12.f, 1e-5f);
                d[k].inertiaMult        = inMult;
                d[k].linearDamping      = 0.f;
                d[k].angularDamping     = 0.f;
                d[k].gravityFactor      = 1.f;
                d[k].friction           = r.player ? HsFriction() : 0.3f;
                d[k].restitution        = 0.f;
                d[k].maxLinearVelocity  = kMaxLinMs;
                d[k].maxAngularVelocity = kMaxAngRs;
                d[k].filterInfo         = r.player ? linkWord : NpcWord(r.slot, k + 1);
                d[k].keyframed          = false;
                r.link[k].massKg        = massKg;
            }
            E::BodyDesc da;
            {
                float q[4];
                E::QuatFromRot(A.R, q);
                ToW(r, A.t, da.posM);
                std::memcpy(da.quat, q, sizeof(q));
                da.lengthM    = 0.05f * kS2H;
                da.radiusM    = 0.5f * kS2H;
                da.massKg     = 1.f;
                da.keyframed  = true;
                da.filterInfo = AnchorWord(r.slot);
            }

            Publish(r, true);
            g_everBuilt.store(true, std::memory_order_relaxed);
            if (r.player) {
                g_playerWord.store(linkWord, std::memory_order_relaxed);
                g_playerGrp.store(HandBox::PlayerGroupLive(), std::memory_order_relaxed);
            }
            int madeB = 0, madeJ = 0;
            r.anchor = MakeBody(r, da, -1);
            madeB += r.anchor ? 1 : 0;
            for (int k = 0; r.anchor && k < kLinks; ++k) {
                r.link[k].bhk = MakeBody(r, d[k], qual);
                if (!r.link[k].bhk) break;
                ++madeB;
            }

            const float tw0 = Num(t.hsTwistSoft, 5.f) * kDeg;
            for (int k = 0; madeB == 1 + kLinks && k < kLinks; ++k) {
                const Xf& P  = k == 0 ? A : W[k - 1];
                void*     pb = k == 0 ? r.anchor : r.link[k - 1].bhk;
                E::JointDesc j;
                const float dp[3] = { (W[k].t[0] - P.t[0]) * kS2H, (W[k].t[1] - P.t[1]) * kS2H, (W[k].t[2] - P.t[2]) * kS2H };
                E::MulVecT(P.R, dp, j.pivotB);
                j.pivotA[0] = j.pivotA[1] = j.pivotA[2] = 0.f;
                float rel[9];
                E::MulRotT(P.R, W[k].R, rel);
                const float y[3] = { 0.f, 1.f, 0.f }, x[3] = { 1.f, 0.f, 0.f };
                std::memcpy(j.twistA, y, sizeof(y));
                std::memcpy(j.planeA, x, sizeof(x));
                E::MulVec(rel, y, j.twistB);
                E::MulVec(rel, x, j.planeB);
                j.twistLo  = -tw0;
                j.twistHi  = tw0;
                j.cone     = std::clamp((k == 0 ? Num(t.hsBaseCone, 30.f) : Num(t.hsSegConeSoft, 30.f)), 1.f, 175.f) * kDeg;
                j.tau      = std::clamp(Num(t.hsTauSoft, 0.6f), 0.05f, 1.f);
                j.friction = 0.f;
                void* w = E::MakeRagdollJoint(E::HkOf(r.link[k].bhk), E::HkOf(pb), j, GroupOf(r.slot, k + 1), nullptr);
                if (!w) break;
                auto* rd = RagdollData(w);
                if (k == 0 && rd) {
                    rd->atoms.planesLimit.minAngle = -1.5f;
                    rd->atoms.planesLimit.maxAngle = 1.5f;
                    rd->atoms.planesLimit.enabled  = true;
                }
                if (!AddJoint(r, w, r.link[k].bhk, pb)) break;
                r.link[k].joint = w;
                ++madeJ;

                r.link[k].rd = nullptr;
                if (rd) {
                    const auto& TA = rd->atoms.transforms.transformA;
                    const auto& TB = rd->atoms.transforms.transformB;
                    float a0[3], a1[3], at[3], b0[3], b1[3], bt[3];
                    Col(TA.rotation.col0, a0); Col(TA.rotation.col1, a1); Col(TA.translation, at);
                    Col(TB.rotation.col0, b0); Col(TB.rotation.col1, b1); Col(TB.translation, bt);
                    float dev = 0.f;
                    for (int c = 0; c < 3; ++c)
                        dev = (std::max)({ dev, std::fabs(a0[c] - y[c]), std::fabs(a1[c] - x[c]), std::fabs(at[c]), std::fabs(b0[c] - j.twistB[c]),
                                           std::fabs(b1[c] - j.planeB[c]), std::fabs(bt[c] - j.pivotB[c]) });
                    if (std::isfinite(dev) && dev < 1e-3f) { r.link[k].rd = rd; ++r.liveOk; }
                }
            }

            if (madeB == 1 + kLinks && madeJ == kLinks && r.scr && r.scrPar && !scrRows.empty()) {
                const Xf SP = WorldXf(r.scrPar.get()), SW = WorldXf(r.scr.get());
                if (GoodRot(SP.R) && GoodRot(SW.R) && Finite(SP.t, 3) && Finite(SW.t, 3)) {
                    E::BodyDesc sa = da;
                    {
                        float q[4];
                        E::QuatFromRot(SP.R, q);
                        ToW(r, SP.t, sa.posM);
                        std::memcpy(sa.quat, q, sizeof(q));
                    }
                    r.scrAnchor = MakeBody(r, sa, -1);
                    static thread_local float exA[4][3], exB[4][3], exR[4];
                    E::BodyDesc sd;
                    float q[4];
                    E::QuatFromRot(SW.R, q);
                    ToW(r, SW.t, sd.posM);
                    std::memcpy(sd.quat, q, sizeof(q));
                    const float s = SW.s;
                    const int   n = (std::min)(static_cast<int>(scrRows.size()), 5);
                    r.tsScrN = n;
                    for (int i = 0; i < n; ++i) {
                        for (int c = 0; c < 3; ++c) { r.tsScrA[i][c] = scrRows[i][c]; r.tsScrB[i][c] = scrRows[i][3 + c]; }
                        r.tsScrR[i] = scrRows[i][6];
                    }
                    float com[3] = { 0.f, 0.f, 0.f };
                    for (int i = 0; i < n; ++i) {
                        float ea[3], eb[3];
                        for (int c = 0; c < 3; ++c) { ea[c] = scrRows[i][c] * s * kS2H; eb[c] = scrRows[i][3 + c] * s * kS2H; com[c] += 0.5f * (ea[c] + eb[c]) / n; }
                        if (i == 0) {
                            std::memcpy(sd.endA, ea, sizeof(ea));
                            std::memcpy(sd.endB, eb, sizeof(eb));
                            sd.radiusM = scrRows[i][6] * s * kS2H;
                        } else {
                            std::memcpy(exA[i - 1], ea, sizeof(ea));
                            std::memcpy(exB[i - 1], eb, sizeof(eb));
                            exR[i - 1] = scrRows[i][6] * s * kS2H;
                        }
                    }
                    sd.customEnds = true;
                    sd.nExtra     = n - 1;
                    sd.extraA     = n > 1 ? exA : nullptr;
                    sd.extraB     = n > 1 ? exB : nullptr;
                    sd.extraR     = n > 1 ? exR : nullptr;
                    sd.customCom  = true;
                    std::memcpy(sd.comM, com, sizeof(com));
                    const float sm = (std::max)(2.f, Num(t.hsScrotKg, 2.f));
                    const float L  = 2.f * s * kS2H;
                    sd.massKg             = sm;
                    sd.inertiaIsoKgM2     = (std::max)(sm * L * L / 12.f, 1e-5f);
                    sd.inertiaMult        = inMult;
                    sd.gravityFactor      = 1.f;
                    sd.friction           = 0.3f;
                    sd.restitution        = 0.f;
                    sd.maxLinearVelocity  = kMaxLinMs;
                    sd.maxAngularVelocity = kMaxAngRs;
                    sd.filterInfo         = r.player ? linkWord : NpcWord(r.slot, kBodyScrot);
                    r.scrBody = r.scrAnchor ? MakeBody(r, sd, qual) : nullptr;
                    if (r.scrBody) {
                        E::JointDesc j;
                        const float dp[3] = { (SW.t[0] - SP.t[0]) * kS2H, (SW.t[1] - SP.t[1]) * kS2H, (SW.t[2] - SP.t[2]) * kS2H };
                        E::MulVecT(SP.R, dp, j.pivotB);
                        float rel[9];
                        E::MulRotT(SP.R, SW.R, rel);
                        const float y[3] = { 0.f, 1.f, 0.f }, x[3] = { 1.f, 0.f, 0.f };
                        std::memcpy(j.twistA, y, sizeof(y));
                        std::memcpy(j.planeA, x, sizeof(x));
                        E::MulVec(rel, y, j.twistB);
                        E::MulVec(rel, x, j.planeB);
                        const float stw = std::clamp(Num(t.hsScrotTwist, 10.f), 0.f, 90.f) * kDeg;
                        j.twistLo = -stw;
                        j.twistHi = stw;
                        j.cone    = std::clamp(Num(t.hsScrotCone, 30.f), 1.f, 175.f) * kDeg;
                        j.tau     = 0.6f;
                        void* w = E::MakeRagdollJoint(E::HkOf(r.scrBody), E::HkOf(r.scrAnchor), j, GroupOf(r.slot, kBodyScrot), nullptr);
                        if (w && AddJoint(r, w, r.scrBody, r.scrAnchor)) {
                            r.scrJoint = w;
                            r.scrRd    = RagdollData(w);
                        }
                    }
                }
            }
            const bool whole = madeB == 1 + kLinks && madeJ == kLinks;
            r.built = true;
            g_live.fetch_add(1, std::memory_order_relaxed);
            if (!whole) {
                const std::string why = fmt::format("NOT WHOLE ({} of {} bodies, {} of {} joints) - torn down before any step", madeB, 1 + kLinks, madeJ, kLinks);
                SayOnce(r, why);
                return false;
            }
            for (int k = 0; k < kLinks; ++k) { std::memcpy(r.link[k].animR, std::array<float, 9>{ 1, 0, 0, 0, 1, 0, 0, 0, 1 }.data(), 36); r.link[k].wrote = false; }
            for (int k = 0; k < kLinks; ++k) E::RotFromNi(r.gen[k + 1]->local.rotate, r.link[k].animR);
            if (r.scr) E::RotFromNi(r.scr->local.rotate, r.scrAnimR);
            r.lastAncOk = false;
            r.lastLogMs = NowMs();
            r.notBuilt.clear();
            if (LogOn())
                logger::info("HSHL BUILD {:08X} '{}' ({}, {}): anchor + {} links ({:.1f} kg each, friction {}, his capsules r {:.2f} u{}) + {} joints ({} proven for the live window) {}| "
                             "word 0x{:08X} | his group 0x{:04X}, limbs 0x{:X} | the bones Gen01..06 written ROTATION ONLY | built in {:.0f} us on the main thread{}",
                             r.id, r.name, r.player ? "the player" : (r.futa ? "a futa" : "a male NPC"),
                             r.pcw ? fmt::format("his PCW gen {}", r.wgen) : std::string("the game world"), kLinks, massKg, FricText(r.player), r.link[0].rowR,
                             tipExt > 0.f ? fmt::format(", tip +{:.1f} u", tipExt) : std::string(), madeJ, r.liveOk,
                             r.scrJoint ? "+ the scrotum (1 body, 1 joint) " : "", r.player ? linkWord : NpcWord(r.slot, 1), r.owner, r.limbs, UsSince(tBuild),
                             r.fitState == 2 ? " (his sizing came from the fit worker)" : (TipFitMode() > 0 ? " (his sizing inline, in it)" : ""));
            return true;
        }

        std::uint32_t PlayerLinkWord() {
            std::uint32_t w = HandBox::WandWordLive();
            if (!w) {
                std::uint32_t grp = HandBox::PlayerGroupLive();
                if (!grp) return 0;
                if (AgeGuard::g_around.load(std::memory_order_relaxed)) grp = ObjectHold::HandBoxPrivGroupId();
                w = kLayerHiggs | ((ObjectHold::PlayerWandPart() & 0x1Fu) << 8) | (grp << 16);
            }
            return w & ~0x4000u;
        }

        bool RodDrawnShapeOn() { return Num(T().hsRodDrawnShape, 1.f) >= 0.5f; }

        bool PointIn(const RE::NiAVObject* a_anc, const RE::NiAVObject* a_n, const float a_x[3], float o[3], const Rig* a_drawn = nullptr) {
            float p[3] = { a_x[0], a_x[1], a_x[2] };
            const RE::NiAVObject* n = a_n;
            for (int guard = 0; n && n != a_anc && guard < 16; ++guard, n = n->parent) {
                float R[9], q[3];
                E::RotFromNi(n->local.rotate, R);
                if (a_drawn)
                    for (int j = 2; j <= kLinks; ++j)
                        if (n == a_drawn->gen[j].get()) { std::memcpy(R, a_drawn->rigidLoc[j - 1], sizeof(R)); break; }
                const float s = n->local.scale;
                const float ps[3] = { p[0] * s, p[1] * s, p[2] * s };
                E::MulVec(R, ps, q);
                p[0] = q[0] + n->local.translate.x; p[1] = q[1] + n->local.translate.y; p[2] = q[2] + n->local.translate.z;
            }
            if (n != a_anc) return false;
            std::memcpy(o, p, sizeof(p));
            return Finite(o, 3);
        }
        float Dist3(const float a[3], const float b[3]) { const float d[3] = { a[0] - b[0], a[1] - b[1], a[2] - b[2] }; return Len3(d); }

        bool RodGeom(const Rig& r, float a_a[kLinks][3], float a_b[kLinks][3], float a_r[kLinks], bool a_drawn = false) {
            const RE::NiAVObject* g1 = r.gen[1].get();
            if (!g1) return false;
            bool drawn = a_drawn && r.rigidOn;
            for (int k = 1; drawn && k < kLinks; ++k) drawn = GoodRot(r.rigidLoc[k]);
            const Rig* dr = drawn ? &r : nullptr;
            const float s1 = g1->world.scale * kS2H;
            float A0[kLinks][3], B0[kLinks][3], mid[kLinks][3];
            for (int k = 0; k < kLinks; ++k) {
                const RE::NiAVObject* n = r.gen[k + 1].get();
                if (!n || !PointIn(g1, n, r.link[k].rowA, A0[k], dr) || !PointIn(g1, n, r.link[k].rowB, B0[k], dr)) return false;
                for (int c = 0; c < 3; ++c) {
                    A0[k][c] *= s1;
                    B0[k][c] *= s1;
                    mid[k][c] = 0.5f * (A0[k][c] + B0[k][c]);
                }
                a_r[k] = r.link[k].rowR * n->world.scale * kS2H;
            }
            for (int k = 0; k < kLinks; ++k) {
                const bool extA = k + 1 < kLinks && Dist3(mid[k + 1], B0[k]) > Dist3(A0[k], B0[k]);
                const bool extB = k > 0 && Dist3(mid[k - 1], A0[k]) > Dist3(B0[k], A0[k]);
                std::memcpy(a_a[k], extA ? mid[k + 1] : A0[k], 12);
                std::memcpy(a_b[k], extB ? mid[k - 1] : B0[k], 12);
                if (!Finite(a_a[k], 3) || !Finite(a_b[k], 3) || !std::isfinite(a_r[k]) || !(a_r[k] > 0.f)) return false;
            }
            return true;
        }

        bool RigidFitOf(const float cA[kLinks][3], const float cB[kLinks][3], const float dA[kLinks][3], const float dB[kLinks][3], float o_ang[kLinks], float* o_tipM) {
            for (int k = 0; k < kLinks; ++k) {
                const float u[3] = { cA[k][0] - cB[k][0], cA[k][1] - cB[k][1], cA[k][2] - cB[k][2] }, v[3] = { dA[k][0] - dB[k][0], dA[k][1] - dB[k][1], dA[k][2] - dB[k][2] };
                const float lu = Len3(u), lv = Len3(v);
                if (!(lu > 1e-7f) || !(lv > 1e-7f)) return false;
                o_ang[k] = std::acos(std::clamp(Dot3(u, v) / (lu * lv), -1.f, 1.f)) / kDeg;
            }
            *o_tipM = Dist3(cA[kLinks - 1], dA[kLinks - 1]);
            return Finite(o_ang, kLinks) && std::isfinite(*o_tipM);
        }

        void RigidFitMeasure(Rig& r, const float a_Pr[3]) {
            float dA[kLinks][3], dB[kLinks][3], dR[kLinks], ang[kLinks], tipM = 0.f;
            if (!RodGeom(r, dA, dB, dR, false) || !RigidFitOf(r.rodA, r.rodB, dA, dB, ang, &tipM)) return;
            for (int k = 1; k < kLinks; ++k) {
                r.rfAngNow[k] = ang[k];
                r.rfAngMax[k] = (std::max)(r.rfAngMax[k], ang[k]);
            }
            r.rfTipNow = tipM * kH2S;
            r.rfTipMax = (std::max)(r.rfTipMax, r.rfTipNow);
            if (r.gen[1]) {
                const Xf G1 = WorldXf(r.gen[1].get());
                float    p[3];
                ToW(r, G1.t, p);
                const float pv = Dist3(p, a_Pr) * kH2S;
                if (std::isfinite(pv)) {
                    r.rfPivNow = pv;
                    r.rfPivMax = (std::max)(r.rfPivMax, pv);
                }
            }
            ++r.rfFrames;
        }

        float SegSegDist2(const float p1[3], const float q1[3], const float p2[3], const float q2[3]) {
            float d1[3], d2[3], rr[3];
            for (int c = 0; c < 3; ++c) { d1[c] = q1[c] - p1[c]; d2[c] = q2[c] - p2[c]; rr[c] = p1[c] - p2[c]; }
            const float a = Dot3(d1, d1), e = Dot3(d2, d2), f = Dot3(d2, rr);
            float s = 0.f, t = 0.f;
            if (a <= 1e-12f && e <= 1e-12f) { s = t = 0.f; }
            else if (a <= 1e-12f) { t = std::clamp(f / e, 0.f, 1.f); }
            else {
                const float c = Dot3(d1, rr);
                if (e <= 1e-12f) s = std::clamp(-c / a, 0.f, 1.f);
                else {
                    const float b = Dot3(d1, d2), dn = a * e - b * b;
                    s = dn > 1e-12f ? std::clamp((b * f - c * e) / dn, 0.f, 1.f) : 0.f;
                    t = (b * s + f) / e;
                    if (t < 0.f) { t = 0.f; s = std::clamp(-c / a, 0.f, 1.f); }
                    else if (t > 1.f) { t = 1.f; s = std::clamp((b - c) / a, 0.f, 1.f); }
                }
            }
            float dd[3];
            for (int c = 0; c < 3; ++c) dd[c] = (p1[c] + d1[c] * s) - (p2[c] + d2[c] * t);
            return Dot3(dd, dd);
        }
        int BoxSegs(const Rig& r, float a_c[8][3], float a_t[8][3]) {
            int n = 0;
            for (int h = 0; h < 2; ++h)
                for (int b = 0; b < 4; ++b) {
                    float cu[3], tu[3];
                    if (!HandBox::BoxCenterWorldU(h, b, cu) || !HandBox::TipWorldU(h, b, tu)) continue;
                    ToW(r, cu, a_c[n]);
                    ToW(r, tu, a_t[n]);
                    ++n;
                }
            return n;
        }

        std::string RigidWhy(const Rig& r, bool a_on) {
            const int lvl = !RigidByLevel() ? -1 : r.player ? NpcFinger::PlayerGenLevel() : NpcFinger::GenLevelOf(r.id);
            if (lvl < 0)
                return a_on ? fmt::format("s {:.2f} >= hsRigidAtS {:.2f}", r.sNow, RigidAtS())
                            : fmt::format("s {:.2f} (hsRigidAtS {:.2f}, hsHardRigid {})", r.sNow, RigidAtS(), HardRigidOn() ? 1 : 0);
            if (RigidRule::Pick(true, r.player, lvl) == RigidRule::Rule::kDrawnTwo) {
                const float       off = RigidOffS();
                const std::string pts = off < RigidAtS() ? fmt::format("ON at hsRigidAtS {:.2f}, OFF at hsRigidOffS {:.2f} and below", RigidAtS(), off)
                                                         : fmt::format("one point: hsRigidOffS {:.2f} is not below hsRigidAtS {:.2f}", off, RigidAtS());
                return fmt::format("s {:.2f}, stroke level 0 (no raise of PPB's own now) - his drawn shaft decides ({}; hsHardRigid {})", r.sNow, pts, HardRigidOn() ? 1 : 0);
            }
            if (a_on && !r.player && lvl >= 1 && lvl < RigidOnLvl() && r.rigidMem.held)
                return fmt::format("stroke level {}, another mod holds him erect (s {:.2f}) - the one body at PPB's levels 1..{} too (B124 r2: the chain only when his drawn shaft is down, "
                                   "s <= {:.2f}; hsHardRigid {})", lvl, r.sNow, RigidOnLvl() - 1, RigidOffS(), HardRigidOn() ? 1 : 0);
            return fmt::format("stroke level {} (ON at {}+, OFF at {}-; s {:.2f}, hsHardRigid {})", lvl, RigidOnLvl(), RigidOffLvl(), r.sNow, HardRigidOn() ? 1 : 0);
        }

        int RealTouchFirst(Rig& r, const float a_RB[kLinks][9], const float a_PB[kLinks][3]) {
            float bc[8][3], bt[8][3];
            const int nb = BoxSegs(r, bc, bt);
            if (nb <= 0) return kLinks;
            const float rBox = (std::max)(0.f, ObjectHold::HandBoxIdxHalfT());
            int first = kLinks;
            for (int k = 0; k < kLinks; ++k) {
                const Link& l = r.link[k];
                const float s  = r.gen[k + 1] ? r.gen[k + 1]->world.scale : 1.f;
                const float fp = l.lenPrev0 > 0.05f ? std::clamp(l.lenPrevW / l.lenPrev0, 0.3f, 3.f) : 1.f;
                const float fn = (k + 1 < kLinks && l.lenNext0 > 0.05f) ? std::clamp(l.lenNextW / l.lenNext0, 0.3f, 3.f) : 1.f;
                float la[3], lb[3], xa[3], xb[3];
                const float ea[3] = { l.rowA[0] * s * kS2H, (l.rowA[1] >= 0.f ? l.rowA[1] * fn : l.rowA[1] * fp) * s * kS2H, l.rowA[2] * s * kS2H };
                const float eb[3] = { l.rowB[0] * s * kS2H, (l.rowB[1] >= 0.f ? l.rowB[1] * fn : l.rowB[1] * fp) * s * kS2H, l.rowB[2] * s * kS2H };
                E::MulVec(a_RB[k], ea, xa);
                E::MulVec(a_RB[k], eb, xb);
                for (int c = 0; c < 3; ++c) { la[c] = a_PB[k][c] + xa[c]; lb[c] = a_PB[k][c] + xb[c]; }
                const float reach = r.link[k].rowR * s * kS2H + rBox;
                for (int i = 0; i < nb; ++i)
                    if (SegSegDist2(la, lb, bc[i], bt[i]) <= reach * reach) {
                        ++r.realTouch[k];
                        if (first == kLinks) first = k;
                        break;
                    }
            }
            return first;
        }
        bool RealTouchRod(const Rig& r, const float a_R[9], const float a_P[3]) {
            float bc[8][3], bt[8][3];
            const int nb = BoxSegs(r, bc, bt);
            const float rBox = (std::max)(0.f, ObjectHold::HandBoxIdxHalfT());
            for (int k = 0; k < kLinks && nb > 0; ++k) {
                float xa[3], xb[3], la[3], lb[3];
                E::MulVec(a_R, r.rodA[k], xa);
                E::MulVec(a_R, r.rodB[k], xb);
                for (int c = 0; c < 3; ++c) { la[c] = a_P[c] + xa[c]; lb[c] = a_P[c] + xb[c]; }
                const float reach = r.rodR[k] + rBox;
                for (int i = 0; i < nb; ++i)
                    if (SegSegDist2(la, lb, bc[i], bt[i]) <= reach * reach) return true;
            }
            return false;
        }

        void SegSegClosest(const float p1[3], const float q1[3], const float p2[3], const float q2[3], float c1[3], float c2[3]) {
            float d1[3], d2[3], rr[3];
            for (int c = 0; c < 3; ++c) { d1[c] = q1[c] - p1[c]; d2[c] = q2[c] - p2[c]; rr[c] = p1[c] - p2[c]; }
            const float a = Dot3(d1, d1), e = Dot3(d2, d2), f = Dot3(d2, rr);
            float s = 0.f, t = 0.f;
            if (a <= 1e-12f && e <= 1e-12f) { s = t = 0.f; }
            else if (a <= 1e-12f) { t = std::clamp(f / e, 0.f, 1.f); }
            else {
                const float c = Dot3(d1, rr);
                if (e <= 1e-12f) s = std::clamp(-c / a, 0.f, 1.f);
                else {
                    const float b = Dot3(d1, d2), dn = a * e - b * b;
                    s = dn > 1e-12f ? std::clamp((b * f - c * e) / dn, 0.f, 1.f) : 0.f;
                    t = (b * s + f) / e;
                    if (t < 0.f) { t = 0.f; s = std::clamp(-c / a, 0.f, 1.f); }
                    else if (t > 1.f) { t = 1.f; s = std::clamp((b - c) / a, 0.f, 1.f); }
                }
            }
            for (int c = 0; c < 3; ++c) { c1[c] = p1[c] + d1[c] * s; c2[c] = p2[c] + d2[c] * t; }
        }

        bool ShaftCaps(const Rig& r, bool a_rod, const float a_Rr[9], const float a_Pr[3], const float a_RB[kLinks][9], const float a_PB[kLinks][3], float o_A[kLinks][3],
                       float o_B[kLinks][3], float o_R[kLinks]) {
            for (int k = 0; k < kLinks; ++k) {
                float xa[3], xb[3];
                if (a_rod) {
                    E::MulVec(a_Rr, r.rodA[k], xa);
                    E::MulVec(a_Rr, r.rodB[k], xb);
                    for (int c = 0; c < 3; ++c) { o_A[k][c] = a_Pr[c] + xa[c]; o_B[k][c] = a_Pr[c] + xb[c]; }
                    o_R[k] = r.rodR[k];
                } else {
                    const Link& l = r.link[k];
                    const float s  = r.gen[k + 1] ? r.gen[k + 1]->world.scale : 1.f;
                    const float fp = l.lenPrev0 > 0.05f ? std::clamp(l.lenPrevW / l.lenPrev0, 0.3f, 3.f) : 1.f;
                    const float fn = (k + 1 < kLinks && l.lenNext0 > 0.05f) ? std::clamp(l.lenNextW / l.lenNext0, 0.3f, 3.f) : 1.f;
                    const float ea[3] = { l.rowA[0] * s * kS2H, (l.rowA[1] >= 0.f ? l.rowA[1] * fn : l.rowA[1] * fp) * s * kS2H, l.rowA[2] * s * kS2H };
                    const float eb[3] = { l.rowB[0] * s * kS2H, (l.rowB[1] >= 0.f ? l.rowB[1] * fn : l.rowB[1] * fp) * s * kS2H, l.rowB[2] * s * kS2H };
                    E::MulVec(a_RB[k], ea, xa);
                    E::MulVec(a_RB[k], eb, xb);
                    for (int c = 0; c < 3; ++c) { o_A[k][c] = a_PB[k][c] + xa[c]; o_B[k][c] = a_PB[k][c] + xb[c]; }
                    o_R[k] = l.rowR * s * kS2H;
                }
                if (!Finite(o_A[k], 3) || !Finite(o_B[k], 3) || !(o_R[k] > 0.f)) return false;
            }
            return true;
        }

        RE::NiAVObject* HandRoot3D() { auto* pc = RE::PlayerCharacter::GetSingleton(); return pc ? pc->Get3D(false) : nullptr; }
        float CurlOf(const Rig& r, int a_hand, float o_f[3]) {
            static const RE::BSFixedString kN[2][7] = {
                { RE::BSFixedString("NPC R Hand [RHnd]"), RE::BSFixedString("NPC R Finger20 [RF20]"), RE::BSFixedString("NPC R Finger21 [RF21]"), RE::BSFixedString("NPC R Finger30 [RF30]"),
                  RE::BSFixedString("NPC R Finger31 [RF31]"), RE::BSFixedString("NPC R Finger40 [RF40]"), RE::BSFixedString("NPC R Finger41 [RF41]") },
                { RE::BSFixedString("NPC L Hand [LHnd]"), RE::BSFixedString("NPC L Finger20 [LF20]"), RE::BSFixedString("NPC L Finger21 [LF21]"), RE::BSFixedString("NPC L Finger30 [LF30]"),
                  RE::BSFixedString("NPC L Finger31 [LF31]"), RE::BSFixedString("NPC L Finger40 [LF40]"), RE::BSFixedString("NPC L Finger41 [LF41]") } };
            o_f[0] = o_f[1] = o_f[2] = -1.f;
            RE::NiAVObject* root = r.player ? r.rootHold.get() : HandRoot3D();
            if (!root || a_hand < 0 || a_hand > 1) return -1.f;
            float p[7][3];
            for (int i = 0; i < 7; ++i) {
                const RE::NiAVObject* n = root->GetObjectByName(kN[a_hand][i]);
                if (!n) return -1.f;
                p[i][0] = n->world.translate.x; p[i][1] = n->world.translate.y; p[i][2] = n->world.translate.z;
            }
            float sum = 0.f;
            for (int f = 0; f < 3; ++f) {
                const float* k0 = p[1 + 2 * f];
                const float* k1 = p[2 + 2 * f];
                const float m[3] = { k0[0] - p[0][0], k0[1] - p[0][1], k0[2] - p[0][2] }, q[3] = { k1[0] - k0[0], k1[1] - k0[1], k1[2] - k0[2] };
                const float lm = Len3(m), lq = Len3(q);
                if (!(lm > 1e-4f) || !(lq > 1e-4f)) return -1.f;
                o_f[f] = std::acos(std::clamp(Dot3(m, q) / (lm * lq), -1.f, 1.f)) / kDeg;
                sum += o_f[f];
            }
            return sum / 3.f;
        }
        struct HandMeas {
            float dF{ 1e9f }, dT{ 1e9f };
            bool  opposite{ false };
            int   cap{ -1 }, box{ -1 };
            float H[3]{}, X[3]{};
            bool  grip{ false };
            float curl{ -1.f }, curlF[3]{ -1.f, -1.f, -1.f }, vrik[3]{ -1.f, -1.f, -1.f };
        };

        void MeasureHand(const Rig& r, int a_hand, const float a_A[kLinks][3], const float a_B[kLinks][3], const float a_R[kLinks], float a_exitU, HandMeas& o) {
            o = HandMeas{};
            const float rBox = (std::max)(0.f, ObjectHold::HandBoxIdxHalfT());
            float fA[3][3], fB[3][3];
            int   nf = 0, fid[3]{};
            for (int b = 0; b < 3; ++b) {
                float cu[3], tu[3];
                if (!HandBox::BoxCenterWorldU(a_hand, b, cu) || !HandBox::TipWorldU(a_hand, b, tu)) continue;
                ToW(r, cu, fA[nf]);
                ToW(r, tu, fB[nf]);
                fid[nf++] = b;
            }
            float tA[3], tB[3];
            bool  th = false;
            {
                float au[3], bu[3];
                if (HandBox::ThumbSegmentWorldU(a_hand, au, bu)) { ToW(r, au, tA); ToW(r, bu, tB); th = true; }
            }
            if (nf == 0 && !th) return;
            float best = 1e30f;
            for (int k = 0; k < kLinks; ++k) {
                float dF = 1e30f, dT = 1e30f, cF1[3]{}, cF2[3]{}, cT1[3]{}, cT2[3]{};
                int   bx = -1;
                for (int i = 0; i < nf; ++i) {
                    float c1[3], c2[3];
                    SegSegClosest(a_A[k], a_B[k], fA[i], fB[i], c1, c2);
                    const float d = Dist3(c1, c2) - a_R[k] - rBox;
                    if (d < dF) { dF = d; bx = fid[i]; std::memcpy(cF1, c1, 12); std::memcpy(cF2, c2, 12); }
                }
                if (th) {
                    SegSegClosest(a_A[k], a_B[k], tA, tB, cT1, cT2);
                    dT = Dist3(cT1, cT2) - a_R[k];
                }
                const float worst = (std::max)(nf ? dF : 1e30f, th ? dT : 1e30f);
                const float key   = (nf && th) ? worst : (std::min)(dF, dT);
                if (!(key < best)) continue;
                best  = key;
                o.cap = k;
                o.box = bx;
                o.dF  = nf ? dF * kH2S : 1e9f;
                o.dT  = th ? dT * kH2S : 1e9f;
                o.opposite = false;
                o.grip = false;
                if (nf && th) {
                    float ax[3] = { a_B[k][0] - a_A[k][0], a_B[k][1] - a_A[k][1], a_B[k][2] - a_A[k][2] };
                    const float la = Len3(ax);
                    if (la > 1e-6f) {
                        for (float& c : ax) c /= la;
                        float oF[3], oT[3];
                        for (int c = 0; c < 3; ++c) { oF[c] = cF2[c] - cF1[c]; oT[c] = cT2[c] - cT1[c]; }
                        const float pF = Dot3(oF, ax), pT = Dot3(oT, ax);
                        for (int c = 0; c < 3; ++c) { oF[c] -= pF * ax[c]; oT[c] -= pT * ax[c]; }
                        o.opposite = Len3(oF) > 1e-5f && Len3(oT) > 1e-5f && Dot3(oF, oT) < 0.f;
                        for (int c = 0; c < 3; ++c) o.H[c] = 0.5f * (cF2[c] + cT2[c]);
                        float u[3];
                        for (int c = 0; c < 3; ++c) u[c] = o.H[c] - a_A[k][c];
                        const float tt = std::clamp(Dot3(u, ax) / la, 0.f, 1.f);
                        for (int c = 0; c < 3; ++c) o.X[c] = a_A[k][c] + ax[c] * la * tt;
                        o.grip = Finite(o.H, 3) && Finite(o.X, 3);
                    }
                }
            }
            if (o.dF <= a_exitU || o.dT <= a_exitU) {
                o.curl = CurlOf(r, a_hand, o.curlF);
                if (auto* vk = Interop::GetVrik())
                    for (int f = 0; f < 3; ++f) o.vrik[f] = vk->getFingerPos(a_hand == 1, 2 + f);
            }
        }

        struct PalmMeas {
            GrabRule::PalmGeo g;
            float dU{ 1e9f };
            float curl{ -1.f }, curlF[3]{ -1.f, -1.f, -1.f };
            float tipDot{ 2.f };
            bool  ok{ false };
            float P[3]{}, N[3]{};
            float F[3][3]{};
            bool  fOk{ false };
        };
        bool HiggsPalmRig(const Rig& r, int a_hand, float o_P[3], float o_N[3]);
        bool HandFrameRig(const Rig& r, int a_hand, float o_F[3][3]);
        void MeasurePalm(const Rig& r, int a_hand, const float a_A[kLinks][3], const float a_B[kLinks][3], const float a_R[kLinks], float a_reachU, float a_seatU, PalmMeas& o) {
            static const RE::BSFixedString kN[2][4] = {
                { RE::BSFixedString("NPC R Hand [RHnd]"), RE::BSFixedString("NPC R Finger10 [RF10]"), RE::BSFixedString("NPC R Finger20 [RF20]"), RE::BSFixedString("NPC R Finger22 [RF22]") },
                { RE::BSFixedString("NPC L Hand [LHnd]"), RE::BSFixedString("NPC L Finger10 [LF10]"), RE::BSFixedString("NPC L Finger20 [LF20]"), RE::BSFixedString("NPC L Finger22 [LF22]") } };
            o = PalmMeas{};
            RE::NiAVObject* root = r.player ? r.rootHold.get() : HandRoot3D();
            if (!root || a_hand < 0 || a_hand > 1) return;
            float p[4][3];
            bool  tip = false;
            for (int i = 0; i < 4; ++i) {
                const RE::NiAVObject* n = root->GetObjectByName(kN[a_hand][i]);
                if (!n) {
                    if (i < 3) return;
                    continue;
                }
                const float u[3] = { n->world.translate.x, n->world.translate.y, n->world.translate.z };
                ToW(r, u, p[i]);
                tip = i == 3;
            }
            float P[3], N[3];
            if (!GrabRule::PalmFrame(p[0], p[1], p[2], a_hand == 1, P, N)) return;
            o.fOk = HandFrameRig(r, a_hand, o.F);
            if (SeatHiggsOn() && !HiggsPalmRig(r, a_hand, P, N)) return;
            std::memcpy(o.P, P, sizeof(P));
            std::memcpy(o.N, N, sizeof(N));
            o.g = GrabRule::PalmShaft(P, N, a_A, a_B, a_R, kLinks, a_seatU * kS2H);
            if (!o.g.ok) return;
            o.ok = true;
            o.dU = o.g.dP * kH2S;
            if (tip) {
                float d[3] = { p[3][0] - p[2][0], p[3][1] - p[2][1], p[3][2] - p[2][2] };
                const float l = Len3(d);
                if (l > 1e-6f) o.tipDot = Dot3(N, d) / l;
            }
            if (o.dU <= a_reachU) o.curl = CurlOf(r, a_hand, o.curlF);
        }

        bool NpcPullDropped(const Rig& r) { return !r.player && r.grabPalm && !NpcPullOn(); }

        void BaseLine(Rig& r, int h, const float a_P0[3], float io_X[3], float io_H[3]) {
            float Rr[9], Pr[3];
            if (!r.rod || !E::BodyTransform(E::HkOf(r.rod), Rr, Pr) || !GoodRot(Rr)) return;
            float aL[3] = { r.rodA[kLinks - 1][0], r.rodA[kLinks - 1][1], r.rodA[kLinks - 1][2] }, a[3];
            if (!GripLever::Unit(aL, aL)) return;
            E::MulVec(Rr, aL, a);
            if (!GripLever::Finite3(a)) return;
            if (r.blHold != r.grabStartMs) {
                if (!r.gripFOk[h]) return;
                GripLever::ToLocal(r.gripF[h], a, r.blLine);
                r.blHold     = r.grabStartMs;
                r.blShareMin = 1.f;
                r.blLineMax  = 0.f;
                r.blFrames   = 0;
            }
            float lw[3];
            const bool lineOk = r.gripFOk[h] && GripLever::Finite3(r.blLine);
            if (lineOk) GripLever::ToWorld(r.gripF[h], r.blLine, lw);
            const int   cap = r.grabCap[h];
            const float rM  = cap >= 0 && cap < kLinks ? r.rodR[cap] : r.rodR[0];
            const GripLever::Out o = GripLever::Lever(a_P0, a, io_X, io_H, lw, lineOk, rM);
            if (!o.ok || !(o.share < 1.f)) return;
            std::memcpy(io_X, o.X, 3 * sizeof(float));
            std::memcpy(io_H, o.H, 3 * sizeof(float));
            r.blShareMin = (std::min)(r.blShareMin, o.share);
            r.blLineMax  = (std::max)(r.blLineMax, o.lineDeg);
            ++r.blFrames;
        }
        bool GrabErr(Rig& r, const float a_P0[3], float io_e[3]) {
            const int h = r.grabHand;
            if (!r.grabHeld || h < 0 || h > 1 || !r.gripOk[h]) return false;
            if (NpcPullDropped(r)) return false;

            float H[3];
            const bool ramp = !r.player && r.grabPalm && PullRampOn();
            GrabRule::PullRampTarget(r.gripX[h], r.gripH[h], GrabRule::PullRampT(ramp, NowMs(), r.grabStartMs, g_higgsLerpS >= 0.f ? g_higgsLerpS : kHiggsLerpDefS), H);
            float Xd[3] = { r.gripX[h][0], r.gripX[h][1], r.gripX[h][2] };
            r.drvXOk = false;
            if (BaseLineOn() && r.player && r.rod && r.grabRod) BaseLine(r, h, a_P0, Xd, H);
            std::memcpy(r.drvX, Xd, sizeof(Xd));
            r.drvXOk = Finite(Xd, 3);
            std::memcpy(r.grabTgt, H, sizeof(H));
            r.grabTgtOk = Finite(H, 3);
            float v[3], w[3];
            for (int c = 0; c < 3; ++c) { v[c] = Xd[c] - a_P0[c]; w[c] = H[c] - a_P0[c]; }
            const float lv = Len3(v), lw = Len3(w);
            if (!(lv > 1e-4f) || !(lw > 1e-4f)) return false;
            float ax[3];
            Cross3(v, w, ax);
            const float sn = Len3(ax), ang = std::atan2(sn, Dot3(v, w));
            const float vh[3] = { v[0] / lv, v[1] / lv, v[2] / lv };
            const float tw = Dot3(io_e, vh);
            float e[3];
            for (int c = 0; c < 3; ++c) e[c] = (sn > 1e-9f ? ax[c] / sn * ang : 0.f) + tw * vh[c];
            if (!Finite(e, 3)) return false;
            std::memcpy(io_e, e, sizeof(e));
            if (std::isfinite(ang)) r.grabErrMax = (std::max)(r.grabErrMax, ang / kDeg);
            return true;
        }

        void FeedSpin(Rig& r, const float a_P0[3], const float a_WA[3], float a_dt, float o_WT[3]) {
            std::memcpy(o_WT, a_WA, 3 * sizeof(float));
            if (!r.grabTgtOk || !FeedVelFor(r.player)) { r.feedOk = false; return; }
            float d[3], dn[3];
            for (int c = 0; c < 3; ++c) dn[c] = d[c] = r.grabTgt[c] - a_P0[c];

            const bool ghSwap = r.ghKeyPrev != 0 && r.ghKey != r.ghKeyPrev;
            if (r.ghKey != 0)
                for (int c = 0; c < 3; ++c) { dn[c] = r.ghTgt[c] - a_P0[c]; d[c] = r.ghCmp[c] - a_P0[c]; }
            r.ghKeyPrev = r.ghKey;
            if (!Finite(d, 3) || !(Len3(d) > 1e-4f) || !Finite(dn, 3)) { r.feedOk = false; return; }
            if (r.feedHold != r.grabStartMs) { r.feedFrames = 0; r.feedSpinMax = 0.f; }
            const bool prevOk = r.feedOk && r.feedHold == r.grabStartMs && a_dt > 0.f && std::isfinite(a_dt) && Len3(r.feedD) > 1e-4f;
            float om[3] = { 0.f, 0.f, 0.f };
            if (prevOk) {
                float ax[3];
                Cross3(r.feedD, d, ax);
                const float sn = Len3(ax), ang = std::atan2(sn, Dot3(r.feedD, d));
                if (sn > 1e-9f && std::isfinite(ang))
                    for (int c = 0; c < 3; ++c) om[c] = ax[c] / sn * ang / a_dt;
                if (ghSwap) std::memcpy(om, r.ghOm, sizeof(om));
            }
            std::memcpy(r.ghOm, om, sizeof(om));
            std::memcpy(r.feedD, dn, sizeof(dn));
            r.feedOk    = true;
            r.feedFresh = true;
            r.feedHold  = r.grabStartMs;
            if (!prevOk) return;
            const int h = r.grabHand;
            float vh[3];
            for (int c = 0; c < 3; ++c) vh[c] = (r.drvXOk ? r.drvX[c] : (h >= 0 && h < 2 ? r.gripX[h][c] : r.grabTgt[c])) - a_P0[c];
            const float lv = Len3(vh);
            if (!(lv > 1e-4f)) return;
            for (int c = 0; c < 3; ++c) vh[c] /= lv;
            const float wa = Dot3(a_WA, vh), wo = Dot3(om, vh);
            float wt[3];
            for (int c = 0; c < 3; ++c) wt[c] = om[c] - wo * vh[c] + wa * vh[c];
            if (!Finite(wt, 3)) return;
            std::memcpy(o_WT, wt, sizeof(wt));
            const float sp = Len3(om);
            if (std::isfinite(sp)) r.feedSpinMax = (std::max)(r.feedSpinMax, sp);
            ++r.feedFrames;
        }

        std::string FeedTail(const Rig& r) {
            if (!FeedVelFor(r.player)) return fmt::format(" | your palm's motion NOT fed to the spring [hsGrabFeedVel {}]", FeedVelMode());
            return fmt::format(" | your palm's motion fed to the spring: its target line turned up to {:.0f} deg/s this second, fed in {} frame(s) this hold [hsGrabFeedVel {}]",
                               r.feedSpinMax / kDeg, r.feedFrames, FeedVelMode());
        }

        struct AgeRec {
            std::uint32_t         raw{ 0 };
            RE::FormID            id{ 0 };
            const void *          base{ nullptr }, *race{ nullptr }, *root{ nullptr };
            std::uint64_t         epoch{ 0 };
            const RE::NiAVObject* node{ nullptr };
            bool                  keep{ true };
            bool                  adult{ false };
            bool                  fam{ false };
            std::uint8_t          cls{ AgeGuard::kUnknown }, pub{ AgeGuard::kUnknown };
            std::uint32_t         body{ 0 }, grp{ 0 };
        };
        std::vector<AgeRec>        g_age, g_ageFar;
        std::unordered_map<std::uint32_t, std::uint64_t> g_ageNobody;
        AgeGuard::Book             g_ageBook;
        std::vector<std::uint32_t> g_ageHeld;
        std::uint8_t AgeVerdict(RE::Actor* a) { return a && !PpbApi::IsExcludedActor(a) && !PpbApi::IsChildActor(a) ? AgeGuard::kAdult : AgeGuard::kNever; }
        std::uint32_t AgeWordOn(const RE::NiAVObject* a_n) {
            auto* co = a_n ? a_n->collisionObject.get() : nullptr;
            auto* ni = co ? co->AsBhkNiCollisionObject() : nullptr;
            auto* wo = ni ? ni->body.get() : nullptr;
            void* hk = wo ? E::HkOf(wo) : nullptr;
            return hk ? static_cast<RE::hkpRigidBody*>(hk)->collidable.broadPhaseHandle.collisionFilterInfo.filter : 0u;
        }
        const RE::NiAVObject* AgeFirstBody(RE::NiAVObject* a_o, int a_depth) {
            if (!a_o || a_depth > 64) return nullptr;
            const std::uint32_t l = AgeWordOn(a_o) & 0x7Fu;
            if (l == 8u || l == 32u || l == 33u) return a_o;
            if (auto* n = a_o->AsNode())
                for (auto& c : n->GetChildren())
                    if (const auto* r = AgeFirstBody(c.get(), a_depth + 1)) return r;
            return nullptr;
        }
        void AgeAllGroups(RE::NiAVObject* a_o, int a_depth, std::vector<std::uint32_t>& o) {
            if (!a_o || a_depth > 64) return;
            if (const std::uint32_t g = AgeWordOn(a_o) >> 16; g != 0u && std::find(o.begin(), o.end(), g) == o.end()) o.push_back(g);
            if (auto* n = a_o->AsNode())
                for (auto& c : n->GetChildren()) AgeAllGroups(c.get(), a_depth + 1, o);
        }
        void AgePut(AgeRec& r, std::uint32_t a_g, std::uint8_t a_as) {
            if (a_g == 0u || a_as == AgeGuard::kUnknown) { a_g = 0u; a_as = AgeGuard::kUnknown; }
            if (a_g == r.grp && a_as == r.pub) return;
            g_ageBook.Take(a_g, a_as, +1);
            g_ageBook.Take(r.grp, r.pub, -1);
            r.grp = a_g;
            r.pub = a_as;
        }
        void AgeOne(AgeRec& r, RE::Actor* a, bool a_again) {
            auto* const root = a->Get3D(false);
            if (!root) { AgePut(r, 0u, AgeGuard::kUnknown); r.root = nullptr; r.node = nullptr; r.body = 0u; return; }
            r.id = a->GetFormID();
            const std::uint64_t ep    = PpbEpoch::Of(r.id, root, nullptr, "the age guard");
            const void* const   base  = a->GetActorBase(), * const race = a->GetRace();
            const bool          new3D = root != r.root || ep != r.epoch;
            if (new3D) { r.root = root; r.epoch = ep; r.node = nullptr; r.fam = false; }
            if (new3D || !r.fam || base != r.base || race != r.race) {
                bool unknown = false;
                (void)CapsuleDescriptor::NewFamilyOf(a, &unknown);
                r.fam  = !unknown;
                r.base = base;
                r.race = race;
                r.cls  = AgeVerdict(a);
                r.adult = r.cls == AgeGuard::kAdult;
                if (unknown && r.cls == AgeGuard::kAdult) r.cls = AgeGuard::kUnknown;
            }

            if (!r.node && (new3D || a_again || !r.keep)) {
                r.node = AgeFirstBody(root, 0);
                const char* const nm = r.node ? r.node->name.c_str() : nullptr;
                r.keep = !r.node || (r.id != EpochRule::kPlayerId && nm && nm[0] == 'N' && nm[1] == 'P' && nm[2] == 'C' && nm[3] == ' ');
            }
            r.body = AgeWordOn(r.node) >> 16;
            if (!r.keep) r.node = nullptr;
            if (r.pub == AgeGuard::kAdult && r.cls != AgeGuard::kAdult) { g_ageBook.Bump(); g_ageBook.BumpHer(); }
            AgePut(r, r.body, r.cls);
        }
        template <class List>
        void AgeWide(const List& a_list, std::vector<std::uint32_t>& a_want) {
            for (auto& h : a_list) {
                if (a_want.empty()) return;
                auto  ap = h.get();
                auto* a  = ap.get();
                auto* rt = a ? a->Get3D(false) : nullptr;
                const auto* n = rt ? AgeFirstBody(rt, 0) : nullptr;
                const std::uint32_t g = AgeWordOn(n) >> 16;
                const auto it = g ? std::find(a_want.begin(), a_want.end(), g) : a_want.end();
                if (it == a_want.end()) continue;
                a_want.erase(it);
                AgeRec r;
                r.raw = h.native_handle();
                AgeOne(r, a, true);
                g_ageFar.push_back(r);
            }
        }
        void AgeTick() {
            const bool lg = LogOn();
            const auto t0 = lg ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            AgeGuard::g_hisPart.store(ObjectHold::PlayerWandPart() & 0x1Fu, std::memory_order_relaxed);
            AgeGuard::g_headPart.store(ObjectHold::HeadBoxPart() & 0x1Fu, std::memory_order_relaxed);
            auto* pl = RE::ProcessLists::GetSingleton();
            auto* pc = RE::PlayerCharacter::GetSingleton();
            if (!pl || !pc) return;

            static std::vector<std::uint32_t> asked, held;
            asked.clear();
            for (auto& s : AgeGuard::g_ask)
                if (const std::uint32_t v = s.exchange(0u, std::memory_order_relaxed)) {
                    const std::uint32_t g = v & 0xFFFFu;
                    g_ageBook.Asked(g, (v & AgeGuard::kHerAsk) != 0u);
                    if (AgeGuard::g_class[g].load(std::memory_order_relaxed) == AgeGuard::kUnknown && std::find(asked.begin(), asked.end(), g) == asked.end()) asked.push_back(g);
                }
            const bool full  = AgeGuard::g_askFull.exchange(false, std::memory_order_relaxed);
            const bool again = full || !asked.empty();

            static std::vector<AgeRec> next;
            next.clear();
            std::size_t at   = 0;
            bool        no   = false;
            const auto  take = [&](std::uint32_t a_raw, RE::Actor* a) {
                AgeRec r;
                AgeRec* was = at < g_age.size() && g_age[at].raw == a_raw ? &g_age[at] : nullptr;
                for (std::size_t i = 0; !was && i < g_age.size(); ++i)
                    if (g_age[i].raw == a_raw) was = &g_age[i];
                if (was) { r = *was; was->raw = 0u; }
                r.raw = a_raw;
                ++at;
                AgeOne(r, a, again);
                no = no || (r.root && r.cls != AgeGuard::kAdult);
                next.push_back(r);
            };
            take(0xFFFFFFFFu, pc);
            if (const bool you = next.front().adult; you != AgeGuard::g_you.load(std::memory_order_relaxed)) {
                AgeGuard::g_you.store(you, std::memory_order_relaxed);
                g_ageBook.BumpHer();
            }
            for (auto* list : { &pl->highActorHandles, &pl->middleHighActorHandles })
                for (auto& h : *list) {
                    auto  ap = h.get();
                    auto* a  = ap.get();
                    if (a && a != pc && h.native_handle() != 0u) take(h.native_handle(), a);
                }
            for (auto& r : g_age)
                if (r.raw) g_ageFar.push_back(r);
            g_age.swap(next);
            for (std::size_t i = 0; i < g_ageFar.size();) {
                AgeRec& r  = g_ageFar[i];
                RE::ActorHandle h;
                std::memcpy(static_cast<void*>(&h), &r.raw, sizeof r.raw);
                const RE::ActorHandle& ch = h;
                auto  ap  = ch.get();
                auto* a   = ap.get();
                bool  dup = false;
                for (const auto& x : g_age) dup = dup || x.raw == r.raw;
                if (!a || dup || !a->Get3D(false)) { AgePut(r, 0u, AgeGuard::kUnknown); r = g_ageFar.back(); g_ageFar.pop_back(); continue; }
                AgeOne(r, a, again);
                no = no || r.cls != AgeGuard::kAdult;
                ++i;
            }

            const std::uint64_t lists = (static_cast<std::uint64_t>(pl->highActorHandles.size()) << 48) ^ (static_cast<std::uint64_t>(pl->middleHighActorHandles.size()) << 32) ^
                                        (static_cast<std::uint64_t>(pl->middleLowActorHandles.size()) << 16) ^ static_cast<std::uint64_t>(pl->lowActorHandles.size());
            std::erase_if(asked, [&](std::uint32_t g) {
                if (AgeGuard::g_class[g].load(std::memory_order_relaxed) != AgeGuard::kUnknown) return true;
                for (const auto* v : { &g_age, &g_ageFar })
                    for (const auto& r : *v) if (r.body == g) return true;

                const auto it = g_ageNobody.find(g);
                return it != g_ageNobody.end() && it->second == lists;
            });
            if (!asked.empty()) {
                AgeWide(pl->middleLowActorHandles, asked);
                AgeWide(pl->lowActorHandles, asked);
                if (g_ageNobody.size() > 4096) g_ageNobody.clear();
                for (const std::uint32_t g : asked)
                    if (g_ageNobody.insert_or_assign(g, lists).second && LogOn() && g_ageNobody.size() <= 40)
                        logger::info("HSHL AGEGUARD: collision group {:04X}, which a genital body came near, belongs to nobody PPB can read - never met", g);
            }

            held.clear();
            const auto me = pc->GetPosition();
            for (const auto* v : { &g_age, &g_ageFar })
                for (const auto& r : *v) {
                    if (!r.root || r.cls == AgeGuard::kAdult || r.id == EpochRule::kPlayerId) continue;
                    auto* a = RE::TESForm::LookupByID<RE::Actor>(r.id);
                    auto* rt = a ? a->Get3D(false) : nullptr;
                    if (rt && rt == r.root && a->GetPosition().GetDistance(me) < 1024.f) AgeAllGroups(rt, 0, held);
                }
            for (const std::uint32_t g : held)
                if (std::find(g_ageHeld.begin(), g_ageHeld.end(), g) == g_ageHeld.end()) {
                    if (AgeGuard::g_class[g].load(std::memory_order_relaxed) == AgeGuard::kUnknown) g_ageBook.BumpHer();
                    g_ageBook.Take(g, AgeGuard::kNever, +1);
                }
            for (const std::uint32_t g : g_ageHeld) if (std::find(held.begin(), held.end(), g) == held.end()) g_ageBook.Take(g, AgeGuard::kNever, -1);
            g_ageHeld.swap(held);
            if (full) { g_ageBook.Bump(); g_ageBook.BumpHer(); }
            AgeGuard::g_around.store(no, std::memory_order_relaxed);

            if (lg) {
                static std::uint64_t s_winMs = 0;
                static double        s_us = 0.0, s_max = 0.0;
                static int           s_n = 0;
                static std::uint32_t s_gen0 = 0, s_her0 = 0;
                const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
                s_us += us;
                s_max = (std::max)(s_max, us);
                ++s_n;
                const std::uint64_t now = NowMs();
                if (now - s_winMs >= 10000u) {
                    int ad = 0, nv = 0, un = 0, mq = 0;
                    for (const auto* v : { &g_age, &g_ageFar })
                        for (const auto& r : *v)
                            if (r.root) {
                                ++(r.cls == AgeGuard::kAdult ? ad : r.cls == AgeGuard::kNever ? nv : un);
                                if (r.cls == AgeGuard::kNever)
                                    if (auto* ma = RE::TESForm::LookupByID<RE::Actor>(r.id)) mq += PpbApi::IsMannequinActor(ma) && !PpbApi::IsChildActor(ma) ? 1 : 0;
                            }
                    const std::uint32_t noOwner = AgeGuard::g_noOwner.exchange(0, std::memory_order_relaxed);
                    const std::uint32_t refused = AgeGuard::g_no.exchange(0, std::memory_order_relaxed), gen = AgeGuard::g_gen.load(std::memory_order_relaxed),
                                        her = AgeGuard::g_genHer.load(std::memory_order_relaxed);
                    if (s_winMs && (nv || un || refused))
                        logger::info("HSHL AGEGUARD (10 s): {} read as adults (you included), {} children or unreadable ages, {} mannequin(s), {} with a capsule layout not known | pair questions answered "
                                     "NEVER: {} with a child / a mannequin / an unreadable age, {} with a body whose owner is not known | every pair "
                                     "asked again {}x (the women's breasts, butts, lips and openings {}x) | your genitals' group: {} | main thread {:.1f} us a frame, max {:.1f}", ad, nv - mq, mq, un,
                                     refused - (std::min)(refused, noOwner), noOwner, gen - s_gen0, her - s_her0, no ? "PPB's private one" : "yours", s_us / (std::max)(1, s_n), s_max);
                    s_gen0 = gen;
                    s_her0 = her;
                    s_winMs = now;
                    s_us = s_max = 0.0;
                    s_n = 0;
                }
            }
            static std::unordered_map<RE::FormID, std::uint8_t> s_said;
            static bool s_on = false;
            if (!s_on && LogOn()) {
                s_on = true;
                logger::info("HSHL AGEGUARD on: no body of your Havok shaft or wand, of an NPC man's Havok shaft, or of a woman's Havok breast, butt, lips or openings meets anybody who is not READ AS AN ADULT (a child, a mannequin, an "
                             "age that does not read) - in the game's world and in every private one; there is no key for it");
            }
            if (no && LogOn() && s_said.size() < 40)
                for (const auto* v : { &g_age, &g_ageFar })
                    for (const auto& r : *v)
                        if (r.root && r.cls != AgeGuard::kAdult && s_said.size() < 40 && s_said.emplace(r.id, r.cls).second) {
                            auto* const       wa = RE::TESForm::LookupByID<RE::Actor>(r.id);
                            const char* const wt = r.cls == AgeGuard::kNever ? PpbApi::WhyNotAdult(wa) : nullptr;
                            const char* const wn = wa ? wa->GetName() : nullptr;
                            logger::info("HSHL AGEGUARD {:08X} '{}': {} - never met by a genital body or a woman's Havok body part (collision group {:04X})", r.id, wn && *wn ? wn : "?",
                                         r.cls == AgeGuard::kNever ? (wt ? wt : "not read as an adult at that moment") : "a PPB skeleton PPB cannot read yet", r.body);
                        }
        }
        void AgeForget() {
            g_age.clear();
            g_ageFar.clear();
            g_ageHeld.clear();
            g_ageNobody.clear();
            g_ageBook.Clear();
        }

        void GrabRefilter(Rig& r) {
            if (r.pcw || !r.world) return;
            for (int k = 0; k < kLinks; ++k) if (r.link[k].bhk) E::RefilterLocked(r.world.get(), r.link[k].bhk);
            if (r.rod) E::RefilterLocked(r.world.get(), r.rod);
            if (r.scrBody) E::RefilterLocked(r.world.get(), r.scrBody);
        }
        std::atomic<bool>          g_playerHeld{ false };
        std::atomic<std::uint32_t> g_grabCreditMs{ 0 };
        const char* HandName(int h) { return h == 0 ? "R" : "L"; }
        std::string CapName(const Rig& r, int a_cap) {
            return a_cap < 0 ? std::string("-") : fmt::format("{} {}", r.rigidOn ? "the one body's capsule" : "link", a_cap + 1);
        }

        std::string HiggsHoldsText(const Rig& r) {
            if (r.higgsHand[0] || r.higgsHand[1]) return r.higgsNode.empty() ? std::string("yes") : r.higgsNode;
            return "no";
        }
        std::string GrabTag(const Rig& r, int a_mode) {
            return r.player ? fmt::format("hsGrab {}", a_mode) : fmt::format("hsGrabNpc {} - HIS shaft; HIGGS holds him: {}", a_mode >= 3 ? 2 : (a_mode > 0 ? 1 : 0), HiggsHoldsText(r));
        }

        std::string HiggsFingText(const Rig& r, int a_hand) {
            if (a_hand < 0 || a_hand > 1 || !r.higgsFingOk[a_hand]) return "-";
            const float* f = r.higgsFing[a_hand];
            return fmt::format("{:.2f} / {:.2f} / {:.2f} / {:.2f} / {:.2f}", f[0], f[1], f[2], f[3], f[4]);
        }
        std::string ThumbTallyTail(int a_hand);
        std::string HoldTurnSwingTail(const Rig& r, int gh);

        void GrabEndHold(Rig& r, int a_hand, const char* a_why, float a_heldS) {
            const float su = GrabStrokeU() * (r.gen[1] ? r.gen[1]->world.scale : 1.f);
            const double c = GrabRule::StrokeEnd(r.stroke, su);
            if (c > 0.0 && r.player) g_grabCreditMs.fetch_add(static_cast<std::uint32_t>(c), std::memory_order_relaxed);
            if (LogOn())
                logger::info("HSHL GRAB END {:08X} '{}' hand {}: {} - held {:.1f} s, {} frames, strokes {} ({:.1f} s of stroking {}), the drive {:.1f} deg "
                             "off your hand at most{}", r.id, r.name, HandName(a_hand), a_why, a_heldS, r.grabFrames, r.stroke.strokes, r.stroke.creditMs / 1000.0,
                             r.player ? "credited to genBend" : "credited to nobody: his shaft", r.grabErrMax,
                             r.grabPalm ? fmt::format(" | (palm rule) its axis off your palm's target at most {:.2f} u this hold; your palm was {:.2f} u off at the START{}{}",
                                                      r.palmLagHoldMaxU, r.palmStartU,
                                                      r.lagRun.pendN > 0 ? fmt::format(" (the release frame(s) left out of that: {}, at most {:.2f} u)", r.lagRun.pendN, r.lagRun.pendMax)
                                                                         : std::string(),
                                                      r.player ? ThumbTallyTail(a_hand) : std::string())
                                        : std::string());
            const int other = 1 - a_hand;
            if (r.grab[other].on && (r.player ? GrabMode() : NpcGrabMode()) >= 2) {
                r.grabHand = other;
                r.grabStartMs = NowMs();
                r.grabFrames = 0;
                r.grabErrMax = 0.f;
                r.stroke = GrabRule::Stroke{};
                if (LogOn()) logger::info("HSHL GRAB START {:08X} '{}' hand {}: your other hand still holds it - the drive follows it now", r.id, r.name, HandName(other));
                return;
            }
            r.grabHeld = false;
            r.grabHand = -1;
            r.grabPalm = false;
            if (r.player) g_playerHeld.store(false, std::memory_order_relaxed);
        }

        bool HandHoldsWeapon(int a_hand) {
            auto* pc = RE::PlayerCharacter::GetSingleton();
            if (!pc || a_hand < 0 || a_hand > 1) return false;
            auto* f = pc->GetEquippedObject(a_hand == 1);
            if (!f) return false;
            if (f->Is(RE::FormType::Light)) return true;
            auto* st = pc->AsActorState();
            if (!st || !st->IsWeaponDrawn()) return false;
            if (auto* w = f->As<RE::TESObjectWEAP>()) return w->GetWeaponType() != RE::WEAPON_TYPE::kHandToHandMelee;
            return f->Is(RE::FormType::Armor);
        }

        void GrabGates(int o_gate[2]) {
            o_gate[0] = o_gate[1] = GrabRule::kEndNone;
            if (GrabMode() >= 3) PalmReachRead();
            auto* ui = RE::UI::GetSingleton();
            const int g = (ui && ui->GameIsPaused()) ? GrabRule::kEndMenu : (ActorInScene(RE::PlayerCharacter::GetSingleton()) ? GrabRule::kEndScene : GrabRule::kEndNone);
            auto* hig = Interop::GetHiggs();
            for (int h = 0; h < 2; ++h) o_gate[h] = g != GrabRule::kEndNone ? g : GrabRule::PlayerHandGate(GrabRule::kEndNone, hig && hig->IsHoldingObject(h == 1), HandHoldsWeapon(h));
        }

        struct FingHand {
            bool          want{ false };
            float         wantV[5]{};
            std::string   why;
            int           kind{ GrabRule::kFingNone };
            float         v[5]{};
            float         pMin[5]{}, pMax[5]{}, cMin{ 0.f }, cMax{ 0.f };
            int           pReads{ 0 };
            std::uint64_t logMs{ 0 };

            float         fitV[5]{}, fromV[5]{};
            std::uint64_t fitMs{ 0 };
            int           refits{ 0 };
            float         refitMoveMax{ 0.f };

            bool          thumbPosed{ false };

            GrabRule::ThumbTally thumbT{};
        };
        FingHand          g_fh[2];

        std::string ThumbTallyTail(int a_hand) {
            if (a_hand < 0 || a_hand > 1 || g_fh[a_hand].thumbT.fits <= 0) return std::string();
            const auto& t = g_fh[a_hand].thumbT;
            return fmt::format(" | the thumb over {} fit(s): it starts inside -> open {} / no crossing -> closed {} / a crossing {}; jumps of 0.6 or more {}", t.fits, t.open,
                               t.closed, t.cross, t.jumps);
        }
        std::atomic<bool> g_fingAny{ false };
        const char* const kFingNames = "thumb / index / middle / ring / pinky";
        std::string Fing5(const float v[5]) { return fmt::format("{:.2f} / {:.2f} / {:.2f} / {:.2f} / {:.2f}", v[0], v[1], v[2], v[3], v[4]); }

        RE::NiAVObject* FirstPersonHand(int a_hand, const char** o_how) {
            static const char* const kN[2] = { "NPC R Hand [RHnd]", "NPC L Hand [LHnd]" };
            static const RE::BSFixedString kNf[2] = { RE::BSFixedString("NPC R Hand [RHnd]"), RE::BSFixedString("NPC L Hand [LHnd]") };
            if (o_how) *o_how = "-";
            auto* pc = RE::PlayerCharacter::GetSingleton();
            if (!pc || a_hand < 0 || a_hand > 1) return nullptr;
            if (auto* vr = pc->GetVRNodeData()) {
                RE::NiAVObject* n = a_hand == 1 ? static_cast<RE::NiAVObject*>(vr->NPCLHnd.get()) : static_cast<RE::NiAVObject*>(vr->NPCRHnd.get());
                const char*     nm = n ? n->name.c_str() : nullptr;
                if (nm && std::strcmp(nm, kN[a_hand]) == 0) {
                    if (o_how) *o_how = "the VR node data's";
                    return n;
                }
            }
            auto*           fp = pc->Get3D(true);
            RE::NiAVObject* n  = fp ? fp->GetObjectByName(kNf[a_hand]) : nullptr;
            if (n && o_how) *o_how = "by name under your 1st-person root";
            return n;
        }

        bool HiggsPalmRig(const Rig& r, int a_hand, float o_P[3], float o_N[3]) {
            RE::NiAVObject* hn = FirstPersonHand(a_hand, nullptr);
            if (!hn) return false;
            float R[9], P[3], N[3];
            E::RotFromNi(hn->world.rotate, R);
            const float t[3] = { hn->world.translate.x, hn->world.translate.y, hn->world.translate.z };
            if (!GrabRule::HiggsPalm(R, t, hn->world.scale, g_higgsPalmPos, g_higgsPalmVec, a_hand == 1, P, N)) return false;
            ToW(r, P, o_P);
            std::memcpy(o_N, N, sizeof(N));
            return true;
        }

        bool HandFrameRig(const Rig& r, int a_hand, float o_F[3][3]) {
            if (!r.player || r.pcw) return false;
            RE::NiAVObject* hn = FirstPersonHand(a_hand, nullptr);
            if (!hn) return false;
            float R[9];
            E::RotFromNi(hn->world.rotate, R);
            if (!GoodRot(R)) return false;
            for (int k = 0; k < 3; ++k) { o_F[k][0] = R[k]; o_F[k][1] = R[3 + k]; o_F[k][2] = R[6 + k]; }
            return GripLever::Finite3(o_F[0]) && GripLever::Finite3(o_F[1]) && GripLever::Finite3(o_F[2]);
        }

        struct PlayerCaps {
            float         A[kLinks][3]{}, B[kLinks][3]{}, R[kLinks]{};
            std::uint64_t frame{ 0 };
            std::uint64_t tickFrame{ 0 };
        };
        PlayerCaps g_pCaps;
        void CapsKeep(bool a_caps, const float a_A[kLinks][3], const float a_B[kLinks][3], const float a_R[kLinks]) {
            g_pCaps.tickFrame = g_frame;
            if (!a_caps) return;
            std::memcpy(g_pCaps.A, a_A, sizeof(g_pCaps.A));
            std::memcpy(g_pCaps.B, a_B, sizeof(g_pCaps.B));
            std::memcpy(g_pCaps.R, a_R, sizeof(g_pCaps.R));
            g_pCaps.frame = g_frame;
        }

        struct WristHand {
            bool          held{ false };
            std::uint64_t onMs{ 0 };
            float         sign{ 1.f };
            float         gL[3]{ 1.f, 0.f, 0.f };
            std::uint64_t startMs{ 0 };
            int           cap{ -1 };
            bool          wrote{ false };
            float         keptL[9]{ 1, 0, 0, 0, 1, 0, 0, 0, 1 };
            float         wroteL[9]{};
            float         rd[9]{ 1, 0, 0, 0, 1, 0, 0, 0, 1 };
            std::uint64_t rdFrame{ 0 };
            int           frames{ 0 }, kept{ 0 };
            float         degMax{ 0.f }, degSum{ 0.f }, offAfterMax{ 0.f }, offAfterSum{ 0.f };
            std::uint64_t saidMs{ 0 };

            float         tiltDeg{ 0.f }, boneTiltDeg{ 0.f };
            int           tiltN{ 0 }, edgeN{ 0 };
            float         tiltSum{ 0.f }, edgeTSum{ 0.f }, edgePSum{ 0.f };

            bool           ownLine{ false }, capPoseOk{ false }, turn0Ok{ false };
            GrabRule::Pose capPose{};
            float          turn0Deg{ 0.f }, t0Roll{ 0.f }, t0Yaw{ 0.f }, t0Pitch{ 0.f };
        };
        WristHand g_wh[2];
        bool      g_wristAny = false;
        const RE::BSFixedString& Hand3Name(int h) { static const RE::BSFixedString k[2] = { RE::BSFixedString("NPC R Hand [RHnd]"), RE::BSFixedString("NPC L Hand [LHnd]") }; return k[h]; }

        bool ShaftDir(const Rig& r, int a_cap, float o[3]) {
            if (a_cap < 0 || a_cap >= kLinks || !r.gen[a_cap + 1]) return false;
            float R[9];
            E::RotFromNi(r.gen[a_cap + 1]->world.rotate, R);
            const float l = std::sqrt(R[1] * R[1] + R[4] * R[4] + R[7] * R[7]);
            if (!(l > 1e-6f)) return false;
            o[0] = R[1] / l;
            o[1] = R[4] / l;
            o[2] = R[7] / l;
            return Finite(o, 3);
        }

        bool HandPoseOf(const Rig& r, RE::NiAVObject* a_hand, int h, const float* a_turn, const float (*a_A)[3], const float (*a_B)[3], const float* a_R, GrabRule::Pose& o) {
            static const RE::BSFixedString kF[2][4] = {
                { RE::BSFixedString("NPC R Finger00 [RF00]"), RE::BSFixedString("NPC R Finger10 [RF10]"), RE::BSFixedString("NPC R Finger20 [RF20]"), RE::BSFixedString("NPC R Finger40 [RF40]") },
                { RE::BSFixedString("NPC L Finger00 [LF00]"), RE::BSFixedString("NPC L Finger10 [LF10]"), RE::BSFixedString("NPC L Finger20 [LF20]"), RE::BSFixedString("NPC L Finger40 [LF40]") } };
            o = GrabRule::Pose{};
            if (!a_hand || h < 0 || h > 1) return false;
            float q[5][3];
            q[0][0] = a_hand->world.translate.x; q[0][1] = a_hand->world.translate.y; q[0][2] = a_hand->world.translate.z;
            for (int i = 0; i < 4; ++i) {
                const RE::NiAVObject* n = a_hand->GetObjectByName(kF[h][i]);
                if (!n) return false;
                q[i + 1][0] = n->world.translate.x; q[i + 1][1] = n->world.translate.y; q[i + 1][2] = n->world.translate.z;
            }
            if (a_turn)
                for (int i = 1; i < 5; ++i) {
                    const float d[3] = { q[i][0] - q[0][0], q[i][1] - q[0][1], q[i][2] - q[0][2] };
                    float       d2[3];
                    E::MulVec(a_turn, d, d2);
                    for (int c = 0; c < 3; ++c) q[i][c] = q[0][c] + d2[c];
                }
            float p[5][3];
            for (int i = 0; i < 5; ++i) ToW(r, q[i], p[i]);
            o = GrabRule::PoseOf(p[0], p[1], p[2], p[3], p[4], h == 1, a_A, a_B, a_R, kLinks);
            return o.ok;
        }
        std::string PoseText(const GrabRule::Pose& p) {
            if (!p.ok) return std::string("not read");
            return fmt::format("palm {:+.2f} u off the surface, the shaft slant {:+.0f} / tilt {:+.0f} / roll {} deg (tip to your {} side), its axis {:+.2f} u thumb-ward / {:+.2f} u "
                               "finger-ward / {:+.2f} u out of your palm, the surface at your thumb web {:+.2f} / index knuckle {:+.2f} / pinky knuckle {:+.2f} / heel {:+.2f} u",
                               p.dPalm * kH2S, p.slant, p.tilt, p.rollOk ? fmt::format("{:+.0f}", p.roll) : std::string("-"),
                               p.tipSide > 0 ? "thumb" : (p.tipSide < 0 ? "pinky" : "fingers'"), p.crossT * kH2S, p.crossF * kH2S, p.crossN * kH2S, p.dWeb * kH2S, p.dIdx * kH2S,
                               p.dPinky * kH2S, p.dHeel * kH2S);
        }

        bool WristCapture(const Rig& r, int h, RE::NiAVObject* a_hn, WristHand& w) {
            static const RE::BSFixedString kF[2][3] = {
                { RE::BSFixedString("NPC R Finger10 [RF10]"), RE::BSFixedString("NPC R Finger20 [RF20]"), RE::BSFixedString("NPC R Finger40 [RF40]") },
                { RE::BSFixedString("NPC L Finger10 [LF10]"), RE::BSFixedString("NPC L Finger20 [LF20]"), RE::BSFixedString("NPC L Finger40 [LF40]") } };
            if (!a_hn || h < 0 || h > 1) return false;
            const RE::NiAVObject* f[3];
            for (int i = 0; i < 3; ++i)
                if (!(f[i] = a_hn->GetObjectByName(kF[h][i]))) return false;
            float R[9], g[3], gw[3], a[3];
            E::RotFromNi(a_hn->world.rotate, R);
            const float w0[3] = { a_hn->world.translate.x, a_hn->world.translate.y, a_hn->world.translate.z };
            const float i0[3] = { f[0]->world.translate.x, f[0]->world.translate.y, f[0]->world.translate.z };
            const float m0[3] = { f[1]->world.translate.x, f[1]->world.translate.y, f[1]->world.translate.z };
            const float k0[3] = { f[2]->world.translate.x, f[2]->world.translate.y, f[2]->world.translate.z };

            float       bone = 0.f;
            const float tilt = WristTiltDeg();
            if (!GoodRot(R) || !GrabRule::GripAxisLocal(R, w0, i0, m0, k0, g) || !GrabRule::GripAxisTilt(R, w0, i0, m0, h == 1, g, tilt, g, bone)) return false;
            E::MulVec(R, g, gw);
            if (!ShaftDir(r, r.grabCap[h], a)) return false;
            w.held    = true;
            w.onMs    = r.grab[h].onMs;
            w.sign    = GrabRule::WristSign(gw, a);
            float own[3];
            w.ownLine = WristLineOwn() && GrabRule::OwnLineLocal(R, a, w.sign, own);
            std::memcpy(w.gL, w.ownLine ? own : g, sizeof(g));
            w.startMs = NowMs();
            w.cap     = r.grabCap[h];
            w.frames = w.kept = 0;
            w.degMax = w.degSum = w.offAfterMax = w.offAfterSum = 0.f;
            w.tiltDeg     = tilt;
            w.boneTiltDeg = bone;
            w.tiltN = w.edgeN = 0;
            w.tiltSum = w.edgeTSum = w.edgePSum = 0.f;

            w.capPoseOk = g_pCaps.frame == g_frame && HandPoseOf(r, a_hn, h, nullptr, g_pCaps.A, g_pCaps.B, g_pCaps.R, w.capPose);
            {
                float gw2[3], Rd[9], P[3], N[3], deg = 0.f;
                E::MulVec(R, w.gL, gw2);
                w.turn0Ok  = GrabRule::WristTurn(gw2, a, w.sign, 1.f, Rd, deg) && GrabRule::PalmFrame(w0, i0, m0, h == 1, P, N) &&
                             GrabRule::TurnSplit(Rd, a, N, w.t0Roll, w.t0Yaw, w.t0Pitch);
                w.turn0Deg = deg;
            }
            return true;
        }

        bool WristAimNow(const Rig& r, int h, const WristHand& w, const float a_W[9], float a_t, float o_Rd[9], float& o_deg) {
            float gw[3], a[3];
            E::MulVec(a_W, w.gL, gw);
            if (!ShaftDir(r, r.grabCap[h], a)) return false;
            return GrabRule::WristTurn(gw, a, w.sign, a_t, o_Rd, o_deg);
        }

        void TurnHandXf(const float a_Rd[9], const float a_pivot[3], FingerWrap::HandXf& io) {
            float R2[9], d[3], d2[3];
            E::MulRot(a_Rd, io.R, R2);
            for (int c = 0; c < 3; ++c) d[c] = io.t[c] - a_pivot[c];
            E::MulVec(a_Rd, d, d2);
            std::memcpy(io.R, R2, sizeof(R2));
            for (int c = 0; c < 3; ++c) io.t[c] = a_pivot[c] + d2[c];
        }

        void WristSolveFrame(const Rig& r, int h, RE::NiAVObject* a_h3, FingerWrap::HandXf& io_hx, float& o_deg) {
            if (!a_h3 || h < 0 || h > 1) return;
            WristHand& w = g_wh[h];
            if (!(w.held && w.onMs == r.grab[h].onMs) && !WristCapture(r, h, a_h3, w)) return;
            g_wristAny = true;
            float W[9], Rd[9], deg = 0.f;
            E::RotFromNi(a_h3->world.rotate, W);
            if (!WristAimNow(r, h, w, W, 1.f, Rd, deg)) return;
            const float pv[3] = { a_h3->world.translate.x, a_h3->world.translate.y, a_h3->world.translate.z };
            TurnHandXf(Rd, pv, io_hx);
            o_deg = deg;
        }

        std::string ThumbFix(FingerWrap::HandSolve& s) {
            if (!ThumbOwnPath())
                return fmt::format(" (the thumb's answer {:.2f}{}) [hsGrabThumbCurve 0]", s.raw[0], s.altThumb ? fmt::format(", on HIGGS's other curve {:.2f}", s.raw[5]) : std::string());
            s.values[0] = GrabRule::ThumbOwnValue(s.raw[0]);
            s.altThumb  = false;
            return fmt::format(" (the thumb on VRIK's own path: its answer {:.2f} = {}) [hsGrabThumbCurve 1]", s.raw[0],
                               s.raw[0] < 0.f ? "it starts inside -> open" : (s.raw[0] == 0.f ? "no crossing -> closed" : "a crossing"));
        }

        void FingSolve(Rig& r, int h, const PalmMeas& pm, const float a_A[kLinks][3], const float a_B[kLinks][3], const float a_R[kLinks]) {
            static const RE::BSFixedString kN3[2] = { RE::BSFixedString("NPC R Hand [RHnd]"), RE::BSFixedString("NPC L Hand [LHnd]") };
            const char*     how = "-";
            RE::NiAVObject* hn  = FirstPersonHand(h, &how);
            RE::NiAVObject* h3  = r.rootHold ? r.rootHold->GetObjectByName(kN3[h]) : nullptr;
            if (!hn || !h3 || !pm.ok) {
                if (LogOn())
                    logger::info("HSHL GRAB FINGERS {:08X} '{}' hand {}: not solved - {} (your fingers close as before) [hsGrabFingers 1]", r.id, r.name, HandName(h),
                                 !hn ? "your 1st-person hand bone was not found" : (!h3 ? "your 3rd-person hand bone was not found" : "the palm was not read"));
                return;
            }
            FingerWrap::HandXf hx;
            E::RotFromNi(hn->world.rotate, hx.R);
            hx.t[0] = hn->world.translate.x; hx.t[1] = hn->world.translate.y; hx.t[2] = hn->world.translate.z;
            hx.s = hn->world.scale;
            float wristDeg = -1.f;
            if (WristOn()) WristSolveFrame(r, h, h3, hx, wristDeg);
            float A[kLinks][3], B[kLinks][3], R[kLinks], shift[3];
            for (int k = 0; k < kLinks; ++k) {
                for (int c = 0; c < 3; ++c) { A[k][c] = (a_A[k][c] + r.org[c]) * kH2S; B[k][c] = (a_B[k][c] + r.org[c]) * kH2S; }
                R[k] = a_R[k] * kH2S;
            }
            for (int c = 0; c < 3; ++c) shift[c] = (pm.g.T[c] - pm.g.X[c]) * kH2S;
            std::vector<FingerWrap::TriangleData> tris;
            const int  nt = FingerWrap::ShaftTube(A, B, R, kLinks, 16, shift, tris);
            auto       s  = FingerWrap::SolveFingers(tris, hx, h == 1, h3->world.scale, FingerWrap::P3{});
            const std::string thumbHow = ThumbFix(s);
            FingHand&  f  = g_fh[h];
            f.thumbT = GrabRule::ThumbTally{};
            GrabRule::ThumbCount(f.thumbT, s.raw[0], s.values[0]);
            bool fin = true;
            for (int i = 0; i < 5; ++i) fin = fin && std::isfinite(s.values[i]);
            const float d13[3] = { hn->world.translate.x - h3->world.translate.x, hn->world.translate.y - h3->world.translate.y, hn->world.translate.z - h3->world.translate.z };
            if (fin && nt > 0) {
                f.want = true;
                std::memcpy(f.wantV, s.values, sizeof(f.wantV));
                std::memcpy(f.fitV, s.values, sizeof(f.fitV));
                std::memcpy(f.fromV, s.values, sizeof(f.fromV));
                f.fitMs        = NowMs();
                f.refits       = 0;
                f.refitMoveMax = 0.f;
                f.why.clear();
                g_fingAny.store(true, std::memory_order_relaxed);
            }
            if (LogOn())
                logger::info("HSHL GRAB FINGERS {:08X} '{}' hand {}: HIGGS's finger check at the grab - your shaft as a 16-sided tube over its six capsules ({} triangles), "
                             "moved {:.2f} u to where the hold seats it | HIGGS's hand frame: {} '{}' (scale {:.3f}), hand size {:.3f} / 0.85 (your 3rd-person hand; the two hands "
                             "{:.2f} u apart){} | curves crossed {} of 5{} | {} {} (0 = closed, 1 = open; HIGGS's floor 0.20) -> {} [hsGrabFingers 1]{}",
                             r.id, r.name, HandName(h), nt, Len3(shift), how, hn->name.c_str() ? hn->name.c_str() : "", hx.s, h3->world.scale, Len3(d13),
                             wristDeg >= 0.f ? fmt::format(", turned {:.0f} deg about your drawn wrist (A2's turn: the hand as it will be drawn) [hsGrabWrist 1]", wristDeg) : std::string(),
                             s.hits, thumbHow, kFingNames, Fing5(s.values),
                             (fin && nt > 0) ? (ThumbPoseOn() ? "VRIK's range from the next frame: index..pinky [value, 1] (they stop there), the thumb [value, value] (posed there) [hsGrabThumbPose 1]"
                                                              : "VRIK's range [value, 1] from the next frame: your fingers stop there [hsGrabThumbPose 0]")
                                             : "NOT used (a value is not a number / no triangle)",
                             FingHz() > 0.f ? fmt::format(" | then re-fit {:.1f} x a second where the shaft IS, {} [hsGrabFingHz {:.1f}, hsGrabFingSnap {}]", FingHz(),
                                                          FingSnap() ? "snapped to each fit" : "blended toward each fit until the next", FingHz(), FingSnap() ? 1 : 0)
                                            : std::string(" | solved once (hsGrabFingHz 0)"));
        }

        bool FingWrapIn(const Rig& r, int h, float& o_wrapMean, float& o_vrikMean) {
            if (!r.player || h < 0 || h > 1 || g_fh[h].kind != GrabRule::kFingWrap) return false;
            auto* vk = Interop::GetVrik();
            if (!vk) return false;
            const FingHand& f = g_fh[h];
            o_wrapMean = GrabRule::Mean3(f.v[2], f.v[3], f.v[4]);
            o_vrikMean = GrabRule::Mean3(vk->getFingerPos(h == 1, 2), vk->getFingerPos(h == 1, 3), vk->getFingerPos(h == 1, 4));
            return true;
        }

        void FingBlendNow(FingHand& f, std::uint64_t a_now) {
            if (f.refits > 0) GrabRule::FingBlend(f.fromV, f.fitV, a_now, f.fitMs, FingHz(), FingSnap(), f.wantV);
        }

        void FingFrame() {
            auto*      vk   = Interop::GetVrik();
            const int  mode = FingersMode();
            const Rig* pr   = nullptr;
            for (const auto& r : g_rigs)
                if (r.used && r.built && r.player) { pr = &r; break; }
            static const Rig    kNoRig{};
            const std::uint64_t now = NowMs();
            bool                any = false;
            for (int h = 0; h < 2; ++h) {
                FingHand& f    = g_fh[h];
                const bool on  = pr && pr->grab[h].on;
                const int  des = GrabRule::FingDesired(mode, f.want, on, GrabMode() >= 3);
                if (des == GrabRule::kFingWrap) FingBlendNow(f, now);
                if (des == GrabRule::kFingNone && !on) f.want = false;
                if (vk) {
                    if (des == GrabRule::kFingNone && f.kind != GrabRule::kFingNone) {
                        vk->restoreFingers(h == 1);
                        if (LogOn()) {
                            if (f.kind == GrabRule::kFingProbe)
                                logger::info("HSHL GRAB FINGERPROBE OFF hand {}: VRIK restoreFingers - over {} reads: getFingerPos min / max {} {:.2f}-{:.2f} / {:.2f}-{:.2f} / {:.2f}-{:.2f} / "
                                             "{:.2f}-{:.2f} / {:.2f}-{:.2f} (the range's floor 0.50: read below it = VRIK reports your controller; never below = VRIK reports the held pose) "
                                             "| the drawn curl {:.0f}-{:.0f} deg", HandName(h), f.pReads, kFingNames, f.pMin[0], f.pMax[0], f.pMin[1], f.pMax[1], f.pMin[2], f.pMax[2],
                                             f.pMin[3], f.pMax[3], f.pMin[4], f.pMax[4], f.cMin, f.cMax);
                            else
                                logger::info("HSHL GRAB FINGERS hand {}: VRIK restoreFingers - {} (your fingers are VRIK's again)", HandName(h),
                                             !f.why.empty() ? f.why : (mode != 1 ? std::string("hsGrabFingers 0") : std::string("the hold is over")));
                        }
                        f.kind = GrabRule::kFingNone;
                    } else if (des == GrabRule::kFingWrap && (f.kind != GrabRule::kFingWrap || std::memcmp(f.v, f.wantV, sizeof(f.v)) != 0 || f.thumbPosed != ThumbPoseOn())) {
                        const float* w     = f.wantV;
                        const bool   posed = ThumbPoseOn();
                        const bool   said  = GrabRule::FingSetSaid(f.kind == GrabRule::kFingWrap, f.thumbPosed, posed);
                        vk->setFingerRange(h == 1, w[0], GrabRule::ThumbRangeMax(w[0], posed), w[1], 1.f, w[2], 1.f, w[3], 1.f, w[4], 1.f);
                        std::memcpy(f.v, w, sizeof(f.v));
                        f.kind       = GrabRule::kFingWrap;
                        f.thumbPosed = posed;
                        if (LogOn() && said)
                            logger::info("HSHL GRAB FINGERS hand {}: VRIK setFingerRange - your fingers stop ON your shaft at {} {} (index..pinky [value, 1], the thumb {}; 0 = "
                                         "closed, 1 = open) [hsGrabFingers 1, hsGrabThumbPose {}] | this line once per grab: each re-fit's values are on its REFIT line, the "
                                         "blend sets VRIK every frame between", HandName(h), kFingNames, Fing5(f.v), posed ? "[value, value] = posed there" : "[value, 1]",
                                         posed ? 1 : 0);
                    } else if (des == GrabRule::kFingProbe && f.kind != GrabRule::kFingProbe) {
                        vk->setFingerRange(h == 1, 0.5f, 1.f, 0.5f, 1.f, 0.5f, 1.f, 0.5f, 1.f, 0.5f, 1.f);
                        f.kind = GrabRule::kFingProbe;
                        for (int i = 0; i < 5; ++i) { f.pMin[i] = 9.f; f.pMax[i] = -9.f; }
                        f.cMin = 999.f; f.cMax = -1.f; f.pReads = 0; f.logMs = 0;
                        if (LogOn())
                            logger::info("HSHL GRAB FINGERPROBE ON hand {}: VRIK setFingerRange - every finger [0.50, 1] (R13 sec. 5.4's test: open and close; does getFingerPos still "
                                         "follow your controller inside a range?) [hsGrabFingers 2]", HandName(h));
                    }
                    if (f.kind == GrabRule::kFingProbe) {
                        float g[5], cf[3];
                        for (int i = 0; i < 5; ++i) {
                            g[i] = vk->getFingerPos(h == 1, i);
                            if (std::isfinite(g[i])) { f.pMin[i] = (std::min)(f.pMin[i], g[i]); f.pMax[i] = (std::max)(f.pMax[i], g[i]); }
                        }
                        const float c = CurlOf(pr ? *pr : kNoRig, h, cf);
                        if (c >= 0.f) { f.cMin = (std::min)(f.cMin, c); f.cMax = (std::max)(f.cMax, c); }
                        ++f.pReads;
                        if (LogOn() && now - f.logMs >= 500) {
                            f.logMs = now;
                            logger::info("HSHL GRAB FINGERPROBE hand {}: getFingerPos {} {} (the range's floor 0.50) | the drawn curl {} (mid / ring / pinky {:.0f} / {:.0f} / {:.0f})",
                                         HandName(h), kFingNames, Fing5(g), c >= 0.f ? fmt::format("{:.0f} deg", c) : std::string("-"), cf[0], cf[1], cf[2]);
                        }
                    }
                } else
                    f.kind = GrabRule::kFingNone;
                any = any || f.kind != GrabRule::kFingNone || f.want;
            }
            g_fingAny.store(any || mode == 2, std::memory_order_relaxed);
        }

        void FingRefit(const Rig& r, int h, const WristHand& w, std::uint64_t a_now) {
            FingHand&       f  = g_fh[h];
            RE::NiAVObject* hn = FirstPersonHand(h, nullptr);
            RE::NiAVObject* h3 = r.rootHold ? r.rootHold->GetObjectByName(Hand3Name(h)) : nullptr;
            f.fitMs = a_now;
            if (!hn || !h3 || g_pCaps.frame != g_frame) return;
            FingerWrap::HandXf hx;
            E::RotFromNi(hn->world.rotate, hx.R);
            hx.t[0] = hn->world.translate.x; hx.t[1] = hn->world.translate.y; hx.t[2] = hn->world.translate.z;
            hx.s = hn->world.scale;
            const bool turned = w.wrote && w.rdFrame == g_frame;
            if (turned) {
                const float pv[3] = { h3->world.translate.x, h3->world.translate.y, h3->world.translate.z };
                TurnHandXf(w.rd, pv, hx);
            }
            float A[kLinks][3], B[kLinks][3], R[kLinks];
            const float shift[3] = { 0.f, 0.f, 0.f };
            for (int k = 0; k < kLinks; ++k) {
                for (int c = 0; c < 3; ++c) { A[k][c] = (g_pCaps.A[k][c] + r.org[c]) * kH2S; B[k][c] = (g_pCaps.B[k][c] + r.org[c]) * kH2S; }
                R[k] = g_pCaps.R[k] * kH2S;
            }
            std::vector<FingerWrap::TriangleData> tris;
            const int  nt = FingerWrap::ShaftTube(A, B, R, kLinks, 16, shift, tris);
            auto       s  = FingerWrap::SolveFingers(tris, hx, h == 1, h3->world.scale, FingerWrap::P3{});
            const std::string thumbHow = ThumbFix(s);
            bool fin = nt > 0;
            for (int i = 0; i < 5; ++i) fin = fin && std::isfinite(s.values[i]);
            if (!fin) {
                if (Log2()) logger::info("HSHL GRAB REFIT {:08X} '{}' hand {}: not used (a value is not a number / no triangle) - the fingers keep {}", r.id, r.name, HandName(h), Fing5(f.wantV));
                return;
            }
            GrabRule::ThumbCount(f.thumbT, s.raw[0], s.values[0]);
            float mv = 0.f;
            for (int i = 0; i < 5; ++i) mv = (std::max)(mv, std::fabs(s.values[i] - f.fitV[i]));
            std::memcpy(f.fromV, f.wantV, sizeof(f.fromV));
            std::memcpy(f.fitV, s.values, sizeof(f.fitV));
            ++f.refits;
            f.refitMoveMax = (std::max)(f.refitMoveMax, mv);
            if (Log2())
                logger::info("HSHL GRAB REFIT {:08X} '{}' hand {}: #{} - HIGGS's finger check again where your shaft IS now ({} triangles, no seat shift){} | curves crossed {} of 5{} | "
                             "{} {} (from {}; the largest change {:.2f}) -> {} [hsGrabFingHz {:.1f}, hsGrabFingSnap {}]", r.id, r.name, HandName(h), f.refits, nt,
                             turned ? " on your hand as drawn (A2's turn)" : "", s.hits, thumbHow, kFingNames, Fing5(f.fitV), Fing5(f.fromV), mv,
                             FingSnap() ? std::string("snapped to it") : fmt::format("blended toward it over {:.2f} s", FingHz() > 0.f ? 1.f / FingHz() : 0.f), FingHz(), FingSnap() ? 1 : 0);
        }

        void WristEdgeReceipt(const Rig& r, int h, RE::NiAVObject* a_hn, WristHand& w) {
            static const RE::BSFixedString kE[2][4] = {
                { RE::BSFixedString("NPC R Finger10 [RF10]"), RE::BSFixedString("NPC R Finger20 [RF20]"), RE::BSFixedString("NPC R Finger00 [RF00]"), RE::BSFixedString("NPC R Finger40 [RF40]") },
                { RE::BSFixedString("NPC L Finger10 [LF10]"), RE::BSFixedString("NPC L Finger20 [LF20]"), RE::BSFixedString("NPC L Finger00 [LF00]"), RE::BSFixedString("NPC L Finger40 [LF40]") } };
            if (!a_hn || h < 0 || h > 1) return;
            const RE::NiAVObject* f[4];
            for (int i = 0; i < 4; ++i)
                if (!(f[i] = a_hn->GetObjectByName(kE[h][i]))) return;
            float R[9], P[3], n[3], a[3], q[4][3];
            E::RotFromNi(a_hn->world.rotate, R);
            const float wp[3] = { a_hn->world.translate.x, a_hn->world.translate.y, a_hn->world.translate.z };
            for (int i = 0; i < 4; ++i) { q[i][0] = f[i]->world.translate.x; q[i][1] = f[i]->world.translate.y; q[i][2] = f[i]->world.translate.z; }
            if (!GoodRot(R) || !GrabRule::PalmFrame(wp, q[0], q[1], h == 1, P, n) || !ShaftDir(r, r.grabCap[h], a)) return;
            const float d    = -(a[0] * n[0] + a[1] * n[1] + a[2] * n[2]) * w.sign;
            const float tilt = std::asin(d < -1.f ? -1.f : (d > 1.f ? 1.f : d)) * 57.2957795f;
            if (std::isfinite(tilt)) { w.tiltSum += tilt; ++w.tiltN; }
            if (g_pCaps.frame != g_frame) return;
            float Ph[3], Nh[3];
            if (!GrabRule::HiggsPalm(R, wp, a_hn->world.scale, g_higgsPalmPos, g_higgsPalmVec, h == 1, Ph, Nh)) return;
            const float x[3] = { R[0], R[3], R[6] };
            float off[2] = { 3.0e38f, 3.0e38f };
            for (int e = 0; e < 2; ++e) {
                const float* b = q[e == 0 ? 2 : 3];
                const float  s = (b[0] - wp[0]) * x[0] + (b[1] - wp[1]) * x[1] + (b[2] - wp[2]) * x[2];
                const float  p[3] = { Ph[0] + x[0] * s, Ph[1] + x[1] * s, Ph[2] + x[2] * s };
                for (int k = 0; k < kLinks; ++k) {
                    float A[3], B[3], c[3], t = 0.f, tr = 0.f;
                    for (int j = 0; j < 3; ++j) { A[j] = (g_pCaps.A[k][j] + r.org[j]) * kH2S; B[j] = (g_pCaps.B[k][j] + r.org[j]) * kH2S; }
                    GrabRule::SegNearest(A, B, p, t, tr, c);
                    const float dd = std::sqrt((p[0] - c[0]) * (p[0] - c[0]) + (p[1] - c[1]) * (p[1] - c[1]) + (p[2] - c[2]) * (p[2] - c[2])) - g_pCaps.R[k] * kH2S;
                    if (std::isfinite(dd) && dd < off[e]) off[e] = dd;
                }
            }
            if (off[0] < 1.0e38f && off[1] < 1.0e38f) {
                w.edgeTSum += off[0];
                w.edgePSum += off[1];
                ++w.edgeN;
            }
        }

        std::string WristTiltTail(const WristHand& w) {
            return fmt::format(" | the tilt {:.1f} deg (your skeleton's own {:.1f}) [hsGrabWristTiltDeg {:.1f}]: your shaft {} out of your drawn palm's plane (+ = the thumb edge "
                               "into it); your palm's thumb edge {} / pinky edge {} off your shaft's surface (- = inside; thumb minus pinky {}) - after the lerp-in, {} / {} frames",
                               w.tiltDeg, w.boneTiltDeg, w.tiltDeg, w.tiltN ? fmt::format("{:.1f} deg", w.tiltSum / static_cast<float>(w.tiltN)) : std::string("-"),
                               w.edgeN ? fmt::format("{:+.2f} u", w.edgeTSum / static_cast<float>(w.edgeN)) : std::string("-"),
                               w.edgeN ? fmt::format("{:+.2f} u", w.edgePSum / static_cast<float>(w.edgeN)) : std::string("-"),
                               w.edgeN ? fmt::format("{:+.2f} u", (w.edgeTSum - w.edgePSum) / static_cast<float>(w.edgeN)) : std::string("-"), w.tiltN, w.edgeN);
        }

        bool  HoldOn() { return Num(T().hsHold, 1.f) >= 0.5f; }
        int   HoldButton() { const float v = Num(T().hsHoldButton, -1.f); return static_cast<int>(v < 0.f ? v - 0.5f : v + 0.5f); }
        float HoldBendDeg() { return (std::max)(0.f, Num(T().hsHoldBendDeg, 15.f)); }
        bool  HoldGameBlock() { return Num(T().hsHoldGameBlock, 1.f) >= 0.5f; }
        bool  HoldHiggsOff() { return Num(T().hsHoldHiggsOff, 1.f) >= 0.5f; }
        float HoldTravelU() { return (std::max)(0.f, Num(T().hsHoldTravelU, 20.f)); }

        bool  HoldStickOn() { return Num(T().hsHoldStick, 1.f) >= 0.5f; }
        bool  HoldStickHandOn() { return Num(T().hsHoldStickHand, 1.f) >= 0.5f; }
        float HoldStickU() { return (std::max)(0.f, Num(T().hsHoldStickU, 28.f)); }
        bool  HoldStickMeanOn() { return Num(T().hsHoldStickMean, 1.f) >= 0.5f; }

        bool  HoldStickAimOn() { return Num(T().hsHoldStickAim, 1.f) >= 0.5f; }

        bool  HoldSeatedBlocks() { return Num(T().hsHoldSeated, 0.f) < 0.5f; }
        int   g_seatSaid = -1;

        struct StickHand {
            bool            want{ false };
            float           S[3]{};
            RE::NiTransform cap{};
            bool            capOk{ false };
            bool            wroteNow{ false };
            std::uint32_t   writes{ 0 }, refused{ 0 };
        };
        StickHand         g_sh[2];
        std::atomic<bool> g_shAny{ false };
        bool              g_shWrote{ false };
        bool              g_seatsOk{ false };
        bool StuckWroteNow(int h) { return h >= 0 && h < 2 && g_sh[h].wroteNow; }

        bool CapPalm(int h, float o_P[3]) {
            if (h < 0 || h > 1 || !g_sh[h].capOk) return false;
            const RE::NiTransform& c = g_sh[h].cap;
            float R[9], N[3];
            E::RotFromNi(c.rotate, R);
            const float t[3] = { c.translate.x, c.translate.y, c.translate.z };
            return GrabRule::HiggsPalm(R, t, c.scale, g_higgsPalmPos, g_higgsPalmVec, h == 1, o_P, N);
        }

        using ClavFn = void (*)(RE::NiAVObject*, RE::NiAVObject*, RE::NiTransform*, RE::NiTransform*);
        ClavFn g_clavFn = nullptr;
        int    g_clav   = 0;
        bool ClavCheck() {
            if (g_clav != 0) return g_clav > 0;
            static const std::uint8_t kPro[25] = { 0x48, 0x85, 0xD2, 0x0F, 0x84, 0x3C, 0x01, 0x00, 0x00, 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10,
                                                   0x48, 0x89, 0x7C, 0x24, 0x18, 0x55 };
            const REL::Relocation<std::uintptr_t> fn{ REL::Offset(0xC4C5A0) }, s1{ REL::Offset(0x6AC765) }, s2{ REL::Offset(0x6AC88C) };
            const bool pro  = std::memcmp(reinterpret_cast<const void*>(fn.address()), kPro, sizeof(kPro)) == 0;
            const auto site = [&](std::uintptr_t a) -> int {
                const auto* b = reinterpret_cast<const std::uint8_t*>(a);
                if (b[0] != 0xE8) return 0;
                std::int32_t rel = 0;
                std::memcpy(&rel, b + 1, sizeof(rel));
                return a + 5 + static_cast<std::intptr_t>(rel) == fn.address() ? 1 : 2;
            };
            const int k1 = site(s1.address()), k2 = site(s2.address());
            g_clav = (pro && k1 > 0 && k2 > 0 && g_seatsOk) ? 1 : -1;
            if (g_clav > 0) g_clavFn = reinterpret_cast<ClavFn>(fn.address());
            const auto kind = [](int k) { return k == 1 ? "the game's own call" : (k == 2 ? "a call re-pointed (HIGGS's hook)" : "NOT a call"); };
            if (LogOn())
                logger::info("HSHL HAND WRITE: {} | the game's UpdateClavicleToTransformHand (VR 0xC4C5A0): its first 25 bytes {} | its two callers 0x6AC765: {}, 0x6AC88C: {} | "
                             "HIGGS's pre-VRIK seats 30 / 31 {} [hsHoldStickHand 1]",
                             g_clav > 0 ? "READY - a stuck hand is drawn on your shaft (your 1st-person hand placed there before VRIK, as HIGGS does)"
                                        : "REFUSED - a stuck hand follows your controller (the hold still sticks; fail closed)",
                             pro ? "= this exe's" : "DIFFER (another game build, or a hook on it)", kind(k1), kind(k2), g_seatsOk ? "registered" : "NOT registered (no HIGGS interface)");
            return g_clav > 0;
        }

        void StuckToBody(const RE::NiAVObject* a_f, const float a_W[3], float o_L[3]) {
            float R[9];
            E::RotFromNi(a_f->world.rotate, R);
            const float d[3] = { a_W[0] - a_f->world.translate.x, a_W[1] - a_f->world.translate.y, a_W[2] - a_f->world.translate.z };
            const float s    = a_f->world.scale > 1e-6f ? a_f->world.scale : 1.f;
            E::MulVecT(R, d, o_L);
            for (int c = 0; c < 3; ++c) o_L[c] /= s;
        }
        void StuckFromBody(const RE::NiAVObject* a_f, const float a_L[3], float o_W[3]) {
            float R[9], r[3];
            E::RotFromNi(a_f->world.rotate, R);
            const float s    = a_f->world.scale > 1e-6f ? a_f->world.scale : 1.f;
            const float l[3] = { a_L[0] * s, a_L[1] * s, a_L[2] * s };
            E::MulVec(R, l, r);
            o_W[0] = a_f->world.translate.x + r[0];
            o_W[1] = a_f->world.translate.y + r[1];
            o_W[2] = a_f->world.translate.z + r[2];
        }

        void StuckBall(const float a_P0[3], const float a_P[3], const float a_last[3], float a_s0, float o[3]) {
            float d[3] = { a_P[0] - a_P0[0], a_P[1] - a_P0[1], a_P[2] - a_P0[2] };
            float l    = Len3(d);
            if (!(l > 1e-3f)) {
                for (int c = 0; c < 3; ++c) d[c] = a_last[c] - a_P0[c];
                l = Len3(d);
            }
            if (!(l > 1e-3f) || !std::isfinite(l)) { d[0] = 0.f; d[1] = 0.f; d[2] = 1.f; l = 1.f; }
            for (int c = 0; c < 3; ++c) o[c] = a_P0[c] + a_s0 * d[c] / l;
        }

        bool PalmGuardOn() { return Num(T().hsPalmGuard, 1.f) >= 0.5f; }
        struct PalmGuardHand {
            std::uint64_t frame{ ~0ull };
            bool          lost{ false };
            bool          wandOk{ false };
            float         handWandU{ -1.f };
            std::uint32_t frames{ 0 }, skipGrab{ 0 }, skipHold{ 0 };
        };
        PalmGuardHand g_pg[2];
        bool PalmLost(int h) {
            if (h < 0 || h > 1 || !PalmGuardOn()) return false;
            PalmGuardHand& p = g_pg[h];
            if (p.frame == g_frame) return p.lost;
            p.frame = g_frame;
            HandBox::HandRealRead rr;
            const bool real = HandBox::HandReal(h, &rr);
            p.wandOk        = rr.wandOk;
            p.handWandU     = rr.handWandU;
            const bool lost = !real;
            if (lost && !p.lost) {
                p.frames = p.skipGrab = p.skipHold = 0;
                if (LogOn())
                    logger::info("HSHL PALM GUARD hand {}: your controller is LOST ({}) - your palm is NOT read: no grab start / release, no hold lock / let-go, no stroke, "
                                 "no finger re-fit for that hand until it is back [hsPalmGuard 1]", HandName(h),
                                 !p.wandOk ? std::string("no controller (wand) node this frame") : fmt::format("your hand {:.1f} u from it, > {:.0f}", p.handWandU, ObjectHold::HandBoxHiggsWandU()));
            } else if (!lost && p.lost && LogOn())
                logger::info("HSHL PALM GUARD hand {}: your controller is back after {} frame(s) | skipped: the grab {} time(s), the hold {} time(s) [hsPalmGuard 1]",
                             HandName(h), p.frames, p.skipGrab, p.skipHold);
            if (lost) ++p.frames;
            p.lost = lost;
            return lost;
        }

        std::atomic<bool>          g_btnDown[2]{};
        std::atomic<std::uint32_t> g_btnPulls[2]{};
        std::atomic<int>           g_btnMode{ -1 };
        std::atomic<bool>          g_guardGame[2]{};
        std::atomic<bool>          g_guardAny{ false };
        std::atomic<std::uint32_t> g_swallowed[2]{};
        bool LeftHandedVR() {
            auto* s = RE::GetINISetting("bLeftHandedMode:VRInput");
            return s && s->GetBool();
        }

        int HandOfDevice(RE::INPUT_DEVICE a_d) {
            const int d = static_cast<int>(a_d);
            const int h = (d == 3 || d == 5 || d == 7) ? 0 : ((d == 4 || d == 6 || d == 8) ? 1 : -1);
            return (h >= 0 && LeftHandedVR()) ? 1 - h : h;
        }
        int HandOfAttackEvent(const RE::BSFixedString& a_ev) {
            auto* ue = RE::UserEvents::GetSingleton();
            if (!ue) return -1;
            const bool lh = LeftHandedVR();
            if (a_ev == ue->rightAttack) return lh ? 1 : 0;
            if (a_ev == ue->leftAttack) return lh ? 0 : 1;
            return -1;
        }

        int HoldHandOf(RE::ButtonEvent* b, int a_mode) {
            if (!b || a_mode == 0) return -1;
            if (a_mode == -1) return HandOfAttackEvent(b->QUserEvent());
            const int h = HandOfDevice(b->GetDevice());
            if (h < 0) return -1;
            if (a_mode == -2) { auto* ue = RE::UserEvents::GetSingleton(); return (ue && b->QUserEvent() == ue->activate) ? h : -1; }
            return (a_mode >= 1 && a_mode <= 63 && b->GetIDCode() == static_cast<std::uint32_t>(a_mode)) ? h : -1;
        }
        struct HoldBtnSink : RE::BSTEventSink<RE::InputEvent*> {
            RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_ev, RE::BSTEventSource<RE::InputEvent*>*) override {
                if (!a_ev) return RE::BSEventNotifyControl::kContinue;
                const int mode = g_btnMode.load(std::memory_order_relaxed);
                for (RE::InputEvent* e = *a_ev; e; e = e->next) {
                    if (e->GetEventType() != RE::INPUT_EVENT_TYPE::kButton) continue;
                    auto* b = e->AsButtonEvent();
                    if (!b) continue;
                    const bool dn = b->IsDown(), up = b->IsUp();
                    const int  h  = HoldHandOf(b, mode);
                    if (h >= 0) {
                        if (dn) { g_btnDown[h].store(true, std::memory_order_relaxed); g_btnPulls[h].fetch_add(1, std::memory_order_relaxed); }
                        else if (up || !b->IsPressed()) g_btnDown[h].store(false, std::memory_order_relaxed);
                        else if (b->IsPressed()) g_btnDown[h].store(true, std::memory_order_relaxed);
                    }
                    if ((dn || up) && g_guardAny.load(std::memory_order_relaxed) && HandOfDevice(b->GetDevice()) >= 0 && LogOn()) {
                        const int ha = HandOfAttackEvent(b->QUserEvent());
                        logger::info("HSHL BUTTON device {} id {} '{}' {} - hand {} | {} | to the game: {} [hsHoldButton {}]", static_cast<int>(b->GetDevice()), b->GetIDCode(),
                                     b->QUserEvent().c_str(), dn ? "down" : "up", HandName(HandOfDevice(b->GetDevice())), h >= 0 ? "THE HOLD BUTTON" : "not the hold button",
                                     (ha >= 0 && g_guardGame[ha].load(std::memory_order_relaxed)) ? "SWALLOWED (that hand holds your shaft)" : "passed", mode);
                    }
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };
        HoldBtnSink g_btnSink;
        using AbCanProcessFn = bool (*)(void*, RE::InputEvent*);
        AbCanProcessFn g_abOrig = nullptr;
        int            g_abHook = 0;
        int            g_btnSinkOk = 0;
        bool AbCanProcessHook(void* a_this, RE::InputEvent* a_e) {
            if (a_e && a_e->GetEventType() == RE::INPUT_EVENT_TYPE::kButton && (g_guardGame[0].load(std::memory_order_relaxed) || g_guardGame[1].load(std::memory_order_relaxed))) {
                if (auto* b = a_e->AsButtonEvent()) {
                    const int h = HandOfAttackEvent(b->QUserEvent());
                    if (h >= 0 && g_guardGame[h].load(std::memory_order_relaxed)) {
                        if (b->IsDown()) g_swallowed[h].fetch_add(1, std::memory_order_relaxed);
                        return false;
                    }
                }
            }
            return g_abOrig ? g_abOrig(a_this, a_e) : false;
        }

        bool HoldInstall() {
            if (g_btnSinkOk == 0) {
                auto* dm = RE::BSInputDeviceManager::GetSingleton();
                if (dm) dm->AddEventSink(&g_btnSink);
                g_btnSinkOk = dm ? 1 : -1;
            }
            if (g_abHook == 0 && HoldGameBlock()) {
                REL::Relocation<std::uintptr_t> vt{ RE::VTABLE_AttackBlockHandler[0] };
                const std::uintptr_t prev = vt.write_vfunc(1, reinterpret_cast<std::uintptr_t>(&AbCanProcessHook));
                g_abOrig = reinterpret_cast<AbCanProcessFn>(prev);
                g_abHook = prev ? 1 : -1;
                if (LogOn())
                    logger::info("HSHL HOLD INSTALL: the button sink {} | AttackBlockHandler::CanProcess {} (before it: {:X}) [hsHold 1, hsHoldGameBlock 1]",
                                 g_btnSinkOk > 0 ? "added to the input device manager" : "NOT added (no input device manager): no hold",
                                 g_abHook > 0 ? "hooked: that hand's trigger is kept from the game only while it holds your shaft" : "NOT hooked: no hold (fail closed)", prev);
            }
            return g_btnSinkOk > 0 && (!HoldGameBlock() || g_abHook > 0);
        }

        int ActGuardMode() { const float v = Num(T().hsHoldActGuard, 1.f); return v >= 1.5f ? 2 : (v >= 0.5f ? 1 : 0); }
        std::atomic<bool> g_actNear[2]{};
        std::atomic<int>  g_actMode{ 0 };
        struct ActPress {
            bool          on{ false }, joined{ false }, swallow{ false };
            std::uint32_t held{ 0 }, was{ 0 }, wasActor{ 0 }, inv{ 0 };
            const char*   why{ "" };
        };
        ActPress g_actP[2];
        using ActCanProcessFn = bool (*)(void*, RE::InputEvent*);
        ActCanProcessFn g_actOrig = nullptr;
        int             g_actHook = 0;

        RE::CrosshairPickData* ActPick() {
            static const REL::Relocation<RE::CrosshairPickData**> p{ REL::Offset(0x2FC60C0) };
            return *p.get();
        }
        std::uint32_t ActNoTarget() {
            static const REL::Relocation<std::uint32_t*> v{ REL::Offset(0x1F8319C) };
            return *v.get();
        }
        std::string ActRefText(std::uint32_t a_raw, std::uint32_t a_inv) {
            if (a_raw == a_inv) return std::string("nothing");
            RE::BSPointerHandle<RE::TESObjectREFR> hd;
            std::memcpy(static_cast<void*>(&hd), &a_raw, sizeof(a_raw));
            const RE::BSPointerHandle<RE::TESObjectREFR>& ch = hd;
            const RE::NiPointer<RE::TESObjectREFR>        r  = ch.get();
            if (!r) return fmt::format("handle 0x{:X}", a_raw);
            const char* nm = r->GetName();
            return fmt::format("{:08X} '{}'", r->GetFormID(), nm ? nm : "");
        }
        bool ActCanProcessHook(void* a_this, RE::InputEvent* a_e) {
            const bool can = g_actOrig ? g_actOrig(a_this, a_e) : false;
            if (!can || !a_e || g_actMode.load(std::memory_order_relaxed) <= 0 || a_e->GetEventType() != RE::INPUT_EVENT_TYPE::kButton) return can;
            auto* b = a_e->AsButtonEvent();
            if (!b) return can;
            const int h = HandOfDevice(b->GetDevice());
            if (h < 0) return can;
            ActPress&   p    = g_actP[h];
            const bool  onIt = g_actNear[h].load(std::memory_order_relaxed);
            const bool  dn = b->IsDown(), up = b->IsUp();
            const char* edge = nullptr;
            if (dn) {
                p = ActPress{};
                if (onIt) { p.on = true; edge = "down"; }
            } else if (!p.on && onIt) {
                p.on     = true;
                p.joined = true;
                edge     = up ? "up (joined at your grab)" : "held (joined at your grab)";
            }
            if (!p.on) {
                if (up) p = ActPress{};
                return can;
            }
            const int  mode   = g_actMode.load(std::memory_order_relaxed);
            auto*      pc     = RE::PlayerCharacter::GetSingleton();
            const auto* st    = pc ? pc->AsActorState() : nullptr;
            const bool seated = !st || st->GetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal;
            RE::CrosshairPickData* pd = mode == 1 && !seated ? ActPick() : nullptr;
            bool pass = false;
            if (pd) {
                const int     idx = h == 1 ? 0 : 1;
                const std::uint32_t inv = ActNoTarget();
                std::uint32_t t0 = 0, t1 = 0;
                std::memcpy(&t0, &pd->target[idx], sizeof(t0));
                std::memcpy(&t1, &pd->targetActor[idx], sizeof(t1));
                std::memcpy(&pd->target[idx], &inv, sizeof(inv));
                std::memcpy(&pd->targetActor[idx], &inv, sizeof(inv));
                std::memcpy(&pd->grabPickRef[idx], &inv, sizeof(inv));
                if (edge) { p.was = t0; p.wasActor = t1; p.inv = inv; }
                p.why = "redirected to no target";
                pass  = true;
            } else {
                p.swallow = true;
                p.why     = mode == 2 ? "SWALLOWED (hsHoldActGuard 2)" : (seated ? "SWALLOWED (you sit / lie / ride: activating nothing would stand you up / dismount you)"
                                                                               : "SWALLOWED (the game's pick table not readable - fail closed)");
            }
            if (!dn && !up) ++p.held;
            if (edge && LogOn())
                logger::info("HSHL ACT GUARD hand {} {}: your Activate {}{} | your palm on your shaft / your grab on [hsHoldActGuard {}]", HandName(h), edge, p.why,
                             pass ? fmt::format(" - the game's own empty target 0x{:X}; it pointed at {} (actor {})", p.inv, ActRefText(p.was, p.inv), ActRefText(p.wasActor, p.inv))
                                  : std::string(), mode);
            if (up) {
                if (LogOn())
                    logger::info("HSHL ACT GUARD hand {} up: the press {} ({} held event(s){}) - the game activated nothing [hsHoldActGuard {}]", HandName(h),
                                 p.swallow ? "SWALLOWED" : "redirected to no target", p.held, p.joined ? ", joined at your grab" : "", mode);
                p = ActPress{};
            }
            return pass ? can : false;
        }
        bool ActInstall() {
            if (g_actHook != 0) return g_actHook > 0;
            REL::Relocation<std::uintptr_t> vt{ RE::VTABLE_ActivateHandler[0] };
            const std::uintptr_t prev = vt.write_vfunc(1, reinterpret_cast<std::uintptr_t>(&ActCanProcessHook));
            g_actOrig = reinterpret_cast<ActCanProcessFn>(prev);
            g_actHook = prev ? 1 : -1;
            if (LogOn()) {
                RE::CrosshairPickData* pd = ActPick();
                logger::info("HSHL ACT GUARD INSTALL: ActivateHandler::CanProcess {} (before it: {:X}) | the game's pick table {} | its empty target 0x{:X} [hsHoldActGuard {}]",
                             g_actHook > 0 ? "hooked - a press of a hand on your shaft activates nothing" : "NOT hooked - your Activate is as B101 (fail closed)", prev,
                             pd ? fmt::format("{:X}", reinterpret_cast<std::uintptr_t>(pd)) : std::string("not set yet (the press is swallowed until it is)"), ActNoTarget(), ActGuardMode());
            }
            return g_actHook > 0;
        }

        void ActGuardFrame() {
            const int mode = ActGuardMode();
            g_actMode.store(mode, std::memory_order_relaxed);
            const Rig* pr = nullptr;
            if (mode > 0)
                for (const auto& r : g_rigs)
                    if (r.used && r.built && r.player && !r.pcw) { pr = &r; break; }
            for (int h = 0; h < 2; ++h) {
                const bool onIt = pr && GrabMode() >= 3 && (pr->grab[h].on || pr->grabVerdict[h] == GrabRule::kSelected || pr->grabVerdict[h] == GrabRule::kClosed);
                g_actNear[h].store(onIt, std::memory_order_relaxed);
            }
            if (pr && g_actHook == 0) ActInstall();
        }
        struct HoldHand {
            GrabRule::HoldState st;
            bool          guard{ false }, higgsOff{ false }, drawnAtGrab{ false }, drawnSeen{ false };
            std::uint32_t swallow0{ 0 }, swallowSaid{ 0 };
            float         s0U{ 0.f };
            bool          xInit{ false };
            float         s0X{ 0.f };
            float         th{ 0.f }, thMax{ 0.f }, errMax{ 0.f };
            int           frames{ 0 }, bent{ 0 }, kept{ 0 }, why{ 0 };
            std::uint64_t onMs{ 0 }, logMs{ 0 }, lockFrame{ 0 };

            float         trav{ 0.f }, travMax{ 0.f }, dropMax{ 0.f }, footErrMax{ 0.f }, travNeed{ 0.f };
            int           travFrames{ 0 };
            bool          lastTrav{ false };
            float         lastV[3]{}, lastPole[3]{};

            GrabRule::StuckState sk;
            float         sLocal[3]{}, lastT[3]{};
            float         skGap{ 0.f }, skMean{ 0.f };
            std::uint64_t skOnMs{ 0 };
            int           skFrames{ 0 }, skMoved{ 0 }, skKept{ 0 }, skBack{ 0 };
            int           skAimed{ 0 };
        };
        HoldHand g_hold[2];
        bool HoldLocked(int h) { return h >= 0 && h < 2 && g_hold[h].st.on; }

        struct HipWrite {
            bool          wrote{ false };
            RE::NiMatrix3 keptP{}, wroteP{};
            RE::NiTransform keptT[2]{}, wroteT[2]{};
            bool            travel{ false };
            RE::NiTransform keptPX{}, wrotePX{}, keptL[4]{}, wroteL[4]{};
        };
        HipWrite g_hip;
        const RE::BSFixedString& HipName(int i) {
            static const RE::BSFixedString k[4] = { RE::BSFixedString("NPC Pelvis [Pelv]"), RE::BSFixedString("NPC R Thigh [RThg]"), RE::BSFixedString("NPC L Thigh [LThg]"),
                                                    RE::BSFixedString("NPC Genitals01 [Gen01]") };
            return k[i];
        }
        const RE::BSFixedString& LegName(int i) {
            static const RE::BSFixedString k[4] = { RE::BSFixedString("NPC R Calf [RClf]"), RE::BSFixedString("NPC L Calf [LClf]"), RE::BSFixedString("NPC R Foot [Rft ]"),
                                                    RE::BSFixedString("NPC L Foot [Lft ]") };
            return k[i];
        }
        bool SameRot(const RE::NiMatrix3& a, const RE::NiMatrix3& b) { return std::memcmp(&a, &b, sizeof(RE::NiMatrix3)) == 0; }
        bool SameXf(const RE::NiTransform& a, const RE::NiTransform& b) { return SameRot(a.rotate, b.rotate) && std::memcmp(&a.translate, &b.translate, sizeof(a.translate)) == 0; }

        bool PalmWorldU(const Rig& r, int h, float o_P[3]) {
            if (SeatHiggsOn()) {
                RE::NiAVObject* hn = FirstPersonHand(h, nullptr);
                if (!hn) return false;
                float R[9], N[3];
                E::RotFromNi(hn->world.rotate, R);
                const float t[3] = { hn->world.translate.x, hn->world.translate.y, hn->world.translate.z };
                return GrabRule::HiggsPalm(R, t, hn->world.scale, g_higgsPalmPos, g_higgsPalmVec, h == 1, o_P, N);
            }
            static const RE::BSFixedString kN[2][3] = { { RE::BSFixedString("NPC R Hand [RHnd]"), RE::BSFixedString("NPC R Finger10 [RF10]"), RE::BSFixedString("NPC R Finger20 [RF20]") },
                                                        { RE::BSFixedString("NPC L Hand [LHnd]"), RE::BSFixedString("NPC L Finger10 [LF10]"), RE::BSFixedString("NPC L Finger20 [LF20]") } };
            float p[3][3], N[3];
            for (int i = 0; i < 3; ++i) {
                const RE::NiAVObject* n = r.rootHold ? r.rootHold->GetObjectByName(kN[h][i]) : nullptr;
                if (!n) return false;
                p[i][0] = n->world.translate.x; p[i][1] = n->world.translate.y; p[i][2] = n->world.translate.z;
            }
            return GrabRule::PalmFrame(p[0], p[1], p[2], h == 1, o_P, N);
        }
        void HoldGuardOff(int h, const char* a_why) {
            HoldHand& g = g_hold[h];
            g_guardGame[h].store(false, std::memory_order_relaxed);
            if (g.higgsOff) {
                if (auto* hig = Interop::GetHiggs()) hig->EnableHand(h == 1);
                g.higgsOff = false;
            }
            if (g.guard && LogOn()) {
                auto*      st    = RE::PlayerCharacter::GetSingleton() ? RE::PlayerCharacter::GetSingleton()->AsActorState() : nullptr;
                const bool drawn = st && st->IsWeaponDrawn();
                logger::info("HSHL HOLD GUARD hand {} OFF ({}): the game's Attack/Block of that hand swallowed {} time(s) this grab | weapon drawn at the grab {} / during it {} / "
                             "now {} | HIGGS's hand given back [hsHoldGameBlock {}, hsHoldHiggsOff {}]", HandName(h), a_why, g_swallowed[h].load(std::memory_order_relaxed) - g.swallow0,
                             g.drawnAtGrab ? "yes" : "no", g.drawnSeen ? "YES" : "no", drawn ? "yes" : "no", HoldGameBlock() ? 1 : 0, HoldHiggsOff() ? 1 : 0);
            }
            g.guard = false;
        }

        void HipRestore(const Rig* pr) {
            if (!g_hip.wrote) return;
            g_hip.wrote = false;
            const bool trav = g_hip.travel;
            g_hip.travel = false;
            RE::NiAVObject* pel = (pr && pr->rootHold) ? pr->rootHold->GetObjectByName(HipName(0)) : nullptr;
            if (!pel) return;
            bool any = false;
            if (trav) {
                if (SameXf(pel->local, g_hip.wrotePX)) { pel->local = g_hip.keptPX; any = true; }
                for (int j = 0; j < 4; ++j)
                    if (RE::NiAVObject* n = pr->rootHold->GetObjectByName(LegName(j)); n && SameXf(n->local, g_hip.wroteL[j])) { n->local = g_hip.keptL[j]; any = true; }
            } else if (SameRot(pel->local.rotate, g_hip.wroteP)) { pel->local.rotate = g_hip.keptP; any = true; }
            for (int j = 0; j < 2; ++j)
                if (RE::NiAVObject* t = pr->rootHold->GetObjectByName(HipName(1 + j)); t && SameXf(t->local, g_hip.wroteT[j])) { t->local = g_hip.keptT[j]; any = true; }
            if (any) {
                RE::NiUpdateData ud{};
                pel->UpdateDownwardPass(ud, 0);
                for (auto& g : g_hold) ++g.kept;
            }
        }

        void HoldGripX(int h, const float a_P0[3], float io_X[3]) {
            HoldHand& g = g_hold[h];
            const float d[3] = { io_X[0] - a_P0[0], io_X[1] - a_P0[1], io_X[2] - a_P0[2] };
            const float L = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (!(L > 1e-5f) || !std::isfinite(L)) return;
            if (!g.xInit) { g.s0X = L; g.xInit = true; return; }
            for (int c = 0; c < 3; ++c) io_X[c] = a_P0[c] + d[c] / L * g.s0X;
        }

        bool HipBendWrite(RE::NiAVObject* a_pel, RE::NiAVObject* const a_th[2], float a_th0) {
            const float O[3] = { a_pel->world.translate.x, a_pel->world.translate.y, a_pel->world.translate.z };
            float k[3] = { a_th[0]->world.translate.x - a_th[1]->world.translate.x, a_th[0]->world.translate.y - a_th[1]->world.translate.y,
                           a_th[0]->world.translate.z - a_th[1]->world.translate.z };
            const float kl = std::sqrt(k[0] * k[0] + k[1] * k[1] + k[2] * k[2]);
            if (!(kl > 1e-4f) || !std::isfinite(kl)) return false;
            for (float& c : k) c /= kl;
            float Rk[9], Wp[9], Pp[9], Wn[9], Ln[9];
            GrabRule::RotAxis(k, a_th0, Rk);
            E::RotFromNi(a_pel->world.rotate, Wp);
            E::RotFromNi(a_pel->parent->world.rotate, Pp);
            E::MulRot(Rk, Wp, Wn);
            E::MulRotT(Pp, Wn, Ln);
            if (!GoodRot(Ln)) return false;
            RE::NiTransform lt[2];
            for (int j = 0; j < 2; ++j) {
                const RE::NiTransform& tw = a_th[j]->world;
                const RE::NiTransform& qw = a_th[j]->parent->world;
                float Rq[9], Rq2[9], Rt[9], Lr[9];
                E::RotFromNi(qw.rotate, Rq);
                E::MulRot(Rk, Rq, Rq2);
                E::RotFromNi(tw.rotate, Rt);
                E::MulRotT(Rq2, Rt, Lr);
                const float dq[3] = { qw.translate.x - O[0], qw.translate.y - O[1], qw.translate.z - O[2] };
                float rq[3];
                E::MulVec(Rk, dq, rq);
                const float rel[3] = { tw.translate.x - (O[0] + rq[0]), tw.translate.y - (O[1] + rq[1]), tw.translate.z - (O[2] + rq[2]) };
                float lp[3];
                E::MulVecT(Rq2, rel, lp);
                const float sq = qw.scale > 1e-6f ? qw.scale : 1.f;
                if (!GoodRot(Lr) || !Finite(lp, 3)) return false;
                lt[j] = a_th[j]->local;
                E::NiFromRot(Lr, lt[j].rotate);
                lt[j].translate = RE::NiPoint3(lp[0] / sq, lp[1] / sq, lp[2] / sq);
            }
            g_hip.keptP = a_pel->local.rotate;
            for (int j = 0; j < 2; ++j) g_hip.keptT[j] = a_th[j]->local;
            E::NiFromRot(Ln, a_pel->local.rotate);
            for (int j = 0; j < 2; ++j) a_th[j]->local = lt[j];
            g_hip.wroteP = a_pel->local.rotate;
            for (int j = 0; j < 2; ++j) g_hip.wroteT[j] = a_th[j]->local;
            g_hip.wrote = true;
            RE::NiUpdateData ud{};
            a_pel->UpdateDownwardPass(ud, 0);
            return true;
        }

        struct LegNodes { RE::NiAVObject* c[2]; RE::NiAVObject* f[2]; };
        struct XfF { float R[9]; float t[3]; float s; };
        XfF XfOf(const RE::NiTransform& a) {
            XfF x{};
            E::RotFromNi(a.rotate, x.R);
            x.t[0] = a.translate.x; x.t[1] = a.translate.y; x.t[2] = a.translate.z;
            x.s = a.scale;
            return x;
        }
        XfF XfMul(const XfF& a, const RE::NiTransform& l) {
            const XfF L = XfOf(l);
            XfF o{};
            E::MulRot(a.R, L.R, o.R);
            const float st[3] = { L.t[0] * a.s, L.t[1] * a.s, L.t[2] * a.s };
            float rt[3];
            E::MulVec(a.R, st, rt);
            for (int c = 0; c < 3; ++c) o.t[c] = a.t[c] + rt[c];
            o.s = a.s * L.s;
            return o;
        }

        bool LocalRotUnder(const XfF& a_p, const float a_R[9], RE::NiTransform& io_l) {
            float Lr[9];
            E::MulRotT(a_p.R, a_R, Lr);
            if (!GoodRot(Lr)) return false;
            E::NiFromRot(Lr, io_l.rotate);
            return true;
        }

        bool ParentNewWorld(const RE::NiAVObject* a_node, const RE::NiAVObject* a_anc, const XfF& a_ancNew, XfF& o) {
            const RE::NiAVObject* chain[8];
            int n = 0;
            for (const RE::NiAVObject* p = a_node->parent; p != a_anc; p = p->parent) {
                if (!p || n >= 8) return false;
                chain[n++] = p;
            }
            o = a_ancNew;
            for (int i = n - 1; i >= 0; --i) o = XfMul(o, chain[i]->local);
            return true;
        }

        int TravelPlan(const float O[3], const float a_k[3], const float P0[3], const float P[3], float a_s0, float a_thAng, RE::NiAVObject* const a_th[2], const LegNodes& a_l,
                       GrabRule::TravelOut& o, float o_pole[3]) {
            float k[3] = { a_k[0], a_k[1], a_k[2] };
            const float kl = Len3(k);
            if (!(kl > 1e-4f) || !std::isfinite(kl)) return -1;
            for (float& c : k) c /= kl;
            float Rk[9], rd[3];
            GrabRule::RotAxis(k, a_thAng, Rk);
            const float d[3] = { P0[0] - O[0], P0[1] - O[1], P0[2] - O[2] };
            E::MulVec(Rk, d, rd);
            const float pb[3] = { P[0] - (O[0] + rd[0]), P[1] - (O[1] + rd[1]), P[2] - (O[2] + rd[2]) };
            float hf[GrabRule::kTravelLegs][3];
            for (int j = 0; j < 2; ++j) {
                hf[j][0] = a_l.f[j]->world.translate.x - a_th[j]->world.translate.x;
                hf[j][1] = a_l.f[j]->world.translate.y - a_th[j]->world.translate.y;
                hf[j][2] = a_l.f[j]->world.translate.z - a_th[j]->world.translate.z;
            }
            const float dk = Dot3(d, k);
            for (int c = 0; c < 3; ++c) o_pole[c] = d[c] - dk * k[c];
            return GrabRule::TravelSolve(pb, a_s0, hf, o);
        }

        bool HipTravelWrite(RE::NiAVObject* a_pel, RE::NiAVObject* const a_th[2], const LegNodes& a_l, float a_thAng, const float a_v[3], const float a_pole[3], float& o_footErr) {
            o_footErr = 0.f;
            float k[3] = { a_th[0]->world.translate.x - a_th[1]->world.translate.x, a_th[0]->world.translate.y - a_th[1]->world.translate.y,
                           a_th[0]->world.translate.z - a_th[1]->world.translate.z };
            const float kl = Len3(k);
            if (!(kl > 1e-4f) || !std::isfinite(kl) || !Finite(a_v, 3)) return false;
            for (float& c : k) c /= kl;
            float Rk[9];
            GrabRule::RotAxis(k, a_thAng, Rk);
            const XfF P = XfOf(a_pel->world), PP = XfOf(a_pel->parent->world);
            XfF Pn = P;
            E::MulRot(Rk, P.R, Pn.R);
            for (int c = 0; c < 3; ++c) Pn.t[c] = P.t[c] + a_v[c];
            RE::NiTransform lp = a_pel->local;
            {
                float Lr[9], lt[3];
                const float dt[3] = { Pn.t[0] - PP.t[0], Pn.t[1] - PP.t[1], Pn.t[2] - PP.t[2] };
                E::MulRotT(PP.R, Pn.R, Lr);
                E::MulVecT(PP.R, dt, lt);
                const float s = PP.s > 1e-6f ? PP.s : 1.f;
                if (!GoodRot(Lr) || !Finite(lt, 3)) return false;
                E::NiFromRot(Lr, lp.rotate);
                lp.translate = RE::NiPoint3(lt[0] / s, lt[1] / s, lt[2] / s);
            }
            RE::NiTransform lt[2], lc[2], lf[2];
            float F[2][3];
            for (int j = 0; j < 2; ++j) {
                const XfF Tw = XfOf(a_th[j]->world), Cw = XfOf(a_l.c[j]->world), Fw = XfOf(a_l.f[j]->world);
                for (int c = 0; c < 3; ++c) F[j][c] = Fw.t[c];
                XfF tp{}, cp{}, fp{};
                if (!ParentNewWorld(a_th[j], a_pel, Pn, tp)) return false;
                const XfF Tn0 = XfMul(tp, a_th[j]->local);
                float qt[9], qc[9], kn[3], Rt[9], Rc[9];
                if (GrabRule::LegSolve(Tw.t, Cw.t, Fw.t, Tn0.t, a_pole, qt, qc, kn) < 0) return false;
                E::MulRot(qt, Tw.R, Rt);
                lt[j] = a_th[j]->local;
                if (!LocalRotUnder(tp, Rt, lt[j])) return false;
                if (!ParentNewWorld(a_l.c[j], a_th[j], XfMul(tp, lt[j]), cp)) return false;
                E::MulRot(qc, Cw.R, Rc);
                lc[j] = a_l.c[j]->local;
                if (!LocalRotUnder(cp, Rc, lc[j])) return false;
                if (!ParentNewWorld(a_l.f[j], a_l.c[j], XfMul(cp, lc[j]), fp)) return false;
                lf[j] = a_l.f[j]->local;
                if (!LocalRotUnder(fp, Fw.R, lf[j])) return false;
            }
            g_hip.keptP  = a_pel->local.rotate;
            g_hip.keptPX = a_pel->local;
            for (int j = 0; j < 2; ++j) { g_hip.keptT[j] = a_th[j]->local; g_hip.keptL[j] = a_l.c[j]->local; g_hip.keptL[2 + j] = a_l.f[j]->local; }
            a_pel->local = lp;
            for (int j = 0; j < 2; ++j) { a_th[j]->local = lt[j]; a_l.c[j]->local = lc[j]; a_l.f[j]->local = lf[j]; }
            g_hip.wroteP  = a_pel->local.rotate;
            g_hip.wrotePX = a_pel->local;
            for (int j = 0; j < 2; ++j) { g_hip.wroteT[j] = a_th[j]->local; g_hip.wroteL[j] = a_l.c[j]->local; g_hip.wroteL[2 + j] = a_l.f[j]->local; }
            g_hip.wrote  = true;
            g_hip.travel = true;
            RE::NiUpdateData ud{};
            a_pel->UpdateDownwardPass(ud, 0);
            for (int j = 0; j < 2; ++j) {
                const float e[3] = { a_l.f[j]->world.translate.x - F[j][0], a_l.f[j]->world.translate.y - F[j][1], a_l.f[j]->world.translate.z - F[j][2] };
                const float el = Len3(e);
                if (std::isfinite(el)) o_footErr = (std::max)(o_footErr, el);
            }
            return true;
        }

        void HoldFrame() {
            const bool on = HoldOn();
            if (!on && !g_hip.wrote && !g_hold[0].guard && !g_hold[1].guard && !g_hold[0].st.on && !g_hold[1].st.on) return;
            Rig* pr = nullptr;
            for (auto& r : g_rigs)
                if (r.used && r.built && r.player && !r.pcw) { pr = &r; break; }
            HipRestore(pr);
            const bool ready = on && HoldInstall();
            g_btnMode.store(HoldButton(), std::memory_order_relaxed);
            static bool s_saidFail = false;
            if (on && !ready && !s_saidFail && LogOn()) {
                s_saidFail = true;
                logger::info("HSHL HOLD: OFF - the button sink or the Attack/Block hook could not be set: no hold, no guard (fail closed) [hsHold 1]");
            }
            const std::uint64_t now = NowMs();
            auto* pc = RE::PlayerCharacter::GetSingleton();
            auto* as = pc ? pc->AsActorState() : nullptr;
            const bool drawn = as && as->IsWeaponDrawn();

            const int  sitState = as ? static_cast<int>(as->GetSitSleepState()) : 0;
            const bool seated   = HoldSeatedBlocks() && sitState != static_cast<int>(RE::SIT_SLEEP_STATE::kNormal);
            if (static_cast<int>(seated) != g_seatSaid) {
                if (g_seatSaid >= 0 && LogOn())
                    logger::info("HSHL HOLD SEATED: {} [hsHoldSeated 0]",
                                 seated ? fmt::format("you sit / lie / ride (sit state {}) - no shaft hold while seated: your pelvis stays in the seat, a trigger pull while you grip "
                                                      "does nothing to it (still kept from the game), a hold that was locked is released; the grab still works; your Activate on your "
                                                      "shaft is swallowed (hsHoldActGuard)", sitState)
                                        : std::string("you are up again - the hold works again (a FRESH trigger pull while you grip locks)"));
                g_seatSaid = seated ? 1 : 0;
            }

            RE::NiAVObject* pel = (pr && pr->rootHold) ? pr->rootHold->GetObjectByName(HipName(0)) : nullptr;
            RE::NiAVObject* th[2] = { (pr && pr->rootHold) ? pr->rootHold->GetObjectByName(HipName(1)) : nullptr, (pr && pr->rootHold) ? pr->rootHold->GetObjectByName(HipName(2)) : nullptr };
            RE::NiAVObject* g1 = (pr && pr->rootHold) ? pr->rootHold->GetObjectByName(HipName(3)) : nullptr;
            const bool nodes = pel && pel->parent && th[0] && th[1] && th[0]->parent && th[1]->parent && g1;

            LegNodes legs{ { nullptr, nullptr }, { nullptr, nullptr } };
            bool     legsRead = false;
            if (nodes && HoldTravelU() > 0.f && (g_hold[0].st.on || g_hold[1].st.on)) {
                for (int j = 0; j < 2; ++j) {
                    legs.c[j] = pr->rootHold->GetObjectByName(LegName(j));
                    legs.f[j] = pr->rootHold->GetObjectByName(LegName(2 + j));
                }
                legsRead = legs.c[0] && legs.c[1] && legs.f[0] && legs.f[1] && legs.c[0]->parent && legs.c[1]->parent && legs.f[0]->parent && legs.f[1]->parent;
            }
            bool anyGuard = false;
            for (int h = 0; h < 2; ++h) {
                HoldHand& g      = g_hold[h];
                const bool grab  = pr && GrabMode() >= 3 && pr->grab[h].on;

                const bool want = ready && grab;
                if (want && !g.guard) {
                    g.guard       = true;
                    g.drawnAtGrab = drawn;
                    g.drawnSeen   = false;
                    g.swallow0    = g_swallowed[h].load(std::memory_order_relaxed);
                    g.swallowSaid = g.swallow0;
                    bool higgs = false;
                    if (HoldHiggsOff())
                        if (auto* hig = Interop::GetHiggs(); hig && !hig->IsDisabled(h == 1)) {
                            hig->DisableHand(h == 1);
                            g.higgsOff = higgs = true;
                        }
                    if (LogOn())
                        logger::info("HSHL HOLD GUARD hand {} ON (it holds your shaft): the game's Attack/Block of that hand {} | HIGGS's grab for that hand {} | weapon drawn now: {} "
                                     "[hsHoldGameBlock {}, hsHoldHiggsOff {}]", HandName(h), HoldGameBlock() ? "SWALLOWED (no draw / cast / punch)" : "passed (hsHoldGameBlock 0)",
                                     higgs ? "OFF (DisableHand) until the grab ends" : (HoldHiggsOff() ? "untouched (HIGGS absent, or another mod disabled it)" : "untouched (hsHoldHiggsOff 0)"),
                                     drawn ? "yes" : "no", HoldGameBlock() ? 1 : 0, HoldHiggsOff() ? 1 : 0);
                } else if (!want && g.guard)
                    HoldGuardOff(h, !grab ? "the grab ended" : "hsHold 0");
                g_guardGame[h].store(g.guard && HoldGameBlock() && g_abHook > 0, std::memory_order_relaxed);
                if (g.guard) {
                    anyGuard = true;
                    if (drawn && !g.drawnAtGrab) g.drawnSeen = true;
                    const std::uint32_t sw = g_swallowed[h].load(std::memory_order_relaxed);
                    if (sw != g.swallowSaid && LogOn())
                        logger::info("HSHL HOLD BLOCK hand {}: the game's Attack/Block swallowed ({} this grab) | weapon drawn at the grab {} / now {} [hsHoldGameBlock 1]", HandName(h),
                                     sw - g.swallow0, g.drawnAtGrab ? "yes" : "no", drawn ? "YES" : "no");
                    g.swallowSaid = sw;
                }
                if (pr && PalmLost(h)) {
                    ++g_pg[h].skipHold;
                    if (g.st.on && pr->grabHand == h && nodes && !seated) {
                        float fe = 0.f;
                        if (g.lastTrav) {
                            if (legsRead) HipTravelWrite(pel, th, legs, g.th, g.lastV, g.lastPole, fe);
                        } else if (g.bent > 0 && HoldBendDeg() > 0.f)
                            HipBendWrite(pel, th, g.th);
                    }
                    continue;
                }

                float P[3]{}, P0[3]{};
                const bool palm = pr && (StuckWroteNow(h) ? CapPalm(h, P) : PalmWorldU(*pr, h, P));
                if (g1) { P0[0] = g1->world.translate.x; P0[1] = g1->world.translate.y; P0[2] = g1->world.translate.z; }
                GrabRule::HoldIn in;
                in.enabled = ready && HoldButton() != 0 && palm && g1;
                in.grabOn  = grab;
                in.down    = g_btnDown[h].load(std::memory_order_relaxed);
                in.pulls   = g_btnPulls[h].load(std::memory_order_relaxed);
                if (seated) {
                    if (g.st.on) in.travelWhy = GrabRule::kHoldSeated;
                    else {
                        if (grab && in.enabled && in.down && in.pulls != g.st.pullUsed && LogOn())
                            logger::info("HSHL HOLD SEATED hand {}: your trigger pull did NOT lock the hold - you sit / ride (sit state {}): your pelvis stays in the seat; the grab goes "
                                         "on [hsHoldSeated 0]", HandName(h), sitState);
                        in.enabled = false;
                    }
                }
                int   solve = 0;
                float thNew = 0.f;
                const float travelU = HoldTravelU();
                const bool drive = g.st.on && pr && pr->grabHand == h && (HoldBendDeg() > 0.f || travelU > 0.f) && !seated;
                bool  travel = false;
                GrabRule::TravelOut tv{};
                float pole[3]{};
                float Th[3] = { P[0], P[1], P[2] };
                bool  keepPose = false;
                const bool stick = drive && nodes && in.enabled && in.grabOn && in.down && HoldStickOn();
                if (drive) {
                    if (!nodes) in.notRead = true;
                    else {
                        const float O[3] = { pel->world.translate.x, pel->world.translate.y, pel->world.translate.z };
                        float k[3] = { th[0]->world.translate.x - th[1]->world.translate.x, th[0]->world.translate.y - th[1]->world.translate.y,
                                       th[0]->world.translate.z - th[1]->world.translate.z };
                        if (stick) {
                            const float bendRad = HoldBendDeg() * 0.0174532925f;
                            const auto verdict  = [&](const float a_T[3]) -> int {
                                float t = 0.f;
                                const int sv = GrabRule::HoldBendSolve(O, k, P0, a_T, g.s0U, g.th, bendRad, t);
                                if (sv == 0) return 0;
                                if (sv < 0) return GrabRule::kHoldNotRead;
                                if (!(travelU > 0.f)) return GrabRule::kHoldPastRange;
                                if (!legsRead) return GrabRule::kHoldNotRead;
                                GrabRule::TravelOut tt{};
                                float               pp[3];
                                const int ts = TravelPlan(O, k, P0, a_T, g.s0U, t, th, legs, tt, pp);
                                return ts < 0 ? GrabRule::kHoldNotRead : (ts == 1 ? GrabRule::kHoldLegsCannot : (tt.len > travelU ? GrabRule::kHoldPastTravel : 0));
                            };
                            const auto ok   = [&](const float a_T[3]) { return verdict(a_T) == 0; };
                            const int  whyC = g.sk.mode == GrabRule::kStuckFollow ? verdict(P) : 0;
                            if (whyC != GrabRule::kHoldNotRead) {
                                float S[3] = { P[0], P[1], P[2] };
                                if (g.sk.mode != GrabRule::kStuckFollow) StuckFromBody(pel->parent, g.sLocal, S);
                                float ball[3];
                                StuckBall(P0, P, g.lastT, g.s0U, ball);
                                const float lerpS = g_higgsLerpS >= 0.f ? g_higgsLerpS : kHiggsLerpDefS;

                                float      aim[3], aimPiv[3];
                                const bool aimOn = HoldStickAimOn() && GrabRule::HoldPivotNow(O, k, P0, g.th, g.lastTrav ? g.lastV : nullptr, aimPiv);
                                if (aimOn) GrabRule::StuckAimPoint(aimPiv, P, g.lastT, g.s0U, aim);
                                const GrabRule::StuckOut so = GrabRule::StuckStep(g.sk, P, S, g.lastT, ball, now, lerpS, HoldStickU(), HoldStickMeanOn(), ok, aimOn ? aim : nullptr);
                                for (int c = 0; c < 3; ++c) Th[c] = so.T[c];
                                keepPose = so.keep;
                                g.skGap  = so.gap;
                                g.skMean = so.mean;
                                if (so.edge == +1) {
                                    g.skOnMs   = now;
                                    g.skFrames = g.skMoved = g.skKept = g.skBack = 0;
                                    g.skAimed  = 0;
                                    g_sh[h].writes = g_sh[h].refused = 0;
                                    const bool hand = HoldStickHandOn() && SeatHiggsOn() && ClavCheck();
                                    if (LogOn())
                                        logger::info("HSHL HOLD STUCK ON {:08X} hand {}: the hold could not follow your palm ({}) - it STAYS LOCKED: your shaft and hips stop at the "
                                                     "last spot it can hold, {:.2f} u short of your controller | your hand: {} | it lets go only at the button up, the grab's end or "
                                                     "your controller farther than {:.0f} u from it ({}){} [hsHoldStick 1, hsHoldStickHand {}, hsHoldStickU {:.0f}, hsHoldStickMean {}]",
                                                     pr->id, HandName(h),
                                                     whyC == GrabRule::kHoldPastRange ? "past the bend's range" : (whyC == GrabRule::kHoldPastTravel ? "past the travel limit" : "your legs cannot carry your hips there"),
                                                     so.gap, hand ? "STAYS on your shaft there (PPB places your game hand at that spot before VRIK, as HIGGS does)"
                                                                  : (HoldStickHandOn() ? "follows your controller (the hand write is not set: HSHL HAND WRITE says why)" : "follows your controller (hsHoldStickHand 0)"),
                                                     HoldStickU(), HoldStickMeanOn() ? "HIGGS's own 5-frame mean" : "the plain frame",
                                                     aimOn ? fmt::format(" | the shaft AIMS at your controller while stuck: your hand on it {:.2f} u from its base, that distance counted from your "
                                                                         "hand along the line to your controller [hsHoldStickAim 1]", g.s0U)
                                                           : std::string(),
                                                     HoldStickHandOn() ? 1 : 0, HoldStickU(), HoldStickMeanOn() ? 1 : 0);
                                } else if (so.edge == +2) {
                                    ++g.skBack;
                                    if (LogOn())
                                        logger::info("HSHL HOLD STUCK BACK {:08X} hand {}: your controller is where the hold can follow it again - your hand glides back to it over {:.2f} s "
                                                     "(HIGGS's own lerp, physicsGrabLerpHandTimeMin) from {:.2f} u away [hsHoldStick 1]", pr->id, HandName(h), lerpS, so.gap);
                                } else if (so.edge == -1 && LogOn())
                                    logger::info("HSHL HOLD STUCK OFF {:08X} hand {}: back on your controller - the hold follows it again | stuck {:.1f} s, {} frame(s) | your controller "
                                                 "up to {:.2f} u from your hand | the spot re-placed {} time(s) (your body moved), the last pose kept {} time(s), glides {} | your game "
                                                 "hand drawn {} time(s), refused {} [hsHoldStick 1]", pr->id, HandName(h), static_cast<float>(now - g.skOnMs) / 1000.f, g.skFrames,
                                                 g.sk.gapMax, g.skMoved, g.skKept, g.skBack, g_sh[h].writes, g_sh[h].refused);
                                if (g.sk.mode != GrabRule::kStuckFollow || so.edge == -2) {
                                    ++g.skFrames;
                                    if (so.moved) ++g.skMoved;
                                    if (so.keep) ++g.skKept;
                                    if (so.aimed) ++g.skAimed;
                                }
                                if (so.edge == -2) {
                                    if (LogOn())
                                        logger::info("HSHL HOLD STUCK OFF {:08X} hand {}: your controller {:.2f} u from your hand ({} {:.2f} u > {:.0f}) - the hold lets go, your hand "
                                                     "back on your controller | stuck {:.1f} s, {} frame(s), up to {:.2f} u | the spot re-placed {} time(s), the last pose kept {} time(s) | "
                                                     "your game hand drawn {} time(s), refused {} [hsHoldStick 1, hsHoldStickU {:.0f}]", pr->id, HandName(h), so.gap,
                                                     HoldStickMeanOn() ? "the 5-frame mean" : "this frame", so.mean, HoldStickU(), static_cast<float>(now - g.skOnMs) / 1000.f,
                                                     g.skFrames, g.sk.gapMax, g.skMoved, g.skKept, g_sh[h].writes, g_sh[h].refused, HoldStickU());
                                    g.sk = GrabRule::StuckState{};
                                    in.travelWhy = GrabRule::kHoldTooFar;
                                }
                            }
                        }
                        if (!keepPose) {
                        solve = GrabRule::HoldBendSolve(O, k, P0, Th, g.s0U, g.th, HoldBendDeg() * 0.0174532925f, thNew);
                        in.notRead   = solve < 0;
                        in.pastRange = solve == 1 && !(travelU > 0.f) && !stick;
                        if (solve == 1 && travelU > 0.f) {
                            if (!legsRead) in.notRead = true;
                            else {
                                const int ts = TravelPlan(O, k, P0, Th, g.s0U, thNew, th, legs, tv, pole);
                                if (ts < 0) in.notRead = true;
                                else if (ts == 1) { if (!stick) in.travelWhy = GrabRule::kHoldLegsCannot; }
                                else if (tv.len > travelU) { if (!stick) in.travelWhy = GrabRule::kHoldPastTravel; }
                                else travel = true;
                                g.travNeed = ts == 0 ? tv.len : -1.f;
                            }
                        }
                        if (stick && solve == 1 && !travel && !in.notRead) keepPose = true;
                        }
                    }
                }
                const GrabRule::HoldOut o = GrabRule::HoldStep(g.st, in);
                if (o.edge > 0) {
                    const float d[3] = { P[0] - P0[0], P[1] - P0[1], P[2] - P0[2] };
                    g.s0U = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                    g.xInit = false;
                    g.th = g.thMax = g.errMax = 0.f;
                    g.frames = g.bent = g.kept = 0;
                    g.onMs = g.logMs = now;
                    g.lockFrame = g_frame;
                    g.trav = g.travMax = g.dropMax = g.footErrMax = g.travNeed = 0.f;
                    g.travFrames = 0;
                    g.lastTrav   = false;
                    g.sk         = GrabRule::StuckState{};
                    for (int c = 0; c < 3; ++c) g.lastT[c] = P[c];
                    if (travelU > 0.f && LogOn())
                        logger::info("HSHL HOLD TRAVEL ON {:08X} hand {}: past the bend's range your hips TRAVEL (the bend stays at its edge): the smallest move that keeps the "
                                     "shaft's base {:.2f} u from your palm, feet on VRIK's spots, knees bend (no leg straighter than VRIK's) - up to {:.1f} u, past it the hold "
                                     "lets go [hsHoldTravelU {:.1f}, hsHoldBendDeg {:.0f}]", pr->id, HandName(h), g.s0U, travelU, travelU, HoldBendDeg());
                    if (LogOn())
                        logger::info("HSHL HOLD ON {:08X} '{}' hand {}: LOCKED - your palm {:.2f} u from the shaft's base pivot, kept there (no slide, no stroke counted) | your pelvis bends "
                                     "to follow, +-{:.0f} deg about your hip line (legs, feet and torso stay VRIK's){} | button: {} [hsHold 1, hsHoldButton {}, hsHoldBendDeg {:.0f}]",
                                     pr->id, pr->name, HandName(h), g.s0U, HoldBendDeg(), pr->grabHand == h ? "" : " - the shaft's drive follows your other hand: no bend from this one",
                                     HoldButton() == -1 ? "that hand's trigger (Attack/Block)" : (HoldButton() == -2 ? "that hand's Activate" : fmt::format("raw id {}", HoldButton())),
                                     HoldButton(), HoldBendDeg());
                } else if (o.edge < 0) {
                    if (LogOn())
                        logger::info("HSHL HOLD OFF {:08X} hand {}: {} | held {:.1f} s, {} frame(s), bent {} | bent up to {:.1f} deg | your palm off its locked distance up to {:.2f} u | "
                                     "VRIK did not re-write the bent nodes {} time(s) (PPB's kept locals given back) | your pelvis is VRIK's again from the next frame [hsHold 1]",
                                     pr ? pr->id : 0u, HandName(h), GrabRule::HoldWhyName(o.why), static_cast<float>(now - g.onMs) / 1000.f, g.frames, g.bent,
                                     g.thMax * 57.2957795f, g.errMax, g.kept);
                    if ((travelU > 0.f || g.travFrames > 0) && LogOn())
                        logger::info("HSHL HOLD TRAVEL OFF {:08X} hand {}: {} | your hips travelled up to {:.2f} u (limit {:.1f}) in {} frame(s), lowered up to {:.2f} u | ankles off "
                                     "VRIK's spots up to {:.3f} u | the let-go needed {} [hsHoldTravelU {:.1f}]", pr ? pr->id : 0u, HandName(h), GrabRule::HoldWhyName(o.why),
                                     g.travMax, travelU, g.travFrames, g.dropMax, g.footErrMax,
                                     o.why == GrabRule::kHoldPastTravel ? fmt::format("{:.2f} u", g.travNeed) : (o.why == GrabRule::kHoldLegsCannot ? std::string("a spot your legs cannot reach") : std::string("-")),
                                     travelU);
                    if (g.sk.mode != GrabRule::kStuckFollow) {
                        if (LogOn())
                            logger::info("HSHL HOLD STUCK OFF {:08X} hand {}: the hold let go while stuck ({}) - your hand back on your controller | stuck {:.1f} s, {} frame(s), "
                                         "your controller up to {:.2f} u from it | your game hand drawn {} time(s), refused {} [hsHoldStick 1]", pr ? pr->id : 0u, HandName(h),
                                         GrabRule::HoldWhyName(o.why), static_cast<float>(now - g.skOnMs) / 1000.f, g.skFrames, g.sk.gapMax, g_sh[h].writes, g_sh[h].refused);
                        g.sk = GrabRule::StuckState{};
                    }
                    g.th = 0.f;
                }

                if (g.st.on) {
                    ++g.frames;
                    float      footErr = 0.f;
                    const bool bentNow = !keepPose && drive && solve == 0 && nodes && HipBendWrite(pel, th, thNew);
                    const bool travNow = !keepPose && !bentNow && drive && travel && nodes && legsRead && HipTravelWrite(pel, th, legs, thNew, tv.v, pole, footErr);
                    if (keepPose && drive && nodes) {
                        if (g.lastTrav) {
                            if (legsRead) HipTravelWrite(pel, th, legs, g.th, g.lastV, g.lastPole, footErr);
                        } else if (g.bent > 0 && HoldBendDeg() > 0.f)
                            HipBendWrite(pel, th, g.th);
                    }
                    if (bentNow || travNow) g.lastTrav = travNow;
                    if (travNow) {
                        std::memcpy(g.lastV, tv.v, sizeof(g.lastV));
                        std::memcpy(g.lastPole, pole, sizeof(g.lastPole));
                        ++g.travFrames;
                        g.trav       = tv.len;
                        g.travMax    = (std::max)(g.travMax, tv.len);
                        g.dropMax    = (std::max)(g.dropMax, -tv.v[2]);
                        g.footErrMax = (std::max)(g.footErrMax, footErr);
                    } else if (bentNow)
                        g.trav = 0.f;
                    if (bentNow || travNow) {
                        ++g.bent;
                        g.th    = thNew;
                        g.thMax = (std::max)(g.thMax, std::fabs(thNew));
                        const float e[3] = { Th[0] - g1->world.translate.x, Th[1] - g1->world.translate.y, Th[2] - g1->world.translate.z };
                        const float err = std::fabs(std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]) - g.s0U);
                        if (std::isfinite(err)) g.errMax = (std::max)(g.errMax, err);
                    }
                    if (Log2() && now - g.logMs >= 1000 && pr) {
                        g.logMs = now;
                        logger::info("HSHL HOLD {:08X} hand {}: locked {:.1f} s | your pelvis bent {:+.1f} deg (range +-{:.0f}, up to {:.1f} so far) | your palm off its locked {:.2f} u: "
                                     "up to {:.2f} u | {} frame(s), bent in {} | VRIK did not re-write the bent nodes {} time(s) | weapon drawn: {} [hsHold 1]", pr->id, HandName(h),
                                     static_cast<float>(now - g.onMs) / 1000.f, g.th * 57.2957795f, HoldBendDeg(), g.thMax * 57.2957795f, g.s0U, g.errMax, g.frames, g.bent, g.kept,
                                     drawn ? "YES" : "no");
                        if (travelU > 0.f)
                            logger::info("HSHL HOLD TRAVEL {:08X} hand {}: your hips moved {:.2f} u now (up to {:.2f}, limit {:.1f}) | lowered up to {:.2f} u | ankles off VRIK's "
                                         "spots up to {:.3f} u | {} travel frame(s) [hsHoldTravelU {:.1f}]", pr->id, HandName(h), g.trav, g.travMax, travelU, g.dropMax,
                                         g.footErrMax, g.travFrames, travelU);
                        if (g.sk.mode != GrabRule::kStuckFollow)
                            logger::info("HSHL HOLD STUCK {:08X} hand {}: stuck {:.1f} s ({}) | your controller {:.2f} u from your hand now ({} {:.2f}; lets go past {:.0f}), up to "
                                         "{:.2f} | the spot re-placed {} time(s), the last pose kept {} time(s) | your game hand drawn {} time(s), refused {}{} [hsHoldStick 1]",
                                         pr->id, HandName(h), static_cast<float>(now - g.skOnMs) / 1000.f, g.sk.mode == GrabRule::kStuckBack ? "gliding back" : "frozen",
                                         g.skGap, HoldStickMeanOn() ? "the 5-frame mean" : "this frame", g.skMean, HoldStickU(), g.sk.gapMax, g.skMoved, g.skKept,
                                         g_sh[h].writes, g_sh[h].refused,
                                         HoldStickAimOn() ? fmt::format(" | AIMED at your controller {} of {} stuck frame(s) (your hand {:.2f} u from the shaft's base) [hsHoldStickAim 1]",
                                                                        g.skAimed, g.skFrames, g.s0U)
                                                          : std::string());
                    }
                }

                if (g.st.on && stick && g.sk.mode != GrabRule::kStuckFollow) {
                    StuckToBody(pel->parent, Th, g.sLocal);
                    for (int c = 0; c < 3; ++c) g_sh[h].S[c] = Th[c];
                    g_sh[h].want = HoldStickHandOn() && SeatHiggsOn() && ClavCheck();
                } else {
                    g_sh[h].want = false;
                    if (g.sk.mode != GrabRule::kStuckFollow && LogOn())
                        logger::info("HSHL HOLD STUCK OFF {:08X} hand {}: no longer stuck ({}) - your hand back on your controller [hsHoldStick {}]", pr ? pr->id : 0u, HandName(h),
                                     HoldStickOn() ? "the shaft's drive follows your other hand" : "hsHoldStick 0", HoldStickOn() ? 1 : 0);
                    g.sk = GrabRule::StuckState{};
                }
                if (g.st.on)
                    for (int c = 0; c < 3; ++c) g.lastT[c] = Th[c];
            }
            g_shAny.store(g_sh[0].want || g_sh[1].want, std::memory_order_relaxed);
            g_guardAny.store(anyGuard, std::memory_order_relaxed);
        }

        bool  OCumOn() { return Num(T().hsOCum, 1.f) >= 0.5f; }
        float OCumLegFrac() { return (std::max)(0.01f, Num(T().hsOCumLegFrac, 0.25f)); }
        int   OCumPairs() { return (std::max)(1, static_cast<int>(Num(T().hsOCumPairs, 10.f) + 0.5f)); }
        float OCumWindowS() { return (std::max)(0.1f, Num(T().hsOCumWindowS, 5.f)); }
        float OCumTipU() { return Num(T().hsOCumTipU, 3.f); }
        bool  OCumTrackOn() { return Num(T().hsOCumTrack, 1.f) >= 0.5f; }

        bool  OCumHitOn() { return Num(T().hsOCumHit, 1.f) >= 0.5f; }
        float OCumBumperU() { return (std::max)(0.f, Num(T().hsOCumBumperU, 30.f)); }
        bool  OCumStopOn() { return Num(T().hsOCumStop, 1.f) >= 0.5f; }
        float OCumEyeS() { return (std::max)(0.f, Num(T().hsOCumEyeS, 15.f)); }
        float OCumEyeU() { return (std::max)(0.f, Num(T().hsOCumEyeU, 2.5f)); }
        float OCumMouthS() { return (std::max)(0.f, Num(T().hsOCumMouthS, 5.f)); }
        float OCumMouthCloseS() { return (std::max)(0.f, Num(T().hsOCumMouthCloseS, 2.f)); }
        bool  OCumMouthJawOn() { return Num(T().hsOCumMouthJaw, 1.f) >= 0.5f; }
        float OCumMouthU() { return (std::max)(0.f, Num(T().hsOCumMouthU, 3.f)); }
        float OCumMouthOpen() { return std::clamp(Num(T().hsOCumMouthOpen, 0.6f), 0.f, 1.f); }

        bool  OCumMouthFaceOn() { return Num(T().hsOCumMouthFace, 1.f) >= 0.5f; }
        float OCumOrificeU() { return (std::max)(0.f, Num(T().hsOCumOrificeU, 6.f)); }
        bool  OCumSoftOn() { return Num(T().hsOCumSoft, 1.f) >= 0.5f; }
        float OCumArousalDrop() { return (std::max)(0.f, Num(T().hsOCumArousal, 50.f)); }
        bool  OCumEventsOn() { return Num(T().hsOCumEvents, 1.f) >= 0.5f; }
        bool  OCumMarksOn() { return Num(T().hsOCumMarks, 1.f) >= 0.5f; }
        bool  OCumSplashOn() { return Num(T().hsOCumSplash, 0.f) >= 0.5f; }
        bool  OCumBookOn() { return Num(T().hsOCumBook, 1.f) >= 0.5f; }
        struct OCumState {
            int                checked{ 0 };
            std::string        why;
            RE::FormID         proj[4]{};
            GrabRule::FireTrack ft;
            std::uint64_t      holdMs{ 0 };

            bool               burst{ false };
            int                numSpurts{ 0 }, next{ 1 };
            float              gapS{ 0.f };
            std::uint64_t      t0{ 0 }, lastSpurtMs{ 0 }, fireN{ 0 };
            float              lastO[3]{};
            bool               tipOk{ false };
            float              tip[3]{}, dir[3]{};
            std::shared_ptr<std::atomic<int>> placed  = std::make_shared<std::atomic<int>>(0);
            std::shared_ptr<std::atomic<int>> refused = std::make_shared<std::atomic<int>>(0);
            std::mt19937       rng{ 20261217u };

            struct Drop { std::uint32_t id{ 0 }; std::uint64_t bornMs{ 0 }, seenFrame{ 0 }; float born[3]{}, last[3]{}; float travel{ 0.f }; bool hit{ false };

                          float dir[3]{}, vel[3]{}, spd{ 0.f }; bool velOk{ false }; std::uint32_t proj{ 0 }; int spurt{ 0 };

                          std::uint64_t fire{ 0 }; std::uint32_t hitForm{ 0 };
                          bool past{ false }; };
            float              grav[4]{};
            std::vector<Drop>  drops;
            bool               readerSaid{ false };
            std::uint64_t      noFire{ 0 };

            TouchBook::Book    book;
            bool               fireDue{ false };
            char               fireHand{ '-' };

            struct InAt { int stage{ 0 }, pct{ 0 }; } inAt[TouchBook::Book::kMax + 1];
            float aim[TouchBook::Book::kMax + 1][3]{};
        };
        OCumState g_oc;
        class OCumAnswer final : public RE::BSScript::IStackCallbackFunctor {
        public:
            OCumAnswer(std::shared_ptr<std::atomic<int>> a_ok, std::shared_ptr<std::atomic<int>> a_no) : _ok(std::move(a_ok)), _no(std::move(a_no)) {}
            void operator()(RE::BSScript::Variable a_v) override { (a_v.IsBool() && a_v.GetBool() ? _ok : _no)->fetch_add(1, std::memory_order_relaxed); }
            void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}
        private:
            std::shared_ptr<std::atomic<int>> _ok, _no;
        };

        bool OCumReady() {
            if (g_oc.checked != 0) return g_oc.checked > 0;
            auto* dh = RE::TESDataHandler::GetSingleton();
            auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
            std::string miss, ids;
            if (!dh) miss = " the game's data handler";
            else {
                for (int k = 0; k < 4; ++k) {
                    auto* sp = dh->LookupForm<RE::SpellItem>(0x80E + k, "OCum.esp");
                    auto* pj = dh->LookupForm<RE::BGSProjectile>(0x802 + k, "OCum.esp");
                    g_oc.proj[k] = pj ? pj->GetFormID() : 0;
                    g_oc.grav[k] = pj && std::isfinite(pj->data.gravity) ? pj->data.gravity : 0.f;
                    if (!sp) miss += fmt::format(" its spell V{} (0x{:X})", k + 1, 0x80E + k);
                    if (!pj) miss += fmt::format(" its projectile V{} (0x{:X})", k + 1, 0x802 + k);
                    ids += fmt::format(" V{} spell {:08X} / projectile {:08X};", k + 1, sp ? sp->GetFormID() : 0u, g_oc.proj[k]);
                }
                auto* la = dh->LookupForm(0x817, "OCum.esp");
                auto* ip = dh->LookupForm(0x814, "OCum.esp");
                if (!la) miss += " its launcher (0x817)";
                if (!ip) miss += " its impact set (0x814)";
                ids += fmt::format(" launcher {:08X}, impact set {:08X}", la ? la->GetFormID() : 0u, ip ? ip->GetFormID() : 0u);
                if (!la && !ip && ids.find("spell 00000000") != std::string::npos) miss = " OCum.esp's records (OCum Ascended required: not loaded?)" + miss;
                if (!ScriptInstalled(vm, "PPB_OCumFire")) miss += " PPB's script PPB_OCumFire.pex (PPB's Scripts folder)";
            }
            g_oc.checked = miss.empty() ? 1 : -1;
            g_oc.why     = miss;
            if (LogOn())
                logger::info("OCUM FORMS{} -> fire {} [hsOCum 1]", ids, miss.empty() ? "READY (your shaft's 10 pairs in 5 s fire OCum's own shot)" : "OFF - missing:" + miss);
            return g_oc.checked > 0;
        }

        void OCumStroke(Rig& r, float a_g, float a_len, std::uint64_t a_now) {
            if (!OCumOn() || !r.player) return;
            if (!r.rigidOn || HoldLocked(r.grabHand) || SceneGate::PlayerStandsDown()) { g_oc.ft.live = false; return; }
            if (!g_oc.ft.live || g_oc.holdMs != r.grabStartMs) { GrabRule::FireBegin(g_oc.ft, a_g); g_oc.holdMs = r.grabStartMs; return; }
            const double legU = OCumLegFrac() * a_len;
            int          pairs = 0;
            const int    ev    = GrabRule::FireStep(g_oc.ft, a_g, legU, a_now, OCumPairs(), static_cast<std::uint64_t>(OCumWindowS() * 1000.f + 0.5f), pairs);
            if (ev == GrabRule::kFirePair && LogOn())
                logger::info("HSHL FIRE COUNT {:08X}: {} / {} pairs within the last {:.0f} s | this pair's legs {:.1f} + {:.1f} u ({:.0f} % + {:.0f} % of your shaft {:.1f} u; a leg >= {:.1f} u) "
                             "[hsOCum 1, hsOCumLegFrac {:.2f}]", r.id, pairs, OCumPairs(), OCumWindowS(), g_oc.ft.legU[0], g_oc.ft.legU[1], 100.f * g_oc.ft.legU[0] / a_len,
                             100.f * g_oc.ft.legU[1] / a_len, a_len, legU, OCumLegFrac());
            if (ev != GrabRule::kFireFire) return;
            if (!OCumReady()) {
                if (LogOn()) logger::info("HSHL FIRE {:08X}: {} pairs within {:.0f} s - NOT fired: OCum / PPB's script missing ({}) - the count back to 0 [hsOCum 1]", r.id, pairs, OCumWindowS(), g_oc.why);
                return;
            }
            std::uniform_int_distribution<int>   ni(4, 7);
            std::uniform_real_distribution<float> gf(0.1f, 1.0f);
            g_oc.burst     = true;
            g_oc.numSpurts = ni(g_oc.rng);
            g_oc.gapS      = gf(g_oc.rng);
            g_oc.next      = 1;
            g_oc.t0        = a_now;
            ++g_oc.fireN;
            if (OCumBookOn()) {
                g_oc.fireDue  = true;
                g_oc.fireHand = r.grabHand == 0 ? 'R' : (r.grabHand == 1 ? 'L' : '-');
            } else
            if (OCumEventsOn()) {
                SKSE::ModCallbackEvent ev{ "PPB_CumFire", "spurts", static_cast<float>(g_oc.numSpurts - 1), RE::PlayerCharacter::GetSingleton() };
                if (auto* src = SKSE::GetModCallbackEventSource()) src->SendEvent(&ev);
                if (LogOn()) logger::info("HSHL EVENT PPB_CumFire sent: {} spurt(s) [hsOCumEvents 1]", g_oc.numSpurts - 1);
            }
            if (LogOn())
                logger::info("HSHL FIRE {:08X} #{}: {} pairs within {:.0f} s -> OCum's shot: {} spurt(s), {:.2f} s apart (OCum's own shape: RandomInt(4, 7), RandomFloat(0.1, 1.0)) | "
                             "the count back to 0 [hsOCum 1, hsOCumPairs {}, hsOCumWindowS {:.0f}]", r.id, g_oc.fireN, pairs, OCumWindowS(), g_oc.numSpurts - 1, g_oc.gapS, OCumPairs(), OCumWindowS());
        }

        bool OCumTipNow(const Rig& pr) {
            if (g_pCaps.frame != g_frame) return g_oc.tipOk;
            const int k = kLinks - 1;
            float d[3] = { g_pCaps.A[k][0] - g_pCaps.B[k][0], g_pCaps.A[k][1] - g_pCaps.B[k][1], g_pCaps.A[k][2] - g_pCaps.B[k][2] };
            const float l = Len3(d);
            if (!(l > 1e-6f) || !std::isfinite(l)) return g_oc.tipOk;
            for (int c = 0; c < 3; ++c) {
                g_oc.dir[c] = d[c] / l;
                g_oc.tip[c] = (g_pCaps.A[k][c] + g_oc.dir[c] * g_pCaps.R[k] + pr.org[c]) * kH2S;
            }
            g_oc.tipOk = Finite(g_oc.tip, 3) && Finite(g_oc.dir, 3);
            return g_oc.tipOk;
        }
        float OCumRangeU();
        int   OCumSpurtNo(const float a_from[3], float& a_nearU);
        int   FluidNoIn(const float a_from[3], float a_rangeU, float& a_nearU);

        const char* OCumInsideOf(const Rig& pr, RE::FormID& o_her) {
            o_her    = 0;
            auto* pl = RE::ProcessLists::GetSingleton();
            auto* pc = RE::PlayerCharacter::GetSingleton();
            if (!pl || !pc || !g_oc.tipOk || !pr.gen[1] || PpbApi::IsExcludedActor(pc)) return nullptr;
            const auto& b0      = pr.gen[1]->world.translate;
            const float base[3] = { b0.x, b0.y, b0.z };
            if (!Finite(base, 3)) return nullptr;
            const char* word  = nullptr;
            float       bestX = 1e30f;
            for (auto& h : pl->highActorHandles) {
                auto  ap = h.get();
                auto* a  = ap.get();
                auto* b  = a ? a->GetActorBase() : nullptr;
                if (!a || !b || a->IsPlayerRef() || b->GetSex() != RE::SEX::kFemale || !a->Get3D(false)) continue;
                if (a->GetPosition().GetDistance(pc->GetPosition()) > 800.f) continue;
                if (PpbApi::IsExcludedActor(a)) continue;
                PpbPelvis::HisOpeningOut ho;
                const int                k = PpbPelvis::HisOpening(a->GetFormID(), base, g_oc.tip, PpbPelvis::kWasHers, ho);
                if (k == 0 || k == 1) {
                    if (ho.crossU < bestX) { bestX = ho.crossU; word = k == 0 ? "vagina" : "anus"; o_her = a->GetFormID(); }
                } else if (!word && TouchSurface::MouthStageOf(a, g_oc.tip) >= 1) {
                    word  = "mouth";
                    o_her = a->GetFormID();
                }
            }
            return word;
        }

        OCumState::InAt OCumDeepNow(RE::FormID a_her, const char* a_word) {
            OCumState::InAt o;
            if (!a_her || !a_word) return o;
            o.stage = 1;
            if (std::strcmp(a_word, "mouth") == 0) {
                if (auto* a = RE::TESForm::LookupByID<RE::Actor>(a_her)) o.stage = std::clamp(TouchSurface::MouthStageOf(a, g_oc.tip), 1, 2);
                return o;
            }
            const int        op = std::strcmp(a_word, "anus") == 0 ? 1 : 0;
            PpbPelvis::Depth d;
            if (PpbPelvis::NowDepth(a_her, d)) {
                const auto& y = d.by[op][0];
                o.stage       = std::clamp(static_cast<int>(y.level), 1, op ? 2 : 3);
                o.pct         = y.level && y.pct > 0.f ? static_cast<int>((std::min)(y.pct, 255.f)) : 0;
            }
            return o;
        }
        void OCumSpurt(const Rig& pr, std::uint64_t a_now) {
            const int i = g_oc.next;
            g_oc.book.Lost(i);
            if (!OCumTipNow(pr)) {
                if (LogOn()) logger::info("HSHL FIRE SPURT {}: skipped - your shaft's tip not read [hsOCum 1]", i);
                return;
            }
            std::uniform_real_distribution<float> sp(-40.f, 40.f), up(-10.f, 10.f);
            std::uniform_int_distribution<int>    var(1, 4);
            float o[3], a[3];
            for (int c = 0; c < 3; ++c) o[c] = g_oc.tip[c] + g_oc.dir[c] * OCumTipU();
            a[0] = o[0] + g_oc.dir[0] * 200.f + sp(g_oc.rng);
            a[1] = o[1] + g_oc.dir[1] * 200.f + sp(g_oc.rng);
            a[2] = o[2] + g_oc.dir[2] * 200.f + up(g_oc.rng) - (static_cast<float>(i) / static_cast<float>(g_oc.numSpurts) - 0.5f) * 180.f;
            const int v = var(g_oc.rng);

            float nearU = 0.f;
            if (const int no = OCumSpurtNo(o, nearU)) {
                if (g_oc.noFire != g_oc.fireN && LogOn())
                    logger::info("HSHL FIRE #{}: NO drop let out - {} person(s) not read as an adult stand where a drop could reach (its own max range: {}), the nearest {:.0f} u from your tip; the count, "
                                 "the event and the end of the fire as always [the age guard]", g_oc.fireN, no, OCumRangeU() > 0.f ? fmt::format("{:.0f} u", OCumRangeU()) : std::string("not read = everywhere"), nearU);
                g_oc.noFire = g_oc.fireN;
                g_oc.book.Held(i);
                return;
            }
            auto*     vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
            bool      q  = false;
            if (vm && g_oc.checked > 0) {
                RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb(new OCumAnswer(g_oc.placed, g_oc.refused));
                auto* args = RE::MakeFunctionArguments(static_cast<float>(o[0]), static_cast<float>(o[1]), static_cast<float>(o[2]), static_cast<float>(a[0]), static_cast<float>(a[1]),
                                                       static_cast<float>(a[2]), static_cast<std::int32_t>(v));
                q = vm->DispatchStaticCall("PPB_OCumFire", "Spurt", args, cb);
                delete args;
            }
            std::memcpy(g_oc.lastO, o, sizeof(o));
            g_oc.lastSpurtMs = a_now;
            if (g_oc.book.open && q) {
                RE::FormID        her = 0;
                const char* const in  = OCumInsideOf(pr, her);
                g_oc.book.Out(i, her, in);
                if (g_oc.book.Is(i)) {
                    const float w[3] = { a[0] - o[0], a[1] - o[1], a[2] - o[2] }, wl = Len3(w);
                    for (int c = 0; c < 3; ++c) g_oc.aim[i][c] = wl > 1e-3f ? w[c] / wl : 0.f;
                }
                if (g_oc.book.Is(i)) g_oc.inAt[i] = OCumDeepNow(her, in);
            }
            if (LogOn())
                logger::info("HSHL FIRE SPURT {} / {}: from ({:.1f} {:.1f} {:.1f}) = your shaft's tip + {:.1f} u along it, aimed at ({:.1f} {:.1f} {:.1f}), OCum's spell V{} | dispatched to "
                             "PPB_OCumFire.Spurt: {} | {} ms after the fire | the script's answers so far: placed {}, refused {} [hsOCum 1, hsOCumTipU {:.1f}]", i, g_oc.numSpurts - 1, o[0],
                             o[1], o[2], OCumTipU(), a[0], a[1], a[2], v, q ? "queued" : "NOT queued", a_now - g_oc.t0, g_oc.placed->load(std::memory_order_relaxed),
                             g_oc.refused->load(std::memory_order_relaxed), OCumTipU());
        }

        namespace CH = CumHitRule;
        struct OCumHerRec { RE::FormID id{ 0 }; std::string name; int c0{ 0 }, cn{ 0 }; };
        std::vector<CH::Cap>       g_ocCaps;
        std::vector<OCumHerRec>    g_ocHer;
        std::uint64_t              g_ocArmFire{ 0 };
        std::mutex                 g_ocStopMx;
        std::vector<std::uint32_t> g_ocStopQ;
        std::atomic<int>           g_ocStopN{ 0 };
        std::atomic<std::uint32_t> g_ocProjIds[4]{};
        std::atomic<int>           g_ocStopKilled{ 0 }, g_ocStopGone{ 0 };
        std::shared_ptr<std::atomic<int>> g_ocSplashOk = std::make_shared<std::atomic<int>>(0), g_ocSplashNo = std::make_shared<std::atomic<int>>(0);
        const char* OCumWcName(int a_part) {
            switch (a_part) {
            case CH::kHead: return "head (World Collider 19)";
            case CH::kUpper: return "upper body (World Collider 20)";
            case CH::kSpine1: return "torso - Spine1 (World Collider 21)";
            case CH::kSpine0: return "waist - Spine0 (World Collider 21)";
            case CH::kPelvis: return "pelvis (World Collider 21)";
            case CH::kNeck: return "neck (World Collider 22)";
            case CH::kBreastR: return "right breast (World Collider 25)";
            case CH::kBreastL: return "left breast (World Collider 25)";
            case CH::kArm: return "arm (her limb World Collider)";
            case CH::kLeg: return "leg (her limb World Collider)";
            case CH::kFoot: return "foot (her limb World Collider)";
            default: return "?";
            }
        }

        int OCumCapsOf(void* a_hk, const PpbBreast::Softbody::CopyHostPose* a_ps, int a_part) {
            static E::ShapeRead sr;
            if (!a_hk || !a_ps || !E::ReadShapeLocal(a_hk, sr) || sr.kind != 2) return 0;
            int n = 0;
            for (int c = 0; c < sr.n && c < E::kMaxListChildren; ++c) {
                CH::Cap cp;
                float   wa[3], wb[3];
                E::MulVec(a_ps->R, sr.a[c], wa);
                E::MulVec(a_ps->R, sr.b[c], wb);
                for (int q = 0; q < 3; ++q) { cp.a[q] = (wa[q] + a_ps->P[q]) * kH2S; cp.b[q] = (wb[q] + a_ps->P[q]) * kH2S; }
                cp.r    = sr.r[c] * kH2S;
                cp.part = a_part;
                if (!CH::Fin3(cp.a) || !CH::Fin3(cp.b) || !(cp.r > 0.f) || !std::isfinite(cp.r)) continue;
                g_ocCaps.push_back(cp);
                ++n;
            }
            return n;
        }

        void OCumGather() {
            g_ocCaps.clear();
            g_ocHer.clear();
            auto* pl = RE::ProcessLists::GetSingleton();
            auto* pc = RE::PlayerCharacter::GetSingleton();
            if (!pl || !pc) return;
            for (auto& h : pl->highActorHandles) {
                auto  ap = h.get();
                auto* a  = ap.get();
                auto* b  = a ? a->GetActorBase() : nullptr;
                if (!a || !b || a->IsPlayerRef() || b->GetSex() != RE::SEX::kFemale || !a->Get3D(false)) continue;
                if (a->GetPosition().GetDistance(pc->GetPosition()) > 800.f) continue;
                if (PpbApi::IsExcludedActor(a)) continue;
                const RE::FormID id = a->GetFormID();
                void*            hk[5]{};
                std::uint32_t    gen = 0;
                if (!WcBody::TemplatesReady(id, nullptr) || WcBody::BodiesOf(id, hk, &gen) != 5) continue;
                OCumHerRec hr;
                hr.id   = id;
                hr.name = a->GetName() ? a->GetName() : "";
                hr.c0   = static_cast<int>(g_ocCaps.size());
                for (int k = 0; k < 5; ++k) OCumCapsOf(hk[k], WcBody::PoseOf(id, k), k);
                OCumCapsOf(WcBody::NeckBodyOf(id), WcBody::PoseOf(id, 5), CH::kNeck);
                if (WcBody::HasBreastRows(a))
                    for (int s = 0; s < 2; ++s) {
                        float       bA[3][3], bB[3][3], bR[3], wA[3][3], wB[3][3], wR[3];
                        std::string why, how;
                        const int   nr = WcBody::BreastRowsOf(a, s == 0 ? 'R' : 'L', bA, bB, bR, wA, wB, wR, &why, &how);
                        for (int q = 0; q < nr && q < 3; ++q) {
                            CH::Cap cp;
                            for (int c = 0; c < 3; ++c) { cp.a[c] = wA[q][c]; cp.b[c] = wB[q][c]; }
                            cp.r    = wR[q];
                            cp.part = s == 0 ? CH::kBreastR : CH::kBreastL;
                            if (CH::Fin3(cp.a) && CH::Fin3(cp.b) && cp.r > 0.f && std::isfinite(cp.r)) g_ocCaps.push_back(cp);
                        }
                    }
                WcBody::LimbOffer lo[WcBody::kLimbOffersMax]{};
                const int         nl = WcBody::LimbsOf(id, lo, WcBody::kLimbOffersMax);
                for (int q = 0; q < nl && q < WcBody::kLimbOffersMax; ++q)
                    OCumCapsOf(lo[q].hk, lo[q].pose, lo[q].region == 4u ? CH::kArm : lo[q].region == 6u ? CH::kFoot : CH::kLeg);
                hr.cn = static_cast<int>(g_ocCaps.size()) - hr.c0;
                if (hr.cn > 0) g_ocHer.push_back(std::move(hr));
            }
        }
        int OCumHerOf(int a_ci) {
            for (int h = 0; h < static_cast<int>(g_ocHer.size()); ++h)
                if (a_ci >= g_ocHer[h].c0 && a_ci < g_ocHer[h].c0 + g_ocHer[h].cn) return h;
            return -1;
        }

        bool OCumNodeMean(RE::NiAVObject* a_root, const char* const* a_names, int a_n, float a_o[3]) {
            int   k = 0;
            float s[3]{};
            for (int i = 0; i < a_n && a_root; ++i)
                if (auto* nd = a_root->GetObjectByName(RE::BSFixedString(a_names[i]))) {
                    s[0] += nd->world.translate.x; s[1] += nd->world.translate.y; s[2] += nd->world.translate.z;
                    ++k;
                }
            if (k == 0) return false;
            for (int c = 0; c < 3; ++c) a_o[c] = s[c] / static_cast<float>(k);
            return CH::Fin3(a_o);
        }
        bool OCumPoint(RE::NiAVObject* a_root, const char* const* a_first, int a_n, const char* a_else, float a_o[3]) {
            return OCumNodeMean(a_root, a_first, a_n, a_o) || OCumNodeMean(a_root, &a_else, 1, a_o);
        }

        bool OCumMouth(RE::Actor* a_her, RE::NiAVObject* a_root, float a_o[3]) {
            const CapsuleDescriptor::FamilyDesc*  f     = a_her ? CapsuleDescriptor::NewFamilyOf(a_her) : nullptr;
            const auto*                           npc   = a_her ? a_her->GetActorBase() : nullptr;
            bool                                  nodes = false;
            if (npc && a_root && MouthShift::OnHeadFor(CapsuleDescriptor::PeekFamilyOf(a_her), npc->IsFemale()))
                if (const auto* hd = a_root->GetObjectByName(RE::BSFixedString("NPC Head [Head]"))) {
                    const auto& w = hd->world;
                    float       R[9];
                    const float t[3] = { w.translate.x, w.translate.y, w.translate.z };
                    for (int i = 0; i < 3; ++i)
                        for (int j = 0; j < 3; ++j) R[3 * i + j] = w.rotate.entry[i][j];
                    nodes = MouthShift::OnHead(R, t, w.scale, a_o);
                }
            const CapsuleDescriptor::PartDesc*    part  = nullptr;
            const CapsuleDescriptor::PartCapsule* her   = MouthShift::EntranceOf(f, &part);
            if (!her || !part) return nodes;
            if (!nodes) {
                int   slot = -1, child = -1;
                float ea[3], eb[3], er = 0.f;
                if (!CapsuleDescriptor::PartAddress(f, part, static_cast<int>(her - part->caps), slot, child) || !BodyPartSurface::ReadAddressU(a_her, f, slot, false, child, ea, eb, &er))
                    return false;
                MouthShift::Mid(ea, eb, a_o);
                return CH::Fin3(a_o);
            }
            float d[3];
            if (!MouthShift::DeltaOf(f, CapsuleDescriptor::DescOfFamily(MouthShift::RefOf(f->sex)), d) || MouthShift::Zero(d)) return nodes;
            float p[3], R[9];
            if (!GrabDiag::SlotBodyPoseU(a_her, part->carrierSlot, p, R)) return nodes;
            const float s = GrabDiag::CapsuleScaleOf(a_her);
            float       n[3];
            std::memcpy(n, a_o, sizeof n);
            MouthShift::Apply(n, R, d, s > 0.f ? s : 1.f, a_o);
            return true;
        }

        struct LayerAsk {
            RE::FormID    id{ 0 };
            const void*   root{ nullptr };
            int           tries{ 0 };
            bool          open{ false };
            std::uint64_t ms{ 0 };
            std::shared_ptr<std::atomic<int>> ans;
        };
        std::vector<LayerAsk> g_ocLay;
        int                   g_ocLayOpen{ 0 };
        class LayerAnswer final : public RE::BSScript::IStackCallbackFunctor {
        public:
            explicit LayerAnswer(std::shared_ptr<std::atomic<int>> a_to) : _to(std::move(a_to)) {}
            void operator()(RE::BSScript::Variable a_v) override { _to->store(a_v.IsInt() ? static_cast<int>(a_v.GetSInt()) : -1, std::memory_order_release); }
            void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}
        private:
            std::shared_ptr<std::atomic<int>> _to;
        };
        bool LayerStands(RE::NiAVObject* a_root, const char* a_name) { return a_root && a_root->GetObjectByName(RE::BSFixedString(a_name)) != nullptr; }
        bool LayerMay(RE::Actor* a_her) {
            auto* const pc = RE::PlayerCharacter::GetSingleton();
            return a_her && pc && !PpbApi::IsExcludedActor(a_her) && !PpbApi::IsExcludedActor(pc);
        }
        bool LayerSend(RE::BSScript::Internal::VirtualMachine* a_vm, RE::Actor* a_her, LayerAsk& l, bool a_again) {
            l.ans = std::make_shared<std::atomic<int>>(-9);
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb(new LayerAnswer(l.ans));
            auto*      args = RE::MakeFunctionArguments(static_cast<RE::Actor*>(a_her), static_cast<bool>(a_again));
            const bool q    = a_vm->DispatchStaticCall("PPB_OCumMarks", "Layers", args, cb);
            delete args;
            l.ms = NowMs();
            if (q) ++l.tries;
            if (q && !l.open) { l.open = true; ++g_ocLayOpen; }
            return q;
        }
        const char* OCumLayers(RE::BSScript::Internal::VirtualMachine* a_vm, RE::Actor* a_her) {
            auto* const root = a_her ? a_her->Get3D(false) : nullptr;
            if (!root || !LayerMay(a_her)) return "not asked for";
            if (LayerStands(root, "Body [Ovl0]")) return "stand on her";
            if (!ScriptInstalled(a_vm, "NiOverride")) return "none: RaceMenu's script NiOverride is not installed";
            if (!ScriptInstalled(a_vm, "PPB_OCumMarks")) return "none: PPB's script PPB_OCumMarks is not installed";
            LayerAsk* l = nullptr;
            for (auto& x : g_ocLay) if (x.id == a_her->GetFormID()) l = &x;
            if (l && (l->open || l->root == root)) return "asked for already";
            if (!l) { g_ocLay.push_back(LayerAsk{}); l = &g_ocLay.back(); l->id = a_her->GetFormID(); }
            l->root    = root;
            l->tries   = 0;
            const bool q = LayerSend(a_vm, a_her, *l, false);
            if (!q) l->root = nullptr;
            if (LogOn())
                logger::info("HSHL CUMLAYERS {:08X} '{}': no skin layer of RaceMenu's stands on her - asked for before OCum's first mark: PPB_OCumMarks.Layers {} [hsOCumMarks 1]", l->id, a_her->GetName() ? a_her->GetName() : "",
                             q ? "queued" : "NOT queued");
            return q ? "asked for now" : "NOT asked for (the script call was not taken)";
        }
        void OCumLayersTick() {
            for (auto& l : g_ocLay) {
                if (!l.open) continue;
                const int an = l.ans->load(std::memory_order_acquire);
                if (an == -9) continue;
                l.open = false;
                --g_ocLayOpen;
                auto* const a    = RE::TESForm::LookupByID<RE::Actor>(l.id);
                auto* const root = a ? a->Get3D(false) : nullptr;
                const bool  body = LayerStands(root, "Body [Ovl0]"), face = LayerStands(root, "Face [Ovl0]");
                const char* nm   = a && a->GetName() ? a->GetName() : "";
                if (body) {
                    l.root = root;
                    if (LogOn()) logger::info("HSHL CUMLAYERS {:08X} '{}': they stand on her body{} {} ms after the {} asking: OCum's marks show [hsOCumMarks 1]", l.id, nm, face ? " and her face" : "", NowMs() - l.ms, l.tries > 1 ? "second" : "first");
                    continue;
                }
                const bool bare = a && root && !a->GetWornArmor(RE::BGSBipedObjectForm::BipedObjectSlot::kBody);
                auto*      vm   = RE::BSScript::Internal::VirtualMachine::GetSingleton();
                if (bare && an >= 0 && l.tries == 1 && vm && OCumMarksOn() && LayerMay(a) && LayerSend(vm, a, l, true)) {
                    l.root = root;
                    if (LogOn()) logger::info("HSHL CUMLAYERS {:08X} '{}': none on her body yet though nothing covers it (the script said {}) - asked for once more [hsOCumMarks 1]", l.id, nm, an);
                    continue;
                }
                if (an < 0 || !root) l.root = nullptr;
                if (LogOn())
                    logger::info("HSHL CUMLAYERS {:08X} '{}': none on her body{} (the script said {}) - {} [hsOCumMarks 1]", l.id, nm, face ? ", her face has them" : "", an,
                                 !root ? "she is not loaded: asked for again at the next mark" : bare ? "OCum's marks will not show on her body" : "she is dressed there: RaceMenu puts them on, with her marks, when her skin shows");
            }
        }

        std::string OCumMarks(RE::Actor* a_her, const char* a_area) {
            if (!OCumMarksOn()) return "off (hsOCumMarks 0)";
            if (!a_area || !*a_area) return "OCum has no mark for this part (the splash only)";
            auto* dh = RE::TESDataHandler::GetSingleton();
            auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
            auto* pc = RE::PlayerCharacter::GetSingleton();
            auto* qu = dh ? dh->LookupForm<RE::TESQuest>(0xF38, "OCum.esp") : nullptr;
            if (!a_her || !vm || !pc || !qu) return "NOT asked: OCum's OCumMaleQuest (0xF38) not found";
            if (!ScriptInstalled(vm, "OCumMaleScript")) return "NOT asked: OCum's OCumMaleScript is not installed";
            auto*              policy = vm->GetObjectHandlePolicy();
            const RE::VMHandle hd     = policy ? policy->GetHandleForObject(qu->GetFormType(), qu) : 0;
            if (!policy || hd == policy->EmptyHandle()) return "NOT asked: OCumMaleQuest has no script handle";
            if (!LayerMay(a_her)) return "NOT asked: somebody is not read as an adult now [the age guard]";
            const char* const lay = OCumLayers(vm, a_her);
            const int ns        = g_oc.numSpurts - 1;
            const int intensity = ns <= 3 ? 1 : (ns <= 5 ? 2 : 3);
            auto*     args      = RE::MakeFunctionArguments(static_cast<RE::Actor*>(pc), static_cast<RE::Actor*>(a_her), RE::BSFixedString(a_area), static_cast<std::int32_t>(intensity),
                                                            1.0f, RE::BSFixedString(""), static_cast<std::int32_t>(0));
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
            const bool q = vm->DispatchMethodCall(hd, "OCumMaleScript", "ApplyCum", args, cb);
            delete args;
            return fmt::format("OCum's ApplyCum(you, her, '{}', intensity {}, 1 ml, ThreadID 0) {}, RaceMenu's layers: {}", a_area, intensity, q ? "queued" : "NOT queued", lay);
        }

        bool ScriptHasGlobal(RE::BSScript::Internal::VirtualMachine* a_vm, const char* a_class, const char* a_fn) {
            static std::unordered_map<std::string, bool> s_known;
            const std::string key = std::string(a_class) + "." + a_fn;
            if (const auto it = s_known.find(key); it != s_known.end()) return it->second;
            if (!a_vm || !ScriptInstalled(a_vm, a_class)) return false;
            RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> ti;
            bool ok = a_vm->GetScriptObjectType1(RE::BSFixedString(a_class), ti) && ti;
            if (ok) {
                ok              = false;
                const auto* it  = ti->GetGlobalFuncIter();
                for (std::uint32_t i = 0; it && i < ti->GetNumGlobalFuncs() && !ok; ++i) ok = it[i].func && it[i].func->GetName() == RE::BSFixedString(a_fn);
            }
            s_known.emplace(key, ok);
            if (!ok) logger::info("HSHL: PPB's script {} has no function {} (an older PPB_OCumFire.pex) - PPB never calls it", a_class, a_fn);
            return ok;
        }

        std::string OCumSplash(const float a_hit[3], const float a_dir[3]) {
            if (!OCumSplashOn()) return "off (hsOCumSplash 0)";
            if (float nearU = 0.f; OCumSpurtNo(a_hit, nearU)) return "NOT asked: somebody not read as an adult stands where a drop could reach";
            auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
            if (!vm || !ScriptHasGlobal(vm, "PPB_OCumFire", "Splash")) return "NOT asked: PPB_OCumFire.Splash is not installed";
            float o[3];
            for (int c = 0; c < 3; ++c) o[c] = a_hit[c] - a_dir[c] * 4.f;
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb(new OCumAnswer(g_ocSplashOk, g_ocSplashNo));
            auto*      args = RE::MakeFunctionArguments(static_cast<float>(o[0]), static_cast<float>(o[1]), static_cast<float>(o[2]), static_cast<float>(a_dir[0]),
                                                       static_cast<float>(a_dir[1]), static_cast<float>(a_dir[2]), 24.f);
            const bool q    = vm->DispatchStaticCall("PPB_OCumFire", "Splash", args, cb);
            delete args;
            return fmt::format("PPB_OCumFire.Splash from ({:.1f} {:.1f} {:.1f}) {} (the engine's answers so far: placed {}, none {})", o[0], o[1], o[2], q ? "queued" : "NOT queued",
                               g_ocSplashOk->load(std::memory_order_relaxed), g_ocSplashNo->load(std::memory_order_relaxed));
        }

        bool OCumMayName(RE::FormID a_id) {
            auto* a = a_id ? RE::TESForm::LookupByID<RE::Actor>(a_id) : nullptr;
            return a && !PpbApi::IsExcludedActor(a);
        }

        bool OCumFront(RE::FormID a_her, int a_part, const float a_hit[3], const float a_axis[3], bool a_else) {
            if (a_part < 0 || a_part > 4) return a_else;
            const auto* ps = WcBody::PoseOf(a_her, a_part);
            if (!ps) return a_else;
            float f[3];
            E::MulVec(ps->R, CH::kFwd[a_part], f);
            return CH::Fin3(f) ? CH::Front(a_hit, a_axis, f) : a_else;
        }

        char OCumSide(RE::NiAVObject* a_root, int a_part, int a_spot, const float a_hit[3], bool& o_lower) {
            o_lower = false;
            if (a_part == CH::kBreastR || a_part == CH::kBreastL) return a_part == CH::kBreastR ? 'R' : 'L';
            if (CH::EyeShuts(a_spot)) return a_spot == CH::kSpotEye0 ? 'R' : 'L';
            if (a_part != CH::kArm && a_part != CH::kLeg && a_part != CH::kFoot) return 'C';
            static const char* const kBone[2][2][3] = { { { "NPC R UpperArm [RUar]", "NPC R Forearm [RLar]", "NPC R Hand [RHnd]" }, { "NPC L UpperArm [LUar]", "NPC L Forearm [LLar]", "NPC L Hand [LHnd]" } },
                                                        { { "NPC R Thigh [RThg]", "NPC R Calf [RClf]", "NPC R Foot [Rft ]" }, { "NPC L Thigh [LThg]", "NPC L Calf [LClf]", "NPC L Foot [Lft ]" } } };
            const int g    = a_part == CH::kArm ? 0 : 1;
            char      side = 'C';
            float     best = 1e30f;
            for (int s = 0; s < 2; ++s) {
                float n[3][3], q[3];
                if (!OCumNodeMean(a_root, &kBone[g][s][0], 1, n[0]) || !OCumNodeMean(a_root, &kBone[g][s][1], 1, n[1]) || !OCumNodeMean(a_root, &kBone[g][s][2], 1, n[2])) continue;
                const float up = CH::PtSeg2(a_hit, n[0], n[1], q), lo = CH::PtSeg2(a_hit, n[1], n[2], q);
                const float d2 = (std::min)(up, lo);
                if (!(d2 < best)) continue;
                best    = d2;
                side    = s == 0 ? 'R' : 'L';
                o_lower = lo < up;
            }
            return side;
        }

        std::string OCumSayHit(const OCumState::Drop& d, RE::Actor* a_her, const char* a_word, char a_side, bool a_lower, bool a_inside, const float* a_atU) {
            if (d.fire != g_oc.book.fire || !g_oc.book.open) return "not told: its climax' end was told before this drop came down";
            if (g_oc.book.Told(d.spurt)) return "not told: a second drop of a spurt that is told";
            g_oc.book.Land(d.spurt, a_her->GetFormID(), a_word, a_side, a_inside);

            PpbApi::FluidLanding fl;
            fl.area   = TouchBook::Numbers(a_word, a_inside, a_lower).area;
            fl.side   = a_side;
            fl.inside = a_inside;
            fl.eye    = std::strcmp(a_word, "eye") == 0;
            if (a_inside && g_oc.book.Is(d.spurt)) { fl.stage = g_oc.inAt[d.spurt].stage; fl.pct = g_oc.inAt[d.spurt].pct; }
            fl.atU    = a_inside ? nullptr : a_atU;
            fl.fire   = d.fire;
            fl.spurt  = d.spurt;
            const char* const said = PpbApi::NoteFluid(a_her, fl);
            const std::string tail = said ? fmt::format(" | the touch API: {}", said) : std::string();
            if (!OCumEventsOn()) return "off (hsOCumEvents 0)" + tail;
            const std::string t = TouchBook::HitText(a_word, a_side, a_lower, d.spurt, d.fire, a_inside);
            return fmt::format("PPB_CumHit '{}' {}{}", t, PpbApi::SendAdult("PPB_CumHit", t, static_cast<float>(d.spurt), a_her) ? "sent" : "NOT sent (the adult gate, or no event source)", tail);
        }

        void OCumInside(OCumState::Drop& d, RE::FormID a_her, const char* a_word, std::uint64_t a_now) {
            auto* a  = RE::TESForm::LookupByID<RE::Actor>(a_her);
            auto* pc = RE::PlayerCharacter::GetSingleton();
            if (!a || !pc || PpbApi::IsExcludedActor(a) || PpbApi::IsExcludedActor(pc)) return;
            d.hit                 = true;
            const bool        mo  = std::strcmp(a_word, "mouth") == 0;
            const char* const ar  = std::strcmp(a_word, "anus") == 0 ? "rectum" : a_word;
            std::string       stop = "it ends here for PPB";
            if (OCumStopOn()) {
                for (int k = 0; k < 4; ++k) g_ocProjIds[k].store(g_oc.proj[k], std::memory_order_relaxed);
                std::lock_guard<std::mutex> lk(g_ocStopMx);
                g_ocStopQ.push_back(d.id);
                g_ocStopN.store(static_cast<int>(g_ocStopQ.size()), std::memory_order_relaxed);
                stop += " + the game's drop ended at the next movement seat (Projectile::Kill)";
            }
            if (mo && OCumMouthS() > 0.f) NpcFinger::CumMouth(a_her, OCumMouthOpen(), OCumMouthS(), OCumMouthCloseS(), OCumMouthJawOn());
            const std::string ev    = OCumSayHit(d, a, a_word, 'C', false, true, nullptr);
            const std::string marks = OCumMarks(a, ar);
            if (LogOn())
                logger::info("HSHL CUMHIT {:08X} '{}': your drop {:08X} (spurt {} of fire #{}) was let out INSIDE her {} - {} ms after the last spurt | {} | OCum's area '{}' | {} | {} | marks: {} [hsOCumBook 1]",
                             a_her, a->GetName() ? a->GetName() : "", d.id, d.spurt, d.fire, a_word, a_now - g_oc.lastSpurtMs, stop, ar, mo ? "her mouth open as for a hit in it" : "none", ev, marks);
        }
        void OCumBorn(OCumState::Drop& d, std::uint64_t a_now) {
            d.fire = g_oc.fireN;
            int i  = g_oc.book.Born();
            if (i <= 0) i = g_oc.book.Newest();
            if (i <= 0) return;
            d.spurt                  = i;
            const TouchBook::Spurt& s = g_oc.book.s[i];
            if (s.inWord && s.in) OCumInside(d, s.in, s.inWord, a_now);
        }
        void OCumGone(const OCumState::Drop& d) {
            if (!g_oc.book.open || d.hit || d.fire != g_oc.book.fire) return;
            if (!d.past && OCumMayName(d.hitForm)) g_oc.book.Gone(d.spurt, d.hitForm, "body");
            else g_oc.book.Gone(d.spurt, 0, "ground");
        }
        void OCumBookEnd(const char* a_why) {
            TouchBook::Book& b = g_oc.book;
            if (!b.open) return;
            int               n    = 0;
            const bool        held = std::strcmp(a_why, "held") == 0;
            const std::string list = held ? std::string() : b.List([](std::uint32_t a_id) { return OCumMayName(a_id); }, n);
            const std::string t    = TouchBook::DoneText(b.fire, a_why, b.planned, list);
            b.open                 = false;
            if (!OCumEventsOn()) return;
            const bool ok = PpbApi::SendAdult("PPB_CumDone", t, static_cast<float>(n), RE::PlayerCharacter::GetSingleton());
            if (LogOn()) logger::info("HSHL EVENT PPB_CumDone '{}' {} [hsOCumBook 1]", t, ok ? "sent" : "NOT sent (the adult gate, or no event source)");
        }
        void OCumBookBegin(const Rig* pr) {
            g_oc.fireDue = false;
            OCumBookEnd(g_oc.book.HeldSoFar() ? "held" : "done");
            RE::FormID        her = 0;
            const char* const in  = pr && OCumTipNow(*pr) ? OCumInsideOf(*pr, her) : nullptr;
            g_oc.book.Open(g_oc.fireN, g_oc.numSpurts - 1);
            if (!OCumEventsOn()) return;
            const std::string t  = TouchBook::FireText(g_oc.fireHand, in, her, g_oc.fireN);
            const bool        ok = PpbApi::SendAdult("PPB_CumFire", t, static_cast<float>(g_oc.numSpurts - 1), RE::PlayerCharacter::GetSingleton());
            if (LogOn()) logger::info("HSHL EVENT PPB_CumFire '{}' ({} spurt(s)) {} [hsOCumBook 1]", t, g_oc.numSpurts - 1, ok ? "sent" : "NOT sent (the adult gate, or no event source)");
        }
        void OCumBookTick(std::uint64_t a_now) {
            const TouchBook::Book& b = g_oc.book;
            if (!b.open || g_oc.burst) return;
            bool flies = b.Waits();
            for (const auto& d : g_oc.drops) flies = flies || (d.fire == b.fire && !d.hit);
            if (b.NoneLetOut()) OCumBookEnd("held");
            else if (!flies || (a_now - g_oc.lastSpurtMs >= 4000 && g_oc.drops.empty())) OCumBookEnd(b.Tried() ? "done" : "gone");
        }
        void OCumBookCut() {
            if (!g_oc.book.open) return;
            for (const auto& r : g_rigs)
                if (r.used && r.built && r.player && !r.pcw) return;
            auto* pc = RE::PlayerCharacter::GetSingleton();
            OCumBookEnd(!pc || !pc->Get3D(false) ? "gone" : SceneGate::PlayerStandsDown() ? "scene" : !GenitalProbe::IsExposed(pc) ? "covered" : "gone");
        }

        void OCumHitNow(OCumState::Drop& d, int a_ci, int a_hi, const float a_hit[3], const float a_axis[3], const float a_q0[3], float a_pathU, bool a_carried, float a_fromAxisU,
                        std::uint64_t a_now, float a_missU = -1.f) {
            d.hit = true;
            if (a_ci < 0 || a_ci >= static_cast<int>(g_ocCaps.size()) || a_hi < 0 || a_hi >= static_cast<int>(g_ocHer.size())) return;
            const CH::Cap      c  = g_ocCaps[a_ci];
            const OCumHerRec&  hr = g_ocHer[a_hi];
            auto*              a  = RE::TESForm::LookupByID<RE::Actor>(hr.id);
            RE::NiAVObject*    root = a ? a->Get3D(false) : nullptr;
            float              fwd[3] = { 0.f, 1.f, 0.f };
            if (a) {
                const float z = a->GetAngleZ();
                fwd[0]        = std::sin(z);
                fwd[1]        = std::cos(z);
            }
            const bool heading = CH::Front(a_hit, a_axis, fwd);
            const bool front   = OCumBookOn() ? OCumFront(hr.id, c.part, a_hit, a_axis, heading) : heading;
            int        spot  = CH::kSpotNone;
            float      spotD = -1.f;

            float                    eye[2][3], mouth[3];
            const bool               eyeOk = a && EyeTouch::EyeCentres(a, eye);
            const bool               mOk = OCumMouth(a, root, mouth);

            const float        e1[3] = { a_hit[0] + d.dir[0] * 3.f, a_hit[1] + d.dir[1] * 3.f, a_hit[2] + d.dir[2] * 3.f };
            const float* const qEnd  = CH::Fin3(e1) ? e1 : a_hit;
            if (c.part == CH::kHead && a) {
                spot = CH::FaceSpot(a_q0, qEnd, eye, eyeOk, mouth, mOk, OCumEyeU(), OCumMouthU(), &spotD);
            } else if (c.part == CH::kPelvis && root) {
                static const char* const kVag[2]  = { "NPC L Pussy0", "NPC R Pussy0" };
                static const char* const kAnus[1] = { "NPC Anus0" };
                float                    p[3];
                if (front ? OCumPoint(root, kVag, 2, "Clitoral1", p) : OCumPoint(root, kAnus, 1, "NPC RT Anus2", p))
                    if (CH::Near(a_hit, p, OCumOrificeU())) spot = front ? CH::kSpotVagina : CH::kSpotAnus;
            } else if (c.part == CH::kArm && root) {
                static const char* const kFore[2] = { "NPC R Forearm [RLar]", "NPC L Forearm [LLar]" }, *const kHand[2] = { "NPC R Hand [RHnd]", "NPC L Hand [LHnd]" };
                float                    fo[3], ha[3], bestD2 = 1e30f;
                for (int s = 0; s < 2; ++s) {
                    float f[3], hh[3];
                    if (!OCumNodeMean(root, &kFore[s], 1, f) || !OCumNodeMean(root, &kHand[s], 1, hh)) continue;
                    const float e[3] = { a_hit[0] - hh[0], a_hit[1] - hh[1], a_hit[2] - hh[2] };
                    if (const float d2 = CH::Dot(e, e); d2 < bestD2) { bestD2 = d2; std::memcpy(fo, f, sizeof f); std::memcpy(ha, hh, sizeof hh); }
                }
                if (bestD2 < 1e29f && CH::PastAlong(a_hit, fo, ha, 0.85f)) spot = CH::kSpotHand;
            }
            const char* area = OCumBookOn() ? CH::Mark(c.part, front, spot) : CH::Area(c.part, front, spot);

            const int   told = CH::SpotToTell(spot, spot == CH::kSpotVagina && DressGate::TouchDark(a, DressGate::kVaginal), spot == CH::kSpotAnus && DressGate::TouchDark(a, DressGate::kAnal));
            const char* word = OCumBookOn() ? CH::Word(c.part, front, told) : CH::Name(c.part, front, told);

            std::string stop = a_carried ? fmt::format("the game had stopped it on her character capsule {:.1f} u from her axis: PPB carried it {:.1f} u on to her body", a_fromAxisU,
                                                       a_pathU - d.travel)
                                         : "it ends here for PPB";
            if (a_missU >= 0.f) stop += fmt::format(", it crossed none of her World Colliders: this one lay nearest, {:.1f} u beside its way (a touch up to {:.0f} u)", a_missU, CH::kNearU);
            if (!a_carried && OCumStopOn()) {
                for (int k = 0; k < 4; ++k) g_ocProjIds[k].store(g_oc.proj[k], std::memory_order_relaxed);
                std::lock_guard<std::mutex> lk(g_ocStopMx);
                g_ocStopQ.push_back(d.id);
                g_ocStopN.store(static_cast<int>(g_ocStopQ.size()), std::memory_order_relaxed);
                stop += " + the game's drop ended at the next movement seat (Projectile::Kill)";
            }

            std::string react = "none";
            const bool  eyeNow   = CH::EyeShuts(spot) && OCumEyeS() > 0.f;
            const bool  mouthNow = CH::MouthOpens(c.part, front, spot, OCumMouthFaceOn()) && OCumMouthS() > 0.f;
            if (eyeNow) {
                EyeTouch::CumEye(hr.id, spot == CH::kSpotEye0 ? 0 : 1, OCumEyeS());
                react = fmt::format("her eye {} shut {:.1f} s ({:.1f} u from it)", spot == CH::kSpotEye0 ? 0 : 1, OCumEyeS(), spotD);
            }
            if (mouthNow) {
                NpcFinger::CumMouth(hr.id, OCumMouthOpen(), OCumMouthS(), OCumMouthCloseS(), OCumMouthJawOn());
                const std::string how = fmt::format("{:.2f} for {:.1f} s{}{}", OCumMouthOpen(), OCumMouthS(), OCumMouthJawOn() ? ", lips + jaw like the kiss" : "",
                                                    OCumMouthCloseS() > 0.f ? fmt::format(", then closing over {:.1f} s", OCumMouthCloseS()) : std::string());
                const std::string m   = spot == CH::kSpotMouth ? fmt::format("her mouth open {} ({:.1f} u from it)", how, spotD)
                                                               : fmt::format("her mouth open (any face splash) {} [hsOCumMouthFace 1]", how);
                react = eyeNow ? react + " + " + m : m;
            }

            std::string faceD;
            {
                float dEye = -1.f, dMouth = -1.f;
                int   eyeI = -1;
                CH::FaceDist(a_q0, qEnd, eye, eyeOk, mouth, mOk, &dEye, &eyeI, &dMouth);
                faceD = fmt::format("the drop's path {} her mouth, {} [the spot: an eye within hsOCumEyeU {:.1f}, else the mouth within hsOCumMouthU {:.1f}]",
                                    dMouth >= 0.f ? fmt::format("{:.1f} u from", dMouth) : std::string("- (not read) from"),
                                    eyeI >= 0 ? fmt::format("{:.1f} u from her eye {}", dEye, eyeI) : std::string("- from her eyes (not read)"), OCumEyeU(), OCumMouthU());
            }

            std::string ev = "off (hsOCumEvents 0)";
            if (OCumBookOn() && a) {
                bool       lower = false;
                const char side  = OCumSide(root, c.part, spot, a_hit, lower);
                ev               = OCumSayHit(d, a, word, side, lower, false, a_hit);
            } else
            if (OCumEventsOn() && a) {
                SKSE::ModCallbackEvent me{ "PPB_CumHit", word, static_cast<float>(d.spurt), a };
                if (auto* src = SKSE::GetModCallbackEventSource()) src->SendEvent(&me);
                ev = fmt::format("PPB_CumHit sent ('{}', spurt {})", word, d.spurt);
            }

            const std::string marks  = a ? OCumMarks(a, area) : std::string("NOT asked: she is gone");
            const std::string splash = OCumSplash(a_hit, d.dir);
            if (LogOn())
                logger::info("HSHL CUMHIT {:08X} '{}': your drop {:08X} (spurt {}) {} her {} - {} {} at ({:.1f} {:.1f} {:.1f}) after {:.1f} u in flight, {} ms | {} | {} | OCum's "
                             "area '{}' | {} | {} | marks: {} | splash: {} [hsOCumHit 1, hsOCumMouthFace {}]", hr.id, hr.name, d.id, d.spurt, a_missU >= 0.f ? "ends on" : "meets", word, front ? "front" : "back",
                             OCumWcName(c.part), a_hit[0], a_hit[1], a_hit[2], a_pathU, a_now - d.bornMs, faceD, stop, area, react, ev, marks, splash, OCumMouthFaceOn() ? 1 : 0);
        }

        void OCumCarry(OCumState::Drop& d, std::uint64_t a_now) {
            const float bu = OCumBumperU();
            if (!(bu > 0.f) || g_ocHer.empty()) return;
            int   named = -1;
            float namedD = 0.f;
            if (d.hitForm != 0u && OCumBookOn() && Num(T().apiFluidSource, 1.f) >= 0.5f)
                for (int h = 0; h < static_cast<int>(g_ocHer.size()); ++h)
                    if (g_ocHer[h].id == d.hitForm)
                        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(d.hitForm)) {
                            const float x = a->GetPosition().x - d.last[0], y = a->GetPosition().y - d.last[1];
                            named  = h;
                            namedD = (std::min)(std::sqrt(x * x + y * y), bu);
                        }
            if (!d.velOk) {
                if (named < 0 || d.spurt < 1 || d.spurt > TouchBook::Book::kMax || !(Len3(g_oc.aim[d.spurt]) > 0.5f)) return;
                for (int c = 0; c < 3; ++c) { d.dir[c] = g_oc.aim[d.spurt][c]; d.vel[c] = d.dir[c] * 1000.f; }
            }
            int   best  = -1;
            float bestD = 1e30f;
            for (int h = 0; h < static_cast<int>(g_ocHer.size()); ++h) {
                auto* a = RE::TESForm::LookupByID<RE::Actor>(g_ocHer[h].id);
                if (!a) continue;
                const RE::NiPoint3 p    = a->GetPosition();
                RE::NiAVObject*    root = a->Get3D(false);
                auto*              hn   = root ? root->GetObjectByName(RE::BSFixedString("NPC Head [Head]")) : nullptr;
                const float        top  = hn ? hn->world.translate.z + 15.f : p.z + 160.f;
                float              dd   = 0.f;
                if (CH::AtBumper(d.last, d.dir, p.x, p.y, p.z, top, bu, &dd) && dd < bestD) { bestD = dd; best = h; }
            }
            if (best < 0 || !d.velOk) { best = named; bestD = namedD; }
            if (best < 0) return;
            float g = 0.f;
            for (int k = 0; k < 4; ++k)
                if (d.velOk && d.proj != 0 && d.proj == g_oc.proj[k]) g = g_oc.grav[k] * 686.f;
            const OCumHerRec& hr  = g_ocHer[best];
            const float       len = 2.f * bestD + 4.f;
            float             pathU = 0.f, hit[3], ax[3], q0[3];
            const int         ci = CH::Pass(d.last, d.vel, g, len, 1.f, g_ocCaps.data() + hr.c0, hr.cn, 0.5f, &pathU, hit, ax, q0);
            if (ci < 0) {
                std::string beside;
                if (named >= 0) {
                    const OCumHerRec& nr   = g_ocHer[named];
                    float             gapU = 0.f;
                    const int ni = CH::Nearest(d.last, d.vel, g, 2.f * namedD + 4.f, 1.f, g_ocCaps.data() + nr.c0, nr.cn, 0.5f, &gapU, &pathU, hit, ax, q0);
                    if (ni >= 0 && gapU <= CH::kNearU) {
                        OCumHitNow(d, nr.c0 + ni, named, hit, ax, q0, d.travel + pathU, true, namedD, a_now, (std::max)(0.f, gapU));
                        return;
                    }
                    d.past = true;
                    if (ni >= 0) beside = fmt::format(", the nearest ({}) {:.1f} u beside its way: no touch beyond {:.0f} u", OCumWcName(g_ocCaps[nr.c0 + ni].part), gapU, CH::kNearU);
                }
                if (LogOn())
                    logger::info("HSHL CUMHIT PASS {:08X} '{}': your drop {:08X} stopped on her character capsule {:.1f} u from her axis at ({:.1f} {:.1f} {:.1f}); carried {:.1f} u on "
                                 "through it: none of her {} World Colliders on its path{} - it passed her by [hsOCumHit 1, hsOCumBumperU {:.0f}]", hr.id, hr.name, d.id, bestD, d.last[0],
                                 d.last[1], d.last[2], len, hr.cn, beside, bu);
                return;
            }
            OCumHitNow(d, hr.c0 + ci, best, hit, ax, q0, d.travel + pathU, true, bestD, a_now);
        }

        void OCumAfterFire() {
            const float drop = OCumArousalDrop();
            if (!OCumSoftOn() && !(drop > 0.f)) return;
            std::string soft = "no (hsOCumSoft 0)", aro = "no (hsOCumArousal 0)";
            if (OCumSoftOn()) soft = NpcFinger::PlayerGenBendAfterFire() ? "your level -> 0 + SOSFlaccid at genBend's next tick" : "NOT asked: genBend / genBendPlayer is off";
            if (drop > 0.f) {
                auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
                auto* pc = RE::PlayerCharacter::GetSingleton();
                if (!vm || !pc || !ScriptInstalled(vm, "OSLAroused_ModInterface")) aro = "NOT asked: OSL Aroused's OSLAroused_ModInterface is not installed";
                else {
                    auto* args = RE::MakeFunctionArguments(static_cast<RE::Actor*>(pc), -drop, RE::BSFixedString("PPB OCum fire"));
                    RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
                    const bool q = vm->DispatchStaticCall("OSLAroused_ModInterface", "ModifyArousal", args, cb);
                    delete args;
                    aro = fmt::format("OSLAroused_ModInterface.ModifyArousal(you, -{:.0f}) {}", drop, q ? "queued" : "NOT queued");
                }
            }
            if (LogOn()) logger::info("HSHL FIRE END #{}: your shaft: {} | your arousal: {} [hsOCumSoft {}, hsOCumArousal {:.0f}]", g_oc.fireN, soft, aro, OCumSoftOn() ? 1 : 0, drop);
        }

        void OCumTrack2(const Rig& pr, std::uint64_t a_now) {
            (void)pr;
            std::uint32_t n = 0;
            const PpbAirLaw::Mover* mv = PpbAir::Movers(n);
            if ((!mv || n == 0) && !g_oc.readerSaid && g_oc.burst && LogOn() && Num(T().pjAirWind, 1.f) < 0.5f) {
                g_oc.readerSaid = true;
                logger::info("HSHL FIRE: PPB's air reader is off (pjAirWind 0): your drops are not tracked [hsOCumTrack 1]");
            }
            bool anyMine = false;
            for (std::uint32_t i = 0; i < n; ++i)
                for (RE::FormID p : g_oc.proj) anyMine = anyMine || (p != 0 && mv[i].projFormId == p);
            if (anyMine || !g_oc.drops.empty()) OCumGather();
            else { g_ocCaps.clear(); g_ocHer.clear(); }
            if (anyMine && g_ocArmFire != g_oc.fireN && LogOn()) {
                g_ocArmFire = g_oc.fireN;
                int byPart[CH::kPartCount]{};
                for (const auto& c : g_ocCaps) if (c.part >= 0 && c.part < CH::kPartCount) ++byPart[c.part];
                std::string who;
                for (const auto& h : g_ocHer) who += fmt::format("{}{:08X} '{}' {}", who.empty() ? "" : ", ", h.id, h.name, h.cn);
                logger::info("HSHL CUMHIT ARMED fire #{}: {} woman(en), {} World Collider capsule(s) - head {} upper {} torso {} waist {} pelvis {} neck {} breast R {} L {} arm {} leg {} "
                             "foot {} | {} | the first along each drop's path ends it; her character capsule is carried through (hsOCumBumperU {:.0f}) [hsOCumHit 1]", g_oc.fireN,
                             g_ocHer.size(), g_ocCaps.size(), byPart[0], byPart[1], byPart[2], byPart[3], byPart[4], byPart[5], byPart[6], byPart[7], byPart[8], byPart[9], byPart[10],
                             who.empty() ? std::string("nobody around") : who, OCumBumperU());
            }
            for (std::uint32_t i = 0; i < n; ++i) {
                bool mine = false;
                for (RE::FormID p : g_oc.proj) mine = mine || (p != 0 && mv[i].projFormId == p);
                if (!mine) continue;
                OCumState::Drop* d = nullptr;
                for (auto& x : g_oc.drops) if (x.id == mv[i].id) { d = &x; break; }
                if (!d) {
                    if (g_oc.drops.size() >= 64) continue;
                    g_oc.drops.push_back(OCumState::Drop{});
                    d         = &g_oc.drops.back();
                    d->id     = mv[i].id;
                    d->bornMs = a_now;
                    d->proj   = mv[i].projFormId;
                    d->spurt  = (std::max)(1, g_oc.next - 1);
                    std::memcpy(d->born, mv[i].a, 12);
                    if (LogOn()) {
                        const float e[3] = { mv[i].a[0] - g_oc.lastO[0], mv[i].a[1] - g_oc.lastO[1], mv[i].a[2] - g_oc.lastO[2] };
                        logger::info("HSHL FIRE DROP {:08X} born at ({:.1f} {:.1f} {:.1f}), {:.1f} u from the last spurt's origin, {} ms after it [hsOCumTrack 1]", d->id, mv[i].a[0],
                                     mv[i].a[1], mv[i].a[2], Len3(e), a_now - g_oc.lastSpurtMs);
                    }
                }
                if (d->fire == 0 && OCumBookOn()) OCumBorn(*d, a_now);
                if ((mv[i].flags & PpbAirLaw::kFlagHitActor) != 0u && mv[i].hitFormId != 0u) d->hitForm = mv[i].hitFormId;
                d->seenFrame     = g_frame;
                const float st[3] = { mv[i].b[0] - mv[i].a[0], mv[i].b[1] - mv[i].a[1], mv[i].b[2] - mv[i].a[2] };
                const float l     = Len3(st);

                if (l > 1e-4f && std::isfinite(l) && mv[i].dtS > 1e-5f && std::isfinite(mv[i].dtS)) {
                    const float sp = l / mv[i].dtS;
                    if (!d->velOk || sp >= 0.6f * d->spd) {
                        for (int c = 0; c < 3; ++c) { d->dir[c] = st[c] / l; d->vel[c] = st[c] / mv[i].dtS; }
                        d->spd   = sp;
                        d->velOk = CH::Fin3(d->vel) && CH::Fin3(d->dir);
                    }
                }
                if (!d->hit && !g_ocCaps.empty()) {
                    float     t = 0.f, hit[3], ax[3];
                    const int ci = CH::First(mv[i].a, mv[i].b, g_ocCaps.data(), static_cast<int>(g_ocCaps.size()), 0.5f, &t, hit, ax);
                    if (ci >= 0) {
                        const float pathU = d->travel + t * l;
                        OCumHitNow(*d, ci, OCumHerOf(ci), hit, ax, mv[i].a, pathU, false, 0.f, a_now);
                    }
                }
                d->travel += l;
                std::memcpy(d->last, mv[i].b, 12);
            }
            for (auto it = g_oc.drops.begin(); it != g_oc.drops.end();) {
                if (it->seenFrame == g_frame) { ++it; continue; }
                if (!it->hit) OCumCarry(*it, a_now);
                OCumGone(*it);
                if (LogOn())
                    logger::info("HSHL FIRE DROP {:08X} gone at ({:.1f} {:.1f} {:.1f}) after {:.1f} u, {} ms | {} [hsOCumTrack 1]", it->id, it->last[0], it->last[1], it->last[2], it->travel,
                                 a_now - it->bornMs, it->hit ? "it ended on a woman (HSHL CUMHIT)" : "no woman's World Collider on its path");
                it = g_oc.drops.erase(it);
            }
        }

        const char* WcCoreName(int k) {
            static const char* const n[5] = { "head (World Collider 19)", "upper body - chest / upper back (World Collider 20)", "torso - Spine1 (World Collider 21)",
                                              "waist - Spine0 (World Collider 21)", "pelvis - belly / butt / hips (World Collider 21)" };
            return (k >= 0 && k < 5) ? n[k] : "?";
        }
        struct OCumCap { RE::FormID her{ 0 }; std::string name; int k{ -1 }; float a[3]{}, b[3]{}, r{ 0.f }; };
        void OCumTrack(const Rig& pr, std::uint64_t a_now) {
            if (OCumHitOn()) { OCumTrack2(pr, a_now); return; }
            std::uint32_t n = 0;
            const PpbAirLaw::Mover* mv = PpbAir::Movers(n);
            if (!mv || n == 0) {
                if (!g_oc.readerSaid && g_oc.burst && LogOn() && Num(T().pjAirWind, 1.f) < 0.5f) {
                    g_oc.readerSaid = true;
                    logger::info("HSHL FIRE: PPB's air reader is off (pjAirWind 0): your drops are not tracked [hsOCumTrack 1]");
                }
            }

            static std::vector<OCumCap> caps;
            caps.clear();
            bool anyMine = false;
            for (std::uint32_t i = 0; i < n; ++i)
                for (RE::FormID p : g_oc.proj) anyMine = anyMine || (p != 0 && mv[i].projFormId == p);
            if (anyMine)
                if (auto* pl = RE::ProcessLists::GetSingleton())
                    for (auto& h : pl->highActorHandles) {
                        auto  ap = h.get();
                        auto* a  = ap.get();
                        auto* b  = a ? a->GetActorBase() : nullptr;
                        if (!a || !b || a->IsPlayerRef() || b->GetSex() != RE::SEX::kFemale || !a->Get3D(false)) continue;
                        if (AgeVerdict(a) != AgeGuard::kAdult) continue;
                        auto* pc = RE::PlayerCharacter::GetSingleton();
                        if (!pc || a->GetPosition().GetDistance(pc->GetPosition()) > 800.f) continue;
                        const RE::FormID id = a->GetFormID();
                        void*         hk[5]{};
                        std::uint32_t gen = 0;
                        if (!WcBody::TemplatesReady(id, nullptr) || WcBody::BodiesOf(id, hk, &gen) != 5) continue;
                        for (int k = 0; k < 5; ++k) {
                            const auto* ps = WcBody::PoseOf(id, k);
                            static E::ShapeRead sr;
                            if (!ps || !hk[k] || !E::ReadShapeLocal(hk[k], sr) || sr.kind != 2) continue;
                            for (int c = 0; c < sr.n && c < E::kMaxListChildren; ++c) {
                                OCumCap oc;
                                oc.her  = id;
                                oc.name = a->GetName() ? a->GetName() : "";
                                oc.k    = k;
                                float wa[3], wb[3];
                                E::MulVec(ps->R, sr.a[c], wa);
                                E::MulVec(ps->R, sr.b[c], wb);
                                for (int q = 0; q < 3; ++q) { oc.a[q] = (wa[q] + ps->P[q]) * kH2S; oc.b[q] = (wb[q] + ps->P[q]) * kH2S; }
                                oc.r = sr.r[c] * kH2S;
                                caps.push_back(oc);
                            }
                        }
                    }

            for (std::uint32_t i = 0; i < n; ++i) {
                bool mine = false;
                for (RE::FormID p : g_oc.proj) mine = mine || (p != 0 && mv[i].projFormId == p);
                if (!mine) continue;
                OCumState::Drop* d = nullptr;
                for (auto& x : g_oc.drops) if (x.id == mv[i].id) { d = &x; break; }
                if (!d) {
                    if (g_oc.drops.size() >= 64) continue;
                    g_oc.drops.push_back(OCumState::Drop{});
                    d = &g_oc.drops.back();
                    d->id = mv[i].id;
                    d->bornMs = a_now;
                    std::memcpy(d->born, mv[i].a, 12);
                    if (LogOn()) {
                        const float e[3] = { mv[i].a[0] - g_oc.lastO[0], mv[i].a[1] - g_oc.lastO[1], mv[i].a[2] - g_oc.lastO[2] };
                        logger::info("HSHL FIRE DROP {:08X} born at ({:.1f} {:.1f} {:.1f}), {:.1f} u from the last spurt's origin, {} ms after it [hsOCumTrack 1]", d->id, mv[i].a[0],
                                     mv[i].a[1], mv[i].a[2], Len3(e), a_now - g_oc.lastSpurtMs);
                    }
                }
                d->seenFrame = g_frame;
                const float st[3] = { mv[i].b[0] - mv[i].a[0], mv[i].b[1] - mv[i].a[1], mv[i].b[2] - mv[i].a[2] };
                d->travel += Len3(st);
                std::memcpy(d->last, mv[i].b, 12);
                if (d->hit) continue;
                const OCumCap* best = nullptr;
                float          bestD = 1e30f;
                for (const auto& c : caps) {
                    const float rr = c.r + 0.5f;
                    if (SegSegDist2(mv[i].a, mv[i].b, c.a, c.b) > rr * rr) continue;
                    const float m[3] = { (c.a[0] + c.b[0]) * 0.5f - mv[i].a[0], (c.a[1] + c.b[1]) * 0.5f - mv[i].a[1], (c.a[2] + c.b[2]) * 0.5f - mv[i].a[2] };
                    const float dm = Len3(m);
                    if (dm < bestD) { bestD = dm; best = &c; }
                }
                if (best) {
                    d->hit = true;
                    if (LogOn())
                        logger::info("HSHL CUMHIT {:08X} '{}': your drop {:08X} meets her {} at ({:.1f} {:.1f} {:.1f}) after {:.1f} u in flight, {} ms | step 1: a receipt only - the drop "
                                     "flies on (stopping it at her = step 2) [hsOCumTrack 1]", best->her, best->name, d->id, WcCoreName(best->k), mv[i].b[0], mv[i].b[1], mv[i].b[2],
                                     d->travel, a_now - d->bornMs);
                }
            }
            for (auto it = g_oc.drops.begin(); it != g_oc.drops.end();) {
                if (it->seenFrame == g_frame) { ++it; continue; }
                if (LogOn())
                    logger::info("HSHL FIRE DROP {:08X} gone at ({:.1f} {:.1f} {:.1f}) after {:.1f} u, {} ms | {} [hsOCumTrack 1]", it->id, it->last[0], it->last[1], it->last[2], it->travel,
                                 a_now - it->bornMs, it->hit ? "it met a woman's World Collider (HSHL CUMHIT)" : "no woman's World Collider on its path");
                it = g_oc.drops.erase(it);
            }
        }

        void AgeFarLook() {
            auto*       pl = RE::ProcessLists::GetSingleton();
            const auto* pc = RE::PlayerCharacter::GetSingleton();
            if (!pl) return;
            for (auto* list : { &pl->middleLowActorHandles, &pl->lowActorHandles })
                for (auto& h : *list) {
                    auto  ap = h.get();
                    auto* a  = ap.get();
                    if (!a || a == pc || !a->Get3D(false)) continue;
                    const std::uint32_t raw   = h.native_handle();
                    bool                known = false;
                    for (const auto* v : { &g_age, &g_ageFar })
                        for (const auto& r : *v) known = known || r.raw == raw || (r.root && r.id == a->GetFormID());
                    if (known) continue;
                    AgeRec r;
                    r.raw = raw;
                    AgeOne(r, a, true);
                    g_ageFar.push_back(r);
                }
        }

        float OCumRangeU() {
            static float s_u    = 0.f;
            static bool  s_done = false;
            if (s_done) return s_u;
            auto* dh = RE::TESDataHandler::GetSingleton();
            if (!dh) return 0.f;
            bool ok = true;
            for (int k = 0; k < 4; ++k) {
                const auto* pj = dh->LookupForm<RE::BGSProjectile>(0x802 + k, "OCum.esp");
                const float r  = pj ? pj->data.range : 0.f;
                ok             = ok && std::isfinite(r) && r > 0.f;
                if (ok) s_u = (std::max)(s_u, r);
            }
            if (!ok) s_u = 0.f;
            s_done = true;
            return s_u;
        }

        void OCumNever(std::vector<std::array<float, 3>>& o) {
            o.clear();
            for (const auto* v : { &g_age, &g_ageFar })
                for (const auto& r : *v) {
                    if (!r.root || r.cls == AgeGuard::kAdult || r.id == EpochRule::kPlayerId) continue;
                    if (auto* a = RE::TESForm::LookupByID<RE::Actor>(r.id)) {
                        if (!PpbApi::StopsFluids(a)) {
                            static std::unordered_map<RE::FormID, bool> s_plain;
                            if (LogOn() && s_plain.size() < 40 && s_plain.emplace(r.id, true).second)
                                logger::info("HSHL AGEGUARD {:08X}: {} - does not stop a drop for the people around it", r.id,
                                             r.cls == AgeGuard::kNever ? "a mannequin without any sign of a child" : "a grown NPC whose capsule layout PPB does not know");
                            continue;
                        }
                        const auto p = a->GetPosition();
                        o.push_back({ p.x, p.y, p.z });
                    }
                }
        }
        void OCumShield() {
            std::uint32_t           n  = 0;
            const PpbAirLaw::Mover* mv = PpbAir::Movers(n);
            if (!mv || n == 0) return;
            bool any = false, fresh = false;
            for (std::uint32_t i = 0; i < n; ++i)
                if (IsOCumDrop(mv[i].projFormId)) {
                    any   = true;
                    fresh = fresh || (mv[i].flags & PpbAirLaw::kFlagNew) != 0u;
                }
            if (!any) return;
            static std::vector<std::array<float, 3>> no;
            if (fresh) AgeFarLook();
            OCumNever(no);
            if (no.empty()) return;
            const float reach = AgeGuard::DropReach(OCumRangeU());
            for (std::uint32_t i = 0; i < n; ++i) {
                if (!IsOCumDrop(mv[i].projFormId)) continue;
                for (const auto& f : no) {
                    if (!AgeGuard::DropNear(mv[i].b, f.data(), reach)) continue;
                    {
                        std::lock_guard<std::mutex> lk(g_ocStopMx);
                        g_ocStopQ.push_back(mv[i].id);
                        g_ocStopN.store(static_cast<int>(g_ocStopQ.size()), std::memory_order_relaxed);
                    }
                    static int s_said = 0;
                    if (LogOn() && s_said++ < 20)
                        logger::info("HSHL AGEGUARD DROP {:08X}: ended - somebody not read as an adult stands within {:.0f} u of it (a drop PPB did not let out: OCum's own script)", mv[i].id, reach);
                    break;
                }
            }
        }

        int OCumSpurtNo(const float a_from[3], float& a_nearU) { return FluidNoIn(a_from, OCumRangeU(), a_nearU); }
        int FluidNoIn(const float a_from[3], float a_rangeU, float& a_nearU) {
            static std::vector<std::array<float, 3>> no;
            AgeFarLook();
            OCumNever(no);
            const float reach = AgeGuard::DropReach(a_rangeU);
            int         n     = 0;
            a_nearU           = 1.0e9f;
            for (const auto& f : no) {
                if (!AgeGuard::DropNear(a_from, f.data(), reach)) continue;
                ++n;
                const float d[3] = { a_from[0] - f[0], a_from[1] - f[1], a_from[2] - f[2] };
                a_nearU          = (std::min)(a_nearU, Len3(d));
            }
            return n;
        }

        void OCumTick() {
            if (g_ocLayOpen > 0) OCumLayersTick();
            if (!g_oc.burst && g_oc.drops.empty() && !g_oc.book.open) return;
            Rig* pr = nullptr;
            for (auto& r : g_rigs)
                if (r.used && r.built && r.player && !r.pcw) { pr = &r; break; }
            const std::uint64_t now = NowMs();
            if (g_oc.fireDue) OCumBookBegin(pr);
            if (g_oc.burst) {
                if (!pr || !OCumOn()) g_oc.burst = false;
                else if (now >= g_oc.t0 + static_cast<std::uint64_t>((g_oc.next - 1) * g_oc.gapS * 1000.f)) {
                    OCumSpurt(*pr, now);
                    if (++g_oc.next >= g_oc.numSpurts) { g_oc.burst = false; OCumAfterFire(); }
                }
            }
            if (pr && OCumTrackOn() && (g_oc.burst || now - g_oc.lastSpurtMs < 4000 || !g_oc.drops.empty())) OCumTrack(*pr, now);
            else if (!pr) g_oc.drops.clear();
            if (pr) OCumBookTick(now);
        }

        void HandFrame() {
            Rig* pr = nullptr;
            for (auto& r : g_rigs)
                if (r.used && r.built && r.player && !r.pcw) { pr = &r; break; }
            if (!g_wristAny && !(pr && (pr->grab[0].on || pr->grab[1].on))) return;
            const std::uint64_t now = NowMs();
            bool any = false;
            for (int h = 0; h < 2; ++h) {
                WristHand&      w    = g_wh[h];
                const bool      hold = pr && GrabMode() >= 3 && pr->grab[h].on && g_pCaps.tickFrame == g_frame;
                RE::NiAVObject* hn   = (pr && pr->rootHold) ? pr->rootHold->GetObjectByName(Hand3Name(h)) : nullptr;
                RE::NiNode*     par  = hn ? hn->parent : nullptr;
                float L[9]{ 1, 0, 0, 0, 1, 0, 0, 0, 1 };
                bool  vrikWrote = true;
                if (hn) {
                    E::RotFromNi(hn->local.rotate, L);
                    if (w.wrote && std::memcmp(L, w.wroteL, sizeof(L)) == 0) {
                        vrikWrote = false;
                        std::memcpy(L, w.keptL, sizeof(L));
                    } else
                        std::memcpy(w.keptL, L, sizeof(L));
                }
                if (hold && WristOn() && hn && par) {

                    const bool ok = (w.held && w.onMs == pr->grab[h].onMs) || WristCapture(*pr, h, hn, w);
                    if (w.saidMs != pr->grab[h].onMs) {
                        w.saidMs = pr->grab[h].onMs;
                        if (LogOn())
                            logger::info("HSHL GRAB WRIST {:08X} '{}' hand {} {}", pr->id, pr->name, HandName(h),
                                         ok ? fmt::format("ON: your drawn wrist turns so {} lies along your shaft ({}; its {} direction), following it as it turns - "
                                                          "lerp-in {:.2f} s (HIGGS's) | your 3rd-person hand bone's LOCAL rotation only, after VRIK, while this hold lasts "
                                                          "[hsGrabWrist 1] | {} | your line at the grab: {} | A2's turn at the grab {} [hsGrabWristLine {}]",
                                                          w.ownLine ? "YOUR OWN LINE (the shaft's direction in your hand at the grab)" : "your knuckle line", CapName(*pr, w.cap),
                                                          w.sign > 0.f ? "tip-ward" : "base-ward", g_higgsLerpS >= 0.f ? g_higgsLerpS : kHiggsLerpDefS,
                                                          w.ownLine ? fmt::format("the knuckle line's tilt not used (your skeleton's own {:.1f}) [hsGrabWristTiltDeg {:.1f}]", w.boneTiltDeg, w.tiltDeg)
                                                                    : fmt::format("the knuckle line laid {:.1f} deg out of your palm about your hand's long axis (your skeleton's own {:.1f}; + = the "
                                                                                  "thumb edge into the shaft, 0 = flat) [hsGrabWristTiltDeg {:.1f}]", w.tiltDeg, w.boneTiltDeg, w.tiltDeg),
                                                          w.capPoseOk ? PoseText(w.capPose) : std::string("not read"),
                                                          w.turn0Ok ? fmt::format("{:.1f} deg = roll about the shaft {:+.1f} / yaw about your palm's normal {:+.1f} / pitch {:+.1f}", w.turn0Deg, w.t0Roll,
                                                                                  w.t0Yaw, w.t0Pitch)
                                                                    : std::string("not read"),
                                                          WristLineOwn() ? 1 : 0)
                                            : std::string("not turned yet: a hand / finger bone or the shaft's bone at that capsule not read (your hand stays VRIK's)"));
                    }
                    float P[9], W[9], Rd[9], nl[9], deg = 0.f;
                    E::RotFromNi(par->world.rotate, P);
                    E::MulRot(P, L, W);
                    const float t = GrabRule::WristLerp(now, w.startMs, g_higgsLerpS >= 0.f ? g_higgsLerpS : kHiggsLerpDefS);
                    if (w.held && GoodRot(P) && GoodRot(W) && WristAimNow(*pr, h, w, W, t, Rd, deg)) {
                        GrabRule::TurnLocal(P, Rd, L, nl);
                        if (GoodRot(nl)) {
                            E::NiFromRot(nl, hn->local.rotate);
                            E::RotFromNi(hn->local.rotate, w.wroteL);
                            w.wrote = true;
                            std::memcpy(w.rd, Rd, sizeof(Rd));
                            w.rdFrame = g_frame;
                            RE::NiUpdateData ud{};
                            hn->UpdateDownwardPass(ud, 0);
                            ++w.frames;
                            if (!vrikWrote) ++w.kept;
                            w.degMax = (std::max)(w.degMax, deg);
                            w.degSum += deg;

                            float W2[9], g2[3], a2[3];
                            E::RotFromNi(hn->world.rotate, W2);
                            E::MulVec(W2, w.gL, g2);
                            if (ShaftDir(*pr, pr->grabCap[h], a2)) {
                                for (float& c : a2) c *= w.sign;
                                const float off = E::AngleBetweenDeg(g2, a2);
                                if (std::isfinite(off)) {
                                    w.offAfterMax = (std::max)(w.offAfterMax, off);
                                    w.offAfterSum += off;
                                }
                            }
                            if (t >= 1.f) WristEdgeReceipt(*pr, h, hn, w);
                        }
                    }
                } else if (w.wrote) {
                    if (hn && !vrikWrote) {
                        E::NiFromRot(w.keptL, hn->local.rotate);
                        RE::NiUpdateData ud{};
                        hn->UpdateDownwardPass(ud, 0);
                    }
                    const bool resumes = pr && pr->grab[h].on && GrabMode() >= 3 && WristOn() && hn;
                    if (LogOn() && !resumes)
                        logger::info("HSHL GRAB WRIST {:08X} '{}' hand {} OFF: {} - {} frames turned, the turn {:.0f} deg at most / {:.0f} mean; your knuckle line off your shaft "
                                     "after the turn {:.1f} deg at most / {:.1f} mean (the lerp-in included) | VRIK wrote your hand before PPB's turn in {} of {} frames{}{}",
                                     pr ? pr->id : 0u, pr ? pr->name : std::string("-"), HandName(h),
                                     !hold ? "the hold ended" : (!WristOn() ? "hsGrabWrist 0" : "your hand bone not read"), w.frames, w.degMax,
                                     w.frames ? w.degSum / w.frames : 0.f, w.offAfterMax, w.frames ? w.offAfterSum / w.frames : 0.f, w.frames - w.kept, w.frames,
                                     (hn && !vrikWrote) ? " - PPB gave your hand's kept local back" : " - VRIK draws your hand from now", WristTiltTail(w));
                    w.wrote = false;
                }
                if (!(pr && pr->grab[h].on)) w.held = false;

                if (hold && g_pCaps.frame == g_frame && FingersMode() == 1 && g_fh[h].want && GrabRule::FingRefitDue(now, g_fh[h].fitMs, FingHz()) && !PalmLost(h))
                    FingRefit(*pr, h, w, now);
                any = any || w.wrote || w.held;
            }
            g_wristAny = any;
        }

        std::string B95StartTail(const Rig& r) {
            std::string s;
            if (SeatHiggsOn())
                s += fmt::format(" | the palm = HIGGS's own palm point {:.1f} / {:.1f} / {:.1f} on your 1st-person (controller) hand ({}) [hsGrabSeatHiggs 1]", g_higgsPalmPos[0],
                                 g_higgsPalmPos[1], g_higgsPalmPos[2], g_higgsPalmIniN == 6 ? "his higgs_vr.ini" : "HIGGS's shipped values");
            if (r.player && WristOn()) s += " | your drawn wrist turns along it [hsGrabWrist 1]";
            if (!r.player && !NpcPullOn()) s += " | your palm's target DROPPED: his shaft stays on its own bones while HIGGS holds him [hsGrabNpcPull 0]";
            else if (!r.player) s += " | your palm's target ON: PPB's spring holds his shaft at your palm's seat while HIGGS holds him [hsGrabNpcPull 1]";
            if (!r.player && NpcPullOn())
                s += PullRampOn() ? fmt::format(" | the pull RAMPS IN: from his own axis point to your palm's target over HIGGS's hand-lerp {:.2f} s [hsGrabPullRamp 1]",
                                                g_higgsLerpS >= 0.f ? g_higgsLerpS : kHiggsLerpDefS)
                                  : std::string(" | the full target at once [hsGrabPullRamp 0]");
            return s;
        }

        bool PalmPreOk(const Rig& r, int h, int a_gameGate) {
            return h >= 0 && h < 2 && GrabRule::PreGrabMeasure(r.player, GrabNodeOn() || PassEarlyOn(), a_gameGate, r.p2Free[h]);
        }

        bool PassEarlyHeld(const Rig& r) {
            return GrabRule::EarlyHolds(PassEarlyFor(r.player) && (r.player ? GrabMode() : NpcGrabMode()) >= 3, r.p2Near[0] && r.p2NearFrame[0] == g_frame,
                                        r.p2Near[1] && r.p2NearFrame[1] == g_frame);
        }

        bool NodePose(Rig& r, int h, const PalmMeas& pm) {
            if (!pm.ok) return false;
            RE::NiAVObject* hn = FirstPersonHand(h, nullptr);
            if (!hn) return false;
            float S[3];
            GrabRule::SeatPoint(pm.P, pm.g.X, pm.g.T, S);
            for (int c = 0; c < 3; ++c) r.nodeT[h][c] = (S[c] + r.org[c]) * kH2S;
            E::RotFromNi(hn->world.rotate, r.nodeR[h]);
            r.nodeCap[h] = pm.g.cap;
            return Finite(r.nodeT[h], 3) && GoodRot(r.nodeR[h]);
        }

        void P2Tick(Rig& r, int h, const PalmMeas& pm, const GrabRule::Out& o, int a_gameGate, int a_gate, bool a_hard, const float a_A[kLinks][3], const float a_B[kLinks][3],
                    const float a_R[kLinks], float a_reachU) {
            if (h < 0 || h > 1) return;
            const bool pre  = GrabRule::PreGrabMeasure(r.player, GrabNodeOn() || PassEarlyOn(), a_gameGate, r.p2Free[h]);
            const bool isNear = GrabRule::PalmNear(pm.ok, pm.dU, a_reachU, a_gate, pre, a_hard);
            r.p2Near[h]      = isNear;
            r.p2NearFrame[h] = g_frame;
            if (r.player && isNear && PassEarlyFor(true) && !g_grabIgnore.load(std::memory_order_relaxed)) {
                g_grabIgnore.store(true, std::memory_order_relaxed);
                GrabRefilter(r);
                if (LogOn())
                    logger::info("HSHL GRAB EARLY {:08X} '{}' hand {}: your palm is {:.2f} u from your shaft (reach {:.2f} u = {}), {} - your hands pass through it from now "
                                 "(before the hand closes) [hsGrabPassEarlyOwn 1]", r.id, r.name, HandName(h), pm.dU, a_reachU, PalmReachName(),
                                 o.verdict == GrabRule::kClosed ? "hand closed" : "hand open");
            }
            if (r.player) {
                if (o.edge > 0 && FingersMode() == 1) FingSolve(r, h, pm, a_A, a_B, a_R);
                if (o.edge < 0 && g_fh[h].want) {
                    g_fh[h].want = false;
                    g_fh[h].why  = fmt::format("the grab ended ({})", GrabRule::EndName(o.why));
                }
            } else
                r.nodeWant[h] = GrabRule::NodeWanted(GrabNodeOn(), r.player, isNear, a_gameGate) && NodePose(r, h, pm);
        }

        const RE::BSFixedString& NodeNameOn(int h) { static const RE::BSFixedString k[2] = { RE::BSFixedString("HIGGS:GrabR"), RE::BSFixedString("HIGGS:GrabL") }; return k[h]; }
        const RE::BSFixedString& NodeNameOff(int h) { static const RE::BSFixedString k[2] = { RE::BSFixedString("PPB GrabNode R (off)"), RE::BSFixedString("PPB GrabNode L (off)") }; return k[h]; }
        std::string NodeChain(const RE::NiAVObject* a_from, bool& o_com) {
            std::string s;
            o_com = false;
            for (const RE::NiAVObject* p = a_from; p; p = p->parent) {
                const char* nm = p->name.c_str();
                const std::string n = nm ? nm : "";
                if (n == "NPC COM [COM ]") o_com = true;
                s += (s.empty() ? "'" : " < '") + n + "'";
            }
            return s;
        }
        bool GrabNodeMake(Rig& r, int h) {
            if (r.grabNode[h]) return true;
            RE::NiNode* gb = r.gen[0] ? r.gen[0]->AsNode() : nullptr;
            if (!gb) return false;
            bool            reused = false;
            RE::NiAVObject* found  = gb->GetObjectByName(NodeNameOff(h));
            if (found && found->parent == gb) {
                r.grabNode[h].reset(found);
                reused = true;
            } else {
                RE::NiNode* nd = RE::NiNode::Create(0);
                if (!nd) {
                    if (LogOn()) logger::info("HSHL GRABNODE {:08X} '{}' hand {}: not made - NiNode::Create returned null (nothing attached)", r.id, r.name, HandName(h));
                    return false;
                }
                r.grabNode[h].reset(nd);
                nd->name        = NodeNameOff(h);
                nd->GetFlags()  = gb->GetFlags();
                nd->local.scale = 1.f;
                nd->world       = gb->world;
                gb->AttachChild(nd, true);
            }
            bool com = false;
            const std::string chain = NodeChain(gb, com);
            if (LogOn())
                logger::info("HSHL GRABNODE {:08X} '{}' hand {}: {} under his GenitalsBase - his chain up: {} ('NPC COM [COM ]' above it: {} - HIGGS finds the node only in the "
                             "subtree of the node it grabs)", r.id, r.name, HandName(h), reused ? "found again (made before on this 3D)" : "MADE (one empty node)", chain,
                             com ? "yes" : "NO");
            return true;
        }
        void GrabNodePlace(Rig& r, int h) {
            RE::NiAVObject* nd = r.grabNode[h].get();
            RE::NiAVObject* gb = r.gen[0].get();
            if (!nd || !gb) return;
            float pR[9], lR[9], lT[3], lS = 1.f;
            E::RotFromNi(gb->world.rotate, pR);
            const float pT[3] = { gb->world.translate.x, gb->world.translate.y, gb->world.translate.z };
            if (!GrabRule::ChildLocal(pR, pT, gb->world.scale, r.nodeR[h], r.nodeT[h], lR, lT, lS)) return;
            E::NiFromRot(lR, nd->local.rotate);
            nd->local.translate = RE::NiPoint3(lT[0], lT[1], lT[2]);
            nd->local.scale     = lS;
            E::NiFromRot(r.nodeR[h], nd->world.rotate);
            nd->world.translate = RE::NiPoint3(r.nodeT[h][0], r.nodeT[h][1], r.nodeT[h][2]);
            nd->world.scale     = 1.f;
        }
        void GrabNodeOff(Rig& r, int h, const char* a_why) {
            if (!r.nodeNamed[h]) return;
            if (r.grabNode[h]) r.grabNode[h]->name = NodeNameOff(h);
            r.nodeNamed[h] = false;
            if (LogOn()) logger::info("HSHL GRABNODE {:08X} '{}' hand {} OFF: renamed '{}' - {}", r.id, r.name, HandName(h), NodeNameOff(h).c_str(), a_why);
        }

        void GrabNodeTaken(Rig& r, int h) {
            r.nodeAtGrab[h] = true;
            bool in = false;
            for (const RE::NiAVObject* p = r.grabNode[h] ? r.grabNode[h]->parent : nullptr; p && !in; p = p->parent) {
                const char* nm = p->name.c_str();
                in = nm && r.higgsNodeRaw[h] == nm;
            }
            if (LogOn())
                logger::info("HSHL GRABNODE {:08X} '{}' hand {}: HIGGS took him while '{}' was in place - HIGGS holds '{}'; our node in its subtree: {} (then HIGGS put your palm ON "
                             "his shaft)", r.id, r.name, HandName(h), NodeNameOn(h).c_str(), r.higgsNodeRaw[h], in ? "yes" : "NO (HIGGS grabbed a node above which it is not)");
        }

        void GrabNodeTick(Rig& r) {
            if (!GrabNodeOn() && !r.nodeNamed[0] && !r.nodeNamed[1]) return;
            for (int h = 0; h < 2; ++h) {
                const bool want = GrabNodeOn() && r.nodeWant[h] && r.p2NearFrame[h] == g_frame && r.built && r.gen[0];
                if (want) {
                    if (!GrabNodeMake(r, h)) continue;
                    GrabNodePlace(r, h);
                    if (!r.nodeNamed[h]) {
                        r.grabNode[h]->name = NodeNameOn(h);
                        r.nodeNamed[h]      = true;
                        r.nodeAtGrab[h]     = false;
                        if (LogOn())
                            logger::info("HSHL GRABNODE {:08X} '{}' hand {} ON: '{}' at your palm's seat on his shaft ({}), your hand's rotation - HIGGS-grab him now and HIGGS puts "
                                         "your palm there [hsGrabNode 1]", r.id, r.name, HandName(h), NodeNameOn(h).c_str(), CapName(r, r.nodeCap[h]));
                    }
                } else if (r.nodeNamed[h])
                    GrabNodeOff(r, h, !GrabNodeOn() ? "hsGrabNode 0" : (r.higgsHand[h] ? "HIGGS holds him with this hand now" : "your palm left his shaft (or a gate: soft, a menu, a scene, a weapon)"));
            }
        }

        float GateDeg() { return Num(T().hsGrabGateDeg, 20.f); }

        bool  NeedOpenOn() { return Num(T().hsGrabNeedOpen, 1.f) >= 0.5f; }
        float GateReachU() { return Num(T().hsGrabGateReachU, 5.6f); }
        bool  GateOn() { return GateDeg() > 0.f || GateReachU() > 0.f; }
        float GateMidSlant() { return Num(T().hsGrabGateSlantMid, 17.f); }
        float GateMidTilt() { return Num(T().hsGrabGateTiltMid, 1.f); }
        struct GateHand {
            int            said{ 0 };
            bool           passOk{ false };
            GrabRule::Pose pass{};
            std::uint64_t  passFrame{ 0 };
        };
        GateHand g_gate[2];
        std::string GateNums() {
            return fmt::format("[hsGrabGateDeg {:.0f} around slant {:+.0f} / tilt {:+.0f}, hsGrabGateReachU {:.1f}]", GateDeg(), GateMidSlant(), GateMidTilt(), GateReachU());
        }

        bool GateRefuses(const Rig& r, int h, const float a_A[kLinks][3], const float a_B[kLinks][3], const float a_R[kLinks], const PalmMeas& a_pm) {
            GateHand&       g  = g_gate[h];
            RE::NiAVObject* h3 = r.rootHold ? r.rootHold->GetObjectByName(Hand3Name(h)) : nullptr;
            GrabRule::Pose  p;
            if (!h3 || !HandPoseOf(r, h3, h, nullptr, a_A, a_B, a_R, p)) {
                g.passOk = false;
                g.said   = 0;
                return false;
            }
            const int why = GrabRule::GateOf(p, GateDeg(), GateReachU(), kH2S, GateMidSlant(), GateMidTilt());
            if (why == GrabRule::kGateNone) {
                g.pass      = p;
                g.passOk    = true;
                g.passFrame = g_frame;
                g.said      = 0;
                return false;
            }
            if (g.said != why && LogOn()) {
                const std::string lim = why == GrabRule::kGateFar ? fmt::format("palm {:.2f} u off its surface > {:.1f} u", p.dPalm * kH2S, GateReachU())
                                                                   : fmt::format("{} {:+.0f} deg, more than {:.0f} deg off {:+.0f}", why == GrabRule::kGateSlant ? "slant" : "tilt",
                                                                                 why == GrabRule::kGateSlant ? p.slant : p.tilt, GateDeg(), why == GrabRule::kGateSlant ? GateMidSlant() : GateMidTilt());
                logger::info("HSHL GRAB GATE {:08X} '{}' hand {}: REFUSED - {} ({}) | your line now: {} | the capsule under your palm: {} | nothing moved: no grab, your "
                             "hand stays as it is - lay your palm along it and close again {}", r.id, r.name, HandName(h), GrabRule::GateWhyName(why), lim, PoseText(p),
                             CapName(r, a_pm.ok ? a_pm.g.cap : -1), GateNums());
            }
            g.said = why;
            return true;
        }

        std::string B100StartTail(const Rig& r) {
            return (r.player && NeedOpenOn()) ? std::string(" | the grab started as your hand CLOSED within reach after it read OPEN there [hsGrabNeedOpen 1]") : std::string();
        }

        std::string B99StartTail(const Rig& r, int h, const PalmMeas& a_pm) {
            if (!GateOn()) return B100StartTail(r);
            std::string s = fmt::format(" | the capsule under your palm: {}", CapName(r, a_pm.ok ? a_pm.g.cap : -1));
            if (!r.player) return s + " | no grab gate on his shaft (HIGGS's grab sets your hand) " + GateNums();
            const GateHand& g = g_gate[h];
            if (g.passOk && g.passFrame == g_frame)
                s += fmt::format(" | the gate PASSED: your line slant {:+.0f} / tilt {:+.0f} deg ({}), your palm {:.2f} u off its surface ({})", g.pass.slant, g.pass.tilt,
                                 GateDeg() > 0.f ? fmt::format("within {:.0f} of {:+.0f} / {:+.0f}", GateDeg(), GateMidSlant(), GateMidTilt()) : std::string("no angle gate"), g.pass.dPalm * kH2S,
                                 GateReachU() > 0.f ? fmt::format("<= {:.1f} u", GateReachU()) : std::string("no reach gate"));
            else
                s += " | the gate could not read your hand's line: not gated";
            return s + " " + GateNums() + B100StartTail(r);
        }

        bool HeldGateOk(std::uint32_t a_her) {
            auto* her = a_her ? RE::TESForm::LookupByID<RE::Actor>(a_her) : nullptr;
            auto* you = RE::PlayerCharacter::GetSingleton();
            return her && you && !PpbApi::IsExcludedActor(her) && !PpbApi::IsChildActor(her) && !PpbApi::IsExcludedActor(you) && !PpbApi::IsChildActor(you);
        }

        float HeldPart(Rig& r, bool a_rod, const float a_Rr[9], const float a_P0[3], const float a_A[kLinks][3], const float a_B[kLinks][3], const float a_R[kLinks],
                       float a_reachU, float a_seatU, float o_ax[3]) {
            r.ghOffU = 0.f;
            const int h = r.grabHand;
            if (!(GuideHeldU() > 0.f) || !r.player || r.pcw || !a_rod || !r.grabHeld || !r.grabPalm || h < 0 || h > 1 || r.ghHold != r.grabStartMs) {
                r.ghPart  = 0.f;
                r.ghFrame = -9;
                return 0.f;
            }
            if (PalmLost(h)) return 0.f;
            const float most = (std::max)(r.ghFrame + 1 == r.frames ? r.ghTurn : 0.f, r.ghPart);
            if (!(most > 1e-4f)) { r.ghPart = 0.f; return 0.f; }
            if (!HeldGateOk(r.ghHer)) { r.ghPart = 0.f; r.ghFrame = -9; return 0.f; }
            PalmMeas pm;
            MeasurePalm(r, h, a_A, a_B, a_R, a_reachU, a_seatU, pm);
            if (!pm.ok) return 0.f;
            const float hv[3] = { pm.g.T[0] - a_P0[0], pm.g.T[1] - a_P0[1], pm.g.T[2] - a_P0[2] };
            float       X[3];
            if (!AimGuide::AxisAt(a_P0, a_A, a_B, kLinks, Len3(hv), X)) return 0.f;
            const float sv[3] = { X[0] - a_P0[0], X[1] - a_P0[1], X[2] - a_P0[2] };
            E::MulVec(a_Rr, r.ghAx, o_ax);
            r.ghPart = AimGuide::HandPart(hv, sv, o_ax, most);
            if (!(r.ghPart > 1e-4f)) { r.ghPart = 0.f; return 0.f; }
            r.ghOffU    = 2.f * Len3(hv) * std::sin(0.5f * r.ghPart) * kH2S;
            r.ghOffMaxU = (std::max)(r.ghOffMaxU, r.ghOffU);
            r.gwHOffMax = (std::max)(r.gwHOffMax, r.ghOffU);
            r.gwHOffSum += r.ghOffU;
            ++r.gwHOffN;
            return r.ghPart;
        }
        std::string HeldTail(Rig& r) {
            if (!(r.ghOffMaxU > 0.f)) return std::string();
            std::string s = fmt::format(" | her opening's guide holds it {:.2f} u off your palm's target now, at most {:.2f} this second (not in the numbers before) [hsGuideHeld {:.1f}]",
                                        r.ghOffU, r.ghOffMaxU, GuideHeldU());
            r.ghOffMaxU = 0.f;
            return s;
        }
        void GrabTick(Rig& r, const float a_RB[kLinks][9], const float a_PB[kLinks][3], const int a_gate[2]) {
            const int  mode = r.player ? GrabMode() : NpcGrabMode();
            const bool palm = mode >= 3;
            const bool hard = r.player ? (HardRigidOn() ? r.rigidOn : r.chainHard) : r.rigidOn;
            const std::uint64_t now = NowMs();
            const float touchU = (std::max)(0.f, Num(T().apiTouchU, 1.f));
            const float exitU  = touchU + (std::max)(0.f, Num(T().apiExitPadU, 0.75f));
            const auto  dwell  = static_cast<std::uint32_t>((std::max)(0.f, Num(T().apiDwellS, 0.25f)) * 1000.f + 0.5f);
            const float reachU = palm ? PalmReachU() : 0.f;
            const float seatU  = palm ? GrabSeatU() : 0.f;
            float Rr[9]{ 1, 0, 0, 0, 1, 0, 0, 0, 1 }, Pr[3]{};
            const bool rod = r.rigidOn && r.rod && E::BodyTransform(E::HkOf(r.rod), Rr, Pr) && GoodRot(Rr) && Finite(Pr, 3);
            float CA[kLinks][3], CB[kLinks][3], CR[kLinks];
            const bool caps = (!r.rigidOn || rod) && ShaftCaps(r, rod, Rr, Pr, a_RB, a_PB, CA, CB, CR);
            if (r.player) CapsKeep(caps, CA, CB, CR);
            const float* P0 = rod ? Pr : a_PB[0];
            if (r.grabHeld) r.grabRod = rod;

            float       UA[kLinks][3], UB[kLinks][3], uAx[3]{};
            const float uPart = palm && caps ? HeldPart(r, rod, Rr, P0, CA, CB, CR, reachU, seatU, uAx) : 0.f;
            if (uPart > 0.f) {
                std::memcpy(UA, CA, sizeof(UA));
                std::memcpy(UB, CB, sizeof(UB));
                AimGuide::TurnPts(P0, uAx, -uPart, UA, kLinks);
                AimGuide::TurnPts(P0, uAx, -uPart, UB, kLinks);
            }
            bool clear = true;
            for (int h = 0; h < 2; ++h) {
                HandMeas m;
                if (caps && (!palm || r.player)) MeasureHand(r, h, CA, CB, CR, exitU, m);
                if (m.dF <= exitU || m.dT <= exitU) clear = false;
                r.grabCap[h] = m.cap;
                r.gripOk[h]  = m.grip;
                if (m.grip) { std::memcpy(r.gripH[h], m.H, 12); std::memcpy(r.gripX[h], m.X, 12); }
                int gate = a_gate[h];
                if (gate == GrabRule::kEndNone && mode >= 2 && !hard) gate = GrabRule::kEndSoft;
                GrabRule::Out o;
                PalmMeas pm;
                if (!palm) {
                    GrabRule::In in;
                    in.enabled  = mode >= 1;
                    in.gate     = gate;
                    in.dF       = m.dF;
                    in.dT       = m.dT;
                    in.opposite = m.opposite;
                    in.curlDeg  = m.curl;
                    in.curlMin  = GrabCurlDeg();
                    in.touchU   = touchU;
                    in.exitU    = exitU;
                    in.dwellMs  = dwell;
                    in.nowMs    = now;
                    o = GrabRule::Step(r.grab[h], in);

                    const int sayV = GrabRule::VerdictOf(in, r.grabVerdict[h] > GrabRule::kFar ? exitU : touchU);
                    if (LogOn() && mode >= 1 && (sayV != r.grabVerdict[h] || o.edge != 0 || o.candStart || o.candDrop)) {
                        std::string tail = o.edge > 0 ? (mode >= 2 ? " -> HOLD" : " -> WOULD HOLD") : o.edge < 0 ? fmt::format(" -> released: {}", GrabRule::EndName(o.why))
                                         : o.candStart ? " -> around, the dwell runs" : o.candDrop ? " -> dropped before the dwell" : "";
                        if (gate != GrabRule::kEndNone && sayV >= GrabRule::kFingersOnly) tail += fmt::format(" (blocked: {})", GrabRule::EndName(gate));
                        logger::info("HSHL GRAB DETECT {:08X} '{}' hand {}: {}{} | fingers {} {} (box {}) | thumb {} {} | curl {} (mid / ring / pinky {:.0f} / {:.0f} / {:.0f}; VRIK "
                                     "{:.2f} / {:.2f} / {:.2f}, 0 = closed) | reach {:.2f} / stay {:.2f} u, curl >= {:.0f} | {} [{}]",
                                     r.id, r.name, HandName(h), GrabRule::VerdictName(sayV), tail, CapName(r, m.cap), m.dF < 1e8f ? fmt::format("{:.2f} u", m.dF) : std::string("-"),
                                     m.box, m.dT < 1e8f ? fmt::format("{:.2f} u", m.dT) : std::string("-"), m.opposite ? "opposite" : "same side",
                                     m.curl >= 0.f ? fmt::format("{:.0f} deg", m.curl) : std::string("-"), m.curlF[0], m.curlF[1], m.curlF[2], m.vrik[0], m.vrik[1], m.vrik[2],
                                     touchU, exitU, GrabCurlDeg(), hard ? (r.rigidOn ? "hard (the one body)" : "hard (the chain)") : "not hard", GrabTag(r, mode));
                    }
                    r.grabVerdict[h] = sayV;
                } else {

                    if (PalmLost(h)) {
                        r.gripOk[h] = false;
                        ++g_pg[h].skipGrab;
                        continue;
                    }
                    const bool un = uPart > 0.f && r.grab[h].on;
                    if (caps && a_gate[h] == GrabRule::kEndNone) MeasurePalm(r, h, un ? UA : CA, un ? UB : CB, CR, reachU, seatU, pm);
                    if (caps && !pm.ok && PalmPreOk(r, h, a_gate[h])) MeasurePalm(r, h, CA, CB, CR, reachU, seatU, pm);
                    r.grabCap[h] = pm.ok ? pm.g.cap : -1;
                    r.gripOk[h]  = pm.ok;
                    r.gripFOk[h] = pm.ok && pm.fOk;
                    if (r.gripFOk[h]) std::memcpy(r.gripF[h], pm.F, sizeof(pm.F));
                    if (pm.ok) {
                        std::memcpy(r.gripH[h], pm.g.T, 12);
                        std::memcpy(r.gripX[h], pm.g.X, 12);
                        if (un) AimGuide::TurnPts(P0, uAx, uPart, r.gripX + h, 1);
                        if (r.player && HoldLocked(h)) HoldGripX(h, P0, r.gripX[h]);
                        r.palmAxisU[h] = pm.g.palmToAxis * kH2S;
                        r.palmLagU[h]  = pm.g.axisToT * kH2S;
                    }
                    GrabRule::PalmIn pin;
                    pin.enabled  = true;
                    pin.gate     = gate;
                    pin.dP       = pm.dU;
                    pin.pastTip  = pm.ok && pm.g.pastTip;
                    pin.needCurl = r.player;
                    pin.curlDeg  = pm.curl;
                    pin.curlMin  = GrabCurlDeg();
                    pin.reachU   = reachU;
                    pin.nowMs    = now;
                    pin.wrapOn   = FingWrapIn(r, h, pin.wrapMean, pin.vrikMean);
                    pin.behind   = SideTestOn() && pm.ok && !(pm.g.side > 0.f);
                    pin.needOpen = r.player && NeedOpenOn();
                    const bool unarmed = pin.needOpen && !r.grab[h].on && !r.grab[h].armed;

                    if (r.player && caps && GateOn() && !r.grab[h].on && !unarmed && gate == GrabRule::kEndNone && !pin.behind && GrabRule::PalmVerdictOf(pin) == GrabRule::kClosed)
                        pin.gated = GateRefuses(r, h, CA, CB, CR, pm);
                    else if (r.player)
                        g_gate[h].said = 0;
                    o = GrabRule::PalmStep(r.grab[h], pin);
                    P2Tick(r, h, pm, o, a_gate[h], gate, hard, CA, CB, CR, reachU);
                    if (LogOn() && (o.verdict != r.grabVerdict[h] || o.edge != 0 || o.candDrop)) {
                        std::string tail = o.edge > 0 ? " -> GRAB (palm rule)" : o.edge < 0 ? fmt::format(" -> released: {}", GrabRule::EndName(o.why))
                                         : o.candDrop ? " -> the AROUND rule's dwell dropped" : "";
                        if (gate != GrabRule::kEndNone && (o.verdict == GrabRule::kSelected || o.verdict == GrabRule::kClosed)) tail += fmt::format(" (blocked: {})", GrabRule::EndName(gate));
                        if (pin.behind && gate == GrabRule::kEndNone && o.verdict == GrabRule::kClosed && !r.grab[h].on) tail += " (no grab: the BACK of your hand faces it) [hsGrabSide 1]";
                        if (pin.gated) tail += " (no grab: THE GATE - HSHL GRAB GATE says why) " + GateNums();
                        if (unarmed && gate == GrabRule::kEndNone && o.verdict == GrabRule::kClosed && o.edge == 0 && !pin.behind)
                            tail += " (no grab: your hand came CLOSED - open it within reach, then close) [hsGrabNeedOpen 1]";
                        logger::info("HSHL GRAB SELECT {:08X} '{}' hand {}: {}{} | palm {} from {} shaft ({}{}) | reach {:.2f} u = {} | {} | {} [{}]",
                                     r.id, r.name, HandName(h), GrabRule::PalmVerdictName(o.verdict), tail,
                                     pm.ok ? fmt::format("{:.2f} u", pm.dU) : std::string("-"), r.player ? "your" : "his", CapName(r, pm.ok ? pm.g.cap : -1),
                                     pm.ok ? fmt::format(", {}{}", pm.g.side > 0.f ? "palm side" : "behind your hand", pm.g.pastTip ? ", past its tip" : "") : std::string(),
                                     reachU, PalmReachName(),
                                     r.player ? fmt::format("curl {} (>= {:.0f} = closed)", pm.curl >= 0.f ? fmt::format("{:.0f} deg", pm.curl) : std::string("-"), GrabCurlDeg())
                                              : std::string("no curl test (HIGGS holds him: its finger pose)"),
                                     hard ? (r.rigidOn ? "hard (the one body)" : "hard (the chain)") : "not hard", GrabTag(r, mode));
                    }
                    r.grabVerdict[h] = o.verdict;
                }

                if (o.edge > 0 && mode >= 2 && !r.grabHeld) {
                    r.grabHeld    = true;
                    r.grabHand    = h;
                    r.grabRod     = rod;
                    r.grabStartMs = now;
                    r.grabFrames  = 0;
                    r.grabErrMax  = 0.f;
                    r.stroke      = GrabRule::Stroke{};
                    r.grabPalm    = palm;
                    r.palmStartU  = pm.dU;
                    r.palmAxisMaxU = r.palmLagMaxU = r.palmLagHoldMaxU = 0.f;
                    r.palmLogMs   = now;
                    r.lagRun      = GrabRule::LagRun{};
                    r.firstN      = 99;
                    r.com0Ok      = false;
                    if (!r.player && palm && NpcPullOn()) {
                        r.firstN      = 0;
                        r.firstNextMs = now;
                        static const RE::BSFixedString kCom("NPC COM [COM ]");
                        if (const RE::NiAVObject* cn = r.rootHold ? r.rootHold->GetObjectByName(kCom) : nullptr) {
                            r.com0[0] = cn->world.translate.x; r.com0[1] = cn->world.translate.y; r.com0[2] = cn->world.translate.z;
                            r.com0Ok = Finite(r.com0, 3);
                        }
                    }
                    if (r.player) {
                        g_playerHeld.store(true, std::memory_order_relaxed);
                        if (!g_grabIgnore.load(std::memory_order_relaxed)) {
                            g_grabIgnore.store(true, std::memory_order_relaxed);
                            GrabRefilter(r);
                        }
                    }
                    float sh = 0.f;
                    const bool   gOk = palm ? pm.ok : m.grip;
                    const float* gX  = palm ? pm.g.X : m.X;
                    if (gOk) {
                        const float d[3] = { gX[0] - P0[0], gX[1] - P0[1], gX[2] - P0[2] };
                        const float L = Dist3(CA[kLinks - 1], P0);
                        sh = L > 1e-4f ? Len3(d) / L : 0.f;
                    }
                    if (LogOn() && !palm)
                        logger::info("HSHL GRAB START {:08X} '{}' hand {} at {:.2f} of the shaft ({}) - PPB's base muscle aims it at your hand (hsGrabHz {:.1f} / {:.2f}), "
                                     "your hands pass through it while held{}", r.id, r.name, HandName(h), sh, rod ? "the one body" : fmt::format("the chain, link {}", m.cap + 1),
                                     GrabHz(), GrabZeta(), r.player ? "" : fmt::format(" | HIS shaft (hsGrabNpc 1): HIGGS keeps holding him ({}) - drag along", HiggsHoldsText(r)));
                    else if (LogOn())
                        logger::info("HSHL GRAB START {:08X} '{}' hand {} (palm rule) at {:.2f} of the shaft ({}) - your palm was {:.2f} u off its surface ({}), pulled INTO your "
                                     "palm (hsGrabHz {:.1f} / {:.2f}; reach {:.2f} u = {}; seat hsGrabSeatU {:.2f} u) | the palm's normal to your curled fingers {} | your hands pass "
                                     "through it while held{}{}", r.id, r.name, HandName(h), sh, rod ? "the one body" : fmt::format("the chain, link {}", pm.g.cap + 1), pm.dU,
                                     pm.g.side > 0.f ? "palm side" : "behind your hand", GrabHz(), GrabZeta(), reachU, PalmReachName(), seatU,
                                     pm.tipDot <= 1.5f ? fmt::format("{:+.2f} (+ = the normal points where your fingers curl)", pm.tipDot) : std::string("- (no Finger22)"),
                                     r.player ? std::string() : fmt::format(" | HIS shaft (hsGrabNpc 2): HIGGS holds him by {}, its finger values {} (slot 29) - drag along",
                                                                            HiggsHoldsText(r), HiggsFingText(r, h)), B95StartTail(r) + B99StartTail(r, h, pm));
                } else if (o.edge > 0 && mode >= 2 && LogOn())
                    logger::info("HSHL GRAB START {:08X} '{}' hand {}: a second hand - your other hand holds it, the drive follows that one", r.id, r.name, HandName(h));
                if (o.edge < 0 && r.grabHeld && r.grabHand == h)
                    GrabEndHold(r, h, (!r.player && o.why == GrabRule::kEndHiggs) ? "higgs (HIGGS let go of him / holds another)" : GrabRule::EndName(o.why), o.heldS);
            }

            if (r.grabHeld && mode < 2) GrabEndHold(r, r.grabHand, r.player ? "off (hsGrab below 2)" : "off (hsGrabNpc 0)", static_cast<float>(now - r.grabStartMs) / 1000.f);

            if (r.grabHeld && r.grabHand >= 0 && r.gripOk[r.grabHand]) {
                ++r.grabFrames;
                const float g  = Dist3(r.gripX[r.grabHand], P0) * kH2S;
                const float su = GrabStrokeU() * (r.gen[1] ? r.gen[1]->world.scale : 1.f);
                if (!r.stroke.live) GrabRule::StrokeBegin(r.stroke, g, now);
                const double c = GrabRule::StrokeStep(r.stroke, g, su, now);
                if (c > 0.0 && r.player) g_grabCreditMs.fetch_add(static_cast<std::uint32_t>(c), std::memory_order_relaxed);
                if (r.player) OCumStroke(r, g, Dist3(CA[kLinks - 1], P0) * kH2S, now);
            }

            if (r.grabHeld && palm && r.grabHand >= 0 && r.gripOk[r.grabHand]) {
                const int gh = r.grabHand;
                r.grabPalm        = true;
                r.palmAxisMaxU    = (std::max)(r.palmAxisMaxU, r.palmAxisU[gh]);
                r.palmLagMaxU     = (std::max)(r.palmLagMaxU, r.palmLagU[gh]);
                GrabRule::LagStep(r.lagRun, r.palmLagU[gh], r.grab[gh].miss == 0);
                r.palmLagHoldMaxU = r.lagRun.holdMax;
                const float capR = (r.grabCap[gh] >= 0 && r.grabCap[gh] < kLinks) ? CR[r.grabCap[gh]] * kH2S : 0.f;
                if (r.firstN <= 10 && now >= r.firstNextMs) {
                    const float t = GrabRule::PullRampT(PullRampOn(), now, r.grabStartMs, g_higgsLerpS >= 0.f ? g_higgsLerpS : kHiggsLerpDefS);
                    float       mv = -1.f;
                    static const RE::BSFixedString kCom("NPC COM [COM ]");
                    if (const RE::NiAVObject* cn = (r.com0Ok && r.rootHold) ? r.rootHold->GetObjectByName(kCom) : nullptr) {
                        const float c[3] = { cn->world.translate.x - r.com0[0], cn->world.translate.y - r.com0[1], cn->world.translate.z - r.com0[2] };
                        mv = Len3(c);
                    }
                    if (LogOn())
                        logger::info("HSHL GRAB FIRST {:08X} '{}' hand {} t {:.1f} s: his axis off your palm's target {:.2f} u (the spring's own target, the ramp: {:.2f} u off his axis point, {:.0f} % in) | your "
                                     "palm {:+.2f} u off his shaft's surface | his COM moved {} since the grab [hsGrabPullRamp {}]", r.id, r.name, HandName(gh),
                                     static_cast<float>(now - r.grabStartMs) / 1000.f, r.palmLagU[gh], r.palmLagU[gh] * t, t * 100.f, r.palmAxisU[gh] - capR,
                                     mv >= 0.f ? fmt::format("{:.2f} u", mv) : std::string("- (his COM node not read)"), PullRampOn() ? 1 : 0);
                    ++r.firstN;
                    r.firstNextMs += 100;
                }
                if (Log2() && now - r.palmLogMs >= 1000) {
                    logger::info("HSHL GRAB HOLD {:08X} '{}' hand {} (palm rule): {} frames held, {:.1f} s | the palm to the shaft's axis now {:.2f} / max {:.2f} u (seated = "
                                 "its radius {:.2f} + hsGrabSeatU {:.2f}) | its axis off your palm's target now {:.2f} / max {:.2f} u (0 = seated) | the drive {:.1f} deg off "
                                 "at most this hold | strokes {} | hsGrabHz {:.1f}{}", r.id, r.name, HandName(gh), r.grabFrames, static_cast<float>(now - r.grabStartMs) / 1000.f,
                                 r.palmAxisU[gh], r.palmAxisMaxU, capR, seatU, r.palmLagU[gh], r.palmLagMaxU, r.grabErrMax, r.stroke.strokes, GrabHz(),
                                 HoldTurnSwingTail(r, gh) + FeedTail(r) + HeldTail(r));
                    r.palmLogMs    = now;
                    r.palmAxisMaxU = r.palmLagMaxU = 0.f;
                    r.feedSpinMax  = 0.f;
                }
            } else if (r.grabHeld && !palm)
                r.grabPalm = false;

            if (r.player && !r.grabHeld && g_grabIgnore.load(std::memory_order_relaxed) && clear && !PassEarlyHeld(r)) {
                g_grabIgnore.store(false, std::memory_order_relaxed);
                GrabRefilter(r);
                if (LogOn()) logger::info("HSHL GRAB CLEAR {:08X} '{}': both hands clear of the shaft - your hands collide with it again", r.id, r.name);
            }
        }

        std::string HoldTurnSwingTail(const Rig& r, int gh) {
            std::string s;
            if (r.player && gh >= 0 && gh < 2 && g_wh[gh].wrote) {
                static const RE::BSFixedString kF[2][2] = { { RE::BSFixedString("NPC R Finger10 [RF10]"), RE::BSFixedString("NPC R Finger20 [RF20]") },
                                                            { RE::BSFixedString("NPC L Finger10 [LF10]"), RE::BSFixedString("NPC L Finger20 [LF20]") } };
                RE::NiAVObject*       hn = r.rootHold ? r.rootHold->GetObjectByName(Hand3Name(gh)) : nullptr;
                const RE::NiAVObject* f1 = hn ? hn->GetObjectByName(kF[gh][0]) : nullptr;
                const RE::NiAVObject* f2 = hn ? hn->GetObjectByName(kF[gh][1]) : nullptr;
                float a[3], P[3], N[3], ro = 0.f, ya = 0.f, pi = 0.f;
                if (f1 && f2 && ShaftDir(r, r.grabCap[gh], a)) {
                    const float w0[3] = { hn->world.translate.x, hn->world.translate.y, hn->world.translate.z };
                    const float i0[3] = { f1->world.translate.x, f1->world.translate.y, f1->world.translate.z };
                    const float m0[3] = { f2->world.translate.x, f2->world.translate.y, f2->world.translate.z };
                    if (GrabRule::PalmFrame(w0, i0, m0, gh == 1, P, N) && GrabRule::TurnSplit(g_wh[gh].rd, a, N, ro, ya, pi))
                        s += fmt::format(" | A2's turn now (last frame) = roll about the shaft {:+.0f} / yaw about your palm's normal {:+.0f} / pitch {:+.0f} deg", ro, ya, pi);
                }
            }
            float B[9], right = 0.f, up = 0.f;
            if (r.swingFrame + 1 >= g_frame && r.swingFrame > 0 && r.rootHold) {
                E::RotFromNi(r.rootHold->world.rotate, B);
                if (GrabRule::SwingInBody(r.swingAim, r.swingNow, B, right, up))
                    s += fmt::format(" | the shaft's base {:+.0f} deg to {} right / {:+.0f} deg up off its animated aim ({} body's frame)", right, r.player ? "your" : "his", up,
                                     r.player ? "your" : "his");
            }
            return s;
        }

        void SwingKeep(Rig& r, const float a_aimW[9], const float a_now[9]) {
            r.swingAim[0] = a_aimW[1]; r.swingAim[1] = a_aimW[4]; r.swingAim[2] = a_aimW[7];
            r.swingNow[0] = a_now[1];  r.swingNow[1] = a_now[4];  r.swingNow[2] = a_now[7];
            r.swingFrame  = g_frame;
        }

        void PoseTick(Rig& r, const float a_RB[kLinks][9], const float a_PB[kLinks][3]) {
            if (!LogOn()) return;
            const std::uint64_t now = NowMs();
            if (now - r.poseLogMs < 250) return;
            r.poseLogMs     = now;
            const bool hard = r.player ? (HardRigidOn() ? r.rigidOn : r.chainHard) : r.rigidOn;
            if (!hard) return;
            float Rr[9]{ 1, 0, 0, 0, 1, 0, 0, 0, 1 }, Pr[3]{};
            const bool rod = r.rigidOn && r.rod && E::BodyTransform(E::HkOf(r.rod), Rr, Pr) && GoodRot(Rr) && Finite(Pr, 3);
            float CA[kLinks][3], CB[kLinks][3], CR[kLinks];
            if ((r.rigidOn && !rod) || !ShaftCaps(r, rod, Rr, Pr, a_RB, a_PB, CA, CB, CR)) return;
            RE::NiAVObject* root = r.player ? r.rootHold.get() : HandRoot3D();
            const float     reach = PalmReachU();
            for (int h = 0; h < 2; ++h) {
                GrabRule::Pose  pc, pd;
                RE::NiAVObject* hc = FirstPersonHand(h, nullptr);
                RE::NiAVObject* hd = root ? root->GetObjectByName(Hand3Name(h)) : nullptr;
                const bool      turned = g_wh[h].wrote && g_wh[h].rdFrame + 1 >= g_frame;
                HandPoseOf(r, hc, h, nullptr, CA, CB, CR, pc);
                HandPoseOf(r, hd, h, turned ? g_wh[h].rd : nullptr, CA, CB, CR, pd);
                const float dc = pc.ok ? pc.dPalm * kH2S : 3.0e38f, dd = pd.ok ? pd.dPalm * kH2S : 3.0e38f;
                if (!((dc < dd ? dc : dd) <= reach)) continue;
                logger::info("HSHL POSE {:08X} '{}' hand {} ({} shaft, {}) | controller hand: {} | drawn hand{}: {} | reach {:.2f} u [hsGrab {} / hsGrabNpc {}]", r.id, r.name,
                             HandName(h), r.player ? "your" : "his", r.grab[h].on ? "held by this hand" : (r.higgsHand[h] ? "HIGGS holds him with this hand" : "not held"),
                             PoseText(pc), turned ? " (A2's last turn)" : "", PoseText(pd), reach, GrabMode(), NpcGrabKey());
            }
        }

        constexpr float kHitGapU = 0.25f;
        struct HerCap { int child; float a[3], b[3], r; };
        void HerCaps(const RE::hkpRigidBody* a_rb, std::vector<HerCap>& o) {
            o.clear();
            const RE::hkpShape* s = a_rb->collidable.shape;
            if (!E::IsLikelyPointer(s)) return;
            const auto cap = [&](const RE::hkpShape* c, int i) {
                if (!E::IsLikelyPointer(c) || c->type != RE::hkpShapeType::kCapsule) return;
                const auto* cs = static_cast<const RE::hkpCapsuleShape*>(c);
                alignas(16) float va[4], vb[4];
                _mm_store_ps(va, cs->vertexA.quad);
                _mm_store_ps(vb, cs->vertexB.quad);
                HerCap h{ i, { va[0], va[1], va[2] }, { vb[0], vb[1], vb[2] }, cs->radius };
                if (Finite(h.a, 3) && Finite(h.b, 3) && std::isfinite(h.r) && h.r > 0.f) o.push_back(h);
            };
            if (s->type == RE::hkpShapeType::kCapsule) cap(s, 0);
            else if (s->type == RE::hkpShapeType::kList) {
                const auto* l = static_cast<const RE::hkpListShape*>(s);
                const int   n = static_cast<int>(l->childInfo.size());
                if (n < 0 || n > 4096) return;
                for (int i = 0; i < n; ++i) cap(l->childInfo[i].shape, i);
            }
        }

        const HitBody& HitBodyOf(Rig& r, const RE::hkpRigidBody* a_rb, std::uint32_t a_word) {
            const auto key = reinterpret_cast<std::uintptr_t>(a_rb);
            if (const auto it = r.hitBody.find(key); it != r.hitBody.end()) return it->second;
            HitBody hb;
            const std::uint32_t layer = a_word & 0x7Fu, part = (a_word >> 8) & 0x1Fu, grp = a_word >> 16;
            hb.part = part;
            RE::Actor* her = nullptr;
            if (auto* pl = RE::ProcessLists::GetSingleton())
                for (auto& hd : pl->highActorHandles) {
                    auto  ap = hd.get();
                    auto* a  = ap.get();
                    if (!a || a->IsPlayerRef() || !a->Get3D(false)) continue;
                    const std::uint32_t comW = WordOfHk(GrabDiag::SlotBodyRaw(a, 11, false));
                    const std::uint32_t ownG = ((comW & 0x7Fu) == 8 || (comW & 0x7Fu) == 32 || (comW & 0x7Fu) == 33) ? (comW >> 16) : 0u;
                    if (ownG && ownG == grp) { her = a; break; }
                }
            if (her) {
                hb.her     = her->GetFormID();
                hb.herName = her->GetName() ? her->GetName() : "";
                if (layer == kLayerHiggs) {
                    hb.kind     = 2;
                    hb.bodyName = fmt::format("her World Collider ({} part {})", part >= 19u && part <= 22u ? "core" : (part == 18u ? "tail" : (part == 28u ? "leg set" : "limb")), part);
                } else {
                    hb.kind = 1;
                    for (int slot = 0; slot < 12 && hb.slot < 0; ++slot)
                        for (int side = 0; side < 2; ++side)
                            if (GrabDiag::SlotBodyRaw(her, slot, side != 0) == static_cast<const void*>(a_rb)) { hb.slot = slot; hb.left = side != 0; break; }
                    const char* nn = hb.slot >= 0 ? GrabDiag::SlotNodeName(hb.slot, hb.left) : nullptr;
                    hb.bodyName = hb.slot >= 0 ? fmt::format("her body '{}' ({}{}, slot {})", nn ? nn : "?", hb.left ? "left " : "", GrabDiag::SlotLabel(hb.slot), hb.slot)
                                               : fmt::format("her body (layer {} part {}; not one of PPB's 12 slots)", layer, part);
                }
            }
            return r.hitBody.emplace(key, std::move(hb)).first->second;
        }
        void HitTick(Rig& r, const float a_RB[kLinks][9], const float a_PB[kLinks][3]) {
            if (!LogOn() || !r.player || r.pcw) return;
            const std::uint64_t now = NowMs();
            if (now - r.hitLogMs < 100) return;
            r.hitLogMs = now;
            float Rr[9]{ 1, 0, 0, 0, 1, 0, 0, 0, 1 }, Pr[3]{};
            const bool rod = r.rigidOn && r.rod && E::BodyTransform(E::HkOf(r.rod), Rr, Pr) && GoodRot(Rr) && Finite(Pr, 3);
            float CA[kLinks][3], CB[kLinks][3], CR[kLinks];
            if ((r.rigidOn && !rod) || !ShaftCaps(r, rod, Rr, Pr, a_RB, a_PB, CA, CB, CR)) return;
            std::vector<std::pair<const RE::hkpRigidBody*, std::uint32_t>> partners;
            const auto scan = [&](void* a_bhk) {
                auto* rb = static_cast<RE::hkpRigidBody*>(E::HkOf(a_bhk));
                if (!rb) return;
                for (const auto& en : rb->collidable.collisionEntries) {
                    const auto* pc = en.partner;
                    const auto  pv = reinterpret_cast<std::uintptr_t>(pc);
                    if (pv < 0x10000u || (pv & 7u) != 0u || pv > 0x00007FFFFFFFFFFFull) continue;
                    if (pc->broadPhaseHandle.type != 1) continue;
                    const std::uint32_t f = pc->broadPhaseHandle.collisionFilterInfo.filter, layer = f & 0x7Fu, part = (f >> 8) & 0x1Fu, grp = f >> 16;
                    const bool rag = layer == 8u || layer == 32u || layer == 33u;
                    const bool wc  = layer == kLayerHiggs && ((part >= 18u && part <= 22u) || (part >= 11u && part <= 13u) || part == 28u);
                    if (!(rag || wc) || (r.owner && grp == r.owner)) continue;
                    const auto* ob = static_cast<const RE::hkpRigidBody*>(pc->GetOwner());
                    if (!E::IsLikelyPointer(ob) || static_cast<const RE::hkpCollidable*>(&ob->collidable) != static_cast<const RE::hkpCollidable*>(pc)) continue;
                    bool have = false;
                    for (const auto& p : partners) have = have || p.first == ob;
                    if (!have) partners.emplace_back(ob, f);
                }
            };
            if (rod) scan(r.rod);
            else
                for (int k = 0; k < kLinks; ++k) scan(r.link[k].bhk);
            for (auto& h : r.hits) h.seen = false;
            std::vector<HerCap> caps;
            for (const auto& [ob, word] : partners) {
                const HitBody& hb = HitBodyOf(r, ob, word);
                if (hb.kind == 0) continue;
                float R[9], P[3];
                if (!E::BodyTransform(const_cast<RE::hkpRigidBody*>(ob), R, P) || !GoodRot(R) || !Finite(P, 3)) continue;
                HerCaps(ob, caps);
                const CapsuleDescriptor::FamilyDesc* fam = nullptr;
                if (hb.kind == 1 && hb.slot >= 0)
                    if (auto* her = RE::TESForm::LookupByID<RE::Actor>(hb.her)) fam = CapsuleDescriptor::NewFamilyOf(her);
                for (const auto& c : caps) {
                    float wa[3], wb[3];
                    E::MulVec(R, c.a, wa);
                    E::MulVec(R, c.b, wb);
                    for (int i = 0; i < 3; ++i) { wa[i] += P[i]; wb[i] += P[i]; }
                    for (int k = 0; k < kLinks; ++k) {
                        const float gap = (std::sqrt(SegSegDist2(CA[k], CB[k], wa, wb)) - CR[k] - c.r) * kH2S;
                        if (!std::isfinite(gap) || gap > kHitGapU) continue;
                        const std::uint64_t key = (static_cast<std::uint64_t>(hb.her) << 32) | (static_cast<std::uint64_t>((hb.slot + 1) & 0xFF) << 24) |
                                                  (static_cast<std::uint64_t>(hb.left ? 1 : 0) << 23) | (static_cast<std::uint64_t>(hb.kind & 3) << 21) |
                                                  (static_cast<std::uint64_t>((c.child + 1) & 0xFFF) << 8) | (static_cast<std::uint64_t>(hb.kind == 2 ? hb.part : 0u) << 4) |
                                                  static_cast<std::uint64_t>(k & 0xF);
                        HitOne* h = nullptr;
                        for (auto& x : r.hits) if (x.key == key) { h = &x; break; }
                        if (!h) {
                            HitOne n;
                            n.key = key; n.her = hb.her; n.cap = k; n.child = c.child; n.startMs = now; n.sayMs = now;
                            const CapsuleDescriptor::ChildDesc* row = fam ? CapsuleDescriptor::RowIn(fam, hb.slot, hb.left, c.child) : nullptr;
                            const char* area = row ? CapsuleDescriptor::AreaName(row->area) : nullptr;
                            n.text = fmt::format("your shaft's capsule {} ({}, r {:.2f} u) on '{}' {:08X} - {}, capsule {} '{}'{} (r {:.2f} u)", k + 1,
                                                 rod ? "the one body" : fmt::format("link {}", k + 1), CR[k] * kH2S, hb.herName, hb.her, hb.bodyName, c.child,
                                                 row && row->name ? row->name : (fam ? "unnamed" : "her family not read"), area ? fmt::format(", {}", area) : std::string(),
                                                 c.r * kH2S);
                            r.hits.push_back(std::move(n));
                            h = &r.hits.back();
                            logger::info("HSHL HIT {:08X} '{}' ON: {} - {:.2f} u {}", r.id, r.name, h->text, std::fabs(gap), gap <= 0.f ? "deep" : "apart");
                        }
                        h->seen    = true;
                        h->deepMax = (std::max)(h->deepMax, -gap);
                        h->deepSec = (std::max)(h->deepSec, -gap);
                        ++h->reads;
                    }
                }
            }
            for (auto it = r.hits.begin(); it != r.hits.end();) {
                if (!it->seen) {
                    logger::info("HSHL HIT {:08X} '{}' OFF after {:.1f} s: {} - deepest {:.2f} u", r.id, r.name, static_cast<float>(now - it->startMs) / 1000.f, it->text, it->deepMax);
                    it = r.hits.erase(it);
                    continue;
                }
                if (now - it->sayMs >= 1000) {
                    logger::info("HSHL HIT {:08X} '{}' HOLD {:.1f} s: {} - deepest {:.2f} u this second ({} reads)", r.id, r.name, static_cast<float>(now - it->startMs) / 1000.f,
                                 it->text, it->deepSec, it->reads);
                    it->sayMs   = now;
                    it->deepSec = -1.0e9f;
                    it->reads   = 0;
                }
                ++it;
            }
        }

        void GrabRigDown(Rig& r) {
            if (r.grabHeld && r.grabHand >= 0) {
                r.grab[1 - r.grabHand] = GrabRule::State{};
                GrabEndHold(r, r.grabHand, "rig down", static_cast<float>(NowMs() - r.grabStartMs) / 1000.f);
            }
            r.grab[0] = r.grab[1] = GrabRule::State{};
            r.grabHeld = false;
            r.grabHand = -1;
            g_playerHeld.store(false, std::memory_order_relaxed);
            g_grabIgnore.store(false, std::memory_order_relaxed);
        }

        void HiggsHandsOn(Rig& r, RE::Actor* a) {
            r.higgsHand[0] = r.higgsHand[1] = false;
            r.higgsBusy[0] = r.higgsBusy[1] = false;
            if (!(HiggsHeldIgnoreOn() || NpcGrabMode() > 0 || r.ignOn || r.grabHeld)) { r.higgsHandWas[0] = r.higgsHandWas[1] = false; return; }
            auto* hig = Interop::GetHiggs();
            if (hig && a)
                for (int h = 0; h < 2; ++h) {
                    r.higgsBusy[h] = hig->IsHoldingObject(h == 1);
                    if (!r.higgsBusy[h]) continue;
                    auto* ref = hig->GetGrabbedObject(h == 1);
                    if (!ref || ref->GetFormID() != a->GetFormID()) continue;
                    r.higgsHand[h] = true;
                    if (r.higgsHandWas[h] && !r.higgsNode.empty()) continue;
                    if (hig->GetBuildNumber() >= kHiggsNodeNameBuild) {
                        const RE::BSFixedString n = hig->GetGrabbedNodeName(h == 1);
                        r.higgsNode = fmt::format("HIGGS {} '{}'", HandName(h), n.c_str() ? n.c_str() : "");
                        r.higgsNodeRaw[h] = n.c_str() ? n.c_str() : "";
                    } else
                        r.higgsNode = fmt::format("HIGGS {} (its node not readable: HIGGS build {})", HandName(h), hig->GetBuildNumber());
                    if (NpcGrabMode() >= 3) {
                        hig->GetFingerValues(h == 1, r.higgsFing[h]);
                        r.higgsFingOk[h] = true;
                    }
                }
            for (int h = 0; h < 2; ++h)
                if (r.higgsHand[h] && !r.higgsHandWas[h] && r.nodeNamed[h]) GrabNodeTaken(r, h);
            r.higgsHandWas[0] = r.higgsHand[0];
            r.higgsHandWas[1] = r.higgsHand[1];
        }

        void NpcGrabGates(Rig& r, int o_gate[2]) {
            if (NpcGrabMode() >= 3) PalmReachRead();
            auto* ui = RE::UI::GetSingleton();
            const int g = (ui && ui->GameIsPaused()) ? GrabRule::kEndMenu : (ActorInScene(RE::PlayerCharacter::GetSingleton()) ? GrabRule::kEndScene : GrabRule::kEndNone);
            for (int h = 0; h < 2; ++h) {
                const bool wpn = g == GrabRule::kEndNone && HandHoldsWeapon(h);
                o_gate[h]   = GrabRule::NpcHandGate(g, wpn, r.higgsHand[h]);
                r.p2Free[h] = GrabRule::NpcHandFree(g, wpn, r.higgsBusy[h]);
            }
        }

        bool ShaftReachedByBoxes(const Rig& r, const float a_RB[kLinks][9], const float a_PB[kLinks][3]) {
            float Rr[9]{ 1, 0, 0, 0, 1, 0, 0, 0, 1 }, Pr[3]{};
            const bool rod = r.rigidOn && r.rod && E::BodyTransform(E::HkOf(r.rod), Rr, Pr) && GoodRot(Rr) && Finite(Pr, 3);
            if (r.rigidOn && !rod) return true;
            float CA[kLinks][3], CB[kLinks][3], CR[kLinks];
            if (!ShaftCaps(r, rod, Rr, Pr, a_RB, a_PB, CA, CB, CR)) return true;
            float bc[8][3], bt[8][3];
            const int   nb   = BoxSegs(r, bc, bt);
            const float rBox = (std::max)(0.f, ObjectHold::HandBoxIdxHalfT());
            for (int k = 0; k < kLinks; ++k) {
                const float reach = CR[k] + rBox;
                for (int i = 0; i < nb; ++i)
                    if (SegSegDist2(CA[k], CB[k], bc[i], bt[i]) <= reach * reach) return true;
            }
            return false;
        }

        void SetHandIgnore(Rig& r, bool a_on) {
            if (r.slot < 0) return;
            const std::uint32_t bit = 1u << static_cast<unsigned>(r.slot);
            if (a_on) g_handIgnMask.fetch_or(bit, std::memory_order_relaxed);
            else g_handIgnMask.fetch_and(~bit, std::memory_order_relaxed);
            r.ignOn = a_on;
            if (!r.pcw || !g_rw || !g_tid) return;
            void*         b[kLinks + 2];
            std::uint32_t n = 0;
            for (int k = 0; k < kLinks; ++k) if (r.link[k].bhk) b[n++] = r.link[k].bhk;
            if (r.rod) b[n++] = r.rod;
            if (r.scrBody) b[n++] = r.scrBody;
            if (n) g_rw->RefilterBodies(g_tid, r.id, b, n, PPBRW::kRefilterFull);
        }

        void IgnoreTick(Rig& r) {
            const bool held  = HiggsHeldIgnoreOn() && (r.higgsHand[0] || r.higgsHand[1]);
            const bool early = PassEarlyHeld(r);
            if (held || r.grabHeld || early) {
                r.ignClear = 0;
                if (!r.ignOn) {
                    SetHandIgnore(r, true);
                    r.ignReach = true;
                    if (LogOn())
                        logger::info("HSHL HIGGSHELD {:08X} '{}' ON (who held: {}) - your hands / finger boxes / weapon pass through his shaft ({}) [hsHiggsHeldIgnore {}, hsGrabNpc {}]",
                                     r.id, r.name, (r.higgsHand[0] || r.higgsHand[1]) ? HiggsHoldsText(r) : std::string("nobody - HIGGS holds nothing of him"),
                                     held ? "HIGGS holds him" : (r.grabHeld ? "your PPB hold on his shaft" : "your palm near his shaft (hsGrabPassEarly 1)"), HiggsHeldIgnoreOn() ? 1 : 0,
                                     NpcGrabKey());
                }
                return;
            }
            if (!r.ignOn) return;
            r.ignClear = r.ignReach ? 0 : r.ignClear + 1;
            if (r.ignClear < GrabRule::kMissEnd) return;
            SetHandIgnore(r, false);
            r.ignClear = 0;
            if (LogOn())
                logger::info("HSHL HIGGSHELD {:08X} '{}' OFF (who held: {}) - HIGGS let go, no hold, no finger box on his shaft for {} windows: your hands collide with it again",
                             r.id, r.name, r.higgsNode.empty() ? std::string("-") : r.higgsNode, GrabRule::kMissEnd);
        }

        void NpcRigDown(Rig& r) {
            GrabNodeOff(r, 0, "his rig went");
            GrabNodeOff(r, 1, "his rig went");
            if (r.grabHeld && r.grabHand >= 0) {
                r.grab[1 - r.grabHand] = GrabRule::State{};
                GrabEndHold(r, r.grabHand, "rig down", static_cast<float>(NowMs() - r.grabStartMs) / 1000.f);
            }
            if (r.ignOn && r.slot >= 0) {
                g_handIgnMask.fetch_and(~(1u << static_cast<unsigned>(r.slot)), std::memory_order_relaxed);
                r.ignOn = false;
                if (LogOn()) logger::info("HSHL HIGGSHELD {:08X} '{}' OFF (who held: {}) - his rig went", r.id, r.name, r.higgsNode.empty() ? std::string("-") : r.higgsNode);
            }
        }

        const char* GuideKindName(int a_k) { return a_k == 1 ? "anal" : "vaginal"; }

        std::string RodFricBack(const Rig& r) {
            const auto* rb = r.rod ? static_cast<const RE::hkpRigidBody*>(E::HkOf(r.rod)) : nullptr;
            if (!rb) return std::string();
            return fmt::format(" [read back from the body: friction {:.2f}, restitution {:.2f}]", rb->material.friction, rb->material.restitution);
        }

        bool GuideSay(Rig& r, int a_type) {
            if (r.gwSaidHer != r.guideHer || r.gwSaidKind != r.guideKind) { r.gwSaidHer = r.guideHer; r.gwSaidKind = r.guideKind; r.gwSaidMask = 0; }
            const std::uint32_t bit = 1u << a_type;
            if (r.gwSaidMask & bit) return false;
            r.gwSaidMask |= bit;
            ++r.gwSaid;
            return true;
        }
        void GuideOff(Rig& r, const std::string& a_why, bool a_byReach = false) {
            if (!r.guideOn) return;
            ++r.gwEdges;
            if (LogOn() && (!a_byReach || GuideSay(r, 3)))
                logger::info("HSHL GUIDE OFF {:08X} '{}' {} ({}) | it aimed {:.1f} s, {} frame(s) [hsGuide {}]", r.guideHer, r.guideHerName, GuideKindName(r.guideKind), a_why,
                             static_cast<float>(NowMs() - r.guideOnMs) / 1000.f, r.guideOnFrames, GuideMode());
            r.guideOn = r.guideIn = false;
            r.guideHer  = 0;
            r.guideKind = -1;
            r.guideHerName.clear();
        }

        void RodWeightTick(Rig& r) {
            const float want = RodKg();
            if (want == r.rodKg || want == r.rodKgNo) return;
            float      was = 0.f, now = 0.f, inv[3]{};
            void*const hk = E::HkOf(r.rod);
            (void)E::ReadBackMass(hk, was, inv);
            const bool ok = hk && E::SetMassLive(hk, want);
            (void)E::ReadBackMass(hk, now, inv);
            if (LogOn())
                logger::info("HSHL RIGID WEIGHT {:08X} '{}': your one body {:.2f} -> {:.2f} kg {} (inverse inertia now {:.3f} / {:.3f} / {:.3f}) [hsRodKg {:.1f}; 12 = B114]", r.id, r.name, was, now,
                             ok ? "at once, read back from the body" : "REFUSED - it keeps its weight until it is made again", inv[0], inv[1], inv[2], want);
            if (ok) { r.rodKg = want; r.rodKgNo = 0.f; }
            else r.rodKgNo = want;
        }

        bool RodTipLocal(const Rig& r, float o[3]) {
            int   bi = -1;
            bool  bA = true;
            float bd = -1.f;
            for (int k = 0; k < kLinks; ++k) {
                const float da = Len3(r.rodA[k]), db = Len3(r.rodB[k]);
                if (da > bd) { bd = da; bi = k; bA = true; }
                if (db > bd) { bd = db; bi = k; bA = false; }
            }
            if (bi < 0 || !(bd > 1e-5f)) return false;
            const float* q  = bA ? r.rodA[bi] : r.rodB[bi];
            const float* q2 = bA ? r.rodB[bi] : r.rodA[bi];
            const float  dv[3] = { q[0] - q2[0], q[1] - q2[1], q[2] - q2[2] };
            const float  dl = Len3(dv);
            for (int c = 0; c < 3; ++c) o[c] = q[c] + (dl > 1e-6f ? dv[c] / dl * r.rodR[bi] : 0.f);
            return Finite(o, 3);
        }

        float RodTipR(const Rig& r) {
            int   bi = -1;
            float bd = -1.f;
            for (int k = 0; k < kLinks; ++k) {
                const float da = Len3(r.rodA[k]), db = Len3(r.rodB[k]);
                if (da > bd) { bd = da; bi = k; }
                if (db > bd) { bd = db; bi = k; }
            }
            return bi >= 0 && std::isfinite(r.rodR[bi]) ? r.rodR[bi] : 0.f;
        }

        PpbPelvis::HisWas g_hisWas;
        bool              g_hisAsked = false;
        std::string GuideByText(const PpbPelvis::GuideCanalOut& gc) {
            if (!gc.byLine) return std::string();
            return gc.crossU >= 0.f ? fmt::format(" | WHICH OPENING (B114): your shaft's line goes in by her {} mouth, {:.2f} u off its middle (her wall {:.2f} u) [hsGuideByLine 1]",
                                                  GuideKindName(gc.kind), gc.crossU, gc.wallU)
                                    : std::string(" | WHICH OPENING (B114): your shaft's line goes in by none of hers yet [hsGuideByLine 1]");
        }
        std::string GuideLimitTail(const AimGuide::TurnOut& t, float a_coneDeg, float a_planeRad) {
            if (t.limit == AimGuide::kLimCone) return fmt::format(" - {} ({:.0f} deg)", AimGuide::LimitText(t.limit), a_coneDeg);
            if (t.limit == AimGuide::kLimPlanes) return fmt::format(" - {} ({:.0f} deg)", AimGuide::LimitText(t.limit), a_planeRad / kDeg);
            return fmt::format(" - {}", AimGuide::LimitText(t.limit));
        }

        std::string GuideWhereTail(const PpbPelvis::GuideCanalOut& gc, bool a_mid, bool a_hole, bool a_lead, bool a_in, float a_leadU, float a_tipRU) {
            if (!a_mid && !a_hole && !a_lead) return std::string();
            return fmt::format(" | WHERE (B112): {} | {} | {} [hsGuideMid {}, hsGuideInHole {}, hsGuideLine {}]",
                               a_mid ? fmt::format("the middle of her whole opening ({:.2f} u from your tip, {:.2f} u off its line)", gc.holeDistU, gc.holeRadialU)
                                     : std::string("her canal's origin (B111b)"),
                               a_hole ? fmt::format("in her entrance ring IN only inside it: its opened inner radius {:.2f} u + your tip's {:.2f} u = {} ({} of its capsules read)", gc.holeOpenU,
                                                    a_tipRU, a_in ? "IN" : "not in her hole", gc.holeN)
                                      : std::string("IN = inside her canal's wall (B111b)"),
                               a_lead ? fmt::format("your tip onto her canal's line: the point {:+.2f} u past her mouth at your shaft's own length from your base", a_leadU)
                                      : std::string("the point her mouth -> her END by her ring (B111b)"),
                               a_mid ? 1 : 0, a_hole ? 1 : 0, a_lead ? 1 : 0);
        }

        bool GuideAim(Rig& r, const float a_Rr[9], const float a_Pr[3], const float a_aimW[9], bool a_held, bool a_heldErr, const float a_e0[3], float io_e[3],
                      float a_coneDeg, float a_planeRad) {
            const int mode = GuideMode();
            if (mode == 0) { if (r.guideOn) GuideOff(r, "hsGuide 0"); return false; }
            if (!r.player || r.pcw) return false;
            if (!AimGuide::Active(mode, a_held)) { if (r.guideOn) GuideOff(r, "your hand grips your shaft - hsGuide 2: your hand alone aims it"); return false; }
            if (a_held && !a_heldErr) return false;
            float tL[3], tW[3];
            if (!RodTipLocal(r, tL)) return false;
            E::MulVec(a_Rr, tL, tW);
            float tipU[3];
            for (int c = 0; c < 3; ++c) tipU[c] = (a_Pr[c] + tW[c] + r.org[c]) * kH2S;
            const float reach = GuideReachU();
            PpbPelvis::GuideCanalOut gc;
            float                    baseU[3];
            for (int c = 0; c < 3; ++c) baseU[c] = (a_Pr[c] + r.org[c]) * kH2S;
            const bool               byLine = GuideByLineOn();
            bool                     found = PpbPelvis::GuideCanal(tipU, reach, gc, byLine ? baseU : nullptr, byLine ? &g_hisWas : nullptr);
            g_hisAsked = g_hisAsked || byLine;
            if (found && gc.byLine && gc.inside && !gc.inWalls) {
                gc.inside = false;
                if (!(gc.distU <= reach)) found = false;
            }
            if (found && AimGuide::ConeSet(T().hsGuideConeDeg)) {
                auto* her = RE::TESForm::LookupByID<RE::Actor>(gc.id);
                auto* you = RE::PlayerCharacter::GetSingleton();
                if (!her || !you || PpbApi::IsExcludedActor(her) || PpbApi::IsChildActor(her) || PpbApi::IsExcludedActor(you) || PpbApi::IsChildActor(you)) found = false;
            }

            const float heldU = a_held && r.grabPalm ? GuideHeldU() : 0.f;
            if (found && heldU > 0.f && !HeldGateOk(gc.id)) found = false;
            if (!found) {
                if (r.guideOn)
                    GuideOff(r, gc.women > 0 ? fmt::format("your tip left her: no mouth of hers within {:.1f} u (hsGuideReachU) and not in her canal", reach)
                                             : std::string("no woman's Havok openings stand near you now"), true);
                return false;
            }
            float M[3], En[3], T[3];

            const bool  bMid = GuideMidOn() && gc.holeOk, bHole = GuideInHoleOn() && gc.holeOk, bLead = GuideLineOn();
            const bool  inHer = (bHole && gc.inside) ? AimGuide::InHole(gc.inU, gc.ringU, gc.holeRadialU, gc.holeOpenU, RodTipR(r) * kH2S) : gc.inside;
            const float* Mu   = bMid ? gc.holeU : gc.mouthU;
            ToW(r, Mu, M);
            ToW(r, gc.endU, En);
            const float distU = bMid ? gc.holeDistU : gc.distU, radU = bMid ? gc.holeRadialU : gc.radialU;
            const float depth = (bHole && !inHer) ? 0.f : AimGuide::Depth01(gc.inU, gc.ringU);
            float       leadU = 0.f;
            if (bLead) {
                leadU = AimGuide::LineDepth(M, En, a_Pr, Len3(tL)) * kH2S;
                AimGuide::LeadPoint(M, En, leadU * kS2H, T);
            } else
                AimGuide::TargetPoint(M, En, depth, T);
            const float share   = AimGuide::Share(inHer, distU, radU, depth, reach);
            const float want[3] = { T[0] - a_Pr[0], T[1] - a_Pr[1], T[2] - a_Pr[2] };
            AimGuide::Win w;
            w.y[0] = a_aimW[1]; w.y[1] = a_aimW[4]; w.y[2] = a_aimW[7];
            w.x[0] = a_aimW[0]; w.x[1] = a_aimW[3]; w.x[2] = a_aimW[6];
            w.coneRad  = a_coneDeg * kDeg;
            w.planeRad = a_planeRad;
            AimGuide::TurnOut t;
            float room    = 0.f, askU = 0.f;
            bool  applied = false;
            if (!a_held) {
                float dirT[3];
                E::MulVec(a_aimW, tL, dirT);
                t = AimGuide::Turn(dirT, want, share, w.y, w, nullptr, 0.f);
                if (t.ok) {
                    float Rg[9], aimG[9], eg[3];
                    AimGuide::RotMat(t.axis, t.turnRad, Rg);
                    E::MulRot(Rg, a_aimW, aimG);
                    ErrOf(aimG, a_Rr, eg);
                    if (Finite(eg, 3)) { std::memcpy(io_e, eg, sizeof(eg)); applied = true; }
                }
            } else {
                const int h = r.grabHand;
                if (h < 0 || h > 1 || !r.grabTgtOk) return false;
                float v[3], g[3], uv[3], ug[3], ax[3], ang = 0.f;
                const float* Xh = r.drvXOk ? r.drvX : r.gripX[h];
                for (int c = 0; c < 3; ++c) { v[c] = Xh[c] - a_Pr[c]; g[c] = r.grabTgt[c] - a_Pr[c]; }
                if (!AimGuide::Unit(v, uv) || !AimGuide::Unit(g, ug)) return false;
                float Rh[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
                if (AimGuide::Arc(uv, ug, ax, ang)) AimGuide::RotMat(ax, ang, Rh);
                const float yNow[3] = { a_Rr[1], a_Rr[4], a_Rr[7] };
                float dirNow[3], dirT[3], yT[3];
                E::MulVec(a_Rr, tL, dirNow);
                E::MulVec(Rh, dirNow, dirT);
                E::MulVec(Rh, yNow, yT);
                const int cap = r.grabCap[h];
                room = cap >= 0 && cap < kLinks ? r.rodR[cap] : 0.f;
                if (heldU > 0.f) {
                    room = AimGuide::HeldRoom(heldU * kS2H, room);
                    t    = AimGuide::TurnHeld(dirT, want, share, yT, w, g, room);
                } else
                    t = AimGuide::Turn(dirT, want, share, yT, w, g, room);
                float Hh[3] = { r.grabTgt[0], r.grabTgt[1], r.grabTgt[2] };
                if (t.ok) {
                    float gt[3], Hg[3], eg[3];
                    AimGuide::RotAbout(t.axis, t.turnRad, g, gt);
                    for (int c = 0; c < 3; ++c) Hg[c] = a_Pr[c] + gt[c];
                    if (AimGuide::SwingErr(a_Pr, Xh, Hg, a_e0, eg)) { std::memcpy(io_e, eg, sizeof(eg)); std::memcpy(Hh, Hg, sizeof(Hg)); applied = true; }
                }
                if (heldU > 0.f) {
                    const std::uint64_t key  = (static_cast<std::uint64_t>(gc.id) << 2) | static_cast<std::uint64_t>((gc.kind & 1) + 1) |
                                              (bLead ? (1ull << 40) : 0ull);
                    const bool          same = r.ghKeyPrev == key && r.ghStamp + 1 == r.frames;
                    const float         dNow = bLead ? leadU : depth;
                    const float         sF = same ? r.ghShare : 0.f, dF = same ? r.ghDepth : dNow;
                    float               TF[3], gf[3] = { g[0], g[1], g[2] };
                    if (bLead) AimGuide::LeadPoint(M, En, dF * kS2H, TF);
                    else AimGuide::TargetPoint(M, En, dF, TF);
                    const float         wantF[3] = { TF[0] - a_Pr[0], TF[1] - a_Pr[1], TF[2] - a_Pr[2] };
                    const auto          tf = AimGuide::TurnHeld(dirT, wantF, sF, yT, w, g, room);
                    if (tf.ok) AimGuide::RotAbout(tf.axis, tf.turnRad, g, gf);
                    for (int c = 0; c < 3; ++c) { r.ghTgt[c] = Hh[c]; r.ghCmp[c] = a_Pr[c] + gf[c]; }
                    r.ghKey   = key;
                    r.ghShare = share;
                    r.ghDepth = dNow;
                    r.ghStamp = r.frames;
                    if (r.ghHold != r.grabStartMs) r.ghPart = 0.f;
                    r.ghHold  = r.grabStartMs;
                    r.ghHer   = gc.id;
                    r.ghTurn  = 0.f;
                    r.ghFrame = r.frames;
                    if (applied) {
                        E::MulVecT(a_Rr, t.axis, r.ghAx);
                        r.ghTurn = t.turnRad;
                        askU     = AimGuide::Chord(t, g) * kH2S;
                    }
                    ++r.gwHN;
                    if (t.limit >= 0 && t.limit < 6) ++r.gwHLim[t.limit];
                    r.gwHAskMax = (std::max)(r.gwHAskMax, askU);
                }
            }

            const float turnDeg = applied ? t.turnRad / kDeg : 0.f, wantDeg = t.wantRad / kDeg;
            if (!r.guideOn || r.guideHer != gc.id || r.guideKind != gc.kind) {
                if (r.guideOn) GuideOff(r, fmt::format("your {} the {} opening of '{}' now", gc.byLine && gc.inside ? "shaft's line goes in by" : "tip is nearer", GuideKindName(gc.kind), gc.name), true);
                r.guideOn       = true;
                r.guideIn       = inHer;
                r.guideHer      = gc.id;
                r.guideKind     = gc.kind;
                r.guideHerName  = gc.name;
                r.guideOnMs     = NowMs();
                r.guideOnFrames = 0;
                ++r.gwEdges;
                if (LogOn() && GuideSay(r, 0))
                    logger::info("HSHL GUIDE ON {:08X} '{}' {} (tip {:.2f} u from her mouth, aim {:.1f} deg): {} | turned {:.1f} of the {:.1f} deg to {} (share {:.2f}){} | your "
                                 "hand {} | the AIM only: your base muscle's target turns about your base pivot - nothing pulls, nothing moves toward her, no force on her, no "
                                 "collision change [hsGuide {}, hsGuideReachU {:.1f}, the base's cone {:.0f} / side planes {:.0f} deg]{}",
                                 gc.id, gc.name, GuideKindName(gc.kind), distU, turnDeg,
                                 inHer ? fmt::format("your tip is IN her canal, {:.2f} u past her mouth", gc.inU)
                                           : fmt::format("your tip is within your reach of her mouth ({:+.2f} u along her canal's axis, {:.2f} u off it)", gc.inU, radU),
                                 turnDeg, wantDeg, inHer ? "run along her canal toward her END" : "point at her mouth", share, GuideLimitTail(t, a_coneDeg, a_planeRad),
                                 heldU > 0.f ? fmt::format("ON your shaft: your grip gives way up to {:.2f} u at your palm - {:.2f} u asked now [hsGuideHeld {:.1f}]", room * kH2S, askU, heldU)
                                 : a_held ? fmt::format("ON your shaft: the aim turns only inside your grip (the shaft's own {:.2f} u at your grip) - your hand keeps it", room * kH2S)
                                        : std::string("off your shaft (your touch still yields its spring)"),
                                 mode, reach, a_coneDeg, a_planeRad / kDeg, GuideWhereTail(gc, bMid, bHole, bLead, inHer, leadU, RodTipR(r) * kH2S) + GuideByText(gc));
            } else if (inHer != r.guideIn) {
                r.guideIn = inHer;
                ++r.gwEdges;
                if (LogOn() && GuideSay(r, inHer ? 1 : 2)) {
                    if (inHer)
                        logger::info("HSHL GUIDE IN {:08X} '{}' {}: your tip passed her mouth ({:.2f} u in) - the aim now runs along her canal toward her END ({:.2f} u past her "
                                     "mouth) | turned {:.1f} of the {:.1f} deg{}", gc.id, gc.name, GuideKindName(gc.kind), gc.inU, gc.lenU, turnDeg, wantDeg,
                                     GuideLimitTail(t, a_coneDeg, a_planeRad) + GuideByText(gc));
                    else
                        logger::info("HSHL GUIDE OUT {:08X} '{}' {}: your tip is out of her canal again ({:+.2f} u along her axis, {:.2f} u from her mouth) - the aim points at her "
                                     "mouth again | turned {:.1f} of the {:.1f} deg{}", gc.id, gc.name, GuideKindName(gc.kind), gc.inU, distU, turnDeg, wantDeg,
                                     GuideLimitTail(t, a_coneDeg, a_planeRad));
                }
            }
            ++r.guideOnFrames;
            if (inHer) ++r.gwIn;
            else ++r.gwNear;
            if (a_held) ++r.gwHeld;
            if (t.limit >= 0 && t.limit < 6) ++r.gwLim[t.limit];
            r.gwTurnSum += turnDeg;
            r.gwTurnMax = (std::max)(r.gwTurnMax, turnDeg);
            if (std::isfinite(wantDeg)) r.gwWantMax = (std::max)(r.gwWantMax, wantDeg);
            if (!inHer) r.gwDistMin = (std::min)(r.gwDistMin, distU);
            else r.gwInMax = (std::max)(r.gwInMax, gc.inU);
            return applied;
        }
        std::string HeldStatsTail(const Rig& r) {
            if (r.gwHN == 0) return std::string();
            return fmt::format(" | IN YOUR HAND {} frame(s): it stood off your palm because of the guide mean {:.2f} / max {:.2f} u ({} frame(s); asked up to {:.2f}) - all of it {}, stopped "
                               "at your grip's room {}, at the base's cone {} / side planes {}, none (past the base's limits) {} [hsGuideHeld {:.1f}]",
                               r.gwHN, r.gwHOffN ? r.gwHOffSum / static_cast<float>(r.gwHOffN) : 0.f, r.gwHOffMax, r.gwHOffN, r.gwHAskMax, r.gwHLim[AimGuide::kLimNone],
                               r.gwHLim[AimGuide::kLimGrip], r.gwHLim[AimGuide::kLimCone], r.gwHLim[AimGuide::kLimPlanes], r.gwHLim[AimGuide::kLimStartOut], GuideHeldU());
        }

        void GuideStatsLine(Rig& r) {
            const std::uint32_t n = r.gwNear + r.gwIn;
            if (n > 0 || r.gwEdges > 0)
                logger::info("HSHL GUIDE (10 s) {:08X} '{}': the aim lined up {} frame(s) - toward her mouth {}, along her canal toward its END {} (your hand on your shaft {}) | "
                             "turned mean {:.1f} / max {:.1f} deg (wanted up to {:.1f}) | all of it {}, stopped at the base's cone {} / side planes {} / your grip's room {}, "
                             "none needed {}, none (your shaft past its base's limits) {} | your tip nearest {} from a mouth, deepest {} past it | {} change(s), {} said above "
                             "(each kind once per 10 s: the repeats counted here) | now {} [hsGuide {}, hsGuideReachU {:.1f}]{}",
                             r.id, r.name, n, r.gwNear, r.gwIn, r.gwHeld, n ? r.gwTurnSum / static_cast<float>(n) : 0.f, r.gwTurnMax, r.gwWantMax,
                             r.gwLim[AimGuide::kLimNone], r.gwLim[AimGuide::kLimCone], r.gwLim[AimGuide::kLimPlanes], r.gwLim[AimGuide::kLimGrip],
                             r.gwLim[AimGuide::kLimNoTurn], r.gwLim[AimGuide::kLimStartOut], r.gwDistMin < 1e8f ? fmt::format("{:.2f} u", r.gwDistMin) : std::string("-"),
                             r.gwInMax > -1e8f ? fmt::format("{:.2f} u", r.gwInMax) : std::string("-"), r.gwEdges, r.gwSaid,
                             r.guideOn ? fmt::format("ON on '{}' ({})", r.guideHerName, GuideKindName(r.guideKind)) : std::string("off"), GuideMode(), GuideReachU(),
                             HeldStatsTail(r));
            r.gwHOffSum = r.gwHOffMax = r.gwHAskMax = 0.f;
            r.gwHOffN = r.gwHN = 0;
            for (auto& v : r.gwHLim) v = 0;
            r.gwNear = r.gwIn = r.gwHeld = r.gwEdges = r.gwSaid = r.gwSaidMask = 0;
            for (auto& v : r.gwLim) v = 0;
            r.gwTurnSum = r.gwTurnMax = r.gwWantMax = 0.f;
            r.gwDistMin = 1e9f;
            r.gwInMax   = -1e9f;
        }

        std::atomic<bool>          g_spOn{ false };
        std::atomic<std::uint32_t> g_spGroup{ 0 };
        std::atomic<std::uint8_t>  g_spCode{ 0 };
        std::atomic<std::uint64_t> g_spPts{ 0 }, g_spCapped{ 0 };
        std::uint32_t g_spWant = 0;
        RE::FormID    g_spWantHer = 0, g_spHer = 0;

        std::atomic<std::uint8_t>  g_spBack{ 0 };
        std::atomic<std::uint32_t> g_spGiven{ 0 };
        std::uint8_t               g_spLast = 0;

        std::atomic<std::uint32_t> g_slGrp{ 0 };
        std::atomic<std::uint32_t> g_slPts{ 0 }, g_slLim{ 0 }, g_slOff{ 0 };

        std::atomic<bool>          g_fsOn{ false };
        std::atomic<std::uint32_t> g_fsFound{ 0 }, g_fsBack{ 0 };
        std::atomic<std::uint32_t> g_fsToi{ 0 };
        std::atomic<std::uint32_t> g_fsElse{ 0 };
        std::atomic<std::uint32_t> g_fsBorn{ 0 };
        std::atomic<std::uint32_t> g_fsBelt{ 0 };
        std::atomic<std::uint32_t> g_fsWish{ 0 };

        constexpr std::uint32_t kEvPairs = 1u, kEvWatch = 2u;
        std::atomic<std::uint32_t>  g_evOn{ 0 };
        std::atomic<std::uintptr_t> g_evCom{ 0 }, g_evSpine{ 0 };
        std::atomic<std::uint64_t>  g_evComNow{ 0 }, g_evComEver{ 0 };
        std::atomic<std::uint32_t>  g_evSpineNow{ 0 }, g_evSpineEver{ 0 }, g_evRodNow{ 0 }, g_evRodEver{ 0 };
        std::atomic<std::uint32_t>  g_evPass[2]{};
        std::atomic<std::uint32_t>  g_evBack{ 0 };
        std::atomic<std::uint32_t>  g_evStop[2][64]{};

        std::atomic<std::uint64_t>  g_wlFirm{ 0 };
        std::atomic<std::uintptr_t> g_wlCom{ 0 };
        std::atomic<std::uint32_t>  g_wlPts{ 0 }, g_wlFree{ 0 };
        struct SoftPushListener final : RE::hkpContactListener {
            void ContactPointCallback(const RE::hkpContactPointEvent& e) override;
        };
#pragma code_seg(push, ".hshsp")

        __forceinline bool EndPoint(const RE::hkpContactPointEvent& e) {
            const std::uint32_t on = g_evOn.load(std::memory_order_relaxed);
            if (on == 0u) return false;
            RE::hkpContactPointProperties* const props = e.contactPointProperties;
            std::uint32_t mine = 0;
            if (e.source == RE::hkpCollisionEvent::CallbackSource::kSourceA) mine = 0;
            else if (e.source == RE::hkpCollisionEvent::CallbackSource::kSourceB) mine = 1;
            else return false;
            const std::uintptr_t other = reinterpret_cast<std::uintptr_t>(e.bodies[1u - mine]);
            const std::uintptr_t com = g_evCom.load(std::memory_order_relaxed), spine = g_evSpine.load(std::memory_order_relaxed);
            if (!props || other == 0u || (other != com && other != spine)) return false;

            const std::uint32_t n0 = e.bodies[0]->numShapeKeysInContactPointProperties, n1 = e.bodies[1]->numShapeKeysInContactPointProperties;
            if (n0 == 0u || n1 == 0u || !e.shapeKeyStorage) return false;
            const std::uint32_t mc = e.shapeKeyStorage[mine ? n0 : 0u], hc = e.shapeKeyStorage[mine ? 0u : n0];
            constexpr auto kOff = RE::hkContactPointMaterial::Flag::kIsDisabled;
            if (on & kEvPairs) {
                const CEV::Pairs now{ g_evComNow.load(std::memory_order_relaxed), g_evSpineNow.load(std::memory_order_relaxed), g_evRodNow.load(std::memory_order_relaxed) };
                const CEV::Pairs ever{ g_evComEver.load(std::memory_order_relaxed), g_evSpineEver.load(std::memory_order_relaxed), g_evRodEver.load(std::memory_order_relaxed) };
                const int        d = CEV::Decide(now, ever, com, spine, other, mc, hc);
                if (d == CEV::kPass) {
                    props->flags.set(kOff);
                    g_evPass[mc == static_cast<std::uint32_t>(CEV::kTipChild) ? 1u : 0u].fetch_add(1, std::memory_order_relaxed);
                    return true;
                }
                if (d == CEV::kBackOn && props->flags.any(kOff)) {
                    props->flags.reset(kOff);
                    g_evBack.fetch_add(1, std::memory_order_relaxed);
                }
            }
            if ((on & kEvWatch) && e.contactPoint && (mc == static_cast<std::uint32_t>(CEV::kTipChild) || mc == static_cast<std::uint32_t>(CEV::kGlansChild)) && hc < 64u) {
                std::uint32_t dist = 0;
                std::memcpy(&dist, reinterpret_cast<const std::uint8_t*>(&e.contactPoint->separatingNormal) + 12, sizeof dist);
                if (dist & 0x80000000u) g_evStop[other == spine ? 1u : 0u][hc].fetch_add(1, std::memory_order_relaxed);
            }
            return false;
        }

        __forceinline bool WallPoint(const RE::hkpContactPointEvent& e, RE::hkpContactPointProperties* props, const RE::hkpRigidBody* other, std::uint32_t mine, std::uint8_t code) {
            const std::uint64_t firm = g_wlFirm.load(std::memory_order_relaxed);
            if (firm == 0ull || reinterpret_cast<std::uintptr_t>(other) != g_wlCom.load(std::memory_order_relaxed)) return false;
            const std::uint32_t n0 = e.bodies[0]->numShapeKeysInContactPointProperties, n1 = e.bodies[1]->numShapeKeysInContactPointProperties;
            if (n0 == 0u || n1 == 0u || !e.shapeKeyStorage) return false;
            if (!WR::Has(firm, e.shapeKeyStorage[mine ? 0u : n0])) return false;
            if (props->maxImpulse.value == code) {
                props->maxImpulse.value = 0;
                g_wlFree.fetch_add(1, std::memory_order_relaxed);
            }
            g_wlPts.fetch_add(1, std::memory_order_relaxed);
            return true;
        }

        __forceinline void SpGiveBack(const RE::hkpContactPointEvent& e) {
            const std::uint8_t was = g_spBack.load(std::memory_order_relaxed);
            if (was == 0u) return;
            RE::hkpContactPointProperties* const props = e.contactPointProperties;
            if (!props || props->maxImpulse.value != was) return;
            if (e.type != RE::hkpContactPointEvent::Type::kManifold && e.type != RE::hkpContactPointEvent::Type::kExpandManifold) return;
            std::uint32_t mine = 0;
            if (e.source == RE::hkpCollisionEvent::CallbackSource::kSourceA) mine = 0;
            else if (e.source == RE::hkpCollisionEvent::CallbackSource::kSourceB) mine = 1;
            else return;
            const RE::hkpRigidBody* const other = e.bodies[1u - mine];
            if (!other) return;
            const std::uint32_t layer = other->collidable.broadPhaseHandle.collisionFilterInfo.filter & 0x7Fu;
            if (layer != 8u && layer != 32u && layer != 33u) return;
            props->maxImpulse.value = 0;
            g_spGiven.fetch_add(1, std::memory_order_relaxed);
        }
        __forceinline void SolidCount(const RE::hkpContactPointEvent& e) {
            const std::uint32_t grp = g_slGrp.load(std::memory_order_relaxed);
            if (grp == 0u) return;
            const RE::hkpContactPointProperties* const props = e.contactPointProperties;
            if (!props || (e.type != RE::hkpContactPointEvent::Type::kManifold && e.type != RE::hkpContactPointEvent::Type::kExpandManifold)) return;
            std::uint32_t mine = 0;
            if (e.source == RE::hkpCollisionEvent::CallbackSource::kSourceA) mine = 0;
            else if (e.source == RE::hkpCollisionEvent::CallbackSource::kSourceB) mine = 1;
            else return;
            const RE::hkpRigidBody* const other = e.bodies[1u - mine];
            if (!other) return;
            const std::uint32_t w = other->collidable.broadPhaseHandle.collisionFilterInfo.filter, layer = w & 0x7Fu;
            if ((layer != 8u && layer != 32u && layer != 33u) || (w >> 16) != grp) return;
            g_slPts.fetch_add(1, std::memory_order_relaxed);
            if (props->maxImpulse.value != 0u) g_slLim.fetch_add(1, std::memory_order_relaxed);
            if (props->flags.any(RE::hkContactPointMaterial::Flag::kIsDisabled)) g_slOff.fetch_add(1, std::memory_order_relaxed);
        }

        __forceinline bool RanAway(const float& a_v) {
            std::uint32_t b = 0;
            std::memcpy(&b, &a_v, sizeof b);
            return (b & 0x7FFFFFFFu) > 0x49742400u;
        }

        __forceinline void MarkBack(const RE::hkpContactPointEvent& e) {
            constexpr auto kOff = RE::hkContactPointMaterial::Flag::kIsDisabled;
            RE::hkpContactPointProperties* const props = e.contactPointProperties;
            if (!props || !props->flags.any(kOff)) return;
            std::uint32_t mine = 0;
            if (e.source == RE::hkpCollisionEvent::CallbackSource::kSourceA) mine = 0;
            else if (e.source == RE::hkpCollisionEvent::CallbackSource::kSourceB) mine = 1;
            else return;
            const RE::hkpRigidBody* const other = e.bodies[1u - mine];
            if (!other) return;
            const std::uint32_t w = other->collidable.broadPhaseHandle.collisionFilterInfo.filter, layer = w & 0x7Fu;
            if (layer != 8u && layer != 32u && layer != 33u) return;
            const std::uint32_t grp = g_slGrp.load(std::memory_order_relaxed);
            const bool          her = grp != 0u && (w >> 16) == grp;
            if (her) {
                g_fsFound.fetch_add(1, std::memory_order_relaxed);
                if (e.type == RE::hkpContactPointEvent::Type::kTOI) g_fsToi.fetch_add(1, std::memory_order_relaxed);
            }
            if (!g_fsOn.load(std::memory_order_relaxed)) return;
            props->flags.reset(kOff);
            if (RanAway(props->data) || RanAway(props->internalData)) {
                std::memset(static_cast<void*>(props), 0, 8);
                std::memset(&props->internalData, 0, sizeof props->internalData);
                g_fsBorn.fetch_add(1, std::memory_order_relaxed);
            }
            (her ? g_fsBack : g_fsElse).fetch_add(1, std::memory_order_relaxed);
        }

        using FurnFn = void (*)(void*, const RE::hkpContactPointEvent*);
        FurnFn g_fsGame = nullptr;
        __declspec(noinline) void FurnPoint(void* a_this, const RE::hkpContactPointEvent* e) {
            constexpr auto kOff = RE::hkContactPointMaterial::Flag::kIsDisabled;
            const RE::hkpRigidBody* const        a = e->bodies[0];
            const RE::hkpRigidBody* const        b = e->bodies[1];
            RE::hkpContactPointProperties* const props = e->contactPointProperties;
            const std::uint32_t                  part  = AgeGuard::g_hisPart.load(std::memory_order_relaxed);
            const bool yours = a && b && props && (AgeGuard::IsHis(a->collidable.broadPhaseHandle.collisionFilterInfo.filter, part) || AgeGuard::IsHis(b->collidable.broadPhaseHandle.collisionFilterInfo.filter, part));
            const bool was = yours && props->flags.any(kOff);
            g_fsGame(a_this, e);
            if (!yours || was || !props->flags.any(kOff)) return;
            g_fsWish.fetch_add(1, std::memory_order_relaxed);
            if (g_fsOn.load(std::memory_order_relaxed)) props->flags.reset(kOff);
        }
        __declspec(noinline) void SoftPushListener::ContactPointCallback(const RE::hkpContactPointEvent& e) {

            if (e.contactPointProperties && (e.source == RE::hkpCollisionEvent::CallbackSource::kSourceA || e.source == RE::hkpCollisionEvent::CallbackSource::kSourceB)) {
                const RE::hkpRigidBody* const o = e.bodies[e.source == RE::hkpCollisionEvent::CallbackSource::kSourceA ? 1 : 0];
                if (o && AgeGuard::Refuse(o->collidable.broadPhaseHandle.collisionFilterInfo.filter)) {
                    e.contactPointProperties->flags.set(RE::hkContactPointMaterial::Flag::kIsDisabled);
                    g_fsBelt.fetch_add(1, std::memory_order_relaxed);
                    return;
                }
            }
            if (EndPoint(e)) return;
            SolidCount(e);
            MarkBack(e);
            if (!g_spOn.load(std::memory_order_relaxed)) { SpGiveBack(e); return; }
            const std::uint32_t grp = g_spGroup.load(std::memory_order_relaxed);
            const std::uint8_t  code = g_spCode.load(std::memory_order_relaxed);
            if (grp == 0u || code == 0u) return;
            RE::hkpContactPointProperties* const props = e.contactPointProperties;
            if (!props) return;
            const bool mf = e.type == RE::hkpContactPointEvent::Type::kManifold || e.type == RE::hkpContactPointEvent::Type::kExpandManifold;
            if (!mf) return;
            std::uint32_t mine = 0;
            if (e.source == RE::hkpCollisionEvent::CallbackSource::kSourceA) mine = 0;
            else if (e.source == RE::hkpCollisionEvent::CallbackSource::kSourceB) mine = 1;
            else return;
            const RE::hkpRigidBody* const other = e.bodies[1u - mine];
            if (!other) return;
            const std::uint32_t w = other->collidable.broadPhaseHandle.collisionFilterInfo.filter, layer = w & 0x7Fu;
            if ((layer != 8u && layer != 32u && layer != 33u) || (w >> 16) != grp) return;
            g_spPts.fetch_add(1, std::memory_order_relaxed);
            if (WallPoint(e, props, other, mine, code)) return;
            if (props->maxImpulse.value == code) return;
            props->flags.reset(RE::hkContactPointMaterial::Flag::kUsesSolverPath2);
            props->maxImpulse.value = code;
            g_spCapped.fetch_add(1, std::memory_order_relaxed);
        }
#pragma code_seg(pop)
        SoftPushListener g_spLis;

        using SpAddListenerFn = void* (*)(RE::hkpEntity*, RE::hkpContactListener*);
        bool SpAddListener(void* a_hk, const char*& a_why) {
            a_why = nullptr;
            if (!a_hk || !E::IsLikelyPointer(a_hk)) { a_why = "no body"; return false; }
            auto* const rb   = static_cast<RE::hkpRigidBody*>(a_hk);
            auto* const base = reinterpret_cast<std::uint8_t*>(rb) + 0x290;
            auto        data = [&]() { return *reinterpret_cast<RE::hkpContactListener* const*>(base); };
            auto        size = [&]() { return static_cast<int>(*reinterpret_cast<const std::uint16_t*>(base + 8)); };
            const int   n0   = size();
            if (n0 < 0 || n0 > 64 || (n0 > 0 && !E::IsLikelyPointer(data()))) { a_why = "its contact listener array is not plausible (0 - 64 entries)"; return false; }
            for (int i = 0; i < n0; ++i)
                if (reinterpret_cast<RE::hkpContactListener* const*>(data())[i] == &g_spLis) return true;
            if (!PpbBreast::PrivateWorld::ThreadHasHavokHeap()) { a_why = "this thread has no Havok heap - nothing was called"; return false; }
            static REL::Relocation<SpAddListenerFn> add{ REL::Offset(0xAA6FE0) };
            add(rb, &g_spLis);
            const int n1    = size();
            int       found = 0;
            if (n1 > 0 && n1 <= 64 && E::IsLikelyPointer(data()))
                for (int i = 0; i < n1; ++i) found += reinterpret_cast<RE::hkpContactListener* const*>(data())[i] == &g_spLis ? 1 : 0;
            if (found != 1) { a_why = "the add did not list it once"; return false; }
            rb->contactPointCallbackDelay = 0;
            return true;
        }

        constexpr std::uintptr_t kFurnSlot = 0x161FAA0;
        constexpr std::uintptr_t kFurnRule = 0x3B3CF0;
        int g_fsHook = 0;
        std::string FurnWho(std::uintptr_t a_at) {
            HMODULE h = nullptr;
            if (!a_at || !::GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(a_at), &h) || !h)
                return fmt::format("no module ({:X})", a_at);
            char        buf[MAX_PATH]{};
            const DWORD n = ::GetModuleFileNameA(h, buf, MAX_PATH);
            std::string s(buf, n);
            const auto  k = s.find_last_of("\\/");
            return fmt::format("{}+0x{:X}", k == std::string::npos ? s : s.substr(k + 1), a_at - reinterpret_cast<std::uintptr_t>(h));
        }

        void FurnInstall() {
            if (g_fsHook != 0) return;
            static constexpr std::uint8_t kHead[16] = { 0x40, 0x55, 0x56, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x20, 0x4C, 0x8B, 0x72, 0x08, 0x48, 0x8B, 0xF2 };
            const std::uintptr_t          rule = REL::Offset(kFurnRule).address(), was = *reinterpret_cast<const std::uintptr_t*>(REL::Offset(kFurnSlot).address());
            const bool                    head = std::memcmp(reinterpret_cast<const void*>(rule), kHead, sizeof kHead) == 0;
            if (was == rule && head) {
                g_fsGame = reinterpret_cast<FurnFn>(rule);
                REL::Relocation<std::uintptr_t> vt{ REL::Offset(kFurnSlot) };
                vt.write_vfunc(0, reinterpret_cast<std::uintptr_t>(&FurnPoint));
            }
            g_fsHook = *reinterpret_cast<const std::uintptr_t*>(REL::Offset(kFurnSlot).address()) == reinterpret_cast<std::uintptr_t>(&FurnPoint) ? 1 : -1;
            if (g_fsHook > 0)
                logger::info("HSHL FURN INSTALL: the game's rule for somebody on furniture (what is slow against her stops colliding: SkyrimVR.exe+0x{:X}, its slot +0x{:X}) leaves YOUR shaft alone; "
                             "your hands, weapons, held things and NPC men stay under it [hsFurnSolid 1]", kFurnRule, kFurnSlot);
            else
                logger::warn("HSHL FURN INSTALL: NOT in - the game's rule for somebody on furniture is not what PPB knows (its slot +0x{:X} holds {}, its first 16 bytes are {}): nothing was written, that rule "
                             "stays as it is. The listener on your shaft still puts back on what it finds switched off [hsFurnSolid 1]", kFurnSlot, FurnWho(was), head ? "as known" : "OTHER ones");
        }

        template <class F>
        void EachListener(const void* a_data, int a_n, F&& a_do) {
            if (a_n <= 0 || a_n > 64 || !E::IsLikelyPointer(a_data)) return;
            for (int i = 0; i < a_n; ++i)
                if (const void* const l = static_cast<const void* const*>(a_data)[i]; E::IsLikelyPointer(l)) a_do(*static_cast<const std::uintptr_t*>(l));
        }
        const void* ListData(const RE::hkpRigidBody* a_b) { return *reinterpret_cast<const void* const*>(reinterpret_cast<const std::uint8_t*>(a_b) + 0x290); }
        int         ListSize(const RE::hkpRigidBody* a_b) { return static_cast<int>(*reinterpret_cast<const std::uint16_t*>(reinterpret_cast<const std::uint8_t*>(a_b) + 0x298)); }
        bool FurnRuleOn(const RE::hkpRigidBody* a_b) {
            const std::uintptr_t rule = REL::Offset(kFurnSlot).address();
            bool                 on   = false;
            EachListener(ListData(a_b), ListSize(a_b), [&](std::uintptr_t v) { on = on || v == rule; });
            return on;
        }
        bool FurnKeyed(const RE::hkpRigidBody* a_b) { return reinterpret_cast<const std::uint8_t*>(a_b)[0x160] == 4u; }
        struct FurnSeen { int bodies{ 0 }, keyed{ 0 }, rule{ 0 }; };
        FurnSeen FurnLook(RE::Actor* a_her) {
            FurnSeen s;
            for (int slot = 0; slot < 12; ++slot)
                for (int side = 0; side < 2; ++side) {
                    const auto* const b = static_cast<const RE::hkpRigidBody*>(GrabDiag::SlotBodyRaw(a_her, slot, side != 0));
                    if (!b) continue;
                    ++s.bodies;
                    if (FurnKeyed(b)) ++s.keyed;
                    if (FurnRuleOn(b)) ++s.rule;
                }
            return s;
        }

        std::string FurnNames(const RE::hkpRigidBody* a_com) {
            std::string onHer, onWorld;
            EachListener(ListData(a_com), ListSize(a_com), [&](std::uintptr_t v) { onHer += (onHer.empty() ? "" : ", ") + FurnWho(v); });
            const auto* const w = *reinterpret_cast<const std::uint8_t* const*>(reinterpret_cast<const std::uint8_t*>(a_com) + 0x10);
            if (E::IsLikelyPointer(w))
                EachListener(*reinterpret_cast<const void* const*>(w + 0x258), *reinterpret_cast<const std::int32_t*>(w + 0x260), [&](std::uintptr_t v) { onWorld += (onWorld.empty() ? "" : ", ") + FurnWho(v); });
            return fmt::format("on her pelvis body [{}], on the physics world [{}]", onHer.empty() ? "none" : onHer, onWorld.empty() ? "none" : onWorld);
        }
        std::string EndKey(int a_mode) {
            return a_mode == CEV::kFive ? fmt::format("hsPassFive 1, hsPassDeep {:.2f}", PassDeep()) : fmt::format("hsCanalEndVeto {}", a_mode);
        }
        void SoftPushAttach(Rig& r, const char* a_when) {
            if (!r.player || r.pcw || !r.rod || r.spLis == r.rod || r.spRefused) return;
            const char* why = nullptr;
            if (SpAddListener(E::HkOf(r.rod), why)) {
                r.spLis = r.rod;
                if (LogOn())
                    logger::info("HSHL SOFTPUSH {:08X} '{}': the listener stands on your shaft's ONE body (the game world) {} - its contact points with HER ragdoll carry her opening's "
                                 "own cap (pelvHavokCap) while she is near your tip [hsSoftPush {}] | its reach: {} [hsSoftPushReach {}] | the end of her canal: {} [{}] | a contact with a body that somebody "
                                 "switched off: {} [hsFurnSolid {}]",
                                 r.id, r.name, a_when, g_spOn.load(std::memory_order_relaxed) ? 1 : 0,
                                 SoftReachOn() ? "your shaft's real length, base pivot to tip" : "the erection track's bone lengths (B112r2)", SoftReachOn() ? 1 : 0,
                                 EndVetoMode() == CEV::kFive ? "his five capsules pass your whole shaft from half her canal on, all the rest of her keeps Havok's own stop: no limit is written (HSHL ENDVETO)"
                                                             : (EndVetoMode() ? "the pairs he named pass (HSHL ENDVETO)" : "no veto (B112r2)"), EndKey(EndVetoMode()),
                                 FurnSolidOn() ? "put back on" : "left off (B116)", FurnSolidOn() ? 1 : 0);
            } else {
                r.spRefused = true;
                logger::warn("HSHL SOFTPUSH {:08X} '{}': the listener could not stand on your shaft's one body ({}) - hsSoftPush changes nothing for this body (B110)", r.id, r.name,
                             why ? why : "?");
            }
        }

        constexpr int kEvBackFrames = 4;
        bool g_evSeen = false;
        struct EndState {
            RE::FormID    her{ 0 };
            std::string   name;
            bool          ticked{ false };
            bool          armed{ false };
            int           mode{ 0 }, refused{ 0 };
            const RE::hkpRigidBody *com{ nullptr }, *spine{ nullptr };
            CEV::Pairs    now, ever;
            int           back{ 0 };
            RE::FormID    last{ 0 };
            std::string   names;
            std::uint64_t sinceMs{ 0 };
            float         inMax{ 0.f }, lenU{ 0.f };
            std::uint32_t pass0[2]{}, back0{ 0 };

            bool          base{ false };
            float         R0[9]{}, P0[3]{}, B0[9]{};
            int           n{ 0 }, nEnd{ 0 };
            float         wIn{ 0.f }, mvMax{ 0.f }, mvSum{ 0.f }, upMax{ -1.0e9f }, trnMax{ 0.f }, bndMax{ 0.f }, bndSum{ 0.f }, mvAll{ 0.f }, bndAll{ 0.f };
            std::string   wName;
            RE::FormID    wHer{ 0 };
            std::uint32_t pass1[2]{};
        };
        EndState g_end;
        std::uint32_t g_evStopKeep[2][64]{};
        int           g_evSaid = 0, g_evQuiet = 0;
        std::uint64_t g_evWinMs = 0;
        bool EndSay() {
            const std::uint64_t now = NowMs();
            if (now - g_evWinMs >= 10000u) { g_evWinMs = now; g_evSaid = 0; }
            if (!LogOn() || g_evSaid >= 4) { ++g_evQuiet; return false; }
            ++g_evSaid;
            return true;
        }
        std::string EndQuiet() {
            if (!g_evQuiet) return std::string();
            const int q = g_evQuiet;
            g_evQuiet = 0;
            return fmt::format(" | {} more change(s) since the last said line", q);
        }

        RE::Actor* EndGate(RE::FormID a_her) {
            auto* her = a_her ? RE::TESForm::LookupByID<RE::Actor>(a_her) : nullptr;
            auto* you = RE::PlayerCharacter::GetSingleton();
            if (!her || !you || PpbApi::IsExcludedActor(her) || PpbApi::IsChildActor(her) || PpbApi::IsExcludedActor(you) || PpbApi::IsChildActor(you)) return nullptr;
            return her;
        }
        void EndPublish() {
            const bool pairs = g_end.ever.rod != 0u;
            g_evCom.store(reinterpret_cast<std::uintptr_t>(g_end.com), std::memory_order_relaxed);
            g_evSpine.store(reinterpret_cast<std::uintptr_t>(g_end.spine), std::memory_order_relaxed);
            g_evComNow.store(g_end.now.com, std::memory_order_relaxed);
            g_evSpineNow.store(g_end.now.spine, std::memory_order_relaxed);
            g_evRodNow.store(g_end.now.rod, std::memory_order_relaxed);
            g_evComEver.store(g_end.ever.com, std::memory_order_relaxed);
            g_evSpineEver.store(g_end.ever.spine, std::memory_order_relaxed);
            g_evRodEver.store(g_end.ever.rod, std::memory_order_relaxed);
            g_evOn.store((pairs ? kEvPairs : 0u) | (g_end.her && LogOn() ? kEvWatch : 0u), std::memory_order_relaxed);
        }
        void EndDrain() {
            for (int b = 0; b < 2; ++b)
                for (int c = 0; c < 64; ++c) g_evStopKeep[b][c] += g_evStop[b][c].exchange(0, std::memory_order_relaxed);
        }
        std::string EndBlockers(RE::FormID a_her) {
            struct One { std::uint32_t n; int b, c; };
            std::vector<One> v;
            for (int b = 0; b < 2; ++b)
                for (int c = 0; c < 64; ++c)
                    if (g_evStopKeep[b][c]) v.push_back({ g_evStopKeep[b][c], b, c });
            if (v.empty()) return std::string("nothing of her two bodies there");
            std::sort(v.begin(), v.end(), [](const One& a, const One& b) { return a.n > b.n; });
            auto*                                her = a_her ? RE::TESForm::LookupByID<RE::Actor>(a_her) : nullptr;
            const CapsuleDescriptor::FamilyDesc* fam = her ? CapsuleDescriptor::NewFamilyOf(her) : nullptr;
            std::string                          s;
            for (std::size_t i = 0; i < v.size() && i < 3; ++i) {
                const CapsuleDescriptor::ChildDesc* row = fam ? CapsuleDescriptor::RowIn(fam, v[i].b ? 4 : 11, false, v[i].c) : nullptr;
                s += fmt::format("{}'{}' ({} C{}) {}", i ? ", " : "", row && row->name ? row->name : "?", v[i].b ? "Spine0" : "COM", v[i].c, v[i].n);
            }
            return v.size() > 3 ? s + fmt::format(" (+ {} more)", v.size() - 3) : s;
        }
        std::string EndWho(int a_mode) {
            if (a_mode == CEV::kFive) return std::string("your whole shaft (capsules 1 to 6)");
            return a_mode >= 2 ? std::string("your tip + your glans (capsules 6 and 5)") : std::string("your tip (capsule 6)");
        }
        const char* EndRest() { return EndVetoMode() == CEV::kFive ? "the rest of your shaft" : "your glans"; }

        bool EndPairs(RE::Actor* a_her, const Rig& r, int a_mode, CEV::Pairs& o, std::string& o_names, std::string& a_why) {
            using Role = CapsuleDescriptor::Role;
            static constexpr Role kRole[CEV::kHers] = { Role::PelvisRoofInnerR, Role::PelvisRoofInnerL, Role::WaistMain, Role::PelvisRoofOuterR, Role::PelvisRoofOuterL,
                                                        Role::BellyLower, Role::BellyLowerR, Role::BellyLowerL };
            o = CEV::Pairs{};
            o_names.clear();
            if (r.rodKeys != 1) {
                a_why = r.rodKeys == 0 ? "your one body was made before the veto was ever on (its contact points do not name its capsules)" : "your one body's shape key count did not read back";
                return false;
            }
            const int kc = E::ContactKeysOf(g_end.com), ks = E::ContactKeysOf(g_end.spine);
            const auto* fam = CapsuleDescriptor::NewFamilyOf(a_her);
            std::string miss;
            for (int i = 0; i < CEV::HersCount(a_mode); ++i) {
                int  slot = -1, child = -1;
                bool left = false;
                const bool known = fam && CapsuleDescriptor::ChildOfRoleIn(fam->id, kRole[i], slot, left, child) && !left && child >= 0 &&
                                   ((slot == 11 && child < 64) || (slot == 4 && child < 32));
                const bool names = known && (slot == 11 ? kc >= 1 : ks >= 1);
                if (!names) {
                    const char* rn = CapsuleDescriptor::RoleName(kRole[i]);
                    miss += fmt::format("{}{} ({})", miss.empty() ? "" : ", ", rn ? rn : "?", known ? "her body's contact points do not name it" : "not in her family's table");
                    continue;
                }
                if (slot == 11) o.com |= 1ull << child;
                else o.spine |= 1u << child;
                const auto* row = CapsuleDescriptor::RowIn(fam, slot, false, child);
                o_names += fmt::format("{}{} ({} C{})", o_names.empty() ? "" : ", ", row && row->name ? row->name : "?", slot == 11 ? "COM" : "Spine0", child);
            }
            if (!o.com && !o.spine) { a_why = "none of the capsules he named can pass on her: " + miss; return false; }
            o.rod = CEV::RodMask(a_mode);
            if (!miss.empty()) o_names += " | stays solid: " + miss;
            return true;
        }
        void EndDisarm() {
            g_end.armed = false;
            g_end.now   = CEV::Pairs{};
            g_end.back  = kEvBackFrames;
            EndPublish();
        }

        void EndSettle() {
            if (g_end.back <= 0 || --g_end.back > 0) return;
            g_end.ever = g_end.now;
            EndPublish();
        }
        void EndClose(const char* a_why) {
            EndDrain();
            if (g_end.armed) {
                const std::uint32_t t = g_evPass[1].load(std::memory_order_relaxed) - g_end.pass0[1], g = g_evPass[0].load(std::memory_order_relaxed) - g_end.pass0[0];
                const std::uint32_t b = g_evBack.load(std::memory_order_relaxed) - g_end.back0;
                if (EndSay())
                    logger::info("HSHL ENDVETO OFF {:08X} '{}' after {:.1f} s: {} | {} contact point(s) passed (your tip {}, {} {}), {} put back on | your tip went {:.2f} u past "
                                 "her mouth ({:.0f} % of her {:.2f} u canal) | still stopping your front: {}{}", g_end.her, g_end.name,
                                 static_cast<float>(NowMs() - g_end.sinceMs) / 1000.f, a_why, t + g, t, EndRest(), g, b, g_end.inMax, g_end.lenU > 0.f ? 100.f * g_end.inMax / g_end.lenU : 0.f,
                                 g_end.lenU, EndBlockers(g_end.her), EndQuiet());
            }
            g_end.her = 0;
            g_end.base = false;
            EndDisarm();
        }
        void WallForget();
        void SolidForget();
        void EndForget() {
            WallForget();
            SolidForget();
            g_end = EndState{};
            EndDrain();
            std::memset(g_evStopKeep, 0, sizeof g_evStopKeep);
            EndPublish();
        }
        float EndAngle(const float a_A[9], const float a_B[9]) {
            float d[9];
            E::MulRotT(a_A, a_B, d);
            const float a = std::acos(std::clamp(0.5f * (d[0] + d[4] + d[8] - 1.f), -1.f, 1.f)) / kDeg;
            return std::isfinite(a) ? a : 0.f;
        }
        void EndStatsLine();

        struct WallCap { bool ok{ false }; float a[3]{}, b[3]{}, r{ 0.f }; };
        void WallCapRead(const RE::hkpRigidBody* a_rb, int a_child, WallCap& o) {
            o = WallCap{};
            const RE::hkpShape* s = a_rb->collidable.shape;
            if (a_child < 0 || !E::IsLikelyPointer(s) || s->type != RE::hkpShapeType::kList) return;
            const auto* l = static_cast<const RE::hkpListShape*>(s);
            const int   n = static_cast<int>(l->childInfo.size());
            if (n < 0 || n > 4096 || a_child >= n) return;
            const RE::hkpShape* c = l->childInfo[a_child].shape;
            if (!E::IsLikelyPointer(c) || c->type != RE::hkpShapeType::kCapsule) return;
            const auto* cs = static_cast<const RE::hkpCapsuleShape*>(c);
            Col(cs->vertexA, o.a);
            Col(cs->vertexB, o.b);
            for (int k = 0; k < 3; ++k) { o.a[k] *= kH2S; o.b[k] *= kH2S; }
            o.r  = cs->radius * kH2S;
            o.ok = Finite(o.a, 3) && Finite(o.b, 3) && std::isfinite(o.r) && o.r > 0.f;
        }

        bool EndOverlap(const Rig& r, RE::Actor* a_her) {
            float       Rr[9], Pr[3];
            void* const hk = r.rod ? E::HkOf(r.rod) : nullptr;
            if (!hk || !E::BodyTransform(hk, Rr, Pr) || !GoodRot(Rr) || !Finite(Pr, 3)) return true;
            for (int b = 0; b < 2; ++b) {
                const std::uint64_t bits = b ? static_cast<std::uint64_t>(g_end.now.spine) : g_end.now.com;
                if (!bits) continue;
                const auto* hb = static_cast<const RE::hkpRigidBody*>(GrabDiag::SlotBodyRaw(a_her, b ? 4 : 11, false));
                float       Rh[9], Ph[3];
                if (!hb || hb != (b ? g_end.spine : g_end.com) || !E::BodyTransform(const_cast<RE::hkpRigidBody*>(hb), Rh, Ph) || !GoodRot(Rh) || !Finite(Ph, 3)) return true;
                for (int c = 0; c < 64; ++c) {
                    if (!((bits >> c) & 1ull)) continue;
                    WallCap h;
                    WallCapRead(hb, c, h);
                    if (!h.ok) return true;
                    for (int k = 0; k < kLinks; ++k) {
                        if (!((g_end.now.rod >> k) & 1u)) continue;
                        float e[2][3];
                        for (int i = 0; i < 2; ++i) {
                            float w[3], d[3];
                            E::MulVec(Rr, i ? r.rodB[k] : r.rodA[k], w);
                            for (int j = 0; j < 3; ++j) d[j] = Pr[j] + w[j] - Ph[j];
                            E::MulVecT(Rh, d, e[i]);
                            for (float& v : e[i]) v *= kH2S;
                        }
                        if (!(WR::SegSeg(e[0], e[1], h.a, h.b) >= r.rodR[k] * kH2S + h.r)) return true;
                    }
                }
            }
            return false;
        }

        void EndTick(Rig& r, const float a_baseU[3], const float a_tipU[3], bool a_found, const PpbPelvis::GuideCanalOut& gc) {
            g_end.ticked = true;
            const int mode = EndVetoMode();
            PpbPelvis::CanalLineOut cl;
            const auto cross = [&](std::uint32_t a_id) {
                if (!PpbPelvis::CanalLine(a_id, 0, a_baseU, a_tipU, cl)) return -1.f;
                return CEV::CrossU(CEV::Line{ cl.inBaseU, cl.inTipU, { cl.offBaseU[0], cl.offBaseU[1] }, { cl.offTipU[0], cl.offTipU[1] } });
            };
            RE::Actor* her = nullptr;
            if (g_end.her) {
                const float x = cross(g_end.her);
                her = EndGate(g_end.her);
                if (!her) { EndClose("she or you may not (the adult gate)"); return; }

                const bool stay = mode == CEV::kFive && g_end.armed && !(cl.ok && CEV::StayNow(cl.inTipU, x, cl.wallU)) && EndOverlap(r, her);
                if (!cl.ok && !stay) { EndClose("her opening closed or her rig went"); return; }
                if (!stay && !CEV::StayNow(cl.inTipU, x, cl.wallU)) { EndClose("your tip is out of her mouth again"); return; }
                if (GuideByLineOn()) {
                    PpbPelvis::HisOpeningOut ho;
                    if (PpbPelvis::HisOpening(g_end.her, a_baseU, a_tipU, 0, ho) == 1 && !EndOverlap(r, her)) { EndClose("your shaft's line goes in by her OTHER opening now (hsGuideByLine 1)"); return; }
                }
            } else {
                if (!a_found || gc.kind != 0 || !gc.inside) return;
                if (g_end.ever.rod != 0u && g_end.last != gc.id) return;
                const float x = cross(gc.id);
                if (!cl.ok || !CEV::ArmNow(true, x, cl.wallU)) return;
                her = EndGate(gc.id);
                if (!her) return;
                g_end.her     = gc.id;
                g_end.name    = gc.name;
                g_end.sinceMs = NowMs();
                g_end.inMax   = 0.f;
                g_end.refused = 0;
                g_end.last    = gc.id;
                g_end.now     = CEV::Pairs{};
                g_end.base = false;
                EndDrain();
                std::memset(g_evStopKeep, 0, sizeof g_evStopKeep);
                if (g_end.wHer != gc.id) { EndStatsLine(); g_end.wHer = gc.id; g_end.wName = gc.name; }
            }
            if (cl.ok) {
                g_end.lenU  = cl.lenU;
                g_end.inMax = (std::max)(g_end.inMax, cl.inTipU);
            }

            const auto* com = static_cast<const RE::hkpRigidBody*>(GrabDiag::SlotBodyRaw(her, 11, false));
            const auto* spn = static_cast<const RE::hkpRigidBody*>(GrabDiag::SlotBodyRaw(her, 4, false));
            if (com != g_end.com || spn != g_end.spine) {
                g_end.com = com;
                g_end.spine = spn;
                g_end.ever = CEV::Pairs{};
                g_end.back = 0;
                g_end.base = false;
                g_end.refused = 0;
                if (g_end.armed) g_end.mode = 0;
            }

            if (mode == 0) {
                if (g_end.armed) { EndDisarm(); g_end.mode = 0; }
            } else if ((!g_end.armed || g_end.mode != mode) && g_end.refused != mode && CEV::DeepNow(mode, g_end.armed, cl.inTipU, cl.lenU, PassDeep())) {
                CEV::Pairs  p;
                std::string names, why;
                if (EndPairs(her, r, mode, p, names, why)) {
                    const bool was = g_end.armed;
                    if (was) g_end.back = kEvBackFrames;
                    g_end.armed = true;
                    g_end.mode  = mode;
                    g_end.now   = p;
                    g_end.ever.com |= p.com;
                    g_end.ever.spine |= p.spine;
                    g_end.ever.rod |= p.rod;
                    g_end.names = names;
                    if (!was) {
                        for (int i = 0; i < 2; ++i) g_end.pass0[i] = g_evPass[i].load(std::memory_order_relaxed);
                        g_end.back0 = g_evBack.load(std::memory_order_relaxed);
                    }
                    if (EndSay())
                        logger::info("HSHL ENDVETO ARM {:08X} '{}': your tip is in her vaginal canal ({:.2f} u past her mouth, her END at {:.2f}) - {} passes her {} - everything else of "
                                     "her stays solid for your whole shaft [{}] | shape keys: your one body {}, her centre body {}, her Spine0 {}{}", g_end.her, g_end.name,
                                     cl.inTipU, cl.lenU, EndWho(mode), names, EndKey(mode), E::ContactKeysOf(E::HkOf(r.rod)), E::ContactKeysOf(com), E::ContactKeysOf(spn), EndQuiet());
                } else {
                    if (g_end.armed) EndDisarm();
                    g_end.refused = mode;
                    if (EndSay()) logger::info("HSHL ENDVETO REFUSED {:08X} '{}': {} [{}]{}", g_end.her, g_end.name, why, EndKey(mode), EndQuiet());
                }
            }
            EndPublish();

            float R[9], P[3], Rs[9], Ps[3];
            if (!LogOn() || !com || !spn || !E::BodyTransform(const_cast<RE::hkpRigidBody*>(com), R, P) || !E::BodyTransform(const_cast<RE::hkpRigidBody*>(spn), Rs, Ps)) return;
            float rel[9];
            E::MulRotT(R, Rs, rel);
            if (!g_end.base) {
                std::memcpy(g_end.R0, R, sizeof R);
                std::memcpy(g_end.P0, P, sizeof P);
                std::memcpy(g_end.B0, rel, sizeof rel);
                g_end.base = true;
            }
            const float d[3] = { (P[0] - g_end.P0[0]) * kH2S, (P[1] - g_end.P0[1]) * kH2S, (P[2] - g_end.P0[2]) * kH2S };
            const float mv = Len3(d), bend = EndAngle(g_end.B0, rel);
            if (!std::isfinite(mv)) return;
            ++g_end.n;
            g_end.wIn    = (std::max)(g_end.wIn, cl.inTipU);
            g_end.mvAll  = (std::max)(g_end.mvAll, mv);
            g_end.bndAll = (std::max)(g_end.bndAll, bend);
            if (cl.lenU > 0.f && cl.inTipU >= 0.9f * cl.lenU) {
                ++g_end.nEnd;
                g_end.mvMax = (std::max)(g_end.mvMax, mv);
                g_end.mvSum += mv;
                g_end.upMax  = (std::max)(g_end.upMax, d[2]);
                g_end.trnMax = (std::max)(g_end.trnMax, EndAngle(g_end.R0, R));
                g_end.bndMax = (std::max)(g_end.bndMax, bend);
                g_end.bndSum += bend;
            }
        }
        void WallStatsLine();
        void SolidStatsLine();
        void EndStatsLine() {
            SolidStatsLine();
            WallStatsLine();
            EndDrain();
            if (g_end.n > 0 && LogOn()) {
                const float n = static_cast<float>((std::max)(1, g_end.nEnd));
                const std::uint32_t t = g_evPass[1].load(std::memory_order_relaxed) - g_end.pass1[1], g = g_evPass[0].load(std::memory_order_relaxed) - g_end.pass1[0];
                logger::info("HSHL END (10 s) {:08X} '{}': your tip in her vaginal canal {} frame(s), deepest {:.2f} u past her mouth ({:.0f} % of her {:.2f} u) | {} | in all of them her "
                             "pelvis moved up to {:.2f} u, her waist bent up to {:.1f} deg (since your tip came in: her own animation is in it) | still stopping your front (since it came "
                             "in): {} | points passed {} (your tip {}, {} {}) [{}, hsSoftPushReach {}, hsSoftPush {}]", g_end.wHer, g_end.wName, g_end.n, g_end.wIn,
                             g_end.lenU > 0.f ? 100.f * g_end.wIn / g_end.lenU : 0.f, g_end.lenU,
                             g_end.nEnd ? fmt::format("AT HER CANAL's END {} frame(s): her pelvis moved max {:.2f} / mean {:.2f} u (up {:+.2f}), turned max {:.1f} deg, her waist bent max {:.1f} "
                                                      "/ mean {:.1f} deg", g_end.nEnd, g_end.mvMax, g_end.mvSum / n, g_end.upMax, g_end.trnMax, g_end.bndMax, g_end.bndSum / n)
                                        : std::string("never at her canal's end (90 %)"),
                             g_end.mvAll, g_end.bndAll, EndBlockers(g_end.wHer), t + g, t, EndRest(), g, EndKey(EndVetoMode()), SoftReachOn() ? 1 : 0, SoftPushOn() ? 1 : 0);
            }
            g_end.n = g_end.nEnd = 0;
            g_end.wIn = g_end.mvMax = g_end.mvSum = g_end.trnMax = g_end.bndMax = g_end.bndSum = g_end.mvAll = g_end.bndAll = 0.f;
            g_end.upMax = -1.0e9f;
            for (int i = 0; i < 2; ++i) g_end.pass1[i] = g_evPass[i].load(std::memory_order_relaxed);
        }

        struct WallState {
            RE::FormID              her{ 0 };
            std::string             name;
            const RE::hkpRigidBody* com{ nullptr };
            const void*             rod{ nullptr };
            int                     rodFrame{ -9 };
            int                     child[WR::kWall]{};
            const char*             cap[WR::kWall]{};
            int                     hood{ -1 };
            std::uint64_t           mask{ 0 };
            WR::Latch               latch;
            bool                    seen{ false };

            WR::Passing             pass[WR::kWall];
            int                     in{ -1 };
            std::string             have, miss;
            RE::FormID              saidHer{ 0 };
            bool                    saidOn{ false };
            int                     n{ 0 }, back{ 0 }, front{ 0 }, waitN{ 0 };
            float                   sink{ -1.0e9f };
            const char*             sinkCap{ nullptr };
            std::uint32_t           pts0{ 0 }, free0{ 0 };
        };
        WallState     g_wall;
        int           g_wlSaid = 0, g_wlQuiet = 0;
        std::uint64_t g_wlWinMs = 0;
        bool WallSay() {
            const std::uint64_t now = NowMs();
            if (now - g_wlWinMs >= 10000u) { g_wlWinMs = now; g_wlSaid = 0; }
            if (!LogOn() || g_wlSaid >= 4) { ++g_wlQuiet; return false; }
            ++g_wlSaid;
            return true;
        }
        std::string WallQuiet() {
            const int q = g_wlQuiet;
            g_wlQuiet   = 0;
            return q ? fmt::format(" | {} more since the last said line", q) : std::string();
        }

        void WallNew(Rig& r, RE::Actor* a_her, const RE::hkpRigidBody* a_com, const PpbPelvis::GuideCanalOut& gc) {
            using Role = CapsuleDescriptor::Role;
            static constexpr Role kRole[WR::kWall] = { Role::Perineum, Role::PerineumR, Role::PelvisInner, Role::PelvisInnerR, Role::PelvisInnerL, Role::PelvisInnerMidR, Role::PelvisInnerMidL };
            if (g_wall.her && g_wall.her != gc.id) WallStatsLine();
            g_wall.her   = gc.id;
            g_wall.name  = gc.name;
            g_wall.com   = a_com;
            g_wall.rod   = r.rod;
            g_wall.mask  = 0;
            g_wall.latch = WR::Latch{};
            g_wall.in    = -1;
            for (auto& p : g_wall.pass) p.Forget();
            const auto* fam = CapsuleDescriptor::NewFamilyOf(a_her);
            const auto  childOf = [&](Role a_role) {
                int  slot = -1, child = -1;
                bool left = false;
                return fam && CapsuleDescriptor::ChildOfRoleIn(fam->id, a_role, slot, left, child) && slot == 11 && !left && child >= 0 && child < 64 ? child : -1;
            };
            g_wall.have.clear();
            g_wall.miss.clear();
            for (int i = 0; i < WR::kWall; ++i) {
                const int   c   = childOf(kRole[i]);
                const auto* row = c >= 0 ? CapsuleDescriptor::RowIn(fam, 11, false, c) : nullptr;
                const char* rn  = CapsuleDescriptor::RoleName(kRole[i]);
                g_wall.child[i] = c;
                g_wall.cap[i]   = row && row->name ? row->name : (rn ? rn : "?");
                if (c >= 0) g_wall.mask |= 1ull << c;
                std::string& t = c >= 0 ? g_wall.have : g_wall.miss;
                t += fmt::format("{}{}{}", t.empty() ? "" : ", ", g_wall.cap[i], c >= 0 ? fmt::format(" (C{})", c) : std::string());
            }
            g_wall.hood = childOf(Role::ClitoralHood);
        }
        void WallTell(const Rig& r, const RE::hkpRigidBody* a_com, const PpbPelvis::GuideCanalOut& gc, bool on) {
            const bool tell = r.rodKeys == 1 && E::ContactKeysOf(a_com) >= 1;
            if (LogOn() && (g_wall.saidHer != gc.id || g_wall.saidOn != on)) {
                g_wall.saidHer = gc.id;
                g_wall.saidOn  = on;
                if (on && g_wall.mask && tell)
                    logger::info("HSHL WALL ON {:08X} '{}': the wall between her two openings keeps Havok's own stop - {}{} - everything else of her keeps the soft push [hsWallFirm 1]", gc.id, gc.name,
                                 g_wall.have, g_wall.miss.empty() ? std::string() : " | not in her family's table: " + g_wall.miss);
                else if (on)
                    logger::info("HSHL WALL REFUSED {:08X} '{}': {} - her wall stays as soft as the rest of her (B113) [hsWallFirm 1]", gc.id, gc.name,
                                 !g_wall.mask ? "none of its seven capsules is in her family's table"
                                              : (r.rodKeys != 1 ? "your one body's contact points do not name its capsules" : "her centre body's contact points do not name its capsules"));
            }
        }
        std::string WallPull(const Rig& r, const float a_Pr[3]) {
            const int h = r.grabHand;
            if (!r.grabHeld || !r.grabRod || !r.grabTgtOk || h < 0 || h > 1) return std::string("your hand does not hold it");
            const float* X = r.drvXOk ? r.drvX : r.gripX[h];
            float        v[3], g[3], uv[3], ug[3], ax[3], ang = 0.f, d[3];
            for (int c = 0; c < 3; ++c) { v[c] = X[c] - a_Pr[c]; g[c] = r.grabTgt[c] - a_Pr[c]; d[c] = X[c] - r.grabTgt[c]; }
            if (AimGuide::Unit(v, uv) && AimGuide::Unit(g, ug)) AimGuide::Arc(uv, ug, ax, ang);
            return fmt::format("your hand pulls it {:.0f} deg ({:.2f} u off your palm)", ang / kDeg, Len3(d) * kH2S);
        }
        const char* WallSide(const float a_v[3], const float a_front[3]) { return Dot3(a_v, a_front) > 0.f ? "front (vaginal)" : "back (anal)"; }

        void WallTick(Rig& r, const float a_Rr[9], const float a_Pr[3], const float a_tL[3], const float a_baseU[3], const float a_tipU[3], const PpbPelvis::GuideCanalOut& gc, bool a_again) {
            const bool all = PassFiveOn();
            const bool on = WallFirmOn() && !all;
            if (!on) g_wall.latch.firm = 0;
            if (!on && !LogOn()) return;
            RE::Actor* const her = EndGate(gc.id);
            if (!her) return;
            const auto* com = static_cast<const RE::hkpRigidBody*>(GrabDiag::SlotBodyRaw(her, 11, false));
            if (!com) return;
            if (a_again || g_wall.her != gc.id || g_wall.com != com || g_wall.rod != r.rod) WallNew(r, her, com, gc);
            WallTell(r, com, gc, on);
            g_wall.seen = true;
            if (!g_wall.mask || (on && g_wall.latch.firm == g_wall.mask && !LogOn())) return;
            float Rh[9], Ph[3];
            if (!E::BodyTransform(const_cast<RE::hkpRigidBody*>(com), Rh, Ph) || !GoodRot(Rh) || !Finite(Ph, 3)) return;
            const auto toHer = [&](const float a_v[3], float o[3]) {
                float w[3], d[3];
                E::MulVec(a_Rr, a_v, w);
                for (int c = 0; c < 3; ++c) d[c] = a_Pr[c] + w[c] - Ph[c];
                E::MulVecT(Rh, d, o);
                for (int c = 0; c < 3; ++c) o[c] *= kH2S;
            };
            WallCap h[WR::kWall];
            for (int i = 0; i < WR::kWall; ++i) WallCapRead(com, g_wall.child[i], h[i]);
            float A[kLinks][3], B[kLinks][3];
            for (int k = 0; k < kLinks; ++k) { toHer(r.rodA[k], A[k]); toHer(r.rodB[k], B[k]); }
            std::uint64_t deep = 0;
            float         sink = -1.0e9f;
            for (int i = 0; i < WR::kWall; ++i) {
                if (g_wall.child[i] < 0) continue;
                float s = h[i].ok ? -1.0e9f : 1.0e9f;
                for (int k = 0; k < kLinks && h[i].ok; ++k) s = (std::max)(s, r.rodR[k] * kH2S + h[i].r - WR::SegSeg(A[k], B[k], h[i].a, h[i].b));
                if (!(s <= WR::kDeepU)) deep |= 1ull << g_wall.child[i];
                if (h[i].ok && s > sink) { sink = s; if (s > g_wall.sink) { g_wall.sink = s; g_wall.sinkCap = g_wall.cap[i]; } }
            }
            if (on) {
                g_wall.latch.Step(g_wall.mask, deep);
                if (g_wall.latch.firm != g_wall.mask) ++g_wall.waitN;
            }
            if (!LogOn()) return;

            if (sink > 0.f) ++g_wall.n;
            const float z3[3] = { 0.f, 0.f, 0.f };
            float       P[3], Q[3], f[3] = { 0.f, 1.f, 0.f };
            toHer(z3, P);
            toHer(a_tL, Q);
            WallCap hood;
            WallCapRead(com, g_wall.hood, hood);
            if (hood.ok && h[WR::kPerineum].ok && h[WR::kPerineumR].ok)
                for (int c = 0; c < 3; ++c)
                    f[c] = 0.5f * (hood.a[c] + hood.b[c]) - 0.25f * (h[WR::kPerineum].a[c] + h[WR::kPerineum].b[c] + h[WR::kPerineumR].a[c] + h[WR::kPerineumR].b[c]);
            std::string names;
            float       was[3]{}, now[3]{};
            for (int i = 0; i < WR::kWall; ++i) {
                float w0[3], w1[3];
                if (!h[i].ok) { g_wall.pass[i].Forget(); continue; }
                if (!g_wall.pass[i].Step(P, Q, h[i].a, h[i].b, w0, w1)) continue;
                names += fmt::format("{}'{}' (C{}{})", names.empty() ? "" : ", ", g_wall.cap[i], g_wall.child[i],
                                     !on ? "" : (WR::Has(g_wall.latch.firm, static_cast<std::uint32_t>(g_wall.child[i])) ? ", firm" : ", still soft: you stood in it"));
                std::memcpy(was, w0, sizeof was);
                std::memcpy(now, w1, sizeof now);
            }
            PpbPelvis::HisOpeningOut ho;
            const int                in = PpbPelvis::HisOpening(gc.id, a_baseU, a_tipU, g_wall.in, ho);
            if (!names.empty()) {
                (Dot3(now, f) > 0.f ? g_wall.front : g_wall.back) += 1;
                if (WallSay())
                    logger::info("HSHL WALL {:08X} '{}': your shaft's line went THROUGH the wall between her two openings at {} - from her {} side to her {} side | your line goes in by: {} -> {}{} | the "
                                 "guide {} | {} | the wall {} [hsWallFirm {}, hsGuideByLine {}]{}", gc.id, gc.name, names, WallSide(was, f), WallSide(now, f),
                                 g_wall.in < 0 ? "none" : GuideKindName(g_wall.in), in < 0 ? "none" : GuideKindName(in),
                                 in < 0 ? std::string() : fmt::format(" ({:.2f} u deep, {:.0f} % of that canal)", ho.inU, ho.pct),
                                 r.guideOn ? fmt::format("ON (toward her {} opening, {:.1f} deg asked)", GuideKindName(r.guideKind), r.grabHeld && r.grabRod && r.ghFrame == r.frames ? r.ghTurn / kDeg : 0.f)
                                           : std::string("off"),
                                 WallPull(r, a_Pr), on ? "keeps Havok's own stop" : (all ? "and all the rest of her but his five keep Havok's own stop (hsPassFive 1)" : "is as soft as the rest of her"),
                                 WallFirmOn() ? 1 : 0, GuideByLineOn() ? 1 : 0, WallQuiet());
            }
            g_wall.in = in;
        }
        void WallForget() {
            g_wall   = WallState{};
            g_hisWas = PpbPelvis::HisWas{};
            g_wlFirm.store(0ull, std::memory_order_relaxed);
            g_wlCom.store(0u, std::memory_order_relaxed);
        }
        void WallStatsLine() {
            const std::uint32_t p = g_wlPts.load(std::memory_order_relaxed), f = g_wlFree.load(std::memory_order_relaxed);
            if (LogOn() && (g_wall.n > 0 || g_wall.front + g_wall.back > 0 || g_wall.waitN > 0))
                logger::info("HSHL WALL (10 s) {:08X} '{}': your shaft at the wall between her two openings {} frame(s), deepest {:.2f} u in it ({}) | its line went THROUGH it {} time(s) toward her front, {} "
                             "toward her back | {} contact point(s) kept Havok's own stop, {} given back from the soft push | a capsule of it still soft because you stood in it: {} frame(s) [hsWallFirm {}]",
                             g_wall.her, g_wall.name, g_wall.n, (std::max)(0.f, g_wall.sink), g_wall.sinkCap ? g_wall.sinkCap : "-", g_wall.front, g_wall.back, p - g_wall.pts0, f - g_wall.free0, g_wall.waitN,
                             WallFirmOn() ? 1 : 0);
            g_wall.n = g_wall.front = g_wall.back = g_wall.waitN = 0;
            g_wall.sink    = -1.0e9f;
            g_wall.sinkCap = nullptr;
            g_wall.pts0    = p;
            g_wall.free0   = f;
        }

        namespace SR = SolidRule;
        struct SolidState {
            RE::FormID              her{ 0 };
            std::string             name;
            const RE::hkpRigidBody* body[2]{};
            const void*             rod{ nullptr };
            int                     rodFrame{ -9 };
            bool                    seen{ false };
            std::uint32_t           grp{ 0 };
            WR::Passing             pass[2][64];
            bool                    on[2][64]{};
            float                   deep[2][64]{};
            int                     run[2][64]{};

            SR::Hist                touch;
            std::uint32_t           n{ 0 }, nDeep{ 0 }, thru{ 0 };
            float                   sink{ -1.0e9f };
            int                     sinkB{ 0 }, sinkC{ -1 };
            std::string             names;
            bool                    five{ false }, soft{ false }, firm{ false };
            float                   kg{ -1.f }, share{ 0.f };
            std::string             keysText;
            float                   mass{ 0.f };
            int                     keys{ 0 };
            std::uint32_t           pts0{ 0 }, lim0{ 0 }, off0{ 0 }, given0{ 0 };

            bool                    furn{ false };
            std::uint32_t           found0{ 0 }, back0{ 0 }, toi0{ 0 }, else0{ 0 }, belt0{ 0 }, wish0{ 0 }, born0{ 0 };
            std::uint32_t           fsLast{ 0 };
            bool                    fsSeen{ false };
            int                     fsKey{ -1 };
            FurnSeen                fsNow{};
            int                     fsKeyed{ 0 }, fsRule{ 0 }, fsBodies{ 0 };
            std::uint32_t           fsFrames{ 0 }, fsRuleFrames{ 0 };
            bool                    fsRuleWas{ false };
            std::uint32_t           fsBornLast{ 0 };
            bool                    fsOnWas{ false };
            std::uint32_t           fsNone{ 0 };
            std::string             fsWho;
        };
        SolidState    g_solid;

        struct FurnStep { std::uint32_t frames{ 0 }, touch{ 0 }, deep{ 0 }, thru{ 0 }, ruleFrames{ 0 }, seated{ 0 }, none{ 0 }; int keyed{ 0 }, rule{ 0 }, bodies{ 0 }; };
        FurnStep      g_fsStep;
        int           g_slSaid = 0, g_slQuiet = 0;
        std::uint64_t g_slWinMs = 0;
        bool SolidSay() {
            const std::uint64_t now = NowMs();
            if (now - g_slWinMs >= 10000u) { g_slWinMs = now; g_slSaid = 0; }
            if (!LogOn() || g_slSaid >= 6) { ++g_slQuiet; return false; }
            ++g_slSaid;
            return true;
        }
        std::string SolidQuiet() {
            const int q = g_slQuiet;
            g_slQuiet   = 0;
            return q ? fmt::format(" | {} more since the last said line", q) : std::string();
        }
        std::string SolidCap(RE::FormID a_her, int b, int c) {
            auto*                                her = a_her ? RE::TESForm::LookupByID<RE::Actor>(a_her) : nullptr;
            const CapsuleDescriptor::FamilyDesc* fam = her ? CapsuleDescriptor::NewFamilyOf(her) : nullptr;
            const CapsuleDescriptor::ChildDesc*  row = fam ? CapsuleDescriptor::RowIn(fam, b ? 4 : 11, false, c) : nullptr;
            return fmt::format("'{}' ({} C{})", row && row->name ? row->name : "?", b ? "Spine0" : "COM", c);
        }
        std::string SolidKeys() {
            return fmt::format("[hsPassFive {}, hsPassDeep {:.2f}, hsRodKg {:.1f}, the soft push {}, hsWallFirm {}, hsFurnSolid {}]", PassFiveOn() ? 1 : 0, PassDeep(), RodKg(), SoftPushOn() ? "ON" : "off",
                               WallFirmOn() ? 1 : 0, FurnSolidOn() ? 1 : 0);
        }
        std::string SolidPoints() {
            const std::uint32_t p = g_slPts.load(std::memory_order_relaxed) - g_solid.pts0, l = g_slLim.load(std::memory_order_relaxed) - g_solid.lim0, f = g_slOff.load(std::memory_order_relaxed) - g_solid.off0;
            const std::uint32_t g = g_spGiven.load(std::memory_order_relaxed) - g_solid.given0;
            return fmt::format("{} contact point(s) of yours with her that do not pass: {} carried a limit, {} were switched off by somebody else{} | your shaft weighs {:.2f} kg in Havok, its points {} its capsules", p, l, f,
                               g ? fmt::format(", {} given back from the soft push", g) : std::string(), g_solid.mass, g_solid.keys == 1 ? "name" : "do NOT name");
        }

        std::string FurnText() {
            const auto d = [](const std::atomic<std::uint32_t>& a_v, std::uint32_t a_0) { return a_v.load(std::memory_order_relaxed) - a_0; };
            const std::uint32_t toi = d(g_fsToi, g_solid.toi0), els = d(g_fsElse, g_solid.else0), born = d(g_fsBorn, g_solid.born0);
            return fmt::format("off-mark found on {} point(s), put back on {}{}{}{} | her {} bodies: {} keyframed, the game's furniture listener on {} (the most; it stood on her in {} of {} frame(s)) | the game's rule "
                               "wanted {} of yours off{} | the guard's belt refused {}{}",
                               d(g_fsFound, g_solid.found0), d(g_fsBack, g_solid.back0), toi ? fmt::format(" ({} of the found ones: fast-motion stops)", toi) : std::string(),
                               els ? fmt::format(" (+ {} with somebody else's body)", els) : std::string(), born ? fmt::format(" ({} had been off through a step: given a new point's numbers)", born) : std::string(), g_solid.fsBodies, g_solid.fsKeyed, g_solid.fsRule, g_solid.fsRuleFrames, g_solid.fsFrames,
                               d(g_fsWish, g_solid.wish0), g_fsHook > 0 ? "" : (g_fsHook < 0 ? " (NOT WATCHED: see HSHL FURN INSTALL)" : " (not watched: hsFurnSolid was never on)"), d(g_fsBelt, g_solid.belt0),
                               g_solid.fsNone ? fmt::format(" | {} of the found ones cannot be that rule's = SOMEBODY ELSE switches them off; who listens: {}", g_solid.fsNone, g_solid.fsWho) : std::string());
        }

        void FurnTick(RE::Actor* a_her, const RE::hkpRigidBody* const a_hb[2]) {
            int key = 0;
            for (int b = 0; b < 2; ++b)
                if (a_hb[b]) key |= (FurnKeyed(a_hb[b]) ? 1 : 0) << b | (FurnRuleOn(a_hb[b]) ? 1 : 0) << (2 + b);
            const std::uint32_t f = g_fsFound.load(std::memory_order_relaxed), found = f - g_solid.fsLast, n = g_fsBorn.load(std::memory_order_relaxed), born = n - g_solid.fsBornLast;
            g_solid.fsLast     = f;
            g_solid.fsBornLast = n;
            if (!g_solid.fsSeen || key != g_solid.fsKey || (found && !(key >> 2))) g_solid.fsNow = FurnLook(a_her);
            g_solid.fsSeen = true;
            g_solid.fsKey  = key;
            const FurnSeen& s  = g_solid.fsNow;
            g_solid.fsBodies   = (std::max)(g_solid.fsBodies, s.bodies);
            g_solid.fsKeyed    = (std::max)(g_solid.fsKeyed, s.keyed);
            g_solid.fsRule     = (std::max)(g_solid.fsRule, s.rule);
            g_fsStep.bodies    = (std::max)(g_fsStep.bodies, s.bodies);
            g_fsStep.keyed     = (std::max)(g_fsStep.keyed, s.keyed);
            g_fsStep.rule      = (std::max)(g_fsStep.rule, s.rule);
            ++g_solid.fsFrames;
            ++g_fsStep.frames;
            if (s.rule > 0) { ++g_solid.fsRuleFrames; ++g_fsStep.ruleFrames; }
            if (a_her->AsActorState()->GetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal) ++g_fsStep.seated;

            const bool          on     = FurnSolidOn(), kept = g_fsHook > 0 && on && g_solid.fsOnWas;
            const std::uint32_t others = s.rule == 0 && !g_solid.fsRuleWas ? found : (kept ? found - (std::min)(found, born) : 0u);
            if (others) {
                g_solid.fsNone += others;
                g_fsStep.none += others;
                if (g_solid.fsWho.empty()) g_solid.fsWho = FurnNames(a_hb[0]);
            }
            g_solid.fsRuleWas = s.rule > 0;
            g_solid.fsOnWas   = on;
        }
        void SolidWindow() {
            g_solid.touch = SR::Hist{};
            g_solid.n = g_solid.nDeep = g_solid.thru = 0;
            g_solid.sink  = -1.0e9f;
            g_solid.sinkC = -1;
            g_solid.names.clear();
            g_solid.pts0   = g_slPts.load(std::memory_order_relaxed);
            g_solid.lim0   = g_slLim.load(std::memory_order_relaxed);
            g_solid.off0   = g_slOff.load(std::memory_order_relaxed);
            g_solid.given0 = g_spGiven.load(std::memory_order_relaxed);
            g_solid.found0 = g_fsFound.load(std::memory_order_relaxed);
            g_solid.back0  = g_fsBack.load(std::memory_order_relaxed);
            g_solid.toi0   = g_fsToi.load(std::memory_order_relaxed);
            g_solid.else0  = g_fsElse.load(std::memory_order_relaxed);
            g_solid.belt0  = g_fsBelt.load(std::memory_order_relaxed);
            g_solid.wish0  = g_fsWish.load(std::memory_order_relaxed);
            g_solid.born0  = g_fsBorn.load(std::memory_order_relaxed);
            g_solid.fsSeen = false;
            g_solid.fsKeyed = g_solid.fsRule = g_solid.fsBodies = 0;
            g_solid.fsFrames = g_solid.fsRuleFrames = g_solid.fsNone = 0;
            g_solid.fsWho.clear();
        }
        void SolidStatsLine() {
            if (LogOn() && (g_solid.n > 0 || g_solid.thru > 0)) {
                SR::Hist h = g_solid.touch;
                for (int b = 0; b < 2; ++b)
                    for (int c = 0; c < 64; ++c)
                        if (g_solid.on[b][c]) h.Add(g_solid.deep[b][c]);
                const int w = SR::WordOf(g_solid.n, g_solid.nDeep, g_solid.thru);
                logger::info("HSHL SOLID (10 s) {:08X} '{}': {} - every capsule of hers that does not pass, your shaft on her in {} frame(s), {} touch(es): half of them under {:.2f} u deep, 90 % under {:.2f} u, the "
                             "deepest {:.2f} u in {} | deeper than {:.1f} u in {} frame(s) ({:.0f} %) | your shaft's line went THROUGH one {} time(s){} | {} | {} | {}",
                             g_solid.her, g_solid.name, SR::WordText(w), g_solid.n, h.all, h.Pct(0.5f), h.Pct(0.9f), (std::max)(0.f, g_solid.sink),
                             g_solid.sinkC >= 0 ? SolidCap(g_solid.her, g_solid.sinkB, g_solid.sinkC) : std::string("-"), SR::kDeepU, g_solid.nDeep,
                             g_solid.n ? 100.f * static_cast<float>(g_solid.nDeep) / static_cast<float>(g_solid.n) : 0.f, g_solid.thru, g_solid.names.empty() ? std::string() : ": " + g_solid.names,
                             SolidPoints(), FurnText(), g_solid.keysText);
            }
            SolidWindow();
        }
        void SolidForget() {
            g_solid = SolidState{};
            g_slGrp.store(0u, std::memory_order_relaxed);
            SolidWindow();
        }

        void SolidTick(Rig& r, const float a_Rr[9], const float a_Pr[3], const float a_tL[3], const PpbPelvis::GuideCanalOut& gc, bool a_again) {
            if (!LogOn()) return;
            RE::Actor* const her = EndGate(gc.id);
            if (!her) return;
            const RE::hkpRigidBody* const hb[2] = { static_cast<const RE::hkpRigidBody*>(GrabDiag::SlotBodyRaw(her, 11, false)), static_cast<const RE::hkpRigidBody*>(GrabDiag::SlotBodyRaw(her, 4, false)) };
            if (!hb[0]) return;
            if (g_solid.her && g_solid.her != gc.id) SolidStatsLine();
            if (a_again || g_solid.her != gc.id || g_solid.body[0] != hb[0] || g_solid.body[1] != hb[1] || g_solid.rod != r.rod) {
                for (int b = 0; b < 2; ++b)
                    for (int c = 0; c < 64; ++c) { g_solid.pass[b][c].Forget(); g_solid.on[b][c] = false; g_solid.run[b][c] = 0; }
                g_solid.her = gc.id; g_solid.name = gc.name; g_solid.body[0] = hb[0]; g_solid.body[1] = hb[1]; g_solid.rod = r.rod;
                g_solid.fsLast = g_fsFound.load(std::memory_order_relaxed); g_solid.fsSeen = false; g_solid.fsRuleWas = g_solid.fsOnWas = false; g_solid.fsBornLast = g_fsBorn.load(std::memory_order_relaxed);
            }

            if (g_solid.five != PassFiveOn() || g_solid.soft != SoftPushOn() || g_solid.firm != WallFirmOn() || g_solid.kg != r.rodKg || g_solid.share != PassDeep() || g_solid.furn != FurnSolidOn()) {
                SolidStatsLine();
                g_solid.furn = FurnSolidOn();
                g_solid.five = PassFiveOn(); g_solid.soft = SoftPushOn(); g_solid.firm = WallFirmOn(); g_solid.kg = r.rodKg; g_solid.share = PassDeep();
                g_solid.keysText = SolidKeys();
            }
            g_solid.seen     = true;
            g_solid.rodFrame = r.frames;
            const std::uint32_t grp = hb[0]->collidable.broadPhaseHandle.collisionFilterInfo.filter >> 16;
            g_solid.grp  = grp != (g_playerWord.load(std::memory_order_relaxed) >> 16) && grp != g_playerGrp.load(std::memory_order_relaxed) ? grp : 0u;
            g_solid.keys = r.rodKeys;
            float inv[3];
            (void)E::ReadBackMass(E::HkOf(r.rod), g_solid.mass, inv);
            FurnTick(her, hb);
            const bool listed = g_end.armed && g_end.her == gc.id;
            float      worst = -1.0e9f;
            for (int b = 0; b < 2; ++b) {
                float Rh[9], Ph[3];
                if (!hb[b] || !E::BodyTransform(const_cast<RE::hkpRigidBody*>(hb[b]), Rh, Ph) || !GoodRot(Rh) || !Finite(Ph, 3)) continue;
                const auto toHer = [&](const float a_v[3], float o[3]) {
                    float w[3], d[3];
                    E::MulVec(a_Rr, a_v, w);
                    for (int c = 0; c < 3; ++c) d[c] = a_Pr[c] + w[c] - Ph[c];
                    E::MulVecT(Rh, d, o);
                    for (int c = 0; c < 3; ++c) o[c] *= kH2S;
                };
                float       A[kLinks][3], B[kLinks][3], P[3], Q[3];
                const float z3[3] = { 0.f, 0.f, 0.f };
                for (int k = 0; k < kLinks; ++k) { toHer(r.rodA[k], A[k]); toHer(r.rodB[k], B[k]); }
                toHer(z3, P);
                toHer(a_tL, Q);
                const std::uint64_t list = !listed ? 0ull : (b ? static_cast<std::uint64_t>(g_end.now.spine) : g_end.now.com);
                for (int c = 0; c < 64; ++c) {
                    WallCap h;
                    WallCapRead(hb[b], c, h);
                    const std::uint32_t mine = (list >> c) & 1ull ? g_end.now.rod : 0u;
                    float               s = -1.0e9f;
                    for (int k = 0; h.ok && k < kLinks; ++k)
                        if (!((mine >> k) & 1u)) s = (std::max)(s, r.rodR[k] * kH2S + h.r - WR::SegSeg(A[k], B[k], h.a, h.b));

                    if (s >= -SR::kNearU) {
                        g_solid.deep[b][c] = g_solid.on[b][c] ? (std::max)(g_solid.deep[b][c], s) : s;
                        g_solid.on[b][c]   = true;
                    } else if (g_solid.on[b][c]) {
                        g_solid.on[b][c] = false;
                        g_solid.touch.Add(g_solid.deep[b][c]);
                    }
                    worst = (std::max)(worst, s);
                    if (s > g_solid.sink) { g_solid.sink = s; g_solid.sinkB = b; g_solid.sinkC = c; }
                    g_solid.run[b][c] = s > SR::kDeepU ? g_solid.run[b][c] + 1 : 0;
                    if (g_solid.run[b][c] == SR::kRun && SolidSay())
                        logger::info("HSHL SOLID SUNK {:08X} '{}': your shaft has stood {:.2f} u deep in {} for {} frames and it does not pass - NOT a full stop | {} | {} | {}{}", gc.id, gc.name, s,
                                     SolidCap(gc.id, b, c), SR::kRun, SolidPoints(), WallPull(r, a_Pr), SolidKeys(), SolidQuiet());

                    float w0[3], w1[3];
                    if (!h.ok || mine) { g_solid.pass[b][c].Forget(); continue; }
                    if (!g_solid.pass[b][c].Step(P, Q, h.a, h.b, w0, w1)) continue;
                    ++g_solid.thru;
                    ++g_fsStep.thru;
                    if (g_solid.names.size() < 120) g_solid.names += (g_solid.names.empty() ? "" : ", ") + SolidCap(gc.id, b, c);
                    if (SolidSay())
                        logger::info("HSHL SOLID THROUGH {:08X} '{}': your shaft's line went through {}, which does not pass | {} | {} | {}{}", gc.id, gc.name, SolidCap(gc.id, b, c), SolidPoints(),
                                     WallPull(r, a_Pr), SolidKeys(), SolidQuiet());
                }
            }
            if (worst > 0.f) { ++g_solid.n; ++g_fsStep.touch; }
            if (worst > SR::kDeepU) { ++g_solid.nDeep; ++g_fsStep.deep; }
        }

        void SoftPushBegin() {
            g_spOn.store(SoftPushOn(), std::memory_order_relaxed);
            if (FurnSolidOn()) FurnInstall();
            g_fsOn.store(FurnSolidOn(), std::memory_order_relaxed);
            g_spWant    = 0;
            g_spWantHer = 0;
            if (EndVetoMode() > 0 || WallFirmOn()) g_evSeen = true;
            g_end.ticked = false;
            g_wall.seen  = false;
            g_solid.seen = false;
            g_hisAsked   = false;
        }

        void SoftPushTick(Rig& r, const float a_Rr[9], const float a_Pr[3]) {
            const bool sp = g_spOn.load(std::memory_order_relaxed), ev = EndVetoMode() > 0;
            if (!sp && !ev && r.player && !r.pcw && r.rod && FurnSolidOn() && r.spLis != r.rod && !r.spRefused)
                SoftPushAttach(r, "now (hsFurnSolid turned on while it stood: its pairs made from now on)");
            if (!r.player || r.pcw || !r.rod || !(sp || ev)) {
                if (r.player && !r.pcw && r.rod && LogOn()) {
                    float                    t0[3], t1[3], u[3];
                    PpbPelvis::GuideCanalOut g0;
                    if (RodTipLocal(r, t0)) {
                        E::MulVec(a_Rr, t0, t1);
                        for (int c = 0; c < 3; ++c) u[c] = (a_Pr[c] + t1[c] + r.org[c]) * kH2S;
                        if (Finite(u, 3) && PpbPelvis::GuideCanal(u, Len3(t0) * kH2S, g0)) SolidTick(r, a_Rr, a_Pr, t0, g0, g_solid.rodFrame + 1 != r.frames);
                    }
                }
                return;
            }
            if (r.spLis != r.rod && !r.spRefused) SoftPushAttach(r, "now (hsSoftPush / hsCanalEndVeto turned on while it stood: its pairs made from now on)");
            float tL[3], tW[3];
            if (!RodTipLocal(r, tL)) return;
            E::MulVec(a_Rr, tL, tW);
            float tipU[3];
            for (int c = 0; c < 3; ++c) tipU[c] = (a_Pr[c] + tW[c] + r.org[c]) * kH2S;
            if (!Finite(tipU, 3)) return;

            const float reach = CEV::ReachU(SoftReachOn(), GuideReachU(), r.lenSum, Len3(tL) * kH2S);
            PpbPelvis::GuideCanalOut gc;
            float baseU[3];
            for (int c = 0; c < 3; ++c) baseU[c] = (a_Pr[c] + r.org[c]) * kH2S;
            const bool byLine = GuideByLineOn();
            const bool found = PpbPelvis::GuideCanal(tipU, reach, gc, byLine ? baseU : nullptr, byLine ? &g_hisWas : nullptr);
            g_hisAsked = g_hisAsked || byLine;
            if (ev || LogOn())
                EndTick(r, baseU, tipU, found, gc);
            const bool again = g_wall.rodFrame + 1 != r.frames;
            g_wall.rodFrame  = r.frames;
            if (found) WallTick(r, a_Rr, a_Pr, tL, baseU, tipU, gc, again);
            else if (again) g_wall.her = 0;
            if (found) SolidTick(r, a_Rr, a_Pr, tL, gc, again);
            if (!sp || !found) return;

            auto* her = RE::TESForm::LookupByID<RE::Actor>(gc.id);
            auto* you = RE::PlayerCharacter::GetSingleton();
            if (!her || !you || PpbApi::IsExcludedActor(her) || PpbApi::IsChildActor(her) || PpbApi::IsExcludedActor(you) || PpbApi::IsChildActor(you)) return;
            auto* com = static_cast<RE::hkpRigidBody*>(GrabDiag::SlotBodyRaw(her, 11, false));
            if (!com) return;
            const std::uint32_t grp = com->collidable.broadPhaseHandle.collisionFilterInfo.filter >> 16;
            if (grp == 0u || grp == (g_playerWord.load(std::memory_order_relaxed) >> 16) || grp == g_playerGrp.load(std::memory_order_relaxed)) return;
            g_spWant    = grp;
            g_spWantHer = gc.id;
        }

        void SoftPushPublish() {
            if (g_end.her && !g_end.ticked) EndClose("your hard shaft is not there this frame (soft, parked, or its rig went)");
            EndSettle();
            const bool on = g_spOn.load(std::memory_order_relaxed);
            {
                const bool wall = on && g_spWant != 0u && g_wall.seen && g_wall.her == g_spWantHer && WallFirmOn();
                g_wlCom.store(wall ? reinterpret_cast<std::uintptr_t>(g_wall.com) : 0u, std::memory_order_relaxed);
                g_wlFirm.store(wall ? g_wall.latch.firm : 0ull, std::memory_order_relaxed);
                if (!g_hisAsked) g_hisWas = PpbPelvis::HisWas{};
            }
            g_spGroup.store(on ? g_spWant : 0u, std::memory_order_relaxed);
            g_spCode.store(on ? PpbPelvis::OpeningCapCode() : 0u, std::memory_order_relaxed);
            if (on && g_spWant && PpbPelvis::OpeningCapCode()) g_spLast = PpbPelvis::OpeningCapCode();
            g_spBack.store(PassFiveOn() ? g_spLast : 0u, std::memory_order_relaxed);
            g_slGrp.store(LogOn() && g_solid.seen ? g_solid.grp : 0u, std::memory_order_relaxed);
            const RE::FormID her = on && g_spWant ? g_spWantHer : 0u;
            if (her == g_spHer) return;
            static std::uint64_t s_winMs = 0, s_onMs = 0, s_pts0 = 0, s_cap0 = 0;
            static int           s_said = 0, s_quiet = 0;
            const std::uint64_t  now = NowMs();
            if (now - s_winMs >= 10000u) { s_winMs = now; s_said = 0; }
            const std::uint64_t pts = g_spPts.load(std::memory_order_relaxed), capd = g_spCapped.load(std::memory_order_relaxed);
            if (LogOn() && s_said < 4) {
                ++s_said;
                const std::string tail = s_quiet ? fmt::format(" | {} more change(s) since the last said line", s_quiet) : std::string();
                s_quiet = 0;
                if (g_spHer && !her)
                    logger::info("HSHL SOFTPUSH OFF {:08X}: no longer near your tip after {:.1f} s - {} contact point(s) of your shaft with her ragdoll, {} given her opening's cap{}",
                                 g_spHer, static_cast<float>(now - s_onMs) / 1000.f, pts - s_pts0, capd - s_cap0, tail);
                else {
                    auto* a = RE::TESForm::LookupByID<RE::Actor>(her);
                    logger::info("HSHL SOFTPUSH ON {:08X} '{}': near your tip - your shaft presses her ragdoll at most as hard as her opening's own cap (byte {}) [hsSoftPush 1]{}", her,
                                 a ? a->GetName() : "?", static_cast<int>(PpbPelvis::OpeningCapCode()), tail);
                }
            } else
                ++s_quiet;
            if (her && !g_spHer) { s_onMs = now; s_pts0 = pts; s_cap0 = capd; }
            g_spHer = her;
        }

        ShaftSegs::Caps  g_capsU[2];
        std::atomic<int> g_capsAt{ -1 };
        bool             g_capsNow = false;
        void CapsPublish(const Rig& r, bool a_ok, bool a_rod, const float a_Rr[9], const float a_Pr[3], const float a_RB[kLinks][9], const float a_PB[kLinks][3]) {
            static_assert(ShaftSegs::kCaps == kLinks);
            float A[kLinks][3], B[kLinks][3], R[kLinks];
            if (!a_ok || !ShaftCaps(r, a_rod, a_Rr, a_Pr, a_RB, a_PB, A, B, R)) return;
            const int        to = g_capsAt.load(std::memory_order_relaxed) == 0 ? 1 : 0;
            ShaftSegs::Caps& c  = g_capsU[to];
            c.n    = kLinks;
            c.hard = a_rod;
            for (int k = 0; k < kLinks; ++k) {
                for (int j = 0; j < 3; ++j) { c.a[k][j] = (A[k][j] + r.org[j]) * kH2S; c.b[k][j] = (B[k][j] + r.org[j]) * kH2S; }
                c.r[k] = R[k] * kH2S;
            }
            if (!ShaftSegs::Good(c)) return;
            g_capsAt.store(to, std::memory_order_release);
            g_capsNow = true;
        }

        bool TouchInto(const RE::NiAVObject* a_n, const float a_w[3], float o[3]) {
            const Xf x = WorldXf(a_n);
            if (!std::isfinite(x.s) || !(x.s > 0.01f)) return false;
            const float d[3] = { a_w[0] - x.t[0], a_w[1] - x.t[1], a_w[2] - x.t[2] };
            E::MulVecT(x.R, d, o);
            for (int c = 0; c < 3; ++c) o[c] /= x.s;
            return Finite(o, 3);
        }
        void TouchKeep(Rig& r, bool a_rod, const float a_Rr[9], const float a_Pr[3], const float a_RB[kLinks][9], const float a_PB[kLinks][3], bool a_scr, bool a_scrFsmp, const float a_RSc[9],
                       const float a_PSc[3]) {
            if (!r.player && r.par[1]) {
                float A[kLinks][3], B[kLinks][3], R[kLinks];
                bool  ok = ShaftCaps(r, a_rod, a_Rr, a_Pr, a_RB, a_PB, A, B, R);
                const float s = r.par[1]->world.scale;
                for (int k = 0; ok && k < kLinks; ++k) {
                    for (int c = 0; c < 3; ++c) { A[k][c] = (A[k][c] + r.org[c]) * kH2S; B[k][c] = (B[k][c] + r.org[c]) * kH2S; }
                    ok        = TouchInto(r.par[1].get(), A[k], r.tsA[k]) && TouchInto(r.par[1].get(), B[k], r.tsB[k]);
                    r.tsR[k]  = R[k] * kH2S / s;
                }
                r.tsOk = ok;
            }
            r.tsSOk = false;
            if (r.tsScrN <= 0 || !r.scr || !r.scrPar || !(a_scr || a_scrFsmp)) return;
            const Xf    W  = WorldXf(r.scr.get());
            const float ps = r.scrPar->world.scale, s = W.s;
            float       R[9], t[3];
            std::memcpy(R, a_scrFsmp ? W.R : a_RSc, sizeof R);
            for (int c = 0; c < 3; ++c) t[c] = a_scrFsmp ? W.t[c] : (a_PSc[c] + r.org[c]) * kH2S;
            if (!GoodRot(R) || !std::isfinite(s) || !(s > 0.01f)) return;
            bool ok = true;
            for (int i = 0; ok && i < r.tsScrN; ++i) {
                float a[3], b[3], wa[3], wb[3];
                for (int c = 0; c < 3; ++c) { a[c] = r.tsScrA[i][c] * s; b[c] = r.tsScrB[i][c] * s; }
                E::MulVec(R, a, wa);
                E::MulVec(R, b, wb);
                for (int c = 0; c < 3; ++c) { wa[c] += t[c]; wb[c] += t[c]; }
                ok        = TouchInto(r.scrPar.get(), wa, r.tsSA[i]) && TouchInto(r.scrPar.get(), wb, r.tsSB[i]);
                r.tsSR[i] = r.tsScrR[i] * s / ps;
            }
            r.tsSOk = ok;
        }
        void FrameRig(Rig& r, float a_dt, bool a_steps) {
            const auto& t = T();
            ++r.frames;
            r.grabTgtOk = false;
            r.ghKey     = 0;
            if (!r.feedFresh) r.feedOk = false;
            r.feedFresh = false;
            static constexpr float kId[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };

            for (int k = 0; k < kLinks; ++k) {
                float L[9];
                E::RotFromNi(r.gen[k + 1]->local.rotate, L);
                bool same = r.link[k].wrote;
                for (int i = 0; same && i < 9; ++i) same = std::fabs(L[i] - r.link[k].wroteR[i]) < 1e-6f;
                if (!same && GoodRot(L)) std::memcpy(r.link[k].animR, L, sizeof(L));
            }
            if (Log2() && std::memcmp(r.prevAnim0, r.link[0].animR, sizeof(r.prevAnim0)) != 0) {
                float qa[4], qb[4];
                E::QuatFromRot(r.link[0].animR, qa);
                E::QuatFromRot(r.prevAnim0, qb);
                const float ang = 2.f * std::acos(std::clamp(std::fabs(Dot4(qa, qb)), 0.f, 1.f)) / kDeg;
                if (std::isfinite(ang) && ang > 0.05f) {
                    ++r.animMove0Frames;
                    r.animMove0Max = (std::max)(r.animMove0Max, ang);
                }
                std::memcpy(r.prevAnim0, r.link[0].animR, sizeof(r.prevAnim0));
            }
            if (r.scr) {
                float L[9];
                E::RotFromNi(r.scr->local.rotate, L);
                bool same = r.scrWrote;
                for (int i = 0; same && i < 9; ++i) same = std::fabs(L[i] - r.scrWroteR[i]) < 1e-6f;
                if (!same && GoodRot(L)) std::memcpy(r.scrAnimR, L, sizeof(L));
            }

            float sum = 0.f;
            for (int k = 2; k <= kLinks; ++k) {
                const auto& lt = r.gen[k]->local.translate;
                sum += std::sqrt(lt.x * lt.x + lt.y * lt.y + lt.z * lt.z);
            }
            if (std::isfinite(sum) && sum > 0.f) {
                r.lenSum = sum;
                r.lenLo  = (std::min)(r.lenLo, sum);
                r.lenHi  = (std::max)(r.lenHi, sum);
            }
            const float span = (std::max)(0.3f, r.lenHi - r.lenLo);
            r.sNow = std::clamp((r.lenSum - r.lenLo) / span, 0.f, 1.f);
            r.sMin = (std::min)(r.sMin, r.sNow);
            r.sMax = (std::max)(r.sMax, r.sNow);
            const float sm = Smooth(r.sNow);

            if (ChainLockAim() || GrabMode() > 0) {

                const bool byLvl = RigidByLevel();
                const int  lvl   = byLvl ? (r.player ? NpcFinger::PlayerGenLevel() : NpcFinger::GenLevelOf(r.id)) : -1;
                r.chainHard      = RigidRule::HardPoint(byLvl, r.player, lvl, r.chainHard, r.sNow, RigidAtS(), RigidOffS(), RigidOnLvl(), RigidOffLvl());
            } else
                r.chainHard = false;

            const float baseCone  = std::clamp(Num(t.hsBaseCone, 30.f), 1.f, 175.f);
            const float segCone   = std::clamp(Lerp(Num(t.hsSegConeSoft, 30.f), Num(t.hsSegConeHard, 3.f), sm), 0.5f, 175.f);
            const float twist     = std::clamp(Lerp(Num(t.hsTwistSoft, 5.f), Num(t.hsTwistHard, 5.f), sm), 0.2f, 90.f);
            const float tipMult   = (std::max)(0.f, Num(t.hsTwistTipMult, 1.f));
            const float planeHard = std::clamp(Num(t.hsBasePlaneHard, 15.f), 1.f, 85.f) * kDeg;
            const float plane     = Lerp(1.5f, planeHard, sm);
            const float tau       = std::clamp(Lerp(Num(t.hsTauSoft, 0.6f), Num(t.hsTauHard, 0.95f), sm), 0.05f, 1.f);
            const float hz        = (std::max)(0.f, Lerp(Num(t.hsHzSoft, 1.4f), Num(t.hsHzHard, 4.5f), sm));
            const float zeta      = (std::max)(0.f, Lerp(Num(t.hsZetaSoft, 0.3f), Num(t.hsZetaHard, 0.3f), sm));

            const float segHzK    = SegHzHardK(), segZetaK = SegZetaHardK();
            const float hzSeg     = segHzK >= 0.f ? (std::max)(0.f, Lerp(Num(t.hsHzSoft, 1.4f), segHzK, sm)) : hz;
            const float zetaSeg   = segZetaK >= 0.f ? (std::max)(0.f, Lerp(Num(t.hsZetaSoft, 0.3f), segZetaK, sm)) : zeta;
            const float gEff      = Lerp(Num(t.hsGravSoft, 0.4f), Num(t.hsGravHard, 0.f), sm);
            const Xf A = WorldXf(r.par[1].get());
            if (!GoodRot(A.R) || !Finite(A.t, 3)) { ++r.nanSkip; return; }

            float relAnim[kLinks][9], lagK[kLinks][9];
            for (int k = 0; k < kLinks; ++k) {
                if (k == 0) { std::memcpy(lagK[0], kId, 36); std::memcpy(relAnim[0], r.link[0].animR, 36); continue; }
                LagRot(r.gen[k].get(), r.par[k + 1].get(), lagK[k]);
                E::MulRot(lagK[k], r.link[k].animR, relAnim[k]);
            }

            {
                if (!r.restInit) {
                    for (int k = 0; k < kLinks; ++k) {
                        E::QuatFromRot(relAnim[k], r.restQ[k]);
                        std::memcpy(r.fixQ[k], r.restQ[k], sizeof(r.fixQ[k]));
                    }
                    r.restInit = true;
                } else if (a_dt > 0.f && std::isfinite(a_dt)) {
                    const float b = 1.f - std::exp(-a_dt / RestAvgS());
                    if (b > 0.f && b < 1.f)
                        for (int k = 0; k < kLinks; ++k) {
                            float qa[4], qo[4];
                            E::QuatFromRot(relAnim[k], qa);
                            if (!Finite(qa, 4)) continue;
                            E::NlerpQuat(r.restQ[k], qa, b, qo);
                            if (Finite(qo, 4)) std::memcpy(r.restQ[k], qo, sizeof(qo));
                        }
                }
                const int rm = RestModeNow();
                if (rm > 0)
                    for (int k = 0; k < kLinks; ++k) {
                        float m[9];
                        E::RotFromQuat(rm == 2 && k > 0 ? r.fixQ[k] : r.restQ[k], m);
                        if (GoodRot(m)) std::memcpy(relAnim[k], m, sizeof(m));
                    }
                if (rm == 0 && RestBaseOn()) {
                    float m[9];
                    E::RotFromQuat(r.restQ[0], m);
                    if (GoodRot(m)) std::memcpy(relAnim[0], m, sizeof(m));
                }

                if (ChainLockAim() && r.chainHard) {
                    if (!r.lockOk) {
                        for (int k = 1; k < kLinks; ++k) std::memcpy(r.lockRel[k], relAnim[k], sizeof(r.lockRel[k]));
                        r.lockOk = true;
                        if (LogOn()) logger::info("HSHL LOCK {:08X} '{}': hard (s {:.2f}) - the five segments aim at the shape they hold now", r.id, r.name, r.sNow);
                    }
                    for (int k = 1; k < kLinks; ++k) std::memcpy(relAnim[k], r.lockRel[k], sizeof(relAnim[k]));
                } else if (r.lockOk) {
                    r.lockOk = false;
                    if (LogOn()) logger::info("HSHL LOCK {:08X} '{}': {} - the segments follow the live shape again", r.id, r.name, ChainLockAim() ? "soft again" : "hsChainLockAim 0");
                }
                if (Log2()) {
                    for (int k = 0; k < kLinks; ++k) {
                        float q[4];
                        E::QuatFromRot(relAnim[k], q);
                        if (!Finite(q, 4)) continue;
                        if (r.aimPrevOk) {
                            const float ang = 2.f * std::acos(std::clamp(std::fabs(Dot4(q, r.aimPrevQ[k])), 0.f, 1.f)) / kDeg;
                            if (std::isfinite(ang)) {
                                r.aimMoveMax[k] = (std::max)(r.aimMoveMax[k], ang);
                                r.aimMoveSum[k] += ang;
                            }
                        }
                        std::memcpy(r.aimPrevQ[k], q, sizeof(q));
                    }
                    r.aimPrevOk = true;
                } else
                    r.aimPrevOk = false;
            }
            float RB[kLinks][9], PB[kLinks][3], RSc[9];
            float PSc[3]{}, rodPr[3]{};
            bool  writeBones = false, scrOk = false;
            float rodRw[9]{};
            bool  rodWrite = false;
            float rodPw[3]{};
            const bool scrFsmpW = ScrotFsmpOn() && ScrotRefused(r.id);

            const bool grabRun = r.player && !r.pcw &&
                                 (GrabMode() > 0 || r.grabHeld || r.grab[0].cand || r.grab[0].on || r.grab[1].cand || r.grab[1].on || g_grabIgnore.load(std::memory_order_relaxed));
            int grabGate[2] = { GrabRule::kEndNone, GrabRule::kEndNone };
            if (grabRun) GrabGates(grabGate);

            const bool grabNpcRun = r.pcw && !r.player &&
                                    (NpcGrabMode() > 0 || r.grabHeld || r.grab[0].cand || r.grab[0].on || r.grab[1].cand || r.grab[1].on);
            if (grabNpcRun) NpcGrabGates(r, grabGate);
            if (r.ignOn) r.ignReach = true;
            {
                std::optional<E::WorldWriteLock> lk;
                if (!r.pcw) lk.emplace(r.world.get());
                do {

                    float VB[kLinks][3], WB[kLinks][3], RAb[9], PAb[3];
                    bool  readOk = r.anchor && E::BodyTransform(E::HkOf(r.anchor), RAb, PAb) && GoodRot(RAb) && Finite(PAb, 3);
                    for (int k = 0; k < kLinks && readOk; ++k) {
                        void* hk = E::HkOf(r.link[k].bhk);
                        readOk = hk && E::BodyTransform(hk, RB[k], PB[k]) && GoodRot(RB[k]) && Finite(PB[k], 3);
                        if (readOk && (!E::GetVelocity(hk, VB[k], WB[k]) || !Finite(VB[k], 3) || !Finite(WB[k], 3))) {
                            VB[k][0] = VB[k][1] = VB[k][2] = 0.f;
                            WB[k][0] = WB[k][1] = WB[k][2] = 0.f;
                        }
                    }
                    if (!readOk) { ++r.nanSkip; break; }
                    writeBones = true;
                    if (r.scrBody) scrOk = E::BodyTransform(E::HkOf(r.scrBody), RSc, PSc) && GoodRot(RSc);
                    if (r.ignOn) r.ignReach = ShaftReachedByBoxes(r, RB, PB);

                    if (r.player && !r.pcw) {
                        const std::uint32_t pw = PlayerLinkWord(), ageGen = AgeGuard::g_gen.load(std::memory_order_acquire);
                        if (pw && (pw != g_playerWord.load(std::memory_order_relaxed) || ageGen != r.ageGen)) {
                            r.ageGen = ageGen;
                            g_playerWord.store(pw, std::memory_order_relaxed);
                            g_playerGrp.store(HandBox::PlayerGroupLive(), std::memory_order_relaxed);
                            for (int k = 0; k < kLinks; ++k) { E::SetFilterWord(E::HkOf(r.link[k].bhk), pw); E::RefilterLocked(r.world.get(), r.link[k].bhk); }
                            if (r.rod) {
                                for (int k = 0; r.rigidOn && k < kLinks; ++k) { E::SetFilterWord(E::HkOf(r.link[k].bhk), pw | 0x4000u); E::RefilterLocked(r.world.get(), r.link[k].bhk); }
                                E::SetFilterWord(E::HkOf(r.rod), r.rigidOn ? pw : (pw | 0x4000u));
                                E::RefilterLocked(r.world.get(), r.rod);
                            }
                            if (r.scrBody) { E::SetFilterWord(E::HkOf(r.scrBody), pw); E::RefilterLocked(r.world.get(), r.scrBody); }
                            r.scrParked = false;
                        }
                    } else if (!r.pcw) {
                        const std::uint32_t ageGen = AgeGuard::g_gen.load(std::memory_order_acquire);
                        if (ageGen != r.ageGen) { r.ageGen = ageGen; GrabRefilter(r); }
                    }

                    const bool holdWin = HoldWindowsOn();
                    const bool twHold  = TwistHoldOn();
                    for (int k = 0; k < kLinks; ++k) {
                        auto* rd = r.link[k].rd;
                        if (!rd) continue;
                        const float* Rpar = k == 0 ? A.R : RB[k - 1];
                        float relNow[9];
                        E::MulRotT(Rpar, RB[k], relNow);
                        float sw = 0.f, tw = 0.f;
                        SwingTwistY(relAnim[k], relNow, sw, tw);
                        if (std::isfinite(sw) && sw > r.offAimMax[k]) r.offAimMax[k] = sw;
                        const float coneT  = k == 0 ? baseCone : segCone;
                        float       coneD  = std::clamp((std::max)(coneT, sw + 0.5f), 0.5f, 175.f);
                        const float twBase = twist * Lerp(1.f, tipMult, static_cast<float>(k) / static_cast<float>(kLinks - 1));
                        float       twD    = std::clamp((std::max)(twBase, std::fabs(tw) + 0.5f), 0.2f, 90.f);
                        if (holdWin) {

                            if (r.winPrev[k] >= 0.f) coneD = std::clamp((std::max)(coneT, (std::min)(r.winPrev[k], sw + 0.5f)), 0.5f, 175.f);
                            if (r.twPrev[k] >= 0.f) twD = std::clamp((std::max)(twBase, (std::min)(r.twPrev[k], std::fabs(tw) + 0.5f)), 0.2f, 90.f);
                        }

                        if (twHold && !holdWin && r.twPrev[k] >= 0.f) twD = std::clamp((std::max)(twBase, (std::min)(r.twPrev[k], std::fabs(tw) + 0.5f)), 0.2f, 90.f);
                        if (std::isfinite(tw) && std::fabs(tw) > r.twAimMax[k]) r.twAimMax[k] = std::fabs(tw);
                        r.winPrev[k] = coneD;
                        r.twPrev[k]  = twD;
                        r.coneMin = (std::min)(r.coneMin, coneD);
                        r.coneMax = (std::max)(r.coneMax, coneD);
                        const float* m = relAnim[k];
                        const float c0[3] = { m[1], m[4], m[7] }, c1[3] = { m[0], m[3], m[6] };
                        float c2[3];
                        Cross3(c0, c1, c2);
                        float piv[3];
                        bool  pivOk = false;
                        if (k == 0) {
                            const auto& lt = r.gen[1]->local.translate;
                            piv[0] = lt.x * A.s * kS2H; piv[1] = lt.y * A.s * kS2H; piv[2] = lt.z * A.s * kS2H;
                            pivOk = Finite(piv, 3);
                        } else {
                            float rp[3];
                            if (RelPos(r.gen[k].get(), r.gen[k + 1].get(), rp)) {
                                const float s = r.gen[k]->world.scale;
                                piv[0] = rp[0] * s * kS2H; piv[1] = rp[1] * s * kS2H; piv[2] = rp[2] * s * kS2H;
                                pivOk = Finite(piv, 3);
                            }
                        }
                        if (!Finite(c0, 3) || !Finite(c2, 3)) continue;
                        auto& TB = rd->atoms.transforms.transformB;
                        TB.rotation.col0 = RE::hkVector4(c0[0], c0[1], c0[2], 0.f);
                        TB.rotation.col1 = RE::hkVector4(c1[0], c1[1], c1[2], 0.f);
                        TB.rotation.col2 = RE::hkVector4(c2[0], c2[1], c2[2], 0.f);
                        if (pivOk) TB.translation = RE::hkVector4(piv[0], piv[1], piv[2], 0.f);
                        rd->atoms.coneLimit.maxAngle  = coneD * kDeg;
                        rd->atoms.twistLimit.minAngle = -twD * kDeg;
                        rd->atoms.twistLimit.maxAngle = twD * kDeg;
                        rd->atoms.twistLimit.angularLimitsTauFactor = rd->atoms.coneLimit.angularLimitsTauFactor = tau;
                        if (k == 0 && rd->atoms.planesLimit.enabled) {
                            const float side = Dot3(std::array<float, 3>{ relNow[0], relNow[3], relNow[6] }.data(), c0);
                            const float sideNow = std::fabs(std::asin(std::clamp(side, -1.f, 1.f)));
                            float pl = std::clamp((std::max)(plane, sideNow + 0.5f * kDeg), 0.02f, 1.5f);
                            if (holdWin && r.plPrev >= 0.f) pl = std::clamp((std::max)(plane, (std::min)(r.plPrev, sideNow + 0.5f * kDeg)), 0.02f, 1.5f);
                            r.plPrev = pl;
                            rd->atoms.planesLimit.minAngle = -pl;
                            rd->atoms.planesLimit.maxAngle = pl;
                            rd->atoms.planesLimit.angularLimitsTauFactor = tau;
                        }
                    }
                    if (r.scrRd && r.scr) {
                        const float* m = r.scrAnimR;
                        const float c0[3] = { m[1], m[4], m[7] }, c1[3] = { m[0], m[3], m[6] };
                        float c2[3];
                        Cross3(c0, c1, c2);
                        if (Finite(c0, 3) && Finite(c2, 3)) {
                            auto& TB = r.scrRd->atoms.transforms.transformB;
                            TB.rotation.col0 = RE::hkVector4(c0[0], c0[1], c0[2], 0.f);
                            TB.rotation.col1 = RE::hkVector4(c1[0], c1[1], c1[2], 0.f);
                            TB.rotation.col2 = RE::hkVector4(c2[0], c2[1], c2[2], 0.f);
                        }
                    }

                    for (int k = 0; k < kLinks; ++k) {
                        Link& l = r.link[k];
                        const auto& lt = r.gen[k + 1]->local.translate;
                        const float lp = std::sqrt(lt.x * lt.x + lt.y * lt.y + lt.z * lt.z);
                        float ln = l.lenNextW;
                        if (k + 1 < kLinks) {
                            float rp[3];
                            if (RelPos(r.gen[k + 1].get(), r.gen[k + 2].get(), rp)) ln = Len3(rp);
                        }
                        if (!std::isfinite(lp) || !std::isfinite(ln) || (std::fabs(lp - l.lenPrevW) < 0.01f && std::fabs(ln - l.lenNextW) < 0.01f)) continue;
                        const float fp = l.lenPrev0 > 0.05f ? std::clamp(lp / l.lenPrev0, 0.3f, 3.f) : 1.f;
                        const float fn = (k + 1 < kLinks && l.lenNext0 > 0.05f) ? std::clamp(ln / l.lenNext0, 0.3f, 3.f) : 1.f;
                        const float s  = r.gen[k + 1]->world.scale;
                        float a[1][3], b[1][3], rr[1];
                        for (int c = 0; c < 3; ++c) {
                            a[0][c] = l.rowA[c] * s * kS2H;
                            b[0][c] = l.rowB[c] * s * kS2H;
                        }
                        a[0][1] = (l.rowA[1] >= 0.f ? l.rowA[1] * fn : l.rowA[1] * fp) * s * kS2H;
                        b[0][1] = (l.rowB[1] >= 0.f ? l.rowB[1] * fn : l.rowB[1] * fp) * s * kS2H;
                        rr[0]   = l.rowR * s * kS2H;
                        if (E::RewriteCapsules(E::HkOf(l.bhk), 1, a, b, rr)) { l.lenPrevW = lp; l.lenNextW = ln; }
                    }
                    if (!a_steps || !(a_dt > 0.f)) break;

                    float qA[4], pA[3];
                    E::QuatFromRot(A.R, qA);
                    ToW(r, A.t, pA);
                    const bool jump = r.lastAncOk && Len3(std::array<float, 3>{ A.t[0] - r.lastAnc[0], A.t[1] - r.lastAnc[1], A.t[2] - r.lastAnc[2] }.data()) > kJumpU;
                    std::memcpy(r.lastAnc, A.t, sizeof(A.t));
                    const bool first = !r.lastAncOk;
                    r.lastAncOk = true;
                    const float inv = 1.f / a_dt;
                    void* hkA = E::HkOf(r.anchor);
                    if (first || jump) {
                        ++r.reseats;
                        writeBones = false;
                        if (hkA) { E::SetPose(hkA, pA, qA); E::ZeroVelocity(hkA); }
                        for (int k = 0; k < kLinks; ++k) {
                            const Xf Wk = WorldXf(r.gen[k + 1].get());
                            float q[4], p[3];
                            E::QuatFromRot(Wk.R, q);
                            ToW(r, Wk.t, p);
                            if (GoodRot(Wk.R) && Finite(p, 3)) { E::SetPose(E::HkOf(r.link[k].bhk), p, q); E::ZeroVelocity(E::HkOf(r.link[k].bhk)); }
                        }
                        if (r.scrAnchor && r.scrPar && r.scr) {
                            const Xf SP = WorldXf(r.scrPar.get()), SW = WorldXf(r.scr.get());
                            float q[4], p[3];
                            E::QuatFromRot(SP.R, q); ToW(r, SP.t, p);
                            E::SetPose(E::HkOf(r.scrAnchor), p, q); E::ZeroVelocity(E::HkOf(r.scrAnchor));
                            E::QuatFromRot(SW.R, q); ToW(r, SW.t, p);
                            if (r.scrBody) { E::SetPose(E::HkOf(r.scrBody), p, q); E::ZeroVelocity(E::HkOf(r.scrBody)); }
                        }
                        if (r.rod) {
                            const Xf W0 = WorldXf(r.gen[1].get());
                            float q[4], p[3];
                            E::QuatFromRot(W0.R, q);
                            ToW(r, W0.t, p);
                            if (GoodRot(W0.R) && Finite(p, 3)) { E::SetPose(E::HkOf(r.rod), p, q); E::ZeroVelocity(E::HkOf(r.rod)); }
                        }
                        break;
                    }
                    if (hkA) E::KeyframeTo(hkA, pA, qA, inv);
                    if (r.scrAnchor && r.scrPar) {
                        const Xf SP = WorldXf(r.scrPar.get());
                        float q[4], p[3];
                        E::QuatFromRot(SP.R, q);
                        ToW(r, SP.t, p);
                        if (GoodRot(SP.R) && Finite(p, 3)) E::KeyframeTo(E::HkOf(r.scrAnchor), p, q, inv);
                    }

                    if (grabRun || grabNpcRun) GrabTick(r, RB, PB, grabGate);
                    if ((r.player && !r.pcw) || (r.pcw && !r.player)) PoseTick(r, RB, PB);
                    if (r.player && !r.pcw) HitTick(r, RB, PB);
                    const float yield  = r.grabHeld ? 0.f : TouchYield();
                    int         kTouch = kLinks;
                    if (yield > 0.f || Log2())
                        for (int k = 0; k < kLinks; ++k) {
                            auto* rb = static_cast<RE::hkpRigidBody*>(E::HkOf(r.link[k].bhk));
                            if (!rb) continue;
                            bool hit = false;
                            for (const auto& en : rb->collidable.collisionEntries) {
                                const auto* pc = en.partner;
                                const auto  pv = reinterpret_cast<std::uintptr_t>(pc);
                                if (pv < 0x10000u || (pv & 7u) != 0u || pv > 0x00007FFFFFFFFFFFull) continue;
                                const std::uint32_t f = pc->broadPhaseHandle.collisionFilterInfo.filter, part = (f >> 8) & 0x1Fu;
                                if ((f & 0x7Fu) == kLayerHiggs && part >= 2u && part <= 6u && !(f & 0x4000u)) {
                                    hit = true;
                                    break;
                                }
                            }
                            if (!hit) continue;
                            ++r.touchFrames[k];
                            if (kTouch == kLinks) kTouch = k;
                        }
                    const bool touchReal = TouchRealOn();
                    if (touchReal && (yield > 0.f || Log2())) kTouch = RealTouchFirst(r, RB, PB);
                    if (Log2())
                        for (int k = 0; k < kLinks; ++k) {
                            auto* rb = static_cast<RE::hkpRigidBody*>(E::HkOf(r.link[k].bhk));
                            if (!rb) continue;
                            for (const auto& en : rb->collidable.collisionEntries) {
                                const auto* pc = en.partner;
                                const auto  pv = reinterpret_cast<std::uintptr_t>(pc);
                                if (pv < 0x10000u || (pv & 7u) != 0u || pv > 0x00007FFFFFFFFFFFull) continue;
                                const std::uint32_t f = pc->broadPhaseHandle.collisionFilterInfo.filter;
                                ++r.partners[((f & 0x7Fu) << 8) | ((f >> 8) & 0x1Fu)];
                            }
                        }
                    float WA[3]{}, VA[3]{};
                    if (!hkA || !E::GetVelocity(hkA, VA, WA) || !Finite(WA, 3)) WA[0] = WA[1] = WA[2] = 0.f;

                    float g[3] = { 0.f, 0.f, -9.8f };
                    {
                        const void* hw = r.pcw ? nullptr : E::GetHkpWorld(r.world.get());
                        float gw[3];
                        if (hw && E::WorldGravity(hw, gw) && Finite(gw, 3)) std::memcpy(g, gw, sizeof(g));
                    }
                    float V[kLinks][3], W[kLinks][3], com[kLinks][3];
                    for (int k = 0; k < kLinks; ++k) {
                        std::memcpy(V[k], VB[k], 12);
                        std::memcpy(W[k], WB[k], 12);
                        float cw[3];
                        E::MulVec(RB[k], r.link[k].comM, cw);
                        for (int c = 0; c < 3; ++c) com[k][c] = PB[k][c] + cw[c];
                    }
                    const float om    = kTwoPi * hz;
                    const float den   = 1.f + 2.f * zeta * om * a_dt + om * om * a_dt * a_dt;

                    const float omS   = kTwoPi * hzSeg;
                    const float denS  = 1.f + 2.f * zetaSeg * omS * a_dt + omS * omS * a_dt * a_dt;

                    const float omG   = r.grabHeld ? kTwoPi * GrabHz() : 0.f;
                    const float denG  = r.grabHeld ? 1.f + 2.f * GrabZeta() * omG * a_dt + omG * omG * a_dt * a_dt : 1.f;
                    const bool  ybo   = YieldBaseOnly();
                    const float carry = sm;
                    for (int k = 0; k < kLinks && den >= 1.f; ++k) {
                        const float* Rpar = k == 0 ? A.R : RB[k - 1];
                        float aimW[9], e[3];
                        E::MulRot(Rpar, relAnim[k], aimW);
                        ErrOf(aimW, RB[k], e);
                        if (k == 0 && r.grabHeld && !r.grabRod) SwingKeep(r, aimW, RB[0]);
                        const bool  grabK = k == 0 && r.grabHeld && !r.grabRod && GrabErr(r, PB[0], e);
                        const float omK   = grabK ? omG : (k == 0 ? om : omS);
                        const float denK  = grabK ? denG : (k == 0 ? den : denS);
                        float WT[3];
                        if (grabK) FeedSpin(r, PB[0], WA, a_dt, WT);
                        const float* Wpar = k == 0 ? (grabK ? WT : WA) : W[k - 1];
                        float du[3];
                        for (int c = 0; c < 3; ++c) {
                            const float u = W[k][c] - Wpar[c];
                            du[c] = (u + a_dt * omK * omK * e[c]) / denK - u;
                        }
                        if (!Finite(du, 3)) { ++r.nanSkip; continue; }
                        if ((ybo ? (k == 0 && kTouch < kLinks) : k >= kTouch) && yield > 0.f) {
                            if (touchReal)
                                for (int c = 0; c < 3; ++c) {
                                    const float u = W[k][c] - Wpar[c];
                                    du[c] = (u + a_dt * omK * omK * e[c] * (1.f - yield)) / denK - u;
                                }
                            else
                                for (int c = 0; c < 3; ++c) du[c] *= 1.f - yield;
                        }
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
                                const float fy = (!ybo && j >= kTouch) ? 1.f - yield : 1.f;
                                for (int c = 0; c < 3; ++c) {
                                    W[j][c] += fy * (carry * du[c]);
                                    V[j][c] += fy * (lin[c] + carry * cj[c]);
                                }
                            }
                        }
                    }
                    for (int k = 0; k < kLinks; ++k)
                        for (int c = 0; c < 3; ++c) V[k][c] -= g[c] * a_dt * (1.f - gEff);
                    if (const float brake = SoftBrake(); brake > 0.f && sm < 1.f) {
                        const float fb = std::exp(-brake * a_dt * (1.f - sm));
                        for (int k = 0; k < kLinks; ++k) {
                            const float rA[3] = { com[k][0] - PAb[0], com[k][1] - PAb[1], com[k][2] - PAb[2] };
                            float vA[3];
                            Cross3(WA, rA, vA);
                            for (int c = 0; c < 3; ++c) {
                                vA[c] += VA[c];
                                V[k][c] = vA[c] + (V[k][c] - vA[c]) * fb;
                                W[k][c] = WA[c] + (W[k][c] - WA[c]) * fb;
                            }
                        }
                    }

                    const float gapM = (std::max)(0.1f, Num(t.hsGapU, 1.5f)) * kS2H * A.s;
                    const bool  gapVelMode = GapByVelocity();
                    for (int k = 0; k < kLinks; ++k) {
                        if (!r.link[k].rd) continue;
                        const float* Rpar = k == 0 ? RAb : RB[k - 1];
                        const float* Ppar = k == 0 ? PAb : PB[k - 1];
                        float pv[3], pw[3];
                        Col(r.link[k].rd->atoms.transforms.transformB.translation, pv);
                        E::MulVec(Rpar, pv, pw);
                        const float d[3] = { Ppar[0] + pw[0] - PB[k][0], Ppar[1] + pw[1] - PB[k][1], Ppar[2] + pw[2] - PB[k][2] };
                        const float dl = Len3(d);
                        if (!(dl > gapM) || !std::isfinite(dl)) continue;
                        ++r.gaps;
                        r.gapMaxU = (std::max)(r.gapMaxU, dl * kH2S);
                        const float n[3] = { d[0] / dl, d[1] / dl, d[2] / dl };
                        if (gapVelMode) {

                            ++r.gapVel;
                            for (int j = k; j < kLinks; ++j) {
                                const float vs = Dot3(V[j], n);
                                if (vs < 0.f) for (int c = 0; c < 3; ++c) V[j][c] -= vs * n[c];
                                for (int c = 0; c < 3; ++c) V[j][c] += d[c] * inv;
                            }
                            continue;
                        }
                        for (int j = k; j < kLinks; ++j) {
                            for (int c = 0; c < 3; ++c) PB[j][c] += d[c];
                            float q[4];
                            E::QuatFromRot(RB[j], q);
                            E::SetPose(E::HkOf(r.link[j].bhk), PB[j], q);
                            const float vs = Dot3(V[j], n);
                            if (vs < 0.f) for (int c = 0; c < 3; ++c) V[j][c] -= vs * n[c];
                        }
                    }
                    for (int k = 0; k < kLinks; ++k) {
                        if (!Finite(V[k], 3) || !Finite(W[k], 3)) { ++r.nanSkip; continue; }
                        E::SetVelocity(E::HkOf(r.link[k].bhk), V[k], W[k]);
                    }

                    if (HardRigidOn() || r.rigidOn || r.rod) {

                        const bool    hardK     = HardRigidOn(), byLvl = RigidByLevel();
                        const int     rigLvl    = hardK && byLvl ? (r.player ? NpcFinger::PlayerGenLevel() : NpcFinger::GenLevelOf(r.id)) : -1;

                        const RigidRule::Step rStep = RigidRule::OneBodyStep(r.rigidMem, hardK, byLvl, r.player, rigLvl, r.rigidOn, r.sNow, RigidAtS(), RigidOffS(), RigidOnLvl(), RigidOffLvl());
                        const bool    wantRigid = rStep.want;
                        if (LogOn() && rStep.blockedOn && !r.rigidMem.saidLowered) {
                            r.rigidMem.saidLowered = true;
                            logger::info("HSHL RIGID KEPT SOFT {:08X} '{}': PPB lowered him (stroke level 1 -> 0: SOSFlaccid) while his mesh is still drawn erect (s {:.2f}: TNG's blend) - no "
                                         "one body until his drawn shaft is down (s <= {:.2f}) or rises again (more than {:.2f} above its lowest: another mod raises him) (B124 r2)",
                                         r.id, r.name, r.sNow, RigidOffS(), RigidRule::kRiseS);
                        }
                        if (LogOn() && rStep.keptOn && !r.rigidMem.saidHeld) {
                            r.rigidMem.saidHeld = true;
                            logger::info("HSHL RIGID KEPT HARD {:08X} '{}': another mod holds him erect (s {:.2f}) - PPB's stroke level {} keeps the ONE body (its levels 1..{} never soften "
                                         "him; the chain only when his drawn shaft is down, s <= {:.2f}) (B124 r2)", r.id, r.name, r.sNow, rigLvl, RigidOnLvl() - 1, RigidOffS());
                        }
                        std::uint32_t wLink[kLinks];
                        for (int k = 0; k < kLinks; ++k) wLink[k] = r.player ? g_playerWord.load(std::memory_order_relaxed) : NpcWord(r.slot, k + 1);
                        auto setWord = [&](void* a_b, std::uint32_t a_w) {
                            if (!a_b) return;
                            E::SetFilterWord(E::HkOf(a_b), a_w);
                            if (!r.pcw) E::RefilterLocked(r.world.get(), a_b);
                            else if (g_rw && g_tid) g_rw->RefilterBody(g_tid, r.id, a_b, PPBRW::kRefilterFull);
                        };

                        if (wantRigid && !r.rod && !r.rodFailed) {
                            float       a6[kLinks][3], b6[kLinks][3], r6[kLinks];
                            const char* why = nullptr;
                            float       mKg = 0.f, Lr = 0.f;
                            if (!RodGeom(r, a6, b6, r6)) why = "his drawn chain's geometry is not a number";
                            else {
                                E::BodyDesc d;
                                float q0[4];
                                E::QuatFromRot(RB[0], q0);
                                std::memcpy(d.posM, PB[0], sizeof(d.posM));
                                std::memcpy(d.quat, q0, sizeof(q0));
                                d.customEnds = true;
                                std::memcpy(d.endA, a6[0], 12);
                                std::memcpy(d.endB, b6[0], 12);
                                d.radiusM = r6[0];
                                static thread_local float exA[kLinks - 1][3], exB[kLinks - 1][3], exR[kLinks - 1];
                                for (int k = 1; k < kLinks; ++k) {
                                    std::memcpy(exA[k - 1], a6[k], 12);
                                    std::memcpy(exB[k - 1], b6[k], 12);
                                    exR[k - 1] = r6[k];
                                }
                                d.nExtra    = kLinks - 1;
                                d.extraA    = exA;
                                d.extraB    = exB;
                                d.extraR    = exR;
                                d.customCom = true;
                                for (int c = 0; c < 3; ++c) d.comM[c] = r.rodCom[c] = 0.5f * (b6[0][c] + a6[kLinks - 1][c]);
                                Lr  = (std::max)(Dist3(a6[kLinks - 1], b6[0]), 0.005f);
                                mKg = static_cast<float>(kLinks) * (std::max)(2.f, Num(t.hsLinkKg, 2.f));
                                if (r.player && !r.pcw) mKg = RodKg();
                                d.massKg             = mKg;
                                d.inertiaIsoKgM2     = (std::max)(mKg * Lr * Lr / 12.f, 1e-5f);
                                d.inertiaMult        = (std::max)(0.01f, Num(t.hsInertiaMult, 2.f));
                                d.linearDamping      = 0.f;
                                d.angularDamping     = 0.f;
                                d.gravityFactor      = 1.f;
                                d.friction           = r.player ? HsFriction() : 0.3f;
                                d.restitution        = 0.f;
                                d.maxLinearVelocity  = kMaxLinMs;
                                d.maxAngularVelocity = kMaxAngRs;
                                d.filterInfo         = wLink[0] | 0x4000u;
                                d.keyframed          = false;

                                const bool wantKeys  = r.player && !r.pcw && g_evSeen;
                                d.shapeKeys          = wantKeys ? 1 : -1;
                                const int qual = r.pcw ? std::clamp(static_cast<int>(Num(t.hsQuality, 4.f) + 0.5f), 2, 4) : -1;
                                r.rod = MakeBody(r, d, qual);
                                if (r.rod && wantKeys) r.rodKeys = E::ContactKeysOf(E::HkOf(r.rod)) == 1 ? 1 : -1;
                                r.rodKg = r.rod && r.player && !r.pcw ? mKg : 0.f;
                                if (r.rod && r.player && !r.pcw && (g_spOn.load(std::memory_order_relaxed) || EndVetoMode() > 0 || FurnSolidOn()))
                                    SoftPushAttach(r, "at its birth (parked: every pair it makes calls every step)");
                                if (!r.rod) why = "the rod body was refused";
                                else {
                                    E::JointDesc j;
                                    const float dp[3] = { PB[0][0] - PAb[0], PB[0][1] - PAb[1], PB[0][2] - PAb[2] };
                                    E::MulVecT(RAb, dp, j.pivotB);
                                    std::memcpy(r.rodPivB, j.pivotB, sizeof(r.rodPivB));
                                    float rel[9];
                                    E::MulRotT(RAb, RB[0], rel);
                                    const float y[3] = { 0.f, 1.f, 0.f }, x[3] = { 1.f, 0.f, 0.f };
                                    std::memcpy(j.twistA, y, sizeof(y));
                                    std::memcpy(j.planeA, x, sizeof(x));
                                    E::MulVec(rel, y, j.twistB);
                                    E::MulVec(rel, x, j.planeB);
                                    j.twistLo  = -twist * kDeg;
                                    j.twistHi  = twist * kDeg;
                                    j.cone     = std::clamp(baseCone, 1.f, 175.f) * kDeg;
                                    j.tau      = tau;
                                    j.friction = 0.f;
                                    void* w  = E::MakeRagdollJoint(E::HkOf(r.rod), E::HkOf(r.anchor), j, GroupOf(r.slot, 1), nullptr);
                                    auto* rd = w ? RagdollData(w) : nullptr;
                                    if (rd) {
                                        rd->atoms.planesLimit.minAngle = -1.5f;
                                        rd->atoms.planesLimit.maxAngle = 1.5f;
                                        rd->atoms.planesLimit.enabled  = true;
                                    }
                                    if (w && AddJoint(r, w, r.rod, r.anchor)) {
                                        r.rodJoint = w;
                                        if (rd) {
                                            const auto& TA = rd->atoms.transforms.transformA;
                                            const auto& TB = rd->atoms.transforms.transformB;
                                            float a0[3], a1[3], at[3], b0[3], b1[3], bt[3];
                                            Col(TA.rotation.col0, a0); Col(TA.rotation.col1, a1); Col(TA.translation, at);
                                            Col(TB.rotation.col0, b0); Col(TB.rotation.col1, b1); Col(TB.translation, bt);
                                            float dev = 0.f;
                                            for (int c = 0; c < 3; ++c)
                                                dev = (std::max)({ dev, std::fabs(a0[c] - y[c]), std::fabs(a1[c] - x[c]), std::fabs(at[c]), std::fabs(b0[c] - j.twistB[c]),
                                                                   std::fabs(b1[c] - j.planeB[c]), std::fabs(bt[c] - j.pivotB[c]) });
                                            if (std::isfinite(dev) && dev < 1e-3f) r.rodRd = rd;
                                        }
                                    } else
                                        why = "its base joint was refused";
                                }
                                if (why && r.rod) {
                                    if (!r.pcw) E::RemoveBodyLocked(r.rod, r.world.get());
                                    else if (g_rw && g_tid) g_rw->RemoveBody(g_tid, r.id, r.rod);
                                    r.rod = nullptr;
                                }
                                if (!why) {
                                    std::memcpy(r.rodA, a6, sizeof(a6));
                                    std::memcpy(r.rodB, b6, sizeof(b6));
                                    std::memcpy(r.rodR, r6, sizeof(r6));
                                }
                            }
                            if (why) {
                                r.rodFailed = true;
                                if (LogOn()) logger::info("HSHL RIGID {:08X} '{}': NOT made - {} - his six-link chain stays the shaft", r.id, r.name, why);
                            } else if (LogOn())
                                logger::info("HSHL RIGID {:08X} '{}' ({}): the ONE-body shaft made - his {} capsules lengthened to overlap, {:.1f} kg, {:.2f} u long, friction {}, base joint {} | "
                                             "parked until s >= hsRigidAtS {:.2f}", r.id, r.name, r.pcw ? "his PCW" : "the game world", kLinks, mKg, Lr * kH2S, FricText(r.player) + RodFricBack(r),
                                             r.rodRd ? "proven for the live window" : "NOT proven (its build window only)", RigidAtS());
                        }
                        if (r.rod && r.rodKg > 0.f) RodWeightTick(r);

                        if (wantRigid && r.rod && !r.rigidOn) {
                            float a6[kLinks][3], b6[kLinks][3], r6[kLinks];
                            if (RodGeom(r, a6, b6, r6) && E::RewriteCapsules(E::HkOf(r.rod), kLinks, a6, b6, r6)) {
                                std::memcpy(r.rodA, a6, sizeof(a6));
                                std::memcpy(r.rodB, b6, sizeof(b6));
                                std::memcpy(r.rodR, r6, sizeof(r6));
                            }
                            float q0[4], vM[3]{}, wM[3]{};
                            E::QuatFromRot(RB[0], q0);
                            for (int k = 0; k < kLinks; ++k)
                                for (int c = 0; c < 3; ++c) {
                                    vM[c] += VB[k][c] / static_cast<float>(kLinks);
                                    wM[c] += WB[k][c] / static_cast<float>(kLinks);
                                }
                            if (RigidBaseVel()) {
                                float off[3], d0[3], x0[3];
                                for (int c = 0; c < 3; ++c) d0[c] = r.rodCom[c] - r.link[0].comM[c];
                                E::MulVec(RB[0], d0, off);
                                Cross3(WB[0], off, x0);
                                for (int c = 0; c < 3; ++c) { vM[c] = VB[0][c] + x0[c]; wM[c] = WB[0][c]; }
                            }
                            E::SetPose(E::HkOf(r.rod), PB[0], q0);
                            E::SetVelocity(E::HkOf(r.rod), vM, wM);
                            setWord(r.rod, wLink[0]);
                            for (int k = 0; k < kLinks; ++k) setWord(r.link[k].bhk, wLink[k] | 0x4000u);
                            r.rigidOn    = true;
                            for (int k = 0; k < kLinks; ++k) E::RotFromNi(r.gen[k + 1]->local.rotate, r.rigidLoc[k]);
                            r.rodWinPrev = r.rodTwPrev = r.rodPlPrev = -1.f;
                            ++r.rigidSwaps;
                            if (LogOn())
                                logger::info("HSHL RIGID ON {:08X} '{}': {} - ONE body now, seated on the base link, {} speed {:.2f} m/s and spin "
                                             "{:.2f} rad/s handed over; the six links parked", r.id, r.name, RigidWhy(r, true),
                                             RigidBaseVel() ? "the BASE link's (at the body's centre of mass)" : "the chain's", Len3(vM), Len3(wM));
                        } else if (!wantRigid && r.rigidOn) {
                            void* hkR = E::HkOf(r.rod);
                            float Rr[9], Pr[3], Vr[3]{}, Wr[3]{};
                            const bool rok = hkR && E::BodyTransform(hkR, Rr, Pr) && GoodRot(Rr) && Finite(Pr, 3);
                            if (!hkR || !E::GetVelocity(hkR, Vr, Wr) || !Finite(Vr, 3) || !Finite(Wr, 3)) Vr[0] = Vr[1] = Vr[2] = Wr[0] = Wr[1] = Wr[2] = 0.f;
                            float comW[3]{};
                            if (rok) {
                                E::MulVec(Rr, r.rodCom, comW);
                                for (int c = 0; c < 3; ++c) comW[c] += Pr[c];
                            }
                            for (int k = 0; k < kLinks; ++k) {
                                const Xf Wk = WorldXf(r.gen[k + 1].get());
                                float q[4], p[3];
                                E::QuatFromRot(Wk.R, q);
                                ToW(r, Wk.t, p);
                                if (!GoodRot(Wk.R) || !Finite(p, 3)) continue;
                                float v[3]{}, wv[3]{};
                                if (rok) {
                                    const float rr[3] = { p[0] - comW[0], p[1] - comW[1], p[2] - comW[2] };
                                    Cross3(Wr, rr, v);
                                    for (int c = 0; c < 3; ++c) { v[c] += Vr[c]; wv[c] = Wr[c]; }
                                }
                                E::SetPose(E::HkOf(r.link[k].bhk), p, q);
                                E::SetVelocity(E::HkOf(r.link[k].bhk), v, wv);
                            }
                            for (int k = 0; k < kLinks; ++k) setWord(r.link[k].bhk, wLink[k]);
                            setWord(r.rod, wLink[0] | 0x4000u);
                            GuideOff(r, "your shaft is soft again (the chain): the guide aims only your hard one body");
                            r.rigidOn = false;
                            ++r.rigidSwaps;
                            if (LogOn())
                                logger::info("HSHL RIGID OFF {:08X} '{}': {} - the six-link chain again, seated on the drawn bones with the "
                                             "rod's speed {:.2f} m/s and spin {:.2f} rad/s; the rod parked", r.id, r.name, RigidWhy(r, false), Len3(Vr), Len3(Wr));
                        } else if (r.rigidOn) {

                            ++r.rigidFrames;
                            void* hkR = E::HkOf(r.rod);
                            float Rr[9], Pr[3], Vr[3], Wr[3];
                            if (hkR && E::BodyTransform(hkR, Rr, Pr) && GoodRot(Rr) && Finite(Pr, 3) && E::GetVelocity(hkR, Vr, Wr) && Finite(Vr, 3) && Finite(Wr, 3)) {
                                std::memcpy(rodRw, Rr, sizeof(Rr));
                                std::memcpy(rodPr, Pr, sizeof(rodPr));
                                rodWrite = true;
                                for (int k = 0; k < kLinks; ++k) {
                                    const Xf Wk = WorldXf(r.gen[k + 1].get());
                                    float q[4], p[3];
                                    E::QuatFromRot(Wk.R, q);
                                    ToW(r, Wk.t, p);
                                    if (!GoodRot(Wk.R) || !Finite(p, 3)) continue;
                                    E::SetPose(E::HkOf(r.link[k].bhk), p, q);
                                    E::ZeroVelocity(E::HkOf(r.link[k].bhk));
                                }
                                float relNow[9], sw = 0.f, tw = 0.f;
                                E::MulRotT(A.R, Rr, relNow);
                                SwingTwistY(relAnim[0], relNow, sw, tw);
                                if (std::isfinite(sw)) r.rodOffAimMax = (std::max)(r.rodOffAimMax, sw);
                                if (std::isfinite(tw)) r.rodTwAimMax = (std::max)(r.rodTwAimMax, std::fabs(tw));

                                const float rodCone = r.guideOn ? GuideConeDeg(baseCone) : baseCone;
                                const float rodPlane = r.guideOn ? GuidePlaneRad(baseCone, plane) : plane;
                                if (auto* rd = r.rodRd) {
                                    float coneD = std::clamp((std::max)(rodCone, sw + 0.5f), 0.5f, 175.f);
                                    float twD   = std::clamp((std::max)(twist, std::fabs(tw) + 0.5f), 0.2f, 90.f);
                                    if (holdWin) {
                                        if (r.rodWinPrev >= 0.f) coneD = std::clamp((std::max)(rodCone, (std::min)(r.rodWinPrev, sw + 0.5f)), 0.5f, 175.f);
                                        if (r.rodTwPrev >= 0.f) twD = std::clamp((std::max)(twist, (std::min)(r.rodTwPrev, std::fabs(tw) + 0.5f)), 0.2f, 90.f);
                                    }
                                    if (twHold && !holdWin && r.rodTwPrev >= 0.f)
                                        twD = std::clamp((std::max)(twist, (std::min)(r.rodTwPrev, std::fabs(tw) + 0.5f)), 0.2f, 90.f);
                                    r.rodWinPrev = coneD;
                                    r.rodTwPrev  = twD;
                                    const float* m = relAnim[0];
                                    const float c0[3] = { m[1], m[4], m[7] }, c1[3] = { m[0], m[3], m[6] };
                                    float c2[3];
                                    Cross3(c0, c1, c2);
                                    const auto& lt = r.gen[1]->local.translate;
                                    const float piv[3] = { lt.x * A.s * kS2H, lt.y * A.s * kS2H, lt.z * A.s * kS2H };
                                    if (Finite(c0, 3) && Finite(c2, 3)) {
                                        auto& TB = rd->atoms.transforms.transformB;
                                        TB.rotation.col0 = RE::hkVector4(c0[0], c0[1], c0[2], 0.f);
                                        TB.rotation.col1 = RE::hkVector4(c1[0], c1[1], c1[2], 0.f);
                                        TB.rotation.col2 = RE::hkVector4(c2[0], c2[1], c2[2], 0.f);
                                        if (Finite(piv, 3)) TB.translation = RE::hkVector4(piv[0], piv[1], piv[2], 0.f);
                                        rd->atoms.coneLimit.maxAngle  = coneD * kDeg;
                                        rd->atoms.twistLimit.minAngle = -twD * kDeg;
                                        rd->atoms.twistLimit.maxAngle = twD * kDeg;
                                        rd->atoms.twistLimit.angularLimitsTauFactor = rd->atoms.coneLimit.angularLimitsTauFactor = tau;
                                        if (rd->atoms.planesLimit.enabled) {
                                            const float side    = Dot3(std::array<float, 3>{ relNow[0], relNow[3], relNow[6] }.data(), c0);
                                            const float sideNow = std::fabs(std::asin(std::clamp(side, -1.f, 1.f)));
                                            float       pl      = std::clamp((std::max)(rodPlane, sideNow + 0.5f * kDeg), 0.02f, 1.5f);
                                            if (holdWin && r.rodPlPrev >= 0.f) pl = std::clamp((std::max)(rodPlane, (std::min)(r.rodPlPrev, sideNow + 0.5f * kDeg)), 0.02f, 1.5f);
                                            r.rodPlPrev = pl;
                                            rd->atoms.planesLimit.minAngle = -pl;
                                            rd->atoms.planesLimit.maxAngle = pl;
                                            rd->atoms.planesLimit.angularLimitsTauFactor = tau;
                                        }
                                    }
                                }

                                float aimW[9], e[3], du[3];
                                E::MulRot(A.R, relAnim[0], aimW);
                                ErrOf(aimW, Rr, e);
                                if (r.grabHeld && r.grabRod) SwingKeep(r, aimW, Rr);
                                float e0[3];
                                std::memcpy(e0, e, sizeof(e0));
                                const bool  grabR = r.grabHeld && r.grabRod && GrabErr(r, Pr, e);
                                GuideAim(r, Rr, Pr, aimW, r.grabHeld && r.grabRod, grabR, e0, e, rodCone, rodPlane);
                                SoftPushTick(r, Rr, Pr);
                                const float omR   = grabR ? kTwoPi * GrabHz() : om;
                                const float denR  = grabR ? 1.f + 2.f * GrabZeta() * omR * a_dt + omR * omR * a_dt * a_dt : den;
                                float WTr[3];
                                std::memcpy(WTr, WA, sizeof(WTr));
                                if (grabR) FeedSpin(r, Pr, WA, a_dt, WTr);
                                for (int c = 0; c < 3; ++c) {
                                    const float u = Wr[c] - WTr[c];
                                    du[c] = (u + a_dt * omR * omR * e[c]) / denR - u;
                                }
                                if (yield > 0.f || Log2()) {
                                    bool hit = false;
                                    if (auto* rb = static_cast<RE::hkpRigidBody*>(hkR))
                                        for (const auto& en : rb->collidable.collisionEntries) {
                                            const auto* pc = en.partner;
                                            const auto  pv = reinterpret_cast<std::uintptr_t>(pc);
                                            if (pv < 0x10000u || (pv & 7u) != 0u || pv > 0x00007FFFFFFFFFFFull) continue;
                                            const std::uint32_t f = pc->broadPhaseHandle.collisionFilterInfo.filter, part = (f >> 8) & 0x1Fu;
                                            if ((f & 0x7Fu) == kLayerHiggs && part >= 2u && part <= 6u && !(f & 0x4000u)) {
                                                hit = true;
                                                break;
                                            }
                                        }
                                    if (hit) {
                                        ++r.rodTouchFrames;
                                        if (yield > 0.f && !touchReal) for (int c = 0; c < 3; ++c) du[c] *= 1.f - yield;
                                    }
                                }
                                if (touchReal && (yield > 0.f || Log2()) && RealTouchRod(r, Rr, Pr)) {
                                    ++r.rodRealTouch;
                                    if (yield > 0.f)
                                        for (int c = 0; c < 3; ++c) {
                                            const float u = Wr[c] - WA[c];
                                            du[c] = (u + a_dt * om * om * e[c] * (1.f - yield)) / den - u;
                                        }
                                }
                                if (den >= 1.f && Finite(du, 3)) {
                                    float off[3], xv[3];
                                    E::MulVec(Rr, r.rodCom, off);
                                    Cross3(du, off, xv);
                                    for (int c = 0; c < 3; ++c) { Wr[c] += du[c]; Vr[c] += xv[c]; }
                                }
                                for (int c = 0; c < 3; ++c) Vr[c] -= g[c] * a_dt * (1.f - gEff);

                                float pv[3], pw[3];
                                if (r.rodRd) Col(r.rodRd->atoms.transforms.transformB.translation, pv);
                                else std::memcpy(pv, r.rodPivB, sizeof(pv));
                                E::MulVec(RAb, pv, pw);
                                const float d[3] = { PAb[0] + pw[0] - Pr[0], PAb[1] + pw[1] - Pr[1], PAb[2] + pw[2] - Pr[2] };
                                const float dl = Len3(d);
                                if (std::isfinite(dl) && dl > gapM) {
                                    ++r.rodGaps;
                                    r.rodGapMaxU = (std::max)(r.rodGapMaxU, dl * kH2S);
                                    const float n[3] = { d[0] / dl, d[1] / dl, d[2] / dl };
                                    const float vs = Dot3(Vr, n);
                                    if (vs < 0.f) for (int c = 0; c < 3; ++c) Vr[c] -= vs * n[c];
                                    if (gapVelMode) for (int c = 0; c < 3; ++c) Vr[c] += d[c] * inv;
                                    else {
                                        for (int c = 0; c < 3; ++c) Pr[c] += d[c];
                                        float q[4];
                                        E::QuatFromRot(Rr, q);
                                        E::SetPose(hkR, Pr, q);
                                    }
                                }
                                if (Finite(Vr, 3) && Finite(Wr, 3)) E::SetVelocity(hkR, Vr, Wr);
                                std::memcpy(rodPw, Pr, sizeof(rodPw));

                                float a6[kLinks][3], b6[kLinks][3], r6[kLinks];
                                if (RodGeom(r, a6, b6, r6, RodDrawnShapeOn())) {
                                    float mv = 0.f;
                                    for (int k = 0; k < kLinks; ++k) {
                                        mv = (std::max)({ mv, Dist3(a6[k], r.rodA[k]), Dist3(b6[k], r.rodB[k]), std::fabs(r6[k] - r.rodR[k]) });
                                    }
                                    if (mv * kH2S > 0.01f && E::RewriteCapsules(hkR, kLinks, a6, b6, r6)) {
                                        std::memcpy(r.rodA, a6, sizeof(a6));
                                        std::memcpy(r.rodB, b6, sizeof(b6));
                                        std::memcpy(r.rodR, r6, sizeof(r6));
                                    }
                                }
                            }
                        } else if (r.rod) {
                            float q0[4];
                            E::QuatFromRot(RB[0], q0);
                            E::SetPose(E::HkOf(r.rod), PB[0], q0);
                            E::ZeroVelocity(E::HkOf(r.rod));
                        }
                    }

                    const bool scrFsmp = scrFsmpW;
                    if (r.scrBody && scrFsmp != r.scrParked) {
                        const std::uint32_t w = (r.player ? g_playerWord.load(std::memory_order_relaxed) : NpcWord(r.slot, kBodyScrot)) | (scrFsmp ? 0x4000u : 0u);
                        E::SetFilterWord(E::HkOf(r.scrBody), w);
                        if (!r.pcw) E::RefilterLocked(r.world.get(), r.scrBody);
                        else if (g_rw && g_tid) g_rw->RefilterBody(g_tid, r.id, r.scrBody, PPBRW::kRefilterFull);
                        r.scrParked = scrFsmp;
                    }
                    if (scrFsmp && r.scrBody && r.scr) {
                        const Xf SW = WorldXf(r.scr.get());
                        float q[4], p[3];
                        E::QuatFromRot(SW.R, q);
                        ToW(r, SW.t, p);
                        if (GoodRot(SW.R) && Finite(p, 3)) { E::SetPose(E::HkOf(r.scrBody), p, q); E::ZeroVelocity(E::HkOf(r.scrBody)); }
                    }

                    if (!scrFsmp && r.scrBody && r.scrAnchor && r.scrPar) {
                        void* hk = E::HkOf(r.scrBody);
                        float RS[9], PS[3], VS[3], WS[3], WSA[3]{}, VSA[3]{};
                        const Xf SP = WorldXf(r.scrPar.get());
                        if (hk && E::BodyTransform(hk, RS, PS) && GoodRot(RS) && E::GetVelocity(hk, VS, WS) && Finite(VS, 3) && Finite(WS, 3) && GoodRot(SP.R)) {
                            if (!E::GetVelocity(E::HkOf(r.scrAnchor), VSA, WSA) || !Finite(WSA, 3)) WSA[0] = WSA[1] = WSA[2] = 0.f;
                            float aimW[9], e[3];
                            E::MulRot(SP.R, r.scrAnimR, aimW);
                            ErrOf(aimW, RS, e);
                            const float so = kTwoPi * (std::max)(0.f, Num(t.hsScrotHz, 1.6f));
                            const float sd = 1.f + 2.f * 0.3f * so * a_dt + so * so * a_dt * a_dt;
                            float du[3];
                            for (int c = 0; c < 3; ++c) {
                                const float u = WS[c] - WSA[c];
                                du[c] = (u + a_dt * so * so * e[c]) / sd - u;
                            }
                            if (Finite(du, 3)) {
                                const float sg = Num(t.hsScrotGrav, 0.5f);
                                for (int c = 0; c < 3; ++c) { WS[c] += du[c]; VS[c] -= g[c] * a_dt * (1.f - sg); }
                                E::SetVelocity(hk, VS, WS);
                            }
                        }
                    }
                } while (false);
            }
            if (r.player && !r.pcw) CapsPublish(r, writeBones, rodWrite, rodRw, rodPw, RB, PB);
            if (!writeBones) return;
            TouchKeep(r, rodWrite, rodRw, rodPr, RB, PB, scrOk, scrFsmpW, RSc, PSc);

            if (rodWrite) {

                RE::NiAVObject* firstR = nullptr;
                for (int k = 0; k < kLinks; ++k) {
                    float loc[9];
                    if (k == 0) E::MulRotT(A.R, rodRw, loc);
                    else std::memcpy(loc, r.rigidLoc[k], sizeof(loc));
                    if (!GoodRot(loc)) { ++r.nanSkip; break; }
                    E::NiFromRot(loc, r.gen[k + 1]->local.rotate);
                    E::RotFromNi(r.gen[k + 1]->local.rotate, r.link[k].wroteR);
                    r.link[k].wrote = true;
                    if (!firstR) firstR = r.gen[k + 1].get();
                }
                if (firstR) {
                    RE::NiUpdateData ud{};
                    firstR->UpdateDownwardPass(ud, 0);
                    ++r.writes;
                    if (Log2()) RigidFitMeasure(r, rodPw);
                }
            }
            RE::NiAVObject* first = nullptr;
            for (int k = 0; !rodWrite && k < kLinks; ++k) {
                float rel[9], loc[9];
                if (k == 0) E::MulRotT(A.R, RB[0], loc);
                else {
                    E::MulRotT(RB[k - 1], RB[k], rel);
                    E::MulRotT(lagK[k], rel, loc);
                }
                if (!GoodRot(loc)) { ++r.nanSkip; break; }
                E::NiFromRot(loc, r.gen[k + 1]->local.rotate);
                E::RotFromNi(r.gen[k + 1]->local.rotate, r.link[k].wroteR);
                r.link[k].wrote = true;
                if (!first) first = r.gen[k + 1].get();
            }
            if (first) {
                RE::NiUpdateData ud{};
                first->UpdateDownwardPass(ud, 0);
                ++r.writes;
            }
            if (scrOk && !scrFsmpW && r.scr && r.scrPar) {
                {
                    const float* RS = RSc;
                    const Xf SP = WorldXf(r.scrPar.get());
                    float loc[9];
                    E::MulRotT(SP.R, RS, loc);
                    if (GoodRot(loc)) {
                        E::NiFromRot(loc, r.scr->local.rotate);
                        E::RotFromNi(r.scr->local.rotate, r.scrWroteR);
                        r.scrWrote = true;
                        RE::NiUpdateData ud{};
                        r.scr->UpdateDownwardPass(ud, 0);
                    }
                }
            }
        }

        std::string Six(const float* a_v, int a_prec) {
            std::string s;
            for (int k = 0; k < kLinks; ++k) s += (k ? " / " : "") + fmt::format("{:.{}f}", a_v[k], a_prec);
            return s;
        }

        void AimLine(Rig& r) {
            const int rm = RestModeNow();
            std::string pairs = "pairs: in the S line";
            if (r.player) {
                std::uint32_t pp[4]{};
                for (int i = 0; i < 4; ++i) pp[i] = g_playerPairs[i].exchange(0, std::memory_order_relaxed);
                pairs = fmt::format("your links' new pairs: hands / boxes / weapon {}, your own body {}, actors {}, world {}", pp[0], pp[1], pp[2], pp[3]);
            }
            std::string touch;
            for (int k = 0; k < kLinks; ++k) touch += (k ? " / " : "") + std::to_string(r.touchFrames[k]);

            std::string b92;
            if (SegHzHardK() >= 0.f || SegZetaHardK() >= 0.f || YieldBaseOnly() || ChainLockAim())
                b92 = fmt::format(" | hsSegHzHard {:.1f}, hsSegZetaHard {:.2f}, hsYieldBaseOnly {}, hsChainLockAim {} ({})", SegHzHardK(), SegZetaHardK(), YieldBaseOnly() ? 1 : 0,
                                  ChainLockAim() ? 1 : 0, r.lockOk ? "LOCKED at the hard point" : (r.chainHard ? "hard" : "not hard"));
            logger::info("HSHL AIM {:08X} '{}' ({}): hsRestMode {} ({}), hsHoldWindows {}, hsTouchYield {:.2f}, hsGapMode {} | off its aim max (deg, joint 1..6) {} | "
                         "twist max (deg, joint 1..6) {}, the one body's base {:.1f} (hsTwistHold {}) | "
                         "the AIM itself moved (deg, joint 1..6): max per frame {}, total {} | touched by your hand (frames, link 1..6) {} | gaps closed by velocity {} | {}{}",
                         r.id, r.name, r.pcw ? "his PCW" : "game world", rm, rm == 0 ? "the live animated shape" : (rm == 1 ? "a slow average" : "base averaged, segments fixed"),
                         HoldWindowsOn() ? 1 : 0, TouchYield(), GapByVelocity() ? 1 : 0, Six(r.offAimMax, 1), Six(r.twAimMax, 1), r.rodTwAimMax, TwistHoldOn() ? 1 : 0,
                         Six(r.aimMoveMax, 2), Six(r.aimMoveSum, 1), touch, r.gapVel, pairs, b92);
            for (int k = 0; k < kLinks; ++k) {
                r.offAimMax[k] = r.aimMoveMax[k] = r.aimMoveSum[k] = 0.f;
                r.twAimMax[k] = 0.f;
                r.touchFrames[k] = 0;
            }
            r.rodTwAimMax = 0.f;
            r.gapVel = 0;
        }

        void ProofLine(const Rig& r) {
            if (r.slot < 0) return;
            std::uint32_t dyn[5]{}, kin[5]{};
            bool ok = FsmpLink::Connected();
            for (int i = 0; ok && i < 5; ++i) ok = FsmpLink::ShlongProbeCounts(r.slot * 5 + i, &dyn[i], &kin[i]);
            if (!ok) {
                logger::info("HSHL OWNPROOF {:08X} '{}': FSMP's bodies not counted (FsmpLink {} / no FSMP step since the probes were published)", r.id, r.name,
                             FsmpLink::Connected() ? "connected" : "NOT connected");
                return;
            }
            std::uint32_t nd = 0, nk = 0;
            int empty = 0;
            for (int i = 0; i < 5; ++i) { nd += dyn[i]; nk += kin[i]; empty += (dyn[i] + kin[i]) == 0u ? 1 : 0; }
            const int blind = FsmpBlind();
            logger::info("HSHL OWNPROOF {:08X} '{}': FSMP's bodies at Gen02..06 in its last step (within 1.5 u): DYNAMIC {}/{}/{}/{}/{}, kinematic {}/{}/{}/{}/{} - {}{}",
                         r.id, r.name, dyn[0], dyn[1], dyn[2], dyn[3], dyn[4], kin[0], kin[1], kin[2], kin[3], kin[4],
                         nd ? std::string("FSMP STILL MOVES this shaft (a second writer)")
                            : (nk ? (empty ? fmt::format("FSMP's bodies LEFT the bones ({} of the five hold none)", empty) : std::string("FSMP let go (its bodies follow the bones)"))
                                  : std::string("no FSMP body at the bones")),
                         blind ? fmt::format(" | hsFsmpBlind {} (PPB's none file: no FSMP body expected)", blind)
                               : std::string());
        }

        void AimSrcLine(Rig& r) {
            std::vector<std::pair<int, std::uint32_t>> v;
            for (const auto& [key, n] : r.partners) v.emplace_back(n, key);
            std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            std::string parts;
            for (std::size_t i = 0; i < v.size() && i < 8; ++i) parts += fmt::format("{}{}:{} x{}", i ? ", " : "", v[i].second >> 8, v[i].second & 0x1Fu, v[i].first);
            std::string rt;
            for (int k = 0; k < kLinks; ++k) rt += (k ? " / " : "") + std::to_string(r.realTouch[k]);
            const int lvl = r.player ? NpcFinger::PlayerGenLevel() : NpcFinger::GenLevelOf(r.id);
            logger::info("HSHL AIMSRC {:08X} '{}': Gen01's ANIMATED local moved on {} frames (max {:.2f} deg / frame) | stroke level {} | real touch (frames, link 1..6) {} | "
                         "the one body {} | the links' pair lists (layer:part x frames) {}", r.id, r.name, r.animMove0Frames, r.animMove0Max, lvl, rt, r.rodRealTouch,
                         parts.empty() ? std::string("none") : parts);
            r.animMove0Frames = 0;
            r.animMove0Max    = 0.f;
            r.rodRealTouch    = 0;
            for (int k = 0; k < kLinks; ++k) r.realTouch[k] = 0;
            r.partners.clear();
        }

        void RigidFitLine(Rig& r) {
            if (r.rfFrames == 0) return;
            std::string seg;
            for (int k = 1; k < kLinks; ++k) seg += fmt::format("{}Gen0{} {:.1f} / {:.1f}", k > 1 ? ", " : "", k + 1, r.rfAngNow[k], r.rfAngMax[k]);
            logger::info("HSHL RIGID FIT {:08X} '{}' (10 s, {} hard frame(s)): {} capsules {} | each segment's capsule off the drawn segment (deg, now / max): {} | the capsule "
                         "tip vs the drawn tip: {:.2f} u now, {:.2f} u max | the rod's pivot vs the drawn Gen01 origin: {:.2f} u now, {:.2f} u max | OCum's shots start at "
                         "this capsule tip [hsRodDrawnShape {}]", r.id, r.name, r.rfFrames, r.player ? "your" : "his",
                         RodDrawnShapeOn() ? "built from the shape PPB DRAWS (the segments as they hardened, TNG's live length)"
                                           : "built from the animation's LIVE shape (B102: the mesh keeps the shape it hardened in)",
                         seg, r.rfTipNow, r.rfTipMax, r.rfPivNow, r.rfPivMax, RodDrawnShapeOn() ? 1 : 0);
            for (int k = 0; k < kLinks; ++k) r.rfAngNow[k] = r.rfAngMax[k] = 0.f;
            r.rfTipNow = r.rfTipMax = r.rfPivNow = r.rfPivMax = 0.f;
            r.rfFrames = 0;
        }

        void StatsLine(Rig& r) {
            const std::uint64_t now = NowMs();
            if (!LogOn() || now - r.lastLogMs < 10000) return;
            r.lastLogMs = now;
            const int lvl = r.player ? NpcFinger::PlayerGenLevel() : NpcFinger::GenLevelOf(r.id);
            std::uint32_t pr[4]{};
            if (r.slot >= 0) for (int i = 0; i < 4; ++i) pr[i] = g_pairs[r.slot][i].exchange(0, std::memory_order_relaxed);
            logger::info("HSHL S {:08X} '{}' ({}): s {:.2f} (length {:.2f} u in [{:.2f}, {:.2f}]; genBend level {}) | cone {:.1f}..{:.1f} deg | {} frames, {} writes, "
                         "{} reseats, {} gap closes (max {:.2f} u), {} skipped | new pairs (game world): hands {}, own limbs {}, actors {}, world {}",
                         r.id, r.name, r.pcw ? "his PCW" : "game world", r.sNow, r.lenSum, r.lenLo, r.lenHi, lvl, r.coneMin > 900.f ? 0.f : r.coneMin, r.coneMax,
                         r.frames, r.writes, r.reseats, r.gaps, r.gapMaxU, r.nanSkip, pr[0], pr[1], pr[2], pr[3]);
            r.coneMin = 999.f;
            r.coneMax = 0.f;
            if (Log2()) AimLine(r);
            if (OwnProofOn()) ProofLine(r);
            if (r.rod) {
                logger::info("HSHL RIGID {:08X} '{}' (10 s): {} | {} frames as one body, {} swap(s), the base off its aim max {:.1f} deg, base gaps {} (max {:.2f} u), "
                             "touched by your hand {} frames | hsHardRigid {}, hsRigidAtS {:.2f}, s {:.2f}", r.id, r.name,
                             r.rigidOn ? "ONE body now" : "the chain now (the rod parked)", r.rigidFrames, r.rigidSwaps, r.rodOffAimMax, r.rodGaps, r.rodGapMaxU,
                             r.rodTouchFrames, HardRigidOn() ? 1 : 0, RigidAtS(), r.sNow);
                r.rigidFrames = r.rigidSwaps = r.rodGaps = r.rodTouchFrames = 0;
                r.rodOffAimMax = r.rodGapMaxU = 0.f;
            }
            if (Log2()) AimSrcLine(r);
            if (r.rod && Log2()) RigidFitLine(r);
            if (r.player) GuideStatsLine(r);
            if (r.player) EndStatsLine();
        }

        float         g_lastTestBend = -1.f;
        std::uint64_t g_testBendMs   = 0;
        void TestBend() {
            const float v = Num(T().hsTestBend, -1.f);
            const int   want = v < -0.5f ? -1 : std::clamp(static_cast<int>(v + 0.5f), 0, 9);
            const int   was  = g_lastTestBend < -0.5f ? -1 : static_cast<int>(g_lastTestBend + 0.5f);
            const std::uint64_t now = NowMs();
            if (want < 0) { g_lastTestBend = -1.f; return; }
            if (want == was && now - g_testBendMs < 2000) return;
            const bool changed = want != was;
            g_lastTestBend = static_cast<float>(want);
            g_testBendMs   = now;
            char ev[16];
            if (want == 0) std::snprintf(ev, sizeof ev, "SOSFlaccid");
            else std::snprintf(ev, sizeof ev, "SOSBend%d", want);
            for (auto& r : g_rigs) {
                if (!r.used) continue;
                if (auto* a = RE::TESForm::LookupByID<RE::Actor>(r.id)) {
                    a->NotifyAnimationGraph(RE::BSFixedString(ev));
                    if (LogOn() && changed) logger::info("HSHL TESTBEND {:08X} '{}' -> {}", r.id, r.name, ev);
                }
            }
        }

        struct FutaTest {
            bool                              given{ false };
            RE::FormID                        id{ 0 }, baseId{ 0 };
            std::string                       name;
            bool                              undo{ false };
            bool                              waitSaid{ false }, lostSaid{ false }, tngSaid{ false };
            std::shared_ptr<std::atomic<int>> answer;
        };
        FutaTest      g_futaTest;
        constexpr int kTngNoAnswer = -1000000, kTngNotInt = -1000001;
        class TngAnswer final : public RE::BSScript::IStackCallbackFunctor {
        public:
            explicit TngAnswer(std::shared_ptr<std::atomic<int>> a_a) : _a(std::move(a_a)) {}
            void operator()(RE::BSScript::Variable a_v) override { _a->store(a_v.IsInt() ? a_v.GetSInt() : kTngNotInt, std::memory_order_release); }
            void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}
        private:
            std::shared_ptr<std::atomic<int>> _a;
        };
        const char* TngAnswerText(int a_v) {
            if (a_v >= 0) return "accepted";
            if (a_v == -1) return "refused: TNG does not handle her race (errRace)";
            if (a_v == -3) return "refused: no such add-on for her race group (errAddon)";
            if (a_v == kTngNotInt) return "an answer that is not a number";
            return "refused (TNG's own log says why)";
        }
        bool FutaDispatch(RE::Actor* a, int a_choice) {
            auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
            if (!vm || !a) return false;
            auto ans = std::make_shared<std::atomic<int>>(kTngNoAnswer);
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb(new TngAnswer(ans));
            auto*      args = RE::MakeFunctionArguments(static_cast<RE::Actor*>(a), static_cast<std::int32_t>(a_choice));
            const bool q    = vm->DispatchStaticCall("TNG_PapyrusUtil", "SetActorAddon", args, cb);
            delete args;
            if (q) g_futaTest.answer = std::move(ans);
            return q;
        }

        bool FutaRefresh(RE::Actor* a) {
            if (!a || a->IsOnMount()) return false;
            auto*              vm     = RE::BSScript::Internal::VirtualMachine::GetSingleton();
            auto*              policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
            const RE::VMHandle hd     = policy ? policy->GetHandleForObject(a->GetFormType(), a) : 0;
            if (!policy || hd == policy->EmptyHandle()) return false;
            auto* args = RE::MakeFunctionArguments();
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
            const bool q = vm->DispatchMethodCall(hd, "Actor", "QueueNiNodeUpdate", args, cb);
            delete args;
            return q;
        }
        void TestFuta() {
            FutaTest&   t    = g_futaTest;
            const bool  want = Num(T().hsTestFuta, 0.f) >= 0.5f;
            if (!want && !t.given && !t.answer) {
                t.waitSaid = false;
                return;
            }
            if (t.answer) {
                const int v = t.answer->load(std::memory_order_acquire);
                if (v != kTngNoAnswer) {
                    t.answer.reset();
                    auto*      her = RE::TESForm::LookupByID<RE::Actor>(t.id);
                    const bool ref = v >= 0 && FutaRefresh(her);
                    logger::info("HSHL TESTFUTA {:08X} '{}': TNG answered {} to SetActorAddon(her, {}) - {}{} [hsTestFuta {}]", t.id, t.name,
                                 v == kTngNotInt ? std::string("-") : std::to_string(v), t.undo ? -2 : 0, TngAnswerText(v),
                                 v < 0 ? std::string()
                                 : ref ? std::string(" | her 3D refresh asked (Actor.QueueNiNodeUpdate, as TNG's own menu)")
                                       : std::string(" | her 3D NOT refreshed (on a mount / no VM handle): it shows at her next 3D load"),
                                 want ? 1 : 0);
                }
            }
            if (want && !t.given) {
                const auto  ref  = RE::Console::GetSelectedRef();
                RE::Actor*  a    = ref ? ref->As<RE::Actor>() : nullptr;
                auto*       base = a ? a->GetActorBase() : nullptr;
                const char* why  = nullptr;
                if (!a || a->IsPlayerRef()) why = "no NPC is selected in the console - prid her";
                else if (PpbApi::IsExcludedActor(a)) why = "the selected NPC is a child or a mannequin - never";
                else if (!base || base->GetSex() != RE::SEX::kFemale) why = "the selected NPC is not a woman";
                if (why) {
                    if (!t.waitSaid) logger::info("HSHL TESTFUTA: waiting - {} [hsTestFuta 1]", why);
                    t.waitSaid = true;
                    return;
                }
                if (!ScriptInstalled(RE::BSScript::Internal::VirtualMachine::GetSingleton(), "TNG_PapyrusUtil")) {
                    if (!t.tngSaid)
                        logger::info("HSHL TESTFUTA {:08X} '{}': REFUSED - The New Gentleman's script TNG_PapyrusUtil is not installed (no TNG): no futa can be given "
                                     "[hsTestFuta 1]", a->GetFormID(), a->GetName() ? a->GetName() : "");
                    t.tngSaid = true;
                    return;
                }
                t.id       = a->GetFormID();
                t.baseId   = base->GetFormID();
                t.name     = a->GetName() ? a->GetName() : "";
                t.undo     = false;
                t.lostSaid = false;
                t.given    = true;
                const bool q = FutaDispatch(a, 0);
                logger::info("HSHL TESTFUTA {:08X} '{}': {} TNG_PapyrusUtil.SetActorAddon(her, 0) - TNG's first female add-on of her race group (his: the horse futa); "
                             "TNG's answer and her 3D refresh follow [hsTestFuta 1]", t.id, t.name, q ? "asked" : "could NOT ask (the VM refused the call)");
                return;
            }
            if (!want && t.given) {
                auto* a    = RE::TESForm::LookupByID<RE::Actor>(t.id);
                auto* base = a ? a->GetActorBase() : nullptr;
                if (!a || !base || base->GetFormID() != t.baseId) {
                    if (!t.lostSaid)
                        logger::info("HSHL TESTFUTA {:08X} '{}': her undo WAITS - she is not found (or not the same NPC after a load); TNG keeps her add-on in its ini "
                                     "[NPCGenitalAddon] - by hand: prid her, hsTestFuta 1 then 0, or delete her line there with the game closed [hsTestFuta 0]", t.id, t.name);
                    t.lostSaid = true;
                    return;
                }
                t.undo     = true;
                t.given    = false;
                t.waitSaid = false;
                const bool q = FutaDispatch(a, -2);
                logger::info("HSHL TESTFUTA {:08X} '{}': {} TNG_PapyrusUtil.SetActorAddon(her, -2) = TNG's default (no add-on for a woman) - the test's undo [hsTestFuta 0]",
                             t.id, t.name, q ? "asked" : "could NOT ask (the VM refused the call)");
            }
        }

        std::unordered_set<RE::FormID> g_pcwSkip;
        bool                           g_hostOnLast = false;
        bool WantGameWorld(RE::Actor* a) {
            if (a->IsPlayerRef()) return true;
            const int w = static_cast<int>(Num(T().hsWorld, 2.f) + 0.5f);
            if (w <= 1) return true;
            return !g_hostOnLast || !g_tid || g_pcwSkip.count(a->GetFormID()) != 0;
        }
        bool HasLease(RE::FormID a_id);

        void SweepOwned() {
            for (auto it = g_owned.begin(); it != g_owned.end();) {
                const RE::FormID id = it->first;
                ++it;
                if (!FindRig(id) && !HasLease(id)) {
                    if (ScenePerActorOn())
                        if (auto* a = RE::TESForm::LookupByID<RE::Actor>(id); a && ActorInScene(a)) continue;
                    HandBack(id);
                }
            }
        }

        void FitLandTick() {
            for (auto& r : g_rigs) {
                if (!r.used || r.pcw || r.built || r.fitState != 1) continue;
                if (!FitTake(r)) continue;
                auto*       a    = RE::TESForm::LookupByID<RE::Actor>(r.id);
                auto*       cell = a ? a->GetParentCell() : nullptr;
                Found       f;
                std::string why;
                const bool  scA = a && (ScenePerActorOn() ? ActorInScene(a) : HandBox::IsSceneSuspended());
                const bool  ok = a && !scA && (r.player ? PlayerOn() : (On(T().hsNpc, true) && WantGameWorld(a))) && Eligible(a, f, why) &&
                                f.root == r.root3D && cell && cell->GetbhkWorld() == r.world.get();
                const std::uint32_t pw = r.player && ok ? PlayerLinkWord() : 0u;
                if (!ok || (r.player && !pw)) {
                    Teardown(r, "his sizing landed but he no longer qualifies here - the next scan asks again");
                    continue;
                }
                bool built = false;
                {
                    E::WorldWriteLock lock(r.world.get());
                    built = Build(r, a, f, pw);
                }
                if (!built) {
                    Teardown(r, "the build failed");
                    Wait(a, "the build failed (HSHL NOT built says why)");
                } else {
                    TakeOver(r, a);
                    WaitClear(a->GetFormID());
                }
            }
        }

        void FitWarmTick() {
            if (!g_fitWarm || !(TipFitMode() > 0 && TipAsyncOn())) return;
            auto* pc = RE::PlayerCharacter::GetSingleton();
            if (!pc || !pc->Get3D(false) || !pc->GetParentCell()) return;
            g_fitWarm = false;
            if (!FitWorkerUp()) return;
            const auto t0 = std::chrono::steady_clock::now();
            std::vector<RE::Actor*> who{ pc };
            if (auto* pl = RE::ProcessLists::GetSingleton())
                for (auto& h : pl->highActorHandles) {
                    auto  ap = h.get();
                    auto* a  = ap.get();
                    if (a && !a->IsPlayerRef() && !a->IsDisabled() && a->Get3D(false)) who.push_back(a);
                }
            int men = 0, files = 0;
            std::size_t bytes = 0;
            for (auto* a : who) {
                auto* base = a->GetActorBase();
                if (!base || base->GetSex() == RE::SEX::kFemale || PpbApi::IsExcludedActor(a)) continue;
                ++men;
                FitJob j;
                if (!GenPaths(a, j.p1, j.p0, j.slider, j.wgt)) continue;
                j.flat = TipFlatOn();
                j.key  = FitKey(j.p1, j.flat);
                {
                    std::lock_guard<std::mutex> lk(g_fitMx);
                    auto& e = g_fitMesh[j.key];
                    if (e.state != 0) continue;
                    e.state = 1;
                }
                GameFile::Read(j.p1, j.b1);
                if (!j.b1.empty() && !j.p0.empty()) GameFile::Read(j.p0, j.b0);
                bytes += j.b1.size() + j.b0.size();
                j.bytes      = true;
                j.decodeOnly = true;
                ++files;
                FitPostJob(std::move(j));
            }
            if (LogOn())
                logger::info("HSHL TIPFIT WARM: right after the load, {} genital file(s) of the {} man / men around read ahead on the main thread ({} KB in {:.0f} us) - their "
                             "decode on the fit worker; a first sight is then the fit's maths only [hsTipFitAsync 1]", files, men, (bytes + 512) / 1024, UsSince(t0));
        }
        std::uint64_t g_lastScanMs = 0;
        void ScanGame() {

            if (ScenePerActorOn())
                for (auto& r : g_rigs) {
                    if (!r.used || r.pcw) continue;
                    auto* sa = RE::TESForm::LookupByID<RE::Actor>(r.id);
                    if (sa && SceneGate::ExtraActorStandsDown(sa)) Teardown(r, "a scene runs (PPA's turn)");
                }
            const std::uint64_t now = NowMs();
            if (now - g_lastScanMs < 1000) return;
            g_lastScanMs = now;
            auto* pc = RE::PlayerCharacter::GetSingleton();
            if (!pc) return;
            const float range = PerfCut::FarShaftIn((std::max)(0.f, Num(T().hsRangeU, 7000.f)));
            const bool  perActor = ScenePerActorOn();
            const bool  scene = perActor ? false : HandBox::IsSceneSuspended();
            std::vector<RE::Actor*> cands;
            if (PlayerOn()) cands.push_back(pc);
            if (On(T().hsNpc, true))
                if (auto* pl = RE::ProcessLists::GetSingleton())
                    for (auto& h : pl->highActorHandles) {
                        auto  ap = h.get();
                        auto* a  = ap.get();
                        if (!a || a->IsPlayerRef() || a->IsDisabled() || !a->Get3D(false)) continue;
                        if (a->GetPosition().GetDistance(pc->GetPosition()) > range) continue;
                        if (!WantGameWorld(a)) continue;
                        cands.push_back(a);
                    }

            for (auto& r : g_rigs) {
                if (!r.used || r.pcw) continue;
                auto* a = RE::TESForm::LookupByID<RE::Actor>(r.id);
                Found f;
                std::string why;
                const bool wanted = a && (r.player ? PlayerOn() : (On(T().hsNpc, true) && WantGameWorld(a))) &&
                                    (r.player || a->GetPosition().GetDistance(pc->GetPosition()) <= range * PerfCut::FarShaftOutK());
                const bool scA = scene || (perActor && a && ActorInScene(a));
                const bool ok = wanted && !scA && Eligible(a, f, why) && f.root == r.root3D && a->GetParentCell() &&
                                a->GetParentCell()->GetbhkWorld() == r.world.get();
                if (!ok) {
                    const RE::FormID id = r.id;
                    Teardown(r, scA ? "a scene runs (PPA's turn)" : (!wanted ? "not wanted here (range / keys / his PCW)" : (why.empty() ? "his 3D / world changed" : why.c_str())));
                    if (!scA) HandBack(id);
                }
            }
            if (scene) {
                for (auto* a : cands)
                    if (!FindRig(a->GetFormID())) Wait(a, "an OStim / SexLab scene runs somewhere (hsScenePerActor 0: any scene stands every Havok shlong down)");
                return;
            }
            for (auto* a : cands) {
                if (FindRig(a->GetFormID())) continue;
                if (perActor && ActorInScene(a)) { Wait(a, "he is in an OStim / SexLab scene (PPA's turn)"); continue; }
                Found f;
                std::string why;
                if (!Eligible(a, f, why)) {
                    if (a->IsPlayerRef()) Wait(a, why);
                    continue;
                }
                auto* cell = a->GetParentCell();
                auto* bw   = cell ? cell->GetbhkWorld() : nullptr;
                if (!bw) { Wait(a, "his cell has no physics world"); continue; }
                const std::uint32_t pw = a->IsPlayerRef() ? PlayerLinkWord() : 0u;
                if (a->IsPlayerRef() && !pw) { Wait(a, "your hand word is not known yet (HIGGS's hand bodies not read)"); continue; }
                const int slot = FreeSlot();
                if (slot < 0) return;
                Rig& r   = g_rigs[slot];
                r        = Rig{};
                r.used   = true;
                r.slot   = slot;
                r.id     = a->GetFormID();
                r.name   = a->GetName() ? a->GetName() : "";
                r.player = a->IsPlayerRef();
                r.pcw    = false;
                r.world.reset(bw);

                if (TipFitMode() > 0 && TipAsyncOn() && FitPost(r, a, f, TipFitMode())) continue;
                r.fitState = TipFitMode() > 0 && TipAsyncOn() ? 3 : 0;
                bool built = false;
                {
                    E::WorldWriteLock lock(bw);
                    built = Build(r, a, f, pw);
                }
                if (!built) {
                    Teardown(r, "the build failed");
                    Wait(a, "the build failed (HSHL NOT built says why)");
                } else {
                    TakeOver(r, a);
                    WaitClear(a->GetFormID());
                }
            }
            SweepOwned();
            SavedStillTick();
        }

        std::vector<RE::FormID>        g_leases;
        std::unordered_set<RE::FormID> g_leaseSkip;
        bool HasLease(RE::FormID a_id) { return std::find(g_leases.begin(), g_leases.end(), a_id) != g_leases.end(); }

        std::uint8_t Rule(void*, std::uint32_t a, std::uint32_t b) {
            const bool ma = IsNpcWord(a), mb = IsNpcWord(b);
            if (!ma && !mb) return PPBRW::kPairContinue;
            if (ma && mb) return PPBRW::kPairIgnore;
            const std::uint32_t m = ma ? a : b, o = ma ? b : a;
            if (m & 0x4000u) return PPBRW::kPairIgnore;
            const int slot = static_cast<int>(((m >> 16) - kGroupBase) >> 3);
            const int body = static_cast<int>(((m >> 16) - kGroupBase) & 7u);
            if (body == kBodyAnchor) return PPBRW::kPairIgnore;
            if (o & 0x4000u) return PPBRW::kPairIgnore;
            const bool root = body == 1 || body == kBodyScrot;
            if (o == PPBRW::kFloorWord) return root ? PPBRW::kPairIgnore : PPBRW::kPairCollide;
            const std::uint32_t layer = o & 0x7Fu, part = (o >> 8) & 0x1Fu, grp = o >> 16;
            const std::uint32_t own = g_slotOwner[slot].load(std::memory_order_relaxed);

            if (grp != own && AgeGuard::Refuse(o)) return PPBRW::kPairIgnore;
            if (layer == kLayerHiggs) {

                if (part >= 2u && part <= 6u && ((g_handIgnMask.load(std::memory_order_relaxed) >> static_cast<unsigned>(slot)) & 1u)) return PPBRW::kPairIgnore;

                if ((part >= 2u && part <= 6u) || (part != 0u && (part == g_partWand.load(std::memory_order_relaxed) || part == g_partHead.load(std::memory_order_relaxed))))
                    return PPBRW::kPairCollide;

                if (part == 19u || part == 20u || part == 21u || part == 22u || part == 11u || part == 12u || part == 13u || part == 28u || part == 18u) {
                    if (own == 0u || grp == own) return (!root && (part == 12u || part == 28u)) ? PPBRW::kPairCollide : PPBRW::kPairIgnore;
                    return PPBRW::kPairCollide;
                }
                return PPBRW::kPairIgnore;
            }
            if (layer == 8u || layer == 32u || layer == 33u) {
                if (own == 0u || grp == own) {
                    if (root) return PPBRW::kPairIgnore;
                    return ((g_slotOwn[slot].load(std::memory_order_relaxed) >> part) & 1u) ? PPBRW::kPairCollide : PPBRW::kPairIgnore;
                }
                return PPBRW::kPairCollide;
            }
            if (layer == 4u || layer == 5u || layer == 10u) return PPBRW::kPairCollide;
            if (layer == 1u || layer == 2u || layer == 3u || layer == 9u || layer == 13u || layer == 14u || layer == 19u || layer == 20u ||
                layer == 26u || layer == 28u || layer == 17u)
                return root ? PPBRW::kPairIgnore : PPBRW::kPairCollide;
            return PPBRW::kPairIgnore;
        }

        void TenantFrame(void*, const PPBRW::FrameInfo* f) {
            if (!f || !g_rw || !g_tid) return;
            if (!(f->flags & PPBRW::kFrameHostOn)) return;
            const bool steps = (f->flags & PPBRW::kFrameSteps) != 0;
            const bool perActor = ScenePerActorOn();
            const bool scene = perActor ? false : HandBox::IsSceneSuspended();
            for (std::uint32_t i = 0; i < f->worldCount; ++i) {
                const PPBRW::World& w = *PPBRW::WorldAt(f, i);
                Rig* r = FindRig(w.actorFormId);
                if (r && !r->pcw) continue;
                auto* a = RE::TESForm::LookupByID<RE::Actor>(w.actorFormId);
                if (w.state != PPBRW::kWorldReady) {
                    if (r && r->built) {
                        if (w.generation == r->wgen) Teardown(*r, "his world is not ready any more");
                        else Forget(*r);
                    }
                    continue;
                }
                if (r && r->built && r->wgen != w.generation) { Forget(*r); r = nullptr; }
                Found fd;
                std::string why;

                const bool full = !r || !r->built || ((f->frame + static_cast<std::uint32_t>(r->slot)) % 30u) == 0u;
                const bool scA = scene || (perActor && a && ActorInScene(a));
                bool ok = ModelOn() && a && !scA;
                if (ok && full) ok = Eligible(a, fd, why);
                else if (ok) fd.root = a->Get3D(false);
                if (r && r->built && (!ok || fd.root != r->root3D)) {
                    const RE::FormID id = r->id;
                    Teardown(*r, scA ? "a scene runs (PPA's turn)" : (why.empty() ? "his 3D changed" : why.c_str()));
                    if (!scA) HandBack(id);
                    r = nullptr;
                }
                if (!ok) {
                    if (a && ModelOn()) Wait(a, scA ? "he is in an OStim / SexLab scene (PPA's turn)" : (why.empty() ? "his PCW waits" : why));
                    continue;
                }
                if (!r) {
                    const int slot = FreeSlot();
                    if (slot < 0) continue;
                    r       = &g_rigs[slot];
                    *r      = Rig{};
                    r->used = true;
                    r->slot = slot;
                    r->id   = w.actorFormId;
                    r->name = a->GetName() ? a->GetName() : "";
                    r->pcw  = true;
                }
                if (!r->built) {
                    r->wgen = w.generation;
                    std::memcpy(r->org, w.originM, sizeof(r->org));

                    if (TipFitMode() > 0 && TipAsyncOn() && r->fitState != 2) {
                        if (r->fitState == 0) r->fitState = FitPost(*r, a, fd, TipFitMode()) ? 1 : 3;
                        if (r->fitState == 1 && !FitTake(*r)) continue;
                    }
                    if (!Build(*r, a, fd, 0u)) {
                        Teardown(*r, "the build failed");
                        continue;
                    }
                    TakeOver(*r, a);
                    WaitClear(r->id);
                }
                std::memcpy(r->org, w.originM, sizeof(r->org));
                HiggsHandsOn(*r, a);
                FrameRig(*r, f->dt, steps);
                IgnoreTick(*r);
                if (const std::uint32_t ageGen = AgeGuard::g_gen.load(std::memory_order_acquire); ageGen != r->ageGen && r->built) {
                    r->ageGen = ageGen;
                    void*         b[kLinks + 2];
                    std::uint32_t n = 0;
                    for (int k = 0; k < kLinks; ++k) if (r->link[k].bhk) b[n++] = r->link[k].bhk;
                    if (r->rod) b[n++] = r->rod;
                    if (r->scrBody) b[n++] = r->scrBody;
                    if (n) g_rw->RefilterBodies(g_tid, r->id, b, n, PPBRW::kRefilterFull);
                }
                GrabNodeTick(*r);
                StatsLine(*r);
                g_rw->SetStepWanted(g_tid, r->id, true);
            }
        }
        void TenantNotice(void*, const PPBRW::Notice* n) {
            if (!n) return;
            if (Rig* r = FindRig(n->actorFormId); r && r->pcw) Forget(*r);
            if (n->why == PPBRW::kWhyRefused || n->why == PPBRW::kWhyGameLoad) std::erase(g_leases, static_cast<RE::FormID>(n->actorFormId));
            if (n->why == PPBRW::kWhyRefused) g_pcwSkip.insert(n->actorFormId);
        }

        bool g_probesOut = false;
        void PublishProbes() {
            static_assert(kMaxSlots * 5 == FsmpLink::kMaxShlongProbes, "one probe per Gen02..06 per rig slot");
            static float s_p[FsmpLink::kMaxShlongProbes][3];
            int n = 0;
            if (OwnProofOn() || (FsmpBlind() > 0 && FsmpReswapOn()))
                for (int s = 0; s < kMaxSlots; ++s) {
                    const Rig& r = g_rigs[s];
                    for (int k = 2; k <= kLinks; ++k) {
                        float* p = s_p[s * 5 + (k - 2)];
                        const RE::NiAVObject* g = r.used && r.built ? r.gen[k].get() : nullptr;
                        if (g) {
                            p[0] = g->world.translate.x;
                            p[1] = g->world.translate.y;
                            p[2] = g->world.translate.z;
                            n    = s * 5 + 5;
                        } else
                            p[0] = p[1] = p[2] = 1.0e9f;
                    }
                }
            if (n == 0 && !g_probesOut) return;
            FsmpLink::PublishShlongProbes(s_p, n);
            g_probesOut = n > 0;
        }

        void ReswapCheck(Rig& r) {
            if (FsmpBlind() == 0 || !FsmpReswapOn() || r.slot < 0 || !r.built || !g_swapped.count(r.id)) { r.reswapArmed = false; return; }
            for (const auto& j : g_jobs)
                if (j->kind == 4 && j->actorId == r.id) return;
            if (!FsmpLink::Connected()) return;
            std::uint32_t dyn[5]{}, kin[5]{};
            for (int i = 0; i < 5; ++i)
                if (!FsmpLink::ShlongProbeCounts(r.slot * 5 + i, &dyn[i], &kin[i])) return;
            const std::uint32_t nd = dyn[0] + dyn[1] + dyn[2] + dyn[3] + dyn[4];
            if (nd == 0u) { r.reswapArmed = true; return; }
            if (!r.reswapArmed) return;
            r.reswapArmed = false;
            const std::string why = fmt::format("FSMP MOVES his shaft again: DYNAMIC {}/{}/{}/{}/{} on Gen02..06", dyn[0], dyn[1], dyn[2], dyn[3], dyn[4]);
            if (LogOn())
                logger::info("HSHL FSMP RESWAP {} | {:08X} '{}': '{}' -> '{}' sent again (persisted; once for this event)", why, r.id, r.name, kXmlOrig, kXmlNone);
            SendSwap(r.id, "RESWAP: " + why);
        }

        std::vector<std::string> g_hudOut;
        const char* StateName(int a_s) { return a_s == 0 ? "soft" : a_s == 1 ? "rising" : a_s == 2 ? "hard" : a_s == 3 ? "chain" : "none"; }
        std::string HudName(const std::string& a_name) {
            std::string out;
            int         words = 0;
            for (std::size_t i = 0; i < a_name.size() && words < 4;) {
                while (i < a_name.size() && a_name[i] == ' ') ++i;
                std::size_t j = i;
                while (j < a_name.size() && a_name[j] != ' ') ++j;
                if (j > i) {
                    out += (out.empty() ? "" : " ") + a_name.substr(i, j - i);
                    ++words;
                }
                i = j;
            }
            if (out.size() > 28) out.resize(28);
            return out.empty() ? std::string("Shaft") : out;
        }
        std::string StateHudText(const std::string& a_name, int a_was, int a_now, int a_lvl) {
            std::string s = HudName(a_name) + ": ";
            if (a_now == 2) s += "HARD, one body";
            else if (a_was == 2) s += a_now == 0 ? "back to the chain, soft" : (a_now == 1 ? "back to the chain, rising" : "back to the chain");
            else s += a_now == 0 ? "soft chain" : (a_now == 1 ? "rising" : "the chain");
            if (a_lvl >= 0) s += fmt::format(", level {}", a_lvl);
            return s;
        }
        void StateTick(Rig& r) {
            if (!StateHudOn()) { r.hudState = -1; return; }
            const int lvl = r.player ? NpcFinger::PlayerGenLevel() : NpcFinger::GenLevelOf(r.id);
            const int now = r.rigidOn ? 2 : (lvl < 0 ? 3 : (lvl == 0 ? 0 : 1));
            if (now == r.hudState) return;
            const int was = r.hudState;
            r.hudState = now;
            logger::info("HSHL STATE {:08X} '{}' {} -> {} level={} s={:.2f}", r.id, r.name, StateName(was), StateName(now), lvl, r.sNow);
            g_hudOut.push_back(StateHudText(r.name, was, now, lvl));
        }
        void HudFlush() {
            if (g_hudOut.empty()) return;
            const bool vm = Ini::GetFloat("Diagnostics", "iTestSeqHud", 1.f) > 1.5f;
            for (const auto& t : g_hudOut) {
                if (vm) {
                    if (auto* m = RE::BSScript::Internal::VirtualMachine::GetSingleton()) {
                        auto* args = RE::MakeFunctionArguments(std::string(t));
                        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb;
                        m->DispatchStaticCall("Debug", "Notification", args, cb);
                        delete args;
                    }
                } else
                    RE::SendHUDMessage::ShowHUDMessage(t.c_str());
            }
            g_hudOut.clear();
        }

        bool ShaftEventsOn() { return Num(T().apiShaftEvents, 1.f) >= 0.5f; }
        TouchBook::Shafts g_shafts;
        void ShaftSay(const char* a_text, int a_now, RE::Actor* a_him) {
            const bool ok = a_him ? PpbApi::SendAdult("PPB_ShaftState", a_text, static_cast<float>(a_now), a_him) : PpbApi::SendAdultGone("PPB_ShaftState", a_text, static_cast<float>(a_now));
            if (LogOn()) logger::info("HSHL EVENT PPB_ShaftState '{}' {} [apiShaftEvents 1]", a_text, ok ? "sent" : "NOT sent (the adult gate, or no event source)");
        }

        const char* ShaftGoneWhy(std::uint32_t a_id, RE::Actor*& o_him) {
            auto* a   = RE::TESForm::LookupByID<RE::Actor>(a_id);
            auto* you = RE::PlayerCharacter::GetSingleton();
            o_him     = a && a->Get3D(false) ? a : nullptr;
            if (!o_him) return "gone";
            if (const auto* st = a->AsActorState()) {
                const auto life = st->GetLifeState();
                if (life == RE::ACTOR_LIFE_STATE::kDead || life == RE::ACTOR_LIFE_STATE::kDying) return "gone";
            }
            if (a == you ? SceneGate::PlayerStandsDown() : SceneGate::ActorStandsDown(a)) return "scene";
            const auto* base   = a->GetActorBase();
            const bool  female = base && base->GetSex() == RE::SEX::kFemale;
            if (female && GenitalProbe::ShowingMode() < 1 ? !GenitalProbe::HasVisibleGenGeometry(a) : !GenitalProbe::IsExposed(a)) return "covered";
            const float farU = PerfCut::FarShaftIn((std::max)(0.f, Num(T().hsRangeU, 7000.f)));
            if (you && a != you && a->GetPosition().GetDistance(you->GetPosition()) > farU) return "far";
            return "off";
        }
        void ShaftSweep() {
            auto* const you   = RE::PlayerCharacter::GetSingleton();
            const bool  youOk = you && !PpbApi::IsExcludedActor(you);
            const bool  tell  = ShaftEventsOn();
            if (!tell) g_shafts.rows.clear();
            g_shafts.Begin();
            for (auto& r : g_rigs) {
                if (!r.used || !r.built || r.slot < 0 || r.slot >= kMaxSlots) continue;
                auto* const a     = RE::TESForm::LookupByID<RE::Actor>(r.id);
                const int   level = r.player ? NpcFinger::PlayerGenLevel() : NpcFinger::GenLevelOf(r.id);
                r.tState          = TouchBook::StateStep(r.tState > 0 ? r.tState : g_shafts.StateOf(r.id), r.rigidOn, level, r.sNow);
                const bool ok     = youOk && a && !PpbApi::IsExcludedActor(a);
                g_touchState[r.slot].store(ok ? (static_cast<std::uint64_t>(r.id) << 32) | static_cast<std::uint32_t>(r.tState) : 0u, std::memory_order_relaxed);
                if (!tell) continue;
                if (!ok) { g_shafts.Here(r.id); continue; }
                TouchBook::ShaftEvent e;
                if (g_shafts.See(r.id, r.tState, level, e)) ShaftSay(TouchBook::ShaftText(e.now, e.was, e.level, e.why, e.id).c_str(), e.now, a);
            }
            if (!tell || g_shafts.rows.empty()) return;
            g_shafts.End(NowMs(), 2000.0 / static_cast<double>(ObjectHold::ApiHz()), [](const TouchBook::Shaft& x) {
                if (auto* const k = RE::TESForm::LookupByID<RE::Actor>(x.id); k && PpbApi::IsChildActor(k)) return;
                RE::Actor*        him = nullptr;
                const char* const why = ShaftGoneWhy(x.id, him);
                ShaftSay(TouchBook::ShaftText(TouchBook::kNone, x.state, x.level, why, x.id).c_str(), TouchBook::kNone, him);
            });
        }
    }  // namespace

    void ReadSavedSwaps(const char* a_save, std::uint32_t a_len) {
        g_savedStill.clear();
        const std::string p = a_save ? SwapSave::FileOf(a_len ? std::string_view(a_save, a_len) : std::string_view(a_save)) : std::string();
        if (p.empty()) return;
        std::ifstream f(p, std::ios::in | std::ios::binary);
        if (!f) return;
        const std::string t((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        std::string who;
        for (const auto id : SwapSave::MenOn(t, kXmlGone)) {
            g_savedStill.insert(id);
            who += fmt::format("{}{:08X}", who.empty() ? "" : ", ", id);
        }
        if (!g_savedStill.empty())
            logger::info("HSHL FSMP SWAP: this save still holds PPB's old still file (gone since B127; FSMP reads it as no body) for {} man / men: {} - each goes to PPB's none file with his Havok shaft, "
                         "else back to MaleGenitals.xml, as he loads", g_savedStill.size(), who);
    }
    void OnFrame(float a_dt) {
        AgeTick();
        OCumShield();
        OCumBookCut();
        ShaftSweep();
        if (g_fingAny.load(std::memory_order_relaxed)) FingFrame();
        TestFuta();
        if (!ModelOn() && g_live.load(std::memory_order_relaxed) <= 0 && g_jobs.empty() && g_owned.empty() && g_savedStill.empty()) return;
        ++g_frame;
        SoftPushBegin();
        g_partWand.store(ObjectHold::PlayerWandPart() & 0x1Fu, std::memory_order_relaxed);
        g_partHead.store(ObjectHold::HeadBoxPart() & 0x1Fu, std::memory_order_relaxed);
        g_grabShield.store(Num(T().hsPlayerGrabShield, 1.f) >= 0.5f, std::memory_order_relaxed);
        g_countPlayer.store(Log2(), std::memory_order_relaxed);
        {

            static int s_mine = -1;
            const int  mine   = PlayerOn() ? 1 : 0;
            if (s_mine >= 0 && mine != s_mine) g_lastScanMs = 0;
            s_mine = mine;
        }
        if (!ModelOn()) {
            g_capsAt.store(-1, std::memory_order_relaxed);
            for (auto& r : g_rigs)
                if (r.used && !r.pcw) {
                    const RE::FormID id = r.id;
                    Teardown(r, "hsModel 0");
                    HandBack(id);
                }
            if (g_wristAny) HandFrame();
            HoldFrame();
            ActGuardFrame();
            if (!HandBox::IsSceneSuspended()) SweepOwned();
            PublishProbes();
            SoftPushPublish();
            SavedStillTick();
            PumpJobs();
            return;
        }
        TestBend();

        {
            static int   s_fitSeen   = -1;
            static float s_insetSeen = -1.f;
            static int   s_alongSeen = -1;
            const int    fit         = TipFitMode();
            const float  inset       = TipFitInset();
            const int    along       = TipAlongMode() * 2 + (TipThinOn() ? 1 : 0);
            if (s_fitSeen >= 0 && (fit != s_fitSeen || (fit > 0 && inset != s_insetSeen) || (fit > 0 && s_alongSeen >= 0 && along != s_alongSeen))) {
                for (auto& r : g_rigs)
                    if (r.used && !r.pcw && r.built) Teardown(r, "hsTipFit / hsTipFitInsetU changed - built again at once with the new rows");
                g_lastScanMs = 0;
            }
            s_fitSeen   = fit;
            s_insetSeen = inset;
            s_alongSeen = along;
        }

        if (EndVetoMode() > 0 || WallFirmOn())
            for (auto& r : g_rigs)
                if (r.used && r.player && !r.pcw && r.built && r.rod && r.rodKeys == 0) {
                    Teardown(r, EndVetoMode() > 0 ? "hsCanalEndVeto turned on - built again at once so its contact points name its capsules"
                                                  : "hsWallFirm turned on - built again at once so its contact points name its capsules");
                    g_lastScanMs = 0;
                }
        FitWarmTick();
        FitLandTick();
        ScanGame();
        HoldFrame();
        ActGuardFrame();
        g_capsNow = false;
        for (auto& r : g_rigs) {
            if (!r.used || r.pcw || !r.built || !r.world) continue;
            if (!r.gen[1] || !r.par[1]) continue;
            FrameRig(r, a_dt, true);
            StatsLine(r);
        }
        if (!g_capsNow) g_capsAt.store(-1, std::memory_order_relaxed);
        SoftPushPublish();
        HandFrame();
        OCumTick();
        if (!g_fingAny.load(std::memory_order_relaxed) && FingersMode() == 2) FingFrame();
        PublishProbes();
        PumpJobs();

        for (auto& r : g_rigs)
            if (r.used && r.built) {
                StateTick(r);
                ReswapCheck(r);
            }
        HudFlush();
    }

    int FilterDecision(std::uint32_t a_infoA, std::uint32_t a_infoB) {

        if (AgeGuard::HisNever(a_infoA, a_infoB)) return 2;
        if (!g_everBuilt.load(std::memory_order_relaxed)) return 0;

        const std::uint32_t pw = g_playerWord.load(std::memory_order_relaxed);
        if (pw != 0u && (a_infoA == pw || a_infoB == pw) && a_infoA != a_infoB) {
            const std::uint32_t o = a_infoA == pw ? a_infoB : a_infoA;
            const std::uint32_t layer = o & 0x7Fu, part = (o >> 8) & 0x1Fu, grp = o >> 16;
            const std::uint32_t pg = g_playerGrp.load(std::memory_order_relaxed);
            if ((layer == 40u || layer == 44u) && g_grabShield.load(std::memory_order_relaxed)) return 2;
            if (g_countPlayer.load(std::memory_order_relaxed)) {
                const std::uint32_t cls = (layer == kLayerHiggs && part >= 2u && part <= 6u) ? 0u
                                        : ((layer == 8u || layer == 32u || layer == 33u) && grp != 0u && (grp == pg || grp == (pw >> 16))) ? 1u
                                        : (layer == 8u || layer == 32u || layer == 33u || layer == 30u) ? 2u : 3u;
                g_playerPairs[cls].fetch_add(1, std::memory_order_relaxed);
            }
            if (layer == kLayerHiggs && part >= 2u && part <= 6u) return g_grabIgnore.load(std::memory_order_relaxed) ? 2 : 1;
            if (layer == 30u) return 2;
            if (layer != kLayerHiggs && grp != 0u && (grp == pg || grp == (pw >> 16))) return 2;
            return 0;
        }
        const bool ta = IsNpcWord(a_infoA), tb = IsNpcWord(a_infoB);
        if (!ta && !tb) return 0;
        const std::uint32_t me = ta ? a_infoA : a_infoB, other = ta ? a_infoB : a_infoA;
        if ((me | other) & 0x4000u) return 2;
        const int slot = static_cast<int>(((me >> 16) - kGroupBase) >> 3);
        const int body = static_cast<int>(((me >> 16) - kGroupBase) & 7u);
        if (ta && tb) {
            const int os = static_cast<int>(((other >> 16) - kGroupBase) >> 3);
            if (os == slot) return 2;
            g_pairs[slot][2].fetch_add(1, std::memory_order_relaxed);
            return 1;
        }
        const std::uint32_t layer = other & 0x7Fu;
        if (layer == 40u || layer == 44u) return 2;
        if (other & 0x4000u) return 2;
        if (!g_slotLive[slot].load(std::memory_order_relaxed) || body == kBodyAnchor) return 2;
        const bool root = body == 1 || body == kBodyScrot;

        if ((other >> 16) != g_slotOwner[slot].load(std::memory_order_relaxed) && AgeGuard::Refuse(other)) return 2;
        switch (layer) {
        case 1: case 2: case 3: case 4: case 5: case 9: case 10: case 13: case 14: case 19: case 20: case 26: case 28:
            if (root) return 2;
            g_pairs[slot][3].fetch_add(1, std::memory_order_relaxed);
            return 1;
        case 17:
            if ((other >> 16) != 1u || root) return 2;
            g_pairs[slot][3].fetch_add(1, std::memory_order_relaxed);
            return 1;
        case 8: case 32: case 33: {
            const std::uint32_t own = g_slotOwner[slot].load(std::memory_order_relaxed);
            const std::uint32_t grp = other >> 16;
            if (own == 0u) return 2;
            if (grp == own) {
                if (root) return 2;
                if (!((g_slotOwn[slot].load(std::memory_order_relaxed) >> ((other >> 8) & 0x1Fu)) & 1u)) return 2;
                g_pairs[slot][1].fetch_add(1, std::memory_order_relaxed);
                return 1;
            }
            g_pairs[slot][2].fetch_add(1, std::memory_order_relaxed);
            return 1;
        }
        case 56: {
            const std::uint32_t part = (other >> 8) & 0x1Fu;
            if ((part >= 2u && part <= 6u) ||
                (part != 0u && (part == g_partWand.load(std::memory_order_relaxed) || part == g_partHead.load(std::memory_order_relaxed)))) {
                g_pairs[slot][0].fetch_add(1, std::memory_order_relaxed);
                return 1;
            }
            return 2;
        }
        default:
            return 2;
        }
    }

    void HostTick(PPBRW::IRigWorldInterface1* a_iface, bool a_hostOn, std::uint64_t a_frame) {
        g_hostOnLast = a_hostOn;
        if (!ModelOn() && !g_tid) return;
        g_rw = a_iface;
        if (!g_rw) return;
        if (!g_tid && ModelOn() && !g_regFailed) {
            PPBRW::TenantDesc d{};
            d.size          = sizeof(d);
            d.headerVersion = PPBRW::kVersion;
            d.name          = "PPB Havok shlong";
            d.pairRule      = &Rule;
            d.frame         = &TenantFrame;
            d.notice        = &TenantNotice;
            d.partMask      = 1u << kPart;
            d.groupLo       = kGroupBase;
            d.groupHi       = kGroupHi;
            g_tid = g_rw->RegisterTenant(&d);
            if (!g_tid) {
                g_regFailed = true;
                logger::warn("HSHL: the Havok shlong could not register as a tenant (refusal {}) - every NPC rig lives in his GAME world this session",
                             g_rw->GetLastRefusal(0));
            } else if (LogOn())
                logger::info("HSHL: registered as tenant {} (layer 56 part 7, groups 0x{:04X}-0x{:04X}) - an NPC's Havok shlong lives in his PCW", g_tid, kGroupBase, kGroupHi);
        }
        if (!g_tid) return;
        const bool want = a_hostOn && ModelOn() && On(T().hsNpc, true) && static_cast<int>(Num(T().hsWorld, 2.f) + 0.5f) >= 2;
        if (!want) {
            if (!g_leases.empty()) {
                for (const auto id : g_leases) {
                    g_rw->ReleaseWorld(g_tid, id);
                    if (Rig* r = FindRig(id); r && r->pcw) { RestoreBones(*r); Forget(*r); }
                    HandBack(id);
                }
                g_leases.clear();
            }
            g_leaseSkip.clear();
            return;
        }
        if (a_frame % 30 != 11) return;

        auto* pc = RE::PlayerCharacter::GetSingleton();
        auto* pl = RE::ProcessLists::GetSingleton();
        if (!pc || !pl) return;
        const float range = PerfCut::FarShaftIn((std::max)(0.f, Num(T().hsRangeU, 7000.f)));
        std::unordered_set<RE::FormID> keep;
        const bool perActor = ScenePerActorOn();
        std::unordered_set<RE::FormID> inScene;
        for (auto& h : pl->highActorHandles) {
            auto  ap = h.get();
            auto* a  = ap.get();
            if (!a || a->IsPlayerRef() || a->IsDisabled() || !a->Get3D(false)) continue;
            const float dist = a->GetPosition().GetDistance(pc->GetPosition());
            const RE::FormID id = a->GetFormID();
            if (dist > (HasLease(id) ? range * PerfCut::FarShaftOutK() : range)) continue;
            Found f;
            std::string why;
            if (!Eligible(a, f, why)) continue;
            if (perActor && ActorInScene(a)) {
                inScene.insert(id);
                Wait(a, "he is in an OStim / SexLab scene - no PCW asked for him (PPA's turn)");
                continue;
            }
            if (Rig* r = FindRig(id); r && !r->pcw) continue;
            keep.insert(id);
            if (g_leaseSkip.count(id) || HasLease(id)) continue;
            if (g_rw->RequestWorld(g_tid, id)) g_leases.push_back(id);
            else {
                g_pcwSkip.insert(id);
                Wait(a, "his PCW was refused - his rig goes to the game world");
            }
        }
        for (auto it = g_leases.begin(); it != g_leases.end();) {
            const RE::FormID id = *it;
            PPBRW::World w{};
            w.size = sizeof(w);
            const bool notCovered = g_rw->GetWorld(g_tid, id, &w) && w.state == PPBRW::kWorldNone &&
                                    (w.why == PPBRW::kWhyNotCovered || w.why == PPBRW::kWhyRefused);
            if (keep.count(id) && !notCovered) { ++it; continue; }
            g_rw->ReleaseWorld(g_tid, id);
            if (notCovered) { g_leaseSkip.insert(id); g_pcwSkip.insert(id); }
            if (Rig* r = FindRig(id); r && r->pcw) {
                RestoreBones(*r);
                Forget(*r);
                if (!inScene.count(id)) HandBack(id);
            }
            it = g_leases.erase(it);
        }
        for (auto it = g_leaseSkip.begin(); it != g_leaseSkip.end();) it = keep.count(*it) ? std::next(it) : g_leaseSkip.erase(it);
    }

    void TenantClearOnLoad() {
        for (auto& r : g_rigs) if (r.used && r.pcw) Forget(r);
        g_leases.clear();
        g_leaseSkip.clear();
        g_pcwSkip.clear();
        g_waitSaid.clear();
        g_handIgnMask.store(0, std::memory_order_relaxed);
    }

    void ClearOnLoad() {
        for (auto& r : g_rigs) if (r.used && !r.pcw) Teardown(r, "a game is being loaded");
        g_jobs.clear();
        g_owned.clear();
        g_lastTestBend = -1.f;
        g_lastScanMs   = 0;
        g_futaTest.answer.reset();
        for (auto& g : g_gate) g = GateHand{};
        for (int h = 0; h < 2; ++h) {
            HoldGuardOff(h, "a game is being loaded");
            g_hold[h] = HoldHand{};
            g_btnDown[h].store(false, std::memory_order_relaxed);
        }
        g_hip.wrote = false;
        g_hip.travel = false;
        for (auto& s : g_sh) s = StickHand{};
        g_seatSaid = -1;
        g_shAny.store(false, std::memory_order_relaxed);
        g_shWrote = false;
        for (int h = 0; h < 2; ++h) {
            g_actP[h] = ActPress{};
            g_actNear[h].store(false, std::memory_order_relaxed);
        }
        for (auto& p : g_pg) p = PalmGuardHand{};
        g_guardAny.store(false, std::memory_order_relaxed);
        g_oc.checked = 0;
        g_oc.burst   = false;
        g_oc.drops.clear();
        g_oc.ft      = GrabRule::FireTrack{};
        g_oc.readerSaid = false;
        g_shafts.rows.clear();
        g_oc.book    = TouchBook::Book{};
        g_oc.fireDue = false;
        {
            std::lock_guard<std::mutex> lk(g_ocStopMx);
            g_ocStopQ.clear();
            g_ocStopN.store(0, std::memory_order_relaxed);
        }
        g_ocCaps.clear();
        g_ocHer.clear();
        g_ocLay.clear();
        g_ocLayOpen = 0;
        g_waitSaid.clear();
        EndForget();
        AgeForget();
        g_capsAt.store(-1, std::memory_order_relaxed);
        g_scrFsmp.clear();
        g_swapped.clear();
        g_savedStill.clear();
        g_hudOut.clear();
        g_grabIgnore.store(false, std::memory_order_relaxed);
        g_playerHeld.store(false, std::memory_order_relaxed);
        g_grabCreditMs.store(0, std::memory_order_relaxed);
        g_higgsNearM = -1.f;
        g_reachSaid  = false;
        g_higgsLerpS = -1.f;
        for (auto& w : g_wh) w = WristHand{};
        g_wristAny     = false;
        g_pCaps.frame  = g_pCaps.tickFrame = 0;
        g_fitLanded.clear();
        g_fitWarm = true;
    }

    bool Owns(std::uint32_t a_actorId) {
        if (!a_actorId || g_live.load(std::memory_order_relaxed) <= 0) return false;
        for (int s = 0; s < kMaxSlots; ++s)
            if (g_slotId[s].load(std::memory_order_relaxed) == a_actorId && g_slotLive[s].load(std::memory_order_relaxed)) return true;
        return false;
    }

    void NoteHiggsSeats() { g_seatsOk = true; }

    bool FirstPersonHandU(int a_hand, float o[3]) {
        if (StuckWroteNow(a_hand)) {
            const RE::NiPoint3& t = g_sh[a_hand].cap.translate;
            o[0] = t.x; o[1] = t.y; o[2] = t.z;
            return true;
        }
        RE::NiAVObject* hn = FirstPersonHand(a_hand, nullptr);
        if (!hn) return false;
        o[0] = hn->world.translate.x; o[1] = hn->world.translate.y; o[2] = hn->world.translate.z;
        return true;
    }
    void PreVrikCapture() {
        const bool any = g_shAny.load(std::memory_order_relaxed);
        if (!any && !g_shWrote) return;
        g_shWrote = false;
        for (int h = 0; h < 2; ++h) {
            StickHand& s = g_sh[h];
            s.wroteNow   = false;
            s.capOk      = false;
            if (!any || !s.want) continue;
            if (RE::NiAVObject* hn = FirstPersonHand(h, nullptr)) {
                s.cap   = hn->world;
                s.capOk = std::isfinite(s.cap.translate.x) && std::isfinite(s.cap.translate.y) && std::isfinite(s.cap.translate.z) && std::isfinite(s.cap.scale);
            }
        }
    }
    void PreVrikHandWrite() {
        if (!g_shAny.load(std::memory_order_relaxed) || g_clav <= 0 || !g_clavFn) return;
        auto* pc = RE::PlayerCharacter::GetSingleton();
        auto* vr = pc ? pc->GetVRNodeData() : nullptr;
        if (!vr) return;
        for (int h = 0; h < 2; ++h) {
            StickHand& s = g_sh[h];
            if (!s.want) continue;
            RE::NiAVObject* hand = FirstPersonHand(h, nullptr);
            RE::NiAVObject* clav = h == 1 ? static_cast<RE::NiAVObject*>(vr->NPCLClv.get()) : static_cast<RE::NiAVObject*>(vr->NPCRClv.get());
            float           Cp[3];
            if (!hand || !clav || !s.capOk || !CapPalm(h, Cp)) {
                ++s.refused;
                continue;
            }
            RE::NiTransform want = s.cap;
            want.translate.x += s.S[0] - Cp[0];
            want.translate.y += s.S[1] - Cp[1];
            want.translate.z += s.S[2] - Cp[2];
            if (!std::isfinite(want.translate.x) || !std::isfinite(want.translate.y) || !std::isfinite(want.translate.z)) {
                ++s.refused;
                continue;
            }
            RE::NiTransform add{};
            g_clavFn(clav, hand, &want, &add);
            s.wroteNow = true;
            g_shWrote  = true;
            ++s.writes;
        }
    }

    bool PlayerGrabHeld(float& a_creditMs) {
        const std::uint32_t c = g_grabCreditMs.exchange(0, std::memory_order_relaxed);
        a_creditMs = static_cast<float>(c);
        return g_playerHeld.load(std::memory_order_relaxed) || c > 0u;
    }

    bool PlayerOneBody() {
        for (const auto& r : g_rigs)
            if (r.used && r.built && r.player && r.rigidOn) return true;
        return false;
    }

    void ReadFurnTotals(FurnTotals& a_out) {
        a_out.points = g_slPts.load(std::memory_order_relaxed);
        a_out.found  = g_fsFound.load(std::memory_order_relaxed);
        a_out.back   = g_fsBack.load(std::memory_order_relaxed);
        a_out.toi    = g_fsToi.load(std::memory_order_relaxed);
        a_out.wish   = g_fsWish.load(std::memory_order_relaxed);
        a_out.belt   = g_fsBelt.load(std::memory_order_relaxed);
        a_out.hook   = g_fsHook;
        a_out.frames = g_fsStep.frames;
        a_out.touch  = g_fsStep.touch;
        a_out.deep   = g_fsStep.deep;
        a_out.thru   = g_fsStep.thru;
        a_out.none   = g_fsStep.none;
        a_out.ruleFrames = g_fsStep.ruleFrames;
        a_out.seated = g_fsStep.seated;
        a_out.keyed  = g_fsStep.keyed;
        a_out.rule   = g_fsStep.rule;
        a_out.bodies = g_fsStep.bodies;
        g_fsStep     = FurnStep{};
    }

    bool PlayerHoldsShaft(int a_hand) {
        for (const auto& r : g_rigs)
            if (r.used && r.built && r.player && r.grabHeld && r.grabHand == a_hand) return true;
        return false;
    }

    int PlayerShaftBodies(void* a_out[], int a_max) {
        if (!a_out || a_max <= 0) return 0;
        for (const auto& r : g_rigs) {
            if (!(r.used && r.built && r.player)) continue;
            if (r.rigidOn) {
                if (!r.rod) return 0;
                a_out[0] = r.rod;
                return 1;
            }
            int n = 0;
            for (int k = 0; k < kLinks && n < a_max; ++k)
                if (r.link[k].bhk) a_out[n++] = r.link[k].bhk;
            return n;
        }
        return 0;
    }

    bool PlayerShaftCapsU(ShaftSegs::Caps& o) {
        const int at = g_capsAt.load(std::memory_order_acquire);
        if (at < 0) return false;
        o = g_capsU[at];
        return true;
    }

    static_assert(TouchReaders::kContract == 1);
    bool ReadShaft(std::uint32_t a_actorId, LiveShaft& o) {
        o = LiveShaft{};
        auto* a   = RE::TESForm::LookupByID<RE::Actor>(a_actorId);
        auto* you = RE::PlayerCharacter::GetSingleton();
        if (!a || !you || PpbApi::IsExcludedActor(a) || PpbApi::IsExcludedActor(you)) return false;
        const Rig*  r    = FindRig(a_actorId);
        const void* root = a->Get3D(false);
        if (!r || !r->built || !root || root != r->root3D) return false;
        auto put = [](const RE::NiAVObject* a_n, int a_c, const float (*a_A)[3], const float (*a_B)[3], const float* a_R, float (*o_a)[3], float (*o_b)[3], float* o_r) {
            const RE::NiTransform& W = a_n->world;
            if (!a_n->parent || !std::isfinite(W.scale) || !(W.scale > 0.01f)) return false;
            const float t[3] = { W.translate.x, W.translate.y, W.translate.z };
            for (int k = 0; k < a_c; ++k) {
                o_r[k]    = a_R[k] * W.scale;
                float sum = o_r[k];
                for (int c = 0; c < 3; ++c) {
                    const auto& e = W.rotate.entry[c];
                    o_a[k][c] = t[c] + (e[0] * a_A[k][0] + e[1] * a_A[k][1] + e[2] * a_A[k][2]) * W.scale;
                    o_b[k][c] = t[c] + (e[0] * a_B[k][0] + e[1] * a_B[k][1] + e[2] * a_B[k][2]) * W.scale;
                    sum += o_a[k][c] + o_b[k][c];
                }
                if (!std::isfinite(sum) || !(o_r[k] > 0.f)) return false;
            }
            return true;
        };
        LiveShaft s;
        s.player = r->player;
        s.futa   = r->futa;
        s.level  = r->player ? NpcFinger::PlayerGenLevel() : NpcFinger::GenLevelOf(r->id);
        s.state  = static_cast<std::uint8_t>(r->tState > 0 ? r->tState : TouchBook::StateStep(0, r->rigidOn, s.level, r->sNow));
        s.heldBy = r->grabHeld ? r->grabHand : -1;
        s.erect  = r->sNow;
        if (!std::isfinite(s.erect)) return false;
        if (r->player) {
            ShaftSegs::Caps c;
            if (PlayerShaftCapsU(c) && c.n == kLinks) {
                if (!ShaftSegs::Good(c)) return false;
                for (int k = 0; k < kLinks; ++k) {
                    for (int j = 0; j < 3; ++j) { s.a[k][j] = c.a[k][j]; s.b[k][j] = c.b[k][j]; }
                    s.r[k] = c.r[k];
                }
                s.n = kLinks;
            }
        } else if (r->tsOk && r->par[1]) {
            if (!put(r->par[1].get(), kLinks, r->tsA, r->tsB, r->tsR, s.a, s.b, s.r)) return false;
            s.n = kLinks;
        }
        if (r->tsSOk && r->scrPar && r->tsScrN > 0 && put(r->scrPar.get(), r->tsScrN, r->tsSA, r->tsSB, r->tsSR, s.sa, s.sb, s.sr)) s.nScr = r->tsScrN;
        o = s;
        return true;
    }
    std::uint8_t ShaftStateAny(std::uint32_t a_actorId) {
        if (a_actorId == 0u) return 0;
        for (const auto& s : g_touchState) {
            const std::uint64_t v = s.load(std::memory_order_relaxed);
            if (static_cast<std::uint32_t>(v >> 32) == a_actorId) return static_cast<std::uint8_t>(v & 0xFFu);
        }
        return 0;
    }
    bool PlayerFireLive() { return g_oc.burst; }

    void OCumStopTick(RE::Actor*) {
        if (g_ocStopN.load(std::memory_order_relaxed) <= 0) return;
        std::vector<std::uint32_t> ids;
        {
            std::lock_guard<std::mutex> lk(g_ocStopMx);
            ids.swap(g_ocStopQ);
            g_ocStopN.store(0, std::memory_order_relaxed);
        }
        if (ids.empty()) return;
        auto* task = SKSE::GetTaskInterface();
        if (!task) return;
        std::array<std::uint32_t, 4> pj{};
        for (int k = 0; k < 4; ++k) pj[k] = g_ocProjIds[k].load(std::memory_order_relaxed);
        task->AddTask([ids, pj]() {
            int killed = 0, gone = 0;

            static std::array<std::uint32_t, 16> s_did{};
            static std::size_t                   s_at = 0;
            for (const std::uint32_t raw : ids) {
                if (raw == 0u || std::find(s_did.begin(), s_did.end(), raw) != s_did.end()) continue;
                RE::BSPointerHandle<RE::Projectile> h;
                std::memcpy(static_cast<void*>(&h), &raw, sizeof raw);
                const RE::BSPointerHandle<RE::Projectile>& ch = h;
                RE::NiPointer<RE::Projectile>              p  = ch.get();
                auto*                                      base = p ? p->GetProjectileBase() : nullptr;
                const std::uint32_t                        f    = base ? base->GetFormID() : 0u;
                if (!p || f == 0u || (f != pj[0] && f != pj[1] && f != pj[2] && f != pj[3])) { ++gone; continue; }
                p->Kill();
                s_did[s_at++ % s_did.size()] = raw;
                ++killed;
            }
            g_ocStopKilled.fetch_add(killed, std::memory_order_relaxed);
            g_ocStopGone.fetch_add(gone, std::memory_order_relaxed);
            if (Num(T().hsLog, 0.f) >= 0.5f && (killed || gone))
                logger::info("HSHL FIRE STOP: {} drop(s) ended by the engine's Projectile::Kill, {} already gone (the movement seat's task; so far {} / {}) [hsOCumStop / the age guard]", killed, gone,
                             g_ocStopKilled.load(std::memory_order_relaxed), g_ocStopGone.load(std::memory_order_relaxed));
        });
    }

    bool OCumReads() { return g_oc.burst || !g_oc.drops.empty() || g_oc.book.open; }

    int FluidNo(const float a_from[3], float& a_nearU) {
        a_nearU = 0.f;
        if (g_age.empty()) return 1;
        const float own = OCumRangeU();
        return FluidNoIn(a_from, own > 0.f ? own : 2000.f, a_nearU);
    }
    bool OCumHere() {
        static int s_here = -1;
        if (s_here < 0)
            if (auto* dh = RE::TESDataHandler::GetSingleton()) s_here = dh->LookupForm<RE::BGSProjectile>(0x802, "OCum.esp") ? 1 : 0;
        return s_here == 1;
    }
    bool IsOCumDrop(std::uint32_t a_projFormId) {
        static std::uint32_t s_id[4]{};
        static bool          s_done = false;
        if (!a_projFormId) return false;
        if (!s_done) {
            if (auto* dh = RE::TESDataHandler::GetSingleton())
                for (int k = 0; k < 4; ++k) {
                    auto* pj = dh->LookupForm<RE::BGSProjectile>(0x802 + k, "OCum.esp");
                    s_id[k]  = pj ? pj->GetFormID() : 0u;
                }
            for (int k = 0; k < 4; ++k) g_ocProjIds[k].store(s_id[k], std::memory_order_relaxed);
            s_done = true;
        }
        for (const std::uint32_t id : s_id)
            if (id != 0u && id == a_projFormId) return true;
        return false;
    }
    float OCumHairK() { return (std::max)(0.f, Num(T().hsOCumHair, 0.3f)); }
}

#include "../PpbCheckParts.h"
namespace PpbShlong {
    void CheckOf(RE::Actor* a, PpbCheckRule::Say& o) {
        namespace C = PpbCheckRule;
        o         = C::Say{};
        auto* npc = a ? a->GetActorBase() : nullptr;
        if (!npc || PpbApi::IsExcludedActor(a) || GrabDiag::IsWerewolfActor(a)) return;
        if (Owns(a->GetFormID())) { o.why = C::Why::kHavok; return; }
        Found f;
        if (!Eligible(a, f, o.raw)) {
            o.why = C::FromText(o.raw, C::Why::kMesh);
            if ((o.why == C::Why::kNone || o.why == C::Why::kDead) && npc->IsFemale()) o.why = C::Why::kNotHers;
            return;
        }
        o.raw.clear();
        if (!ModelOn() || !On(T().hsNpc, true)) { o.why = C::Why::kOff; return; }
        if (ScenePerActorOn() ? ActorInScene(a) : HandBox::IsSceneSuspended()) { o.why = C::Why::kScene; return; }
        if (auto* pc = RE::PlayerCharacter::GetSingleton()) o.atU = a->GetPosition().GetDistance(pc->GetPosition());
        o.toU = PerfCut::FarShaftIn((std::max)(0.f, Num(T().hsRangeU, 7000.f)));
        if (o.atU > o.toU) { o.why = C::Why::kFar; return; }
        if (const auto it = g_waitSaid.find(a->GetFormID()); it != g_waitSaid.end()) o.raw = it->second;
        o.why = FreeSlot() < 0 ? C::Why::kFull : C::Why::kWaiting;
    }
}
