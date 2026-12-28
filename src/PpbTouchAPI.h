#pragma once
#include <cstddef>   // offsetof - the reserved tail's byte map is static_assert'ed below (build 20108)
// ═══════════════════════════════════════════════════════════════════════════════════════
//  PpbTouchAPI.h — the PUBLIC touch interface of Precision Physic Bodies (PPB). Build 20112, 2026-12-27.
//
//  ══ THE API ══ ONE TOUCH = SIX ANSWERS. This screen is all of it.
//  Everything it does not name is "internal, kept for old readers": still filled, never moved, never removed, but
//  build nothing new on it. A new thing becomes a new VALUE in one of these rows, never a new field.
//
//   row        | read                        | it says
//   -----------|-----------------------------|----------------------------------------------------------------
//   WHO        | actorFormId                 | the touched person. The toucher is always the player.
//              | ContactIsChild(c)           | true: ten plain words ("Left Shoulder"), nothing adult, ever.
//   WHERE 1    | subRegion + ContactArea(c)  | SubRegion and Area. Take BOTH: subRegion alone holds chest and
//              |                             | upper back in one word. Depth is said here: mouth 3 steps,
//              |                             | vagina 3, anus 2.
//   WHERE 2    | bodyPart                    | the exact spot: "Left Nipple". (The callback and GetContacts
//              |                             | say "Chest(Left Nipple)", GetRawContacts the bare name.)
//   WITH WHAT  | sourceKind                  | 0 finger, 1 palm, 2 fist, 3 hand, 4 grab, 5 weapon, 6 held
//              |                             | object, 7 his penis, 8 his mouth / face / head, 9 FLUID
//              | wand                        | 0 his right hand, 1 his left, 2 (kWandNone) NO HAND: the fluid.
//              |                             | Never use it as an index before you asked `wand > 1`.
//              |                             | (Kinds 7 and 8 are no hands either; theirs reads 0, as ever.)
//              | sourceName                  | 5, 6: the thing's name. 7: tip / shaft / scrotum. 8: mouth /
//              |                             | face / head. 9: cum. A hand: "".
//              | ContactTouchWord(c)         | 0 no word, 1 gentle, 2 firm ("a firm hand"): how far the part he
//              |                             | touched moved from where it sat just before (each part its own two
//              |                             | bars; her breast by its whole swing). Her eye: his finger only, her
//              |                             | head moving = firm (an eye poke). A push, shove, knockdown or sweep by
//              |                             | that hand = firm. A short tap = gentle on its End. In furniture her
//              |                             | breast and butt are judged. Never a grab, a weapon, the fluid; 0 for a child.
//   DURATION   | durationS                   | seconds since it began, told again every 0.25 s.
//   SPECIAL    | the SKSE mod events below   | sender = the person it happened to (CumFire, CumDone: the player)
//
//   special       | event                                                  | in one word
//   --------------|--------------------------------------------------------|----------------------------------
//   equip         | PPB_GestureGearEquipped, PPB_GestureDeviceEquipped     | the piece, its slotMask, its force
//   equip refused | PPB_GestureEquipRefused                                | why, and what is in the way
//   undress       | PPB_GestureUndressEnd, <done> 1                        | the piece, its slotMask
//   plug          | PPB_GesturePlug                                        | in / out, by hand
//   choke         | PPB_ChokeStart, PPB_ChokeEnd                           | which hand
//   push          | PPB_PushReaction                                       | push, shove, dropped, sweeped
//   kiss          | PPB_MouthLips "R|LIPS|HEAD"                            | his mouth on her lips
//   shaft state   | PPB_ShaftState                                         | none, soft, rising, hard
//   climax        | PPB_CumFire, PPB_CumHit, PPB_CumDone                   | his: begins, lands, is over
//   squirt        | PPB_Squirt                                             | hers
//   eye           | PPB_EyeTouch                                           | a finger or a drop in the eye
//   strokes       | PPB_Strokes                                            | her clitoris strokes and deep hits, per 5 s
//
//   HOW TO GET IT. C++: AddTouchCallback (slot 07) = each touch as it begins, goes on and ends; GetContacts (03) and
//     GetRawContacts (08) = what touches now. Without C++: the mod events PPB_TouchStart / PPB_Touch / PPB_TouchEnd and
//     the script PPB_Touch. ★ Those two NEVER carry the fluid: there, take PPB_CumHit / PPB_CumDone.
//   AGES. PPB's child guard has asked for her and for the player before it tells you anything adult. It cannot know whom
//     YOU bring in: for everybody else (who stands near, who listens) ask IsAdultActor (slot 23; script: PPB_Touch.IsAdult).
//   WHICH BUILD: GetBuildNumber() >= kBuildFluid (20111) = the fluid can come and PPB_Squirt is sent; >= kBuildStrokes (20112) = PPB_Strokes is sent. Always >=, never ==.
//
//  ══ REFERENCE ══ from here on: the details, the exact event texts, and what is internal. Where it differs from the
//  table, the table wins.
//
//  Copy this single header into your project. It is deliberately self-contained: no
//  CommonLib types, no SKSE types beyond the messaging call you already make, actors are
//  addressed by FormID. Works from any SKSE library (CommonLibSSE, CommonLibVR, classic
//  skse64) because nothing here depends on one.
//
//  ── WHAT YOU GET ─────────────────────────────────────────────────────────────────────
//  PPB rebuilds NPC Havok bodies (female AND male since 2.0) as 12 body slots of named
//  collision capsules (~148 per NPC), live-fitted to each NPC's actual mesh. This interface reports CONTACT:
//  who was touched, where (named body part), by which hand, with what (finger / open palm
//  / fist / HIGGS grab / weapon / held object), how close/deep, and for how long.
//
//  Detection is pure geometry against bodies PPB owns (point-to-capsule-surface distance).
//  No Havok contact listeners are involved, so there is no physics cost to consuming this.
//
//  ── ACQUIRING THE INTERFACE ──────────────────────────────────────────────────────────
//  The same request/reply pattern HIGGS and PLANCK use. Any time at or after kPostLoad:
//
//      PPBAPI::PpbMessage msg{};
//      SKSE::GetMessagingInterface()->Dispatch(PPBAPI::PpbMessage::kGetTouchInterface,
//                                              &msg, sizeof(msg), "PPB");
//      if (msg.GetApiFunction)
//          g_ppb = static_cast<PPBAPI::IPpbTouchInterface1*>(msg.GetApiFunction(1));
//
//  A null GetApiFunction means PPB is not installed (or too old). A null return from
//  GetApiFunction(N) means PPB does not speak revision N — ask for a lower one.
//
//  ── VERSIONING CONTRACT (read this before extending) ─────────────────────────────────
//  * The vtable below is APPEND-ONLY. Methods are never reordered, removed, or changed
//    in signature. A revision bump adds methods at the END, or a new IPpbTouchInterface2.
//  * There is deliberately NO virtual destructor: slot 0 is GetBuildNumber, forever.
//    (The HDT-SMP v1/v2 split taught us what a destructor-at-slot-0 mismatch does: the
//    engine calls your destructor once per event. Not here.)
//  * PpbTouchContact is a fixed-size POD and is also append-only via the reserved tail.
//
//  ── COVERAGE CONTRACT (important) ────────────────────────────────────────────────────
//  PPB drives NPCs of mapped races, BOTH SEXES since 2.0: the human catch-alls (covering
//  elf/orc/etc on a typical load order), Argonian, Khajiit, Draenei (female), plus anything
//  the user adds to PPB_Skeletons_Added_Race.ini. Creatures and mannequins are NOT covered —
//  and neither is anyone at maleGeometry 0 or on an unmapped custom skeleton — all of whom
//  answer IsDriven() = false: route those to your fallback (e.g. CBPC), never assume.
//  ★ CHILDREN (build >= 20108; builds 20106-20107 excluded them entirely): a child on a PPB
//  skeleton IS driven, for TOUCH and PUSH only. Her contacts publish ONLY for the areas Head,
//  Face, Neck, Shoulder, Upper Back, Lower Back, Upper Arm, Forearm, Wrist, Hand, Knee, Calf,
//  Ankle and Foot, and only from the player's hand, weapon or held object - never his head (no
//  kiss) or genitals, never a tail / hair / genital chord. Every one carries the CHILD flag
//  (ContactIsChild / kTailChild): apply non-adult handling only. PPB never raises a mouth
//  stage, an orifice, an intimate / oral sub-region, a gesture, a genital rig or the
//  SetDontMove guard for a child, and never publishes a child's capsule ROLE.
//  ★ build >= 20109: nor the CHOKE signal (PPB_ChokeStart / PPB_ChokeEnd, kTailChoke) - never
//  for a child, a mannequin, a werewolf or a legacy skeleton (THE CHOKE SIGNAL, below).
//  ★ build >= 20110: a child's contacts speak the CHILDREN'S OWN LIST and nothing else - ten plain words
//  (ChildPart: Head, Face, Neck, Shoulder, Back, Arm, Hand, Knee, Lower Leg, Foot), in kTailChildWord and as
//  bodyPart ("Left Shoulder", "Back"). Beside the word stay only: AREA (one of the 14 above), SIDE, CHILD, the
//  hand, the distance and the time. The source is its kind alone (FINGER .. GRAB, WEAPON, OBJECT): on a child sourceName
//  is always empty - never the name of what he holds - and weaponClass, weaponEdge, engineContact read 0. slot / child /
//  leftTwin number the capsule under the word.
//  REGION, SUB-REGION, DEPTH, ORIFICE, PART, WHERE, STAGE, DEPTH %, SHAFT STATE and
//  SOURCE PART read 0 on a child, always (until 20109 a child's back said region "Belly", a shoulder "Chest");
//  slots 16 and 28 answer her word, 17 answers 0, 24-27 answer nothing. No event below is ever sent for one.
//  An actor whose age PPB cannot read is treated as a child. While the PLAYER is one PPB would call a child, every
//  contact follows these rules (the CHILD flag stands on all of them) and no event is sent. A contact that began
//  while the age still read ends with its End. Where the place is none of the ten, or his shaft or his head began it,
//  it says nothing from then on: bodyPart "", AREA, SIDE, slot, child 0, and the source reads HAND in every text, list
//  and script function. ★ One number is kept, in the native callback's End alone: its sourceKind is the one that
//  began the touch, so that you find the touch to close. Close it, say nothing.
//  Ask IsChildActor / IsAdultActor (slots 22 / 23) for an actor
//  WITHOUT a contact (an onlooker): PPB's rule is wider than the engine's own child flag.
//  Part names are sex- and skeleton-routed (male tables, beast-head tables); consume the
//  name strings, don't assume the female reference map on every actor.
//
//  ── THREADING CONTRACT ───────────────────────────────────────────────────────────────
//  * All interface methods are MAIN-THREAD ONLY, and cheap (snapshot reads).
//  * Touch callbacks fire on the MAIN thread, at most at the configured event rate
//    (apiHz, which SHIPS AT 4/s - it is a host knob, do not assume a rate). Do not
//    block in them.
//  * Papyrus: PPB also fires mod events (below) and exposes polling natives
//    (script "PPB_Touch"), both safe from any Papyrus context.
//
//  ── PAPYRUS MOD EVENTS — TWO STREAMS, pick the one that suits you ────────────────────
//  ★ Neither ever carries the FLUID (source kind 9), on any build: a listener may take any of these events for a hand.
//  DIGEST (recommended — grouped, dwell-filtered, one event per region visit):
//      "PPB_TouchStart"   numArg = surface distance in game units (negative = inside)
//      "PPB_Touch"        numArg = distance, re-sent at apiHz while contact holds
//      "PPB_TouchEnd"     numArg = the contact's total DURATION in seconds
//    BODYPART reads "Region(longest part)" e.g. "Face(cheek L)" (a CHILD's, build >= 20110: her plain word alone, "Left Shoulder"). One contact per
//    (actor, wand, REGION): wandering across five face capsules is ONE event, and the
//    part reported is whichever you spent longest on. Changing your hand pose mid-touch
//    (finger -> fist) does NOT restart it either; SOURCE reports the pose you held longest.
//
//  RAW (internal, kept for old readers; verbose — every capsule, every source class, no grouping):
//      "PPB_TouchRawStart" / "PPB_TouchRaw" / "PPB_TouchRawEnd"
//    Same strArg shape, BODYPART is the bare capsule name. Use this if you are building
//    your own aggregation. Host can disable either stream (apiEvents / apiRawEvents).
//
//  sender = the touched NPC (Actor). strArg is a '|'-packed string, split on '|':
//      "WAND|SOURCE|BODYPART|SKELETON"
//       WAND     ∈ L / R
//       SOURCE   ∈ FINGER / PALM / FIST / HAND / GRAB / WEAPON:<name> / OBJECT:<name>
//       BODYPART = the named capsule, side-prefixed on sided slots ("R BREAST R" never
//                  happens — centreline names carry their own side; limb slots get
//                  "L thigh rod" style prefixes). Unnamed children fall back to
//                  "<slot>.C<n>" so a touch is never silently dropped.
//                  ★ build >= 20108, a REBUILT PPB skeleton: the name already STARTS with its
//                  side word ("Left Upper Thigh", "Right Lower Breast") and NO "L "/"R " prefix
//                  is added. Never parse a side out of a name: read the contact's Side byte
//                  (ContactSide) or leftTwin.
//       SKELETON ∈ human / argonian / khajiit / draenei / werewolf (werewolf: build >= 20107)
//  ('|' cannot appear in item names in practice; split on the FIRST three '|' if you
//   want to be bulletproof against exotic OBJECT names.)
// ═══════════════════════════════════════════════════════════════════════════════════════

