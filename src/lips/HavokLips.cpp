// HavokLips.cpp - the Havok lips
#include "HavokLips.h"
#include "LipRule.h"
#include "../LeHead.h"
#include "LipFit.h"
#include "../breast/BreastCommon.h"
#include "../breast/Engine.h"
#include "../breast/Softbody.h"
#include "../breast/PrivateWorld.h"
#include "../breast/BreastTuning.h"
#include "../breast/OwnSkin.h"
#include "../breast/OwnLipsMap.h"
#include "../Tuning.h"
#include "../CapFix.h"
#include "../PpbApi.h"
#include "../Interop.h"
#include "../HandBox.h"
#include "../RigWorld.h"
#include "../shlong/HavokShlong.h"
#include "../shlong/AgeGuard.h"
#include "../GameFile.h"
#include "../CapsuleDescriptor.h"
#include "../SceneGate.h"
#include "../MouthManyRule.h"

#include "RE/H/hkpContactListener.h"
#include "RE/H/hkpContactPointEvent.h"
#include "RE/H/hkpConvexVerticesShape.h"
#include "RE/H/hkpListShape.h"

namespace PpbLips {
    namespace {
        namespace E  = PpbBreast::Engine;
        namespace SB = PpbBreast::Softbody;
        namespace OS = PpbBreast::OwnSkin;
        namespace LM = PpbBreast::OwnLipsMap;
        namespace PW = PpbBreast::PrivateWorld;
        namespace R  = Rule;
        namespace FT = Fit;
        constexpr float kU2M          = E::kSkyrimToHavok;
        constexpr int   kL            = R::kLips;
        constexpr int   kQualityDebris = 2;
        static_assert(R::kPcwOneMark == SB::kPcwOneMark, "LipRule's mark must be Softbody's");

        std::atomic<bool>          g_any{ false };
        std::atomic<bool>          g_live[R::kSlots]{};
        std::atomic<bool>          g_host[R::kSlots]{};
        std::atomic<std::uint32_t> g_owner[R::kSlots]{};
        std::atomic<std::uint32_t> g_hands[R::kSlots]{};
        std::atomic<std::uint32_t> g_partWand{ 9 }, g_partHead{ 10 };
        std::atomic<std::uint32_t> g_held[2]{};
        std::atomic<std::uint32_t> g_refused{ 0 };
        std::atomic<std::uint8_t>  g_capCode{ 0 };
        std::atomic<bool>          g_realPartner{ false };
        std::atomic<std::uint32_t> g_touch[R::kSlots][kL]{};
        std::atomic<std::uint32_t> g_pen[R::kSlots][kL]{};
        std::atomic<std::uint32_t> g_other[R::kSlots][kL]{};
        std::atomic<std::uint32_t> g_otherBox[R::kSlots][kL]{};
        std::atomic<bool>          g_shaftLive[R::kSlots]{};
        std::atomic<std::uint32_t> g_finger[R::kSlots]{};
        std::atomic<std::uint32_t> g_fingerMask[R::kSlots][R::kFingerCopies]{};
        std::atomic<std::uint64_t> g_points{ 0 }, g_capped{ 0 }, g_released{ 0 };

