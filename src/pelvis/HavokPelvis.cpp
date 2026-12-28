// HavokPelvis.cpp - the Havok openings
#include "HavokPelvis.h"
#include "../SceneGate.h"
#include "PelvisRule.h"
#include "HoleRule.h"
#include "GenRestRule.h"
#include "MenRule.h"
#include "../breast/SkinMesh.h"
#include "../breast/BreastCommon.h"
#include "../breast/Engine.h"
#include "../breast/Softbody.h"
#include "../breast/PrivateWorld.h"
#include "../Tuning.h"
#include "../CapFix.h"
#include "../shlong/AgeGuard.h"
#include "../PpbApi.h"
#include "../Interop.h"
#include "../RigWorld.h"
#include "../CapsuleDescriptor.h"
#include "../DressGate.h"
#include "../TouchReaders.h"
#include "../HandBox.h"
#include "../MouthGateRule.h"
#include "../FrameLanes.h"
#include "../shlong/HavokShlong.h"
#include "../lips/HavokLips.h"
#include "../breast/OwnSkin.h"
#include "../Ini.h"
#include "OpeningsSwitch.h"
#include "../PerfCut.h"

#include "RE/H/hkpContactListener.h"
#include "RE/H/hkpContactPointEvent.h"
#include "RE/H/hkpConvexVerticesShape.h"

namespace PpbPelvis {
    namespace {
        namespace E  = PpbBreast::Engine;
        namespace SB = PpbBreast::Softbody;
        namespace PW = PpbBreast::PrivateWorld;
        namespace CD = CapsuleDescriptor;
        namespace R  = Rule;
        namespace LR = PpbLips::Rule;
        constexpr float kU2M  = E::kSkyrimToHavok;
        constexpr int   kN    = R::kBodies;
        constexpr float kNearU = 400.f;
        constexpr const char* kPelvisNode = "NPC Pelvis [Pelv]";

        template <class Kids>
        std::uint32_t KidsEnd(const Kids& a_ch) { return a_ch.free_idx(); }
        static_assert(R::kPcwOneMark == SB::kPcwOneMark, "PelvisRule's mark must be Softbody's");

        std::atomic<bool>          g_any{ false };
        std::atomic<bool>          g_live[R::kSlots]{};
        std::atomic<bool>          g_host[R::kSlots]{};
        std::atomic<std::uint32_t> g_owner[R::kSlots]{};
        std::atomic<std::uint32_t> g_hands[R::kSlots]{};
        std::atomic<std::uint32_t> g_dark[R::kSlots]{};
        std::atomic<bool>          g_shaftLive[R::kSlots]{};
        std::atomic<bool>          g_herHands{ false };
        std::atomic<std::uint32_t> g_partWand{ 9 }, g_partHead{ 10 };
        std::atomic<std::uint32_t> g_held[2]{};
        std::atomic<std::uint32_t> g_refused{ 0 };
        std::atomic<std::uint8_t>  g_capCode{ 0 };
        std::atomic<std::uint32_t> g_touch[R::kSlots][kN]{};
        std::atomic<std::uint32_t> g_pen[R::kSlots][kN]{};
        std::atomic<std::uint32_t> g_other[R::kSlots][kN]{};
        std::atomic<std::uint32_t> g_kindPts[R::kSlots][R::kGroups][R::kPartners]{};
        std::atomic<std::uint64_t> g_points{ 0 }, g_capped{ 0 }, g_released{ 0 };

        struct PelvListener final : RE::hkpContactListener {
            std::uint32_t slot{ 0xFFFFFFFFu }, body{ 0xFFFFFFFFu }, grp{ 0 };
            void ContactPointCallback(const RE::hkpContactPointEvent& e) override;
        };
#pragma code_seg(push, ".hpelv")
        __declspec(noinline) void PelvListener::ContactPointCallback(const RE::hkpContactPointEvent& e) {
            const std::uint32_t s = slot, k = body;
            if (s >= static_cast<std::uint32_t>(R::kSlots) || k >= static_cast<std::uint32_t>(kN)) return;
            if (!g_live[s].load(std::memory_order_relaxed)) return;
            std::uint32_t mine = 0;
            if (e.source == RE::hkpCollisionEvent::CallbackSource::kSourceA) mine = 0;
            else if (e.source == RE::hkpCollisionEvent::CallbackSource::kSourceB) mine = 1;
            else return;
            const RE::hkpRigidBody* const other = e.bodies[1u - mine];
            std::uint32_t distBits = 0, impBits = 0;
            if (e.contactPoint) std::memcpy(&distBits, reinterpret_cast<const std::uint8_t*>(&e.contactPoint->separatingNormal) + 12, sizeof distBits);
            RE::hkpContactPointProperties* const props = e.contactPointProperties;
            if (props) std::memcpy(&impBits, &props->impulse, sizeof impBits);
            g_points.fetch_add(1, std::memory_order_relaxed);
            g_touch[s][k].fetch_or(LR::TouchBits(distBits, impBits), std::memory_order_relaxed);
            const std::uint32_t ov = LR::OverlapBits(distBits);
            if (ov) {
                std::uint32_t cur = g_pen[s][k].load(std::memory_order_relaxed);
                while (ov > cur && !g_pen[s][k].compare_exchange_weak(cur, ov, std::memory_order_relaxed)) {}
            }
            if (other) {
                const std::uint32_t ow = other->collidable.broadPhaseHandle.collisionFilterInfo.filter;
                g_other[s][k].store(ow, std::memory_order_relaxed);
                const int pk = R::PartnerOf(ow, g_owner[s].load(std::memory_order_relaxed), g_partWand.load(std::memory_order_relaxed), g_partHead.load(std::memory_order_relaxed));
                const std::uint32_t gi = grp < static_cast<std::uint32_t>(R::kGroups) ? grp : 0u;
                g_kindPts[s][gi][static_cast<std::uint32_t>(pk) < static_cast<std::uint32_t>(R::kPartners) ? pk : R::kPOther].fetch_add(1, std::memory_order_relaxed);
            }
            if (!props) return;
            const bool mf = e.type == RE::hkpContactPointEvent::Type::kManifold || e.type == RE::hkpContactPointEvent::Type::kExpandManifold;
            const int  w  = LR::CapWrite(mf, props->maxImpulse.value, g_capCode.load(std::memory_order_relaxed));
            if (w < 0) return;
            if (w) {
                props->flags.reset(RE::hkContactPointMaterial::Flag::kUsesSolverPath2);
                props->maxImpulse.value = static_cast<std::uint8_t>(w);
                g_capped.fetch_add(1, std::memory_order_relaxed);
            } else {
                props->maxImpulse.value = 0;
                g_released.fetch_add(1, std::memory_order_relaxed);
            }
        }
#pragma code_seg(pop)
        PelvListener g_lis[R::kSlots][kN];
        bool         g_lisInit = false;
        void ListenersInit() {
            if (g_lisInit) return;
            for (int s = 0; s < R::kSlots; ++s)
                for (int k = 0; k < kN; ++k) {
                    g_lis[s][k].slot = static_cast<std::uint32_t>(s);
                    g_lis[s][k].body = static_cast<std::uint32_t>(k);
                    g_lis[s][k].grp  = static_cast<std::uint32_t>(R::kGroupOf[k]);
                }
            g_lisInit = true;
        }

        using EntityAddListenerFn = void* (*)(RE::hkpEntity*, RE::hkpContactListener*);
        bool AddListener(void* a_hk, PelvListener* a_l, std::string& a_why) {
            auto* const rb   = static_cast<RE::hkpRigidBody*>(a_hk);
            auto* const base = reinterpret_cast<std::uint8_t*>(rb) + 0x290;
            auto        data = [&]() { return *reinterpret_cast<RE::hkpContactListener* const*>(base); };
            auto        size = [&]() { return static_cast<int>(*reinterpret_cast<const std::uint16_t*>(base + 8)); };
            const int   n0   = size();
            if (n0 < 0 || n0 > 64 || (n0 > 0 && !E::IsLikelyPointer(data()))) { a_why = fmt::format("its contact listener array reads {} entries (not plausible: 0 - 64)", n0); return false; }
            for (int i = 0; i < n0; ++i)
                if (reinterpret_cast<RE::hkpContactListener* const*>(data())[i] == a_l) { a_why = "our listener stood in it already"; return false; }
            if (!PW::ThreadHasHavokHeap()) { a_why = "this thread has no Havok heap - nothing was called"; return false; }
            static REL::Relocation<EntityAddListenerFn> add{ REL::Offset(0xAA6FE0) };
            add(rb, a_l);
            const int n1    = size();
            int       found = 0;
            if (n1 > 0 && n1 <= 64 && E::IsLikelyPointer(data()))
                for (int i = 0; i < n1; ++i) found += reinterpret_cast<RE::hkpContactListener* const*>(data())[i] == a_l ? 1 : 0;
            if (found != 1) { a_why = fmt::format("the add did not list it once (its listeners {} -> {}, ours {} time(s))", n0, n1, found); return false; }
            return true;
        }

        const ObjectHold::GrabTune& T() { return ObjectHold::g_tune; }
        bool  On() { return PpbPelvis::Switch::Runs(R::KeyOn(T().pelvHavok, 1.f), Ini::FeatureHavokOpenings(), R::KeyOn(T().pelvHavokMen, 1.f)); }
        std::uint32_t SetMask() { return R::BodyMask(T().pelvHavokSet); }
        R::WinKeys WinKeysNow() {
            R::WinKeys w;
            w.lipOut  = R::KeyPos(T().pelvHavokLipOutU, 3.2f);
            w.entOut  = R::KeyPos(T().pelvHavokEntOutU, 3.8f);
            w.rimOut  = R::KeyPos(T().pelvHavokRimOutU, 2.4f);
            w.aentOut = R::KeyPos(T().pelvHavokAentOutU, 3.0f);
            w.clitU   = R::KeyPos(T().pelvHavokClitU, 0.8f);
            w.inU     = R::KeyPos(T().pelvHavokInU, 0.4f);
            w.sideU   = R::KeyPos(T().pelvHavokSideU, 0.8f);
            w.alongU  = R::KeyPos(T().pelvHavokAlongU, 0.8f);
            return w;
        }
        bool  SameWin(const R::WinKeys& a, const R::WinKeys& b) {
            return a.lipOut == b.lipOut && a.entOut == b.entOut && a.rimOut == b.rimOut && a.aentOut == b.aentOut && a.clitU == b.clitU && a.inU == b.inU &&
                   a.sideU == b.sideU && a.alongU == b.alongU;
        }
        float TieK() { const float v = T().pelvHavokTie; return R::TieStrength(std::isfinite(v) ? v : 0.01f); }
        float Mass() { return R::KeyPos(T().pelvHavokMass, 1.f); }
        int   Quality() { const float v = T().pelvHavokQuality; const int q = std::isfinite(v) ? static_cast<int>(v + 0.5f) : 2; return (q == 2 || q == 3 || q == 4) ? q : 2; }
        float Hz() { return R::KeyPos(T().pelvHavokHz, 2.3f); }
        float ClitHz() { return R::KeyPos(T().pelvHavokClitHz, 4.f); }
        float ClitZeta() { return R::KeyPos(T().pelvHavokClitZeta, 0.3f); }
        float CapNs() { const float v = T().pelvHavokCap; const float c = std::isfinite(v) ? v : 0.5f; return c > 0.f ? c : 0.f; }
        bool  ShaftOn() { return R::KeyOn(T().pelvHavokShaft, 1.f); }
        bool  SilenceOn() { return R::KeyOn(T().pelvHavokSilence, 1.f); }
        bool  HerHandsOn() { return R::KeyOn(T().pelvHavokHerHands, 0.f); }
        int   GtRing() { const float v = T().pelvHavokGtRing; const int g = std::isfinite(v) ? static_cast<int>(v + 0.5f) : 2; return (g >= 1 && g <= 3) ? g : 0; }
        bool  KeepTenants() { return R::KeyOn(T().pcwKeepTenants, 1.f); }
        bool  BindBySkin() { return R::KeyOn(T().pelvHavokBindBySkin, 1.f); }
        bool  HoldOn() { return R::KeyOn(T().pelvHavokHoldAtStop, 1.f); }
        bool  NoMeshOn() { return R::KeyOn(T().pelvHavokNoOpeningMesh, 1.f); }
        int   HoldScope() { return R::HoldScopeOf(T().pelvHavokHoldScope); }

        bool  InnerOn() { return R::KeyOn(T().pelvHavokInner, 1.f); }
        bool  InnerFitOn() { return R::KeyOn(T().pelvHavokInnerFit, 1.f); }
        bool  HoleFirstOn() { return R::KeyOn(T().pelvHavokHoleFirst, 1.f); }
        bool  GenitalOn() { return R::KeyOn(T().pelvHavokGenitalFollow, 1.f); }
        bool  FrontOn() { return R::KeyOn(T().pelvHavokFrontAlongSkin, 1.f); }

        bool  NodesBackOn() { return R::KeyOn(T().pelvHavokNodesBack, 1.f); }
        bool  FrontPushOn() { return R::KeyOn(T().pelvHavokFrontPush, 1.f); }

        bool  OwnSideOn() { return R::KeyOn(T().pelvHavokOwnSide, 1.f); }
        bool  HoldFitOn() { return R::KeyOn(T().pelvHavokHoldFit, 1.f); }

        bool  SideHeldOn() { return R::KeyOn(T().pelvHavokSideHeld, 1.f); }
        bool  SideRoomOn() { return R::KeyOn(T().pelvHavokSideRoom, 1.f); }
        const char* ScopeWhile(int a_s) {
            return a_s <= 0 ? "while your partner is in that opening" : (a_s == 1 ? "while your partner touches THAT SIDE of the opening (her left / right / front / back)" : "while your partner touches THAT BODY");
        }

