// Probe.cpp - dumps the state of the NPC in the crosshair
#include "PCH.h"
#include "Probe.h"
#include "Tuning.h"    // ObjectHold::HeelFixEnabled — heel context
#include "PPBHook.h"   // ArmIK::IsStatueFlagged — statue context
#include "PivFix.h"    // ObjectHold::PivReadJointLocal — the loaded-pivot dump (bake-mapping diagnosis)
#include "PushStep.h"
#include "HoldGuard.h"
#include "Restraint.h"
#include "CapFix.h"
#include "Interop.h"

#include <algorithm>
#include <cmath>
#include <xmmintrin.h>   // _mm_store_ps

namespace logger = SKSE::log;

// ============================================================================
//  Probe — RE:: types only (no Havok SDK). All positions/velocities converted
//  to SKYRIM units for readability, matching every other PPB log line.
// ============================================================================
namespace {

    constexpr float kHavokToSkyrim = 1.0f / 0.0142875f;   // havok m -> skyrim u

    // hkpMotion::MotionType (RE/H/hkpMotion.h)
    const char* MotionTypeName(int t) {
        switch (t) {
        case 0: return "Invalid";
        case 1: return "Dynamic";
        case 2: return "SphereInertia";
        case 3: return "BoxInertia";
        case 4: return "Keyframed";
        case 5: return "Fixed";
        case 6: return "ThinBoxInertia";
        case 7: return "Character";
        default: return "?";
        }
    }
    // RE::KNOCK_STATE_ENUM (ActorState.h) — kGetUp=6 is the floating-NPC money value.
    const char* KnockStateName(int k) {
        switch (k) {
        case 0: return "Normal";
        case 1: return "Explode";
        case 2: return "ExplodeLeadIn";
        case 3: return "Out";
        case 4: return "OutLeadIn";
        case 5: return "Queued";
        case 6: return "GetUp";
        case 7: return "Down";
        case 8: return "WaitForTaskQueue";
        default: return "?";
        }
    }

    const char* LifeStateName(int l) {
        switch (l) {
        case 9: return "undocumented-9";
        case 0: return "Alive";
        case 1: return "Dying";
        case 2: return "Dead";
        case 3: return "Unconscious";
        case 4: return "Reanimate";
        case 5: return "Recycle";
        case 6: return "Restrained";
        case 7: return "EssentialDown";
        case 8: return "Bleedout";
        default: return "?";
        }
    }
    // RE::SIT_SLEEP_STATE (ActorState.h)
    const char* SitSleepName(int s) {
        switch (s) {
        case 0: return "Normal";
        case 1: return "WantToSit";
        case 2: return "WaitingForSitAnim";
        case 3: return "IsSitting/RidingMount";
        case 4: return "WantToStand";
        case 5: return "WantToSleep";
        case 6: return "WaitingForSleepAnim";
        case 7: return "IsSleeping";
        case 8: return "WantToWake";
        default: return "?";
        }
    }
    // RE::hkpCharacterStateType (hkpCharacterState.h; 5 = kUserState0 = Swimming)
    const char* CharStateName(int s) {
        switch (s) {
        case 0: return "OnGround";
        case 1: return "Jumping";
        case 2: return "InAir";
        case 3: return "Climbing";
        case 4: return "Flying";
        case 5: return "Swimming";
        default: return "UserState";
        }
    }
    // RE::hkpSurfaceInfo::SupportedState (hkpCharacterControl.h)
    const char* SupportedName(std::uint32_t s) {
        switch (s) {
        case 0: return "Unsupported";
        case 1: return "Sliding";
        case 2: return "Supported";
        default: return "?";
        }
    }
}

namespace Probe {

