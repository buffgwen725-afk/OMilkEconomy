Scriptname OME_AnimationControl extends Quest

; Quest initialization. C++ calls InitializeQuest on game load (existing
; saves); OnInit covers new games.
Function InitializeQuest()
    ; Drop handlers left registered by pre-1.0 builds.
    UnregisterForModEvent("SSLV Entry")
    UnregisterForModEvent("SLHHAnimationEnd_More")
    ; The 1 s quest tick owns the milk carry weight, the Overfull Discomfort
    ; ability and the light milk withdrawal ability. C++ never calls
    ; Actor::ModActorValue from a VM/job callback.
    RegisterForUpdate(1.0)
    EnsureCollegeTome()
EndFunction

; The cleansing spell tome is sold by the College of Winterhold mages.
; Add it to their merchant chests only when missing, so buying it restocks
; on a later load without duplicating stacks.
Function EnsureCollegeTome()
    AddTomeToChest(0x0010C431, 0x35CB) ; MerchantWCollegeUragChest: self
    AddTomeToChest(0x0010C431, 0x35DB) ; MerchantWCollegeUragChest: other
    AddTomeToChest(0x00098BA6, 0x35CB) ; MerchantWCollegeFaraldaChest: self
    AddTomeToChest(0x00098BA6, 0x35DB) ; MerchantWCollegeFaraldaChest: other
EndFunction

Function AddTomeToChest(Int aiChestID, Int aiTomeID)
    Form tome = Game.GetFormFromFile(aiTomeID, "OMilkEconomy.esp")
    ObjectReference chest = Game.GetFormFromFile(aiChestID, "Skyrim.esm") As ObjectReference
    If tome && chest && chest.GetItemCount(tome) == 0
        chest.AddItem(tome, 1, True)
    EndIf
EndFunction

Float milkWeightApplied = 0.0
Spell discomfortAbility = None
Spell withdrawalAbility = None
Int milkSelfRegisteredKey = -1
Bool milkSelfCancelRequested = False
; VR Milk Self state machine (no player animation): the 1 s quest update
; advances one bottle every six ticks. No latent Wait is held open.
Bool vrMilkSelfActive = False
Bool vrMilkSelfSemenVfx = False
Int vrMilkSelfTicks = 0
Int vrMilkSelfExtracted = 0
Armor vrMilkSelfTorso = None

Event OnInit()
    InitializeQuest()
EndEvent

Event OnKeyDown(Int keyCode)
    If milkSelfRegisteredKey >= 0 && keyCode == milkSelfRegisteredKey
        milkSelfCancelRequested = True
    EndIf
EndEvent

; Dialogue helper: starts the OStim milking scene. The milk source is the
; player when abPlayerIsSource is true, otherwise the target. The OME wrapper
; is M/F; other pairs fall back to OStim's automatic scene selection.
Bool Function StartMilkingScene(Actor akTarget, Bool abPlayerIsSource)
    Actor player = Game.GetPlayer()
    If !akTarget || akTarget == player
        Return False
    EndIf
    Actor source = player
    Actor sucker = akTarget
    If !abPlayerIsSource
        source = akTarget
        sucker = player
    EndIf

    Actor[] actors = new Actor[2]
    String starting = ""
    If source.GetActorBase().GetSex() == 1 && sucker.GetActorBase().GetSex() == 0
        actors[0] = sucker
        actors[1] = source
        starting = "OStim2PStandingNippleSuckingMF_S1"
    Else
        actors[0] = player
        actors[1] = akTarget
    EndIf

    Int tid = OThread.QuickStart(actors, starting)
    If tid < 0 && starting != ""
        tid = OThread.QuickStart(actors)
    EndIf
    Return tid >= 0
EndFunction

; Debug/terminal helper: starts an arbitrary two-actor OStim scene with the
; player and akTarget. DevBench/Papyrus cannot pass an Actor[] argument
; directly, so this wrapper builds the array inside Papyrus.
Int Function StartOStimTestScene(Actor akTarget, String asScene)
    Actor player = Game.GetPlayer()
    If !player || !akTarget || akTarget == player
        Return -1
    EndIf
    Actor[] actors = new Actor[2]
    actors[0] = player
    actors[1] = akTarget
    Return OThread.QuickStart(actors, asScene, None)
