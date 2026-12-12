ScriptName OMilkEconomyNative

; Minimal native bridge. C++ owns state.
; OStim/producer boundary. target = milk source, drinker = actor receiving dose.
; Returns true when this dose converts the drinker into a Milk Maid.
String Function GetVersion() Global Native
Bool Function AddDose(Actor akTarget, Actor akDrinker, Float units, String cause) Global Native

; OStim-specific dose with C++-side dedup/cooldown and speed/orgasm scaling.
Bool Function AddOStimMilkDose(Actor akTarget, Actor akDrinker, Int threadId, String sceneId, Int speed, Bool orgasm) Global Native
; OStim blowjob/fellatio: the source is the penis owner, the drinker receives
; semen (futanari semen when the source is a futa).
Bool Function AddOStimSemenDose(Actor akTarget, Actor akDrinker, Int threadId, String sceneId, Int speed, Bool orgasm) Global Native
; OStim non-penetrative stimulation (handjob, boobjob, grinding...): at the
; source's orgasm, drains one jar from the source's semen reserve and gives
; the jar to the actor who performed the action. Returns true when delivered.
Bool Function AddOStimSemenExtract(Actor akSource, Actor akDrinker, Int threadId, String sceneId, Int speed, Bool orgasm) Global Native

; --- Addon API ------------------------------------------------------------
; Armor/machine milk extraction, MME-like: the ADDON owns the item, the
; pacing and the visuals; OMilkEconomy owns the state. Extraction drains up
; to afUnits from the source's current fullness, credits it to total
; production and publishes the OME_MilkExtracted event once. Returns the
; units actually extracted (0 when there is nothing to drain).
Float Function ExtractMilk(Actor akSource, Float afUnits, String asCause) Global Native
; Futa/male equivalent; drains the semen reserve and credits lifetime semen.
Float Function ExtractSemen(Actor akSource, Float afUnits, String asCause) Global Native
; Keyword helpers. aiFluid follows OME_Fluid: 0 milk, 1 dense, 2 futa milk,
; 3 futa semen, 4 semen. An actor checks worn armor; a machine checks its own
; keyword. Custom keyword EditorIDs are configured in settings.json.
Bool Function IsWearingExtractionArmor(Actor akActor, Int aiFluid) Global Native
Bool Function HasExtractionKeyword(ObjectReference akRef, Int aiFluid) Global Native
; Keyword-gated explicit extraction; returns 0 when the actor is not wearing
; the matching extractor armor.
Float Function ExtractFromArmor(Actor akSource, Float afUnits, Int aiFluid, String asCause) Global Native

; Read-only queries for addon condition scripts and UI.
Bool Function IsMilkMaid(Actor akActor) Global Native
Bool Function IsFuta(Actor akActor) Global Native
; Dev/test helper: clears every OME field for the actor so a conversion test
; can be repeated without reloading a save.
Bool Function SetActorStateDebug(Actor akActor, Float fullness, Float semen, Float totalMilk, Float totalSemen, Bool abMaid) Global Native
Bool Function SetManagedPendingGold(Actor akActor, Int aiGold) Global Native
Bool Function ResetActor(Actor akActor) Global Native
Float Function GetFullnessUnits(Actor akActor) Global Native

