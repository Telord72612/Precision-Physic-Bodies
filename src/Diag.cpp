// Diag.cpp - diagnostics
#include "PCH.h"
#include "Diag.h"
#include "Tuning.h"       // ObjectHold::LodSpikeEnabled
#include "Interop.h"      // Interop::GetHiggs (frame boundary)
#include "PPBHook.h"      // ArmIK::GetPoseConformStats / ResetPoseConformStats — the conform cost line
#include "HiggsInterface.h"
#include "HandBox.h"       // HandBox::BoxPartLive — the finger boxes' live sub-layer part (one relaxed integer load; collision-thread safe)
#include "HopLog.h"
#include "CapsuleDescriptor.h"

#include "RE/H/hkpWorld.h"
#include "RE/H/hkpContactListener.h"
#include "RE/H/hkpContactPointEvent.h"
#include "RE/H/hkpCollisionEvent.h"
#include "RE/H/hkpCollidable.h"
#include "RE/H/hkpListShape.h"
#include "RE/H/hkpCapsuleShape.h"
#include "RE/H/hkpCollisionInput.h"
#include "RE/H/hkpEntity.h"
#include "RE/H/hkpRigidBody.h"
#include "RE/B/bhkWorld.h"
#include "RE/B/bhkCollisionFilter.h"
#include "RE/B/bhkCollisionObject.h"

#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>
#include <vector>
#include <xmmintrin.h>
#include <Windows.h>

namespace logger = SKSE::log;

// ============================================================================
//  RE:: types only — NO Havok SDK in this TU (same discipline as CapFix/Probe).
// ============================================================================
namespace {

    constexpr float kHavokToSkyrim = 1.0f / 0.0142875f;

