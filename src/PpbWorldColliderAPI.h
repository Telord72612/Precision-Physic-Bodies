// PpbWorldColliderAPI.h - contract with physics plugins: an NPC's World Colliders
#pragma once

#include <cstdint>

namespace PPBWC {

    constexpr std::uint32_t kVersion = 4;   // 1 = the garment leg set · 2 = + the body regions (slot 02) + `down` on both structs
                                            // · 3 = + her NECK's own part (kPartNeck 22) and region 3 (kRegionNeck) - §3b THE OPT-IN
                                            // - 4 = + her LIMB World Colliders: parts 11 / 12 / 13 = regions 4 / 5 / 6 (arms, legs,
                                            //   feet) and BodyRegionSet::pcwGeneration - sec. 3c THE LIMB REGIONS

    constexpr std::uint32_t kLayer       = 56;
    constexpr std::uint32_t kPartLegSet  = 28;
    // v2 — the body regions, one part each (same group rule, bit 15 clear, bit 14 = switched off):
    constexpr std::uint32_t kPartHead      = 19;   // her head: scalp, face, jaw
    constexpr std::uint32_t kPartUpperBody = 20;   // her upper body (Spine2): chest, ribs, lats, trapezius, collarbones, shoulder caps, upper back
    constexpr std::uint32_t kPartTorso     = 21;   // her torso + hips: Spine1, Spine0 and her pelvis (COM's outer surface)
    // v3 — her NECK's own part (§3b THE OPT-IN; before the opt-in her neck World Collider carries kPartUpperBody, inside region 1, as v2):
    constexpr std::uint32_t kPartNeck      = 22;   // her NECK World Collider (LEGACY: her own 'NPC Neck [Neck]' list + 1 u on every radius;
                                                   // DATA: her family's neck row, no +1 u - the v2 GEOMETRY), after the opt-in
    // v4 - her LIMB World Colliders' own parts (sec. 3c THE LIMB REGIONS). LAYER-56 parts: her BIPED ragdoll parts 11-16 (her right arm 11 / 12 /
    //   13, her right leg 14 / 15 / 16) are ANOTHER namespace with the same numbers - never index one table by both (partsMask is BIPED)
    constexpr std::uint32_t kPartArms      = 11;   // her ARM World Colliders: upper arm, forearm, hand, both sides (region kRegionArms)
    constexpr std::uint32_t kPartLegs      = 12;   // her LEG World Colliders: thigh, calf, both sides (region kRegionLegs)
    constexpr std::uint32_t kPartFeet      = 13;   // her FOOT World Colliders, both sides (region kRegionFeet)

    // ── 3. THE CALL ────────────────────────────────────────────────────────────────────────────
    //   Acquire (request / reply, like PPB's touch API), at kPostPostLoad or later:
    //       PPBWC::Message m{};
    //       SKSE::GetMessagingInterface()->Dispatch(PPBWC::Message::kGetWorldColliderInterface, &m, sizeof(m), "PPB");
    //       auto* wc = m.GetApiFunction ? static_cast<PPBWC::IWorldColliderInterface1*>(m.GetApiFunction(1)) : nullptr;
    //   null GetApiFunction = PPB absent or too old · null from GetApiFunction(N) = PPB does not speak revision N.
    //   ★ Asking for revision 1 TELLS PPB a part-28-aware rig exists (sticky for the process). Until then PPB answers
    //     "ignore" for every rig × leg-set pair, so a rig build that cannot read part 28 keeps today's behaviour (L1).
    //   Threads: callable from any thread EXCEPT inside a collision-filter callback; cheap (a copy under a short PPB
    //   lock that is never held while PPB waits for a world lock). Poll it at a garment's build and ~1 Hz after.
    struct Message {
        enum : std::uint32_t { kGetWorldColliderInterface = 0x50504257 };   // 'PPBW'
        void* (*GetApiFunction)(unsigned int revision) = nullptr;
    };

    enum LegSetState : std::uint32_t {
        kLegSetNone     = 0,   // PPB does not cover her (not a PPB skeleton, a mannequin, the player, not loaded; a child unless a PPB switch admits children),
                               // or the master knob is off → use your own leg shapes / her real legs
        kLegSetBuilding = 1,   // PPB will build her set (queued, nearest first) → keep your fallback for now
        kLegSetReady    = 2,   // her 4 bodies are in her physics world now → meet them, ignore the parts in `partsMask`
                               // (v4 - a BODY REGION's `state`: since PPB's stage 2a her World Colliders are templates in NO game
                               //  world; `ready` = they stand in HER PCW (PpbRigWorldAPI.h) now - meet them THERE. Regions 4-6: sec. 3c)
    };

