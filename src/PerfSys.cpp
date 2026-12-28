// PerfSys.cpp - the frame master: the order in which PPB's systems run each frame, and the collision filter
#include "PCH.h"
#include "PerfSys.h"
#include "Tuning.h"        // ObjectHold::Perf* accessors
#include "WdRule.h"
#include "DismemberGuard.h"
#include "Interop.h"       // Interop::GetHiggs / IsActorGrabbedByPlayer
#include "HiggsInterface.h"
#include "NpcFingerTest.h" // NpcFinger::FilterDecision/OnFrame — spliced into FilterCB + the frame lambda
#include "PoseSmooth.h"
#include "HandBox.h"
#include "FsmpLink.h"
#include "PpbApi.h"
#include "DeviceGesture.h"
#include "HoldPool.h"
#include "HiggsDropTag.h"
#include "HandStop.h"
#include "PushStep.h"       // HandBox::FilterDecision/OnFrame/RegisterHiggs — same splice points
#include "Orifice.h"      // Orifice::Sweep — the gate-independent teardown (see the lambda below)
#include "RayTel.h"       // RayTel::OnFrame — raycast/query telemetry arm + 1 Hz report (knob-gated, ships OFF)
#include "breast/Softbody.h"
#include "breast/OwnSkin.h"
#include "breast/SkinMesh.h"
#include "WeaponSwing.h"
#include "butt/HavokButt.h"
#include "tail/HavokTail.h"
#include "shlong/HavokShlong.h"
#include "lips/HavokLips.h"
#include "pelvis/HavokPelvis.h"
#include "OStrandsLink.h"
#include "LegSet.h"
#include "WcBody.h"
#include "RigWorld.h"
#include "breast/PrivateWorld.h"
#include "PpbCheck.h"
#include "PcwCheck.h"
#include "MtpProbe.h"
#include "FrameLanes.h"
#include "PerfCut.h"
#include "TestSeq.h"
#include "EpochRule.h"
#include "PPBHook.h"
#include "HavokMeter.h"
#include "HopLog.h"
#include "NodeMemo.h"
#include "AirMovers.h"

#include <atomic>
#include <iterator>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <string>
#include <thread>
#ifndef NOMINMAX
#   define NOMINMAX
#endif
#include <Windows.h>
#include <DbgHelp.h>
#pragma comment(lib, "Dbghelp.lib")

namespace logger = SKSE::log;

namespace {

    // ─────────────────────────────────────────────────────────────────────
    //  filterInfo bit layout (Diag.cpp conventions, Report 11 §5.2)
    // ─────────────────────────────────────────────────────────────────────
    inline unsigned      FilterPart(std::uint32_t f)  { return (f >> 8) & 0x1F; }
    inline std::uint32_t FilterGroup(std::uint32_t f) { return f >> 16; }
    constexpr std::uint32_t kBit15 = 0x8000u;   // ragdoll-adjacency convention bit

    // ─────────────────────────────────────────────────────────────────────
    //  hot-path caches for the comparison callback (updated OnFrame; the
    //  callback may run on a physics thread — atomics only, no locks)
    // ─────────────────────────────────────────────────────────────────────
    std::atomic<bool> g_cbSelfThigh{ false };
    std::atomic<bool> g_cbCrossPelvis{ false };
    std::atomic<bool> g_cbLoggedFirstSelf{ false };
    std::atomic<bool> g_cbLoggedFirstCross{ false };
    bool g_higgsRegistered = false;

    using CFRes = Higgs::IHiggsInterface001::CollisionFilterComparisonResult;

    void MtpStepLine() {
        if (!MtpProbe::g_armed) return;
        static auto          s_t0    = std::chrono::steady_clock::now();
        static std::uint64_t s_steps = 0, s_thr = 0;
        const auto           now     = std::chrono::steady_clock::now();
        if (now - s_t0 < std::chrono::seconds(10)) return;
        s_t0 = now;
        const std::uint64_t st = MtpProbe::g_steps.load(std::memory_order_relaxed), th = MtpProbe::g_threaded.load(std::memory_order_relaxed);
        const std::uint64_t ds = st - s_steps, dth = th - s_thr;
        s_steps = st;
        s_thr   = th;
        std::uint32_t forced = 0;
        const int     path   = PpbBreast::PrivateWorld::MtpPath(nullptr, nullptr, &forced);
        logger::info("MTP STEP (10 s): {} game Havok steps, {} of them with the game's filter asked from another thread = run on several threads ({:.0f} %) | "
                     "private worlds built as type 2 this session {} | the engine worker's router call: {}", ds, dth,
                     ds ? 100.0 * static_cast<double>(dth) / static_cast<double>(ds) : 0.0, forced,
                     path == 1 ? "Multithreaded Physics NG's hook (accepted, pcwWithMtp 1)" : path == 0 ? "the game's own" : "not read yet");
    }

    CFRes FilterCB(void*, std::uint32_t infoA, std::uint32_t infoB)
    {

        MtpProbe::FilterNote();

        if (LegSet::FilterDecision(infoA, infoB) == 2) return CFRes::Ignore;

        WcBody::NoteFilterAsk(infoA, infoB);

        if (const CFRes b = PpbBreast::Softbody::Filter(infoA, infoB); b != CFRes::Continue) return b;

        if (int d = PpbButt::FilterDecision(infoA, infoB))
            return d == 1 ? CFRes::Collide : CFRes::Ignore;

        if (int d = PpbTail::FilterDecision(infoA, infoB))
            return d == 1 ? CFRes::Collide : CFRes::Ignore;

        if (int d = PpbShlong::FilterDecision(infoA, infoB))
            return d == 1 ? CFRes::Collide : CFRes::Ignore;

        if (int d = PpbWeapon::FilterDecision(infoA, infoB))
            return d == 1 ? CFRes::Collide : CFRes::Ignore;
        // NPC FINGER TEST + HAND BOXES (2026-07-09): spliced AHEAD of the perf rules —
        // first non-Continue wins in HIGGS's dispatch, so a finger/box decision must
        // preempt the thigh/pelvis logic below. Both early-out on one relaxed "live"
        // atomic each, so the idle cost is 2 loads + compares.
        if (int d = NpcFinger::FilterDecision(infoA, infoB))
            return d == 1 ? CFRes::Collide : CFRes::Ignore;
        if (int d = HandBox::FilterDecision(infoA, infoB))
            return d == 1 ? CFRes::Collide : CFRes::Ignore;

        // ⚠ NEVER log from this callback: it runs on Havok's multithreaded collision
        // threads through HIGGS's trampoline — fmt/spdlog SIMD spills fault on the
        // misaligned stack there (PROVEN CTD 2026-07-09, NpcFinger::FilterDecision).
        // Flags only; OnFrame (main thread) reports them.
        if ((infoA ^ infoB) & 0xFFFF0000u) {
            // cross-group (two different actors / actor-vs-world)
            if (g_cbCrossPelvis.load(std::memory_order_relaxed)
                && (infoA & kBit15) && (infoB & kBit15)
                && FilterPart(infoA) == 2 && FilterPart(infoB) == 2) {   // COM/Spn0 alias
                g_cbLoggedFirstCross.store(true, std::memory_order_relaxed);
                return CFRes::Ignore;
            }
            return CFRes::Continue;
        }
        // same system group (one actor's own bodies). PLANCK already returned
        // Continue for these only while it has self-collision ON for the actor.
        if (!g_cbSelfThigh.load(std::memory_order_relaxed)) return CFRes::Continue;
        if (!(infoA & kBit15) || !(infoB & kBit15)) return CFRes::Continue;
        const unsigned pa = FilterPart(infoA), pb = FilterPart(infoB);
        if ((pa == 8 && pb == 14) || (pa == 14 && pb == 8)) {            // LThigh x RThigh
            g_cbLoggedFirstSelf.store(true, std::memory_order_relaxed);
            return CFRes::Ignore;
        }
        return CFRes::Continue;
    }

