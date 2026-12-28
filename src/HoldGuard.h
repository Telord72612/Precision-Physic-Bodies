// HoldGuard.h - the SetDontMove guard (declarations)
#pragma once
#include <string>

namespace HoldGuard {

    void Install();

    void Tick(RE::Actor* actor);

    void ClearOnLoad();

    void RagdollPinTick(RE::Actor* actor);

    std::string DevPin(RE::Actor* actor, int mode);

    bool Pending(std::uint32_t actorFormId, bool& dontMove, bool& restrained, float& sinceS);
}
