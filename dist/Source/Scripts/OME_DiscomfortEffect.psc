Scriptname OME_DiscomfortEffect extends ActiveMagicEffect

; Overfull Discomfort: the Papyrus effect owns the scaled armor/health
; modifiers (Papyrus actor-value calls are safe from the VM thread). The quest
; tick adds/removes this ability; the natives supply severity/config.

Actor target
Float lastDefense = 0.0
Float lastHealthPenalty = 0.0

Event OnEffectStart(Actor akTarget, Actor akCaster)
    target = akTarget
    ApplyStats()
    RegisterForSingleUpdate(10.0)
EndEvent

Event OnUpdate()
    If target
        ApplyStats()
        OMilkEconomyNative.ApplyDiscomfortArousal()
        RegisterForSingleUpdate(10.0)
    EndIf
EndEvent

Event OnEffectFinish(Actor akTarget, Actor akCaster)
    ClearStats()
EndEvent

Function ApplyStats()
    Actor p = Game.GetPlayer()
    If !p
        Return
    EndIf

    Float pct = OMilkEconomyNative.GetDiscomfortPercent() / 100.0
    If pct <= 0.0
        ClearStats()
        Return
    EndIf

    Float defensePct = OMilkEconomyNative.GetDiscomfortDefensePercent() / 100.0
    Float healthPct = OMilkEconomyNative.GetDiscomfortHealthPercent() / 100.0

    ; Armor rating: move from the current base to the scaled temporary penalty.
    Float currentDef = p.GetActorValue("DamageResist")
    Float baseDef = currentDef - lastDefense
    Float desiredDef = -baseDef * pct * defensePct
    p.ModActorValue("DamageResist", desiredDef - lastDefense)
    lastDefense = desiredDef

    ; Health: temporary max-health penalty, restored when the effect ends.
    ; GetActorValueMax already includes our last penalty; recover the base
    ; first so repeated 10 s updates do not shrink the penalty.
    Float currentMax = p.GetActorValueMax("Health")
    Float baseMax = currentMax - lastHealthPenalty
    Float desiredPenalty = -baseMax * pct * healthPct
    Float delta = desiredPenalty - lastHealthPenalty
    If Math.Abs(delta) > 0.01
        p.ModActorValue("Health", delta)
        lastHealthPenalty = desiredPenalty
    EndIf
EndFunction

Function ClearStats()
    Actor p = Game.GetPlayer()
    If !p
        Return
    EndIf
    If lastDefense != 0.0
        p.ModActorValue("DamageResist", -lastDefense)
        lastDefense = 0.0
    EndIf
    If lastHealthPenalty != 0.0
        p.ModActorValue("Health", -lastHealthPenalty)
        lastHealthPenalty = 0.0
    EndIf
EndFunction