        constexpr const char* kCbpcNames[5] = { "NPC L Pussy02", "NPC R Pussy02", "VaginaB1", "Clitoral1", "NPC Pelvis [Pelv]" };
        constexpr const char* kFsmpNames[4] = { "NPC L Pussy02", "NPC R Pussy02", "VaginaB1", "Clitoral1" };
        struct Job {
            RE::FormID                 actorId{ 0 };
            int                        kind{ 0 };
            std::string                node;
            std::uint64_t              sentFrame{ 0 };
            std::atomic<int>           state{ 0 };
            std::atomic<std::uint32_t> boolN{ 0xFFFFFFFFu }, boolTrue{ 0 };
        };
        std::vector<std::shared_ptr<Job>> g_jobs;
        std::uint64_t g_frame = 0, g_nextScan = 0;
        class JobCallback final : public RE::BSScript::IStackCallbackFunctor {
        public:
            explicit JobCallback(std::shared_ptr<Job> a_j) : _j(std::move(a_j)) {}
            void operator()(RE::BSScript::Variable a_v) override {
                if (_j->kind >= 2) {
                    std::uint32_t n = 0xFFFFFFFFu, tr = 0;
                    if (a_v.IsArray())
                        if (const auto arr = a_v.GetArray()) {
                            n = static_cast<std::uint32_t>(arr->size());
                            for (std::uint32_t i = 0; i < n; ++i)
                                if ((*arr)[i].IsBool() && (*arr)[i].GetBool()) ++tr;
                        }
                    _j->boolN.store(n, std::memory_order_relaxed);
                    _j->boolTrue.store(tr, std::memory_order_relaxed);
                }
                _j->state.store(2, std::memory_order_release);
            }
            void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}
        private:
            std::shared_ptr<Job> _j;
        };
        bool ScriptInstalled(RE::BSScript::Internal::VirtualMachine* a_vm, const char* a_name) {
            if (!a_vm) return false;
            RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> ti;
            return a_vm->GetScriptObjectType1(RE::BSFixedString(a_name), ti) && ti;
        }
        void QueueJob(RE::FormID a_id, int a_kind, const char* a_node) {
            auto j     = std::make_shared<Job>();
            j->actorId = a_id;
            j->kind    = a_kind;
            j->node    = a_node ? a_node : "";
            g_jobs.push_back(std::move(j));
        }
        bool JobPending(RE::FormID a_id, int a_kind, const char* a_node) {
            for (const auto& j : g_jobs)
                if (j->actorId == a_id && j->kind == a_kind && j->node == (a_node ? a_node : "") && j->state.load(std::memory_order_acquire) != 2) return true;
            return false;
        }
        const char* JobName(int k) {
            return k == 0 ? "CBPCPluginScript.StopPhysics" : k == 1 ? "CBPCPluginScript.StartPhysics" : k == 2 ? "DynamicHDT.TogglePhysics(off)" : "DynamicHDT.TogglePhysics(on)";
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
                    const char* script = j.kind <= 1 ? "CBPCPluginScript" : "DynamicHDT";
                    if (!actor || !vm || !ScriptInstalled(vm, script)) done = true;
                    else {
                        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> cb(new JobCallback(*it));
                        j.state.store(1, std::memory_order_release);
                        j.sentFrame = g_frame;
                        bool sent   = false;
                        if (j.kind <= 1) {
                            auto* args = RE::MakeFunctionArguments(static_cast<RE::Actor*>(actor), RE::BSFixedString(j.node.c_str()));
                            sent       = vm->DispatchStaticCall("CBPCPluginScript", j.kind == 0 ? "StopPhysics" : "StartPhysics", args, cb);
                        } else {
                            std::vector<RE::BSFixedString> bones;
                            for (const char* n : kFsmpNames) bones.emplace_back(n);
                            auto* args = RE::MakeFunctionArguments(static_cast<RE::Actor*>(actor), std::move(bones), j.kind == 3);
                            sent       = vm->DispatchStaticCall("DynamicHDT", "TogglePhysics", args, cb);
                        }
                        if (!sent) done = true;
                    }
                } else if (st == 2) {
                    if (j.kind >= 2) {
                        const std::uint32_t n = j.boolN.load(std::memory_order_relaxed);
                        logger::info("HPELV SILENCE {:08X}: {} on her 4 vulva bones done - FSMP answered {}", j.actorId, JobName(j.kind),
                                     n == 0xFFFFFFFFu ? std::string("no list (not FSMP's Bool[])")
                                                      : fmt::format("{} of {} true (0 = she carries no FSMP vulva body: a non-GT body)", j.boolTrue.load(std::memory_order_relaxed), n));
                    } else
                        logger::info("HPELV SILENCE {:08X}: {}('{}') done", j.actorId, JobName(j.kind), j.node);
                    done = true;
                } else if (st == 1 && g_frame - j.sentFrame > 900) {
                    logger::info("HPELV SILENCE {:08X}: {}('{}') never answered (900 frames) - dropped", j.actorId, JobName(j.kind), j.node);
                    done = true;
                }
                if (done) it = g_jobs.erase(it);
                else { busy.insert(j.actorId); ++it; }
            }
        }

        struct Out {
            RE::NiPointer<RE::NiAVObject> node;
            RE::NiTransform rest{}, last{};
            bool            wrote{ false }, foreign{ false }, skinned{ false };
            bool            mine{ false };
        };
        struct Rig {
            RE::FormID    id{ 0 };
            std::string   name;
            int           slot{ -1 };
            const void*   root3D{ nullptr };
            RE::NiPointer<RE::NiAVObject> rootHold;
            RE::NiPointer<RE::NiAVObject> pelvis;
            bool          bySkin{ false };
            int           offPelvis{ 0 };
            std::uint64_t wornSig{ 0 };
            int           wornN{ 0 }, wornWas{ 0 }, kepts{ 0 };
            bool          wornCheck{ false };
            int           home{ 0 };
            void*         priv{ nullptr };
            float         org[3]{};
            std::uint32_t mask{ 0 };
            void*         body[kN]{};
            void*         anchor{ nullptr };
            float         A[kN][3]{}, B[kN][3]{}, C[kN][3]{}, rad[kN]{};
            float         B0[kN][3]{};
            bool          fitted{ false };
            char          fitTag[8]{};
            float         fitV[3]{}, fitA[3]{};
            R::Window     win[kN]{};
            R::Axes       axes{};
            float         sBuild{ 1.f };
            R::WinKeys    wk{};
            float         tieK{ 0.f }, mass{ 1.f };
            int           quality{ 2 }, nTies{ 0 }, gtRing{ 0 };
            std::uint32_t setBuilt{ 0 };
            Out           bone[kN]{};
            Out           ring[4]{};
            int           bonesFound{ 0 }, bonesSkinned{ 0 }, ringsFound{ 0 }, ringsSkinned{ 0 }, restOff{ 0 };
            float         restOffMax{ 0.f };

            float         VSold[kN][3]{}, WSold[3]{};
            float         lastS{ 1.f };
            bool          lastOk{ false }, needReseat{ true };
            float         off[kN][3]{};
            float         open[2]{};
            float         openSaid[2]{};
            std::uint32_t dark{ 0 };
            bool          silenced{ false };

            std::string   refused;
            std::uint64_t retryAt{ 0 };
            int           q{ -128 };
            bool          touchWas[kN]{}, stopWas[kN]{};
            int           partnerWas[kN]{};
            float         penMaxT[kN]{}, offMaxT[kN]{};
            std::chrono::steady_clock::time_point saidContact{}, statT0{}, saidOpen{};
            int           frames{ 0 }, framesTouched{ 0 }, reseats{ 0 }, lets{ 0 }, slips{ 0 }, boneWrites{ 0 }, ringWrites{ 0 };
            float         offMaxW{ 0.f }, penMaxW{ 0.f };
            double        driveUs{ 0.0 };
            std::uint64_t kindPts[R::kGroups][R::kPartners]{};
            std::uint32_t clitFingerPts{ 0 };
            bool          foreignSaid{ false };
            std::string   saidWhy;
            std::uint64_t noSkinKey{ 0 };

            const void*     bodyGeo{ nullptr };
            RE::NiPointer<RE::NiAVObject> vb[4];
            RE::NiTransform vbLocal[4]{};
            float           vbWorld[4][3]{};
            bool            vbSeen{ false }, vbMoving{ false };
            int             resends{ 0 }, resendsW{ 0 };
            std::uint64_t   watchAt{ 0 };

            void*         shaft{ nullptr };
            int           shaftN{ 0 };
            bool          shaftFailed{ false };
            float         shA[E::kMaxListChildren][3]{}, shB[E::kMaxListChildren][3]{}, shR[E::kMaxListChildren]{};
            int           shaftFrames{ 0 }, shaftPlaces{ 0 }, shaftRewrites{ 0 }, shaftFails{ 0 }, shaftTouch{ 0 };

            R::Canal      canal[2]{};
            bool          canalOk[2]{};
            int           depLvlNow[2][2]{}, depLvlMax[2][2]{}, depWhoNow[2][2]{}, depWhoMax[2][2]{};
            float         depNow[2][2]{}, depMax[2][2]{};
            std::chrono::steady_clock::time_point depAt[2][2]{};

            void*         sd[kN]{};
            void*         wallTie[2]{};
            bool          wallLoose{ false };
            R::Hold       hold[kN]{};
            int           holdFrames{ 0 }, holdOns{ 0 }, holdOffs{ 0 }, holdWrites{ 0 }, holdFails{ 0 }, holdRefusedN{ 0 };
            bool          holdRefSaid{ false };

            std::chrono::steady_clock::time_point touchAt[kN]{};
            int           holdUntouched{ 0 };
            float         lipOutMaxW[R::kLips]{};
            float         teethMaxW{ 0.f };
            int           teethA{ -1 }, teethB{ -1 };

            int           gtRingKey{ 0 };
            bool          ringStop{ false }, noMesh{ false };

            int           holeKey{ 0 };
            std::uint64_t holeSig{ 0 };
            bool          holeMiss{ false }, holeOn{ false };
            float         holeV[3]{};

            int           innerKey{ 0 }, innerFitKey{ 0 };
            bool          inner{ false };
            std::string   innerWhy, innerFitWhy;
            int           grp[kN]{}, hgrp[kN]{};
            const char*   nm[kN]{};
            R::Slit       slit{};
            bool          roomOk[2]{};
            float         room[2]{};
            int           innerFitN{ 0 }, innerRideN{ 0 };
            R::Carry      carry[kN]{};
            int           carryFrames{ 0 }, carryMaxK{ -1 }, carryBy{ -1 };
            float         carryMaxW{ 0.f };
            bool          frontOk{ false };
            float         frontN[3]{};
            std::string   frontWhy;
            float         frontRemW[kN]{};
            int           frontFrames{ 0 };
            Out           gen[R::kGenital]{};
            bool          genOk{ false }, genArmed{ false }, genSaid{ false };
            float         genMix[R::kGenital][kN]{};
            std::string   genWhy;
            int           genWrites{ 0 };
            float         genMaxW{ 0.f };

            std::vector<std::pair<RE::FormID, std::string>> worn;
            std::string   wornDiff;
            bool          outSaid{ false };
            int           backs{ 0 }, others[3]{ -1, -1, -1 };
            bool          barNodes{ false };
            int           frontPush{ 0 }, frontTurned{ 0 };
            R::FrontPush  push[kN]{};
            bool          pushOn{ false }, pushSaid{ false };
            int           pushFrames{ 0 };
            float         pushMaxE{ 0.f }, pushMaxW{ 0.f };
            std::chrono::steady_clock::time_point saidPush{};
            R::Window     wlive[kN]{};
            bool          offP[kN]{};
            RestLook::Still rest{};

            R::Side       side[kN]{};
            std::string   sideOnTxt, sideDoneTxt, sideLeftTxt, sideFreeTxt;
            std::chrono::steady_clock::time_point saidSide{};
            int           sideOns{ 0 }, sideAgains{ 0 }, sideDones{ 0 }, sideLefts{ 0 }, sideFrames{ 0 }, sideInWay{ 0 };
            float         sideSumS{ 0.f }, sideMaxS{ 0.f };
            int           nThing{ 0 }, thingWho[R::kThings]{}, thingOp[R::kThings]{};
            float         thingSide[R::kThings]{}, thingIn[R::kThings]{};

            R::HeldEnd    heldEnd[4]{};
            std::uint32_t sideWide{ 0 }, sideWideSaid{ 0 };
            std::string   sideRoomTxt;
            int           roomFrames{ 0 };
            float         roomMaxW{ 0.f };
            float         heldW[4][3]{};

            bool                      men{ false };
            PpbPelvis::Men::Hole      menHole{};
            PpbPelvis::Men::Turn      menTurn{};
            const void*               menGeo[2]{};
            int                       menPts[2]{};
            int                       menOthers{ 0 }, menWrites{ 0 };
            float                     menMaxW{ 0.f };

            struct TouchDepth {
                int   nowL[2][3]{}, topL[2][3]{};
                float nowIn[2][3]{}, topIn[2][3]{};
                int   last[3]{ -1, -1, -1 };
                std::chrono::steady_clock::time_point lastAt[3]{}, frameAt{};
            };
            float      sA[3][4][3]{}, sB[3][4][3]{}, sR[3][4]{};
            bool       sOk[3]{};
            TouchDepth td;
        };
        std::vector<std::unique_ptr<Rig>> g_rigs;
        bool          g_slotUsed[R::kSlots]{};
        std::uint64_t g_builds = 0, g_refusals = 0;
        bool          g_onWas = false, g_sceneWas = false;
        int           g_img = 0;
        float         g_tab[256]{};

        Rig* FindRig(RE::FormID a_id) {
            for (auto& r : g_rigs) if (r->id == a_id) return r.get();
            return nullptr;
        }
        int AllocSlot() {
            for (int i = 0; i < R::kSlots; ++i)
                if (!g_slotUsed[i]) { g_slotUsed[i] = true; return i; }
            return -1;
        }
        std::uint32_t WordOfBody(void* a_hk) {
            auto* rb = static_cast<RE::hkpRigidBody*>(a_hk);
            return rb ? rb->collidable.broadPhaseHandle.collisionFilterInfo.filter : 0u;
        }
        float DistToPlayer(RE::Actor* a) {
            auto* pl = RE::PlayerCharacter::GetSingleton();
            if (!pl || !a) return 1e30f;
            const auto p = a->GetPosition(), q = pl->GetPosition();
            return std::sqrt((p.x - q.x) * (p.x - q.x) + (p.y - q.y) * (p.y - q.y) + (p.z - q.z) * (p.z - q.z));
        }

        const CD::FamilyDesc* AdultFamily(RE::Actor* a) {
            if (!a || a->IsPlayerRef() || a->IsDisabled() || PpbApi::IsExcludedActor(a) || PpbApi::IsChildActor(a)) return nullptr;
            const CD::FamilyDesc* f = CD::NewFamilyOf(a);
            if (!f) return nullptr;
            if (f->id != CD::Family::HumanF && f->id != CD::Family::ErinF && f->id != CD::Family::ArgonianF && f->id != CD::Family::KhajiitF) return nullptr;
            return f;
        }

        bool MenOn() { return R::KeyOn(T().pelvHavokMen, 1.f); }
        int  g_menFile = 0;
        bool MenFile() {
            if (g_menFile == 0) {
                const std::string path(PpbPelvis::Men::kFile);
                RE::BSResourceNiBinaryStream in(path);
                g_menFile = in.good() ? 1 : 2;
                logger::info("HPELV MEN: Anatomica's texture '{}' {}", PpbPelvis::Men::kFile,
                             g_menFile == 1 ? "found - ON: an adult NPC man (human, Argonian or Khajiit) who wears its body and whose Havok shaft stands gets the Havok anal opening (pelvHavokMen 1)"
                                            : "NOT found - asleep for this session: no man is asked anything");
            }
            return g_menFile == 1;
        }
        const CD::FamilyDesc* AdultMan(RE::Actor* a) {
            namespace Mn = PpbPelvis::Men;
            if (!MenOn()) return nullptr;
            Mn::Who w;
            w.key  = true;
            w.file = MenFile();
            if (!w.file) return nullptr;
            auto* pl = RE::PlayerCharacter::GetSingleton();
            w.youOk = pl && !PpbApi::IsExcludedActor(pl) && !PpbApi::IsChildActor(pl);
            w.actor = a != nullptr;
            const CD::FamilyDesc* f = nullptr;
            if (a) {
                w.player   = a->IsPlayerRef();
                w.disabled = a->IsDisabled();
                w.excluded = PpbApi::IsExcludedActor(a);
                w.child    = PpbApi::IsChildActor(a);
                auto* base = a->GetActorBase();
                w.female   = !base || base->GetSex() == RE::SEX::kFemale;
                if (!w.player && !w.excluded && !w.child && !w.female) f = CD::NewFamilyOf(a);
                w.manFamily = f && Mn::ManFamily(f->id);
            }
            return Mn::Gate(w) == Mn::kYes ? f : nullptr;
        }
        const CD::FamilyDesc* AdultAny(RE::Actor* a) {
            if (const CD::FamilyDesc* f = AdultFamily(a)) return f;
            return AdultMan(a);
        }

        bool                  WomenOn() { return PpbPelvis::Switch::Women(true, Ini::FeatureHavokOpenings()); }
        const CD::FamilyDesc* AdultToBuild(RE::Actor* a) { return WomenOn() ? AdultAny(a) : AdultMan(a); }

        bool GateOk(RE::Actor* a) {
            auto* pl = RE::PlayerCharacter::GetSingleton();
            return a && pl && AdultAny(a) && !PpbApi::IsExcludedActor(pl) && !PpbApi::IsChildActor(pl);
        }
        const CD::PartCapsule* CapOfRole(const CD::FamilyDesc* f, const char* a_role) {
            const CD::Role want = CD::RoleByName(a_role);
            if (!f || want == CD::Role::None) return nullptr;
            for (int p = 0; p < f->partCount; ++p) {
                const CD::PartDesc& pd = f->parts[p];
                if (pd.part != CD::BodyPart::Vaginal && pd.part != CD::BodyPart::Anal) continue;
                for (int c = 0; c < pd.count; ++c)
                    if (pd.caps[c].role == want) return &pd.caps[c];
            }
            return nullptr;
        }

        void ToPelvis(const float a_rt[3], float a_out[3]) { a_out[0] = a_rt[0]; a_out[1] = a_rt[1]; a_out[2] = a_rt[2] - R::kTipToPelvisZ; }
        bool RingRows(const CD::FamilyDesc* f, const char* a_prefix, float a_A[4][3], float a_B[4][3]) {
            static constexpr char kSide[4] = { 'F', 'R', 'B', 'L' };
            for (int i = 0; i < 4; ++i) {
                char nm[48];
                std::snprintf(nm, sizeof nm, "%s%c", a_prefix, kSide[i]);
                const CD::PartCapsule* c = CapOfRole(f, nm);
                if (!c) return false;
                ToPelvis(c->a, a_A[i]);
                ToPelvis(c->b, a_B[i]);
            }
            return true;
        }

        bool RingRadii(const CD::FamilyDesc* f, const char* a_prefix, float a_r[4]) {
            static constexpr char kSide[4] = { 'F', 'R', 'B', 'L' };
            for (int i = 0; i < 4; ++i) {
                char nm[48];
                std::snprintf(nm, sizeof nm, "%s%c", a_prefix, kSide[i]);
                const CD::PartCapsule* c = CapOfRole(f, nm);
                if (!c) return false;
                a_r[i] = c->r;
            }
            return true;
        }

        void TouchRing(Rig& r, int g, const float a_A[4][3], const float a_B[4][3], const float a_r[4]) {
            std::memcpy(r.sA[g], a_A, sizeof r.sA[g]);
            std::memcpy(r.sB[g], a_B, sizeof r.sB[g]);
            std::memcpy(r.sR[g], a_r, sizeof r.sR[g]);
            r.sOk[g] = true;
        }
        void TouchForget(Rig& r) {
            r.sOk[0] = r.sOk[1] = r.sOk[2] = false;
            r.td = Rig::TouchDepth{};
        }
        void MakeCanals(Rig& r, const CD::FamilyDesc* f, const float a_vEA[4][3], const float a_vEB[4][3], const float a_vDA[4][3], const float a_vDB[4][3],
                        const float a_aEA[4][3], const float a_aEB[4][3], const float a_aDA[4][3], const float a_aDB[4][3], const float* a_r0 = nullptr) {
            float A[3][4][3]{}, B[3][4][3]{}, rr[3][4]{};
            float vMA[4][3]{}, vMB[4][3]{};
            r.canalOk[0] = r.canalOk[1] = false;
            TouchForget(r);
            const bool r0 = a_r0 ? (std::memcpy(rr[0], a_r0, sizeof rr[0]), true) : RingRadii(f, "VagEntranceRing", rr[0]);
            if (RingRows(f, "VagMiddleRing", vMA, vMB) && r0 && RingRadii(f, "VagMiddleRing", rr[1]) && RingRadii(f, "VagDeepRing", rr[2])) {
                if (r.fitted)
                    for (int i = 0; i < 4; ++i)
                        for (int j = 0; j < 3; ++j) { vMA[i][j] += r.fitV[j]; vMB[i][j] += r.fitV[j]; }
                if (r.holeOn)
                    for (int i = 0; i < 4; ++i)
                        for (int j = 0; j < 3; ++j) { vMA[i][j] += r.holeV[j]; vMB[i][j] += r.holeV[j]; }
                std::memcpy(A[0], a_vEA, sizeof A[0]);
                std::memcpy(B[0], a_vEB, sizeof B[0]);
                std::memcpy(A[1], vMA, sizeof A[1]);
                std::memcpy(B[1], vMB, sizeof B[1]);
                std::memcpy(A[2], a_vDA, sizeof A[2]);
                std::memcpy(B[2], a_vDB, sizeof B[2]);
                r.canalOk[0] = R::MakeCanal(r.axes.vagO, r.axes.vagX, 3, A, B, rr, r.canal[0]);
                TouchRing(r, 0, A[1], B[1], rr[1]);
                TouchRing(r, 1, A[2], B[2], rr[2]);
            }
            if (RingRadii(f, "AnalEntranceRing", rr[0]) && RingRadii(f, "AnalDeepRing", rr[1])) {
                std::memcpy(A[0], a_aEA, sizeof A[0]);
                std::memcpy(B[0], a_aEB, sizeof B[0]);
                std::memcpy(A[1], a_aDA, sizeof A[1]);
                std::memcpy(B[1], a_aDB, sizeof B[1]);
                r.canalOk[1] = R::MakeCanal(r.axes.anaO, r.axes.anaX, 2, A, B, rr, r.canal[1]);
                TouchRing(r, 2, A[1], B[1], rr[1]);
            }
            for (int c = 0; c < 2; ++c)
                for (int p = 0; p < 2; ++p) {
                    r.depLvlNow[c][p] = r.depLvlMax[c][p] = 0;
                    r.depNow[c][p] = r.depMax[c][p] = 0.f;
                    r.depWhoNow[c][p] = r.depWhoMax[c][p] = -1;
                }
        }

        int HomeNow(std::uint32_t a_id, bool a_rigHost, void** a_w, float a_org[3], bool* a_step) {
            *a_w = nullptr;
            if (!a_rigHost) return 0;
            SB::ButtHome h{};
            if (SB::ButtHomeOf(a_id, h) && h.world && !PW::Faulted(h.world)) {
                *a_w = h.world;
                std::memcpy(a_org, h.org, sizeof h.org);
                *a_step = h.stepping;
                return 2;
            }
            void* w = nullptr;
            float o[3]{};
            bool  st = false;
            if (RigWorld::ButtRigHomeOf(a_id, &w, o, &st) && w && !PW::Faulted(w)) {
                *a_w = w;
                std::memcpy(a_org, o, sizeof o);
                *a_step = st;
                return 3;
            }
            return 0;
        }
        std::string HomeText(const Rig& r) {
            return fmt::format("{} (world 0x{:X}, origin {:.2f} {:.2f} {:.2f} m)", r.home == 2 ? "her breast's PCW" : "her RIGS' PCW", reinterpret_cast<std::uintptr_t>(r.priv),
                               r.org[0], r.org[1], r.org[2]);
        }

        bool PelvisNow(const Rig& r, float a_R[9], float a_t[3], float* a_s) {
            if (!r.pelvis) return false;
            const RE::NiTransform& W = r.pelvis->world;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) a_R[3 * i + j] = W.rotate.entry[i][j];
            a_t[0] = W.translate.x; a_t[1] = W.translate.y; a_t[2] = W.translate.z;
            *a_s = W.scale;
            bool fin = std::isfinite(*a_s) && *a_s > 0.01f;
            for (int k = 0; k < 9 && fin; ++k) fin = std::isfinite(a_R[k]);
            for (int k = 0; k < 3 && fin; ++k) fin = std::isfinite(a_t[k]);
            return fin;
        }

        void ToHome(const float a_R[9], const float a_t[3], float a_s, const float a_org[3], const float a_u[3], float a_m[3]) {
            float v[3] = { a_u[0] * a_s, a_u[1] * a_s, a_u[2] * a_s }, w[3];
            E::MulVec(a_R, v, w);
            for (int k = 0; k < 3; ++k) a_m[k] = (a_t[k] + w[k]) * kU2M - a_org[k];
        }

        const void* BodyGeoNow(const Rig& r, RE::NiAVObject* a_root) {
            const void* found  = nullptr;
            int         budget = 20000;
            std::function<void(RE::NiAVObject*, int)> walk = [&](RE::NiAVObject* o, int d) {
                if (!o || found || d > 64 || --budget < 0) return;
                if (auto* g = o->AsGeometry()) {
                    auto* si = g->GetGeometryRuntimeData().skinInstance.get();
                    auto* sd = si ? si->skinData.get() : nullptr;
                    if (si && sd && si->bones && sd->bones > 0 && sd->bones <= 1024)
                        for (std::uint32_t b = 0; b < sd->bones && !found; ++b)
                            for (int k = 0; k < kN && !found; ++k)
                                if (r.bone[k].node && si->bones[b] == r.bone[k].node.get()) found = g;
                    return;
                }
                if (auto* nd = o->AsNode()) {
                    auto& ch = nd->GetChildren();
                    for (std::uint32_t i = 0; i < KidsEnd(ch); ++i) walk(ch[i].get(), d + 1);
                }
            };
            walk(a_root, 0);
            return found;
        }

        void TakeNodes(Rig& r, FrameLanes::HeldTree& t) {
            for (auto& b : r.bone) t.Take(b.node);
            for (auto& g : r.ring) t.Take(g.node);
            for (auto& v : r.vb) t.Take(v);
            for (auto& g : r.gen) t.Take(g.node);
            t.Take(r.pelvis);
        }
        void DropNodes(Rig& r) {
            FrameLanes::HeldTree t;
            TakeNodes(r, t);
            if (!t.Empty() && FrameLanes::HeldListOn()) FrameLanes::DeferRelease(std::move(t));
        }

        std::string Census(RE::NiAVObject* a_root, const RE::NiAVObject* a_anchor, int* a_byName = nullptr) {
            std::vector<const RE::NiAVObject*> pels;
            struct Pn { const RE::NiAVObject* parent; int n; int renamed; };
            std::vector<Pn> byParent;
            struct Sk { std::string name; int n; std::vector<const RE::NiAVObject*> parents; };
            std::vector<Sk> skins;
            int ppb = 0, renamed = 0, budget = 20000;
            std::function<void(RE::NiAVObject*, int)> walk = [&](RE::NiAVObject* o, int d) {
                if (!o || d > 64 || --budget < 0) return;
                const char* nm = o->name.c_str();
                if (nm && nm[0]) {
                    if (R::IsPelvisName(nm)) pels.push_back(o);
                    else if (R::BoneOfName(nm) >= 0) {
                        ++ppb;
                        const int rn = R::PlainName(nm) != nm ? 1 : 0;
                        renamed += rn;
                        bool had = false;
                        for (auto& p : byParent) if (p.parent == o->parent) { ++p.n; p.renamed += rn; had = true; }
                        if (!had) byParent.push_back({ o->parent, 1, rn });
                    }
                }
                if (auto* g = o->AsGeometry()) {
                    auto* si = g->GetGeometryRuntimeData().skinInstance.get();
                    auto* sd = si ? si->skinData.get() : nullptr;
                    if (si && sd && si->bones && sd->bones > 0 && sd->bones <= 1024) {
                        Sk s{ nm ? nm : "", 0, {} };
                        for (std::uint32_t b = 0; b < sd->bones; ++b) {
                            const RE::NiAVObject* bn = si->bones[b];
                            const char* bnm = bn ? bn->name.c_str() : nullptr;
                            if (!bnm || R::BoneOfName(bnm) < 0) continue;
                            ++s.n;
                            if (std::find(s.parents.begin(), s.parents.end(), bn->parent) == s.parents.end()) s.parents.push_back(bn->parent);
                        }
                        if (s.n) skins.push_back(std::move(s));
                    }
                    return;
                }
                if (auto* nd = o->AsNode()) {
                    auto& ch = nd->GetChildren();
                    for (std::uint32_t i = 0; i < KidsEnd(ch); ++i) walk(ch[i].get(), d + 1);
                }
            };
            walk(a_root, 0);
            auto nameOf = [](const RE::NiAVObject* o) { return o ? std::string(o->name.c_str() ? o->name.c_str() : "") : std::string("(none)"); };
            std::string s = fmt::format("CENSUS: her 3D holds {} 'NPC Pelvis [Pelv]' node(s) (plain name)", pels.size());
            for (std::size_t i = 0; i < pels.size() && i < 4; ++i)
                s += fmt::format("{} #{} '{}' under '{}'{}", i ? "," : ":", i + 1, nameOf(pels[i]), nameOf(pels[i]->parent), pels[i] == a_anchor ? " = THE ANCHOR" : "");
            s += fmt::format(" | PPB's opening nodes by plain name: {} ({} renamed by an SMP merge)", ppb, renamed);
            for (std::size_t i = 0; i < byParent.size() && i < 4; ++i)
                s += fmt::format("{} {} under '{}'{}{}", i ? "," : ":", byParent[i].n, nameOf(byParent[i].parent), byParent[i].parent == a_anchor ? " (the anchor)" : "",
                                 byParent[i].renamed ? fmt::format(" ({} renamed)", byParent[i].renamed) : std::string());
            s += fmt::format(" | drawn skins listing them: {}", skins.size());
            for (std::size_t i = 0; i < skins.size() && i < 4; ++i) {
                std::string ps;
                for (std::size_t j = 0; j < skins[i].parents.size() && j < 3; ++j) ps += fmt::format("{}'{}'{}", j ? ", " : "", nameOf(skins[i].parents[j]), skins[i].parents[j] == a_anchor ? " (the anchor)" : "");
                s += fmt::format("{} '{}' lists {} (their parents: {})", i ? "," : ":", skins[i].name, skins[i].n, ps);
            }
            if (a_byName) *a_byName = ppb;
            return s;
        }

        std::string SlotText(const RE::NiAVObject* a_an) {
            auto* an = a_an ? const_cast<RE::NiAVObject*>(a_an)->AsNode() : nullptr;
            if (!an) return std::string("no node");
            auto& ch = an->GetChildren();
            return fmt::format("{} children in {} used slots ({} empty)", ch.size(), ch.free_idx(), ch.free_idx() - ch.size());
        }
        void OtherBones(RE::NiAVObject* a_root, int o_n[3]) {
            o_n[0] = o_n[1] = o_n[2] = 0;
            int budget = 20000;
            std::function<void(RE::NiAVObject*, int)> walk = [&](RE::NiAVObject* o, int d) {
                if (!o || d > 64 || --budget < 0) return;
                const char* nm = o->name.c_str();
                if (nm && std::strncmp(nm, "PPB_", 4) == 0) {
                    if (std::strncmp(nm + 4, "Br", 2) == 0) ++o_n[0];
                    else if (std::strncmp(nm + 4, "Bt", 2) == 0) ++o_n[1];
                    else if (std::strncmp(nm + 4, "Lip", 3) == 0) ++o_n[2];
                }
                if (auto* nd = o->AsNode())
                    for (auto& c : nd->GetChildren()) walk(c.get(), d + 1);
            };
            walk(a_root, 0);
        }
        std::string OtherText(Rig& r, RE::NiAVObject* a_root) {
            int n[3];
            OtherBones(a_root, n);
            const bool lost = (r.others[0] >= 0 && n[0] < r.others[0]) || (r.others[1] >= 0 && n[1] < r.others[1]) || (r.others[2] >= 0 && n[2] < r.others[2]);
            std::string s   = fmt::format("PPB's other bones in her 3D: breast {}, butt {}, lips {}", n[0], n[1], n[2]);
            if (lost) s += fmt::format(" - FEWER than before ({} / {} / {}): report only, nothing is written", r.others[0], r.others[1], r.others[2]);
            std::memcpy(r.others, n, sizeof n);
            return s;
        }

        void WornNames(Rig& r, RE::Actor* a, bool a_first) {
            std::vector<std::pair<RE::FormID, std::string>> now;
            if (auto* b = a ? a->GetBiped(false).get() : nullptr)
                for (int i = 0; i < static_cast<int>(RE::BIPED_OBJECTS::kEditorTotal); ++i) {
                    auto* armo = b->objects[i].item ? b->objects[i].item->As<RE::TESObjectARMO>() : nullptr;
                    if (!armo) continue;
                    const RE::FormID id = armo->GetFormID();
                    if (std::none_of(now.begin(), now.end(), [id](const auto& p) { return p.first == id; })) now.emplace_back(id, armo->GetName() ? armo->GetName() : "");
                }
            auto diff = [](const auto& x, const auto& y) {
                std::string s;
                for (const auto& p : x)
                    if (std::none_of(y.begin(), y.end(), [&p](const auto& q) { return q.first == p.first; })) s += fmt::format("{}'{}' {:08X}", s.empty() ? "" : ", ", p.second, p.first);
                return s.empty() ? std::string("-") : s;
            };
            r.wornDiff = a_first ? std::string("first look") : fmt::format("off: {} | on: {}", diff(r.worn, now), diff(now, r.worn));
            r.worn     = std::move(now);
        }
        bool Listed(RE::NiNode* a_par, const RE::NiAVObject* a_kid) {
            if (!a_par || !a_kid) return false;
            auto& ch = a_par->GetChildren();
            for (std::uint32_t i = 0; i < KidsEnd(ch); ++i)
                if (ch[i].get() == a_kid) return true;
            return false;
        }

        void NodesHome(Rig& r, RE::Actor* a) {
            auto* an = r.pelvis ? r.pelvis->AsNode() : nullptr;
            if (!an || r.noMesh) return;
            std::string back, out;
            int         nBack = 0, nOut = 0;
            for (int k = 0; k < kN; ++k) {
                RE::NiAVObject* nd = r.bone[k].node.get();
                if (!nd) continue;
                RE::NiNode* par = nd->parent;
                if (par && (par != an || Listed(an, nd))) continue;
                ++nOut;
                out += fmt::format("{}{}", out.empty() ? "" : " ", r.nm[k]);
                if (!NodesBackOn() || r.offP[k] || !GateOk(a)) continue;
                nd->parent = nullptr;
                an->AttachChild(nd, true);
                if (nd->parent != an || !Listed(an, nd)) continue;
                RE::NiUpdateData ud{};
                nd->UpdateDownwardPass(ud, 0);
                ++nBack;
                back += fmt::format("{}{}", back.empty() ? "" : " ", r.nm[k]);
            }
            if (!nOut) { r.outSaid = false; return; }
            r.backs += nBack;
            if (nBack || !r.outSaid)
                logger::warn("HPELV NODES OUT {:08X} '{}': (B108) {} of PPB's opening bones had LEFT her pelvis ({}) - {} | her last clothing change: {} | her anchor: {}", r.id, r.name, nOut, out,
                             nBack == nOut ? fmt::format("all {} put back at once, their pose kept (pelvHavokNodesBack 1)", nBack)
                             : nBack       ? fmt::format("{} put back ({}), the rest refused the attach", nBack, back)
                                           : std::string(NodesBackOn() ? "NOT put back (the attach did not list them, they hung under another parent, or the age gate)" : "not put back (pelvHavokNodesBack 0)"),
                             r.wornDiff.empty() ? std::string("none seen yet") : r.wornDiff, SlotText(an));
            r.outSaid = true;
        }

        std::string BoundWhere(const Rig& r, RE::NiAVObject* a_root, int a_byName) {
            std::unordered_set<const RE::NiAVObject*> tree;
            int budget = 20000;
            std::function<void(RE::NiAVObject*, int)> walk = [&](RE::NiAVObject* o, int d) {
                if (!o || d > 64 || --budget < 0) return;
                tree.insert(o);
                if (auto* nd = o->AsNode()) {
                    auto& ch = nd->GetChildren();
                    for (std::uint32_t i = 0; i < KidsEnd(ch); ++i) walk(ch[i].get(), d + 1);
                }
            };
            walk(a_root, 0);
            struct Pg { const RE::NiAVObject* parent; int n, in; };
            std::vector<Pg> pg;
            int bound = 0, inTree = 0;
            for (int k = 0; k < kN; ++k) {
                const RE::NiAVObject* nd = r.bone[k].node.get();
                if (!nd) continue;
                ++bound;
                const int in = tree.count(nd) ? 1 : 0;
                inTree += in;
                bool had = false;
                for (auto& p : pg) if (p.parent == nd->parent) { ++p.n; p.in += in; had = true; }
                if (!had) pg.push_back({ nd->parent, 1, in });
            }
            auto nameOf = [](const RE::NiAVObject* o) { return o ? std::string(o->name.c_str() ? o->name.c_str() : "") : std::string("(none)"); };
            std::string s = fmt::format("(B106) THE COUNT: PPB's bones her rig holds (HPELV BONES) {} of {} vs PPB's opening nodes by plain name in her 3D now {} - of the {} held, {} "
                                        "are in her 3D now, {} are NOT{}", bound, r.inner ? kN : 25, a_byName, bound, inTree, bound - inTree,
                                        budget < 0 ? " (her 3D walk hit its 20000-node budget)" : "");
            for (std::size_t i = 0; i < pg.size() && i < 4; ++i)
                s += fmt::format("{} {} under '{}'{} ({} of them in her 3D; that parent {} her 3D)", i ? "," : " | where they hang:", pg[i].n, nameOf(pg[i].parent),
                                 pg[i].parent == r.pelvis.get() ? " (the anchor)" : "", pg[i].in, tree.count(pg[i].parent) ? "IN" : "NOT in");
            if (pg.size() > 4) s += fmt::format(" (+{} more parents)", pg.size() - 4);

            if (bound > inTree) {
                std::string miss;
                auto* an = r.pelvis ? r.pelvis->AsNode() : nullptr;
                for (int k = 0; k < kN; ++k) {
                    const RE::NiAVObject* nd = r.bone[k].node.get();
                    if (!nd || tree.count(nd)) continue;
                    bool inList = false;
                    if (an) {
                        auto& ch = an->GetChildren();
                        for (std::uint32_t i = 0; i < KidsEnd(ch) && !inList; ++i) inList = ch[i].get() == nd;
                    }
                    miss += fmt::format("{}{}{}", miss.empty() ? "" : " ", R::kBone[k], nd->parent == r.pelvis.get() ? (inList ? "" : "*") : "^");
                }
                s += fmt::format(" | (B107) NOT in her 3D: {} [* = its parent is her anchor, but her anchor's child list does not hold it; ^ = another parent]{}", miss,
                                 an ? " | her anchor: " + SlotText(an) : std::string());
            }
            return s;
        }

        void BySkin(Rig& r, RE::NiAVObject* a_root, const char (*a_ringName)[16]) {
            struct Cand { int k; RE::NiAVObject* n; int p; };
            std::vector<Cand>            cand;
            std::vector<RE::NiAVObject*> par;
            RE::NiAVObject*              ringSk[4]{};
            int                          budget = 20000;
            std::function<void(RE::NiAVObject*, int)> skins = [&](RE::NiAVObject* o, int d) {
                if (!o || d > 64 || --budget < 0) return;
                if (auto* g = o->AsGeometry()) {
                    auto* si = g->GetGeometryRuntimeData().skinInstance.get();
                    auto* sd = si ? si->skinData.get() : nullptr;
                    if (si && sd && si->bones && sd->bones > 0 && sd->bones <= 1024)
                        for (std::uint32_t b = 0; b < sd->bones; ++b) {
                            RE::NiAVObject* bn = si->bones[b];
                            const char*     nm = bn ? bn->name.c_str() : nullptr;
                            if (!nm || !nm[0]) continue;
                            const int k = R::BoneOfName(nm);
                            if (k >= 0) {
                                if (!r.bodyGeo) r.bodyGeo = g;
                                bool dup = false;
                                for (const auto& c : cand) dup = dup || c.n == bn;
                                if (dup) continue;
                                int pi = -1;
                                for (int i = 0; i < static_cast<int>(par.size()); ++i)
                                    if (par[i] == bn->parent) pi = i;
                                if (pi < 0) { pi = static_cast<int>(par.size()); par.push_back(bn->parent); }
                                cand.push_back({ k, bn, pi });
                            } else if (r.gtRing > 0) {
                                const char* pl = R::PlainName(nm);
                                for (int i = 0; i < 4; ++i)
                                    if (!ringSk[i] && std::strcmp(pl, a_ringName[i]) == 0) ringSk[i] = bn;
                            }
                        }
                    return;
                }
                if (auto* nd = o->AsNode()) {
                    auto& ch = nd->GetChildren();
                    for (std::uint32_t i = 0; i < KidsEnd(ch); ++i) skins(ch[i].get(), d + 1);
                }
            };
            skins(a_root, 0);
            std::vector<int>        ks, ps;
            std::unique_ptr<bool[]> pelv(new bool[par.size() + 1]{});
            for (const auto& c : cand) { ks.push_back(c.k); ps.push_back(c.p); }
            for (std::size_t i = 0; i < par.size(); ++i) pelv[i] = par[i] && R::IsPelvisName(par[i]->name.c_str());
            const int       ai     = R::ChooseAnchor(ks.data(), ps.data(), static_cast<int>(cand.size()), pelv.get(), static_cast<int>(par.size()));
            RE::NiAVObject* anchor = ai >= 0 ? par[static_cast<std::size_t>(ai)] : r.pelvis.get();
            if (anchor != r.pelvis.get()) r.pelvis.reset(anchor);
            for (const auto& c : cand)
                if (par[static_cast<std::size_t>(c.p)] == anchor && !r.bone[c.k].node) { r.bone[c.k].node.reset(c.n); r.bone[c.k].skinned = true; }
            for (const auto& c : cand)
                if (!r.bone[c.k].node) { r.bone[c.k].node.reset(c.n); r.bone[c.k].skinned = true; ++r.offPelvis; }
            if (auto* an = anchor ? anchor->AsNode() : nullptr) {
                auto& ch = an->GetChildren();
                for (std::uint32_t i = 0; i < KidsEnd(ch); ++i) {
                    RE::NiAVObject* o  = ch[i].get();
                    const char*     nm = o ? o->name.c_str() : nullptr;
                    const int       k  = nm ? R::BoneOfName(nm) : -1;
                    if (k >= 0 && !r.bone[k].node) r.bone[k].node.reset(o);
                }
            }
            bool ringMiss = false;
            for (int i = 0; i < 4; ++i) {
                if (ringSk[i]) { r.ring[i].node.reset(ringSk[i]); r.ring[i].skinned = true; }
                else ringMiss = r.gtRing > 0;
            }
            if (ringMiss) {
                budget = 20000;
                std::function<void(RE::NiAVObject*, int)> walk = [&](RE::NiAVObject* o, int d) {
                    if (!o || d > 64 || --budget < 0) return;
                    const char* nm = o->name.c_str();
                    if (nm && std::strncmp(nm, "VaginaD", 7) == 0)
                        for (int i = 0; i < 4; ++i)
                            if (!r.ring[i].node && std::strcmp(nm, a_ringName[i]) == 0) r.ring[i].node.reset(o);
                    if (auto* nd = o->AsNode()) {
                        auto& ch = nd->GetChildren();
                        for (std::uint32_t i = 0; i < KidsEnd(ch); ++i) walk(ch[i].get(), d + 1);
                    }
                };
                walk(a_root, 0);
            }
        }

        bool NoOpeningMesh(RE::NiAVObject* a_root) {
            bool body = false, open = false;
            int  budget = 20000;
            std::function<void(RE::NiAVObject*, int)> walk = [&](RE::NiAVObject* o, int d) {
                if (!o || open || d > 64 || --budget < 0) return;
                if (auto* g = o->AsGeometry()) {
                    auto& gr = g->GetGeometryRuntimeData();
                    auto* si = gr.skinInstance.get();
                    auto* sd = si ? si->skinData.get() : nullptr;
                    if (!si || !sd || !si->bones || !gr.shaderProperty.get() || sd->bones == 0 || sd->bones > 1024) return;
                    if (R::InnerShapeName(o->name.c_str())) { open = true; return; }
                    for (std::uint32_t b = 0; b < sd->bones && !open; ++b) {
                        const RE::NiAVObject* bn = si->bones[b];
                        const char*           nm = bn ? bn->name.c_str() : nullptr;
                        if (!nm || !nm[0]) continue;
                        if (R::GenitalName(nm)) open = true;
                        else if (std::strcmp(R::PlainName(nm), "NPC Spine2 [Spn2]") == 0) body = true;
                    }
                    return;
                }
                if (auto* nd = o->AsNode()) {
                    auto& ch = nd->GetChildren();
                    for (std::uint32_t i = 0; i < KidsEnd(ch); ++i) walk(ch[i].get(), d + 1);
                }
            };
            walk(a_root, 0);
            return body && !open && budget >= 0;
        }
        void FindNodes(Rig& r, RE::NiAVObject* a_root) {
            {
                RE::NiPointer<RE::NiAVObject> pel = r.pelvis;
                DropNodes(r);
                r.pelvis = std::move(pel);
            }
            r.offPelvis = 0;
            for (auto& b : r.bone) b = Out{};
            for (auto& g : r.ring) g = Out{};
            r.bodyGeo = nullptr;
            for (int i = 0; i < 4; ++i) {
                RE::NiAVObject* nd = a_root->GetObjectByName(RE::BSFixedString(kFsmpNames[i]));
                r.vb[i].reset(nd);
            }
            r.vbSeen = r.vbMoving = false;
            char ringName[4][16];
            for (int i = 0; i < 4; ++i) std::snprintf(ringName[i], sizeof ringName[i], "VaginaD%c0%d", R::kGtRingSide[i], r.gtRing > 0 ? r.gtRing : 3);
            if (r.bySkin) BySkin(r, a_root, ringName);
            else {
            int budget = 20000;
            std::function<void(RE::NiAVObject*, int)> walk = [&](RE::NiAVObject* o, int d) {
                if (!o || d > 64 || --budget < 0) return;
                const char* nm = o->name.c_str();
                if (nm && nm[0]) {
                    if (std::strncmp(nm, "PPB_Vg", 6) == 0 || std::strncmp(nm, "PPB_An", 6) == 0) {
                        for (int k = 0; k < kN; ++k)
                            if (!r.bone[k].node && (std::strcmp(nm, R::kBone[k]) == 0 || (k >= R::kFirstEntrance && k < R::kFirstEntrance + 4 && std::strcmp(nm, R::kBoneBar[k - R::kFirstEntrance]) == 0)) &&
                                o->parent == r.pelvis.get()) r.bone[k].node.reset(o);
                    } else if (r.gtRing > 0 && std::strncmp(nm, "VaginaD", 7) == 0)
                        for (int i = 0; i < 4; ++i)
                            if (!r.ring[i].node && std::strcmp(nm, ringName[i]) == 0) r.ring[i].node.reset(o);
                }
                if (auto* nd = o->AsNode()) {
                    auto& ch = nd->GetChildren();
                    for (std::uint32_t i = 0; i < KidsEnd(ch); ++i) walk(ch[i].get(), d + 1);
                }
            };
            walk(a_root, 0);

            budget = 20000;
            std::function<void(RE::NiAVObject*, int)> skins = [&](RE::NiAVObject* o, int d) {
                if (!o || d > 64 || --budget < 0) return;
                if (auto* g = o->AsGeometry()) {
                    auto* si = g->GetGeometryRuntimeData().skinInstance.get();
                    auto* sd = si ? si->skinData.get() : nullptr;
                    if (si && sd && si->bones && sd->bones > 0 && sd->bones <= 1024)
                        for (std::uint32_t b = 0; b < sd->bones; ++b) {
                            RE::NiAVObject* bn = si->bones[b];
                            if (!bn) continue;
                            for (int k = 0; k < kN; ++k) if (r.bone[k].node.get() == bn) { r.bone[k].skinned = true; if (!r.bodyGeo) r.bodyGeo = g; }
                            for (int i = 0; i < 4; ++i) if (r.ring[i].node.get() == bn) r.ring[i].skinned = true;
                        }
                    return;
                }
                if (auto* nd = o->AsNode()) {
                    auto& ch = nd->GetChildren();
                    for (std::uint32_t i = 0; i < KidsEnd(ch); ++i) skins(ch[i].get(), d + 1);
                }
            };
            skins(a_root, 0);
            }
            r.bonesFound = r.bonesSkinned = r.ringsFound = r.ringsSkinned = r.restOff = 0;
            r.restOffMax = 0.f;
            for (int k = 0; k < kN; ++k) {
                Out& b = r.bone[k];
                if (!b.node) continue;
                ++r.bonesFound;
                r.bonesSkinned += b.skinned ? 1 : 0;
                b.rest = b.node->local;
                const float d[3] = { b.rest.translate.x - r.B0[k][0], b.rest.translate.y - r.B0[k][1], b.rest.translate.z - r.B0[k][2] };
                const float dl = R::Len3(d);
                r.restOffMax = (std::max)(r.restOffMax, dl);
                if (dl > 0.01f) ++r.restOff;
            }
            for (int i = 0; i < 4; ++i) {
                Out& g = r.ring[i];
                if (!g.node) continue;
                ++r.ringsFound;
                r.ringsSkinned += g.skinned ? 1 : 0;
                g.rest = g.node->local;
            }
        }

        void SlotOff(Rig& r) {
            if (r.slot < 0) return;
            g_live[r.slot].store(false, std::memory_order_release);
            g_owner[r.slot].store(0, std::memory_order_relaxed);
            g_hands[r.slot].store(0, std::memory_order_relaxed);
            g_host[r.slot].store(false, std::memory_order_relaxed);
            g_dark[r.slot].store(0, std::memory_order_relaxed);
            g_shaftLive[r.slot].store(false, std::memory_order_relaxed);
            for (int k = 0; k < kN; ++k) {
                g_touch[r.slot][k].store(0, std::memory_order_relaxed);
                g_pen[r.slot][k].store(0, std::memory_order_relaxed);
                g_other[r.slot][k].store(0, std::memory_order_relaxed);
            }
            for (auto& gg : g_kindPts[r.slot])
                for (auto& v : gg) v.store(0, std::memory_order_relaxed);
            g_slotUsed[r.slot] = false;
            r.slot             = -1;
        }
        void BodiesOut(Rig& r, bool a_touch) {
            if (r.priv && a_touch && !PW::Faulted(r.priv)) {
                PW::JoinAll();
                for (int k = 0; k < kN; ++k)
                    if (r.body[k]) E::RemoveBodyFromHkpWorld(r.body[k], r.priv);
                if (r.anchor) E::RemoveBodyFromHkpWorld(r.anchor, r.priv);
                if (r.shaft) E::RemoveBodyFromHkpWorld(r.shaft, r.priv);
            }
            for (auto& b : r.body) b = nullptr;
            for (auto& s : r.sd) s = nullptr;
            for (auto& t : r.wallTie) t = nullptr;
            r.wallLoose = false;
            for (auto& h : r.hold) h = R::Hold{};
            for (auto& s : r.side) s = R::Side{};
            r.sideOnTxt.clear(); r.sideDoneTxt.clear(); r.sideLeftTxt.clear(); r.sideFreeTxt.clear(); r.sideRoomTxt.clear();
            r.nThing = 0;
            r.anchor      = nullptr;
            r.shaft       = nullptr;
            r.shaftN      = 0;
            r.shaftFailed = false;
            r.nTies       = 0;
        }
        bool SameXf(const RE::NiTransform& a, const RE::NiTransform& b) {
            return std::memcmp(&a.rotate, &b.rotate, sizeof a.rotate) == 0 && std::memcmp(&a.translate, &b.translate, sizeof a.translate) == 0 &&
                   std::memcmp(&a.scale, &b.scale, sizeof a.scale) == 0;
        }

        void NodesRest(Rig& r, RE::Actor* a) {
            const bool same = a && a->Get3D(false) == r.root3D && r.rootHold;
            RE::NiUpdateData ud{};
            auto rest = [&](Out& o) {
                if (same && o.node && o.wrote && !o.foreign && SameXf(o.node->local, o.last)) {
                    o.node->local = o.rest;
                    o.node->UpdateDownwardPass(ud, 0);
                }
                o.wrote = false;
            };
            for (auto& b : r.bone) rest(b);
            for (auto& g : r.ring) rest(g);
            for (auto& g : r.gen) rest(g);
        }
        void GiveBack(Rig& r) {
            if (!r.silenced) return;
            for (const char* n : kCbpcNames) QueueJob(r.id, 1, n);
            QueueJob(r.id, 3, nullptr);
            r.silenced = false;
            logger::info("HPELV SILENCE {:08X} '{}': given back - CBPC StartPhysics x5 + FSMP TogglePhysics(on) on her 4 vulva bones queued", r.id, r.name);
        }
        void Silence(Rig& r) {
            if (r.silenced) return;
            for (const char* n : kCbpcNames) QueueJob(r.id, 0, n);
            QueueJob(r.id, 2, nullptr);
            r.silenced = true;
            logger::info("HPELV SILENCE {:08X} '{}': CBPC StopPhysics on NPC L / R Pussy02, VaginaB1, Clitoral1, NPC Pelvis [Pelv] + FSMP TogglePhysics(off) on her 4 vulva "
                         "bones queued (pelvHavokSilence 1; LB1 sec. 3) - PPB's bodies own her openings while they stand",
                         r.id, r.name);
        }
        void ReleaseRoot(Rig& r) {
            FrameLanes::HeldTree t;
            TakeNodes(r, t);
            t.root = std::move(r.rootHold);
            if (!t.Empty() && FrameLanes::HeldListOn()) FrameLanes::DeferRelease(std::move(t));
            for (auto& b : r.bone) b = Out{};
            for (auto& g : r.ring) g = Out{};
            for (auto& g : r.gen) g = Out{};
            r.genArmed = false;
        }

        std::string HeldIn3DText(const Rig& r) {
            RE::NiAVObject* root = r.rootHold.get();
            if (!root) return std::string();
            std::unordered_set<const RE::NiAVObject*> tree;
            int budget = 20000;
            std::function<void(RE::NiAVObject*, int)> walk = [&](RE::NiAVObject* o, int d) {
                if (!o || d > 64 || --budget < 0) return;
                tree.insert(o);
                if (auto* nd = o->AsNode()) {
                    auto& ch = nd->GetChildren();
                    for (std::uint32_t i = 0; i < KidsEnd(ch); ++i) walk(ch[i].get(), d + 1);
                }
            };
            walk(root, 0);
            int held = 0, in = 0;
            for (int k = 0; k < kN; ++k) {
                const RE::NiAVObject* nd = r.bone[k].node.get();
                if (!nd) continue;
                ++held;
                in += tree.count(nd) ? 1 : 0;
            }
            if (!held) return std::string();
            return fmt::format(" | (B107) her 3D holds {} of the {} PPB bones her rig held, at this DOWN (before the give-back){}", in, held,
                               budget < 0 ? " (her 3D walk hit its 20000-node budget)" : "");
        }
        void Teardown(Rig& r, bool a_touch, const char* a_why) {
            const bool was = r.home != 0;
            auto*      a   = RE::TESForm::LookupByID<RE::Actor>(r.id);
            NodesRest(r, a);
            BodiesOut(r, a_touch);
            SlotOff(r);
            GiveBack(r);
            if (was)
                logger::info("HPELV DOWN {:08X} '{}': {} - her bones back at their rest, her openings back to Orifice / CBPC / FSMP{}{}", r.id, r.name, a_why ? a_why : "?",
                             a_touch ? "" : " (her PCW was not touched: its bodies left, never stepped again by us)", HeldIn3DText(r));
            ReleaseRoot(r);
            r.home       = 0;
            r.priv       = nullptr;
            r.mask       = 0;
            r.lastOk     = false;
            r.needReseat = true;
            r.open[0] = r.open[1] = 0.f;
            for (int k = 0; k < kN; ++k) { r.touchWas[k] = r.stopWas[k] = false; r.penMaxT[k] = r.offMaxT[k] = 0.f; for (float& v : r.off[k]) v = 0.f; }
            r.saidWhy.clear();
            r.wornCheck = false;
        }
        void ReleaseAll(const char* a_why, bool a_touch) {
            for (auto& r : g_rigs) Teardown(*r, a_touch && r->home, a_why);
            g_rigs.clear();
            g_any.store(false, std::memory_order_relaxed);
        }

        static_assert(PpbPelvis::HoleRule::kBodies == R::kBodies && PpbPelvis::HoleRule::kClit == 10 && PpbPelvis::HoleRule::kFirstEnt == R::kFirstEntrance &&
                          PpbPelvis::HoleRule::kFirstRim == R::kFirstRim && PpbPelvis::HoleRule::kFirstAnEnt == R::kFirstAnalEnt,
                      "HoleRule's body order is PelvisRule's");
        int  HoleRide() { return PpbPelvis::HoleRule::ModeOf(T().pelvHavokHoleRide); }
        void HoleApply(Rig& r, float a_vEA[4][3], float a_vEB[4][3], float a_vDA[4][3], float a_vDB[4][3], float a_aEA[4][3], float a_aEB[4][3], float a_aDA[4][3],
                       float a_aDB[4][3]) {
            namespace HR = PpbPelvis::HoleRule;
            r.holeKey  = HoleRide();
            r.holeSig  = 0;
            r.holeMiss = false;
            r.holeOn   = false;
            for (float& v : r.holeV) v = 0.f;
            if (!r.holeKey) return;
            auto no = [&](const std::string& a_why) {
                logger::info("HPELV HOLE {:08X} '{}' NOT MEASURED - {} -> B105 placement (pelvHavokHoleRide {})", r.id, r.name, a_why, r.holeKey);
            };
            GrabDiag::HoleView hv;
            if (!GrabDiag::HoleOf(r.id, hv) || !hv.hole) return no(hv.why);
            const HR::Hole& h = *hv.hole;
            r.holeSig  = h.sig;
            r.holeMiss = h.check == 2;
            if (!r.fitted) return no(fmt::format("her drawn body is no topology of the orifice map (her disk record's body file is {})", h.tag));
            if (std::strncmp(h.tag, r.fitTag, sizeof h.tag) != 0)
                return no(fmt::format("her disk record's body file is {}, her drawn skin {} (another body drawn)", h.tag, r.fitTag));
            if (h.check == 2) return no(fmt::format("her live skin does not agree with her disk record at her hole (max {:.3f} u: HPELV HOLE CHECK MISS)", h.checkMax));

            r.frontOk = h.frontN > 0;
            if (r.frontOk) std::memcpy(r.frontN, h.frontNH, sizeof r.frontN);
            r.frontWhy = r.frontOk ? std::string() : (h.frontWhy.empty() ? std::string("her disk record holds no normal") : h.frontWhy);
            HR::FitOut  o;
            HR::InnerIn inn;
            if (r.inner) {
                for (int i = 0; i < R::kInner; ++i) inn.body[i] = R::kInnerBody[i];
                inn.n   = R::kInner;
                inn.fit = r.innerFitKey != 0;
            }
            if (!HR::Fit(h, r.A, r.B, r.rad, r.holeKey, o, r.inner ? &inn : nullptr)) return no("the fit refused her hole: " + o.why);
            for (int k = 0; k < kN; ++k)
                for (int j = 0; j < 3; ++j) { r.A[k][j] += o.mv[k][j]; r.B[k][j] += o.mv[k][j]; r.C[k][j] += o.mv[k][j]; }
            for (int i = 0; i < 4; ++i)
                for (int j = 0; j < 3; ++j) {
                    a_vEA[i][j] += o.vagD[j]; a_vEB[i][j] += o.vagD[j]; a_vDA[i][j] += o.vagD[j]; a_vDB[i][j] += o.vagD[j];
                    a_aEA[i][j] += o.anD[j];  a_aEB[i][j] += o.anD[j];  a_aDA[i][j] += o.anD[j];  a_aDB[i][j] += o.anD[j];
                }
            std::memcpy(r.holeV, o.vagD, sizeof r.holeV);
            r.holeOn = true;
            if (r.inner) {
                r.slit.ok = o.slitOk;
                r.slit.cx = o.slitCx;
                r.slit.y0 = o.slitY0;
                r.slit.y1 = o.slitY1;
                for (int s = 0; s < 2; ++s) { r.roomOk[s] = o.roomOk[s]; r.room[s] = o.room[s]; }
                r.innerFitN = r.innerRideN = 0;
                std::string per;
                for (int i = 0; i < R::kInner; ++i) {
                    const int b = R::kInnerBody[i];
                    ++(o.innerFitted[b] ? r.innerFitN : r.innerRideN);
                    per += fmt::format("{}{} {} pts {:+.2f} -> {:+.2f}{}", i ? ", " : "", R::kInnerName[i], o.innerN[b], o.innerG0[b], o.innerG1[b], o.innerFitted[b] ? "" : " (rides)");
                }
                r.innerFitWhy = o.innerWhy;
                logger::info("HPELV HOLE INNER {:08X} '{}' ({}): (B107) his inner ring on her canal entrance ({} pts) - rides ({:+.2f} {:+.2f} {:+.2f}) u{} | fitted {} / ridden {} "
                             "(pelvHavokInnerFit {}): each capsule's points + its surface-to-slot gap after the ride -> after the fit (median, - = inside her slot): {} | her slit {} | "
                             "her room beside her slot (her rim's |x| - her slot's, medians from its centre): L {} / R {}",
                             r.id, r.name, h.tag, h.entF.size() / 3, o.vagD[0], o.vagD[1], o.vagD[2], o.innerWhy.empty() ? std::string() : " | " + o.innerWhy, r.innerFitN,
                             r.innerRideN, r.innerFitKey, per,
                             o.slitOk ? fmt::format("x {:+.2f}, y {:+.2f} .. {:+.2f} (her pelvis frame)", o.slitCx, o.slitY0, o.slitY1) : std::string("NOT MEASURED"),
                             o.roomOk[0] ? fmt::format("{:.2f} u ({} rim / {} slot pts)", o.room[0], o.nRoomLE[0], o.nRoomCE[0]) : fmt::format("NOT MEASURED ({:+.2f}; {} rim / {} slot pts)", o.room[0], o.nRoomLE[0], o.nRoomCE[0]),
                             o.roomOk[1] ? fmt::format("{:.2f} u ({} rim / {} slot pts)", o.room[1], o.nRoomLE[1], o.nRoomCE[1]) : fmt::format("NOT MEASURED ({:+.2f}; {} rim / {} slot pts)", o.room[1], o.nRoomLE[1], o.nRoomCE[1]));
            }
            static constexpr const char* kShort[kN] = { "L1", "L2", "L3", "L4", "L5", "R1", "R2", "R3", "R4", "R5", "C", "EF", "ER", "EB", "EL",
                                                        "AnR1", "AnR2", "AnR3", "AnR4", "AnR5", "AnR6", "AnEF", "AnER", "AnEB", "AnEL", "IL1", "IL2", "IR1", "IR2" };
            auto len = [](const float v[3]) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); };
            std::string lab;
            for (int k = 0; k <= HR::kClit; ++k) {
                const char* how = k == HR::kClit ? (r.holeKey >= 2 ? (o.fitted[k] ? " ride + fit" : " ride (its fit did not land)") : " ride")
                                                 : (o.fitted[k] ? "" : " RIDE ONLY (its fit did not land)");
                lab += fmt::format("{}{} {:.2f}{} (gap {:+.2f} -> {:+.2f}{})", k ? ", " : "", kShort[k], len(o.mv[k]), how, o.g0[k], o.gAfter[k],
                                   o.n[k] ? fmt::format(", {} pts", o.n[k]) : std::string(", no stretch: the rim's mean"));
            }
            std::string rim;
            for (int k = HR::kFirstRim; k < HR::kFirstRim + 6; ++k) rim += fmt::format("{}{} {:.2f}", k > HR::kFirstRim ? " " : "", kShort[k], len(o.mv[k]));
            logger::info("HPELV HOLE {:08X} '{}' ({}): her hole from her disk record ({} RaceMenu value(s) on it) | rim {} pts: width {:.2f} -> {:.2f} u, length {:.2f} -> {:.2f} u, "
                         "centre ({:.2f} {:.2f} {:.2f}) -> ({:.2f} {:.2f} {:.2f}) (her pelvis frame) | each move (u) + its surface-to-edge gap B105 -> now (median, - = inside her hole): "
                         "{} | vaginal set {:.2f} u ({:+.2f} {:+.2f} {:+.2f}) = {} | anal rim {} | anal set {:.2f} u ({:+.2f} {:+.2f} {:+.2f}) = her anus' mean ({} pts) | live check {} | "
                         "her values (read only): {} | pelvHavokHoleRide {}: {}",
                         r.id, r.name, h.tag, h.nVals, h.rimF.size() / 3, o.wF, o.wH, o.lF, o.lH, o.cF[0], o.cF[1], o.cF[2], o.cH[0], o.cH[1], o.cH[2], lab, len(o.vagD),
                         o.vagD[0], o.vagD[1], o.vagD[2],
                         o.entUsed ? fmt::format("her canal entrance ({} pts)", o.nEnt) : "her rim's mean (canal entrance not read: " + h.entWhy + ")", rim, len(o.anD),
                         o.anD[0], o.anD[1], o.anD[2], h.anF.size() / 3,
                         h.check == 1 ? fmt::format("AGREES ({:.3f} u)", h.checkMax) : std::string("not compared yet (her live skin is compared when she stands naked)"),
                         h.vals.empty() ? std::string("none (her body as built: only the 0.05 u rule moves her labia)") : h.vals, r.holeKey,
                         r.holeKey >= 2 ? "the labia + the clitoris fitted" : "the labia fitted, the clitoris rides");
        }

        std::string B107Build(const Rig& r, int a_nInner) {
            std::string s;
            auto rm = [&](int a_s) { return r.roomOk[a_s] ? fmt::format("{:.2f} u", r.room[a_s]) : std::string("NOT MEASURED"); };
            if (r.inner)
                s += fmt::format(" | (B107) THE INNER RING (pelvHavokInner 1): his PPB_3BA_AV_V3 {} capsules on her canal entrance (r {:.2f} u, PPB's own bodies: nothing published changes), "
                                 "fitted {} / ridden {} (pelvHavokInnerFit {}){} | her room beside her slot L {} / R {} | her slit {} | their windows: out {:.2f} u {}, in {:.2f}, sideways "
                                 "+-{:.2f}, along +-{:.2f} | ties: his ring of 8 (L1-L2-L3-L4-R4-R3-R2-R1) | GT ring off | HPELV DEPTH's mouth = inner L3 / L4 / R3 / R4, the axis her "
                                 "halfway -> deep rings",
                                 a_nInner, R::kInnerR[0], r.innerFitN, r.innerRideN, r.innerFitKey, r.innerFitWhy.empty() ? std::string() : " - " + r.innerFitWhy, rm(0), rm(1),
                                 r.slit.ok ? fmt::format("x {:+.2f}, y {:+.2f} .. {:+.2f}", r.slit.cx, r.slit.y0, r.slit.y1) : std::string("NOT MEASURED"), r.wk.entOut,
                                 r.slit.ok ? "from her slit's centre line (the slot rule)" : "radial (her slit NOT MEASURED: the radial rule)", r.wk.inU, r.wk.sideU, r.wk.alongU);
            else if (r.innerKey)
                s += " | (B107) " + r.innerWhy;
            if (r.frontPush)
                s += fmt::format(" | (B108) THE FRONT PUSH (pelvHavokFrontPush 1): {}her front labia L1 / R1 (up to {:.1f} u){} move WITH a finger / hand / object pushed toward her clitoris instead of "
                                 "round it; your shaft opens her as in B107",
                                 r.inner ? fmt::format("{} of 2 inner front bodies turned straight forward, ", r.frontTurned) : std::string(), R::kFrontRoomU,
                                 r.inner ? fmt::format(" + inner L1 / R1 (up to {:.1f} u)", r.win[25].hi[0]) : std::string());
            if (OwnSideOn())
                s += fmt::format(" | (B109) HER OWN SIDE (pelvHavokOwnSide 1, live): a capsule pushed inward in front of your finger or shaft{} is carried round it to its own side once its end is inside (HPELV SIDE)",
                                 SideHeldOn() ? " or (B110, pelvHavokSideHeld 1, live) what you hold or your HIGGS hand when small enough" : "");
            if (HoleFirstOn()) {
                int nl = 0, nr = 0;
                for (int k = 0; k < kN; ++k)
                    if (r.carry[k].n) ++(r.grp[k] == R::kGLabia ? nl : nr);
                s += fmt::format(" | (B107) THE TWO-STAGE RULE (pelvHavokHoleFirst 1, live): {} labia carried by his inner ring past her room ({}), {} anal rim bodies by her anal "
                                 "entrance (room 0) - a target only (one way: never a push, the inner ring never pulled)",
                                 nl, r.inner ? (r.roomOk[0] || r.roomOk[1] ? fmt::format("L {} / R {}", rm(0), rm(1)) : std::string("NOT MEASURED: the labia are not carried"))
                                             : std::string("B106's bars: the labia are not carried"),
                                 nr);
            }
            return s;
        }

        constexpr float kMenPelvisBindZ = 68.9113f;
        bool BuildMen(Rig& r, RE::Actor* a, const CD::FamilyDesc* f, bool a_rigHost, std::string& a_why, bool& a_hard) {
            namespace Mn = PpbPelvis::Men;
            static_assert(Mn::kBones == R::kGenital, "his 4 anus bones ride the rig's 4 genital slots");
            a_hard = false;
            r.men  = true;
            const auto t0 = std::chrono::steady_clock::now();
            if (!f || !AdultMan(a) || !GateOk(a)) { a_why = "MEN: not an adult NPC man (human, Argonian or Khajiit) PPB covers (pelvHavokMen 0, or the age gate)"; a_hard = true; return false; }
            RE::NiAVObject* root = a->Get3D(false);
            if (!root || root != r.root3D) { a_why = "MEN: his 3D is not the one first seen"; return false; }
            RE::NiAVObject* pel = root->GetObjectByName(RE::BSFixedString(kPelvisNode));
            if (!pel) { a_why = "MEN: his 3D has no NPC Pelvis [Pelv]"; a_hard = true; return false; }
            if (DressGate::TouchDark(a, DressGate::kAnal)) { a_why = "MEN: he is dressed over it (his dress gate closes his anal opening) - tried again when he undresses"; return false; }

            r.innerKey    = InnerOn() ? 1 : 0;
            r.innerFitKey = InnerFitOn() ? 1 : 0;
            r.inner       = false;
            r.barNodes    = false;
            r.innerWhy    = "a man: no inner ring";
            R::GroupsOf(false, r.grp);
            for (int k = 0; k < kN; ++k) { r.hgrp[k] = R::kHoldGroupOf[k]; r.nm[k] = R::BoneNameOf(k, false); }
            r.slit = R::Slit{};
            r.roomOk[0] = r.roomOk[1] = false;
            r.room[0] = r.room[1] = 0.f;
            r.innerFitN = r.innerRideN = 0;
            r.innerFitWhy.clear();
            r.frontOk  = false;
            r.frontWhy = "a man: no front";
            for (float& v : r.frontN) v = 0.f;
            r.fitted = false;
            std::memset(r.fitTag, 0, sizeof r.fitTag);
            for (int j = 0; j < 3; ++j) r.fitV[j] = r.fitA[j] = r.holeV[j] = 0.f;
            r.holeKey = HoleRide();
            {
                bool miss = false;
                r.holeSig  = GrabDiag::HoleSigOf(r.id, &miss);
                r.holeMiss = miss;
            }
            r.holeOn = false;
            const std::uint32_t want = SetMask() & Mn::kMask;

            r.menGeo[0] = r.menGeo[1] = nullptr;
            r.menPts[0] = r.menPts[1] = 0;
            RE::NiAVObject* bone[Mn::kBones]{};
            int             listed[2]{};
            {
                int budget = 20000;
                std::function<void(RE::NiAVObject*, int)> walk = [&](RE::NiAVObject* o, int d) {
                    if (!o || d > 64 || --budget < 0) return;
                    if (auto* g = o->AsGeometry()) {
                        const char* nm = o->name.c_str();
                        const int   s  = !nm ? -1 : (std::strcmp(nm, Mn::kPad) == 0 ? 0 : (std::strcmp(nm, Mn::kCanal) == 0 ? 1 : -1));
                        if (s < 0 || r.menGeo[s]) return;
                        auto& gr = g->GetGeometryRuntimeData();
                        auto* si = gr.skinInstance.get();
                        auto* sd = si ? si->skinData.get() : nullptr;
                        if (!si || !sd || !si->bones || !gr.shaderProperty.get() || sd->bones == 0 || sd->bones > 1024) return;
                        int n = 0;
                        for (std::uint32_t q = 0; q < sd->bones; ++q) {
                            RE::NiAVObject* bn  = si->bones[q];
                            const char*     bnm = bn ? bn->name.c_str() : nullptr;
                            if (!bnm) continue;
                            for (int i = 0; i < Mn::kBones; ++i)
                                if (std::strcmp(R::PlainName(bnm), Mn::kBoneName[i]) == 0) { ++n; if (!bone[i]) bone[i] = bn; }
                        }
                        listed[s]   = n;
                        r.menGeo[s] = g;
                        return;
                    }
                    if (auto* nd = o->AsNode()) {
                        auto& ch = nd->GetChildren();
                        for (std::uint32_t i = 0; i < KidsEnd(ch); ++i) walk(ch[i].get(), d + 1);
                    }
                };
                walk(root, 0);
            }
            if (!r.menGeo[0] || !r.menGeo[1]) {
                a_why = fmt::format("MEN: his drawn body carries {} - not Anatomica's body (BodySlide 'Anatomica - HIMBO SOS HP Phys CBPC' not built for him, or his armour's body is drawn)",
                                    !r.menGeo[0] && !r.menGeo[1] ? std::string("neither '3BA_AnusRim' nor '3BA_Anus'") : fmt::format("no '{}'", r.menGeo[0] ? Mn::kCanal : Mn::kPad));
                return false;
            }
            for (int i = 0; i < Mn::kBones; ++i)
                if (!bone[i] || !bone[i]->parent) { a_why = fmt::format("MEN: his drawn pad / canal list {} / {} of his 4 anus bones - '{}' is not on him", listed[0], listed[1], Mn::kBoneName[i]); return false; }

            std::vector<float> pts[2];
            for (int s = 0; s < 2; ++s) {
                int         one = 0, cnt = 0;
                float       p0[1][3]{};
                std::string why, nm;
                if (PpbBreast::SkinMesh::ReadVertsList(root, r.menGeo[s], &one, 1, p0, &why, &nm, &cnt) != 1 || cnt < 100 || cnt > 65535) {
                    a_why = fmt::format("MEN: his '{}' could not be read ({}; {} points)", s ? Mn::kCanal : Mn::kPad, why.empty() ? std::string("too few points") : why, cnt);
                    return false;
                }
                std::vector<int> idx(static_cast<std::size_t>(cnt));
                for (int i = 0; i < cnt; ++i) idx[static_cast<std::size_t>(i)] = i;
                pts[s].assign(static_cast<std::size_t>(cnt) * 3u, 0.f);
                const int got = PpbBreast::SkinMesh::ReadVertsList(root, r.menGeo[s], idx.data(), cnt, reinterpret_cast<float(*)[3]>(pts[s].data()), &why, nullptr, nullptr);
                if (got != cnt) { a_why = fmt::format("MEN: his '{}': {} of {} points read ({})", s ? Mn::kCanal : Mn::kPad, got, cnt, why); return false; }
                for (int i = 0; i < cnt; ++i) pts[s][3u * static_cast<std::size_t>(i) + 2u] -= kMenPelvisBindZ;
                r.menPts[s] = cnt;
            }
            const Mn::Hole h = Mn::FindHole(reinterpret_cast<const float(*)[3]>(pts[0].data()), r.menPts[0], reinterpret_cast<const float(*)[3]>(pts[1].data()), r.menPts[1]);
            if (!h.ok) { a_why = fmt::format("MEN: his hole was not found on his drawn body ({})", h.why); return false; }

            {
                const float into = h.x[1] * 0.749f + h.x[2] * 0.662f;
                if (!(std::fabs(h.c[0]) < 3.f) || !(h.c[1] > -12.f && h.c[1] < 2.f) || !(h.c[2] > -14.f && h.c[2] < 2.f) || !(into > 0.5f)) {
                    a_why = fmt::format("MEN: the hole found ({:.2f} {:.2f} {:.2f}, into him {:.2f} {:.2f} {:.2f}) is not where a man's anus can be in his pelvis frame - the read is not his bind: refused",
                                        h.c[0], h.c[1], h.c[2], h.x[0], h.x[1], h.x[2]);
                    a_hard = true;
                    return false;
                }
            }
            r.menHole = h;

            for (int k = 0; k < kN; ++k) {
                for (int j = 0; j < 3; ++j) r.A[k][j] = r.B[k][j] = r.C[k][j] = 0.f;
                r.rad[k] = 0.f;
            }
            for (int i = 0; i < 10; ++i) {
                const int k = R::kFirstRim + i;
                Mn::ToPelvis(h, Mn::kRoot[i], h.r, r.A[k]);
                Mn::ToPelvis(h, Mn::kTip[i], h.r, r.B[k]);
                r.rad[k] = Mn::Radius(i);
                for (int j = 0; j < 3; ++j) r.C[k][j] = 0.5f * (r.A[k][j] + r.B[k][j]);
            }
            std::memcpy(r.B0, r.B, sizeof r.B);
            float eA[4][3], eB[4][3], dA[4][3], dB[4][3];
            for (int i = 0; i < 4; ++i) {
                std::memcpy(eA[i], r.A[R::kFirstAnalEnt + i], sizeof eA[i]);
                std::memcpy(eB[i], r.B[R::kFirstAnalEnt + i], sizeof eB[i]);
                Mn::ToPelvis(h, Mn::kDeepA[i], h.r, dA[i]);
                Mn::ToPelvis(h, Mn::kDeepB[i], h.r, dB[i]);
            }
            {
                R::Axes x;
                float   dc[3];
                R::RingCentre(eA, eB, 4, x.anaO);
                R::RingCentre(dA, dB, 4, dc);
                for (int j = 0; j < 3; ++j) x.anaX[j] = dc[j] - x.anaO[j];
                if (!R::Norm3(x.anaX)) { a_why = "MEN: his canal axis has no length"; a_hard = true; return false; }
                for (int j = 0; j < 3; ++j) {
                    x.rimC[j] = 0.f;
                    for (int i = 0; i < 6; ++i) x.rimC[j] += r.B[R::kFirstRim + i][j] / 6.f;
                    x.vagO[j] = x.anaO[j] + 500.f * h.front[j];
                    x.vagX[j] = x.anaX[j];
                }
                r.axes = x;
            }
            {
                float A2[2][4][3], B2[2][4][3], rr[2][4];
                std::memcpy(A2[0], eA, sizeof A2[0]);
                std::memcpy(B2[0], eB, sizeof B2[0]);
                std::memcpy(A2[1], dA, sizeof A2[1]);
                std::memcpy(B2[1], dB, sizeof B2[1]);
                for (int i = 0; i < 4; ++i) { rr[0][i] = Mn::kEntR; rr[1][i] = Mn::kDeepR; }
                r.canalOk[0] = false;
                r.canalOk[1] = R::MakeCanal(r.axes.anaO, r.axes.anaX, 2, A2, B2, rr, r.canal[1]);
                TouchForget(r);
                TouchRing(r, 2, A2[1], B2[1], rr[1]);
                for (int c = 0; c < 2; ++c)
                    for (int q = 0; q < 2; ++q) {
                        r.depLvlNow[c][q] = r.depLvlMax[c][q] = 0;
                        r.depNow[c][q] = r.depMax[c][q] = 0.f;
                        r.depWhoNow[c][q] = r.depWhoMax[c][q] = -1;
                    }
            }
            r.wk = WinKeysNow();
            for (int k = 0; k < kN; ++k)
                if (((want >> k) & 1u) && !R::MakeWindowG(r.grp[k], r.A[k], r.B[k], r.axes, r.wk, nullptr, r.win[k])) {
                    a_why = fmt::format("MEN: the window of {} has no direction", r.nm[k]);
                    a_hard = true;
                    return false;
                }
            R::CarryPairs(r.win, r.B, want, r.grp, r.carry);
            r.frontPush   = FrontPushOn() ? 1 : 0;
            r.rest.frames = 0;
            r.frontTurned = 0;
            for (auto& q : r.push) q = R::FrontPush{};
            r.pushOn = r.pushSaid = false;
            r.pushFrames = 0;
            r.pushMaxE = r.pushMaxW = 0.f;
            r.sideOns = r.sideAgains = r.sideDones = r.sideLefts = r.sideFrames = r.sideInWay = 0;
            r.sideSumS = r.sideMaxS = 0.f;
            r.roomFrames = 0;
            r.roomMaxW   = 0.f;
            void* w = nullptr;
            float org[3]{};
            bool  st = false;
            const int home = HomeNow(r.id, a_rigHost, &w, org, &st);
            if (!home) { a_why = "NO PCW HOME - MEN: his Havok shaft does not stand (no rigs' PCW of his): his opening is built when it stands"; return false; }
            if (g_img != 1) { a_why = "MEN: the lips' image check refused Havok bodies this session"; a_hard = true; return false; }

            r.pelvis.reset(pel);
            r.gtRing    = 0;
            r.gtRingKey = GtRing();
            r.ringStop  = false;
            r.noMesh    = false;
            r.bySkin    = BindBySkin();
            {
                RE::NiPointer<RE::NiAVObject> pk = r.pelvis;
                DropNodes(r);
                r.pelvis = std::move(pk);
            }
            for (auto& q : r.bone) q = Out{};
            for (auto& q : r.ring) q = Out{};
            for (auto& q : r.gen) q = Out{};
            for (auto& v : r.vb) v.reset();
            r.vbSeen = r.vbMoving = false;
            r.bonesFound = r.bonesSkinned = r.ringsFound = r.ringsSkinned = r.restOff = 0;
            r.restOffMax = 0.f;
            r.offPelvis  = 0;
            r.bodyGeo    = r.menGeo[0];

            float Rp[9], tp[3], sp = 1.f;
            if (!PelvisNow(r, Rp, tp, &sp)) { a_why = "her pelvis' transform is not a number"; DropNodes(r); return false; }
            if (!PW::ThreadHasHavokHeap()) { a_why = "this thread has no Havok heap (the listener's add may allocate)"; DropNodes(r); return false; }
            const int slot = AllocSlot();
            if (slot < 0) { a_why = fmt::format("{} Havok pelvis rigs stand already", R::kSlots); DropNodes(r); return false; }
            ListenersInit();
            r.rootHold.reset(root);
            r.slot     = slot;
            r.home     = home;
            r.priv     = w;
            std::memcpy(r.org, org, sizeof org);
            r.sBuild   = sp;
            r.tieK     = TieK();
            r.mass     = Mass();
            r.quality  = Quality();
            r.setBuilt = static_cast<std::uint32_t>(std::isfinite(T().pelvHavokSet) ? T().pelvHavokSet : 31.f);
            r.mask     = 0;
            const std::uint32_t owner = WordOfBody(GrabDiag::SlotBodyRaw(a, 11, false)) >> 16;
            std::uint32_t       hands = 0;
            for (int lf = 0; lf < 2; ++lf) {
                const std::uint32_t hw = WordOfBody(GrabDiag::SlotBodyRaw(a, 0, lf != 0));
                if (hw) hands |= 1u << ((hw >> 8) & 0x1Fu);
            }
            r.dark = (DressGate::TouchDark(a, DressGate::kVaginal) ? 1u : 0u) | (DressGate::TouchDark(a, DressGate::kAnal) ? 2u : 0u);
            g_owner[slot].store(owner, std::memory_order_relaxed);
            g_hands[slot].store(hands, std::memory_order_relaxed);
            g_host[slot].store(home == 3, std::memory_order_relaxed);
            g_dark[slot].store(r.dark, std::memory_order_relaxed);
            g_shaftLive[slot].store(false, std::memory_order_relaxed);
            for (int k = 0; k < kN; ++k) {
                g_touch[slot][k].store(0, std::memory_order_relaxed);
                g_pen[slot][k].store(0, std::memory_order_relaxed);
                g_other[slot][k].store(0, std::memory_order_relaxed);
            }
            g_any.store(true, std::memory_order_relaxed);
            g_live[slot].store(true, std::memory_order_release);
            float qP[4];
            E::QuatFromRot(Rp, qP);
            const float zero3[3]{};
            float Pa[3];
            ToHome(Rp, tp, sp, r.org, zero3, Pa);
            std::string fail;
            int         q = -128;

            {
                E::BodyDesc ad;
                std::memcpy(ad.posM, Pa, sizeof Pa);
                std::memcpy(ad.quat, qP, sizeof qP);
                ad.customEnds         = true;
                ad.endA[0]            = -0.0005f;
                ad.endB[0]            = 0.0005f;
                ad.radiusM            = 0.001f;
                ad.massKg             = 1.f;
                ad.inertiaIsoKgM2     = 0.01f;
                ad.gravityFactor      = 0.f;
                ad.friction           = 0.f;
                ad.restitution        = 0.f;
                ad.maxLinearVelocity  = 200.f;
                ad.maxAngularVelocity = 500.f;
                ad.keyframed          = true;
                ad.filterInfo         = R::Word(slot, R::kAnchorBody);
                void* const ab        = E::CreateCapsuleBodyDetached(ad);
                if (!ab || !E::HkOf(ab)) fail = "her anchor could not be made";
                else if (!E::AddBodyToHkpWorld(r.priv, ab)) fail = "her PCW refused her anchor";
                else r.anchor = ab;
            }
            const float sm = sp * kU2M;
            for (int k = 0; k < kN && fail.empty(); ++k) {
                if (!((want >> k) & 1u)) continue;
                float Pk[3];
                ToHome(Rp, tp, sp, r.org, r.C[k], Pk);
                E::BodyDesc d;
                std::memcpy(d.posM, Pk, sizeof Pk);
                std::memcpy(d.quat, qP, sizeof qP);
                d.customEnds = true;
                for (int j = 0; j < 3; ++j) { d.endA[j] = (r.A[k][j] - r.C[k][j]) * sm; d.endB[j] = (r.B[k][j] - r.C[k][j]) * sm; }
                const float rm       = r.rad[k] * sm;
                d.radiusM            = rm;
                d.massKg             = r.mass;
                d.inertiaIsoKgM2     = (std::max)(0.4f * d.massKg * rm * rm * 100.f, 1e-7f);
                d.comAtOrigin        = true;
                d.gravityFactor      = 0.f;
                d.linearDamping      = 0.f;
                d.angularDamping     = 0.f;
                d.friction           = 0.f;
                d.restitution        = 0.f;
                d.maxLinearVelocity  = 20.f;
                d.maxAngularVelocity = 60.f;
                d.filterInfo         = R::Word(slot, k);
                void* const lb       = E::CreateCapsuleBodyDetached(d);
                void* const hk       = lb ? E::HkOf(lb) : nullptr;
                if (!hk) { fail = fmt::format("{}'s body could not be made", r.nm[k]); break; }
                if (!E::SetQualityByte(hk, r.quality)) { fail = fmt::format("{}'s quality did not read back {} before its add", r.nm[k], r.quality); break; }
                const int keys = E::ContactKeysOf(hk);
                if (!E::SetContactReport(hk, 0, static_cast<std::uint8_t>(keys < 0 ? 0 : keys))) { fail = fmt::format("{}'s contact report could not be written", r.nm[k]); break; }
                if (!E::AddBodyToHkpWorld(r.priv, lb)) { fail = fmt::format("her PCW refused {}'s body", r.nm[k]); break; }
                r.body[k] = lb;
                r.mask |= 1u << k;
                q = E::QualityByte(hk);
                if (q != r.quality) { fail = fmt::format("{}'s quality reads {} after its add ({} asked)", r.nm[k], q, r.quality); break; }
                g_lis[slot][k].grp = static_cast<std::uint32_t>(r.grp[k]);
                std::string lw;
                if (!AddListener(hk, &g_lis[slot][k], lw)) { fail = fmt::format("{}'s contact listener: {}", R::kBone[k], lw); break; }

                E::SlideBoxDesc sb;
                for (int i = 0; i < 3; ++i) {
                    sb.pivotPiece[i]  = r.B[k][i] * sm;
                    sb.pivotParent[i] = (r.B[k][i] - r.C[k][i]) * sm;
                    for (int j = 0; j < 3; ++j) sb.axPiece[i][j] = sb.axParent[i][j] = r.win[k].ax[i][j];
                    sb.lo[i] = r.win[k].lo[i] * sm;
                    sb.hi[i] = r.win[k].hi[i] * sm;
                }
                std::string why;
                void*       sdata = nullptr;
                void* const jw    = E::MakeSlideBoxEx(E::HkOf(r.anchor), hk, sb, R::GroupOf(slot, k), &why, &sdata);
                if (!jw || !E::AddJointToHkpWorld(r.priv, jw, lb, r.anchor)) { fail = fmt::format("{}'s window was refused ({})", r.nm[k], why); break; }
                r.sd[k] = sdata;
                R::HoldInit(r.hold[k], r.win[k]);
            }

            for (int i = 0; i < R::kTies + (r.inner ? R::kTiesInner : 0) && fail.empty() && r.tieK > 0.f; ++i) {
                if (r.inner && i < R::kTies && R::TieOfBars(i)) continue;
                const int ka = i < R::kTies ? R::kTieA[i] : R::kTieInA[i - R::kTies], kb = i < R::kTies ? R::kTieB[i] : R::kTieInB[i - R::kTies];
                if (!r.body[ka] || !r.body[kb]) continue;
                const float zero[3]{};
                float       pb[3];
                for (int j = 0; j < 3; ++j) pb[j] = (r.C[ka][j] - r.C[kb][j]) * sm;
                E::TieInfo  ti;
                std::string why;
                void* const jw = E::MakeTie(E::HkOf(r.body[ka]), E::HkOf(r.body[kb]), zero, pb, r.tieK, R::GroupOf(slot, ka), &ti, &why);
                if (!jw || !ti.ballSocket) { fail = fmt::format("the tie {}-{} was refused ({})", r.nm[ka], r.nm[kb], why.empty() ? "no data" : why); break; }
                if (!E::AddJointToHkpWorld(r.priv, jw, r.body[ka], r.body[kb])) { fail = fmt::format("her PCW refused the tie {}-{}", r.nm[ka], r.nm[kb]); break; }
                if (ka == R::kWallBody) r.wallTie[0] = ti.malleable;
                if (kb == R::kWallBody) r.wallTie[1] = ti.malleable;
                ++r.nTies;
            }
            if (!fail.empty() || !r.mask) {
                if (fail.empty()) fail = "pelvHavokSet builds no body (0)";
                BodiesOut(r, true);
                SlotOff(r);
                ReleaseRoot(r);
                r.home = 0;
                r.priv = nullptr;
                r.mask = 0;
                a_why  = "NOT WHOLE - " + fail + " - every body taken out before any step";
                a_hard = true;
                ++g_refusals;
                return false;
            }
            r.q = q;
            for (auto& v : r.VSold) v[0] = v[1] = v[2] = 0.f;
            for (float& v : r.WSold) v = 0.f;
            r.lastS      = sp;
            r.lastOk     = true;
            r.needReseat = false;
            r.statT0     = std::chrono::steady_clock::now();
            r.saidWhy.clear();
            r.foreignSaid = false;
            r.holdRefSaid = false;
            r.holdFrames = r.holdOns = r.holdOffs = r.holdWrites = r.holdFails = r.holdRefusedN = 0;
            r.holdUntouched = 0;
            for (auto& t : r.touchAt) t = {};
            for (float& v : r.lipOutMaxW) v = 0.f;
            r.teethMaxW = 0.f;
            r.teethA = r.teethB = -1;
            for (auto& b : r.bone) { b.wrote = b.foreign = false; }
            for (auto& g : r.ring) { g.wrote = g.foreign = false; }
            r.openSaid[0] = r.openSaid[1] = 0.f;
            r.open[0] = r.open[1] = 0.f;
            r.watchAt = g_frame + 30;

            for (int i = 0; i < Mn::kBones; ++i) {
                r.gen[i].node.reset(bone[i]);
                r.gen[i].rest    = bone[i]->local;
                r.gen[i].skinned = true;
            }
            r.menTurn   = Mn::Turn{};
            r.menOthers = r.menWrites = 0;
            r.menMaxW   = 0.f;
            r.genArmed = r.genSaid = false;
            r.genWrites = 0;
            r.genMaxW   = 0.f;
            r.genOk     = false;
            r.genWhy    = "a man: his 4 anus bones follow PPB's anal rim (HPELV MEN)";
            r.carryFrames = r.frontFrames = 0;
            r.carryMaxW   = 0.f;
            r.carryMaxK = r.carryBy = -1;
            for (float& v : r.frontRemW) v = 0.f;
            r.outSaid = false;
            r.backs   = 0;
            OtherBones(root, r.others);
            for (int k = 0; k < kN; ++k) { r.wlive[k] = r.win[k]; r.offP[k] = false; }
            ++g_builds;
            const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            int nRim = 0, nEnt = 0;
            for (int k = 0; k < kN; ++k)
                if ((r.mask >> k) & 1u) ++(r.grp[k] == R::kGRim ? nRim : nEnt);
            logger::info("HPELV MEN BUILD {:08X} '{}' ({}): (B111) his hole on his drawn body ('{}' {} pts + '{}' {} pts): at ({:.2f} {:.2f} {:.2f}) u in his pelvis frame, into him ({:.2f} {:.2f} {:.2f}), "
                         "ring {} pts, drawn open r {:.3f} u | {} Havok bodies - anal rim {} / anal entrance {} (pelvHavokSet {}), r {:.3f} / {:.3f} u x his pelvis scale {:.3f}, mass {:.2f} kg, quality {} | "
                         "windows: rim out {:.2f} / entrance out {:.2f} u, in {:.2f}, sideways +-{:.2f}, along +-{:.2f} | {} ring ties (strength {:.3f}) | his anal canal {} | home {} | his group {:04X} | "
                         "his dress gate: anal {} | his 4 anus bones ({} / {} / {} / {}) follow PPB's rim by the fixed mix (pelvis/MenRule.h): ONE writer for the four, another writer = PPB waits "
                         "(HPELV MEN OTHER) | no skin written, no CBPC / FSMP silence | built in {:.0f} us (his hole's search included)",
                         r.id, r.name, f->key ? f->key : "?", Mn::kPad, r.menPts[0], Mn::kCanal, r.menPts[1], h.c[0], h.c[1], h.c[2], h.x[0], h.x[1], h.x[2], h.ring, h.r,
                         std::popcount(r.mask), nRim, nEnt, r.setBuilt, Mn::kRimR, Mn::kEntR, r.lastS, r.mass, r.q, r.wk.rimOut, r.wk.aentOut, r.wk.inU, r.wk.sideU, r.wk.alongU,
                         r.nTies, r.tieK, r.canalOk[1] ? fmt::format("{:.2f} u deep (entrance ring + the deep ring: a sensor)", r.canal[1].end - r.canal[1].mouth) : std::string("NOT MADE (no HPELV DEPTH)"),
                         HomeText(r), g_owner[r.slot].load(std::memory_order_relaxed), (r.dark & 2u) ? "CLOSED" : "open", Mn::kBoneName[0], Mn::kBoneName[1], Mn::kBoneName[2], Mn::kBoneName[3], us);
            return true;
        }

        struct EarlyNo {
            bool        no{ false };
            std::string why;
        };
        EarlyNo AskEarly(Rig& r, RE::Actor* a, RE::NiAVObject* root, RE::NiAVObject* pel, bool a_rigHost, std::uint32_t want, bool a_keepText) {
            EarlyNo e;
            void*   w = nullptr;
            float   org[3]{};
            bool    st = false;
            if (!HomeNow(r.id, a_rigHost, &w, org, &st)) {
                e.no  = true;
                e.why = "NO PCW HOME (no breast PCW, no rigs' PCW): her openings stay on Orifice (the game world has no contact cap)";
                return e;
            }
            if (g_img != 1) return e;
            r.pelvis.reset(pel);
            r.gtRing    = GtRing();
            r.gtRingKey = r.gtRing;
            if (r.inner) r.gtRing = 0;
            r.ringStop = false;
            r.noMesh   = false;
            r.bySkin   = BindBySkin();
            FindNodes(r, root);
            int bars = 0, outs = 0;
            for (int i = 0; i < 4; ++i) bars += r.bone[R::kFirstEntrance + i].node && r.bone[R::kFirstEntrance + i].skinned ? 1 : 0;
            const bool stop = bars && r.gtRing > 0;
            for (int k = 0; k < kN; ++k) outs += ((want >> k) & 1u) && r.bone[k].node && r.bone[k].skinned ? 1 : 0;
            for (int i = 0; i < 4 && !stop; ++i) outs += ((want >> (R::kFirstEntrance + i)) & 1u) && r.ring[i].node && r.ring[i].skinned ? 1 : 0;
            if (!outs) {
                bool mesh = true;
                if (NoMeshOn()) {
                    const std::uint32_t dk0 = (DressGate::TouchDark(a, DressGate::kVaginal) ? 1u : 0u) | (DressGate::TouchDark(a, DressGate::kAnal) ? 2u : 0u);
                    mesh = !(dk0 != 3u && NoOpeningMesh(root));
                }
                if (mesh) {
                    e.no = true;
                    std::uint64_t key = 1469598103934665603ull;
                    for (std::uint64_t v : { static_cast<std::uint64_t>(r.bonesFound), static_cast<std::uint64_t>(r.bonesSkinned), static_cast<std::uint64_t>(r.ringsFound),
                                             static_cast<std::uint64_t>(r.ringsSkinned), static_cast<std::uint64_t>(r.inner ? 1 : 0), static_cast<std::uint64_t>(r.bySkin ? 1 : 0), r.wornSig })
                        key = (key ^ v) * 1099511628211ull;
                    if (key == 0) key = 1;
                    if (a_keepText && key == r.noSkinKey && r.saidWhy.rfind("her drawn skin is bound to none", 0) == 0) e.why = r.saidWhy;
                    else {
                        e.why = fmt::format("her drawn skin is bound to none of PPB's opening bones ({} of {} PPB_Vg* / PPB_An* nodes on her skeleton, {} skinned; GT ring {} of 4 found, {} "
                                            "skinned) - her body file is not in PPB's orifice set (OWNSKIN ORIFICE) or her skeleton is not PPB's: nothing is built (Orifice / CBPC / FSMP keep her)",
                                            r.bonesFound, r.inner ? kN : 25, r.bonesSkinned, r.ringsFound, r.ringsSkinned);
                        e.why += fmt::format(" | the binding: {} | {}", r.bySkin ? "her drawn skin's bone lists (pelvHavokBindBySkin 1)" : "B102's walk (pelvHavokBindBySkin 0)",
                                             Census(root, r.pelvis.get()));
                        r.noSkinKey = key;
                    }
                }
            }
            DropNodes(r);
            for (auto& b : r.bone) b = Out{};
            for (auto& g : r.ring) g = Out{};
            return e;
        }

        struct EarlyCmp {
            const Rig&         r;
            const std::string& why;
            const bool&        hard;
            EarlyNo            e;
            bool               on{ false };
            ~EarlyCmp() {
                if (!on) return;
                const bool no    = r.home == 0;
                const bool soft  = no && !hard && (why.rfind("NO PCW HOME", 0) == 0 || why.rfind("her drawn skin is bound to none", 0) == 0);
                const bool same  = e.no ? (soft && why == e.why) : !soft;
                std::uint64_t held = 0;
                for (const auto& b : r.bone) held += (no && b.node) ? 1u : 0u;
                for (const auto& g : r.ring) held += (no && g.node) ? 1u : 0u;
                PerfCut::Count(PerfCut::kSmall2, 1, same ? 0u : 1u, 0, 0, e.no ? 1u : 0u, 8u);
                PerfCut::Count(PerfCut::kSmall2, 1, (e.no && held) ? 1u : 0u, 0, 0, 0, 16u);
            }
        };

        bool Build(Rig& r, RE::Actor* a, const CD::FamilyDesc* f, bool a_rigHost, std::string& a_why, bool& a_hard) {
            if (f && PpbPelvis::Men::ManFamily(f->id)) return BuildMen(r, a, f, a_rigHost, a_why, a_hard);
            a_hard = false;
            const auto t0 = std::chrono::steady_clock::now();
            RE::NiAVObject* root = a->Get3D(false);
            if (!root || root != r.root3D) { a_why = "her 3D is not the one first seen"; return false; }
            RE::NiAVObject* pel = root->GetObjectByName(RE::BSFixedString(kPelvisNode));
            if (!pel) { a_why = "her 3D has no NPC Pelvis [Pelv]"; a_hard = true; return false; }

            r.innerKey    = InnerOn() ? 1 : 0;
            r.innerFitKey = InnerFitOn() ? 1 : 0;
            {
                const int nMap = PpbBreast::OwnSkin::OrificeBoneCount();
                r.inner        = r.innerKey != 0 && nMap >= kN;
                r.barNodes     = !r.inner && nMap >= kN;
                r.innerWhy     = !r.innerKey ? std::string("pelvHavokInner 0: B106's 4 entrance bars") + (r.barNodes ? " - each moves the inner-ring bones of its own side (B108: front L1 / R1, right "
                                                                                                                       "R2 / R3, back L4 / R4, left L2 / L3)" : "")
                               : r.inner     ? std::string()
                                             : fmt::format("pelvHavokInner 1 but the orifice map PPB loaded lists {} bones (a PPBORF4 map lists {}): her skeleton has no inner-ring node - "
                                                           "B106's 4 entrance bars", nMap, kN);
            }
            R::GroupsOf(r.inner, r.grp);
            for (int k = 0; k < kN; ++k) {
                r.hgrp[k] = r.inner ? R::kHoldGroupOfInner[k] : R::kHoldGroupOf[k];
                r.nm[k]   = R::BoneNameOf(k, r.inner);
            }
            r.slit       = R::Slit{};
            r.roomOk[0]  = r.roomOk[1] = false;
            r.room[0]    = r.room[1] = 0.f;
            r.innerFitN  = r.innerRideN = 0;
            r.innerFitWhy.clear();
            r.frontOk = false;
            r.frontWhy = HoleRide() ? "her hole is not measured (HPELV HOLE NOT MEASURED)" : "pelvHavokHoleRide 0: her hole's disk record is not read";
            for (float& v : r.frontN) v = 0.f;

            const std::uint32_t want = SetMask() & (r.inner ? 0xFFFFFFFFu : R::kB106Mask);
            float vEA[4][3], vEB[4][3], vDA[4][3], vDB[4][3], aEA[4][3], aEB[4][3], aDA[4][3], aDB[4][3], rimB[6][3];
            if (!RingRows(f, "VagEntranceRing", vEA, vEB) || !RingRows(f, "VagDeepRing", vDA, vDB) || !RingRows(f, "AnalEntranceRing", aEA, aEB) ||
                !RingRows(f, "AnalDeepRing", aDA, aDB)) {
                a_why = fmt::format("her family {} lacks a ring of the vaginal / anal set (the descriptor's roles)", f->key ? f->key : "?");
                a_hard = true;
                return false;
            }
            for (int k = 0; k < kN; ++k) {
                const int ii = R::InnerOf(k);
                if (r.inner && ii >= 0) {
                    std::memcpy(r.A[k], R::kInnerA[ii], sizeof r.A[k]);
                    std::memcpy(r.B[k], R::kInnerB[ii], sizeof r.B[k]);
                    r.rad[k] = R::kInnerR[ii];
                } else if (!R::kRole[k]) {
                    for (int j = 0; j < 3; ++j) r.A[k][j] = r.B[k][j] = 0.f;
                    r.rad[k] = 0.f;
                } else {
                    const CD::PartCapsule* c = CapOfRole(f, R::kRole[k]);
                    if (!c) { a_why = fmt::format("her family {} has no capsule of role {}", f->key ? f->key : "?", R::kRole[k]); a_hard = true; return false; }
                    ToPelvis(c->a, r.A[k]);
                    ToPelvis(c->b, r.B[k]);
                    r.rad[k] = c->r;
                }
                for (int j = 0; j < 3; ++j) r.C[k][j] = 0.5f * (r.A[k][j] + r.B[k][j]);
            }

            std::memcpy(r.B0, r.B, sizeof r.B);
            EarlyCmp early{ r, a_why, a_hard, {}, false };
            if (const int m5c = PerfCut::Mode(T().perfSmall2); m5c != 0) {
                early.e  = AskEarly(r, a, root, pel, a_rigHost, want, m5c == 1);
                early.on = m5c == 2;
                if (m5c == 1 && early.e.no) {
                    if (FrontPushOn() && r.inner) (void)GateOk(a);
                    if (HoleRide()) {
                        GrabDiag::HoleView hv;
                        (void)GrabDiag::HoleOf(r.id, hv);
                    }
                    a_why = early.e.why;
                    return false;
                }
            }
            {
                PpbBreast::OwnSkin::OrificeFit fit;
                r.fitted = PpbBreast::OwnSkin::OrificeFitOf(root, fit);
                std::memcpy(r.fitTag, fit.tag, sizeof r.fitTag);
                std::memcpy(r.fitV, fit.vag, sizeof r.fitV);
                std::memcpy(r.fitA, fit.anal, sizeof r.fitA);
                if (r.fitted) {
                    for (int k = 0; k < kN; ++k) {
                        const int    g = r.grp[k];
                        const float* d = g == R::kGEntrance ? fit.vag : (g == R::kGRim || g == R::kGAnalEnt) ? fit.anal : nullptr;
                        if (!d) continue;
                        for (int j = 0; j < 3; ++j) { r.A[k][j] += d[j]; r.B[k][j] += d[j]; r.C[k][j] += d[j]; }
                    }
                    for (int i = 0; i < 4; ++i)
                        for (int j = 0; j < 3; ++j) {
                            vEA[i][j] += fit.vag[j]; vEB[i][j] += fit.vag[j]; vDA[i][j] += fit.vag[j]; vDB[i][j] += fit.vag[j];
                            aEA[i][j] += fit.anal[j]; aEB[i][j] += fit.anal[j]; aDA[i][j] += fit.anal[j]; aDB[i][j] += fit.anal[j];
                        }
                }
            }
            HoleApply(r, vEA, vEB, vDA, vDB, aEA, aEB, aDA, aDB);
            for (int i = 0; i < 6; ++i) std::memcpy(rimB[i], r.B[R::kFirstRim + i], sizeof rimB[i]);
            float i4r[4]{};
            if (r.inner) {

                float vMA[4][3], vMB[4][3], iA[4][3], iB[4][3];
                if (!RingRows(f, "VagMiddleRing", vMA, vMB)) { a_why = fmt::format("her family {} lacks the vaginal halfway ring (the descriptor's roles)", f->key ? f->key : "?"); a_hard = true; return false; }
                for (int i = 0; i < 4; ++i)
                    for (int j = 0; j < 3; ++j) {
                        if (r.fitted) { vMA[i][j] += r.fitV[j]; vMB[i][j] += r.fitV[j]; }
                        if (r.holeOn) { vMA[i][j] += r.holeV[j]; vMB[i][j] += r.holeV[j]; }
                    }
                for (int i = 0; i < 4; ++i) {
                    std::memcpy(iA[i], r.A[R::kFirstEntrance + i], sizeof iA[i]);
                    std::memcpy(iB[i], r.B[R::kFirstEntrance + i], sizeof iB[i]);
                    i4r[i] = r.rad[R::kFirstEntrance + i];
                }
                if (!R::MakeAxesInner(iA, iB, vMA, vMB, vDA, vDB, aEA, aEB, aDA, aDB, rimB, r.axes)) { a_why = "her canal axes have no length (the halfway / deep rings, his inner ring)"; a_hard = true; return false; }
                std::memcpy(vEA, iA, sizeof vEA);
                std::memcpy(vEB, iB, sizeof vEB);
            } else if (!R::MakeAxes(vEA, vEB, vDA, vDB, aEA, aEB, aDA, aDB, rimB, r.axes)) { a_why = "her canal axes have no length (the descriptor's rings)"; a_hard = true; return false; }
            MakeCanals(r, f, vEA, vEB, vDA, vDB, aEA, aEB, aDA, aDB, r.inner ? i4r : nullptr);
            r.wk = WinKeysNow();
            for (int k = 0; k < kN; ++k)
                if (((want >> k) & 1u) && !R::MakeWindowG(r.grp[k], r.A[k], r.B[k], r.axes, r.wk, r.inner && r.slit.ok ? &r.slit : nullptr, r.win[k])) {
                    a_why = fmt::format("the window of {} has no direction", r.nm[k]);
                    a_hard = true;
                    return false;
                }
            R::CarryPairs(r.win, r.B, want, r.grp, r.carry);

            r.frontPush   = FrontPushOn() ? 1 : 0;
            r.rest.frames = 0;
            r.frontTurned = 0;
            for (auto& p : r.push) p = R::FrontPush{};
            r.pushOn = r.pushSaid = false;
            r.pushFrames = 0;
            r.pushMaxE = r.pushMaxW = 0.f;
            r.sideOns = r.sideAgains = r.sideDones = r.sideLefts = r.sideFrames = r.sideInWay = 0;
            r.sideSumS = r.sideMaxS = 0.f;
            r.roomFrames = 0; r.roomMaxW = 0.f;
            if (r.frontPush && r.inner && GateOk(a))
                for (int k : { 25, 27 })
                    if (((want >> k) & 1u) && R::FrontWindow(k, k == 25 ? -1.f : 1.f, r.axes, r.win[k])) ++r.frontTurned;
            void* w = nullptr;
            float org[3]{};
            bool  st = false;
            const int home = HomeNow(r.id, a_rigHost, &w, org, &st);
            if (!home) { a_why = "NO PCW HOME (no breast PCW, no rigs' PCW): her openings stay on Orifice (the game world has no contact cap)"; return false; }
            if (g_img != 1) { a_why = "the lips' image check refused Havok bodies this session"; a_hard = true; return false; }

            r.pelvis.reset(pel);
            r.gtRing = GtRing();
            r.gtRingKey = r.gtRing;
            if (r.inner) r.gtRing = 0;
            r.ringStop  = false;
            r.noMesh    = false;
            r.bySkin = BindBySkin();
            FindNodes(r, root);

            {
                int barsSk = 0;
                for (int i = 0; i < 4; ++i) barsSk += r.bone[R::kFirstEntrance + i].node && r.bone[R::kFirstEntrance + i].skinned ? 1 : 0;
                if (barsSk && r.gtRing > 0) {
                    FrameLanes::HeldTree t;
                    for (auto& g : r.ring) t.Take(g.node);
                    if (!t.Empty() && FrameLanes::HeldListOn()) FrameLanes::DeferRelease(std::move(t));
                    for (auto& g : r.ring) g = Out{};
                    r.gtRing   = 0;
                    r.ringStop = true;
                }
            }
            int outs = 0;
            for (int k = 0; k < kN; ++k) outs += ((want >> k) & 1u) && r.bone[k].node && r.bone[k].skinned ? 1 : 0;
            for (int i = 0; i < 4; ++i) outs += ((want >> (R::kFirstEntrance + i)) & 1u) && r.ring[i].node && r.ring[i].skinned ? 1 : 0;

            if (!outs && NoMeshOn()) {
                const std::uint32_t dk0 = (DressGate::TouchDark(a, DressGate::kVaginal) ? 1u : 0u) | (DressGate::TouchDark(a, DressGate::kAnal) ? 2u : 0u);
                if (dk0 != 3u && NoOpeningMesh(root)) {
                    RE::NiPointer<RE::NiAVObject> pk = r.pelvis;
                    DropNodes(r);
                    r.pelvis = std::move(pk);
                    for (auto& b : r.bone) b = Out{};
                    for (auto& g : r.ring) g = Out{};
                    r.bonesFound = r.bonesSkinned = r.ringsFound = r.ringsSkinned = 0;
                    r.gtRing = 0;
                    r.noMesh = true;
                }
            }
            if (!outs && !r.noMesh) {
                a_why = fmt::format("her drawn skin is bound to none of PPB's opening bones ({} of {} PPB_Vg* / PPB_An* nodes on her skeleton, {} skinned; GT ring {} of 4 found, {} "
                                    "skinned) - her body file is not in PPB's orifice set (OWNSKIN ORIFICE) or her skeleton is not PPB's: nothing is built (Orifice / CBPC / FSMP keep her)",
                                    r.bonesFound, r.inner ? kN : 25, r.bonesSkinned, r.ringsFound, r.ringsSkinned);
                a_why += fmt::format(" | the binding: {} | {}", r.bySkin ? "her drawn skin's bone lists (pelvHavokBindBySkin 1)" : "B102's walk (pelvHavokBindBySkin 0)",
                                     Census(root, r.pelvis.get()));
                DropNodes(r);
                for (auto& b : r.bone) b = Out{};
                for (auto& g : r.ring) g = Out{};
                a_hard = false;
                return false;
            }
            float Rp[9], tp[3], sp = 1.f;
            if (!PelvisNow(r, Rp, tp, &sp)) { a_why = "her pelvis' transform is not a number"; DropNodes(r); return false; }
            if (!PW::ThreadHasHavokHeap()) { a_why = "this thread has no Havok heap (the listener's add may allocate)"; DropNodes(r); return false; }
            const int slot = AllocSlot();
            if (slot < 0) { a_why = fmt::format("{} Havok pelvis rigs stand already", R::kSlots); DropNodes(r); return false; }
            ListenersInit();
            r.rootHold.reset(root);
            r.slot     = slot;
            r.home     = home;
            r.priv     = w;
            std::memcpy(r.org, org, sizeof org);
            r.sBuild   = sp;
            r.tieK     = TieK();
            r.mass     = Mass();
            r.quality  = Quality();
            r.setBuilt = static_cast<std::uint32_t>(std::isfinite(T().pelvHavokSet) ? T().pelvHavokSet : 31.f);
            r.mask     = 0;
            const std::uint32_t owner = WordOfBody(GrabDiag::SlotBodyRaw(a, 11, false)) >> 16;
            std::uint32_t       hands = 0;
            for (int lf = 0; lf < 2; ++lf) {
                const std::uint32_t hw = WordOfBody(GrabDiag::SlotBodyRaw(a, 0, lf != 0));
                if (hw) hands |= 1u << ((hw >> 8) & 0x1Fu);
            }
            r.dark = (DressGate::TouchDark(a, DressGate::kVaginal) ? 1u : 0u) | (DressGate::TouchDark(a, DressGate::kAnal) ? 2u : 0u);
            g_owner[slot].store(owner, std::memory_order_relaxed);
            g_hands[slot].store(hands, std::memory_order_relaxed);
            g_host[slot].store(home == 3, std::memory_order_relaxed);
            g_dark[slot].store(r.dark, std::memory_order_relaxed);
            g_shaftLive[slot].store(false, std::memory_order_relaxed);
            for (int k = 0; k < kN; ++k) {
                g_touch[slot][k].store(0, std::memory_order_relaxed);
                g_pen[slot][k].store(0, std::memory_order_relaxed);
                g_other[slot][k].store(0, std::memory_order_relaxed);
            }
            g_any.store(true, std::memory_order_relaxed);
            g_live[slot].store(true, std::memory_order_release);
            float qP[4];
            E::QuatFromRot(Rp, qP);
            const float zero3[3]{};
            float Pa[3];
            ToHome(Rp, tp, sp, r.org, zero3, Pa);
            std::string fail;
            int         q = -128;

            {
                E::BodyDesc ad;
                std::memcpy(ad.posM, Pa, sizeof Pa);
                std::memcpy(ad.quat, qP, sizeof qP);
                ad.customEnds         = true;
                ad.endA[0]            = -0.0005f;
                ad.endB[0]            = 0.0005f;
                ad.radiusM            = 0.001f;
                ad.massKg             = 1.f;
                ad.inertiaIsoKgM2     = 0.01f;
                ad.gravityFactor      = 0.f;
                ad.friction           = 0.f;
                ad.restitution        = 0.f;
                ad.maxLinearVelocity  = 200.f;
                ad.maxAngularVelocity = 500.f;
                ad.keyframed          = true;
                ad.filterInfo         = R::Word(slot, R::kAnchorBody);
                void* const ab        = E::CreateCapsuleBodyDetached(ad);
                if (!ab || !E::HkOf(ab)) fail = "her anchor could not be made";
                else if (!E::AddBodyToHkpWorld(r.priv, ab)) fail = "her PCW refused her anchor";
                else r.anchor = ab;
            }
            const float sm = sp * kU2M;
            for (int k = 0; k < kN && fail.empty(); ++k) {
                if (!((want >> k) & 1u)) continue;
                float Pk[3];
                ToHome(Rp, tp, sp, r.org, r.C[k], Pk);
                E::BodyDesc d;
                std::memcpy(d.posM, Pk, sizeof Pk);
                std::memcpy(d.quat, qP, sizeof qP);
                d.customEnds = true;
                for (int j = 0; j < 3; ++j) { d.endA[j] = (r.A[k][j] - r.C[k][j]) * sm; d.endB[j] = (r.B[k][j] - r.C[k][j]) * sm; }
                const float rm       = r.rad[k] * sm;
                d.radiusM            = rm;
                d.massKg             = r.mass;
                d.inertiaIsoKgM2     = (std::max)(0.4f * d.massKg * rm * rm * 100.f, 1e-7f);
                d.comAtOrigin        = true;
                d.gravityFactor      = 0.f;
                d.linearDamping      = 0.f;
                d.angularDamping     = 0.f;
                d.friction           = 0.f;
                d.restitution        = 0.f;
                d.maxLinearVelocity  = 20.f;
                d.maxAngularVelocity = 60.f;
                d.filterInfo         = R::Word(slot, k);
                void* const lb       = E::CreateCapsuleBodyDetached(d);
                void* const hk       = lb ? E::HkOf(lb) : nullptr;
                if (!hk) { fail = fmt::format("{}'s body could not be made", r.nm[k]); break; }
                if (!E::SetQualityByte(hk, r.quality)) { fail = fmt::format("{}'s quality did not read back {} before its add", r.nm[k], r.quality); break; }
                const int keys = E::ContactKeysOf(hk);
                if (!E::SetContactReport(hk, 0, static_cast<std::uint8_t>(keys < 0 ? 0 : keys))) { fail = fmt::format("{}'s contact report could not be written", r.nm[k]); break; }
                if (!E::AddBodyToHkpWorld(r.priv, lb)) { fail = fmt::format("her PCW refused {}'s body", r.nm[k]); break; }
                r.body[k] = lb;
                r.mask |= 1u << k;
                q = E::QualityByte(hk);
                if (q != r.quality) { fail = fmt::format("{}'s quality reads {} after its add ({} asked)", r.nm[k], q, r.quality); break; }
                g_lis[slot][k].grp = static_cast<std::uint32_t>(r.grp[k]);
                std::string lw;
                if (!AddListener(hk, &g_lis[slot][k], lw)) { fail = fmt::format("{}'s contact listener: {}", R::kBone[k], lw); break; }

                E::SlideBoxDesc sb;
                for (int i = 0; i < 3; ++i) {
                    sb.pivotPiece[i]  = r.B[k][i] * sm;
                    sb.pivotParent[i] = (r.B[k][i] - r.C[k][i]) * sm;
                    for (int j = 0; j < 3; ++j) sb.axPiece[i][j] = sb.axParent[i][j] = r.win[k].ax[i][j];
                    sb.lo[i] = r.win[k].lo[i] * sm;
                    sb.hi[i] = r.win[k].hi[i] * sm;
                }
                std::string why;
                void*       sdata = nullptr;
                void* const jw    = E::MakeSlideBoxEx(E::HkOf(r.anchor), hk, sb, R::GroupOf(slot, k), &why, &sdata);
                if (!jw || !E::AddJointToHkpWorld(r.priv, jw, lb, r.anchor)) { fail = fmt::format("{}'s window was refused ({})", r.nm[k], why); break; }
                r.sd[k] = sdata;
                R::HoldInit(r.hold[k], r.win[k]);
            }

            for (int i = 0; i < R::kTies + (r.inner ? R::kTiesInner : 0) && fail.empty() && r.tieK > 0.f; ++i) {
                if (r.inner && i < R::kTies && R::TieOfBars(i)) continue;
                const int ka = i < R::kTies ? R::kTieA[i] : R::kTieInA[i - R::kTies], kb = i < R::kTies ? R::kTieB[i] : R::kTieInB[i - R::kTies];
                if (!r.body[ka] || !r.body[kb]) continue;
                const float zero[3]{};
                float       pb[3];
                for (int j = 0; j < 3; ++j) pb[j] = (r.C[ka][j] - r.C[kb][j]) * sm;
                E::TieInfo  ti;
                std::string why;
                void* const jw = E::MakeTie(E::HkOf(r.body[ka]), E::HkOf(r.body[kb]), zero, pb, r.tieK, R::GroupOf(slot, ka), &ti, &why);
                if (!jw || !ti.ballSocket) { fail = fmt::format("the tie {}-{} was refused ({})", r.nm[ka], r.nm[kb], why.empty() ? "no data" : why); break; }
                if (!E::AddJointToHkpWorld(r.priv, jw, r.body[ka], r.body[kb])) { fail = fmt::format("her PCW refused the tie {}-{}", r.nm[ka], r.nm[kb]); break; }
                if (ka == R::kWallBody) r.wallTie[0] = ti.malleable;
                if (kb == R::kWallBody) r.wallTie[1] = ti.malleable;
                ++r.nTies;
            }
            if (!fail.empty() || !r.mask) {
                if (fail.empty()) fail = "pelvHavokSet builds no body (0)";
                BodiesOut(r, true);
                SlotOff(r);
                ReleaseRoot(r);
                r.home = 0;
                r.priv = nullptr;
                r.mask = 0;
                a_why  = "NOT WHOLE - " + fail + " - every body taken out before any step";
                a_hard = true;
                ++g_refusals;
                return false;
            }
            r.q = q;
            for (auto& v : r.VSold) v[0] = v[1] = v[2] = 0.f;
            for (float& v : r.WSold) v = 0.f;
            r.lastS      = sp;
            r.lastOk     = true;
            r.needReseat = false;
            r.statT0     = std::chrono::steady_clock::now();
            r.saidWhy.clear();
            r.foreignSaid = false;
            r.holdRefSaid = false;
            r.holdFrames = r.holdOns = r.holdOffs = r.holdWrites = r.holdFails = r.holdRefusedN = 0;
            r.holdUntouched = 0;
            for (auto& t : r.touchAt) t = {};
            for (float& v : r.lipOutMaxW) v = 0.f;
            r.teethMaxW = 0.f;
            r.teethA = r.teethB = -1;
            for (auto& b : r.bone) { b.wrote = b.foreign = false; }
            for (auto& g : r.ring) { g.wrote = g.foreign = false; }
            r.openSaid[0] = r.openSaid[1] = 0.f;
            r.open[0] = r.open[1] = 0.f;
            r.watchAt = g_frame + 30;

            for (int i = 0; i < R::kGenital; ++i) { r.gen[i] = Out{}; r.gen[i].node = r.vb[i]; }
            r.genArmed = r.genSaid = false;
            r.genWrites = 0;
            r.genMaxW   = 0.f;
            r.genWhy.clear();
            r.genOk = !r.noMesh && PpbBreast::OwnSkin::OrificeGenitalMixOf(root, r.genMix, r.genWhy);
            if (r.genOk && !R::GenitalMixOk(r.genMix)) { r.genOk = false; r.genWhy = "the map's mix is not a mix (an entry below 0 / not a number, or a row summing past 1)"; }
            r.carryFrames = r.frontFrames = 0;
            r.carryMaxW   = 0.f;
            r.carryMaxK = r.carryBy = -1;
            for (float& v : r.frontRemW) v = 0.f;
            r.outSaid = false;
            r.backs   = 0;
            OtherBones(root, r.others);
            for (int k = 0; k < kN; ++k) { r.wlive[k] = r.win[k]; r.offP[k] = r.bone[k].node && r.bone[k].node->parent != r.pelvis.get(); }
            if (SilenceOn() && !r.noMesh) Silence(r);
            ++g_builds;
            const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            int   nSet[R::kGroups]{};
            float rMin = 1e9f, rMax = 0.f;
            for (int k = 0; k < kN; ++k) {
                if (!((r.mask >> k) & 1u)) continue;
                ++nSet[r.grp[k]];
                rMin = (std::min)(rMin, r.rad[k]);
                rMax = (std::max)(rMax, r.rad[k]);
            }

            int outerSk = 0, barSk = 0;
            for (int k = 0; k < kN; ++k) {
                if (!r.bone[k].node || !r.bone[k].skinned) continue;
                if (R::OuterBone(k)) ++outerSk;
                else ++barSk;
            }

            const std::string meshTxt = r.noMesh ? std::string(" | NO OPENING MESH on this body - the physical openings + sensors only (pelvHavokNoOpeningMesh 1: her bodies, their contact "
                                                               "sensing, the touch areas, HPELV DEPTH; no bone / skin write, CBPC / FSMP untouched)")
                                                 : std::string();
            const std::string ringOnly = (outerSk || r.noMesh) ? std::string()
                                                 : fmt::format(" | WARNING: ONLY {}: 0 of her 17 outer bones (labia / clitoris / anal rim) are on her drawn skin{} - her labia, clitoris "
                                                               "and anal rim cannot move (her body file's OWNSKIN ORIFICE line says why)",
                                                               r.ringsSkinned ? "the GT ring" : "her entrance bar bones",
                                                               r.ringsSkinned ? fmt::format(" ({} of 4 GT ring nodes skinned{})", r.ringsSkinned,
                                                                                            barSk ? fmt::format(", {} entrance bar bone(s)", barSk) : std::string())
                                                                              : fmt::format(" ({} entrance bar bone(s) skinned)", barSk));
            const std::string buildMsg = fmt::format("HPELV BUILD {:08X} '{}' ({}): {} bodies = his Orifice_V2 capsules (pass 16) - labia {} / clitoris {} / vaginal entrance {} / anal rim {} / anal entrance {} "
                         "(pelvHavokSet {}), r {:.2f}-{:.2f} u x her pelvis scale {:.3f}, mass {:.2f} kg, inertia x100, friction 0, quality {} (read back), each with its contact "
                         "listener (the cap {:.2f} kg m/s per point per step = code {}) | ONE anchor on her drawn NPC Pelvis [Pelv] | windows at each TIP: out labia {:.2f} / "
                         "entrance {:.2f} / rim {:.2f} / anal entrance {:.2f} u, in {:.2f}, sideways +-{:.2f}, along +-{:.2f}; clitoris +-{:.2f} | {} ring ties (strength {:.3f}) | the "
                         "spring {:.1f} Hz zeta 1 with her pelvis' whole motion (the clitoris {:.1f} Hz zeta {:.2f}) | home {} | her group {:04X}, her hand parts 0x{:X} (pelvHavokHerHands "
                         "{}) | her dress gate: vaginal {} / anal {} | built in {:.0f} us | (B105) the hold at the stop: {}{}",
                         r.id, r.name, f->key ? f->key : "?", std::popcount(r.mask), nSet[R::kGLabia], nSet[R::kGClit], nSet[R::kGEntrance], nSet[R::kGRim], nSet[R::kGAnalEnt],
                         r.setBuilt, rMin, rMax, sp, r.mass, q, CapNs(),
                         static_cast<int>(LR::CapCode(g_tab, CapNs())), r.wk.lipOut, r.wk.entOut, r.wk.rimOut, r.wk.aentOut, r.wk.inU, r.wk.sideU, r.wk.alongU, r.wk.clitU, r.nTies,
                         r.tieK, Hz(), ClitHz(), ClitZeta(), HomeText(r), owner, hands, HerHandsOn() ? 1 : 0, (r.dark & 1u) ? "CLOSED" : "open", (r.dark & 2u) ? "CLOSED" : "open", us,
                         HoldOn() ? fmt::format("ON (pelvHavokHoldAtStop 1, live: a body your partner pushed to its stop stays there {}; pelvHavokHoldScope {}, live)",
                                                ScopeWhile(HoldScope()), HoldScope())
                                  : std::string("OFF (pelvHavokHoldAtStop 0 = B104)"),
                         ringOnly + meshTxt);
            if (ringOnly.empty()) logger::info("{}", buildMsg + B107Build(r, nSet[R::kGInner]));
            else logger::warn("{}", buildMsg + B107Build(r, nSet[R::kGInner]));
            if (FrontOn())
                logger::info("HPELV FRONT {:08X} '{}': (B107) {} (pelvHavokFrontAlongSkin 1, live: the capsules move as pushed, their DRAWN bones lose only the part that would leave her body)", r.id, r.name,
                             r.frontOk ? fmt::format("her skin at her clitoris faces ({:+.2f} {:+.2f} {:+.2f}) (her pelvis frame, her disk record) | drawn along her skin: {} / {} / {} / {}", r.frontN[0], r.frontN[1],
                                                     r.frontN[2], r.nm[10], r.nm[0], r.nm[5], r.inner ? fmt::format("{} / {} / {} / {}", r.nm[25], r.nm[26], r.nm[27], r.nm[28]) : std::string(r.nm[R::kFirstEntrance]))
                                       : "NOT APPLIED on her - " + r.frontWhy);
            if (GenitalOn())
                logger::info("HPELV GENITAL {:08X} '{}': (B107) {} (pelvHavokGenitalFollow 1, live)", r.id, r.name,
                             r.genOk ? fmt::format("her 4 old genital bones ({} {} / {} {} / {} {} / {} {}) follow PPB's drawn bones by the orifice map's mix of her topology - written once her "
                                                   "silence is answered, one writer per bone{}", R::kGenitalName[0], r.vb[0] ? "found" : "MISSING", R::kGenitalName[1], r.vb[1] ? "found" : "MISSING",
                                                   R::kGenitalName[2], r.vb[2] ? "found" : "MISSING", R::kGenitalName[3], r.vb[3] ? "found" : "MISSING",
                                                   r.genWhy.empty() ? std::string() : " | " + r.genWhy)
                                     : "NOT ON her - " + (r.genWhy.empty() ? std::string("no mix") : r.genWhy));
            logger::info("HPELV FIT {:08X} '{}': {}", r.id, r.name,
                         r.fitted ? fmt::format("her body = the orifice map's topology '{}' - her vaginal set + ({:.3f} {:.3f} {:.3f}) u, her anal set + ({:.3f} {:.3f} {:.3f}) u (measured on her "
                                                "mesh: the Havok openings on HER holes; her bones' rest = the descriptor's tips, each writes its body's tip offset)",
                                                r.fitTag, r.fitV[0], r.fitV[1], r.fitV[2], r.fitA[0], r.fitA[1], r.fitA[2])
                                  : std::string("her body is no topology of the orifice map - the descriptor's placement (the two bodies' shared fit)"));
            const std::string bonesMsg = fmt::format("HPELV BONES {:08X} '{}': PPB's bones on her skeleton {} of {}, bound to her drawn skin {} (outer {} + tube {}: the labia / clitoris / rim on "
                         "her skin, the 8 entrance bars on her inner meshes - B105's tube writer) | rest vs his pass-16 tips: {} off by > 0.01 u (largest {:.3f} u - the offset is written on each "
                         "node's own rest) | GT ring VaginaD?0{}: {} of 4 found, {} skinned (her vaginal entrance on a GT body; pelvHavokGtRing {}){} | each bone = its body's TIP offset 1:1, "
                         "the rest snap {:.2f} u{}",
                         r.id, r.name, r.bonesFound, r.inner ? kN : 25, r.bonesSkinned, outerSk, barSk, r.restOff, r.restOffMax, r.gtRingKey > 0 ? r.gtRingKey : 3, r.ringsFound, r.ringsSkinned, r.gtRingKey,
                         r.ringStop ? " - STOPPED on her (B105): her inner mesh carries PPB's entrance bars (PPB_VgE*) - one writer per point, the ring is never written on her" : "",
                         R::kSnapU, ringOnly + meshTxt);
            if (ringOnly.empty()) logger::info("{}", bonesMsg);
            else logger::warn("{}", bonesMsg);

            int               byName = 0;
            const std::string census = Census(root, r.pelvis.get(), &byName);
            logger::info("HPELV NODES {:08X} '{}': {} | the binding = {}{} | {}", r.id, r.name, BoundWhere(r, root, byName),
                         r.bySkin ? "her drawn skin's bone lists, by plain name (pelvHavokBindBySkin 1)" : "B102's walk: PPB_Vg* / PPB_An* under the first NPC Pelvis [Pelv] (pelvHavokBindBySkin 0)",
                         r.offPelvis ? fmt::format(" - {} skinned bone(s) under another parent, written through that parent's frame", r.offPelvis) : std::string(), census);
            return true;
        }

        void RefilterAll(Rig& r);

        bool StillValid(Rig& r, RE::Actor*& a, const char*& a_why) {
            a = RE::TESForm::LookupByID<RE::Actor>(r.id);
            if (!a || a->IsDisabled()) { a_why = "she is gone"; return false; }
            if (a->Get3D(false) != r.root3D) { a_why = "her 3D changed"; return false; }
            if (!r.men && !WomenOn()) { a_why = "bOpenings 0: the women's Havok openings are switched off (Orifice / CBPC / FSMP keep her, B101)"; return false; }
            if (r.men ? !AdultMan(a) : !AdultFamily(a)) { a_why = r.men ? "he is no longer an adult NPC man (human, Argonian or Khajiit) PPB covers (pelvHavokMen 0, or the age gate)" : "she is no longer an adult woman PPB covers"; return false; }
            if (SceneGate::ExtraActorStandsDown(a)) { a_why = "she is in an OStim / SexLab scene: PPA owns her openings (scenePerActor 1) - built again after it"; return false; }
            if (DistToPlayer(a) > kNearU) { a_why = "she is past 400 u"; return false; }
            void* w = nullptr;
            float o[3]{};
            bool  st = false;
            const int home = HomeNow(r.id, true, &w, o, &st);
            if (home != r.home || w != r.priv) {

                if (KeepTenants() && home != 0 && w == r.priv && r.slot >= 0) {
                    logger::info("HPELV KEPT {:08X} '{}': her home is now {} (was {}) in the SAME world 0x{:X} - her breast {} it: her openings STAY standing (pcwKeepTenants 1; "
                                 "every pair of her bodies asked again)", r.id, r.name, home == 2 ? "her breast's PCW" : "her RIGS' PCW", r.home == 2 ? "her breast's PCW" : "her RIGS' PCW",
                                 reinterpret_cast<std::uintptr_t>(w), home == 2 ? "came back into" : "left");
                    r.home = home;
                    g_host[r.slot].store(home == 3, std::memory_order_relaxed);
                    RefilterAll(r);
                    ++r.kepts;
                } else { a_why = "her PCW home changed: built again in her new home"; return false; }
            }
            float Rp[9], tp[3], sp = 1.f;
            if (!PelvisNow(r, Rp, tp, &sp)) { a_why = "her pelvis' transform is not a number"; return false; }
            if (std::fabs(sp - r.sBuild) > 0.01f * r.sBuild) { a_why = "her scale changed: built again at her size"; return false; }
            if (!SameWin(WinKeysNow(), r.wk) || TieK() != r.tieK || Mass() != r.mass || Quality() != r.quality || SetMask() != R::BodyMask(static_cast<float>(r.setBuilt)) ||
                GtRing() != r.gtRingKey || BindBySkin() != r.bySkin || (r.noMesh && !NoMeshOn())) {
                a_why = "a window / tie / mass / quality / set / GT-ring / binding key changed: built again";
                return false;
            }
            if ((FrontPushOn() ? 1 : 0) != r.frontPush) { a_why = "pelvHavokFrontPush changed: built again"; return false; }
            if (HoleRide() != r.holeKey) { a_why = "pelvHavokHoleRide changed: built again"; return false; }
            if ((InnerOn() ? 1 : 0) != r.innerKey || (InnerFitOn() ? 1 : 0) != r.innerFitKey) { a_why = "pelvHavokInner / pelvHavokInnerFit changed: built again"; return false; }
            if (r.holeKey) {
                bool miss = false;
                if (GrabDiag::HoleSigOf(r.id, &miss) != r.holeSig || miss != r.holeMiss) { a_why = "her measured hole changed (pelvHavokHoleRide): built again on it"; return false; }
            }
            return true;
        }

        PpbLips::ShaftView g_shaft{};
        void RefilterAll(Rig& r);
        void ShaftLive(Rig& r, bool a_live) {
            if (r.slot < 0 || g_shaftLive[r.slot].load(std::memory_order_relaxed) == a_live) return;
            g_shaftLive[r.slot].store(a_live, std::memory_order_relaxed);
            RefilterAll(r);
        }
        void ShaftOut(Rig& r, const char* a_why) {
            ShaftLive(r, false);
            if (!r.shaft) return;
            if (r.priv && !PW::Faulted(r.priv)) E::RemoveBodyFromHkpWorld(r.shaft, r.priv);
            r.shaft  = nullptr;
            r.shaftN = 0;
            logger::info("HPELV SHAFT OFF {:08X} '{}': {} - the copy of your shaft is out of her PCW", r.id, r.name, a_why);
        }
        bool ShaftMake(Rig& r, const float a_P[3], const float a_q[4], std::string& a_why) {
            const int n = g_shaft.n;
            E::BodyDesc d;
            std::memcpy(d.posM, a_P, sizeof d.posM);
            std::memcpy(d.quat, a_q, sizeof d.quat);
            d.customEnds         = true;
            std::memcpy(d.endA, g_shaft.a[0], sizeof d.endA);
            std::memcpy(d.endB, g_shaft.b[0], sizeof d.endB);
            d.radiusM            = g_shaft.r[0];
            d.nExtra             = n - 1;
            d.extraA             = g_shaft.a + 1;
            d.extraB             = g_shaft.b + 1;
            d.extraR             = g_shaft.r + 1;
            d.massKg             = 1.f;
            d.inertiaIsoKgM2     = 0.01f;
            d.comAtOrigin        = true;
            d.gravityFactor      = 0.f;
            d.friction           = 0.f;
            d.restitution        = 0.f;
            d.maxLinearVelocity  = 200.f;
            d.maxAngularVelocity = 500.f;
            d.keyframed          = true;
            d.filterInfo         = R::Word(r.slot, R::kShaftBody);
            void* const b  = E::CreateCapsuleBodyDetached(d);
            const auto  lr = E::TakeListShapeReport();
            if (!b || !E::HkOf(b)) { a_why = "its body could not be made"; return false; }
            if (!E::AddBodyToHkpWorld(r.priv, b)) { a_why = "her PCW refused its body"; return false; }
            if (!E::RewriteCapsules(E::HkOf(b), n, g_shaft.a, g_shaft.b, g_shaft.r)) {
                E::RemoveBodyFromHkpWorld(b, r.priv);
                a_why = fmt::format("its {} capsules did not read back as our list ({} fell back{}{})", n, lr.fellBack, lr.lastFailure.empty() ? "" : ": ", lr.lastFailure);
                return false;
            }
            r.shaft  = b;
            r.shaftN = n;
            std::memcpy(r.shA, g_shaft.a, sizeof(float) * 3 * n);
            std::memcpy(r.shB, g_shaft.b, sizeof(float) * 3 * n);
            std::memcpy(r.shR, g_shaft.r, sizeof(float) * n);
            return true;
        }
        void ShaftDrive(Rig& r, float a_inv, bool a_reseat) {
            if (!ShaftOn()) {
                if (r.shaft) ShaftOut(r, "pelvHavokShaft 0");
                r.shaftFailed = false;
                return;
            }
            if (!g_shaft.ok) {
                ShaftLive(r, false);
                if (r.shaft) E::ZeroVelocity(E::HkOf(r.shaft));
                return;
            }
            const bool wasLive = r.slot >= 0 && g_shaftLive[r.slot].load(std::memory_order_relaxed);
            float      P[3], q[4];
            for (int j = 0; j < 3; ++j) P[j] = g_shaft.P0[j] - r.org[j];
            E::QuatFromRot(g_shaft.R0, q);
            if (r.shaft && g_shaft.n != r.shaftN) ShaftOut(r, "your shaft's capsule count changed: made again");
            if (!r.shaft) {
                if (r.shaftFailed) return;
                std::string why;
                if (!ShaftMake(r, P, q, why)) {
                    r.shaftFailed = true;
                    logger::info("HPELV SHAFT REFUSED {:08X} '{}': {} - her openings do not meet your shaft until she is built again or pelvHavokShaft goes 0 and back", r.id,
                                 r.name, why);
                    return;
                }
                logger::info("HPELV SHAFT ON {:08X} '{}': a copy of YOUR Havok shaft stands in {} - {} capsule(s), keyframed on your shaft every frame | ONLY her opening bodies "
                             "meet it (pelvHavokShaft 1)", r.id, r.name, HomeText(r), g_shaft.n);
                a_reseat = true;
            }
            void* const hk = E::HkOf(r.shaft);
            const int   n  = r.shaftN;
            if (std::memcmp(r.shA, g_shaft.a, sizeof(float) * 3 * n) != 0 || std::memcmp(r.shB, g_shaft.b, sizeof(float) * 3 * n) != 0 ||
                std::memcmp(r.shR, g_shaft.r, sizeof(float) * n) != 0) {
                if (E::RewriteCapsules(hk, n, g_shaft.a, g_shaft.b, g_shaft.r)) {
                    std::memcpy(r.shA, g_shaft.a, sizeof(float) * 3 * n);
                    std::memcpy(r.shB, g_shaft.b, sizeof(float) * 3 * n);
                    std::memcpy(r.shR, g_shaft.r, sizeof(float) * n);
                    ++r.shaftRewrites;
                } else
                    ++r.shaftFails;
            }
            float Rc[9], Pc[3];
            bool  place = a_reseat || !wasLive || !E::BodyTransform(hk, Rc, Pc);
            if (!place) {
                const float dv[3] = { P[0] - Pc[0], P[1] - Pc[1], P[2] - Pc[2] };
                place             = !(R::Len3(dv) <= LR::kShaftJumpU * kU2M);
            }
            if (place) {
                E::SetPose(hk, P, q);
                ++r.shaftPlaces;
            }
            E::KeyframeTo(hk, P, q, a_inv);
            ++r.shaftFrames;
            ShaftLive(r, true);
        }
        void RefilterAll(Rig& r) {
            if (!r.priv || PW::Faulted(r.priv)) return;
            for (int k = 0; k < kN; ++k)
                if (r.body[k]) E::RefilterInHkpWorld(r.priv, r.body[k]);
            if (r.shaft) E::RefilterInHkpWorld(r.priv, r.shaft);
        }

        bool WriteNode(Rig& r, Out& o, const float a_dLocal[3], bool a_rest, RE::NiUpdateData& a_ud, const char* a_name) {
            if (!o.node || o.foreign) return false;
            if (o.wrote && !SameXf(o.node->local, o.last)) {
                o.foreign = true;
                if (!r.foreignSaid)
                    logger::warn("HPELV FOREIGN {:08X} '{}': {}'s local is not what PPB last wrote (t {:.4f} {:.4f} {:.4f}) - another writer: PPB stands down on THAT node", r.id,
                                 r.name, a_name, o.node->local.translate.x, o.node->local.translate.y, o.node->local.translate.z);
                r.foreignSaid = true;
                return false;
            }
            if (a_rest && !o.wrote) return false;
            RE::NiTransform x = o.rest;
            if (!a_rest) {
                x.translate.x += a_dLocal[0];
                x.translate.y += a_dLocal[1];
                x.translate.z += a_dLocal[2];
            }
            if (o.wrote && SameXf(x, o.last)) return false;
            o.node->local = x;
            o.node->UpdateDownwardPass(a_ud, 0);
            o.last  = x;
            o.wrote = !a_rest;
            o.mine  = true;
            return true;
        }
        void WriteBones(Rig& r, const float a_off[kN][3], bool a_snap) {
            RE::NiUpdateData ud{};
            for (int k = 0; k < kN; ++k) {
                const int src = r.barNodes ? R::BarOfNode(k) : k;
                if (!((r.mask >> src) & 1u)) continue;
                RE::NiAVObject* const bn = r.bone[k].node.get();
                if (r.bySkin && bn && bn->parent && bn->parent != r.pelvis.get() && r.pelvis) {
                    float Rq0[9], tq0[3], sq0 = 1.f;
                    if (!PelvisNow(r, Rq0, tq0, &sq0)) continue;
                    float dW[3], v[3] = { a_off[src][0] * sq0, a_off[src][1] * sq0, a_off[src][2] * sq0 };
                    E::MulVec(Rq0, v, dW);
                    const RE::NiTransform& PWt = bn->parent->world;
                    float Rq[9];
                    for (int a = 0; a < 3; ++a)
                        for (int b = 0; b < 3; ++b) Rq[3 * a + b] = PWt.rotate.entry[a][b];
                    float dL[3];
                    E::MulVecT(Rq, dW, dL);
                    const float ps = (std::isfinite(PWt.scale) && PWt.scale > 0.01f) ? PWt.scale : 1.f;
                    for (float& x : dL) x /= ps;
                    if (WriteNode(r, r.bone[k], dL, a_snap, ud, r.nm[k])) ++r.boneWrites;
                    continue;
                }
                if (WriteNode(r, r.bone[k], a_off[src], a_snap, ud, r.nm[k])) ++r.boneWrites;
            }
            if (r.gtRing <= 0 || !r.pelvis) return;

            float Rp[9], tp[3], sp = 1.f;
            if (!PelvisNow(r, Rp, tp, &sp)) return;
            for (int i = 0; i < 4; ++i) {
                Out& g = r.ring[i];
                const int k = R::kFirstEntrance + i;
                if (!g.node || !((r.mask >> k) & 1u) || !g.node->parent) continue;
                float dW[3], v[3] = { a_off[k][0] * sp, a_off[k][1] * sp, a_off[k][2] * sp };
                E::MulVec(Rp, v, dW);
                const RE::NiTransform& PWt = g.node->parent->world;
                float Rq[9];
                for (int a = 0; a < 3; ++a)
                    for (int b = 0; b < 3; ++b) Rq[3 * a + b] = PWt.rotate.entry[a][b];
                float dL[3];
                E::MulVecT(Rq, dW, dL);
                const float ps = (std::isfinite(PWt.scale) && PWt.scale > 0.01f) ? PWt.scale : 1.f;
                for (float& x : dL) x /= ps;
                char nm[16];
                std::snprintf(nm, sizeof nm, "VaginaD%c0%d", R::kGtRingSide[i], r.gtRing);
                if (WriteNode(r, g, dL, a_snap, ud, nm)) ++r.ringWrites;
            }
        }

        bool HisByLineOn() { return R::KeyOn(T().hsGuideByLine, 1.f); }

        void OpenCanals(const Rig& r, bool o[2]) {
            for (int k = 0; k < 2; ++k) {
                bool built = false;
                o[k]       = r.canalOk[k] && !((r.dark >> static_cast<std::uint32_t>(k)) & 1u);
                for (int b = 0; b < kN && o[k] && !built; ++b) built = ((r.mask >> b) & 1u) && R::OpeningOf(b) == k;
                o[k] = o[k] && built;
            }
        }

        bool TouchDarkC(const Rig& r, int c) { return ((r.dark >> static_cast<std::uint32_t>(c)) & 1u) != 0u; }
        int TouchFrameBegin(Rig& r, std::chrono::steady_clock::time_point a_now) {
            const int was = r.td.nowL[0][0] ? 0 : (r.td.nowL[1][0] ? 1 : -1);
            for (int c = 0; c < 2; ++c)
                for (int p = 0; p < 3; ++p) { r.td.nowL[c][p] = 0; r.td.nowIn[c][p] = 0.f; }
            r.td.frameAt = a_now;
            return was;
        }
        void TouchNote(Rig& r, int c, int a_probe, int lvl, float in) {
            if (c < 0 || c > 1 || lvl <= 0 || !std::isfinite(in) || TouchDarkC(r, c)) return;
            Rig::TouchDepth& d = r.td;
            d.nowIn[c][a_probe] = d.nowL[c][a_probe] ? (std::max)(d.nowIn[c][a_probe], in) : in;
            d.nowL[c][a_probe]  = (std::max)(d.nowL[c][a_probe], lvl);
            d.topIn[c][a_probe] = d.topL[c][a_probe] ? (std::max)(d.topIn[c][a_probe], in) : in;
            d.topL[c][a_probe]  = (std::max)(d.topL[c][a_probe], lvl);
        }

        void TouchTake(Rig& r, int a_who, const float p[3], int c, int lvl, float in) {
            const int probe = a_who <= 0 ? 0 : 1 + (a_who - 1) / 4;
            if (probe == 0 && r.men) return;
            if ((r.dark & 3u) != 0u) {
                const bool ok[2] = { r.canalOk[0] && !TouchDarkC(r, 0), r.canalOk[1] && !TouchDarkC(r, 1) };
                float      rad   = 0.f;
                c = R::CanalPick(r.canal, ok, 2, p, lvl, in, rad);
            }
            TouchNote(r, c, probe, lvl, in);
        }
        void TouchFrameEnd(Rig& r, std::chrono::steady_clock::time_point a_now) {
            Rig::TouchDepth& d = r.td;
            for (int p = 0; p < 3; ++p) {
                const int c = d.nowL[0][p] && (!d.nowL[1][p] || d.nowIn[0][p] >= d.nowIn[1][p]) ? 0 : (d.nowL[1][p] ? 1 : -1);
                if (c < 0) continue;
                d.last[p]   = c;
                d.lastAt[p] = a_now;
            }
        }

        void DepthFrame(Rig& r, std::chrono::steady_clock::time_point a_now) {
            const int hisWas = r.depLvlNow[0][0] ? 0 : (r.depLvlNow[1][0] ? 1 : -1);
            for (int c = 0; c < 2; ++c)
                for (int p = 0; p < 2; ++p) { r.depLvlNow[c][p] = 0; r.depNow[c][p] = 0.f; r.depWhoNow[c][p] = -1; }
            const int wandWas = TouchFrameBegin(r, a_now);
            if (!(r.canalOk[0] || r.canalOk[1]) || !r.anchor) return;
            float Ra[9], Pa[3];
            if (!E::BodyTransform(E::HkOf(r.anchor), Ra, Pa)) return;
            const float smL = r.lastS * kU2M;
            if (!(smL > 0.f)) return;
            auto toHer = [&](const float a_pcwM[3], float p[3]) {
                const float dW[3] = { a_pcwM[0] - Pa[0], a_pcwM[1] - Pa[1], a_pcwM[2] - Pa[2] };
                E::MulVecT(Ra, dW, p);
                for (int j = 0; j < 3; ++j) p[j] /= smL;
            };
            auto note = [&](int c, int a_probe, int a_who, int lvl, float in) {
                if (!r.depLvlNow[c][a_probe] || in > r.depNow[c][a_probe]) { r.depNow[c][a_probe] = in; r.depLvlNow[c][a_probe] = lvl; r.depWhoNow[c][a_probe] = a_who; }
                if (!r.depLvlMax[c][a_probe] || in > r.depMax[c][a_probe]) {
                    r.depMax[c][a_probe]    = in;
                    r.depLvlMax[c][a_probe] = lvl;
                    r.depWhoMax[c][a_probe] = a_who;
                    r.depAt[c][a_probe]     = a_now;
                }
            };
            auto take = [&](int a_probe, int a_who, const float a_pcwM[3]) {
                float p[3];
                toHer(a_pcwM, p);
                {
                    int       lvl = 0;
                    float     in = 0.f, rad = 0.f;
                    const int c = R::CanalPick(r.canal, r.canalOk, 2, p, lvl, in, rad);
                    TouchTake(r, a_who, p, c, lvl, in);
                    if (c < 0) return;
                    note(c, a_probe, a_who, lvl, in);
                }
            };
            if (ShaftOn() && g_shaft.ok && g_shaft.n > 0) {
                int   bi = -1, be = 0;
                float bd = -1.f;
                for (int i = 0; i < g_shaft.n && i < E::kMaxListChildren; ++i)
                    for (int e = 0; e < 2; ++e) {
                        const float d = R::Len3(e ? g_shaft.b[i] : g_shaft.a[i]);
                        if (d > bd) { bd = d; bi = i; be = e; }
                    }
                if (bi >= 0) {
                    const float* q      = be ? g_shaft.b[bi] : g_shaft.a[bi];
                    const float* q2     = be ? g_shaft.a[bi] : g_shaft.b[bi];
                    float        dir[3] = { q[0] - q2[0], q[1] - q2[1], q[2] - q2[2] };
                    float        tl[3]  = { q[0], q[1], q[2] };
                    if (R::Norm3(dir))
                        for (int j = 0; j < 3; ++j) tl[j] += dir[j] * g_shaft.r[bi];
                    float tw[3];
                    E::MulVec(g_shaft.R0, tl, tw);
                    const float pcw[3] = { g_shaft.P0[0] + tw[0] - r.org[0], g_shaft.P0[1] + tw[1] - r.org[1], g_shaft.P0[2] + tw[2] - r.org[2] };
                    if (HisByLineOn() && !r.men) {
                        if (GateOk(RE::TESForm::LookupByID<RE::Actor>(r.id))) {
                            const float b0[3] = { g_shaft.P0[0] - r.org[0], g_shaft.P0[1] - r.org[1], g_shaft.P0[2] - r.org[2] };
                            float       b[3], p[3];
                            bool        okc[2];
                            toHer(b0, b);
                            toHer(pcw, p);
                            OpenCanals(r, okc);
                            R::HisLine hl;
                            const int  c = R::HisPick(r.canal, okc, b, p, hisWas, hl);
                            if (c >= 0) note(c, 0, 0, hl.lvl, hl.in);
                            TouchNote(r, c, 0, hl.lvl, hl.in);
                        }
                    } else
                        take(0, 0, pcw);
                }
            }
            for (int h = 0; h < 2; ++h)
                for (int b = 0; b < 4; ++b) {
                    float u[3];
                    if (!HandBox::TipWorldU(h, b, u)) continue;
                    const float pcw[3] = { u[0] * kU2M - r.org[0], u[1] * kU2M - r.org[1], u[2] * kU2M - r.org[2] };
                    take(1, 1 + h * 4 + b, pcw);
                }

            if (!r.men && !ObjectHold::PlayerShaftChosen() && GateOk(RE::TESForm::LookupByID<RE::Actor>(r.id))) {
                float wa[2][3]{}, wb[2][3]{}, wr = 0.f;
                if (HandBox::WandProbeSegments(wa, wb, &wr) == 2) {
                    float d[3] = { wb[1][0] - wa[1][0], wb[1][1] - wa[1][1], wb[1][2] - wa[1][2] };
                    if (!R::Norm3(d)) d[0] = d[1] = d[2] = 0.f;
                    float bp[3], tp[3], b[3], p[3];
                    for (int j = 0; j < 3; ++j) { bp[j] = wa[0][j] * kU2M - r.org[j]; tp[j] = (wb[1][j] + d[j] * wr) * kU2M - r.org[j]; }
                    toHer(bp, b);
                    toHer(tp, p);
                    bool okc[2];
                    OpenCanals(r, okc);
                    R::HisLine hl;
                    const int  c = R::HisPick(r.canal, okc, b, p, wandWas, hl);
                    TouchNote(r, c, 0, hl.lvl, hl.in);
                }
            }
            TouchFrameEnd(r, a_now);
        }

        std::string OtherFrame(const Rig& r, int a_c, int a_p) {
            const int oc = 1 - a_c;
            if (!r.canalOk[oc] || !r.depLvlMax[oc][a_p] || r.depWhoMax[oc][a_p] != r.depWhoMax[a_c][a_p]) return std::string();
            const double dt = std::fabs(std::chrono::duration<double>(r.depAt[oc][a_p] - r.depAt[a_c][a_p]).count());
            if (!(dt <= 0.1)) return std::string();
            return fmt::format(" (another frame) - {:.2f} s from its deepest in her {} canal: a tip counts in ONE canal per frame", dt, oc ? "anal" : "vaginal");
        }

        void DepthSay(Rig& r, std::chrono::steady_clock::time_point a_now) {
            static constexpr const char* kCanalName[2] = { "vaginal", "anal" };
            static constexpr const char* kRingV[4]     = { "-", "the entrance ring", "the halfway ring", "the deep ring" };
            static constexpr const char* kRingA[3]     = { "-", "the anal entrance ring", "the deep anal ring (a sensor: no mesh there)" };
            std::string s;
            for (int c = 0; c < 2; ++c) {
                if (!r.canalOk[c]) continue;
                const R::Canal& k   = r.canal[c];
                const float     len = k.end - k.mouth, sc = r.lastS;
                auto lvlTxt = [&](int l) {
                    return fmt::format("{} (level {} of {})", c ? kRingA[l < 0 ? 0 : l > 2 ? 2 : l] : (r.inner && l == 1 ? "his inner ring" : kRingV[l < 0 ? 0 : l > 3 ? 3 : l]), l, k.levels);
                };
                auto whoTxt = [](int w) { return w <= 0 ? std::string("your shaft's tip") : fmt::format("your {} hand's finger box {} tip", (w - 1) / 4 ? "left" : "right", (w - 1) % 4); };
                std::string one;
                for (int p = 0; p < 2; ++p) {
                    if (!r.depLvlMax[c][p]) continue;
                    const double ago = std::chrono::duration<double>(a_now - r.depAt[c][p]).count();
                    one += fmt::format("{}{}: deepest {:.2f} u inside ({:.0f} % of her {:.2f} u canal), at {}{}, {:.1f} s ago{} | now {}", one.empty() ? "" : " ; ",
                                       whoTxt(r.depWhoMax[c][p]), r.depMax[c][p] * sc, len > 0.f ? 100.f * r.depMax[c][p] / len : 0.f, len * sc, lvlTxt(r.depLvlMax[c][p]),
                                       r.depMax[c][p] >= len ? " - AT HER CANAL'S END (past her deep ring)" : "", ago, OtherFrame(r, c, p),
                                       r.depLvlNow[c][p] ? fmt::format("{:.2f} u, at {}", r.depNow[c][p] * sc, lvlTxt(r.depLvlNow[c][p])) : std::string("out"));
                }
                if (!one.empty()) s += fmt::format("{}{} canal: {}", s.empty() ? "" : " || ", kCanalName[c], one);
            }
            if (!s.empty())
                logger::info("HPELV DEPTH {:08X} '{}' (10 s): {} || measured from her canal's mouth (her entrance ring's near edge) along its axis, at her size {:.3f} (read only: "
                             "nothing is moved by it) | (B105) a tip counts only up to her canal's END + her wall (vaginal {:.2f} u, anal {:.2f} u past the mouth) and in ONE canal, "
                             "the one whose axis it is nearest; the same per-frame test keeps a body held at its stop while your tip is in her canal{}", r.id, r.name, s, r.lastS,
                             r.canalOk[0] ? (r.canal[0].end - r.canal[0].mouth + r.canal[0].wall) * r.lastS : 0.f,
                             r.canalOk[1] ? (r.canal[1].end - r.canal[1].mouth + r.canal[1].wall) * r.lastS : 0.f,
                             HisByLineOn() && !r.men ? " | (B114) your SHAFT: the opening its line goes in by (through its mouth and past her wall on its side), no far limit [hsGuideByLine 1]" : "");
            for (int c = 0; c < 2; ++c)
                for (int p = 0; p < 2; ++p) { r.depLvlMax[c][p] = 0; r.depMax[c][p] = 0.f; r.depWhoMax[c][p] = -1; }
        }

        constexpr const char* kOpName[2] = { "vaginal", "anal" };
        std::string Your(int a_p) {
            const std::string s = R::PartnerName(a_p);
            return s.rfind("his ", 0) == 0 ? "your " + s.substr(4) : s;
        }
        std::string Whos(std::uint32_t a_by) {
            std::string s;
            for (int p = 0; p < R::kPartners; ++p)
                if (a_by & R::PartnerBit(p)) s += (s.empty() ? std::string() : std::string(" / ")) + Your(p);
            return s.empty() ? std::string("your partner") : s;
        }
        std::string StopAt(const R::Window& a_w, const float a_off[3]) {
            static constexpr const char* kAx[3][2] = { { "out", "in" }, { "around +", "around -" }, { "along +", "along -" } };
            std::string s;
            for (int i = 0; i < 3; ++i) {
                const float d = R::Along(a_w, i, a_off);
                const int   e = d >= a_w.hi[i] - R::kHoldTolU ? 0 : (d <= a_w.lo[i] + R::kHoldTolU ? 1 : -1);
                if (e >= 0) s += fmt::format("{}{}", s.empty() ? "" : " + ", kAx[i][e]);
            }
            return s.empty() ? std::string("-") : s;
        }

        const char* const* HoldNames(const Rig& r) { return r.inner ? R::kHoldGroupNameInner : R::kHoldGroupName; }
        int  ReleaseGroup(const Rig& r, int a_scope, int a_k) { return a_scope <= 0 ? R::OpeningOf(a_k) : (a_scope == 1 ? r.hgrp[a_k] : a_k); }
        int  ReleaseOpening(int a_scope, int a_g) { return a_scope <= 0 ? a_g : (a_scope == 1 ? a_g / R::kSides : R::OpeningOf(a_g)); }
        std::string GroupText(const Rig& r, int a_scope, int a_g) {
            return a_scope <= 0 ? std::string() : (a_scope == 1 ? fmt::format(", {}", HoldNames(r)[a_g]) : fmt::format(", {} alone", r.nm[a_g]));
        }
        std::string HeldWhile(int a_scope, int a_op) {
            return a_scope <= 0 ? fmt::format("while your partner is in her {} opening", kOpName[a_op])
                                : (a_scope == 1 ? fmt::format("while your partner touches that side of her {} opening", kOpName[a_op]) : std::string("while your partner touches it"));
        }
        std::string Untouched(const Rig& r, int a_k, std::chrono::steady_clock::time_point a_now) {
            if (r.touchAt[a_k] == std::chrono::steady_clock::time_point{}) return std::string("untouched since her build");
            return fmt::format("untouched {:.1f} s", std::chrono::duration<double>(a_now - r.touchAt[a_k]).count());
        }
        std::string HeldAt(const Rig& r, int a_k, std::uint32_t a_by) {
            const int s = HoldScope(), op = R::OpeningOf(a_k);
            return s <= 0 ? fmt::format("HELD AT ITS STOP (B105: it stays while {} is in her {} opening)", Whos(a_by), kOpName[op])
                          : (s == 1 ? fmt::format("HELD AT ITS STOP (B106: it stays while {} touches {} - pelvHavokHoldScope 1)", Whos(a_by), HoldNames(r)[r.hgrp[a_k]])
                                    : fmt::format("HELD AT ITS STOP (B106: it stays while {} touches it - pelvHavokHoldScope 2)", Whos(a_by)));
        }

        void LipTeethFrame(Rig& r, const float a_off[kN][3]) {
            float       out[R::kLips];
            int         a = -1, b = -1;
            const float t = R::LipTeeth(a_off, r.win, r.mask, out, a, b);
            for (int k = 0; k < R::kLips; ++k)
                if (((r.mask >> k) & 1u) && out[k] > r.lipOutMaxW[k]) r.lipOutMaxW[k] = out[k];
            if (a >= 0 && t > r.teethMaxW) { r.teethMaxW = t; r.teethA = a; r.teethB = b; }
        }

        std::string StatsP(const Rig& r) {
            std::string lips;
            for (int k = 0; k < R::kLips; ++k)
                if ((r.mask >> k) & 1u) lips += fmt::format("{}{} {:.2f}", lips.empty() ? "" : " / ", R::kBone[k] + 4, r.lipOutMaxW[k]);
            return fmt::format(" | (B106) held untouched (no real contact on the body itself) {} body-frame(s), pelvHavokHoldScope {} | the lips' largest outward offset (u): {} | the "
                               "teeth: the largest outward difference between two neighbour lips {:.2f} u{}",
                               r.holdUntouched, HoldScope(), lips.empty() ? std::string("-") : lips, r.teethMaxW,
                               r.teethA >= 0 ? fmt::format(" ({} / {})", R::kBone[r.teethA] + 4, R::kBone[r.teethB] + 4) : std::string());
        }

        void RestFrame(Rig& r, RE::Actor* a) {
            bool touched = r.wornCheck || r.noMesh;
            for (int k = 0; k < kN && !touched; ++k) touched = r.touchWas[k];
            if (!RestLook::Due(r.rest, touched)) return;
            if (!GateOk(a)) return;
            RestLook::Seen s;
            if (!GrabDiag::RestLookOf(a, s)) return;
            float Rp[9], tp[3], sp = 1.f;
            if (!PelvisNow(r, Rp, tp, &sp)) return;
            float now[RestLook::kNum]{ s.live[0], s.live[1], s.disk[0], s.disk[1], 0.f }, off = 0.f, oldMax = 0.f;
            int   at = -1;
            for (int k = 0; k < kN; ++k) {
                const RE::NiAVObject* nd = r.bone[k].node.get();
                if (!nd) continue;
                const float d[3] = { nd->local.translate.x - r.bone[k].rest.translate.x, nd->local.translate.y - r.bone[k].rest.translate.y, nd->local.translate.z - r.bone[k].rest.translate.z };
                const float l    = R::Len3(d);
                if (!(l <= off)) { off = l; at = k; }
            }
            now[4] = off;
            RE::NiAVObject* const root = a->Get3D(false);
            std::string           olds;
            for (int i = 0; i < RestLook::kOld; ++i) {
                const RE::NiAVObject* nd = i < 4 ? r.vb[i].get() : (root ? root->GetObjectByName(RE::BSFixedString(RestLook::kOldName[i])) : nullptr);
                now[5 + i]               = -1.f;
                olds += fmt::format("{}{} ", i ? ", " : "", RestLook::kOldName[i]);
                if (!nd || !s.oldOk[i]) { olds += !nd ? "not on her" : "not in her body file"; continue; }
                const float w[3] = { nd->world.translate.x - tp[0], nd->world.translate.y - tp[1], nd->world.translate.z - tp[2] };
                float       q[3];
                E::MulVecT(Rp, w, q);
                for (int j = 0; j < 3; ++j) q[j] = q[j] / sp - s.oldRest[i][j];
                now[5 + i] = R::Len3(q);
                if (!(now[5 + i] <= oldMax)) oldMax = now[5 + i];
                olds += fmt::format("{:.2f} ({:+.2f} {:+.2f} {:+.2f})", now[5 + i], q[0], q[1], q[2]);
            }
            if (!RestLook::Say(r.rest, now)) return;
            auto wt = [](float v) { return v >= 0.f ? fmt::format("{:.2f} u", v) : std::string("not read"); };
            logger::info("HPELV REST {:08X} '{}': (B108) untouched for about 2 s | her lip edge at its widest: her LIVE skin {}, her disk record {} | her canal entrance at its widest: her LIVE inner "
                         "mesh {}, her disk record {} | PPB's opening bones off their rest: {:.3f} u at most ({}) | her old genital bones off her body file's rest (her pelvis frame, u): {} | "
                         "bones only add to the live widths: what is drawn differs from them by {:.2f} u at most",
                         r.id, r.name, wt(s.live[0]), wt(s.disk[0]), wt(s.live[1]), wt(s.disk[1]), off, at >= 0 ? r.nm[at] : "-", olds, 2.f * (std::max)(off, oldMax));
        }

        bool HeldShape(int a_hand, R::HeldGeo& a_g) {
            GrabDiag::ObjBoxU b;
            if (!GrabDiag::ObjectBoxU(a_hand == 1, b)) return false;
            std::memcpy(a_g.c, b.c, sizeof a_g.c);
            std::memcpy(a_g.R, b.R, sizeof a_g.R);
            std::memcpy(a_g.h, b.h, sizeof a_g.h);
            a_g.n           = 0;
            a_g.rad         = 0.f;
            auto* higgs     = Interop::GetHiggs();
            void* const hk  = higgs ? E::HkOf(higgs->GetGrabbedRigidBody(a_hand == 1)) : nullptr;
            if (!hk || !E::IsLikelyPointer(hk)) return false;
            auto* const col = static_cast<RE::hkpRigidBody*>(hk)->GetCollidableRW();
            const RE::hkpShape* const sh = col ? col->shape : nullptr;
            static const std::uintptr_t s_vt = REL::Relocation<std::uintptr_t>{ RE::VTABLE_hkpConvexVerticesShape[0] }.address();
            if (!sh || *reinterpret_cast<const std::uintptr_t*>(sh) != s_vt) return true;
            const auto* const cv = static_cast<const RE::hkpConvexVerticesShape*>(sh);
            const int         n  = cv->numVertices;
            if (n < 4 || n > R::kHullMax || cv->rotatedVertices.size() < (n + 3) / 4 || !cv->rotatedVertices.data()) return true;
            float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
            for (int i = 0; i < n; ++i) {
                const auto& f = cv->rotatedVertices.data()[i / 4];
                alignas(16) float x[4], y[4], z[4];
                _mm_store_ps(x, f.x.quad);
                _mm_store_ps(y, f.y.quad);
                _mm_store_ps(z, f.z.quad);
                const float v[3] = { x[i & 3] / kU2M, y[i & 3] / kU2M, z[i & 3] / kU2M };
                for (int j = 0; j < 3; ++j) {
                    a_g.v[i][j] = v[j];
                    lo[j]       = (std::min)(lo[j], v[j]);
                    hi[j]       = (std::max)(hi[j], v[j]);
                }
            }
            float sk[3];
            for (int j = 0; j < 3; ++j) sk[j] = a_g.h[j] - 0.5f * (hi[j] - lo[j]);
            const float r0 = (std::min)((std::min)(sk[0], sk[1]), sk[2]), r1 = (std::max)((std::max)(sk[0], sk[1]), sk[2]);
            if (!(r0 > -0.05f) || !(r1 - r0 < 0.05f)) return true;
            for (int i = 0; i < n; ++i)
                for (int j = 0; j < 3; ++j) a_g.v[i][j] -= 0.5f * (hi[j] + lo[j]);
            a_g.rad = (std::max)(r0, 0.f);
            a_g.n   = n;
            return true;
        }

        float MidX(const Rig& r, int a_op) { return a_op ? r.axes.rimC[0] : (r.slit.ok ? r.slit.cx : r.axes.vagO[0]); }
        int SideThings(Rig& r, RE::Actor* a, R::Thing a_th[R::kThings]) {
            if (!OwnSideOn() || !GateOk(a)) return 0;
            float Rp[9], tp[3], sp = 1.f;
            if (!PelvisNow(r, Rp, tp, &sp)) return 0;
            int  n   = 0;
            auto put = [&](const float a_w[3], float o[3]) {
                const float d[3] = { a_w[0] - tp[0], a_w[1] - tp[1], a_w[2] - tp[2] };
                E::MulVecT(Rp, d, o);
                for (int j = 0; j < 3; ++j) o[j] /= sp;
            };
            auto fin3 = [](const float v[3]) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); };
            if (ShaftOn() && g_shaft.ok && g_shaft.n > 0 && r.shaft && g_shaftLive[r.slot].load(std::memory_order_relaxed)) {
                R::Thing& t = a_th[n];
                const int m = (std::min)(g_shaft.n, R::kThingPieces);
                int       bi = -1, be = 0;
                float     bd = -1.f;
                for (int i = 0; i < m; ++i)
                    for (int e = 0; e < 2; ++e) {
                        const float d = R::Len3(e ? g_shaft.b[i] : g_shaft.a[i]);
                        if (d > bd) { bd = d; bi = i; be = e; }
                    }
                if (bi < 0) bi = 0;
                const float* const q  = be ? g_shaft.b[bi] : g_shaft.a[bi];
                auto               d2 = [&](const float p[3]) { return (p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) + (p[2] - q[2]) * (p[2] - q[2]); };
                int                ord[R::kThingPieces];
                float              far2[R::kThingPieces];
                for (int i = 0; i < m; ++i) {
                    const float c[3] = { 0.5f * (g_shaft.a[i][0] + g_shaft.b[i][0]), 0.5f * (g_shaft.a[i][1] + g_shaft.b[i][1]), 0.5f * (g_shaft.a[i][2] + g_shaft.b[i][2]) };
                    const float f    = d2(c);
                    int         p    = i;
                    while (p > 0 && far2[p - 1] > f) { far2[p] = far2[p - 1]; ord[p] = ord[p - 1]; --p; }
                    far2[p] = f;
                    ord[p]  = i;
                }
                auto world = [&](const float p[3], float o[3]) {
                    float w[3];
                    E::MulVec(g_shaft.R0, p, w);
                    for (int j = 0; j < 3; ++j) w[j] = (g_shaft.P0[j] + w[j]) / kU2M;
                    put(w, o);
                };
                bool ok = true;
                for (int i = 0; i < m; ++i) {
                    const int  s    = ord[i];
                    const bool flip = d2(g_shaft.b[s]) < d2(g_shaft.a[s]);
                    R::Piece&  p    = t.p[i];
                    p.box           = false;
                    world(flip ? g_shaft.b[s] : g_shaft.a[s], p.a);
                    world(flip ? g_shaft.a[s] : g_shaft.b[s], p.b);
                    p.r = g_shaft.r[s] / (kU2M * sp);
                    ok  = ok && fin3(p.a) && fin3(p.b) && std::isfinite(p.r) && p.r > 0.f;
                }
                t.kind = R::kPShaft;
                t.who  = 0;
                t.n    = m;
                t.r    = g_shaft.r[bi] / (kU2M * sp);
                world(q, t.tip);
                if (ok && fin3(t.tip)) ++n;
            }
            for (int h = 0; h < 2; ++h)
                for (int g = 0; g < 2; ++g) {
                    R::Thing& t = a_th[n];
                    t.n         = 0;
                    bool ok     = true;
                    for (int b = 0; b < 2 && ok; ++b) {
                        float c[3], Rb[9], hf[3];
                        if (!HandBox::BoxFrameU(h, (g ? 3 : 1) - b, c, Rb, hf)) { ok = b > 0; break; }
                        R::Piece& p = t.p[b];
                        p.box       = true;
                        p.r         = 0.f;
                        put(c, p.c);
                        for (int i = 0; i < 3; ++i) {
                            const float ax[3] = { Rb[i], Rb[3 + i], Rb[6 + i] };
                            E::MulVecT(Rp, ax, p.ax[i]);
                            p.h[i] = hf[i] / sp;
                            ok     = ok && fin3(p.ax[i]) && std::isfinite(p.h[i]) && p.h[i] > 0.f;
                        }
                        const float in = b ? 0.f : (std::min)((std::min)(p.h[0], p.h[1]), p.h[2]);
                        for (int j = 0; j < 3; ++j) { p.a[j] = p.c[j] + (p.h[2] - in) * p.ax[2][j]; p.b[j] = p.c[j] - p.h[2] * p.ax[2][j]; }
                        ok = ok && fin3(p.c);
                        if (!b) { t.r = in; for (int j = 0; j < 3; ++j) t.tip[j] = p.a[j]; }
                        if (ok) ++t.n;
                    }
                    if (!ok || !t.n) continue;
                    t.kind = R::kPFinger;
                    t.who  = 1 + 2 * h + g;
                    ++n;
                }

            for (int q = 0; q < 4; ++q) {
                const int     h  = q & 1;
                R::HeldEnd&   e  = r.heldEnd[q];
                std::uint32_t id = 0;
                static R::HeldGeo g;
                if (SideHeldOn() && !HandBox::HiggsAway(h) && !HandBox::HandLost(h)) {
                    if (q < 2) {
                        id = g_held[h].load(std::memory_order_relaxed);
                        if (id && (R::PartnerOf(id, 0u, 0u, 0u) != R::kPHeld || !HeldShape(h, g))) id = 0;
                    } else if (!((g_refused.load(std::memory_order_relaxed) >> (h ? 5u : 3u)) & 1u) && !PpbShlong::PlayerHoldsShaft(h)) {

                        GrabDiag::ObjBoxU b;
                        if (GrabDiag::HandSlabBoxU(h == 1, b)) {
                            std::memcpy(g.c, b.c, sizeof g.c);
                            std::memcpy(g.R, b.R, sizeof g.R);
                            std::memcpy(g.h, b.h, sizeof g.h);
                            g.n = 0;
                            id  = 1u;
                        }
                    }
                }

                auto sideSizeU = [](bool a_hull, int a_q, float a_pairU, const float a_h[3]) -> float {
                    return (a_hull && a_q < 2 && a_pairU > 0.f && std::isfinite(a_pairU)) ? a_pairU : MouthGateRule::AvgFull(a_h);
                };

                const bool hullSize = !(ObjectHold::g_tune.heldHullSize <= 0.5f);
                float      pairU    = -1.f;
                if (id && q < 2 && hullSize) {
                    static PpbApi::ProbeView s_pv[16];
                    const int                np = PpbApi::CopyProbes(s_pv, 16);
                    for (int i = 0; i < np; ++i)
                        if (s_pv[i].cls == 2 && s_pv[i].wand == h) { pairU = s_pv[i].sizeAvgU; break; }
                }
                if (id && (!MouthGateRule::BoxRead(true, g.h) || !(sideSizeU(hullSize, q, pairU, g.h) <= ObjectHold::MouthGateSizeU()))) id = 0;
                R::Piece whole;
                whole.box = true;
                float d[3]{};
                if (id) {
                    put(g.c, whole.c);
                    bool ok = fin3(whole.c);
                    for (int i = 0; i < 3; ++i) {
                        const float ax[3] = { g.R[i], g.R[3 + i], g.R[6 + i] };
                        E::MulVecT(Rp, ax, whole.ax[i]);
                        whole.h[i]    = g.h[i] / sp;
                        r.heldW[q][i] = 2.f * g.h[i];
                        ok            = ok && fin3(whole.ax[i]);
                    }
                    int   c  = -1;
                    float cd = 1e30f;
                    for (int k = 0; k < 2 && ok; ++k) {
                        if (!r.canalOk[k]) continue;
                        const float x = R::PointBoxDist(whole, r.canal[k].o);
                        if (x < cd) { cd = x; c = k; }
                    }
                    if (c < 0 || !(cd < R::kHeldNearU)) id = 0;
                    else for (int i = 0; i < 3; ++i) d[i] = R::Dot3(whole.ax[i], r.canal[c].x);
                }
                if (!id) { e = R::HeldEnd{}; continue; }
                R::HeldEndStep(e, id, whole.h, d);
                float     sc[R::kHullSlices][3], sh[R::kHullSlices][3];
                const int m = R::HeldSlices(g, e, sc, sh);
                R::Thing& t = a_th[n];
                for (int s = 0; s < m; ++s) {
                    R::Piece& p = t.p[s];
                    p           = whole;
                    for (int i = 0; i < 3; ++i) {
                        p.h[i] = sh[s][i] / sp;
                        for (int j = 0; j < 3; ++j) p.c[j] += sc[s][i] / sp * whole.ax[i][j];
                    }
                    for (int j = 0; j < 3; ++j) {
                        const float x = e.sg * p.h[e.ax] * whole.ax[e.ax][j];
                        p.a[j]        = p.c[j] + x;
                        p.b[j]        = p.c[j] - x;
                    }
                }
                const R::Piece& p0 = t.p[0];
                t.r                = (std::min)((std::min)(p0.h[(e.ax + 1) % 3], p0.h[(e.ax + 2) % 3]), whole.h[e.ax]);
                for (int j = 0; j < 3; ++j) t.tip[j] = p0.a[j] - t.r * e.sg * whole.ax[e.ax][j];
                std::memcpy(t.p[0].a, t.tip, sizeof t.tip);
                t.n    = m;
                t.kind = q < 2 ? R::kPHeld : (h ? R::kPHiggsL : R::kPHiggsR);
                t.who  = 5 + q;
                ++n;
            }
            return n;
        }
        const char* ThingName(int a_who) {
            static constexpr const char* kN2[R::kThings] = { "your shaft", "your right index finger", "your right hand's other fingers", "your left index finger", "your left hand's other fingers",
                                                                  "your right held object", "your left held object", "your right HIGGS hand", "your left HIGGS hand" };
            return a_who >= 0 && a_who < R::kThings ? kN2[a_who] : "?";
        }

        void ThingsNote(Rig& r, const R::Thing* a_th, int a_n) {
            for (int i = 0; i < a_n; ++i) {
                int   best = -1;
                float bw   = 1e30f, bin = 0.f;
                for (int c = 0; c < 2; ++c) {
                    if (!r.canalOk[c]) continue;
                    const float v[3] = { a_th[i].tip[0] - r.canal[c].o[0], a_th[i].tip[1] - r.canal[c].o[1], a_th[i].tip[2] - r.canal[c].o[2] };
                    const float d    = R::Dot3(v, r.canal[c].x);
                    const float w[3] = { v[0] - d * r.canal[c].x[0], v[1] - d * r.canal[c].x[1], v[2] - d * r.canal[c].x[2] };
                    const float l    = R::Len3(w);
                    if (l < bw) { bw = l; best = c; bin = d - r.canal[c].mouth; }
                }
                if (best < 0 || !(bw < 4.f) || !(bin > -4.f)) continue;
                r.thingWho[r.nThing]  = a_th[i].who;
                r.thingOp[r.nThing]   = best;
                r.thingSide[r.nThing] = a_th[i].tip[0] - MidX(r, best);
                r.thingIn[r.nThing]   = bin;
                ++r.nThing;
            }
        }
        std::string ThingsText(const Rig& r) {
            std::string s;
            for (int i = 0; i < r.nThing; ++i)
                s += fmt::format("{}{}'s end {:.2f} u to her {} of her {} middle, {:.2f} u {} its mouth", s.empty() ? " | (B109) " : ", ", ThingName(r.thingWho[i]), std::fabs(r.thingSide[i]) * r.lastS,
                                 r.thingSide[i] >= 0.f ? "right" : "left", kOpName[r.thingOp[i]], std::fabs(r.thingIn[i]) * r.lastS, r.thingIn[i] >= 0.f ? "past" : "before");
            return s;
        }

        void SideNote(Rig& r, int a_k, int a_ev, const float a_off[3], const R::Thing* a_th, int a_n) {
            const R::Side& s   = r.side[a_k];
            const float    out = R::Along(r.win[a_k], 0, a_off);
            if (s.on) ++r.sideFrames;
            if (a_ev == R::kSideOn) {
                ++r.sideOns;
                if (s.round) ++r.sideAgains;
                std::string who;
                for (int i = 0; i < a_n; ++i)
                    if ((s.by >> static_cast<std::uint32_t>(a_th[i].who)) & 1u) who += (who.empty() ? "" : " + ") + std::string(ThingName(a_th[i].who));
                r.sideOnTxt += fmt::format("{}{} (out {:+.2f} u, in front of {}{})", r.sideOnTxt.empty() ? "" : " | ", r.nm[a_k], out, who.empty() ? "?" : who, s.round ? ", AGAIN: it had fallen back" : "");
            } else if (a_ev == R::kSideDone) {
                ++r.sideDones;
                r.sideSumS += s.t;
                r.sideMaxS = (std::max)(r.sideMaxS, s.t);
                r.sideDoneTxt += fmt::format("{}{} in {:.2f} s (out {:+.2f} -> {:+.2f} u)", r.sideDoneTxt.empty() ? "" : " | ", r.nm[a_k], s.t, s.from, s.at);
            } else if (a_ev == R::kSideLeft) {
                ++r.sideLefts;
                r.sideLeftTxt += fmt::format("{}{} (out {:+.2f} u)", r.sideLeftTxt.empty() ? "" : " | ", r.nm[a_k], out);
            }
        }

        void RoomNote(Rig& r, int a_k, int a_was, const float a_off[3], const R::Thing* a_th, int a_n) {
            const R::Side& s = r.side[a_k];
            if (s.way) {
                ++r.roomFrames;
                r.roomMaxW = (std::max)(r.roomMaxW, std::fabs(R::Along(r.win[a_k], 0, a_off)));
            }
            if (s.way == a_was) return;
            std::string who;
            for (int i = 0; i < a_n; ++i)
                if ((s.by >> static_cast<std::uint32_t>(a_th[i].who)) & 1u) who += (who.empty() ? "" : " + ") + std::string(ThingName(a_th[i].who));
            if (who.empty()) who = "your thing";
            r.sideRoomTxt += r.sideRoomTxt.empty() ? "" : " | ";
            if (!s.way) r.sideRoomTxt += fmt::format("{} back inside its own room", r.nm[a_k]);
            else if (s.way == 2) r.sideRoomTxt += fmt::format("{} moves out of the way, {:.2f} u inward (its own room there {:.2f}): {} stands in her vagina", r.nm[a_k], s.most, -r.win[a_k].lo[0], who);
            else r.sideRoomTxt += fmt::format("{} goes farther {} than its own {:.2f} u: {} leaves it no place inside it", r.nm[a_k], s.way > 0 ? "out" : "in", s.way > 0 ? r.win[a_k].hi[0] : -r.win[a_k].lo[0], who);
        }

        void SideSay(Rig& r, std::chrono::steady_clock::time_point a_now) {
            if (r.sideWide & ~r.sideWideSaid) {
                std::string s;
                for (int i = 5; i < R::kThings; ++i)
                    if (((r.sideWide & ~r.sideWideSaid) >> i) & 1u) s += fmt::format("{}{} ({:.1f} x {:.1f} x {:.1f} u)", s.empty() ? "" : ", ", ThingName(i), r.heldW[i - 5][0], r.heldW[i - 5][1], r.heldW[i - 5][2]);
                r.sideWideSaid |= r.sideWide;
                logger::info("HPELV SIDE WIDE {:08X} '{}': (B110) {} - small enough to touch her, too wide to stand beside a capsule inside that capsule's own room: it is not carried round it", r.id, r.name, s);
            }
            if (r.nThing == 0) r.sideWideSaid = 0;
            r.sideWide = 0;
            if (r.sideOnTxt.empty() && r.sideDoneTxt.empty() && r.sideLeftTxt.empty() && r.sideFreeTxt.empty() && r.sideRoomTxt.empty()) return;
            if (a_now - r.saidSide < std::chrono::milliseconds(250)) return;
            r.saidSide = a_now;
            if (!r.sideOnTxt.empty()) logger::info("HPELV SIDE ON {:08X} '{}': {} - carried round it to its own side (pelvHavokOwnSide 1){}", r.id, r.name, r.sideOnTxt, ThingsText(r));
            if (!r.sideDoneTxt.empty()) logger::info("HPELV SIDE DONE {:08X} '{}': {} - round, on its own side now", r.id, r.name, r.sideDoneTxt);
            if (!r.sideLeftTxt.empty()) logger::info("HPELV SIDE OFF {:08X} '{}': {} - your thing left her before it was round (its spring takes it home)", r.id, r.name, r.sideLeftTxt);
            if (!r.sideFreeTxt.empty()) logger::info("HPELV SIDE FREE {:08X} '{}': {} - not held inward any more: your thing is inside, past it (its spring takes it home)", r.id, r.name, r.sideFreeTxt);
            if (!r.sideRoomTxt.empty()) logger::info("HPELV SIDE ROOM {:08X} '{}': (B110) {} (pelvHavokSideRoom 1)", r.id, r.name, r.sideRoomTxt);
            r.sideRoomTxt.clear();
            r.sideOnTxt.clear();
            r.sideDoneTxt.clear();
            r.sideLeftTxt.clear();
            r.sideFreeTxt.clear();
        }
        void HoldFrame(Rig& r, RE::Actor* a, const float a_off[kN][3], const std::uint32_t* a_tb, const std::uint32_t* a_ow, bool a_reseat, float a_dt) {
            const bool          fp    = r.frontPush != 0 && GateOk(a);
            bool                fpAny = false;
            const bool          on    = HoldOn();
            const std::uint32_t pw    = g_partWand.load(std::memory_order_relaxed), ph = g_partHead.load(std::memory_order_relaxed);
            const std::uint32_t owner = g_owner[r.slot].load(std::memory_order_relaxed);
            bool                real[kN]{};
            int                 part[kN];
            for (int k = 0; k < kN; ++k) {
                real[k] = ((r.mask >> k) & 1u) && (a_tb[k] & (LR::kTouchOverlap | LR::kTouchImpulse)) != 0u;
                part[k] = real[k] ? R::PartnerOf(a_ow[k], owner, pw, ph) : -1;
            }
            real[R::kWallBody] = real[R::kWallBody] && r.side[R::kWallBody].way != 2;
            if (!real[R::kWallBody]) part[R::kWallBody] = -1;
            std::uint32_t tips[2];
            for (int op = 0; op < 2; ++op) {
                tips[op] = 0;
                if (r.depLvlNow[op][0]) tips[op] |= R::PartnerBit(R::kPShaft);
                if (r.depLvlNow[op][1]) tips[op] |= R::PartnerBit(R::kPFinger);
            }

            const int     scope = HoldScope();
            std::uint32_t present[kN];
            R::PresentByScope(scope, real, part, r.mask, tips, present, r.hgrp);
            const auto    tNow = std::chrono::steady_clock::now();
            for (int k = 0; k < kN; ++k)
                if (real[k]) r.touchAt[k] = tNow;
            const float   m = r.sBuild * kU2M;
            std::string   sayOn[2];
            int           nOff[kN]{};
            std::uint32_t offBy[kN]{};
            std::string   offTxt[kN];

            const std::uint32_t his = R::PartnerBit(R::kPFinger) | R::PartnerBit(R::kPShaft) |
                                      (SideHeldOn() ? R::PartnerBit(R::kPHeld) | R::PartnerBit(R::kPHiggsR) | R::PartnerBit(R::kPHiggsL) : 0u);
            bool                own = false;
            for (int k = 0; k < kN && !own; ++k) own = (present[k] & his) != 0u || r.side[k].on || r.side[k].round;
            static R::Thing th[R::kThings];
            const int       nTh = own && !a_reseat ? SideThings(r, a, th) : 0;
            float           row[R::kThings]{};
            r.nThing            = 0;
            const bool      fit = HoldFitOn() && GateOk(a);
            if (own) ThingsNote(r, th, nTh);
            std::uint32_t   here[2]{};

            if (nTh && SideRoomOn())
                for (int i = 0; i < nTh; ++i)
                    if (const int o = th[i].kind == R::kPFinger ? -1 : R::OpeningAt(th[i], r.axes, -th[i].r); o >= 0) here[o] |= 1u << i;
            for (int k = 0; k < kN; ++k) {
                if (!((r.mask >> k) & 1u)) continue;
                const int op = R::OpeningOf(k);
                R::HoldIn in;
                in.on      = on;
                in.real    = real[k];
                in.partner = part[k];
                in.present = present[k];
                in.release = a_reseat || ((r.dark >> static_cast<std::uint32_t>(op)) & 1u) != 0u;

                R::Window we = r.win[k], wt = r.win[k];
                if (fp && R::FrontPushBody(k)) {
                    we = R::FrontPushWindow(r.push[k], r.win[k], a_off[k], real[k] && part[k] != R::kPShaft && !in.release, present[k] != 0u && !in.release);
                    float     sg = 0.f;
                    const int fi = R::ForwardAxis(r.win[k], sg);
                    if (fi >= 0) { wt.lo[fi] = we.lo[fi]; wt.hi[fi] = we.hi[fi]; }
                    if (!r.hold[k].held && !R::AtStop(wt, a_off[k], R::kHoldTolU)) in.real = false;
                    if (r.push[k].on && fi >= 0) {
                        fpAny = true;
                        ++r.pushFrames;
                        const float f = sg * R::Along(r.win[k], fi, a_off[k]);
                        r.pushMaxE    = (std::max)(r.pushMaxE, f);
                        r.pushMaxW    = (std::max)(r.pushMaxW, f);
                    }
                }
                r.wlive[k] = wt;
                bool sideFree = false;
                if (own && R::SideBody(k)) {
                    if (in.release && (a_reseat || !r.side[k].way)) r.side[k] = R::Side{};
                    else {
                        for (int i = 0; i < nTh; ++i) row[i] = R::RowSide(k, r.inner, r.B, r.rad, MidX(r, 0), th[i].tip);
                        R::SideIn si;
                        si.th = th; si.n = nTh; si.row = row;
                        si.A = r.A[k]; si.B = r.B[k]; si.X = op ? r.axes.anaX : r.axes.vagX; si.off = a_off[k];
                        si.rc = r.rad[k]; si.dt = a_dt; si.hz = Hz();
                        si.real    = real[k];
                        si.present = present[k];
                        si.wide    = &r.sideWide;
                        si.room    = SideRoomOn();
                        si.near1   = op != 0;
                        si.here    = here[op ? 1 : 0];
                        bool      way = false;
                        const bool was = r.side[k].on;
                        const int  wayWas = r.side[k].way;
                        int        se  = R::kSideNone;
                        if (r.side[k].way && (in.release || !si.room)) {
                            if (R::RoomHome(r.side[k], r.win[k], si, we, in)) r.side[k] = R::Side{};
                        } else if (!(k == R::kWallBody && si.room && R::WallStep(r.side[k], r.win[k], r.axes, si, we, in)))
                            se = R::SideStep(r.side[k], r.win[k], si, r.hold[k], we, in, way);
                        if (wayWas || r.side[k].way) RoomNote(r, k, wayWas, a_off[k], th, nTh);
                        sideFree       = in.release;

                        if (was && !r.side[k].on) R::FrontPushFit(r.push[k], r.win[k], a_off[k], se == R::kSideLeft ? &we : nullptr);
                        if (way) ++r.sideInWay;
                        SideNote(r, k, se, a_off[k], th, nTh);
                    }
                }
                if (fit) R::HoldFit(r.hold[k], we);
                const std::uint32_t byWas = r.hold[k].by;
                void* const         sd    = r.sd[k];
                R::HoldCount        n;
                const int           ev    = R::HoldStep(r.hold[k], we, a_off[k], in,
                                                        [sd, m](int a_i, float a_lo, float a_hi) { return sd != nullptr && E::SetSlideLimit(sd, a_i, a_lo * m, a_hi * m); }, n);
                r.holdWrites += n.writes;
                r.holdFails += n.fails;
                if (r.hold[k].held) ++r.holdFrames;
                if (r.hold[k].held && !real[k]) ++r.holdUntouched;
                if (ev == R::kHoldOn) {
                    ++r.holdOns;
                    sayOn[op] += fmt::format("{}{} by {} at its {} stop (out {:+.2f}, around {:+.2f}, along {:+.2f} u)", sayOn[op].empty() ? "" : " | ", r.nm[k], Your(part[k]),
                                             StopAt(wt, a_off[k]), R::Along(r.win[k], 0, a_off[k]), R::Along(r.win[k], 1, a_off[k]), R::Along(r.win[k], 2, a_off[k]));
                } else if (ev == R::kHoldOff && sideFree) {
                    ++r.holdOffs;
                    if (!r.side[k].on) r.sideFreeTxt += fmt::format("{}{}", r.sideFreeTxt.empty() ? "" : ", ", r.nm[k]);
                } else if (ev == R::kHoldOff) {
                    ++r.holdOffs;
                    const int gi = ReleaseGroup(r, scope, k);
                    ++nOff[gi];
                    offBy[gi] |= byWas;
                    offTxt[gi] += fmt::format("{}{} {}", offTxt[gi].empty() ? "" : ", ", r.nm[k], Untouched(r, k, tNow));
                } else if (ev == R::kHoldRefused) {
                    ++r.holdRefusedN;
                    if (!r.holdRefSaid)
                        logger::warn("HPELV HOLD REFUSED {:08X} '{}': {}'s stop could not be written (Engine::SetSlideLimit refused its slide data) - that body is B104 (its spring "
                                     "home) until she is built again; every refusal is counted in HPELV STATS", r.id, r.name, r.nm[k]);
                    r.holdRefSaid = true;
                }
            }

            if (const bool loose = r.side[R::kWallBody].way == 2; loose != r.wallLoose) {
                for (void* t : r.wallTie)
                    if (t) E::SetTieStrength(t, loose ? 0.f : r.tieK);
                r.wallLoose = loose;
            }
            SideSay(r, tNow);
            if (fpAny != r.pushOn) {
                if (fpAny && tNow - r.saidPush >= std::chrono::milliseconds(500)) {
                    r.saidPush = tNow;
                    r.pushSaid = true;
                    logger::info("HPELV FRONT PUSH ON {:08X} '{}': (B108) a push toward her front - her front capsules move with it (pelvHavokFrontPush 1)", r.id, r.name);
                } else if (!fpAny && r.pushSaid) {
                    r.pushSaid = false;
                    logger::info("HPELV FRONT PUSH OFF {:08X} '{}': (B108) nothing pushes her front now - it moved up to {:.2f} u forward with the push; her front goes home", r.id, r.name, r.pushMaxE);
                }
                r.pushOn = fpAny;
                if (!fpAny) r.pushMaxE = 0.f;
            }
            for (int op = 0; op < 2; ++op)
                if (!sayOn[op].empty())
                    logger::info("HPELV HOLD ON {:08X} '{}': {} - held where it was left {} (all three directions; pelvHavokHoldAtStop 1, pelvHavokHoldScope {})",
                                 r.id, r.name, sayOn[op], HeldWhile(scope, op), scope);
            for (int gi = 0; gi < kN; ++gi) {
                if (!nOff[gi]) continue;
                const int         op   = ReleaseOpening(scope, gi);
                const bool        gate = ((r.dark >> static_cast<std::uint32_t>(op)) & 1u) != 0u;
                const std::string why  = a_reseat ? std::string("a RESEAT put her bodies back on her pelvis")
                                       : gate     ? std::string("her dress gate closed it")
                                       : !on      ? std::string("pelvHavokHoldAtStop 0")
                                                  : Whos(offBy[gi]) + (scope == 1 ? " left that side" : " left it");
                logger::info("HPELV HOLD OFF {:08X} '{}' {} opening{}: {} - {} bod{} home ({}) (every stop of it open at once; its spring takes it home; pelvHavokHoldScope {})", r.id,
                             r.name, kOpName[op], GroupText(r, scope, gi), why, nOff[gi], nOff[gi] == 1 ? "y" : "ies", offTxt[gi], scope);
            }
        }

        void FrontFrame(Rig& r, const float a_off[kN][3], float a_drawn[kN][3]) {
            if (!FrontOn() || !r.frontOk) return;
            bool any = false;
            for (int k = 0; k < kN; ++k) {
                if (!((r.mask >> k) & 1u) || !R::FrontBody(k, r.inner)) continue;
                const float rem = R::FrontDraw(a_off[k], r.frontN, a_drawn[k]);
                if (rem > r.frontRemW[k]) r.frontRemW[k] = rem;
                any = any || rem > 0.f;
            }
            if (any) ++r.frontFrames;
        }

        constexpr bool SameNameB126(const char* a_x, const char* a_y) { return *a_x == *a_y && (*a_x == '\0' || SameNameB126(a_x + 1, a_y + 1)); }
        static_assert(R::kGenital == 4 && RestLook::kOld >= R::kGenital && SameNameB126(R::kGenitalName[0], RestLook::kOldName[0]) && SameNameB126(R::kGenitalName[1], RestLook::kOldName[1]) &&
                          SameNameB126(R::kGenitalName[2], RestLook::kOldName[2]) && SameNameB126(R::kGenitalName[3], RestLook::kOldName[3]),
                      "B126: her 4 old genital bones (PelvisRule kGenitalName) must be RestLook's first 4 old bones, in the same order");
        void GenRestFromFile(Rig& r, RE::Actor* a, RE::NiUpdateData& a_ud) {
            namespace GR = PpbPelvis::GenRest;
            auto kept = [&](const char* a_why) {
                logger::info("HPELV GENITAL REST {:08X} '{}': (B126) {} - her old genital bones keep their local of now as their rest (B125's; hpGenRestFromFile 1)", r.id, r.name, a_why);
            };
            if (!GateOk(a)) return kept("the age gate (her AND you) did not answer yes");
            RestLook::Seen s;
            if (!GrabDiag::RestLookOf(a, s)) return kept(s.why && *s.why ? s.why : "her body file's rest is not read");
            float Rp[9], tp[3], sp = 1.f;
            if (!PelvisNow(r, Rp, tp, &sp)) return kept("her pelvis frame is not a number");
            GR::Frame pel;
            std::memcpy(pel.R, Rp, sizeof pel.R);
            std::memcpy(pel.t, tp, sizeof pel.t);
            pel.s = sp;
            std::string txt;
            int         put = 0;
            float       most = 0.f;
            for (int i = 0; i < R::kGenital; ++i) {
                Out& g = r.gen[i];
                txt += fmt::format("{}{} ", i ? ", " : "", R::kGenitalName[i]);
                if (!g.node || !g.node->parent) { txt += "not on her"; continue; }
                if (!s.oldOk[i]) { txt += "not in her body file (its local kept)"; continue; }
                const RE::NiTransform& PWt = g.node->parent->world;
                GR::Frame par;
                for (int x = 0; x < 3; ++x)
                    for (int y = 0; y < 3; ++y) par.R[3 * x + y] = PWt.rotate.entry[x][y];
                par.t[0] = PWt.translate.x;
                par.t[1] = PWt.translate.y;
                par.t[2] = PWt.translate.z;
                par.s    = PWt.scale;
                float L[3];
                if (!GR::LocalOf(s.oldRest[i], pel, par, L)) { txt += "a frame not a number (its local kept)"; continue; }
                const float was[3] = { g.rest.translate.x, g.rest.translate.y, g.rest.translate.z };
                g.rest.translate.x = L[0];
                g.rest.translate.y = L[1];
                g.rest.translate.z = L[2];
                const float mv = GR::MovedU(was, L, pel, par);
                txt += fmt::format("{:.2f} u back", mv);
                if (mv > most) most = mv;
                if (SameXf(g.node->local, g.rest)) continue;
                g.node->local = g.rest;
                g.node->UpdateDownwardPass(a_ud, 0);
                g.last = g.rest;
                g.mine = true;
                ++put;
            }
            logger::info("HPELV GENITAL REST {:08X} '{}': (B126) her old genital bones armed at her BODY FILE's rest (hpGenRestFromFile 1), {} put there now: {} | {:.2f} u at most "
                         "(the HPELV REST numbers they stood off by) | each bone's turn and scale as they stood (her file gives a place only)", r.id, r.name, put, txt, most);
        }
        void GenitalFrame(Rig& r, RE::Actor* a, const float a_drawn[kN][3], bool a_snap) {
            RE::NiUpdateData ud{};
            const bool       on = GenitalOn() && r.genOk && r.silenced && !r.noMesh && r.pelvis;
            if (!on) {
                for (int i = 0; i < R::kGenital; ++i)
                    if (r.gen[i].wrote) WriteNode(r, r.gen[i], nullptr, true, ud, R::kGenitalName[i]);
                r.genArmed = false;
                return;
            }
            if (!r.genArmed) {
                for (int i = 0; i < R::kGenital; ++i)
                    if (JobPending(r.id, 0, kCbpcNames[i])) return;
                if (JobPending(r.id, 2, nullptr)) return;
                for (auto& g : r.gen) {
                    if (!g.node) continue;
                    g.rest  = g.node->local;
                    g.wrote = g.foreign = g.mine = false;
                }
                const bool fromFile = ObjectHold::HpGenRestFromFileOn();
                if (fromFile) GenRestFromFile(r, a, ud);
                r.genArmed = true;
                if (!r.genSaid)
                    logger::info("HPELV GENITAL {:08X} '{}': (B107) her silence is answered - her old genital bones follow PPB's drawn bones from now ({})", r.id, r.name,
                                 fromFile ? "B126: their rest = her body file's, see HPELV GENITAL REST" : "their rest = their local now");
                r.genSaid = true;
            }
            float g4[R::kGenital][3];
            R::GenitalMove(r.genMix, a_drawn, r.mask, g4);
            float Rp[9], tp[3], sp = 1.f;
            if (!PelvisNow(r, Rp, tp, &sp)) return;
            for (int i = 0; i < R::kGenital; ++i) {
                Out& g = r.gen[i];
                if (!g.node || !g.node->parent) continue;
                float dW[3], v[3] = { g4[i][0] * sp, g4[i][1] * sp, g4[i][2] * sp };
                E::MulVec(Rp, v, dW);
                const RE::NiTransform& PWt = g.node->parent->world;
                float Rq[9];
                for (int a = 0; a < 3; ++a)
                    for (int b = 0; b < 3; ++b) Rq[3 * a + b] = PWt.rotate.entry[a][b];
                float dL[3];
                E::MulVecT(Rq, dW, dL);
                const float ps = (std::isfinite(PWt.scale) && PWt.scale > 0.01f) ? PWt.scale : 1.f;
                for (float& x : dL) x /= ps;
                const float gl = R::Len3(g4[i]);
                if (gl > r.genMaxW) r.genMaxW = gl;
                if (WriteNode(r, g, dL, a_snap, ud, R::kGenitalName[i])) ++r.genWrites;
            }
        }

        PpbPelvis::Men::Pose PoseOf(const RE::NiTransform& a_x) {
            PpbPelvis::Men::Pose p;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) p.v[3 * i + j] = a_x.rotate.entry[i][j];
            p.v[9]  = a_x.translate.x;
            p.v[10] = a_x.translate.y;
            p.v[11] = a_x.translate.z;
            p.v[12] = a_x.scale;
            return p;
        }
        void MenFrame(Rig& r, RE::Actor* a, const float a_drawn[kN][3], bool a_snap) {
            namespace Mn = PpbPelvis::Men;
            Mn::Pose rest[Mn::kBones], now[Mn::kBones];
            for (int b = 0; b < Mn::kBones; ++b) {
                if (!r.gen[b].node) return;
                rest[b] = PoseOf(r.gen[b].rest);
                now[b]  = PoseOf(r.gen[b].node->local);
            }
            const bool wasOther = r.menTurn.other;
            if (!Mn::MayWrite(r.menTurn, rest, now)) {
                for (auto& g : r.gen) g.wrote = false;
                if (!wasOther) {
                    ++r.menOthers;
                    logger::info("HPELV MEN OTHER {:08X} '{}': another writer moves his 4 anus bones (PPA in a scene, Anatomica's after-sex wink) - PPB waits: it writes none of them until all four are back "
                                 "at their rest (his Havok bodies still stand and still meet you)", r.id, r.name);
                }
                return;
            }
            if (wasOther) logger::info("HPELV MEN OTHER {:08X} '{}': his 4 anus bones are back at their rest - PPB moves them again", r.id, r.name);
            const bool gate  = GateOk(a) && AdultMan(a);
            const bool rest0 = a_snap || !gate;
            float      off6[6][3]{};
            for (int k = 0; k < 6; ++k)
                if ((r.mask >> (R::kFirstRim + k)) & 1u) std::memcpy(off6[k], a_drawn[R::kFirstRim + k], sizeof off6[k]);
            float g4[Mn::kBones][3];
            Mn::BoneMove(off6, g4);
            float Rp[9], tp[3], sp = 1.f;
            if (!PelvisNow(r, Rp, tp, &sp)) return;
            RE::NiUpdateData ud{};
            for (int b = 0; b < Mn::kBones; ++b) {
                Out& g = r.gen[b];
                if (!g.node->parent) continue;
                if (rest0 && !r.menTurn.wrote[b]) continue;
                RE::NiTransform x = g.rest;
                if (!rest0) {
                    float dW[3], v[3] = { g4[b][0] * sp, g4[b][1] * sp, g4[b][2] * sp };
                    E::MulVec(Rp, v, dW);
                    const RE::NiTransform& PWt = g.node->parent->world;
                    float Rq[9];
                    for (int i = 0; i < 3; ++i)
                        for (int j = 0; j < 3; ++j) Rq[3 * i + j] = PWt.rotate.entry[i][j];
                    float dL[3];
                    E::MulVecT(Rq, dW, dL);
                    const float ps = (std::isfinite(PWt.scale) && PWt.scale > 0.01f) ? PWt.scale : 1.f;
                    if (!std::isfinite(dL[0]) || !std::isfinite(dL[1]) || !std::isfinite(dL[2])) continue;
                    x.translate.x += dL[0] / ps;
                    x.translate.y += dL[1] / ps;
                    x.translate.z += dL[2] / ps;
                    const float gl = R::Len3(g4[b]);
                    if (gl > r.menMaxW) r.menMaxW = gl;
                }
                if (r.menTurn.wrote[b] && SameXf(x, g.last)) continue;
                g.node->local = x;
                g.node->UpdateDownwardPass(ud, 0);
                g.last             = x;
                g.wrote            = !rest0;
                g.mine             = true;
                r.menTurn.last[b]  = PoseOf(x);
                r.menTurn.wrote[b] = !rest0;
                ++r.menWrites;
                ++r.boneWrites;
            }
        }

        void CarryFrame(Rig& r, const float a_off[kN][3], float a_t[kN]) {
            for (int k = 0; k < kN; ++k) a_t[k] = 0.f;
            if (!HoleFirstOn()) return;
            float best = 0.f;
            int   bk = -1, bb = -1;
            for (int k = 0; k < kN; ++k) {
                if (!r.carry[k].n || !((r.mask >> k) & 1u)) continue;
                float room = 0.f;
                if (r.grp[k] == R::kGLabia) {
                    const int s = k < 5 ? 0 : 1;
                    if (!r.roomOk[s]) continue;
                    room = r.room[s];
                }
                int         by = -1;
                const float t  = R::CarryTarget(r.carry[k], r.win, a_off, room, r.win[k].hi[0], &by);
                a_t[k]         = t;
                if (t > best) { best = t; bk = k; bb = by; }
            }
            if (bk >= 0) {
                ++r.carryFrames;
                if (best > r.carryMaxW) { r.carryMaxW = best; r.carryMaxK = bk; r.carryBy = bb; }
            }
        }

        std::string StatsC(const Rig& r) {
            std::string s;
            if (r.frontPush) s += fmt::format(" | (B108) the front push: {} body-frame(s), up to {:.2f} u forward", r.pushFrames, r.pushMaxW);
            if (r.backs) s += fmt::format(" | (B108) opening bones put back on her pelvis since her build: {}", r.backs);
            if (OwnSideOn())
                s += fmt::format(" | (B109) her own side: carried round {} time(s) ({} of them again: it had fallen back), came round {} (mean {:.2f} s, longest {:.2f} s), your thing left first {}, "
                                 "{} body-frame(s) on the way, your thing stood in a capsule's way {} body-frame(s)",
                                 r.sideOns, r.sideAgains, r.sideDones, r.sideDones ? r.sideSumS / static_cast<float>(r.sideDones) : 0.f, r.sideMaxS, r.sideLefts, r.sideFrames, r.sideInWay);
            if (r.roomFrames) s += fmt::format(" | (B110) past their own room for your thing: {} body-frame(s), up to {:.2f} u (pelvHavokSideRoom)", r.roomFrames, r.roomMaxW);
            if (HoleFirstOn())
                s += fmt::format(" | (B107) the two-stage rule: carried {} frame(s), the largest target {:.2f} u{}", r.carryFrames, r.carryMaxW,
                                 r.carryMaxK >= 0 ? fmt::format(" ({} by {})", r.nm[r.carryMaxK], r.carryBy >= 0 ? r.nm[r.carryBy] : "-") : std::string());
            if (FrontOn() && r.frontOk) {
                std::string f;
                for (int k = 0; k < kN; ++k)
                    if (((r.mask >> k) & 1u) && R::FrontBody(k, r.inner)) f += fmt::format("{}{} {:.2f}", f.empty() ? "" : " / ", r.nm[k], r.frontRemW[k]);
                s += fmt::format(" | (B107) the front: {} frame(s) drawn along her skin, the largest outward part removed (u): {}", r.frontFrames, f);
            }
            if (GenitalOn())
                s += fmt::format(" | (B107) her old genital bones: {} write(s), the largest move {:.2f} u{}", r.genWrites, r.genMaxW,
                                 r.genOk ? (r.genArmed ? std::string() : std::string(" (waiting for her silence's answer)")) : std::string(" (not on her)"));
            return s;
        }

        void FrameRig(Rig& r, RE::Actor* a, float a_dt) {
            const auto t0 = std::chrono::steady_clock::now();
            ++r.frames;
            NodesHome(r, a);
            void* w = nullptr;
            float o[3]{};
            bool  stepping = false;
            (void)HomeNow(r.id, true, &w, o, &stepping);
            if (std::memcmp(o, r.org, sizeof r.org) != 0) {
                std::memcpy(r.org, o, sizeof r.org);
                r.needReseat = true;
            }

            {
                const std::uint32_t dk = (DressGate::TouchDark(a, DressGate::kVaginal) ? 1u : 0u) | (DressGate::TouchDark(a, DressGate::kAnal) ? 2u : 0u);
                if (dk != r.dark) {
                    logger::info("HPELV GATE {:08X} '{}': her vaginal opening {} / anal opening {} (DressGate) - a closed opening's bodies meet nothing", r.id, r.name,
                                 (dk & 1u) ? "CLOSED" : "open", (dk & 2u) ? "CLOSED" : "open");
                    r.dark = dk;
                    g_dark[r.slot].store(dk, std::memory_order_relaxed);
                    RefilterAll(r);
                }
            }

            if (!r.noMesh && !r.men && SilenceOn() != r.silenced) { if (SilenceOn()) Silence(r); else GiveBack(r); }

            if (r.silenced && g_frame >= r.watchAt) {
                r.watchAt = g_frame + 30;
                RE::NiAVObject* root = a->Get3D(false);
                const void*     geo  = root ? BodyGeoNow(r, root) : nullptr;
                if (geo && geo != r.bodyGeo) {
                    logger::info("HPELV SILENCE {:08X} '{}': her drawn body shape changed (a re-equip: FSMP builds her system again) - FSMP TogglePhysics(off) sent again", r.id, r.name);
                    if (!JobPending(r.id, 2, nullptr)) QueueJob(r.id, 2, nullptr);
                    ++r.resends;
                    ++r.resendsW;
                    r.bodyGeo = geo;
                }
                bool moved = false;
                for (int i = 0; i < 4; ++i) {
                    RE::NiAVObject* nd = r.vb[i].get();
                    if (!nd || !nd->parent) continue;
                    const RE::NiTransform& L = nd->local;
                    const RE::NiTransform& P = nd->parent->world;
                    float       e[3];
                    const float pt[3] = { P.translate.x, P.translate.y, P.translate.z };
                    for (int j = 0; j < 3; ++j)
                        e[j] = pt[j] + P.scale * (P.rotate.entry[j][0] * L.translate.x + P.rotate.entry[j][1] * L.translate.y + P.rotate.entry[j][2] * L.translate.z);
                    const float dw = std::fabs(nd->world.translate.x - e[0]) + std::fabs(nd->world.translate.y - e[1]) + std::fabs(nd->world.translate.z - e[2]);

                    const bool ppb = r.gen[i].mine && !r.gen[i].foreign && r.gen[i].node.get() == nd;
                    if (ppb ? (!SameXf(L, r.gen[i].last) || dw > 0.02f) : (r.vbSeen && (!SameXf(L, r.vbLocal[i]) || dw > 0.02f))) {
                        moved = true;
                        if (!r.gen[i].wrote) r.gen[i].mine = false;
                    }
                    r.vbLocal[i] = L;
                }
                r.vbSeen = true;
                if (moved) {
                    if (r.resends == 0)
                        logger::info("HPELV SILENCE {:08X} '{}': her old vulva bones were moved by someone (FSMP / CBPC drive them again) - TogglePhysics(off) + StopPhysics x4 sent again, "
                                     "and again at every look that sees them moved (no count, no limit; HPELV STATS counts the re-sends)", r.id, r.name);
                    if (!JobPending(r.id, 2, nullptr)) QueueJob(r.id, 2, nullptr);
                    for (int i = 0; i < 4; ++i)
                        if (!JobPending(r.id, 0, kCbpcNames[i])) QueueJob(r.id, 0, kCbpcNames[i]);
                    ++r.resends;
                    ++r.resendsW;
                }
                r.vbMoving = moved;
            }
            RestFrame(r, a);

            std::uint32_t tb[kN], pb[kN], ow[kN];
            bool          overlap = false;
            for (int k = 0; k < kN; ++k) {
                tb[k] = g_touch[r.slot][k].exchange(0, std::memory_order_relaxed);
                pb[k] = g_pen[r.slot][k].exchange(0, std::memory_order_relaxed);
                ow[k] = g_other[r.slot][k].load(std::memory_order_relaxed);
                overlap = overlap || (tb[k] & (LR::kTouchOverlap | LR::kTouchImpulse));
                if ((tb[k] & (LR::kTouchOverlap | LR::kTouchImpulse)) && R::IsPelvWord(ow[k]) && R::BodyOfWord(ow[k]) == R::kShaftBody) ++r.shaftTouch;
            }
            for (int g = 0; g < R::kGroups; ++g)
                for (int p = 0; p < R::kPartners; ++p) {
                    const auto pts = g_kindPts[r.slot][g][p].exchange(0, std::memory_order_relaxed);
                    r.kindPts[g][p] += pts;
                    if (g == R::kGClit && p == R::kPFinger) r.clitFingerPts = pts;
                }

            const bool longFrame = !(a_dt > 1e-4f) || a_dt > 0.1f;
            float      off[kN][3]{}, line[kN]{};
            bool       reseat = r.needReseat || !r.lastOk || longFrame;
            float      Ra[9], Pa[3];
            if (!reseat && !E::BodyTransform(E::HkOf(r.anchor), Ra, Pa)) reseat = true;
            const float smL = r.lastS * kU2M;
            if (!reseat) {
                for (int k = 0; k < kN; ++k) {
                    if (!((r.mask >> k) & 1u)) continue;
                    float Rb[9], Pb[3];
                    if (!E::BodyTransform(E::HkOf(r.body[k]), Rb, Pb)) { reseat = true; break; }
                    float tl[3], tw[3], rl[3], rw[3];
                    for (int j = 0; j < 3; ++j) { tl[j] = (r.B[k][j] - r.C[k][j]) * smL; rl[j] = r.B[k][j] * smL; }
                    E::MulVec(Rb, tl, tw);
                    E::MulVec(Ra, rl, rw);
                    const float dW[3] = { Pb[0] + tw[0] - Pa[0] - rw[0], Pb[1] + tw[1] - Pa[1] - rw[1], Pb[2] + tw[2] - Pa[2] - rw[2] };
                    E::MulVecT(Ra, dW, off[k]);
                    for (float& v : off[k]) v /= smL;
                    float tr[3];
                    E::MulVec(Ra, tl, tr);
                    line[k] = R::Dot3(tw, tr) / R::Dot3(tl, tl);
                }
                if (!reseat && R::BlownUp(off, r.mask, r.win, r.side, line, OwnSideOn() && SideRoomOn())) {
                    reseat = true;
                    logger::info("HPELV RESEAT {:08X} '{}': a tip stood farther than {:.1f} u from its rest or not a number (the breast's blow-up rule) - every body put back on "
                                 "her pelvis", r.id, r.name, R::kReseatU);
                }
            }
            if (reseat) {
                for (auto& v : off) v[0] = v[1] = v[2] = 0.f;
                overlap = false;
                ++r.reseats;
            }

            DepthFrame(r, std::chrono::steady_clock::now());

            HoldFrame(r, a, off, tb, ow, reseat, a_dt);

            const bool snap = R::RestSnap(off, r.mask, overlap);
            if (snap)
                for (auto& v : off) v[0] = v[1] = v[2] = 0.f;

            float drawn[kN][3];
            std::memcpy(drawn, off, sizeof drawn);
            for (int k = 0; k < kN; ++k) R::RoomDraw(r.side[k], r.win[k], drawn[k]);
            float shown[kN][3];
            std::memcpy(shown, drawn, sizeof shown);
            FrontFrame(r, shown, drawn);
            WriteBones(r, drawn, snap);
            if (r.men) MenFrame(r, a, drawn, snap);
            else GenitalFrame(r, a, drawn, snap);
            std::memcpy(r.off, off, sizeof off);
            for (int op = 0; op < 2; ++op) r.open[op] = R::OpenShare(off, r.win, r.mask, op);
            LipTeethFrame(r, off);

            {
                const auto  now = std::chrono::steady_clock::now();
                bool        anyT = false;
                std::string cs;
                const std::uint32_t pw = g_partWand.load(std::memory_order_relaxed), ph = g_partHead.load(std::memory_order_relaxed);
                const std::uint32_t owner = g_owner[r.slot].load(std::memory_order_relaxed);
                for (int k = 0; k < kN; ++k) {
                    if (!((r.mask >> k) & 1u)) continue;
                    const bool  real = (tb[k] & (LR::kTouchOverlap | LR::kTouchImpulse)) != 0;
                    const bool  quiet = r.side[k].way == 2;
                    const float pen  = pb[k] ? std::bit_cast<float>(pb[k]) / smL : 0.f;
                    const float ol   = R::Len3(off[k]);
                    const bool  stop = R::AtStop(r.wlive[k], off[k], 0.05f);
                    r.offMaxW = (std::max)(r.offMaxW, ol);
                    r.penMaxW = (std::max)(r.penMaxW, pen);
                    if (real) {
                        anyT = true;
                        if (!r.touchWas[k]) { r.penMaxT[k] = r.offMaxT[k] = 0.f; r.stopWas[k] = false; }
                        r.penMaxT[k]    = (std::max)(r.penMaxT[k], pen);
                        r.offMaxT[k]    = (std::max)(r.offMaxT[k], ol);
                        r.stopWas[k]    = r.stopWas[k] || stop;
                        r.partnerWas[k] = R::PartnerOf(ow[k], owner, pw, ph);
                        if (!quiet) cs += fmt::format("{}{} by {} - depth {:.2f} u, moved {:.2f} u (out {:+.2f} of {:.2f}, around {:+.2f}, along {:+.2f}){}{}", cs.empty() ? "" : " | ", r.nm[k],
                                          R::PartnerName(r.partnerWas[k]), pen, ol, R::Along(r.win[k], 0, off[k]), r.win[k].hi[0], R::Along(r.win[k], 1, off[k]),
                                          R::Along(r.win[k], 2, off[k]), stop ? " AT ITS STOP (not pushed further: the thing slips / sinks)" : "",
                                          r.hold[k].held ? " - HELD there (B105: the hold at the stop)" : "");
                    } else if (r.touchWas[k] && !quiet) {
                        ++r.lets;
                        if (r.stopWas[k]) ++r.slips;
                        logger::info("HPELV LET GO {:08X} '{}': {} - {} left it (deepest {:.2f} u, moved {:.2f} u this touch){} | {}", r.id, r.name, r.nm[k],
                                     R::PartnerName(r.partnerWas[k]), r.penMaxT[k], r.offMaxT[k], r.stopWas[k] ? " - it had reached its STOP: the thing SLIPPED past it" : " - before its stop",
                                     r.hold[k].held ? HeldAt(r, k, r.hold[k].by)
                                                    : std::string("it goes home on its spring"));
                    }
                    r.touchWas[k] = real;
                }
                if (anyT) ++r.framesTouched;
                if (!cs.empty() && now - r.saidContact >= std::chrono::milliseconds(500)) {
                    r.saidContact = now;
                    logger::info("HPELV CONTACT {:08X} '{}': {}{}", r.id, r.name, cs, ThingsText(r));
                }

                if ((std::fabs(r.open[0] - r.openSaid[0]) > 0.05f || std::fabs(r.open[1] - r.openSaid[1]) > 0.05f ||
                     ((r.open[0] == 0.f) != (r.openSaid[0] == 0.f)) || ((r.open[1] == 0.f) != (r.openSaid[1] == 0.f))) &&
                    now - r.saidOpen >= std::chrono::milliseconds(500)) {
                    r.saidOpen = now;
                    float rE = 1e9f, rA = 1e9f, rR = 1e9f;
                    for (int k = 0; k < kN; ++k) {
                        if (!((r.mask >> k) & 1u)) continue;
                        const float rr = r.win[k].radRest + R::Along(r.win[k], 0, off[k]) - r.rad[k];
                        if (r.grp[k] == R::kGEntrance || r.grp[k] == R::kGInner) rE = (std::min)(rE, rr);
                        if (R::kGroupOf[k] == R::kGAnalEnt) rA = (std::min)(rA, rr);
                        if (R::kGroupOf[k] == R::kGRim) rR = (std::min)(rR, rr);
                    }
                    auto rt = [](float v) { return v < 1e8f ? fmt::format("{:.2f} u", v) : std::string("-"); };
                    logger::info("HPELV OPEN {:08X} '{}': vaginal {:.2f} (entrance radius {}) | anal {:.2f} (anal entrance radius {}, rim {}) - the published openness "
                                 "(Orifice::Openness) is these", r.id, r.name, r.open[0], rt(rE), r.open[1], rt(rA), rt(rR));
                    r.openSaid[0] = r.open[0];
                    r.openSaid[1] = r.open[1];
                }

                if (now - r.statT0 >= std::chrono::seconds(10)) {
                    std::uint64_t tot = 0;
                    for (auto& gg : r.kindPts) for (auto v : gg) tot += v;
                    if (r.framesTouched || r.reseats || tot) {
                        std::string kp;
                        for (int g = 0; g < R::kGroups; ++g) {
                            std::string one;
                            for (int p = 0; p < R::kPartners; ++p)
                                if (r.kindPts[g][p]) one += fmt::format("{}{} {}", one.empty() ? "" : " / ", R::PartnerShort(p), r.kindPts[g][p]);
                            if (!one.empty()) kp += fmt::format("{}{}: {}", kp.empty() ? "" : " | ", R::kGroupName[g], one);
                        }
                        logger::info("HPELV STATS {:08X} '{}' (10 s): {} frame(s), touched {}, let go {} (slipped past the stop {}), the largest tip offset {:.2f} u, the deepest {:.2f} u, "
                                     "reseats {} | bone writes {}, GT ring writes {} | the drive {:.1f} us / frame (main thread) | CONTACT POINTS per set per partner kind (R-BOX): {} | "
                                     "all women: points {} (capped {}, released {}) | his shaft's copy: {} frame(s), placed {}, rewritten {} (refused {}), it really pushed {} body-frame(s) | "
                                     "(B103) the CBPC / FSMP hand-off re-sent {} time(s) | her home kept in place {} time(s) (pcwKeepTenants) | (B105) the hold at the stop: {} held "
                                     "body-frame(s), {} hold(s), {} release(s), stop writes {} / refused {}{}",
                                     r.id, r.name, r.frames, r.framesTouched, r.lets, r.slips, r.offMaxW, r.penMaxW, r.reseats, r.boneWrites, r.ringWrites,
                                     r.frames ? r.driveUs / r.frames : 0.0, kp.empty() ? std::string("none") : kp, g_points.load(std::memory_order_relaxed),
                                     g_capped.load(std::memory_order_relaxed), g_released.load(std::memory_order_relaxed), r.shaftFrames, r.shaftPlaces, r.shaftRewrites, r.shaftFails,
                                     r.shaftTouch, r.resendsW, r.kepts, r.holdFrames, r.holdOns, r.holdOffs, r.holdWrites, r.holdFails,
                                     std::string(HoldOn() ? "" : " (pelvHavokHoldAtStop 0: off)") + StatsP(r) + StatsC(r));
                    }
                    DepthSay(r, now);
                    r.statT0 = now;
                    r.frames = r.framesTouched = r.reseats = r.lets = r.slips = r.boneWrites = r.ringWrites = 0;
                    r.shaftFrames = r.shaftPlaces = r.shaftRewrites = r.shaftFails = r.shaftTouch = 0;
                    r.resendsW = r.kepts = 0;
                    r.holdFrames = r.holdOns = r.holdOffs = r.holdWrites = r.holdFails = 0;
                    r.holdUntouched = 0;
                    r.sideOns = r.sideAgains = r.sideDones = r.sideLefts = r.sideFrames = r.sideInWay = 0;
                    r.sideSumS = r.sideMaxS = 0.f;
                    r.roomFrames = 0; r.roomMaxW = 0.f;
                    r.pushFrames = 0;
                    r.pushMaxW   = 0.f;
                    r.carryFrames = r.frontFrames = 0;
                    r.carryMaxW   = 0.f;
                    r.carryMaxK = r.carryBy = -1;
                    for (float& v : r.frontRemW) v = 0.f;
                    r.genWrites = 0;
                    r.genMaxW   = 0.f;
                    for (float& v : r.lipOutMaxW) v = 0.f;
                    r.teethMaxW = 0.f;
                    r.teethA = r.teethB = -1;
                    r.offMaxW = r.penMaxW = 0.f;
                    r.driveUs = 0.0;
                    for (auto& gg : r.kindPts) for (auto& v : gg) v = 0;
                }
            }

            if (!stepping) {
                if (r.shaft && !ShaftOn()) ShaftOut(r, "pelvHavokShaft 0");
                r.needReseat = true;
                return;
            }
            float Rp[9], tp[3], sp = 1.f;
            if (!PelvisNow(r, Rp, tp, &sp)) { r.needReseat = true; return; }
            float qT[4];
            E::QuatFromRot(Rp, qT);
            const float zero3[3]{};
            float       PaT[3];
            ToHome(Rp, tp, sp, r.org, zero3, PaT);
            const float inv = 1.f / (std::max)(a_dt, 1e-4f);
            if (reseat) {
                const float z[3]{};
                for (int k = 0; k < kN; ++k) {
                    if (!((r.mask >> k) & 1u)) continue;
                    float Pk[3];
                    ToHome(Rp, tp, sp, r.org, r.C[k], Pk);
                    void* const hb = E::HkOf(r.body[k]);
                    E::SetPose(hb, Pk, qT);
                    E::SetVelocity(hb, z, z);
                    for (float& v : r.VSold[k]) v = 0.f;
                }
                void* const ha = E::HkOf(r.anchor);
                E::SetPose(ha, PaT, qT);
                E::KeyframeTo(ha, PaT, qT, inv);
                for (float& v : r.WSold) v = 0.f;
            } else {
                const float wl = R::kTwoPi * Hz(), wa = R::kTwoPi * R::kAngHz;
                const float wc = R::kTwoPi * ClitHz(), zc = ClitZeta();
                float       carryT[kN];
                CarryFrame(r, off, carryT);
                float       qA[4];
                E::QuatFromRot(Ra, qA);
                const float qAi[4] = { -qA[0], -qA[1], -qA[2], qA[3] };
                float       dq[4], ws[3];
                E::QuatMul(qT, qAi, dq);
                E::QuatRotVec(dq, ws);
                for (int k = 0; k < kN; ++k) {
                    if (!((r.mask >> k) & 1u)) continue;
                    void* const hb = E::HkOf(r.body[k]);
                    float       Rb[9], Pb[3], V[3], W[3];
                    if (!E::BodyTransform(hb, Rb, Pb) || !E::GetVelocity(hb, V, W)) continue;
                    float cl[3], cw[3], Pk[3], Ct[3];
                    for (int j = 0; j < 3; ++j) Ct[j] = r.C[k][j] + carryT[k] * r.win[k].ax[0][j];
                    if (r.side[k].tgOn)
                        for (int j = 0; j < 3; ++j) Ct[j] = r.C[k][j] + r.side[k].tg[j];
                    for (int j = 0; j < 3; ++j) cl[j] = Ct[j] * smL;
                    E::MulVec(Ra, cl, cw);
                    ToHome(Rp, tp, sp, r.org, Ct, Pk);
                    const bool  clit = R::kGroupOf[k] == R::kGClit;
                    const float wk = clit ? wc : wl, zk = clit ? zc : R::kZeta;
                    float       nv[3], nw[3];
                    for (int j = 0; j < 3; ++j) {
                        const float CP = Pa[j] + cw[j];
                        const float VS = (Pk[j] - CP) * inv;
                        nv[j]          = R::DriveAxis(a_dt, V[j], VS, r.VSold[k][j], Pb[j] - CP, wk, zk);
                        r.VSold[k][j]  = VS;
                    }
                    float qb[4], eq[4], ea[3];
                    E::QuatFromRot(Rb, qb);
                    E::QuatMul(qb, qAi, eq);
                    E::QuatRotVec(eq, ea);
                    for (int j = 0; j < 3; ++j) nw[j] = R::DriveAxis(a_dt, W[j], ws[j] * inv, r.WSold[j], ea[j], wa, R::kZeta);
                    E::SetVelocity(hb, nv, nw);
                }
                for (int j = 0; j < 3; ++j) r.WSold[j] = ws[j] * inv;
                E::KeyframeTo(E::HkOf(r.anchor), PaT, qT, inv);
            }
            ShaftDrive(r, inv, reseat);
            r.lastS      = sp;
            r.lastOk     = true;
            r.needReseat = false;
            r.driveUs += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        }

        void PublishPartners() {
            std::uint32_t held[2]{}, refused = 0;
            PpbApi::ProbeView pv[16];
            const int         np    = PpbApi::CopyProbes(pv, 16);
            auto*             higgs = Interop::GetHiggs();
            const float       sizeU = ObjectHold::MouthGateSizeU();
            for (int s = 0; s < 2; ++s) {
                bool objOk = false, wpn = false;
                for (int i = 0; i < np; ++i) {
                    if (pv[i].wand != s) continue;
                    if (pv[i].cls == 2 && pv[i].sizeAvgU > 0.f && pv[i].sizeAvgU <= sizeU) objOk = true;
                    if (pv[i].cls == 1) wpn = true;
                }
                if (objOk && higgs) {
                    void* const hk = E::HkOf(higgs->GetGrabbedRigidBody(s == 1));
                    if (hk && E::IsLikelyPointer(hk)) held[s] = WordOfBody(hk) & ~R::kPcwOneMark;
                }
                if (wpn) refused |= 1u << (s == 0 ? 3u : 5u);
            }
            const std::uint32_t pwd = ObjectHold::PlayerWandPart() & 0x1Fu, phd = ObjectHold::HeadBoxPart() & 0x1Fu;
            const bool          hh  = HerHandsOn();
            static std::uint32_t s_ageGen = 0;
            const std::uint32_t  ageGen   = AgeGuard::g_genHer.load(std::memory_order_acquire);
            const bool           ageNew   = ageGen != s_ageGen;
            s_ageGen = ageGen;
            const bool changed = ageNew || held[0] != g_held[0].load(std::memory_order_relaxed) || held[1] != g_held[1].load(std::memory_order_relaxed) ||
                                 refused != g_refused.load(std::memory_order_relaxed) || pwd != g_partWand.load(std::memory_order_relaxed) ||
                                 phd != g_partHead.load(std::memory_order_relaxed) || hh != g_herHands.load(std::memory_order_relaxed);
            g_held[0].store(held[0], std::memory_order_relaxed);
            g_held[1].store(held[1], std::memory_order_relaxed);
            g_refused.store(refused, std::memory_order_relaxed);
            g_partWand.store(pwd, std::memory_order_relaxed);
            g_partHead.store(phd, std::memory_order_relaxed);
            g_herHands.store(hh, std::memory_order_relaxed);
            if (!changed) return;
            for (auto& r : g_rigs)
                if (r->home) RefilterAll(*r);
            static std::uint32_t s_saidH[2]{ 0xFFFFFFFFu, 0xFFFFFFFFu }, s_saidR = 0xFFFFFFFFu;
            static int           s_saidHH = -1;
            if (held[0] != s_saidH[0] || held[1] != s_saidH[1] || refused != s_saidR || static_cast<int>(hh) != s_saidHH) {
                s_saidH[0] = held[0];
                s_saidH[1] = held[1];
                s_saidR    = refused;
                s_saidHH   = hh ? 1 : 0;
                logger::info("HPELV PARTNERS: his held object at her openings (THE SIZE RULE only: its box average <= {:.1f} u) - right hand {}, left hand {} | a drawn weapon "
                             "refused: right {} / left {} (that hand's HIGGS body never meets her openings) | her own hands {}",
                             sizeU, held[0] ? fmt::format("ACCEPTED (word {:08X})", held[0]) : std::string("none / refused"),
                             held[1] ? fmt::format("ACCEPTED (word {:08X})", held[1]) : std::string("none / refused"), (refused >> 3) & 1u ? "YES" : "no",
                             (refused >> 5) & 1u ? "YES" : "no", hh ? "MEET them (pelvHavokHerHands 1)" : "never (pelvHavokHerHands 0, his 22)");
            }
        }

        bool WornNow(Rig& r, RE::Actor* a) {
            int                 n = 0;
            const std::uint64_t s = SB::WornSigOf(a, &n);
            const bool          changed = r.wornSig != 0 && s != r.wornSig;
            if (changed || r.wornSig == 0) WornNames(r, a, r.wornSig == 0);
            if (changed) r.wornWas = r.wornN;
            r.wornSig = s;
            r.wornN   = n;
            return changed;
        }
        void OnWorn(Rig& r, const char* a_by) {
            if (r.home) {
                r.wornCheck = true;
                r.rest.frames = 0;
                logger::info("HPELV NOTED {:08X} '{}': her worn set changed ({} -> {} armour piece(s), seen by {}; {}) - her openings' bones are re-checked at her next frame{}", r.id,
                             r.name, r.wornWas, r.wornN, a_by, r.wornDiff, KeepTenants() ? "" : " - NOT (pcwKeepTenants 0: B102)");
            } else if (r.refused.empty()) {
                r.retryAt = 0;
                r.saidWhy.clear();
                logger::info("HPELV NOTED {:08X} '{}': her worn set changed ({} -> {} armour piece(s), seen by {}; {}) - her openings are tried again at once", r.id, r.name,
                             r.wornWas, r.wornN, a_by, r.wornDiff);
            }
        }

        int Recheck(Rig& r, RE::Actor* a, std::string& a_txt) {
            RE::NiAVObject* root = a->Get3D(false);
            if (!root || root != r.root3D) { a_txt = "her 3D changed"; return R::kRebind; }
            auto t = std::make_unique<Rig>();
            t->id     = r.id;
            t->gtRing = r.gtRing;
            t->bySkin = r.bySkin;
            std::memcpy(t->B0, r.B0, sizeof r.B0);
            t->pelvis.reset(root->GetObjectByName(RE::BSFixedString(kPelvisNode)));
            FindNodes(*t, root);
            int outs = 0;
            for (int k = 0; k < kN; ++k) outs += ((r.mask >> k) & 1u) && t->bone[k].node && t->bone[k].skinned ? 1 : 0;
            for (int i = 0; i < 4; ++i) outs += ((r.mask >> (R::kFirstEntrance + i)) & 1u) && t->ring[i].node && t->ring[i].skinned ? 1 : 0;
            std::uintptr_t o[kN + 4], n[kN + 4];
            bool           so[kN + 4], sn[kN + 4];
            for (int k = 0; k < kN; ++k) {
                o[k]  = reinterpret_cast<std::uintptr_t>(r.bone[k].node.get());
                n[k]  = reinterpret_cast<std::uintptr_t>(t->bone[k].node.get());
                so[k] = r.bone[k].skinned;
                sn[k] = t->bone[k].skinned;
            }
            for (int i = 0; i < 4; ++i) {
                o[kN + i]  = reinterpret_cast<std::uintptr_t>(r.ring[i].node.get());
                n[kN + i]  = reinterpret_cast<std::uintptr_t>(t->ring[i].node.get());
                so[kN + i] = r.ring[i].skinned;
                sn[kN + i] = t->ring[i].skinned;
            }
            int v = R::RecheckVerdict(reinterpret_cast<std::uintptr_t>(r.pelvis.get()), reinterpret_cast<std::uintptr_t>(t->pelvis.get()), o, so, n, sn, kN + 4, outs);
            if (r.noMesh) v = outs > 0 ? R::kRebind : (NoOpeningMesh(root) ? R::kKept : R::kNone);
            a_txt = fmt::format("before: {} of {} found, {} skinned, GT ring {} of 4 ({} skinned) | now: {} found, {} skinned, ring {} ({} skinned), {} bound to her drawn skin{} | {}",
                                r.bonesFound, r.inner ? kN : 25, r.bonesSkinned, r.ringsFound, r.ringsSkinned, t->bonesFound, t->bonesSkinned, t->ringsFound, t->ringsSkinned, outs,
                                t->pelvis.get() != r.pelvis.get() ? " - her anchor pelvis is ANOTHER node now" : "", Census(root, t->pelvis.get()));
            int inTree = 0, held = 0;
            for (int k = 0; k < kN; ++k)
                if (RE::NiAVObject* nd = r.bone[k].node.get()) { ++held; inTree += Listed(nd->parent, nd) ? 1 : 0; }
            a_txt += fmt::format(" | (B108) in her tree now: {} of the {} her rig holds | her anchor: {} | {}", inTree, held, SlotText(r.pelvis.get()), OtherText(r, root));
            DropNodes(*t);
            return v;
        }
    }  // namespace

    // ════════════════════════════════════════════════════════════════════════════════════════════════════════════════════════════════════════════════
    void OnFrame(float a_dt, bool a_rigHost) {
        ++g_frame;
        PumpJobs();
        const bool  on       = On();
        const bool  women    = on && WomenOn();
        static bool s_womenWas = false;
        if (on != g_onWas || women != s_womenWas) {
            logger::info("HPELV: pelvHavok {} - {}", on ? 1 : 0,
                         !on    ? "OFF: Orifice / CBPC / FSMP keep every woman's openings (B101)"
                         : women ? "THE HAVOK OPENINGS ON: every adult woman of the 4 female families within 400 u whose PCW stands gets her 25 opening capsules (his Orifice_V2) as Havok "
                                   "bodies; her PPB bones follow them 1:1 (no PCW = Orifice as B101)"
                                 : "THE MEN'S HAVOK OPENING ALONE (bOpenings 0: Orifice / CBPC / FSMP keep every woman's openings, B101; pelvHavokMen 1: an adult NPC man - human, Argonian or "
                                   "Khajiit - in Anatomica's HIMBO body whose Havok shaft stands still gets his)");
            g_onWas    = on;
            s_womenWas = women;
            g_nextScan = g_frame;
        }
        if (!on) {
            if (!g_rigs.empty()) ReleaseAll("pelvHavok 0", a_rigHost);
            return;
        }
        const bool scene = SceneGate::PerActorOn() ? false : HandBox::IsSceneSuspended();
        if (scene != g_sceneWas) {
            logger::info("HPELV: {}", scene ? "a SCENE runs - every Havok opening out, CBPC / FSMP given back: PPA owns her openings (his Q2)" : "the scene ended - the openings build again");
            g_sceneWas = scene;
        }
        if (scene) {
            if (!g_rigs.empty()) ReleaseAll("a scene: PPA owns her openings", a_rigHost);
            return;
        }
        if (!a_rigHost) return;
        if (g_img == 0) {
            const char* why = nullptr;
            g_img = PpbLips::ImageOnce(g_tab, &why) ? 1 : 2;
            if (g_img == 1)
                logger::info("HPELV IMAGE: the lips' fail-closed image check (the contact cap's bytes, Havok's limit table, the slide joint's engine check) PASSED - reused for the "
                             "openings (one check per session)");
            else
                logger::warn("HPELV IMAGE: REFUSED for this session (the lips' check: {}) - no Havok opening is built; Orifice keeps every woman", why ? why : "?");
        }
        if (g_img != 1) return;
        g_capCode.store(LR::CapCode(g_tab, CapNs()), std::memory_order_relaxed);
        PublishPartners();

        {
            static float s_was[17]{ -1.f };
            const R::WinKeys wk = WinKeysNow();
            const float      now[17] = { wk.lipOut, wk.entOut, wk.rimOut, wk.aentOut, wk.clitU, wk.inU, wk.sideU, wk.alongU, TieK(), Mass(), static_cast<float>(Quality()),
                                         static_cast<float>(SetMask()), static_cast<float>(GtRing()), BindBySkin() ? 1.f : 0.f, InnerOn() ? 1.f : 0.f, InnerFitOn() ? 1.f : 0.f,
                                         FrontPushOn() ? 1.f : 0.f };
            if (s_was[0] >= 0.f && std::memcmp(now, s_was, sizeof now) != 0)
                for (auto& r : g_rigs) r->refused.clear();
            std::memcpy(s_was, now, sizeof now);
        }

        g_shaft.ok = false;
        if (ShaftOn() && g_any.load(std::memory_order_relaxed)) PpbLips::ShaftOnce(g_shaft);

        for (auto it = g_rigs.begin(); it != g_rigs.end();) {
            Rig&        r   = **it;
            RE::Actor*  a   = nullptr;
            const char* why = nullptr;
            if (r.home) {
                if (!StillValid(r, a, why)) {
                    Teardown(r, true, why);
                    it = g_rigs.erase(it);
                    continue;
                }
                if (WornNow(r, a)) OnWorn(r, "her openings");
                if (r.wornCheck) {
                    r.wornCheck = false;
                    if (KeepTenants()) {
                        std::string txt;
                        const int   v = Recheck(r, a, txt);
                        if (v == R::kKept)
                            logger::info("HPELV KEPT {:08X} '{}': her clothing changed and her bones are the SAME nodes, the same skinned set - her openings stay standing | {}", r.id,
                                         r.name, txt);
                        else {
                            logger::info("HPELV REBIND {:08X} '{}': her clothing {} - her openings are built again on her bones as they are now (her breast untouched) | {}", r.id, r.name,
                                         v == R::kNone ? "left NONE of her opening bones bound to her drawn skin" : "moved her opening bones", txt);
                            Teardown(r, true, v == R::kNone ? "her drawn skin binds none of her opening bones now (REBIND)" : "her clothing moved her opening bones (REBIND)");
                            r.retryAt = 0;
                            ++it;
                            continue;
                        }
                    }
                }
                FrameRig(r, a, a_dt);
            }
            ++it;
        }

        bool built = false;
        for (auto it = g_rigs.begin(); it != g_rigs.end() && !built;) {
            Rig& r = **it;
            if (r.home) { ++it; continue; }
            auto*                 a = RE::TESForm::LookupByID<RE::Actor>(r.id);
            const CD::FamilyDesc* f = a ? AdultToBuild(a) : nullptr;
            if (!f || a->Get3D(false) != r.root3D || DistToPlayer(a) > kNearU || SceneGate::ExtraActorStandsDown(a)) { it = g_rigs.erase(it); continue; }
            if (WornNow(r, a)) OnWorn(r, "her openings");
            if (!r.refused.empty() || g_frame < r.retryAt) { ++it; continue; }
            std::string why;
            bool        hard = false;
            if (!Build(r, a, f, a_rigHost, why, hard)) {
                if (hard) r.refused = why;
                else r.retryAt = g_frame + 30;
                const bool noHome = why.rfind("NO PCW HOME", 0) == 0;
                const bool noSkin = why.rfind("her drawn skin is bound to none", 0) == 0;

                const bool once = !hard && (noHome || noSkin || r.men);
                if (!once || why != r.saidWhy)
                    logger::info("HPELV {} {:08X} '{}': {}{}", hard ? (r.men ? "MEN REFUSED" : "REFUSED") : (noHome ? "NOHOME" : (noSkin ? "NOSKIN" : (r.men ? "MEN NO" : "WAIT"))), r.id, r.name, why,
                                 hard ? " (not tried again until a key change, a new 3D or a load)"
                                      : (once ? " (said again when the reason changes; tried at every scan, and at once when a home of hers stands or her clothing changes)"
                                              : " (tried again at the next scan)"));
                if (once) r.saidWhy = why;
            }
            built = true;
            ++it;
        }
        if (!built && g_frame >= g_nextScan) {
            g_nextScan = g_frame + 30;
            auto*      pl    = RE::ProcessLists::GetSingleton();
            RE::Actor* best  = nullptr;
            float      bestD = 0.f;
            int        live  = 0;
            for (auto& r : g_rigs) live += r->home ? 1 : 0;
            if (pl && live < R::kSlots)
                for (auto& hnd : pl->highActorHandles) {
                    auto  ap = hnd.get();
                    auto* a  = ap.get();
                    if (!a || FindRig(a->GetFormID()) || !a->Get3D(false)) continue;
                    const float d = DistToPlayer(a);
                    if (d > kNearU || (best && d >= bestD)) continue;
                    if (!AdultToBuild(a)) continue;
                    if (SceneGate::ExtraActorStandsDown(a)) continue;
                    best  = a;
                    bestD = d;
                }
            if (best) {
                auto r    = std::make_unique<Rig>();
                r->id     = best->GetFormID();
                r->name   = best->GetName() ? best->GetName() : "";
                r->root3D = best->Get3D(false);
                g_rigs.push_back(std::move(r));
                g_nextScan = g_frame + 1;
            }
        }
        bool anyLive = false;
        for (auto& r : g_rigs) anyLive = anyLive || r->home != 0;
        if (!anyLive) g_any.store(false, std::memory_order_relaxed);
    }

