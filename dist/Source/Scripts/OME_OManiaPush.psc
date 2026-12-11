ScriptName OME_OManiaPush

; Minimal global Papyrus bridge. C++ dispatches this fire-and-forget; the script
; reads OMania natives (Papyrus is OMania's natural boundary) and pushes plain
; state back into C++ via OMilkEconomyNative. No main-thread wait in C++.

Function Push(Actor akActor) Global
    If akActor == None
        Return
    EndIf
    If !OMilkEconomyNative.IsOManiaBridgeNeeded()
        Return
    EndIf

    String ver = OMania.GetVersion()
    If ver == ""
        Return
    EndIf

    Bool pregnant = OMania.IsPregnant(akActor)
    Bool carrier = OMania.IsCarrier(akActor)
    Bool hasGestation = OMania.GetGestationForm(akActor) != None
    Bool baby = OMania.IsGestatingBaby(akActor)
    Float progress = OMania.GetProgress(akActor)
    Bool lactating = OMania.IsLactating(akActor)
    Bool hasMilk = OMania.GetMilkForm(akActor) != None

    OMilkEconomyNative.PushOManiaState(akActor, pregnant, carrier, hasGestation, baby, progress, lactating, hasMilk)
EndFunction