EndFunction

; Debug/terminal helper for NPC/NPC scenes (both actors explicit).
Int Function StartOStimTestSceneTwo(Actor akActor, Actor akTarget, String asScene)
    If !akActor || !akTarget || akActor == akTarget
        Return -1
    EndIf
    Actor[] actors = new Actor[2]
    actors[0] = akActor
    actors[1] = akTarget
    Return OThread.QuickStart(actors, asScene, None)
EndFunction

; Papyrus side of the presentation. C++ only calls these functions. The ZaZ
; events are the same ones Milk Mod Economy uses; their clips are already warm
; in the ZaZ behavior, so they do not pay our custom HKX load cost.

Function PlayConversion()
    Actor player = Game.GetPlayer()
    ; Let the current drink/idle settle while the player still has control.
    ; MME waits before locking input; waiting after the lock is what feels
    ; like a freeze right before the collapse.
    Utility.Wait(1.0)
    ; Match MME: block the menu as well during the collapse.
    Game.DisablePlayerControls(1, 1, 0, 0, 1, 1, 0)
    Game.ForceThirdPerson()
    Game.ShakeCamera(None, Utility.RandomFloat(0.5, 1.0), 10.0)
    Debug.SendAnimationEvent(player, "ZaZAPCHorFd")
    ; Let the graph actually start the clip before the unconscious state is
    ; applied. Setting it in the same frame as the event makes the idle
    ; manager queue the clip; it only plays after the 10 s hold is released.
    Utility.Wait(0.5)
    ; MME keeps the actor unconscious for the whole lactacid scene; without it
    ; the idle manager cuts the collapse after a second or two.
    player.SetUnconscious(true)
    PlayMoan(player, False)
    Utility.Wait(5.0)
    PlayMoan(player, False)
    Utility.Wait(3.0)
    PlayMoan(player, True)
    ; MME holds the collapse for 10 s after the event. Match that window and
    ; let ResetPresentation do the full recovery.
    Utility.Wait(2.0)
    ResetPresentation(player)
EndFunction

Bool conversionQueued = False

; TNG addon size observed before OME growth. -99 means "not captured yet".
; TNG sizes are -4..4 (XS..XL); OME adds up to four steps on top.
Int tngBaseSize = -99
; OME's previous additive node-scale contribution, so the base can be
; recovered after the TNG size step changes the node scale.
Float lastShaftExtra = 0.0
Float lastTestExtra = 0.0

Function QueueConversion()
    ; C++ calls this from inside TESContainerChangedEvent. Casting the
    ; ActiveMagicEffect from that event re-enters the VM while the inventory
    ; event is still running; queue it for the next Papyrus update instead.
    If conversionQueued
        Return
    EndIf
    conversionQueued = True
    RegisterForSingleUpdate(0.25)
EndFunction

Event OnUpdate()
    If conversionQueued
        conversionQueued = False
        PlayConversionEffect()
    EndIf
    UpdateMilkEffects()
    UpdateVrMilkSelf()
    ; A conversion can request a 0.25 s single update; re-arm the 1 s tick.
    RegisterForUpdate(1.0)
EndEvent

; Applies the milk carry weight (1 L = 1 kg) and keeps the Overfull Discomfort
; ability in sync. Runs on the Papyrus VM thread, where ModActorValue and
; AddSpell/RemoveSpell are safe.
Function UpdateMilkEffects()
    Actor p = Game.GetPlayer()
    If !p
        Return
    EndIf

    Float desired = -OMilkEconomyNative.GetMilkWeightKg()
    Float delta = desired - milkWeightApplied
    If Math.Abs(delta) > 0.01
        p.ModActorValue("CarryWeight", delta)
        milkWeightApplied = desired
    EndIf

    If !discomfortAbility
        discomfortAbility = Game.GetFormFromFile(0x3579, "OMilkEconomy.esp") As Spell
    EndIf
    If discomfortAbility
        Float pct = OMilkEconomyNative.GetDiscomfortPercent()
        Bool has = p.HasSpell(discomfortAbility)
        If pct > 0.0 && !has
            p.AddSpell(discomfortAbility, False)
        ElseIf pct <= 0.0 && has
            p.RemoveSpell(discomfortAbility)
        EndIf
    EndIf

    If !withdrawalAbility
        withdrawalAbility = Game.GetFormFromFile(0x35C5, "OMilkEconomy.esp") As Spell
    EndIf
    If withdrawalAbility
        Float withdrawalPct = OMilkEconomyNative.GetWithdrawalPercent()
        Bool hasWithdrawal = p.HasSpell(withdrawalAbility)
        If withdrawalPct > 0.0 && !hasWithdrawal
            p.AddSpell(withdrawalAbility, False)
        ElseIf withdrawalPct <= 0.0 && hasWithdrawal
            p.RemoveSpell(withdrawalAbility)
        EndIf
    EndIf
