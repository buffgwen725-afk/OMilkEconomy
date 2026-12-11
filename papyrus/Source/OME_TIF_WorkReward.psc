Scriptname OME_TIF_WorkReward Extends TopicInfo Hidden

Function Fragment_0(ObjectReference akSpeakerRef)
    Actor akSpeaker = akSpeakerRef as Actor
    If akSpeaker
        OMilkEconomyNative.RewardMaid(akSpeaker)
    EndIf
EndFunction