    // APPEND-ONLY. Set `size = sizeof(GarmentLegSet)` before the call; PPB fills only what both sides know.
    struct GarmentLegSet {
        std::uint32_t size;          // in: sizeof(GarmentLegSet) of YOUR copy of this header
                                     // out: the bytes PPB filled (= the smaller of both copies) - fields past it are untouched
        std::uint32_t state;         // out: LegSetState
        std::uint32_t partsMask;     // out: bit N = HER ragdoll part N that the set stands in for (read from her own
                                     //      thigh / calf / foot bodies — today 8, 9, 10, 14, 15, 16)
        std::uint32_t group;         // out: the 16-bit group the set's bodies carry (= her ragdoll group)
        std::uint32_t layer;         // out: kLayer
        std::uint32_t part;          // out: kPartLegSet
        std::uint32_t generation;    // out: +1 at every rebuild of her set (new 3D, new world, new size) AND when her group changes;
                                     //      compare with != (it never goes back to an older value in one game session)
        float         thighRadiusU;  // out: game units, informational
        float         calfRadiusU;   // out: game units, informational
        // ── v2 (appended) ──
        std::uint32_t down;          // out: 1 = she is DOWN (ragdolled, knocked down / getting up, or dead) - HavokWig's "she is down"
                                     //      guard; refreshed by PPB every frame (main thread); 0 = up, or not known (state none / building)
    };

    enum BodyRegion : std::uint32_t {
        kRegionHead      = 0,
        kRegionUpperBody = 1,
        kRegionTorso     = 2,
        kRegionNeck      = 3,   // v3: her NECK World Collider (part 22). ASK IT ONLY FROM A BUILD WHOSE FILTER ANSWERS PART 22 - the first call is the switch
        kRegionArms      = 4,   // v4: her ARM World Colliders (part 11) - sec. 3c. The first call is the switch (it re-tags nothing)
        kRegionLegs      = 5,   // v4: her LEG World Colliders (part 12)
        kRegionFeet      = 6,   // v4: her FOOT World Colliders (part 13)
        kRegionCount     = 7,   // v4 (was 4; v3: was 3): slot 02 answers false for region >= kRegionCount
    };
    // APPEND-ONLY, `size` in / out exactly like GarmentLegSet. `state` uses LegSetState's values (none / building / ready).
    struct BodyRegionSet {
        std::uint32_t size;          // in: sizeof(BodyRegionSet) of YOUR copy · out: the bytes PPB filled
        std::uint32_t state;         // out: LegSetState (kLegSetNone / kLegSetBuilding / kLegSetReady)
        std::uint32_t region;        // out: the BodyRegion asked
        std::uint32_t partsMask;     // out: bit N = HER ragdoll part N this region stands in for (read from HER bodies: head 1,
                                     //      upper body 4, torso 2 + 3 on every PPB skeleton so far) - ignore those while `ready`
                                     //      (v4, regions 4-6: the biped parts of the limb bodies she carries there - sec. 3c)
        std::uint32_t group;         // out: the 16-bit group its bodies carry (= her ragdoll group)
        std::uint32_t layer;         // out: kLayer
        std::uint32_t part;          // out: kPartHead / kPartUpperBody / kPartTorso / (v3, region 3) kPartNeck / (v4, regions 4-6)
                                     //      kPartArms / kPartLegs / kPartFeet
        std::uint32_t generation;    // out: +1 at every rebuild of ANY of her regions (new 3D, new size, her group, her Havok breast
                                     //      on / off; since stage 2a NOT a new physics world: a door no longer rebuilds her) - one
                                     //      counter for her three regions; compare with !=
                                     //      (v4: ONE counter for ALL her regions, moved by her CORE only - a limb change never moves it)
        std::uint32_t down;          // out: as GarmentLegSet::down
        std::uint32_t capsules;      // out: capsules in this region, informational
        float         maxRadiusU;    // out: its largest capsule radius, game units, informational
        // -- v4 (appended) --
        std::uint32_t pcwGeneration; // out: PpbRigWorldAPI.h World::generation of HER PCW, the world her World Colliders stand in now (0 =
                                     //      she has none) - a receipt / a build-time guard: never read it as "hosted" or "not hosted"
    };
    static_assert(sizeof(BodyRegionSet) == 48, "PPBWC::BodyRegionSet v4: the 44 bytes of v2 / v3 + pcwGeneration");