EndFunction

Function PlayConversionEffect()
    ; MME-style ActiveMagicEffect: the effect script owns the collapse,
    ; the 10 s hold and the control lock.
    Spell conversion = Game.GetFormFromFile(0x3575, "OMilkEconomy.esp") As Spell
    If conversion
        conversion.Cast(Game.GetPlayer(), Game.GetPlayer())
    EndIf
EndFunction

Function PreloadConversion()
    ; Warm the quest script without playing the clip. Sending ZaZAPCHorFd at
    ; load made the player visibly collapse during the fade-in. The script
    ; itself is what we need attached before the first conversion.
EndFunction

Function PlayConversionNow()
    Debug.SendAnimationEvent(Game.GetPlayer(), "ZaZAPCHorFd")
EndFunction

Function ResetPresentation(Actor akActor)
    If akActor
        ; Same order as MME's lactacid cleanup: release the pose first, then
        ; clear unconsciousness. Clearing it first can make the idle manager
        ; ignore IdleForceDefaultState and leave the actor face-down.
        Debug.SendAnimationEvent(akActor, "IdleForceDefaultState")
        akActor.SetUnconscious(false)
        If akActor == Game.GetPlayer()
            Game.SetPlayerAIDriven(false)
            Game.EnablePlayerControls()
        EndIf
    EndIf
EndFunction

; OStim ships the moan/climax sound descriptors used by its scenes. Play the
; descriptor directly so we get the same voices without starting a scene.
; OStimMoanFemaleSD 0x000E08, OStimMoanMaleSD 0x000E09,
; OStimClimaxFemaleSD 0x000E0E, OStimClimaxMaleSD 0x000E0F (OStim.esp).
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

Function PlayAction(Actor akActor, String asEvent)
    If akActor
        Debug.SendAnimationEvent(akActor, asEvent)
    EndIf
EndFunction

Function PlaySelf(String asEvent)
    Game.ForceThirdPerson()
    Debug.SendAnimationEvent(Game.GetPlayer(), asEvent)
EndFunction

Function PlayPair(Actor akTarget, String asPlayerEvent, String asTargetEvent)
    Game.ForceThirdPerson()
    Debug.SendAnimationEvent(Game.GetPlayer(), asPlayerEvent)
    If akTarget
        Debug.SendAnimationEvent(akTarget, asTargetEvent)
    EndIf
EndFunction

