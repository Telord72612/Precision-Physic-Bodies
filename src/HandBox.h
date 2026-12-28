// HandBox.h - the player's finger boxes, palm, head box and simple shaft (declarations)
#pragma once
#include <cstdint>

namespace RE { class Actor; }

// ============================================================================
//  HandBox — PLAYER HAND 4-BOX COLLIDER v2 ("the 4 rectangles", 2026-07-09).
//  Track A: live SHRINK-ONLY dial of HIGGS's 10x3x18cm palm slab (per-frame
//  idempotent halfExtents write, clamped to the first-seen baseline).
//  Track B: 4 keyframed follower boxes per hand riding the player's finger
//  bones (2 index segments + one wide 3-finger slab + a fingertip plate, NO
//  thumb), pushed with applyHardKeyFrame so PLANCK's dynamic NPC flesh
//  genuinely yields to a finger-width contact instead of the whole-hand shove.
//  Built from ppb-scratch/spec2_handbox.md AS AMENDED BY review2_handbox.md
//  (N1 substep gate, N4/N5 bit-14 delay+inherit, N6 authoritative world, ...).
//  Inert until handBoxEnable AND handBoxArm (double gate, review N9); the slab
//  dial is inert while all three higgsSlab* knobs are -1.
//
//  Honest framing (spec preamble): these boxes PUSH flesh only — no HIGGS
//  haptics/sound, no PLANCK hit/damage/aggro, zero CBPC response (all three
//  are pointer-identity-gated on HIGGS's own bodies). Attribution comes later
//  via CBPC fingertip nodes, not via Havok. NPCs outside PLANCK's active-
//  ragdoll set have keyframed biped bodies -> zero response (parity with the
//  stock palm slab today).
//
//  Header exposes only void*/POD (the Markers.h discipline) — the .cpp is a
//  Havok-SDK TU (CMake scopes the SDK include path to it).
// ============================================================================
namespace HandBox {

    // Called from Hooks::StepChainHook with the EXACT float hkpWorld::stepDeltaTime is about to
    // integrate. PPB has always received this value at that seam and discarded it; the jitter
    // diagnostic needs it to compute the real keyframe gain (dtStep x our invDt). Cheap relaxed
    // atomic store, safe unconditionally on the physics thread — no allocation, no float math.
    void NotePhysicsStepDt(float dt);

    // Scene suspension (2026-08-03). Set true while an OStim/SexLab scene is running: the hand
    // rigs are destroyed for the duration via the SAME path handBoxEnable 0 uses, so no new code
    // path is introduced. Restored automatically on scene end.
    void SetSceneSuspended(bool on);
    void MarkSessionReloaded();   // AUTO userData-null: flips on after the first save/game load
    bool IsSceneSuspended();

    // Register the HIGGS PrePhysicsStep callback (vfunc 21). Idempotent; called
    // from PerfSys::RegisterHiggs (the kPostPostLoad + kDataLoaded handshake
    // site). ALL body create/destroy/keyframe work runs inside that callback —
    // the tuning poll just flips floats (review N14).
    void RegisterHiggs();

    // Frame boundary (HIGGS PostVrikPostHiggs, via PerfSys's lambda): advance the
    // frame counter + flush deferred telemetry. 2026-07-10 LAG FIX: the finger-bone
    // snapshot itself (and its frame-dt capture) is taken inside the FIRST
    // PrePhysicsStep fire of each frame — fresh hand pose at the step boundary; the
    // old PostVrikPostHiggs snapshot trailed the hand by a frame whenever that
    // callback landed after the step. The consumer still keyframes each box exactly
    // ONCE per frame with invDt = 1/frame-dt at snapshot time — never per physics
    // substep (review N1).
    void OnFrame();

    // 0=Continue 1=Collide 2=Ignore; pure bit math, physics-thread-safe
    // (relaxed atomics only). Spliced into PerfSys::FilterCB after NpcFinger's
    // decision. Belt only: Ignores box-vs-HIGGS-own-body pairs even if the
    // sub-layer adjacency rule was misread; the payoff pair (box vs NPC biped)
    // falls through to the vanilla table's layer-56 row.
    int  FilterDecision(std::uint32_t infoA, std::uint32_t infoB);

