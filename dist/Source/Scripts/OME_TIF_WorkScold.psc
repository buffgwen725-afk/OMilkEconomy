Scriptname OME_TIF_WorkScold Extends TopicInfo Hidden

Function Fragment_0(ObjectReference akSpeakerRef)
    Actor akSpeaker = akSpeakerRef as Actor
    If akSpeaker
        OMilkEconomyNative.ScoldMaid(akSpeaker)
    EndIf
EndFunction