    // ─────────────────────────────────────────────────────────────────────
    //  LOD: the 17 list bodies + per-tier child KEEP budgets (incl. child 0)
    //  REDUCED keeps the LOWEST child indices (build order ~ spread order).
    // ─────────────────────────────────────────────────────────────────────
    struct SlotBudget { const char* node; std::uint8_t keepP50, keepP80; };
    constexpr SlotBudget kLists[] = {
        { "NPC COM [COM ]",          8, 4 },
        { "NPC Spine [Spn0]",        5, 3 },
        { "NPC Spine1 [Spn1]",       5, 3 },
        { "NPC Spine2 [Spn2]",       5, 3 },
        { "NPC Head [Head]",         5, 3 },
        { "NPC R Thigh [RThg]",      4, 2 },
        { "NPC L Thigh [LThg]",      4, 2 },
        { "NPC R Calf [RClf]",       3, 2 },
        { "NPC L Calf [LClf]",       3, 2 },
        { "NPC R Foot [Rft ]",       3, 2 },
        { "NPC L Foot [Lft ]",       3, 2 },
        { "NPC R UpperArm [RUar]",   3, 2 },
        { "NPC L UpperArm [LUar]",   3, 2 },
        { "NPC R Forearm [RLar]",    2, 2 },
        { "NPC L Forearm [LLar]",    2, 2 },
        { "NPC R Hand [RHnd]",       2, 2 },
        { "NPC L Hand [LHnd]",       2, 2 },
    };
    constexpr int kNumLists = (int)std::size(kLists);

    enum class Tier : std::uint8_t { Full = 0, Reduced = 1, Core = 2 };
    const char* TierName(Tier t) { return t == Tier::Full ? "FULL" : t == Tier::Reduced ? "REDUCED" : "CORE"; }

    int KeepFor(Tier t, int slot, int preset, int nChildren) {
        if (t == Tier::Full) return nChildren;
        if (t == Tier::Core) return 1;
        const int k = (preset >= 80 && preset != 90) ? kLists[slot].keepP80 : kLists[slot].keepP50;
        return k < nChildren ? k : nChildren;   // P90 REDUCED uses the P50 budgets
    }

    // ─────────────────────────────────────────────────────────────────────
    //  per-actor state (main-thread maps; mutex only vs ClearOnLoad)
    // ─────────────────────────────────────────────────────────────────────
    struct ActorState {
        Tier          tier{ Tier::Full };       // last COMMITTED tier
        Tier          pendingTier{ Tier::Full };
        int           pendingFrames{ 0 };
        bool          transitionDone{ true };   // staged apply finished?
        bool          held{ false };
        float         dist{ 1.0e9f };
        std::uint64_t lastSeenFrame{ 0 };
        std::uint64_t lastAuditFrame{ 0 };
    };
    std::mutex g_mx;
    std::unordered_map<std::uint32_t, ActorState> g_state;
    std::atomic<std::uint64_t> g_frame{ 0 };
    // elected in OnFrame from last frame's stamps. Atomic (2026-07-09): the new
    // NearestDrivenId() accessor is read from NpcFingerTest outside g_mx.
    std::atomic<std::uint32_t> g_nearestId{ 0 };
    bool          g_twoHeld = false;
    bool          g_loggedPresetOnce = false;

    // ─────────────────────────────────────────────────────────────────────
    //  list-mutation primitives (byte-faithful to Diag.cpp's verified copies;
    //  see 11_ListShape_Performance.md — keep in sync with Diag)
    // ─────────────────────────────────────────────────────────────────────
    inline bool DisableChildInline(RE::hkpListShape* l, std::uint32_t i) {
        const std::uint32_t word = i >> 5, bit = 1u << (i & 31);
        const std::uint32_t old = l->enabledChildren[word], nw = old & ~bit;
        if (nw == old) return false;
        l->enabledChildren[word] = nw;
        ++l->numDisabledChildren;
        return true;
    }
    inline bool EnableChildInline(RE::hkpListShape* l, RE::hkpCollidable* col, std::uint32_t i, bool relaxed) {
        // capacity refusal (review F5): the world-add AABB cache was sized from
        // getNumChildShapes() — growing past it corrupts. Relaxed only for
        // out-of-world bodies (no live BVD consumer).
        if (!relaxed && col && col->boundingVolumeData.capacityChildShapeAabbs < (std::uint32_t)l->childInfo.size())
            return false;
        const std::uint32_t word = i >> 5, bit = 1u << (i & 31);
        const std::uint32_t old = l->enabledChildren[word], nw = old | bit;
        if (nw == old) return false;
        l->enabledChildren[word] = nw;
        --l->numDisabledChildren;
        return true;
    }
    inline void InvalidateBvd(RE::hkpCollidable* col) {
        col->boundingVolumeData.min[0] = 1;
        col->boundingVolumeData.max[0] = 0;
    }
    bool AuditList(const RE::hkpListShape* list) {
        const int n = list->childInfo.size();
        int cleared = 0;
        for (int i = 0; i < n && i < 256; ++i)
            if (!(list->enabledChildren[i >> 5] & (1u << (i & 31)))) ++cleared;
        return cleared == (int)list->numDisabledChildren;
    }

    struct BodyRes { RE::hkpRigidBody* rb{}; RE::hkpCollidable* col{}; const RE::hkpShape* shape{}; };
    BodyRes ResolveBody(RE::Actor* actor, const char* node) {   // Diag's chain, never allocates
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

    // Apply `tier` to every list body of `actor`. Enables are staged (≤ stageBits
    // per body per call). Returns true when the actor fully matches the tier.
    bool ApplyTier(RE::Actor* actor, Tier tier, int preset, int stageBits, bool relaxedEnable)
    {
        auto* cell = actor->GetParentCell();
        auto* bhk  = cell ? cell->GetbhkWorld() : nullptr;
        if (!bhk && !relaxedEnable) return false;             // no world to lock — try again later

        bool complete = true;
        // one lock for the whole actor (same guard class as Diag::ApplyPendingSpike)
        std::optional<RE::BSWriteLockGuard> lk;
        if (bhk) lk.emplace(bhk->worldLock);

        for (int s = 0; s < kNumLists; ++s) {
            BodyRes r = ResolveBody(actor, kLists[s].node);
            if (!r.rb || !r.col || !r.shape || r.shape->type != RE::hkpShapeType::kList)
                continue;                                     // e.g. body not built yet — skip quietly
            auto* list = const_cast<RE::hkpListShape*>(static_cast<const RE::hkpListShape*>(r.shape));
            const std::int32_t n = list->childInfo.size();
            if (n < 1 || n > 32) continue;
            const int keep = KeepFor(tier, s, preset, (int)n);

            const std::uint32_t enBefore = list->enabledChildren[0];
            const std::uint16_t ndBefore = list->numDisabledChildren;
            bool changed = false;
            int  enables = 0;
            for (std::int32_t i = 0; i < n; ++i) {
                const bool want = (i < keep);
                if (want) {
                    // staged enables (review F6): never materialize a full envelope in one frame
                    if (!(list->enabledChildren[0] & (1u << i))) {
                        if (enables >= stageBits) { complete = false; continue; }
                        if (EnableChildInline(list, r.col, (std::uint32_t)i, relaxedEnable)) { ++enables; changed = true; }
                        else if (r.col->boundingVolumeData.capacityChildShapeAabbs < (std::uint32_t)n) {
                            // review F5(c): capacity got stamped while reduced — clamp + shout once per audit window
                            complete = true;   // nothing more we can do this pass
                            logger::error("PERF LOD {:08X} '{}': BVD capacity {} < {} children — enable clamped "
                                          "(will self-repair on next 3D reload)", actor->GetFormID(), kLists[s].node,
                                          r.col->boundingVolumeData.capacityChildShapeAabbs, n);
                            break;
                        }
                    }
                } else {
                    if (DisableChildInline(list, (std::uint32_t)i)) changed = true;
                }
            }
            if (changed) {
                if (!AuditList(list)) {                       // rollback (word[0] snapshot; all lists ≤ 32)
                    list->enabledChildren[0]  = enBefore;
                    list->numDisabledChildren = ndBefore;
                    logger::error("PERF LOD {:08X} '{}': AUDIT FAILED — restored, LOD skipped this body",
                                  actor->GetFormID(), kLists[s].node);
                    continue;
                }
                InvalidateBvd(r.col);
            }
        }
        return complete;
    }

}   // namespace

namespace {
    std::atomic<std::int64_t> g_wdHbMs{ 0 };
    std::atomic<const char*>  g_wdStep{ "none" };
    std::atomic<bool>         g_wdStarted{ false };

