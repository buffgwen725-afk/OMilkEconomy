Scriptname OME_TIF_RefusalThreaten Extends TopicInfo Hidden

Function Fragment_0(ObjectReference akSpeakerRef)
    Faction menu = Game.GetFormFromFile(0x35AF, "OMilkEconomy.esp") as Faction
    If menu
        Game.GetPlayer().RemoveFromFaction(menu)
    EndIf
    Actor akSpeaker = akSpeakerRef as Actor
    If akSpeaker
        OMilkEconomyNative.RefusePaymentCheck(akSpeaker, 1)
    EndIf
EndFunction
