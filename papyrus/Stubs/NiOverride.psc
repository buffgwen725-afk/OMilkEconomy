; Compile-time stub for RaceMenu's NiOverride script. RaceMenu ships the
; compiled script but not its source; OME_AnimationControl only calls these two
; global functions, so this stub provides the signatures for PapyrusCompiler.
; It is not packaged and is never used at runtime.
Scriptname NiOverride Hidden

Function SetBodyMorph(ObjectReference akActor, String morphName, String key, Float value) Global
EndFunction

Function UpdateModelWeight(ObjectReference akActor) Global
EndFunction
