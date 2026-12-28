# Changelog

## 3.0.0

A rework of the whole mod. Everything is explained for players on the
[Nexus page](https://www.nexusmods.com/skyrimspecialedition/mods/186100); this list is the short, technical version.

### New

- **New skeletons.** Every capsule was placed again by hand: about 180 on women, 130 on men. Argonians and Khajiit have
  their own. New: Erin (both sexes), vanilla and RS children, werewolves. Races no longer have to be added by hand: every
  race on a standard XP32 skeleton is covered.
- **Havok body parts.** Breasts (soft or firm), butt, shaft, lips, eyes, openings and tails are real Havok bodies. They need
  no CBPC and no SMP, and each one can be switched off.
- **Private Collider World (PCW).** Each NPC near you gets a small Havok world on a worker thread, with her body, your hands
  and everything within 5 m in it. Full, Lite or off. It tests itself at the main menu before it switches on.
- **World Collider.** A simple stand-in body per NPC, fitted to the armour she wears, for physics hair and cloaks to rest on.
- **Support for Havok Converter**, which turns SMP hair and cloaks into Havok bodies that live in the PCW.
- **Wind, water, spells, shouts, breath and arrows** move tails, and Havok Converter's hair and cloaks.
- **The player's shaft** is a physics body: grab it, hold it, move it.
- **OCum, Squirt FX and OStrands** can be triggered by touch, outside of scenes.
- **Self-test.** `PPB CHECK` at the start of the game, and the console command `ppbcheck`.
- **`PPB_Settings.ini`.** One file for players, explained line by line. Changes work while you play.
- **Child guard.** PPB finds NPCs who are children although the game does not say so, and keeps every adult feature away from
  them. Add your own in `PPB_ChildGuard.ini`.

### Changed

- **Shape comes from the BodySlide files** and the sliders, not from the drawn mesh, so a dressed or sitting NPC fits too.
- **Joints follow the drawn body:** collarbone, pelvis, waist and thigh tops.
- **Heels:** the body now follows Heels Fix in furniture and on scaled NPCs. The "helicopter" bug is caught and corrected.
- **Equip gesture:** 0.5 seconds instead of 1, and the body part next to the right one is accepted too.
- **Push, shove, trip:** only NPCs in front of you react, and not one who has just been teleported to you.
- Words: *shove* = she stumbles, *trip* = she falls.
- **Children** on a PPB skeleton can be touched and pushed. Nothing else works on them.

### Fixed

- **Crash or freeze when undressing an NPC by hand** ([#2](https://github.com/Telord72612/Precision-Physic-Bodies/issues/2)).
  The piece was taken off twice. It is now removed once, after your other hand has let go.
- **`PPB.log` flooded by the get-up probe** ([#1](https://github.com/Telord72612/Precision-Physic-Bodies/issues/1)). The probe is
  off by default now (`pushStepLiftProbe`).
- A permanent freeze between SKSE VR's task list and RaceMenu's threads (`SkseVrTaskQueueFreezeFix.dll`, an install choice).
- HIGGS's "dropped object" mark stayed on a living NPC and could cost her health (`bHiggsDropTagFix`).
- NPCs who moonwalk after a fall because another mod froze them with `SetDontMove`.

### Touch API: build 20106 -> 20112

Nothing was removed or moved. A plugin built for 2.2.0 keeps working, but read "Coming from 2.2.0" in
[docs/16_Public_Touch_API.md](docs/16_Public_Touch_API.md#12-what-changed-by-build).

- **Six answers** describe a touch: who, where (two of them), with what, how long, special.
- **New names.** Spots are named in plain words with the side first: `Left Forearm`, `Upper Lip`.
- **New bytes** in the contact: area, child, side, choke, part, depth, shaft state, source part, gentle / firm.
- **New methods** 16-33, among them `AreaName`, `IsAdultActor` and `IsChildActor`.
- **New events:** `PPB_ChokeStart` / `End`, `PPB_EyeTouch`, `PPB_ShaftState`, `PPB_CumFire` / `CumHit` / `CumDone`, `PPB_Squirt`,
  `PPB_Strokes`.
- **New source:** the fluid (9), with `wand` 2 = no hand.
- **New Papyrus functions,** from `GetContactArea` to `GetActorFromId`.
- The guides are new. The old examples cut PPB's texts with `StringUtil.Split`, which drops empty fields. If you copied one, use
  the `Field` function in [INTEGRATION.md](INTEGRATION.md).

## 2.9.0 (Beta)

A beta for testers, 1 November 2026: the first PCW, the first Havok breast, the captive moonwalk fix, werewolves and Erin.
Notes: [release page](https://github.com/Telord72612/Precision-Physic-Bodies/releases/tag/V2.9.0-beta).

## 2.2.1

- The player's shaft collider is on by default.
- Body capsules make no impact sound.
- Hand colliders come back after loading a save made during a scene.
- CBPC no longer shoves the player's shaft on a hand brush.

## 2.2.0

The repository was last synced at 2.1.0. This entry covers 2.1.1 and everything built since.

### Push and shove

Put a hand, a weapon or a held object against an NPC and she reacts like a body: she gives ground,
stumbles, or goes down.

**How PPB knows she is being pushed.** Not from your hand. For each trunk joint (COM, Spine0–2,
Neck, Head, and the thighs at the hip) PPB compares the Havok body with where the current animation
wants that joint. The gap between the two is the push. Every joint lags its animation a little even
when nobody touches her, so that resting lag is learned per actor and frozen the moment a probe
comes within reach, because a baseline must never absorb a push.

Sources are the hand boxes, HIGGS's own palm box, drawn weapons and held objects. The player's head is
a touch source only and never pushes.

- **Walk.** A steady press walks her back through the engine's own movement planner. The speed
  follows the live push, ramping up as you press harder and slowing to a stop as the pressure goes.
- **The ladder is measured as travel.** From the moment a push starts, PPB tracks how far each joint
  has been driven *beyond* what her own walk carried it. Walking back therefore never counts as more
  push. Shipped bars: **10 u walk · 20 u stumble · 35 u knockdown**, with the head and neck at
  **10 / 30 / 40** because they swing furthest for the least effort.
- **Stumble.** The vanilla stagger, turned to match where the push acts on her. Pushed from the
  front or side, she stumbles back. Pushed from behind, she stumbles forward.
- **Knockdown.** Ragdoll onset goes through the engine's own knock (`AIProcess::KnockExplosion`), which
  flips her into the ragdoll state within ~24 ms and hands her straight to PLANCK. Across 38 recorded
  knockdowns the older graph-driven onset spiked body speed to ~7,000 u/s and could launch her. This
  one peaks around 220 u/s, and she falls from where your hand is.
- **Leg sweep.** Lift **both** feet above her own standing height with a hand or a weapon and she goes
  down. Height is measured from each actor's own rest, so heels are accounted for. One leg up with
  the other planted does not trip her. After she gets up, the floor re-arms within 0.6 s even if
  you keep sweeping.
- **Equip settle.** For 0.25 s after a hand equip or removal nothing reacts, and her height afterwards
  becomes the new floor. Putting heeled boots on her does not read as a lift.

**When nothing fires:** she is fighting, in a kill move, or busy in furniture. "Busy" is her
*body's* sit state (sitting, getting up, sleeping, waking), not the furniture reservation she holds
while walking to a chair or after leaving it. An NPC leaning on a wall, rail, bar or counter is
braced, so she can't be pushed but can still be swept. Conversation is not a gate. An NPC whose idle
animation owns her movement can't be walked by the engine, so she stumbles or goes down in place.

Every outcome is its own switch — see *Feature switches* below.

**The push event.** Each reaction is published to other mods as `PPB_PushReaction`, strArg
`"<kind>|<NPC name>|<hand>|<slot>|<child>|<leftTwin>|<afterShove>"`, sender = the NPC. The hand and
capsule fields name what did it, and `afterShove` marks a knockdown that follows a stumble (one fall,
not two). The kinds are:

- `push`: she walked back
- `shove`: she stumbled
- `dropped`: a shove knocked her down
- `sweeped`: her legs were swept

It is sent on the main thread, only after the game accepted the reaction, once per reaction. This is
what lets VRTouchEvents narrate a push to SkyrimNet. `PPB_PushPress` is the early signal: the push
reading crossed a low bar under a live press, before any walk, so a narrating mod can hold a touch
line that might be the start of a push. See INTEGRATION.md §2b.

### Children and mannequins are never touched, pushed or dressed

Skyrim.esm's own child races point at the **adult** skeleton files, so PPB's race catch-alls used to
give children PPB bodies on any load order without a children overhaul: touch contacts, push,
knockdown and hand equip all applied to them. Now:

- **The race map's broad keys skip child races and mannequins.** These are `femaleModelContains`,
  `maleModelContains`, `npc` and `npcName`. The launch log counts the skipped races. An explicit
  `race =` line still applies (for a dedicated child skeleton later).
- **Every interaction layer refuses them anyway:** touch contacts, push reactions, press signals and
  gestures, whatever skeleton they ride.

### Hand gestures (moved into PPB from the VRTouchEvents DD-ZaZ AddOn)

The gestures run on PPB's contact stream, so the plugin that owns the sensor now owns the detection.

- **Press to equip.** Hold a piece of armour, clothing or a device against the matching body part for
  about a second, then let go. The *release* fires the equip; the dwell only arms it. Works for
  ordinary gear and for Devious Devices, ZaZ and Diary of Mine devices. Each device's body site comes
  from its framework keywords, so a gag wants the mouth and a cuff wants the wrist.
- **Two-hand undress.** Grab the same worn piece with both hands and pull. The trigger is the moment
  HIGGS's grab snaps back to your controller, and the piece lands in the pulling hand.
- **Fingertip plug extraction.** Hold a fingertip at an occupied orifice for a second to work the plug
  loose into your hand. A worn chastity belt is the lock. Devious Devices unlocks go through DD's own
  round trip, with a settle wait so DD cannot delete the device out of your hand.
- **Refusals instead of silent swaps.** An occupied biped slot refuses the equip (`bSlotOccupiedRefuse`),
  and a device is refused when ordinary clothing covers its own region (`bClothingGate`, per region:
  gloves block wrist cuffs, a cuirass does not). Framework devices never block each other. A refused
  piece falls.
- **It stays on.** Ordinary gear is equipped with the engine's prevent-removal flag. Generic NPCs
  are held by a pool of optional quest aliases (`PPB_HoldPoolQuest`) so a cell respawn can't reset
  them. `OutfitGuard` detours `Actor::HasOutfitItems` so a pooled NPC you undressed isn't re-issued
  her outfit. The detour fails closed: it installs only on a whitelisted prologue. SeverActions
  followers with an active outfit preset or lock get the change recorded into SeverActions.
- **No on-screen messages** by default (`equipNotify 0`, `undressNotify 0`).
- **Refusals are published** as `PPB_GestureEquipRefused`, with the reason (`slot`, `clothing`, `place`
  for the wrong body part, `refused`), what blocked it, and where it was aimed, so a narrating mod can
  say *"her feet were already covered"* instead of treating a failed equip as a touch.
- **An early grip signal:** `PPB_GestureUndressGrip` / `GripEnd` fire when ONE hand grabs a worn
  piece, in the same frame as the grab's contact, so the first half of an undress is not narrated as
  a grope.
- **Undress Ends carry a reason** (`done`, `letgo`, `actor`, `gone`, `gate` with the gate's sentence,
  `paused`, `disabled`). A pause or disable mid-pull sends its End. If a finished pull's removal
  fails, a second End says `ripfailed`.
- `PPB_GestureGearEquipped` gains `ordinary` (plain clothing versus a ZaZ / Diary of Mine restraint)
  and `locked`.
- **Equip and removal checks wait longer (3.5 s),** so a slow Devious Devices chain is not reported
  as a refusal while the device is going on.
- **The locked-device message no longer lies.** When the key is held but Devious Devices still
  refuses (a quest or block-generic device), it says *"That device will not come off."* instead of
  *"you don't have the key"*.
- **Without the DD/ZaZ AddOn,** a plug is refused under a worn chastity belt that does not permit
  that orifice.
- **An event bus for consumers:** `PPB_GestureUndressArm/End`, `PPB_GesturePlug`,
  `PPB_GestureDeviceEquipped`, `PPB_GestureGearEquipped`, `PPB_GestureClaim`, and inbound
  `PPB_GestureSetPaused` / `PPB_Native.SetGesturePaused`. Documented in `src/PpbTouchAPI.h`.

### The player's head, and the kiss

- **A head box that rides the headset.** VRIK builds your body from the HMD with fixed proportions, so
  standing taller than the rig makes the head *bone* top out below your real eyes. No fixed offset can
  correct a posture-dependent gap, so the box follows the headset itself.
- **A touch source of its own:** `kSourceHead = 8`, with `sourceName` `"face"`, `"head"` or `"mouth"`
  (a small probe on the lower front of the face). A head contact never reports an interior
  sub-region, and only the mouth can reach the vaginal/anal openings.
- **The kiss.** The mouth probe meeting her upper lip raises `PPB_MouthLips` with strArg
  `"R|LIPS|HEAD"`, `numArg` 1 at the start and 0 at the end. Entry is 2.2 u, exit 3.2 u, so it holds
  steady instead of flickering on and off. A kiss is lips only and can never open her mouth.
- `GetBuildNumber()` → **20106**:
  - 20102: the head source
  - 20103: the kiss
  - 20104: the push event
  - 20105: refusals, grips, End reasons, pusher fields
  - 20106: children/mannequins excluded, `PPB_PushPress`, `afterShove`, `locked`, longer checks

### Genitals

- **Futa.** The genital rig now extends to females wearing a futa schlong (TNG Gentlewoman,
  TRX-ERF). Both meshes are skinned to the standard genital chain the female skeleton already
  carries. The gate is visible geometry parented under that chain, never slot 52, because a slot is
  only a claim and would give phantom contacts to anything else worn there. Ships on. ⚠ Not yet seen
  in VR: the author has neither mod installed, so reports are welcome.
- **CBPC schlong `maxoffset` 1.5 → 4.** The erect state extends fully instead of the tip folding back
  into itself.

### Scenes

- **NPC-vs-NPC OStim scenes** (`ostim_thread_start/end`) and **SexLab** (`StartSexLabAnimation` /
  `AnimationStart`) now gate as well. Overlapping scenes are counted, not latched.
- `sceneMode 2`: during a scene the bodies go **keyframed** instead of non-colliding. Collision stays
  on, so touch and engine-verified contacts keep reporting. PLANCK restores dynamic motion whenever it
  re-adds a ragdoll, so the gate re-asserts at 2 Hz and compares state before writing.
- **Crash at scene end fixed.** The mod-event sink runs on its own thread and the actor's 3D can be
  mid-rebuild at `ostim_end`, so the gate is queued to the task interface and checks the body's
  world before touching it.

### Feature switches — `PPB.ini`

A new hot-reloaded file (edits apply within about a second):

| key | section | controls |
|---|---|---|
| `bSlotOccupiedRefuse` | `[Equip]` | occupied slot refuses a gesture equip |
| `bClothingGate` | `[Equip]` | clothing blocks a device on its region |
| `bPushShove` | `[Features]` | the whole push system |
| `bPushWalk` | `[Features]` | push walk |
| `bPushStumble` | `[Features]` | push stumble |
| `bShoveRagdoll` | `[Features]` | shove knockdown (with stumble on, a hard shove stumbles instead) |
| `bFeetLift` | `[Features]` | leg sweep knockdown |
| `bEquipGestures` | `[Features]` | equip / undress / plug gestures (read at load — restart) |

Each switch is ANDed with its tuning knob and defaults to ON when missing. The FOMOD installs the
matching variant: 33 generated `PPB.ini` files selected by flags, so choices that share one file
can't overwrite each other. `PPB.log` prints the effective answer on the `PPB FEATURES:` lines.

### Also

- HIGGS's own hand box is now touch probe 5, the palm. An open hand pressing her registers even when
  no finger box does.
- A heel change now re-latches the feet reference even while a hand is on her. Contact may freeze a
  *measurement*, never the *invalidation* of a reference that just became wrong.
- A contained exception in the per-actor pipeline now logs which step threw and on whom.
- `RAGFRAME` (`ragFrame 1`): a read-only 31-frame receipt around every knockdown, for diagnosing
  ragdoll onset. Ships off.
- Release builds ship with logging at level 0 and every diagnostic off.

## 2.1.0

### Havok collision was breaking OStim scene alignment

Reported as: scenes misalign, actors sit wrong, "weird stuff" during OStim. The cause was PPB's own
collision. Two actors in a scene are meant to occupy the same space; every PPB body between them was
pushing back, and the CharacterBumper — a 20u x 76u capsule whose entire job is shoving characters
apart — was doing it hardest.

Between `ostim_start` and `ostim_end`, every PPB body now goes non-colliding on **NPCs and the
player** (12 slots + 6 left twins + CharacterBumper each), and is restored on scene end. Only the
collide bit flips: nothing is moved or removed, so pose, constraints and capsule geometry are
untouched and the restore cannot strand a body.

**Touch detection is unaffected.** The touch API measures live capsule *geometry*, not collision, so
contacts, named body parts and everything consumers read keep working throughout a scene. Only
engine-narrowphase verification (`src=ENG`) pauses.

This is deliberately a blunt instrument — during a scene nothing can physically push anything. A
selective version (ignore actor-vs-actor, keep player-hand-vs-NPC alive) is the next step.

### The 19th body

The skeleton carries nineteen collision bodies. PPB drove eighteen. `CharacterBumper` was never
touched by any part of the sound system — and it sits on collision layer 30, outside PLANCK's
biped-pair sound mute as well, so it fell through both silencing mechanisms at once. It is now
stamped with the same quiet material as every other body.

### Male genital chain was never scanned by the touch API

`kind == 2` (the GEN chain) was unreachable at the shipped default: the loop bound read
`ApiHairTarget() ? 3 : 1` while the comment above it said "GEN (always)". Every `shaft (...)`
contact has been silently impossible since the GEN rig shipped. Found by the VRTouchEvents author.

### The raw contact stream dropped contacts silently

Raw timed its dwell on the *exact capsule* and restarted the timer whenever the nearest one changed.
In a dense cluster the nearest flickers every tick, so the timer never survived its own gate and the
contact was dropped with no event, no snapshot entry and no log line. The denser the region, the
more certain the drop — it hit the intimate ladder and the chest hardest. Raw now behaves as
INTEGRATION.md always described: the capsule GROUP is the dwell identity, per-capsule time
accumulates, and the reported part is the one dwelt on longest. Raw Start/End now log.

### Also

- Player genital collider is a touch-API source (`kSourceGenital = 7`), naming which part of him
  made contact — `"shaft"` or `"tip"`.
- Erection level published on every contact in `_reserved[0]` (0 absent, 1 = flaccid, N = N-1).
- Male sub-regions corrected: a male anal touch published `kSubVaginal*` and `orificeKind = 1`
  (vaginal). Now `kSubAnalOpening` / `kSubAnalDeep` with `orificeKind = 2`.
- Genital features are gated on actual exposure (TNG slot 52). Without a schlong, or with trousers
  on, no genital rig and no collider exists — previously the dormant SOS bones in every skeleton
  meant a phantom collider on load orders with no schlong mod at all.
- `GetBuildNumber()` → **20100**. Feature-detect on `>= 20000`.

## 2.0.0

### Males

Three hand-dialled male skeletons — human, Khajiit, Argonian — join the four female ones. Male NPCs
are driven and reported like anyone else, with per-race head layouts (snout, jaw, crest, horns) and
their own COM ladder. Part names are sex- and skeleton-routed: **read the name strings, do not assume
the female reference map**.

⚠ The old "males always answer `IsDriven() == false`" rule is gone. Gate male fallbacks on the build
number, not on sex.

### Front neck

A dedicated front-of-throat capsule on every one of the seven skeletons — a real choking target,
distinct from the neck proper.

### Genital collision

A 4-capsule chain over the schlong bones, plus **GenBend**: touching drives erection up, holds, then
decays, negotiated with SPS's own arousal erections so whichever is higher wins. Requires TNG + SPS.

⚠ **SPS is incompatible with HDT-SMP Flex** and will crash on load — see the README. Not a PPB bug,
but PPB is what sends people to install SPS.

### Quieter contacts

Every PPB capsule — bodies, heads, wigs, tails, genitals, both sexes — is stamped with a quiet
material so contacts do not play the dirt body-fall thud.

## 1.4.2

### The ghost weapon is dead (sheathed weapons no longer touch anything)

Reported as: equip a weapon, leave combat stance, and the empty hand still pushes SMP hair and
tails around and fires touch contacts — as if the blade were still there. It was. HIGGS keeps its
weapon collision body alive on the controller when you sheathe; its own "collision disabled" flag
is a convention that PPB's custom collision layer never consulted, so the invisible body kept
colliding with every PPB capsule at full force.

Fixed with three stacked layers, all shipping on:

1. **Contact reporting is weapon-drawn-gated** (`apiWeaponDrawnOnly`) — no phantom weapon
   contacts to the Touch API or consumers (VRTouchEvents etc.) while sheathed.
2. **HIGGS's weapon collision is switched off while sheathed** (`weaponSheathedColOff`) and
   restored the instant you draw.
3. **Havok-level pair rejection** — while sheathed, any collision pair of (weapon body) × (PPB
   capsule) is refused at the collision filter itself, so the ghost cannot push anything.

Verified in VR: stance flips near SMP-rigged NPCs — capsules still, log silent while sheathed;
drawing restores blade collision and contact reporting instantly (both engine-narrowphase and
geometric attribution confirmed live).

### No more CTD on outdated PLANCK installs (0.7.1 vtable compat)

A reported on-load crash in `activeragdoll.dll` decoded to a vtable mismatch: PLANCK reordered
its plugin interface between 0.7.1 and 0.8.x, so on an old install PPB's first settings call
jumped into unrelated memory. PPB now reads PLANCK's build number (the one slot stable across
layouts) and routes every call through the matching layout — 0.8.x and 0.7.x both work, and
builds older than 0.7.0 are refused with a log warning instead of a crash. You should still
update PLANCK to the current Nexus release (0.8.1).

### Surrendered NPCs keep precise touch

The 1.4.1 combat loosen (`pivGuardCombatLoose`) applied to any NPC flagged in-combat, including
one who had surrendered with her weapon away — degrading capsule fit exactly when you might
touch her. The loosen now requires the weapon actually drawn; it returns the moment she re-draws.

### Diagnostics

New `WPNSTATE` receipt (under `apiLog 1`): weapon drawn state, HIGGS collision-disable state,
and hilt-to-palm distance at ~2 Hz — the instrument that solved the ghost weapon.

## 1.4.1

### Per-NPC head fitting finally works (the random-skull bug)

Reported as NPCs spawning with visibly wrong Havok head sizes — one skull ~150%. Three stacked
defects, all fixed:

1. **Any mesh could compete for the face landmarks.** The nose/chin UV walk admitted every
   readable mesh in the actor's tree; on some outfits a boots/body vertex pair won and hit the
   1.6x clamp. Candidates must now be **skinned to the head bone**.
2. **The real head was locked out.** The facegen path gated on the trishape's vertex count, which
   the engine reports wrongly (tens of thousands for a 3,832-vert head); the partition's count is
   the true one. Verified by dissecting facegen NIFs on disk: parts are small (mouth 141, eyes
   176, head 996–8464), and the old ≥500 floor excluded them all — so head fitting had silently
   never worked and the walk fell through to the clothing lottery above.
3. **Custom head parts could read a landmark from outside the buffer.** Head parts carrying a
   skin vertex map (some custom NPCs) could map one landmark index past the position block —
   heap garbage, a 116u "face", and a correct head thrown away by the sanity gate. Maps are now
   fully validated with an in-envelope fallback.

Verified in VR across mapped and unmapped head parts: three NPCs, three genuinely different
measured faces (x0.888 / x1.011 / x1.029), zero garbage candidates.

### Dismembered victims no longer hang in the air

The permanent PLANCK-ignore that protects severed-head props was applied to every DF/NGD-touched
actor — including real victims, whose only restore path was gated on a flag that never cleared.
A decapitated draugr could float forever. Victims now stay under PLANCK (the state the game is in
without PPB installed); only genuine head-clone props keep the permanent ignore.
`dgVictimPlanck` (ships 1) reverts to the old behaviour at 0.

### The synchronized "spasm" near two NPCs

Standing near two roughly equidistant NPCs made both twitch in lockstep ~1/s. The mouth-gate's
nearest-actor tracker flapped between them every second, and its phoneme writer dirtied the
tracked actor's facegen 90x/s even at a constant zero. Tracking is now sticky (a challenger must
be 20% closer) and phonemes write only on change.

### OStim / SexLab scenes

Hand colliders now suspend during scenes (`sceneSuspendHands`, ships at mode **2**: suspended in
third person, restored in first person so precise touch is kept where hands are
controller-tracked). First/third detection measures HMD-to-head distance — the engine's
`IsInFirstPerson()` never changes in VR. Addresses the scene-collision weirdness reports.

### Combat stretching

`pivGuardCombatLoose` (ships 1): PLANCK's constraint loosening — whose purpose is letting the
ragdoll MATCH the animation pose — is allowed on PPB actors while they are in combat, so extreme
combat animations no longer read as a stretched body. Capsule fit is intentionally traded away
only for the duration of combat.

### Also fixed

- HIGGS's hand collision shape was rewritten every frame; now once per body (hygiene).
- A re-scale sequence abandoned by walking out of range now re-arms on approach instead of
  waiting for a ragdoll rebuild that may never come (NPCs stuck with a low skull).
- Every silent exit on the re-scale path now logs a receipt.

### Hair coverage

+28 touch rigs: Valkyr HDT-SMP Hairstyles (all 6), Tullius SMP Hair (14), KS Hairdos SMP for Men
(7), and KS Lavender (wrongly skipped by the original census). 267 rigs total. The generator is
now maintained in-repo.

### Compatibility

- **Mu Joint Fix**: its FixHeight/AutoHighheel writes the same skeleton node offset PPB's heel
  handling reads — heel-offset errors on heeled NPCs. Disable `[FixHeight]` in MuJointFix.ini
  when running both.
- Note for scene mods: PPB touch capsules and OStim VR coexist as of this release; OStimVR's own
  `DisablePLANCKduringScenes` (its ini, defaults 0) covers the PLANCK half and is worth enabling.


## 1.4.0

### Touch API: sub-regions and a depth ladder

The touch API reported a coarse **region** (`Face`) and the exact **capsule** (`palate`). It now
also reports a **sub-region** in between (`In mouth`), plus a **depth** rung — and the sub-region
carries the override semantics that were previously only implicit.

Within the mouth and the intimate chain, sub-regions are ordered shallow to deep and each level
overrides the ones below it:

```
Face surface  <  Mouth opening  <  In mouth  <  Mouth wall
0 surface        1 opening         2 inside     3 deepest
```

The correction that motivated this: a **cheek or a chin is an ordinary face touch**. Those capsules
participate in mouth detection, but only *in conjunction* — the gate needs the palate and both
cheeks at once. A **palate** touch means something IS inside, and outranks any lip or cheek
reading. The **throat wall** outranks even the palate. The intimate chain follows the same shape.

**Additive only — nothing moved.** The interface is still revision 1: three methods appended at
the end of the vtable (`SubRegionOf`, `SubRegionName`, `SubRegionDepth`), three bytes taken from
`PpbTouchContact`'s reserved tail (`region`, `subRegion`, `depth`), and three Papyrus natives
added (`GetContactRegion`, `GetContactSubRegion`, `GetContactDepth`). A plugin built against the
previous header still runs unchanged.

The mod-event string is **deliberately unchanged** at four `|` fields, because consumers are told
they may split on the first three. `apiSubRegionInEvent` (ships **off**) appends the sub-region as
a fifth field for authors who opt in.

### Tail contacts were always three segments, not one

`tail (base)` / `tail (mid)` / `tail (tip)`, computed as equal thirds of the chord chain — so
"tip" means the same place on a 4-chord foxtail and a 14-chord fluffy tail. This shipped with the
tail work; only the documentation was wrong.

### New: developer integration guide

`INTEGRATION.md` — how to consume the API from Papyrus (events or natives) or from an SKSE
plugin, with the coverage contract, the dwell gates that explain "why am I seeing nothing", and
the gotchas. Alongside it, `docs/PPB_Touch_API_Contact_List.xlsx`: all 107 capsules with their
region, sub-region, depth, dwell and override behaviour, generated from the source tables and
verified against the shipped DLL.

### Fixes

- The public header and `PPB_Touch.psc` both documented `apiHz` as defaulting to 20/s; it ships
  at 4/s. Corrected — a wrong number in a public contract is one modders build against.
- The published capsule record carried three invented knob prefixes (`capForearm`, `capUpperarm`,
  `capSpine`); the real keys are `capFore`, `capUpper`, `capSpine0`. Anyone following the record
  to tune a forearm capsule was editing a key the plugin never reads. Corrected, and the
  generator now verifies every cited knob against the shipped tuning file.

### Post-review fixes (from live VR verification, 2026-07-31)

- **Grab mutes the weapon** vs the grabbed actor — a hand holding an NPC's limb no longer
  reports phantom weapon contacts on her from the weapon riding that grip.
- **Blade radius capped** (`apiWeaponRMaxU 6`) — broad weapons carry the blade *plane's*
  breadth as their bound radius (an axe reads 23u); uncapped this read deep phantom contacts
  from mere proximity. Every weapon still self-describes (collision shape → form bound →
  grip point); the cap only ceilings the radius.
- **Throat wall requires the palate as witness** — the priority promotion let an *outside*
  neck press claim `Face(throat wall)`; it now only wins while the probe is also within
  deep-palate range (the mouth gate's own inside/outside asymmetry).
- **Digest exit grace** (2 ticks) — kills the End/Start ping-pong at region boundaries that
  one-tick dwell exposed.
- **Held-hand index exception** — a holding hand's palm/fist stay muted (grip noise) but its
  index reports while VRIK reads it extended, so a weapon hand can still poke and two-hand
  interactions stay two streams. `apiSuppressHeldHand 2` = strict full mute.
- **Keep-last-nonempty source names** — End events no longer print `OBJECT:` with no name on
  the release tick.
- **Mouth gate events** — `PPB_MouthLips` / `PPB_MouthEnter` / `PPB_MouthThroat`,
  edge-triggered, the authoritative "in her mouth" signal.
- Plugin version now reports 1.4.0 (was stale at 0.1.0 since the first build);
  `GetBuildNumber` → 10400.

### ReShape never fitted head capsules on most NPCs (2026-08-01)

Head collision was silently stuck on the generic baked face for a large share of NPCs, so
reaching for someone's face could miss it by a couple of units.

The head is the one capsule slot whose children are **baked, with no knobs** — the ReShape head
ratio is their only driver. That ratio returns exactly `1.0` for an actor who has not been
measured, and the apply is gated on `ratio != 1.0`. So an unmeasured NPC does not get a *rough*
head fit; she gets **no head write at all**, with nothing logged, because nothing failed.

What kept her unmeasured was the gate in front of the sampler, which used `Actor::IsDead()`.
That predicate is **true for `kRestrained`-class states**, so live NPCs read as corpses and were
refused — intermittently, since the state comes and goes, which is why this looked like "ReShape
randomly stops working" rather than a gate on a predicate that lies. In one session it reported
every actor present as dead and latched nothing at all for four minutes.

Now uses `GetLifeState()` (`kDead`/`kDying`), which is what the finger-rig code already used after
hitting the identical trap. The crash protection that motivated the original check is unchanged:
real corpses still match, and dismembered actors were always caught by the dismember guard, which
was the actual crash vector.

### Internal (2026-08-01)

- **`ReadJointWorlds` null-guards its out-params consistently.** Three of five were guarded and two
  were written unconditionally, which is invisible at the call site; a new caller passing `nullptr`
  for one of the unguarded pair took an access violation. All are guarded now.
- **Receipts for silent stalls.** A re-scale sequence could arm and then sit indefinitely without
  logging — three early returns on that path emitted nothing, and one stall lasted 3m40s. The grab
  gate now says so.
- **The heel receipt no longer asserts what it has not checked.** It claimed "the node offset
  persists" from *above* the line that reads the offset, so it printed that every 10 s while the
  offset was zero and no bias was armed. It now reports the measured value and distinguishes
  "bridging a Heels Fix refresh" from "Heels Fix dropped the offset and did not re-add".

## 1.3.0

### HDT-SMP Flex support

PPB previously refused any SMP engine announcing plugin interface 1.x — which is every HDT-SMP
Flex build. Two independent problems had to be fixed:

**The plugin link.** Interface 1 and 2 are identical in everything PPB touches (same
`PluginInterface` vtable, same event structs, same Bullet 3.24) *except* the listener base class:
v1 uses `hdt::IEventListener<T>` with `onEvent` at vtable slot 0 and no virtual destructor, while
v2 uses `RE::BSTEventSink<T>` where slot 0 is the destructor. Handing a v1 engine a v2-shaped
listener would make it call PPB's destructor once per physics step, so the version gate was
correct and stays — 1.3.0 adds a properly v1-shaped listener behind it instead of loosening it.
Knob `fsmpFlexCompat` (default on).

**Bone names.** The two engines rename armour-carried physics bones differently:

| engine | renamed bone |
|---|---|
| Faster HDT-SMP | `hdtSSEPhysics_AutoRename_Armor_XXXXXXXX <orig>` (space) |
| HDT-SMP Flex | `hdtA_XXXXXXXX_<orig>` (underscore; `hdtH_` for head parts) |

PPB matched only the space form, so on Flex **every** tail and wig table silently failed to
resolve and no rig was ever created. Both schemes are now handled; Faster HDT-SMP behaviour is
unchanged.

### Push follows your hand, not the table order

The chords allowed to push SMP bones were the first *N* in table order — which is authored
root-first. On a 200-chord wig that meant chords 14–199 could never push, wherever you touched.
The same *N* chords are now selected by proximity to your hand. The count is unchanged, so the
cost is unchanged.

### Garment-rig budget

`npcRigRangeU` (700 u ≈ 10 m), `npcRigRangeHystU` (100), `npcRigMaxActors` (2). Only the nearest
*N* NPCs carry hair/tail rigs; a nearer NPC evicts a farther one. There was previously **no
distance limit at all** — any ragdoll-driven actor could take a slot, and a dense wig is 85–200
independent dynamic Havok bodies, never sleeping, keyframed every frame on the main thread.

### HIGGS poke fix

HIGGS plays a finger-close animation near any grabbable, curling the hand and defeating PPB's
finger colliders — the most common "poking does nothing" report. PPB now sets HIGGS's
`SelectedCloseFingerAnimMaxHandSpeed` to `-1` through **HIGGS's own settings API**: your
`higgs_vr.ini` is never modified and every other HIGGS setting you tuned is untouched. Re-applied
after each game load, because HIGGS re-reads its ini. Knob `higgsPokeFix` (default on).

### Capsules and the touch API

15 new collision capsules (upper/lower back, 11 internal pelvic sensors), bringing the named set
to **107**. The full map ships as [`docs/capsule_api_names.md`](docs/capsule_api_names.md) and
[`docs/capsule_body_part_map.json`](docs/capsule_body_part_map.json) so other mods can resolve a
contact to a body part. Both are generated from the plugin's own table and verified against the
shipped binary, so they cannot drift from the code.

### Tail + wig on the same NPC: both now push

The push targets travel through a per-actor staging buffer that held 14 slots. M'rissi's foxtail
is the one table that legitimately claims all 14 by itself — so with a covered wig on the same
actor, the wig collided but never pushed and her hair sat dead. The stage is now 28 slots
(a max-sensor tail plus a max-sensor wig, both in full), and the three previously hand-
synchronized copies of that size are now one shared constant (`FsmpLink::kMaxPushTargets`) so
they can never drift again. Per-rig publish counts are unchanged.

### FOMOD: hair and tail rigs are now an install-time choice

A new first installer page, "Performance", offers SMP hair & tail collision **On (recommended)**
or **Off**. Off installs a tuning file generated from the canonical one at package time,
differing by exactly `npcFollower 0` — for machines without the headroom. Reversible any time by
editing that one line (live, no restart).

### Fixes

- **Runaway finger colliders.** They could follow a stale HIGGS hand anchor away from the hand —
  measured at 272 u (~3.9 m) in normal play and 7112 u (~100 m) at a world load. A velocity clamp
  cannot catch this, because a body that tracked the wrong target *perfectly* has zero velocity;
  the fix is a position leash against the skeleton hand node plus a snap-home recovery.
  Knob `handBoxLeashU` (30).
- **Finger-rig churn.** The rig was destroyed and rebuilt on ~1 % hand-scale jitter — 60 rebuilds
  in 25 minutes in one log. Each rebuild starts collision-off for 100 ms, so touches were being
  silently eaten. Now zero in a full session.
- **`handBoxRebuildFrac 0` meant 2 %**, i.e. *more* aggressive than the default, instead of "off".
- **Log spam.** `touchProbe` and `npcFingerLog` both shipped enabled. The latter logs one line per
  chord per second, which an 85-chord wig turned into 57 lines/sec and a 954 KB log in 9 minutes.
  Both now ship off.
- **Removed two dead SMP config files.** PPB shipped `configs.xml` (a pre-4.0 format neither engine
  reads) and `userConfigs.json` (Faster HDT-SMP's *user* settings file). On a fresh install the
  latter would have silently overridden the user's skeleton budget, first-person physics and
  culling distance.

### Internal

Build-time guard against a generated hair table exceeding `kMaxChords` — the largest sits exactly
on the limit, so a regeneration was one table away from overflowing every per-rig array.

### Verification status

Honest reporting, because not all of this got equal testing:

| item | status |
|---|---|
| SMP Flex link + bone names | **verified in VR** — tails and hair physics confirmed working on Flex |
| Runaway colliders, rig churn | **verified** from before/after session logs |
| Garment-rig budget | **log-confirmed** (correct eviction, no thrash), not judged by feel |
| Contact-ranked push | **partly verified** — multi-bone chains respond; no deliberate tip-vs-root A/B yet |
| HIGGS poke fix | **built, not yet exercised in VR** |

A performance drop was reported during Flex testing and is **not yet isolated**. Current evidence
points at the SMP engine's own preset rather than PPB — Flex was running 20 simultaneous actors
with 1323 collision objects while PPB's budget held it to 2 rigs — but PPB's own contribution has
not been measured. If you see it, `npcFollower 0` disables every PPB garment rig instantly and
tells you which side it came from.

---

## 1.1

PivGuard, pose-conform gate, capsule body-part map.
