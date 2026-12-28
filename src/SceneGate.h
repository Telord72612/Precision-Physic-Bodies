// SceneGate.h - who is in an OStim or SexLab scene (declarations)
#pragma once
#include <cstdint>

namespace RE { class Actor; }

namespace SceneGate {

    constexpr bool RankSaysScene(int a_ostimRank, int a_sexlabRank) { return a_ostimRank >= 0 || a_sexlabRank >= 1; }

    constexpr bool StandsDown(bool a_keyOn, bool a_globalScene, bool a_inScene) { return a_keyOn ? (a_globalScene && a_inScene) : a_globalScene; }

    constexpr bool ExtraStandsDown(bool a_keyOn, bool a_globalScene, bool a_inScene) { return a_keyOn && a_globalScene && a_inScene; }

    bool PerActorOn();
    bool PlayerOwnOn();

    bool InScene(RE::Actor* a);
    bool ActorStandsDown(RE::Actor* a);
    bool PlayerStandsDown();
    bool ExtraActorStandsDown(RE::Actor* a);
    bool ButtStandsDown(RE::Actor* a);
    bool GenBendStandsDown(RE::Actor* a);
    bool SdmLets(RE::Actor* a);

    void NoteEdge(bool a_start, int a_depth);
    void ClearOnLoad();
    std::uint32_t Epoch();
}
