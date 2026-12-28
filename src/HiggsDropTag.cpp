// HiggsDropTag.cpp - removes HIGGS's dropped-object mark from living NPCs
#include "PCH.h"
#include "HiggsDropTag.h"
#include "Interop.h"
#include "HiggsInterface.h"
#include "Tuning.h"

#include <Windows.h>

#include <chrono>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace logger = SKSE::log;

namespace HiggsDropTag
{
    namespace
    {

        constexpr std::uint32_t kDroppedKey = 056614;
        static_assert(kDroppedKey == 0x5D8C, "HIGGS's dropped-object property key");

        constexpr char kListenerRtti[] = ".?AUHeldObjectCollisionListener@@";

        constexpr std::size_t kContactListenersOff = 0x290;
        constexpr float       kHavokToGame         = 1.f / 0.0142875f;
        constexpr float       kScanEveryS          = 0.25f;

        using RemovePropertyFn = std::uint64_t* (*)(RE::hkpWorldObject*, std::uint64_t*, std::uint32_t);

        struct Watch
        {
            std::string name;
            float       droppedAt{ 0.f };
            float       restSince{ -1.f };
            int         emptyScans{ 0 };
            bool        sawTag{ false };
            bool        heldNoted{ false };
            bool        heldSaid{ false };
        };
        std::unordered_map<RE::FormID, Watch> g_watch;   // main thread only
        float                                 g_nextScan = 0.f;

        std::uintptr_t g_higgsBase = 0, g_higgsEnd = 0;
        void*          g_heldListener = nullptr;

        float NowS()
        {
            using clock = std::chrono::steady_clock;
            static const auto t0 = clock::now();
            return std::chrono::duration<float>(clock::now() - t0).count();
        }

        bool ResolveHiggsImage()
        {
            if (g_higgsEnd) return true;
            const auto base = reinterpret_cast<std::uintptr_t>(::GetModuleHandleA("higgs_vr.dll"));
            if (!base) return false;
            const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
            if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
            const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
            if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
            g_higgsBase = base;
            g_higgsEnd  = base + nt->OptionalHeader.SizeOfImage;
            return true;
        }

        bool InHiggs(std::uintptr_t a_p, std::size_t a_n) { return a_p >= g_higgsBase && a_p + a_n <= g_higgsEnd && a_p + a_n > a_p; }

        bool IsHeldObjectListener(void* a_obj)
        {
            if (!a_obj) return false;
            if (g_heldListener) return a_obj == g_heldListener;
            if (!ResolveHiggsImage()) return false;
            const auto p = reinterpret_cast<std::uintptr_t>(a_obj);
            if (!InHiggs(p, sizeof(void*))) return false;
            const auto vtbl = *reinterpret_cast<const std::uintptr_t*>(p);
            if (!InHiggs(vtbl - sizeof(void*), sizeof(void*))) return false;
            const auto col = *reinterpret_cast<const std::uintptr_t*>(vtbl - sizeof(void*));
            if (!InHiggs(col, 6 * sizeof(std::uint32_t))) return false;
            const auto* c = reinterpret_cast<const std::uint32_t*>(col);
            if (c[0] != 1) return false;
            const std::uintptr_t td = g_higgsBase + c[3];
            if (!InHiggs(td + 0x10, sizeof(kListenerRtti))) return false;
            if (std::memcmp(reinterpret_cast<const void*>(td + 0x10), kListenerRtti, sizeof(kListenerRtti)) != 0) return false;
            g_heldListener = a_obj;
            logger::info("HIGGSTAG: HIGGS's dropped-object listener identified at higgs_vr.dll+0x{:X} by its RTTI name '{}'",
                         p - g_higgsBase, kListenerRtti);
            return true;
        }

        bool HasTag(RE::hkpRigidBody* a_hk)
        {
            for (const auto& pr : a_hk->properties)
                if (pr.key == kDroppedKey) return true;
            return false;
        }

        int ListenerSlot(RE::hkpRigidBody* a_hk)
        {
            auto* base = reinterpret_cast<std::uint8_t*>(a_hk) + kContactListenersOff;
            auto** data = *reinterpret_cast<void***>(base);
            const std::uint16_t n = *reinterpret_cast<std::uint16_t*>(base + 8);
            if (!data || n > 256) return -1;
            for (int i = 0; i < n; ++i)
                if (IsHeldObjectListener(data[i])) return i;
            return -1;
        }

        struct Tagged
        {
            RE::hkpRigidBody* hk{ nullptr };
            std::string       node;
            float             speedU{ 0.f };
        };

