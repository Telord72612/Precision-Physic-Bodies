// DressGate.h - closes an NPC's openings to touch while she is dressed (declarations)
#pragma once
#include <cstdint>

namespace RE { class Actor; }

namespace DressGate {
    enum Opening : int { kNone = 0, kVaginal = 1, kAnal = 2 };

    void  NoteEquip(std::uint32_t formId);

    void  NoteProbe(std::uint32_t formId);

    void  NoteSceneEdge();

    bool  Tick(RE::Actor* actor);
    void  NoteRedressAttempt(RE::Actor* actor);

    float RoofDropForDress(RE::Actor* actor, bool legacy);

    void  NoteRoofWritten(RE::Actor* actor, int child, float dzU, float az, float bz);

    bool  HeldDrop(RE::Actor* actor, int child, float liveAz, float liveBz, float* dzOut);
    bool  AnyHeld(RE::Actor* actor);

    bool  TakeBvdDue(RE::Actor* actor);
    bool  RoofDown(RE::Actor* actor);

    bool  TouchDark(RE::Actor* actor, int opening);

    const char* ClosedBy(RE::Actor* actor, int opening);
    void  ClearOnLoad();
    void  LogFeatures();
}