    std::atomic<std::int64_t> g_wdDrawMs{ 0 };
    std::wstring              g_wdDir;

    std::int64_t WdNowMs()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    void WdStamp(char* buf, std::size_t n, const char* fmt)
    {
        const std::time_t t = std::time(nullptr);
        std::tm lt{};
        localtime_s(&lt, &t);
        std::strftime(buf, n, fmt, &lt);
    }

    void WdLine(const char* msg)
    {
        std::FILE* f = nullptr;
        if (_wfopen_s(&f, (g_wdDir + L"\\PPB_watchdog.log").c_str(), L"a") != 0 || !f) return;
        char ts[32];
        WdStamp(ts, sizeof ts, "%Y-%m-%d %H:%M:%S");
        std::fprintf(f, "[%s] %s\n", ts, msg);
        std::fclose(f);
    }

    bool WdDump(char* nameOut, std::size_t n)
    {
        char stamp[32];
        WdStamp(stamp, sizeof stamp, "%Y%m%d_%H%M%S");
        std::snprintf(nameOut, n, "PPB_hang_%s.dmp", stamp);
        const std::wstring path = g_wdDir + L"\\" + std::wstring(nameOut, nameOut + std::strlen(nameOut));
        HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        const auto type = static_cast<MINIDUMP_TYPE>(MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory |
                                                     MiniDumpWithHandleData | MiniDumpWithUnloadedModules);
        const BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), h, type, nullptr, nullptr, nullptr);
        CloseHandle(h);
        return ok != FALSE;
    }

    void WdLoop()
    {
        bool reported = false, dumped = false;
        bool         stillSaid = false;
        std::int64_t stillFrom = 0;
        std::int64_t pausedSeen = 0, stallFrom = 0, lastLine = 0;
        char line[512];
        for (;;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            const int mode = ObjectHold::HangWatch();
            const std::int64_t hb = g_wdHbMs.load(std::memory_order_relaxed);
            if (mode <= 0 || hb == 0) { reported = dumped = false; stillSaid = false; continue; }
            const std::int64_t now = WdNowMs();
            if (auto* ui = RE::UI::GetSingleton(); ui && ui->GameIsPaused()) pausedSeen = now;

            WdRule::In wdIn;
            wdIn.now        = now;
            wdIn.hb         = hb;
            wdIn.pausedSeen = pausedSeen;
            wdIn.drawn      = g_wdDrawMs.load(std::memory_order_relaxed);
            wdIn.drawnOn    = ObjectHold::HangWatchDrawnOn();
            const WdRule::Out wdOut = WdRule::Decide(wdIn);
            const std::int64_t alive = wdOut.alive;
            const std::int64_t silent = wdOut.silent;
            if (wdOut.worldStill && !stillSaid) {
                stillSaid = true;
                stillFrom = now - wdOut.gameSilent;
                std::snprintf(line, sizeof line,
                              "GAME WORLD STILL %.1f s while the main thread still draws frames (the last %.0f ms ago) - NOT a hang: a pause the game's "
                              "menu counter does not count (the SteamVR dashboard, the headset off, the window's focus ...) - no minidump (hangWatchDrawn 1)",
                              wdOut.gameSilent / 1000.0, static_cast<double>(now - wdIn.drawn));
                WdLine(line);
            } else if (stillSaid && wdOut.gameSilent < WdRule::kSilentMs) {
                stillSaid = false;
                std::snprintf(line, sizeof line, "game world moving again after %.1f s still (frames were drawn while it stood)", (now - stillFrom) / 1000.0);
                WdLine(line);
            }
            const char* step = g_wdStep.load(std::memory_order_relaxed);
            const bool inPpb = std::strcmp(step, "frame.exit") != 0;
            if (silent < 2000) {
                if (reported) {
                    std::snprintf(line, sizeof line, "main thread RESUMED after %.1f s silent (last PPB step marker '%s')",
                                  (now - stallFrom) / 1000.0, step);
                    WdLine(line);
                }
                reported = dumped = false;
                continue;
            }
            if (!reported) {
                reported = true; stallFrom = alive; lastLine = now;
                std::snprintf(line, sizeof line,
                              "MAIN THREAD SILENT %.1f s (game not paused) - %s '%s'", silent / 1000.0,
                              inPpb ? "INSIDE PPB's frame work, last step marker" :
                                      "OUTSIDE PPB (PPB's frame callback had finished) - last marker", step);
                WdLine(line);
            } else if (now - lastLine >= 5000) {
                lastLine = now;
                std::snprintf(line, sizeof line, "still silent %.1f s - last PPB step marker '%s'", silent / 1000.0, step);
                WdLine(line);
            }
            if (mode >= 2 && !dumped && silent >= 5000) {
                dumped = true;
                char name[64] = "?";
                const bool ok = WdDump(name, sizeof name);
                std::snprintf(line, sizeof line, ok ? "minidump written: %s (all thread stacks - send it for analysis)"
                                                    : "minidump FAILED (%s)", name);
                WdLine(line);
            }
        }
    }

    struct FrontClock {
        std::chrono::steady_clock::time_point at{};
        std::uint64_t                         frames{ 0 }, hits{ 0 }, first{ 0 };
        double                                us[3]{};
        bool                                  on{ false };
        double                                more[6]{};
    } g_front;
    struct FrontLap {
        double t{ 0.0 };
        bool   on{ false };
        void   Start() {
            on = TestSeq::Running();
            if (on) t = RigWorld::SeatsNowUs();
        }
        void End(int a_k) const {
            if (on) g_front.more[a_k] += RigWorld::SeatsNowUs() - t;
        }
    };
    void FrontFrame(const double (&a_us)[3])
    {
        const auto now = std::chrono::steady_clock::now();
        if (!g_front.on) {
            g_front       = FrontClock{};
            g_front.on    = true;
            g_front.at    = now;
            g_front.hits  = NodeMemo::g_hits;
            g_front.first = NodeMemo::g_first;
            return;
        }
        ++g_front.frames;
        for (int k = 0; k < 3; ++k) g_front.us[k] += a_us[k];
        if (now - g_front.at < std::chrono::seconds(10)) return;
        const double f = static_cast<double>(g_front.frames);
        logger::info("PERF FRONT (10 s): gate {:.1f} us, shaft {:.1f} us, scan {:.1f} us per frame | memo {:.1f} hits + {:.1f} first look-ups per frame | gate = the mouth gate, her eyes "
                     "and the finger rigs; scan = the whole touch API tick; {} frames, nodeMemo {} | test-only | (B114) more of it, us per frame: pose watch {:.1f}, heels' watch {:.1f}, "
                     "passengers' watch {:.1f}, Havok tail + tail scan {:.1f}, Havok breast (with the wait for PPB's workers and the PCW host's early half) {:.1f}, behind the start {:.1f}",
                     g_front.us[0] / f, g_front.us[1] / f, g_front.us[2] / f, static_cast<double>(NodeMemo::g_hits - g_front.hits) / f,
                     static_cast<double>(NodeMemo::g_first - g_front.first) / f, g_front.frames, PerfCut::Mode(ObjectHold::g_tune.nodeMemo),
                     g_front.more[0] / f, g_front.more[1] / f, g_front.more[2] / f, g_front.more[3] / f, g_front.more[4] / f, g_front.more[5] / f);
        g_front.on = false;
    }
}   // namespace