    // ── module-name resolver (copied from Hooks.cpp; small, TU-local) ──
    std::string ResolveModuleName(std::uintptr_t addr)
    {
        if (!addr) return "<null>";
        HMODULE hmod = nullptr;
        if (::GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                 GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                 reinterpret_cast<LPCSTR>(addr), &hmod) && hmod) {
            char path[MAX_PATH] = {};
            if (::GetModuleFileNameA(hmod, path, MAX_PATH)) {
                std::string s(path);
                const auto pos = s.find_last_of("\\/");
                return (pos == std::string::npos) ? s : s.substr(pos + 1);
            }
        }
        return "<unknown-module>";
    }

    // biped part number -> readable name (Report 11 §5.2, from the actual bake).
    // Ambiguity noted: part 2 is COM *and* Spine0 (aliased); we print the raw number too.
    const char* PartName(int p) {
        switch (p) {
        case 0:  return "Neck?";
        case 1:  return "Head";
        case 2:  return "COM/Spn0";
        case 3:  return "Spn1";
        case 4:  return "Spn2";
        case 5:  return "LUpArm";  case 6:  return "LForeA";  case 7:  return "LHand";
        case 8:  return "LThigh";  case 9:  return "LCalf";   case 10: return "LFoot";
        case 11: return "RUpArm";  case 12: return "RForeA";  case 13: return "RHand";
        case 14: return "RThigh";  case 15: return "RCalf";   case 16: return "RFoot";
        case 17: return "Tail";
        default: return "?";
        }
    }
    inline int   FilterPart(std::uint32_t f)  { return (int)((f >> 8) & 0x1F); }
    inline int   FilterLayer(std::uint32_t f) { return (int)(f & 0x7F); }
    inline bool  FilterNoColl(std::uint32_t f){ return (f & 0x4000u) != 0; }
    inline std::uint32_t FilterGroup(std::uint32_t f) { return f >> 16; }

    // ── node table (the 18 ragdoll bodies; same set Probe uses) ──
    constexpr const char* kNode18[18] = {
        "NPC R Hand [RHnd]", "NPC R Forearm [RLar]", "NPC R UpperArm [RUar]", "NPC Head [Head]",
        "NPC Spine [Spn0]", "NPC Spine1 [Spn1]", "NPC Spine2 [Spn2]", "NPC Neck [Neck]",
        "NPC R Thigh [RThg]", "NPC R Calf [RClf]", "NPC R Foot [Rft ]", "NPC COM [COM ]",
        "NPC L Hand [LHnd]", "NPC L Forearm [LLar]", "NPC L UpperArm [LUar]",
        "NPC L Thigh [LThg]", "NPC L Calf [LClf]", "NPC L Foot [Lft ]",
    };
    // slot table for the spike (CapFixSlot indexing; slot 8 = R Thigh)
    constexpr const char* kSlotNode[12] = {
        "NPC R Hand [RHnd]", "NPC R Forearm [RLar]", "NPC R UpperArm [RUar]", "NPC Head [Head]",
        "NPC Spine [Spn0]", "NPC Spine1 [Spn1]", "NPC Spine2 [Spn2]", "NPC Neck [Neck]",
        "NPC R Thigh [RThg]", "NPC R Calf [RClf]", "NPC R Foot [Rft ]", "NPC COM [COM ]",
    };
    constexpr const char* kSlotName[12] = { "hand", "forearm", "upperarm", "head",
        "spine0", "spine1", "spine2", "neck", "thighR", "calfR", "footR", "com" };

    // Resolve a named node's live hkpRigidBody / collidable / shape (RE:: chain, never allocates).
    struct BodyRes { RE::hkpRigidBody* rb{}; RE::hkpCollidable* col{}; const RE::hkpShape* shape{}; };
    BodyRes ResolveBody(RE::Actor* actor, const char* node) {
        BodyRes r{};
        auto* root = actor ? actor->Get3D() : nullptr;
        if (!root) return r;
        auto* obj = root->GetObjectByName(node);
        if (!obj) return r;
        auto* colObj = obj->collisionObject.get();
        if (!colObj) return r;
        auto* body = static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody();
        r.rb  = body ? body->GetRigidBody() : nullptr;
        r.col = r.rb ? r.rb->GetCollidableRW() : nullptr;
        r.shape = r.col ? r.col->shape : nullptr;
        return r;
    }
    inline std::uint32_t FilterOf(RE::hkpRigidBody* rb) {
        if (!rb) return 0;
        auto* col = rb->GetCollidableRW();
        return col ? col->broadPhaseHandle.collisionFilterInfo.filter : 0u;
    }

    // ========================================================================
    //  ARM STATE
    // ========================================================================
    std::atomic<bool> g_armed{ false };
    std::atomic<bool> g_benchOwns{ false };

    // ========================================================================
    //  1) PHYSICS-STEP TIMER
    // ========================================================================
    constexpr int    kStepBuckets  = 400;      // 0.05 ms each -> 0..20 ms + overflow
    constexpr double kStepBucketMs = 0.05;
    std::atomic<std::uint64_t> g_stepHist[kStepBuckets + 1];
    std::atomic<std::uint64_t> g_stepCount{ 0 };
    std::atomic<std::uint64_t> g_stepSumMicros{ 0 };
    std::atomic<std::uint64_t> g_stepMaxMicros{ 0 };
    std::atomic<std::uint32_t> g_stepsThisFrame{ 0 };
    std::atomic<std::uint64_t> g_frameCount{ 0 };
    std::atomic<std::uint64_t> g_stepsPerFrame[6];   // 0,1,2,3,4,5+
    bool g_frameCbRegistered = false;

    std::atomic<std::uint64_t> g_benchMaxMicros{ 0 };
    struct BenchBase {
        std::uint64_t steps{ 0 }, sumMicros{ 0 }, frames{ 0 }, spf[6]{}, hist[kStepBuckets + 1]{};
        std::uint64_t contactPoints{ 0 }, newPoints{ 0 }, added{ 0 }, removed{ 0 }, dropped{ 0 };
    };
    BenchBase g_benchBase;

    constexpr std::uint32_t kChildKeyMax   = 48;
    constexpr int           kChildBitWords = static_cast<int>((kChildKeyMax * kChildKeyMax + 63) / 64);
    struct PairSlot {
        std::atomic<std::uint64_t> key{ 0 };        // 0 = free
        const void*   bodyA{ nullptr };
        const void*   bodyB{ nullptr };
        std::uint32_t filterA{ 0 };
        std::uint32_t filterB{ 0 };
        std::atomic<std::int32_t>  newPoints{ 0 };  // cumulative NEW points this manifold instance (upper bound)
        std::atomic<std::int32_t>  exact{ 0 };      // last full-manifold walk count (EXACT)
        std::atomic<std::int32_t>  walk{ 0 };
        std::atomic<std::int32_t>  maxLive{ 0 };    // session max instantaneous points (UB or exact)
        std::atomic<std::int32_t>  maxChildPairs{ 0 };
        std::atomic<bool>          maxFromExact{ false };
        std::atomic<std::uint64_t> childBits[kChildBitWords];
    };
    constexpr int kNumSlots = 1024;
    constexpr int kProbe    = 8;
    PairSlot g_pairs[kNumSlots];

    std::atomic<std::uint64_t> g_contactPointEvents{ 0 };
    std::atomic<std::uint64_t> g_newPointEvents{ 0 };
    std::atomic<std::uint64_t> g_fullManifoldWalks{ 0 };
    std::atomic<std::uint64_t> g_collisionsAdded{ 0 };
    std::atomic<std::uint64_t> g_collisionsRemoved{ 0 };
    std::atomic<std::uint64_t> g_droppedEvents{ 0 };
    std::atomic<std::uint64_t> g_childKeyOverflow{ 0 };
    std::atomic<std::uint64_t> g_typeHist[5];
    std::atomic<std::uint32_t> g_threadIds[4];
    std::atomic<int>           g_threadCount{ 0 };
    std::atomic<int>           g_pairsSeen{ 0 };

    inline std::uint64_t MixKey(const void* a, const void* b) {
        std::uint64_t x = reinterpret_cast<std::uintptr_t>(a);
        std::uint64_t y = reinterpret_cast<std::uintptr_t>(b);
        std::uint64_t h = x * 0x9E3779B97F4A7C15ull ^ (y + 0x632BE59BD9B4E019ull + (x << 6) + (x >> 2));
        h ^= h >> 29; h *= 0xBF58476D1CE4E5B9ull; h ^= h >> 32;
        return h ? h : 1;   // 0 is the "free" sentinel
    }

    PairSlot* FindSlot(const void* a, const void* b, std::uint32_t fa, std::uint32_t fb) {
        const std::uint64_t myKey = MixKey(a, b);
        const std::size_t   h = (std::size_t)(myKey & (kNumSlots - 1));
        for (int i = 0; i < kProbe; ++i) {
            PairSlot& s = g_pairs[(h + i) & (kNumSlots - 1)];
            std::uint64_t cur = s.key.load(std::memory_order_acquire);
            if (cur == myKey && s.bodyA == a && s.bodyB == b) return &s;
            if (cur == 0) {
                std::uint64_t expected = 0;
                if (s.key.compare_exchange_strong(expected, myKey, std::memory_order_acq_rel)) {
                    s.bodyA = a; s.bodyB = b; s.filterA = fa; s.filterB = fb;
                    g_pairsSeen.fetch_add(1, std::memory_order_relaxed);
                    return &s;
                }
                cur = s.key.load(std::memory_order_acquire);
                if (cur == myKey && s.bodyA == a && s.bodyB == b) return &s;
            }
        }
        return nullptr;   // table saturated on this probe run
    }

    inline void BumpMax(PairSlot& s, std::int32_t v, bool fromExact) {
        std::int32_t prev = s.maxLive.load(std::memory_order_relaxed);
        while (v > prev && !s.maxLive.compare_exchange_weak(prev, v, std::memory_order_relaxed)) {}
        if (v >= s.maxLive.load(std::memory_order_relaxed)) s.maxFromExact.store(fromExact, std::memory_order_relaxed);
    }

    inline void SetChildBit(PairSlot& s, std::uint32_t ci, std::uint32_t cj) {
        std::uint32_t a = (ci == 0xFFFFFFFFu) ? 0u : ci;
        std::uint32_t b = (cj == 0xFFFFFFFFu) ? 0u : cj;
        if (a >= kChildKeyMax || b >= kChildKeyMax) {
            g_childKeyOverflow.fetch_add(1, std::memory_order_relaxed);
            if (a >= kChildKeyMax) a = kChildKeyMax - 1;
            if (b >= kChildKeyMax) b = kChildKeyMax - 1;
        }
        const std::uint32_t bit  = a * kChildKeyMax + b;
        const std::uint64_t mask = 1ull << (bit & 63u);
        const std::uint64_t old  = s.childBits[bit >> 6].fetch_or(mask, std::memory_order_relaxed);
        if (!(old & mask)) {
            std::int32_t cnt = 0;
            for (int w = 0; w < kChildBitWords; ++w) cnt += (std::int32_t)std::popcount(s.childBits[w].load(std::memory_order_relaxed));
            std::int32_t prev = s.maxChildPairs.load(std::memory_order_relaxed);
            while (cnt > prev && !s.maxChildPairs.compare_exchange_weak(prev, cnt, std::memory_order_relaxed)) {}
        }
    }

    inline void RecordThread() {
        const std::uint32_t tid = ::GetCurrentThreadId();
        const int n = g_threadCount.load(std::memory_order_relaxed);
        for (int i = 0; i < n && i < 4; ++i)
            if (g_threadIds[i].load(std::memory_order_relaxed) == tid) return;
        const int idx = g_threadCount.fetch_add(1, std::memory_order_relaxed);
        if (idx < 4) g_threadIds[idx].store(tid, std::memory_order_relaxed);
    }

    // Contact decimation counters (2026-07-10) — written from collision threads, read by the
    // `perf` report + PerfSys's main-thread change logger.
    std::atomic<std::uint64_t> g_decimSeen{ 0 }, g_decimKilled{ 0 };

    // The listener. Counting is read-only (g_armed-gated); the decimation branch (2026-07-10) is
    // the ONE write path: it sets kIsDisabled on new contact points when perfContactKeep is live.
    // ══ ENGINE-TRUTH WEAPON CONTACTS (2026-08-01, user-directed) ═══════════════════════
    // "When a blade touches a collision capsule the NPC is MOVED. That contact exists in the
    //  game — find it." Correct: every geometric reconstruction we tried (hilt point, form
    // OBND, list AABB) was re-deriving a fact Havok's narrowphase already computed exactly, and
    // each approximation broke on some weapon shape (a rapier's swept hilt, an axe head, a
    // club). The contact event carries BOTH bodies and, via GetShapeKeys, the exact list-child
    // that touched — the capsule index itself.
    // Collision-thread discipline (ledger, paid for in CTDs): PURE INTEGER work here. Pointers
    // and uint32 only, no floats, no logging, no allocation. The main thread resolves.
    struct WpnHit {
        std::atomic<std::uintptr_t> other{ 0 };   // the NON-weapon body
        std::atomic<std::uint32_t>  child{ 0 };   // its list-child shape key = the capsule
        std::atomic<std::uint32_t>  wand{ 0 };    // 0 = R, 1 = L
        std::atomic<std::uint32_t>  distBits{ 0 };// separating distance, RAW FLOAT BITS (see below)
        std::atomic<std::uint32_t>  stamp{ 0 };   // publish counter; 0 = empty
    };
    constexpr int kWpnHits = 32;
    WpnHit                     g_wpnHits[kWpnHits];
    std::atomic<std::uint32_t> g_wpnWrite{ 0 };
    std::atomic<std::uintptr_t> g_wpnBody[2]{};   // published each tick from the main thread

    // Record a weapon-vs-body contact. Integer-only; called from the collision thread.
    inline void NoteWeaponContact(std::uintptr_t other, std::uint32_t child, std::uint32_t wand,
                                  std::uint32_t distBits)
    {
        const std::uint32_t i = g_wpnWrite.fetch_add(1, std::memory_order_relaxed);
        WpnHit& h = g_wpnHits[i % kWpnHits];
        h.other.store(other, std::memory_order_relaxed);
        h.child.store(child, std::memory_order_relaxed);
        h.wand.store(wand,  std::memory_order_relaxed);
        h.distBits.store(distBits, std::memory_order_relaxed);
        h.stamp.store(i + 1, std::memory_order_release);
    }

    // ── ENGINE-TRUTH HAND CONTACTS (2026-09-07, user design — report 33 §8.3) ──────────────
    // Same discipline as the weapon ring above: integer-only stores from the collision thread,
    // one release-stamp per entry, the main thread drains. Two extra atomics DEDUPE a sustained
    // touch: Havok can fire several points per pair per substep, so the identical (npc, player)
    // pair is stamped once per drain — the main thread's cursor (g_handReadPub) tells the
    // collision thread when the previous stamp has been consumed and a fresh one is wanted.
    struct HandHit {
        std::atomic<std::uintptr_t> npc{ 0 };
        std::atomic<std::uintptr_t> player{ 0 };
        std::atomic<std::uint32_t>  child{ 0 };
        std::atomic<std::uint32_t>  part{ 0 };
        std::atomic<std::uint32_t>  src{ 0 };
        std::atomic<std::uint32_t>  away{ 0 };
        std::atomic<std::uint32_t>  stamp{ 0 };   // publish counter; 0 = empty
    };
    constexpr int kHandHits = Diag::kHandContactRing;
    HandHit                     g_handHits[kHandHits];
    std::atomic<std::uint32_t>  g_handWrite{ 0 };
    std::atomic<std::uint32_t>  g_handReadPub{ 0 };     // drain cursor, published for the dedupe
    std::atomic<std::uintptr_t> g_handLastKey{ 0 };     // last stamped (npc, player) pair key
    std::atomic<std::uint32_t>  g_handLastIdx{ 0 };     // ...and its ring write index + 1
    // v11.1b census — integer only. Counts every contact event where exactly one body is on layer 56 (a HIGGS hand /
    // weapon / PPB box against anything else) and keeps that pair's two words; plus the stamps actually written.
    std::atomic<std::uint32_t> g_l56Pairs{ 0 };
    std::atomic<std::uint32_t> g_l56LastA{ 0 };     // the layer-56 side's word
    std::atomic<std::uint32_t> g_l56LastB{ 0 };     // the other side's word
    std::atomic<std::uint32_t> g_handStamps{ 0 };

    inline void NoteHandContact(std::uintptr_t npc, std::uintptr_t player, std::uint32_t child,
                                std::uint32_t part, std::uint32_t src, std::uint32_t away)
    {
        const std::uintptr_t key = npc ^ (player << 1) ^ (player >> 3);
        // dedupe: the same pair, still unconsumed by the main thread -> nothing new to say
        if (g_handLastKey.load(std::memory_order_relaxed) == key) {
            const std::uint32_t li = g_handLastIdx.load(std::memory_order_relaxed);
            if (li && (li - 1) >= g_handReadPub.load(std::memory_order_relaxed)) return;
        }
        const std::uint32_t i = g_handWrite.fetch_add(1, std::memory_order_relaxed);
        HandHit& h = g_handHits[i % kHandHits];
        h.npc.store(npc, std::memory_order_relaxed);
        h.player.store(player, std::memory_order_relaxed);
        h.child.store(child, std::memory_order_relaxed);
        h.part.store(part, std::memory_order_relaxed);
        h.src.store(src, std::memory_order_relaxed);
        h.away.store(away, std::memory_order_relaxed);
        h.stamp.store(i + 1, std::memory_order_release);
        g_handLastKey.store(key, std::memory_order_relaxed);
        g_handLastIdx.store(i + 1, std::memory_order_relaxed);
        g_handStamps.fetch_add(1, std::memory_order_relaxed);
    }
    // filter-word classifiers for the hand stamp — integer only (Report 11 §5.2 bit layout:
    // bits 0-6 layer, 8-12 part, 15 ragdoll-adjacency, 16-31 group)
    inline bool FilterIsPlayerSide(std::uint32_t f) {
        if ((f & 0x7Fu) != 56u) return false;                        // HIGGS layer 56
        const std::uint32_t p = (f >> 8) & 0x1Fu;
        // ★ v11.1b (2026-09-07 18:xx, the first VR session of v11.1): HIGGS's hand and weapon bodies carry NO bit 15 —
        // hand.cpp:576-585 / :757-760 build (playerGroup << 16) | (part << 8) | 56 and nothing else (the master
        // reference's "bit 15 set" on HIGGS bodies is wrong). The first build required it and never stamped a palm
        // push: every 17:56 receipt read `anchor api`. Parts 3 (R) / 5 (L) are HIGGS's own constants (physics.h:217-219).
        if (p == 3u || p == 5u) return true;                         // HIGGS R / L hand, or its weapon clone
        // PPB's own finger boxes DO carry bit 15 (HBOX CREATE word=0x0009C438); their part is the handBoxSubLayer knob,
        // published to the collision threads as an integer atomic — never a literal 4 (review 2026-09-07).
        return (f & 0x8000u) != 0 && p == HandBox::BoxPartLive();
    }
    inline bool FilterIsNpcRagdoll(std::uint32_t f) {
        // ★ v12 (census 18:32:28, the v11.1b session): the NPC's live ragdoll bodies read
        // `layer 8 part 12 bit15 0` — they carry NO bit 15 either. Requiring it produced 721 layer-56
        // contact events and ZERO stamps. The layer alone identifies a biped ragdoll body; a body that
        // is not on the driven roster is dropped by name at the resolve, with a receipt.
        const std::uint32_t l = f & 0x7Fu;
        return l == 8u || l == 32u || l == 33u;                      // BIPED / DEADBIP / BIPED_NO_CC
    }

    struct NpcPairHit {
        std::atomic<std::uintptr_t> a{ 0 }, b{ 0 };
        std::atomic<std::uint32_t>  fa{ 0 }, fb{ 0 };
        std::atomic<std::uint32_t>  kind{ 0 };
        std::atomic<std::uint32_t>  stamp{ 0 };        // publish counter; 0 = empty
    };
    constexpr int               kNpcPairHits = Diag::kNpcPairRing;
    NpcPairHit                  g_npcPairHits[kNpcPairHits];
    std::atomic<std::uint32_t>  g_npcPairWrite{ 0 };

    inline void NoteNpcPair(const void* a_a, const void* a_b, std::uint32_t a_fa, std::uint32_t a_fb, std::uint32_t a_kind)
    {
        if (!a_a || !a_b || !FilterIsNpcRagdoll(a_fa) || !FilterIsNpcRagdoll(a_fb)) return;
        const std::uint32_t ga = FilterGroup(a_fa), gb = FilterGroup(a_fb);
        if (ga == gb) return;
        const bool          sw = gb < ga;
        const std::uint32_t i  = g_npcPairWrite.fetch_add(1, std::memory_order_relaxed);
        NpcPairHit&         h  = g_npcPairHits[i % kNpcPairHits];
        h.a.store(reinterpret_cast<std::uintptr_t>(sw ? a_b : a_a), std::memory_order_relaxed);
        h.b.store(reinterpret_cast<std::uintptr_t>(sw ? a_a : a_b), std::memory_order_relaxed);
        h.fa.store(sw ? a_fb : a_fa, std::memory_order_relaxed);
        h.fb.store(sw ? a_fa : a_fb, std::memory_order_relaxed);
        h.kind.store(a_kind, std::memory_order_relaxed);
        h.stamp.store(i + 1, std::memory_order_release);
    }

    struct PpbContactCounter : RE::hkpContactListener {
        RE::hkpWorld* world = nullptr;

        void ContactPointCallback(const RE::hkpContactPointEvent& e) override {
            // ── PERF CONTACT DECIMATION (perfContactKeep / perfPreset 50|80|90 → keep 1-in-2|5|10).
            // Runs UNGATED (g_armed only gates the counters below). ⚠ collision threads: atomics
            // only, NO logging (proven CTD). Policy: decide once per NEW manifold point (kIsNew);
            // the pair must involve a bit-15 NPC ragdoll body and NO fixed body — world/ground
            // contacts stay full so ragdolled NPCs never sink through floors. Kill = kIsDisabled
            // on the point's properties (the solver skips it for the point's manifold lifetime).
            if (const int N = ObjectHold::PerfContactKeepN(); N > 1) {
                auto* props = e.contactPointProperties;
                if (props && props->flags.any(RE::hkContactPointMaterial::Flag::kIsNew) &&
                    !props->flags.any(RE::hkContactPointMaterial::Flag::kIsDisabled)) {
                    RE::hkpRigidBody* ba = e.bodies[0];
                    RE::hkpRigidBody* bb = e.bodies[1];
                    if (ba && bb &&
                        ba->motion.type.get() != RE::hkpMotion::MotionType::kFixed &&
                        bb->motion.type.get() != RE::hkpMotion::MotionType::kFixed &&
                        ((FilterOf(ba) | FilterOf(bb)) & 0x8000u)) {
                        const std::uint64_t n = g_decimSeen.fetch_add(1, std::memory_order_relaxed);
                        if (n % (std::uint64_t)N) {          // keep every N-th, disable the rest
                            props->flags.set(RE::hkContactPointMaterial::Flag::kIsDisabled);
                            g_decimKilled.fetch_add(1, std::memory_order_relaxed);
                        }
                    }
                }
            }

            // ENGINE-TRUTH WEAPON CONTACT — runs UNGATED (the perf counter's g_armed must not
            // gate a gameplay feature). Pointer identity against the weapon bodies the main
            // thread published; the other body + its shape key are the answer.
            {
                const std::uintptr_t pa = reinterpret_cast<std::uintptr_t>(e.bodies[0]);
                const std::uintptr_t pb = reinterpret_cast<std::uintptr_t>(e.bodies[1]);
                const std::uintptr_t w0 = g_wpnBody[0].load(std::memory_order_relaxed);
                const std::uintptr_t w1 = g_wpnBody[1].load(std::memory_order_relaxed);
                if (pa && pb) {
                    std::uint32_t wand = 0xFFFFFFFFu;
                    std::uintptr_t other = 0; int otherIdx = -1;
                    if      (w0 && pa == w0) { wand = 0; other = pb; otherIdx = 1; }
                    else if (w1 && pa == w1) { wand = 1; other = pb; otherIdx = 1; }
                    else if (w0 && pb == w0) { wand = 0; other = pa; otherIdx = 0; }
                    else if (w1 && pb == w1) { wand = 1; other = pa; otherIdx = 0; }
                    if (otherIdx >= 0) {
                        auto* keys = e.GetShapeKeys(otherIdx);
                        // Separating distance lives in separatingNormal.w (Havok layout, what
                        // hkContactPoint::getDistance() returns). Read that dword as an INTEGER
                        // — no float register, no SIMD — and bit-cast on the main thread. Keeps
                        // this callback pure-integer per the collision-thread rule while still
                        // carrying real depth instead of the flat 0 the first cut reported.
                        std::uint32_t db = 0;
                        if (e.contactPoint)
                            db = reinterpret_cast<const std::uint32_t*>(&e.contactPoint->separatingNormal)[3];
                        NoteWeaponContact(other, keys ? keys[0] : 0xFFFFFFFFu, wand, db);
                    }
                }
            }

            // ENGINE-TRUTH HAND CONTACT (2026-09-07, user design — report 33 §8.3). Runs UNGATED,
            // like the weapon block. One side a PLAYER-side collider (layer 56: part 3/5 = HIGGS hand or
            // weapon — NO bit 15 on those, hand.cpp:576 — or bit 15 + the finger-box part = one of ours),
            // the other an NPC ragdoll body (bit 15 on layer 8/32/33): stamp the pair.
            // Integer-only — filter words, pointer compares, atomics; no floats, no logging, no
            // allocation. WHICH actor and WHICH hand are resolved on the main thread.
            {
                RE::hkpRigidBody* ba = e.bodies[0];
                RE::hkpRigidBody* bb = e.bodies[1];
                if (ba && bb) {
                    const std::uint32_t fa = FilterOf(ba), fb = FilterOf(bb);
                    {   // v11.1b census: exactly one side on layer 56 -> count it and keep the pair's words
                        const bool l56a = (fa & 0x7Fu) == 56u, l56b = (fb & 0x7Fu) == 56u;
                        if (l56a != l56b) {
                            g_l56Pairs.fetch_add(1, std::memory_order_relaxed);
                            g_l56LastA.store(l56a ? fa : fb, std::memory_order_relaxed);
                            g_l56LastB.store(l56a ? fb : fa, std::memory_order_relaxed);
                        }
                    }
                    int pIdx = -1;
                    if      (FilterIsPlayerSide(fa) && FilterIsNpcRagdoll(fb)) pIdx = 0;
                    else if (FilterIsPlayerSide(fb) && FilterIsNpcRagdoll(fa)) pIdx = 1;
                    if (pIdx >= 0) {
                        const std::uint32_t  pf   = pIdx == 0 ? fa : fb;
                        const std::uintptr_t pp   = reinterpret_cast<std::uintptr_t>(e.bodies[pIdx]);
                        const std::uintptr_t np   = reinterpret_cast<std::uintptr_t>(e.bodies[1 - pIdx]);
                        const std::uint32_t  part = (pf >> 8) & 0x1Fu;
                        const std::uintptr_t w0h  = g_wpnBody[0].load(std::memory_order_relaxed);
                        const std::uintptr_t w1h  = g_wpnBody[1].load(std::memory_order_relaxed);
                        const std::uint32_t  src  = (part != 3u && part != 5u) ? 2u   // not HIGGS's parts = one of our boxes
                                                  : ((pp == w0h || pp == w1h) ? 1u : 0u);
                        auto* nkeys = e.GetShapeKeys(1 - pIdx);

                        NoteHandContact(np, pp, nkeys ? nkeys[0] : 0xFFFFFFFFu, part, src, HandBox::AwayMaskLive());
                    }
                }
            }

            if (HopLog::g_count.load(std::memory_order_relaxed) && e.bodies[0] && e.bodies[1])
                NoteNpcPair(e.bodies[0], e.bodies[1], FilterOf(e.bodies[0]), FilterOf(e.bodies[1]), 0u);

            if (!g_armed.load(std::memory_order_relaxed)) return;
            RecordThread();
            g_contactPointEvents.fetch_add(1, std::memory_order_relaxed);
            { const int t = (int)e.type; if (t >= 0 && t < 5) g_typeHist[t].fetch_add(1, std::memory_order_relaxed); }

            const void* a = e.bodies[0];
            const void* b = e.bodies[1];
            if (!a || !b) return;
            std::uint32_t fa = FilterOf(e.bodies[0]);
            std::uint32_t fb = FilterOf(e.bodies[1]);
            auto* ka = e.GetShapeKeys(0);
            auto* kb = e.GetShapeKeys(1);
            std::uint32_t ci = ka ? ka[0] : 0xFFFFFFFFu;   // leaf-to-root: keys[0] IS the list child index
            std::uint32_t cj = kb ? kb[0] : 0xFFFFFFFFu;
            if (a > b) { std::swap(a, b); std::swap(fa, fb); std::swap(ci, cj); }

            PairSlot* s = FindSlot(a, b, fa, fb);
            if (!s) { g_droppedEvents.fetch_add(1, std::memory_order_relaxed); return; }
            SetChildBit(*s, ci, cj);

            if (e.firingCallbacksForFullManifold) {
                // EXACT path: the manager delay hit zero, so the whole manifold is walked point-by-point.
                if (e.firstCallbackForFullManifold) s->walk.store(0, std::memory_order_relaxed);
                const std::int32_t w = s->walk.fetch_add(1, std::memory_order_relaxed) + 1;
                if (e.lastCallbackForFullManifold) {
                    s->exact.store(w, std::memory_order_relaxed);
                    g_fullManifoldWalks.fetch_add(1, std::memory_order_relaxed);
                    BumpMax(*s, w, /*fromExact*/true);
                }
            } else {
                // NEW-POINT path (delay throttled): cumulative -> UPPER BOUND on the live manifold
                // (over-counts by removed points -> false RED only, never false GREEN).
                const std::int32_t np = s->newPoints.fetch_add(1, std::memory_order_relaxed) + 1;
                g_newPointEvents.fetch_add(1, std::memory_order_relaxed);
                BumpMax(*s, np, /*fromExact*/false);
            }
        }

        void CollisionAddedCallback(const RE::hkpCollisionEvent& e) override {

            if (HopLog::g_count.load(std::memory_order_relaxed) && e.bodies[0] && e.bodies[1])
                NoteNpcPair(e.bodies[0], e.bodies[1], FilterOf(e.bodies[0]), FilterOf(e.bodies[1]), 1u);
            if (!g_armed.load(std::memory_order_relaxed)) return;
            g_collisionsAdded.fetch_add(1, std::memory_order_relaxed);
            const void* a = e.bodies[0]; const void* b = e.bodies[1];
            if (!a || !b) return;
            std::uint32_t fa = FilterOf(e.bodies[0]);
            std::uint32_t fb = FilterOf(e.bodies[1]);
            if (a > b) { std::swap(a, b); std::swap(fa, fb); }
            PairSlot* s = FindSlot(a, b, fa, fb);
            if (!s) { g_droppedEvents.fetch_add(1, std::memory_order_relaxed); return; }
            // new manifold instance -> reset the live counters (keep the session maxes)
            s->newPoints.store(0, std::memory_order_relaxed);
            s->walk.store(0, std::memory_order_relaxed);
            for (int w = 0; w < kChildBitWords; ++w) s->childBits[w].store(0, std::memory_order_relaxed);
        }

        void CollisionRemovedCallback(const RE::hkpCollisionEvent& e) override {

            if (HopLog::g_count.load(std::memory_order_relaxed) && e.bodies[0] && e.bodies[1])
                NoteNpcPair(e.bodies[0], e.bodies[1], FilterOf(e.bodies[0]), FilterOf(e.bodies[1]), 2u);
            if (!g_armed.load(std::memory_order_relaxed)) return;
            g_collisionsRemoved.fetch_add(1, std::memory_order_relaxed);
            const void* a = e.bodies[0]; const void* b = e.bodies[1];
            if (!a || !b) return;
            if (a > b) std::swap(a, b);
            PairSlot* s = FindSlot(a, b, 0, 0);
            if (!s) return;
            s->newPoints.store(0, std::memory_order_relaxed);
            for (int w = 0; w < kChildBitWords; ++w) s->childBits[w].store(0, std::memory_order_relaxed);
        }
    };
    PpbContactCounter g_ctc;
    RE::hkpWorld*     s_ctcWorld = nullptr;

    using AddContactListenerFn = void* (*)(RE::hkpWorld*, RE::hkpContactListener*);

    void EnsureContactListener(RE::Actor* actor) {
        if (!actor) return;
        auto* cell = actor->GetParentCell();
        auto* bhk  = cell ? cell->GetbhkWorld() : nullptr;
        if (!bhk) return;
        RE::hkpWorld* world = bhk->GetWorld1();
        if (!world || world == s_ctcWorld) return;    // idempotent per world; never re-register per frame

        // STRUCTURAL self-check (pure reads) BEFORE we call the reloc. If the array does not look like a
        // listener list, ABORT — do not call an offset we cannot statically verify against garbage state.
        auto& L = world->contactListeners;
        const std::int32_t before = L.size();
        if (before < 0 || before > 64) {
            logger::error("Diag CTC ABORT: contactListeners.size()={} implausible — NOT registering (world 0x{:X})",
                          before, (std::uintptr_t)world);
            s_ctcWorld = world;   // don't hammer a suspect world every frame
            return;
        }
        for (std::int32_t i = 0; i < before; ++i) {
            auto* lp = L[i];
            const std::uintptr_t vt = lp ? *reinterpret_cast<std::uintptr_t*>(lp) : 0;
            logger::info("Diag CTC listener[{}] = 0x{:X} vtable-module=[{}]",
                         i, (std::uintptr_t)lp, lp ? ResolveModuleName(vt) : "<null>");
        }
        // ALREADY-REGISTERED guard (2026-07-10): hkpWorld pointers get RECYCLED across interior/
        // exterior transitions, so s_ctcWorld tracking alone re-added us to a world we never left
        // (the 22:59:58 "contactListeners 5 -> 6" line) — doubled callbacks = doubled perf counters
        // AND double decimation rolls (50% behaved like 75%). Identity-scan the array; if we are
        // already in it, ADOPT the world instead of re-adding.
        for (std::int32_t i = 0; i < before; ++i) {
            if (L[i] == &g_ctc) {
                s_ctcWorld  = world;
                g_ctc.world = world;
                logger::info("Diag CTC: already registered on hkpWorld 0x{:X} (recycled pointer) — adopted, not re-added.",
                             (std::uintptr_t)world);
                return;
            }
        }
        {
            RE::BSWriteLockGuard lk(bhk->worldLock);       // PLANCK takes the same lock here
            static REL::Relocation<AddContactListenerFn> addContactListener{ REL::Offset(0xAB5580) };
            addContactListener(world, &g_ctc);             // THE ONE new reloc
            logger::info("Diag CTC: contact listener INSTALLED on world {} — engine weapon "
                         "contacts are now live (armed={} decim={} apiTouch={}).",
                         (void*)world, g_armed.load(std::memory_order_relaxed) ? 1 : 0,
                         ObjectHold::PerfContactKeepN(), ObjectHold::ApiTouchEnabled() ? 1 : 0);
        }
        const std::int32_t after = L.size();               // FUNCTIONAL verification of 0xAB5580
        if (after != before + 1 || L[after - 1] != &g_ctc) {
            logger::error("Diag CTC ABORT: addContactListener did NOT append us (before={} after={}) — "
                          "counters may be unreliable on this world", before, after);
            s_ctcWorld = world;
            return;
        }
        s_ctcWorld  = world;
        g_ctc.world = world;
        logger::info("Diag CTC armed on hkpWorld 0x{:X} (contactListeners {} -> {}). read-only; PLANCK reorders "
                     "us each frame (harmless).", (std::uintptr_t)world, before, after);
    }

    // ========================================================================
    //  3) COLLISION-FILTER DUMP (world route only — no Address Library dep)
    // ========================================================================
    void DumpCollisionFilter(RE::hkpWorld* world) {
        if (!world) { logger::info("Diag FILTER: no world"); return; }
        auto* f = static_cast<RE::bhkCollisionFilter*>(world->collisionFilter);   // hkpWorld+0xD0
        if (!f) { logger::info("Diag FILTER: world->collisionFilter is null"); return; }
        logger::info("---- Diag COLLISION-FILTER dump (bhkCollisionFilter 0x{:X}, world route) ----", (std::uintptr_t)f);
        for (int i = 0; i < 24; ++i)
            logger::info("Diag FILTER bipedBitfields[{}] = 0x{:08X}", i, f->bipedBitfields[i]);
        // collision tolerance: hkpWorld::collisionInput (0xC8) -> hkpCollisionInput::tolerance (0x10)
        if (world->collisionInput) {
            const float tol = reinterpret_cast<RE::hkpCollisionInput*>(world->collisionInput)->tolerance;
            if (tol > 0.f && tol < 10.f)
                logger::info("Diag FILTER: hkpCollisionInput::tolerance = {:.5f} havok m (~{:.2f} game u)", tol, tol * kHavokToSkyrim);
            else
                logger::info("Diag FILTER: hkpCollisionInput::tolerance = {:.5f} — OUT OF PLAUSIBLE RANGE, treat as unknown", tol);
        } else {
            logger::info("Diag FILTER: world->collisionInput null — tolerance unavailable");
        }
    }

    const CapsuleDescriptor::FamilyDesc* DiagFamilyOf(RE::Actor* actor)
    {
        bool unk = false;
        const CapsuleDescriptor::FamilyDesc* fd = CapsuleDescriptor::NewFamilyOf(actor, &unk);
        return (fd || unk) ? fd : CapsuleDescriptor::PeekLegacyFamilyOf(actor);
    }

    void ChildRoleText(const CapsuleDescriptor::FamilyDesc* fd, int slot, bool left, int child, char* out, std::size_t cap)
    {
        out[0] = '\0';
        const CapsuleDescriptor::ChildDesc* cd = fd ? CapsuleDescriptor::ChildIn(fd, slot, left, child) : nullptr;
        if (!cd) return;
        const char* role = cd->role == CapsuleDescriptor::Role::None ? "-" : CapsuleDescriptor::RoleName(cd->role);
        std::snprintf(out, cap, " [%s %s '%s']", fd->key, role ? role : "?", cd->name ? cd->name : "");
    }

    void DumpCensus(RE::Actor* actor) {
        if (!actor) { logger::info("Diag CENSUS: no actor selected — census skipped"); return; }
        const std::uint32_t id = actor->GetFormID();
        auto* baseF = actor->GetActorBase();
        const char* nm = (baseF && baseF->GetFullName()) ? baseF->GetFullName() : "<unnamed>";
        logger::info("================ Diag CENSUS {:08X} \"{}\" ================", id, nm);

        int bodies = 0, lists = 0, singleCaps = 0, listChildCaps = 0, totalCaps = 0;
        const CapsuleDescriptor::FamilyDesc* fam = DiagFamilyOf(actor);
        static constexpr int kSlotOf18[18] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 0, 1, 2, 8, 9, 10 };
        for (int k18 = 0; k18 < 18; ++k18) {
            const char* node = kNode18[k18];
            BodyRes r = ResolveBody(actor, node);
            if (!r.rb || !r.shape) { logger::info("Diag CENSUS {:08X} '{}': no rigid body/shape", id, node); continue; }
            ++bodies;
            const int   mt   = (int)r.rb->motion.type.get();
            const std::uint32_t filt = r.col ? r.col->broadPhaseHandle.collisionFilterInfo.filter : 0;
            const std::uint16_t cpcd = r.rb->contactPointCallbackDelay;              // hkpEntity+0xFE
            const std::uint8_t  nsk  = r.rb->numShapeKeysInContactPointProperties;   // hkpEntity+0x139
            const auto& bvd = r.col->boundingVolumeData;
            const int stype = (int)r.shape->type;

            if (r.shape->type == RE::hkpShapeType::kList) {
                ++lists;
                auto* list = static_cast<const RE::hkpListShape*>(r.shape);
                const std::int32_t n = list->childInfo.size();
                logger::info("Diag CENSUS {:08X} '{}': LIST 0x{:X} childInfo={} getNumChildShapes={} numDisabled={} "
                             "enabled[0..1]=0x{:08X},0x{:08X} filter=0x{:08X}(part {} {} grp {} layer {}{}) motion={} "
                             "cpCallbackDelay={} numShapeKeys={} bvd.num={} bvd.cap={}",
                             id, node, (std::uintptr_t)list, n, list->GetNumChildShapes(), list->numDisabledChildren,
                             list->enabledChildren[0], list->enabledChildren[1], filt,
                             FilterPart(filt), PartName(FilterPart(filt)), FilterGroup(filt), FilterLayer(filt),
                             FilterNoColl(filt) ? " NOCOLL" : "", mt, cpcd, nsk,
                             bvd.numChildShapeAabbs, bvd.capacityChildShapeAabbs);
                for (std::int32_t i = 0; i < n && i < static_cast<std::int32_t>(kChildKeyMax); ++i) {
                    char roleTxt[96];
                    ChildRoleText(fam, kSlotOf18[k18], k18 >= 12, i, roleTxt, sizeof roleTxt);
                    const RE::hkpShape* ch = list->childInfo[i].shape;
                    const std::uint32_t cfi = list->childInfo[i].collisionFilterInfo.filter;
                    if (ch && ch->type == RE::hkpShapeType::kCapsule) {
                        auto* cap = static_cast<const RE::hkpCapsuleShape*>(ch);
                        alignas(16) float va[4], vb[4];
                        _mm_store_ps(va, cap->vertexA.quad);
                        _mm_store_ps(vb, cap->vertexB.quad);
                        ++listChildCaps; ++totalCaps;
                        logger::info("Diag CENSUS {:08X}   '{}' child {}: CAPSULE A=[{:.2f} {:.2f} {:.2f}] "
                                     "B=[{:.2f} {:.2f} {:.2f}] r={:.2f}u childFilter=0x{:08X}{}",
                                     id, node, i,
                                     va[0]*kHavokToSkyrim, va[1]*kHavokToSkyrim, va[2]*kHavokToSkyrim,
                                     vb[0]*kHavokToSkyrim, vb[1]*kHavokToSkyrim, vb[2]*kHavokToSkyrim,
                                     cap->radius*kHavokToSkyrim, cfi, roleTxt);
                    } else {
                        logger::info("Diag CENSUS {:08X}   '{}' child {}: type {} (not a capsule) childFilter=0x{:08X}",
                                     id, node, i, ch ? (int)ch->type : -1, cfi);
                    }
                }
            } else if (r.shape->type == RE::hkpShapeType::kCapsule) {
                ++singleCaps; ++totalCaps;
                auto* cap = static_cast<const RE::hkpCapsuleShape*>(r.shape);
                alignas(16) float va[4], vb[4];
                _mm_store_ps(va, cap->vertexA.quad);
                _mm_store_ps(vb, cap->vertexB.quad);
                logger::info("Diag CENSUS {:08X} '{}': CAPSULE A=[{:.2f} {:.2f} {:.2f}] B=[{:.2f} {:.2f} {:.2f}] r={:.2f}u "
                             "filter=0x{:08X}(part {} {} grp {} layer {}{}) motion={} cpCallbackDelay={} numShapeKeys={}",
                             id, node,
                             va[0]*kHavokToSkyrim, va[1]*kHavokToSkyrim, va[2]*kHavokToSkyrim,
                             vb[0]*kHavokToSkyrim, vb[1]*kHavokToSkyrim, vb[2]*kHavokToSkyrim, cap->radius*kHavokToSkyrim,
                             filt, FilterPart(filt), PartName(FilterPart(filt)), FilterGroup(filt), FilterLayer(filt),
                             FilterNoColl(filt) ? " NOCOLL" : "", mt, cpcd, nsk);
            } else {
                logger::info("Diag CENSUS {:08X} '{}': shape type {} (not capsule/list) filter=0x{:08X} motion={} "
                             "cpCallbackDelay={} numShapeKeys={}", id, node, stype, filt, mt, cpcd, nsk);
            }
        }

        int famLists = 0, famSingle = 0, famChildren = 0;
        for (int s = 0; fam && s < 12; ++s)
            for (int side = 0; side < 2; ++side) {
                const CapsuleDescriptor::SlotDesc& d = side ? fam->slotsL[s] : fam->slots[s];
                if (d.shape == CapsuleDescriptor::SlotShape::List) { ++famLists; famChildren += d.count; }
                else if (d.shape == CapsuleDescriptor::SlotShape::Capsule) ++famSingle;
            }
        logger::info("Diag CENSUS {:08X} TOTALS: {} ragdoll bodies, {} lists, {} single capsules, {} list-child capsules, "
                     "{} total capsules on bodies. (Her capsule family {}: {} lists / {} single / {} list children.)",
                     id, bodies, lists, singleCaps, listChildCaps, totalCaps,
                     fam ? fam->key : "<none resolved>", famLists, famSingle, famChildren);
        logger::info("Diag CENSUS {:08X} NOTE: the cpCallbackDelay above settles R1 — if it is 65535 the contact "
                     "callback fires only on NEW points, so maxPointsInOnePair is an UPPER BOUND (safe direction). "
                     "Run `perf` on a SECOND NPC and compare list pointers to check per-actor shape ownership.", id);
        logger::info("================ Diag CENSUS {:08X} end ================", id);
    }

    // ========================================================================
    //  5) GATED disableChild SPIKE (deferred; world-locked; leaf bit-flips)
    // ========================================================================
    struct SpikeReq {
        std::uint32_t formId = 0;
        int           slot   = -1;
        std::uint32_t mask   = 0;
        bool          pending = false;
    };
    std::mutex g_spikeMx;
    SpikeReq   g_spike;

    // Byte-faithful reimplementation of hkpListShape::disableChild (VR 0xA9C3F0), including the cmp/je
    // idempotence guard. No calls, no allocation, no AABB touch. x64 offsets (enabledChildren@0x70,
    // numDisabledChildren@0x42) via CommonLibVR members — NOT the report's x86 disassembly offsets.
    bool DisableChildInline(RE::hkpListShape* list, std::uint32_t idx) {
        if (idx >= (std::uint32_t)RE::hkpListShape::kMaxDisabledChildren) return false;
        if (idx >= (std::uint32_t)list->childInfo.size())                 return false;
        const std::uint32_t word = idx >> 5, bit = 1u << (idx & 31);
        const std::uint32_t old = list->enabledChildren[word];
        const std::uint32_t nw  = old & ~bit;
        if (nw == old) return false;                    // idempotence guard
        list->enabledChildren[word] = nw;
        ++list->numDisabledChildren;
        return true;
    }
    bool EnableChildInline(RE::hkpListShape* list, RE::hkpCollidable* col, std::uint32_t idx) {
        if (idx >= (std::uint32_t)RE::hkpListShape::kMaxDisabledChildren) return false;
        if (idx >= (std::uint32_t)list->childInfo.size())                 return false;
        // Re-enabling is MORE dangerous than disabling: never enable past the AABB cache capacity that was
        // sized from getNumChildShapes() at world-add time (Report §4.5 rule 2).
        if (col->boundingVolumeData.capacityChildShapeAabbs < list->childInfo.size()) {
            logger::error("capdis: REFUSING enable child {} — capacityChildShapeAabbs {} < childInfo {}",
                          idx, col->boundingVolumeData.capacityChildShapeAabbs, (int)list->childInfo.size());
            return false;
        }
        const std::uint32_t word = idx >> 5, bit = 1u << (idx & 31);
        const std::uint32_t old = list->enabledChildren[word];
        const std::uint32_t nw  = old | bit;
        if (nw == old) return false;
        list->enabledChildren[word] = nw;
        --list->numDisabledChildren;
        return true;
    }
    inline void InvalidateBvd(RE::hkpCollidable* col) {   // min[0]=1, max[0]=0 -> consumer short-circuits to recalc
        col->boundingVolumeData.min[0] = 1;
        col->boundingVolumeData.max[0] = 0;
    }
    bool AuditList(const RE::hkpListShape* list) {        // numDisabledChildren must equal cleared-bit count
        const int n = list->childInfo.size();
        int cleared = 0;
        for (int i = 0; i < n && i < 256; ++i)
            if (!(list->enabledChildren[i >> 5] & (1u << (i & 31)))) ++cleared;
        return cleared == (int)list->numDisabledChildren;
    }

    void ApplyPendingSpike(RE::Actor* actor) {
        if (!ObjectHold::LodSpikeEnabled()) return;      // gate 1: the tuning knob
        std::uint32_t formId; int slot; std::uint32_t mask;
        {
            std::lock_guard<std::mutex> g(g_spikeMx);
            if (!g_spike.pending) return;                // gate 2: a queued console request
            if (!actor || actor->GetFormID() != g_spike.formId) return;
            formId = g_spike.formId; slot = g_spike.slot; mask = g_spike.mask;
            g_spike.pending = false;                     // one-shot (idempotent flips; re-type capdis to redo)
        }
        if (slot < 0 || slot > 11) return;
        BodyRes r = ResolveBody(actor, kSlotNode[slot]);
        if (!r.rb || !r.col || !r.shape || r.shape->type != RE::hkpShapeType::kList) {
            logger::error("capdis APPLY {:08X} slot {} ({}): body is not a bhkListShape (type {}) — spike aborted",
                          formId, slot, kSlotName[slot], r.shape ? (int)r.shape->type : -1);
            return;
        }
        auto* list = const_cast<RE::hkpListShape*>(static_cast<const RE::hkpListShape*>(r.shape));
        auto* col  = r.col;
        auto* cell = actor->GetParentCell();
        auto* bhk  = cell ? cell->GetbhkWorld() : nullptr;
        if (!bhk) { logger::error("capdis APPLY {:08X}: no bhkWorld — aborted", formId); return; }

        RE::BSWriteLockGuard lk(bhk->worldLock);
        const std::int32_t  n        = list->childInfo.size();
        const std::uint32_t enBefore = list->enabledChildren[0];
        const std::uint16_t ndBefore = list->numDisabledChildren;
        logger::info("capdis APPLY {:08X} slot {} ({}) mask=0x{:X}: BEFORE childInfo={} getNumChildShapes={} "
                     "numDisabled={} enabled[0]=0x{:08X} bvd.num={} bvd.cap={}",
                     formId, slot, kSlotName[slot], mask, n, list->GetNumChildShapes(), ndBefore, enBefore,
                     col->boundingVolumeData.numChildShapeAabbs, col->boundingVolumeData.capacityChildShapeAabbs);

        int changed = 0;

        for (std::int32_t i = 0; i < n && i < 32; ++i) {
            const bool wantDisabled = ((mask >> i) & 1u) != 0;    // mask = desired DISABLED set; 0 -> re-enable all
            if (wantDisabled) { if (DisableChildInline(list, (std::uint32_t)i)) ++changed; }
            else              { if (EnableChildInline(list, col, (std::uint32_t)i)) ++changed; }
        }
        if (!AuditList(list)) {   // only enabledChildren[0] can change for n<=32 -> a full restore
            list->enabledChildren[0]  = enBefore;
            list->numDisabledChildren = ndBefore;
            logger::error("capdis APPLY {:08X}: AUDIT FAILED (numDisabledChildren != cleared bits) — snapshot restored, spike aborted", formId);
            return;
        }
        InvalidateBvd(col);
        logger::info("capdis APPLY {:08X} slot {} ({}) mask=0x{:X}: AFTER getNumChildShapes={} numDisabled={} "
                     "enabled[0]=0x{:08X} (changed {} bits, bvd invalidated). With `perf` armed, no contact "
                     "event on this body should now carry a disabled shapeKey.",
                     formId, slot, kSlotName[slot], mask, list->GetNumChildShapes(), list->numDisabledChildren,
                     list->enabledChildren[0], changed);

        if (const CapsuleDescriptor::FamilyDesc* fam = DiagFamilyOf(actor)) {
            for (std::int32_t i = 0; i < n && i < 32; ++i) {
                if (!((mask >> i) & 1u)) continue;
                char roleTxt[96];
                ChildRoleText(fam, slot, false, i, roleTxt, sizeof roleTxt);
                logger::info("capdis APPLY {:08X} slot {} child {} disabled{}", formId, slot, i, roleTxt);
            }
        }
    }

    // ========================================================================
    //  REPORT
    // ========================================================================
    void ResetCounters() {
        for (auto& s : g_pairs) {
            s.key.store(0, std::memory_order_relaxed);
            s.bodyA = nullptr; s.bodyB = nullptr; s.filterA = 0; s.filterB = 0;
            s.newPoints.store(0); s.exact.store(0); s.walk.store(0);
            s.maxLive.store(0); s.maxChildPairs.store(0); s.maxFromExact.store(false);
            for (int w = 0; w < kChildBitWords; ++w) s.childBits[w].store(0);
        }
        g_contactPointEvents = 0; g_newPointEvents = 0; g_fullManifoldWalks = 0;
        g_collisionsAdded = 0; g_collisionsRemoved = 0; g_droppedEvents = 0; g_childKeyOverflow = 0;
        g_pairsSeen = 0;
        g_decimSeen = 0; g_decimKilled = 0;
        for (int i = 0; i < 5; ++i) g_typeHist[i] = 0;
        for (int i = 0; i <= kStepBuckets; ++i) g_stepHist[i] = 0;
        g_stepCount = 0; g_stepSumMicros = 0; g_stepMaxMicros = 0; g_stepsThisFrame = 0; g_frameCount = 0;
        for (int i = 0; i < 6; ++i) g_stepsPerFrame[i] = 0;
        for (int i = 0; i < 4; ++i) g_threadIds[i] = 0;
        g_threadCount = 0;
        ArmIK::ResetPoseConformStats();   // the conform cost line measures the armed window only
    }

    std::string PairLabel(std::uint32_t fa, std::uint32_t fb) {
        char buf[96];
        const std::uint32_t ga = FilterGroup(fa), gb = FilterGroup(fb);
        std::snprintf(buf, sizeof(buf), "%s(p%d,g%u) x %s(p%d,g%u) [%s]",
                      PartName(FilterPart(fa)), FilterPart(fa), ga,
                      PartName(FilterPart(fb)), FilterPart(fb), gb,
                      (ga == gb ? "intra" : "cross"));
        return buf;
    }

    void DumpReport(char* out, std::size_t outSz) {
        // ---- step timing ----
        const std::uint64_t stepN = g_stepCount.load();
        const double meanStep = stepN ? (double)g_stepSumMicros.load() / (double)stepN / 1000.0 : 0.0;
        const double maxStep  = (double)g_stepMaxMicros.load() / 1000.0;
        auto pct = [&](double p) -> double {
            if (!stepN) return 0.0;
            const std::uint64_t target = (std::uint64_t)((double)stepN * p);
            std::uint64_t acc = 0;
            for (int i = 0; i <= kStepBuckets; ++i) {
                acc += g_stepHist[i].load();
                if (acc >= target) return (i >= kStepBuckets) ? (kStepBuckets * kStepBucketMs) : ((i + 1) * kStepBucketMs);
            }
            return maxStep;
        };
        const double p95 = pct(0.95), p99 = pct(0.99);
        logger::info("==================== PPB perf REPORT ====================");
        if (stepN) {
            logger::info("Diag STEP (0xDFB722 hkpWorld::stepDeltaTime): n={} mean={:.4f}ms p95={:.4f}ms p99={:.4f}ms max={:.4f}ms",
                         stepN, meanStep, p95, p99, maxStep);
        } else {
            logger::info("Diag STEP: NO SAMPLES — physics-step hook not installed (see the InstallPhysicsStepHook log line) "
                         "OR no physics ran while armed. Contact gate below is independent of this.");
        }
        logger::info("Diag STEPS/FRAME: [0]={} [1]={} [2]={} [3]={} [4]={} [5+]={} (frames={}) — any [2+] attributable to us "
                     "is the 70 Hz cliff; investigate.",
                     g_stepsPerFrame[0].load(), g_stepsPerFrame[1].load(), g_stepsPerFrame[2].load(),
                     g_stepsPerFrame[3].load(), g_stepsPerFrame[4].load(), g_stepsPerFrame[5].load(), g_frameCount.load());

        // ---- XP32 pose-conform cost (PPBHook.cpp atomics; reset when perf was armed) ----
        {
            std::uint64_t cf = 0, cs = 0, cm = 0;
            ArmIK::GetPoseConformStats(cf, cs, cm);
            if (cf) {
                logger::info("Diag CONFORM: fires={} mean={:.2f}us max={:.2f}us per drive (poseConform prep + inner "
                             "write; budget 50us — mitigate with poseConformEveryN)",
                             cf, (double)cs / (double)cf / 1000.0, (double)cm / 1000.0);
            } else {
                logger::info("Diag CONFORM: no conform-timed drives while armed (poseConform/poseConformDump off, "
                             "no driven actors, or only one-off map-build fires).");
            }
        }

        // ---- contact decimation (perfContactKeep, 2026-07-10) ----
        {
            const int           N      = ObjectHold::PerfContactKeepN();
            const std::uint64_t seen   = g_decimSeen.load(std::memory_order_relaxed);
            const std::uint64_t killed = g_decimKilled.load(std::memory_order_relaxed);
            logger::info("Diag DECIMATION: keepN={} ({}) candidates={} disabled={} ({:.1f}%) since arm",
                         N, N > 1 ? "ON: keep 1-in-N NEW points on NPC pairs" : "OFF", seen, killed,
                         seen ? 100.0 * (double)killed / (double)seen : 0.0);
        }

        // ---- contacts: scan the slot table ----
        std::int32_t maxPts = 0; bool maxExact = false;
        std::int64_t sumMax = 0; int pairsWithData = 0;
        double rMax = 0.0;
        std::vector<int> live;
        live.reserve(256);
        for (int i = 0; i < kNumSlots; ++i) {
            PairSlot& s = g_pairs[i];
            if (s.key.load(std::memory_order_relaxed) == 0) continue;
            const std::int32_t ml = s.maxLive.load(std::memory_order_relaxed);
            live.push_back(i);
            if (ml > 0) { sumMax += ml; ++pairsWithData; }
            if (ml > maxPts) { maxPts = ml; maxExact = s.maxFromExact.load(std::memory_order_relaxed); }
            const std::int32_t cp = s.maxChildPairs.load(std::memory_order_relaxed);
            if (cp >= 1 && ml > 0) { const double r = (double)ml / (double)cp; if (r > rMax) rMax = r; }
        }
        const double meanPtsPerPair = pairsWithData ? (double)sumMax / (double)pairsWithData : 0.0;

        const bool collCbLive = g_collisionsAdded.load() > 0;
        logger::info("Diag CONTACTS: contactPointEvents={} newPointEvents={} fullManifoldWalks={} collisionsAdded={} "
                     "collisionsRemoved={} droppedEvents={} childKeyOverflow={} pairsSeen={}",
                     g_contactPointEvents.load(), g_newPointEvents.load(), g_fullManifoldWalks.load(),
                     g_collisionsAdded.load(), g_collisionsRemoved.load(), g_droppedEvents.load(),
                     g_childKeyOverflow.load(), g_pairsSeen.load());
        logger::info("Diag CONTACTS type hist: TOI={} ExpandManifold={} Manifold={} ManifoldEndOfStep={} SavedContactPoint={}",
                     g_typeHist[0].load(), g_typeHist[1].load(), g_typeHist[2].load(), g_typeHist[3].load(), g_typeHist[4].load());
        {
            std::string tids;
            const int tn = g_threadCount.load();
            for (int i = 0; i < tn && i < 4; ++i) { char b[16]; std::snprintf(b, sizeof(b), "%u ", g_threadIds[i].load()); tids += b; }
            logger::info("Diag CONTACTS callback thread ids: [{}] (main-thread frame tick id logged by HIGGS; differing ids "
                         "mean Havok fires the callback multi-threaded — the counter is lock-free either way).", tids);
        }
        if (!collCbLive && g_contactPointEvents.load() > 500) {
            logger::info("Diag CONTACTS WARNING: collisionsAdded==0 after {} contact events — the collision-callback world "
                         "extension is not installed (PLANCK absent?). newPoints never resets, so maxPointsInOnePair is a "
                         "MONOTONIC upper bound (still safe-direction; over-reports).", g_contactPointEvents.load());
        }

        const char* exactTag = maxExact ? "EXACT" : "UPPER-BOUND";
        const char* gateVerdict = (maxPts <= 128) ? "GREEN(<=128)" : (maxPts <= 160) ? "AMBER(<=160)" : (maxPts <= 200) ? "AMBER(<=200)" : "RED(>200)";
        logger::info("Diag SHIP GATE: maxPointsInOnePair = {} [{}]  ->  {}   (mean points/pair={:.2f} over {} pairs)",
                     maxPts, exactTag, gateVerdict, meanPtsPerPair, pairsWithData);

        // top-5 offending pairs
        std::sort(live.begin(), live.end(), [](int a, int b) {
            return g_pairs[a].maxLive.load(std::memory_order_relaxed) > g_pairs[b].maxLive.load(std::memory_order_relaxed);
        });
        const int topN = (int)std::min<std::size_t>(live.size(), 5);
        for (int i = 0; i < topN; ++i) {
            PairSlot& s = g_pairs[live[i]];
            const std::int32_t ml = s.maxLive.load(std::memory_order_relaxed);
            const std::int32_t cp = s.maxChildPairs.load(std::memory_order_relaxed);
            const double r = cp >= 1 ? (double)ml / (double)cp : 0.0;
            logger::info("Diag TOP{}: {}  maxPts={} [{}] childPairs={} r={:.2f}",
                         i + 1, PairLabel(s.filterA, s.filterB), ml,
                         s.maxFromExact.load() ? "exact" : "UB", cp, r);
        }

        // projection table — the actual deliverable
        const double rProj = (rMax > 0.0) ? rMax : 4.0;   // fall back to the structural bound if unmeasured
        const bool   rMeasured = (rMax > 0.0);
        logger::info("Diag PROJECTION (r = points-per-child-pair; using r_max={:.2f} [{}], structural bound r=4):",
                     rProj, rMeasured ? "measured" : "no multi-child pair seen -> structural 4");
        auto proj = [&](const char* name, int pairs) {
            const double pm = pairs * rProj;
            const double p4 = pairs * 4.0;
            const char* vm = pm <= 128 ? "GREEN" : pm <= 200 ? "AMBER" : "RED";
            const char* v4 = p4 <= 128 ? "GREEN" : p4 <= 200 ? "AMBER" : "RED";
            logger::info("Diag PROJECT {:<22} {:>3} child-pairs -> {:>4.0f}/256 [{}] @r_max ; {:>4.0f}/256 [{}] @r=4",
                         name, pairs, pm, vm, p4, v4);
        };
        proj("COM21 x Spine2(11)", 231);
        proj("COM21 x COM21 (cross)", 441);
        proj("Spine0(11) x Spine2(11)", 121);
        proj("COM21 x Calf(4)", 84);
        proj("COM21 x Hand(3)", 63);
        logger::info("Diag DECISION: COM@21 intra-actor needs r_max < {:.3f}; cross-actor COM x COM needs r_max < {:.3f}. "
                     "If maxPointsInOnePair > 200 in ANY scenario -> do NOT bake COM at 21 (cut per Report §7).",
                     256.0 / 231.0, 256.0 / 441.0);
        logger::info("==================== end PPB perf REPORT ====================");

        std::snprintf(out, outSz,
                      "PPB perf: maxPointsInOnePair=%d [%s] (RED>200) meanStep=%.3fms p95=%.3f max=%.3f frames=%llu "
                      "steps=%llu dropped=%llu r_max=%.2f%s -> COM21xSpn2 231=%.0f/256 [%s]; COMxCOM 441=%.0f/256 [%s]. "
                      "Full dump in PPB.log.",
                      maxPts, exactTag, meanStep, p95, maxStep,
                      (unsigned long long)g_frameCount.load(), (unsigned long long)stepN,
                      (unsigned long long)g_droppedEvents.load(), rProj, rMeasured ? "" : "(struct)",
                      231 * rProj, (231 * rProj <= 200 ? "OK" : "RED"),
                      441 * rProj, (441 * rProj <= 200 ? "OK" : "RED"));
    }

}  // anonymous namespace