; ZaZ self action held for the same duration as our authored clips. MME
; disables controls, waits one second for the player to settle and only then
; sends the event; without that settle the idle manager resets the graph
; after a second or two.
Function PlaySelfTimed(String asEvent, Float afSeconds, Bool abSemenVfx = False, Bool abMale = False)
    Actor player = Game.GetPlayer()
    ; Torso only: body slot 32. Lower body, hands, feet and the TRX marker
    ; stay equipped for the animation.
    Armor torso = player.GetEquippedArmorInSlot(32)
    If torso
        player.UnequipItem(torso, False, True)
    EndIf
    Game.ForceThirdPerson()
    Game.DisablePlayerControls(1, 1, 0, 0, 1, 0, 0)
    ; The settle is needed before the ZaZ event; the erection must be sent
    ; after it. Sending TngFastErect before the clip lets the animation state
    ; reset the auxbones to flaccid, so the SOS erect state is applied once
    ; the clip owns the graph. Harmless when TNG/SOS are absent.
    Utility.Wait(1.0)
    Debug.SendAnimationEvent(player, asEvent)
    PlayMoan(player, False)
    If abSemenVfx
        Utility.Wait(0.35)
        If abMale
            Debug.SendAnimationEvent(player, "TngFastErect")
        Else
            Debug.SendAnimationEvent(player, "SOSFastErect")
        EndIf
        Utility.Wait(afSeconds * 0.5 - 0.35)
        PlayMoan(player, True)
        ; Reassert it: the clip's loop can reset the auxbones mid-animation.
        If abMale
            Debug.SendAnimationEvent(player, "TngFastErect")
        Else
            Debug.SendAnimationEvent(player, "SOSFastErect")
        EndIf
        PlaySemenVfx(player)
        Utility.Wait(afSeconds * 0.5)
    Else
        Utility.Wait(afSeconds * 0.5)
        Utility.Wait(afSeconds * 0.5)
    EndIf
    Debug.SendAnimationEvent(player, "IdleForceDefaultState")
    If abSemenVfx
        If abMale
            Debug.SendAnimationEvent(player, "TngFlaccid")
        Else
            Debug.SendAnimationEvent(player, "SOSFlaccid")
        EndIf
    EndIf
    If torso
        player.EquipItem(torso, False, True)
    EndIf
    Game.EnablePlayerControls()
EndFunction

; Per-pass Milk Self loop. Each iteration plays the extraction animation
; once, then the native extracts the whole bottles for this pass (1 at the
; base 3 L capacity, +1 per 5 L) and grants their jars. The player can
; press/hold the configured DX key to stop between passes.
; In VR (abSkipAnimation = True) the player stays still: no third-person
; switch and no animation events, but the same loop, sounds, VFX and jump
; cancellation are kept.
Function MilkSelfSequence(String asEvent, Bool abSemenVfx, Bool abMale, Int aiCancelKey, Bool abSkipAnimation)
    Actor player = Game.GetPlayer()
    If !player
        Return
    EndIf
    If OMilkEconomyNative.PeekMilkSelfBottle() <= 0
        Return
    EndIf

    ; Event-driven cancellation: Input.IsKeyPressed is not reliable while
    ; controls are locked, and it misses a press/release between animations.
    milkSelfCancelRequested = False
    If milkSelfRegisteredKey != aiCancelKey
        If milkSelfRegisteredKey >= 0
            UnregisterForKey(milkSelfRegisteredKey)
        EndIf
        RegisterForKey(aiCancelKey)
        milkSelfRegisteredKey = aiCancelKey
    EndIf
    If milkSelfCancelRequested
        Return
    EndIf

    If abSkipAnimation
        StartVrMilkSelf(player, abSemenVfx)
        Return
    EndIf

    Armor torso = player.GetEquippedArmorInSlot(32)
    If torso
        player.UnequipItem(torso, False, True)
    EndIf
    Game.ForceThirdPerson()
    Game.DisablePlayerControls(1, 1, 0, 0, 1, 0, 0)

    Bool cancelled = False
    Bool running = True
    Int extracted = 0
    While running && OMilkEconomyNative.PeekMilkSelfBottle() > 0
        If milkSelfCancelRequested
            cancelled = True
            running = False
        Else
            PlayMilkSelfBottle(asEvent, abSemenVfx, abMale)
            If OMilkEconomyNative.ExtractMilkSelfBottle() <= 0
                running = False
            Else
                extracted += 1
            EndIf
        EndIf
    EndWhile

    Debug.SendAnimationEvent(player, "IdleForceDefaultState")
    If abSemenVfx
        If abMale
            Debug.SendAnimationEvent(player, "TngFlaccid")
        Else
            Debug.SendAnimationEvent(player, "SOSFlaccid")
        EndIf
    EndIf
    If torso
        player.EquipItem(torso, False, True)
    EndIf
    Game.EnablePlayerControls()
    If milkSelfRegisteredKey >= 0
        UnregisterForKey(milkSelfRegisteredKey)
        milkSelfRegisteredKey = -1
    EndIf
    milkSelfCancelRequested = False
    OMilkEconomyNative.NotifyMilkSelf(extracted, cancelled)
EndFunction