namespace PerfSys {

    void RegisterHiggs()
    {
        if (g_higgsRegistered) return;
        auto* h = Interop::GetHiggs();
        if (!h) return;                                        // retried at kDataLoaded
        h->AddCollisionFilterComparisonCallback(&FilterCB);

        h->AddPreVrikPreHiggsCallback([]() { PpbShlong::PreVrikCapture(); });
        h->AddPreVrikPostHiggsCallback([]() { PpbShlong::PreVrikHandWrite(); });
        PpbShlong::NoteHiggsSeats();
        h->AddPostVrikPostHiggsCallback([]() {
            PerfSys::MarkStep("frame.enter");
            FrameLanes::NoteFrameCallback(true);
            RigWorld::SeatB();
            FrontLap lap;
            lap.Start();
            PoseSmooth::OnFrame();
            lap.End(0);
            HopLog::OnFrame();
            JitRec::Frame();
            PerfSys::OnFrame();

            TestSeq::OnFrame();

            PcwCheck::OnFrame();
            PerfCut::Tick();

            PhysSteps::Tick();

            lap.Start();
            ArmIK::HeelRetOnFrame();
            lap.End(1);

            lap.Start();
            ArmIK::PassengerOnFrame();
            lap.End(2);
            ArmIK::CacheRootSweep();
            PpbEpoch::Sweep();
            const bool front = TestSeq::Running();
            double     frontUs[3]{};
            double     frontT = front ? RigWorld::SeatsNowUs() : 0.0;
            {
                const NodeMemo::Scope nodeMemo;
            NpcFinger::OnFrame();   // finger-rig frame counter + stale/retarget/knob-off destroys
            }
            if (front) frontUs[0] = RigWorld::SeatsNowUs() - frontT;

            const float dt = RE::GetSecondsSinceLastFrame();
            PpbAir::OnFrame(dt);

            lap.Start();
            PpbTail::OnFrame();
            lap.End(3);

            if (front) frontT = RigWorld::SeatsNowUs();
            PpbShlong::OnFrame(dt);
            if (front) frontUs[1] = RigWorld::SeatsNowUs() - frontT;
            FsmpLink::OnFrame();    // SMP-link deferred logging (stage 1)
            Orifice::Sweep();       // gate-independent teardown: restore any bone ring whose actor
                                    // stopped reaching the drive seam (dismembered, left the driven
                                    // set). Self-throttled; instant no-op while nothing is held.
            if (front) frontT = RigWorld::SeatsNowUs();
            PpbApi::OnFrame();      // touch API tick: scan, contact table, events, snapshot
            if (front) {
                frontUs[2] = RigWorld::SeatsNowUs() - frontT;
                FrontFrame(frontUs);
            }
            PpbCheck::OnFrame();
            DeviceGesture::OnFrame();
            HoldPool::OnFrame();         // 1 Hz: release held actors who died or left the world
            HiggsDropTag::OnFrame();

            HandStop::OnFrame();
            PushStep::OnFrame();        // trunk pressure -> engine bump-walk (knob pushStep)        // hand-vs-NPC penetration probe (stage 1 of the
                                        // PCVR-style hand clamp). After PpbApi::OnFrame: it
                                        // reads this frame's contact snapshot, nothing else.
            HandBox::OnFrame();     // frame counter + deferred telemetry (2026-07-10 lag fix: the
                                    // pose snapshot moved into HandBox's first PrePhysicsStep fire)
            RayTel::OnFrame();

            PpbBreast::SkinMesh::CensusFrame();

            PpbBreast::OwnSkin::Frame();

            static std::uint64_t s_breastFrame = 0;

            HopLog::Lap(HopLog::kSegMisc);
            const bool  rigHost = RigWorld::LatchFrame();

            lap.Start();
            if (rigHost && RigWorld::PcwFrame()) {
                PerfSys::MarkStep("frame.rigworld.early");
                const double joinUs = PpbBreast::PrivateWorld::JoinAll();
                RigWorld::OnFrameEarly(dt);
                PerfSys::MarkStep("frame.breast");
                PpbBreast::Softbody::OnFrame(dt, ++s_breastFrame, true, &joinUs);
            } else
                PpbBreast::Softbody::OnFrame(dt, ++s_breastFrame, rigHost);
            lap.End(4);
            if (rigHost) RigWorld::NoteBreastDone();
            HopLog::Lap(HopLog::kSegBreast);

            RigWorld::SeatFrame* const seats = RigWorld::SeatsBegin();
            double                     seatT = seats ? RigWorld::SeatsNowUs() : 0.0;

            LegSet::OnFrame(dt);
            if (seats) {
                const double n = RigWorld::SeatsNowUs();
                seats->legUs   = n - seatT;
                seatT          = n;
            }
            HopLog::Lap(HopLog::kSegLeg);

            WcBody::OnFrame(dt);
            if (seats) {
                const double n = RigWorld::SeatsNowUs();
                seats->wcUs    = n - seatT;
                seatT          = n;
            }
            HopLog::Lap(HopLog::kSegWc);

            PpbWeapon::OnFrame(dt);
            if (seats) {
                const double n = RigWorld::SeatsNowUs();
                seats->wpnUs   = n - seatT;
                seatT          = n;
            }

            PpbButt::OnFrame(dt, rigHost);
            if (seats) {
                seats->buttUs = RigWorld::SeatsNowUs() - seatT;
                RigWorld::SeatsEnd();
            }

            PpbLips::OnFrame(dt, rigHost);

            PpbPelvis::OnFrame(dt, rigHost);

            PpbStrands::OnFrame(rigHost);
            HopLog::Lap(HopLog::kSegWpn);

            if (rigHost) {
                PerfSys::MarkStep("frame.rigworld");
                RigWorld::OnFrame(dt);
                PpbBreast::PrivateWorld::StartAll();
                lap.Start();
                RigWorld::AfterStart();
                lap.End(5);
            } else if (RigWorld::TenantSeat()) {

                PerfSys::MarkStep("frame.rigtenants");
                RigWorld::OnFrameHostOff(dt);
            }
            WcBody::FrameEnd();
            HopLog::Lap(HopLog::kSegHost);

            PpbBreast::PrivateWorld::OverlapReceipt(ObjectHold::PcwOverlapLogOn());

            PpbBreast::PrivateWorld::SetDealByCost(ObjectHold::PcwDealByCostOn());

            PpbBreast::PrivateWorld::SetWorkerCcd(ObjectHold::PcwWorkerCcdOn(), TestSeq::Running());

            HavokMeter::OnFrame();
            MtpStepLine();
            HopLog::Lap(HopLog::kSegTail);
            FrameLanes::NoteFrameCallback(false);
            PerfSys::MarkStep("frame.exit");
        });
        HandBox::RegisterHiggs();   // PrePhysicsStep callback (vfunc 21) — same handshake site, idempotent
        g_higgsRegistered = true;
        logger::info("PERF: HIGGS comparison callback + frame callback registered "
                     "(preset resolves per-frame from PPB_tuning.txt).");
    }

