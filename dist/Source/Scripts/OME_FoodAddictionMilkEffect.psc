Scriptname OME_FoodAddictionMilkEffect extends ActiveMagicEffect

; Cooked milk leaves a small craving: less than a full milk jar.
Event OnEffectStart(Actor akTarget, Actor akCaster)
    If akTarget
        OMilkEconomyNative.AddMilkAddiction(akTarget, 2.5)
    EndIf
EndEvent