// ============================================================================
//  PUBLIC API
// ============================================================================
namespace Diag {

    // ── ENGINE-TRUTH WEAPON CONTACTS: main-thread surface (2026-08-01) ──────────────────
    void PublishWeaponBodies(void* rightBody, void* leftBody)
    {
        g_wpnBody[0].store(reinterpret_cast<std::uintptr_t>(rightBody), std::memory_order_relaxed);
        g_wpnBody[1].store(reinterpret_cast<std::uintptr_t>(leftBody),  std::memory_order_relaxed);
    }

    // Drain everything recorded since the last call. Returns the count written to out[].
    int DrainWeaponContacts(WeaponContact* out, int max)
    {
        static std::uint32_t s_read = 0;
        const std::uint32_t w = g_wpnWrite.load(std::memory_order_acquire);
        if (w == s_read) return 0;
        // never walk more than the ring holds (a burst can outrun us; newest wins)
        if (w - s_read > (std::uint32_t)kWpnHits) s_read = w - (std::uint32_t)kWpnHits;
        int n = 0;
        for (std::uint32_t i = s_read; i != w && n < max; ++i) {
            const WpnHit& h = g_wpnHits[i % kWpnHits];
            if (h.stamp.load(std::memory_order_acquire) != i + 1) continue;   // torn/overwritten
            out[n].otherBody = reinterpret_cast<void*>(h.other.load(std::memory_order_relaxed));
            out[n].child     = h.child.load(std::memory_order_relaxed);
            out[n].wand      = (int)h.wand.load(std::memory_order_relaxed);
            const std::uint32_t db = h.distBits.load(std::memory_order_relaxed);
            float d = 0.f; std::memcpy(&d, &db, sizeof d);      // main thread: safe to be a float
            out[n].distHavok = d;
            ++n;
        }
        s_read = w;
        return n;
    }

