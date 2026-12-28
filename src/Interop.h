// Interop.h - HIGGS, VRIK, PLANCK and RaceMenu interfaces (declarations)
#pragma once
#include "VrikInterface.h"

namespace RE { class Actor; }
namespace Higgs { struct IHiggsInterface001; }
namespace SKEE { class IBodyMorphInterface; }   // fwd-decl (like Higgs::IHiggsInterface001) — full def in SKEE.h

// ── BODY SCALE regions (2026-07-14) ─────────────────────────────────────────
// The body-shape regions the Body-Scale system sizes capsule groups to. 0..6 are
// OBody/SKEE MORPH regions (read via Interop::GetRegionMorph); kHead (7) is a MESH
// measure (CapFix owns it) — listed here only so the shared cache is sized to cover it.
namespace BodyScale {
    enum Region : int {
        kChest = 0, kBreasts, kBelly, kWaist, kButt, kThighs, kUpperArms,  // 0..6 morph regions
        kHead,                                                             // 7   mesh-measured
        kRegionCount
    };
    static constexpr int kMorphRegionCount = 7;   // regions 0..6 are morph-driven
}

// Minimal HIGGS interop (ported from AIHands 2026-07-07) for the PivFix grab
// gate: acquire the HIGGS interface via the SKSE messaging handshake, then
// POLL IsHoldingObject/GetGrabbedObject per driven actor (the proven pattern —
// AIHands' callback-based flag was dead code; polling is what shipped).
namespace Interop {
    void AcquireHiggs();                        // idempotent; call at kPostPostLoad + kDataLoaded
    bool HasHiggs();
    Higgs::IHiggsInterface001* GetHiggs();      // nullptr until acquired
    // Sets HIGGS's SelectedCloseFingerAnimMaxHandSpeed to -1 through HIGGS's own settings API
    // so the hand stays OPEN near grabbables and PPB's finger colliders can actually poke.
    // Idempotent; knob higgsPokeFix. Call at kDataLoaded AND after every game load (HIGGS
    // re-reads its ini on a settings reload). whenTag only labels the one-time log line.
    void ApplyHiggsPokeFix(const char* whenTag);

    void HiggsMinPhysFpsTick();
    void HiggsMinPhysFpsOnLoad();

    bool HiggsMinPhysRateInForce(double& a_out);

    // TRUE while either player hand HIGGS-holds this actor (a grabbed NPC limb reports the NPC
    // refr through GetGrabbedObject — HIGGS State::HeldBody covers held bodies). Two virtual
    // calls per hand — negligible at the 1 Hz PivFix cadence. false when HIGGS is absent.
    bool IsActorGrabbedByPlayer(RE::Actor* actor);

    void HiggsGrabNodeTick();

    // ── SKEE (RaceMenu VR) body-morph interface (2026-07-14, Body-Scale) ─────────────────────
    // Acquired via the SAME idempotent SKSE messaging handshake as HIGGS (OBody-NG precedent);
    // call at kPostPostLoad + kDataLoaded. GetRegionMorph returns the net SIGNED morph deviation
    // for a BodyScale::Region (0..6): sum(additive keys) - sum(antonym keys), 0 = at the zero-
    // slider capsule base. 0.0f whenever SKEE is absent or the actor has no morphs yet (skip).
    void AcquireSkee();
    // VRIK finger-pose handshake (touch API, 2026-07-30): getFingerPos is the live
    // controller-driven hand pose the FIST/PALM/FINGER classifier needs. Idempotent;
    // call at kPostPostLoad + kDataLoaded like the others.
    void AcquireVrik();
    Vrik::IVrikInterface001* GetVrik();         // nullptr until acquired
    bool HasSkee();
    SKEE::IBodyMorphInterface* GetSkee();
    bool  SkeeHasMorphs(RE::Actor* actor);          // true once the actor's OBody/skin morphs are applied
    float GetRegionMorph(RE::Actor* actor, int region);   // region = BodyScale::Region 0..6
    int   CollectUnmappedObodyMorphs(RE::Actor* actor, char* out, std::size_t outSz);

    std::uint64_t MorphSignature(RE::Actor* actor);
}

namespace PhysSteps {
    void          Tick();

    int           FrameMode();
    int           Private(float a_dt);

    void          NoteStep(float a_dt);
    void          NotePrivate(int a_steps);
    void          NoteLoad();
    std::uint32_t EngineCap();

    void          AfterTimer();

    void          C3Installed(bool a_ok, const char* a_why);
    struct Totals {
        std::uint32_t frames = 0, b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0;
        std::uint32_t c3Set3 = 0, c3Set2 = 0, c3Flips = 0, c3Match = 0, c3Frames = 0;
        std::uint32_t priv2 = 0, priv3 = 0, privOther = 0, privNone = 0;
        std::uint64_t c3Foreign = 0;
    };
    Totals        GetTotals();
}