#pragma code_seg(push, ".hpelv")
    int PcwPairDecision(std::uint32_t a_wordA, std::uint32_t a_wordB, bool a_levelTwo) {
        if (!g_any.load(std::memory_order_relaxed)) return 0;
        const bool pa = R::IsPelvWord(a_wordA), pb = R::IsPelvWord(a_wordB);
        if (!pa && !pb) return 0;
        if (pa && pb) {
            if ((a_wordA | a_wordB) & 0x4000u) return 2;
            const int sa = R::SlotOfWord(a_wordA);
            if (sa != R::SlotOfWord(a_wordB) || sa < 0 || sa >= R::kSlots) return 2;
            R::SlotState s;
            s.live  = g_live[sa].load(std::memory_order_relaxed);
            s.shaft = g_shaftLive[sa].load(std::memory_order_relaxed);
            s.dark  = g_dark[sa].load(std::memory_order_relaxed);
            const int ba = R::BodyOfWord(a_wordA), bb = R::BodyOfWord(a_wordB);
            if (!s.live || !s.shaft) return 2;
            const int body = (ba < R::kBodies && bb == R::kShaftBody) ? ba : (bb < R::kBodies && ba == R::kShaftBody) ? bb : -1;
            if (body < 0) return 2;
            return ((s.dark >> static_cast<std::uint32_t>(R::OpeningOf(body))) & 1u) ? 2 : 1;
        }
        const std::uint32_t self = pa ? a_wordA : a_wordB, other = pa ? a_wordB : a_wordA;
        const int           slot = R::SlotOfWord(self);
        if (slot < 0 || slot >= R::kSlots) return 2;
        R::SlotState s;
        s.live  = g_live[slot].load(std::memory_order_relaxed);
        s.host  = g_host[slot].load(std::memory_order_relaxed);
        s.owner = g_owner[slot].load(std::memory_order_relaxed);
        s.hands = g_hands[slot].load(std::memory_order_relaxed);
        s.dark  = g_dark[slot].load(std::memory_order_relaxed);
        s.shaft = g_shaftLive[slot].load(std::memory_order_relaxed);
        R::Global g;
        g.partWand     = g_partWand.load(std::memory_order_relaxed);
        g.partHead     = g_partHead.load(std::memory_order_relaxed);
        g.heldWord[0]  = g_held[0].load(std::memory_order_relaxed);
        g.heldWord[1]  = g_held[1].load(std::memory_order_relaxed);
        g.refusedParts = g_refused.load(std::memory_order_relaxed);
        g.herHands     = g_herHands.load(std::memory_order_relaxed);

        if (AgeGuard::HerNever(other, s.owner)) return 2;
        return R::DecideSelf(self, other, a_levelTwo, s, g);
    }
