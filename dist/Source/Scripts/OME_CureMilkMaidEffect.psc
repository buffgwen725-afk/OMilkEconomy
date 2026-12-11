Scriptname OME_CureMilkMaidEffect extends ActiveMagicEffect

; Shared by the Cleanse Milk Maid spell and the Potion of Milk Maid's Release.
; The native removes the Milk Maid bond, factions and management contract while
; preserving lifetime production, traits and permanent body morphs.

Event OnEffectStart(Actor akTarget, Actor akCaster)
    If akTarget
        OMilkEconomyNative.CureMilkMaid(akTarget)
    EndIf
EndEvent
