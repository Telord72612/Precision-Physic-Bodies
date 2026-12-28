// PPBHook.cpp - the per-NPC work of one physics frame: heel follow, pose conform, drive weights, joint targets
#include "PCH.h"
#include "PPBHook.h"
#include "RagFrame.h"   // the ragdoll-onset receipt (read-only)
#include "Tuning.h"    // ObjectHold::HeelFixEnabled / CapFixPollFile
#include "CapFix.h"    // GrabDiag::CapFixApply
#include "PivFix.h"    // ObjectHold::PivBindRel / PivFixApply / PivFollowShoulder
#include "CapsuleDescriptor.h"
#include "Diag.h"      // Diag::OnPreDrive — read-only contact-listener registration + gated capdis spike
#include "PerfSys.h"   // PerfSys::OnPreDrive — the child-LOD tier tick (inert until perfPreset > 0)
#include "GenitalProbe.h"   // genProbe research instrument (2026-08-02)
#include "NpcFingerTest.h"  // NpcFinger::OnPreDrive — the NPC finger test collider (inert until npcFingerEnable/`nfing`)
#include "DismemberGuard.h" // DF/NGD ↔ PLANCK guard: head-clone/dismembered-actor exclusion (2026-07-26)
#include "Orifice.h"        // Orifice::OnPreDrive — native orifice drive (inert until orificeEnable)
#include "PpbApi.h"        // PpbApi::CopyProbes — the divergence probe's player-caused exclusion
#include "PoseSmooth.h"
#include "FrameLanes.h"
#include "HopLog.h"
#include "HeelPairRule.h"
#include "HeelDownRule.h"
#include "EpochRule.h"
#include "PivCacheRule.h"
#include "Ini.h"
#include "PelvisFollowRule.h"
#include "BodyFollowRule.h"
#include <filesystem>

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <algorithm>   // std::sort — the head-trim median-of-10
#include <cstring>
#include <cstdio>
#include <cfloat>      // FLT_MAX — the furniture probe's nearest-marker search (2026-09-12)
#include <limits>
#include <memory>
#include <vector>
#include <set>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <xmmintrin.h>
#include <Windows.h>   // QueryPerformanceCounter — the pose-conform perf instrumentation
#include <excpt.h>

// Pose-track pipeline needs these havok types directly. CommonLibVR exposes
// layout info via individual includes; the PCH normally pulls them in, but
// we name them explicitly here to document the dependency surface.
#include "RE/H/hkbRagdollDriver.h"
#include "RE/H/hkbCharacter.h"
#include "RE/H/hkbBehaviorGraph.h"
#include "RE/H/hkbCharacterSetup.h"
#include "RE/H/hkaSkeleton.h"
#include "RE/H/hkaRagdollInstance.h"   // pose conform: ragdoll bone count / parentIndices / rigidBodies
#include "RE/H/hkpRigidBody.h"         // pose conform: bone->node matching by rigid-body pointer
#include "RE/B/bhkCollisionObject.h"   // pose conform: node -> bhkRigidBody -> hkpRigidBody (Diag's ResolveBody chain)
#include "RE/H/hkQsTransform.h"
#include "RE/H/hkQuaternion.h"
#include "RE/H/hkVector4.h"
#include "RE/B/BShkbAnimationGraph.h"

#include "RE/H/hkbClipGenerator.h"
#include "RE/H/hkbNodeInfo.h"
#include "RE/H/hkbCharacterData.h"
#include "RE/H/hkbCharacterStringData.h"
#include "Interop.h"
#include "tail/HavokTail.h"
#include "HandBox.h"

namespace logger = SKSE::log;

#include "PassengerRule.h"
#include "Restraint.h"
#include "WcBody.h"
#include <bit>
namespace RigWorld { bool PassengerPcwOf(std::uint32_t a_id); }

namespace RigWorld { std::string PassengerScanText(std::uint32_t a_id, void* a_worlds[4], int* a_nWorlds); }
namespace RigWorld { std::string ScanHcLine(std::uint32_t a_id); }
namespace PpbButt { bool BuiltFor(std::uint32_t a_actorId, int a_side); }
namespace PpbBreast::Softbody { bool HasBreastRig(std::uint32_t a_refId); }
#include "Probe.h"

namespace ArmIK {

    static std::atomic<bool>          s_poseTrackFirstFire{ false };
    static std::atomic<std::uint64_t> s_poseTrackFires{ 0 };

    // ★ 2.2.0 SPINE BREADCRUMB: which NPC and which step of ApplyToPoseTrack was running when a C++ exception escaped it.
    // Hooks.cpp's catch reads it. The 2026-09-12 20:56:35 throw (a dying summoned Frost Atronach) named nothing — the
    // catch logged one line and suppressed the rest — so it could not be attributed. Pointer writes only; no cost.
    thread_local const char*   t_spineStage = "entry";
    thread_local std::uint32_t t_spineActor = 0;
    void SpineBreadcrumb(const char*& stage, std::uint32_t& actorFormId) { stage = t_spineStage; actorFormId = t_spineActor; }

    // Wall clock (s since first call) for throttling diagnostic logs.
    static float ArmNowSeconds() {
        using clock = std::chrono::steady_clock;
        static const auto start = clock::now();
        return std::chrono::duration<float>(clock::now() - start).count();
    }

    // ── hkbGeneratorOutput / Tracks mirror layout ────────────────────────────
    // CommonLibVR has only a forward declaration for hkbGeneratorOutput, so
    // we mirror PLANCK's include/RE/havok_behavior.h layout here. Field
    // offsets have been verified against both the PLANCK source
    // (https://github.com/adamhynek/activeragdoll/blob/master/include/RE/havok_behavior.h)
    // and the observed in-memory layout used by PLANCK's own drive hook.
    namespace Hkb {

        // Standard track IDs. We only use TRACK_POSE (index 2). The enum is
        // spelled out so it's easy to grep the indices if we need to touch
        // WORLD_FROM_MODEL or the ragdoll-control tracks later.
        enum StandardTrack : int {
            TRACK_WORLD_FROM_MODEL                    = 0,
            TRACK_EXTRACTED_MOTION                    = 1,
            TRACK_POSE                                = 2,
            TRACK_FLOAT_SLOTS                         = 3,
            TRACK_RIGID_BODY_RAGDOLL_CONTROLS         = 4,
            // 5 = TRACK_RIGID_BODY_RAGDOLL_BLEND_TIME
            // ⚠ 6 and 7 READ from the vendored havok_behavior.h (tools/_research/
            // ar_havok_behavior.h, the same header PLANCK ships), NOT recalled — the
            // RAGFRAME receipt needs both to reproduce PLANCK's watchdog predicate.
            TRACK_POWERED_RAGDOLL_CONTROLS            = 6,
            TRACK_POWERED_RAGDOLL_WFM_MODE            = 7,
            TRACK_KEYFRAMED_RAGDOLL_BONES             = 8,
            // indices 9..24 unused here
        };

        // 16-byte TrackHeader. One per standard track in the m_tracks block.
        // m_dataOffset is a BYTE offset measured from the Tracks* base
        // (i.e. from output.m_tracks), NOT from the header or from output.
        struct TrackHeader {
            std::int16_t capacity;          // 00
            std::int16_t numData;           // 02
            std::int16_t dataOffset;        // 04 — byte offset from Tracks* base
            std::int16_t elementSizeBytes;  // 06
            float        onFraction;        // 08
            std::int8_t  flags;             // 0C
            std::int8_t  type;              // 0D
            std::int16_t pad0E;             // 0E
        };
        static_assert(sizeof(TrackHeader) == 0x10);

        struct TrackMasterHeader {
            std::int32_t  numBytes;   // 00 — m_numBytes in PLANCK
            std::int32_t  numTracks;  // 04 — m_numTracks
            std::uint64_t unused;     // 08 — m_unused[8]
        };
        static_assert(sizeof(TrackMasterHeader) == 0x10);

        struct Tracks {
            TrackMasterHeader masterHeader;     // 00
            TrackHeader       trackHeaders[1];  // 10 — variable-length
        };

        // ── hkaKeyFrameHierarchyUtility::ControlData ─────────────────────────────
        // Layout read from the Havok 2010 SDK on disk:
        //   Source/Animation/Ragdoll/Controller/RigidBody/hkaKeyFrameHierarchyUtility.h
        // One element PER RAGDOLL BODY, living in TRACK_RIGID_BODY_RAGDOLL_CONTROLS (track 4).
        // Defaults from the SDK are in the comments; PLANCK overwrites the three marked (*) with
        // ONE global value for every bone, which is the capability ReDrive reclaims.
        // ── hkaKeyFrameHierarchyUtility::ControlData ──────────────────────────────────────
        // ⛔ DO NOT ADD A sizeof() ASSERTION HERE, AND DO NOT USE sizeof() AS THE STRIDE.
        //
        // This layout was guessed three times: 32 bytes (8 floats), then 48 (12), and the engine
        // reported 64. Each wrong guess disabled ReDrive completely and silently via the layout
        // guard, and the 32-byte version was locked in by a static_assert I wrote myself -- which
        // reads as "verified" while only restating the same guess.
        //
        // The fix is structural: the STRIDE now comes from hdr->elementSizeBytes at runtime, so
        // this struct only has to describe the LEADING fields we actually read and write. Fields
        // beyond positionGain are never touched and their existence is irrelevant to us.
        //
        // Field ORDER below is still an assumption. It is checked at runtime against the values
        // PLANCK writes every frame (hierarchyGain 0.6 / velocityGain 0.6 / positionGain 0.05) --
        // see the plausibility gate in ReDrive. If the check fails we dump and refuse to write.
        struct ControlData {
            float hierarchyGain;              // (*) 0.17 stock, 0.60 under PLANCK — target SPACE
                                              //     (0 = MODEL, 1 = LOCAL), NOT a strength, which
                                              //     is why ReDrive does not touch it.
            float velocityDamping;            //     0.00
            float accelerationGain;           //     1.00
            float velocityGain;               // (*) 0.60 — damps the position control
            float positionGain;               // (*) 0.05 — the authority dial ReDrive scales
            // ...and more. The engine says the real element is 64 bytes; we neither know nor need
            // the rest. Anything past here is reached only through the runtime stride.
        };

        // hkbGeneratorOutput is just a (Tracks*, bool) pair. We never
        // allocate one — we only reinterpret the pointer passed into
        // driveToPose by the animation graph.
        struct GeneratorOutput {
            Tracks* tracks;         // 00
            bool    deleteTracks;   // 08
        };

        static inline TrackHeader* GetHeader(GeneratorOutput* out, int trackId) {
            if (!out || !out->tracks) return nullptr;
            if (out->tracks->masterHeader.numTracks <= trackId) return nullptr;
            return &out->tracks->trackHeaders[trackId];
        }
        static inline void* GetData(GeneratorOutput* out, const TrackHeader* hdr) {
            return reinterpret_cast<std::uint8_t*>(out->tracks) + hdr->dataOffset;
        }
    }

    // ── HEEL FIX (2026-07-02 — toggle `heelFix` in the tuning file / console `hf`) ─────────────
    // RaceMenu heel height is an NiOverride transform on the scene-graph "NPC" node — invisible to the
    // whole Havok pipeline, so a heeled NPC's ragdoll (and with it every PLANCK touch/hit zone, HIGGS
    // contact, and any weld anchor body) sits exactly heelZ (~8u, measured) BELOW her visible body.
    // Bodies can't be moved directly (PLANCK's motors re-drive them toward worldFromModel × pose every
    // frame) — so we bias the TARGET: the inner-controller hook (0xA26C05) forwards a +heelZ-biased COPY
    // of worldFromModel, and PLANCK itself drives the entire ragdoll up to the raised visual skeleton.
    // Per-thread heel bias for the CURRENT driveToPose (our outer hook wraps the whole drive, so this
    // is live when the inner-controller call fires). Hooks::InnerDriveChainHook consumes it; zeroed at
    // the top of every ApplyToPoseTrack so one actor's bias can never leak into the next driver's drive.
    static thread_local float t_heelDriveBias = 0.f;
    float GetHeelDriveBias() { return t_heelDriveBias; }

    static thread_local std::uint32_t t_heelArmId    = 0;
    static thread_local RE::Actor*    t_heelArmActor = nullptr;
    static thread_local bool          t_heelBiasUsed = false;
    static thread_local bool          t_heelArmed    = false;

    static thread_local const RE::NiAVObject* t_chopBody = nullptr;

    struct PgDriveTls { std::uint32_t id{ 0 }; int hands{ 0 }; bool inner{ false }; bool hgOk{ false }; bool skHeel{ false }; bool skReDrive{ false }; bool skConf{ false }; float hg{ 0.f }; };
    static thread_local PgDriveTls t_pg;

    // ── HEEL AUTHORITY: Heels Fix (HeelsFix.esp) is the SOLE source of heel recognition ──────────
    // PPB no longer judges heel height itself. Heels Fix owns the heel: it lifts the XP32 "NPC" node via
    // NiOverride and, whenever it decides an actor is actively heeled (its own internal >0.5 test), flags
    // her with HeelsFixSpell — and removes it the moment the heel goes away (barefoot, or a "stuck" heel
    // it never applied). We simply mirror that decision onto the Havok ragdoll: flagged → raise the
    // ragdoll to the raised XP32 node; not flagged → do nothing, so the Havok tracks the un-raised XP32
    // and the two stay matched by construction (Heels Fix fails → BOTH sit on the ground → still matched).
    // HeelsFixSpell = HeelsFix.esp form 0x811 (ESL). Not installed → g_heelsFixSpell null → always no-op.
    static RE::SpellItem* g_heelsFixSpell = nullptr;

    static std::atomic<bool> g_hfPresent{ false };
    static bool              g_hfEffect = false, g_hfQuest = false;
    void ResolveHeelsFix()
    {
        g_heelsFixSpell = nullptr;
        g_hfEffect = g_hfQuest = false;
        if (auto* dh = RE::TESDataHandler::GetSingleton()) {
            g_hfEffect = dh->LookupForm<RE::EffectSetting>(0x803, "HeelsFix.esp") != nullptr;
            g_hfQuest  = dh->LookupForm<RE::TESQuest>(0x807, "HeelsFix.esp") != nullptr;
        }
        g_hfPresent.store(g_hfEffect && g_hfQuest, std::memory_order_relaxed);
        if (auto* dh = RE::TESDataHandler::GetSingleton())
            g_heelsFixSpell = dh->LookupForm<RE::SpellItem>(0x811, "HeelsFix.esp");
        // 2026-08-29 (offset-is-the-state): this lookup is INFORMATIONAL ONLY. The heel fix gates
        // purely on the node lift (npcNode->local.translate.z) and runs with or without this form.
        if (g_heelsFixSpell)
            logger::info("Heels Fix found (worker ability {:08X}) — note: the heel fix reads the NODE OFFSET, "
                         "never this spell (it is Papyrus-churned: cell-detach removes it).",
                         g_heelsFixSpell->GetFormID());
        else
            logger::info("Heels Fix (HeelsFix.esp) not detected — heel fix still ACTIVE: it mirrors any lift "
                         "found on the \"NPC\" node (0.01..40u), whoever wrote it. Barefoot reads 0 = no-op.");
    }
    bool HeelsFixHeeled(RE::Actor* actor) { return g_heelsFixSpell && actor && actor->HasSpell(g_heelsFixSpell); }

    bool HeelsFixPresent() { return g_hfPresent.load(std::memory_order_relaxed); }
    bool TurnMirrorWriteOn() { return ObjectHold::TurnMirrorKnobOn() && HeelsFixPresent() && Ini::FeatureHeelsFixFollow(); }
    bool HfSignedEff() { return (ObjectHold::HeelFixSignedOn() && HeelsFixPresent()) || TurnMirrorWriteOn(); }
    bool HfScaledEff() { return ObjectHold::HeelFixScaledOn() || TurnMirrorWriteOn(); }

    bool TurnMirrorPivotsOn()   { return ObjectHold::TurnMirrorPivotsKnobOn() && TurnMirrorWriteOn(); }
    bool TurnMirrorChopOn()     { return ObjectHold::TurnMirrorChopKnobOn() && TurnMirrorWriteOn(); }
    bool TurnMirrorLiftOn()     { return ObjectHold::TurnMirrorLiftKnobOn() && TurnMirrorWriteOn(); }
    bool TurnMirrorPelvisWcOn() { return ObjectHold::TurnMirrorPelvisWcKnobOn() && TurnMirrorWriteOn(); }

    static std::atomic<int> s_tmState{ -1 };
    static int TurnMirrorStateCode()
    {
        if (!ObjectHold::TurnMirrorKnobOn()) return 0;
        if (!HeelsFixPresent()) return 2;
        if (!Ini::FeatureHeelsFixFollow()) return 3;
        return 1;
    }

    static void TurnMirrorStateTick()
    {
        const int code = TurnMirrorStateCode();
        if (s_tmState.load(std::memory_order_relaxed) == code) return;
        const int was = s_tmState.exchange(code, std::memory_order_relaxed);
        if (was == code) return;
        switch (code) {
        case 1:
            logger::info("TURNMIRROR STATE: write ON (turnMirror 1, Heels Fix present) - the root fix comes with it (heelFixSigned/Scaled act as 1)");
            break;
        case 2:
            logger::info("TURNMIRROR STATE: write OFF - turnMirror 1 IGNORED, Heels Fix is not installed");
            break;
        case 3:
            logger::info("TURNMIRROR STATE: write OFF - turnMirror 1 IGNORED, [Features] bHeelsFixFollow is 0 (the installer's choice)");
            break;
        default:
            logger::info("TURNMIRROR STATE: write OFF (turnMirror 0) - heelFixSigned / heelFixScaled are their own knobs again ({} / {})",
                         ObjectHold::HeelFixSignedOn() ? 1 : 0, ObjectHold::HeelFixScaledOn() ? 1 : 0);
            break;
        }
    }

    static std::string HfJsonNum(const std::string& a_txt, const char* a_key)
    {
        const std::string k = std::string("\"") + a_key + "\"";
        const auto        p = a_txt.find(k);
        if (p == std::string::npos) return "?";
        const auto c = a_txt.find(':', p + k.size());
        if (c == std::string::npos) return "?";
        const char* s = a_txt.c_str() + c + 1;
        char*       e = nullptr;
        const float v = std::strtof(s, &e);
        if (!e || e == s || !std::isfinite(v)) return "?";
        return fmt::format("{:g}", v);
    }

    void LogHeelsFixFeature()
    {
        const bool  present = HeelsFixPresent();
        const float kv      = ObjectHold::g_tune.turnMirror;
        const bool  ini     = Ini::FeatureHeelsFixFollow();
        const bool  on      = TurnMirrorWriteOn();
        if (!present) {
            const std::string what = (!g_hfEffect && !g_hfQuest)
                                         ? std::string("Heels Fix NOT installed (HeelsFix.esp not loaded)")
                                         : fmt::format("Heels Fix NOT recognised (HeelsFix.esp: correct effect 0x803 {}, quest 0x807 {})",
                                                       g_hfEffect ? "found" : "NOT found", g_hfQuest ? "found" : "NOT found");

            logger::info("PPB FEATURES: Heels Fix follow = OFF - {} | turnMirror {:g} is ignored, heelFixSigned's negative root acts as 0 | the RaceMenu "
                         "heel follow (heelFix) is unchanged | turnMirrorPivots / turnMirrorChop / turnMirrorLift / turnMirrorPelvisWc ignored", what, kv);
        } else {
            std::error_code ec;
            const bool      scripts = std::filesystem::exists("Data/Scripts/HeelsFixCorrectEffect.pex", ec);
            std::string     json, settings;
            if (std::FILE* f = nullptr; fopen_s(&f, "Data/SKSE/Plugins/HeelsFix/HeelsFix.json", "rb") == 0 && f) {
                char buf[4096];
                for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) json.append(buf, n);
                std::fclose(f);
                settings = fmt::format("NPC fixes {}, SPID {}, advanced {}, scaled actors {}, scaled without heels {}, thigh {}/{}, lean fwd {}, lean back {}",
                                       HfJsonNum(json, "g_enable_npc_fixes"), HfJsonNum(json, "g_enable_npc_spid"), HfJsonNum(json, "g_enable_npc_advanced"),
                                       HfJsonNum(json, "g_correct_scaled_actors"), HfJsonNum(json, "g_correct_scaled_noheel"),
                                       HfJsonNum(json, "g_thigh_factor"), HfJsonNum(json, "g_thigh_factor_ss"), HfJsonNum(json, "g_lean_forward_factor"),
                                       HfJsonNum(json, "g_lean_back_factor"));
            } else
                settings = "settings file not found";
            logger::info("PPB FEATURES: Heels Fix follow = {} [PPB_tuning.txt turnMirror {:g} | PPB.ini / PPB_Options.ini [Features] bHeelsFixFollow={}{}] | "
                         "Heels Fix found: HeelsFix.esp loaded (correct effect 0x803, quest 0x807), scripts HeelsFixCorrectEffect.pex {}, pure Papyrus "
                         "(no DLL) | its saved settings (SKSE/Plugins/HeelsFix/HeelsFix.json): {} | RaceMenu (SKEE) interface {} | when ON: the root both "
                         "ways x her scale + the turns on CME Pelvis [Pelv], CME L Hip, CME R Hip, CME Spine [Spn0] are followed"

                         " + the joints below its helpers move with the turn (turnMirrorPivots {:g}) + the chopping block's root / CME Body net "
                         "(turnMirrorChop {:g}) + its lifts above 40 u (turnMirrorLift {:g}) + her pelvis World Collider on CME Pelvis [Pelv] "
                         "(turnMirrorPelvisWc {:g})",
                         on ? "ON" : "OFF", kv, ini ? 1 : 0, (!ini && ObjectHold::TurnMirrorKnobOn()) ? " - the installer's choice" : "",
                         scripts ? "present" : "NOT found - Heels Fix will write nothing", settings,
                         Interop::HasSkee() ? "found" : "NOT found - Heels Fix disables itself without NiOverride",
                         ObjectHold::g_tune.turnMirrorPivots, ObjectHold::g_tune.turnMirrorChop, ObjectHold::g_tune.turnMirrorLift,
                         ObjectHold::g_tune.turnMirrorPelvisWc);
        }
        s_tmState.store(TurnMirrorStateCode(), std::memory_order_relaxed);
    }

    // ── STICKY HEEL GATE (2026-07-31, user-diagnosed) ───────────────────────────────────
    // Heels Fix's periodic refresh (MCM: check for stuck heels every N minutes) REMOVES its
    // ability spell and re-adds it 0.5s later (HeelsFixRefreshEffect.psc: RemoveSpell ->
    // Wait(0.5) -> re-add). Gating on HasSpell per frame therefore inherits the flicker —
    // and when the Papyrus re-add loses its race, the spell stays OFF for minutes while the
    // NiOverride offset (the thing we actually read) persists: her visual stays heeled, PPB
    // dropped the bias, her Havok body sat 8u low. Measured live: offset 8->0->8->0 within
    // 175ms at 23:12:51, then stuck low until a 3D rebuild.
    // FIX: the spell only needs to be seen ONCE per actor — after that the NODE OFFSET is
    // the authority (it is Heels Fix's own persistent output; unequipping heels removes it,
    // so z reads 0 and the bias drops naturally with no spell involved).
    static std::mutex s_heeledOnceMx;
    static std::set<std::uint32_t> s_heeledOnce;
    bool HeeledSticky(RE::Actor* actor)
    {
        if (!actor) return false;
        const std::uint32_t id = actor->GetFormID();
        if (HeelsFixHeeled(actor)) {
            std::lock_guard<std::mutex> g(s_heeledOnceMx);
            s_heeledOnce.insert(id);
            return true;
        }
        std::lock_guard<std::mutex> g(s_heeledOnceMx);
        return s_heeledOnce.count(id) != 0;
    }
    void ClearHeeledSticky()
    {
        std::lock_guard<std::mutex> g(s_heeledOnceMx);
        s_heeledOnce.clear();
    }

    struct HeelRec {
        std::uint64_t frame{ ~0ull };
        bool          armed{ false };
        float         subZ{ 0.f };
        int           sayState{ -1 };
        int           sayRule{ -1 };
        float         sayZ{ 0.f }, sayS{ 1.f };
        float         sayWorldU{ 0.f };
        float         sayBz{ 0.f };

        std::uint64_t downFrame{ HeelDownRule::kNone };
        float         downX{ 0.f };
        bool          downFree{ false };
    };
    enum HeelSay : int { kHsNone = 0, kHsArmed, kHsNotFollowed, kHsRagdoll, kHsNoScale, kHsChop };
    static std::mutex                                 s_heelMx;
    static std::unordered_map<std::uint32_t, HeelRec> s_heelRec;
    static std::atomic<std::uint32_t>                 s_heelRecN{ 0 };
    static std::atomic<std::uint32_t>                 s_heelDownN{ 0 };

    struct HeelUsed {
        std::uint64_t frame{ ~0ull };
        bool          carried{ false };
        bool          down{ false };
        std::uint32_t uncarried{ 0 };

        std::uint64_t carriedFrame{ HeelPairRule::kNone };
        std::uint32_t uncarriedDt0{ 0 };
        float         lastDt{ 0.f };
        bool          bridgeSaid{ false };
    };
    static std::unordered_map<std::uint32_t, HeelUsed> s_heelUsed;
    static std::atomic<std::uint32_t>                   s_heelUsedN{ 0 };
    static std::atomic<std::uint64_t>                   s_heelPairSkip{ 0 };

    static std::atomic<std::uint64_t>                   s_heelDt0{ 0 }, s_heelDt0Carried{ 0 }, s_heelBridged{ 0 };

    bool HeelGateFollows(float a_z)
    {
        if (HfSignedEff()) {
            if (TurnMirrorLiftOn()) return std::isfinite(a_z) && std::fabs(a_z) > 0.01f;
            return std::isfinite(a_z) && std::fabs(a_z) > 0.01f && a_z <= 40.f;
        }
        return !(a_z <= 0.01f || a_z > 40.f);
    }

    bool HeelWorldScaleOf(const RE::NiAVObject* a_npcNode, const RE::NiAVObject* a_root, float& a_S)
    {
        const float sp = (a_npcNode && a_npcNode->parent) ? a_npcNode->parent->world.scale : std::numeric_limits<float>::quiet_NaN();
        if (std::isfinite(sp) && sp > 0.f) { a_S = sp; return true; }
        const float sr = a_root ? a_root->world.scale : std::numeric_limits<float>::quiet_NaN();
        if (std::isfinite(sr) && sr > 0.f) { a_S = sr; return true; }
        a_S = 1.f;
        return false;
    }

    static void HeelSayStore(RE::Actor* a_actor, float a_z, float a_S, bool a_sOk, int a_say, int a_rule, float a_worldU, bool a_store,
                             bool a_armed, float a_subZ, float a_bz = 0.f, float a_Sb = 1.f, float a_downX = 0.f)
    {
        const std::uint32_t id     = a_actor->GetFormID();
        const bool          newRec = a_armed || a_say != kHsNone;
        if (!newRec && s_heelRecN.load(std::memory_order_relaxed) == 0) return;
        std::string line;
        {
            std::lock_guard<std::mutex> lk(s_heelMx);
            auto it = s_heelRec.find(id);
            if (it == s_heelRec.end()) {
                if (!newRec) return;
                it = s_heelRec.emplace(id, HeelRec{}).first;
                s_heelRecN.store(static_cast<std::uint32_t>(s_heelRec.size()), std::memory_order_relaxed);
            }
            HeelRec& r = it->second;
            if (a_store) {
                r.frame = PerfSys::FrameNo();
                r.armed = a_armed;
                r.subZ  = a_armed ? a_subZ : 0.f;
            }
            {
                const std::uint64_t df = HeelDownRule::FileDown(a_say == kHsRagdoll, PerfSys::FrameNo());
                if (df != HeelDownRule::kNone && r.downFrame == HeelDownRule::kNone) s_heelDownN.fetch_add(1, std::memory_order_relaxed);
                if (df == HeelDownRule::kNone && r.downFrame != HeelDownRule::kNone) {
                    s_heelDownN.fetch_sub(1, std::memory_order_relaxed);
                    r.downFree = false;
                }
                r.downFrame = df;
                r.downX     = a_downX;
            }
            const bool changed = a_say != r.sayState || a_rule != r.sayRule || std::fabs(a_z - r.sayZ) > 0.005f || std::fabs(a_S - r.sayS) > 0.0005f ||
                                 (a_say == kHsChop && std::fabs(a_bz - r.sayBz) > 0.005f);
            if (changed && a_say == kHsChop) {

                const char* nm = a_actor->GetDisplayFullName();
                line = fmt::format("HEELFIX {:08X} '{}' chop block: root {:+.2f} u x {:.3f} + CME Body {:+.2f} u x {:.3f} = net {:+.2f} u -> bias {} "
                                   "(turnMirrorChop) | her COM's children composed without CME Body's lift | was {:.2f}",
                                   id, nm ? nm : "", a_z, a_S, a_bz, a_Sb, a_worldU,
                                   a_armed ? fmt::format("{:+.2f} u", a_worldU) : std::string("+0.00 u (nothing to lift: no bias armed)"), r.sayWorldU);
                r.sayState  = a_say;
                r.sayRule   = a_rule;
                r.sayZ      = a_z;
                r.sayS      = a_S;
                r.sayBz     = a_bz;
                r.sayWorldU = a_armed ? a_worldU : 0.f;
            } else if (changed) {
                const char*       nm  = a_actor->GetDisplayFullName();
                const std::string sc  = a_sOk ? fmt::format("x scale {:.3f} = {:+.2f} u in the world", a_S, a_z * a_S)
                                              : std::string("x scale n/a (her world scale is not a number above 0)");
                const char*       sgn = (a_rule & 1) ? "signed" : "positive band only = today's";
                const char*       scl = (a_rule & 2) ? "scaled" : "unscaled = today's";
                std::string       what;
                switch (a_say) {
                case kHsArmed:
                    what = fmt::format("bias armed {:+.2f} u in the world ({}, {})", a_worldU, sgn, scl);
                    break;
                case kHsNotFollowed:
                    what = fmt::format("NOT followed ({})", !std::isfinite(a_z) ? "not a number" : a_z > 40.f ? "above the 40 u sanity"
                                                                                  : "negative - heelFixSigned 0 = today's band 0.01..40 u");
                    break;
                case kHsRagdoll:
                    what = ObjectHold::HeelFixDownOn()
                               ? "bias OFF: knocked down (her ragdoll state: nobody drives her bodies, half A raises nothing) - half B goes on: while her bodies are free her lift comes out of her drawn root "
                                 "(heelFixDown 1; the HEELDOWN lines)"
                               : "bias OFF: knocked down (her ragdoll state - her bodies are free physics, both halves stand down)";
                    break;
                case kHsNoScale:
                    what = "bias OFF: heelFixScaled 1 but her world scale is not a number above 0 - nothing to multiply by";
                    break;
                default:
                    what = "no lift: bias off";
                    break;
                }
                line = fmt::format("HEELFIX {:08X} '{}' root {:+.2f} u (node) {} -> {} | was {:.2f}", id, nm ? nm : "", a_z, sc, what, r.sayWorldU);
                r.sayState  = a_say;
                r.sayRule   = a_rule;
                r.sayZ      = a_z;
                r.sayS      = a_S;
                r.sayWorldU = a_say == kHsArmed ? a_worldU : 0.f;
            }
        }
        if (!line.empty()) logger::info("{}", line);
    }

    static bool HeelStoredSub(std::uint32_t a_id, bool& a_armed, float& a_z)
    {
        const std::uint64_t fn = PerfSys::FrameNo();
        std::lock_guard<std::mutex> lk(s_heelMx);
        const auto it = s_heelRec.find(a_id);
        if (it == s_heelRec.end() || it->second.frame == ~0ull || it->second.frame + 1 < fn) return false;
        a_armed = it->second.armed;
        if (a_armed) a_z = it->second.subZ;
        return true;
    }

    static bool HeelDownOf(std::uint32_t a_id, float& a_x, bool& a_wasFree)
    {
        if (s_heelDownN.load(std::memory_order_relaxed) == 0) return false;
        const std::uint64_t fn = PerfSys::FrameNo();
        std::lock_guard<std::mutex> lk(s_heelMx);
        const auto it = s_heelRec.find(a_id);
        if (it == s_heelRec.end() || !HeelDownRule::SaidDown(it->second.downFrame, fn)) return false;
        a_x       = it->second.downX;
        a_wasFree = it->second.downFree;
        return true;
    }
    static void HeelDownFree(std::uint32_t a_id)
    {
        std::lock_guard<std::mutex> lk(s_heelMx);
        const auto it = s_heelRec.find(a_id);
        if (it != s_heelRec.end()) it->second.downFree = true;
    }

    static HeelDownRule::Drv HeelDriverBytes(const RE::hkbRagdollDriver* a_d, int& a_mode)
    {
        const auto* b = reinterpret_cast<const std::uint8_t*>(a_d);
        a_mode        = b[HeelDownRule::kOffWfmMode];
        return { b[HeelDownRule::kOffEnabled] != 0, b[HeelDownRule::kOffPowered] != 0, b[HeelDownRule::kOffRigid] != 0, b[HeelDownRule::kOffPoseUsed] != 0, b[HeelDownRule::kOffAllKeyed] != 0 };
    }

    struct HeelDownSeen {
        std::int64_t  ns{ 0 };
        std::uint32_t posts{ 0 }, taken{ 0 }, driven{ 0 }, notBody{ 0 };
        int           c7{ -1 }, c8{ -1 }, ca{ -1 }, mode{ -1 };
        int           freeAt{ -1 };
        int           modeFree{ -1 };
        float         lift0{ 0.f }, lift{ 0.f };
        std::uint32_t lifts{ 0 };
        bool          startSaid{ false };
        std::uint32_t n{ 0 };
        float         sumU{ 0.f }, sumUp{ 0.f }, maxU{ 0.f }, lastU{ 0.f }, lastUp{ 0.f }, scale{ 1.f };
    };
    static std::mutex                                      s_hdMx;
    static std::unordered_map<std::uint32_t, HeelDownSeen> s_hd;
    static std::atomic<std::uint32_t>                      s_hdN{ 0 };
    static void HeelDownFile(std::uint32_t a_id, const HeelDownRule::Drv& a_d, int a_mode, bool a_taken, float a_lift)
    {
        std::lock_guard<std::mutex> lk(s_hdMx);
        const auto     em = s_hd.try_emplace(a_id);
        HeelDownSeen&  s  = em.first->second;
        if (em.second) {
            s_hdN.store(static_cast<std::uint32_t>(s_hd.size()), std::memory_order_relaxed);
            s.ns    = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
            s.c7    = a_d.powered ? 1 : 0;
            s.c8    = a_d.rigid ? 1 : 0;
            s.ca    = a_d.poseUsed ? 1 : 0;
            s.mode  = a_mode;
            s.lift0 = s.lift = a_lift;
        }
        if (s.freeAt < 0 && HeelDownRule::Free(a_d)) {
            s.freeAt   = static_cast<int>(s.posts);
            s.modeFree = a_mode;
        }
        ++s.posts;
        s.taken += a_taken ? 1 : 0;
        s.driven += a_d.rigid ? 1 : 0;
        s.notBody += HeelDownRule::FromBodies(a_d) ? 0 : 1;
        if (std::fabs(a_lift - s.lift) > 0.005f) {
            ++s.lifts;
            s.lift = a_lift;
        }
    }
    static void TurnMirrorClear();

    static void RetireRootHold(RE::NiPointer<RE::NiAVObject>& a_hold)
    {
        PassengerRule::RetireHold(a_hold, FrameLanes::HeldListOn(), [](RE::NiPointer<RE::NiAVObject>&& a_h) {
            FrameLanes::HeldTree t;
            t.root = std::move(a_h);
            FrameLanes::DeferRelease(std::move(t));
        });
    }
    struct ChopNode {
        RE::NiPointer<RE::NiAVObject> rootHold;
        const void*     root{ nullptr };
        const void*     rag{ nullptr };
        RE::NiAVObject* body{ nullptr };
        bool            xySaid{ false };
        std::uint64_t   epoch{ 0 };
    };
    static std::unordered_map<std::uint32_t, ChopNode> s_chopNode;
    static ChopNode& ChopNodeOf(std::uint32_t a_id, RE::NiAVObject* a_root, const void* a_rag)
    {
        ChopNode&           c        = s_chopNode[a_id];
        const std::uint64_t ep       = PpbEpoch::Of(a_id, a_root, a_rag, "the chopping block");
        const bool          addrSame = c.root == static_cast<const void*>(a_root) && c.rag == a_rag;
        if (EpochRule::CaughtNote(addrSame, c.epoch, ep)) PpbEpoch::Caught("the chopping block (ChopNode)", a_id, a_root, c.epoch, ep);
        if (!EpochRule::Same(addrSame, c.epoch, ep)) {
            RetireRootHold(c.rootHold);
            c        = ChopNode{};
            c.root   = a_root;
            c.rootHold.reset(a_root);
            c.rag    = a_rag;
            c.epoch  = ep;
            c.body   = a_root->GetObjectByName("CME Body [Body]");
        }
        return c;
    }

    static void ApplyHeelFix(RE::Actor* actor, RE::hkbRagdollDriver* driver, void* generatorOutputRaw)
    {
        if (!ObjectHold::HeelFixEnabled()) return;
        auto* root = actor ? actor->Get3D() : nullptr;
        if (!root) return;
        auto* npcNode = root->GetObjectByName("NPC");
        if (!npcNode) return;
        // ★ THE OFFSET IS THE STATE (user, 2026-08-29): "if she is 7u off the ground on heels,
        // that means Heels Fix is ON." Heels Fix's own output IS the lift it wrote onto the XP32
        // "NPC" node — so we READ that state and mirror it, every drive. The old sticky gate
        // ("the ability must be seen reading ON once per session before the offset is trusted")
        // waited for a transient EVENT to re-occur instead of reading the state that exists; it
        // cleared on every load, and any session where the ability never happened to read ON left
        // a visibly-heeled NPC with her collision on the ground — silently. Heels Fix remains the
        // sole authority precisely BECAUSE the offset is its own output; the sane band below is
        // the only guard needed (0 = barefoot, >40u = not a heel).
        const float heelZ = npcNode->local.translate.z;

        const bool hfSigned = HfSignedEff(), hfScaled = HfScaledEff();
        const int  rule     = (hfSigned ? 1 : 0) | (hfScaled ? 2 : 0);
        float      S        = 1.f;
        const bool sOk      = HeelWorldScaleOf(npcNode, root, S);
        int        say      = kHsNone;
        float      worldU   = 0.f;

        if (TurnMirrorChopOn() && std::isfinite(heelZ)) {
            ChopNode& cn = ChopNodeOf(actor->GetFormID(), root, driver ? static_cast<const void*>(driver->ragdoll) : nullptr);
            if (RE::NiAVObject* const body = cn.body) {
                const RE::NiPoint3& bt = body->local.translate;
                if (std::isfinite(bt.z) && std::fabs(bt.z) > 0.01f) {
                    if (!(std::fabs(bt.x) <= 0.01f && std::fabs(bt.y) <= 0.01f)) {
                        if (!cn.xySaid) {
                            cn.xySaid = true;
                            const char* nm = actor->GetDisplayFullName();
                            logger::info("HEELFIX {:08X} '{}' chop block NOT mirrored (turnMirrorChop): CME Body [Body] carries an x / y part ({:+.2f}, {:+.2f}; "
                                         "z {:+.2f}) - not Heels Fix's (it writes z only): the root alone is followed, as in s3",
                                         actor->GetFormID(), nm ? nm : "", bt.x, bt.y, bt.z);
                        }
                    } else {
                        float       Sb  = 1.f;
                        const float sbp = body->parent ? body->parent->world.scale : std::numeric_limits<float>::quiet_NaN();
                        const bool  sbOk = std::isfinite(sbp) && sbp > 0.f;
                        if (sbOk) Sb = sbp;
                        const float bz    = bt.z;
                        float       subZ  = 0.f;
                        bool        armed = false;
                        float       downX = 0.f;
                        if (actor->IsInRagdollState()) {
                            say   = kHsRagdoll;
                            downX = (sOk && sbOk) ? bz * Sb / S : std::numeric_limits<float>::quiet_NaN();
                        }
                        else if (!sOk || !sbOk)
                            say = kHsNoScale;
                        else {
                            constexpr float kSkyrimToHavok = 0.0142875f;
                            const float     net            = heelZ * S + bz * Sb;
                            t_chopBody = body;
                            armed      = std::isfinite(net) && std::fabs(net) > 0.01f;
                            if (armed) {
                                worldU          = net;
                                t_heelDriveBias = net * kSkyrimToHavok;
                                subZ            = net / S;
                                HopLog::NoteHeelA(subZ);
                            }
                            say = kHsChop;
                        }
                        HeelSayStore(actor, heelZ, S, sOk, say, rule, worldU, true, armed, subZ, bz, Sb, downX);
                        (void)driver; (void)generatorOutputRaw;
                        return;
                    }
                }
            }
        }
        if (!HeelGateFollows(heelZ))
            say = (std::fabs(heelZ) > 0.01f || !std::isfinite(heelZ)) ? kHsNotFollowed : kHsNone;

        else if (actor->IsInRagdollState())
            say = kHsRagdoll;
        else if (hfScaled && !sOk)
            say = kHsNoScale;
        else {
            constexpr float kSkyrimToHavok = 0.0142875f;
            if (hfScaled) {
                worldU          = heelZ * S;
                t_heelDriveBias = worldU * kSkyrimToHavok;
            } else {
                worldU          = heelZ;
                t_heelDriveBias = heelZ * kSkyrimToHavok;          // ← THE lever (v3, in-VR confirmed: ragdoll +8u):
                                                                   //   consumed by the inner-controller chain hook
                                                                   //   (0xA26C05); the earlier track/character writes
                                                                   //   were decorative and are gone.
            }
            HopLog::NoteHeelA(heelZ);
            say = kHsArmed;
        }

        HeelSayStore(actor, heelZ, S, sOk, say, rule, worldU, hfSigned || hfScaled, say == kHsArmed, heelZ);
        (void)driver; (void)generatorOutputRaw;
    }

    static RE::Actor* GetActorFromDriver(RE::hkbRagdollDriver* driver);   // defined below

    void HeelBiasUsed() { t_heelBiasUsed = true; }

    void HeelDriveDone(float a_deltaTime)
    {
        const std::uint32_t id    = t_heelArmId;
        RE::Actor* const    actor = t_heelArmActor;
        const bool          used  = t_heelBiasUsed;
        const bool          armed = t_heelArmed;
        t_heelArmId    = 0;
        t_heelArmActor = nullptr;
        t_heelBiasUsed = false;
        t_heelArmed    = false;
        if (!id) return;
        if (!armed && s_heelUsedN.load(std::memory_order_relaxed) == 0) return;
        const bool dt0 = !(a_deltaTime > 0.f);
        if (armed && dt0) {
            s_heelDt0.fetch_add(1, std::memory_order_relaxed);
            if (used) s_heelDt0Carried.fetch_add(1, std::memory_order_relaxed);
        }
        std::string line;
        {
            std::lock_guard<std::mutex> lk(s_heelMx);
            auto it = s_heelUsed.find(id);
            if (it == s_heelUsed.end()) {
                if (!armed) return;
                it = s_heelUsed.emplace(id, HeelUsed{}).first;
                s_heelUsedN.store(static_cast<std::uint32_t>(s_heelUsed.size()), std::memory_order_relaxed);
            }
            HeelUsed& u = it->second;

            u.frame   = PerfSys::FrameNo();
            u.carried = armed && used;
            u.carriedFrame = HeelPairRule::File(u.carriedFrame, u.frame, armed, used);
            u.lastDt       = a_deltaTime;
            if (u.carried) {
                if (u.down) {
                    const char* nm = actor ? actor->GetDisplayFullName() : nullptr;
                    line = fmt::format("HEELFIX {:08X} '{}' half B PAIRED again: her drive carries the heel bias into PLANCK's drive once more - taken out as before "
                                       "(after {} armed drive(s) PLANCK did not carry, {} of them with deltaTime 0 = no physics step; {} half-B post(s) stood down this "
                                       "session; armed drives with deltaTime 0 this session {}, carried {})",
                                       id, nm ? nm : "", u.uncarried, u.uncarriedDt0, s_heelPairSkip.load(std::memory_order_relaxed),
                                       s_heelDt0.load(std::memory_order_relaxed), s_heelDt0Carried.load(std::memory_order_relaxed));
                    u.down = false;
                }
                u.uncarried    = 0;
                u.uncarriedDt0 = 0;
            } else if (armed) {
                ++u.uncarried;
                if (dt0) ++u.uncarriedDt0;

            }
        }
        if (!line.empty()) logger::info("{}", line);
    }

    static std::atomic<std::uint32_t> s_hrLive{ 0 };
    bool HeelRetLive() { return s_hrLive.load(std::memory_order_relaxed) != 0; }
    static bool HeelRootLineZ(RE::hkbRagdollDriver* driver, const void* generatorOutputRaw, float& a_z);                 // defined below
    static bool HeelRetPost(std::uint32_t id, float heelZ, const float* a_before, float a_after, float& a_frac);        // defined below

    void ApplyHeelPostFix(RE::hkbRagdollDriver* driver, void* generatorOutputRaw, const float* a_heelRetBefore)
    {
        if (!ObjectHold::HeelFixEnabled() || !driver || !generatorOutputRaw) return;
        auto* actor = GetActorFromDriver(driver);
        if (!actor || actor == RE::PlayerCharacter::GetSingleton()) return;
        auto* root = actor->Get3D();
        if (!root) return;
        auto* npcNode = root->GetObjectByName("NPC");
        if (!npcNode) return;
        // ⚠ 2026-08-01: converting only ONE half made her float 8u — the two halves are one
        // mechanism and MUST read the same gate. 2026-08-29: BOTH halves now read the OFFSET
        // ITSELF (user: "if she is 7u off the ground on heels, Heels Fix is ON") — the node lift
        // is Heels Fix's own output, the state, not a proxy for it. The sane band below is the
        // whole gate, identical to the drive half.
        float heelZ = npcNode->local.translate.z;

        bool stored = false, storedArmed = false;
        if (HfSignedEff() || HfScaledEff())
            stored = HeelStoredSub(actor->GetFormID(), storedArmed, heelZ);

        const bool        downKey = ObjectHold::HeelFixDownOn();
        bool              taken = false, wasFree = false;
        float             downX = 0.f;
        HeelDownRule::Drv dv{};
        int               wfmMode = -1;
        if (HeelDownOf(actor->GetFormID(), downX, wasFree)) {
            dv = HeelDriverBytes(driver, wfmMode);
            const auto* st    = actor->AsActorState();
            const int   knock = st ? static_cast<int>(st->GetKnockState()) : 0;
            const auto  act   = HeelDownRule::Judge(downKey, true, dv, wasFree, knock, HeelGateFollows(heelZ), heelZ, downX);
            if (!wasFree && HeelDownRule::Free(dv)) HeelDownFree(actor->GetFormID());
            if (act == HeelDownRule::kTake) {
                taken = true;
                heelZ += downX;
            } else {
                HeelDownFile(actor->GetFormID(), dv, wfmMode, false, heelZ + downX);
                if (act == HeelDownRule::kNothing) return;
            }
        }
        if (taken) {

        } else if (stored) {
            if (!storedArmed) return;
        } else if (heelZ <= 0.01f || heelZ > 40.f) return;
        if (!taken && HeelDownRule::FlagStops(downKey, actor->IsInRagdollState(), stored && storedArmed)) return;
        auto* gen = reinterpret_cast<Hkb::GeneratorOutput*>(generatorOutputRaw);
        auto* hdr = Hkb::GetHeader(gen, Hkb::TRACK_POSE);
        if (!hdr || hdr->numData < 1 || hdr->onFraction <= 0.f) return;
        auto* pose = reinterpret_cast<RE::hkQsTransform*>(Hkb::GetData(gen, hdr));

        bool  blendIn = false;
        float frac    = 1.f;
        if (!taken && s_hrLive.load(std::memory_order_relaxed) != 0) {
            float after = std::numeric_limits<float>::quiet_NaN();
            if (a_heelRetBefore) HeelRootLineZ(driver, generatorOutputRaw, after);
            blendIn = HeelRetPost(actor->GetFormID(), heelZ, a_heelRetBefore, after, frac);
        }

        if (!taken && ObjectHold::HeelFixPairedOn()) {
            const std::uint64_t fnP    = PerfSys::FrameNo();
            bool                paired = false;
            std::string         lineP;
            {
                std::lock_guard<std::mutex> lkp(s_heelMx);
                const auto u = s_heelUsed.find(actor->GetFormID());
                if (u != s_heelUsed.end()) {
                    HeelUsed& h = u->second;
                    paired      = HeelPairRule::Paired(h.carriedFrame, fnP);
                    if (paired && !h.carried && h.frame != ~0ull) {
                        const std::uint64_t nb = s_heelBridged.fetch_add(1, std::memory_order_relaxed) + 1;
                        if (!h.bridgeSaid) {
                            h.bridgeSaid   = true;
                            const char* nm = actor->GetDisplayFullName();
                            lineP = fmt::format("HEELFIX {:08X} '{}' half B BRIDGED a drive PLANCK did not carry (its deltaTime {:.4f} s{}): her last CARRIED drive was frame {}, "
                                                "now {} - her Havok bodies still stand raised by it, so the lift is taken out as usual (B75 - B78 stood down here: her whole "
                                                "pose drawn her heel height high for one frame) | said once per NPC; this session: {} bridged, armed drives with deltaTime 0 "
                                                "{} (carried {})",
                                                u->first, nm ? nm : "", h.lastDt, !(h.lastDt > 0.f) ? " = no physics step" : "", h.carriedFrame, fnP, nb,
                                                s_heelDt0.load(std::memory_order_relaxed), s_heelDt0Carried.load(std::memory_order_relaxed));
                        }
                    }
                    if (!paired && !h.down) {
                        h.down         = true;
                        const char* nm = actor->GetDisplayFullName();
                        lineP = fmt::format("HEELFIX {:08X} '{}' half B STANDS DOWN (heelFixPaired 1): no drive of hers carried the heel bias into PLANCK's drive this update or "
                                            "the one before ({}; {} armed drive(s) not carried since, {} of them with deltaTime 0) - she is not in PLANCK's active set: her "
                                            "Havok bodies are passengers - nothing is taken out of her drawn root until a drive carries it again (B74 took it out anyway: "
                                            "one half alone)",
                                            u->first, nm ? nm : "", h.carriedFrame == HeelPairRule::kNone ? std::string("never carried")
                                                                                                           : fmt::format("her last carried drive: frame {}, now {}", h.carriedFrame, fnP),
                                            h.uncarried, h.uncarriedDt0);
                    }
                }
            }
            if (!lineP.empty()) logger::info("{}", lineP);
            if (!paired) {
                s_heelPairSkip.fetch_add(1, std::memory_order_relaxed);
                return;
            }
        }
        alignas(16) float t[4];
        _mm_store_ps(t, pose[0].translation.quad);
        if (blendIn)
            t[2] -= heelZ * frac;
        else
            t[2] -= heelZ;                                     // root bone, model space, game units
        pose[0].translation.quad = _mm_load_ps(t);
        HopLog::NoteHeelB(blendIn ? heelZ * frac : heelZ);
        if (taken) HeelDownFile(actor->GetFormID(), dv, wfmMode, true, heelZ);
    }

    void ApplyPoseSmoothPostFix(RE::hkbRagdollDriver* driver, void* generatorOutputRaw)
    {
        if (!ObjectHold::PoseSmoothOn() || !driver || !generatorOutputRaw) return;
        auto* actor = GetActorFromDriver(driver);
        if (!actor || actor == RE::PlayerCharacter::GetSingleton()) return;
        auto* gen = reinterpret_cast<Hkb::GeneratorOutput*>(generatorOutputRaw);
        auto* hdr = Hkb::GetHeader(gen, Hkb::TRACK_POSE);
        if (!hdr || hdr->numData < 2 || hdr->onFraction <= 0.f) return;
        auto* pose = reinterpret_cast<RE::hkQsTransform*>(Hkb::GetData(gen, hdr));
        PoseSmooth::ApplyPose(actor, pose, hdr->numData, actor->IsInRagdollState());
    }

    // ── hkbRagdollDriver → Actor* ────────────────────────────────────────────
    // PLANCK's pattern: driver.character.behaviorGraph.userData is a
    // BShkbAnimationGraph*, and BShkbAnimationGraph::holder is the Actor*.
    // See PLANCK src/RE/havok.cpp (GetActorFromRagdollDriver).
    static RE::Actor* GetActorFromDriver(RE::hkbRagdollDriver* driver)
    {
        if (!driver) return nullptr;
        auto* character = driver->character;                  // hkbCharacter* at 0x80
        if (!character) return nullptr;
        auto* behaviorGraph = character->behaviorGraph.get(); // hkRefPtr<hkbBehaviorGraph> at 0x58
        if (!behaviorGraph) return nullptr;
        // hkbBehaviorGraph inherits hkbNode (via hkbGenerator/hkbBindable chain).
        // hkbNode::userData is a uint64_t at offset 0x30; PLANCK stuffs a
        // BShkbAnimationGraph* there. Read raw bytes to avoid any inheritance-
        // access weirdness across CommonLibVR versions.
        const auto userData = *reinterpret_cast<std::uint64_t*>(
            reinterpret_cast<std::uintptr_t>(behaviorGraph) + 0x30);
        if (!userData) return nullptr;
        auto* graph = reinterpret_cast<RE::BShkbAnimationGraph*>(userData);
        return graph->holder;                                 // Actor* at 0x210
    }

    // ── Math helpers (stateless; duplicated from AIHands per the split) ──────
    static int FindBoneIndex(const RE::hkaSkeleton* skel, const char* name)
    {
        if (!skel) return -1;
        const auto& bones = skel->bones;
        for (std::int32_t i = 0; i < bones.size(); ++i) {
            const char* bn = bones[i].name.c_str();
            if (bn && std::strcmp(bn, name) == 0) return i;
        }
        return -1;
    }

    // ── Quaternion ↔ matrix conversions ──────────────────────────────────────
    // Havok stores quaternions as (x,y,z,w) inside an hkVector4::quad (__m128).
    [[maybe_unused]] static RE::hkQuaternion QuatFromMatrix(const RE::NiMatrix3& m)
    {
        const auto& e = m.entry;
        float qx, qy, qz, qw;
        float tr = e[0][0] + e[1][1] + e[2][2];
        if (tr > 0.f) {
            float s = std::sqrt(tr + 1.f) * 2.f;
            qw = 0.25f * s;
            qx = (e[2][1] - e[1][2]) / s;
            qy = (e[0][2] - e[2][0]) / s;
            qz = (e[1][0] - e[0][1]) / s;
        } else if (e[0][0] > e[1][1] && e[0][0] > e[2][2]) {
            float s = std::sqrt(1.f + e[0][0] - e[1][1] - e[2][2]) * 2.f;
            qw = (e[2][1] - e[1][2]) / s;
            qx = 0.25f * s;
            qy = (e[0][1] + e[1][0]) / s;
            qz = (e[0][2] + e[2][0]) / s;
        } else if (e[1][1] > e[2][2]) {
            float s = std::sqrt(1.f + e[1][1] - e[0][0] - e[2][2]) * 2.f;
            qw = (e[0][2] - e[2][0]) / s;
            qx = (e[0][1] + e[1][0]) / s;
            qy = 0.25f * s;
            qz = (e[1][2] + e[2][1]) / s;
        } else {
            float s = std::sqrt(1.f + e[2][2] - e[0][0] - e[1][1]) * 2.f;
            qw = (e[1][0] - e[0][1]) / s;
            qx = (e[0][2] + e[2][0]) / s;
            qy = (e[1][2] + e[2][1]) / s;
            qz = 0.25f * s;
        }
        // Normalize: Havok invariant is unit quaternion. Float drift from
        // repeated matrix round-trips denormalises by tiny epsilons per
        // frame, which Havok's constraint solver is intolerant of.
        float len2 = qx*qx + qy*qy + qz*qz + qw*qw;
        if (len2 > 1e-12f) {
            float inv = 1.f / std::sqrt(len2);
            qx *= inv; qy *= inv; qz *= inv; qw *= inv;
        }
        RE::hkQuaternion q;
        q.vec.quad = _mm_setr_ps(qx, qy, qz, qw);
        return q;
    }

    // q_out = q * RotX(ang): post-multiply an X-axis rotation, i.e. rotate in the BONE'S OWN
    // local frame (local X = the finger flexion axis on XP32; positive = into the palm —
    // AIHands ArmIK verified empirically). Hamilton product against b = (sin(a/2), 0, 0, cos(a/2)).
    static RE::hkQuaternion QuatMulRotX(const RE::hkQuaternion& q, float ang)
    {
        alignas(16) float a[4];
        _mm_store_ps(a, q.vec.quad);
        const float h = 0.5f * ang, bx = std::sin(h), bw = std::cos(h);
        RE::hkQuaternion out;
        out.vec.quad = _mm_setr_ps(
            a[3] * bx + a[0] * bw,      // x
            a[1] * bw + a[2] * bx,      // y
            a[2] * bw - a[1] * bx,      // z
            a[3] * bw - a[0] * bx);     // w
        return out;
    }

    static RE::NiMatrix3 MatrixFromQuat(const RE::hkQuaternion& q)
    {
        alignas(16) float tmp[4];
        _mm_store_ps(tmp, q.vec.quad);
        float x = tmp[0], y = tmp[1], z = tmp[2], w = tmp[3];
        RE::NiMatrix3 m{};
        m.entry[0][0] = 1.f - 2.f*(y*y + z*z);
        m.entry[0][1] = 2.f*(x*y - z*w);
        m.entry[0][2] = 2.f*(x*z + y*w);
        m.entry[1][0] = 2.f*(x*y + z*w);
        m.entry[1][1] = 1.f - 2.f*(x*x + z*z);
        m.entry[1][2] = 2.f*(y*z - x*w);
        m.entry[2][0] = 2.f*(x*z - y*w);
        m.entry[2][1] = 2.f*(y*z + x*w);
        m.entry[2][2] = 1.f - 2.f*(x*x + y*y);
        return m;
    }

    static RE::NiPoint3 GetTranslation(const RE::hkQsTransform& t)
    {
        alignas(16) float tmp[4];
        _mm_store_ps(tmp, t.translation.quad);
        return { tmp[0], tmp[1], tmp[2] };
    }

    // 3x3 matrix multiply (column-vector convention; entry[row][col]).
    static RE::NiMatrix3 Mat3Mul(const RE::NiMatrix3& a, const RE::NiMatrix3& b)
    {
        RE::NiMatrix3 r{};
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) {
                r.entry[i][j] =
                    a.entry[i][0] * b.entry[0][j] +
                    a.entry[i][1] * b.entry[1][j] +
                    a.entry[i][2] * b.entry[2][j];
            }
        }
        return r;
    }

    constexpr int kHrFrames = 12;
    enum : int { kHrRamp = 0, kHrKnobOff, kHrNoBlend, kHrOver, kHrNoFraction };
    struct HrSample {
        int   calls{ 0 };
        bool  printed{ false };
        bool  line{ false };
        bool  fix{ false };
        int   why{ kHrKnobOff };
        float heelZ{ 0.f }, before{ 0.f }, after{ 0.f }, sub{ 0.f }, frac{ 1.f }, ms{ 0.f }, mult{ 1.f };
    };
    struct HrRec {

        RE::NiPointer<RE::NiAVObject> rootHold;
        RE::NiPointer<RE::NiAVObject> node;
        const void*   root{ nullptr };
        std::uint64_t resolvedAt{ 0 };
        std::string   name;
        void*         lookBody{ nullptr };

        bool          known{ false };
        bool          lookIn{ false };
        std::uint64_t lookPass{ 0 };
        std::uint32_t outRun{ 0 };
        bool          pending{ false };

        std::uint64_t pendPass{ 0 };
        std::int64_t  pendNs{ 0 };
        std::uint32_t pendOut{ 0 };

        bool          live{ false };
        std::uint64_t retFrame{ 0 };
        std::int64_t  retNs{ 0 };
        int           seenAt{ 0 };
        std::uint32_t wasOut{ 0 };
        bool          logWin{ false };
        int           pkAdd{ -1 }, pkDo{ -1 };
        bool          pkTok{ false };
        double        pkT{ 0.0 };
        bool          over{ false };
        bool          ramp{ false };
        bool          fix{ false };
        int           why{ kHrKnobOff };
        float         frac{ 1.f };
        std::uint64_t fracFrame{ ~0ull };
        float         ms{ 0.f }, mult{ 1.f };
        HrSample      s[kHrFrames];
    };
    static std::mutex                                                   s_hrMx;
    static std::unordered_map<std::uint32_t, std::unique_ptr<HrRec>>    s_hr;
    static std::uint64_t                                                s_hrPass = 0;
    static bool                                                         s_hrUsed = false;

    static void RetireHr(HrRec& a_r)
    {
        if ((!a_r.rootHold && !a_r.node) || !FrameLanes::HeldListOn()) return;
        FrameLanes::HeldTree t;
        t.root = std::move(a_r.rootHold);
        t.Take(a_r.node);
        FrameLanes::DeferRelease(std::move(t));
    }

    static std::int64_t HrNowNs() {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    static float HrTimeMult() {
        static REL::Relocation<float*> mult{ REL::Offset(0x1EC5698) };
        return *mult.get();
    }

    static bool HeelRootLineZ(RE::hkbRagdollDriver* driver, const void* generatorOutputRaw, float& a_z)
    {
        auto* gen = reinterpret_cast<Hkb::GeneratorOutput*>(const_cast<void*>(generatorOutputRaw));
        auto* hdr = Hkb::GetHeader(gen, Hkb::TRACK_POSE);
        if (!driver || !hdr || hdr->numData < 1 || hdr->onFraction <= 0.f) return false;
        const auto* pose = reinterpret_cast<const RE::hkQsTransform*>(Hkb::GetData(gen, hdr));
        auto* character = driver->character;
        const RE::hkaSkeleton* skel = (character && character->setup) ? character->setup->animationSkeleton.get() : nullptr;
        if (!pose || !skel || !skel->parentIndices.data()) return false;
        const int  n   = (std::min)(static_cast<int>(hdr->numData), static_cast<int>(skel->parentIndices.size()));
        const int  com = FindBoneIndex(skel, "NPC COM [COM ]");
        if (com < 0 || com >= n) return false;
        const auto* par = skel->parentIndices.data();
        RE::NiPoint3 p = GetTranslation(pose[com]);
        int walked = 0;
        for (int cur = par[com]; cur >= 0; cur = par[cur]) {
            if (cur >= n || ++walked > n) return false;
            alignas(16) float s[4];
            _mm_store_ps(s, pose[cur].scale.quad);
            const RE::NiMatrix3 R = MatrixFromQuat(pose[cur].rotation);
            const RE::NiPoint3  q{ p.x * s[0], p.y * s[1], p.z * s[2] };
            const RE::NiPoint3  t = GetTranslation(pose[cur]);
            p = { t.x + R.entry[0][0] * q.x + R.entry[0][1] * q.y + R.entry[0][2] * q.z,
                  t.y + R.entry[1][0] * q.x + R.entry[1][1] * q.y + R.entry[1][2] * q.z,
                  t.z + R.entry[2][0] * q.x + R.entry[2][1] * q.y + R.entry[2][2] * q.z };
        }
        if (!std::isfinite(p.z)) return false;
        a_z = p.z;
        return true;
    }

    static void HeelRetPreDrive(RE::Actor* actor, RE::hkbRagdollDriver* driver)
    {
        const bool fix = ObjectHold::HeelFixBlendInOn(), log = ObjectHold::HeelRetLogOn();
        if (!fix && !log) return;
        auto* rag = driver ? driver->ragdoll : nullptr;
        if (!actor || !rag) return;
        const std::int64_t  now   = HrNowNs();
        const std::uint64_t frame = PerfSys::FrameNo();

        std::lock_guard<std::mutex> lk(s_hrMx);
        auto it = s_hr.find(actor->GetFormID());
        if (it == s_hr.end() || !it->second) return;
        HrRec& r = *it->second;

        bool inNow = false;
        if (r.lookBody)
            for (int i = 0, nB = static_cast<int>(rag->rigidBodies.size()); i < nB; ++i)
                if (static_cast<void*>(rag->rigidBodies[i]) == r.lookBody) {
                    inNow = rag->rigidBodies[i]->world != nullptr;
                    break;
                }
        if (inNow) {

            const int seen = (r.pending && r.pendPass == s_hrPass) ? 2 : ((r.known && !r.lookIn && r.lookPass == s_hrPass) ? 1 : 0);
            if (seen) {

                r.retNs    = seen == 2 ? r.pendNs : now;
                r.wasOut   = seen == 2 ? r.pendOut : r.outRun;
                r.retFrame = frame;
                r.seenAt   = seen;
                r.logWin   = log;
                for (auto& s : r.s) s = HrSample{};
                double v = 0.0;
                r.pkAdd = DismemberGuard::PlanckGetSetting("blendInWhenAddingToWorld", v) ? (v != 0.0 ? 1 : 0) : -1;
                r.pkDo  = DismemberGuard::PlanckGetSetting("doBlending", v) ? (v != 0.0 ? 1 : 0) : -1;
                r.pkTok = DismemberGuard::PlanckGetSetting("blendInTime", v) && std::isfinite(v);
                r.pkT   = r.pkTok ? v : 0.0;
                r.over  = !(r.pkAdd == 1 && r.pkDo == 1 && r.pkTok && r.pkT > 0.0);
                r.fracFrame = ~0ull;
                if (!r.live) {
                    r.live = true;
                    s_hrLive.fetch_add(1, std::memory_order_relaxed);
                }
            }
            r.pending = false;
            r.lookIn  = true;
            r.outRun  = 0;
        }
        if (!r.live || r.fracFrame == frame) return;
        r.fracFrame = frame;
        const double realS = static_cast<double>(now - r.retNs) * 1e-9;
        const float  mult  = HrTimeMult();
        r.ms   = static_cast<float>(realS * 1000.0);
        r.mult = mult;
        r.frac = 1.f;
        if (!r.over) {

            const double elapsed = realS * static_cast<double>(mult);
            const double x       = elapsed / r.pkT;
            if (!std::isfinite(x)) r.over = true;
            else {
                r.frac = static_cast<float>(std::clamp(x, 0.0, 1.0));
                if (elapsed >= r.pkT) r.over = true;
            }
        }
        r.fix  = fix;
        r.ramp = fix && !r.over;
        r.why  = r.ramp ? kHrRamp : (!fix ? kHrKnobOff : ((r.pkAdd == 1 && r.pkDo == 1 && r.pkTok && r.pkT > 0.0) ? kHrOver : kHrNoBlend));
    }

    static bool HeelRetPost(std::uint32_t id, float heelZ, const float* a_before, float a_after, float& a_frac)
    {
        const std::uint64_t frame = PerfSys::FrameNo();
        std::lock_guard<std::mutex> lk(s_hrMx);
        auto it = s_hr.find(id);
        if (it == s_hr.end() || !it->second || !it->second->live) return false;
        HrRec& r = *it->second;
        const bool fresh = r.fracFrame == frame;
        const bool blend = fresh && r.ramp;
        a_frac = r.frac;
        const std::uint64_t k = frame - r.retFrame;
        if (r.logWin && k < static_cast<std::uint64_t>(kHrFrames)) {
            HrSample& s = r.s[k];
            ++s.calls;
            s.heelZ = heelZ;
            s.fix   = r.fix;
            s.why   = blend ? kHrRamp : (fresh ? r.why : kHrNoFraction);
            s.sub   = blend ? heelZ * r.frac : heelZ;
            s.frac  = fresh ? r.frac : std::numeric_limits<float>::quiet_NaN();
            s.ms    = r.ms;
            s.mult  = r.mult;
            s.line  = a_before && std::isfinite(*a_before) && std::isfinite(a_after);
            if (s.line) {
                s.before = *a_before;
                s.after  = a_after;
            }
        }
        return blend;
    }

    static bool HeelRetFracFor(std::uint32_t id, float& a_f)
    {
        a_f = 1.f;
        if (s_hrLive.load(std::memory_order_relaxed) == 0) return false;
        const std::uint64_t frame = PerfSys::FrameNo();
        std::lock_guard<std::mutex> lk(s_hrMx);
        const auto it = s_hr.find(id);
        if (it == s_hr.end() || !it->second || !it->second->live) return false;
        const HrRec& r = *it->second;
        if (r.fracFrame != frame || !r.ramp) return false;
        a_f = r.frac;
        return true;
    }

    bool HeelRetBefore(RE::hkbRagdollDriver* driver, const void* generatorOutputRaw, float& a_z)
    {
        a_z = std::numeric_limits<float>::quiet_NaN();
        if (!driver || !generatorOutputRaw) return false;
        auto* actor = GetActorFromDriver(driver);
        if (!actor) return false;
        {
            const std::uint64_t frame = PerfSys::FrameNo();
            std::lock_guard<std::mutex> lk(s_hrMx);
            auto it = s_hr.find(actor->GetFormID());
            if (it == s_hr.end() || !it->second) return false;
            const HrRec& r = *it->second;
            if (!r.live || !r.logWin || frame - r.retFrame >= static_cast<std::uint64_t>(kHrFrames)) return false;
        }
        HeelRootLineZ(driver, generatorOutputRaw, a_z);
        return true;
    }

    static std::string HrLine(std::uint32_t id, const HrRec& r, int k)
    {
        const HrSample& s = r.s[k];
        const std::string line = s.line
            ? fmt::format("her pose's root line: animation {:.2f} u, handed back by PLANCK {:.2f} u -> {:+.2f} u of the lift is in the "
                          "pose | subtracted {:.2f} u -> drawn {:+.2f} u off",
                          s.before, s.after, s.after - s.before, s.sub, s.after - s.before - s.sub)
            : fmt::format("her pose's root line could NOT be read (no 'NPC COM [COM ]' bone in her animation skeleton, or no pose "
                          "track) -> the lift in the pose is not known | subtracted {:.2f} u", s.sub);
        const char* onOff[3] = { "unreadable", "0", "1" };
        const char* why = s.why == kHrRamp       ? "the RAMP - PLANCK's blend fraction of her heel height was subtracted"
                        : s.why == kHrKnobOff    ? "today's code - her whole heel height was subtracted"
                        : s.why == kHrNoBlend    ? "today's code - PLANCK is not blending in (a setting is off, unreadable or not above 0)"
                        : s.why == kHrOver       ? "today's code - PLANCK's blend-in time has passed"
                                                 : "today's code - no fraction was taken for this frame (her pre-drive did not run)";
        std::string tail;
        if (k == 0)
            tail = fmt::format(" | her ragdoll was OUT of the physics world at PPB's last {} look(s) and is in it now - seen at {}",
                               r.wasOut, r.seenAt == 2 ? "PPB's frame code, before her first drive" : "her first drive (the pre-drive hook)");
        return fmt::format("HEELRET {:08X} '{}' return +{} ({:.1f} ms): heelZ {:.2f} u | {} | PLANCK blend-in by PPB's clock {} % "
                           "(blendInTime {} s, blendInWhenAddingToWorld {}, doBlending {}; the game's time multiplier {:.2f}) | "
                           "heelFixBlendIn {}: {} | {} post call(s) this frame{}",
                           id, r.name, k, s.ms, s.heelZ, line,
                           std::isfinite(s.frac) ? fmt::format("{:.0f}", s.frac * 100.f) : std::string("n/a"),
                           r.pkTok ? fmt::format("{:g}", r.pkT) : std::string("unreadable"), onOff[std::clamp(r.pkAdd, -1, 1) + 1],
                           onOff[std::clamp(r.pkDo, -1, 1) + 1], s.mult, s.fix ? 1 : 0, why, s.calls, tail);
    }

    static bool HeelDownMeasure(RE::Actor* a_a, RE::NiAVObject* a_root, float& a_u, float& a_up, float& a_S)
    {
        auto* npc  = a_root->GetObjectByName("NPC");
        auto* node = a_root->GetObjectByName("NPC COM [COM ]");
        auto* hk   = static_cast<RE::hkpRigidBody*>(node ? WcBody::BodyOn(node, nullptr) : nullptr);
        auto* cell = a_a->GetParentCell();
        auto* bw   = cell ? cell->GetbhkWorld() : nullptr;
        float R[9], P[3], tR[9], tP[3];
        if (!npc || !npc->parent || !hk || !hk->world || !bw || !WcBody::KeptOffset(a_a, 11, false, R, P)) return false;
        WcBody::OffsetTarget(node, R, P, tR, tP);
        alignas(16) float p[4];
        {
            RE::BSReadLockGuard lk(bw->worldLock);
            auto* ms = hk->GetMotionState();
            if (!ms) return false;
            _mm_store_ps(p, ms->transform.translation.quad);
        }
        constexpr float kSkyrimToHavok = 0.0142875f;
        const float     d[3]{ tP[0] - p[0] / kSkyrimToHavok, tP[1] - p[1] / kSkyrimToHavok, tP[2] - p[2] / kSkyrimToHavok };
        const auto&     e = npc->parent->world.rotate.entry;
        a_u  = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        a_up = d[0] * e[0][2] + d[1] * e[1][2] + d[2] * e[2][2];
        HeelWorldScaleOf(npc, a_root, a_S);
        return std::isfinite(a_u) && std::isfinite(a_up);
    }
    static std::string HeelDownMeasured(const HeelDownSeen& s)
    {
        if (!s.n) return "drawn against her COM body: not measured (no offset of her body was kept while she stood - no PCW of hers - or her ragdoll is away)";
        return fmt::format("DRAWN AGAINST HER COM BODY along her own up axis {:+.2f} u on average ({:+.2f} now), the whole distance {:.2f} u on average, {:.2f} at most, over {} frame(s) - her lift in the world is {:+.2f} u",
                           s.sumUp / static_cast<float>(s.n), s.lastUp, s.sumU / static_cast<float>(s.n), s.maxU, s.n, s.lift * s.scale);
    }
    static void HeelDownLook()
    {
        if (s_hdN.load(std::memory_order_relaxed) == 0) return;
        std::vector<std::uint32_t> ids;
        {
            std::lock_guard<std::mutex> lk(s_hdMx);
            for (const auto& kv : s_hd) ids.push_back(kv.first);
        }
        const bool key = ObjectHold::HeelFixDownOn();
        for (const std::uint32_t id : ids) {
            auto* form  = RE::TESForm::LookupByID(id);
            auto* a     = form ? form->As<RE::Actor>() : nullptr;
            auto* root  = a ? a->Get3D() : nullptr;
            bool  still = false;
            {
                std::lock_guard<std::mutex> lk(s_heelMx);
                const auto it = s_heelRec.find(id);
                still         = it != s_heelRec.end() && it->second.downFrame != HeelDownRule::kNone;
            }
            float      u = 0.f, up = 0.f, S = 1.f;
            const bool ok = still && root && HeelDownMeasure(a, root, u, up, S);
            const char* nm = a ? a->GetDisplayFullName() : nullptr;
            std::string line;
            {
                std::lock_guard<std::mutex> lk(s_hdMx);
                const auto it = s_hd.find(id);
                if (it == s_hd.end()) continue;
                HeelDownSeen& s = it->second;
                if (ok) {
                    ++s.n;
                    s.sumU += u;
                    s.sumUp += up;
                    s.maxU   = (std::max)(s.maxU, u);
                    s.lastU  = u;
                    s.lastUp = up;
                    s.scale  = S;
                }
                const bool over = !still || !root;
                if (!s.startSaid && !over && s.posts >= static_cast<std::uint32_t>(kHrFrames)) {
                    s.startSaid = true;
                    line = fmt::format("HEELDOWN {:08X} '{}' START: ragdolled in heels ({:+.2f} u on her 'NPC' node) | her ragdoll driver at the first write-back: powered {}, rigid {}, her ragdoll pose used {}, world-from-model mode {} -> her "
                                       "bodies {} | the lift taken out of her drawn root on {} of {} write-back(s) | {} [heelFixDown {}]",
                                       id, nm ? nm : "", s.lift, s.c7, s.c8, s.ca, s.mode,
                                       s.freeAt < 0 ? std::string("are still driven (nothing is taken out)")
                                                    : fmt::format("FREE from write-back {} on (mode {})", s.freeAt + 1, s.modeFree),
                                       s.taken, s.posts, HeelDownMeasured(s), key ? 1 : 0);
                }
                if (over) {
                    const std::int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
                    line = fmt::format("HEELDOWN {:08X} '{}' END ({}) after {:.1f} s: {} write-back(s), the lift taken out on {}; a rigid-body controller on for {}, her pose not from her bodies on {}; driver at the "
                                       "first one: powered {}, rigid {}, mode {}, {} | her lift changed {} time(s) while she lay ({:+.2f} -> {:+.2f} u) | {} [heelFixDown {}]",
                                       id, nm ? nm : "", !still ? "she gets up" : "her 3D is gone", static_cast<double>(now - s.ns) * 1e-9, s.posts, s.taken, s.driven, s.notBody, s.c7, s.c8, s.mode,
                                       s.freeAt < 0 ? std::string("never free") : fmt::format("free from write-back {} on (mode {})", s.freeAt + 1, s.modeFree), s.lifts, s.lift0, s.lift,
                                       HeelDownMeasured(s), key ? 1 : 0);
                    s_hd.erase(it);
                    s_hdN.store(static_cast<std::uint32_t>(s_hd.size()), std::memory_order_relaxed);
                }
            }
            if (!line.empty()) logger::info("{}", line);
        }
    }

    void HeelRetOnFrame()
    {
        HeelDownLook();
        const bool fix = ObjectHold::HeelFixBlendInOn(), log = ObjectHold::HeelRetLogOn();
        static int s_said = -1;
        if (const int st = (log ? 1 : 0) | (fix ? 2 : 0); st != s_said) {
            if (s_said >= 0 || st != 0)
                logger::info("HEELRET KNOBS: heelRetLog {} heelFixBlendIn {} - {}", log ? 1 : 0, fix ? 1 : 0,
                             st ? "PPB looks once per frame whether each loaded NPC's ragdoll is in the physics world; a return is "
                                  "taken on the frame her ragdoll is driven again"
                                : "nothing is looked at, no line, the post half subtracts her whole heel height on every driven frame");
            s_said = st;
        }
        if (!fix && !log) {
            if (s_hrUsed) {
                ClearHeelRet();
                s_hrUsed = false;
            }
            return;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* pl     = RE::ProcessLists::GetSingleton();
        if (!player || !pl) return;
        s_hrUsed = true;
        const std::int64_t       now   = HrNowNs();
        const std::uint64_t      frame = PerfSys::FrameNo();
        std::vector<std::string> lines;
        {
            std::lock_guard<std::mutex> lk(s_hrMx);
            const std::uint64_t pass = ++s_hrPass;
            for (auto& h : pl->highActorHandles) {
                auto       ap = h.get();
                RE::Actor* a  = ap.get();
                if (!a || a == player || !a->Is3DLoaded()) continue;
                auto* root = a->Get3D();
                if (!root) continue;
                auto& rp = s_hr[a->GetFormID()];
                if (!rp) rp = std::make_unique<HrRec>();
                HrRec& r = *rp;

                if (r.root != static_cast<const void*>(root) || pass - r.resolvedAt > 180 || (r.node && !r.node->parent)) {
                    RetireHr(r);
                    r.node.reset(root->GetObjectByName(RE::BSFixedString("NPC COM [COM ]")));
                    r.root       = static_cast<const void*>(root);
                    r.rootHold.reset(root);
                    r.resolvedAt = pass;
                    const char* nm = a->GetDisplayFullName();
                    r.name = nm ? nm : "";
                }
                auto* colObj = r.node ? r.node->collisionObject.get() : nullptr;
                auto* rb     = colObj ? static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody() : nullptr;
                auto* hkb    = rb ? rb->GetRigidBody() : nullptr;
                const bool wasKnown = r.known && r.lookPass + 1 == pass;
                r.lookPass = pass;
                r.pending  = false;
                if (!hkb) {
                    r.known    = false;
                    r.lookBody = nullptr;
                    r.outRun   = 0;
                    continue;
                }
                const bool in = hkb->world != nullptr;

                if (wasKnown && !r.lookIn && in && r.lookBody == static_cast<void*>(hkb)) {
                    r.pending  = true;
                    r.pendPass = pass;
                    r.pendNs   = now;
                    r.pendOut  = r.outRun;
                }
                r.outRun   = in ? 0 : r.outRun + 1;
                r.lookBody = hkb;
                r.lookIn   = in;
                r.known    = true;
            }
            for (auto it = s_hr.begin(); it != s_hr.end();) {
                HrRec& r = *it->second;

                if (r.lookPass != pass && (r.rootHold || r.node)) {
                    RetireHr(r);
                    r.node.reset();
                    r.rootHold.reset();
                    r.root     = nullptr;
                    r.lookBody = nullptr;
                    r.known    = false;
                }
                if (r.live) {
                    for (int k = 0; k < kHrFrames; ++k)
                        if (r.s[k].calls && !r.s[k].printed) {
                            lines.push_back(HrLine(it->first, r, k));
                            r.s[k].printed = true;
                        }

                    if (!r.over && r.pkT > 0.0 && static_cast<double>(now - r.retNs) * 1e-9 * static_cast<double>(HrTimeMult()) >= r.pkT)
                        r.over = true;
                    if (r.over) r.ramp = false;
                    if (r.over && frame - r.retFrame >= static_cast<std::uint64_t>(kHrFrames)) {
                        r.live = false;
                        s_hrLive.fetch_sub(1, std::memory_order_relaxed);
                    }
                }

                if (!r.live && pass - r.lookPass > 900) {
                    RetireHr(r);
                    it = s_hr.erase(it);
                } else
                    it = std::next(it);
            }
        }
        for (const auto& s : lines) logger::info("{}", s);
    }

    void ClearHeelRet()
    {
        std::lock_guard<std::mutex> lk(s_hrMx);
        for (auto& kv : s_hr)
            if (kv.second) RetireHr(*kv.second);
        s_hr.clear();
        s_hrLive.store(0, std::memory_order_relaxed);
    }

    namespace Pg = PassengerRule;
    constexpr int   kPgBodies    = 18;
    constexpr float kPgHavok     = 0.0142875f;
    constexpr float kPgHeelStepU = 1.f;

    struct PgFootLeg { float gp[4]{}; float vErr{ 0.f }; bool hit{ false }; bool planted{ false }; bool solver{ false }; };
    struct PgFootIk {
        bool         read{ false };
        std::uint8_t doFootIK{ 0 };
        bool         driver{ false };
        bool         info{ false };
        std::uint8_t disable{ 0 };
        int          nLegs{ 0 };
        PgFootLeg    leg[2]{};
        float        errOut[4]{}, align[4]{};
    };
    std::string TurnMirrorScanText(std::uint32_t a_id);
    struct PgShared {
        const void*   root{ nullptr };
        bool          on{ false };
        bool          handsOff{ false };
        bool          ppb{ false };
        bool          mark{ false };
        bool          queued{ false };
        std::uint64_t gen{ 0 };
        std::uint64_t seq{ 0 };
        bool          four{ false };
        int           bodies{ 0 }, own{ -1 }, outside{ -1 };
        void*         rb[64]{};
        int           rbN{ 0 };
        std::uint32_t inPlanck{ 0 }, inOther{ 0 };
        std::uint32_t epPlanck{ 0 }, epOther{ 0 };
        float         otherMin{ 0.f }, otherMax{ 0.f };
        bool          otherSeen{ false };
        std::uint32_t k5N[3]{}, k5Heel[3]{}, k5ReDrive[3]{}, k5Conf[3]{};

        std::uint32_t k3Low{ 0 }, k3Cast{ 0 };
        int           task{ 0 }, taskWhy{ 0 };
        bool          result{ false };
        std::uint64_t callSeq{ 0 };

        bool          markSpin{ false };
        std::uint8_t  fourBits{ 0 };
        std::int64_t  onNs{ 0 };
        std::uint32_t episode{ 0 };
        bool          footWant{ false };
        std::uint64_t footSeq{ 0 };
        PgFootIk      foot{};
    };
    struct PgRec {
        RE::NiPointer<RE::NiAVObject> rootHold;
        RE::NiPointer<RE::NiAVObject> body[kPgBodies];
        RE::NiPointer<RE::NiAVObject> npc, npcRoot;
        std::vector<RE::NiPointer<RE::NiAVObject>> cbody;

        bool          ppb{ false };
        const void*   root{ nullptr };
        std::uint64_t resolvedAt{ 0 }, lookPass{ 0 };
        std::int64_t  sinceNs{ 0 };
        std::string   name;
        bool          view{ false };
        bool          on{ false };
        std::uint32_t episode{ 0 };
        std::int64_t  onNs{ 0 };
        std::uint32_t triedEp{ 0 };
        int           waitWhy{ -1 };
        int           ver{ 0 };
        std::uint64_t callSeq{ 0 };
        std::int64_t  callNs{ 0 };
        bool          heelBase{ false };
        float         heelZ{ 0.f };

        Pg::SpinQ          legQ[Pg::kSpinBones][3]{};
        bool               legOk[Pg::kSpinBones][3]{};
        const void*        legNode[Pg::kSpinBones]{};
        int                legHist{ 0 };
        std::uint64_t      legPass{ 0 };
        Pg::SpinOut        spin{};
        Pg::SpinState      spinSt{};
        int                spinSig{ 0 };
        float              spinWorstTurn{ 0.f }, spinWorstKink{ 0.f };
        int                spinWorstTurnBone{ -1 }, spinWorstKinkBone{ -1 };
        std::int64_t       spinFirstNs{ 0 };
        bool               spinTry{ false };
        int                lastExit{ 0 };
        bool               lastOn{ false };
    };
    static std::mutex                                                s_pgMx;
    static std::unordered_map<std::uint32_t, PgShared>               s_pgSh;
    static std::unordered_map<std::uint32_t, std::unique_ptr<PgRec>> s_pgRec;
    static std::atomic<std::uint64_t>                                s_pgLookGen{ 1 };
    static std::atomic<std::uint64_t>                                s_pgDrives{ 0 };
    static std::atomic<int>                                          s_pgOnN{ 0 };
    static std::atomic<int>                                          s_pgMarks{ 0 };
    static std::atomic<std::uint32_t>                                s_pgLoadGen{ 0 };
    static std::atomic<bool>                                         s_pgActive{ false };
    static std::atomic<std::uint32_t>                                s_pgHgBits{ 0 };
    static double                                                    s_pgStartM = -1.0;
    static std::uint64_t                                             s_pgPass   = 0;
    static std::int64_t                                              s_pgCensusNs = 0;
    static std::uint32_t                                             s_pgWinOnPpb = 0, s_pgWinOnCtl = 0;

    static std::uint32_t                                             s_pgScanId = 0;
    static std::int64_t                                              s_pgScanNs = 0;
    static std::atomic<bool>                                         s_pgScanAsk{ false };
    static std::atomic<int>                                          s_pgFootWantN{ 0 };
    struct PgScanTake { std::uint32_t id{ 0 }; std::uint64_t frame{ 0 }; std::uint64_t seqAt{ 0 }; std::int64_t askNs{ 0 }; };
    static PgScanTake                                                s_pgScan;

    using PgRemoveFn = void (*)(RE::BSAnimationGraphManager*, bool*);
    static PgRemoveFn              s_pgRemove    = nullptr;
    static std::string             s_pgRemoveWhy = "not checked yet (PassengerInstall runs at kDataLoaded)";
    constexpr std::uintptr_t       kPgRemoveOff  = 0x61A1E0;
    constexpr std::uint8_t         kPgRemovePro[16] = { 0x40, 0x56, 0x57, 0x41, 0x54, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0xC7, 0x44 };

    void PassengerInstall()
    {
        const auto  addr = REL::Offset(kPgRemoveOff).address();
        const auto* p    = reinterpret_cast<const std::uint8_t*>(addr);
        std::string got;
        bool        same = true;
        for (int i = 0; i < 16; ++i) {
            got += fmt::format("{}{:02X}", i ? " " : "", p[i]);
            same = same && p[i] == kPgRemovePro[i];
        }
        if (same) {
            s_pgRemove    = reinterpret_cast<PgRemoveFn>(addr);
            s_pgRemoveWhy = "prologue " + got + " = the game's bytes (W3's listing)";
        } else
            s_pgRemoveWhy = "prologue " + got + " is NOT 40 56 57 41 54 41 56 41 57 48 83 EC 30 48 C7 44 (another plugin's patch here, or another game build)";
        logger::info("PLANCK PICKUP: the game's BSAnimationGraphManager::RemoveRagdollFromWorld (VR 0x61A1E0): {} - planckPickup {}", s_pgRemoveWhy,
                     s_pgRemove ? "CAN act (its key decides; COMPILED 0)" : "is OFF for this session (fail closed)");

        logger::info("PLANCK SPIN: planckSpinReset (COMPILED 2, 1 = detect + log only, 0 = off): the windmill DETECT runs on "
                     "every K1 passenger (PPB skeletons) from PPB's own leg measure; its RESET (the same game call, K2's gates without the sit gate) {}",
                     s_pgRemove ? "CAN act" : "is OFF for this session (fail closed: the prologue above)");
    }

    static RE::BShkbAnimationGraph* PgGraphOfDriver(RE::hkbRagdollDriver* driver)
    {
        auto* character = driver ? driver->character : nullptr;
        auto* bg        = character ? character->behaviorGraph.get() : nullptr;
        if (!bg) return nullptr;
        const auto userData = *reinterpret_cast<std::uint64_t*>(reinterpret_cast<std::uintptr_t>(bg) + 0x30);
        return reinterpret_cast<RE::BShkbAnimationGraph*>(userData);
    }

    static void PgFootIkRead(const RE::BShkbAnimationGraph* a_graph, PgFootIk& a_o)
    {
        __try {
            const auto g  = reinterpret_cast<std::uintptr_t>(a_graph);
            a_o.doFootIK  = *reinterpret_cast<const std::uint8_t*>(g + 0x249);
            const auto fd = *reinterpret_cast<const std::uintptr_t*>(g + 0x100);
            const auto su = *reinterpret_cast<const std::uintptr_t*>(g + 0xC0 + 0x50);
            const auto da = su ? *reinterpret_cast<const std::uintptr_t*>(su + 0x40) : 0;
            a_o.info      = da && *reinterpret_cast<const std::uintptr_t*>(da + 0x88) != 0;
            a_o.driver    = fd != 0;
            if (fd) {
                a_o.disable = *reinterpret_cast<const std::uint8_t*>(fd + 0x4A);
                std::memcpy(a_o.errOut, reinterpret_cast<const void*>(fd + 0x20), sizeof a_o.errOut);
                std::memcpy(a_o.align, reinterpret_cast<const void*>(fd + 0x30), sizeof a_o.align);
                const auto legs = *reinterpret_cast<const std::uintptr_t*>(fd + 0x10);
                a_o.nLegs       = *reinterpret_cast<const std::int32_t*>(fd + 0x18);
                for (int k = 0; legs && k < a_o.nLegs && k < 2; ++k) {
                    const auto l = legs + 0x30 * static_cast<std::uintptr_t>(k);
                    std::memcpy(a_o.leg[k].gp, reinterpret_cast<const void*>(l), sizeof a_o.leg[k].gp);
                    a_o.leg[k].solver  = *reinterpret_cast<const std::uintptr_t*>(l + 0x20) != 0;
                    a_o.leg[k].vErr    = *reinterpret_cast<const float*>(l + 0x28);
                    a_o.leg[k].hit     = *reinterpret_cast<const std::uint8_t*>(l + 0x2C) != 0;
                    a_o.leg[k].planted = *reinterpret_cast<const std::uint8_t*>(l + 0x2D) != 0;
                }
            }
            a_o.read = true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            a_o.read = false;
        }
    }

    static void PassengerPreDrive(RE::Actor* actor, RE::hkbRagdollDriver* driver)
    {
        if (!s_pgActive.load(std::memory_order_relaxed) || !actor || !driver) return;
        s_pgDrives.fetch_add(1, std::memory_order_relaxed);
        const std::uint32_t id  = actor->GetFormID();
        RE::hkaRagdollInstance* rag = driver->ragdoll;
        bool four = false;
        std::uint8_t bits = 0;
        PgFootIk     fik{};
        bool         fikRead = false;
        int  nB   = rag ? static_cast<int>(rag->rigidBodies.size()) : 0;
        if (auto* graph = PgGraphOfDriver(driver)) {
            auto* drv = graph->characterInstance.ragdollDriver.get();
            four      = graph->physicsWorld != nullptr && drv != nullptr && drv->ragdoll != nullptr && nB > 0 && rag->rigidBodies[0] &&
                        rag->rigidBodies[0]->world != nullptr;
            bits = static_cast<std::uint8_t>((graph->physicsWorld != nullptr ? 1 : 0) | (drv != nullptr ? 2 : 0) | ((drv != nullptr && drv->ragdoll != nullptr) ? 4 : 0) |
                                             ((nB > 0 && rag->rigidBodies[0] && rag->rigidBodies[0]->world != nullptr) ? 8 : 0));
            if (s_pgFootWantN.load(std::memory_order_relaxed) > 0) {
                PgFootIkRead(graph, fik);
                fikRead = true;
            }
        }
        std::lock_guard<std::mutex> lk(s_pgMx);
        auto it = s_pgSh.find(id);
        if (it == s_pgSh.end()) return;
        PgShared& sh = it->second;
        sh.gen    = s_pgLookGen.load(std::memory_order_relaxed);
        sh.seq   += 1;
        sh.four   = four;
        sh.bodies = nB;
        sh.fourBits = bits;
        if (fikRead && sh.footWant) {
            sh.foot    = fik;
            sh.footSeq = sh.seq;
        }
        sh.own = sh.outside = -1;
        if (sh.ppb) {
            if (nB > 0) ObjectHold::PivJointCensus(reinterpret_cast<void* const*>(rag->rigidBodies.data()), nB, sh.own, sh.outside);
        } else {
            sh.rbN = 0;
            for (int i = 0; i < nB && sh.rbN < static_cast<int>(std::size(sh.rb)); ++i) sh.rb[sh.rbN++] = rag->rigidBodies[i];
        }
        t_pg.id    = id;
        t_pg.hands = (sh.handsOff && sh.ppb) ? ObjectHold::PassengerHandsOffLevel() : 0;
    }

    static void PgRetire(PgRec& a_r)
    {
        bool any = static_cast<bool>(a_r.rootHold) || static_cast<bool>(a_r.npc) || static_cast<bool>(a_r.npcRoot);
        for (const auto& b : a_r.body) any = any || static_cast<bool>(b);
        for (const auto& b : a_r.cbody) any = any || static_cast<bool>(b);
        if (!any || !FrameLanes::HeldListOn()) return;
        FrameLanes::HeldTree t;
        t.root = std::move(a_r.rootHold);
        for (auto& b : a_r.body) t.Take(b);
        for (auto& b : a_r.cbody) t.Take(b);
        t.Take(a_r.npc);
        t.Take(a_r.npcRoot);
        FrameLanes::DeferRelease(std::move(t));
    }
    static void PgDropHolds(PgRec& a_r)
    {
        PgRetire(a_r);
        for (auto& b : a_r.body) b.reset();
        a_r.cbody.clear();
        a_r.npc.reset();
        a_r.npcRoot.reset();
        a_r.rootHold.reset();
        a_r.root = nullptr;
    }
    static float PgAngleDeg(const RE::NiMatrix3& m)
    {
        const float c = (m.entry[0][0] + m.entry[1][1] + m.entry[2][2] - 1.f) * 0.5f;
        if (!std::isfinite(c)) return std::numeric_limits<float>::quiet_NaN();
        return std::acos(std::clamp(c, -1.f, 1.f)) * 57.29578f;
    }

    struct PgHhFind { const RE::NiAVObject* obj; const RE::NiAVObject* parent; float v; bool geom; bool itemRoot; int depth; };
    struct PgScan {
        PgHhFind f[8]{};
        int      n{ 0 }, more{ 0 }, objects{ 0 };
        bool     bndt{ false }, bndtNpc{ false };
        int      bndtN{ 0 };
        char     bndtText[640]{};
    };
    static bool PgNameIs(const RE::NiExtraData* a_e, const char* a_want)
    {
        const char* c = a_e ? a_e->name.c_str() : nullptr;
        return c && std::strcmp(c, a_want) == 0;
    }
    static void PgHhVisit(RE::NiAVObject* a_o, const RE::NiAVObject* a_parent, const RE::NiAVObject* a_root, int a_depth, PgScan& a_s)
    {
        if (!a_o) return;
        ++a_s.objects;
        for (std::uint16_t i = 0; a_o->extra && i < a_o->extraDataSize; ++i) {
            RE::NiExtraData* e = a_o->extra[i];
            if (!PgNameIs(e, "HH_OFFSET")) continue;
            auto* fd = netimmerse_cast<RE::NiFloatExtraData*>(e);
            if (a_s.n < 8)
                a_s.f[a_s.n++] = PgHhFind{ a_o, a_parent, fd ? fd->value : std::numeric_limits<float>::quiet_NaN(), a_o->AsGeometry() != nullptr,
                                           a_parent == a_root, a_depth };
            else
                ++a_s.more;
        }
        if (auto* nd = a_o->AsNode())
            for (auto& c : nd->GetChildren())
                if (c) PgHhVisit(c.get(), a_o, a_root, a_depth + 1, a_s);
    }
    static void PgBndtRead(RE::NiAVObject* a_root, PgScan& a_s)
    {
        for (std::uint16_t i = 0; a_root->extra && i < a_root->extraDataSize; ++i) {
            RE::NiExtraData* e = a_root->extra[i];
            if (!PgNameIs(e, "BNDT")) continue;
            a_s.bndt = true;
            auto* sd = netimmerse_cast<RE::NiStringsExtraData*>(e);
            if (!sd || !sd->value) return;
            std::size_t at = 0;
            for (std::uint32_t k = 0; k < sd->size; ++k) {
                const char* s = sd->value[k];
                if (!s) continue;
                ++a_s.bndtN;
                if (std::strcmp(s, "NPC") == 0) a_s.bndtNpc = true;
                for (const char* q = (at ? ", " : ""); *q && at + 1 < sizeof(a_s.bndtText); ++q) a_s.bndtText[at++] = *q;
                for (const char* q = s; *q && at + 1 < sizeof(a_s.bndtText); ++q) a_s.bndtText[at++] = *q;
            }
            a_s.bndtText[at] = 0;
            return;
        }
    }
    static bool PgScanSafe(RE::NiAVObject* a_root, PgScan& a_s, bool a_bndt)
    {
        __try {
            if (a_bndt) PgBndtRead(a_root, a_s);
            PgHhVisit(a_root, nullptr, a_root, 0, a_s);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }
    static std::string PgHhText(const PgScan& a_s, bool a_ok)
    {
        if (!a_ok) return "unreadable (her scene graph changed under the read)";
        if (a_s.n == 0) return fmt::format("NOT found in her 3D ({} objects walked)", a_s.objects);
        std::string t;
        for (int i = 0; i < a_s.n; ++i) {
            const PgHhFind& f = a_s.f[i];
            const char*     on = f.obj->name.c_str();
            const char*     pa = f.parent ? f.parent->name.c_str() : nullptr;
            t += fmt::format("{}{:.2f} on '{}' ({}, depth {}, under '{}')", i ? "; " : "", f.v, on ? on : "", f.geom ? "a MESH PIECE" : (f.itemRoot ? "an ITEM's root" : "a node"),
                             f.depth, pa ? pa : "");
        }
        if (a_s.more) t += fmt::format(" + {} more", a_s.more);
        return t + fmt::format(" ({} objects walked)", a_s.objects);
    }

    static float PgGapU(RE::Actor* a_a, PgRec& a_r, int& a_bone)
    {
        a_bone = -1;
        auto* cell = a_a->GetParentCell();
        auto* bw   = cell ? cell->GetbhkWorld() : nullptr;
        if (!bw) return -1.f;
        RE::BSReadLockGuard lk(bw->worldLock);
        float best = -1.f;
        const int nK = a_r.ppb ? kPgBodies : static_cast<int>(a_r.cbody.size());
        for (int k = 0; k < nK; ++k) {
            RE::NiAVObject* n  = a_r.ppb ? a_r.body[k].get() : a_r.cbody[k].get();
            void*           hk = n ? WcBody::BodyOn(n, nullptr) : nullptr;
            auto*           ms = hk ? static_cast<RE::hkpRigidBody*>(hk)->GetMotionState() : nullptr;
            if (!ms) continue;
            alignas(16) float p[4];
            _mm_store_ps(p, ms->transform.translation.quad);
            const float dx = n->world.translate.x - p[0] / kPgHavok, dy = n->world.translate.y - p[1] / kPgHavok, dz = n->world.translate.z - p[2] / kPgHavok;
            const float d  = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (std::isfinite(d) && d > best) {
                best   = d;
                a_bone = k;
            }
        }
        return best;
    }

    static std::string PgGapNode(const PgRec& r, int k)
    {
        const RE::NiAVObject* n = k < 0 ? nullptr : (r.ppb ? (k < kPgBodies ? r.body[k].get() : nullptr) : (k < static_cast<int>(r.cbody.size()) ? r.cbody[k].get() : nullptr));
        const char*           s = n ? n->name.c_str() : nullptr;
        return s ? s : "";
    }

    static void PgFindBodyNodes(RE::NiAVObject* a_o, const PgShared& a_sh, std::vector<RE::NiPointer<RE::NiAVObject>>& a_out)
    {
        if (!a_o) return;
        if (void* hk = WcBody::BodyOn(a_o, nullptr))
            for (int i = 0; i < a_sh.rbN; ++i)
                if (a_sh.rb[i] == hk) {
                    a_out.emplace_back(a_o);
                    break;
                }
        if (auto* nd = a_o->AsNode())
            for (auto& c : nd->GetChildren())
                if (c) PgFindBodyNodes(c.get(), a_sh, a_out);
    }

    static const char* PgSlotNode(int k)
    {
        if (k < 0 || k >= kPgBodies) return nullptr;
        if (k < 12) return GrabDiag::SlotNodeName(k, false);
        static constexpr int kLeftOf[6] = { 0, 1, 2, 8, 9, 10 };
        return GrabDiag::SlotNodeName(kLeftOf[k - 12], true);
    }

    static Pg::PickFacts PgFacts(RE::Actor* a, const PgShared& sh, bool a_passenger, bool a_tried, bool a_fresh, bool a_spin = false)
    {
        Pg::PickFacts f{};
        f.keyOn     = a_spin ? Pg::SpinResetOn(ObjectHold::PlanckSpinResetLevel()) : ObjectHold::PlanckPickupOn();
        f.ready     = s_pgRemove != nullptr;
        f.planck    = s_pgStartM > 0.0;
        f.passenger = a_passenger;
        f.tried     = a_tried;
        f.player    = !a || a->IsPlayerRef();
        f.ppbSkel   = a && Restraint::OnPpbSkeleton(a);
        f.loaded    = a && a->Is3DLoaded() && a->Get3D();
        auto* st    = a ? a->AsActorState() : nullptr;
        const int life = st ? static_cast<int>(st->GetLifeState()) : -1;
        f.dead     = !st || life == static_cast<int>(RE::ACTOR_LIFE_STATE::kDying) || life == static_cast<int>(RE::ACTOR_LIFE_STATE::kDead);
        f.ragdoll  = a && a->IsInRagdollState();
        f.knock    = st ? static_cast<int>(st->GetKnockState()) : -1;
        f.sit      = st ? static_cast<int>(st->GetSitSleepState()) : -1;
        f.swimming = st && st->IsSwimming();
        f.killMove = a && a->IsInKillMove();
        f.aiOn     = a && a->IsAIEnabled();
        f.higgs    = a && Interop::IsActorGrabbedByPlayer(a);
        f.outside  = sh.outside;
        f.fresh    = a_fresh;
        return f;
    }

    static void PassengerPickupTask(std::uint32_t a_id, std::uint32_t a_gen)
    {
        if (a_gen != s_pgLoadGen.load(std::memory_order_relaxed)) return;
        PgShared sh;
        {
            std::lock_guard<std::mutex> lk(s_pgMx);
            auto it = s_pgSh.find(a_id);
            if (it == s_pgSh.end() || !it->second.mark) return;
            sh = it->second;
        }
        auto finish = [&](int a_task, int a_why, bool a_result, std::uint64_t a_seq) {
            std::lock_guard<std::mutex> lk(s_pgMx);
            auto it = s_pgSh.find(a_id);
            if (it == s_pgSh.end()) return;
            PgShared& s = it->second;
            if (s.mark) s_pgMarks.fetch_sub(1, std::memory_order_relaxed);
            s.mark = s.queued = false;
            s.task    = a_task;
            s.taskWhy = a_why;
            s.result  = a_result;
            s.callSeq = a_seq;
        };
        auto*      a     = RE::TESForm::LookupByID<RE::Actor>(a_id);
        const bool fresh = sh.gen + 1 >= s_pgLookGen.load(std::memory_order_relaxed);

        int        why   = sh.markSpin ? Pg::PickSpin(PgFacts(a, sh, sh.on, false, fresh, true)) : Pg::Pick(PgFacts(a, sh, sh.on, false, fresh));
        if (why == Pg::kGo && (!a || static_cast<const void*>(a->Get3D()) != sh.root)) why = Pg::kNot3D;
        RE::BSTSmartPointer<RE::BSAnimationGraphManager> mgr;
        if (why == Pg::kGo && (!a->GetAnimationGraphManager(mgr) || !mgr)) why = Pg::kNoGraph;
        const char* nm = a ? a->GetDisplayFullName() : nullptr;
        auto*       ast = a ? a->AsActorState() : nullptr;
        const int   sit = ast ? static_cast<int>(ast->GetSitSleepState()) : -1;
        if (why != Pg::kGo) {
            finish(2, why, false, 0);
            if (sh.markSpin)
                logger::info("PLANCK SPIN {:08X} '{}' RESET REFUSED at the task (thread {}): {} - nothing called; this episode's one try is used, nothing more is done "
                             "this episode", a_id, nm ? nm : "", ::GetCurrentThreadId(), why == Pg::kNoKey ? "planckSpinReset is not 2" : Pg::kWhyName[why]);
            else
            logger::info("PLANCK PICKUP {:08X} '{}' REFUSED at the task (thread {}): {} - nothing called; this episode's one try is used", a_id, nm ? nm : "",
                         ::GetCurrentThreadId(), Pg::kWhyName[why]);
            return;
        }
        std::uint64_t seq = 0;
        {
            std::lock_guard<std::mutex> lk(s_pgMx);
            if (auto it = s_pgSh.find(a_id); it != s_pgSh.end()) seq = it->second.seq;
        }
        bool result = false;
        s_pgRemove(mgr.get(), &result);
        finish(1, Pg::kGo, result, seq);
        if (sh.markSpin)
            logger::info("PLANCK SPIN {:08X} '{}' RESET CALLED: the game's BSAnimationGraphManager::RemoveRagdollFromWorld (VR 0x61A1E0, PLANCK's own call) once - an "
                         "SKSE task on thread {}, no PPB lock held, outside every drive; she {} at the call; its answer {} - PPB's next looks say FREED / NOT FREED",
                         a_id, nm ? nm : "", ::GetCurrentThreadId(), sit == 0 ? std::string("STANDS (sit 0)") : fmt::format("SITS (sit {})", sit), result ? 1 : 0);
        else
        logger::info("PLANCK PICKUP {:08X} '{}': the game's BSAnimationGraphManager::RemoveRagdollFromWorld (VR 0x61A1E0, PLANCK's own call) CALLED once - an "
                     "SKSE task on thread {}, no PPB lock held, outside every drive; its answer {} - PPB's next look says what came of it",
                     a_id, nm ? nm : "", ::GetCurrentThreadId(), result ? 1 : 0);
    }

    void PassengerMotionTick(RE::Actor* actor)
    {
        if (s_pgMarks.load(std::memory_order_relaxed) <= 0 || !actor) return;
        const std::uint32_t id    = actor->GetFormID();
        bool                queue = false;
        {
            std::lock_guard<std::mutex> lk(s_pgMx);
            auto it = s_pgSh.find(id);
            if (it != s_pgSh.end() && it->second.mark && !it->second.queued) it->second.queued = queue = true;
        }
        if (!queue) return;
        auto* task = SKSE::GetTaskInterface();
        if (!task) {
            std::lock_guard<std::mutex> lk(s_pgMx);
            if (auto it = s_pgSh.find(id); it != s_pgSh.end()) it->second.queued = false;
            return;
        }
        const std::uint32_t gen = s_pgLoadGen.load(std::memory_order_relaxed);
        task->AddTask([id, gen]() { PassengerPickupTask(id, gen); });
    }

    bool PassengerFloorDrivenOnly(std::uint32_t a_id, int a_kind)
    {
        if (s_pgOnN.load(std::memory_order_relaxed) <= 0 || !ObjectHold::FloorDrivenOnlyOn()) return false;
        std::lock_guard<std::mutex> lk(s_pgMx);
        auto it = s_pgSh.find(a_id);
        if (it == s_pgSh.end() || !it->second.on || !it->second.ppb) return false;
        if (a_kind == 1) ++it->second.k3Low;
        else ++it->second.k3Cast;
        return true;
    }

    struct PgEquip { std::uint32_t form{ 0 }; bool equipped{ false }; std::uint32_t slots{ 0 }; std::int64_t ns{ 0 }; };
    static std::mutex                                  s_pgEqMx;
    static std::unordered_map<std::uint32_t, PgEquip>  s_pgEq;
    void PassengerNoteEquip(std::uint32_t a_id, std::uint32_t a_form, bool a_equipped, std::uint32_t a_slots)
    {
        if (!ObjectHold::HeelNodeLogOn()) return;
        std::lock_guard<std::mutex> lk(s_pgEqMx);
        s_pgEq[a_id] = PgEquip{ a_form, a_equipped, a_slots, HrNowNs() };
    }
    static std::string PgEquipText(std::uint32_t a_id, std::int64_t a_now)
    {
        PgEquip e;
        {
            std::lock_guard<std::mutex> lk(s_pgEqMx);
            auto it = s_pgEq.find(a_id);
            if (it == s_pgEq.end()) return "none seen since the load";
            e = it->second;
        }
        auto*       f  = RE::TESForm::LookupByID(e.form);
        const char* fn = f ? f->GetName() : nullptr;
        std::string slots;
        for (int b = 0; b < 32; ++b)
            if ((e.slots >> b) & 1u) slots += fmt::format("{}{}", slots.empty() ? "" : " ", 30 + b);
        return fmt::format("{} {:08X} '{}' (slots {}) {:.0f} ms ago", e.equipped ? "EQUIP" : "UNEQUIP", e.form, fn ? fn : "", slots.empty() ? "-" : slots,
                           static_cast<double>(a_now - e.ns) * 1e-6);
    }

    static std::string PgK5Text(const PgShared& sh)
    {
        return fmt::format("level 1 (no heel bias) acted on {} inner drive(s) - skipped an armed heel bias on {}; level 2 (no heel bias, no ReDrive weights, no "
                           "conform) acted on {} - skipped an armed heel bias on {}, ReDrive weights on {}, a conform on {}",
                           sh.k5N[1], sh.k5Heel[1], sh.k5N[2], sh.k5Heel[2], sh.k5ReDrive[2], sh.k5Conf[2]);
    }
    static std::string PgOffLine(std::uint32_t a_id, const PgRec& r, const PgShared& sh, const char* a_exit, std::int64_t a_now)
    {
        const float hg = std::bit_cast<float>(s_pgHgBits.load(std::memory_order_relaxed));
        return fmt::format("PLANCK PASSENGER {:08X} OFF '{}' [{}] after {:.1f} s (episode {}): {} | this episode's inner drives: {} at PLANCK's gain {}, {} at another{} | "
                           "K5 passengerHandsOff: {} | K3 floorDrivenOnly: {} floor read(s) and {} stair cast(s) not made from her bodies | K2: {}",
                           a_id, r.name, r.ppb ? "PPB" : "control (not PPB)", static_cast<double>(a_now - r.onNs) * 1e-9, r.episode, a_exit, sh.epPlanck, hg != 0.f ? fmt::format("{:.3f}", hg) : std::string("(unread)"),
                           sh.epOther, sh.otherSeen ? fmt::format(" ({:.3f} .. {:.3f})", sh.otherMin, sh.otherMax) : std::string(), PgK5Text(sh), sh.k3Low,
                           sh.k3Cast,
                           r.triedEp == r.episode ? (r.ver == 3 ? "the try was made and judged" : (r.ver ? "the try was made, its check goes on" : "the try was refused"))
                                                  : "no try this episode");
    }

    static std::string PgSpinEndLine(std::uint32_t a_id, const PgRec& r, const char* a_exit, std::int64_t a_now)
    {
        const char* tw = r.spinWorstTurnBone >= 0 ? Pg::kSpinShort[r.spinWorstTurnBone] : "-";
        const char* kw = r.spinWorstKinkBone >= 0 ? Pg::kSpinShort[r.spinWorstKinkBone] : "-";
        const bool  tried = r.triedEp == r.episode && r.spinTry;
        return fmt::format("PLANCK SPIN {:08X} '{}' episode {} ENDED ({}) after {:.1f} s: the windmill signature on {} look(s), the first {:.1f} s into the episode by {}; its "
                           "worst turn {:.1f} deg in one frame ({}), its worst kink {:.1f} deg ({}) | the reset: {}",
                           a_id, r.name, r.episode, a_exit, static_cast<double>(a_now - r.onNs) * 1e-9, r.spinSt.looks,
                           static_cast<double>(r.spinFirstNs - r.onNs) * 1e-9, Pg::kSpinWhich[r.spinSig & 3], r.spinWorstTurn, tw, r.spinWorstKink, kw,
                           tried ? (r.ver == 3 ? std::string("tried and judged (its VERIFY / REFUSED line)") : std::string("tried, its check goes on after this OFF"))
                                 : (r.triedEp == r.episode ? std::string("not asked: this episode's one try was planckPickup's")
                                                           : (Pg::SpinResetOn(ObjectHold::PlanckSpinResetLevel()) ? std::string("not made (its gates never all held: its last waits line)")
                                                                                                                  : std::string("not asked (planckSpinReset 1: detect + log only)"))));
    }

    static constexpr int kPgLegSlot[Pg::kSpinBones] = { 10, 17, 9, 16, 8, 15 };
    static void PgLegSample(PgRec& r, const RE::NiAVObject* a_root, std::uint64_t a_pass, bool a_fresh3D, float a_thrDeg)
    {
        bool restart = a_fresh3D || r.legPass + 1 != a_pass;
        for (int b = 0; b < Pg::kSpinBones; ++b)
            if (r.legNode[b] != static_cast<const void*>(r.body[kPgLegSlot[b]].get())) restart = true;
        if (restart) r.legHist = 0;
        r.legPass = a_pass;
        for (int b = 0; b < Pg::kSpinBones; ++b) {
            r.legQ[b][0]  = r.legQ[b][1];
            r.legQ[b][1]  = r.legQ[b][2];
            r.legOk[b][0] = r.legOk[b][1];
            r.legOk[b][1] = r.legOk[b][2];
            const RE::NiAVObject* n = r.body[kPgLegSlot[b]].get();
            r.legNode[b]  = n;
            r.legOk[b][2] = n && Pg::SpinRootRelQ(a_root->world.rotate.entry, n->world.rotate.entry, r.legQ[b][2]);
        }
        if (r.legHist < 3) ++r.legHist;
        r.spin = r.legHist >= 3 ? Pg::SpinMeasure(r.legQ, r.legOk, a_thrDeg) : Pg::SpinOut{};
    }

    static void PgForget(std::uint32_t a_id, PgRec& r, const char* a_exit, bool a_logK1, std::vector<std::string>& a_lines, std::int64_t a_now)
    {
        PgShared sh;
        {
            std::lock_guard<std::mutex> lk(s_pgMx);
            auto it = s_pgSh.find(a_id);
            if (it != s_pgSh.end()) {
                sh = it->second;
                if (it->second.mark) s_pgMarks.fetch_sub(1, std::memory_order_relaxed);
                s_pgSh.erase(it);
            }
        }
        if (r.on) {
            s_pgOnN.fetch_sub(1, std::memory_order_relaxed);
            if (a_logK1) a_lines.push_back(PgOffLine(a_id, r, sh, a_exit, a_now));
            if (r.episode && r.spinSt.seenEp == r.episode) a_lines.push_back(PgSpinEndLine(a_id, r, a_exit, a_now));
            r.on = false;
        }
        if ((r.ver == 1 || r.ver == 2) && r.spinTry)
            a_lines.push_back(fmt::format("PLANCK SPIN {:08X} '{}' VERIFY ENDS unjudged ({}) - last read: {} - freed / not freed is NOT known", a_id, r.name, a_exit,
                                          r.ver == 2 ? "her ragdoll was out of the world" : "nothing seen since the call"));
        else if (r.ver == 1 || r.ver == 2)
            a_lines.push_back(fmt::format("PLANCK PICKUP {:08X} '{}': the check after the call ENDS unjudged ({}) - last read: {}", a_id, r.name, a_exit,
                                          r.ver == 2 ? "her ragdoll was out of the world" : "nothing seen since the call"));
        PgDropHolds(r);
    }

    void PassengerScanRequest(std::uint32_t a_id, std::string* a_reply)
    {
        bool          replaced = false, known = false, on = false, ppb = false;
        std::int64_t  onNs     = 0;
        std::uint32_t ep       = 0;
        {
            std::lock_guard<std::mutex> lk(s_pgMx);
            replaced   = s_pgScanAsk.load(std::memory_order_relaxed) && s_pgScanId != a_id;
            s_pgScanId = a_id;
            s_pgScanNs = HrNowNs();
            s_pgScanAsk.store(true, std::memory_order_relaxed);
            if (auto it = s_pgSh.find(a_id); it != s_pgSh.end()) {
                known = true;
                on    = it->second.on;
                ppb   = it->second.ppb;
                onNs  = it->second.onNs;
                ep    = it->second.episode;
            }
        }
        if (!a_reply) return;
        const std::int64_t n = HrNowNs();
        *a_reply = !known ? std::string("not looked at by K1 now")
                 : on     ? fmt::format("passenger ON {:.0f} s (episode {})", onNs ? static_cast<double>(n - onNs) * 1e-9 : 0.0, ep)
                          : fmt::format("not a passenger now{}", ppb ? "" : " (control group)");
        if (replaced) *a_reply += " (replaces the scan still waiting)";
    }

    static void PgScanTakeAsked()
    {
        if (!s_pgScanAsk.load(std::memory_order_relaxed)) return;
        std::lock_guard<std::mutex> lk(s_pgMx);
        if (!s_pgScanAsk.load(std::memory_order_relaxed)) return;
        s_pgScanAsk.store(false, std::memory_order_relaxed);
        if (s_pgScan.id && s_pgScan.id != s_pgScanId)
            if (auto it = s_pgSh.find(s_pgScan.id); it != s_pgSh.end()) it->second.footWant = false;
        PgShared& sh = s_pgSh.try_emplace(s_pgScanId).first->second;
        sh.footWant  = true;
        s_pgFootWantN.store(1, std::memory_order_relaxed);
        s_pgScan = PgScanTake{ s_pgScanId, PerfSys::FrameNo(), sh.seq, s_pgScanNs };
    }
    static const char* PgYes(bool a_b) { return a_b ? "yes" : "no"; }

    static std::string PgLocalText(const RE::NiAVObject* a_n)
    {
        if (!a_n) return "no node";
        const auto& t = a_n->local.translate;
        return fmt::format("t [{:+.2f} {:+.2f} {:+.2f}] rot {:.1f} deg scale {:.3f}", t.x, t.y, t.z, PgAngleDeg(a_n->local.rotate), a_n->local.scale);
    }

    static std::string PgHeelText(std::uint32_t a_id)
    {
        const std::uint64_t         fn = PerfSys::FrameNo();
        std::lock_guard<std::mutex> lk(s_heelMx);
        std::string                 t;
        if (auto it = s_heelRec.find(a_id); it != s_heelRec.end()) {
            const HeelRec& h = it->second;
            t = fmt::format("half A {} (node lift {:+.2f} u; its last HEELFIX line: bias {:+.2f} u world{}){}", h.armed ? "ARMED a bias" : "armed none", h.subZ,
                            h.sayWorldU, h.sayBz != 0.f ? fmt::format(", CME Body {:+.2f} u", h.sayBz) : std::string(),
                            h.frame == ~0ull ? std::string(" - no half A yet") : fmt::format(" - {} frame(s) ago", fn - h.frame));
        } else
            t = "half A: no record of her";
        if (auto it = s_heelUsed.find(a_id); it != s_heelUsed.end()) {
            const HeelUsed& u = it->second;
            t += fmt::format(" | half B: her last drive {} into PLANCK's drive, stands down {}, {} armed drive(s) not carried since her last carried one ({} with no physics step)",
                             u.carried ? "was CARRIED" : "was NOT carried", PgYes(u.down), u.uncarried, u.uncarriedDt0);
        } else
            t += " | half B: no record of her";
        return t;
    }

    struct PgHfEffects : RE::MagicTarget::ForEachActiveEffectVisitor {
        std::string out;
        int         n{ 0 };
        RE::BSContainer::ForEachResult Accept(RE::ActiveEffect* a_e) override
        {
            const RE::EffectSetting* mg = a_e ? a_e->GetBaseObject() : nullptr;
            if (!mg) return RE::BSContainer::ForEachResult::kContinue;
            const char*            fn    = mg->GetFullName();
            const RE::TESFile*     file  = mg->GetFile(0);
            const std::string_view fname = file ? file->GetFilename() : std::string_view{};
            std::string            low   = fn ? fn : "";
            for (auto& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            const bool hf = (fname.size() == 12 && _strnicmp(fname.data(), "HeelsFix.esp", 12) == 0) || low.find("heel") != std::string::npos;
            if (hf && n < 8) {
                out += fmt::format("{}{:08X} '{}' ({})", n ? "; " : "", mg->GetFormID(), fn ? fn : "", fname.empty() ? std::string("?") : std::string(fname));
                ++n;
            }
            return RE::BSContainer::ForEachResult::kContinue;
        }
    };

    static void PgScanBlock(const PgScanTake& sc, const PgShared* a_sh, std::int64_t a_now, std::vector<std::string>& L)
    {
        const std::int64_t  t0  = HrNowNs();
        const std::uint32_t id  = sc.id;
        auto*               a   = RE::TESForm::LookupByID<RE::Actor>(id);
        auto                rit = s_pgRec.find(id);
        PgRec*              r   = (rit != s_pgRec.end() && rit->second) ? rit->second.get() : nullptr;
        const char*         nm  = a ? a->GetDisplayFullName() : nullptr;
        L.push_back(fmt::format("SCAN {:08X} ================ '{}' - PPB's look, {} frame(s) after it took the request ({:.0f} ms after the console) ================",
                                id, nm ? nm : "", PerfSys::FrameNo() - sc.frame, static_cast<double>(a_now - sc.askNs) * 1e-6));
        if (!a) {
            L.push_back(fmt::format("SCAN {:08X}: no actor of this FormID now (unloaded / deleted) - nothing read", id));
            L.push_back(fmt::format("SCAN {:08X} end ({:.0f} us)", id, static_cast<double>(HrNowNs() - t0) * 1e-3));
            return;
        }
        RE::NiAVObject* root  = a->Is3DLoaded() ? a->Get3D() : nullptr;
        const bool      ppbSk = Restraint::OnPpbSkeleton(a);
        auto*           pc    = RE::PlayerCharacter::GetSingleton();
        const float     dist  = pc ? a->GetPosition().GetDistance(pc->GetPosition()) : -1.f;
        const float     range = s_pgStartM > 0.0 ? static_cast<float>(s_pgStartM / kPgHavok) : -1.f;
        auto*           cell  = a->GetParentCell();
        auto*           base  = a->GetActorBase();
        auto*           race  = a->GetRace();
        const char*     bn    = base ? base->GetFullName() : nullptr;
        const char*     rn    = race ? race->GetFormEditorID() : nullptr;
        const char*     cn    = cell ? cell->GetName() : nullptr;

        L.push_back(fmt::format("SCAN {:08X} who: base {:08X} '{}' | race {:08X} '{}' | {} | the player: {} | 3D {}{} | {:.0f} u from you - {} | cell {:08X} '{}' ({})",
                                id, base ? base->GetFormID() : 0u, bn ? bn : "", race ? race->GetFormID() : 0u, rn ? rn : "",
                                ppbSk ? "a PPB skeleton" : "NOT a PPB skeleton", PgYes(a->IsPlayerRef()), root ? "loaded" : "NOT loaded",
                                r ? fmt::format(", held by K1's record - PPB first saw this 3D {:.1f} s ago", static_cast<double>(a_now - r->sinceNs) * 1e-9)
                                  : std::string(" - no K1 record of her"),
                                dist, range > 0.f ? fmt::format("{} PLANCK's start range ({:.0f} u)", dist < range ? "inside" : "OUTSIDE", range)
                                                  : std::string("PLANCK's start distance not read (PLANCK absent / not answered)"),
                                cell ? cell->GetFormID() : 0u, cn ? cn : "", cell ? (cell->IsInteriorCell() ? "interior" : "exterior") : "no cell"));

        const std::uint64_t gen = s_pgLookGen.load(std::memory_order_relaxed);
        if (r && a_sh) {
            const PgShared& sh = *a_sh;
            const auto      fb = sh.fourBits;
            L.push_back(fmt::format(
                "SCAN {:08X} K1 [{}] (planckPassengerLog {}): {} | the look's verdict now: {}, its exit '{}' | PLANCK's view as last judged: {} the world | her last "
                "drive: {} - PLANCK's four at it: graph world {}, driver {}, ragdoll {}, first body world {} (bits 0x{:X}) | ragdoll bodies at that drive {}; joints {} "
                "own, {} outside",
                id, r->ppb ? "PPB" : "control (not PPB)", ObjectHold::PlanckPassengerLogOn() ? 1 : 0,
                r->on ? fmt::format("passenger ON - episode {}, for {:.1f} s", r->episode, static_cast<double>(a_now - r->onNs) * 1e-9)
                      : fmt::format("OFF (her episodes so far: {})", r->episode),
                r->lastOn ? "ON" : "off", Pg::kExitName[std::clamp(r->lastExit, 0, static_cast<int>(Pg::kExitCount) - 1)], r->view ? "IN" : "NOT in",
                sh.seq == 0 ? std::string("none since PPB took her") : fmt::format("{} look(s) ago (drive #{})", gen - sh.gen, sh.seq), PgYes(fb & 1), PgYes(fb & 2),
                PgYes(fb & 4), PgYes(fb & 8), static_cast<unsigned>(fb), sh.bodies, sh.own, sh.outside));
        } else
            L.push_back(fmt::format("SCAN {:08X} K1: n/a - no K1 record of her ({})", id,
                                    a->IsPlayerRef() ? "the player: K1 never looks at him"
                                    : !root ? "no 3D"
                                    : (!ppbSk && !ObjectHold::PlanckPassengerLogOn()) ? "not a PPB skeleton and planckPassengerLog 0 (no control group)"
                                    : (range > 0.f && dist >= range) ? "outside PLANCK's start range"
                                                                     : "not in the high process, or not looked at yet"));

        if (a_sh) {
            const PgShared& sh = *a_sh;
            const float     hg = std::bit_cast<float>(s_pgHgBits.load(std::memory_order_relaxed));
            L.push_back(fmt::format(
                "SCAN {:08X} drives: since her 3D {} at PLANCK's gain {}, {} at another | this episode {} / {}{} | K5 passengerHandsOff level {} (acting on her drives now: "
                "{}): {} | K3 floorDrivenOnly {}: {} floor read(s), {} stair cast(s) not made from her bodies this episode | K2 planckPickup {}: {} | the windmill "
                "reset (planckSpinReset {}): {}",
                id, sh.inPlanck, hg != 0.f ? fmt::format("{:.3f}", hg) : std::string("(unread)"), sh.inOther, sh.epPlanck, sh.epOther,
                sh.otherSeen ? fmt::format(" (the other gain {:.3f} .. {:.3f})", sh.otherMin, sh.otherMax) : std::string(), ObjectHold::PassengerHandsOffLevel(),
                PgYes(sh.handsOff), PgK5Text(sh), ObjectHold::FloorDrivenOnlyOn() ? 1 : 0, sh.k3Low, sh.k3Cast, ObjectHold::PlanckPickupOn() ? 1 : 0,
                !r ? std::string("n/a (no record)")
                   : (r->triedEp == r->episode && !r->spinTry) ? fmt::format("its try this episode is made (check phase {}){}", r->ver,
                                                                             r->waitWhy >= 0 ? fmt::format("; its last waits: {}", Pg::kWhyName[r->waitWhy]) : std::string())
                   : (r->waitWhy >= 0 ? fmt::format("no try this episode; its last waits: {}", Pg::kWhyName[r->waitWhy]) : std::string("no try this episode")),
                ObjectHold::PlanckSpinResetLevel(),
                !r ? std::string("n/a (no record)")
                   : (r->triedEp == r->episode && r->spinTry) ? fmt::format("its try this episode is made (check phase {}: {})", r->ver,
                                                                            r->ver == 3 ? "judged" : (r->ver == 2 ? "seen out, watching" : (r->ver == 1 ? "called, watching" : "queued")))
                   : (r->spinSt.seenEp == r->episode && r->episode && r->spinSt.waitWhy >= 0)
                       ? fmt::format("asked, waits: {}", r->spinSt.waitWhy == Pg::kNoKey ? "planckSpinReset is not 2" : Pg::kWhyName[r->spinSt.waitWhy])
                       : std::string("not asked this episode")));
        } else
            L.push_back(fmt::format("SCAN {:08X} drives: n/a - no entry of hers (none of her drives was filed)", id));

        void*             worlds[4]{};
        int               nWorlds = 0;
        const std::string rwText  = RigWorld::PassengerScanText(id, worlds, &nWorlds);
        RE::NiAVObject*   nodes[kPgBodies]{};
        FrameLanes::HeldTree held;
        RE::NiPointer<RE::NiAVObject> rootHold(root);
        std::vector<RE::NiPointer<RE::NiAVObject>> found;
        const bool useRec = r && r->ppb && r->root == static_cast<const void*>(root);
        for (int k = 0; k < kPgBodies; ++k) {
            if (useRec) nodes[k] = r->body[k].get();
            else if (root) {
                const char* sn = PgSlotNode(k);
                RE::NiAVObject* n = sn ? root->GetObjectByName(RE::BSFixedString(sn)) : nullptr;
                found.emplace_back(n);
                nodes[k] = n;
            }
        }
        struct Row { bool node{ false }, body{ false }, sync{ false }; int cls{ 0 }; int motion{ -1 }; float gap{ -1.f }, v{ 0.f }; float p[3]{}; };
        Row   rows[kPgBodies]{};
        auto* bw    = cell ? cell->GetbhkWorld() : nullptr;
        void* cellW = bw ? static_cast<void*>(bw->GetWorld1()) : nullptr;
        auto  fill  = [&]() {
            for (int k = 0; k < kPgBodies; ++k) {
                RE::NiAVObject* n = nodes[k];
                if (!n) continue;
                rows[k].node = true;
                bool  s  = false;
                void* hk = WcBody::BodyOn(n, &s);
                if (!hk) continue;
                auto* rb     = static_cast<RE::hkpRigidBody*>(hk);
                rows[k].body = true;
                rows[k].sync = s;
                void* w      = rb->world;
                rows[k].cls  = !w ? 0 : (w == cellW ? 1 : 3);
                for (int j = 0; j < nWorlds; ++j)
                    if (w && w == worlds[j]) rows[k].cls = 2;
                rows[k].motion = static_cast<int>(rb->motion.type.get());
                alignas(16) float p[4], lv[4];
                _mm_store_ps(p, rb->motion.motionState.transform.translation.quad);
                _mm_store_ps(lv, rb->motion.linearVelocity.quad);
                for (int j = 0; j < 3; ++j) rows[k].p[j] = p[j] / kPgHavok;
                const float dx = n->world.translate.x - rows[k].p[0], dy = n->world.translate.y - rows[k].p[1], dz = n->world.translate.z - rows[k].p[2];
                rows[k].gap = std::sqrt(dx * dx + dy * dy + dz * dz);
                rows[k].v   = std::sqrt(lv[0] * lv[0] + lv[1] * lv[1] + lv[2] * lv[2]) / kPgHavok;
            }
        };
        if (bw) {
            RE::BSReadLockGuard lk(bw->worldLock);
            fill();
        } else
            fill();
        static constexpr const char* kCls[4] = { "none (out of every world)", "her cell's game world", "her rig world / PCW", "ANOTHER world" };
        int nb = 0, ni = 0, ns = 0;
        for (int k = 0; k < kPgBodies; ++k) {
            const Row& w = rows[k];
            if (w.body) {
                ++nb;
                if (w.cls) {
                    ++ni;
                    if (w.sync) ++ns;
                }
            }
            const char* sn = PgSlotNode(k);
            L.push_back(!w.node ? fmt::format("SCAN {:08X} body {:2} '{}': no node on her skeleton", id, k, sn ? sn : "")
                        : !w.body ? fmt::format("SCAN {:08X} body {:2} '{}': no rigid body on the node", id, k, sn ? sn : "")
                                  : fmt::format("SCAN {:08X} body {:2} '{}': world {} | motion {} | kSyncOnUpdate {} | node-body gap {:.1f} u | |v| {:.1f} u/s", id, k,
                                                sn ? sn : "", kCls[w.cls], w.motion, w.sync ? "ON (the game copies her drawn pose onto it)" : "off", w.gap, w.v));
        }
        L.push_back(fmt::format("SCAN {:08X} bodies: {} of 18 nodes carry a body, {} in a world, {} of them synced{}", id, nb, ni, ns,
                                useRec ? " (K1's held slot nodes)" : (root ? " (her nodes found now for this scan)" : " (no 3D)")));

        L.push_back(fmt::format("SCAN {:08X} controller: {}", id, Probe::ScanControllerText(a)));
        L.push_back(fmt::format("SCAN {:08X} actor: {}", id, Probe::ScanActorText(a)));

        {
            RE::NiAVObject* npc  = (useRec && r->npc) ? r->npc.get() : (root ? root->GetObjectByName(RE::BSFixedString("NPC")) : nullptr);
            RE::NiAVObject* npcR = (useRec && r->npcRoot) ? r->npcRoot.get() : (root ? root->GetObjectByName(RE::BSFixedString("NPC Root [Root]")) : nullptr);
            if (!useRec) {
                found.emplace_back(npc);
                found.emplace_back(npcR);
            }
            PgScan     scn;
            const bool scOk = root ? PgScanSafe(root, scn, true) : false;
            std::string hfTxt;
            TurnMirrorHfOn(id, &hfTxt);
            PgHfEffects ve;
            if (auto* mt = a->AsMagicTarget()) mt->VisitEffects(ve);
            L.push_back(fmt::format(
                "SCAN {:08X} heel: 'NPC' {} | 'NPC Root [Root]' {} | RaceMenu BNDT on her 3D root: {} | HH_OFFSET in her 3D: {} | PPB's heel fix (heelFixEnabled {}): {} | "
                "Heels Fix: its worker ability on her {}; its correction as her last pre-drive read it: {} | her active effects of HeelsFix.esp / named 'heel': {}",
                id, PgLocalText(npc), PgLocalText(npcR),
                !scOk ? std::string(root ? "unreadable" : "no 3D")
                      : (!scn.bndt ? std::string("none") : fmt::format("{} name(s) [{}] - 'NPC' {}", scn.bndtN, scn.bndtText, scn.bndtNpc ? "IN it" : "NOT in it")),
                root ? PgHhText(scn, scOk) : std::string("no 3D"), PgYes(ObjectHold::HeelFixEnabled()), PgHeelText(id), PgYes(HeelsFixHeeled(a)), hfTxt,
                ve.n ? ve.out : std::string("none")));
        }

        L.push_back(fmt::format("SCAN {:08X} PCW: {} | {}", id, PgYes(RigWorld::PassengerPcwOf(id)), rwText));

        L.push_back(fmt::format("SCAN {:08X} HavokConverter: {} | her rig world: PPB records it over the same steps (the `SCAN {:08X} RW` lines)", id,
                                RigWorld::ScanHcLine(id), id));

        L.push_back(fmt::format("SCAN {:08X} pose: {}", id, PoseSmooth::LastSpikeText(id)));

        const float thr = ObjectHold::PoseSpikeDeg();
        if (r && r->ppb) {
            const Pg::SpinOut& o = r->spin;
            std::string        m;
            if (!o.ready)
                m = "not ready (it needs all six leg bones on three looks in a row)";
            else {
                for (int b = 0; b < Pg::kSpinBones; ++b) m += fmt::format("{}{} {:.1f}", b ? ", " : "turns t-1 -> t (deg): ", Pg::kSpinShort[b], o.turnDeg[b]);
                m += fmt::format("; the smallest {:.1f} ({}); a kink above the threshold on {} of 6{} -> THE SIGNATURE {}", o.minTurnDeg,
                                 o.minTurnBone >= 0 ? Pg::kSpinShort[o.minTurnBone] : "-", o.kinkBones,
                                 o.worstKinkBone >= 0 ? fmt::format(" (worst {} {:.1f} deg)", Pg::kSpinShort[o.worstKinkBone], o.worstKinkDeg) : std::string(),
                                 o.sig ? "YES" : "no");
            }
            const bool seen = r->episode && r->spinSt.seenEp == r->episode;
            L.push_back(fmt::format(
                "SCAN {:08X} windmill (planckSpinReset {}: {}; threshold poseSpikeDeg {:.1f}): this look - {} | this episode: {}", id, ObjectHold::PlanckSpinResetLevel(),
                Pg::SpinResetOn(ObjectHold::PlanckSpinResetLevel()) ? "detect + reset" : (Pg::SpinDetectOn(ObjectHold::PlanckSpinResetLevel()) ? "detect + log only" : "off"),
                thr, m,
                !r->on ? std::string("not a passenger now (the detector acts on K1 passengers only)")
                : seen ? fmt::format("the signature on {} look(s), the first {:.1f} s into it; its worst turn {:.1f} deg ({}), its worst kink {:.1f} deg ({})", r->spinSt.looks,
                                     static_cast<double>(r->spinFirstNs - r->onNs) * 1e-9, r->spinWorstTurn,
                                     r->spinWorstTurnBone >= 0 ? Pg::kSpinShort[r->spinWorstTurnBone] : "-", r->spinWorstKink,
                                     r->spinWorstKinkBone >= 0 ? Pg::kSpinShort[r->spinWorstKinkBone] : "-")
                       : std::string("a passenger, the signature not seen")));
        } else
            L.push_back(fmt::format("SCAN {:08X} windmill: n/a (the detector measures the PPB-skeleton NPCs K1 looks at)", id));

        if (a_sh && a_sh->footSeq > sc.seqAt && a_sh->footSeq) {
            const PgFootIk& f = a_sh->foot;
            if (!f.read)
                L.push_back(fmt::format("SCAN {:08X} foot IK: unreadable at her drive #{} (the read faulted: her graph changed under it - type scan again)", id, a_sh->footSeq));
            else {

                const char* plk = (r && r->on) ? "she is a K1 PASSENGER: it does NOT run on her drives (PLANCK does not drive her) - the drive target is the game's own"
                                : (ni > 0 && ns == 0) ? "her bodies are in a world with sync OFF (PLANCK drives her): on each of her drives it overwrites the drive target with her foot-IK pose"
                                : ni == 0 ? "her ragdoll is out of the world: no drive of PLANCK's"
                                          : "her bodies are part synced: not judged";
                const float toU = 1.f / kPgHavok;

                const float aw   = std::clamp(std::fabs(f.align[3]), 0.f, 1.f);
                const float alig = 2.f * std::acos(aw) * 57.29578f;
                L.push_back(fmt::format(
                    "SCAN {:08X} foot IK (read at her drive #{}, after the request): the game's foot IK of her graph - doFootIK {} (graph +0x249), footIkDriver {} (graph "
                    "+0x100), disableFootIk {} (driver +0x4A), legs {} (driver +0x18), errorOut [{:+.2f} {:+.2f} {:+.2f}] u (+0x20), alignWithGround {:.1f} deg (+0x30) | "
                    "PLANCK's copyFootIkToPoseTrack (PLANCK main.cpp:5389-5403): its gate {} (doFootIK, footIkDriver, footIkDriverInfo +0x88 {}) - it runs only inside "
                    "PLANCK's drive of an NPC it DRIVES (main.cpp:4990-4991 returns first for any other): {}",
                    id, a_sh->footSeq, static_cast<int>(f.doFootIK), f.driver ? "present" : "NONE", static_cast<int>(f.disable), f.nLegs, f.errOut[0] * toU, f.errOut[1] * toU, f.errOut[2] * toU, alig,
                    (f.doFootIK && f.driver && f.info) ? "WOULD copy" : "would NOT copy", f.info ? "present" : "none", plk));
                for (int k = 0; k < f.nLegs && k < 2; ++k) {
                    const PgFootLeg& g = f.leg[k];
                    const float gp[3]{ g.gp[0] * toU, g.gp[1] * toU, g.gp[2] * toU };

                    int   nf = -1, nbI = -1;
                    float df = 0.f, db = 0.f;
                    for (int s : { 10, 17 })
                        if (nodes[s]) {
                            const auto& t = nodes[s]->world.translate;
                            const float d = std::sqrt((t.x - gp[0]) * (t.x - gp[0]) + (t.y - gp[1]) * (t.y - gp[1]) + (t.z - gp[2]) * (t.z - gp[2]));
                            if (nf < 0 || d < df) { nf = s; df = d; }
                        }
                    for (int s = 0; s < kPgBodies; ++s)
                        if (rows[s].body) {
                            const float* p = rows[s].p;
                            const float  d = std::sqrt((p[0] - gp[0]) * (p[0] - gp[0]) + (p[1] - gp[1]) * (p[1] - gp[1]) + (p[2] - gp[2]) * (p[2] - gp[2]));
                            if (nbI < 0 || d < db) { nbI = s; db = d; }
                        }
                    const char* fnm = nf >= 0 ? PgSlotNode(nf) : nullptr;
                    const char* bnm = nbI >= 0 ? PgSlotNode(nbI) : nullptr;
                    L.push_back(fmt::format(
                        "SCAN {:08X} foot IK leg {}: hit {} (+0x2C), planted {} (+0x2D), solver {} (+0x20), vertical error {:+.2f} u (+0x28) | its ground point [{:.1f} {:.1f} "
                        "{:.1f}] u (+0x00, read as a world point in Havok metres){} | the nearest of HER OWN ragdoll bodies to that point: {} | what her foot-IK rays hit: "
                        "not readable (the game keeps no verified record of the hit body - never guessed)",
                        id, k, PgYes(g.hit), PgYes(g.planted), PgYes(g.solver), g.vErr * toU, gp[0], gp[1], gp[2],
                        nf >= 0 ? fmt::format(": the nearest foot '{}' is {:.1f} u away, the foot {:+.1f} u above the point", fnm ? fnm : "", df,
                                              nodes[nf]->world.translate.z - gp[2])
                                : std::string(""),
                        nbI >= 0 ? fmt::format("'{}' {:.1f} u ({}, kSyncOnUpdate {})", bnm ? bnm : "", db, kCls[rows[nbI].cls], rows[nbI].sync ? "ON" : "off")
                                 : std::string("none read")));
                }
            }
        } else
            L.push_back(fmt::format("SCAN {:08X} foot IK: not read - no drive of hers since the request (the game drives her only while her graph has a world and "
                                    "her first ragdoll body is in it, W3 E5: culled, or vanilla with her ragdoll out of the world) - type scan again",
                                    id));

        {
            static constexpr const char* kButt[4]    = { "NPC R Butt", "NPC L Butt", "NPC R RearThigh", "NPC L RearThigh" };
            static constexpr float       kRest[4][3] = { { 0.f, 0.f, 0.f }, { 0.f, 0.f, 0.f }, { 0.f, -2.309f, 0.f }, { 0.f, -2.309f, 0.f } };
            std::string                  bt;
            for (int k = 0; k < 4; ++k) {
                RE::NiAVObject* n = root ? root->GetObjectByName(RE::BSFixedString(kButt[k])) : nullptr;
                found.emplace_back(n);
                std::string off;
                if (n) {
                    const auto& t = n->local.translate;
                    off = fmt::format(" (off its rest by {:.2f} u)", std::sqrt((t.x - kRest[k][0]) * (t.x - kRest[k][0]) + (t.y - kRest[k][1]) * (t.y - kRest[k][1]) +
                                                                                (t.z - kRest[k][2]) * (t.z - kRest[k][2])));
                }
                bt += fmt::format("{}'{}' {}{}", k ? " | " : "", kButt[k], PgLocalText(n), off);
            }
            L.push_back(fmt::format("SCAN {:08X} bones PPB writes: Havok butt built R {} L {} | {} | Havok breast rig {} | turn mirror: {}", id, PgYes(PpbButt::BuiltFor(id, 0)),
                                    PgYes(PpbButt::BuiltFor(id, 1)), bt, PgYes(PpbBreast::Softbody::HasBreastRig(id)), TurnMirrorScanText(id)));
        }

        {
            const float hg = std::bit_cast<float>(s_pgHgBits.load(std::memory_order_relaxed));
            L.push_back(fmt::format("SCAN {:08X} other: her last armour event: {} (K1b's note, heelNodeLog {}) | PLANCK: activeRagdollStartDistance {} (read once), "
                                    "hierarchyGain {} (as the last look read it) | FSMP: unknown (PPB keeps no per-NPC FSMP state)",
                                    id, PgEquipText(id, a_now), ObjectHold::HeelNodeLogOn() ? 1 : 0,
                                    s_pgStartM > 0.0 ? fmt::format("{:g} m = {:.0f} u", s_pgStartM, s_pgStartM / kPgHavok) : std::string("not read"),
                                    hg != 0.f ? fmt::format("{:.3f}", hg) : std::string("(unread)")));
        }

        if (FrameLanes::HeldListOn() && (rootHold || !found.empty())) {
            held.root = std::move(rootHold);
            for (auto& n : found) held.Take(n);
            FrameLanes::DeferRelease(std::move(held));
        }
        L.push_back(fmt::format("SCAN {:08X} end ({:.0f} us)", id, static_cast<double>(HrNowNs() - t0) * 1e-3));
    }

    static void PgScanDue(std::int64_t a_now, std::vector<std::string>& a_lines)
    {
        if (!s_pgScan.id || PerfSys::FrameNo() <= s_pgScan.frame) return;
        const PgScanTake sc = s_pgScan;
        s_pgScan            = PgScanTake{};
        PgShared sh;
        bool     haveSh = false;
        {
            std::lock_guard<std::mutex> lk(s_pgMx);
            s_pgFootWantN.store(0, std::memory_order_relaxed);
            if (auto it = s_pgSh.find(sc.id); it != s_pgSh.end()) {
                it->second.footWant = false;
                sh     = it->second;
                haveSh = true;
                if (!s_pgRec.count(sc.id) && !it->second.mark) s_pgSh.erase(it);
            }
        }
        PgScanBlock(sc, haveSh ? &sh : nullptr, a_now, a_lines);
    }

    void PassengerOnFrame()
    {
        const bool logK1 = ObjectHold::PlanckPassengerLogOn(), logHeel = ObjectHold::HeelNodeLogOn(), k2 = ObjectHold::PlanckPickupOn(),
                   k3 = ObjectHold::FloorDrivenOnlyOn();
        const int  k5Lvl  = ObjectHold::PassengerHandsOffLevel();
        const bool k5     = k5Lvl > 0;

        const int  spinLvl = ObjectHold::PlanckSpinResetLevel();
        const bool active  = logK1 || logHeel || k2 || k3 || k5 || Pg::SpinDetectOn(spinLvl) || s_pgScanAsk.load(std::memory_order_relaxed) || s_pgScan.id != 0;
        static int s_k5Was = 0;
        const std::int64_t now = HrNowNs();
        std::vector<std::string> lines;
        if (s_k5Was > 0 && k5Lvl != s_k5Was) {
            std::lock_guard<std::mutex> lk(s_pgMx);
            for (auto& [id, rp] : s_pgRec)
                if (rp && rp->on)
                    if (auto it = s_pgSh.find(id); it != s_pgSh.end())
                        lines.push_back(fmt::format("PLANCK PASSENGER {:08X} '{}' K5 passengerHandsOff {} -> {}: this episode so far - {}", id, rp->name, s_k5Was,
                                                    k5Lvl, PgK5Text(it->second)));
        }
        s_k5Was = k5Lvl;
        if (!active) {
            if (!s_pgRec.empty()) {
                for (auto& [id, rp] : s_pgRec)
                    if (rp) PgForget(id, *rp, "every passenger key is 0", false, lines, now);
                s_pgRec.clear();
                logger::info("PLANCK PASSENGER: every passenger key is 0 (planckPassengerLog, heelNodeLog, planckPickup, floorDrivenOnly, passengerHandsOff, planckSpinReset) - "
                             "nothing is looked at");
            }
            s_pgActive.store(false, std::memory_order_relaxed);
            for (const auto& s : lines) logger::info("{}", s);
            return;
        }
        s_pgActive.store(true, std::memory_order_relaxed);
        PgScanTakeAsked();

        static bool s_saidNoPlanck = false;
        if (s_pgStartM < 0.0) {
            double v = 0.0;
            if (DismemberGuard::PlanckGetSetting("activeRagdollStartDistance", v) && std::isfinite(v) && v > 0.0) {
                s_pgStartM = v;
                logger::info("PLANCK PASSENGER: PLANCK's activeRagdollStartDistance = {:g} m (read once through its GetSettingDouble) = {:.0f} u - PPB looks at "
                             "PPB-skeleton NPCs inside it, and while K1's lines are on at every other NPC / creature there (the control group) (K1 "
                             "planckPassengerLog {}, K1b heelNodeLog {})", v, v / kPgHavok, logK1 ? 1 : 0, logHeel ? 1 : 0);
            } else if (!s_saidNoPlanck) {
                s_saidNoPlanck = true;
                logger::info("PLANCK PASSENGER: PLANCK's activeRagdollStartDistance did not answer (PLANCK absent or not acquired yet) - nothing is looked at "
                             "until it does (asked each frame; said once)");
            }
        }
        {
            double g = 0.0;
            const bool ok = DismemberGuard::PlanckGetSetting("hierarchyGain", g) && std::isfinite(g);
            s_pgHgBits.store(ok ? std::bit_cast<std::uint32_t>(static_cast<float>(g)) : 0u, std::memory_order_relaxed);
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* pl     = RE::ProcessLists::GetSingleton();
        if (s_pgStartM < 0.0 || !player || !pl) {
            PgScanDue(now, lines);
            for (const auto& s : lines) logger::info("{}", s);
            return;
        }
        const std::uint64_t gen    = s_pgLookGen.load(std::memory_order_relaxed);
        const std::uint64_t drives = s_pgDrives.load(std::memory_order_relaxed);
        static std::uint64_t s_drivesWas = 0;
        const bool           anyDrive    = drives != s_drivesWas;
        s_drivesWas                      = drives;
        const std::uint64_t pass  = ++s_pgPass;
        const auto          ppos  = player->GetPosition();
        const float         range = static_cast<float>(s_pgStartM / kPgHavok);
        const float         hg    = std::bit_cast<float>(s_pgHgBits.load(std::memory_order_relaxed));
        const float         spinThr = ObjectHold::PoseSpikeDeg();
        for (auto& h : pl->highActorHandles) {
            auto       ap = h.get();
            RE::Actor* a  = ap.get();
            if (!a || a == player) continue;
            const std::uint32_t id   = a->GetFormID();
            RE::NiAVObject*     root = a->Is3DLoaded() ? a->Get3D() : nullptr;
            const bool          ppb  = Restraint::OnPpbSkeleton(a);
            const bool          in   = root && a->GetPosition().GetDistance(ppos) < range;
            auto                it   = s_pgRec.find(id);
            if (it == s_pgRec.end()) {

                if (!root || !in || (!ppb && !logK1)) continue;
                it = s_pgRec.emplace(id, std::make_unique<PgRec>()).first;
                it->second->ppb = ppb;
                std::lock_guard<std::mutex> lk(s_pgMx);
                s_pgSh.try_emplace(id).first->second.ppb = ppb;
            }
            PgRec& r   = *it->second;
            r.lookPass = pass;

            bool fresh3D = false, resolved = false;
            if (root) {
                bool stale = r.root != static_cast<const void*>(root) || pass - r.resolvedAt > 180;
                for (int k = 0; !stale && k < kPgBodies; ++k)
                    if (r.body[k] && !r.body[k]->parent) stale = true;
                for (const auto& b : r.cbody)
                    if (!stale && b && !b->parent) stale = true;
                if (stale) {
                    fresh3D  = r.root != static_cast<const void*>(root);
                    resolved = true;
                    PgRetire(r);
                    r.cbody.clear();
                    for (int k = 0; r.ppb && k < kPgBodies; ++k) {
                        const char* nm = PgSlotNode(k);
                        r.body[k].reset(nm ? root->GetObjectByName(RE::BSFixedString(nm)) : nullptr);
                    }
                    r.npc.reset(r.ppb ? root->GetObjectByName(RE::BSFixedString("NPC")) : nullptr);
                    r.npcRoot.reset(r.ppb ? root->GetObjectByName(RE::BSFixedString("NPC Root [Root]")) : nullptr);
                    r.rootHold.reset(root);
                    r.root       = root;
                    r.resolvedAt = pass;
                    const char* nm = a->GetDisplayFullName();
                    r.name = nm ? nm : "";
                    if (fresh3D) {
                        r.sinceNs  = now;
                        r.heelBase = false;
                    }
                }
            }
            PgShared sh;
            {
                std::lock_guard<std::mutex> lk(s_pgMx);
                auto si = s_pgSh.try_emplace(id).first;
                if (fresh3D) si->second.inPlanck = si->second.inOther = 0;
                sh = si->second;
            }

            if (root && !r.ppb && sh.rbN > 0 && (resolved || r.cbody.empty())) {
                r.cbody.clear();
                PgFindBodyNodes(root, sh, r.cbody);
            }

            int  bodies = 0, inW = 0, syn = 0;
            auto count  = [&](const RE::NiAVObject* a_n) {
                bool  s  = false;
                void* hk = a_n ? WcBody::BodyOn(a_n, &s) : nullptr;
                if (!hk) return;
                ++bodies;
                if (static_cast<RE::hkpRigidBody*>(hk)->world) {
                    ++inW;
                    if (s) ++syn;
                }
            };
            if (root) {
                if (r.ppb)
                    for (const auto& b : r.body) count(b.get());
                else
                    for (const auto& b : r.cbody) count(b.get());
            }

            if (r.ppb && root)
                PgLegSample(r, root, pass, fresh3D, spinThr);
            else {
                r.legHist = 0;
                r.spin    = Pg::SpinOut{};
            }
            auto*      st   = a->AsActorState();
            const int  life = st ? static_cast<int>(st->GetLifeState()) : -1;
            Pg::Look   lk{};
            lk.loaded   = root != nullptr;
            lk.ppbSkel  = ppb == r.ppb;
            lk.inRange  = in;
            lk.aiOn     = a->IsAIEnabled();
            lk.down     = a->IsInRagdollState() || life == static_cast<int>(RE::ACTOR_LIFE_STATE::kDying) || life == static_cast<int>(RE::ACTOR_LIFE_STATE::kDead);
            lk.bodies   = bodies;
            lk.inWorld  = inW;
            lk.synced   = syn;
            lk.anyDrive = anyDrive;
            lk.herDrive = sh.seq > 0 && sh.gen == gen;
            lk.four     = sh.four;

            const Pg::Verdict v = Pg::Judge(lk, r.view, r.on);
            r.view              = v.view;
            r.lastExit          = v.exit;
            r.lastOn            = v.on;
            const Pg::Edge    e = Pg::Step(r.on, v.on);
            bool resetEp = false;
            if (e.on) {
                r.on = true;
                ++r.episode;
                r.onNs    = now;
                r.waitWhy = -1;
                resetEp   = true;
                s_pgOnN.fetch_add(1, std::memory_order_relaxed);
                ++(r.ppb ? s_pgWinOnPpb : s_pgWinOnCtl);
                if (logK1) {
                    int         gb  = -1;
                    const float gap = PgGapU(a, r, gb);
                    auto*       cc  = a->GetCharController();
                    const std::uint32_t fl = cc ? cc->flags.underlying() : 0u;
                    PgScan      sc;
                    const bool  scOk = (root && r.ppb) ? PgScanSafe(root, sc, false) : false;
                    const float npcZ = r.npc ? r.npc->local.translate.z : std::numeric_limits<float>::quiet_NaN();
                    lines.push_back(fmt::format(
                        "PLANCK PASSENGER {:08X} ON '{}' [{}] (episode {}): PLANCK sees her IN the world (her drive ran since PPB's last look with graph world, driver, "
                        "ragdoll, first body world set) and nobody drives it - {} of {} ragdoll bodies synced (kSyncOnUpdate ON), AI on, not down | sit {} knock {} "
                        "life {} furniture {} | controller {}: state {} flags 0x{:08X} followRagdoll {} support {} canPitch {} canRoll {} noSim {}, pitch {:.1f} roll "
                        "{:.1f} deg | node-body gap max {} | inner drives since her 3D: {} at PLANCK's gain {}, {} at another | {:.1f} s since PPB first saw her "
                        "3D | PCW {} | joints at her last drive: {} | 'NPC' node z {} | heel tag (HH_OFFSET): {} | {:.0f} u from you",
                        id, r.name, r.ppb ? "PPB" : "control (not PPB)", r.episode, syn, bodies, st ? static_cast<int>(st->GetSitSleepState()) : -1, st ? static_cast<int>(st->GetKnockState()) : -1, life,
                        a->GetOccupiedFurniture() ? "RESERVED" : "none", cc ? "read" : "NONE", cc ? static_cast<int>(cc->context.currentState) : -1, fl,
                        (fl >> 12) & 1u, (fl >> 8) & 1u, (fl >> 25) & 1u, (fl >> 26) & 1u, (fl >> 17) & 1u, cc ? cc->pitchAngle * 57.29578f : 0.f,
                        cc ? cc->rollAngle * 57.29578f : 0.f, gap >= 0.f ? fmt::format("{:.1f} u ('{}')", gap, PgGapNode(r, gb)) : std::string("unread"),
                        sh.inPlanck, hg != 0.f ? fmt::format("{:.3f}", hg) : std::string("(unread)"), sh.inOther, static_cast<double>(now - r.sinceNs) * 1e-9,
                        RigWorld::PassengerPcwOf(id) ? "yes" : "no",
                        r.ppb ? fmt::format("{} own, {} outside", sh.own, sh.outside) : std::string("not counted (the control group)"),
                        !r.ppb ? std::string("- (the control group: not read)")
                               : (std::isfinite(npcZ) ? fmt::format("{:+.2f} u (her heel lift as drawn)", npcZ) : std::string("no 'NPC' node")),
                        r.ppb ? PgHhText(sc, scOk) : std::string("- (the control group: not read)"), a->GetPosition().GetDistance(ppos)));
                }
            }
            if (e.off) {
                r.on = false;
                s_pgOnN.fetch_sub(1, std::memory_order_relaxed);
                if (logK1) lines.push_back(PgOffLine(id, r, sh, Pg::kExitName[v.exit], now));
                if (r.episode && r.spinSt.seenEp == r.episode) lines.push_back(PgSpinEndLine(id, r, Pg::kExitName[v.exit], now));
            }

            if (logHeel && r.ppb && root && r.npc) {
                const float z = r.npc->local.translate.z;
                if (std::isfinite(z)) {
                    if (!r.heelBase) {
                        r.heelBase = true;
                        r.heelZ    = z;
                    } else if (std::fabs(z - r.heelZ) >= kPgHeelStepU) {
                        PgScan     sc;
                        const bool scOk = PgScanSafe(root, sc, true);
                        const auto& nt  = r.npc->local.translate;
                        std::string rt  = "no 'NPC Root [Root]' node";
                        if (r.npcRoot) {
                            const auto& t = r.npcRoot->local.translate;
                            rt = fmt::format("t [{:+.2f} {:+.2f} {:+.2f}] rot {:.1f} deg", t.x, t.y, t.z, PgAngleDeg(r.npcRoot->local.rotate));
                        }
                        lines.push_back(fmt::format(
                            "HEELNODE {:08X} '{}' {:+.2f} -> {:+.2f} u ('NPC' local z) | 'NPC' t [{:+.2f} {:+.2f} {:+.2f}] rot {:.1f} deg | 'NPC Root [Root]' {} | "
                            "RaceMenu BNDT on her 3D root: {} | HH_OFFSET in her 3D: {} | her last armour event: {} | K1 passenger {} | FSMP attach: unknown (PPB "
                            "keeps no per-NPC FSMP state)",
                            id, r.name, r.heelZ, z, nt.x, nt.y, nt.z, PgAngleDeg(r.npc->local.rotate), rt,
                            !scOk ? std::string("unreadable") : (!sc.bndt ? std::string("none") : fmt::format("{} name(s) [{}] - 'NPC' {}", sc.bndtN, sc.bndtText,
                                                                                                               sc.bndtNpc ? "IN it" : "NOT in it")),
                            PgHhText(sc, scOk), PgEquipText(id, now), r.on ? "yes" : "no"));
                        r.heelZ = z;
                    }
                }
            }

            bool mark = false;
            if (r.on && r.ppb && k2 && r.triedEp != r.episode) {
                const int why = Pg::Pick(PgFacts(a, sh, true, false, lk.herDrive));
                if (why == Pg::kGo) {
                    mark      = true;
                    r.triedEp = r.episode;
                    r.ver     = 0;
                    r.spinTry = false;
                    lines.push_back(fmt::format("PLANCK PICKUP {:08X} '{}' MARKED (episode {}): every gate holds - she stands (sit 0), AI on, not down, HIGGS does not "
                                                "hold her, no outside joint on her {} bodies ({} own); the movement hook queues ONE task", id, r.name, r.episode,
                                                sh.bodies, sh.own));
                } else if (why != r.waitWhy) {
                    r.waitWhy = why;
                    lines.push_back(fmt::format("PLANCK PICKUP {:08X} '{}' waits (episode {}): {}", id, r.name, r.episode, Pg::kWhyName[why]));
                }
            }

            bool markSpin = false;
            {

                const bool legs = Pg::SpinDetect(spinLvl, r.on, r.ppb, lk.down, r.spin.sig);
                const bool feet = Pg::SpinFeetStep(r.spinSt, Pg::SpinDetect(spinLvl, r.on, r.ppb, lk.down, r.spin.feet), r.episode);
                const bool det  = legs || feet;
                if (det) {
                    const bool first = Pg::SpinNote(r.spinSt, det, r.episode);
                    if (first) {
                        r.spinFirstNs       = now;
                        r.spinSig           = Pg::SpinWhich(legs, feet);
                        r.spinWorstTurn     = r.spin.maxTurnDeg;
                        r.spinWorstTurnBone = r.spin.maxTurnBone;
                        r.spinWorstKink     = r.spin.worstKinkDeg;
                        r.spinWorstKinkBone = r.spin.worstKinkBone;
                        const int   sitS = st ? static_cast<int>(st->GetSitSleepState()) : -1;
                        std::string tt;
                        for (int b = 0; b < Pg::kSpinBones; ++b) tt += fmt::format("{}{} {:.1f}", b ? ", " : "", Pg::kSpinShort[b], r.spin.turnDeg[b]);
                        lines.push_back(fmt::format(
                            "PLANCK SPIN {:08X} DETECT '{}' [PPB] (episode {}, a K1 passenger for {:.1f} s) BY {}: {} | her legs turned in ONE frame (deg): {} - {} "
                            "above poseSpikeDeg {:.1f} - with a kink on {} of 6 (worst {} {:.1f} deg off the turn halfway between its neighbours) | her furniture: {} "
                            "| {} | planckSpinReset {}: {}",
                            id, r.name, r.episode, static_cast<double>(now - r.onNs) * 1e-9, Pg::kSpinWhich[r.spinSig & 3],
                            sitS == 0 ? std::string("STANDING (sit 0)") : fmt::format("SEATED (sit {})", sitS), tt,
                            legs ? std::string("every one") : fmt::format("both feet, {} looks running,", r.spinSt.feetRun), spinThr, r.spin.kinkBones,
                            r.spin.worstKinkBone >= 0 ? Pg::kSpinShort[r.spin.worstKinkBone] : "-", r.spin.worstKinkDeg,
                            a->GetOccupiedFurniture() ? "RESERVED" : "none", fmt::format("{:.0f} u from you", a->GetPosition().GetDistance(ppos)),
                            spinLvl, Pg::SpinResetOn(spinLvl) ? (r.triedEp == r.episode ? "the reset is NOT asked: this episode's one try is used (planckPickup's)"
                                                                                       : "the reset is asked - ONE try this episode (K2's queued path; seated allowed)")
                                                              : "detect + log only - no reset"));
                    } else {
                        if (r.spin.maxTurnDeg > r.spinWorstTurn) {
                            r.spinWorstTurn     = r.spin.maxTurnDeg;
                            r.spinWorstTurnBone = r.spin.maxTurnBone;
                        }
                        if (r.spin.worstKinkDeg > r.spinWorstKink) {
                            r.spinWorstKink     = r.spin.worstKinkDeg;
                            r.spinWorstKinkBone = r.spin.worstKinkBone;
                        }
                    }
                }
                if (!mark && r.ppb && Pg::SpinTryWanted(spinLvl, r.on, r.spinSt, r.episode, r.triedEp == r.episode)) {
                    const int why = Pg::PickSpin(PgFacts(a, sh, true, false, lk.herDrive, true));
                    if (why == Pg::kGo) {
                        mark      = true;
                        markSpin  = true;
                        r.triedEp = r.episode;
                        r.ver     = 0;
                        r.spinTry = true;
                        const int sitS = st ? static_cast<int>(st->GetSitSleepState()) : -1;
                        lines.push_back(fmt::format("PLANCK SPIN {:08X} '{}' RESET QUEUED (episode {}): every gate holds - she {}, AI on, not down, HIGGS does not hold "
                                                    "her, no outside joint on her {} bodies ({} own); the movement hook queues ONE SKSE task (the game's "
                                                    "RemoveRagdollFromWorld, re-checked there)", id, r.name, r.episode,
                                                    sitS == 0 ? std::string("STANDS (sit 0)") : fmt::format("SITS (sit {} - his \"the windmill reset, yes\")", sitS),
                                                    sh.bodies, sh.own));
                    } else if (why != r.spinSt.waitWhy) {
                        r.spinSt.waitWhy = why;
                        lines.push_back(fmt::format("PLANCK SPIN {:08X} '{}' RESET waits (episode {}): {}", id, r.name, r.episode,
                                                    why == Pg::kNoKey ? "planckSpinReset is not 2" : Pg::kWhyName[why]));
                    }
                }
            }

            bool clearTask = false;
            if (sh.task && r.triedEp == r.episode && r.ver == 0) {
                clearTask = true;
                if (sh.task == 1) {
                    r.ver     = 1;
                    r.callSeq = sh.callSeq;
                    r.callNs  = now;
                } else
                    r.ver = 3;
            } else if (sh.task)
                clearTask = true;
            if (r.ver == 1 || r.ver == 2) {
                const int vv = Pg::Verify(bodies, inW, syn, sh.seq > r.callSeq && lk.herDrive, sh.own);
                if (Pg::VerSay(r.ver, vv) && r.spinTry) {
                    const int oc = Pg::SpinOutcomeOf(vv);
                    lines.push_back(fmt::format("PLANCK SPIN {:08X} '{}' VERIFY {:.0f} ms after the reset: {} - {} | {} of {} bodies in the world, {} synced; joints at her "
                                                "last drive {} own, {} outside{}", id, r.name, static_cast<double>(now - r.callNs) * 1e-6,
                                                oc == Pg::kSpinFreed ? "FREED" : (oc == Pg::kSpinNotFreed ? "NOT FREED" : "REMOVED (watching)"), Pg::kVerName[vv],
                                                inW, bodies, syn, sh.own, sh.outside,
                                                oc == Pg::kSpinNotFreed ? " | PPB does nothing more this episode (one try per episode, no retry)" : ""));
                } else if (Pg::VerSay(r.ver, vv))
                    lines.push_back(fmt::format("PLANCK PICKUP {:08X} '{}' {:.0f} ms after the call: {} - {} of {} bodies in the world, {} synced; joints at her last "
                                                "drive {} own, {} outside", id, r.name, static_cast<double>(now - r.callNs) * 1e-6, Pg::kVerName[vv], inW, bodies, syn,
                                                sh.own, sh.outside));
                r.ver = Pg::VerPhase(r.ver, vv);
            }

            {
                std::lock_guard<std::mutex> lk2(s_pgMx);
                PgShared& s = s_pgSh.try_emplace(id).first->second;
                s.root      = r.root;
                s.on        = r.on;
                s.handsOff  = r.on && k5 && r.ppb;
                s.ppb       = r.ppb;
                s.onNs      = r.on ? r.onNs : 0;
                s.episode   = r.episode;
                if (resetEp) {
                    s.epPlanck = s.epOther = s.k3Low = s.k3Cast = 0;
                    for (int l = 0; l < 3; ++l) s.k5N[l] = s.k5Heel[l] = s.k5ReDrive[l] = s.k5Conf[l] = 0;
                    s.otherMin = s.otherMax = 0.f;
                    s.otherSeen = false;
                }
                if (mark && !s.mark) {
                    s.mark     = true;
                    s.markSpin = markSpin;
                    s.queued   = false;
                    s_pgMarks.fetch_add(1, std::memory_order_relaxed);
                }
                if (clearTask) s.task = 0;
            }

            if (!root || (!r.ppb && !logK1) || ((ppb != r.ppb || !in) && !r.on && r.ver != 1 && r.ver != 2)) {
                PgForget(id, r, Pg::kExitName[v.exit], logK1, lines, now);
                s_pgRec.erase(it);
            }
        }

        for (auto it = s_pgRec.begin(); it != s_pgRec.end();) {
            if (it->second && it->second->lookPass != pass) {
                PgForget(it->first, *it->second, "she left the high process (unloaded / far)", logK1, lines, now);
                it = s_pgRec.erase(it);
            } else
                it = std::next(it);
        }

        if (logK1 && now - s_pgCensusNs >= 10'000'000'000LL) {
            int mP = 0, nP = 0, mC = 0, nC = 0;
            for (const auto& [rid, rp] : s_pgRec)
                if (rp) {
                    ++(rp->ppb ? mP : mC);
                    if (rp->on) ++(rp->ppb ? nP : nC);
                }
            if (s_pgCensusNs)
                lines.push_back(fmt::format("PLANCK PASSENGER census (10 s): PPB {} stuck of {} in PLANCK's range ({} new ON) | control (not PPB) {} of {} ({} new ON)",
                                            nP, mP, s_pgWinOnPpb, nC, mC, s_pgWinOnCtl));
            s_pgCensusNs = now;
            s_pgWinOnPpb = s_pgWinOnCtl = 0;
        }
        PgScanDue(now, lines);
        s_pgLookGen.fetch_add(1, std::memory_order_relaxed);
        for (const auto& s : lines) logger::info("{}", s);
    }

    void ClearPassengers()
    {
        std::vector<std::string> lines;
        const std::int64_t       now = HrNowNs();
        for (auto& [id, rp] : s_pgRec)
            if (rp) PgForget(id, *rp, "a game load", ObjectHold::PlanckPassengerLogOn(), lines, now);
        s_pgRec.clear();
        {
            std::lock_guard<std::mutex> lk(s_pgMx);
            s_pgSh.clear();
        }
        {
            std::lock_guard<std::mutex> lk(s_pgEqMx);
            s_pgEq.clear();
        }
        s_pgOnN.store(0, std::memory_order_relaxed);
        s_pgMarks.store(0, std::memory_order_relaxed);

        if (s_pgScan.id || s_pgScanAsk.load(std::memory_order_relaxed))
            lines.push_back(fmt::format("SCAN {:08X}: dropped - a game load came before PPB's look printed it (type scan again)", s_pgScan.id ? s_pgScan.id : s_pgScanId));
        s_pgScan = PgScanTake{};
        s_pgScanAsk.store(false, std::memory_order_relaxed);
        s_pgFootWantN.store(0, std::memory_order_relaxed);
        s_pgLoadGen.fetch_add(1, std::memory_order_relaxed);
        for (const auto& s : lines) logger::info("{}", s);
    }

    // ── XP32 POSE-CONFORM (2026-07-10 — knobs poseConform / poseConformDump / poseConformEveryN) ────
    // THE PROBLEM: the ragdoll-local drive pose the inner controller call receives (poseLocalSpace at
    // 0xA26C05 — ragdoll-skeleton parent-local, 18 bones, already actor-scaled + havok-scaled by the
    // engine's CopyAndApplyScaleToPose) is built from ANIMATION-DATA translations (TRACK_POSE mapped
    // through the anim->ragdoll hkaSkeletonMapper), while the RENDERED skeleton uses the XP32 NIF's
    // node-local translations. On XP32 the two disagree by units, and the delta ROTATES with pose —
    // so the driven bodies sit off the visible body in every pose, worse down the chain.
    //
    // THE CONFORM: for each ragdoll bone, recompute its ragdoll-parent-relative translation from the
    // LIVE NiAVObject chain (bone up through any non-ragdoll intermediates — clavicles, XPMSE CME
    // helpers — to the ragdoll-parent node). node->local is exactly the hybrid the rendered skeleton
    // shows: rotations are this frame's animation, translations are the NIF's. Overwrite ONLY the
    // TRANSLATIONS in poseLocalSpace (x kSkyrimToHavok x actorScale to match its units); rotations
    // stay animation-owned. The root bone (COM, parentIndices < 0) is NEVER written — its drive-pose
    // translation is model-space, anchored by worldFromModel (root motion + the heel fix's root-level
    // bias live there; the conform is bone-level, so both apply independently).
    //
    // ARCHITECTURE = the heel fix's: state is prepared per drive in the outer 0xB266AB hook
    // (PoseConformPrepare, thread-local, zeroed at the top of every ApplyToPoseTrack) and consumed
    // ONCE by Hooks::InnerDriveChainHook (0xA26C05) via ApplyPoseConform, which disarms on consume.
    namespace {

        constexpr float kConfHavokScale = 0.0142875f;   // game units -> havok m (matches the heel fix)
        constexpr int   kConfMaxBones   = 24;           // skeleton.hkx = 18 ragdoll bones (beasts share it); clamped headroom

        // The 18 ragdoll BODY nodes — PivFix's kDChild set plus COM (the same set Diag's kNode18 and
        // Probe use). Matching to ragdoll bone indices is by RIGID-BODY POINTER, never by ragdoll bone
        // name (Ragdoll_* naming differs per skeleton), so table order is irrelevant.
        constexpr const char* kConfNode18[18] = {
            "NPC COM [COM ]",
            "NPC Spine [Spn0]",  "NPC Spine1 [Spn1]", "NPC Spine2 [Spn2]",
            "NPC Neck [Neck]",   "NPC Head [Head]",
            "NPC R UpperArm [RUar]", "NPC R Forearm [RLar]", "NPC R Hand [RHnd]",
            "NPC L UpperArm [LUar]", "NPC L Forearm [LLar]", "NPC L Hand [LHnd]",
            "NPC R Thigh [RThg]", "NPC R Calf [RClf]", "NPC R Foot [Rft ]",
            "NPC L Thigh [LThg]", "NPC L Calf [LClf]", "NPC L Foot [Lft ]",
        };

        struct ConfPair { const char* child; const char* other; };
        constexpr ConfPair kConfPairs[17] = {
            { "NPC R Hand [RHnd]",    "NPC R Forearm [RLar]"  },
            { "NPC R Forearm [RLar]", "NPC R UpperArm [RUar]" },
            { "NPC R UpperArm [RUar]","NPC Spine2 [Spn2]"     },
            { "NPC Spine [Spn0]",     "NPC COM [COM ]"        },
            { "NPC Spine1 [Spn1]",    "NPC Spine [Spn0]"      },
            { "NPC Spine2 [Spn2]",    "NPC Spine1 [Spn1]"     },
            { "NPC Neck [Neck]",      "NPC Spine2 [Spn2]"     },
            { "NPC Head [Head]",      "NPC Neck [Neck]"       },
            { "NPC R Thigh [RThg]",   "NPC COM [COM ]"        },
            { "NPC R Calf [RClf]",    "NPC R Thigh [RThg]"    },
            { "NPC R Foot [Rft ]",    "NPC R Calf [RClf]"     },
            { "NPC L Hand [LHnd]",    "NPC L Forearm [LLar]"  },
            { "NPC L Forearm [LLar]", "NPC L UpperArm [LUar]" },
            { "NPC L UpperArm [LUar]","NPC Spine2 [Spn2]"     },
            { "NPC L Thigh [LThg]",   "NPC COM [COM ]"        },
            { "NPC L Calf [LClf]",    "NPC L Thigh [LThg]"    },
            { "NPC L Foot [Lft ]",    "NPC L Calf [LClf]"     },
        };

        // Per-actor conform map, keyed by FormID. Node pointers are cached with the root-pointer-
        // compare-only idiom: `root` is a validity TOKEN compared against actor->Get3D() every fire
        // and never dereferenced before that check — any 3D reset changes the root pointer and forces
        // a rebuild, so no cached NiAVObject* is ever used across a tree swap. `ragdoll` re-keys on
        // PLANCK's hinge->ragdoll constraint replacement / AI-warp ragdoll rebuilds the same way.
        struct ConfCache {
            RE::NiPointer<RE::NiAVObject> rootHold;
            RE::NiAVObject* root    = nullptr;
            const void*     ragdoll = nullptr;
            std::uint64_t   epoch   = 0;
            int             n       = 0;
            RE::NiAVObject* node[kConfMaxBones]       = {};
            RE::NiAVObject* parentNode[kConfMaxBones] = {};   // ragdoll-parent bone node; the actor root for the root bone (dump chain)
            const char*     name[kConfMaxBones]       = {};   // static-table strings — safe to park in the TLS
            const char*     parentName[kConfMaxBones] = {};
            bool            isRoot[kConfMaxBones]     = {};
            bool            resolvable[kConfMaxBones] = {};
            // poseConformEveryN reuse: the composed translations (GAME units, ragdoll parent-local).
            float           t[kConfMaxBones][3]       = {};
            bool            haveDeltas = false;
            // poseConformRoot v2 (2026-07-13 sky-launch fix): the root correction is a CONSTANT
            // captured ONCE per ragdoll build, from the FIRST conform fire — before any root
            // write can leak into the measurement. Targeting the live node every frame fed back
            // (PLANCK writes the risen ragdoll into the nodes -> next target rises -> orbit).
            float           rootDelta[3]    = {};
            bool            rootDeltaValid  = false;
            // ── PPB-SKELETON GATE (2026-07-29, the feet-in-ground ship bug) ──────────────
            // The conform maps by BONE NAME, so it reached every XP32 humanoid — males and
            // unmapped NPCs included. Conform is PPB's fit layer: it may only act on actors
            // standing on a PPB skeleton. Resolved once per rebuild from the race's own-sex
            // skeleton model (the same field the runtime skeleton map repoints).
            bool            oursPPB    = false;
            bool            senseStamped = false;   // 2026-09-02: push-sense bones resolved for THIS build (any rebuild resets it)
            bool            oursLogged = false;
            // HEAD TRIM (2026-07-13, user design): after the root delta latches, sample the
            // head joint's pivot-vs-node Z (PivFix::PivHeadGapZ) ~1 Hz; the 10-sample MEDIAN
            // (Report 17A-26/27: a mean lets one scene-warp/stagger frame shift the trim),
            // if outside the 0.5u buffer, trims rootDelta.z ONCE (deadbanded one-shot per
            // capture — self-stabilizing, not a feedback loop).
            float           headTrimSamples[10] = {};
            int             headTrimN   = 0;
            bool            headTrimDone = false;
            std::uint32_t   headTrimTick = 0;
            bool            wasAttached = true;   // furniture gate edge (stand-up -> full re-capture)
            int             attachedFrames = 0;   // consecutive attached fires — capture debounce (17A-29)
            int             pushFrames = 0;       // 2026-09-12: consecutive PUSH-SENSABLE fires (six-state rule) — the sensor's own debounce
            float           lastHeelZ = -999.f;   // heel-state edge (shoe change / NiOverride arming)
            float           lastHeelBias = -999.f; // hf-toggle edge (drive bias armed/disarmed)
            // PUSH SENSE v5: ragdoll bone index per sensed trunk slot {4,5,6,11,8}; -1 = absent.
            std::int8_t     senseBone[8]  = { -1, -1, -1, -1, -1, -1, -1, -1 };
            std::int8_t     senseChild[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };   // v7.5 lever far-ends
            // v29 FOOT TRIP CHANNEL (2026-09-10): ragdoll bone index of each foot, resolved with the sense bones.
            // Published on its OWN map (s_footGap), never under a touch slot, so no push path can read it.
            std::int8_t     footBone[2]   = { -1, -1 };   // [0] = R foot, [1] = L foot
            std::uint32_t   phase      = 0;   // per-actor fire counter for the EveryN stride
            std::uint64_t   lastFrame  = ~0ull;
            std::uint32_t   winEpoch   = 0;

            float           aT[kConfMaxBones][3] = {};
            float           aR[kConfMaxBones][9] = {};
            std::int16_t    par[kConfMaxBones]   = {};
            bool            aOk         = false;
            const char*     aWhy        = "not read";
            int             aSimple     = 0;
            int             aMapped     = 0;
            bool            rtFamily    = false;
            bool            famResolved = false;
            const char*     famKey      = "-";
            bool            aLogged     = false;
            bool            tRo         = false;
            int             heelEdgeMode = 0;
            bool            tChop        = false;
        };
        // Drive path is main-thread (the ApplyHeelFix/s_bindRelCache precedent) — no lock.
        std::unordered_map<std::uint32_t, ConfCache> s_confCache;

        static bool ConfStale(const ConfCache& c, std::uint32_t a_id, const RE::NiAVObject* a_root, const void* a_rag, std::uint64_t a_ep) {
            const bool addrSame = c.root == a_root && c.ragdoll == a_rag;
            if (c.n != 0 && EpochRule::CaughtNote(addrSame, c.epoch, a_ep)) PpbEpoch::Caught("the pose-conform map (ConfCache)", a_id, a_rag, c.epoch, a_ep);
            return c.n == 0 || !EpochRule::Same(addrSame, c.epoch, a_ep);
        }

        // ── PUSH SENSE v5 (2026-08-29) ─────────────────────────────────────────────────────
        // Slots sensed and their ragdoll bone names (touch-API slot numbering).
        // v8.3: + neck (lever child = head) and head (leaf - the neck IS its lever already).
        // 108 = the LEFT thigh (pseudo-slot). The touch API reports both thighs as slot 8 with a
        // leftTwin flag; sensing only the right one meant a LEFT-hip push measured the WRONG BONE
        // (user-reported 2026-08-30: "for COM i think we hit the top of the leg").
        constexpr int         kSenseN = 8;
        constexpr int         kSenseSlot[kSenseN] = { 4, 5, 6, 11, 8, 7, 3, 108 };
        constexpr const char* kSenseName[kSenseN] = { "NPC Spine [Spn0]", "NPC Spine1 [Spn1]",
                                                "NPC Spine2 [Spn2]", "NPC COM [COM ]",
                                                "NPC R Thigh [RThg]", "NPC Neck [Neck]",
                                                "NPC Head [Head]",   "NPC L Thigh [LThg]" };
        // v7.5: each sensed bone's CHILD joint — the far end of the segment the hand pushes.
        // The lever converts BEND (rotation) into measured centimeters; without it a chest push
        // mostly rotates and the joint barely translates (user-observed: spine0 reacted, spine2
        // lagged — spine0 sits on the pelvis anchor and can only translate).
        constexpr const char* kSenseChild[kSenseN] = { "NPC Spine1 [Spn1]", "NPC Spine2 [Spn2]",
                                                 "NPC Neck [Neck]",   "NPC Spine [Spn0]",
                                                 "NPC R Calf [RClf]", "NPC Head [Head]",
                                                 "<none>",            "NPC L Calf [LClf]" };
        // Rest calibration: the constant offset between a bone's JOINT (what the pose drives)
        // and its BODY's origin, expressed BONE-LOCAL so it survives the actor turning. Latched
        // once from ~0.5 s of samples with the player far away; spread-gated so a moving actor
        // cannot latch garbage; invalidated with the conform cache. Drive-thread only, no lock.
        struct SenseCal { bool latched = false; float T[3] = {}; float mn[3] = {}, mx[3] = {};
                          int cnt = 0; float Roff[9] = { 1,0,0, 0,1,0, 0,0,1 };
                          // v8.8: her OWN idle lag, tracked while untouched and frozen on approach.
                          float bx = 0.f, by = 0.f; bool haveBase = false;
                          double triadS = 0.0;       // v11 PUSHTRIAD receipt throttle
                          // v11 sense rewrite: Z baseline + the last moment anything was near/reacting (hold-off clock).
                          // T/mn/mx/cnt/latched/Roff are RETIRED with the body-origin path (kept so old code paths compile).
                          float bz = 0.f; float lastBusyS = -1e9f; };
        std::unordered_map<std::uint64_t, SenseCal> s_senseCal;      // key = (formId<<8)|slot
        // The published gap (read by PushStep's 0x5E0885 hook — cross-thread, mutex-guarded).
        // v13: rx/ry/rz = the RAW gap (node - animation point), BEFORE the rest-lag baseline. The travel
        // sensor zeroes it at contact instead, which removes each joint's resting lag exactly without an EMA
        // that can eat the push it is supposed to measure (report 33 §1.2, the 37x defect).
        struct SenseGapV { float dx = 0.f, dy = 0.f, mag = 0.f; float tS = -1e9f;
                           float rx = 0.f, ry = 0.f, rz = 0.f; };
        std::unordered_map<std::uint64_t, SenseGapV> s_senseGap;
        std::mutex s_senseGapMx;

        struct SenseLocalV { float x = 0.f, y = 0.f, z = 0.f; float tS = -1e9f; };
        std::unordered_map<std::uint64_t, SenseLocalV> s_senseLocal;   // key = (formId<<8)|slot, same mutex
        // v11 STAND-DOWN: per actor, the time until which the push sensor publishes ZERO and learns nothing,
        // stamped by PushStep the moment it queues a stagger/ragdoll. Same mutex as the gap (cross-thread).
        std::unordered_map<std::uint32_t, double> s_senseStandDown;
        // ★ v29 FOOT TRIP CHANNEL (user 2026-09-10: "We still track the walk pose and where the node should be during a
        // walk ... we'll do the same for the feet"). Per actor, per foot: how far the foot NODE sits above the foot the
        // animation wants this frame. A stride raises both together (difference ~0); a trip or a lift raises only the
        // real foot. Same mutex as the gap. Keyed (formId << 1) | foot - deliberately NOT a touch-slot key.
        struct FootGapV { float rz = 0.f; float nodeZ = 0.f; float animZ = 0.f; float tS = -1e9f; };
        std::unordered_map<std::uint64_t, FootGapV> s_footGap;

        // Per-drive thread-local handoff to the inner hook (the heel-fix t_heelDriveBias pattern).
        struct ConfTls {
            bool          armed  = false;   // consumed + disarmed by ApplyPoseConform
            bool          write  = false;   // poseConform knob at prep time (dump can run write-free)
            bool          dump   = false;   // this drive logs the per-bone comparison
            bool          triad  = false;   // v11: this drive logs the PUSHTRIAD node/body/intent triad
            bool          knocked = false;  // v11: ragdolled / any knock state incl. get-up — read in PREP (main thread)
            float         originW[3] = {};  // v11: her origin this prep, so the triad can print ABSOLUTE node/intent positions
            float         yaw    = 0.f;    // v12: her facing this prep — the travel sensor measures in HER frame, so a TURN is not a push
            int           n      = 0;
            float         k      = 1.f;     // GAME units -> pose units: kConfHavokScale x actorScale
            float         scale  = 1.f;     // the actor scale used for k (dump header)
            std::uint32_t formId = 0;
            std::uint8_t  flags[kConfMaxBones] = {};   // 0 = write, 1 = root (skip), 2 = unresolved (skip)
            float         t[kConfMaxBones][3]  = {};
            const char*   name[kConfMaxBones]       = {};
            const char*   parentName[kConfMaxBones] = {};
            // FK-world dump support (dump fires only): live ragdoll parentIndices + XP32 node worlds.
            std::int16_t  par[kConfMaxBones]      = {};
            float         nodeW[kConfMaxBones][3] = {};
            bool          haveFk = false;
            // PUSH SENSE v5 handoff (bodies read at PREP - node/collision reads are main-thread
            // safe there, NOT in the inner hook; positions in GAME units, world).
            bool          senseArmed = false;
            std::int8_t   senseBone[8]      = { -1, -1, -1, -1, -1, -1, -1, -1 };
            std::int8_t   senseChild[8]     = { -1, -1, -1, -1, -1, -1, -1, -1 };
            bool          senseBodyValid[8] = {};
            float         senseBody[8][3]   = {};
            float         senseBodyR[8][9]  = {};   // v7.5: body world rotation (row-major)
            std::int8_t   footBone[2]       = { -1, -1 };   // v29: foot trip channel, [0] = R, [1] = L
            // ── ARM PROBE (armProbe knob): filled on the main thread in PoseConformPrepare,
            // consumed in ApplyPoseConform where the incoming drive pose is also in hand.
            // index 0 = R UpperArm, 1 = R Forearm, 2 = R Hand.
            int           armBone[3]     = { -1, -1, -1 };  // conform-map index, -1 = unmapped
            bool          armNodeOk[3]   = {};
            bool          armBodyOk[3]   = {};
            float         armNodeW[3][3] = {};   // visible XP32 node, WORLD, game units
            float         armBodyW[3][3] = {};   // Havok rigid body,  WORLD, game units
            bool          armOn          = false;
            // ── LEG PROBE (legProbe knob), v25. Same shape as the arm block above, four slots:
            // 0 = R Thigh, 1 = R Calf, 2 = R Foot, 3 = L Foot. The right leg is the chain, the left
            // foot is the symmetry control that separates a ROOT-level cause from a per-body one.
            int           legBone[4]     = { -1, -1, -1, -1 };  // conform-map index, -1 = unmapped
            bool          legNodeOk[4]   = {};
            bool          legBodyOk[4]   = {};
            float         legNodeW[4][3] = {};   // visible XP32 node, WORLD, game units
            float         legBodyW[4][3] = {};   // Havok rigid body,  WORLD, game units
            bool          legOn          = false;

            bool          ro             = false;
            float         armA[3]        = { -1.f, -1.f, -1.f };
            float         armAT[3][3]    = {};
            bool          armGlOk[3]     = {};
            float         armGL[3][3]    = {};
            float         legA[4]        = { -1.f, -1.f, -1.f, -1.f };
            float         legAT[4][3]    = {};
            bool          legGlOk[4]     = {};
            float         legGL[4][3]    = {};
            // poseConformRoot v2: 0 = off, 1 = capture-then-apply (first fire after build),
            // 2 = apply the cached constant. rootCache valid ONLY within this drive call.
            std::uint8_t  rootMode = 0;
            float         rootDelta[3] = {};
            ConfCache*    rootCache = nullptr;
            float         rootHeelU = 0.f;
            bool          wordWatch = false;
        };
        thread_local ConfTls t_conf;

        // Steady-state perf counters for the Diag `perf` report (map-build spikes excluded).
        std::atomic<std::uint64_t> s_confFires{ 0 }, s_confSumNs{ 0 }, s_confMaxNs{ 0 };

        inline std::uint64_t ConfQpc() { LARGE_INTEGER t; ::QueryPerformanceCounter(&t); return (std::uint64_t)t.QuadPart; }
        inline double ConfNsPerCount() {
            static const double v = [] { LARGE_INTEGER f; ::QueryPerformanceFrequency(&f); return 1e9 / (double)f.QuadPart; }();
            return v;
        }

        bool ConfComposeChain(const RE::NiAVObject* bone, const RE::NiAVObject* stop, RE::NiPoint3& out)
        {
            RE::NiPoint3 p{ 0.f, 0.f, 0.f };
            const RE::NiAVObject* nd = bone;
            for (int depth = 0; nd && depth < 10; ++depth) {   // XP32 ragdoll gaps are 1-3 nodes; 10 = defensive cap
                if (nd == stop) { out = p; return true; }
                const auto& L = nd->local;
                p = (nd == t_chopBody) ? (L.rotate * p) * L.scale : (L.rotate * p) * L.scale + L.translate;
                nd = nd->parent;
            }
            return false;
        }

        bool ConfComposeChainFrom(const RE::NiAVObject* bone, const RE::NiAVObject* stop, const RE::NiPoint3& seed,
                                  RE::NiPoint3& out)
        {
            if (!bone || bone == stop) return false;
            RE::NiPoint3 p = bone->local.rotate * seed + bone->local.translate;
            const RE::NiAVObject* nd = bone->parent;
            for (int depth = 1; nd && depth < 10; ++depth) {
                if (nd == stop) { out = p; return true; }
                const auto& L = nd->local;
                p = (nd == t_chopBody) ? (L.rotate * p) * L.scale : (L.rotate * p) * L.scale + L.translate;
                nd = nd->parent;
            }
            return false;
        }

        struct HkaSimpleMappingMirror {
            std::int16_t      boneA;
            std::int16_t      boneB;
            std::uint8_t      pad04[0x0C];
            RE::hkQsTransform aFromB;
        };
        static_assert(sizeof(HkaSimpleMappingMirror) == 0x40, "hkaSkeletonMapperData::SimpleMapping stride");
        struct HkaSkeletonMapperMirror {
            void*                         vtbl;
            std::uint16_t                 memSizeAndFlags;
            std::int16_t                  refCount;
            std::uint32_t                 pad0C;
            const RE::hkaSkeleton*        skeletonA;
            const RE::hkaSkeleton*        skeletonB;
            const HkaSimpleMappingMirror* simpleData;
            std::int32_t                  simpleSize;        // +0x28
            std::int32_t                  simpleCapFlags;
        };
        static_assert(offsetof(HkaSkeletonMapperMirror, skeletonA) == 0x10, "m_mapping.m_skeletonA");
        static_assert(offsetof(HkaSkeletonMapperMirror, simpleData) == 0x20, "m_mapping.m_simpleMappings");
        static_assert(offsetof(HkaSkeletonMapperMirror, simpleSize) == 0x28, "m_mapping.m_simpleMappings size");

        void ConfReadAFromB(ConfCache& c, RE::hkbRagdollDriver* driver, const RE::hkaSkeleton* ragSkel, int nBones)
        {
            c.aOk = false; c.aSimple = 0; c.aMapped = 0;
            auto* chr   = driver ? driver->character : nullptr;
            auto* setup = chr ? chr->setup.get() : nullptr;
            if (!setup) { c.aWhy = "no hkbCharacterSetup"; return; }
            const auto* mp = reinterpret_cast<const HkaSkeletonMapperMirror*>(setup->animationToRagdollSkeletonMapper.get());
            if (!mp) { c.aWhy = "no animationToRagdollSkeletonMapper"; return; }

            static const std::uintptr_t s_vtMapper = REL::Relocation<std::uintptr_t>{ RE::VTABLE_hkaSkeletonMapper[0] }.address();
            const std::uintptr_t vtMp = *reinterpret_cast<const std::uintptr_t*>(mp);
            const void*          sib  = setup->ragdollToAnimationSkeletonMapper.get();
            if (vtMp != s_vtMapper && !(sib && sib != mp && *reinterpret_cast<const std::uintptr_t*>(sib) == vtMp)) {
                c.aWhy = "the mapper did not verify (hkaSkeletonMapper vtable)";
                return;
            }
            const RE::hkaSkeleton* sA = mp->skeletonA;
            const RE::hkaSkeleton* sB = mp->skeletonB;
            if (!sA || !sB || !ragSkel) { c.aWhy = "mapper skeleton A or B is null"; return; }
            const std::uintptr_t vtSk = *reinterpret_cast<const std::uintptr_t*>(ragSkel);
            if (*reinterpret_cast<const std::uintptr_t*>(sA) != vtSk || *reinterpret_cast<const std::uintptr_t*>(sB) != vtSk) {
                c.aWhy = "a mapper skeleton did not verify (not an hkaSkeleton)";
                return;
            }

            if (sB != ragSkel) {
                if (static_cast<int>(sB->bones.size()) != nBones) {
                    c.aWhy = "mapper skeleton B is not her ragdoll skeleton (bone count)";
                    return;
                }
                for (int b = 0; b < nBones; ++b) {
                    const char* x = sB->bones[b].name.c_str();
                    const char* y = ragSkel->bones[b].name.c_str();
                    if (!x || !y || std::strcmp(x, y) != 0) {
                        c.aWhy = "mapper skeleton B is not her ragdoll skeleton (bone names)";
                        return;
                    }
                }
            }
            const int nS = mp->simpleSize;
            c.aSimple = nS;
            if (nS < 1 || nS > 64 || !mp->simpleData) { c.aWhy = "simple mapping count outside 1..64"; return; }
            const int nA = static_cast<int>(sA->bones.size());
            int cover[kConfMaxBones] = {};
            for (int s = 0; s < nS; ++s) {
                const HkaSimpleMappingMirror& m = mp->simpleData[s];
                const int bB = m.boneB;
                if (bB < 0 || bB >= c.n || !c.node[bB]) continue;
                if (++cover[bB] > 1) { c.aWhy = "a conformed bone has two simple mappings"; return; }
                const int bA = m.boneA;
                if (bA < 0 || bA >= nA) { c.aWhy = "a simple mapping's animation bone is out of range"; return; }
                const char* an = sA->bones[bA].name.c_str();
                if (!an || !c.name[bB] || std::strcmp(an, c.name[bB]) != 0) {
                    c.aWhy = "a simple mapping's animation bone is not the conformed XP32 node";
                    return;
                }
                const RE::NiPoint3 t = GetTranslation(m.aFromB);
                alignas(16) float q4[4];
                _mm_store_ps(q4, m.aFromB.rotation.vec.quad);
                const float tl = std::sqrt(t.x * t.x + t.y * t.y + t.z * t.z);
                const float ql = std::sqrt(q4[0] * q4[0] + q4[1] * q4[1] + q4[2] * q4[2] + q4[3] * q4[3]);
                if (!std::isfinite(tl) || !std::isfinite(ql)) { c.aWhy = "aFromB is not finite"; return; }
                if (tl > 10.f) { c.aWhy = "|aFromB| > 10 u (implausible)"; return; }
                if (std::fabs(ql - 1.f) > 1e-3f) { c.aWhy = "aFromB rotation is not a unit quaternion"; return; }
                c.aT[bB][0] = t.x; c.aT[bB][1] = t.y; c.aT[bB][2] = t.z;
                const RE::NiMatrix3 R = MatrixFromQuat(m.aFromB.rotation);
                for (int r = 0; r < 3; ++r)
                    for (int k = 0; k < 3; ++k) c.aR[bB][r * 3 + k] = R.entry[r][k];
            }
            float maxA = 0.f;
            for (int i = 0; i < c.n; ++i) {
                if (!c.node[i]) continue;
                if (cover[i] != 1) { c.aWhy = "a conformed bone has no simple mapping"; return; }
                ++c.aMapped;
                maxA = (std::max)(maxA, std::sqrt(c.aT[i][0] * c.aT[i][0] + c.aT[i][1] * c.aT[i][1] + c.aT[i][2] * c.aT[i][2]));
            }
            if (c.aMapped == 0) { c.aWhy = "no conformed bone"; return; }
            if (maxA < 1.f) { c.aWhy = "the largest |aFromB| < 1 u (units?)"; return; }
            c.aOk  = true;
            c.aWhy = "LIVE MAPPER";
        }

        bool ConfFixActive(const ConfCache& c, const RE::NiAVObject* root, const void* ragdoll)
        {
            return c.n > 0 && c.root == root && c.ragdoll == ragdoll && c.oursPPB && c.aOk && c.rtFamily &&
                   ObjectHold::PoseConformRagdollOffset();
        }

        void ConfAFromBReceipt(const ConfCache& c, RE::Actor* actor, std::uint32_t id)
        {
            char        list[640];
            std::size_t len   = 0;
            int         nodes = 0;
            list[0] = 0;
            for (int i = 0; i < c.n && len + 24 < sizeof(list); ++i) {
                if (!c.node[i] || !c.name[i]) continue;
                ++nodes;
                char tag[8] = {};
                if (const char* lb = std::strchr(c.name[i], '[')) {
                    int k = 0;
                    for (const char* ch = lb + 1; *ch && *ch != ']' && k < 6; ++ch) tag[k++] = *ch;
                    while (k > 0 && tag[k - 1] == ' ') tag[--k] = 0;
                }
                const float a = std::sqrt(c.aT[i][0] * c.aT[i][0] + c.aT[i][1] * c.aT[i][1] + c.aT[i][2] * c.aT[i][2]);
                const int   w = std::snprintf(list + len, sizeof(list) - len, "%s%s %.2f", len ? " " : "", tag[0] ? tag : "?", a);
                if (w > 0) len += static_cast<std::size_t>(w);
            }
            const bool  knob    = ObjectHold::PoseConformRagdollOffset();
            const bool  active  = knob && c.aOk && c.rtFamily;
            const char* verdict = active        ? "ACTIVE: the RT-family conform fix + the shoulder-follower fix"
                                : !c.rtFamily   ? "today's conform (not an RT-baked skeleton family)"
                                : !c.aOk        ? "today's conform - FAIL CLOSED (the live mapper did not validate)"
                                                : "today's conform (knob poseConformRagdollOffset 0)";
            const std::string msg = fmt::format(
                "PCONF AFROMB {:08X}: family {} (rtBaked {}) | aFromB source: {} | {} simple mappings, {}/{} conformed bones | "
                "actor scale {:.4f} | |a| per bone (game u, UNSCALED - a scaled NPC must read the bind values too, trunk 4.78): "
                "[{}] | poseConformRagdollOffset {} -> {}",
                id, c.famKey, c.rtFamily ? 1 : 0, c.aWhy, c.aSimple, c.aMapped, nodes, actor ? actor->GetScale() : 0.f, list,
                knob ? 1 : 0, verdict);
            if (c.rtFamily && !c.aOk) logger::warn("{}", msg);
            else                      logger::info("{}", msg);
        }

        // Rebuild the per-actor conform map: ragdoll bone index -> XP32 node (by rigid-body pointer)
        // -> ragdoll parent (by the live skeleton's parentIndices). ~18 GetObjectByName walks — a
        // one-off spike per 3D/ragdoll rebuild, logged and excluded from the steady-state stats.
        void ConfRebuild(ConfCache& c, RE::hkbRagdollDriver* driver, RE::NiAVObject* root)
        {
            RetireRootHold(c.rootHold);
            c = ConfCache{};
            auto* rag = driver->ragdoll;
            if (!rag) return;
            const RE::hkaSkeleton* skel = rag->skeleton.get();
            if (!skel) return;
            const int           nBones = (int)skel->bones.size();
            const std::int16_t* par    = skel->parentIndices.data();
            if (nBones <= 0 || !par) return;
            const int n = nBones < kConfMaxBones ? nBones : kConfMaxBones;

            // Resolve the 18 candidate body nodes -> their live hkpRigidBody (Diag's ResolveBody chain).
            RE::hkpRigidBody* rbOf[18] = {};
            RE::NiAVObject*   ndOf[18] = {};
            for (int k = 0; k < 18; ++k) {
                auto* obj = root->GetObjectByName(kConfNode18[k]);
                if (!obj) continue;
                auto* colObj = obj->collisionObject.get();
                if (!colObj) continue;
                auto* body = static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody();
                rbOf[k] = body ? body->GetRigidBody() : nullptr;
                ndOf[k] = obj;
            }

            // Pass 1: ragdoll bone i -> node via its rigid body (boneToRigidBodyMap when sane,
            // NOTE: identity fallback otherwise — Skyrim's instance is 1:1 in practice).
            int mapped = 0;
            for (int i = 0; i < n; ++i) {
                RE::hkpRigidBody* rb = nullptr;
                const auto& b2r = rag->boneToRigidBodyMap;
                if (b2r.size() == nBones) {
                    const int ri = b2r[i];
                    if (ri >= 0 && ri < rag->rigidBodies.size()) rb = rag->rigidBodies[ri];
                } else if (i < rag->rigidBodies.size()) {
                    rb = rag->rigidBodies[i];
                }
                if (!rb) continue;
                for (int k = 0; k < 18; ++k) {
                    if (rbOf[k] && rbOf[k] == rb) {
                        c.node[i] = ndOf[k];
                        c.name[i] = kConfNode18[k];
                        ++mapped;
                        break;
                    }
                }
            }

            // Pass 2: ragdoll parents from the live skeleton + resolvability + kConfPairs cross-check.
            int pairsOk = 0, pairsMismatch = 0, rootIdx = -1;
            for (int i = 0; i < n; ++i) {
                if (!c.node[i]) continue;
                const int p = par[i];
                c.par[i] = static_cast<std::int16_t>(p);
                if (p < 0) {
                    // worldFromModel-anchored root (COM). Dump-only chain: compose up to the actor
                    // root — model-frame-ish (includes the "NPC" node's heel offset, so a heeled NPC
                    // shows ~heelZ here by design). NEVER written.
                    c.isRoot[i]     = true;
                    c.parentNode[i] = root;
                    c.parentName[i] = "<worldFromModel>";
                    RE::NiPoint3 dummy;
                    c.resolvable[i] = ConfComposeChain(c.node[i], root, dummy);
                    rootIdx = i;
                    continue;
                }
                if (p >= n || !c.node[p]) continue;   // parent bone unmapped -> this bone stays unresolved
                c.parentNode[i] = c.node[p];
                c.parentName[i] = c.name[p];
                RE::NiPoint3 dummy;
                c.resolvable[i] = ConfComposeChain(c.node[i], c.node[p], dummy);
                for (const auto& pr : kConfPairs) {
                    if (std::strcmp(pr.child, c.name[i]) == 0) {
                        if (std::strcmp(pr.other, c.parentName[i]) == 0) ++pairsOk; else ++pairsMismatch;
                        break;
                    }
                }
            }
            c.root    = root;
            c.rootHold.reset(root);
            c.ragdoll = rag;
            c.n       = n;
            ConfReadAFromB(c, driver, skel, nBones);
            logger::info("PCONF map built: {} ragdoll bones{}, {} mapped to XP32 body nodes, parent pairs "
                         "{}/17 match PivFix kDChild/kDOther ({} MISMATCH), root bone = [{}] '{}'",
                         nBones, nBones > kConfMaxBones ? " (CLAMPED to 24)" : "", mapped,
                         pairsOk, pairsMismatch, rootIdx, rootIdx >= 0 ? c.name[rootIdx] : "<none>");
            if (pairsMismatch > 0)
                logger::warn("PCONF: live ragdoll hierarchy disagrees with the PivFix constraint tables on {} pair(s) — "
                             "the live skeleton's parentIndices win (they are what the drive pose composes with).", pairsMismatch);
        }

        // ★ 2026-09-02: THE PPB-SKELETON GATE, stamped on EVERY rebuild by EVERY rebuilder.
        // Before this, oursPPB was computed only inside PoseConformPrepare's rebuild branch:
        //  (1) ReDrive and DivergenceProbe rebuilt the cache themselves and never consulted it,
        //      so both acted on males and unmapped races while their comment claimed otherwise;
        //  (2) if either of them rebuilt FIRST (poseConform/pushStep off, reDrive/divProbe on),
        //      oursPPB stayed false and prep never re-evaluated it — conform + push-sense were
        //      silently dead for that actor until a 3D/ragdoll rebuild (the knob-flip workflow).
        // Own-sex model path must be one of OURS ("\PPB\" folder; forward slashes tolerated).
        void ConfStampOurs(ConfCache& c, RE::Actor* actor, std::uint32_t id)
        {
            c.oursPPB = false;
            if (auto* base = actor ? actor->GetActorBase() : nullptr) {
                if (auto* race = base->GetRace()) {
                    const auto sex = base->IsFemale() ? RE::SEXES::kFemale : RE::SEXES::kMale;
                    const char* mdl = race->skeletonModels[sex].GetModel();
                    c.oursPPB = mdl && std::strstr(mdl, "\\PPB\\") != nullptr;
                    if (!c.oursPPB && mdl)      // tolerate forward slashes in repointed paths
                        c.oursPPB = std::strstr(mdl, "/PPB/") != nullptr;
                }
            }

            if (c.oursPPB && !c.famResolved) {
                c.famResolved = true;
                CapsuleDescriptor::Forget(id);
                const CapsuleDescriptor::Family      fam = CapsuleDescriptor::FamilyOf(actor);
                const CapsuleDescriptor::FamilyDesc* fd  = CapsuleDescriptor::DescOfFamily(fam);
                c.famKey   = CapsuleDescriptor::FamilyKey(fam);
                c.rtFamily = fd && (fd->famFlags & CapsuleDescriptor::kFamRtBaked) != 0;
            }
            if (c.oursPPB && !c.aLogged) {
                c.aLogged = true;
                ConfAFromBReceipt(c, actor, id);
            }
            if (!c.oursPPB && !c.oursLogged) {
                c.oursLogged = true;
                logger::info("PCONF skip {:08X}: not on a PPB skeleton (male/unmapped race) — "
                             "conform / ReDrive / divergence probe will never touch this actor", id);
            }
        }

        // Edge-triggered dump window (the jtrackNow idiom): poseConformDump 0 -> non-0 arms ~2 s in
        // which every driven actor dumps ONCE at the inner hook. Tick updates the window; Claim
        // consumes an actor's once-per-window slot only after a successful prep.
        bool  s_confDumpArmed = false;
        std::uint32_t s_confDumpEpoch = 0;   // increments per edge — the CLAVDUMP once-per-window key
        std::chrono::steady_clock::time_point s_confDumpEdgeAt{};
        std::unordered_set<std::uint32_t>     s_confDumpDone;

        std::unordered_set<std::uint32_t>     s_kidNoWriteSaid;

        bool ConfDumpTick()
        {
            static float s_lastVal = 0.f;
            const float cur  = ObjectHold::PoseConformDump();
            const bool  edge = cur > 0.5f && s_lastVal <= 0.5f;
            s_lastVal = cur;
            if (edge) {
                s_confDumpArmed  = true;
                ++s_confDumpEpoch;
                s_confDumpEdgeAt = std::chrono::steady_clock::now();
                s_confDumpDone.clear();
                logger::info("PCONF dump armed via poseConformDump knob — every driven actor dumps once in the "
                             "next ~2 s (set it back to 0, then non-0, to re-fire)");
            }
            if (s_confDumpArmed &&
                std::chrono::steady_clock::now() - s_confDumpEdgeAt > std::chrono::seconds(2)) {
                s_confDumpArmed = false;
                s_confDumpDone.clear();
            }
            return s_confDumpArmed;
        }
        bool ConfDumpClaim(std::uint32_t id) { return s_confDumpArmed && s_confDumpDone.insert(id).second; }

        constexpr int kReDriveN = 18;   // ragdoll bones. CharacterBumper is layer 30, NOT drive-driven.
        std::unordered_map<std::uint32_t, std::uint8_t> s_reDriveSeen;   // ordering receipt, once per actor

        // ── WHY-NOT RECEIPTS (2026-08-28) ────────────────────────────────────────────────
        // The first VR test produced ZERO output with the knob armed and this function proven to
        // be called (DivergenceProbe runs on the line above and logged fine). Seven silent early
        // returns meant "disabled", "not reached" and "layout mismatch" were indistinguishable
        // from the log - so the session produced no verdict at all, only the absence of one.
        // Every exit now names itself, once per actor, latched in a bitmask so a per-drive guard
        // cannot flood the log. A guard that can silently disable a feature MUST announce itself.
        enum : std::uint32_t {
            kRdNullArg   = 1u << 0, kRdRagdoll  = 1u << 1, kRdNo3D    = 1u << 2,
            kRdNoTrack   = 1u << 3, kRdLayout   = 1u << 4, kRdNoData  = 1u << 5,
            kRdNoBones   = 1u << 6, kRdOK       = 1u << 7,
            kRdGrabbed   = 1u << 8,   // HIGGS holds this actor - weights stand down (Report 18 s5)
            kRdCtlBad    = 1u << 9,   // controller failed the plausibility check - refused to write
            kRdApplied   = 1u << 10,  // boneWeights actually SET on the controller (the success receipt)
            kRdClamped   = 1u << 11,  // at least one knob exceeded the hierarchy-extrapolation bound
            kRdNotPPB    = 1u << 12,  // 2026-09-02: not on a PPB skeleton (male/unmapped race) - weights stand down
            kRdPerActor  = 1u << 13,
        };
        std::unordered_map<std::uint32_t, std::uint32_t> s_rdWhy;   // actor -> reasons already logged

        struct RdOverride { float w[ObjectHold::kReDriveBoneCount]; };
        std::mutex                                     s_rdOvrMx;
        std::unordered_map<std::uint32_t, RdOverride>  s_rdOvr;

        std::atomic<int>                               s_rdOvrN{ 0 };

        // Log `bit` for `id` at most once. Returns true the first time only.
        bool RdSay(std::uint32_t id, std::uint32_t bit)
        {
            if (s_rdWhy.size() > 512) s_rdWhy.clear();
            std::uint32_t& seen = s_rdWhy[id];
            if (seen & bit) return false;
            seen |= bit;
            return true;
        }

        // ════════════════════════════════════════════════════════════════════════════════
        //  ReDrive v2 (2026-08-28) — per-bone authority via the ENGINE'S OWN channel.
        //
        //  v1 wrote the generatorOutput ControlData palette from the OUTER hook. Measured dead:
        //  PLANCK's PreDriveToPoseHook runs after us on that chain and re-stamps the palette
        //  every frame (hierarchyGain read 0.17 = the pre-PLANCK SDK default, proving order).
        //  The track is also ONE element + an index table, not the per-bone array doc 25 §7.3
        //  assumed — capacity=18 was measured, but expanding it means fighting PLANCK's
        //  TryForceRigidBodyControls forever.
        //
        //  v2 uses hkaKeyFrameHierarchyUtility::BodyData::m_boneWeights instead — Havok's own
        //  per-bone gain multiplier ("The gains are multiplied by these weights", SDK header),
        //  with a shipped setter whose doc says: set before driveToPose, null after. That seam
        //  is the CALL at 0xA26C05, which PPB already owns (InnerDriveChainHook). PLANCK only
        //  READS m_boneWeights (planck_080 main.cpp:6330) — no writer to race, and our weights
        //  MULTIPLY whatever PLANCK stamped instead of competing with it.
        //
        //  This function (outer hook, where actor/driver/bone-names live) only COMPUTES the
        //  weights into TLS. ReDriveInnerApply/Restore (called from InnerDriveChainHook) do the
        //  pointer swap at the exact moment Havok's own documentation prescribes.
        // ════════════════════════════════════════════════════════════════════════════════

        // The controller's leading members, mirrored from the AUTHORITATIVE header on disk:
        // tools/Havok 2010 Files/Source/Animation/Ragdoll/Controller/RigidBody/
        // hkaRagdollRigidBodyController.h — class has NO base and no vtable, so the palette is
        // at +0x00. hkArray = ptr+int+int (16B, hkArray.h:273-275). hkReal = float
        // (hkBaseTypes.h:89). ⛔ After the ControlData saga: this was READ, not guessed, and the
        // runtime plausibility check below still verifies it live before any write.
        struct HkArrayRaw { void* data; std::int32_t size; std::int32_t capacityAndFlags; };
        struct HkaRbCtlMirror {
            HkArrayRaw          palette;             // +0x00 hkArray<ControlData>
            HkArrayRaw          bodyIndexToPalette;  // +0x10 hkArray<int>
            std::int32_t        numRigidBodies;      // +0x20 BodyData begins
            std::int32_t        _pad24;
            void**              rigidBodies;         // +0x28
            const std::int16_t* parentIndices;       // +0x30
            std::int32_t*       controlDataIndices;  // +0x38
            const float*        boneWeights;         // +0x40 ← the channel
        };
        static_assert(offsetof(HkaRbCtlMirror, boneWeights) == 0x40, "boneWeights must sit at +0x40");

        // Parked by ReDrive (outer hook), consumed by the inner-drive seam, disarmed after the
        // chained call either way. Same TLS per-drive pattern as PoseConformPrepare.
        struct ReDriveTls {
            bool          armed   = false;
            bool          applied = false;
            std::uint32_t id      = 0;
            int           n       = 0;
            float         w[64];
            const float*  saved   = nullptr;
        };
        thread_local ReDriveTls s_rdW;

        void ReDrive(RE::Actor* actor, RE::hkbRagdollDriver* driver, void* generatorOutputRaw)
        {
            s_rdW.armed = false;               // never inherit a stale arm from a previous drive
            {
                static int s_lastEnabled = -1;
                const int en = ObjectHold::ReDriveEnabled() ? 1 : 0;
                if (en != s_lastEnabled) {
                    s_lastEnabled = en;
                    logger::info("REDRIVE knob -> {} (reDrive {})", en ? "ARMED" : "off", en);
                }
                if (!en) return;
            }
            if (!actor || !driver) return;
            const std::uint32_t id = actor->GetFormID();

            if (actor->IsInRagdollState()) {
                if (RdSay(id, kRdRagdoll))
                    logger::info("REDRIVE {:08X} SKIP: actor is in true ragdoll state "
                                 "(free physics - the drive is not in charge here)", id);
                return;
            }
            auto* root = actor->Get3D();
            auto* rag  = driver->ragdoll;
            if (!root || !rag) {
                if (RdSay(id, kRdNo3D))
                    logger::info("REDRIVE {:08X} SKIP: root3D={} ragdoll={}",
                                 id, root ? "ok" : "NULL", rag ? "ok" : "NULL");
                return;
            }

            // Bone index -> XP32 node name, via the conform cache. ★ 2026-09-02: the PPB-skeleton
            // gate is stamped HERE too (ConfStampOurs) — this path used to rebuild without it and
            // acted on males and unmapped races while its comment claimed "gated there".
            auto& c = s_confCache[id];
            const std::uint64_t confEp = PpbEpoch::Of(id, root, rag, "ReDrive");
            if (ConfStale(c, id, root, rag, confEp)) {
                ConfRebuild(c, driver, root);
                c.epoch = confEp;
                if (c.n == 0) {
                    if (RdSay(id, kRdNoBones))
                        logger::info("REDRIVE {:08X} SKIP: conform cache built 0 bones "
                                     "(not a PPB skeleton, or the bone map did not resolve)", id);
                    return;
                }
                ConfStampOurs(c, actor, id);
            }
            if (!c.oursPPB) {
                if (RdSay(id, kRdNotPPB))
                    logger::info("REDRIVE {:08X} SKIP: not on a PPB skeleton (male/unmapped race) - "
                                 "per-bone drive authority is for baked bodies only", id);
                return;
            }

            // ★ THE HIGGS-GRAB GATE (Report 18 §5, doc 25 §7.5 — finally built). A HIGGS grab
            // bolts a motorized constraint onto the grabbed body; modulating the same chain's
            // drive at the same time is two controllers fighting one body, and the recorded
            // worst case is a solver NaN → engine freeze. While HIGGS holds this actor, the
            // weights stand down entirely. Same probe set the divergence probe's player-cause
            // exclusion uses.
            {
                PpbApi::ProbeView pv[16];
                const int np = PpbApi::CopyProbes(pv, 16);
                for (int i = 0; i < np; ++i) {
                    if (pv[i].grabActorId == id) {
                        if (RdSay(id, kRdGrabbed))
                            logger::info("REDRIVE {:08X} STAND-DOWN: HIGGS is holding this actor "
                                         "- weights disabled while the grab lasts (Report 18 §5)", id);
                        s_rdWhy[id] &= ~kRdApplied;   // re-announce when weights come back
                        return;
                    }
                }
            }

            // Fill the weight block from the knobs. Coarse sanity clamp only — the EXACT
            // hierarchy-extrapolation bound needs PLANCK's live hierarchyGain, which does not
            // exist yet at this point in the frame; ReDriveInnerApply clamps against it.
            const int nb = c.n < 64 ? c.n : 64;
            int off = 0;

            RdOverride ovr{};
            bool       has = false;
            if (s_rdOvrN.load(std::memory_order_relaxed) > 0) {
                std::lock_guard<std::mutex> g(s_rdOvrMx);
                if (auto it = s_rdOvr.find(id); it != s_rdOvr.end()) { ovr = it->second; has = true; }
            }
            int fromOvr = 0;
            for (int i = 0; i < nb; ++i) {
                float m = 1.f;
                bool  mine = false;
                if (has && c.name[i]) {
                    const int bi = ObjectHold::ReDriveIndexOf(c.name[i]);
                    if (bi >= 0 && ovr.w[bi] >= 0.f) { m = ovr.w[bi]; mine = true; ++fromOvr; }
                }
                if (!mine) m = c.name[i] ? ObjectHold::ReDriveFor(c.name[i]) : 1.f;
                if (m < 0.f)  m = 0.f;
                if (m > 4.f)  m = 4.f;
                s_rdW.w[i] = m;
                if (std::fabs(m - 1.0f) > 0.0005f) ++off;
            }
            if (fromOvr > 0 && RdSay(id, kRdPerActor))
                logger::info("REDRIVE {:08X} PER-ACTOR override active on {} bone(s) — hers alone; the "
                             "global reDrive* knobs still answer for every other NPC", id, fromOvr);
            {
                static std::unordered_map<std::uint32_t, int> s_lastOff;
                if (s_lastOff.size() > 512) s_lastOff.clear();
                auto it = s_lastOff.find(id);
                if (it == s_lastOff.end() || it->second != off) {
                    s_lastOff[id] = off;
                    logger::info("REDRIVE {:08X} weights computed: {} of {} bones off 1.0{}",
                                 id, off, nb,
                                 off == 0 ? " -- all knobs are 1.0, boneWeights stays NULL" : "");
                }
            }
            if (off == 0) return;                       // nothing to say: leave the engine alone

            s_rdW.n = nb; s_rdW.id = id; s_rdW.armed = true;
        }

        // ══════════════════════════════════════════════════════════════════════════════════
        //  DIVERGENCE PROBE (2026-08-25) — MEASURE ONLY. Writes nothing to the game.
        //
        //  Doc 25 section 7.7 step 1: before building any authority dial, confirm the cases show
        //  what we think they show. It answers exactly one question, per bone:
        //      "is this body sitting off its animated target, and is that gap PERSISTING?"
        //
        //  WHAT IS COMPARED. At the PRE-drive seam the ragdoll bodies still hold LAST frame's
        //  solved result while the nodes carry the pose the drive is chasing. So
        //      gap = |live body world - animated bone world|
        //  is "the error the drive is about to try to close". A gap that decays is the servo
        //  working. A gap that HOLDS across ticks is the drive losing to something else.
        //
        //  WHY NO NEW HOOK. PLANCK already Write5Calls hkaKeyFrameHierarchyUtility::
        //  CalculateApplyKeyframeData (VR 0xBA3B36); a second hook on one site is an ordering
        //  hazard this project has already been bitten by. Everything needed is in hand here.
        //
        //  COST. Reuses the conform cache (bone->node, already built and PPB-skeleton gated) and
        //  the same QPC accumulators, so the marginal work is one distance per bone per throttled
        //  tick. An idle actor exits on the first knob read.
        // TWO TIMESCALES, and the reason is doc 25 trap 3: a body's transform is NOT its bone's
        // transform — there is a constant per-bone offset (the rigid-body T local). So the raw gap
        // never settles at zero, it settles at a per-bone BASELINE, and a fixed threshold would
        // read that baseline as permanent divergence on every bone of every actor forever.
        // Fix: a SLOW ema learns the baseline (what "normal" looks like for this bone on this
        // actor), a FAST ema tracks now, and the detector keys on the DIFFERENCE. That cancels the
        // constant offset by construction and needs no T-transform maths, no calibration, and no
        // per-skeleton table. It also survives ReScale/ReShape changing the offset.
        struct DivBone {
            float fast     = -1.f;   // short-window gap, GAME units
            float slow     = -1.f;   // long-window baseline for THIS bone on THIS actor
            int   warm     = 0;      // ticks observed (baseline is not trustworthy until warm)
            int   holdN    = 0;      // consecutive throttled ticks with fast-slow over threshold
            int   peakHold = 0;      // worst run seen (kept for the summary)
        };
        struct DivActor {
            DivBone       b[kConfMaxBones];
            std::uint64_t lastMs = 0;
            int           tick   = 0;
        };
        constexpr float kDivSlowAlpha = 0.01f;   // baseline window ~100 ticks
        constexpr int   kDivWarmTicks = 24;      // do not judge a bone until its baseline settled
        std::unordered_map<std::uint32_t, DivActor> s_divCache;

        // Could the PLAYER be the cause? A detector that cannot answer this fights the player's own
        // hands: push an arm, the gap spikes, and it reads "the animation is losing". Two cheap
        // tests, both from data PPB already maintains every tick.
        static bool DivPlayerNear(std::uint32_t actorId, const float boneW[3])
        {
            PpbApi::ProbeView pv[16];
            const int n  = PpbApi::CopyProbes(pv, 16);
            const float r  = ObjectHold::DivProbePlayerU();
            const float r2 = r * r;
            for (int i = 0; i < n; ++i) {
                if (pv[i].grabActorId == actorId) return true;      // HIGGS holds her: always ours
                const float* pts[2] = { pv[i].p, pv[i].q };
                for (int e = 0; e < (pv[i].seg ? 2 : 1); ++e) {
                    const float dx = pts[e][0] - boneW[0], dy = pts[e][1] - boneW[1],
                                dz = pts[e][2] - boneW[2];
                    if (dx * dx + dy * dy + dz * dz < r2) return true;
                }
            }
            return false;
        }

        void RagFrameDrive(RE::Actor* actor, RE::hkbRagdollDriver* driver, void* generatorOutputRaw)
        {
            if (!ObjectHold::RagFrameOn() || !actor || !driver || !generatorOutputRaw) return;
            auto* gen = reinterpret_cast<Hkb::GeneratorOutput*>(generatorOutputRaw);
            auto* rbH = Hkb::GetHeader(gen, Hkb::TRACK_RIGID_BODY_RAGDOLL_CONTROLS);
            auto* pwH = Hkb::GetHeader(gen, Hkb::TRACK_POWERED_RAGDOLL_CONTROLS);
            auto* wmH = Hkb::GetHeader(gen, Hkb::TRACK_POWERED_RAGDOLL_WFM_MODE);
            const bool  rbOn   = rbH && rbH->onFraction > 0.f;
            const bool  pwOn   = pwH && pwH->onFraction > 0.f;
            const float rbFrac = rbH ? rbH->onFraction : -1.f;
            // the largest maxForce over the powered elements: PLANCK's allNoForce is
            // "no element above zero", so the max is the number that decides it.
            float pwMax = -1.f;
            if (pwH && pwH->numData > 0 && pwH->elementSizeBytes > 0) {
                auto* base = reinterpret_cast<std::uint8_t*>(Hkb::GetData(gen, pwH));
                pwMax = 0.f;
                for (int i = 0; i < pwH->numData; ++i) {
                    // hkbPoweredRagdollControlData: m_maxForce is the FIRST field (offset 0).
                    const float f = *reinterpret_cast<const float*>(base + (std::size_t)i * pwH->elementSizeBytes);
                    if (f > pwMax) pwMax = f;
                }
            }
            int wfmMode = -1;
            if (wmH && wmH->onFraction > 0.f && wmH->numData > 0) {
                // hkbWorldFromModelModeData: int16 poseMatchingBone0/1/2 then a UInt8 mode @ 0x06
                auto* d = reinterpret_cast<std::uint8_t*>(Hkb::GetData(gen, wmH));
                wfmMode = (int)d[6];
            }
            const bool ragFlag = actor->IsInRagdollState();
            const bool allNoForce = !(pwMax > 0.f);
            const bool planckBug  = (!rbOn && pwOn) && allNoForce && wfmMode == 4 && !ragFlag;

            std::uint32_t rwk = 0;
            if (!driver->reportingWhenKeyframed.empty())
                rwk = static_cast<std::uint32_t>(driver->reportingWhenKeyframed[0]);
            // the KEYFRAMED_RAGDOLL_BONES track: on = the graph is asking for bones to be
            // hard-keyframed at all (vanilla Root runs KeyframeLowerBody over bones 0 3 1 5 7 2 4 8)
            auto* kfH = Hkb::GetHeader(gen, Hkb::TRACK_KEYFRAMED_RAGDOLL_BONES);
            const bool allKf = kfH && kfH->onFraction > 0.f;
            RagFrame::NoteDrive(actor->GetFormID(), rbOn, rbFrac, pwOn, pwMax, wfmMode,
                                ragFlag, planckBug, rwk, allKf);
        }

        // ★★ FURNITURE PROBE (2026-09-12, READ-ONLY — report 39 §3's prerequisite; no furniture gate exists yet).
        // The first kiss VR session (17:26-17:37) showed the push SENSOR blind — "origin captured ... 0 of 8 joints
        // read" on every contact — both while Carmella SAT in a chair and while she CLIMBED STAIRS on her way to
        // furniture. The sensor arms only while ObjectHold::ActorRagdollAttached() is true (PoseConformPrepare), and
        // that is false for sit state != Normal OR an occupied-furniture handle OR knock/ragdoll/swim/killmove/AI-off;
        // PushStep's SEATED label printed only the union, so the log could not say WHICH signal was on while she
        // walked. This line prints every ingredient SEPARATELY:
        //   * on any change of the tuple below (at most one line per 0.25 s per actor), and
        //   * a 1 s heartbeat while furniture is involved (sit state not Normal, or a furniture handle), so the
        //     distance to the nearest seat marker can be watched shrinking during the approach.
        // IsMoving flickered between stair steps (M1/M0/M1 at 17:27:13-16): PRINTED, never a trigger (the v13a
        // lesson — a per-frame flicker in a change key buries every receipt that matters).
        // Main thread (the pre-drive seam, same as PoseConformPrepare's node reads). Reads only. Knob furnProbe.
        struct FurnProbeState {
            int  sit = -2, knock = -2;
            bool rag = false, ai = false, kill = false, attached = false, sensable = false;
            std::uint8_t verdict = 0xFF;
            std::uint32_t furn = 0, pkg = 0;
            int  nearIdx = -2;
            float lastLogS = -1.0e9f;
        };
        std::unordered_map<std::uint32_t, FurnProbeState> s_furnProbe;

        const char* FurnSitName(int s)
        {
            static const char* const k[] = { "Normal", "WantToSit", "WaitingForSitAnim", "IsSitting", "WantToStand",
                                             "WantToSleep", "WaitingForSleepAnim", "IsSleeping", "WantToWake" };
            return (s >= 0 && s < 9) ? k[s] : "?";
        }
        const char* FurnAnimName(std::uint16_t t)   // BSFurnitureMarker::AnimationType bits: sit 1, sleep 2, lean 4
        {
            static const char* const k[] = { "none", "sit", "sleep", "sit+sleep", "lean", "sit+lean", "sleep+lean", "sit+sleep+lean" };
            return k[t & 7];
        }

        struct FurnVerdictEntry { std::uint8_t verdict = kFurnFree; float tS = -1.0e9f; };
        std::unordered_map<std::uint32_t, FurnVerdictEntry> s_furnVerdict;       // written by the tick, read by PushStep
        std::mutex s_furnVerdictMx;
        std::unordered_map<std::uint32_t, std::uint8_t> s_furnVerdictLogged;     // main thread only: last PUSHFURN receipt

        constexpr float kFurnLeanMarkerMaxU = 150.f;   // a lean marker farther than this from her is not the one she uses

        bool FurnSitBusy(int s) { return s == 2 || s == 3 || s == 4 || s == 6 || s == 7 || s == 8; }
        const char* FurnVerdictName(std::uint8_t v)
        {
            return v == kFurnBusy ? "BUSY" : (v == kFurnLean ? "LEAN" : "free");
        }

        struct FurnMarkers {
            std::uint32_t furn = 0; const char* name = ""; float refDist = -1.f;
            int nMarkers = 0; std::uint16_t typeMask = 0, nearType = 0; int nearIdx = -2; float nearDist = -1.f;
            const char* leanKw = nullptr;   // v36: the lean keyword the furniture carries (sit-marker leans), or null
        };

        struct LeanKeyword { std::uint32_t localId; const char* plugin; const char* name; RE::BGSKeyword* kw; };
        LeanKeyword s_leanKw[] = {
            { 0x088106, "Skyrim.esm",           "FurnitureCounterLeanMarker", nullptr },
            { 0x0F5078, "Skyrim.esm",           "isBarCounter",               nullptr },
            { 0x0C4EF2, "Skyrim.esm",           "isLeanTable",                nullptr },
            { 0x0BFB07, "Skyrim.esm",           "isIdleSoldierWall",          nullptr },
            { 0x061EF5, "ZaZAnimationPack.esm", "zpfFurnitureWallLean",       nullptr },
            { 0x061F04, "ZaZAnimationPack.esm", "zpfFurnitureRailLean",       nullptr },
        };
        bool s_leanKwResolved = false;   // main thread only

        // MAIN THREAD ONLY. Returns the matching keyword's EditorID, or null.
        const char* FurnLeanKeyword(RE::TESObjectREFR* furn)
        {
            if (!s_leanKwResolved) {
                auto* dh = RE::TESDataHandler::GetSingleton();
                if (!dh) return nullptr;   // not ready yet: try again next time, do not latch a failure
                int n = 0;
                for (auto& k : s_leanKw) {
                    auto* form = dh->LookupForm(k.localId, k.plugin);
                    k.kw = form ? form->As<RE::BGSKeyword>() : nullptr;
                    if (k.kw) ++n;
                }
                s_leanKwResolved = true;
                logger::info("PUSHFURN lean keywords resolved: {} of {} (a missing one = its plugin is not loaded; "
                             "wall/rail LEAN markers are read from the furniture 3D regardless)", n, std::size(s_leanKw));
            }
            auto* base = furn ? furn->GetBaseObject() : nullptr;
            auto* kwf  = base ? base->As<RE::BGSKeywordForm>() : nullptr;
            if (!kwf) return nullptr;
            for (const auto& k : s_leanKw)
                if (k.kw && kwf->HasKeyword(k.kw)) return k.name;
            return nullptr;
        }
        // MAIN THREAD ONLY: resolves the occupied-furniture handle and walks its 3D markers.
        void FurnReadMarkers(RE::Actor* actor, const RE::NiPoint3& pos, FurnMarkers& m)
        {
            auto furn = actor->GetOccupiedFurniture().get();
            if (!furn) return;
            m.furn = furn->GetFormID();
            if (const char* nm = furn->GetName(); nm) m.name = nm;
            m.refDist = pos.GetDistance(furn->GetPosition());
            m.leanKw  = FurnLeanKeyword(furn.get());   // v36: record data — needs no 3D
            auto* froot = furn->Get3D();
            if (!froot) return;   // reserved furniture in an unloaded cell (the 22,230u bedroll): no markers to read
            // Same lookup Standpoint-plugin SlotSolver.cpp uses in VR (world = root.world * marker.offset).
            auto* fmn = RE::BSFurnitureMarkerNode::FindBSFurnitureMarkerNode(froot);
            if (!fmn) return;
            m.nMarkers = static_cast<int>(fmn->markers.size());
            float best = FLT_MAX;
            for (std::uint32_t i = 0; i < fmn->markers.size(); ++i) {
                const auto& mk = fmn->markers[i];
                const std::uint16_t t = mk.animationType.underlying();
                m.typeMask |= t;
                const float d = pos.GetDistance(froot->world * mk.offset);
                if (d < best) { best = d; m.nearIdx = static_cast<int>(i); m.nearType = t; }
            }
            if (best < FLT_MAX) m.nearDist = best;
        }

        // The rule. `m` = the marker read (null when it was not taken: the lean exception then cannot apply).
        std::uint8_t FurnVerdictOf(RE::Actor* actor, int sit, const FurnMarkers* m)
        {
            if (!ObjectHold::PushStepFurnSitState())   // legacy A/B lever: the reservation handle OR any non-Normal state
                return (sit != 0 || static_cast<bool>(actor->GetOccupiedFurniture())) ? kFurnBusy : kFurnFree;
            if (!FurnSitBusy(sit)) return kFurnFree;
            if (ObjectHold::PushStepFurnLean() && m) {
                const bool leanMarker = m->nMarkers > 0 && m->nearDist >= 0.f && m->nearDist <= kFurnLeanMarkerMaxU &&
                                        (m->nearType & 4) && !(m->nearType & 3);   // her own marker is lean-only
                if (leanMarker || m->leanKw) return kFurnLean;                    // v36: or a sit-marker lean by keyword
            }
            return kFurnBusy;
        }

        // ★ The push SENSOR's own "may I read her joints": ActorRagdollAttached minus the furniture reservation. The
        // shared ActorRagdollAttached stays the CALIBRATION gate (ReScale / conform must never measure mid-sit).
        bool PushSensable(RE::Actor* actor, std::uint8_t verdict)
        {
            if (!ObjectHold::PushStepFurnSitState()) return ObjectHold::ActorRagdollAttached(actor,   true);
            if (!actor || actor->IsInRagdollState()) return false;
            if (auto* st = actor->AsActorState()) {
                if (st->GetKnockState() != RE::KNOCK_STATE_ENUM::kNormal) return false;   // mid get-up
                if (st->IsSwimming()) return false;
            }
            if (actor->IsInKillMove()) return false;
            if (!actor->IsAIEnabled()) return false;   // PLANCK 0.8 loosens a DisableAI'd standing NPC (17A-4)
            return verdict != kFurnBusy;
        }

        // Every drive, every driven actor (pre-drive, main thread): classify, cache, receipt on change, then the
        // optional FURNPROBE line. Returns this drive's verdict for the sensor arming.
        std::uint8_t FurnitureTick(RE::Actor* actor)
        {
            if (!actor) return kFurnFree;
            auto* player = RE::PlayerCharacter::GetSingleton();
            const RE::NiPoint3 pos = actor->GetPosition();
            const float playerDist = player ? pos.GetDistance(player->GetPosition()) : FLT_MAX;

            FurnProbeState now{};
            if (auto* st = actor->AsActorState()) {
                now.sit   = static_cast<int>(st->GetSitSleepState());
                now.knock = static_cast<int>(st->GetKnockState());
            }
            const bool probe = ObjectHold::FurnProbeOn() && playerDist <= 1000.f;   // a push needs the player's hand on her
            // The marker walk runs only when it can change the answer (a busy state with the lean exception on) or the
            // probe wants to print it — never for a standing NPC with the probe off.
            const bool readM = probe ||
                               (ObjectHold::PushStepFurnSitState() && ObjectHold::PushStepFurnLean() && FurnSitBusy(now.sit));
            FurnMarkers fm{};
            if (readM) FurnReadMarkers(actor, pos, fm);
            const std::uint8_t verdict = FurnVerdictOf(actor, now.sit, readM ? &fm : nullptr);
            const std::uint32_t id = actor->GetFormID();
            const float nowS = ArmNowSeconds();
            {
                std::scoped_lock lk(s_furnVerdictMx);
                if (s_furnVerdict.size() > 128) s_furnVerdict.clear();
                s_furnVerdict[id] = FurnVerdictEntry{ verdict, nowS };
            }
            // Receipt on every verdict change near the player (a city of NPCs sitting down must not flood the log).
            if (playerDist <= 1500.f && ObjectHold::PushStepEnabled()) {
                if (s_furnVerdictLogged.size() > 128) s_furnVerdictLogged.clear();
                auto it = s_furnVerdictLogged.try_emplace(id, kFurnFree).first;
                if (it->second != verdict) {
                    // v36: what each verdict ALLOWS, spelled out (the lean splits push from the feet path)
                    const char* allows = verdict == kFurnBusy ? "push / shove / feet-lift all STAND DOWN"
                                       : verdict == kFurnLean ? (ObjectHold::PushStepFurnLeanPush()
                                                                     ? "push / shove / feet-lift allowed (pushStepFurnLean 2)"
                                                                     : "push / shove STAND DOWN, feet-lift (leg sweep) ALLOWED")
                                                              : "push / shove / feet-lift allowed";
                    logger::info("PUSHFURN {:08X} {} -> {} | sit={}({}) | furniture {:08X} '{}', nearest marker #{} at {:.1f}u ({}), "
                                 "lean keyword {} | rule {} | {}",
                                 id, FurnVerdictName(it->second), FurnVerdictName(verdict), now.sit, FurnSitName(now.sit),
                                 fm.furn, fm.name, fm.nearIdx, fm.nearDist, FurnAnimName(fm.nearType),
                                 fm.leanKw ? fm.leanKw : "none",
                                 ObjectHold::PushStepFurnSitState() ? (ObjectHold::PushStepFurnLean() ? "six-state + lean" : "six-state")
                                                                    : "LEGACY handle",
                                 allows);
                    it->second = verdict;
                }
            }
            if (!probe) return verdict;

            now.rag      = actor->IsInRagdollState();
            now.ai       = actor->IsAIEnabled();
            now.kill     = actor->IsInKillMove();
            now.attached = ObjectHold::ActorRagdollAttached(actor);   // the CALIBRATION gate (ReScale / conform)
            now.verdict  = verdict;
            now.sensable = PushSensable(actor, verdict);             // what the push sensor now uses
            const bool moving = actor->IsMoving();

            now.furn    = fm.furn;
            now.nearIdx = fm.nearIdx;
            const char* furnName = fm.name;
            const float refDist = fm.refDist, nearDist = fm.nearDist;
            const int nMarkers = fm.nMarkers;
            const std::uint16_t typeMask = fm.typeMask, nearType = fm.nearType;
            // ⚠ MiddleHighProcessData::currentFurnitureMarkerID @0x2E8 is NOT verified on VR (39_research/
            // lean-furniture.txt: the layout is proven only up to 0x250). Printed for cross-checking against the
            // nearest marker, never trusted.
            long long markerId = -1;
            if (auto* proc = actor->GetActorRuntimeData().currentProcess; proc && proc->middleHigh)
                markerId = static_cast<long long>(proc->middleHigh->currentFurnitureMarkerID);
            int pkgType = -1;
            if (auto* pkg = actor->GetCurrentPackage()) {
                now.pkg = pkg->GetFormID();
                pkgType = static_cast<int>(pkg->packData.packType.underlying());
            }

            if (s_furnProbe.size() > 128) s_furnProbe.clear();
            auto& prev = s_furnProbe[id];
            const bool changed = prev.sit != now.sit || prev.knock != now.knock || prev.rag != now.rag ||
                                 prev.ai != now.ai || prev.kill != now.kill || prev.attached != now.attached ||
                                 prev.sensable != now.sensable || prev.verdict != now.verdict ||
                                 prev.furn != now.furn || prev.pkg != now.pkg || prev.nearIdx != now.nearIdx;
            const bool involved = now.sit != 0 || now.furn != 0;
            const float since = nowS - prev.lastLogS;
            if (!(changed ? since >= 0.25f : (involved && since >= 1.0f))) return verdict;   // a throttled change logs next tick

            if (now.furn) {
                logger::info("FURNPROBE {:08X} {} | sit={}({}) knock={} rag={} ai={} kill={} moving={} => attached={} "
                             "| PUSH {} sensor={} | furniture {:08X} '{}' origin {:.0f}u, {} marker(s) [{}], nearest #{} at {:.1f}u ({}), "
                             "lean kw {} | markerID@0x2E8 {} (VR offset unverified) | package {:08X} type {}",
                             id, changed ? "CHANGE" : "beat", now.sit, FurnSitName(now.sit), now.knock,
                             now.rag ? 1 : 0, now.ai ? 1 : 0, now.kill ? 1 : 0, moving ? 1 : 0, now.attached ? 1 : 0,
                             FurnVerdictName(verdict), now.sensable ? 1 : 0,
                             now.furn, furnName, refDist, nMarkers, FurnAnimName(typeMask), now.nearIdx, nearDist,
                             FurnAnimName(nearType), fm.leanKw ? fm.leanKw : "none", markerId, now.pkg, pkgType);
            } else {
                logger::info("FURNPROBE {:08X} {} | sit={}({}) knock={} rag={} ai={} kill={} moving={} => attached={} "
                             "| PUSH {} sensor={} | furniture none | markerID@0x2E8 {} (VR offset unverified) | package {:08X} type {}",
                             id, changed ? "CHANGE" : "beat", now.sit, FurnSitName(now.sit), now.knock,
                             now.rag ? 1 : 0, now.ai ? 1 : 0, now.kill ? 1 : 0, moving ? 1 : 0, now.attached ? 1 : 0,
                             FurnVerdictName(verdict), now.sensable ? 1 : 0, markerId, now.pkg, pkgType);
            }
            now.lastLogS = nowS;
            prev = now;
            return verdict;
        }

        void DivergenceProbe(RE::Actor* actor, RE::hkbRagdollDriver* driver)
        {
            if (!ObjectHold::DivProbeEnabled() || !actor || !driver) return;
            if (actor->IsInRagdollState()) return;          // free physics: the gap is meaningless
            auto* root = actor->Get3D();
            auto* rag  = driver->ragdoll;
            if (!root || !rag) return;

            const std::uint64_t q0 = ConfQpc();
            const std::uint32_t id = actor->GetFormID();

            // Reuse the conform cache; build on demand so the probe works with poseConform OFF.
            auto& c = s_confCache[id];
            const std::uint64_t confEp = PpbEpoch::Of(id, root, rag, "the divergence probe");
            if (ConfStale(c, id, root, rag, confEp)) {
                ConfRebuild(c, driver, root);
                c.epoch = confEp;
                if (c.n == 0) return;
                ConfStampOurs(c, actor, id);
            }
            if (!c.oursPPB) return;   // 2026-09-02: PPB-skeleton gate (was missing — probed males/unmapped races)

            auto& d = s_divCache[id];
            if (++d.tick < (int)(ObjectHold::DivProbeEveryN() + 0.5f)) {
                s_confSumNs.fetch_add((std::uint64_t)((double)(ConfQpc() - q0) * ConfNsPerCount()),
                                      std::memory_order_relaxed);
                return;
            }
            d.tick = 0;

            const float gapU  = ObjectHold::DivProbeGapU();
            const float alpha = ObjectHold::DivProbeAlpha();
            const int   holdN = (int)(ObjectHold::DivProbeHoldN() + 0.5f);
            const auto& b2r   = rag->boneToRigidBodyMap;
            const int   nB    = (int)rag->rigidBodies.size();

            int   worstIdx = -1, nPersist = 0, nPlayer = 0;
            float worstGap = 0.f, worstBase = 0.f;

            for (int i = 0; i < c.n; ++i) {
                if (!c.resolvable[i] || !c.node[i]) continue;
                RE::hkpRigidBody* rb = nullptr;
                if ((int)b2r.size() == c.n) {
                    const int ri = b2r[i];
                    if (ri >= 0 && ri < nB) rb = rag->rigidBodies[ri];
                } else if (i < nB) {
                    rb = rag->rigidBodies[i];
                }
                if (!rb) continue;

                // live body world (HAVOK m) -> GAME u, against the animated bone the drive chases
                const auto& T = rb->motion.motionState.transform;
                alignas(16) float p4[4];
                _mm_store_ps(p4, T.translation.quad);
                const float toGame = 1.f / kConfHavokScale;
                const float bw[3] = { p4[0] * toGame, p4[1] * toGame, p4[2] * toGame };
                const RE::NiPoint3& nw = c.node[i]->world.translate;
                const float dx = bw[0] - nw.x, dy = bw[1] - nw.y, dz = bw[2] - nw.z;
                const float gap = std::sqrt(dx * dx + dy * dy + dz * dz);

                DivBone& db = d.b[i];
                if (db.fast < 0.f) { db.fast = db.slow = gap; }
                else {
                    db.fast += alpha * (gap - db.fast);
                    db.slow += kDivSlowAlpha * (gap - db.slow);   // learns this bone's baseline
                }
                if (db.warm < kDivWarmTicks) { ++db.warm; db.holdN = 0; continue; }

                const float excess = db.fast - db.slow;   // how far ABOVE its own normal
                if (excess > gapU) {
                    if (DivPlayerNear(id, bw)) { db.holdN = 0; ++nPlayer; continue; }
                    ++db.holdN;
                    if (db.holdN > db.peakHold) db.peakHold = db.holdN;
                    if (db.holdN >= holdN) {
                        ++nPersist;
                        if (excess > worstGap) { worstGap = excess; worstIdx = i; worstBase = db.slow; }
                    }
                } else {
                    db.holdN = 0;
                }
            }

            // ONE line per actor per report interval, never per bone per frame (the log-volume
            // lesson from the raw-stream work). Silence is a real answer here: no persistent gap.
            if (nPersist > 0) {
                const std::uint64_t now = (std::uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
                                              std::chrono::steady_clock::now().time_since_epoch()).count();
                if (now - d.lastMs > (std::uint64_t)(ObjectHold::DivProbeReportS() * 1000.f)) {
                    d.lastMs = now;
                    logger::info("DIVPROBE {:08X} {} bone(s) PERSISTENTLY off target (excess>{:.2f}u for >={} ticks)"
                                 " | worst {} +{:.2f}u over its {:.2f}u baseline | {} excluded as player-caused",
                                 id, nPersist, gapU, holdN,
                                 (worstIdx >= 0 && c.name[worstIdx]) ? c.name[worstIdx] : "?",
                                 worstGap, worstBase, nPlayer);
                }
            }
            s_confSumNs.fetch_add((std::uint64_t)((double)(ConfQpc() - q0) * ConfNsPerCount()),
                                  std::memory_order_relaxed);
            s_confFires.fetch_add(1, std::memory_order_relaxed);
        }

        // Called from ApplyToPoseTrack for every driven non-player actor; cheap no-op when both knobs
        // are off. QPC-timed; steady-state cost accumulates into the perf atomics + the 60 s summary.
        // ── DRIVE VELOCITY DAMPING (knob driveDamping) ──────────────────────────────────
        // Writes ControlData::m_velocityDamping on every ragdoll body of this actor. Havok's own
        // header: "This gain dampens the velocities of the bodies. The current velocity of the body
        // is scaled by this parameter on every frame before the controller is applied." SDK default
        // 0.0 — and NOTHING in this stack writes it.
        // ORDERING: PPB is the CHAIN HEAD (0xB266AB), PLANCK is downstream, and PLANCK re-stamps ONLY
        // hierarchyGain / velocityGain / positionGain each frame — never damping — so this survives.
        // STRIDE: hdr->elementSizeBytes at runtime, NEVER sizeof(). That is the ReDrive lesson.
        // PLAUSIBILITY GATE: element 0 must look like a ControlData before we write a byte.
        static void ApplyDriveDamping(RE::Actor* actor, void* generatorOutputRaw)
        {
            const float want = ObjectHold::DriveDamping();
            if (want < -0.5f || !generatorOutputRaw) return;
            auto* gen = reinterpret_cast<Hkb::GeneratorOutput*>(generatorOutputRaw);
            auto* hdr = Hkb::GetHeader(gen, Hkb::TRACK_RIGID_BODY_RAGDOLL_CONTROLS);
            if (!hdr || hdr->numData <= 0 || hdr->elementSizeBytes <= 0 || hdr->onFraction <= 0.f) return;
            auto* base = reinterpret_cast<std::uint8_t*>(Hkb::GetData(gen, hdr));
            if (!base) return;
            auto* e0 = reinterpret_cast<const Hkb::ControlData*>(base);
            if (!(e0->hierarchyGain >= 0.f && e0->hierarchyGain <= 1.f &&
                  e0->velocityGain  >= 0.f && e0->velocityGain  <= 2.f)) {
                static bool s_warned = false;
                if (!s_warned) {
                    s_warned = true;
                    logger::warn("DRIVEDAMP: refusing to write — element 0 is not a ControlData "
                                 "(hier={:.3f} vel={:.3f} stride={}). Layout moved.",
                                 e0->hierarchyGain, e0->velocityGain, (int)hdr->elementSizeBytes);
                }
                return;
            }
            const float clamped = want < 0.f ? 0.f : (want > 1.f ? 1.f : want);
            for (int i = 0; i < hdr->numData; ++i)
                reinterpret_cast<Hkb::ControlData*>(base + (std::size_t)i * hdr->elementSizeBytes)
                    ->velocityDamping = clamped;
            static float s_lastDamp = -999.f;
            if (clamped != s_lastDamp) {
                s_lastDamp = clamped;
                logger::info("DRIVEDAMP {:08X}: velocityDamping -> {:.3f} on {} bodies (read back {:.3f}). "
                             "SDK default 0.0; nothing else in the stack writes it. This is the term "
                             "Havok provides to kill a per-frame overshoot/correct limit cycle.",
                             actor ? actor->GetFormID() : 0u, clamped, (int)hdr->numData,
                             reinterpret_cast<const Hkb::ControlData*>(base)->velocityDamping);
            }
        }

        void PoseConformPrepare(RE::Actor* actor, RE::hkbRagdollDriver* driver, void* generatorOutputRaw)
        {
            ApplyDriveDamping(actor, generatorOutputRaw);   // knob-gated; instant return at -1
            const bool on      = ObjectHold::PoseConformEnabled();
            const bool dumpArm = ConfDumpTick();
            // v9.0: the sensor prep also arms for the DIAGNOSTIC probe alone, so the body-jitter
            // measurement stays available while pushStep is switched off for a bisection.
            const bool sense   = ObjectHold::PushStepEnabled() ||
                                 ObjectHold::PushStepIdleProbe() != 0.f ||
                                 ObjectHold::ApiWordOn();
            if (!on && !dumpArm && !sense) return;
            // A knocked-down NPC's bodies are free physics (authoritative) — same gate as the heel fix.
            if (actor->IsInRagdollState()) return;
            auto* root = actor->Get3D();
            if (!root || !driver->ragdoll) return;

            const std::uint64_t q0 = ConfQpc();
            const std::uint32_t id = actor->GetFormID();
            auto& c = s_confCache[id];
            bool rebuilt = false;
            const std::uint64_t confEp = PpbEpoch::Of(id, root, driver->ragdoll, "the pose conform");
            if (ConfStale(c, id, root, driver->ragdoll, confEp)) {
                ConfRebuild(c, driver, root);
                c.epoch = confEp;
                rebuilt = true;
                if (c.n == 0) return;   // unbuildable this fire (no skeleton/bodies yet) — retry next drive
                // PPB-skeleton gate: recompute on every rebuild (race/skeleton can change on a
                // 3D reload). Shared with ReDrive / DivergenceProbe since 2026-09-02.
                ConfStampOurs(c, actor, id);
            }

            const bool wwNoWrite = GrabDiag::IsWerewolfActor(actor);
            if (rebuilt && wwNoWrite && c.oursPPB)
                logger::info("PCONF {:08X}: a WEREWOLF - the conform does not WRITE her drive pose (her ragdoll bones do "
                             "not share their nodes' frames); the dump and the push sensor still read her", id);

            RE::TESNPC* const  kidBase    = ObjectHold::PoseConformKids() ? nullptr : actor->GetActorBase();
            RE::TESRace* const kidRace    = kidBase ? kidBase->GetRace() : nullptr;
            const bool         kidNoWrite = kidRace && kidRace->IsChildRace();
            // ★ 2026-09-02: stamp the push-sense bones whenever THIS build has not been stamped —
            // not only when prep itself rebuilt. ReDrive / DivergenceProbe can rebuild the cache
            // first (ConfRebuild resets senseStamped), and prep used to skip this block in that
            // case, leaving senseBone[] unresolved until the next 3D/ragdoll rebuild.
            if (!c.senseStamped) {
                c.senseStamped = true;
                if (!rebuilt) ConfStampOurs(c, actor, id);   // a foreign rebuild: re-evaluate the gate too
                // PUSH SENSE v5: resolve the sensed trunk bones + drop this actor's stale
                // calibration (a ragdoll rebuild can move the body-vs-joint offset).
                for (int s5 = 0; s5 < kSenseN; ++s5) {
                    c.senseBone[s5] = -1;
                    c.senseChild[s5] = -1;
                    for (int i = 0; i < c.n; ++i) {
                        if (c.name[i] && std::strcmp(c.name[i], kSenseName[s5]) == 0)
                            c.senseBone[s5] = (std::int8_t)i;
                        if (c.name[i] && std::strcmp(c.name[i], kSenseChild[s5]) == 0)
                            c.senseChild[s5] = (std::int8_t)i;
                    }
                    const std::uint64_t key = (std::uint64_t(id) << 8) | (unsigned)kSenseSlot[s5];
                    s_senseCal.erase(key);
                    std::scoped_lock lkg(s_senseGapMx);
                    s_senseGap.erase(key);
                }
                // ★ v29: the two FOOT bones for the trip channel (names from kConfNode18, trailing space load-bearing).
                c.footBone[0] = c.footBone[1] = -1;
                for (int i = 0; i < c.n; ++i) {
                    if (!c.name[i]) continue;
                    if (std::strcmp(c.name[i], "NPC R Foot [Rft ]") == 0) c.footBone[0] = (std::int8_t)i;
                    if (std::strcmp(c.name[i], "NPC L Foot [Lft ]") == 0) c.footBone[1] = (std::int8_t)i;
                }
                {
                    std::scoped_lock lkf(s_senseGapMx);
                    s_footGap.erase((std::uint64_t(id) << 1) | 0u);
                    s_footGap.erase((std::uint64_t(id) << 1) | 1u);
                }
            }
            if (!c.oursPPB) return;

            if (on && kidNoWrite) {
                if (s_kidNoWriteSaid.insert(id).second)
                    logger::info("PCONF {:08X} conform write skipped: CHILD (poseConformKids 0 - the kid frame check is owed; once per actor per load)", id);
            }

            // FURNITURE GATE (2026-07-13): never capture/trim while the ragdoll is
            // PLANCK-loosened (sit/lean/sleep/ragdoll — the "green" state); the stand-up
            // edge resets BOTH the root capture and the head trim for a clean re-measure.
            const bool attached = ObjectHold::ActorRagdollAttached(actor);
            // ★★ 2026-09-12 THE PUSH SENSOR'S OWN GATE (six-state rule + lean). `attached` above stays the CALIBRATION gate
            // for conform / head trim; the push sensor no longer borrows it, because a furniture RESERVATION (a handle 251u
            // from the seat, 932u after standing, 22,230u in another cell) made it false on a walking or standing NPC and
            // blinded the sensor ("0 of 8 joints read"). Counted BEFORE the stand-up return below; the same 10-frame
            // debounce then applies to the push-sensable edge (a stand-up re-attaches the ragdoll on those frames).
            const bool pushOk = PushSensable(actor, PushFurnitureVerdict(actor));

            const bool          countFrames = ::PhysSteps::FrameMode() == 2 && ObjectHold::PhysStepsCountFramesOn();
            const std::uint64_t frameNo     = countFrames ? PerfSys::FrameNo() : 0;
            const bool          newFrame    = !countFrames || frameNo != c.lastFrame;
            if (countFrames) c.lastFrame = frameNo;
            if (!pushOk) c.pushFrames = 0; else if (newFrame && c.pushFrames < 1000000) ++c.pushFrames;
            if (!attached) { c.wasAttached = false; c.attachedFrames = 0; }
            else {
                if (newFrame && c.attachedFrames < 1000000) ++c.attachedFrames;
                if (!c.wasAttached) {
                    c.wasAttached = true;
                    c.rootDeltaValid = false;
                    c.headTrimN = 0; c.headTrimDone = false;
                    logger::info("PCONF {:08X} stood up -> re-capturing root delta + head trim (furniture gate)", id);
                }
                // CTD HARDENING (2026-07-18 crash: engine AV one tick after 00013485's PCONF+CapFix
                // stand-up fired same-frame): the ragdoll is mid-re-attach on the stand-up frames —
                // skip conform for ~10 frames (~110 ms at 90 Hz) before touching her nodes again.
                if (c.attachedFrames < 10) return;
            }
            // HEEL-STATE EDGE (2026-07-13, the Carmella half-heel): the NiOverride heel
            // lift can arm late, fail ("stuck heels"), or change with shoes — any
            // calibration latched under one heel state is wrong under another. Read the
            // offset from its source node (order-independent of the heel-fix prep) and
            // treat a material change exactly like the stand-up edge: full re-measure.
            {
                float heelNow = 0.f;

                const int hfMode = (HfSignedEff() ? 1 : 0) | (HfScaledEff() ? 2 : 0);
                if (auto* npcNode = root->GetObjectByName("NPC")) {
                    const float z = npcNode->local.translate.z;
                    if (hfMode) {
                        if (std::isfinite(z) && HeelGateFollows(z)) heelNow = z;
                    } else if (z > 0.01f && z <= 40.f) heelNow = z;
                }
                const float biasRaw = GetHeelDriveBias();
                const float biasNow = biasRaw / kConfHavokScale;
                if (hfMode != c.heelEdgeMode) {
                    c.heelEdgeMode = hfMode;
                    c.lastHeelZ    = heelNow;
                    c.lastHeelBias = biasNow;
                }
                bool edge = false;
                if (c.lastHeelZ < -900.f) c.lastHeelZ = heelNow;          // first sight: baseline only
                else if (std::fabs(heelNow - c.lastHeelZ) > 0.25f) { c.lastHeelZ = heelNow; edge = true; }
                if (c.lastHeelBias < -900.f) c.lastHeelBias = biasNow;
                else if (std::fabs(biasNow - c.lastHeelBias) > 0.25f) { c.lastHeelBias = biasNow; edge = true; }
                if (edge) {
                    c.rootDeltaValid = false;
                    c.headTrimN = 0; c.headTrimDone = false;
                    if (hfMode)
                        logger::info("PCONF {:08X} heel state changed (her NPC node {:+.2f} u, drive bias {:+.2f} u in the world; heelFixSigned {} "
                                     "heelFixScaled {}) -> re-capturing root delta + head trim", id, heelNow, biasNow, hfMode & 1, (hfMode >> 1) & 1);
                    else
                        logger::info("PCONF {:08X} heel state changed (offset {:+.1f}u bias {:+.2f}u [{:+.4f} m havok]) -> re-capturing root delta + head trim",
                                     id, heelNow, biasNow, biasRaw);
                }
            }
            // EveryN stride: recompute the chain compositions this fire, or reuse the cached
            // translations. NOTE: reused deltas lag the pose by up to N-1 frames — under the PD
            // drive's own servo lag that is invisible at N=2-4, which is why EveryN is the cheap
            // mitigation lever rather than a quality knob.
            const int  N         = ObjectHold::PoseConformEveryN();

            if (countFrames && newFrame && (c.phase % (std::uint32_t)N) != 0) c.phase += (std::uint32_t)N - (c.phase % (std::uint32_t)N);

            const bool ro        = ConfFixActive(c, root, driver->ragdoll);

            const bool chopNow   = t_chopBody != nullptr;
            const bool recompute = rebuilt || !c.haveDeltas || (c.phase % (std::uint32_t)N) == 0 || dumpArm || ro != c.tRo || chopNow != c.tChop;
            ++c.phase;
            if (recompute) {
                for (int i = 0; i < c.n; ++i) {
                    if (!c.node[i] || !c.resolvable[i]) continue;
                    RE::NiPoint3 p;
                    if (ro) {

                        const RE::NiPoint3 seed{ c.aT[i][0], c.aT[i][1], c.aT[i][2] };
                        RE::NiPoint3       q;
                        if (!ConfComposeChainFrom(c.node[i], c.parentNode[i], seed, q)) {
                            c.resolvable[i] = false;
                            continue;
                        }
                        const int pp = c.par[i];
                        if (c.isRoot[i]) {
                            p = q;
                        } else if (pp < 0 || pp >= c.n || !c.node[pp]) {
                            c.resolvable[i] = false;
                            continue;
                        } else {
                            const float  dx = q.x - c.aT[pp][0], dy = q.y - c.aT[pp][1], dz = q.z - c.aT[pp][2];
                            const float* Qp = c.aR[pp];
                            p.x = Qp[0] * dx + Qp[3] * dy + Qp[6] * dz;
                            p.y = Qp[1] * dx + Qp[4] * dy + Qp[7] * dz;
                            p.z = Qp[2] * dx + Qp[5] * dy + Qp[8] * dz;
                        }
                        c.t[i][0] = p.x; c.t[i][1] = p.y; c.t[i][2] = p.z;
                    } else if (ConfComposeChain(c.node[i], c.parentNode[i], p)) {
                        c.t[i][0] = p.x; c.t[i][1] = p.y; c.t[i][2] = p.z;
                    } else {
                        c.resolvable[i] = false;   // tree changed shape under us — degrade this bone only
                    }
                }
                c.haveDeltas = true;
                c.tRo        = ro;
                c.tChop      = chopNow;
            }

            // Actor scale: read the WORLD_FROM_MODEL track's hkQsTransform scale — the exact value the
            // engine's CopyAndApplyScaleToPose used on the low-res pose. NOTE: the inner hook's
            // worldFromModel PARAM may already carry scale 1 (PLANCK's reimplementation suggests the
            // engine flattens it before the controller call), so the track is the trustworthy source;
            // ref GetScale() is the fallback.
            float scale = actor->GetScale();
            if (auto* gen = reinterpret_cast<Hkb::GeneratorOutput*>(generatorOutputRaw)) {
                if (auto* hdr = Hkb::GetHeader(gen, Hkb::TRACK_WORLD_FROM_MODEL);
                    hdr && hdr->numData >= 1 && hdr->onFraction > 0.f) {
                    alignas(16) float s4[4];
                    _mm_store_ps(s4, reinterpret_cast<RE::hkQsTransform*>(Hkb::GetData(gen, hdr))->scale.quad);
                    if (s4[0] > 0.01f && s4[0] < 100.f) scale = s4[0];
                }
            }
            if (!(scale > 0.01f && scale < 100.f)) scale = 1.f;

            // ── ARM PROBE fill (main thread; node + body world positions for the RIGHT ARM) ──
        // The four channels answer the question every other instrument has dodged: is the BONE
        // moving, or only its picture? node = what you see, body = what physics holds.
        t_conf.armOn = (ObjectHold::ArmProbe() != 0.f);
        if (t_conf.armOn) {
            static const char* kArm[3] = { "NPC R UpperArm [RUar]", "NPC R Forearm [RLar]", "NPC R Hand [RHnd]" };
            for (int ai = 0; ai < 3; ++ai) {
                t_conf.armBone[ai] = -1; t_conf.armNodeOk[ai] = false; t_conf.armBodyOk[ai] = false;
                t_conf.armA[ai] = -1.f; t_conf.armGlOk[ai] = false;
                t_conf.armAT[ai][0] = t_conf.armAT[ai][1] = t_conf.armAT[ai][2] = 0.f;
                for (int i = 0; i < c.n; ++i) {
                    if (!c.name[i] || std::strcmp(c.name[i], kArm[ai]) != 0) continue;
                    t_conf.armBone[ai] = i;
                    if (c.aOk) {
                        t_conf.armA[ai] = std::sqrt(c.aT[i][0] * c.aT[i][0] + c.aT[i][1] * c.aT[i][1] + c.aT[i][2] * c.aT[i][2]);
                        for (int k2 = 0; k2 < 3; ++k2) t_conf.armAT[ai][k2] = c.aT[i][k2];
                    }
                    if (auto* nd = c.node[i]) {
                        t_conf.armNodeW[ai][0] = nd->world.translate.x;
                        t_conf.armNodeW[ai][1] = nd->world.translate.y;
                        t_conf.armNodeW[ai][2] = nd->world.translate.z;
                        t_conf.armNodeOk[ai] = true;
                        if (auto* colObj = nd->collisionObject.get()) {
                            auto* rb  = static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody();
                            auto* hkb = rb ? rb->GetRigidBody() : nullptr;
                            if (hkb) {
                                const RE::hkVector4& bp = hkb->motion.motionState.transform.translation;
                                alignas(16) float q[4]; _mm_store_ps(q, bp.quad);
                                constexpr float kHavokToSkyrim = 69.9915f;
                                t_conf.armBodyW[ai][0] = q[0] * kHavokToSkyrim;
                                t_conf.armBodyW[ai][1] = q[1] * kHavokToSkyrim;
                                t_conf.armBodyW[ai][2] = q[2] * kHavokToSkyrim;
                                t_conf.armBodyOk[ai] = true;
                            }
                        }

                        if (t_conf.armBodyOk[ai]) {
                            const RE::NiMatrix3& Rn = nd->world.rotate;
                            const float dx = t_conf.armBodyW[ai][0] - t_conf.armNodeW[ai][0];
                            const float dy = t_conf.armBodyW[ai][1] - t_conf.armNodeW[ai][1];
                            const float dz = t_conf.armBodyW[ai][2] - t_conf.armNodeW[ai][2];
                            const float is = 1.f / scale;
                            t_conf.armGL[ai][0] = (Rn.entry[0][0] * dx + Rn.entry[1][0] * dy + Rn.entry[2][0] * dz) * is;
                            t_conf.armGL[ai][1] = (Rn.entry[0][1] * dx + Rn.entry[1][1] * dy + Rn.entry[2][1] * dz) * is;
                            t_conf.armGL[ai][2] = (Rn.entry[0][2] * dx + Rn.entry[1][2] * dy + Rn.entry[2][2] * dz) * is;
                            t_conf.armGlOk[ai] = true;
                        }
                    }
                    break;
                }
            }
        }

        t_conf.legOn = (ObjectHold::LegProbe() != 0.f);
        if (t_conf.legOn) {
            static const char* kLeg[4] = { "NPC R Thigh [RThg]", "NPC R Calf [RClf]",
                                           "NPC R Foot [Rft ]",  "NPC L Foot [Lft ]" };
            for (int li = 0; li < 4; ++li) {
                t_conf.legBone[li] = -1; t_conf.legNodeOk[li] = false; t_conf.legBodyOk[li] = false;
                t_conf.legA[li] = -1.f; t_conf.legGlOk[li] = false;
                t_conf.legAT[li][0] = t_conf.legAT[li][1] = t_conf.legAT[li][2] = 0.f;
                for (int i = 0; i < c.n; ++i) {
                    if (!c.name[i] || std::strcmp(c.name[i], kLeg[li]) != 0) continue;
                    t_conf.legBone[li] = i;
                    if (c.aOk) {
                        t_conf.legA[li] = std::sqrt(c.aT[i][0] * c.aT[i][0] + c.aT[i][1] * c.aT[i][1] + c.aT[i][2] * c.aT[i][2]);
                        for (int k2 = 0; k2 < 3; ++k2) t_conf.legAT[li][k2] = c.aT[i][k2];
                    }
                    if (auto* nd = c.node[i]) {
                        t_conf.legNodeW[li][0] = nd->world.translate.x;
                        t_conf.legNodeW[li][1] = nd->world.translate.y;
                        t_conf.legNodeW[li][2] = nd->world.translate.z;
                        t_conf.legNodeOk[li] = true;
                        if (auto* colObj = nd->collisionObject.get()) {
                            auto* rb  = static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody();
                            auto* hkb = rb ? rb->GetRigidBody() : nullptr;
                            if (hkb) {
                                const RE::hkVector4& bp = hkb->motion.motionState.transform.translation;
                                alignas(16) float q[4]; _mm_store_ps(q, bp.quad);
                                constexpr float kHavokToSkyrim = 69.9915f;
                                t_conf.legBodyW[li][0] = q[0] * kHavokToSkyrim;
                                t_conf.legBodyW[li][1] = q[1] * kHavokToSkyrim;
                                t_conf.legBodyW[li][2] = q[2] * kHavokToSkyrim;
                                t_conf.legBodyOk[li] = true;
                            }
                        }

                        if (t_conf.legBodyOk[li]) {
                            const RE::NiMatrix3& Rn = nd->world.rotate;
                            const float dx = t_conf.legBodyW[li][0] - t_conf.legNodeW[li][0];
                            const float dy = t_conf.legBodyW[li][1] - t_conf.legNodeW[li][1];
                            const float dz = t_conf.legBodyW[li][2] - t_conf.legNodeW[li][2];
                            const float is = 1.f / scale;
                            t_conf.legGL[li][0] = (Rn.entry[0][0] * dx + Rn.entry[1][0] * dy + Rn.entry[2][0] * dz) * is;
                            t_conf.legGL[li][1] = (Rn.entry[0][1] * dx + Rn.entry[1][1] * dy + Rn.entry[2][1] * dz) * is;
                            t_conf.legGL[li][2] = (Rn.entry[0][2] * dx + Rn.entry[1][2] * dy + Rn.entry[2][2] * dz) * is;
                            t_conf.legGlOk[li] = true;
                        }
                    }
                    break;
                }
            }
        }
        // Park the drive's conform set for the inner hook.
            t_conf.write  = on && !wwNoWrite && !kidNoWrite;
            t_conf.dump   = ConfDumpClaim(id);
            t_conf.triad  = ObjectHold::PushSenseTriad() != 0.f;   // v11 probe
            // v11: the engine's own reaction state, read here on the main thread so the inner hook stays pure math.
            // GetKnockState covers the Ragdoll->GetUp window where IsInRagdollState already reads FALSE.
            t_conf.knocked = actor->IsInRagdollState() ||
                             actor->AsActorState()->GetKnockState() != RE::KNOCK_STATE_ENUM::kNormal;
            { const RE::NiPoint3 op = actor->GetPosition(); t_conf.originW[0] = op.x; t_conf.originW[1] = op.y; t_conf.originW[2] = op.z; }
            t_conf.yaw = actor->data.angle.z;   // v12 travel sensor
            t_conf.n      = c.n;
            t_conf.k      = kConfHavokScale * scale;
            t_conf.scale  = scale;
            t_conf.ro     = ro;
            t_conf.formId = id;
            t_conf.rootMode = 0;
            t_conf.rootCache = nullptr;
            t_conf.rootHeelU = 0.f;
            if (ObjectHold::PoseConformRoot() && on) {
                if (c.rootDeltaValid) {
                    t_conf.rootMode = 2;
                    t_conf.rootDelta[0] = c.rootDelta[0];
                    t_conf.rootDelta[1] = c.rootDelta[1];
                    t_conf.rootDelta[2] = c.rootDelta[2];
                } else if (recompute && attached && c.attachedFrames >= 90) {
                    // Capture needs FRESH targets AND an attached ragdoll — held ~1 s
                    // (17A-29 debounce: the first attached frames after a get-up/warp
                    // often still carry displacement the state flags can't see).
                    t_conf.rootMode = 1;
                    t_conf.rootCache = &c;

                    float hS = 1.f;
                    if (HfScaledEff()) HeelWorldScaleOf(root->GetObjectByName("NPC"), root, hS);
                    t_conf.rootHeelU = GetHeelDriveBias() / kConfHavokScale / hS;
                }
            }
            // HEAD TRIM sampling (main thread; ~1 Hz via the tick divider)
            if (attached && ObjectHold::PoseConformRoot() && c.rootDeltaValid && !c.headTrimDone) {

                if (newFrame && ++c.headTrimTick % 90 == 0) {
                    float gz = 0.f;
                    if (ObjectHold::PivHeadGapZ(actor, gz) && std::fabs(gz) < 10.f) {
                        c.headTrimSamples[c.headTrimN] = gz;
                        if (++c.headTrimN >= 10) {
                            // MEDIAN-of-10 (17A-26/27): one warped sample cannot move the trim.
                            float srt[10];
                            std::memcpy(srt, c.headTrimSamples, sizeof srt);
                            std::sort(srt, srt + 10);
                            const float med = 0.5f * (srt[4] + srt[5]);
                            c.headTrimDone = true;
                            if (std::fabs(med) > 0.5f) {
                                c.rootDelta[2] -= med;               // pivot above node -> lower the root
                                logger::info("PCONF HEADTRIM {:08X}: head gapZ median {:+.2f}u -> rootDelta.z {:+.2f}u",
                                             id, med, c.rootDelta[2]);
                            }
                        }
                    }
                }
            }
            for (int i = 0; i < c.n; ++i) {
                t_conf.flags[i]      = c.isRoot[i] ? 1 : ((c.node[i] && c.resolvable[i]) ? 0 : 2);
                t_conf.t[i][0]       = c.t[i][0];
                t_conf.t[i][1]       = c.t[i][1];
                t_conf.t[i][2]       = c.t[i][2];
                t_conf.name[i]       = c.name[i] ? c.name[i] : "<unmapped>";
                t_conf.parentName[i] = c.parentName[i] ? c.parentName[i] : "<none>";
            }
            // FK-world dump data (dump fires only; main-thread NiAVObject reads are safe HERE, not in
            // the inner hook): ragdoll parentIndices + the XP32 node worlds the FK compares against,
            // plus an arm-chain census — every live local from each upper arm up to spine2, exposing
            // any runtime-written CME/clavicle transform the follow math could be skipping.
            t_conf.haveFk = false;
            // par[] now fills EVERY armed drive (2026-08-29): PUSH SENSE v5's FK needs it, and
            // it is 18 int16 copies. The node worlds + arm census stay dump-only.
            if (const RE::hkaSkeleton* sk2 = driver->ragdoll->skeleton.get();
                sk2 && sk2->parentIndices.data() && (int)sk2->bones.size() >= c.n) {
                for (int i = 0; i < c.n; ++i) t_conf.par[i] = sk2->parentIndices.data()[i];
                t_conf.haveFk = true;
            }
            // PUSH SENSE v5: body positions read HERE (prep = main thread, node/collision reads
            // safe; the inner hook must stay pure math). GAME units, world. Sensing stands down
            // while furniture-loosened (free bodies = the gap would be garbage) and for ~10
            // frames after re-attach (the same CTD-hardening window the conform uses).
            t_conf.senseArmed = sense && pushOk && c.pushFrames >= 10;   // 2026-09-12: was `attached && attachedFrames >= 10`
            t_conf.wordWatch  = t_conf.senseArmed && ObjectHold::ApiWordOn() && PpbApi::WordWatched(id);
            t_conf.footBone[0] = c.footBone[0]; t_conf.footBone[1] = c.footBone[1];   // v29 foot trip channel
            for (int s5 = 0; s5 < kSenseN; ++s5) {
                t_conf.senseBone[s5]      = c.senseBone[s5];
                t_conf.senseBodyValid[s5] = false;
                const int bi = c.senseBone[s5];
                if (!t_conf.senseArmed || bi < 0 || !c.node[bi]) continue;
                auto* colObj = c.node[bi]->collisionObject.get();
                auto* rb  = colObj ? static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody() : nullptr;
                auto* hkb = rb ? rb->GetRigidBody() : nullptr;
                if (!hkb) continue;
                // ★ 2026-09-12 (the lean exception): a body that is NOT in a physics world has a FROZEN transform — the
                // engine's enter-furniture path sets the graph's world to null unless PLANCK's seamlessFurnitureTransition
                // keeps an active actor's ragdoll in. Reading it would publish a garbage gap that could walk or knock her
                // down. Skip it: an out-of-world ragdoll reads as blind ("0 of N joints"), never as a push.
                if (!hkb->world) continue;
                alignas(16) float b4[4];
                _mm_store_ps(b4, hkb->motion.motionState.transform.translation.quad);
                const float toGame = 1.f / kConfHavokScale;
                t_conf.senseBody[s5][0] = b4[0] * toGame;
                t_conf.senseBody[s5][1] = b4[1] * toGame;
                t_conf.senseBody[s5][2] = b4[2] * toGame;
                // v7.5: the body's world ROTATION — hkTransform stores a 3x3 as three COLUMN
                // vectors; convert to row-major entry[r][c] = col_c[r]. (Any residual convention
                // error is absorbed by the rest-latched R_off, by construction.)
                {
                    const auto& rot = hkb->motion.motionState.transform.rotation;
                    alignas(16) float c0[4], c1[4], c2[4];
                    _mm_store_ps(c0, rot.col0.quad);
                    _mm_store_ps(c1, rot.col1.quad);
                    _mm_store_ps(c2, rot.col2.quad);
                    float* R = t_conf.senseBodyR[s5];
                    R[0] = c0[0]; R[1] = c1[0]; R[2] = c2[0];
                    R[3] = c0[1]; R[4] = c1[1]; R[5] = c2[1];
                    R[6] = c0[2]; R[7] = c1[2]; R[8] = c2[2];
                }
                t_conf.senseChild[s5] = c.senseChild[s5];
                t_conf.senseBodyValid[s5] = true;
            }
            {
                for (int i = 0; i < c.n; ++i) {
                    const RE::NiPoint3 w = c.node[i] ? c.node[i]->world.translate : RE::NiPoint3{};
                    t_conf.nodeW[i][0] = w.x; t_conf.nodeW[i][1] = w.y; t_conf.nodeW[i][2] = w.z;
                }
            }
            if (t_conf.dump) {
                for (const char* ua : { "NPC R UpperArm [RUar]", "NPC L UpperArm [LUar]" }) {
                    const RE::NiAVObject* nd = root->GetObjectByName(ua);
                    for (int depth = 0; nd && depth < 6; ++depth) {
                        const auto& L = nd->local;
                        logger::info("PCONF ARMCHAIN {:08X} [{}] '{}' local.t=[{:.3f} {:.3f} {:.3f}] scale={:.4f}",
                                     id, depth, nd->name.c_str(), L.translate.x, L.translate.y, L.translate.z,
                                     L.scale);
                        if (std::strcmp(nd->name.c_str(), "NPC Spine2 [Spn2]") == 0) break;
                        nd = nd->parent;
                    }
                }
            }
            t_conf.armed = t_conf.write || t_conf.dump || t_conf.senseArmed;

            const std::uint64_t ns = (std::uint64_t)((double)(ConfQpc() - q0) * ConfNsPerCount());
            if (rebuilt) {
                // One-off resolve spike (18 GetObjectByName walks) — logged, kept OUT of the
                // steady-state stats so `perf`'s mean/max answer the per-frame budget question.
                logger::info("PCONF map+first-compute for {:08X} took {:.0f}us (one-off; excluded from perf stats)",
                             id, ns / 1000.0);
                return;
            }
            s_confFires.fetch_add(1, std::memory_order_relaxed);
            s_confSumNs.fetch_add(ns, std::memory_order_relaxed);
            std::uint64_t prevMax = s_confMaxNs.load(std::memory_order_relaxed);
            while (ns > prevMax && !s_confMaxNs.compare_exchange_weak(prevMax, ns, std::memory_order_relaxed)) {}
            if (ns > 50'000) {
                static float s_lastWarn = -10.f;
                const float nowS = ArmNowSeconds();
                if (nowS - s_lastWarn > 5.f) {
                    s_lastWarn = nowS;
                    logger::warn("PCONF WARN {:08X}: conform compute {:.1f}us > 50us budget (n={} everyN={}) — "
                                 "raise poseConformEveryN", id, ns / 1000.0, c.n, N);
                }
            }
            // 60 s summary while the write is live (main-thread drive path — statics are safe here,
            // the ApplyHeelFix precedent).
            if (on) {
                static auto          s_winStart  = std::chrono::steady_clock::now();
                static std::uint64_t s_winFires  = 0, s_winNs = 0, s_winMaxNs = 0;
                static std::uint32_t s_winActors = 0, s_winEpoch = 1;
                ++s_winFires;
                s_winNs += ns;
                if (ns > s_winMaxNs) s_winMaxNs = ns;
                if (c.winEpoch != s_winEpoch) { c.winEpoch = s_winEpoch; ++s_winActors; }
                const auto now = std::chrono::steady_clock::now();
                if (now - s_winStart >= std::chrono::seconds(60)) {
                    logger::info("PCONF perf 60s: {} drives / {} actor(s) conformed, mean {:.1f}us max {:.1f}us "
                                 "per drive (everyN={})",
                                 s_winFires, s_winActors,
                                 s_winFires ? (double)s_winNs / (double)s_winFires / 1000.0 : 0.0,
                                 s_winMaxNs / 1000.0, N);
                    s_winStart = now;
                    s_winFires = 0; s_winNs = 0; s_winMaxNs = 0; s_winActors = 0;
                    ++s_winEpoch;
                }
            }
        }
    }   // anonymous namespace (pose conform)

    // The inner-hook half (0xA26C05): dump the incoming-vs-XP32 comparison, then overwrite the
    // conformed bones' translations. Consumes + disarms the TLS so a driveToPose that ever entered
    // outside our outer hook can never see a stale set.
// ── ReDrive v2, the inner-drive seam (called from Hooks.cpp InnerDriveChainHook) ──────────
// Havok's own prescription for m_boneWeights (SDK, setBoneWeights): "set them before calling
// driveToPose() and then set them to HK_NULL again". The CALL at 0xA26C05 IS driveToPose, so
// Apply immediately before the chained call and Restore immediately after — all return paths.
void ReDriveInnerApply(void* controller)
{
    auto& t = s_rdW;
    t.applied = false;
    if (!t.armed || !controller) return;
    auto* rc = reinterpret_cast<HkaRbCtlMirror*>(controller);

    // ★ LIVE PLAUSIBILITY CHECK — the mirror layout was READ from the SDK header, but this
    // verifies it against the running engine before any write: the bone count must match the
    // ragdoll we measured in the outer hook, and the palette must hold at least one element
    // (measured: size 1, matching the track's numData=1). Wrong offsets fail this instantly.
    if (rc->numRigidBodies != t.n || rc->palette.size < 1 || !rc->palette.data) {
        if (RdSay(t.id, kRdCtlBad))
            logger::warn("REDRIVE {:08X} REFUSED at the controller: numRigidBodies={} (expected {}) "
                         "paletteSize={} paletteData={} -- mirror layout does not match the live "
                         "engine, NOT writing boneWeights",
                         t.id, rc->numRigidBodies, t.n, rc->palette.size,
                         rc->palette.data ? "ok" : "NULL");
        t.armed = false;
        return;
    }

    // ★ EXACT EXTRAPOLATION CLAMP, from the LIVE palette. At this point PLANCK's stamp has
    // already happened (its PreDriveToPoseHook precedes the engine's driveToPose), so palette[0]
    // holds the REAL hierarchyGain (0.6 under PLANCK). The weight multiplies hierarchyGain,
    // which is a slerp/lerp FRACTION — w*hg > 1 extrapolates PAST the target. Cap w at 1/hg.
    const float hg = *reinterpret_cast<const float*>(rc->palette.data);   // hierarchyGain @ +0
    if (hg > 0.01f && hg < 1.5f) {
        const float wmax = 1.0f / hg;
        int clamped = 0;
        for (int i = 0; i < t.n; ++i)
            if (t.w[i] > wmax) { t.w[i] = wmax; ++clamped; }
        if (clamped && RdSay(t.id, kRdClamped))
            logger::info("REDRIVE {:08X} clamped {} weight(s) to {:.3f} (= 1/hierarchyGain {:.3f}) "
                         "-- higher would extrapolate the drive target past the pose",
                         t.id, clamped, wmax, hg);
    }

    t.saved = rc->boneWeights;

    // ★ MULTIPLY INTO THE ENGINE'S OWN WEIGHTS, never replace them (2026-08-28, from the
    // "prev=non-null(!)" receipt). The driver sets its own per-bone array on the controller
    // before this call -- likely the behavior graph's ragdoll blend weights. Replacing the
    // pointer flattened whatever the engine put there on every bone we were NOT dialling.
    // Composing keeps engine semantics exact where our knob is 1.0: w = engineW * knob.
    if (t.saved) {
        for (int i = 0; i < t.n; ++i) t.w[i] *= t.saved[i];
    }
    rc->boneWeights = t.w;
    t.applied = true;
    if (RdSay(t.id, kRdApplied)) {
        char dump[360]; int off2 = 0;
        const int show = t.n < 18 ? t.n : 18;
        for (int k = 0; k < show && off2 < (int)sizeof(dump) - 16; ++k)
            off2 += std::snprintf(dump + off2, sizeof(dump) - off2, "%.2f ",
                                  t.saved ? t.saved[k] : 1.f);
        logger::info("REDRIVE {:08X} boneWeights SET (composed): n={} hierarchyGain={:.3f} "
                     "engine's own weights were [{}] -- ours multiply into them",
                     t.id, t.n, hg, dump);
    }
}

void ReDriveInnerRestore(void* controller)
{
    auto& t = s_rdW;
    if (t.applied && controller)
        reinterpret_cast<HkaRbCtlMirror*>(controller)->boneWeights = t.saved;
    t.applied = false;
    t.armed   = false;                         // consumed: one arm drives exactly one call
}

// Leak guard: the outer hook calls this after its chained call returns. If PLANCK's
// DriveToPoseHook early-returned (dead actor, no ragdoll entry), the inner site never ran and
// the arm would otherwise survive into the NEXT actor's drive on this thread.
void ReDriveDisarm()
{
    s_rdW.armed   = false;
    s_rdW.applied = false;
}

int PassengerInnerBegin(void* controller)
{
    auto& p = t_pg;
    if (!p.id) return 0;
    p.inner = true;
    const auto* rc = reinterpret_cast<const HkaRbCtlMirror*>(controller);
    if (rc && rc->palette.size >= 1 && rc->palette.data) {
        p.hg   = *reinterpret_cast<const float*>(rc->palette.data);
        p.hgOk = std::isfinite(p.hg);
    }
    if (p.hands <= 0) return 0;
    p.skHeel = t_heelDriveBias != 0.f;
    if (p.hands >= 2) {
        p.skReDrive  = s_rdW.armed;
        p.skConf     = t_conf.armed;
        t_conf.armed = false;
        t_conf.dump  = false;
    }
    return p.hands;
}

void PassengerDriveDone()
{
    const PgDriveTls d = t_pg;
    t_pg               = PgDriveTls{};
    if (!d.id || !d.inner) return;
    const float                 hg = std::bit_cast<float>(s_pgHgBits.load(std::memory_order_relaxed));
    std::lock_guard<std::mutex> lk(s_pgMx);
    auto it = s_pgSh.find(d.id);
    if (it == s_pgSh.end()) return;
    PgShared& sh = it->second;
    if (d.hgOk && hg != 0.f && d.hg == hg) {
        ++sh.inPlanck;
        ++sh.epPlanck;
    } else {
        ++sh.inOther;
        ++sh.epOther;
        if (d.hgOk) {
            if (!sh.otherSeen || d.hg < sh.otherMin) sh.otherMin = d.hg;
            if (!sh.otherSeen || d.hg > sh.otherMax) sh.otherMax = d.hg;
            sh.otherSeen = true;
        }
    }
    if (d.hands >= 1 && d.hands <= 2) {
        ++sh.k5N[d.hands];
        if (d.skHeel) ++sh.k5Heel[d.hands];
        if (d.skReDrive) ++sh.k5ReDrive[d.hands];
        if (d.skConf) ++sh.k5Conf[d.hands];
    }
}

    void ApplyPoseConform(void* poseLocalSpace, const RE::hkQsTransform* worldFromModel)
    {
        if (!t_conf.armed) return;
        t_conf.armed = false;
        if (!poseLocalSpace) return;
        const std::uint64_t q0 = ConfQpc();
        auto* pose = reinterpret_cast<RE::hkQsTransform*>(poseLocalSpace);
        const float k = (t_conf.k > 1e-6f) ? t_conf.k : 1.f;

        const bool doDump = t_conf.dump;
        t_conf.dump = false;
        if (doDump) {
            float wfmS = 1.f;
            if (worldFromModel) {
                alignas(16) float s4[4];
                _mm_store_ps(s4, worldFromModel->scale.quad);
                wfmS = s4[0];
            }
            logger::info("PCONF DUMP {:08X}: n={} scale(track)={:.4f} scale(innerWFM)={:.4f} k={:.6f} write={} ro={} "
                         "(GAME u, ragdoll parent-local; in=incoming drive pose, xp=XP32 chain - ro=true: node x aFromB in the "
                         "parent body frame, the RT-family fix; d=xp-in)",
                         t_conf.formId, t_conf.n, t_conf.scale, wfmS, k, t_conf.write, t_conf.ro);
            for (int i = 0; i < t_conf.n; ++i) {
                alignas(16) float in4[4];
                _mm_store_ps(in4, pose[i].translation.quad);
                const float ix = in4[0] / k, iy = in4[1] / k, iz = in4[2] / k;
                const float dx = t_conf.t[i][0] - ix, dy = t_conf.t[i][1] - iy, dz = t_conf.t[i][2] - iz;
                const char* tag = t_conf.flags[i] == 1 ? " ROOT(skip)"
                                : t_conf.flags[i] == 2 ? " UNRESOLVED(skip)" : "";
                logger::info("PCONF DUMP {:08X} [{:2}] {:<22} <- {:<22} in=[{:8.3f} {:8.3f} {:8.3f}] "
                             "xp=[{:8.3f} {:8.3f} {:8.3f}] d=[{:7.3f} {:7.3f} {:7.3f}] |d|={:.3f}{}",
                             t_conf.formId, i, t_conf.name[i], t_conf.parentName[i], ix, iy, iz,
                             t_conf.t[i][0], t_conf.t[i][1], t_conf.t[i][2], dx, dy, dz,
                             std::sqrt(dx * dx + dy * dy + dz * dz), tag);
            }
        }

        if (t_conf.write) {
            for (int i = 0; i < t_conf.n; ++i) {
                if (t_conf.flags[i] == 2) continue;                 // unresolved: animation-owned
                if (t_conf.flags[i] == 1) {
                    // ── ROOT (poseConformRoot v2): apply a CONSTANT model-space delta, captured
                    // once per ragdoll build. NEVER target the live node here — PLANCK writes the
                    // driven ragdoll back into the nodes, so a live target integrates to orbit
                    // (the 2026-07-12 sky-launch). Capture fire: delta = XP32-implied target minus
                    // the incoming animation root, sanity-capped; then it is bind-vs-bind constant.
                    if (t_conf.rootMode == 0) continue;
                    alignas(16) float in4[4];
                    _mm_store_ps(in4, pose[i].translation.quad);
                    if (t_conf.rootMode == 1) {
                        float d[3] = { t_conf.t[i][0] - in4[0] / k,
                                       t_conf.t[i][1] - in4[1] / k,
                                       t_conf.t[i][2] - in4[2] / k };

                        d[2] -= t_conf.rootHeelU;
                        const float m2 = d[0]*d[0] + d[1]*d[1] + d[2]*d[2];
                        if (m2 > 100.f) continue;                   // >10u = bad frame; retry next fire
                        if (t_conf.rootCache) {
                            t_conf.rootCache->rootDelta[0] = d[0];
                            t_conf.rootCache->rootDelta[1] = d[1];
                            t_conf.rootCache->rootDelta[2] = d[2];
                            t_conf.rootCache->rootDeltaValid = true;
                        }
                        t_conf.rootDelta[0] = d[0]; t_conf.rootDelta[1] = d[1]; t_conf.rootDelta[2] = d[2];
                    }
                    in4[0] += t_conf.rootDelta[0] * k;
                    in4[1] += t_conf.rootDelta[1] * k;
                    in4[2] += t_conf.rootDelta[2] * k;
                    pose[i].translation.quad = _mm_load_ps(in4);
                    continue;
                }
                alignas(16) float v[4];
                _mm_store_ps(v, pose[i].translation.quad);   // preserve w
                v[0] = t_conf.t[i][0] * k;
                v[1] = t_conf.t[i][1] * k;
                v[2] = t_conf.t[i][2] * k;
                pose[i].translation.quad = _mm_load_ps(v);
            }
        }

        // FK-WORLD dump (2026-07-10): forward-kinematics of the FINAL drive pose (anim rotations +
        // conformed translations) through the ragdoll parentIndices, composed with worldFromModel —
        // the drive's actual world-space command per bone — vs the live XP32 node world (cached at
        // prep). The discriminator: arms off HERE = the drive itself commands the offset; ~0 here
        // with the arm visibly off = the constraint side (shoulder anchor) owns the displacement.
        if (doDump && t_conf.haveFk) {
            if (!worldFromModel) {
                logger::info("PCONF FKW {:08X}: skipped (no worldFromModel param)", t_conf.formId);
            } else {
                RE::NiMatrix3 mR[kConfMaxBones];
                RE::NiPoint3  mt[kConfMaxBones];
                const RE::NiMatrix3 Rw = MatrixFromQuat(worldFromModel->rotation);
                const RE::NiPoint3  tw = GetTranslation(*worldFromModel);
                alignas(16) float ws4[4];
                _mm_store_ps(ws4, worldFromModel->scale.quad);
                const float ws     = (ws4[0] > 0.01f && ws4[0] < 100.f) ? ws4[0] : 1.f;
                const float toGame = 1.f / kConfHavokScale;
                logger::info("PCONF FKW {:08X}: drive world command vs XP32 node world (GAME u; wfmScale={:.4f})",
                             t_conf.formId, ws);
                for (int i = 0; i < t_conf.n; ++i) {
                    const RE::NiMatrix3 Ri = MatrixFromQuat(pose[i].rotation);
                    alignas(16) float t4[4];
                    _mm_store_ps(t4, pose[i].translation.quad);
                    const RE::NiPoint3 ti{ t4[0], t4[1], t4[2] };
                    const int p = t_conf.par[i];
                    if (p >= 0 && p < i) { mR[i] = Mat3Mul(mR[p], Ri); mt[i] = mt[p] + mR[p] * ti; }
                    else                 { mR[i] = Ri; mt[i] = ti; }   // root (or out-of-order guard)
                    const RE::NiPoint3 fkH = tw + (Rw * mt[i]) * ws;
                    const float fx = fkH.x * toGame, fy = fkH.y * toGame, fz = fkH.z * toGame;
                    const float dx = fx - t_conf.nodeW[i][0], dy = fy - t_conf.nodeW[i][1],
                                dz = fz - t_conf.nodeW[i][2];
                    logger::info("PCONF FKW {:08X} [{:2}] {:<22} fkW=[{:8.2f} {:8.2f} {:8.2f}] "
                                 "boneW=[{:8.2f} {:8.2f} {:8.2f}] d=[{:6.2f} {:6.2f} {:6.2f}] |d|={:.2f}{}",
                                 t_conf.formId, i, t_conf.name[i], fx, fy, fz,
                                 t_conf.nodeW[i][0], t_conf.nodeW[i][1], t_conf.nodeW[i][2],
                                 dx, dy, dz, std::sqrt(dx * dx + dy * dy + dz * dz),
                                 t_conf.flags[i] == 1 ? " ROOT" : (t_conf.flags[i] == 2 ? " UNRESOLVED" : ""));
                }
            }
        }
        // ═══ PUSH SENSE v5 (2026-08-29): body vs THE ANIMATION'S INTENT ═══════════════════
        // The pose in hand here is the drive's true target — the animation the actor is
        // SUPPOSED to be in (PLANCK injects its clean BSLookAtModifier capture into this very
        // pose; conform translations are our corrected intent). FK it to world exactly as the
        // FKW dump does, subtract from the live body, correct by the rest-latched bone-local
        // offset: what remains is how far the player's push made physics lose. ~18 mat-muls.
        if (t_conf.senseArmed && t_conf.haveFk && worldFromModel) {
            RE::NiMatrix3 sR[kConfMaxBones];
            RE::NiPoint3  st[kConfMaxBones];
            const RE::NiMatrix3 Rw2 = MatrixFromQuat(worldFromModel->rotation);
            const RE::NiPoint3  tw2 = GetTranslation(*worldFromModel);
            alignas(16) float ws5[4];
            _mm_store_ps(ws5, worldFromModel->scale.quad);
            const float ws2     = (ws5[0] > 0.01f && ws5[0] < 100.f) ? ws5[0] : 1.f;
            const float toGame2 = 1.f / kConfHavokScale;
            for (int i = 0; i < t_conf.n; ++i) {
                const RE::NiMatrix3 Ri = MatrixFromQuat(pose[i].rotation);
                alignas(16) float t5[4];
                _mm_store_ps(t5, pose[i].translation.quad);
                const RE::NiPoint3 ti{ t5[0], t5[1], t5[2] };
                const int pp = t_conf.par[i];
                if (pp >= 0 && pp < i) { sR[i] = Mat3Mul(sR[pp], Ri); st[i] = st[pp] + sR[pp] * ti; }
                else                   { sR[i] = Ri; st[i] = ti; }
            }
            // ★★ v9.0 BODY SELF-MOTION — THE REFERENCE-FREE INSTRUMENT (2026-08-30).
            // Every other number in this file is measured against MY animation reference, so if
            // that reference is wrong my probe measures my own error (the ledger's healthy figure
            // is 0.21u mean joint-vs-node; I am reporting 1-6u, which is itself suspicious).
            // This measures nothing but the BODY: how far each rigid body actually TRAVELS,
            // frame to frame, summed over a second. A still NPC's bodies should travel almost
            // nothing. If the path length is large while she stands, the bodies are genuinely
            // vibrating - proof of the shiver that owes nothing to my math.
            if (ObjectHold::PushStepIdleProbe() != 0.f) {
                struct BodyJit { std::uint32_t id = 0; float prev[kSenseN][3] = {};
                                 bool have[kSenseN] = {}; float path[kSenseN] = {};
                                 float maxStep[kSenseN] = {}; int n = 0; float lastLogS = -1e9f;
                                 // v9.1: the window's START position - path/net separates a
                                 // VIBRATION (huge path, no net travel) from real motion.
                                 float start[kSenseN][3] = {}; bool haveStart[kSenseN] = {}; };
                static BodyJit bj;
                if (bj.id != t_conf.formId) { bj = BodyJit{}; bj.id = t_conf.formId; }
                for (int s9 = 0; s9 < kSenseN; ++s9) {
                    if (!t_conf.senseBodyValid[s9]) continue;
                    const float* b = t_conf.senseBody[s9];
                    if (bj.have[s9]) {
                        const float dx = b[0] - bj.prev[s9][0], dy = b[1] - bj.prev[s9][1],
                                    dz = b[2] - bj.prev[s9][2];
                        const float step = std::sqrt(dx * dx + dy * dy + dz * dz);
                        bj.path[s9] += step;
                        if (step > bj.maxStep[s9]) bj.maxStep[s9] = step;
                    }
                    bj.prev[s9][0] = b[0]; bj.prev[s9][1] = b[1]; bj.prev[s9][2] = b[2];
                    bj.have[s9] = true;
                    if (!bj.haveStart[s9]) {
                        bj.start[s9][0] = b[0]; bj.start[s9][1] = b[1]; bj.start[s9][2] = b[2];
                        bj.haveStart[s9] = true;
                    }
                }
                ++bj.n;
                const float nowP = ArmNowSeconds();
                if (nowP - bj.lastLogS > 1.f) {
                    bj.lastLogS = nowP;
                    char bbuf[224]; bbuf[0] = 0;
                    for (int s9 = 0; s9 < kSenseN; ++s9) {
                        const std::size_t len = std::strlen(bbuf);
                        float net = 0.f;
                        if (bj.haveStart[s9] && bj.have[s9]) {
                            const float nx = bj.prev[s9][0] - bj.start[s9][0];
                            const float ny = bj.prev[s9][1] - bj.start[s9][1];
                            const float nz = bj.prev[s9][2] - bj.start[s9][2];
                            net = std::sqrt(nx * nx + ny * ny + nz * nz);
                        }
                        // ratio = path / net. ~1 means she genuinely travelled; >>1 means the
                        // body went nowhere while shaking - a VIBRATION, measured.
                        const float ratio = net > 0.05f ? bj.path[s9] / net : 999.f;
                        std::snprintf(bbuf + len, sizeof bbuf - len, "%ss%d:%.1f/%.2f/x%.0f",
                                      s9 ? " " : "", kSenseSlot[s9], bj.path[s9], net, ratio);
                        bj.path[s9] = 0.f; bj.maxStep[s9] = 0.f; bj.haveStart[s9] = false;
                    }
                    logger::info("BODYJITTER {:08X} {} drives, per bone path/net/ratio [{}] "
                                 "(ratio ~1 = real travel; >>1 = vibrating in place)",
                                 t_conf.formId, bj.n, bbuf);
                    bj.n = 0;
                }
            }

            if (t_conf.armOn) {
                struct ArmAcc {
                    std::uint32_t id = 0; int n = 0; float lastLogS = -1e9f;
                    float prev[3][4][3] = {}; float start[3][4][3] = {};
                    bool  have[3][4] = {};    bool  haveStart[3][4] = {};
                    float path[3][4] = {};    float maxStep[3][4] = {};
                    float gapSum[3] = {};     float gapMax[3] = {}; int gapN[3] = {};
                    float glSum[3][3] = {};   int glN[3] = {};
                };
                static ArmAcc aa;
                if (aa.id != t_conf.formId) { aa = ArmAcc{}; aa.id = t_conf.formId; }
                for (int ai = 0; ai < 3; ++ai) {
                    const int bi = t_conf.armBone[ai];
                    float ch[4][3]; bool ok[4] = { false, false, false, false };
                    if (t_conf.armNodeOk[ai]) { for (int k2 = 0; k2 < 3; ++k2) ch[0][k2] = t_conf.armNodeW[ai][k2]; ok[0] = true; }
                    if (t_conf.armBodyOk[ai]) { for (int k2 = 0; k2 < 3; ++k2) ch[1][k2] = t_conf.armBodyW[ai][k2]; ok[1] = true; }
                    if (bi >= 0 && bi < t_conf.n) {
                        alignas(16) float in4[4];
                        _mm_store_ps(in4, pose[bi].translation.quad);
                        ch[2][0] = in4[0] / k; ch[2][1] = in4[1] / k; ch[2][2] = in4[2] / k; ok[2] = true;
                        ch[3][0] = t_conf.t[bi][0]; ch[3][1] = t_conf.t[bi][1]; ch[3][2] = t_conf.t[bi][2]; ok[3] = true;
                    }
                    for (int cix = 0; cix < 4; ++cix) {
                        if (!ok[cix]) continue;
                        if (aa.have[ai][cix]) {
                            const float dx = ch[cix][0] - aa.prev[ai][cix][0];
                            const float dy = ch[cix][1] - aa.prev[ai][cix][1];
                            const float dz = ch[cix][2] - aa.prev[ai][cix][2];
                            const float st = std::sqrt(dx * dx + dy * dy + dz * dz);
                            aa.path[ai][cix] += st;
                            if (st > aa.maxStep[ai][cix]) aa.maxStep[ai][cix] = st;
                        }
                        for (int k2 = 0; k2 < 3; ++k2) aa.prev[ai][cix][k2] = ch[cix][k2];
                        aa.have[ai][cix] = true;
                        if (!aa.haveStart[ai][cix]) {
                            for (int k2 = 0; k2 < 3; ++k2) aa.start[ai][cix][k2] = ch[cix][k2];
                            aa.haveStart[ai][cix] = true;
                        }
                    }
                    if (ok[0] && ok[1]) {                       // node-vs-body separation
                        const float gx = ch[0][0] - ch[1][0], gy = ch[0][1] - ch[1][1], gz = ch[0][2] - ch[1][2];
                        const float g = std::sqrt(gx * gx + gy * gy + gz * gz);
                        aa.gapSum[ai] += g; ++aa.gapN[ai];
                        if (g > aa.gapMax[ai]) aa.gapMax[ai] = g;
                    }
                    if (t_conf.armGlOk[ai]) {
                        for (int k2 = 0; k2 < 3; ++k2) aa.glSum[ai][k2] += t_conf.armGL[ai][k2];
                        ++aa.glN[ai];
                    }
                }
                ++aa.n;
                const float nowA = ArmNowSeconds();
                if (nowA - aa.lastLogS > 1.f) {
                    aa.lastLogS = nowA;
                    static const char* kTag[3]  = { "RUar", "RLar", "RHnd" };
                    static const char* kChan[4] = { "node", "body", "anim", "xp" };
                    for (int ai = 0; ai < 3; ++ai) {
                        char buf[288]; buf[0] = 0;
                        for (int cix = 0; cix < 4; ++cix) {
                            float net = 0.f;
                            if (aa.haveStart[ai][cix] && aa.have[ai][cix]) {
                                const float nx = aa.prev[ai][cix][0] - aa.start[ai][cix][0];
                                const float ny = aa.prev[ai][cix][1] - aa.start[ai][cix][1];
                                const float nz = aa.prev[ai][cix][2] - aa.start[ai][cix][2];
                                net = std::sqrt(nx * nx + ny * ny + nz * nz);
                            }
                            const float ratio = net > 0.05f ? aa.path[ai][cix] / net : 999.f;
                            const std::size_t len = std::strlen(buf);
                            std::snprintf(buf + len, sizeof buf - len, "%s%s:%.2f/%.2f/x%.0f(max%.3f)",
                                          cix ? " " : "", kChan[cix], aa.path[ai][cix], net, ratio,
                                          aa.maxStep[ai][cix]);
                            aa.path[ai][cix] = 0.f; aa.maxStep[ai][cix] = 0.f; aa.haveStart[ai][cix] = false;
                        }
                        const float gm = aa.gapN[ai] ? aa.gapSum[ai] / aa.gapN[ai] : -1.f;
                        const float gi = aa.glN[ai] ? 1.f / static_cast<float>(aa.glN[ai]) : 0.f;
                        logger::info("ARMPROBE {:08X} {} {} drives [{}] node-vs-body gap mean {:.2f}u max {:.2f}u "
                                     "| scale {:.4f} ro {} |a|*scale {:.2f}u gapBone mean [{:.2f} {:.2f} {:.2f}] a [{:.2f} {:.2f} {:.2f}] "
                                     "(path/net/ratio/maxstep, game u; ratio>>1 = vibrating in place; gapBone = body - node in "
                                     "the bone's own frame / scale, a = her mapper aFromB, -1 = none; ro 1 = the RT-family "
                                     "conform fix: the gap mean reads |a|*scale and gapBone reads a in every pose)",
                                     t_conf.formId, kTag[ai], aa.n, buf, gm, aa.gapMax[ai],
                                     t_conf.scale, t_conf.ro ? 1 : 0,
                                     t_conf.armA[ai] >= 0.f ? t_conf.armA[ai] * t_conf.scale : -1.f,
                                     aa.glSum[ai][0] * gi, aa.glSum[ai][1] * gi, aa.glSum[ai][2] * gi,
                                     t_conf.armAT[ai][0], t_conf.armAT[ai][1], t_conf.armAT[ai][2]);
                        aa.gapSum[ai] = 0.f; aa.gapMax[ai] = 0.f; aa.gapN[ai] = 0;
                        aa.glSum[ai][0] = aa.glSum[ai][1] = aa.glSum[ai][2] = 0.f; aa.glN[ai] = 0;
                    }
                    aa.n = 0;
                }
            }

            if (t_conf.legOn) {
                struct LegAcc {
                    std::uint32_t id = 0; int n = 0; float lastLogS = -1e9f;
                    float prev[4][4][3] = {}; float start[4][4][3] = {};
                    bool  have[4][4] = {};    bool  haveStart[4][4] = {};
                    float path[4][4] = {};    float maxStep[4][4] = {};
                    float qPrev[4][4] = {};   float qStart[4][4] = {};
                    bool  qHave[4] = {};      bool  qHaveStart[4] = {};
                    float qPath[4] = {};      float qMaxStep[4] = {};
                    float gapSum[4] = {};     float gapMax[4] = {}; int gapN[4] = {};
                    float glSum[4][3] = {};   int glN[4] = {};
                };
                static LegAcc la;
                if (la.id != t_conf.formId) { la = LegAcc{}; la.id = t_conf.formId; }
                for (int li = 0; li < 4; ++li) {
                    const int bi = t_conf.legBone[li];
                    float ch[4][3]; bool ok[4] = { false, false, false, false };
                    if (t_conf.legNodeOk[li]) { for (int k2 = 0; k2 < 3; ++k2) ch[0][k2] = t_conf.legNodeW[li][k2]; ok[0] = true; }
                    if (t_conf.legBodyOk[li]) { for (int k2 = 0; k2 < 3; ++k2) ch[1][k2] = t_conf.legBodyW[li][k2]; ok[1] = true; }
                    if (bi >= 0 && bi < t_conf.n) {
                        alignas(16) float in4[4];
                        _mm_store_ps(in4, pose[bi].translation.quad);
                        ch[2][0] = in4[0] / k; ch[2][1] = in4[1] / k; ch[2][2] = in4[2] / k; ok[2] = true;
                        ch[3][0] = t_conf.t[bi][0]; ch[3][1] = t_conf.t[bi][1]; ch[3][2] = t_conf.t[bi][2]; ok[3] = true;
                        // ── the rotation channel: the drive target's OWN angular path ──
                        // q and -q are the same rotation, so the dot product is taken absolute
                        // before the arc-cos - without that a sign flip reads as a 180 deg jump
                        // and one flip would swamp a whole second of real motion.
                        alignas(16) float q4[4];
                        _mm_store_ps(q4, pose[bi].rotation.vec.quad);
                        if (la.qHave[li]) {
                            float d = q4[0] * la.qPrev[li][0] + q4[1] * la.qPrev[li][1] +
                                      q4[2] * la.qPrev[li][2] + q4[3] * la.qPrev[li][3];
                            if (d < 0.f) d = -d;
                            if (d > 1.f) d = 1.f;
                            const float st = 2.f * std::acos(d) * 57.29578f;   // degrees
                            la.qPath[li] += st;
                            if (st > la.qMaxStep[li]) la.qMaxStep[li] = st;
                        }
                        for (int k2 = 0; k2 < 4; ++k2) la.qPrev[li][k2] = q4[k2];
                        la.qHave[li] = true;
                        if (!la.qHaveStart[li]) {
                            for (int k2 = 0; k2 < 4; ++k2) la.qStart[li][k2] = q4[k2];
                            la.qHaveStart[li] = true;
                        }
                    }
                    for (int cix = 0; cix < 4; ++cix) {
                        if (!ok[cix]) continue;
                        if (la.have[li][cix]) {
                            const float dx = ch[cix][0] - la.prev[li][cix][0];
                            const float dy = ch[cix][1] - la.prev[li][cix][1];
                            const float dz = ch[cix][2] - la.prev[li][cix][2];
                            const float st = std::sqrt(dx * dx + dy * dy + dz * dz);
                            la.path[li][cix] += st;
                            if (st > la.maxStep[li][cix]) la.maxStep[li][cix] = st;
                        }
                        for (int k2 = 0; k2 < 3; ++k2) la.prev[li][cix][k2] = ch[cix][k2];
                        la.have[li][cix] = true;
                        if (!la.haveStart[li][cix]) {
                            for (int k2 = 0; k2 < 3; ++k2) la.start[li][cix][k2] = ch[cix][k2];
                            la.haveStart[li][cix] = true;
                        }
                    }
                    if (ok[0] && ok[1]) {                       // node-vs-body separation
                        const float gx = ch[0][0] - ch[1][0], gy = ch[0][1] - ch[1][1], gz = ch[0][2] - ch[1][2];
                        const float g = std::sqrt(gx * gx + gy * gy + gz * gz);
                        la.gapSum[li] += g; ++la.gapN[li];
                        if (g > la.gapMax[li]) la.gapMax[li] = g;
                    }
                    if (t_conf.legGlOk[li]) {
                        for (int k2 = 0; k2 < 3; ++k2) la.glSum[li][k2] += t_conf.legGL[li][k2];
                        ++la.glN[li];
                    }
                }
                ++la.n;
                const float nowL = ArmNowSeconds();
                if (nowL - la.lastLogS > 1.f) {
                    la.lastLogS = nowL;
                    static const char* kLTag[4] = { "RThg", "RClf", "Rft ", "Lft " };
                    static const char* kChanL[4] = { "node", "body", "anim", "xp" };
                    for (int li = 0; li < 4; ++li) {
                        char buf[288]; buf[0] = 0;
                        for (int cix = 0; cix < 4; ++cix) {
                            float net = 0.f;
                            if (la.haveStart[li][cix] && la.have[li][cix]) {
                                const float nx = la.prev[li][cix][0] - la.start[li][cix][0];
                                const float ny = la.prev[li][cix][1] - la.start[li][cix][1];
                                const float nz = la.prev[li][cix][2] - la.start[li][cix][2];
                                net = std::sqrt(nx * nx + ny * ny + nz * nz);
                            }
                            const float ratio = net > 0.05f ? la.path[li][cix] / net : 999.f;
                            const std::size_t len = std::strlen(buf);
                            std::snprintf(buf + len, sizeof buf - len, "%s%s:%.2f/%.2f/x%.0f(max%.3f)",
                                          cix ? " " : "", kChanL[cix], la.path[li][cix], net, ratio,
                                          la.maxStep[li][cix]);
                            la.path[li][cix] = 0.f; la.maxStep[li][cix] = 0.f; la.haveStart[li][cix] = false;
                        }
                        // net ANGLE start->end, same absolute-dot rule as the per-step measure
                        float qnet = 0.f;
                        if (la.qHaveStart[li] && la.qHave[li]) {
                            float d = la.qPrev[li][0] * la.qStart[li][0] + la.qPrev[li][1] * la.qStart[li][1] +
                                      la.qPrev[li][2] * la.qStart[li][2] + la.qPrev[li][3] * la.qStart[li][3];
                            if (d < 0.f) d = -d;
                            if (d > 1.f) d = 1.f;
                            qnet = 2.f * std::acos(d) * 57.29578f;
                        }
                        const float qratio = qnet > 0.05f ? la.qPath[li] / qnet : 999.f;
                        const float gm = la.gapN[li] ? la.gapSum[li] / la.gapN[li] : -1.f;
                        const float gi = la.glN[li] ? 1.f / static_cast<float>(la.glN[li]) : 0.f;
                        logger::info("LEGPROBE {:08X} {} {} drives [{}] arot {:.1f}/{:.1f}deg x{:.0f}(max{:.2f}deg) "
                                     "node-vs-body gap mean {:.2f}u max {:.2f}u "
                                     "| scale {:.4f} ro {} |a|*scale {:.2f}u gapBone mean [{:.2f} {:.2f} {:.2f}] a [{:.2f} {:.2f} {:.2f}] "
                                     "(path/net/ratio/maxstep, game u; ratio>>1 = vibrating in place; "
                                     "arot = the DRIVE TARGET's own rotation - big path + small net there = the ANIMATION is the thing shaking; "
                                     "gapBone = body - node in the bone's own frame / scale, a = her mapper aFromB, -1 = none; ro 1 = the "
                                     "RT-family conform fix: the gap mean reads |a|*scale and gapBone reads a in every pose)",
                                     t_conf.formId, kLTag[li], la.n, buf, la.qPath[li], qnet, qratio,
                                     la.qMaxStep[li], gm, la.gapMax[li],
                                     t_conf.scale, t_conf.ro ? 1 : 0,
                                     t_conf.legA[li] >= 0.f ? t_conf.legA[li] * t_conf.scale : -1.f,
                                     la.glSum[li][0] * gi, la.glSum[li][1] * gi, la.glSum[li][2] * gi,
                                     t_conf.legAT[li][0], t_conf.legAT[li][1], t_conf.legAT[li][2]);
                        la.qPath[li] = 0.f; la.qMaxStep[li] = 0.f; la.qHaveStart[li] = false;
                        la.gapSum[li] = 0.f; la.gapMax[li] = 0.f; la.gapN[li] = 0;
                        la.glSum[li][0] = la.glSum[li][1] = la.glSum[li][2] = 0.f; la.glN[li] = 0;
                    }
                    la.n = 0;
                }
            }
            // Player proximity (attribution for the CALIBRATION only — a latch must never
            // absorb a push). Probe set is PPB's own snapshot; safe from any thread.
            // 15, not 14: the player HEAD BOX probe is appended LAST by CopyProbes, so a
            // 14-slot buffer silently drops it — and this is the rest-latch's "is the player
            // near this bone" test. Dropping the head here would let the baseline absorb a
            // head push as if it were her own idle lag, which is precisely the class of bug
            // v8.8 was built to eliminate ("a latch must never absorb a push").
            // v11: 16, not 15 â the MOUTH probe is appended LAST by CopyProbes (after the head); a 15-slot
            // buffer silently dropped it, so a mouth-only contact could never freeze the baseline.
            PpbApi::ProbeView pv[16];
            const int np = PpbApi::CopyProbes(pv, 16);
            // ★ v11 STAND-DOWN (user, 2026-09-07). While ANY reaction plays â ours (PushStep stamps
            // SenseStandDown when it queues a stagger/ragdoll) or the engine's (knock state ≠ normal, which
            // also covers the Ragdoll→GetUp window) â the gap is servo lag on a fast animation, not a push.
            // PUSHTRIAD 11:31:54: node<->intent climbed to 14.03 u with the player doing nothing, and pub hit
            // 24.1 u, above the ragdoll bar, from the stagger we had just fired. Publish ZERO, learn nothing.
            const float nowSense = ArmNowSeconds();
            bool reacting = t_conf.knocked;
            if (!reacting) {
                std::scoped_lock lkg(s_senseGapMx);
                if (auto it = s_senseStandDown.find(t_conf.formId); it != s_senseStandDown.end()) {
                    if ((double)nowSense < it->second) reacting = true;
                    else s_senseStandDown.erase(it);
                }
            }
            for (int s5 = 0; s5 < kSenseN; ++s5) {
                const int bi = t_conf.senseBone[s5];
                if (bi < 0 || bi >= t_conf.n) continue;
                const RE::NiPoint3 fkH = tw2 + (Rw2 * st[bi]) * ws2;
                const RE::NiPoint3 fkW{ fkH.x * toGame2, fkH.y * toGame2, fkH.z * toGame2 };

                const float nx = t_conf.nodeW[bi][0], ny = t_conf.nodeW[bi][1], nz = t_conf.nodeW[bi][2];
                if (nx == 0.f && ny == 0.f && nz == 0.f) continue;             // node not read this prep
                const RE::NiPoint3 gap{ nx - fkW.x, ny - fkW.y, nz - fkW.z };
                bool playerNear = false;
                for (int k5 = 0; k5 < np; ++k5) {
                    const float ddx = pv[k5].p[0] - nx, ddy = pv[k5].p[1] - ny, ddz = pv[k5].p[2] - nz;
                    if (ddx * ddx + ddy * ddy + ddz * ddz < 20.f * 20.f) { playerNear = true; break; }
                }
                const std::uint64_t key = (std::uint64_t(t_conf.formId) << 8) | (unsigned)kSenseSlot[s5];
                auto& cal = s_senseCal[key];
                if (playerNear || reacting) cal.lastBusyS = nowSense;
                // ★ v11 THE BASELINE FREEZE (PUSHTRIAD 11:31:42: pub 0.54 u on a 20 u bend; 11:31:54: pub 10.0 u
                // with her standing at rest). The old rule froze on "a probe within 20 u of the BODY" — a hard
                // push drives the body AWAY from a stationary hand, the freeze released mid-bend, the EMA ate the
                // push as idle lag and then subtracted it as a phantom. A baseline that models idle lag may only
                // learn from something that LOOKS like idle lag: gap small, nobody near, nothing reacting, and a
                // hold-off after the last contact so the rebound is not absorbed either.
                const float gxyRaw = std::sqrt(gap.x * gap.x + gap.y * gap.y);
                const bool quiet = !playerNear && !reacting &&
                                   gxyRaw < ObjectHold::PushSenseBaseFreezeU() &&
                                   (nowSense - cal.lastBusyS) > ObjectHold::PushSenseBaseHoldS();
                if (quiet) {
                    if (!cal.haveBase) { cal.bx = gap.x; cal.by = gap.y; cal.bz = gap.z; cal.haveBase = true; }
                    else {
                        const float a = ObjectHold::PushStepBaseAlpha();
                        cal.bx += (gap.x - cal.bx) * a;
                        cal.by += (gap.y - cal.by) * a;
                        cal.bz += (gap.z - cal.bz) * a;
                    }
                }
                const float gx = gap.x - (cal.haveBase ? cal.bx : 0.f);
                const float gy = gap.y - (cal.haveBase ? cal.by : 0.f);
                const float gz = gap.z - (cal.haveBase ? cal.bz : 0.f);
                // ★ v11 Z (PUSHTRIAD 11:31:42: in the 90° bend the chest node went 20 u back and 35 u DOWN; the
                // horizontal-only magnitude discarded the larger half of the bend). The DIRECTION stays horizontal
                // — the walk is horizontal — the MAGNITUDE the bars see is 3-D. pushSenseZ 0 = the old XY magnitude.
                const float magXY = std::sqrt(gx * gx + gy * gy);
                const float mag   = ObjectHold::PushSenseZ() != 0.f ? std::sqrt(gx * gx + gy * gy + gz * gz) : magXY;
                if (t_conf.triad) {
                    const double tnow = (double)nowSense;
                    if (tnow - cal.triadS >= (playerNear ? 0.05 : 1.0)) {
                        cal.triadS = tnow;
                        const bool  bv = t_conf.senseBodyValid[s5];
                        const float bxw = t_conf.senseBody[s5][0], byw = t_conf.senseBody[s5][1];
                        const float bodyRaw  = bv ? std::sqrt((bxw - fkW.x) * (bxw - fkW.x) + (byw - fkW.y) * (byw - fkW.y)) : -1.f;
                        const float nodeBody = bv ? std::sqrt((nx - bxw) * (nx - bxw) + (ny - byw) * (ny - byw)) : -1.f;
                        // v11 13:15 (user: "the body didn't move 10u, it moved 2u"): ABSOLUTE node and intent, relative to
                        // her origin, so "the body was thrown" and "the intent moved under a lagging body" stop looking alike.
                        const float ox = t_conf.originW[0], oy = t_conf.originW[1];
                        logger::info("PUSHTRIAD {:08X} s{:<3} node<->intent xy {:6.2f} z {:+6.2f} | base xy {:5.2f} z {:+5.1f} | PUB {:6.2f} (xy {:5.2f}) | body<->intent raw {:6.2f} node<->body {:5.2f} | node-org ({:+6.1f},{:+6.1f}) intent-org ({:+6.1f},{:+6.1f}) | {}{}",
                                     t_conf.formId, kSenseSlot[s5], gxyRaw, gap.z,
                                     std::sqrt(cal.bx * cal.bx + cal.by * cal.by), cal.bz, reacting ? 0.f : mag, magXY,
                                     bodyRaw, nodeBody, nx - ox, ny - oy, fkW.x - ox, fkW.y - oy, playerNear ? "NEAR" : "idle",
                                     reacting ? " REACTING" : (quiet ? " learning" : ""));
                    }
                }
                std::scoped_lock lkg(s_senseGapMx);
                if (s_senseGap.size() > 512) s_senseGap.clear();
                {   // ★ v12: publish the node IN HER FRAME (origin-relative, de-yawed). Unconditional — the
                    // travel sensor has no reference to be contaminated, so it keeps measuring through a
                    // reaction; PushStep decides what a reaction means.
                    const float ox2 = t_conf.originW[0], oy2 = t_conf.originW[1], oz2 = t_conf.originW[2];
                    const float cy2 = std::cos(-t_conf.yaw), sy2 = std::sin(-t_conf.yaw);
                    const float rx = nx - ox2, ry = ny - oy2, rz = nz - oz2;
                    if (s_senseLocal.size() > 512) s_senseLocal.clear();
                    s_senseLocal[key] = { rx * cy2 - ry * sy2, rx * sy2 + ry * cy2, rz, nowSense };
                }
                // stand-down publishes ZERO (a stale large value would fire the tier the instant the window lapsed)
                // v13: the RAW gap always rides along — the travel sensor needs it even through a reaction
                // stand-down (it does its own zeroing, so a stale baseline cannot mislead it).
                if (reacting) s_senseGap[key] = { 0.f, 0.f, 0.f, nowSense, gap.x, gap.y, gap.z };
                else          s_senseGap[key] = { gx, gy, mag, nowSense, gap.x, gap.y, gap.z };
            }

            if (t_conf.wordWatch) {
                static constexpr int kWordLimbNode[10] = { 6, 7, 8, 9, 10, 11, 13, 14, 16, 17 };
                static constexpr int kWordLimbKey[10]  = { 2, 1, 0, 102, 101, 100, 9, 10, 109, 110 };
                for (int i = 0; i < t_conf.n; ++i) {
                    const char* const nm = t_conf.name[i];
                    int               lk = -1;
                    for (int k = 0; nm && k < 10 && lk < 0; ++k)
                        if (nm == kConfNode18[kWordLimbNode[k]] || std::strcmp(nm, kConfNode18[kWordLimbNode[k]]) == 0) lk = kWordLimbKey[k];
                    if (lk < 0) continue;
                    const float wx = t_conf.nodeW[i][0], wy = t_conf.nodeW[i][1], wz = t_conf.nodeW[i][2];
                    if (wx == 0.f && wy == 0.f && wz == 0.f) continue;             // node not read this prep
                    const RE::NiPoint3 fkL = tw2 + (Rw2 * st[i]) * ws2;
                    const float        rx = wx - fkL.x * toGame2, ry = wy - fkL.y * toGame2, rz = wz - fkL.z * toGame2;
                    if (!std::isfinite(rx) || !std::isfinite(ry) || !std::isfinite(rz)) continue;
                    const std::uint64_t key = (std::uint64_t(t_conf.formId) << 8) | (unsigned)lk;
                    std::scoped_lock    lkg(s_senseGapMx);
                    if (s_senseGap.size() > 512) s_senseGap.clear();
                    s_senseGap[key] = { 0.f, 0.f, 0.f, nowSense, rx, ry, rz };
                }
            }
            // ★ v29 FOOT TRIP CHANNEL: each foot NODE's height above the animation's foot this drive. Unconditional, like
            // the raw gap - PushStep zeroes it at contact and decides what it means. nodeW / st are this drive's data.
            for (int f9 = 0; f9 < 2; ++f9) {
                const int fb = t_conf.footBone[f9];
                if (fb < 0 || fb >= t_conf.n) continue;
                const float fnx = t_conf.nodeW[fb][0], fny = t_conf.nodeW[fb][1], fnz = t_conf.nodeW[fb][2];
                if (fnx == 0.f && fny == 0.f && fnz == 0.f) continue;          // node not read this prep
                const RE::NiPoint3 fkF = tw2 + (Rw2 * st[fb]) * ws2;
                const float animZ = fkF.z * toGame2;
                std::scoped_lock lkf(s_senseGapMx);
                if (s_footGap.size() > 256) s_footGap.clear();
                s_footGap[(std::uint64_t(t_conf.formId) << 1) | (unsigned)f9] = { fnz - animZ, fnz, animZ, nowSense };
            }
        }

        // Fold the (tiny) inner-hook cost into the same sum — one drive's conform = prep + this.
        // fires/max stay prep-owned (prep dominates), so mean stays honest and max stays comparable.
        s_confSumNs.fetch_add((std::uint64_t)((double)(ConfQpc() - q0) * ConfNsPerCount()),
                              std::memory_order_relaxed);
    }

    void GetPoseConformStats(std::uint64_t& fires, std::uint64_t& sumNs, std::uint64_t& maxNs)
    {
        fires = s_confFires.load(std::memory_order_relaxed);
        sumNs = s_confSumNs.load(std::memory_order_relaxed);
        maxNs = s_confMaxNs.load(std::memory_order_relaxed);
    }

    void ResetPoseConformStats()
    {
        s_confFires.store(0, std::memory_order_relaxed);
        s_confSumNs.store(0, std::memory_order_relaxed);
        s_confMaxNs.store(0, std::memory_order_relaxed);
    }

    // PUSH SENSE v5 accessor — consumed by PushStep's 0x5E0885 hook (cross-thread).
    void SenseStandDown(std::uint32_t actorFormId, float seconds)
    {
        // v11 (user, 2026-09-07: "is the stumble itself contaminating the data?" — measured yes: 14 u of
        // node<->intent with no input during a stagger we fired, re-triggering the tier the instant the
        // 1.5 s cooldown expired). PushStep stamps this when it queues ANY reaction; the sense path publishes
        // zero and learns nothing until it lapses. Later of the two if stamped twice.
        std::scoped_lock lk(s_senseGapMx);
        if (s_senseStandDown.size() > 128) s_senseStandDown.clear();
        const double until = (double)ArmNowSeconds() + (double)seconds;
        auto& v = s_senseStandDown[actorFormId];
        if (until > v) v = until;
    }
    bool GetPushSenseGap(std::uint32_t actorFormId, int slot, float minMagU,
                         float& dxOut, float& dyOut, float& magOut)
    {
        const std::uint64_t key = (std::uint64_t(actorFormId) << 8) | (unsigned)slot;
        std::scoped_lock lkg(s_senseGapMx);
        auto it = s_senseGap.find(key);
        if (it == s_senseGap.end()) return false;
        if (ArmNowSeconds() - it->second.tS > 0.25f) return false;   // stale (actor gone / stood down)
        if (it->second.mag < minMagU) return false;
        dxOut = it->second.dx; dyOut = it->second.dy; magOut = it->second.mag;
        return true;
    }

    // ★ v12 TRAVEL SENSOR (see the publish site): the sensed node's position in HER frame.
    bool GetPushNodeLocal(std::uint32_t actorFormId, int slot, float outLocal[3])
    {
        const std::uint64_t key = (std::uint64_t(actorFormId) << 8) | (unsigned)slot;
        std::scoped_lock lkg(s_senseGapMx);
        auto it = s_senseLocal.find(key);
        if (it == s_senseLocal.end()) return false;
        if (ArmNowSeconds() - it->second.tS > 0.25f) return false;   // stale (actor gone / not driven)
        outLocal[0] = it->second.x; outLocal[1] = it->second.y; outLocal[2] = it->second.z;
        return true;
    }

    std::uint8_t PushFurnitureVerdict(RE::Actor* actor)
    {
        if (!actor) return kFurnFree;
        int sit = 0;
        if (auto* st = actor->AsActorState()) sit = static_cast<int>(st->GetSitSleepState());
        if (!ObjectHold::PushStepFurnSitState())   // legacy A/B lever — same answer the tick gives
            return (sit != 0 || static_cast<bool>(actor->GetOccupiedFurniture())) ? kFurnBusy : kFurnFree;
        if (!FurnSitBusy(sit)) return kFurnFree;
        if (ObjectHold::PushStepFurnLean()) {
            std::scoped_lock lk(s_furnVerdictMx);
            if (auto it = s_furnVerdict.find(actor->GetFormID());
                it != s_furnVerdict.end() && it->second.verdict == kFurnLean && ArmNowSeconds() - it->second.tS <= 0.5f)
                return kFurnLean;   // a stale or missing classification fails CLOSED to BUSY
        }
        return kFurnBusy;
    }

    bool        FurnSitStateBusy(int a_sit) { return FurnSitBusy(a_sit); }
    const char* FurnSitStateName(int a_sit) { return FurnSitName(a_sit); }

    std::string LastIdleText(RE::Actor* a_actor)
    {
        auto* proc = a_actor ? a_actor->GetActorRuntimeData().currentProcess : nullptr;
        if (!proc || !proc->middleHigh) return "none";
        const void* raw = static_cast<const void*>(proc->middleHigh->lastIdlePlayed);
        if (!raw) return "none";
        RE::TESIdleForm* found = nullptr;
        if (auto* dh = RE::TESDataHandler::GetSingleton()) {
            for (auto* f : dh->GetFormArray<RE::TESIdleForm>())
                if (f && static_cast<const void*>(f) == raw) {
                    found = f;
                    break;
                }
        }
        if (!found)
            return fmt::format("0x{:X} - not a loaded idle form (@0x280 unverified on VR: not read)", reinterpret_cast<std::uintptr_t>(raw));
        const char* ed = found->GetFormEditorID();
        const char* ev = found->animEventName.c_str();
        const char* fl = found->animFileName.c_str();
        return fmt::format("{:08X} '{}' event '{}' file '{}'", found->GetFormID(), ed ? ed : "", ev ? ev : "", fl ? fl : "");
    }

    std::uint32_t GetWordGaps(std::uint32_t actorFormId, const int* a_keys, int a_n, float (*a_out)[3])
    {
        if (!a_keys || !a_out || a_n <= 0) return 0u;
        std::uint32_t   ok  = 0u;
        const float     now = ArmNowSeconds();
        std::scoped_lock lkg(s_senseGapMx);
        for (int k = 0; k < a_n && k < 32; ++k) {
            auto it = s_senseGap.find((std::uint64_t(actorFormId) << 8) | (unsigned)a_keys[k]);
            if (it == s_senseGap.end() || now - it->second.tS > 0.25f) continue;
            a_out[k][0] = it->second.rx;
            a_out[k][1] = it->second.ry;
            a_out[k][2] = it->second.rz;
            ok |= 1u << k;
        }
        return ok;
    }

    bool GetPushGapRaw(std::uint32_t actorFormId, int slot, float outRaw[3])
    {
        const std::uint64_t key = (std::uint64_t(actorFormId) << 8) | (unsigned)slot;
        std::scoped_lock lkg(s_senseGapMx);
        auto it = s_senseGap.find(key);
        if (it == s_senseGap.end()) return false;
        if (ArmNowSeconds() - it->second.tS > 0.25f) return false;   // stale (actor gone / not driven)
        outRaw[0] = it->second.rx; outRaw[1] = it->second.ry; outRaw[2] = it->second.rz;
        return true;
    }

    // ★ v29 FOOT TRIP CHANNEL (see the publish site): foot NODE Z minus the animation's foot Z, world game units.
    // foot 0 = R, 1 = L. false = not published (not a PPB skeleton, loosened, not driven) or stale (> 0.25 s).
    bool GetFootAnimGap(std::uint32_t actorFormId, int foot, float& gapZ)
    {
        if (foot < 0 || foot > 1) return false;
        std::scoped_lock lkg(s_senseGapMx);
        auto it = s_footGap.find((std::uint64_t(actorFormId) << 1) | (unsigned)foot);
        if (it == s_footGap.end()) return false;
        if (ArmNowSeconds() - it->second.tS > 0.25f) return false;
        gapZ = it->second.rz;
        return true;
    }

    namespace { void PfClearOnLoad(); }
    namespace { void BfClearOnLoad(); }

    void ClearPoseConformCache()
    {
        s_confCache.clear();
        { std::scoped_lock lkg(s_senseGapMx); s_footGap.clear(); }   // v29
        s_senseCal.clear();                       // v5: calibration lives and dies with the cache
        { std::scoped_lock lkg(s_senseGapMx); s_senseLocal.clear(); }   // v12
        { std::scoped_lock lkg(s_senseGapMx); s_senseGap.clear(); }
        s_confDumpArmed = false;
        s_confDumpDone.clear();
        s_kidNoWriteSaid.clear();
        s_furnProbe.clear();                      // 2026-09-12: FormIDs recycle across loads
        { std::scoped_lock lkv(s_furnVerdictMx); s_furnVerdict.clear(); }   // 2026-09-12 furniture verdict cache
        s_furnVerdictLogged.clear();
        {
            std::lock_guard<std::mutex> lkh(s_heelMx);
            s_heelRec.clear();
            s_heelRecN.store(0, std::memory_order_relaxed);
            s_heelDownN.store(0, std::memory_order_relaxed);
            s_heelUsed.clear();
            s_heelUsedN.store(0, std::memory_order_relaxed);
        }
        {
            std::lock_guard<std::mutex> lkd(s_hdMx);
            s_hd.clear();
            s_hdN.store(0, std::memory_order_relaxed);
        }
        TurnMirrorClear();
        PfClearOnLoad();
        BfClearOnLoad();
    }

    bool ConfAFromBOf(std::uint32_t a_actorFormId, const char* a_node, float a_R[9], float a_T[3])
    {
        if (!a_node || !a_R || !a_T) return false;
        const auto it = s_confCache.find(a_actorFormId);
        if (it == s_confCache.end()) return false;
        const ConfCache& c = it->second;
        if (!c.aOk || !c.rtFamily) return false;
        for (int i = 0; i < c.n && i < kConfMaxBones; ++i)
            if (c.node[i] && c.name[i] && std::strcmp(c.name[i], a_node) == 0) {
                for (int k = 0; k < 9; ++k) a_R[k] = c.aR[i][k];
                for (int k = 0; k < 3; ++k) a_T[k] = c.aT[i][k];
                return true;
            }
        return false;
    }

    // The dump window's epoch for out-of-TU diagnostics (PivFix's CLAVDUMP): 0 = window closed,
    // else a counter that changes per poseConformDump edge — "log once per window" key.
    std::uint32_t PoseConformDumpEpoch()
    {
        return s_confDumpArmed ? s_confDumpEpoch : 0;
    }

    // ── STATUE MODE (A-pose spell v3, 2026-07-04) ────────────────────────────
    // Flagged actors get EVERY bone overwritten with the skeleton's reference
    // (bind) pose each frame — the same stance the engine shows when animations
    // fail to load, produced deliberately and reversibly. Straight elbows, flat
    // wrists, planted feet: the calibration statue the arm-IK A-pose couldn't be.
    static std::mutex                        s_statueMx;
    static std::unordered_set<std::uint32_t> s_statueSet;

    namespace {
        struct UprightState {
            float  lastMag   = 0.f;
            float  bestMag   = 0.f;
            float  sinceS    = 0.f;
            float  startMag  = 0.f;
            float  lastTickS = 0.f;
            bool   levelling = false;
            bool   warned    = false;
        };
        std::mutex                                     s_uprightMx;
        std::unordered_map<std::uint32_t, UprightState> s_upright;

        struct FollowRagState { float sinceS = 0.f; };
        std::mutex                                        s_followRagMx;
        std::unordered_map<std::uint32_t, FollowRagState> s_followRag;
    }

    void ClearUprightState()
    {
        std::lock_guard<std::mutex> g(s_uprightMx);
        s_upright.clear();

        std::lock_guard<std::mutex> g2(s_followRagMx);
        s_followRag.clear();
    }

    bool SetReDriveOverride(std::uint32_t actorFormId, const char* xp32NodeName, float weight)
    {
        const int bi = ObjectHold::ReDriveIndexOf(xp32NodeName);
        if (bi < 0) {
            logger::warn("REDRIVE override REFUSED for {:08X}: '{}' is not one of the {} ReDrive bones "
                         "(the name must match the XP32 node exactly, brackets and trailing spaces included)",
                         actorFormId, xp32NodeName ? xp32NodeName : "(null)", ObjectHold::kReDriveBoneCount);
            return false;
        }
        if (!(weight >= 0.f)) weight = 0.f;
        if (weight > 4.f)     weight = 4.f;
        bool fresh = false;
        {
            std::lock_guard<std::mutex> g(s_rdOvrMx);
            auto it = s_rdOvr.find(actorFormId);
            if (it == s_rdOvr.end()) {
                RdOverride o{};
                for (int i = 0; i < ObjectHold::kReDriveBoneCount; ++i) o.w[i] = -1.f;
                it = s_rdOvr.emplace(actorFormId, o).first;
                fresh = true;
            }
            it->second.w[bi] = weight;
            s_rdOvrN.store(static_cast<int>(s_rdOvr.size()), std::memory_order_relaxed);
        }
        if (fresh)
            logger::info("REDRIVE {:08X} now has PER-ACTOR drive authority — '{}' = {:.2f} ({}). The global "
                         "reDrive* knobs are unchanged for every other NPC.", actorFormId, xp32NodeName, weight,
                         weight < 0.999f ? "yields: physics wins, the mesh follows"
                                         : (weight > 1.001f ? "holds its animated pose harder" : "stock"));
        return true;
    }

    void ClearReDriveOverride(std::uint32_t actorFormId)
    {
        bool had = false;
        {
            std::lock_guard<std::mutex> g(s_rdOvrMx);
            had = s_rdOvr.erase(actorFormId) != 0;
            s_rdOvrN.store(static_cast<int>(s_rdOvr.size()), std::memory_order_relaxed);
        }
        if (had) logger::info("REDRIVE {:08X} per-actor drive authority cleared — she is back on the global knobs",
                              actorFormId);
    }

    void ClearReDriveOverrides()
    {
        std::lock_guard<std::mutex> g(s_rdOvrMx);
        s_rdOvr.clear();
        s_rdOvrN.store(0, std::memory_order_relaxed);
    }

    int ReDriveOverrideCount() { return s_rdOvrN.load(std::memory_order_relaxed); }

    bool GetReDriveOverride(std::uint32_t actorFormId, const char* xp32NodeName, float& outWeight)
    {
        const int bi = ObjectHold::ReDriveIndexOf(xp32NodeName);
        if (bi < 0) return false;
        std::lock_guard<std::mutex> g(s_rdOvrMx);
        auto it = s_rdOvr.find(actorFormId);
        if (it == s_rdOvr.end() || !(it->second.w[bi] >= 0.f)) return false;
        outWeight = it->second.w[bi];
        return true;
    }

    float UprightActorNow(RE::Actor* actor)
    {
        if (!actor) return -1.f;
        auto* cc = actor->GetCharController();
        if (!cc) return -1.f;
        if (cc->flags.underlying() & 0x06000000u) return -1.f;
        if (actor->IsInRagdollState()) return -1.f;
        const float p = cc->pitchAngle, r = cc->rollAngle;
        if (!std::isfinite(p) || !std::isfinite(r)) return -1.f;
        const float mag = std::sqrt(p * p + r * r);
        cc->pitchAngle = 0.f;
        cc->rollAngle  = 0.f;
        {
            std::lock_guard<std::mutex> g(s_uprightMx);
            s_upright.erase(actor->GetFormID());
        }
        logger::info("UPRIGHT {:08X} levelled ON REQUEST — was pitch {:.1f} deg roll {:.1f} deg "
                     "(tilt {:.1f} deg)", actor->GetFormID(), p * 57.29578f, r * 57.29578f,
                     mag * 57.29578f);
        return mag * 57.29578f;
    }

    void UprightGuardTick(RE::Actor* actor)
    {
        if (!ObjectHold::UprightGuardOn()) return;
        if (!actor || actor == static_cast<RE::Actor*>(RE::PlayerCharacter::GetSingleton())) return;
        auto* cc = actor->GetCharController();
        if (!cc) return;
        if (cc->flags.underlying() & 0x06000000u) return;
        if (actor->IsInRagdollState()) return;
        auto* st = actor->AsActorState();
        if (!st) return;
        if (st->GetKnockState() != RE::KNOCK_STATE_ENUM::kNormal) return;
        if (st->IsSwimming()) return;

        const float p = cc->pitchAngle, r = cc->rollAngle;
        if (!std::isfinite(p) || !std::isfinite(r)) return;
        const float mag   = std::sqrt(p * p + r * r);
        const float minR  = ObjectHold::UprightMinRad();
        const std::uint32_t id = actor->GetFormID();
        const float nowS  = ArmNowSeconds();

        std::lock_guard<std::mutex> g(s_uprightMx);
        if (s_upright.size() > 128) s_upright.clear();

        if (mag <= minR) {
            auto it = s_upright.find(id);
            if (it != s_upright.end()) {
                if (it->second.levelling)
                    logger::info("UPRIGHT {:08X} level — tilt {:.1f} deg -> {:.2f} deg",
                                 id, it->second.startMag * 57.29578f, mag * 57.29578f);
                s_upright.erase(it);
            }
            return;
        }

        auto& U = s_upright[id];
        if (U.lastTickS <= 0.f) {
            U.lastMag = U.bestMag = U.startMag = mag;
            U.sinceS  = nowS;
            U.lastTickS = nowS;
            return;
        }
        const float dt = nowS - U.lastTickS;
        U.lastTickS = nowS;
        if (!(dt > 0.f) || dt > 1.f) { U.lastMag = mag; return; }

        if (mag < U.bestMag - 0.002f) {
            U.bestMag = mag;
            U.sinceS  = nowS;
            if (U.levelling) {   }
            else { U.lastMag = mag; return; }
        }
        U.lastMag = mag;

        if (!U.levelling) {
            if (nowS - U.sinceS < ObjectHold::UprightGraceS()) return;
            U.levelling = true;
            U.startMag  = mag;
            logger::info("UPRIGHT {:08X} tilt {:.1f} deg (pitch {:.1f} roll {:.1f}) held {:.1f}s without "
                         "shrinking — the engine's orientation decay is armed but cannot run on a still "
                         "actor; levelling at {:.2f} rad/s",
                         id, mag * 57.29578f, p * 57.29578f, r * 57.29578f,
                         nowS - U.sinceS, ObjectHold::UprightRateRad());
        }

        const float step = ObjectHold::UprightRateRad() * dt;
        const float k    = (step >= mag) ? 0.f : (1.f - step / mag);
        cc->pitchAngle = p * k;
        cc->rollAngle  = r * k;

        if (!U.warned && nowS - U.sinceS > ObjectHold::UprightGraceS() + 3.f &&
            mag > U.startMag * 0.5f) {
            U.warned = true;
            logger::warn("UPRIGHT {:08X} still {:.1f} deg after 3s of levelling (started {:.1f} deg) — "
                         "something else is rewriting pitch/roll each frame; `probe` her",
                         id, mag * 57.29578f, U.startMag * 57.29578f);
        }
    }

    void FollowRagGuardTick(RE::Actor* actor)
    {
        if (!ObjectHold::FollowRagGuardOn()) return;
        if (!actor || actor == static_cast<RE::Actor*>(RE::PlayerCharacter::GetSingleton())) return;
        auto* cc = actor->GetCharController();
        if (!cc) return;
        if (actor->IsInRagdollState()) return;
        auto* st = actor->AsActorState();
        if (!st) return;
        if (st->GetKnockState() != RE::KNOCK_STATE_ENUM::kNormal) return;

        const bool follows = cc->flags.any(RE::CHARACTER_FLAGS::kFollowRagdoll);
        const bool surfSaysGround =
            cc->surfaceInfo.supportedState.get() == RE::hkpSurfaceInfo::SupportedState::kSupported;
        const bool supportLost = surfSaysGround && !cc->flags.any(RE::CHARACTER_FLAGS::kSupport);

        const std::uint32_t id = actor->GetFormID();
        const float nowS = ArmNowSeconds();

        std::lock_guard<std::mutex> g(s_followRagMx);
        if (s_followRag.size() > 128) s_followRag.clear();

        if (!follows && !supportLost) { s_followRag.erase(id); return; }

        auto& F = s_followRag[id];
        if (F.sinceS <= 0.f) { F.sinceS = nowS; return; }
        const float held = nowS - F.sinceS;
        if (held < ObjectHold::FollowRagGraceS()) return;

        const std::uint32_t before = cc->flags.underlying();
        if (follows) cc->flags.reset(RE::CHARACTER_FLAGS::kFollowRagdoll);
        if (supportLost) {

            cc->flags.set(RE::CHARACTER_FLAGS::kSupport);
            cc->flags.set(RE::CHARACTER_FLAGS::kCanJump);
        }

        const std::uint32_t after   = cc->flags.underlying();
        const bool stillFollows     = cc->flags.any(RE::CHARACTER_FLAGS::kFollowRagdoll);
        const bool stillUnsupported = surfSaysGround && !cc->flags.any(RE::CHARACTER_FLAGS::kSupport);
        logger::info("FOLLOWRAG {:08X} finishing PLANCK's suppressed ragdoll teardown {:.1f}s after the "
                     "engine said she recovered (knock=Normal, IsInRagdollState=false): {}{}{} — flags "
                     "0x{:08X} -> 0x{:08X}{}{}",
                     id, held,
                     follows ? "kFollowRagdoll CLEARED" : "",
                     (follows && supportLost) ? " + " : "",
                     supportLost ? "kSupport+kCanJump RESTORED (her own surface query said Supported "
                                   "while the flag said airborne — that is what stops the engine walking her)"
                                 : "",
                     before, after,
                     stillFollows     ? " — ⛔ kFollowRagdoll STILL SET, another writer owns it" : "",
                     stillUnsupported ? " — ⛔ kSupport STILL CLEAR, another writer owns it (look at "
                                        "PLANCK 0x68727D)" : "");
        s_followRag.erase(id);
    }

    void SetStatuePose(RE::Actor* npc, bool on)
    {
        if (!npc) return;
        const std::uint32_t id = npc->GetFormID();
        std::lock_guard<std::mutex> g(s_statueMx);
        if (on) s_statueSet.insert(id); else s_statueSet.erase(id);
        logger::info("STATUE {} for {:08X} ({} actor(s) flagged)", on ? "ON" : "OFF", id, s_statueSet.size());
    }

    static bool IsStatuePose(std::uint32_t id)
    {
        std::lock_guard<std::mutex> g(s_statueMx);
        return s_statueSet.count(id) != 0;
    }

    // Console `statue` toggle: flip the flag for this actor, return the NEW state. Same effect the
    // A-pose spell drives (SetStatuePose) — reachable without the ESP: select the NPC + type `statue`.
    bool ToggleStatuePose(RE::Actor* npc)
    {
        if (!npc) return false;
        const std::uint32_t id = npc->GetFormID();
        std::lock_guard<std::mutex> g(s_statueMx);
        bool nowOn;
        if (s_statueSet.count(id)) { s_statueSet.erase(id); nowOn = false; }
        else                       { s_statueSet.insert(id); nowOn = true; }
        logger::info("STATUE {} for {:08X} ({} actor(s) flagged) [console toggle]",
                     nowOn ? "ON" : "OFF", id, s_statueSet.size());
        return nowOn;
    }

    void ClearStatueSet()
    {
        std::lock_guard<std::mutex> g(s_statueMx);
        s_statueSet.clear();
    }

    // Read-only statue-flag query for the `probe` console command.
    bool IsStatueFlagged(std::uint32_t id)
    {
        return IsStatuePose(id);
    }

    // ── RUNTIME BIND RELATIONS for the pivot editor (2026-07-04) ─────────────
    // Compose each bone's model-space BIND transform from the animation skeleton's referencePose
    // (the SAME data the statue drives — the true runtime bind; the NIF nodes disagree with it by
    // 2-6u, measured). Then form child->other relative rotation+translation per joint. These make
    // the pivot writer's partner targets pose-independent — the fix for the self-consistent
    // contamination trap (healing at the pose the bad data created just re-encoded the bad data).
    // Rotations compose as pure quats; scale folds into translations only (the hand bone is 0.85).
    static void ComputePivBindRels(RE::hkbRagdollDriver* driver, ObjectHold::PivBindRel* out)
    {
        for (int j = 0; j < 17; ++j) out[j].valid = false;
        auto*                  character = driver ? driver->character : nullptr;
        const RE::hkaSkeleton* skel = (character && character->setup) ?
            character->setup->animationSkeleton.get() : nullptr;
        if (!skel) return;
        const auto&         refP    = skel->referencePose;
        const std::int16_t* parents = skel->parentIndices.data();
        const int           nBones  = (int)refP.size();
        if (!parents || nBones <= 0) return;

        struct MT { RE::NiMatrix3 R; RE::NiPoint3 t; bool ok; };
        auto modelOf = [&](int bone) -> MT {
            MT m{ {}, { 0.f, 0.f, 0.f }, false };
            if (bone < 0 || bone >= nBones) return m;
            RE::NiMatrix3 R = MatrixFromQuat(refP[bone].rotation);
            RE::NiPoint3  t = GetTranslation(refP[bone]);
            for (int b = parents[bone]; b >= 0 && b < nBones; b = parents[b]) {
                const RE::NiMatrix3 Rp = MatrixFromQuat(refP[b].rotation);
                const RE::NiPoint3  tp = GetTranslation(refP[b]);
                alignas(16) float sp4[4]; _mm_store_ps(sp4, refP[b].scale.quad);
                const float sp = (sp4[0] > 0.01f) ? sp4[0] : 1.f;
                t = tp + (Rp * t) * sp;
                R = Mat3Mul(Rp, R);
            }
            m.R = R; m.t = t; m.ok = true;
            return m;
        };

        // 17 joints: 0..10 = right/center (as PivFixApply), 11..16 = left limbs (wristL/elbowL/
        // shoulderL/hipL/kneeL/ankleL) — the SAME table PivDescaleApply/JTRACK sweep, so PivScaleCorrect
        // can seat the left side pair-consistently (never lopsided).
        static constexpr const char* kChildBone[17] = {
            "NPC R Hand [RHnd]", "NPC R Forearm [RLar]", "NPC R UpperArm [RUar]",
            "NPC Spine [Spn0]",  "NPC Spine1 [Spn1]",    "NPC Spine2 [Spn2]",
            "NPC Neck [Neck]",   "NPC Head [Head]",
            "NPC R Thigh [RThg]", "NPC R Calf [RClf]",   "NPC R Foot [Rft ]",
            "NPC L Hand [LHnd]", "NPC L Forearm [LLar]", "NPC L UpperArm [LUar]",
            "NPC L Thigh [LThg]", "NPC L Calf [LClf]",   "NPC L Foot [Lft ]" };
        static constexpr const char* kOtherBone[17] = {
            "NPC R Forearm [RLar]", "NPC R UpperArm [RUar]", "NPC Spine2 [Spn2]",
            "NPC COM [COM ]",    "NPC Spine [Spn0]",     "NPC Spine1 [Spn1]",
            "NPC Spine2 [Spn2]", "NPC Neck [Neck]",
            "NPC COM [COM ]",    "NPC R Thigh [RThg]",   "NPC R Calf [RClf]",
            "NPC L Forearm [LLar]", "NPC L UpperArm [LUar]", "NPC Spine2 [Spn2]",
            "NPC COM [COM ]",    "NPC L Thigh [LThg]",   "NPC L Calf [LClf]" };
        int childB[17], otherB[17];
        for (int j = 0; j < 17; ++j) {
            childB[j] = FindBoneIndex(skel, kChildBone[j]);
            otherB[j] = FindBoneIndex(skel, kOtherBone[j]);
        }
        for (int j = 0; j < 17; ++j) {
            const MT c = modelOf(childB[j]);
            const MT o = modelOf(otherB[j]);
            if (!c.ok || !o.ok) continue;
            // R_rel = R_oᵀ·R_c ; t_rel = R_oᵀ·(t_c − t_o)  (rotations orthonormal — scale never enters R)
            RE::NiMatrix3 RoT;
            for (int r = 0; r < 3; ++r)
                for (int cc = 0; cc < 3; ++cc) RoT.entry[r][cc] = o.R.entry[cc][r];
            const RE::NiMatrix3 Rrel = Mat3Mul(RoT, c.R);
            const RE::NiPoint3  d{ c.t.x - o.t.x, c.t.y - o.t.y, c.t.z - o.t.z };
            const RE::NiPoint3  trel = RoT * d;
            out[j].R[0] = Rrel.entry[0][0]; out[j].R[1] = Rrel.entry[0][1]; out[j].R[2] = Rrel.entry[0][2];
            out[j].R[3] = Rrel.entry[1][0]; out[j].R[4] = Rrel.entry[1][1]; out[j].R[5] = Rrel.entry[1][2];
            out[j].R[6] = Rrel.entry[2][0]; out[j].R[7] = Rrel.entry[2][1]; out[j].R[8] = Rrel.entry[2][2];
            out[j].t[0] = trel.x; out[j].t[1] = trel.y; out[j].t[2] = trel.z;
            out[j].valid = true;
        }
        int ok = 0; for (int j = 0; j < 17; ++j) ok += out[j].valid ? 1 : 0;
        logger::info("PivFix bind relations computed (runtime referencePose): {}/17 joints valid "
                     "(R/C W={} E={} S={} s0={} s1={} s2={} N={} H={} hip={} knee={} ankle={} | "
                     "L wrist={} elbow={} shoulder={} hip={} knee={} ankle={})",
                     ok, out[0].valid, out[1].valid, out[2].valid, out[3].valid, out[4].valid,
                     out[5].valid, out[6].valid, out[7].valid, out[8].valid, out[9].valid, out[10].valid,
                     out[11].valid, out[12].valid, out[13].valid, out[14].valid, out[15].valid, out[16].valid);
    }

    // Per-driver bind-relation cache. The partner-side targets come from the RUNTIME BIND relations
    // (referencePose math), computed once per driver and cached: pose-independent, so the 07-04
    // contamination trap can't recur. Also caches the clavicle-follow data (each upper arm's parent
    // bone name + its parent-local bind transform; L twin added 2026-07-10 — the left arm displaced
    // ~4u in protracted poses without it). File-scope so kPreLoadGame can drop it.
    struct PivCache {
        std::array<ObjectHold::PivBindRel, 17> rels{};   // 0..10 R/center (PivFixApply), 11..16 L limbs (PivScaleCorrect)
        std::string armParent;          // R upper arm bone's parent node (clavicle-chain carrier)
        float       refR[9] = { 1,0,0, 0,1,0, 0,0,1 };
        float       refT[3] = { 0, 0, 0 };
        bool        followValid = false;
        std::string armParentL;         // L twin — same carrier pattern, mirrored chain
        float       refRL[9] = { 1,0,0, 0,1,0, 0,0,1 };
        float       refTL[3] = { 0, 0, 0 };
        bool        followValidL = false;
        // Contact-curl bone indices (2026-07-16): the 12 R-hand finger segments on the
        // ANIMATION skeleton, [finger*3 + seg], finger = index/middle/ring/pinky, seg =
        // 0 MCP / 1 PIP / 2 DIP. -1 = unresolved (creature/custom skeleton) -> skipped.
        std::array<int, 12> fingerBone{ -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1 };

        float spineRef[4]{};
        bool  spineRefOk{ false };

        std::uint64_t cfFrame{ ~0ull };
        int           cfMode{ 0 };
        bool          cfRcpt[2]{};
        bool          cfHoldOn{ false };
        bool          cfHoldHave[2]{};
        float         cfHoldA[2][3]{};
        std::chrono::steady_clock::time_point cfHoldT0{};

        PivCacheRule::Owner owner{};
        bool                bandOut[2]{};
        std::uint64_t       epoch{ 0 };
    };
    static std::unordered_map<const void*, PivCache> s_bindRelCache;

    void ClearBindRelCache()
    {
        s_bindRelCache.clear();
    }

    namespace {
        constexpr int    kSpwMaxNodes = 32;
        constexpr int    kSpwName     = 64;
        constexpr int    kSpwBones    = 6;
        constexpr int    kSpwEvts     = 5;
        constexpr int    kSpwMaxClips = 8;
        constexpr int    kSpwDupStack = 512;
        constexpr float  kSpwBaseArc  = 48.045f;
        constexpr float  kSpwDevU     = 0.1f;
        constexpr float  kSpwMoveT    = 0.005f;
        constexpr float  kSpwMoveS    = 0.0005f;
        constexpr double kSpwAutoWinS = 15.0;
        constexpr double kSpwQuietS   = 3.0;
        constexpr double kSpwRingS    = 2.0;
        constexpr double kSpwPickS    = 0.25;
        constexpr double kSpwStaleS   = 2.0;
        constexpr double kSpwOrphanS  = 0.5;
        constexpr float  kSpwNaN      = std::numeric_limits<float>::quiet_NaN();
        constexpr const char* kSpwBoneName[kSpwBones] = { "NPC COM [COM ]", "NPC Spine [Spn0]", "NPC Spine1 [Spn1]",
                                                          "NPC Spine2 [Spn2]", "NPC Neck [Neck]", "NPC Head [Head]" };
        constexpr const char* kSpwArcName[5] = { "NPC Spine [Spn0]", "NPC Spine1 [Spn1]", "NPC Spine2 [Spn2]", "NPC Neck [Neck]",
                                                 "NPC Head [Head]" };

        struct SpwNode {
            char  name[kSpwName];
            float T[3];
            float S;
            float R[4];
            float wS;
            int   dup;
        };
        struct SpwPose {
            int   idx = -1;
            bool  ok  = false;
            float T[3]{ kSpwNaN, kSpwNaN, kSpwNaN };
            float S[3]{ kSpwNaN, kSpwNaN, kSpwNaN };
        };
        struct SpwEvt {
            char   tag[48];
            double t;
        };
        struct SpwSample {
            double        tS    = 0.0;
            bool          arcOk = false;
            float         arcW = kSpwNaN, arcM = kSpwNaN, arcL = kSpwNaN, devM = kSpwNaN;
            float         seg[4]{ kSpwNaN, kSpwNaN, kSpwNaN, kSpwNaN };
            float         comM = kSpwNaN, rootS = kSpwNaN, gs = kSpwNaN, havok = kSpwNaN;
            int           rag = -1, knock = -1, sit = -1, mov = -1, swim = -1, kill = -1, ai = -1, grab = -1, scene = -1, animDrv = -1, rs = -1;
            std::uint8_t  furn = 255;
            std::uint32_t occ  = 0;
            std::string   clips{ "-" };
            char          name[kSpwName]{};
            int           nNodes = 0;
            SpwNode       nodes[kSpwMaxNodes]{};
            char          topParent[kSpwName]{};
            SpwPose       pre[kSpwBones]{};
            SpwPose       post[kSpwBones]{};
            SpwEvt        ev[kSpwEvts]{};
            int           nEv = 0;
        };
        struct SpwLast {
            int   i = -1;
            char  name[kSpwName]{};
            float T[3]{};
            float S[3]{};
            bool  ok = false;
        };
        struct SpwState {
            double        lastSeenS = 0.0, nextS = 0.0, pendS = 0.0, attachS = -1.0e9;
            bool          focus = false, autoOn = false;
            std::unique_ptr<SpwSample> pend;
            bool          win = false, devHold = false, devAny = false, edgeReq = false;
            std::uint32_t w = 0;
            int           n = 0, samples = 0, dev = 0, devRun = 0, animDrv = -1;
            double        openS = 0.0, untilS = -1.0, lastDevS = -1.0;
            float         devMin = 0.f, devMax = 0.f;
            std::vector<SpwSample> ring;
            int           ringNext = 0, ringN = 0;
            char          edge[48]{};
            std::uint8_t  furnLast = 255;
            std::vector<SpwLast> lastNode;
            SpwLast       lastPose[2][kSpwBones]{};
            bool          lastPoseHave[2][kSpwBones]{};
            SpwEvt        evt[kSpwEvts]{};
            int           evtN = 0, evtNext = 0;
        };
        struct SpwGlobal {
            int           lastMode = 0;
            double        lastCallS = -1.0e9, sweepS = 0.0, pickT0 = 0.0;
            unsigned      genSeen = 0;
            const char*   pickWhy = nullptr;
            std::uint32_t pickBest = 0, selId = 0, focusId = 0;
            float         pickBestD = 0.f, selD = 0.f;
            bool          selAsked = false, selSeen = false;
        };
        std::mutex                                  s_spwMx;
        std::unordered_map<std::uint32_t, SpwState> s_spw;
        SpwGlobal                                   s_spwG;
        std::uint32_t                               s_spwWinNo = 0;
        std::atomic<bool>                           s_spwLive{ false };
        std::atomic<int>                            s_spwPendN{ 0 };
        std::atomic<unsigned>                       s_spwScriptGen{ 0 };
        std::atomic<std::uint32_t>                  s_spwSehN{ 0 };

        double SpwNow()
        {
            using C = std::chrono::steady_clock;
            static const auto t0 = C::now();
            return std::chrono::duration<double>(C::now() - t0).count();
        }
        void SpwCopyName(char (&a_dst)[kSpwName], const char* a_src)
        {
            std::size_t i = 0;
            if (a_src)
                for (; i + 1 < sizeof a_dst && a_src[i]; ++i) a_dst[i] = a_src[i];
            a_dst[i] = 0;
        }

        std::string SpwEsc(const char* a_s, bool a_quoted)
        {
            if (!a_s || !*a_s) return "-";
            std::string o;
            for (const unsigned char* p = reinterpret_cast<const unsigned char*>(a_s); *p; ++p) {
                const unsigned char c   = *p;
                const bool          enc = c < 0x20 || c == 0x7F || c == '%' || c == '\'' ||
                                 (!a_quoted && (c == ' ' || c == '|' || c == '@' || c == '#' || c == '~' || c == '*' || c == ',' || c == '='));
                if (enc) o += fmt::format("%{:02X}", static_cast<unsigned>(c));
                else     o += static_cast<char>(c);
            }
            return o;
        }
        std::string SpwF(float a_v) { return std::isfinite(a_v) ? fmt::format("{:.4f}", a_v) : std::string("-1"); }
        std::string SpwF5(float a_v) { return std::isfinite(a_v) ? fmt::format("{:.5f}", a_v) : std::string("-1"); }
        const char* SpwFurnName(std::uint8_t a_v)
        {
            return a_v == kFurnFree ? "FREE" : (a_v == kFurnBusy ? "BUSY" : (a_v == kFurnLean ? "LEAN" : "-"));
        }
        void SpwLog(const std::vector<std::string>& a_out)
        {
            for (const auto& l : a_out) logger::info("{}", l);
        }
        void SpwError(const char* a_where, const char* a_what)
        {
            static std::atomic<std::uint32_t> s_n{ 0 };
            const std::uint32_t n = s_n.fetch_add(1, std::memory_order_relaxed) + 1;
            if (n <= 5 || (n % 100) == 0)
                logger::error("SPINEWATCH error: {} threw #{} '{}' (contained: the watcher goes on, the drive is untouched)", a_where, n,
                              a_what ? a_what : "?");
        }
        void SpwSayOnce(int a_which, std::vector<std::string>& a_out, std::string a_line)
        {
            static std::atomic<bool> s_said[4]{};
            if (a_which >= 0 && a_which < 4 && !s_said[a_which].exchange(true, std::memory_order_relaxed)) a_out.push_back(std::move(a_line));
        }

        void SpwReadPose(RE::hkbRagdollDriver* a_driver, void* a_gen, SpwPose (&a_out)[kSpwBones])
        {
            for (auto& p : a_out) p = SpwPose{};
            auto*                  character = a_driver ? a_driver->character : nullptr;
            const RE::hkaSkeleton* skel      = (character && character->setup) ? character->setup->animationSkeleton.get() : nullptr;
            if (!skel) return;
            for (int b = 0; b < kSpwBones; ++b) a_out[b].idx = FindBoneIndex(skel, kSpwBoneName[b]);
            auto* gen = reinterpret_cast<Hkb::GeneratorOutput*>(a_gen);
            auto* hdr = Hkb::GetHeader(gen, Hkb::TRACK_POSE);
            if (!hdr || hdr->numData < 1 || hdr->elementSizeBytes != static_cast<std::int16_t>(sizeof(RE::hkQsTransform))) return;
            const auto* pose = reinterpret_cast<const RE::hkQsTransform*>(Hkb::GetData(gen, hdr));
            if (!pose) return;
            for (int b = 0; b < kSpwBones; ++b) {
                const int i = a_out[b].idx;
                if (i < 0 || i >= hdr->numData) continue;
                alignas(16) float t[4];
                alignas(16) float s[4];
                _mm_store_ps(t, pose[i].translation.quad);
                _mm_store_ps(s, pose[i].scale.quad);
                for (int k = 0; k < 3; ++k) {
                    a_out[b].T[k] = t[k];
                    a_out[b].S[k] = s[k];
                }
                a_out[b].ok = true;
            }
        }

        void SpwDup(RE::NiAVObject* a_root, RE::NiAVObject* const* a_path, int a_np, SpwSample& a_s)
        {
            const char* nm[kSpwMaxNodes]{};
            for (int i = 0; i < a_np; ++i) nm[i] = a_path[i]->name.c_str();
            RE::NiAVObject* stack[kSpwDupStack];
            int             sp  = 0;
            bool            cut = false;
            stack[sp++] = a_root;
            while (sp > 0) {
                RE::NiAVObject* o  = stack[--sp];
                const char*     on = o->name.c_str();
                if (on && *on)
                    for (int i = 0; i < a_np; ++i)
                        if (nm[i] && std::strcmp(on, nm[i]) == 0) ++a_s.nodes[i].dup;
                if (auto* node = o->AsNode()) {
                    for (auto& c : node->GetChildren()) {
                        if (!c) continue;
                        if (sp >= kSpwDupStack) {
                            cut = true;
                            continue;
                        }
                        stack[sp++] = c.get();
                    }
                }
            }
            if (cut)
                for (int i = 0; i < a_np; ++i) a_s.nodes[i].dup = -1;
        }

        std::string SpwClips(RE::hkbRagdollDriver* a_driver, std::uint32_t a_id, std::vector<std::string>& a_out)
        {
            auto*               character = a_driver ? a_driver->character : nullptr;
            auto*               graph     = character ? character->behaviorGraph.get() : nullptr;
            const RE::NodeList* list      = graph ? graph->activeNodes : nullptr;
            if (!list) {
                SpwSayOnce(0, a_out, fmt::format("SPINEWATCH clips unavailable: no behaviour graph / active-node list on {:08X} at the pre-drive "
                                                 "seat - clips=- while it lasts", a_id));
                return "-";
            }
            static const std::uintptr_t s_vtClip = REL::Relocation<std::uintptr_t>{ RE::VTABLE_hkbClipGenerator[0] }.address();
            static const std::uintptr_t s_vtCD   = REL::Relocation<std::uintptr_t>{ RE::VTABLE_hkbCharacterData[0] }.address();
            static const std::uintptr_t s_vtSD   = REL::Relocation<std::uintptr_t>{ RE::VTABLE_hkbCharacterStringData[0] }.address();
            const RE::hkbCharacterStringData* sd = nullptr;
            if (auto* setup = character->setup.get()) {
                const RE::hkbCharacterData* cd = setup->data.get();
                if (cd && *reinterpret_cast<const std::uintptr_t*>(cd) == s_vtCD) {
                    const RE::hkbCharacterStringData* st = cd->stringData.get();
                    if (st && *reinterpret_cast<const std::uintptr_t*>(st) == s_vtSD) sd = st;
                }
            }
            if (!sd)
                SpwSayOnce(2, a_out, fmt::format("SPINEWATCH clips unavailable: the character string data of {:08X} did not verify (hkbCharacterData / "
                                                 "hkbCharacterStringData vtable) - each resolved name prints -", a_id));
            std::string o;
            int         nClips = 0;
            const int   cap    = (std::min)(static_cast<int>(list->size()), 1024);
            for (int i = 0; i < cap && nClips < kSpwMaxClips; ++i) {
                const auto&        info = (*list)[i];
                const RE::hkbNode* node = info.nodeClone ? info.nodeClone : info.nodeTemplate;
                if (!node || *reinterpret_cast<const std::uintptr_t*>(node) != s_vtClip) continue;
                const auto* clip = reinterpret_cast<const RE::hkbClipGenerator*>(node);
                const int   bi   = static_cast<int>(clip->animationBindingIndex);
                const char* rn   = nullptr;
                if (sd && bi >= 0 && bi < static_cast<int>(sd->animationNames.size())) rn = sd->animationNames[bi].c_str();
                if (!o.empty()) o += '|';
                o += fmt::format("{}#{}~{}@{}*-1", SpwEsc(clip->animationName.c_str(), false), bi, SpwEsc(rn, false), SpwF(clip->localTime));
                ++nClips;
            }
            if (o.empty()) {
                SpwSayOnce(1, a_out, fmt::format("SPINEWATCH clips unavailable: no clip generator among the root graph's active nodes of {:08X} "
                                                 "(her clips may sit in a referenced behaviour graph) - clips=- while it lasts; ev= names the clip "
                                                 "family", a_id));
                return "-";
            }
            SpwSayOnce(3, a_out, std::string("SPINEWATCH clips unavailable: a clip's blend weight is not reachable read-only from its clip "
                                             "generator - every clip prints *-1"));
            return o;
        }

        void SpwRead3D(RE::NiAVObject* root, SpwSample& a_s)
        {
            const float rs     = root->world.scale;
            const bool  rootOk = rs > 0.f && std::isfinite(rs);
            a_s.rootS = rs;

            RE::NiAVObject* an[5]{};
            bool            all = true;
            for (int k = 0; k < 5; ++k) {
                an[k] = root->GetObjectByName(kSpwArcName[k]);
                all   = all && an[k] != nullptr;
            }
            if (all && rootOk) {
                float sum = 0.f;
                for (int k = 0; k < 4; ++k) {
                    const float d = an[k]->world.translate.GetDistance(an[k + 1]->world.translate);
                    a_s.seg[k]    = d / rs;
                    sum += d;
                }
                a_s.arcW  = sum;
                a_s.arcM  = sum / rs;
                a_s.devM  = a_s.arcM - kSpwBaseArc;
                a_s.arcOk = std::isfinite(a_s.devM);
            }
            if (an[0] && rootOk)
                if (auto* com = root->GetObjectByName(kSpwBoneName[0])) a_s.comM = com->world.translate.GetDistance(an[0]->world.translate) / rs;

            RE::NiAVObject* path[kSpwMaxNodes]{};
            int             np = 0;
            for (RE::NiAVObject* o = root->GetObjectByName(kSpwArcName[4]); o && np < kSpwMaxNodes; o = o->parent) {
                path[np++] = o;
                if (o == root) break;
            }
            a_s.nNodes = np;
            for (int i = 0; i < np; ++i) {
                RE::NiAVObject* o  = path[i];
                SpwNode&        nd = a_s.nodes[i];
                SpwCopyName(nd.name, o->name.c_str());
                nd.T[0] = o->local.translate.x;
                nd.T[1] = o->local.translate.y;
                nd.T[2] = o->local.translate.z;
                nd.S    = o->local.scale;
                alignas(16) float q[4];
                _mm_store_ps(q, QuatFromMatrix(o->local.rotate).vec.quad);
                for (int k = 0; k < 4; ++k) nd.R[k] = q[k];
                nd.wS  = o->world.scale;
                nd.dup = 0;
            }
            if (np > 0) SpwCopyName(a_s.topParent, path[np - 1]->parent ? path[np - 1]->parent->name.c_str() : nullptr);

            int ia[5] = { -1, -1, -1, -1, -1 };
            for (int k = 0; k < 5; ++k)
                for (int i = 0; i < np && ia[k] < 0; ++i)
                    if (const char* nm = path[i]->name.c_str(); nm && std::strcmp(nm, kSpwArcName[k]) == 0) ia[k] = i;
            if (rootOk && ia[4] == 0 && ia[0] > ia[1] && ia[1] > ia[2] && ia[2] > ia[3] && ia[3] > ia[4]) {
                RE::NiTransform F;
                RE::NiPoint3    p[5]{};
                for (int i = ia[0] - 1; i >= 0; --i) {
                    F = F * path[i]->local;
                    for (int k = 1; k < 5; ++k)
                        if (ia[k] == i) p[k] = F.translate;
                }
                float sumL = 0.f;
                for (int k = 0; k < 4; ++k) sumL += p[k].GetDistance(p[k + 1]);
                a_s.arcL = sumL * path[ia[0]]->world.scale / rs;
            }

            if (np > 0) SpwDup(root, path, np, a_s);
        }

        int SpwSehFilter(unsigned long a_code)
        {
            return (a_code == EXCEPTION_ACCESS_VIOLATION || a_code == EXCEPTION_IN_PAGE_ERROR || a_code == EXCEPTION_DATATYPE_MISALIGNMENT)
                       ? EXCEPTION_EXECUTE_HANDLER
                       : EXCEPTION_CONTINUE_SEARCH;
        }
        bool SpwRead3DSeh(RE::NiAVObject* a_root, SpwSample* a_s)
        {
            __try {
                SpwRead3D(a_root, *a_s);
                return true;
            } __except (SpwSehFilter(GetExceptionCode())) {
                s_spwSehN.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
        }

        void SpwClipsInto(RE::hkbRagdollDriver* a_driver, std::uint32_t a_id, std::vector<std::string>* a_out, std::string* a_dst)
        {
            *a_dst = SpwClips(a_driver, a_id, *a_out);
        }
        bool SpwClipsSeh(RE::hkbRagdollDriver* a_driver, std::uint32_t a_id, std::vector<std::string>* a_out, std::string* a_dst)
        {
            __try {
                SpwClipsInto(a_driver, a_id, a_out, a_dst);
                return true;
            } __except (SpwSehFilter(GetExceptionCode())) {
                s_spwSehN.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
        }
        bool SpwReadPoseSeh(RE::hkbRagdollDriver* a_driver, void* a_gen, SpwPose (*a_out)[kSpwBones])
        {
            __try {
                SpwReadPose(a_driver, a_gen, *a_out);
                return true;
            } __except (SpwSehFilter(GetExceptionCode())) {
                s_spwSehN.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
        }

        void PivChainReceipt(RE::Actor* a_actor, RE::hkbRagdollDriver* a_driver, const ObjectHold::PivLatchNote& a_n)
        {
            if (!a_actor) return;
            const std::uint32_t      id = a_actor->GetFormID();
            auto                     s  = std::make_unique<SpwSample>();
            std::vector<std::string> say;
            bool                     ok3d = false;
            auto*                    root = a_actor->Get3D();
            if (root) ok3d = SpwRead3DSeh(root, s.get());
            const bool  okClips = a_driver && SpwClipsSeh(a_driver, id, &say, &s->clips);
            const float model   = (a_n.baseFile ? a_n.baseArc : kSpwBaseArc) * a_n.getScale;
            const float dev     = a_n.medNodeArc - model;
            std::string clean;
            if (!a_n.spineRefOk) clean = "no reference";
            else if (!ObjectHold::PivLatchCleanOn()) clean = "off (pivLatchClean 0)";
            else clean = fmt::format("worst bone x{:.5f}, {} frame(s) skipped as not clean", a_n.cleanWorst, a_n.dirtyN);
            std::string now, nodes;
            if (!ok3d) {
                now   = root ? "3D read FAULTED (SEH)" : "no 3D";
                nodes = "-";
            } else {
                static const char* const kSegName[4] = { "Spn0-Spn1", "Spn1-Spn2", "Spn2-Neck", "Neck-Head" };
                static const float       kRefB30[4]  = { 8.7487f, 9.8641f, 22.0395f, 7.3928f };
                for (int k = 0; k < 4; ++k) {
                    const float ref = a_n.spineRefOk ? a_n.spineRef[k] : kRefB30[k];
                    now += fmt::format("{}{} {:.3f} (x{:.4f})", k ? " " : "", kSegName[k], s->seg[k], s->seg[k] / ref);
                }
                now += fmt::format(" (root scale {:.4f})", s->rootS);
                const int n9 = (std::min)(s->nNodes, 9);
                for (int i = 0; i < n9; ++i) {
                    const SpwNode& nd = s->nodes[i];
                    const char*    pn = (i + 1 < s->nNodes) ? s->nodes[i + 1].name : s->topParent;
                    nodes += fmt::format("{}{} t({:.3f},{:.3f},{:.3f}) s {:.4f} parent '{}'", i ? "; " : "", nd.name, nd.T[0], nd.T[1], nd.T[2], nd.S,
                                         pn[0] ? pn : "-");
                }
                if (nodes.empty()) nodes = "none (no `NPC Head [Head]` under her 3D)";
            }
            logger::info("PIVCHAIN {:08X} at the {}: median node arc {:.3f} (havok {:.3f}) | model {:.3f} = {} x GetScale {:.4f} -> {:+.3f} u ({:+.3f} %) "
                         "| clean-frame check: {} | now: {} | nodes: {} | {} | lastIdlePlayed {}",
                         id, a_n.latched ? "LATCH" : "REFUSAL", a_n.medNodeArc, a_n.medHavokArc, model,
                         a_n.baseFile ? fmt::format("{:.4f} (her skeleton file)", a_n.baseArc) : std::string("48.045"), a_n.getScale, dev,
                         model > 0.f ? 100.f * dev / model : 0.f, clean, now, nodes,
                         !a_driver ? std::string("clips: no ragdoll driver") : okClips ? fmt::format("clips [{}]", s->clips) : std::string("clips: read FAULTED (SEH)"),
                         LastIdleText(a_actor));
            for (const auto& l : say) logger::info("{}", l);
        }

        bool SpwReadPre(RE::Actor* a_actor, RE::hkbRagdollDriver* a_driver, void* a_gen, SpwSample& a_s, double a_now, std::uint8_t a_furn,
                        std::vector<std::string>& a_out)
        {
            a_s.tS = a_now;
            SpwCopyName(a_s.name, a_actor->GetDisplayFullName());
            a_s.gs = a_actor->GetScale();

            bool ok = true;
            if (auto* root = a_actor->Get3D()) ok = SpwRead3DSeh(root, &a_s);

            float h = 0.f;
            if (ok && ObjectHold::PivSpineWatchHavokArc(a_actor, h)) a_s.havok = h;

            a_s.rag = a_actor->IsInRagdollState() ? 1 : 0;
            if (auto* st = a_actor->AsActorState()) {
                a_s.knock = static_cast<int>(st->GetKnockState());
                a_s.sit   = static_cast<int>(st->GetSitSleepState());
                a_s.swim  = st->IsSwimming() ? 1 : 0;
            }
            a_s.furn = a_furn;
            if (const auto fh = a_actor->GetOccupiedFurniture(); fh) {
                if (const auto fr = fh.get(); fr) a_s.occ = fr->GetFormID();
            }
            a_s.mov   = a_actor->IsMoving() ? 1 : 0;
            a_s.kill  = a_actor->IsInKillMove() ? 1 : 0;
            a_s.ai    = a_actor->IsAIEnabled() ? 1 : 0;
            a_s.grab  = Interop::IsActorGrabbedByPlayer(a_actor) ? 1 : 0;
            a_s.scene = HandBox::IsSceneSuspended() ? 1 : 0;
            a_s.rs    = ObjectHold::PivReScalePhaseOf(a_actor->GetFormID());

            if (ok) ok = SpwClipsSeh(a_driver, a_actor->GetFormID(), &a_out, &a_s.clips);
            if (ok) ok = SpwReadPoseSeh(a_driver, a_gen, &a_s.pre);
            return ok;
        }

        void SpwOpenLocked(std::uint32_t a_id, SpwState& S, const char* a_why, double a_lenS, float a_hz, const SpwSample& a_s,
                           std::vector<std::string>& a_out)
        {
            S.win      = true;
            S.w        = ++s_spwWinNo;
            S.n        = 0;
            S.samples  = 0;
            S.dev      = 0;
            S.devAny   = false;
            S.openS    = a_s.tS;
            S.untilS   = a_lenS > 0.0 ? a_s.tS + a_lenS : -1.0;
            S.devHold  = false;
            S.lastDevS = -1.0;
            S.lastNode.clear();
            for (auto& row : S.lastPoseHave)
                for (bool& b : row) b = false;
            a_out.push_back(fmt::format("SPINEWATCH {:08X} WINDOW OPEN w={} why={} hz={} len={} name='{}'", a_id, S.w, (a_why && *a_why) ? a_why : "-",
                                        SpwF(a_hz), a_lenS > 0.0 ? SpwF(static_cast<float>(a_lenS)) : std::string("-1"), SpwEsc(a_s.name, true)));
        }
        void SpwCloseLocked(std::uint32_t a_id, SpwState& S, std::vector<std::string>& a_out)
        {
            a_out.push_back(fmt::format("SPINEWATCH {:08X} WINDOW CLOSE w={} samples={} dev={} devMin={} devMax={}", a_id, S.w, S.samples, S.dev,
                                        S.devAny ? SpwF(S.devMin) : std::string("-1"), S.devAny ? SpwF(S.devMax) : std::string("-1")));
            S.win     = false;
            S.devHold = false;
        }

        void SpwEmitLocked(std::uint32_t a_id, SpwState& S, const SpwSample& a_s, std::vector<std::string>& a_out)
        {
            ++S.n;
            ++S.samples;
            const bool devNow = a_s.arcOk && std::fabs(a_s.devM) > kSpwDevU;
            if (devNow) ++S.dev;
            if (a_s.arcOk) {
                if (!S.devAny) {
                    S.devMin = S.devMax = a_s.devM;
                    S.devAny            = true;
                } else {
                    S.devMin = (std::min)(S.devMin, a_s.devM);
                    S.devMax = (std::max)(S.devMax, a_s.devM);
                }
            }
            const bool  first = S.n == 1;
            std::string ev;
            for (int k = 0; k < a_s.nEv; ++k) {
                if (k) ev += '|';
                ev += SpwEsc(a_s.ev[k].tag, false);
                ev += '@';
                ev += SpwF(static_cast<float>(a_s.tS - a_s.ev[k].t));
            }
            if (ev.empty()) ev = "-";
            a_out.push_back(fmt::format(
                "SPINEWATCH {:08X} w={} n={} t={} arcW={} arcM={} arcL={} devM={} segM={}/{}/{}/{} comM={} rootS={} gs={} havok={} "
                "st=rag:{},knock:{},sit:{},furn:{},occ:{},mov:{},swim:{},kill:{},ai:{},grab:{},scene:{},animDrv:{},rs:{} clips={} ev={}",
                a_id, S.w, S.n, SpwF(static_cast<float>(a_s.tS - S.openS)), SpwF(a_s.arcW), SpwF(a_s.arcM), SpwF(a_s.arcL), SpwF(a_s.devM),
                SpwF(a_s.seg[0]), SpwF(a_s.seg[1]), SpwF(a_s.seg[2]), SpwF(a_s.seg[3]), SpwF(a_s.comM), SpwF5(a_s.rootS), SpwF5(a_s.gs),
                SpwF(a_s.havok), a_s.rag, a_s.knock, a_s.sit, SpwFurnName(a_s.furn), a_s.occ ? fmt::format("{:08X}", a_s.occ) : std::string("0"),
                a_s.mov, a_s.swim, a_s.kill, a_s.ai, a_s.grab, a_s.scene, a_s.animDrv, a_s.rs == -2 ? std::string("P") : std::to_string(a_s.rs),
                a_s.clips, ev));

            SpwNode none{};
            none.T[0] = none.T[1] = none.T[2] = kSpwNaN;
            none.S = none.wS = kSpwNaN;
            none.R[0] = none.R[1] = none.R[2] = none.R[3] = kSpwNaN;
            none.dup = -1;
            const int rows = a_s.nNodes > 0 ? a_s.nNodes : (first ? 1 : 0);
            for (int i = 0; i < rows; ++i) {
                const bool     real = a_s.nNodes > 0;
                const SpwNode& nd   = real ? a_s.nodes[i] : none;
                SpwLast*       L    = nullptr;
                if (real)
                    for (auto& l : S.lastNode)
                        if (l.i == i && std::strcmp(l.name, nd.name) == 0) {
                            L = &l;
                            break;
                        }
                bool print = first || devNow || !L;
                if (L && !print) {
                    const float dx = nd.T[0] - L->T[0], dy = nd.T[1] - L->T[1], dz = nd.T[2] - L->T[2];
                    print = std::sqrt(dx * dx + dy * dy + dz * dz) > kSpwMoveT || std::fabs(nd.S - L->S[0]) > kSpwMoveS;
                }
                if (!print) continue;
                const char* parent = !real ? "" : (i + 1 < a_s.nNodes ? a_s.nodes[i + 1].name : a_s.topParent);
                a_out.push_back(fmt::format("SPINENODE {:08X} w={} n={} i={} name='{}' parent='{}' T={},{},{} len={} S={} R={},{},{},{} wS={} dup={}",
                                            a_id, S.w, S.n, real ? i : -1, SpwEsc(nd.name, true), SpwEsc(parent, true), SpwF(nd.T[0]), SpwF(nd.T[1]),
                                            SpwF(nd.T[2]), SpwF(std::sqrt(nd.T[0] * nd.T[0] + nd.T[1] * nd.T[1] + nd.T[2] * nd.T[2])), SpwF5(nd.S),
                                            SpwF(nd.R[0]), SpwF(nd.R[1]), SpwF(nd.R[2]), SpwF(nd.R[3]), SpwF5(nd.wS), nd.dup));
                if (!real) continue;
                if (!L) {
                    S.lastNode.push_back(SpwLast{});
                    L    = &S.lastNode.back();
                    L->i = i;
                    std::memcpy(L->name, nd.name, sizeof L->name);
                }
                L->T[0] = nd.T[0];
                L->T[1] = nd.T[1];
                L->T[2] = nd.T[2];
                L->S[0] = nd.S;
            }

            for (int tap = 0; tap < 2; ++tap) {
                const SpwPose* P = tap == 0 ? a_s.pre : a_s.post;
                for (int b = 0; b < kSpwBones; ++b) {
                    const SpwPose& p     = P[b];
                    SpwLast&       L     = S.lastPose[tap][b];
                    bool           print = first || devNow || !S.lastPoseHave[tap][b] || p.ok != L.ok;
                    if (!print && p.ok) {
                        const float dx = p.T[0] - L.T[0], dy = p.T[1] - L.T[1], dz = p.T[2] - L.T[2];
                        print = std::sqrt(dx * dx + dy * dy + dz * dz) > kSpwMoveT || std::fabs(p.S[0] - L.S[0]) > kSpwMoveS ||
                                std::fabs(p.S[1] - L.S[1]) > kSpwMoveS || std::fabs(p.S[2] - L.S[2]) > kSpwMoveS;
                    }
                    if (!print) continue;
                    const float len = p.ok ? std::sqrt(p.T[0] * p.T[0] + p.T[1] * p.T[1] + p.T[2] * p.T[2]) : kSpwNaN;
                    a_out.push_back(fmt::format("SPINEPOSE {:08X} w={} n={} tap={} bone='{}' idx={} T={},{},{} len={} S={},{},{}", a_id, S.w, S.n,
                                                tap == 0 ? "pre" : "post", SpwEsc(kSpwBoneName[b], true), p.idx, SpwF(p.T[0]), SpwF(p.T[1]),
                                                SpwF(p.T[2]), SpwF(len), SpwF5(p.S[0]), SpwF5(p.S[1]), SpwF5(p.S[2])));
                    S.lastPoseHave[tap][b] = true;
                    L.ok                   = p.ok;
                    for (int k = 0; k < 3; ++k) {
                        L.T[k] = p.T[k];
                        L.S[k] = p.S[k];
                    }
                }
            }
        }

        void SpwProcess(std::uint32_t a_id, std::unique_ptr<SpwSample> a_p, std::vector<std::string>& a_out)
        {
            if (!a_p) return;
            SpwSample&         s    = *a_p;
            const float        hz   = ObjectHold::SpineWatchHz();
            const double       winS = static_cast<double>(ObjectHold::SpineWatchS());
            std::scoped_lock   lk(s_spwMx);
            auto               it = s_spw.find(a_id);
            if (it == s_spw.end()) return;
            SpwState& S = it->second;
            s.animDrv   = S.animDrv;
            s.nEv       = S.evtN;
            for (int k = 0; k < S.evtN; ++k) s.ev[k] = S.evt[(S.evtNext - 1 - k + 2 * kSpwEvts) % kSpwEvts];
            const bool   devNow = s.arcOk && std::fabs(s.devM) > kSpwDevU;
            const double tNow   = s.tS;

            if (S.edgeReq) {
                S.edgeReq = false;
                if (S.win) SpwCloseLocked(a_id, S, a_out);
                SpwOpenLocked(a_id, S, S.edge, S.focus ? winS : kSpwAutoWinS, hz, s, a_out);
            }

            if (S.autoOn) {
                S.devRun = devNow ? S.devRun + 1 : 0;
                if (!S.win && S.devRun >= 2) {
                    SpwOpenLocked(a_id, S, "deviation", -1.0, hz, s, a_out);
                    const int cap = static_cast<int>(S.ring.size());
                    for (int k = 0; k < S.ringN && cap > 0; ++k) SpwEmitLocked(a_id, S, S.ring[(S.ringNext - S.ringN + k + 2 * cap) % cap], a_out);
                    S.ringN = 0;
                }
                if (S.win && devNow) {
                    S.devHold  = true;
                    S.lastDevS = tNow;
                }
            }

            const bool logged = S.win;
            if (logged) SpwEmitLocked(a_id, S, s, a_out);
            else if (S.autoOn) {
                const int cap = (std::max)(2, static_cast<int>(std::ceil(kSpwRingS * static_cast<double>(hz))));
                if (static_cast<int>(S.ring.size()) != cap) {
                    S.ring.clear();
                    S.ring.resize(static_cast<std::size_t>(cap));
                    S.ringN    = 0;
                    S.ringNext = 0;
                }
                S.ring[static_cast<std::size_t>(S.ringNext)] = std::move(s);
                S.ringNext                                   = (S.ringNext + 1) % cap;
                if (S.ringN < cap) ++S.ringN;
            }

            if (logged && S.win) {
                const bool timeUp = S.untilS < 0.0 || tNow >= S.untilS;
                const bool quiet  = !S.devHold || (!devNow && tNow - S.lastDevS >= kSpwQuietS);
                if (timeUp && quiet) SpwCloseLocked(a_id, S, a_out);
            }
        }

        void SpwDrain(std::vector<std::string>& a_out)
        {
            std::scoped_lock lk(s_spwMx);
            if (!s_spwLive.load(std::memory_order_relaxed) && s_spw.empty()) return;
            for (auto& [id, S] : s_spw)
                if (S.win) SpwCloseLocked(id, S, a_out);

            a_out.push_back(fmt::format("SPINEWATCH stop: {} engine read fault(s) caught by SEH this session (each: one sample dropped or its post tap -1)",
                                        s_spwSehN.load(std::memory_order_relaxed)));
            s_spw.clear();
            s_spwG         = SpwGlobal{};
            s_spwG.genSeen = s_spwScriptGen.load(std::memory_order_relaxed);
            s_spwPendN.store(0, std::memory_order_relaxed);
            s_spwLive.store(false, std::memory_order_relaxed);
        }

        void SpineWatchPreImpl(RE::Actor* a_actor, RE::hkbRagdollDriver* a_driver, void* a_gen)
        {
            std::vector<std::string> out;
            const int                mode = ObjectHold::SpineWatchMode();
            if (mode == 0) {
                SpwDrain(out);
                SpwLog(out);
                return;
            }
            const double        now  = SpwNow();
            const std::uint32_t id   = a_actor->GetFormID();
            float               dist = std::numeric_limits<float>::infinity();
            if (auto* pc = RE::PlayerCharacter::GetSingleton()) dist = a_actor->GetPosition().GetDistance(pc->GetPosition());
            const bool   inAuto = (mode & 2) != 0 && dist <= ObjectHold::SpineWatchRangeU();
            const double period = 1.0 / static_cast<double>(ObjectHold::SpineWatchHz());
            bool         askSel = false, due = false;
            std::unique_ptr<SpwSample> orphan;
            {
                std::scoped_lock lk(s_spwMx);
                s_spwLive.store(true, std::memory_order_relaxed);
                SpwGlobal& G = s_spwG;
                if (now - G.lastCallS > 0.5) G.lastMode = 0;
                G.lastCallS            = now;
                const unsigned gen        = s_spwScriptGen.load(std::memory_order_relaxed);
                const bool     scriptStep = gen != G.genSeen;
                G.genSeen                 = gen;
                if ((mode & 1) && (scriptStep || !(G.lastMode & 1))) {
                    G.pickWhy   = scriptStep ? "script" : "focus";
                    G.pickT0    = now;
                    G.pickBest  = 0;
                    G.pickBestD = std::numeric_limits<float>::infinity();
                    G.selId     = 0;
                    G.selAsked  = false;
                    G.selSeen   = false;
                    G.selD      = -1.f;
                }
                if (!(mode & 1)) {
                    G.pickWhy = nullptr;
                    G.focusId = 0;
                }
                G.lastMode = mode;
                if (G.pickWhy && !G.selAsked) {
                    G.selAsked = true;
                    askSel     = true;
                }
                if (now - G.sweepS >= 1.0) {
                    G.sweepS = now;
                    for (auto it = s_spw.begin(); it != s_spw.end();) {
                        if (it->first != id && now - it->second.lastSeenS > kSpwStaleS) {
                            if (it->second.win) SpwCloseLocked(it->first, it->second, out);
                            if (it->second.pend) s_spwPendN.fetch_sub(1, std::memory_order_relaxed);
                            it = s_spw.erase(it);
                        } else
                            ++it;
                    }
                }
            }
            if (askSel) {
                const auto          ref = RE::Console::GetSelectedRef();
                const std::uint32_t sel = ref ? ref->GetFormID() : 0;
                std::scoped_lock    lk(s_spwMx);
                if (s_spwG.pickWhy) s_spwG.selId = sel;
            }
            {
                std::scoped_lock lk(s_spwMx);
                SpwGlobal&       G = s_spwG;
                if (G.pickWhy) {
                    if (dist < G.pickBestD) {
                        G.pickBestD = dist;
                        G.pickBest  = id;
                    }
                    if (G.selId && G.selId == id) {
                        G.selSeen = true;
                        G.selD    = dist;
                    }
                    if (now - G.pickT0 >= kSpwPickS && (G.pickBest || G.selSeen)) {
                        const bool bySel = G.selSeen;
                        G.focusId        = bySel ? G.selId : G.pickBest;
                        SpwState& F      = s_spw[G.focusId];
                        if (F.lastSeenS == 0.0) F.lastSeenS = now;
                        std::snprintf(F.edge, sizeof F.edge, "%s", G.pickWhy);
                        F.edgeReq = true;
                        out.push_back(fmt::format("SPINEWATCH focus: {:08X} by={} dist={} why={} mode={}", G.focusId, bySel ? "selected" : "nearest",
                                                  SpwF(bySel ? G.selD : G.pickBestD), G.pickWhy, mode));
                        G.pickWhy = nullptr;
                    }
                }
                const bool focus = (mode & 1) != 0 && G.focusId == id;
                auto       it    = s_spw.find(id);
                if (!focus && !inAuto) {
                    if (it != s_spw.end()) {
                        if (it->second.win) SpwCloseLocked(id, it->second, out);
                        if (it->second.pend) s_spwPendN.fetch_sub(1, std::memory_order_relaxed);
                        s_spw.erase(it);
                    }
                } else {
                    SpwState& S = it != s_spw.end() ? it->second : s_spw[id];
                    S.lastSeenS = now;
                    S.focus     = focus;
                    S.autoOn    = inAuto;
                    if (S.pend && now - S.pendS > kSpwOrphanS) {
                        orphan = std::move(S.pend);
                        s_spwPendN.fetch_sub(1, std::memory_order_relaxed);
                    }
                    if (now >= S.nextS) {
                        S.nextS = (S.nextS > 0.0 && now - S.nextS < period) ? S.nextS + period : now + period;
                        due     = true;
                    }
                }
            }
            if (orphan) SpwProcess(id, std::move(orphan), out);
            if (due) {
                const std::uint8_t furn = PushFurnitureVerdict(a_actor);
                bool               full = false;
                {
                    std::scoped_lock lk(s_spwMx);
                    if (auto it = s_spw.find(id); it != s_spw.end()) {
                        SpwState& S = it->second;
                        if (S.furnLast != 255 && furn != S.furnLast) {
                            std::snprintf(S.edge, sizeof S.edge, "edge:furn:%s->%s", SpwFurnName(S.furnLast), SpwFurnName(furn));
                            S.edgeReq = true;
                        }
                        S.furnLast = furn;
                        full       = !S.pend && (S.win || S.edgeReq || S.autoOn);
                    }
                }
                if (full) {
                    auto smp = std::make_unique<SpwSample>();

                    const bool readOk = SpwReadPre(a_actor, a_driver, a_gen, *smp, now, furn, out);
                    if (!readOk) SpwError("the pre-drive tap", "an engine read faulted (SEH caught it) - this sample is dropped");
                    std::scoped_lock lk(s_spwMx);
                    if (auto it = s_spw.find(id); readOk && it != s_spw.end() && !it->second.pend) {
                        it->second.pend  = std::move(smp);
                        it->second.pendS = now;
                        s_spwPendN.fetch_add(1, std::memory_order_relaxed);
                    }
                }
            }
            SpwLog(out);
        }
        void SpineWatchPre(RE::Actor* a_actor, RE::hkbRagdollDriver* a_driver, void* a_gen)
        {
            try {
                SpineWatchPreImpl(a_actor, a_driver, a_gen);
            } catch (const std::exception& e) {
                SpwError("the pre-drive tap", e.what());
            } catch (...) {
                SpwError("the pre-drive tap", "non-standard exception");
            }
        }

        class SpwSink final : public RE::BSTEventSink<RE::BSAnimationGraphEvent>
        {
        public:
            RE::BSEventNotifyControl ProcessEvent(const RE::BSAnimationGraphEvent* a_ev, RE::BSTEventSource<RE::BSAnimationGraphEvent>*) override
            {
                if (!s_spwLive.load(std::memory_order_relaxed) || !a_ev || !a_ev->holder) return RE::BSEventNotifyControl::kContinue;
                const std::uint32_t id  = a_ev->holder->GetFormID();
                const char*         tag = a_ev->tag.c_str();
                const double        now = SpwNow();
                std::scoped_lock    lk(s_spwMx);
                auto                it = s_spw.find(id);
                if (it == s_spw.end()) return RE::BSEventNotifyControl::kContinue;
                SpwState& S = it->second;
                SpwEvt&   e = S.evt[S.evtNext];
                std::size_t i = 0;
                if (tag)
                    for (; i + 1 < sizeof e.tag && tag[i]; ++i) e.tag[i] = tag[i];
                e.tag[i]  = 0;
                e.t       = now;
                S.evtNext = (S.evtNext + 1) % kSpwEvts;
                if (S.evtN < kSpwEvts) ++S.evtN;
                return RE::BSEventNotifyControl::kContinue;
            }
        };
        SpwSink s_spwSink;
    }

    bool SpineWatchLive() { return s_spwLive.load(std::memory_order_relaxed); }
    bool SpineWatchPostWanted() { return s_spwPendN.load(std::memory_order_relaxed) > 0; }

    void SpineWatchPost(RE::hkbRagdollDriver* driver, void* generatorOutputRaw)
    {
        if (s_spwPendN.load(std::memory_order_relaxed) <= 0 || !driver || !generatorOutputRaw) return;
        auto* actor = GetActorFromDriver(driver);
        if (!actor || actor == RE::PlayerCharacter::GetSingleton()) return;
        const std::uint32_t        id = actor->GetFormID();
        std::unique_ptr<SpwSample> smp;
        {
            std::scoped_lock lk(s_spwMx);
            auto             it = s_spw.find(id);
            if (it == s_spw.end() || !it->second.pend) return;
            smp = std::move(it->second.pend);
            s_spwPendN.fetch_sub(1, std::memory_order_relaxed);
        }
        if (!SpwReadPoseSeh(driver, generatorOutputRaw, &smp->post)) {
            for (auto& p : smp->post) p = SpwPose{};
            SpwError("the post-physics tap", "an engine read faulted (SEH caught it) - its post tap prints -1");
        }
        std::vector<std::string> out;
        SpwProcess(id, std::move(smp), out);
        SpwLog(out);
    }

    void SpineWatchFrame()
    {
        if (!s_spwLive.load(std::memory_order_relaxed)) return;
        try {
            const double now = SpwNow();
            struct Look {
                std::uint32_t id;
                bool          attach;
                int           drv;
            };
            std::vector<Look> look;
            {
                std::scoped_lock lk(s_spwMx);
                look.reserve(s_spw.size());
                for (auto& [id, S] : s_spw) {
                    const bool att = now - S.attachS >= 1.0;
                    if (att) S.attachS = now;
                    look.push_back(Look{ id, att, -1 });
                }
            }
            if (look.empty()) return;
            static const RE::BSFixedString s_kAnimDrv("bAnimationDriven");
            std::vector<std::string>       out;
            for (auto& l : look) {
                auto* f = RE::TESForm::LookupByID(l.id);
                auto* a = f ? f->As<RE::Actor>() : nullptr;
                if (!a || !a->Get3D()) continue;
                bool b = false;
                l.drv  = a->GetGraphVariableBool(s_kAnimDrv, b) ? (b ? 1 : 0) : -1;
                if (l.attach && a->AddAnimationGraphEventSink(&s_spwSink))
                    out.push_back(fmt::format("SPINEWATCH events: sink attached to {:08X} - her animation events now reach the watcher", l.id));
            }
            {
                std::scoped_lock lk(s_spwMx);
                for (const auto& l : look)
                    if (auto it = s_spw.find(l.id); it != s_spw.end()) it->second.animDrv = l.drv;
            }
            SpwLog(out);
        } catch (const std::exception& e) {
            SpwError("the frame look", e.what());
        } catch (...) {
            SpwError("the frame look", "non-standard exception");
        }
    }

    void SpineWatchEdge(std::uint32_t a_id, const char* a_why)
    {
        if (!s_spwLive.load(std::memory_order_relaxed) || !a_why) return;
        std::scoped_lock lk(s_spwMx);
        auto             it = s_spw.find(a_id);
        if (it == s_spw.end()) return;
        std::snprintf(it->second.edge, sizeof it->second.edge, "%s", a_why);
        it->second.edgeReq = true;
    }

    void SpineWatchScriptStep() { s_spwScriptGen.fetch_add(1, std::memory_order_relaxed); }

    void SpineWatchClearAll()
    {
        if (!s_spwLive.load(std::memory_order_relaxed)) return;
        std::vector<std::string> out;
        try {
            SpwDrain(out);
        } catch (...) {
            SpwError("the load clear", "exception");
        }
        SpwLog(out);
    }

    static void PivCacheBandSay(PivCache& pc, std::uint32_t id, const char* nm, const float (&a_w)[2][4])
    {
        for (int s = 0; s < 2; ++s) {
            if (!(a_w[s][3] > 0.f)) continue;
            const bool out = PivCacheRule::OutOfBand(a_w[s], a_w[s][3]);
            if (out == pc.bandOut[s]) continue;
            pc.bandOut[s] = out;
            const float d = PivCacheRule::UnscaledLen(a_w[s], a_w[s][3]);
            if (out)
                logger::warn("PIVCACHE WARN {:08X} '{}' side {}: her chest-side shoulder pivot stands {:.1f} u from her Spine2 body at scale 1 ([{:.2f} {:.2f} "
                             "{:.2f}] game u, her scale {:.4f}) - outside {:.0f}-{:.0f} u (every adult since 11-15 reads 23-30 u) | LOG ONLY, nothing corrected: "
                             "her arm hangs from this point (IR1 - Irileth 12-10 read 99 / 101 u and twisted)",
                             id, nm ? nm : "?", s ? "L" : "R", d, a_w[s][0], a_w[s][1], a_w[s][2], a_w[s][3], PivCacheRule::kBandLoU,
                             PivCacheRule::kBandHiU);
            else
                logger::info("PIVCACHE WARN {:08X} '{}' side {}: back in band - her chest-side shoulder pivot {:.1f} u from her Spine2 body at scale 1",
                             id, nm ? nm : "?", s ? "L" : "R", d);
        }
    }

    static void ClavFollowKitDrive(RE::Actor* actor, RE::hkbRagdollDriver* driver, std::uint32_t id, PivCache& pc,
                                   const float* const* uaR, const float* const* uaT, int mode, bool holdKnob)
    {
        const std::uint64_t fn    = PerfSys::FrameNo();
        const bool          first = fn != pc.cfFrame;
        pc.cfFrame = fn;
        if (mode != pc.cfMode) {
            pc.cfMode    = mode;
            pc.cfRcpt[0] = pc.followValid;
            pc.cfRcpt[1] = pc.followValidL;
        }
        const char* nm = actor->GetDisplayFullName();
        if (!nm) nm = "?";
        constexpr float kU = 1.0f / 0.0142875f;

        const bool grabbed = holdKnob && Interop::IsActorGrabbedByPlayer(actor);
        if (pc.cfHoldOn && !grabbed) {
            const double heldS = std::chrono::duration<double>(std::chrono::steady_clock::now() - pc.cfHoldT0).count();
            logger::info("CLAVFOLLOW {:08X} '{}' grab-hold RELEASED after {:.2f} s ({}) - the follower runs again (mode {})", id, nm, heldS,
                         holdKnob ? "the drop" : "pivClavFollowGrabHold 0", mode);
            pc.cfHoldOn      = false;
            pc.cfHoldHave[0] = false;
            pc.cfHoldHave[1] = false;
        }
        if (grabbed && ObjectHold::g_tune.pivClavFollow > 0.5f) {
            if (!pc.cfHoldOn) {
                pc.cfHoldOn      = true;
                pc.cfHoldT0      = std::chrono::steady_clock::now();
                pc.cfHoldHave[0] = pc.followValid && ObjectHold::PivShoulderAnchorIO(actor, false, pc.cfHoldA[0], false);
                pc.cfHoldHave[1] = pc.followValidL && ObjectHold::PivShoulderAnchorIO(actor, true, pc.cfHoldA[1], false);
                logger::info("CLAVFOLLOW {:08X} '{}' grab-hold CAPTURED at the grab's start (mode {}): R {} [{:.2f} {:.2f} {:.2f}] L {} [{:.2f} "
                             "{:.2f} {:.2f}] (her chest-side shoulder pivots, game u in her Spine2 body frame) - kept until the drop",
                             id, nm, mode, pc.cfHoldHave[0] ? "held" : "NONE", pc.cfHoldA[0][0] * kU, pc.cfHoldA[0][1] * kU, pc.cfHoldA[0][2] * kU,
                             pc.cfHoldHave[1] ? "held" : "NONE", pc.cfHoldA[1][0] * kU, pc.cfHoldA[1][1] * kU, pc.cfHoldA[1][2] * kU);
            } else {
                if (pc.cfHoldHave[0]) ObjectHold::PivShoulderAnchorIO(actor, false, pc.cfHoldA[0], true);
                if (pc.cfHoldHave[1]) ObjectHold::PivShoulderAnchorIO(actor, true, pc.cfHoldA[1], true);
            }
            return;
        }

        ObjectHold::PivFollowKit kit{};
        kit.mode         = mode;
        kit.firstOfFrame = first;
        kit.id           = id;
        kit.name         = nm;
        if (mode == 1) {
            const auto itC = s_confCache.find(id);
            if (itC == s_confCache.end())
                kit.s2Why = "no pose-conform map for her (poseConform off, or none built yet)";
            else {
                const ConfCache& cc = itC->second;
                if (cc.n <= 0 || cc.root != actor->Get3D() || cc.ragdoll != driver->ragdoll ||
                    cc.epoch != PpbEpoch::Of(id, actor->Get3D(), driver->ragdoll, "the clavicle kit"))
                    kit.s2Why = "her pose-conform map is not her current 3D / ragdoll";
                else if (!cc.aOk)
                    kit.s2Why = cc.aWhy;
                else {
                    for (int i = 0; i < cc.n; ++i)
                        if (cc.node[i] && cc.name[i] && std::strcmp(cc.name[i], "NPC Spine2 [Spn2]") == 0) {
                            kit.s2Node = cc.node[i];
                            kit.s2R9   = cc.aR[i];
                            kit.s2T3   = cc.aT[i];
                            break;
                        }
                    if (!kit.s2Node) kit.s2Why = "no Spine2 body in her pose-conform map";
                }
            }
        }

        const bool pcBand = ObjectHold::PivCacheOwnerOn();
        float      pcW[2][4]{};
        if (pc.followValid) {
            kit.receipt = pc.cfRcpt[0] && first;
            kit.wroteOut = pcBand ? pcW[0] : nullptr;
            if (ObjectHold::PivFollowShoulderKit(actor, false, pc.armParent.c_str(), pc.refR, pc.refT, uaR[0], uaT[0], kit))
                pc.cfRcpt[0] = false;
        }
        if (pc.followValidL) {
            kit.receipt = pc.cfRcpt[1] && first;
            kit.wroteOut = pcBand ? pcW[1] : nullptr;
            if (ObjectHold::PivFollowShoulderKit(actor, true, pc.armParentL.c_str(), pc.refRL, pc.refTL, uaR[1], uaT[1], kit))
                pc.cfRcpt[1] = false;
        }
        if (pcBand) PivCacheBandSay(pc, id, nm, pcW);
    }

    namespace {
        constexpr int         kTmBones = 20;
        constexpr const char* kTmBone[kTmBones] = {
            "NPC Spine [Spn0]", "NPC Spine1 [Spn1]", "NPC Spine2 [Spn2]", "NPC Neck [Neck]", "NPC Head [Head]",
            "NPC L Clavicle [LClv]", "NPC R Clavicle [RClv]", "NPC L UpperArm [LUar]", "NPC R UpperArm [RUar]",
            "NPC L Forearm [LLar]", "NPC R Forearm [RLar]", "NPC L Hand [LHnd]", "NPC R Hand [RHnd]",
            "NPC Pelvis [Pelv]", "NPC L Thigh [LThg]", "NPC R Thigh [RThg]", "NPC L Calf [LClf]", "NPC R Calf [RClf]",
            "NPC L Foot [Lft ]", "NPC R Foot [Rft ]",
        };
        constexpr const char* kTmShort[kTmBones] = {
            "spine0", "spine1", "spine2", "neck", "head", "clavicle L", "clavicle R", "upper arm L", "upper arm R", "forearm L", "forearm R",
            "hand L", "hand R", "pelvis", "thigh L", "thigh R", "calf L", "calf R", "foot L", "foot R",
        };
        constexpr int   kTmMaxHelp  = 4;
        constexpr float kTmTurnDeg  = 0.05f;

        constexpr float kTmSayDeg   = 0.1f;
        constexpr float kTmValidTol = 1.0e-3f;
        constexpr float kTmWinS     = 10.f;
        constexpr int         kGapN = 7;
        constexpr const char* kGapNode[kGapN]  = { "NPC Head [Head]", "NPC Spine2 [Spn2]", "NPC Spine1 [Spn1]", "NPC L Thigh [LThg]",
                                                   "NPC R Thigh [RThg]", "NPC L Foot [Lft ]", "NPC R Foot [Rft ]" };
        constexpr const char* kGapShort[kGapN] = { "head", "spine2", "spine1", "thigh L", "thigh R", "foot L", "foot R" };

        constexpr int         kTmHf = 4;
        constexpr const char* kTmHfNode[kTmHf] = { "CME Pelvis [Pelv]", "CME L Hip", "CME R Hip", "CME Spine [Spn0]" };
        constexpr float kTmUnitTol    = 1.0e-3f;
        constexpr float kTmConvSepDeg = 10.f;

        constexpr int   kTmConvMinN   = 3;
        constexpr float kTmStandSayS  = 1.f;

        constexpr float kTmFlipSayS   = 2.f;
        static_assert(sizeof(TurnMirrorVerdict{}.ix) / sizeof(int) == kTmBones, "TurnMirrorVerdict (PPBHook.h) holds kTmBones bones");

        struct TmStamps {
            std::uint32_t trkMask{ 0 }, plMask{ 0 };
            std::uint8_t  trk[kTmBones][16]{};
            std::uint8_t  pl[kTmBones][16]{};
            float         qTrk[kTmBones][4]{};
            float         qPl[kTmBones][4]{};
        };

        struct TmRec {
            RE::NiPointer<RE::NiAVObject> rootHold;
            const void*     root{ nullptr };
            const void*     skel{ nullptr };
            std::uint64_t   epoch{ 0 };
            RE::NiAVObject* npc{ nullptr };
            RE::NiAVObject* help[kTmBones][kTmMaxHelp]{};
            int             nHelp[kTmBones]{};
            bool            helpOver[kTmBones]{};
            bool            haveBone[kTmBones]{};
            int             anim[kTmBones]{};
            int             nUnique{ 0 };
            std::string     name, note;
            int             said{ -1 };
            std::uint32_t   saidMask{ 0 }, saidBad{ 0 };
            float           saidDeg[kTmBones]{};
            std::string     saidGate;
            std::uint64_t   stampFrame{ ~0ull };
            std::uint32_t   stampMask{ 0 }, plMask{ 0 };
            std::uint8_t    trk[kTmBones][16]{};
            std::uint8_t    pl[kTmBones][16]{};
            std::uint64_t   postFrame{ ~0ull };
            std::uint32_t   postMask{ 0 }, postCopy{ 0 }, postOther{ 0 };
            std::uint64_t   saidPostKey{ ~0ull };
            float           winT0{ -1.f };
            std::uint32_t   cDrives{ 0 }, cTurn{ 0 }, cSecond{ 0 }, cSecondOwn{ 0 }, cPosts{ 0 }, cPostsStamped{ 0 }, cNotCarried{ 0 },
                            cFrames{ 0 }, cFramesNoPost{ 0 };
            std::uint64_t   lastFrame{ ~0ull };
            bool            gapIn{ false };
            float           gapT{ 0.f };

            const void*     rag{ nullptr };
            RE::NiAVObject* node[kTmBones]{};
            RE::NiAVObject* hf[kTmHf]{};
            bool            isHf[kTmBones][kTmMaxHelp]{};
            std::uint32_t   hfBones{ 0 };
            bool            dry{ false };
            TmStamps        w;
            int             conv{ 0 };
            bool            convWaitSaid{ false };
            int             sitPrev{ -1 };
            float           sitSinceS{ 0.f };
            std::uint64_t   hfFrame{ ~0ull };
            float           hfDeg[kTmHf]{};
            float           hfRootZ{ 0.f };
            bool            hfOn{ false };
            int             wSaid{ -1 };
            std::uint32_t   wSaidMask{ 0 }, wSaidRef{ 0 };
            float           wSaidDeg[kTmBones]{};
            std::string     wSaidGate;
            bool            standSaid{ false };
            std::uint64_t   wLastFrame{ ~0ull };
            float           wWinT0{ -1.f };
            std::uint32_t   wDrives{ 0 }, wTurn{ 0 }, wFresh{ 0 }, wKept{ 0 }, wKeptSecond{ 0 }, wKeptViaCopy{ 0 }, wPosts{ 0 }, wTook{ 0 },
                            wNotCarried{ 0 }, wBlend{ 0 }, wNaN{ 0 };
            std::uint64_t   wDrvFrame{ ~0ull };
            std::uint32_t   wFrames{ 0 }, wNoPost{ 0 };
            std::uint64_t   wPostFrame{ ~0ull };
            std::uint32_t   wPostStamped{ 0 }, wPostTook{ 0 }, wPostNc{ 0 };
            float           wPostF{ 1.f };
            std::uint64_t   wSaidPostKey{ ~0ull };
            int             gapRule{ -1 };
            float           gapFlipAt{ -1.f };

            bool            holdOn{ false };
            std::uint32_t   holdN{ 0 }, wHeld{ 0 }, wPostCut{ 0 };
        };

        struct TmWinNpc { std::string name; int bones{ 0 }; int sit{ 0 }; bool standing{ false }; };
        float                                       s_tmWinT0  = -1.f;
        bool                                        s_tmWinHad = false;
        std::unordered_map<std::uint32_t, TmWinNpc> s_tmWin;
        std::atomic<std::uint32_t> s_tmStampN{ 0 };
        std::atomic<std::uint32_t> s_tmPostNaN{ 0 };

        void TmStampCount(bool a_had, const TmRec& r)
        {
            const bool has = (r.w.trkMask | r.w.plMask) != 0;
            if (has && !a_had) s_tmStampN.fetch_add(1, std::memory_order_relaxed);
            else if (!has && a_had) s_tmStampN.fetch_sub(1, std::memory_order_relaxed);
        }
        std::mutex                               s_tmMx;
        std::unordered_map<std::uint32_t, TmRec> s_tm;
        std::atomic<bool>                        s_tmHeld{ false };

        float TmAngleDeg(const RE::NiMatrix3& m)
        {
            const auto& e  = m.entry;
            const float sx = 0.5f * (e[2][1] - e[1][2]), sy = 0.5f * (e[0][2] - e[2][0]), sz = 0.5f * (e[1][0] - e[0][1]);
            const float sn = std::sqrt(sx * sx + sy * sy + sz * sz);
            const float cs = 0.5f * (e[0][0] + e[1][1] + e[2][2] - 1.f);
            return std::atan2(sn, cs) * 57.2957795f;
        }
        bool TmCleanRot(const RE::NiTransform& a_L, std::string& a_why)
        {
            if (!(std::fabs(a_L.scale - 1.f) <= kTmValidTol)) {
                a_why = fmt::format("scale {:.4f}", a_L.scale);
                return false;
            }
            const auto& e     = a_L.rotate.entry;
            float       worst = 0.f;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) {
                    const float d = e[0][i] * e[0][j] + e[1][i] * e[1][j] + e[2][i] * e[2][j] - (i == j ? 1.f : 0.f);
                    if (!std::isfinite(d)) {
                        a_why = "not a number";
                        return false;
                    }
                    worst = (std::max)(worst, std::fabs(d));
                }
            const float det = e[0][0] * (e[1][1] * e[2][2] - e[1][2] * e[2][1]) - e[0][1] * (e[1][0] * e[2][2] - e[1][2] * e[2][0]) +
                              e[0][2] * (e[1][0] * e[2][1] - e[1][1] * e[2][0]);
            if (worst > kTmValidTol || !(det > 0.f)) {
                a_why = fmt::format("not a clean rotation (|R^T R - I| {:.4f}, det {:.4f})", worst, det);
                return false;
            }
            return true;
        }

        int TmBodyOf(RE::NiAVObject* a_node, RE::NiMatrix3& a_R, RE::NiPoint3& a_P)
        {
            auto* colObj = a_node ? a_node->collisionObject.get() : nullptr;
            auto* rb     = colObj ? static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody() : nullptr;
            auto* hkb    = rb ? rb->GetRigidBody() : nullptr;
            if (!hkb) return 0;
            if (!hkb->world) return -1;
            const auto& T = hkb->motion.motionState.transform;
            alignas(16) float c0[4], c1[4], c2[4], p4[4];
            _mm_store_ps(c0, T.rotation.col0.quad);
            _mm_store_ps(c1, T.rotation.col1.quad);
            _mm_store_ps(c2, T.rotation.col2.quad);
            _mm_store_ps(p4, T.translation.quad);
            for (int r = 0; r < 3; ++r) {
                a_R.entry[r][0] = c0[r];
                a_R.entry[r][1] = c1[r];
                a_R.entry[r][2] = c2[r];
            }
            a_P = RE::NiPoint3{ p4[0] / kConfHavokScale, p4[1] / kConfHavokScale, p4[2] / kConfHavokScale };
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 3; ++c)
                    if (!std::isfinite(a_R.entry[r][c])) return -2;
            return (std::isfinite(a_P.x) && std::isfinite(a_P.y) && std::isfinite(a_P.z)) ? 1 : -2;
        }
        std::string TmBoneList(std::uint32_t a_mask, const float* a_deg)
        {
            std::string s;
            for (int b = 0; b < kTmBones; ++b)
                if ((a_mask >> b) & 1u)
                    s += a_deg ? fmt::format("{}{} {:.1f} deg", s.empty() ? "" : ", ", kTmShort[b], a_deg[b])
                               : fmt::format("{}{}", s.empty() ? "" : ", ", kTmShort[b]);
            return s.empty() ? std::string("none") : s;
        }
        int TmCount(std::uint32_t a_m)
        {
            int n = 0;
            for (; a_m; a_m &= a_m - 1) ++n;
            return n;
        }

        void TmResolve(TmRec& r, RE::Actor* a_actor, RE::NiAVObject* a_root, const RE::hkaSkeleton* a_skel, const void* a_rag)
        {
            const bool     had  = (r.w.trkMask | r.w.plMask) != 0;
            const bool     keep = had && a_skel && r.skel == static_cast<const void*>(a_skel);
            const TmStamps kept = keep ? r.w : TmStamps{};
            RetireRootHold(r.rootHold);
            r      = TmRec{};
            r.root = a_root;
            r.rootHold.reset(a_root);
            r.skel = a_skel;
            r.rag  = a_rag;
            r.w    = kept;
            TmStampCount(had, r);
            const char* nm = a_actor->GetDisplayFullName();
            r.name = nm ? nm : "";
            r.npc  = a_root->GetObjectByName("NPC");
            for (int k = 0; k < kTmHf; ++k) r.hf[k] = a_root->GetObjectByName(kTmHfNode[k]);
            RE::NiAVObject* uniq[kTmBones * kTmMaxHelp] = {};
            std::string     missing, over;
            for (int b = 0; b < kTmBones; ++b) {
                r.anim[b]          = FindBoneIndex(a_skel, kTmBone[b]);
                RE::NiAVObject* nd = a_root->GetObjectByName(kTmBone[b]);
                r.haveBone[b]      = nd != nullptr;
                r.node[b]          = nd;
                if (!nd) {
                    missing += fmt::format("{}'{}'", missing.empty() ? "" : ", ", kTmBone[b]);
                    continue;
                }
                RE::NiAVObject* up[kTmMaxHelp] = {};
                int             k              = 0;
                for (RE::NiAVObject* q = nd->parent; q; q = q->parent) {
                    const char* qn = q->name.c_str();
                    if (!qn || std::strncmp(qn, "CME ", 4) != 0) break;
                    if (k == kTmMaxHelp) {
                        r.helpOver[b] = true;
                        over += fmt::format("{}{}", over.empty() ? "" : ", ", kTmShort[b]);
                        break;
                    }
                    up[k++] = q;
                }
                r.nHelp[b] = r.helpOver[b] ? 0 : k;
                for (int i = 0; i < r.nHelp[b]; ++i) {
                    r.help[b][i] = up[k - 1 - i];
                    bool dup     = false;
                    for (int u = 0; u < r.nUnique; ++u) dup = dup || uniq[u] == r.help[b][i];
                    if (!dup && r.nUnique < kTmBones * kTmMaxHelp) uniq[r.nUnique++] = r.help[b][i];

                    for (int h = 0; h < kTmHf; ++h)
                        if (r.hf[h] && r.hf[h] == r.help[b][i]) {
                            r.isHf[b][i] = true;
                            r.hfBones |= 1u << b;
                        }
                }
            }
            if (!missing.empty()) r.note += " | her 3D has no " + missing;
            if (!over.empty()) r.note += " | more than 4 CME helpers above (not judged): " + over;
        }

        inline void TmQLoad(const RE::hkQuaternion& a_q, float a_o[4]) { _mm_storeu_ps(a_o, a_q.vec.quad); }
        inline void TmQStore(RE::hkQuaternion& a_q, const float a_i[4]) { a_q.vec.quad = _mm_loadu_ps(a_i); }
        inline bool TmQFinite(const float a_q[4]) { return std::isfinite(a_q[0]) && std::isfinite(a_q[1]) && std::isfinite(a_q[2]) && std::isfinite(a_q[3]); }
        inline bool TmQUnit(const float a_q[4])
        {
            if (!TmQFinite(a_q)) return false;
            const float n = std::sqrt(a_q[0] * a_q[0] + a_q[1] * a_q[1] + a_q[2] * a_q[2] + a_q[3] * a_q[3]);
            return std::fabs(n - 1.f) <= kTmUnitTol;
        }

        inline void TmQMul(const float a[4], const float b[4], float o[4])
        {
            const float x = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
            const float y = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
            const float z = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
            const float w = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
            o[0] = x; o[1] = y; o[2] = z; o[3] = w;
        }

        inline void TmQPow(const float q[4], float f, float o[4])
        {
            if (!(f < 1.f)) { o[0] = q[0]; o[1] = q[1]; o[2] = q[2]; o[3] = q[3]; return; }
            if (!(f > 0.f)) { o[0] = o[1] = o[2] = 0.f; o[3] = 1.f; return; }
            float       s  = q[3] < 0.f ? -1.f : 1.f;
            const float vx = q[0] * s, vy = q[1] * s, vz = q[2] * s, w = q[3] * s;
            const float vn = std::sqrt(vx * vx + vy * vy + vz * vz);
            if (!(vn > 1.0e-9f)) { o[0] = o[1] = o[2] = 0.f; o[3] = 1.f; return; }
            const float half = std::atan2(vn, w) * f;
            const float k    = std::sin(half) / vn;
            o[0] = vx * k; o[1] = vy * k; o[2] = vz * k; o[3] = std::cos(half);
        }

        float TmAngleBetween(const RE::NiMatrix3& A, const RE::NiMatrix3& B, bool a_transB)
        {
            RE::NiMatrix3 D;
            for (int rr = 0; rr < 3; ++rr)
                for (int c = 0; c < 3; ++c)
                    D.entry[rr][c] = a_transB ? (A.entry[rr][0] * B.entry[0][c] + A.entry[rr][1] * B.entry[1][c] + A.entry[rr][2] * B.entry[2][c])
                                              : (A.entry[0][rr] * B.entry[0][c] + A.entry[1][rr] * B.entry[1][c] + A.entry[2][rr] * B.entry[2][c]);
            return TmAngleDeg(D);
        }

        int TmConvCheck(const TmRec& r, const RE::hkQsTransform* a_pose, int a_nPose, std::uint32_t a_skip, std::string& a_line)
        {
            float diffs[kTmBones];
            int   nDec = 0, nStd = 0, nTr = 0, nSeen = 0, best = -1, thighL = -1;
            float bestStd = 0.f, bestTr = 0.f, bestSep = -1.f, tlStd = 0.f, tlTr = 0.f;
            for (int b = 0; b < kTmBones; ++b) {
                const int ix = r.anim[b];
                if (!r.node[b] || ix < 0 || ix >= a_nPose || ((a_skip >> b) & 1u)) continue;
                float q[4];
                TmQLoad(a_pose[ix].rotation, q);
                if (!TmQUnit(q)) continue;
                ++nSeen;
                const RE::NiMatrix3  Rq = MatrixFromQuat(a_pose[ix].rotation);
                const RE::NiMatrix3& N  = r.node[b]->local.rotate;
                const float          dS = TmAngleBetween(Rq, N, false), dT = TmAngleBetween(Rq, N, true);
                if (!std::isfinite(dS) || !std::isfinite(dT)) continue;
                const float sep = std::fabs(dT - dS);
                if (std::strcmp(kTmBone[b], "NPC L Thigh [LThg]") == 0 && sep >= kTmConvSepDeg) { thighL = b; tlStd = dS; tlTr = dT; }
                if (sep > bestSep) { bestSep = sep; best = b; bestStd = dS; bestTr = dT; }
                if (sep < kTmConvSepDeg) continue;
                diffs[nDec++] = dS - dT;
                if (dS < dT) ++nStd;
                else ++nTr;
            }
            int verdict = 0;
            if (nDec >= kTmConvMinN) {
                std::sort(diffs, diffs + nDec);
                const float med = (nDec % 2) ? diffs[nDec / 2] : 0.5f * (diffs[nDec / 2 - 1] + diffs[nDec / 2]);
                verdict = med < 0.f ? 1 : -1;
            }
            const int   rb = thighL >= 0 ? thighL : best;
            const float rs = thighL >= 0 ? tlStd : bestStd, rt = thighL >= 0 ? tlTr : bestTr;
            a_line = fmt::format("her pose vs her nodes on '{}': standard {:.1f} deg, transposed {:.1f} deg -> {} | {} of {} bone(s) decisive (the two "
                                 "readings {:.0f} deg or more apart): {} standard, {} transposed",
                                 rb >= 0 ? kTmBone[rb] : "none", rs, rt,
                                 verdict > 0 ? "standard (write allowed)" : verdict < 0 ? "TRANSPOSED - the write stays OFF for her 3D (it would turn her capsules the wrong way)"
                                                                       : fmt::format("not known yet (fewer than {} decisive bones) - no write until it is; checked again at her next fresh pose", kTmConvMinN),
                                 nDec, nSeen, kTmConvSepDeg, nStd, nTr);
            return verdict;
        }

        inline void TmPivotsAfterWrite(TmRec&  , int  , const float  [4]) noexcept {}

        constexpr float kPvSayU  = 0.1f;

        constexpr float kPvEdgeU = 0.5f;

        constexpr int   kPvMax   = 4;

        struct PvJoint {
            int                     bone{ -1 };
            ObjectHold::PivTurnSpec spec;
            std::string             helpTxt;
        };
        struct PvIn {
            bool          run{ false };
            bool          on{ false };
            const char*   why{ nullptr };
            std::string   whyOwn;
            int           n{ 0 };
            PvJoint       j[kPvMax];
            std::string   gated;
            std::uint32_t notTurned{ 0 };
            bool          mapper{ false };
            int           sit{ 0 };
            std::string   name;

            bool            pelv{ false };
            RE::NiAVObject* pelvCme{ nullptr };
            float           pelvDeg{ 0.f };
            const void*     root{ nullptr };
            const void*     root2{ nullptr };
            const char*     pelvWhy{ nullptr };
            std::uint64_t   epoch{ 0 };
        };
        struct PvRec {
            std::string   name;
            std::uint32_t saidOwned{ 0 };
            float         saidU[17]{};
            int           saidGate[17]{};
            std::string   saidGated;
            std::string   gapTxt;
            float         winT0{ -1.f };
            std::uint32_t cDrives{ 0 }, cMovedJ[17]{}, cRestored{ 0 }, cHeals{ 0 }, cGated{ 0 }, cPelv{ 0 };
            bool          winHad{ false };

            bool            pelvOn{ false };
            const void*     pelvRoot{ nullptr };
            const void*     pelvRoot2{ nullptr };
            RE::NiAVObject* pelvCme{ nullptr };
            float           pelvDeg{ 0.f };
            std::uint64_t   pelvEpoch{ 0 };

            int             pelvSaid{ -1 };
            float           pelvSaidDeg{ 0.f };
        };
        std::mutex                               s_pvMx;
        std::unordered_map<std::uint32_t, PvRec> s_pv;
        std::atomic<std::uint32_t>               s_pvPelvN{ 0 };
        std::atomic<std::uint32_t>               s_pvLiveN{ 0 };

        bool TmHelperMotion(RE::NiAVObject* const* a_help, int a_n, float a_Rw[9], float a_tw[3])
        {
            if (a_n <= 0 || !a_help[0] || !a_help[0]->parent) return false;
            float A[9] = { 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f }, c[3] = { 0.f, 0.f, 0.f }, st[3] = { 0.f, 0.f, 0.f };
            for (int k = 0; k < a_n; ++k) {
                const RE::NiAVObject* h = a_help[k];
                if (!h) return false;
                const RE::NiTransform& L = h->local;
                const float            t[3] = { L.translate.x, L.translate.y, L.translate.z };
                float                  An[9], cn[3];
                for (int r = 0; r < 3; ++r) {
                    cn[r] = A[r * 3 + 0] * t[0] + A[r * 3 + 1] * t[1] + A[r * 3 + 2] * t[2] + c[r];
                    for (int q = 0; q < 3; ++q)
                        An[r * 3 + q] = (A[r * 3 + 0] * L.rotate.entry[0][q] + A[r * 3 + 1] * L.rotate.entry[1][q] + A[r * 3 + 2] * L.rotate.entry[2][q]) * L.scale;
                }
                std::memcpy(A, An, sizeof A);
                std::memcpy(c, cn, sizeof c);
                for (int r = 0; r < 3; ++r) st[r] += t[r];
            }
            float tM[3];
            for (int r = 0; r < 3; ++r) tM[r] = c[r] - (A[r * 3 + 0] * st[0] + A[r * 3 + 1] * st[1] + A[r * 3 + 2] * st[2]);
            const RE::NiTransform& B  = a_help[0]->parent->world;
            const auto&            BR = B.rotate.entry;
            float                  BA[9];
            for (int r = 0; r < 3; ++r)
                for (int q = 0; q < 3; ++q) BA[r * 3 + q] = BR[r][0] * A[0 * 3 + q] + BR[r][1] * A[1 * 3 + q] + BR[r][2] * A[2 * 3 + q];
            for (int r = 0; r < 3; ++r)
                for (int q = 0; q < 3; ++q) a_Rw[r * 3 + q] = BA[r * 3 + 0] * BR[q][0] + BA[r * 3 + 1] * BR[q][1] + BA[r * 3 + 2] * BR[q][2];
            const float Bt[3] = { B.translate.x, B.translate.y, B.translate.z };
            for (int r = 0; r < 3; ++r)
                a_tw[r] = Bt[r] - (a_Rw[r * 3 + 0] * Bt[0] + a_Rw[r * 3 + 1] * Bt[1] + a_Rw[r * 3 + 2] * Bt[2]) +
                          (BR[r][0] * tM[0] + BR[r][1] * tM[1] + BR[r][2] * tM[2]) * B.scale;
            for (int k = 0; k < 9; ++k) if (!std::isfinite(a_Rw[k])) return false;
            for (int k = 0; k < 3; ++k) if (!std::isfinite(a_tw[k])) return false;
            return true;
        }

        const char* PvJointLabel(int a_joint)
        {
            const char* n = ObjectHold::PivTurnJointName(a_joint);
            if (std::strcmp(n, "hipL") == 0) return "hip L";
            if (std::strcmp(n, "hipR") == 0) return "hip R";
            return n;
        }
        const char* PvGateText(int a_st)
        {
            switch (a_st) {
            case ObjectHold::kPtNoJoint:   return "no joint in the world (PLANCK added her seated, or her ragdoll lacks it)";
            case ObjectHold::kPtNoCapture: return "waiting for PivGuard's capture (its first check of this ragdoll takes it)";
            case ObjectHold::kPtNaN:       return "not a number";
            case ObjectHold::kPtKnobJoint: return "PivFix knob joint enabled on it - Part C refused (PivFixApply would rewrite the same pivot)";
            case ObjectHold::kPtShoulder:  return "a shoulder - clavicle follow owns it";
            default:                       return "?";
            }
        }
    }
    static bool TurnMirrorHeld() { return s_tmHeld.load(std::memory_order_relaxed); }
    static void TurnMirrorClear()
    {
        std::lock_guard<std::mutex> lk(s_tmMx);
        s_tm.clear();
        s_tmHeld.store(false, std::memory_order_relaxed);
        s_tmStampN.store(0, std::memory_order_relaxed);
        s_tmWin.clear();
        s_tmWinHad = false;
        s_tmWinT0  = -1.f;
        {

            std::lock_guard<std::mutex> lkp(s_pvMx);
            s_pv.clear();
            s_pvPelvN.store(0, std::memory_order_relaxed);
            s_pvLiveN.store(0, std::memory_order_relaxed);
        }
        s_chopNode.clear();
    }

    void CacheRootSweep()
    {
        auto cur3D = [](std::uint32_t a_id) -> const void* {
            auto* a = RE::TESForm::LookupByID<RE::Actor>(a_id);
            return (a && a->Is3DLoaded()) ? static_cast<const void*>(a->Get3D()) : nullptr;
        };
        for (auto& [id, c] : s_confCache)
            if (PassengerRule::SweepLetsGo(c.rootHold.get(), cur3D(id))) {
                RetireRootHold(c.rootHold);
                c.rootHold.reset();
                c.root = nullptr;
            }
        for (auto& [id, c] : s_chopNode)
            if (PassengerRule::SweepLetsGo(c.rootHold.get(), cur3D(id))) {
                RetireRootHold(c.rootHold);
                c.rootHold.reset();
                c.root = nullptr;
            }
        std::vector<std::pair<std::uint32_t, const void*>> held;
        {
            std::lock_guard<std::mutex> lk(s_tmMx);
            for (const auto& [id, r] : s_tm)
                if (r.rootHold) held.emplace_back(id, r.rootHold.get());
        }
        if (held.empty()) return;
        for (auto& h : held) h.second = PassengerRule::SweepLetsGo(h.second, cur3D(h.first)) ? h.second : nullptr;
        std::lock_guard<std::mutex> lk(s_tmMx);
        for (const auto& [id, was] : held) {
            if (!was) continue;
            auto it = s_tm.find(id);
            if (it == s_tm.end() || it->second.rootHold.get() != was) continue;
            RetireRootHold(it->second.rootHold);
            it->second.rootHold.reset();
            it->second.root = nullptr;
        }
    }

    static std::string TmGapLine(RE::Actor* a_actor, RE::hkbRagdollDriver* driver, std::uint32_t id, const TmRec& r, const RE::NiAVObject* root,
                                 int sit, float z, const std::string& helpTxt, const char* tag, const std::string& a_resTxt, const std::string& a_pvTxt,
                                 bool a_pvMoved)
    {
        float       S   = 1.f;
        const bool  sOk = HeelWorldScaleOf(r.npc, root, S);
        std::string furn = "none";
        if (auto fr = a_actor->GetOccupiedFurniture().get(); fr) {
            const char* fnm = fr->GetName();
            furn = (fnm && *fnm) ? std::string(fnm) : fmt::format("{:08X}", fr->GetFormID());
        }
        std::string gaps;
        const auto  itC = s_confCache.find(id);
        const ConfCache* cc = itC != s_confCache.end() ? &itC->second : nullptr;
        if (!cc || cc->n <= 0 || cc->root != root || cc->ragdoll != driver->ragdoll)
            gaps = "no live mapper aFromB for her yet (no pose-conform map of her current 3D / ragdoll)";
        else if (!cc->aOk || !cc->rtFamily)
            gaps = fmt::format("no live mapper aFromB for her ({})", !cc->aOk ? cc->aWhy : "her skeleton is not an RT-baked family");
        else {
            for (int k = 0; k < kGapN; ++k) {
                int i = -1;
                for (int j = 0; j < cc->n && j < kConfMaxBones; ++j)
                    if (cc->node[j] && cc->name[j] && std::strcmp(cc->name[j], kGapNode[k]) == 0) {
                        i = j;
                        break;
                    }
                std::string   one;
                RE::NiMatrix3 Rb;
                RE::NiPoint3  Pb;
                const int     got = i >= 0 ? TmBodyOf(cc->node[i], Rb, Pb) : 0;
                if (i < 0) one = "no body in her map";
                else if (got == 0) one = "no body";
                else if (got == -1) one = "body out of her physics world";
                else if (got < 0) one = "body not a number";
                else {
                    const RE::NiTransform& W  = cc->node[i]->world;
                    const float            s  = W.scale;
                    const float            at[3] = { cc->aT[i][0] * s, cc->aT[i][1] * s, cc->aT[i][2] * s };
                    const RE::NiPoint3     Pt{ W.translate.x + W.rotate.entry[0][0] * at[0] + W.rotate.entry[0][1] * at[1] + W.rotate.entry[0][2] * at[2],
                                               W.translate.y + W.rotate.entry[1][0] * at[0] + W.rotate.entry[1][1] * at[1] + W.rotate.entry[1][2] * at[2],
                                               W.translate.z + W.rotate.entry[2][0] * at[0] + W.rotate.entry[2][1] * at[1] + W.rotate.entry[2][2] * at[2] };
                    RE::NiMatrix3 A;
                    for (int rr = 0; rr < 3; ++rr)
                        for (int c = 0; c < 3; ++c) A.entry[rr][c] = cc->aR[i][rr * 3 + c];
                    const RE::NiMatrix3 Rt = Mat3Mul(W.rotate, A);
                    RE::NiMatrix3       D;
                    for (int rr = 0; rr < 3; ++rr)
                        for (int c = 0; c < 3; ++c)
                            D.entry[rr][c] = Rt.entry[0][rr] * Rb.entry[0][c] + Rt.entry[1][rr] * Rb.entry[1][c] + Rt.entry[2][rr] * Rb.entry[2][c];
                    const float dx = Pb.x - Pt.x, dy = Pb.y - Pt.y, dz = Pb.z - Pt.z;
                    const float du = std::sqrt(dx * dx + dy * dy + dz * dz);
                    one = fmt::format("{:.2f} u (/ S {:.2f}; z {:+.2f}) / {:.1f} deg", du, (sOk && S > 1e-4f) ? du / S : du, dz, TmAngleDeg(D));
                }
                gaps += fmt::format("{}{} {}", k ? ", " : "", kGapShort[k], one);
            }
        }
        const int st = TurnMirrorStateCode();
        return fmt::format("HFGAP {:08X} '{}'{} sit={}({}) '{}' | root node {:+.2f} u x scale {} = {} u in the world | helpers {} | BODY vs NODE o "
                           "aFromB (her live mapper's bind offset): {} | drive bias now {:+.2f} u in the world | joint residual expected{}: {} | joints: {} | "
                           "knobs turnMirror {} (write {}) | heelFixSigned {} heelFixScaled {} -> acting as signed {} scaled {} | turnMirrorLog 1 | "
                           "turnMirrorPivots {} turnMirrorChop {} turnMirrorLift {} turnMirrorPelvisWc {}",
                           id, r.name, tag, sit, FurnSitName(sit), furn, z, sOk ? fmt::format("{:.3f}", S) : std::string("n/a"),
                           sOk ? fmt::format("{:+.2f}", z * S) : std::string("n/a"), helpTxt, gaps, GetHeelDriveBias() / kConfHavokScale,
                           a_pvMoved ? " ~0 - Part C moved the joints (without Part C it would be)" : " (Part C)", a_resTxt, a_pvTxt,
                           ObjectHold::TurnMirrorKnobOn() ? 1 : 0,
                           st == 1 ? "ON" : st == 2 ? "OFF - Heels Fix not installed" : st == 3 ? "OFF - bHeelsFixFollow 0" : "OFF",
                           ObjectHold::HeelFixSignedOn() ? 1 : 0, ObjectHold::HeelFixScaledOn() ? 1 : 0, HfSignedEff() ? 1 : 0, HfScaledEff() ? 1 : 0,
                           ObjectHold::TurnMirrorPivotsKnobOn() ? 1 : 0, ObjectHold::TurnMirrorChopKnobOn() ? 1 : 0, ObjectHold::TurnMirrorLiftKnobOn() ? 1 : 0,
                           ObjectHold::TurnMirrorPelvisWcKnobOn() ? 1 : 0);
    }

    static std::string TmResidualTxt(const TmRec& r, std::uint32_t a_mask, const float* a_deg, const RE::NiAVObject* a_root)
    {
        if (!a_mask) return "none";
        float S = 1.f;
        HeelWorldScaleOf(r.npc, a_root, S);
        std::string s;
        for (int b = 0; b < kTmBones; ++b) {
            if (!((a_mask >> b) & 1u) || !r.node[b]) continue;
            const float t   = r.node[b]->local.translate.Length();
            const float res = 2.f * t * S * std::sin(0.5f * a_deg[b] * 0.0174532925f);

            s += fmt::format("{}{} {:.1f} u (/ S {:.1f})", s.empty() ? "" : ", ", kTmShort[b], res, S > 1e-4f ? res / S : res);
        }
        return s.empty() ? std::string("none") : s;
    }

    struct TmLine {
        std::string text;
        bool        cadence{ false };
    };

    static void TurnPivotsPre(RE::Actor* actor, RE::hkbRagdollDriver* driver, std::uint32_t id, const PvIn& a_pv)
    {
        ObjectHold::PivTurnSpec specs[kPvMax];
        ObjectHold::PivTurnOut  outs[kPvMax];
        int                     n = 0;
        if (a_pv.on)
            for (int i = 0; i < a_pv.n && n < kPvMax; ++i) specs[n++] = a_pv.j[i].spec;
        ObjectHold::PivTurnTally tally;
        ObjectHold::PivTurnDrive(actor, driver ? static_cast<const void*>(driver->ragdoll) : nullptr, specs, n, outs, tally);
        const float              nowS   = ArmNowSeconds();
        const bool               logOn  = ObjectHold::TurnMirrorLogOn();
        std::vector<TmLine>      lines;
        {
            std::lock_guard<std::mutex> lk(s_pvMx);
            auto it = s_pv.find(id);
            if (it == s_pv.end()) {
                if (!tally.owned && !tally.restored && !tally.lost && !a_pv.pelv && n == 0 && a_pv.gated.empty()) return;
                it = s_pv.emplace(id, PvRec{}).first;
            }
            PvRec&     r       = it->second;
            const bool wasLive = r.saidOwned != 0 || r.pelvOn;
            if (r.name.empty()) {
                if (!a_pv.name.empty()) r.name = a_pv.name;
                else if (const char* nm = actor->GetDisplayFullName(); nm) r.name = nm;
            }

            std::string sitTxt;
            auto        sitT = [&]() -> const std::string& {
                if (sitTxt.empty()) {
                    sitTxt = fmt::format("sit={}({})", a_pv.sit, FurnSitName(a_pv.sit));
                    if (a_pv.sit != 0)
                        if (auto fr = actor->GetOccupiedFurniture().get(); fr) {
                            const char* fnm = fr->GetName();
                            sitTxt += fmt::format(" '{}'", (fnm && *fnm) ? std::string(fnm) : fmt::format("{:08X}", fr->GetFormID()));
                        }
                }
                return sitTxt;
            };
            auto why = [&]() -> std::string { return a_pv.why ? std::string(a_pv.why) : a_pv.whyOwn; };

            if (a_pv.gated != r.saidGated) {
                if (!a_pv.gated.empty())
                    lines.push_back({ fmt::format("TURNPIV {:08X} '{}' GATED: {} - those joints stay baked | {}", id, r.name, a_pv.gated, sitT()) });
                r.saidGated = a_pv.gated;
            }

            std::uint32_t movedM = 0, gatedM = 0;
            for (int i = 0; i < n; ++i) {
                const int jt = specs[i].joint;
                if (jt < 0 || jt >= 17) continue;
                if (outs[i].st == ObjectHold::kPtMoved) {
                    movedM |= 1u << jt;
                    r.saidGate[jt] = 0;
                    continue;
                }
                gatedM |= 1u << jt;
                if (r.saidGate[jt] != outs[i].st + 1) {
                    lines.push_back({ fmt::format("TURNPIV {:08X} '{}' GATED {}: {} | {}", id, r.name, PvJointLabel(jt), PvGateText(outs[i].st), sitT()) });
                    r.saidGate[jt] = outs[i].st + 1;
                }
            }
            for (int jt = 0; jt < 17; ++jt)
                if (!(((movedM | gatedM) >> jt) & 1u)) r.saidGate[jt] = 0;

            {
                std::string edgeFresh, edgeJump;
                for (int i = 0; i < n; ++i) {
                    if (outs[i].st != ObjectHold::kPtMoved) continue;
                    if (outs[i].fresh)
                        edgeFresh += fmt::format("{}{} joint moved {:.2f} u", edgeFresh.empty() ? "" : ", ", PvJointLabel(specs[i].joint), outs[i].movedU);
                    else if (outs[i].stepU >= kPvEdgeU)
                        edgeJump += fmt::format("{}{} joint jumped {:.2f} u (now {:.2f} u from baked)", edgeJump.empty() ? "" : ", ",
                                                PvJointLabel(specs[i].joint), outs[i].stepU, outs[i].movedU);
                }
                if (!edgeFresh.empty())
                    lines.push_back({ fmt::format("TURNPIV {:08X} EDGE: {} in one frame (with Heels Fix's own snap of her drawn body - nothing smoothed, his "
                                                  "rule) | '{}' {}", id, edgeFresh, r.name, sitT()) });
                if (!edgeJump.empty())
                    lines.push_back({ fmt::format("TURNPIV {:08X} EDGE: {} between two of her drives (Heels Fix's turn jumped while she sits - followed in "
                                                  "full, nothing smoothed) | '{}' {}", id, edgeJump, r.name, sitT()) });
            }

            bool moved = false;
            for (int i = 0; i < n; ++i)
                if (outs[i].st == ObjectHold::kPtMoved && std::fabs(outs[i].movedU - r.saidU[specs[i].joint]) > kPvSayU) moved = true;
            const std::uint32_t vanished = r.saidOwned & ~tally.owned & ~tally.restored & ~tally.lost;
            auto backTxt = [&]() {
                std::string s;
                for (int jt = 0; jt < 17; ++jt)
                    if ((tally.restored >> jt) & 1u) s += fmt::format("{}{} {:.2f} u", s.empty() ? "" : ", ", PvJointLabel(jt), tally.restoredU[jt]);
                return s;
            };
            auto jointList = [&](std::uint32_t a_m) {
                std::string s;
                for (int jt = 0; jt < 17; ++jt)
                    if ((a_m >> jt) & 1u) s += fmt::format("{}{}", s.empty() ? "" : ", ", PvJointLabel(jt));
                return s;
            };
            auto backWhy = [&]() -> std::string {
                if (const std::string w = why(); !w.empty()) return w;
                if (a_pv.notTurned) return "the turn mirror did not turn " + TmBoneList(a_pv.notTurned, nullptr) + " this drive";
                if (gatedM || !a_pv.gated.empty()) return "a gate per joint (its GATED line)";
                return "her bone is no longer below a turned Heels Fix helper";
            };
            if (tally.owned && (tally.owned != r.saidOwned || moved)) {
                std::string js;
                for (int i = 0; i < n; ++i) {
                    if (outs[i].st != ObjectHold::kPtMoved) continue;
                    const PvJoint* J = nullptr;
                    for (int k = 0; k < a_pv.n; ++k)
                        if (a_pv.j[k].spec.joint == specs[i].joint) J = &a_pv.j[k];
                    js += fmt::format("{}{} {:.2f} u ({})", js.empty() ? "" : " | ", PvJointLabel(specs[i].joint), outs[i].movedU, J ? J->helpTxt : std::string("?"));
                }
                std::string parents;
                for (int jt = 0; jt < 17; ++jt)
                    if ((tally.owned >> jt) & 1u) {
                        const std::string p = ObjectHold::PivTurnParentNode(jt);
                        if (parents.find(p) == std::string::npos) parents += (parents.empty() ? "" : " / ") + p;
                    }
                const std::string bk = backTxt();
                lines.push_back({ fmt::format("TURNPIV {:08X} '{}' ON: joints moved with Heels Fix's turn - {} | parent side only ({} body), child side as "
                                              "baked | PivGuard now guards the moved value | parent frame: {} | {}{}{}",
                                              id, r.name, js, parents,
                                              a_pv.mapper ? "her live mapper's aFromB" : "her node (no validated aFromB - her conform's own rule)", sitT(),
                                              bk.empty() ? std::string() : fmt::format(" | back to baked: {} ({})", bk, backWhy()),
                                              vanished ? fmt::format(" | let go without a write: {} (her ragdoll was rebuilt - the new one is baked)", jointList(vanished))
                                                       : std::string()) });
                for (int jt = 0; jt < 17; ++jt) r.saidU[jt] = 0.f;
                for (int i = 0; i < n; ++i)
                    if (outs[i].st == ObjectHold::kPtMoved) r.saidU[specs[i].joint] = outs[i].movedU;
                r.saidOwned = tally.owned;
            } else if (!tally.owned && r.saidOwned) {
                const std::string bk   = backTxt();
                const std::string lost = jointList(tally.lost);
                lines.push_back({ fmt::format("TURNPIV {:08X} '{}' OFF: {} joint(s) back to their baked place ({}){}{}{} | {}", id, r.name,
                                              TmCount(tally.restored), backWhy(), bk.empty() ? std::string() : " - " + bk + " in one frame",
                                              lost.empty() ? std::string() : " | not written back: " + lost + " (the joint does not resolve any more: her ragdoll is gone - the next one is built baked)",
                                              vanished ? fmt::format(" | let go without a write: {} (her ragdoll was rebuilt meanwhile - a new ragdoll is baked: "
                                                                     "nothing to write back)", jointList(vanished)) : std::string(),
                                              sitT()) });
                r.saidOwned = 0;
                for (float& u : r.saidU) u = 0.f;
            }

            if (logOn) {
                if (tally.owned) {
                    std::string js;
                    for (int i = 0; i < n; ++i)
                        if (outs[i].st == ObjectHold::kPtMoved) js += fmt::format("{}{} {:.2f} u", js.empty() ? "" : ", ", PvJointLabel(specs[i].joint), outs[i].movedU);
                    r.gapTxt = "moved (Part C) " + js;
                } else
                    r.gapTxt = "baked (" + backWhy() + ")";
            }

            if (a_pv.pelv) {
                r.pelvRoot  = a_pv.root;
                r.pelvRoot2 = a_pv.root2;
                r.pelvEpoch = a_pv.epoch;
                r.pelvCme   = a_pv.pelvCme;
                r.pelvDeg  = a_pv.pelvDeg;
            }
            if (a_pv.pelv != r.pelvOn) {
                if (a_pv.pelv) s_pvPelvN.fetch_add(1, std::memory_order_relaxed);
                else s_pvPelvN.fetch_sub(1, std::memory_order_relaxed);
                r.pelvOn = a_pv.pelv;
                if (!a_pv.pelv) { r.pelvCme = nullptr; r.pelvRoot = r.pelvRoot2 = nullptr; r.pelvEpoch = 0; }
            }
            if (a_pv.pelv && (r.pelvSaid != 1 || std::fabs(a_pv.pelvDeg - r.pelvSaidDeg) > kTmSayDeg)) {
                lines.push_back({ fmt::format("TURNPIV {:08X} '{}' PELVIS WC ON: her pelvis World Collider row (every copy: her PCW, the Havok rigs, the "
                                              "ghosts) turns with CME Pelvis [Pelv] {:.1f} deg about its origin = her drawn butt; her Havok pelvis stays rigid "
                                              "(turnMirrorPelvisWc) | {}", id, r.name, a_pv.pelvDeg, sitT()) });
                r.pelvSaid    = 1;
                r.pelvSaidDeg = a_pv.pelvDeg;
            } else if (!a_pv.pelv && r.pelvSaid == 1) {
                lines.push_back({ fmt::format("TURNPIV {:08X} '{}' PELVIS WC OFF: her pelvis World Collider row back on her rigid pelvis copy ({}) | {}", id,
                                              r.name, a_pv.pelvWhy ? a_pv.pelvWhy : "?", sitT()) });
                r.pelvSaid = 0;
            }

            ++r.cDrives;
            for (int jt = 0; jt < 17; ++jt)
                if ((movedM >> jt) & 1u) ++r.cMovedJ[jt];
            r.cRestored += static_cast<std::uint32_t>(TmCount(tally.restored));
            r.cHeals += tally.heals;
            r.cGated += static_cast<std::uint32_t>(TmCount(gatedM));
            if (tally.owned) r.winHad = true;
            if (r.winT0 < 0.f) r.winT0 = nowS;
            else if (nowS - r.winT0 >= kTmWinS) {
                if (r.winHad) {
                    std::string mj;
                    for (int jt = 0; jt < 17; ++jt)
                        if (r.cMovedJ[jt]) mj += fmt::format("{}{} {}", mj.empty() ? "" : " / ", PvJointLabel(jt), r.cMovedJ[jt]);
                    lines.push_back({ fmt::format("TURNPIV COUNT {:08X} '{}' ({:.0f} s): {} drive(s), moved {} | {} restored, PivGuard healed toward the turn "
                                                  "{}, gated {} | her pelvis World Collider posed on CME Pelvis's turn {} frame(s)",
                                                  id, r.name, nowS - r.winT0, r.cDrives, mj.empty() ? std::string("none") : mj, r.cRestored, r.cHeals,
                                                  r.cGated, r.cPelv), true });
                }
                r.cDrives = r.cRestored = r.cHeals = r.cGated = r.cPelv = 0;
                for (auto& v : r.cMovedJ) v = 0;
                r.winHad = tally.owned != 0;
                r.winT0  = nowS;
            }
            const bool isLive = r.saidOwned != 0 || r.pelvOn;
            if (isLive && !wasLive) s_pvLiveN.fetch_add(1, std::memory_order_relaxed);
            else if (!isLive && wasLive) s_pvLiveN.fetch_sub(1, std::memory_order_relaxed);
        }
        for (const auto& l : lines) {
            if (l.cadence && !logOn) logger::debug("{}", l.text);
            else logger::info("{}", l.text);
        }
    }

    static void TurnPivotsRelease(RE::Actor* actor, RE::hkbRagdollDriver* driver, std::uint32_t id, const char* a_why)
    {
        PvIn pv;
        pv.run     = true;
        pv.on      = false;
        pv.why     = a_why;
        pv.pelvWhy = a_why;
        if (auto* st = actor->AsActorState()) pv.sit = static_cast<int>(st->GetSitSleepState());
        TurnPivotsPre(actor, driver, id, pv);
    }

    static bool TurnPivotsHeld() { return ObjectHold::PivTurnAny() || s_pvLiveN.load(std::memory_order_relaxed) != 0; }

    static bool TurnPivotsMine(std::uint32_t a_id)
    {
        if (ObjectHold::PivTurnOwns(a_id)) return true;
        if (s_pvLiveN.load(std::memory_order_relaxed) == 0) return false;
        std::lock_guard<std::mutex> lk(s_pvMx);
        const auto it = s_pv.find(a_id);
        return it != s_pv.end() && (it->second.saidOwned != 0 || it->second.pelvOn);
    }

    bool TurnMirrorPelvisWcAny() { return s_pvPelvN.load(std::memory_order_relaxed) != 0; }
    bool TurnMirrorPelvisWc(std::uint32_t a_id, const void* a_root3D, float a_Rw[9], float a_tw[3])
    {
        if (s_pvPelvN.load(std::memory_order_relaxed) == 0 || !a_Rw || !a_tw || !TurnMirrorPelvisWcOn()) return false;

        const std::uint64_t pvEp = PpbEpoch::Peek(a_id, a_root3D);
        std::lock_guard<std::mutex> lk(s_pvMx);
        const auto it = s_pv.find(a_id);
        if (it == s_pv.end()) return false;
        PvRec& r = it->second;
        if (!r.pelvOn || !r.pelvCme || !a_root3D || (r.pelvRoot != a_root3D && r.pelvRoot2 != a_root3D) || r.pelvEpoch != pvEp) return false;
        const RE::NiTransform& L = r.pelvCme->local;
        if (!(TmAngleDeg(L.rotate) >= kTmTurnDeg)) return false;
        std::string w2;
        if (!TmCleanRot(L, w2)) return false;
        RE::NiAVObject* const h[1] = { r.pelvCme };
        if (!TmHelperMotion(h, 1, a_Rw, a_tw)) return false;
        ++r.cPelv;
        return true;
    }

    static void TurnMirrorPre(RE::Actor* actor, RE::hkbRagdollDriver* driver, void* generatorOutputRaw, std::uint32_t id)
    {
        const bool             writeOn = TurnMirrorWriteOn();
        const bool             logOn   = ObjectHold::TurnMirrorLogOn();
        const bool             dry     = logOn && !writeOn;
        auto*                  root    = actor->Get3D();
        auto*                  ch      = driver->character;
        const RE::hkaSkeleton* skel    = (ch && ch->setup) ? ch->setup->animationSkeleton.get() : nullptr;

        const bool pvMine = TurnPivotsHeld() && TurnPivotsMine(id);
        if (!root || !skel) {
            if (pvMine) TurnPivotsRelease(actor, driver, id, "her 3D or animation skeleton is not readable this drive");
            return;
        }
        if (!writeOn && pvMine)
            TurnPivotsRelease(actor, driver, id, ObjectHold::TurnMirrorKnobOn() ? "the turn mirror's write is off (Heels Fix absent or bHeelsFixFollow 0)"
                                                                                : "the turn mirror's write is off (turnMirror 0)");

        std::string pvGap;
        bool        pvMovedNow = false;
        if (logOn) {
            std::lock_guard<std::mutex> lkp(s_pvMx);
            if (const auto itp = s_pv.find(id); itp != s_pv.end()) {
                pvGap      = itp->second.gapTxt;
                pvMovedNow = itp->second.saidOwned != 0;
            }
        }
        if (pvGap.empty())
            pvGap = TurnMirrorPivotsOn() ? std::string("baked (no joint moved for her yet)")
                                         : fmt::format("baked (turnMirrorPivots {} / the write {})", ObjectHold::TurnMirrorPivotsKnobOn() ? 1 : 0,
                                                       writeOn ? "on" : "off");
        PvIn pv;
        const std::uint64_t tmEp        = PpbEpoch::Of(id, root, driver->ragdoll, "the turn mirror");
        std::uint64_t       tmCaughtWas = 0;
        auto*      gen   = reinterpret_cast<Hkb::GeneratorOutput*>(generatorOutputRaw);
        auto*      hdr   = Hkb::GetHeader(gen, Hkb::TRACK_POSE);
        auto*      pose  = (hdr && hdr->numData > 0) ? reinterpret_cast<RE::hkQsTransform*>(Hkb::GetData(gen, hdr)) : nullptr;
        const int  nPose = pose ? static_cast<int>(hdr->numData) : 0;
        const bool onFr  = hdr && hdr->onFraction > 0.f;
        auto*      pl    = ch ? reinterpret_cast<RE::hkQsTransform*>(ch->poseLocal) : nullptr;
        const int  nPl   = (ch && pl) ? static_cast<int>(ch->numPoseLocal) : 0;
        int        sit = 0, knock = 0;
        if (auto* st = actor->AsActorState()) {
            sit   = static_cast<int>(st->GetSitSleepState());
            knock = static_cast<int>(st->GetKnockState());
        }
        const bool ragdolled = actor->IsInRagdollState();
        int        ours      = -1;
        if (auto itC = s_confCache.find(id);
            itC != s_confCache.end() && itC->second.n > 0 && itC->second.root == root && itC->second.ragdoll == driver->ragdoll && itC->second.epoch == tmEp)
            ours = itC->second.oursPPB ? 1 : 0;

        const bool               confW = t_conf.armed && t_conf.write && t_conf.formId == id;
        const std::uint64_t      fn    = PerfSys::FrameNo();
        const float              nowS  = ArmNowSeconds();
        const float              biasU = GetHeelDriveBias() / kConfHavokScale;
        std::vector<TmLine>      lines;
        {
            std::lock_guard<std::mutex> lk(s_tmMx);
            auto it = s_tm.find(id);
            if (it == s_tm.end()) {
                if (!writeOn && !logOn) return;
                it = s_tm.emplace(id, TmRec{}).first;
            }
            s_tmHeld.store(true, std::memory_order_relaxed);
            TmRec& r = it->second;

            const bool tmSame = r.root == static_cast<const void*>(root) && r.skel == static_cast<const void*>(skel) && r.rag == static_cast<const void*>(driver->ragdoll);
            if (EpochRule::CaughtNote(tmSame, r.epoch, tmEp)) tmCaughtWas = r.epoch;
            if (!EpochRule::Same(tmSame, r.epoch, tmEp)) {
                TmResolve(r, actor, root, skel, driver->ragdoll);
                r.epoch = tmEp;
            }
            const bool had = (r.w.trkMask | r.w.plMask) != 0;
            r.dry = dry;
            if (sit != r.sitPrev) {
                r.sitPrev   = sit;
                r.sitSinceS = nowS;
            }
            const float sitFor = nowS - r.sitSinceS;

            std::uint32_t hfMask = 0;
            for (int k = 0; k < kTmHf; ++k) {
                r.hfDeg[k] = 0.f;
                RE::NiAVObject* h = r.hf[k];
                if (!h) continue;
                const float d = TmAngleDeg(h->local.rotate);
                if (std::isfinite(d) && d >= kTmTurnDeg) {
                    r.hfDeg[k] = d;
                    hfMask |= 1u << k;
                }
            }
            r.hfOn    = hfMask != 0;
            r.hfFrame = fn;
            r.hfRootZ = r.npc ? r.npc->local.translate.z : 0.f;
            auto hfText = [&]() {
                std::string s;
                for (int k = 0; k < kTmHf; ++k)
                    if ((hfMask >> k) & 1u) s += fmt::format("{}{} {:.1f} deg", s.empty() ? "" : ", ", kTmHfNode[k], r.hfDeg[k]);
                return s.empty() ? std::string("none turned") : s;
            };

            bool holdCut = false;
            int  cutIx   = -1;
            if (writeOn && pose && nPose > 0) {
                for (int b = 0; b < kTmBones; ++b)
                    if ((((r.hfBones | r.w.trkMask | r.w.plMask) >> b) & 1u) && r.anim[b] >= nPose && r.anim[b] > cutIx) cutIx = r.anim[b];
                holdCut = cutIx >= 0 && (had || pvMine);
            }
            if (holdCut) {
                if (!r.holdOn) {
                    r.holdOn = true;
                    r.holdN  = 0;
                    lines.push_back({ fmt::format("TURNMIRROR HOLD {:08X} '{}': her pose track is CUT DOWN to {} bone(s) this drive (her bone index {} lies outside "
                                                  "it: the game's level of detail) - nothing written, nothing let go: her turned bytes ({} bone(s)), Part C's moved "
                                                  "joints and PivGuard's target stay as her last full drive left them | {}",
                                                  id, r.name, nPose, cutIx, TmCount(r.w.trkMask | r.w.plMask), hfText()) });
                }
                ++r.holdN;
                ++r.wHeld;
            } else if (r.holdOn) {
                r.holdOn = false;
                lines.push_back({ fmt::format("TURNMIRROR HOLD END {:08X} '{}': her pose track is whole again ({} bones) after {} cut-down drive(s) - the turn "
                                              "mirror runs as before", id, r.name, nPose, r.holdN) });
            }

            std::uint32_t carried = 0, want = 0, refused = 0;
            float         degW[kTmBones] = {};
            const char*   gate = nullptr;
            std::string   refTxt;
            if (!holdCut && (writeOn || had)) {
                float qO[kTmBones][4] = {};
                if (writeOn && hfMask) {

                    if (!pose || nPose <= 0) gate = "no pose track this drive";
                    else if (!onFr) gate = "her pose track is switched off this drive (onFraction 0)";
                    else if (ours == 0) gate = "not a PPB skeleton";
                    else if (ours < 0) gate = "her PPB-skeleton gate is not known yet (no pose-conform map of her current 3D / ragdoll)";
                    else if (ragdolled) gate = "her ragdoll state (knocked down)";
                    else if (knock != 0) gate = "her knock state is not Normal (getting up / knocked)";
                    else if (IsStatuePose(id)) gate = "the statue";
                    else if (!confW) gate = "her pose conform does not write this drive (a werewolf, a child at poseConformKids 0, or poseConform 0) - the mirror's joint origins come from it";

                    for (int b = 0; b < kTmBones; ++b) {
                        if (!((r.hfBones >> b) & 1u)) continue;
                        RE::NiMatrix3 O;
                        for (int rr = 0; rr < 3; ++rr)
                            for (int c = 0; c < 3; ++c) O.entry[rr][c] = rr == c ? 1.f : 0.f;
                        bool        ok = true, turnedHf = false;
                        std::string why;
                        for (int k = 0; k < r.nHelp[b] && ok; ++k) {
                            RE::NiAVObject* h = r.help[b][k];
                            std::string     w2;
                            if (!TmCleanRot(h->local, w2)) {
                                ok  = false;
                                why = fmt::format("{}: {}", h->name.c_str(), w2);

                                if (w2 == "not a number" && r.isHf[b][k]) {
                                    float       Sn = 1.f;
                                    const bool  sOkN = HeelWorldScaleOf(r.npc, root, Sn);
                                    std::string fn2  = "none";
                                    if (auto fr = actor->GetOccupiedFurniture().get(); fr) {
                                        const char* fnm = fr->GetName();
                                        fn2 = (fnm && *fnm) ? std::string(fnm) : fmt::format("{:08X}", fr->GetFormID());
                                    }
                                    why += fmt::format(" - Heels Fix wrote a turn with no answer for her size here (furniture '{}', sit={}({}), her scale {}): "
                                                       "its own formula leaves -1..1 (HB3 D.1) - its drawn body is Heels Fix's problem, nothing sane to follow",
                                                       fn2, sit, FurnSitName(sit), sOkN ? fmt::format("{:.3f}", Sn) : std::string("n/a"));
                                }
                                break;
                            }
                            const float d = TmAngleDeg(h->local.rotate);
                            if (d >= kTmTurnDeg) {
                                if (!r.isHf[b][k]) {
                                    ok  = false;
                                    why = fmt::format("not Heels Fix's node: {} {:.1f} deg", h->name.c_str(), d);
                                    break;
                                }
                                turnedHf = true;
                            }
                            O = Mat3Mul(O, h->local.rotate);
                        }
                        if (ok && !turnedHf) continue;
                        if (ok) {
                            degW[b] = TmAngleDeg(O);
                            TmQLoad(QuatFromMatrix(O), qO[b]);
                            if (!TmQUnit(qO[b])) {
                                ok  = false;
                                why = "her turn is not a number";
                            }
                        }
                        if (ok && (r.anim[b] < 0 || r.anim[b] >= nPose)) {
                            ok  = false;
                            why = r.anim[b] < 0 ? std::string("no such bone in her animation skeleton")
                                                : fmt::format("her bone index {} is outside her pose track ({} bones)", r.anim[b], nPose);
                        }
                        if (!ok) {
                            refused |= 1u << b;
                            refTxt += fmt::format("{}{} ({})", refTxt.empty() ? "" : ", ", kTmShort[b], why);
                            continue;
                        }
                        if (degW[b] >= kTmTurnDeg) want |= 1u << b;
                    }

                    if (!gate && want && r.conv == 0) {
                        std::uint32_t mine = 0;
                        for (int b = 0; b < kTmBones; ++b) {
                            const std::uint32_t bit = 1u << b;
                            const int           ix  = r.anim[b];
                            if (!((r.w.trkMask | r.w.plMask) & bit) || ix < 0 || ix >= nPose) continue;
                            if (((r.w.trkMask & bit) && std::memcmp(&pose[ix].rotation, r.w.trk[b], 16) == 0) ||
                                ((r.w.plMask & bit) && std::memcmp(&pose[ix].rotation, r.w.pl[b], 16) == 0))
                                mine |= bit;
                        }
                        std::string cl;
                        r.conv = TmConvCheck(r, pose, nPose, mine, cl);
                        if (r.conv != 0 || !r.convWaitSaid) {
                            lines.push_back({ fmt::format("TURNMIRROR CONV {:08X} '{}': {}", id, r.name, cl) });
                            if (r.conv == 0) r.convWaitSaid = true;
                        }
                    }
                    if (!gate && want && r.conv < 0)
                        gate = "CONV: her pose track and her drawn nodes read TRANSPOSED for her 3D (see the TURNMIRROR CONV line) - a write would turn her capsules the wrong way";
                    else if (!gate && want && r.conv == 0)
                        gate = "CONV: not known yet for her 3D (checked again at her next fresh pose)";
                }
                const bool go = writeOn && !gate;

                const std::uint32_t todo = (go ? want : 0u) | r.w.trkMask | r.w.plMask;
                bool                fresh = false, kept = false, viaCopy = false;
                for (int b = 0; b < kTmBones; ++b) {
                    const std::uint32_t bit = 1u << b;
                    if (!(todo & bit)) continue;
                    const int  ix   = r.anim[b];
                    const bool tIn  = pose && ix >= 0 && ix < nPose;
                    const bool pIn  = pl && ix >= 0 && ix < nPl;
                    const bool tHas = (r.w.trkMask & bit) != 0, pHas = (r.w.plMask & bit) != 0;
                    int        mT = 0, mP = 0;
                    if (tIn) {
                        if (tHas && std::memcmp(&pose[ix].rotation, r.w.trk[b], 16) == 0) mT = 1;
                        else if (pHas && std::memcmp(&pose[ix].rotation, r.w.pl[b], 16) == 0) mT = 2;
                    }
                    if (pIn) {
                        if (pHas && std::memcmp(&pl[ix].rotation, r.w.pl[b], 16) == 0) mP = 1;
                        else if (tHas && std::memcmp(&pl[ix].rotation, r.w.trk[b], 16) == 0) mP = 2;
                    }
                    float oT[4], oP[4];
                    std::memcpy(oT, r.w.qTrk[b], sizeof oT);
                    std::memcpy(oP, r.w.qPl[b], sizeof oP);
                    const bool wr = go && (want & bit);

                    if (mT) {
                        if (mT == 2) {
                            std::memcpy(r.w.trk[b], &pose[ix].rotation, 16);
                            std::memcpy(r.w.qTrk[b], oP, sizeof oP);
                            viaCopy = true;
                        }
                        r.w.trkMask |= bit;
                        kept = true;
                    } else if (wr && tIn) {
                        float in[4], out[4] = {};
                        TmQLoad(pose[ix].rotation, in);
                        if (TmQUnit(in)) TmQMul(qO[b], in, out);
                        if (!TmQUnit(in) || !TmQFinite(out)) {
                            r.w.trkMask &= ~bit;
                            ++r.wNaN;
                            if (!(refused & bit)) {
                                refused |= bit;
                                refTxt += fmt::format("{}{} (her animation's rotation is not a unit number - left as it is)", refTxt.empty() ? "" : ", ", kTmShort[b]);
                            }
                        } else {
                            TmQStore(pose[ix].rotation, out);
                            std::memcpy(r.w.trk[b], &pose[ix].rotation, 16);
                            std::memcpy(r.w.qTrk[b], qO[b], sizeof qO[b]);
                            r.w.trkMask |= bit;
                            fresh = true;
                            TmPivotsAfterWrite(r, b, qO[b]);
                        }
                    } else
                        r.w.trkMask &= ~bit;

                    if (mP) {
                        if (mP == 2) {
                            std::memcpy(r.w.pl[b], &pl[ix].rotation, 16);
                            std::memcpy(r.w.qPl[b], oT, sizeof oT);
                            viaCopy = true;
                        }
                        r.w.plMask |= bit;
                        kept = true;
                    } else if (wr && pIn) {
                        float in[4], out[4] = {};
                        TmQLoad(pl[ix].rotation, in);
                        if (TmQUnit(in)) TmQMul(qO[b], in, out);
                        if (!TmQUnit(in) || !TmQFinite(out)) {
                            r.w.plMask &= ~bit;
                            ++r.wNaN;
                        } else {
                            TmQStore(pl[ix].rotation, out);
                            std::memcpy(r.w.pl[b], &pl[ix].rotation, 16);
                            std::memcpy(r.w.qPl[b], qO[b], sizeof qO[b]);
                            r.w.plMask |= bit;
                        }
                    } else
                        r.w.plMask &= ~bit;
                }
                carried = r.w.trkMask;
                for (int b = 0; b < kTmBones; ++b)
                    if (((carried >> b) & 1u) && !(degW[b] > 0.f)) {
                        float q4[4];
                        std::memcpy(q4, r.w.qTrk[b], sizeof q4);
                        const float vn = std::sqrt(q4[0] * q4[0] + q4[1] * q4[1] + q4[2] * q4[2]);
                        degW[b] = 2.f * std::atan2(vn, std::fabs(q4[3])) * 57.2957795f;
                    }
                TmStampCount(had, r);

                if (r.wDrvFrame != fn) {
                    if (r.wDrvFrame != ~0ull && r.wPostFrame != r.wDrvFrame) ++r.wNoPost;
                    ++r.wFrames;
                    r.wDrvFrame = fn;
                }
                ++r.wDrives;
                if (carried) ++r.wTurn;
                if (fresh) ++r.wFresh;
                if (kept) {
                    ++r.wKept;
                    if (r.wLastFrame == fn) ++r.wKeptSecond;
                    if (viaCopy) ++r.wKeptViaCopy;
                }
                if (carried | r.w.plMask) r.wLastFrame = fn;
            }

            if (writeOn && !holdCut) {
                const bool pivOn  = TurnMirrorPivotsOn();
                const bool pelvOn = TurnMirrorPelvisWcOn();
                pv.run = (pivOn && hfMask) || (pelvOn && (hfMask & 1u)) || pvMine;
                if (pv.run) {
                    pv.name  = r.name;
                    pv.sit   = sit;
                    pv.root  = root;
                    pv.root2 = actor->Get3D(false);
                    pv.epoch = tmEp;
                    if (!pivOn) pv.why = ObjectHold::TurnMirrorPivotsKnobOn() ? "the turn mirror's write is off" : "turnMirrorPivots 0";
                    else if (!hfMask) pv.why = "Heels Fix's helpers read identity (she stood up, or Heels Fix cleared its correction)";
                    else if (gate) pv.whyOwn = std::string("the turn mirror is gated for her: ") + gate;
                    else if (!ObjectHold::PivGuardScopeActive())
                        pv.why = "PLANCK loosens her this drive (in combat with a weapon drawn, planckLoosenOurs 0, a child at poseConformKids 0, or "
                                 "PLANCK's setting call failed) - PLANCK moves her pivots itself";
                    else {
                        pv.on = true;
                        const ConfCache* cc = nullptr;
                        if (auto itC = s_confCache.find(id); itC != s_confCache.end() && itC->second.n > 0 && itC->second.root == root &&
                                                             itC->second.ragdoll == driver->ragdoll)
                            cc = &itC->second;
                        const bool ro = cc && ConfFixActive(*cc, root, driver->ragdoll);
                        pv.mapper     = ro;
                        for (int b = 0; b < kTmBones; ++b) {
                            if (!((r.hfBones >> b) & 1u)) continue;
                            const std::uint32_t bit = 1u << b;
                            if (!(carried & bit) || (refused & bit) || !(degW[b] >= kTmTurnDeg)) {
                                pv.notTurned |= bit;
                                continue;
                            }
                            const int jt = ObjectHold::PivTurnJointOf(kTmBone[b]);
                            if (jt < 0) {
                                pv.gated += fmt::format("{}{} (no joint of PPB's 17-joint table under it)", pv.gated.empty() ? "" : ", ", kTmShort[b]);
                                continue;
                            }
                            const char* pn = ObjectHold::PivTurnParentNode(jt);
                            int         ci = -1;
                            for (int i = 0; cc && i < cc->n && i < kConfMaxBones; ++i)
                                if (cc->node[i] && cc->name[i] && std::strcmp(cc->name[i], pn) == 0) {
                                    ci = i;
                                    break;
                                }
                            if (ci < 0) {
                                pv.gated += fmt::format("{}{} (her parent body's node '{}' is not in her conform map)", pv.gated.empty() ? "" : ", ",
                                                        PvJointLabel(jt), pn);
                                continue;
                            }
                            if (pv.n >= kPvMax) {
                                pv.gated += fmt::format("{}{} (more than {} joints in one drive)", pv.gated.empty() ? "" : ", ", PvJointLabel(jt), kPvMax);
                                continue;
                            }
                            PvJoint&                 J = pv.j[pv.n];
                            ObjectHold::PivTurnSpec& s = J.spec;
                            s                          = ObjectHold::PivTurnSpec{};
                            s.joint                    = jt;
                            if (!TmHelperMotion(r.help[b], r.nHelp[b], s.Rw, s.tw)) {
                                pv.gated += fmt::format("{}{} (Heels Fix's motion above it is not a number)", pv.gated.empty() ? "" : ", ", PvJointLabel(jt));
                                continue;
                            }
                            const RE::NiTransform& Pw = cc->node[ci]->world;
                            for (int rr = 0; rr < 3; ++rr)
                                for (int c = 0; c < 3; ++c) s.PR[rr * 3 + c] = Pw.rotate.entry[rr][c];
                            s.Pt[0] = Pw.translate.x;
                            s.Pt[1] = Pw.translate.y;
                            s.Pt[2] = Pw.translate.z;
                            s.S     = Pw.scale;
                            if (ro) {
                                std::memcpy(s.Q, cc->aR[ci], sizeof s.Q);
                                std::memcpy(s.a, cc->aT[ci], sizeof s.a);
                            }
                            J.bone = b;
                            J.helpTxt.clear();
                            for (int k = 0; k < r.nHelp[b]; ++k)
                                if (const float d = TmAngleDeg(r.help[b][k]->local.rotate); d >= kTmTurnDeg)
                                    J.helpTxt += fmt::format("{}{} {:.1f} deg", J.helpTxt.empty() ? "" : ", ", r.help[b][k]->name.c_str(), d);
                            ++pv.n;
                        }
                    }

                    if (!pelvOn) pv.pelvWhy = ObjectHold::TurnMirrorPelvisWcKnobOn() ? "the turn mirror's write is off" : "turnMirrorPelvisWc 0";
                    else if (!(hfMask & 1u)) pv.pelvWhy = "CME Pelvis [Pelv] reads identity (she stood up, or Heels Fix cleared its correction)";
                    else if (gate) pv.pelvWhy = "the turn mirror is gated for her (its GATED line)";
                    else if (!r.hf[0] || !r.hf[0]->parent) pv.pelvWhy = "no CME Pelvis [Pelv] with a parent on her 3D";
                    else {
                        std::string w3;
                        if (!TmCleanRot(r.hf[0]->local, w3)) pv.pelvWhy = "CME Pelvis [Pelv] is not a clean rotation (its REFUSED line)";
                        else {
                            pv.pelv    = true;
                            pv.pelvCme = r.hf[0];
                            pv.pelvDeg = r.hfDeg[0];
                        }
                    }
                }
            }

            if (writeOn && !holdCut) {
                const int wstate = (!hfMask && !carried) ? 0 : gate ? 2 : !carried ? 3 : 1;
                bool      moved  = false;
                for (int b = 0; b < kTmBones; ++b)
                    if ((((carried | r.wSaidMask) >> b) & 1u) && std::fabs(degW[b] - r.wSaidDeg[b]) > kTmSayDeg) moved = true;
                const bool say = r.wSaid < 0 ? (wstate != 0 || logOn)
                                             : (wstate != r.wSaid || carried != r.wSaidMask || refused != r.wSaidRef || moved ||
                                                (wstate == 2 && r.wSaidGate != gate));
                if (say) {
                    std::string furn = "none";
                    if (sit != 0)
                        if (auto fr = actor->GetOccupiedFurniture().get(); fr) {
                            const char* fnm = fr->GetName();
                            furn = (fnm && *fnm) ? std::string(fnm) : fmt::format("{:08X}", fr->GetFormID());
                        }
                    const std::string sitTxt = fmt::format("sit={}({}) for {:.2f} s '{}'", sit, FurnSitName(sit), sitFor, furn);
                    const std::string refT   = refused ? " | REFUSED (that bone only): " + refTxt : std::string();
                    if (wstate == 1) {
                        float S = 1.f;
                        HeelWorldScaleOf(r.npc, root, S);
                        const float       z    = r.npc ? r.npc->local.translate.z : 0.f;
                        const std::string rootT = biasU != 0.f ? fmt::format("root {:+.2f} u (node) x {:.3f} followed ({:+.2f} u in the world)", z, S, biasU)
                                                  : std::fabs(z) > 0.01f ? fmt::format("root {:+.2f} u (node) NOT followed this drive (no heel bias armed - see HEELFIX)", z)
                                                                         : std::string("root 0 (Heels Fix lowers nothing here)");
                        lines.push_back({ fmt::format("TURNMIRROR {:08X} '{}' ON (WRITE): Heels Fix's correction is on her - {} turned in her pose track{} | "
                                                      "helpers: {} | {} | joint residual expected (Part C): {} | {}{}{}",
                                                      id, r.name, TmBoneList(carried, degW), (r.w.plMask & carried) ? " + pose copy" : " (no pose copy)", hfText(),
                                                      rootT, TmResidualTxt(r, carried, degW, root), sitTxt, refT, r.note) });
                    } else if (wstate == 2)
                        lines.push_back({ fmt::format("TURNMIRROR {:08X} '{}' GATED: {} | Heels Fix's correction is on her ({}) - nothing new written{} | {}{}",
                                                      id, r.name, std::string(gate ? gate : "?") + (knock ? fmt::format(" (knock state {})", knock) : std::string()), hfText(), carried ? " (bytes PPB turned before still go out through half B)" : "", sitTxt, refT) });
                    else if (wstate == 3)
                        lines.push_back({ fmt::format("TURNMIRROR {:08X} '{}' REFUSED: {} | Heels Fix's correction is on her ({}) - nothing written | {}",
                                                      id, r.name, refTxt.empty() ? std::string("no bone below Heels Fix's helpers carries a turn") : refTxt, hfText(), sitTxt) });
                    else
                        lines.push_back({ fmt::format("TURNMIRROR {:08X} '{}' OFF (WRITE): Heels Fix's helpers read identity - nothing written | {}{}",
                                                      id, r.name, fmt::format("sit={} for {:.2f} s", sit, sitFor),
                                                      r.wSaid < 0 ? fmt::format(" | her 3D: Heels Fix's helpers {} of {} found, above {} bone(s)", (r.hf[0] ? 1 : 0) + (r.hf[1] ? 1 : 0) +
                                                                                                         (r.hf[2] ? 1 : 0) + (r.hf[3] ? 1 : 0), kTmHf, TmCount(r.hfBones))
                                                                  : std::string()) });
                    r.note.clear();
                    r.wSaid     = wstate;
                    r.wSaidMask = carried;
                    r.wSaidRef  = refused;
                    r.wSaidGate = (wstate == 2 && gate) ? gate : std::string();
                    for (int b = 0; b < kTmBones; ++b) r.wSaidDeg[b] = degW[b];
                } else if (r.wSaid < 0)
                    r.wSaid = wstate;
                if (wstate == 1 && sit == 0 && sitFor >= kTmStandSayS && !r.standSaid) {
                    lines.push_back({ fmt::format("TURNMIRROR {:08X} '{}' ON while she STANDS (sit=0 for {:.1f} s): Heels Fix's correction stays on her - PPB "
                                                  "keeps following (the offset is the state)", id, r.name, sitFor) });
                    r.standSaid = true;
                }
                if (wstate != 1) r.standSaid = false;

                if (r.wPostFrame != ~0ull) {
                    const std::uint64_t key = static_cast<std::uint64_t>(r.wPostStamped) | (static_cast<std::uint64_t>(r.wPostTook) << 20) |
                                              (static_cast<std::uint64_t>(r.wPostNc) << 40) | (r.wPostF < 1.f ? (1ull << 62) : 0ull);
                    if (key != r.wSaidPostKey) {
                        if (r.wPostStamped)
                            lines.push_back({ fmt::format("TURNMIRROR POST {:08X} '{}': taken out of {} of {} written bone(s) [blend f {:.2f}]{}", id, r.name,
                                                          TmCount(r.wPostTook), TmCount(r.wPostStamped), r.wPostF,
                                                          r.wPostNc ? " | not carried: " + TmBoneList(r.wPostNc, nullptr) + " (other bytes - nothing taken out of those)"
                                                                    : std::string()) });
                        else if (r.wSaidPostKey != ~0ull && r.wSaidPostKey != 0)
                            lines.push_back({ fmt::format("TURNMIRROR POST {:08X} '{}': no PPB turn stands in her pose any more - nothing to take out", id, r.name) });
                        r.wSaidPostKey = key;
                    }
                }

                if (r.wWinT0 < 0.f) r.wWinT0 = nowS;
                else if (nowS - r.wWinT0 >= kTmWinS) {
                    if (r.wTurn)
                        lines.push_back({ fmt::format("TURNMIRROR COUNT {:08X} '{}' ({:.0f} s): {} drive(s), {} with a PPB turn in her track, {} wrote a fresh pose, "
                                                      "{} kept their own bytes (the byte test: {} second drive(s) of one update, {} via the pose copy) | posts {}, "
                                                      "took out {} bone(s), not carried {} | blend frames {} | not a number: {} in half A, {} in half B (session) | "
                                                      "{} of {} update(s) with a drive and no postPhysics",
                                                      id, r.name, nowS - r.wWinT0, r.wDrives, r.wTurn, r.wFresh, r.wKept, r.wKeptSecond, r.wKeptViaCopy,
                                                      r.wPosts, r.wTook, r.wNotCarried, r.wBlend, r.wNaN, s_tmPostNaN.load(std::memory_order_relaxed),
                                                      r.wNoPost, r.wFrames) +
                                              ((r.wHeld | r.wPostCut) ? fmt::format(" | HELD on a cut-down pose track (B75 F1): {} drive(s), {} post(s)", r.wHeld, r.wPostCut)
                                                                      : std::string()), true });
                    r.wDrives = r.wTurn = r.wFresh = r.wKept = r.wKeptSecond = r.wKeptViaCopy = r.wPosts = r.wTook = r.wNotCarried = r.wBlend = r.wNaN = 0;
                    r.wHeld = r.wPostCut = 0;
                    r.wFrames = r.wNoPost = 0;
                    r.wWinT0 = nowS;
                }

                if (carried) {
                    TmWinNpc& wn = s_tmWin[id];
                    if (wn.name.empty()) wn.name = r.name;
                    wn.bones     = (std::max)(wn.bones, TmCount(carried));
                    wn.sit       = sit;
                    if (sit == 0) wn.standing = true;
                }
            }
            if (writeOn || !s_tmWin.empty() || s_tmWinHad) {
                if (s_tmWinT0 < 0.f) s_tmWinT0 = nowS;
                else if (nowS - s_tmWinT0 >= kTmWinS) {
                    if (!s_tmWin.empty() || s_tmWinHad) {
                        std::string who;
                        int         standing = 0;
                        for (const auto& kv : s_tmWin) {
                            const TmWinNpc& wn = kv.second;
                            who += fmt::format("{}{} {} bone(s) sit={}", who.empty() ? "" : ", ", wn.name, wn.bones, wn.sit);
                            if (wn.standing) ++standing;
                        }
                        lines.push_back({ fmt::format("TURNMIRROR WRITES ({:.0f} s): {} NPC(s) written{}{} | written while standing: {}", nowS - s_tmWinT0,
                                                      s_tmWin.size(), who.empty() ? "" : " - ", who.empty() ? std::string("(the writes stopped)") : who, standing), true });
                    }
                    s_tmWinHad = !s_tmWin.empty();
                    s_tmWin.clear();
                    s_tmWinT0 = nowS;
                }
            }

            std::uint32_t mask = 0;
            float         deg[kTmBones] = {};
            std::string   helpTxt;
            if (logOn && !holdCut) {
                std::uint32_t   bad = 0;
                std::string     badTxt;
                RE::NiAVObject* seen[kTmBones * kTmMaxHelp] = {};
                float           seenDeg[kTmBones * kTmMaxHelp] = {};
                int             nSeen = 0;
                for (int b = 0; b < kTmBones; ++b) {
                    if (!r.haveBone[b] || r.nHelp[b] == 0) continue;
                    RE::NiMatrix3 O;
                    for (int rr = 0; rr < 3; ++rr)
                        for (int c = 0; c < 3; ++c) O.entry[rr][c] = rr == c ? 1.f : 0.f;
                    bool ok = true;
                    for (int k = 0; k < r.nHelp[b]; ++k) {
                        RE::NiAVObject* h = r.help[b][k];
                        std::string     why;
                        if (!TmCleanRot(h->local, why)) {
                            ok = false;
                            badTxt += fmt::format("{}{} ({}: {})", badTxt.empty() ? "" : ", ", kTmShort[b], h->name.c_str(), why);
                            break;
                        }
                        O        = Mat3Mul(O, h->local.rotate);
                        bool dup = false;
                        for (int u = 0; u < nSeen; ++u) dup = dup || seen[u] == h;
                        if (!dup && nSeen < kTmBones * kTmMaxHelp) {
                            seen[nSeen]      = h;
                            seenDeg[nSeen++] = TmAngleDeg(h->local.rotate);
                        }
                    }
                    if (!ok) {
                        bad |= 1u << b;
                        continue;
                    }
                    deg[b] = TmAngleDeg(O);
                    if (deg[b] >= kTmTurnDeg) mask |= 1u << b;
                }
                for (int u = 0; u < nSeen; ++u)
                    if (seenDeg[u] >= kTmTurnDeg) helpTxt += fmt::format("{}{} {:.1f} deg", helpTxt.empty() ? "" : ", ", seen[u]->name.c_str(), seenDeg[u]);
                if (helpTxt.empty()) helpTxt = "none turned";
                if (dry) {

                    const int         wst      = TurnMirrorStateCode();
                    const std::string wsw      = wst == 2 ? "turnMirror ignored: Heels Fix not installed" : wst == 3 ? "turnMirror ignored: bHeelsFixFollow 0" : "turnMirror 0";
                    std::string       dryGate = ragdolled  ? std::string("GATED: her ragdoll state (knocked down)")
                                              : knock != 0 ? fmt::format("GATED: knock state {} (not Normal)", knock)
                                              : IsStatuePose(id) ? std::string("GATED: the statue")
                                              : ours == 0  ? std::string("GATED: not a PPB skeleton")
                                              : ours < 0   ? std::string("allowed (her PPB-skeleton gate not known yet)")
                                                           : std::string("allowed");

                    bool moved = false;
                    for (int b = 0; b < kTmBones; ++b)
                        if ((((mask | r.saidMask) >> b) & 1u) && std::fabs(deg[b] - r.saidDeg[b]) > kTmSayDeg) moved = true;
                    const int on = mask ? 1 : 0;
                    if (r.said < 0 || on != r.said || mask != r.saidMask || bad != r.saidBad || moved || (on && dryGate != r.saidGate)) {
                        const std::string refusedD = bad ? " | REFUSED (C3 gate 7 - that bone only): " + badTxt : std::string();
                        if (on)
                            lines.push_back({ fmt::format("TURNMIRROR {:08X} '{}' ON (dry run - turnMirrorLog 1, NOTHING written): {} bone(s) carry a turn - {} | "
                                                          "helpers: {} | a write (the write is off: {}) would be {} | sit={}({}){}{}",
                                                          id, r.name, TmCount(mask), TmBoneList(mask, deg), helpTxt, wsw, dryGate, sit, FurnSitName(sit), refusedD,
                                                          r.note) });
                        else
                            lines.push_back({ fmt::format("TURNMIRROR {:08X} '{}' OFF (dry run): all {} CME helpers above her {} animation bones read identity{} | sit={}({}){}",
                                                          id, r.name, r.nUnique, kTmBones, refusedD, sit, FurnSitName(sit), r.note) });
                        r.note.clear();
                        r.said     = on;
                        r.saidMask = mask;
                        r.saidBad  = bad;
                        r.saidGate = on ? dryGate : std::string();
                        for (int b = 0; b < kTmBones; ++b) r.saidDeg[b] = deg[b];
                    }

                    if (r.postFrame != ~0ull) {
                        const std::uint64_t key = static_cast<std::uint64_t>(r.postMask) | (static_cast<std::uint64_t>(r.postCopy) << 20) |
                                                  (static_cast<std::uint64_t>(r.postOther) << 40);
                        if (key != r.saidPostKey) {
                            if (r.postMask) {
                                const std::uint32_t nc = r.postCopy | r.postOther;
                                std::string         notC;
                                if (nc) {
                                    notC = " | NOT carried: ";
                                    if (r.postCopy) notC += TmBoneList(r.postCopy, nullptr) + " (the pose copy's bytes: PLANCK's foot-IK copy ran over the track)";
                                    if (r.postOther) notC += std::string(r.postCopy ? "; " : "") + TmBoneList(r.postOther, nullptr) + " (other bytes: another writer)";
                                }
                                lines.push_back({ fmt::format("TURNMIRROR POST {:08X} '{}' (dry run, nothing written): when postPhysics began (before the game and "
                                                              "PLANCK write her ragdoll into it) her pose track still held the bytes her pre-drive left for {} of "
                                                              "{} turned bone(s) -> a turn written at the pre-drive WOULD reach postPhysics{}{}",
                                                              id, r.name, TmCount(r.postMask & ~nc), TmCount(r.postMask), nc ? " for those" : "", notC) });
                            } else if (r.saidPostKey != ~0ull && r.saidPostKey != 0)
                                lines.push_back({ fmt::format("TURNMIRROR POST {:08X} '{}' (dry run): no turned bone to check at postPhysics any more", id, r.name) });
                            r.saidPostKey = key;
                        }
                    }

                    if (r.lastFrame != fn) {
                        if (r.lastFrame != ~0ull && r.postFrame != r.lastFrame) ++r.cFramesNoPost;
                        ++r.cFrames;
                        r.lastFrame = fn;
                    }
                    ++r.cDrives;
                    if (mask) ++r.cTurn;

                    if (r.stampFrame == fn && r.stampMask) {
                        ++r.cSecond;
                        bool own = pose != nullptr;
                        for (int b = 0; b < kTmBones && own; ++b)
                            if ((r.stampMask >> b) & 1u) {
                                const int ix = r.anim[b];
                                own          = ix >= 0 && ix < nPose && std::memcmp(&pose[ix].rotation, r.trk[b], 16) == 0;
                            }
                        if (own) ++r.cSecondOwn;
                    }

                    r.stampMask = 0;
                    r.plMask    = 0;
                    if (pose)
                        for (int b = 0; b < kTmBones; ++b) {
                            const int ix = r.anim[b];
                            if (!((mask >> b) & 1u) || ix < 0 || ix >= nPose) continue;
                            std::memcpy(r.trk[b], &pose[ix].rotation, 16);
                            r.stampMask |= 1u << b;
                            if (pl && ix < nPl) {
                                std::memcpy(r.pl[b], &pl[ix].rotation, 16);
                                r.plMask |= 1u << b;
                            }
                        }
                    r.stampFrame = fn;

                    if (r.winT0 < 0.f) r.winT0 = nowS;
                    else if (nowS - r.winT0 >= kTmWinS) {
                        if (r.cTurn)
                            lines.push_back({ fmt::format("TURNMIRROR COUNT {:08X} '{}' ({:.0f} s, dry run): {} drive(s), {} with a turn | {} second drive(s) of one "
                                                          "physics update, {} found the bytes the first left (the track is not rebuilt between two steps: a write "
                                                          "needs C3's byte test) | {} postPhysics call(s), {} after a stamped drive of the same update | {} turned "
                                                          "bone(s) not carried to postPhysics | {} of {} update(s) with a drive and no postPhysics",
                                                          id, r.name, nowS - r.winT0, r.cDrives, r.cTurn, r.cSecond, r.cSecondOwn, r.cPosts, r.cPostsStamped,
                                                          r.cNotCarried, r.cFramesNoPost, r.cFrames), true });
                        r.cDrives = r.cTurn = r.cSecond = r.cSecondOwn = r.cPosts = r.cPostsStamped = r.cNotCarried = r.cFrames = r.cFramesNoPost = 0;
                        r.winT0 = nowS;
                    }
                }

                const float z    = r.npc ? r.npc->local.translate.z : 0.f;
                const bool  want2 = sit != 0 || mask != 0 || z < -0.01f;

                const int   rule  = (writeOn ? 1 : 0) | (HfSignedEff() ? 2 : 0) | (HfScaledEff() ? 4 : 0) | (TurnMirrorPivotsOn() ? 8 : 0) |
                                  (TurnMirrorChopOn() ? 16 : 0) | (TurnMirrorLiftOn() ? 32 : 0) | (TurnMirrorPelvisWcOn() ? 64 : 0);
                const bool  flip  = r.gapRule >= 0 && rule != r.gapRule;
                if (r.gapRule < 0 || flip) r.gapRule = rule;
                if (flip) r.gapFlipAt = nowS + kTmFlipSayS;
                const std::uint32_t resMask = writeOn ? carried : mask;
                const float*        resDeg  = writeOn ? degW : deg;
                if (want2 && flip) {
                    lines.push_back({ TmGapLine(actor, driver, id, r, root, sit, z, helpTxt, " AT-FLIP", TmResidualTxt(r, resMask, resDeg, root), pvGap, pvMovedNow) });
                    r.gapIn = true;
                    r.gapT  = nowS;
                } else if (want2 && r.gapFlipAt >= 0.f && nowS >= r.gapFlipAt) {
                    lines.push_back({ TmGapLine(actor, driver, id, r, root, sit, z, helpTxt, " FLIP+2s", TmResidualTxt(r, resMask, resDeg, root), pvGap, pvMovedNow) });
                    r.gapIn     = true;
                    r.gapT      = nowS;
                    r.gapFlipAt = -1.f;
                } else if (want2 && (!r.gapIn || nowS - r.gapT >= kTmWinS)) {
                    lines.push_back({ TmGapLine(actor, driver, id, r, root, sit, z, helpTxt, r.gapIn ? "" : " START", TmResidualTxt(r, resMask, resDeg, root), pvGap, pvMovedNow) });
                    r.gapIn = true;
                    r.gapT  = nowS;
                } else if (!want2 && r.gapIn) {
                    lines.push_back({ fmt::format("HFGAP {:08X} '{}' END: sit=0, no helper turned, her root not below 0 ({:+.2f} u on the node) - its 10 s "
                                                  "lines stop", id, r.name, z) });
                    r.gapIn = false;
                }
                if (!want2) r.gapFlipAt = -1.f;
            }

            if (!writeOn && !logOn) {
                for (auto e = s_tm.begin(); e != s_tm.end();) {
                    if (e->second.w.trkMask | e->second.w.plMask) {
                        e = std::next(e);
                        continue;
                    }
                    RetireRootHold(e->second.rootHold);
                    e = s_tm.erase(e);
                }
                if (s_tm.empty()) s_tmHeld.store(false, std::memory_order_relaxed);
            }
        }
        for (const auto& l : lines) {
            if (l.cadence && !logOn) logger::debug("{}", l.text);
            else logger::info("{}", l.text);
        }
        if (tmCaughtWas) PpbEpoch::Caught("the turn mirror's record (TmRec)", id, driver->ragdoll, tmCaughtWas, tmEp);

        if (pv.run) TurnPivotsPre(actor, driver, id, pv);
    }

    void TurnMirrorPostBefore(RE::hkbRagdollDriver* driver, void* generatorOutputRaw, TurnMirrorVerdict* a_verdict)
    {
        if (a_verdict) a_verdict->mask = 0;
        if (s_tmStampN.load(std::memory_order_relaxed) == 0 && !ObjectHold::TurnMirrorLogOn()) return;
        if (!driver || !generatorOutputRaw) return;
        auto* actor = GetActorFromDriver(driver);
        if (!actor || actor == RE::PlayerCharacter::GetSingleton()) return;
        const std::uint32_t id    = actor->GetFormID();
        auto*               gen   = reinterpret_cast<Hkb::GeneratorOutput*>(generatorOutputRaw);
        auto*               hdr   = Hkb::GetHeader(gen, Hkb::TRACK_POSE);
        const auto*         pose  = (hdr && hdr->numData > 0) ? reinterpret_cast<const RE::hkQsTransform*>(Hkb::GetData(gen, hdr)) : nullptr;
        const int           nPose = pose ? static_cast<int>(hdr->numData) : 0;
        const std::uint64_t fn    = PerfSys::FrameNo();
        float               f     = 1.f;
        const bool          blend = HeelRetFracFor(id, f);
        std::lock_guard<std::mutex> lk(s_tmMx);
        const auto it = s_tm.find(id);
        if (it == s_tm.end()) return;
        TmRec& r = it->second;

        const std::uint32_t stamped = r.w.trkMask | r.w.plMask;
        if (stamped) {
            std::uint32_t took = 0, nc = 0;
            for (int b = 0; b < kTmBones; ++b) {
                const std::uint32_t bit = 1u << b;
                if (!(stamped & bit)) continue;
                const int    ix = r.anim[b];
                const float* q  = nullptr;
                if (pose && ix >= 0 && ix < nPose) {
                    if ((r.w.trkMask & bit) && std::memcmp(&pose[ix].rotation, r.w.trk[b], 16) == 0) q = r.w.qTrk[b];
                    else if ((r.w.plMask & bit) && std::memcmp(&pose[ix].rotation, r.w.pl[b], 16) == 0) q = r.w.qPl[b];
                }
                if (!q) {
                    nc |= bit;
                    continue;
                }
                took |= bit;
                if (a_verdict) {
                    a_verdict->ix[b] = ix;
                    std::memcpy(a_verdict->q[b], q, sizeof a_verdict->q[b]);
                }
            }

            bool cutPost = false;
            for (int b = 0; pose && b < kTmBones && !cutPost; ++b)
                if (((stamped >> b) & 1u) && r.anim[b] >= nPose) cutPost = true;
            if (cutPost)
                ++r.wPostCut;
            else {
            ++r.wPosts;
            r.wPostFrame   = fn;
            r.wPostStamped = stamped;
            r.wPostTook    = took;
            r.wPostNc      = nc;
            r.wPostF       = f;
            r.wTook += static_cast<std::uint32_t>(TmCount(took));
            r.wNotCarried += static_cast<std::uint32_t>(TmCount(nc));
            if (blend && took) ++r.wBlend;
            }
            if (a_verdict) {
                a_verdict->mask = took;
                a_verdict->f    = f;
                a_verdict->id   = id;
            }
        } else if (r.wPostStamped) {
            r.wPostStamped = r.wPostTook = r.wPostNc = 0;
            r.wPostF       = 1.f;
            r.wPostFrame   = fn;
        } else
            r.wPostFrame = fn;

        if (!r.dry) return;
        ++r.cPosts;
        r.postFrame = fn;
        r.postMask = r.postCopy = r.postOther = 0;
        if (r.stampFrame != fn || !r.stampMask || !pose) return;
        ++r.cPostsStamped;
        for (int b = 0; b < kTmBones; ++b) {
            if (!((r.stampMask >> b) & 1u)) continue;
            const int ix = r.anim[b];
            r.postMask |= 1u << b;
            if (ix < 0 || ix >= nPose) {
                r.postOther |= 1u << b;
                continue;
            }
            if (std::memcmp(&pose[ix].rotation, r.trk[b], 16) == 0) continue;
            if (((r.plMask >> b) & 1u) && std::memcmp(&pose[ix].rotation, r.pl[b], 16) == 0) r.postCopy |= 1u << b;
            else r.postOther |= 1u << b;
        }
        r.cNotCarried += static_cast<std::uint32_t>(TmCount(r.postCopy | r.postOther));
    }

    void TurnMirrorPostAfter(RE::hkbRagdollDriver* driver, void* generatorOutputRaw, const TurnMirrorVerdict& a_verdict)
    {
        if (!a_verdict.mask || !driver || !generatorOutputRaw) return;
        auto*     gen   = reinterpret_cast<Hkb::GeneratorOutput*>(generatorOutputRaw);
        auto*     hdr   = Hkb::GetHeader(gen, Hkb::TRACK_POSE);
        auto*     pose  = (hdr && hdr->numData > 0) ? reinterpret_cast<RE::hkQsTransform*>(Hkb::GetData(gen, hdr)) : nullptr;
        const int nPose = pose ? static_cast<int>(hdr->numData) : 0;
        if (!pose) return;
        for (int b = 0; b < kTmBones; ++b) {
            if (!((a_verdict.mask >> b) & 1u)) continue;
            const int ix = a_verdict.ix[b];
            if (ix < 0 || ix >= nPose) continue;
            float qf[4], in[4], out[4];
            TmQPow(a_verdict.q[b], a_verdict.f, qf);
            const float cj[4] = { -qf[0], -qf[1], -qf[2], qf[3] };
            TmQLoad(pose[ix].rotation, in);
            TmQMul(cj, in, out);
            if (!TmQFinite(out)) {
                s_tmPostNaN.fetch_add(1, std::memory_order_relaxed);
                continue;
            }
            TmQStore(pose[ix].rotation, out);
        }
    }

    bool TurnMirrorHfOn(std::uint32_t a_id, std::string* a_txt)
    {
        const std::uint64_t         fn = PerfSys::FrameNo();
        std::lock_guard<std::mutex> lk(s_tmMx);
        const auto                  it = s_tm.find(a_id);
        if (it == s_tm.end()) {
            if (a_txt) *a_txt = "not known (no turn-mirror record of her: neither turnMirror's write nor turnMirrorLog runs, or she was not driven yet)";
            return false;
        }
        const TmRec& r = it->second;
        if (r.hfFrame == ~0ull || r.hfFrame + 1 < fn) {
            if (a_txt)
                *a_txt = r.hfFrame == ~0ull ? std::string("not known (her record holds no read of Heels Fix's helpers yet)")
                                            : fmt::format("not known (her last pre-drive was {} frame(s) ago)", fn - r.hfFrame);
            return false;
        }
        if (a_txt) {
            std::string s;
            for (int k = 0; k < kTmHf; ++k)
                if (r.hfDeg[k] >= kTmTurnDeg) s += fmt::format("{}{} {:.1f}", s.empty() ? "" : ", ", kTmHfNode[k], r.hfDeg[k]);
            s += fmt::format("{}root {:+.2f}", s.empty() ? "" : ", ", r.hfRootZ);
            *a_txt = fmt::format("{}({})", r.hfOn ? "on" : "off", s);
        }
        return r.hfOn;
    }

    std::string TurnMirrorScanText(std::uint32_t a_id)
    {
        const std::uint64_t         fn = PerfSys::FrameNo();
        std::lock_guard<std::mutex> lk(s_tmMx);
        const auto                  it = s_tm.find(a_id);
        if (it == s_tm.end()) return "no turn-mirror record of her (turnMirror's write and turnMirrorLog do not run on her, or she was not driven yet)";
        const TmRec&                 r     = it->second;
        static constexpr const char* kW[4] = { "OFF", "ON", "GATED", "REFUSED" };
        return fmt::format("its write {}{} | her last post-physics verdict: took out {} of {} written bone(s), {} not carried{} | this window: {} drive(s), {} with a "
                           "turn, {} kept their own bytes ({} a second drive of one update, {} via the copy), {} taken out",
                           (r.wSaid >= 0 && r.wSaid < 4) ? kW[r.wSaid] : "not said yet", r.wSaidGate.empty() ? std::string() : fmt::format(" ({})", r.wSaidGate),
                           r.wPostTook, r.wPostStamped, r.wPostNc,
                           r.wPostFrame == ~0ull ? std::string(" (none yet)") : fmt::format(" ({} frame(s) ago)", fn - r.wPostFrame), r.wDrives, r.wTurn, r.wKept,
                           r.wKeptSecond, r.wKeptViaCopy, r.wTook);
    }

    namespace {
        constexpr const char* kPfComNode = "NPC COM [COM ]";
        struct PfDrive {
            std::uint64_t                        epoch{ 0 };
            const void*                          root{ nullptr };
            const void*                          rag{ nullptr };
            RE::NiAVObject*                      com{ nullptr };
            RE::NiAVObject*                      src{ nullptr };
            const CapsuleDescriptor::FamilyDesc* fd{ nullptr };
            float                                aR[9]{};
            float                                aT[3]{};
            std::string                          why;
            std::string                          saidWhy;
            std::string                          name;
            int                                  parts{ 0 };
            std::chrono::steady_clock::time_point winT0{};
            bool                                 winOpen{ false };
            float                                degMax{ 0.f }, degSum{ 0.f }, movedMax{ 0.f };
            int                                  drives{ 0 }, caps{ 0 }, n{ 0 }, refused{ 0 }, noTurn{ 0 }, wcRows{ 0 };
        };
        std::unordered_map<std::uint32_t, PfDrive> s_pfd;
        bool s_pfFeatSaid = false;
        int  s_pfModeSaid = -1;
        void PfClearOnLoad() { s_pfd.clear(); }

        bool PfReadRootMapper(RE::hkbRagdollDriver* driver, char a_name[64], float a_R[9], float a_T[3], const char*& a_why)
        {
            a_name[0] = 0;
            auto* rag   = driver ? driver->ragdoll : nullptr;
            auto* chr   = driver ? driver->character : nullptr;
            auto* setup = chr ? chr->setup.get() : nullptr;
            const RE::hkaSkeleton* rs = rag ? rag->skeleton.get() : nullptr;
            if (!rs || !setup) { a_why = "no ragdoll skeleton / character setup"; return false; }
            const auto* mp = reinterpret_cast<const HkaSkeletonMapperMirror*>(setup->animationToRagdollSkeletonMapper.get());
            if (!mp) { a_why = "no animationToRagdollSkeletonMapper"; return false; }
            static const std::uintptr_t s_vtMapper = REL::Relocation<std::uintptr_t>{ RE::VTABLE_hkaSkeletonMapper[0] }.address();
            const std::uintptr_t vtMp = *reinterpret_cast<const std::uintptr_t*>(mp);
            const void*          sib  = setup->ragdollToAnimationSkeletonMapper.get();
            if (vtMp != s_vtMapper && !(sib && sib != mp && *reinterpret_cast<const std::uintptr_t*>(sib) == vtMp)) { a_why = "the mapper did not verify (vtable)"; return false; }
            const RE::hkaSkeleton* sA = mp->skeletonA;
            const RE::hkaSkeleton* sB = mp->skeletonB;
            const std::uintptr_t   vtSk = *reinterpret_cast<const std::uintptr_t*>(rs);
            if (!sA || !sB || *reinterpret_cast<const std::uintptr_t*>(sA) != vtSk || *reinterpret_cast<const std::uintptr_t*>(sB) != vtSk) {
                a_why = "a mapper skeleton did not verify";
                return false;
            }
            const int nB = static_cast<int>(rs->bones.size());
            if (sB != rs) {
                if (static_cast<int>(sB->bones.size()) != nB) { a_why = "mapper skeleton B is not her ragdoll skeleton"; return false; }
                for (int b = 0; b < nB; ++b) {
                    const char* x = sB->bones[b].name.c_str();
                    const char* y = rs->bones[b].name.c_str();
                    if (!x || !y || std::strcmp(x, y) != 0) { a_why = "mapper skeleton B is not her ragdoll skeleton (names)"; return false; }
                }
            }
            const std::int16_t* par = rs->parentIndices.data();
            int root = -1;
            for (int b = 0; par && b < nB; ++b)
                if (par[b] < 0) { root = b; break; }
            if (root < 0) { a_why = "her ragdoll skeleton has no root bone"; return false; }
            const int nS = mp->simpleSize;
            if (nS < 1 || nS > 64 || !mp->simpleData) { a_why = "simple mapping count outside 1..64"; return false; }
            const int nA = static_cast<int>(sA->bones.size());
            for (int s = 0; s < nS; ++s) {
                const HkaSimpleMappingMirror& m = mp->simpleData[s];
                if (m.boneB != root) continue;
                if (m.boneA < 0 || m.boneA >= nA) { a_why = "the root mapping's animation bone is out of range"; return false; }
                const char* an = sA->bones[m.boneA].name.c_str();
                std::snprintf(a_name, 64, "%s", an ? an : "");
                const RE::NiPoint3 t = GetTranslation(m.aFromB);
                alignas(16) float q4[4];
                _mm_store_ps(q4, m.aFromB.rotation.vec.quad);
                const float tl = std::sqrt(t.x * t.x + t.y * t.y + t.z * t.z);
                const float ql = std::sqrt(q4[0] * q4[0] + q4[1] * q4[1] + q4[2] * q4[2] + q4[3] * q4[3]);
                if (!std::isfinite(tl) || !std::isfinite(ql) || tl > 10.f || std::fabs(ql - 1.f) > 1e-3f) { a_why = "the root aFromB is not plausible"; return false; }
                a_T[0] = t.x; a_T[1] = t.y; a_T[2] = t.z;
                const RE::NiMatrix3 R = MatrixFromQuat(m.aFromB.rotation);
                for (int r = 0; r < 3; ++r)
                    for (int k = 0; k < 3; ++k) a_R[r * 3 + k] = R.entry[r][k];
                a_why = "LIVE MAPPER";
                return true;
            }
            a_why = "no simple mapping for her ragdoll root";
            return false;
        }

        void PfFeaturesLine(int a_mode, float a_knob)
        {
            namespace PF = PelvisFollowRule;
            std::string ok, refused;
            for (const auto& f : PF::Data::kFamilyRows) {
                if (f.ok) ok += fmt::format("{}{} ({})", ok.empty() ? "" : ", ", f.key, f.count);
                else      refused += fmt::format("{}{} ({})", refused.empty() ? "" : ", ", f.key, f.why ? f.why : "?");
            }
            logger::info("PPB FEATURES: pelvis follow = {} (pelvisFollow {:g}: 0 off / 1 every COM-list capsule fully / 2 THE MIX - his Pelvis_V2 set fully, every "
                         "other capsule end by its measured skin share; the turn = her drawn NPC Pelvis [Pelv] relative to her drawn NPC COM [COM ] about her hip "
                         "line, every drive) | share table {} - rows for: {}{} | legacy families + the werewolf: OFF (no roles, fail closed) | her vaginal / anal "
                         "part capsules + her COM World Collider's pose follow the same turn",
                         a_mode == PF::kOff ? "OFF" : (a_mode == PF::kFull ? "1 (every capsule fully)" : "2 (THE MIX)"), a_knob, PF::Data::kGenStamp, ok,
                         refused.empty() ? std::string() : " | REFUSED: " + refused);
        }
    }

    static void PelvisFollowDrive(RE::Actor* actor, RE::hkbRagdollDriver* driver, std::uint32_t id)
    {
        namespace PF = PelvisFollowRule;
        const float knob = ObjectHold::PelvisFollowKnob();
        const int   mode = PF::ModeOf(knob);
        if (!s_pfFeatSaid) {
            s_pfFeatSaid = true;
            PfFeaturesLine(mode, knob);
        }
        if (mode != s_pfModeSaid) {
            if (s_pfModeSaid >= 0)
                logger::info("PELVFOLLOW pelvisFollow {:g} -> mode {} ({}) - every driven NPC follows it from her next drive", knob, mode,
                             mode == PF::kOff ? "off: her capsules given back exactly" : (mode == PF::kFull ? "every COM-list capsule fully" : "THE MIX"));
            s_pfModeSaid = mode;
        }
        if (mode == PF::kOff) {
            if (GrabDiag::PelvisFollowHas(id)) {
                GrabDiag::PelvisFollowOut o;
                GrabDiag::PelvisFollowApply(actor, nullptr, o);
                logger::info("PELVFOLLOW {:08X} OFF (pelvisFollow 0): {} capsule(s) given back exactly", id, o.moved);
            }
            s_pfd.erase(id);
            return;
        }
        auto* root = actor->Get3D();
        if (!root || !driver || !driver->ragdoll) return;
        PfDrive&            d  = s_pfd[id];
        const std::uint64_t ep = PpbEpoch::Of(id, root, driver->ragdoll, "the pelvis follow");
        if (d.epoch != ep || d.root != root || d.rag != driver->ragdoll) {
            const std::string said = d.saidWhy;
            d          = PfDrive{};
            d.saidWhy  = said;
            d.epoch    = ep;
            d.root     = root;
            d.rag      = driver->ragdoll;
            const char* nm = actor->GetDisplayFullName();
            d.name     = nm ? nm : "";
            bool unknown = false;
            d.fd = CapsuleDescriptor::NewFamilyOf(actor, &unknown);
            const PF::FamilyRows* rows = d.fd ? PF::FamilyOf(d.fd->id) : nullptr;
            if (!d.fd)
                d.why = unknown ? std::string("her family did not resolve (no family matched her live capsule counts) - fail closed")
                                : fmt::format("not a rebuilt family ({}: legacy, werewolf or not a PPB skeleton - no roles) - fail closed",
                                              CapsuleDescriptor::FamilyKey(CapsuleDescriptor::PeekFamilyOf(actor)));
            else if (!rows)
                d.why = fmt::format("no pelvis-follow rows for family {} - fail closed", d.fd->key);
            else if (!rows->ok)
                d.why = fmt::format("family {}: {} - fail closed", d.fd->key, rows->why ? rows->why : "refused by the generator");
            const char* srcName = nullptr;
            if (d.why.empty()) {
                for (int i = 0; i < rows->count; ++i) {
                    if (rows->rows[i].bodySlot != 11) { d.why = "a row on a body other than COM (not built in B97) - fail closed"; break; }
                    if (!srcName) srcName = rows->rows[i].sourceNode;
                    else if (std::strcmp(srcName, rows->rows[i].sourceNode) != 0) { d.why = "more than one source bone on her COM list (not built in B97) - fail closed"; break; }
                }
                if (!srcName && d.why.empty()) d.why = "no source bone in her rows - fail closed";
            }
            if (d.why.empty()) {
                d.com = root->GetObjectByName(RE::BSFixedString(kPfComNode));
                d.src = root->GetObjectByName(RE::BSFixedString(srcName));
                if (!d.com || !d.src) d.why = fmt::format("no drawn '{}' on her 3D - fail closed", !d.com ? kPfComNode : srcName);
            }
            char        mapName[64];
            const char* mw = "not read";
            if (d.why.empty()) {
                if (!PfReadRootMapper(driver, mapName, d.aR, d.aT, mw))
                    d.why = fmt::format("her live mapper did not read ({}) - fail closed", mw);
                else if (std::strcmp(mapName, kPfComNode) != 0)
                    d.why = fmt::format("her ragdoll root follows '{}', not '{}' - fail closed", mapName, kPfComNode);
            }
            if (d.why.empty()) {
                if (!PpbApi::IsChildActor(actor))
                    for (int p = 0; p < d.fd->partCount; ++p) {
                        const auto& pd = d.fd->parts[p];
                        if (pd.carrierSlot == 11 && (pd.part == CapsuleDescriptor::BodyPart::Vaginal || pd.part == CapsuleDescriptor::BodyPart::Anal)) d.parts += pd.count;
                    }
                int nFull = 0;
                for (int i = 0; i < rows->count; ++i) nFull += (rows->rows[i].flags & PF::kFullByRule) ? 1 : 0;
                const float tl = std::sqrt(d.aT[0] * d.aT[0] + d.aT[1] * d.aT[1] + d.aT[2] * d.aT[2]);
                const float rq = std::fabs(d.aR[0] - 1.f) + std::fabs(d.aR[4] - 1.f) + std::fabs(d.aR[8] - 1.f);
                logger::info("PELVFOLLOW {:08X} '{}' ON (mode {}): family {} - {} COM roles ({} full by his Pelvis_V2 set, the rest by their skin share) | her live "
                             "mapper: ragdoll root <- '{}', aFromB t ({:+.4f} {:+.4f} {:+.4f}) |t| {:.4f}, rotation off identity {:.5f} | source '{}' | her hip line "
                             "{:.3f} u above her COM body x her scale | {} vaginal / anal part capsule(s) turn with it (BodyPartSurface){}",
                             id, d.name, mode, d.fd->key, rows->count, nFull, mapName, d.aT[0], d.aT[1], d.aT[2], tl, rq, srcName, -d.aT[2], d.parts,
                             PpbApi::IsChildActor(actor) ? " (a child: no orifice part)" : "");
                d.saidWhy.clear();
            } else if (d.why != d.saidWhy) {
                logger::info("PELVFOLLOW {:08X} '{}' OFF: {}", id, d.name, d.why);
                d.saidWhy = d.why;
            }
        }
        if (!d.why.empty()) {
            if (GrabDiag::PelvisFollowHas(id)) {
                GrabDiag::PelvisFollowOut o;
                GrabDiag::PelvisFollowApply(actor, nullptr, o);
            }
            return;
        }

        float Rc[9], Rs[9], Rrel[9];
        const RE::NiTransform& C = d.com->world;
        const RE::NiTransform& S = d.src->world;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                Rc[i * 3 + j] = C.rotate.entry[i][j];
                Rs[i * 3 + j] = S.rotate.entry[i][j];
            }
        PF::Turn tu;
        if (!PF::RelTurn(Rc, Rs, Rrel) || !PF::BodyTurn(Rrel, d.aR, d.aT, C.scale, tu)) {
            ++d.noTurn;
            return;
        }
        GrabDiag::PelvisFollowIn in;
        in.mode  = mode;
        std::memcpy(in.R, tu.R, sizeof in.R);
        std::memcpy(in.O, tu.O, sizeof in.O);
        in.deg   = tu.deg;
        in.fd    = d.fd;
        in.root  = root;
        in.root2 = actor->Get3D(false);
        in.epoch = ep;
        in.com   = d.com;
        in.src   = d.src;
        GrabDiag::PelvisFollowOut o;
        GrabDiag::PelvisFollowApply(actor, &in, o);
        if (o.why) {
            if (d.saidWhy != o.why) {
                logger::info("PELVFOLLOW {:08X} '{}' REFUSED: {}", id, d.name, o.why);
                d.saidWhy = o.why;
            }
            return;
        }
        if (!d.saidWhy.empty() && d.saidWhy != d.why) d.saidWhy.clear();

        const auto now = std::chrono::steady_clock::now();
        if (!d.winOpen) { d.winOpen = true; d.winT0 = now; }
        ++d.drives;
        d.degMax   = (std::max)(d.degMax, tu.deg);
        d.degSum  += tu.deg;
        d.movedMax = (std::max)(d.movedMax, o.maxU);
        d.caps     = o.caps;
        d.n        = o.n;
        d.refused += o.refused;
        d.wcRows   = o.wcRows;
        if (now - d.winT0 >= std::chrono::seconds(10)) {
            logger::info("PELVFOLLOW {:08X} '{}' family {}: turn {:.1f} deg about the hip line (mean {:.1f}, max {:.1f} over {} drive(s)); capsules {} of {} moved max {:.2f} u; "
                         "parts {}; WC rows {}; mode {}{}{}",
                         id, d.name, d.fd->key, tu.deg, d.drives ? d.degSum / d.drives : 0.f, d.degMax, d.drives, d.caps, d.n, d.movedMax, d.parts, d.wcRows, mode,
                         d.refused ? fmt::format(" | {} end pair(s) kept at their source (would meet / not a number)", d.refused) : std::string(),
                         d.noTurn ? fmt::format(" | {} drive(s) with no clean drawn turn (kept)", d.noTurn) : std::string());
            d.winT0 = now;
            d.drives = 0; d.degMax = 0.f; d.degSum = 0.f; d.movedMax = 0.f; d.refused = 0; d.noTurn = 0;
        }
    }

    namespace {

        constexpr int         kBfLists = 6;
        constexpr const char* kBfListNode[kBfLists]  = { "NPC R Thigh [RThg]", "NPC L Thigh [LThg]", "NPC Spine [Spn0]", "NPC Spine2 [Spn2]", "NPC R UpperArm [RUar]",
                                                         "NPC L UpperArm [LUar]" };
        constexpr const char* kBfListName[kBfLists]  = { "R thigh", "L thigh", "Spine0", "Spine2", "R upper arm", "L upper arm" };
        constexpr int         kBfListSlot[kBfLists]  = { 8, 8, 4, 6, 2, 2 };
        constexpr bool        kBfListLeft[kBfLists]  = { false, true, false, false, false, true };
        constexpr std::uint8_t kBfListGroup[kBfLists] = { BodyFollowRule::kThighTop, BodyFollowRule::kThighTop, BodyFollowRule::kWaist, BodyFollowRule::kShoulder,
                                                          BodyFollowRule::kShoulder, BodyFollowRule::kShoulder };
        static_assert(kBfLists == GrabDiag::kBodyFollowLists && BodyFollowRule::kSrcCount == GrabDiag::kBodyFollowSrc, "the drive's lists / sources = CapFix's");
        constexpr const char* kBfPelvis = "NPC Pelvis [Pelv]";
        struct BfDrive {
            std::uint64_t                         epoch{ 0 };
            const void*                           root{ nullptr };
            const void*                           rag{ nullptr };
            const RE::hkaSkeleton*                anim{ nullptr };
            const CapsuleDescriptor::FamilyDesc*  fd{ nullptr };
            const BodyFollowRule::FamilyRows*     rows{ nullptr };
            std::string                           why;
            std::string                           listWhy[kBfLists];
            std::string                           saidWhy;
            std::string                           name;
            RE::NiAVObject*                       node[kBfLists]{};
            RE::NiAVObject*                       srcNode[BodyFollowRule::kSrcCount]{};
            float                                 aR[kBfLists][9]{};
            float                                 aT[kBfLists][3]{};
            int                                   bodyBone[kBfLists]{ -1, -1, -1, -1, -1, -1 };
            int                                   srcBone[BodyFollowRule::kSrcCount]{ -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
            bool                                  need[kBfLists][BodyFollowRule::kSrcCount]{};
            BodyFollowRule::Aff                   refRel[kBfLists][BodyFollowRule::kSrcCount]{};
            bool                                  refOk[kBfLists][BodyFollowRule::kSrcCount]{};
            int                                   nRows[kBfLists]{};
            std::chrono::steady_clock::time_point winT0{};
            bool                                  winOpen{ false };
            int                                   drives{ 0 }, noPose{ 0 };
            float                                 degMax[BodyFollowRule::kGroupCount]{}, movedMax[BodyFollowRule::kGroupCount]{};
            float                                 lagMax[BodyFollowRule::kGroupCount]{}, lagSum[BodyFollowRule::kGroupCount]{};
            int                                   lagN[BodyFollowRule::kGroupCount]{};
            int                                   caps[kBfLists]{}, refused[kBfLists]{}, keep[kBfLists]{};
        };
        std::unordered_map<std::uint32_t, BfDrive> s_bfd;
        bool s_bfFeatSaid = false;
        int  s_bfOnSaid   = -1;
        void BfClearOnLoad() { s_bfd.clear(); }

        bool BfReadMapping(RE::hkbRagdollDriver* driver, const char* a_bone, RE::NiAVObject* a_node, float a_R[9], float a_T[3], const char*& a_why)
        {
            auto* rag   = driver ? driver->ragdoll : nullptr;
            auto* chr   = driver ? driver->character : nullptr;
            auto* setup = chr ? chr->setup.get() : nullptr;
            const RE::hkaSkeleton* rs = rag ? rag->skeleton.get() : nullptr;
            if (!rs || !setup) { a_why = "no ragdoll skeleton / character setup"; return false; }
            const auto* mp = reinterpret_cast<const HkaSkeletonMapperMirror*>(setup->animationToRagdollSkeletonMapper.get());
            if (!mp) { a_why = "no animationToRagdollSkeletonMapper"; return false; }
            static const std::uintptr_t s_vtMapper = REL::Relocation<std::uintptr_t>{ RE::VTABLE_hkaSkeletonMapper[0] }.address();
            const std::uintptr_t vtMp = *reinterpret_cast<const std::uintptr_t*>(mp);
            const void*          sib  = setup->ragdollToAnimationSkeletonMapper.get();
            if (vtMp != s_vtMapper && !(sib && sib != mp && *reinterpret_cast<const std::uintptr_t*>(sib) == vtMp)) { a_why = "the mapper did not verify (vtable)"; return false; }
            const RE::hkaSkeleton* sA = mp->skeletonA;
            const RE::hkaSkeleton* sB = mp->skeletonB;
            const std::uintptr_t   vtSk = *reinterpret_cast<const std::uintptr_t*>(rs);
            if (!sA || !sB || *reinterpret_cast<const std::uintptr_t*>(sA) != vtSk || *reinterpret_cast<const std::uintptr_t*>(sB) != vtSk) {
                a_why = "a mapper skeleton did not verify";
                return false;
            }
            const int nB = static_cast<int>(rs->bones.size());
            if (sB != rs) {
                if (static_cast<int>(sB->bones.size()) != nB) { a_why = "mapper skeleton B is not her ragdoll skeleton"; return false; }
                for (int b = 0; b < nB; ++b) {
                    const char* x = sB->bones[b].name.c_str();
                    const char* y = rs->bones[b].name.c_str();
                    if (!x || !y || std::strcmp(x, y) != 0) { a_why = "mapper skeleton B is not her ragdoll skeleton (names)"; return false; }
                }
            }
            const int nS = mp->simpleSize;
            if (nS < 1 || nS > 64 || !mp->simpleData) { a_why = "simple mapping count outside 1..64"; return false; }
            const int nA = static_cast<int>(sA->bones.size());

            auto*                   colObj = a_node ? a_node->collisionObject.get() : nullptr;
            auto*                   brb    = colObj ? static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody() : nullptr;
            const RE::hkpRigidBody* body   = brb ? brb->GetRigidBody() : nullptr;
            if (!body) { a_why = "no ragdoll body on that node"; return false; }
            const auto& b2r    = rag->boneToRigidBodyMap;
            const int   nRb    = static_cast<int>(rag->rigidBodies.size());
            const bool  useMap = static_cast<int>(b2r.size()) == nB;
            int         found  = 0;
            for (int s = 0; s < nS; ++s) {
                const HkaSimpleMappingMirror& m = mp->simpleData[s];
                if (m.boneA < 0 || m.boneA >= nA) continue;
                const char* an = sA->bones[m.boneA].name.c_str();
                if (!an || std::strcmp(an, a_bone) != 0) continue;
                ++found;
                if (m.boneB < 0 || m.boneB >= nB) { a_why = "that mapping's ragdoll bone is out of range"; return false; }
                const RE::hkpRigidBody* mb = nullptr;
                if (useMap) {
                    const int ri = b2r[m.boneB];
                    if (ri >= 0 && ri < nRb) mb = rag->rigidBodies[ri];
                } else if (m.boneB < nRb) {
                    mb = rag->rigidBodies[m.boneB];
                }
                if (mb != body) { a_why = "the mapped ragdoll body is not the body on that node"; return false; }
                const RE::NiPoint3 t = GetTranslation(m.aFromB);
                alignas(16) float q4[4];
                _mm_store_ps(q4, m.aFromB.rotation.vec.quad);
                const float tl = std::sqrt(t.x * t.x + t.y * t.y + t.z * t.z);
                const float ql = std::sqrt(q4[0] * q4[0] + q4[1] * q4[1] + q4[2] * q4[2] + q4[3] * q4[3]);
                if (!std::isfinite(tl) || !std::isfinite(ql) || tl > 10.f || std::fabs(ql - 1.f) > 1e-3f) { a_why = "that aFromB is not plausible"; return false; }
                a_T[0] = t.x; a_T[1] = t.y; a_T[2] = t.z;
                const RE::NiMatrix3 R = MatrixFromQuat(m.aFromB.rotation);
                for (int r = 0; r < 3; ++r)
                    for (int k = 0; k < 3; ++k) a_R[r * 3 + k] = R.entry[r][k];
            }
            if (found != 1) { a_why = found ? "that body's bone is mapped more than once" : "no simple mapping for that body's bone"; return false; }
            a_why = "LIVE MAPPER";
            return true;
        }

        bool BfUnmappedInReverse(RE::hkbRagdollDriver* driver, const char* a_bone, const char*& a_why)
        {
            auto* chr   = driver ? driver->character : nullptr;
            auto* setup = chr ? chr->setup.get() : nullptr;
            auto* rag   = driver ? driver->ragdoll : nullptr;
            const RE::hkaSkeleton* rs = rag ? rag->skeleton.get() : nullptr;
            if (!setup || !rs) { a_why = "no character setup / ragdoll skeleton"; return false; }
            const auto* mp = reinterpret_cast<const HkaSkeletonMapperMirror*>(setup->ragdollToAnimationSkeletonMapper.get());
            if (!mp) { a_why = "no ragdollToAnimationSkeletonMapper"; return false; }
            static const std::uintptr_t s_vtMapper = REL::Relocation<std::uintptr_t>{ RE::VTABLE_hkaSkeletonMapper[0] }.address();
            const void* fwd = setup->animationToRagdollSkeletonMapper.get();
            const std::uintptr_t vtMp = *reinterpret_cast<const std::uintptr_t*>(mp);
            if (vtMp != s_vtMapper && !(fwd && fwd != mp && *reinterpret_cast<const std::uintptr_t*>(fwd) == vtMp)) { a_why = "the reverse mapper did not verify (vtable)"; return false; }
            const RE::hkaSkeleton* sB = mp->skeletonB;
            const std::uintptr_t   vtSk = *reinterpret_cast<const std::uintptr_t*>(rs);
            if (!sB || *reinterpret_cast<const std::uintptr_t*>(sB) != vtSk) { a_why = "the reverse mapper's skeleton B did not verify"; return false; }
            const std::int32_t chains = *reinterpret_cast<const std::int32_t*>(reinterpret_cast<const std::uint8_t*>(mp) + 0x38);
            if (chains != 0) { a_why = "the reverse mapper carries chain mappings (not checked) - refused"; return false; }
            const int nS = mp->simpleSize;
            if (nS < 0 || nS > 64 || (nS > 0 && !mp->simpleData)) { a_why = "the reverse mapper's simple mapping count is outside 0..64"; return false; }
            const int nAn = static_cast<int>(sB->bones.size());
            for (int s = 0; s < nS; ++s) {
                const int bb = mp->simpleData[s].boneB;
                if (bb < 0 || bb >= nAn) continue;
                const char* n = sB->bones[bb].name.c_str();
                if (n && std::strcmp(n, a_bone) == 0) { a_why = "a ragdoll body drives it in her ragdoll->animation mapper"; return false; }
            }
            a_why = "unmapped";
            return true;
        }

        void BfFeaturesLine(bool a_onT, bool a_onW, bool a_onS)
        {
            namespace BF = BodyFollowRule;
            std::string ok, refused;
            for (const auto& f : BF::Data::kFamilyRows) {
                if (f.ok) {
                    int t = 0, w = 0, sh = 0;
                    for (int i = 0; i < f.count; ++i) (f.rows[i].group == BF::kThighTop ? t : f.rows[i].group == BF::kWaist ? w : sh) += 1;
                    ok += fmt::format("{}{} ({} thigh-top + {} waist + {} shoulder, {} WC)", ok.empty() ? "" : ", ", f.key, t, w, sh, f.wcCount);
                } else
                    refused += fmt::format("{}{} ({})", refused.empty() ? "" : ", ", f.key, f.why ? f.why : "?");
            }
            logger::info("PPB FEATURES: body follow = thigh tops {} (bodyFollowThighTop) / waist {} (bodyFollowWaist) / shoulder cap {} (bodyFollowShoulder) - each capsule "
                         "END follows the bones her skin there rides, by the skin's own share (thigh tops: her pelvis; waist: her pelvis, Spine1, thighs; shoulder cap: her "
                         "clavicles, her chest and her arm roll), read on her ANIMATION track every drive; a row only where the clip check measured it better | share table "
                         "{} - rows for: {}{} | legacy families + the werewolf: OFF (no rows, fail closed) | her waist World Colliders follow the same shares (drawn), her "
                         "chest's shoulder World Colliders the shoulder cap's (its drive's motion), her thigh-top World Colliders ride two bones (wcHipRide; men too while "
                         "the thigh tops are on) | the clavicle JOINT follow (pivClavFollow) unchanged",
                         a_onT ? "ON" : "OFF", a_onW ? "ON" : "OFF", a_onS ? "ON" : "OFF", BF::Data::kGenStamp, ok, refused.empty() ? std::string() : " | REFUSED: " + refused);
        }

        bool BfLocalOf(const RE::hkQsTransform& a_q, BodyFollowRule::Aff& a_o)
        {
            alignas(16) float q4[4], t4[4];
            _mm_store_ps(q4, a_q.rotation.vec.quad);
            _mm_store_ps(t4, a_q.translation.quad);
            BodyFollowRule::RotOfQuat(q4, a_o.R);
            a_o.t[0] = t4[0]; a_o.t[1] = t4[1]; a_o.t[2] = t4[2];
            return BodyFollowRule::Finite(a_o);
        }
    }

    static void BodyFollowDrive(RE::Actor* actor, RE::hkbRagdollDriver* driver, std::uint32_t id, void* generatorOutputRaw)
    {
        namespace BF = BodyFollowRule;
        const bool onT = BF::OnOf(ObjectHold::BodyFollowThighTopKnob());
        const bool onW = BF::OnOf(ObjectHold::BodyFollowWaistKnob());
        const bool onS = BF::OnOf(ObjectHold::BodyFollowShoulderKnob());
        if (!s_bfFeatSaid) {
            s_bfFeatSaid = true;
            BfFeaturesLine(onT, onW, onS);
        }
        const int onBits = (onT ? 1 : 0) | (onW ? 2 : 0) | (onS ? 4 : 0);
        if (onBits != s_bfOnSaid) {
            if (s_bfOnSaid >= 0)
                logger::info("BODYFOLLOW bodyFollowThighTop {:g} -> {} / bodyFollowWaist {:g} -> {} / bodyFollowShoulder {:g} -> {} - every driven NPC follows it from her next "
                             "drive (off = her capsules given back exactly)", ObjectHold::BodyFollowThighTopKnob(), onT ? "ON" : "OFF", ObjectHold::BodyFollowWaistKnob(),
                             onW ? "ON" : "OFF", ObjectHold::BodyFollowShoulderKnob(), onS ? "ON" : "OFF");
            s_bfOnSaid = onBits;
        }
        if (!onT && !onW && !onS) {
            if (GrabDiag::BodyFollowHas(id)) {
                GrabDiag::BodyFollowOut o;
                GrabDiag::BodyFollowApply(actor, nullptr, o);
                logger::info("BODYFOLLOW {:08X} OFF (bodyFollowThighTop 0 + bodyFollowWaist 0 + bodyFollowShoulder 0): {} + {} + {} + {} + {} + {} capsule(s) given back exactly",
                             id, o.moved[0], o.moved[1], o.moved[2], o.moved[3], o.moved[4], o.moved[5]);
            }
            s_bfd.erase(id);
            return;
        }
        auto* root = actor->Get3D();
        if (!root || !driver || !driver->ragdoll) return;
        auto* chr = driver->character;
        const RE::hkaSkeleton* anim = (chr && chr->setup) ? chr->setup->animationSkeleton.get() : nullptr;
        BfDrive&            d  = s_bfd[id];
        const std::uint64_t ep = PpbEpoch::Of(id, root, driver->ragdoll, "the body follow");
        if (d.epoch != ep || d.root != root || d.rag != driver->ragdoll || d.anim != anim) {
            const std::string said = d.saidWhy;
            d          = BfDrive{};
            d.saidWhy  = said;
            d.epoch    = ep;
            d.root     = root;
            d.rag      = driver->ragdoll;
            d.anim     = anim;
            const char* nm = actor->GetDisplayFullName();
            d.name     = nm ? nm : "";
            bool unknown = false;
            d.fd   = CapsuleDescriptor::NewFamilyOf(actor, &unknown);
            d.rows = d.fd ? BF::FamilyOf(d.fd->id) : nullptr;
            if (!d.fd)
                d.why = unknown ? std::string("her family did not resolve (no family matched her live capsule counts) - fail closed")
                                : fmt::format("not a rebuilt family ({}: legacy, werewolf or not a PPB skeleton - no rows) - fail closed",
                                              CapsuleDescriptor::FamilyKey(CapsuleDescriptor::PeekFamilyOf(actor)));
            else if (!d.rows)
                d.why = fmt::format("no body-follow rows for family {} - fail closed", d.fd->key);
            else if (!d.rows->ok)
                d.why = fmt::format("family {}: {} - fail closed", d.fd->key, d.rows->why ? d.rows->why : "refused by the generator");
            else if (!anim || !anim->parentIndices.data())
                d.why = "no animation skeleton on her character setup - fail closed";
            const char* rw = "not read";
            if (d.why.empty() && !BfUnmappedInReverse(driver, kBfPelvis, rw))
                d.why = fmt::format("THE REVERSE-MAPPER CHECK: '{}' - {} (its drawn turn would be the ragdoll's) - fail closed", kBfPelvis, rw);
            if (d.why.empty()) {
                const int nAn = static_cast<int>(anim->bones.size());
                for (int s = 0; s < BF::kSrcCount; ++s) {
                    d.srcBone[s] = FindBoneIndex(anim, BF::Data::kSrcNames[s]);
                    d.srcNode[s] = root->GetObjectByName(RE::BSFixedString(BF::Data::kSrcNames[s]));
                }
                for (int l = 0; l < kBfLists; ++l) {
                    for (int i = 0; i < d.rows->count; ++i) {
                        const BF::Row& r = d.rows->rows[i];
                        if (r.slot != kBfListSlot[l] || r.left != kBfListLeft[l]) continue;
                        ++d.nRows[l];
                        for (int k = 0; k < BF::kEnds; ++k) {
                            if (BF::ShareOk(r.a[k]) > 0.f) d.need[l][r.a[k].src] = true;
                            if (BF::ShareOk(r.b[k]) > 0.f) d.need[l][r.b[k].src] = true;
                        }
                    }
                    if (d.nRows[l] == 0) { d.listWhy[l] = "no rows on this list for her family"; continue; }
                    d.node[l]     = root->GetObjectByName(RE::BSFixedString(kBfListNode[l]));
                    d.bodyBone[l] = FindBoneIndex(anim, kBfListNode[l]);
                    if (!d.node[l]) { d.listWhy[l] = fmt::format("no drawn '{}' on her 3D", kBfListNode[l]); continue; }
                    if (d.bodyBone[l] < 0 || d.bodyBone[l] >= nAn) { d.listWhy[l] = fmt::format("no '{}' in her animation skeleton", kBfListNode[l]); continue; }
                    for (int s = 0; s < BF::kSrcCount; ++s)
                        if (d.need[l][s] && (d.srcBone[s] < 0 || d.srcBone[s] >= nAn)) d.listWhy[l] = fmt::format("no '{}' in her animation skeleton", BF::Data::kSrcNames[s]);
                    if (!d.listWhy[l].empty()) continue;
                    const char* mw = "not read";
                    if (!BfReadMapping(driver, kBfListNode[l], d.node[l], d.aR[l], d.aT[l], mw)) { d.listWhy[l] = fmt::format("her live mapper did not read ({})", mw); continue; }

                    const int nRef0 = (std::min)(static_cast<int>(anim->referencePose.size()), static_cast<int>(anim->parentIndices.size()));
                    auto      ref0  = [&](int i, BF::Aff& o) { return i >= 0 && i < nRef0 && BfLocalOf(anim->referencePose[i], o); };
                    for (int s = 0; s < BF::kSrcCount; ++s)
                        if (d.need[l][s]) d.refOk[l][s] = BF::RelOf(d.bodyBone[l], d.srcBone[s], anim->parentIndices.data(), nRef0, ref0, d.refRel[l][s]);
                }
            }
            if (d.why.empty()) {

                for (int s = 0; s < BF::kSrcCount; ++s) {
                    if (!BF::SrcBodiless(s) || std::strcmp(BF::Data::kSrcNames[s], kBfPelvis) == 0) continue;
                    bool needed = false;
                    for (int l = 0; l < kBfLists; ++l) needed = needed || (kBfListGroup[l] == BF::kShoulder && d.listWhy[l].empty() && d.need[l][s]);
                    if (!needed) continue;
                    const char* sw = "not read";
                    if (BfUnmappedInReverse(driver, BF::Data::kSrcNames[s], sw)) continue;
                    for (int l = 0; l < kBfLists; ++l)
                        if (kBfListGroup[l] == BF::kShoulder && d.listWhy[l].empty() && d.need[l][s])
                            d.listWhy[l] = fmt::format("THE REVERSE-MAPPER CHECK: '{}' - {} (its drawn turn would be the ragdoll's) - fail closed", BF::Data::kSrcNames[s], sw);
                }
            }
            if (d.why.empty()) {
                std::string lists;
                for (int l = 0; l < kBfLists; ++l)
                    lists += fmt::format("{}{} {}: {}", lists.empty() ? "" : " | ", kBfListName[l], BF::kGroupName[kBfListGroup[l]],
                                         d.listWhy[l].empty() ? fmt::format("{} capsule row(s), aFromB t ({:+.3f} {:+.3f} {:+.3f})", d.nRows[l], d.aT[l][0], d.aT[l][1], d.aT[l][2])
                                                              : "OFF (" + d.listWhy[l] + ")");
                logger::info("BODYFOLLOW {:08X} '{}' ON (thigh tops {}, waist {}, shoulder cap {}): family {} | {} | her animation track (TRACK_POSE) read against the hkx "
                             "reference | reverse mapper: '{}' unmapped{}{}",
                             id, d.name, onT ? "on" : "off", onW ? "on" : "off", onS ? "on" : "off", d.fd->key, lists, kBfPelvis,
                             (d.listWhy[3].empty() || d.listWhy[4].empty() || d.listWhy[5].empty()) ? ", the clavicles + the arm roll the shoulder cap reads unmapped" : "",
                             PpbApi::IsChildActor(actor) ? " (a child)" : "");
                d.saidWhy.clear();
            } else if (d.why != d.saidWhy) {
                logger::info("BODYFOLLOW {:08X} '{}' OFF: {}", id, d.name, d.why);
                d.saidWhy = d.why;
            }
        }
        if (!d.why.empty()) {
            if (GrabDiag::BodyFollowHas(id)) {
                GrabDiag::BodyFollowOut o;
                GrabDiag::BodyFollowApply(actor, nullptr, o);
            }
            return;
        }
        GrabDiag::BodyFollowIn in;
        in.fd = d.fd;
        bool anyOn = false;
        const bool onG[BF::kGroupCount] = { onT, onW, onS };
        for (int l = 0; l < kBfLists; ++l) {
            in.on[l]   = onG[kBfListGroup[l]] && d.listWhy[l].empty();
            in.node[l] = in.on[l] ? d.node[l] : nullptr;
            anyOn      = anyOn || in.on[l];
        }
        if (!anyOn && !GrabDiag::BodyFollowHas(id)) return;

        auto* gen = reinterpret_cast<Hkb::GeneratorOutput*>(generatorOutputRaw);
        auto* hdr = gen ? Hkb::GetHeader(gen, Hkb::TRACK_POSE) : nullptr;
        const RE::hkQsTransform* pose = (hdr && hdr->numData > 0 && hdr->onFraction > 0.f) ? reinterpret_cast<const RE::hkQsTransform*>(Hkb::GetData(gen, hdr)) : nullptr;
        const int nPose = pose ? (std::min)(static_cast<int>(hdr->numData), static_cast<int>(d.anim->parentIndices.size())) : 0;
        const std::int16_t* par = d.anim->parentIndices.data();
        auto localNow = [&](int i, BF::Aff& o) { return i >= 0 && i < nPose && BfLocalOf(pose[i], o); };
        float lag[BF::kGroupCount]{};
        bool  lagOk[BF::kGroupCount]{};
        float degG[BF::kGroupCount]{};
        for (int l = 0; l < kBfLists; ++l) {
            if (!in.on[l]) continue;
            if (!pose) { in.keep[l] = true; continue; }
            const float S = d.node[l]->world.scale;
            bool any = false;
            for (int s = 0; s < BF::kSrcCount; ++s) {
                if (!d.need[l][s]) continue;
                BF::Aff rn, g, bm;
                if (!d.refOk[l][s] || !BF::RelOf(d.bodyBone[l], d.srcBone[s], par, nPose, localNow, rn) || !BF::MotionOf(rn, d.refRel[l][s], g) ||
                    !BF::BodyMotion(g, d.aR[l], d.aT[l], S, bm))
                    continue;
                std::memcpy(in.B[l][s], bm.R, sizeof bm.R);
                std::memcpy(in.B[l][s] + 9, bm.t, sizeof bm.t);
                in.have[l][s] = true;
                any = true;
                const int gi = kBfListGroup[l];
                degG[gi] = (std::max)(degG[gi], BF::AngleDeg(g.R));

                if (d.srcNode[s]) {
                    const RE::NiMatrix3& Rb = d.node[l]->world.rotate;
                    const RE::NiMatrix3& Rs = d.srcNode[s]->world.rotate;
                    float Rd[9];
                    for (int r = 0; r < 3; ++r)
                        for (int c = 0; c < 3; ++c) Rd[r * 3 + c] = Rb.entry[0][r] * Rs.entry[0][c] + Rb.entry[1][r] * Rs.entry[1][c] + Rb.entry[2][r] * Rs.entry[2][c];
                    float Dd[9];
                    for (int r = 0; r < 3; ++r)
                        for (int c = 0; c < 3; ++c) Dd[r * 3 + c] = Rd[0 * 3 + r] * rn.R[0 * 3 + c] + Rd[1 * 3 + r] * rn.R[1 * 3 + c] + Rd[2 * 3 + r] * rn.R[2 * 3 + c];
                    const float a = BF::AngleDeg(Dd);
                    if (std::isfinite(a)) { lag[gi] = (std::max)(lag[gi], a); lagOk[gi] = true; }
                }
            }
            if (!any) in.keep[l] = true;
        }
        GrabDiag::BodyFollowOut o;
        GrabDiag::BodyFollowApply(actor, &in, o);
        std::string refused;
        for (int l = 0; l < kBfLists; ++l)
            if (o.why[l]) refused += fmt::format("{}{}: {}", refused.empty() ? "" : " | ", kBfListName[l], o.why[l]);
        if (!refused.empty()) {
            if (d.saidWhy != refused) {
                logger::info("BODYFOLLOW {:08X} '{}' REFUSED: {}", id, d.name, refused);
                d.saidWhy = refused;
            }
        } else if (!d.saidWhy.empty()) {
            d.saidWhy.clear();
        }

        const auto now = std::chrono::steady_clock::now();
        if (!d.winOpen) { d.winOpen = true; d.winT0 = now; }
        ++d.drives;
        if (!pose) ++d.noPose;
        for (int g = 0; g < BF::kGroupCount; ++g) {
            d.degMax[g] = (std::max)(d.degMax[g], degG[g]);
            if (lagOk[g]) { d.lagMax[g] = (std::max)(d.lagMax[g], lag[g]); d.lagSum[g] += lag[g]; ++d.lagN[g]; }
        }
        for (int l = 0; l < kBfLists; ++l) {
            const int g = kBfListGroup[l];
            d.movedMax[g] = (std::max)(d.movedMax[g], o.maxU[l]);
            d.caps[l]     = o.caps[l];
            d.refused[l] += o.refused[l];
            d.keep[l]    += in.keep[l] ? 1 : 0;
        }
        if (now - d.winT0 >= std::chrono::seconds(10)) {
            int refusedAll = 0;
            for (int l = 0; l < kBfLists; ++l) refusedAll += d.refused[l];

            logger::info("BODYFOLLOW {:08X} '{}' family {}: thigh tops {} - capsules R {} / L {}, max turn {:.1f} deg, moved max {:.2f} u, animation vs drawn {:.1f} deg max ({:.1f} mean) | "
                         "waist {} - capsules {}, max turn {:.1f} deg, moved max {:.2f} u, animation vs drawn {:.1f} deg max ({:.1f} mean) | shoulder cap {} - capsules chest {} / "
                         "R arm {} / L arm {}, max turn {:.1f} deg, moved max {:.2f} u, animation vs drawn {:.1f} deg max ({:.1f} mean) | {} drive(s){}{}",
                         id, d.name, d.fd->key, onT ? "on" : "off", d.caps[0], d.caps[1], d.degMax[0], d.movedMax[0], d.lagMax[0], d.lagN[0] ? d.lagSum[0] / d.lagN[0] : 0.f,
                         onW ? "on" : "off", d.caps[2], d.degMax[1], d.movedMax[1], d.lagMax[1], d.lagN[1] ? d.lagSum[1] / d.lagN[1] : 0.f,
                         onS ? "on" : "off", d.caps[3], d.caps[4], d.caps[5], d.degMax[2], d.movedMax[2], d.lagMax[2], d.lagN[2] ? d.lagSum[2] / d.lagN[2] : 0.f, d.drives,
                         refusedAll ? fmt::format(" | {} end pair(s) kept at their source (would meet / not a number)", refusedAll) : std::string(),
                         d.noPose ? fmt::format(" | {} drive(s) with no animation track (kept)", d.noPose) : std::string());
            d.winT0 = now;
            d.drives = 0; d.noPose = 0;
            for (int g = 0; g < BF::kGroupCount; ++g) { d.degMax[g] = 0.f; d.movedMax[g] = 0.f; d.lagMax[g] = 0.f; d.lagSum[g] = 0.f; d.lagN[g] = 0; }
            for (int l = 0; l < kBfLists; ++l) { d.refused[l] = 0; d.keep[l] = 0; }
        }
    }

    void ApplyToPoseTrack(RE::hkbRagdollDriver* driver, float deltaTime, void* generatorOutputRaw)
    {
        t_heelDriveBias = 0.f;   // FIRST: never let one actor's heel bias leak into another's drive
        t_heelArmId     = 0;
        t_heelArmActor  = nullptr;
        t_heelBiasUsed  = false;
        t_heelArmed     = false;
        t_chopBody      = nullptr;
        t_pg            = PgDriveTls{};
        t_conf.armed = false;    // same discipline for the pose-conform set (ApplyPoseConform also
        t_conf.dump  = false;    // disarms on consume — belt and suspenders across early returns)
        t_spineStage = "entry"; t_spineActor = 0;   // 2.2.0 breadcrumb
        if (!driver || !generatorOutputRaw) return;

        s_poseTrackFires.fetch_add(1, std::memory_order_relaxed);

        // One-shot log on the very first hook fire where we can actually
        // resolve an actor — proves the chain is wired end-to-end.
        auto* actor = GetActorFromDriver(driver);
        if (!actor) return;
        if (actor == RE::PlayerCharacter::GetSingleton()) return;  // VRIK owns player arms

        const std::uint32_t id = actor->GetFormID();

        // DISMEMBER GUARD (2026-07-26): enroll/maintain, then hard-skip every PPB per-actor
        // system for NGD head-clone actors and dismembered corpses. A clone never gets a rig
        // (the arms-off artifact), GHOST/NFING never latch onto a severed head, and PIVRESCALE
        // never fights a detached ragdoll. See DismemberGuard.h.
        t_spineActor = id;
        t_spineStage = "DismemberGuard::Tick";
        DismemberGuard::Tick(actor);
        t_spineStage = "GenitalProbe::Tick";
        GenitalProbe::Tick(actor);   // no-op unless genProbe 1
        t_spineStage = "DismemberGuard::IsExcluded / Orifice::ReleaseActor";
        if (DismemberGuard::IsExcluded(actor)) {
            // ORIFICE: this gate is a POINT OF NO RETURN — once excluded, Orifice::OnPreDrive
            // (below) is never called for this actor again, so an armed bone ring would stay
            // pushed open for the life of the 3D (kill + dismember mid-touch, an NGD head clone,
            // an FF-spawn enrollment race). Give the module its one last frame here, while her
            // nodes are still live. No-op for an actor it was never holding.
            Orifice::ReleaseActor(actor);
            return;
        }

        t_spineStage = "PassengerPreDrive";
        PassengerPreDrive(actor, driver);

        // PIVGUARD (2026-07-29 v2): per-actor PLANCK pivot-collapse scoping + stranded-pivot
        // self-heal. Sets the flag 0 for THIS PPB-skeleton actor's drive; Hooks.cpp restores it
        // right after the chain. See PivFix.cpp for the full design + the v1 postmortem.
        t_spineStage = "PivGuardOnPreDrive";
        ObjectHold::PivGuardOnPreDrive(actor, driver->ragdoll);

        // DIAGNOSTIC (2026-07-08, read-only): register the perf contact listener on this actor's Havok
        // world when `perf` is armed (idempotent per world, from the main thread outside the step), and
        // apply any pending `capdis` disableChild spike for this actor (double-gated by lodSpike + a
        // matching FormID). No-op cost when disarmed and no spike is queued.
        t_spineStage = "Diag::OnPreDrive";
        Diag::OnPreDrive(actor);

        // PERF SYSTEM (2026-07-09): per-actor child-LOD tick — evaluates the FULL/REDUCED/CORE tier and
        // applies staged enabledChildren diffs under the world lock. Inert until perfPreset > 0.
        t_spineStage = "PerfSys::OnPreDrive";
        PerfSys::OnPreDrive(actor);

        // FURNITURE VERDICT + PROBE (2026-09-12): the six-state rule + lean exception, classified and cached for the push
        // sensor (PoseConformPrepare below) and PushStep; PUSHFURN receipt on change; FURNPROBE line when furnProbe is on.
        // MUST run before PoseConformPrepare — the sensor arming reads this drive's verdict from the cache.
        t_spineStage = "FurnitureTick";
        FurnitureTick(actor);

        t_spineStage = "HeelRetPreDrive";
        HeelRetPreDrive(actor, driver);
        t_spineStage = "ApplyHeelFix";
        ApplyHeelFix(actor, driver, generatorOutputRaw);

        t_heelArmId    = actor->GetFormID();
        t_heelArmActor = actor;
        t_heelArmed    = t_heelDriveBias != 0.f;
        // XP32 POSE-CONFORM (2026-07-10): park this drive's XP32-derived ragdoll-local translations in
        // the TLS; Hooks::InnerDriveChainHook (0xA26C05) writes them into the drive pose (and emits the
        // poseConformDump comparison). Root-level heel bias + bone-level conform are independent — both
        // apply. Knob-gated inside (poseConform / poseConformDump both 0 -> cheap no-op).
        t_spineStage = "PoseConformPrepare";
        PoseConformPrepare(actor, driver, generatorOutputRaw);
        t_spineStage = "DivergenceProbe";
        DivergenceProbe(actor, driver);   // measure-only (doc 25 section 7.7)
        t_spineStage = "RagFrameDrive";
        RagFrameDrive(actor, driver, generatorOutputRaw);   // measure-only (Ragdoll Research 05)
        t_spineStage = "ReDrive";
        ReDrive(actor, driver, generatorOutputRaw);

        t_spineStage = "CapFixPollFile";
        ObjectHold::CapFixPollFile();
        t_spineStage = "CapFixApply";
        const std::int64_t capIn = FrameLanes::PpbStepBegin();
        GrabDiag::CapFixApply(actor, driver->ragdoll);
        FrameLanes::PpbStepEnd(true, capIn, id);

        t_spineStage = "PelvisFollowDrive";
        PelvisFollowDrive(actor, driver, id);
        // FINGER CAPS: per-frame (NOT gen-gated) far-endpoint rewrite — the FingerX0->FingerX2 span
        // crosses the PIP joint, so it must follow the live pose. Graceful no-op until the NIF bake lands.
        t_spineStage = "FingerCapTrack";
        GrabDiag::FingerCapTrack(actor);
        // NPC FINGER TEST v2 (2026-07-09): runtime DYNAMIC finger capsules on the one selected/nearest
        // rig — creation, per-frame guards, and the velocity drive all live at this pre-drive seam
        // (fresh node transforms, live world in hand). Inert until npcFingerEnable/`nfing`.
        t_spineStage = "NpcFinger::OnPreDrive (rigs / garment / GEN)";
        NpcFinger::OnPreDrive(actor, deltaTime);
        // ORIFICE DRIVE (2026-08-19): sense the pelvic sensor ladder against the touch API's
        // probes, ease, and write the vaginal/anal bone rings (absolute, rest + offset). Placed
        // AFTER NpcFinger so the finger rig's own node work is already done, and after the
        // dismember/PivGuard gates above so an excluded actor never reaches it. Inert (and
        // self-restoring) until orificeEnable. NPC-only — the player is excluded above.
        t_spineStage = "Orifice::OnPreDrive";
        Orifice::OnPreDrive(actor, deltaTime);

        if (PpbTail::SeamWanted()) {
            t_spineStage = "PpbTail::OnPoseTrack";
            auto* genT = reinterpret_cast<Hkb::GeneratorOutput*>(generatorOutputRaw);
            auto* phT  = Hkb::GetHeader(genT, Hkb::TRACK_POSE);
            auto* chT  = driver->character;
            const RE::hkaSkeleton* skT = (chT && chT->setup) ? chT->setup->animationSkeleton.get() : nullptr;
            if (phT && phT->numData > 0 && skT)
                PpbTail::OnPoseTrack(id, skT, Hkb::GetData(genT, phT), static_cast<int>(phT->numData),
                                     reinterpret_cast<RE::hkQsTransform*>(chT ? chT->poseLocal : nullptr),
                                     chT ? static_cast<int>(chT->numPoseLocal) : 0);
        }
        t_spineStage = "PivFix (bind-relation cache / PivFixApply / ReScale / clavicle follow / finger curl)";
        // PIV FIX: live joint-pivot re-seat (wrist/elbow/shoulder, R side) — same gen/poll loop.
        // The partner-side targets come from the RUNTIME BIND relations (referencePose math), computed
        // once per driver and cached: pose-independent, so the 07-04 contamination trap can't recur.
        {
            auto itBR = s_bindRelCache.find(driver);

            const bool                pcOwnOn = ObjectHold::PivCacheOwnerOn();
            auto*                     pcCh    = driver->character;
            const PivCacheRule::Owner pcNow{ id, (pcCh && pcCh->setup) ? static_cast<const void*>(pcCh->setup->animationSkeleton.get()) : nullptr,
                                             static_cast<const void*>(actor->Get3D()), static_cast<const void*>(driver->ragdoll) };
            PivCacheRule::Verdict     pcStale = PivCacheRule::kKeep;
            PivCacheRule::Owner       pcWas{};
            float                     pcWasT[2][3]{};
            bool                      pcWasV[2]{};
            const std::uint64_t pcEp = PpbEpoch::Of(id, actor->Get3D(), driver->ragdoll, "the bind-relation card");
            if (pcOwnOn && itBR != s_bindRelCache.end()) {
                pcStale = PivCacheRule::Judge(itBR->second.owner, pcNow);

                if (pcStale == PivCacheRule::kKeep && !EpochRule::Same(true, itBR->second.epoch, pcEp)) {
                    if (EpochRule::CaughtNote(true, itBR->second.epoch, pcEp))
                        PpbEpoch::Caught("the bind-relation card (PIVCACHE)", id, static_cast<const void*>(driver), itBR->second.epoch, pcEp);
                    pcStale = PivCacheRule::kOther3D;
                }
                if (pcStale != PivCacheRule::kKeep) {
                    const PivCache& old = itBR->second;
                    pcWas     = old.owner;
                    pcWasV[0] = old.followValid;
                    pcWasV[1] = old.followValidL;
                    for (int k = 0; k < 3; ++k) {
                        pcWasT[0][k] = old.refT[k];
                        pcWasT[1][k] = old.refTL[k];
                    }
                    s_bindRelCache.erase(itBR);
                    itBR = s_bindRelCache.end();
                }
            }
            if (itBR == s_bindRelCache.end()) {
                PivCache pc{};
                pc.owner = pcNow;
                pc.epoch = pcEp;
                ComputePivBindRels(driver, pc.rels.data());
                // Clavicle-follow data: each upper arm's PARENT bone name + its parent-local bind
                // transform (R = NPC R Clavicle [RClv] chain, L = NPC L Clavicle [LClv] chain).
                auto*                  characterC = driver->character;
                const RE::hkaSkeleton* skelC = (characterC && characterC->setup) ?
                    characterC->setup->animationSkeleton.get() : nullptr;
                if (skelC) {
                    struct FollowSide { const char* bone; std::string* parent; float* R; float* t; bool* valid; const char* tag; };
                    const FollowSide sides[2] = {
                        { "NPC R UpperArm [RUar]", &pc.armParent,  pc.refR,  pc.refT,  &pc.followValid,  "R" },
                        { "NPC L UpperArm [LUar]", &pc.armParentL, pc.refRL, pc.refTL, &pc.followValidL, "L" },
                    };
                    const auto* parents = skelC->parentIndices.data();
                    const int   nB = (int)skelC->referencePose.size();
                    for (const auto& s : sides) {
                        const int ua = FindBoneIndex(skelC, s.bone);
                        if (ua >= 0 && ua < nB && parents && parents[ua] >= 0) {
                            const int pIdx = parents[ua];
                            *s.parent = skelC->bones[pIdx].name.c_str();
                            const RE::NiMatrix3 rl = MatrixFromQuat(skelC->referencePose[ua].rotation);
                            // TRANSLATION from the LIVE NIF node local, NOT referencePose (2026-07-10
                            // pose-conform alignment): referencePose carries the ANIM-DATA bind lengths
                            // (~19-20u clavicle->upperarm) while the conform rests the bodies at the
                            // XP32 NIF's (~22.8u). The node's local.translate is the NIF's constant
                            // (animations write rotations only) — the same source the conform composes.
                            // Rotation stays referencePose (bind orientation, matches the follow math).
                            RE::NiPoint3 tl = GetTranslation(skelC->referencePose[ua]);
                            if (auto* root3d = actor->Get3D()) {
                                if (auto* uaNode = root3d->GetObjectByName(s.bone))
                                    tl = uaNode->local.translate;
                            }
                            for (int r = 0; r < 3; ++r)
                                for (int c = 0; c < 3; ++c) s.R[r*3 + c] = rl.entry[r][c];
                            s.t[0] = tl.x; s.t[1] = tl.y; s.t[2] = tl.z;
                            *s.valid = true;
                            logger::info("PivFollow cache ({}): upper arm parent bone = '{}' refT=[{:.2f} {:.2f} {:.2f}] (NIF-local source)",
                                         s.tag, *s.parent, tl.x, tl.y, tl.z);
                        }
                    }
                }
                // Contact-curl bone indices (2026-07-16): resolved once per driver alongside
                // the bind relations. Bracketed XP32 names are REQUIRED — unbracketed names
                // silently resolve -1 (the AIHands lesson). Missing bones stay -1 = skipped.
                if (skelC) {
                    static constexpr const char* kCurlBones[12] = {
                        "NPC R Finger10 [RF10]", "NPC R Finger11 [RF11]", "NPC R Finger12 [RF12]",
                        "NPC R Finger20 [RF20]", "NPC R Finger21 [RF21]", "NPC R Finger22 [RF22]",
                        "NPC R Finger30 [RF30]", "NPC R Finger31 [RF31]", "NPC R Finger32 [RF32]",
                        "NPC R Finger40 [RF40]", "NPC R Finger41 [RF41]", "NPC R Finger42 [RF42]",
                    };
                    for (int b = 0; b < 12; ++b)
                        pc.fingerBone[b] = FindBoneIndex(skelC, kCurlBones[b]);
                }

                if (skelC) {
                    static constexpr const char* kSpineRefBone[4] = { "NPC Spine1 [Spn1]", "NPC Spine2 [Spn2]", "NPC Neck [Neck]", "NPC Head [Head]" };
                    const int nRef = static_cast<int>(skelC->referencePose.size());
                    bool      ok   = true;
                    for (int k = 0; k < 4; ++k) {
                        const int bi = FindBoneIndex(skelC, kSpineRefBone[k]);
                        if (bi >= 0 && bi < nRef) {
                            pc.spineRef[k] = GetTranslation(skelC->referencePose[bi]).Length();
                            ok = ok && pc.spineRef[k] > 0.01f;
                        } else
                            ok = false;
                    }
                    pc.spineRefOk = ok;
                }
                itBR = s_bindRelCache.emplace(driver, std::move(pc)).first;

                if (pcOwnOn) {
                    const char* pcNm = actor->GetDisplayFullName();
                    if (!pcNm) pcNm = "?";
                    if (pcStale != PivCacheRule::kKeep) {
                        const PivCache& nw = itBR->second;
                        auto pcT = [](const float* t, bool ok) {
                            return ok ? fmt::format("[{:.2f} {:.2f} {:.2f}]", t[0], t[1], t[2]) : std::string("none");
                        };
                        logger::warn("PIVCACHE STALE {:08X} '{}': this driver's card was {} (built for {:08X}) - REBUILT from hers | the old card's clavicle -> "
                                     "upper-arm translation R {} L {} -> hers R {} L {} (game u; a PPB adult reads [0 0 14.04] female / [0 0 11.35] male) | old "
                                     "skeleton {} 3D {} ragdoll {} -> now {} / {} / {} | IR1: a dead driver's card found at a reused address (Irileth 12-10: her "
                                     "shoulders ~80 u off, her arms and upper body twisted)",
                                     id, pcNm, PivCacheRule::VerdictText(pcStale), pcWas.id, pcT(pcWasT[0], pcWasV[0]), pcT(pcWasT[1], pcWasV[1]),
                                     pcT(nw.refT, nw.followValid), pcT(nw.refTL, nw.followValidL), pcWas.skel, pcWas.root, pcWas.rag, pcNow.skel,
                                     pcNow.root, pcNow.rag);
                    }
                    int pcDropped = 0;
                    for (auto it = s_bindRelCache.begin(); it != s_bindRelCache.end();) {
                        if (it != itBR && PivCacheRule::IsHerOldCard(it->second.owner, id, pcNow.root)) {
                            it = s_bindRelCache.erase(it);
                            ++pcDropped;
                        } else
                            ++it;
                    }
                    if (pcDropped)
                        logger::info("PIVCACHE DROP {:08X} '{}': {} card(s) of her earlier 3D dropped (their drivers went with it; {} card(s) kept)", id,
                                     pcNm, pcDropped, s_bindRelCache.size());
                }
            }
            // PIVOT DESCALE (2026-07-09): SUPERSEDED 2026-07-14 by the uniform re-scale system and no
            // longer called. It drove EVERY non-scale-1 NPC's pivots to baked scale-1, which is WRONG for
            // a correctly-scaled NPC (it pushed her joints off her own nodes). PivScaleCorrect below must
            // see the RAW engine pivots (baked × GetScale) so its factor = trueScale/GetScale lands them
            // at baked × trueScale. (Function + pivDescale knob kept as inert reference.)
            ObjectHold::PivFixApply(actor, itBR->second.rels.data(), IsStatuePose(id));

            ObjectHold::PivLatchNote latchNote{};
            latchNote.spineRefOk = itBR->second.spineRefOk;
            for (int k = 0; k < 4; ++k) latchNote.spineRef[k] = itBR->second.spineRef[k];
            ObjectHold::PivScaleCorrect(actor, &latchNote);
            if (latchNote.latched || latchNote.refused) PivChainReceipt(actor, driver, latchNote);

            if (ObjectHold::g_tune.spineWatch > 0.5f || s_spwLive.load(std::memory_order_relaxed)) {
                const char* spwStage = t_spineStage;
                t_spineStage = "SpineWatchPre";
                SpineWatchPre(actor, driver, generatorOutputRaw);
                t_spineStage = spwStage;
            }

            const float* uaR[2] = { nullptr, nullptr };
            const float* uaT[2] = { nullptr, nullptr };
            if (auto itC = s_confCache.find(id); itC != s_confCache.end() &&
                                                 ConfFixActive(itC->second, actor->Get3D(), driver->ragdoll)) {
                const ConfCache& cc = itC->second;
                for (int i = 0; i < cc.n; ++i) {
                    if (!cc.node[i] || !cc.name[i]) continue;
                    if (std::strcmp(cc.name[i], "NPC R UpperArm [RUar]") == 0)      { uaR[0] = cc.aR[i]; uaT[0] = cc.aT[i]; }
                    else if (std::strcmp(cc.name[i], "NPC L UpperArm [LUar]") == 0) { uaR[1] = cc.aR[i]; uaT[1] = cc.aT[i]; }
                }
            }

            PivCache&  pcF    = itBR->second;
            int        cfMode = ObjectHold::PivClavFollowMode();

            if (cfMode == 1 && (!(uaR[0] && uaR[1]) || PpbApi::IsChildActor(actor))) cfMode = 0;
            const bool cfHold = ObjectHold::PivClavFollowGrabHoldOn();
            const bool cfKit  = cfMode != 0 || cfHold || pcF.cfMode != 0 || pcF.cfRcpt[0] || pcF.cfRcpt[1] || pcF.cfHoldOn;
            if (!cfKit && itBR->second.followValid)
                ObjectHold::PivFollowShoulder(actor, false, itBR->second.armParent.c_str(),
                                              itBR->second.refR, itBR->second.refT, uaR[0], uaT[0]);
            if (!cfKit && itBR->second.followValidL)
                ObjectHold::PivFollowShoulder(actor, true, itBR->second.armParentL.c_str(),
                                              itBR->second.refRL, itBR->second.refTL, uaR[1], uaT[1]);
            if (cfKit)
                ClavFollowKitDrive(actor, driver, id, pcF, uaR, uaT, cfMode, cfHold);
            // JOINT-TRACK knob trigger (2026-07-10): `jtrackNow` 0 -> non-0 arms a ~2 s window in
            // which every driven actor dumps the read-only joint-vs-bone audit ONCE (the `jtrack`
            // console donors were all taken — the knob is the working trigger). Placed AFTER the
            // descale/seat/heal/follow writes above so the dump measures the state this frame
            // actually ships with.
            ObjectHold::PivJointTrackTick(actor);

            // ── CONTACT-DRIVEN FINGER CURL (2026-07-16, the "fingers conform to what they touch"
            // writer). NpcFinger's DriveRig charges per-finger curl factors from capsule
            // displacement (leaky integrator + EMA); here — with TRACK_POSE + poseLocal in hand,
            // the same dual-write contract as the statue — each charged finger's 3 segments get
            // a RotX flexion of kFistShare[seg] × curl (the AIHands FP_Fist proportions,
            // in-VR-validated). npcFingerCurlMode 0 = ADDITIVE on the frame's animation local
            // (contact DEFLECTS whatever pose the animation holds); 1 = BIND-RELATIVE (grasp
            // override, the AIHands wrap style). Rotations ONLY; runs before the statue block so
            // a statued NPC still reads pure bind (diagnostics win). Cost: 12 quat muls, only on
            // the ONE rigged actor, only while a finger is actually charged.
            {
                float curl[4];
                if (NpcFinger::GetFingerCurl(id, curl)) {
                    auto* genF = reinterpret_cast<Hkb::GeneratorOutput*>(generatorOutputRaw);
                    auto* phF  = Hkb::GetHeader(genF, Hkb::TRACK_POSE);
                    auto* characterF = driver->character;
                    const RE::hkaSkeleton* skelF = (characterF && characterF->setup) ?
                        characterF->setup->animationSkeleton.get() : nullptr;
                    if (phF && phF->numData > 0 && skelF) {
                        auto* poseF = reinterpret_cast<RE::hkQsTransform*>(Hkb::GetData(genF, phF));
                        auto* poseLocalF = reinterpret_cast<RE::hkQsTransform*>(
                            characterF ? characterF->poseLocal : nullptr);
                        const int  nPL      = characterF ? characterF->numPoseLocal : 0;
                        const bool bindRel  = ObjectHold::NpcFingerCurlMode() >= 0.5f;
                        static constexpr float kFistShare[3] = { 1.40f, 1.50f, 1.30f };  // rad, MCP/PIP/DIP
                        if (poseF) {
                            for (int f = 0; f < 4; ++f) {
                                if (curl[f] < 0.001f) continue;
                                for (int s = 0; s < 3; ++s) {
                                    const int bi = itBR->second.fingerBone[f * 3 + s];
                                    if (bi < 0 || bi >= (int)phF->numData) continue;
                                    const float ang = kFistShare[s] * curl[f];
                                    const RE::hkQuaternion base =
                                        (bindRel && bi < (int)skelF->referencePose.size())
                                            ? skelF->referencePose[bi].rotation
                                            : poseF[bi].rotation;
                                    const RE::hkQuaternion q = QuatMulRotX(base, ang);
                                    poseF[bi].rotation = q;
                                    if (poseLocalF && bi < nPL) poseLocalF[bi].rotation = q;
                                }
                            }
                        }
                    }
                }
            }
        }

        t_spineStage = "first-fire receipt / statue";
        if (!s_poseTrackFirstFire.exchange(true, std::memory_order_relaxed)) {
            auto* base = actor->GetActorBase();
            const char* nm = (base && base->GetFullName()) ? base->GetFullName() : "<unnamed>";
            logger::info(
                "FIRST-FIRE ApplyToPoseTrack — actor {:08X} \"{}\" resolved from driver 0x{:X}. "
                "Pose-track pipeline live.",
                actor->GetFormID(), nm, reinterpret_cast<std::uintptr_t>(driver));
        }

        // ── STATUE MODE ──────────────────────────────────────────────────────
        // Flagged actor: stomp EVERY bone with the skeleton's reference (bind)
        // pose — TRACK_POSE + poseLocal dual-write, same contract as all our pose
        // work. Heel fix and the CapFix/PivFix calibration loops above have
        // already run.
        if (IsStatuePose(id)) {
            auto* genS = reinterpret_cast<Hkb::GeneratorOutput*>(generatorOutputRaw);
            auto* phS  = Hkb::GetHeader(genS, Hkb::TRACK_POSE);
            auto* characterS = driver->character;
            const RE::hkaSkeleton* skelS = (characterS && characterS->setup) ?
                characterS->setup->animationSkeleton.get() : nullptr;
            if (phS && phS->numData > 0 && skelS) {
                auto* poseS = reinterpret_cast<RE::hkQsTransform*>(Hkb::GetData(genS, phS));
                if (poseS) {
                    const auto& refP = skelS->referencePose;
                    auto* poseLocalS = reinterpret_cast<RE::hkQsTransform*>(
                        characterS ? characterS->poseLocal : nullptr);
                    const int nPL = characterS ? characterS->numPoseLocal : 0;
                    const int n   = (std::min)((int)phS->numData, (int)refP.size());
                    // ROTATIONS ONLY (07-04 fix): stomping full transforms also stomped bind
                    // translations/scales, which disagree with scaled hands (0.85) — fingers sank
                    // into the palm. Rotations define the pose; translations stay animation-owned.
                    for (int i = 0; i < n; ++i) {
                        poseS[i].rotation = refP[i].rotation;
                        if (poseLocalS && i < nPL) poseLocalS[i].rotation = refP[i].rotation;
                    }
                    static std::atomic<bool> s_statueFirst{ false };
                    if (!s_statueFirst.exchange(true, std::memory_order_relaxed))
                        logger::info("STATUE first apply — actor {:08X}, {} bones -> bind pose (the deliberate 'animations-failed' statue).", id, n);
                }
            }
        }

        t_spineStage = "TurnMirrorStateTick";
        TurnMirrorStateTick();
        if (TurnMirrorWriteOn() || ObjectHold::TurnMirrorLogOn() || TurnMirrorHeld() || TurnPivotsHeld()) {
            t_spineStage = "TurnMirrorPre";
            TurnMirrorPre(actor, driver, generatorOutputRaw, id);
        }

        t_spineStage = "BodyFollowDrive";
        BodyFollowDrive(actor, driver, id, generatorOutputRaw);

        if (JitRec::On()) {
            t_spineStage = "JitRec::PreOn";
            JitRec::PreOn(actor, driver, deltaTime);
        }
        (void)deltaTime;
    }
}

namespace PpbEpoch {
    namespace {
        struct Rec {
            RE::NiPointer<RE::NiAVObject> hold;
            EpochRule::Keeper             k;
            const void*                   saidReuse{ nullptr };
        };
        std::mutex                             s_epMx;
        std::unordered_map<std::uint32_t, Rec> s_ep;
        std::uint64_t                          s_epNext = 0;
        std::atomic<bool>                      s_epSaid{ false };
    }

    std::uint64_t Of(std::uint32_t a_id, const void* a_root3D, const void* a_ragdoll, const char* a_who)
    {
        if (a_id == EpochRule::kPlayerId) return EpochRule::kPlayerEpoch;
        RE::NiPointer<RE::NiAVObject> retired;
        EpochRule::SeeOut             o{};
        std::uint64_t                 was     = 0;
        const void*                   ragWas  = nullptr;
        bool                          sayReuse = false;
        {
            std::lock_guard<std::mutex> lk(s_epMx);
            Rec& r  = s_ep[a_id];
            was     = r.k.epoch;
            ragWas  = r.k.rag;
            o       = EpochRule::See(r.k, a_root3D, a_ragdoll, s_epNext);
            if (o.adopt) {
                retired = std::move(r.hold);
                r.hold.reset(static_cast<RE::NiAVObject*>(const_cast<void*>(a_root3D)));
            }

            if (o.why == EpochRule::kSeeReused3D && r.saidReuse != a_root3D) {
                r.saidReuse = a_root3D;
                sayReuse    = true;
            }
        }
        if (retired) ArmIK::RetireRootHold(retired);
        if (sayReuse)
            logger::info("EPOCH {:08X}: her 3D 0x{:X} stands at the ADDRESS of her previous 3D, which PPB's keeper had let go - a freed address reused "
                         "(the case PLANCK 0.8.3 allows, W4) or that same 3D back: epoch {} -> {}, every PPB identity test of hers sees a NEW 3D (shown by {}; said once per address)",
                         a_id, reinterpret_cast<std::uintptr_t>(a_root3D), was, o.epoch, a_who ? a_who : "?");
        else if (o.why == EpochRule::kSeeNewRagdoll)
            logger::info("EPOCH {:08X}: her ragdoll changed under the same 3D (0x{:X} -> 0x{:X}) - a rebuilt ragdoll: epoch {} -> {} (shown by {})", a_id,
                         reinterpret_cast<std::uintptr_t>(ragWas), reinterpret_cast<std::uintptr_t>(a_ragdoll), was, o.epoch, a_who ? a_who : "?");
        if (o.adopt && !s_epSaid.exchange(true, std::memory_order_relaxed))
            logger::info("EPOCH: the per-NPC 3D epoch runs (first numbered {:08X}, shown by {}) - PPB's identity tests compare address AND epoch "
                         "(EpochRule.h); its keeper HOLDS the 3D it numbers (released after the job join); a reused address is said as 'EPOCH <id>: her 3D "
                         "... ADDRESS of her previous 3D' (the keeper) or 'EPOCH <id> <test>: the SAME address ... under a NEW 3D epoch' (a test)",
                         a_id, a_who ? a_who : "?");
        return o.epoch;
    }

    std::uint64_t Peek(std::uint32_t a_id, const void* a_root3D)
    {
        if (a_id == EpochRule::kPlayerId) return EpochRule::kPlayerEpoch;
        std::lock_guard<std::mutex> lk(s_epMx);
        const auto it = s_ep.find(a_id);
        return it == s_ep.end() ? 0 : EpochRule::Peek(it->second.k, a_root3D);
    }

    void Caught(const char* a_test, std::uint32_t a_id, const void* a_addr, std::uint64_t a_was, std::uint64_t a_now)
    {
        logger::info("EPOCH {:08X} {}: the SAME address 0x{:X} under a NEW 3D epoch ({} -> {}: her 3D, or her ragdoll under it, was rebuilt since this was "
                     "taken) - where the object is new, the reused address W4 feared, caught (before B94 this test said \"unchanged\"); treated as NEW",
                     a_id, a_test ? a_test : "?", reinterpret_cast<std::uintptr_t>(a_addr), a_was, a_now);
    }

    void Sweep()
    {
        struct H {
            std::uint32_t id;
            const void*   root;
            const void*   cur;
        };
        std::vector<H> held;
        {
            std::lock_guard<std::mutex> lk(s_epMx);
            for (const auto& [id, r] : s_ep)
                if (r.k.root) held.push_back({ id, r.k.root, nullptr });
        }
        if (held.empty()) return;
        bool any = false;
        for (auto& h : held) {
            auto* a = RE::TESForm::LookupByID<RE::Actor>(h.id);
            h.cur   = (a && a->Is3DLoaded()) ? static_cast<const void*>(a->Get3D()) : nullptr;
            any     = any || h.cur != h.root;
        }
        if (!any) return;
        std::vector<RE::NiPointer<RE::NiAVObject>> retired;
        {
            std::lock_guard<std::mutex> lk(s_epMx);
            for (const auto& h : held) {
                if (h.cur == h.root) continue;
                auto it = s_ep.find(h.id);
                if (it == s_ep.end() || it->second.k.root != h.root) continue;
                if (EpochRule::Drop(it->second.k, h.cur)) retired.push_back(std::move(it->second.hold));
            }
        }
        for (auto& r : retired) ArmIK::RetireRootHold(r);
    }

    void ClearOnLoad()
    {
        std::unordered_map<std::uint32_t, Rec> gone;
        {
            std::lock_guard<std::mutex> lk(s_epMx);
            gone.swap(s_ep);
        }

    }
}