#pragma code_seg(pop)

    bool OpeningStands(std::uint32_t a_actorId, int a_kind) {
        if (g_rigs.empty() || (a_kind != 0 && a_kind != 1)) return false;
        for (const auto& r : g_rigs) {
            if (r->id != a_actorId || !r->home) continue;
            for (int k = 0; k < kN; ++k)
                if (((r->mask >> k) & 1u) && R::OpeningOf(k) == a_kind) return true;
            return false;
        }
        return false;
    }
    float Openness(std::uint32_t a_actorId, int a_kind) {
        if (a_kind != 0 && a_kind != 1) return 0.f;
        for (const auto& r : g_rigs)
            if (r->id == a_actorId && r->home) return r->open[a_kind];
        return 0.f;
    }
    void NoteWorldLeaving(std::uint32_t a_actorId, void* a_hkpWorld, bool a_ok) {
        if (g_rigs.empty() || !a_hkpWorld) return;
        for (auto& r : g_rigs)
            if (r->home && r->priv == a_hkpWorld) {
                if (r->id != a_actorId)
                    logger::info("HPELV {:08X}: her openings stood in world {} that {:08X}'s host / breast leaves - taken out all the same", r->id, a_hkpWorld, a_actorId);
                Teardown(*r, a_ok, a_ok ? "her PCW ends / her breast leaves it" : "her PCW was abandoned (bodies left, never touched)");
            }
    }
    void NoteBreastLeaving(std::uint32_t a_actorId, void* a_hkpWorld, const char* a_why) {
        if (g_rigs.empty() || !a_hkpWorld) return;
        for (auto& r : g_rigs)
            if (r->home && r->priv == a_hkpWorld)
                logger::info("HPELV KEPT {:08X} '{}': {:08X}'s breast leaves world {} ({}) and the world stays - her openings STAY standing (pcwKeepTenants 1; RigWorld takes them "
                             "out if the world really ends)", r->id, r->name, a_actorId, a_hkpWorld, a_why ? a_why : "?");
    }
    void NoteHomeStands(std::uint32_t a_actorId) {
        Rig* r = FindRig(a_actorId);
        if (!r || r->home || !r->refused.empty()) return;
        if (r->retryAt > g_frame || !r->saidWhy.empty())
            logger::info("HPELV NOTED {:08X} '{}': a PCW home of hers stands now - her openings are tried at her next frame (not up to 30 frames later)", r->id, r->name);
        r->retryAt = 0;
        r->saidWhy.clear();
    }
    void NoteWornChanged(std::uint32_t a_actorId) {
        Rig* r = FindRig(a_actorId);
        if (!r) return;
        auto* a = RE::TESForm::LookupByID<RE::Actor>(a_actorId);
        if (!a) return;
        if (WornNow(*r, a)) OnWorn(*r, "her Havok breast's scan");
    }
    void NoteWorldShift(std::uint32_t a_actorId, void* a_hkpWorld, const float a_dM[3]) {
        if (g_rigs.empty() || !a_hkpWorld || PW::Faulted(a_hkpWorld)) return;
        for (auto& r : g_rigs) {
            if (!r->home || r->priv != a_hkpWorld || r->id != a_actorId) continue;
            auto shift = [&](void* a_bhk) {
                void* hk = a_bhk ? E::HkOf(a_bhk) : nullptr;
                float Rm[9], P[3], q[4];
                if (!hk || !E::BodyTransform(hk, Rm, P)) return;
                E::QuatFromRot(Rm, q);
                const float np[3] = { P[0] - a_dM[0], P[1] - a_dM[1], P[2] - a_dM[2] };
                E::SetPose(hk, np, q);
            };
            for (int k = 0; k < kN; ++k) shift(r->body[k]);
            shift(r->anchor);
            shift(r->shaft);
            for (int k = 0; k < 3; ++k) r->org[k] += a_dM[k];
        }
    }
    void ClearOnLoad() {
        for (auto& r : g_rigs) Teardown(*r, r->home != 0, "a game is being loaded");
        g_rigs.clear();
        g_any.store(false, std::memory_order_relaxed);
        g_nextScan = 0;
        g_shaft.ok = false;

        for (auto it = g_jobs.begin(); it != g_jobs.end();)
            it = ((*it)->state.load(std::memory_order_acquire) == 1) ? g_jobs.erase(it) : std::next(it);
    }
    std::uint8_t OpeningCapCode() { return g_capCode.load(std::memory_order_relaxed); }
    int LiveCount() {
        int n = 0;
        for (const auto& r : g_rigs) n += r->home ? 1 : 0;
        return n;
    }

    static void GuideHole(const Rig& r, int a_k, const R::Canal& c, const float a_m[3], const float a_p[3], const float a_Rp[9], const float a_tp[3], float a_sp, GuideCanalOut& o) {
        o.holeOk = false;
        o.holeN  = 0;
        int ring[R::kInner]{}, n = 0;
        if (a_k == 0 && r.inner)
            for (int i = 0; i < R::kInner; ++i) ring[n++] = R::kInnerBody[i];
        else
            for (int i = 0; i < 4; ++i) ring[n++] = (a_k == 0 ? R::kFirstEntrance : R::kFirstAnalEnt) + i;
        float h[3] = { a_m[0], a_m[1], a_m[2] };
        if (a_k == 0 && r.inner) {
            float cc[3] = { 0.f, 0.f, 0.f };
            for (int i = 0; i < n; ++i)
                for (int j = 0; j < 3; ++j) cc[j] += 0.5f * (r.A[ring[i]][j] + r.B[ring[i]][j]) / static_cast<float>(n);
            const float v[3] = { cc[0] - a_m[0], cc[1] - a_m[1], cc[2] - a_m[2] };
            const float d    = R::Dot3(v, c.x);
            for (int j = 0; j < 3; ++j) h[j] = cc[j] - c.x[j] * d;
        }
        if (!std::isfinite(h[0]) || !std::isfinite(h[1]) || !std::isfinite(h[2])) return;
        float sum = 0.f;
        int   nb  = 0;
        for (int i = 0; i < n; ++i) {
            const int b = ring[i];
            if (b < 0 || b >= kN || !((r.mask >> b) & 1u)) continue;
            const float q[3] = { r.B[b][0] + r.off[b][0] - h[0], r.B[b][1] + r.off[b][1] - h[1], r.B[b][2] + r.off[b][2] - h[2] };
            const float d    = R::Dot3(q, c.x);
            const float w[3] = { q[0] - d * c.x[0], q[1] - d * c.x[1], q[2] - d * c.x[2] };
            const float e    = R::Len3(w) - r.rad[b];
            if (!std::isfinite(e)) continue;
            sum += e;
            ++nb;
        }
        const float v[3] = { a_p[0] - h[0], a_p[1] - h[1], a_p[2] - h[2] };
        const float d    = R::Dot3(v, c.x);
        const float w[3] = { v[0] - d * c.x[0], v[1] - d * c.x[1], v[2] - d * c.x[2] };
        float       wv[3];
        E::MulVec(a_Rp, h, wv);
        for (int j = 0; j < 3; ++j) o.holeU[j] = a_tp[j] + wv[j] * a_sp;
        o.holeDistU   = R::Len3(v) * a_sp;
        o.holeRadialU = R::Len3(w) * a_sp;
        o.holeOpenU   = nb > 0 ? (std::max)(0.f, sum / static_cast<float>(nb)) * a_sp : 0.f;
        o.holeN       = nb;
        o.holeOk      = nb > 0 && std::isfinite(o.holeU[0]) && std::isfinite(o.holeU[1]) && std::isfinite(o.holeU[2]) && std::isfinite(o.holeDistU) && std::isfinite(o.holeRadialU) &&
                   std::isfinite(o.holeOpenU);
    }

    bool GuideCanal(const float a_tipU[3], float a_reachU, GuideCanalOut& o, const float* a_baseU, HisWas* a_was) {
        o = GuideCanalOut{};
        const bool byLine = a_baseU && std::isfinite(a_baseU[0]) && std::isfinite(a_baseU[1]) && std::isfinite(a_baseU[2]);
        HisWas     was;
        if (a_was) { was = *a_was; *a_was = HisWas{}; }
        if (!a_tipU || !std::isfinite(a_tipU[0]) || !std::isfinite(a_tipU[1]) || !std::isfinite(a_tipU[2])) return false;
        bool  found   = false, bestIn = false;
        float bestKey = 0.f;
        for (const auto& up : g_rigs) {
            const Rig& r = *up;
            if (!r.home || !r.anchor || !(r.canalOk[0] || r.canalOk[1]) || r.men) continue;
            float Rp[9], tp[3], sp = 1.f;
            if (!PelvisNow(r, Rp, tp, &sp)) continue;
            ++o.women;
            const float d[3] = { a_tipU[0] - tp[0], a_tipU[1] - tp[1], a_tipU[2] - tp[2] };
            float       p[3];
            E::MulVecT(Rp, d, p);
            for (float& v : p) v /= sp;
            bool okc[2];
            for (int k = 0; k < 2; ++k) {
                okc[k]     = r.canalOk[k] && !((r.dark >> static_cast<std::uint32_t>(k)) & 1u);
                bool built = false;
                for (int b = 0; b < kN && okc[k] && !built; ++b) built = ((r.mask >> b) & 1u) && R::OpeningOf(b) == k;
                okc[k] = okc[k] && built;
            }
            int       lvl = 0;
            float     in = 0.f, rad = 0.f;
            int       ci  = -1, gate = -1;
            if (byLine) {
                const float db[3] = { a_baseU[0] - tp[0], a_baseU[1] - tp[1], a_baseU[2] - tp[2] };
                float       b[3];
                E::MulVecT(Rp, db, b);
                for (float& v : b) v /= sp;
                R::HisLine hl;
                ci  = R::HisPick(r.canal, okc, b, p, was.her == r.id ? was.kind : -1, hl);
                rad = hl.cross;
            } else
                ci = R::CanalPick(r.canal, okc, 2, p, lvl, in, rad);
            for (int k = 0; k < 2; ++k) {
                if (!okc[k]) continue;
                const R::Canal& c = r.canal[k];
                float           m[3], e[3];
                for (int j = 0; j < 3; ++j) { m[j] = c.o[j] + c.x[j] * c.mouth; e[j] = c.o[j] + c.x[j] * c.end; }
                const float dm[3]  = { p[0] - m[0], p[1] - m[1], p[2] - m[2] };
                const float dist   = R::Len3(dm) * sp;
                const bool  inside = ci == k;
                if (!inside && !(dist <= a_reachU)) continue;
                if (byLine) {
                    if (gate < 0) gate = GateOk(RE::TESForm::LookupByID<RE::Actor>(r.id)) ? 1 : 0;
                    if (gate == 0) break;
                }
                const float key = inside ? rad : dist;
                if (found && ((bestIn && !inside) || (bestIn == inside && !(key < bestKey)))) continue;
                found   = true;
                bestIn  = inside;
                bestKey = key;
                o.id    = r.id;
                std::snprintf(o.name, sizeof o.name, "%s", r.name.c_str());
                o.kind   = k;
                o.inside = inside;
                float wv[3];
                E::MulVec(Rp, m, wv);
                for (int j = 0; j < 3; ++j) o.mouthU[j] = tp[j] + wv[j] * sp;
                E::MulVec(Rp, e, wv);
                for (int j = 0; j < 3; ++j) o.endU[j] = tp[j] + wv[j] * sp;
                o.distU = dist;
                const float v[3] = { p[0] - c.o[0], p[1] - c.o[1], p[2] - c.o[2] };
                const float dd   = R::Dot3(v, c.x);
                const float wr[3] = { v[0] - dd * c.x[0], v[1] - dd * c.x[1], v[2] - dd * c.x[2] };
                o.inU     = (dd - c.mouth) * sp;
                o.radialU = R::Len3(wr) * sp;
                o.lenU    = (c.end - c.mouth) * sp;
                o.ringU   = (c.hi[0] - c.lo[0]) * sp;
                o.wallU   = c.wall * sp;
                o.scale   = sp;
                o.byLine  = byLine;
                o.crossU  = byLine && inside ? rad * sp : -1.f;
                {
                    float iw = 0.f, rw = 0.f;
                    o.inWalls = inside && (!byLine || R::CanalPoint(c, p, iw, rw) > 0);
                }
                GuideHole(r, k, c, m, p, Rp, tp, sp, o);
            }
        }
        if (a_was && byLine && found && o.inside) { a_was->her = o.id; a_was->kind = o.kind; }
        return found;
    }

    bool CanalLine(std::uint32_t a_actorId, int a_kind, const float a_baseU[3], const float a_tipU[3], CanalLineOut& o) {
        o = CanalLineOut{};
        if ((a_kind != 0 && a_kind != 1) || !a_baseU || !a_tipU) return false;
        for (const auto& up : g_rigs) {
            const Rig& r = *up;
            if (r.id != a_actorId) continue;
            if (!r.home || !r.anchor || r.men || !r.canalOk[a_kind] || ((r.dark >> static_cast<std::uint32_t>(a_kind)) & 1u)) return false;
            bool built = false;
            for (int b = 0; b < kN && !built; ++b) built = ((r.mask >> b) & 1u) && R::OpeningOf(b) == a_kind;
            float Rp[9], tp[3], sp = 1.f;
            if (!built || !PelvisNow(r, Rp, tp, &sp) || !(sp > 0.f)) return false;
            const R::Canal& c = r.canal[a_kind];
            const float     h[3] = { std::fabs(c.x[0]) < 0.7f ? 1.f : 0.f, std::fabs(c.x[0]) < 0.7f ? 0.f : 1.f, 0.f };
            float           s1[3], s2[3];
            R::Cross3(c.x, h, s1);
            if (!R::Norm3(s1)) return false;
            R::Cross3(c.x, s1, s2);
            for (int e = 0; e < 2; ++e) {
                const float* q    = e ? a_tipU : a_baseU;
                const float  d[3] = { q[0] - tp[0], q[1] - tp[1], q[2] - tp[2] };
                float        p[3];
                E::MulVecT(Rp, d, p);
                const float v[3] = { p[0] / sp - c.o[0], p[1] / sp - c.o[1], p[2] / sp - c.o[2] };
                (e ? o.inTipU : o.inBaseU) = (R::Dot3(v, c.x) - c.mouth) * sp;
                float* off = e ? o.offTipU : o.offBaseU;
                off[0]     = R::Dot3(v, s1) * sp;
                off[1]     = R::Dot3(v, s2) * sp;
            }
            o.lenU  = (c.end - c.mouth) * sp;
            o.wallU = c.wall * sp;
            o.ok    = std::isfinite(o.inBaseU) && std::isfinite(o.inTipU) && std::isfinite(o.offBaseU[0]) && std::isfinite(o.offBaseU[1]) && std::isfinite(o.offTipU[0]) &&
                   std::isfinite(o.offTipU[1]) && std::isfinite(o.lenU) && std::isfinite(o.wallU);
            return o.ok;
        }
        return false;
    }

    int HisOpening(std::uint32_t a_actorId, const float a_baseU[3], const float a_tipU[3], int a_was, HisOpeningOut& o) {
        o = HisOpeningOut{};
        if (!a_baseU || !a_tipU) return -1;
        const Rig* const r = FindRig(a_actorId);
        if (!r || !r->home || !r->anchor || r->men) return -1;
        if (!GateOk(RE::TESForm::LookupByID<RE::Actor>(a_actorId))) return -1;
        float Rp[9], tp[3], sp = 1.f;
        if (!PelvisNow(*r, Rp, tp, &sp) || !(sp > 0.f)) return -1;
        float q[2][3];
        for (int e = 0; e < 2; ++e) {
            const float* u    = e ? a_tipU : a_baseU;
            const float  d[3] = { u[0] - tp[0], u[1] - tp[1], u[2] - tp[2] };
            if (!std::isfinite(d[0]) || !std::isfinite(d[1]) || !std::isfinite(d[2])) return -1;
            E::MulVecT(Rp, d, q[e]);
            for (float& v : q[e]) v /= sp;
        }
        bool okc[2];
        OpenCanals(*r, okc);
        R::HisLine hl;
        const int  k = R::HisPick(r->canal, okc, q[0], q[1], a_was == kWasHers ? (r->depLvlNow[0][0] ? 0 : (r->depLvlNow[1][0] ? 1 : -1)) : a_was, hl);
        if (k < 0 || !CanalLine(a_actorId, k, a_baseU, a_tipU, o.line)) { o = HisOpeningOut{}; return -1; }
        const R::Canal& c = r->canal[k];
        o.kind    = k;
        o.level   = hl.lvl;
        o.levels  = c.levels;
        o.inU     = hl.in * sp;
        o.lenU    = (c.end - c.mouth) * sp;
        o.pct     = o.lenU > 0.f ? 100.f * o.inU / o.lenU : 0.f;
        o.crossU  = hl.cross * sp;
        o.wallU   = c.wall * sp;
        o.radialU = hl.radial * sp;
        return k;
    }

    int StrandWomen(const float (*a_tipU)[3], const bool* a_tipOk, StrandWoman* a_out, int a_max) {
        int n = 0;
        if (!a_tipU || !a_tipOk || !a_out) return 0;

        const bool               byLine = a_tipOk[0] && HisByLineOn();
        static PpbLips::ShaftView s_v;
        const bool               baseOk = byLine && PpbLips::ShaftOnce(s_v);
        for (const auto& up : g_rigs) {
            if (n >= a_max) break;
            const Rig& r = *up;
            if (!r.home || !r.anchor || !r.canalOk[0] || (r.dark & 1u)) continue;
            float Rp[9], tp[3], sp = 1.f;
            if (!PelvisNow(r, Rp, tp, &sp)) continue;
            bool okc[2];
            for (int k = 0; k < 2; ++k) {
                bool built = false;
                for (int b = 0; b < kN && !built; ++b) built = ((r.mask >> b) & 1u) && R::OpeningOf(b) == k;
                okc[k] = built && r.canalOk[k] && !((r.dark >> static_cast<std::uint32_t>(k)) & 1u);
            }
            if (!okc[0]) continue;
            StrandWoman o;
            o.id = r.id;
            const R::Canal& c = r.canal[0];
            o.lenU = (c.end - c.mouth) * sp;
            float m[3];
            for (int j = 0; j < 3; ++j) m[j] = c.o[j] + c.x[j] * c.mouth;
            for (int t = 0; t < kStrandTips; ++t) {
                o.tipDistU[t] = 1e30f;
                if (!a_tipOk[t] || !std::isfinite(a_tipU[t][0]) || !std::isfinite(a_tipU[t][1]) || !std::isfinite(a_tipU[t][2])) continue;
                const float d[3] = { a_tipU[t][0] - tp[0], a_tipU[t][1] - tp[1], a_tipU[t][2] - tp[2] };
                float       p[3];
                E::MulVecT(Rp, d, p);
                for (float& v : p) v /= sp;
                int   lvl = 0;
                float in = 0.f, rad = 0.f;
                if (t == 0 && byLine) {
                    o.tipIn[t] = false;
                    if (baseOk && GateOk(RE::TESForm::LookupByID<RE::Actor>(r.id))) {
                        const float db[3] = { s_v.P0[0] / kU2M - tp[0], s_v.P0[1] / kU2M - tp[1], s_v.P0[2] / kU2M - tp[2] };
                        float       b[3];
                        E::MulVecT(Rp, db, b);
                        for (float& v : b) v /= sp;
                        R::HisLine hl;
                        o.tipIn[t] = R::HisPick(r.canal, okc, b, p, r.depLvlNow[0][0] ? 0 : (r.depLvlNow[1][0] ? 1 : -1), hl) == 0;
                    }
                } else
                    o.tipIn[t] = R::CanalPick(r.canal, okc, 2, p, lvl, in, rad) == 0;
                const float dm[3] = { p[0] - m[0], p[1] - m[1], p[2] - m[2] }, da[3] = { p[0] - c.o[0], p[1] - c.o[1], p[2] - c.o[2] };
                o.tipDistU[t]  = R::Len3(dm) * sp;
                o.tipInU[t]    = (R::Dot3(da, c.x) - c.mouth) * sp;
            }
            for (int k = 0; k < kN; ++k) {
                if (!((r.mask >> k) & 1u) || R::kGroupOf[k] != R::kGClit) continue;
                o.clitOk     = true;
                o.clitFinger = r.touchWas[k] && r.clitFingerPts > 0;
                o.clitR      = r.rad[k] * sp;
                float a[3], b[3], w[3];
                for (int j = 0; j < 3; ++j) { a[j] = r.A[k][j] + r.off[k][j]; b[j] = r.B[k][j] + r.off[k][j]; }
                E::MulVec(Rp, a, w);
                for (int j = 0; j < 3; ++j) o.clitA[j] = tp[j] + w[j] * sp;
                E::MulVec(Rp, b, w);
                for (int j = 0; j < 3; ++j) o.clitB[j] = tp[j] + w[j] * sp;
            }
            a_out[n++] = o;
        }
        return n;
    }

    static_assert(TouchReaders::kContract == 1 && kN == 29);
    namespace {
        const Rig* TouchRig(std::uint32_t a_actorId, const RE::Actor* a) {
            const Rig*  r    = FindRig(a_actorId);
            const void* root = a ? a->Get3D(false) : nullptr;
            return r && r->home != 0 && r->anchor && root && root == r->root3D && r->pelvis && r->pelvis->parent ? r : nullptr;
        }

        bool TouchClosed(const Rig& r, RE::Actor* a, int c) { return TouchDarkC(r, c) || DressGate::TouchDark(a, c ? DressGate::kAnal : DressGate::kVaginal); }
        void TouchBy(const Rig& r, RE::Actor* a, int c, int lvl, float in, Depth::By& o) {
            o = Depth::By{};
            const float len = r.canal[c].end - r.canal[c].mouth;
            if (lvl <= 0 || !r.canalOk[c] || TouchClosed(r, a, c) || !std::isfinite(in) || !std::isfinite(len) || !(len > 0.f) || !std::isfinite(r.lastS) || !(r.lastS > 0.f)) return;
            o.level = static_cast<std::uint8_t>(lvl);
            o.atEnd = in >= len;
            o.inU   = in * r.lastS;
            o.pct   = 100.f * in / len;
        }
    }
    bool ReadLiveOpenings(std::uint32_t a_actorId, LiveOpenings& o) {
        o = LiveOpenings{};
        auto* a   = RE::TESForm::LookupByID<RE::Actor>(a_actorId);
        auto* you = RE::PlayerCharacter::GetSingleton();
        if (!a || !you || PpbApi::IsExcludedActor(a) || PpbApi::IsExcludedActor(you)) return false;
        const Rig* r = TouchRig(a_actorId, a);
        float      Rp[9], tp[3], sp = 1.f;
        if (!r || !PelvisNow(*r, Rp, tp, &sp)) return false;
        auto toW = [&](const float p[3], float w[3]) {
            for (int j = 0; j < 3; ++j) w[j] = tp[j] + (Rp[3 * j] * p[0] + Rp[3 * j + 1] * p[1] + Rp[3 * j + 2] * p[2]) * sp;
            return std::isfinite(w[0]) && std::isfinite(w[1]) && std::isfinite(w[2]);
        };
        o.men   = r->men;
        o.inner = r->inner;
        bool bad[2]{};
        for (int w = 0; w < 2; ++w) o.dark[w] = TouchClosed(*r, a, w);
        for (int k = 0; k < kN; ++k) {
            const int w = R::OpeningOf(k);
            if (!((r->mask >> k) & 1u) || o.dark[w] || (r->men && w == 0) || r->side[k].way == 2) continue;
            float A[3], B[3];
            for (int j = 0; j < 3; ++j) { A[j] = r->A[k][j] + r->off[k][j]; B[j] = r->B[k][j] + r->off[k][j]; }
            o.r[k] = r->rad[k] * sp;
            const bool ok = toW(A, o.a[k]) && toW(B, o.b[k]) && std::isfinite(o.r[k]) && o.r[k] > 0.f;
            if (ok) o.built |= 1u << k;
            else bad[w] = true;
        }
        for (int w = 0; w < 2; ++w) {
            const int g0 = w ? 2 : 0, g1 = w ? 2 : 1;
            bool      ok = r->canalOk[w] && !o.dark[w] && !(r->men && w == 0);
            for (int g = g0; g <= g1; ++g) {
                ok = ok && r->sOk[g];
                for (int i = 0; ok && i < 4; ++i) {
                    o.sr[g][i] = r->sR[g][i] * sp;
                    ok = toW(r->sA[g][i], o.sa[g][i]) && toW(r->sB[g][i], o.sb[g][i]) && std::isfinite(o.sr[g][i]) && o.sr[g][i] > 0.f;
                    bad[w] = bad[w] || !ok;
                }
            }
            o.sensors[w] = ok;
            if (!r->canalOk[w]) continue;
            const R::Canal& c = r->canal[w];
            float           m[3], e[3];
            for (int j = 0; j < 3; ++j) { m[j] = c.o[j] + c.x[j] * c.mouth; e[j] = c.o[j] + c.x[j] * c.end; }
            o.lenU[w]  = (c.end - c.mouth) * sp;
            o.canal[w] = toW(m, o.mouthU[w]) && toW(e, o.endU[w]) && std::isfinite(o.lenU[w]) && o.lenU[w] > 0.f;
        }
        for (int w = 0; w < 2; ++w)
            if (bad[w]) {
                o.sensors[w] = false;
                for (int k = 0; k < kN; ++k)
                    if (R::OpeningOf(k) == w) o.built &= ~(1u << k);
            }
        return true;
    }
    bool TakeDepth(std::uint32_t a_actorId, Depth& o) {
        o = Depth{};
        auto*      a     = RE::TESForm::LookupByID<RE::Actor>(a_actorId);
        auto*      you   = RE::PlayerCharacter::GetSingleton();
        const bool adult = a && you && !PpbApi::IsExcludedActor(a) && !PpbApi::IsExcludedActor(you);
        Rig* const mine  = FindRig(a_actorId);
        if (!mine) return false;
        const Rig::TouchDepth d = mine->td;
        for (int c = 0; c < 2; ++c)
            for (int p = 0; p < 3; ++p) { mine->td.topL[c][p] = 0; mine->td.topIn[c][p] = 0.f; }
        for (int& c : mine->td.last) c = -1;
        const Rig* r = adult ? TouchRig(a_actorId, a) : nullptr;
        if (!r) return false;
        const auto   now  = std::chrono::steady_clock::now();
        const double keep = 2.0 / static_cast<double>(ObjectHold::ApiHz());
        for (int p = 0; p < 3; ++p) {
            const int c = d.last[p];
            if (c >= 0 && std::chrono::duration<double>(now - d.lastAt[p]).count() <= keep) TouchBy(*r, a, c, d.topL[c][p], d.topIn[c][p], o.by[c][p]);
        }
        return true;
    }
    bool NowDepth(std::uint32_t a_actorId, Depth& o) {
        o = Depth{};
        auto* a   = RE::TESForm::LookupByID<RE::Actor>(a_actorId);
        auto* you = RE::PlayerCharacter::GetSingleton();
        if (!a || !you || PpbApi::IsExcludedActor(a) || PpbApi::IsExcludedActor(you)) return false;
        const Rig* r = TouchRig(a_actorId, a);
        if (!r) return false;
        if (std::chrono::duration<double>(std::chrono::steady_clock::now() - r->td.frameAt).count() > 2.0 / static_cast<double>(ObjectHold::ApiHz())) return true;
        for (int c = 0; c < 2; ++c)
            for (int p = 0; p < 3; ++p) TouchBy(*r, a, c, r->td.nowL[c][p], r->td.nowIn[c][p], o.by[c][p]);
        return true;
    }
}

