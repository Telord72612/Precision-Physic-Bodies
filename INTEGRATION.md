# Use PPB's touch in your mod

Precision Physic Bodies (PPB) knows when the player touches an NPC: **who, where, with what, and for how long**.
It tells every mod that listens, about 4 times a second. You don't need PPB's source, and your mod still works
for people who don't have PPB.

PPB only reports facts. What a touch *means* is up to your mod.

This page is written for PPB 3.0.0.

> This page is for people. If you work with an AI agent, or need every number and every event text, use
> [docs/16_Public_Touch_API.md](docs/16_Public_Touch_API.md). The contract itself is [src/PpbTouchAPI.h](src/PpbTouchAPI.h).

---

## One touch = six answers

| | Question | What you get | Example |
|---|---|---|---|
| 1 | **Who** | the NPC. The one touching is always the player | Lydia |
| 2 | **Where 1** | the body area, said in two ways. Use both: the second one alone can't tell the chest from the back. For the mouth it also says how deep | `Front Chest` + `Rib cage / back` |
| 3 | **Where 2** | the exact spot | `Left Collarbone` |
| 4 | **With what** | finger, palm, fist, a grabbing hand, a weapon, a held object, the player's head or shaft. Also which hand, the name of the weapon or object, and "gentle" or "firm" | `right`, `palm`, `gentle` |
| 5 | **How long** | seconds since the touch began | `1.25` |
| 6 | **Special** | something happened: a push, a kiss, a choke, clothes put on or pulled off... | `PPB_PushReaction` |

All the spots with their words are in [PPB_Touch_API_Contact_List.xlsx](PPB_Touch_API_Contact_List.xlsx).

---

## Pick your way

| You write | Use | You get |
|---|---|---|
| a Papyrus script | **events**: PPB calls your script | who, the exact spot, with what, how long, special |
| a Papyrus script | **questions**: you ask `PPB_Touch` what touches now | who, both *where* answers, with what, how long |
| an SKSE plugin (C++) | **a callback**: PPB calls your function | everything, also gentle / firm |

Start with the events. You can add the rest later.

---

## Papyrus: events

Put this on a quest alias that is filled with the player. The full script is
[examples/PpbTouchExample.psc](examples/PpbTouchExample.psc).

```papyrus
Scriptname PpbTouchExample extends ReferenceAlias

Event OnInit()
    Listen()
EndEvent

Event OnPlayerLoadGame()      ; mod events must be asked for again after every load
    Listen()
EndEvent

Function Listen()
    RegisterForModEvent("PPB_TouchStart", "OnPpbTouchStart")
    RegisterForModEvent("PPB_TouchEnd", "OnPpbTouchEnd")
EndFunction

; asText = "hand|with what|where|skeleton", for example "L|GRAB|Arm(Left Forearm)|human"
Event OnPpbTouchStart(String asEvent, String asText, Float afDistance, Form akSender)
    Actor who = akSender as Actor
    If who
        Debug.Notification(who.GetDisplayName() + ": " + Field(asText, 1) + " on " + Field(asText, 2))
    EndIf
EndEvent

; at the end the number is how long the touch lasted, in seconds
Event OnPpbTouchEnd(String asEvent, String asText, Float afSeconds, Form akSender)
    Actor who = akSender as Actor
    If who && afSeconds >= 3.0
        Debug.Notification(who.GetDisplayName() + " was touched for " + afSeconds + " seconds")
    EndIf
EndEvent
```

Three events tell one touch: `PPB_TouchStart`, then `PPB_Touch` again and again while it lasts, then `PPB_TouchEnd`.

PPB's texts are parts with a `|` between them. **Cut them with this function, not with `StringUtil.Split`.** `Split`
skips empty parts, and then every part after the empty one is in the wrong place.

```papyrus
; Part number aiField (0 = the first) of a text like "a|b|c".
String Function Field(String asText, Int aiField)
    Int start = 0
    Int bar = StringUtil.Find(asText, "|", 0)
    While aiField > 0
        If bar < 0
            Return ""         ; the text has fewer parts
        EndIf
        start = bar + 1
        bar = StringUtil.Find(asText, "|", start)
        aiField -= 1
    EndWhile
    If bar < 0
        bar = StringUtil.GetLength(asText)
    EndIf
    If bar <= start
        Return ""             ; an empty part
    EndIf
    Return StringUtil.Substring(asText, start, bar - start)
EndFunction
```