    void OnFrame()
    {
        g_frame.fetch_add(1, std::memory_order_relaxed);
        const std::uint64_t frame = g_frame.load(std::memory_order_relaxed);

        // ── LIVE A/B SWITCH for PLANCK's GLOBAL loosenRagdollConstraintPivots (2026-07-31) ──
        // PLANCK has no MCM and no per-actor settings, so its band-aid can only be judged by
        // toggling it and looking. -1 = leave PLANCK alone (default). 0/1 = force. Applied on
        // CHANGE only, from the main thread, with the value read back so the log records what
        // PLANCK actually holds rather than what we asked for.
        {
            static float s_lastWant = -999.f;
            const float want = ObjectHold::PlanckLoosenGlobal();
            if (want != s_lastWant) {
                s_lastWant = want;
                if (want >= -0.5f) {
                    double before = -1.0;
                    const bool gotOk = DismemberGuard::PlanckGetSetting("loosenRagdollConstraintPivots", before);
                    const bool setOk = DismemberGuard::PlanckSetSetting("loosenRagdollConstraintPivots",
                                                                        want > 0.5f ? 1.0 : 0.0);
                    double after = -1.0;
                    DismemberGuard::PlanckGetSetting("loosenRagdollConstraintPivots", after);
                    if (setOk && gotOk)
                        logger::info("PLANCKLOOSEN: global loosenRagdollConstraintPivots {:.0f} -> {:.0f} "
                                     "(requested {:.0f}, read back {:.0f})", before, after, want, after);
                    else
                        logger::warn("PLANCKLOOSEN: could not set global loosenRagdollConstraintPivots "
                                     "(getOk={} setOk={}) — PLANCK absent, or its interface vtable moved "
                                     "(we call Get/SetSettingDouble at slots 13/14).",
                                     gotOk ? 1 : 0, setOk ? 1 : 0);
                } else {
                    logger::info("PLANCKLOOSEN: releasing global override — PLANCK keeps whatever it holds.");
                }
            }
        }

        // ── LIVE PLANCK DRIVE GAINS (2026-09-09) ─────────────────────────────────────────
        // Same mechanism as the loosen A/B above: PLANCK registers these by name and re-stamps
        // them into the live controller data every frame, so a write takes effect next frame.
        // ★ The FIRST pass always READS AND LOGS, even with every knob at -1 — PLANCK's ini is not
        //   hot-reloaded and PLANCK logs no values, so this receipt is the ONLY way to see what it
        //   actually loaded (e.g. whether an override mod's activeragdoll.ini won the conflict).
        {
            static bool  s_firstRead = false;
            static float s_last[3] = { -999.f, -999.f, -999.f };
            static const char* kName[3] = { "hierarchyGain", "velocityGain", "positionGain" };
            const float want[3] = { ObjectHold::PlanckGainHier(),
                                    ObjectHold::PlanckGainVel(),
                                    ObjectHold::PlanckGainPos() };
            if (!s_firstRead) {
                s_firstRead = true;
                double h = -1.0, v = -1.0, ps = -1.0;
                const bool ok = DismemberGuard::PlanckGetSetting(kName[0], h) &&
                                DismemberGuard::PlanckGetSetting(kName[1], v) &&
                                DismemberGuard::PlanckGetSetting(kName[2], ps);
                if (ok)
                    logger::info("PPBGAIN startup read-back: PLANCK holds hierarchyGain={:.4f} "
                                 "velocityGain={:.4f} positionGain={:.4f} "
                                 "(Havok defaults 0.17 / - / -; PLANCK ships 0.6 / 0.6 / 0.05). "
                                 "hierarchyGain 0 = model-space target (stiffest, most stable), "
                                 "1 = parent-relative (error compounds root->leaf: EXTREMITIES ring).", h, v, ps);
                else
                    logger::warn("PPBGAIN startup read-back FAILED — PLANCK absent or its settings "
                                 "vtable moved (Get/SetSettingDouble at slots 13/14).");
            }
            for (int gi = 0; gi < 3; ++gi) {
                if (want[gi] == s_last[gi]) continue;
                s_last[gi] = want[gi];
                if (want[gi] < -0.5f) {
                    logger::info("PPBGAIN: releasing override on {} — PLANCK keeps whatever it holds.", kName[gi]);
                    continue;
                }
                double before = -1.0, after = -1.0;
                const bool gotOk = DismemberGuard::PlanckGetSetting(kName[gi], before);
                const bool setOk = DismemberGuard::PlanckSetSetting(kName[gi], (double)want[gi]);
                DismemberGuard::PlanckGetSetting(kName[gi], after);
                if (gotOk && setOk)
                    logger::info("PPBGAIN: {} {:.4f} -> {:.4f} (requested {:.4f}, READ BACK {:.4f})",
                                 kName[gi], before, after, want[gi], after);
                else
                    logger::warn("PPBGAIN: could not set {} (getOk={} setOk={})",
                                 kName[gi], gotOk ? 1 : 0, setOk ? 1 : 0);
            }
        }

        {
            static int    s_lastSelf = -1;
            static bool   s_haveOrig = false;
            static double s_orig     = 0.0;
            static constexpr const char* kSelf = "doBipedSelfCollisionForNPCs";
            const float wantF = ObjectHold::PlanckSelfCollideNpc();
            const int   want  = wantF >= -0.5f ? (wantF > 0.5f ? 1 : 0) : -1;
            if (want != s_lastSelf) {
                s_lastSelf = want;
                if (want >= 0) {
                    double before = -1.0, after = -1.0;
                    const bool gotOk = DismemberGuard::PlanckGetSetting(kSelf, before);
                    if (gotOk && !s_haveOrig) { s_haveOrig = true; s_orig = before; }
                    const bool setOk  = DismemberGuard::PlanckSetSetting(kSelf, want ? 1.0 : 0.0);
                    const bool backOk = DismemberGuard::PlanckGetSetting(kSelf, after);
                    if (gotOk && setOk && backOk)
                        logger::info("PLANCKSELF set {} {:.0f} -> {} (planckSelfCollideNpc {:g}) -> read back {:.0f}{}", kSelf, before, want, wantF,
                                     after, after == static_cast<double>(want) ? "" : " - NOT the value asked for");
                    else
                        logger::warn("PLANCKSELF could not set {} (getOk={} setOk={} readBackOk={}) - PLANCK absent, or its settings vtable "
                                     "moved (Get/SetSettingDouble at slots 13/14)", kSelf, gotOk ? 1 : 0, setOk ? 1 : 0, backOk ? 1 : 0);
                } else if (s_haveOrig) {
                    s_haveOrig = false;
                    double before = -1.0, after = -1.0;
                    const bool gotOk  = DismemberGuard::PlanckGetSetting(kSelf, before);
                    const bool setOk  = DismemberGuard::PlanckSetSetting(kSelf, s_orig);
                    const bool backOk = DismemberGuard::PlanckGetSetting(kSelf, after);
                    if (gotOk && setOk && backOk)
                        logger::info("PLANCKSELF released (planckSelfCollideNpc back to -1): {} {:.0f} -> PLANCK's own {:.0f} written back -> read "
                                     "back {:.0f}", kSelf, before, s_orig, after);
                    else
                        logger::warn("PLANCKSELF could not write PLANCK's own {} {:.0f} back (getOk={} setOk={} readBackOk={})", kSelf, s_orig,
                                     gotOk ? 1 : 0, setOk ? 1 : 0, backOk ? 1 : 0);
                }
            }
        }
        // refresh the callback's hot caches from the tuning file (1 Hz reload)
        g_cbSelfThigh.store(ObjectHold::PerfFilterSelfThigh(), std::memory_order_relaxed);
        g_cbCrossPelvis.store(ObjectHold::PerfFilterCrossPelvis(), std::memory_order_relaxed);

        // deferred filter telemetry (the callback must never log — collision thread)
        static bool s_repSelf = false, s_repCross = false;
        if (!s_repSelf && g_cbLoggedFirstSelf.load(std::memory_order_relaxed)) {
            s_repSelf = true;
            logger::info("PERF filter: self thigh-x-thigh pair suppressed (bit15 CONFIRMED live; deferred report)");
        }
        if (!s_repCross && g_cbLoggedFirstCross.load(std::memory_order_relaxed)) {
            s_repCross = true;
            logger::info("PERF filter: cross-actor pelvis pair (part2 x part2) suppressed (deferred report)");
        }

        const int preset = ObjectHold::PerfPreset();
        if (preset > 0 && !g_loggedPresetOnce) {
            g_loggedPresetOnce = true;
            logger::info("PERF: preset {} live (selfThigh={} crossPelvis={} lod={})", preset,
                         ObjectHold::PerfFilterSelfThigh(), ObjectHold::PerfFilterCrossPelvis(),
                         ObjectHold::PerfLodEnabled());
        }

        // Contact-decimation change logger (2026-07-10): the decimation itself runs in Diag's
        // contact listener on collision threads (no logging there) — this is the visible receipt
        // that a preset/knob flip took, hot-swappable mid-scene via the tuning reload.
        static int s_lastKeepN = -1;
        const int  keepN = ObjectHold::PerfContactKeepN();
        if (keepN != s_lastKeepN) {
            logger::info("PERF decimation: {} (preset {} / perfContactKeep knob)",
                         keepN > 1 ? fmt::format("ON — keep 1 new contact point in {}", keepN) : "OFF",
                         preset);
            s_lastKeepN = keepN;
        }

        std::lock_guard<std::mutex> g(g_mx);
        // nearest election + two-held clamp from last frame's stamps
        std::uint32_t nearest = 0; float best = ObjectHold::PerfLodNearDist();
        int heldCount = 0;
        for (auto& [id, st] : g_state) {
            if (frame - st.lastSeenFrame > 3) continue;
            if (st.held) ++heldCount;
            if (st.dist < best) { best = st.dist; nearest = id; }
        }
        g_nearestId.store(nearest, std::memory_order_relaxed);
        g_twoHeld = heldCount >= 2;

        // review F5(a): restore actors that stopped being driven while reduced
        for (auto it = g_state.begin(); it != g_state.end();) {
            auto& st = it->second;
            const bool stale = frame - st.lastSeenFrame > 3;
            if (stale && (st.tier != Tier::Full || !st.transitionDone)) {
                auto* actor = RE::TESForm::LookupByID<RE::Actor>(it->first);
                if (actor && actor->Get3D()) {
                    // full restore, unstaged (actor left the active set; no live grind),
                    // relaxed enables (its body may already be out of the world)
                    ApplyTier(actor, Tier::Full, preset, 64, true);
                    logger::info("PERF LOD {:08X}: undriven -> restored FULL (F5 guard)", it->first);
                } else {
                    logger::info("PERF LOD {:08X}: undriven + 3D gone — state dropped (NIF reload restores)", it->first);
                }
                it = g_state.erase(it);
                continue;
            }
            if (stale && st.tier == Tier::Full && st.transitionDone) { it = g_state.erase(it); continue; }
            ++it;
        }
    }

