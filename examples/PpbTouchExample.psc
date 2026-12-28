Scriptname PpbTouchExample extends ReferenceAlias
{Example for Precision Physic Bodies (PPB): hears every touch and says it on the screen.
 Put it on a quest alias that is filled with the player. See INTEGRATION.md.}

Event OnInit()
    Listen()
EndEvent

Event OnPlayerLoadGame()      ; mod events must be asked for again after every load
    Listen()
EndEvent

Function Listen()
    RegisterForModEvent("PPB_TouchStart", "OnPpbTouchStart")
    RegisterForModEvent("PPB_TouchEnd", "OnPpbTouchEnd")
    RegisterForModEvent("PPB_PushReaction", "OnPpbPush")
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

; asText = "what happened|her name|..."
Event OnPpbPush(String asEvent, String asText, Float afNothing, Form akSender)
    String what = Field(asText, 0)
    If what == "shove"
        Debug.Notification(Field(asText, 1) + " stumbles")
    ElseIf what == "dropped" || what == "sweeped"
        Debug.Notification(Field(asText, 1) + " falls down")
    EndIf
EndEvent

; Part number aiField (0 = the first) of a text like "a|b|c".
; Do not use StringUtil.Split for PPB's texts: it skips empty parts, and every part after one moves up.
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
