// PpbRestraintAPI.h - contract with restraint mods: the SetDontMove guard
#pragma once

namespace PPBRESTRAINT {

    constexpr std::uint32_t kVersion = 1;

    // ── 1. ⛔ DEPRECATED — the ownership message. Reserved, never reused. ───────────────────────
    // PPB IGNORES message type 0x50504252 completely: no effect, no error, no log line. It is kept
    // declared so the value can never be reassigned (append-only contract), and because a consumer
    // may still send it as a compatibility shim for users running an older, HOLDING PPB build
    // (<= 1a4a6c4d) where the claim is what stops PPB's own STAND fighting the consumer's.
    // ⛔ If you do send it, send it from an SKSE load message and NEVER from a frame callback.
    struct OwnershipMessage {
        enum : std::uint32_t { kRestraintOwnership = 0x50504252 };   // 'PPBR' — RESERVED / DEPRECATED
        std::uint32_t version{ kVersion };
        std::uint32_t claim{ 0 };
        const char*   owner{ nullptr };
    };

    // ── 5. THE HOST SWITCHES ───────────────────────────────────────────────────────────────────
    //   They gate ONE thing: whether `SetDontMove(true)` is REFUSED (and so announced as "refused").
    //   Never the SetRestrained announcement, never a release (§3). Hot (~1 s).
    //     guard ON  =  holdGuard > 0  AND  ( PPB.ini bSetDontMoveGuard  OR  a consumer REQUIRED it (§6) )
    //   • `PPB.ini` [Features] `bSetDontMoveGuard` — the INSTALL choice (the FOMOD sets it). 1 = on (a
    //     missing key = on). 0 = SetDontMove pins apply exactly as in vanilla — UNLESS a consumer requires
    //     the guard (§6), which overrides this choice ON.
    //   • `holdGuard` in PPB_tuning.txt — the developer's dial, and the one thing a requirement does NOT
    //     override:
    //       0 = off (stock game: pins apply, and the moonwalk is possible)
    //       3 = 4 = refuse SetDontMove  ← 4 is the shipped value (48 b made them identical: SetRestrained
    //               is never refused, so "4 = refuse both" no longer exists)
    //     (1 and 2 are report 45's legacy defer/drop modes; they announce no SetDontMove intercepts.)
    //   `restraintOwner` and the `restraint*` tuning knobs were REMOVED with PPB's hold; an old tuning
    //   file still carrying them is harmless (unknown keys are ignored). Do not assume a value — the
    //   startup receipt `PPB FEATURES: SetDontMove guard = …` in PPB.log states the effective answer.

    struct RequireGuardMessage {
        enum : std::uint32_t { kRequireGuard = 0x50504247 };   // 'PPBG'
        std::uint32_t version{ kVersion };
        const char*   requester{ nullptr };                    // your mod's name, for PPB's log
    };
}