#include "../PpbCheckParts.h"
namespace PpbPelvis {
    void CheckOf(RE::Actor* a, int a_kind, PpbCheckRule::Say& o) {
        namespace C = PpbCheckRule;
        o         = C::Say{};
        auto* npc = a ? a->GetActorBase() : nullptr;
        if (!npc || (a_kind != 0 && a_kind != 1) || a->IsPlayerRef() || a->IsDisabled() || PpbApi::IsExcludedActor(a) || GrabDiag::IsWerewolfActor(a)) return;
        const bool her = npc->IsFemale();
        if (!her && (a_kind == 0 || !AdultAny(a))) return;
        if (!On()) { o.why = C::Why::kOff; return; }
        if (her && !WomenOn()) { o.why = C::Why::kOff; return; }
        if (!AdultAny(a)) { o.why = C::Why::kKind; return; }
        const bool closed = DressGate::TouchDark(a, a_kind == 0 ? DressGate::kVaginal : DressGate::kAnal);
        if (OpeningStands(a->GetFormID(), a_kind)) { o.why = closed ? C::Why::kClosed : C::Why::kHavok; return; }
        if (SceneGate::PerActorOn() ? SceneGate::ExtraActorStandsDown(a) : HandBox::IsSceneSuspended()) { o.why = C::Why::kScene; return; }
        o.atU = DistToPlayer(a);
        o.toU = kNearU;
        if (o.atU > o.toU) { o.why = C::Why::kFar; return; }
        if (g_img == 2) { o.why = C::Why::kGameCode; return; }
        const Rig* r = FindRig(a->GetFormID());
        if (r && r->home) { o.why = C::Why::kMesh; o.raw = "her rig stands without a body of this opening"; return; }
        if (r) o.raw = r->refused.empty() ? r->saidWhy : r->refused;
        o.why = C::FromText(o.raw, r && !r->refused.empty() ? C::Why::kRefused : !r && LiveCount() >= R::kSlots ? C::Why::kFull : C::Why::kWaiting);
    }
}
