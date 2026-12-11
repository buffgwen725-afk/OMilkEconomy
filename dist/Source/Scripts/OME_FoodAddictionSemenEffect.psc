Scriptname OME_FoodAddictionSemenEffect extends ActiveMagicEffect

; Cooked seed leaves a smaller craving than milk foods.
Event OnEffectStart(Actor akTarget, Actor akCaster)
    If akTarget
        OMilkEconomyNative.AddMilkAddiction(akTarget, 1.0)
    EndIf
EndEvent
