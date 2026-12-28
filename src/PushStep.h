// PushStep.h - push, shove, trip and leg sweep (declarations)
#pragma once

namespace PushStep {
    // Per-frame detection tick. Called from PerfSys's frame lambda AFTER PpbApi::OnFrame.
    // Inert unless the `pushStep` knob is non-zero.
    void OnFrame();

    // Called from the 0x5E0885 chain hook (Hooks.cpp): the engine's per-actor motion-vs-
    // animation re-evaluation. Returns true when PushWalk drove this actor — the chained
    // original (and PLANCK's hook) must then be skipped for this call, exactly as PLANCK
    // skips the original for its grabbed actors.
    bool OnMotionDrivenCheck(RE::Actor* actor);

    // v7: is PushWalk driving this actor RIGHT NOW? Consumed by Hooks' movement-params
    // override (the PLANCK OverwriteMovementParameters replica) to scope the substitution.
    bool IsDrivingActor(std::uint32_t actorFormId);

    bool LastReaction(std::uint32_t actorFormId, int wand, std::uint64_t& a_atMs, int& a_kind);

    std::uint32_t IdleBreakEpoch(std::uint32_t actorFormId);
    std::uint32_t IdleBreakEndEpoch(std::uint32_t actorFormId);

    std::uint32_t StumbleEpoch(std::uint32_t actorFormId);

    // ★ v29d EQUIP SETTLE (user 2026-09-11: "An equip event prevent ragdoll or stumble"). An equip changes her
    // GEOMETRY — high heels raise both feet ~8 u — and the lift/push sensors would read that as her leaving the
    // floor or being shoved. For pushStepEquipSettleS after one, no lift, stagger, ragdoll or walk may fire; at
    // the END of that window her current height becomes the new floor, for the feet AND every sensed trunk node.
    // Call it from every equip and every removal PPB itself performs.
    void NoteEquipEvent(std::uint32_t actorFormId);

    // v11.1b: kPreLoadGame teardown — drop the engine hand-travel anchors (FormID-keyed; the review's major finding).
    void ClearOnLoad();
}