    // Drain the hand-contact ring (2026-09-07). Same shape as DrainWeaponContacts; additionally
    // publishes its cursor so the collision thread's dedupe knows the last stamp was consumed.
    int DrainHandContacts(HandContact* out, int max)
    {
        static std::uint32_t s_read = 0;
        const std::uint32_t w = g_handWrite.load(std::memory_order_acquire);
        if (w == s_read) return 0;
        if (w - s_read > (std::uint32_t)kHandHits) s_read = w - (std::uint32_t)kHandHits;
        int n = 0;
        for (std::uint32_t i = s_read; i != w && n < max; ++i) {
            const HandHit& h = g_handHits[i % kHandHits];
            if (h.stamp.load(std::memory_order_acquire) != i + 1) continue;   // torn/overwritten
            out[n].npcBody    = reinterpret_cast<void*>(h.npc.load(std::memory_order_relaxed));
            out[n].playerBody = reinterpret_cast<void*>(h.player.load(std::memory_order_relaxed));
            out[n].child      = h.child.load(std::memory_order_relaxed);
            out[n].part       = (int)h.part.load(std::memory_order_relaxed);
            out[n].src        = (int)h.src.load(std::memory_order_relaxed);
            out[n].awayMask   = h.away.load(std::memory_order_relaxed);
            ++n;
        }
        s_read = w;
        g_handReadPub.store(w, std::memory_order_release);   // the collision thread may stamp the pair again
        return n;
    }