    void OnPreDrive(RE::Actor* actor)
    {
        if (!actor || !g_higgsRegistered) return;
        const int preset = ObjectHold::PerfPreset();
        const bool lodOn = preset > 0 && ObjectHold::PerfLodEnabled();
        const std::uint64_t frame = g_frame.load(std::memory_order_relaxed);
        const std::uint32_t id = actor->GetFormID();

        std::lock_guard<std::mutex> g(g_mx);
        auto& st = g_state[id];
        st.lastSeenFrame = frame;

        // dist is stamped for EVERY driven actor, LOD on or off (2026-07-09): the
        // OnFrame nearest-election feeds NearestDrivenId(), which NpcFingerTest's
        // knob-attach consumes even at perfPreset 0. One distance per driven actor
        // per frame — no behavior change for the LOD itself.
        auto* player = RE::PlayerCharacter::GetSingleton();
        st.dist = player ? actor->GetPosition().GetDistance(player->GetPosition()) : 1.0e9f;

        if (!lodOn) {
            if (st.tier != Tier::Full || !st.transitionDone) {   // preset turned off — restore
                if (ApplyTier(actor, Tier::Full, preset, (int)ObjectHold::PerfLodStageBits(), false)) {
                    st.tier = Tier::Full; st.transitionDone = true;
                    logger::info("PERF LOD {:08X}: preset off -> FULL restored", id);
                }
            }
            return;
        }

        // ---- policy inputs ----
        st.held = Interop::IsActorGrabbedByPlayer(actor);

        // ---- desired tier (review F2: proximity alone never grants crowd-FULL) ----
        const float h = ObjectHold::PerfLodHystPct();
        const float nearT = ObjectHold::PerfLodNearDist() * (st.tier == Tier::Full    ? 1.f + h : 1.f - h);
        const float farT  = ObjectHold::PerfLodFarDist()  * (st.tier <= Tier::Reduced ? 1.f + h : 1.f - h);
        Tier want;
        if (st.held)
            want = (preset == 90 || g_twoHeld) ? Tier::Reduced : Tier::Full;
        else if (id == g_nearestId.load(std::memory_order_relaxed) && st.dist <= nearT)
            want = (preset == 90) ? Tier::Reduced : Tier::Full;
        else if (st.dist <= farT)
            want = (preset == 90) ? Tier::Core : Tier::Reduced;
        else
            want = Tier::Core;

        // ---- settle gate on downgrades (review F3: pure counters, no contact events) ----
        if (want > st.tier) {
            if (want != st.pendingTier) { st.pendingTier = want; st.pendingFrames = 0; }
            if (++st.pendingFrames < (int)ObjectHold::PerfLodSettleFrames()) want = st.tier;
        } else {
            st.pendingTier = want; st.pendingFrames = 0;
        }

        if (want == st.tier && st.transitionDone) {
            // periodic drift audit (cheap: every ~4 s re-assert the tier)
            if (frame - st.lastAuditFrame < 240) return;
        }
        st.lastAuditFrame = frame;

        const bool prevDone = st.transitionDone;
        const Tier prev = st.tier;
        st.transitionDone = ApplyTier(actor, want, preset, (int)ObjectHold::PerfLodStageBits(), false);
        st.tier = want;
        if (prev != want || (prevDone != st.transitionDone && st.transitionDone))
            logger::info("PERF LOD {:08X}: {} -> {}{} (d={:.0f}u held={} preset={})", id,
                         TierName(prev), TierName(want), st.transitionDone ? "" : " (staged...)",
                         st.dist, st.held, preset);
    }

    void ClearOnLoad()
    {
        std::lock_guard<std::mutex> g(g_mx);
        g_state.clear();
        g_nearestId.store(0, std::memory_order_relaxed);
        g_twoHeld = false;
        g_wdHbMs.store(0, std::memory_order_relaxed);
    }

    // Nearest driven actor elected in OnFrame (0 = none) — NpcFingerTest's
    // knob-attach target. Relaxed atomic; one frame of staleness is fine.
    std::uint32_t NearestDrivenId()
    {
        return g_nearestId.load(std::memory_order_relaxed);
    }

    // TRUE once the HIGGS comparison + frame callbacks are live — NpcFingerTest's
    // creation gate (a finger body without the callback would fall through to the
    // vanilla comparator, whose finger-vs-own-ragdoll fallback is COLLIDE).
    bool HiggsRegistered()
    {
        return g_higgsRegistered;
    }

