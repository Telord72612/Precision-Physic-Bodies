// PivFix.h - joint positions: the XP32 joints, the shoulder that follows the clavicle, the size check (declarations)
#pragma once
#include <cstdint>

namespace ObjectHold {

    // PIV FIX (live joint-pivot re-seat, R side): pivWrist*/pivElbow*/pivShoulder* knobs = the pivot's
    // ABSOLUTE child-bone-frame position (skyrim u). Writes BOTH stored constraint transforms in lock-step.
    // The partner side is computed from the RUNTIME BIND relation (referencePose math, pose-independent —
    // the 07-04 fix for the self-consistent contamination trap), supplied per joint by the hook pipeline:
    struct PivBindRel {
        bool  valid = false;
        float R[9];    // child-bone -> other-bone bind rotation (row-major)
        float t[3];    // child-bone origin in other-bone frame at bind (skyrim u)
    };
    void PivFixApply(RE::Actor* actor, const PivBindRel rel[11], bool isStatue);

    void PivFollowShoulder(RE::Actor* actor, bool left, const char* armParentNode, const float refR[9], const float refT[3],
                           const float* aR9 = nullptr, const float* aT3 = nullptr);

    struct PivFollowKit {
        int                   mode{ 0 };
        bool                  firstOfFrame{ true };
        const RE::NiAVObject* s2Node{ nullptr };
        const float*          s2R9{ nullptr };
        const float*          s2T3{ nullptr };
        const char*           s2Why{ nullptr };
        bool                  receipt{ false };
        std::uint32_t         id{ 0 };
        const char*           name{ nullptr };

        float*                wroteOut{ nullptr };
    };

    bool PivFollowShoulderKit(RE::Actor* actor, bool left, const char* armParentNode, const float refR[9], const float refT[3],
                              const float* aR9, const float* aT3, const PivFollowKit& kit);

    bool PivShoulderAnchorIO(RE::Actor* actor, bool left, float a_io[3], bool a_write);
    // Read a joint's stored pivot translation (game units) in the CHILD body's frame (childSide=true)
    // or the partner body's frame (false). The capsule auto-fit derives limb capsule endpoints from
    // these: a bone's capsule runs joint-ball to joint-ball, both known once the joints are seated.
    bool PivReadJointLocal(RE::Actor* actor, int joint, bool childSide, float outU[3]);
    // JOINT TRACK (2026-07-10, console `jtrack`): READ-ONLY audit of every ragdoll joint — the world
    // gap between where each Havok constraint pivot actually sits and where its XP32 bone node is, for
    // all 17 joints (left side included, same tables as PivDescaleApply). Writes NOTHING to any
    // constraint (no heal, no descale, nothing armed) — pure measurement that settles the actor-scale
    // pivot-drift question. Dumps one line per joint + a scale-law summary to PPB.log.
    void PivJointTrackDump(RE::Actor* actor);
    bool PivHeadGapZ(RE::Actor* actor, float& outZ);

    bool ActorRagdollAttached(RE::Actor* actor, bool a_legacyFurn = false);

    void PivJointCensus(void* const* a_bodies, int a_n, int& a_own, int& a_outside);
    float PivArcTrueScaleOf(RE::Actor* actor);

    bool PivSpineWatchHavokArc(RE::Actor* actor, float& a_havokArc);
    int  PivReScalePhaseOf(std::uint32_t a_id);

    void PivJointTrackTick(RE::Actor* actor);
    // A body wrapper's Havok position in SKYRIM units (the 3-point heel tracker's ragdoll read).
    bool BodyPosU(void* wrapper, float out[3]);
    // kPreLoadGame teardown: drop the per-actor pivot state map (sticky auto-seat targets included) —
    // the Havok world is rebuilt across a load, so every constraint pointer in it would dangle.
    void PivFixClearAll();

    // PIVOT DESCALE (2026-07-09): the engine multiplies NIF constraint pivots by the actor's GetScale
    // at load (probe-proven: all 22 loaded values = baked x 0.9514 on scale-0.9514 Carmella), but the
    // ragdoll wants the UNSCALED values. Undo it once per constraint INSTANCE (re-fires on PLANCK's
    // hinge->ragdoll replacement + AI-warp rebuilds), ALL 17 joints incl. the LEFT side. Gated by the
    // pivDescale knob (default ON). Call per driven actor from the pre-drive pipeline.
    void PivDescaleApply(RE::Actor* actor);
    void PivDescaleClearAll();          // kPreLoadGame (constraint pointers dangle across loads)

    struct PivLatchNote {
        float spineRef[4]{};
        bool  spineRefOk{ false };
        bool  latched{ false }, refused{ false };
        float medNodeArc{ 0.f }, medHavokArc{ 0.f }, getScale{ 0.f }, rootScale{ 0.f }, cleanWorst{ 0.f };
        int   dirtyN{ 0 };
        float baseArc{ 48.045f };
        bool  baseFile{ false };
    };
    void PivScaleCorrect(RE::Actor* actor, PivLatchNote* a_note = nullptr);
    void PivReScaleClearAll();          // kPreLoadGame (scaled-instance pointers dangle across loads)

    // ── PivGuard (2026-07-29 v2): per-actor loosenRagdollConstraintPivots scoping, cycle-aware.
    // OnPreDrive sets PLANCK's flag to 0 for a PPB-skeleton actor's drive AND self-heals any
    // stranded (collapsed) pivots from a per-instance capture. Hooks.cpp restores the flag
    // right after the chained call using ScopeActive/RestoreValue/ClearScope.
    void PivGuardOnPreDrive(RE::Actor* actor, const void* ragdollInstance);
    bool PivGuardScopeActive();
    double PivGuardRestoreValue();
    void PivGuardClearScope();
    void PivGuardInvalidate(std::uint32_t actorId);
    void PivGuardClearOnLoad();

    struct PivTurnSpec {
        int   joint{ -1 };
        float PR[9]{ 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f };
        float Pt[3]{};
        float S{ 1.f };
        float Q[9]{ 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f };
        float a[3]{};
        float Rw[9]{ 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f };
        float tw[3]{};
    };
    enum PivTurnSt : int { kPtMoved = 0, kPtNoJoint = 1, kPtNoCapture = 2, kPtNaN = 3, kPtKnobJoint = 4, kPtShoulder = 5 };
    struct PivTurnOut {
        int   st{ -1 };
        float movedU{ 0.f };
        float stepU{ 0.f };
        bool  fresh{ false };
    };
    struct PivTurnTally {
        std::uint32_t owned{ 0 };
        std::uint32_t restored{ 0 };
        float         restoredU[17]{};
        std::uint32_t lost{ 0 };
        std::uint32_t heals{ 0 };
    };

    void PivTurnDrive(RE::Actor* actor, const void* ragdollInstance, const PivTurnSpec* specs, int a_n, PivTurnOut* out, PivTurnTally& a_tally);

    int  PivTurnRestore(RE::Actor* actor, float* a_maxU = nullptr);
    bool PivTurnAny();
    bool PivTurnOwns(std::uint32_t actorId);
    int  PivTurnJointOf(const char* childNode);
    const char* PivTurnJointName(int joint);
    const char* PivTurnParentNode(int joint);
}
