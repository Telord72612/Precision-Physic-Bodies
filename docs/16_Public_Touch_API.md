# PPB touch API: reference for AI agents and exact work

Scope: everything another mod can read from Precision Physic Bodies (PPB) **3.0.0, API build 20112**. Written so that an
AI agent (or a person who needs every number) can build a consumer without reading PPB's source.
People who just want to start: [INTEGRATION.md](../INTEGRATION.md).

Order of truth: [`src/PpbTouchAPI.h`](../src/PpbTouchAPI.h) (the contract) > this file > INTEGRATION.md. Working examples:
[`examples/`](../examples). A complete consumer: [VRTouchEvents](https://github.com/Telord72612/VRTouchEvents).

## 0. Rules for a consumer

1. **Read six answers, nothing else:** WHO, WHERE 1, WHERE 2, WITH WHAT, DURATION, SPECIAL (section 1). Every other field and
   method still works and never moves, but is kept for old readers. Do not build new code on it.
2. **Gate on the build with `>=`, never `==`.** A method that is newer than the installed PPB does not exist in its vtable:
   calling it is a crash. Constants: `kBuildChoke` 20109, `kBuildParts` 20110, `kBuildFluid` 20111, `kBuildStrokes` 20112.
3. **Copy the header byte for byte.** Do not retype the struct or the vtable. Do not add a virtual destructor.
4. **PPB absent is normal.** `GetApiFunction` stays null. Ship a path without PPB.
5. **Never parse meaning out of names.** Side: `ContactSide`. Area: `ContactArea`. Child: `ContactIsChild`. Names are for people to read.
6. **Always ask both words of WHERE 1.** `subRegion` alone calls chest and upper back the same.
7. **`wand` is not a bool.** 0 right, 1 left, **2 no hand** (the fluid). Test `wand > 1` before you use it as an index. The shaft (7) and the head (8) are no
   hands either, but read 0, and `R` in the event text: ask `sourceKind` first.
8. **Size per-source arrays by `kSourceCount`** and give every `switch` a default: new values are appended.
9. **Event texts: split on `|` by position and keep empty fields.** Papyrus `StringUtil.Split` drops empty fields and shifts the rest.
   Tolerate extra fields at the end.
10. **Adults only.** Before anything adult is told to, or about, an actor, ask `IsAdultActor` (Papyrus `PPB_Touch.IsAdult`) for that
    actor and for every onlooker, partner and listener. PPB has asked for the touched NPC and for the player only. "Unreadable" = not adult.
    A contact with `ContactIsChild` true allows non-adult handling only, whatever else it says.
11. **PPB never decides what a touch means.** Filter by `durationS`, by scene, by clothing on your side. Short accidental touches do arrive.
12. **Do not detect PPB's gestures yourself** from contacts. Listen to the events: two detectors for one gesture drift apart.

## 1. The six answers

| row | C++ | Papyrus question | Papyrus event text |
|---|---|---|---|
| WHO | `actorFormId`; `ContactIsChild(c)` | `GetContactActor`, `GetContactIsChild` | sender |
| WHERE 1 | `subRegion` + `ContactArea(c)`; words: slots 12 and 19 | `GetContactSubRegion`, `GetContactArea` | - |
| WHERE 2 | `bodyPart` | `GetContactBodyPart` | field 2 |
| WITH WHAT | `sourceKind`, `wand`, `sourceName`, `ContactTouchWord(c)` | `GetContactSource`, `GetContactWand` | fields 1 and 0 |
| DURATION | `durationS` | `GetContactDuration` | number of `PPB_TouchEnd` |
| SPECIAL | mod events, section 7 | mod events | - |

- The toucher is always the player (`toucherFormId` 0x14).
- `bodyPart` reads `Region(part)` in the callback, in `GetContacts`, in the events and in Papyrus: `Arm(Left Forearm)`. In `GetRawContacts` it is
  the bare name: `Left Forearm`. A child: the plain word everywhere, with the side where it has one (`Left Shoulder`).
- The touch's word (gentle / firm) and the fluid (source 9) exist in C++ only. Fingers, palm, fist, hand, a held object, the shaft and the head can have a word;
  a grab, a weapon and the fluid never. Her eye: the finger only.

## 2. Connect (C++)

```cpp
PPBAPI::PpbMessage msg{};
SKSE::GetMessagingInterface()->Dispatch(PPBAPI::PpbMessage::kGetTouchInterface, &msg, sizeof(msg), "PPB");
PPBAPI::IPpbTouchInterface1* ppb = msg.GetApiFunction ? static_cast<PPBAPI::IPpbTouchInterface1*>(msg.GetApiFunction(1)) : nullptr;
```

Message type `'PPBT'` = `0x50504254`, receiver `"PPB"`, at or after `kPostLoad`; answered inside the call. Revision 1 is the only one.
Register the callback **once per process**: at most 8 callbacks, no way to unregister, and it survives save loads.

## 3. The contact, 160 bytes

`struct PpbTouchContact`. `[API]` = one of the six answers. The rest is kept for old readers.

| offset | field | meaning |
|---|---|---|
| 0 | `unsigned actorFormId` | **[API WHO]** |
| 4 | `unsigned toucherFormId` | always 0x14 |
| 8 | `int slot` | body slot 0-11 (hand, forearm, upper arm, head, spine0, spine1, spine2, neck, thigh, calf, foot, pelvis); 100 tail, 101 hair (never sent by default), 102 male shaft |
| 12 | `int child` | capsule number in the slot. Differs between skeletons |
| 16 | `u8 leftTwin` | 1 = left limb |
| 17 | `u8 wand` | **[API WITH WHAT]** 0 right, 1 left, 2 no hand. Shaft and head read 0 |
| 18 | `u8 sourceKind` | **[API WITH WHAT]** section 4 |
| 20 | `float distU` | surface distance in game units, negative = inside; callback and `GetContacts`: the deepest of the visit |
| 24 | `float durationS` | **[API DURATION]** from the first moment of contact, not from the first event |
| 28 | `char bodyPart[48]` | **[API WHERE 2]** |
| 76 | `char skeleton[12]` | `human`, `argonian`, `khajiit`, `draenei`, `werewolf` |
| 88 | `char sourceName[48]` | **[API WITH WHAT]** weapon or object name; shaft: `tip` / `shaft` / `scrotum`; head: `mouth` / `face` / `head`; fluid: `cum`; a hand: empty |
| 136 | `u8 region` | coarse bucket |
| 137 | `u8 subRegion` | **[API WHERE 1]** section 4 |
| 138 | `u8 depth` | 0 surface, 1 opening, 2 inside, 3 deepest |
| 139 | `u8 weaponClass` | slot 14 names it |
| 140 | `u8 weaponEdge` | 1 blade, 2 blunt, 3 pierce |
| 141 | `u8 engineContact` | 1 = the game's own physics reported it (weapons only) |
| 142 | `u8 orificeKind` | 0 none, 1 vaginal, 2 anal, 3 oral |
| 143 | `u8 orificeOpen` | 0-255 = how far that opening stands open |
| 144 | `u8 _reserved[16]` | the tail, below |

The tail: read it with the inline helpers of the header.

| byte | helper | since | meaning |
|---|---|---|---|
| 144 | `ContactGenLevel` | 20000 | erection level + 1; 0 = none |
| 145 | `ContactArea` | 20108 | **[API WHERE 1]** section 4 |
| 146 | `ContactIsChild` | 20108 | **[API WHO]** 1 = child rules apply |
| 147 | `ContactSide` | 20108 | 0 centre, 1 her right, 2 her left |
| 148 | `ContactIsChoke` | 20109 | 1 = this hand is choking her |
| 149, 150 | `ContactPart`, `ContactWhere` | 20110 | the whole part, and which portion of it |
| 151 | `ContactStage` | 20110 | depth sensors reached: mouth 0-2, anus 0-2, vagina 0-3. 0 = not in |
| 152 | `ContactDepthPercent` | 20110 | percent of her own canal, can pass 100; 0 = not measured |
| 153 | `ContactShaftState` | 20110 | the touched man: 0 none, 1 soft, 2 rising, 3 hard |
| 154 | `ContactSourcePart` | 20110 | which part of the player touched |
| 155 | `ContactChildWord` | 20110 | children only, section 9 |
| 156, 158, 159 | - | - | zero, reserved |
| 157 | `ContactTouchWord` | 20111 | **[API WITH WHAT]** 0 no word, 1 gentle, 2 firm (filled since PPB 3.0.0) |

## 4. The numbers

Values are frozen. New ones are appended.

**`sourceKind`** (10 = `kSourceCount`)

| value | name | what |
|---|---|---|
| 0 | `kSourceFinger` | the index fingertip |
| 1 | `kSourcePalm` | the open hand |
| 2 | `kSourceFist` | the closed hand |
| 3 | `kSourceHand` | a hand, pose not clear |
| 4 | `kSourceGrab` | HIGGS holds this NPC with that hand |
| 5 | `kSourceWeapon` | the drawn weapon |
| 6 | `kSourceObject` | a thing held in the hand |
| 7 | `kSourceGenital` | the player's shaft, only while bare |
| 8 | `kSourceHead` | the player's head |
| 9 | `kSourceFluid` | the player's climax (section 6) |

**`subRegion`** with the exact words of `SubRegionName` (slot 12)

| | | | |
|---|---|---|---|
| 0 `(none)` | 1 `Head` | 2 `Head (temple / ear)` | 3 `Face surface` |
| 4 `Mouth opening` | 5 `In mouth` | 6 `In mouth (deep floor)` | 7 `Mouth wall` |
| 8 `Neck` | 9 `Shoulder cap` | 10 `Rib cage / back` | 11 `Breast` |
| 12 `Belly / midriff` | 13 `Waist band` | 14 `Shoulder` | 15 `Upper arm` |
| 16 `Forearm` | 17 `Palm` | 18 `Pelvis / hip` | 19 `Pelvis - orifice ring` |
| 20 `Glute` | 21 `Intimate - external` | 22 `Intimate - vaginal (opening)` | 23 `Intimate - vaginal (deep)` |
| 24 `Intimate - vaginal (deepest)` | 25 `Intimate - anal (opening)` | 26 `Intimate - anal (deep)` | 27 `Thigh` |
| 28 `Calf` | 29 `Foot` | 30 `Tail - base (root third)` | 31 `Tail - mid (middle third)` |
| 32 `Tail - tip (far third)` | 33 `Hair` | 34 `Intimate - penis` | 35 `Intimate - scrotum` |

**Area** with the exact words of `AreaName` (slot 19). 0 = not known: a skeleton PPB has not rebuilt (Draenei women, werewolves, Erin men) or hair. Use `subRegion` there.

| | | | |
|---|---|---|---|
| 0 `(not known)` | 1 `Head` | 2 `Face` | 3 `Mouth` |
| 4 `Neck` | 5 `Throat` | 6 `Shoulder` | 7 `Front Chest` |
| 8 `Breast` | 9 `Upper Back` | 10 `Belly` | 11 `Lower Back` |
| 12 `Waist` | 13 `Hip` | 14 `Butt` | 15 `Groin` |
| 16 `Vagina` | 17 `Anus` | 18 `Penis` | 19 `Scrotum` |
| 20 `Upper Arm` | 21 `Forearm` | 22 `Wrist` | 23 `Hand` |
| 24 `Thigh` | 25 `Knee` | 26 `Calf` | 27 `Ankle` |
| 28 `Foot` | 29 `Tail` |  |  |

**How deep = WHERE 1:**

| opening | 1st step (at it, not in) | 2nd | 3rd |
|---|---|---|---|
| mouth | 4 `Mouth opening`, spots `Upper Lip` / `Lower Lip` / `Mouth's Lips` | 5 `In mouth`, spots `Mouth Entrance` / `In Mouth` | 7 `Mouth wall`, `Back Of Mouth` |
| vagina | 22, spots `Left Labia` / `Right Labia` / `Vaginal Entrance` | 23, `Middle Vaginal Wall` | 24, `Deep Vaginal Wall` |
| anus | 25, spots `Anal Rim` / `Anal Entrance` | 26, `Deep Anal Wall` | - |

Two of the upper lip's spots carry sub-region 3 `Face surface`: with area 3 `Mouth` they are lips. Clothes close an opening: nothing is reported in it then. Every spot with its words: [`PPB_Touch_API_Contact_List.xlsx`](../PPB_Touch_API_Contact_List.xlsx).

## 5. Methods (vtable slots, append-only)

A consumer needs these: **00** `GetBuildNumber`, **07** `AddTouchCallback`, **03** `GetContacts` or **08** `GetRawContacts`, **12** `SubRegionName`,
**19** `AreaName`, **23** `IsAdultActor`.

| slot | method | since |
|---|---|---|
| 00 | `unsigned int GetBuildNumber()` | before 20108 |
| 01 | `bool IsDriven(unsigned int actorFormId)` | before 20108 |
| 02 | `int GetSkeleton(unsigned int actorFormId, char* out, int cap)` | before 20108 |
| 03 | `int GetContacts(PpbTouchContact* out, int max)` | before 20108 |
| 04 | `bool ReadCapsule(unsigned int actorFormId, int slot, bool leftTwin, int child, float aOutU[3], float bOutU[3], float* rOutU)` | before 20108 |
| 05 | `const char* CapsuleName(int slot, int child)` | before 20108 |
| 06 | `int ChildCount(unsigned int actorFormId, int slot)` | before 20108 |
| 07 | `bool AddTouchCallback(PpbTouchCallback cb)` | before 20108 |
| 08 | `int GetRawContacts(PpbTouchContact* out, int max)` | before 20108 |
| 09 | `int RegionOf(int slot, int child)` | before 20108 |
| 10 | `const char* RegionName(int region)` | before 20108 |
| 11 | `int SubRegionOf(int slot, int child)` | before 20108 |
| 12 | `const char* SubRegionName(int subRegion)` | before 20108 |
| 13 | `int SubRegionDepth(int subRegion)` | before 20108 |
| 14 | `const char* WeaponClassName(int weaponClass)` | before 20108 |
| 15 | `int WeaponEdgeOf(int weaponClass)` | before 20108 |
| 16 | `const char* CapsuleNameOf(unsigned int actorFormId, int slot, bool leftTwin, int child)` | 20108 |
| 17 | `int SubRegionOfActor(unsigned int actorFormId, int slot, bool leftTwin, int child)` | 20108 |
| 18 | `int AreaOf(unsigned int actorFormId, int slot, bool leftTwin, int child)` | 20108 |
| 19 | `const char* AreaName(int area)` | 20108 |
| 20 | `const char* CapsuleRole(unsigned int actorFormId, int slot, bool leftTwin, int child)` | 20108 |
| 21 | `int ChildOfRole(unsigned int actorFormId, int slot, const char* roleName, bool* leftTwinOut)` | 20108 |
| 22 | `bool IsChildActor(unsigned int actorFormId)` | 20110 |
| 23 | `bool IsAdultActor(unsigned int actorFormId)` | 20110 |
| 24 | `unsigned int LiveParts(unsigned int actorFormId)` | 20110 |
| 25 | `bool GetShaft(unsigned int actorFormId, PpbShaftInfo* out)` | 20110 |
| 26 | `bool GetOpening(unsigned int actorFormId, int kind, PpbOpeningInfo* out)` | 20110 |
| 27 | `int PartOf(unsigned int actorFormId, int slot, bool leftTwin, int child, int* whereOut)` | 20110 |
| 28 | `const char* CapsuleFullName(unsigned int actorFormId, int slot, bool leftTwin, int child)` | 20110 |
| 29 | `const char* PartName(int part)` | 20110 |
| 30 | `const char* WhereName(int where)` | 20110 |
| 31 | `const char* SourcePartName(int sourcePart)` | 20110 |
| 32 | `const char* ShaftStateName(int state)` | 20110 |
| 33 | `const char* ChildPartName(int childPart)` | 20110 |

- **Main thread only.** All answers are cheap snapshot reads.
- The callback runs on the main thread. The contact pointer dies with the call. Do not block.
- Name functions return static strings: never free them.
- `CapsuleName`, `RegionOf`, `SubRegionOf` (05, 09, 11) answer for a human woman, because they don't know the actor. Prefer the contact, or slots 16-19.
- `PpbShaftInfo` / `PpbOpeningInfo` (25, 26): set `size = sizeof(...)` before the call.

## 6. The touch stream

| | grouped (use this) | raw |
|---|---|---|
| C++ | `AddTouchCallback`, `GetContacts` | `GetRawContacts` |
| events | `PPB_TouchStart`, `PPB_Touch`, `PPB_TouchEnd` | `PPB_TouchRawStart`, `PPB_TouchRaw`, `PPB_TouchRawEnd` (off by default) |
| one contact per | NPC + hand + sub-region. All of one vagina or one anus is one visit; shaft and head are visits of their own | NPC + hand + kind of source |
| spot named | the one touched longest | the one touched now |

- PPB looks 4 times a second (player setting, 2 to 30). Do not assume a rate.
- As shipped a touch is told at the first look that sees it, with `durationS` 0.00. The player can make PPB wait (0 to 1 s; up to 0.25 changes nothing at 4 looks a
  second). `durationS` always counts from the first moment.
- A vaginal or anal visit names the ring held longest, not the deepest one. How deep the visit went: `ContactStage`.
- "Touch" starts at 1.0 unit of distance (about 1.4 cm) and ends beyond 1.75; breasts without live physics reach a little farther. For real pressure ask `distU < 0`.
- A grouped touch ends when 2 looks in a row did not see it, so the seconds on End are up to 0.5 too long. No End is sent across a save load: clear your state there.
- Changing the pose of the hand (finger to fist) does not restart a grouped touch. Sliding from the cheek into the mouth does.
- At most 3 NPCs are watched at once (player setting, 1 to 8), nearest first, within 300 units.
- Size your buffer for 32 contacts (`GetContacts`: at most 16 touches, the rest is fluid). With both hands, the head and a held object several live side by side.
- The spot of a running touch can change: read it on every event.
- Event text: `"<L|R>|<source>|<Region(part)>|<skeleton>"`. Source: `FINGER`, `PALM`, `FIST`, `HAND`, `GRAB`, `WEAPON:<name>`, `OBJECT:<name>`,
  `GENITAL:<part>`, `HEAD:<part>`. The number: distance on Start and Touch, **seconds on End**.
- **The fluid is never in an event and never in a Papyrus function.** There, use `PPB_CumHit` and `PPB_CumDone`.
- A sheathed weapon touches nothing. A hand that holds a weapon or a thing reports only that, not its fingers or palm.

**Fluid (source 9, `wand` 2, build 20111):** every spurt that lands on or in a woman is a contact of its own with its own Start and End, 1.5 s apart. Four spurts
inside = four contacts that read alike. Count the Starts and never merge them.

## 7. Special events

SKSE mod events, main thread. Sender = the actor it happened to, except where it says "the player". PPB writes a `|` in a name as `/`, except in
`PPB_GestureDeviceEquipped` and `PPB_GesturePlug` "in" (no known item has one).
Fields are appended, never renumbered. No event is sent for a child, except `PPB_PushReaction` and `PPB_PushPress`.

### The API's own

| event | text | number |
|---|---|---|
| `PPB_PushReaction` | `<push\|shove\|dropped\|sweeped>\|<name>\|<hand>\|<slot>\|<child>\|<leftTwin>\|<afterShove>` | 0 |
| `PPB_MouthLips` | `R\|LIPS\|HEAD` = a kiss. Without `HEAD` = a finger at the lips | 1 begins, 0 ends |
| `PPB_ChokeStart` | `<R\|L>\|choke` | hand |
| `PPB_ChokeEnd` | `<R\|L>\|choke\|<letgo\|lost\|gone\|off>` | seconds |
| `PPB_EyeTouch` | `<start\|end>\|<R\|L>\|<finger\|drop>\|<hand>` (R / L = her eye) | end: seconds |
| `PPB_GestureGearEquipped` | `<name>\|<slotMask>\|<force 0-2>\|<ordinary>\|<locked>` | 0 |
| `PPB_GestureDeviceEquipped` | `<name>\|<class>\|<locked>\|<quest>\|<siteMask>\|<slotMask>\|<force 0-2>` | 0 |
| `PPB_GestureEquipRefused` | `<name>\|<slotMask>\|<slot\|clothing\|place\|refused>\|<blocker>\|<isDD>\|<class>\|<zone>` | hand |
| `PPB_GestureUndressEnd` | `<name>\|<slotMask>\|<done>\|<isDD>\|<capsule>\|<class>\|<reason>\|<sentence>` | 0 |
| `PPB_GesturePlug` | `<in\|out>\|<name>\|<class>\|<siteMask>\|<leftHand>` | 0 |
| `PPB_ShaftState` | `<state>\|<was>\|<level>\|<why>\|<FormID>`; none, soft, rising, hard. Sender None when he is gone: use the FormID | new state 0-3 |
| `PPB_CumFire` (the player) | `spurts\|<hand>\|<none\|mouth\|vagina\|anus>\|<her FormID>\|<fire>` | spurts planned |
| `PPB_CumHit` | `<where>\|<R\|L\|C>\|<area>\|<part>\|<spurt>\|<fire>\|<inside>` | the spurt |
| `PPB_CumDone` (the player) | `<fire>\|<done\|scene\|covered\|gone\|held>\|<planned>\|<list>`; list = `<spurt>:<FormID>:<where>:<side>:<inside>` joined with `;` | how many landed on a woman |
| `PPB_Squirt` | `deep\|shaft\|-\|<count>` or `clitoris\|fingers\|<hand>\|<count>` | 1 |
| `PPB_Strokes` | `<clitoris strokes>\|<deep hits>\|<hand>`; `-` = no hand | 5 (seconds of the slice) |

Notes that prevent the usual mistakes:

- **One fall can be two events:** `shove`, then `dropped` with `afterShove` 1 within 1.5 s. Hold a `shove` briefly, let the fall replace it.
- **In the player's words** shove = she stumbles, trip = she falls. The event says `shove` and `dropped`.
- **`UndressEnd` also comes when the player gives up** (`done` 0). A second End with `ripfailed` can follow `done` 1: the piece did not come off, take back what
  you told. Reasons: `done`, `letgo`, `actor`, `gone`, `gate`, `paused`, `disabled`, `ripfailed`.
- **A kiss has hysteresis:** one 1 and one 0 per kiss. Do not build your own from `HEAD` contacts.
- **`PPB_MouthEnter` / `PPB_MouthThroat` move her mouth. They do not say "in".** For that read WHERE 1 (5 or 7).
- **Two NPCs at once are normal** (up to 3 m away each has her own mouth and eyes). Keep state per sender.
- **`held` in `PPB_CumDone`:** nothing was let out, because somebody not read as an adult stood close. Name no place.
- **`PPB_Strokes`:** one slice of 5 s per woman, only when something was counted. PPB keeps no total: add them up yourself. If you then trigger an
  effect of your own (for example Squirt FX), ask `IsAdultActor` for everyone near first.
- **`PPB_Squirt`** means PPB asked Squirt FX. It is not proof that the effect played.
- **Slot 57 and 48 on ordinary armour** are a shoulder piece and body / waist. Only a name that says plug or piercing makes them one.
- FormIDs in the texts above are 8 hex digits, `00000000` = nobody. Papyrus: `PPB_Touch.GetActorFromId(text)`. (`PPB_GestureClaim`, a helper, writes a decimal number.)

### Helpers, kept for old readers

`PPB_PushPress` (a press that may become a push; same fields as `PPB_PushReaction`), `PPB_GestureUndressGrip` / `GripEnd` / `UndressArm` (hold back "grabs her"
while an undress begins), `PPB_GestureClaim` (the equip event you are about to see is PPB's), `PPB_MouthEnter`, `PPB_MouthThroat`,
`PPB_PlayerMasturbation`. Their texts stand in the header.

### Restraint mods

`PPB_RestraintIntercept` and `PPB_RestraintRelease`: [`src/PpbRestraintAPI.h`](../src/PpbRestraintAPI.h).

### One event PPB listens to

`PPB_GestureSetPaused`, number 1 / 0, or `PPB_Native.SetGesturePaused(Bool)`: PPB's hand gestures rest while your scene moves an NPC's hands.

## 8. Papyrus functions

Script `PPB_Touch`, all `Global Native`; the comments in [`scripts/PPB_Touch.psc`](../scripts/PPB_Touch.psc) are the reference.

```papyrus
Int Function GetContactCount()
Actor Function GetContactActor(Int i)
String Function GetContactBodyPart(Int i)
String Function GetContactSource(Int i)
String Function GetContactWand(Int i)
String Function GetContactSkeleton(Int i)
Float Function GetContactDuration(Int i)
Float Function GetContactDistance(Int i)
String Function GetContactPacked(Int i)
String Function GetContactRegion(Int i)
String Function GetContactSubRegion(Int i)
Int Function GetContactDepth(Int i)
Int Function FindContact(Actor akWho, String asWand)
String Function GetContactWeaponClass(Int i)
String Function GetContactWeaponEdge(Int i)
Bool Function GetContactIsEngine(Int i)
String Function GetContactArea(Int i)
String Function GetContactSide(Int i)
Bool Function GetContactIsChild(Int i)
Int Function GetBuildNumber()
String Function GetContactPart(Int i)
String Function GetContactWhere(Int i)
Int Function GetContactStage(Int i)
Int Function GetContactDepthPercent(Int i)
String Function GetContactShaftState(Int i)
String Function GetContactSourcePart(Int i)
String Function GetContactChildWord(Int i)
Bool Function IsChild(Actor akWho)
Bool Function IsAdult(Actor akWho)
Int Function GetShaftState(Actor akWho)
Int Function GetLiveParts(Actor akWho)
Actor Function GetActorFromId(String asHexId)
```

- The index is only valid until the next look (0.25 s). Read all you need in one pass.
- A stale index answers `None`, `""`, -1 (duration, depth), 1e9 (distance) or 0 (stage, depth percent).
- Functions after `GetContactIsChild` need build 20110. On an older PPB they do not exist and answer 0 / "": ask `GetBuildNumber()` first.
- Caprica refuses a new event in a script that is not native. Declare your handler (empty) in an ancestor stub. Bethesda's compiler does not need that.

## 9. Who is covered

- NPCs with an XP32 skeleton and a race in `PPB_Skeletons_Added_Race.ini`: both sexes, human and elf races, Argonian, Khajiit, Draenei women, Erin, werewolves.
  `IsDriven(formId)` answers. False = use your own fallback.
- Never: other creatures, mannequins, people on another skeleton. No contact is not "not touched".
- Werewolves: touch only, plain sub-regions, no push, no gestures.
- **Children** on a PPB skeleton: touch and push only. Their contacts carry one of ten plain words (`Head`, `Face`, `Neck`, `Shoulder`, `Back`, `Arm`, `Hand`, `Knee`, `Lower Leg`, `Foot`), come only from hand, weapon or held object,
  have no `sourceName`, and read 0 in region, sub-region, depth and every byte but area, side, child and the child word. A touch that ends with the child flag and an empty
  `bodyPart`: close it and say nothing. PPB's rule is wider than `Actor.IsChild()`: use `PPB_Touch.IsChild` / `IsAdult`.
- In the player's **own** OStim or SexLab scene the finger boxes, the head and the shaft are off as shipped, so their touches stop; other touches go on. PPB does not mark
  a contact as "in a scene": ask your own scene check if you must stay quiet.

## 10. Player settings a consumer meets

`SKSE/Plugins/PPB_Settings.ini`, `[API]`: `bTouchEvents` (0 = no touch events and no kiss events; the C++ callback still runs), `iTouchNPCs`, `fTouchDelaySeconds`,
`iTouchChecksPerSecond`, `bChokeSignal`, `bTouchWord`. The push and the gestures have their own switches: a switched-off feature sends nothing.

## 11. Debugging

`contactLog = 1` in `PPB_Skeletons_Added_Race.ini` (restart) writes every grouped touch to `PPB.log`:

```
API START 000A2C94 L|PALM|Arm(Left Forearm)|human d=0.77u dur=0.00s src=GEO ... area='Forearm' side=L child=0 ...
API END   000A2C94 L|PALM|Arm(Left Forearm)|human d=0.31u dur=1.25s src=GEO ... area='Forearm' side=L child=0 ... tw=gentle
```

`src=ENG` = the game's own physics saw it (weapons), `src=GEO` = PPB measured it. A line without a reaction in your mod = the fault is on your side.
Console: `ppbcheck` (click a person first) writes `PPB_check.txt`. `PPB.log` prints the md5 of the header it was built with, `PpbTouchAPI.h md5 ...`:
compare it with your copy.

## 12. What changed, by build

| build | PPB | new |
|---|---|---|
| 20000 | 2.0.0 | men are covered, source 7 (shaft), erection byte |
| 20102 to 20106 | 2.2.0 | source 8 (head), `kSourceCount`, the kiss, `PPB_PushReaction`, equip refusals and undress reasons, `PPB_PushPress`, children and mannequins excluded |
| 20107 | 2.9 | skeleton word `werewolf` |
| 20108 | 3.0.0 | rebuilt skeletons: new names (side word first), bytes 145-147, slots 16-21, sub-regions 34 and 35, children in touch and push |
| 20109 | 3.0.0 | the choke events, byte 148 |
| 20110 | 3.0.0 | the live Havok parts as touch surface, bytes 149-155, slots 22-33, shaft / eye / climax events, the children's ten words |
| 20111 | 3.0.0 | the fluid (source 9, `wand` 2), `PPB_Squirt`, byte 157 |
| 20112 | 3.0.0 | `PPB_Strokes`, the touch's word is filled, several mouths and eyes at once |

**Coming from 2.2.0 (20106)?** Your compiled plugin keeps working. Check four things: (1) capsule names changed on every rebuilt skeleton, `cheek L` is now a name with the side
first, so route by area and side, not by name; (2) children can appear now, so honour byte 146; (3) `wand` can be 2; (4) your source arrays need 10 places.

## 13. Before you ship: a checklist

- [ ] Header copied unchanged; build gated with `>=`; works without PPB.
- [ ] Callback registered once; contact copied, not kept by pointer.
- [ ] `wand` 2, an unknown `sourceKind`, an empty `bodyPart` and area 0 don't break anything.
- [ ] Child contacts lead to nothing adult; `IsAdultActor` asked for everyone involved.
- [ ] Event texts cut by position, empty fields kept, extra fields ignored.
- [ ] State kept per NPC and per hand, and cleared on a save load.
- [ ] Short accidental touches are filtered on your side.
