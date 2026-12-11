ScriptName OME_OStimBridge

; OStim event bridge (C++ ModCallbackEvent sink dispatches here). This script
; inspects the current OStim scene via OMetadata/OThread and applies doses only
; for qualifying actions:
;   1 milk    - nipple sucking/breastfeeding; the drinker ingests milk.
;   2 semen   - blowjob/fellatio; the drinker ingests semen.
;   3 extract - handjob/boobjob/grinding...; at the penis owner's orgasm the
;               C++ side drains one semen jar and gives it to the actor who
;               performed the action (self is allowed for malemasturbation).
; Global script, no quest attachment required.

Function OnSceneChanged(Int tid, String sceneId) Global
    HandleScene(tid, sceneId, False, None)
EndFunction

Function OnOrgasm(Int tid, String sceneId, Actor akActor) Global
    ; Orgasm gives an extra dose once per pair/orgasm window; still only on qualifying scenes.
    HandleScene(tid, sceneId, True, akActor)
EndFunction

Function OnThreadEnd(Int tid, String sceneId) Global
    ; no-op
EndFunction

Function HandleScene(Int tid, String sceneId, Bool orgasm, Actor akOrgasmActor) Global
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
            Int actionClass = QualifyingAction(aType)
            If actionClass != 0
                Int actorIndex = OMetadata.GetActionActor(sceneId, i)
                Int targetIndex = OMetadata.GetActionTarget(sceneId, i)
                Actor drinker = OThread.GetActor(tid, actorIndex)
                Actor source = OThread.GetActor(tid, targetIndex)
                If drinker != None && source != None
                    If actionClass == 3
                        ; Only when the penis owner reaches orgasm. Self
                        ; (malemasturbation) is allowed: source == drinker.
                        If orgasm && akOrgasmActor == source
                            OMilkEconomyNative.AddOStimSemenExtract(source, drinker, tid, sceneId, speed, orgasm)
                        EndIf
                    ElseIf drinker != source
                        ; C++ owns dedup/cooldown/scaling/state/events.
                        If actionClass == 1
                            OMilkEconomyNative.AddOStimMilkDose(source, drinker, tid, sceneId, speed, orgasm)
                        ElseIf actionClass == 2
                            OMilkEconomyNative.AddOStimSemenDose(source, drinker, tid, sceneId, speed, orgasm)
                        EndIf
                    EndIf
                EndIf
            EndIf
        EndIf
        i += 1
    EndWhile
EndFunction

; 0 = not a dose action, 1 = milk (nipple/breast), 2 = semen ingest (blowjob),
; 3 = semen extraction (non-penetrative penile stimulation).
Int Function QualifyingAction(String aType) Global
    ; OMETADATA returns capitalized action names ("Handjob", "VaginalSex",
    ; "SuckingNipples", ...). Normalize before comparing; the old exact
    ; lowercase compare never matched and disabled the whole OStim producer.
    String type = Lower(aType)
    If type == "suckingnipples" || type == "suckingnipple" || type == "breastfeeding" || type == "milk" || type == "milking"
        Return 1
    EndIf
    ; OStim action type names use the action JSON stem: blowjob, deepthroating,
    ; penilelicking, testicularlicking, rubbingpenisagainstface.
    If type == "blowjob" || type == "deepthroating" || type == "penilelicking" || type == "testicularlicking" || type == "rubbingpenisagainstface"
        Return 2
    EndIf
    ; Non-penetrative penile stimulation. The action target is the penis owner;
    ; the actor performs the act. malemasturbation is self (actor == target).
    If type == "handjob" || type == "grindingpenis" || type == "boobjob" || type == "buttjob" || type == "thighjob" || type == "footjob" || type == "tailjob" || type == "malemasturbation"
        Return 3
    EndIf
    Return 0
EndFunction

String Function Lower(String s) Global
    String result = ""
    Int i = 0
    Int len = StringUtil.GetLength(s)
    While i < len
        String ch = StringUtil.GetNthChar(s, i)
        Int code = StringUtil.AsOrd(ch)
        If code >= 65 && code <= 90
            result += StringUtil.AsChar(code + 32)
        Else
            result += ch
        EndIf
        i += 1
    EndWhile
    Return result
EndFunction
