ScriptName OMilkEconomyNative

; Minimal native bridge. OMania natives are read from Papyrus; C++ owns state.
; GetOManiaState returns: [isPregnant, isCarrier, hasGestationForm, isGestatingBaby, progress, isLactating, hasMilkForm, valid]
Float[] Function GetOManiaState(Actor akActor) Global Native
Int Function PushOManiaState(Actor akActor, Bool isPregnant, Bool isCarrier, Bool hasGestationForm, Bool isGestatingBaby, Float progress, Bool isLactating, Bool hasMilkForm) Global Native
Bool Function IsOManiaBridgeNeeded() Global Native

; OStim/producer boundary. target = milk source, drinker = actor receiving dose.
; Returns true when this dose converts the drinker into a Milk Maid.
String Function GetVersion() Global Native
Bool Function AddDose(Actor akTarget, Actor akDrinker, Float units, String cause) Global Native

; OStim-specific dose with C++-side dedup/cooldown and speed/orgasm scaling.
Bool Function AddOStimMilkDose(Actor akTarget, Actor akDrinker, Int threadId, String sceneId, Int speed, Bool orgasm) Global Native

; --- Addon API ------------------------------------------------------------
; Armor/machine milk extraction, MME-like: the ADDON owns the item, the
; pacing and the visuals; OMilkEconomy owns the state. Extraction drains up
; to afUnits from the source's current fullness, credits it to total
; production and publishes the OME_MilkExtracted event once. Returns the
; units actually extracted (0 when there is nothing to drain).
Float Function ExtractMilk(Actor akSource, Float afUnits, String asCause) Global Native

; Read-only queries for addon condition scripts and UI.
Bool Function IsMilkMaid(Actor akActor) Global Native
Float Function GetFullnessUnits(Actor akActor) Global Native

; SunHelm readback: [thirst, hunger, fatigue, available]. Zeros when absent.
Float[] Function GetSunHelmNeeds() Global Native

; --- Economy / dialogue sale ------------------------------------------------
; Private player -> NPC sale: removes aiCount jars of akJar from the player,
; makes the buyer consume them, pays the base sell price and publishes
; OME_MilkSold once. Returns false when the player lacks the jars, the buyer
; cannot pay, or the form is not an OME jar.
Bool Function SellMilkJar(Actor akBuyer, Form akJar, Int aiCount = 1) Global Native
; Sells the most valuable OME jar the buyer can afford (dialogue fragments).
Bool Function SellBestMilkJar(Actor akBuyer) Global Native
; Base sell-price quote for aiCount jars (0 for invalid/valueless forms).
Int Function GetMilkJarPrice(Actor akBuyer, Form akJar, Int aiCount = 1) Global Native

; Debug readback for live validation. GetActorStateDebug layout:
; [hasState, fullness, produced, addiction, isMilkMaid, consumed, windowStart,
;  lactacidUntil, vendorCooldownUntil]
Float[] Function GetActorStateDebug(Actor akActor) Global Native

; GetOStimDoseDebug layout: [found, lastSceneAgeSec, lastOrgasmAgeSec, trackedPairs]
Float[] Function GetOStimDoseDebug(Actor akTarget, Actor akDrinker) Global Native

; Diagnostic: force state.json to be written now. Returns true on success.
Bool Function SaveStateNow() Global Native
