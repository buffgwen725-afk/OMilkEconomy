Scriptname OME_TIF_MarketInfo Extends TopicInfo Hidden

Function Fragment_0(ObjectReference akSpeakerRef)
    Actor akSpeaker = akSpeakerRef as Actor
    If akSpeaker
        OMilkEconomyNative.AskMarketInfo(akSpeaker)
    EndIf
EndFunction