    void DumpActorState(RE::Actor* actor)
    {
        if (!actor) {
            logger::info("PROBE: no actor selected");
            return;
        }
        const std::uint32_t id = actor->GetFormID();
        auto* base = actor->GetActorBase();
        const char* nm = (base && base->GetFullName()) ? base->GetFullName() : "<unnamed>";

        logger::info("================ PROBE {:08X} \"{}\" ================", id, nm);

        // ── actor scale + LOADED constraint pivots, BOTH stored copies (2026-07-09:
        // the bake-mapping diagnosis — run with pivAutoSeat 0 BEFORE any statue so
        // these are the raw NIF-loaded values, not healed ones) ──
        logger::info("PROBE {:08X} GetScale={:.4f} refScale={}", id, actor->GetScale(),
                     actor->GetReferenceRuntimeData().refScale);
        {
            static constexpr const char* kJN[11] = { "wrist", "elbow", "shoulder", "spine0", "spine1",
                                                     "spine2", "neck", "head", "hipR", "kneeR", "ankleR" };
            for (int j = 0; j < 11; ++j) {
                float c[3]{}, o[3]{};
                const bool okC = ObjectHold::PivReadJointLocal(actor, j, true, c);
                const bool okO = ObjectHold::PivReadJointLocal(actor, j, false, o);
                if (okC || okO)
                    logger::info("PROBE PIVOT {:08X} {:<8} child=[{:.4f} {:.4f} {:.4f}]{} other=[{:.4f} {:.4f} {:.4f}]{} (game u)",
                                 id, kJN[j], c[0], c[1], c[2], okC ? "" : "!",
                                 o[0], o[1], o[2], okO ? "" : "!");
                else
                    logger::info("PROBE PIVOT {:08X} {:<8} unreadable (no constraint found)", id, kJN[j]);
            }
        }

        // ── Actor-level states ───────────────────────────────────────────────
        const int knock = static_cast<int>(actor->GetKnockState());
        const int life  = static_cast<int>(actor->GetLifeState());
        const int sit   = static_cast<int>(actor->GetSitSleepState());
        logger::info("PROBE {:08X} states: IsInRagdollState={} knock={}({}) life={}({}) sitSleep={}({}) killMove={}",
                     id, actor->IsInRagdollState(),
                     knock, KnockStateName(knock), life, LifeStateName(life), sit, SitSleepName(sit),
                     actor->IsInKillMove());

        // bAnimationDriven graph bool (ok=false means the variable is absent on this graph)
        {
            bool animDriven = false;
            const bool ok = actor->GetGraphVariableBool(RE::BSFixedString("bAnimationDriven"), animDriven);
            logger::info("PROBE {:08X} graph: bAnimationDriven={} (read {})", id, animDriven, ok ? "OK" : "FAILED/absent");
        }

        {
            const auto& rt   = actor->GetActorRuntimeData();
            const std::uint32_t bf = rt.boolFlags.underlying();
            const std::uint32_t bb = rt.boolBits.underlying();
            const char* pkgName = "";
            std::uint32_t pkgId = 0;
            if (auto* pkg = actor->GetCurrentPackage()) {
                pkgId = pkg->GetFormID();
                if (auto* n = pkg->GetFormEditorID()) pkgName = n;
            }

            logger::info("PROBE {:08X} hold: kMovementBlocked(bit27, NOT SetDontMove)={} paralyzed={} | bleedout: "
                         "noRecovery={} inBleedoutAnim={} | killMove={} attackDisabled={} castDisabled={} "
                         "| IsMoving={} | boolFlags=0x{:08X} boolBits=0x{:08X}",
                         id,
                         (bf >> 27) & 1,
                         (bb >> 31) & 1,
                         (bf >> 5)  & 1,
                         (bf >> 6)  & 1,
                         (bf >> 14) & 1,
                         (bf >> 20) & 1,
                         (bf >> 21) & 1,
                         actor->IsMoving() ? 1 : 0,
                         bf, bb);
            logger::info("PROBE {:08X} package: {:08X} '{}'  (an FF-prefixed, unnamed package is a runtime hold "
                         "package from a captive/pose mod; DefaultMasterPackage 0003EAB9 is normal sandbox AI)",
                         id, pkgId, pkgName);

            bool hDm = false, hRs = false; float hS = 0.f;
            if (HoldGuard::Pending(id, hDm, hRs, hS))
                logger::info("PROBE {:08X} HOLD: DEFERRED {}{}{} for {:.1f}s — a captive/pose mod asked to pin her while she "
                             "was down/airborne; it lands the frame she is standing and grounded",
                             id, hDm ? "SetDontMove(true)" : "", (hDm && hRs) ? " + " : "", hRs ? "SetRestrained(true)" : "", hS);
            else
                logger::info("PROBE {:08X} HOLD: nothing deferred (any SetDontMove/SetRestrained on her has passed through to the game)", id);

            {

                const bool  cov = Restraint::Covers(actor) && !GrabDiag::IsWerewolfActor(actor);
                const bool  on  = ObjectHold::HoldGuardOn();
                const float gm  = ObjectHold::HoldGuardMode();

                const char* what = !cov ? "passes through to the engine untouched (not covered)"
                                 : !on  ? "reaches the game — the SetDontMove guard is OFF (holdGuard 0, or PPB.ini "
                                          "bSetDontMoveGuard=0 and no consumer required it); SetRestrained and every "
                                          "release are still announced"
                                 : gm >= 3.f ? "SetDontMove is REFUSED and announced; SetRestrained is APPLIED by the game "
                                               "and announced"
                                             : "SetDontMove is deferred/dropped while she is down (legacy holdGuard 1-2); "
                                               "SetRestrained is applied and announced";
                logger::info("PROBE {:08X} RESTRAINT GUARD: {} — for her, {}. "
                             "STAND and the Havok Bind are VRCD's (it listens for PPB_RestraintIntercept and "
                             "PPB_RestraintRelease); PPB never holds anyone.",
                             id, cov ? "COVERS her" : "does NOT cover her",
                             !cov ? std::string("a SetDontMove/SetRestrained ") + what : std::string(what));
            }
        }

        logger::info("PROBE {:08X} push: PPB driving={} (YES = PPB holds planner-direct-control and the "
                     "engine's motion/animation-driven arbitration is being SKIPPED for her)",
                     id, PushStep::IsDrivingActor(id) ? "YES" : "no");

        // Occupied furniture
        {
            auto handle = actor->GetOccupiedFurniture();
            std::uint32_t furnId = 0;
            const char* furnName = "";
            if (auto furn = handle.get()) {
                furnId = furn->GetFormID();
                furnName = furn->GetName() ? furn->GetName() : "";
            }
            logger::info("PROBE {:08X} furniture: occupied={:08X} \"{}\"", id, furnId, furnName);
        }

        // ── charController ground/support state ──────────────────────────────
        if (auto* cc = actor->GetCharController()) {
            const int state = static_cast<int>(cc->context.currentState);
            const auto sup = cc->surfaceInfo.supportedState.underlying();
            alignas(16) float sn[4];
            _mm_store_ps(sn, cc->surfaceInfo.surfaceNormal.quad);
            logger::info("PROBE {:08X} charCtrl: state={}({}) supported={}({}) surfNormal=[{:.2f} {:.2f} {:.2f}] "
                         "surfDynamic={} fallStartH={:.1f} fallTime={:.2f} supportBody={} flags=0x{:08X}",
                         id, state, CharStateName(state), sup, SupportedName(sup),
                         sn[0], sn[1], sn[2],
                         cc->surfaceInfo.surfaceIsDynamic,
                         cc->fallStartHeight, cc->fallTime,
                         cc->supportBody.get() ? "SET" : "null",
                         cc->flags.underlying());
        } else {
            logger::info("PROBE {:08X} charCtrl: NONE", id);
        }

        if (auto* cc = actor->GetCharController()) {
            const std::uint32_t fl = cc->flags.underlying();
            alignas(16) float up[4], rc[4], cp[4];
            _mm_store_ps(up, cc->up.quad);
            _mm_store_ps(rc, cc->rotCenter.quad);
            RE::hkVector4 hp{};
            cc->GetPosition(hp, false);
            _mm_store_ps(cp, hp.quad);
            const float upTiltDeg = std::acos(std::clamp(up[2], -1.f, 1.f)) * 57.29578f;
            logger::info("PROBE {:08X} charCtrl2: pitch={:.4f} roll={:.4f} rad ({:.1f}/{:.1f} deg) up=[{:.3f} {:.3f} {:.3f}] "
                         "(tilt from world-up {:.1f} deg) pitchTimer={:.2f} doOrientUpdate(31F)={} gravity={:.2f} "
                         "inHavokWorld={} ccPos=[{:.1f} {:.1f} {:.1f}]u rotCenter=[{:.2f} {:.2f} {:.2f}]u",
                         id, cc->pitchAngle, cc->rollAngle, cc->pitchAngle * 57.29578f, cc->rollAngle * 57.29578f,
                         up[0], up[1], up[2], upTiltDeg, cc->calculatePitchTimer, cc->unk31F, cc->gravity,
                         cc->GetHavokWorld() ? "YES" : "NO(null)",
                         cp[0] * kHavokToSkyrim, cp[1] * kHavokToSkyrim, cp[2] * kHavokToSkyrim,
                         rc[0] * kHavokToSkyrim, rc[1] * kHavokToSkyrim, rc[2] * kHavokToSkyrim);
            logger::info("PROBE {:08X} charCtrl2 flags=0x{:08X}: followRagdoll={} noSim={} notPushable={} "
                         "noGravityOnGround={} support={} canPitch={} canRoll={} farAway={} noCharCollisions={} chaseBip={}",
                         id, fl, (fl >> 12) & 1, (fl >> 17) & 1, (fl >> 14) & 1, (fl >> 1) & 1, (fl >> 8) & 1,
                         (fl >> 25) & 1, (fl >> 26) & 1, (fl >> 18) & 1, (fl >> 27) & 1, (fl >> 11) & 1);
        }

        {
            const auto ang = actor->GetAngle();
            const auto pos = actor->GetPosition();
            float rootTiltDeg = -1.f, rootZ = 0.f;
            bool haveRoot = false;
            if (auto* root = actor->Get3D()) {
                haveRoot = true;

                const float uz = root->world.rotate.entry[2][2];
                rootTiltDeg = std::acos(std::clamp(uz, -1.f, 1.f)) * 57.29578f;
                rootZ = root->world.translate.z;
            }
            const float paralysis = static_cast<RE::ActorValueOwner*>(actor)->GetActorValue(RE::ActorValue::kParalysis);
            logger::info("PROBE {:08X} ref: pos=[{:.1f} {:.1f} {:.1f}] angle=[{:.3f} {:.3f} {:.3f}] rad | root3D {} z={:.1f} "
                         "tilt-from-world-up={:.1f} deg | AI={} paralysis={:.1f}",
                         id, pos.x, pos.y, pos.z, ang.x, ang.y, ang.z,
                         haveRoot ? "present" : "MISSING", rootZ, rootTiltDeg,
                         actor->IsAIEnabled(), paralysis);
        }

        // ── Heel / statue context (the floating bug is heel-fix-adjacent) ────
        {
            float heelZ = 0.f;
            bool haveNode = false;
            if (auto* root = actor->Get3D()) {
                if (auto* npcNode = root->GetObjectByName("NPC")) {
                    heelZ = npcNode->local.translate.z;   // the RaceMenu heel offset lives HERE
                    haveNode = true;
                }
            }
            logger::info("PROBE {:08X} heel: NPC-node z={:.2f}u{} heelFixEnabled={} statue={}",
                         id, heelZ, haveNode ? "" : " (node MISSING)",
                         ObjectHold::HeelFixEnabled(), ArmIK::IsStatueFlagged(id));
        }

        // ── Per-ragdoll-body dump (12 R/center + 6 L twins) ──────────────────
        static constexpr const char* kProbeNodes[18] = {
            "NPC R Hand [RHnd]", "NPC R Forearm [RLar]", "NPC R UpperArm [RUar]", "NPC Head [Head]",
            "NPC Spine [Spn0]", "NPC Spine1 [Spn1]", "NPC Spine2 [Spn2]", "NPC Neck [Neck]",
            "NPC R Thigh [RThg]", "NPC R Calf [RClf]", "NPC R Foot [Rft ]", "NPC COM [COM ]",
            "NPC L Hand [LHnd]", "NPC L Forearm [LLar]", "NPC L UpperArm [LUar]",
            "NPC L Thigh [LThg]", "NPC L Calf [LClf]", "NPC L Foot [Lft ]",
        };
        auto* root = actor->Get3D();
        if (!root) {
            logger::info("PROBE {:08X} bodies: no 3D loaded", id);
            logger::info("================ PROBE {:08X} end ================", id);
            return;
        }
        int found = 0;
        for (const char* node : kProbeNodes) {
            auto* obj = root->GetObjectByName(RE::BSFixedString(node));
            if (!obj) { logger::info("PROBE {:08X} body '{}': node MISSING", id, node); continue; }
            auto* colObj = obj->collisionObject.get();
            auto* body = colObj ? static_cast<RE::bhkCollisionObject*>(colObj)->GetRigidBody() : nullptr;
            auto* hkp  = body ? body->GetRigidBody() : nullptr;
            if (!hkp) { logger::info("PROBE {:08X} body '{}': no rigid body", id, node); continue; }
            ++found;
            const int mt = static_cast<int>(hkp->motion.type.get());
            alignas(16) float pos[4], lv[4];
            _mm_store_ps(pos, hkp->motion.motionState.transform.translation.quad);
            _mm_store_ps(lv, hkp->motion.linearVelocity.quad);
            const float px = pos[0] * kHavokToSkyrim, py = pos[1] * kHavokToSkyrim, pz = pos[2] * kHavokToSkyrim;
            const float vx = lv[0] * kHavokToSkyrim, vy = lv[1] * kHavokToSkyrim, vz = lv[2] * kHavokToSkyrim;
            const float spd = std::sqrt(vx*vx + vy*vy + vz*vz);
            logger::info("PROBE {:08X} body '{}': motion={}({}) vel=[{:.1f} {:.1f} {:.1f}] |v|={:.1f}u/s pos=[{:.1f} {:.1f} {:.1f}] worldZ={:.1f}",
                         id, node, mt, MotionTypeName(mt), vx, vy, vz, spd, px, py, pz, pz);
        }
        logger::info("PROBE {:08X} bodies: {}/18 with rigid bodies", id, found);
        logger::info("================ PROBE {:08X} end ================", id);
    }

