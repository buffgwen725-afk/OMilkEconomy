Scriptname OME_TIF_RefusalStart Extends TopicInfo Hidden

Function Fragment_0(ObjectReference akSpeakerRef)
    Faction menu = Game.GetFormFromFile(0x35AF, "OMilkEconomy.esp") as Faction
    If menu
        Game.GetPlayer().AddToFaction(menu)
    EndIf
EndFunction
