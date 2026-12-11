ScriptName OME_OStimBridge

; OStim event bridge (C++ ModCallbackEvent sink dispatches here). This script
; inspects the current OStim scene via OMetadata/OThread and applies doses only
; for direct nipple sucking/breastfeeding actions where actor suckles target.
; Global script, no quest attachment required.

Function OnSceneChanged(Int tid, String sceneId) Global
    HandleScene(tid, sceneId, False)
EndFunction

Function OnOrgasm(Int tid, String sceneId, Actor akActor) Global
    ; Orgasm gives an extra dose once per pair/orgasm window; still only on qualifying scenes.
    HandleScene(tid, sceneId, True)
EndFunction

Function OnThreadEnd(Int tid, String sceneId) Global
    ; no-op
EndFunction

Function HandleScene(Int tid, String sceneId, Bool orgasm) Global
    If tid < 0
        Return
    EndIf
    If sceneId == ""
        sceneId = OThread.GetScene(tid)
    EndIf
    If sceneId == ""
        Return
    EndIf
    If !OThread.IsRunning(tid)
        Return
    EndIf

    Int speed = OThread.GetSpeed(tid)
    If speed < 0
        speed = 0
    EndIf

    Int i = 0
    While i < 16
        String aType = OMetadata.GetActionType(sceneId, i)
        If aType != ""
            If IsQualifyingAction(aType)
                Int actorIndex = OMetadata.GetActionActor(sceneId, i)
                Int targetIndex = OMetadata.GetActionTarget(sceneId, i)
                Actor drinker = OThread.GetActor(tid, actorIndex)
                Actor source = OThread.GetActor(tid, targetIndex)
                If drinker != None && source != None && drinker != source
                    ; C++ owns dedup/cooldown/scaling/state/events.
                    OMilkEconomyNative.AddOStimMilkDose(source, drinker, tid, sceneId, speed, orgasm)
                EndIf
            EndIf
        EndIf
        i += 1
    EndWhile
EndFunction

Bool Function IsQualifyingAction(String aType) Global
    Return aType == "suckingnipples" || aType == "suckingnipple" || aType == "breastfeeding" || aType == "milk" || aType == "milking"
EndFunction