    std::uint64_t FrameNo()
    {
        return g_frame.load(std::memory_order_relaxed);
    }

    // 2026-08-22 (RayTel): tier split of the actors driven in the last 3 frames.
    void TierCensus(int& a_full, int& a_reduced, int& a_core)
    {
        a_full = a_reduced = a_core = 0;
        const std::uint64_t frame = g_frame.load(std::memory_order_relaxed);
        std::lock_guard<std::mutex> g(g_mx);
        for (auto& [id, st] : g_state) {
            (void)id;
            if (frame - st.lastSeenFrame > 3) continue;
            switch (st.tier) {
                case Tier::Full:    ++a_full;    break;
                case Tier::Reduced: ++a_reduced; break;
                default:            ++a_core;    break;
            }
        }
    }

    void DrivenCensus(std::vector<std::uint32_t>& a_ids)
    {
        a_ids.clear();
        const std::uint64_t frame = g_frame.load(std::memory_order_relaxed);
        std::lock_guard<std::mutex> g(g_mx);
        for (auto& [id, st] : g_state)
            if (frame - st.lastSeenFrame <= 3) a_ids.push_back(id);
    }
    void MarkStep(const char* staticStepName)
    {
        g_wdStep.store(staticStepName ? staticStepName : "?", std::memory_order_relaxed);
        g_wdHbMs.store(WdNowMs(), std::memory_order_relaxed);
    }

    void MarkDrawn()
    {
        g_wdDrawMs.store(WdNowMs(), std::memory_order_relaxed);
    }

    void WatchdogStart()
    {
        bool expected = false;
        if (!g_wdStarted.compare_exchange_strong(expected, true)) return;
        if (auto dir = SKSE::log::log_directory()) g_wdDir = dir->wstring();
        if (g_wdDir.empty()) { logger::warn("WATCHDOG: no SKSE log folder - not started"); return; }
        WdLine("---- PPB watchdog armed (new game session) ----");
        std::thread(WdLoop).detach();
        logger::info("WATCHDOG: main-thread watchdog armed - a silent main thread (> 2 s, game not paused) is written to "
                     "PPB_watchdog.log with the last PPB step; hangWatch 2 also writes one minidump per stall at 5 s");
    }
}

namespace HavokMeter {
namespace {

    constexpr double kLogPeriodS  = 1.0;

    constexpr double kHudPeriodS  = 4.0;
    constexpr double kGapS        = 0.3;
    constexpr int    kHudMaxChars = 75;

    struct Fold {
        std::int64_t  wallTicks  = 0;
        std::int64_t  stepTicks  = 0;
        std::int64_t  worstTicks = 0;
        std::uint32_t frames     = 0;
        std::uint32_t stepFrames = 0;
        std::uint32_t stepCalls  = 0;
        std::uint32_t hist[4]    = { 0, 0, 0, 0 };
        double        joinUs     = 0.0;
        double        joinMaxUs  = 0.0;
    };

    Fold          g_sec;
    Fold          g_hud;
    std::int64_t  g_lastTick    = 0;
    std::int64_t  g_ticksPerSec = 0;
    std::uint32_t g_seenOn      = 0;
    std::atomic<std::uint32_t> g_onCount{ 0 };

    inline std::int64_t ClockNow()
    {
        LARGE_INTEGER t;
        ::QueryPerformanceCounter(&t);
        return t.QuadPart;
    }
    inline double TicksToMs(std::int64_t a_ticks)
    {
        return g_ticksPerSec > 0 ? static_cast<double>(a_ticks) * 1000.0 / static_cast<double>(g_ticksPerSec) : 0.0;
    }
    inline double Cap999(double a_v) { return !(a_v > 0.0) ? 0.0 : (a_v > 999.0 ? 999.0 : a_v); }

    inline void FoldFrame(Fold& a_w, std::int64_t a_wall, std::int64_t a_step, std::uint32_t a_calls, double a_joinUs)
    {
        a_w.wallTicks += a_wall;
        a_w.stepTicks += a_step;
        if (a_step > a_w.worstTicks) a_w.worstTicks = a_step;
        ++a_w.frames;
        if (a_calls) ++a_w.stepFrames;
        a_w.stepCalls += a_calls;
        ++a_w.hist[a_calls > 3u ? 3u : a_calls];
        a_w.joinUs += a_joinUs;
        if (a_joinUs > a_w.joinMaxUs) a_w.joinMaxUs = a_joinUs;
    }

    void HudNum(char* a_out, std::size_t a_cap, double a_v)
    {
        a_v = Cap999(a_v);
        if (a_v < 99.95) std::snprintf(a_out, a_cap, "%.1f", a_v);
        else             std::snprintf(a_out, a_cap, "%.0f", a_v);
    }

    void HudText(char* a_out, std::size_t a_cap, const Fold& a_w, std::uint32_t a_worlds)
    {
        const double   frames = a_w.frames ? static_cast<double>(a_w.frames) : 1.0;
        const double   secs   = static_cast<double>(a_w.wallTicks) / static_cast<double>(g_ticksPerSec > 0 ? g_ticksPerSec : 1);
        const double   avgMs  = Cap999(TicksToMs(a_w.stepTicks) / frames);
        const double   wstMs  = Cap999(TicksToMs(a_w.worstTicks));
        const double   joinMs = Cap999(a_w.joinUs / 1000.0 / frames);
        double         steps  = static_cast<double>(a_w.stepCalls) / frames;
        double         fpsD   = secs > 0.0 ? frames / secs + 0.5 : 0.0;
        if (steps > 99.0) steps = 99.0;
        if (fpsD > 999.0) fpsD = 999.0;
        const unsigned fps    = static_cast<unsigned>(fpsD);
        const unsigned worlds = a_worlds > 999u ? 999u : a_worlds;
        const bool     pcw    = a_worlds > 0u || a_w.joinUs > 0.0;
        const char*    noun   = worlds == 1u ? "world" : "worlds";
        char avg[16], wst[16], join[16];
        HudNum(avg, sizeof avg, avgMs);
        HudNum(wst, sizeof wst, wstMs);
        HudNum(join, sizeof join, joinMs);
        const int n = pcw ? std::snprintf(a_out, a_cap, "Havok %s ms/frame (worst %s), %.1f steps | PCW %u %s %s ms | %u fps", avg, wst, steps, worlds, noun, join, fps)
                          : std::snprintf(a_out, a_cap, "Havok %s ms/frame (worst %s), %.1f steps | %u fps", avg, wst, steps, fps);
        if (n > kHudMaxChars) {
            if (pcw) std::snprintf(a_out, a_cap, "Havok %.0f ms/frame (worst %.0f), %.0f steps | PCW %u %s %.0f ms | %u fps", avgMs, wstMs, steps, worlds, noun, joinMs, fps);
            else     std::snprintf(a_out, a_cap, "Havok %.0f ms/frame (worst %.0f), %.0f steps | %u fps", avgMs, wstMs, steps, fps);
        }
    }

    void PrivateWorlds(std::uint32_t& a_host, std::uint32_t& a_own)
    {
        RigWorld::SeqCounters c{};
        RigWorld::ReadSeqCounters(c);
        a_host = c.worldsNow + c.holdWorldsNow;
        const int own = PpbBreast::Softbody::PcwOwnWorldBreasts(nullptr, 0);
        a_own = own > 0 ? static_cast<std::uint32_t>(own) : 0u;
    }