    int DrainNpcPairs(NpcPairEvent* out, int max, std::uint32_t& a_lost)
    {
        static std::uint32_t s_read = 0;
        a_lost = 0;
        const std::uint32_t w = g_npcPairWrite.load(std::memory_order_acquire);
        if (w == s_read) return 0;
        if (w - s_read > (std::uint32_t)kNpcPairHits) {
            a_lost += w - s_read - (std::uint32_t)kNpcPairHits;
            s_read = w - (std::uint32_t)kNpcPairHits;
        }
        int n = 0;
        for (std::uint32_t i = s_read; i != w; ++i) {
            const NpcPairHit& h = g_npcPairHits[i % kNpcPairHits];
            if (n >= max || h.stamp.load(std::memory_order_acquire) != i + 1) { ++a_lost; continue; }
            NpcPairEvent& e = out[n];
            e.bodyA = reinterpret_cast<void*>(h.a.load(std::memory_order_relaxed));
            e.bodyB = reinterpret_cast<void*>(h.b.load(std::memory_order_relaxed));
            e.fa    = h.fa.load(std::memory_order_relaxed);
            e.fb    = h.fb.load(std::memory_order_relaxed);
            e.kind  = (int)h.kind.load(std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_acquire);
            if (h.stamp.load(std::memory_order_relaxed) != i + 1) { ++a_lost; continue; }
            ++n;
        }
        s_read = w;
        return n;
    }