// ═══════════════════════════════════════════════════════════════════════════════════════
//  THE GESTURE EVENT BUS  (added 2026-08-27 with the gesture layer's move into PPB)
// ═══════════════════════════════════════════════════════════════════════════════════════
//  The touch API above answers "what is touching what, right now". These SKSE mod events
//  answer a different question: "a hand just DID something to a worn item." They are part
//  of the same published contract and change under the same rules.
//
//  All are SKSE ModCallbackEvents. sender = the ACTOR the gesture happened to (never the
//  player's hand, even when the player's hands did it). Fields are '|'-separated.
//  Consumers must tolerate EXTRA trailing fields: this bus appends, it does not renumber.
//
//  Every text field is '|'-free (PPB writes a '|' inside a name as '/'), so a payload can be
//  split on every '|'. Empty fields are empty strings, never missing.
//
//  THE API'S OWN (the table on top): GearEquipped, DeviceEquipped, EquipRefused, UndressEnd, Plug. The others here
//  (UndressGrip, UndressGripEnd, UndressArm, Claim) are helpers, internal, kept for old readers.
//
//  ── OUTBOUND ─────────────────────────────────────────────────────────────────────────
//   PPB_GestureUndressGrip     "<hand R|L>|<name>|<slotMask>|<isDD>|<class>|<capsule>"
//                              numArg = hand (0 R / 1 L)                        (build >= 20105)
//        ONE hand's HIGGS grab on this NPC landed on a worn piece — possibly the first half
//        of a two-hand undress. Sent in the same frame as that grab's PPB_TouchStart (right
//        after it), so a consumer can hold that hand's grab narration from the first frame.
//
//   PPB_GestureUndressGripEnd  "<hand R|L>|<name>|<slotMask>|<isDD>|<class>|<capsule>|<armed>|<reason>"
//                              numArg = hand                                    (build >= 20105)
//        Exactly one per Grip. <armed> 1 = the grip became part of an armed pull (UndressArm
//        fired while it was held — UndressEnd carries the outcome; this GripEnd can arrive
//        just before that End), 0 = it never did. <reason>: letgo (the hand let go or grabbed
//        someone else) · moved (the hand left that piece for 0.6 s; never while armed) · gone
//        (the piece is no longer worn) · paused · disabled.
//
//   PPB_GestureUndressArm      "<capsule>"
//        Both hands have taken the same worn piece and a pull is armed. A consumer that
//        narrates touches should SUPPRESS grab narration on this actor until End.
//
//   PPB_GestureUndressEnd      "<name>|<slotMask>|<done>|<isDD>|<capsule>|<class>|<reason>|<sentence>"
//        The pull resolved. ⚠ FIRES ON CANCEL TOO (done=0). The Arm/End PAIR is load-bearing —
//        a consumer that only handles done=1 will silence that actor for the session.
//        <reason> (build >= 20105; empty on older builds):
//          done       done=1 — the pull completed. The removal is queued a frame later.
//          letgo      a hand released the grab without the snap-back
//          actor      the grabbed actor changed mid-pull
//          gone       the actor or the piece went away, or the piece stopped being worn
//          gate       the DD/ZaZ removal gate refused; <sentence> = the gate's own words
//          paused     the gesture layer was paused while armed (PPB_Native.SetGesturePaused)
//          disabled   undressEnabled / equipEnabled / enabled was switched off while armed
//          ripfailed  ⚠ a SECOND End after a done=1: the promised removal did not happen
//                     (the actor went away, the gate refused on the re-ask, or the piece is
//                     still worn 3.5 s later — 2.5 s on build 20105). Undo whatever done=1 narrated.
//        ⛔ No End is sent across a save load: the layer resets silently at kPreLoadGame.
//
//   PPB_GesturePlug            "<in|out>|<name>|<class>|<siteMask>|<leftHand>"
//        THE PLUG GESTURE, both edges, and only the gesture:
//          "in"  a plug was worked into an orifice by hand and equipped
//          "out" a fingertip worked a plug loose (fires just BEFORE the removal)
//        PLUGS ONLY, across every device family. A device qualifies when its DD class is
//        one of the three plug rows (…DeviousPlug / …DeviousPlugVaginal / …DeviousPlugAnal),
//        OR when it carries no DD class at all but its site lands on an orifice — that second
//        arm is what covers ZaZ, Diary of Mine and zRavenous plugs, which have no DD keyword.
//        A gag or a vaginal piercing sits at an orifice SITE but is not a plug and does NOT
//        appear here; use PPB_GestureDeviceEquipped's siteMask for those.
//        <class> is the empty string for a non-DD plug — it genuinely has no class name.
//        <siteMask> is always real: both edges resolve it from the same source the gesture
//        used to find the plug in the first place.
//        A plug leaving by menu, key, or another mod's script does NOT appear here — by
//        design. This event means a HAND did it.
//        ⚠ "out" is emitted just before the removal, and Devious Devices can still refuse it
//        after that point for two reasons PPB cannot see without zadlibs (no class keyword in
//        zadDeviceTypes; GetWornDevice returning None). The common refusal — a quest or
//        block-generic device — is caught in PPB and emits nothing. So a rare "out" with no
//        removal behind it is possible; pair it against the removal, do not assume it.
//
//   PPB_GestureDeviceEquipped  "<name>|<class>|<locked>|<quest>|<siteMask>|<slotMask>|<force>"
//        A device with a Devious class was put on by the equip gesture (confirmed worn).
//        <force> 0 gentle / 1 firm / 2 forced, from the gesture's deepest press.
//
//   PPB_GestureGearEquipped    "<name>|<slotMask>|<force>|<ordinary>|<locked>"
//        Anything WITHOUT a Devious class was put on by the equip gesture (confirmed worn).
//        <ordinary> (build >= 20105): 1 = plain clothing/armour, 0 = a ZaZ / Diary of Mine /
//        other framework restraint (no Devious class keyword, but not ordinary gear either).
//        <locked> (build >= 20106): 1 = the item carries a lock keyword on either half — a DD
//        device whose class lookup failed lands in this event and keeps its lock here.
//
//   PPB_GestureEquipRefused    "<name>|<slotMask>|<reason>|<blocker>|<isDD>|<class>|<zone>"
//                              numArg = hand (0 R / 1 L)                        (build >= 20105)
//        A hand equip that did NOT happen. NPC wearers only. The item falls where it was let go.
//        <slotMask> = the held item's biped mask (a DD device: its worn half — same encoding
//        as GearEquipped). <reason>:
//          slot      a piece she wears holds a slot this one needs (PPB.ini bSlotOccupiedRefuse);
//                    <blocker> = that piece
//          clothing  the equip gate: a garment over the device's site, or a device already on
//                    one of its slots; <blocker> = it
//          place     it was pressed against a body part it does not go on for at least
//                    equipDwellS in total during the hold, touched her within the last second,
//                    and was let go without earning the right site. A casual drop never fires it.
//                    <blocker> is empty.
//          refused   PPB asked for the equip and it did not go on (checked at 1.2 / 2.5 / 3.5 s
//                    since build 20106 — twice, ~2.5 s, on 20105); <blocker> = the piece in its
//                    slot when one is found, else empty
//        <zone> = where it was aimed (slot / clothing) or where it was held (place), e.g.
//        "neck", "feet"; empty for refused.
//
//   PPB_GestureClaim           "<actor FormID>"
//        Bookkeeping: an equip or removal a consumer is about to see on TESEquipEvent is OUR
//        gesture, not a menu. Sent immediately before the unequip AND before every equip
//        attempt — including equips that later come back PPB_GestureEquipRefused "refused",
//        so a Claim alone is not proof anything changed.
//
//  ── INBOUND, the one event PPB listens for ───────────────────────────────────────────
//   PPB_GestureSetPaused       numArg 1/0
//        Stand the gesture layer down (a scripted scene placing hands must not read as a
//        grab). Equivalent to the Papyrus native PPB_Native.SetGesturePaused(bool), which
//        new callers should prefer.
//
//  ⚠ NOT a gesture event, but it travels this bus: PPB_GestureUnlocked, sent by
//    PPB_DeviceEquip.psc back to PPB with the freed device's FormID. It is an internal
//    round trip. Do not consume it and do not send it.
// ═══════════════════════════════════════════════════════════════════════════════════════