; VR Milk Self: no third-person switch and no animation events. The routine
; stays in the player's current view, locks controls and advances one bottle
; every six quest ticks. Jump (the configured cancel key) ends it between
; bottles.
Function StartVrMilkSelf(Actor player, Bool abSemenVfx)
    If !player
        Return
    EndIf
    vrMilkSelfActive = True
    vrMilkSelfSemenVfx = abSemenVfx
    vrMilkSelfTicks = 0
    vrMilkSelfExtracted = 0
    vrMilkSelfTorso = player.GetEquippedArmorInSlot(32)
    If vrMilkSelfTorso
        player.UnequipItem(vrMilkSelfTorso, False, True)
    EndIf
    Game.DisablePlayerControls(1, 1, 0, 0, 1, 0, 0)
    RegisterForUpdate(1.0)
    PlayMoan(player, False)
EndFunction

Function UpdateVrMilkSelf()
    If !vrMilkSelfActive
        Return
    EndIf
    Actor player = Game.GetPlayer()
    If !player || milkSelfCancelRequested
        EndVrMilkSelf(True)
        Return
    EndIf

    vrMilkSelfTicks += 1
    If vrMilkSelfTicks == 4
        PlayMoan(player, vrMilkSelfSemenVfx)
        If vrMilkSelfSemenVfx
            PlaySemenVfx(player)
        EndIf
    EndIf
    If vrMilkSelfTicks < 6
        Return
    EndIf

    vrMilkSelfTicks = 0
    If OMilkEconomyNative.ExtractMilkSelfBottle() <= 0
        EndVrMilkSelf(False)
        Return
    EndIf
    vrMilkSelfExtracted += 1
    If OMilkEconomyNative.PeekMilkSelfBottle() <= 0
        EndVrMilkSelf(False)
        Return
    EndIf
    PlayMoan(player, False)
EndFunction

Function EndVrMilkSelf(Bool abCancelled)
    If !vrMilkSelfActive
        Return
    EndIf
    vrMilkSelfActive = False
    Actor player = Game.GetPlayer()
    If player && vrMilkSelfTorso
        player.EquipItem(vrMilkSelfTorso, False, True)
    EndIf
    Game.EnablePlayerControls()
    If milkSelfRegisteredKey >= 0
        UnregisterForKey(milkSelfRegisteredKey)
        milkSelfRegisteredKey = -1
    EndIf
    milkSelfCancelRequested = False
    OMilkEconomyNative.NotifyMilkSelf(vrMilkSelfExtracted, abCancelled)
    vrMilkSelfTorso = None
    vrMilkSelfTicks = 0
    vrMilkSelfExtracted = 0
EndFunction

Function PlayMilkSelfBottle(String asEvent, Bool abSemenVfx, Bool abMale)
    Actor player = Game.GetPlayer()
    Utility.Wait(1.0)
    Debug.SendAnimationEvent(player, asEvent)
    PlayMoan(player, False)
    If abSemenVfx
        Utility.Wait(0.35)
        If abMale
            Debug.SendAnimationEvent(player, "TngFastErect")
        Else
            Debug.SendAnimationEvent(player, "SOSFastErect")
        EndIf
        Utility.Wait(5.0 * 0.5 - 0.35)
        PlayMoan(player, True)
        If abMale
            Debug.SendAnimationEvent(player, "TngFastErect")
        Else
            Debug.SendAnimationEvent(player, "SOSFastErect")
        EndIf
        PlaySemenVfx(player)
        Utility.Wait(5.0 * 0.5)
    Else
        Utility.Wait(5.0)
    EndIf
    Debug.SendAnimationEvent(player, "IdleForceDefaultState")
    If abSemenVfx
        If abMale
            Debug.SendAnimationEvent(player, "TngFlaccid")
        Else
            Debug.SendAnimationEvent(player, "SOSFlaccid")
        EndIf
    EndIf
EndFunction

; Visible climax VFX: Oninus Lactis' squirt. The supported mod event is used
; instead of the deprecated PlayNippleSquirt function, which is unreliable on
; Oninus 2.3.5. Oninus only supports female actors (futa included).
Function PlaySemenVfx(Actor akActor)
    If !akActor
        Return
    EndIf
    If akActor.GetLeveledActorBase().GetSex() != 1
        Return
    EndIf
    Int handle = ModEvent.Create("OLactis.Lactating")
    If handle
        ModEvent.PushForm(handle, akActor)
        ModEvent.PushInt(handle, 3)
        ModEvent.PushInt(handle, 1)
        ModEvent.Send(handle)
    EndIf