    void HandStampCensus(std::uint32_t& pairs, std::uint32_t& lastA56, std::uint32_t& lastB, std::uint32_t& stamps)
    {
        pairs   = g_l56Pairs.load(std::memory_order_relaxed);
        lastA56 = g_l56LastA.load(std::memory_order_relaxed);
        lastB   = g_l56LastB.load(std::memory_order_relaxed);
        stamps  = g_handStamps.load(std::memory_order_relaxed);
    }

    bool Armed() { return g_armed.load(std::memory_order_relaxed); }

    void OnPhysicsStep(double stepMs) {
        if (!g_armed.load(std::memory_order_relaxed)) return;
        g_stepsThisFrame.fetch_add(1, std::memory_order_relaxed);
        g_stepCount.fetch_add(1, std::memory_order_relaxed);
        const std::uint64_t micros = (std::uint64_t)(stepMs * 1000.0 + 0.5);
        g_stepSumMicros.fetch_add(micros, std::memory_order_relaxed);
        std::uint64_t prev = g_stepMaxMicros.load(std::memory_order_relaxed);
        while (micros > prev && !g_stepMaxMicros.compare_exchange_weak(prev, micros, std::memory_order_relaxed)) {}
        std::uint64_t bprev = g_benchMaxMicros.load(std::memory_order_relaxed);
        while (micros > bprev && !g_benchMaxMicros.compare_exchange_weak(bprev, micros, std::memory_order_relaxed)) {}
        int b = (int)(stepMs / kStepBucketMs);
        if (b < 0) b = 0; if (b > kStepBuckets) b = kStepBuckets;
        g_stepHist[b].fetch_add(1, std::memory_order_relaxed);
    }