    std::string ScanControllerText(RE::Actor* actor)
    {
        auto* cc = actor ? actor->GetCharController() : nullptr;
        if (!cc) return "charCtrl: NONE";
        const int  state = static_cast<int>(cc->context.currentState);
        const auto sup   = cc->surfaceInfo.supportedState.underlying();
        alignas(16) float sn[4], up[4], cp[4];
        _mm_store_ps(sn, cc->surfaceInfo.surfaceNormal.quad);
        _mm_store_ps(up, cc->up.quad);
        RE::hkVector4 hp{};
        cc->GetPosition(hp, false);
        _mm_store_ps(cp, hp.quad);
        const std::uint32_t fl        = cc->flags.underlying();
        const float         upTiltDeg = std::acos(std::clamp(up[2], -1.f, 1.f)) * 57.29578f;
        return fmt::format("charCtrl state={}({}) supported={}({}) surfNormal=[{:.2f} {:.2f} {:.2f}] surfDynamic={} fallStartH={:.1f} fallTime={:.2f} supportBody={} | "
                           "charCtrl2 pitch={:.1f} roll={:.1f} deg up=[{:.3f} {:.3f} {:.3f}] (tilt from world-up {:.1f} deg) pitchTimer={:.2f} doOrientUpdate(31F)={} "
                           "gravity={:.2f} inHavokWorld={} ccPos=[{:.1f} {:.1f} {:.1f}]u | flags=0x{:08X}: followRagdoll={} noSim={} notPushable={} noGravityOnGround={} "
                           "support={} canPitch={} canRoll={} farAway={} noCharCollisions={} chaseBip={}",
                           state, CharStateName(state), sup, SupportedName(sup), sn[0], sn[1], sn[2], cc->surfaceInfo.surfaceIsDynamic, cc->fallStartHeight,
                           cc->fallTime, cc->supportBody.get() ? "SET" : "null", cc->pitchAngle * 57.29578f, cc->rollAngle * 57.29578f, up[0], up[1], up[2],
                           upTiltDeg, cc->calculatePitchTimer, cc->unk31F, cc->gravity, cc->GetHavokWorld() ? "YES" : "NO(null)", cp[0] * kHavokToSkyrim,
                           cp[1] * kHavokToSkyrim, cp[2] * kHavokToSkyrim, fl, (fl >> 12) & 1, (fl >> 17) & 1, (fl >> 14) & 1, (fl >> 1) & 1, (fl >> 8) & 1,
                           (fl >> 25) & 1, (fl >> 26) & 1, (fl >> 18) & 1, (fl >> 27) & 1, (fl >> 11) & 1);
    }
    std::string ScanActorText(RE::Actor* actor)
    {
        if (!actor) return "no actor";
        const std::uint32_t id    = actor->GetFormID();
        const int           knock = static_cast<int>(actor->GetKnockState());
        const int           life  = static_cast<int>(actor->GetLifeState());
        const int           sit   = static_cast<int>(actor->GetSitSleepState());
        bool                animDriven = false;
        const bool          adOk       = actor->GetGraphVariableBool(RE::BSFixedString("bAnimationDriven"), animDriven);
        std::uint32_t       pkgId      = 0;
        const char*         pkgName    = "";
        if (auto* pkg = actor->GetCurrentPackage()) {
            pkgId = pkg->GetFormID();
            if (auto* n = pkg->GetFormEditorID()) pkgName = n;
        }
        std::uint32_t furnId   = 0;
        const char*   furnName = "";
        auto          handle   = actor->GetOccupiedFurniture();
        if (auto furn = handle.get()) {
            furnId   = furn->GetFormID();
            furnName = furn->GetName() ? furn->GetName() : "";
        }
        auto*      st  = actor->AsActorState();
        bool       hDm = false, hRs = false;
        float      hS  = 0.f;
        const bool hg  = HoldGuard::Pending(id, hDm, hRs, hS);
        return fmt::format("sit={}({}) knock={}({}) life={}({}) IsInRagdollState={} killMove={} AI={} swimming={} bAnimationDriven={} (read {}) | package {:08X} '{}' | "
                           "furniture {:08X} '{}' | HIGGS holds her: {} | HoldGuard: {} | PPB push driving: {}",
                           sit, SitSleepName(sit), knock, KnockStateName(knock), life, LifeStateName(life), actor->IsInRagdollState(), actor->IsInKillMove(),
                           actor->IsAIEnabled(), st && st->IsSwimming(), animDriven, adOk ? "OK" : "FAILED/absent", pkgId, pkgName, furnId, furnName,
                           Interop::IsActorGrabbedByPlayer(actor) ? "YES" : "no",
                           hg ? fmt::format("DEFERRED {}{}{} for {:.1f} s", hDm ? "SetDontMove(true)" : "", (hDm && hRs) ? " + " : "", hRs ? "SetRestrained(true)" : "", hS)
                              : std::string("nothing deferred"),
                           PushStep::IsDrivingActor(id) ? "YES" : "no");
    }
}
