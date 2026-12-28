// RagFrame.h - logs a ragdoll frame by frame (declarations)
#pragma once
#include <cstdint>

namespace RagFrame {

    // The pre-drive hook (PPBHook::ApplyToPoseTrack) hands over the drive-track
    // state it already has in hand, as plain numbers — the Hkb track structs stay
    // private to that TU. Called for every driven actor every frame; cheap and
    // gated internally, so an unarmed frame costs one atomic load.
    // `rwk` = the first word of hkbRagdollDriver::reportingWhenKeyframed (+0x58) and `allKf` =
    // whether the KEYFRAMED_RAGDOLL_BONES track is on: together with the per-body motion types
    // these answer whether the engine hard-keyframes the eight lower bones under PLANCK, which
    // would make the LEGS the launch source (06 section 3 Q5).
    void NoteDrive(std::uint32_t actorId, bool rbOn, float rbFrac, bool pwOn,
                   float pwMaxForce, int wfmMode, bool ragFlag, bool planckBug,
                   std::uint32_t rwk, bool allKf);

    // Which actor the ring should be sampling (PushStep's last-touched actor).
    void NoteSubject(std::uint32_t actorId);

    // Frame boundary — samples the subject into the ring, and while armed emits
    // the live frames. Called from PushStep::OnFrame (main thread, after the
    // touch snapshot is fresh).
    void OnFrame();

    // F0: the knockdown was just requested. Flushes the ring (the ~10 frames
    // BEFORE the event, which is where H2 and the hit-as-trigger case live) and
    // starts live logging. `magSrc` is where the triggering magnitude came from
    // (raw / peak / chain) — never logged before, and the 2026-08-30 idle probe
    // read maxima BELOW the trigger, so the value that actually fired is unknown.
    void Arm(std::uint32_t actorId, float mmag, int slot, const char* magSrc,
             float bearingDeg, bool ragdoll);

    // Register the TESHitEvent sink (kDataLoaded, idempotent). This is the H3 discriminator:
    // PLANCK's x0.3 "she is already ragdolled" reduction keys on an engine flag that lags the
    // graph by ~13 frames, so a hit landing inside the window is applied at FULL strength.
    void Install();

    // A TESHitEvent the sink saw. `planck` = PLANCK's magic stamp (flags & 0xFFFFFF00 ==
    // 0x59914000, read as a DWORD); `power` = the power-attack bit (PLANCK multiplies the
    // impulse by 1.75); `velMag` = PLANCK's own hit velocity, game u/s.
    void NoteHit(std::uint32_t actorId, bool planck, bool power, float velMag, bool isLeft);

    // Bumped from the 0xDFB722 physics-step chain hook. HIGGS steps twice per frame, so a
    // launch delivered inside one substep is invisible to a once-per-frame sample unless the
    // count is known. Physics thread — a relaxed atomic increment, nothing else.
    void NoteStep();

    // How many bodies PPB's settle clamp actually rescaled this frame. The clamp has NEVER been
    // observed running in VR, so its per-frame count inside the window is the receipt that it
    // did (or did not) act.
    void NoteSettle(std::uint32_t actorId, int capped);

    void ClearOnLoad();
}