EndFunction


; Dev/test-only: seed the two reserves through the native bridge.
Function DebugSeed(Float afMilk, Float afSemen, Float afTotalMilk, Float afTotalSemen, Bool abMaid)
    OMilkEconomyNative.SetActorStateDebug(Game.GetPlayer(), afMilk, afSemen, afTotalMilk, afTotalSemen, abMaid)
EndFunction

Function DebugSeedFemale()
    DebugSeed(100.0, 0.0, 0.0, 0.0, True)
EndFunction

Function DebugSeedFuta()
    DebugSeed(100.0, 100.0, 0.0, 0.0, True)
EndFunction

; Futa morph test: max milk and semen permanence plus full reserves.
Function DebugSeedFutaHigh()
    DebugSeed(100.0, 100.0, 100000.0, 100000.0, True)
EndFunction

; Male himbo/morph test: high lifetime semen so the permanent layer maxes out.
Function DebugSeedHimbo()
    DebugSeed(0.0, 100.0, 0.0, 100000.0, True)
EndFunction

; Reset the lifetime layer to zero for an A/B morph check.
Function DebugSeedHimboZero()
    DebugSeed(0.0, 100.0, 0.0, 0.0, True)
EndFunction


; Morph layer for 3BA/CBBE. Called from a SKSE task (not from inside a
; Papyrus native), so NiOverride can update the body safely.
Function ApplyMorphs(Actor akActor, Float afBreast, Float afGlutes, Float afThighs, Float afHips, Float afWaist, Float afBelly, Float afArms, Float afPenis, Float afTesticles, Bool abFuta, Float afChest = 0.0, Float afBack = 0.0, Float afTraps = 0.0)
    If !akActor
        Return
    EndIf
    NiOverride.SetBodyMorph(akActor as ObjectReference, "Breasts", "OME", afBreast)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "Butt", "OME", afGlutes)
    ; Legs: CBBE/3BA and HIMBO names. afThighs is already the half-scale
    ; value; split it across the thigh and calf sliders so coverage is wider
    ; without increasing the total.
    NiOverride.SetBodyMorph(akActor as ObjectReference, "Thighs", "OME", afThighs * 0.5)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "ThighOutsideThicc_v2", "OME", afThighs * 0.15)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "ThighInsideThicc_v2", "OME", afThighs * 0.15)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "ThighFBThicc_v2", "OME", afThighs * 0.1)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "CalfSize", "OME", afThighs * 0.2)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "CalfSmooth", "OME", afThighs * 0.1)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "Hips", "OME", afHips)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "Waist", "OME", afWaist)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "Belly", "OME", afBelly)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "Arms", "OME", afArms)
    ; Male/himbo muscle layer; female/futa pass zero. HIMBO uses different
    ; slider names than CBBE/3BA, so set both; the body ignores the unknown
    ; names. NiOverride keys are additive, so OME adds on top of OBody/the
    ; character's preset instead of replacing it.
    NiOverride.SetBodyMorph(akActor as ObjectReference, "Chest", "OME", afChest)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "Back", "OME", afBack)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "Trapezius", "OME", afTraps)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "PecsMass", "OME", afChest)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "PecsSize", "OME", afChest * 0.5)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "PecsLower", "OME", afChest * 0.5)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "PecsPush", "OME", afChest * 0.4)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "TorsoBackDefinition", "OME", afBack)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "TorsoBackSize", "OME", afBack * 0.5)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "TorsoBackSerratusMid", "OME", afBack * 0.35)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "TorsoBackObliques", "OME", afBack * 0.35)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "ArmsTrapsMeat", "OME", afTraps)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "ArmsTraps", "OME", afTraps * 0.5)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "ArmsTrapsPush", "OME", afTraps * 0.4)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "ArmsBiceps", "OME", afArms)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "ArmsFore", "OME", afArms * 0.6)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "ArmsDelts", "OME", afArms * 0.5)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "ArmsShoulders", "OME", afArms * 0.4)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "LegsGlutes", "OME", afGlutes)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "ButtBooty", "OME", afGlutes * 0.5)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "LegsThigh", "OME", afThighs * 0.5)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "LegsThighUpperSide", "OME", afThighs * 0.15)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "LegsThighInnerSide", "OME", afThighs * 0.15)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "LegsThighIn", "OME", afThighs * 0.1)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "LegsCalfSize", "OME", afThighs * 0.2)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "LegsCalfWidth", "OME", afThighs * 0.1)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "LegsCalfUpper", "OME", afThighs * 0.1)
    NiOverride.SetBodyMorph(akActor as ObjectReference, "LegsCalfLower", "OME", afThighs * 0.1)
    If abFuta
        NiOverride.SetBodyMorph(akActor as ObjectReference, "Penis", "OME", afPenis)
        NiOverride.SetBodyMorph(akActor as ObjectReference, "Testicles", "OME", afTesticles)
        ; HIMBO/TNG has no Penis/Testicles body sliders; drive the TNG addon
        ; size instead so the shaft and testicles actually change.
        ApplyTngSize(akActor, afPenis)
    EndIf
    NiOverride.UpdateModelWeight(akActor as ObjectReference)