    void LogSecond(const Fold& a_w, std::uint32_t a_host, std::uint32_t a_own, const char* a_hud, double a_hudSecs)
    {
        const double frames = a_w.frames ? static_cast<double>(a_w.frames) : 1.0;
        const double secs   = static_cast<double>(a_w.wallTicks) / static_cast<double>(g_ticksPerSec > 0 ? g_ticksPerSec : 1);
        const double stepMs = TicksToMs(a_w.stepTicks);
        char pcw[240] = "";
        if (a_host + a_own > 0u || a_w.joinUs > 0.0)
            std::snprintf(pcw, sizeof pcw,
                          " | private worlds: %u (%u of the rig-world host, %u breast-own) - PPB's frame code waited for them at the "
                          "join %.3f ms/frame avg, max %.3f ms",
                          a_host + a_own, a_host, a_own, a_w.joinUs / 1000.0 / frames, a_w.joinMaxUs / 1000.0);
        char hud[160] = "";
        if (a_hud)
            std::snprintf(hud, sizeof hud, " | HUD (the last %.1f s): \"%s\"", a_hudSecs, a_hud);
        char b[900];
        std::snprintf(b, sizeof b,
                      "HAVOKMS %.1fs: %u frames, %.1f fps | game Havok step: %.2f ms/frame avg, worst frame %.2f ms, %.2f step call(s) "
                      "per frame (%.1f ms in %u call(s), %.2f ms per call; %.2f ms/frame over the %u frame(s) that had one; frames "
                      "with 0:%u 1:%u 2:%u 3+:%u)%s%s | clock QPC",
                      secs, a_w.frames, secs > 0.0 ? frames / secs : 0.0, stepMs / frames, TicksToMs(a_w.worstTicks),
                      static_cast<double>(a_w.stepCalls) / frames, stepMs, a_w.stepCalls,
                      a_w.stepCalls ? stepMs / static_cast<double>(a_w.stepCalls) : 0.0,
                      a_w.stepFrames ? stepMs / static_cast<double>(a_w.stepFrames) : 0.0, a_w.stepFrames,
                      a_w.hist[0], a_w.hist[1], a_w.hist[2], a_w.hist[3], pcw, hud);
        logger::info("{}", static_cast<const char*>(b));
    }

}   // namespace

    void ConsoleToggle(char* a_out, std::size_t a_outSz)
    {
        char say[200];
        if (detail::g_on.load(std::memory_order_relaxed)) {
            detail::g_on.store(false, std::memory_order_relaxed);
            std::snprintf(say, sizeof say, "PPB havokms OFF.");
            logger::info("HAVOKMS OFF (console command 'havokms') - no clock is read for the meter any more, nothing is posted");
        } else if (!PerfSys::HiggsRegistered()) {
            std::snprintf(say, sizeof say, "PPB havokms: NOT switched on - PPB's frame code is not running (is HIGGS installed?). See PPB.log.");
            logger::warn("HAVOKMS NOT ON - 'havokms' was typed but the meter was not switched on: PPB's frame callback is not registered "
                         "with HIGGS (HIGGS is missing or did not answer), so nothing could fold a frame or post a line");
        } else if (!detail::g_stepHook.load(std::memory_order_relaxed)) {
            std::snprintf(say, sizeof say, "PPB havokms: NOT switched on - PPB's hook on the game's Havok step is not installed. See PPB.log.");
            logger::warn("HAVOKMS NOT ON - 'havokms' was typed but the meter was not switched on: PPB's hook on the game's Havok step "
                         "(module+0xDFB722) is not installed (the log has 'step timer NOT installed' near its top), so there is "
                         "nothing to read");
        } else {
            g_onCount.fetch_add(1, std::memory_order_relaxed);
            detail::g_on.store(true, std::memory_order_relaxed);
            std::snprintf(say, sizeof say, "PPB havokms ON: one HUD line every %.0f s, one PPB.log line every second. Type havokms again to stop.",
                          kHudPeriodS);
            logger::info("HAVOKMS ON (console command 'havokms'; OFF at game start, never saved, a game load leaves it on) - from the next "
                         "frame: one 'HAVOKMS' line here per second of running game, one HUD line per {:.0f} s. "
                         "GAME HAVOK STEP = the time inside the game's Havok step call(s) of a frame (hkpWorld::stepDeltaTime at "
                         "module+0xDFB722, with everything HIGGS, PLANCK and PPB run inside that call; the rest of the game's physics "
                         "update is not in it), QueryPerformanceCounter read before and after each call on the thread that runs the "
                         "game's physics. ms/frame avg = that time over the window / ALL its frames (a frame has 11.1 ms at 90 fps); "
                         "worst frame = the one frame with the most of it. FRAMES = PPB's frame callbacks: one per rendered frame while "
                         "the game runs, none in a menu, at the console or in a load screen - nothing is posted then, and a gap of "
                         "{:.1f} s and more between two frames is not counted (one 'HAVOKMS gap' line). PRIVATE WORLDS = how many PPB "
                         "steps on its own worker threads right now, and how long PPB's frame code WAITED for them at its join "
                         "(steady_clock; breast and rig worlds together) - their own step time on the workers is in no number here. "
                         "The HUD line carries the last {:.0f} s: their average, the WORST frame of them, their frame rate",
                         kHudPeriodS, kGapS, kHudPeriodS);
        }
        if (a_out && a_outSz) std::snprintf(a_out, a_outSz, "%s", say);
    }

    void OnFrame()
    {
        if (!detail::g_on.load(std::memory_order_relaxed)) return;

        const std::int64_t  now   = ClockNow();
        const std::int64_t  step  = detail::g_stepTicks.exchange(0, std::memory_order_relaxed);
        const std::uint32_t calls = detail::g_stepCalls.exchange(0, std::memory_order_relaxed);
        const std::uint32_t on    = g_onCount.load(std::memory_order_relaxed);
        if (on != g_seenOn || g_lastTick == 0) {
            g_seenOn   = on;
            g_lastTick = now;
            g_sec      = Fold{};
            g_hud      = Fold{};
            if (g_ticksPerSec <= 0) {
                LARGE_INTEGER f;
                ::QueryPerformanceFrequency(&f);
                g_ticksPerSec = f.QuadPart > 0 ? f.QuadPart : 1;
            }
            return;
        }
        const std::int64_t wall = now - g_lastTick;
        g_lastTick = now;
        const double tps = static_cast<double>(g_ticksPerSec);
        if (static_cast<double>(wall) >= kGapS * tps) {

            logger::info("HAVOKMS gap: {:.2f} s without a PPB frame (a pause, a menu or a load screen - or a stall) - not counted; the "
                         "frame that ended it ran {} Havok step call(s), {:.2f} ms. The second and the HUD period start again",
                         static_cast<double>(wall) / tps, calls, TicksToMs(step));
            g_sec = Fold{};
            g_hud = Fold{};
            return;
        }
        const double joinUs = PpbBreast::Softbody::LastJoinUs();
        FoldFrame(g_sec, wall, step, calls, joinUs);
        FoldFrame(g_hud, wall, step, calls, joinUs);
        if (static_cast<double>(g_sec.wallTicks) < kLogPeriodS * tps) return;

        const bool hudDue = static_cast<double>(g_hud.wallTicks) >= kHudPeriodS * tps;
        if (g_sec.stepCalls > 0u) {
            PerfSys::MarkStep("frame.havokms");
            std::uint32_t host = 0, own = 0;
            PrivateWorlds(host, own);
            char hud[96] = "";
            const bool post = hudDue && g_hud.stepCalls > 0u;
            if (post) {
                HudText(hud, sizeof hud, g_hud, host + own);
                RE::SendHUDMessage::ShowHUDMessage(hud);
            }
            LogSecond(g_sec, host, own, post ? hud : nullptr, static_cast<double>(g_hud.wallTicks) / tps);
        }
        g_sec = Fold{};
        if (hudDue) g_hud = Fold{};
    }
}