// ═══════════════════════════════════════════════════════════════════════════════════════
//  THE PUSH EVENT  (added 2026-09-12, build 20104)
// ═══════════════════════════════════════════════════════════════════════════════════════
//  "The player just pushed / shoved / knocked down / swept this NPC." One SKSE mod event per
//  reaction, separate from the touch contacts: a contact says a hand is ON her, this says
//  what the push DID to her. Same rules as the gesture bus above.
//
//   PPB_PushReaction           "<kind>|<NPC display name>|<wand R|L>|<slot>|<child>|<leftTwin>|<afterShove>"
//                              numArg 0 (reserved)
//        sender = the NPC the reaction happened to. The pusher is always the player.
//        Pusher fields (build >= 20105): the player's hand and the capsule address it last
//        pressed (slot / child / leftTwin as in PpbTouchContact); for "sweeped", the contact the
//        lift was credited to. Empty strings when no contact is on record.
//        <afterShove> (build >= 20106): 1 on a "dropped" / "sweeped" that follows this NPC's own
//        "shove" within pushStepReactCoolS (1.5 s) — the knockdown pre-empts the stumble's
//        cooldown, so ONE fall arrives as shove then dropped 0.15-1.5 s apart. PPB cannot take
//        the shove back without delaying every stumble; a consumer that narrates both should
//        hold "shove" briefly and let an afterShove=1 knockdown replace it. Always 0 on shove/push.
//
//   PPB_PushPress              "press|<NPC display name>|<wand R|L>|<slot>|<child>|<leftTwin>|0"
//                              numArg 0                                         (build >= 20106)
//        (internal, kept for old readers) The EARLY signal: the push reading crossed pushStepPressEventU (3 u, below the 10 u walk
//        bar) under a live player press, on an NPC who can react. Use it to HOLD a touch line
//        (a palm on her chest) that may be the start of a push, ~0.5 s. A press is NOT a push —
//        most presses never become one; PPB_PushReaction says what actually happened. At most
//        one per NPC per pushStepPressEventGapS (2 s), never while she is already walking, never in
//        the reaction cooldown. Same field layout as PPB_PushReaction, so one parser reads both.
//        <kind>:
//          push     she started walking back from a push. Once per push walk, when it
//                   engages — not per frame, and not again while the same walk continues.
//          shove    a push made her STUMBLE (the stagger played).
//          dropped  a SHOVE knocked her down (ragdoll).
//          sweeped  her LEGS were swept — both feet lifted off the floor — and she went down.
//        The name is '|'-free (PPB writes '|' as '/'), so split on every '|'. On build 20104
//        the payload was only "<kind>|<name>". Tolerate extra trailing fields; this event
//        appends, it never renumbers.
//
//        Sent on the MAIN thread, and only after the game ACCEPTED the reaction (a refused
//        knockdown sends nothing), so every event matches something the player saw.
//        A knockdown is ONE event — "dropped" or "sweeped", never also "shove". A push that
//        walks her back and then escalates sends "push" then "shove"/"dropped".
//        Nothing fires while the matching PPB.ini [Features] switch is off (bPushShove,
//        bPushWalk, bPushStumble, bShoveRagdoll, bFeetLift), nor for NPCs the push system
//        leaves alone (combat, kill move, busy in furniture; a leaner can only be "sweeped").
//        ★ CHILDREN AND MANNEQUINS (build >= 20106): never a contact, a push event, a press or a
//        gesture target — race Child flag / ManakinRace, whatever skeleton they ride.
//        ★ build >= 20108: CHILDREN on a PPB skeleton take the push ladder like adults (push /
//        shove / dropped / sweeped + PPB_PushPress); narrate them as a child (sender IsChild(),
//        or the child flag of her touch contacts). Mannequins: still never. Gestures: still never.
//        Requires GetBuildNumber() >= 20104.
// ═══════════════════════════════════════════════════════════════════════════════════════

// ═══════════════════════════════════════════════════════════════════════════════════════
//  THE CHOKE SIGNAL  (added 2026-12-11, build 20109)
// ═══════════════════════════════════════════════════════════════════════════════════════
//  "The player's hand is around this NPC's throat." One state per (NPC, hand), published two
//  ways from the same tick: two SKSE mod events (the edges) and one reserved contact byte
//  (kTailChoke, offset 148 - the level, on every hand contact of that hand). It exists so a
//  consumer never has to guess a choke from a capsule NAME: a hand around a throat touches the
//  throat, both sides of the neck, the jaw and the collarbone in turn, and a contact names one
//  capsule at a time. No capsule name changes for it ("Front Neck" stays "Front Neck").
//
//  ON when ALL of these hold, for ONE hand (two hands are never combined):
//   1. HIGGS holds THIS actor with that hand (the same test that makes a contact kSourceGrab);
//   2. that hand is within PPB's touch reach of ALL THREE of her neck capsules at once - roles
//      NeckFront / NeckBackR / NeckBackL ("Front Neck", "Right Back Of Neck", "Left Back Of
//      Neck"). Reach = the host's apiTouchU (ships 1.0 u) to start, apiTouchU + apiExitPadU
//      (ships 1.75 u) to stay. "The hand" = its four finger points, its palm (HIGGS's hand body)
//      and, for THIS check only, its THUMB (the player skeleton's thumb bones). The thumb is
//      never a touch source: no contact is ever published from it.
//   3. 1 and 2 have held for the host's touch dwell (apiDwellS, ships 0.25 s).
//  OFF when the grab ends (that tick), or after 2 contact ticks without all three in reach
//  (~0.5 s at the shipped 4 Hz - the digest's own end rule).
//  WHO: adults on a REBUILT PPB skeleton (human / Erin / Argonian / Khajiit women; human /
//  Argonian / Khajiit men - the families whose neck carries the three roles). NEVER: a child
//  (kTailChild), a mannequin, a werewolf, a legacy skeleton (its neck has two capsules - keep
//  your own rule there, e.g. a GRAB contact on "front neck").
//  Host knob apiChoke: 0 = the signal is off (no events, kTailChoke reads 0 - exactly as on an
//  older build). It ships 0 in the first 20109 build until PPB's own VR test passes, then 1.
//
//   PPB_ChokeStart             "<hand R|L>|choke"
//                              numArg = hand (0 R / 1 L)                        (build >= 20109)
//        sender = the choked actor. Once, the tick the state turns ON.
//
//   PPB_ChokeEnd               "<hand R|L>|choke|<reason>"
//                              numArg = seconds the state was ON                (build >= 20109)
//        Exactly one per Start. <reason>:
//          letgo   the hand's HIGGS grab ended (or moved to another actor)
//          lost    the hand still holds her but left the throat (2 ticks without all three)
//          gone    she left PPB's contact roster (unloaded, out of range, no longer driven)
//          off     the host switched apiChoke off while it was ON
//        ⛔ No End is sent across a save load: the state resets silently at kPreLoadGame.
//
//  Same rules as the gesture bus: '|'-separated, '|'-free fields, append-only - tolerate extra
//  trailing fields. Sent on the MAIN thread from PPB's contact tick (where PPB_MouthLips fires),
//  BEFORE that tick's touch events, so the contacts that follow already carry kTailChoke.
// ═══════════════════════════════════════════════════════════════════════════════════════

// ═══════════════════════════════════════════════════════════════════════════════════════
//  THE BODY PARTS AS A WHOLE, THE DEPTH SENSORS, HIS SHAFT  (added 2026-12-22, build 20110; the bytes 147, 149-154 = internal, kept for old readers)
// ═══════════════════════════════════════════════════════════════════════════════════════
//  A contact names ONE capsule. From build 20110 it also says what that capsule belongs to, in seven bytes of the reserved tail:
//
//    149 PART         the whole part (enum Part): "Mouth's Lips", "Labia", "Anal Rim", "Nipple", "Areola", "Breast", "Butt",
//                     "Muzzle", "Snout", "Shaft", "Tail" ... 0 = nothing finer than the AREA (byte 145) - a belly, a thigh.
//    150 WHERE        which portion of it (enum Where): the Upper / Lower lip, the Upper / Inner breast, the Base / Middle / Tip
//                     of a shaft or a tail; inside an opening the sensor it belongs to: Entrance / Halfway / Deep. 0 = the whole part.
//    151 STAGE        THE DEPTH SENSORS: the deepest sensor of that opening this toucher really stands in or has passed. The mouth
//                     has 2 (1 Mouth Entrance, 2 Back Of Mouth), the anus 2 (1 entrance, 2 deep), the vagina 3 (1 entrance, 2
//                     halfway, 3 deep). 0 = at the lips / labia / rim, or only near the first sensor: not in. Never set through
//                     clothes. Meaningful only where orificeKind != 0.
//    152 DEPTH %      how far in, in percent of HER own canal (vagina / anus; fingers and his shaft). 100 = her canal's end; it can
//                     pass 100, the byte stops at 255 (100 and more = "to the end"). 0 = not measured (the mouth, a weapon, a held object, no Havok opening).
//    153 SHAFT STATE  the TOUCHED man's shaft (enum ShaftState): 1 soft, 2 rising, 3 HARD (one rigid body). 0 = no Havok shaft on
//                     this actor. (kTailGenLevel, byte 144, is unchanged: the stroke level + 1.)
//    154 SOURCE PART  which part of the PLAYER touched (enum SourcePart): his shaft's tip / middle / base, his scrotum, his mouth /
//                     face / head, his index finger / other fingers / palm - also under GRAB, which names no part. 0 = not said.
//    155 CHILD WORD   children only: the children's own list (enum ChildPart). 0 on every adult.
//
//  RAW contacts (GetRawContacts) say what is touched NOW: the capsule, PART and WHERE follow the hand inside one contact - no End /
//  Start when a finger moves from the breast to the nipple. A new SUB-REGION still takes the usual dwell before the name changes (inside
//  her vagina or her anus the name follows the sensor at once: labia and rings are one group there; host knob apiDepthNames 0: it does not);
//  STAGE, DEPTH %, SHAFT STATE and SOURCE PART are written every tick (STAGE and DEPTH % = the deepest since the last one, so a fast
//  stroke is not missed). So while STAGE > 0, take your words from orificeKind + STAGE, not from the name.
//  DIGEST contacts say the part held LONGEST, and the deepest STAGE and DEPTH % of the whole visit (as distU already does). Strokes
//  in and out of her vagina or her anus are ONE visit (host knob apiDepthNames 0: one visit per ring, as in build 20109).
//
//  LIVE HAVOK PIECES. Her breasts, butt, lips and openings, a man's shaft and opening are Havok bodies that move under the hand.
//  While one stands, IT is the touch surface, under the same addresses, names, areas and sub-regions as before; when it does not
//  (too far, clothes, a scene, a computer without the Havok parts) the old capsules answer. A consumer does nothing for it;
//  LiveParts (slot 24) says which stand.
//
//  NAMES. For the parts made of many small capsules bodyPart says the plain word: "Upper Lip" / "Lower Lip", "Left Nipple", "Left
//  Areola", "Left Upper Breast", "Right Lower Butt", "Left Labia", "Clitoris", "Vaginal Entrance", "Middle Vaginal Wall", "Deep
//  Vaginal Wall", "Anal Rim", "Anal Entrance", "Deep Anal Wall", "Perineum". Every other name is as in build 20109. The exact
//  capsule = CapsuleRole (slot 20) or CapsuleFullName (slot 28): "Left Middle Upper Lip".
//  A PALM, a FIST, the whole hand, his face or his shaft's middle never say Nipple or Areola (the nipple stands out: every flat palm
//  would): PART is then Breast, bodyPart "Left Breast". His INDEX fingertip while he points (FINGER) or holds her (GRAB) does - an open hand's comes as PALM +
//  SOURCE PART Index Finger and says Breast -, his mouth, his shaft's tip, a weapon and a small held object do -
//  through cloth too, but never through light or heavy armour (PART Breast).
//  bodyPart is also the <capsule> text of the gesture events: it says the same plain words there.
//
//  THE EYE is the one part without a capsule: while his index fingertip is on her eye, that hand's contact says PART kPartEye,
//  bodyPart "Left Eye" / "Right Eye" and that side; slot / child keep naming the face capsule beneath it. (Build >= 20112: every NPC PPB's mouth gate
//  serves within 3 m of the player has eye sensors, each her own - host knob mouthGateMany 1; before, or at 0: one NPC at a time, the one the gate follows.
//  LiveParts bit kLiveEyes.)
//
//  HIS SHAFT AS A TOUCHER (kSourceGenital) follows his Havok shaft - six capsules and the scrotum - while it stands; else the older
//  two-piece probe. sourceName is "tip" / "shaft" as before, and "scrotum" while no part of the shaft touches her.
//
//  KHAJIIT AND ARGONIANS have their own face: PART says Muzzle / Ear (Khajiit), Snout / Horn / Head Crest (Argonian), and Brow /
//  Cheek / Chin / Jaw on both; never Nose. skeleton[] says which race. Both have the mouth's lips and its two sensors.
//
//  THINGS TOO BIG FOR AN OPENING (build >= 20110): a held object PPB's size rule refuses, or whose size PPB cannot read, never names her
//  labia, clitoris, vagina, anal rim or anus (nor her nipple) - its touch lands on the skin beside them; her mouth has its own rule since build 20109
//  (food, drink and potions pass there, not here).
//
//  ── FLUID (build >= 20111) ── his climax is one more "with what": sourceKind kSourceFluid (9), wand kWandNone (2), sourceName "cum".
//    * One contact per SPURT that ends on or in a woman (3-6 spurts a climax): four let out in her = four contacts, two on one spot = two. Each has its own Start (at the next
//      contact tick) and its own End, 1.5 s after that Start (at the tick that finds it over): the same for every one, whatever PPB_CumDone says. Two on one spot read alike and lie
//      side by side, in the callback and in the lists: count the Starts. Of the same woman and place the one that began first ends first.
//    * WHERE 1 and WHERE 2 as for every touch: the capsule of hers nearest to where it landed. PPB_CumHit's "neck" in front = Area Throat, "Front Neck". Her eye = "Left Eye".
//      Never nipple or areola. A woman dressed there: never vagina or anus but belly / butt, here and in the events (while she is in an OStim / SexLab scene of her own PPB takes
//      her as open whatever she wears).
//    * Let out INSIDE her: sub-region and name say how deep his tip stood then ("Deep Vaginal Wall"). (Internal: STAGE >= 1 and DEPTH %; on her: 0.)
//    * distU 0; the touch's word, SOURCE PART, SHAFT STATE, choke, weaponClass, weaponEdge, engineContact 0.
//    * In AddTouchCallback, GetContacts and GetRawContacts (behind the hands' contacts, in the places these leave free of the 32: a real touch always has one).
//      NEVER on a PPB_Touch* / PPB_TouchRaw* event and never in the script functions.
//    * ADULTS ONLY: her age and the player's are asked when it lands, at every tick and when a list is asked. Should one stop reading meanwhile, the End comes at once and
//      without a place (CHILD 1, bodyPart ""): close it, say nothing. No End across a save load.
//    * PPB_CumHit and PPB_CumDone (and PPB_EyeTouch "drop") tell the same drop: speak once. Only PPB_CumDone knows the ground, a man ("body") and "held".
//    * A spurt the game stops on her but that crosses no capsule of hers lands on the one nearest to its way, up to 8 units (a hand's breadth); farther = "ground", no contact.
//
//  HOST KNOBS (PPB_tuning.txt; each as shipped, 0 = build 20109's answer): apiFluidSource 1 (0 = no fluid contact is ever made), apiPlainNames 1, apiLiveSurface 1, apiHisShaft 1, apiNippleU 0.5, apiOpenSize 1,
//  apiPartNow 1, apiEyeEvent 1, apiDepthNames 1 (since build 20112; whether depth names the ring inside her vagina / anus: STAGE says how deep either way). The bytes
//  149-155, the slots 22-33 and everything about children have no knob. With apiLiveSurface 0 LiveParts answers 0.
// ═══════════════════════════════════════════════════════════════════════════════════════

