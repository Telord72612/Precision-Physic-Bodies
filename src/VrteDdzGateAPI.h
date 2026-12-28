// VrteDdzGateAPI.h - contract with the device add-on: may this piece go on or come off
#pragma once

#include <cstdint>

namespace VRTEDDZ
{

    enum Layer : int
    {
        kLayerNone     = -1,   // not a device we know, or unclassifiable -> we never refuse
        kLayerInternal = 0,
        kLayerUnder    = 1,
        kLayerMid      = 2,
        kLayerOuter    = 3,
    };

    class IVrteGateInterface1
    {
    public:
        // slot 0, forever. Increments when behaviour changes; never renumber.
        virtual std::uint32_t GetBuildNumber() = 0;

        // ★ THE ONE YOU WANT. "" (empty, non-null) = ALLOW.
        // Otherwise: the display name of what is in the way, ready to show or narrate
        // ("Necromancer Black Robes", or a fallback like "the clothing worn there").
        // ⚠ Pass the RENDERED half as deviceFid — see the trap above.
        virtual const char* BlockedBy(std::uint32_t actorFid, std::uint32_t deviceFid) = 0;

        // Convenience: BlockedBy(...)[0] == '\0'. Same rules, same caveats.
        virtual bool CanEquip(std::uint32_t actorFid, std::uint32_t deviceFid) = 0;

        // Which layer this device installs at, if you want to reason yourself.
        virtual int GetLayer(std::uint32_t deviceFid) = 0;

        // Is this a device the AddOn recognises at all (DD / ZaZ / DoM)?
        // False means we have no opinion and you should use your own judgement.
        virtual bool IsDevice(std::uint32_t deviceFid) = 0;

        // Bonus, free from the same model: can an ONLOOKER see this device on this actor
        // right now? (INTERNAL never — except a tail plug, whose tail always shows;
        // UNDER only while its region is bare; MID/OUTER always.) Not needed for the gate;
        // exposed because you already know who is looking.
        virtual bool VisibleOn(std::uint32_t actorFid, std::uint32_t deviceFid) = 0;

        // ═══════════════════════════════════════════════════════════════════
        // APPENDED AT BUILD 2 (2026-09-08). Slots 0-5 above are unchanged, so a
        // consumer compiled against build 1 keeps working untouched and simply
        // never calls these. Check GetBuildNumber() >= 2 before you do.
        // ═══════════════════════════════════════════════════════════════════

        // ★ THE REMOVAL TWIN OF BlockedBy. "" (empty, non-null) = ALLOW REMOVAL.
        // Otherwise: a ready-to-show reason the device will not come off
        // ("You are missing the key to remove this device.", "the chastity belt
        // over it").
        //
        // WHY THIS EXISTS. Taking a device OFF is the same class of question as
        // putting one on - it depends on the layer model, what is worn over it,
        // and whether the lock will open - and all three of those live here. A
        // consumer that answers it locally ends up with a second, drifting copy
        // of a model it does not own. That is the same reasoning that put
        // BlockedBy here rather than in the caller.
        //
        // WHAT IT FOLDS IN, so you do not have to:
        //   * the lock: zad_Lockable / zad_QuestItem / zad_BlockGeneric
        //   * THE KEY: whether the actor doing the removing actually holds the
        //     right DD key, and enough of them (DD's own deviceKey +
        //     NumberOfKeysNeeded, per device - not a blanket "any key")
        //   * the layer model: something worn OVER it that must come off first
        //
        // ⚠ Pass the RENDERED half as deviceFid, exactly as for BlockedBy.
        // ⚠ actorFid is WHO IS WEARING IT. The key is looked for on the PLAYER,
        //   matching Devious Devices' own rule.
        // ⚠ `byHand` distinguishes the two removal routes and they have
        //   different rules: a two-hand pull (false) must satisfy the lock; a
        //   FINGER extraction (true) is exempt from the lock and gated on the
        //   covering garment instead - a plug can be worked loose by hand
        //   unless a belt is over it.
        virtual const char* RemovalBlockedBy(std::uint32_t actorFid,
                                             std::uint32_t deviceFid,
                                             bool          byHand) = 0;

        // Convenience: RemovalBlockedBy(...)[0] == '\0'. Same rules.
        virtual bool CanRemove(std::uint32_t actorFid, std::uint32_t deviceFid,
                               bool byHand) = 0;

        // ═══════════════════════════════════════════════════════════════════
        // APPENDED AT BUILD 3 (2026-09-08), on PPB's request. Slots 0-7 above
        // are unchanged. Gate on GetBuildNumber() >= 3.
        // ═══════════════════════════════════════════════════════════════════

        //   0 = ALLOW    — RemovalBlockedBy returns ""
        //   1 = BLOCKED  — RemovalBlockedBy carries the reason; show it
        //   2 = UNKNOWN  — we have NEVER SEEN this device equipped, so we hold
        //                  no key for it. THIS IS NOT A REFUSAL. Fall back to
        //                  your own rule and your own wording.
        //
        // ★ WHY THIS IS A NEW SLOT AND NOT A SENTINEL FROM RemovalBlockedBy.
        // That method's published contract says its return is "empty,
        // non-null". Narrowing an existing method's return domain is a silent
        // break for anyone who already trusted it - the same append-only rule
        // that keeps slot 0 as GetBuildNumber forever, and the same lesson the
        // HDT-SMP v1/v2 destructor split taught. A new slot is free.
        //
        // ★ WHY THE THIRD STATE EXISTS AT ALL (PPB's argument, and it is
        // right). Reporting UNKNOWN as BLOCKED refuses the device with OUR
        // sentence about a key the player may well be holding - which is
        // precisely how the message this whole exchange set out to fix began
        // lying. On UNKNOWN, the honest answer is "we do not know", and the
        // caller's own rule should decide.
        //
        // ⚠ UNKNOWN IS NOT "FAIL OPEN". A device we have no record of should
        // still not fall off; it should simply be refused for the caller's
        // reason, with the caller's wording, instead of ours.
        //
        // ⚠ Which devices are UNKNOWN, and why it is temporary: we learn a
        // device's key when DD announces its equip, so anything worn BEFORE
        // this build went in - or equipped while our plugin was absent - is
        // unknown until DD re-announces it, which it does on cell load.
        virtual int RemovalStateOf(std::uint32_t actorFid, std::uint32_t deviceFid,
                                   bool byHand) = 0;
    };

    struct GateMessage
    {
        enum { kGetGateInterface = 0x56445A47 };   // 'VDZG'
        void* (*GetApiFunction)(unsigned int revision) = nullptr;
    };
}