EndFunction

; TNG addon size: base size (captured once) + OME growth. TNG categories
; stop at XL (4), so the shaft and testicles never exceed TNG's own sizes.
Function ApplyTngSize(Actor akActor, Float afPenis)
    If !akActor
        Return
    EndIf
    If !Game.GetFormFromFile(0x000F00, "TheNewGentleman.esp")
        Return
    EndIf
    If tngBaseSize < -90
        tngBaseSize = TNG_PapyrusUtil.GetActorSize(akActor)
        If tngBaseSize < -4 || tngBaseSize > 4
            tngBaseSize = 0
        EndIf
    EndIf
    If afPenis <= 0.0
        TNG_PapyrusUtil.SetActorSize(akActor, tngBaseSize)
        Float currentShaft = NetImmerse.GetNodeScale(akActor, "Schlong", false)
        Float currentTest = NetImmerse.GetNodeScale(akActor, "Genitals", false)
        Float baseShaft = currentShaft - lastShaftExtra
        Float baseTest = currentTest - lastTestExtra
        If baseShaft <= 0.0 || baseShaft > 10.0
            baseShaft = 1.0
        EndIf
        If baseTest <= 0.0 || baseTest > 10.0
            baseTest = 1.0
        EndIf
        NetImmerse.SetNodeScale(akActor, "Schlong", baseShaft, false)
        NetImmerse.SetNodeScale(akActor, "Genitals", baseTest, false)
        lastShaftExtra = 0.0
        lastTestExtra = 0.0
        Return
    EndIf
    Int growth = Math.Floor(afPenis * 1.5 + 0.5) as Int
    If growth < 0
        growth = 0
    ElseIf growth > 4
        growth = 4
    EndIf
    Int target = tngBaseSize + growth
    If target > 4
        target = 4
    EndIf
    TNG_PapyrusUtil.SetActorSize(akActor, target)
    Float currentShaft = NetImmerse.GetNodeScale(akActor, "Schlong", false)
    Float currentTest = NetImmerse.GetNodeScale(akActor, "Genitals", false)
    Float baseShaft = currentShaft - lastShaftExtra
    Float baseTest = currentTest - lastTestExtra
    If baseShaft <= 0.0 || baseShaft > 10.0
        baseShaft = 1.0
    EndIf
    If baseTest <= 0.0 || baseTest > 10.0
        baseTest = 1.0
    EndIf
    ; Both the shaft and the testicles are limited to TNG's own size
    ; categories. No extra node scale is added; clear any previous OME scale.
    NetImmerse.SetNodeScale(akActor, "Schlong", baseShaft, false)
    NetImmerse.SetNodeScale(akActor, "Genitals", baseTest, false)
    lastShaftExtra = 0.0
    lastTestExtra = 0.0
EndFunction


Function DebugMorph()
    Actor p = Game.GetPlayer()
    NiOverride.SetBodyMorph(p as ObjectReference, "Breasts", "OME", 0.42)
    NiOverride.UpdateModelWeight(p as ObjectReference)
    Debug.Notification("OME morph test")
EndFunction