// ═══════════════════════════════════════════════════════════════════════════════════════
//  THE SHAFT, FLUID AND EYE EVENTS  (build 20110)
// ═══════════════════════════════════════════════════════════════════════════════════════
//  SKSE mod events under the gesture bus' rules: '|'-separated, '|'-free fields, append-only (tolerate extra trailing fields), sent
//  on the MAIN thread. ADULTS ONLY: PPB asks its adult gate for the player, the sender and every person named, at every send; if the
//  player or the sender is refused, nothing is sent. No End / Done / none is sent across a save load: forget your state there. PPB does not look at scenes for you: a consumer that must stay quiet in
//  an OStim / SexLab scene tests that itself. <hand> is R / L, or - when no hand is meant. A FormID field is 8 hex digits,
//  00000000 = nobody; in a script PPB_Touch.GetActorFromId(text) turns it into the Actor.
//
//   PPB_ShaftState             "<state>|<was>|<level>|<why>|<FormID>"              numArg = the new state (ShaftState 0-3)
//        sender = the man it belongs to (the player too); None when he is no longer in the world - then use the FormID. Once per CHANGE. state / was = none / soft / rising / hard. level = PPB's
//        stroke level 0-7 (-1 = not known). why = up (his shaft begins to stand under PPB) · level (strokes, or their decay) ·
//        length (his own erection) · for "none": scene / covered / far / gone / off. A shaft that stops being simulated while hard
//        ALWAYS sends its "none" (a load excepted): pair every hard with the next event of that man.
//
//   PPB_CumFire                "spurts|<hand>|<inside>|<her FormID>|<fire>"         numArg = spurts planned (3-6)
//        sender = the player: he climaxes now. inside = where his tip is at that moment: none / mouth / vagina / anus, and whose.
//        fire = this climax' number; every event of it repeats that number. (Sent since B101 as "spurts" alone.)
//
//   PPB_CumHit                 "<where>|<side>|<area>|<part>|<spurt>|<fire>|<inside>"  numArg = the spurt (1 = the first)
//        sender = the woman this spurt landed on. One per spurt that reaches a woman, the moment it lands. where = face, eye, mouth,
//        head (the back of it), neck, chest, upper back, breast, belly, lower back, vagina, anus, butt, hand, arm, leg, foot.
//        side = R / L / C of HER body. area = Area, part = Part (numbers, 0 = not known). inside = 1: his tip was IN her mouth / vagina /
//        anus (a woman's only); 0 = it landed on her there. ★ build >= 20111: a woman dressed over it is never told as vagina or anus: belly / butt (here and in PPB_CumDone).
//        (Sent since B101 as the word alone.)
//
//   PPB_CumDone                "<fire>|<why>|<planned>|<list>"                     numArg = how many landed on a woman
//        sender = the player. Exactly once per climax (per PPB_CumFire), after the LAST spurt has landed: the whole answer in one event. list = one entry per
//        spurt, ';' between them, each "<spurt>:<FormID>:<where>:<side>:<inside 0|1>". where = the words above for a woman; "body" = an
//        adult whose body part is not known (a man, the player himself); "ground" = the floor, a wall, a thing, or somebody PPB does
//        not name (then 00000000); "unseen" = never followed. why = done / scene / covered / gone (the climax was cut short) / held. ★ held = PPB let
//        NO drop out, because somebody it does not read as an adult stands where one could reach: he came, nothing landed anywhere; list is then EMPTY and
//        the event comes the moment his last spurt was held back. Say that he came, without a place.
//
//   PPB_Squirt                 "<deep|clitoris>|<shaft|fingers>|<hand>|<count>"        numArg = 1                     (sent since build 20111)
//        sender = the woman. PPB made her squirt (it asked Squirt FX): his tip reached her canal's end <count> times = "deep|shaft|-|5", or his fingers stroked her
//        clitoris <count> times = "clitoris|fingers|R|30" (<hand> = the one of the last stroke; - = not read). The player sets both numbers; at 0 there is no squirt that
//        way and no event. SENT, not proven played: Squirt FX ignores it while she already squirts (2 of 27 measured). Never during a scene, never without Squirt FX,
//        never while somebody PPB does not read as an adult stands close by.
//        ⚠ You may make her squirt yourself: Squirt FX's own request SquirtFX_Squirt (sender = the woman). PPB's look at who stands CLOSE BY is not in front of that one, and no
//        touch can tell you: ask IsAdultActor / PPB_Touch.IsAdult for everybody near her first. One no = do not send it.
//
//   PPB_Strokes                "<clitoris strokes>|<deep hits>|<hand>"                 numArg = the slice's seconds (5)  (sent since build 20112)
//        sender = the woman. HOW MUCH he did, for YOUR climax rule: his fingertip's strokes over her clitoris and the times his shaft's tip reached her vaginal canal's end, counted
//        exactly as PPB counts them for PPB_Squirt (a stroke = a real touch, the next only after he left it; a deep hit = his tip at her canal's end, the next only after it drew
//        back), whatever PPB_Squirt's own numbers say (0 included), with or without Squirt FX and OStrands. A SLICE opens at her first stroke; 5 s later this event brings its two
//        totals, "12|3|R", and the slice is gone; the next one opens at her next stroke. A slice without a stroke sends nothing: a pause sends nothing. <hand> = the hand of the
//        LAST stroke: R / L, or - (his shaft; a hand PPB did not read). One slice per woman: two women, two events. PPB keeps no running total and decides no climax: add them up
//        yourself. Nothing is counted during a scene; a slice already open is still sent at its 5 s. ADULTS ONLY: her and the player are asked when a stroke is counted and again
//        when it is sent; a woman who died or is no longer in the world before the 5 s: nothing. No event across a save load. Host knobs: apiStrokes 1 (0 = never sent),
//        apiStrokeSliceS 5 (the slice, 0.25 to 3600 s; numArg says it).
//        ⚠ It is no fluid: PPB does not look at who stands close by for it. If YOU then make her squirt (SquirtFX_Squirt), ask IsAdultActor for everybody near her first (above).
//
//   ── the next one is RESERVED: no build sends it yet (its text is settled) ──
//   PPB_Strand                 "<start|end>|<mouth|vagina>|<shaft|fingers>|<hand>|<why>"  numArg = end: seconds since its start
//        sender = the woman. Only with OStrands installed, never during a scene. start (why = out): his tip / fingertip came OUT of that
//        opening while OStrands holds the two of them as a pair: the moment OStrands draws its strand from. end: the pair was let go: far
//        (14 u apart) / gone / other (he entered another opening) / refused / scene. ⚠ PPB cannot see the strand itself: OStrands
//        answers nothing. Say "a strand may hang between them", never count strands from this.
//   ── end of the reserved one ──
//
//   PPB_EyeTouch               "<start|end>|<R|L>|<finger|drop>|<hand>"                 numArg = end: seconds it lasted
//        sender = the NPC whose eye it is; R / L = HER eye. finger = his index fingertip; drop = his climax landed in it. One end per start
//        (an NPC who is deleted while her eye is touched gets none).
//
//  ── older events of the same kind (of these the API has the kiss = PPB_MouthLips with HEAD; the others: internal, kept for old readers) ──
//   PPB_PlayerMasturbation     "MAX"                                                      numArg = his stroke level at the end
//        sender = the player. His own hand let go of his shaft after bringing it to its full level. ★ build >= 20110: only after a
//        real HOLD of his Havok shaft with strokes (before: a hand passing within 8 u), and never for a hold in which he climaxed (PPB_CumFire says
//        that). With PPB's older wand as his choice there is no hold to ask: as before.
//
//   PPB_MouthLips / PPB_MouthEnter / PPB_MouthThroat   "<R|L>|<LIPS|ENTER|THROAT>[|HEAD]"  numArg = 1 reached / 0 left
//        sender = the NPC. The mouth gate's own verdict for his index fingertips: at both lips / NEAR the Mouth Entrance sensor (within ~2.2 u of it:
//        measured, 45 of 45 visits at 1.86-2.20 u, 21 of them before a lip was touched) / near the Back Of Mouth sensor (it flickers: one distance for in
//        and out). Third field HEAD = his mouth: a kiss (LIPS only). Never his shaft. ⚠ They drive HER MOUTH's movement, they do not say "in": for that read
//        the contact's STAGE (1 really past the entrance, 2 at the back), for a finger and for his shaft.
// ═══════════════════════════════════════════════════════════════════════════════════════

