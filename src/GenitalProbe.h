// GenitalProbe.h - is the player exposed, and how far is he raised (declarations)
#pragma once

#include <cstdint>

namespace RE { class Actor; }

namespace GenitalProbe {
    // Per driven actor, from the main-thread pre-drive seam. Cheap no-op unless genProbe is on.
    // Throttled internally (~1 Hz per actor) and edge-logged: a line is emitted on the FIRST
    // sight of an actor and thereafter ONLY when the signal vector CHANGES — so a dress/undress
    // shows up as exactly one line, and standing still produces none.
    void Tick(RE::Actor* actor);

    // ── ★ THE EXPOSURE GATE (2026-08-23) — the measured signal, finally WIRED ─────────────
    //     exposed == skin->HasPartOf(52) && !GetWornArmor(52)
    // Doc 22 §5, measured 2026-08-17 on a live Imperial. The two halves mean different things:
    //   * skin->HasPartOf(52) = CAPABILITY — "TNG assigned this actor a schlong" (skin
    //     TNG_Skin_B07). Reads 1 dressed AND naked, so it is NOT an exposure test on its own.
    //   * GetWornArmor(52)    = STATE — 1 dressed, 0 naked, because TNG tags *covering*
    //     garments with slot 52. (The inline comment at the probe's own slot-52 block calls
    //     this column one "expected never to fire"; the measurement disproved that.)
    // Why this gate and no other: gate on the same authority that CREATES the thing. If TNG
    // fails there is no schlong, so our capsule failing identically is correct by construction.
    //
    // ⚠ WITHOUT this, bone existence was the de-facto gate — and PPB ships the dormant SOS
    // chain on EVERY skeleton (female, _1stperson, "and on a bear"), so a load order with no
    // TNG/SOS at all got a full GEN rig on every male NPC and an invisible wand on the player.
    // Exactly the phantom-rig class the tbl-5 skin gate exists to prevent.
    //
    // MALES ONLY — females read slot 52 FLAT in both states (TNG gates them behind
    // TNG_Gentlewoman), and their orifice side uses AND + slot 32 instead. A female actor
    // therefore answers false here, which is correct for every caller (GEN rig and the player
    // wand are both male-only by construction).
    // Main thread only. Cached per actor with a short TTL: GetWornArmor deep-copies the whole
    // worn inventory into a std::map, which is fine at the probe's ~1 Hz and NOT fine per frame.
    bool IsExposed(RE::Actor* actor);

    // ── ★★ THE FUTA GATE (2026-09-12) — for FEMALES, where IsExposed() is measured useless ──
    // True only when VISIBLE geometry is parented under the Gen chain. A biped slot is a claim;
    // this is evidence of the mesh itself, so a vanilla naked female, and a female wearing an
    // unrelated slot-52 item, both answer FALSE by construction rather than by threshold.
    // A hidden (kHidden) schlong — trousers on — also answers false, which is the dress test
    // for free on a sex where the slot-52 state half does not discriminate.
    // Optional out-params report what it saw, so a receipt can say WHY it refused.
    // Main thread only; cached per actor behind a 500 ms TTL, called at the rig probe's ~2 s.
    bool HasVisibleGenGeometry(RE::Actor* actor, int* outVisible = nullptr,
                               int* outHidden = nullptr, char* outName = nullptr,
                               int nameCap = 0);

    int  ShowingMode();
    struct ShowingWhy {
        bool          showing = false, biped = false, d3 = false, fromSkin = false, sosCovered = false;
        std::uint32_t item = 0, addon = 0;
        int           shapes = 0, gen06 = 0, gen06Hidden = 0;
        char          itemName[64] = "", model[112] = "", shape[64] = "", cover[64] = "";
    };
    bool ShowingInSlot52(RE::Actor* actor, ShowingWhy* out = nullptr);
}
