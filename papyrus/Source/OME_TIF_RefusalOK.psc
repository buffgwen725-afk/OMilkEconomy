Scriptname OME_TIF_RefusalOK Extends TopicInfo Hidden

Function Fragment_0(ObjectReference akSpeakerRef)
    Faction menu = Game.GetFormFromFile(0x35AF, "OMilkEconomy.esp") as Faction
    If menu
        Game.GetPlayer().RemoveFromFaction(menu)
    EndIf
    Actor akSpeaker = akSpeakerRef as Actor
    If akSpeaker
        OMilkEconomyNative.RefusePaymentOK(akSpeaker)
    EndIf
EndFunction