namespace PPBAPI {

    // ── WITH WHAT, 1: whose hand (build 20111 names them) ──
    enum Wand : unsigned char {
        kWandRight = 0,      // his right hand - and, for old readers, his penis (7) and his head (8), which are no hands
        kWandLeft  = 1,      // his left hand
        kWandNone  = 2,      // NO HAND: the fluid (9). Never an index, never "left or right"
    };

    // ── WITH WHAT, 2: the thing. Values are frozen; new kinds append.
    enum SourceKind : unsigned char {
        kSourceFinger = 0,   // index fingertip, clearly nearest, hand not curled
        kSourcePalm   = 1,   // open-hand palm plate clearly nearest
        kSourceFist   = 2,   // hand curled (fingertips at the palm) — knuckle/back contact
        kSourceHand   = 3,   // hand contact, no clear finer classification
        kSourceGrab   = 4,   // HIGGS is actively grabbing THIS actor with that hand
        kSourceWeapon = 5,   // the wielded weapon's collision body (sourceName = weapon)
        kSourceObject = 6,   // a HIGGS-held object (sourceName = the object's base name)
        // appended 2026-08-23: the player's own genitals — one more thing that can touch.
        // `wand` is meaningless here and reads 0 (not a hand). `sourceName` = "tip" or "shaft" (since 08-23);
        // build >= 20110 also "scrotum", and SOURCE PART (byte 154) says tip / middle / base / scrotum. Only
        // live while he is actually exposed (TNG slot 52), so trousers stop these contacts.
        kSourceGenital = 7,
        // ── appended 2026-09-03: the player's HEAD ────────────────────────────────────────
        // The player's own head/face as a toucher: one keyframed box riding the VRIK-posed
        // head node, published here the moment it touches any capsule. This is what makes
        // leaning your face against her a first-class event — a kiss on the lips (head C1),
        // a cheek, a forehead to her shoulder, a nuzzle into her neck.
        //   `wand` is MEANINGLESS here and reads 0 (the head is not a hand).
        //   `sourceName` is "face" when the FRONT of the head made the contact and "head"
        //   otherwise, so a consumer can tell a kiss from a headbutt without geometry.
        //   ★ Since 2026-09-06 it can also be "mouth": a small probe on the lower front of the
        //   face won the contact. Build >= 20103 (2026-09-12) guarantees all three names reach
        //   the DIGEST stream too (they were dropped there before), a HEAD contact never
        //   reports an interior sub-region (depth >= Inside), and the vaginal / anal OPENING
        //   capsules can be reached by the "mouth" only, never the whole head.
        //   ★ A kiss on her upper lip also raises the mouth gate's LIPS stage:
        //   PPB_MouthLips strArg "R|LIPS|HEAD" — a third field APPENDED to the usual
        //   "WAND|STAGE" (split on '|' and tolerate extra fields). A kiss is LIPS only: it
        //   never raises ENTER or THROAT.
        //   Host knob `headBox` gates it; it is DESTROYED during an OStim/SexLab scene (the
        //   same rule the genital wand follows), so do not expect these inside a scene.
        //   Like every other source it is pure geometry — no Havok listener is consulted.
        //   Requires GetBuildNumber() >= 20102 — gate on that if you branch on this kind.
        kSourceHead = 8,
        // ⛔ EVERY per-source array in the engine MUST be sized by this, never by a literal.
        // kSourceHead was appended as 8 into a `float srcSecs[8]` and the resulting `sk < 8`
        // guard silently published every head contact as kSourceFinger. Append a source =
        // bump this.
        // ── appended 2026-12-25 (build 20111) ── his climax: FLUID, top of file. wand = kWandNone, sourceName = "cum".
        kSourceFluid = 9,
        kSourceCount = 10,
    };

    // GARMENT pseudo-slots (2026-07-30): garment contacts report through the same contact
    // stream with these values in PpbTouchContact::slot. child = the chord index along the
    // chain (0 = root). BODYPART strings: "tail (base)" / "tail (mid)" / "tail (tip)", "hair".
    // Real body slots stay 0..11; these are additive.
    // ⚠ kSlotHair is DECLARED but NOT EMITTED by default: hair strands drape the face and
    // head, so they would win the nearest-capsule race against cheeks and shadow face
    // touches. The host can enable it (apiHairTarget knob); consumers must tolerate never
    // seeing it.
    enum PseudoSlot : int {
        kSlotTail = 100,   // ★ build >= 20108, a REBUILT skeleton whose family carries a TAIL body part (Argonian
                           // and Khajiit F + M; the human female: the Unslaad half-dragon tail) and NO tail rig
                           // running on her: children 0.. = the static TAIL capsules riding the vanilla tail
                           // bones TailBone01..05 ("Tail Base Underside" ... "Tail Tip" - read their names /
                           // roles, never their indices; sub-region base / mid / tip by position along her
                           // tail), touchable while her vanilla tail chain is worn (a mesh skinned to
                           // TailBone01 AND TailBone05). While an SMP tail rig runs (fluffy / foxtail /
                           // Mal_Tail), children = its chords (above); a vanilla-chain rig on such a
                           // skeleton publishes no chord contacts (its capsules stay a collision body).
        kSlotHair = 101,
        kSlotGen  = 102,   // 2026-08-22: male genital chain (GEN rig, tbl 7) — 4 chords
                           // base->tip along Gen01..Gen06. Reported like any other body part.
                           // ★ build >= 20108, a REBUILT male skeleton: children 4.. = the static
                           // SHLONG body-part capsules (shaft base -> tip, Right / Left Testicle,
                           // Top Of Scrotum - read their names / roles, never their indices),
                           // touchable while he is exposed; while his GEN rig runs, children 0..3
                           // (its chords) are the shaft and only the scrotum capsules stay static.
                           // ★ build >= 20110: while his HAVOK SHAFT stands its six capsules answer as children
                           // 4..9 ("Base Of Penis" ... "Tip Of Penis") and the chords 0..3 stay silent, so one
                           // organ has one set of names. A futa's shaft has the chords only.
    };

    enum Phase : int {
        kPhaseEnd      = 0,
        kPhaseStart    = 1,
        kPhaseContinue = 2,
    };

    // ── REGIONS (2026-07-30) [internal, kept for old readers] ─────────────────────────────────────────────────────────────
    // The DIGEST stream groups capsules into anatomical regions, because a real touch wanders:
    // a finger on someone's face crosses five capsules in six seconds without resting a half
    // second on any one of them. Per-capsule reporting either floods you or (with a dwell
    // filter) says nothing at all. A digest contact is therefore identified by
    // (actor, wand, REGION) and reports the part it spent the LONGEST on:
    //     "R|FINGER|Face(cheek L)|human"
    // Intimate is deliberately its own region, not part of Pelvis: "touched her hip" and
    // "inserted" are categorically different events for a consumer.
    enum Region : int {
        kRegionNone = 0,
        kRegionFace, kRegionNeck, kRegionChest, kRegionBelly, kRegionWaist,
        kRegionPelvis, kRegionIntimate, kRegionArm, kRegionHand, kRegionLeg,
        kRegionFoot, kRegionTail, kRegionHair,
    };

    // ── SUB-REGIONS (2026-07-31) [API: WHERE 1] ─────────────────────────────────────────────────────────
    // A finer bucket than Region, and the one that answers "how far in did it get". Region
    // says Face; SubRegion distinguishes a cheek from a fingertip on the palate.
    //
    // ★ THE DEPTH LADDER — this is the point of the enum, not a nicety.
    // Within the mouth and within the intimate chain, values are ordered SHALLOW -> DEEP and
    // each level OVERRIDES the ones below it:
    //     Face surface  <  Mouth opening  <  In mouth  <  Mouth wall
    //     external      <  opening        <  deep      <  deepest
    // A cheek or a chin is an ordinary FACE TOUCH on its own — those capsules only signify
    // "mouth" in conjunction (the mouth gate needs the palate AND both cheeks at once). But a
    // touch on the PALATE means something IS inside her mouth, full stop, and outranks any
    // simultaneous lip/cheek reading. The THROAT WALL outranks even that. SubRegionDepth()
    // collapses this to a 0..3 number if you only care "how deep", not "where".
    //
    // Values are frozen; new sub-regions APPEND. Do not assume the numeric spacing between
    // families is stable across revisions — switch on the names, or use SubRegionDepth().
    enum SubRegion : int {
        kSubNone = 0,
        // head — depth ladder runs kSubFaceSurface -> kSubMouthOpening -> kSubInMouth -> kSubMouthWall
        kSubHead,             // cranium, occiput
        kSubHeadEar,          // temple / ear side (the EAR capsules on beast heads)
        kSubFaceSurface,      // cheekbone, nose, cheeks, chins — a face touch on its own
        kSubMouthOpening,     // the lip ring: at the mouth, not inside it
        kSubInMouth,          // palate — a touch here means something IS inside
        kSubInMouthDeep,      // under-jaw / deep floor of the cavity
        kSubMouthWall,        // throat wall: the end of the cavity, outranks everything
        kSubNeck,
        // torso
        kSubShoulderCap, kSubRibCage, kSubBreast, kSubBelly, kSubWaist,
        // arms
        kSubShoulder, kSubUpperArm, kSubForearm, kSubPalm,
        // pelvis — kSubOrificeRing is OUTSIDE the intimate chain (region Pelvis, not Intimate)
        kSubPelvis, kSubOrificeRing, kSubGlute,
        // intimate chain — ordered by depth within each tract
        kSubIntimateExternal,                       // clitoris
        kSubVaginalOpening, kSubVaginalDeep, kSubVaginalDeepest,
        kSubAnalOpening, kSubAnalDeep,
        // legs
        kSubThigh, kSubCalf, kSubFoot,
        // garments — tail reports thirds of the chord chain, so "tip" means the same place
        // on a 4-chord foxtail and a 14-chord fluffy tail
        kSubTailBase, kSubTailMid, kSubTailTip, kSubHair,
        // ── appended 2026-11-13 (build 20108, the PPB Skeleton rebuild) ── the male genitals as
        // BODY capsules: the static shlong body part of a rebuilt male (kSlotGen children 4..).
        // Region Intimate, depth 0 (surface - touched, never entered), orificeKind 0. The GEN
        // rig's own chords (kSlotGen children 0..3) keep reporting kSubNone, as before.
        kSubPenis   = 34,   // "Intimate - penis"   - the shaft capsules
        kSubScrotum = 35,   // "Intimate - scrotum" - the testicles + the top of the scrotum
    };
    static_assert(kSubHair == 33 && kSubPenis == kSubHair + 1 && kSubScrotum == kSubPenis + 1,
                  "SubRegion is append-only: never insert before kSubHair");

