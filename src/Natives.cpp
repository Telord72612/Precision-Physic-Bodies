// Natives.cpp - Papyrus functions of the script PPB_Native
#include "Natives.h"
#include "PPBHook.h"   // ArmIK::SetStatuePose
#include "Tuning.h"    // ObjectHold::SetHeelFix / ToggleHeelFix
#include "PpbApi.h"    // PPB_Touch natives (the public touch API)
#include "DeviceGesture.h"   // PPB_Native.SetGesturePaused

namespace logger = SKSE::log;

// ════════════════════════════════════════════════════════════════════════════
//  PPB_Native — minimal Papyrus bridge for the Precision Physic Bodies split.
//
//  These three natives moved off AIHands_Native (the split): the A-pose statue
//  spell calls PPB_Native.SetStatuePose now, and the legacy heel-fix cgf path
//  calls PPB_Native.SetHeelFix / ToggleHeelFix (console `hf` stays the primary
//  control). GetGrabArmed and the give natives stay on AIHands_Native.
// ════════════════════════════════════════════════════════════════════════════
namespace PapyrusNatives {
    constexpr const char* kClassName = "PPB_Native";

    // STATUE MODE — the A-pose spell v3 backend: bind-pose statue on/off per actor.
    static void SetStatuePose(RE::StaticFunctionTag*, RE::Actor* npc, bool on) {
        ArmIK::SetStatuePose(npc, on);
    }

    // HEEL FIX — console-driven (user rule: runtime switches are in-game, never file edits):
    //   cgf "PPB_Native.ToggleHeelFix"      flips it, with an on-screen confirmation.
    //   cgf "PPB_Native.SetHeelFix" 1|0     sets it explicitly.
    // While ON, every PLANCK-driven NPC wearing heels gets her ragdoll driven up to the visual skeleton.
    // The console prints cgf's RETURN VALUE ("... returned True/False") — that IS the on-screen confirmation.
    static bool ToggleHeelFix(RE::StaticFunctionTag*) {
        const bool on = ObjectHold::ToggleHeelFix();
        logger::info("HeelFix toggled {} (console)", on ? "ON" : "OFF");
        return on;
    }
    static bool SetHeelFix(RE::StaticFunctionTag*, bool on) {
        ObjectHold::SetHeelFix(on);
        logger::info("HeelFix set {} (console)", on ? "ON" : "OFF");
        return on;
    }

    // GESTURE PAUSE — a scene manager that wants the hand-gesture device layer to stand down
    // (so a scripted animation's hand placement is not read as a grab) calls this.
    // Moved from the DD-ZaZ add-on's VRTE_DDZaZ_Native.SetScenePaused on 2026-08-27, when the
    // gesture layer itself moved into PPB. That old native still exists in the add-on and now
    // forwards here through the PPB_GestureSetPaused mod event, so existing callers keep working.
    static void SetGesturePaused(RE::StaticFunctionTag*, bool paused) {
        DeviceGesture::SetPaused(paused);
    }

    static float UprightActor(RE::StaticFunctionTag*, RE::Actor* npc) {
        return ArmIK::UprightActorNow(npc);
    }

    bool Register(RE::BSScript::IVirtualMachine* vm) {
        if (!vm) return false;
        vm->RegisterFunction("SetStatuePose", kClassName, SetStatuePose);
        vm->RegisterFunction("ToggleHeelFix", kClassName, ToggleHeelFix);
        vm->RegisterFunction("SetHeelFix",    kClassName, SetHeelFix);
        vm->RegisterFunction("SetGesturePaused", kClassName, SetGesturePaused);
        vm->RegisterFunction("UprightActor",  kClassName, UprightActor);
        logger::info("Papyrus natives registered: {}.SetStatuePose / ToggleHeelFix / SetHeelFix / SetGesturePaused / UprightActor.", kClassName);
        PpbApi::RegisterNatives(vm);   // PPB_Touch.GetContact* (the public touch API)
        return true;
    }
}