    // kPreLoadGame: remove bodies via the freshly-resolved live world (the
    // stored bhkWorld* is COMPARE-ONLY), then drop ALL pointers — bodies,
    // cached world, HIGGS slab baselines (HIGGS rebuilds its bodies on load).
    void ClearOnLoad();

    // ReTouch (2026-07-24, upgraded 07-25): TipWorldU returns the box's TIP — center extended
    // half-length down the bone axis — i.e. the actual fingertip for the index box. 0=R 1=L,
    // box 0..3. False when the rig is not live — caller falls back to the finger node.
    bool TipWorldU(int hand, int box, float outU[3]);
    // World CENTER of any box — the per-box identity that makes FINGER/PALM/FIST source
    // classification possible (each box is our own object; we always know which is which).
    bool BoxCenterWorldU(int hand, int box, float outU[3]);

    bool BoxFrameU(int hand, int box, float cU[3], float R[9], float halfU[3]);

    struct FingerChains { float p[4][3][3]{}; float R[4][9]{}; float scale{ 1.f }; bool female{ false }; };
    bool FingerChainsU(int hand, FingerChains& o);

    bool ThumbSegmentWorldU(int hand, float aOutU[3], float tipOutU[3]);
    // 2026-09-07 (report 33 §8.3): which hand owns this hkpRigidBody — 0 R, 1 L, -1 not one of the
    // 8 finger boxes (the head box, the wand, anything else on our sub-layer). The engine-contact
    // stamp carries the player body's pointer; a part-4 body that is not a hand box gets NO hand and
    // is dropped — fail closed. Main thread only (reads the rig tables).
    int  HandOfBody(const void* hkpBody);
    // v11.1b: the finger boxes' live sub-layer PART (handBoxSubLayer, sanitized) — one relaxed integer load, safe from
    // the collision thread. Diag's contact stamp compares against this instead of a literal 4.
    std::uint32_t BoxPartLive();

    std::uint32_t PlayerGroupLive();

    std::uint32_t WandWordLive();

    int PlayerBoxBodies(void** a_out, int a_max, RE::Actor* a_for = nullptr);

    bool HandAway(int hand);
    bool HiggsAway(int hand);
    bool WandWorldU(int hand, float o[3]);

    struct HandRealRead { bool wandOk = false; float handWandU = -1.f; };
    bool HandReal(int hand, HandRealRead* o = nullptr);
    bool HandRealGateOn();
    bool HandLost(int hand);
    bool HandUntrusted(int hand);

    std::uint32_t AwayMaskLive();
    constexpr std::uint32_t kAwayBoxR = 1u, kAwayBoxL = 2u, kAwayHiggsR = 4u, kAwayHiggsL = 8u;

    void NoteAwayDrop(int hand, int kind);

    bool AwayNumbers(int hand, float* awayU, float* higgsWandU);

    int  WandProbeSegments(float aOutU[2][3], float bOutU[2][3], float* rOutU);

    // ── PLAYER HEAD BOX geometry (2026-09-03) ───────────────────────────────────────────
    // One keyframed box riding the VRIK-posed 3rd-person "NPC Head [Head]" node. It CANNOT be
    // stopped by anything (keyframed = infinite mass, position 100% commanded) and it never
    // meets a character controller (layer 56 excludes CharController 30) — what it does is PUSH
    // her PLANCK-driven dynamic ragdoll bodies, so she yields instead of the player clipping
    // into her. Published to the touch scan as a SEGMENT + RADIUS along the box's local +Y
    // (back-of-skull -> face), exactly the geometry the body occupies. Returns false when no
    // head box exists right now — gated on the BODY, not merely on the snapshot resolving.
    bool HeadProbeSegment(float aOutU[3], float bOutU[3], float* rOutU);
    // ★ MOUTH (2026-09-06): a short horizontal segment on the head box's FRONT face, mouthProbeOffZU
    // below eye level, mouthProbeOutU proud. Sensing only — the head box is the collider. false when
    // no head box exists or the knob is off.
    bool MouthProbeSegment(float aOutU[3], float bOutU[3], float* rOutU);
    // ★ KISS DIAGNOSTIC (2026-09-12): this frame's forward.z of both headset nodes and whether the
    // mouth probe actually posed on the full-rotation one. Main thread; reads the last snapshot.
    bool HeadForwardZ(float* uprightFwdZ, float* fullFwdZ, bool* posedOnFull);

    int PlayerViewFlat(float posU[3], float fwd[2]);
}