    // (internal, kept for old readers) SubRegionDepth() buckets. Only meaningful on the mouth and intimate chains; every
    // other sub-region answers kDepthSurface.
    enum SubRegionDepthLevel : int {
        kDepthSurface = 0,   // outside: skin, a face touch, a hip
        kDepthOpening = 1,   // at the entrance: lips, vaginal/anal opening
        kDepthInside  = 2,   // unambiguously inside: palate, cervix, rectum
        kDepthDeepest = 3,   // the far wall: throat, uterus
    };

    // ── AREA (2026-11-13, build 20108) [API: WHERE 1] ──────────────────────────────────────────────────────
    // A plain-word body AREA per capsule, for consumers that route by "where on the body" in
    // the words a person (or an LLM) uses. A NEW field next to SubRegion - never a rename of a
    // SubRegion label (those stay frozen; consumers compare them with ==). Carried by every
    // contact in its reserved tail (kTailArea, below) and answered by AreaOf() / AreaName().
    //   Known on the REBUILT PPB skeletons (every capsule, the Havok body-part capsules too)
    //   and on two garment chains: tail chords = kAreaTail, the GEN rig's chords = kAreaPenis.
    //   kAreaNone = not known: hair, today's (legacy) skeletons - draenei, werewolf, Erin male,
    //   any NIF not yet replaced - and an unrecognised capsule layout. Fall back to SubRegion.
    // Values are frozen; new areas APPEND.
    enum Area : int {
        kAreaNone       = 0,
        kAreaHead       = 1,  kAreaFace      = 2,  kAreaMouth     = 3,  kAreaNeck      = 4,
        kAreaThroat     = 5,  kAreaShoulder  = 6,  kAreaFrontChest = 7, kAreaBreast    = 8,
        kAreaUpperBack  = 9,  kAreaBelly     = 10, kAreaLowerBack = 11, kAreaWaist     = 12,
        kAreaHip        = 13, kAreaButt      = 14, kAreaGroin     = 15, kAreaVagina    = 16,
        kAreaAnus       = 17, kAreaPenis     = 18, kAreaScrotum   = 19, kAreaUpperArm  = 20,
        kAreaForearm    = 21, kAreaWrist     = 22, kAreaHand      = 23, kAreaThigh     = 24,
        kAreaKnee       = 25, kAreaCalf      = 26, kAreaAnkle     = 27, kAreaFoot      = 28,
        kAreaTail       = 29,
    };

    // ── SIDE (2026-11-13, build 20108) [internal, kept for old readers] ──────────────────────────────────────────────────────
    // Which side of HER body the capsule is on, so no consumer has to parse a name for it (the
    // rebuilt skeletons put the side word FIRST - "Left Upper Thigh" - today's put it last -
    // "chin L" - and a parser written for one misfiles the other). Her right = kSideRight.
    // Centreline capsules, the garment chords and an unrecognised layout = kSideCentre. On the
    // limb slots it always agrees with leftTwin.
    enum Side : int { kSideCentre = 0, kSideRight = 1, kSideLeft = 2 };

    // ── PART (2026-12-22, build 20110) [internal, kept for old readers] ──────────────────────────────────────────────────────
    // The whole part a capsule belongs to - see THE BODY PARTS AS A WHOLE, top of file. Known where the AREA is known: every
    // rebuilt PPB skeleton, and two chains on any skeleton (a tail's = Tail, a man's shaft rig = Shaft); else 0. A NEW field
    // beside Area and SubRegion: neither of them changes. Values are frozen; new parts APPEND.
    // The words are PartName's (slot 29).
    enum Part : int {
        kPartNone        =  0,
        kPartLips        =  1,   // "Mouth's Lips"
        kPartInMouth     =  2,   // "In Mouth"
        kPartNose        =  3,   // "Nose"
        kPartCheek       =  4,   // "Cheek"
        kPartChin        =  5,   // "Chin"
        kPartJaw         =  6,   // "Jaw"
        kPartBrow        =  7,   // "Brow"
        kPartEye         =  8,   // "Eye"
        kPartEar         =  9,   // "Ear"
        kPartMuzzle      = 10,   // "Muzzle"
        kPartSnout       = 11,   // "Snout"
        kPartHorn        = 12,   // "Horn"
        kPartCrest       = 13,   // "Head Crest"
        kPartAntler      = 14,   // "Antler"
        kPartBreast      = 15,   // "Breast"
        kPartAreola      = 16,   // "Areola"
        kPartNipple      = 17,   // "Nipple"
        kPartButt        = 18,   // "Butt"
        kPartButtCleft   = 19,   // "Butt Cleft"
        kPartPubicMound  = 20,   // "Pubic Mound"
        kPartClitoris    = 21,   // "Clitoris"
        kPartLabia       = 22,   // "Labia"
        kPartInVagina    = 23,   // "In Vagina"
        kPartPerineum    = 24,   // "Perineum"
        kPartAnalRim     = 25,   // "Anal Rim"
        kPartInAnus      = 26,   // "In Anus"
        kPartShaft       = 27,   // "Shaft"
        kPartScrotum     = 28,   // "Scrotum"
        kPartTail        = 29,   // "Tail"
    };

    // ── WHERE (build 20110) [internal, kept for old readers] ── which portion of that part. The words are WhereName's (slot 30). Values are frozen; APPEND.
    enum Where : int {
        kWhereNone       =  0,
        kWhereUpper      =  1,   // "Upper"
        kWhereLower      =  2,   // "Lower"
        kWhereMiddle     =  3,   // "Middle"
        kWhereInner      =  4,   // "Inner"
        kWhereOuter      =  5,   // "Outer"
        kWhereFront      =  6,   // "Front"
        kWhereBack       =  7,   // "Back"
        kWhereBase       =  8,   // "Base"
        kWhereTip        =  9,   // "Tip"
        kWhereCorner     = 10,   // "Corner"
        kWhereUnder      = 11,   // "Underside"
        kWhereEntrance   = 12,   // "Entrance"
        kWhereHalfway    = 13,   // "Halfway"
        kWhereDeep       = 14,   // "Deep"
    };

    // ── THE CHILDREN'S OWN LIST (build 20110) [API: WHO] ── ten plain words; the only thing PPB says about where a child was touched.
    // Folded from the 14 areas a child may be touched on (coverage contract, top of file). Never on an adult.
    enum ChildPart : int {
        kChildNone       =  0,
        kChildHead       =  1,   // "Head"
        kChildFace       =  2,   // "Face"
        kChildNeck       =  3,   // "Neck"
        kChildShoulder   =  4,   // "Shoulder"
        kChildBack       =  5,   // "Back"
        kChildArm        =  6,   // "Arm"
        kChildHand       =  7,   // "Hand"
        kChildKnee       =  8,   // "Knee"
        kChildLowerLeg   =  9,   // "Lower Leg"
        kChildFoot       = 10,   // "Foot"
    };

    // ── SHAFT STATE (build 20110) ── a Havok shaft: the player's, an NPC man's, a futa's.
    enum ShaftState : int {
        kShaftNone   = 0,    // no Havok shaft stands on this actor (none, covered, far, in his own scene, switched off)
        kShaftSoft   = 1,    // it hangs: a chain of six pieces
        kShaftRising = 2,    // it grows or looks erect, still a chain
        kShaftHard   = 3,    // HARD: one rigid body
    };

    // ── SOURCE PART (build 20110) [internal, kept for old readers] ── which part of the player made the contact. 0 = the source kind says it all.
    enum SourcePart : int {
        kSrcPartNone        = 0,
        kSrcPartShaftTip    = 1,  kSrcPartShaftMiddle = 2,  kSrcPartShaftBase = 3,  kSrcPartScrotum = 4,
        kSrcPartMouth       = 5,  kSrcPartFace        = 6,  kSrcPartHead      = 7,
        kSrcPartIndex       = 8,     // his index finger
        kSrcPartFingers     = 9,     // his other three fingers
        kSrcPartPalm        = 10,    // the palm
    };

    // ── LIVE PARTS (build 20110) [internal, kept for old readers] ── the bits of LiveParts (slot 24): which Havok parts stand on her / him right now.
    enum LivePart : unsigned int {
        kLiveBreast  = 1u << 0,  kLiveButt = 1u << 1,  kLiveLips = 1u << 2,  kLiveVaginal = 1u << 3,
        kLiveAnal    = 1u << 4,  kLiveShaft = 1u << 5, kLiveTail = 1u << 6,
        kLiveEyes    = 1u << 7,   // the eye sensors read this actor now (build >= 20112: every NPC the mouth gate serves within 3 m; before: one at a time; they have no body)
    };

    // ── WEAPON CLASS + EDGE (2026-08-01) [internal, kept for old readers] ────────────────────────────────────────────────
    // `sourceName` already carries the weapon's display name ("Iron Rapier"). These two add
    // what it IS, straight from the equipped record's animation type — so a consumer can tell a
    // mace from a dagger without string-matching a name that varies by mod and by language.
    enum WeaponClass : int {
        kWeapNone = 0,
        kWeapFist, kWeapSword, kWeapDagger, kWeapAxe, kWeapMace,
        kWeapGreatsword, kWeapBattleaxe,        // two-handed; battleaxe covers warhammers
        kWeapBow, kWeapStaff, kWeapCrossbow, kWeapOther,
    };

    // The coarse question most consumers actually ask: does this cut, crush, or stab?
    // Derived from the class, so it stays right when new classes are appended.
    enum WeaponEdge : int {
        kEdgeNone = 0,
        kEdgeBlade,    // sword, greatsword, axe, battleaxe — cutting
        kEdgeBlunt,    // mace, warhammer, staff, fist, a bow used as a club
        kEdgePierce,   // dagger, and thrusting blades
    };

