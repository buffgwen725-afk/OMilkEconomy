Scriptname OME_WithdrawalEffect extends ActiveMagicEffect

; Light milk withdrawal: the Papyrus effect owns the Speech penalty (Papyrus
; actor-value calls are safe from the VM thread). The quest tick adds/removes
; this ability; the natives supply the current scaled penalty. Drinking milk or
; reaching 0 addiction clears it.

Actor target
Float lastSpeechPenalty = 0.0

Event OnEffectStart(Actor akTarget, Actor akCaster)
    target = akTarget
    ApplyStats()
    RegisterForSingleUpdate(10.0)
EndEvent

Event OnUpdate()
    If target
        ApplyStats()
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

    Float penalty = OMilkEconomyNative.GetWithdrawalSpeechPenalty()
    If penalty <= 0.0
        ClearStats()
        Return
    EndIf

    ; Speech: recover the unpenalized base first so repeated 10 s updates do
    ; not stack, then apply the current scaled penalty (never below 0).
    Float current = p.GetActorValue("Speech")
    Float base = current - lastSpeechPenalty
    If base < 0.0
        base = 0.0
    EndIf
    Float desired = -penalty
    If desired < -base
        desired = -base
    EndIf
    Float delta = desired - lastSpeechPenalty
    If Math.Abs(delta) > 0.01
        p.ModActorValue("Speech", delta)
        lastSpeechPenalty = desired
    EndIf
EndFunction

Function ClearStats()
    Actor p = Game.GetPlayer()
    If !p
        Return
    EndIf
    If lastSpeechPenalty != 0.0
        p.ModActorValue("Speech", -lastSpeechPenalty)
        lastSpeechPenalty = 0.0
    EndIf
EndFunction
