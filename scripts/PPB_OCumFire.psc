Scriptname PPB_OCumFire Hidden
{(2026-12-17, B100 lane S - PART 3: THE OCum SPELL, STEP 1; M/OC1_REPORT_ocum_spell.md road A) PPB's own global script, called by PPB.dll (PpbShlong, the main thread's
VM dispatch) once per spurt of the player's own Havok shlong: it casts OCum Ascended's own projectile spell from a launcher placed at the shaft's live tip toward a second
launcher at the aim point - exactly OCum's own CumShoot / FireCumBlast (OCumMaleScript.psc), without its scene gate. OCum Ascended (OCum.esp) is REQUIRED: a missing form
= false, nothing placed. No ESP record of PPB's.}

; OCum.esp's records (read on his install): SPEL 0x80E..0x811 = OCumProjectileSpellV1A100..V4A100, ACTI 0x817 = OCumProjectileLauncher
Bool Function Spurt(Float ox, Float oy, Float oz, Float ax, Float ay, Float az, Int variant) Global
	If variant < 1 || variant > 4
		variant = 1
	EndIf
	Activator launcher = Game.GetFormFromFile(0x817, "OCum.esp") As Activator
	Spell cum = Game.GetFormFromFile(0x80D + variant, "OCum.esp") As Spell
	If !launcher || !cum
		Return False
	EndIf
	Actor pl = Game.GetPlayer()
	ObjectReference caster = pl.PlaceAtMe(launcher)
	ObjectReference target = pl.PlaceAtMe(launcher)  ; to aim the spell (OCum's own way)
	If !caster || !target
		If caster
			caster.Delete()
		EndIf
		If target
			target.Delete()
		EndIf
		Return False
	EndIf
	caster.SetPosition(ox, oy, oz)
	target.SetPosition(ax, ay, az)
	cum.Cast(caster, aktarget = target)
	Utility.Wait(0.5)
	caster.Delete()
	target.Delete()
	Return True
EndFunction

; (2026-12-18, B101 lane C - THE OCum SPELL, STEP 2; his 12-18 "look at Ocum decal ... adding the normal hit mesh plus the one Ocum add for specific body parts")
; OCum's OWN hit splash where PPB.dll's drop met her body: OCum's launcher placed at (ox, oy, oz) - 4 u before the hit along the drop's travel - and OCum's impact set
; (IPDS 0x814, its decal) played from it along (dx, dy, dz) for len u: the engine's own ray finds what is there and stamps OCum's decal (OCum's own shot ends the same
; way). Returns the engine's answer (false = nothing placed, or a form missing: OCum Ascended REQUIRED).
Bool Function Splash(Float ox, Float oy, Float oz, Float dx, Float dy, Float dz, Float len) Global
	ImpactDataSet splash = Game.GetFormFromFile(0x814, "OCum.esp") As ImpactDataSet
	Activator launcher = Game.GetFormFromFile(0x817, "OCum.esp") As Activator
	If !splash || !launcher
		Return False
	EndIf
	ObjectReference src = Game.GetPlayer().PlaceAtMe(launcher)
	If !src
		Return False
	EndIf
	src.SetPosition(ox, oy, oz)
	Bool placed = src.PlayImpactEffect(splash, "", dx, dy, dz, len, False, False)
	Utility.Wait(0.5)
	src.Delete()
	Return placed
EndFunction
