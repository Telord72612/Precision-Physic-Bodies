Scriptname PPB_OCumMarks Hidden
{(2026-12-25, B120 lane F) PPB's own global script, called by PPB.dll (PpbShlong, the main thread's VM dispatch) right before it asks OCum Ascended for a mark on a woman the player's climax
landed on. OCum paints on RaceMenu's skin layers (Body [Ovl0] ...). RaceMenu gives an NPC those layers only when a script asks for them, and OCum asks only at the start of an OStim scene:
outside a scene there was nothing to paint on. This asks for them. NiOverride (RaceMenu) is a SOFT need: PPB.dll calls this only when the game knows NiOverride.
Nothing is put on her, nothing is taken off, no node update (AddOverlays queues every layer itself, her face's too). The layers stay with her: RaceMenu's own save keeps them.}

; again = PPB.dll looked at her: RaceMenu has her on its list, her skin shows, and still no layer stands on it - put them on anew.
; -1 = she is not loaded (nothing done), 0 = RaceMenu has her on its list already (nothing done), 1 = asked for
Int Function Layers(Actor her, Bool again) Global
	If her == None
		Return -1
	EndIf
	If !her.Is3DLoaded()
		Return -1
	EndIf
	Bool had = NiOverride.HasOverlays(her)
	If had && !again
		Return 0
	EndIf
	NiOverride.AddOverlays(her)
	Utility.Wait(0.5)  ; RaceMenu builds them in the game's next frames; PPB.dll looks at her when this answers
	Return 1
EndFunction