        void FindTagged(RE::NiAVObject* a_root, std::vector<Tagged>& a_out)
        {
            RE::BSVisit::TraverseScenegraphCollision(a_root, [&](RE::bhkNiCollisionObject* a_co) -> RE::BSVisit::BSVisitControl {
                auto* wo = a_co ? a_co->body.get() : nullptr;
                auto* rb = wo ? netimmerse_cast<RE::bhkRigidBody*>(wo) : nullptr;
                auto* hk = rb ? rb->GetRigidBody() : nullptr;
                if (hk && HasTag(hk)) {
                    alignas(16) float v[4];
                    _mm_store_ps(v, hk->motion.linearVelocity.quad);
                    const char* nm = a_co->sceneObject && a_co->sceneObject->name.c_str() ? a_co->sceneObject->name.c_str() : "?";
                    a_out.push_back({ hk, nm, std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) * kHavokToGame });
                }
                return RE::BSVisit::BSVisitControl::kContinue;
            });
        }

        std::string Nodes(const std::vector<Tagged>& a_t)
        {
            std::string s;
            for (const auto& t : a_t) s += (s.empty() ? "'" : ", '") + t.node + "'";
            return s;
        }

        bool HeldBodiesOf(RE::Actor* a_actor, RE::hkpRigidBody* a_out[2])
        {
            a_out[0] = a_out[1] = nullptr;
            auto* h = Interop::GetHiggs();
            if (!h || !a_actor) return false;
            for (int s = 0; s < 2; ++s) {
                const bool left = s == 1;
                if (!h->IsHoldingObject(left)) continue;
                auto* ref = h->GetGrabbedObject(left);
                if (!ref || ref->GetFormID() != a_actor->GetFormID()) continue;
                auto* nb = h->GetGrabbedRigidBody(left);
                auto* rb = nb ? netimmerse_cast<RE::bhkRigidBody*>(nb) : nullptr;
                auto* hk = rb ? rb->GetRigidBody() : nullptr;
                if (!hk) return false;
                a_out[s] = hk;
            }
            return true;
        }
        bool IsHeld(const RE::hkpRigidBody* a_hk, RE::hkpRigidBody* const a_held[2]) { return a_hk && (a_hk == a_held[0] || a_hk == a_held[1]); }
    }

    void NoteDrop(RE::TESObjectREFR* a_ref, bool a_isLeft)
    {
        auto* a = a_ref ? a_ref->As<RE::Actor>() : nullptr;
        if (!a || a->GetFormID() == 0x14) return;
        auto& w = g_watch[a->GetFormID()];
        w = Watch{};
        const char* n = a->GetDisplayFullName();
        w.name      = n ? n : "?";
        w.droppedAt = NowS();
        g_nextScan  = 0.f;
        (void)a_isLeft;
    }

    void OnFrame()
    {
        if (g_watch.empty()) return;
        const float now = NowS();
        if (now < g_nextScan) return;
        g_nextScan = now + kScanEveryS;
        const bool  on    = ObjectHold::HiggsTagFixOn();
        const float restS = ObjectHold::HiggsTagRestS();
        const float restU = ObjectHold::HiggsTagRestU();

        for (auto it = g_watch.begin(); it != g_watch.end();) {
            const RE::FormID id = it->first;
            Watch&           w  = it->second;
            auto*            a  = RE::TESForm::LookupByID<RE::Actor>(id);
            auto*            root = a ? a->Get3D(false) : nullptr;
            auto*            cell = a ? a->GetParentCell() : nullptr;
            auto*            bworld = cell ? cell->GetbhkWorld() : nullptr;
            if (!a || !root || !bworld) {
                if (w.sawTag) logger::info("HIGGSTAG {:08X} '{}': her 3D / world is gone - the tag went with it", id, w.name);
                it = g_watch.erase(it);
                continue;
            }

            const auto life = a->GetLifeState();
            if (life == RE::ACTOR_LIFE_STATE::kDead || life == RE::ACTOR_LIFE_STATE::kDying) {
                if (w.sawTag) logger::info("HIGGSTAG {:08X} '{}': she is dead / dying - left to HIGGS (a corpse sleeps and HIGGS clears it; "
                                           "a corpse has no Health to lose)", id, w.name);
                it = g_watch.erase(it);
                continue;
            }

            std::vector<Tagged> tagged;
            {
                RE::BSReadLockGuard lk(bworld->worldLock);
                FindTagged(root, tagged);
            }
            if (tagged.empty()) {

                if (++w.emptyScans >= 2) {
                    if (w.sawTag) logger::info("HIGGSTAG {:08X} '{}': the tag is gone on its own (a re-grab or a sleep) - nothing to do", id, w.name);
                    else          logger::info("HIGGSTAG {:08X} '{}': dropped, but HIGGS left no tag on her bodies (the other hand still "
                                               "holds that body, or it was re-grabbed) - nothing to do", id, w.name);
                    it = g_watch.erase(it);
                } else {
                    ++it;
                }
                continue;
            }
            w.emptyScans = 0;
            if (!w.sawTag) {
                w.sawTag = true;
                logger::info("HIGGSTAG {:08X} '{}': HIGGS tagged {} of her bodies as a DROPPED OBJECT ({}) - until removed, any contact of it "
                             "faster than 7 m/s with an unnamed body (Havok cloth / hair, a thrown object) damages HER. {}",
                             id, w.name, tagged.size(), Nodes(tagged),
                             on ? fmt::format("Removing it once she is at rest for {:.1f} s.", restS) : std::string("higgsTagFix 0: left alone."));
            }
            if (!on) {
                it = g_watch.erase(it);
                continue;
            }

            RE::hkpRigidBody* heldHk[2]{};
            bool              whileHeld = false;
            if (Interop::IsActorGrabbedByPlayer(a)) {
                int free = 0;
                const bool known = ObjectHold::HiggsTagWhileHeldOn() && HeldBodiesOf(a, heldHk);
                if (known)
                    for (const auto& t : tagged) free += IsHeld(t.hk, heldHk) ? 0 : 1;
                if (!free) {
                    if (ObjectHold::HiggsTagWhileHeldOn() && !w.heldSaid) {
                        w.heldSaid = true;
                        logger::info("HIGGSTAG {:08X} '{}': WHILE-HELD (higgsTagWhileHeld 1) - nothing may go yet: {} (the rest wait starts when "
                                     "that changes)", id, w.name,
                                     known ? "every marked body is itself in a hand" : "a hand holds her but the body it holds cannot be read");
                    }
                    w.restSince = -1.f;
                    ++it;
                    continue;
                }
                whileHeld = true;
            }
            const auto* st       = a->AsActorState();
            const bool  standing = !a->IsInRagdollState() && st && st->GetKnockState() == RE::KNOCK_STATE_ENUM::kNormal;
            float       fastest  = 0.f;
            for (const auto& t : tagged) fastest = (std::max)(fastest, t.speedU);
            const bool rest = standing || fastest < restU;
            if (!rest) {
                w.restSince = -1.f;
                ++it;
                continue;
            }
            if (w.restSince < 0.f) w.restSince = now;
            if (now - w.restSince < restS) {
                ++it;
                continue;
            }

            static REL::Relocation<RemovePropertyFn> removeProperty{ REL::Offset(0xAB9B80) };
            int removed = 0, noListener = 0, keptHeld = 0;
            std::string where;
            {
                RE::BSWriteLockGuard lk(bworld->worldLock);
                tagged.clear();
                FindTagged(root, tagged);
                for (const auto& t : tagged) {

                    if (whileHeld && IsHeld(t.hk, heldHk)) { ++keptHeld; continue; }
                    const int slot = ListenerSlot(t.hk);
                    if (slot < 0) { ++noListener; continue; }
                    std::uint64_t ret = 0;
                    removeProperty(t.hk, &ret, kDroppedKey);
                    auto* base  = reinterpret_cast<std::uint8_t*>(t.hk) + kContactListenersOff;
                    auto** data = *reinterpret_cast<void***>(base);
                    data[slot] = nullptr;
                    ++removed;
                    where += (where.empty() ? "'" : ", '") + t.node + "'";
                }
            }
            if (removed && whileHeld)
                logger::info("HIGGSTAG {:08X} '{}': REMOVED-WHILE-HELD (higgsTagWhileHeld 1) HIGGS's dropped-object tag from {} let-go body/bodies "
                             "({}) while a hand still holds another of her bodies - {:.1f} s after the drop, at rest {:.1f} s ({}); {} marked "
                             "body/bodies in a hand kept their mark", id, w.name, removed, where, now - w.droppedAt, now - w.restSince,
                             standing ? "on her feet" : fmt::format("ragdolled, tagged body {:.0f} u/s", fastest), keptHeld);
            else if (removed)
                logger::info("HIGGSTAG {:08X} '{}': REMOVED HIGGS's stale dropped-object tag from {} body/bodies ({}) - {:.1f} s after the drop, "
                             "at rest {:.1f} s ({}) - fast unnamed contacts can no longer damage her", id, w.name, removed, where,
                             now - w.droppedAt, now - w.restSince, standing ? "on her feet" : fmt::format("ragdolled, tagged body {:.0f} u/s", fastest));
            if (noListener)
                logger::warn("HIGGSTAG {:08X} '{}': {} tagged body/bodies carry NO HIGGS dropped-object listener PPB can recognise - LEFT "
                             "ALONE (removing the property alone would hide the listener from HIGGS's own cleanup). HIGGS build changed?",
                             id, w.name, noListener);
            if (keptHeld) {
                w.restSince = -1.f;
                ++it;
                continue;
            }
            it = g_watch.erase(it);
        }
    }

    void ClearOnLoad()
    {
        g_watch.clear();
        g_nextScan = 0.f;
    }
}
