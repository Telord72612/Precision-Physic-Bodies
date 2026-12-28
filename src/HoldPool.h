// HoldPool.h - keeps NPCs the way the player dressed or undressed them (declarations)
#pragma once

namespace HoldPool
{
    void Install();                                  // kDataLoaded: resolve the quest, log the verdict
    void Resync();                                   // kPostLoadGame: rebuild the receipts from the engine's alias map
    void ClearOnLoad();                              // kPreLoadGame / kNewGame: drop every receipt (FormIDs recycle)
    bool Hold(RE::Actor* actor, const char* why);    // main thread; false = not eligible / pool absent
    void Release(RE::Actor* actor, const char* why); // main thread; no-op if not held by us
    void OnFrame();

    bool IsHeldByUs(RE::Actor* actor, bool* undressed = nullptr);
    int  Count();

    void NoteRip(RE::Actor* actor, const char* piece);
}