; Full read-only snapshot. GetMilkMaidInfo layout (31 floats):
; [0 hasState, 1 isMilkMaid, 2 isMilkSource, 3 isPregnant, 4 isMale,
;  5 isFuta, 6 milkReady, 7 semenReady, 8 hasDenseJar, 9 hasJar,
;  10 fullnessUnits, 11 capacityUnits, 12 fullnessPercent,
;  13 semenUnits, 14 semenCapacityUnits, 15 semenPercent,
;  16 milkAddiction (0-100), 17 productionMultiplier,
;  18 productionRatePerDay, 19 nextMilkHours, 20 nextSemenHours,
;  21 milkQuality multiplier, 22 traits word 0, 23 milkQualityScore liters,
;  24 milkQualityTier, 25 semenQuality multiplier, 26 semenQualityScore,
;  27 semenQualityTier, 28 traits word 1, 29 traits word 2, 30 traits word 3]
; Full 64-bit traits mask = w0 + w1*65536 + w2*2^32 + w3*2^48; use
; GetActorContextJson for the integer.
; Tiers: 0 Very low, 1 Low, 2 Medium, 3 High, 4 Perfect. Quality uses the
; actor's lifetime extracted total (totalProducedUnits/totalSemenProducedUnits).
Float[] Function GetMilkMaidInfo(Actor akActor) Global Native
; Hours until the actor's milk reserve is full (0 when not producing/full).
Float Function GetNextMilkingTime(Actor akActor) Global Native
; Effect/price multipliers derived from lifetime extracted total.
Float Function GetMilkQuality(Actor akActor) Global Native
Float Function GetSemenQuality(Actor akActor) Global Native
Int Function GetMilkQualityTier(Actor akActor) Global Native
Int Function GetSemenQualityTier(Actor akActor) Global Native
Float Function GetMilkQualityScore(Actor akActor) Global Native
Float Function GetSemenQualityScore(Actor akActor) Global Native
String Function GetMilkQualityLabel(Actor akActor) Global Native
String Function GetSemenQualityLabel(Actor akActor) Global Native
; Short localized sentence for SkyrimNet prompts, e.g.
; "Milk: High (72.4 L)".
String Function GetMilkQualityComment(Actor akActor) Global Native
String Function GetSemenQualityComment(Actor akActor) Global Native
Bool Function IsMilkReady(Actor akActor) Global Native
Bool Function IsSemenReady(Actor akActor) Global Native
Bool Function HasDenseJar(Actor akActor) Global Native
Bool Function HasJar(Actor akActor) Global Native

; --- Addon API v2 (read-only queries + controlled mutation) ----------------
; Addiction is returned on the 0-100 scale; SetMilkAddiction clamps to 0-100.
; AddMilkAddiction adds a fixed percent, applies trait gain and restarts decay.
Float Function GetSemenUnits(Actor akActor) Global Native
Float Function GetMilkCapacityUnits(Actor akActor) Global Native
Float Function GetSemenCapacityUnits(Actor akActor) Global Native
Float Function GetMilkAddiction(Actor akActor) Global Native
Bool  Function SetMilkAddiction(Actor akActor, Float afPercent) Global Native
Bool  Function AddMilkAddiction(Actor akActor, Float afPercent) Global Native
Float Function GetProductionMultiplier(Actor akActor) Global Native
Float Function GetProductionRatePerDay(Actor akActor) Global Native
; Permanent conversion, same path as the internal conversion driver.
Bool  Function ForceMilkMaid(Actor akActor) Global Native