    // One live contact. Fixed 160-byte POD; the reserved tail lets future revisions add
    // fields without moving anything. [API] = a row of the table on top. Everything else: internal, kept for old readers.
    struct PpbTouchContact {
        unsigned int actorFormId;    // [API: WHO] the touched NPC
        unsigned int toucherFormId;  // internal: 0x14 = the player (always, in interface revision 1)
        int           slot;          // internal: 0..11 (hand,forearm,upperarm,head,spine0,spine1,spine2,
                                     //        neck,thigh,calf,foot,com)
        int           child;         // internal: capsule child index within the slot
        unsigned char leftTwin;      // internal: 1 = the capsule is on the LEFT twin body (limb slots)
        unsigned char wand;          // [API: WITH WHAT] Wand: 0 = player's RIGHT hand/weapon, 1 = LEFT, 2 = no hand (the fluid)
        unsigned char sourceKind;    // [API: WITH WHAT] SourceKind
        unsigned char _pad0;
        float         distU;         // internal: current surface distance, game units; negative = inside
        float         durationS;     // [API: DURATION] seconds since this contact began
        char          bodyPart[48];  // [API: WHERE 2] named body part (or "<slot>.C<n>")
        char          skeleton[12];  // internal: "human" / "argonian" / "khajiit" / "draenei"
        char          sourceName[48];// [API: WITH WHAT] the weapon's / object's base name; GENITAL "tip" / "shaft" / "scrotum"; HEAD
                                     // "mouth" / "face" / "head"; FLUID "cum"; else ""
        // ── appended 2026-07-31 out of the reserved tail (the sanctioned growth path) ──
        // Both are self-describing so you never need a second call to classify a contact.
        unsigned char region;        // internal: Region of the reported part (digest: the contact's own)
        unsigned char subRegion;     // [API: WHERE 1] SubRegion of the reported part; with ContactArea(c)
        unsigned char depth;         // internal: SubRegionDepthLevel — 0 surface .. 3 deepest
        // ── appended 2026-08-01 ── zero for non-weapon sources.
        unsigned char weaponClass;   // internal: WeaponClass — what the weapon IS
        unsigned char weaponEdge;    // internal: WeaponEdge — blade / blunt / pierce
        unsigned char engineContact; // internal: 1 = this came from Havok's OWN narrowphase (exact capsule
                                     // + real separating distance), 0 = the geometric fallback
        // ── appended 2026-08-19 (ORIFICE DRIVE) ── out of the reserved tail, sizeof unchanged.
        // How far open the orifice this contact is INSIDE actually is, right now — PPB drives
        // the bone rings natively on any contact, outside scenes, so this is a real deformation
        // state and not a guess. Zero unless the reported part is an orifice sensor.
        unsigned char orificeKind;   // internal: 0 = none, 1 = vaginal, 2 = anal, 3 = oral
        unsigned char orificeOpen;   // internal: 0..255 = 0..1 of that orifice's full gape (ScaleMax)
        // ── the reserved tail: 16 bytes at offset 144. Bytes 0..11 and 13 are ASSIGNED (ContactTail,
        // below; [API] of them: AREA, CHILD, the touch's word); 12, 14, 15 are zero and stay the sanctioned growth path.
        unsigned char _reserved[16];
    };
    static_assert(sizeof(PpbTouchContact) == 160, "PpbTouchContact layout is frozen");

    // ── THE RESERVED TAIL'S ASSIGNED BYTES (2026-11-13, build 20108) ─────────────────────────
    // Grown byte by byte INSIDE _reserved: the struct never changes size, order or member names,
    // so a consumer compiled against any older copy of this header still reads every field it
    // knew. Index _reserved with these (absolute offset in the contact = 144 + index), or use the
    // accessors below. A byte reads ZERO on a build that predates it: gate on GetBuildNumber()
    // wherever 0 is ambiguous.
    enum ContactTail : int {
        kTailGenLevel  = 0,   // offset 144 (build >= 20000): the touched actor's ERECTION LEVEL -
                              //   0 = absent (female / no GEN rig / older PPB), 1 = level 0 (flaccid),
                              //   N = level N-1 (what PPB asserts right now, FingerRig::genLevel)
        kTailArea      = 1,   // offset 145 (build >= 20108): [API: WHERE 1] Area of the reported capsule (0 = not known)
        kTailChild     = 2,   // offset 146 (build >= 20108): [API: WHO] 1 = the touched actor is a CHILD (below)
        kTailSide      = 3,   // offset 147 (build >= 20108): Side of the reported capsule
        kTailChoke     = 4,   // offset 148 (build >= 20109): 1 = THIS contact's hand is choking the
                              //   touched actor (THE CHOKE SIGNAL, top of file; ContactIsChoke below)
        // (build >= 20110) THE BODY PARTS AS A WHOLE, top of file. All seven are written on every contact, every tick.
        kTailPart      = 5,   // offset 149: Part of the reported capsule (0 = the Area says it all)
        kTailWhere     = 6,   // offset 150: Where - the portion of that part
        kTailStage     = 7,   // offset 151: the deepest depth sensor reached (0 = at the lips / rim only)
        kTailDepthPct  = 8,   // offset 152: percent of her canal (0 = not measured; can pass 100)
        kTailShaftState = 9,  // offset 153: ShaftState of the TOUCHED actor
        kTailSourcePart = 10, // offset 154: SourcePart - which part of the player
        kTailChildWord = 11,  // offset 155: ChildPart - children only
        kTailFirstFree = 12,  // offsets 156, 158, 159: zero, reserved
        kTailTouchWord = 13,  // offset 157 (build >= 20111): [API: WITH WHAT] TouchWord - filled since PPB B122 (word v2 since B125); 0 under the children's rules
    };
    // ── WITH WHAT, 3: THE TOUCH'S WORD (byte 157) ── how a hand touches, as one adjective: "a gentle hand", "a firm hand". A touch in between has no word, and neither has one
    // PPB cannot read (she walks, a part without the reading, anything that is no hand). No unit, no number. FIRM: the touched part moved past its own firm bar (it stays for the touch), or a
    // push / shove / knockdown / sweep by that hand. GENTLE: under its gentle bar for 0.5 s, or a short tap (said on its End). Her eye: his finger only. Seated / lying: her breast and butt only.
    enum TouchWord : int {
        kTouchNoWord = 0,     // none, or not measured
        kTouchGentle = 1,     // barely touching
        kTouchFirm   = 2,     // pushed further
    };
    static_assert(offsetof(PpbTouchContact, _reserved) == 144, "the reserved tail starts at byte 144");
    // ★ kTailChild - THE CHILD FLAG (build >= 20108). 1 when the touched actor is a child: a
    //   child race (the race record's Child flag) or a body on a PPB CHILD skeleton; build >= 20110: also an actor whose age PPB
    //   cannot read, and EVERY touched actor while the player is one PPB would call a child. A consumer
    //   MUST apply NON-ADULT handling only to a contact carrying it: no arousal, no intimate or
    //   sexual narration, no adult keys, prompts or reactions - whatever the capsule's name or
    //   region says. (What PPB itself publishes for children is listed in the coverage contract
    //   at the top of this file.)
    inline unsigned char ContactGenLevel(const PpbTouchContact& c) { return c._reserved[kTailGenLevel]; }
    inline int           ContactArea(const PpbTouchContact& c)     { return c._reserved[kTailArea]; }
    inline bool          ContactIsChild(const PpbTouchContact& c)  { return c._reserved[kTailChild] != 0; }
    inline int           ContactSide(const PpbTouchContact& c)     { return c._reserved[kTailSide]; }
    // ★ kTailChoke - THE CHOKE FLAG (build >= 20109). 1 on every HAND contact (source FINGER /
    //   PALM / FIST / HAND / GRAB; raw AND digest) whose wand is the hand that is choking the
    //   touched actor right now - whatever capsule that contact names (the jaw, a collarbone, the
    //   back of the neck: a hand around a throat touches all of them). 0 on every other contact;
    //   always written, re-stamped on every event (End included). Its edges are the events
    //   PPB_ChokeStart / PPB_ChokeEnd. Never 1 on a child, a mannequin, a werewolf or a legacy
    //   skeleton.
    inline bool          ContactIsChoke(const PpbTouchContact& c)  { return c._reserved[kTailChoke] != 0; }
    // The first build that can publish the choke signal. Gate on GetBuildNumber() >= kBuildChoke
    // (never ==); on an older build the events never fire and kTailChoke reads 0.
    enum : unsigned int { kBuildChoke = 20109 };

    // The first build that fills the bytes below and has slots 22-33. Gate on GetBuildNumber() >= kBuildParts: on an older build
    // they all read 0, which also means "no part".
    enum : unsigned int { kBuildParts = 20110 };
    inline int ContactPart(const PpbTouchContact& c)         { return c._reserved[kTailPart]; }
    inline int ContactWhere(const PpbTouchContact& c)        { return c._reserved[kTailWhere]; }
    inline int ContactStage(const PpbTouchContact& c)        { return c._reserved[kTailStage]; }
    inline int ContactDepthPercent(const PpbTouchContact& c) { return c._reserved[kTailDepthPct]; }
    inline int ContactShaftState(const PpbTouchContact& c)   { return c._reserved[kTailShaftState]; }
    inline int ContactSourcePart(const PpbTouchContact& c)   { return c._reserved[kTailSourcePart]; }
    inline int ContactChildWord(const PpbTouchContact& c)    { return c._reserved[kTailChildWord]; }

    // The first build with the fluid (source kind 9, wand 2), PPB_Squirt and byte 157. On an older build none of them ever comes; nothing else changes: no slot was added.
    enum : unsigned int { kBuildFluid = 20111 };
    inline int ContactTouchWord(const PpbTouchContact& c)    { return c._reserved[kTailTouchWord]; }   // TouchWord
    // The first build that sends PPB_Strokes (the special "strokes"). On an older build it never comes; nothing else changes: no slot, no byte, no field.
    enum : unsigned int { kBuildStrokes = 20112 };

    // ── two answers for slots 25 / 26 (build 20110) ── YOU set `size` = sizeof(the struct) before the call; PPB fills no more than
    // that and writes back how much it filled. Later builds append fields: a consumer compiled today keeps working.
    struct PpbShaftInfo {
        unsigned int  size;
        unsigned char state;       // ShaftState
        signed char   level;       // PPB's stroke level 0..7; -1 = not known
        signed char   heldBy;      // which of the PLAYER's hands holds it: 0 right, 1 left, -1 none
        unsigned char futa;        // 1 = a woman's
        float         erect;       // 0..1, from its drawn length
        float         lengthU;     // base -> tip, game units
        float         tipU[3];     // the tip's skin, world
        float         tipR;        // the tip capsule's radius
        int           nSeg;        // 6, or 0 when no pose was read
        float         a[6][3], b[6][3], r[6];   // its capsules: [0] the base piece .. [5] the tip; in each, a = the end toward the base, b = the end toward the tip (world, game units)
    };
    struct PpbOpeningInfo {
        unsigned int  size;
        unsigned char live;        // 1 = her Havok opening / lips stand; 0 = the static capsules answer
        unsigned char covered;     // 1 = her clothes close it: PPB publishes nothing on it
        unsigned char stages;      // how many depth sensors it has: 2 / 2 / 3
        unsigned char _pad;
        float         open;        // 0..1, how far it stands open now
        float         lengthU;     // her canal, mouth -> end (0 = the mouth, or no Havok opening)
        float         mouthU[3], endU[3];   // world; 0 when lengthU is 0
        struct By { unsigned char stage, atEnd, _pad[2]; int percent; float inU; } by[3];   // 0 his shaft, 1 his right hand, 2 his left (her mouth: stage alone)
    };
    static_assert(sizeof(PpbShaftInfo) == 204 && sizeof(PpbOpeningInfo) == 76, "append only, at the end");

    // phase = Phase above. The pointer is valid only for the duration of the call — copy it.
    using PpbTouchCallback = void (*)(const PpbTouchContact* contact, int phase);

