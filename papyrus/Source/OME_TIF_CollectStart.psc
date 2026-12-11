Scriptname OME_TIF_CollectStart Extends TopicInfo Hidden

Function Fragment_0(ObjectReference akSpeakerRef)
    Actor akSpeaker = akSpeakerRef as Actor
    If akSpeaker
        OMilkEconomyNative.TryCollectDialogue(akSpeaker)
    EndIf
EndFunction

Function Fragment_1(ObjectReference akSpeakerRef)
    Actor akSpeaker = akSpeakerRef as Actor
    Faction menu = Game.GetFormFromFile(0x35AF, "OMilkEconomy.esp") as Faction
    If menu
        If akSpeaker && OMilkEconomyNative.IsPaymentRefused(akSpeaker)
            Game.GetPlayer().AddToFaction(menu)
        Else
            Game.GetPlayer().RemoveFromFaction(menu)
        EndIf
    EndIf
EndFunction
