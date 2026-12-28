// Restraint.cpp - which NPCs the SetDontMove guard covers
#include "PCH.h"
#include "Restraint.h"
#include "PpbApi.h"

#include <atomic>
#include <cstdio>
#include <cstring>

namespace logger = SKSE::log;

namespace Restraint {

    bool Covers(RE::Actor* actor)
    {

        return OnPpbSkeleton(actor) && !PpbApi::IsChildActor(actor);
    }

    bool OnPpbSkeleton(RE::Actor* actor)
    {
        if (!actor) return false;
        if (actor->GetFormID() == 0x14) return false;
        auto* base = actor->GetActorBase();
        auto* race = base ? base->GetRace() : nullptr;
        if (!race) return false;
        const auto  sex = base->IsFemale() ? RE::SEXES::kFemale : RE::SEXES::kMale;
        const char* mdl = race->skeletonModels[sex].GetModel();
        if (!mdl) return false;
        return std::strstr(mdl, "\\PPB\\") != nullptr || std::strstr(mdl, "/PPB/") != nullptr;
    }

    namespace {
        std::atomic<bool> s_required{ false };
        char              s_requester[64] = {};
    }

    void RequireGuard(const char* requester)
    {
        if (s_required.load(std::memory_order_acquire)) {

            return;
        }
        std::snprintf(s_requester, sizeof s_requester, "%s", (requester && *requester) ? requester : "?");
        s_required.store(true, std::memory_order_release);
    }

    bool        GuardRequired()  { return s_required.load(std::memory_order_acquire); }
    const char* GuardRequester() { return GuardRequired() ? s_requester : ""; }
}