---

## Papyrus: questions

Ask whenever you want. This works from any script, and inside `PPB_TouchStart` and `PPB_Touch` too (at `PPB_TouchEnd` the
touch is already gone):

```papyrus
Int i = PPB_Touch.FindContact(akLydia, "")            ; "" = either hand, or "L" / "R"
If i >= 0
    String area  = PPB_Touch.GetContactArea(i)        ; "Forearm"
    String spot  = PPB_Touch.GetContactBodyPart(i)    ; "Arm(Left Forearm)"
    String what  = PPB_Touch.GetContactSource(i)      ; "FINGER", "GRAB", "WEAPON:Iron Sword"...
    Float  time  = PPB_Touch.GetContactDuration(i)    ; seconds
    Int    depth = PPB_Touch.GetContactDepth(i)       ; 0 skin, 1 at an opening, 2 inside, 3 deepest
EndIf
```

- `FindContact` answers `-1` when nothing touches her.
- Read everything about a touch in one go. The number `i` can mean another touch a moment later.
- Every function is explained in [scripts/PPB_Touch.psc](scripts/PPB_Touch.psc).

---

## C++: three steps

Copy [src/PpbTouchAPI.h](src/PpbTouchAPI.h) into your project. It needs nothing else.

**1. Listen.** This is the function PPB will call, on the main thread:

```cpp
#include "PpbTouchAPI.h"
PPBAPI::IPpbTouchInterface1* g_ppb = nullptr;

void OnTouch(const PPBAPI::PpbTouchContact* c, int phase)
{
    if (phase != PPBAPI::kPhaseStart) return;                 // also: kPhaseContinue, kPhaseEnd
    SKSE::log::info("{:08X} touched on {}", c->actorFormId, c->bodyPart);
}
```

**2. Connect,** at `kPostLoad` or later:

```cpp
void Connect()
{
    PPBAPI::PpbMessage msg{};
    SKSE::GetMessagingInterface()->Dispatch(PPBAPI::PpbMessage::kGetTouchInterface, &msg, sizeof(msg), "PPB");
    if (msg.GetApiFunction)
        g_ppb = static_cast<PPBAPI::IPpbTouchInterface1*>(msg.GetApiFunction(1));
    if (!g_ppb) return;                                       // PPB is not installed. That is fine.
    if (g_ppb->GetBuildNumber() < 20112) {                    // older than PPB 3.0.0
        g_ppb = nullptr;
        return;
    }
    g_ppb->AddTouchCallback(&OnTouch);                        // once per game start
}
```

**3. Read the six answers:**

| Answer | Read |
|---|---|
| Who | `c->actorFormId` |
| Where 1 | `g_ppb->AreaName(ContactArea(*c))` and `g_ppb->SubRegionName(c->subRegion)` |
| Where 2 | `c->bodyPart` |
| With what | `c->sourceKind`, `c->wand` (0 right, 1 left; only for hands and what they hold), `c->sourceName`, `ContactTouchWord(*c)` (0 no word, 1 gentle, 2 firm) |
| How long | `c->durationS` |
| Special | the events below |

`c` is only valid during the call, so copy what you want to keep.
[examples/PpbTouchExample.cpp](examples/PpbTouchExample.cpp) turns the six answers into a sentence.

---

## The special moments

These are normal SKSE mod events. Papyrus and C++ can both hear them. The sender is the NPC it happened to.

| Event | When |
|---|---|
| `PPB_PushReaction` | she stepped back (`push`), stumbled (`shove`), was knocked down (`dropped`) or lost her footing (`sweeped`) |
| `PPB_MouthLips` | with `HEAD` as third part: the player kisses her. Number 1 = begins, 0 = ends |
| `PPB_ChokeStart`, `PPB_ChokeEnd` | the player's hand closes around her throat, and lets go |
| `PPB_EyeTouch` | a finger in the eye |
| `PPB_GestureGearEquipped`, `PPB_GestureDeviceEquipped` | the player put something on her by hand |
| `PPB_GestureEquipRefused` | the player tried, and it didn't go on. It says why |
| `PPB_GestureUndressEnd` | the player pulled something off her (third part = 1), or gave up (0) |
| `PPB_GesturePlug` | a plug went in or came out by hand |
| `PPB_ShaftState` | a man's shaft changes: none, soft, rising, hard |
| `PPB_CumFire`, `PPB_CumHit`, `PPB_CumDone` | the player's climax: it begins, it lands, it is over (sender = the player for the first and the last) |
| `PPB_Strokes`, `PPB_Squirt` | how many strokes in the last 5 seconds, and when she squirts |

