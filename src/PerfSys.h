// PerfSys.h - the frame master: the order in which PPB's systems run each frame, and the collision filter (declarations)
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace RE { class Actor; }

namespace PerfSys {

    // Register the HIGGS comparison callback + per-frame callback (idempotent;
    // call after Interop::AcquireHiggs at kPostPostLoad and kDataLoaded).
    void RegisterHiggs();

    // Per driven actor from the 0xB266AB pre-drive chain (PPBHook), main thread.
    void OnPreDrive(RE::Actor* actor);

    // Frame boundary (HIGGS PostVrikPostHiggs): frame counter, nearest-actor
    // election, two-held clamp, undriven-actor restores.
    void OnFrame();

    // kPreLoadGame: wipe per-actor state (3D + Havok world rebuilt across load;
    // fresh bodies come back from the NIF with all children enabled).
    void ClearOnLoad();

    // Nearest driven actor elected in OnFrame (0 = none; only within lodNearDist)
    // — NpcFingerTest's knob-attach target. Relaxed-atomic read, any thread.
    std::uint32_t NearestDrivenId();

    // TRUE once the HIGGS comparison + frame callbacks are live — NpcFingerTest's
    // creation gate (finger bodies must never exist without the filter callback).
    bool HiggsRegistered();

    std::uint64_t FrameNo();

    // 2026-08-22 (RayTel): how many currently-driven actors sit at each child-LOD
    // tier, so the raycast telemetry line can show the tier split next to the
    // measured child-walk counts. Main thread only (takes the state mutex).
    // All three come back 0 when nothing is driven; note that lodEnable 0 leaves
    // every actor at FULL, which is what the shipped tuning file does today.
    void TierCensus(int& a_full, int& a_reduced, int& a_core);

    void DrivenCensus(std::vector<std::uint32_t>& a_ids);

    void MarkStep(const char* staticStepName);
    void WatchdogStart();
}