    // ── the interface ── vtable is append-only, slot numbers in comments are the contract.
    // THE API needs five: GetBuildNumber (00), AddTouchCallback (07), GetContacts (03) or GetRawContacts (08), IsAdultActor (23) - and the words of a number:
    // SubRegionName (12), AreaName (19). Every other method: internal, kept for old readers.
    class IPpbTouchInterface1 {
    public:
        virtual unsigned int GetBuildNumber() = 0;                                       // 00
        // Is this actor carrying a PPB-driven body right now? false = not covered
        // (creature/child/unmapped race/maleGeometry 0) — use your fallback path.
        // (build >= 20108: a child on a PPB skeleton answers TRUE - touch + push only, see the
        // coverage contract; a mannequin answers false.)
        virtual bool IsDriven(unsigned int actorFormId) = 0;                             // 01
        // Writes the skeleton id ("human"...) into out, returns its length; 0 = not driven.
        virtual int  GetSkeleton(unsigned int actorFormId, char* out, int cap) = 0;      // 02
        // Snapshot of all live contacts (player-vs-NPC in revision 1). Returns the count
        // copied (<= max). Cheap: copies from a double-buffered snapshot. ★ build >= 20111: the fluid behind the hands (wand 2).
        virtual int  GetContacts(PpbTouchContact* out, int max) = 0;                     // 03
        // Live world geometry of one capsule: endpoints A/B and radius, game units.
        // leftTwin selects the L twin body on limb slots. False = no such capsule.
        // ★ build >= 20108, a REBUILT skeleton: a child index PAST a slot's list is a Havok
        // BODY-PART capsule address - head: the mouth (lips + 2 pass-through sensors); COM: the
        // vaginal + anal parts; spine2 / COM: the breast / butt outer shells (reserved: false until
        // a live part runs) - and kSlotGen children 4.. = the static shlong, kSlotTail children 0.. = the static tail
        // (build >= 20108, no SMP tail rig up). It answers true while
        // that capsule is her live touch surface (a covered shlong reads false).
        // skel1b (M2-S2): MAIN THREAD ONLY (build >= 20108: it resolves her capsule layout and reads PPB's per-actor dress state).
        virtual bool ReadCapsule(unsigned int actorFormId, int slot, bool leftTwin,
                                 int child, float aOutU[3], float bOutU[3], float* rOutU) = 0;  // 04
        // The shipped name for (slot, child) on the human-female reference map, or null
        // for unnamed/race-specific children. Static strings — never freed.
        // ★ build >= 20108: the reference map is the REBUILT human-female skeleton PPB ships
        // (its list children + body-part addresses); a limb slot answers its RIGHT twin's name
        // (the names carry the side word; this form has no leftTwin); pads and seeds are null;
        // the garment pseudo-slots answer as before. It cannot know the actor: prefer the
        // contact's own bodyPart, or CapsuleNameOf (slot 16). RegionOf (09) and SubRegionOf (11)
        // answer from the same map.
        virtual const char* CapsuleName(int slot, int child) = 0;                        // 05
        // Live child count of a slot's list shape; 0 = single plain capsule (address it
        // as child 0); -1 = actor not driven / no body.
        // ★ build >= 20108, a REBUILT skeleton with Havok body parts on that slot (head, spine2,
        // COM, kSlotGen, kSlotTail): one past the LAST body-part address, so 0 .. ChildCount-1 covers every
        // address ReadCapsule answers.
        // skel1b (M2-S2): MAIN THREAD ONLY (build >= 20108: it resolves her capsule layout).
        virtual int  ChildCount(unsigned int actorFormId, int slot) = 0;                 // 06
        // Register a touch callback (main thread; fires alongside the mod events, same
        // rate limit). Returns false if the callback table is full. ★ build >= 20111: the fluid too (wand 2).
        virtual bool AddTouchCallback(PpbTouchCallback cb) = 0;                          // 07
        // ── appended 2026-07-30 (revision 1 stays revision 1: append-only, never reordered) ──
        // The RAW stream: one contact per (actor, wand, source class), every capsule, no
        // region grouping. GetContacts() above is the DIGEST. Most consumers want the digest. ★ build >= 20111: the fluid behind the hands (wand 2).
        virtual int  GetRawContacts(PpbTouchContact* out, int max) = 0;                  // 08
        // Region of a (slot, child) — see Region. 0 = unknown. (build >= 20108: the rebuilt
        // human-female reference map - see CapsuleName.)
        virtual int  RegionOf(int slot, int child) = 0;                                  // 09
        // Human-readable region name ("Face", "Intimate", ...); static string, never freed.
        virtual const char* RegionName(int region) = 0;                                  // 10
        // ── appended 2026-07-31 ──────────────────────────────────────────────────────────
        // SubRegion of a (slot, child) — the finer bucket, and the depth ladder. 0 = unknown.
        // (build >= 20108: the rebuilt human-female reference map - see CapsuleName; per actor:
        // SubRegionOfActor, slot 17.)
        // Garment chords: pass kSlotTail/kSlotHair with the chord index; tail resolves to
        // base/mid/tip using the LIVE chord count of the nearest rig.
        virtual int  SubRegionOf(int slot, int child) = 0;                               // 11
        // Human-readable sub-region name ("Face surface", "In mouth", "Mouth wall",
        // "Intimate - vaginal (deep)", "Tail - tip", ...); static string, never freed.
        virtual const char* SubRegionName(int subRegion) = 0;                            // 12
        // How far in: SubRegionDepthLevel, 0 surface .. 3 deepest. Use this when you only
        // care whether something went inside, not exactly where.
        virtual int  SubRegionDepth(int subRegion) = 0;                                  // 13
        // ── appended 2026-08-01 ──────────────────────────────────────────────────────────
        // "Iron Rapier" / "Steel Mace" is in sourceName; these say what it IS.
        virtual const char* WeaponClassName(int weaponClass) = 0;                        // 14
        // WeaponEdge for a class: blade / blunt / pierce. Use this rather than switching on
        // every class, so appended classes keep working.
        virtual int  WeaponEdgeOf(int weaponClass) = 0;                                  // 15
        // ── appended 2026-11-13 (build 20108, the PPB Skeleton rebuild) ─────────────────────────
        // ACTOR-AWARE answers. A capsule's meaning depends on the skeleton the actor wears (sex,
        // race, a rebuilt or today's NIF, a child): these answer for THAT actor exactly what a
        // contact on (slot, leftTwin, child) would carry. MAIN THREAD ONLY (they resolve her
        // capsule layout). leftTwin selects the L twin on limb slots (ignored elsewhere). An actor
        // PPB does not drive / no such capsule -> null, 0 or -1. Gate on GetBuildNumber() >= 20108.
        //
        // The name a contact on that capsule publishes - the bare name, without the digest's
        // "Region(...)" wrapper and without the "L "/"R " limb prefix today's skeletons get on a
        // contact. Rebuilt skeletons: the plain-English name, side word first. null = never
        // published (a pad, a parked seed, an internal shell, a child's non-touch area) or unnamed
        // (a contact there reads "<slot>.C<n>"). Static string - never freed.
        virtual const char* CapsuleNameOf(unsigned int actorFormId, int slot, bool leftTwin,
                                          int child) = 0;                                // 16
        // SubRegion of that capsule for that actor (kSubNone = unknown / never published).
        virtual int  SubRegionOfActor(unsigned int actorFormId, int slot, bool leftTwin,
                                      int child) = 0;                                    // 17
        // Area of that capsule for that actor (kAreaNone = not known - see Area).
        virtual int  AreaOf(unsigned int actorFormId, int slot, bool leftTwin, int child) = 0;   // 18
        // "Head", "Front Chest", "Upper Arm" ... (with its space); "" for kAreaNone, "?" out of
        // range. Static string - never freed.
        virtual const char* AreaName(int area) = 0;                                      // 19
        // The capsule's ROLE: its stable identity on every rebuilt skeleton family ("NeckFront",
        // "MouthSensorEntrance", "VagDeepRingL", "HeadAntlerSeed3") - one anatomy = one role,
        // whatever child index it sits at in this family. CamelCase ASCII, frozen once published
        // (append-only). null = no role: today's (legacy) skeletons, an unrecognised layout, a pad,
        // and every CHILD (a child's capsules are never published by role). Static string.
        virtual const char* CapsuleRole(unsigned int actorFormId, int slot, bool leftTwin,
                                        int child) = 0;                                  // 20
        // The reverse: the child index of the capsule with that ROLE on that slot of that actor
        // (a ragdoll list child, or a Havok body-part address past the list - see ReadCapsule).
        // leftTwinOut (may be null) = whether it sits on the L twin body. -1 = no such role on that
        // slot of this actor (a legacy skeleton, a child, a role this family does not carry).
        virtual int  ChildOfRole(unsigned int actorFormId, int slot, const char* roleName,
                                 bool* leftTwinOut) = 0;                                 // 21
        // ── appended 2026-12-22 (build 20110) ── MAIN THREAD ONLY. Gate on GetBuildNumber() >= kBuildParts.
        // PPB's own child rule for ANY actor, contact or not, driven or not: the race's Child flag, races and records that are
        // young by name, plugin or voice, a body on a child skeleton. The engine's IsChild() misses some of them.
        virtual bool IsChildActor(unsigned int actorFormId) = 0;                         // 22
        // The AGE question only: true when nothing PPB can read says child or mannequin and everything it needs does read; anything
        // unreadable = false. (A dog answers true.) Ask this one before anything adult is told to, or about, an actor - every
        // onlooker, partner and listener. It cannot know a child whose record says nothing of it: keep your own list of names too.
        virtual bool IsAdultActor(unsigned int actorFormId) = 0;                         // 23
        // LivePart bits: which Havok parts stand on this actor right now. 0 = none (or no adult, or the host switched apiLiveSurface off).
        virtual unsigned int LiveParts(unsigned int actorFormId) = 0;                    // 24
        // His Havok shaft (0x14 = the player's): state, level, who holds it, its six capsules. False = none stands.
        virtual bool GetShaft(unsigned int actorFormId, PpbShaftInfo* out) = 0;          // 25
        // An opening of an adult: kind = orificeKind's numbers (1 vaginal, 2 anal, 3 oral). How far open, how deep his shaft and each
        // hand's fingers stand in it at this moment (the last frame; the mouth: the last contact tick). All 0 while her clothes close
        // it. False = this actor has no such opening on a rebuilt skeleton, or is no adult.
        virtual bool GetOpening(unsigned int actorFormId, int kind, PpbOpeningInfo* out) = 0;   // 26
        // Part of a capsule of that actor, and its Where (whereOut may be null); 0 = none. A child answers 0. What a contact says can
        // be coarser (a palm on a nipple).
        virtual int  PartOf(unsigned int actorFormId, int slot, bool leftTwin, int child,
                            int* whereOut) = 0;                                          // 27
        // The capsule's OWN name where bodyPart says the plain one: "Left Middle Upper Lip" for "Upper Lip". Same rules as slot 16
        // (null = never published; a child: her plain word).
        virtual const char* CapsuleFullName(unsigned int actorFormId, int slot, bool leftTwin,
                                            int child) = 0;                              // 28
        // The words of the enums, "" for 0 and for an unknown number. Static strings - never freed.
        virtual const char* PartName(int part) = 0;                                      // 29
        virtual const char* WhereName(int where) = 0;                                    // 30
        virtual const char* SourcePartName(int sourcePart) = 0;                          // 31  "Shaft Tip", "Scrotum", "Index Finger", ...
        virtual const char* ShaftStateName(int state) = 0;                               // 32  "none", "soft", "rising", "hard"
        virtual const char* ChildPartName(int childPart) = 0;                            // 33
    };

    // The messaging request. Dispatch to sender "PPB" with this struct as data; PPB fills
    // GetApiFunction synchronously. GetApiFunction(1) -> IPpbTouchInterface1*.
    struct PpbMessage {
        enum : unsigned int { kGetTouchInterface = 0x50504254 };   // 'PPBT'
        void* (*GetApiFunction)(unsigned int revision) = nullptr;
    };
}