    void OnFrame() {
        if (!g_armed.load(std::memory_order_relaxed)) return;
        std::uint32_t s = g_stepsThisFrame.exchange(0, std::memory_order_relaxed);
        if (s > 5) s = 5;
        g_stepsPerFrame[s].fetch_add(1, std::memory_order_relaxed);
        g_frameCount.fetch_add(1, std::memory_order_relaxed);
    }

    void RegisterFrameCallback() {
        if (g_frameCbRegistered) return;
        auto* h = Interop::GetHiggs();
        if (!h) {
            logger::info("Diag: HIGGS interface absent — steps/frame histogram unavailable (perf still measures step ms + contacts).");
            return;
        }
        h->AddPostVrikPostHiggsCallback(&Diag::OnFrame);
        g_frameCbRegistered = true;
        logger::info("Diag: frame boundary wired to HIGGS AddPostVrikPostHiggsCallback (steps/frame live).");
    }

    bool BenchOwns() { return g_benchOwns.load(std::memory_order_relaxed); }

    bool BenchArm() {
        if (g_benchOwns.load(std::memory_order_relaxed)) return true;
        if (g_armed.load(std::memory_order_relaxed)) return false;
        ResetCounters();
        RegisterFrameCallback();          // retry: HIGGS may have arrived after kDataLoaded
        g_benchMaxMicros.store(0, std::memory_order_relaxed);
        g_benchOwns.store(true, std::memory_order_relaxed);
        g_armed.store(true, std::memory_order_relaxed);
        logger::info("========== PPB hsbperf: the step timer + contact counters are ARMED by the Havok breast bench ==========");
        return true;
    }