; Initial random Milk Maid rolls/rules (per-save list + cache).
Int Function RerollInitialMilkMaids() Global Native
Bool Function AddMilkMaidRule(Form akForm) Global Native
Bool Function RemoveMilkMaidRule(Form akForm) Global Native
Int Function GetMilkMaidRollCount() Global Native
Int Function GetMilkMaidRollSelectedCount() Global Native
Int Function GetMilkMaidRuleCount() Global Native
Function SetInitialMilkMaidConfig(Int aiPercent, Bool abSkipProtected) Global Native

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
; --- Dialogue checks (P322-P326) ------------------------------------------
; True for a permanent Milk Maid or an integrated pregnant actor.
Bool Function IsMilkSource(Actor akActor) Global Native
; Displayed chance (0..100); abPlayerIsSource = "may I milk you?".
Int Function GetMilkingChance(Actor akTarget, Bool abPlayerIsSource) Global Native
Int Function GetSaleChance(Actor akBuyer) Global Native
; --- Management (#7) ------------------------------------------------------
; Staged interaction with the current Milk Maid: recruit -> assign -> collect.
Bool Function ManageMilkMaid(Actor akActor) Global Native
; Removes Milk Maid status, factions and management contract; totals and
; permanent morphs remain.
Bool Function CureMilkMaid(Actor akActor) Global Native
; Contract refusal dialogue: 0 Persuasion, 1 Intimidation, 2 Deception, 3 Insight.
Bool Function RefusePaymentOK(Actor akActor) Global Native
Bool Function RefusePaymentCheck(Actor akActor, Int aiSkill) Global Native
Bool Function IsPaymentRefused(Actor akActor) Global Native
; 0 nothing, 1 paid, 2 refused. Drives OME_HasCut/OME_CollectPaid.
Int Function TryCollectDialogue(Actor akActor) Global Native
Bool Function ClearCollectPaid(Actor akActor) Global Native
Bool Function ScoldMaid(Actor akActor) Global Native
Bool Function RewardMaid(Actor akActor) Global Native
Bool Function AskMarketInfo(Actor akActor) Global Native
; Rolls the check; on failure the target enters its refusal cooldown.
Bool Function DialogueMilkingCheck(Actor akTarget, Bool abPlayerIsSource) Global Native
; Rolls the sale check and, on success, performs the private sale.
Bool Function DialogueSellMilk(Actor akBuyer, Form akJar, Int aiCount = 1) Global Native
Bool Function DialogueSellBestMilk(Actor akBuyer) Global Native
; Rents a room from the innkeeper: charges RoomCost and assigns a bed.
Bool Function DialogueRentRoom(Actor akInnkeeper) Global Native
; Starts the OStim milking scene after a successful DialogueMilkingCheck.
Bool Function DialogueStartMilking(Actor akTarget, Bool abPlayerIsSource) Global Native
; Light consent readback/test hooks.
Float Function GetConsentModifier(Actor akTarget) Global Native
Bool Function SetMilkedRecentlyDebug(Actor akActor, Float afHoursAgo) Global Native
; Dense administration to an NPC by conversation.
Int Function GetDenseChance(Actor akTarget) Global Native
Bool Function DialogueAdministerDense(Actor akTarget) Global Native
; Player milk-offer compulsion. IsPlayerMilkCompelled is true at/above the
; configured addiction threshold; TryPlayerCompelledMilk extracts the
; configured dose and feeds the player; AcceptMilkOffer is the normal accept
; path for dialogue fragments when the player can still refuse.
Bool Function IsPlayerMilkCompelled() Global Native
Bool Function TryPlayerCompelledMilk(Actor akSource) Global Native
Bool Function AcceptMilkOffer(Actor akSource, Float afUnits) Global Native
; Accepts the source's semen reserve and feeds it to the player with the
; correct Semen/FutanariSemen fluid. afUnits <= 0 uses the configured semen
; offer dose.
Bool Function AcceptSemenOffer(Actor akSource, Float afUnits) Global Native
; Generic variant; fluid follows OME_Fluid (0/2 milk-like, 3/4 semen-like).
Bool Function AcceptFluidOffer(Actor akSource, Float afUnits, Int aiFluid) Global Native
; Compact HUD status line used by the Milk > Status dialogue suboption.
Bool Function ShowMilkStatus(Actor akSpeaker) Global Native
; Overfull Discomfort ability script hooks.
Float Function GetDiscomfortPercent() Global Native
Float Function GetDiscomfortDefensePercent() Global Native
Float Function GetDiscomfortHealthPercent() Global Native
Function ApplyDiscomfortArousal() Global Native
; Milk withdrawal ability script hooks (0-100 severity and scaled Speech
; penalty). The quest tick adds/removes the ability when severity crosses 0.
Float Function GetWithdrawalPercent() Global Native
Float Function GetWithdrawalSpeechPenalty() Global Native
; Test hook: sets addiction percent and backdates the last milk dose by
; afHoursSinceLastMilk, so withdrawal can be validated without waiting.
Bool Function SetWithdrawalDebug(Actor akActor, Float afAddictionPercent, Float afHoursSinceLastMilk) Global Native
; Current milk weight in kg (1 L = 1 kg); 0 when the player has no state.
Float Function GetMilkWeightKg() Global Native
; Per-actor Fill Her Up retention readback (debug/UI).
Float Function GetFhuTotalCum(Actor akActor) Global Native
Float Function GetFhuBonusPercent(Actor akActor) Global Native
; Refreshes the HUD after debug state edits. The quest tick owns the
; discomfort ability and the milk carry-weight modifier.
Function RefreshBodyEffects() Global Native
; Per-bottle Milk Self loop (1 = milk next, 2 = semen next, 0 = none).
Int Function PeekMilkSelfBottle() Global Native
Int Function ExtractMilkSelfBottle() Global Native
Function NotifyMilkSelf(Int aiExtracted, Bool abCancelled) Global Native
; Expanded on-demand JSON context for SkyrimNet/event consumers.
String Function GetActorContextJson(Actor akActor) Global Native

; Debug readback for live validation. GetActorStateDebug layout:
; [hasState, fullness, produced, addiction, isMilkMaid, consumed, windowStart,
;  lactacidUntil, vendorCooldownUntil]
Float[] Function GetActorStateDebug(Actor akActor) Global Native

; GetOStimDoseDebug layout: [found, lastSceneAgeSec, lastOrgasmAgeSec, trackedPairs]
Float[] Function GetOStimDoseDebug(Actor akTarget, Actor akDrinker) Global Native

; Diagnostic: force state.json to be written now. Returns true on success.
Bool Function SaveStateNow() Global Native