    class IWorldColliderInterface1 {
    public:
        virtual std::uint32_t GetVersion() = 0;                                                  // 00
        // false = bad arguments (null out, size too small). A FormID PPB does not know answers true with kLegSetNone.
        virtual bool          GetGarmentLegSet(std::uint32_t actorFormId, GarmentLegSet* out) = 0; // 01
        // v2 — ONLY when GetVersion() >= 2. false = bad arguments (null out, size too small, region >= kRegionCount).
        // A FormID PPB does not know answers true with kLegSetNone.
        // v3 — region kRegionNeck ONLY when GetVersion() >= 3: its FIRST call is THE OPT-IN (§3b). false for it = her neck is part 20
        // (a v2 PPB, or a v3 PPB whose knob wcNeckPart is 0) - meet it by your v2 rules.
        // v4 - regions kRegionArms / kRegionLegs / kRegionFeet ONLY when GetVersion() >= 4: the first call for each is ITS opt-in (sec. 3c;
        // it re-tags nothing). false for one of them = she has no limb World Collider of it (a v3 PPB) - meet her real limbs.
        virtual bool          GetBodyRegion(std::uint32_t actorFormId, std::uint32_t region, BodyRegionSet* out) = 0;   // 02
        // (append-only: later slots = perf file 11 §5 "her state" / "may I build this frame", and the sets' poses
        //  for a private Havok world)
    };

    // ── 4. INTEGER READERS — safe inside a collision filter ─────────────────────────────────────
    inline constexpr std::uint32_t LayerOf(std::uint32_t w) { return w & 0x7Fu; }
    inline constexpr std::uint32_t PartOf(std::uint32_t w)  { return (w >> 8) & 0x1Fu; }
    inline constexpr std::uint32_t GroupOf(std::uint32_t w) { return w >> 16; }
    inline constexpr bool IsLegSetWord(std::uint32_t w)     { return LayerOf(w) == kLayer && PartOf(w) == kPartLegSet; }
    inline constexpr bool IsSwitchedOff(std::uint32_t w)    { return (w & (1u << 14)) != 0; }
    // v2
    // v3: + kPartNeck - a part-22 body is a World Collider to every reader below (PPB's own filter keeps "World Collider x World
    //     Collider = never" and "World Collider x anything that is not a rig body = never" for 22 exactly as for 20)
    inline constexpr bool IsBodyRegionPart(std::uint32_t p) { return p == kPartHead || p == kPartUpperBody || p == kPartTorso || p == kPartNeck; }
    inline constexpr bool IsBodyRegionWord(std::uint32_t w) { return LayerOf(w) == kLayer && IsBodyRegionPart(PartOf(w)); }
    inline constexpr bool IsWorldColliderWord(std::uint32_t w) { return IsLegSetWord(w) || IsBodyRegionWord(w); }   // any PPB World Collider
    // v4: her LIMB World Colliders (11 / 12 / 13) stand ONLY in PCWs, never in a game world: IsBodyRegionPart / IsWorldColliderWord keep their
    //     v3 meaning (19-22 and 28 - since stage 2a 19-22 too stand only in PCWs, as copies of PPB's templates, and the leg set 28 is
    //     still a game-world body); a PCW pair rule reads these two for 11-13
    inline constexpr bool IsLimbRegionPart(std::uint32_t p) { return p == kPartArms || p == kPartLegs || p == kPartFeet; }
    inline constexpr bool IsLimbRegionWord(std::uint32_t w) { return LayerOf(w) == kLayer && IsLimbRegionPart(PartOf(w)); }

    // ── 5. WHO ANSWERS WHAT (so the answer is the same whichever mod HIGGS asks first) ──────────
    //   PPB:  any World Collider (28, 19, 20, 21, 22) × any World Collider → ignore · × a rig body (layer 56, parts 23 / 24 / 26 —
    //         after a rig asked for the interface; for a region's part, after a rig READ that region) → CONTINUE · × anything else
    //         → ignore. PPB never answers "collide".
    //         (v2: part 24 added at HavokWig's request; its own rule ignores 24 × others anyway.) (v3: part 22, her neck, after the opt-in.)
    //         (v4: parts 11 / 12 / 13 stand in PCWs only - PpbRigWorldAPI.h decides there: a rig body x a limb World Collider = the
    //         rig's pair rule, a stand-in x a stand-in = never. Since stage 2a parts 19 / 20 / 21 / 22 stand in PCWs only too, under the
    //         same rule: in a game world only the leg set, 28, still meets the rules above.)
    //   RIG:  rig × leg set / region → its own rules (row skip, own-body switch, wearer rule, HALF, the "she is down" guard) and
    //         `group == her ragdoll group` · any part-28 / 19 / 20 / 21 / 22 body it cannot place → ignore (v4: / 11 / 12 / 13 in a PCW).
}
