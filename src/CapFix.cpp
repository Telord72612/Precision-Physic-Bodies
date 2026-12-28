// CapFix.cpp - writes the capsules of an NPC: size, shape and body measurements (reScale, reShape)
#include "PCH.h"
#include "SceneGate.h"
#include "TestSeq.h"
#include "CapFix.h"
#include "NodeMemo.h"
#include "HandBox.h"   // HandBox::IsSceneSuspended — the proven ostim_start/end flag
#include "Tuning.h"    // ObjectHold::CapFixGen/CapFixSlot/CapFixChildSlot/CapFixSet/CapAutoFitEnabled/CapMirrorLEnabled
#include "PivFix.h"    // ObjectHold::PivReadJointLocal — the joint-ball reader for the capsule auto-fit
#include "Interop.h"   // Interop::IsActorGrabbedByPlayer — the auto-fit grab gate (2026-07-07)
#include "SKEE.h"
#include "HiggsInterface.h"  // GetWeaponRigidBody — WeaponSegmentU (touch API, 2026-07-30)
#include "NpcFingerTest.h"   // NpcFinger::UpdateMeshMarkers — the Route B band markers (2026-07-18)
#include "DismemberGuard.h"
#include "breast/Softbody.h"
#include "PpbApi.h"       // CopyContacts — the Brace reads the touch snapshot  // IsExcluded — the dead/dismembered latch gate (2026-07-28)
#include "WeaponSwing.h"
#include "CapsuleDescriptor.h"
#include "DressGate.h"
#include "DecalGuard.h"

#include "butt/HavokButt.h"
#include "LeHead.h"
#include "BodyDiskCore.h"
#include "WcEpFit.h"
#include "pelvis/HoleRule.h"
#include "pelvis/HoodRule.h"
#include "pelvis/HavokPelvis.h"
#include "pelvis/OrificeSkin.h"
#include "breast/OwnSkin.h"
#include "RmTag.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <unordered_map>
#include <unordered_set>   // ActorCarriesBake male-refusal receipt (one line per actor)
#include <atomic>
#include <functional>
#include "GameFile.h"
#include <type_traits>
#include <mutex>
#include <xmmintrin.h>   // _mm_store_ps
#include "RE/H/hkaRagdollInstance.h"
#include "RE/H/hkaSkeleton.h"
#include "RigWorld.h"
#include "EpochRule.h"
#include "V8Rule.h"
#include "PelvisFollowRule.h"
#include "BodyFollowRule.h"
#include "DiskReuseRule.h"
#include "DiskWork.h"
#include "PerfSys.h"
#include "YoungRace.h"

namespace logger = SKSE::log;

// ============================================================================
//  CapFix — the live capsule editor. RE:: types only (no Havok SDK in this TU).
//  Units: Havok stores positions in metres (1 Skyrim unit = 0.0142875 m). All
//  logged positions/lengths are converted to SKYRIM UNITS for readability.
// ============================================================================
namespace {

    constexpr float kHavokToSkyrim = 1.0f / 0.0142875f;   // havok m -> skyrim u
    constexpr float kSkyrimToHavok = 0.0142875f;          // skyrim u -> havok m

    // ---- node lookup --------------------------------------------------------
    RE::NiAVObject* FindNode(RE::Actor* actor, const char* name) {
        if (!actor || !name) return nullptr;
        auto* root = actor->Get3D();
        if (!root) return nullptr;
        return root->GetObjectByName(RE::BSFixedString(name));
    }

    static bool NodeHasBody(RE::NiAVObject* n) {
        if (!n) return false;
        auto* co = n->collisionObject.get();
        if (!co) return false;
        auto* body = static_cast<RE::bhkCollisionObject*>(co)->GetRigidBody();
        return body && body->GetRigidBody();
    }

    static std::string BoneRole(const char* name) {
        std::string s(name ? name : "");
        const auto br = s.find_last_of('[');
        if (br != std::string::npos) s.erase(br);
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
        return s;
    }

    struct RoleMap {
        const void* root = nullptr;
        std::unordered_map<std::string, std::string> byRole;
        bool built = false;
        std::uint64_t epoch = 0;
    };
    std::unordered_map<std::uint32_t, RoleMap> g_roleMap;
    std::mutex g_roleMx;

    RE::NiAVObject* FindBodyNodeImpl(RE::Actor* actor, const char* name) {
        auto* exact = FindNode(actor, name);
        if (NodeHasBody(exact)) return exact;
        if (!actor || !name) return exact;
        auto* root = actor->Get3D();
        if (!root) return exact;
        const std::uint64_t rmEp = PpbEpoch::Of(actor->GetFormID(), root, nullptr, "CapFix's role map");

        std::lock_guard<std::mutex> g(g_roleMx);
        if (g_roleMap.size() > 64) g_roleMap.clear();
        auto& rm = g_roleMap[actor->GetFormID()];
        if (rm.built && EpochRule::CaughtNote(rm.root == static_cast<const void*>(root), rm.epoch, rmEp))
            PpbEpoch::Caught("CapFix's role map", actor->GetFormID(), root, rm.epoch, rmEp);
        if (!rm.built || rm.root != static_cast<const void*>(root) || rm.epoch != rmEp) {
            rm.root = static_cast<const void*>(root);
            rm.epoch = rmEp;
            rm.byRole.clear();
            rm.built = true;
            std::unordered_map<std::string, int> seen;
            std::vector<RE::NiAVObject*> stack;
            stack.push_back(root);
            while (!stack.empty()) {
                auto* cur = stack.back();
                stack.pop_back();
                if (!cur) continue;
                if (NodeHasBody(cur)) {
                    const std::string r = BoneRole(cur->name.c_str());

                    if (++seen[r] == 1) rm.byRole[r] = std::string(cur->name.c_str());
                    else                rm.byRole.erase(r);
                }
                if (auto* nd = cur->AsNode())
                    for (auto& ch : nd->children)
                        if (ch) stack.push_back(ch.get());
            }
        }
        auto it = rm.byRole.find(BoneRole(name));
        if (it == rm.byRole.end()) return exact;
        auto* alt = FindNode(actor, it->second.c_str());
        return NodeHasBody(alt) ? alt : exact;
    }
}

namespace WcBody { bool PostFitJob(std::function<void()> a_job, std::function<void()> a_onFault); }

namespace GrabDiag {

    // Upper bound on bhkListShape children we will drill into. Raised from a hardcoded 8 (2026-07-08):
    // the wave-2 torso bake gives COM 21 children (spine0/1/2 get 11 each), so the old `n > 8` plausibility
    // gate would have silently SKIPPED the whole COM list — mains included. 24 leaves headroom and stays
    // far below Havok's own caps (hkpListShape::kMaxChildrenForSPUMidPhase = 252).
    // 2026-08-22: the male SCULPT nif grows COM to 38 (10 buried spares + the ButtCheekR landmark
    // probe), head 35, spine2 25, spine1 14, spine0 13. 44 clears the largest target with headroom
    // and stays far below hkpListShape::kMaxChildrenForSPUMidPhase (252). ⚠ This constant also
    // SIZES wroteChild/wa/wb/wr below — the mirror replay loops it, so it must never shrink under
    // any live child count.
    static constexpr int kMaxListChildren = 48;

    // ---- slot tables (file-scope: the gen sweep, the list path and the L mirror all use them) ----
    static constexpr const char* kSlotNode[12] = {
        "NPC R Hand [RHnd]", "NPC R Forearm [RLar]", "NPC R UpperArm [RUar]", "NPC Head [Head]",
        "NPC Spine [Spn0]", "NPC Spine1 [Spn1]", "NPC Spine2 [Spn2]", "NPC Neck [Neck]",
        "NPC R Thigh [RThg]", "NPC R Calf [RClf]", "NPC R Foot [Rft ]", "NPC COM [COM ]",
    };
    static constexpr const char* kSlotName[12] = { "hand", "forearm", "upperarm", "head",
        "spine0", "spine1", "spine2", "neck", "thighR", "calfR", "footR", "com" };
    // LEFT twins (2026-07-07 live mirror; names verified in the deployed NIF — "Lft " keeps the
    // trailing space like "Rft "). Center slots (head/spine0-2/neck/com) have no twin -> nullptr.
    static constexpr const char* kSlotNodeL[12] = {
        "NPC L Hand [LHnd]", "NPC L Forearm [LLar]", "NPC L UpperArm [LUar]", nullptr,
        nullptr, nullptr, nullptr, nullptr,
        "NPC L Thigh [LThg]", "NPC L Calf [LClf]", "NPC L Foot [Lft ]", nullptr,
    };

    // Shared accessor: a named node's live collision capsule (null if absent / not a capsule).
    static RE::hkpCapsuleShape* GetNodeCapsule(RE::Actor* actor, const char* nodeName, int* typeOut = nullptr)
    {
        auto* hn = FindBodyNodeImpl(actor, nodeName);
        if (!hn) return nullptr;
        auto* colObj = hn->collisionObject.get();
        if (!colObj) return nullptr;
        auto* body = static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody();
        auto* hkp  = body ? body->GetRigidBody() : nullptr;
        auto* col  = hkp ? hkp->GetCollidableRW() : nullptr;
        const RE::hkpShape* shape = col ? col->shape : nullptr;
        if (!shape) return nullptr;
        if (typeOut) *typeOut = static_cast<int>(shape->type);
        if (shape->type != RE::hkpShapeType::kCapsule) return nullptr;
        return const_cast<RE::hkpCapsuleShape*>(static_cast<const RE::hkpCapsuleShape*>(shape));
    }

    static RE::TESFaction* ExcitementFaction()
    {
        static RE::TESFaction* s_f = nullptr;
        static bool s_tried = false;
        if (!s_tried) {
            s_tried = true;
            s_f = RE::TESForm::LookupByEditorID<RE::TESFaction>("OStimExcitementFaction");
            logger::info("BUMPER scene gate: faction 'OStimExcitementFaction' {} — gate {}",
                         s_f ? "FOUND" : "ABSENT", s_f ? "live" : "INERT (no OStim: bumper never gated)");
        }
        return s_f;
    }

    // Rank = excitement 0..100. <0 means "not in the faction" = not in a scene.
    static int ExcitementOf(RE::Actor* a)
    {
        auto* f = ExcitementFaction();
        if (!a || !f) return -1;
        return a->GetFactionRank(f, a->IsPlayerRef());
    }

    // Per-actor, throttled: GetFactionRank walks the faction list, so it is not a per-frame read.
    // ── FORCE KEYFRAME (knob forceKeyframe) — DIAGNOSTIC ────────────────────────────────
    // Sets every one of the actor's ragdoll bodies to MOTION_KEYFRAMED (4) while the knob is on,
    // and back to MOTION_DYNAMIC (1) on the falling edge. Reuses the same body walk as the scene
    // gate (kSlotNode + left twins + CharacterBumper) under the world write lock.
    // ⛔ WE TRACK OUR OWN PER-ACTOR STATE rather than reading the motion type back. A live dynamic
    // body reports 2 (sphere inertia) or 3 (box inertia), NEVER 1, so a `curMt == 1` state compare
    // can never pass and would re-issue the write every tick — that is exactly the shipped 2.1.1
    // SCENEPHYS storm (report 31 §14). Edge-triggered on our own bool: no storm possible.
    static void ForceKeyframeGate(RE::Actor* actor, std::uint32_t id)
    {
        static std::unordered_map<std::uint32_t, bool> s_kf;   // true = WE keyframed this actor
        const bool want = ObjectHold::ForceKeyframe() > 0.5f;
        auto it = s_kf.find(id);
        const bool have = (it != s_kf.end()) && it->second;
        if (want == have) return;                              // edge-triggered — nothing to do
        if (s_kf.size() > 512) s_kf.clear();
        const std::uint8_t wantMt = want ? 4u : 1u;
        int changed = 0;
        auto setBody = [&](const char* nodeName) {
            if (!nodeName) return;
            auto* hn = FindNode(actor, nodeName);
            auto* colObj = hn ? hn->collisionObject.get() : nullptr;
            if (!colObj) return;
            auto* rb  = static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody();
            auto* hkb = rb ? rb->GetRigidBody() : nullptr;
            auto* cb  = hkb ? hkb->GetCollidableRW() : nullptr;
            if (!cb || !cb->broadPhaseHandle.id) return;        // not in a world -> skip
            NpcFinger::SetBodyMotionType(hn, wantMt);
            ++changed;
        };
        {
            auto* cell   = actor->GetParentCell();
            auto* bworld = cell ? cell->GetbhkWorld() : nullptr;
            RE::BSReadWriteLock* wl = bworld ? std::addressof(bworld->worldLock) : nullptr;
            if (wl) wl->LockForWrite();
            for (int sl = 0; sl < 12; ++sl) { setBody(kSlotNode[sl]); setBody(kSlotNodeL[sl]); }
            setBody("CharacterBumper");
            if (wl) wl->UnlockForWrite();
        }
        s_kf[id] = want;
        logger::info("FORCEKF {:08X} -> {} on {} bodies. Keyframed = NOT SOLVED (infinite mass, no "
                     "gravity, no contacts). If the shake stops here it is made in the physics solve; "
                     "if it survives, the pose handed to the solve already shakes.",
                     id, want ? "KEYFRAMED" : "DYNAMIC (restored)", changed);
    }

    void SceneCollisionGate(RE::Actor* actor, std::uint32_t id)
    {
        if (!ObjectHold::BumperSceneOff()) return;
        struct Cached { std::uint64_t ms; bool off; };
        static std::unordered_map<std::uint32_t, Cached> s_state;
        const auto nowMs = (std::uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now().time_since_epoch()).count();
        auto it = s_state.find(id);
        const bool due = (it == s_state.end() || nowMs - it->second.ms > 500);
        if (!due) return;
        if (s_state.size() > 512) s_state.clear();

        // ★ 2026-08-23 CORRECTED: excitement alone did NOT work. The faction resolves, but no
        // driven actor ever read a rank at/above the threshold, so the gate never armed — proven
        // by eye (the bumper never went green) and by the total absence of a state-change receipt.
        // The first "success" was a scene on a TABLE, i.e. the ENGINE's furniture path removing
        // the bumper for us; on the floor the noise would have come straight back.
        // PPB already had the right signal all along: the ostim_start / ostim_end mod events that
        // drive hand suspension (main.cpp SceneEventSink), verified firing for the very floor
        // scene that disproved the faction. Use that as the primary and keep excitement as a
        // secondary, because the RANK DECAYS — which covers the post-scene settle the event's
        // hard end edge does not.
        const bool inScene = HandBox::IsSceneSuspended();
        const int  excite  = ExcitementOf(actor);
        const bool want    = inScene ||
                             (excite >= (int)(ObjectHold::BumperSceneExcite() + 0.5f));
        // ★ 2026-08-23: report the RANK ITSELF, once per actor per distinct value. Without this
        // a gate that never arms is indistinguishable from a gate that never ran — the first
        // OStim test read silent and the silence turned out to be the engine's FURNITURE path
        // (a table scene) rather than this gate. An explicit number ends that ambiguity.
        {
            static std::unordered_map<std::uint32_t, int> s_seen;
            if (s_seen.size() > 512) s_seen.clear();
            auto sit = s_seen.find(id);
            if (sit == s_seen.end() || sit->second != excite) {
                s_seen[id] = excite;
                logger::info("BUMPER {:08X} scene={} excitement={} (threshold {}) -> collision {}",
                             id, inScene ? 1 : 0, excite,
                             (int)(ObjectHold::BumperSceneExcite() + 0.5f), want ? "OFF" : "ON");
            }
        }

        const int mode = (int)(ObjectHold::SceneModeSel() + 0.5f);
        int changed = 0;
        auto setBody = [&](const char* nodeName) {
            if (!nodeName) return;
            auto* hn = FindNode(actor, nodeName);
            auto* colObj = hn ? hn->collisionObject.get() : nullptr;
            if (!colObj) return;
            if (mode == 2) {                       // keyframe / restore-dynamic
                // ★ 2026-08-25: guard the WORLD. SetMotionType walks into the body's world; at
                // scene end the 3D can be mid-rebuild and that pointer is null, which is the
                // `mov rcx, [rax+0x58]` fault. A body not in a world needs no change anyway.
                auto* rb  = static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody();
                auto* hkb = rb ? rb->GetRigidBody() : nullptr;
                auto* cb  = hkb ? hkb->GetCollidableRW() : nullptr;
                if (!cb || !cb->broadPhaseHandle.id) return;
                // ★ STATE COMPARE (2026-08-25). Mode 1 has always compared before writing; mode 2
                // did not, so every baked actor in the cell was taking 19 redundant
                // SetMotionType calls twice a second, forever — each of which is a real engine
                // call that also rewrites activation and the collision filter. Read first.
                // Motion type lives at hkpMotion +0x00 (the byte the engine's own accessor reads);
                // 1 = MOTION_DYNAMIC, 4 = MOTION_KEYFRAMED.
                const std::uint8_t wantMt = want ? 4u : 1u;
                const std::uint8_t curMt  = hkb->motion.type.underlying();
                if (curMt == wantMt) return;              // already there — nothing to do
                NpcFinger::SetBodyMotionType(hn, wantMt);
                ++changed;
                return;
            }
            auto* body = static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody();
            auto* hkp  = body ? body->GetRigidBody() : nullptr;
            auto* col  = hkp ? hkp->GetCollidableRW() : nullptr;
            if (!col) return;
            std::uint32_t& filt = col->broadPhaseHandle.collisionFilterInfo.filter;
            const bool isOff = (filt & 0x4000u) != 0;
            if (want == isOff) return;
            if (want) filt |= 0x4000u; else filt &= ~0x4000u;
            ++changed;
        };
        // One lock for the whole sweep, the PLANCK idiom (it wraps AddRagdollToWorld +
        // ModifyConstraints in a single BSWriteLocker). Cheap: this runs at most twice a second
        // per actor and only does work on a state change.
        {
            auto* cell   = actor->GetParentCell();
            auto* bworld = cell ? cell->GetbhkWorld() : nullptr;
            RE::BSReadWriteLock* wl = bworld ? std::addressof(bworld->worldLock) : nullptr;
            if (wl) wl->LockForWrite();
            for (int sl = 0; sl < 12; ++sl) { setBody(kSlotNode[sl]); setBody(kSlotNodeL[sl]); }
            setBody("CharacterBumper");
            if (wl) wl->UnlockForWrite();
        }
        if (changed)
            logger::info("SCENEPHYS {:08X} mode {} -> {} on {} bodies (scene {} / excitement {})",
                         id, mode,
                         mode == 2 ? (want ? "KEYFRAMED (no solve, infinite mass, still collides; drive still LAGS)"
                                           : "DYNAMIC (restored)")
                                   : (want ? "collision OFF" : "collision ON"),
                         changed, inScene ? 1 : 0, excite);
        s_state[id] = { nowMs, want };
    }

    struct BraceState {
        int    slot     = -1;    // armed slot, -1 = none
        double lastQual = 0.0;   // last time a qualifying contact was seen
        double armedAt  = 0.0;
    };
    static std::unordered_map<std::uint32_t, BraceState> s_brace;

    // Set/restore one node's motion under the world lock, with the broadphase guard and state
    // compare. Returns true if the write happened. `zeroVel` clears both velocities (release).
    static bool BraceSetMotion(RE::Actor* actor, const char* nodeName, bool keyframe, bool zeroVel)
    {
        auto* hn = FindNode(actor, nodeName);
        auto* colObj = hn ? hn->collisionObject.get() : nullptr;
        if (!colObj) return false;
        auto* rb  = static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody();
        auto* hkb = rb ? rb->GetRigidBody() : nullptr;
        auto* cb  = hkb ? hkb->GetCollidableRW() : nullptr;
        if (!cb || !cb->broadPhaseHandle.id) return false;      // not in a world -> nothing to do

        const std::uint8_t wantMt = keyframe ? 4u : 1u;         // 4 KEYFRAMED / 1 DYNAMIC
        if (hkb->motion.type.underlying() == wantMt) return false;

        auto* cell   = actor->GetParentCell();
        auto* bworld = cell ? cell->GetbhkWorld() : nullptr;
        RE::BSReadWriteLock* wl = bworld ? std::addressof(bworld->worldLock) : nullptr;
        if (wl) wl->LockForWrite();
        NpcFinger::SetBodyMotionType(hn, wantMt);
        if (zeroVel) {
            hkb->motion.linearVelocity.quad  = _mm_setzero_ps();
            hkb->motion.angularVelocity.quad = _mm_setzero_ps();
        }
        if (wl) wl->UnlockForWrite();
        return true;
    }

    static void BraceRelease(RE::Actor* actor, std::uint32_t id, BraceState& b, const char* why,
                             double nowS)
    {
        if (b.slot < 0) return;
        const char* node = kSlotNode[b.slot];
        BraceSetMotion(actor, node, false, true);               // DYNAMIC + velocities zeroed
        logger::info("BRACE {:08X} released {} after {:.1f}s ({})",
                     id, kSlotName[b.slot], nowS - b.armedAt, why);
        b = BraceState{};
    }

    // ════════════════════════════════════════════════════════════════════════════════════
    //  PUSH-DISPLACEMENT READER (2026-08-29, PushWalk v3) — per trunk slot, the horizontal
    //  vector from the XP32 node's animated position to the rigid body's actual position:
    //  the direction the player's push physically moved the bone. PushWalk retreats along it.
    //  ⚠ A BRACED (keyframed) bone does not displace — that is the brace's whole job — so the
    //  consumer picks the displaced-most trunk bone and falls back to the player vector when
    //  everything is pinned. Updated per drive, gated on the pushStep knob; ~5 node reads.
    // ════════════════════════════════════════════════════════════════════════════════════
    // v3.1: raw + LEARNED BASELINE. Doc 25 §8.3: the body rests at a constant offset from its
    // node (trunk capsules sit FORWARD of the spine nodes), so the raw gap is anatomy, not push
    // — raw-only made her retreat toward her own front, i.e. AT the player. The baseline is a
    // slow EMA updated only near rest (|raw-base| < 1u), so a sustained push cannot absorb into
    // it; displacement = raw - baseline. Warmup 90 samples (~1s) before the accessor trusts it.
    struct PushDisp { float dx, dy; float baseDx, baseDy; int samples; };
    static std::unordered_map<std::uint64_t, PushDisp> s_pushDisp;   // key = (id<<8)|slot
    static std::mutex s_pushDispMx;

    static void PushDisplacementTick(RE::Actor* actor, std::uint32_t id)
    {
        if (!ObjectHold::PushStepEnabled()) return;
        static constexpr int kSlots[5] = { 4, 5, 6, 11, 8 };   // spine0/1/2, com, thighR
        for (int k = 0; k < 5; ++k) {
            const int sl = kSlots[k];
            auto* hn = FindNode(actor, kSlotNode[sl]);
            auto* colObj = hn ? hn->collisionObject.get() : nullptr;
            if (!colObj) continue;
            auto* rb  = static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody();
            auto* hkb = rb ? rb->GetRigidBody() : nullptr;
            if (!hkb) continue;
            const auto& t = hkb->motion.motionState.transform.translation;
            const float bx = t.quad.m128_f32[0] * kHavokToSkyrim;
            const float by = t.quad.m128_f32[1] * kHavokToSkyrim;
            const float dx = bx - hn->world.translate.x;
            const float dy = by - hn->world.translate.y;
            std::scoped_lock lk(s_pushDispMx);
            if (s_pushDisp.size() > 512) s_pushDisp.clear();
            auto& d = s_pushDisp[(std::uint64_t(id) << 8) | (unsigned)sl];
            d.dx = dx; d.dy = dy;
            const float rx = dx - d.baseDx, ry = dy - d.baseDy;
            if (d.samples < 90 || (rx * rx + ry * ry) < 1.0f) {   // learn at rest, hold under push
                d.baseDx += 0.02f * (dx - d.baseDx);
                d.baseDy += 0.02f * (dy - d.baseDy);
                if (d.samples < 1000) ++d.samples;
            }
        }
    }

    void BraceTick(RE::Actor* actor, std::uint32_t id)
    {
        {   // knob receipt, once per state change
            static int s_last = -1;
            const int en = ObjectHold::BraceEnabled() ? 1 : 0;
            if (en != s_last) {
                s_last = en;
                logger::info("BRACE knob -> {} (brace {})", en ? "ARMED" : "off", en);
            }
        }
        const double nowS = std::chrono::duration_cast<std::chrono::duration<double>>(
                                std::chrono::steady_clock::now().time_since_epoch()).count();
        if (s_brace.size() > 512) s_brace.clear();
        auto& b = s_brace[id];

        if (!ObjectHold::BraceEnabled()) { BraceRelease(actor, id, b, "knob off", nowS); return; }
        if (SceneGate::ActorStandsDown(actor)) { BraceRelease(actor, id, b, "scene running", nowS); return; }
        if (Interop::IsActorGrabbedByPlayer(actor)) {
            if (b.slot >= 0)
                logger::info("BRACE {:08X} STAND-DOWN: HIGGS is holding this actor (Report 18 §5)", id);
            BraceRelease(actor, id, b, "HIGGS grab", nowS);
            return;
        }

        // Deepest hand-class contact on a TRUNK slot of THIS actor, at braceDepthU or deeper.
        // ⛔ ARM ON CONTACT, NOT PENETRATION (fixed 2026-08-29 after the first VR test). The v0
        // gate required distU < -0.3 (genuinely inside). Measured: a real trunk press reads
        // d = +0.3..+1.2u, because the DYNAMIC capsule YIELDS away from the hand and keeps the
        // separation near zero — the flimsiness the brace exists to cure is what kept it from
        // ever arming. Touching the trunk is the trigger; the brace then makes depth possible.
        PPBAPI::PpbTouchContact c[32];
        const int n = PpbApi::CopyContacts(c, 32);
        const float nearU = ObjectHold::BraceNearU();           // arm when distU <= this
        int   bestSlot = -1; float bestD = -1e9f; float bestDist = 0.f; const char* bestPart = "";
        for (int i = 0; i < n; ++i) {
            if (c[i].actorFormId != id) continue;
            if (c[i].sourceKind > 3) continue;                  // finger/palm/fist/hand only
            if (c[i].distU > nearU) continue;                   // touching / pressed / inside
            const bool trunk = c[i].slot == 4 || c[i].slot == 5 || c[i].slot == 6 || c[i].slot == 11;
            if (!trunk) continue;
            const float d = nearU - c[i].distU;                 // closer/deeper ranks higher
            if (d > bestD) { bestD = d; bestSlot = c[i].slot; bestDist = c[i].distU; bestPart = c[i].bodyPart; }
        }

        // ── WHY-NOT RECEIPT (2026-08-29): the first two VR tests produced silent no-fires and
        // the log could not say which condition ate the contact. While ANY hand-class contact
        // exists on this actor but no arm happens, print a 2s-throttled digest of what the scan
        // actually saw. A guard that can veto a feature must say so. (Same lesson, third time.)
        if (bestSlot < 0) {
            int nAct = 0, nHand = 0, nTrunk = 0; float minD = 1e9f; int seenSlot = -1;
            for (int i = 0; i < n; ++i) {
                if (c[i].actorFormId != id) continue;
                ++nAct;
                if (c[i].sourceKind > 3) continue;
                ++nHand;
                if (c[i].distU < minD) { minD = c[i].distU; seenSlot = c[i].slot; }
                if (c[i].slot == 4 || c[i].slot == 5 || c[i].slot == 6 || c[i].slot == 11) ++nTrunk;
            }
            if (nHand > 0) {
                static std::unordered_map<std::uint32_t, double> s_whyLast;
                if (s_whyLast.size() > 512) s_whyLast.clear();
                double& last = s_whyLast[id];
                if (nowS - last > 2.0) {
                    last = nowS;
                    logger::info("BRACE {:08X} scan, NO ARM: snapshot={} thisActor={} handClass={} "
                                 "trunkSlots={} closest d={:+.2f}u on slot {} (nearU {:.2f})",
                                 id, n, nAct, nHand, nTrunk,
                                 minD < 1e8f ? minD : 99.f, seenSlot, nearU);
                }
            }
        }

        if (bestSlot >= 0) {
            b.lastQual = nowS;
            if (b.slot != bestSlot) {
                BraceRelease(actor, id, b, "brace moved to another slot", nowS);
                b.slot = bestSlot; b.armedAt = nowS;
                BraceSetMotion(actor, kSlotNode[bestSlot], true, false);
                logger::info("BRACE {:08X} ARMED {} — '{}' at d={:.2f}u; bone is now "
                             "INFINITE MASS (keyframed), rest of the body stays dynamic",
                             id, kSlotName[bestSlot], bestPart, bestDist);
            } else {
                // re-assert: PLANCK restores DYNAMIC on every ragdoll re-add. State compare
                // inside makes this free when nothing changed.
                BraceSetMotion(actor, kSlotNode[b.slot], true, false);
            }
        } else if (b.slot >= 0 && nowS - b.lastQual > ObjectHold::BraceHoldS()) {
            BraceRelease(actor, id, b, "contact released", nowS);
        } else if (b.slot >= 0) {
            BraceSetMotion(actor, kSlotNode[b.slot], true, false);   // hold through the hysteresis gap
        }
    }

    // Same chain from an ALREADY-RESOLVED node (no name search, no string interning) — the per-frame
    // finger writer calls this 8x/frame/actor. NEVER allocates.
    static RE::hkpCapsuleShape* GetCapsuleOnNode(RE::NiAVObject* node)
    {
        if (!node) return nullptr;
        auto* colObj = node->collisionObject.get();
        if (!colObj) return nullptr;
        auto* body = static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody();
        auto* hkp  = body ? body->GetRigidBody() : nullptr;
        auto* col  = hkp ? hkp->GetCollidableRW() : nullptr;
        const RE::hkpShape* shape = col ? col->shape : nullptr;
        if (!shape || shape->type != RE::hkpShapeType::kCapsule) return nullptr;
        return const_cast<RE::hkpCapsuleShape*>(static_cast<const RE::hkpCapsuleShape*>(shape));
    }

    // Same chain, list-shape variant (null if absent / not a bhkListShape). NEVER allocates.
    static RE::hkpListShape* GetNodeListShape(RE::Actor* actor, const char* nodeName)
    {
        auto* hn = FindBodyNodeImpl(actor, nodeName);
        if (!hn) return nullptr;
        auto* colObj = hn->collisionObject.get();
        if (!colObj) return nullptr;
        auto* body = static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody();
        auto* hkp  = body ? body->GetRigidBody() : nullptr;
        auto* col  = hkp ? hkp->GetCollidableRW() : nullptr;
        const RE::hkpShape* shape = col ? col->shape : nullptr;
        if (!shape || shape->type != RE::hkpShapeType::kList) return nullptr;
        return const_cast<RE::hkpListShape*>(static_cast<const RE::hkpListShape*>(shape));
    }

    // Raw hkpRigidBody for a slot — the reverse-lookup source for ENGINE-TRUTH contacts.
    // Havok's own contact events identify the colliding bodies by POINTER and hand us the exact
    // list-child shape key, so a weapon hit needs no geometric reconstruction; the main thread
    // just has to map those pointers back to (actor, slot, side). Same walk as GetNodeCapsule,
    // stopping one step earlier. NEVER allocates.
    constexpr float kSkyrimToHavokCF = 0.0142875f;

    // ★ v9.7 KNOCKDOWN SETTLE (2026-08-30, "straight to the ceiling with a sword"). When an
    // actor is knocked down with the player's blade/hand DEEP INSIDE her (a sword measured
    // -2.48u into the chest), her bodies go dynamic while massively overlapping an infinite-mass
    // object; the solver's separation impulse launches her. For a short window after the
    // knockdown we cap every body's speed, so the overlap resolves as a collapse instead of a
    // catapult. Same world-lock + raw-motion idiom the Brace's velocity zeroing already uses.
    int ClampRagdollSpeed(RE::Actor* actor, float maxU)
    {
        if (!actor || maxU <= 0.f) return 0;
        auto* cell   = actor->GetParentCell();
        auto* bworld = cell ? cell->GetbhkWorld() : nullptr;
        RE::BSReadWriteLock* wl = bworld ? std::addressof(bworld->worldLock) : nullptr;
        const float maxH  = maxU * kSkyrimToHavokCF;      // game u/s -> havok m/s
        const float maxH2 = maxH * maxH;
        int clamped = 0;
        if (wl) wl->LockForWrite();
        for (int slot = 0; slot < 12; ++slot) {
            for (int side = 0; side < 2; ++side) {
                auto* hkb = static_cast<RE::hkpRigidBody*>(SlotBodyRaw(actor, slot, side != 0));
                if (!hkb) continue;
                alignas(16) float v[4];
                _mm_store_ps(v, hkb->motion.linearVelocity.quad);
                const float m2 = v[0]*v[0] + v[1]*v[1] + v[2]*v[2];
                if (m2 > maxH2 && m2 > 1e-9f) {
                    const float k = maxH / std::sqrt(m2);
                    v[0] *= k; v[1] *= k; v[2] *= k;
                    hkb->motion.linearVelocity.quad = _mm_load_ps(v);
                    ++clamped;
                }
                alignas(16) float w[4];
                _mm_store_ps(w, hkb->motion.angularVelocity.quad);
                const float w2 = w[0]*w[0] + w[1]*w[1] + w[2]*w[2];
                if (w2 > 400.f) {                        // ~20 rad/s, a violent spin
                    const float k = 20.f / std::sqrt(w2);
                    w[0] *= k; w[1] *= k; w[2] *= k;
                    hkb->motion.angularVelocity.quad = _mm_load_ps(w);
                }
            }
        }
        if (wl) wl->UnlockForWrite();
        return clamped;
    }

    void* SlotBodyRaw(RE::Actor* actor, int slot, bool left)
    {
        if (!actor || slot < 0 || slot >= 12) return nullptr;
        const char* node = left ? kSlotNodeL[slot] : kSlotNode[slot];
        if (!node) return nullptr;                       // centre slots have no left twin
        auto* hn = FindNode(actor, node);
        if (!hn) return nullptr;
        auto* colObj = hn->collisionObject.get();
        if (!colObj) return nullptr;
        auto* body = static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody();
        return body ? body->GetRigidBody() : nullptr;
    }

    const char* SlotNodeName(int slot, bool left)
    {
        if (slot < 0 || slot >= 12) return nullptr;
        return left ? kSlotNodeL[slot] : kSlotNode[slot];
    }

    // Raw capsule float write (endpoints/radius in GAME units — converted here). Pure float edits,
    // the proven-safe class; shape TYPE is never touched.
    // ── BODY MATERIAL STAMP (2026-07-18, the "ground-hitting noise" fix — scope: every capsule
    // CapFix resolves. 2026-08-23 V2.0: that is now ALL driven bodies, both sexes — males joined
    // at maleGeometry 1 (ActorCarriesBake) and the beast-head early return stamps before exiting.
    // Garment/wig/tail/GEN rigs are stamped separately at creation via npcGarmentMat.) ──
    // The engine plays contact sounds via a material-PAIR BGSImpactDataSet lookup on the two bhk
    // wrapper materialIds (NpcFingerTest.cpp:215 — the garment fix proved the mechanism in-game).
    // NIF-loaded capsules carry MaterialSkin -> the body-fall dirt THUD on every touch, absurd now
    // that ragdolls are always on. Offsets byte-validated in the Port structs: hkpShape userData
    // @0x10 -> bhk wrapper, wrapper materialId @0x20. npcBodyMat selector matches npcGarmentMat
    // (0 = leave the NIF material / skin, 1 cloth, 2 snow, 3 grass DEFAULT, 4 none).
    // ── TRUE SILENCE MODES 5 and 6 (2026-08-23, user directive) ────────────────────────────
    // Modes 1-4 all pick an entry in somebody else's impact table: grass/snow have NULL own sets,
    // so the pair falls through to the OTHER material's set and plays ITS soft entry. That is a
    // QUIETER SOUND, not silence, and it is only guaranteed when the other side is skin — two PPB
    // capsules touching each other (NPC-vs-NPC) is both-sides-null and was never tested.
    // The engine's whole sound path is one chain:
    //     hkpShape +0x10 -> bhk wrapper -> +0x20 -> materialId -> BGSMaterialType.HavokImpactDataSet
    // Break any link and there is nothing to play, for ANY pair, with no dependence on PLANCK's
    // ragdollSoundVel or on which material the other body carries. Two ways, both here to be A/B'd:
    //   5 = UNKNOWN HASH  — a materialId no impact set contains, so neither direction resolves.
    //                       No null pointers anywhere; the safer of the two.
    //   6 = NULL USERDATA — clear the wrapper pointer itself; the engine cannot reach a material
    //                       at all. Absolute, but it relies on the engine null-checking that read.
    //                       If mode 6 CTDs on first contact, that is the answer: use 5.
    // Whichever proves truly silent in VR becomes the permanent shipped default.
    constexpr std::uint32_t kPpbSilentMat = 0x50504231u;   // "PPB1" — matches no BGSMaterialType
    static void StampBodyMaterial(RE::hkpCapsuleShape* cap)
    {
        if (!cap) return;
        const int mode = static_cast<int>(ObjectHold::NpcBodyMat() + 0.5f);
        if (mode == 0) return;                 // skin/NIF — leave untouched
        void** wrapSlot = reinterpret_cast<void**>(reinterpret_cast<std::uint8_t*>(cap) + 0x10);
        if (mode == 6) {                       // sever the chain at the shape
            if (*wrapSlot) *wrapSlot = nullptr;
            return;
        }
        std::uint32_t mat;
        switch (mode) {
        case 1:  mat = 0xE4D39CA3u;   break;   // MaterialCloth
        case 2:  mat = 0x17C77AAFu;   break;   // MaterialSnow
        case 4:  mat = 0u;            break;   // none
        case 5:  mat = kPpbSilentMat; break;   // unknown hash — no set contains it
        default: mat = 0x6E2F68EEu;   break;   // MaterialGrass (direction-proof NEAR-silent)
        }
        void* wrap = *wrapSlot;
        if (!wrap) return;
        auto* mid = reinterpret_cast<std::uint32_t*>(reinterpret_cast<std::uint8_t*>(wrap) + 0x20);
        if (*mid != mat) *mid = mat;
    }

    static void WriteCapsule(RE::hkpCapsuleShape* cap, const float a[3], const float b[3], float r)
    {
        StampBodyMaterial(cap);   // every written capsule (mains, children, left mirrors) goes quiet
        cap->vertexA.quad = _mm_set_ps(0.f, a[2] * kSkyrimToHavok, a[1] * kSkyrimToHavok, a[0] * kSkyrimToHavok);
        cap->vertexB.quad = _mm_set_ps(0.f, b[2] * kSkyrimToHavok, b[1] * kSkyrimToHavok, b[0] * kSkyrimToHavok);
        cap->radius = r * kSkyrimToHavok;
    }

    static thread_local RE::hkaRagdollInstance* t_mirrorRag = nullptr;

    static constexpr int kMirTwinSlots[6] = { 0, 1, 2, 8, 9, 10 };
    static constexpr int kMirMaxTries     = 20;

    struct MirrorSlotMap {
        int   state  = 0;
        int   tries  = 0;
        int   boneR  = -1, boneL = -1;
        float qR[4]  = {}, qL[4] = {};
        float A[9]   = { -1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f };
        float maxDev = 0.f;
        bool  saidOpen = false;
    };
    struct MirrorSkelMap {
        int           nBones   = -1;
        float         tolAtLog = -1.f;
        MirrorSlotMap slot[12];
    };
    static std::unordered_map<const void*, MirrorSkelMap> s_mirrorMaps;
    static std::mutex s_mirrorMx;

    static void MirQuatToMat(const RE::hkQuaternion& q, float m[9])
    {
        alignas(16) float t[4];
        _mm_store_ps(t, q.vec.quad);
        float x = t[0], y = t[1], z = t[2], w = t[3];
        const float n2 = x * x + y * y + z * z + w * w;
        if (n2 > 1e-12f && std::fabs(n2 - 1.f) > 1e-5f) {
            const float k = 1.f / std::sqrt(n2);
            x *= k; y *= k; z *= k; w *= k;
        }
        m[0] = 1.f - 2.f * (y * y + z * z); m[1] = 2.f * (x * y - z * w);       m[2] = 2.f * (x * z + y * w);
        m[3] = 2.f * (x * y + z * w);       m[4] = 1.f - 2.f * (x * x + z * z); m[5] = 2.f * (y * z - x * w);
        m[6] = 2.f * (x * z - y * w);       m[7] = 2.f * (y * z + x * w);       m[8] = 1.f - 2.f * (x * x + y * y);
    }

    static bool MirModelRot(const RE::hkaSkeleton* sk, int bone, float R[9])
    {
        const int n = static_cast<int>(sk->referencePose.size());
        const std::int16_t* par = sk->parentIndices.data();
        if (bone < 0 || bone >= n || !par || static_cast<int>(sk->parentIndices.size()) < n) return false;
        MirQuatToMat(sk->referencePose[bone].rotation, R);
        int b = par[bone];
        for (int guard = 0; b >= 0; ++guard) {
            if (b >= n || guard > n) return false;
            float P[9], T[9];
            MirQuatToMat(sk->referencePose[b].rotation, P);
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c)
                    T[r * 3 + c] = P[r * 3 + 0] * R[0 * 3 + c] + P[r * 3 + 1] * R[1 * 3 + c] + P[r * 3 + 2] * R[2 * 3 + c];
            std::memcpy(R, T, sizeof T);
            b = par[b];
        }
        return true;
    }

    static RE::hkpRigidBody* MirBodyOf(RE::NiAVObject* n)
    {
        if (!n) return nullptr;
        auto* co = n->collisionObject.get();
        if (!co) return nullptr;
        auto* body = static_cast<RE::bhkCollisionObject*>(co)->GetRigidBody();
        return body ? body->GetRigidBody() : nullptr;
    }

    static int MirBoneOfBody(const RE::hkaRagdollInstance* rag, int nBones, const RE::hkpRigidBody* rb)
    {
        if (!rag || !rb) return -1;
        const auto& b2r = rag->boneToRigidBodyMap;
        const int   nRb = static_cast<int>(rag->rigidBodies.size());
        const bool  useMap = static_cast<int>(b2r.size()) == nBones;
        for (int i = 0; i < nBones; ++i) {
            const RE::hkpRigidBody* bi = nullptr;
            if (useMap) {
                const int ri = b2r[i];
                if (ri >= 0 && ri < nRb) bi = rag->rigidBodies[ri];
            } else if (i < nRb) {
                bi = rag->rigidBodies[i];
            }
            if (bi && bi == rb) return i;
        }
        return -1;
    }

    static bool MirSameQuat(const RE::hkQuaternion& q, const float f[4])
    {
        alignas(16) float t[4];
        _mm_store_ps(t, q.vec.quad);
        return std::memcmp(t, f, sizeof t) == 0;
    }

    static void MirResolveSlot(RE::Actor* actor, const RE::hkaRagdollInstance* rag, const RE::hkaSkeleton* sk,
                               int nBones, int slot, MirrorSlotMap& s, const char*& why)
    {
        ++s.tries;
        auto* rbR = MirBodyOf(FindBodyNodeImpl(actor, kSlotNode[slot]));
        auto* rbL = MirBodyOf(FindBodyNodeImpl(actor, kSlotNodeL[slot]));
        if (!rbR || !rbL) { why = "no R/L body on the 3D"; return; }
        const int bR = MirBoneOfBody(rag, nBones, rbR);
        const int bL = MirBoneOfBody(rag, nBones, rbL);
        if (bR < 0 || bL < 0) { why = "R/L body not in the ragdoll instance"; return; }
        s.boneR = bR; s.boneL = bL;
        if (bR == bL) { why = "R and L resolve to ONE ragdoll bone"; s.state = 2; return; }
        float RR[9], RL[9];
        if (!MirModelRot(sk, bR, RR) || !MirModelRot(sk, bL, RL)) { why = "reference pose unreadable"; s.state = 2; return; }

        const float MR[9] = { -RR[0], -RR[1], -RR[2], RR[3], RR[4], RR[5], RR[6], RR[7], RR[8] };
        float A[9];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                A[r * 3 + c] = RL[0 * 3 + r] * MR[0 * 3 + c] + RL[1 * 3 + r] * MR[1 * 3 + c] + RL[2 * 3 + r] * MR[2 * 3 + c];
        static constexpr float kM[9] = { -1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f };
        float dev = 0.f, orth = 0.f;
        bool  finite = true;
        for (int k = 0; k < 9; ++k) {
            if (!std::isfinite(A[k])) finite = false;
            dev = (std::max)(dev, std::fabs(A[k] - kM[k]));
        }
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) {
                const float d = A[0 * 3 + r] * A[0 * 3 + c] + A[1 * 3 + r] * A[1 * 3 + c] + A[2 * 3 + r] * A[2 * 3 + c];
                orth = (std::max)(orth, std::fabs(d - (r == c ? 1.f : 0.f)));
            }
        if (!finite || orth > 0.01f) { why = "computed map not orthonormal"; s.state = 2; return; }
        _mm_storeu_ps(s.qR, sk->referencePose[bR].rotation.vec.quad);
        _mm_storeu_ps(s.qL, sk->referencePose[bL].rotation.vec.quad);
        std::memcpy(s.A, A, sizeof A);
        s.maxDev = dev;
        s.state  = 1;
    }

    static void MirLogSlot(const MirrorSkelMap& m, const RE::hkaSkeleton* sk, int slot, float tol,
                           std::uint32_t id, std::uint32_t raceId, const char* why)
    {
        const auto& s = m.slot[slot];
        auto boneName = [&](int b) -> const char* {
            if (b < 0 || b >= static_cast<int>(sk->bones.size())) return "?";
            const char* nm = sk->bones[b].name.c_str();
            return nm ? nm : "?";
        };
        if (s.state == 1 && s.maxDev > tol) {
            logger::info("MIRROR-MAP {:08X} race {:08X} ragdoll skel 0x{:X} ({} bones) {}: COMPUTED map "
                         "(|ΔA| max {:.4f} > tol {:.3f}) A = [{:+.3f} {:+.3f} {:+.3f} / {:+.3f} {:+.3f} {:+.3f} / "
                         "{:+.3f} {:+.3f} {:+.3f}] | R[{}] '{}'  L[{}] '{}'",
                         id, raceId, reinterpret_cast<std::uintptr_t>(sk), m.nBones, kSlotName[slot], s.maxDev, tol,
                         s.A[0], s.A[1], s.A[2], s.A[3], s.A[4], s.A[5], s.A[6], s.A[7], s.A[8],
                         s.boneR, boneName(s.boneR), s.boneL, boneName(s.boneL));
        } else if (s.state == 1) {
            logger::info("MIRROR-MAP {:08X} race {:08X} ragdoll skel 0x{:X} ({} bones) {}: X flip "
                         "(|ΔA| max {:.4f} <= tol {:.3f}) | R[{}] '{}'  L[{}] '{}'",
                         id, raceId, reinterpret_cast<std::uintptr_t>(sk), m.nBones, kSlotName[slot], s.maxDev, tol,
                         s.boneR, boneName(s.boneR), s.boneL, boneName(s.boneL));
        } else if (s.state == 2) {
            logger::info("MIRROR-MAP {:08X} race {:08X} ragdoll skel 0x{:X} ({} bones) {}: X flip (unresolved: {}, "
                         "{} tries) | R[{}] L[{}]", id, raceId, reinterpret_cast<std::uintptr_t>(sk), m.nBones,
                         kSlotName[slot], why ? why : "-", s.tries, s.boneR, s.boneL);
        } else {
            logger::info("MIRROR-MAP {:08X} race {:08X} ragdoll skel 0x{:X} ({} bones) {}: X flip for now "
                         "(not resolved yet: {} — retrying on the next mirror write, max {})",
                         id, raceId, reinterpret_cast<std::uintptr_t>(sk), m.nBones, kSlotName[slot],
                         why ? why : "-", kMirMaxTries);
        }
    }

    static bool MirrorMatrixFor(RE::Actor* actor, std::uint32_t id, int slot, float out[9])
    {
        if (!actor || slot < 0 || slot >= 12 || !kSlotNodeL[slot]) return false;
        RE::hkaRagdollInstance* rag = t_mirrorRag;
        const RE::hkaSkeleton*  sk  = rag ? rag->skeleton.get() : nullptr;
        if (!sk) return false;
        const int nBones = static_cast<int>(sk->bones.size());
        if (nBones <= 0 || nBones > 1024 || static_cast<int>(sk->referencePose.size()) < nBones) return false;
        const float tol = ObjectHold::CapMirrorComputedTol();

        std::lock_guard<std::mutex> g(s_mirrorMx);
        if (s_mirrorMaps.size() > 64) s_mirrorMaps.clear();
        auto& m = s_mirrorMaps[static_cast<const void*>(sk)];
        bool stale = (m.nBones != nBones);
        for (int ts : kMirTwinSlots) {
            if (stale) break;
            const auto& s = m.slot[ts];
            if (s.state != 1) continue;
            if (s.boneR >= nBones || s.boneL >= nBones ||
                !MirSameQuat(sk->referencePose[s.boneR].rotation, s.qR) ||
                !MirSameQuat(sk->referencePose[s.boneL].rotation, s.qL))
                stale = true;
        }
        if (stale) {
            const bool had = m.nBones >= 0;
            m = MirrorSkelMap{};
            m.nBones = nBones;
            if (had)
                logger::info("MIRROR-MAP {:08X} ragdoll skel 0x{:X}: fingerprint changed (address reused) — "
                             "map rebuilt", id, reinterpret_cast<std::uintptr_t>(sk));
        }

        const bool fresh = stale;
        const std::uint32_t raceId = (actor->GetRace() ? actor->GetRace()->GetFormID() : 0u);
        for (int ts : kMirTwinSlots) {
            auto& s = m.slot[ts];
            if (s.state != 0) continue;
            if (!fresh && ts != slot) continue;
            const char* why = nullptr;
            MirResolveSlot(actor, rag, sk, nBones, ts, s, why);
            if (s.state == 0 && s.tries >= kMirMaxTries) s.state = 2;
            if (s.state != 0)              MirLogSlot(m, sk, ts, tol, id, raceId, why);
            else if (!s.saidOpen)        { s.saidOpen = true; MirLogSlot(m, sk, ts, tol, id, raceId, why); }
        }

        if (m.tolAtLog >= 0.f && tol != m.tolAtLog) {
            logger::info("MIRROR-MAP ragdoll skel 0x{:X}: capMirrorComputedTol {:.3f} -> {:.3f} — decisions:",
                         reinterpret_cast<std::uintptr_t>(sk), m.tolAtLog, tol);
            for (int ts : kMirTwinSlots)
                if (m.slot[ts].state == 1) MirLogSlot(m, sk, ts, tol, id, raceId, nullptr);
        }
        m.tolAtLog = tol;

        const auto& s = m.slot[slot];
        if (s.state != 1 || !(s.maxDev > tol)) return false;
        std::memcpy(out, s.A, sizeof s.A);
        return true;
    }

    static void MirrorVals(const float a[3], const float b[3], float am[3], float bm[3], const float* A = nullptr)
    {
        if (A) {
            for (int r = 0; r < 3; ++r) {
                am[r] = A[r * 3 + 0] * a[0] + A[r * 3 + 1] * a[1] + A[r * 3 + 2] * a[2];
                bm[r] = A[r * 3 + 0] * b[0] + A[r * 3 + 1] * b[1] + A[r * 3 + 2] * b[2];
            }
            return;
        }
        am[0] = -a[0]; am[1] = a[1]; am[2] = a[2];
        bm[0] = -b[0]; bm[1] = b[1]; bm[2] = b[2];
    }

    // Union-AABB repatch (MANDATORY after any list-child write): hkpListShape caches
    // aabbCenter/aabbHalfExtents at construction and GetAabbImpl serves broadphase from the cache —
    // a child moved/grown past the baked envelope silently MISSES collisions at its far end.
    // Recompute over ALL live children (havok units, shape-local); pure float writes.
    static void RepatchListAabb(RE::hkpListShape* list)
    {
        const std::int32_t n = list->childInfo.size();
        float mn[3] = {  1e9f,  1e9f,  1e9f };
        float mx[3] = { -1e9f, -1e9f, -1e9f };
        std::int32_t counted = 0;
        for (std::int32_t i = 0; i < n; ++i) {
            const RE::hkpShape* ch = list->childInfo[i].shape;
            if (!ch || ch->type != RE::hkpShapeType::kCapsule) continue;
            auto* cap = static_cast<const RE::hkpCapsuleShape*>(ch);
            alignas(16) float va[4], vb[4];
            _mm_store_ps(va, cap->vertexA.quad);
            _mm_store_ps(vb, cap->vertexB.quad);
            const float cr = cap->radius;
            for (int k = 0; k < 3; ++k) {
                mn[k] = (std::min)({ mn[k], va[k] - cr, vb[k] - cr });
                mx[k] = (std::max)({ mx[k], va[k] + cr, vb[k] + cr });
            }
            ++counted;
        }
        if (counted > 0) {
            list->aabbCenter.quad      = _mm_set_ps(0.f, (mn[2]+mx[2])*0.5f, (mn[1]+mx[1])*0.5f, (mn[0]+mx[0])*0.5f);
            list->aabbHalfExtents.quad = _mm_set_ps(0.f, (mx[2]-mn[2])*0.5f, (mx[1]-mn[1])*0.5f, (mx[0]-mn[0])*0.5f);
        }
    }

    // ── LIVE LEFT-MIRROR (capMirrorL, 2026-07-07) — single-value flavor: mirror one RIGHT-side
    // slot write onto the LEFT twin body. Graceful for every live L shape: single capsule ->
    // mirrored write (radiusOnly for the auto-fit-owned radius branch); bhkListShape -> mirrored
    // write into child 0 (the MAIN capsule) + the L list's OWN union-AABB repatch; body/shape
    // missing -> log + skip. NEVER allocates.
    static void MirrorSlotToLeft(RE::Actor* actor, std::uint32_t id, int slot,
                                 const float a[3], const float b[3], float r, bool radiusOnly)
    {
        if (!ObjectHold::CapMirrorLEnabled()) return;
        const char* lNode = kSlotNodeL[slot];
        if (!lNode) return;

        float Am[9];
        const float* A = (!radiusOnly && MirrorMatrixFor(actor, id, slot, Am)) ? Am : nullptr;
        int lType = -1;
        if (auto* lcap = GetNodeCapsule(actor, lNode, &lType)) {
            if (radiusOnly) {
                StampBodyMaterial(lcap);   // 2026-07-18: radius-only path bypasses WriteCapsule
                lcap->radius = r * kSkyrimToHavok;
                logger::debug("CapFix {:08X} MIRROR-L {} radius={:.1f}", id, kSlotName[slot], r);
            } else {
                float am[3], bm[3];
                MirrorVals(a, b, am, bm, A);
                WriteCapsule(lcap, am, bm, r);
                logger::debug("CapFix {:08X} MIRROR-L {} A=[{:.1f} {:.1f} {:.1f}] B=[{:.1f} {:.1f} {:.1f}] r={:.1f}",
                             id, kSlotName[slot], am[0], am[1], am[2], bm[0], bm[1], bm[2], r);
            }
            return;
        }
        if (lType == static_cast<int>(RE::hkpShapeType::kList)) {
            // L twin already a list (post-bake): the slot values belong to child 0 (the main line).
            auto* list = GetNodeListShape(actor, lNode);
            if (!list || list->childInfo.size() < 1) return;
            const RE::hkpShape* ch = list->childInfo[0].shape;
            if (!ch || ch->type != RE::hkpShapeType::kCapsule) {
                logger::info("CapFix {:08X} MIRROR-L {}: L list child 0 not a capsule — skipped", id, kSlotName[slot]);
                return;
            }
            auto* lcap = const_cast<RE::hkpCapsuleShape*>(static_cast<const RE::hkpCapsuleShape*>(ch));
            if (radiusOnly) {
                StampBodyMaterial(lcap);   // 2026-07-18: radius-only path bypasses WriteCapsule
                lcap->radius = r * kSkyrimToHavok;
            } else {
                float am[3], bm[3];
                MirrorVals(a, b, am, bm, A);
                WriteCapsule(lcap, am, bm, r);
            }
            RepatchListAabb(list);
            logger::debug("CapFix {:08X} MIRROR-L {} (into L list child 0){}", id, kSlotName[slot],
                         radiusOnly ? " radius-only" : "");
            return;
        }
        logger::info("CapFix {:08X} MIRROR-L {}: no L capsule (shape type {}) — skipped", id, kSlotName[slot], lType);
    }

    // ── LIVE LEFT-MIRROR — list flavor: replay the RIGHT list-child writes onto the LEFT twin.
    // L still a single capsule (pre-bake, e.g. today's L hand): the old dialed single capsule WAS
    // the main/center line, so it receives the mirrored child-0 values (the 07-03 hand history).
    // L a list: mirror per child (skipping children the L list doesn't have) + repatch ITS cached
    // union AABB. L missing: log + skip. NEVER allocates.
    static void MirrorListToLeft(RE::Actor* actor, std::uint32_t id, int slot,
                                 const bool  wroteChild[kMaxListChildren],
                                 const float wa[kMaxListChildren][3],
                                 const float wb[kMaxListChildren][3],
                                 const float wr[kMaxListChildren])
    {
        if (!ObjectHold::CapMirrorLEnabled()) return;
        const char* lNode = kSlotNodeL[slot];
        if (!lNode) return;

        float Am[9];
        const float* A = MirrorMatrixFor(actor, id, slot, Am) ? Am : nullptr;
        int lType = -1;
        if (auto* lcap = GetNodeCapsule(actor, lNode, &lType)) {
            StampBodyMaterial(lcap);                     // 2026-07-18: stamp even when geometry is skipped
            if (!wroteChild[0]) return;                  // main line untouched — nothing to mirror
            float am[3], bm[3];
            MirrorVals(wa[0], wb[0], am, bm, A);
            WriteCapsule(lcap, am, bm, wr[0]);
            logger::debug("CapFix {:08X} MIRROR-L {}: L is a single capsule — mirrored the main line "
                         "A=[{:.1f} {:.1f} {:.1f}] B=[{:.1f} {:.1f} {:.1f}] r={:.1f}",
                         id, kSlotName[slot], am[0], am[1], am[2], bm[0], bm[1], bm[2], wr[0]);
            return;
        }
        auto* list = GetNodeListShape(actor, lNode);
        if (!list) {
            logger::info("CapFix {:08X} MIRROR-L {}: no L body/shape (type {}) — skipped", id, kSlotName[slot], lType);
            return;
        }
        const std::int32_t n = list->childInfo.size();
        // 2026-07-18 sound fix (review): stamp EVERY L child, incl. baked/disabled ones the
        // geometry replay skips — material is not geometry; the L twin must match the R's
        // stamp coverage (else the right hip goes quiet and the left still thuds).
        for (std::int32_t i2 = 0; i2 < n; ++i2) {
            const RE::hkpShape* ch2 = list->childInfo[i2].shape;
            if (ch2 && ch2->type == RE::hkpShapeType::kCapsule)
                StampBodyMaterial(const_cast<RE::hkpCapsuleShape*>(
                    static_cast<const RE::hkpCapsuleShape*>(ch2)));
        }
        bool wrote = false;
        for (int i = 0; i < kMaxListChildren; ++i) {
            if (!wroteChild[i]) continue;
            if (i >= n) {
                logger::info("CapFix {:08X} MIRROR-L {}: L list has only {} children — child {} skipped",
                             id, kSlotName[slot], n, i);
                continue;
            }
            const RE::hkpShape* ch = list->childInfo[i].shape;
            if (!ch || ch->type != RE::hkpShapeType::kCapsule) {
                logger::info("CapFix {:08X} MIRROR-L {}: L child {} not a capsule — skipped", id, kSlotName[slot], i);
                continue;
            }
            auto* lcap = const_cast<RE::hkpCapsuleShape*>(static_cast<const RE::hkpCapsuleShape*>(ch));
            float am[3], bm[3];
            MirrorVals(wa[i], wb[i], am, bm, A);
            WriteCapsule(lcap, am, bm, wr[i]);
            wrote = true;
        }
        if (!wrote) return;
        RepatchListAabb(list);                           // the L list's OWN cache
        logger::debug("CapFix {:08X} MIRROR-L {} (list children mirrored + L AABB repatched)", id, kSlotName[slot]);
    }

    // ── generalized bhkListShape per-child tuning (2026-07-07; grown from the 07-03 3-capsule hand
    // original). Child index mapping: hand (slot 0) keeps C1..C3 = children 0..2; the flesh-fit slots
    // (fore/upper/thigh/calf/foot) put the MAIN capsule at child 0 — still driven by the SLOT knobs —
    // and the ADDED capsules at children 1..N (cap<Slot>C1..CN). The children are ordinary
    // hkpCapsuleShapes — the proven float-edit class. TODAY only the R hand is a list in the NIF;
    // the flesh-fit bake (parallel task) converts the limb bodies. Until then those bodies are single
    // capsules and never reach this path. A list with fewer children than knobs logs + skips the
    // extras — no crash, NEVER allocate shapes at runtime.
    // 2026-07-12 SCALE TERM (the conformer's scale axis, proven on Lydia at 0.8): knob
    // geometry is authored for scale 1; the engine scales the NIF-baked shapes at ragdoll
    // build, so knob WRITES must match — multiply endpoints AND radius by the actor's live
    // scale. Guarded to a sane band; 1.0 outside it.
    // Latched MEASURED effective ragdoll scale per actor (2026-07-13): written by the
    // 1 Hz span sampler, read here. Replaces record-based guessing entirely once latched
    // (the Oakwood lesson: two same-record NPCs got ragdolls built at different scales).
    static std::unordered_map<std::uint32_t, float> s_effScale;

    // The RAW measured true visual scale (0.5*(medHead/g_refHeadSpan + medCalf/g_refCalfSpan)), latched
    // at the same 10-sample point as s_effScale but WITHOUT the capsule-resize buffer collapse. s_effScale
    // is a CAPSULE decision (a within-2%-buffer NPC is stored as GetScale to avoid resize churn); the PivFix
    // JOINT correction must instead see the actual measured scale, because a mis-scaled NPC can read
    // trueScale ~= GetScale yet still have joints far off the nodes. Read via GrabDiag::MeasuredScaleOf.
    static std::unordered_map<std::uint32_t, float> s_trueScale;

    static float g_refHeadSpan = 49.914f;
    static float g_refCalfSpan = 35.673f;

    // Per-actor apply/identity state for CapFixApply (2026-07-13: hoisted from a
    // function-local static so a load screen can CLEAR it — the audit's save/load
    // latch leak: loading a DIFFERENT save in-session let a recycled FormID inherit
    // the previous save's latched scale/identity for ~10s).
    struct Applied {
        unsigned gen = 0;
        const void* bodyId[18] = {};
        std::uint64_t bodyEpoch = 0;

        bool forceReDress = false;
        std::chrono::steady_clock::time_point lastProbe{};
        // MEASURED-SCALE (2026-07-13, user design): 1 sample per identity probe (1 Hz),
        // ratio = bodySpan/nodeSpan averaged over torso+leg; at 10 samples the MEAN
        // ratio x the node world scale latches as the actor's effective ragdoll build
        // scale — it replaces every record-based guess (the engine can lie about an
        // NPC's scale; the tape measure can't). Reset on ragdoll rebuild (re-measure).
        float  headSamples[10]{}; // COM->head WORLD spans — MEDIAN-of-10 (17A-26/27: median kills
        float  calfSamples[10]{}; // COM->calf WORLD spans   one-frame warp/stagger outliers)
        int    ratioN   = 0;
        float  effScale = 0.f;    // 0 = not latched yet -> CapScaleOf falls back to GetScale
        float  scaleAtLatch = 0.f;// root world.scale at latch time — the live-SetScale drift edge
        float  sampleScale0 = 0.f;// root scale at sample 0 — discard buffer if scale drifts MID-collection
        int    attachedTicks = 0; // consecutive attached probe ticks — sampler debounce
        bool   wasAttached = true; // furniture gate edge: false->true = stood up -> RE-MEASURE
        int    probeTicks = 0;

        DiskWork::Jobs                        filesOn;
        std::uint64_t                         filesFrame = 0;
        std::chrono::steady_clock::time_point filesAt{};
        std::size_t                           filesN    = 0;
        bool                                  filesWait = false;
        bool                                  measureAsked = false;
    };
    static std::unordered_map<std::uint32_t, Applied> s_applied;

    // ── BAKE GATE (2026-07-15) — "does this actor carry OUR female bake?" Our bake converts the COM
    // ragdoll body to a bhkListShape (21 children); every STOCK skeleton — male, undead/draugr, and
    // custom-skeleton females (Teen Dolls / Unslaad) that never load skeleton_female.nif — keeps a single
    // bhkCapsuleShape COM. List-shapes on ragdoll bodies are UNPRECEDENTED in vanilla (Report 07: 0 across
    // 19,057 NIFs + 127 loose skeletons), so a list-COM <=> our bake, essentially 100% in this load order.
    // This gate stops the GEOMETRY writers (the arc re-scale in PivFix + the capsule fitter here) from
    // deforming bodies we never baked — the male/skeleton "re-scaled + capsules shrunk" bug. Cached per
    // FormID; erased on ragdoll rebuild (werewolf/VL skeleton swap) and on load.
    static std::unordered_map<std::uint32_t, int> s_carriesBake;   // 0 = unknown/retry, 1 = yes, 2 = no

    static const char* WerewolfSkeletonPath(RE::Actor* actor)
    {
        auto* base = actor ? actor->GetActorBase() : nullptr;
        auto* race = base ? base->GetRace() : nullptr;
        if (!race) return nullptr;
        const auto  sex = base->IsFemale() ? RE::SEXES::kFemale : RE::SEXES::kMale;
        const char* mdl = race->skeletonModels[sex].GetModel();
        if (!mdl) return nullptr;
        for (const char* p = mdl; *p; ++p)
            if ((*p == 'w' || *p == 'W') && _strnicmp(p, "werewolf", 8) == 0) return mdl;
        return nullptr;
    }

    static bool WerewolfByPath(RE::Actor* actor) { return WerewolfSkeletonPath(actor) != nullptr; }
    bool IsWerewolfActor(RE::Actor* actor) { return WerewolfByPath(actor); }

    static float CapScaleOf(RE::Actor* actor) {

        const char* wwMdl = WerewolfSkeletonPath(actor);
        if (wwMdl) {
            static std::mutex s_wwMx;
            static std::unordered_set<std::uint32_t> s_wwSaid;
            std::lock_guard g(s_wwMx);
            if (s_wwSaid.size() > 256) s_wwSaid.clear();
            if (s_wwSaid.insert(actor->GetFormID()).second)
                logger::info("CapFix {:08X} WEREWOLF skeleton ('{}'): capsules ride GetScale x{:.3f}, NOT ReScale's human-arc trueScale "
                             "(it reads ~x1.6 on a werewolf); the head takes the knob bank when the sculpt gate targets this skeleton",
                             actor->GetFormID(), wwMdl, actor->GetScale());
        } else if (actor) {
            const float arc = ObjectHold::PivArcTrueScaleOf(actor);
            if (arc > 0.3f && arc < 3.f) return arc;
        }
        // (2026-07-15) Legacy effScale tape RETIRED from the capsule fallback (user directive — "not
        // needed"). The pose-invariant arc supersedes it entirely; before the arc latches we fall back to
        // stable GetScale (the noisy tape was what caused the "too big on walk-in" transient + misleading
        // "resizing" logs). s_effScale is no longer read here; the sampler is knob-gated off (below).
        const float s = actor ? actor->GetScale() : 1.f;   // fallback (arc not latched yet)
        return (s > 0.05f && s < 20.f) ? s : 1.f;
    }

    // The LATCHED true scale for the PivFix JOINT correction (PivScaleCorrect). This is the RAW span
    // ratio (s_trueScale), NOT the capsule-buffered s_effScale: a within-buffer NPC is stored in
    // s_effScale as GetScale (a capsule decision), but the joint code must see the measured scale
    // regardless — a mis-scaled NPC can read trueScale ~= GetScale yet have joints far off the nodes.
    // Returns 0 when the actor is NOT measured yet — the constraint pivots are LEFT ALONE until the true
    // scale is known (never fall back to GetScale, the value we're correcting away from). Plausibility-
    // bounded 0.3..3. EXCEPTION: the reference actor is scale-1 BY DEFINITION (never trust a live
    // GetScale — mods could scale her), so her joints are judged against a clean 1.0.
    float MeasuredScaleOf(RE::Actor* actor) {
        if (!actor || !ObjectHold::MeasuredScaleEnabled()) return 0.f;
        const std::uint32_t refId = static_cast<std::uint32_t>(static_cast<std::int64_t>(ObjectHold::MeasuredScaleRefId()));
        if (refId != 0 && actor->GetFormID() == refId) return 1.f;
        auto it = s_trueScale.find(actor->GetFormID());
        if (it != s_trueScale.end() && it->second > 0.3f && it->second < 3.f) return it->second;
        return 0.f;
    }

    // ════════════════════════════════════════════════════════════════════════════════════════════
    //  BODY SCALE (2026-07-14) — size the collision CAPSULES to an NPC's body SHAPE. A THIRD system,
    //  SEPARATE from the uniform re-scale (CapScaleOf/effScale) and from the JOINT re-scale
    //  (PivScaleCorrect). It NEVER touches a ragdoll joint/pivot: it only supplies a per-region
    //  MULTIPLIER that rides on top of CapScaleOf through the EXISTING scale-from-joint apply, so every
    //  capsule endpoint/radius edit still flows through the same `a*=cs; b*=cs; r*=cs; WriteCapsule`
    //  path (spec A). Two data sources: BODY = OBody/SKEE named-morph net deviations (Interop::
    //  GetRegionMorph, O(1)); HEAD = a cheap head-mesh bounding-extent measure (vertex fallback),
    //  once + cached. One-shot per NPC on 3D-load + settled; factors/clamps read live at apply.
    // ════════════════════════════════════════════════════════════════════════════════════════════

    // Reference head size, captured LIVE from the reference actor (Lydia, measuredScaleRefId) — the
    // head sculpt is NOT a morph, so it has no zero-slider base; her mesh IS the base. Two flavours,
    // compared like-with-like: g_refHeadDepth = isotropic morphed-vertex max-extent (PRIMARY path);
    // g_refHeadDiam = 2*modelBound.radius (bound FALLBACK). 0 = uncaptured -> head ratio 1.0 until she
    // is measured once.  (Reordered 2026-07-14: vertex is primary — see BodyScaleLatch.)
    // NOTE these are ORTHOGONAL to g_refHeadSpan (CapFix.cpp:311), which is a COM->head JOINT distance
    // (a body-height proxy for the re-scale) — NOT a head-shape measure. Do not conflate them.
    static float g_refHeadDiam  = 0.f;
    static float g_refHeadDepth = 0.f;

    struct HipLandmark { const char* name; float u, v; float neutX; int side; int cls; };
    static constexpr int kNumHipLm = 8;
    static constexpr HipLandmark kHipLm[kNumHipLm] = {
        { "sword scb",    0.87890625f,     0.6767578125f,   -12.030339f, -1, 0 },
        { "sword blade",  0.84765625f,     0.65185546875f,  -12.506004f, -1, 0 },
        { "dagger scb",   0.83447265625f,  0.63720703125f,  -11.861002f, -1, 1 },
        { "dagger blade", 0.578125f,       0.8974609375f,    -7.280702f, -1, 1 },
        { "mace scb",     0.39306640625f,  0.85791015625f,    8.811398f, +1, 2 },
        { "mace head",    0.119384765625f, 0.65478515625f,   11.274504f, +1, 2 },
        { "axe scb",      0.12420654296875f, 0.65087890625f, 11.344606f, +1, 3 },
        { "axe blade",    0.152099609375f, 0.64697265625f,   12.333107f, +1, 3 },
    };

    static constexpr float kSheathBindZ = 68.9113f;
    static constexpr float kProfY0 = -40.f, kProfZ0 = 32.f;
    static constexpr int   kProfNY = 60, kProfNZ = 72;
    struct SheathProfile {
        std::uint16_t h[2][kProfNY * kProfNZ];
    };

    static bool SheathArmBone(const char* a_name)
    {
        if (!a_name) return false;
        static constexpr const char* kArm[5] = { "arm", "hand", "clavicle", "finger", "thumb" };
        for (const char* p = a_name; *p; ++p)
            for (const char* w : kArm) {
                int k = 0;
                while (w[k] && p[k] && (p[k] == w[k] || p[k] == static_cast<char>(w[k] - 32))) ++k;
                if (!w[k]) return true;
            }
        return false;
    }

    static bool SheathProfileAdd(SheathProfile& a_p, float a_x, float a_y, float a_z)
    {
        if (!(a_y >= kProfY0 && a_y < kProfY0 + kProfNY && a_z >= kProfZ0 && a_z < kProfZ0 + kProfNZ) || !std::isfinite(a_x)) return false;
        const int   cy = static_cast<int>(a_y - kProfY0), cz = static_cast<int>(a_z - kProfZ0);
        const float q  = std::fabs(a_x) * 100.f + 0.5f;
        const std::uint16_t v = q >= 65535.f ? static_cast<std::uint16_t>(65535) : static_cast<std::uint16_t>(q);
        std::uint16_t& c = a_p.h[a_x < 0.f ? 0 : 1][cy * kProfNZ + cz];
        if (v > c) c = v;
        return true;
    }

    static int SheathProfileFill(SheathProfile& a_p)
    {
        int filled = 0;
        for (int s = 0; s < 2; ++s) {
            const std::vector<std::uint16_t> src(a_p.h[s], a_p.h[s] + kProfNY * kProfNZ);
            for (int cy = 1; cy + 1 < kProfNY; ++cy)
                for (int cz = 1; cz + 1 < kProfNZ; ++cz) {
                    if (src[static_cast<std::size_t>(cy * kProfNZ + cz)]) continue;
                    int n = 0;
                    std::uint16_t m = 0;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dz = -1; dz <= 1; ++dz) {
                            const std::uint16_t v = src[static_cast<std::size_t>((cy + dy) * kProfNZ + cz + dz)];
                            if ((dy || dz) && v) { ++n; if (v > m) m = v; }
                        }
                    if (n >= 6) { a_p.h[s][cy * kProfNZ + cz] = m; ++filled; }
                }
        }
        return filled;
    }
    struct SheathContact { int n = 0, read = 0; float s = 0.f; float at[3]{}; };

    static SheathContact SheathContactOf(const SheathProfile& a_p, int a_side, const float a_R[9], float a_scale, const float a_t[3],
                                         const float* a_xyz, int a_n)
    {
        SheathContact c;
        c.n = a_n;
        const int s = a_side < 0 ? 0 : 1;
        for (int i = 0; i < a_n; ++i) {
            const float* p = a_xyz + 3 * i;
            float q[3];
            for (int k = 0; k < 3; ++k) q[k] = a_scale * (a_R[3 * k] * p[0] + a_R[3 * k + 1] * p[1] + a_R[3 * k + 2] * p[2]) + a_t[k];
            q[2] += kSheathBindZ;
            if (!(q[1] >= kProfY0 && q[1] < kProfY0 + kProfNY && q[2] >= kProfZ0 && q[2] < kProfZ0 + kProfNZ) || !std::isfinite(q[0])) continue;
            const std::uint16_t h = a_p.h[s][static_cast<int>(q[1] - kProfY0) * kProfNZ + static_cast<int>(q[2] - kProfZ0)];
            if (!h) continue;
            const float pen = static_cast<float>(h) * 0.01f - (a_side < 0 ? 0.f - q[0] : q[0]);
            if (c.read == 0 || pen > c.s) { c.s = pen; c.at[0] = q[0]; c.at[1] = q[1]; c.at[2] = q[2]; }
            ++c.read;
        }
        return c;
    }

    // Per-NPC cache: RAW reads (not baked ratios) so the live factor/clamp knobs apply at read time.
    struct RegionData {
        float net[BodyScale::kMorphRegionCount] = {};  // signed morph deviations (chest..upperArms)
        float headRaw = 0.f, headRef = 0.f;            // head measure + the matching reference
        int   headSrc = 0;                             // 0 none / 1 bound(diam) / 2 verts(depth)
        bool  latched = false;
        // ★ 2026-09-03: `latched` alone could not distinguish "measured her" from "tried and
        // failed", which permanently froze any actor whose first sample failed. These three
        // separate the two and bound the retry.
        bool  measOk    = false;   // a landmark set was actually cached
        int   measTries = 0;       // failed attempts so far (retry stops at 6)
        std::chrono::steady_clock::time_point nextTry{};   // earliest next attempt
        // ROUTE B (2026-07-18, review-reworked): RAW sampled girths (0 = that band failed) —
        // ratios resolve at READ time against the live meshNeutral*/clamp/master knobs, honoring
        // the struct's own raw-reads doctrine. Per-REGION validity: one failed band no longer
        // drops the whole actor to slider mode.
        float meshGirth[BodyScale::kMorphRegionCount] = {};
        float meshBreastZ = 0.f;   // breast front-mass Z RELATIVE to the spine2 bind pos (2026-07-20;
                                   // negative = below the joint; 0 = invalid/uncaptured)
        float meshBreastCup = 0.f; // CUP: breast front z-extent (vertical size, u)
        float meshBreastAbsY = 0.f;// breast mound Y, SPINE2-local — the forward-shift driver
        float meshButtAbsY  = 0.f; // cheek  mound Y, COM-local    — the backward-shift driver
        int   meshVC = 0;          // sampled mesh vertex count = the body-type FINGERPRINT
        bool  meshSampled = false;
        // ★ UV LANDMARKS (2026-07-23): this actor's seven anatomical points, BONE-LOCAL, in
        // scale-free base-mesh units — the same space the capsule knobs live in BEFORE the es
        // multiply. THE measurement source for ReShape; nothing else feeds shape any more.
        float lmPos[11][3] = {};
        bool  lmOk[11]     = {};
        float lmButt[3]   = {};   // convenience alias of lmPos[kLmButt]
        bool  lmButtOk    = false;
        // derived breast drivers (see the neutral-shape record for the definitions)
        float lmBreastDist = 0.f, lmCup = 0.f, lmSag = 0.f;
        bool  lmBreastOk   = false;
        // HEAD landmarks, head-node-local (head bind is effectively unrotated)
        float lmNose[3] = {};
        bool  lmNoseOk  = false;
        float lmChin[3] = {};
        bool  lmChinOk  = false;

        float noseChin      = 0.f;  bool noseChinOk  = false;
        float eyeSpacing    = 0.f;  bool eyeOk       = false;  int eyeNv = 0;
        float headBoundR    = 0.f;  bool headBoundOk = false;  int headBoundNv = 0;
        int   headBoundSrc  = 0;
        std::string headBoundName;
        float headNodeScale = 1.f;

        bool  male = false;

        bool  neutSculpt = false;

        std::string   meshName;
        std::uintptr_t meshPart = 0;

        std::string   watchName;
        std::uintptr_t watchPart = 0;

        float hipX[kNumHipLm]   = {};
        float hipErr[kNumHipLm] = {};
        bool  hipOk[kNumHipLm]  = {};
        bool  hipRead = false;
        int   hipSrc  = 0;

        std::shared_ptr<const SheathProfile> sheathProf;
        int           sheathProfN   = 0;
        std::uint32_t sheathProfVer = 0;

        bool          kidInert      = false;

        int           nAcc          = 0;
        bool          fullRead      = false;
        bool          keptFull      = false;
        std::uint64_t morphSig      = 0;

        bool          diskSrc       = false;
        std::string   diskFile;
        std::shared_ptr<const BodyDiskCore::RingProfile> ringProf;
        std::uint32_t ringProfVer   = 0;

        int           neckSrc       = 0;
        bool          neckMale      = false;
        float         neckDepth     = 0.f, neckWidth = 0.f, neckMidY = 0.f, neckWeight = 0.f;
        int           neckVid[4]    = { -1, -1, -1, -1 };
        int           neckNv        = 0;
        std::string   neckFile, neckShape, neckWhy;

        std::shared_ptr<const BodyDiskCore::ButtHull> buttHull;
        std::uint32_t buttHullVer   = 0;

        std::shared_ptr<const BodyDiskCore::HipHull> hipHull;
        std::uint32_t hipHullVer    = 0;

        std::shared_ptr<const BodyDiskCore::HipSkin> hipSkin;
        std::uint32_t hipSkinVer    = 0;

        std::shared_ptr<const BodyDiskCore::SkinCloud> skinCloud;
        std::uint32_t skinCloudVer  = 0;

        std::shared_ptr<const WcEpFit::Skin> epSkin;
        std::uint32_t epSkinVer     = 0;
    };
    static std::unordered_map<std::uint32_t, RegionData> s_regionRatio;

    static std::unordered_set<std::uint32_t> s_kidInertSaid;

    struct SkinSig {
        std::uintptr_t part = 0;
        std::string    mesh;
        float          lm[16][3] = {};
        bool           ok[16]    = {};
    };
    static std::unordered_map<std::uint32_t, SkinSig> s_skinSig;

    static std::unordered_map<std::uint32_t, RegionData> s_lastGood;

    static std::unordered_map<std::uint32_t, RegionData> s_lastFull;

    static bool O3KeepsFor(bool a_male)
    {
        const int lv = ObjectHold::LmKeepFullReadLevel();
        return lv >= 1 && (!a_male || lv >= 2);
    }

    static bool O3Invalid(const RegionData& a_full, std::uint64_t a_sig, bool a_male, bool a_neutSculpt, bool a_kidInert, std::string& a_why)
    {
        if (a_full.male != a_male) a_why = "sex";
        else if (a_full.neutSculpt != a_neutSculpt) a_why = "family";
        else if (a_full.kidInert != a_kidInert) a_why = "child flag";
        else if (a_full.morphSig != a_sig)
            a_why = fmt::format("morph signature {:08x} -> {:08x}", static_cast<std::uint32_t>(a_full.morphSig >> 32),
                                static_cast<std::uint32_t>(a_sig >> 32));
        else
            return false;
        return true;
    }
    // OBody push-event queue (2026-07-18): the Obody_ApplyMorph sink (main.cpp) runs on the Papyrus
    // VM thread and must never touch s_regionRatio directly — it queues formIDs here; the main-
    // thread 1 Hz sweep drains them (erase -> re-latch -> freshLatch re-dress).
    static std::mutex g_bsInvalMx;
    static std::vector<std::uint32_t> g_bsInval;

    // ── HEAD-MESH measure (spec C), fully guarded (AIHands flagged dynamicData reads as CTD-prone) ──
    // ROOT-WALK finder (2026-07-14 fix): the FaceGen head BSDynamicTriShape is NOT parented under the
    // "NPC Head [Head]" BONE — it hangs off the actor-root facegen/skin node (skinned to head/jaw/eye
    // bones). The old head-bone-subtree recursion therefore returned null for EVERY actor (headSrc=0
    // everywhere in the log). Fix: walk the WHOLE Get3D() tree; read the head bone's world position as
    // an ANCHOR; pick the kDynamicTriShape whose worldBound.center is NEAREST the anchor, rejecting any
    // candidate > ~25u away (excludes the BODY dynamic trishape, centered at the torso/COM well below
    // the head). Immune to head-part parenting. Full-tree pattern: NpcFingerTest.cpp CensusWalk/HasTail.
    static RE::BSDynamicTriShape* FindHeadGeom(RE::Actor* actor)
    {
        auto* root = actor ? actor->Get3D() : nullptr;
        if (!root) return nullptr;
        auto* headBone = root->GetObjectByName(RE::BSFixedString("NPC Head [Head]"));
        if (!headBone) return nullptr;
        const RE::NiPoint3 anchor = headBone->world.translate;       // world-space head position
        constexpr float kMaxHeadDist2 = 25.f * 25.f;                 // reject anything > ~25u from the head bone
        RE::BSDynamicTriShape* best = nullptr;
        float bestD2 = kMaxHeadDist2;                                // start at the reject radius: any pick beats it
        // recurse the FULL scene graph; select by TYPE + nearest worldBound.center to the head anchor.
        struct Rec {
            static void Walk(RE::NiAVObject* obj, const RE::NiPoint3& anchor,
                             RE::BSDynamicTriShape*& best, float& bestD2, int depth) {
                if (!obj || depth > 40) return;
                if (PpbDecal::SkipDecal(obj, 0, "head geometry finder")) return;
                if (auto* geom = obj->AsGeometry()) {
                    if (geom->GetType().get() == RE::BSGeometry::Type::kDynamicTriShape) {
                        const RE::NiPoint3& c = geom->worldBound.center;
                        const float dx = c.x - anchor.x, dy = c.y - anchor.y, dz = c.z - anchor.z;
                        const float d2 = dx * dx + dy * dy + dz * dz;
                        if (d2 < bestD2) { bestD2 = d2; best = static_cast<RE::BSDynamicTriShape*>(geom); }
                    }
                }
                if (auto* node = obj->AsNode()) {
                    for (auto& c : node->GetChildren())
                        if (auto* cp = c.get()) Walk(cp, anchor, best, bestD2, depth + 1);
                }
            }
        };
        Rec::Walk(root, anchor, best, bestD2, 0);
        return best;
    }

    // Bound-first: 2*modelBound.radius (isotropic size proxy). 0 if unusable. One pointer deref.
    static float HeadBoundDiam(RE::BSDynamicTriShape* g)
    {
        if (!g) return 0.f;
        const float r = g->GetModelData().modelBound.radius;
        return (std::isfinite(r) && r > 1.f) ? 2.f * r : 0.f;
    }
    // Morphed-vertex measure (now PRIMARY): ISOTROPIC size = the max box extent of the morphed CPU verts
    // (HIGGS precedent: 16-byte stride, first 3 floats = position). An isotropic max-extent (not a single
    // Y axis) is the only per-NPC-varying head number — modelBound.radius is the authored local bound,
    // near-constant per race. CAPPED + fully guarded — every index stays < n <= vertexCount.
    static float HeadVertDepthImpl(RE::BSDynamicTriShape* g)
    {
        if (!g) return 0.f;
        if (g->GetType().get() != RE::BSGeometry::Type::kDynamicTriShape) return 0.f;   // never cast on type alone
        void* dd = g->GetDynamicTrishapeRuntimeData().dynamicData;
        const std::uint16_t vc = g->GetTrishapeRuntimeData().vertexCount;
        if (!dd || vc == 0) return 0.f;                                                 // pre-3D-load -> skip
        constexpr int kHeadVertCap = 2048;                                             // heads ~1-2k verts
        const int n = vc < kHeadVertCap ? static_cast<int>(vc) : kHeadVertCap;
        const float* v = static_cast<const float*>(dd);
        float mn[3] = { 1e9f, 1e9f, 1e9f }, mx[3] = { -1e9f, -1e9f, -1e9f };
        for (int i = 0; i < n; ++i) {
            const float* p = v + static_cast<std::size_t>(i) * 4;                      // 4 floats/16 bytes
            for (int k = 0; k < 3; ++k) { if (p[k] < mn[k]) mn[k] = p[k]; if (p[k] > mx[k]) mx[k] = p[k]; }
        }
        const float rx = mx[0] - mn[0], ry = mx[1] - mn[1], rz = mx[2] - mn[2];
        if (!std::isfinite(rx) || !std::isfinite(ry) || !std::isfinite(rz)) return 0.f;
        float size = rx;                                                               // isotropic: largest box extent
        if (ry > size) size = ry;
        if (rz > size) size = rz;
        return size > 0.f ? size : 0.f;
    }
    // ★ SEH shield (2026-07-28 crash-2026-07-28-18-05-52): on the DECAP frame the engine destroys
    // the face geometry, so the BSDynamicTriShape found a moment earlier can be FREED-BUT-NONNULL —
    // every guard above then reads garbage that happens to pass (`dd` was 0x1'00003CAC). No pointer
    // check can win that race; only a hardware-fault net can. Both functions below are pure
    // float/pointer code (no C++ unwinding), which is what __try requires.
    static float HeadVertDepth(RE::BSDynamicTriShape* g)
    {
        __try { return HeadVertDepthImpl(g); }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0.f; }
    }
    static float HeadBoundDiamSafe(RE::BSDynamicTriShape* g)
    {
        __try { return HeadBoundDiam(g); }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0.f; }
    }

    // ══ ROUTE B: MEASURED trueShape (2026-07-18, Report 21 "ROUTE B GREENLIT") ═══════════════
    // Samples the LIVE morphed body mesh — BSDynamicTriShape dynamicData is the morphed PRE-SKIN
    // base mesh, so the measurement is pose-independent and race-scale-free (race scale lives in
    // the skeleton, never the base mesh). Girth = NEAR-MAX (8th-largest) radial distance from the
    // region's own axis — positions, never counts/averages (density-immune, Report 21 rule).
    // trueShape = girth / captured neutral: custom base meshes (Sofia/M'rissi), weight blend, and
    // OBody morphs are all measured in one read. Guarded like the head measure (same class).
    struct MeshGirths { float g[7]; int n[7]; float wpos[7][3]; float bz; float cup; };

    // ── ReShape v2 (bone-anchored) output + forward decl; implementation sits with the decode below.
    struct BoneBands {
        float g[BodyScale::kMorphRegionCount] = {};   // chest,breasts,belly,waist,butt,thighs,arms
        float cup  = 0.f;
        float sagZ = 0.f;   // mound mean Z relative to the spine2 bind — drives breast SAG
        float tipBrP[3]{}, tipBuP[3]{};  // the ACTUAL vertices called "nipple" / "cheek apex"
        bool  tipBrOk = false, tipBuOk = false;
        RE::BSTriShape* geo = nullptr;   // the sampled geometry — its world frame owns the verts
        float lmPos[11][3]{};            // UV landmarks, BONE-LOCAL (per the table's bone id)
        float lmMesh[11][3]{};           // same points in mesh space (for markers)
        float lmErr[11]{};               // UV lookup error; >0.02 = this body may not share the layout
        bool  lmOk[11]{};
        float brAbsY = 0.f; // breast mound Y in SPINE2-local space — drives the forward SHIFT
        float buAbsY = 0.f; // cheek  mound Y in COM-local space    — drives the backward SHIFT
        bool  ok   = false;
        int   lmVert[11]{};
        int   meshSrc = 0;

        float hipX[kNumHipLm]{};
        float hipErr[kNumHipLm]{};
        bool  hipOk[kNumHipLm]{};
        bool  hipRead = false;

        std::shared_ptr<const SheathProfile> sheathProf;
        int   sheathProfN = 0;

        std::shared_ptr<const BodyDiskCore::RingProfile> ringProf;
        std::string meshNameStr;
        int         nVerts = 0;

        std::shared_ptr<const BodyDiskCore::ButtHull> buttHull;
        std::shared_ptr<const BodyDiskCore::HipHull>  hipHull;
        std::shared_ptr<const BodyDiskCore::HipSkin>  hipSkin;
        std::shared_ptr<const BodyDiskCore::SkinCloud> skinCloud;
        std::shared_ptr<const WcEpFit::Skin>           epSkin;
    };
    static bool SampleBoneBands(RE::Actor* actor, std::uint32_t id, BoneBands& out, bool verbose,
                                const RE::BSGeometry* const* exclude = nullptr, int nExclude = 0);

    static bool MeasureVertexSet(RE::Actor* actor, std::uint32_t id, const BodyDiskCore::VertexSet& vs, BoneBands& out,
                                 std::chrono::steady_clock::time_point t0);

    struct MeasureIn;
    struct DiskIo;
    static bool MeasureVertexSet(const MeasureIn& in, std::uint32_t id, const BodyDiskCore::VertexSet& vs, BoneBands& out, std::chrono::steady_clock::time_point t0, DiskIo& io);

    static inline float HalfToFloat(std::uint16_t h)
    {
        const std::uint32_t s = (h & 0x8000u) << 16;
        std::uint32_t e = (h >> 10) & 0x1Fu, m = h & 0x3FFu, f;
        if (e == 0) {
            if (!m) f = s;
            else { e = 113; while (!(m & 0x400u)) { m <<= 1; --e; } m &= 0x3FFu; f = s | (e << 23) | (m << 13); }
        } else if (e == 31) f = s | 0x7F800000u | (m << 13);
        else f = s | ((e + 112u) << 23) | (m << 13);
        float out; std::memcpy(&out, &f, 4); return out;
    }

    struct BodyMesh {
        RE::BSTriShape*     geo = nullptr;
        const std::uint8_t* data = nullptr;
        int  n = 0; int stride = 16; bool half = false; bool dynamic = false;
        RE::NiSkinInstance*  skinInst = nullptr;   // bones[] palette (bone-anchor test)
        RE::NiSkinPartition* skinPart = nullptr;   // partition[0].bones = local->global map
        int src = 0;
    };
    // SELF-CALIBRATING DECODE (2026-07-18e): the in-game probes showed vertexDesc cannot be
    // trusted blindly (declared half decode produced ±65k coordinate garbage). Decode 24 spread
    // verts under a candidate (stride, precision); accept only body-plausible output: finite,
    // |coord| < 500u, real z spread. The first interpretation that passes wins.
    static bool PlausibleDecode(const std::uint8_t* data, int n, int stride, bool half);
    static inline void MeshPos(const BodyMesh& bm, int i, float out[3])
    {
        const std::uint8_t* p = bm.data + static_cast<std::size_t>(i) * bm.stride;
        if (bm.half) {
            const std::uint16_t* h = reinterpret_cast<const std::uint16_t*>(p);
            out[0] = HalfToFloat(h[0]); out[1] = HalfToFloat(h[1]); out[2] = HalfToFloat(h[2]);
        } else {
            const float* f = reinterpret_cast<const float*>(p);
            out[0] = f[0]; out[1] = f[1]; out[2] = f[2];
        }
    }
    static bool PlausibleDecode(const std::uint8_t* data, int n, int stride, bool half)
    {
        if (!data || n < 24 || stride < (half ? 8 : 12) || stride > 96) return false;
        float mnz = 1e9f, mxz = -1e9f;
        for (int k = 0; k < 24; ++k) {
            const int i = static_cast<int>(static_cast<std::int64_t>(k) * (n - 1) / 23);
            const std::uint8_t* p = data + static_cast<std::size_t>(i) * stride;
            float v[3];
            if (half) {
                const std::uint16_t* h = reinterpret_cast<const std::uint16_t*>(p);
                v[0] = HalfToFloat(h[0]); v[1] = HalfToFloat(h[1]); v[2] = HalfToFloat(h[2]);
            } else {
                const float* f = reinterpret_cast<const float*>(p);
                v[0] = f[0]; v[1] = f[1]; v[2] = f[2];
            }
            for (float c : v)
                if (!std::isfinite(c) || c < -500.f || c > 500.f) return false;
            if (v[2] < mnz) mnz = v[2]; if (v[2] > mxz) mxz = v[2];
        }
        return (mxz - mnz) > 5.f;                          // real geometry has vertical spread
    }

    // ★★ THE FULL-EXTENT GUARD (2026-07-21, CTD in Solitude — crash-2026-07-21-21-26-59).
    // Second access violation of the SAME class: movss xmm1,[r10+r9+0x04] deep inside the
    // FindBodyMesh recursion, reading a vertex off the end of a buffer. The 07-20 fix (ban
    // BSDynamicTriShape) was TOO NARROW — a plain STATIC BSTriShape can also report a
    // vertexCount larger than its real allocation, and PlausibleDecode only ever probes 24
    // spread verts near the head, which says NOTHING about the buffer's LENGTH (Ledger 10b,
    // written after the first crash and not fully applied — this is that lesson, enforced).
    // VirtualQuery is the only honest answer: ask the OS whether the ENTIRE n*stride extent is
    // committed and readable BEFORE anything walks it. No count from geometry data is trusted.
    static bool ExtentReadable(const void* base, std::size_t bytes)
    {
        if (!base || bytes == 0) return false;
        auto addr = reinterpret_cast<const std::uint8_t*>(base);
        std::size_t covered = 0;
        while (covered < bytes) {
            MEMORY_BASIC_INFORMATION mbi{};
            if (::VirtualQuery(addr + covered, &mbi, sizeof(mbi)) != sizeof(mbi)) return false;
            if (mbi.State != MEM_COMMIT) return false;
            constexpr DWORD kNoRead = PAGE_NOACCESS | PAGE_GUARD;
            if (mbi.Protect == 0 || (mbi.Protect & kNoRead)) return false;
            const auto regionEnd = reinterpret_cast<const std::uint8_t*>(mbi.BaseAddress) + mbi.RegionSize;
            const std::size_t adv = static_cast<std::size_t>(regionEnd - (addr + covered));
            if (adv == 0) return false;
            covered += adv;
        }
        return true;
    }

    // Try every candidate interpretation of a raw buffer; first PLAUSIBLE one wins.
    static bool TryRawBuffer(const std::uint8_t* data, int n, int strideA, int strideB,
                             bool declaredHalf, BodyMesh& bm)
    {
        if (!data || n < 500) return false;
        const int  strides[2] = { strideA, strideB };
        const bool halves[2]  = { declaredHalf, !declaredHalf };
        for (int si = 0; si < 2; ++si) {
            const int st = strides[si];
            if (st <= 0 || (si == 1 && st == strides[0])) continue;
            // ★ FULL-EXTENT CHECK FIRST: the whole n*stride span must be committed+readable, or
            // the count is a lie and no amount of head-probing makes the walk safe (the Solitude
            // CTD). Cheap: one VirtualQuery per contiguous region, once per candidate mesh.
            if (!ExtentReadable(data, static_cast<std::size_t>(n) * static_cast<std::size_t>(st)))
                continue;
            for (bool hf : halves)
                if (PlausibleDecode(data, n, st, hf)) {
                    bm.data = data; bm.n = n; bm.stride = st; bm.half = hf; bm.dynamic = false;
                    return true;
                }
        }
        return false;
    }

    static bool ResolveMeshSource(RE::BSGeometry* geom, BodyMesh& bm, bool dynViaSkin = false)
    {

        if (PpbDecal::SkipDecal(geom, 0, "mesh source")) return false;
        const auto type = geom->GetType().get();
        if (type != RE::BSGeometry::Type::kTriShape && type != RE::BSGeometry::Type::kDynamicTriShape)
            return false;
        auto* tri = static_cast<RE::BSTriShape*>(geom);
        bm.geo = tri;
        const std::uint32_t vc = tri->GetTrishapeRuntimeData().vertexCount;
        // ★ DYNAMIC-TRISHAPE PATH DELETED (2026-07-20, CTD crash-2026-07-20-16-06-36): VR bodies
        // are NEVER BSDynamicTriShape (proven 2026-07-18 — morphs regenerate the STATIC buffer);
        // the only dynamic shapes are FACEGEN parts, and their vertexCount LIES (Auri's
        // "auriantlers" read 64,399) — PlausibleDecode probes only the buffer head, then the
        // full bbox pass walked ~1MB off the real allocation → EXCEPTION_ACCESS_VIOLATION at
        // PPB.dll+0x40914 inside the candidate scan. Excluding dynamic shapes entirely means the
        // scan can never touch a facegen buffer again.
        // ── 2026-07-23 HEAD EXCEPTION (dynViaSkin): the 19:08 dump showed every facegen part
        // (head, overlays, eyes, brows, mouth) rejected RIGHT HERE — they are dynamic trishapes,
        // and this guard fired before the SKINNED path below ever ran. The skinned path never
        // touches the lying vertexCount or the dynamic buffer: it uses the skin partition's OWN
        // count and OWN buffer, span-verified. So the head sampler may fall through to it, and
        // ONLY to it — the dynamic-buffer probe that caused the 07-20 CTD stays deleted.
        if (type == RE::BSGeometry::Type::kDynamicTriShape && !dynViaSkin)
            return false;
        const bool dynSkinOnly = (type == RE::BSGeometry::Type::kDynamicTriShape);
        auto& gr = geom->GetGeometryRuntimeData();
        if (auto* si0 = gr.skinInstance.get()) { bm.skinInst = si0; bm.skinPart = si0->skinPartition.get(); }
        auto tryRender = [&]() -> bool {
            auto* rd = gr.rendererData;
            if (dynSkinOnly || !rd || !rd->rawVertexData || vc < 500) return false;
            const int n = vc < 65535 ? static_cast<int>(vc) : 65535;
            auto vdG = gr.vertexDesc; auto vdR = rd->vertexDesc;
            if (!TryRawBuffer(rd->rawVertexData, n,
                              static_cast<int>(vdR.GetSize()), static_cast<int>(vdG.GetSize()),
                              !vdR.HasFlag(RE::BSGraphics::Vertex::VF_FULLPREC), bm))
                return false;
            bm.src = 1;
            return true;
        };
        // SKINNED path (2026-07-18d): skinned meshes (bodies, hair, outfits) keep the SHARED
        // full-mesh vertex buffer on partition[0].buffData; NiSkinPartition::vertexCount is the
        // true whole-mesh count (the geometry's own count is garbage for skinned shapes).
        auto trySkin = [&]() -> bool {
            auto* si = gr.skinInstance.get();
            auto* sp = si ? si->skinPartition.get() : nullptr;
            if (!sp || sp->numPartitions == 0 || sp->vertexCount < 500) return false;
            auto& part = sp->partitions[0];
            if (!part.buffData || !part.buffData->rawVertexData) return false;
            const int n = sp->vertexCount < 65535 ? static_cast<int>(sp->vertexCount) : 65535;
            auto vdB = part.buffData->vertexDesc; auto vdP = part.vertexDesc;
            if (!TryRawBuffer(part.buffData->rawVertexData, n,
                              static_cast<int>(vdB.GetSize()),
                              static_cast<int>(vdP.GetSize()),
                              !vdB.HasFlag(RE::BSGraphics::Vertex::VF_FULLPREC), bm))
                return false;
            bm.src = 2;
            return true;
        };

        if (ObjectHold::LmMeshSkinFirst() && bm.skinPart) {
            if (trySkin()) return true;
            return tryRender();
        }
        if (tryRender()) return true;
        return trySkin();
    }

    static void MeshSourceReceipt(std::uint32_t id, RE::BSTriShape* tri, int vi, int readSrc)
    {
        if (!tri) return;
        auto& gr = tri->GetGeometryRuntimeData();
        const std::uint32_t vc = tri->GetTrishapeRuntimeData().vertexCount;
        auto fmtP = [](const BodyMesh& b, int i) -> std::string {
            if (!b.data || i < 0 || i >= b.n) return "-";
            float p[3]; MeshPos(b, i, p);
            return fmt::format("({:.2f},{:.2f},{:.2f})", p[0], p[1], p[2]);
        };
        BodyMesh rb; bool rOk = false;
        auto* rd = gr.rendererData;
        if (rd && rd->rawVertexData && vc >= 500) {
            const int n = vc < 65535 ? static_cast<int>(vc) : 65535;
            rOk = TryRawBuffer(rd->rawVertexData, n, static_cast<int>(rd->vertexDesc.GetSize()),
                               static_cast<int>(gr.vertexDesc.GetSize()),
                               !rd->vertexDesc.HasFlag(RE::BSGraphics::Vertex::VF_FULLPREC), rb);
        }
        BodyMesh sb; bool sOk = false;
        auto* si = gr.skinInstance.get();
        auto* sp = si ? si->skinPartition.get() : nullptr;
        if (sp && sp->numPartitions > 0 && sp->vertexCount >= 500 &&
            sp->partitions[0].buffData && sp->partitions[0].buffData->rawVertexData) {
            auto& part = sp->partitions[0];
            const int n = sp->vertexCount < 65535 ? static_cast<int>(sp->vertexCount) : 65535;
            sOk = TryRawBuffer(part.buffData->rawVertexData, n, static_cast<int>(part.buffData->vertexDesc.GetSize()),
                               static_cast<int>(part.vertexDesc.GetSize()),
                               !part.buffData->vertexDesc.HasFlag(RE::BSGraphics::Vertex::VF_FULLPREC), sb);
        }

        BodyMesh bb; bool bOk = false; std::uint32_t baseSize = 0; bool hasShapeData = false;
        if (auto* ed = tri->GetExtraData(RE::BSFixedString("SHAPEDATA"))) {
            const auto* rtti = ed->GetRTTI();
            if (rtti && rtti->name && std::strcmp(rtti->name, "NiBinaryExtraData") == 0) {
                hasShapeData = true;
                const auto* raw = reinterpret_cast<const std::uint8_t*>(ed);
                const std::uint8_t* base = nullptr;
                std::memcpy(&base, raw + 0x18, sizeof(base));
                std::memcpy(&baseSize, raw + 0x20, sizeof(baseSize));
                if (base && sOk && baseSize >= static_cast<std::uint32_t>(sb.n) * static_cast<std::uint32_t>(sb.stride) &&
                    ExtentReadable(base, static_cast<std::size_t>(sb.n) * static_cast<std::size_t>(sb.stride))) {
                    bb = sb; bb.data = base; bOk = true;
                }
            }
        }
        auto countDiff = [](const BodyMesh& a, const BodyMesh& b) -> int {
            if (!a.data || !b.data || a.n != b.n) return -1;
            int k = 0; float p[3], q[3];
            for (int i = 0; i < a.n; ++i) {
                MeshPos(a, i, p); MeshPos(b, i, q);
                if (std::fabs(p[0] - q[0]) > 1e-3f || std::fabs(p[1] - q[1]) > 1e-3f || std::fabs(p[2] - q[2]) > 1e-3f) ++k;
            }
            return k;
        };
        const int movedSkin = (sOk && bOk) ? countDiff(sb, bb) : -1;
        const int diffRS    = (sOk && rOk) ? countDiff(rb, sb) : -1;
        logger::info("MESHSRC {:08X} '{}' measured from the {} | render copy: {} | skin copy: {} | RaceMenu base copy (SHAPEDATA): {} | "
                     "landmark vert {}: render={} skin={} base={} | skin moved vs base: {} of {} verts | render vs skin differ: {} verts",
                     id, tri->name.c_str(),
                     readSrc == 2 ? "SKIN copy" : readSrc == 1 ? "RENDER copy" : "?",
                     rOk ? fmt::format("n={} stride={} {}", rb.n, rb.stride, rb.half ? "half" : "full")
                         : fmt::format("none (rd={} raw={} vc={})", (void*)rd, rd ? (void*)rd->rawVertexData : nullptr, vc),
                     sOk ? fmt::format("part={} n={} stride={} {}", (void*)sp, sb.n, sb.stride, sb.half ? "half" : "full")
                         : fmt::format("none (part={})", (void*)sp),
                     hasShapeData ? (bOk ? fmt::format("present, {} bytes", baseSize) : fmt::format("present but unreadable ({} bytes)", baseSize))
                                  : "ABSENT (RaceMenu never morphed this shape)",
                     vi, fmtP(rb, vi), fmtP(sb, vi), fmtP(bb, vi),
                     movedSkin < 0 ? std::string("?") : std::to_string(movedSkin), sOk ? sb.n : 0,
                     diffRS < 0 ? std::string("?") : std::to_string(diffRS));
    }

    // The body = the largest readable trishape with a BODY-LIKE HEIGHT (z-span ~100u vs a head's
    // ~25u vs origin-centered garment spaces). verbose=true logs every candidate + its source.
    // ★ 2026-09-03: `exclude` widened from ONE pointer to a LIST so the caller can walk DOWN the
    // candidates largest-first (the Carmella case: boot chains 37,712 > FakeOverlay 16,247 >
    // her real body 15,460). A single pointer could only skip one mesh and then re-picked the
    // original winner on the next try.
    static bool IsExcluded(const RE::BSGeometry* g, const RE::BSGeometry* const* ex, int nEx) {
        for (int i = 0; i < nEx; ++i) if (ex[i] == g) return true;
        return false;
    }
    static bool FindBodyMesh(RE::Actor* actor, BodyMesh& out, bool verbose = false,
                             const RE::BSGeometry* const* exclude = nullptr, int nExclude = 0)
    {
        auto* root = actor ? actor->Get3D() : nullptr;
        if (!root) return false;
        out = BodyMesh{};
        int bestN = 4000;                                  // reject anything smaller than a body
        const RE::NiPoint3 anchor = root->world.translate; // the ACTOR's world position
        struct Rec {
            static void Walk(RE::NiAVObject* obj, const RE::NiPoint3& anchor, BodyMesh& best, int& bestN, bool verbose, int depth, const RE::BSGeometry* const* exclude, int nExclude,
                             std::vector<std::string>& undrawn, std::uint32_t baseId, std::vector<std::string>& npcSkipped) {
                if (!obj || depth > 40) return;

                if (PpbDecal::SkipDecal(obj, 0, "BodyScale body-mesh scan")) return;
                if (auto* geom = obj->AsGeometry(); geom && !IsExcluded(geom, exclude, nExclude)) {

                    bool overlay = false;
                    if (const char* nm = geom->name.c_str())
                        for (const char* s = nm; *s; ++s)
                            if (_strnicmp(s, "overlay", 7) == 0 || _strnicmp(s, "ovl", 3) == 0) {
                                overlay = true; break;
                            }

                    if (!overlay && ObjectHold::NpcSkipMesh(baseId, geom->name.c_str())) {
                        overlay = true;
                        if (npcSkipped.size() < 32) npcSkipped.emplace_back(geom->name.c_str() ? geom->name.c_str() : "?");
                    }
                    if (!overlay) {
                        const RE::NiPoint3& gw = geom->world.translate;
                        const float ddx = gw.x - anchor.x, ddy = gw.y - anchor.y, ddz = gw.z - anchor.z;
                        if (ddx * ddx + ddy * ddy + ddz * ddz > 200.f * 200.f) overlay = true;
                    }

                    if (!overlay && !geom->GetGeometryRuntimeData().shaderProperty) {
                        overlay = true;
                        if (auto* t = geom->AsTriShape(); t && t->GetTrishapeRuntimeData().vertexCount >= 4000 && undrawn.size() < 8)
                            undrawn.emplace_back(geom->name.c_str() ? geom->name.c_str() : "?");
                    }
                    BodyMesh bm;
                    if (!overlay && ResolveMeshSource(geom, bm)) {
                        float lo = 1e9f, hi = -1e9f, p[3];
                        for (int i = 0; i < bm.n; ++i) {
                            MeshPos(bm, i, p);
                            if (p[2] < lo) lo = p[2]; if (p[2] > hi) hi = p[2];
                        }
                        const float zspan = hi - lo;
                        if (verbose)
                            logger::info("  CAND '{}' vc={} src={} stride={} zspan={:.1f} zmin={:.1f}",
                                         bm.geo->name.c_str(), bm.n,
                                         bm.dynamic ? "dyn" : (bm.half ? "raw-half" : "raw-full"),
                                         bm.stride, zspan, lo);
                        if (bm.n > bestN && zspan >= 55.f && zspan <= 145.f && lo > -10.f && lo < 45.f) {
                            bestN = bm.n; best = bm;
                        }
                    } else if (verbose && geom->AsTriShape()) {
                        auto* t = static_cast<RE::BSTriShape*>(geom);
                        const std::uint32_t vc = t->GetTrishapeRuntimeData().vertexCount;
                        if (vc >= 4000)
                            logger::info("  CAND '{}' vc={} UNREADABLE (no dyn/raw vertex data)",
                                         t->name.c_str(), vc);
                    }
                }
                if (auto* node = obj->AsNode())
                    for (auto& c : node->GetChildren())
                        if (auto* cp = c.get()) Walk(cp, anchor, best, bestN, verbose, depth + 1, exclude, nExclude, undrawn, baseId, npcSkipped);
            }
        };
        std::vector<std::string> undrawn, npcSkipped;
        const std::uint32_t baseId = (actor->GetActorBase() ? actor->GetActorBase()->GetFormID() : 0u);
        Rec::Walk(root, anchor, out, bestN, verbose, 0, exclude, nExclude, undrawn, baseId, npcSkipped);

        if (!npcSkipped.empty()) {
            static std::unordered_set<std::uint32_t> s_skipSaid;
            if (s_skipSaid.size() > 512) s_skipSaid.clear();
            if (s_skipSaid.insert(actor->GetFormID()).second)
                logger::info("BodyScale {:08X} npcSkipMesh: {} shape(s) of hers are NEVER MEASURED ('{}'{}) - PPB_skeletons.txt line for her "
                             "base {:08X}; the next readable shape is measured, else her last good record is kept",
                             actor->GetFormID(), npcSkipped.size(), npcSkipped.front(), npcSkipped.size() > 1 ? " ..." : "", baseId);
        }

        if (!undrawn.empty()) {
            static std::unordered_set<std::uint64_t> s_undrawnSaid;
            if (s_undrawnSaid.size() > 512) s_undrawnSaid.clear();
            const std::uint32_t aid = actor->GetFormID();
            for (const auto& u : undrawn) {
                const std::uint64_t key = (static_cast<std::uint64_t>(aid) << 32) ^ static_cast<std::uint32_t>(std::hash<std::string>{}(u));
                if (s_undrawnSaid.insert(key).second)
                    logger::info("BodyScale {:08X} skipped '{}' - it is NEVER DRAWN (no shader: an SMP collision proxy of an outfit or cloak), "
                                 "not her skin", aid, u);
            }
        }
        return out.geo != nullptr;
    }

    // Four passes over the verts (16-byte stride, pos = first 3 floats — the head-measure
    // contract): 1) bbox + plausibility, 2) centroids, 2b) protrusion anchors, 3) girths.
    // REVIEW-REWORKED 2026-07-18 (verified against the real 3BA meshes by the review agents):
    //  · breasts/butt = back/front-anchored PROTRUSION (pure Y), not radius-from-centroid — the
    //    density centroid CHASES the breast mass and the old measure read the arm-split gate
    //    (ZERO slim→curvy sensitivity on the real femalebody nifs).
    //  · arm split is z-AWARE (arms never reach below mid-torso; hips/thighs never above it) and
    //    the default MeshArmFrac widened 0.35→0.55 so wide chests/hips never clip at the gate.
    //  · arms = |Δy| front-back thickness (the bind pose hangs arms diagonally — a radial measure
    //    in (y,z) read the band's own z-length, not the arm).
    //  · mesh-space plausibility (zSpan 55..145u, zmin −10..45u) rejects foreign-space garments.
    // ── THE SPINE2 BIND CONSTANT (2026-07-20 v2) ──────────────────────────────────────────
    // breastZrel = mound front-mass Z − this constant. Body meshes are authored in the SKELETON's
    // bind space (the same space the raw verts live in), and every PPB female skeleton shares an
    // IDENTICAL chain (half-dragon verified 0.0000u; draenei/orc byte-copies) — so spine2's bind
    // Z is ONE number, derived offline from skeleton_female.nif by accumulating the parent chain
    // (tools/ppb-scratch/derive_neutrals.py). This replaces the v1 runtime NiSkinData skinToBone
    // read, which returned GARBAGE in-game (nan / ±1e37 / zeros — the engine does not populate
    // those legacy transforms for BSTriShape skinning; caught live 2026-07-20). Hoof-invariant
    // by construction: the mesh BOTTOM never enters the math.
    static constexpr float kSpine2BindZ = 91.2488f;
    // ★ ABSOLUTE-POSITION anchors (2026-07-21, the Clove finding). Wall-relative protrusion is the
    // right measure for SIZE but is BLIND TO POSITION by construction — two women whose breasts bulge
    // equally from their own chest wall read identical even when one's wall sits 1.5u deeper. The
    // capsule is placed in BONE-local space, so the SHIFT needs the mound's absolute offset from the
    // bone it hangs on. Derived offline from skeleton_female.nif by parent-chain accumulation
    // (same method as kSpine2BindZ): Spine2 bind=(0,-5.2570,91.3157) · COM bind=(0,0,68.9113).
    static constexpr float kSpine2BindY = -5.2570f;

    static constexpr float kSpine2FrameZ = 91.3157f;   // spine2 NODE bind (pure anatomy)
    static constexpr float kBodyFrameZOffset = 6.22f;  // node -> ragdoll-body frame, apply on PLACEMENT
    static constexpr float kComFrameZ    = 68.9113f;   // COM bind; offset NOT yet eye-verified
    // belly/waist must reference their OWN joint, not spine2 (user rule 2026-07-22)
    static constexpr float kSpine1FrameZ = 81.4516f, kSpine1BindY = -5.2398f;
    static constexpr float kSpine0FrameZ = 72.7029f, kSpine0BindY = -5.2398f;
    struct UvLandmark { const char* name; float u, v; int bone; };  // bone 0 = spine2, 1 = COM
    static constexpr UvLandmark kUvLandmarks[] = {
        { "R_nipple",     0.424242f, 0.698242f, 0 },   // 0  breast tip
        { "R_breast_up",  0.424242f, 0.662100f, 0 },   // 1  breast UPPER edge  }- thickness/cup
        { "R_breast_dn",  0.424242f, 0.740200f, 0 },   // 2  breast LOWER edge  }
        { "chest_center", 0.500000f, 0.705550f, 0 },   // 3  sternum BETWEEN the breasts = the true
                                                       //    chest reference: breast SIZE is the tip
                                                       //    MINUS this, so a broad chest with small
                                                       //    breasts cannot read as a big bust.
        { "belly",        0.500000f, 0.820310f, 2 },   // 4  -> SPINE1
        { "waist",        0.500000f, 0.878900f, 3 },   // 5  -> SPINE0
        { "butt_cheek",   0.048828f, 0.649902f, 1 },   // 6  COM
        // ── LIMBS (2026-07-23, user-supplied UVs). Two points per limb: the PAIR is the
        // measurement — the distance between them is the limb's girth chord at that band, which
        // is all a long-bone capsule needs (arms/legs grow in RADIUS ONLY, never in length).
        { "R_leg_a",      0.278320f, 0.781250f, 4 },   // 7  -> R Thigh  }- same V: one height,
        { "R_leg_b",      0.112300f, 0.781250f, 4 },   // 8  -> R Thigh  }  two points around it
        { "R_arm_a",      0.244140f, 0.561520f, 5 },   // 9  -> R UpperArm }- same U: sampled up
        { "R_arm_b",      0.244140f, 0.419920f, 5 },   // 10 -> R UpperArm }  the arm's length
    };
    static constexpr int kNumUvLandmarks = 11;
    enum : int { kLmNipple = 0, kLmBrUp, kLmBrDn, kLmChest, kLmBelly, kLmWaist, kLmButt,
             kLmLegA, kLmLegB, kLmArmA, kLmArmB };
    static constexpr float kComBindY    =  0.0000f;   // cheeks hang off COM
    // LIMB bind frames (2026-07-23, offline pynifly parent-chain accumulation on the
    // shipped PPB skeleton_female.nif — the same method that produced the spine values,
    // re-validated against them in the same run).
    static constexpr float kRThighFrameZ = 68.9113f, kRThighBindY = 0.0004f, kRThighBindX = 6.6151f;
    static constexpr float kRUArmFrameZ  = 106.5231f, kRUArmBindY  = -5.2289f, kRUArmBindX = 12.9690f;
    // ── LIMB BIND ROTATIONS (2026-07-23). Spine bones are unrotated, so 'bone-local' there is
    // just mesh-minus-bind. LIMB bones are ROTATED — the thigh's local +Z points DOWN the leg —
    // so the capsule frame is NOT the translation-only frame and the landmark must be turned
    // into it: bone_local = R^T * (vertex - bind). Without this the leg landmark reads Z ~-21
    // while the thigh capsule lives at Z -6..+27, and nothing lines up.
    static constexpr float kRThighRot[3][3] = {{-0.9943f, 0.0414f, 0.0985f},
                                               { 0.0379f, 0.9986f,-0.0368f},
                                               {-0.0999f,-0.0329f,-0.9945f}};
    static constexpr float kRUArmRot[3][3]  = {{-0.9073f, 0.0771f, 0.4133f},
                                               { 0.0874f, 0.9962f, 0.0059f},
                                               {-0.4113f, 0.0415f,-0.9106f}};
    static constexpr const char* kLmBoneName[6] =
        { "spine2", "COM", "spine1", "spine0", "RThigh", "RUpperArm" };

    static constexpr UvLandmark kUvLandmarksMale[kNumUvLandmarks] = {
        { "R_nipple",     -1.f, -1.f, 0 },              // 0  ABSENT — no male breast channel
        { "R_breast_up",  -1.f, -1.f, 0 },              // 1  ABSENT
        { "R_breast_dn",  -1.f, -1.f, 0 },              // 2  ABSENT
        // ★ 2026-08-22 PASS 2 — USER-PICKED off the real male atlas, resolved against the TRUE
        // winning mesh `Bodyslide Output/.../malebody_1.nif` (shape "HIMBO - Body", 11007 verts).
        // ⚠ The pass-1 values these replace were derived on `PG Patcher Output/.../ashe - fire and
        // blood/malebody_1.nif` — a FOLLOWER-SPECIFIC body at a custom path, 9307 verts. Table AND
        // neutrals were both wrong, and consistently so, which is why nothing looked broken.
        // V here is RAW MESH V. The picker reports flipped V; table V = 1 - picker V.
        { "chest_center", 0.500890f, 0.667550f, 0 },    // 3  upper chest, centreline
        { "belly",        0.500000f, 0.775225f, 2 },    // 4  -> SPINE1 (pass 3, 2026-08-22:
                                                        //    walked down live vs the pivot-
                                                        //    corrected probe; world z 86.59)
        { "waist",        0.500890f, 0.844300f, 3 },    // 5  -> SPINE0
        { "butt_cheek",   0.472371f, 0.155440f, 1 },    // 6  COM — right glute; LATERAL only
        { "R_leg_a",      0.190731f, 0.709533f, 4 },    // 7  thigh FRONT }- chord = FRONT-BACK
        { "R_leg_b",      0.098734f, 0.707750f, 4 },    // 8  thigh BACK  }  thickness (pass 1 was
                                                        //    an outer/inner GIRTH chord — changed)
        { "R_arm_a",      0.238859f, 0.570410f, 5 },    // 9  arm front }- front-back thickness,
        { "R_arm_b",      0.240294f, 0.469501f, 5 },    // 10 arm rear  }  the file's arm rule
    };

    static constexpr float kSpine2FrameZM = 91.2488f, kSpine2BindYM = -5.9318f;
    static constexpr float kSpine1FrameZM = 81.4433f, kSpine1BindYM = -4.8585f;
    static constexpr float kSpine0FrameZM = 72.7029f, kSpine0BindYM = -5.2399f;

    // ONE definition of "male" for the whole ReShape path — the same base read every other
    // male gate in this file uses. A null base counts as female (the safe, unchanged route).
    static bool IsMaleShape(RE::Actor* actor)
    {
        auto* base = actor ? actor->GetActorBase() : nullptr;
        return base && !base->IsFemale();
    }

    // == HEAD NOSE SAMPLER (2026-07-23) -- DIAGNOSTIC-FIRST, the probe method that cracked the
    // body. The head is SEPARATE facegen geometry the body finder rejects by design (too few
    // verts, wrong height span), so it gets its own walk. Every head-plausible candidate is
    // logged with its nose-UV resolve so the in-game look tells us which mesh is the real head
    // and which space its vertices live in -- measured, never assumed.
    //   * facegen sculpts move VERTICES, never UVs -> one nose UV = the same anatomical point on
    //     every human head, custom sculpts and High Poly Head included (HPH shares the layout).
    //   * beast heads use different UV layouts -> uvErr rejects loudly -> extent fallback stands.
    //   * head bind (0, -1.5475, 120.3436), rotation ~identity -- an UNROTATED frame, no limb trap.
    static constexpr float kHeadBindX = 0.f, kHeadBindY = -1.5475f, kHeadBindZ = 120.3436f;
    // Head BODY-frame offset (2026-07-24, eye-measured): the chin->nose probe rod needed
    // +1.5u Z to sit on the face, so the head ragdoll body frame sits ~1.5u BELOW the head
    // node (same phenomenon as spine2's 6.22). Irrelevant for RADIUS scaling; required for
    // any future head capsule PLACEMENT work.
    static constexpr float kHeadBodyFrameZOffset = 1.5f;

    struct HoleFile;
    static bool ReadGameFile(const std::string& a_path, std::vector<std::uint8_t>& out);
    static void DiskSay(const std::string& a_line, bool a_debug = false)
    {
        if (a_debug) logger::debug("{}", a_line);
        else logger::info("{}", a_line);
    }
    struct DiskIo {
        bool                                      worker{ false };
        bool                                      mute{ false };
        int                                       holeKey{ 0 };
        bool                                      say107{ false };
        bool                                      headLe{ false };
        float                                     uv[11][2]{};
        HoleFile*                                 holeTo{ nullptr };
        std::vector<std::string>                  absent;
        bool                                      toMain{ false };
        std::string                               missing;
        std::vector<std::string>                  lines;
        bool Read(const std::string& a_path, std::vector<std::uint8_t>& out)
        {
            if (!worker) return ReadGameFile(a_path, out);
            out.clear();
            if (toMain || std::find(absent.begin(), absent.end(), a_path) != absent.end()) return false;
            if (GameFile::ReadLoose(a_path, out)) return true;
            toMain  = true;
            missing = a_path;
            return false;
        }
        void Say(const std::string& a_line, bool a_debug = false)
        {
            if (mute) return;
            if (!worker) return DiskSay(a_line, a_debug);
            lines.push_back((a_debug ? "d" : "i") + a_line);
        }
    };
    static DiskIo DiskIoNow();

    static void HeadFromLe(std::vector<std::uint8_t>& buf, const std::string& a_path, const char* a_for, DiskIo& io)
    {
        if (!io.headLe || !PpbLeHead::Is(buf.data(), buf.size())) return;
        const auto                t0 = std::chrono::steady_clock::now();
        std::vector<std::uint8_t> se;
        std::string               why;
        const bool                ok = PpbLeHead::ToSe(buf.data(), buf.size(), se, why);
        const double              us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        if (ok) {
            io.Say(fmt::format("LEHEAD '{}': an old Skyrim LE head file, read as the SE file it would be for {} (headLeFile 1; {} -> {} bytes in memory, {:.0f} us)", a_path, a_for, buf.size(), se.size(), us));
            buf.swap(se);
        } else
            io.Say(fmt::format("LEHEAD '{}': an old Skyrim LE head file, NOT read for {} - {} (as before headLeFile)", a_path, a_for, why));
    }

    // ══ FACEGEN FROM DISK (2026-07-24, "no half measures") ══════════════════════════════════
    // Runtime facegen head positions are GPU-only in VR (measured: dynamicData null, no render
    // buffer, partition buffer = UV+skinning only). But the BAKED facegen NIF on disk carries
    // them: each BSDynamicTriShape block ends in [u32 dynSize][nv float4 positions] with
    // dynSize == nv*16 and the block ending exactly after — validated on real files, where the
    // arithmetic (112112 = 7007*16, +124 == block end) identified the layout beyond doubt.
    // Positions are BODY-SPACE (z ~93-133). UVs come from the RUNTIME partition buffer; the
    // pairing key is VERTEX COUNT EQUALITY (renderer pairs the same two streams by index — a
    // mismatched order would render every face scrambled, so index identity is load-bearing
    // for the game itself, not just for us).
    // Read through BSResourceNiBinaryStream = the game's own resource stack, so BSA-packed
    // facegen (vanilla NPCs) resolves exactly like loose files.
    struct FaceGenBlock {
        int nv = 0; std::vector<float> xyz;

        float cen[3] = {};
        float boundR = 0.f;
        bool  bodySp = false;
    };
    struct FaceGenFile  {
        bool tried = false; std::vector<FaceGenBlock> blocks;

        float eyeSpacing = 0.f; int eyeNv = 0; bool eyeOk = false;
    };
    static std::unordered_map<std::uint32_t, FaceGenFile> s_facegen;

    static void FaceGenBlockShape(FaceGenBlock& b)
    {
        b.boundR = 0.f; b.cen[0] = b.cen[1] = b.cen[2] = 0.f; b.bodySp = false;
        const int n = b.nv;
        if (n <= 0 || b.xyz.size() < static_cast<std::size_t>(n) * 3) return;
        double sx = 0.0, sy = 0.0, sz = 0.0; float zmin = 1e9f;
        for (int i = 0; i < n; ++i) {
            const float* p = &b.xyz[static_cast<std::size_t>(i) * 3];
            if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) return;
            sx += p[0]; sy += p[1]; sz += p[2];
            if (p[2] < zmin) zmin = p[2];
        }
        const float cx = static_cast<float>(sx / n), cy = static_cast<float>(sy / n), cz = static_cast<float>(sz / n);
        float r2 = 0.f;
        for (int i = 0; i < n; ++i) {
            const float* p = &b.xyz[static_cast<std::size_t>(i) * 3];
            const float dx = p[0] - cx, dy = p[1] - cy, dz = p[2] - cz;
            const float q = dx * dx + dy * dy + dz * dz;
            if (q > r2) r2 = q;
        }
        b.boundR = std::sqrt(r2);
        b.bodySp = zmin > 60.f;
        b.cen[0] = cx - (b.bodySp ? kHeadBindX : 0.f);
        b.cen[1] = cy - (b.bodySp ? kHeadBindY : 0.f);
        b.cen[2] = cz - (b.bodySp ? kHeadBindZ : 0.f);
    }

    static bool FaceGenEyeSpacing(const FaceGenBlock& b, float& spacing)
    {
        spacing = 0.f;
        if (b.nv < 120 || b.nv > 400 || !(b.boundR > 0.f)) return false;
        if (b.cen[1] < 6.f || b.cen[1] > 10.f || b.cen[2] < 1.5f || b.cen[2] > 4.5f) return false;
        const float offX  = b.bodySp ? kHeadBindX : 0.f;
        const float rawCx = b.cen[0] + offX;
        double sl = 0.0, sr = 0.0; int nl = 0, nr = 0;
        for (int i = 0; i < b.nv; ++i) {
            const float x = b.xyz[static_cast<std::size_t>(i) * 3];
            if (x < rawCx) { sl += x; ++nl; } else { sr += x; ++nr; }
        }
        if (nl == 0 || nr == 0) return false;
        const int nmax = nl > nr ? nl : nr;
        if ((nl > nr ? nl - nr : nr - nl) > nmax / 10) return false;
        const float cxL = static_cast<float>(sl / nl) - offX, cxR = static_cast<float>(sr / nr) - offX;
        if (!(std::fabs(cxL + cxR) < 0.5f)) return false;
        const float sp = std::fabs(cxR - cxL);
        if (!(sp >= 3.5f && sp <= 6.5f)) return false;
        spacing = sp;
        return true;
    }

    static void FaceGenParse(FaceGenFile& e, const std::vector<std::uint8_t>& buf, const char* path, std::uint32_t logId, DiskIo& io);
    static const FaceGenFile& FaceGenLoad(RE::TESNPC* npc, std::uint32_t logId)
    {
        if (s_facegen.size() > 128) s_facegen.clear();

        const std::uint32_t ownFid = npc->GetFormID();
        if (auto* rootNpc = npc->GetRootFaceNPC(); rootNpc && rootNpc != npc) npc = rootNpc;
        auto& e = s_facegen[npc->GetFormID()];
        if (e.tried) return e;
        e.tried = true;
        if (npc->GetFormID() != ownFid)
            logger::info("FACEGEN {:08X} npc {:08X} takes its face from template root {:08X} -> reading the ROOT's facegen",
                         logId, ownFid, npc->GetFormID());
        // ── DEFINING-PLUGIN RESOLUTION (2026-07-24c): GetFile(0) returned NULL on Lydia and the
        // old code exited SILENTLY — cached as tried, invisible in the log, a whole pulse wasted
        // on a nothing. Two rules applied: resolve by LOAD INDEX via the data handler (the form
        // ID's top byte IS the defining plugin's load slot — no API indirection to go stale),
        // and LOG EVERY exit path. A loader that can fail quietly is a diagnostic that lies.
        const std::uint32_t fid = npc->GetFormID();
        const char* fname = nullptr;
        std::uint32_t local = 0;
        auto* dh = RE::TESDataHandler::GetSingleton();
        if ((fid >> 24) == 0xFEu) {
            local = fid & 0xFFFu;
            if (auto* f = dh ? dh->LookupLoadedLightModByIndex(
                                   static_cast<std::uint16_t>((fid >> 12) & 0xFFFu)) : nullptr)
                fname = f->fileName;
        } else {
            local = fid & 0xFFFFFFu;
            if (auto* f = dh ? dh->LookupLoadedModByIndex(
                                   static_cast<std::uint8_t>(fid >> 24)) : nullptr)
                fname = f->fileName;
        }
        if (!fname) {                                       // fallback: the form's own file list
            if (auto* file0 = npc->GetFile(0)) fname = file0->fileName;
        }
        if (!fname) {
            logger::info("FACEGEN {:08X} npc {:08X}: defining plugin UNRESOLVED (dh={} light={})",
                         logId, fid, dh != nullptr, (fid >> 24) == 0xFEu);
            return e;
        }
        char path[280];
        snprintf(path, sizeof(path),
                 "meshes\\actors\\character\\facegendata\\facegeom\\%s\\%08X.NIF",
                 fname, local);
        RE::BSResourceNiBinaryStream in(path);
        if (!in.good()) {
            logger::info("FACEGEN {:08X} '{}' NOT FOUND (loose+BSA)", logId, path);
            return e;
        }
        // ── SLURP via tell() accounting. NiBinaryStream::read returns BOOL, not bytes —
        // the first draft treated true as "1 byte" and collapsed a 2MB file into ~32 junk
        // bytes, then the parser bailed silently. Read the header (CommonLibVR-4.14.0
        // NiBinaryStream.h), never guess an API twice.
        std::vector<std::uint8_t> buf;
        buf.reserve(1 << 21);
        std::uint8_t chunk[65536];
        for (;;) {
            const std::uint32_t before = in.tell();
            const bool ok = in.read(chunk, static_cast<std::uint32_t>(sizeof(chunk)));
            const std::uint32_t after = in.tell();
            const std::uint32_t got = after - before;
            if (got) buf.insert(buf.end(), chunk, chunk + got);
            if (!ok || got == 0) break;
            if (buf.size() > (16u << 20)) break;            // 16MB hard cap
        }
        DiskIo io;
        io.headLe = ObjectHold::HeadLeFileOn();
        HeadFromLe(buf, path, "her head size", io);
        FaceGenParse(e, buf, path, logId, io);
        return e;
    }

    static void FaceGenParse(FaceGenFile& e, const std::vector<std::uint8_t>& buf, const char* path, std::uint32_t logId, DiskIo& io)
    {
        const std::uint8_t* d = buf.data();
        const std::size_t   N = buf.size();
        auto rdU32 = [&](std::size_t o2) -> std::uint32_t {
            std::uint32_t v; std::memcpy(&v, d + o2, 4); return v; };
        auto rdU16 = [&](std::size_t o2) -> std::uint16_t {
            std::uint16_t v; std::memcpy(&v, d + o2, 2); return v; };
        // every exit names its stage — a parser that fails quietly burned a pulse already
        auto bail = [&](const char* stage, std::size_t o2) {
            io.Say(fmt::format("FACEGEN {:08X} parse-fail@{} (N={} o={}) '{}'", logId, stage, N, o2, path));
        };
        std::size_t o = 0;
        while (o < N && d[o] != '\n') ++o;
        if (o + 20 > N) return bail("magic", o);
        ++o;                                                // newline
        o += 4;                                             // version
        o += 1;                                             // endian
        o += 4;                                             // user version
        const std::uint32_t nblocks = rdU32(o); o += 4;
        const std::uint32_t bsver   = rdU32(o); o += 4;
        if (nblocks == 0 || nblocks > 4096) return bail("nblocks", o);
        for (int k = 0; k < (bsver > 130 ? 4 : 3); ++k) {   // export ShortStrings
            if (o >= N) return bail("exportStr", o);
            o += 1 + d[o];
        }
        if (o + 2 > N) return bail("ntypes", o);
        const std::uint16_t ntypes = rdU16(o); o += 2;
        std::vector<bool> isDyn(ntypes, false);
        for (int t = 0; t < ntypes; ++t) {
            if (o + 4 > N) return bail("typeLen", o);
            const std::uint32_t ln = rdU32(o); o += 4;
            if (o + ln > N || ln > 256) return bail("typeStr", o);
            isDyn[t] = (std::string_view(reinterpret_cast<const char*>(d + o), ln)
                            .find("BSDynamicTriShape") != std::string_view::npos);
            o += ln;
        }
        if (o + 2ull * nblocks + 4ull * nblocks > N) return bail("blockTables", o);
        const std::size_t tidxOff = o; o += 2ull * nblocks;
        const std::size_t bszOff  = o; o += 4ull * nblocks;
        if (o + 8 > N) return bail("nstr", o);
        const std::uint32_t nstr = rdU32(o); o += 8;        // numStrings + maxLen
        if (nstr > 4096) return bail("nstrBounds", o);
        for (std::uint32_t k = 0; k < nstr; ++k) {
            if (o + 4 > N) return bail("strLen", o);
            const std::uint32_t ln = rdU32(o); o += 4 + ln;
            if (o > N) return bail("strBody", o);
        }
        if (o + 4 > N) return bail("ngroups", o);
        const std::uint32_t ngroups = rdU32(o); o += 4 + 4ull * ngroups;
        if (o > N) return bail("groups", o);
        // block sweep: find every dynamic block's position tail
        std::size_t boff = o;
        for (std::uint32_t bi = 0; bi < nblocks; ++bi) {
            const std::uint32_t bsz = rdU32(bszOff + 4ull * bi);
            const std::size_t   b0  = boff;
            boff += bsz;
            if (boff > N) break;
            const std::uint16_t ti = rdU16(tidxOff + 2ull * bi);
            if (ti >= ntypes || !isDyn[ti]) continue;
            for (std::uint32_t so = 96; so + 4 < bsz && so < 160; ++so) {
                const std::uint32_t dynSz = rdU32(b0 + so);
                if (!dynSz || (dynSz & 15) || so + 4 + dynSz != bsz) continue;
                const int nv = static_cast<int>(dynSz / 16);

                if (nv < 100 || nv > 65000) continue;
                FaceGenBlock blk; blk.nv = nv;
                blk.xyz.resize(static_cast<std::size_t>(nv) * 3);
                for (int i = 0; i < nv; ++i)
                    std::memcpy(&blk.xyz[static_cast<std::size_t>(i) * 3],
                                d + b0 + so + 4 + static_cast<std::size_t>(i) * 16, 12);
                bool dup = false;                            // head blocks ship duplicated
                for (auto& x : e.blocks) if (x.nv == nv) { dup = true; break; }
                if (!dup) {
                    FaceGenBlockShape(blk);
                    if (!e.eyeOk) {
                        float sp = 0.f;
                        if (FaceGenEyeSpacing(blk, sp)) { e.eyeSpacing = sp; e.eyeNv = nv; e.eyeOk = true; }
                    }
                    e.blocks.push_back(std::move(blk));
                }
                break;
            }
        }
        {
            char lst[128]; int lo = 0; lst[0] = 0;
            for (auto& b : e.blocks)
                if (lo < static_cast<int>(sizeof(lst)) - 8)
                    lo += snprintf(lst + lo, sizeof(lst) - lo, "%d ", b.nv);
            char eyeS[48];
            if (e.eyeOk) snprintf(eyeS, sizeof(eyeS), "eyes nv=%d spacing=%.3f", e.eyeNv, e.eyeSpacing);
            else         snprintf(eyeS, sizeof(eyeS), "eyes: none");
            io.Say(fmt::format("FACEGEN {:08X} '{}' loaded: {} dyn block(s) nv=[{}] {}",
                         logId, path, e.blocks.size(), lst, eyeS));
        }
    }

    static bool kRuntimeHeadCandidates = false;

    static void SampleHeadNose(RE::Actor* actor, std::uint32_t id, RegionData& d)
    {
        d.lmNoseOk = false;
        d.noseChinOk = false; d.eyeOk = false; d.headBoundOk = false; d.headBoundSrc = 0;
        auto* root = actor ? actor->Get3D() : nullptr;
        if (!root) return;
        const float nu = ObjectHold::LmNoseUV(0), nv = ObjectHold::LmNoseUV(1);
        const float cu = ObjectHold::LmChinUV(0), cv = ObjectHold::LmChinUV(1);

        struct Best { float err = 1e9f; int vc = 0; int rank = -1; const char* src = "none";
                      char name[48] = ""; int rtSkipped = 0; char rtFirst[48] = "";

                      float boundR = 0.f; int boundNv = 0; int boundTier = 0; float boundCenDist = 1e9f;
                      bool boundNameHead = false; char boundName[48] = ""; };
        Best best;
        struct Rec {

            static void NoteHeadBound(Best& best, const FaceGenBlock& blk, const char* name, int tier) {
                if (!(blk.boundR > 1.f)) return;
                const float cd = std::sqrt(blk.cen[0]*blk.cen[0] + blk.cen[1]*blk.cen[1] + blk.cen[2]*blk.cen[2]);
                if (tier < 3 && (blk.nv < 900 || blk.nv > 9000 || cd > 8.f)) return;
                bool nh = false;
                for (const char* p = name ? name : ""; *p; ++p)
                    if ((*p == 'h' || *p == 'H') && _strnicmp(p, "head", 4) == 0) { nh = true; break; }
                const bool better = tier == 3 || tier > best.boundTier ||
                                    (tier == best.boundTier && nh && !best.boundNameHead) ||
                                    (tier == best.boundTier && nh == best.boundNameHead && cd < best.boundCenDist);
                if (!better) return;
                best.boundR = blk.boundR; best.boundNv = blk.nv; best.boundTier = tier;
                best.boundCenDist = cd; best.boundNameHead = nh;
                std::snprintf(best.boundName, sizeof(best.boundName), "%s", name ? name : "");
            }
            static void Walk(RE::NiAVObject* obj, std::uint32_t id, float nu, float nv,
                             float cu, float cv, RegionData& d, Best& best, int depth,
                             RE::Actor* actorFG) {
                if (!obj || depth > 40) return;
                if (PpbDecal::SkipDecal(obj, id, "HEADDYN head scan")) return;
                if (auto* geom = obj->AsGeometry()) {
                    // ══ FACEGEN SPLIT-BUFFER PATH (2026-07-24, from the HEADHEX hand-decode) ══
                    // Facegen dynamic trishapes split their vertex data in two:
                    //   partition buffer (stride 16): UV half2 @0 | 4 half WEIGHTS @4 | 4 u8 bone ids @12
                    //     (proof: every sampled vertex's weights sum to exactly 1.000)
                    //   dynamicData: float4 POSITION per vertex — the morphed SCULPT itself, so a
                    //     custom-sculpted face (Faralda) measures correctly, not the base head.
                    // Same index = same vertex. The 07-20 CTD came from walking dynamicData with
                    // the shape's LYING vertexCount (51,986); the partition's own count (3,832) is
                    // the true one, and both buffers are extent-verified before any walk.
                    bool fgDone = false;
                    {
                        // 2026-07-24b: the type gate was the wrong assumption — no HEADDYN fired
                        // and the head fell through to the legacy path, so in VR the head may be a
                        // PLAIN BSTriShape whose own vertexCount lies (51,986 one session, 4,620
                        // the next). Its positions then live in the ordinary render buffer, and
                        // the ONLY reason the resolver failed there is that it walked it with the
                        // lying count. Position source, tried in order:
                        //   1. dynamicData        (if the shape IS dynamic — float4 per vertex)
                        //   2. render buffer      (walked with the PARTITION's true count)
                        // UVs always come from the partition buffer (half2 @0, the hand-decoded
                        // layout); same index = same vertex. Both buffers extent-verified.
                        auto& g3 = geom->GetGeometryRuntimeData();
                        auto* si3 = g3.skinInstance.get();
                        auto* sp3 = si3 ? si3->skinPartition.get() : nullptr;
                        // >= 100, not >= 500 (2026-08-07): disk dissection of a real facegen NIF
                        // proved the parts are SMALL -- mouth 141, eyes 176, brows 371, the head
                        // itself 996..8464 -- and the runtime partition count EQUALS the disk
                        // block's true count. The old 500 floor locked every real facegen part out
                        // of this path (which then fell to the static walk, where boots and feet
                        // competed for the nose -- the random-skull bug). uvErr + anatomy + the
                        // bigger-mesh tie-break sort head from mouth/eyes below.
                        if (sp3 && sp3->numPartitions > 0 && sp3->vertexCount >= 100) {
                            auto& pt3 = sp3->partitions[0];
                            // partition-local -> global index map for POSITIONS. When the counts
                            // match the map is identity in practice; verify by sampling and drop
                            // it if any mapped index escapes the dynamic buffer bounds.
                            const std::uint16_t* vmap3 = pt3.vertexMap;
                            {
                                // 2026-08-08 (Carmella nose at z=0 in a 110..131 block): the
                                // 24-entry SAMPLE validation let one specific mapped index escape
                                // the block and read heap garbage past the disk vector -- her
                                // nose landed 116u from her chin and anatomy threw the whole
                                // (correct!) head away. 3832 entries cost nothing: validate ALL,
                                // any escapee -> identity. Her disk block itself was verified
                                // clean offline (every vertex z in [110.2, 131.6]).
                                bool vmOk = vmap3 != nullptr;
                                const int nAll = static_cast<int>(sp3->vertexCount);
                                for (int j = 0; vmOk && j < nAll; ++j)
                                    if (vmap3[j] >= sp3->vertexCount) vmOk = false;
                                if (!vmOk) vmap3 = nullptr;
                            }
                            auto mapIdx3 = [&](int j) -> int {
                                return vmap3 ? static_cast<int>(vmap3[j]) : j;
                            };
                            const int n3 = static_cast<int>(sp3->vertexCount);
                            const int st3 = pt3.buffData
                                ? static_cast<int>(pt3.buffData->vertexDesc.GetSize()) : 0;
                            const std::uint8_t* uvb = pt3.buffData ? pt3.buffData->rawVertexData : nullptr;
                            const std::uint8_t* pos = nullptr; int pst = 0; bool phalf = false;
                            const char* psrc = "none";
                            const FaceGenBlock* pairedBlk = nullptr;
                            if (geom->GetType().get() == RE::BSGeometry::Type::kDynamicTriShape) {
                                auto* dts = static_cast<RE::BSDynamicTriShape*>(geom);
                                if (auto* dd = dts->GetDynamicTrishapeRuntimeData().dynamicData) {
                                    pos = reinterpret_cast<const std::uint8_t*>(dd);
                                    pst = 16; phalf = false; psrc = "dynamicData";
                                }
                            }
                            if (!pos && g3.rendererData && g3.rendererData->rawVertexData) {
                                pos = g3.rendererData->rawVertexData;
                                pst = static_cast<int>(g3.rendererData->vertexDesc.GetSize());
                                phalf = !g3.rendererData->vertexDesc.HasFlag(
                                            RE::BSGraphics::Vertex::VF_FULLPREC);
                                psrc = "renderBuf";
                            }
                            if (!pos) {
                                // ── DISK (the real path in VR): positions from the baked facegen
                                // NIF, matched to this candidate by VERTEX COUNT equality.
                                // 2026-07-24d: the guard below was SILENT and the disk source
                                // skipped two pulses in a row with no trace. Every branch speaks now.
                                auto* npc2 = actorFG ? actorFG->GetActorBase() : nullptr;
                                if (!npc2) {
                                    logger::info("FACEGEN {:08X} '{}' UNREACHABLE: actor={} base=null",
                                                 id, geom->name.c_str(),
                                                 static_cast<const void*>(actorFG));
                                } else {
                                    auto& fg = FaceGenLoad(npc2, id);
                                    for (auto& blk : fg.blocks)
                                        if (blk.nv == n3) {
                                            pos = reinterpret_cast<const std::uint8_t*>(blk.xyz.data());
                                            pst = 12; phalf = false; psrc = "diskNIF";
                                            pairedBlk = &blk;
                                            break;
                                        }

                                    if (pairedBlk) NoteHeadBound(best, *pairedBlk, geom->name.c_str(), 2);
                                    if (!pos)
                                        logger::info("FACEGEN {:08X} '{}' no dyn block matches n3={} "
                                                     "({} block(s) loaded)",
                                                     id, geom->name.c_str(), n3, fg.blocks.size());
                                }
                            }
                            if (uvb && pos && st3 >= 4 && pst >= (phalf ? 8 : 12) &&
                                ExtentReadable(uvb, static_cast<std::size_t>(n3) * st3) &&
                                ExtentReadable(pos, static_cast<std::size_t>(n3) * pst)) {
                                fgDone = true;
                                auto rdPos = [&](int i, float o[3]) {
                                    const std::uint8_t* q = pos + static_cast<std::size_t>(i) * pst;
                                    if (phalf) {
                                        const std::uint16_t* h = reinterpret_cast<const std::uint16_t*>(q);
                                        o[0] = HalfToFloat(h[0]); o[1] = HalfToFloat(h[1]); o[2] = HalfToFloat(h[2]);
                                    } else {
                                        const float* f = reinterpret_cast<const float*>(q);
                                        o[0] = f[0]; o[1] = f[1]; o[2] = f[2];
                                    }
                                };
                                bool okP = true; float lo3 = 1e9f, hi3 = -1e9f;
                                for (int k = 0; k < 24 && okP; ++k) {
                                    const int i = static_cast<int>(static_cast<std::int64_t>(k) * (n3 - 1) / 23);
                                    float v3[3]; rdPos(i, v3);
                                    for (int c3 = 0; c3 < 3; ++c3)
                                        if (!std::isfinite(v3[c3]) || std::fabs(v3[c3]) > 300.f) okP = false;
                                    if (okP) { if (v3[2] < lo3) lo3 = v3[2]; if (v3[2] > hi3) hi3 = v3[2]; }
                                }
                                if (okP && (hi3 - lo3) > 3.f) {
                                    const float tu[2] = { nu, cu }, tv[2] = { nv, cv };
                                    int bi3[2] = { -1, -1 }; float bd3[2] = { 1e9f, 1e9f };
                                    for (int i = 0; i < n3; ++i) {
                                        std::uint16_t ha, hb;
                                        const std::uint8_t* q = uvb + static_cast<std::size_t>(i) * st3;
                                        std::memcpy(&ha, q, 2); std::memcpy(&hb, q + 2, 2);
                                        const float u = HalfToFloat(ha), v = HalfToFloat(hb);
                                        if (!std::isfinite(u) || !std::isfinite(v)) continue;
                                        for (int t = 0; t < 2; ++t) {
                                            const float dd = (u - tu[t]) * (u - tu[t]) + (v - tv[t]) * (v - tv[t]);
                                            if (dd < bd3[t]) { bd3[t] = dd; bi3[t] = i; }
                                        }
                                    }
                                    if (bi3[0] >= 0 && bi3[1] >= 0) {
                                        const float e0 = std::sqrt(bd3[0]), e1 = std::sqrt(bd3[1]);
                                        float pn[3], pc[3];
                                        auto rdLm = [&](int j, float o3[3]) {
                                            rdPos(mapIdx3(j), o3);
                                            // landmark must live inside the block's own sampled
                                            // z-envelope; a mapped escapee reads garbage -> retry
                                            // the UNMAPPED index before rejecting the head.
                                            if (o3[2] < lo3 - 10.f || o3[2] > hi3 + 10.f) rdPos(j, o3);
                                        };
                                        rdLm(bi3[0], pn); rdLm(bi3[1], pc);
                                        const bool bodySp = (lo3 > 60.f);
                                        const float ln3[3] = { pn[0] - (bodySp ? kHeadBindX : 0.f),
                                                               pn[1] - (bodySp ? kHeadBindY : 0.f),
                                                               pn[2] - (bodySp ? kHeadBindZ : 0.f) };
                                        const float lc3[3] = { pc[0] - (bodySp ? kHeadBindX : 0.f),
                                                               pc[1] - (bodySp ? kHeadBindY : 0.f),
                                                               pc[2] - (bodySp ? kHeadBindZ : 0.f) };
                                        const float dxf = ln3[0]-lc3[0], dyf = ln3[1]-lc3[1], dzf = ln3[2]-lc3[2];
                                        const float fh = std::sqrt(dxf*dxf + dyf*dyf + dzf*dzf);
                                        logger::info("HEADDYN {:08X} '{}' src={} n={} pst={} half={} zspan={:.1f} [{}] "
                                                     "nose uvErr={:.4f} local=({:.2f},{:.2f},{:.2f}) "
                                                     "chin uvErr={:.4f} local=({:.2f},{:.2f},{:.2f}) faceH={:.2f}",
                                                     id, geom->name.c_str(), psrc, n3, pst, phalf, hi3 - lo3,
                                                     bodySp ? "body-space" : "local-space",
                                                     e0, ln3[0], ln3[1], ln3[2],
                                                     e1, lc3[0], lc3[1], lc3[2], fh);

                                        const bool anat = e0 < 0.02f && e1 < 0.02f &&
                                                          std::fabs(ln3[0]) < 2.5f &&
                                                          ln3[2] > lc3[2] && fh > 4.f && fh < 15.f &&
                                                          ln3[1] > 4.f && lc3[1] > 2.f;
                                        const int rank = std::strcmp(psrc, "diskNIF") == 0 ? 2
                                                       : std::strcmp(psrc, "dynamicData") == 0 ? 1 : 0;
                                        if (anat && (rank > best.rank ||
                                            (rank == best.rank && (e0 < best.err - 1e-4f ||
                                             (e0 < best.err + 1e-4f && n3 > best.vc))))) {
                                            best.err = e0; best.vc = n3; best.rank = rank; best.src = psrc;
                                            std::snprintf(best.name, sizeof(best.name), "%s", geom->name.c_str());
                                            d.lmNose[0] = ln3[0]; d.lmNose[1] = ln3[1]; d.lmNose[2] = ln3[2];
                                            d.lmChin[0] = lc3[0]; d.lmChin[1] = lc3[1]; d.lmChin[2] = lc3[2];
                                            d.lmNoseOk = true; d.lmChinOk = true;

                                            if (pairedBlk) NoteHeadBound(best, *pairedBlk, geom->name.c_str(), 3);
                                        } else if (e0 < 0.02f && e1 < 0.02f) {
                                            // honest label (2026-07-24): a duplicate losing the
                                            // tie-break is NOT an anatomy rejection — the old
                                            // single message lied about the reason.
                                            if (anat)
                                                logger::info("HEADDYN {:08X} '{}' duplicate of the "
                                                             "accepted best (err={:.4f})",
                                                             id, geom->name.c_str(), e0);
                                            else
                                                logger::info("HEADDYN {:08X} '{}' REJECTED by anatomy "
                                                             "(noseX={:.1f} noseY={:.1f} noseZ={:.1f} chinY={:.1f} chinZ={:.1f} faceH={:.1f})",
                                                             id, geom->name.c_str(), ln3[0], ln3[1], ln3[2], lc3[1], lc3[2], fh);
                                        }
                                    }
                                } else {
                                    logger::info("HEADDYN {:08X} '{}' src={} IMPLAUSIBLE (zspan={:.1f})",
                                                 id, geom->name.c_str(), psrc, hi3 - lo3);
                                }
                            } else if (uvb && st3 >= 4) {
                                logger::info("HEADDYN {:08X} '{}' NO POSITION SOURCE (dynType={} rdBuf={})",
                                             id, geom->name.c_str(),
                                             geom->GetType().get() == RE::BSGeometry::Type::kDynamicTriShape,
                                             g3.rendererData && g3.rendererData->rawVertexData ? "yes" : "no");
                            }
                        }
                    }
                    // -- HEAD-SKIN GATE (2026-08-07, the random-skull fix) -----------------------
                    // The nose/chin walk admitted ANY readable mesh as a candidate, defended only
                    // by uvErr + the anatomy gate. In-game result: three fresh NPCs, three head
                    // sizes, one skull at ~150% -- a BOOT/body vertex pair that sat at nose-like
                    // UVs, roughly centred, ~8u apart, walked straight through and hit the 1.6x
                    // clamp. (The log had been saying it plainly: cand='Feet',
                    // cand='MRTDefaultBootsAA...' evaluated as nose candidates.)
                    // A face landmark can only live on a mesh SKINNED TO THE HEAD BONE. Feet,
                    // boots and outfits are skinned to leg/spine bones -- excluded before they
                    // can compete. Facegen heads/brows/eyes ARE head-skinned, so the unreadable
                    // diagnostics for the real head stay intact.
                    bool headSkinned = false;
                    if (auto* gAs = geom->AsTriShape()) {
                        auto& gr2 = gAs->GetGeometryRuntimeData();
                        if (auto* siH = gr2.skinInstance.get()) {
                            const std::uint32_t nb = siH->skinData ? siH->skinData->bones : 0;
                            for (std::uint32_t b = 0; b < nb && b < 512 && siH->bones; ++b) {
                                RE::NiAVObject* nd = siH->bones[b];

                                const char* nm = nd ? PpbDecal::SafeNodeName(nd) : nullptr;
                                if (nd && !nm) { PpbDecal::NoteBadBoneName(id, geom, static_cast<int>(b), "HEADDYN head-skin check"); continue; }
                                if (nm && std::strcmp(nm, "NPC Head [Head]") == 0) { headSkinned = true; break; }
                            }
                        }
                    }
                    BodyMesh bm;
                    const bool readable = !fgDone && headSkinned && ResolveMeshSource(geom, bm, true);
                    if (!fgDone && headSkinned && !readable) {
                        // the 17:57 candidate dump proved the REAL head never reaches the resolver
                        // (every accepted candidate was clothing/hair). Name the unreadable shapes
                        // so the next look tells us what the facegen head IS and why it fails.
                        if (auto* t = geom->AsTriShape()) {
                            const std::uint32_t vc = t->GetTrishapeRuntimeData().vertexCount;
                            if (vc >= 500) {
                                // 2026-07-23 PROBE: name every failing skinned-path condition so the
                                // next pulse says EXACTLY why the facegen head is unreadable —
                                // skinPart null / 0 partitions / no buffData / no rawVertexData.
                                auto& g2 = t->GetGeometryRuntimeData();
                                const char* why = "no skinInstance";
                                int nparts = -1, spvc = -1; const void* buf = nullptr; const void* raw = nullptr;
                                if (auto* si2 = g2.skinInstance.get()) {
                                    why = "no skinPartition";
                                    if (auto* sp2 = si2->skinPartition.get()) {
                                        nparts = static_cast<int>(sp2->numPartitions);
                                        spvc   = static_cast<int>(sp2->vertexCount);
                                        why = (nparts <= 0) ? "0 partitions"
                                            : (spvc < 500)   ? "partition vc<500" : "?";
                                        if (nparts > 0) {
                                            auto& pt = sp2->partitions[0];
                                            buf = pt.buffData;
                                            if (!pt.buffData) why = "no buffData";
                                            else { raw = pt.buffData->rawVertexData;
                                                   if (!raw) why = "no rawVertexData";
                                                   else if (spvc >= 500) why = "decode failed"; }
                                        }
                                    }
                                }
                                logger::info("HEADUV {:08X} cand='{}' vc={} UNREADABLE — WHY='{}' "
                                             "(skinPartVC={} nparts={} buffData={} rawVtx={})",
                                             id, t->name.c_str(), vc, why, spvc, nparts,
                                             buf ? "yes" : "no", raw ? "yes" : "no");
                                // ── HEX DUMP for a head-plausible facegen candidate (the decode
                                // is failing on a buffer that EXISTS — dump the raw layout so it
                                // can be hand-decoded like the body skin-weight format was).
                                if (raw && spvc >= 1000 && spvc <= 8000 && nparts >= 1) {
                                    auto* si3 = g2.skinInstance.get();
                                    auto* sp3 = si3 ? si3->skinPartition.get() : nullptr;
                                    if (sp3) {
                                        auto& pt3 = sp3->partitions[0];
                                        const int strA = static_cast<int>(pt3.buffData->vertexDesc.GetSize());
                                        const int strB = static_cast<int>(pt3.vertexDesc.GetSize());
                                        const bool full = pt3.buffData->vertexDesc.HasFlag(
                                                              RE::BSGraphics::Vertex::VF_FULLPREC);
                                        logger::info("HEADHEX {:08X} '{}' strideA={} strideB={} FULLPREC={}",
                                                     id, t->name.c_str(), strA, strB, full);
                                        // raw bytes for the first 3 verts (32 each) — hand-decode the
                                        // layout: position shows as small (~-10..+15) floats; whichever
                                        // offset holds three of those IS the position slot.
                                        const std::uint8_t* d = pt3.buffData->rawVertexData;
                                        const int st = strA > 0 ? strA : (strB > 0 ? strB : 32);
                                        for (int vi = 0; vi < 3; ++vi) {
                                            const std::uint8_t* q = d + static_cast<std::size_t>(vi) * st;
                                            char hex[160]; int o = 0;
                                            const int nb = st < 32 ? st : 32;
                                            for (int bx = 0; bx < nb && o < 150; ++bx)
                                                o += snprintf(hex + o, sizeof(hex) - o, "%02X ", q[bx]);
                                            const float* f = reinterpret_cast<const float*>(q);
                                            logger::info("HEADHEX {:08X} v{} f32@0=({:.2f},{:.2f},{:.2f}) [{}]",
                                                         id, vi, f[0], f[1], f[2], hex);
                                        }
                                    }
                                }
                            }
                        }
                    }
                    if (readable && bm.n >= 500 && !kRuntimeHeadCandidates) {

                        ++best.rtSkipped;
                        if (best.rtFirst[0] == 0)
                            std::snprintf(best.rtFirst, sizeof(best.rtFirst), "%s", geom->name.c_str());
                    }
                    if (readable && bm.n >= 500 && kRuntimeHeadCandidates) {
                        float lo = 1e9f, hi = -1e9f, p[3];
                        bool fin = true;
                        for (int i = 0; i < bm.n; ++i) {
                            MeshPos(bm, i, p);
                            if (!std::isfinite(p[2])) { fin = false; break; }
                            if (p[2] < lo) lo = p[2]; if (p[2] > hi) hi = p[2];
                        }
                        const float span = hi - lo;
                        // head-plausible: small vertical span, sitting either at head height
                        // (body space, zmin ~100+) or near the origin (head-local space)
                        if (fin && span >= 5.f && span <= 45.f &&
                            ((lo > 60.f && hi < 160.f) || (lo > -30.f && hi < 40.f))) {
                            const int stride = bm.stride;
                            int uvOff = -1;
                            for (int off = 4; off + 4 <= stride && uvOff < 0; off += 2) {
                                int ok = 0; float umin = 9.f, umax = -9.f, vmin = 9.f, vmax = -9.f;
                                for (int k = 0; k < 24; ++k) {
                                    const int i = static_cast<int>(static_cast<std::int64_t>(k) * (bm.n - 1) / 23);
                                    const std::uint8_t* q = bm.data + static_cast<std::size_t>(i) * stride + off;
                                    std::uint16_t a, b2; std::memcpy(&a, q, 2); std::memcpy(&b2, q + 2, 2);
                                    const float u = HalfToFloat(a), v = HalfToFloat(b2);
                                    if (!std::isfinite(u) || !std::isfinite(v)) { umax = -9.f; break; }
                                    if (u > -0.1f && u < 1.1f && v > -0.1f && v < 1.1f) ++ok;
                                    if (u < umin) umin = u; if (u > umax) umax = u;
                                    if (v < vmin) vmin = v; if (v > vmax) vmax = v;
                                }
                                if (ok >= 22 && (umax - umin) > 0.05f && (vmax - vmin) > 0.05f) uvOff = off;
                            }
                            if (uvOff >= 0) {
                                // resolve BOTH head landmarks on this candidate in one pass
                                const float tu[2] = { nu, cu }, tv[2] = { nv, cv };
                                int   bi[2] = { -1, -1 }; float bd2[2] = { 1e9f, 1e9f };
                                for (int i = 0; i < bm.n; ++i) {
                                    const std::uint8_t* q = bm.data + static_cast<std::size_t>(i) * stride + uvOff;
                                    std::uint16_t a, b2; std::memcpy(&a, q, 2); std::memcpy(&b2, q + 2, 2);
                                    const float u = HalfToFloat(a), v = HalfToFloat(b2);
                                    if (!std::isfinite(u) || !std::isfinite(v)) continue;
                                    for (int t = 0; t < 2; ++t) {
                                        const float dd = (u - tu[t]) * (u - tu[t]) + (v - tv[t]) * (v - tv[t]);
                                        if (dd < bd2[t]) { bd2[t] = dd; bi[t] = i; }
                                    }
                                }
                                const bool bodySpace = (lo > 60.f);
                                float lp[2][3]; float errT[2] = { 9.f, 9.f };
                                for (int t = 0; t < 2; ++t) {
                                    if (bi[t] < 0) continue;
                                    errT[t] = std::sqrt(bd2[t]);
                                    MeshPos(bm, bi[t], p);
                                    lp[t][0] = p[0] - (bodySpace ? kHeadBindX : 0.f);
                                    lp[t][1] = p[1] - (bodySpace ? kHeadBindY : 0.f);
                                    lp[t][2] = p[2] - (bodySpace ? kHeadBindZ : 0.f);
                                    logger::info("HEADUV {:08X} cand='{}' vc={} span={:.1f} zmin={:.1f} [{}] {} "
                                                 "uvErr={:.4f} headLocal=({:.2f},{:.2f},{:.2f})",
                                                 id, bm.geo->name.c_str(), bm.n, span, lo,
                                                 bodySpace ? "body-space" : "local-space",
                                                 t == 0 ? "nose" : "chin", errT[t],
                                                 lp[t][0], lp[t][1], lp[t][2]);
                                }
                                // best candidate = lowest NOSE uvErr, ties to the bigger mesh (the
                                // real head outnumbers brows/eyes; hair fails the uvErr gate).
                                // The chin rides along from the SAME mesh - never mixed across two.
                                bool anat = true;
                                if (errT[0] < 0.02f && errT[1] < 0.02f) {
                                    const float dxc = lp[0][0]-lp[1][0], dyc = lp[0][1]-lp[1][1],
                                                dzc = lp[0][2]-lp[1][2];
                                    const float fh = std::sqrt(dxc*dxc + dyc*dyc + dzc*dzc);
                                    anat = std::fabs(lp[0][0]) < 2.5f      // nose on the centreline
                                        && lp[0][2] > lp[1][2]             // nose ABOVE the chin
                                        && fh > 4.f && fh < 15.f           // a face is 4-15u tall
                                        && lp[0][1] > 4.f && lp[1][1] > 2.f;
                                    if (!anat)
                                        logger::info("HEADUV {:08X} cand='{}' REJECTED by anatomy "
                                                     "(noseX={:.1f} noseZ={:.1f} chinZ={:.1f} faceH={:.1f})",
                                                     id, bm.geo->name.c_str(),
                                                     lp[0][0], lp[0][2], lp[1][2], fh);
                                } else anat = false;                       // demand BOTH points for the head
                                if (anat && errT[0] < 0.02f && (errT[0] < best.err - 1e-4f ||
                                    (errT[0] < best.err + 1e-4f && bm.n > best.vc))) {
                                    best.err = errT[0]; best.vc = bm.n;
                                    d.lmNose[0] = lp[0][0]; d.lmNose[1] = lp[0][1]; d.lmNose[2] = lp[0][2];
                                    d.lmNoseOk = true;
                                    d.lmChinOk = (errT[1] < 0.02f);
                                    if (d.lmChinOk) {
                                        d.lmChin[0] = lp[1][0]; d.lmChin[1] = lp[1][1]; d.lmChin[2] = lp[1][2];
                                    }
                                }
                            }
                        }
                    }
                }
                if (auto* node = obj->AsNode())
                    for (auto& c : node->GetChildren())
                        if (auto* cp = c.get()) Rec::Walk(cp, id, nu, nv, cu, cv, d, best, depth + 1, actorFG);
            }
        };
        Rec::Walk(root, id, nu, nv, cu, cv, d, best, 0, actor);

        if (auto* npcE = actor->GetActorBase()) {
            const auto& fg = FaceGenLoad(npcE, id);
            d.eyeOk = fg.eyeOk; d.eyeSpacing = fg.eyeSpacing; d.eyeNv = fg.eyeNv;
            if (best.boundTier == 0)
                for (const auto& blk : fg.blocks) Rec::NoteHeadBound(best, blk, "(by size)", 1);
        }
        d.headBoundOk   = best.boundTier > 0 && best.boundR > 1.f;
        d.headBoundR    = best.boundR;
        d.headBoundNv   = best.boundNv;
        d.headBoundSrc  = d.headBoundOk ? best.boundTier : 0;
        d.headBoundName = best.boundName;
        if (d.lmNoseOk) {
            const float nd = std::sqrt(d.lmNose[0]*d.lmNose[0] + d.lmNose[1]*d.lmNose[1] + d.lmNose[2]*d.lmNose[2]);
            float fl = 0.f;
            if (d.lmChinOk) {
                const float dx = d.lmNose[0]-d.lmChin[0], dy = d.lmNose[1]-d.lmChin[1], dz = d.lmNose[2]-d.lmChin[2];
                fl = std::sqrt(dx*dx + dy*dy + dz*dz);
                d.noseChin = fl; d.noseChinOk = fl > 1.f;
            }
            logger::info("HEADUV {:08X} RESOLVED nose=({:.2f},{:.2f},{:.2f}) chin=({:.2f},{:.2f},{:.2f}) "
                         "noseDepth={:.3f} chinDepth={:.3f} noseChin={:.3f} via '{}' src={} (runtime meshes skipped: {}{}{})",
                         id,
                         d.lmNose[0], d.lmNose[1], d.lmNose[2],
                         d.lmChin[0], d.lmChin[1], d.lmChin[2], nd,
                         d.lmChinOk ? std::sqrt(d.lmChin[0]*d.lmChin[0] + d.lmChin[1]*d.lmChin[1] + d.lmChin[2]*d.lmChin[2]) : 0.f,
                         fl, best.name, best.src, best.rtSkipped,
                         best.rtSkipped ? ", first '" : "", best.rtSkipped ? best.rtFirst : "");
        }
        else
            logger::info("HEADUV {:08X} no head candidate resolved the nose UV ({:.4f},{:.4f}) — head ratio stays 1.0 "
                         "(runtime meshes skipped as candidates: {}{}{}; only the disk facegen may resolve the face)",
                         id, nu, nv, best.rtSkipped,
                         best.rtSkipped ? ", first '" : "", best.rtSkipped ? best.rtFirst : "");
    }

    static bool SampleBodyGirths(RE::Actor* actor, MeshGirths& out, const char** outName, int* outVC = nullptr)
    {
        for (int r = 0; r < 7; ++r) {
            out.g[r] = 0.f; out.n[r] = 0;
            out.wpos[r][0] = out.wpos[r][1] = 0.f; out.wpos[r][2] = -1e9f;   // sentinel: no marker
        }
        out.bz = 0.f; out.cup = 0.f;
        if (outName) *outName = "";
        BodyMesh bm;
        if (!FindBodyMesh(actor, bm)) return false;
        if (outName) *outName = bm.geo->name.c_str();
        if (outVC) *outVC = bm.n;
        const int n = bm.n;

        // pass 1 — bbox + global centroid (space plausibility already enforced by the finder)
        float mn[3] = { 1e9f, 1e9f, 1e9f }, mx[3] = { -1e9f, -1e9f, -1e9f };
        double csum[3] = {};
        float p[3];
        for (int i = 0; i < n; ++i) {
            MeshPos(bm, i, p);
            for (int k = 0; k < 3; ++k) {
                if (!std::isfinite(p[k])) return false;
                if (p[k] < mn[k]) mn[k] = p[k];
                if (p[k] > mx[k]) mx[k] = p[k];
                csum[k] += p[k];
            }
        }
        const float zSpan = mx[2] - mn[2];
        const float xHalf = (mx[0] - mn[0]) * 0.5f;
        if (zSpan < 10.f || xHalf < 8.f) return false;     // degenerate belt (finder should prevent)
        const float cxAll    = static_cast<float>(csum[0] / n);
        const float armSplit = ObjectHold::MeshArmFrac() * xHalf;
        constexpr float kArmZnFloor = 0.55f;               // arms exist only above mid-torso

        float lo[7], hi[7];
        for (int r = 0; r < 7; ++r) { lo[r] = ObjectHold::MeshBandLo(r); hi[r] = ObjectHold::MeshBandHi(r); }
        auto isArm = [&](float zn, float dx) { return zn > kArmZnFloor && std::fabs(dx) > armSplit; };

        // pass 2 — ring centroids (0..4) + per-side thigh/arm centroids
        double ring[5][3] = {}; int ringN[5] = {};
        double thC[2][3] = {};  int thN[2] = {};
        double arC[2][3] = {};  int arN[2] = {};
        float  arOuter[2] = {};                    // per-side outermost |dx| in the arm band
        for (int i = 0; i < n; ++i) {
            MeshPos(bm, i, p);
            const float zn = (p[2] - mn[2]) / zSpan;
            const float dx = p[0] - cxAll;
            const bool  arm = isArm(zn, dx);
            for (int r = 0; r < 5; ++r)
                if (!arm && zn >= lo[r] && zn < hi[r]) {
                    ring[r][0] += p[0]; ring[r][1] += p[1]; ring[r][2] += p[2]; ++ringN[r];
                }
            if (!arm && zn >= lo[5] && zn < hi[5]) {
                const int s = dx < 0.f ? 0 : 1;
                thC[s][0] += p[0]; thC[s][1] += p[1]; thC[s][2] += p[2]; ++thN[s];
            }
            if (arm && zn >= lo[6] && zn < hi[6]) {
                // pass 2 only finds each side's OUTER EDGE — the arm is always the outermost
                // geometry at its height. Centroids come in pass 2b, gated to the edge zone
                // (2026-07-19 fix: massive breasts crossed the x-split and the arm measure read
                // breast DEPTH — ~4x visual arm capsules. Breast flesh sits 8u+ inboard of the
                // arm's outer edge, so the edge-zone gate excludes it).
                const int s = dx < 0.f ? 0 : 1;
                const float ax = std::fabs(dx);
                if (ax > arOuter[s]) arOuter[s] = ax;
            }
        }
        const float cyBreast = ringN[1] >= 24 ? static_cast<float>(ring[1][1] / ringN[1]) : 0.f;
        const float cyButt   = ringN[4] >= 24 ? static_cast<float>(ring[4][1] / ringN[4]) : 0.f;

        // pass 2b — protrusion ANCHORS: the breast ring's REAR-half mean y (back of the torso,
        // breast-independent) and the butt ring's FRONT-half mean y. Girth then = how far the
        // front/rear surface protrudes from the opposite anchor — pure Y, gate-immune.
        double yRearSum = 0., yFrontSum = 0.; int yRearN = 0, yFrontN = 0;
        for (int i = 0; i < n; ++i) {
            MeshPos(bm, i, p);
            const float zn = (p[2] - mn[2]) / zSpan;
            const float dx = p[0] - cxAll;
            if (isArm(zn, dx)) {
                // arm centroids from EDGE-ZONE verts only (within 6u of the side's outer edge)
                if (zn >= lo[6] && zn < hi[6]) {
                    const int s = dx < 0.f ? 0 : 1;
                    if (arOuter[s] > 1.f && arOuter[s] - std::fabs(dx) <= 6.f) {
                        arC[s][0] += p[0]; arC[s][1] += p[1]; arC[s][2] += p[2]; ++arN[s];
                    }
                }
                continue;
            }
            if (ringN[1] >= 24 && zn >= lo[1] && zn < hi[1] && p[1] < cyBreast) { yRearSum += p[1]; ++yRearN; }
            if (ringN[4] >= 24 && zn >= lo[4] && zn < hi[4] && p[1] > cyButt)   { yFrontSum += p[1]; ++yFrontN; }
        }
        const float yRear  = yRearN  >= 12 ? static_cast<float>(yRearSum / yRearN)   : 0.f;
        const float yFront = yFrontN >= 12 ? static_cast<float>(yFrontSum / yFrontN) : 0.f;

        // pass 3 — girths: top-8 per accumulator (near-max, density rule). 2026-07-19: distances
        // AND positions ride the same sorted array — the girth value (the 8th largest) and the
        // marker vertex are now the SAME vertex: stable between pulses, junk-vert-proof (a junk
        // vert can occupy slots 1-7 without owning the reported girth or the marker).
        struct TopK { float d[8]; float p[8][3]; };
        TopK top[9] = {};   // 0..4 rings, 5/6 thigh R/L, 7/8 arm R/L
        auto pushK = [](TopK& t, float d, const float* pp) {
            if (d <= t.d[7]) return;
            int k = 7;
            while (k > 0 && d > t.d[k - 1]) {
                t.d[k] = t.d[k - 1];
                t.p[k][0] = t.p[k - 1][0]; t.p[k][1] = t.p[k - 1][1]; t.p[k][2] = t.p[k - 1][2];
                --k;
            }
            t.d[k] = d; t.p[k][0] = pp[0]; t.p[k][1] = pp[1]; t.p[k][2] = pp[2];
        };
        int elig1 = 0, elig4 = 0;                           // breast/butt push-eligible counts
        double bzSum = 0.;                                  // breast front-mass z accumulator
        auto push4hi = [](float v, float t[4]) {
            if (v <= t[3]) return; int k = 3;
            while (k > 0 && v > t[k - 1]) { t[k] = t[k - 1]; --k; } t[k] = v; };
        auto push4lo = [](float v, float t[4]) {
            if (v >= t[3]) return; int k = 3;
            while (k > 0 && v < t[k - 1]) { t[k] = t[k - 1]; --k; } t[k] = v; };
        for (int i = 0; i < n; ++i) {
            MeshPos(bm, i, p);
            const float zn = (p[2] - mn[2]) / zSpan;
            const float dx = p[0] - cxAll;
            const bool  arm = isArm(zn, dx);
            // chest / belly / waist: radial from the ring centroid (gate no longer clips: the
            // z-aware split keeps hips/ribcage inside the ring at MeshArmFrac 0.55)
            for (int r = 0; r < 5; ++r) {
                if (r == 1 || r == 4) continue;
                if (arm || zn < lo[r] || zn >= hi[r] || ringN[r] < 24) continue;
                const float cx = static_cast<float>(ring[r][0] / ringN[r]);
                const float cy = static_cast<float>(ring[r][1] / ringN[r]);
                // SECTOR RULES (2026-07-19): each region reads only its own flesh —
                if (r == 0 && p[1] > cy) continue;   // chest: FRONT excluded (breast-proof)
                if (r == 3 && p[1] < cy) continue;   // waist: REAR excluded (the glutes belong to the cheeks)
                const float ddx = p[0] - cx, ddy = p[1] - cy;
                const float d = std::sqrt(ddx * ddx + ddy * ddy);
                pushK(top[r], d, p);
            }
            // breasts: FRONT surface protrusion beyond the rear anchor
            if (!arm && yRearN >= 12 && zn >= lo[1] && zn < hi[1] && p[1] > cyBreast) {
                const float d = p[1] - yRear;
                pushK(top[1], d, p); ++elig1; bzSum += p[2];
            }
            // butt: REAR surface protrusion beyond the front anchor
            if (!arm && yFrontN >= 12 && zn >= lo[4] && zn < hi[4] && p[1] < cyButt) {
                const float d = yFront - p[1];
                pushK(top[4], d, p); ++elig4;
            }
            if (!arm && zn >= lo[5] && zn < hi[5]) {
                const int s = dx < 0.f ? 0 : 1;
                if (thN[s] >= 24) {
                    const float cx = static_cast<float>(thC[s][0] / thN[s]);
                    const float cy = static_cast<float>(thC[s][1] / thN[s]);
                    const float ddx = p[0] - cx, ddy = p[1] - cy;
                    const float d = std::sqrt(ddx * ddx + ddy * ddy);
                    pushK(top[5 + s], d, p);
                }
            }
            if (arm && zn >= lo[6] && zn < hi[6]) {
                const int s = dx < 0.f ? 0 : 1;
                // edge-zone gate: breast bleed sits 8u+ inboard of the arm's outer edge
                if (arN[s] >= 24 && arOuter[s] > 1.f && arOuter[s] - std::fabs(dx) <= 6.f) {
                    // front-back thickness only — pose-safe for the diagonally-hanging bind arms
                    const float cy = static_cast<float>(arC[s][1] / arN[s]);
                    const float d = std::fabs(p[1] - cy);
                    pushK(top[7 + s], d, p);
                }
            }
        }
        // JOINT-RELATIVE breastZ (2026-07-20 v2): mound front-mass Z minus the spine2 BIND
        // constant (see kSpine2BindZ above). Typically a few u POSITIVE (the mound sits ~5u
        // above the mid-back spine2 joint origin). 0 stays the "invalid → vertical shift
        // self-disables" sentinel (no eligible mound verts).
        if (elig1 > 0)
            out.bz = static_cast<float>(bzSum / elig1) - kSpine2BindZ;
        // pass 3b — MOUND-based CUP (2026-07-19d): z-extent of verts on the breast MOUND only
        // (protrusion >= meshCupFrac x near-max). The old all-front measure read the flat chest
        // WALL and saturated for everyone (Lydia 11.61 / Sofia 11.56 / M'rissi 11.42).
        if (elig1 >= 16 && top[1].d[7] > 0.5f && yRearN >= 12) {
            const float thr = ObjectHold::MeshCupFrac() * top[1].d[7];
            float hi4[4] = { -1e9f, -1e9f, -1e9f, -1e9f }, lo4[4] = { 1e9f, 1e9f, 1e9f, 1e9f };
            int nMound = 0;
            for (int i = 0; i < n; ++i) {
                MeshPos(bm, i, p);
                const float zn = (p[2] - mn[2]) / zSpan;
                const float dx = p[0] - cxAll;
                if (isArm(zn, dx) || zn < lo[1] || zn >= hi[1] || p[1] <= cyBreast) continue;
                if (p[1] - yRear < thr) continue;          // chest wall, not mound
                push4hi(p[2], hi4); push4lo(p[2], lo4); ++nMound;
            }
            if (nMound >= 16 && hi4[3] > -1e8f && lo4[3] < 1e8f) out.cup = hi4[3] - lo4[3];
        }
        out.g[0] = top[0].d[7]; out.n[0] = ringN[0];
        out.g[1] = top[1].d[7]; out.n[1] = elig1;
        out.g[2] = top[2].d[7]; out.n[2] = ringN[2];
        out.g[3] = top[3].d[7]; out.n[3] = ringN[3];
        out.g[4] = top[4].d[7]; out.n[4] = elig4;
        out.g[5] = top[5].d[7] > top[6].d[7] ? top[5].d[7] : top[6].d[7]; out.n[5] = thN[0] + thN[1];
        out.g[6] = top[7].d[7] > top[8].d[7] ? top[7].d[7] : top[8].d[7]; out.n[6] = arN[0] + arN[1];
        // marker positions: the girth-defining vertex per region, MESH space -> WORLD space via
        // the geometry transform (skinned body geometry sits at the actor root, so this lands the
        // marker on the standing NPC; pose deviation from bind is acceptable for band-checking).
        {
            const RE::NiTransform& wt = bm.geo->world;
            const int src[7] = { 0, 1, 2, 3, 4,
                                 top[5].d[7] > top[6].d[7] ? 5 : 6,
                                 top[7].d[7] > top[8].d[7] ? 7 : 8 };
            for (int r = 0; r < 7; ++r) {
                const int q = src[r];
                if (top[q].d[7] <= 0.f) continue;          // band never filled 8 — no marker
                RE::NiPoint3 mp{ top[q].p[7][0], top[q].p[7][1], top[q].p[7][2] };
                RE::NiPoint3 w = wt.rotate * (mp * wt.scale) + wt.translate;
                out.wpos[r][0] = w.x; out.wpos[r][1] = w.y; out.wpos[r][2] = w.z;
            }
        }
        return true;
    }

    // slot(+child) -> BodyScale::Region, else -1 (hand 0 / forearm 1 / neck 7 / calf 9 / foot 10 = base).
    // spine2 (slot 6) splits per CHILD: the breast-support children (capSpine2C11/C12 = ApplyListSlot
    // child indices 11,12) take the breasts region; the main + every other child take chest.
    static int RegionForSlotChild(int slot, int child)
    {
        switch (slot) {
        case 2:  return BodyScale::kUpperArms;   // R UpperArm (L auto-mirrors)
        case 3:  return BodyScale::kHead;        // head list (main + children)
        // 2026-07-18 SWAP (user anatomy correction): spine0 sits UNDER spine1 — spine0 = WAIST
        // (top of pelvis / bottom of belly), spine1 = BELLY (navel band). The old wiring was crossed.
        case 4:  return BodyScale::kWaist;       // spine0 = waist
        case 5:  return BodyScale::kBelly;       // spine1 = belly
        case 6:  return (child == 11 || child == 12) ? BodyScale::kBreasts : BodyScale::kChest;  // spine2
        case 8:  return BodyScale::kThighs;      // R Thigh (L auto-mirrors)
        // 2026-07-19 (user correction): the two BUTT CHEEKS (C16/C17) DO radius-scale with the
        // butt measure. It's the ORIFICE RING + inner-pelvis children that must NEVER fatten —
        // a bigger ring radius would SHRINK the opening. The protection is STRUCTURAL now
        // (per-child), so the bodyScaleButt factor is safe to re-enable.
        case 11: return (child == 16 || child == 17) ? BodyScale::kButt : -1;
        default: return -1;                      // unmapped -> ratio 1.0
        }
    }

    // The per-region body-shape multiplier, layered on top of CapScaleOf. Reads the CACHED raw values
    // and applies the LIVE factor + clamp knobs, so a tuning edit re-dresses on the next gen sweep.
    // 1.0 (a no-op that reproduces today's behaviour byte-for-byte) whenever: the system is OFF, the
    // actor isn't latched yet, the slot is unmapped, or the head has no usable measure/reference.
    // ── PER-BODY-TYPE NEUTRALS (2026-07-19f): each base body is built DIFFERENT (3BA +15-19%
    // mid-torso vs Softbody; CBBE base bustier) — "shape" must be the deviation from HER OWN
    // base. Keyed by the sampled mesh's vertex-count fingerprint; derived OFFLINE from the base
    // nifs with the sampler's exact math (Softbody row validated digit-for-digit vs the in-game
    // Lydia capture). Unknown fingerprints fall back to the knob set (Softbody).
    //                        chest  breasts belly  waist  butt   thighs arms   breastZ cup
    // ⚠ breastZ column (idx 7) ZEROED 2026-07-20: semantics changed to SPINE2-RELATIVE (the old
    // 85.06/84.70 were absolute-above-bottom). 0 = uncaptured → vertical shift disabled for that
    // type until re-captured (read breastZrel= off a zero-slider anchor of the type, write here).
    static constexpr float k3baNeutral[9]  = { 13.33f, 8.65f, 8.73f, 11.67f, 14.22f, 7.28f, 3.27f, 0.f, 9.63f };
    static constexpr float kCbbeNeutral[9] = { 13.65f, 11.08f, 8.36f, 10.59f, 13.30f, 6.54f, 3.27f, 0.f, 9.97f };
    // Yvanni's custom Draenei CBBE build (2026-07-20, derive_neutrals.py on her femalebody_1.nif
    // — Weight 100 = the pure _1 file; her live girths matched within 2%, so her OBody morphs are
    // near-nil and her ratios collapse to ~1.0 = capsules at the dialed base). Her hoof-stretched
    // bbox shifts the bands vs a human body, but the SAME shifted bands produced this neutral, so
    // the shift cancels in the ratio. breastZrel derived with kSpine2BindZ (+5.32 = mound above
    // the joint); cup 8.16.
    static constexpr float kYvanniNeutral[9] = { 11.83f, 17.22f, 9.61f, 14.01f, 14.84f, 7.79f, 3.38f, 5.32f, 8.16f };
    static const float* NeutralTableOf(int vc)
    {
        if (vc == 18436) return k3baNeutral;
        if (vc == 13554) return kCbbeNeutral;
        if (vc == 12888) return kYvanniNeutral;            // Draenei custom CBBE (Yvanni)
        return nullptr;                                    // knob set (Softbody / user-captured)
    }
    static float NeutralOf(int region, int vc)             // region 0..6
    {
        // ★ ReShape v2: ONE neutral for EVERY body type — Lydia IS neutralShape (user directive).
        // No per-body fingerprint tables: bone-anchored measurement is already base-mesh
        // independent, so a 3BA/CBBE body that genuinely IS bustier should read bustier and get a
        // bigger capsule (that is the whole point of direct measurement). vc == -1 is the v2
        // sentinel stamped at latch. A 0 neutral = UNCAPTURED -> ratio resolve fails -> region inert.
        if (vc == -1) return ObjectHold::BoneNeutral(region);
        if (const float* t = NeutralTableOf(vc)) return t[region];
        return ObjectHold::MeshNeutral(region);
    }
    static float NeutralBreastZOf(int vc)
    {
        // v2.1: SAG re-enabled for the breast free-capsule only (user refinement — it must drop as
        // it grows). Every RING capsule still stays horizontal; this neutral feeds only the two
        // spine2 breast children via MeshShiftDeltas. 0 = uncaptured -> vertical stays off.
        if (vc == -1) return ObjectHold::BoneNeutralBreastZ();
        if (const float* t = NeutralTableOf(vc)) return t[7];
        return ObjectHold::MeshNeutralBreastZ();
    }
    static float NeutralCupOf(int vc)
    {
        if (vc == -1) return ObjectHold::BoneNeutralCup();
        if (const float* t = NeutralTableOf(vc)) return t[8];
        return ObjectHold::MeshNeutralBreastCup();
    }

    // ROUTE B read-time resolver (review 2026-07-18): measured ratio for ONE region, or false ->
    // slider path. Live at read time: the master toggle, neutral edits, and clamps all apply on
    // the next re-dress with no re-latch. Factor < 0.05 keeps the documented "factor 0 = region
    // OFF" semantics (and guards the net inversion against divide-by-tiny). The ratio is CLAMPED
    // HERE so radius and the translation net share the same safety band.
    // ── 2026-07-23: MeshRegionRatio() DELETED — girth/slider generation, replaced by UV landmarks.

    // ── DIRECT GEOMETRIC SHIFTS (2026-07-19b, the Sofia ladder lesson): the capsule moves by the
    // distance the measured SURFACE moved — u per u — never through slider-unit inversion (which
    // turned Sofia's real 1.77u of butt growth into an 8.2u shift). Vertical breast response is
    // MEASURED sag: the front-mass height delta vs the neutral (down when she sags — no more
    // guessed "up" constant). Bounded ±12u.
    // ══ UV ReShape (2026-07-23) — THE shape system ══════════════════════════════════════════════
    // Every channel is a straight line between one anatomical point and the XP32 node that owns
    // it, compared against Lydia's neutral. No girth statistic, no base-mesh fingerprint, no
    // slider fallback, and NO SECOND PATH that can silently take over (the failure that cost two
    // sessions). If the landmark is missing the channel simply does nothing.
    //
    //   chest -> spine2 ring    belly -> spine1 ring    waist -> spine0 ring
    //   butt  -> COM C16/C17    breast -> spine2 C11/C12 (its own model, below)
    //
    // RINGS scale RADIALLY only. Z is never touched here: height is ReScale's job, and the
    // apply path already multiplies Z by es alone.
    static int LmIndexForRegion(int region)
    {
        switch (region) {
        case BodyScale::kChest: return kLmChest;
        case BodyScale::kBelly: return kLmBelly;
        case BodyScale::kWaist: return kLmWaist;
        case BodyScale::kButt:  return kLmButt;
        default: return -1;               // thighs / arms / head — no UV point yet
        }
    }

    // Radial distance of a landmark from its own node, in the XY plane. This is "how far the
    // flesh sits from the spine axis at that band" — the only thing a ring capsule cares about.
    static inline float LmRadial(const float p[3]) { return std::sqrt(p[0]*p[0] + p[1]*p[1]); }

    static bool UvRegionRatio(const RegionData& d, int region, float* outRatio)
    {
        if (!ObjectHold::LmReShapeEnabled()) return false;
        // ── LIMBS: the driver is the CHORD between the pair, not a distance-from-node. A limb
        // capsule only ever grows in RADIUS (user spec), so girth across the band is the whole
        // measurement — and a chord is immune to any bind-frame error, since a constant offset
        // cancels in a difference. That is why the arm channel is trustworthy even while the
        // arm's bind constant was wrong.
        if (region == BodyScale::kThighs || region == BodyScale::kUpperArms) {
            const bool leg = (region == BodyScale::kThighs);
            const int ia = leg ? kLmLegA : kLmArmA, ib = leg ? kLmLegB : kLmArmB;
            if (!d.lmOk[ia] || !d.lmOk[ib]) return false;
            const float gain = d.male ? ObjectHold::LmRegionGainM(region)
                                      : ObjectHold::LmRegionGain(region);
            if (gain < 0.001f) return false;

            const float nC = d.male         ? ObjectHold::LmNeutLimbChordM(region)
                           : d.neutSculpt   ? ObjectHold::LmNeutLimbChord(region)
                                            : ObjectHold::LmNeutLimbChordLegacy(region);
            if (nC < 1.f) return false;
            const float dx = d.lmPos[ia][0] - d.lmPos[ib][0];
            const float dy = d.lmPos[ia][1] - d.lmPos[ib][1];
            const float dz = d.lmPos[ia][2] - d.lmPos[ib][2];
            const float gC = std::sqrt(dx*dx + dy*dy + dz*dz);
            if (gC < 1.f) return false;
            float r = 1.f + (gC / nC - 1.f) * gain;
            const float lo = ObjectHold::LmClampLo(), hi = ObjectHold::LmClampHi();
            if (r < lo) r = lo; else if (r > hi) r = hi;

            if (!d.male) r *= d.neutSculpt ? ObjectHold::LmRegionStrength(region)
                                           : ObjectHold::LmRegionStrengthLegacy(region);
            *outRatio = r;
            return true;
        }
        const int idx = LmIndexForRegion(region);
        if (idx < 0 || !d.lmOk[idx]) return false;
        const float gain = d.male ? ObjectHold::LmRegionGainM(region)
                                  : ObjectHold::LmRegionGain(region);
        if (gain < 0.001f) return false;                  // channel disabled
        // SEX ROUTE (2026-08-21): rings resolve against the neutral table of the SEX the
        // landmarks were measured with. Female = the untouched original call; male = the
        // lmNeutM* knobs (0 radial fails the < 1 check = channel self-disabled, doc 04 §10b).
        float neut[3];
        if (d.male)            ObjectHold::LmNeutralPosM(idx, neut);
        else if (d.neutSculpt) ObjectHold::LmNeutralPos(idx, neut);
        else                   ObjectHold::LmNeutralPosLegacy(idx, neut);
        const float nR = LmRadial(neut), gR = LmRadial(d.lmPos[idx]);
        if (nR < 1.f || gR < 1.f) return false;           // degenerate — refuse rather than guess
        float r = 1.f + (gR / nR - 1.f) * gain;
        const float lo = ObjectHold::LmClampLo(), hi = ObjectHold::LmClampHi();
        if (r < lo) r = lo; else if (r > hi) r = hi;
        if (!d.male) r *= d.neutSculpt ? ObjectHold::LmRegionStrength(region)
                                       : ObjectHold::LmRegionStrengthLegacy(region);
        *outRatio = r;
        return true;
    }

    // ── BREAST MODEL ───────────────────────────────────────────────────────────────────────────
    // The one channel with no constant and no ring geometry, so it is COMPUTED OUTRIGHT rather
    // than nudged from a knob: both endpoints and the radius come straight from her measurements.
    // Fitted from the two bodyScale-0 anchors and validated on Lydia as a holdout (0.12u miss on
    // a body that was not in the fit). Values are scale-free — es still rides on top.
    static bool UvBreastCapsule(const RegionData& d, float a[3], float b[3], float* r)
    {
        if (!ObjectHold::LmReShapeEnabled() || !d.lmBreastOk) return false;
        const float bd = d.lmBreastDist;
        if (bd < 0.2f || bd > 20.f || d.lmCup < 1.f || d.lmCup > 40.f) return false;  // implausible
        float m[14]; ObjectHold::LmBreastModel(m);
        float ex[5]; ObjectHold::LmBreastModelEx(ex);
        // SATURATED drivers (2026-07-23): the linear fits hold through the calibrated range and
        // are CLAMPED beyond it. An extreme preset gets the boundary response instead of an
        // extrapolation — and can never again pull a correction that reshapes the middle.
        float cup = d.lmCup, sag = d.lmSag;

        const float cupSat = d.neutSculpt ? ex[2] : ObjectHold::LmBrCupSatLegacy();
        if (cup > cupSat) cup = cupSat;
        if (sag < ex[3]) sag = ex[3]; else if (sag > ex[4]) sag = ex[4];
        // HEIGHT term (the Imperial finding): the mound's own height on the chest, straight from
        // the up/dn landmarks. Sag = tilt (internal droop-shape); this = where the mass SITS.
        // The two are independent — the Imperial dropped 0.87u of height at ~zero tilt change.
        const float midZ = (d.lmPos[kLmBrUp][2] + d.lmPos[kLmBrDn][2]) * 0.5f;
        const float hOff = ex[0] * (midZ - ex[1]);                  // ~1:1, capsule follows flesh
        a[1] = m[0] + m[1] * bd;      b[1] = m[2] + m[3] * bd;      // forward  <- breastDistance
        a[2] = m[4] + m[5] * sag + hOff;                            // vertical <- tilt + height
        b[2] = m[6] + m[7] * sag + hOff;
        *r   = m[8] + m[9] * cup;                                   // radius   <- cup (saturated)
        a[0] = m[10];                                               // root X never moved
        b[0] = m[12] + m[11] * (b[1] - m[13]);                      // lateral = 25% of forward
        if (*r < 0.5f) *r = 0.5f;                                   // never degenerate
        return true;
    }

    // ══ BREAST CUP EXPORT (2026-09-03, VRTE_API_Change_Request_BreastTouchReach) ═══════════════
    // The measured vertical extent of this actor's mound (|brUp - brDn|), the same driver the
    // radius model consumes. The touch engine needs it because the radius SATURATES at
    // lmBrCupSat 10.40 while the flesh keeps growing — above the clamp the capsule stops
    // tracking the body entirely, and the contact test has to make up the difference. Returns 0
    // when this actor has no latched landmark set (never measured, or the set was rejected).
    // ⚠ READ-ONLY and cheap: one map lookup, no sampling, no side effects.
    float BreastCupOf(std::uint32_t actorId)
    {
        auto it = s_regionRatio.find(actorId);
        if (it == s_regionRatio.end() || !it->second.latched || !it->second.lmBreastOk) return 0.f;
        return it->second.lmCup;
    }

    bool ReShapeBodyShape(std::uint32_t actorId, std::string& nameOut)
    {
        nameOut.clear();
        auto it = s_regionRatio.find(actorId);
        if (it == s_regionRatio.end() || !it->second.latched || !it->second.measOk || it->second.male || it->second.meshName.empty())
            return false;
        nameOut = it->second.meshName;
        return true;
    }

    bool ReShapeUpperChestPoint(std::uint32_t actorId, float outBrUp[3], float outChest[3])
    {
        for (int i = 0; i < 3; ++i) { outBrUp[i] = 0.f; outChest[i] = 0.f; }
        auto it = s_regionRatio.find(actorId);
        if (it == s_regionRatio.end() || !it->second.latched || !it->second.measOk || it->second.male || !it->second.lmOk[kLmBrUp])
            return false;
        for (int i = 0; i < 3; ++i) outBrUp[i] = it->second.lmPos[kLmBrUp][i];
        if (it->second.lmOk[kLmChest])
            for (int i = 0; i < 3; ++i) outChest[i] = it->second.lmPos[kLmChest][i];
        return true;
    }

    // ══ LANDMARK BUTT FIT (2026-07-22) ══════════════════════════════════════════════════════════
    // Where this actor's cheek capsule must move relative to the neutral. Her butt_cheek landmark is
    // a REAL VERTEX ON HER SKIN found by UV, so there is no girth statistic, no neutral mesh and no
    // body-type fingerprint in the chain — just her flesh and the COM joint. Pushed lmButtOutU along
    // its own outward radial it becomes the point the capsule should occupy; the difference against
    // the Lydia anchor is the translation.
    //   * Full 3D on purpose. The legacy shift moved the cheeks on Y alone, so a butt that is wider
    //     or sits lower (Sofia: +0.4 out, -0.25 down vs Lydia) could never be reached.
    //   * Scale-free base-mesh units, added BEFORE the es multiply in ApplyScaleShape — same
    //     convention as the legacy shift, so the skeleton scale still rides on top exactly once.
    // The cheek anchor for a given sex (2026-08-21). Female = the hand-confirmed knob, which
    // stores Lydia's landmark ALREADY pushed — untouched. Male = the derived raw landmark
    // pushed along its own outward radial AT READ TIME: one male knob (the raw landmark)
    // instead of a second pre-pushed copy, and any lmButtOutU retune stays consistent between
    // the sexes automatically. A zero male landmark = uncaptured -> false = the cheek fit
    // self-disables (doc 04 §10b) and the capsules keep their knob placement.
    static bool ButtNeutralAnchor(bool male, bool sculpt, float out[3])
    {

        if (!male) {
            if (sculpt) ObjectHold::LmButtNeutral(out);
            else        ObjectHold::LmButtNeutralLegacy(out);
            return true;
        }
        ObjectHold::LmNeutralPosM(kLmButt, out);
        const float nr = std::sqrt(out[0] * out[0] + out[1] * out[1]);
        if (nr < 1.f) return false;
        const float push = ObjectHold::LmButtOutU();
        out[0] += push * (out[0] / nr);
        out[1] += push * (out[1] / nr);
        return true;
    }

    static bool ButtLandmarkDelta(RE::Actor* actor, float out[3])
    {
        out[0] = out[1] = out[2] = 0.f;
        if (!actor || !ObjectHold::LmButtFitEnabled()) return false;
        auto it = s_regionRatio.find(actor->GetFormID());
        if (it == s_regionRatio.end() || !it->second.latched || !it->second.lmButtOk) return false;
        const float* p   = it->second.lmButt;
        const float  rad = std::sqrt(p[0] * p[0] + p[1] * p[1]);
        if (rad < 1.f) return false;              // degenerate reading — refuse rather than guess
        const float push = ObjectHold::LmButtOutU();
        float neut[3];
        if (!ButtNeutralAnchor(it->second.male, it->second.neutSculpt, neut)) return false;   // male uncaptured -> inert
        out[0] = p[0] + push * (p[0] / rad) - neut[0];
        out[1] = p[1] + push * (p[1] / rad) - neut[1];
        out[2] = p[2]                       - neut[2];   // push is radial (XY) — height is raw
        // PROPORTIONAL damp: scales the DISPLACEMENT, so a neutral-shaped body (delta ~0) is
        // untouched at any gain while extreme presets are reined in. 2026-07-23 user finding:
        // the overshoot is a high-end problem, so it must be fixed on the slope, never with a
        // flat push — a flat push drags zero-slider bodies off a placement already confirmed.
        const float pg = ObjectHold::LmButtPosGain();
        out[0] *= pg; out[1] *= pg; out[2] *= pg;
        auto bound = [](float v) { return v > 6.f ? 6.f : (v < -6.f ? -6.f : v); };
        out[0] = bound(out[0]); out[1] = bound(out[1]); out[2] = bound(out[2]);
        return true;
    }

    // ── 2026-07-23: MeshShiftDeltas() DELETED — girth/slider generation, replaced by UV landmarks.

    // ── ReShape == ReScale (2026-07-19c, USER ARCHITECTURAL DIRECTIVE): the measured shape
    // ratio applies EXACTLY like trueScale — endpoints AND radius, per region. Radius-only shape
    // (the 2026-07-15 rule) remains SLIDER-mode behavior; in MEASURED mode the ring must MOVE
    // with the flesh ("no amount of radius shrinking pulls a capsule ring inward" — M'rissi).
    // Long bones take shape on RADIUS only (shape never lengthens limbs); torso rings + the COM
    // cheeks scale their radial X/Y offsets too; Z (along-bone/height) never shape-scales. COM
    // ring/inner-pelvis children carry region -1 and take no shape at all.
    static float BodyScaleRegionRatio(RE::Actor* actor, int slot, int child);   // defined below

    static void ApplyScaleShape(RE::Actor* actor, int slot, int child,
                                float a[3], float b[3], float* r, bool withEs = true)
    {
        // withEs=false (2026-08-23 V2.0): the knobless BAKED-children pass feeds geometry the
        // ENGINE already actor-scaled at rig creation (measured: Faralda's baked C14 reads
        // 1.059x Lydia's), so only the q/rb shape machinery below may apply — es would double.
        const float es = withEs ? CapScaleOf(actor) : 1.f;
        // ── UV ReShape (2026-07-23): the ring ratio now comes from ONE source, the landmark
        // distance-from-node against Lydia's neutral. The girth sampler and the OBody-slider
        // fallback that used to feed this are gone — a second source that can quietly take over
        // is exactly what produced capsules nobody could account for.
        // SEX SAFETY (2026-08-21): no sex check needed HERE — and that is by construction,
        // not omission. A male in maleGeometry 0/2 latches an EMPTY record (no lmOk anywhere;
        // a record measured under mode 1 cannot linger here either — the MALE-GEOMETRY MODE
        // EDGE erases male records on every flip)
        // so UvRegionRatio declines and q stays 1; in mode 1 the record is male-stamped and
        // UvRegionRatio resolves against the MALE table. The 2026-08-21 defect (female UVs on
        // FF0028CA) existed precisely because this path bypassed BodyScaleRegionRatio's male
        // gate — the fix lives at the latch, the single source both paths drink from.
        float q = 1.f;
        if (actor) {
            const int reg = RegionForSlotChild(slot, child);
            if (reg >= 0 && reg != BodyScale::kBreasts && reg != BodyScale::kButt) {
                auto it = s_regionRatio.find(actor->GetFormID());
                float uq = 1.f;
                if (it != s_regionRatio.end() && it->second.latched &&
                    UvRegionRatio(it->second, reg, &uq))
                    q = uq;
            }
        }
        // raceBias (2026-07-19e): flat per-race lateral+radius bias — fur-race measurement
        // correction (M'rissi's mesh reads wider than her judged silhouette). Height untouched.
        const float rb = actor ? ObjectHold::RaceBiasOf(actor->GetRace()) : 1.f;
        float qEnd = 1.f;
        // The four FREE capsules (breasts C11/12, cheeks C16/17) are placed by their own UV model
        // and must never be endpoint-scaled on top of it (user spec).
        const bool freeCap = (slot == 6 && (child == 11 || child == 12)) ||
                             (slot == 11 && (child == 16 || child == 17));
        // RINGS move radially by the same ratio that sets their radius — the capsule ring opens
        // outward to meet the flesh. LONG BONES (arms/legs) grow in RADIUS ONLY (user spec), so
        // their endpoints are never scaled: qEnd stays 1 and only *r takes the ratio.
        if (!freeCap && q != 1.f) {
            static constexpr bool kLongBone[12] = { false, true, true, false, false, false,
                                                    false, false, true, true, false, false };
            if (slot >= 0 && slot < 12 && !kLongBone[slot]) qEnd = q;
        }
        a[0] *= es * qEnd * rb; a[1] *= es * qEnd * rb; a[2] *= es;
        b[0] *= es * qEnd * rb; b[1] *= es * qEnd * rb; b[2] *= es;
        *r   *= es * q * rb;
    }

    // ── 2026-07-23: BodyScaleRegionNet() DELETED — girth/slider generation, replaced by UV landmarks.

    // ── BEAST HEAD GATE (2026-07-26, user: "No head scaling for them"): Khajiit/Argonian head
    // meshes use entirely different UV layouts than the human femalehead, so the nose/chin
    // landmarks land on random anatomy and the ratio wrecks the skull (eye-confirmed on spawned
    // Khajiit + Argonian). Any actor whose race FEMALE skeleton is one of our beast files gets
    // NO head channel at all — head capsules ride es x baked, the pre-head-channel behavior.
    // Detection = the race skeleton path (the sculpt-gate pattern), so every beast race the
    // ini maps is covered automatically, with zero race lists to maintain.
    // The ONLY correct death test in this codebase — Actor::IsDead() reports kRestrained as dead
    // (pitfall ledger line 72). Every gate that means "she is a corpse" must use this.
    static bool PpbTrulyDead(RE::Actor* actor)
    {
        if (!actor) return false;
        const auto l = actor->GetLifeState();
        return l == RE::ACTOR_LIFE_STATE::kDead || l == RE::ACTOR_LIFE_STATE::kDying;
    }

    // ── 2026-08-18: read the skeleton model for the ACTOR'S OWN SEX. Every site below used to
    // hardcode kFemale, which reads the wrong path the moment a male carries a PPB skeleton.
    // Kept as one helper so there is a single place to be wrong.
    static const char* SkeletonModelForActor(RE::Actor* actor, RE::TESRace* race)
    {
        if (!race) return nullptr;
        auto* base = actor ? actor->GetActorBase() : nullptr;
        const auto sex = (base && !base->IsFemale()) ? RE::SEXES::kMale : RE::SEXES::kFemale;
        return race->skeletonModels[sex].GetModel();
    }

    static bool IsBeastSkeletonActor(RE::Actor* actor);
    // public wrapper for the API's name routing (2026-08-22: beast heads need their own names)
    bool IsBeastActorForNames(RE::Actor* actor) { return IsBeastSkeletonActor(actor); }
    static bool IsBeastSkeletonActor(RE::Actor* actor)
    {
        auto* base = actor ? actor->GetActorBase() : nullptr;
        auto* race = base ? base->GetRace() : nullptr;
        if (!race) return false;
        const char* mdl = SkeletonModelForActor(actor, race);
        if (!mdl) return false;
        for (const char* p = mdl; *p; ++p)
            if ((*p == 'b' || *p == 'B') && _strnicmp(p, "beast", 5) == 0) return true;
        return false;
    }

    static float HeadMethodRatio(const RegionData& d, int m)
    {
        switch (m) {
        case 0: {
            if (!(d.lmNoseOk && d.lmChinOk)) return -1.f;
            const float nn = ObjectHold::LmNeutNoseChin();
            const float dx = d.lmNose[0] - d.lmChin[0], dy = d.lmNose[1] - d.lmChin[1],
                        dz = d.lmNose[2] - d.lmChin[2];
            const float fh = std::sqrt(dx*dx + dy*dy + dz*dz);
            const float g  = ObjectHold::LmRegionGain(BodyScale::kHead);
            if (!(nn > 1.f && fh > 1.f && g > 0.001f)) return -1.f;
            return 1.f + (fh / nn - 1.f) * g;
        }
        case 1: {
            if (!d.eyeOk) return -1.f;
            const float nn = ObjectHold::LmNeutEyeSpacing();
            if (!(nn > 1.f && d.eyeSpacing > 1.f)) return -1.f;
            return 1.f + (d.eyeSpacing / nn - 1.f) * ObjectHold::LmGainHeadEye();
        }
        case 2: {
            if (!d.headBoundOk) return -1.f;
            const float nn = ObjectHold::LmNeutHeadBoundR();
            if (!(nn > 1.f && d.headBoundR > 1.f)) return -1.f;
            return 1.f + (d.headBoundR / nn - 1.f) * ObjectHold::LmGainHeadSkull();
        }
        default: return -1.f;
        }
    }
    static const char* HeadMethodName(int m) { return m == 0 ? "noseChin" : (m == 1 ? "eyes" : "skull"); }
    static const char* HeadBoundSrcName(int s) {
        return s == 3 ? "uv-head" : (s == 2 ? "count-paired" : (s == 1 ? "by size" : "none")); }

    static float HeadRatioOf(const RegionData& d, int* outUsed = nullptr)
    {
        float lo = ObjectHold::LmClampLo(), hi = ObjectHold::LmClampHi();
        if (hi < lo) hi = lo;
        float hs = 1.f;
        if (ObjectHold::LmHeadNodeScaleOn()) {
            hs = d.headNodeScale;
            if (!(hs > 0.f) || !(hs < 100.f)) hs = 1.f;
            else hs = hs < 0.25f ? 0.25f : (hs > 4.f ? 4.f : hs);
        }
        const int want = ObjectHold::LmHeadMethod();
        const int order[3] = { want, 2, 0 };
        int used = -2;
        float r = 1.f;
        for (int k = 0; k < 3 && used == -2; ++k) {
            const int m = order[k];
            if (k > 0 && m == want) continue;
            const float q = HeadMethodRatio(d, m);
            if (q > 0.f) { r = q; used = m; }
        }
        if (used == -2 && d.headSrc != 0 && d.headRef > 1.f) {
            r = 1.f + (d.headRaw / d.headRef - 1.f) * ObjectHold::BodyScaleRegionFactor(BodyScale::kHead);
            used = -1;
        }
        r = r < lo ? lo : (r > hi ? hi : r);
        if (outUsed) *outUsed = used;
        return r * hs;
    }

    static void HeadSizeReceipt(std::uint32_t id, const RegionData& d)
    {
        int used = -2;
        const float ratio = HeadRatioOf(d, &used);
        const int   want  = ObjectHold::LmHeadMethod();
        const float r0 = HeadMethodRatio(d, 0), r1 = HeadMethodRatio(d, 1), r2 = HeadMethodRatio(d, 2);
        char sN[32] = "n/a", sE[32] = "n/a", sS[32] = "n/a", fb[96] = "";
        if (r0 > 0.f) std::snprintf(sN, sizeof(sN), "%.3f (r %.3f)", d.noseChin,   r0);
        if (r1 > 0.f) std::snprintf(sE, sizeof(sE), "%.3f (r %.3f)", d.eyeSpacing, r1);
        if (r2 > 0.f) std::snprintf(sS, sizeof(sS), "%.3f (r %.3f)", d.headBoundR, r2);
        if (used != want)
            std::snprintf(fb, sizeof(fb), " [fallback: %s missing -> %s]", HeadMethodName(want),
                          used >= 0 ? HeadMethodName(used) : (used == -1 ? "extent" : "1.0"));
        logger::info("HEADSIZE {:08X} method={} {} noseChin={} eyes={} skull={} [{} '{}' nv={}] "
                     "headNode/root={:.3f}{} -> ratio {:.3f}{}",
                     id, want, HeadMethodName(want), sN, sE, sS,
                     HeadBoundSrcName(d.headBoundSrc), d.headBoundName.c_str(), d.headBoundNv,
                     d.headNodeScale, ObjectHold::LmHeadNodeScaleOn() ? "" : " (off)", ratio, fb);
    }

    // ── 2026-07-23: REWRITTEN onto UV landmarks. The girth resolver and the OBody-SLIDER FALLBACK
    // that used to live here are DELETED, not disabled. The fallback is the specific thing that
    // burned two sessions: with the old two-knob gating it became the sole active path while every
    // log line described it as inactive, so capsules carried up to 1.6u of offset nobody could
    // account for. There is now ONE source, and a missing landmark yields 1.0 (do nothing) rather
    // than a guess from a different measurement system.
    static float BodyScaleRegionRatio(RE::Actor* actor, int slot, int child)
    {
        if (!actor) return 1.f;

        if (ObjectHold::MaleGeometryMode() != 1) {
            auto* mb = actor->GetActorBase();
            if (mb && !mb->IsFemale()) return 1.f;
        }
        auto it = s_regionRatio.find(actor->GetFormID());
        if (it == s_regionRatio.end() || !it->second.latched) return 1.f;
        if (it->second.kidInert) return 1.f;

        const int region = RegionForSlotChild(slot, child);
        if (region < 0) return 1.f;
        const RegionData& d = it->second;
        // HEAD keeps its own extent-based measure until the nose/chin UV landmarks land — it is
        // the one region with a working non-UV source, and dropping it would regress Faralda-class
        // NPCs for no gain. Everything else is UV or nothing.
        if (region == BodyScale::kHead) {
            if (IsBeastSkeletonActor(actor)) return 1.f;

            return HeadRatioOf(d);
        }
        float uq = 1.f;
        if (UvRegionRatio(d, region, &uq)) return uq;   // already clamped inside
        return 1.f;
    }

    float CapsuleScaleOf(RE::Actor* actor) { return CapScaleOf(actor); }
    float ShapeRatioOfSlot(RE::Actor* actor, int slot) { return BodyScaleRegionRatio(actor, slot, 1); }

    // CapScaleOf (the uniform re-scale) x this region's body-shape ratio — the SINGLE seam Body-Scale
    // uses. Swapped in at the four CapScaleOf geometry sites so every capsule still moves ONLY through
    // the existing endpoint/radius x scalar -> WriteCapsule path (spec A). child = the ApplyListSlot
    // child index (0 = the main capsule for the single-capsule / gen-sweep / auto-fit sites).
    static float CapRegionScaleOf(RE::Actor* actor, int slot, int child)
    {
        return CapScaleOf(actor) * BodyScaleRegionRatio(actor, slot, child);
    }

    static bool NeutSculptFamily(RE::Actor* actor)
    {
        const CapsuleDescriptor::FamilyDesc* fam = actor ? CapsuleDescriptor::DescOf(actor) : nullptr;
        return fam && (fam->famFlags & CapsuleDescriptor::kFamRtBaked) != 0;
    }

    struct O3Read {
        bool           measOk{ false }, fullRead{ false }, male{ false }, neutSculpt{ false }, kidInert{ false };
        int            nAcc{ 0 };
        std::uint64_t  morphSig{ 0 };
        std::string    watchName, meshName;
        std::uintptr_t watchPart{ 0 };
    };

    static void O3KeepFullRead(RE::Actor* actor, std::uint32_t id, const O3Read& o3, int defined, RegionData& d)
    {
        if (o3.fullRead) {
            s_lastFull[id] = d;
            return;
        }
        if (!O3KeepsFor(o3.male)) return;
        auto lf = s_lastFull.find(id);
        if (lf == s_lastFull.end()) return;
        std::string why;
        if (O3Invalid(lf->second, o3.morphSig, o3.male, o3.neutSculpt, o3.kidInert, why)) {
            logger::info("BodyScale {:08X} her last FULL read DROPPED - her body changed ({}) -> this {} read stands (lmKeepFullRead {})", id, why,
                         o3.measOk ? "PARTIAL" : "failed", ObjectHold::LmKeepFullReadLevel());
            s_lastFull.erase(lf);
            return;
        }

        std::string    triedName = o3.watchName;
        std::uintptr_t triedPart = o3.watchPart;
        d = lf->second;
        if (!triedPart && !d.meshName.empty()) {
            if (auto* r3T = actor ? actor->Get3D() : nullptr) {
                if (auto* oT = r3T->GetObjectByName(RE::BSFixedString(d.meshName.c_str()))) {
                    if (auto* gT = oT->AsGeometry()) {
                        auto* siT = gT->GetGeometryRuntimeData().skinInstance.get();
                        triedPart = reinterpret_cast<std::uintptr_t>(siT ? siT->skinPartition.get() : nullptr);
                        triedName = d.meshName;
                    }
                }
            }
        }
        if (triedPart) { d.watchName = triedName; d.watchPart = triedPart; }
        d.keptFull        = true;
        d.latched         = true;
        s_regionRatio[id] = d;
        logger::info("BodyScale {:08X} {} read ({}/{} on '{}'{}) -> her last FULL read of '{}' ({}/{}) is kept (lmKeepFullRead {}) - watching '{}' "
                     "0x{:X} (measured again when that skin changes; dropped when her body changes)",
                     id, o3.measOk ? "PARTIAL" : "FAILED", o3.nAcc, defined, o3.meshName.empty() ? std::string("(none)") : o3.meshName,
                     o3.measOk ? " - dressed" : "", d.meshName, d.nAcc, defined, ObjectHold::LmKeepFullReadLevel(), d.watchName, d.watchPart);
    }

    static bool O3FullRead(bool male, int nAcc)
    {
        int defined = 0;
        for (int m = 0; m < kNumUvLandmarks; ++m)
            if ((male ? kUvLandmarksMale[m].u : kUvLandmarks[m].u) >= 0.f) ++defined;
        const int need = defined > 1 ? defined - 1 : defined;
        return nAcc >= need;
    }
    static std::string O3VerdictTail(RE::Actor* actor, std::uint32_t id, bool male, int nAcc)
    {
        if (O3FullRead(male, nAcc)) return "those channels go neutral (a FULL read: it replaces her record)";
        const auto  lf = s_lastFull.find(id);
        std::string why;
        if (!O3KeepsFor(male) || lf == s_lastFull.end() ||
            O3Invalid(lf->second, Interop::MorphSignature(actor), male, !male && NeutSculptFamily(actor), false, why))
            return "those channels go neutral (no full read of her is kept this session)";
        return fmt::format("those channels hold (her last FULL read of '{}' is kept, lmKeepFullRead {})", lf->second.meshName,
                           ObjectHold::LmKeepFullReadLevel());
    }

    static bool ReadGameFile(const std::string& a_path, std::vector<std::uint8_t>& out) { return GameFile::Read(a_path, out); }
    struct DiskBody {
        bool        tried{ false }, ok{ false };
        std::string why;
        std::string nif1, nif0, tri;
        std::string shape;
        bool        hasTri{ false }, inTri{ false }, have0{ false };
        BodyDiskCore::VertexSet  base;
        std::vector<float>       pos0;
        BodyDiskCore::TriShape   triS;
        std::vector<int>         lmMorphs;
        BodyDiskCore::DecodeNote note;
        std::size_t              bytes1{ 0 }, bytes0{ 0 }, bytesT{ 0 };
        int                      nParts{ 0 }, nBones{ 0 };
        double                   ms{ 0.0 };
    };
    static std::unordered_map<std::string, DiskBody> s_diskBody;
    static bool EndsWithI(const std::string& a_s, const char* a_suf)
    {
        const std::size_t n = std::strlen(a_suf);
        return a_s.size() >= n && BodyDiskCore::IEq(a_s.substr(a_s.size() - n), a_suf);
    }
    static void HolePreload(const DiskBody& f, const std::vector<std::uint8_t>& a_d1, const char* a_when, DiskIo& io);
    static void LoadDiskBody(DiskBody& f, const char* a_when, DiskIo& io)
    {
        f.tried = true;
        const auto t0 = std::chrono::steady_clock::now();
        auto refuse = [&](std::string a_why) {
            f.why = std::move(a_why);
            io.Say(fmt::format("DISKREAD FILE '{}' REFUSED ({}) ({}) - every NPC of this body file takes today's live read", f.nif1, f.why, a_when));
        };
        std::vector<std::uint8_t> d1;
        if (!io.Read(f.nif1, d1)) return refuse("file not found (loose + BSA)");
        f.bytes1 = d1.size();
        BodyDiskCore::NifInfo info;
        std::string           why;
        if (!BodyDiskCore::ReadNifInfo(d1.data(), d1.size(), info, why)) return refuse("parse: " + why);
        BodyDiskCore::PickedBody pb;
        if (!BodyDiskCore::PickBodyShape(d1.data(), d1.size(), info, [](const std::string&) { return false; }, pb))
            return refuse("no body shape:" + pb.why);
        f.shape  = info.shapes[static_cast<std::size_t>(pb.shape)].name;
        f.base   = std::move(pb.vs);
        f.note   = pb.note;
        f.nParts = static_cast<int>(pb.skin.parts.size());
        f.nBones = static_cast<int>(pb.skin.boneNames.size());
        if (!f.base.uvOk) return refuse("'" + f.shape + "' has no UV channel");

        std::string why0;
        if (!f.nif0.empty() && !BodyDiskCore::IEq(f.nif0, f.nif1)) {
            std::vector<std::uint8_t> d0;
            BodyDiskCore::NifInfo     i0;
            if (!io.Read(f.nif0, d0)) why0 = "_0 not found";
            else if (!BodyDiskCore::ReadNifInfo(d0.data(), d0.size(), i0, why)) why0 = "_0 parse: " + why;
            else {
                f.bytes0 = d0.size();
                const BodyDiskCore::NifShape* s0 = nullptr;
                for (const auto& sh : i0.shapes) if (BodyDiskCore::IEq(sh.name, f.shape)) { s0 = &sh; break; }
                BodyDiskCore::NifSkin    k0;
                BodyDiskCore::VertexSet  v0;
                BodyDiskCore::DecodeNote n0;
                if (!s0) why0 = "_0 has no shape '" + f.shape + "'";
                else if (!BodyDiskCore::ReadNifSkin(d0.data(), d0.size(), i0, *s0, k0, why) || !BodyDiskCore::DecodeSkin(k0, v0, n0, why)) why0 = "_0: " + why;
                else if (v0.n != f.base.n) why0 = fmt::format("_0 has {} vertices, _1 {}", v0.n, f.base.n);
                else {
                    f.pos0.resize(3ull * static_cast<std::size_t>(v0.n));
                    for (int i = 0; i < v0.n; ++i) {
                        f.pos0[3ull * i]     = v0.v[static_cast<std::size_t>(i)].x;
                        f.pos0[3ull * i + 1] = v0.v[static_cast<std::size_t>(i)].y;
                        f.pos0[3ull * i + 2] = v0.v[static_cast<std::size_t>(i)].z;
                    }
                    f.have0 = true;
                }
            }
        } else why0 = "no _0 / _1 name";

        f.hasTri = !info.bodyTri.empty();
        if (f.hasTri) {
            std::string tp = info.bodyTri;
            for (char& c : tp) if (c == '/') c = '\\';
            f.tri = "meshes\\" + BodyDiskCore::Lower(tp);
            std::vector<std::uint8_t> dt;
            if (!io.Read(f.tri, dt)) return refuse("its BODYTRI '" + f.tri + "' not found (RaceMenu reads the same path)");
            f.bytesT = dt.size();
            if (!BodyDiskCore::ReadTri(dt.data(), dt.size(), f.shape, f.triS, why)) return refuse("parse (.tri): " + why);
            f.inTri = f.triS.found;
        }

        {
            std::vector<int> vids;
            for (int m = 0; m < kNumUvLandmarks; ++m)
                for (int sx = 0; sx < 2; ++sx) {
                    const float u = sx ? kUvLandmarksMale[m].u : io.uv[m][0], v = sx ? kUvLandmarksMale[m].v : io.uv[m][1];
                    if (u < 0.f) continue;
                    float      err = 0.f;
                    const int  vi  = BodyDiskCore::NearestUv(f.base, u, v, err);
                    if (vi >= 0 && err <= 0.02f) vids.push_back(vi);
                }
            f.lmMorphs = BodyDiskCore::MorphsTouching(f.triS.vtx, vids);
        }
        f.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        f.ok = true;
        std::size_t rows = 0;
        for (const auto& m : f.triS.vtx) rows += m.vid.size();
        io.Say(fmt::format("DISKREAD FILE '{}' {} B{} + {} read in {:.1f} ms ({}) | shape '{}' {} v stride {} {}, {} partitions, {} bones, skin self-cal off {} {} "
                     "wFirst {} {} {}/32, UV at {} | {} | {} morphs move a landmark vertex (the change trigger){}",
                     f.nif1, f.bytes1, f.have0 ? fmt::format(" + '{}' {} B", f.nif0, f.bytes0) : fmt::format(" (_0: {})", why0),
                     f.hasTri ? fmt::format("'{}' {} B", f.tri, f.bytesT) : std::string("no BODYTRI"), f.ms, a_when, f.shape, f.base.n, f.base.stride,
                     f.note.half ? "half" : "full", f.nParts, f.nBones, f.note.skinOff, f.note.wFmt == 0 ? "half" : "unorm16", f.note.wFirst,
                     f.note.idxMode == 0 ? "GLOBAL" : "part-local", f.note.score, f.note.uvOff,
                     !f.hasTri ? std::string("UNMORPHED (no BODYTRI: RaceMenu's rule)")
                     : !f.inTri ? fmt::format("UNMORPHED (shape '{}' is not in the .tri: RaceMenu's rule)", f.shape)
                                : fmt::format("{} vertex morphs ({} rows) + {} UV morphs", f.triS.vtx.size(), rows, f.triS.uv.size()),
                     f.lmMorphs.size(), pb.why.empty() ? std::string() : " | skipped:" + pb.why));
        HolePreload(f, d1, a_when, io);
    }
    static void LoadDiskBody(DiskBody& f, const char* a_when)
    {
        DiskIo io = DiskIoNow();
        LoadDiskBody(f, a_when, io);
    }

    struct DiskCtx {
        const DiskBody*    f{ nullptr };
        std::string        key, why;
        float              weight{ 0.f };
        int                slider{ 0 };
        bool               mixed{ false };
        std::vector<float> base;
        std::vector<float> strRec, strAll;
        std::vector<float> uvRec;
        int                nVals{ 0 };
    };
    static bool DiskPrepare(RE::Actor* actor, bool male, const char* a_when, DiskCtx& c)
    {
        auto* npc  = actor ? actor->GetActorBase() : nullptr;
        auto* race = actor ? actor->GetRace() : nullptr;
        if (!npc || !race) { c.why = "no base / race"; return false; }
        RE::TESObjectARMO* skin = actor->GetSkin();
        if (!skin) { c.why = "no skin"; return false; }
        RE::TESObjectARMA* arma = skin->GetArmorAddonByMask(race, RE::BGSBipedObjectForm::BipedObjectSlot::kBody);
        if (!arma) { c.why = "no ARMA for her race on slot 32"; return false; }
        const auto  sex = male ? RE::SEXES::kMale : RE::SEXES::kFemale;
        const char* mdl = arma->bipedModels[sex].GetModel();
        if (!mdl || !*mdl) { c.why = "no body model path"; return false; }
        std::string m = mdl;
        for (char& ch : m) if (ch == '/') ch = '\\';
        std::string p1 = "meshes\\" + m, p0;
        if (EndsWithI(p1, "_1.nif")) { p0 = p1; p0[p0.size() - 5] = '0'; }
        else if (EndsWithI(p1, "_0.nif")) { p0 = p1; p1[p1.size() - 5] = '1'; }
        c.key   = BodyDiskCore::Lower(p1);
        auto& f = s_diskBody[c.key];
        if (!f.tried) {
            f.nif1 = p1;
            f.nif0 = p0;
            LoadDiskBody(f, a_when);
        }
        c.f = &f;
        if (!f.ok) { c.why = f.why; return false; }
        c.slider = static_cast<int>(static_cast<std::uint8_t>(arma->data.modelRange[sex]));
        c.weight = npc->weight;
        if (!(c.weight >= 0.f)) c.weight = 0.f;
        if (c.weight > 100.f) c.weight = 100.f;
        c.mixed = (c.slider & 0x02) != 0 && f.have0;
        const std::size_t nv = static_cast<std::size_t>(f.base.n);
        c.base.resize(3 * nv);
        for (std::size_t i = 0; i < nv; ++i) {
            const auto& v = f.base.v[i];
            const float p[3] = { v.x, v.y, v.z };
            for (int k = 0; k < 3; ++k)
                c.base[3 * i + k] = c.mixed ? f.pos0[3 * i + k] + (p[k] - f.pos0[3 * i + k]) * (c.weight / 100.f) : p[k];
        }
        c.strRec.assign(f.triS.vtx.size(), 0.f);
        c.strAll.assign(f.triS.vtx.size(), 0.f);
        c.uvRec.assign(f.triS.uv.size(), 0.f);
        auto* sk = Interop::GetSkee();
        if (sk && Interop::SkeeHasMorphs(actor)) {
            const bool all = ObjectHold::LmDiskReadAllKeys();
            for (std::size_t k = 0; k < f.triS.vtx.size(); ++k) {
                const char* nm = f.triS.vtx[k].name.c_str();
                const float s  = sk->GetBodyMorphs(actor, nm);
                c.strAll[k] = s;
                c.strRec[k] = all ? s : s - sk->GetMorph(actor, nm, "OClothe");
                if (c.strRec[k] != 0.f) ++c.nVals;
            }
            for (std::size_t k = 0; k < f.triS.uv.size(); ++k) {
                const char* nm = f.triS.uv[k].name.c_str();
                const float s  = sk->GetBodyMorphs(actor, nm);
                c.uvRec[k] = all ? s : s - sk->GetMorph(actor, nm, "OClothe");
            }
        }
        return true;
    }

    struct DiskState {
        int           misses{ 0 };
        bool          off{ false };
        bool          no{ false };
        bool          checkDue{ false };
        bool          recheck{ false };
        std::string   fileKey;
        std::uint64_t sigAll{ 0 }, sigRec{ 0 };

        bool               stale{ false };
        float              staleMiss{ 0.f };
        std::string        staleLm, staleShape;
        int                staleN{ 0 };
        std::vector<float> stalePos;
        int                staleRun{ 0 };
        bool               offStale{ false };
        int                agrees{ 0 };
        bool               clothedKey{ false };

        std::shared_ptr<const PpbPelvis::HoleRule::Hole> hole;
        std::string        holeWhy;
        bool               holeTried{ false }, holeAsked{ false };
        std::uint64_t      holeSigAll{ 0 }, holeSigRec{ 0 };
    };
    static std::unordered_map<std::uint32_t, DiskState> s_diskState;

    static int DiskModeFor(RE::Actor* actor, std::uint32_t id)
    {
        const int m = ObjectHold::LmDiskReadMode();
        if (m <= 0) return 0;
        if (IsMaleShape(actor) && !ObjectHold::LmDiskReadMenOn()) return 0;
        const auto it = s_diskState.find(id);
        if (it != s_diskState.end() && (it->second.off || it->second.no)) return 0;
        return m;
    }
    static bool DiskPrimaryFor(RE::Actor* actor, std::uint32_t id) { return DiskModeFor(actor, id) == 2; }

    static std::uint64_t DiskValueSig(RE::Actor* actor, const DiskBody& f, bool a_rec)
    {
        auto* sk = Interop::GetSkee();
        if (!sk || !actor || !Interop::SkeeHasMorphs(actor)) return 0;
        const bool    rec = a_rec && !ObjectHold::LmDiskReadAllKeys();
        std::uint64_t h   = 14695981039346656037ull;
        for (int k : f.lmMorphs) {
            const char* nm = f.triS.vtx[static_cast<std::size_t>(k)].name.c_str();
            float       s  = sk->GetBodyMorphs(actor, nm);
            if (rec) s -= sk->GetMorph(actor, nm, "OClothe");
            std::uint32_t bits = 0;
            std::memcpy(&bits, &s, 4);
            for (int b = 0; b < 4; ++b) { h ^= (bits >> (8 * b)) & 0xFFu; h *= 1099511628211ull; }
        }
        return h;
    }

    struct HoleFile {
        bool                                tried{ false }, ok{ false };
        std::string                         why, tag, vShape, entWhy;
        int                                 variant{ -1 }, pieces{ 0 };
        std::vector<std::uint32_t>          rim, anus, ent;
        float                               pel[13]{};
        std::vector<BodyDiskCore::TriMorph> entMorph;
        std::vector<int>                    holeMorphs;
        double                              ms{ 0.0 };

        std::vector<float>                  entPos, entPos0;
        std::string                         entPosWhy, frontWhy;
        float                               rimWeldMax{ -1.f };
        PpbPelvis::HoleRule::FrontIn        front;

        float                               oldRest[PpbPelvis::RestLook::kOld][3]{};
        bool                                oldOk[PpbPelvis::RestLook::kOld]{};
    };
    static std::unordered_map<std::string, HoleFile> s_holeFile;
    static int HoleRideKey() { return PpbPelvis::HoleRule::ModeOf(ObjectHold::g_tune.pelvHavokHoleRide); }
    static DiskIo DiskIoNow()
    {
        DiskIo io;
        auto   on  = [](float v) { return !std::isfinite(v) || v >= 0.5f; };
        io.holeKey = HoleRideKey();
        io.say107  = on(ObjectHold::g_tune.pelvHavokInner) || on(ObjectHold::g_tune.pelvHavokFrontAlongSkin);
        io.headLe  = ObjectHold::HeadLeFileOn();
        static_assert(sizeof io.uv == sizeof(float) * 2 * kNumUvLandmarks);
        for (int m = 0; m < kNumUvLandmarks; ++m)
            for (int k = 0; k < 2; ++k) io.uv[m][k] = ObjectHold::LmUV(m, k);
        return io;
    }

    static void HoleFileLoad(const DiskBody& f, HoleFile& h, const char* a_when, const std::vector<std::uint8_t>* a_d1, DiskIo& io)
    {
        h       = HoleFile{};
        h.tried = true;
        const auto t0 = std::chrono::steady_clock::now();
        auto fail = [&](std::string a_why) {
            h.why = std::move(a_why);
            io.Say(fmt::format("HPELV HOLE FILE '{}' ({}): NOT READ - {} -> every woman of this body file keeps B105's opening placement", f.nif1, a_when, h.why));
        };
        if (!f.ok) return fail("the disk read refused her body file");
        PpbPelvis::OrificeSkin::Seam seam;
        std::string                  why;
        if (!PpbBreast::OwnSkin::OrificeSeamOf(f.base.n, f.nBones, seam, why)) return fail(why);
        for (const std::uint32_t v : seam.rim)
            if (v >= static_cast<std::uint32_t>(f.base.n)) return fail("the map's rim names a point past her body");
        for (const std::uint32_t v : seam.anus)
            if (v >= static_cast<std::uint32_t>(f.base.n)) return fail("the map's anus names a point past her body");
        h.tag     = seam.tag;
        h.variant = seam.variant;
        h.rim     = seam.rim;
        h.anus    = seam.anus;
        h.vShape  = seam.vShape;
        std::vector<std::uint8_t> own;
        if (!a_d1 && !io.Read(f.nif1, own)) return fail("her body file is not found again (loose + BSA)");
        const std::vector<std::uint8_t>& d1 = a_d1 ? *a_d1 : own;
        BodyDiskCore::NifInfo info;
        if (!BodyDiskCore::ReadNifInfo(d1.data(), d1.size(), info, why)) return fail("parse: " + why);
        const BodyDiskCore::NifShape* sk = nullptr;
        const BodyDiskCore::NifShape* vt = nullptr;
        for (const auto& s : info.shapes) {
            if (!sk && BodyDiskCore::IEq(s.name, f.shape)) sk = &s;
            if (!vt && BodyDiskCore::IEq(s.name, seam.vShape)) vt = &s;
        }
        if (!sk) return fail("her body shape '" + f.shape + "' is not in it again");
        if (!BodyDiskCore::ReadSkinBoneXf(d1.data(), d1.size(), info, *sk, "NPC Pelvis [Pelv]", h.pel, why)) return fail("her skin's NPC Pelvis [Pelv] bind: " + why);
        for (int i = 0; i < PpbPelvis::RestLook::kOld; ++i) {
            float       x[13]{};
            std::string no;
            const bool  got = BodyDiskCore::ReadSkinBoneXf(d1.data(), d1.size(), info, *sk, PpbPelvis::RestLook::kOldName[i], x, no) ||
                             (vt && BodyDiskCore::ReadSkinBoneXf(d1.data(), d1.size(), info, *vt, PpbPelvis::RestLook::kOldName[i], x, no));
            h.oldOk[i] = got && PpbPelvis::RestLook::BoneRest(x, h.pel, h.oldRest[i]);
        }
        {
            std::vector<int> vids;
            for (const std::uint32_t v : h.rim) vids.push_back(static_cast<int>(v));
            for (const std::uint32_t v : h.anus) vids.push_back(static_cast<int>(v));
            h.holeMorphs = BodyDiskCore::MorphsTouching(f.triS.vtx, vids);
        }
        [&]() {
            std::vector<std::uint32_t> tris, ent;
            int                        tn = 0;
            if (!vt) { h.entWhy = "her body file has no shape '" + seam.vShape + "' (the vaginal inner mesh)"; return; }
            if (!BodyDiskCore::ReadShapeTriangles(d1.data(), d1.size(), info, *vt, tris, tn, why)) { h.entWhy = "its triangles: " + why; return; }
            if (tn != static_cast<int>(seam.vN)) { h.entWhy = fmt::format("its {} points are not the map's {}", tn, seam.vN); return; }
            if (!PpbPelvis::HoleRule::EntranceOf(tris, seam.vN, seam.vRim, seam.vSewn, ent, h.pieces, why)) { h.entWhy = why; return; }
            if (f.hasTri) {
                std::vector<std::uint8_t> dt;
                BodyDiskCore::TriShape    ts;
                if (!io.Read(f.tri, dt)) { h.entWhy = "her .tri is not found again"; return; }
                if (!BodyDiskCore::ReadTri(dt.data(), dt.size(), seam.vShape, ts, why)) { h.entWhy = "her .tri: " + why; return; }
                for (const auto& m : ts.vtx) {
                    BodyDiskCore::TriMorph k;
                    k.name = m.name;
                    k.mult = m.mult;
                    for (std::size_t r = 0; r < m.vid.size(); ++r)
                        if (std::binary_search(ent.begin(), ent.end(), static_cast<std::uint32_t>(m.vid[r]))) {
                            k.vid.push_back(m.vid[r]);
                            for (std::size_t c = 0; c < 3; ++c) k.dlt.push_back(m.dlt[3 * r + c]);
                        }
                    if (!k.vid.empty()) h.entMorph.push_back(std::move(k));
                }
            }
            {

                BodyDiskCore::NifSkin ns;
                std::string           w2;
                std::vector<float>    skinRim(3 * static_cast<std::size_t>(f.base.n), 0.f), p32, p16;
                for (int i = 0; i < f.base.n && static_cast<std::size_t>(i) < f.base.v.size(); ++i) {
                    skinRim[3 * static_cast<std::size_t>(i)]     = f.base.v[static_cast<std::size_t>(i)].x;
                    skinRim[3 * static_cast<std::size_t>(i) + 1] = f.base.v[static_cast<std::size_t>(i)].y;
                    skinRim[3 * static_cast<std::size_t>(i) + 2] = f.base.v[static_cast<std::size_t>(i)].z;
                }
                if (!BodyDiskCore::ReadNifSkin(d1.data(), d1.size(), info, *vt, ns, w2)) h.entPosWhy = "its vertices: " + w2;
                else if (ns.n != static_cast<int>(seam.vN)) h.entPosWhy = fmt::format("its {} vertices are not the map's {}", ns.n, seam.vN);
                else {
                    const bool  o32 = PpbPelvis::HoleRule::RawPositions(ns.raw, ns.n, ns.stride, false, p32), o16 = PpbPelvis::HoleRule::RawPositions(ns.raw, ns.n, ns.stride, true, p16);
                    const float g32 = o32 ? PpbPelvis::HoleRule::RimGap(p32, seam.vRim, skinRim, seam.rim) : 1e30f, g16 = o16 ? PpbPelvis::HoleRule::RimGap(p16, seam.vRim, skinRim, seam.rim) : 1e30f;
                    const bool  half = g16 < g32;
                    const std::vector<float>& pp = half ? p16 : p32;
                    h.rimWeldMax = half ? g16 : g32;
                    if (!(h.rimWeldMax < 1e29f)) h.entPosWhy = "its vertices read as no positions (neither precision)";
                    else {
                        for (const std::uint32_t v : ent)
                            for (int c = 0; c < 3; ++c) h.entPos.push_back(pp[3 * static_cast<std::size_t>(v) + c]);
                        if (f.have0) {
                            std::vector<std::uint8_t> d0;
                            BodyDiskCore::NifInfo     i0;
                            BodyDiskCore::NifSkin     n0;
                            std::vector<float>        q0;
                            const BodyDiskCore::NifShape* t0 = nullptr;
                            if (io.Read(f.nif0, d0) && BodyDiskCore::ReadNifInfo(d0.data(), d0.size(), i0, w2)) {
                                for (const auto& s : i0.shapes)
                                    if (!t0 && BodyDiskCore::IEq(s.name, seam.vShape)) t0 = &s;
                                if (t0 && BodyDiskCore::ReadNifSkin(d0.data(), d0.size(), i0, *t0, n0, w2) && n0.n == ns.n && PpbPelvis::HoleRule::RawPositions(n0.raw, n0.n, n0.stride, half, q0))
                                    for (const std::uint32_t v : ent)
                                        for (int c = 0; c < 3; ++c) h.entPos0.push_back(q0[3 * static_cast<std::size_t>(v) + c]);
                            }
                            if (h.entPos0.empty()) { h.entPos.clear(); h.entPosWhy = "her _0 file's inner mesh does not read as her _1's (her weight mix needs both)"; }
                        }
                    }
                }
            }
            h.ent = std::move(ent);
        }();

        if (!PpbBreast::OwnSkin::OrificeFrontOf(f.base.n, f.nBones, h.front.pts, h.front.w, why)) { h.frontWhy = why; h.front = {}; }
        h.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        h.ok = true;
        io.Say(fmt::format("HPELV HOLE FILE '{}' ({}): topology {} ({} points, {} skin bones) - her rim {} + anus {} skin points (the orifice map's welded seam) | her NPC Pelvis [Pelv] "
                     "bind t ({:.4f} {:.4f} {:.4f}) s {:.4f} | {} morphs of her skin move her hole (watched) | canal entrance: {} | {:.1f} ms",
                     f.nif1, a_when, h.tag, f.base.n, f.nBones, h.rim.size(), h.anus.size(), h.pel[9], h.pel[10], h.pel[11], h.pel[12], h.holeMorphs.size(),
                     h.ent.empty() ? "NOT READ (" + h.entWhy + ") - her vaginal entrance bars ride her rim's mean"
                                   : fmt::format("{} points of '{}' ({} pieces; {} of its morphs move them)", h.ent.size(), h.vShape, h.pieces, h.entMorph.size()),
                     h.ms));
        {
            if (io.say107)
                io.Say(fmt::format("HPELV HOLE FILE '{}' ({}): (B107) her canal entrance's positions: {} | her clitoris' skin points (PPB_VgC): {}", f.nif1, a_when,
                             !h.entPos.empty() ? fmt::format("{} points{} (her inner mesh's rim lies within {:.4f} u of her skin's rim: one frame)", h.entPos.size() / 3,
                                                             h.entPos0.empty() ? "" : " (_1 + _0: her weight mixes them)", h.rimWeldMax)
                                               : "NOT READ (" + (h.ent.empty() ? h.entWhy : h.entPosWhy) + ") - his inner ring rides only, no slit / room",
                             !h.front.pts.empty() ? fmt::format("{} (their weighted plane = her skin's normal at her clitoris)", h.front.pts.size())
                                                  : "NOT READ (" + h.frontWhy + ") - the front rule is off on this body file"));
        }
    }

    static std::uint64_t HoleValueSig(RE::Actor* actor, const DiskBody& f, const HoleFile& h, bool a_rec)
    {
        auto* sk = Interop::GetSkee();
        if (!sk || !actor || !Interop::SkeeHasMorphs(actor)) return 0;
        const bool    rec = a_rec && !ObjectHold::LmDiskReadAllKeys();
        std::uint64_t x   = 14695981039346656037ull;
        auto put = [&](const char* a_nm) {
            float s = sk->GetBodyMorphs(actor, a_nm);
            if (rec) s -= sk->GetMorph(actor, a_nm, "OClothe");
            std::uint32_t bits = 0;
            std::memcpy(&bits, &s, 4);
            for (int b = 0; b < 4; ++b) { x ^= (bits >> (8 * b)) & 0xFFu; x *= 1099511628211ull; }
        };
        for (const int k : h.holeMorphs) put(f.triS.vtx[static_cast<std::size_t>(k)].name.c_str());
        for (const auto& m : h.entMorph) put(m.name.c_str());
        return x;
    }

    static void HoleMeasure(RE::Actor* actor, std::uint32_t id, const DiskCtx& c, const std::vector<float>& pos, DiskState& ds)
    {
        ds.holeTried = true;
        ds.hole.reset();
        ds.holeWhy.clear();
        ds.holeSigAll = ds.holeSigRec = 0;
        if (!c.f) { ds.holeWhy = "no body file"; return; }
        const DiskBody& f = *c.f;
        HoleFile&       h = s_holeFile[c.key];
        if (!h.tried) {
            DiskIo io = DiskIoNow();
            HoleFileLoad(f, h, "her disk read", nullptr, io);
        }
        if (!h.ok) { ds.holeWhy = h.why; return; }
        std::vector<float> ts(h.entMorph.size(), 0.f);
        auto* sk = Interop::GetSkee();
        if (sk && Interop::SkeeHasMorphs(actor)) {
            const bool all = ObjectHold::LmDiskReadAllKeys();
            for (std::size_t k = 0; k < h.entMorph.size(); ++k) {
                const char* nm = h.entMorph[k].name.c_str();
                const float s  = sk->GetBodyMorphs(actor, nm);
                ts[k] = all ? s : s - sk->GetMorph(actor, nm, "OClothe");
            }
        }
        auto        hole = std::make_shared<PpbPelvis::HoleRule::Hole>();
        std::string why;
        std::snprintf(hole->tag, sizeof hole->tag, "%s", h.tag.c_str());
        hole->variant = h.variant;
        std::vector<float> entMix = h.entPos;
        if (c.mixed && h.entPos0.size() == h.entPos.size())
            for (std::size_t i = 0; i < entMix.size(); ++i) entMix[i] = h.entPos0[i] + (h.entPos[i] - h.entPos0[i]) * (c.weight / 100.f);
        if (!PpbPelvis::HoleRule::ComposeHole(c.base, pos, h.rim, h.anus, h.pel, &h.entMorph, &ts, h.ent.empty() ? nullptr : &h.ent, *hole, why,
                                              entMix.empty() ? nullptr : &entMix, h.front.pts.empty() ? nullptr : &h.front)) {
            ds.holeWhy = "her hole's compose: " + why;
            logger::info("DISKREAD {:08X} her HOLE NOT MEASURED - {}", id, ds.holeWhy);
            return;
        }
        hole->entWhy = h.ent.empty() ? h.entWhy : std::string();
        for (const int k : h.holeMorphs) {
            const float s = c.strRec[static_cast<std::size_t>(k)];
            if (s == 0.f) continue;
            ++hole->nVals;
            hole->vals += fmt::format("{}{} {:+.2f}", hole->vals.empty() ? "" : ", ", f.triS.vtx[static_cast<std::size_t>(k)].name, s);
        }
        ds.holeSigAll = HoleValueSig(actor, f, h, false);
        ds.holeSigRec = HoleValueSig(actor, f, h, true);
        double mv[3]{};
        const std::size_t nr = hole->rimF.size() / 3;
        for (std::size_t i = 0; i < nr; ++i)
            for (int k = 0; k < 3; ++k) mv[k] += static_cast<double>(hole->rimH[3 * i + k]) - hole->rimF[3 * i + k];
        logger::info("DISKREAD {:08X} her HOLE ({}): rim {} + anus {} points{} - her rim's centre moved ({:+.3f} {:+.3f} {:+.3f}) u from her file by her {} RaceMenu value(s) on it "
                     "(pelvHavokHoleRide {}: her opening capsules are placed on it at her next build)", id, h.tag, nr, hole->anF.size() / 3,
                     h.ent.empty() ? std::string(" (canal entrance not read)") : fmt::format(" + canal entrance {}", h.ent.size()), mv[0] / nr, mv[1] / nr, mv[2] / nr,
                     hole->nVals, HoleRideKey());
        ds.hole = std::move(hole);
    }

    static bool HoleWatch(RE::Actor* actor, std::uint32_t id, DiskState& ds, const DiskBody& f)
    {
        if (HoleRideKey() <= 0 || !ds.hole) return false;
        const auto it = s_holeFile.find(ds.fileKey);
        if (it == s_holeFile.end() || !it->second.ok) return false;
        const std::uint64_t sa = HoleValueSig(actor, f, it->second, false);
        if (sa == ds.holeSigAll) return false;
        ds.holeSigAll = sa;
        const std::uint64_t sr = HoleValueSig(actor, f, it->second, true);
        if (sr == ds.holeSigRec) return false;
        ds.holeSigRec = sr;
        ds.recheck    = true;
        logger::info("DISKREAD {:08X} her RaceMenu values on her HOLE changed ({} + {} morphs watched, pelvHavokHoleRide {}) -> re-read from disk (her opening capsules are "
                     "measured again)", id, it->second.holeMorphs.size(), it->second.entMorph.size(), HoleRideKey());
        return true;
    }

    static void HolePreload(const DiskBody& f, const std::vector<std::uint8_t>& a_d1, const char* a_when, DiskIo& io)
    {
        if (io.holeKey <= 0 || !f.ok) return;
        HoleFile& h = io.holeTo ? *io.holeTo : s_holeFile[BodyDiskCore::Lower(f.nif1)];
        if (!h.tried) HoleFileLoad(f, h, a_when, &a_d1, io);
    }

    static void DiskValueWatch(RE::Actor* actor, std::uint32_t id, DiskState& ds)
    {
        if (ds.recheck || ds.fileKey.empty()) return;
        const auto it = s_diskBody.find(ds.fileKey);
        if (it == s_diskBody.end() || !it->second.ok) return;
        const std::uint64_t sa = DiskValueSig(actor, it->second, false);
        if (HoleWatch(actor, id, ds, it->second)) return;
        if (sa == ds.sigAll) return;
        ds.sigAll = sa;
        const std::uint64_t sr = DiskValueSig(actor, it->second, true);
        if (sr == ds.sigRec) return;
        ds.sigRec  = sr;
        ds.recheck = true;
        logger::info("DISKREAD {:08X} her RaceMenu values changed ({} landmark morphs watched, keys {}) -> re-read from disk", id, it->second.lmMorphs.size(),
                     ObjectHold::LmDiskReadAllKeys() ? "all" : "strictly naked");
    }

    static void LmLocal(int m, bool male, const float v[3], float out[3])
    {
        const int bone = male ? kUvLandmarksMale[m].bone : kUvLandmarks[m].bone;
        float fz = male ? kSpine2FrameZM : kSpine2FrameZ;
        float fy = male ? kSpine2BindYM  : kSpine2BindY;
        float fx = 0.f;
        if      (bone == 1) { fz = kComFrameZ;    fy = kComBindY; }
        else if (bone == 2) { fz = male ? kSpine1FrameZM : kSpine1FrameZ;
                              fy = male ? kSpine1BindYM  : kSpine1BindY; }
        else if (bone == 3) { fz = male ? kSpine0FrameZM : kSpine0FrameZ;
                              fy = male ? kSpine0BindYM  : kSpine0BindY; }
        else if (bone == 4) { fz = kRThighFrameZ; fy = kRThighBindY; fx = kRThighBindX; }
        else if (bone == 5) { fz = kRUArmFrameZ;  fy = kRUArmBindY;  fx = kRUArmBindX;  }
        float d3[3] = { v[0] - fx, v[1] - fy, v[2] - fz };
        if (bone == 4 || bone == 5) {
            const auto& M = (bone == 4) ? kRThighRot : kRUArmRot;
            float r3[3];
            for (int c = 0; c < 3; ++c) r3[c] = M[0][c] * d3[0] + M[1][c] * d3[1] + M[2][c] * d3[2];
            d3[0] = r3[0]; d3[1] = r3[1]; d3[2] = r3[2];
        }
        out[0] = d3[0]; out[1] = d3[1]; out[2] = d3[2];
    }

    struct DiskReuse {
        DiskReuseRule::Key key;
        BoneBands          bb;
        std::vector<float> pos;
        int                used{ 0 }, usedUv{ 0 };
        double             workerMs{ -1.0 };
    };
    static std::unordered_map<std::uint32_t, DiskReuse> s_diskReuse;

    static void DiskComposeSet(const DiskBody& f, const DiskCtx& c, BodyDiskCore::VertexSet& vs, std::vector<float>& pos, int& used, int& usedUv)
    {
        vs   = f.base;
        used = BodyDiskCore::ComposePositions(c.base, f.triS.vtx, c.strRec, pos);
        for (int i = 0; i < vs.n; ++i) {
            auto& v = vs.v[static_cast<std::size_t>(i)];
            v.x = pos[3ull * i]; v.y = pos[3ull * i + 1]; v.z = pos[3ull * i + 2];
        }
        usedUv  = BodyDiskCore::ComposeUV(vs.uv, f.triS.uv, c.uvRec);
        vs.mesh = f.shape + " [disk]";
        vs.src  = 3;
    }

    static bool s_lmOnlyRead     = false;
    static bool s_lmOnlyFallback = false;

    static DiskReuseRule::Key DiskReuseKeyOf(RE::Actor* actor, bool male, const DiskCtx& c)
    {
        DiskReuseRule::Key k;
        k.file    = c.f;
        k.fileKey = c.key;
        k.weight  = c.weight;
        k.slider  = c.slider;
        k.mixed   = c.mixed;
        k.male    = male;
        k.skin    = actor ? actor->GetSkin() : nullptr;
        k.race    = actor ? actor->GetRace() : nullptr;
        k.npc     = actor ? actor->GetActorBase() : nullptr;
        k.strRec  = c.strRec;
        k.uvRec   = c.uvRec;
        k.knobs.reserve(2 * kNumUvLandmarks + 8);
        for (int m = 0; m < kNumUvLandmarks; ++m) {
            k.knobs.push_back(ObjectHold::LmUV(m, 0));
            k.knobs.push_back(ObjectHold::LmUV(m, 1));
        }
        k.knobs.push_back(static_cast<float>(ObjectHold::SheathFitLevel()));
        k.knobs.push_back(ObjectHold::WcHipRideOn() ? 1.f : 0.f);
        k.knobs.push_back(ObjectHold::RwHugRowsOn() ? 1.f : 0.f);
        for (int a = 0; a < 3; ++a) k.knobs.push_back(ObjectHold::TipProbe(a));
        for (int a = 0; a < 2; ++a) k.knobs.push_back(ObjectHold::NipUV(a));
        return k;
    }

    static bool DiskReadBody(RE::Actor* actor, std::uint32_t id, bool male, int need, int defined, DiskCtx& c, BoneBands& bb)
    {
        auto& ds = s_diskState[id];
        auto  no = [&](const std::string& a_why) {
            ds.no = true;
            logger::info("DISKREAD {:08X} NO ({}) -> today's live read for her this session", id, a_why);
            return false;
        };
        if (!DiskPrepare(actor, male, "first sight", c)) return no(c.why);
        const DiskBody& f  = *c.f;
        const auto      t0 = std::chrono::steady_clock::now();

        const bool         reuseOn  = ObjectHold::LmDiskReuseOn() && actor && !PpbApi::IsExcludedActor(actor);
        DiskReuseRule::Key rkey;
        const char*        reuseWhy = nullptr;
        DiskReuse*         hit      = nullptr;
        double             workerMs = -1.0;
        if (reuseOn) {
            rkey = DiskReuseKeyOf(actor, male, c);
            const auto itR = s_diskReuse.find(id);
            reuseWhy = itR == s_diskReuse.end() ? "her first read" : DiskReuseRule::Differs(itR->second.key, rkey);
            if (itR != s_diskReuse.end() && !*reuseWhy) hit = &itR->second;
        }
        std::vector<float> pos;
        int                used = 0, usedUv = 0;
        if (hit) {
            bb     = hit->bb;
            pos    = hit->pos;
            used   = hit->used;
            usedUv = hit->usedUv;
            std::swap(workerMs, hit->workerMs);
        } else {
            BodyDiskCore::VertexSet vs;
            DiskComposeSet(f, c, vs, pos, used, usedUv);
            MeasureVertexSet(actor, id, vs, bb, t0);
        }
        bb.geo     = nullptr;
        bb.meshSrc = 3;
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        int nAcc = 0;
        for (int m = 0; m < kNumUvLandmarks; ++m) if (bb.lmOk[m]) ++nAcc;
        if (nAcc < need)
            return no(fmt::format("not FULL: {}/{} landmarks on '{}' - the body may not share the CBBE UV layout", nAcc, defined, f.shape));
        int cells = 0;
        if (bb.ringProf)
            for (int s2 = 0; s2 < 2; ++s2)
                for (int k = 0; k < BodyDiskCore::kRingNY * BodyDiskCore::kRingNZ; ++k) if (bb.ringProf->h[s2][k]) ++cells;
        if (reuseOn && !hit) {
            DiskReuse& r = s_diskReuse[id];
            r.key    = std::move(rkey);
            r.bb     = bb;
            r.pos    = pos;
            r.used   = used;
            r.usedUv = usedUv;
            r.workerMs = -1.0;
        }
        ds.fileKey = c.key;
        ds.sigAll  = DiskValueSig(actor, f, false);
        ds.sigRec  = DiskValueSig(actor, f, true);
        ds.clothedKey = ds.sigAll != ds.sigRec;
        logger::info("DISKREAD {:08X} '{}' '{}' {} v (weight {:.1f}, ARMA weight slider flags 0x{:02X}: {}) + {} | {} of her RaceMenu values ({} morphs, {} UV) "
                     "keys {} -> {}/{} landmarks -> FULL (disk) | ring profile {} | {:.0f} us{}",
                     id, f.nif1, f.shape, f.base.n, c.weight, c.slider,
                     c.mixed ? std::string("_0/_1 MIXED") : !f.have0 ? std::string("_1 only (no usable _0)") : std::string("_1 only (slider off)"),
                     !f.hasTri ? std::string("no BODYTRI -> UNMORPHED") : !f.inTri ? fmt::format("shape not in '{}' -> UNMORPHED", f.tri)
                                                                                     : fmt::format("'{}' {} morphs", f.tri, f.triS.vtx.size()),
                     c.nVals, used, usedUv, ObjectHold::LmDiskReadAllKeys() ? "ALL" : "strictly naked (every key but OClothe)", nAcc, defined,
                     bb.ringProf ? fmt::format("{} cells ({} skin verts)", cells, bb.ringProf->n) : std::string("none (a man)"), us,
                     workerMs >= 0.0 ? fmt::format(" | composed and measured by the file worker in {:.1f} ms, from the same inputs bit for bit (diskMeasureWorker 1)", workerMs)
                     : hit ? std::string(" | REUSED: her body file, her RaceMenu values and the measure knobs are bit for bit those of her last read - her last "
                                       "disk record is used, nothing composed or measured again (lmDiskReuse 1)")
                         : (reuseWhy ? fmt::format(" | read in full: {} (lmDiskReuse 1)", *reuseWhy ? reuseWhy : "?") : std::string()));
        if (HoleRideKey() > 0 && !male) HoleMeasure(actor, id, c, pos, ds);
        return true;
    }

    static void DiskPreReadAll(const char* a_when);
    static void DiskJobsTake();
    static bool DiskBodyOut(const std::string& a_key);
    void DiskPreRead(const char* a_when)
    {
        if (ObjectHold::LmDiskReadMode() < 1) return;
        DiskJobsTake();
        if (ObjectHold::LmDiskPreReadAllOn()) DiskPreReadAll(a_when);
        static bool s_done = false;
        if (s_done) return;
        s_done = true;
        auto* race = RE::TESForm::LookupByID<RE::TESRace>(0x00013746);
        auto* arma = (race && race->skin) ? race->skin->GetArmorAddonByMask(race, RE::BGSBipedObjectForm::BipedObjectSlot::kBody) : nullptr;
        if (!arma) {
            logger::info("DISKREAD PRE-READ ({}): NordRace's skin body not found - every body file is read at its first sight", a_when);
            return;
        }
        for (int sx = 0; sx < 2; ++sx) {
            if (sx == 1 && !ObjectHold::LmDiskReadMenOn()) continue;
            const char* mdl = arma->bipedModels[sx == 0 ? RE::SEXES::kFemale : RE::SEXES::kMale].GetModel();
            if (!mdl || !*mdl) continue;
            std::string m = mdl;
            for (char& ch : m) if (ch == '/') ch = '\\';
            std::string p1 = "meshes\\" + m, p0;
            if (EndsWithI(p1, "_1.nif")) { p0 = p1; p0[p0.size() - 5] = '0'; }
            else if (EndsWithI(p1, "_0.nif")) { p0 = p1; p1[p1.size() - 5] = '1'; }
            auto& f = s_diskBody[BodyDiskCore::Lower(p1)];
            if (f.tried || DiskBodyOut(BodyDiskCore::Lower(p1))) continue;
            f.nif1 = p1;
            f.nif0 = p0;
            LoadDiskBody(f, a_when);
        }
    }

    static void DiskPreReadAll(const char* a_when)
    {
        const auto t0  = std::chrono::steady_clock::now();
        const bool men = ObjectHold::LmDiskReadMenOn();
        std::unordered_set<std::string> seen;
        int races = 0, actors = 0, files = 0, readNow = 0, readOk = 0;
        auto ppbSkel = [](RE::TESRace* a_race, RE::SEXES::SEX a_sex) -> bool {
            if (!a_race) return false;
            const char* m = a_race->skeletonModels[a_sex].GetModel();
            return m && *m && BodyDiskCore::Lower(std::string(m)).find("\\ppb\\") != std::string::npos;
        };
        auto take = [&](RE::TESObjectARMO* a_skin, RE::TESRace* a_race, RE::SEXES::SEX a_sex) {
            if (!a_skin || !a_race) return;
            RE::TESObjectARMA* arma = a_skin->GetArmorAddonByMask(a_race, RE::BGSBipedObjectForm::BipedObjectSlot::kBody);
            if (!arma) return;
            const char* mdl = arma->bipedModels[a_sex].GetModel();
            if (!mdl || !*mdl) return;
            std::string m = mdl;
            for (char& ch : m) if (ch == '/') ch = '\\';
            std::string p1 = "meshes\\" + m, p0;
            if (EndsWithI(p1, "_1.nif")) { p0 = p1; p0[p0.size() - 5] = '0'; }
            else if (EndsWithI(p1, "_0.nif")) { p0 = p1; p1[p1.size() - 5] = '1'; }
            const std::string key = BodyDiskCore::Lower(p1);
            if (!seen.insert(key).second) return;
            ++files;
            auto& f = s_diskBody[key];
            if (f.tried || DiskBodyOut(key)) return;
            f.nif1 = p1;
            f.nif0 = p0;
            LoadDiskBody(f, a_when);
            ++readNow;
            if (f.ok) ++readOk;
        };
        if (auto* dh = RE::TESDataHandler::GetSingleton()) {
            for (auto* race : dh->GetFormArray<RE::TESRace>()) {
                if (!race || race->IsChildRace() || YoungRace::Is(race)) continue;
                for (int sx = 0; sx < 2; ++sx) {
                    const auto sex = sx == 0 ? RE::SEXES::kFemale : RE::SEXES::kMale;
                    if (sx == 1 && !men) continue;
                    if (!ppbSkel(race, sex)) continue;
                    ++races;
                    take(race->skin, race, sex);
                }
            }
        }
        if (auto* pl = RE::ProcessLists::GetSingleton()) {
            auto each = [&](RE::BSTArray<RE::ActorHandle>& a_list) {
                for (auto& h : a_list) {
                    auto p = h.get();
                    RE::Actor* actor = p.get();
                    if (!actor || actor->IsPlayerRef()) continue;
                    auto* base = actor->GetActorBase();
                    auto* race = actor->GetRace();
                    if (!base || !race || race->IsChildRace() || YoungRace::Is(race) || PpbApi::IsExcludedActor(actor)) continue;
                    const auto sex = base->IsFemale() ? RE::SEXES::kFemale : RE::SEXES::kMale;
                    if (sex == RE::SEXES::kMale && !men) continue;
                    if (!ppbSkel(race, sex)) continue;
                    ++actors;
                    take(actor->GetSkin(), race, sex);
                }
            };
            each(pl->highActorHandles);
            each(pl->middleHighActorHandles);
            each(pl->middleLowActorHandles);
            each(pl->lowActorHandles);
        }
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        logger::info("DISKREAD PRE-READ ALL ({}): {} body file(s) used by {} PPB race / sex pair(s) + {} loaded actor(s) -> {} read now ({} ok), the rest "
                     "read before | {:.1f} ms (lmDiskPreReadAll 1)", a_when, files, races, actors, readNow, readOk, ms);
    }

    static constexpr int kLmFloorLight = 4;
    static int bestNOf(const BoneBands& b)
    {
        if (!b.geo) return -1;
        int n = 0;
        for (int i = 0; i < kNumUvLandmarks; ++i) if (b.lmOk[i]) ++n;
        return n;
    }
    static bool LiveWalkDown(RE::Actor* actor, std::uint32_t id, const RegionData& d, int defined, int need, BoneBands& bb)
    {
        bool bbOk = SampleBoneBands(actor, id, bb, false);

        const RE::BSGeometry* excl[6] = {};
        int nExcl = 0;
        {
            const auto accepted = [](const BoneBands& b) {
                int n = 0; for (int i = 0; i < kNumUvLandmarks; ++i) if (b.lmOk[i]) ++n; return n;
            };
            constexpr int kBodyFloor = 4;

            BoneBands best = bb; bool bestOk = bbOk; int bestN = bb.geo ? accepted(bb) : -1;
            const RE::BSGeometry* cur = bb.geo;
            int tries = 0, notBetterRun = 0;
            while (cur && bestN < need && nExcl < 6 && tries < 6) {
                ++tries;
                excl[nExcl++] = cur;
                BoneBands bbR;
                const bool okR = SampleBoneBands(actor, id, bbR, false, excl, nExcl);
                const int  nR  = bbR.geo ? accepted(bbR) : -1;
                const bool better = nR > bestN;
                logger::info("BodyScale {:08X} '{}' resolved {}/{} landmarks -> next candidate '{}' "
                             "resolved {}/{}{}", id, cur->name.c_str(), bestN < 0 ? 0 : bestN, defined,
                             bbR.geo ? bbR.geo->name.c_str() : "(none)", nR < 0 ? 0 : nR, defined,
                             better ? (nR >= need ? " -> ACCEPTED" : " -> better, kept looking")
                                    : " -> not better, discarded");
                if (!bbR.geo) break;                        // nothing left to try
                if (better) { best = bbR; bestOk = okR; bestN = nR; notBetterRun = 0; }
                else if (++notBetterRun >= 2 && bestN >= kBodyFloor) break;
                cur = bbR.geo;
            }
            bb   = best;
            bbOk = bestOk || (bestN >= kBodyFloor);         // landmarks are the criterion
        }

        if (s_lmOnlyRead && bestNOf(bb) < kLmFloorLight) { s_lmOnlyFallback = true; return bbOk; }
        // ── DECOY DETECTION (2026-07-23, the Faralda 17:57 case): her outfit carried an
        // embedded reference body FROZEN AT BASE SHAPE, and biggest-mesh-wins picked it over
        // her real morphed skin. It passes every gate — genuine body, perfect UVs, clean
        // anatomy — the ONLY tell is that it measures EXACTLY the neutral while SKEE says
        // real morphs exist. In that case re-run the finder EXCLUDING it: if a second body
        // candidate reads differently, that one is her actual skin.
        if (bbOk && bb.geo) {
            float mx = 0.f;
            for (int rg = 0; rg < BodyScale::kMorphRegionCount; ++rg)
                if (std::fabs(d.net[rg]) > mx) mx = std::fabs(d.net[rg]);
            bool baseFrozen = mx > 0.15f;
            if (baseFrozen) {
                static constexpr int kChk[3] = { kLmNipple, kLmChest, kLmButt };
                for (int c3 = 0; c3 < 3 && baseFrozen; ++c3) {
                    if (!bb.lmOk[kChk[c3]]) { baseFrozen = false; break; }
                    float nt[3]; ObjectHold::LmDecoyPos(kChk[c3], nt);
                    for (int ax = 0; ax < 3; ++ax)
                        if (std::fabs(bb.lmPos[kChk[c3]][ax] - nt[ax]) > 0.05f) baseFrozen = false;
                }
            }
            if (baseFrozen && s_lmOnlyRead) { s_lmOnlyFallback = true; return bbOk; }
            if (baseFrozen) {
                BoneBands bb2;
                // AUDIT FIX (2026-09-04): carry the walk-down's exclusion list too, or the decoy
                // re-sample re-finds the accessory the walk-down just rejected.
                const RE::BSGeometry* ex2[7] = {};
                int nEx2 = 0;
                for (int q = 0; q < nExcl; ++q) ex2[nEx2++] = excl[q];
                ex2[nEx2++] = bb.geo;
                if (SampleBoneBands(actor, id, bb2, false, ex2, nEx2) && bb2.lmOk[kLmNipple]) {
                    float nt[3]; ObjectHold::LmDecoyPos(kLmNipple, nt);
                    const bool moved = std::fabs(bb2.lmPos[kLmNipple][0] - nt[0]) > 0.05f ||
                                       std::fabs(bb2.lmPos[kLmNipple][1] - nt[1]) > 0.05f ||
                                       std::fabs(bb2.lmPos[kLmNipple][2] - nt[2]) > 0.05f;
                    if (moved) {
                        logger::info("DECOY {:08X} '{}' measured EXACTLY base while morphs exist "
                                     "(maxNet={:.2f}) — re-sampled '{}' instead", id,
                                     bb.geo->name.c_str(), mx,
                                     bb2.geo ? bb2.geo->name.c_str() : "?");
                        bb = bb2;
                    } else {
                        logger::info("DECOY-SUSPECT {:08X} '{}' base-exact with morphs (maxNet={:.2f}) "
                                     "but no better candidate — keeping it", id, bb.geo->name.c_str(), mx);
                    }
                }
            }
        }
        return bbOk;
    }

    enum class DiskCheck { Skipped, Agrees, Miss, Off, Stale };
    static constexpr float kDiskCheckTolU = 0.05f;

    static void HoleCheck(RE::Actor* actor, std::uint32_t id, const DiskCtx& c, const BoneBands& live, const char* a_when)
    {
        if (HoleRideKey() <= 0 || !c.f || !actor) return;
        auto& ds = s_diskState[id];
        if (!ds.hole) return;
        const auto it = s_holeFile.find(c.key);
        if (it == s_holeFile.end() || !it->second.ok) return;
        const HoleFile& h = it->second;
        BodyMesh        bm;
        if (!live.geo || !ResolveMeshSource(live.geo, bm) || !bm.data || bm.n != c.f->base.n) {
            logger::info("HPELV HOLE CHECK {:08X} ({}) SKIPPED: her live skin's points do not read ({} of {} v)", id, a_when, bm.n, c.f->base.n);
            return;
        }
        std::vector<std::uint32_t> vids(h.rim);
        vids.insert(vids.end(), h.anus.begin(), h.anus.end());
        std::vector<float> at;
        PpbPelvis::HoleRule::ComposeSome(c.base, c.f->triS.vtx, c.strAll, vids, at);
        float       worst = 0.f;
        std::size_t jw    = 0;
        for (std::size_t j = 0; j < vids.size(); ++j) {
            float p[3];
            MeshPos(bm, static_cast<int>(vids[j]), p);
            for (int ax = 0; ax < 3; ++ax) {
                const float e = std::fabs(p[ax] - at[3 * j + static_cast<std::size_t>(ax)]);
                if (!(e <= worst)) { worst = e; jw = j; }
            }
        }
        auto nh      = std::make_shared<PpbPelvis::HoleRule::Hole>(*ds.hole);
        nh->check    = worst <= kDiskCheckTolU ? 1 : 2;
        nh->checkMax = worst;
        ds.hole      = nh;
        logger::info("HPELV HOLE CHECK {:08X} ({}) her live skin '{}' at her {} rim + {} anus points vs her disk compose (all keys): max {:.4f} u (tolerance {:.2f} u) -> {}", id,
                     a_when, live.geo->name.c_str() ? live.geo->name.c_str() : "?", h.rim.size(), h.anus.size(), worst, kDiskCheckTolU,
                     nh->check == 1 ? "AGREES" : "MISS - her opening capsules take B105's placement (her rig is built again)");

        if (nh->check == 2 && jw < vids.size()) {
            auto maxErr = [&](const std::vector<float>& a_base, const std::vector<float>& a_str) {
                std::vector<float> o;
                PpbPelvis::HoleRule::ComposeSome(a_base, c.f->triS.vtx, a_str, vids, o);
                float m = 0.f;
                for (std::size_t j = 0; j < vids.size() && 3 * j + 2 < o.size(); ++j) {
                    float p[3];
                    MeshPos(bm, static_cast<int>(vids[j]), p);
                    for (int ax = 0; ax < 3; ++ax) {
                        const float e = std::fabs(p[ax] - o[3 * j + static_cast<std::size_t>(ax)]);
                        if (!(e <= m)) m = e;
                    }
                }
                return m;
            };
            const std::size_t  nv = static_cast<std::size_t>(c.f->base.n);
            std::vector<float> b1(3 * nv);
            for (std::size_t i = 0; i < nv; ++i) {
                b1[3 * i]     = c.f->base.v[i].x;
                b1[3 * i + 1] = c.f->base.v[i].y;
                b1[3 * i + 2] = c.f->base.v[i].z;
            }
            const float e1   = maxErr(b1, c.strAll);
            const float e0   = (c.f->have0 && c.f->pos0.size() == 3 * nv) ? maxErr(c.f->pos0, c.strAll) : -1.f;
            const float eRec = maxErr(c.base, c.strRec);
            float       pw[3];
            MeshPos(bm, static_cast<int>(vids[jw]), pw);
            logger::info("HPELV HOLE CHECK {:08X} ({}) (B107) the MISS: worst at her {} point {} (vertex {}): her live skin - the compose = ({:+.3f} {:+.3f} {:+.3f}) u | the same "
                         "compose on her file's _1 alone: max {:.4f} u, on its _0 alone: {} | with her record's keys only (no OClothe): max {:.4f} u | her weight {:.1f} ({}) | a "
                         "value near 0 above names the missing piece", id, a_when, jw < h.rim.size() ? "rim" : "anus", jw < h.rim.size() ? jw : jw - h.rim.size(), vids[jw],
                         pw[0] - at[3 * jw], pw[1] - at[3 * jw + 1], pw[2] - at[3 * jw + 2], e1, e0 >= 0.f ? fmt::format("max {:.4f} u", e0) : std::string("no _0 read"), eRec,
                         c.weight, c.mixed ? "her _0 / _1 MIXED by it" : "not mixed");
        }
    }

    struct RmPiece { std::uint32_t id{ 0 }, slots{ 0 }; std::string name; };
    struct RmHer {
        bool                 checked{ false };
        const void*          root{ nullptr };
        const void*          geo{ nullptr };
        const void*          tri{ nullptr };
        std::uint64_t        sig{ 0 };
        float                pos[11][3]{};
        bool                 ok[11]{};
        std::vector<RmPiece> worn;
        std::uint64_t        lookSig{ 0 }, lookWorn{ 0 };
        bool                 looked{ false };
        double               changedAt{ -1.0 };
        RmTag::Was           last{ RmTag::Was::kNewMesh };
    };
    static std::unordered_map<std::uint32_t, RmHer> s_rmHer;
    static RmTag::Say                               s_rmSay   = RmTag::Say::kNone;
    static bool                                     s_rmOther = false;
    static double RmNowS() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    static bool   RmAdult(RE::Actor* actor) { return actor && !actor->IsPlayerRef() && !PpbApi::IsExcludedActor(actor) && !IsMaleShape(actor); }
    static std::vector<RmPiece> RmWorn(RE::Actor* actor)
    {
        std::vector<RmPiece> v;
        if (auto* b = actor->GetBiped(false).get())
            for (int i = 0; i < 32; ++i) {
                auto* armo = b->objects[i].item ? b->objects[i].item->As<RE::TESObjectARMO>() : nullptr;
                if (!armo) continue;
                const std::uint32_t fid = armo->GetFormID();
                auto it = std::find_if(v.begin(), v.end(), [fid](const RmPiece& p) { return p.id == fid; });
                if (it == v.end()) it = v.insert(v.end(), RmPiece{ fid, 0u, armo->GetName() ? armo->GetName() : "" });
                it->slots |= 1u << i;
            }
        return v;
    }
    static std::string RmDiff(const std::vector<RmPiece>& a_x, const std::vector<RmPiece>& a_y)
    {
        std::string s;
        for (const auto& p : a_x) {
            if (std::any_of(a_y.begin(), a_y.end(), [&p](const RmPiece& q) { return q.id == p.id; })) continue;
            std::string sl;
            for (int i = 0; i < 32; ++i)
                if ((p.slots >> i) & 1u) sl += fmt::format("{}{}", sl.empty() ? "" : "+", 30 + i);
            s += fmt::format("{}'{}' {:08X} slot {}", s.empty() ? "" : ", ", p.name, p.id, sl);
        }
        return s.empty() ? std::string("-") : s;
    }

    static void RmLook(RE::Actor* actor, std::uint32_t id, std::uint64_t a_sig)
    {
        if (!RmAdult(actor)) return;
        std::uint64_t w = 14695981039346656037ull;
        if (auto* b = actor->GetBiped(false).get())
            for (int i = 0; i < 32; ++i) w = (w ^ (b->objects[i].item ? b->objects[i].item->GetFormID() : 0u)) * 1099511628211ull;
        RmHer& h = s_rmHer[id];
        if (h.looked && (h.lookSig != a_sig || h.lookWorn != w)) h.changedAt = RmNowS();
        h.looked   = true;
        h.lookSig  = a_sig;
        h.lookWorn = w;
    }

    static void RmPredict(RE::Actor* actor, std::uint32_t id, const RE::BSTriShape* a_geo)
    {
        if (!RmAdult(actor) || (s_rmSay != RmTag::Say::kNone && s_rmOther)) return;
        RmTag::Tags tg;
        RmTag::Read(a_geo, tg);
        const RmTag::Say say = RmTag::Predict(tg);
        if (say == RmTag::Say::kNone || say == s_rmSay) return;
        const bool          first = s_rmSay == RmTag::Say::kNone;
        const std::uint64_t kB = tg.key[tg.tri], kS = tg.key[tg.shape], gap = kB > kS ? kB - kS : kS - kB;
        if (first) s_rmSay = say;
        else s_rmOther = true;
        logger::info("RMTAG PREDICTION {} {:08X} '{}' body mesh '{}': name BODYTRI 0x{:X}, SHAPEDATA 0x{:X} ({:.2f} GB apart) | by the 32-bit difference (RaceMenu's sort) {} is first, by the "
                     "full address (its search) {} is first -> the two orders {} | in her mesh's list BODYTRI is no. {} and SHAPEDATA no. {} of {} ({} other tag(s)) | its search finds BODYTRI: "
                     "{}, SHAPEDATA: {} -> a new shape on a body already on her: {}{}",
                     first ? "(once per launch)" : "(ANOTHER BODY, NOT THE SAME AS THE FIRST)", id, actor->GetName() ? actor->GetName() : "", a_geo->name.c_str() ? a_geo->name.c_str() : "?",
                     kB, kS, static_cast<double>(gap) / 1073741824.0, RmTag::Before32(kB, kS) ? "BODYTRI" : "SHAPEDATA", RmTag::Before64(kB, kS) ? "BODYTRI" : "SHAPEDATA",
                     RmTag::OrdersAgree(kB, kS) ? "AGREE" : "DISAGREE", tg.tri + 1, tg.shape + 1, tg.n, tg.n - 1 - tg.nShape, RmTag::Finds(tg.key, tg.n, kB) ? "yes" : "NO",
                     RmTag::Finds(tg.key, tg.n, kS) ? "yes" : "NO", RmTag::SayText(say), first ? "" : " (this launch's first prediction stands)");
    }

    static void RmOutcome(RE::Actor* actor, std::uint32_t id, const BoneBands& live, std::uint64_t a_sig, float a_worst, const char* a_at, float a_tol)
    {
        if (!RmAdult(actor) || !live.geo) return;
        RmTag::Tags tg;
        RmTag::Read(live.geo, tg);
        RmHer&               h    = s_rmHer[id];
        const void* const    root = actor->Get3D(false);
        std::vector<RmPiece> worn = RmWorn(actor);
        if (h.checked) {
            const std::string off = RmDiff(h.worn, worn), on = RmDiff(worn, h.worn);
            const bool        vals = a_sig != h.sig;
            const bool        same = root == h.root && live.geo == h.geo && tg.triObj == h.tri;
            float             moved = 0.f;
            int               nCmp  = 0;
            for (int m = 0; m < 11; ++m) {
                if (!live.lmOk[m] || !h.ok[m]) continue;
                ++nCmp;
                for (int ax = 0; ax < 3; ++ax) moved = (std::max)(moved, std::fabs(live.lmPos[m][ax] - h.pos[m][ax]));
            }

            const bool late = RmTag::Late(h.last, same, vals, moved > a_tol);
            if (vals || late || off != "-" || on != "-") {
                const RmTag::Was was = RmTag::Outcome(same, vals || late, moved > a_tol, a_worst <= a_tol);
                h.last = was;
                logger::info("RMTAG OUTCOME {:08X} '{}' '{}'{}: predicted {} -> {} | the prediction: {} | her live points moved {} since her last CHECK, now {:.4f} u at most from her values' shape "
                             "(at {}, tolerance {:.2f} u) | off: {} | on: {} | her RaceMenu values changed: {} | the last change was seen {} | {} tag(s) on her mesh, {} of them SHAPEDATA",
                             id, actor->GetName() ? actor->GetName() : "", live.geo->name.c_str() ? live.geo->name.c_str() : "?",
                             late ? " LATE (it takes back her NOT RE-MORPHED line before this one: that CHECK read too early)" : "", RmTag::SayText(s_rmSay), RmTag::WasText(was),
                             RmTag::Verdict(s_rmSay, was), same && nCmp ? fmt::format("{:.4f} u", moved) : std::string("(another mesh)"), a_worst, a_at, a_tol, off, on, vals ? "yes" : "no",
                             h.changedAt >= 0.0 ? fmt::format("{:.1f} s ago (a look once per second)", RmNowS() - h.changedAt) : std::string("only now"), tg.n, tg.nShape);
            }
        }
        h.checked = true;
        h.root    = root;
        h.geo     = live.geo;
        h.tri     = tg.triObj;
        h.sig     = a_sig;
        for (int m = 0; m < 11; ++m) {
            h.ok[m] = live.lmOk[m];
            for (int ax = 0; ax < 3; ++ax) h.pos[m][ax] = live.lmPos[m][ax];
        }
        h.worn      = std::move(worn);
        h.lookSig   = a_sig;
        h.changedAt = -1.0;
    }
    static DiskCheck DiskSelfCheck(RE::Actor* actor, std::uint32_t id, const DiskCtx& c, const BoneBands& live, bool liveOk, int defined, int need,
                                   const char* a_when)
    {
        auto& ds = s_diskState[id];
        ds.checkDue = false;
        if (!c.f) return DiskCheck::Skipped;
        const std::string& shp = c.f->shape;
        if (!liveOk || !live.geo) {
            logger::info("DISKREAD CHECK {:08X} ({}) SKIPPED: no live body mesh to compare", id, a_when);
            return DiskCheck::Skipped;
        }
        const char* lnm = live.geo->name.c_str();
        if (!lnm || !BodyDiskCore::IEq(lnm, shp) || live.nVerts != c.f->base.n) {
            logger::info("DISKREAD CHECK {:08X} ({}) SKIPPED: the live mesh '{}' {} v is not her body file's shape '{}' {} v (an outfit's body copy)", id,
                         a_when, lnm ? lnm : "?", live.nVerts, shp, c.f->base.n);
            return DiskCheck::Skipped;
        }
        RmPredict(actor, id, live.geo);
        int nL = 0;
        for (int m = 0; m < kNumUvLandmarks; ++m) if (live.lmOk[m]) ++nL;
        if (nL < need) {
            logger::info("DISKREAD CHECK {:08X} ({}) SKIPPED: the live read is partial ({}/{} landmarks - dressed): nothing to compare", id, a_when, nL, defined);
            return DiskCheck::Skipped;
        }
        HoleCheck(actor, id, c, live, a_when);
        int vids[kNumUvLandmarks], idx[kNumUvLandmarks], k = 0;
        for (int m = 0; m < kNumUvLandmarks; ++m)
            if (live.lmOk[m] && live.lmVert[m] >= 0) { vids[k] = live.lmVert[m]; idx[k] = m; ++k; }
        float at[3 * kNumUvLandmarks];
        BodyDiskCore::ComposeAt(c.base, c.f->triS.vtx, c.strAll, vids, k, at);
        const bool male  = IsMaleShape(actor);
        float      worst = 0.f;
        int        wm    = -1;
        for (int j = 0; j < k; ++j) {
            float loc[3];
            LmLocal(idx[j], male, &at[3 * j], loc);
            for (int ax = 0; ax < 3; ++ax) {
                const float e = std::fabs(loc[ax] - live.lmPos[idx[j]][ax]);
                if (e > worst) { worst = e; wm = idx[j]; }
            }
        }
        const char* wnm = wm >= 0 ? (male ? kUvLandmarksMale[wm].name : kUvLandmarks[wm].name) : "-";
        constexpr float kTol = kDiskCheckTolU;
        RmOutcome(actor, id, live, ds.sigAll, worst, wnm, kTol);

        const bool naked = PpbBreast::Softbody::ChestClassOf(actor) == 0;
        const int  knob  = ObjectHold::SbStaleSkinDisk();
        if (worst <= kTol) {
            ds.misses = 0;
            ds.staleRun = 0;
            ++ds.agrees;
            logger::info("DISKREAD CHECK {:08X} ({}) live '{}' {} v (all keys, at the live read's own {} landmark vertices) max {:.4f} u at {} (tolerance "
                         "{:.2f} u) -> AGREES{}", id, a_when, lnm, live.nVerts, k, worst, wnm, kTol,
                         naked && ds.clothedKey ? " | her chest is naked but OBody's clothed key OClothe is REGISTERED on her (her live mesh carries it by OBody's "
                                                  "own rule - not stale; her record is strictly naked)" : "");
            if (ds.stale) {
                ds.stale = false;
                std::vector<float>().swap(ds.stalePos);
                logger::info("HSB SKIN STALE {:08X} cleared: her live mesh agrees again -> back to the live fit (sbStaleSkinDisk {}: {})", id, knob,
                             knob ? "her Havok breast is rebuilt on her live skin if it was fitted from her disk record" : "her breast was on her live skin all along");
                PpbBreast::Softbody::NoteSkinStale(id, false);
            }
            return DiskCheck::Agrees;
        }
        if (naked) {
            ds.stale      = true;
            ds.staleMiss  = worst;
            ds.staleLm    = wnm;
            ds.staleShape = shp;
            ds.staleN     = c.f->base.n;
            BodyDiskCore::ComposePositions(c.base, c.f->triS.vtx, c.strRec, ds.stalePos);
            ++ds.staleRun;
        } else
            ds.staleRun = 0;
        if (naked && knob) {
            logger::info("DISKREAD CHECK {:08X} ({}) live '{}' {} v (all keys, {} landmark vertices) max {:.4f} u at {} (tolerance {:.2f} u) -> MISS = STALE SKIN "
                         "(her chest is naked: RaceMenu did not re-morph her - her live mesh still has an older shape, not a wrong disk read - sbStaleSkinDisk 1: NOT counted toward "
                         "the OFF, {} miss(es) in a row stand; her disk record stands and her Havok breast is fitted from it; her CHECK agreed {} time(s) this "
                         "session)", id, a_when, lnm, live.nVerts, k, worst, wnm, kTol, ds.misses, ds.agrees);
            PpbBreast::Softbody::NoteSkinStale(id, true);
            return DiskCheck::Stale;
        }
        const char* stTxt = naked ? " | the STALE-SKIN pattern (her chest is naked; sbStaleSkinDisk 0 = B59: counted)" : "";
        ++ds.misses;
        if (ds.misses >= 2) {
            ds.off = true;
            ds.offStale = naked && ds.staleRun >= 2;
            ds.stale    = false;
            std::vector<float>().swap(ds.stalePos);
            logger::info("DISKREAD CHECK {:08X} ({}) live '{}' {} v (all keys, {} landmark vertices) max {:.4f} u at {} (tolerance {:.2f} u) -> MISS {}/2 -> "
                         "OFF for her this session: her live mesh read is her record from here{}", id, a_when, lnm, live.nVerts, k, worst, wnm, kTol,
                         ds.misses, stTxt);
            return DiskCheck::Off;
        }
        logger::info("DISKREAD CHECK {:08X} ({}) live '{}' {} v (all keys, {} landmark vertices) max {:.4f} u at {} (tolerance {:.2f} u) -> MISS {}/2 (her "
                     "disk record stands; a second miss in a row turns the disk read off for her){}", id, a_when, lnm, live.nVerts, k, worst, wnm, kTol,
                     ds.misses, stTxt);
        return DiskCheck::Miss;
    }

    bool ReShapeStaleSkin(std::uint32_t actorId, StaleSkinView& out)
    {
        out     = StaleSkinView{};
        out.tol = kDiskCheckTolU;
        const auto it = s_diskState.find(actorId);
        if (it == s_diskState.end()) return false;
        const DiskState& ds = it->second;
        out.off        = ds.off || ds.no;
        out.stale      = ds.stale && !out.off && !ds.stalePos.empty() && ds.staleN > 0 &&
                         ds.stalePos.size() == 3ull * static_cast<std::size_t>(ds.staleN);
        out.miss       = ds.staleMiss;
        out.lm         = ds.staleLm.c_str();
        out.pos        = out.stale ? &ds.stalePos : nullptr;
        out.shape      = ds.staleShape.c_str();
        out.n          = ds.staleN;
        out.agrees     = ds.agrees;
        out.clothedKey = ds.clothedKey;
        return true;
    }

    bool HoleOf(std::uint32_t actorId, HoleView& out)
    {
        out = HoleView{};
        const auto it = s_diskState.find(actorId);
        if (it == s_diskState.end()) {
            out.why = ObjectHold::LmDiskReadMode() < 1 ? "the disk read is off (lmDiskRead 0)" : "no disk read of her yet (her hole is measured at her first one)";
            return false;
        }
        DiskState& ds = it->second;
        if (ds.off) { out.why = "her disk read is OFF this session (2 self-check misses in a row)"; return false; }
        if (ds.no) { out.why = "her disk read said NO this session (today's live read for her: no disk record)"; return false; }
        if (ds.hole) { out.hole = ds.hole; return true; }
        if (!ds.holeTried) {
            if (!ds.holeAsked && !ds.fileKey.empty()) {
                ds.holeAsked = true;
                ds.recheck   = true;
                out.asked    = true;
                out.why      = "her disk read ran before pelvHavokHoleRide was on - a re-read from disk is asked now (once)";
            } else
                out.why = "her hole is measured at her next disk read";
            return false;
        }
        out.why = ds.holeWhy.empty() ? std::string("her hole was not measured") : ds.holeWhy;
        return false;
    }

    static bool RestInner(const std::uint8_t* a_data, int a_n, int a_strideA, int a_strideB, bool a_half, const std::vector<std::uint32_t>& a_ids, const std::vector<float>& a_file, BodyMesh& bm)
    {
        if (!a_data || a_n < 24 || a_n > 65535 || a_ids.empty() || a_file.size() != 3 * a_ids.size()) return false;
        for (const int st : { a_strideA, a_strideB })
            for (const bool hf : { a_half, !a_half }) {
                if (st < (hf ? 8 : 12) || st > 96 || !ExtentReadable(a_data, static_cast<std::size_t>(a_n) * static_cast<std::size_t>(st))) continue;
                BodyMesh t;
                t.data = a_data; t.n = a_n; t.stride = st; t.half = hf;
                bool ok = true;
                for (std::size_t j = 0; j < a_ids.size() && ok; ++j) {
                    ok = a_ids[j] < static_cast<std::uint32_t>(a_n);
                    float m[3]{};
                    if (ok) MeshPos(t, static_cast<int>(a_ids[j]), m);
                    for (int c = 0; c < 3 && ok; ++c) ok = std::fabs(m[c] - a_file[3 * j + static_cast<std::size_t>(c)]) <= 5.f;
                }
                if (ok) { bm.data = t.data; bm.n = t.n; bm.stride = t.stride; bm.half = t.half; return true; }
            }
        return false;
    }

    bool RestLookOf(RE::Actor* actor, PpbPelvis::RestLook::Seen& out)
    {
        namespace RL = PpbPelvis::RestLook;
        out = RL::Seen{};
        if (!RmAdult(actor)) { out.why = "not an adult woman PPB reads"; return false; }
        const auto it = s_diskState.find(actor->GetFormID());
        if (it == s_diskState.end() || !it->second.hole) { out.why = "her hole is not measured (no disk record)"; return false; }
        const auto fb = s_diskBody.find(it->second.fileKey);
        const auto fh = s_holeFile.find(it->second.fileKey);
        if (fb == s_diskBody.end() || fh == s_holeFile.end() || !fh->second.ok) { out.why = "her body file's hole part is not read"; return false; }
        const HoleFile& h = fh->second;
        const auto&     d = *it->second.hole;
        for (int i = 0; i < RL::kOld; ++i) {
            out.oldOk[i] = h.oldOk[i];
            for (int j = 0; j < 3; ++j) out.oldRest[i][j] = h.oldRest[i][j];
        }
        RL::RingGap(d.rimH, out.disk[0]);
        if (!d.entF.empty() && d.entF.size() == d.entD.size()) {
            std::vector<float> e(d.entF);
            for (std::size_t j = 0; j < e.size(); ++j) e[j] += d.entD[j];
            RL::RingGap(e, out.disk[1]);
        }
        auto* root = actor->Get3D(false);
        auto  live = [&](const std::string& a_shape, int a_n, const std::vector<std::uint32_t>& a_ids, float& o_w) {
            auto* ob = root && !a_shape.empty() && !a_ids.empty() ? root->GetObjectByName(RE::BSFixedString(a_shape.c_str())) : nullptr;
            auto* g  = ob ? ob->AsGeometry() : nullptr;
            BodyMesh bm;
            if (!g || g->GetType().get() != RE::BSGeometry::Type::kTriShape) return;

            const RE::NiPointer<RE::NiSkinInstance>  siHold = g->GetGeometryRuntimeData().skinInstance;
            const RE::NiPointer<RE::NiSkinPartition> spHold = siHold ? siHold->skinPartition : nullptr;
            if (a_n > 0) {
                if (!ResolveMeshSource(g, bm) || !bm.data || bm.n != a_n) return;
            } else {
                auto* sp = spHold.get();
                if (!sp || sp->numPartitions == 0) return;
                auto& part = sp->partitions[0];
                if (!part.buffData || !part.buffData->rawVertexData) return;
                auto vdB = part.buffData->vertexDesc; auto vdP = part.vertexDesc;
                if (!RestInner(part.buffData->rawVertexData, static_cast<int>(sp->vertexCount), static_cast<int>(vdB.GetSize()), static_cast<int>(vdP.GetSize()),
                               !vdB.HasFlag(RE::BSGraphics::Vertex::VF_FULLPREC), h.ent, h.entPos, bm)) return;
            }
            std::vector<float> p(3 * a_ids.size());
            for (std::size_t j = 0; j < a_ids.size(); ++j) {
                if (a_ids[j] >= static_cast<std::uint32_t>(bm.n)) return;
                float m[3];
                MeshPos(bm, static_cast<int>(a_ids[j]), m);
                PpbPelvis::HoleRule::ToFrame(h.pel, m, &p[3 * j], true);
            }
            RL::RingGap(p, o_w);
        };
        live(fb->second.shape, fb->second.base.n, h.rim, out.live[0]);
        live(h.vShape, 0, h.ent, out.live[1]);
        return true;
    }
    std::uint64_t HoleSigOf(std::uint32_t actorId, bool* a_miss)
    {
        if (a_miss) *a_miss = false;
        const auto it = s_diskState.find(actorId);
        if (it == s_diskState.end() || it->second.off || it->second.no || !it->second.hole) return 0;
        if (a_miss) *a_miss = it->second.hole->check == 2;
        return it->second.hole->sig;
    }

#include "NeckNeutral.inc"
    static bool RtBakedFamily(RE::Actor* actor);
    struct NeckFile {
        bool                   tried{ false }, ok{ false }, le{ false };
        std::string            path, shape, why;
        int                    nv{ 0 };
        bool                   bodySpace{ false };
        BodyDiskCore::NeckRead nr;
        float                  uv[4][2]{};
        double                 us{ 0.0 };

        std::shared_ptr<const std::vector<float>> headXyz;
    };
    static std::unordered_map<std::uint64_t, NeckFile>    s_neckFile;
    struct NeckCheck {
        int  misses{ 0 };
        bool off{ false };
    };
    static std::unordered_map<std::uint32_t, NeckCheck>   s_neckCheck;
    static std::unordered_map<std::uint32_t, std::size_t> s_neckSaid;
    static std::unordered_map<std::uint64_t, std::size_t> s_neckFitSaid;

    static bool FaceGenPathOf(RE::TESNPC* npc, std::string& a_path, std::uint32_t& a_root)
    {
        if (!npc) return false;
        if (auto* rootNpc = npc->GetRootFaceNPC(); rootNpc && rootNpc != npc) npc = rootNpc;
        const std::uint32_t fid   = npc->GetFormID();
        const char*         fname = nullptr;
        std::uint32_t       local = 0;
        auto*               dh    = RE::TESDataHandler::GetSingleton();
        a_root = fid;
        if ((fid >> 24) == 0xFEu) {
            local = fid & 0xFFFu;
            if (auto* f = dh ? dh->LookupLoadedLightModByIndex(static_cast<std::uint16_t>((fid >> 12) & 0xFFFu)) : nullptr) fname = f->fileName;
        } else {
            local = fid & 0xFFFFFFu;
            if (auto* f = dh ? dh->LookupLoadedModByIndex(static_cast<std::uint8_t>(fid >> 24)) : nullptr) fname = f->fileName;
        }
        if (!fname)
            if (auto* file0 = npc->GetFile(0)) fname = file0->fileName;
        if (!fname) return false;
        char path[280];
        snprintf(path, sizeof(path), "meshes\\actors\\character\\facegendata\\facegeom\\%s\\%08X.NIF", fname, local);
        a_path = path;
        return true;
    }
    static void NeckParse(NeckFile& e, const std::vector<std::uint8_t>& buf, bool a_got, bool a_male);

    static const NeckFile& NeckFileOf(RE::TESNPC* npc, bool a_male)
    {
        static NeckFile s_unresolved;
        std::string     path;
        std::uint32_t   root = 0;
        if (!FaceGenPathOf(npc, path, root)) {
            s_unresolved       = NeckFile{};
            s_unresolved.tried = true;
            s_unresolved.why   = "no facegen file (her defining plugin is unresolved)";
            return s_unresolved;
        }
        NeckFile& e = s_neckFile[(static_cast<std::uint64_t>(root) << 1) | (a_male ? 1u : 0u)];
        if (e.tried) return e;
        e.tried       = true;
        e.path        = path;
        const auto t0 = std::chrono::steady_clock::now();
        std::vector<std::uint8_t> buf;
        const bool got = ReadGameFile(path, buf);
        DiskIo     io;
        io.headLe = ObjectHold::HeadLeFileOn();
        HeadFromLe(buf, path, "her neck", io);
        NeckParse(e, buf, got, a_male);
        e.us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        return e;
    }

    static void NeckParse(NeckFile& e, const std::vector<std::uint8_t>& buf, bool a_got, bool a_male)
    {
        if (!a_got) e.why = "no facegen file (loose + BSA)";
        else {
            BodyDiskCore::FaceGenHead h;
            std::string               why;
            if (!BodyDiskCore::ReadFaceGenHead(buf.data(), buf.size(), h, why)) {
                e.le  = h.bsver != 0 && h.bsver != 100;
                e.why = why;
            } else {
                e.shape     = h.name;
                e.nv        = h.nv;
                e.bodySpace = h.bodySpace;
                e.headXyz   = std::make_shared<const std::vector<float>>(h.xyz);
                if (!BodyDiskCore::NeckReadOf(h, a_male, e.nr, why)) e.why = why;
                else {
                    e.ok = true;
                    for (int k = 0; k < 4; ++k) {
                        e.uv[k][0] = h.uv[2ull * static_cast<std::size_t>(e.nr.vid[k])];
                        e.uv[k][1] = h.uv[2ull * static_cast<std::size_t>(e.nr.vid[k]) + 1];
                    }
                }
            }
        }
    }

    struct DiskPart {
        bool                    tried{ false }, ok{ false }, have0{ false };
        std::string             path1, path0, shape, why;
        BodyDiskCore::VertexSet base;
        std::vector<float>      pos0;
    };
    static std::unordered_map<std::string, DiskPart> s_diskPart;
    static void DiskPartRead(DiskPart& f, const std::string& p1, const std::string& p0, const char* a_what, DiskIo& io);
    static const DiskPart* DiskPartOf(RE::TESObjectARMA* a_arma, bool a_male, const char* a_what)
    {
        if (!a_arma) return nullptr;
        const auto  sex = a_male ? RE::SEXES::kMale : RE::SEXES::kFemale;
        const char* mdl = a_arma->bipedModels[sex].GetModel();
        if (!mdl || !*mdl) return nullptr;
        std::string m = mdl;
        for (char& ch : m) if (ch == '/') ch = '\\';
        std::string p1 = "meshes\\" + m, p0;
        if (EndsWithI(p1, "_1.nif")) { p0 = p1; p0[p0.size() - 5] = '0'; }
        else if (EndsWithI(p1, "_0.nif")) { p0 = p1; p1[p1.size() - 5] = '1'; }
        DiskPart& f = s_diskPart[BodyDiskCore::Lower(p1)];
        if (f.tried) return &f;
        DiskIo io = DiskIoNow();
        DiskPartRead(f, p1, p0, a_what, io);
        return &f;
    }

    static void DiskPartRead(DiskPart& f, const std::string& p1, const std::string& p0, const char* a_what, DiskIo& io)
    {
        f.tried       = true;
        f.path1       = p1;
        f.path0       = p0;
        const auto t0 = std::chrono::steady_clock::now();
        std::vector<std::uint8_t> d1;
        BodyDiskCore::NifInfo     info;
        BodyDiskCore::PickedBody  pb;
        std::string               why;
        if (!io.Read(p1, d1)) f.why = "file not found (loose + BSA)";
        else if (!BodyDiskCore::ReadNifInfo(d1.data(), d1.size(), info, why)) f.why = "parse: " + why;
        else if (!BodyDiskCore::PickPartShape(d1.data(), d1.size(), info, pb)) f.why = "no drawn skinned shape of 200+ vertices:" + pb.why;
        else {
            f.shape = info.shapes[static_cast<std::size_t>(pb.shape)].name;
            f.base  = std::move(pb.vs);
            f.ok    = true;
            std::vector<std::uint8_t> d0;
            BodyDiskCore::NifInfo     i0;
            if (!p0.empty() && !BodyDiskCore::IEq(p0, p1) && io.Read(p0, d0) && BodyDiskCore::ReadNifInfo(d0.data(), d0.size(), i0, why))
                for (const auto& sh : i0.shapes) {
                    if (!BodyDiskCore::IEq(sh.name, f.shape)) continue;
                    BodyDiskCore::NifSkin    k0;
                    BodyDiskCore::VertexSet  v0;
                    BodyDiskCore::DecodeNote n0;
                    if (BodyDiskCore::ReadNifSkin(d0.data(), d0.size(), i0, sh, k0, why) && BodyDiskCore::DecodeSkin(k0, v0, n0, why) && v0.n == f.base.n) {
                        f.pos0.resize(3ull * static_cast<std::size_t>(v0.n));
                        for (int i = 0; i < v0.n; ++i) {
                            f.pos0[3ull * i]     = v0.v[static_cast<std::size_t>(i)].x;
                            f.pos0[3ull * i + 1] = v0.v[static_cast<std::size_t>(i)].y;
                            f.pos0[3ull * i + 2] = v0.v[static_cast<std::size_t>(i)].z;
                        }
                        f.have0 = true;
                    }
                    break;
                }
        }
        io.Say(fmt::format("DISKREAD PART '{}' ({}, for the skin fits - rwHugRowsFit 3): {} in {:.1f} ms", p1, a_what,
                     f.ok ? fmt::format("shape '{}' {} v{}", f.shape, f.base.n, f.have0 ? " + its _0 (the weight mix)" : " (no _0 of the same shape: _1 alone)") : "REFUSED (" + f.why + ")",
                     std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count()), true);
    }

    struct CloudIn {
        const DiskPart*                           part[2]{};
        bool                                      arma[2]{};
        int                                       slider[2]{};
        float                                     weight{ 0.f };
        std::shared_ptr<const std::vector<float>> head;
        std::string                               headWhy;
    };
    static CloudIn SkinCloudParts(RE::Actor* actor, bool a_male);
    static std::shared_ptr<const BodyDiskCore::SkinCloud> SkinCloudMake(const CloudIn& in, const BodyDiskCore::VertexSet& a_body, std::string& a_note);

    struct MeasureIn {
        RE::Actor* actor{ nullptr };
        bool       male{ false }, lmOnly{ false }, hipRide{ false }, hugRows{ false };
        int        sheath{ 0 };
        float      uv[11][2]{}, tip[3]{}, nipUv[2]{};
        CloudIn    cloud;
    };
    static MeasureIn MeasureInNow(RE::Actor* actor)
    {
        MeasureIn in;
        in.actor   = actor;
        in.male    = IsMaleShape(actor);
        in.lmOnly  = s_lmOnlyRead;
        in.hipRide = ObjectHold::WcHipRideOn();
        in.hugRows = ObjectHold::RwHugRowsOn();
        in.sheath  = ObjectHold::SheathFitLevel();
        for (int m = 0; m < kNumUvLandmarks; ++m)
            for (int k = 0; k < 2; ++k) in.uv[m][k] = ObjectHold::LmUV(m, k);
        for (int k = 0; k < 3; ++k) in.tip[k] = ObjectHold::TipProbe(k);
        for (int k = 0; k < 2; ++k) in.nipUv[k] = ObjectHold::NipUV(k);
        return in;
    }

    static std::shared_ptr<const BodyDiskCore::SkinCloud> SkinCloudFor(RE::Actor* actor, bool a_male, const BodyDiskCore::VertexSet& a_body, std::string& a_note)
    {
        return SkinCloudMake(SkinCloudParts(actor, a_male), a_body, a_note);
    }
    static CloudIn SkinCloudParts(RE::Actor* actor, bool a_male)
    {
        CloudIn in;
        auto*              npc    = actor ? actor->GetActorBase() : nullptr;
        auto*              race   = actor ? actor->GetRace() : nullptr;
        RE::TESObjectARMO* skin   = actor ? actor->GetSkin() : nullptr;
        float              weight = npc ? npc->weight : 0.f;
        if (!(weight >= 0.f)) weight = 0.f;
        if (weight > 100.f) weight = 100.f;
        const auto              sex = a_male ? RE::SEXES::kMale : RE::SEXES::kFemale;
        in.weight = weight;
        for (int part = 0; part < 2; ++part) {
            RE::TESObjectARMA* arma = (skin && race) ? skin->GetArmorAddonByMask(race, part ? RE::BGSBipedObjectForm::BipedObjectSlot::kFeet
                                                                                            : RE::BGSBipedObjectForm::BipedObjectSlot::kHands) : nullptr;
            in.part[part]   = DiskPartOf(arma, a_male, part ? "her feet" : "her hands");
            in.arma[part]   = arma != nullptr;
            in.slider[part] = arma ? static_cast<int>(static_cast<std::uint8_t>(arma->data.modelRange[sex])) : 0;
        }
        const NeckFile* nf = npc ? &NeckFileOf(npc, a_male) : nullptr;
        if (nf) in.head = nf->headXyz;
        in.headWhy = nf ? nf->why : "no base";
        return in;
    }
    static std::shared_ptr<const BodyDiskCore::SkinCloud> SkinCloudMake(const CloudIn& in, const BodyDiskCore::VertexSet& a_body, std::string& a_note)
    {
        const float             weight = in.weight;
        BodyDiskCore::VertexSet vp[2];
        bool                    have[2] = { false, false };
        for (int part = 0; part < 2; ++part) {
            const DiskPart* f = in.part[part];
            if (!f || !f->ok) {
                a_note += fmt::format("{}no {} mesh ({})", a_note.empty() ? "" : ", ", part ? "feet" : "hands", !in.arma[part] ? "no ArmorAddon on that slot" : f ? f->why : "no model path");
                continue;
            }
            vp[part] = f->base;
            const int slider = in.slider[part];
            if ((slider & 0x02) && f->have0)
                for (int i = 0; i < vp[part].n; ++i) {
                    auto& v = vp[part].v[static_cast<std::size_t>(i)];
                    v.x = f->pos0[3ull * i] + (v.x - f->pos0[3ull * i]) * (weight / 100.f);
                    v.y = f->pos0[3ull * i + 1] + (v.y - f->pos0[3ull * i + 1]) * (weight / 100.f);
                    v.z = f->pos0[3ull * i + 2] + (v.z - f->pos0[3ull * i + 2]) * (weight / 100.f);
                }
            have[part] = true;
        }
        const std::vector<float>* hx = in.head.get();
        if (!hx) a_note += fmt::format("{}no FaceGen head ({})", a_note.empty() ? "" : ", ", in.headWhy);
        auto c = std::make_shared<BodyDiskCore::SkinCloud>();
        BodyDiskCore::BuildSkinCloud(a_body, have[0] ? &vp[0] : nullptr, have[1] ? &vp[1] : nullptr, hx ? hx->data() : nullptr, hx ? static_cast<int>(hx->size() / 3) : 0, *c);
        return c;
    }

    struct DiskJob final : DiskWork::Job {
        enum Kind : int { kBody = 0, kPart, kHead, kMeasure };
        int         kind{ kBody };
        std::string key, p1, p0;
        const char* what{ "" };
        DiskIo      io;
        DiskBody    body;
        HoleFile    hole;
        DiskPart    part;

        std::uint32_t root{ 0 }, own{ 0 };
        bool          male{ false }, wantFace{ false };
        FaceGenFile   face;
        NeckFile      neck;

        DiskCtx            ctx;
        MeasureIn          in;
        DiskReuseRule::Key rkey;
        BoneBands          bb;
        std::vector<float> pos;
        int                used{ 0 }, usedUv{ 0 };

        std::uint32_t                         asker{ 0 };
        std::uint64_t                         frame{ 0 };
        std::chrono::steady_clock::time_point at{};
        double                                askMs{ 0.0 };
        bool                                  said{ false };
        bool Work() override
        {
            if (kind == kBody) {
                body.nif1 = p1;
                body.nif0 = p0;
                io.holeTo = &hole;
                LoadDiskBody(body, "first sight", io);
            } else if (kind == kHead) {
                const auto                t0 = std::chrono::steady_clock::now();
                std::vector<std::uint8_t> buf;
                const bool                got = io.Read(p1, buf);
                if (io.toMain || buf.size() > (16u << 20)) return false;
                HeadFromLe(buf, p1, "her head size and her neck", io);
                if (wantFace) {
                    face.tried = true;
                    if (root != own)
                        io.Say(fmt::format("FACEGEN {:08X} npc {:08X} takes its face from template root {:08X} -> reading the ROOT's facegen", asker, own, root));
                    if (!got) io.Say(fmt::format("FACEGEN {:08X} '{}' NOT FOUND (loose+BSA)", asker, p1));
                    else FaceGenParse(face, buf, p1.c_str(), asker, io);
                }
                neck.tried = true;
                neck.path  = p1;
                NeckParse(neck, buf, got, male);
                neck.us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            } else if (kind == kMeasure) {
                const auto              t0 = std::chrono::steady_clock::now();
                BodyDiskCore::VertexSet vs;
                DiskComposeSet(*ctx.f, ctx, vs, pos, used, usedUv);
                MeasureVertexSet(in, asker, vs, bb, t0, io);
            } else
                DiskPartRead(part, p1, p0, what, io);
            return !io.toMain;
        }
        void Again()
        {
            body = DiskBody{};
            hole = HoleFile{};
            part = DiskPart{};
            face = FaceGenFile{};
            neck = NeckFile{};
            io.lines.clear();
            io.missing.clear();
            io.toMain = false;
            state.store(DiskWork::kOut, std::memory_order_relaxed);
        }
    };
    static DiskWork::Jobs s_diskJob;
    static std::uint64_t  s_diskCmp[2]{};
    static std::uint64_t  s_diskCmpH[2]{};
    static std::uint64_t  s_diskCmpM[2]{};

    static void DiskLine(const char* a_fmt, ...)
    {
        char    b[1500];
        va_list v;
        va_start(v, a_fmt);
        std::vsnprintf(b, sizeof b, a_fmt, v);
        va_end(v);
        DiskSay(b);
    }
    static double DiskMs(std::chrono::steady_clock::time_point a_from) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a_from).count(); }
    static bool DiskHave(int a_kind, const std::string& a_key)
    {
        if (a_kind == DiskJob::kBody) {
            const auto it = s_diskBody.find(a_key);
            return it != s_diskBody.end() && it->second.tried;
        }
        const auto it = s_diskPart.find(a_key);
        return it != s_diskPart.end() && it->second.tried;
    }
    static std::uint64_t DiskNeckKey(std::uint32_t a_root, bool a_male) { return (static_cast<std::uint64_t>(a_root) << 1) | (a_male ? 1u : 0u); }
    static bool DiskHaveHead(std::uint32_t a_root, bool a_male, bool a_face)
    {
        const auto n = s_neckFile.find(DiskNeckKey(a_root, a_male));
        if (n == s_neckFile.end() || !n->second.tried) return false;
        if (!a_face) return true;
        const auto f = s_facegen.find(a_root);
        return f != s_facegen.end() && f->second.tried;
    }
    static std::shared_ptr<DiskWork::Job> DiskJobOf(int a_kind, const std::string& a_key)
    {
        for (const auto& p : s_diskJob)
            if (const auto& j = static_cast<const DiskJob&>(*p); j.kind == a_kind && j.key == a_key) return p;
        return nullptr;
    }
    static bool DiskBodyOut(const std::string& a_key)
    {
        const auto p = DiskJobOf(DiskJob::kBody, a_key);
        return p && p->state.load(std::memory_order_acquire) == DiskWork::kOut && !DiskWork::Dead();
    }

    static void DiskCmpSet(DiskWork::Cmp& c, const BodyDiskCore::VertexSet& x, const BodyDiskCore::VertexSet& y)
    {
        c.Num("base.n", x.n, y.n); c.Vec("base.v", x.v, y.v); c.Vec("base.uv", x.uv, y.uv); c.Num("base.uvOk", x.uvOk, y.uvOk); c.Num("base.maxG", x.maxG, y.maxG);
        c.Vec("base.accN", x.accN, y.accN); c.Strs("base.boneName", x.boneName, y.boneName); c.Str("base.mesh", x.mesh, y.mesh); c.Num("base.src", x.src, y.src);
        c.Num("base.stride", x.stride, y.stride); c.Num("base.uvOff", x.uvOff, y.uvOff);
    }
    static void DiskCmpMorphs(DiskWork::Cmp& c, const char* a_name, const std::vector<BodyDiskCore::TriMorph>& x, const std::vector<BodyDiskCore::TriMorph>& y)
    {
        c.Note(a_name, x.size() == y.size());
        for (std::size_t k = 0; k < x.size() && k < y.size(); ++k) {
            c.Str(a_name, x[k].name, y[k].name); c.Num(a_name, x[k].mult, y[k].mult); c.Vec(a_name, x[k].vid, y[k].vid); c.Vec(a_name, x[k].dlt, y[k].dlt);
        }
    }
    static void DiskCmpBody(DiskWork::Cmp& c, const DiskBody& x, const DiskBody& y)
    {
        c.Num("tried", x.tried, y.tried); c.Num("ok", x.ok, y.ok); c.Str("why", x.why, y.why); c.Str("nif1", x.nif1, y.nif1); c.Str("nif0", x.nif0, y.nif0); c.Str("tri", x.tri, y.tri);
        c.Str("shape", x.shape, y.shape); c.Num("hasTri", x.hasTri, y.hasTri); c.Num("inTri", x.inTri, y.inTri); c.Num("have0", x.have0, y.have0);
        DiskCmpSet(c, x.base, y.base);
        c.Vec("pos0", x.pos0, y.pos0); c.Num("triS.found", x.triS.found, y.triS.found); c.Num("triS.uvFound", x.triS.uvFound, y.triS.uvFound);
        DiskCmpMorphs(c, "triS.vtx", x.triS.vtx, y.triS.vtx);
        DiskCmpMorphs(c, "triS.uv", x.triS.uv, y.triS.uv);
        c.Num("triS.parsedTo", x.triS.parsedTo, y.triS.parsedTo); c.Num("triS.fileSize", x.triS.fileSize, y.triS.fileSize); c.Num("triS.nShapes", x.triS.nShapes, y.triS.nShapes);
        c.Vec("lmMorphs", x.lmMorphs, y.lmMorphs);
        c.Num("note.half", x.note.half, y.note.half); c.Num("note.skinOff", x.note.skinOff, y.note.skinOff); c.Num("note.wFmt", x.note.wFmt, y.note.wFmt);
        c.Num("note.wFirst", x.note.wFirst, y.note.wFirst); c.Num("note.idxMode", x.note.idxMode, y.note.idxMode); c.Num("note.score", x.note.score, y.note.score);
        c.Num("note.scoreG", x.note.scoreG, y.note.scoreG); c.Num("note.scoreL", x.note.scoreL, y.note.scoreL); c.Num("note.uvOff", x.note.uvOff, y.note.uvOff);
        c.Num("note.genRule", x.note.genRule, y.note.genRule);
        c.Num("bytes1", x.bytes1, y.bytes1); c.Num("bytes0", x.bytes0, y.bytes0); c.Num("bytesT", x.bytesT, y.bytesT); c.Num("nParts", x.nParts, y.nParts); c.Num("nBones", x.nBones, y.nBones);
    }
    static void DiskCmpHole(DiskWork::Cmp& c, const HoleFile& x, const HoleFile& y)
    {
        c.Num("hole.tried", x.tried, y.tried); c.Num("hole.ok", x.ok, y.ok); c.Str("hole.why", x.why, y.why); c.Str("hole.tag", x.tag, y.tag); c.Str("hole.vShape", x.vShape, y.vShape);
        c.Str("hole.entWhy", x.entWhy, y.entWhy); c.Num("hole.variant", x.variant, y.variant); c.Num("hole.pieces", x.pieces, y.pieces); c.Vec("hole.rim", x.rim, y.rim);
        c.Vec("hole.anus", x.anus, y.anus); c.Vec("hole.ent", x.ent, y.ent); c.Num("hole.pel", x.pel, y.pel);
        DiskCmpMorphs(c, "hole.entMorph", x.entMorph, y.entMorph);
        c.Vec("hole.holeMorphs", x.holeMorphs, y.holeMorphs); c.Vec("hole.entPos", x.entPos, y.entPos); c.Vec("hole.entPos0", x.entPos0, y.entPos0); c.Str("hole.entPosWhy", x.entPosWhy, y.entPosWhy);
        c.Str("hole.frontWhy", x.frontWhy, y.frontWhy); c.Num("hole.rimWeldMax", x.rimWeldMax, y.rimWeldMax); c.Vec("hole.front.pts", x.front.pts, y.front.pts); c.Vec("hole.front.w", x.front.w, y.front.w);
        c.Num("hole.oldRest", x.oldRest, y.oldRest); c.Num("hole.oldOk", x.oldOk, y.oldOk);
    }
    static void DiskCmpPart(DiskWork::Cmp& c, const DiskPart& x, const DiskPart& y)
    {
        c.Num("part.tried", x.tried, y.tried); c.Num("part.ok", x.ok, y.ok); c.Num("part.have0", x.have0, y.have0); c.Str("part.path1", x.path1, y.path1); c.Str("part.path0", x.path0, y.path0);
        c.Str("part.shape", x.shape, y.shape); c.Str("part.why", x.why, y.why);
        DiskCmpSet(c, x.base, y.base);
        c.Vec("part.pos0", x.pos0, y.pos0);
    }
    static void DiskCmpHead(DiskWork::Cmp& c, const FaceGenFile& x, const FaceGenFile& y, const NeckFile& u, const NeckFile& v)
    {
        c.Num("face.tried", x.tried, y.tried); c.Num("face.eyeSpacing", x.eyeSpacing, y.eyeSpacing); c.Num("face.eyeNv", x.eyeNv, y.eyeNv); c.Num("face.eyeOk", x.eyeOk, y.eyeOk);
        c.Note("face.blocks", x.blocks.size() == y.blocks.size());
        for (std::size_t k = 0; k < x.blocks.size() && k < y.blocks.size(); ++k) {
            const FaceGenBlock &a = x.blocks[k], &b = y.blocks[k];
            c.Num("face.nv", a.nv, b.nv); c.Vec("face.xyz", a.xyz, b.xyz); c.Num("face.cen", a.cen, b.cen); c.Num("face.boundR", a.boundR, b.boundR); c.Num("face.bodySp", a.bodySp, b.bodySp);
        }
        c.Num("neck.tried", u.tried, v.tried); c.Num("neck.ok", u.ok, v.ok); c.Num("neck.le", u.le, v.le); c.Str("neck.path", u.path, v.path); c.Str("neck.shape", u.shape, v.shape);
        c.Str("neck.why", u.why, v.why); c.Num("neck.nv", u.nv, v.nv); c.Num("neck.bodySpace", u.bodySpace, v.bodySpace); c.Num("neck.vid", u.nr.vid, v.nr.vid); c.Num("neck.err", u.nr.err, v.nr.err);
        c.Num("neck.p", u.nr.p, v.nr.p); c.Num("neck.depth", u.nr.depth, v.nr.depth); c.Num("neck.width", u.nr.width, v.nr.width); c.Num("neck.midY", u.nr.midY, v.nr.midY); c.Num("neck.uv", u.uv, v.uv);
        c.Note("neck.headXyz", !u.headXyz == !v.headXyz);
        if (u.headXyz && v.headXyz) c.Vec("neck.headXyz", *u.headXyz, *v.headXyz);
    }
    static void DiskCmpMeasure(DiskWork::Cmp& c, const BoneBands& x, const BoneBands& y)
    {
        c.Num("m.g", x.g, y.g); c.Num("m.cup", x.cup, y.cup); c.Num("m.sagZ", x.sagZ, y.sagZ); c.Num("m.tipBrP", x.tipBrP, y.tipBrP); c.Num("m.tipBuP", x.tipBuP, y.tipBuP);
        c.Num("m.tipBrOk", x.tipBrOk, y.tipBrOk); c.Num("m.tipBuOk", x.tipBuOk, y.tipBuOk); c.Num("m.lmPos", x.lmPos, y.lmPos); c.Num("m.lmMesh", x.lmMesh, y.lmMesh); c.Num("m.lmErr", x.lmErr, y.lmErr);
        c.Num("m.lmOk", x.lmOk, y.lmOk); c.Num("m.brAbsY", x.brAbsY, y.brAbsY); c.Num("m.buAbsY", x.buAbsY, y.buAbsY); c.Num("m.ok", x.ok, y.ok); c.Num("m.lmVert", x.lmVert, y.lmVert);
        c.Num("m.hipX", x.hipX, y.hipX); c.Num("m.hipErr", x.hipErr, y.hipErr); c.Num("m.hipOk", x.hipOk, y.hipOk); c.Num("m.hipRead", x.hipRead, y.hipRead); c.Num("m.sheathProfN", x.sheathProfN, y.sheathProfN);
        c.Str("m.meshNameStr", x.meshNameStr, y.meshNameStr); c.Num("m.nVerts", x.nVerts, y.nVerts);
        c.Note("m.sheathProf", !x.sheathProf == !y.sheathProf && (!x.sheathProf || std::memcmp(x.sheathProf.get(), y.sheathProf.get(), sizeof(SheathProfile)) == 0));
        c.Note("m.ringProf", !x.ringProf == !y.ringProf && (!x.ringProf || std::memcmp(x.ringProf.get(), y.ringProf.get(), sizeof(BodyDiskCore::RingProfile)) == 0));
        c.Note("m.buttHull", !x.buttHull == !y.buttHull && (!x.buttHull || BodyDiskCore::ButtHullSame(*x.buttHull, *y.buttHull)));
        c.Note("m.hipHull", !x.hipHull == !y.hipHull && (!x.hipHull || BodyDiskCore::HipHullSame(*x.hipHull, *y.hipHull)));
        c.Note("m.hipSkin", !x.hipSkin == !y.hipSkin && (!x.hipSkin || BodyDiskCore::HipSkinSame(*x.hipSkin, *y.hipSkin)));
        c.Note("m.skinCloud", !x.skinCloud == !y.skinCloud && (!x.skinCloud || BodyDiskCore::SkinCloudSame(*x.skinCloud, *y.skinCloud)));
        c.Note("m.epSkin", !x.epSkin == !y.epSkin && (!x.epSkin || WcEpFit::SkinSame(*x.epSkin, *y.epSkin)));
    }

    static void DiskCompare(DiskJob& j)
    {
        DiskWork::Cmp c;
        DiskIo        io = DiskIoNow();
        io.mute          = true;
        if (j.kind == DiskJob::kBody) {
            HoleFile h;
            DiskBody f;
            f.nif1    = j.p1;
            f.nif0    = j.p0;
            io.holeTo = &h;
            LoadDiskBody(f, "first sight", io);
            DiskCmpBody(c, j.body, f);
            DiskCmpHole(c, j.hole, h);
            j.body = std::move(f);
            j.hole = std::move(h);
        } else if (j.kind == DiskJob::kHead) {
            std::vector<std::uint8_t> buf;
            const bool                got = ReadGameFile(j.p1, buf);
            FaceGenFile               f;
            NeckFile                  n;
            HeadFromLe(buf, j.p1, "her head size and her neck", io);
            if (j.wantFace) {
                f.tried = true;
                if (got) FaceGenParse(f, buf, j.p1.c_str(), j.asker, io);
            }
            n.tried = true;
            n.path  = j.p1;
            NeckParse(n, buf, got, j.male);
            n.us = j.neck.us;
            DiskCmpHead(c, j.face, f, j.neck, n);
            j.face = std::move(f);
            j.neck = std::move(n);
        } else if (j.kind == DiskJob::kMeasure) {
            BodyDiskCore::VertexSet vs;
            std::vector<float>      pos;
            int                     used = 0, usedUv = 0;
            BoneBands               bb;
            DiskComposeSet(*j.ctx.f, j.ctx, vs, pos, used, usedUv);
            MeasureVertexSet(j.in, j.asker, vs, bb, std::chrono::steady_clock::now(), io);
            DiskCmpMeasure(c, j.bb, bb);
            c.Vec("m.pos", j.pos, pos);
            c.Num("m.used", j.used, used);
            c.Num("m.usedUv", j.usedUv, usedUv);
            j.bb  = std::move(bb);
            j.pos = std::move(pos);
        } else {
            DiskPart p;
            DiskPartRead(p, j.p1, j.p0, j.what, io);
            DiskCmpPart(c, j.part, p);
            j.part = std::move(p);
        }
        std::uint64_t* const all = j.kind == DiskJob::kHead ? s_diskCmpH : j.kind == DiskJob::kMeasure ? s_diskCmpM : s_diskCmp;
        all[0] += c.n;
        all[1] += c.diff;
        DiskLine("PERF COMPARE %s: %llu answers compared, %llu different | '%s' (%s): %llu values, %llu different%s%s | so far this session (key 2: B113's record was used) | test-only",
                 j.kind == DiskJob::kHead ? "diskHeadWorker" : j.kind == DiskJob::kMeasure ? "diskMeasureWorker" : "diskReadWorker", static_cast<unsigned long long>(all[0]), static_cast<unsigned long long>(all[1]), j.p1.c_str(), j.what, static_cast<unsigned long long>(c.n),
                 static_cast<unsigned long long>(c.diff), c.diff ? " IN: " : "", c.where.c_str());
    }

    static void DiskJobsTake()
    {
        static std::uint32_t s_seen = 0;
        const std::uint32_t  landed = DiskWork::g_landed.load(std::memory_order_acquire);
        if (landed == s_seen) return;
        s_seen = landed;
        for (auto it = s_diskJob.begin(); it != s_diskJob.end();) {
            const auto                           t0   = std::chrono::steady_clock::now();
            const std::shared_ptr<DiskWork::Job> hold = *it;
            DiskJob&                             j    = static_cast<DiskJob&>(*hold);
            const int                            st   = j.state.load(std::memory_order_acquire);
            if (st == DiskWork::kOut) { ++it; continue; }
            if (j.kind == DiskJob::kMeasure) {
                if (st == DiskWork::kDone) {
                    if (DiskWork::Mode(ObjectHold::g_tune.diskMeasureWorker, TestSeq::Running()) == 2) DiskCompare(j);
                    for (const auto& l : j.io.lines) DiskSay(l.substr(1), l[0] == 'd');
                    DiskReuse& r = s_diskReuse[j.asker];
                    r.key      = std::move(j.rkey);
                    r.bb       = std::move(j.bb);
                    r.pos      = std::move(j.pos);
                    r.used     = j.used;
                    r.usedUv   = j.usedUv;
                    r.workerMs = j.ms;
                }
                it = s_diskJob.erase(it);
                continue;
            }
            if (j.kind == DiskJob::kHead ? DiskHaveHead(j.root, j.male, j.wantFace) : DiskHave(j.kind, j.key)) { it = s_diskJob.erase(it); continue; }
            if (st == DiskWork::kToMain) {
                if (!j.said) {

                    if (!j.io.missing.empty() && !GameFile::Has(j.io.missing)) {
                        j.io.absent.push_back(j.io.missing);
                        j.Again();
                        if (DiskWork::Post(hold)) { ++it; continue; }
                        j.state.store(DiskWork::kToMain, std::memory_order_relaxed);
                    }
                    j.said = true;
                    if (j.io.missing.empty()) DiskLine("DISKWORKER FILE '%s' (%s): the worker could not finish it -> the main thread reads it at her measure, as before B114", j.p1.c_str(), j.what);
                    else DiskLine("DISKWORKER FILE '%s' (%s): the game has '%s', but not as a loose file the worker can read (an archive) -> the main thread reads it at her measure, as before B114",
                                  j.p1.c_str(), j.what, j.io.missing.c_str());
                }
                ++it;
                continue;
            }
            if (st == DiskWork::kFault) {
                j.Again();
                j.body.nif1 = j.p1;
                j.body.nif0 = j.p0;
                j.body.tried = j.part.tried = j.face.tried = j.neck.tried = true;
                j.neck.path  = j.p1;
                j.part.path1 = j.p1;
                j.part.path0 = j.p0;
                j.body.why = j.part.why = j.neck.why = "a FAULT while the file worker read it";
                DiskLine("DISKWORKER FILE '%s' (%s): A FAULT while the worker read it -> REFUSED for the session (her live body is measured instead)", j.p1.c_str(), j.what);
            } else if (DiskWork::Mode(j.kind == DiskJob::kHead ? ObjectHold::g_tune.diskHeadWorker : ObjectHold::g_tune.diskReadWorker, TestSeq::Running()) == 2)
                DiskCompare(j);
            for (const auto& l : j.io.lines) DiskSay(l.substr(1), l[0] == 'd');
            if (j.kind == DiskJob::kBody) {
                s_diskBody[j.key] = std::move(j.body);
                if (j.hole.tried)
                    if (HoleFile& h = s_holeFile[j.key]; !h.tried) h = std::move(j.hole);
            } else if (j.kind == DiskJob::kHead) {
                if (j.wantFace) {
                    if (s_facegen.size() >= 128) s_facegen.clear();
                    if (FaceGenFile& f = s_facegen[j.root]; !f.tried) f = std::move(j.face);
                }
                if (NeckFile& n = s_neckFile[DiskNeckKey(j.root, j.male)]; !n.tried) n = std::move(j.neck);
            } else
                s_diskPart[j.key] = std::move(j.part);
            const double takeMs = DiskMs(t0);
            DiskLine("DISKWORKER FILE '%s' (%s): read by the worker in %.1f ms, taken %llu frame(s) (%.0f ms) after %08X was first looked at | the main thread: %.2f ms (asking %.2f, taking %.2f) | "
                     "%s 1", j.p1.c_str(), j.what, j.ms, static_cast<unsigned long long>(PerfSys::FrameNo() - j.frame), DiskMs(j.at), j.asker, j.askMs + takeMs, j.askMs, takeMs,
                     j.kind == DiskJob::kHead ? "diskHeadWorker" : "diskReadWorker");
            it = s_diskJob.erase(it);
        }
    }

    static std::shared_ptr<DiskWork::Job> DiskAsk(int a_kind, const char* a_mdl, const char* a_what, std::uint32_t a_id)
    {
        const auto t0 = std::chrono::steady_clock::now();
        if (!a_mdl || !*a_mdl) return nullptr;
        std::string m = a_mdl;
        for (char& ch : m) if (ch == '/') ch = '\\';
        std::string p1 = "meshes\\" + m, p0;
        if (EndsWithI(p1, "_1.nif")) { p0 = p1; p0[p0.size() - 5] = '0'; }
        else if (EndsWithI(p1, "_0.nif")) { p0 = p1; p1[p1.size() - 5] = '1'; }
        const std::string key = BodyDiskCore::Lower(p1);
        if (DiskHave(a_kind, key)) return nullptr;
        if (const auto p = DiskJobOf(a_kind, key))
            return p->state.load(std::memory_order_acquire) == DiskWork::kToMain && static_cast<const DiskJob&>(*p).said ? nullptr : p;
        auto j       = std::make_shared<DiskJob>();
        j->kind      = a_kind;
        j->key       = key;
        j->p1        = p1;
        j->p0        = p0;
        j->what      = a_what;
        j->io        = DiskIoNow();
        j->io.worker = true;
        j->asker     = a_id;
        j->frame     = PerfSys::FrameNo();
        j->at        = t0;
        j->askMs     = DiskMs(t0);
        if (!DiskWork::Post(j)) return nullptr;
        s_diskJob.push_back(j);
        return j;
    }

    static std::shared_ptr<DiskWork::Job> DiskAskHead(RE::Actor* actor, std::uint32_t a_id, bool a_male, bool a_face)
    {
        const auto    t0   = std::chrono::steady_clock::now();
        auto*         npc  = actor->GetActorBase();
        std::string   path;
        std::uint32_t root = 0;
        if (!npc || !FaceGenPathOf(npc, path, root) || DiskHaveHead(root, a_male, a_face)) return nullptr;
        const std::string key = fmt::format("{:08X}{}{}", root, a_male ? 'M' : 'F', a_face ? '2' : '1');
        if (const auto p = DiskJobOf(DiskJob::kHead, key))
            return p->state.load(std::memory_order_acquire) == DiskWork::kToMain && static_cast<const DiskJob&>(*p).said ? nullptr : p;
        auto j       = std::make_shared<DiskJob>();
        j->kind      = DiskJob::kHead;
        j->key       = key;
        j->p1        = path;
        j->what      = "her FaceGen head";
        j->root      = root;
        j->own       = npc->GetFormID();
        j->male      = a_male;
        j->wantFace  = a_face;
        j->io        = DiskIoNow();
        j->io.worker = true;
        j->asker     = a_id;
        j->frame     = PerfSys::FrameNo();
        j->at        = t0;
        j->askMs     = DiskMs(t0);
        if (!DiskWork::Post(j)) return nullptr;
        s_diskJob.push_back(j);
        return j;
    }

    static void DiskFilesOut(RE::Actor* actor, std::uint32_t id, DiskWork::Jobs& a_on)
    {
        if (!actor || PpbApi::IsExcludedActor(actor)) return;
        if (DiskWork::Dead()) return;
        if (!ObjectHold::LmReShapeEnabled() || !ObjectHold::BoneShapeEnabled()) return;
        const auto life = actor->GetLifeState();
        if (life == RE::ACTOR_LIFE_STATE::kDead || life == RE::ACTOR_LIFE_STATE::kDying || DismemberGuard::IsExcluded(actor)) return;
        const bool male = IsMaleShape(actor);
        if (male && ObjectHold::MaleGeometryMode() != 1) return;
        const bool disk = DiskModeFor(actor, id) == 2;
        if (DiskWork::Mode(ObjectHold::g_tune.diskHeadWorker, false) > 0) {
            const bool beast = IsBeastSkeletonActor(actor);
            if (!beast || (disk && ObjectHold::RwHugRowsOn()))
                if (auto j = DiskAskHead(actor, id, male, !male && !beast)) a_on.push_back(std::move(j));
        }
        if (DiskWork::Mode(ObjectHold::g_tune.diskReadWorker, false) == 0) return;
        if (!disk) return;
        auto*               race = actor->GetRace();
        RE::TESObjectARMO*  skin = actor->GetSkin();
        if (!race || !skin || !actor->GetActorBase()) return;
        const auto sex = male ? RE::SEXES::kMale : RE::SEXES::kFemale;
        const auto mdl = [&](RE::BGSBipedObjectForm::BipedObjectSlot a_slot) -> const char* {
            RE::TESObjectARMA* arma = skin->GetArmorAddonByMask(race, a_slot);
            return arma ? arma->bipedModels[sex].GetModel() : nullptr;
        };
        const auto ask = [&](int a_kind, const char* a_mdl, const char* a_what) {
            if (auto j = DiskAsk(a_kind, a_mdl, a_what, id)) a_on.push_back(std::move(j));
        };
        const char* const body = mdl(RE::BGSBipedObjectForm::BipedObjectSlot::kBody);
        if (!body || !*body) return;
        ask(DiskJob::kBody, body, "her body");
        if (ObjectHold::RwHugRowsOn()) {
            ask(DiskJob::kPart, mdl(RE::BGSBipedObjectForm::BipedObjectSlot::kHands), "her hands");
            ask(DiskJob::kPart, mdl(RE::BGSBipedObjectForm::BipedObjectSlot::kFeet), "her feet");
        }
    }
    static bool DiskWorkerOn()
    {
        const auto& t = ObjectHold::g_tune;
        return DiskWork::Mode(t.diskReadWorker, false) > 0 || DiskWork::Mode(t.diskHeadWorker, false) > 0 || DiskWork::Mode(t.diskMeasureWorker, false) > 0;
    }

    static void DiskMeasureDrop()
    {
        std::erase_if(s_diskJob, [](const std::shared_ptr<DiskWork::Job>& p) { return static_cast<const DiskJob&>(*p).kind == DiskJob::kMeasure; });
    }

    static std::shared_ptr<DiskWork::Job> DiskAskMeasure(RE::Actor* actor, std::uint32_t id, bool& a_asked)
    {
        const bool asked = a_asked;
        a_asked          = false;
        if (DiskWork::Mode(ObjectHold::g_tune.diskMeasureWorker, false) == 0 || !ObjectHold::LmDiskReuseOn() || DiskWork::Dead()) return nullptr;
        if (!actor || PpbApi::IsExcludedActor(actor)) return nullptr;
        const auto life = actor->GetLifeState();
        if (life == RE::ACTOR_LIFE_STATE::kDead || life == RE::ACTOR_LIFE_STATE::kDying || DismemberGuard::IsExcluded(actor)) return nullptr;
        if (!ObjectHold::LmReShapeEnabled() || !ObjectHold::BoneShapeEnabled()) return nullptr;
        const bool male = IsMaleShape(actor);
        if ((male && ObjectHold::MaleGeometryMode() != 1) || DiskModeFor(actor, id) != 2) return nullptr;
        const auto t0 = std::chrono::steady_clock::now();
        for (const auto& p : s_diskJob)
            if (const auto& q = static_cast<const DiskJob&>(*p); q.kind == DiskJob::kMeasure && q.asker == id) { a_asked = true; return p; }
        if (asked) return nullptr;
        auto j = std::make_shared<DiskJob>();
        if (!DiskPrepare(actor, male, "first sight", j->ctx)) return nullptr;
        j->rkey = DiskReuseKeyOf(actor, male, j->ctx);
        if (const auto it = s_diskReuse.find(id); it != s_diskReuse.end() && !*DiskReuseRule::Differs(it->second.key, j->rkey)) return nullptr;
        j->kind = DiskJob::kMeasure;
        j->what = "her measure";
        j->p1   = j->ctx.f->nif1;
        j->in   = MeasureInNow(actor);
        if (j->in.hugRows) j->in.cloud = SkinCloudParts(actor, male);
        j->in.actor  = nullptr;
        j->in.lmOnly = false;
        j->io.worker = true;
        j->asker     = id;
        j->frame     = PerfSys::FrameNo();
        j->at        = t0;
        if (!DiskWork::Post(j)) return nullptr;
        s_diskJob.push_back(j);
        a_asked = true;
        return j;
    }

    static void DiskFilesAhead(RE::Actor* actor, std::uint32_t id)
    {
        if (!DiskWorkerOn()) return;
        if (const auto it = s_regionRatio.find(id); it != s_regionRatio.end() && it->second.latched) return;
        DiskWork::Jobs on;
        DiskFilesOut(actor, id, on);
    }

    static bool DiskFilesWait(RE::Actor* actor, std::uint32_t id, Applied& ap, bool a_ready)
    {
        if (!DiskWorkerOn()) return false;
        DiskWork::Jobs on;
        DiskFilesOut(actor, id, on);
        if (!a_ready) return false;
        const std::size_t files = on.size();
        if (on.empty())
            if (auto j = DiskAskMeasure(actor, id, ap.measureAsked)) on.push_back(std::move(j));
        if (on.empty()) {
            if (!ap.filesOn.empty()) {
                DiskLine("DISKWORKER %08X '%s': measured now, %llu frame(s) (%.0f ms) after her measure was due - the worker had %llu of her files still to read then%s (what she was till now stood)", id,
                         actor->GetName() ? actor->GetName() : "", static_cast<unsigned long long>(PerfSys::FrameNo() - ap.filesFrame), DiskMs(ap.filesAt), static_cast<unsigned long long>(ap.filesN),
                         DiskWork::Mode(ObjectHold::g_tune.diskMeasureWorker, false) ? " + her measure to make" : "");
                ap.filesOn.clear();
            }
            return false;
        }
        if (ap.filesOn.empty()) {
            ap.filesFrame = PerfSys::FrameNo();
            ap.filesAt    = std::chrono::steady_clock::now();
            ap.filesN     = files;
        }
        ap.filesOn = std::move(on);
        return true;
    }
    static bool DiskFilesLanded(const Applied& ap)
    {
        if (DiskWork::Dead()) return true;
        for (const auto& j : ap.filesOn)
            if (j->state.load(std::memory_order_acquire) == DiskWork::kOut) return false;
        return true;
    }

    static int NeckLiveCheck(RE::Actor* actor, const NeckFile& f, float& a_max, std::string& a_shape)
    {
        a_max      = 9.f;
        auto* root = actor ? actor->Get3D() : nullptr;
        if (!root || f.nv <= 0) return -1;
        int                          res = -1;
        std::vector<RE::NiAVObject*> stack{ root };
        for (int guard = 0; !stack.empty() && guard < 8192; ++guard) {
            RE::NiAVObject* o = stack.back();
            stack.pop_back();
            if (!o) continue;
            if (PpbDecal::SkipDecal(o, actor->GetFormID(), "NECKREAD check")) continue;
            if (auto* node = o->AsNode()) {
                for (auto& c : node->GetChildren())
                    if (c) stack.push_back(c.get());
                continue;
            }
            auto* g = o->AsGeometry();
            if (!g) continue;
            auto& gr = g->GetGeometryRuntimeData();
            auto* si = gr.skinInstance.get();
            auto* sp = si ? si->skinPartition.get() : nullptr;
            if (!sp || sp->numPartitions == 0 || static_cast<int>(sp->vertexCount) != f.nv) continue;
            auto&               pt  = sp->partitions[0];
            const std::uint8_t* uvb = pt.buffData ? pt.buffData->rawVertexData : nullptr;
            const int           st  = pt.buffData ? static_cast<int>(pt.buffData->vertexDesc.GetSize()) : 0;
            if (!uvb || st < 4 || !ExtentReadable(uvb, static_cast<std::size_t>(f.nv) * static_cast<std::size_t>(st))) continue;
            float mx = 0.f;
            for (int k = 0; k < 4; ++k) {
                const std::uint8_t* q = uvb + static_cast<std::size_t>(f.nr.vid[k]) * static_cast<std::size_t>(st);
                std::uint16_t       ha, hb;
                std::memcpy(&ha, q, 2);
                std::memcpy(&hb, q + 2, 2);
                const float u = HalfToFloat(ha), v = HalfToFloat(hb);
                const float dd = (std::max)(std::fabs(u - f.uv[k][0]), std::fabs(v - f.uv[k][1]));
                mx = std::isfinite(dd) ? (std::max)(mx, dd) : 9.f;
            }
            if (mx < a_max) {
                a_max   = mx;
                a_shape = g->name.c_str() ? g->name.c_str() : "?";
            }
            if (mx <= 0.0005f) return 1;
            res = 0;
        }
        return res;
    }

    static void NeckLatch(RE::Actor* actor, std::uint32_t id, bool a_male, RegionData& d, bool a_liveOk)
    {
        d.neckSrc  = 0;
        d.neckMale = a_male;
        std::string line, chk;
        if (IsBeastSkeletonActor(actor)) line = "NO (a beast head: no neck points yet - held, NK1 Q5) -> her neck stays at today's size";
        else if (!RtBakedFamily(actor)) line = "NO (a legacy skeleton family: the neck rule is the RT-baked families') -> her neck stays at today's size";
        else {
            auto*           npc = actor ? actor->GetActorBase() : nullptr;
            const NeckFile& f   = NeckFileOf(npc, a_male);
            d.neckFile          = f.path;
            d.neckShape         = f.shape;
            d.neckNv            = f.nv;
            NeckCheck* ck       = f.ok ? &s_neckCheck[id] : nullptr;
            if (ck && !ck->off) {
                if (a_liveOk) {
                    float       mx = 9.f;
                    std::string shp;
                    const int   res = NeckLiveCheck(actor, f, mx, shp);
                    if (res == 1) {
                        ck->misses = 0;
                        chk = fmt::format("live head '{}' {} v: UVs at the 4 ids max {:.4f} -> AGREES", shp, f.nv, mx);
                    } else if (res == 0) {
                        ++ck->misses;
                        ck->off = ck->misses >= 2;
                        chk     = fmt::format("live head '{}' {} v: UVs at the 4 ids max {:.4f} -> {}", shp, f.nv, mx,
                                              ck->off ? std::string("OFF for her this session (2 misses in a row: today's size)") : fmt::format("MISS {}/2", ck->misses));
                    } else
                        chk = fmt::format("SKIPPED (no drawn skinned shape of her 3D has the file head's {} vertices)", f.nv);
                } else
                    chk = "SKIPPED (she is not standing - her live head is checked at her next standing latch)";
            }
            const char* sexTxt = a_male ? (ObjectHold::NeckReShapeMenOn() ? "men table" : "men table - READ, not used (neckReShapeMen 0)") : "women table";
            if (f.ok && !(ck && ck->off)) {
                d.neckSrc   = 1;
                d.neckDepth = f.nr.depth;
                d.neckWidth = f.nr.width;
                d.neckMidY  = f.nr.midY;
                for (int k = 0; k < 4; ++k) d.neckVid[k] = f.nr.vid[k];
                const float* nn = kNeckNeutral[a_male ? 1 : 0];
                std::string  pts;
                for (int k = 0; k < 4; ++k)
                    pts += fmt::format(" | {} v{} uvErr {:.4f} ({:.2f} {:.2f} {:.2f})", BodyDiskCore::kNeckPtName[k], f.nr.vid[k], f.nr.err[k], f.nr.p[k][0], f.nr.p[k][1],
                                       f.nr.p[k][2]);
                line = fmt::format("'{}' head '{}' {} v ({}) | UVs from the file's skin partition{} (neck RT frame) | depth {:.3f} / neutral {:.3f} -> x{:.3f} | "
                                   "width {:.3f} / {:.3f} -> x{:.3f} | centre {:+.3f} u | {}, gain {:.2f}, clamp {:.2f}..{:.2f} (before them) | {:.0f} us",
                                   f.path, f.shape, f.nv, f.bodySpace ? "body space" : "head-local + its translation", pts, f.nr.depth, nn[0], f.nr.depth / nn[0],
                                   f.nr.width, nn[1], f.nr.width / nn[1], f.nr.midY - nn[2], sexTxt, ObjectHold::NeckReShapeGain(), ObjectHold::LmClampLo(),
                                   ObjectHold::LmClampHi(), f.us);
            } else if (f.ok)
                line = fmt::format("NO ('{}': OFF for her this session - 2 self-check misses: the file is not the head she wears) -> her neck stays at today's size",
                                   f.path);
            else if (f.le && !a_male) {
                RE::TESNPC* rn = npc ? npc->GetRootFaceNPC() : nullptr;
                if (!rn) rn = npc;
                const float w = rn ? std::clamp(rn->weight, 0.f, 100.f) : 0.f;
                d.neckSrc     = 2;
                d.neckWeight  = std::isfinite(w) ? w : 0.f;
                line = fmt::format("NO ('{}': {}) -> the weight-line ESTIMATE (neckReShapeEstimate {}): her weight {:.0f} -> depth x{:.3f}, width x{:.3f}, centre "
                                   "{:+.3f} u (NK1's line on 4 measured HPH women - a model, not a measure)", f.path, f.why + (ObjectHold::HeadLeFileOn() ? "" : "; headLeFile 1 reads it"),
                                   ObjectHold::NeckReShapeEstimateOn() ? 1 : 0, d.neckWeight, 0.931f + 0.069f * d.neckWeight / 100.f,
                                   0.994f + 0.006f * d.neckWeight / 100.f, 0.078f - 0.075f * d.neckWeight / 100.f);
            } else
                line = fmt::format("NO ('{}': {}{}) -> her neck stays at today's size", f.path.empty() ? std::string("?") : f.path, f.why + (f.le && !ObjectHold::HeadLeFileOn() ? "; headLeFile 1 reads it" : ""),
                                   f.le && a_male ? "; a man: no weight-line estimate" : "");
        }
        d.neckWhy           = line;
        const std::string t = line + (chk.empty() ? std::string() : " || CHECK " + chk + " (positions cannot be compared live in VR: an identity check)");
        const std::size_t h = std::hash<std::string>{}(t);
        auto [it, fresh]    = s_neckSaid.try_emplace(id, h);
        if (!fresh && it->second == h) return;
        it->second = h;
        logger::info("NECKREAD {:08X} {}", id, line);
        if (!chk.empty()) logger::info("NECKREAD CHECK {:08X} {} (positions cannot be compared live in VR: an identity check)", id, chk);
    }

    static void BodyScaleLatch(RE::Actor* actor, std::uint32_t id, bool isRef, bool liveOk)
    {
        // ★ 2026-07-28: NEVER measure a dead or dismember-touched actor. A generation bump
        // re-latches EVERYONE, including headless corpses whose face geometry the engine has
        // destroyed — that walk was crash-2026-07-28-18-05-52 (freed BSDynamicTriShape).
        // A previously-latched live shape stays cached, so corpses keep the shape they died with.
        // ⚠ 2026-08-01 (user-caught, ledger line 72): NOT IsDead(). Actor::IsDead() is TRUE for
        // kRestrained-class states, so a perfectly ALIVE Carmella read dead=1 and bounced off this
        // return every 1 Hz probe for entire sessions — HEADSTAGE/LATCHED never printed and her head
        // capsules were NEVER fitted (they are knobless: the ReShape ratio is their only driver, and
        // an unlatched actor yields exactly 1.0 = no write). The identical trap was found and fixed
        // in NpcFingerTest.cpp on 2026-07-09 *on this same actor* ("NFING DESTROY reason=death 12 ms
        // after CREATE on a perfectly alive Carmella") and the fix was never propagated here.
        // The 2026-07-28 crash protection is preserved: real corpses still match kDead/kDying, and
        // dismembered actors are caught by IsExcluded — which was always the actual crash vector.
        const auto lifeSt = actor ? actor->GetLifeState() : RE::ACTOR_LIFE_STATE::kAlive;
        const bool trulyDead = (lifeSt == RE::ACTOR_LIFE_STATE::kDead ||
                                lifeSt == RE::ACTOR_LIFE_STATE::kDying);
        if (actor && !isRef && (trulyDead || DismemberGuard::IsExcluded(actor))) return;

        if (actor && PpbApi::IsChildActor(actor)) {
            RegionData kd;
            kd.latched  = true;
            kd.measOk   = true;
            kd.male     = IsMaleShape(actor);
            kd.kidInert = true;
            s_regionRatio[id] = kd;
            if (s_kidInertSaid.insert(id).second) {
                logger::info("BodyScale {:08X} CHILD -> ReShape INERT (baked kid geometry; no UV scan, no landmark latch)", id);
                logger::info("NECKREAD {:08X} NO (a child: ReShape inert) -> her neck stays at today's size", id);
            }
            return;
        }
        // ══ MALE ROUTE (2026-08-21) ═══════════════════════════════════════════════════════
        // THE gate that closes the female-UV-on-male defect (FF0028CA, "breastSize=-1.57":
        // the 2026-07-23 UV rewrite moved the ring path to ApplyScaleShape -> UvRegionRatio,
        // which never consulted BodyScaleRegionRatio's male check — so the female atlas was
        // measured and LATCHED on male meshes). The fix sits HERE, at the single source both
        // consumers drink from, not at each consumer.
        //   modes 0 + 2 (sculpt, the live mode): ReShape fully INERT for him. Latch an EMPTY
        //   record — q = 1.0 everywhere by construction (no landmark ever sets lmOk), no mesh
        //   scan, no UVMEAS line, no breast/butt free-capsule write. His capsules = knob x es
        //   exactly, which is what hand-sculpting needs.
        //   mode 1 (FULL): fall through — the sampler + every consumer route to the MALE
        //   landmark table via d.male.
        // A mode flip does NOT re-latch by itself (the snap-knob gen bump only re-applies;
        // the latch runs solely while !rr.latched) — the 1 Hz knob-watch's MALE-GEOMETRY MODE
        // EDGE erases every male-stamped record on a MaleGeometryMode() change, so an empty
        // record can never linger into mode 1, nor a measured one back into sculpt mode.
        const bool male = IsMaleShape(actor);
        if (male && ObjectHold::MaleGeometryMode() != 1) {
            RegionData md;
            md.latched = true;
            md.measOk  = true;   // AUDIT FIX 2026-09-04: this record IS the intended final state -
                                 // without it retryDue fired every tick (re-latch + full re-dress
                                 // + two log lines per male, forever) whenever maleGeometry == 2
            md.male    = true;
            s_regionRatio[id] = md;
            // never a silent exit (ledger rule): one line says WHY his ReShape is inert
            logger::info("BodyScale {:08X} MALE, maleGeometry {} -> ReShape INERT (no UV scan, "
                         "no landmark latch; capsules = knob x es)",
                         id, ObjectHold::MaleGeometryMode());
            return;
        }
        RE::BSDynamicTriShape* hg = FindHeadGeom(actor);
        // Reference head capture (Lydia): both flavours, once, so NPCs compare like-with-like.
        if (isRef) {
            if (g_refHeadDiam  <= 1.f) { const float d = HeadBoundDiamSafe(hg);  if (d > 1.f) g_refHeadDiam  = d; }
            if (g_refHeadDepth <= 1.f) { const float d = HeadVertDepth(hg);  if (d > 1.f) g_refHeadDepth = d; }
        }
        RegionData d;
        d.male = male;   // sex-stamp the record: every actor-less consumer routes off this
        d.neutSculpt = !male && NeutSculptFamily(actor);
        for (int reg = 0; reg < BodyScale::kMorphRegionCount; ++reg)
            d.net[reg] = Interop::GetRegionMorph(actor, reg);         // 0 if SKEE absent / no morphs
        // HEAD (reordered 2026-07-14): the morphed-vertex extent is the ONLY per-NPC-varying head number,
        // so try it FIRST (src=2); modelBound.radius is the authored local bound (near-constant per race,
        // ratio ~1.0 = no sizing) so it is only the FALLBACK (src=1). Both guarded; each needs its ref.
        // ★ 2026-08-21: the head channel stays FEMALE-ONLY for now — the male head UV layout
        // is UNVERIFIED (measured-not-assumed rule) and the extent reference is Lydia, a
        // female head, so a male extent ratio would compare unlike things. Skipping the whole
        // block leaves headSrc 0 -> head ratio 1.0 for every male, even in mode 1.
        if (hg && !male) {
            const float dep = HeadVertDepth(hg);
            if (dep > 0.f && g_refHeadDepth > 1.f) { d.headRaw = dep; d.headRef = g_refHeadDepth; d.headSrc = 2; }
            else {
                const float diam = HeadBoundDiamSafe(hg);
                if (diam > 0.f && g_refHeadDiam > 1.f) { d.headRaw = diam; d.headRef = g_refHeadDiam; d.headSrc = 1; }
            }
        }
        // ONE stage diagnostic (so a future src=0 shows WHICH stage failed): head bone found? head geom
        // found? and each raw measure + its reference, independent of which one won above.
        // Suppressed for males — printing female-reference head numbers on an actor whose head
        // channel is deliberately closed would be a diagnostic describing a dead path.
        if (!male) {
            auto* r3d = actor ? actor->Get3D() : nullptr;
            const bool headBoneFound = r3d && r3d->GetObjectByName(RE::BSFixedString("NPC Head [Head]"));
            logger::info("BodyScale {:08X} HEADSTAGE headBoneFound={} hgFound={} boundDiam={:.2f} vertDepth={:.2f} "
                         "refDiam={:.2f} refDepth={:.2f}",
                         id, headBoneFound ? 1 : 0, hg ? 1 : 0,
                         HeadBoundDiamSafe(hg), HeadVertDepth(hg), g_refHeadDiam, g_refHeadDepth);
        }
        // ── ROUTE B measured trueShape (2026-07-18, review-reworked): sample RAW girths; ratios
        // resolve at read time per region (MeshRegionRatio). Log names the sampled SHAPE so a
        // wrong pick is visible, and names any failed band so the calibration session sees it.
        // ── ★ ReShape v2 (2026-07-21): BONE-ANCHORED measurement supersedes the bbox-fraction band
        // sampler when boneShape is on. It feeds the SAME downstream path (meshGirth[] ->
        // MeshRegionRatio -> ApplyScaleShape), so the response rules are unchanged and already
        // correct: xy *= es*q (horizontal only), z *= es (shape never touches height), endpoints
        // multiplied in BONE-LOCAL space (so torso rings move radially from the SPINE AXIS, not the
        // body centre), and RegionForSlotChild leaves COM main + C1..C6 at region -1 = untouched.
        // Legacy sampler stays compiled: set boneShape 0 to revert instantly.
        bool v2done = false;

        const bool maleT = IsMaleShape(actor);   // the same sex route the latch uses
        int defined = 0;
        for (int m = 0; m < kNumUvLandmarks; ++m)
            if ((maleT ? kUvLandmarksMale[m].u : kUvLandmarks[m].u) >= 0.f) ++defined;
        const int need = defined > 1 ? defined - 1 : defined;
        if (ObjectHold::LmReShapeEnabled() && ObjectHold::BoneShapeEnabled()) {
            if (!IsBeastSkeletonActor(actor) && !male) {    // beast gate: never run the facegen
                SampleHeadNose(actor, id, d);

                if (auto* r3 = actor ? actor->Get3D() : nullptr) {
                    auto* hn = r3->GetObjectByName(RE::BSFixedString("NPC Head [Head]"));
                    const float rs = r3->world.scale;
                    if (hn && hn->world.scale > 0.01f && rs > 0.01f) d.headNodeScale = hn->world.scale / rs;
                }
                HeadSizeReceipt(id, d);
            }

            NeckLatch(actor, id, male, d, liveOk);

            BoneBands bb;
            bool      bbOk     = false;
            bool      usedDisk = false;
            const int diskMode = DiskModeFor(actor, id);
            DiskCtx   dc;
            BoneBands bbD;
            if (diskMode == 2) {
                if (DiskReadBody(actor, id, male, need, defined, dc, bbD)) {
                    usedDisk = true;
                    if (liveOk) {
                        BoneBands bbL;

                        const bool light = ObjectHold::LmCheckLightOn() && actor && !PpbApi::IsExcludedActor(actor);
                        s_lmOnlyRead     = light;
                        s_lmOnlyFallback = false;
                        bool okL = LiveWalkDown(actor, id, d, defined, need, bbL);
                        s_lmOnlyRead = false;
                        bool lightUsed = light;
                        if (light && s_lmOnlyFallback) {
                            logger::info("DISKREAD CHECK {:08X} light read -> read again in full ({} - lmCheckLight 1)", id,
                                         bestNOf(bbL) < kLmFloorLight ? "fewer than 4 landmarks" : "the DECOY test");
                            bbL       = BoneBands{};
                            okL       = LiveWalkDown(actor, id, d, defined, need, bbL);
                            lightUsed = false;
                        }
                        s_lmOnlyFallback = false;
                        if (DiskSelfCheck(actor, id, dc, bbL, okL, defined, need, lightUsed ? "latch, light" : "latch") == DiskCheck::Off) {
                            usedDisk = false;
                            if (lightUsed) {
                                bbL = BoneBands{};
                                okL = LiveWalkDown(actor, id, d, defined, need, bbL);
                            }
                            bb       = bbL;
                            bbOk     = okL;
                        }
                    } else {
                        s_diskState[id].checkDue = true;
                        logger::info("DISKREAD CHECK {:08X} waits: she is not standing (furniture / ragdoll) - her live mesh is compared at her next "
                                     "standing probe", id);
                    }
                    if (usedDisk) {
                        bb   = std::move(bbD);
                        bbOk = true;
                    }
                } else if (!liveOk) {
                    return;
                }
            }
            if (!usedDisk && !bbOk) {
                bbOk = LiveWalkDown(actor, id, d, defined, need, bb);
                if (diskMode == 1) {
                    int nL = 0;
                    for (int i = 0; i < kNumUvLandmarks; ++i) if (bb.lmOk[i]) ++nL;
                    if (nL < need && DiskReadBody(actor, id, male, need, defined, dc, bbD)) {
                        logger::info("DISKREAD {:08X} lmDiskRead 1: the live read resolved {}/{} landmarks (not FULL) -> her DISK record is used", id, nL,
                                     defined);
                        DiskSelfCheck(actor, id, dc, bb, bbOk, defined, need, "lmDiskRead 1");
                        bb       = std::move(bbD);
                        bbOk     = true;
                        usedDisk = true;
                    }
                }
            }
            if (bbOk) {

                if (bb.geo) {
                    MeshSourceReceipt(id, bb.geo, bb.lmOk[kLmNipple] ? bb.lmVert[kLmNipple] : -1, bb.meshSrc);
                    d.meshName = bb.geo->name.c_str() ? bb.geo->name.c_str() : "";
                    auto* siW = bb.geo->GetGeometryRuntimeData().skinInstance.get();
                    d.meshPart = reinterpret_cast<std::uintptr_t>(siW ? siW->skinPartition.get() : nullptr);
                    d.watchName = d.meshName;
                    d.watchPart = d.meshPart;
                }

                if (usedDisk && dc.f) {
                    d.meshName  = dc.f->shape;
                    d.meshPart  = 0;
                    d.diskSrc   = true;
                    d.diskFile  = dc.f->nif1;
                    d.watchName = d.meshName;
                    d.watchPart = 0;
                    if (auto* r3W = actor ? actor->Get3D() : nullptr)
                        if (auto* oW = r3W->GetObjectByName(RE::BSFixedString(d.meshName.c_str())))
                            if (auto* gW = oW->AsGeometry()) {
                                auto* siW2  = gW->GetGeometryRuntimeData().skinInstance.get();
                                d.watchPart = reinterpret_cast<std::uintptr_t>(siW2 ? siW2->skinPartition.get() : nullptr);
                            }
                }
                // ── cache the whole landmark set: this is ReShape's only input ──────────────
                for (int m = 0; m < kNumUvLandmarks; ++m) {
                    d.lmOk[m] = bb.lmOk[m];
                    d.lmPos[m][0] = bb.lmPos[m][0];
                    d.lmPos[m][1] = bb.lmPos[m][1];
                    d.lmPos[m][2] = bb.lmPos[m][2];
                }

                d.hipRead = bb.hipRead;
                d.hipSrc  = bb.meshSrc;
                for (int hipI = 0; hipI < kNumHipLm; ++hipI) {
                    d.hipOk[hipI] = bb.hipOk[hipI]; d.hipX[hipI] = bb.hipX[hipI]; d.hipErr[hipI] = bb.hipErr[hipI];
                }

                d.sheathProf  = bb.sheathProf;
                d.sheathProfN = bb.sheathProfN;
                if (bb.sheathProf) { static std::uint32_t s_profVer = 0; d.sheathProfVer = ++s_profVer; }

                d.ringProf = bb.ringProf;
                if (bb.ringProf) {
                    const auto pit = s_regionRatio.find(id);
                    if (pit != s_regionRatio.end() && pit->second.ringProf &&
                        std::memcmp(pit->second.ringProf.get(), bb.ringProf.get(), sizeof(BodyDiskCore::RingProfile)) == 0) {
                        d.ringProf    = pit->second.ringProf;
                        d.ringProfVer = pit->second.ringProfVer;
                    } else {
                        static std::uint32_t s_ringVer = 0;
                        d.ringProfVer = ++s_ringVer;
                    }
                }

                d.buttHull = bb.buttHull;
                if (bb.buttHull) {
                    const auto pit = s_regionRatio.find(id);
                    if (pit != s_regionRatio.end() && pit->second.buttHull && BodyDiskCore::ButtHullSame(*pit->second.buttHull, *bb.buttHull)) {
                        d.buttHull    = pit->second.buttHull;
                        d.buttHullVer = pit->second.buttHullVer;
                    } else {
                        static std::uint32_t s_buttVer = 0;
                        d.buttHullVer = ++s_buttVer;
                    }
                }

                d.hipHull = bb.hipHull;
                if (bb.hipHull) {
                    const auto pit = s_regionRatio.find(id);
                    if (pit != s_regionRatio.end() && pit->second.hipHull && BodyDiskCore::HipHullSame(*pit->second.hipHull, *bb.hipHull)) {
                        d.hipHull    = pit->second.hipHull;
                        d.hipHullVer = pit->second.hipHullVer;
                    } else {
                        static std::uint32_t s_hipVer = 0;
                        d.hipHullVer = ++s_hipVer;
                    }
                }

                d.hipSkin = bb.hipSkin;
                if (bb.hipSkin) {
                    const auto pit = s_regionRatio.find(id);
                    if (pit != s_regionRatio.end() && pit->second.hipSkin && BodyDiskCore::HipSkinSame(*pit->second.hipSkin, *bb.hipSkin)) {
                        d.hipSkin    = pit->second.hipSkin;
                        d.hipSkinVer = pit->second.hipSkinVer;
                    } else {
                        static std::uint32_t s_skinVer = 0;
                        d.hipSkinVer = ++s_skinVer;
                    }
                }

                d.skinCloud = bb.skinCloud;
                if (bb.skinCloud) {
                    const auto pit = s_regionRatio.find(id);
                    if (pit != s_regionRatio.end() && pit->second.skinCloud && BodyDiskCore::SkinCloudSame(*pit->second.skinCloud, *bb.skinCloud)) {
                        d.skinCloud    = pit->second.skinCloud;
                        d.skinCloudVer = pit->second.skinCloudVer;
                    } else {
                        static std::uint32_t s_cloudVer = 0;
                        d.skinCloudVer = ++s_cloudVer;
                    }
                }

                d.epSkin = bb.epSkin;
                if (bb.epSkin) {
                    const auto pit = s_regionRatio.find(id);
                    if (pit != s_regionRatio.end() && pit->second.epSkin && WcEpFit::SkinSame(*pit->second.epSkin, *bb.epSkin)) {
                        d.epSkin    = pit->second.epSkin;
                        d.epSkinVer = pit->second.epSkinVer;
                    } else {
                        static std::uint32_t s_epSkinVer = 0;
                        d.epSkinVer = ++s_epSkinVer;
                    }
                }
                // derived breast drivers — same definitions as the neutral-shape record
                d.lmBreastOk = bb.lmOk[kLmNipple] && bb.lmOk[kLmChest] &&
                               bb.lmOk[kLmBrUp]   && bb.lmOk[kLmBrDn];
                if (d.lmBreastOk) {
                    auto nrm = [](const float p[3]) {
                        return std::sqrt(p[0]*p[0] + p[1]*p[1] + p[2]*p[2]); };
                    const float* nip = bb.lmPos[kLmNipple];
                    const float* up  = bb.lmPos[kLmBrUp];
                    const float* dn  = bb.lmPos[kLmBrDn];
                    d.lmBreastDist = nrm(nip) - nrm(bb.lmPos[kLmChest]);
                    d.lmCup = std::sqrt((up[0]-dn[0])*(up[0]-dn[0]) +
                                        (up[1]-dn[1])*(up[1]-dn[1]) +
                                        (up[2]-dn[2])*(up[2]-dn[2]));
                    d.lmSag = nip[2] - (up[2] + dn[2]) * 0.5f;
                    logger::info("LMDRIVE {:08X} breastDistance={:.3f} cup={:.3f} sag={:+.3f}",
                                 id, d.lmBreastDist, d.lmCup, d.lmSag);
                }
                d.lmButtOk = bb.lmOk[kLmButt];
                if (d.lmButtOk) {
                    d.lmButt[0] = bb.lmPos[kLmButt][0];
                    d.lmButt[1] = bb.lmPos[kLmButt][1];
                    d.lmButt[2] = bb.lmPos[kLmButt][2];
                    if (ObjectHold::LmButtFitEnabled()) {
                        const float* q = d.lmButt;
                        const float rr = std::sqrt(q[0] * q[0] + q[1] * q[1]);
                        // sex-routed anchor so this receipt shows the SAME delta the apply
                        // path will use; an uncaptured male anchor reads all-zero (inert)
                        float nt[3] = { 0.f, 0.f, 0.f };
                        ButtNeutralAnchor(d.male, d.neutSculpt, nt);
                        const float pu = ObjectHold::LmButtOutU();
                        logger::info("LMBUTT {:08X} landmark=({:6.2f},{:7.2f},{:5.2f}) radial={:5.2f} "
                                     "-> cheek delta=({:+.2f},{:+.2f},{:+.2f}) vs neutral ({:.2f},{:.2f},{:.2f})",
                                     id, q[0], q[1], q[2], rr,
                                     q[0] + pu * (q[0] / rr) - nt[0],
                                     q[1] + pu * (q[1] / rr) - nt[1],
                                     q[2] - nt[2], nt[0], nt[1], nt[2]);
                    }
                }
                for (int r = 0; r < BodyScale::kMorphRegionCount; ++r) d.meshGirth[r] = bb.g[r];
                d.meshBreastCup = bb.cup;
                d.meshBreastAbsY = bb.brAbsY;
                d.meshButtAbsY   = bb.buAbsY;
                // ★ EYE VERIFICATION: drop ghost capsules on the two vertices we CALL nipple/cheek
                // apex. mesh space -> world via the actor root, same transform the legacy markers use.
                // ★ UV LANDMARK MARKERS: one ghost per landmark, placed on the ACTUAL vertex the UV
                // resolved to. Visual ground truth — if these sit on nipple / sternum / navel /
                // waist / cheek on every body, the reference system is proven by eye, not argued.
                if (ObjectHold::MeshMarkersEnabled()) {
                    float lw[11][3]{}; int nlm = 0;
                    // ★ ride the BONE, not the mesh: the verts are PRE-SKIN (bind pose), so a marker
                    // placed from them sits where the vertex would be in bind pose — 2u high / 4u
                    // forward of her live skin, and it cannot sway with her. Composing the landmark's
                    // BONE-LOCAL offset against the LIVE node transform makes it track exactly.
                    auto* root4 = actor->Get3D();
                    auto* spn2  = root4 ? root4->GetObjectByName(RE::BSFixedString("NPC Spine2 [Spn2]")) : nullptr;
                    auto* comN  = root4 ? root4->GetObjectByName(RE::BSFixedString("NPC COM [COM ]")) : nullptr;
                    if (spn2 && comN) {
                        for (int m = 0; m < kNumUvLandmarks; ++m) {
                            if (!bb.lmOk[m]) continue;
                            const int bn = kUvLandmarks[m].bone;
                            RE::NiAVObject* nd = spn2;
                            if (bn == 1) nd = comN;
                            else if (bn == 2) {
                                auto* n1 = root4->GetObjectByName(RE::BSFixedString("NPC Spine1 [Spn1]"));
                                if (n1) nd = n1;
                            } else if (bn == 3) {
                                auto* n0 = root4->GetObjectByName(RE::BSFixedString("NPC Spine [Spn0]"));
                                if (n0) nd = n0;
                            } else if (bn == 4) {
                                auto* nt = root4->GetObjectByName(RE::BSFixedString("NPC R Thigh [RThg]"));
                                if (!nt) continue;      // limb missing -> skip, never mis-parent
                                nd = nt;
                            } else if (bn == 5) {
                                auto* nu = root4->GetObjectByName(RE::BSFixedString("NPC R UpperArm [RUar]"));
                                if (!nu) continue;
                                nd = nu;
                            }
                            const RE::NiPoint3 lp{ bb.lmPos[m][0], bb.lmPos[m][1], bb.lmPos[m][2] };
                            const RE::NiPoint3 w = nd->world * lp;
                            lw[nlm][0] = w.x; lw[nlm][1] = w.y; lw[nlm][2] = w.z; ++nlm;
                        }
                        if (nlm > 0) {
                            NpcFinger::UpdateMeshMarkers(actor, lw, nlm);
                            logger::info("UVLM {:08X} placed {} landmark marker(s)", id, nlm);
                        }
                    }
                }
                if (false && ObjectHold::MeshMarkersEnabled() && (bb.tipBrOk || bb.tipBuOk)) {
                    float wp[2][3]{};
                    // ★ 2026-07-21 FIX: the verts live in the GEOMETRY's space, not the actor root's.
                    // Using root->world put the ghost ~5u in front of her neck while the coordinates
                    // themselves were sane — a rendering bug masquerading as a measurement bug, which
                    // cost us a whole verification cycle. bm.geo->world is the correct frame.
                    if (auto* g3 = static_cast<RE::NiAVObject*>(bb.geo)) {
                        const auto& wt = g3->world;
                        auto toWorld = [&](const float p[3], float o[3]) {
                            const RE::NiPoint3 lp{ p[0], p[1], p[2] };
                            const RE::NiPoint3 w = wt * lp;
                            o[0] = w.x; o[1] = w.y; o[2] = w.z;
                        };
                        // live probe offset: user walks the ghost onto the real nipple
                        float probe[3] = { bb.tipBrP[0] + ObjectHold::TipProbe(0),
                                           bb.tipBrP[1] + ObjectHold::TipProbe(1),
                                           bb.tipBrP[2] + ObjectHold::TipProbe(2) };
                        if (bb.tipBrOk) toWorld(probe, wp[0]);
                        if (bb.tipBuOk) toWorld(bb.tipBuP, wp[1]);
                        NpcFinger::UpdateMeshMarkers(actor, wp, 2);
                        logger::info("BodyScale {:08X} TIPMARK nipple=({:.1f},{:.1f},{:.1f}) "
                                     "apex=({:.1f},{:.1f},{:.1f})  [mesh-space PROBED=({:.2f},{:.2f},{:.2f}) raw=({:.2f},{:.2f},{:.2f})]",
                                     id, wp[0][0], wp[0][1], wp[0][2], wp[1][0], wp[1][1], wp[1][2],
                                     probe[0], probe[1], probe[2],
                                     bb.tipBrP[0], bb.tipBrP[1], bb.tipBrP[2]);
                    }
                }
                // v2.1: the breast FREE capsule is the ONE vertical channel (user: it must move
                // down as it grows). Rings stay horizontal — joint spacing never changes.
                d.meshBreastZ   = bb.sagZ;
                d.meshVC        = -1;     // sentinel -> NeutralOf uses the single Lydia neutral
                d.meshSampled   = true;
                v2done          = true;
            } else {
                logger::info("BodyScale {:08X} BONEGIRTH failed — falling back to the legacy sampler", id);
            }
        }
        // ── 2026-07-23: the LEGACY GIRTH SAMPLER fallback (SampleBodyGirths, ~90 lines of
        // band statistics, dressed-mesh guards and body fingerprints) was DELETED here. UV
        // landmarks replaced it outright: a UV coordinate is the same anatomical point on
        // CBBE / 3BA / Softbody, so there is nothing left for a fingerprint to disambiguate
        // and no band that can collapse. If the landmarks fail, ReShape does nothing.
        // ★ `latched` means "the sampler RAN", never "it SUCCEEDED" — and the 1 Hz caller only
        // runs the latch while !latched, so a failed measure froze that actor for the session.
        // Record the verdict honestly and carry a bounded retry budget forward, so an actor who
        // failed for a transient reason (mid-load 3D, an outfit that later comes off) gets
        // another look, while a genuinely non-CBBE body stops costing ~4 ms after six tries.
        // ⛔ Do NOT simply leave `latched` false on failure: that re-runs the whole ~4 ms latch
        // (tree walk + disk facegen read) every second, forever, for that actor.
        O3Read o3;
        {
            auto pit = s_regionRatio.find(id);
            const int prevTries = (pit != s_regionRatio.end()) ? pit->second.measTries : 0;
            // measOk = "a BODY was measured": a landmark set was cached AND it resolved at least
            // the ARMOR-CHECK floor. (AUDIT FIX 2026-09-04: it used to mirror the girth gate, so a
            // final candidate with 0-4 usable landmarks was recorded as a success and never retried.)
            int nAcc = 0; for (int i = 0; i < kNumUvLandmarks; ++i) if (d.lmOk[i]) ++nAcc;
            d.measOk    = v2done && nAcc >= 4;
            d.measTries = prevTries + 1;
            const int shift = (d.measTries < 6) ? d.measTries : 6;      // 10,20,40,80,160,320 s
            d.nextTry   = std::chrono::steady_clock::now() +
                          std::chrono::seconds(10LL << (shift - 1));

            d.nAcc        = nAcc;
            d.fullRead    = d.measOk && nAcc >= need;
            d.morphSig    = Interop::MorphSignature(actor);
            o3.measOk     = d.measOk;
            o3.fullRead   = d.fullRead;
            o3.nAcc       = nAcc;
            o3.morphSig   = d.morphSig;
            o3.male       = d.male;
            o3.neutSculpt = d.neutSculpt;
            o3.kidInert   = d.kidInert;
            o3.watchName  = d.watchName;
            o3.watchPart  = d.watchPart;
            o3.meshName   = d.meshName;

            if (!d.male) {
                if (d.measOk) {
                    if (s_lastGood.size() > 256) s_lastGood.clear();
                    s_lastGood[id] = d;
                } else if (ObjectHold::LmKeepLastGood()) {
                    if (auto lg = s_lastGood.find(id); lg != s_lastGood.end()) {

                        std::string    triedName = d.watchName;
                        std::uintptr_t triedPart = d.watchPart;
                        d = lg->second;
                        if (!triedPart && !d.meshName.empty()) {
                            if (auto* r3T = actor ? actor->Get3D() : nullptr) {
                                if (auto* oT = r3T->GetObjectByName(RE::BSFixedString(d.meshName.c_str()))) {
                                    if (auto* gT = oT->AsGeometry()) {
                                        auto* siT = gT->GetGeometryRuntimeData().skinInstance.get();
                                        triedPart = reinterpret_cast<std::uintptr_t>(siT ? siT->skinPartition.get() : nullptr);
                                        triedName = d.meshName;
                                    }
                                }
                            }
                        }
                        if (triedPart) { d.watchName = triedName; d.watchPart = triedPart; }
                        logger::info("BodyScale {:08X} no body could be measured on her now ({} of {} landmarks on the best visible shape) -> "
                                     "keeping her LAST GOOD measurement of '{}' (lmKeepLastGood 1) - a failed read never drops her to the "
                                     "neutral body; watching '{}' 0x{:X} from here (re-measured only when that skin changes again)",
                                     id, nAcc, kNumUvLandmarks, lg->second.meshName, d.watchName, d.watchPart);
                    }
                }
            }
        }
        d.latched = true;
        s_regionRatio[id] = d;

        if (d.measOk) {
            SkinSig now;
            now.part = d.meshPart; now.mesh = d.meshName;
            for (int j = 0; j < kNumUvLandmarks; ++j) {
                now.ok[j] = d.lmOk[j];
                std::memcpy(now.lm[j], d.lmPos[j], sizeof(now.lm[j]));
            }
            auto sit = s_skinSig.find(id);
            bool same = sit != s_skinSig.end() && sit->second.part == now.part && sit->second.mesh == now.mesh;
            for (int j = 0; same && j < kNumUvLandmarks; ++j) {
                same = (sit->second.ok[j] == now.ok[j]);
                for (int c = 0; same && now.ok[j] && c < 3; ++c)
                    same = std::fabs(sit->second.lm[j][c] - now.lm[j][c]) < 0.02f;
            }
            s_skinSig[id] = now;
            if (!same) PpbBreast::Softbody::NoteBodyChanged(id);
            else logger::info("HSB SAME {:08X}: ReShape re-measured the SAME skin ('{}') - Havok breast kept, not rebuilt",
                              id, d.meshName);
        }

        O3KeepFullRead(actor, id, o3, defined, d);

        static constexpr const char* kRegName[BodyScale::kRegionCount] =
            { "chest", "breasts", "belly", "waist", "butt", "thighs", "upperArms", "head" };
        logger::info("BodyScale {:08X} LATCHED skee={} morphNet[chest={:.2f} breasts={:.2f} belly={:.2f} waist={:.2f} "
                     "butt={:.2f} thighs={:.2f} arms={:.2f}] head(src={} raw={:.2f} ref={:.2f})",
                     id, Interop::HasSkee() ? "yes" : "no",
                     d.net[0], d.net[1], d.net[2], d.net[3], d.net[4], d.net[5], d.net[6],
                     d.headSrc, d.headRaw, d.headRef);
        // 2026-07-18b (the Lydia all-zero lesson): surface every real-valued OBody slider no table
        // knows — the exact list needed to extend the vocabulary when a preset reads blind.
        {
            char unm[420];
            const int nUnm = Interop::CollectUnmappedObodyMorphs(actor, unm, sizeof(unm));
            if (nUnm > 0)
                logger::info("BodyScale {:08X} UNMAPPED OBody sliders ({}): {}", id, nUnm, unm);
        }
        for (int reg = 0; reg < BodyScale::kRegionCount; ++reg) {
            // representative slot per region for the ratio readout (child 0, breasts uses child 11)
            int slot, child = 0;
            switch (reg) {
                case BodyScale::kChest: slot = 6; break;   case BodyScale::kBreasts: slot = 6; child = 11; break;
                // 2026-07-18 review: representatives track the SWAPPED wiring (waist=spine0, belly=spine1)
                case BodyScale::kBelly: slot = 5; break;   case BodyScale::kWaist:  slot = 4; break;
                case BodyScale::kButt:  continue;          // translation-driven — no radius line (see below)
                case BodyScale::kThighs: slot = 8; break;
                case BodyScale::kUpperArms: slot = 2; break; default: slot = 3; break;   // head
            }
            const float ratio = BodyScaleRegionRatio(actor, slot, child);
            if (std::fabs(ratio - 1.f) > 0.001f)
                logger::info("BodyScale {:08X}   region={} ratio={:.3f} (factor={:.2f})",
                             id, kRegName[reg], ratio, ObjectHold::BodyScaleRegionFactor(reg));
        }
        // ── 2026-07-23: the SLIDER 'fallback-shift' readout was DELETED with the path it
        // described. It reported a shift computed from OBody nets and labelled it
        // '(inactive)' based on a flag that did not govern the apply path — so it stated
        // the opposite of the truth for a whole session. A diagnostic for a code path
        // that no longer exists is worse than no diagnostic: see LMDRIVE / LMBUTT.

    }

    // ── SCULPT GATE (2026-07-17, user directive after the Argonian head dial visibly moved
    // Lydia's and the Khajiit's finished heads): when PPB_skeletons.txt declares
    // `sculpt <skeleton filename>`, GLOBAL cap* knobs apply ONLY to actors whose race FEMALE
    // skeleton is that NIF. Different skeleton = different finished geometry — a dial session
    // must never move baked work on other races. npcCap per-NPC overrides are exempt (targeted
    // by design). No sculpt line = legacy global knobs (normal body-tuning play).
    static bool SculptAllows(RE::Actor* actor) {
        const char* tgt = ObjectHold::SculptTarget();
        if (!*tgt) return true;                          // gate off -> legacy
        auto* race = actor ? actor->GetRace() : nullptr;
        if (!race) return false;
        // ★ 2026-08-18: read the ACTOR'S OWN-SEX skeleton, not always kFemale — otherwise a
        // `sculpt skeleton.nif` (the male) never matches a male actor (his female-slot path is a
        // different file), and the whole point of scoping the dial to the male is lost. Same
        // sex-hardcoding class fixed in IsBeastSkeletonActor.
        const char* mdl = SkeletonModelForActor(actor, race);
        if (!mdl || !*mdl) return false;
        const char* base = mdl;                          // basename of the race's skeleton path
        for (const char* p = mdl; *p; ++p)
            if (*p == '\\' || *p == '/') base = p + 1;
        return _stricmp(base, tgt) == 0;
    }
    // Slot-SCOPED variant (review 2026-07-17 MEDIUM): `sculpt <nif> head` gates ONLY that slot —
    // non-target actors keep their normal knob dressing (arc re-scale + body-shape ratios) on
    // every OTHER slot, instead of reverting to bare NIF state on their next ragdoll rebuild.
    // A slot-less sculpt line still gates every slot (documented big hammer).
    static bool SculptAllowsSlot(RE::Actor* actor, int slot) {
        if (!*ObjectHold::SculptTarget()) return true;    // gate off
        const int ss = ObjectHold::SculptTargetSlot();
        if (ss >= 0 && ss != slot) return true;           // slot outside the sculpt scope
        return SculptAllows(actor);
    }

    static bool KnobsReachActor(RE::Actor* actor) {
        if (!*ObjectHold::SculptTarget()) return false;
        if (PpbApi::IsChildActor(actor)) return false;
        return SculptAllows(actor);
    }
    static bool KnobsReachSlot(RE::Actor* actor, int slot) {
        if (!*ObjectHold::SculptTarget()) return false;
        if (PpbApi::IsChildActor(actor)) return false;
        const int ss = ObjectHold::SculptTargetSlot();
        if (ss >= 0 && ss != slot) return false;
        return SculptAllowsSlot(actor, slot);
    }

    static std::unordered_map<std::uint32_t, std::size_t> s_knobGateSaid;
    static void KnobGateReceipt(RE::Actor* actor, std::uint32_t id)
    {
        const char* tgt = ObjectHold::SculptTarget();
        std::string st;
        if (!*tgt) {
            st = "OFF (no sculpt gate)";
        } else if (PpbApi::IsChildActor(actor)) {
            st = "OFF (a child - the knob bank is the adult dial, never hers)";
        } else if (SculptAllows(actor)) {
            const int ss = ObjectHold::SculptTargetSlot();
            st = (ss >= 0 && ss < 12) ? fmt::format("ON (sculpt skeleton '{}', {} slot only)", tgt, kSlotName[ss])
                                      : fmt::format("ON (sculpt skeleton '{}')", tgt);
        } else {
            auto*       race = actor ? actor->GetRace() : nullptr;
            const char* mdl  = race ? SkeletonModelForActor(actor, race) : nullptr;
            const char* bn   = (mdl && *mdl) ? mdl : "<none>";
            for (const char* p = bn; *p; ++p)
                if (*p == '\\' || *p == '/') bn = p + 1;
            st = fmt::format("OFF (the sculpt gate names '{}'; her skeleton is '{}')", tgt, bn);
        }
        const std::size_t h = std::hash<std::string>{}(st);
        if (s_knobGateSaid.size() > 4096) s_knobGateSaid.clear();
        auto [it, fresh] = s_knobGateSaid.try_emplace(id, h);
        if (!fresh && it->second == h) return;
        it->second = h;
        logger::info("CAPFIX {:08X} knobs: {}", id, st);
    }

    namespace {
        thread_local int                t_npcClone = 0, t_level = 0, t_cap = 0, t_list = 0, t_ds = 0;
        thread_local RE::TESObjectREFR* t_ref = nullptr;
        thread_local RE::TESNPC*        t_npc = nullptr;

        using Clone4AFn  = RE::NiAVObject* (*)(RE::TESNPC*, RE::TESObjectREFR*);
        using Clone40Fn  = RE::NiAVObject* (*)(RE::TESNPC*, RE::TESObjectREFR*, bool);
        using MayShareFn = bool (*)(RE::bhkShape*, RE::NiCloningProcess*, std::uintptr_t, std::uintptr_t);
        using NiCloneFn  = RE::NiObject* (*)(RE::NiObject*, RE::NiCloningProcess*, std::uintptr_t, std::uintptr_t);
        Clone4AFn  s_ps4A    = nullptr;
        Clone40Fn  s_ps40    = nullptr;
        MayShareFn s_psCapFn = nullptr;
        MayShareFn s_psLstFn = nullptr;
        NiCloneFn  s_psClone = nullptr;

        std::atomic<std::uint64_t> s_psClones{ 0 }, s_psCapNo{ 0 }, s_psListNo{ 0 }, s_psDs{ 0 }, s_psPlayer{ 0 };

        std::mutex s_censusMx;
        std::unordered_map<std::uint64_t, const void*>                                    s_censusSlot;
        std::unordered_map<std::uint32_t, const void*>                                    s_censusC15;
        std::unordered_map<const void*, std::unordered_map<std::uint32_t, std::string>>   s_censusHolders;
        std::unordered_map<std::uint32_t, unsigned>                                       s_censusGen;
        struct CensusClone { std::uint32_t n{ 0 }; int cap{ 0 }, lst{ 0 }; };
        std::unordered_map<std::uint32_t, CensusClone>                                    s_censusClone;
        inline std::uint64_t CensusKey(std::uint32_t a_id, int a_slot) { return (static_cast<std::uint64_t>(a_id) << 8) | static_cast<std::uint64_t>(a_slot & 0xFF); }

        void CensusLeaveLocked(std::uint32_t a_id, const void* a_old)
        {
            if (!a_old) return;
            if (auto h = s_censusHolders.find(a_old); h != s_censusHolders.end()) {
                h->second.erase(a_id);
                if (h->second.empty()) s_censusHolders.erase(h);
            }
        }

        struct NpcCloneScope {
            bool outer{ false };
            NpcCloneScope(RE::TESNPC* a_npc, RE::TESObjectREFR* a_ref)
            {
                if (t_npcClone++ == 0) {
                    outer   = true;
                    t_level = ObjectHold::PrivateShapesLevel();
                    t_ref   = a_ref;
                    t_npc   = a_npc;
                    t_cap = t_list = t_ds = 0;
                }
            }
            ~NpcCloneScope() { --t_npcClone; }
            NpcCloneScope(const NpcCloneScope&)            = delete;
            NpcCloneScope& operator=(const NpcCloneScope&) = delete;
        };

        bool PsPassThrough(RE::TESObjectREFR* a_ref)
        {
            if (t_npcClone > 0) return false;
            const int lv = ObjectHold::PrivateShapesLevel();
            if (lv == 0) return true;
            if (lv < 2 && a_ref && a_ref->IsPlayerRef()) {
                s_psPlayer.fetch_add(1, std::memory_order_relaxed);
                return true;
            }
            return false;
        }

        void PsOuterDone()
        {
            s_psClones.fetch_add(1, std::memory_order_relaxed);
            const int cap = t_cap, lst = t_list;
            if (cap) s_psCapNo.fetch_add(static_cast<std::uint64_t>(cap), std::memory_order_relaxed);
            if (lst) s_psListNo.fetch_add(static_cast<std::uint64_t>(lst), std::memory_order_relaxed);
            if (t_ds) s_psDs.fetch_add(static_cast<std::uint64_t>(t_ds), std::memory_order_relaxed);
            const std::uint32_t id = t_ref ? t_ref->GetFormID() : 0;
            if (id && ObjectHold::ShapeCensusOn()) {

                std::scoped_lock lk(s_censusMx);
                for (int s = 0; s < 12; ++s) {
                    auto it = s_censusSlot.find(CensusKey(id, s));
                    if (it == s_censusSlot.end()) continue;
                    CensusLeaveLocked(id, it->second);
                    s_censusSlot.erase(it);
                }
                s_censusC15.erase(id);
                auto& c = s_censusClone[id];
                ++c.n;
                c.cap = cap;
                c.lst = lst;
            }
            if (cap + lst > 0) {
                const char* nm = t_npc ? t_npc->GetName() : nullptr;
                logger::info("PRIVATE SHAPES {:08X} '{}': her ragdoll shapes are her own - {} capsule + {} list share answer(s) forced NO at load (engine "
                             "copies, before any world) | GetScale {:.4f}",
                             id, nm ? nm : "", cap, lst, t_ref ? t_ref->GetScale() : 0.f);
            }
        }
        RE::NiAVObject* PsThunk4A(RE::TESNPC* a_this, RE::TESObjectREFR* a_ref)
        {
            if (PsPassThrough(a_ref)) return s_ps4A(a_this, a_ref);
            NpcCloneScope   sc(a_this, a_ref);
            RE::NiAVObject* r = s_ps4A(a_this, a_ref);
            if (sc.outer) PsOuterDone();
            return r;
        }
        RE::NiAVObject* PsThunk40(RE::TESNPC* a_this, RE::TESObjectREFR* a_ref, bool a_arg3)
        {
            if (PsPassThrough(a_ref)) return s_ps40(a_this, a_ref, a_arg3);
            NpcCloneScope   sc(a_this, a_ref);
            RE::NiAVObject* r = s_ps40(a_this, a_ref, a_arg3);
            if (sc.outer) PsOuterDone();
            return r;
        }

        bool PsMayShareCap(RE::bhkShape* a_this, RE::NiCloningProcess* a_cp, std::uintptr_t a_3, std::uintptr_t a_4)
        {
            if (t_npcClone > 0 && t_level >= 1) {
                ++t_cap;
                return false;
            }
            return s_psCapFn(a_this, a_cp, a_3, a_4);
        }
        bool PsMayShareList(RE::bhkShape* a_this, RE::NiCloningProcess* a_cp, std::uintptr_t a_3, std::uintptr_t a_4)
        {
            if (t_npcClone > 0 && t_level >= 1) {
                ++t_list;
                return false;
            }
            return s_psLstFn(a_this, a_cp, a_3, a_4);
        }

        RE::NiObject* PsCloneThunk(RE::NiObject* a_t, RE::NiCloningProcess* a_cp, std::uintptr_t a_3, std::uintptr_t a_4)
        {
            if (t_npcClone > 0 && ObjectHold::CloneScaleFixOn() && a_t && a_cp) {
                if (auto* av = a_t->AsNode()) {
                    const float ts = av->local.scale, sx = a_cp->scale.x;
                    if (ts != 1.f && sx != 1.f && std::fabs(ts - sx) > 1e-4f) {
                        char kt[32], kx[32];
                        std::snprintf(kt, sizeof kt, "%.2f", static_cast<double>(ts));
                        std::snprintf(kx, sizeof kx, "%.2f", static_cast<double>(sx));
                        if (std::strcmp(kt, kx) == 0) {
                            const RE::NiPoint3 saved = a_cp->scale;
                            a_cp->scale.x /= ts;
                            a_cp->scale.y /= ts;
                            a_cp->scale.z /= ts;
                            const float    used = a_cp->scale.x;
                            RE::NiObject*  r    = s_psClone(a_t, a_cp, a_3, a_4);
                            a_cp->scale         = saved;
                            ++t_ds;
                            const char* nm = t_npc ? t_npc->GetName() : nullptr;
                            logger::info("CLONESCALE {:08X} '{}': GetScale {:.4f}, the '.{}' master was made at {:.4f} -> the engine would build her x{:.4f}; "
                                         "cloned at x{:.5f} instead",
                                         t_ref ? t_ref->GetFormID() : 0u, nm ? nm : "", sx, kx, ts, ts * sx, used);
                            return r;
                        }
                    }
                }
            }
            return s_psClone(a_t, a_cp, a_3, a_4);
        }
        std::string PsAt(std::uintptr_t a_v, std::uintptr_t a_base)
        {
            return a_v >= a_base ? fmt::format("module+0x{:X}", a_v - a_base) : fmt::format("0x{:X} (outside the module)", a_v);
        }
    }

    void PrivateShapesInstall()
    {
        static bool s_done = false;
        if (s_done) return;
        s_done = true;
        const std::uintptr_t base = REL::Module::get().base();

        REL::Relocation<std::uintptr_t> vtNpc{ RE::VTABLE_TESNPC[0] }, vtCap{ RE::VTABLE_bhkCapsuleShape[0] }, vtLst{ RE::VTABLE_bhkListShape[0] };
        struct Entry { const char* what; REL::Relocation<std::uintptr_t>* vt; std::size_t slot; std::uintptr_t expect; std::uintptr_t hook; };
        Entry e[4] = {
            { "TESNPC 0x40 (Clone3D(ref, bool))", &vtNpc, 0x40, base + 0x233740, reinterpret_cast<std::uintptr_t>(&PsThunk40) },
            { "TESNPC 0x4A (Clone3D(ref))", &vtNpc, 0x4A, base + 0x372540, reinterpret_cast<std::uintptr_t>(&PsThunk4A) },
            { "bhkCapsuleShape 0x35 (the share test)", &vtCap, 0x35, base + 0xE30EE0, reinterpret_cast<std::uintptr_t>(&PsMayShareCap) },
            { "bhkListShape 0x35 (the share test)", &vtLst, 0x35, base + 0xE60B80, reinterpret_cast<std::uintptr_t>(&PsMayShareList) },
        };
        std::uintptr_t cur[4]{};
        int            bad = -1;
        for (int i = 0; i < 4; ++i) {
            cur[i] = *reinterpret_cast<const std::uintptr_t*>(e[i].vt->address() + sizeof(void*) * e[i].slot);
            if (bad < 0 && cur[i] != e[i].expect) bad = i;
        }
        if (bad >= 0) {
            logger::warn("PRIVATE SHAPES: NOT INSTALLED - {} holds {}, expected module+0x{:X} (another plugin, or not SkyrimVR 1.4.15) - the engine's own "
                         "shape sharing stays",
                         e[bad].what, PsAt(cur[bad], base), e[bad].expect - base);
        } else {

            s_ps40    = reinterpret_cast<Clone40Fn>(cur[0]);
            s_ps4A    = reinterpret_cast<Clone4AFn>(cur[1]);
            s_psCapFn = reinterpret_cast<MayShareFn>(cur[2]);
            s_psLstFn = reinterpret_cast<MayShareFn>(cur[3]);
            bool same = true;
            for (int i = 0; i < 4; ++i) {
                const std::uintptr_t prev = e[i].vt->write_vfunc(e[i].slot, e[i].hook);
                same = same && prev == cur[i];
                if (prev != cur[i])
                    logger::warn("PRIVATE SHAPES: {} changed between its read and its write ({} -> {}) - the forward goes to what was READ",
                                 e[i].what, PsAt(cur[i], base), PsAt(prev, base));
            }
            logger::info("PRIVATE SHAPES: INSTALLED - TESNPC 0x40 / 0x4A, bhkCapsuleShape / bhkListShape 0x35 (each held the game's own function{}) | "
                         "privateShapes {} now (0 = straight through; read at each NPC clone)",
                         same ? "" : "; see the line above", ObjectHold::PrivateShapesLevel());
        }

        {
            const std::uintptr_t     site    = base + 0x233A08;
            const auto*              p       = reinterpret_cast<const std::uint8_t*>(site);
            static const std::uint8_t kWant[5] = { 0xE8, 0xD3, 0x3E, 0xA6, 0x00 };
            if (std::memcmp(p, kWant, sizeof kWant) != 0) {
                logger::warn("CLONESCALE: NOT INSTALLED (bytes {:02X} {:02X} {:02X} {:02X} {:02X} at module+0x233A08, expected E8 D3 3E A6 00) - the engine's "
                             "own clone scale stays",
                             p[0], p[1], p[2], p[3], p[4]);
            } else {
                std::int32_t rel = 0;
                std::memcpy(&rel, p + 1, sizeof rel);
                const std::uintptr_t target = site + 5 + static_cast<std::intptr_t>(rel);
                s_psClone = reinterpret_cast<NiCloneFn>(target);
                SKSE::AllocTrampoline(14);
                auto&                tr   = SKSE::GetTrampoline();
                const std::uintptr_t prev = tr.write_call<5>(site, reinterpret_cast<std::uintptr_t>(&PsCloneThunk));
                logger::info("CLONESCALE: INSTALLED at module+0x233A08 -> {} {}| cloneScaleFix {} now (acts only inside privateShapes' NPC-clone scope)",
                             PsAt(target, base), prev == target ? "" : fmt::format("(!! the patch returned {}) ", PsAt(prev, base)),
                             ObjectHold::CloneScaleFixOn() ? 1 : 0);
            }
        }
    }

    void ShapeCensusNote(std::uint32_t id, int slot, const void* list, const void* c15, const char* name)
    {
        if (!ObjectHold::ShapeCensusOn() || !id || !list || slot < 0 || slot >= 12) return;
        std::string nm = name ? name : "";
        std::scoped_lock lk(s_censusMx);
        const void*& cur = s_censusSlot[CensusKey(id, slot)];
        if (cur != list) {
            CensusLeaveLocked(id, cur);
            cur = list;
        }
        s_censusHolders[list][id] = std::move(nm);
        if (slot == 3) s_censusC15[id] = c15;
    }

    void ShapeCensusLine(RE::Actor* actor, unsigned gen)
    {
        if (!ObjectHold::ShapeCensusOn() || !actor) return;
        const std::uint32_t id  = actor->GetFormID();
        const char*         nm0 = actor->GetDisplayFullName();
        static constexpr int kShown[4] = { 3, 6, 4, 11 };
        const void*          p[4]{};
        const void*          c15 = nullptr;
        struct Other { std::uint32_t id; std::string name; unsigned gen; const void* list; int slot; const char* why; };
        std::vector<Other> others;
        int                noted = 0;
        CensusClone        cl{};
        bool               haveCl = false;
        {
            std::scoped_lock lk(s_censusMx);
            s_censusGen[id] = gen;
            for (int i = 0; i < 4; ++i)
                if (auto it = s_censusSlot.find(CensusKey(id, kShown[i])); it != s_censusSlot.end()) p[i] = it->second;
            if (auto it = s_censusC15.find(id); it != s_censusC15.end()) c15 = it->second;
            for (int s = 0; s < 12; ++s) {
                auto it = s_censusSlot.find(CensusKey(id, s));
                if (it == s_censusSlot.end()) continue;
                ++noted;
                auto h = s_censusHolders.find(it->second);
                if (h == s_censusHolders.end()) continue;
                for (const auto& [oid, oname] : h->second) {
                    if (oid == id) continue;
                    bool have = false;
                    for (const auto& o : others) have = have || o.id == oid;
                    if (have) continue;
                    const auto g     = s_censusGen.find(oid);
                    int        oslot = -1;
                    for (int s2 = 0; s2 < 12 && oslot < 0; ++s2)
                        if (auto o = s_censusSlot.find(CensusKey(oid, s2)); o != s_censusSlot.end() && o->second == it->second) oslot = s2;
                    others.push_back({ oid, oname, g != s_censusGen.end() ? g->second : 0u, it->second, oslot, nullptr });
                }
            }
            if (auto it = s_censusClone.find(id); it != s_censusClone.end()) {
                cl     = it->second;
                haveCl = true;
            }
        }

        std::vector<Other> stale;
        for (size_t i = 0; i < others.size();) {
            Other& o = others[i];
            auto*  a = RE::TESForm::LookupByID<RE::Actor>(o.id);
            if (!a || !a->Get3D())
                o.why = "not loaded";
            if (o.why) {
                stale.push_back(std::move(o));
                others.erase(others.begin() + static_cast<std::ptrdiff_t>(i));
            } else
                ++i;
        }
        std::string t = fmt::format("SHAPES {:08X} '{}' gen {}: head 0x{:X} (C15 0x{:X}), spine2 0x{:X}, spine0 0x{:X}, com 0x{:X}", id, nm0 ? nm0 : "", gen,
                                    reinterpret_cast<std::uintptr_t>(p[0]), reinterpret_cast<std::uintptr_t>(c15), reinterpret_cast<std::uintptr_t>(p[1]),
                                    reinterpret_cast<std::uintptr_t>(p[2]), reinterpret_cast<std::uintptr_t>(p[3]));
        if (!noted)
            t += " | no list shape noted for her";
        else if (others.empty())
            t += " | PRIVATE";
        else {
            t += " | SHARED with ";
            for (size_t i = 0; i < others.size(); ++i)
                t += fmt::format("{}{:08X} '{}' ({})", i ? ", " : "", others[i].id, others[i].name,
                                 others[i].gen ? fmt::format("dressed gen {}", others[i].gen) : std::string("never dressed by CapFix"));
            t += " - whoever is dressed last decides all of them";
        }
        if (!stale.empty()) {
            t += " | stale, not counted:";
            for (size_t i = 0; i < stale.size(); ++i) t += fmt::format("{} {:08X} '{}' ({})", i ? "," : "", stale[i].id, stale[i].name, stale[i].why);
        }
        t += fmt::format(" | since load: {} NPC clone(s) in scope, {} capsule / {} list answers forced NO, {} double-scale fixed, {} player skip(s)",
                         s_psClones.load(std::memory_order_relaxed), s_psCapNo.load(std::memory_order_relaxed), s_psListNo.load(std::memory_order_relaxed),
                         s_psDs.load(std::memory_order_relaxed), s_psPlayer.load(std::memory_order_relaxed));
        t += haveCl ? fmt::format(" | her 3D: {} clone(s) in scope since load (the last: {} capsule / {} list answers forced NO)", cl.n, cl.cap, cl.lst)
                    : std::string(" | her 3D: no clone of hers seen in the private-shapes scope since load");
        logger::info("{}", t);
    }

    static void ShapeCensusClearAll()
    {
        {
            std::scoped_lock lk(s_censusMx);
            s_censusSlot.clear();
            s_censusC15.clear();
            s_censusHolders.clear();
            s_censusGen.clear();
            s_censusClone.clear();
        }
        s_psClones.store(0, std::memory_order_relaxed);
        s_psCapNo.store(0, std::memory_order_relaxed);
        s_psListNo.store(0, std::memory_order_relaxed);
        s_psDs.store(0, std::memory_order_relaxed);
        s_psPlayer.store(0, std::memory_order_relaxed);
    }

    struct HeadBase { float base[7]; float last[7]; };
    struct BakedBase { float base[7]; float last[7]; float build = 0.f; };
    static std::unordered_map<const void*, HeadBase>      s_headBase;
    static std::unordered_map<const void*, BakedBase>     s_bakedBase;
    static std::unordered_map<std::uint64_t, const void*> s_capKey;
    static std::unordered_map<const void*, std::uint32_t> s_capRefs;
    static void CapBaseHold(std::uint32_t a_id, int a_slot, int a_child, const void* a_cap)
    {
        const std::uint64_t k  = (static_cast<std::uint64_t>(a_id) << 16) | (static_cast<std::uint64_t>(a_slot & 0xFF) << 8) | static_cast<std::uint64_t>(a_child & 0xFF);
        auto                it = s_capKey.find(k);
        if (it != s_capKey.end() && it->second == a_cap) return;
        if (it != s_capKey.end()) {
            const void* old = it->second;
            if (auto r = s_capRefs.find(old); r != s_capRefs.end() && --r->second == 0) {
                s_capRefs.erase(r);
                s_headBase.erase(old);
                s_bakedBase.erase(old);
            }
            it->second = a_cap;
        } else
            s_capKey.emplace(k, a_cap);
        ++s_capRefs[a_cap];
    }

    static constexpr float kHeadNodeInRtBodyU[3] = { 0.007f, -0.276f, 3.381f };

    static float EngineBuildScaleOf(RE::Actor* actor)
    {
        const float s = actor ? actor->GetScale() : 1.f;
        return (s > 0.05f && s < 20.f) ? s : 1.f;
    }

    static bool Wp4BreastColliderRole(CapsuleDescriptor::Role a_r)
    {
        using R = CapsuleDescriptor::Role;
        return a_r == R::BreastColliderUpperR || a_r == R::BreastColliderUpperL || a_r == R::BreastColliderMiddleR ||
               a_r == R::BreastColliderMiddleL || a_r == R::BreastColliderLowerR || a_r == R::BreastColliderLowerL;
    }
    static bool Wp4ButtColliderRole(CapsuleDescriptor::Role a_r)
    {
        using R = CapsuleDescriptor::Role;
        return a_r == R::ButtColliderUpperR || a_r == R::ButtColliderUpperL || a_r == R::ButtColliderMiddleR ||
               a_r == R::ButtColliderMiddleL || a_r == R::ButtColliderLowerR || a_r == R::ButtColliderLowerL;
    }

    static void Wp4ScaleShape(RE::Actor* actor, int slot, int reg, bool freeCap, float es, float a[3], float b[3], float* r)
    {
        float q = 1.f;
        if (actor && reg >= 0 && reg != BodyScale::kBreasts && reg != BodyScale::kButt) {
            auto  it = s_regionRatio.find(actor->GetFormID());
            float uq = 1.f;
            if (it != s_regionRatio.end() && it->second.latched && UvRegionRatio(it->second, reg, &uq))
                q = uq;
        }
        const float rb = actor ? ObjectHold::RaceBiasOf(actor->GetRace()) : 1.f;
        float qEnd = 1.f;
        if (!freeCap && q != 1.f) {
            static constexpr bool kLongBone[12] = { false, true, true, false, false, false,
                                                    false, false, true, true, false, false };
            if (slot >= 0 && slot < 12 && !kLongBone[slot]) qEnd = q;
        }
        a[0] *= es * qEnd * rb; a[1] *= es * qEnd * rb; a[2] *= es;
        b[0] *= es * qEnd * rb; b[1] *= es * qEnd * rb; b[2] *= es;
        *r   *= es * q * rb;
    }

    static constexpr float kComSpine0AxisY = -5.2399f;

    static void Wp4ScaleShapeAbout(RE::Actor* actor, int slot, int reg, bool freeCap, float es, float cx, float cy, float a[3], float b[3], float* r)
    {
        float q = 1.f;
        if (actor && reg >= 0 && reg != BodyScale::kBreasts && reg != BodyScale::kButt) {
            auto  it = s_regionRatio.find(actor->GetFormID());
            float uq = 1.f;
            if (it != s_regionRatio.end() && it->second.latched && UvRegionRatio(it->second, reg, &uq))
                q = uq;
        }
        const float rb = actor ? ObjectHold::RaceBiasOf(actor->GetRace()) : 1.f;
        float qEnd = 1.f;
        if (!freeCap && q != 1.f) {
            static constexpr bool kLongBone[12] = { false, true, true, false, false, false,
                                                    false, false, true, true, false, false };
            if (slot >= 0 && slot < 12 && !kLongBone[slot]) qEnd = q;
        }
        const float k = es * qEnd * rb;
        a[0] = es * cx + (a[0] - cx) * k; a[1] = es * cy + (a[1] - cy) * k; a[2] *= es;
        b[0] = es * cx + (b[0] - cx) * k; b[1] = es * cy + (b[1] - cy) * k; b[2] *= es;
        *r   *= es * q * rb;
    }

    static int Wp4ComRole(CapsuleDescriptor::Role a_r)
    {
        using R = CapsuleDescriptor::Role;
        if (a_r == R::BellyLower || a_r == R::PubicMound || a_r == R::HipFrontR || a_r == R::HipFrontL || a_r == R::GroinUpperR ||
            a_r == R::GroinUpperL || a_r == R::GroinR || a_r == R::GroinL || a_r == R::PubicArea)
            return 1;
        return (a_r == R::HipR || a_r == R::HipL || a_r == R::PelvisMain) ? 2 : 0;
    }

    static bool Wp4ComRiderRole(CapsuleDescriptor::Role a_r)
    {
        using R = CapsuleDescriptor::Role;
        return a_r == R::GroinCreaseR || a_r == R::GroinCreaseL || a_r == R::ClitoralHood;
    }

    static float Wp4RegionQ(RE::Actor* actor, int reg)
    {
        float q = 1.f;
        if (actor && reg >= 0 && reg != BodyScale::kBreasts && reg != BodyScale::kButt) {
            auto  it = s_regionRatio.find(actor->GetFormID());
            float uq = 1.f;
            if (it != s_regionRatio.end() && it->second.latched && UvRegionRatio(it->second, reg, &uq))
                q = uq;
        }
        return q;
    }

    static void Wp4SpineReShape(RE::Actor* actor, int slot, int reg, bool freeCap, float es, float a[3], float b[3], float* r)
    {
        if (freeCap) {
            Wp4ScaleShapeAbout(actor, slot, reg, freeCap, es, 0.f, kComSpine0AxisY, a, b, r);
            return;
        }
        const float q  = Wp4RegionQ(actor, reg);
        const float rb = actor ? ObjectHold::RaceBiasOf(actor->GetRace()) : 1.f;
        const float ys = kComSpine0AxisY;
        const auto  phi = [q](float d) { return d > 0.f ? d * q : d; };
        float* e[2] = { a, b };
        float  F[2], K[2];
        float  rp = 1e30f;
        for (int i = 0; i < 2; ++i) {
            F[i] = e[i][1] + *r - ys;
            K[i] = e[i][1] - *r - ys;
            rp   = (std::min)(rp, 0.5f * (phi(F[i]) - phi(K[i])));
        }
        if (!(rp > 0.f) || !std::isfinite(rp)) rp = *r;
        for (int i = 0; i < 2; ++i) {
            const float x0 = e[i][0];
            float       x1 = x0;
            if (std::fabs(x0) >= 0.01f) {
                x1 = x0 + (x0 > 0.f ? 1.f : -1.f) * (*r - rp);
                if (x1 * x0 < 0.f) x1 = 0.f;
            }
            const float y1 = ys + phi(F[i]) - rp;
            e[i][0] = es * rb * x1;
            e[i][1] = es * (ys + (y1 - ys) * rb);
            e[i][2] *= es;
        }
        *r = es * rb * rp;
    }

    static void Wp4ComRide(RE::Actor* actor, int a_mode, float a[3], float b[3], float r)
    {
        const float q  = Wp4RegionQ(actor, BodyScale::kWaist);
        const float ys = kComSpine0AxisY;
        if (q == 1.f) return;
        float* e[2] = { a, b };
        for (int i = 0; i < 2; ++i) {
            const float F = e[i][1] + r - ys;
            if (a_mode == 2) {
                if (F > 0.f) e[i][1] += F * (q - 1.f);
            } else {
                e[i][0] += e[i][0] * (q - 1.f);
                e[i][1] += F * (q - 1.f);
            }
        }
    }

    namespace RingNeut {
#include "RingSideNeutral.inc"
    }
    struct RingEnds {
        float qs[2]{ 1.f, 1.f }, bd[2]{ 0.f, 0.f }, hh[2]{ 0.f, 0.f }, hn[2]{ 0.f, 0.f }, z[2]{ 0.f, 0.f };
        bool  sideRead[2]{ false, false }, backRead[2]{ false, false };
    };

    static void RingSideEnds(const RegionData& rd, int rs, int reg, const float a[3], const float b[3], bool wantSides, bool wantBack, RingEnds& e)
    {
        const float gain = ObjectHold::LmRegionGain(reg);
        const float lo = ObjectHold::LmClampLo(), hi = ObjectHold::LmClampHi();
        const float str = rd.neutSculpt ? ObjectHold::LmRegionStrength(reg) : ObjectHold::LmRegionStrengthLegacy(reg);
        for (int i = 0; i < 2; ++i) {
            const float* p = i ? b : a;
            float        m[3];
            BodyDiskCore::RingToBind(BodyDiskCore::kRingRt[rs], p, m);
            e.z[i] = m[2];
            if (wantSides && std::fabs(p[0]) >= 0.01f && gain >= 0.001f) {
                e.hh[i] = BodyDiskCore::RingHalfWidth(rd.ringProf->h[m[0] < 0.f ? 0 : 1], m[2]);
                e.hn[i] = BodyDiskCore::RingHalfWidth(RingNeut::kRingNeutSide, m[2]);
                if (e.hh[i] > 0.f && e.hn[i] > 0.f) {
                    float q = 1.f + (e.hh[i] / e.hn[i] - 1.f) * gain;
                    if (q < lo) q = lo; else if (q > hi) q = hi;
                    e.qs[i]       = q * str;
                    e.sideRead[i] = true;
                }
            }
            if (wantBack) {
                const float bh = BodyDiskCore::RingBackAt(rd.ringProf->back, m[2]), bn = BodyDiskCore::RingBackAt(RingNeut::kRingNeutBack, m[2]);
                if (std::isfinite(bh) && std::isfinite(bn)) {
                    e.bd[i]       = bh - bn;
                    e.backRead[i] = true;
                }
            }
        }
    }

    struct RingFitNote {
        bool        any{ false }, backAny{ false };
        int         read{ 0 }, held{ 0 };
        float       q{ 1.f }, lo{ 9.f }, hi{ -9.f }, blo{ 9.f }, bhi{ -9.f };
        std::string caps;
    };
    static RingFitNote* t_ringFit = nullptr;

    static void Wp4RingReShape(RE::Actor* actor, int slot, int reg, float es, float ys, int rs, const RegionData* rd, bool wantSides, bool wantBack,
                               float a[3], float b[3], float* r, const char* label)
    {
        const float q    = Wp4RegionQ(actor, reg);
        const float rb   = actor ? ObjectHold::RaceBiasOf(actor->GetRace()) : 1.f;
        const bool  prof = rd && rd->ringProf && !rd->male && rd->neutSculpt && !rd->kidInert;
        RingEnds    e;
        if (prof && (wantSides || wantBack)) RingSideEnds(*rd, rs, reg, a, b, wantSides, wantBack, e);
        const bool moved = e.qs[0] != 1.f || e.qs[1] != 1.f || e.bd[0] != 0.f || e.bd[1] != 0.f;
        if (t_ringFit && label) {
            RingFitNote& f = *t_ringFit;
            f.any = true;
            f.q   = q;
            std::string ends;
            for (int i = 0; i < 2; ++i) {
                if (e.sideRead[i]) {
                    ++f.read;
                    f.lo = (std::min)(f.lo, e.qs[i]);
                    f.hi = (std::max)(f.hi, e.qs[i]);
                } else
                    ++f.held;
                if (e.backRead[i]) {
                    f.backAny = true;
                    f.blo     = (std::min)(f.blo, e.bd[i]);
                    f.bhi     = (std::max)(f.bhi, e.bd[i]);
                }
                ends += fmt::format("{}z {:.1f} side {}{}", i ? " | " : "", e.z[i],
                                    e.sideRead[i] ? fmt::format("x{:.3f} (her {:.2f} / neut {:.2f})", e.qs[i], e.hh[i], e.hn[i]) : std::string("held"),
                                    !wantBack ? std::string() : e.backRead[i] ? fmt::format(" back {:+.2f}", e.bd[i]) : std::string(" back held"));
            }
            f.caps += fmt::format("{}{} [{}]", f.caps.empty() ? "" : "; ", label, prof ? ends : std::string("held: no disk ring profile"));
        }
        if (rs == 3 && !moved) { Wp4SpineReShape(actor, slot, reg, false, es, a, b, r); return; }
        if (rs != 3 && q == 1.f && !moved) { Wp4ScaleShape(actor, slot, reg, false, es, a, b, r); return; }
        float R = *r;
        BodyDiskCore::RingRule(q, e.qs, e.bd, ys, a, b, R);
        float* en[2] = { a, b };
        for (int i = 0; i < 2; ++i) {
            en[i][0] = es * rb * en[i][0];
            en[i][1] = es * (ys + (en[i][1] - ys) * rb);
            en[i][2] *= es;
        }
        *r = es * rb * R;
    }
    static std::unordered_map<std::uint64_t, std::size_t> s_ringFitSaid;

    static void RingFitReceipt(std::uint32_t id, int slot, const RegionData* rd, const RingFitNote& f)
    {
        const int   sides = slot == 11 ? 2 : ObjectHold::SpineReShapeSidesMode();
        const bool  back  = slot != 11 && ObjectHold::SpineReShapeBackOn();
        const char* src   = !rd                ? "no record yet - held"
                          : rd->male           ? "a man: no male neutral table - held"
                          : rd->kidInert       ? "a child: ReShape inert - held"
                          : !rd->neutSculpt    ? "a legacy neutral set - held"
                          : !rd->ringProf      ? "a LIVE record: the sides read only her DISK read - held"
                                               : "her DISK read's ring profile vs the 3BA neutral";
        const std::string line = fmt::format(
            "{} front x{:.3f} | sides {} ({}) | back {} | ends read {} of {}{} | {}", kSlotName[slot], f.q,
            slot == 11 ? "MEASURED (comReShapeSides 2, about the Spn0 line)" : sides >= 2 ? "MEASURED (spineReShapeSides 2)" : "HELD (spineReShapeSides 1)", src,
            !back ? std::string(slot == 11 ? "held (the COM rule)" : "held (spineReShapeBack 0)")
                  : f.backAny ? fmt::format("MEASURED shift {:+.2f}..{:+.2f} u (spineReShapeBack 1)", f.blo, f.bhi) : std::string("measured: no back line there - held"),
            f.read, f.read + f.held, f.read ? fmt::format(": x{:.3f}..x{:.3f}", f.lo, f.hi) : std::string(), f.caps);
        const std::uint64_t key = (static_cast<std::uint64_t>(id) << 8) | static_cast<std::uint64_t>(slot);
        const std::size_t   h   = std::hash<std::string>{}(line);
        if (s_ringFitSaid.size() > 16384) s_ringFitSaid.clear();
        auto [it, fresh] = s_ringFitSaid.try_emplace(key, h);
        if (!fresh && it->second == h) return;
        it->second = h;
        logger::info("RINGFIT {:08X} {}", id, line);
    }
    static bool RtBakedFamily(RE::Actor* actor)
    {
        const CapsuleDescriptor::FamilyDesc* f = actor ? CapsuleDescriptor::DescOf(actor) : nullptr;
        return f && (f->famFlags & CapsuleDescriptor::kFamRtBaked) != 0;
    }

    static bool NeckRatios(const RegionData* rd, float& qd, float& qw, float& dy, const char** a_src = nullptr)
    {
        qd = qw = 1.f;
        dy      = 0.f;
        const int mode = ObjectHold::NeckReShapeMode();
        if (mode < 1 || !rd || !rd->latched || rd->kidInert) return false;
        if (rd->neckMale && !ObjectHold::NeckReShapeMenOn()) return false;
        float rd0 = 1.f, rw0 = 1.f, dy0 = 0.f;
        const float* nn = kNeckNeutral[rd->neckMale ? 1 : 0];
        if (rd->neckSrc == 1 && rd->neckDepth > 0.f && rd->neckWidth > 0.f) {
            rd0 = rd->neckDepth / nn[0];
            rw0 = rd->neckWidth / nn[1];
            dy0 = rd->neckMidY - nn[2];
            if (a_src) *a_src = "MEASURED: her facegen head";
        } else if (rd->neckSrc == 2 && !rd->neckMale && ObjectHold::NeckReShapeEstimateOn()) {
            const float w = rd->neckWeight / 100.f;
            rd0 = 0.931f + 0.069f * w;
            rw0 = 0.994f + 0.006f * w;
            dy0 = 0.078f - 0.075f * w;
            if (a_src) *a_src = "ESTIMATE: NK1's weight line (an LE facegen)";
        } else
            return false;
        const float g = ObjectHold::NeckReShapeGain(), lo = ObjectHold::LmClampLo(), hi = ObjectHold::LmClampHi();
        qd = std::clamp(1.f + (rd0 - 1.f) * g, lo, hi);
        qw = mode == 1 ? qd : std::clamp(1.f + (rw0 - 1.f) * g, lo, hi);
        dy = mode >= 3 ? dy0 * g : 0.f;
        if (!std::isfinite(qd) || !std::isfinite(qw) || !std::isfinite(dy)) {
            qd = qw = 1.f;
            dy      = 0.f;
            return false;
        }
        return true;
    }
    static std::string NeckRatioText(const RegionData* rd)
    {
        float       qd, qw, dy;
        const char* src = "";
        if (!NeckRatios(rd, qd, qw, dy, &src))
            return ObjectHold::NeckReShapeMode() >= 1 ? std::string(" | neck ReShape: none for her (NECKREAD says why)") : std::string();
        return fmt::format(" | neck ReShape {}: depth x{:.3f} / width x{:.3f} / centre {:+.3f} u ({})", ObjectHold::NeckReShapeMode(), qd, qw, dy, src);
    }

    static bool Wp4NeckReShape(RE::Actor* actor, std::uint32_t id, float es, const RegionData* rd, float a[3], float b[3], float* r, const char* label)
    {
        float       qd, qw, dy;
        const char* src = "";
        if (!NeckRatios(rd, qd, qw, dy, &src)) return false;
        float ta[3] = { a[0], a[1], a[2] }, tb[3] = { b[0], b[1], b[2] }, tr = *r;
        Wp4ScaleShape(actor, 7, -1, false, es, ta, tb, &tr);
        const float rb = actor ? ObjectHold::RaceBiasOf(actor->GetRace()) : 1.f;
        const float yn = kNeckNeutral[rd->neckMale ? 1 : 0][2];
        float       R  = *r;
        BodyDiskCore::NeckRule(qd, qw, yn, dy, a, b, R);
        float* en[2] = { a, b };
        for (int i = 0; i < 2; ++i) {
            en[i][0] = es * rb * en[i][0];
            en[i][1] = es * (yn + (en[i][1] - yn) * rb);
            en[i][2] *= es;
        }
        *r = es * rb * R;
        const std::string nm   = label ? label : "?";
        const std::string line = fmt::format("{}: neckReShape {} qd x{:.3f} qw x{:.3f} dy {:+.3f} ({}) | r {:.2f} -> {:.2f} | A ({:.2f} {:.2f} {:.2f}) -> ({:.2f} {:.2f} "
                                             "{:.2f}) | B ({:.2f} {:.2f} {:.2f}) -> ({:.2f} {:.2f} {:.2f}) (game u, her neck body frame, es {:.3f})",
                                             nm, ObjectHold::NeckReShapeMode(), qd, qw, dy, src, tr, *r, ta[0], ta[1], ta[2], a[0], a[1], a[2], tb[0], tb[1], tb[2], b[0],
                                             b[1], b[2], es);
        const std::uint64_t key = (static_cast<std::uint64_t>(id) << 20) ^ std::hash<std::string>{}(nm);
        const std::size_t   h   = std::hash<std::string>{}(line);
        auto [it, fresh]        = s_neckFitSaid.try_emplace(key, h);
        if (fresh || it->second != h) {
            it->second = h;
            logger::info("NECKFIT {:08X} {}", id, line);
        }
        return true;
    }

    struct Wp4Groups {
        bool  done{ false };
        bool  breastOk{ false };
        float breastT[3]{};
        float breastK{ 1.f };
        float breastCup{ 0.f };
        float breastCup0{ 0.f };
        bool  buttOk{ false };
        float buttT[3]{};
        bool  buttKOk{ false };
        float buttK{ 1.f };

        bool  cOk[2][2]{};
        int   cN[2][2]{};
        float c[2][2][3]{};
    };

    static void Wp4NeutralPos(const RegionData* rd, int idx, float o[3])
    {
        if (rd && rd->neutSculpt) ObjectHold::LmNeutralPos(idx, o);
        else                      ObjectHold::LmNeutralPosLegacy(idx, o);
    }
    static void Wp4ComputeGroups(RE::Actor* actor, const RegionData* rd, Wp4Groups& g)
    {
        if (g.done) return;
        g.done = true;
        if (PpbApi::IsChildActor(actor)) return;

        float ha[3], hb[3], hr = 0.f;
        if (rd && UvBreastCapsule(*rd, ha, hb, &hr)) {
            RegionData nd;
            nd.neutSculpt = rd->neutSculpt;
            float      nip[3], up[3], dn[3], ch[3];
            Wp4NeutralPos(rd, kLmNipple, nip);
            Wp4NeutralPos(rd, kLmBrUp, up);
            Wp4NeutralPos(rd, kLmBrDn, dn);
            Wp4NeutralPos(rd, kLmChest, ch);
            auto nrm = [](const float p[3]) { return std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]); };
            auto set = [](const float p[3]) { return std::fabs(p[0]) + std::fabs(p[1]) + std::fabs(p[2]) > 1e-4f; };
            nd.lmBreastOk   = set(nip) && set(up) && set(dn) && set(ch);
            nd.lmBreastDist = nrm(nip) - nrm(ch);
            nd.lmCup        = std::sqrt((up[0] - dn[0]) * (up[0] - dn[0]) + (up[1] - dn[1]) * (up[1] - dn[1]) +
                                        (up[2] - dn[2]) * (up[2] - dn[2]));
            nd.lmSag        = nip[2] - (up[2] + dn[2]) * 0.5f;
            for (int k = 0; k < 3; ++k) {
                nd.lmPos[kLmBrUp][k] = up[k];
                nd.lmPos[kLmBrDn][k] = dn[k];
            }
            float na[3], nb[3], nr = 0.f;
            if (nd.lmBreastOk && UvBreastCapsule(nd, na, nb, &nr) && nr > 0.1f) {
                for (int k = 0; k < 3; ++k) g.breastT[k] = 0.5f * (ha[k] + hb[k]) - 0.5f * (na[k] + nb[k]);

                float       k  = rd->lmCup / nd.lmCup;
                const float lo = ObjectHold::LmClampLo(), hi = ObjectHold::LmClampHi();
                if (k < lo) k = lo; else if (k > hi) k = hi;
                g.breastK    = k;
                g.breastCup  = rd->lmCup;
                g.breastCup0 = nd.lmCup;
                g.breastOk   = true;
            }
        }

        g.buttOk  = ButtLandmarkDelta(actor, g.buttT);
        g.buttKOk = rd && UvRegionRatio(*rd, BodyScale::kButt, &g.buttK);
        if (!g.buttKOk) g.buttK = 1.f;
    }

    static bool Wp8NpcCapRole(std::uint32_t npcBaseId, const CapsuleDescriptor::ChildDesc& cd, float a[3], float b[3], float& r)
    {
        if (cd.role == CapsuleDescriptor::Role::None || cd.role == CapsuleDescriptor::Role::Pad) return false;
        return ObjectHold::NpcCapRoleOverride(npcBaseId, static_cast<std::uint16_t>(cd.role), a, b, &r);
    }

    static std::unordered_set<std::uint64_t> s_wp8Said;
    static void Wp8NpcCapReceipt(std::uint32_t id, std::uint32_t npcBaseId, int slot, const CapsuleDescriptor::FamilyDesc* fam,
                                 bool famNew)
    {
        static constexpr const char* kLineSlot[12] = { "hand", "forearm", "upperarm", "head", "spine0", "spine1",
                                                       "spine2", "neck", "thigh", "calf", "foot", "com" };
        if (slot < 0 || slot >= 12) return;
        const int nWrong = famNew ? ObjectHold::NpcCapIndexCount(npcBaseId, slot) : ObjectHold::NpcCapRoleCount(npcBaseId, slot);
        if (nWrong <= 0) return;
        const std::uint64_t key = (static_cast<std::uint64_t>(id) << 8) | static_cast<std::uint64_t>(slot);
        if (s_wp8Said.size() > 8192) s_wp8Said.clear();
        if (!s_wp8Said.insert(key).second) return;
        if (famNew)
            logger::warn("CAPFIX {:08X} npcCap: {} INDEX-form line(s) for '{}' REFUSED - her skeleton is the rebuilt layout {} (the list "
                         "indices moved; an index line would land on other anatomy). Write them by ROLE: npcCap <ref> {} <RoleName> ax ay "
                         "az bx by bz r (tools/ppb-skeleton-update/migrate/migrate_npccap.py converts today's lines)",
                         id, nWrong, kLineSlot[slot], fam ? fam->key : "?", kLineSlot[slot]);
        else
            logger::warn("CAPFIX {:08X} npcCap: {} ROLE-form line(s) for '{}' not applied - her skeleton is {} (no roles: it reads the "
                         "index form npcCap <ref> {} <childIdx> ...)",
                         id, nWrong, kLineSlot[slot], fam ? fam->key : "an unknown layout", kLineSlot[slot]);
    }

    struct PfChild {
        const void* cap{ nullptr };
        float       U[6]{};
        float       T[6]{};
    };
    struct PfRec {
        const void*      list{ nullptr };
        int              n{ 0 };
        int              share{ -1 };
        PfChild          ch[kMaxListChildren];
        bool             held[kMaxListChildren]{};
        bool             on{ false };
        int              mode{ 0 };
        float            R[9]{ 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f };
        float            O[3]{};
        const void*      root{ nullptr };
        const void*      root2{ nullptr };
        std::uint64_t    epoch{ 0 };
        RE::NiAVObject*  com{ nullptr };
        RE::NiAVObject*  src{ nullptr };
        int              wcRows{ 0 };
    };
    static std::mutex                               s_pfMx;
    static std::unordered_map<std::uint32_t, PfRec> s_pf;
    static std::atomic<int>                         s_pfN{ 0 };

    static void PfUnturnCur(RE::Actor* actor, int slot, int i, const RE::hkpCapsuleShape* cap, float cur[7])
    {
        if (slot != 11 || !actor || s_pfN.load(std::memory_order_relaxed) == 0) return;
        std::scoped_lock lk(s_pfMx);
        const auto it = s_pf.find(actor->GetFormID());
        if (it == s_pf.end() || i < 0 || i >= it->second.n || !it->second.held[i] || it->second.ch[i].cap != cap) return;
        const PfChild& c = it->second.ch[i];
        float wrote[6];
        for (int k = 0; k < 6; ++k) wrote[k] = c.T[k] * kHavokToSkyrim;
        if (!PelvisFollowRule::HeldIsMine(cur, wrote, PelvisFollowRule::kHeldTolU)) return;
        for (int k = 0; k < 6; ++k) cur[k] = c.U[k] * kHavokToSkyrim;
    }

    struct HoodRec {
        int   child{ -1 };
        float home[6]{};
        float put[6]{};
        float base[7]{};
        float build{ 0.f };
    };
    static std::mutex                                 s_hoodMx;
    static std::unordered_map<std::uint32_t, HoodRec> s_hood;
    static std::atomic<int>                           s_hoodN{ 0 };
    static std::unordered_set<std::uint32_t>          s_hoodBvd;
    static std::unordered_map<std::uint32_t, bool>    s_hoodTried;
    static bool HoodKeyOn() { const float v = ObjectHold::g_tune.pelvHavokHoodOff; return std::isfinite(v) ? v >= 0.5f : true; }
    static bool HoodIsAway(std::uint32_t id)
    {
        if (s_hoodN.load(std::memory_order_relaxed) == 0) return false;
        std::scoped_lock lk(s_hoodMx);
        return s_hood.find(id) != s_hood.end();
    }
    static bool HoodTakeBvdDue(std::uint32_t id) { return s_hoodBvd.erase(id) != 0; }
    static void HoodClear()
    {
        std::scoped_lock lk(s_hoodMx);
        s_hood.clear();
        s_hoodN.store(0, std::memory_order_relaxed);
        s_hoodBvd.clear();
        s_hoodTried.clear();
    }

    static const char* HoodStays(RE::Actor* actor)
    {
        if (!HoodKeyOn()) return "pelvHavokHoodOff 0";
        auto* pl = RE::PlayerCharacter::GetSingleton();
        if (!actor || !pl || actor->IsPlayerRef() || PpbApi::IsExcludedActor(actor) || PpbApi::IsChildActor(actor) || PpbApi::IsExcludedActor(pl) || PpbApi::IsChildActor(pl))
            return "not an adult woman PPB covers";
        if (!PpbPelvis::OpeningStands(actor->GetFormID(), 0)) return "PPB's Havok opening does not stand on her";
        if (DressGate::TouchDark(actor, DressGate::kVaginal)) return "her vaginal opening is closed (the dress gate)";
        if (ObjectHold::PrivateShapesLevel() <= 0) return "privateShapes 0: her capsules are shared";
        return nullptr;
    }
    static std::string PfComSharedWith(std::uint32_t id, bool* a_known);

    static bool HoodPlace(RE::Actor* actor, const float a[3], const float b[3], float r, float o_a[3], float o_b[3], float& o_deep)
    {
        o_deep = 0.f;
        const CapsuleDescriptor::FamilyDesc* fam = CapsuleDescriptor::DescOf(actor);
        int  s = -1, c = -1;
        bool l = false;
        if (!fam || !CapsuleDescriptor::ChildOfRoleIn(fam->id, CapsuleDescriptor::Role::BellyLower, s, l, c) || s != 11 || l) return false;
        auto* list = GetNodeListShape(actor, kSlotNode[11]);
        if (!list || c < 0 || c >= static_cast<int>(list->childInfo.size())) return false;
        const RE::hkpShape* ch = list->childInfo[c].shape;
        if (!ch || ch->type != RE::hkpShapeType::kCapsule) return false;
        const auto* cap = static_cast<const RE::hkpCapsuleShape*>(ch);
        alignas(16) float va[4], vb[4];
        _mm_store_ps(va, cap->vertexA.quad);
        _mm_store_ps(vb, cap->vertexB.quad);
        float cur[7] = { va[0] * kHavokToSkyrim, va[1] * kHavokToSkyrim, va[2] * kHavokToSkyrim, vb[0] * kHavokToSkyrim, vb[1] * kHavokToSkyrim, vb[2] * kHavokToSkyrim,
                         cap->radius * kHavokToSkyrim };
        PfUnturnCur(actor, 11, c, cap, cur);
        return PpbPelvis::HoodRule::AwayPlace(a, b, r, cur, cur + 3, cur[6], o_a, o_b, o_deep);
    }

    static void HoodDress(RE::Actor* actor, std::uint32_t id, int i, const BakedBase* bb, float a[3], float b[3], float r)
    {
        const char* why = bb ? HoodStays(actor) : "a sculpt knob / npcCap line places it";
        float       pa[3]{}, pb[3]{}, deep = 0.f;
        std::string with;
        if (!why) {
            bool noted = false;
            with       = PfComSharedWith(id, &noted);
            if (!with.empty()) why = "her COM list is SHARED with another loaded NPC";
            else if (!HoodPlace(actor, a, b, r, pa, pb, deep)) why = "her Lower Belly capsule cannot hold it";
            if (why) {
                static std::unordered_set<std::uint32_t> s_said;
                if (s_said.insert(id).second) logger::warn("HPELV HOOD REFUSED {:08X}: {}{}{} ({:.2f} u) - her Clitoral Hood capsule stays where it is", id, why, with.empty() ? "" : " - ", with, deep);
            }
        }
        bool was = false;
        {
            std::scoped_lock lk(s_hoodMx);
            const auto it = s_hood.find(id);
            was           = it != s_hood.end();
            if (why) {
                if (was) s_hood.erase(it);
            } else {
                HoodRec& h = s_hood[id];
                h.child    = i;
                for (int k = 0; k < 3; ++k) { h.home[k] = a[k]; h.home[3 + k] = b[k]; h.put[k] = pa[k]; h.put[3 + k] = pb[k]; }
                std::memcpy(h.base, bb->base, sizeof h.base);
                h.build = bb->build;
            }
            s_hoodN.store(static_cast<int>(s_hood.size()), std::memory_order_relaxed);
        }
        if (!why)
            for (int k = 0; k < 3; ++k) { a[k] = pa[k]; b[k] = pb[k]; }
        if (was == !why) return;
        s_hoodBvd.insert(id);
        const char* nm = actor->GetDisplayFullName();
        if (!why)
            logger::info("HPELV HOOD AWAY {:08X} '{}': (B109) her main body's 'Clitoral Hood' capsule (COM list child {}) lies inside her Lower Belly capsule now, {:.2f} u under its surface: it blocks nothing "
                         "- not your shaft, finger, hand or what you hold (pelvHavokHoodOff 1) | PPB's own Havok clitoris moves as before | the touch reads still find the hood at its own place", id, nm ? nm : "",
                         i, deep);
        else
            logger::info("HPELV HOOD BACK {:08X} '{}': (B109) her 'Clitoral Hood' capsule stands at its own place again - {}", id, nm ? nm : "", why);
    }

    static void HoodBase(std::uint32_t id, int i, const float cur[7], BakedBase& bb)
    {
        if (s_hoodN.load(std::memory_order_relaxed) == 0) return;
        std::scoped_lock lk(s_hoodMx);
        const auto it = s_hood.find(id);
        if (it == s_hood.end() || it->second.child != i || !PelvisFollowRule::HeldIsMine(cur, it->second.put, 0.05f)) return;
        std::memcpy(bb.base, it->second.base, sizeof bb.base);
        bb.build = it->second.build;
    }

    static bool HoodOwnPlace(std::uint32_t id, int child, const float live[6], float own[6])
    {
        if (s_hoodN.load(std::memory_order_relaxed) == 0) return false;
        HoodRec h;
        {
            std::scoped_lock lk(s_hoodMx);
            const auto it = s_hood.find(id);
            if (it == s_hood.end() || it->second.child != child) return false;
            h = it->second;
        }
        PelvisFollowRule::Turn tu;
        bool                   turned = false;
        float                  u[6];
        std::memcpy(u, live, sizeof u);
        if (s_pfN.load(std::memory_order_relaxed) != 0) {
            std::scoped_lock lk(s_pfMx);
            const auto it = s_pf.find(id);
            if (it != s_pf.end() && child >= 0 && child < it->second.n && it->second.held[child]) {
                float wrote[6];
                for (int k = 0; k < 6; ++k) wrote[k] = it->second.ch[child].T[k] * kHavokToSkyrim;
                if (PelvisFollowRule::HeldIsMine(live, wrote, PelvisFollowRule::kHeldTolU)) {
                    for (int k = 0; k < 6; ++k) u[k] = it->second.ch[child].U[k] * kHavokToSkyrim;
                    std::memcpy(tu.R, it->second.R, sizeof tu.R);
                    std::memcpy(tu.O, it->second.O, sizeof tu.O);
                    turned = true;
                }
            }
        }
        if (!PelvisFollowRule::HeldIsMine(u, h.put, PelvisFollowRule::kHeldTolU)) return false;
        if (!turned) { std::memcpy(own, h.home, sizeof h.home); return true; }
        return PelvisFollowRule::CarryCapsule(tu, 1.f, 1.f, h.home, h.home + 3, own, own + 3);
    }
    bool HoodAwayAny() { return s_hoodN.load(std::memory_order_relaxed) != 0; }
    bool HoodHome(std::uint32_t actorId, int child, const float a[3], const float b[3], float aOut[3], float bOut[3])
    {
        const float live[6] = { a[0], a[1], a[2], b[0], b[1], b[2] };
        float       own[6];
        if (!HoodOwnPlace(actorId, child, live, own)) return false;
        for (int k = 0; k < 3; ++k) { aOut[k] = own[k]; bOut[k] = own[3 + k]; }
        return true;
    }

    static void HoodLift(RE::Actor* actor, int child, float va[4], float vb[4])
    {
        if (!actor) return;
        const float live[6] = { va[0] * kHavokToSkyrim, va[1] * kHavokToSkyrim, va[2] * kHavokToSkyrim, vb[0] * kHavokToSkyrim, vb[1] * kHavokToSkyrim, vb[2] * kHavokToSkyrim };
        float       own[6];
        if (!HoodOwnPlace(actor->GetFormID(), child, live, own)) return;
        for (int k = 0; k < 3; ++k) { va[k] = own[k] * kSkyrimToHavok; vb[k] = own[3 + k] * kSkyrimToHavok; }
    }

    constexpr int          kBfLists           = 6;
    constexpr int          kBfSlot[kBfLists]  = { 8, 8, 4, 6, 2, 2 };
    constexpr bool         kBfLeft[kBfLists]  = { false, true, false, false, false, true };
    static_assert(kBfLists == kBodyFollowLists && BodyFollowRule::kSrcCount == kBodyFollowSrc, "CapFix.h's body-follow sizes = CapFix's lists / the rule's sources");
    struct BfList {
        const void* list{ nullptr };
        int         n{ 0 };
        int         share{ -1 };
        PfChild     ch[kMaxListChildren];
        bool        held[kMaxListChildren]{};

        bool        motionOk{ false };
        float       mB[BodyFollowRule::kSrcCount][12]{};
        bool        mHave[BodyFollowRule::kSrcCount]{};
    };
    struct BfRec {
        BfList L[kBfLists];
    };
    static std::mutex                               s_bfMx;
    static std::unordered_map<std::uint32_t, BfRec> s_bf;
    static std::atomic<int>                         s_bfN{ 0 };
    static int BfListOf(int slot, bool left)
    {

        return slot == 8 ? (left ? 1 : 0) : (slot == 4 && !left) ? 2 : (slot == 6 && !left) ? 3 : slot == 2 ? (left ? 5 : 4) : -1;
    }

    static void BfUnturnCur(RE::Actor* actor, int slot, int i, const RE::hkpCapsuleShape* cap, float cur[7])
    {
        if (!actor || s_bfN.load(std::memory_order_relaxed) == 0) return;
        const int li = BfListOf(slot, false);
        if (li < 0) return;
        std::scoped_lock lk(s_bfMx);
        const auto it = s_bf.find(actor->GetFormID());
        if (it == s_bf.end()) return;
        const BfList& l = it->second.L[li];
        if (i < 0 || i >= l.n || !l.held[i] || l.ch[i].cap != cap) return;
        float wrote[6];
        for (int k = 0; k < 6; ++k) wrote[k] = l.ch[i].T[k] * kHavokToSkyrim;
        if (!BodyFollowRule::HeldIsMine(cur, wrote, BodyFollowRule::kHeldTolU)) return;
        for (int k = 0; k < 6; ++k) cur[k] = l.ch[i].U[k] * kHavokToSkyrim;
    }

    static bool Wp4SourceOf(RE::Actor* actor, std::uint32_t id, int slot, int i, RE::hkpCapsuleShape* cap, const float cur[7],
                            const CapsuleDescriptor::ChildDesc& cd, bool knobsReach, std::uint32_t npcBaseId,
                            float a[3], float b[3], float& r, BakedBase** a_bb, bool* a_npc)
    {
        *a_bb  = nullptr;
        *a_npc = false;

        const bool femaleOnly = Wp4BreastColliderRole(cd.role) && IsMaleShape(actor);
        const bool haveKnob   = knobsReach && !femaleOnly && ObjectHold::CapFixChildSlot(slot, i, a, b, r);
        const bool haveNpc    = Wp8NpcCapRole(npcBaseId, cd, a, b, r);
        *a_npc = haveNpc;
        if (haveKnob || haveNpc) return true;
        if (cd.flags & CapsuleDescriptor::kPad) return false;

        CapBaseHold(id, slot, i, cap);
        auto bbIt  = s_bakedBase.find(cap);
        bool fresh = (bbIt == s_bakedBase.end());
        if (!fresh)
            for (int c2 = 0; c2 < 7 && !fresh; ++c2)
                if (std::fabs(cur[c2] - bbIt->second.last[c2]) > 0.05f) fresh = true;
        BakedBase* bb = &s_bakedBase[cap];
        if (fresh) {
            std::memcpy(bb->base, cur, sizeof(bb->base));

            float dgLift = 0.f;
            if ((cd.flags & CapsuleDescriptor::kDressGate) && DressGate::HeldDrop(actor, i, cur[2], cur[5], &dgLift)) {
                bb->base[2] += dgLift;
                bb->base[5] += dgLift;
            }
            bb->build = EngineBuildScaleOf(actor);
            if (slot == 11) HoodBase(id, i, cur, *bb);
        } else if (!(bb->build > 0.f)) {
            bb->build = EngineBuildScaleOf(actor);
        }
        const float inv = 1.f / bb->build;
        a[0] = bb->base[0] * inv; a[1] = bb->base[1] * inv; a[2] = bb->base[2] * inv;
        b[0] = bb->base[3] * inv; b[1] = bb->base[4] * inv; b[2] = bb->base[5] * inv;
        r    = bb->base[6] * inv;
        *a_bb = bb;
        return true;
    }

    static void Wp4GroupCentres(RE::Actor* actor, std::uint32_t id, int slot, RE::hkpListShape* list, std::int32_t n,
                                const CapsuleDescriptor::SlotDesc& sd, bool knobsReach, std::uint32_t npcBaseId, Wp4Groups& g)
    {
        for (std::int32_t j = 0; j < n && j < kMaxListChildren && j < static_cast<std::int32_t>(sd.count); ++j) {
            const CapsuleDescriptor::ChildDesc& cd = sd.children[j];
            const bool bc = Wp4BreastColliderRole(cd.role);
            const bool uc = Wp4ButtColliderRole(cd.role);
            if (!bc && !uc) continue;
            const RE::hkpShape* ch = list->childInfo[j].shape;
            if (!ch || ch->type != RE::hkpShapeType::kCapsule) continue;
            auto* cap = const_cast<RE::hkpCapsuleShape*>(static_cast<const RE::hkpCapsuleShape*>(ch));
            alignas(16) float va[4], vb[4];
            _mm_store_ps(va, cap->vertexA.quad);
            _mm_store_ps(vb, cap->vertexB.quad);
            float cur[7] = { va[0] * kHavokToSkyrim, va[1] * kHavokToSkyrim, va[2] * kHavokToSkyrim,
                             vb[0] * kHavokToSkyrim, vb[1] * kHavokToSkyrim, vb[2] * kHavokToSkyrim,
                             cap->radius * kHavokToSkyrim };
            PfUnturnCur(actor, slot, static_cast<int>(j), cap, cur);
            float      a[3], b[3], r = 0.f;
            BakedBase* bb  = nullptr;
            bool       npc = false;
            if (!Wp4SourceOf(actor, id, slot, static_cast<int>(j), cap, cur, cd, knobsReach, npcBaseId, a, b, r, &bb, &npc)) continue;
            const int pi = bc ? 0 : 1;
            const int si = (cd.side == 'L') ? 1 : 0;
            for (int ax = 0; ax < 3; ++ax) g.c[pi][si][ax] += 0.5f * (a[ax] + b[ax]);
            ++g.cN[pi][si];
        }
        for (int pi = 0; pi < 2; ++pi)
            for (int si = 0; si < 2; ++si)
                if (g.cN[pi][si] > 0) {
                    for (int ax = 0; ax < 3; ++ax) g.c[pi][si][ax] /= static_cast<float>(g.cN[pi][si]);
                    g.cOk[pi][si] = true;
                }
    }

    static std::mutex                                       s_centreMx;
    static std::unordered_map<std::uint32_t, CentrePreView> s_centrePre;
    bool CentrePreSlide(std::uint32_t actorId, CentrePreView& out)
    {
        std::scoped_lock lk(s_centreMx);
        const auto it = s_centrePre.find(actorId);
        if (it == s_centrePre.end()) return false;
        out = it->second;
        return true;
    }

    static constexpr float kUnderButtInY = 0.8660254f;
    static constexpr float kUnderButtInZ = -0.5f;

    static std::mutex                                            s_buttBlkMx;
    static std::unordered_map<std::uint32_t, ButtBlockerPreView> s_buttBlkPre;
    bool ButtBlockerPre(std::uint32_t actorId, ButtBlockerPreView& out)
    {
        std::scoped_lock lk(s_buttBlkMx);
        const auto it = s_buttBlkPre.find(actorId);
        if (it == s_buttBlkPre.end()) return false;
        out = it->second;
        return true;
    }

    static bool Wp4ButtBlockerFit(RE::Actor* actor, const CapsuleDescriptor::ChildDesc& cd, bool fromNif, float es, float a[3], float b[3], float r,
                                  float* a_pulled, float* a_deep)
    {
        using CR = CapsuleDescriptor::Role;
        const int q = (cd.role == CR::ButtColliderUpperR || cd.role == CR::ButtColliderUpperL)   ? 0
                      : (cd.role == CR::ButtColliderMiddleR || cd.role == CR::ButtColliderMiddleL) ? 1
                      : (cd.role == CR::ButtColliderLowerR || cd.role == CR::ButtColliderLowerL)   ? 2
                                                                                                    : -1;
        *a_pulled = 0.f;
        *a_deep   = 0.f;
        if (q < 0 || !fromNif) return false;
        const std::uint32_t fid = actor->GetFormID();
        const int           si  = (cd.side == 'L') ? 1 : 0;
        float               x   = 0.f;
        const bool          want = q == 0 && PpbButt::BlockerFitOf(fid, si, &x) && std::isfinite(x) && x != 0.f && std::isfinite(es) && es > 0.f;
        {
            std::scoped_lock    lk(s_buttBlkMx);
            ButtBlockerPreView& n = s_buttBlkPre[fid];
            const float now[8] = { a[0], a[1], a[2], b[0], b[1], b[2], r, es };
            const float was[8] = { n.a[si][q][0], n.a[si][q][1], n.a[si][q][2], n.b[si][q][0], n.b[si][q][1], n.b[si][q][2], n.r[si][q], n.es };
            if (!n.ok[si][q] || std::memcmp(now, was, sizeof now) != 0) ++n.seq;
            n.ok[si][q] = true;
            for (int k = 0; k < 3; ++k) {
                n.a[si][q][k] = a[k];
                n.b[si][q][k] = b[k];
            }
            n.r[si][q] = r;
            n.es       = es;
            if (q == 0) n.pulled[si] = want ? es * x : 0.f;
        }

        float de    = 0.f;
        bool  edged = false;
        if (PpbButt::BlockerEdgeOf(fid, si, q, &de) && std::isfinite(de) && de != 0.f && std::isfinite(es) && es > 0.f) {
            if (q == 0) {
                a[1] -= es * de;
                b[1] -= es * de;
            } else {
                const float sx = si ? -1.f : 1.f;
                float*      e  = (sx * a[0] > sx * b[0]) ? a : b;
                e[0] += sx * es * de;
            }
            edged = true;
        }
        float dy = 0.f;
        if ((q == 1 || q == 2) && PpbButt::BlockerDeepOf(fid, q, &dy) && std::isfinite(dy) && dy != 0.f && std::isfinite(es) && es > 0.f) {
            a[1] += es * dy;
            b[1] += es * dy;
            *a_deep = es * dy;
            return true;
        }
        if (!want) return edged;
        const float dx = (si ? -1.f : 1.f) * es * x;
        a[0] += dx;
        b[0] += dx;
        *a_pulled = es * x;
        return true;
    }

    static std::string CentreSharedWith(std::uint32_t id, bool* a_known)
    {
        std::vector<std::pair<std::uint32_t, std::string>> others;
        {
            std::scoped_lock lk(s_censusMx);
            const auto it = s_censusSlot.find(CensusKey(id, 6));
            *a_known = it != s_censusSlot.end() && it->second != nullptr;
            if (*a_known)
                if (const auto h = s_censusHolders.find(it->second); h != s_censusHolders.end())
                    for (const auto& [oid, oname] : h->second)
                        if (oid != id) others.emplace_back(oid, oname);
        }
        std::string t;
        for (const auto& [oid, oname] : others) {
            auto* o = RE::TESForm::LookupByID<RE::Actor>(oid);
            if (!o || !o->Get3D()) continue;
            t += fmt::format("{}{:08X} '{}'", t.empty() ? "" : ", ", oid, oname);
        }
        return t;
    }

    static bool Wp4CentreSlide(RE::Actor* actor, const CapsuleDescriptor::ChildDesc& cd, bool fromNif, float es, float a[3], float b[3], float r,
                               float a_slid[3], float a_cup)
    {
        const std::uint32_t fid = actor->GetFormID();
        const int           si  = (cd.side == 'L') ? 1 : 0;
        float               v[3]{};
        const bool          want = fromNif && ObjectHold::SbCentreFollow() == 1 && PpbBreast::Softbody::CentreSlide(fid, si, v) && std::isfinite(v[0]) &&
                                   std::isfinite(v[1]) && std::isfinite(v[2]) && std::isfinite(es) && es > 0.f;
        int         share = 0;
        std::string with;
        if (want) {
            bool known = false;
            with  = CentreSharedWith(fid, &known);
            share = !with.empty() ? 2 : (known ? 0 : (ObjectHold::PrivateShapesLevel() >= 1 ? 1 : 3));
        }
        const bool apply = want && share < 2;
        bool       say   = false;
        {
            std::scoped_lock lk(s_centreMx);
            CentrePreView& n = s_centrePre[fid];
            n.ok[si]     = fromNif;
            n.pinned[si] = !fromNif;
            for (int k = 0; k < 3; ++k) {
                n.a[si][k] = a[k];
                n.b[si][k] = b[k];
                n.v[si][k] = apply ? es * v[k] : 0.f;
            }
            n.r[si]       = r;
            n.es          = es;
            n.cup         = std::isfinite(a_cup) && a_cup > 0.f ? a_cup : 0.f;
            n.applied[si] = apply;
            say           = share >= 2 && (n.share[si] != share || n.with != with);
            n.share[si]   = share;
            if (want) n.with = with;
        }
        if (say)
            logger::warn("CAPFIX {:08X} centre: her {} centre collider's Havok-breast slide is REFUSED - {} (a slide written into SHARED shapes moves every "
                         "key-mate's centre: last dressed wins) - it stays at CapFix's fit", fid, si ? "LEFT" : "RIGHT",
                         share == 2 ? fmt::format("her Spine2 list is SHARED with {}", with)
                                    : std::string("privateShapes 0 and no shape census note of her Spine2 list: her shapes may be a key-mate's"));
        for (int k = 0; k < 3; ++k) a_slid[k] = 0.f;
        if (!apply) return false;
        for (int k = 0; k < 3; ++k) {
            a_slid[k] = es * v[k];
            a[k] += a_slid[k];
            b[k] += a_slid[k];
        }
        return true;
    }

    static bool Wp4ApplyChild(RE::Actor* actor, std::uint32_t id, unsigned gen, int slot, int i, RE::hkpCapsuleShape* cap,
                              const float va[4], const float vb[4], const CapsuleDescriptor::ChildDesc& cd, bool knobsReach,
                              std::uint32_t npcBaseId, const RegionData* rd, Wp4Groups& grp, const char* label,
                              float a[3], float b[3], float& r)
    {
        const bool  breastCol = Wp4BreastColliderRole(cd.role);
        const bool  buttCol   = Wp4ButtColliderRole(cd.role);
        float cur[7] = { va[0] * kHavokToSkyrim, va[1] * kHavokToSkyrim, va[2] * kHavokToSkyrim,
                         vb[0] * kHavokToSkyrim, vb[1] * kHavokToSkyrim, vb[2] * kHavokToSkyrim,
                         cap->radius * kHavokToSkyrim };
        PfUnturnCur(actor, slot, i, cap, cur);
        BfUnturnCur(actor, slot, i, cap, cur);

        BakedBase* bb      = nullptr;
        bool       haveNpc = false;
        if (!Wp4SourceOf(actor, id, slot, i, cap, cur, cd, knobsReach, npcBaseId, a, b, r, &bb, &haveNpc)) return false;

        const bool  dgChild = (cd.flags & CapsuleDescriptor::kDressGate) != 0;
        const float dgDrop  = dgChild ? DressGate::RoofDropForDress(actor, false) : 0.f;
        if (dgDrop > 0.f) {
            a[2] -= dgDrop;
            b[2] -= dgDrop;
        }

        if (cd.role == CapsuleDescriptor::Role::ButtColliderUpperR || cd.role == CapsuleDescriptor::Role::ButtColliderUpperL) {
            const float pull = ObjectHold::HbBlockerPullNow();
            if (pull != 0.f) {
                const float px = (cd.side == 'L') ? -pull : pull;
                a[0] += px;
                b[0] += px;
            }
        }

        float ubIn = 0.f;
        if (cd.role == CapsuleDescriptor::Role::ButtUnderR && slot == 8 && !PpbApi::IsChildActor(actor) && PpbButt::UnderButtInOf(actor->GetFormID(), &ubIn) &&
            std::isfinite(ubIn) && ubIn != 0.f) {
            a[1] += kUnderButtInY * ubIn;
            a[2] += kUnderButtInZ * ubIn;
            b[1] += kUnderButtInY * ubIn;
            b[2] += kUnderButtInZ * ubIn;
        } else
            ubIn = 0.f;

        if (breastCol || buttCol) {
            Wp4ComputeGroups(actor, rd, grp);
            const int    pi  = breastCol ? 0 : 1;
            const int    si  = (cd.side == 'L') ? 1 : 0;
            const float  sx  = si ? -1.f : 1.f;
            const float  k   = breastCol ? (grp.breastOk ? grp.breastK : 1.f) : grp.buttK;
            const bool   tOk = breastCol ? grp.breastOk : grp.buttOk;
            const float* T   = breastCol ? grp.breastT : grp.buttT;
            if (grp.cOk[pi][si] && k != 1.f) {
                const float* c = grp.c[pi][si];
                for (int ax = 0; ax < 3; ++ax) {
                    a[ax] = c[ax] + (a[ax] - c[ax]) * k;
                    b[ax] = c[ax] + (b[ax] - c[ax]) * k;
                }
            }
            r *= k;
            if (breastCol && k > 1.f) {
                const float bb = ObjectHold::BreastBigR();
                if (bb > 0.f) r *= std::pow(k, -bb);
            }
            if (tOk) {
                a[0] += T[0] * sx; b[0] += T[0] * sx;
                a[1] += T[1];      b[1] += T[1];
                a[2] += T[2];      b[2] += T[2];
            }
        }

        const float es  = CapScaleOf(actor);
        int         reg = (cd.reshape >= 0) ? static_cast<int>(cd.reshape) : -1;

        bool comFront = false;

        const int  spineMode = ObjectHold::ComReShapeSpineMode();
        bool       comSide   = false;
        const bool comRuleOn = ObjectHold::ComReShapeOn() && !(IsMaleShape(actor) && !ObjectHold::ComReShapeMenOn());
        if (slot == 11 && cd.reshape == BodyScale::kWaist) {
            const int role = Wp4ComRole(cd.role);
            if (!ObjectHold::ComReShapeOn()) reg = -1;
            else if (IsMaleShape(actor) && !ObjectHold::ComReShapeMenOn()) reg = -1;
            else if (role == 1) comFront = true;
            else if (role == 2) {
                reg     = ObjectHold::ComReShapeSidesThigh() ? BodyScale::kThighs : BodyScale::kWaist;
                comSide = spineMode >= 1;
            }
            else reg = -1;
        }

        const bool comRider = slot == 11 && spineMode >= 1 && comRuleOn && Wp4ComRiderRole(cd.role) && !PpbApi::IsChildActor(actor);
        const bool freeCap  = (cd.flags & CapsuleDescriptor::kUvFree) != 0;

        const int  ringMode = ObjectHold::SpineReShapeSidesMode();
        const bool ringKid  = ringMode >= 1 && slot >= 4 && slot <= 6 && !freeCap && !breastCol && !buttCol && reg >= 0 && reg != BodyScale::kBreasts &&
                              reg != BodyScale::kButt;
        const bool comSideMeasured = comSide && spineMode == 2 && ObjectHold::ComReShapeSidesMode() == 2 && !freeCap;
        if (comFront) {
            if (spineMode == 2) Wp4SpineReShape(actor, slot, BodyScale::kWaist, freeCap, es, a, b, &r);
            else Wp4ScaleShapeAbout(actor, slot, BodyScale::kWaist, (cd.flags & CapsuleDescriptor::kUvFree) != 0, es, 0.f, kComSpine0AxisY, a, b, &r);
        } else if (comSide) {
            if (comSideMeasured) Wp4RingReShape(actor, slot, reg, es, kComSpine0AxisY, 3, rd, true, false, a, b, &r, label);
            else if (spineMode == 2) Wp4SpineReShape(actor, slot, reg, freeCap, es, a, b, &r);
            else Wp4ScaleShapeAbout(actor, slot, reg, freeCap, es, 0.f, kComSpine0AxisY, a, b, &r);
        } else if (comRider) {
            Wp4ComRide(actor, spineMode, a, b, r);
            Wp4ScaleShape(actor, slot, -1, freeCap, es, a, b, &r);
        } else if (ringKid)
            Wp4RingReShape(actor, slot, reg, es, 0.f, slot - 4, rd, ringMode >= 2, ObjectHold::SpineReShapeBackOn(), a, b, &r, label);

        else if (!(slot == 7 && !freeCap && ObjectHold::NeckReShapeMode() >= 1 && RtBakedFamily(actor) &&
                   Wp4NeckReShape(actor, id, es, rd, a, b, &r, cd.name ? cd.name : label)))
        Wp4ScaleShape(actor, slot, reg, (cd.flags & CapsuleDescriptor::kUvFree) != 0, es, a, b, &r);

        if (slot == 3) {
            const float hr = BodyScaleRegionRatio(actor, 3, i);
            if (std::fabs(hr - 1.f) > 0.005f) {
                for (int ax = 0; ax < 3; ++ax) {
                    const float cc = kHeadNodeInRtBodyU[ax] * es;
                    a[ax] = cc + (a[ax] - cc) * hr;
                    b[ax] = cc + (b[ax] - cc) * hr;
                }
                r *= hr;
            }
        }

        float      csV[3]{};

        const bool csOn = (cd.role == CapsuleDescriptor::Role::BreastColliderLowerR || cd.role == CapsuleDescriptor::Role::BreastColliderLowerL) &&
                          Wp4CentreSlide(actor, cd, bb != nullptr, es, a, b, r, csV, grp.breastOk ? grp.breastCup : 0.f);

        float      bfX  = 0.f, bfDeep = 0.f;
        const bool bfOn = buttCol && Wp4ButtBlockerFit(actor, cd, bb != nullptr, es, a, b, r, &bfX, &bfDeep);
        if (dgChild) DressGate::NoteRoofWritten(actor, i, dgDrop * es, a[2], b[2]);

        if (slot == 11 && cd.role == CapsuleDescriptor::Role::ClitoralHood) HoodDress(actor, id, i, bb, a, b, r);
        if (bb) {

            const float fin[7] = { a[0], a[1], a[2], b[0], b[1], b[2], r };
            float drift = 0.f;
            for (int c2 = 0; c2 < 7; ++c2)
                if (std::fabs(fin[c2] - cur[c2]) > drift) drift = std::fabs(fin[c2] - cur[c2]);
            std::memcpy(bb->last, fin, sizeof(fin));
            if (!(drift > 0.01f)) return false;
            WriteCapsule(cap, a, b, r);
            logger::debug("CapFix {:08X} gen={} APPLIED {} RT-pipeline baked (build x{:.4f}, es x{:.4f}) "
                          "A=[{:.2f} {:.2f} {:.2f}] B=[{:.2f} {:.2f} {:.2f}] r={:.2f}{}{}{}",
                          id, gen, label, bb->build, es, a[0], a[1], a[2], b[0], b[1], b[2], r,
                          csOn ? fmt::format(" + centre slide ({:+.2f} {:+.2f} {:+.2f}) (HSB CENTRE)", csV[0], csV[1], csV[2]) : std::string(),
                          bfOn && bfDeep == 0.f ? fmt::format(" + her per-body pull {:.2f} u toward her hip (HBUTT FIT)", bfX)
                                                : (bfDeep != 0.f ? fmt::format(" + {:.2f} u deeper into her (her own-skin butt; HBUTT DEEP)", bfDeep) : std::string()),
                          ubIn != 0.f ? fmt::format(" + her Under Butt {:.2f} u into her thigh on its source (HBUTT UNDER)", ubIn) : std::string());
            return true;
        }

        if (std::fabs(a[0] - b[0]) < 0.01f && std::fabs(a[1] - b[1]) < 0.01f && std::fabs(a[2] - b[2]) < 0.01f)
            b[2] += 0.15f;
        WriteCapsule(cap, a, b, r);
        logger::debug("CapFix {:08X} gen={} APPLIED {} RT-pipeline {} (es x{:.4f}) A=[{:.2f} {:.2f} {:.2f}] B=[{:.2f} {:.2f} {:.2f}] r={:.2f}",
                      id, gen, label, haveNpc ? "npcCap" : "knob", es, a[0], a[1], a[2], b[0], b[1], b[2], r);
        return true;
    }

    static std::unordered_map<std::uint32_t, WcGroupNote> s_wcGroup;
    static void Wp4GroupPack(const WcGroupNote& g, float o[32])
    {
        int i = 0;
        o[i++] = g.breastDressed ? 1.f : 0.f; o[i++] = g.breastOk ? 1.f : 0.f; o[i++] = g.breastK;
        for (int ax = 0; ax < 3; ++ax) o[i++] = g.breastT[ax];
        for (int s = 0; s < 2; ++s) {
            o[i++] = g.breastCOk[s] ? 1.f : 0.f;
            for (int ax = 0; ax < 3; ++ax) o[i++] = g.breastC[s][ax];
        }
        o[i++] = g.buttDressed ? 1.f : 0.f; o[i++] = g.buttOk ? 1.f : 0.f; o[i++] = g.buttKOk ? 1.f : 0.f; o[i++] = g.buttK;
        for (int ax = 0; ax < 3; ++ax) o[i++] = g.buttT[ax];
        for (int s = 0; s < 2; ++s) {
            o[i++] = g.buttCOk[s] ? 1.f : 0.f;
            for (int ax = 0; ax < 3; ++ax) o[i++] = g.buttC[s][ax];
        }
        o[i++] = g.breastLatched ? 1.f : 0.f; o[i++] = g.buttLatched ? 1.f : 0.f;
        while (i < 32) o[i++] = 0.f;
    }
    static void Wp4GroupNoteWrite(RE::Actor* actor, int slot, const RegionData* rd, Wp4Groups& grp)
    {
        Wp4ComputeGroups(actor, rd, grp);
        WcGroupNote& o = s_wcGroup[actor->GetFormID()];
        WcGroupNote  n = o;
        if (slot == 6) {
            n.breastDressed = true;
            n.breastOk      = grp.breastOk;
            n.breastK       = grp.breastK;
            n.breastLatched = rd != nullptr;
            for (int ax = 0; ax < 3; ++ax) n.breastT[ax] = grp.breastT[ax];
            for (int s = 0; s < 2; ++s) {
                n.breastCOk[s] = grp.cOk[0][s];
                for (int ax = 0; ax < 3; ++ax) n.breastC[s][ax] = grp.c[0][s][ax];
            }
        } else {
            n.buttDressed = true;
            n.buttOk      = grp.buttOk;
            n.buttKOk     = grp.buttKOk;
            n.buttK       = grp.buttK;
            n.buttLatched = rd != nullptr;
            for (int ax = 0; ax < 3; ++ax) n.buttT[ax] = grp.buttT[ax];
            for (int s = 0; s < 2; ++s) {
                n.buttCOk[s] = grp.cOk[1][s];
                for (int ax = 0; ax < 3; ++ax) n.buttC[s][ax] = grp.c[1][s][ax];
            }
        }
        float pn[32], po[32];
        Wp4GroupPack(n, pn);
        Wp4GroupPack(o, po);
        if (std::memcmp(pn, po, sizeof pn) != 0) {
            n.seq = o.seq + 1;
            o     = n;
        }
    }
    bool WcGroupOf(std::uint32_t id, WcGroupNote& out)
    {
        const auto it = s_wcGroup.find(id);
        if (it == s_wcGroup.end()) {
            out = WcGroupNote{};
            return false;
        }
        out = it->second;
        return true;
    }

    static constexpr int kRsPackN = 128;
    static void RsPack(const RegionData* d, float o[kRsPackN])
    {
        for (int k = 0; k < kRsPackN; ++k) o[k] = 0.f;
        if (!d || !d->latched) return;
        const auto b = [](bool v) { return v ? 1.f : 0.f; };
        int        i = 0;
        o[i++] = 1.f;
        o[i++] = b(d->measOk);
        o[i++] = b(d->male);
        o[i++] = b(d->neutSculpt);
        o[i++] = b(d->kidInert);
        for (float v : d->net) o[i++] = v;
        o[i++] = d->headRaw;
        o[i++] = d->headRef;
        o[i++] = static_cast<float>(d->headSrc);
        for (float v : d->meshGirth) o[i++] = v;
        o[i++] = d->meshBreastZ;
        o[i++] = d->meshBreastCup;
        o[i++] = d->meshBreastAbsY;
        o[i++] = d->meshButtAbsY;
        o[i++] = static_cast<float>(d->meshVC);
        o[i++] = b(d->meshSampled);
        for (int m = 0; m < 11; ++m) {
            o[i++] = b(d->lmOk[m]);
            for (int ax = 0; ax < 3; ++ax) o[i++] = d->lmPos[m][ax];
        }
        for (int ax = 0; ax < 3; ++ax) o[i++] = d->lmButt[ax];
        o[i++] = b(d->lmButtOk);
        o[i++] = d->lmBreastDist;
        o[i++] = d->lmCup;
        o[i++] = d->lmSag;
        o[i++] = b(d->lmBreastOk);
        for (int ax = 0; ax < 3; ++ax) o[i++] = d->lmNose[ax];
        o[i++] = b(d->lmNoseOk);
        for (int ax = 0; ax < 3; ++ax) o[i++] = d->lmChin[ax];
        o[i++] = b(d->lmChinOk);
        o[i++] = d->noseChin;
        o[i++] = b(d->noseChinOk);
        o[i++] = d->eyeSpacing;
        o[i++] = b(d->eyeOk);
        o[i++] = static_cast<float>(d->eyeNv);
        o[i++] = d->headBoundR;
        o[i++] = b(d->headBoundOk);
        o[i++] = static_cast<float>(d->headBoundNv);
        o[i++] = static_cast<float>(d->headBoundSrc);
        o[i++] = d->headNodeScale;
        o[i++] = b(d->diskSrc);
        o[i++] = static_cast<float>(d->ringProfVer);
        {
            float nqd, nqw, ndy;
            NeckRatios(d, nqd, nqw, ndy);
            o[i++] = static_cast<float>(d->neckSrc);
            o[i++] = nqd;
            o[i++] = nqw;
            o[i++] = ndy;
        }
    }
    struct RsSeqNote {
        float         pack[kRsPackN]{};
        std::uint32_t seq{ 0 };
        bool          seen{ false };
    };
    static std::unordered_map<std::uint32_t, RsSeqNote> s_rsSeq;

    std::uint32_t ReShapeSeqOf(std::uint32_t id)
    {
        const auto it = s_regionRatio.find(id);
        float      p[kRsPackN];
        RsPack(it != s_regionRatio.end() ? &it->second : nullptr, p);
        RsSeqNote& n = s_rsSeq[id];
        if (!n.seen || std::memcmp(p, n.pack, sizeof p) != 0) {
            if (n.seen) ++n.seq;
            std::memcpy(n.pack, p, sizeof p);
            n.seen = true;
        }
        return n.seq;
    }

    std::uint32_t WcComBits(RE::Actor* actor)
    {
        const bool          ruleOn = ObjectHold::ComReShapeOn() && !(IsMaleShape(actor) && !ObjectHold::ComReShapeMenOn());
        const std::uint32_t spine  = ruleOn ? static_cast<std::uint32_t>(ObjectHold::ComReShapeSpineMode()) << 2 : 0u;

        const int           srs  = ObjectHold::SpineReShapeSidesMode();
        const std::uint32_t ring = (static_cast<std::uint32_t>(srs) << 4) | ((srs >= 1 && ObjectHold::SpineReShapeBackOn()) ? 64u : 0u) |
                                   ((ruleOn && ObjectHold::ComReShapeSpineMode() == 2 && ObjectHold::ComReShapeSidesMode() == 2) ? 128u : 0u);

        const int           nrs  = ObjectHold::NeckReShapeMode();
        const std::uint32_t neck = nrs >= 1 ? ((static_cast<std::uint32_t>(nrs) << 8) | ((IsMaleShape(actor) && ObjectHold::NeckReShapeMenOn()) ? 1024u : 0u) |
                                               (ObjectHold::NeckReShapeEstimateOn() ? 2048u : 0u))
                                            : 0u;
        return (ObjectHold::ComReShapeOn() ? 1u : 0u) | ((IsMaleShape(actor) && ObjectHold::ComReShapeMenOn()) ? 2u : 0u) | spine | ring | neck;
    }

    struct RowFitResult {
        std::atomic<bool>       ready{ false }, failed{ false };
        BodyDiskCore::RowFitOut fit;
        float                   padOk{ 0.f };
        float                   pad[4]{};
        float                   grpOut{ 0.f };
        double                  us{ 0.0 };

        bool                    coverOn{ false };
        BodyDiskCore::CoverOut  cov{};
        float                   hardR{ -1.f };
    };
    struct FitShare {
        std::shared_ptr<const void>   hull;
        int                           kind{ 0 };
        float                         in[16]{};
        std::shared_ptr<RowFitResult> res;
        float                         band{ 0.f };
    };
    static std::unordered_map<std::uint64_t, FitShare> s_fitShare;
    static std::uint64_t FitShareKey(int a_kind, std::uint32_t a_sig, std::size_t a_n, const float* a_in, int a_nIn)
    {
        std::uint64_t h   = 1469598103934665603ull;
        const auto    mix = [&h](std::uint32_t u) {
            for (int k = 0; k < 4; ++k) { h ^= (u >> (8 * k)) & 0xFFu; h *= 1099511628211ull; }
        };
        mix(static_cast<std::uint32_t>(a_kind));
        mix(a_sig);
        mix(static_cast<std::uint32_t>(a_n));
        for (int i = 0; i < a_nIn; ++i) {
            std::uint32_t u;
            std::memcpy(&u, &a_in[i], 4);
            mix(u);
        }
        return h;
    }

    template <class H>

    static std::shared_ptr<RowFitResult> PostRowFit(const std::shared_ptr<const H>& a_h, int a_kind, const float a_in[16], bool& a_shared, float a_band = 0.f)
    {
        a_shared = false;
        std::uint64_t key = FitShareKey(a_kind, a_h->sig, a_h->px.size(), a_in, 16);
        if (a_kind & 8) {
            std::uint32_t u;
            std::memcpy(&u, &a_band, 4);
            for (int k = 0; k < 4; ++k) { key ^= (u >> (8 * k)) & 0xFFu; key *= 1099511628211ull; }
        }
        if (auto it = s_fitShare.find(key); it != s_fitShare.end() && it->second.kind == a_kind && it->second.res &&
                                            std::memcmp(it->second.in, a_in, sizeof it->second.in) == 0 && !it->second.res->failed.load(std::memory_order_acquire) &&
                                            std::memcmp(&it->second.band, &a_band, sizeof a_band) == 0) {
            const H* other = static_cast<const H*>(it->second.hull.get());
            bool     same  = other == a_h.get();
            if (!same) {
                if constexpr (std::is_same_v<H, BodyDiskCore::HipHull>) same = BodyDiskCore::HipHullSame(*other, *a_h);
                else same = BodyDiskCore::ButtHullSame(*other, *a_h);
            }
            if (same) {
                a_shared = other != a_h.get();
                return it->second.res;
            }
        }
        auto                    res = std::make_shared<RowFitResult>();
        BodyDiskCore::ButtFitIn in;
        std::memcpy(in.a, a_in, sizeof in.a);
        std::memcpy(in.b, a_in + 3, sizeof in.b);
        in.r    = a_in[6];
        in.outU = a_in[7];
        in.side = a_in[8] < 0.f ? -1 : 1;
        in.allowInside = (a_kind & 4) != 0;
        std::array<float, 7> today{};
        std::memcpy(today.data(), a_in + 9, sizeof(float) * 7);
        std::shared_ptr<const H> hull = a_h;
        const bool posted = WcBody::PostFitJob(
            [hull, in, res, today, a_kind, a_band]() {
                const auto t0 = std::chrono::steady_clock::now();
                if constexpr (std::is_same_v<H, BodyDiskCore::HipHull>) {
                    const bool front = (a_kind & 3) == 2;

                    if (a_kind & 8) {
                        BodyDiskCore::RowFitOut hard;
                        BodyDiskCore::HipRowFit(*hull, in, hard, front ? BodyDiskCore::kFootFront : BodyDiskCore::kFootSide);
                        const float td[7]  = { hard.a[0], hard.a[1], hard.a[2], hard.b[0], hard.b[1], hard.b[2], hard.ok ? hard.r : -1.f };
                        const float shift  = (in.allowInside && std::isfinite(in.outU) && in.outU < 0.f) ? -in.outU : 0.f;
                        res->hardR   = hard.ok ? hard.r : -1.f;
                        res->coverOn = true;
                        BodyDiskCore::HipRowFitCover(*hull, in, front ? BodyDiskCore::kFootFront : BodyDiskCore::kFootSide, a_band, shift, td, res->fit, res->cov,
                                                     (a_kind & 4) == 0);
                    } else
                        BodyDiskCore::HipRowFit(*hull, in, res->fit, front ? BodyDiskCore::kFootFront : BodyDiskCore::kFootSide);
                    const BodyDiskCore::SlabView v = BodyDiskCore::ViewOf(*hull);
                    float      d50 = 0.f, d90 = 0.f, f50 = 0.f, f90 = 0.f;
                    const bool okD = !front && BodyDiskCore::PadOverOutline(v, today.data(), today.data() + 3, today[6], in.side, d50, d90);
                    const bool okF = !front && res->fit.ok && BodyDiskCore::PadOverOutline(v, res->fit.a, res->fit.b, res->fit.r, in.side, f50, f90);
                    res->padOk  = okD ? (okF ? 2.f : 1.f) : 0.f;
                    res->pad[0] = d50;
                    res->pad[1] = d90;
                    res->pad[2] = okF ? f50 : d50;
                    res->pad[3] = okF ? f90 : d90;
                } else {

                    if (a_kind & 8) {
                        BodyDiskCore::RowFitOut hard;
                        BodyDiskCore::ButtRowFitRings(*hull, in, hard);
                        const float td[7]  = { hard.a[0], hard.a[1], hard.a[2], hard.b[0], hard.b[1], hard.b[2], hard.ok ? hard.r : -1.f };
                        const float shift  = (in.allowInside && std::isfinite(in.outU) && in.outU < 0.f) ? -in.outU : 0.f;
                        res->hardR   = hard.ok ? hard.r : -1.f;
                        res->coverOn = true;
                        BodyDiskCore::ButtRowFitCost(*hull, in, a_band, shift, td, res->fit, res->cov);
                    } else
                        BodyDiskCore::ButtRowFitRings(*hull, in, res->fit);
                    res->grpOut = BodyDiskCore::ButtOutlineOut(*hull, today.data(), today.data() + 3, today[6]);
                }
                res->us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
                res->ready.store(true, std::memory_order_release);
            },
            [res]() { res->failed.store(true, std::memory_order_release); });
        if (!posted) return nullptr;
        FitShare& fs = s_fitShare[key];
        fs.hull      = hull;
        fs.kind      = a_kind;
        std::memcpy(fs.in, a_in, sizeof fs.in);
        fs.res = res;
        fs.band = a_band;
        return res;
    }

    static bool SameRowBits(const float a_A[3], const float a_B[3], float a_R, const float da[3], const float db[3], float dr)
    {
        return std::memcmp(a_A, da, sizeof(float) * 3) == 0 && std::memcmp(a_B, db, sizeof(float) * 3) == 0 && std::memcmp(&a_R, &dr, sizeof(float)) == 0;
    }
    template <class Memo>
    static void KeepLastAnswer(const Memo& a_m, std::shared_ptr<RowFitResult>& a_last, float a_A[3], float a_B[3], float& a_R)
    {
        if (a_m.valid && a_m.res && a_m.res->ready.load(std::memory_order_acquire) && a_m.res->fit.ok) {
            a_last = a_m.res;
            std::memcpy(a_A, a_m.rowA, sizeof(float) * 3);
            std::memcpy(a_B, a_m.rowB, sizeof(float) * 3);
            a_R = a_m.rowR;
        } else if (a_m.last) {
            a_last = a_m.last;
            std::memcpy(a_A, a_m.lastA, sizeof(float) * 3);
            std::memcpy(a_B, a_m.lastB, sizeof(float) * 3);
            a_R = a_m.lastRR;
        }
    }

    struct HipFitMemo {
        bool                          valid{ false }, said{ false }, shared{ false };
        std::uint32_t                 ver{ 0 };
        float                         outU{ 0.f };
        float                         rowA[3]{}, rowB[3]{}, rowR{ 0.f };
        std::shared_ptr<RowFitResult> res;

        std::shared_ptr<RowFitResult> last;
        float                         lastA[3]{}, lastB[3]{}, lastRR{ 0.f };

        bool                          cover{ false };
        float                         band{ 0.f };
    };

    static std::unordered_map<std::uint32_t, std::array<HipFitMemo, 16>> s_hipFit;

    static bool WcHipFitRow(RE::Actor* actor, int a_slot, const char* a_role, int a_region, char side, const float da[3], const float db[3], float dr, float a[3],
                            float b[3], float& r, WcRowNote& nt, bool a_named = false, float a_namedOutU = 0.f)
    {
        nt.hipTried            = true;
        const std::uint32_t id = actor->GetFormID();
        if (!RtBakedFamily(actor)) { nt.hipWhy = "not a rebuilt (RT) family"; return false; }
        const auto        it = s_regionRatio.find(id);
        const RegionData* rd = (it != s_regionRatio.end() && it->second.latched) ? &it->second : nullptr;
        if (!rd) { nt.hipWhy = "no ReShape record yet"; return false; }
        if (rd->male || rd->kidInert) { nt.hipWhy = rd->male ? "a man (the hip fit is the women's)" : "a child"; return false; }
        if (!rd->hipHull) { nt.hipWhy = rd->diskSrc ? "her disk read built no hip outline" : "a LIVE record (no disk read): no outline"; return false; }
        if (!(a_named && V8Rule::HipSlotIsFront(a_slot)) && side != 'R' && side != 'L') { nt.hipWhy = "a centre row"; return false; }
        if (a_slot < 0 || a_slot > (a_named ? V8Rule::kHipSlots - 1 : 5)) { nt.hipWhy = "not a hip row"; return false; }
        const float                    outU  = a_named ? a_namedOutU : ObjectHold::WcHipFitOutU();

        const bool                     cover = a_named ? ObjectHold::WcSkinRowCoverOn() : (a_slot >= 0 && a_slot <= 3 && ObjectHold::WcHipFitCoverOn());
        const float                    coverBand = cover ? ObjectHold::WcHipFitOutU() : 0.f;

        const bool                     com   = a_slot == V8Rule::kHipSlotPelvis;
        const bool                     waist = a_slot == 4 || a_slot == 5 || a_slot == V8Rule::kHipSlotWaistFront;
        const int                      bone  = com ? 11 : (waist ? 4 : 8);
        const BodyDiskCore::RingFrame& frame = com ? BodyDiskCore::kRingRt[3] : (waist ? BodyDiskCore::kRingRt[0] : BodyDiskCore::kThighRt[side == 'L' ? 1 : 0]);
        HipFitMemo&                    mm    = s_hipFit[id][static_cast<std::size_t>(a_named ? 6 + a_slot : a_slot)];
        if (!mm.valid || mm.ver != rd->hipHullVer || mm.outU != outU || std::memcmp(mm.rowA, da, sizeof mm.rowA) != 0 ||
            std::memcmp(mm.rowB, db, sizeof mm.rowB) != 0 || mm.rowR != dr ||
            mm.cover != cover || std::memcmp(&mm.band, &coverBand, sizeof coverBand) != 0) {
            float in[16];
            BodyDiskCore::RingToBind(frame, da, in);
            BodyDiskCore::RingToBind(frame, db, in + 3);
            in[6] = dr;
            in[7] = outU;
            in[8] = side == 'L' ? -1.f : 1.f;

            float ta[3], tb[3], tr = dr;
            std::memcpy(ta, da, sizeof ta);
            std::memcpy(tb, db, sizeof tb);
            Wp4ScaleShape(actor, bone, a_region, false, 1.f, ta, tb, &tr);
            BodyDiskCore::RingToBind(frame, ta, in + 9);
            BodyDiskCore::RingToBind(frame, tb, in + 12);
            in[15] = tr;

            std::shared_ptr<RowFitResult> kl;
            float                         kA[3]{}, kB[3]{}, kR = 0.f;
            if (a_named && ObjectHold::WcFitKeepLastOn()) KeepLastAnswer(mm, kl, kA, kB, kR);
            mm       = HipFitMemo{};
            if (kl) {
                mm.last = std::move(kl);
                std::memcpy(mm.lastA, kA, sizeof mm.lastA);
                std::memcpy(mm.lastB, kB, sizeof mm.lastB);
                mm.lastRR = kR;
            }
            mm.valid = true;
            mm.ver   = rd->hipHullVer;
            mm.outU  = outU;
            std::memcpy(mm.rowA, da, sizeof mm.rowA);
            std::memcpy(mm.rowB, db, sizeof mm.rowB);
            mm.rowR = dr;
            mm.cover = cover;
            mm.band  = coverBand;
            mm.res  = PostRowFit<BodyDiskCore::HipHull>(rd->hipHull, (a_named && V8Rule::HipSlotIsFront(a_slot) ? 2 : 1) | (a_named ? 4 : 0) | (cover ? 8 : 0), in, mm.shared,
                                                       coverBand);
        }
        const char* nm = actor->GetName();
        if (!mm.res) {
            if (!mm.said) {
                logger::warn("HIPFIT {:08X} '{}' {} {}: NOT fitted - the fit worker cannot work (no thread) -> her data row as today (fail closed)", id,
                             nm ? nm : "?", side, a_role ? a_role : "?");
                mm.said = true;
            }
            nt.hipWhy = "the fit worker cannot work: today's row (fail closed)";
            return false;
        }
        if (mm.res->failed.load(std::memory_order_acquire)) {
            if (!mm.said) {
                logger::warn("HIPFIT {:08X} '{}' {} {}: NOT fitted - the fit FAULTED on the worker -> her data row as today (fail closed)", id, nm ? nm : "?", side,
                             a_role ? a_role : "?");
                mm.said = true;
            }
            nt.hipWhy = "the fit faulted on the worker: today's row (fail closed)";
            return false;
        }
        if (!mm.res->ready.load(std::memory_order_acquire)) {
            nt.hipWhy     = "fitting on the worker: today's row until its answer lands";
            nt.hipPending = true;

            if (a_named && ObjectHold::WcFitKeepLastOn()) {
                const RowFitResult* lr  = nullptr;
                const char*         src = nullptr;
                if (a_slot >= 0 && a_slot <= 5) {
                    const HipFitMemo& um = s_hipFit[id][static_cast<std::size_t>(a_slot)];
                    if (um.valid && um.res && um.res->ready.load(std::memory_order_acquire) && um.res->fit.ok && SameRowBits(um.rowA, um.rowB, um.rowR, da, db, dr)) {
                        lr  = um.res.get();
                        src = "her un-named fit of that row";
                    }
                }
                if (!lr && mm.last && mm.last->fit.ok && SameRowBits(mm.lastA, mm.lastB, mm.lastRR, da, db, dr)) {
                    lr  = mm.last.get();
                    src = "its last named fit";
                }
                if (lr) {
                    BodyDiskCore::RingFromBind(frame, lr->fit.a, a);
                    BodyDiskCore::RingFromBind(frame, lr->fit.b, b);
                    r          = lr->fit.r;
                    nt.hipWhy  = "fitting on the worker: standing on its last fit until its answer lands";
                    nt.hipLast = true;
                    nt.lastR   = lr->fit.r;
                    nt.lastSrc = src;
                    return true;
                }
            }
            return false;
        }
        const BodyDiskCore::RowFitOut& fo = mm.res->fit;
        nt.hipPadOk = mm.res->padOk > 0.f;
        std::memcpy(nt.hipPad, mm.res->pad, sizeof nt.hipPad);
        if (!mm.said) {
            const BodyDiskCore::HipHull& hh = *rd->hipHull;
            if (!TestSeq::Running()) {}
            else if (fo.ok)
                logger::info("HIPFIT {:08X} '{}' {} {}: FITTED to her body ON THE FIT WORKER - her disk body '{}' (hip outline: {} slabs, {} samples, ver {}{}) | "
                             "data r {:.2f} -> fitted r {:.2f} bind (x{:.3f}), moved ({:+.2f} {:+.2f} {:+.2f}) u, turned {:+.1f} / {:+.1f} deg (pitch / yaw) | "
                             "outside her outline: data {:+.2f} -> fitted {:+.2f} u bind (wcHipFitOutU {:.2f}) | her hip side within 0.5 u: data {:.0f} % -> fitted "
                             "{:.0f} % | {} rings ({} samples): {} footprint points, {} in the window, {} evals + {} polish on the full outline, {:.0f} us{}",
                             id, nm ? nm : "?", side, a_role ? a_role : "?", rd->meshName, hh.nSlabs, hh.px.size(), rd->hipHullVer,
                             mm.shared ? ", the SAME fit as another NPC on this body" : "", dr, fo.r, fo.s, fo.t[0], fo.t[1], fo.t[2], fo.pitch, fo.yaw,
                             fo.outData, fo.outFit, outU, fo.contactData, fo.contactFit, fo.rings, fo.searchN, fo.footN, fo.consN, fo.evals, fo.polishEvals,
                             mm.res->us, a_named ? fmt::format(" | NAMED hug row (RWAPI v8 slot 21): its inset {:.2f} u inside her outline, the {} footprint", -outU,
                                                               V8Rule::HipSlotIsFront(a_slot) ? "FRONT" : "side")
                                                 : std::string());
            else
                logger::info("HIPFIT {:08X} '{}' {} {}: NOT fitted ({}) -> her data row as today | her disk body '{}' (hip outline: {} slabs, {} samples, ver {}) | "
                             "{} footprint points on {} rings | {:.0f} us on the fit worker",
                             id, nm ? nm : "?", side, a_role ? a_role : "?", fo.why, rd->meshName, hh.nSlabs, hh.px.size(), rd->hipHullVer, fo.footN, fo.rings,
                             mm.res->us);

            if (TestSeq::Running() && mm.res->coverOn && fo.ok)
                logger::info("HIPCOVER {:08X} '{}' {} {}: the COVER fit ({}: {} - up to {:.2f} u past {} free, + its overhang over her outline) | her {} INSIDE the World Collider: data {:.0f} % / today's fit {:.0f} % (r {:.2f}) -> NEW {:.0f} % (r {:.2f}, x{:.3f}, moved {:.2f} u) | her "
                             "skin out > 0.3 u {:.0f} / {:.0f} -> {:.0f} % | skin out max {:.2f} / {:.2f} -> {:.2f} u | the World Collider past her outline max {:.2f} / {:.2f} -> "
                             "{:.2f} u | {} of her outline samples ({} read), {} in the window ({} read), {} evals | {:.0f} us on the fit worker (both fits)",
                             id, nm ? nm : "?", side, a_role ? a_role : "?", a_named ? "wcSkinRowCover 1, NAMED" : "wcHipFitCover 1",
                             a_named ? "the breast's formula: her skin out of it x10" : "TF1's route (c) cost: her skin out of it x1, the overhang x2", coverBand,
                             a_named ? fmt::format("the inset ({:.2f} u inside her)", -outU) : std::string("her skin"),
                             V8Rule::HipSlotIsFront(a_slot) && a_named ? "front" : "hip side", mm.res->cov.covData, mm.res->cov.covToday, mm.res->hardR, mm.res->cov.covFit,
                             fo.r, fo.s, mm.res->cov.move, mm.res->cov.out03Data, mm.res->cov.out03Today, mm.res->cov.out03Fit, mm.res->cov.outMaxData,
                             mm.res->cov.outMaxToday, mm.res->cov.outMaxFit, mm.res->cov.pastMaxData, mm.res->cov.pastMaxToday, mm.res->cov.pastMaxFit, mm.res->cov.pts,
                             mm.res->cov.used, mm.res->cov.win, mm.res->cov.usedWin, fo.evals, mm.res->us);
            mm.said = true;
        }
        if (!fo.ok) { nt.hipWhy = fo.why; return false; }
        BodyDiskCore::RingFromBind(frame, fo.a, a);
        BodyDiskCore::RingFromBind(frame, fo.b, b);
        r         = fo.r;
        nt.hipFit = true;
        nt.hipS   = fo.s;
        nt.hipOut = fo.outFit;
        if (a_named) {
            nt.hipNamed       = true;
            nt.hipAskOutU     = outU;
            nt.hipDataR       = dr;
            nt.hipFitR        = fo.r;
            nt.hipOutData     = fo.outData;
            nt.hipContactData = fo.contactData;
            nt.hipContactFit  = fo.contactFit;
        }
        return true;
    }

    std::uint32_t WcHipStamp(RE::Actor* actor, float* a_outU, std::uint32_t* a_ready)
    {
        if (a_outU) *a_outU = 0.f;
        if (a_ready) *a_ready = 0u;

        const bool coverNow = ObjectHold::WcHipFitCoverOn();
        if (!actor || (ObjectHold::WcHipFitLevel() < 1 && !RigWorld::HugHipsFor(actor->GetFormID()) && !ObjectHold::WcHipTopRuleOn() && !coverNow)) return 0u;
        if (a_outU) *a_outU = ObjectHold::WcHipFitOutU();
        const std::uint32_t id  = actor->GetFormID();
        const auto          it  = s_regionRatio.find(id);
        const bool          rdOk = it != s_regionRatio.end() && it->second.latched && it->second.hipHull;
        const std::uint32_t ver = rdOk ? (it->second.hipHullVer & 0x3FFFFFFFu) : 0u;

        const float         outNow = ObjectHold::WcHipFitOutU();
        if (a_ready && rdOk)
            if (const auto h = s_hipFit.find(id); h != s_hipFit.end())
                for (int s = 0; s < 4; ++s) {
                    const HipFitMemo& m = h->second[static_cast<std::size_t>(s)];
                    if (m.valid && m.res && m.ver == it->second.hipHullVer && m.outU == outNow && m.cover == coverNow &&
                        (m.res->ready.load(std::memory_order_acquire) || m.res->failed.load(std::memory_order_acquire))) *a_ready |= 1u << s;
                }
        return 0x80000000u | (coverNow ? 0x40000000u : 0u) | ver;
    }

    std::uint32_t WcWaistStamp(RE::Actor* actor, std::uint32_t* a_ready)
    {
        if (a_ready) *a_ready = 0u;
        if (!actor || (ObjectHold::WcHipFitLevel() < 2 && !RigWorld::HugHipsFor(actor->GetFormID()))) return 0u;
        const std::uint32_t id  = actor->GetFormID();
        const auto          it  = s_regionRatio.find(id);
        const bool          rdOk = it != s_regionRatio.end() && it->second.latched && it->second.hipHull;
        const std::uint32_t ver = rdOk ? (it->second.hipHullVer & 0x3FFFFFFFu) : 0u;
        const float         outNow = ObjectHold::WcHipFitOutU();
        if (a_ready && rdOk)
            if (const auto h = s_hipFit.find(id); h != s_hipFit.end())
                for (int s = 4; s < 6; ++s) {
                    const HipFitMemo& m = h->second[static_cast<std::size_t>(s)];
                    if (m.valid && m.res && m.ver == it->second.hipHullVer && m.outU == outNow &&
                        (m.res->ready.load(std::memory_order_acquire) || m.res->failed.load(std::memory_order_acquire))) *a_ready |= 1u << s;
                }
        return 0x80000000u | ver;
    }

    struct EpFitJob {
        std::atomic<bool>               ready{ false }, failed{ false };
        std::vector<WcEpFit::Row>       set;
        std::vector<GrabDiag::EpRowIn>  in;
        std::vector<int>                setOfRow;
        std::vector<std::int8_t>        what;
        WcEpFit::Opt                    opt;
        WcEpFit::Result                 res;
        std::shared_ptr<const WcEpFit::Skin> skin;
        double                          us{ 0.0 };
        std::uint32_t                   seq{ 0 };
        const char*                     famKey{ nullptr };
    };
    struct EpFitMemo {
        bool                      valid{ false }, said{ false };
        std::uint64_t             key{ 0 };
        std::uint32_t             seq{ 0 };
        const char*               famKey{ nullptr };
        bool                      shared{ false };
        std::shared_ptr<EpFitJob> pend, landed;
    };
    static std::unordered_map<std::uint32_t, EpFitMemo>      s_epFit;
    static std::unordered_map<std::uint64_t, std::weak_ptr<EpFitJob>> s_epShare;
    static std::uint32_t s_epSeq = 0;
    static const BodyDiskCore::RingFrame& EpFrameOf(int a_slot, char a_side)
    {
        return a_slot == 11 ? BodyDiskCore::kRingRt[3] : a_slot == 4 ? BodyDiskCore::kRingRt[0] : a_slot == 5 ? BodyDiskCore::kRingRt[1]
             : a_slot == 6 ? BodyDiskCore::kRingRt[2] : BodyDiskCore::kThighRt[a_side == 'L' ? 1 : 0];
    }

    static void EpStartOf(RE::Actor* actor, int slot, int region, int owner, float a[3], float b[3], float& r)
    {
        const float rb    = actor ? ObjectHold::RaceBiasOf(actor->GetRace()) : 1.f;
        const float es    = (std::isfinite(rb) && rb > 1e-3f) ? 1.f / rb : 1.f;
        const bool  wcCom = slot == 11 && region == BodyScale::kWaist && owner == 0;
        const bool  comOn = ObjectHold::ComReShapeOn() && !(IsMaleShape(actor) && !ObjectHold::ComReShapeMenOn());
        if (wcCom && comOn) {
            if (ObjectHold::ComReShapeSpineMode() == 2) Wp4SpineReShape(actor, slot, BodyScale::kWaist, false, es, a, b, &r);
            else Wp4ScaleShapeAbout(actor, slot, BodyScale::kWaist, false, es, 0.f, kComSpine0AxisY, a, b, &r);
        } else if (wcCom)
            Wp4ScaleShape(actor, slot, -1, false, es, a, b, &r);
        else if (owner == 0 && slot >= 4 && slot <= 6 && ObjectHold::SpineReShapeSidesMode() >= 1 && region >= 0 && region != BodyScale::kBreasts &&
                 region != BodyScale::kButt && RtBakedFamily(actor)) {
            const auto        itR = s_regionRatio.find(actor->GetFormID());
            const RegionData* rdR = (itR != s_regionRatio.end() && itR->second.latched) ? &itR->second : nullptr;
            Wp4RingReShape(actor, slot, region, es, 0.f, slot - 4, rdR, ObjectHold::SpineReShapeSidesMode() >= 2, ObjectHold::SpineReShapeBackOn(), a, b, &r, nullptr);
        } else
            Wp4ScaleShape(actor, slot, region, false, es, a, b, &r);
    }
    static void EpMix(std::uint64_t& h, std::uint32_t u)
    {
        for (int k = 0; k < 4; ++k) { h ^= (u >> (8 * k)) & 0xFFu; h *= 1099511628211ull; }
    }
    static void EpMixF(std::uint64_t& h, float f)
    {
        std::uint32_t u;
        std::memcpy(&u, &f, 4);
        EpMix(h, u);
    }
    static void EpMixD(std::uint64_t& h, double d)
    {
        std::uint64_t u;
        std::memcpy(&u, &d, 8);
        EpMix(h, static_cast<std::uint32_t>(u));
        EpMix(h, static_cast<std::uint32_t>(u >> 32));
    }
    static const char* EpKindName(int k)
    {
        return k == WcEpFit::kSide ? "side: each end across its axis" : k == WcEpFit::kCentreV ? "belly centre: forward / back, up / down at a cost"
             : k == WcEpFit::kCentreBar ? "pelvis bar: its ends mirrored, spread to her hip width" : k == WcEpFit::kButt ? "butt: its butt end free, its inner end a soft anchor" : "-";
    }

    static void EpSay(RE::Actor* actor, const EpFitJob& j, bool a_shared)
    {
        const char*         nm  = actor->GetName();
        const std::uint32_t id  = actor->GetFormID();
        const auto          say = [](const std::string& s) { if (TestSeq::Running()) logger::info("{}", s); else logger::debug("{}", s); };
        const WcEpFit::Result& R = j.res;
        if (!R.ok) {
            say(fmt::format("EPFIT {:08X} '{}': NOT fitted ({}) -> B98's fits for her (fail closed) | her skin {} vertices, her trunk outline {} skin samples | {:.0f} us on the fit worker",
                            id, nm ? nm : "?", R.why ? R.why : "?", R.skin, R.samples, j.us));
            return;
        }
        int nTwin = 0;
        for (std::size_t k = 0; k < j.what.size(); ++k) nTwin += (j.what[k] == 2 && R.rows[k].fitted) ? 1 : 0;
        say(fmt::format("EPFIT {:08X} '{}': her World Colliders FITTED TO HER NAKED SKIN ON THE FIT WORKER (wcEpFit 1, ONE job: {} fitted + {} mirrored, {} tries{}) | targets: average "
                        "+{:.2f} u, top {:.2f} u (wcEpAvgU / wcEpTopU), guard {} | her waist-pelvis-hip skin (z 58-88, {} samples): average {:+.2f} / 90 % {:+.2f} / worst {:+.2f} u, "
                        "covered {:.0f} %, in 0-0.5 u {:.0f} %, poking out at most {:.2f} u | left - right {:.3f} u (the mirror) | her trunk outline {} us{} ({} skin samples, {} "
                        "bridges dropped), fit {:.0f} us, measure {:.0f} us, job {:.0f} us{}",
                        id, nm ? nm : "?", R.nFit, nTwin, R.evals, j.seq ? fmt::format(", job #{}", j.seq) : std::string(), j.opt.avgT, j.opt.topT,
                        j.opt.ringGuard ? "above / below the axis too (wcEpRingGuard 1)" : "at the axis (wcEpRingGuard 0)", R.cloth.n, R.cloth.avg, R.cloth.p90, R.cloth.mx,
                        R.cloth.cov, R.cloth.inBand, R.cloth.poke, R.lrMax, static_cast<int>(R.usPool + 0.5), R.poolCached ? " (made earlier: shared)" : "", R.samples,
                        R.bridges, R.usFit, R.usMeasure, j.us, a_shared ? " | the SAME fit as another NPC on this body" : ""));
        for (std::size_t k = 0; k < j.set.size(); ++k) {
            if (j.what[k] == 0) continue;
            const WcEpFit::RowOut&  o  = R.rows[k];
            const GrabDiag::EpRowIn& in = j.in[k];
            if (!o.fitted) {
                say(fmt::format("EPFIT {:08X} '{}' {}: NOT fitted (only {} of her skin samples under it, 50 needed) -> her plain ReShape", id, nm ? nm : "?", in.role ? in.role : "?", o.nT));
                continue;
            }
            say(fmt::format("EPFIT {:08X} '{}' {} ({}{}): r {:.2f} -> {:.2f} bind, its points moved A {:.2f} / B {:.2f} u (from her ReShaped capsule) | the skin it covers ({}): "
                            "average {:+.2f} / 90 % {:+.2f} / worst {:+.2f} u, covered {:.0f} %, in 0-0.5 u {:.0f} % | left - right {:.3f} u{}",
                            id, nm ? nm : "?", in.role ? in.role : "?", j.what[k] == 2 ? "the exact mirror of its right twin" : EpKindName(in.kind),
                            in.inset != 0.f ? fmt::format(", NAMED: inset {:.2f} u", in.inset) : std::string(), j.set[k].c.r, o.c.r, o.moveA, o.moveB, o.own.n, o.own.avg,
                            o.own.p90, o.own.mx, o.own.cov, o.own.inBand, o.lr, in.kind == WcEpFit::kCentreV || in.kind == WcEpFit::kCentreBar ? " (on her midline)" : ""));
        }
    }
    void WcEpFitEnsure(RE::Actor* actor, const EpRowIn* a_rows, int a_n, const char* a_famKey, int a_famRows)
    {
        if (!actor) return;
        const std::uint32_t id = actor->GetFormID();
        const auto          drop = [&]() { s_epFit.erase(id); };
        if (!ObjectHold::WcEpFitOn() || !a_rows || a_n <= 0 || a_famRows <= 0) { drop(); return; }
        const auto        it = s_regionRatio.find(id);
        const RegionData* rd = (it != s_regionRatio.end() && it->second.latched) ? &it->second : nullptr;
        if (!rd || rd->male || rd->kidInert || !rd->epSkin || !RtBakedFamily(actor) || IsMaleShape(actor)) { drop(); return; }
        EpFitMemo& m = s_epFit[id];
        if (m.valid && m.famKey != a_famKey) m = EpFitMemo{};

        auto job      = std::make_shared<EpFitJob>();
        job->famKey   = a_famKey;
        job->skin     = rd->epSkin;
        job->setOfRow.assign(static_cast<std::size_t>(a_famRows), -1);
        int nFit = 0;
        for (int i = 0; i < a_n; ++i) {
            const EpRowIn& in = a_rows[i];
            if (in.row < 0 || in.row >= a_famRows || job->setOfRow[static_cast<std::size_t>(in.row)] >= 0) continue;
            float sa[3], sb[3], sr = in.r;
            std::memcpy(sa, in.a, sizeof sa);
            std::memcpy(sb, in.b, sizeof sb);
            EpStartOf(actor, in.slot, in.region, in.owner, sa, sb, sr);
            const BodyDiskCore::RingFrame& f = EpFrameOf(in.slot, in.side);
            WcEpFit::Row w;
            BodyDiskCore::RingToBind(f, sa, w.c.a);
            BodyDiskCore::RingToBind(f, sb, w.c.b);
            w.c.r   = sr;
            w.kind  = in.kind;
            w.inset = in.kind >= 0 ? in.inset : 0.f;
            bool fine = std::isfinite(w.c.r) && w.c.r > 0.2f;
            for (int q = 0; q < 3; ++q) fine = fine && std::isfinite(w.c.a[q]) && std::isfinite(w.c.b[q]);
            if (!fine) continue;
            job->setOfRow[static_cast<std::size_t>(in.row)] = static_cast<int>(job->set.size());
            job->set.push_back(w);
            job->in.push_back(in);
            job->what.push_back(in.kind >= 0 ? 1 : 0);
            nFit += in.kind >= 0 ? 1 : 0;
        }
        for (std::size_t k = 0; k < job->set.size(); ++k) {
            const int t = job->in[k].twinRow;
            if (job->set[k].kind < 0 || t < 0 || t >= a_famRows) continue;
            const int ti = job->setOfRow[static_cast<std::size_t>(t)];
            if (ti < 0 || job->set[static_cast<std::size_t>(ti)].kind >= 0) continue;
            job->set[k].twin = ti;
            job->what[static_cast<std::size_t>(ti)] = 2;
        }
        if (!nFit) { drop(); return; }
        job->opt.avgT      = ObjectHold::WcEpAvgU();
        job->opt.topT      = ObjectHold::WcEpTopU();
        job->opt.ringGuard = ObjectHold::WcEpRingGuardOn() ? 1 : 0;

        std::uint64_t key = 1469598103934665603ull;
        EpMix(key, job->skin->sig);
        EpMix(key, static_cast<std::uint32_t>(job->skin->x.size()));
        for (const char* p = a_famKey; p && *p; ++p) EpMix(key, static_cast<std::uint8_t>(*p));
        for (std::size_t k = 0; k < job->set.size(); ++k) {
            const WcEpFit::Row& w = job->set[k];
            for (int q = 0; q < 3; ++q) { EpMixF(key, w.c.a[q]); EpMixF(key, w.c.b[q]); }
            EpMixF(key, w.c.r);
            EpMix(key, static_cast<std::uint32_t>(w.kind + 1));
            EpMix(key, static_cast<std::uint32_t>(w.twin + 1));
            EpMixF(key, w.inset);
            EpMix(key, static_cast<std::uint32_t>(job->in[k].row));
        }
        EpMixD(key, job->opt.avgT);
        EpMixD(key, job->opt.topT);
        EpMix(key, static_cast<std::uint32_t>(job->opt.ringGuard));

        if (m.pend && m.pend->failed.load(std::memory_order_acquire)) {
            logger::warn("EPFIT {:08X} '{}': the endpoint fit FAULTED on the fit worker -> {} (fail closed)", id, actor->GetName() ? actor->GetName() : "?",
                         m.landed ? "her last landed answer stands" : "B98's fits for her");
            m.pend.reset();
        } else if (m.pend && m.pend->ready.load(std::memory_order_acquire)) {
            m.landed = std::move(m.pend);
            m.pend.reset();
            EpSay(actor, *m.landed, m.shared);
        }
        if (m.valid && m.key == key) return;

        m.valid  = true;
        m.key    = key;
        m.famKey = a_famKey;
        m.shared = false;
        const auto sh  = s_epShare.find(key);
        const auto shj = sh != s_epShare.end() ? sh->second.lock() : nullptr;
        if (shj && !shj->failed.load(std::memory_order_acquire) && shj->skin && (shj->skin == job->skin || WcEpFit::SkinSame(*shj->skin, *job->skin))) {
            m.shared = shj->skin != job->skin;
            if (shj->ready.load(std::memory_order_acquire)) {
                m.landed = shj;
                m.pend.reset();
                EpSay(actor, *m.landed, m.shared);
            } else
                m.pend = shj;
            ++m.seq;
            return;
        }
        job->seq = ++s_epSeq;
        std::shared_ptr<EpFitJob> j = job;
        const bool posted = WcBody::PostFitJob(
            [j]() {
                const auto t0 = std::chrono::steady_clock::now();
                WcEpFit::Run(*j->skin, j->set, j->opt, j->res, true);
                j->us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
                j->ready.store(true, std::memory_order_release);
            },
            [j]() { j->failed.store(true, std::memory_order_release); });
        if (!posted) {
            if (!m.said) {
                logger::warn("EPFIT {:08X} '{}': the fit worker cannot work (no thread) -> B98's fits for her (fail closed)", id, actor->GetName() ? actor->GetName() : "?");
                m.said = true;
            }
            m.valid = false;
            m.pend.reset();
            return;
        }
        m.pend = j;
        ++m.seq;
        s_epShare[key] = j;
    }

    std::uint32_t WcEpStamp(RE::Actor* actor)
    {
        if (!actor || !ObjectHold::WcEpFitOn()) return 0u;
        const std::uint32_t id = actor->GetFormID();
        std::uint64_t       h  = 1469598103934665603ull;
        EpMixF(h, ObjectHold::WcEpAvgU());
        EpMixF(h, ObjectHold::WcEpTopU());
        EpMix(h, ObjectHold::WcEpRingGuardOn() ? 1u : 0u);
        const auto it = s_regionRatio.find(id);
        EpMix(h, (it != s_regionRatio.end() && it->second.latched && it->second.epSkin) ? it->second.epSkinVer : 0u);
        if (const auto m = s_epFit.find(id); m != s_epFit.end()) {
            EpMix(h, m->second.valid ? 1u : 0u);
            EpMix(h, m->second.seq);
            EpMix(h, m->second.landed ? m->second.landed->seq + 1u : 0u);
            EpMix(h, m->second.pend ? ((m->second.pend->ready.load(std::memory_order_acquire) || m->second.pend->failed.load(std::memory_order_acquire)) ? 1u : 2u) : 0u);
        }
        return 0x80000000u | static_cast<std::uint32_t>((h ^ (h >> 32)) & 0x7FFFFFFFu);
    }

    static int WcEpFitRow(RE::Actor* actor, int a_row, int slot, char side, float a[3], float b[3], float& r, WcRowNote& nt, bool a_named, int a_owner)
    {
        if (!actor || !ObjectHold::WcEpFitOn()) return 0;
        const auto mit = s_epFit.find(actor->GetFormID());
        if (mit == s_epFit.end() || !mit->second.valid) return 0;
        const EpFitMemo& m  = mit->second;
        const EpFitJob*  lj = m.landed.get();
        const EpFitJob*  pj = m.pend.get();
        const int        li = (lj && a_row >= 0 && a_row < static_cast<int>(lj->setOfRow.size())) ? lj->setOfRow[static_cast<std::size_t>(a_row)] : -1;
        const int        pi = (pj && a_row >= 0 && a_row < static_cast<int>(pj->setOfRow.size())) ? pj->setOfRow[static_cast<std::size_t>(a_row)] : -1;
        const bool       inL = li >= 0 && lj->what[static_cast<std::size_t>(li)] != 0;
        const bool       inP = pi >= 0 && pj->what[static_cast<std::size_t>(pi)] != 0;
        if (inL && lj->res.ok) {
            const WcEpFit::RowOut& o = lj->res.rows[static_cast<std::size_t>(li)];
            if (!o.fitted) {
                nt.hipWhy  = "the endpoint fit: too little of her skin under it - her plain ReShape";
                nt.buttWhy = nt.hipWhy;
                return 1;
            }
            const float dr = r;
            float       da[3], db[3];
            std::memcpy(da, a, sizeof da);
            std::memcpy(db, b, sizeof db);
            const BodyDiskCore::RingFrame& f = EpFrameOf(slot, side);
            BodyDiskCore::RingFromBind(f, o.c.a, a);
            BodyDiskCore::RingFromBind(f, o.c.b, b);
            r = o.c.r;

            nt.hipTried = true;
            nt.hipFit   = true;
            nt.hipS     = dr > 0.f ? o.c.r / dr : 1.f;
            nt.hipOut   = static_cast<float>(o.own.mx);
            nt.hipWhy   = "FITTED by the endpoint fit (wcEpFit 1)";
            if (a_named) {
                nt.hipNamed       = true;
                nt.hipAskOutU     = -lj->in[static_cast<std::size_t>(li)].inset;
                nt.hipDataR       = dr;
                nt.hipFitR        = o.c.r;
                nt.hipOutData     = 0.f;
                nt.hipContactData = 0.f;
                nt.hipContactFit  = static_cast<float>(o.own.inBand);
            }
            if (a_owner == 2) {
                nt.buttFit     = true;
                nt.buttSide    = side;
                nt.buttNamed   = a_named;
                nt.buttS       = nt.hipS;
                nt.buttOut     = static_cast<float>(o.own.mx);
                nt.buttContact = static_cast<float>(o.own.inBand);
                const auto it = s_regionRatio.find(actor->GetFormID());
                if (it != s_regionRatio.end() && it->second.latched && it->second.buttHull) {
                    nt.buttHull    = it->second.buttHull;
                    nt.buttHullVer = it->second.buttHullVer;
                    BodyDiskCore::RingToBind(BodyDiskCore::kRingRt[3], da, nt.buttData);
                    BodyDiskCore::RingToBind(BodyDiskCore::kRingRt[3], db, nt.buttData + 3);
                    nt.buttData[6] = dr;
                    std::memcpy(nt.buttSkin, o.c.a, sizeof o.c.a);
                    std::memcpy(nt.buttSkin + 3, o.c.b, sizeof o.c.b);
                    nt.buttSkin[6] = o.c.r;
                }
            }
            return 2;
        }
        if (inL && !lj->res.ok && !inP) return 0;
        if (inP || inL) {
            nt.hipTried   = true;
            nt.hipPending = true;
            nt.hipWhy     = "fitting on the worker: the endpoint fit (her plain ReShape until it lands)";
            nt.buttWhy    = nt.hipWhy;
            return 1;
        }
        return 0;
    }

    struct ButtFitMemoW {
        bool                          valid{ false }, said{ false }, shared{ false };
        std::uint32_t                 ver{ 0 };
        float                         outU{ 0.f };
        float                         rowA[3]{}, rowB[3]{}, rowR{ 0.f };
        std::shared_ptr<RowFitResult> res;

        std::shared_ptr<RowFitResult> last;
        float                         lastA[3]{}, lastB[3]{}, lastRR{ 0.f };
        bool                          cost{ false };
    };

    static std::unordered_map<std::uint32_t, std::array<ButtFitMemoW, 4>> s_buttFitW;

    static std::uint32_t ButtWorkerReady(std::uint32_t a_id, std::uint32_t a_ver, float a_outU)
    {
        std::uint32_t m = 0;
        if (const auto w = s_buttFitW.find(a_id); w != s_buttFitW.end())
            for (int s = 0; s < 2; ++s) {
                const ButtFitMemoW& x = w->second[static_cast<std::size_t>(s)];
                if (x.valid && x.res && x.ver == a_ver && x.outU == a_outU && x.cost == ObjectHold::WcButtFitCostOn() &&
                    (x.res->ready.load(std::memory_order_acquire) || x.res->failed.load(std::memory_order_acquire))) m |= 1u << s;
            }
        return m;
    }

    static bool WcButtFitRowWorker(RE::Actor* actor, const RegionData* rd, char side, int si, float outU, const float da[3], const float db[3], float dr,
                                   float a[3], float b[3], float& r, WcRowNote& nt, bool a_named = false, bool a_cost = false)
    {
        const std::uint32_t id   = actor->GetFormID();
        ButtFitMemoW&       mm   = s_buttFitW[id][static_cast<std::size_t>(a_named ? 2 + si : si)];
        nt.buttNamed = a_named;
        const auto          bind = BodyDiskCore::kRingRt[3];
        if (!mm.valid || mm.ver != rd->buttHullVer || mm.outU != outU || std::memcmp(mm.rowA, da, sizeof mm.rowA) != 0 ||
            std::memcmp(mm.rowB, db, sizeof mm.rowB) != 0 || mm.rowR != dr ||
            mm.cost != a_cost) {
            float in[16];
            BodyDiskCore::RingToBind(bind, da, in);
            BodyDiskCore::RingToBind(bind, db, in + 3);
            in[6] = dr;
            in[7] = outU;
            in[8] = si ? -1.f : 1.f;
            BodyDiskCore::RingToBind(bind, a, in + 9);
            BodyDiskCore::RingToBind(bind, b, in + 12);
            in[15]   = r;

            std::shared_ptr<RowFitResult> kl;
            float                         kA[3]{}, kB[3]{}, kR = 0.f;
            if (a_named && ObjectHold::WcFitKeepLastOn()) KeepLastAnswer(mm, kl, kA, kB, kR);
            mm       = ButtFitMemoW{};
            if (kl) {
                mm.last = std::move(kl);
                std::memcpy(mm.lastA, kA, sizeof mm.lastA);
                std::memcpy(mm.lastB, kB, sizeof mm.lastB);
                mm.lastRR = kR;
            }
            mm.valid = true;
            mm.ver   = rd->buttHullVer;
            mm.outU  = outU;
            std::memcpy(mm.rowA, da, sizeof mm.rowA);
            std::memcpy(mm.rowB, db, sizeof mm.rowB);
            mm.rowR = dr;
            mm.cost = a_cost;
            mm.res  = PostRowFit<BodyDiskCore::ButtHull>(rd->buttHull, (a_named ? 4 : 0) | (a_cost ? 8 : 0), in, mm.shared,
                                                        a_cost ? ObjectHold::WcButtFitOutU() : 0.f);
        }
        const char* nm = actor->GetName();
        if (!mm.res || mm.res->failed.load(std::memory_order_acquire)) {
            if (!mm.said) {
                logger::warn("BUTTFIT {:08X} '{}' {}: NOT fitted - {} -> today's butt group row (fail closed)", id, nm ? nm : "?", side,
                             mm.res ? "the fit FAULTED on the worker" : "the fit worker cannot work (no thread)");
                mm.said = true;
            }
            nt.buttWhy = mm.res ? "the fit faulted on the worker" : "the fit worker cannot work";
            return false;
        }
        if (!mm.res->ready.load(std::memory_order_acquire)) { nt.buttWhy = "fitting on the worker: today's group row until its answer lands"; return false; }
        const BodyDiskCore::RowFitOut& fo = mm.res->fit;
        if (!mm.said) {
            const BodyDiskCore::ButtHull& bh = *rd->buttHull;

            if (mm.res->coverOn && fo.ok) {
                logger::info("BUTTFIT {:08X} '{}' {}: FITTED to her body ON THE FIT WORKER (wcButtFitCost 1 - the breast's formula: her skin out of it x10, up to {:.2f} u past {} "
                             "free, + its overhang over her outline) - her disk body '{}' (outline: {} slabs, {} samples, ver {}{}) | data r {:.2f} -> fitted r {:.2f} bind (x{:.3f}), "
                             "moved ({:+.2f} {:+.2f} {:+.2f}) u, turned {:+.1f} / {:+.1f} deg | outside her outline: data {:+.2f} / with today's group {:+.2f} -> fitted {:+.2f} u "
                             "bind | her butt's back within 0.5 u: data {:.0f} % -> fitted {:.0f} % | {} footprint points ({} read), {} in the window ({} read), {} evals, {:.0f} us "
                             "(both fits)",
                             id, nm ? nm : "?", side, ObjectHold::WcButtFitOutU(), a_named ? fmt::format("the inset ({:.2f} u inside her)", -outU) : std::string("her skin"),
                             rd->meshName, rd->buttHull->nSlabs, rd->buttHull->px.size(), rd->buttHullVer, mm.shared ? ", the SAME fit as another NPC on this body" : "", dr, fo.r,
                             fo.s, fo.t[0], fo.t[1], fo.t[2], fo.pitch, fo.yaw, fo.outData, mm.res->grpOut, fo.outFit, fo.contactData, fo.contactFit, fo.footN, mm.res->cov.used,
                             fo.consN, mm.res->cov.usedWin, fo.evals, mm.res->us);
                logger::info("BUTTCOVER {:08X} '{}' {}: her butt's back INSIDE the World Collider: data {:.0f} % / today's fit {:.0f} % (r {:.2f}) -> NEW {:.0f} % (r {:.2f}) | her "
                             "skin out > 0.3 u: {:.0f} / {:.0f} -> {:.0f} % | skin out max {:.2f} / {:.2f} -> {:.2f} u | the World Collider past her outline max {:.2f} / {:.2f} -> "
                             "{:.2f} u{} | {} of her outline samples",
                             id, nm ? nm : "?", side, mm.res->cov.covData, mm.res->cov.covToday, mm.res->hardR, mm.res->cov.covFit, fo.r, mm.res->cov.out03Data,
                             mm.res->cov.out03Today, mm.res->cov.out03Fit, mm.res->cov.outMaxData, mm.res->cov.outMaxToday, mm.res->cov.outMaxFit, mm.res->cov.pastMaxData,
                             mm.res->cov.pastMaxToday, mm.res->cov.pastMaxFit, a_named ? " (NAMED: a skirt names it)" : "", mm.res->cov.pts);
            } else if (fo.ok)
                logger::info("BUTTFIT {:08X} '{}' {}: FITTED to her body ON THE FIT WORKER (wcButtFitWorker 1) - her disk body '{}' (outline: {} slabs, {} samples, "
                             "ver {}{}) | data r {:.2f} -> fitted r {:.2f} bind (x{:.3f}), moved ({:+.2f} {:+.2f} {:+.2f}) u, turned {:+.1f} / {:+.1f} deg (pitch / "
                             "yaw) | outside her outline: data {:+.2f} / with today's group {:+.2f} -> fitted {:+.2f} u bind (wcButtFitOutU {:.2f}) | her butt's "
                             "back within 0.5 u: data {:.0f} % -> fitted {:.0f} % | {} rings ({} samples): {} footprint points, {} in the window, {} evals + {} "
                             "polish on the full outline, {:.0f} us",
                             id, nm ? nm : "?", side, rd->meshName, bh.nSlabs, bh.px.size(), rd->buttHullVer,
                             mm.shared ? ", the SAME fit as another NPC on this body" : "", dr, fo.r, fo.s, fo.t[0], fo.t[1], fo.t[2], fo.pitch, fo.yaw,
                             fo.outData, mm.res->grpOut, fo.outFit, outU, fo.contactData, fo.contactFit, fo.rings, fo.searchN, fo.footN, fo.consN, fo.evals,
                             fo.polishEvals, mm.res->us);
            else
                logger::info("BUTTFIT {:08X} '{}' {}: NOT fitted ({}) ON THE FIT WORKER -> today's butt group row | her disk body '{}' (outline: {} slabs, {} "
                             "samples, ver {}) | {} footprint points on {} rings | {:.0f} us",
                             id, nm ? nm : "?", side, fo.why, rd->meshName, bh.nSlabs, bh.px.size(), rd->buttHullVer, fo.footN, fo.rings, mm.res->us);
            mm.said = true;
        }
        if (!fo.ok) { nt.buttWhy = fo.why; return false; }
        BodyDiskCore::RingFromBind(bind, fo.a, a);
        BodyDiskCore::RingFromBind(bind, fo.b, b);
        r              = fo.r;
        nt.buttFit     = true;
        nt.buttS       = fo.s;
        nt.buttPitch   = fo.pitch;
        nt.buttYaw     = fo.yaw;
        nt.buttOut     = fo.outFit;
        nt.buttContact = fo.contactFit;
        for (int ax = 0; ax < 3; ++ax) nt.buttT[ax] = fo.t[ax];
        nt.buttHull    = rd->buttHull;
        nt.buttHullVer = rd->buttHullVer;
        BodyDiskCore::RingToBind(bind, da, nt.buttData);
        BodyDiskCore::RingToBind(bind, db, nt.buttData + 3);
        nt.buttData[6] = dr;
        std::memcpy(nt.buttSkin, fo.a, sizeof fo.a);
        std::memcpy(nt.buttSkin + 3, fo.b, sizeof fo.b);
        nt.buttSkin[6] = fo.r;
        return true;
    }

    std::shared_ptr<const BodyDiskCore::ButtHull> ButtHullOf(std::uint32_t a_actorId, std::uint32_t* a_ver)
    {
        if (a_ver) *a_ver = 0u;
        const auto it = s_regionRatio.find(a_actorId);
        if (it == s_regionRatio.end() || !it->second.latched || it->second.male || it->second.kidInert || !it->second.buttHull) return nullptr;
        if (a_ver) *a_ver = it->second.buttHullVer;
        return it->second.buttHull;
    }

    std::uint32_t WcButtStamp(RE::Actor* actor, float* a_outU, float* a_outU2)
    {
        if (a_outU) *a_outU = 0.f;
        if (a_outU2) *a_outU2 = 0.f;
        if (!actor || !ObjectHold::WcButtFitOn() || !RtBakedFamily(actor) || IsMaleShape(actor)) return 0u;
        if (a_outU) *a_outU = ObjectHold::WcButtFitOutU();
        const bool dress = ObjectHold::WcButtDressOn();
        if (a_outU2 && dress) *a_outU2 = ObjectHold::WcButtDressOutU();
        const auto          it  = s_regionRatio.find(actor->GetFormID());
        const std::uint32_t ver = (it != s_regionRatio.end() && it->second.latched && it->second.buttHull) ? (it->second.buttHullVer & 0x3FFFFFFFu) : 0u;

        const bool costOn = ObjectHold::WcButtFitCostOn();
        if (ObjectHold::WcButtFitWorkerOn() || costOn) {
            const std::uint32_t full = (it != s_regionRatio.end() && it->second.latched && it->second.buttHull) ? it->second.buttHullVer : 0u;
            const std::uint32_t rdy  = full ? ButtWorkerReady(actor->GetFormID(), full, ObjectHold::WcButtFitOutU()) : 0u;
            if (costOn) return 0x80000000u | (dress ? 0x40000000u : 0u) | 0x20000000u | 0x10000000u | (((ver << 2) | rdy) & 0x0FFFFFFFu);
            return 0x80000000u | (dress ? 0x40000000u : 0u) | 0x20000000u | (((ver << 2) | rdy) & 0x1FFFFFFFu);
        }
        return 0x80000000u | (dress ? 0x40000000u : 0u) | ver;
    }

    struct ButtFitMemo {
        bool                     valid{ false };
        std::uint32_t            ver{ 0 };
        float                    outU{ 0.f };
        float                    rowA[3]{}, rowB[3]{}, rowR{ 0.f };
        BodyDiskCore::ButtFitOut fit;
        double                   us{ 0.0 };
        float                    grpA[3]{}, grpB[3]{}, grpR{ -1.f };
        float                    grpOut{ 0.f };
    };
    static std::unordered_map<std::uint32_t, std::array<ButtFitMemo, 2>> s_buttFit;

    static void ButtKeepLast(std::uint32_t a_id, int a_si, const float da[3], const float db[3], float dr, float a[3], float b[3], float& r, WcRowNote& nt)
    {
        const auto w = s_buttFitW.find(a_id);
        if (w == s_buttFitW.end()) return;
        const ButtFitMemoW& nm = w->second[static_cast<std::size_t>(2 + a_si)];
        if (!nm.valid || !nm.res || nm.res->ready.load(std::memory_order_acquire) || nm.res->failed.load(std::memory_order_acquire)) return;
        const float* fa  = nullptr;
        const float* fb  = nullptr;
        float        fr  = 0.f;
        const char*  src = nullptr;
        const auto   fromW = [&]() {
            const ButtFitMemoW& u = w->second[static_cast<std::size_t>(a_si)];
            if (fa || !u.valid || !u.res || !u.res->ready.load(std::memory_order_acquire) || !u.res->fit.ok || !SameRowBits(u.rowA, u.rowB, u.rowR, da, db, dr)) return;
            fa  = u.res->fit.a;
            fb  = u.res->fit.b;
            fr  = u.res->fit.r;
            src = "her un-named fit of that side (the fit worker's)";
        };
        const auto fromM = [&]() {
            const auto it = s_buttFit.find(a_id);
            if (fa || it == s_buttFit.end()) return;
            const ButtFitMemo& u = it->second[static_cast<std::size_t>(a_si)];
            if (!u.valid || !u.fit.ok || !SameRowBits(u.rowA, u.rowB, u.rowR, da, db, dr)) return;
            fa  = u.fit.a;
            fb  = u.fit.b;
            fr  = u.fit.r;
            src = "her un-named fit of that side";
        };
        if (ObjectHold::WcButtFitWorkerOn()) { fromW(); fromM(); }
        else { fromM(); fromW(); }
        if (!fa && nm.last && nm.last->fit.ok && SameRowBits(nm.lastA, nm.lastB, nm.lastRR, da, db, dr)) {
            fa  = nm.last->fit.a;
            fb  = nm.last->fit.b;
            fr  = nm.last->fit.r;
            src = "its last named fit";
        }
        if (!fa) return;
        const auto bind = BodyDiskCore::kRingRt[3];
        BodyDiskCore::RingFromBind(bind, fa, a);
        BodyDiskCore::RingFromBind(bind, fb, b);
        r           = fr;
        nt.buttWhy  = "fitting on the worker: standing on its last fit until its answer lands";
        nt.buttLast = true;
        nt.lastR    = fr;
        nt.lastSrc  = src;
    }

    static bool WcButtFitRow(RE::Actor* actor, char side, const float da[3], const float db[3], float dr, float a[3], float b[3], float& r, WcRowNote& nt,
                             bool a_named = false, float a_namedOutU = 0.f)
    {
        nt.buttSide = side;
        const std::uint32_t id = actor->GetFormID();
        if (!RtBakedFamily(actor)) { nt.buttWhy = "not a rebuilt (RT) family"; return false; }
        const auto        it = s_regionRatio.find(id);
        const RegionData* rd = (it != s_regionRatio.end() && it->second.latched) ? &it->second : nullptr;
        if (!rd) { nt.buttWhy = "no ReShape record yet"; return false; }
        if (rd->male || rd->kidInert) { nt.buttWhy = rd->male ? "a man" : "a child"; return false; }
        if (!rd->buttHull) { nt.buttWhy = rd->diskSrc ? "her disk read built no outline" : "a LIVE record (no disk read): no outline"; return false; }
        if (side != 'R' && side != 'L') { nt.buttWhy = "a centre row"; return false; }
        const int   si   = side == 'L' ? 1 : 0;
        const float outU = a_named ? a_namedOutU : ObjectHold::WcButtFitOutU();

        const bool cost = ObjectHold::WcButtFitCostOn();
        if (a_named || ObjectHold::WcButtFitWorkerOn() || cost) {
            const bool fitted = WcButtFitRowWorker(actor, rd, side, si, outU, da, db, dr, a, b, r, nt, a_named, cost);
            if (!fitted && a_named && ObjectHold::WcFitKeepLastOn()) ButtKeepLast(id, si, da, db, dr, a, b, r, nt);
            return fitted;
        }
        auto&       mm   = s_buttFit[id][static_cast<std::size_t>(si)];
        const auto  bind = BodyDiskCore::kRingRt[3];
        bool        say  = false;
        if (!mm.valid || mm.ver != rd->buttHullVer || mm.outU != outU || std::memcmp(mm.rowA, da, sizeof mm.rowA) != 0 ||
            std::memcmp(mm.rowB, db, sizeof mm.rowB) != 0 || mm.rowR != dr) {
            BodyDiskCore::ButtFitIn in;
            BodyDiskCore::RingToBind(bind, da, in.a);
            BodyDiskCore::RingToBind(bind, db, in.b);
            in.r    = dr;
            in.outU = outU;
            in.side = si ? -1 : 1;
            const auto t0 = std::chrono::steady_clock::now();
            BodyDiskCore::ButtRowFit(*rd->buttHull, in, mm.fit);
            mm.us    = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
            mm.valid = true;
            mm.ver   = rd->buttHullVer;
            mm.outU  = outU;
            std::memcpy(mm.rowA, da, sizeof mm.rowA);
            std::memcpy(mm.rowB, db, sizeof mm.rowB);
            mm.rowR = dr;
            mm.grpR = -1.f;
            say     = true;
        }

        if (mm.grpR != r || std::memcmp(mm.grpA, a, sizeof mm.grpA) != 0 || std::memcmp(mm.grpB, b, sizeof mm.grpB) != 0) {
            float ga[3], gb[3];
            BodyDiskCore::RingToBind(bind, a, ga);
            BodyDiskCore::RingToBind(bind, b, gb);
            mm.grpOut = BodyDiskCore::ButtOutlineOut(*rd->buttHull, ga, gb, r);
            std::memcpy(mm.grpA, a, sizeof mm.grpA);
            std::memcpy(mm.grpB, b, sizeof mm.grpB);
            mm.grpR = r;
            say     = true;
        }
        const BodyDiskCore::ButtFitOut& fo = mm.fit;
        const BodyDiskCore::ButtHull&   bh = *rd->buttHull;
        if (say) {
            const char* nm = actor->GetName();
            if (fo.ok)
                logger::info("BUTTFIT {:08X} '{}' {}: FITTED to her body - her disk body '{}' (outline: {} slabs, {} samples, ver {}) | data r {:.2f} -> fitted r {:.2f} "
                             "bind (x{:.3f}), moved ({:+.2f} {:+.2f} {:+.2f}) u, turned {:+.1f} / {:+.1f} deg (pitch / yaw) | outside her outline: data {:+.2f} / "
                             "with today's group {:+.2f} (r {:.2f}) -> fitted {:+.2f} u bind (wcButtFitOutU {:.2f}) | her butt's back within 0.5 u: data {:.0f} % -> "
                             "fitted {:.0f} % ({} footprint points, {} in the window) | {} evals, {:.0f} us",
                             id, nm ? nm : "?", side, rd->meshName, bh.nSlabs, bh.px.size(), rd->buttHullVer, dr, fo.r, fo.s, fo.t[0], fo.t[1], fo.t[2], fo.pitch,
                             fo.yaw, fo.outData, mm.grpOut, r, fo.outFit, outU, fo.contactData, fo.contactFit, fo.footN, fo.consN, fo.evals, mm.us);
            else
                logger::info("BUTTFIT {:08X} '{}' {}: NOT fitted ({}) -> today's butt group row (r {:.2f}, outside her outline {:+.2f} u bind) | her disk body '{}' "
                             "(outline: {} slabs, {} samples, ver {}) | {} footprint points | {:.0f} us",
                             id, nm ? nm : "?", side, fo.why, r, mm.grpOut, rd->meshName, bh.nSlabs, bh.px.size(), rd->buttHullVer, fo.footN, mm.us);
        }
        if (!fo.ok) { nt.buttWhy = fo.why; return false; }
        BodyDiskCore::RingFromBind(bind, fo.a, a);
        BodyDiskCore::RingFromBind(bind, fo.b, b);
        r              = fo.r;
        nt.buttFit     = true;
        nt.buttS       = fo.s;
        nt.buttPitch   = fo.pitch;
        nt.buttYaw     = fo.yaw;
        nt.buttOut     = fo.outFit;
        nt.buttContact = fo.contactFit;
        for (int ax = 0; ax < 3; ++ax) nt.buttT[ax] = fo.t[ax];

        nt.buttHull    = rd->buttHull;
        nt.buttHullVer = rd->buttHullVer;
        BodyDiskCore::RingToBind(bind, da, nt.buttData);
        BodyDiskCore::RingToBind(bind, db, nt.buttData + 3);
        nt.buttData[6] = dr;
        std::memcpy(nt.buttSkin, fo.a, sizeof fo.a);
        std::memcpy(nt.buttSkin + 3, fo.b, sizeof fo.b);
        nt.buttSkin[6] = fo.r;
        return true;
    }

    std::uint32_t WcHugFitReady(RE::Actor* actor)
    {
        if (!actor) return 0u;
        const std::uint32_t id = actor->GetFormID();
        std::uint32_t       m  = 0;
        const auto          it = s_regionRatio.find(id);
        const RegionData*   rd = (it != s_regionRatio.end() && it->second.latched) ? &it->second : nullptr;
        const auto answered = [](const std::shared_ptr<RowFitResult>& a_res) {
            return a_res && (a_res->ready.load(std::memory_order_acquire) || a_res->failed.load(std::memory_order_acquire));
        };
        if (const auto h = s_hipFit.find(id); h != s_hipFit.end())
            for (int s = 0; s < V8Rule::kHipSlots; ++s) {
                const HipFitMemo& x = h->second[static_cast<std::size_t>(6 + s)];
                if (x.valid && answered(x.res) && rd && x.ver == rd->hipHullVer) m |= 1u << s;
            }
        if (const auto w = s_buttFitW.find(id); w != s_buttFitW.end())
            for (int s = 0; s < 2; ++s) {
                const ButtFitMemoW& x = w->second[static_cast<std::size_t>(2 + s)];
                if (x.valid && answered(x.res) && rd && x.ver == rd->buttHullVer) m |= 1u << (10 + s);
            }
        return m;
    }

    static_assert(V8Rule::kSkinTrunkNear == BodyDiskCore::kSkinTrunkNear && V8Rule::kSkinTrunkFront == BodyDiskCore::kSkinTrunkFront &&
                      V8Rule::kSkinTrunkSide == BodyDiskCore::kSkinTrunkSide && V8Rule::kSkinArm == BodyDiskCore::kSkinArm && V8Rule::kSkinLeg == BodyDiskCore::kSkinLeg &&
                      V8Rule::kSkinHand == BodyDiskCore::kSkinHand && V8Rule::kSkinFoot == BodyDiskCore::kSkinFoot && V8Rule::kSkinHead == BodyDiskCore::kSkinHead &&
                      V8Rule::kSkinNeck == BodyDiskCore::kSkinNeck,
                  "V8Rule's skin-fit kinds = BodyDiskCore's");
    struct SkinFitResult {
        std::atomic<bool>        ready{ false }, failed{ false };
        BodyDiskCore::SkinFitOut fit;
        double                   us{ 0.0 };
    };
    struct SkinFitMemo {
        bool                           valid{ false }, said{ false }, shared{ false }, counted{ false }, limb{ false };
        std::uint32_t                  ver{ 0 };
        BodyDiskCore::SkinFitIn        in;
        std::shared_ptr<SkinFitResult> res;
    };

    static std::unordered_map<std::uint32_t, std::map<std::pair<std::uintptr_t, int>, SkinFitMemo>> s_skinFit;

    static std::unordered_map<std::uint32_t, std::unordered_map<std::uintptr_t, std::shared_ptr<SkinFitResult>>> s_skinLast;
    struct SkinShare {
        std::shared_ptr<const BodyDiskCore::SkinCloud> cloud;
        BodyDiskCore::SkinFitIn                         in;
        std::shared_ptr<SkinFitResult>                  res;
    };
    static std::unordered_map<std::uint64_t, SkinShare> s_skinShare;
    struct SkinCensus {
        std::uint64_t posted{ 0 }, shared{ 0 }, landed{ 0 }, kept{ 0 }, failed{ 0 };
        double        us{ 0.0 }, usMax{ 0.0 };
        bool          Any() const { return posted || shared || landed || kept || failed; }
    };
    static SkinCensus s_skinCen;
    static bool SameFitIn(const BodyDiskCore::SkinFitIn& x, const BodyDiskCore::SkinFitIn& y)
    {
        return std::memcmp(x.a, y.a, sizeof x.a) == 0 && std::memcmp(x.b, y.b, sizeof x.b) == 0 && std::memcmp(&x.r, &y.r, sizeof x.r) == 0 &&
               std::memcmp(&x.outU, &y.outU, sizeof x.outU) == 0 && x.side == y.side && x.kind == y.kind && x.style == y.style && x.ownSide == y.ownSide &&
               x.measureLine == y.measureLine && x.portAxialMove == y.portAxialMove && std::memcmp(&x.floorR, &y.floorR, sizeof x.floorR) == 0;
    }
    static std::shared_ptr<SkinFitResult> PostSkinFit(const std::shared_ptr<const BodyDiskCore::SkinCloud>& a_c, const BodyDiskCore::SkinFitIn& a_in, bool& a_shared)
    {
        a_shared = false;
        std::uint64_t h   = 1469598103934665603ull;
        const auto    mix = [&h](const void* a_p, std::size_t a_n) {
            const auto* p = static_cast<const std::uint8_t*>(a_p);
            for (std::size_t k = 0; k < a_n; ++k) { h ^= p[k]; h *= 1099511628211ull; }
        };
        const std::uint64_t n = a_c->x.size();
        mix(&a_c->sig, sizeof a_c->sig); mix(&n, sizeof n); mix(a_in.a, sizeof a_in.a); mix(a_in.b, sizeof a_in.b); mix(&a_in.r, sizeof a_in.r);
        mix(&a_in.outU, sizeof a_in.outU); mix(&a_in.side, sizeof a_in.side); mix(&a_in.kind, sizeof a_in.kind); mix(&a_in.style, sizeof a_in.style);
        const std::uint8_t own = a_in.ownSide ? 1 : 0;
        mix(&own, 1);
        if (a_in.style == 2) mix(&a_in.floorR, sizeof a_in.floorR);
        if (auto it = s_skinShare.find(h); it != s_skinShare.end() && it->second.res && SameFitIn(it->second.in, a_in) &&
                                           !it->second.res->failed.load(std::memory_order_acquire) &&
                                           (it->second.cloud.get() == a_c.get() || BodyDiskCore::SkinCloudSame(*it->second.cloud, *a_c))) {
            a_shared = it->second.cloud.get() != a_c.get();
            ++s_skinCen.shared;
            return it->second.res;
        }
        auto                                           res   = std::make_shared<SkinFitResult>();
        std::shared_ptr<const BodyDiskCore::SkinCloud> cloud = a_c;
        const BodyDiskCore::SkinFitIn                  in    = a_in;
        const bool                                     posted = WcBody::PostFitJob(
            [cloud, in, res]() {
                const auto t0 = std::chrono::steady_clock::now();
                BodyDiskCore::SkinFit(*cloud, in, res->fit);
                res->us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
                res->ready.store(true, std::memory_order_release);
            },
            [res]() { res->failed.store(true, std::memory_order_release); });
        if (!posted) return nullptr;
        ++s_skinCen.posted;
        SkinShare& s = s_skinShare[h];
        s.cloud      = cloud;
        s.in         = in;
        s.res        = res;
        return res;
    }
    static bool WcSkinFitRow(RE::Actor* actor, int a_slot, char side, int a_kind, int a_style, std::uint32_t a_cls, const float da[3], const float db[3], float dr,
                             float a_outU, const char* a_role, float a[3], float b[3], float& r, WcRowNote& nt, float a_floorR, const char* a_floorName)
    {
        nt.skinTried = true;
        nt.skinKind  = a_kind;
        nt.skinStyle = a_style;
        nt.skinDataR = dr;
        const std::uint32_t id = actor->GetFormID();
        if (!RtBakedFamily(actor)) { nt.skinWhy = "not a rebuilt (RT) family"; return false; }
        const auto        it = s_regionRatio.find(id);
        const RegionData* rd = (it != s_regionRatio.end() && it->second.latched) ? &it->second : nullptr;
        if (!rd) { nt.skinWhy = "no ReShape record yet"; return false; }
        if (rd->kidInert) { nt.skinWhy = "a child"; return false; }
        if (!rd->skinCloud) {
            nt.skinWhy = rd->diskSrc ? "her disk read ran while rwHugRows was 0 (no skin cloud then): her next disk read builds it" : "a LIVE record (no disk read): no outline of her skin";
            return false;
        }
        if (a_slot < 0 || a_slot > 11 || !a_role) { nt.skinWhy = "not a body row"; return false; }
        const BodyDiskCore::RingFrame& fr = BodyDiskCore::kSkinRt[rd->male ? 1 : 0][a_slot][side == 'L' ? 1 : 0];
        BodyDiskCore::SkinFitIn        in;
        BodyDiskCore::RingToBind(fr, da, in.a);
        BodyDiskCore::RingToBind(fr, db, in.b);
        in.r       = dr;
        in.outU    = a_outU;
        in.side    = side == 'L' ? -1 : 1;
        in.kind    = a_kind;
        in.style   = a_style;
        in.ownSide = V8Rule::SkinOwnSide(a_cls);
        in.floorR  = a_style == 2 ? a_floorR : 0.f;
        SkinFitMemo& mm = s_skinFit[id][{ reinterpret_cast<std::uintptr_t>(a_role), a_style }];
        if (!mm.valid || mm.ver != rd->skinCloudVer || !SameFitIn(mm.in, in)) {
            mm       = SkinFitMemo{};
            mm.valid = true;
            mm.ver   = rd->skinCloudVer;
            mm.in    = in;
            mm.limb  = a_slot <= 2 || (a_slot >= 8 && a_slot <= 10);
            mm.res   = PostSkinFit(rd->skinCloud, in, mm.shared);
        }
        const char* nm     = actor->GetName();
        const auto  say    = [&](const std::string& a_line) {
            if (TestSeq::Running()) logger::info("{}", a_line);
            else logger::debug("{}", a_line);
        };
        if (!mm.res || mm.res->failed.load(std::memory_order_acquire)) {
            if (!mm.said) {
                logger::warn("RIGWORLD HUGFIT {:08X} '{}' {} class={} style={} NOT fitted - {} -> its naked size (kept; fail closed)", id, nm ? nm : "?", a_role,
                             V8Rule::ClassName(a_cls), a_style, mm.res ? "the fit FAULTED on the worker" : "the fit worker cannot work (no thread)");
                mm.said = true;
                ++s_skinCen.failed;
            }
            nt.skinWhy = mm.res ? "the fit faulted on the worker: its naked size (fail closed)" : "the fit worker cannot work: its naked size (fail closed)";
            return false;
        }
        if (!mm.res->ready.load(std::memory_order_acquire)) {
            nt.skinWhy     = "fitting on the worker: its naked size until its answer lands";
            nt.skinPending = true;

            if (ObjectHold::WcFitKeepLastOn()) {
                const SkinFitResult* lr = nullptr;
                if (const auto lt = s_skinLast.find(id); lt != s_skinLast.end())
                    if (const auto lw = lt->second.find(reinterpret_cast<std::uintptr_t>(a_role)); lw != lt->second.end() && lw->second && lw->second->fit.ok) lr = lw->second.get();
                if (!lr)
                    for (const auto& [k, om] : s_skinFit[id])
                        if (k.first == reinterpret_cast<std::uintptr_t>(a_role) && &om != &mm && om.res && om.res->ready.load(std::memory_order_acquire) && om.res->fit.ok) {
                            lr = om.res.get();
                            break;
                        }
                if (lr) {
                    BodyDiskCore::RingFromBind(fr, lr->fit.a, a);
                    BodyDiskCore::RingFromBind(fr, lr->fit.b, b);
                    r           = lr->fit.r;
                    nt.skinWhy  = "fitting on the worker: standing on its last fit until its answer lands";
                    nt.skinLast = true;
                    nt.lastR    = lr->fit.r;
                    nt.lastSrc  = "its last skin fit";
                    return true;
                }
            }
            return false;
        }
        const BodyDiskCore::SkinFitOut& fo = mm.res->fit;
        if (!mm.counted) {
            mm.counted = true;
            if (fo.ok) {
                ++s_skinCen.landed;
                s_skinCen.us += mm.res->us;
                s_skinCen.usMax = (std::max)(s_skinCen.usMax, mm.res->us);
            } else ++s_skinCen.kept;
        }
        if (fo.ok && ObjectHold::WcFitKeepLastOn()) s_skinLast[id][reinterpret_cast<std::uintptr_t>(a_role)] = mm.res;
        nt.skinOutData = fo.padMax0;
        if (!mm.said) {
            if (fo.ok && a_style == 2)
                say(fmt::format("RIGWORLD HUGFIT {:08X} '{}' {} class={} style=2 r {:.2f} -> skin {:.2f} -> floor {} {:.2f} -> final {:.2f} | after: out={:+.2f} (p90 {:+.2f}), "
                                "burial p50 {:.2f} / p90 {:.2f} u | {} fit at {:.2f} u inside her outline, AT HER SKIN on its own length ({} stations): moved {:.2f} u, turned "
                                "{:+.0f} / {:+.0f} deg, never-out r {:.2f}; {} | her skin most-out data {:+.2f} -> fit {:+.2f} u, her footprint {} points, {} evals, {:.1f} ms "
                                "on the fit worker{}",
                                id, nm ? nm : "?", a_role, V8Rule::ClassName(a_cls), dr, fo.rSkin, a_floorName ? a_floorName : (in.floorR > 0.f ? "?" : "none"),
                                in.floorR, fo.r, fo.padMax1, fo.pad90_1, fo.gap50, fo.gap90, BodyDiskCore::SkinKindName(a_kind), -a_outU, fo.stations, fo.move,
                                fo.turn[0], fo.turn[1], fo.rStyle0, BodyDiskCore::SkinFloorHitText(fo.floorHit), fo.padMax0, fo.padMax1, fo.footN, fo.evals,
                                mm.res->us / 1000.0, mm.shared ? ", the SAME fit as another NPC on this skin" : ""));
            else if (fo.ok)
                say(fmt::format("RIGWORLD HUGFIT {:08X} '{}' {} class={} style={} r {:.2f}->{:.2f} out={:+.2f} in={:+.2f} | {} fit at {:.2f} u inside her outline: moved "
                                "{:.2f} u, turned {:+.0f} / {:+.0f} deg{}, her skin most-out data {:+.2f} -> fit {:+.2f} u (p90 {:+.2f}), her footprint {} points {:.2f} / "
                                "{:.2f} u under its surface (p50 / p90), {} evals, {:.1f} ms on the fit worker{}",
                                id, nm ? nm : "?", a_role, V8Rule::ClassName(a_cls), a_style, dr, fo.r, fo.padMax1, fo.gap50, BodyDiskCore::SkinKindName(a_kind), -a_outU,
                                fo.move, fo.turn[0], fo.turn[1], a_style == 1 ? fmt::format(", never-out r {:.2f} (style 0)", fo.rStyle0) : std::string(), fo.padMax0,
                                fo.padMax1, fo.pad90_1, fo.footN, fo.gap50, fo.gap90, fo.evals, mm.res->us / 1000.0,
                                mm.shared ? ", the SAME fit as another NPC on this skin" : ""));
            else
                say(fmt::format("RIGWORLD HUGFIT {:08X} '{}' {} class={} style={} KEPT at its naked size r {:.2f} ({}) | {} fit, {} points of her skin read, {} outline "
                                "slabs, {} footprint points, {:.1f} ms on the fit worker",
                                id, nm ? nm : "?", a_role, V8Rule::ClassName(a_cls), a_style, dr, fo.why, BodyDiskCore::SkinKindName(a_kind), fo.pts, fo.slabs, fo.footN,
                                mm.res->us / 1000.0));
            mm.said = true;
        }
        if (!fo.ok) { nt.skinWhy = fo.why; return false; }
        BodyDiskCore::RingFromBind(fr, fo.a, a);
        BodyDiskCore::RingFromBind(fr, fo.b, b);
        r           = fo.r;
        nt.skinFit  = true;
        nt.skinFitR = fo.r;
        nt.skinOut  = fo.padMax1;
        nt.skinIn   = fo.gap50;
        nt.skinSkinR    = fo.rSkin;
        nt.skinFloorR   = in.floorR;
        nt.skinFloorHit = fo.floorHit;
        return true;
    }

    std::uint32_t WcSkinFitStamp(RE::Actor* actor, bool a_limb)
    {
        if (!actor || !V8Rule::SkinFitAllowed(ObjectHold::RwHugRowsFitLevel())) return 0u;
        const std::uint32_t id = actor->GetFormID();
        const auto          h  = s_skinFit.find(id);
        if (h == s_skinFit.end()) return 0u;
        const auto        it    = s_regionRatio.find(id);
        const RegionData* rd    = (it != s_regionRatio.end() && it->second.latched) ? &it->second : nullptr;
        const int         style = ObjectHold::RwHugFitStyle();
        std::uint32_t     n     = 0;
        for (const auto& [k, m] : h->second)
            if (k.second == style && m.valid && m.limb == a_limb && m.res && rd && m.ver == rd->skinCloudVer &&
                (m.res->ready.load(std::memory_order_acquire) || m.res->failed.load(std::memory_order_acquire)))
                ++n;
        return n ? ((n > 0xFFFFu ? 0xFFFFu : n) << 16) : 0u;
    }

    void WcSkinFitCensus()
    {
        if (!s_skinCen.Any()) return;
        std::size_t npcs = 0, rows = 0, fitted = 0;
        for (const auto& [id, mm] : s_skinFit) {
            ++npcs;
            for (const auto& [k, m] : mm) {
                ++rows;
                fitted += (m.res && m.res->ready.load(std::memory_order_acquire) && m.res->fit.ok) ? 1u : 0u;
            }
        }
        const SkinCensus& c    = s_skinCen;
        const std::string line = fmt::format("RIGWORLD HUGFIT (10 s): rwHugRowsFit {} style {} | {} skin fit(s) posted to the fit worker, {} shared with another NPC on the "
                                             "same skin | {} landed FITTED ({:.1f} ms avg, {:.1f} max on the worker), {} KEPT (the fit refused), {} failed | {} NPC(s) "
                                             "hold {} skin-fit answer(s), {} fitted",
                                             ObjectHold::RwHugRowsFitLevel(), ObjectHold::RwHugFitStyle(), c.posted, c.shared, c.landed,
                                             c.landed ? c.us / 1000.0 / static_cast<double>(c.landed) : 0.0, c.usMax / 1000.0, c.kept, c.failed, npcs, rows, fitted);
        if (TestSeq::Running()) logger::info("{}", line);
        else logger::debug("{}", line);
        s_skinCen = SkinCensus{};
    }

    struct HipShareRes {
        std::atomic<bool>      ready{ false }, failed{ false };
        BodyDiskCore::HipShare sh;
        double                 us{ 0.0 };
    };
    struct HipShareMemo {
        bool                         valid{ false };
        std::uint32_t                ver{ 0 };
        float                        row[8]{};
        std::shared_ptr<HipShareRes> res;
    };
    static std::unordered_map<std::uint32_t, std::array<HipShareMemo, 4>> s_hipShare;
    int WcHipShareOf(std::uint32_t a_actorId, int a_key, int a_side, const float a_bindA[3], const float a_bindB[3], float a_bindR, WcHipShareOut& a_out)
    {
        a_out = WcHipShareOut{};
        if (a_key < 0 || a_key > 3) { a_out.why = "not a hip row"; return 0; }
        const auto        it = s_regionRatio.find(a_actorId);
        const RegionData* rd = (it != s_regionRatio.end() && it->second.latched) ? &it->second : nullptr;
        if (!rd) { a_out.why = "no ReShape record yet"; return 0; }
        if (rd->male || rd->kidInert) { a_out.why = rd->male ? "a man" : "a child"; return 0; }
        if (!rd->hipSkin) {
            a_out.why = rd->diskSrc ? "her disk read ran while wcHipRide was 0: her next disk read measures her skin" : "a LIVE record (no disk read): no skin";
            return 0;
        }
        const float   row[8] = { a_bindA[0], a_bindA[1], a_bindA[2], a_bindB[0], a_bindB[1], a_bindB[2], a_bindR, a_side < 0 ? -1.f : 1.f };
        HipShareMemo& m      = s_hipShare[a_actorId][static_cast<std::size_t>(a_key)];
        if (!m.valid || m.ver != rd->hipSkinVer || std::memcmp(m.row, row, sizeof row) != 0) {
            m       = HipShareMemo{};
            m.valid = true;
            m.ver   = rd->hipSkinVer;
            std::memcpy(m.row, row, sizeof row);
            auto                                         res  = std::make_shared<HipShareRes>();
            std::shared_ptr<const BodyDiskCore::HipSkin> skin = rd->hipSkin;
            std::array<float, 8>                         in{};
            std::memcpy(in.data(), row, sizeof row);
            const bool posted = WcBody::PostFitJob(
                [skin, res, in]() {
                    const auto t0 = std::chrono::steady_clock::now();
                    BodyDiskCore::HipEndShare(*skin, in.data(), in.data() + 3, in[6], in[7] < 0.f ? -1 : 1, res->sh);
                    res->us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
                    res->ready.store(true, std::memory_order_release);
                },
                [res]() { res->failed.store(true, std::memory_order_release); });
            if (posted) m.res = std::move(res);
        }
        if (!m.res) { a_out.why = "the fit worker cannot work (no thread)"; return 0; }
        if (m.res->failed.load(std::memory_order_acquire)) { a_out.why = "the measure faulted on the fit worker"; return 0; }
        if (!m.res->ready.load(std::memory_order_acquire)) { a_out.why = "being measured on the fit worker"; return 1; }
        a_out.wTop  = m.res->sh.wTop;
        a_out.wLow  = m.res->sh.wLow;
        a_out.nTop  = m.res->sh.nTop;
        a_out.nLow  = m.res->sh.nLow;
        a_out.nNear = m.res->sh.nNear;
        a_out.us    = m.res->us;
        a_out.why   = "measured";
        return 2;
    }

    bool WcRowSize(RE::Actor* actor, int slot, int region, int owner, char side, float a[3], float b[3], float& r, WcRowNote* note, int a_hipSlot,
                   const char* a_hipRole, bool a_hipForce, bool a_hugFit, float a_hugOutU, int a_skinKind, int a_skinStyle, std::uint32_t a_skinCls, const char* a_skinRole,
                   float a_skinFloorR, const char* a_skinFloorName, int a_epRow)
    {
        if (!actor) return false;
        WcRowNote  nt;

        const int  epState = a_epRow >= 0 ? WcEpFitRow(actor, a_epRow, slot, side, a, b, r, nt, a_hugFit, owner) : 0;

        float skA[3]{}, skB[3]{}, skR = 0.f;
        if (a_skinKind > 0) {
            std::memcpy(skA, a, sizeof skA);
            std::memcpy(skB, b, sizeof skB);
            skR = r;
        }
        const bool breastCol = owner == 1;
        const bool buttCol   = owner == 2;

        const bool buttFitTry = epState == 0 && buttCol && (ObjectHold::WcButtFitOn() || a_hugFit);
        float      bfA[3]{}, bfB[3]{}, bfR = 0.f;
        if (buttFitTry) {
            std::memcpy(bfA, a, sizeof bfA);
            std::memcpy(bfB, b, sizeof bfB);
            bfR = r;
        }

        if ((breastCol || buttCol) && epState != 2) {
            WcGroupNote gn;
            Wp4Groups   grp;
            nt.group        = true;
            nt.groupDressed = WcGroupOf(actor->GetFormID(), gn) && (breastCol ? gn.breastDressed : gn.buttDressed);
            if (nt.groupDressed) {
                grp.breastOk = gn.breastOk; grp.breastK = gn.breastK; grp.buttOk = gn.buttOk; grp.buttKOk = gn.buttKOk; grp.buttK = gn.buttK;
                for (int ax = 0; ax < 3; ++ax) { grp.breastT[ax] = gn.breastT[ax]; grp.buttT[ax] = gn.buttT[ax]; }
                for (int s = 0; s < 2; ++s) {
                    grp.cOk[0][s] = gn.breastCOk[s];
                    grp.cOk[1][s] = gn.buttCOk[s];
                    for (int ax = 0; ax < 3; ++ax) { grp.c[0][s][ax] = gn.breastC[s][ax]; grp.c[1][s][ax] = gn.buttC[s][ax]; }
                }
            }
            const int    pi  = breastCol ? 0 : 1;
            const int    si  = (side == 'L') ? 1 : 0;
            const float  sx  = si ? -1.f : 1.f;
            const float  k   = breastCol ? (grp.breastOk ? grp.breastK : 1.f) : grp.buttK;
            const bool   tOk = breastCol ? grp.breastOk : grp.buttOk;
            const float* T   = breastCol ? grp.breastT : grp.buttT;
            if (grp.cOk[pi][si] && k != 1.f) {
                const float* c = grp.c[pi][si];
                for (int ax = 0; ax < 3; ++ax) {
                    a[ax] = c[ax] + (a[ax] - c[ax]) * k;
                    b[ax] = c[ax] + (b[ax] - c[ax]) * k;
                }
            }
            r *= k;
            if (breastCol && k > 1.f) {
                const float bb = ObjectHold::BreastBigR();
                if (bb > 0.f) {
                    nt.bigR = std::pow(k, -bb);
                    r *= nt.bigR;
                }
            }
            if (tOk) {
                a[0] += T[0] * sx; b[0] += T[0] * sx;
                a[1] += T[1];      b[1] += T[1];
                a[2] += T[2];      b[2] += T[2];
            }
            nt.groupK = k;
            for (int ax = 0; ax < 3; ++ax) nt.groupT[ax] = tOk ? T[ax] : 0.f;
        }

        if (buttFitTry) WcButtFitRow(actor, side, bfA, bfB, bfR, a, b, r, nt, a_hugFit, a_hugOutU);

        bool hipFitted = false;

        const bool hipGate   = a_hipSlot >= 0 && a_hipSlot <= 3 && slot == 8 &&
                             (ObjectHold::WcHipFitLevel() >= 1 || RigWorld::HugHipsFor(actor->GetFormID()) || a_hipForce || a_hugFit || ObjectHold::WcHipFitCoverOn());
        const bool waistGate = a_hipSlot >= 4 && a_hipSlot <= 5 && slot == 4 && (ObjectHold::WcHipFitLevel() >= 2 || RigWorld::HugHipsFor(actor->GetFormID()) || a_hugFit);

        const bool newGate   = a_hugFit && ((a_hipSlot == V8Rule::kHipSlotPelvis && slot == 11) || (a_hipSlot == V8Rule::kHipSlotWaistFront && slot == 4) ||
                                            ((a_hipSlot == V8Rule::kHipSlotThigh3R || a_hipSlot == V8Rule::kHipSlotThigh3L) && slot == 8));
        if (epState == 0 && owner == 0 && (hipGate || waistGate || newGate)) {
            float hA[3], hB[3];
            std::memcpy(hA, a, sizeof hA);
            std::memcpy(hB, b, sizeof hB);
            hipFitted = WcHipFitRow(actor, a_hipSlot, a_hipRole, region, side, hA, hB, r, a, b, r, nt, a_hugFit, a_hugOutU);
        }

        bool skinFitted = false;
        if (epState == 0 && a_skinKind > 0 && !hipFitted)
            skinFitted = WcSkinFitRow(actor, slot, side, a_skinKind, a_skinStyle, a_skinCls, skA, skB, skR, a_hugOutU, a_skinRole, a, b, r, nt, a_skinFloorR,
                                      a_skinFloorName);
        const bool fitted = hipFitted || skinFitted || epState == 2;

        const float es    = CapScaleOf(actor);
        const bool  wcCom = slot == 11 && region == BodyScale::kWaist && owner == 0;

        const bool  comOn = ObjectHold::ComReShapeOn() && !(IsMaleShape(actor) && !ObjectHold::ComReShapeMenOn());
        if (wcCom && comOn && !fitted) {

            if (ObjectHold::ComReShapeSpineMode() == 2) Wp4SpineReShape(actor, slot, BodyScale::kWaist, false, es, a, b, &r);
            else Wp4ScaleShapeAbout(actor, slot, BodyScale::kWaist, false, es, 0.f, kComSpine0AxisY, a, b, &r);
            nt.aboutSpn0 = true;
        } else if (wcCom && !fitted)
            Wp4ScaleShape(actor, slot, -1, false, es, a, b, &r);
        else if (!fitted && owner == 0 && slot >= 4 && slot <= 6 && ObjectHold::SpineReShapeSidesMode() >= 1 && region >= 0 && region != BodyScale::kBreasts &&
                 region != BodyScale::kButt && RtBakedFamily(actor)) {

            const auto        itR = s_regionRatio.find(actor->GetFormID());
            const RegionData* rdR = (itR != s_regionRatio.end() && itR->second.latched) ? &itR->second : nullptr;
            Wp4RingReShape(actor, slot, region, es, 0.f, slot - 4, rdR, ObjectHold::SpineReShapeSidesMode() >= 2, ObjectHold::SpineReShapeBackOn(), a, b, &r,
                           nullptr);
            nt.ring     = ObjectHold::SpineReShapeSidesMode();
            nt.ringProf = rdR && rdR->ringProf && !rdR->male && rdR->neutSculpt && !rdR->kidInert;
        } else if (!fitted && slot == 7 && owner == 0 && ObjectHold::NeckReShapeMode() >= 1 && RtBakedFamily(actor) &&
                   Wp4NeckReShape(actor, actor->GetFormID(), es,
                                  [&]() -> const RegionData* {
                                      const auto itN = s_regionRatio.find(actor->GetFormID());
                                      return (itN != s_regionRatio.end() && itN->second.latched) ? &itN->second : nullptr;
                                  }(),
                                  a, b, &r, "WcNeck (World Collider row)")) {

        } else
            Wp4ScaleShape(actor, slot, fitted ? -1 : region, false, es, a, b, &r);

        if (buttCol && nt.buttFit) {
            float ka[3] = { 1.f, 1.f, 1.f }, kb[3] = { 0.f, 0.f, 0.f }, kr = 1.f;
            Wp4ScaleShape(actor, slot, region, false, es, ka, kb, &kr);
            nt.buttK[0] = ka[0];
            nt.buttK[1] = ka[1];
            nt.buttK[2] = ka[2];
            nt.buttK[3] = kr;
        }

        if (slot == 3 && !skinFitted) {
            const float hr = BodyScaleRegionRatio(actor, 3, 0);
            if (std::fabs(hr - 1.f) > 0.005f) {
                for (int ax = 0; ax < 3; ++ax) {
                    const float cc = kHeadNodeInRtBodyU[ax] * es;
                    a[ax] = cc + (a[ax] - cc) * hr;
                    b[ax] = cc + (b[ax] - cc) * hr;
                }
                r *= hr;
            }
            nt.headRatio = hr;
        }
        if (note) {
            const int qreg = wcCom ? (comOn ? static_cast<int>(BodyScale::kWaist) : -1) : region;
            if (qreg >= 0 && qreg != BodyScale::kBreasts && qreg != BodyScale::kButt) {
                auto  it = s_regionRatio.find(actor->GetFormID());
                float uq = 1.f;
                if (it != s_regionRatio.end() && it->second.latched && UvRegionRatio(it->second, qreg, &uq)) {
                    nt.q   = uq;
                    nt.qOk = true;
                }
            }
            nt.es    = es;
            nt.esSrc = ObjectHold::PivArcTrueScaleOf(actor) > 0.f ? "ReScale trueScale" : "GetScale (ReScale not latched)";
            {
                auto itK = s_regionRatio.find(actor->GetFormID());
                nt.kept  = itK != s_regionRatio.end() && itK->second.latched && itK->second.keptFull;
            }
            *note    = nt;
        }
        return true;
    }

    static std::string Wp4ComText(const CapsuleDescriptor::FamilyDesc* fam, const RegionData* rd)
    {
        const CapsuleDescriptor::SlotDesc& sd = fam->slots[11];
        bool any = false;
        for (int c = 0; sd.children && c < static_cast<int>(sd.count) && !any; ++c) any = sd.children[c].reshape == BodyScale::kWaist;
        if (!any) return std::string();
        if (!ObjectHold::ComReShapeOn()) return " | com: anchor (comReShape 0)";
        if (rd && rd->male && !ObjectHold::ComReShapeMenOn()) return " | com: anchor (comReShapeMen 0)";
        const bool thigh = ObjectHold::ComReShapeSidesThigh();
        float      qw = 1.f, qs = 1.f;
        const bool wOk = rd && UvRegionRatio(*rd, BodyScale::kWaist, &qw);
        const bool sOk = thigh ? (rd && UvRegionRatio(*rd, BodyScale::kThighs, &qs)) : wOk;
        if (!thigh) qs = qw;
        if (!wOk && !sOk) return " | com: anchor (waist not latched)";

        const int spineMode = ObjectHold::ComReShapeSpineMode();
        if (spineMode >= 1) {
            int        cs = 0, cc = 0;
            bool       cl = false;
            const bool riders = CapsuleDescriptor::ChildOfRoleIn(fam->id, CapsuleDescriptor::Role::GroinCreaseR, cs, cl, cc);
            const bool hood   = CapsuleDescriptor::ChildOfRoleIn(fam->id, CapsuleDescriptor::Role::ClitoralHood, cs, cl, cc);
            const std::string rideTxt = riders || hood ? fmt::format("; {} ride the front back (same size)", riders && hood ? "2 groin creases + the hood"
                                                                                                   : riders ? "2 groin creases" : "the hood")
                                                       : std::string();
            if (spineMode == 2 && ObjectHold::ComReShapeSidesMode() == 2)
                return fmt::format(" | com x{:.3f} from the spine (Spn0 line, comReShapeSpine 2 = the front-only clamp): front in, back held{}; sides: HER MEASURED "
                                   "SIDE per end (comReShapeSides 2 - RINGFIT com){}", wOk ? qw : 1.f, rd && rd->keptFull ? "; KEPT full read" : "", rideTxt);
            if (spineMode == 2)
                return fmt::format(" | com x{:.3f} from the spine (Spn0 line, comReShapeSpine 2 = the front-only clamp): front in, back + side faces held{}; "
                                   "sides x{:.3f} ({}){}", wOk ? qw : 1.f, rd && rd->keptFull ? "; KEPT full read" : "", sOk ? qs : 1.f, thigh ? "thigh" : "waist",
                                   rideTxt);
            return fmt::format(" | com x{:.3f} in the HORIZONTAL plane about Spn0 (comReShapeSpine 1){}: front + WcCom (waist), sides x{:.3f} ({}, about Spn0){}",
                               wOk ? qw : 1.f, rd && rd->keptFull ? "; KEPT full read" : "", sOk ? qs : 1.f, thigh ? "thigh" : "waist", rideTxt);
        }
        return fmt::format(" | com front x{:.3f} (waist, about Spn0{}), sides x{:.3f} ({}, about the COM origin)", wOk ? qw : 1.f,
                           rd && rd->keptFull ? "; KEPT full read" : "", sOk ? qs : 1.f, thigh ? "thigh" : "waist");
    }

    static std::string Wp4NeckText(RE::Actor* actor, const CapsuleDescriptor::FamilyDesc* fam)
    {
        const CapsuleDescriptor::SlotDesc& sd = fam->slots[7];
        if (sd.shape != CapsuleDescriptor::SlotShape::List || !sd.children) return std::string();
        auto* list = GetNodeListShape(actor, kSlotNode[7]);
        if (!list) return std::string();
        const std::int32_t n = list->childInfo.size();
        if (n < 1 || n > kMaxListChildren || static_cast<std::int32_t>(sd.count) != n) return std::string();
        std::string t;
        for (std::int32_t j = 0; j < n; ++j) {
            const RE::hkpShape* ch = list->childInfo[j].shape;
            if (!ch || ch->type != RE::hkpShapeType::kCapsule) continue;
            const auto*                         cap = static_cast<const RE::hkpCapsuleShape*>(ch);
            const CapsuleDescriptor::ChildDesc& cd  = sd.children[j];
            const char*                         nm  = cd.name ? cd.name : CapsuleDescriptor::RoleName(cd.role);
            t += t.empty() ? " | neck (live): " : ", ";
            t += nm ? std::string(nm) : fmt::format("C{}", j);
            t += fmt::format(" r {:.2f}", cap->radius * kHavokToSkyrim);
            const auto bbIt = s_bakedBase.find(cap);
            if (bbIt != s_bakedBase.end() && bbIt->second.build > 0.f)
                t += fmt::format(" (NIF {:.2f})", bbIt->second.base[6] / bbIt->second.build);
        }
        return t;
    }

    static std::unordered_map<std::uint32_t, std::size_t> s_wp4FitSaid;

    static std::string Wp4CentreText(std::uint32_t fid)
    {
        CentrePreView v;
        if (!CentrePreSlide(fid, v)) return " | centre: no Spine2 dress noted yet";
        static constexpr const char* kS[2] = { "R", "L" };
        std::string t;
        for (int s = 0; s < 2; ++s) {
            t += s ? " / " : " | centre: ";
            if (v.applied[s])
                t += fmt::format("{} slid ({:+.2f} {:+.2f} {:+.2f}) u at her size (HSB CENTRE)", kS[s], v.v[s][0], v.v[s][1], v.v[s][2]);
            else if (v.pinned[s])
                t += fmt::format("{} pinned (a sculpt knob / her npcCap ROLE line: never slid)", kS[s]);
            else if (v.share[s] == 2)
                t += fmt::format("{} slide REFUSED - her Spine2 list is SHARED with {} (last dressed wins)", kS[s], v.with);
            else if (v.share[s] == 3)
                t += fmt::format("{} slide REFUSED - privateShapes 0 and no census note of her Spine2 list", kS[s]);
            else if (v.ok[s])
                t += fmt::format("{} CapFix's fit", kS[s]);
            else
                t += fmt::format("{} no fit noted", kS[s]);
            if (v.applied[s] && v.share[s] == 1) t += " [her shapes not verified: no census note; privateShapes makes them her own]";
        }
        if (!v.applied[0] && !v.applied[1] && v.share[0] < 2 && v.share[1] < 2)
            t += ObjectHold::SbCentreFollow() ? " (no Havok-breast slide published for her)" : " (sbCentreFollow 0)";
        return t;
    }
    static void Wp4FitReceipt(RE::Actor* actor, std::uint32_t id, const CapsuleDescriptor::FamilyDesc* fam, const RegionData* rd,
                              Wp4Groups& grp)
    {
        int  cs = 0, cc = 0;
        bool cl = false;
        const bool hasBreast = CapsuleDescriptor::ChildOfRoleIn(fam->id, CapsuleDescriptor::Role::BreastColliderUpperR, cs, cl, cc);
        const bool hasButt   = CapsuleDescriptor::ChildOfRoleIn(fam->id, CapsuleDescriptor::Role::ButtColliderUpperR, cs, cl, cc);
        if (hasBreast || hasButt) Wp4ComputeGroups(actor, rd, grp);
        const float arc = ObjectHold::PivArcTrueScaleOf(actor);
        const float es  = CapScaleOf(actor);
        const float bs  = EngineBuildScaleOf(actor);
        const char* noMeasure = rd ? "no measure (stays at her NIF)" : "ReShape not latched yet (stays at her NIF)";

        const char* neut = !rd ? "not latched" : rd->male ? "male lmNeutM*" : rd->neutSculpt ? "3BA sculpt lmNeut*"
                                                                                           : "LEGACY lmLegacyNeut* (!)";
        const std::string breast =
            !hasBreast   ? std::string("none (no breast colliders)")
            : grp.breastOk ? fmt::format("T ({:+.2f} {:+.2f} {:+.2f}) group x{:.3f} (cup {:.2f} / neutral {:.2f})", grp.breastT[0],
                                         grp.breastT[1], grp.breastT[2], grp.breastK, grp.breastCup, grp.breastCup0) +

                                 (ObjectHold::BreastBigR() > 0.f
                                      ? (grp.breastK > 1.f ? fmt::format(" | big-breast radii x{:.3f} (k {:.3f}, breastBigR {:.2f})",
                                                                         grp.breastK * std::pow(grp.breastK, -ObjectHold::BreastBigR()), grp.breastK, ObjectHold::BreastBigR())
                                                           : fmt::format(" | big-breast radii (k {:.3f} <= 1: untouched)", grp.breastK))
                                      : std::string())
                           : std::string(noMeasure);
        const std::string butt =
            !hasButt ? std::string("none (no butt colliders)")
            : (grp.buttOk || grp.buttKOk)
                ? fmt::format("T ({:+.2f} {:+.2f} {:+.2f}){} group x{:.3f}{}", grp.buttT[0], grp.buttT[1], grp.buttT[2],
                              grp.buttOk ? "" : " [no landmark]", grp.buttK, grp.buttKOk ? "" : " [no ratio]")
                : std::string(noMeasure);
        const std::string line = fmt::format("family {} (RT pipeline, neutral {}) | es x{:.4f} = {} {:.4f} / engine build {:.4f} | "
                                             "breast group: {} | butt group: {}",
                                             fam->key, neut, es / bs, arc > 0.f ? "ReScale trueScale" : "GetScale (ReScale not latched)",
                                             es, bs, breast, butt) +
                               Wp4ComText(fam, rd) +
                               Wp4NeckText(actor, fam) +
                               NeckRatioText(rd) +
                               (hasBreast ? Wp4CentreText(actor->GetFormID()) : std::string());
        const std::size_t h = std::hash<std::string>{}(line);
        if (s_wp4FitSaid.size() > 4096) s_wp4FitSaid.clear();
        auto [it, fresh] = s_wp4FitSaid.try_emplace(id, h);
        if (!fresh && it->second == h) return;
        it->second = h;
        logger::info("CAPFIX {:08X} baked fit: {}", id, line);
    }

    static const void* CensusSeedShape(RE::Actor* actor, int slot, const RE::hkpListShape* list, std::int32_t n)
    {
        const CapsuleDescriptor::FamilyDesc* f = slot == 3 ? CapsuleDescriptor::DescOf(actor) : nullptr;
        if (f && (f->famFlags & CapsuleDescriptor::kFamNew) && f->slots[3].children && static_cast<std::int32_t>(f->slots[3].count) == n) {
            for (std::int32_t i = 0; i < n; ++i)
                if (f->slots[3].children[i].flags & CapsuleDescriptor::kSeed) return list->childInfo[i].shape;
            return nullptr;
        }
        return n > 15 ? static_cast<const void*>(list->childInfo[15].shape) : nullptr;
    }

    static void ApplyListSlot(RE::Actor* actor, std::uint32_t id, unsigned gen, int slot)
    {
        auto* list = GetNodeListShape(actor, kSlotNode[slot]);
        if (!list) return;
        const std::int32_t n = list->childInfo.size();
        if (n < 1 || n > kMaxListChildren) {
            logger::info("CapFix {:08X} {}-list: implausible childCount {} — skipped", id, kSlotName[slot], n);
            return;
        }
        const int knobs = ObjectHold::CapFixChildKnobs(slot);
        if (knobs > n)
            logger::info("CapFix {:08X} {}-list: {} children live but {} knob blocks — extra knobs skipped",
                         id, kSlotName[slot], n, knobs);

        if (ObjectHold::ShapeCensusOn())
            ShapeCensusNote(id, slot, list, CensusSeedShape(actor, slot, list, n), actor->GetDisplayFullName());

        const CapsuleDescriptor::FamilyDesc* wp4Fam = CapsuleDescriptor::DescOf(actor);
        const bool wp4New = wp4Fam && (wp4Fam->famFlags & CapsuleDescriptor::kFamRtBaked) && wp4Fam->slots[slot].children &&
                            static_cast<std::int32_t>(wp4Fam->slots[slot].count) == n;

        const bool famNewSlot = wp4Fam && (wp4Fam->famFlags & CapsuleDescriptor::kFamNew) && wp4Fam->slots[slot].children &&
                                static_cast<std::int32_t>(wp4Fam->slots[slot].count) == n;
        Wp4Groups wp4Grp;

        if (auto itNs = s_regionRatio.find(actor->GetFormID()); itNs != s_regionRatio.end())
            itNs->second.neutSculpt = !itNs->second.male && wp4Fam && (wp4Fam->famFlags & CapsuleDescriptor::kFamRtBaked) != 0;

        const bool beastHeadSculpted = *ObjectHold::SculptTarget() && SculptAllowsSlot(actor, 3);
        if (slot == 3 && IsBeastSkeletonActor(actor) && !beastHeadSculpted && !wp4New) {

            for (std::int32_t i = 0; i < n && i < kMaxListChildren; ++i) {
                const RE::hkpShape* ch = list->childInfo[i].shape;
                if (!ch || ch->type != RE::hkpShapeType::kCapsule) continue;
                StampBodyMaterial(const_cast<RE::hkpCapsuleShape*>(
                    static_cast<const RE::hkpCapsuleShape*>(ch)));
            }
            return;
        }

        static constexpr const char* kHandChild[5] = { "c1-center", "c2-thumb", "c3-pinky", "c4-fill", "c5-fill" };
        const bool sculptOk = KnobsReachSlot(actor, slot);

        const bool cfKid = PpbApi::IsChildActor(actor);
        // 2026-07-14: the scale term is now PER-CHILD (CapRegionScaleOf) — spine2's breast-support
        // children take the breasts ratio while its main + others take chest. Computed inside the loop.
        bool  wrote = false;
        bool  wroteChild[kMaxListChildren] = {};
        float wa[kMaxListChildren][3], wb[kMaxListChildren][3], wr[kMaxListChildren] = {};
        // ★ 2026-07-20: npcCap is keyed on the BASE NPC FormID (resolved via LookupForm at parse),
        // so it MUST be looked up by the actor's base — not `id`, which is the reference/placed-
        // instance FormID and never equals the base. Yvanni's hooves/breasts + Auri's antlers were
        // stored fine (SKELMAP receipt) but never matched in-game until this. Fall back to id if null.
        const std::uint32_t npcBaseId = actor->GetActorBase() ? actor->GetActorBase()->GetFormID() : id;
        Wp8NpcCapReceipt(id, npcBaseId, slot, wp4Fam, famNewSlot);

        const RegionData* rd = nullptr;
        {
            auto itRd = s_regionRatio.find(actor->GetFormID());
            if (itRd != s_regionRatio.end() && itRd->second.latched) rd = &itRd->second;
        }

        if (wp4New && (slot == 6 || slot == 11))
            Wp4GroupCentres(actor, id, slot, list, n, wp4Fam->slots[slot], sculptOk, npcBaseId, wp4Grp);

        RingFitNote ringFit;
        struct RingFitScope {
            explicit RingFitScope(RingFitNote* a_p) { t_ringFit = a_p; }
            ~RingFitScope() { t_ringFit = nullptr; }
        } ringFitScope(wp4New && ((slot >= 4 && slot <= 6) || slot == 11) ? &ringFit : nullptr);
        // Loop over ALL live children, not just the knob-covered ones (review 2026-07-17 MEDIUM):
        // an npcCap override may target a child BEYOND the knob count (a personal NIF carrying
        // extra seed children) — CapFixChildSlot self-bounds, so haveKnob is simply false there.
        for (std::int32_t i = 0; i < n && i < kMaxListChildren; ++i) {
            char label[48];

            const char* roleNm = famNewSlot ? CapsuleDescriptor::RoleName(wp4Fam->slots[slot].children[i].role) : nullptr;
            if (roleNm)             std::snprintf(label, sizeof(label), "%s.C%d %s", kSlotName[slot], static_cast<int>(i), roleNm);
            else if (slot == 0 && i < 5) std::snprintf(label, sizeof(label), "%s.%s", kSlotName[slot], kHandChild[i]);
            else if (i == 0)        std::snprintf(label, sizeof(label), "%s.main", kSlotName[slot]);
            else                    std::snprintf(label, sizeof(label), "%s.C%d", kSlotName[slot], static_cast<int>(i));
            const RE::hkpShape* ch = list->childInfo[i].shape;
            if (!ch || ch->type != RE::hkpShapeType::kCapsule) {
                logger::info("CapFix {:08X} {}: child shape type {} not a capsule — skipped",
                             id, label, ch ? static_cast<int>(ch->type) : -1);
                continue;
            }
            auto* cap = const_cast<RE::hkpCapsuleShape*>(static_cast<const RE::hkpCapsuleShape*>(ch));
            alignas(16) float va[4], vb[4];
            _mm_store_ps(va, cap->vertexA.quad);
            _mm_store_ps(vb, cap->vertexB.quad);
            logger::debug("CapFix {:08X} gen={} {} BEFORE A=[{:.2f} {:.2f} {:.2f}] B=[{:.2f} {:.2f} {:.2f}] r={:.2f}",
                         id, gen, label,
                         va[0] * kHavokToSkyrim, va[1] * kHavokToSkyrim, va[2] * kHavokToSkyrim,
                         vb[0] * kHavokToSkyrim, vb[1] * kHavokToSkyrim, vb[2] * kHavokToSkyrim,
                         cap->radius * kHavokToSkyrim);
            float a[3], b[3], r;
            // PER-NPC OVERRIDE (2026-07-17): a PPB_skeletons.txt `npcCap` entry for (this actor,
            // slot, child) WINS over the global knob — and drives the child even when no knob block
            // covers it (Enable 0 / beyond the knob count). This is the "personal skeleton" layer:
            // seed children in the shared NIF stay buried for everyone except the named NPC.
            StampBodyMaterial(cap);   // 2026-07-18 sound fix: stamp EVERY live child, knobbed or baked
            if (wp4New) {

                if (Wp4ApplyChild(actor, id, gen, slot, static_cast<int>(i), cap, va, vb, wp4Fam->slots[slot].children[i],
                                  sculptOk, npcBaseId, rd, wp4Grp, label, a, b, r)) {
                    wrote = true;
                    wroteChild[i] = true;
                    wa[i][0] = a[0]; wa[i][1] = a[1]; wa[i][2] = a[2];
                    wb[i][0] = b[0]; wb[i][1] = b[1]; wb[i][2] = b[2];
                    wr[i] = r;
                }
                continue;
            }

            const CapsuleDescriptor::ChildDesc* nfd = famNewSlot ? &wp4Fam->slots[slot].children[i] : nullptr;

            const bool dgLegacy = !famNewSlot && wp4Fam && (wp4Fam->famFlags & CapsuleDescriptor::kFamLegacy) && wp4Fam->slots[slot].children &&
                                  static_cast<std::int32_t>(wp4Fam->slots[slot].count) == n &&
                                  (wp4Fam->slots[slot].children[i].flags & CapsuleDescriptor::kDressGate) != 0;
            // ★ MALE BANK SKIP (2026-08-23 V2.0): there is exactly ONE global cap* bank and it is
            // FEMALE-dialled — writing it onto a male is the 2026-07-15 "males re-scaled + capsules
            // shrunk" regression, re-armed. A male's dial is his BAKE; he takes the knobless baked-q
            // branch below instead. EXCEPTION: an active sculpt gate that admitted him (sculptOk with
            // the gate ON) means a dial session is deliberately driving him — banks apply, exactly
            // how all three male skeletons were sculpted. npcCap (per-NPC layer) stays male-legal.
            const bool gateOn   = *ObjectHold::SculptTarget() != 0;
            const bool maleBank = IsMaleShape(actor) && !gateOn;

            const bool femaleOnly = nfd ? (Wp4BreastColliderRole(nfd->role) && IsMaleShape(actor))
                                        : ((slot == 6 && (i == 11 || i == 12)) && IsMaleShape(actor));
            if (femaleOnly) {
                // every refusal speaks — a silent skip mid-dial reads as "the knob is broken"
                static std::chrono::steady_clock::time_point s_lastFo{};
                const auto nowFo = std::chrono::steady_clock::now();
                if (nowFo - s_lastFo > std::chrono::seconds(10)) {
                    s_lastFo = nowFo;
                    logger::info("CapFix {:08X} {}: BREAST child on a MALE — global knob refused, "
                                 "baked seed left buried (female-only anatomy; use npcCap to "
                                 "override for one named actor)", id, label);
                }
            }

            float pa[3]{}, pb[3]{}, pr = 0.f;
            const bool pubBreast = !nfd && !cfKid && slot == 6 && PpbBreast::Softbody::IsBreastChild(static_cast<int>(i)) &&
                                   PpbBreast::Softbody::BreastCapsule(actor->GetFormID(), static_cast<int>(i), pa, pb, &pr);
            const bool haveKnob = sculptOk && !maleBank && !femaleOnly &&
                                  ObjectHold::CapFixChildSlot(slot, static_cast<int>(i), a, b, r);

            const bool haveNpc  = famNewSlot ? Wp8NpcCapRole(npcBaseId, wp4Fam->slots[slot].children[i], a, b, r)
                                             : ObjectHold::NpcCapOverride(npcBaseId, slot, static_cast<int>(i), a, b, &r);
            if (!haveKnob && !haveNpc && !pubBreast) {
                if (nfd && (nfd->flags & CapsuleDescriptor::kPad)) continue;

                if (slot == 3) {
                    const float hr = BodyScaleRegionRatio(actor, 3, static_cast<int>(i));
                    if (std::fabs(hr - 1.f) > 0.005f) {
                        CapBaseHold(id, slot, static_cast<int>(i), cap);
                        const float cur[7] = {
                            va[0] * kHavokToSkyrim, va[1] * kHavokToSkyrim, va[2] * kHavokToSkyrim,
                            vb[0] * kHavokToSkyrim, vb[1] * kHavokToSkyrim, vb[2] * kHavokToSkyrim,
                            cap->radius * kHavokToSkyrim };
                        auto hbIt = s_headBase.find(cap);
                        bool fresh = (hbIt == s_headBase.end());
                        if (!fresh)
                            for (int c2 = 0; c2 < 7 && !fresh; ++c2)
                                if (std::fabs(cur[c2] - hbIt->second.last[c2]) > 0.05f) fresh = true;
                        auto& hb = s_headBase[cap];
                        if (fresh) std::memcpy(hb.base, cur, sizeof(cur));
                        // node position in the capsule frame: (0, 0, +offset x engine-ish scale);
                        // es approximates the engine scale here — worst-case error ~0.1u on the
                        // centre, second-order versus the drift node-centring prevents.
                        const float cz = kHeadBodyFrameZOffset * CapScaleOf(actor);
                        float na[3], nb[3];
                        for (int ax = 0; ax < 3; ++ax) {
                            const float cc = (ax == 2) ? cz : 0.f;
                            na[ax] = cc + (hb.base[ax]     - cc) * hr;
                            nb[ax] = cc + (hb.base[3 + ax] - cc) * hr;
                        }
                        const float nr = hb.base[6] * hr;
                        WriteCapsule(cap, na, nb, nr);
                        hb.last[0] = na[0]; hb.last[1] = na[1]; hb.last[2] = na[2];
                        hb.last[3] = nb[0]; hb.last[4] = nb[1]; hb.last[5] = nb[2];
                        hb.last[6] = nr;
                        wrote = true;
                        wroteChild[i] = true;
                        wa[i][0] = na[0]; wa[i][1] = na[1]; wa[i][2] = na[2];
                        wb[i][0] = nb[0]; wb[i][1] = nb[1]; wb[i][2] = nb[2];
                        wr[i] = nr;
                        logger::debug("CapFix {:08X} APPLIED {} headRatio={:.3f} node-centred "
                                      "A=[{:.2f} {:.2f} {:.2f}] B=[{:.2f} {:.2f} {:.2f}] r={:.2f}",
                                      id, label, hr, na[0], na[1], na[2], nb[0], nb[1], nb[2], nr);
                    }
                } else {
                    // ── KNOBLESS BAKED CHILDREN (2026-08-23 V2.0, the male-ship wire) ─────────
                    // An actor whose dial lives in his BAKED nif — every male at maleGeometry 1
                    // (the bank skip above), and any actor a sculpt gate excludes — still needs
                    // ReShape: the OBody q measured for him at latch. Same self-healing captured-
                    // base machinery as the head branch, but through ApplyScaleShape's own q/rb
                    // ring/long-bone semantics with es OFF: the engine bakes actor scale into the
                    // live shape at rig creation, so captured-live x q is his true silhouette.
                    // Always resolve base x q against the LIVE value: when q returns to 1.0 the
                    // capsule must come home to its baked base, exactly like the knob path
                    // rewriting from the bank every pass.
                    CapBaseHold(id, slot, static_cast<int>(i), cap);
                    float cur[7] = {
                        va[0] * kHavokToSkyrim, va[1] * kHavokToSkyrim, va[2] * kHavokToSkyrim,
                        vb[0] * kHavokToSkyrim, vb[1] * kHavokToSkyrim, vb[2] * kHavokToSkyrim,
                        cap->radius * kHavokToSkyrim };
                    PfUnturnCur(actor, slot, static_cast<int>(i), cap, cur);
                    BfUnturnCur(actor, slot, static_cast<int>(i), cap, cur);
                    auto bbIt = s_bakedBase.find(cap);
                    bool fresh = (bbIt == s_bakedBase.end());
                    if (!fresh)
                        for (int c2 = 0; c2 < 7 && !fresh; ++c2)
                            if (std::fabs(cur[c2] - bbIt->second.last[c2]) > 0.05f) fresh = true;
                    auto& bb = s_bakedBase[cap];
                    if (fresh) {
                        std::memcpy(bb.base, cur, sizeof(cur));
                        float dgLift = 0.f;
                        if (dgLegacy && DressGate::HeldDrop(actor, static_cast<int>(i), cur[2], cur[5], &dgLift)) {
                            bb.base[2] += dgLift;
                            bb.base[5] += dgLift;
                        }
                    }
                    float na[3]  = { bb.base[0], bb.base[1], bb.base[2] };
                    float nb2[3] = { bb.base[3], bb.base[4], bb.base[5] };
                    float nr     = bb.base[6];
                    if (nfd)
                        Wp4ScaleShape(actor, slot, nfd->reshape >= 0 ? static_cast<int>(nfd->reshape) : -1,
                                      (nfd->flags & CapsuleDescriptor::kUvFree) != 0, 1.f, na, nb2, &nr);
                    else
                        ApplyScaleShape(actor, slot, static_cast<int>(i), na, nb2, &nr, /*withEs=*/false);
                    if (dgLegacy) {
                        const float dz = DressGate::RoofDropForDress(actor, true) * EngineBuildScaleOf(actor);
                        na[2]  -= dz;
                        nb2[2] -= dz;
                        DressGate::NoteRoofWritten(actor, static_cast<int>(i), dz, na[2], nb2[2]);
                    }
                    float drift = 0.f;
                    const float fin[7] = { na[0], na[1], na[2], nb2[0], nb2[1], nb2[2], nr };
                    for (int c2 = 0; c2 < 7; ++c2)
                        if (std::fabs(fin[c2] - cur[c2]) > drift) drift = std::fabs(fin[c2] - cur[c2]);
                    if (drift > 0.01f) {
                        WriteCapsule(cap, na, nb2, nr);
                        wrote = true;
                        wroteChild[i] = true;
                        wa[i][0] = na[0];  wa[i][1] = na[1];  wa[i][2] = na[2];
                        wb[i][0] = nb2[0]; wb[i][1] = nb2[1]; wb[i][2] = nb2[2];
                        wr[i] = nr;
                        logger::debug("CapFix {:08X} APPLIED {} baked-q "
                                      "A=[{:.2f} {:.2f} {:.2f}] B=[{:.2f} {:.2f} {:.2f}] r={:.2f}",
                                      id, label, na[0], na[1], na[2], nb2[0], nb2[1], nb2[2], nr);
                    }
                    std::memcpy(bb.last, fin, sizeof(fin));
                }
                continue;
            }
            // ── MORPH-DRIVEN TRANSLATION (2026-07-18, Report 21): displacement capsules MOVE with
            // their region net instead of inflating — breasts ride forward(+Y)/up(+Z), the butt
            // cheeks ride backward(−Y). Signed and linear through zero (petite pulls them inward).
            // Offsets are zero-scale bone-local u, added BEFORE the es multiply below so they scale
            // with the skeleton exactly like the base geometry.
            // ── UV ReShape, free capsules ──────────────────────────────────────────────────────
            // ONE path per channel. No fallback: if the landmark is absent the capsule keeps its
            // knob value untouched, which is the honest outcome — never a guess from another
            // measurement system that the log then describes incorrectly.
            if (!nfd && !cfKid && slot == 6 && (i == 11 || i == 12) && !pubBreast) {
                float ua[3], ub[3], ur;
                if (rd && UvBreastCapsule(*rd, ua, ub, &ur)) {
                    // fully computed from her own anatomy; mirror X for the left breast
                    const float sx = (a[0] + b[0]) < 0.f ? -1.f : 1.f;
                    a[0] = ua[0] * sx; a[1] = ua[1]; a[2] = ua[2];
                    b[0] = ub[0] * sx; b[1] = ub[1]; b[2] = ub[2];
                    r = ur;
                }
            } else if (!nfd && !cfKid && slot == 11 && (i == 16 || i == 17)) {
                float lb[3];
                if (ButtLandmarkDelta(actor, lb)) {
                    // position: translate to HER cheek. X mirrors per side (landmark is sampled
                    // on the right, body is symmetric).
                    const float sx = (a[0] + b[0]) < 0.f ? -1.f : 1.f;
                    a[0] += lb[0] * sx; b[0] += lb[0] * sx;
                    a[1] += lb[1];      b[1] += lb[1];
                    a[2] += lb[2];      b[2] += lb[2];
                }
                // radius: same radial ratio the rings use (user spec — the cheeks scale too)
                float br;
                if (rd && UvRegionRatio(*rd, BodyScale::kButt, &br)) r *= br;
            }

            bool fromBreast = false;
            if (pubBreast) {
                std::memcpy(a, pa, sizeof pa); std::memcpy(b, pb, sizeof pb); r = pr;
                fromBreast = true;
            }

            const float dgDropK = dgLegacy ? DressGate::RoofDropForDress(actor, true) : 0.f;
            if (dgDropK > 0.f) {
                a[2] -= dgDropK;
                b[2] -= dgDropK;
            }
            // ReShape == ReScale (2026-07-19c): measured shape scales radial endpoints + radius
            // exactly like es; slider mode stays radius-only (legacy). See ApplyScaleShape.
            if (!fromBreast) {
                if (nfd)
                    Wp4ScaleShape(actor, slot, nfd->reshape >= 0 ? static_cast<int>(nfd->reshape) : -1,
                                  (nfd->flags & CapsuleDescriptor::kUvFree) != 0, CapScaleOf(actor), a, b, &r);
                else
                    ApplyScaleShape(actor, slot, static_cast<int>(i), a, b, &r);
            }
            // ★ HEAD RATIO ON THE KNOB PATH (AUDIT FIX 2026-09-04, doc 08 C4 was LIVE, not latent).
            // The head channel (nose->chin vs neutral, from the disk facegen) used to land ONLY in
            // the knobless branch below - written when the head had no knobs. Every human head
            // child has carried a knob since the 2026-07-19 seed extension (capHeadEnable +
            // C1..C24 all 1 in the live file), so haveKnob is true for all 25 and the ratio never
            // reached a single human-female head capsule; "region=head ratio=1.029" printed while
            // the face stayed put. Same rules as the knobless branch, restated with es present:
            //   * FULL 3D incl. Z (the head is the end of the chain, not a ring);
            //   * scale about the XP32 HEAD NODE - which sits kHeadBodyFrameZOffset above the
            //     capsule frame - so node-centred scaling keeps the capsules ON the face;
            //   * the knob values are scale-1 dial values and ApplyScaleShape just multiplied
            //     them by es, so the node sits at z = offset x es in this frame. The knobless
            //     branch reads a LIVE (already-engine-scaled) shape and therefore omits es; the
            //     two paths agree by construction.
            //   * LmIndexForRegion(kHead) is -1, so ApplyScaleShape never touched the head and
            //     there is no double application.
            if (slot == 3) {
                const float hr = BodyScaleRegionRatio(actor, 3, static_cast<int>(i));
                if (std::fabs(hr - 1.f) > 0.005f) {
                    const float cz = kHeadBodyFrameZOffset * CapScaleOf(actor);
                    for (int ax = 0; ax < 3; ++ax) {
                        const float cc = (ax == 2) ? cz : 0.f;
                        a[ax] = cc + (a[ax] - cc) * hr;
                        b[ax] = cc + (b[ax] - cc) * hr;
                    }
                    r *= hr;
                    static std::atomic<int> s_headKnobSaid{ 0 };
                    if (s_headKnobSaid.exchange(1) == 0)
                        logger::info("CapFix {:08X}: head ratio {:.3f} applied on the KNOB path (first time this "
                                     "session) - the head channel now reaches knobbed head capsules", id, hr);
                }
            }
            if (dgLegacy) DressGate::NoteRoofWritten(actor, static_cast<int>(i), dgDropK * CapScaleOf(actor), a[2], b[2]);

            if (std::fabs(a[0]-b[0]) < 0.01f && std::fabs(a[1]-b[1]) < 0.01f && std::fabs(a[2]-b[2]) < 0.01f)
                b[2] += 0.15f;
            WriteCapsule(cap, a, b, r);
            wrote = true;
            wroteChild[i] = true;
            wa[i][0] = a[0]; wa[i][1] = a[1]; wa[i][2] = a[2];
            wb[i][0] = b[0]; wb[i][1] = b[1]; wb[i][2] = b[2];
            wr[i] = r;
            logger::debug("CapFix {:08X} APPLIED {} A=[{:.1f} {:.1f} {:.1f}] B=[{:.1f} {:.1f} {:.1f}] r={:.1f}",
                         id, label, a[0], a[1], a[2], b[0], b[1], b[2], r);
        }
        if (wp4New && (slot == 6 || slot == 11)) Wp4GroupNoteWrite(actor, slot, rd, wp4Grp);
        if (wp4New && slot == 11) Wp4FitReceipt(actor, id, wp4Fam, rd, wp4Grp);
        if (ringFit.any) RingFitReceipt(id, slot, rd, ringFit);
        if (!wrote) return;
        RepatchListAabb(list);
        MirrorListToLeft(actor, id, slot, wroteChild, wa, wb, wr);
    }

    // ── CAP FIX console entry (2026-07-02 rework): EVERYTHING in-game, no file. Select the NPC in the
    // console, then:  capfix                      → prints her current R-hand capsule
    //                 capfix ax ay az bx by bz r  → writes it NOW + all other driven NPCs follow.
    // ══ ReTouch GEOMETRY EXPORTS (2026-07-24) ═══════════════════════════════════════════════
    // The ghost-zone/touch layer reads the LIVE capsule geometry — the same bodies the apply
    // path writes — so touch zones inherit ReScale + ReShape + the head channel by construction.
    static RE::hkpRigidBody* SlotHkBody(RE::Actor* actor, int slot)
    {
        if (!actor || slot < 0 || slot > 11) return nullptr;
        auto* hn = FindNode(actor, kSlotNode[slot]);
        if (!hn) return nullptr;
        auto* colObj = hn->collisionObject.get();
        if (!colObj) return nullptr;
        auto* body = static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody();
        return body ? body->GetRigidBody() : nullptr;
    }
    bool SlotBodyPoseU(RE::Actor* actor, int slot, float posOutU[3], float rotOut[9])
    {
        auto* hkp = SlotHkBody(actor, slot);
        if (!hkp) return false;
        const auto& T = hkp->motion.motionState.transform;
        alignas(16) float t[4], c0[4], c1[4], c2[4];
        _mm_store_ps(t,  T.translation.quad);
        _mm_store_ps(c0, T.rotation.col0.quad);
        _mm_store_ps(c1, T.rotation.col1.quad);
        _mm_store_ps(c2, T.rotation.col2.quad);
        posOutU[0] = t[0] * kHavokToSkyrim; posOutU[1] = t[1] * kHavokToSkyrim; posOutU[2] = t[2] * kHavokToSkyrim;
        for (int r = 0; r < 3; ++r) {
            rotOut[r * 3 + 0] = (r == 0 ? c0[0] : (r == 1 ? c0[1] : c0[2]));
            rotOut[r * 3 + 1] = (r == 0 ? c1[0] : (r == 1 ? c1[1] : c1[2]));
            rotOut[r * 3 + 2] = (r == 0 ? c2[0] : (r == 1 ? c2[1] : c2[2]));
        }
        return true;
    }
    // Sided body getter (2026-07-29, the mapping-HUD session): slot geometry for the LEFT twin.
    // kSlotNodeL[slot] is null for center slots — callers skip those.
    static RE::hkpRigidBody* SlotHkBodySide(RE::Actor* actor, int slot, bool left)
    {
        if (!actor || slot < 0 || slot > 11) return nullptr;
        const char* nm = left ? kSlotNodeL[slot] : kSlotNode[slot];
        if (!nm) return nullptr;
        auto* hn = FindNode(actor, nm);
        if (!hn) return nullptr;
        auto* colObj = hn->collisionObject.get();
        if (!colObj) return nullptr;
        auto* body = static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody();
        return body ? body->GetRigidBody() : nullptr;
    }
    bool SlotHasLeftTwin(int slot) { return slot >= 0 && slot < 12 && kSlotNodeL[slot] != nullptr; }

    // Raw-body capsule read (touch API): the same transform math as ReadCapsuleWorldUSide,
    // but addressed by the hkpRigidBody pointer itself — for bodies PPB created directly
    // (garment chords), which have no slot/node address.
    bool ReadCapsuleWorldFromBody(void* hkpBody, float aOutU[3], float bOutU[3], float* rOutU)
    {
        auto* hkp = static_cast<RE::hkpRigidBody*>(hkpBody);
        if (!hkp || (reinterpret_cast<std::uintptr_t>(hkp) & 7) != 0) return false;
        auto* col = hkp->GetCollidableRW();
        const RE::hkpShape* shape = col ? col->shape : nullptr;
        if (!shape || shape->type != RE::hkpShapeType::kCapsule) return false;
        const auto* cap = static_cast<const RE::hkpCapsuleShape*>(shape);
        alignas(16) float t[4], c0[4], c1[4], c2[4];
        const auto& ms = hkp->motion.motionState.transform;
        _mm_store_ps(t,  ms.translation.quad);
        _mm_store_ps(c0, ms.rotation.col0.quad);
        _mm_store_ps(c1, ms.rotation.col1.quad);
        _mm_store_ps(c2, ms.rotation.col2.quad);
        float pos[3], R[9];
        for (int i = 0; i < 3; ++i) pos[i] = t[i] * kHavokToSkyrim;
        R[0]=c0[0]; R[1]=c1[0]; R[2]=c2[0];
        R[3]=c0[1]; R[4]=c1[1]; R[5]=c2[1];
        R[6]=c0[2]; R[7]=c1[2]; R[8]=c2[2];
        alignas(16) float va[4], vb[4];
        _mm_store_ps(va, cap->vertexA.quad);
        _mm_store_ps(vb, cap->vertexB.quad);
        for (int i = 0; i < 3; ++i) {
            aOutU[i] = pos[i] + (R[i*3+0]*va[0] + R[i*3+1]*va[1] + R[i*3+2]*va[2]) * kHavokToSkyrim;
            bOutU[i] = pos[i] + (R[i*3+0]*vb[0] + R[i*3+1]*vb[1] + R[i*3+2]*vb[2]) * kHavokToSkyrim;
        }
        if (rOutU) *rOutU = cap->radius * kHavokToSkyrim;
        return true;
    }

    // ── WEAPON SEGMENT (2026-07-30, touch API rev 1.1) ──────────────────────────────────
    // The API's first weapon probe was the weapon BODY position — which sits at the HILT, in
    // the player's fist. Prodding an NPC with the blade TIP therefore never registered (the
    // physical push is Havok collision, a different system — the API is geometry-only and was
    // measuring from the wrong point). This reads the weapon's actual collision shape and
    // returns its long axis as a world segment, so blade contact measures blade-to-capsule.
    // Shape coverage: capsule (exact), list (first capsule child), box (long axis, second
    // extent as radius). Anything else falls back to a zero-length segment at the body
    // position — and the ONE-SHOT log below records what shape the weapon actually carried,
    // so extending coverage is an evidence decision, not a guess.
    bool WeaponSegmentU(bool left, float aOutU[3], float bOutU[3], float* rOutU)
    {
        auto* hig = Interop::GetHiggs();
        if (!hig) return false;
        auto* ni = hig->GetWeaponRigidBody(left);
        if (!ni) return false;
        // bhkRigidBody wrapper -> hkpRigidBody at +0x10 (the PortBhkRigidBody layout,
        // static_assert'd in NpcFingerTest.cpp; same read HkOf does there).
        auto* hkp = *reinterpret_cast<RE::hkpRigidBody**>(reinterpret_cast<std::uintptr_t>(ni) + 0x10);
        if (!hkp || (reinterpret_cast<std::uintptr_t>(hkp) & 7) != 0) return false;
        auto* col = hkp->GetCollidableRW();
        const RE::hkpShape* shape = col ? col->shape : nullptr;

        // body world transform (the ReadCapsuleWorldUSide math)
        alignas(16) float t[4], c0[4], c1[4], c2[4];
        const auto& ms = hkp->motion.motionState.transform;
        _mm_store_ps(t,  ms.translation.quad);
        _mm_store_ps(c0, ms.rotation.col0.quad);
        _mm_store_ps(c1, ms.rotation.col1.quad);
        _mm_store_ps(c2, ms.rotation.col2.quad);
        float pos[3], R[9];
        for (int i = 0; i < 3; ++i) pos[i] = t[i] * kHavokToSkyrim;
        R[0]=c0[0]; R[1]=c1[0]; R[2]=c2[0];
        R[3]=c0[1]; R[4]=c1[1]; R[5]=c2[1];
        R[6]=c0[2]; R[7]=c1[2]; R[8]=c2[2];
        auto toWorld = [&](const float v[3], float out[3]) {
            for (int i = 0; i < 3; ++i)
                out[i] = pos[i] + (R[i*3+0]*v[0] + R[i*3+1]*v[1] + R[i*3+2]*v[2]) * kHavokToSkyrim;
        };
        // Same rotation, but for vectors already in GAME units (the weapon form's bound box).
        auto toWorldU = [&](const float v[3], float out[3]) {
            for (int i = 0; i < 3; ++i)
                out[i] = pos[i] + (R[i*3+0]*v[0] + R[i*3+1]*v[1] + R[i*3+2]*v[2]);
        };
        // LAST RESORT before the hilt point (2026-07-30, census-driven): this machine's weapon
        // list holds three kConvexTransform children — a wrapper CommonLibVR has no header for,
        // and guessing its layout is how plugins crash. The equipped weapon FORM's bound box is
        // a stable public structure in the same model space the collision body transforms, so
        // its long axis IS the blade segment: no Havok layout guessing at all.
        auto tryBoundSegment = [&]() -> bool {
            auto* pl = RE::PlayerCharacter::GetSingleton();
            auto* frm = pl ? pl->GetEquippedObject(left) : nullptr;
            auto* bo  = frm ? frm->As<RE::TESBoundObject>() : nullptr;
            if (!bo) return false;
            const auto& bd = bo->boundData;
            float mn[3] = { (float)bd.boundMin.x, (float)bd.boundMin.y, (float)bd.boundMin.z };
            float mx[3] = { (float)bd.boundMax.x, (float)bd.boundMax.y, (float)bd.boundMax.z };
            float ext[3], ctr[3];
            for (int i = 0; i < 3; ++i) { ext[i] = (mx[i] - mn[i]) * 0.5f; ctr[i] = (mx[i] + mn[i]) * 0.5f; }
            int ax = 0;
            if (ext[1] > ext[ax]) ax = 1;
            if (ext[2] > ext[ax]) ax = 2;
            if (ext[ax] < 2.f) return false;               // degenerate bound — not a real blade
            float ea[3] = { ctr[0], ctr[1], ctr[2] }, eb[3] = { ctr[0], ctr[1], ctr[2] };
            ea[ax] -= ext[ax]; eb[ax] += ext[ax];
            toWorldU(ea, aOutU); toWorldU(eb, bOutU);
            float second = 0.f;
            for (int i = 0; i < 3; ++i) if (i != ax && ext[i] > second) second = ext[i];
            if (rOutU) *rOutU = second > 0.5f ? second : 0.5f;
            static std::atomic<int> s_boundLogged{ 0 };
            if (s_boundLogged.exchange(1, std::memory_order_relaxed) == 0)
                logger::info("API weapon probe: FORM-BOUND blade segment (axis={} len={:.0f}u "
                             "r={:.1f}u) — the collision children are kConvexTransform wrappers "
                             "with no readable header", ax, ext[ax] * 2.f, second);
            return true;
        };
        auto fallbackPoint = [&]() {
            if (tryBoundSegment()) return true;
            for (int i = 0; i < 3; ++i) { aOutU[i] = pos[i]; bOutU[i] = pos[i]; }
            if (rOutU) *rOutU = 0.f;
            return true;
        };

        static std::atomic<int> s_shapeLogged{ 0 };
        const int st = shape ? (int)shape->type : -1;
        if (s_shapeLogged.exchange(1, std::memory_order_relaxed) == 0)
            logger::info("API weapon shape: hkpShapeType={} ({}) — capsule/list/box are read as a "
                         "segment, others fall back to the hilt point", st,
                         st == (int)RE::hkpShapeType::kCapsule ? "capsule" :
                         st == (int)RE::hkpShapeType::kList    ? "list" :
                         st == (int)RE::hkpShapeType::kBox     ? "box" : "OTHER");
        if (!shape) return fallbackPoint();

        const RE::hkpCapsuleShape* cap = nullptr;
        if (shape->type == RE::hkpShapeType::kCapsule) {
            cap = static_cast<const RE::hkpCapsuleShape*>(shape);
        } else if (shape->type == RE::hkpShapeType::kList) {
            auto* list = static_cast<const RE::hkpListShape*>(shape);
            // Evidence log (2026-07-30): the weapon body IS a list on this machine, yet no
            // capsule child was found and the probe silently degraded to the hilt point —
            // the blade-vs-neck test produced nothing. One-shot census of the child types
            // so the next reader extension is built against what weapons actually carry.
            static std::atomic<int> s_kidsLogged{ 0 };
            if (s_kidsLogged.exchange(1, std::memory_order_relaxed) == 0) {
                char kids[96]; int kn = 0;
                for (const auto& ci : list->childInfo) {
                    if (kn > (int)sizeof(kids) - 8) break;
                    kn += std::snprintf(kids + kn, sizeof(kids) - kn, "%s%d",
                                        kn ? " " : "", ci.shape ? (int)ci.shape->type : -1);
                }
                logger::info("API weapon list children: {} type(s) = [{}] "
                             "(capsule=5 box=4 convexVerts=6 convexTranslate=11 convexTransform=12)",
                             list->childInfo.size(), kids);
            }
            for (const auto& ci : list->childInfo)
                if (ci.shape && ci.shape->type == RE::hkpShapeType::kCapsule) {
                    cap = static_cast<const RE::hkpCapsuleShape*>(ci.shape); break;
                }
            // ★ 2026-08-01 — THE LIST'S OWN CACHED AABB (user-caught: "Iron Rapier", a mod
            // weapon, produced haptics and moved her capsules while the API saw NOTHING).
            // Its children are kConvexTransform (no public header) AND its form carries no
            // usable OBND — mod authors frequently never recalculate bounds — so the probe
            // fell all the way through to the HILT POINT, which sits in your fist 40-70u from
            // the blade. That is the exact tier-1 failure the segment reader was built to fix,
            // reached by a different road.
            // hkpListShape caches its union AABB for the broadphase (aabbCenter /
            // aabbHalfExtents) — PPB already reads and repatches these fields in
            // RepatchListAabb, so the layout is proven in our own shipped code. That AABB IS
            // the weapon's real collision extent, and it needs no author cooperation and no
            // guessing at a child's private layout: long axis = the blade line, second extent
            // = its half-thickness. Tried BEFORE the form bound, which is now the last resort.
            if (!cap) {
                alignas(16) float he[4], ct[4];
                _mm_store_ps(he, list->aabbHalfExtents.quad);
                _mm_store_ps(ct, list->aabbCenter.quad);
                int ax = 0;
                if (he[1] > he[ax]) ax = 1;
                if (he[2] > he[ax]) ax = 2;
                const float lenU = he[ax] * 2.f * kHavokToSkyrim;
                if (lenU >= 2.f) {                       // a real blade, not a degenerate box
                    float ea[3] = { ct[0], ct[1], ct[2] }, eb[3] = { ct[0], ct[1], ct[2] };
                    ea[ax] -= he[ax]; eb[ax] += he[ax];
                    toWorld(ea, aOutU); toWorld(eb, bOutU);
                    // ★ RADIUS = the THINNEST cross-section, not the widest (2026-08-01,
                    // user-caught). The AABB is the union of ALL children — on the Iron Rapier
                    // that is blade + hilt + pommel, so its widest cross-section is the SWEPT
                    // HILT (measured 5.6u ~ 8cm, a hand-guard). Taking the larger extent made
                    // every blade contact read ~-5u "deep" from mere proximity. The smaller
                    // non-axis extent is blade THICKNESS, which is what "did the blade touch
                    // her" actually wants. An axe loses its head's width the same way — correct
                    // for a contact test, and the honest direction: under-reading costs a
                    // grazing hit, over-reading fabricates penetration depth a consumer trusts.
                    float wide = 0.f, thin = 1e9f;
                    for (int i = 0; i < 3; ++i) {
                        if (i == ax) continue;
                        if (he[i] > wide) wide = he[i];
                        if (he[i] < thin) thin = he[i];
                    }
                    float rU = thin * kHavokToSkyrim;
                    const float rCapU = ObjectHold::ApiWeaponRMaxU();   // ceiling still applies
                    if (rCapU > 0.f && rU > rCapU) rU = rCapU;
                    if (rU < 0.5f) rU = 0.5f;                           // never degenerate
                    if (rOutU) *rOutU = rU;
                    static std::atomic<int> s_listAabbLogged{ 0 };
                    if (s_listAabbLogged.exchange(1, std::memory_order_relaxed) == 0)
                        logger::info("API weapon probe: LIST-AABB blade segment (axis={} len={:.0f}u "
                                     "r={:.1f}u) — cross-section thin={:.1f}u wide={:.1f}u; the WIDE "
                                     "one is the guard/head and is deliberately NOT the radius",
                                     ax, lenU, rU, thin * kHavokToSkyrim, wide * kHavokToSkyrim);
                    return true;
                }
            }
        }
        if (cap) {
            alignas(16) float va[4], vb[4];
            _mm_store_ps(va, cap->vertexA.quad);
            _mm_store_ps(vb, cap->vertexB.quad);
            toWorld(va, aOutU); toWorld(vb, bOutU);
            if (rOutU) *rOutU = cap->radius * kHavokToSkyrim;
            return true;
        }
        if (shape->type == RE::hkpShapeType::kBox) {
            auto* box = static_cast<const RE::hkpBoxShape*>(shape);
            alignas(16) float he[4];
            _mm_store_ps(he, box->halfExtents.quad);
            int ax = 0;
            if (he[1] > he[ax]) ax = 1;
            if (he[2] > he[ax]) ax = 2;
            float ea[3] = { 0, 0, 0 }, eb[3] = { 0, 0, 0 };
            ea[ax] = -he[ax]; eb[ax] = he[ax];
            toWorld(ea, aOutU); toWorld(eb, bOutU);
            float second = 0.f;
            for (int i = 0; i < 3; ++i) if (i != ax && he[i] > second) second = he[i];
            if (rOutU) *rOutU = second * kHavokToSkyrim;
            return true;
        }
        return fallbackPoint();
    }

    // ── HELD-OBJECT SEGMENT (2026-08-19) ────────────────────────────────────────────────────
    // The object probe was a single SPHERE (`worldBound.center` + `worldBound.radius`). For a
    // 3x3x18u DD plug that is a ~9u ball: it reads "touching" from a hand's width away and can
    // never express an INSERTION DEPTH, so every orifice/depth consumer of an OBJECT contact was
    // being misled (VRTE report 23 s7.6 gap 2). Cure = the one WeaponSegmentU already uses: the
    // base form's bound box, longest axis as the segment, second extent as the radius. The bound
    // box is a stable public structure in the same model space the 3D transforms, so there is no
    // Havok layout guessing at all.
    //
    // Returns false for a degenerate/absent bound so the caller keeps the sphere — a small round
    // object is genuinely a sphere and the old path is correct for it.
    bool ObjectSegmentU(RE::TESObjectREFR* refr, float aOutU[3], float bOutU[3], float* rOutU)
    {
        if (!refr) return false;
        auto* d3 = refr->Get3D();
        if (!d3) return false;
        auto* base = refr->GetBaseObject();
        auto* bo   = base ? base->As<RE::TESBoundObject>() : nullptr;
        if (!bo) return false;

        const auto& bd = bo->boundData;
        float mn[3] = { (float)bd.boundMin.x, (float)bd.boundMin.y, (float)bd.boundMin.z };
        float mx[3] = { (float)bd.boundMax.x, (float)bd.boundMax.y, (float)bd.boundMax.z };
        float ext[3], ctr[3];
        for (int i = 0; i < 3; ++i) { ext[i] = (mx[i] - mn[i]) * 0.5f; ctr[i] = (mx[i] + mn[i]) * 0.5f; }
        int ax = 0;
        if (ext[1] > ext[ax]) ax = 1;
        if (ext[2] > ext[ax]) ax = 2;

        // Degenerate or near-isotropic bound -> the sphere probe is the honest description.
        // 2.0u mirrors WeaponSegmentU's floor; the aspect test keeps cubes/balls on the old path.
        float second = 0.f;
        for (int i = 0; i < 3; ++i) if (i != ax && ext[i] > second) second = ext[i];
        if (ext[ax] < 2.f) return false;
        if (second > 0.f && ext[ax] / second < 1.5f) return false;

        // model -> world through the object's OWN 3D transform. `world * point` is the idiom
        // CapFix.cpp:2346 already uses for landmark markers (rotate * scale + translate).
        const RE::NiPoint3 ea{ ax == 0 ? ctr[0] - ext[0] : ctr[0],
                               ax == 1 ? ctr[1] - ext[1] : ctr[1],
                               ax == 2 ? ctr[2] - ext[2] : ctr[2] };
        const RE::NiPoint3 eb{ ax == 0 ? ctr[0] + ext[0] : ctr[0],
                               ax == 1 ? ctr[1] + ext[1] : ctr[1],
                               ax == 2 ? ctr[2] + ext[2] : ctr[2] };
        const RE::NiPoint3 wa = d3->world * ea;
        const RE::NiPoint3 wb = d3->world * eb;
        aOutU[0] = wa.x; aOutU[1] = wa.y; aOutU[2] = wa.z;
        bOutU[0] = wb.x; bOutU[1] = wb.y; bOutU[2] = wb.z;

        // Radius = the second extent, SCALED like the endpoints, then capped. The cap is the same
        // reasoning as the blade-radius cap: a wide flat item's second extent is its breadth, not
        // its thickness, and an uncapped barrel reads "deep" from well off-axis.
        const float sc = d3->world.scale > 0.f ? d3->world.scale : 1.f;
        float r = second * sc;
        const float rCap = ObjectHold::ApiObjectRMaxU();
        if (rCap > 0.f && r > rCap) r = rCap;
        if (rOutU) *rOutU = r > 0.25f ? r : 0.25f;
        return true;
    }

    static bool BodyBoxU(const void* ni, ObjBoxU& out, float capU, const char* what,
                         std::atomic<int>& logged)
    {
        if (!ni) return false;
        auto* hkp = *reinterpret_cast<RE::hkpRigidBody**>(reinterpret_cast<std::uintptr_t>(ni) + 0x10);
        if (!hkp || (reinterpret_cast<std::uintptr_t>(hkp) & 7) != 0) return false;
        auto* col = hkp->GetCollidableRW();
        const RE::hkpShape* shape = col ? col->shape : nullptr;
        if (!shape || (reinterpret_cast<std::uintptr_t>(shape) & 7) != 0) return false;

        // LOCAL AABB via the shape's own virtual, identity transform in -> local box out. This is
        // vtable slot 07 and it is what HIGGS itself calls on a live shape every placement frame,
        // on the main thread. Going through the engine means ZERO layout guessing: a census of 372
        // ground models on this rig found 278 convexVertices / 89 box / 4 list / 1 capsule and no
        // MOPP, but the exotic tail (kConvexTransform / kConvexTranslate) has no CommonLibVR header
        // at all, and guessing that layout is how plugins crash.
        alignas(16) RE::hkTransform ident{};
        ident.rotation.col0.quad = _mm_setr_ps(1.f, 0.f, 0.f, 0.f);
        ident.rotation.col1.quad = _mm_setr_ps(0.f, 1.f, 0.f, 0.f);
        ident.rotation.col2.quad = _mm_setr_ps(0.f, 0.f, 1.f, 0.f);
        ident.translation.quad   = _mm_setzero_ps();
        alignas(16) RE::hkAabb ab{};
        shape->GetAabbImpl(ident, 0.f, ab);
        alignas(16) float amin[4], amax[4];
        _mm_store_ps(amin, ab.min.quad);
        _mm_store_ps(amax, ab.max.quad);

        float lc[3], he[3];
        for (int i = 0; i < 3; ++i) {
            lc[i] = (amax[i] + amin[i]) * 0.5f;
            he[i] = (amax[i] - amin[i]) * 0.5f;
            if (!(he[i] == he[i])) return false;                 // NaN shape -> keep the old path
        }

        alignas(16) float t[4], c0[4], c1[4], c2[4];
        const auto& ms = hkp->motion.motionState.transform;
        _mm_store_ps(t,  ms.translation.quad);
        _mm_store_ps(c0, ms.rotation.col0.quad);
        _mm_store_ps(c1, ms.rotation.col1.quad);
        _mm_store_ps(c2, ms.rotation.col2.quad);
        float pos[3], R[9];
        for (int i = 0; i < 3; ++i) pos[i] = t[i] * kHavokToSkyrim;
        R[0]=c0[0]; R[1]=c1[0]; R[2]=c2[0];
        R[3]=c0[1]; R[4]=c1[1]; R[5]=c2[1];
        R[6]=c0[2]; R[7]=c1[2]; R[8]=c2[2];

        for (int i = 0; i < 3; ++i) {
            out.h[i] = he[i] * kHavokToSkyrim;
            out.c[i] = pos[i] + (R[i*3+0]*lc[0] + R[i*3+1]*lc[1] + R[i*3+2]*lc[2]) * kHavokToSkyrim;
        }
        for (int i = 0; i < 9; ++i) out.R[i] = R[i];

        // SANITY, in SlabWrite's spirit: a garbage box must never become a body-sized collider.
        // Below the floor the item is genuinely tiny and the old sphere is the honest description;
        // above the ceiling something is wrong and we refuse rather than engulf her.
        const float cap = capU;
        for (int i = 0; i < 3; ++i) {
            if (out.h[i] < 0.05f) return false;
            if (cap > 0.f && out.h[i] > cap) return false;
        }

        // One-shot census: name the shape type actually found and its measured size, so the very
        // first session says what a yoke / a full armour / a robe really carries instead of us
        // reasoning about it. Same idiom as the weapon-shape census above.
        if (logged.exchange(1) == 0) {
            logger::info("API {} box: hkpShapeType={} half=[{:.1f} {:.1f} {:.1f}]u "
                         "centre-offset=[{:.1f} {:.1f} {:.1f}]u — this body's REAL collision "
                         "shape drives contact",
                         what, static_cast<int>(shape->type),
                         out.h[0], out.h[1], out.h[2],
                         lc[0] * kHavokToSkyrim, lc[1] * kHavokToSkyrim, lc[2] * kHavokToSkyrim);
        }
        return true;
    }

    bool ObjectBoxU(bool left, ObjBoxU& out)
    {
        auto* hig = Interop::GetHiggs();
        if (!hig) return false;
        static std::atomic<int> s_objLogged{ 0 };
        return BodyBoxU(hig->GetGrabbedRigidBody(left),          // slot 26; null unless actually held
                        out, ObjectHold::ObjectBoxMaxU(), "object", s_objLogged);
    }

    // ★ THE PALM (2026-09-06, user in VR): "HIGGS's box IS the palm, it always has been; all our
    // fingers are just extensions of it." HIGGS's hand body (slot 24) read exactly like the held
    // object. It is what physically pushes her when the hand is open or fisted — and the 19:56 log
    // showed her trunk bent 10–19u with ZERO contacts because it was never a probe. Sanity cap is a
    // fixed 20u: the slab is ~6x2x6u and nothing else can come back from that slot.
    bool HandSlabBoxU(bool left, ObjBoxU& out)
    {
        auto* hig = Interop::GetHiggs();
        if (!hig) return false;
        static std::atomic<int> s_slabLogged{ 0 };
        return BodyBoxU(hig->GetHandRigidBody(left), out, 20.f, "hand slab", s_slabLogged);
    }

    bool ReadCapsuleWorldUSide(RE::Actor* actor, int slot, bool left, int child,
                               float aOut[3], float bOut[3], float* rOut)
    {
        auto* hkp = SlotHkBodySide(actor, slot, left);
        if (!hkp) return false;
        auto* col = hkp->GetCollidableRW();
        const RE::hkpShape* shape = col ? col->shape : nullptr;
        if (!shape) return false;
        const RE::hkpCapsuleShape* cap = nullptr;
        if (shape->type == RE::hkpShapeType::kCapsule) {
            if (child > 0) return false;
            cap = static_cast<const RE::hkpCapsuleShape*>(shape);
        } else if (shape->type == RE::hkpShapeType::kList) {
            auto* list = static_cast<const RE::hkpListShape*>(shape);
            if (child < 0 || child >= static_cast<int>(list->childInfo.size())) return false;
            const RE::hkpShape* ch = list->childInfo[child].shape;
            if (!ch || ch->type != RE::hkpShapeType::kCapsule) return false;
            cap = static_cast<const RE::hkpCapsuleShape*>(ch);
        } else return false;
        // world pose straight off THIS body (SlotBodyPoseU is right-side-bound)
        alignas(16) float t[4], c0[4], c1[4], c2[4];
        const auto& ms = hkp->motion.motionState.transform;
        _mm_store_ps(t,  ms.translation.quad);
        _mm_store_ps(c0, ms.rotation.col0.quad);
        _mm_store_ps(c1, ms.rotation.col1.quad);
        _mm_store_ps(c2, ms.rotation.col2.quad);
        float pos[3], R[9];
        for (int i = 0; i < 3; ++i) pos[i] = t[i] * kHavokToSkyrim;
        R[0]=c0[0]; R[1]=c1[0]; R[2]=c2[0];
        R[3]=c0[1]; R[4]=c1[1]; R[5]=c2[1];
        R[6]=c0[2]; R[7]=c1[2]; R[8]=c2[2];
        alignas(16) float va[4], vb[4];
        _mm_store_ps(va, cap->vertexA.quad);
        _mm_store_ps(vb, cap->vertexB.quad);
        if (slot == 11 && !left && HoodAwayAny()) HoodLift(actor, child, va, vb);
        for (int i = 0; i < 3; ++i) {
            aOut[i] = pos[i] + (R[i*3+0]*va[0] + R[i*3+1]*va[1] + R[i*3+2]*va[2]) * kHavokToSkyrim;
            bOut[i] = pos[i] + (R[i*3+0]*vb[0] + R[i*3+1]*vb[1] + R[i*3+2]*vb[2]) * kHavokToSkyrim;
        }
        if (rOut) *rOut = cap->radius * kHavokToSkyrim;
        return true;
    }

    static RE::hkpRigidBody* SlotHkBodyOnce(RE::Actor* actor, int slot)
    {
        if (!actor || slot < 0 || slot > 11) return nullptr;
        auto* root = actor->Get3D();
        auto* hn   = root ? NodeMemo::Find(root, kSlotNode[slot]) : nullptr;
        if (!hn) return nullptr;
        auto* colObj = hn->collisionObject.get();
        if (!colObj) return nullptr;
        auto* body = static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody();
        return body ? body->GetRigidBody() : nullptr;
    }
    static void HkPoseU(const RE::hkpRigidBody* hkp, float posOutU[3], float rotOut[9])
    {
        const auto& T = hkp->motion.motionState.transform;
        alignas(16) float t[4], c0[4], c1[4], c2[4];
        _mm_store_ps(t,  T.translation.quad);
        _mm_store_ps(c0, T.rotation.col0.quad);
        _mm_store_ps(c1, T.rotation.col1.quad);
        _mm_store_ps(c2, T.rotation.col2.quad);
        for (int i = 0; i < 3; ++i) posOutU[i] = t[i] * kHavokToSkyrim;
        for (int r = 0; r < 3; ++r) {
            rotOut[r * 3 + 0] = c0[r];
            rotOut[r * 3 + 1] = c1[r];
            rotOut[r * 3 + 2] = c2[r];
        }
    }
    bool ReadCapsuleWorldU(RE::Actor* actor, int slot, int child,
                           float aOut[3], float bOut[3], float* rOut)
    {

        const int  memo = PerfCut::Mode(ObjectHold::g_tune.nodeMemo);
        auto* const once = memo ? SlotHkBodyOnce(actor, slot) : nullptr;
        auto* hkp = memo == 1 ? once : SlotHkBody(actor, slot);
        if (memo == 2) PerfCut::Count(PerfCut::kNode, 1, once != hkp ? 1 : 0, 0, 0, 0, 2u);
        if (!hkp) return false;
        auto* col = hkp->GetCollidableRW();
        const RE::hkpShape* shape = col ? col->shape : nullptr;
        if (!shape) return false;
        const RE::hkpCapsuleShape* cap = nullptr;
        if (shape->type == RE::hkpShapeType::kCapsule) {
            if (child > 0) return false;
            cap = static_cast<const RE::hkpCapsuleShape*>(shape);
        } else if (shape->type == RE::hkpShapeType::kList) {
            auto* list = static_cast<const RE::hkpListShape*>(shape);
            if (child < 0 || child >= static_cast<int>(list->childInfo.size())) return false;
            const RE::hkpShape* ch = list->childInfo[child].shape;
            if (!ch || ch->type != RE::hkpShapeType::kCapsule) return false;
            cap = static_cast<const RE::hkpCapsuleShape*>(ch);
        } else return false;
        float pos[3], R[9];
        if (memo == 1) HkPoseU(hkp, pos, R);
        else if (!SlotBodyPoseU(actor, slot, pos, R)) return false;
        if (memo == 2) {
            float p2[3], R2[9];
            HkPoseU(hkp, p2, R2);
            PerfCut::Count(PerfCut::kNode, 1, std::memcmp(p2, pos, sizeof p2) != 0 || std::memcmp(R2, R, sizeof R2) != 0 ? 1 : 0, 0, 0, 0, 4u);
        }
        alignas(16) float va[4], vb[4];
        _mm_store_ps(va, cap->vertexA.quad);
        _mm_store_ps(vb, cap->vertexB.quad);
        if (slot == 11 && HoodAwayAny()) HoodLift(actor, child, va, vb);
        for (int i = 0; i < 3; ++i) {
            aOut[i] = pos[i] + (R[i*3+0]*va[0] + R[i*3+1]*va[1] + R[i*3+2]*va[2]) * kHavokToSkyrim;
            bOut[i] = pos[i] + (R[i*3+0]*vb[0] + R[i*3+1]*vb[1] + R[i*3+2]*vb[2]) * kHavokToSkyrim;
        }
        if (rOut) *rOut = cap->radius * kHavokToSkyrim;
        return true;
    }
    const char* SlotLabel(int slot) { return (slot >= 0 && slot < 12) ? kSlotName[slot] : "?"; }
    int SlotLiveChildren(RE::Actor* actor, int slot)
    {
        auto* hkp = SlotHkBody(actor, slot);
        auto* col = hkp ? hkp->GetCollidableRW() : nullptr;
        const RE::hkpShape* shape = col ? col->shape : nullptr;
        if (!shape) return 0;
        if (shape->type == RE::hkpShapeType::kList)
            return static_cast<int>(static_cast<const RE::hkpListShape*>(shape)->childInfo.size());
        return 0;
    }

    void CapFixConsole(RE::Actor* actor, bool apply,
                       float ax, float ay, float az, float bx, float by, float bz, float r,
                       char* out, std::size_t outSz)
    {
        if (!actor) {
            snprintf(out, outSz, "PPB CapFix: click an NPC in the console first, then: capfix [ax ay az bx by bz r]");
            return;
        }
        int shapeType = -1;
        auto* cap = GetNodeCapsule(actor, "NPC R Hand [RHnd]", &shapeType);
        if (!cap) {
            snprintf(out, outSz, "PPB CapFix: no R-hand capsule on this ref (shape type %d)", shapeType);
            return;
        }
        alignas(16) float va[4], vb[4];
        _mm_store_ps(va, cap->vertexA.quad);
        _mm_store_ps(vb, cap->vertexB.quad);
        if (!apply) {
            snprintf(out, outSz,
                     "R-hand capsule A=[%.1f %.1f %.1f] B=[%.1f %.1f %.1f] r=%.1f (body-local u). "
                     "Live loop: edit capHand*/capFore*/capUpper*/capHead* in the tuning file (1 Hz auto-apply).",
                     va[0] * kHavokToSkyrim, va[1] * kHavokToSkyrim, va[2] * kHavokToSkyrim,
                     vb[0] * kHavokToSkyrim, vb[1] * kHavokToSkyrim, vb[2] * kHavokToSkyrim,
                     cap->radius * kHavokToSkyrim);
            return;
        }
        constexpr float kS2H = 0.0142875f;
        StampBodyMaterial(cap);   // 2026-07-18: console path writes raw (bypasses WriteCapsule)
        cap->vertexA.quad = _mm_set_ps(0.f, az * kS2H, ay * kS2H, ax * kS2H);
        cap->vertexB.quad = _mm_set_ps(0.f, bz * kS2H, by * kS2H, bx * kS2H);
        cap->radius = r * kS2H;
        float a3[3] = { ax, ay, az }, b3[3] = { bx, by, bz };
        ObjectHold::CapFixSet(a3, b3, r);                    // store + arm: every other driven NPC follows
        logger::info("CapFix CONSOLE APPLIED {:08X} A=[{:.1f} {:.1f} {:.1f}] B=[{:.1f} {:.1f} {:.1f}] r={:.1f}",
                     actor->GetFormID(), ax, ay, az, bx, by, bz, r);
        snprintf(out, outSz,
                 "APPLIED: A=[%.1f %.1f %.1f] B=[%.1f %.1f %.1f] r=%.1f — was A=[%.1f %.1f %.1f] r=%.1f. "
                 "(All driven NPCs follow. Visualizer mods may NOT redraw live shape edits — verify by touch.)",
                 ax, ay, az, bx, by, bz, r,
                 va[0] * kHavokToSkyrim, va[1] * kHavokToSkyrim, va[2] * kHavokToSkyrim,
                 cap->radius * kHavokToSkyrim);
    }

    // ── CAP FIX: live capsule rewrite for the 4-slot sweep (hand/forearm/upper arm/head), once per
    // generation per actor. Slots dial the RIGHT side; capMirrorL replays every write on the LEFT. ──
    static const void* GetNodeBodyPtr(RE::Actor* actor, const char* nodeName)
    {
        auto* root = actor->Get3D();
        if (!root) return nullptr;
        auto* obj = FindBodyNodeImpl(actor, nodeName);
        auto* node = obj ? obj->AsNode() : nullptr;
        if (!node || !node->collisionObject) return nullptr;
        auto* body = static_cast<RE::bhkCollisionObject*>(node->collisionObject.get())->GetRigidBody();
        return body ? body->GetRigidBody() : nullptr;
    }

    // MEASURED-SCALE sampler support (2026-07-13, the Oakwood build-scale bug): world
    // position of a node's hkp body ORIGIN, game units. nullptr body -> false.
    static bool GetNodeBodyPos(RE::Actor* actor, const char* nodeName, float out[3])
    {
        auto* hk = const_cast<RE::hkpRigidBody*>(
            static_cast<const RE::hkpRigidBody*>(GetNodeBodyPtr(actor, nodeName)));
        if (!hk) return false;
        const RE::hkVector4& p = hk->motion.motionState.transform.translation;
        alignas(16) float v[4];
        _mm_store_ps(v, p.quad);
        out[0] = v[0] * kHavokToSkyrim; out[1] = v[1] * kHavokToSkyrim; out[2] = v[2] * kHavokToSkyrim;
        return true;
    }
    static bool GetNodePos(RE::Actor* actor, const char* nodeName, float out[3])
    {
        auto* root = actor->Get3D();
        auto* obj  = root ? root->GetObjectByName(nodeName) : nullptr;
        if (!obj) return false;
        out[0] = obj->world.translate.x; out[1] = obj->world.translate.y; out[2] = obj->world.translate.z;
        return true;
    }

    // CAPSULE AUTO-FIT (2026-07-05): arm capsules span their SEATED joint balls — forearm runs
    // elbow-ball -> wrist-ball, upper arm runs shoulder-ball -> elbow-ball, both endpoints read from
    // the live constraint data in this bone's own frame (bury-the-ball doctrine made literal).
    // Drift-checked writes at the caller's 1 Hz cadence; radius stays the slot knob (flesh = eye's job).
    static void CapAutoFitArms(RE::Actor* actor, std::uint32_t id)
    {
        // GRAB GATE (2026-07-07): a player-grabbed limb's joint balls are displaced — fitting
        // capsules to them would bake the displacement. Same gate as PivFixApply.
        if (ObjectHold::PivGrabGateEnabled() && Interop::IsActorGrabbedByPlayer(actor)) return;
        // slot -> { capsule node, A = (joint, childSide), B = (joint, childSide) }
        struct Fit { int slot; const char* node; const char* name; int jA; bool cA; int jB; bool cB; };
        static constexpr Fit kFits[8] = {
            { 1, "NPC R Forearm [RLar]",  "forearm",  1, true,  0, false },   // elbow child / wrist other
            { 2, "NPC R UpperArm [RUar]", "upperarm", 2, true,  1, false },   // shoulder child / elbow other
            { 4, "NPC Spine [Spn0]",      "spine0",   3, true,  4, false },   // spine0 ball -> spine1 ball
            { 5, "NPC Spine1 [Spn1]",     "spine1",   4, true,  5, false },
            { 6, "NPC Spine2 [Spn2]",     "spine2",   5, true,  6, false },   // the chest span
            { 7, "NPC Neck [Neck]",       "neck",     6, true,  7, false },
            { 8, "NPC R Thigh [RThg]",    "thighR",   8, true,  9, false },   // hip -> knee
            { 9, "NPC R Calf [RClf]",     "calfR",    9, true, 10, false },   // knee -> ankle
        };
        for (const auto& f : kFits) {
            float dummyA[3], dummyB[3], r;
            if (!ObjectHold::CapFixSlot(f.slot, dummyA, dummyB, r)) continue;   // slot disabled
            float a[3], b[3];
            if (!ObjectHold::PivReadJointLocal(actor, f.jA, f.cA, a)) continue;
            if (!ObjectHold::PivReadJointLocal(actor, f.jB, f.cB, b)) continue;
            int shapeType = -1;
            auto* cap = GetNodeCapsule(actor, f.node, &shapeType);
            if (!cap) {
                // A BAKED body is a bhkListShape, not a capsule — the ball-to-ball fitter cannot reach
                // it (child 0 takes the static slot knobs instead). Already true for fore/upper/thigh/calf
                // since wave-1; wave-2 adds spine0/1/2. Harmless, but it must never surprise anyone.
                static bool s_loggedAutoFitList[12] = {};
                if (shapeType == static_cast<int>(RE::hkpShapeType::kList) && !s_loggedAutoFitList[f.slot]) {
                    s_loggedAutoFitList[f.slot] = true;
                    logger::info("CapFix auto-fit skipped for {}: shape is a list (child 0 takes the static slot knobs)",
                                 f.name);
                }
                continue;
            }
            r *= CapRegionScaleOf(actor, f.slot, 0);   // 2026-07-12 review fix x 2026-07-14 body-scale:
                                       // knob radius is scale-1 authored -> uniform re-scale x this limb/
                                       // torso region's body-shape ratio (RADIUS ONLY on the auto-fit main;
                                       // its endpoints a/b are joint-ball-derived live space — NOT scaled)
            alignas(16) float va[4], vb[4];
            _mm_store_ps(va, cap->vertexA.quad);
            _mm_store_ps(vb, cap->vertexB.quad);
            const float drift =
                std::fabs(va[0]*kHavokToSkyrim - a[0]) + std::fabs(va[1]*kHavokToSkyrim - a[1]) +
                std::fabs(va[2]*kHavokToSkyrim - a[2]) + std::fabs(vb[0]*kHavokToSkyrim - b[0]) +
                std::fabs(vb[1]*kHavokToSkyrim - b[1]) + std::fabs(vb[2]*kHavokToSkyrim - b[2]);
            if (drift < 0.10f) continue;                                        // already fitted
            if (std::fabs(a[0]-b[0]) < 0.01f && std::fabs(a[1]-b[1]) < 0.01f && std::fabs(a[2]-b[2]) < 0.01f)
                b[2] += 0.15f;                                                  // degenerate guard
            WriteCapsule(cap, a, b, r);
            logger::debug("CapFix {:08X} AUTOFIT {} A=[{:.1f} {:.1f} {:.1f}](joint {}) B=[{:.1f} {:.1f} {:.1f}](joint {}) r={:.1f}",
                         id, f.name, a[0], a[1], a[2], f.jA, b[0], b[1], b[2], f.jB, r);

            MirrorSlotToLeft(actor, id, f.slot, a, b, r, false);
        }
    }

    // Resolve whether the actor carries our female bake (COM = bhkListShape). Distinguishes "3D not up
    // yet" (return false, DON'T cache -> retry next tick) from "single-capsule COM = stock skeleton"
    // (cache NO) and "list COM = our bake" (cache YES). Non-static: PivScaleCorrect (PivFix.cpp) forward-
    // declares + calls it as the SAME gate, so the re-scale and the capsule fitter agree on who to touch.
    bool ActorCarriesBake(RE::Actor* actor) {
        if (!actor) return false;
        const std::uint32_t id = actor->GetFormID();
        bool isBake;
        auto it = s_carriesBake.find(id);
        if (it != s_carriesBake.end() && it->second != 0) {
            isBake = (it->second == 1);                  // shape verdict is stable per 3D build
        } else {
            auto* hn = FindNode(actor, "NPC COM [COM ]");
            if (!hn) return false;
            auto* colObj = hn->collisionObject.get();
            if (!colObj) return false;
            auto* body = static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody();
            auto* hkp  = body ? body->GetRigidBody() : nullptr;
            auto* col  = hkp ? hkp->GetCollidableRW() : nullptr;
            const RE::hkpShape* shape = col ? col->shape : nullptr;
            if (!shape) return false;                    // 3D mid-load — retry next tick, don't cache
            isBake = (shape->type == RE::hkpShapeType::kList);
            s_carriesBake[id] = isBake ? 1 : 2;
        }
        if (!isBake) return false;

        // ── MALE GATE (2026-08-13) — deliberately NOT cached, the knob is live ────────────────
        // The shape test above proves "someone baked a list COM onto this actor", NOT "PPB owns
        // this actor's geometry". Those were the same statement only while PPB shipped FEMALE
        // skeletons exclusively (every stock skeleton — male, draugr, creature — keeps a single
        // bhkCapsuleShape COM). A male PPB skeleton breaks the inference, and both writers that
        // share this gate would then deform him: CapFixApply writes the globally FEMALE-dialled
        // cap* knobs into his capsules, PivScaleCorrect rewrites his 17 pivots off the female
        // kBaseArc 48.045, and ReShape feeds both from kUvLandmarks — CBBE/3BA FEMALE atlas UVs.
        // That is the 2026-07-15 "males re-scaled + capsules shrunk" regression, re-armed.
        // ★ 2026-08-18: `MaleGeometryOn()` is true for mode 1 (FULL) AND mode 2 (SCULPT), so a
        // baked male is ADMITTED in both — the capsule knobs and ReScale run on him (correct:
        // ReScale + the pivot bake seat his joints on the universal XP32 nodes, and dialling the
        // capsules at scale 1 is the whole point of sculpt mode). The one female-specific piece,
        // ReShape's UV landmarks, is handled at BodyScaleLatch (2026-08-21): modes 0/2 latch an
        // EMPTY record (ReShape inert, no scan), mode 1 measures with the MALE landmark table.
        // maleGeometry 0 still refuses everything (the pre-sculpt safe default).
        if (!ObjectHold::MaleGeometryOn()) {
            auto* base = actor->GetActorBase();
            if (base && !base->IsFemale()) {
                // A silent refusal is indistinguishable from a bug (ledger: every quiet exit gets
                // a receipt). One line per actor, not per drive.
                static std::unordered_set<std::uint32_t> s_maleRefused;
                if (s_maleRefused.insert(id).second) {
                    const char* nm = base->GetFullName();
                    logger::info("CapFix {:08X} '{}' carries a PPB bake but is MALE — geometry "
                                 "writers REFUSED (maleGeometry 0). The capsule fitter and the arc "
                                 "re-scale would measure him against the female UV atlas. Set "
                                 "maleGeometry 1 once a male neutral + male landmarks exist.",
                                 id, (nm && *nm) ? nm : "<unnamed>");
                }
                return false;
            }
        }
        return true;
    }

    RE::NiAVObject* FindBodyNode(RE::Actor* actor, const char* nodeName)
    {
        return FindBodyNodeImpl(actor, nodeName);
    }

    void ForceReDress(std::uint32_t id)
    {
        auto it = s_applied.find(id);
        if (it != s_applied.end()) it->second.forceReDress = true;
    }

    void InvalidateBodyScale(std::uint32_t id)   // any thread (the OBody VM event sink)
    {
        std::lock_guard<std::mutex> g(g_bsInvalMx);
        for (std::uint32_t q : g_bsInval) if (q == id) return;      // dedupe (audit, 2026-09-04)
        if (g_bsInval.size() < 256) g_bsInval.push_back(id);
    }
    // Deferred variant (AUDIT FIX 2026-09-04): the equip sink rate-limits to one event per actor
    // per 3 s, but a leading-edge limiter measures the HALF-changed body and never the final one.
    // A suppressed event books a trailing re-measure here; the 1 Hz sweep promotes it when due.
    static std::unordered_map<std::uint32_t, std::chrono::steady_clock::time_point> g_bsInvalAt;   // under g_bsInvalMx
    void InvalidateBodyScaleAt(std::uint32_t id, float delayS)
    {
        std::lock_guard<std::mutex> g(g_bsInvalMx);
        if (g_bsInvalAt.size() > 128) g_bsInvalAt.clear();
        g_bsInvalAt[id] = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(static_cast<int>(delayS * 1000.f));
    }

    // ══ PATH-B FOUNDATION TEST (2026-07-20): skin-weight bone anchoring + 12-angle girth ═══════
    // Proves the base-mesh-INDEPENDENT measurement for direct capsule placement. Every body vertex
    // is assigned to its DOMINANT skeleton bone via SKIN WEIGHTS (the anatomical anchor identical
    // across CBBE / 3BA / custom / high-poly — the game's own mesh->skeleton binding), then each
    // bone's flesh is measured as 12 evenly-spaced angular max-radii around its centroid. Pure
    // DIAGNOSTIC: logs decode-validation + a per-bone z-ladder + per-target sectors, MOVES NOTHING.
    // Gated by meshBoneTest; fires once per fresh latch, same pulse as MESHGIRTH.
    //
    // Vertex skin layout (VertexDesc.h::GetSize): VF_SKINNED = 4x half WEIGHTS then 4x u8 INDICES
    // (12 bytes) at GetAttributeOffset(VA_SKINNING). The u8 index is LOCAL to the partition palette:
    // part.bones[local] = global index into skinInstance->bones[] (the bone NiAVObject). We
    // SELF-CALIBRATE the skinning byte offset (find the offset whose 4 half-weights sum ~1.0 with
    // in-range indices) — descriptors have burned us before (PlausibleDecode, positions).
    static bool SampleBoneBands(RE::Actor* actor, std::uint32_t id, BoneBands& out, bool verbose,
                                const RE::BSGeometry* const* exclude, int nExclude)
    {
        const auto t0 = std::chrono::steady_clock::now();   // cost is logged per call (perf question)
        BodyMesh bm;
        if (!FindBodyMesh(actor, bm, false, exclude, nExclude)) { if (verbose) logger::info("BONETEST {:08X} no body mesh", id); return false; }
        RE::NiSkinPartition* sp = bm.skinPart;
        RE::NiSkinInstance*  si = bm.skinInst;
        const char* mname = bm.geo ? bm.geo->name.c_str() : "?";
        out.geo = bm.geo;
        out.meshSrc = bm.src;
        if (!sp || !si || sp->numPartitions == 0) {
            logger::info("BONEREAD {:08X} '{}' FAILED: no skin data (partition={} instance={}) - no landmarks read",
                         id, mname, (void*)sp, (void*)si);
            return false;
        }

        int numBones = 0, withPalette = 0;
        for (std::uint32_t pi = 0; pi < sp->numPartitions; ++pi) {
            const auto& pp = sp->partitions[pi];
            if (pp.bones && pp.numBones > 0) { numBones += pp.numBones; ++withPalette; }
        }
        if (numBones <= 0) {
            logger::info("BONEREAD {:08X} '{}' FAILED: none of its {} skin partitions carries a bone palette - no landmarks read",
                         id, mname, sp->numPartitions);
            return false;
        }

        auto boneName = [&](int g) -> const char* {
            if (g < 0 || g > 511) return "?";
            RE::NiAVObject* nd = si->bones ? si->bones[g] : nullptr;
            const char* nm = nd ? PpbDecal::SafeNodeName(nd) : nullptr;
            if (nd && !nm) PpbDecal::NoteBadBoneName(id, bm.geo, g, "BONEREAD bone names");
            return (nm && *nm) ? nm : "?";
        };

        const int stride = bm.stride;
        // ── STRUCTURAL FACTS FIRST (these alone diagnose a failed decode)
        if (verbose) {
        logger::info("BONETEST {:08X} '{}' n={} stride={} half={} numParts={} spVerts={}",
                     id, mname, bm.n, stride, bm.half, sp->numPartitions, sp->vertexCount);
        for (std::uint32_t pi = 0; pi < sp->numPartitions && pi < 8; ++pi) {
            auto& pp = sp->partitions[pi];
            logger::info("BONETEST   part[{}] verts={} numBones={} bonesPerVert={} vmap={} bones={}",
                         pi, pp.vertices, pp.numBones, pp.bonesPerVertex,
                         pp.vertexMap ? "yes" : "NULL", pp.bones ? "yes" : "NULL");
        }
        // ── RAW HEX of 4 spread verts: if every interpretation fails, this is the ground truth we
        // read the real format off of by eye — never guess a binary layout twice.
        for (int s = 0; s < 4; ++s) {
            const int i = static_cast<int>(static_cast<std::int64_t>(s) * (bm.n - 1) / 3);
            const std::uint8_t* p = bm.data + static_cast<std::size_t>(i) * stride;
            std::string hex;
            for (int b = 0; b < stride && b < 64; ++b) {
                static const char* D = "0123456789ABCDEF";
                hex += D[(p[b] >> 4) & 0xF]; hex += D[p[b] & 0xF]; hex += ' ';
            }
            logger::info("BONETEST   raw vert{}: {}", i, hex);
        }
        }   // end if(verbose)

        // ── vertex -> partition map FIRST (the self-cal needs it): bone palettes are PER-PARTITION
        // (Lydia's Softbody = 17 partitions x 18 bones), so a vertex's local bone index must resolve
        // through ITS OWN partition's palette. v1 gated on partition[0] and failed everywhere.
        std::vector<std::uint8_t> vpart(bm.n, 0);
        if (sp->numPartitions > 1) {
            for (std::uint32_t pi = 0; pi < sp->numPartitions && pi < 255; ++pi) {
                auto& pp = sp->partitions[pi];
                if (!pp.vertexMap) continue;
                for (int j = 0; j < pp.vertices; ++j) {
                    const int gv = pp.vertexMap[j];
                    if (gv >= 0 && gv < bm.n) vpart[gv] = static_cast<std::uint8_t>(pi);
                }
            }
        }

        // ── SELF-CAL v3. v2 resolved the WEIGHTS perfectly (32/32) but read the INDICES from the
        // wrong 4 bytes: scoring on weight-sum ALONE cannot tell (off=X, wFirst=0) from
        // (off=X+4, wFirst=1) — both read weights at X+4 — and the earlier offset won the tie, so
        // the "indices" were really the UV block (g=[-1 -1 -1 -1] everywhere, bones owning ~30 verts,
        // scrambled z-ladder). IN-GAME HEX GROUND TRUTH (Lydia, stride 32, FULLPREC):
        //   pos 0-15 (float3+pad) | uv 16-19 (half2) | WEIGHTS 20-27 (4x half) | INDICES 28-31 (4x u8)
        // Fix: score the INDICES too, against each vertex's OWN partition numBones — at a wrong
        // offset those bytes are UV/normal data and blow the bound, so the tie cannot happen.
        // global bone bound (max palette value across ALL partitions) — the self-cal needs it
        int maxG = 0;
        for (std::uint32_t pi = 0; pi < sp->numPartitions; ++pi) {
            auto& pp = sp->partitions[pi];
            if (!pp.bones) continue;
            for (int k = 0; k < pp.numBones; ++k) if (pp.bones[k] > maxG) maxG = pp.bones[k];
        }
        if (maxG > 511) maxG = 511;

        // ── v4: the INDEX MODE is also self-calibrated. v3 fixed the block order (wFirst=1 confirmed
        // on every mesh) but still assumed PARTITION-LOCAL indices: single-partition meshes scored
        // 32/32 while the 17-partition Softbody scored 14/32. HAND-DECODED HEX SETTLED IT (Lydia,
        // indices @28-31): vert0 = 02 01 00 00, but vert10306 = 29 02 24 00 (41, 36) and
        // vert15459 = 42 25 00 00 (66, 37). Indices reach 66 — beyond ANY partition's 17-23 palette —
        // so here the per-vertex index is a GLOBAL index into skinInstance->bones[], not a palette
        // slot. Single-partition meshes cannot distinguish the two, which is why they "passed".
        int skinOff = -1, wFmt = 0, wFirst = 1, idxMode = 0, bestOk = 0;
        auto readW = [&](const std::uint8_t* q, int k, int fmt) -> float {
            std::uint16_t raw; std::memcpy(&raw, q + 2 * k, 2);
            return fmt == 0 ? HalfToFloat(raw) : (static_cast<float>(raw) / 65535.f);
        };
        auto idxValid = [&](int i, const std::uint8_t* ip, int mode) -> bool {
            for (int c = 0; c < 4; ++c) {
                const int v = ip[c];
                if (mode == 0) {                        // GLOBAL: in range AND resolvable to a node
                    if (v > maxG || !si->bones || !si->bones[v]) return false;
                } else {                                // partition-local via that vert's palette
                    const auto& pp = sp->partitions[vpart[i]];
                    if (!pp.bones || v >= pp.numBones) return false;
                }
            }
            return true;
        };
        int scoreOf[2] = { 0, 0 };                      // best score per index-mode, for the log
        for (int off = 0; off + 12 <= stride; off += 4)
            for (int fmt = 0; fmt < 2; ++fmt)
                for (int wf = 0; wf < 2; ++wf)
                    for (int im = 0; im < 2; ++im) {
                        int ok = 0;
                        for (int k = 0; k < 32; ++k) {
                            const int i = static_cast<int>(static_cast<std::int64_t>(k) * (bm.n - 1) / 31);
                            const std::uint8_t* p  = bm.data + static_cast<std::size_t>(i) * stride + off;
                            const std::uint8_t* wp = wf ? p : p + 4;      // weights block
                            const std::uint8_t* ip = wf ? p + 8 : p;      // indices block
                            float sum = 0.f; bool fin = true;
                            for (int c = 0; c < 4; ++c) {
                                const float v = readW(wp, c, fmt);
                                if (!std::isfinite(v) || v < -0.01f || v > 1.01f) fin = false;
                                sum += v;
                            }
                            if (fin && sum > 0.95f && sum < 1.05f && idxValid(i, ip, im)) ++ok;
                        }
                        if (ok > scoreOf[im]) scoreOf[im] = ok;
                        if (ok > bestOk) { bestOk = ok; skinOff = off; wFmt = fmt; wFirst = wf; idxMode = im; }
                    }
        if (verbose)
            logger::info("BONETEST   skin-cal: off={} wFmt={} wFirst={} idxMode={} score={}/32 (global={} local={}) maxG={}",
                         skinOff, wFmt == 0 ? "half" : "unorm16", wFirst,
                         idxMode == 0 ? "GLOBAL" : "part-local", bestOk, scoreOf[0], scoreOf[1], maxG);
        if (skinOff < 0 || bestOk < 20) {
            logger::info("BONEREAD {:08X} '{}' FAILED: skin weights not decoded (best {}/32 of spread vertices; global {} local {}; "
                         "maxG {}; {} partitions, {} with a palette; n={} stride={}) - no landmarks read{}",
                         id, mname, bestOk, scoreOf[0], scoreOf[1], maxG, sp->numPartitions, withPalette, bm.n, stride,
                         verbose ? " - read the raw hex above" : " (meshBoneTest 1 dumps the raw hex)");
            return false;
        }

        // decode -> gid[] are GLOBAL bone ids, resolved through the vertex's OWN partition palette
        auto decode = [&](int i, float pos[3], float wt[4], int gid[4], int& dom) {
            MeshPos(bm, i, pos);
            const std::uint8_t* p  = bm.data + static_cast<std::size_t>(i) * stride + skinOff;
            const std::uint8_t* wp = wFirst ? p : p + 4;
            const std::uint8_t* ip = wFirst ? p + 8 : p;
            const auto& pp = sp->partitions[vpart[i]];
            dom = 0; float best = -1.f;
            for (int k = 0; k < 4; ++k) {
                wt[k] = readW(wp, k, wFmt);
                const int loc = ip[k];
                if (idxMode == 0) gid[k] = (loc <= maxG) ? loc : -1;                          // GLOBAL
                else              gid[k] = (pp.bones && loc < pp.numBones) ? pp.bones[loc] : -1;
                if (wt[k] > best) { best = wt[k]; dom = k; }
            }
        };

        // decode validation — 6 spread verts (weights should sum ~1.0; dom bone name should be sane)
        if (verbose)
        for (int s = 0; s < 6; ++s) {
            const int i = static_cast<int>(static_cast<std::int64_t>(s) * (bm.n - 1) / 5);
            float pos[3], wt[4]; int gid[4], dom;
            decode(i, pos, wt, gid, dom);
            logger::info("BONETEST   vert{} z={:.1f} w=[{:.2f} {:.2f} {:.2f} {:.2f}] sum={:.2f} g=[{} {} {} {}] dom='{}'",
                         i, pos[2], wt[0], wt[1], wt[2], wt[3], wt[0] + wt[1] + wt[2] + wt[3],
                         gid[0], gid[1], gid[2], gid[3], boneName(gid[dom]));
        }

        // one decode pass: store {x,y,z,domGlobal}; census per global bone
        // ── MEMBERSHIP = WEIGHT THRESHOLD, not winner-takes-all. Dominant-only STARVED the waist
        // (Spn0 got 129 verts and 4 empty sectors on all three bodies, because Pelvis (3278) and
        // Spine1 (1165) out-voted it for the same flesh). Real flesh is SHARED between bones, so a
        // vertex counts toward EVERY bone it is >= kW weighted to. Fills every ring properly.
        constexpr float kW = 0.25f;
        struct Acc { int n = 0; double sx = 0, sy = 0, sz = 0; float zmin = 1e9f, zmax = -1e9f; };
        std::vector<Acc> acc(maxG + 1);
        using Vtx = BodyDiskCore::Vtx;
        std::vector<Vtx> vtx(bm.n);
        for (int i = 0; i < bm.n; ++i) {
            float pos[3], wt[4]; int gid[4], dom;
            decode(i, pos, wt, gid, dom);
            Vtx v; v.x = pos[0]; v.y = pos[1]; v.z = pos[2];
            for (int k = 0; k < 4; ++k) { v.g[k] = gid[k]; v.w[k] = wt[k]; }
            vtx[i] = v;
            for (int k = 0; k < 4; ++k) {
                const int g = gid[k];
                if (g < 0 || g > maxG || wt[k] < kW) continue;
                Acc& a = acc[g];
                a.n++; a.sx += pos[0]; a.sy += pos[1]; a.sz += pos[2];
                if (pos[2] < a.zmin) a.zmin = pos[2];
                if (pos[2] > a.zmax) a.zmax = pos[2];
            }
        }

        // per-bone z-ladder (bones with real vert mass, sorted by zmean — the anatomical partition)
        if (verbose) {
        std::vector<int> order;
        for (int g = 0; g <= maxG; ++g) if (acc[g].n > 20) order.push_back(g);
        std::sort(order.begin(), order.end(), [&](int a, int b) { return (acc[a].sz / acc[a].n) < (acc[b].sz / acc[b].n); });
        for (int g : order)
            logger::info("BONETEST   bone[{}] '{}' n={} zmean={:.1f} z=[{:.1f}..{:.1f}]",
                         g, boneName(g), acc[g].n, acc[g].sz / acc[g].n, acc[g].zmin, acc[g].zmax);

        // 12-angle girth for the spine + breast targets (waist=Spn0, belly=Spn1, chest=Spn2)
        // ── BAND PROFILES. Soft/breast/butt bones are BODY-TYPE SPECIFIC and cannot be relied on
        // (3BA: 'L Breast02/03' · Softbody: 'Soft_L101..R803' · plain CBBE (Yvanni): NONE — that
        // flesh binds straight to Spine2/Pelvis). Only the CORE skeleton bones are universal, so we
        // profile every band-relevant bone by SUBSTRING and derive the soft bands from sector
        // direction: sectors 0-2/9-11 ~ +X side, 3-5 ~ +Y (front = breast/belly), 6-8 ~ -Y (rear =
        // butt). Front-vs-rear max on the chest/pelvis ring IS the breast/butt protrusion.
        static const char* kWant[] = { "Spine", "Pelvis", "Thigh", "Calf",
                                       "UpperArm", "Upperarm", "Breast", "Butt", "Soft_" };
        for (int g = 0; g <= maxG; ++g) {
            if (acc[g].n < 60) continue;
            const char* bn = boneName(g);
            bool want = false;
            for (const char* kk : kWant) if (std::strstr(bn, kk)) { want = true; break; }
            if (!want) continue;
            const float cx = static_cast<float>(acc[g].sx / acc[g].n);
            const float cy = static_cast<float>(acc[g].sy / acc[g].n);
            float sect[12] = {};
            int filled = 0;
            for (int i = 0; i < bm.n; ++i) {
                bool in = false;
                for (int k = 0; k < 4; ++k) if (vtx[i].g[k] == g && vtx[i].w[k] >= kW) { in = true; break; }
                if (!in) continue;
                const float dx = vtx[i].x - cx, dy = vtx[i].y - cy;
                const float rad = std::sqrt(dx * dx + dy * dy);
                int bin = static_cast<int>((std::atan2(dy, dx) + 3.14159265f) / (2.f * 3.14159265f) * 12.f);
                if (bin < 0) bin = 0; if (bin > 11) bin = 11;
                if (rad > sect[bin]) sect[bin] = rad;
            }
            float mean = 0.f, mx = 0.f, mn = 1e9f;
            for (float s : sect) { mean += s; if (s > mx) mx = s; if (s < mn) mn = s; if (s > 0.01f) ++filled; }
            mean /= 12.f;
            logger::info("BONETEST   BAND '{}' n={} zmean={:.1f} z=[{:.1f}..{:.1f}] c=({:.1f},{:.1f}) fill={}/12 "
                         "sect=[{:.1f} {:.1f} {:.1f} {:.1f} {:.1f} {:.1f} {:.1f} {:.1f} {:.1f} {:.1f} {:.1f} {:.1f}] "
                         "mean={:.2f} min={:.2f} max={:.2f}",
                         bn, acc[g].n, acc[g].sz / acc[g].n, acc[g].zmin, acc[g].zmax, cx, cy, filled,
                         sect[0], sect[1], sect[2], sect[3], sect[4], sect[5], sect[6], sect[7],
                         sect[8], sect[9], sect[10], sect[11], mean, mn, mx);
        }
        }   // end if(verbose) diagnostics

        BodyDiskCore::VertexSet vs;
        vs.n      = bm.n;
        vs.v      = std::move(vtx);
        vs.maxG   = maxG;
        vs.stride = stride;
        vs.src    = bm.src;
        vs.mesh   = mname;
        vs.accN.resize(static_cast<std::size_t>(maxG) + 1);
        vs.boneName.resize(static_cast<std::size_t>(maxG) + 1);
        for (int g = 0; g <= maxG; ++g) {
            vs.accN[static_cast<std::size_t>(g)]     = acc[static_cast<std::size_t>(g)].n;
            vs.boneName[static_cast<std::size_t>(g)] = boneName(g);
        }
        {
            int uvOff2 = -1;
            for (int off = 4; off + 4 <= stride && uvOff2 < 0; off += 2) {
                int ok = 0; float umin = 9.f, umax = -9.f, vmin = 9.f, vmax = -9.f;
                for (int k = 0; k < 24; ++k) {
                    const int i = static_cast<int>(static_cast<std::int64_t>(k) * (bm.n - 1) / 23);
                    const std::uint8_t* q = bm.data + static_cast<std::size_t>(i) * stride + off;
                    std::uint16_t a, b2; std::memcpy(&a, q, 2); std::memcpy(&b2, q + 2, 2);
                    const float u = HalfToFloat(a), v = HalfToFloat(b2);
                    if (!std::isfinite(u) || !std::isfinite(v)) { umax = -9.f; break; }
                    if (u > -0.1f && u < 1.1f && v > -0.1f && v < 1.1f) ++ok;
                    if (u < umin) umin = u; if (u > umax) umax = u;
                    if (v < vmin) vmin = v; if (v > vmax) vmax = v;
                }
                if (ok >= 22 && (umax - umin) > 0.05f && (vmax - vmin) > 0.05f) uvOff2 = off;
            }
            if (uvOff2 >= 0) {
                vs.uv.resize(2ull * static_cast<std::size_t>(bm.n));
                for (int i = 0; i < bm.n; ++i) {
                    const std::uint8_t* q = bm.data + static_cast<std::size_t>(i) * stride + uvOff2;
                    std::uint16_t a, b2; std::memcpy(&a, q, 2); std::memcpy(&b2, q + 2, 2);
                    vs.uv[2 * static_cast<std::size_t>(i)]     = HalfToFloat(a);
                    vs.uv[2 * static_cast<std::size_t>(i) + 1] = HalfToFloat(b2);
                }
                vs.uvOk  = true;
                vs.uvOff = uvOff2;
            }
        }
        return MeasureVertexSet(actor, id, vs, out, t0);
    }

    static bool MeasureVertexSet(RE::Actor* actor, std::uint32_t id, const BodyDiskCore::VertexSet& vs, BoneBands& out,
                                 std::chrono::steady_clock::time_point t0)
    {
        DiskIo io;
        return MeasureVertexSet(MeasureInNow(actor), id, vs, out, t0, io);
    }

    static bool MeasureVertexSet(const MeasureIn& in, std::uint32_t id, const BodyDiskCore::VertexSet& vs, BoneBands& out, std::chrono::steady_clock::time_point t0, DiskIo& io)
    {
        using Vtx = BodyDiskCore::Vtx;
        const char* mname = vs.mesh.c_str();
        constexpr float kW = 0.25f;

        const bool male = in.male;
        {
            if (vs.uvOk) {
                for (int m = 0; m < kNumUvLandmarks; ++m) {

                    const auto& Ldef = male ? kUvLandmarksMale[m] : kUvLandmarks[m];
                    struct { const char* name; float u, v; int bone; } L{
                        Ldef.name,
                        male ? Ldef.u : in.uv[m][0],
                        male ? Ldef.v : in.uv[m][1],
                        Ldef.bone };
                    // u < 0 = STRUCTURALLY ABSENT on this sex's table (male breasts): no
                    // lookup, no lmOk, no log — the channel simply does not exist for him.
                    if (L.u < 0.f) continue;
                    int bi = -1; float bd = 1e9f;
                    for (int i = 0; i < vs.n; ++i) {
                        const float u = vs.uv[2 * static_cast<std::size_t>(i)], v = vs.uv[2 * static_cast<std::size_t>(i) + 1];
                        if (!std::isfinite(u) || !std::isfinite(v)) continue;
                        const float d = (u - L.u) * (u - L.u) + (v - L.v) * (v - L.v);
                        if (d < bd) { bd = d; bi = i; }
                    }
                    if (bi < 0) continue;
                    const float err = std::sqrt(bd);
                    // a body that does NOT share the CBBE UV layout fails LOUDLY here instead of
                    // silently measuring the wrong anatomy
                    if (err > 0.02f) {
                        io.Say(fmt::format("UVLM {:08X} '{}' {} REJECTED uvErr={:.4f} — body may not share the CBBE UV layout",
                                     id, mname, L.name, err));
                        continue;
                    }
                    // Bind frames route by sex where the skeletons DIFFER (spine2/spine1);
                    // COM + limb frames were derivation-verified identical between the male
                    // and female PPB skeletons, so those constants are genuinely shared.
                    float fz = male ? kSpine2FrameZM : kSpine2FrameZ;
                    float fy = male ? kSpine2BindYM  : kSpine2BindY;
                    float fx = 0.f;
                    if      (L.bone == 1) { fz = kComFrameZ;    fy = kComBindY; }
                    else if (L.bone == 2) { fz = male ? kSpine1FrameZM : kSpine1FrameZ;
                                            fy = male ? kSpine1BindYM  : kSpine1BindY; }
                    else if (L.bone == 3) { fz = male ? kSpine0FrameZM : kSpine0FrameZ;
                                            fy = male ? kSpine0BindYM  : kSpine0BindY; }
                    // LIMBS are the first OFF-CENTRE frames: unlike every spine bone, their bind
                    // X is non-zero, so the landmark must be de-biased on all THREE axes.
                    else if (L.bone == 4) { fz = kRThighFrameZ; fy = kRThighBindY; fx = kRThighBindX; }
                    else if (L.bone == 5) { fz = kRUArmFrameZ;  fy = kRUArmBindY;  fx = kRUArmBindX;  }
                    out.lmMesh[m][0] = vs.v[bi].x; out.lmMesh[m][1] = vs.v[bi].y; out.lmMesh[m][2] = vs.v[bi].z;
                    float d3[3] = { vs.v[bi].x - fx, vs.v[bi].y - fy, vs.v[bi].z - fz };
                    if (L.bone == 4 || L.bone == 5) {
                        // rotated bone -> turn the offset into the bone's OWN frame (R^T * d)
                        const auto& M = (L.bone == 4) ? kRThighRot : kRUArmRot;
                        float r3[3];
                        for (int c = 0; c < 3; ++c)
                            r3[c] = M[0][c]*d3[0] + M[1][c]*d3[1] + M[2][c]*d3[2];
                        d3[0] = r3[0]; d3[1] = r3[1]; d3[2] = r3[2];
                    }
                    out.lmPos[m][0]  = d3[0];
                    out.lmPos[m][1]  = d3[1];
                    out.lmPos[m][2]  = d3[2];
                    out.lmErr[m] = err; out.lmOk[m] = true; out.lmVert[m] = bi;
                    io.Say(fmt::format("UVLM {:08X} '{}' {:<13} uvErr={:.4f} vert{} local=({:6.2f},{:6.2f},{:6.2f}) [{}] uv=({:.4f},{:.4f})",
                                 id, mname, L.name, err, bi,
                                 out.lmPos[m][0], out.lmPos[m][1], out.lmPos[m][2],
                                 kLmBoneName[L.bone], L.u, L.v));
                }

                if (!male && in.sheath > 0) {
                    int hipB[kNumHipLm]; float hipD[kNumHipLm];
                    for (int hh = 0; hh < kNumHipLm; ++hh) { hipB[hh] = -1; hipD[hh] = 1e9f; }
                    for (int hv = 0; hv < vs.n; ++hv) {
                        const float hu = vs.uv[2 * static_cast<std::size_t>(hv)], hw = vs.uv[2 * static_cast<std::size_t>(hv) + 1];
                        if (!std::isfinite(hu) || !std::isfinite(hw)) continue;
                        for (int hh = 0; hh < kNumHipLm; ++hh) {
                            const float hdd = (hu - kHipLm[hh].u) * (hu - kHipLm[hh].u) + (hw - kHipLm[hh].v) * (hw - kHipLm[hh].v);
                            if (hdd < hipD[hh]) { hipD[hh] = hdd; hipB[hh] = hv; }
                        }
                    }
                    out.hipRead = true;
                    for (int hh = 0; hh < kNumHipLm; ++hh) {
                        if (hipB[hh] < 0) continue;
                        out.hipErr[hh] = std::sqrt(hipD[hh]);
                        if (out.hipErr[hh] > 0.02f) continue;
                        out.hipX[hh]  = vs.v[hipB[hh]].x;
                        out.hipOk[hh] = (kHipLm[hh].side < 0) ? (out.hipX[hh] < 0.f) : (out.hipX[hh] > 0.f);
                    }
                }
            } else {
                io.Say(fmt::format("UVLM {:08X} '{}' no UV channel found — landmarks unavailable", id, mname));
            }
        }

        if (!male && in.sheath >= 3) {
            auto prof = std::make_shared<SheathProfile>();
            std::vector<std::uint8_t> armBone(static_cast<std::size_t>(vs.maxG) + 1, 0);
            for (int g = 0; g <= vs.maxG; ++g) armBone[static_cast<std::size_t>(g)] = SheathArmBone(vs.boneName[static_cast<std::size_t>(g)].c_str()) ? 1 : 0;
            int nIn = 0;
            for (int i = 0; i < vs.n; ++i) {
                const Vtx& v = vs.v[static_cast<std::size_t>(i)];
                int dom = 0;
                for (int k = 1; k < 4; ++k) if (v.w[k] > v.w[dom]) dom = k;
                const int g = v.g[dom];
                if (g >= 0 && g <= vs.maxG && armBone[static_cast<std::size_t>(g)]) continue;
                if (SheathProfileAdd(*prof, v.x, v.y, v.z)) ++nIn;
            }
            SheathProfileFill(*prof);
            out.sheathProf  = std::move(prof);
            out.sheathProfN = nIn;
        }

        if (!male && vs.src == 3) {
            auto rp = std::make_shared<BodyDiskCore::RingProfile>();
            BodyDiskCore::BuildRingProfile(vs, *rp);
            out.ringProf = std::move(rp);

            auto bh = std::make_shared<BodyDiskCore::ButtHull>();
            BodyDiskCore::BuildButtHull(vs, *bh);
            out.buttHull = std::move(bh);

            auto hh = std::make_shared<BodyDiskCore::HipHull>();
            BodyDiskCore::BuildHipHull(vs, *hh);
            out.hipHull = std::move(hh);

            auto eps = std::make_shared<WcEpFit::Skin>();
            WcEpFit::BuildSkin(vs, *eps);
            out.epSkin = std::move(eps);

            if (in.hipRide) {
                auto hs = std::make_shared<BodyDiskCore::HipSkin>();
                BodyDiskCore::BuildHipSkin(vs, *hs);
                out.hipSkin = std::move(hs);
            }
        }

        if (vs.src == 3 && in.hugRows) {
            std::string note;
            out.skinCloud = in.actor ? SkinCloudFor(in.actor, male, vs, note) : SkinCloudMake(in.cloud, vs, note);
            io.Say(fmt::format("DISKREAD {:08X} her skin cloud (the skin fits, rwHugRowsFit 3): body {} + hands {} + feet {} + head {} points (sig {:08X}){}", id,
                          out.skinCloud->nBody, out.skinCloud->nHands, out.skinCloud->nFeet, out.skinCloud->nHead, out.skinCloud->sig, note.empty() ? "" : " | " + note), true);
        }
        out.meshNameStr = vs.mesh;
        out.nVerts      = vs.n;

        // ══ ARMOR-CHECK (2026-07-23, user request): OBody refits fire on DRESSED NPCs all the
        // time, and the sampler measures whichever mesh won the finder contest. Classify every
        // sample into the three dressed scenarios so the log SAYS which one happened:
        //   1  outfit carries the reference body -> all landmarks resolve on real skin, valid
        //   2  covered skin is zapped            -> nearest-UV lands far away, uvErr rejects,
        //                                           those channels go INERT (capsules keep values)
        //   3  an ARMOR mesh won the contest and its own UV islands alias a target UV within
        //      0.02 -> passes the uvErr gate while measuring a pauldron. The uvErr gate CANNOT
        //      catch this — but anatomy can: the sternum/navel/waist are CENTRELINE points, the
        //      torso stacks chest>belly>waist in height, front points sit forward (+Y) and the
        //      cheek behind (−Y) in mesh space. A pauldron passing ALL of that is ~impossible.
        // Scenario 3 DROPS the whole landmark set (fail loud, never measure a pauldron).
        {
            int nAcc = 0, nRej = 0;
            for (int m = 0; m < kNumUvLandmarks; ++m) (out.lmOk[m] ? nAcc : nRej)++;
            bool bad = false; char why[96] = "";
            auto chk = [&](bool cond, const char* tag) {
                if (!cond && !bad) { bad = true; snprintf(why, sizeof(why), "%s", tag); }
            };
            if (out.lmOk[kLmChest] && out.lmOk[kLmBelly] && out.lmOk[kLmWaist]) {
                chk(std::fabs(out.lmMesh[kLmChest][0]) < 1.5f &&
                    std::fabs(out.lmMesh[kLmBelly][0]) < 1.5f &&
                    std::fabs(out.lmMesh[kLmWaist][0]) < 1.5f, "centreline point off X=0");
                chk(out.lmMesh[kLmChest][2] > out.lmMesh[kLmBelly][2] &&
                    out.lmMesh[kLmBelly][2] > out.lmMesh[kLmWaist][2], "chest/belly/waist height order");
            }
            if (out.lmOk[kLmNipple]) chk(out.lmMesh[kLmNipple][1] > 0.f, "nipple not forward");
            if (out.lmOk[kLmButt])   chk(out.lmMesh[kLmButt][1]   < 0.f, "butt cheek not behind");
            if (bad && nAcc >= 4) {
                io.Say(fmt::format("ARMOR-CHECK {:08X} mesh='{}' vc={} VERDICT=3 WRONG MESH ({}) — "
                             "landmark set DROPPED, capsules keep their values", id, mname, vs.n, why));
                for (int m = 0; m < kNumUvLandmarks; ++m) out.lmOk[m] = false;
                for (int hipI = 0; hipI < kNumHipLm; ++hipI) out.hipOk[hipI] = false;
            } else if (nRej > 0) {
                if (!in.actor && !O3FullRead(male, nAcc)) { io.toMain = true; return false; }

                io.Say(fmt::format("ARMOR-CHECK {:08X} mesh='{}' vc={} VERDICT=2 skin partly absent — "
                             "{}/{} landmarks inert, {}", id, mname, vs.n, nRej,
                             static_cast<int>(kNumUvLandmarks), O3VerdictTail(in.actor, id, male, nAcc)));
            } else {
                io.Say(fmt::format("ARMOR-CHECK {:08X} mesh='{}' vc={} VERDICT=1 full body under outfit — "
                             "all {} landmarks valid", id, mname, vs.n, static_cast<int>(kNumUvLandmarks)));
            }
        }

        if (in.lmOnly) return false;

        if (out.lmOk[kLmNipple] && out.lmOk[kLmChest]) {
            const float size = out.lmPos[kLmNipple][1] - out.lmPos[kLmChest][1];
            float thick = 0.f, sag = 0.f;
            if (out.lmOk[kLmBrUp] && out.lmOk[kLmBrDn]) {
                const float dx = out.lmPos[kLmBrUp][0] - out.lmPos[kLmBrDn][0];
                const float dy = out.lmPos[kLmBrUp][1] - out.lmPos[kLmBrDn][1];
                const float dz = out.lmPos[kLmBrUp][2] - out.lmPos[kLmBrDn][2];
                thick = std::sqrt(dx * dx + dy * dy + dz * dz);
                sag   = out.lmPos[kLmNipple][2] - 0.5f * (out.lmPos[kLmBrUp][2] + out.lmPos[kLmBrDn][2]);
            }
            float bellyR = 0.f, waistR = 0.f, buttR = 0.f;
            if (out.lmOk[kLmBelly]) bellyR = out.lmPos[kLmBelly][1];
            if (out.lmOk[kLmWaist]) waistR = out.lmPos[kLmWaist][1];
            if (out.lmOk[kLmButt])  buttR  = -out.lmPos[kLmButt][1];   // rear is -Y; report positive
            io.Say(fmt::format("UVMEAS {:08X} '{}' breastSize={:.2f} cup={:.2f} sag={:+.2f} | chest={:.2f} "
                         "belly={:.2f} waist={:.2f} buttOut={:.2f}",
                         id, mname, size, thick, sag,
                         out.lmPos[kLmChest][1], bellyR, waistR, buttR));
        } else if (male && out.lmOk[kLmChest]) {
            // MALE receipt (2026-08-21): there is no nipple channel to gate on, so the female
            // UVMEAS line above can never print for him — this line is his measurement proof.
            // Gated on `male` so a FEMALE with a failed nipple landmark logs exactly what she
            // always logged (zero-regression rule).
            float bellyR = 0.f, waistR = 0.f, buttR = 0.f;
            if (out.lmOk[kLmBelly]) bellyR = out.lmPos[kLmBelly][1];
            if (out.lmOk[kLmWaist]) waistR = out.lmPos[kLmWaist][1];
            if (out.lmOk[kLmButt])  buttR  = -out.lmPos[kLmButt][1];   // rear is -Y; report positive
            io.Say(fmt::format("UVMEAS-M {:08X} '{}' chest={:.2f} belly={:.2f} waist={:.2f} buttOut={:.2f} "
                         "(male table — no breast channels by design)",
                         id, mname, out.lmPos[kLmChest][1], bellyR, waistR, buttR));
        }

        {
            const float tx = in.tip[0], ty = in.tip[1], tz = in.tip[2];
            if (std::fabs(tx) + std::fabs(ty) + std::fabs(tz) > 0.01f) {
                // spine2-local target -> mesh space
                const float mx = tx, my = ty + kSpine2BindY, mz = tz + kSpine2BindZ;

                const int uvOff = vs.uvOk ? vs.uvOff : -1;
                int best[3] = { -1, -1, -1 }; float bd[3] = { 1e9f, 1e9f, 1e9f };
                for (int i = 0; i < vs.n; ++i) {
                    const float dx = vs.v[i].x - mx, dy = vs.v[i].y - my, dz = vs.v[i].z - mz;
                    const float d = dx * dx + dy * dy + dz * dz;
                    for (int r = 0; r < 3; ++r)
                        if (d < bd[r]) { for (int q2 = 2; q2 > r; --q2) { bd[q2] = bd[q2-1]; best[q2] = best[q2-1]; }
                                         bd[r] = d; best[r] = i; break; }
                }
                // ── UV LANDMARK LOOKUP: if a target UV is set, find the vertex nearest that UV
                // and hand it to the marker so the eye can confirm it on every body.
                const float tu = in.nipUv[0], tv = in.nipUv[1];
                if (uvOff >= 0 && (tu > 0.0001f || tv > 0.0001f)) {
                    int bu = -1; float bud = 1e9f;
                    for (int i = 0; i < vs.n; ++i) {
                        const float u = vs.uv[2 * static_cast<std::size_t>(i)], v = vs.uv[2 * static_cast<std::size_t>(i) + 1];
                        if (!std::isfinite(u) || !std::isfinite(v)) continue;
                        const float d = (u - tu) * (u - tu) + (v - tv) * (v - tv);
                        if (d < bud) { bud = d; bu = i; }
                    }
                    if (bu >= 0) {
                        out.tipBrP[0] = vs.v[bu].x; out.tipBrP[1] = vs.v[bu].y; out.tipBrP[2] = vs.v[bu].z;
                        out.tipBrOk = true;
                        io.Say(fmt::format("NIPUV {:08X} '{}' target UV=({:.4f},{:.4f}) -> vert{} uvDist={:.4f} "
                                     "pos=({:.2f},{:.2f},{:.2f})  spine2-local=({:.2f},{:.2f},{:.2f})",
                                     id, mname, tu, tv, bu, std::sqrt(bud),
                                     vs.v[bu].x, vs.v[bu].y, vs.v[bu].z,
                                     vs.v[bu].x, vs.v[bu].y - kSpine2BindY, vs.v[bu].z - kSpine2BindZ));
                    }
                }
                io.Say(fmt::format("NIPSCAN {:08X} '{}' target(mesh)=({:.2f},{:.2f},{:.2f}) uvOff={} stride={}",
                             id, mname, mx, my, mz, uvOff, vs.stride));
                for (int r = 0; r < 3; ++r) {
                    if (best[r] < 0) continue;
                    float u = -1.f, v = -1.f;
                    if (uvOff >= 0) {
                        u = vs.uv[2 * static_cast<std::size_t>(best[r])]; v = vs.uv[2 * static_cast<std::size_t>(best[r]) + 1];
                    }
                    io.Say(fmt::format("NIPSCAN   #{} vert{} d={:.2f}u pos=({:.2f},{:.2f},{:.2f}) UV=({:.4f},{:.4f})",
                                 r, best[r], std::sqrt(bd[r]), vs.v[best[r]].x, vs.v[best[r]].y, vs.v[best[r]].z, u, v));
                }
            }
        }

        // ══ THE MEASUREMENT (ReShape v2 payload) ══════════════════════════════════════════════
        auto gather = [&](std::vector<int>& gs, const char* const* keys, int nk) {
            for (int g = 0; g <= vs.maxG; ++g) {
                if (vs.accN[static_cast<std::size_t>(g)] < 40) continue;
                const char* bn2 = vs.boneName[static_cast<std::size_t>(g)].c_str();
                for (int k = 0; k < nk; ++k) if (std::strstr(bn2, keys[k])) { gs.push_back(g); break; }
            }
        };
        auto inGroup = [&](int i, const std::vector<int>& gs) {
            for (int k = 0; k < 4; ++k) {
                if (vs.v[i].w[k] < kW) continue;
                for (int g : gs) if (vs.v[i].g[k] == g) return true;
            }
            return false;
        };
        // RING MEAN = 12 evenly-spaced angular max-radii about the group's own centroid. This is
        // the ring the capsule has to fill. Valid for the vertical torso/leg bands.
        auto ringMean = [&](const std::vector<int>& gs, int* outN) -> float {
            double sx = 0, sy = 0; int n = 0;
            for (int i = 0; i < vs.n; ++i) if (inGroup(i, gs)) { sx += vs.v[i].x; sy += vs.v[i].y; ++n; }
            if (outN) *outN = n;
            if (n < 40) return 0.f;
            const float cx = static_cast<float>(sx / n), cy = static_cast<float>(sy / n);
            float sect[12] = {};
            for (int i = 0; i < vs.n; ++i) {
                if (!inGroup(i, gs)) continue;
                const float dx = vs.v[i].x - cx, dy = vs.v[i].y - cy;
                const float rad = std::sqrt(dx * dx + dy * dy);
                int bin = static_cast<int>((std::atan2(dy, dx) + 3.14159265f) / (2.f * 3.14159265f) * 12.f);
                if (bin < 0) bin = 0; if (bin > 11) bin = 11;
                if (rad > sect[bin]) sect[bin] = rad;
            }
            float m = 0.f; for (float s : sect) m += s;
            return m / 12.f;
        };
        // ★★ BREAST = MOUND vs CHEST WALL — both taken from the FRONT of the SAME ring (v2.1).
        // v2.0 measured the breast off the REAR anchor, which silently included TORSO DEPTH and
        // ring-centroid placement. Result: M'rissi (petite, visibly SMALLER breasts than Lydia)
        // measured +3u over her, because her chest ring's centroid sits further back (her front
        // reads 13.8 / rear 5.5 vs Lydia's 9.6 / 9.1 — near-identical TOTAL depth 19.3 vs 18.7).
        // Wall-relative cancels torso depth AND centroid placement: both terms come from the same
        // front surface, so only the actual bulge survives.
        //   mound = mean Y of the front-most 15% of the front half
        //   wall  = mean Y of the 40..70th percentile of the front half (chest wall, mound-free)
        //   protrusion = wall - mound   (front is -Y, so wall > mound)
        // dir = -1: FRONT protrusion off the front chest wall (breast). dir = +1: REAR protrusion
        // off the rear pelvis wall (butt). v2.2: the butt got the SAME wall-relative fix as the
        // breast — its old cross-ring anchor was depth-dominated and read 12.78..12.91 on four
        // wildly different bodies (the curvy one BELOW Lydia). Wall-vs-bulge, same surface, so
        // only the cheek/mound sticks out of the subtraction.
        auto breastProt = [&](const std::vector<int>& gs, int dir, float* outMound, float* outWall) -> float {
            double sy = 0; int n = 0;
            for (int i = 0; i < vs.n; ++i) if (inGroup(i, gs)) { sy += vs.v[i].y; ++n; }
            if (n < 60) return 0.f;
            const float cy = static_cast<float>(sy / n);
            std::vector<float> fy;                             // the relevant HALF, outward-signed
            for (int i = 0; i < vs.n; ++i) {
                if (!inGroup(i, gs)) continue;
                const float y = vs.v[i].y;
                if (dir < 0 ? (y < cy) : (y > cy)) fy.push_back(dir < 0 ? y : -y);
            }
            if (fy.size() < 40) return 0.f;
            std::sort(fy.begin(), fy.end());                   // most-outward first (signed)
            const int m = static_cast<int>(fy.size());
            const int mEnd = m * 15 / 100, wLo = m * 40 / 100, wHi = m * 70 / 100;
            if (mEnd < 4 || wHi - wLo < 4) return 0.f;
            double sm = 0; for (int i = 0; i < mEnd; ++i) sm += fy[i];
            double sw = 0; for (int i = wLo; i < wHi; ++i) sw += fy[i];
            float mound = static_cast<float>(sm / mEnd);
            float wall  = static_cast<float>(sw / (wHi - wLo));
            if (dir > 0) { mound = -mound; wall = -wall; }      // un-sign back to real Y
            if (outMound) *outMound = mound;
            if (outWall)  *outWall  = wall;
            return dir < 0 ? (wall - mound) : (mound - wall);
        };
        // The mound vert set (past half the protrusion) drives BOTH cup and sag. v2.0's cup
        // SATURATED (every NPC 24-25u) because a 0.6x-of-tip threshold off the rear anchor let the
        // whole chest front in; anchoring on the WALL isolates real breast tissue.
        // MOUND STATS. The mound set (verts past 50% of the protrusion) is the ONLY breast/cheek
        // tissue in the ring — everything else is chest wall, shoulder or hip. cup + sag + TIP all
        // come from it. ★ 2026-07-21 THE TIP IS THE FIX: brAbsY used to be "mean Y of the front-most
        // 15% of the front half of everything Spine2 touches", and that SET is a different anatomical
        // region per mesh (3BA gives Spine2 6882 verts incl. shoulders/upper back; Softbody 2652), so
        // the number moved because the SAMPLE moved, not because the body did — Sofia read LESS
        // forward than Lydia, and Aela read differently on CBBE vs 3BA. The tip is a real point: the
        // near-max (8th) most-OUTWARD vertex of the mound only = the nipple / cheek apex. Near-max,
        // not the extreme, so one stray vert can never own it (the density rule).
        auto moundStats = [&](const std::vector<int>& gs, int dir, float mound, float wall,
                              float* outCup, float* outSagZ, float* outTipY, float outTipP[3]) {
            *outCup = 0.f; *outSagZ = 0.f; *outTipY = 0.f;
            const float prot = (dir < 0) ? (wall - mound) : (mound - wall);
            if (prot <= 0.05f) return;
            const float thresh = (dir < 0) ? (wall - 0.5f * prot) : (wall + 0.5f * prot);
            // ★★ THE Z GATE (2026-07-21, marker-confirmed). Protrusion alone does NOT isolate breast
            // or cheek: the COLLARBONE juts forward as much as a breast, and the upper hip as much as
            // a cheek. The eye check proved it — the "nipple" ghost capsule sat on Lydia's LEFT
            // COLLARBONE (z 104.3 vs breast bones 93-100, clavicle 106.6) and the "cheek apex" landed
            // in FRONT of her thigh. Both features live BELOW their ring's mean height; everything
            // above it is clavicle/shoulder or hip crest. Bone-name independent, so it holds on CBBE
            // too (no breast bones at all). This is why Sofia and Aela came out 0.01u apart — I was
            // comparing collarbones.
            double gz = 0; int gn = 0;
            for (int i = 0; i < vs.n; ++i) if (inGroup(i, gs)) { gz += vs.v[i].z; ++gn; }
            const float zGate = gn ? static_cast<float>(gz / gn) : 1e9f;
            std::vector<float> zs, ys; double sz = 0;
            for (int i = 0; i < vs.n; ++i) {
                if (!inGroup(i, gs)) continue;
                if (vs.v[i].z >= zGate) continue;          // reject clavicle / hip crest
                const float y = vs.v[i].y;
                if ((dir < 0) ? (y >= thresh) : (y <= thresh)) continue;
                zs.push_back(vs.v[i].z); sz += vs.v[i].z;
                ys.push_back((dir < 0) ? y : -y);          // outward-signed for one nth_element
            }
            if (zs.size() < 12) return;
            std::nth_element(zs.begin(), zs.begin() + 3, zs.end());
            const float zlo = zs[3];
            std::nth_element(zs.begin(), zs.end() - 4, zs.end());
            const float zhi = *(zs.end() - 4);
            *outCup  = zhi - zlo;
            *outSagZ = static_cast<float>(sz / zs.size()) - kSpine2BindZ;
            std::nth_element(ys.begin(), ys.begin() + 7, ys.end());
            *outTipY = (dir < 0) ? ys[7] : -ys[7];         // un-sign back to real Y
            // ★ MARKER PROBE (2026-07-21): emit the ACTUAL vertex we are calling the tip, so the eye
            // can confirm it. The marker system existed all along (Report 04 §7 "numbers lie; the eye
            // is ground truth") but was fed only by the LEGACY sampler — v2 ran blind for its whole
            // life. If this lands on a sternum or an armpit, that explains every number in the thread.
            if (outTipP) {
                float best = 1e9f; int bi = -1;
                for (int i = 0; i < vs.n; ++i) {
                    if (!inGroup(i, gs)) continue;
                    if (vs.v[i].z >= zGate) continue;      // same gate as the measure
                    const float y = vs.v[i].y;
                    if ((dir < 0) ? (y >= thresh) : (y <= thresh)) continue;
                    const float sv = (dir < 0) ? y : -y;
                    const float d  = std::fabs(sv - *outTipY);
                    if (d < best) { best = d; bi = i; }
                }
                if (bi >= 0) { outTipP[0] = vs.v[bi].x; outTipP[1] = vs.v[bi].y; outTipP[2] = vs.v[bi].z; }
            }
        };

        static const char* kChestK[] = { "Spine2" };
        static const char* kBellyK[] = { "Spine1" };
        static const char* kWaistK[] = { "NPC Spine [" };
        static const char* kThighK[] = { "Thigh" };
        static const char* kArmK[]   = { "UpperArm", "Upperarm" };
        static const char* kPelvK[]  = { "Pelvis" };
        std::vector<int> gChest, gBelly, gWaist, gThigh, gArm, gPelv;
        gather(gChest, kChestK, 1); gather(gBelly, kBellyK, 1); gather(gWaist, kWaistK, 1);
        gather(gThigh, kThighK, 1); gather(gArm,   kArmK,   2); gather(gPelv,  kPelvK,  1);

        int nc = 0, nb2 = 0, nw = 0, nt = 0, na2 = 0, np = 0;
        out.g[BodyScale::kChest]     = ringMean(gChest, &nc);
        out.g[BodyScale::kBelly]     = ringMean(gBelly, &nb2);
        out.g[BodyScale::kWaist]     = ringMean(gWaist, &nw);
        out.g[BodyScale::kThighs]    = ringMean(gThigh, &nt);
        out.g[BodyScale::kUpperArms] = ringMean(gArm,   &na2);
        ringMean(gPelv, &np);
        float mound = 0.f, wall = 0.f;
        out.g[BodyScale::kBreasts]   = breastProt(gChest, -1, &mound, &wall);
        float buMound = 0.f, buWall = 0.f;
        out.g[BodyScale::kButt]      = breastProt(gPelv,  +1, &buMound, &buWall);  // v2.2 wall-relative
        float tipBr = 0.f, tipBu = 0.f, dCup = 0.f, dSag = 0.f;
        moundStats(gChest, -1, mound,   wall,   &out.cup, &out.sagZ, &tipBr, out.tipBrP);
        moundStats(gPelv,  +1, buMound, buWall, &dCup,    &dSag,     &tipBu, out.tipBuP);
        out.tipBrOk = (out.tipBrP[0] != 0.f || out.tipBrP[1] != 0.f || out.tipBrP[2] != 0.f);
        out.tipBuOk = (out.tipBuP[0] != 0.f || out.tipBuP[1] != 0.f || out.tipBuP[2] != 0.f);
        // SIZE stays wall-relative (above). POSITION = a REAL POINT (nipple / cheek apex) minus the
        // joint — the same subtraction for every body, no regional averaging in between.
        out.brAbsY = tipBr - kSpine2BindY;
        out.buAbsY = tipBu - kComBindY;

        // ★ PLAUSIBILITY BAND (2026-07-21, the Solitude overshoot). A CLOTHED NPC's readable mesh is
        // her OUTFIT, and the mound-vs-wall split on a dress returns nonsense — the town run produced
        // breast protrusions of 0.02 and 14.19 against a known-good naked Lydia at 3.72, and the 14.19
        // became (14.19-3.72)*0.7 = 7.3u of forward shove. A real wall-relative female breast lives in
        // ~1.5..12u and a butt in ~1..12u; outside that the number is NOT the feature it claims to be.
        // 0 = the established "invalid" sentinel: MeshRegionRatio then fails for that region, it stays
        // ratio 1.0 (inert) and MeshShiftDeltas skips it — the capsule keeps its baked position rather
        // than being shoved by a measurement we know is wrong. Radius/sag ride the same verdict.
        auto band = [](float v, float lo, float hi) { return (v >= lo && v <= hi) ? v : 0.f; };
        const float rawBr = out.g[BodyScale::kBreasts], rawBu = out.g[BodyScale::kButt];
        out.g[BodyScale::kBreasts] = band(rawBr, 1.5f, 12.f);
        out.g[BodyScale::kButt]    = band(rawBu, 1.0f, 12.f);
        if (out.g[BodyScale::kBreasts] <= 0.f) { out.cup = 0.f; out.sagZ = 0.f; }
        if (out.g[BodyScale::kBreasts] <= 0.f || out.g[BodyScale::kButt] <= 0.f)
            io.Say(fmt::format("BONEGIRTH {:08X} '{}' IMPLAUSIBLE soft measure (breasts={:.2f} butt={:.2f}) — "
                         "likely a CLOTHED/outfit mesh; those regions left inert", id, mname, rawBr, rawBu));

        const double us = std::chrono::duration<double, std::micro>(
                              std::chrono::steady_clock::now() - t0).count();
        io.Say(fmt::format("BONEGIRTH {:08X} '{}' chest={:.2f} breasts={:.2f} belly={:.2f} waist={:.2f} "
                     "butt={:.2f} thighs={:.2f} arms={:.2f} cup={:.2f} sagZ={:.2f} "
                     "brAbsY={:.2f} buAbsY={:.2f} (n {}/{}/{}/{}/{}) [{:.0f}us]",
                     id, mname, out.g[0], out.g[1], out.g[2], out.g[3], out.g[4], out.g[5], out.g[6],
                     out.cup, out.sagZ, out.brAbsY, out.buAbsY, nc, nb2, nw, nt, np, us));
        // ── DRESSED-MESH GUARD, v2 port (review finding 2026-07-21): v2 had NO protection against
        // measuring an OUTFIT mesh — the legacy guard lives in SampleBodyGirths, which v2 bypasses.
        // Same recipe as legacy: a KNOWN body vertex count is trusted outright (outfits never carry
        // a body VC); anything else must fill the torso rings like a real body (a naked body puts
        // 450-2600 verts in each; the Monk Skirt class scores sparse). Reject -> return false ->
        // the caller falls to the legacy sampler, whose own guard + slider fallback take over.
        const bool knownVC = (vs.n == 15460) || (vs.n == 18436) || (vs.n == 13554) || (vs.n == 12888);
        if (!knownVC && (nw < 150 || nb2 < 150 || nc < 150)) {
            io.Say(fmt::format("BONEGIRTH {:08X} '{}' torso rings too sparse for an unknown mesh "
                         "(waist/belly/chest n={}/{}/{}) — likely an OUTFIT, rejecting", id, mname, nw, nb2, nc));
            out.ok = false;
            return false;
        }
        out.ok = out.g[BodyScale::kChest] > 0.1f;
        return out.ok;
    }

    // The meshBoneTest diagnostic = a VERBOSE SampleBoneBands run (decode validation + per-bone
    // z-ladder + per-bone BAND profiles). Measures only; moves nothing.
    static void BoneAnchorTest(RE::Actor* actor, std::uint32_t id)
    {
        BoneBands bands;
        SampleBoneBands(actor, id, bands, true);
    }

    static std::unordered_set<std::uint32_t> s_fitDue;

    static float FitSegPtDist(const float p[3], const float a[3], const float b[3])
    {
        const float ab[3] = { b[0]-a[0], b[1]-a[1], b[2]-a[2] };
        const float ap[3] = { p[0]-a[0], p[1]-a[1], p[2]-a[2] };
        const float L = ab[0]*ab[0] + ab[1]*ab[1] + ab[2]*ab[2];
        float t = L > 1e-8f ? (ap[0]*ab[0] + ap[1]*ab[1] + ap[2]*ab[2]) / L : 0.f;
        t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
        const float d[3] = { p[0]-(a[0]+t*ab[0]), p[1]-(a[1]+t*ab[1]), p[2]-(a[2]+t*ab[2]) };
        return std::sqrt(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]);
    }

    static float FitGap(RE::Actor* actor, const float lm[3], const char* nodeName, int slot, bool left,
                        int skipA, int skipB, int* bestChild, const CapsuleDescriptor::FamilyDesc* skipBreastOf = nullptr)
    {
        auto* node = FindNode(actor, nodeName);
        if (!node) return -1e9f;
        const RE::NiPoint3 w = node->world * RE::NiPoint3(lm[0], lm[1], lm[2]);
        const float p[3] = { w.x, w.y, w.z };
        float best = 1e9f; int bc = -1;
        for (int c = 0; c < 44; ++c) {
            if (c == skipA || c == skipB) continue;
            if (skipBreastOf) {
                const CapsuleDescriptor::ChildDesc* cd = CapsuleDescriptor::ChildIn(skipBreastOf, slot, left, c);
                if (cd && (cd->flags & CapsuleDescriptor::kCollider) && cd->part == CapsuleDescriptor::BodyPart::Breast) continue;
            }
            float a[3], b[3], r = 0.f;
            if (!ReadCapsuleWorldUSide(actor, slot, left, c, a, b, &r)) { if (c > 0) break; continue; }
            const float g = FitSegPtDist(p, a, b) - r;
            if (g < best) { best = g; bc = c; }
        }
        if (bestChild) *bestChild = bc;
        return bc < 0 ? -1e9f : best;
    }

    static void ReShapeFitReceipt(RE::Actor* actor, std::uint32_t id)
    {
        auto it = s_regionRatio.find(id);
        if (it == s_regionRatio.end() || !it->second.measOk) return;
        const RegionData& d = it->second;
        struct P { const char* name; int lm; const char* node; int slot; int region; int skipA, skipB; };
        static constexpr P kP[] = {
            { "chest", kLmChest, "NPC Spine2 [Spn2]",  6, BodyScale::kChest,  11, 12 },
            { "belly", kLmBelly, "NPC Spine1 [Spn1]",  5, BodyScale::kBelly,  -1, -1 },
            { "waist", kLmWaist, "NPC Spine [Spn0]",   4, BodyScale::kWaist,  -1, -1 },
            { "butt",  kLmButt,  "NPC COM [COM ]",    11, BodyScale::kButt,   -1, -1 },
            { "thighA",kLmLegA,  "NPC R Thigh [RThg]", 8, BodyScale::kThighs, -1, -1 },
            { "thighB",kLmLegB,  "NPC R Thigh [RThg]", 8, BodyScale::kThighs, -1, -1 },
        };
        std::string line;

        const CapsuleDescriptor::FamilyDesc* nfR = CapsuleDescriptor::NewFamilyOf(actor, nullptr);
        for (const auto& p : kP) {
            if (!d.lmOk[p.lm]) continue;
            int bc = -1;
            const bool byRole = nfR && p.skipA >= 0;
            const float g = FitGap(actor, d.lmPos[p.lm], p.node, p.slot, false, byRole ? -1 : p.skipA, byRole ? -1 : p.skipB, &bc,
                                   byRole ? nfR : nullptr);
            if (g < -1e8f) continue;
            float q = 1.f; UvRegionRatio(d, p.region, &q);
            line += fmt::format(" | {} {:+.2f}u (C{} q {:.3f})", p.name, g, bc, q);
        }

        const char* kHead = "NPC Head [Head]";
        if (d.lmNoseOk) {
            int bc = -1; const float g = FitGap(actor, d.lmNose, kHead, 3, false, -1, -1, &bc);
            if (g > -1e8f) line += fmt::format(" | nose {:+.2f}u (C{})", g, bc);
        }
        if (d.lmChinOk) {
            int bc = -1; const float g = FitGap(actor, d.lmChin, kHead, 3, false, -1, -1, &bc);
            if (g > -1e8f) line += fmt::format(" | chin {:+.2f}u (C{})", g, bc);
        }
        if (line.empty()) return;
        logger::info("RESHAPEFIT {:08X} '{}' skin -> capsule surface (+ = skin OUTSIDE the capsule, target -0.30){}",
                     id, d.meshName, line);
    }

    static constexpr const char* kSheathNode[4] = { "WeaponSword", "WeaponDagger", "WeaponMace", "WeaponAxe" };

    static constexpr const char* kSheathSliders[24] = {
        "Hips", "HipNarrow_v2", "HipUpperWidth", "HipBone", "UNPHip_v2", "7B Lower", "VanillaSSEHi", "VanillaSSELo",
        "ChubbyButt", "BigButt", "Butt", "ButtSmall", "ButtNarrow_v2", "ButtShape2", "AppleCheeks", "MuscleButt",
        "ChubbyLegs", "SlimThighs", "LegSpread_v2", "ChubbyWaist", "BigTorso", "BellySideDownFat_v2", "MuscleMoreAbs_v2", "PregnancyBelly" };
    struct SheathPlan {
        bool  ok[4]{};
        float gA[4]{}, gB[4]{};
        float grow[4]{};
        int   why[4]{};
        int   bad[4]{};
    };
    static SheathPlan SheathPlanOf(bool hipRead, const bool* hipOk, const float* hipX, const float* hipErr)
    {
        SheathPlan p;
        for (int c = 0; c < 4; ++c) {
            const int a = 2 * c, b = 2 * c + 1;
            if (!hipRead) { p.why[c] = 1; continue; }
            if (!hipOk[a] || !hipOk[b]) {
                const int k = !hipOk[a] ? a : b;
                p.bad[c] = k;
                p.why[c] = (hipErr[k] > 0.02f) ? 2 : 3;
                continue;
            }
            p.gA[c] = kHipLm[a].side < 0 ? kHipLm[a].neutX - hipX[a] : hipX[a] - kHipLm[a].neutX;
            p.gB[c] = kHipLm[b].side < 0 ? kHipLm[b].neutX - hipX[b] : hipX[b] - kHipLm[b].neutX;
            p.grow[c] = p.gA[c] > p.gB[c] ? p.gA[c] : p.gB[c];
            p.ok[c] = true;
        }
        return p;
    }

    static float SheathMove(int c, const SheathPlan& p) { return kHipLm[2 * c].side < 0 ? 0.f - p.grow[c] : p.grow[c]; }

    static const char* SheathVerdict(bool hipRead, const bool* hipOk, const float* hipX, float sliderSum)
    {
        float moved = 0.f; int nOk = 0;
        for (int h = 0; h < kNumHipLm; ++h) {
            if (!hipOk[h]) continue;
            ++nOk;
            const float m = std::fabs(hipX[h] - kHipLm[h].neutX);
            if (m > moved) moved = m;
        }
        if (!hipRead || nOk == 0) return "step 1.10 not answered here (no hip landmark taken)";
        if (sliderSum >= 0.05f && moved >= 0.05f) return "step 1.10: YES - the mesh read carries her OBody shape (her hip moved with her sliders)";
        if (sliderSum >= 0.05f) return "step 1.10: NO - her OBody hip sliders are set but the mesh read is the neutral body at every hip point (the .tri fallback is needed)";
        if (moved >= 0.05f) return "her hip is not the neutral body, with no OBody hip slider of the list (another body, or a slider outside it)";
        return "the neutral body, no OBody hip slider set";
    }
    struct SheathFact {
        int         node = 0;
        const char* cme = "";
        float       sideX = 0.f;
        bool        worn = false;
        int         act = 0;
        float       rest = 0.f, to = 0.f, cur = 0.f;

        int         contact = 0;
        int         cWhy = 0, cRead = 0, cN = 0;
        float       cS = 0.f;
    };
    static constexpr const char* kSheathCWhy[5] = { "?",
        "PPB has not measured a weapon of hers on this node (wpnPhys 0, none worn there, or not yet)",
        "the weapon PPB measured is not the one on it now (its next measure)",
        "her skin's side profile was not read at her last measure (sheathFit below 3 then) - read at her next",
        "none of its points stands over her skin" };
    static std::string SheathClassText(int c, int lvl, const SheathPlan& p, const SheathFact& f, const float* hipX, const float* hipErr)
    {
        static constexpr const char* kCls[4] = { "sword", "dagger", "mace", "axe" };
        static constexpr const char* kB[4]   = { "blade", "blade", "head", "blade" };
        const int side = kHipLm[2 * c].side;
        std::string s = fmt::format("{} {}", kCls[c], side < 0 ? "L" : "R");
        if (f.node == 0) return s + fmt::format(": NOT - no node '{}' on her skeleton", kSheathNode[c]);
        if (f.node == 1) return s + (f.cme[0] ? fmt::format(": NOT - the first CME parent above '{}' is '{}', not a weapon node", kSheathNode[c], f.cme)
                                              : fmt::format(": NOT - no CME parent above '{}'", kSheathNode[c]));
        s += fmt::format(" '{}'{}", f.cme, f.worn ? " worn" : "");
        if (f.node == 3) return s + fmt::format(": NOT - it hangs on her {} (x {:.1f}), its landmarks are on her {} (a weapon style?){}",
                                                 side < 0 ? "RIGHT" : "LEFT", f.sideX, side < 0 ? "LEFT" : "RIGHT",
                                                 f.act == 2 ? " - its offset taken back" : "");
        if (lvl >= 3 && f.contact == 1) {
            s += fmt::format(": contact - its deepest point {:.2f} u {} her skin at its rest ({} of its {} points over her skin)",
                             std::fabs(f.cS), f.cS >= 0.f ? "IN" : "OFF", f.cRead, f.cN);
            if (f.act == 3) return s + fmt::format(" -> NOT - another writer moved it (local x {:.2f}, PPB wrote {:.2f}): left alone", f.cur, f.to);
            if (f.act == 1) return s + fmt::format(" -> local x {:.2f} -> {:.2f}", f.rest, f.to);
            return s + fmt::format(" -> would move it {:+.2f} u in x{}", side < 0 ? 0.f - f.cS : f.cS, f.act == 2 ? " (its offset taken back)" : "");
        }
        if (lvl >= 3 && f.contact == 2)
            s += fmt::format(" (no contact fit: {} - its growth)", kSheathCWhy[(f.cWhy < 1 || f.cWhy > 4) ? 0 : f.cWhy]);
        if (!p.ok[c]) {
            std::string w;
            if (p.why[c] == 1) w = "her hip was not read at her last measure (sheathFit 0 then) - read at her next";
            else if (p.why[c] == 2) w = fmt::format("'{}' is not on this mesh (uvErr {:.3f}, above 0.02: covered, or not the body atlas)",
                                                    kHipLm[p.bad[c]].name, hipErr[p.bad[c]]);
            else w = fmt::format("'{}' lies on her other side (x {:.2f})", kHipLm[p.bad[c]].name, hipX[p.bad[c]]);
            return s + ": NOT - " + w + (f.act == 2 ? " - its offset taken back" : "");
        }
        s += fmt::format(": scb {:.2f} vs {:.2f}, {} {:.2f} vs {:.2f} -> grew {:+.2f} u", hipX[2 * c], kHipLm[2 * c].neutX, kB[c],
                         hipX[2 * c + 1], kHipLm[2 * c + 1].neutX, p.grow[c]);
        if (f.act == 3) return s + fmt::format(" -> NOT - another writer moved it (local x {:.2f}, PPB wrote {:.2f}): left alone", f.cur, f.to);
        if (lvl >= 2 && f.act == 1) return s + fmt::format(" -> local x {:.2f} -> {:.2f}", f.rest, f.to);
        return s + fmt::format(" -> would move it {:+.2f} u in x{}", SheathMove(c, p),
                               f.act == 2 ? " (its offset taken back)" : "");
    }
    static std::string SheathLine(std::uint32_t id, const char* name, int lvl, const char* gateWhy, const char* mesh, int src,
                                  const SheathPlan& p, const SheathFact* f, const bool* hipOk, const float* hipX, const float* hipErr,
                                  bool hipRead, const std::string& sliders, float sliderSum)
    {
        std::string s = fmt::format("SHEATHFIT {:08X} '{}' ", id, name ? name : "?");
        if (gateWhy) return s + fmt::format("NOT FITTED (sheathFit {}): {}", lvl, gateWhy);
        s += (lvl >= 3) ? "FIT (sheathFit 3 - the contact fit)" : (lvl >= 2) ? "FIT (sheathFit 2)" : "MEASURE ONLY (sheathFit 1 - nothing moves)";
        s += fmt::format(": measured on '{}' ({})", mesh ? mesh : "?", src == 2 ? "skin copy" : (src == 1 ? "render copy" : (src == 3 ? "her DISK body (B54 e1)" : "copy ?")));
        for (int c = 0; c < 4; ++c) s += " | " + SheathClassText(c, lvl, p, f[c], hipX, hipErr);
        s += " | OBody hip sliders: " + (sliders.empty() ? std::string("none") : sliders);
        s += " | ";
        s += SheathVerdict(hipRead, hipOk, hipX, sliderSum);
        return s;
    }
    static std::string SheathOffLine(std::uint32_t id, const char* name, int back, int left, const std::string& names)
    {
        return fmt::format("SHEATHFIT {:08X} '{}' OFF (sheathFit 0): {} node(s) back at their own place{}{}", id, name ? name : "?", back,
                           names.empty() ? std::string() : " (" + names + ")",
                           left > 0 ? fmt::format("; {} left alone - another writer moved it after PPB, or it is gone", left) : std::string());
    }
    static const char* SheathLevelText(int lvl)
    {
        return lvl >= 3 ? "CONTACT FIT - the first CME parent of each hip weapon node moves out / in until the deepest point of her own weapon (as PPB measured it) sits ON her skin (her skin's side profile); a node with no measured weapon of hers: by her hip's growth (never a MOV node, never the player)"
             : lvl >= 2 ? "FIT - the first CME parent of each hip weapon node moves out / in by her hip's growth at the weapon (never a MOV node, never the player)"
             : lvl == 1 ? "MEASURE ONLY - her hip is read at each ReShape latch and said (SHEATHFIT lines); no node moves"
                        : "OFF - each fitted sheath goes back to its own place at that NPC's next probe (or with her 3D)";
    }

    struct SheathNode {
        std::uintptr_t node = 0;
        char  name[48]{};
        float rest[3]{}, wrote[3]{};
        bool  armed = false;
        bool  foreign = false;
    };
    struct SheathState {
        std::uintptr_t root = 0;
        int            level = -1;
        std::uint64_t  sig = 0;
        SheathNode     n[4];
        std::string    said;
    };
    static std::unordered_map<std::uint32_t, SheathState> s_sheath;

    static std::uint64_t SheathSig(int lvl, const RegionData* d, const std::uint64_t* a_cver = nullptr)
    {
        std::uint64_t h = 1469598103934665603ull;
        auto mix = [&h](std::uint64_t v) { h ^= v; h *= 1099511628211ull; };
        mix(static_cast<std::uint64_t>(lvl) + 11u);
        if (!d) { mix(0xD0D0u); return h; }
        mix(d->measOk ? 1u : 2u); mix(d->hipRead ? 3u : 4u); mix(static_cast<std::uint64_t>(d->hipSrc) + 5u);
        for (int i = 0; i < kNumHipLm; ++i) {
            std::uint32_t xb = 0; std::memcpy(&xb, &d->hipX[i], sizeof(xb));
            mix(d->hipOk[i] ? 7u : 8u); mix(xb);
        }
        if (a_cver) {
            mix(static_cast<std::uint64_t>(d->sheathProfVer) + 0x5150u);
            mix(d->sheathProf ? 0x5151u : 0x5152u);
            for (int c = 0; c < 4; ++c) mix(a_cver[c] + 0x5153u);
        }
        return h;
    }
    static bool SheathNear(const RE::NiPoint3& a, const float b[3])
    {
        return std::fabs(a.x - b[0]) < 1e-4f && std::fabs(a.y - b[1]) < 1e-4f && std::fabs(a.z - b[2]) < 1e-4f;
    }
    static void SheathWrite(RE::NiAVObject* nd, SheathNode& n, const float t[3])
    {
        nd->local.translate.x = t[0]; nd->local.translate.y = t[1]; nd->local.translate.z = t[2];
        n.wrote[0] = t[0]; n.wrote[1] = t[1]; n.wrote[2] = t[2];
    }

    static bool SheathTakeBack(RE::NiAVObject* root, SheathNode& n)
    {
        bool done = false;
        if (n.armed && n.name[0]) {
            RE::NiAVObject* nd = root->GetObjectByName(RE::BSFixedString(n.name));
            if (nd && reinterpret_cast<std::uintptr_t>(nd) == n.node && SheathNear(nd->local.translate, n.wrote)) {
                SheathWrite(nd, n, n.rest);
                done = true;
            }
        }
        n.armed = false;
        return done;
    }

    static RE::NiAVObject* SheathFind(RE::NiAVObject* root, int c, SheathFact& f, char* cmeBuf, std::size_t cmeSz,
                                      RE::NiAVObject** a_vanilla = nullptr)
    {
        static const std::array<RE::BSFixedString, 4> s_nm = [] {
            std::array<RE::BSFixedString, 4> a{};
            for (int i = 0; i < 4; ++i) a[i] = RE::BSFixedString(kSheathNode[i]);
            return a;
        }();
        f = SheathFact{};
        cmeBuf[0] = 0;
        f.cme = cmeBuf;
        RE::NiAVObject* w = root->GetObjectByName(s_nm[c]);
        if (a_vanilla) *a_vanilla = w;
        if (!w) return nullptr;
        if (auto* wn = w->AsNode())
            for (auto& ch : wn->GetChildren())
                if (ch.get()) { f.worn = true; break; }
        f.node = 1;
        RE::NiAVObject* p = w->parent;
        for (int k = 0; p && k < 8; ++k, p = p->parent) {
            const char* nm = p->name.c_str();
            if (!nm || std::strncmp(nm, "CME ", 4) != 0) continue;
            std::snprintf(cmeBuf, cmeSz, "%s", nm);
            if (std::strncmp(nm, "CME Weapon", 10) != 0) return nullptr;
            RE::NiAVObject* gp = p->parent;
            if (!gp) return nullptr;
            const auto& T = gp->world;
            const float dx = w->world.translate.x - T.translate.x;
            const float dy = w->world.translate.y - T.translate.y;
            const float dz = w->world.translate.z - T.translate.z;
            const float sc = T.scale > 1e-4f ? T.scale : 1.f;
            f.sideX = (T.rotate.entry[0][0] * dx + T.rotate.entry[1][0] * dy + T.rotate.entry[2][0] * dz) / sc;
            f.node = ((f.sideX < 0.f) == (kHipLm[2 * c].side < 0)) ? 2 : 3;
            f.cur = p->local.translate.x;
            return p;
        }
        return nullptr;
    }

    static bool SheathModelHere(RE::NiAVObject* a_vanilla, std::uint64_t a_nameKey)
    {
        static const RE::BSFixedString s_scb("Scb");
        auto* wn = a_vanilla ? a_vanilla->AsNode() : nullptr;
        if (!wn) return false;
        bool found = false, other = false;
        for (auto& ch : wn->GetChildren()) {
            if (!ch) continue;
            if (PpbWeapon::ContactNameKey(ch->name.c_str()) == a_nameKey) found = true;
            else if (!(ch->name == s_scb)) other = true;
        }
        return found || !other;
    }

    static void SheathFitTick(RE::Actor* actor, std::uint32_t id, bool recheck)
    {
        const int lvl = ObjectHold::SheathFitLevel();
        if (lvl == 0 && s_sheath.empty()) return;
        if (!actor || actor->IsPlayerRef()) return;
        auto itS = s_sheath.find(id);
        if (lvl == 0 && itS == s_sheath.end()) return;
        auto* root = actor->Get3D();
        if (!root) return;
        SheathState& st = (itS != s_sheath.end()) ? itS->second : s_sheath[id];
        const auto rootNum = reinterpret_cast<std::uintptr_t>(root);
        if (st.root != rootNum) {
            for (auto& n : st.n) n = SheathNode{};
            st.root = rootNum;
            st.level = -1;
        }
        if (recheck) st.level = -1;
        auto itR = s_regionRatio.find(id);
        const RegionData* d = (itR != s_regionRatio.end() && itR->second.latched) ? &itR->second : nullptr;

        int           ccN[4]{};
        std::uint64_t ccVer[4]{}, ccName[4]{};
        if (lvl >= 3)
            for (int c = 0; c < 4; ++c) ccN[c] = PpbWeapon::ContactCloudOf(id, c, nullptr, 0, ccVer[c], ccName[c]);
        const std::uint64_t sig = SheathSig(lvl, d, lvl >= 3 ? ccVer : nullptr);
        if (st.level == lvl && st.sig == sig) return;
        st.level = lvl;
        st.sig = sig;
        const char* nm = actor->GetName();
        if (!nm) nm = "?";

        if (lvl == 0) {
            int back = 0, left = 0;
            std::string names;
            for (auto& n : st.n) {
                if (!n.armed) continue;
                const std::string nn = n.name;
                if (SheathTakeBack(root, n)) { ++back; names += (names.empty() ? "" : ", ") + nn; }
                else ++left;
            }
            if (back + left > 0) logger::info("{}", SheathOffLine(id, nm, back, left, names));
            s_sheath.erase(id);
            return;
        }

        SheathFact f[4];
        char cmeBuf[4][48]{};
        const char* gate = nullptr;
        if (IsMaleShape(actor)) gate = "a male - the eight hip landmarks are on the female body's atlas only";
        else if (PpbApi::IsExcludedActor(actor)) {
            gate = "a child or a mannequin";
            if (!PpbApi::IsChildActor(actor) && !PpbApi::IsMannequinActor(actor)) {
                gate     = "her race does not read now - asked again at her next probe";
                st.level = -1;
            }
        }
        else if (!d || !d->measOk) gate = "no body measured on her yet (ReShape) - her next measure decides";
        if (gate) {
            int back = 0;
            for (auto& n : st.n)
                if (n.armed && SheathTakeBack(root, n)) ++back;
            const std::string why = back ? fmt::format("{} - {} offset(s) taken back", gate, back) : std::string(gate);
            const std::string line = SheathLine(id, nm, lvl, why.c_str(), nullptr, 0, SheathPlan{}, f, nullptr, nullptr, nullptr,
                                                false, std::string(), 0.f);
            if (line != st.said) { logger::info("{}", line); st.said = line; }
            return;
        }

        const SheathPlan p = SheathPlanOf(d->hipRead, d->hipOk, d->hipX, d->hipErr);

        std::vector<float> ccXyz[4];
        if (lvl >= 3)
            for (int c = 0; c < 4; ++c) {
                if (ccN[c] <= 0) continue;
                ccXyz[c].resize(3 * static_cast<std::size_t>(ccN[c]));
                std::uint64_t v2 = 0, m2 = 0;
                if (PpbWeapon::ContactCloudOf(id, c, ccXyz[c].data(), ccN[c], v2, m2) != ccN[c] || v2 != ccVer[c]) { ccN[c] = 0; ccXyz[c].clear(); }
            }
        for (int c = 0; c < 4; ++c) {
            SheathNode& n = st.n[c];
            RE::NiAVObject* vanilla = nullptr;
            RE::NiAVObject* cme = SheathFind(root, c, f[c], cmeBuf[c], sizeof(cmeBuf[c]), &vanilla);
            const auto cmeNum = reinterpret_cast<std::uintptr_t>(cme);
            if (n.armed && cme && n.node != cmeNum) {
                SheathTakeBack(root, n);
                n = SheathNode{};
            }
            if (n.foreign && cme && n.node == cmeNum) {
                f[c].act = 3; f[c].cur = cme->local.translate.x; f[c].to = n.wrote[0];
                continue;
            }

            bool  useContact = false;
            float cMove = 0.f;
            if (lvl >= 3 && cme && f[c].node == 2) {
                f[c].contact = 2;
                if (ccN[c] <= 0) f[c].cWhy = 1;
                else if (!SheathModelHere(vanilla, ccName[c])) f[c].cWhy = 2;
                else if (!d->sheathProf) f[c].cWhy = 3;
                else {
                    const auto& L = cme->local;
                    const float R[9] = { L.rotate.entry[0][0], L.rotate.entry[0][1], L.rotate.entry[0][2],
                                         L.rotate.entry[1][0], L.rotate.entry[1][1], L.rotate.entry[1][2],
                                         L.rotate.entry[2][0], L.rotate.entry[2][1], L.rotate.entry[2][2] };
                    const float rt[3] = { n.armed ? n.rest[0] : L.translate.x, n.armed ? n.rest[1] : L.translate.y,
                                          n.armed ? n.rest[2] : L.translate.z };
                    const SheathContact k = SheathContactOf(*d->sheathProf, kHipLm[2 * c].side, R, L.scale, rt, ccXyz[c].data(), ccN[c]);
                    f[c].cN = k.n; f[c].cRead = k.read; f[c].cS = k.s;
                    if (k.read == 0 || !std::isfinite(k.s)) f[c].cWhy = 4;
                    else { f[c].contact = 1; useContact = true; cMove = kHipLm[2 * c].side < 0 ? 0.f - k.s : k.s; }
                }
            }
            if (!cme || f[c].node != 2 || (!p.ok[c] && !useContact)) {
                if (n.armed && SheathTakeBack(root, n)) f[c].act = 2;
                continue;
            }
            if (n.armed && !SheathNear(cme->local.translate, n.wrote)) {
                if (SheathNear(cme->local.translate, n.rest)) n.armed = false;
                else {
                    n.armed = false; n.foreign = true;
                    f[c].act = 3; f[c].cur = cme->local.translate.x; f[c].to = n.wrote[0];
                    continue;
                }
            }
            if (lvl < 2) {
                if (n.armed && SheathTakeBack(root, n)) f[c].act = 2;
                continue;
            }
            if (!n.armed) {
                n.node = cmeNum;
                std::snprintf(n.name, sizeof(n.name), "%s", cmeBuf[c]);
                n.rest[0] = cme->local.translate.x; n.rest[1] = cme->local.translate.y; n.rest[2] = cme->local.translate.z;
                n.armed = true;
                n.foreign = false;
            }
            float t[3] = { n.rest[0] + (useContact ? cMove : SheathMove(c, p)), n.rest[1], n.rest[2] };
            if (!std::isfinite(t[0])) t[0] = n.rest[0];
            SheathWrite(cme, n, t);
            f[c].act = 1; f[c].rest = n.rest[0]; f[c].to = t[0];
        }
        std::string sliders;
        float sliderSum = 0.f;
        if (auto* mi = Interop::GetSkee(); mi && mi->HasMorphs(actor)) {
            for (const char* sn : kSheathSliders) {
                const float v = mi->GetMorph(actor, sn, "OBody");
                if (!(std::fabs(v) >= 0.005f)) continue;
                sliderSum += std::fabs(v);
                sliders += fmt::format("{}{} {:.2f}", sliders.empty() ? "" : " ", sn, v);
            }
        }
        const std::string line = SheathLine(id, nm, lvl, nullptr, d->meshName.c_str(), d->hipSrc, p, f, d->hipOk, d->hipX, d->hipErr,
                                            d->hipRead, sliders, sliderSum);
        if (line != st.said) { logger::info("{}", line); st.said = line; }
    }

    static bool InvalidateSlotBvd(RE::Actor* actor, int slot)
    {
        auto* hn     = FindBodyNode(actor, kSlotNode[slot]);
        auto* colObj = hn ? hn->collisionObject.get() : nullptr;
        auto* rb     = colObj ? static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody() : nullptr;
        auto* hkb    = rb ? rb->GetRigidBody() : nullptr;
        auto* col    = hkb ? hkb->GetCollidableRW() : nullptr;
        auto* cell   = actor ? actor->GetParentCell() : nullptr;
        auto* bworld = cell ? cell->GetbhkWorld() : nullptr;
        if (!col || !bworld) return false;
        RE::BSWriteLockGuard lk(bworld->worldLock);
        col->boundingVolumeData.min[0] = 1;
        col->boundingVolumeData.max[0] = 0;
        return true;
    }

    static void DressGateRedress(RE::Actor* actor, std::uint32_t id, unsigned gen)
    {
        auto it = s_applied.find(id);
        if (it == s_applied.end() || it->second.gen != gen) return;
        Applied& ap = it->second;
        if (!ap.bodyId[11] || ap.bodyId[11] != GetNodeBodyPtr(actor, kSlotNode[11]) || ap.bodyEpoch != PpbEpoch::Of(id, actor->Get3D(), nullptr, "CapFix")) return;
        if (ObjectHold::ActorRagdollAttached(actor) && ap.attachedTicks < 2) return;
        ApplyListSlot(actor, id, gen, 11);
        DressGate::NoteRedressAttempt(actor);
        DressGate::TakeBvdDue(actor);
        const bool bvd = InvalidateSlotBvd(actor, 11);
        logger::info("DRESSGATE {:08X} COM dressed again: Inner Pelvic Roof pair {} | child-AABB cache {}", id,
                     DressGate::RoofDown(actor) ? "DOWN" : "UP", bvd ? "refreshed" : "not refreshed (no world)");
    }

    static void HoodTick(RE::Actor* actor, std::uint32_t id, unsigned gen)
    {
        const bool away = HoodIsAway(id);
        if (!away && (!HoodKeyOn() || !PpbPelvis::OpeningStands(id, 0))) {
            if (!s_hoodTried.empty()) s_hoodTried.erase(id);
            return;
        }
        const bool want = HoodStays(actor) == nullptr;
        if (want == away) { if (!s_hoodTried.empty()) s_hoodTried.erase(id); return; }
        if (const auto t = s_hoodTried.find(id); t != s_hoodTried.end() && t->second == want) return;
        const auto it = s_applied.find(id);
        if (it == s_applied.end() || it->second.gen != gen) return;
        Applied& ap = it->second;
        if (!ap.bodyId[11] || ap.bodyId[11] != GetNodeBodyPtr(actor, kSlotNode[11]) || ap.bodyEpoch != PpbEpoch::Of(id, actor->Get3D(), nullptr, "CapFix")) return;
        if (ObjectHold::ActorRagdollAttached(actor) && ap.attachedTicks < 2) return;
        ApplyListSlot(actor, id, gen, 11);
        s_hoodTried[id] = want;
        if (HoodTakeBvdDue(id)) (void)InvalidateSlotBvd(actor, 11);
    }

    static RE::hkpListShape* PfListOnNode(RE::NiAVObject* a_node)
    {
        auto* colObj = a_node ? a_node->collisionObject.get() : nullptr;
        auto* body   = colObj ? static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody() : nullptr;
        auto* hkp    = body ? body->GetRigidBody() : nullptr;
        auto* col    = hkp ? hkp->GetCollidableRW() : nullptr;
        const RE::hkpShape* shape = col ? col->shape : nullptr;
        if (!shape || shape->type != RE::hkpShapeType::kList) return nullptr;
        return const_cast<RE::hkpListShape*>(static_cast<const RE::hkpListShape*>(shape));
    }

    static bool PfInvalidateBvd(RE::Actor* actor, RE::NiAVObject* a_node)
    {
        auto* colObj = a_node ? a_node->collisionObject.get() : nullptr;
        auto* rb     = colObj ? static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody() : nullptr;
        auto* hkb    = rb ? rb->GetRigidBody() : nullptr;
        auto* col    = hkb ? hkb->GetCollidableRW() : nullptr;
        auto* cell   = actor ? actor->GetParentCell() : nullptr;
        auto* bworld = cell ? cell->GetbhkWorld() : nullptr;
        if (!col || !bworld) return false;
        RE::BSWriteLockGuard lk(bworld->worldLock);
        col->boundingVolumeData.min[0] = 1;
        col->boundingVolumeData.max[0] = 0;
        return true;
    }

    static std::string PfComSharedWith(std::uint32_t id, bool* a_known)
    {
        std::vector<std::pair<std::uint32_t, std::string>> others;
        {
            std::scoped_lock lk(s_censusMx);
            const auto it = s_censusSlot.find(CensusKey(id, 11));
            *a_known = it != s_censusSlot.end() && it->second != nullptr;
            if (*a_known)
                if (const auto h = s_censusHolders.find(it->second); h != s_censusHolders.end())
                    for (const auto& [oid, oname] : h->second)
                        if (oid != id) others.emplace_back(oid, oname);
        }
        std::string t;
        for (const auto& [oid, oname] : others) {
            auto* o = RE::TESForm::LookupByID<RE::Actor>(oid);
            if (!o || !o->Get3D()) continue;
            t += fmt::format("{}{:08X} '{}'", t.empty() ? "" : ", ", oid, oname);
        }
        return t;
    }

    static const PelvisFollowRule::Row* PfRowAt(const CapsuleDescriptor::FamilyDesc* fd, int i)
    {
        static const PelvisFollowRule::Row* s_idx[CapsuleDescriptor::kFamilyCount][kMaxListChildren]{};
        static bool                         s_built[CapsuleDescriptor::kFamilyCount]{};
        const int f = static_cast<int>(fd->id);
        if (f < 0 || f >= CapsuleDescriptor::kFamilyCount || i < 0 || i >= kMaxListChildren) return nullptr;
        if (!s_built[f]) {
            const PelvisFollowRule::FamilyRows* rows = PelvisFollowRule::FamilyOf(fd->id);
            const CapsuleDescriptor::SlotDesc&  sd   = fd->slots[11];
            for (int c = 0; c < kMaxListChildren && sd.children && c < static_cast<int>(sd.count); ++c)
                s_idx[f][c] = PelvisFollowRule::RowOf(rows, sd.children[c].role);
            s_built[f] = true;
        }
        return s_idx[f][i];
    }

    bool PelvisFollowAny() { return s_pfN.load(std::memory_order_relaxed) != 0; }
    bool PelvisFollowHas(std::uint32_t actorId)
    {
        if (s_pfN.load(std::memory_order_relaxed) == 0) return false;
        std::scoped_lock lk(s_pfMx);
        return s_pf.find(actorId) != s_pf.end();
    }

    void PelvisFollowApply(RE::Actor* actor, const PelvisFollowIn* in, PelvisFollowOut& out)
    {
        namespace PF = PelvisFollowRule;
        out = PelvisFollowOut{};
        if (!actor) return;
        const std::uint32_t id   = actor->GetFormID();
        const bool          undo = !in || in->mode == PF::kOff;
        RE::hkpListShape*   list = (!undo && in->com) ? PfListOnNode(in->com) : GetNodeListShape(actor, kSlotNode[11]);

        int share = -1;
        if (!undo && list) {
            bool known = true;
            {
                std::scoped_lock lk(s_pfMx);
                const auto it = s_pf.find(id);
                known = it != s_pf.end() && it->second.list == list && it->second.share >= 0;
            }
            if (!known) {
                bool              noted = false;
                const std::string with  = PfComSharedWith(id, &noted);
                share = !with.empty() ? 2 : (noted ? 0 : (ObjectHold::PrivateShapesLevel() >= 1 ? 1 : 3));
            }
        }
        bool wrote = false;
        {
            std::scoped_lock lk(s_pfMx);
            auto it = s_pf.find(id);
            auto giveBack = [&](PfRec& r) {
                if (!list || list != r.list) return;
                const int n = (std::min)(static_cast<int>(list->childInfo.size()), r.n);
                for (int i = 0; i < n; ++i) {
                    if (!r.held[i]) continue;
                    const RE::hkpShape* ch = list->childInfo[i].shape;
                    if (!ch || ch != r.ch[i].cap || ch->type != RE::hkpShapeType::kCapsule) continue;
                    auto* cap = const_cast<RE::hkpCapsuleShape*>(static_cast<const RE::hkpCapsuleShape*>(ch));
                    alignas(16) float va[4], vb[4];
                    _mm_store_ps(va, cap->vertexA.quad);
                    _mm_store_ps(vb, cap->vertexB.quad);
                    const float L[6] = { va[0], va[1], va[2], vb[0], vb[1], vb[2] };
                    if (std::memcmp(L, r.ch[i].T, sizeof L) != 0) continue;
                    if (std::memcmp(L, r.ch[i].U, sizeof L) == 0) continue;
                    const float* U = r.ch[i].U;
                    cap->vertexA.quad = _mm_set_ps(va[3], U[2], U[1], U[0]);
                    cap->vertexB.quad = _mm_set_ps(vb[3], U[5], U[4], U[3]);
                    ++out.moved;
                    wrote = true;
                }
            };
            if (undo) {
                if (it == s_pf.end()) return;
                giveBack(it->second);
                s_pf.erase(it);
                s_pfN.store(static_cast<int>(s_pf.size()), std::memory_order_relaxed);
                if (wrote) RepatchListAabb(list);
            } else {
                const CapsuleDescriptor::FamilyDesc* fd = in->fd;
                const std::int32_t n = list ? list->childInfo.size() : 0;
                if (!list) out.why = "no COM list on her";
                else if (n < 1 || n > kMaxListChildren || !fd || !fd->slots[11].children || static_cast<std::int32_t>(fd->slots[11].count) != n)
                    out.why = "her COM list's live child count is not her family's";
                PfRec* r = nullptr;
                if (!out.why) {
                    if (it == s_pf.end()) {
                        it = s_pf.emplace(id, PfRec{}).first;
                        s_pfN.store(static_cast<int>(s_pf.size()), std::memory_order_relaxed);
                    }
                    r = &it->second;
                    if (r->list != list) {
                        *r      = PfRec{};
                        r->list = list;
                        r->n    = static_cast<int>(n);
                    }
                    if (share >= 0) r->share = share;
                    if (r->share >= 2) out.why = r->share == 2 ? "her COM list is SHARED with another loaded NPC (a turn would move theirs: last driven wins) - refused"
                                                               : "privateShapes 0 and no shape census note of her COM list (her shapes may be a key-mate's) - refused";
                }
                if (out.why) {
                    if (it != s_pf.end()) {
                        giveBack(it->second);
                        if (wrote) RepatchListAabb(list);
                        s_pf.erase(it);
                        s_pfN.store(static_cast<int>(s_pf.size()), std::memory_order_relaxed);
                    }
                } else {
                    PF::Turn tu;
                    std::memcpy(tu.R, in->R, sizeof tu.R);
                    std::memcpy(tu.O, in->O, sizeof tu.O);
                    tu.deg = in->deg;
                    out.n = static_cast<int>(n);
                    for (std::int32_t i = 0; i < n; ++i) {
                        const RE::hkpShape* ch = list->childInfo[i].shape;
                        if (!ch || ch->type != RE::hkpShapeType::kCapsule) continue;
                        const CapsuleDescriptor::ChildDesc& cd = fd->slots[11].children[i];
                        if (cd.role == CapsuleDescriptor::Role::None || cd.role == CapsuleDescriptor::Role::Pad) continue;
                        const PF::Row* row = PfRowAt(fd, static_cast<int>(i));
                        if (!row) { out.why = "a COM role of hers has no share row - fail closed"; break; }
                        auto* cap = const_cast<RE::hkpCapsuleShape*>(static_cast<const RE::hkpCapsuleShape*>(ch));
                        alignas(16) float va[4], vb[4];
                        _mm_store_ps(va, cap->vertexA.quad);
                        _mm_store_ps(vb, cap->vertexB.quad);
                        const float L[6] = { va[0], va[1], va[2], vb[0], vb[1], vb[2] };
                        PfChild&    c    = r->ch[i];
                        const bool  mine = r->held[i] && c.cap == cap && std::memcmp(L, c.T, sizeof L) == 0;
                        float       Uh[6];
                        std::memcpy(Uh, mine ? c.U : L, sizeof Uh);
                        const float wA = PF::ShareOf(in->mode, *row, false), wB = PF::ShareOf(in->mode, *row, true);
                        float u[6];
                        for (int k = 0; k < 6; ++k) u[k] = Uh[k] * kHavokToSkyrim;
                        float t[6], Th[6];
                        if (PF::CarryCapsule(tu, wA, wB, u, u + 3, t, t + 3)) {
                            for (int k = 0; k < 6; ++k) Th[k] = t[k] * kSkyrimToHavok;
                            for (int k = 0; k < 6; ++k) out.maxU = (std::max)(out.maxU, std::fabs(t[k] - u[k]));
                        } else {
                            std::memcpy(Th, Uh, sizeof Th);
                            ++out.refused;
                        }
                        if (wA > 0.f || wB > 0.f) ++out.caps;
                        if (std::memcmp(Th, L, sizeof L) != 0) {
                            cap->vertexA.quad = _mm_set_ps(va[3], Th[2], Th[1], Th[0]);
                            cap->vertexB.quad = _mm_set_ps(vb[3], Th[5], Th[4], Th[3]);
                            ++out.moved;
                            wrote = true;
                        }
                        c.cap = cap;
                        std::memcpy(c.U, Uh, sizeof c.U);
                        std::memcpy(c.T, Th, sizeof c.T);
                        r->held[i] = true;
                    }
                    if (out.why) {
                        giveBack(*r);
                        s_pf.erase(it);
                        s_pfN.store(static_cast<int>(s_pf.size()), std::memory_order_relaxed);
                        r = nullptr;
                    }
                    if (wrote) RepatchListAabb(list);
                    if (r) {
                        r->on    = true;
                        r->mode  = in->mode;
                        std::memcpy(r->R, in->R, sizeof r->R);
                        std::memcpy(r->O, in->O, sizeof r->O);
                        r->root  = in->root;
                        r->root2 = in->root2;
                        r->epoch = in->epoch;
                        r->com   = in->com;
                        r->src   = in->src;
                        out.wcRows = r->wcRows;
                    }
                }
            }
        }
        if (wrote) PfInvalidateBvd(actor, (!undo && in->com) ? in->com : FindBodyNode(actor, kSlotNode[11]));
    }

    static void HoodGiveBack()
    {
        if (s_hoodN.load(std::memory_order_relaxed) == 0) return;
        std::vector<std::pair<std::uint32_t, HoodRec>> all;
        {
            std::scoped_lock lk(s_hoodMx);
            all.assign(s_hood.begin(), s_hood.end());
        }
        for (const auto& [id, h] : all) {
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(id);
            if (!actor || !actor->Get3D()) continue;
            if (PelvisFollowHas(id)) {
                PelvisFollowOut o;
                PelvisFollowApply(actor, nullptr, o);
            }
            auto* list = GetNodeListShape(actor, kSlotNode[11]);
            if (!list || h.child < 0 || h.child >= static_cast<int>(list->childInfo.size())) continue;
            const RE::hkpShape* ch = list->childInfo[h.child].shape;
            if (!ch || ch->type != RE::hkpShapeType::kCapsule) continue;
            auto* cap = const_cast<RE::hkpCapsuleShape*>(static_cast<const RE::hkpCapsuleShape*>(ch));
            alignas(16) float va[4], vb[4];
            _mm_store_ps(va, cap->vertexA.quad);
            _mm_store_ps(vb, cap->vertexB.quad);
            const float live[6] = { va[0] * kHavokToSkyrim, va[1] * kHavokToSkyrim, va[2] * kHavokToSkyrim, vb[0] * kHavokToSkyrim, vb[1] * kHavokToSkyrim, vb[2] * kHavokToSkyrim };
            if (!PelvisFollowRule::HeldIsMine(live, h.put, PelvisFollowRule::kHeldTolU)) continue;
            WriteCapsule(cap, h.home, h.home + 3, cap->radius * kHavokToSkyrim);
            if (const auto bb = s_bakedBase.find(cap); bb != s_bakedBase.end()) std::memcpy(bb->second.last, h.home, sizeof h.home);
            RepatchListAabb(list);
            const bool  bvd = InvalidateSlotBvd(actor, 11);
            const char* nm  = actor->GetDisplayFullName();
            logger::info("HPELV HOOD BACK {:08X} '{}': (B110) a load begins - her 'Clitoral Hood' capsule stands at its own place again | child-AABB cache {}", id, nm ? nm : "", bvd ? "refreshed" : "not refreshed (no world)");
        }
    }

    bool PelvisFollowUnturn(std::uint32_t actorId, int child, const float a[3], const float b[3], float aOut[3], float bOut[3])
    {
        if (s_pfN.load(std::memory_order_relaxed) == 0) return false;
        constexpr float kToU = 1.f / kSkyrimToHavok;
        std::scoped_lock lk(s_pfMx);
        const auto it = s_pf.find(actorId);
        if (it == s_pf.end() || child < 0 || child >= it->second.n || !it->second.held[child]) return false;
        const PfChild& c = it->second.ch[child];
        float wrote[6], live[6] = { a[0], a[1], a[2], b[0], b[1], b[2] };
        for (int k = 0; k < 6; ++k) wrote[k] = c.T[k] * kToU;
        if (!PelvisFollowRule::HeldIsMine(live, wrote, PelvisFollowRule::kHeldTolU)) return false;
        for (int k = 0; k < 3; ++k) {
            aOut[k] = c.U[k] * kToU;
            bOut[k] = c.U[3 + k] * kToU;
        }
        return true;
    }

    bool PelvisFollowPartTurn(RE::Actor* actor, float R[9], float O[3])
    {
        if (!actor || s_pfN.load(std::memory_order_relaxed) == 0) return false;
        const std::uint32_t id   = actor->GetFormID();
        const void*         root = actor->Get3D();
        const std::uint64_t ep   = PpbEpoch::Peek(id, root);
        std::scoped_lock lk(s_pfMx);
        const auto it = s_pf.find(id);
        if (it == s_pf.end() || !it->second.on || !root || it->second.root != root || it->second.epoch != ep) return false;
        std::memcpy(R, it->second.R, sizeof it->second.R);
        std::memcpy(O, it->second.O, sizeof it->second.O);
        return true;
    }

    bool PelvisFollowWc(std::uint32_t actorId, const void* a_root3D, int a_rows, float Rw[9], float tw[3])
    {
        if (!a_root3D || s_pfN.load(std::memory_order_relaxed) == 0) return false;
        const std::uint64_t ep = PpbEpoch::Peek(actorId, a_root3D);
        std::scoped_lock lk(s_pfMx);
        const auto it = s_pf.find(actorId);
        if (it == s_pf.end()) return false;
        PfRec& r = it->second;
        if (!r.on || !r.com || !r.src || (r.root != a_root3D && r.root2 != a_root3D) || r.epoch != ep) return false;
        const RE::NiTransform& C = r.com->world;
        const RE::NiTransform& S = r.src->world;
        float Rc[9], Rs[9], Rrel[9];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                Rc[i * 3 + j] = C.rotate.entry[i][j];
                Rs[i * 3 + j] = S.rotate.entry[i][j];
            }
        if (!PelvisFollowRule::RelTurn(Rc, Rs, Rrel)) return false;
        const float c[3] = { C.translate.x, C.translate.y, C.translate.z };
        PelvisFollowRule::WorldMotion(Rc, Rs, c, Rw, tw);
        for (int k = 0; k < 9; ++k)
            if (!std::isfinite(Rw[k])) return false;
        if (!std::isfinite(tw[0]) || !std::isfinite(tw[1]) || !std::isfinite(tw[2])) return false;
        r.wcRows = a_rows;
        return true;
    }

    static const BodyFollowRule::Row* BfRowAt(const CapsuleDescriptor::FamilyDesc* fd, int li, int i)
    {
        static const BodyFollowRule::Row* s_idx[CapsuleDescriptor::kFamilyCount][kBfLists][kMaxListChildren]{};
        static bool                       s_built[CapsuleDescriptor::kFamilyCount]{};
        const int f = static_cast<int>(fd->id);
        if (f < 0 || f >= CapsuleDescriptor::kFamilyCount || li < 0 || li >= kBfLists || i < 0 || i >= kMaxListChildren) return nullptr;
        if (!s_built[f]) {
            const BodyFollowRule::FamilyRows* rows = BodyFollowRule::FamilyOf(fd->id);
            for (int l = 0; l < kBfLists; ++l) {
                const CapsuleDescriptor::SlotDesc& sd = kBfLeft[l] ? fd->slotsL[kBfSlot[l]] : fd->slots[kBfSlot[l]];
                for (int c = 0; c < kMaxListChildren && sd.children && c < static_cast<int>(sd.count); ++c) {
                    const BodyFollowRule::Row* r = BodyFollowRule::RowOf(rows, sd.children[c].role);
                    s_idx[f][l][c] = (r && r->slot == kBfSlot[l] && r->left == kBfLeft[l]) ? r : nullptr;
                }
            }
            s_built[f] = true;
        }
        return s_idx[f][li][i];
    }

    static std::string BfSharedWith(std::uint32_t id, int slot, bool* a_known)
    {
        std::vector<std::pair<std::uint32_t, std::string>> others;
        {
            std::scoped_lock lk(s_censusMx);
            const auto it = s_censusSlot.find(CensusKey(id, slot));
            *a_known = it != s_censusSlot.end() && it->second != nullptr;
            if (*a_known)
                if (const auto h = s_censusHolders.find(it->second); h != s_censusHolders.end())
                    for (const auto& [oid, oname] : h->second)
                        if (oid != id) others.emplace_back(oid, oname);
        }
        std::string t;
        for (const auto& [oid, oname] : others) {
            auto* o = RE::TESForm::LookupByID<RE::Actor>(oid);
            if (!o || !o->Get3D()) continue;
            t += fmt::format("{}{:08X} '{}'", t.empty() ? "" : ", ", oid, oname);
        }
        return t;
    }

    bool BodyFollowAny() { return s_bfN.load(std::memory_order_relaxed) != 0; }
    bool BodyFollowHas(std::uint32_t actorId)
    {
        if (s_bfN.load(std::memory_order_relaxed) == 0) return false;
        std::scoped_lock lk(s_bfMx);
        return s_bf.find(actorId) != s_bf.end();
    }

    void BodyFollowApply(RE::Actor* actor, const BodyFollowIn* in, BodyFollowOut& out)
    {
        namespace BF = BodyFollowRule;
        out = BodyFollowOut{};
        if (!actor) return;
        const std::uint32_t id = actor->GetFormID();
        RE::hkpListShape*   lists[kBfLists]{};
        RE::NiAVObject*     nodes[kBfLists]{};
        int                 share[kBfLists] = { -1, -1, -1, -1, -1, -1 };
        bool                held[kBfLists]{};
        {
            std::scoped_lock lk(s_bfMx);
            const auto it = s_bf.find(id);
            for (int l = 0; l < kBfLists; ++l) held[l] = it != s_bf.end() && it->second.L[l].list != nullptr;
        }
        for (int l = 0; l < kBfLists; ++l) {
            const bool on = in && in->on[l];
            if (on && in->node[l]) {
                nodes[l] = in->node[l];
                lists[l] = PfListOnNode(in->node[l]);
            } else if (held[l]) {
                nodes[l] = FindBodyNode(actor, kBfLeft[l] ? kSlotNodeL[kBfSlot[l]] : kSlotNode[kBfSlot[l]]);
                lists[l] = GetNodeListShape(actor, kBfLeft[l] ? kSlotNodeL[kBfSlot[l]] : kSlotNode[kBfSlot[l]]);
            }
        }

        if (in) {
            bool known[kBfLists] = { true, true, true, true, true, true };
            {
                std::scoped_lock lk(s_bfMx);
                const auto it = s_bf.find(id);
                for (int l = 0; l < kBfLists; ++l)
                    known[l] = !in->on[l] || !lists[l] || (it != s_bf.end() && it->second.L[l].list == lists[l] && it->second.L[l].share >= 0);
            }
            for (int l = 0; l < kBfLists; ++l) {
                if (known[l]) continue;
                bool              noted = false;
                const std::string with  = BfSharedWith(id, kBfSlot[l], &noted);
                share[l] = !with.empty() ? 2 : (noted ? 0 : (ObjectHold::PrivateShapesLevel() >= 1 ? 1 : 3));
            }
        }
        bool wrote[kBfLists]{};
        {
            std::scoped_lock lk(s_bfMx);
            auto it = s_bf.find(id);
            auto giveBack = [&](BfList& r, int l) {
                RE::hkpListShape* list = lists[l];
                if (!list || list != r.list) return;
                const int n = (std::min)(static_cast<int>(list->childInfo.size()), r.n);
                for (int i = 0; i < n; ++i) {
                    if (!r.held[i]) continue;
                    const RE::hkpShape* ch = list->childInfo[i].shape;
                    if (!ch || ch != r.ch[i].cap || ch->type != RE::hkpShapeType::kCapsule) continue;
                    auto* cap = const_cast<RE::hkpCapsuleShape*>(static_cast<const RE::hkpCapsuleShape*>(ch));
                    alignas(16) float va[4], vb[4];
                    _mm_store_ps(va, cap->vertexA.quad);
                    _mm_store_ps(vb, cap->vertexB.quad);
                    const float L6[6] = { va[0], va[1], va[2], vb[0], vb[1], vb[2] };
                    if (std::memcmp(L6, r.ch[i].T, sizeof L6) != 0) continue;
                    if (std::memcmp(L6, r.ch[i].U, sizeof L6) == 0) continue;
                    const float* U = r.ch[i].U;
                    cap->vertexA.quad = _mm_set_ps(va[3], U[2], U[1], U[0]);
                    cap->vertexB.quad = _mm_set_ps(vb[3], U[5], U[4], U[3]);
                    ++out.moved[l];
                    wrote[l] = true;
                }
            };
            if (!in) {
                if (it == s_bf.end()) return;
                for (int l = 0; l < kBfLists; ++l) {
                    giveBack(it->second.L[l], l);
                    if (wrote[l]) RepatchListAabb(lists[l]);
                }
                s_bf.erase(it);
                s_bfN.store(static_cast<int>(s_bf.size()), std::memory_order_relaxed);
            } else {
                if (it == s_bf.end()) {
                    it = s_bf.emplace(id, BfRec{}).first;
                    s_bfN.store(static_cast<int>(s_bf.size()), std::memory_order_relaxed);
                }
                BfRec& rec = it->second;
                const CapsuleDescriptor::FamilyDesc* fd = in->fd;
                for (int l = 0; l < kBfLists; ++l) {
                    BfList& r = rec.L[l];
                    RE::hkpListShape* list = lists[l];
                    if (!in->on[l]) {
                        giveBack(r, l);
                        if (wrote[l]) RepatchListAabb(list);
                        r = BfList{};
                        continue;
                    }
                    if (in->keep[l]) continue;
                    const CapsuleDescriptor::SlotDesc* sd = fd ? &(kBfLeft[l] ? fd->slotsL[kBfSlot[l]] : fd->slots[kBfSlot[l]]) : nullptr;
                    const std::int32_t n = list ? list->childInfo.size() : 0;
                    if (!list) out.why[l] = "no list on that body";
                    else if (n < 1 || n > kMaxListChildren || !sd || !sd->children || static_cast<std::int32_t>(sd->count) != n)
                        out.why[l] = "that list's live child count is not her family's";
                    if (!out.why[l]) {
                        if (r.list != list) {
                            r      = BfList{};
                            r.list = list;
                            r.n    = static_cast<int>(n);
                        }
                        if (share[l] >= 0) r.share = share[l];
                        if (r.share >= 2) out.why[l] = r.share == 2 ? "that list is SHARED with another loaded NPC (a follow would move theirs: last driven wins) - refused"
                                                                    : "privateShapes 0 and no shape census note of that list (her shapes may be a key-mate's) - refused";
                    }
                    if (out.why[l]) {
                        giveBack(r, l);
                        if (wrote[l]) RepatchListAabb(list);
                        r = BfList{};
                        continue;
                    }
                    BF::Aff B[BF::kSrcCount];
                    bool    have[BF::kSrcCount]{};
                    for (int s = 0; s < BF::kSrcCount; ++s) {
                        have[s] = in->have[l][s];
                        std::memcpy(B[s].R, in->B[l][s], sizeof B[s].R);
                        std::memcpy(B[s].t, in->B[l][s] + 9, sizeof B[s].t);
                    }
                    std::memcpy(r.mB, in->B[l], sizeof r.mB);
                    std::memcpy(r.mHave, in->have[l], sizeof r.mHave);
                    r.motionOk = true;
                    out.n[l] = static_cast<int>(n);
                    for (std::int32_t i = 0; i < n; ++i) {
                        const BF::Row* row = BfRowAt(fd, l, static_cast<int>(i));
                        if (!row) continue;
                        const RE::hkpShape* ch = list->childInfo[i].shape;
                        if (!ch || ch->type != RE::hkpShapeType::kCapsule) continue;
                        auto* cap = const_cast<RE::hkpCapsuleShape*>(static_cast<const RE::hkpCapsuleShape*>(ch));
                        alignas(16) float va[4], vb[4];
                        _mm_store_ps(va, cap->vertexA.quad);
                        _mm_store_ps(vb, cap->vertexB.quad);
                        const float L6[6] = { va[0], va[1], va[2], vb[0], vb[1], vb[2] };
                        PfChild&    c     = r.ch[i];
                        const bool  mine  = r.held[i] && c.cap == cap && std::memcmp(L6, c.T, sizeof L6) == 0;
                        float       Uh[6];
                        std::memcpy(Uh, mine ? c.U : L6, sizeof Uh);
                        float u[6];
                        for (int k = 0; k < 6; ++k) u[k] = Uh[k] * kHavokToSkyrim;
                        float t[6], Th[6];
                        if (BF::CarryCapsule(*row, B, have, u, u + 3, t, t + 3)) {
                            for (int k = 0; k < 6; ++k) Th[k] = t[k] * kSkyrimToHavok;
                            for (int k = 0; k < 6; ++k) out.maxU[l] = (std::max)(out.maxU[l], std::fabs(t[k] - u[k]));
                        } else {
                            std::memcpy(Th, Uh, sizeof Th);
                            ++out.refused[l];
                        }
                        if (BF::Moves(*row)) ++out.caps[l];
                        if (std::memcmp(Th, L6, sizeof L6) != 0) {
                            cap->vertexA.quad = _mm_set_ps(va[3], Th[2], Th[1], Th[0]);
                            cap->vertexB.quad = _mm_set_ps(vb[3], Th[5], Th[4], Th[3]);
                            ++out.moved[l];
                            wrote[l] = true;
                        }
                        c.cap = cap;
                        std::memcpy(c.U, Uh, sizeof c.U);
                        std::memcpy(c.T, Th, sizeof c.T);
                        r.held[i] = true;
                    }
                    if (wrote[l]) RepatchListAabb(list);
                }
                bool anyHeld = false;
                for (int l = 0; l < kBfLists; ++l) anyHeld = anyHeld || rec.L[l].list != nullptr;
                if (!anyHeld) {
                    s_bf.erase(it);
                    s_bfN.store(static_cast<int>(s_bf.size()), std::memory_order_relaxed);
                }
            }
        }
        for (int l = 0; l < kBfLists; ++l)
            if (wrote[l]) PfInvalidateBvd(actor, nodes[l]);
    }

    bool BodyFollowUnturn(std::uint32_t actorId, int slot, bool left, int child, const float a[3], const float b[3], float aOut[3], float bOut[3])
    {
        if (s_bfN.load(std::memory_order_relaxed) == 0) return false;
        const int li = BfListOf(slot, left);
        if (li < 0) return false;
        constexpr float kToU = 1.f / kSkyrimToHavok;
        std::scoped_lock lk(s_bfMx);
        const auto it = s_bf.find(actorId);
        if (it == s_bf.end()) return false;
        const BfList& l = it->second.L[li];
        if (child < 0 || child >= l.n || !l.held[child]) return false;
        const PfChild& c = l.ch[child];
        float wrote[6], live[6] = { a[0], a[1], a[2], b[0], b[1], b[2] };
        for (int k = 0; k < 6; ++k) wrote[k] = c.T[k] * kToU;
        if (!BodyFollowRule::HeldIsMine(live, wrote, BodyFollowRule::kHeldTolU)) return false;
        for (int k = 0; k < 3; ++k) {
            aOut[k] = c.U[k] * kToU;
            bOut[k] = c.U[3 + k] * kToU;
        }
        return true;
    }

    bool BodyFollowMotion(std::uint32_t actorId, int list, float B[kBodyFollowSrc][12], bool have[kBodyFollowSrc])
    {
        if (s_bfN.load(std::memory_order_relaxed) == 0 || list < 0 || list >= kBfLists) return false;
        std::scoped_lock lk(s_bfMx);
        const auto it = s_bf.find(actorId);
        if (it == s_bf.end()) return false;
        const BfList& l = it->second.L[list];
        if (!l.list || !l.motionOk) return false;
        std::memcpy(B, l.mB, sizeof l.mB);
        std::memcpy(have, l.mHave, sizeof l.mHave);
        return true;
    }

    void CapFixApply(RE::Actor* actor, RE::hkaRagdollInstance* rag)
    {

        struct MirrorRagScope {
            explicit MirrorRagScope(RE::hkaRagdollInstance* r) { t_mirrorRag = r; }
            ~MirrorRagScope() { t_mirrorRag = nullptr; }
        } mirrorRagScope(rag);
        const unsigned gen = ObjectHold::CapFixGen();
        if (gen == 0 || !actor) return;                       // never armed this session

        // ── BAKE GATE: only actors carrying OUR female bake (list-shape COM) get their Havok bodies
        // touched. Stock skeletons (male, undead, custom-skeleton female) are LEFT ENTIRELY ALONE — this
        // is the fix for males/skeletons getting female-calibrated re-scale + capsule shrink. A null COM
        // (3D mid-load) returns false without caching, so we simply retry next tick.
        if (!ActorCarriesBake(actor)) return;

        // Runs EVERY driven frame, BEFORE the rebuild/latch early-return below — the scene gate is
        // a live state that has to track excitement rising and decaying, not a one-shot dressing
        // step. It self-throttles to ~2 Hz internally.
        ForceKeyframeGate(actor, actor->GetFormID());   // knob-gated, edge-triggered
        SceneCollisionGate(actor, actor->GetFormID());

        if (DressGate::Tick(actor)) DressGateRedress(actor, actor->GetFormID(), gen);
        HoodTick(actor, actor->GetFormID(), gen);

        BraceTick(actor, actor->GetFormID());
        // PushWalk v3: refresh the per-slot displacement vectors (the measured push direction).
        PushDisplacementTick(actor, actor->GetFormID());

        // The 6 mirror-targeted L twins ride the identity probe too (indices 12..17), so an
        // AI-warp/teleport ragdoll rebuild re-applies the LEFT side with everything else.
        static constexpr const char* kProbeNodeL[6] = {
            "NPC L Hand [LHnd]", "NPC L Forearm [LLar]", "NPC L UpperArm [LUar]",
            "NPC L Thigh [LThg]", "NPC L Calf [LClf]", "NPC L Foot [Lft ]" };

        // Per-actor guard: skip while the gen is unchanged AND the bodies are the same physics objects we
        // last dressed. An AI-warp/teleport REBUILDS the ragdoll (factory shapes, same gen) — the 1 Hz
        // identity probe catches that and re-applies everything automatically (the teleport self-heal).
        const std::uint32_t id = actor->GetFormID();
        auto& ap = s_applied[id];
        if (ap.gen == gen) {
            const auto now = std::chrono::steady_clock::now();

            if (now - ap.lastProbe < std::chrono::milliseconds(1000 + (int)(id % 331)) && !(ap.filesWait && DiskFilesLanded(ap))) return;
            ap.filesWait = false;
            ap.lastProbe = now;
            ++ap.probeTicks;
            DiskJobsTake();
            DressGate::NoteProbe(id);

            const bool attached = ObjectHold::ActorRagdollAttached(actor);
            if (!attached) { ap.wasAttached = false; ap.attachedTicks = 0; }
            else {
                ++ap.attachedTicks;
                if (!ap.wasAttached) {
                    ap.wasAttached = true;
                    ap.ratioN = 0; ap.effScale = 0.f;   // clean re-measure
                    logger::info("CapFix {:08X} stood up -> re-measuring effScale (furniture gate)", id);
                }
                // CTD HARDENING (2026-07-18 crash: PPB.dll in-stack at 00013485's stand-up tick,
                // engine AV reading a stale float): the ragdoll is mid-re-attach on the stand-up
                // tick — never probe or apply on it. One settled tick (~1s) before touching her.
                if (ap.attachedTicks < 2) {
                    DiskFilesAhead(actor, id);
                    return;
                }
            }
            // Sculpt-gated (review 2026-07-17 MEDIUM) + attachment-gated (2026-07-18): the auto-
            // fitter never runs on a loosened (seated) or mid-re-attach ragdoll, and during a
            // sculpt session it must not touch non-target skeletons.
            if (attached && ObjectHold::CapAutoFitEnabled() && KnobsReachActor(actor)) CapAutoFitArms(actor, id);
            auto* root3d = actor->Get3D();
            const float rootScale = root3d ? root3d->world.scale : 1.f;
            // ── SCALE-DRIFT EDGE (Report 17A-24/34): a live SetScale (follower frameworks,
            // console) grows the nodes with NO ragdoll rebuild — the closed window would
            // never notice. >1% drift from the latch-time root scale re-opens the window
            // exactly like the stand-up edge (s_effScale serves the old value meanwhile).
            if (ap.effScale > 0.f && ap.scaleAtLatch > 0.f && rootScale > 0.05f && rootScale < 20.f &&
                std::fabs(rootScale / ap.scaleAtLatch - 1.f) > 0.01f) {
                ap.ratioN = 0; ap.effScale = 0.f;
                logger::info("CapFix {:08X} root scale drift {:.3f} -> {:.3f} — re-measuring effScale",
                             id, ap.scaleAtLatch, rootScale);
            }

            const std::uint32_t refId = static_cast<std::uint32_t>(static_cast<std::int64_t>(ObjectHold::MeasuredScaleRefId()));
            const bool isRef = (refId != 0 && id == refId);
            // ★ refCapNow (2026-07-14): DETERMINISTIC one-shot reference read — bypasses the attached-gate
            // and the 10-sample wait entirely. Flip refCapNow>0.5 in the tuning file while standing next to
            // the reference actor (Lydia); this reads her COM/head/calf nodes NOW and logs + bakes the
            // scale-1 spans, even when the normal sampler stalls (follower AI-disabled reads "not attached").
            // Hardcode the logged numbers into g_refHeadSpan/g_refCalfSpan for the ship build, then set it back.
            if (ObjectHold::MeasuredScaleEnabled() && isRef && ObjectHold::RefCapNow() && rootScale > 0.05f && rootScale < 20.f) {
                float rc[3], rh[3], rk[3];
                if (GetNodePos(actor, "NPC COM [COM ]", rc) && GetNodePos(actor, "NPC Head [Head]", rh) &&
                    GetNodePos(actor, "NPC L Calf [LClf]", rk)) {
                    auto dd = [](const float a[3], const float b[3]) {
                        const float x=a[0]-b[0], y=a[1]-b[1], z=a[2]-b[2]; return std::sqrt(x*x + y*y + z*z);
                    };
                    g_refHeadSpan = dd(rc, rh) / rootScale;
                    g_refCalfSpan = dd(rc, rk) / rootScale;
                    logger::info("CapFix {:08X} ★ REFERENCE (refCapNow) headSpan={:.3f} calfSpan={:.3f} @scale1 "
                                 "-- HARDCODE THESE into g_refHeadSpan/g_refCalfSpan", id, g_refHeadSpan, g_refCalfSpan);
                }
            }
            if (ObjectHold::MeasuredScaleEnabled() && attached && ap.attachedTicks >= 2 && ap.effScale <= 0.f && ap.ratioN < 10) {
                float com[3], hN[3], cN[3];
                if (rootScale > 0.05f && rootScale < 20.f &&
                    GetNodePos(actor, "NPC COM [COM ]", com) &&
                    GetNodePos(actor, "NPC Head [Head]", hN) &&
                    GetNodePos(actor, "NPC L Calf [LClf]", cN)) {
                    auto d = [](const float a[3], const float b[3]) {
                        const float x=a[0]-b[0], y=a[1]-b[1], z=a[2]-b[2];
                        return std::sqrt(x*x + y*y + z*z);
                    };
                    const float headSpan = d(com, hN), calfSpan = d(com, cN);
                    if (headSpan > 20.f && calfSpan > 20.f) {        // sane pose spans only
                        // DRIFT-DURING-SAMPLING guard (17A-31): a SetScale mid-collection would blend
                        // two scales into one median. Stamp the scale at sample 0; if it drifts >1%
                        // before the 10th sample, throw the buffer away and restart cleanly.
                        if (ap.ratioN == 0) {
                            ap.sampleScale0 = rootScale;
                        } else if (std::fabs(rootScale / ap.sampleScale0 - 1.f) > 0.01f) {
                            ap.ratioN = 0;
                            ap.sampleScale0 = rootScale;
                        }
                        ap.headSamples[ap.ratioN] = headSpan;
                        ap.calfSamples[ap.ratioN] = calfSpan;
                        ++ap.ratioN;
                    }
                }
            }
            // LATCH at 10 samples. The trueScale latch is THROTTLED so a heavy-population area
            // can't fire 100 resizes at once; the reference capture and the wait-for-reference
            // path are not throttled.
            if (ObjectHold::MeasuredScaleEnabled() && attached && ap.effScale <= 0.f && ap.ratioN >= 10) {
                auto median = [](const float* s){ float t[10]; std::memcpy(t,s,sizeof t); std::sort(t,t+10); return 0.5f*(t[4]+t[5]); };
                const float medHead = median(ap.headSamples), medCalf = median(ap.calfSamples);
                if (isRef) {
                    // CAPTURE the reference (Lydia): her spacing normalized to scale 1 (÷ her scale).
                    const float refHead = medHead / rootScale, refCalf = medCalf / rootScale;
                    // PLAUSIBILITY BAND (17A-32): the reference is the single point of failure — every
                    // other NPC's trueScale divides by it. Refuse a reference measured in a broken pose
                    // (ragdolled/T-posed/warped) so one bad capture can't poison the whole population.
                    // Lydia's real spans are ~51.6/62.3u @scale1; accept a wide human band, else retry.
                    if (refHead < 30.f || refHead > 80.f || refCalf < 30.f || refCalf > 95.f) {
                        ap.ratioN = 0; ap.effScale = 0.f;            // implausible reference — re-measure
                        logger::warn("CapFix {:08X} REFERENCE rejected (implausible spans head={:.2f} calf={:.2f}) — re-measuring",
                                     id, refHead, refCalf);
                    } else {
                        // NEVER re-seed a BAKED constant per session (the old flaw: a live capture every
                        // launch silently redefined the scale-1 standard). Only seed if unbaked (<=1).
                        if (g_refHeadSpan <= 1.f || g_refCalfSpan <= 1.f) {
                            g_refHeadSpan = refHead;
                            g_refCalfSpan = refCalf;
                            logger::info("CapFix {:08X} MEASURED-SCALE REFERENCE seeded live (no baked constant): headSpan={:.2f} calfSpan={:.2f} @scale1",
                                         id, g_refHeadSpan, g_refCalfSpan);
                        } else {
                            logger::info("CapFix {:08X} reference actor measured (headSpan={:.2f} calfSpan={:.2f}) — baked constant kept ({:.2f}/{:.2f})",
                                         id, refHead, refCalf, g_refHeadSpan, g_refCalfSpan);
                        }
                        ap.effScale = 1.f;
                        ap.scaleAtLatch = rootScale;
                        s_effScale[id] = actor->GetScale();          // the master herself: never corrected
                    }
                } else if (g_refHeadSpan > 1.f && g_refCalfSpan > 1.f) {
                    static std::chrono::steady_clock::time_point s_lastLatch{};
                    const auto nowL = std::chrono::steady_clock::now();
                    if (nowL - s_lastLatch < std::chrono::milliseconds(120)) {
                        ap.ratioN = 8;   // over the per-120ms latch budget — retry the latch in ~2 probe ticks
                    } else {
                        s_lastLatch = nowL;
                        const float trueScale = 0.5f * (medHead / g_refHeadSpan + medCalf / g_refCalfSpan);
                        const float cur = CapScaleOf(actor);
                        if (trueScale > 0.3f && trueScale < 3.f) {
                            ap.effScale = trueScale;
                            ap.scaleAtLatch = rootScale;
                            // RAW true scale for the JOINT correction — latched regardless of the capsule
                            // buffer branch below (req 5: the joint code must not depend on the capsule
                            // resize decision). s_effScale may collapse to GetScale; s_trueScale never does.
                            s_trueScale[id] = trueScale;
                            if (std::fabs(trueScale - cur) < 0.02f) {   // ~2% buffer — no churn on noise
                                s_effScale[id] = cur;
                                logger::info("CapFix {:08X} MEASURED trueScale={:.4f} within buffer of {:.4f} — no correction", id, trueScale, cur);
                            } else {
                                s_effScale[id] = trueScale;
                                ap.gen = 0;                            // resize the Havok body at the true scale
                                logger::info("CapFix {:08X} MEASURED trueScale={:.4f} (was {:.4f}) -> resizing (engine scale off)", id, trueScale, cur);
                            }
                        } else {
                            ap.effScale = cur; s_effScale[id] = cur;   // implausible reading — leave as-is
                            ap.scaleAtLatch = rootScale;               // still arm the drift edge for this actor
                        }
                    }
                }
                // else: reference not captured yet (stand by Lydia first) — leave effScale 0, retry next tick.
            }
            // ── BODY SCALE latch (2026-07-14) — SEPARATE from the measured-scale block above; it does
            // NOT depend on effScale/the reference-anchored joint math, only on a settled body + morphs.
            // One-shot per NPC, cached. bodyScaleDump edge clears the whole cache so everyone re-latches.
            {
                static float s_lastBSDump = 0.f, s_lastMeshDump = 0.f, s_lastBoneTest = 0.f;
                // ── UV-KNOB AUTO RE-LATCH (2026-07-23): editing any landmark UV used to need a
                // manual bodyScaleDump bump — forgotten more than once, and stale landmarks look
                // exactly like fresh ones. Hash every live UV knob; any change re-latches everyone.
                static float s_lastUvHash = -1e30f;
                float uvHash = 0.f;
                for (int li = 0; li < kNumUvLandmarks; ++li)
                    uvHash += ObjectHold::LmUV(li, 0) * 3.1f + ObjectHold::LmUV(li, 1) * 7.7f;
                uvHash += ObjectHold::LmNoseUV(0) * 13.3f + ObjectHold::LmNoseUV(1) * 17.9f
                        + ObjectHold::LmChinUV(0) * 23.1f + ObjectHold::LmChinUV(1) * 29.7f;
                if (s_lastUvHash < -1e29f) s_lastUvHash = uvHash;          // first sweep: arm only
                else if (std::fabs(uvHash - s_lastUvHash) > 1e-5f) {
                    s_lastUvHash = uvHash;
                    s_regionRatio.clear();
                    s_lastFull.clear();
                    logger::info("UVLM landmark UV changed -> full re-latch");
                }

                static int s_lastSkinFirst = -1;
                const int skinFirstNow = ObjectHold::LmMeshSkinFirst() ? 1 : 0;
                if (s_lastSkinFirst < 0) s_lastSkinFirst = skinFirstNow;   // first sweep: arm only
                else if (skinFirstNow != s_lastSkinFirst) {
                    s_lastSkinFirst = skinFirstNow;
                    s_regionRatio.clear();
                    s_lastFull.clear();
                    logger::info("MESHSRC lmMeshSkinFirst -> {} ({} copy first) -> full re-latch",
                                 skinFirstNow, skinFirstNow ? "skin" : "render");
                }

                static int s_lastSheath = -1;
                const int sheathNow = ObjectHold::SheathFitLevel();
                if (s_lastSheath < 0) s_lastSheath = sheathNow;            // first sweep: arm only
                else if (sheathNow != s_lastSheath) {
                    const bool remeasure = (s_lastSheath == 0) || (s_lastSheath < 3 && sheathNow >= 3);
                    logger::info("SHEATHFIT sheathFit {} (was {}): {}{}", sheathNow, s_lastSheath, SheathLevelText(sheathNow),
                                 remeasure ? " - every NPC is measured again now (a full ReShape re-latch, as at a landmark UV edit)" : "");
                    s_lastSheath = sheathNow;
                    if (remeasure) {
                        s_regionRatio.clear();
                        s_lastFull.clear();
                    }
                }
                const float bsDump = ObjectHold::BodyScaleDump();
                const float mDump  = ObjectHold::MeshShapeDump();
                const float bTest  = ObjectHold::MeshBoneTest();      // toggling it re-latches everyone -> fires BONETEST
                if (bsDump != s_lastBSDump || mDump != s_lastMeshDump || bTest != s_lastBoneTest) {
                    s_lastBSDump = bsDump; s_lastMeshDump = mDump; s_lastBoneTest = bTest;
                    s_regionRatio.clear();      // everyone re-latches (and re-SAMPLES in mesh mode)
                    s_lastFull.clear();
                }
                // ── MALE-GEOMETRY MODE EDGE (2026-08-21 review fix): maleGeometry IS a snap
                // knob, but a snap change only bumps the generation, and a gen bump only
                // re-APPLIES geometry — the latch caller below runs solely while !rr.latched,
                // so a mode flip never re-MEASURED anyone. Both stale directions are real:
                // 1->2 kept a measured male record reshaping him during sculpt (capsules !=
                // knob x es); 2->1 kept the empty record, leaving FULL mode silently inert.
                // Erase MALE-stamped records only: females never see this edge (zero-regression
                // requirement), and erased males re-latch below + freshLatch re-dresses them,
                // same as the OBody drain.
                static float s_lastMaleGeo = -1.f;
                const float mgNow = (float)ObjectHold::MaleGeometryMode();
                if (s_lastMaleGeo < 0.f) s_lastMaleGeo = mgNow;         // first sweep: arm only
                else if (mgNow != s_lastMaleGeo) {
                    s_lastMaleGeo = mgNow;
                    std::size_t nErased = 0;
                    for (auto it = s_regionRatio.begin(); it != s_regionRatio.end();) {
                        if (it->second.male) { it = s_regionRatio.erase(it); ++nErased; }
                        else                 { ++it; }
                    }
                    for (auto it = s_lastFull.begin(); it != s_lastFull.end();) {
                        if (it->second.male) it = s_lastFull.erase(it);
                        else                 ++it;
                    }
                    // never a silent transition (ledger rule): one receipt line per flip
                    logger::info("MALEGEO mode -> {} : erased {} male BodyScale record(s) -> re-latch under the new mode",
                                 (int)mgNow, nErased);
                }

                static int s_lastKeepFull = -1;
                const int  keepFullNow    = ObjectHold::LmKeepFullReadLevel();
                if (s_lastKeepFull < 0) s_lastKeepFull = keepFullNow;   // first sweep: arm only
                else if (keepFullNow != s_lastKeepFull) {
                    logger::info("KEEPFULL lmKeepFullRead {} (was {}): {} -> full re-latch", keepFullNow, s_lastKeepFull,
                                 keepFullNow >= 2   ? "a dressed read keeps the last FULL read of a woman or a man"
                                 : keepFullNow == 1 ? "a dressed read keeps her last FULL read (women)"
                                                    : "a dressed read replaces the record (as before B47a)");
                    s_lastKeepFull = keepFullNow;
                    s_regionRatio.clear();
                }

                static int s_lastDisk = -1;
                const int  diskNow    = ObjectHold::LmDiskReadMode() | (ObjectHold::LmDiskReadAllKeys() ? 4 : 0) | (ObjectHold::LmDiskReadMenOn() ? 8 : 0);
                if (s_lastDisk < 0) s_lastDisk = diskNow;   // first sweep: arm only
                else if (diskNow != s_lastDisk) {
                    logger::info("DISKREAD knobs: lmDiskRead {} lmDiskReadKeys {} lmDiskReadMen {} (was {} {} {}) -> full re-latch, every disk state cleared",
                                 diskNow & 3, (diskNow >> 2) & 1, (diskNow >> 3) & 1, s_lastDisk & 3, (s_lastDisk >> 2) & 1, (s_lastDisk >> 3) & 1);
                    s_lastDisk = diskNow;
                    s_regionRatio.clear();
                    s_lastFull.clear();
                    s_diskState.clear();
                    s_diskReuse.clear();
                    DiskMeasureDrop();
                }

                static int s_lastStaleKnob = -1;
                const int  staleKnobNow    = ObjectHold::SbStaleSkinDisk();
                if (s_lastStaleKnob < 0) s_lastStaleKnob = staleKnobNow;   // first sweep: arm only
                else if (staleKnobNow != s_lastStaleKnob) {
                    int nBack = 0;
                    if (staleKnobNow == 1)
                        for (auto& [sid, sds] : s_diskState)
                            if (sds.off && sds.offStale) {
                                sds = DiskState{};
                                s_regionRatio.erase(sid);
                                ++nBack;
                            }
                    logger::info("DISKREAD sbStaleSkinDisk {} (was {}): {}{}", staleKnobNow, s_lastStaleKnob,
                                 staleKnobNow ? "a CHECK miss on a naked chest = STALE SKIN (not counted toward the OFF; her Havok breast fits from her naked disk record)"
                                              : "B59: every CHECK miss counts toward the OFF; her Havok breast fits on her live skin",
                                 staleKnobNow ? fmt::format(" | {} woman/women whose disk read went OFF on naked-chest misses at 0 get it back (measured again)", nBack)
                                              : std::string());
                    s_lastStaleKnob = staleKnobNow;
                }
            }
            {   // OBody push events (2026-07-18): drain per-NPC invalidations queued from the VM
                // thread (Obody_ApplyMorph sink in main.cpp) — erased actors re-latch below and
                // the freshLatch path re-dresses them, no manual pulse needed.
                std::lock_guard<std::mutex> g(g_bsInvalMx);
                {   // promote due deferred invalidations (the equip sink's trailing edge)
                    const auto nowD = std::chrono::steady_clock::now();
                    for (auto it = g_bsInvalAt.begin(); it != g_bsInvalAt.end();) {
                        if (nowD >= it->second) { g_bsInval.push_back(it->first); it = g_bsInvalAt.erase(it); }
                        else ++it;
                    }
                }
                for (std::uint32_t iid : g_bsInval) {
                    // AUDIT FIX 2026-09-04: never erase a DEAD actor's record - looting a corpse
                    // fires equip events, the latch early-returns for the dead, and her capsules
                    // would revert to knob defaults ("corpses keep their shape" rule).
                    auto* f = RE::TESForm::LookupByID(iid);
                    auto* a = f ? f->As<RE::Actor>() : nullptr;

                    if (a && PpbTrulyDead(a)) continue;

                    if (auto itD = s_regionRatio.find(iid); a && itD != s_regionRatio.end() && itD->second.latched && itD->second.diskSrc &&
                                                            DiskPrimaryFor(a, iid)) {
                        s_diskState[iid].recheck = true;
                        continue;
                    }
                    s_regionRatio.erase(iid);
                }
                g_bsInval.clear();
            }
            bool freshLatch = false;
            // ── RESHAPE GATE DIAGNOSTIC (2026-08-01) ────────────────────────────────────
            // ReShape stopped sampling ANY actor (zero HEADUV/UVMEAS/MESHGIRTH for a whole
            // 20-minute session) while ReScale kept working and CapFix kept applying, so the
            // failure is somewhere in THIS decision chain. Every stage is silent today, which
            // is why it could not be located from a log. One line per actor, naming each gate:
            // whichever reads false is the answer. Same method that settled the SMP handshake,
            // the weapon shape and the VRIK fingers — log what it saw, then build against it.
            const bool diskPrimary = DiskPrimaryFor(actor, id);
            {
                // Print on first sight AND on every CHANGE of the gate vector (2026-08-01 v2).
                // v1 printed once per actor, which lands on the very first probe tick — exactly
                // when `attached` is still false and attachedTicks is 0. That snapshot would have
                // shown a gate closed that opens a second later, and we'd have "diagnosed" a
                // transient. Key the dedup on the STATE, not the actor: one line per distinct
                // gate combination, so the settled truth always appears and a flapping gate is
                // visible as alternating lines.
                static std::mutex s_gdMx;
                static std::map<std::uint32_t, std::uint32_t> s_gdSeen;
                const std::uint32_t gateBits =
                      (ObjectHold::LmReShapeEnabled()      ? 1u   : 0u)
                    | (ObjectHold::BoneShapeEnabled()      ? 2u   : 0u)
                    | (attached                            ? 4u   : 0u)
                    | (s_regionRatio[id].latched           ? 8u   : 0u)
                    | (Interop::HasSkee()                  ? 16u  : 0u)
                    | (Interop::HasSkee() && Interop::SkeeHasMorphs(actor) ? 32u : 0u)
                    | (ap.attachedTicks >= 6               ? 64u  : 0u)
                    | (IsBeastSkeletonActor(actor)         ? 128u : 0u)
                    | ((actor && PpbTrulyDead(actor))      ? 256u : 0u)
                    | ((actor && DismemberGuard::IsExcluded(actor)) ? 512u : 0u)
                    | (diskPrimary ? 1024u : 0u);
                bool first = false;
                { std::lock_guard<std::mutex> g(s_gdMx);
                  auto it = s_gdSeen.find(id);
                  if (it == s_gdSeen.end() || it->second != gateBits) { s_gdSeen[id] = gateBits; first = true; } }
                if (first) {
                    const auto& rr0 = s_regionRatio[id];
                    const bool hasSkee = Interop::HasSkee();
                    logger::info("RESHAPEGATE {:08X}: lmReShape={} boneShape={} attached={} "
                                 "latched={} skee={} hasMorphs={} attachedTicks={} beast={} "
                                 "dead={} excluded={}  (the FALSE one is why ReShape is silent)",
                                 id,
                                 ObjectHold::LmReShapeEnabled() ? 1 : 0,
                                 ObjectHold::BoneShapeEnabled() ? 1 : 0,
                                 attached ? 1 : 0,
                                 rr0.latched ? 1 : 0,
                                 hasSkee ? 1 : 0,
                                 hasSkee ? (Interop::SkeeHasMorphs(actor) ? 1 : 0) : -1,
                                 ap.attachedTicks,
                                 IsBeastSkeletonActor(actor) ? 1 : 0,
                                 (actor && PpbTrulyDead(actor)) ? 1 : 0,
                                 (actor && DismemberGuard::IsExcluded(actor)) ? 1 : 0);
                    if (ObjectHold::LmDiskReadMode() > 0) {
                        const auto dsI = s_diskState.find(id);
                        logger::info("RESHAPEGATE {:08X} disk: lmDiskRead {} -> {} (the latch runs {})", id, ObjectHold::LmDiskReadMode(),
                                     diskPrimary ? std::string("her record = the DISK read")
                                     : (dsI != s_diskState.end() && dsI->second.off) ? std::string("OFF for her (2 self-check misses)")
                                     : (dsI != s_diskState.end() && dsI->second.no)  ? std::string("NO for her (today's live read)")
                                     : ObjectHold::LmDiskReadMode() == 1             ? std::string("the live read first (lmDiskRead 1)")
                                                                                     : std::string("today's live read (lmDiskReadMen 0)"),
                                     diskPrimary ? "standing or not" : "only while she stands");
                    }
                }
            }

            if (auto itW = s_regionRatio.find(id);
                itW != s_regionRatio.end() && itW->second.latched && (itW->second.watchPart || itW->second.diskSrc) && !itW->second.watchName.empty()) {
                if (auto* r3W = actor->Get3D()) {
                    if (auto* oW = r3W->GetObjectByName(RE::BSFixedString(itW->second.watchName.c_str()))) {
                        if (auto* gW = oW->AsGeometry()) {
                            auto* siW = gW->GetGeometryRuntimeData().skinInstance.get();
                            const auto nowPart = reinterpret_cast<std::uintptr_t>(siW ? siW->skinPartition.get() : nullptr);
                            if (nowPart && nowPart != itW->second.watchPart && itW->second.diskSrc && diskPrimary) {

                                logger::info("MESHSWAP {:08X} '{}' skin data switched (0x{:X} -> 0x{:X}) - her record is the DISK read: a self-check + a re-read "
                                             "from disk (kept when unchanged) instead of a live re-measure", id, itW->second.watchName, itW->second.watchPart, nowPart);
                                itW->second.watchPart = nowPart;
                                DiskState& dsW = s_diskState[id];
                                dsW.recheck  = true;
                                dsW.checkDue = true;
                            } else if (nowPart && nowPart != itW->second.watchPart && itW->second.watchPart) {
                                logger::info("MESHSWAP {:08X} '{}' skin data switched (0x{:X} -> 0x{:X}) — her vertices moved "
                                             "after we measured (OBody / RaceMenu / outfit refit) -> measuring her again",
                                             id, itW->second.watchName, itW->second.watchPart, nowPart);
                                s_regionRatio.erase(itW);
                            }
                        }
                    }
                }
            }

            if (ObjectHold::LmReShapeEnabled() && (attached || diskPrimary)) {
                auto& rr = s_regionRatio[id];
                // Morphs load a beat after 3D; if SKEE is present, wait for HasMorphs so we never latch
                // body regions at a spurious base. A no-morph NPC (or SKEE absent) latches after a short
                // settle grace (head can still scale; body stays at base — a safe under-scale).
                const bool ready = !Interop::HasSkee() || Interop::SkeeHasMorphs(actor) || (attached ? ap.attachedTicks : ap.probeTicks) >= 6;

                const bool retryDue = rr.latched && !rr.measOk && rr.measTries < 6 &&
                                      std::chrono::steady_clock::now() >= rr.nextTry;

                bool diskRe = false;
                if (rr.latched && rr.diskSrc && diskPrimary) {
                    DiskState& ds = s_diskState[id];
                    DiskValueWatch(actor, id, ds);
                    RmLook(actor, id, ds.sigAll);
                    diskRe = ds.recheck || (ds.checkDue && attached);
                }

                const bool due = !rr.latched || retryDue || diskRe;
                ap.filesWait   = due && DiskFilesWait(actor, id, ap, ready);
                if (due && ready && !ap.filesWait) {
                    float      packB[kRsPackN];
                    const bool rePack = diskRe && rr.latched;
                    if (rePack) RsPack(&rr, packB);
                    if (diskRe) s_diskState[id].recheck = false;
                    BodyScaleLatch(actor, id, isRef, attached);
                    // 2026-07-18 RE-DRESS FIX (the "everything sticking out" gotcha): a fresh latch
                    // must re-APPLY, not just re-measure — otherwise the previous preset's geometry
                    // stays frozen on her until some capsule knob happens to change.
                    freshLatch = rr.latched;
                    if (freshLatch && rePack) {
                        float packA[kRsPackN];
                        RsPack(&rr, packA);
                        if (std::memcmp(packA, packB, sizeof packA) == 0) {
                            freshLatch = false;
                            logger::info("DISKREAD {:08X} re-read: her record is UNCHANGED -> no re-dress", id);
                        } else
                            logger::info("DISKREAD {:08X} re-read: her record CHANGED -> re-dressing", id);
                    }
                    if (freshLatch) {
                        logger::info("CapFix {:08X} fresh BodyScale latch -> re-dressing all slots", id);
                        if (s_fitDue.size() > 256) s_fitDue.clear();
                        s_fitDue.insert(id);
                    }
                    if (freshLatch && ObjectHold::MeshBoneTest() > 0.5f)
                        BoneAnchorTest(actor, id);      // Path-B skin-weight bone-anchor diagnostic (logs only)
                }
            }
            bool rebuilt = false;
            // 2026-07-12 review hardening: no null-guard — a stored-null that GAINS a body
            // (staggered collision attach) must also count as rebuilt. Permanently absent
            // slots stay null==null and never spin.
            for (int s = 0; s < 12 && !rebuilt; ++s)
                if (ap.bodyId[s] != GetNodeBodyPtr(actor, kSlotNode[s])) rebuilt = true;
            for (int s = 0; s < 6 && !rebuilt; ++s)
                if (ap.bodyId[12 + s] != GetNodeBodyPtr(actor, kProbeNodeL[s])) rebuilt = true;

            if (!rebuilt) {
                const std::uint64_t capEp = PpbEpoch::Of(id, actor->Get3D(), nullptr, "CapFix");
                if (!EpochRule::Same(true, ap.bodyEpoch, capEp)) {
                    if (EpochRule::CaughtNote(true, ap.bodyEpoch, capEp)) PpbEpoch::Caught("CapFix's body identity probe (bodyId)", id, ap.bodyId[11], ap.bodyEpoch, capEp);
                    rebuilt = true;
                }
            }

            const bool forced = ap.forceReDress;
            ap.forceReDress = false;
            SheathFitTick(actor, id, rebuilt);
            if (!rebuilt && !freshLatch && !forced) return;
            if (forced && !rebuilt && !freshLatch)
                logger::info("CapFix {:08X} re-dressing all slots (ReScale latched her trueScale)", id);
            if (rebuilt) {
                logger::info("CapFix {:08X} body identity changed (ragdoll rebuilt) -> re-applying all slots", id);
                s_carriesBake.erase(id);            // skeleton may have swapped (werewolf/VL) -> re-detect the bake
                ap.ratioN = 0; ap.effScale = 0.f;   // re-measure the rebuilt ragdoll
                                                    // (s_effScale keeps the old value live meanwhile)
            }
            // freshLatch-only: fall through to the apply loop WITHOUT resetting the scale latch —
            // the geometry re-dresses with the new ratios; the measured scale is still valid.
        }
        // 2026-07-12 NULL-WINDOW FIX (the Lydia disable/enable saga): if the probe fires while
        // the 3D is mid-rebuild, GetNodeBodyPtr returns nulls; storing them would blind the
        // identity probe forever (stored-null entries are skipped by the `ap.bodyId[s] &&`
        // guard). Don't consume the event — retry next tick once the bodies exist.
        if (!GetNodeBodyPtr(actor, kSlotNode[0]) && !GetNodeBodyPtr(actor, kSlotNode[11]))
            return;
        ap.gen = gen;
        for (int s = 0; s < 12; ++s) ap.bodyId[s] = GetNodeBodyPtr(actor, kSlotNode[s]);
        for (int s = 0; s < 6; ++s) ap.bodyId[12 + s] = GetNodeBodyPtr(actor, kProbeNodeL[s]);
        ap.bodyEpoch = PpbEpoch::Of(id, actor->Get3D(), nullptr, "CapFix");

        KnobGateReceipt(actor, id);
        for (int slot = 0; slot < 12; ++slot) {
            bool enable = false; float a[3], b[3], r;
            enable = KnobsReachSlot(actor, slot) && ObjectHold::CapFixSlot(slot, a, b, r);
            int shapeType = -1;
            auto* cap = GetNodeCapsule(actor, kSlotNode[slot], &shapeType);
            if (!cap) {
                // Any list-capable slot + LIST shape (hand since 07-03; fore/upper/thigh/calf/foot
                // once the flesh-fit bake lands) → the per-child tuning path.
                if (shapeType == static_cast<int>(RE::hkpShapeType::kList) &&
                    ObjectHold::CapFixChildKnobs(slot) > 0) {
                    ApplyListSlot(actor, id, gen, slot);
                    const bool hoodBvd = slot == 11 && HoodTakeBvdDue(id);
                    if (slot == 11 && (DressGate::TakeBvdDue(actor) || hoodBvd)) InvalidateSlotBvd(actor, 11);
                    continue;
                }
                if (enable)
                    logger::info("CapFix {:08X} {}: shape type {} is NOT a capsule / no body — needs the NIF path",
                                 id, kSlotName[slot], shapeType);
                continue;
            }
            alignas(16) float va[4], vb[4];
            _mm_store_ps(va, cap->vertexA.quad);
            _mm_store_ps(vb, cap->vertexB.quad);
            logger::debug("CapFix {:08X} gen={} {} BEFORE A=[{:.2f} {:.2f} {:.2f}] B=[{:.2f} {:.2f} {:.2f}] r={:.2f}",
                         id, gen, kSlotName[slot],
                         va[0] * kHavokToSkyrim, va[1] * kHavokToSkyrim, va[2] * kHavokToSkyrim,
                         vb[0] * kHavokToSkyrim, vb[1] * kHavokToSkyrim, vb[2] * kHavokToSkyrim,
                         cap->radius * kHavokToSkyrim);
            StampBodyMaterial(cap);   // 2026-07-18 review: stamp on RESOLVE, not on knob-pass —
                                      // a disabled slot (or sculpt-gated non-target) must still go quiet
            if (!enable) continue;
            // ReShape == ReScale (2026-07-19c): measured shape scales radial endpoints + radius
            // exactly like es; slider mode stays radius-only (legacy). See ApplyScaleShape.
            ApplyScaleShape(actor, slot, 0, a, b, &r);
            // Auto-fit-owned slots: endpoints belong to the joint-derived fitter; the gen sweep only
            // applies the radius knob (writing zero A/B knobs here would squash the span for ~1s).
            static constexpr bool kAutoFitOwned[12] = { false, true, true, false,
                                                        true, true, true, true, true, true, false, false };
            if (ObjectHold::CapAutoFitEnabled() && kAutoFitOwned[slot]) {
                StampBodyMaterial(cap);   // 2026-07-18: radius-only path bypasses WriteCapsule
                cap->radius = r * 0.0142875f;
                logger::debug("CapFix {:08X} {} radius={:.1f} (endpoints -> auto-fit)", id, kSlotName[slot], r);
                MirrorSlotToLeft(actor, id, slot, a, b, r, true);   // radius-only mirror
                continue;
            }
            // DEGENERATE GUARD (the June lesson): identical endpoints collide fine but are INVISIBLE to
            // the visualizer (zero axis → NaN mesh). Never write A==B — nudge B along Z by 0.15u.
            if (std::fabs(a[0]-b[0]) < 0.01f && std::fabs(a[1]-b[1]) < 0.01f && std::fabs(a[2]-b[2]) < 0.01f)
                b[2] += 0.15f;
            WriteCapsule(cap, a, b, r);
            logger::debug("CapFix {:08X} APPLIED {} A=[{:.1f} {:.1f} {:.1f}] B=[{:.1f} {:.1f} {:.1f}] r={:.1f}",
                         id, kSlotName[slot], a[0], a[1], a[2], b[0], b[1], b[2], r);
            MirrorSlotToLeft(actor, id, slot, a, b, r, false);
        }
        if (ObjectHold::ShapeCensusOn()) ShapeCensusLine(actor, gen);

        // ── ★ THE 19th BODY: CharacterBumper (2026-08-23) ────────────────────────────────────
        // The skeleton carries NINETEEN collision bodies. kSlotNode covers TWELVE (+6 left twins)
        // = 18, and for the whole life of the sound fix the 19th was never touched — the string
        // "CharacterBumper" did not appear anywhere in this codebase. It is the loudest one:
        //   * a 20u-radius x 76u capsule wrapping the entire actor, so it is what actually meets
        //     the ground when a body drops, and what meets OTHER ACTORS constantly (pushing
        //     characters apart is its whole job — two NPCs animating together in a scene are in
        //     permanent bumper contact);
        //   * it sits on layer 30 (CharController), NOT Biped/BipedNoCC/DeadBip — so PLANCK's
        //     ragdollSoundVel mute, which requires a biped on BOTH sides, has never covered it
        //     either. It fell through both silencing mechanisms at once.
        // That is why every npcBodyMat mode read as "no change": we were quieting 18 bodies and
        // leaving the loud one carrying its NIF material (0x5DD8A028).
        // It is a plain bhkCapsuleShape, so StampBodyMaterial applies unchanged.
        {
            int bumpType = -1;
            auto* bump = GetNodeCapsule(actor, "CharacterBumper", &bumpType);
            if (bump) {
                StampBodyMaterial(bump);
                // RECEIPT, once per actor. The absence of one is exactly why this took a field
                // report and three sessions to find: every part of the sound path was silent.
                static std::unordered_set<std::uint32_t> s_bumpLogged;
                if (s_bumpLogged.size() > 512) s_bumpLogged.clear();
                if (s_bumpLogged.insert(id).second)
                    logger::info("CapFix {:08X} CharacterBumper stamped (mode {}) — the 19th body, "
                                 "layer 30 (outside PLANCK's biped-pair mute)",
                                 id, (int)(ObjectHold::NpcBodyMat() + 0.5f));
            } else if (bumpType >= 0) {
                logger::info("CapFix {:08X} CharacterBumper: shape type {} is not a capsule — not stamped",
                             id, bumpType);
            }
        }

        if (s_fitDue.erase(id)) ReShapeFitReceipt(actor, id);
    }

    // ════════════════════════════════════════════════════════════════════════════════════════════
    //  FINGER ENDPOINT TRACKING (2026-07-08)
    //
    //  The finger capsules are NIF-authored FOLLOWER bodies hung off the FingerX0 nodes (the vanilla
    //  beast-tail recipe) — they are NOT members of the 18-body ragdoll instance, so pitfall rule #3
    //  is untouched. What IS ours to maintain is their far endpoint.
    //
    //  Each capsule spans FingerX0 -> FingerX2, i.e. ACROSS the PIP joint. That span is NOT static:
    //  the far node's position in the host's frame depends on FingerX1's rotation. At bind it is
    //  already [0, -0.36, 3.11] rather than the naive [0, 0, 3.71] (18% too long, off-axis), and in a
    //  fist it swings ~90° and collapses. So we rewrite point2 EVERY FRAME:
    //
    //      localB = R_Aᵀ · (t_C − t_A)          A = [0,0,0]  (the host node's own origin)
    //
    //  R_A is the host node's WORLD rotation. NiTransform keeps rotate (orthonormal) and scale apart,
    //  and the rigid body's frame is exactly the node's world rotation+translation with scale DROPPED
    //  (verified: R/L Hand body translations equal their nodes' world bind translations to 3dp). So
    //  the transpose IS the inverse, and the accumulated world scale (0.8517 under the hand, plus any
    //  actor/RaceMenu scale) rides along in the world translations. Nothing is frozen in — this is
    //  strictly better than a static bake, which would encode one actor's scale.
    //
    //  Pure float edits (pitfall rule #1). No AABB repatch: a bare hkpCapsuleShape has no cached AABB
    //  (unlike hkpListShape, which serves the broadphase from aabbCenter/aabbHalfExtents).
    //
    //  GRACEFUL SKIP: the NIF bake is a parallel task and may not have landed — and male / beast /
    //  vanilla skeletons will never carry these bodies at all. A missing node or a node without a
    //  capsule body is skipped silently after one log line. NEVER allocates.
    // ════════════════════════════════════════════════════════════════════════════════════════════
    struct FingerPair { const char* host; const char* tip; const char* label; };
    static constexpr int kFingerCount = 8;
    // Host = FingerX0 (carries the body). Tip = FingerX2 (the SECOND node of the pair). Thumb (Finger0x)
    // is excluded. NOTE: fingers are NOT an X-mirror between hands (L Finger22 bind differs from R's) —
    // each side reads its OWN live nodes, so capMirrorL is irrelevant here and is never consulted.
    static constexpr FingerPair kFingerPairs[kFingerCount] = {
        { "NPC R Finger10 [RF10]", "NPC R Finger12 [RF12]", "R.index"  },
        { "NPC R Finger20 [RF20]", "NPC R Finger22 [RF22]", "R.middle" },
        { "NPC R Finger30 [RF30]", "NPC R Finger32 [RF32]", "R.ring"   },
        { "NPC R Finger40 [RF40]", "NPC R Finger42 [RF42]", "R.pinky"  },
        { "NPC L Finger10 [LF10]", "NPC L Finger12 [LF12]", "L.index"  },
        { "NPC L Finger20 [LF20]", "NPC L Finger22 [LF22]", "L.middle" },
        { "NPC L Finger30 [LF30]", "NPC L Finger32 [LF32]", "L.ring"   },
        { "NPC L Finger40 [LF40]", "NPC L Finger42 [LF42]", "L.pinky"  },
    };

    // Fingers 0..3 hang off the R hand, 4..7 off the L hand. Resolving each finger node from the HAND
    // subtree (~16 nodes) instead of the 749-node skeleton root turns 16 full-tree walks per frame into
    // 2 full walks + 16 tiny ones.
    static constexpr const char* kFingerHandNode[2] = { "NPC R Hand [RHnd]", "NPC L Hand [LHnd]" };

    // Per-actor gate. Deliberately stores NO NiAVObject*: a 3D reload frees the whole tree, and the
    // game's pooled allocator can hand the same addresses back — so a cached node pointer is a dangling
    // deref waiting to happen. (The existing bodyId probe only ever COMPARES pointers, never derefs; we
    // keep that property.) `root` here is compare-only; the nodes are re-resolved by name every frame.
    // `any` exists so an un-baked / male / beast skeleton costs one probe per SECOND rather than per
    // frame — the collision objects attach AFTER the 3D does, so a one-shot probe would miss them forever.
    struct FingerGate {
        const void*                           root = nullptr;   // compared, never dereferenced
        std::chrono::steady_clock::time_point lastProbe{};
        bool                                  have[kFingerCount] = {};
        bool                                  any = false;
        std::uint64_t                         epoch = 0;
    };
    static std::unordered_map<std::uint32_t, FingerGate> s_gate;   // hoisted (see s_applied)

    // kPreLoadGame (audit save/load latch leak): FormID-keyed latches must not survive
    // into a DIFFERENT save — recycled FormIDs (dynamic FF followers/clones especially)
    // would inherit the previous save's measured scale and body identities. Main thread,
    // same threading as the other ClearOnLoad teardowns.
    void CapFixClearOnLoad() {
        HoodGiveBack();
        s_effScale.clear();
        {
            std::scoped_lock lk(s_pfMx);
            s_pf.clear();
            s_pfN.store(0, std::memory_order_relaxed);
        }
        HoodClear();
        {
            std::scoped_lock lk(s_bfMx);
            s_bf.clear();
            s_bfN.store(0, std::memory_order_relaxed);
        }
        s_trueScale.clear();
        s_applied.clear();
        { std::lock_guard<std::mutex> g(g_roleMx); g_roleMap.clear(); }
        s_carriesBake.clear();
        s_gate.clear();
        // Body-Scale per-NPC raw reads are FormID-keyed identity data (morph/head shape) — a recycled
        // FormID in a different save must not inherit them. The g_refHead* references are fixed skeleton
        // geometry (re-captured off the reference actor next session) so they are left as-is.
        s_regionRatio.clear();
        s_skinSig.clear();
        s_lastGood.clear();
        s_lastFull.clear();
        s_rsSeq.clear();
        s_fitDue.clear();
        s_kidInertSaid.clear();

        for (auto& [id, st] : s_sheath) {
            auto* a = RE::TESForm::LookupByID<RE::Actor>(id);
            auto* root = a ? a->Get3D() : nullptr;
            if (!root || reinterpret_cast<std::uintptr_t>(root) != st.root) continue;
            for (auto& n : st.n)
                if (n.armed) SheathTakeBack(root, n);
        }
        s_sheath.clear();

        { std::lock_guard<std::mutex> g(s_mirrorMx); s_mirrorMaps.clear(); }

        ShapeCensusClearAll();
        s_capKey.clear();
        s_capRefs.clear();
        s_knobGateSaid.clear();
        s_wp8Said.clear();
        s_wp4FitSaid.clear();
        s_wcGroup.clear();
        {
            std::scoped_lock lk(s_centreMx);
            s_centrePre.clear();
        }
        {
            std::scoped_lock lk(s_buttBlkMx);
            s_buttBlkPre.clear();
        }
        s_diskState.clear();
        s_diskReuse.clear();
        DiskMeasureDrop();
        s_rmHer.clear();
        s_ringFitSaid.clear();
        s_buttFit.clear();
        s_buttFitW.clear();
        s_hipFit.clear();
        s_fitShare.clear();
        s_epFit.clear();
        s_epShare.clear();
        s_hipShare.clear();
        s_skinFit.clear();
        s_skinShare.clear();
        s_skinLast.clear();
        s_skinCen = SkinCensus{};
        s_neckCheck.clear();
        s_neckSaid.clear();
        s_neckFitSaid.clear();
    }

    void FingerCapTrack(RE::Actor* actor)
    {
        if (!ObjectHold::FingerCapTrackEnabled()) return;
        auto* root = actor ? actor->Get3D() : nullptr;
        if (!root) return;

        // Constructing a BSFixedString from a const char* takes the game's string-table lock. Intern the
        // 18 names ONCE, at first use.
        static const std::array<RE::BSFixedString, kFingerCount * 2 + 2> s_names = [] {
            std::array<RE::BSFixedString, kFingerCount * 2 + 2> a{};
            for (int i = 0; i < kFingerCount; ++i) {
                a[i * 2 + 0] = RE::BSFixedString(kFingerPairs[i].host);
                a[i * 2 + 1] = RE::BSFixedString(kFingerPairs[i].tip);
            }
            a[kFingerCount * 2 + 0] = RE::BSFixedString(kFingerHandNode[0]);
            a[kFingerCount * 2 + 1] = RE::BSFixedString(kFingerHandNode[1]);
            return a;
        }();

        RE::NiAVObject* hand[2] = { root->GetObjectByName(s_names[kFingerCount * 2 + 0]),
                                    root->GetObjectByName(s_names[kFingerCount * 2 + 1]) };

        auto&      fg  = s_gate[actor->GetFormID()];
        const auto now = std::chrono::steady_clock::now();

        // Re-probe on a 3D reload, and — until a finger body has been seen — once per second.
        const std::uint64_t fgEp = PpbEpoch::Of(actor->GetFormID(), root, nullptr, "CapFix's finger gate");
        if (EpochRule::CaughtNote(fg.root == root, fg.epoch, fgEp)) PpbEpoch::Caught("CapFix's finger gate", actor->GetFormID(), root, fg.epoch, fgEp);
        if (fg.root != root || fg.epoch != fgEp || (!fg.any && now - fg.lastProbe >= std::chrono::milliseconds(1000))) {
            fg = FingerGate{};
            fg.root      = root;
            fg.epoch     = fgEp;
            fg.lastProbe = now;
            std::uint32_t missMask = 0;
            for (int i = 0; i < kFingerCount; ++i) {
                auto* h     = hand[i / 4];
                auto* nodeA = h ? h->GetObjectByName(s_names[i * 2 + 0]) : nullptr;
                auto* nodeC = h ? h->GetObjectByName(s_names[i * 2 + 1]) : nullptr;
                fg.have[i]  = nodeA && nodeC && GetCapsuleOnNode(nodeA);
                if (fg.have[i]) fg.any = true; else missMask |= (1u << i);
            }
            // one line per missing finger, ONCE for the whole session (bake absent / wrong skeleton)
            static std::uint32_t s_loggedMiss = 0;
            const std::uint32_t  fresh = missMask & ~s_loggedMiss;
            if (fresh) {
                s_loggedMiss |= missMask;
                for (int i = 0; i < kFingerCount; ++i)
                    if (fresh & (1u << i))
                        logger::info("FingerCapTrack: no capsule body on '{}' ({}) — NIF bake absent for "
                                     "this skeleton; skipped (logged once)",
                                     kFingerPairs[i].host, kFingerPairs[i].label);
            }
            static bool s_loggedLive = false;
            if (fg.any && !s_loggedLive) {
                s_loggedLive = true;
                int n = 0; for (bool h : fg.have) n += h ? 1 : 0;
                logger::info("FingerCapTrack LIVE on {:08X}: {}/{} finger capsules tracked "
                             "(per-frame FingerX0->FingerX2 endpoint rewrite, r={:.2f}u)",
                             actor->GetFormID(), n, kFingerCount, ObjectHold::FingerCapR());
            }
        }
        if (!fg.any) return;                                           // nothing to drive on this skeleton

        const float rKnob = ObjectHold::FingerCapR();
        for (int i = 0; i < kFingerCount; ++i) {
            if (!fg.have[i]) continue;                                 // gate only — the nodes are re-resolved
            auto* h = hand[i / 4];
            if (!h) continue;
            auto* nodeA = h->GetObjectByName(s_names[i * 2 + 0]);
            auto* nodeC = h->GetObjectByName(s_names[i * 2 + 1]);
            auto* cap   = GetCapsuleOnNode(nodeA);                     // survives ragdoll rebuilds
            if (!cap || !nodeC) continue;

            const RE::NiMatrix3& RA = nodeA->world.rotate;             // orthonormal (scale is separate)
            const RE::NiPoint3&  tA = nodeA->world.translate;          // game units
            const RE::NiPoint3&  tC = nodeC->world.translate;
            const RE::NiPoint3   d{ tC.x - tA.x, tC.y - tA.y, tC.z - tA.z };
            float b[3] = {                                             // R_Aᵀ · d  (transpose = inverse)
                RA.entry[0][0] * d.x + RA.entry[1][0] * d.y + RA.entry[2][0] * d.z,
                RA.entry[0][1] * d.x + RA.entry[1][1] * d.y + RA.entry[2][1] * d.z,
                RA.entry[0][2] * d.x + RA.entry[1][2] * d.y + RA.entry[2][2] * d.z };
            // DEGENERATE GUARD (the June lesson, and a real case here: a full fist folds the X0->X2
            // chord back on itself). A==B collides fine but is INVISIBLE to the visualizer.
            if (std::fabs(b[0]) < 0.01f && std::fabs(b[1]) < 0.01f && std::fabs(b[2]) < 0.01f)
                b[2] = 0.15f;
            static constexpr float kOrigin[3] = { 0.f, 0.f, 0.f };     // endpoint A = the host node's origin
            WriteCapsule(cap, kOrigin, b, rKnob);                      // pure float edit; no AABB cache to repatch
        }
    }
}

// PushWalk v3 accessor: the displaced-most trunk bone's horizontal displacement for this actor.
// Returns false when nothing exceeds minMagU (all bones pinned/braced or no data yet).
// v4.1 (2026-08-29, from the live bearings): the CONTACTED slot's displacement only. The
// displaced-most vote let the PELVIS win on chest pushes -- its counter-lean (hips swing toward
// the player when the upper trunk is shoved back, plain balance mechanics in the constraint
// chain) points AT the player, so she walked forward (-5/+18/-1 deg measured). The pushed bone
// itself always displaces along the push.
bool GrabDiag::GetSlotPushDisplacement(std::uint32_t id, int slot, float minMagU,
                                       float& dxOut, float& dyOut, float& magOut)
{
    std::scoped_lock lk(s_pushDispMx);
    auto it = s_pushDisp.find((std::uint64_t(id) << 8) | (unsigned)slot);
    if (it == s_pushDisp.end()) return false;
    const auto& d = it->second;
    if (d.samples < 90) return false;                 // baseline not learned yet -- no verdict
    const float cx = d.dx - d.baseDx, cy = d.dy - d.baseDy;   // baseline-corrected push
    const float m  = std::sqrt(cx * cx + cy * cy);
    if (m < minMagU) return false;
    dxOut = cx; dyOut = cy; magOut = m;
    return true;
}

bool GrabDiag::GetPushDisplacement(std::uint32_t id, float minMagU,
                                   float& dxOut, float& dyOut, float& magOut, int& slotOut)
{
    static constexpr int kSlots[5] = { 4, 5, 6, 11, 8 };
    std::scoped_lock lk(s_pushDispMx);
    float best = minMagU; bool found = false;
    for (int k = 0; k < 5; ++k) {
        auto it = s_pushDisp.find((std::uint64_t(id) << 8) | (unsigned)kSlots[k]);
        if (it == s_pushDisp.end()) continue;
        const auto& d = it->second;
        if (d.samples < 90) continue;                 // baseline not learned yet — no verdict
        const float cx = d.dx - d.baseDx, cy = d.dy - d.baseDy;   // baseline-corrected push
        const float m  = std::sqrt(cx * cx + cy * cy);
        if (m >= best) {
            best = m; found = true;
            dxOut = cx; dyOut = cy; magOut = m;
            slotOut = kSlots[k];
        }
    }
    return found;
}
