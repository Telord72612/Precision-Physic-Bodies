// DeviceGesture.h - equip, undress and plug gestures (declarations)
#pragma once
#include "PCH.h"     // RE::Actor for the restraint registry below
#include <string>

namespace DeviceGesture {
    // Acquire PPB + HIGGS and arm the frame hook. Idempotent — called at
    // kPostPostLoad and retried at kDataLoaded. Missing PPB or HIGGS logs one
    // line and leaves the module permanently inert.
    void Install();

    // Per-frame tick. Called from PerfSys's frame callback AFTER PpbApi::OnFrame, so the contact
    // snapshot it reads is this frame's.
    void OnFrame();

    // Forget all in-flight gestures. Call on kPreLoadGame and kNewGame.
    void Reset();

    // Scene suppression, mirroring PpbBridge::SetPaused.
    void SetPaused(bool paused);

    bool IsFrameworkDeviceArmor(RE::TESObjectARMO* armo);

    struct PelvisCover {
        RE::TESObjectARMO* cover{ nullptr };
        int                coverSlot{ 0 };
        RE::TESObjectARMO* belt{ nullptr };
        bool               beltPermitsVaginal{ false };
        bool               beltPermitsAnal{ false };
    };
    void ReadPelvisCover(RE::Actor* actor, PelvisCover& out);
}
