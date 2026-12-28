// OutfitGuard.h - answers the game's "re-dress her" question for those NPCs (declarations)
#pragma once

namespace OutfitGuard
{
    void Install();   // kDataLoaded, after HoldPool::Install

    bool IsActive();

    int  OwnsOutfitItems(RE::Actor* actor);
}
