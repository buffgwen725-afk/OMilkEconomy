Scriptname OME_TIF_CollectPaid Extends TopicInfo Hidden

Function Fragment_0(ObjectReference akSpeakerRef)
    Actor akSpeaker = akSpeakerRef as Actor
    If akSpeaker
        OMilkEconomyNative.ClearCollectPaid(akSpeaker)
    EndIf
    Faction menu = Game.GetFormFromFile(0x35AF, "OMilkEconomy.esp") as Faction
    If menu
        Game.GetPlayer().RemoveFromFaction(menu)
    EndIf
EndFunction