        struct LipListener final : RE::hkpContactListener {
            std::uint32_t slot{ 0xFFFFFFFFu }, lip{ 0xFFFFFFFFu };
            void ContactPointCallback(const RE::hkpContactPointEvent& e) override;
        };
#pragma code_seg(push, ".hlips")
        __declspec(noinline) void LipListener::ContactPointCallback(const RE::hkpContactPointEvent& e) {
            const std::uint32_t s = slot, k = lip;
            if (s >= static_cast<std::uint32_t>(R::kSlots) || k >= static_cast<std::uint32_t>(kL)) return;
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
            const std::uint32_t bits = R::TouchBits(distBits, impBits);
            g_touch[s][k].fetch_or(bits, std::memory_order_relaxed);
            const std::uint32_t ov = R::OverlapBits(distBits);
            if (ov) {
                std::uint32_t cur = g_pen[s][k].load(std::memory_order_relaxed);
                while (ov > cur && !g_pen[s][k].compare_exchange_weak(cur, ov, std::memory_order_relaxed)) {}
            }
            const bool counts = other && R::PartnerCounts(g_realPartner.load(std::memory_order_relaxed), bits);
            if (counts) g_other[s][k].store(other->collidable.broadPhaseHandle.collisionFilterInfo.filter, std::memory_order_relaxed);
            if (counts) {
                const RE::hkpShape* const osh = other->collidable.shape;
                g_otherBox[s][k].store((osh && osh->type == RE::hkpShapeType::kBox) ? 1u : 0u, std::memory_order_relaxed);
            }
            if (!props) return;
            const bool mf = e.type == RE::hkpContactPointEvent::Type::kManifold || e.type == RE::hkpContactPointEvent::Type::kExpandManifold;
            const int  w  = R::CapWrite(mf, props->maxImpulse.value, g_capCode.load(std::memory_order_relaxed));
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
        LipListener g_lis[R::kSlots][kL];
        bool        g_lisInit = false;
        void ListenersInit() {
            if (g_lisInit) return;
            for (int s = 0; s < R::kSlots; ++s)
                for (int k = 0; k < kL; ++k) {
                    g_lis[s][k].slot = static_cast<std::uint32_t>(s);
                    g_lis[s][k].lip  = static_cast<std::uint32_t>(k);
                }
            g_lisInit = true;
        }

        struct ImgRow { std::uintptr_t off; std::uint8_t b[24]; std::size_t n; const char* what; };
        int         g_img = 0;
        std::string g_imgWhy;
        float       g_tab[256]{};
        void ImageCheck() {
            const std::uintptr_t     base   = REL::Module::get().base();
            static constexpr ImgRow  rows[] = {
                { 0xAE9945u, { 0x3B, 0xBD, 0x20, 0x01, 0x00, 0x00, 0x7D, 0x0C, 0x41, 0x80, 0x7C, 0x24, 0x12, 0x00, 0x74, 0x04, 0x80, 0x66, 0x13, 0xFD }, 20, "the pairing fix-up after a NEW point's callbacks" },
                { 0xAE9C6Au, { 0x41, 0x80, 0x7C, 0x24, 0x12, 0x00 }, 6, "the pairing fix-up after the other points' callbacks: its test of the point before" },
                { 0xAE9C8Au, { 0x80, 0x66, 0x13, 0xFD }, 4, "the pairing fix-up after the other points' callbacks: its clear" },
                { 0xAE91A6u, { 0x41, 0xC6, 0x42, 0x13, 0x01, 0x85, 0xF6, 0x7E, 0x20, 0x42, 0xF6, 0x44, 0x11, 0x13, 0x02, 0x75, 0x18, 0x42, 0x38, 0x54, 0x11, 0x12 }, 22, "the birth rule (allocateContactPoint)" },
                { 0xAD94D0u, { 0x80, 0x64, 0x01, 0x43, 0xFD }, 5, "the removal fix-up (freeContactPoint)" },
                { 0xB82827u, { 0x44, 0x0F, 0xB6, 0x01 }, 4, "the contact builder: its read of the flags" },
                { 0xB82830u, { 0x41, 0x83, 0xE0, 0x02 }, 4, "the contact builder: its test of the pairing flag" },
                { 0xB829F0u, { 0x41, 0xC6, 0x01, 0x11 }, 4, "the contact builder: a single contact schema" },
                { 0xB82A0Eu, { 0xC6, 0x00, 0x13, 0x43, 0x8B, 0x84, 0x82, 0x90, 0xD1, 0x77, 0x01 }, 11, "the contact builder: a single contact WITH a limit, read from the table" },
                { 0xAE5207u, { 0x41, 0xB9, 0x02, 0x00, 0x00, 0x00 }, 6, "the step's manifold callbacks (type 2) fired before the build" },
            };
            std::string why;
            for (const ImgRow& r : rows) {
                const auto* p = reinterpret_cast<const std::uint8_t*>(base + r.off);
                for (std::size_t i = 0; i < r.n; ++i)
                    if (p[i] != r.b[i]) {
                        if (why.empty()) why = fmt::format("{} (module+0x{:X}), byte {} is 0x{:02X} (0x{:02X} expected)", r.what, r.off, i, p[i], r.b[i]);
                        break;
                    }
            }
            float tab[256];
            std::memcpy(tab, reinterpret_cast<const void*>(base + 0x177D190u), sizeof tab);
            bool inc = true;
            for (int i = 0; i < 255 && inc; ++i) inc = tab[i] < tab[i + 1];
            if (why.empty() && !(std::bit_cast<std::uint32_t>(tab[0]) == 0u && std::bit_cast<std::uint32_t>(tab[1]) == 0x3C23D70Au && tab[255] == 1000002.f && inc))
                why = fmt::format("Havok's limit table (module+0x177D190): [0] 0x{:08X}, [1] 0x{:08X}, [255] {:g}, strictly increasing {} (0 / 0x3C23D70A / 1000002 / yes expected)",
                                  std::bit_cast<std::uint32_t>(tab[0]), std::bit_cast<std::uint32_t>(tab[1]), tab[255], inc ? "yes" : "NO");
            std::string sw;
            if (why.empty() && !E::S1fSlideEngineCheck(&sw)) why = "the slide joint's engine check failed: " + sw;
            if (why.empty()) {
                std::memcpy(g_tab, tab, sizeof tab);
                g_img = 1;
                logger::info("HLIPS IMAGE: the contact cap's bytes ({} rows), Havok's limit table and the slide joint's engine check PASSED - the Havok lips may be built "
                             "(lipHavok 1)", std::size(rows));
            } else {
                g_img    = 2;
                g_imgWhy = why;
                logger::warn("HLIPS IMAGE: REFUSED for this session - {} - every woman keeps the depth gauge (lipHavok is read, nothing is built)", why);
            }
        }

        using EntityAddListenerFn = void* (*)(RE::hkpEntity*, RE::hkpContactListener*);
        bool AddListener(void* a_hk, LipListener* a_l, std::string& a_why) {

            auto* const  rb   = static_cast<RE::hkpRigidBody*>(a_hk);
            auto* const  base = reinterpret_cast<std::uint8_t*>(rb) + 0x290;
            auto         data = [&]() { return *reinterpret_cast<RE::hkpContactListener* const*>(base); };
            auto         size = [&]() { return static_cast<int>(*reinterpret_cast<const std::uint16_t*>(base + 8)); };
            const int    n0   = size();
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

        float F(float v, float d) { return std::isfinite(v) ? v : d; }
        bool  On() { return F(ObjectHold::g_tune.lipHavok, 1.f) >= 0.5f; }
        float WinU() { const float v = ObjectHold::g_tune.lipHavokWinU; return (std::isfinite(v) && v > 0.f) ? v : 1.5f; }
        float UpS() { const float v = ObjectHold::g_tune.lipHavokUpS; return (std::isfinite(v) && v > 0.f) ? v : 0.5f; }
        float CapNs() { const float v = F(ObjectHold::g_tune.lipHavokCap, 0.5f); return v > 0.f ? v : 0.f; }
        bool  KeepTenants() { return F(ObjectHold::g_tune.pcwKeepTenants, 1.f) >= 0.5f; }
        float Hz() { const float v = ObjectHold::g_tune.lipHavokHz; return (std::isfinite(v) && v > 0.f) ? v : 2.3f; }

        float UpU() { const float v = ObjectHold::g_tune.lipHavokUpU; return std::isfinite(v) ? (v > 0.f ? v : 0.f) : 0.25f; }
        float BackU() { const float v = ObjectHold::g_tune.lipHavokBackU; return std::isfinite(v) ? (v > 0.f ? v : 0.f) : 0.2f; }
        float BackSideU() { const float v = ObjectHold::g_tune.lipHavokBackSideU; return std::isfinite(v) ? v : 0.4f; }
        float CornerInU() { const float v = ObjectHold::g_tune.lipHavokCornerInU; return std::isfinite(v) ? (v > 0.f ? v : 0.f) : 0.5f; }
        bool  CornerSkin() { return F(ObjectHold::g_tune.lipHavokCornerSkin, 1.f) >= 0.5f; }
        float RingK() { const float v = ObjectHold::g_tune.lipHavokRing; return std::isfinite(v) ? (v > 0.f ? (v > 1.f ? 1.f : v) : 0.f) : 1.f; }

        float HeldShare() { const float v = ObjectHold::g_tune.lipHavokHeldShare; return R::HeldShareOf(std::isfinite(v) ? v : 0.5f); }

        bool  OwnFullOn() { return R::OwnFullKeyOn(ObjectHold::g_tune.lipHeldOwnFull); }

        bool  BoxHalfOn() { return R::BoxHalfKeyOn(ObjectHold::g_tune.lipHeldBoxHalf); }

        bool  FitOn() { return FT::KeyOn(ObjectHold::g_tune.lipFitHer); }

        bool  ShaftOn() { return R::ShaftKeyOn(ObjectHold::g_tune.lipHavokShaft); }

        bool  FingerRoundOn() { return R::Key1On(ObjectHold::g_tune.lipFingerRound); }

        float DropFull(int a_k) {
            float o[3]{};
            LM::CapRide(a_k, 1.f, ObjectHold::MouthPhonemeMax(), ObjectHold::MouthPhoneme2Max(), o);
            return -o[2];
        }

        float UpXCorner() { return 0.5f * (std::fabs(LM::TablesV4::kCapB[0][0]) + std::fabs(LM::TablesV4::kCapB[5][0])); }

        struct Rig {
            RE::FormID    id{ 0 };
            std::string   name;
            int           slot{ -1 };
            const void*   root3D{ nullptr };
            int           home{ 0 };
            void*         priv{ nullptr };
            float         org[3]{};
            void*         lip[kL]{};
            void*         anc[kL]{};
            void*         ss[R::kRods]{};
            int           nRods{ 0 };
            float         c[kL][3]{};
            R::Window     win[kL]{};
            float         sBuild{ 1.f }, winU{ 1.5f }, upS{ 0.5f };

            float         upU{ 0.f }, cornerIn{ 0.f }, ringK{ 0.f };
            bool          cornerSkin{ false };
            void*         sd[kL]{};
            float         backLim[kL]{};
            void*         tieBs[R::kRods]{};
            float         tiePB[R::kRods][3]{};
            int           nTies{ 0 };
            double        boneUs{ 0.0 };
            int           backWrites{ 0 }, backFails{ 0 }, pivotWrites{ 0 }, pivotFails{ 0 };

            bool          heldWin[kL]{};
            R::Stops      stopsNow[kL]{};
            float         backPre[kL]{};
            int           heldOn{ 0 }, heldFrames{ 0 }, heldWrites{ 0 }, heldFails{ 0 };
            float         heldDeepest{ 0.f };
            int           ownFullFrames{ 0 }, ownBoxFrames{ 0 }, ownSrcBoxFrames{ 0 };
            float         ownFullDeepest{ 0.f };

            float         VSold[kL][3]{}, WSold[3]{};
            float         lastR[9]{}, lastS{ 1.f };
            bool          lastOk{ false }, needReseat{ true };

            std::string   refused;
            std::uint64_t retryAt{ 0 };
            int           q{ -128 };
            bool          heldWas{ false }, touchWas[kL]{}, stopWas[kL]{};
            int           partnerWas[kL]{};
            float         penMaxT[kL]{}, offMaxT[kL]{};
            std::chrono::steady_clock::time_point saidContact{}, statT0{};
            int           frames{ 0 }, framesTouched{ 0 }, framesHeld{ 0 }, reseats{ 0 }, lets{ 0 }, slips{ 0 }, rodFails{ 0 };
            float         offMaxW{ 0.f }, penMaxW{ 0.f };
            double        driveUs{ 0.0 };
            std::string   saidWhy;

            void*         shaft{ nullptr };
            int           shaftN{ 0 };
            bool          shaftFailed{ false };
            float         shA[E::kMaxListChildren][3]{}, shB[E::kMaxListChildren][3]{}, shR[E::kMaxListChildren]{};
            int           shaftFrames{ 0 }, shaftPlaces{ 0 }, shaftRewrites{ 0 }, shaftFails{ 0 }, shaftTouch{ 0 };

            float              c0[kL][3]{};
            bool               fitOn{ false };
            std::uint32_t      fitFace{ 0 };
            const FT::HeadFit* fit{ nullptr };
            bool               boxHalf[kL]{};
            int                ownBoxHalfFrames{ 0 };
            std::uint32_t      ageGen{ AgeGuard::g_genHer.load(std::memory_order_relaxed) };
            float              rdOff[kL][3]{}, rdRide[kL][3]{};
            bool               rdOk{ false };
            bool               byFinger{ false };
            int                rideYes{ 0 }, rideNot{ 0 }, rideBlind{ 0 };

            void*         fng[R::kFingerCopies]{};
            float         fgA[R::kFingerCopies][R::kCopyCapsMax][3]{}, fgB[R::kFingerCopies][R::kCopyCapsMax][3]{}, fgR[R::kFingerCopies][R::kCopyCapsMax]{};
            bool          fgHad[R::kFingerCopies]{};
            float         fgP[R::kFingerCopies][3]{}, fgQ[R::kFingerCopies][4]{}, fgDt{ 0.f };
            bool          fgFailed{ false };
            int           fgFrames{ 0 }, fgPlaces{ 0 }, fgRewrites{ 0 }, fgFails{ 0 }, fgInside{ 0 };

            R::BounceTrack bt[kL]{};
            float          rideDrv[kL][3]{};
            int            bounces{ 0 }, jumps{ 0 }, steps2{ 0 }, asleep{ 0 };
            double         touchS{ 0.0 };
        };
        std::vector<std::unique_ptr<Rig>> g_rigs;
        bool          g_slotUsed[R::kSlots]{};
        std::uint64_t g_frame = 0, g_nextScan = 0;
        std::uint64_t g_builds = 0, g_refusals = 0;
        bool          g_onWas = false;
        float         g_winWas = -1.f, g_upWas = -1.f;
        bool          g_wpnOk[2]{};
        bool          g_srcBox[2]{};

        std::uint32_t FaceNpcOf(RE::Actor* a) {
            auto* npc = a ? a->GetActorBase() : nullptr;
            if (npc)
                if (auto* rt = npc->GetRootFaceNPC(); rt) npc = rt;
            return npc ? npc->GetFormID() : 0u;
        }
        std::unordered_map<std::string, std::unique_ptr<FT::HeadFit>> g_fits;
        std::unordered_map<std::uint32_t, const FT::HeadFit*> g_fitByFace;
        std::unordered_set<std::uint32_t> g_ownLips;
        std::unordered_set<std::uint32_t> g_sceneFit;
        void NoteFace(std::uint32_t a_face, const FT::HeadFit* a_fit) {
            if (a_face != 0u && (a_face >> 24) != 0xFFu) g_fitByFace[a_face] = a_fit;
        }
        std::string HeadPathOf(std::uint32_t a_face) {
            auto* npc = a_face ? RE::TESForm::LookupByID<RE::TESNPC>(a_face) : nullptr;
            if (!npc) return std::string();
            const char*   fname = nullptr;
            std::uint32_t local = 0;
            auto*         dh    = RE::TESDataHandler::GetSingleton();
            if ((a_face >> 24) == 0xFEu) {
                local = a_face & 0xFFFu;
                if (auto* f = dh ? dh->LookupLoadedLightModByIndex(static_cast<std::uint16_t>((a_face >> 12) & 0xFFFu)) : nullptr) fname = f->fileName;
            } else {
                local = a_face & 0xFFFFFFu;
                if (auto* f = dh ? dh->LookupLoadedModByIndex(static_cast<std::uint8_t>(a_face >> 24)) : nullptr) fname = f->fileName;
            }
            if (!fname)
                if (auto* f0 = npc->GetFile(0)) fname = f0->fileName;
            if (!fname || !*fname) return std::string();
            return fmt::format("meshes\\actors\\character\\facegendata\\facegeom\\{}\\{:08X}.NIF", fname, local);
        }

        const FT::HeadFit* FitOf(RE::Actor* a, std::uint32_t& a_face, std::string& a_path) {
            a_face = 0;
            a_path.clear();
            auto* const you = RE::PlayerCharacter::GetSingleton();
            if (!a || !you || PpbApi::IsExcludedActor(a) || PpbApi::IsExcludedActor(you)) return nullptr;
            a_face = FaceNpcOf(a);
            a_path = HeadPathOf(a_face);
            auto& e = g_fits[BodyDiskCore::Lower(a_path)];
            if (e) { NoteFace(a_face, e.get()); return e.get(); }
            e             = std::make_unique<FT::HeadFit>();
            const auto t0 = std::chrono::steady_clock::now();
            if (a_path.empty()) e->why = "her head file's name is not known (her defining plugin did not resolve)";
            else {
                std::vector<std::uint8_t> buf;
                if (!GameFile::Read(a_path, buf)) e->why = "no head file (loose or BSA)";
                else {
                    std::string le;
                    if (PpbLeHead::Is(buf.data(), buf.size())) {
                        std::vector<std::uint8_t> se;
                        std::string               w;
                        if (!ObjectHold::HeadLeFileOn()) le = "; headLeFile 1 reads it";
                        else if (PpbLeHead::ToSe(buf.data(), buf.size(), se, w)) {
                            logger::info("LEHEAD '{}': an old Skyrim LE head file, read as the SE file it would be for her mouth's own place (headLeFile 1)", a_path);
                            buf.swap(se);
                        } else
                            le = "; " + w;
                    }
                    (void)FT::MeasureFile(buf.data(), buf.size(), *e, PpbBreast::OwnSkin::HeadTakenByMesh(a_path.c_str()));
                    if (!e->ok) e->why += le;
                }
            }
            e->us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            NoteFace(a_face, e.get());
            return e.get();
        }

        bool BoxShaped(const RE::hkpShape* a_sh, int a_depth = 0) {
            if (!a_sh || !E::IsLikelyPointer(a_sh)) return false;
            if (a_sh->type == RE::hkpShapeType::kBox) return true;
            static const std::uintptr_t s_hull = REL::Relocation<std::uintptr_t>{ RE::VTABLE_hkpConvexVerticesShape[0] }.address();
            static const std::uintptr_t s_list = REL::Relocation<std::uintptr_t>{ RE::VTABLE_hkpListShape[0] }.address();
            static const std::uintptr_t s_xf   = REL::Relocation<std::uintptr_t>{ RE::VTABLE_hkpConvexTransformShape[0] }.address();
            const std::uintptr_t        vt     = *reinterpret_cast<const std::uintptr_t*>(a_sh);
            if (vt == s_hull) {
                const auto* const cv = static_cast<const RE::hkpConvexVerticesShape*>(a_sh);
                if (cv->numVertices != 8 || cv->rotatedVertices.size() < 2 || !cv->rotatedVertices.data()) return false;
                float v[8][3];
                for (int i = 0; i < 8; ++i) {
                    const auto&       f = cv->rotatedVertices.data()[i / 4];
                    alignas(16) float x[4], y[4], z[4];
                    _mm_store_ps(x, f.x.quad);
                    _mm_store_ps(y, f.y.quad);
                    _mm_store_ps(z, f.z.quad);
                    v[i][0] = x[i & 3];
                    v[i][1] = y[i & 3];
                    v[i][2] = z[i & 3];
                }
                return R::HullIsBox(v, 8);
            }
            if (vt == s_xf && a_depth < 3)
                return BoxShaped(*reinterpret_cast<const RE::hkpShape* const*>(reinterpret_cast<const std::uint8_t*>(a_sh) + 0x30), a_depth + 1);
            if (vt == s_list && a_depth == 0) {
                const auto* const ls = static_cast<const RE::hkpListShape*>(a_sh);
                const int         n  = static_cast<int>(ls->childInfo.size());
                if (n < 1 || n > E::kMaxListChildren || !ls->childInfo.data()) return false;
                for (int i = 0; i < n; ++i)
                    if (!BoxShaped(ls->childInfo.data()[i].shape, 1)) return false;
                return true;
            }
            return false;
        }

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
        bool Covered(RE::Actor* a) {
            return a && !a->IsPlayerRef() && !a->IsDisabled() && !PpbApi::IsExcludedActor(a) && !PpbApi::IsChildActor(a);
        }

        void MeasureOther(RE::ProcessLists* a_pl) {
            RE::Actor* best = nullptr;
            float      bd   = 400.f;
            for (auto& hnd : a_pl->highActorHandles) {
                auto        ap  = hnd.get();
                auto*       a   = ap.get();
                auto* const npc = a ? a->GetActorBase() : nullptr;
                if (!npc || !npc->IsFemale()) continue;
                const float         d    = DistToPlayer(a);
                const std::uint32_t face = FaceNpcOf(a);
                if (!(d < bd) || face == 0u || (face >> 24) == 0xFFu || g_fitByFace.count(face)) continue;
                if (!Covered(a) || !a->Get3D(false) || CapsuleDescriptor::PeekFamilyOf(a) != CapsuleDescriptor::Family::HumanF) continue;
                best = a;
                bd   = d;
            }
            if (!best) return;
            std::uint32_t            face = 0;
            std::string              path;
            const FT::HeadFit* const f = FitOf(best, face, path);
            if (!f) return;
            logger::info("HLIPS FIT {:08X} '{}': measured for her mouth's touch places (her Havok lips do not stand) - {}", best->GetFormID(), best->GetName() ? best->GetName() : "",
                         f->ok ? fmt::format("her head '{}' ({} points = table {}), mean ({:+.2f} {:+.2f} {:+.2f}), the longest {:.2f} u | read + measured in {:.0f} us, once per file", f->shape, f->n, f->topo,
                                             f->mean[0], f->mean[1], f->mean[2], f->most, f->us)
                               : fmt::format("NOT MEASURED ({}): her mouth's touch places stay at the sculpt's", f->why));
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

        void HeadToHome(const OS::LipHavokIn& a_in, const float a_org[3], const float a_u[3], float a_m[3]) {
            float v[3] = { a_u[0] * a_in.s, a_u[1] * a_in.s, a_u[2] * a_in.s }, w[3];
            E::MulVec(a_in.R, v, w);
            for (int k = 0; k < 3; ++k) a_m[k] = (a_in.t[k] + w[k]) * kU2M - a_org[k];
        }
        void Targets(const Rig& r, const OS::LipHavokIn& a_in, float a_P[kL][3]) {
            for (int k = 0; k < kL; ++k) {
                const float u[3] = { r.c[k][0] + a_in.ride[k][0], r.c[k][1] + a_in.ride[k][1], r.c[k][2] + a_in.ride[k][2] };
                HeadToHome(a_in, r.org, u, a_P[k]);
            }
        }

        void TiePivotB(const Rig& r, const OS::LipHavokIn& a_in, int a_i, float a_pb[3]) {
            const int ka = R::kRodA[a_i], kb = R::kRodB[a_i];
            for (int j = 0; j < 3; ++j) a_pb[j] = ((r.c[ka][j] + a_in.ride[ka][j]) - (r.c[kb][j] + a_in.ride[kb][j])) * r.sBuild * kU2M;
        }
        void SetTiePivotsLive(Rig& r, const OS::LipHavokIn& a_in) {
            const float zero[3]{};
            for (int i = 0; i < r.nTies; ++i) {
                float pb[3];
                TiePivotB(r, a_in, i, pb);
                if (pb[0] == r.tiePB[i][0] && pb[1] == r.tiePB[i][1] && pb[2] == r.tiePB[i][2]) continue;
                if (E::SetTiePivots(r.tieBs[i], zero, pb)) {
                    std::memcpy(r.tiePB[i], pb, sizeof pb);
                    ++r.pivotWrites;
                } else
                    ++r.pivotFails;
            }
        }
        void SetRodLengths(Rig& r, const float a_P[kL][3]) {
            for (int i = 0; i < r.nRods; ++i) {
                const float d[3] = { a_P[R::kRodA[i]][0] - a_P[R::kRodB[i]][0], a_P[R::kRodA[i]][1] - a_P[R::kRodB[i]][1], a_P[R::kRodA[i]][2] - a_P[R::kRodB[i]][2] };
                if (!E::SetLinkLength(r.ss[i], R::Len3(d))) ++r.rodFails;
            }
        }

        void SlotOff(Rig& r) {
            if (r.slot < 0) return;
            g_live[r.slot].store(false, std::memory_order_release);
            g_owner[r.slot].store(0, std::memory_order_relaxed);
            g_hands[r.slot].store(0, std::memory_order_relaxed);
            g_host[r.slot].store(false, std::memory_order_relaxed);
            g_shaftLive[r.slot].store(false, std::memory_order_relaxed);
            g_finger[r.slot].store(0, std::memory_order_relaxed);
            for (auto& m : g_fingerMask[r.slot]) m.store(0, std::memory_order_relaxed);
            for (int k = 0; k < kL; ++k) {
                g_touch[r.slot][k].store(0, std::memory_order_relaxed);
                g_pen[r.slot][k].store(0, std::memory_order_relaxed);
                g_other[r.slot][k].store(0, std::memory_order_relaxed);
                g_otherBox[r.slot][k].store(0, std::memory_order_relaxed);
            }
            g_slotUsed[r.slot] = false;
            r.slot             = -1;
        }
        void BodiesOut(Rig& r, bool a_touch) {
            if (r.priv && a_touch && !PW::Faulted(r.priv)) {
                PW::JoinAll();
                for (int k = 0; k < kL; ++k) {
                    if (r.lip[k]) E::RemoveBodyFromHkpWorld(r.lip[k], r.priv);
                    if (r.anc[k]) E::RemoveBodyFromHkpWorld(r.anc[k], r.priv);
                }
                if (r.shaft) E::RemoveBodyFromHkpWorld(r.shaft, r.priv);
                for (void* f : r.fng)
                    if (f) E::RemoveBodyFromHkpWorld(f, r.priv);
            }
            for (int c = 0; c < R::kFingerCopies; ++c) { r.fng[c] = nullptr; r.fgHad[c] = false; }
            r.fgFailed = false;
            for (int k = 0; k < kL; ++k) r.lip[k] = r.anc[k] = nullptr;
            r.shaft       = nullptr;
            r.shaftN      = 0;
            r.shaftFailed = false;
            for (auto& p : r.ss) p = nullptr;
            r.nRods = 0;
            for (auto& p : r.sd) p = nullptr;
            for (auto& p : r.tieBs) p = nullptr;
            r.nTies = 0;
            for (float& v : r.backLim) v = 0.f;
            for (int k = 0; k < kL; ++k) { r.heldWin[k] = false; r.backPre[k] = 0.f; }
        }
        void Teardown(Rig& r, bool a_touch, const char* a_why, bool a_refused = false, bool a_scene = false) {
            const bool was = r.home != 0;
            BodiesOut(r, a_touch);
            SlotOff(r);
            if (was)
                logger::info("HLIPS DOWN {:08X} '{}': {} - {}{}", r.id, r.name, a_why ? a_why : "?",
                             a_refused ? "nothing of PPB's drives her lips while that lasts" : a_scene ? "nothing of PPB's writes her lips until her scene ends (PPA, OStim or SexLab has her mouth); built again after it"
                                       : "her lips go back to the depth gauge (it eases them home from where her bodies left them)",
                             a_touch ? "" : " (her PCW was not touched: its bodies left, never stepped again by us)");
            r.home       = 0;
            r.priv       = nullptr;
            r.lastOk     = false;
            r.needReseat = true;
            r.heldWas    = false;
            r.rdOk       = false;
            for (int k = 0; k < kL; ++k) { r.touchWas[k] = r.stopWas[k] = false; r.penMaxT[k] = r.offMaxT[k] = 0.f; }
            r.saidWhy.clear();
        }
        void ReleaseAll(const char* a_why, bool a_touch) {
            for (auto& r : g_rigs) Teardown(*r, a_touch && r->home, a_why);
            g_rigs.clear();
            g_any.store(false, std::memory_order_relaxed);
        }

        bool Build(Rig& r, RE::Actor* a, bool a_rigHost, std::string& a_why, bool& a_hard) {
            a_hard = false;
            const auto t0 = std::chrono::steady_clock::now();
            OS::LipHavokIn in;
            if (!OS::LipHavokRead(a, in) || !in.ok) { a_why = "her lips are not driven by PPB now (no own-lips head, not checked, FOREIGN, or not the v4 tables)"; return false; }
            if (!in.atRest) { a_why = "her lips are off their rest (the depth gauge holds a touch now): built once they are home"; return false; }
            void* w = nullptr;
            float org[3]{};
            bool  st = false;
            const int home = HomeNow(r.id, a_rigHost, &w, org, &st);
            if (!home) { a_why = "NO PCW HOME (no breast PCW, no rigs' PCW): her lips stay on the depth gauge (PCW Lite does not exist yet; the game world has no contact cap)"; return false; }
            if (g_img != 1) { a_why = "the image check refused the Havok lips this session: " + g_imgWhy; a_hard = true; return false; }
            if (!PW::ThreadHasHavokHeap()) { a_why = "this thread has no Havok heap (the listener's add may allocate)"; return false; }
            const int slot = AllocSlot();
            if (slot < 0) { a_why = fmt::format("{} Havok lip rigs stand already", R::kSlots); return false; }
            ListenersInit();
            r.slot   = slot;
            r.home   = home;
            r.priv   = w;
            std::memcpy(r.org, org, sizeof org);
            r.sBuild = in.s;
            r.winU   = WinU();
            r.upS    = UpS();
            r.upU        = UpU();
            r.cornerIn   = CornerInU();
            r.cornerSkin = CornerSkin();
            r.ringK      = RingK();

            const std::uint32_t owner = WordOfBody(GrabDiag::SlotBodyRaw(a, 11, false)) >> 16;
            std::uint32_t       hands = 0;
            for (int lf = 0; lf < 2; ++lf) {
                const std::uint32_t hw = WordOfBody(GrabDiag::SlotBodyRaw(a, 0, lf != 0));
                if (hw) hands |= 1u << ((hw >> 8) & 0x1Fu);
            }
            g_owner[slot].store(owner, std::memory_order_relaxed);
            g_hands[slot].store(hands, std::memory_order_relaxed);
            g_host[slot].store(home == 3, std::memory_order_relaxed);
            for (int k = 0; k < kL; ++k) {
                g_touch[slot][k].store(0, std::memory_order_relaxed);
                g_pen[slot][k].store(0, std::memory_order_relaxed);
                g_other[slot][k].store(0, std::memory_order_relaxed);
                g_otherBox[slot][k].store(0, std::memory_order_relaxed);
            }
            g_any.store(true, std::memory_order_relaxed);
            g_live[slot].store(true, std::memory_order_release);

            float qH[4];
            E::QuatFromRot(in.R, qH);
            float P[kL][3];
            for (int k = 0; k < kL; ++k)
                for (int j = 0; j < 3; ++j) r.c[k][j] = r.c0[k][j] = 0.5f * (LM::TablesV4::kCapA[k][j] + LM::TablesV4::kCapB[k][j]);

            r.fitOn   = FitOn();
            r.fit     = nullptr;
            r.fitFace = 0;
            std::string fitPath;
            if (r.fitOn) {
                r.fit = FitOf(a, r.fitFace, fitPath);
                if (r.fit && r.fit->ok)
                    for (int k = 0; k < kL; ++k)
                        for (int j = 0; j < 3; ++j) r.c[k][j] = r.c0[k][j] + r.fit->d[k][j];
            }
            Targets(r, in, P);
            std::string fail;
            int         q = -128;
            for (int k = 0; k < kL && fail.empty(); ++k) {

                R::WinOpt wo;
                float     toM[3];
                for (int j = 0; j < 3; ++j) toM[j] = LM::TablesV4::kMouthO[j] - r.c0[k][j];
                if (r.upU > 0.f && R::IsUpper(k)) wo.upU = r.upU * R::UpShareOf(k, r.c0[k][0], 0.5f * (std::fabs(r.c0[2][0]) + std::fabs(r.c0[3][0])), UpXCorner());
                if (r.ringK > 0.f && R::IsUpper(k)) wo.againstU = R::RingAgainstU(k, DropFull(k));
                if (BackU() > 0.f) wo.backU = R::BackStopOf(k, 0.f, BackU(), BackSideU());
                if (R::IsCorner(k)) {
                    wo.inU     = r.cornerIn;
                    wo.toMouth = toM;
                    if (r.cornerSkin) wo.skinN = LM::TablesV4T::kN0[LM::TablesV4::kDir[k][0] < 0.f ? 0 : 1];
                }
                if (!R::MakeWindowEx(k, LM::TablesV4::kDir[k], r.winU, r.upS, wo, r.win[k])) { fail = fmt::format("{}'s window has no direction", LM::Tables::kName[k] + 7); break; }
                float A[3], B[3];
                for (int j = 0; j < 3; ++j) { A[j] = LM::TablesV4::kCapA[k][j] - r.c0[k][j]; B[j] = LM::TablesV4::kCapB[k][j] - r.c0[k][j]; }
                const float ab[3] = { B[0] - A[0], B[1] - A[1], B[2] - A[2] };
                if (R::Len3(ab) < 0.02f)
                    for (int j = 0; j < 3; ++j) { A[j] = 0.01f * r.win[k].ax[0][j]; B[j] = -0.01f * r.win[k].ax[0][j]; }
                E::BodyDesc d;
                std::memcpy(d.posM, P[k], sizeof P[k]);
                std::memcpy(d.quat, qH, sizeof qH);
                d.customEnds = true;
                for (int j = 0; j < 3; ++j) { d.endA[j] = A[j] * in.s * kU2M; d.endB[j] = B[j] * in.s * kU2M; }
                const float rm       = LM::TablesV4::kCapR[k] * in.s * kU2M;
                d.radiusM            = rm;
                d.massKg             = 1.f;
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
                if (!hk) { fail = fmt::format("{}'s body could not be made", LM::Tables::kName[k] + 7); break; }
                if (!E::SetQualityByte(hk, kQualityDebris)) { fail = fmt::format("{}'s quality did not read back DEBRIS before its add", LM::Tables::kName[k] + 7); break; }
                const int keys = E::ContactKeysOf(hk);
                if (!E::SetContactReport(hk, 0, static_cast<std::uint8_t>(keys < 0 ? 0 : keys))) { fail = fmt::format("{}'s contact report could not be written", LM::Tables::kName[k] + 7); break; }
                if (!E::AddBodyToHkpWorld(r.priv, lb)) { fail = fmt::format("her PCW refused {}'s body", LM::Tables::kName[k] + 7); break; }
                r.lip[k] = lb;
                q        = E::QualityByte(hk);
                if (q != kQualityDebris) { fail = fmt::format("{}'s quality reads {} after its add (DEBRIS 2 asked)", LM::Tables::kName[k] + 7, q); break; }
                std::string lw;
                if (!AddListener(hk, &g_lis[slot][k], lw)) { fail = fmt::format("{}'s contact listener: {}", LM::Tables::kName[k] + 7, lw); break; }

                E::BodyDesc ad;
                std::memcpy(ad.posM, P[k], sizeof P[k]);
                std::memcpy(ad.quat, qH, sizeof qH);
                ad.customEnds = true;
                ad.endA[0] = -0.0005f;
                ad.endB[0] = 0.0005f;
                ad.radiusM        = 0.001f;
                ad.massKg         = 1.f;
                ad.inertiaIsoKgM2 = 0.01f;
                ad.gravityFactor  = 0.f;
                ad.friction       = 0.f;
                ad.restitution    = 0.f;
                ad.maxLinearVelocity  = 200.f;
                ad.maxAngularVelocity = 500.f;
                ad.keyframed      = true;
                ad.filterInfo     = R::Word(slot, kL + k);
                void* const ab2   = E::CreateCapsuleBodyDetached(ad);
                if (!ab2 || !E::HkOf(ab2)) { fail = fmt::format("{}'s anchor could not be made", LM::Tables::kName[k] + 7); break; }
                if (!E::AddBodyToHkpWorld(r.priv, ab2)) { fail = fmt::format("her PCW refused {}'s anchor", LM::Tables::kName[k] + 7); break; }
                r.anc[k] = ab2;

                E::SlideBoxDesc sb;
                for (int i = 0; i < 3; ++i) {
                    sb.pivotPiece[i] = sb.pivotParent[i] = 0.f;
                    for (int j = 0; j < 3; ++j) sb.axPiece[i][j] = sb.axParent[i][j] = r.win[k].ax[i][j];
                    sb.lo[i] = r.win[k].lo[i] * in.s * kU2M;
                    sb.hi[i] = r.win[k].hi[i] * in.s * kU2M;
                }
                std::string why;
                void* const jw = E::MakeSlideBoxEx(E::HkOf(ab2), hk, sb, R::GroupOf(slot, k), &why, &r.sd[k]);
                if (!jw || !E::AddJointToHkpWorld(r.priv, jw, lb, ab2)) { fail = fmt::format("{}'s window was refused ({})", LM::Tables::kName[k] + 7, why); break; }
            }

            for (int i = 0; i < R::kRods && fail.empty() && r.ringK > 0.f; ++i) {
                const int   ka = R::kRodA[i], kb = R::kRodB[i];
                const float zero[3]{};
                float       pb[3];
                TiePivotB(r, in, i, pb);
                E::TieInfo  ti;
                std::string why;
                void* const jw = E::MakeTie(E::HkOf(r.lip[ka]), E::HkOf(r.lip[kb]), zero, pb, R::RingTieStrength(i, r.ringK), R::GroupOf(slot, ka), &ti, &why);
                if (!jw || !ti.ballSocket) { fail = fmt::format("the ring tie {}-{} was refused ({})", LM::Tables::kName[ka] + 7, LM::Tables::kName[kb] + 7, why.empty() ? "no data" : why); break; }
                if (!E::AddJointToHkpWorld(r.priv, jw, r.lip[ka], r.lip[kb])) { fail = fmt::format("her PCW refused the ring tie {}-{}", LM::Tables::kName[ka] + 7, LM::Tables::kName[kb] + 7); break; }
                r.tieBs[r.nTies] = ti.ballSocket;
                std::memcpy(r.tiePB[r.nTies], pb, sizeof pb);
                ++r.nTies;
            }

            for (int i = 0; i < R::kRods && fail.empty() && !(r.ringK > 0.f); ++i) {
                const int   ka = R::kRodA[i], kb = R::kRodB[i];
                const float d[3] = { P[ka][0] - P[kb][0], P[ka][1] - P[kb][1], P[ka][2] - P[kb][2] };
                const float zero[3]{};
                std::string why;
                void*       ssd = nullptr;
                void* const jw  = E::MakeDistanceLinkEx(E::HkOf(r.lip[ka]), E::HkOf(r.lip[kb]), zero, zero, R::Len3(d), R::GroupOf(slot, ka), &why, R::kRodStrength, &ssd);
                if (!jw || !why.empty() || !ssd) { fail = fmt::format("the rod {}-{} was refused ({})", LM::Tables::kName[ka] + 7, LM::Tables::kName[kb] + 7, why.empty() ? "no data" : why); break; }
                if (!E::SetLinkLength(ssd, R::Len3(d))) { fail = fmt::format("the rod {}-{}'s LIVE length could not be written (its data failed the check)", LM::Tables::kName[ka] + 7, LM::Tables::kName[kb] + 7); break; }
                if (!E::AddJointToHkpWorld(r.priv, jw, r.lip[ka], r.lip[kb])) { fail = fmt::format("her PCW refused the rod {}-{}", LM::Tables::kName[ka] + 7, LM::Tables::kName[kb] + 7); break; }
                r.ss[r.nRods++] = ssd;
            }
            if (!fail.empty()) {
                BodiesOut(r, true);
                SlotOff(r);
                r.home  = 0;
                r.priv  = nullptr;
                a_why   = "NOT WHOLE - " + fail + " - every body taken out before any step";
                a_hard  = true;
                ++g_refusals;
                return false;
            }
            r.q = q;
            for (int k = 0; k < kL; ++k) {
                for (int j = 0; j < 3; ++j) r.VSold[k][j] = 0.f;
            }
            for (float& v : r.WSold) v = 0.f;
            std::memcpy(r.lastR, in.R, sizeof r.lastR);
            r.lastS      = in.s;
            r.lastOk     = true;
            r.needReseat = false;
            std::memcpy(r.rideDrv, in.ride, sizeof r.rideDrv);
            r.statT0     = std::chrono::steady_clock::now();
            r.saidWhy.clear();
            ++g_builds;
            const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            logger::info("HLIPS BUILD {:08X} '{}': 12 lip bodies = his Mouth_v3 capsules (r {:.2f}-{:.2f} u x her head scale {:.3f}), 1 kg, inertia x100, friction 0, quality {} "
                         "(DEBRIS 2 asked, read back), each with its contact listener (the cap {:.2f} kg m/s per point per step = code {}) | 12 anchors on her head + her jaw | 12 "
                         "windows: lower {:.2f} u along his direction, upper {:.2f}, against 0.05, forward 0.15 / back 0.35, sideways 0.3 (corners 0.6) - THE STOP | {} rods, "
                         "malleable {:.1f}, length LIVE | the spring {:.1f} Hz zeta 1 with her head's whole motion | home {} | her group {:04X}, her hand parts 0x{:X} | built in "
                         "{:.0f} us",
                         r.id, r.name, LM::TablesV4::kCapR[6], LM::TablesV4::kCapR[0], in.s, q, CapNs(), static_cast<int>(R::CapCode(g_tab, CapNs())), r.winU, r.winU * r.upS,
                         r.nRods, R::kRodStrength, Hz(), HomeText(r), owner, hands, us);

            logger::info("HLIPS B99 {:08X} '{}': upper up stops U1 {:.2f} U2 {:.2f} U3 {:.2f} U4 {:.2f} U5 {:.2f} U6 {:.2f} u (lipHavokUpU {:.2f}; 0 = B98 {:.2f}) | their room down "
                         "U1 {:.2f} U2 {:.2f} U3 {:.2f} (the ring) | back stops (live, lipHavokBackU {:.2f}, the outer lips to lipHavokBackSideU {:.2f} over {:.2f} u up / down; B98 "
                         "0.35) | corners: inward {:.2f} u from her cheek, outward 0.60{} (lipHavokCornerInU {:.2f}) | THE RING: {} | the next phase (lipHavokInnerOnly) {}",
                         r.id, r.name, r.win[0].hi[0], r.win[1].hi[0], r.win[2].hi[0], r.win[3].hi[0], r.win[4].hi[0], r.win[5].hi[0], r.upU, r.winU * r.upS, -r.win[0].lo[0],
                         -r.win[1].lo[0], -r.win[2].lo[0], BackU(), BackSideU(), R::kBackGrowU, r.cornerIn > 0.f ? r.cornerIn : R::kWinCornerSideU,
                         r.cornerSkin ? ", along her skin (her skin's normal = the back stop's axis)" : " (B98's flat axes)", r.cornerIn,
                         r.nTies ? fmt::format("{} ties (lipHavokRing {:.2f}; U1-U2 {:.3f} U2-U3 {:.3f} U3-U4 {:.3f} D1-D2 {:.3f} D2-D3 {:.3f} D3-D4 {:.3f} U1-D1 {:.3f}), no rods",
                                               r.nTies, r.ringK, R::RingTieStrength(0, r.ringK), R::RingTieStrength(1, r.ringK), R::RingTieStrength(2, r.ringK),
                                               R::RingTieStrength(5, r.ringK), R::RingTieStrength(6, r.ringK), R::RingTieStrength(7, r.ringK), R::RingTieStrength(10, r.ringK))
                                 : std::string("OFF (lipHavokRing 0: B98's rods)"),
                         in.inner ? "ON (her lip skin = her bodies; the opening = where her lower lip is; the kiss opens her mouth with her lips)" : "OFF (B98)");

            logger::info("HLIPS B100 {:08X} '{}': the upper lips' up stops above (lipHavokUpU {:.2f}; B99 0.50) | HIS OBJECT'S PUSH: a lip his held object or his accepted drawn "
                         "weapon really pushes keeps x{:.2f} of its whole window (lipHavokHeldShare; 1 = B99) - written live, back when nothing of his pushes it; his fingers, "
                         "hands, wand and head (the kiss): the whole window",
                         r.id, r.name, r.upU, HeldShare());
            if (r.fitOn) {
                if (r.fit && r.fit->ok) {
                    const FT::HeadFit& f = *r.fit;
                    std::string        ms;
                    for (int k = 0; k < kL; ++k) ms += fmt::format("{}{} ({:+.2f} {:+.2f} {:+.2f})", k ? " " : "", LM::Tables::kName[k] + 7, f.d[k][0], f.d[k][1], f.d[k][2]);
                    logger::info("HLIPS FIT {:08X} '{}': her 12 lip bodies + anchors stand on HER OWN FACE (lipFitHer 1) - her head file '{}' shape '{}' ({} points = table {}, {} lip points, every "
                                 "UV bit for bit) against the face his Mouth_v3 was sculpted on (Sofia): {} | per lip, x her side / y forward / z up, u at her size 1: {} | mean ({:+.2f} {:+.2f} "
                                 "{:+.2f}), the longest {:.2f} at {} | her lip bones' rest, her windows, stops and shares unchanged (0 = B112r2: the sculpt's place) | the file read + measured in "
                                 "{:.0f} us, once per file", r.id, r.name, fitPath, f.shape, f.n, f.topo, f.rows, f.same ? "THE SAME FACE - nothing moved" : "each lip moved by its own number", ms,
                                 f.mean[0], f.mean[1], f.mean[2], f.most, LM::Tables::kName[f.mostLip] + 7, f.us);
                } else
                    logger::info("HLIPS FIT {:08X} '{}': NOT MEASURED - {}{} -> her 12 lip bodies stand at the sculpt's place, as B112r2 (lipFitHer 1)", r.id, r.name,
                                 r.fit ? r.fit->why : std::string("the adult gate (her or you) did not answer yes"), fitPath.empty() ? std::string() : fmt::format(" ('{}')", fitPath));
            }
            return true;
        }

        constexpr const char* kSceneWhy = "she is in an OStim / SexLab scene: her scene has her lips (scenePerActor 1)";

        bool StillValid(Rig& r, RE::Actor*& a, bool a_rigHost, const OS::LipHavokIn& a_in, bool a_inOk, const char*& a_why) {
            a = RE::TESForm::LookupByID<RE::Actor>(r.id);
            if (!a || a->IsDisabled()) { a_why = "she is gone"; return false; }
            if (a->Get3D(false) != r.root3D) { a_why = "her 3D changed"; return false; }
            if (!a_inOk) { a_why = "her lips are not driven by PPB now (out of the lips' 400 u, FOREIGN, not checked)"; return false; }
            void* w = nullptr;
            float o[3]{};
            bool  st = false;
            const int home = HomeNow(r.id, a_rigHost, &w, o, &st);
            if (home != r.home || w != r.priv) {

                if (KeepTenants() && home != 0 && w == r.priv && r.slot >= 0) {
                    logger::info("HLIPS KEPT {:08X} '{}': her home is now {} (was {}) in the SAME world 0x{:X} - her breast {} it: her lips STAY standing (pcwKeepTenants 1; every "
                                 "pair of her lips asked again)", r.id, r.name, home == 2 ? "her breast's PCW" : "her RIGS' PCW", r.home == 2 ? "her breast's PCW" : "her RIGS' PCW",
                                 reinterpret_cast<std::uintptr_t>(w), home == 2 ? "came back into" : "left");
                    r.home = home;
                    g_host[r.slot].store(home == 3, std::memory_order_relaxed);
                    if (r.priv && !PW::Faulted(r.priv)) {
                        for (int k = 0; k < kL; ++k)
                            if (r.lip[k]) E::RefilterInHkpWorld(r.priv, r.lip[k]);
                        if (r.shaft) E::RefilterInHkpWorld(r.priv, r.shaft);
                        for (void* f : r.fng)
                            if (f) E::RefilterInHkpWorld(r.priv, f);
                    }
                } else { a_why = "her PCW home changed: built again in her new home"; return false; }
            }
            if (SceneGate::ExtraActorStandsDown(a)) { a_why = kSceneWhy; return false; }
            if (std::fabs(a_in.s - r.sBuild) > 0.01f * r.sBuild) { a_why = "her head's scale changed: built again at her size"; return false; }
            if (WinU() != r.winU || UpS() != r.upS) { a_why = "lipHavokWinU / lipHavokUpS changed: built again"; return false; }
            if (UpU() != r.upU || CornerInU() != r.cornerIn || CornerSkin() != r.cornerSkin || RingK() != r.ringK) {
                a_why = "lipHavokUpU / lipHavokCornerInU / lipHavokCornerSkin / lipHavokRing changed: built again";
                return false;
            }

            if (FitOn() != r.fitOn) { a_why = "lipFitHer changed: built again"; return false; }
            if (r.fitOn && r.fitFace && FaceNpcOf(a) != r.fitFace) { a_why = "her face NPC changed (another head file): built again on her new face"; return false; }
            return true;
        }

        void HeldWindowLive(Rig& r, int k, bool a_obj, float a_hs, float a_bu, float a_bs, const float a_off[3]) {
            if (!r.heldWin[k]) r.backPre[k] = r.backLim[k];
            const bool b99Live = a_bu > 0.f || r.backPre[k] > 0.f;
            R::Stops   base, prev, want, now;
            R::StopsOf(r.win[k], base);
            if (b99Live) base.lo[1] = R::BackStopOf(k, a_off[2], a_bu, a_bs);
            if (r.heldWin[k]) prev = r.stopsNow[k];
            else {
                R::StopsOf(r.win[k], prev);
                if (r.backLim[k] > 0.f) prev.lo[1] = r.backLim[k];
            }
            R::HeldWant(base, a_obj, a_hs, want);
            R::StopsLive(r.win[k], want, prev, a_off, now);
            for (int i = 0; i < 3; ++i) {
                if (now.lo[i] == prev.lo[i] && now.hi[i] == prev.hi[i]) continue;
                if (E::SetSlideLimit(r.sd[k], i, -now.lo[i] * r.sBuild * kU2M, now.hi[i] * r.sBuild * kU2M))
                    ++r.heldWrites;
                else {
                    ++r.heldFails;
                    now.lo[i] = prev.lo[i];
                    now.hi[i] = prev.hi[i];
                }
            }
            if (a_obj) {
                if (!r.heldWin[k]) ++r.heldOn;
                ++r.heldFrames;
                r.heldDeepest = (std::max)(r.heldDeepest, R::Along(r.win[k], 0, a_off));
            }
            r.stopsNow[k] = now;
            bool back = !a_obj;
            for (int i = 0; i < 3 && back; ++i) back = now.lo[i] == base.lo[i] && now.hi[i] == base.hi[i];
            if (back) r.backLim[k] = b99Live ? now.lo[1] : r.backPre[k];
            r.heldWin[k] = !back;
        }

        struct ShaftNow {
            bool  ok{ false };
            int   n{ 0 }, pieces{ 0 };
            float R0[9]{}, P0[3]{};
            float a[E::kMaxListChildren][3]{}, b[E::kMaxListChildren][3]{}, r[E::kMaxListChildren]{};
        };
        ShaftNow     g_shaft;
        E::ShapeRead g_shaftSr;
        const char*  g_shaftWhy = nullptr;
        std::uint64_t g_shaftReadFrame = 0;
        const char*  g_shaftWhySaid = nullptr;
        void ReadShaft() {
            g_shaft.ok = false;
            g_shaft.n  = 0;

            if (auto* const you = RE::PlayerCharacter::GetSingleton(); !you || PpbApi::IsExcludedActor(you)) {
                g_shaft.pieces = 0;
                g_shaftWhy     = "you do not read as an adult (the age guard)";
                return;
            }
            void*     pc[8]{};
            const int np   = PpbShlong::PlayerShaftBodies(pc, 8);
            g_shaft.pieces = np;
            g_shaftWhy     = np > 0 ? nullptr : "no Havok shaft of yours stands (clothed, hsModel 0, a scene, not built yet)";
            for (int i = 0; i < np; ++i) {
                void* const hk = pc[i] ? E::HkOf(pc[i]) : nullptr;
                if (!hk || !E::IsLikelyPointer(hk)) { g_shaftWhy = "a body of your shaft is not readable"; return; }
                if (WordOfBody(hk) & 0x4000u) { g_shaftWhy = "your shaft's collision is off (bit 14)"; return; }
                float Rm[9], P[3];
                if (!E::BodyTransform(hk, Rm, P)) { g_shaftWhy = "your shaft's pose did not read (not a number)"; return; }
                if (!E::ReadShapeLocal(hk, g_shaftSr) || g_shaftSr.kind != 2) { g_shaftWhy = "your shaft's shape did not read as capsules"; return; }
                if (i == 0) {
                    std::memcpy(g_shaft.R0, Rm, sizeof Rm);
                    std::memcpy(g_shaft.P0, P, sizeof P);
                }
                for (int c = 0; c < g_shaftSr.n; ++c) {
                    if (g_shaft.n >= E::kMaxListChildren) { g_shaftWhy = "your shaft has more capsules than one body carries"; return; }
                    float wa[3], wb[3], da[3], db[3];
                    E::MulVec(Rm, g_shaftSr.a[c], wa);
                    E::MulVec(Rm, g_shaftSr.b[c], wb);
                    for (int j = 0; j < 3; ++j) {
                        da[j] = wa[j] + P[j] - g_shaft.P0[j];
                        db[j] = wb[j] + P[j] - g_shaft.P0[j];
                    }
                    E::MulVecT(g_shaft.R0, da, g_shaft.a[g_shaft.n]);
                    E::MulVecT(g_shaft.R0, db, g_shaft.b[g_shaft.n]);
                    g_shaft.r[g_shaft.n] = g_shaftSr.r[c];
                    ++g_shaft.n;
                }
            }
            bool fin = g_shaft.n > 0;
            for (int j = 0; j < 9 && fin; ++j) fin = std::isfinite(g_shaft.R0[j]);
            for (int j = 0; j < 3 && fin; ++j) fin = std::isfinite(g_shaft.P0[j]);
            for (int c = 0; c < g_shaft.n && fin; ++c)
                for (int j = 0; j < 3 && fin; ++j) fin = std::isfinite(g_shaft.a[c][j]) && std::isfinite(g_shaft.b[c][j]) && g_shaft.r[c] > 0.f && std::isfinite(g_shaft.r[c]);
            g_shaft.ok = fin;
            if (!fin) g_shaftWhy = "your shaft's capsules are not numbers";
        }

        void ShaftLive(Rig& r, bool a_live) {
            if (r.slot < 0 || g_shaftLive[r.slot].load(std::memory_order_relaxed) == a_live) return;
            g_shaftLive[r.slot].store(a_live, std::memory_order_relaxed);
            if (!r.priv || PW::Faulted(r.priv)) return;
            if (r.shaft) E::RefilterInHkpWorld(r.priv, r.shaft);
            for (int k = 0; k < kL; ++k)
                if (r.lip[k]) E::RefilterInHkpWorld(r.priv, r.lip[k]);
        }
        void ShaftOut(Rig& r, const char* a_why) {
            ShaftLive(r, false);
            if (!r.shaft) return;
            if (r.priv && !PW::Faulted(r.priv)) E::RemoveBodyFromHkpWorld(r.shaft, r.priv);
            r.shaft  = nullptr;
            r.shaftN = 0;
            logger::info("HLIPS SHAFT OFF {:08X} '{}': {} - the copy of your shaft is out of her PCW", r.id, r.name, a_why);
        }

        bool ShaftMake(Rig& r, const float a_P[3], const float a_q[4], std::string& a_why) {
            const int n = g_shaft.n;
            E::BodyDesc d;
            std::memcpy(d.posM, a_P, sizeof d.posM);
            std::memcpy(d.quat, a_q, sizeof d.quat);
            d.customEnds = true;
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
            std::memcpy(r.shA, g_shaft.a, sizeof r.shA);
            std::memcpy(r.shB, g_shaft.b, sizeof r.shB);
            std::memcpy(r.shR, g_shaft.r, sizeof r.shR);
            return true;
        }

        void ShaftDrive(Rig& r, float a_inv, bool a_reseat) {
            if (!ShaftOn()) {
                if (r.shaft) ShaftOut(r, "lipHavokShaft 0 (her PCW's stand-in of your shaft meets her lips instead)");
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
            if (r.shaft && g_shaft.n != r.shaftN) ShaftOut(r, fmt::format("your shaft's capsules went {} -> {}: made again", r.shaftN, g_shaft.n).c_str());
            if (!r.shaft) {
                if (r.shaftFailed) return;
                std::string why;
                if (!ShaftMake(r, P, q, why)) {
                    r.shaftFailed = true;
                    logger::info("HLIPS SHAFT REFUSED {:08X} '{}': {} - her lips meet her PCW's stand-in of your shaft instead until her lips are built again or lipHavokShaft goes 0 and back", r.id,
                                 r.name, why);
                    return;
                }
                float rmin = g_shaft.r[0], rmax = g_shaft.r[0];
                for (int c = 1; c < g_shaft.n; ++c) { rmin = (std::min)(rmin, g_shaft.r[c]); rmax = (std::max)(rmax, g_shaft.r[c]); }
                logger::info("HLIPS SHAFT ON {:08X} '{}': a copy of YOUR Havok shaft stands in {} - {} capsule(s) of {}, r {:.2f}-{:.2f} u, keyframed on your shaft every frame | "
                             "ONLY her 12 lips meet it, with their WHOLE window (never halved: not an object) - lipHavokShaft 1 (0 = her PCW's stand-in of your shaft meets them instead)",
                             r.id, r.name, HomeText(r), g_shaft.n, g_shaft.pieces == 1 ? "your ONE body (hard)" : "your links", rmin / kU2M, rmax / kU2M);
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
                place             = !(R::Len3(dv) <= R::kShaftJumpU * kU2M);
            }
            if (place) {
                E::SetPose(hk, P, q);
                ++r.shaftPlaces;
            }
            E::KeyframeTo(hk, P, q, a_inv);
            ++r.shaftFrames;
            ShaftLive(r, true);
        }

        struct HandNow {
            bool  ok{ false };
            float knuckle[3]{};
            float P[2][3]{}, T[2][9]{}, q[2][4]{};
            float a[2][R::kCopyCapsMax][3]{}, b[2][R::kCopyCapsMax][3]{}, r[2][R::kCopyCapsMax]{};
            float wa[2][R::kCopyCapsMax][3]{}, wb[2][R::kCopyCapsMax][3]{}, wr[2][R::kCopyCapsMax]{};
        };
        HandNow       g_hand[2];
        std::uint64_t g_handFrame = 0;
        void ReadHands() {
            if (g_handFrame == g_frame) return;
            g_handFrame = g_frame;
            for (int h = 0; h < 2; ++h) {
                HandNow&              o = g_hand[h];
                HandBox::FingerChains c;
                o.ok = false;
                if (!HandBox::FingerChainsU(h, c)) continue;
                bool fin = true;
                for (int j = 0; j < 3; ++j) o.knuckle[j] = c.p[0][0][j];
                for (int s = 0; s < 2; ++s) {
                    const int n = R::CopyCaps(s << 1);
                    std::memcpy(o.T[s], c.R[s], sizeof o.T[s]);
                    E::QuatFromRot(o.T[s], o.q[s]);
                    for (int j = 0; j < 3; ++j) o.P[s][j] = c.p[s][2][j] * kU2M;
                    for (int i = 0; i < n; i += R::kBonesPerFinger) {
                        const int   f    = s + i / R::kBonesPerFinger;
                        const float z[3] = { c.R[f][2], c.R[f][5], c.R[f][8] };
                        R::FingerCapsules(c.p[f], z, R::kFingerSize[f], c.scale, c.female, o.wa[s] + i, o.wb[s] + i, o.wr[s] + i);
                    }
                    for (int i = 0; i < n; ++i) {
                        float da[3], db[3];
                        for (int j = 0; j < 3; ++j) {
                            da[j] = o.wa[s][i][j] * kU2M - o.P[s][j];
                            db[j] = o.wb[s][i][j] * kU2M - o.P[s][j];
                        }
                        E::MulVecT(o.T[s], da, o.a[s][i]);
                        E::MulVecT(o.T[s], db, o.b[s][i]);
                        o.r[s][i] = o.wr[s][i] * kU2M;
                        fin       = fin && std::isfinite(o.r[s][i]) && o.r[s][i] > 0.f;
                        for (int j = 0; j < 3; ++j) fin = fin && std::isfinite(o.a[s][i][j]) && std::isfinite(o.b[s][i][j]);
                    }
                    for (float v : o.q[s]) fin = fin && std::isfinite(v);
                    for (float v : o.P[s]) fin = fin && std::isfinite(v);
                }
                o.ok = fin;
            }
        }
        bool FingerStands(const Rig& r) {
            for (void* f : r.fng)
                if (f) return true;
            return false;
        }

        void FingerLips(Rig& r, int c, std::uint32_t a_m) {
            if (r.slot < 0 || g_fingerMask[r.slot][c].load(std::memory_order_relaxed) == a_m) return;
            g_fingerMask[r.slot][c].store(a_m, std::memory_order_relaxed);
            if (r.fng[c] && r.priv && !PW::Faulted(r.priv)) E::RefilterInHkpWorld(r.priv, r.fng[c]);
        }

        void FingerState(Rig& r, std::uint32_t a_s) {
            if (r.slot < 0 || g_finger[r.slot].load(std::memory_order_relaxed) == a_s) return;
            g_finger[r.slot].store(a_s, std::memory_order_relaxed);
            if (!r.priv || PW::Faulted(r.priv)) return;
            for (int k = 0; k < kL; ++k)
                if (r.lip[k]) E::RefilterInHkpWorld(r.priv, r.lip[k]);
        }
        void FingerOut(Rig& r, const char* a_why) {
            bool had = false;
            for (int c = 0; c < R::kFingerCopies; ++c) {
                if (r.slot >= 0) g_fingerMask[r.slot][c].store(0, std::memory_order_relaxed);
                if (r.fng[c] && r.priv && !PW::Faulted(r.priv)) E::RemoveBodyFromHkpWorld(r.fng[c], r.priv);
                had        = had || r.fng[c];
                r.fng[c]   = nullptr;
                r.fgHad[c] = false;
            }
            FingerState(r, 0);
            if (had) logger::info("HLIPS FINGER OFF {:08X} '{}': {} - the round copies of your fingers are out of her PCW", r.id, r.name, a_why);
        }
        bool FingerMake(Rig& r, int c, std::string& a_why) {
            const HandNow& g = g_hand[R::CopyHand(c)];
            const int      s = R::CopySet(c), n = R::CopyCaps(c);
            E::BodyDesc    d;
            for (int j = 0; j < 3; ++j) d.posM[j] = g.P[s][j] - r.org[j];
            std::memcpy(d.quat, g.q[s], sizeof d.quat);
            d.customEnds = true;
            std::memcpy(d.endA, g.a[s][0], sizeof d.endA);
            std::memcpy(d.endB, g.b[s][0], sizeof d.endB);
            d.radiusM            = g.r[s][0];
            d.nExtra             = n - 1;
            d.extraA             = g.a[s] + 1;
            d.extraB             = g.b[s] + 1;
            d.extraR             = g.r[s] + 1;
            d.massKg             = 1.f;
            d.inertiaIsoKgM2     = 0.01f;
            d.comAtOrigin        = true;
            d.gravityFactor      = 0.f;
            d.friction           = 0.f;
            d.restitution        = 0.f;
            d.maxLinearVelocity  = 200.f;
            d.maxAngularVelocity = 500.f;
            d.keyframed          = true;
            d.filterInfo         = R::Word(r.slot, R::kFingerBody0 + c);
            void* const b  = E::CreateCapsuleBodyDetached(d);
            const auto  lr = E::TakeListShapeReport();
            if (!b || !E::HkOf(b)) { a_why = "its body could not be made"; return false; }
            if (!E::AddBodyToHkpWorld(r.priv, b)) { a_why = "her PCW refused its body"; return false; }
            if (!E::RewriteCapsules(E::HkOf(b), n, g.a[s], g.b[s], g.r[s])) {
                E::RemoveBodyFromHkpWorld(b, r.priv);
                a_why = fmt::format("its {} capsules did not read back as our list ({} fell back{}{})", n, lr.fellBack, lr.lastFailure.empty() ? "" : ": ", lr.lastFailure);
                return false;
            }
            r.fng[c]   = b;
            r.fgHad[c] = false;
            std::memcpy(r.fgA[c], g.a[s], sizeof r.fgA[c]);
            std::memcpy(r.fgB[c], g.b[s], sizeof r.fgB[c]);
            std::memcpy(r.fgR[c], g.r[s], sizeof r.fgR[c]);
            return true;
        }

        void FingerFrame(Rig& r, RE::Actor* a, const OS::LipHavokIn& a_in, const float a_off[kL][3], bool a_touch, float a_dt, float a_inv, bool a_reseat, bool a_stepping) {
            if (r.slot < 0) return;
            if (!FingerRoundOn()) {
                if (FingerStands(r) || g_finger[r.slot].load(std::memory_order_relaxed) != 0u) FingerOut(r, "lipFingerRound 0 (your finger boxes meet her lips again: B113)");
                r.fgFailed = false;
                return;
            }
            auto* const you = RE::PlayerCharacter::GetSingleton();
            if (!a || !you || PpbApi::IsExcludedActor(a) || PpbApi::IsExcludedActor(you)) {
                if (FingerStands(r)) FingerOut(r, "the adult gate (her or you) did not answer yes: no finger of yours at her lips");
                FingerState(r, 2);
                return;
            }
            if (g_finger[r.slot].load(std::memory_order_relaxed) == 2u) FingerState(r, 0);
            if (r.fgFailed) return;
            if (!a_stepping) {
                for (int c = 0; c < R::kFingerCopies; ++c) {
                    if (r.fng[c] && r.fgHad[c]) E::ZeroVelocity(E::HkOf(r.fng[c]));
                    r.fgHad[c] = false;
                }
                return;
            }
            ReadHands();
            const auto toHead = [&](const float a_w[3], float a_o[3]) {
                const float v[3] = { a_w[0] - a_in.t[0], a_w[1] - a_in.t[1], a_w[2] - a_in.t[2] };
                E::MulVecT(a_in.R, v, a_o);
                for (int j = 0; j < 3; ++j) a_o[j] /= a_in.s;
            };
            bool use[2];
            for (int h = 0; h < 2; ++h) {
                float p[3]{};
                if (g_hand[h].ok) toHead(g_hand[h].knuckle, p);
                for (int j = 0; j < 3; ++j) p[j] -= LM::TablesV4::kMouthO[j];
                use[h] = g_hand[h].ok && R::Len3(p) < R::kFingerNearU;
            }
            bool jumped[R::kFingerCopies]{};
            for (int c = 0; c < R::kFingerCopies; ++c) {
                const int h = R::CopyHand(c), s = R::CopySet(c), n = R::CopyCaps(c);
                if (!use[h]) {
                    FingerLips(r, c, 0);
                    if (r.fng[c] && r.fgHad[c]) E::ZeroVelocity(E::HkOf(r.fng[c]));
                    r.fgHad[c] = false;
                    continue;
                }
                const HandNow& g = g_hand[h];
                if (!r.fng[c]) {
                    std::string why;
                    if (!FingerMake(r, c, why)) {
                        FingerOut(r, "one of them could not be made");
                        r.fgFailed = true;
                        ++r.fgFails;
                        logger::info("HLIPS FINGER REFUSED {:08X} '{}': your {} {}: {} - her lips meet your finger boxes (B113) until her lips are built again or lipFingerRound goes 0 and back", r.id,
                                     r.name, h ? "left" : "right", s ? "middle + ring + pinky" : "index finger", why);
                        return;
                    }
                    logger::info("HLIPS FINGER COPY {:08X} '{}': your {} {} stands round in her PCW - {} capsules on its own bones, half thickness {:.2f} (tip) / {:.2f} (base) u, keyframed one step ahead "
                                 "| ONLY her 12 lips ever meet it",
                                 r.id, r.name, h ? "left" : "right", s ? "middle + ring + pinky" : "index finger", n, g.wr[s][0], g.wr[s][2]);
                }
                void* const hk = E::HkOf(r.fng[c]);
                bool        moved = false;
                for (int i = 0; i < n && !moved; ++i) {
                    moved = std::fabs(g.r[s][i] - r.fgR[c][i]) > R::kFingerSameU * kU2M;
                    for (int j = 0; j < 3 && !moved; ++j)
                        moved = std::fabs(g.a[s][i][j] - r.fgA[c][i][j]) > R::kFingerSameU * kU2M || std::fabs(g.b[s][i][j] - r.fgB[c][i][j]) > R::kFingerSameU * kU2M;
                }
                if (moved) {
                    if (E::RewriteCapsules(hk, n, g.a[s], g.b[s], g.r[s])) {
                        std::memcpy(r.fgA[c], g.a[s], sizeof r.fgA[c]);
                        std::memcpy(r.fgB[c], g.b[s], sizeof r.fgB[c]);
                        std::memcpy(r.fgR[c], g.r[s], sizeof r.fgR[c]);
                        ++r.fgRewrites;
                    } else
                        ++r.fgFails;
                }
                float P[3], Rc[9], Pc[3];
                for (int j = 0; j < 3; ++j) P[j] = g.P[s][j] - r.org[j];
                bool place = a_reseat || !r.fgHad[c] || !E::BodyTransform(hk, Rc, Pc);
                if (!place) {
                    const float dv[3] = { P[0] - Pc[0], P[1] - Pc[1], P[2] - Pc[2] };
                    place = jumped[c] = !(R::Len3(dv) <= R::kShaftJumpU * kU2M);
                }
                if (place) {
                    E::SetPose(hk, P, g.q[s]);
                    E::KeyframeTo(hk, P, g.q[s], a_inv);
                    ++r.fgPlaces;
                } else {
                    float P0[3], Pt[3], qt[4];
                    for (int j = 0; j < 3; ++j) P0[j] = r.fgP[c][j] - r.org[j];
                    R::StepAhead(P, g.q[s], P0, r.fgQ[c], r.fgDt > 1e-4f ? a_dt / r.fgDt : 1.f, Pt, qt);
                    E::KeyframeTo(hk, Pt, qt, a_inv);
                }
                std::memcpy(r.fgP[c], g.P[s], sizeof r.fgP[c]);
                std::memcpy(r.fgQ[c], g.q[s], sizeof r.fgQ[c]);
                r.fgHad[c] = true;
                ++r.fgFrames;
            }
            r.fgDt = a_dt;

            const bool    isRound = g_finger[r.slot].load(std::memory_order_relaxed) == 1u;
            std::uint32_t m[R::kFingerCopies]{};
            bool          clear = true, have = false;
            float         la[kL][3], lb[kL][3];
            for (int c = 0; c < R::kFingerCopies; ++c) {
                if (!use[R::CopyHand(c)]) continue;
                const HandNow& g = g_hand[R::CopyHand(c)];
                const int      s = R::CopySet(c), n = R::CopyCaps(c);
                m[c] = (isRound && !jumped[c]) ? g_fingerMask[r.slot][c].load(std::memory_order_relaxed) : 0u;
                if (m[c] == R::kAllLips) continue;
                if (!have) {
                    have = true;
                    for (int k = 0; k < kL; ++k)
                        for (int j = 0; j < 3; ++j) {
                            const float at = r.c[k][j] - r.c0[k][j] + a_in.ride[k][j] + a_off[k][j];
                            la[k][j]       = LM::TablesV4::kCapA[k][j] + at;
                            lb[k][j]       = LM::TablesV4::kCapB[k][j] + at;
                        }
                }
                float ha[R::kCopyCapsMax][3], hb[R::kCopyCapsMax][3], hr[R::kCopyCapsMax];
                for (int i = 0; i < n; ++i) {
                    toHead(g.wa[s][i], ha[i]);
                    toHead(g.wb[s][i], hb[i]);
                    hr[i] = g.wr[s][i] / a_in.s;
                }
                m[c]  = R::OutsideMask(m[c], ha, hb, hr, n, la, lb, LM::TablesV4::kCapR);
                clear = clear && m[c] == R::kAllLips;
            }
            if (!isRound) {
                if (!clear || a_touch) return;
                FingerState(r, 1);
                logger::info("HLIPS FINGER ON {:08X} '{}': her lips meet ROUND copies of your fingers now, as thick and as long as you see them, never your square finger boxes (lipFingerRound 1; 0 = B113) "
                             "| your palm, held things, shaft and head: as before", r.id, r.name);
            }
            for (int c = 0; c < R::kFingerCopies; ++c) {
                if (!use[R::CopyHand(c)]) continue;
                FingerLips(r, c, m[c]);
                if (m[c] != R::kAllLips) ++r.fgInside;
            }
        }

        std::string FingerText(const Rig& r) {
            const std::uint32_t s = r.slot >= 0 ? g_finger[r.slot].load(std::memory_order_relaxed) : 0u;
            if (s == 2u) return "NONE (the adult gate, her or you)";
            if (s == 0u) return FingerRoundOn() ? (r.fgFailed ? "the square boxes (a round copy could not be made)" : "the square boxes until it is off her lips") : "the square boxes (lipFingerRound 0: B113)";
            return fmt::format("ROUND ({} copy-frame(s), placed {}, bent {}, refused {}, came on inside a lip {})", r.fgFrames, r.fgPlaces, r.fgRewrites, r.fgFails, r.fgInside);
        }

        void FrameRig(Rig& r, RE::Actor* a, float a_dt, const OS::LipHavokIn& in) {
            const auto t0 = std::chrono::steady_clock::now();
            ++r.frames;

            void* w = nullptr;
            float o[3]{};
            bool  stepping = false;
            (void)HomeNow(r.id, true, &w, o, &stepping);
            {
                const auto& tv = PpbBreast::Tuning::Get();
                if (stepping && (::PhysSteps::FrameMode() == 2 ? ::PhysSteps::Private(a_dt) : R::StepsOf(a_dt, tv.sbPrivStepHz, tv.sbPrivMaxSteps)) >= 2) ++r.steps2;
            }
            if (std::memcmp(o, r.org, sizeof r.org) != 0) {
                std::memcpy(r.org, o, sizeof r.org);
                r.needReseat = true;
            }

            std::uint32_t tb[kL], pb[kL], ow[kL];
            bool          overlap = false;
            for (int k = 0; k < kL; ++k) {
                tb[k] = g_touch[r.slot][k].exchange(0, std::memory_order_relaxed);
                pb[k] = g_pen[r.slot][k].exchange(0, std::memory_order_relaxed);
                ow[k] = g_other[r.slot][k].load(std::memory_order_relaxed);
                overlap = overlap || (tb[k] & (R::kTouchOverlap | R::kTouchImpulse));
            }
            for (int k = 0; k < kL; ++k)
                if ((tb[k] & (R::kTouchOverlap | R::kTouchImpulse)) && R::IsLipWord(ow[k]) && R::BodyOfWord(ow[k]) == R::kShaftBody) ++r.shaftTouch;

            const bool longFrame = !(a_dt > 1e-4f) || a_dt > 0.1f;
            float      off[kL][3]{};
            bool       reseat = r.needReseat || !r.lastOk || longFrame;
            if (!reseat) {
                for (int k = 0; k < kL; ++k) {
                    float Rb[9], Pb[3], Ra[9], Pa[3];
                    if (!E::BodyTransform(E::HkOf(r.lip[k]), Rb, Pb) || !E::BodyTransform(E::HkOf(r.anc[k]), Ra, Pa)) { reseat = true; break; }
                    const float dW[3] = { Pb[0] - Pa[0], Pb[1] - Pa[1], Pb[2] - Pa[2] };
                    E::MulVecT(r.lastR, dW, off[k]);
                    for (float& v : off[k]) v /= kU2M * r.lastS;
                }
                if (!reseat && R::NeedReseat(off)) {
                    reseat = true;
                    logger::info("HLIPS RESEAT {:08X} '{}': a lip stood farther than {:.1f} u from its anchor or not a number (the breast's blow-up rule) - every lip put back on its anchor",
                                 r.id, r.name, R::kReseatU);
                }
            }
            if (reseat) {
                for (auto& v : off) v[0] = v[1] = v[2] = 0.f;
                overlap = false;
                ++(stepping ? r.reseats : r.asleep);
            }

            const bool snap = R::RestSnap(off, overlap);
            if (snap)
                for (auto& v : off) v[0] = v[1] = v[2] = 0.f;
            {
                bool t = false;
                for (int k = 0; k < kL; ++k) t = t || (tb[k] & (R::kTouchOverlap | R::kTouchImpulse)) != 0;
                if (t) r.touchS += a_dt;
                for (int k = 0; k < kL; ++k) {
                    if (reseat) { r.bt[k] = R::BounceTrack{}; continue; }
                    const float p[3] = { off[k][0] + r.rideDrv[k][0], off[k][1] + r.rideDrv[k][1], off[k][2] + r.rideDrv[k][2] };
                    R::BounceStep(r.bt[k], p, t, r.bounces, r.jumps);
                }
            }

            {
                const float bu = BackU(), bs = BackSideU();

                const float         hs   = HeldShare();
                const std::uint32_t hpw  = g_partWand.load(std::memory_order_relaxed), hph = g_partHead.load(std::memory_order_relaxed);
                const std::uint32_t hown = g_owner[r.slot].load(std::memory_order_relaxed);

                const bool ownKey = OwnFullOn();
                const bool boxKey = BoxHalfOn();
                int        ownGate = -1;
                for (int k = 0; k < kL; ++k) {
                    r.boxHalf[k] = false;
                    bool obj = hs < 1.f && r.sd[k] && (tb[k] & (R::kTouchOverlap | R::kTouchImpulse)) != 0 &&
                               R::IsObjectPartner(R::PartnerOf(ow[k], hown, hpw, hph), g_wpnOk[0], g_wpnOk[1]);
                    if (obj && ownKey) {
                        if (ownGate < 0) {
                            auto* const you = RE::PlayerCharacter::GetSingleton();
                            ownGate = (a && you && !PpbApi::IsExcludedActor(a) && !PpbApi::IsExcludedActor(you)) ? 1 : 0;
                        }
                        const std::uint32_t w0 = ow[k] & ~R::kPcwOneMark;
                        const int  hand   = (w0 != 0u && w0 == g_held[0].load(std::memory_order_relaxed)) ? 0 : (w0 != 0u && w0 == g_held[1].load(std::memory_order_relaxed)) ? 1 : -1;
                        const bool srcBox = hand >= 0 && g_srcBox[hand];
                        const bool tBox   = g_otherBox[r.slot][k].load(std::memory_order_relaxed) != 0u;
                        obj = boxKey ? R::HeldHalvedBox(ownGate == 1, tBox, srcBox) : R::HeldHalvedNow(ownGate == 1, tBox, srcBox);
                        if (!obj) {
                            ++(tBox ? r.ownSrcBoxFrames : r.ownFullFrames);
                            r.ownFullDeepest = (std::max)(r.ownFullDeepest, pb[k] ? std::bit_cast<float>(pb[k]) / (kU2M * r.lastS) : 0.f);
                        } else if (ownGate == 1) {
                            r.boxHalf[k] = boxKey && srcBox;
                            ++(r.boxHalf[k] ? r.ownBoxHalfFrames : r.ownBoxFrames);
                        }
                    }
                    if (r.sd[k] && (obj || r.heldWin[k])) {
                        HeldWindowLive(r, k, obj, hs, bu, bs, off[k]);
                        continue;
                    }
                    if (!r.sd[k] || (!(bu > 0.f) && r.backLim[k] == 0.f)) continue;
                    const float prev  = r.backLim[k] > 0.f ? r.backLim[k] : -r.win[k].lo[1];
                    const float lim   = R::BackLimitLive(R::BackStopOf(k, off[k][2], bu, bs), prev, -R::Along(r.win[k], 1, off[k]));
                    if (lim == prev || !(lim > 0.f)) continue;
                    if (E::SetSlideLimit(r.sd[k], 1, -lim * r.sBuild * kU2M, r.win[k].hi[1] * r.sBuild * kU2M)) {
                        r.backLim[k] = lim;
                        ++r.backWrites;
                    } else
                        ++r.backFails;
                }
            }
            OS::LipHavokOut out;
            out.held  = R::Pushed(off, overlap);
            out.inner = in.inner;
            const std::uint32_t pw = g_partWand.load(std::memory_order_relaxed), ph = g_partHead.load(std::memory_order_relaxed);
            const std::uint32_t owner = g_owner[r.slot].load(std::memory_order_relaxed);
            {
                int by[kL];
                for (int k = 0; k < kL; ++k) by[k] = (tb[k] & (R::kTouchOverlap | R::kTouchImpulse)) != 0 ? R::PartnerOf(ow[k], owner, pw, ph) : R::kPNone;
                r.byFinger = R::LowerMaker(r.byFinger, by);
            }
            for (int k = 0; k < kL; ++k) {
                for (int j = 0; j < 3; ++j) {
                    out.body[k][j] = off[k][j];
                    out.off[k][j]  = in.inner ? off[k][j] - in.cancel[k][j] : off[k][j];
                }
                out.any = out.any || out.off[k][0] != 0.f || out.off[k][1] != 0.f || out.off[k][2] != 0.f;
                const bool real = (tb[k] & (R::kTouchOverlap | R::kTouchImpulse)) != 0;
                const int  part = real ? R::PartnerOf(ow[k], owner, pw, ph) : R::kPNone;
                out.src[k]      = R::GaugeSrcOf(part);
                out.pen[k]      = pb[k] ? std::bit_cast<float>(pb[k]) / (kU2M * r.lastS) : 0.f;
            }
            std::memcpy(r.rdOff, off, sizeof r.rdOff);
            std::memcpy(r.rdRide, in.ride, sizeof r.rdRide);
            r.rdOk = true;
            const auto tb0 = std::chrono::steady_clock::now();
            (void)OS::LipHavokDrive(a, out, a_dt);
            r.boneUs += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - tb0).count();

            {
                const auto now = std::chrono::steady_clock::now();
                bool       anyT = false;
                std::string cs;
                for (int k = 0; k < kL; ++k) {
                    const bool  real = (tb[k] & (R::kTouchOverlap | R::kTouchImpulse)) != 0;
                    const float pen  = out.pen[k];
                    const float ol   = R::Len3(off[k]);
                    const R::Window wl = r.heldWin[k] ? R::WithStops(r.win[k], r.stopsNow[k]) : r.win[k];
                    const bool  stop = R::AtStop(wl, off[k], 0.05f);
                    r.offMaxW = (std::max)(r.offMaxW, ol);
                    r.penMaxW = (std::max)(r.penMaxW, pen);
                    if (real) {
                        anyT = true;
                        if (!r.touchWas[k]) { r.penMaxT[k] = r.offMaxT[k] = 0.f; r.stopWas[k] = false; }
                        r.penMaxT[k]    = (std::max)(r.penMaxT[k], pen);
                        r.offMaxT[k]    = (std::max)(r.offMaxT[k], ol);
                        r.stopWas[k]    = r.stopWas[k] || stop;
                        r.partnerWas[k] = R::PartnerOf(ow[k], owner, pw, ph);

                        float     toM[3];
                        for (int j = 0; j < 3; ++j) toM[j] = LM::TablesV4::kMouthO[j] - r.c0[k][j];
                        const int isg  = R::InwardSign(r.win[k], k, toM);
                        const float a2 = R::Along(r.win[k], 2, off[k]);
                        cs += fmt::format("{}{} by {} - its depth in her lip {:.2f} u, moved {:.2f} u (along his direction {:+.2f} of {:.2f}, in {:.2f} of {:.2f}){}{}{}{}",
                                          cs.empty() ? "" : " | ", LM::Tables::kName[k] + 7, R::PartnerName(r.partnerWas[k]), pen, ol, R::Along(r.win[k], 0, off[k]),
                                          wl.hi[0], -R::Along(r.win[k], 1, off[k]), r.heldWin[k] ? r.stopsNow[k].lo[1] : (r.backLim[k] > 0.f ? r.backLim[k] : -r.win[k].lo[1]),
                                          isg ? fmt::format(", {} {:.2f}", isg * a2 > 0.f ? "IN" : "OUT", std::fabs(a2)) : std::string(),
                                          r.heldWin[k] ? fmt::format(", HIS OBJECT'S WINDOW x{:.2f}", HeldShare()) : std::string(),
                                          stop ? " AT ITS STOP (not pushed further: the thing slips / sinks)" : "",
                                          (OwnFullOn() && r.partnerWas[k] == R::kPHeld)
                                              ? (r.boxHalf[k] ? " [it is BOX-SHAPED by its own collision - half room, as for books]"
                                                 : g_otherBox[r.slot][k].load(std::memory_order_relaxed) ? " [it met the BOX of its bounds or its own real box]" : " [it met ITS OWN COLLISION - the whole window]")
                                              : "");
                    } else if (r.touchWas[k]) {
                        ++r.lets;
                        if (r.stopWas[k]) ++r.slips;
                        logger::info("HLIPS LET GO {:08X} '{}': {} - {} left it (deepest {:.2f} u, moved {:.2f} u this touch){} | it goes home on its spring", r.id, r.name,
                                     LM::Tables::kName[k] + 7, R::PartnerName(r.partnerWas[k]), r.penMaxT[k], r.offMaxT[k],
                                     r.stopWas[k] ? " - it had reached its STOP: the thing SLIPPED past it" : " - before its stop");
                    }
                    r.touchWas[k] = real;
                }
                if (anyT) ++r.framesTouched;
                if (out.held) ++r.framesHeld;
                if (anyT && now - r.saidContact >= std::chrono::milliseconds(500)) {
                    r.saidContact = now;
                    logger::info("HLIPS CONTACT {:08X} '{}': {} | the jaw {}", r.id, r.name, cs, out.held ? "HELD open (a lip body is really pushed)" : "free");
                }
                if (out.held != r.heldWas) {
                    int   km = -1;
                    float lm = 0.f;
                    for (int k = 0; k < kL; ++k)
                        if (R::Len3(off[k]) > lm) { lm = R::Len3(off[k]); km = k; }
                    logger::info("HLIPS JAW {:08X} '{}': {}", r.id, r.name,
                                 out.held ? fmt::format("HELD - {} pushed {:.2f} u (> {:.2f}){} - the opening never drops while it lasts", km >= 0 ? LM::Tables::kName[km] + 7 : "-", lm,
                                                        R::kHoldU, overlap ? " + a real overlap on a lip" : "")
                                          : fmt::format("RELEASED - no lip body pushed (every offset <= {:.2f} u, no overlap): the mouth closes on its ramp", R::kHoldU));
                    r.heldWas = out.held;
                }
                if (now - r.statT0 >= std::chrono::seconds(10)) {
                    if (r.framesTouched || r.reseats || r.asleep || r.rodFails || r.backFails || r.pivotFails || r.fgFails)
                        logger::info("HLIPS STATS {:08X} '{}' (10 s): {} frame(s), touched {}, the jaw held {}, let go {} (slipped past the stop {}), the largest offset {:.2f} u, the "
                                     "deepest {:.2f} u, reseats {}, rod-length writes refused {} | the drive {:.1f} us / frame | contact points {} (capped {}, released {}) all women "
                                     "| (B99) MAIN THREAD split per frame: the Havok half {:.1f} us + her bones / mouth {:.1f} us | back stops written {} (refused {}), ring pivots "
                                     "written {} (refused {}) | (B114) bounces {} = {:.1f} per touched s (a lip's way turned back, 0.10 u or more each way), big jumps {} = {:.1f} per touched s (over "
                                     "0.25 u off its line), touched {:.1f} s | frames with 2+ physics steps {} | asleep {} (her private world rested: no reseat) | your finger at her lips: {} | "
                                     "her mouth open or asked open: her lips followed it {} frame(s), did NOT {} (at lipHavokRideAll 1: your own finger's opening), {} more followed because no ask was known (B113)",
                                     r.id, r.name, r.frames, r.framesTouched, r.framesHeld, r.lets, r.slips, r.offMaxW, r.penMaxW, r.reseats, r.rodFails,
                                     r.frames ? r.driveUs / r.frames : 0.0, g_points.load(std::memory_order_relaxed), g_capped.load(std::memory_order_relaxed),
                                     g_released.load(std::memory_order_relaxed), r.frames ? (r.driveUs - r.boneUs) / r.frames : 0.0, r.frames ? r.boneUs / r.frames : 0.0,
                                     r.backWrites, r.backFails, r.pivotWrites, r.pivotFails, r.bounces, r.touchS > 0.0 ? r.bounces / r.touchS : 0.0, r.jumps,
                                     r.touchS > 0.0 ? r.jumps / r.touchS : 0.0, r.touchS, r.steps2, r.asleep, FingerText(r), r.rideYes, r.rideNot, r.rideBlind);
                    r.statT0  = now;
                    r.frames = r.framesTouched = r.framesHeld = r.reseats = r.lets = r.slips = r.rodFails = 0;
                    r.backWrites = r.backFails = r.pivotWrites = r.pivotFails = 0;
                    r.bounces = r.jumps = r.steps2 = r.asleep = 0;
                    r.touchS  = 0.0;
                    r.fgFrames = r.fgPlaces = r.fgRewrites = r.fgFails = r.fgInside = 0;
                    r.rideYes = r.rideNot = r.rideBlind = 0;
                    if (r.heldFrames || r.heldFails)
                        logger::info("HLIPS HELD {:08X} '{}' (10 s): his object (held / accepted drawn weapon) really pushed her lips {} time(s), {} lip-frame(s) - each such "
                                     "lip's whole window x{:.2f} (lipHavokHeldShare; 1 = B99), its deepest along his direction {:.2f} u | live stops written {} (refused {})",
                                     r.id, r.name, r.heldOn, r.heldFrames, HeldShare(), r.heldDeepest, r.heldWrites, r.heldFails);
                    r.heldOn = r.heldFrames = r.heldWrites = r.heldFails = 0;
                    r.heldDeepest = 0.f;
                    if (r.ownFullFrames || r.ownBoxFrames || r.ownSrcBoxFrames || r.ownBoxHalfFrames)
                        logger::info("HLIPS OWN SHAPE {:08X} '{}' (10 s): his held object pushed her lips ON ITS OWN COLLISION {} lip-frame(s) - the WHOLE window, as his finger "
                                     "(its deepest in her lip {:.2f} u) | on a real box of its own {} | on the BOX OF ITS BOUNDS (its copy fell back) {} - x{:.2f} "
                                     "(lipHavokHeldShare) | lipHeldOwnFull 1{}",
                                     r.id, r.name, r.ownFullFrames, r.ownFullDeepest, r.ownSrcBoxFrames, r.ownBoxFrames, HeldShare(),
                                     BoxHalfOn() ? fmt::format(" | BOX-SHAPED by its own collision (a book) {} - x{:.2f} too (lipHeldBoxHalf 1; 0 = B112r2: the whole window)", r.ownBoxHalfFrames,
                                                               HeldShare())
                                                 : std::string());
                    r.ownFullFrames = r.ownBoxFrames = r.ownSrcBoxFrames = r.ownBoxHalfFrames = 0;
                    r.ownFullDeepest = 0.f;
                    if (r.shaftFrames || r.shaftFails)
                        logger::info("HLIPS SHAFT {:08X} '{}' (10 s): the copy of your shaft carried it {} frame(s) ({} capsule(s)), placed {} (her lips' reseat / back after a gap / a "
                                     "jump past {:.0f} u), capsules rewritten {} (refused {}) | it really pushed her lips {} lip-frame(s) - the whole window (lipHavokShaft 1; never halved)",
                                     r.id, r.name, r.shaftFrames, r.shaftN, r.shaftPlaces, R::kShaftJumpU, r.shaftRewrites, r.shaftFails, r.shaftTouch);
                    r.shaftFrames = r.shaftPlaces = r.shaftRewrites = r.shaftFails = r.shaftTouch = 0;
                    r.offMaxW = r.penMaxW = 0.f;
                    r.driveUs = 0.0;
                    r.boneUs  = 0.0;
                }
            }

            if (!stepping) {
                if (r.shaft && !ShaftOn()) ShaftOut(r, "lipHavokShaft 0 (her PCW's stand-in of your shaft meets her lips instead)");
                FingerFrame(r, a, in, off, false, a_dt, 0.f, false, false);
                r.needReseat = true;
                return;
            }
            float P[kL][3];
            Targets(r, in, P);
            float qT[4];
            E::QuatFromRot(in.R, qT);
            const float inv = 1.f / (std::max)(a_dt, 1e-4f);
            if (reseat) {
                const float z[3]{};
                for (int k = 0; k < kL; ++k) {
                    void* const hl = E::HkOf(r.lip[k]);
                    void* const ha = E::HkOf(r.anc[k]);
                    E::SetPose(hl, P[k], qT);
                    E::SetVelocity(hl, z, z);
                    E::SetPose(ha, P[k], qT);
                    E::KeyframeTo(ha, P[k], qT, inv);
                    for (float& v : r.VSold[k]) v = 0.f;
                }
                for (float& v : r.WSold) v = 0.f;
            } else {
                const float wl = R::kTwoPi * Hz(), wa = R::kTwoPi * R::kAngHz;
                const bool  noKick = R::Key1On(ObjectHold::g_tune.lipNoKick);
                float       qA[4];
                {
                    float Ra[9], Pa[3];
                    if (E::BodyTransform(E::HkOf(r.anc[0]), Ra, Pa)) E::QuatFromRot(Ra, qA);
                    else std::memcpy(qA, qT, sizeof qA);
                }
                const float qAi[4] = { -qA[0], -qA[1], -qA[2], qA[3] };
                float       dq[4], ws[3];
                E::QuatMul(qT, qAi, dq);
                E::QuatRotVec(dq, ws);
                for (int k = 0; k < kL; ++k) {
                    void* const hl = E::HkOf(r.lip[k]);
                    void* const ha = E::HkOf(r.anc[k]);
                    float       Rb[9], Pb[3], Ra[9], Pa[3], V[3], W[3];
                    if (!E::BodyTransform(hl, Rb, Pb) || !E::BodyTransform(ha, Ra, Pa) || !E::GetVelocity(hl, V, W)) continue;
                    if (noKick && (tb[k] & (R::kTouchOverlap | R::kTouchImpulse)) != 0 && R::PartnerOf(ow[k], owner, pw, ph) == R::kPFinger) {
                        const float ev[3] = { Pb[0] - Pa[0], Pb[1] - Pa[1], Pb[2] - Pa[2] };
                        float       Vk[3];
                        R::NoKick(V, r.VSold[k], ev, Vk);
                        std::memcpy(V, Vk, sizeof V);
                    }
                    float nv[3], nw[3];
                    for (int j = 0; j < 3; ++j) {
                        const float VS = (P[k][j] - Pa[j]) * inv;
                        nv[j]          = R::DriveAxis(a_dt, V[j], VS, r.VSold[k][j], Pb[j] - Pa[j], wl, R::kZeta);
                        r.VSold[k][j]  = VS;
                    }
                    float qb[4], eq[4], ea[3];
                    E::QuatFromRot(Rb, qb);
                    E::QuatMul(qb, qAi, eq);
                    E::QuatRotVec(eq, ea);
                    for (int j = 0; j < 3; ++j) nw[j] = R::DriveAxis(a_dt, W[j], ws[j] * inv, r.WSold[j], ea[j], wa, R::kZeta);
                    E::SetVelocity(hl, nv, nw);
                    E::KeyframeTo(ha, P[k], qT, inv);
                }
                for (int j = 0; j < 3; ++j) r.WSold[j] = ws[j] * inv;
            }
            ShaftDrive(r, inv, reseat);
            {
                bool ft = false;
                for (int k = 0; k < kL; ++k) ft = ft || ((tb[k] & (R::kTouchOverlap | R::kTouchImpulse)) != 0 && R::PartnerOf(ow[k], owner, pw, ph) == R::kPFinger);
                FingerFrame(r, a, in, off, ft, a_dt, inv, reseat, true);
            }
            SetRodLengths(r, P);
            SetTiePivotsLive(r, in);
            std::memcpy(r.lastR, in.R, sizeof r.lastR);
            r.lastS      = in.s;
            r.lastOk     = true;
            r.needReseat = false;
            std::memcpy(r.rideDrv, in.ride, sizeof r.rideDrv);
            r.driveUs += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        }

        void PublishPartners(bool a_rigHost) {
            std::uint32_t held[2]{}, refused = 0;
            PpbApi::ProbeView pv[16];
            const int         np    = PpbApi::CopyProbes(pv, 16);
            auto*             higgs = Interop::GetHiggs();
            for (int s = 0; s < 2; ++s) {
                bool objOk = false, wpnRef = false;
                bool wpnOk = false;
                for (int i = 0; i < np; ++i) {
                    if (pv[i].wand != s) continue;
                    if (pv[i].cls == 2 && pv[i].mouthOk) objOk = true;
                    if (pv[i].cls == 1 && !pv[i].mouthOk) wpnRef = true;
                    if (pv[i].cls == 1 && pv[i].mouthOk) wpnOk = true;
                }
                bool srcBox = false;
                if (objOk && higgs) {
                    void* const hk = E::HkOf(higgs->GetGrabbedRigidBody(s == 1));
                    if (hk && E::IsLikelyPointer(hk)) {
                        held[s] = WordOfBody(hk) & ~R::kPcwOneMark;
                        const RE::hkpShape* const sh = static_cast<const RE::hkpRigidBody*>(hk)->collidable.shape;
                        srcBox = BoxHalfOn() ? BoxShaped(sh) : (E::IsLikelyPointer(sh) && sh->type == RE::hkpShapeType::kBox);
                    }
                }
                g_srcBox[s] = srcBox;
                if (wpnRef) refused |= 1u << (s == 0 ? 3u : 5u);
                g_wpnOk[s] = wpnOk;
            }
            const std::uint32_t pwd = ObjectHold::PlayerWandPart() & 0x1Fu, phd = ObjectHold::HeadBoxPart() & 0x1Fu;
            const bool changed = held[0] != g_held[0].load(std::memory_order_relaxed) || held[1] != g_held[1].load(std::memory_order_relaxed) ||
                                 refused != g_refused.load(std::memory_order_relaxed) || pwd != g_partWand.load(std::memory_order_relaxed) ||
                                 phd != g_partHead.load(std::memory_order_relaxed);
            g_held[0].store(held[0], std::memory_order_relaxed);
            g_held[1].store(held[1], std::memory_order_relaxed);
            g_refused.store(refused, std::memory_order_relaxed);
            g_partWand.store(pwd, std::memory_order_relaxed);
            g_partHead.store(phd, std::memory_order_relaxed);
            if (a_rigHost)
                for (auto& r : g_rigs) {
                    const std::uint32_t ageGen = AgeGuard::g_genHer.load(std::memory_order_acquire);
                    if (r->ageGen == ageGen || !r->home || !r->priv || PW::Faulted(r->priv)) continue;
                    r->ageGen = ageGen;
                    for (int k = 0; k < kL && !changed; ++k)
                        if (r->lip[k]) E::RefilterInHkpWorld(r->priv, r->lip[k]);
                }
            if (!changed || !a_rigHost) return;
            for (auto& r : g_rigs) {
                if (!r->home || !r->priv || PW::Faulted(r->priv)) continue;
                for (int k = 0; k < kL; ++k)
                    if (r->lip[k]) E::RefilterInHkpWorld(r->priv, r->lip[k]);
            }
            static std::uint32_t s_saidH[2]{ 0xFFFFFFFFu, 0xFFFFFFFFu }, s_saidR = 0xFFFFFFFFu;
            if (held[0] != s_saidH[0] || held[1] != s_saidH[1] || refused != s_saidR) {
                s_saidH[0] = held[0];
                s_saidH[1] = held[1];
                s_saidR    = refused;
                logger::info("HLIPS PARTNERS: his held object at her lips (B97's mouth allowlist) - right hand {}, left hand {} | a drawn thing refused: right {} / left {} (its HIGGS "
                             "palm + weapon body never meet her lips while refused; his finger boxes always do)",
                             held[0] ? fmt::format("ACCEPTED (word {:08X})", held[0]) : std::string("none / refused"),
                             held[1] ? fmt::format("ACCEPTED (word {:08X})", held[1]) : std::string("none / refused"), (refused >> 3) & 1u ? "YES" : "no",
                             (refused >> 5) & 1u ? "YES" : "no");
            }
        }
    }  // namespace

    // ════════════════════════════════════════════════════════════════════════════════════════════════════════════════════════════════════════════════
    void OnFrame(float a_dt, bool a_rigHost) {
        ++g_frame;
        const bool on = On();
        if (on != g_onWas) {
            logger::info("HLIPS: lipHavok {} - {}", on ? 1 : 0,
                         on ? "THE HAVOK LIPS ON: every adult woman whose lips PPB drives and who has a PCW gets her 12 lip capsules as Havok bodies (no PCW = the depth gauge)"
                            : "OFF: the depth gauge drives every woman's lips (B97)");
            g_onWas    = on;
            g_nextScan = g_frame;
        }
        if (!on) {
            if (!g_rigs.empty()) ReleaseAll("lipHavok 0", a_rigHost);
            return;
        }
        if (!a_rigHost) return;
        if (g_img == 0) ImageCheck();
        if (g_img != 1) return;
        g_capCode.store(R::CapCode(g_tab, CapNs()), std::memory_order_relaxed);
        g_realPartner.store(R::Key1On(ObjectHold::g_tune.lipRealPartner), std::memory_order_relaxed);
        PublishPartners(a_rigHost);

        {
            const float wu = WinU(), us = UpS();
            if (g_winWas >= 0.f && (wu != g_winWas || us != g_upWas))
                for (auto& r : g_rigs) r->refused.clear();
            g_winWas = wu;
            g_upWas  = us;

            static float s_b99Was[4]{ -1.f, -1.f, -1.f, -1.f };
            const float  b99[4] = { UpU(), CornerInU(), CornerSkin() ? 1.f : 0.f, RingK() };
            if (s_b99Was[0] >= 0.f && std::memcmp(b99, s_b99Was, sizeof b99) != 0)
                for (auto& r : g_rigs) r->refused.clear();
            std::memcpy(s_b99Was, b99, sizeof b99);
        }

        g_shaft.ok = false;
        if (ShaftOn() && g_any.load(std::memory_order_relaxed)) {
            ReadShaft();
            g_shaftReadFrame = g_frame;
            if (g_shaftWhy != g_shaftWhySaid) {
                logger::info("HLIPS SHAFT READ: {}", g_shaftWhy ? fmt::format("{} - no copy of your shaft at her lips while it lasts", g_shaftWhy)
                                                                 : fmt::format("your shaft read again: {} capsule(s) of {}", g_shaft.n, g_shaft.pieces == 1 ? "your ONE body" : "your links"));
                g_shaftWhySaid = g_shaftWhy;
            }
        }

        for (auto it = g_rigs.begin(); it != g_rigs.end();) {
            Rig&           r  = **it;
            RE::Actor*     a  = nullptr;
            const char*    why = nullptr;
            if (r.home) {
                auto*          ap = RE::TESForm::LookupByID<RE::Actor>(r.id);
                OS::LipHavokIn in;

                const bool     hers = ap && Covered(ap);
                const bool     inOk = hers && OS::LipHavokRead(ap, in) && in.ok;
                if (!StillValid(r, a, a_rigHost, in, inOk, why)) {
                    const bool refused = a && !hers && !a->IsDisabled() && a->Get3D(false) == r.root3D;
                    if (refused) {
                        const bool home = OS::LipHavokDrive(a, OS::LipHavokOut{}, a_dt) && OS::LipHavokRead(a, in) && in.atRest;
                        why             = home ? "she does not read as an adult now (the age guard): her lip bones were put home first" : "she does not read as an adult now (the age guard)";
                    }

                    const bool scene = !refused && why == kSceneWhy;
                    if (scene) {
                        const bool home = OS::LipHavokDrive(a, OS::LipHavokOut{}, a_dt) && OS::LipHavokRead(a, in) && in.atRest;
                        why             = home ? "she is in an OStim / SexLab scene: her scene has her lips (scenePerActor 1); her lip bones were put home first" : kSceneWhy;
                    }
                    if (hers && a && SceneGate::ExtraActorStandsDown(a)) g_sceneFit.insert(r.id);
                    Teardown(r, true, why, refused, scene);
                    it = g_rigs.erase(it);
                    continue;
                }
                FrameRig(r, a, a_dt, in);
            }
            ++it;
        }

        bool built = false;
        for (auto it = g_rigs.begin(); it != g_rigs.end() && !built;) {
            Rig& r = **it;
            if (r.home) { ++it; continue; }
            auto* a = RE::TESForm::LookupByID<RE::Actor>(r.id);
            OS::LipHavokIn in;

            if (!Covered(a) || a->Get3D(false) != r.root3D || !OS::LipHavokRead(a, in) || !in.ok) { it = g_rigs.erase(it); continue; }
            if (SceneGate::ExtraActorStandsDown(a)) { it = g_rigs.erase(it); continue; }
            if (!r.refused.empty() || g_frame < r.retryAt) { ++it; continue; }
            std::string why;
            bool        hard = false;
            if (!Build(r, a, a_rigHost, why, hard)) {
                if (hard) r.refused = why;
                else r.retryAt = g_frame + 30;
                const bool noHome = why.rfind("NO PCW HOME", 0) == 0;

                const bool once = !hard && noHome;
                if (!once || why != r.saidWhy)
                    logger::info("HLIPS {} {:08X} '{}': {}{}", hard ? "REFUSED" : (noHome ? "NOHOME" : "WAIT"), r.id, r.name, why,
                                 hard ? " (not tried again until a key change or a load)"
                                      : (noHome ? " (said again when the reason changes; tried at every scan, and at once when a home of hers stands or her clothing changes)"
                                                : " (tried again at the next scan)"));
                if (once) r.saidWhy = why;
            }
            built = true;
            ++it;
        }
        if (!built && g_frame >= g_nextScan) {
            g_nextScan = g_frame + 30;
            auto*           pl    = RE::ProcessLists::GetSingleton();
            RE::Actor*      best  = nullptr;
            float           bestD = 0.f;
            int             live  = 0;
            for (auto& r : g_rigs) live += r->home ? 1 : 0;
            if (pl && live < R::kSlots)
                for (auto& hnd : pl->highActorHandles) {
                    auto  ap = hnd.get();
                    auto* a  = ap.get();
                    if (!Covered(a) || FindRig(a->GetFormID()) || !a->Get3D(false)) continue;
                    const float d = DistToPlayer(a);
                    if (best && d >= bestD) continue;
                    if (SceneGate::ExtraActorStandsDown(a)) continue;
                    OS::LipHavokIn in;
                    if (!OS::LipHavokRead(a, in) || !in.ok) continue;
                    best  = a;
                    bestD = d;
                }
            if (best) {
                auto r    = std::make_unique<Rig>();
                r->id     = best->GetFormID();
                r->name   = best->GetName() ? best->GetName() : "";
                r->root3D = best->Get3D(false);
                if (FitOn()) {
                    std::uint32_t face = 0;
                    std::string   path;
                    (void)FitOf(best, face, path);
                }
                g_ownLips.insert(best->GetFormID());
                g_sceneFit.erase(best->GetFormID());
                g_rigs.push_back(std::move(r));
                g_nextScan = g_frame + 1;
            } else if (pl && FitOn() && R::Key1On(ObjectHold::g_tune.mouthFitHer))
                MeasureOther(pl);
        }
        bool anyLive = false;
        for (auto& r : g_rigs) anyLive = anyLive || r->home != 0;
        if (!anyLive) g_any.store(false, std::memory_order_relaxed);
    }

#pragma code_seg(push, ".hlips")
    int PcwPairDecision(std::uint32_t a_wordA, std::uint32_t a_wordB, bool a_levelTwo) {
        if (!g_any.load(std::memory_order_relaxed)) return 0;
        const bool la = R::IsLipWord(a_wordA), lb = R::IsLipWord(a_wordB);
        if (!la && !lb) return 0;
        if (la && lb) {
            const int c = R::FingerCopyOfPair(a_wordA, a_wordB);
            if (c >= 0) return R::FingerPair(a_wordA, a_wordB, g_fingerMask[R::SlotOfWord(a_wordA)][c].load(std::memory_order_relaxed));
        }
        if (la && lb) return R::LipPagePair(a_wordA, a_wordB, g_shaftLive[R::SlotOfWord(a_wordA)].load(std::memory_order_relaxed));
        const std::uint32_t self = la ? a_wordA : a_wordB, other = la ? a_wordB : a_wordA;
        const int           slot = R::SlotOfWord(self);
        if (slot < 0 || slot >= R::kSlots) return 2;
        R::SlotState s;
        s.live  = g_live[slot].load(std::memory_order_relaxed);
        s.host  = g_host[slot].load(std::memory_order_relaxed);
        s.owner = g_owner[slot].load(std::memory_order_relaxed);
        s.hands = g_hands[slot].load(std::memory_order_relaxed);
        s.shaft = g_shaftLive[slot].load(std::memory_order_relaxed);
        s.finger = g_finger[slot].load(std::memory_order_relaxed);
        R::Global g;
        g.partWand     = g_partWand.load(std::memory_order_relaxed);
        g.partHead     = g_partHead.load(std::memory_order_relaxed);
        g.heldWord[0]  = g_held[0].load(std::memory_order_relaxed);
        g.heldWord[1]  = g_held[1].load(std::memory_order_relaxed);
        g.refusedParts = g_refused.load(std::memory_order_relaxed);

        if (AgeGuard::HerNever(other, s.owner)) return 2;
        return R::DecideSelf(self, other, a_levelTwo, s, g);
    }
#pragma code_seg(pop)

    namespace {

        MouthManyRule::AskTable g_askT;
        bool                    g_askFullSaid = false;
    }
    void NoteOpeningAsk(std::uint32_t a_actorId, float a_ask) {
        if (!g_askT.Note(a_actorId, a_ask, g_frame + 1) && !g_askFullSaid) {
            g_askFullSaid = true;
            logger::info("HLIPS ASK FULL: {} women's mouths were asked in one frame - {:08X}'s ask is not kept (her lips ride as if none was known; said once)",
                         MouthManyRule::kSlots, a_actorId);
        }
    }
    bool RidesOpening(std::uint32_t a_actorId, float a_key, float a_match) {
        float      ask   = 0.f;
        const bool known = g_askT.Known(a_actorId, g_frame, ask) && std::isfinite(ask);
        Rig* const r     = FindRig(a_actorId);
        const bool rides = R::RideNow(R::RideMode(a_key), known, ask, a_match, r && r->byFinger);
        if (r && (a_match > 1e-3f || (known && ask > 1e-3f))) ++(!rides ? r->rideNot : known ? r->rideYes : r->rideBlind);
        return rides;
    }

    bool Owns(std::uint32_t a_actorId) {
        if (g_rigs.empty()) return false;
        for (const auto& r : g_rigs)
            if (r->id == a_actorId) return r->home != 0;
        return false;
    }
    bool FitOf(std::uint32_t a_actorId, float a_d[12][3], float a_mid[3]) {
        auto* const a   = RE::TESForm::LookupByID<RE::Actor>(a_actorId);
        auto* const you = RE::PlayerCharacter::GetSingleton();
        if (!a || !you || PpbApi::IsExcludedActor(a) || PpbApi::IsExcludedActor(you) || !FitOn()) return false;
        const auto it = g_fitByFace.find(FaceNpcOf(a));
        if (it == g_fitByFace.end() || !it->second || !it->second->ok) return false;
        const FT::HeadFit& f = *it->second;
        static_assert(kL == 12);
        std::memcpy(a_d, f.d, sizeof f.d);
        for (int j = 0; j < 3; ++j) a_mid[j] = 0.25f * (f.d[2][j] + f.d[3][j] + f.d[8][j] + f.d[9][j]);
        return true;
    }
    bool MouthFitOf(std::uint32_t a_actorId, float a_d[12][3], float a_mid[3]) {
        if (!On()) return false;
        const Rig* const r = FindRig(a_actorId);
        if (!r && g_sceneFit.count(a_actorId) != 0) {
            if (SceneGate::ExtraActorStandsDown(RE::TESForm::LookupByID<RE::Actor>(a_actorId))) return FitOf(a_actorId, a_d, a_mid);
            g_sceneFit.erase(a_actorId);
        }
        if (r ? r->home == 0 : g_ownLips.count(a_actorId) != 0) return false;
        return FitOf(a_actorId, a_d, a_mid);
    }
    bool ReadLiveLips(std::uint32_t a_actorId, float a_a[12][3], float a_b[12][3], float a_r[12]) {
        auto* const a   = RE::TESForm::LookupByID<RE::Actor>(a_actorId);
        auto* const you = RE::PlayerCharacter::GetSingleton();
        if (!a || !you || PpbApi::IsExcludedActor(a) || PpbApi::IsExcludedActor(you)) return false;
        const Rig* const r = FindRig(a_actorId);
        auto* const      root = a->Get3D(false);
        if (!r || !r->home || !r->rdOk || !root || root != r->root3D) return false;
        static const RE::BSFixedString s_head("NPC Head [Head]");
        const auto* const              n = root->GetObjectByName(s_head);
        if (!n) return false;
        const RE::NiTransform& W   = n->world;
        bool                   fin = std::isfinite(W.scale) && W.scale > 0.01f;
        for (int k = 0; k < kL; ++k) {
            for (int e = 0; e < 2; ++e) {
                const float* const t = e ? LM::TablesV4::kCapB[k] : LM::TablesV4::kCapA[k];
                float              u[3];
                for (int j = 0; j < 3; ++j) u[j] = (t[j] + r->c[k][j] - r->c0[k][j] + r->rdRide[k][j] + r->rdOff[k][j]) * W.scale;
                float* const o = e ? a_b[k] : a_a[k];
                o[0] = W.translate.x + W.rotate.entry[0][0] * u[0] + W.rotate.entry[0][1] * u[1] + W.rotate.entry[0][2] * u[2];
                o[1] = W.translate.y + W.rotate.entry[1][0] * u[0] + W.rotate.entry[1][1] * u[1] + W.rotate.entry[1][2] * u[2];
                o[2] = W.translate.z + W.rotate.entry[2][0] * u[0] + W.rotate.entry[2][1] * u[1] + W.rotate.entry[2][2] * u[2];
                for (int j = 0; j < 3; ++j) fin = fin && std::isfinite(o[j]);
            }
            a_r[k] = LM::TablesV4::kCapR[k] * W.scale;
            fin    = fin && std::isfinite(a_r[k]) && a_r[k] > 0.f;
        }
        return fin;
    }
    int Standing(std::uint32_t* a_out, int a_max) {
        int n = 0;
        for (const auto& r : g_rigs)
            if (r->home && a_out && n < a_max) a_out[n++] = r->id;
        return n;
    }
    void NoteWorldLeaving(std::uint32_t a_actorId, void* a_hkpWorld, bool a_ok) {
        if (g_rigs.empty() || !a_hkpWorld) return;
        for (auto& r : g_rigs)
            if (r->home && r->priv == a_hkpWorld) {
                if (r->id != a_actorId)
                    logger::info("HLIPS {:08X}: her lips stood in world {} that {:08X}'s host / breast leaves - taken out all the same", r->id, a_hkpWorld, a_actorId);
                Teardown(*r, a_ok, a_ok ? "her PCW ends / her breast leaves it" : "her PCW was abandoned (bodies left, never touched)");
            }
    }
    void NoteBreastLeaving(std::uint32_t a_actorId, void* a_hkpWorld, const char* a_why) {
        if (g_rigs.empty() || !a_hkpWorld) return;
        for (auto& r : g_rigs)
            if (r->home && r->priv == a_hkpWorld)
                logger::info("HLIPS KEPT {:08X} '{}': {:08X}'s breast leaves world {} ({}) and the world stays - her lips STAY standing (pcwKeepTenants 1; RigWorld takes them "
                             "out if the world really ends)", r->id, r->name, a_actorId, a_hkpWorld, a_why ? a_why : "?");
    }
    void NoteHomeStands(std::uint32_t a_actorId) {
        for (auto& r : g_rigs) {
            if (r->id != a_actorId || r->home || !r->refused.empty()) continue;
            if (r->retryAt > g_frame || !r->saidWhy.empty())
                logger::info("HLIPS NOTED {:08X} '{}': a PCW home of hers stands now - her lips are tried at her next frame (not up to 30 frames later)", r->id, r->name);
            r->retryAt = 0;
            r->saidWhy.clear();
        }
    }
    void NoteWornChanged(std::uint32_t a_actorId) {
        for (auto& r : g_rigs) {
            if (r->id != a_actorId || r->home || !r->refused.empty()) continue;
            r->retryAt = 0;
            r->saidWhy.clear();
        }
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
            for (int k = 0; k < kL; ++k) {
                shift(r->lip[k]);
                shift(r->anc[k]);
            }
            shift(r->shaft);
            for (void* f : r->fng) shift(f);
            for (int k = 0; k < 3; ++k) r->org[k] += a_dM[k];
        }
    }
    void ClearOnLoad() {
        for (auto& r : g_rigs) Teardown(*r, r->home != 0, "a game is being loaded");
        g_rigs.clear();
        g_sceneFit.clear();
        g_any.store(false, std::memory_order_relaxed);
        g_nextScan = 0;
        g_wpnOk[0] = g_wpnOk[1] = false;
        g_srcBox[0] = g_srcBox[1] = false;
        g_shaft.ok = false;
    }
    int LiveCount() {
        int n = 0;
        for (const auto& r : g_rigs) n += r->home ? 1 : 0;
        return n;
    }

    bool ShaftOnce(ShaftView& a_out) {
        if (g_shaftReadFrame != g_frame || g_frame == 0) {
            ReadShaft();
            g_shaftReadFrame = g_frame;
        }
        a_out.ok     = g_shaft.ok;
        a_out.n      = g_shaft.n;
        a_out.pieces = g_shaft.pieces;
        a_out.why    = g_shaftWhy;
        std::memcpy(a_out.R0, g_shaft.R0, sizeof a_out.R0);
        std::memcpy(a_out.P0, g_shaft.P0, sizeof a_out.P0);
        static_assert(sizeof a_out.a == sizeof g_shaft.a && sizeof a_out.r == sizeof g_shaft.r, "ShaftView = ShaftNow's capsule arrays");
        std::memcpy(a_out.a, g_shaft.a, sizeof a_out.a);
        std::memcpy(a_out.b, g_shaft.b, sizeof a_out.b);
        std::memcpy(a_out.r, g_shaft.r, sizeof a_out.r);
        return g_shaft.ok;
    }
    bool ImageOnce(float a_tab[256], const char** a_why) {
        if (g_img == 0) ImageCheck();
        if (g_img == 1 && a_tab) std::memcpy(a_tab, g_tab, sizeof g_tab);
        if (a_why) *a_why = g_imgWhy.c_str();
        return g_img == 1;
    }
}

#include "../PpbCheckParts.h"
namespace PpbLips {
    void CheckOf(RE::Actor* a, PpbCheckRule::Say& o) {
        namespace C = PpbCheckRule;
        o         = C::Say{};
        auto* npc = a ? a->GetActorBase() : nullptr;
        if (!npc || !npc->IsFemale() || !Covered(a) || GrabDiag::IsWerewolfActor(a)) return;
        if (!On() || ObjectHold::SbOwnLipsLevel() < 1) { o.why = C::Why::kOff; return; }
        const Rig* r = FindRig(a->GetFormID());
        if (r && r->home) { o.why = C::Why::kHavok; return; }
        if (SceneGate::ExtraActorStandsDown(a)) { o.why = C::Why::kScene; return; }
        if (g_img == 2) { o.why = C::Why::kGameCode; o.raw = g_imgWhy; return; }
        if (r) {
            o.raw = r->refused.empty() ? r->saidWhy : r->refused;
            o.why = C::FromText(o.raw, r->refused.empty() ? C::Why::kWaiting : C::Why::kRefused);
            return;
        }
        o.atU = DistToPlayer(a);
        o.toU = 400.f;
        if (o.atU > o.toU) { o.why = C::Why::kFar; return; }
        OS::LipHavokIn in;
        if (!OS::LipHavokRead(a, in) || !in.ok) { o.why = C::Why::kMesh; o.raw = "her lips are not driven by PPB now (no own-lips head, not checked, FOREIGN, or not the v4 tables)"; return; }
        o.why = LiveCount() >= R::kSlots ? C::Why::kFull : C::Why::kWaiting;
    }
}
