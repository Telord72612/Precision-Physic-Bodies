# Precision Physic Bodies (PPB)

**A Skyrim VR mod that gives NPCs a physics body that fits their real one**, so that hands, weapons and objects touch
people where you see them. It also tells other mods exactly what the player touches.

![platform](https://img.shields.io/badge/platform-Skyrim%20VR-blue)
![plugin](https://img.shields.io/badge/SKSE-VR-green)
![version](https://img.shields.io/badge/version-3.0.0-blue)
![api](https://img.shields.io/badge/touch%20API-build%2020112-blue)

- **Players:** download, features, installation and help are on the
  [Nexus page](https://www.nexusmods.com/skyrimspecialedition/mods/186100). PPB is an adult mod.
- **Mod makers:** this page is for you.

| I want to... | Read |
|---|---|
| use PPB's touch in my mod | **[INTEGRATION.md](INTEGRATION.md)**: short, with code to copy |
| give it to an AI agent, or look up every number | **[docs/16_Public_Touch_API.md](docs/16_Public_Touch_API.md)** |
| see working code | [examples/](examples), and [VRTouchEvents](https://github.com/Telord72612/VRTouchEvents) |
| see every spot that can be touched | [PPB_Touch_API_Contact_List.xlsx](PPB_Touch_API_Contact_List.xlsx) |
| know what changed | [CHANGELOG.md](CHANGELOG.md) |
| build PPB | [BUILD.md](BUILD.md) |

---

## The touch API in one minute

One touch is six answers, told about 4 times a second:

| | | |
|---|---|---|
| **Who** | the NPC. The one touching is always the player | `actorFormId` |
| **Where 1** | the body area, and how deep for an opening | `subRegion` + area |
| **Where 2** | the exact spot, like "Left Collarbone" | `bodyPart` |
| **With what** | finger, palm, fist, grab, weapon, object, head, shaft, fluid. Which hand, which thing, gentle or firm | `sourceKind`, `wand`, `sourceName`, the touch's word |
| **How long** | seconds | `durationS` |
| **Special** | a push, a kiss, a choke, gear put on or pulled off, ... | SKSE mod events |

```papyrus
RegisterForModEvent("PPB_TouchStart", "OnPpbTouchStart")
; the event's text: "L|GRAB|Arm(Left Forearm)|human", its sender: the NPC
```

You can listen from Papyrus or from C++. C++ needs one header, [`src/PpbTouchAPI.h`](src/PpbTouchAPI.h), and nothing
else. Your mod keeps working for players without PPB, and a later PPB never takes away what you use.

---

## What PPB does

| Part | In short |
|---|---|
| **Skeletons** | about 130 collision capsules on men and 180 on women instead of 18, placed by hand on the body. Human, Argonian, Khajiit, Draenei, Erin, vanilla and RS children, werewolf |
| **Fit** | *reScale* finds an NPC's size from the spine, *reShape* finds the shape from the BodySlide files and sliders, *reFit* puts the World Collider on the armour |
| **Havok body parts** | breasts, butt, shaft, lips, eyes, openings and tails as real Havok bodies instead of CBPC or SMP |
| **Private Collider World (PCW)** | a small Havok world per NPC on a worker thread, holding everything within 5 m, so that the game's own physics step does not carry it |
| **Hands** | finger boxes that follow the hand, a head that touches, push / shove / trip / leg sweep, dressing and undressing by hand |
| **Guards and fixes** | child guard, heel fix, SetDontMove guard, Next-Gen Decapitations and Dismembering Framework fixes, the SKSE VR / RaceMenu freeze fix |

### How it sits in the game

```
VRIK            the player's body
HIGGS           the player's hands           -> PPB reads them, and hangs its frame work on HIGGS's callback
PLANCK          NPC ragdolls, always on      -> PPB chains on the same calls and runs right before PLANCK
PPB             fits the ragdoll to the body, reads touch from its own geometry, runs the PCWs
other mods      hear about it through the touch API
```

- Touch is **geometry**: PPB measures the distance between the hand and the live capsules. Listening costs no physics.
- PPB patches the game in memory only, and checks every byte first. If something is not as expected, that part stays
  off and `PPB.log` says so.
- At the start PPB tests itself and the PCW (`PPB CHECK` and `PCW CHECK` in `PPB.log`). In the game: the console
  command `ppbcheck`.

### For makers of physics plugins

A plugin can put its own Havok bodies into an NPC's PCW and collide with her World Collider. That is how
Havok Converter's hair and cloaks work (Havok Converter Lite is on the
[releases page](https://github.com/Telord72612/Precision-Physic-Bodies/releases)). The contracts are [`src/PpbRigWorldAPI.h`](src/PpbRigWorldAPI.h) and
[`src/PpbWorldColliderAPI.h`](src/PpbWorldColliderAPI.h). Restraint mods: [`src/PpbRestraintAPI.h`](src/PpbRestraintAPI.h).

---

## Files in the game folder

All in `Data/SKSE/Plugins/`:

| File | What |
|---|---|
| `PPB_Settings.ini` | the player's settings, explained line by line. Changes work while you play |
| `PPB_Skeletons_Added_Race.ini` | which races get a PPB skeleton. Also `contactLog`, which writes every touch into the log |
| `PPB_ChildGuard.ini` | add an NPC, race, plugin or voice that is a child |
| `PPB_deviceSites.txt` | where a piece of gear goes on, when its record does not say it |
| `PPB_tuning.txt`, `PPB.ini`, `PPB_Options.ini` | the inner dials. The settings file wins over them |

The log is `Documents/My Games/Skyrim VR/SKSE/PPB.log`. PPB keeps the last 5.

---

## Reporting a bug

[Open an issue](https://github.com/Telord72612/Precision-Physic-Bodies/issues) with `PPB.log`, the crash log if there is one, and
`PPB_check.txt` (type `ppbcheck` in the console first). For a freeze, add `PPB_watchdog.log`.

---

## OStrands

The installer can add an edited `0_OStrands.dll`. It is [OStrands](https://www.nexusmods.com/skyrimspecialedition/mods/195115)
by LeonVanWinkle, under the GNU General Public License v3.0. Its source is on GitLab:
**<https://gitlab.com/LilRicefield/ostrands>**.

The only thing we added is a trigger, so that PPB can ask for a strand outside of a scene. The VR fix in it is by Nemokun.
You need the original mod and its VR patch too.

---

## Credits

- **Prog0111** and **FlyingParticle** for VRIK, HIGGS and PLANCK. Skyrim VR could not be what it is today without them.
- **Groovtama** for the XP32 skeleton.
- **Ousnius, Acro748, Kreiste** and **Novelyst** for CBBE / 3BA and HIMBO.
- **Samirloon, DaydreamingDay** and **Virt-a-Mate**, for understanding breast and skinned mesh physics.
- **Aietos, LeonVanWinkle** and **lasnamees** for OCum, OStrands and Squirt FX, and **Nemokun** for the VR fix of OStrands.
- **Goutou** for [GT Softbody](https://www.nexusmods.com/skyrimspecialedition/mods/152103).
- **Acro** for the Erin Race and **isophe** for RS Children Overhaul, whose skeletons PPB's versions are based on.
- The **SKSE** team, **alandtse** (VR Address Library, CommonLib VR), **Faster HDT-SMP** and **Bullet**.

Most of the code is written with Claude Code. The collision bodies are made by hand in Gravity Sketch, and everything is
tested in VR.