Example, with the `Field` function from above:

```papyrus
; in Listen():  RegisterForModEvent("PPB_PushReaction", "OnPpbPush")
Event OnPpbPush(String asEvent, String asText, Float afNothing, Form akSender)
    If Field(asText, 0) == "shove"
        Debug.Notification(Field(asText, 1) + " stumbles")
    EndIf
EndEvent
```

What stands in each part of each text is in [docs/16_Public_Touch_API.md](docs/16_Public_Touch_API.md#7-special-events).

---

## A real example: VRTouchEvents

[VRTouchEvents](https://github.com/Telord72612/VRTouchEvents) uses this API to tell SkyrimNet what the player does, so
that NPCs answer. It goes like this:

1. PPB says: Lydia, `Forearm`, `Left Forearm`, left hand, grab, 1.25 seconds.
2. VRTouchEvents asks its own questions: is a scene running? Is there armour on that spot? Was it long enough? Did
   she already say something about it?
3. Then it writes one sentence, "The player's left hand grabs Lydia's left forearm", and gives it to SkyrimNet.

Step 2 is what your mod is really about. PPB sends every touch, also the accidental ones. The code is in
[`PpbBridge.cpp`](https://github.com/Telord72612/VRTouchEvents/blob/main/plugin/src/PpbBridge.cpp), and
[`CONNECTING_TO_PPB.md`](https://github.com/Telord72612/VRTouchEvents/blob/main/CONNECTING_TO_PPB.md) explains it.

---

## Good to know

- **Short touches happen all the time.** Walking past someone is a touch too, and 1 unit away already counts. Wait
  until a touch has lasted as long as you need.
- **Two hands are two touches.** A second spot of the same hand can be one more.
- **Gentle and firm** are never said about a grabbing hand or a weapon. A touch in between has no word at all.
- **In the player's own OStim or SexLab scene** the fingers, the head and the shaft don't touch, unless the player changed that.
- **The spot can change while a touch lasts.** The hand moves, so read it again each time.
- **Not everyone has a PPB body.** Creatures, mannequins and people without an XP32 skeleton never send a touch.
- **Children** can be touched and pushed, and that is all PPB ever says about them. In C++ ask `ContactIsChild`, in
  Papyrus `GetContactIsChild`. Nothing adult may follow from such a touch.
- **Before anything adult, ask `PPB_Touch.IsAdult(akActor)`** (C++: `IsAdultActor`) for everyone who is part of it,
  also for people standing near. It answers "no" when it is not sure. Skyrim's own `IsChild()` misses some children.
- **New things need a new PPB.** Ask `PPB_Touch.GetBuildNumber()` or `g_ppb->GetBuildNumber()`, and compare with
  `>=`, never with `==`. PPB 3.0.0 answers `20112`.
- **Nothing you use today will be taken away.** New parts are only added at the end, so ignore parts you don't know.

---

## It doesn't work?

1. Look in `Documents/My Games/Skyrim VR/SKSE/PPB.log` for the line `PPB CHECK: PASSED`.
2. In the game, click the NPC in the console and type `ppbcheck`. PPB tests itself on her and says what is missing.
3. Set `contactLog = 1` in `SKSE/Plugins/PPB_Skeletons_Added_Race.ini` and start the game again. Now every touch is
   written into `PPB.log`:

   ```
   API START 000A2C94 L|GRAB|Arm(Left Forearm)|human d=-0.72u dur=0.00s ... area='Forearm' side=L ...
   ```

   The line is there, but your mod does nothing: the problem is on your side. No line: PPB did not see the touch.
4. Set it back to `0` afterwards. It writes a lot.

Questions, or something the API can't tell you? [Open an issue](https://github.com/Telord72612/Precision-Physic-Bodies/issues).
