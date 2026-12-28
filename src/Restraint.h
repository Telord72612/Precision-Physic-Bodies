// Restraint.h - which NPCs the SetDontMove guard covers (declarations)
#pragma once

namespace Restraint {

    bool Covers(RE::Actor* actor);

    bool OnPpbSkeleton(RE::Actor* actor);

    void        RequireGuard(const char* requester);
    bool        GuardRequired();
    const char* GuardRequester();
}