    void BenchDisarm() {
        if (!g_benchOwns.exchange(false, std::memory_order_relaxed)) return;
        g_armed.store(false, std::memory_order_relaxed);
        logger::info("========== PPB hsbperf: the step timer + contact counters are DISARMED ==========");
    }

    void BenchWindowStart() {
        auto& b = g_benchBase;
        b.steps     = g_stepCount.load(std::memory_order_relaxed);
        b.sumMicros = g_stepSumMicros.load(std::memory_order_relaxed);
        b.frames    = g_frameCount.load(std::memory_order_relaxed);
        for (int i = 0; i < 6; ++i) b.spf[i] = g_stepsPerFrame[i].load(std::memory_order_relaxed);
        for (int i = 0; i <= kStepBuckets; ++i) b.hist[i] = g_stepHist[i].load(std::memory_order_relaxed);
        b.contactPoints = g_contactPointEvents.load(std::memory_order_relaxed);
        b.newPoints     = g_newPointEvents.load(std::memory_order_relaxed);
        b.added         = g_collisionsAdded.load(std::memory_order_relaxed);
        b.removed       = g_collisionsRemoved.load(std::memory_order_relaxed);
        b.dropped       = g_droppedEvents.load(std::memory_order_relaxed);
        g_benchMaxMicros.store(0, std::memory_order_relaxed);
    }

    void BenchWindowRead(BenchNumbers& o) {
        const auto& b = g_benchBase;
        o = BenchNumbers{};
        o.steps  = g_stepCount.load(std::memory_order_relaxed) - b.steps;
        o.frames = g_frameCount.load(std::memory_order_relaxed) - b.frames;
        for (int i = 0; i < 6; ++i) o.spf[i] = g_stepsPerFrame[i].load(std::memory_order_relaxed) - b.spf[i];
        const std::uint64_t sum = g_stepSumMicros.load(std::memory_order_relaxed) - b.sumMicros;
        o.meanMs = o.steps ? (double)sum / (double)o.steps / 1000.0 : 0.0;
        o.maxMs  = (double)g_benchMaxMicros.load(std::memory_order_relaxed) / 1000.0;
        static std::uint64_t h[kStepBuckets + 1];   // main thread only
        std::uint64_t n = 0;
        for (int i = 0; i <= kStepBuckets; ++i) { h[i] = g_stepHist[i].load(std::memory_order_relaxed) - b.hist[i]; n += h[i]; }
        auto pct = [&](double p) -> double {
            if (!n) return 0.0;
            const std::uint64_t target = (std::uint64_t)((double)n * p);
            std::uint64_t acc = 0;
            for (int i = 0; i <= kStepBuckets; ++i) {
                acc += h[i];
                if (acc >= target) return (i >= kStepBuckets) ? (kStepBuckets * kStepBucketMs) : ((i + 1) * kStepBucketMs);
            }
            return o.maxMs;
        };
        o.p50 = pct(0.50); o.p95 = pct(0.95); o.p99 = pct(0.99);
        o.contactPoints = g_contactPointEvents.load(std::memory_order_relaxed) - b.contactPoints;
        o.newPoints     = g_newPointEvents.load(std::memory_order_relaxed) - b.newPoints;
        o.added         = g_collisionsAdded.load(std::memory_order_relaxed) - b.added;
        o.removed       = g_collisionsRemoved.load(std::memory_order_relaxed) - b.removed;
        o.dropped       = g_droppedEvents.load(std::memory_order_relaxed) - b.dropped;
    }

    void OnPreDrive(RE::Actor* actor) {
        // The listener must be live for the perf counters, for contact decimation, AND (2026-08-01)
        // for ENGINE-TRUTH WEAPON CONTACTS — which are a gameplay feature, not a diagnostic, so
        // apiTouch arms it in ordinary play. Without this the contact callback never ran outside
        // a `perf` session and the whole weapon-contact path was dead code (caught first test).
        if (g_armed.load(std::memory_order_relaxed) || ObjectHold::PerfContactKeepN() > 1
            || ObjectHold::ApiTouchEnabled())
            EnsureContactListener(actor);
        ApplyPendingSpike(actor);   // internally gated (lodSpike + matching FormID request)
    }

    void TogglePerf(RE::Actor* selected, char* out, std::size_t outSz) {
        if (g_benchOwns.load(std::memory_order_relaxed)) {
            std::snprintf(out, outSz, "PPB perf: the Havok breast bench (hsbperf) owns the step timer right now - wait for it to finish, or type 'hsbperf' to stop it.");
            return;
        }
        if (!g_armed.load(std::memory_order_relaxed)) {
            ResetCounters();
            RegisterFrameCallback();                       // retry: HIGGS may have arrived after kDataLoaded
            RE::hkpWorld* world = nullptr;
            if (selected) {
                DumpCensus(selected);
                if (auto* cell = selected->GetParentCell())
                    if (auto* bhk = cell->GetbhkWorld()) world = bhk->GetWorld1();
            }
            if (world) DumpCollisionFilter(world);
            g_armed.store(true, std::memory_order_relaxed);
            logger::info("========== PPB perf ARMED (contact counter + step timer live). Run the scenario, then 'perf' again. ==========");
            std::snprintf(out, outSz,
                          "PPB perf ARMED — counters reset%s. Run the scenario, then type 'perf' again to dump maxPointsInOnePair + step ms.",
                          selected ? ", census+filter dumped to PPB.log" : " (NO NPC selected: census/filter skipped — click one before arming)");
        } else {
            g_armed.store(false, std::memory_order_relaxed);
            DumpReport(out, outSz);
            logger::info("========== PPB perf DISARMED — full report dumped to PPB.log. ==========");
        }
    }

    void CapDisRequest(RE::Actor* actor, int slot, std::uint32_t mask, char* out, std::size_t outSz) {
        if (!actor) { std::snprintf(out, outSz, "capdis: click an NPC in the console first, then: capdis <slot> <mask>"); return; }
        if (slot < 0 || slot > 11) { std::snprintf(out, outSz, "capdis: slot must be 0..11 (8 = R Thigh); the mask reaches children 0..31"); return; }
        if (!ObjectHold::LodSpikeEnabled()) {
            std::snprintf(out, outSz, "capdis: SAFETY GATE — set 'lodSpike 1' in PPB_tuning.txt first, then retry. Nothing recorded.");
            return;
        }
        {
            std::lock_guard<std::mutex> g(g_spikeMx);
            g_spike.formId = actor->GetFormID();
            g_spike.slot   = slot;
            g_spike.mask   = mask;
            g_spike.pending = true;
        }
        logger::info("capdis REQUEST recorded: actor {:08X} slot {} mask=0x{:X} — applies on the next pre-drive fire "
                     "(deferred, world-locked, main thread).", actor->GetFormID(), slot, mask);
        std::snprintf(out, outSz,
                      "capdis: queued slot %d mask 0x%X on %08X. Applies next frame (watch PPB.log). "
                      "mask bit i set = child i DISABLED; mask 0 = re-enable all.", slot, mask, actor->GetFormID());
    }

    void ClearOnLoad() {
        s_ctcWorld = nullptr;                              // the Havok world is rebuilt across a load
        g_ctc.world = nullptr;
        std::lock_guard<std::mutex> g(g_spikeMx);
        g_spike.pending = false;
    }
}
