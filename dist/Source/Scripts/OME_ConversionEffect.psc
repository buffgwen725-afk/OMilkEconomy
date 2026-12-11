Scriptname OME_ConversionEffect extends ActiveMagicEffect

; Conversion presentation, matching MME's lactacid ActiveMagicEffect.
; C++ applies this effect to the player when the Milk Maid conversion fires.
; The effect owns the collapse, the 10 s hold and the control lock; C++ keeps
; a recovery task in case a save/load interrupts the script.

Event OnEffectStart(Actor akTarget, Actor akCaster)
    Actor player = Game.GetPlayer()
    If akTarget != player
        Return
    EndIf

    ; Let the current drink/idle settle while the player still has control.
    Utility.Wait(1.0)
    Game.DisablePlayerControls(1, 1, 0, 0, 1, 1, 0)
    Game.ForceThirdPerson()
    Game.ShakeCamera(None, Utility.RandomFloat(0.5, 1.0), 10.0)
    ; The female lactacid clip is ZaZAPCHorFd. Male uses the matching male
    ; horny variant until a dedicated male collapse clip exists.
    String conversionEvent = "ZaZAPCHorFd"
    If player.GetActorBase().GetSex() == 0
        conversionEvent = "ZaZAPCHorMD2"
    EndIf
    Debug.SendAnimationEvent(player, conversionEvent)
    ; MME order: the effect context starts the clip even with the immediate
    ; unconscious state (unlike the quest-function call).
    player.SetUnconscious(true)
    PlayMoan(player, False)

    Utility.Wait(5.0)
    PlayMoan(player, False)
    Utility.Wait(3.0)
    PlayMoan(player, True)
    Utility.Wait(2.0)

    Debug.SendAnimationEvent(player, "IdleForceDefaultState")
    player.SetUnconscious(false)
    Game.SetPlayerAIDriven(false)
    Game.EnablePlayerControls()
EndEvent

; OStim ships the moan/climax sound descriptors used by its scenes. Play the
; descriptor directly so the conversion gets the same voices.
Function PlayMoan(Actor akActor, Bool abClimax = False)
    If !akActor
        Return
    EndIf
    Int soundID = 0x000E08
    If akActor.GetActorBase().GetSex() == 0
        soundID = 0x000E09
    EndIf
    If abClimax
        soundID = 0x000E0E
        If akActor.GetActorBase().GetSex() == 0
            soundID = 0x000E0F
        EndIf
    EndIf
    Sound moan = Game.GetFormFromFile(soundID, "OStim.esp") As Sound
    If moan
        Int instance = moan.Play(akActor)
        If instance
            Sound.SetInstanceVolume(instance, 0.8)
        EndIf
    EndIf
EndFunction
