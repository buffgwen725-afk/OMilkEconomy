// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace OME
{
    struct FluidSetting
    {
        int         id{ 0 };
        std::string key;
        double      potency{ 1.0 };
        int         pricePerLiter{ 0 };
        std::optional<int> purchasePrice;
    };

    struct Settings
    {
        struct General
        {
            std::string language{ "en" };
            bool        debugEnabled{ false };
            bool        logToFile{ true };
            // DirectInput scancode for the Magelight panel toggle. 0x57 = F11.
            int         magelightHotkey{ 0x57 };
            std::vector<std::string> pageOrder{ "general", "production", "economy", "integrations", "language", "debug" };
        } general;

        struct Production
        {
            int                  unitsPerLiter{ 100 };
            int                  uiDecimalPlaces{ 1 };
            int                  baseCapacityUnits{ 300 };  // 3 L/day average
            bool                 rateEqualsCapacity{ true };
            // Capacity growth per litre produced. Kept as a double so the
            // initial 300-unit base stays the same while the late-game scale
            // can be tuned finely (1.58 = level-25 base capacity ~20 L).
            double               limitGainUnitsPerLiterProduced{ 1.58 };
            // Futa semen reserve: starts at 1 L and grows with lifetime semen
            // produced, using the same style of capacity/rate system.
            int                  semenBaseCapacityUnits{ 100 };
            bool                 semenRateEqualsCapacity{ true };
            double               semenLimitGainUnitsPerLiterProduced{ 1.58 };
            // Futas fill both a milk and a semen reserve. Scaling both streams
            // keeps their combined output in line with a single-fluid producer
            // (0.5 = half milk + half semen, same total litres).
            double               futaProductionMultiplier{ 0.5 };
            int                  initialMilkMaidPercent{ 5 };
            // Random NPC Milk Maid roll: skip essential/protected/unique/
            // teammate NPCs by default. Disable to include them; rules always
            // bypass this check.
            bool                 initialMilkMaidSkipProtected{ true };
            // NPC production/catch-up cadence in game hours. The player always
            // uses the normal tick. 0 = update NPCs every tick (constant).
            double               npcUpdateIntervalHours{ 1.0 };
            // Maximum large catch-ups processed per tick (default 2).
            int                  npcCatchupMaxPerTick{ 2 };
            // Dialogue readiness factions. OME_MilkReady / OME_SemenReady are
            // applied when the actor's fullness reaches this percentage of its
            // current capacity; OME_HasJar / OME_HasDenseJar are inventory
            // mirrors updated by the container sink.
            int                  readyMilkPercent{ 50 };
            int                  readySemenPercent{ 50 };
            int                  consumptionThresholdPercent{ 90 };
            int                  consumptionWindowHours{ 24 };
            int                  pregnancyConsumptionThresholdPercent{ 45 };
            int                  slowdownStartPercent{ 75 };
            int                  slowdownPercentPerExtraPercent{ 1 };
            int                  slowdownCapPercent{ 25 };
            // Overfull discomfort ability: visible in Active Effects, applied
            // while milk/semen fullness is over slowdownStartPercent. Values
            // are the percentages at maximum severity; arousal is points per
            // minute at maximum severity.
            bool                 discomfortEnabled{ true };
            double               discomfortDefensePercent{ 25.0 };
            double               discomfortHealthPercent{ 15.0 };
            double               discomfortArousalPerMinute{ 20.0 };
            bool                 discomfortUsesSemen{ true };
            int                  weightKgPerLiter{ 1 };
            int                  denseUnlockLiters{ 20 };
            int                  denseChanceAtUnlockPercent{ 5 };
            int                  denseChancePerLiterPercent{ 1 };
            int                  denseChanceMaxPercent{ 75 };
            // DX scan code used to cancel the per-bottle Milk Self loop.
            // 57 = Space (Jump).
            int                  milkSelfCancelKey{ 57 };
            double               pregnancyProductionMultiplier{ 0.5 };
            double               pregnancyProductionBonusMultiplier{ 1.5 };
            bool                 pregnancyLimitGrowth{ false };
            // Maximum additive OME body morph. Presets remain a separate key
            // and add on top; this caps only the OME contribution. Default 2,
            // configurable up to 5.
            double               morphMax{ 2.0 };
            // Breast VFX on conversion/self-milk. Milk FX (DLL-only) is
            // preferred when loaded; Oninus Lactis NG is the fallback.
            bool                 milkVfxEnabled{ true };
        } production;

        struct Quality
        {
            // Quality is derived from the actor's lifetime extracted total
            // (State::ActorState::totalProducedUnits / totalSemenProducedUnits).
            // multiplier = clamp(base + liters * perLiter, 0.1, maxMultiplier).
            double baseMultiplier{ 0.75 };
            double perLiter{ 0.005 };
            double maxMultiplier{ 1.5 };
            // Ascending liter thresholds for VeryLow/Low/Medium/High/Perfect.
            // Perfect starts where the multiplier reaches maxMultiplier
            // (0.75 + 150 * 0.005 = 1.5), not at 50 L.
            std::array<int, 4> tierLiters{ 5, 15, 50, 150 };
            bool affectsPotency{ true };
            bool affectsPrice{ true };
        } quality;

        struct Bloodline
        {
            // First point cost for each pool. The male pool runs on semen
            // litres, so its base is lower to account for the smaller reserve.
            double milkBaseLiters{ 5.0 };
            double semenBaseLiters{ 2.0 };
            // Percentage growth per earned point: 15 -> 5, 5.75, 6.61...
            double growthPercent{ 15.0 };
            // How much a quality multiplier above/below 1.0 changes the value
            // of each extracted litre (0 = quality ignored, 1 = full effect).
            double qualityWeight{ 0.75 };
            // Multiplier applied when the fluid reaches the Perfect tier
            // ("dense" milk/seed).
            double denseMultiplier{ 1.5 };
            // NPC trees progress from a mix of production and sales. The cost
            // curve uses the same base/growth values multiplied by this factor.
            double npcCostMultiplier{ 1.25 };
            double npcProductionProgressPerLiter{ 1.0 };
            double npcSaleProgressPerLiter{ 0.25 };
            double npcSaleProgressPerGold{ 0.10 };
        } bloodline;

        struct Economy
        {
            int      npcSaleThresholdPercent{ 75 };
            double   npcSaleFractionOfFullness{ 0.5 };
            int      npcSaleCooldownHours{ 1 };
            // One extra jar per this many litres of actor capacity:
            // 20 L capacity -> 4 jars, 25 L -> 5, with a minimum of one.
            double   npcSaleLitersPerExtraJar{ 5.0 };
            // Better sellers (vendor skill + fluid quality) can exceed the base
            // jar count by up to this percentage.
            double   npcSaleSkillBonusPercent{ 50.0 };
            // Sale size floor before skill/quality: 25% means a completely
            // unskilled seller only gets a quarter of the capacity-based base.
            double   npcSaleSkillFloorPercent{ 25.0 };
            // Random shortfall per sale (0-90%). High-merit sellers vary less.
            double   npcSaleVolumeVariancePercent{ 35.0 };
            // Futa/male semen sales use their own threshold/fraction/cooldown
            // so milk and semen reserves can be traded independently.
            int      npcSemenSaleThresholdPercent{ 75 };
            double   npcSemenSaleFractionOfFullness{ 0.5 };
            int      npcSemenSaleCooldownHours{ 1 };
            double   npcSaleRadius{ 1500.0 };  // game units; local buyer search
            // Collection dialogue: "About my cut..." is gated by pending gold
            // and this cooldown; new sales clear the cooldown.
            int      cutTalkCooldownHours{ 1 };
            // Local buyer purchase simulation. Chance = base + vendor skill +
            // player Speech + city demand trend + buyer preference.
            int      npcPurchaseBaseChancePercent{ 55 };
            double   npcPurchaseVendorSkillScale{ 0.35 };
            double   npcPurchasePlayerSpeechScale{ 0.20 };
            double   npcPurchaseTrendRangePercent{ 15.0 };
            int      npcPurchaseTrendPeriodHours{ 168 };
            double   npcPurchaseQualityBonusPerTier{ 3.0 };
            int      npcPurchaseFailCooldownHours{ 2 };
            double   npcVendorSkillGainPerSale{ 1.0 };
            int      npcVendorSkillMax{ 100 };
            // Recent-sale market saturation per city: each city tracks litres
            // sold and recovers over marketSaturationRecoveryHours. The price
            // penalty is per litre sold, capped by the max percentage.
            bool     marketSaturationEnabled{ true };
            double   marketSaturationPenaltyPerLiterPercent{ 0.7 };
            double   marketSaturationMaxPenaltyPercent{ 50.0 };
            double   marketSaturationRecoveryHours{ 168.0 };
            // Buyer profession price multipliers (vanilla job factions).
            double   vendorPriceAlchemist{ 1.15 };
            double   vendorPriceInnkeeper{ 1.10 };
            double   vendorPriceFood{ 1.05 };
            double   vendorPriceGeneral{ 1.00 };
            double   vendorPriceFletcher{ 0.95 };
            double   vendorPriceTailor{ 0.90 };
            double   vendorPriceBlacksmith{ 0.85 };
            double   vendorPriceCaravan{ 1.10 };
            // Scold / reward at collection.
            int      workTalkCooldownHours{ 24 };
            double   scoldRefusalReduction{ 0.05 };
            double   scoldVendorSkillLoss{ 2.0 };
            double   rewardRefusalReduction{ 0.05 };
            double   rewardVendorSkillGain{ 2.0 };
            int      rewardGoldCost{ 25 };
            int      fullnessReductionPerLiter{ 1 };
            bool     playerSaleUsesInventoryItem{ true };
            bool     playerSaleUsesDialog{ true };
            bool     exoticBuyersIncludeBeasts{ true };
            bool     exoticBuyersIncludeModRaces{ true };
            // Production buff from the consumption/conversion bar (same curve
            // for non-Maids converting and Maids producing). Max +5% by default.
            double   conversionBonusBasePercent{ 5.0 };
            bool     conversionBonusLinear{ true };
            // Buyer's milk addiction (0-100%) makes dialogue sales easier.
            double   addictionSaleBonusPercent{ 25.0 };
            // Dense jars keep the triple-potency behaviour but do NOT convert
            // instantly: conversion only via the normal consumption threshold.
            // Implementation default for the 0..1 addiction level: 10 litres of
            // milk (potency 1) reach level 1; Dense potency 3 reaches it in
            // ~3.33 litres. Exposed as a setting instead of a magic number.
            double   addictionLitersPerLevel{ 15.0 };
            // Fill Her Up retention: each retained unit/litre adds this
            // fraction to milk and semen production, capped.
            double   fhuBoostPerUnit{ 0.02 };
            double   fhuMaxBoostPercent{ 50.0 };
            // OStim non-penetrative extraction: at the source's orgasm drain a
            // semen jar and deliver it to the player (or to the performer when
            // no player is involved). Disable to keep OStim purely ingest.
            bool     ostimSemenJarExtraction{ true };
            double   ostimBaseDoseUnits{ 1.0 };
            double   ostimSpeedScalePerLevel{ 0.15 };
            double   ostimOrgasmBonusUnits{ 0.75 };
            int      ostimSceneCooldownMs{ 12000 };
            int      ostimMinIntervalMs{ 4000 };
            int      ostimOrgasmCooldownMs{ 8000 };
            // Liters represented by one jar item (merchant sales/consumption).
            double   jarLitersPerJar{ 1.0 };
            std::vector<FluidSetting> fluids{
                { 0, "milk", 1.0, 5, std::nullopt },
                { 1, "dense", 3.0, 12, 44 },
                { 2, "futanariMilk", 1.5, 8, std::nullopt },
                { 3, "futanariSemen", 0.75, 10, std::nullopt },
                { 4, "semen", 0.5, 5, std::nullopt }
            };
        } economy;

        struct Extraction
        {
            // Keyword-driven armor/machine extraction. Off by default: the
            // addon can always call OME_ExtractMilk/Semen explicitly. When
            // enabled, actors wearing armor with one of these keywords are
            // drained at the configured game-hour interval.
            bool     armorAutoEnabled{ false };
            double   armorIntervalHours{ 0.25 };
            double   armorUnitsPerTick{ 10.0 };
            std::vector<std::string> milkKeywords{ "OME_ExtractionMilkKeyword" };
            std::vector<std::string> semenKeywords{ "OME_ExtractionSemenKeyword" };
        } extraction;

        struct Controller
        {
            // XInput masks. Defaults use the left shoulder as a modifier so
            // the face buttons keep their vanilla activate/jump/etc. roles:
            // LB+Y Milk Self, LB+X extract, LB+B sell, LB+A manage.
            bool     enabled{ true };
            int      modifierButton{ 0x0100 };
            int      milkSelfButton{ 0x8000 };
            int      extractButton{ 0x4000 };
            int      sellButton{ 0x2000 };
            int      manageButton{ 0x1000 };
            double   extractUnits{ 10.0 };
            bool     extractSemen{ true };
        } controller;

        struct Dialogue
        {
            // Player-initiated milking request (both directions) and private
            // sale proposal. Chance = base + Speech * speechScale + the milk
            // source's fullness ratio * fullnessBonus, clamped by the module.
            int    milkBaseChancePercent{ 50 };
            double milkSpeechScale{ 0.5 };
            int    milkFullnessBonusPercent{ 25 };
            int    milkFailCooldownHours{ 2 };
            int    saleBaseChancePercent{ 50 };
            double saleSpeechScale{ 0.5 };
            int    saleFailCooldownHours{ 1 };
            // Administering a Dense jar to an NPC by conversation.
            int    denseBaseChancePercent{ 50 };
            double denseSpeechScale{ 0.5 };
            int    denseFailCooldownHours{ 2 };
            // Chance (%) that a failed forced conversion gets an aggressive
            // dialogue response (raised voice, doubled refusal cooldown).
            int    forceFailAggressiveChancePercent{ 50 };
            // Dialogue Speech proxy until DIAL/INFO fragments pass the real
            // Papyrus GetActorValue("Speech") result to the natives. C++ must
            // not call Actor::GetActorValue from a VM/job thread.
            double speechValue{ 50.0 };
            // NPC -> player offers: when a Milk Maid nearby has enough milk,
            // offer it periodically. Above the addiction threshold the offer
            // cannot be refused (Dialogue::TryPlayerCompelledMilk).
            bool   npcOfferPlayerEnabled{ true };
            double npcOfferPlayerIntervalHours{ 2.0 };
            double npcOfferPlayerRadius{ 400.0 };
            int    npcOfferPlayerMinFullnessPercent{ 50 };
            double npcOfferPlayerUnits{ 50.0 };
            // Futa/male semen offers use a separate gate and dose. The offer
            // interval/radius are shared with the milk offer scan.
            bool   npcOfferPlayerSemenEnabled{ true };
            int    npcOfferPlayerSemenMinFullnessPercent{ 50 };
            double npcOfferPlayerSemenUnits{ 50.0 };
            // Light consent for milking interactions. Combat can block the
            // scene entirely; relationship, a recent milking and the target's
            // cached OSL arousal adjust the chance.
            bool   consentEnabled{ true };
            bool   consentCombatBlock{ true };
            bool   consentRelationshipEnabled{ true };
            double consentRecentMilkingHours{ 2.0 };
            double consentRecentMilkingPenaltyPercent{ 30.0 };
            double consentArousalBonusPercent{ 15.0 };
            int    consentArousalThresholdPercent{ 50 };
        } dialogue;

        struct Addiction
        {
            // OME milk-addiction gain multiplier (1 = ~7.3% per 1 L base milk,
            // 15 L per level). 1.1 gives ~8% per normal 1 L jar and ~24% per
            // Dense 1 L jar.
            double gainMultiplier{ 1.1 };
            // Lazy linear decay as percent points per game day (5 = 5%/day,
            // so one normal 11% jar per day still accumulates).
            double decayPercentPerDay{ 5.0 };
            // Player compulsion: at/above this addiction percentage (0-100),
            // an offered milk drink cannot be refused and is consumed.
            bool   playerCompulsionEnabled{ true };
            int    playerCompulsionThresholdPercent{ 75 };
            double playerCompulsionDoseUnits{ 50.0 };
            // Light withdrawal: while addiction is at/above the threshold and
            // no milk has been drunk for withdrawalAfterHours, Speech and
            // dialogue sale/milking checks are penalized. Drinking milk clears
            // it immediately; reaching 0 addiction also removes the penalties.
            bool   withdrawalEnabled{ true };
            int    withdrawalThresholdPercent{ 50 };
            double withdrawalAfterHours{ 24.0 };
            double withdrawalSpeechPenalty{ 15.0 };
            double withdrawalSalePenaltyPercent{ 10.0 };
            double withdrawalNoticeHours{ 6.0 };
        } addiction;

        struct Integrations
        {
            std::string ostimMinVersion{ "0x07020000" };
            bool        ostimNoFurniture{ true };
            bool        ostimNoAutoMode{ true };

            // Per-actor FHU retention poll cadence. FHU totals change on a
            // scene/game-hour scale and OStim orgasms force an immediate
            // refresh, so 60 s avoids a GetTotalCum dispatch storm without a
            // perceptible production delay.
            int         fhuPollSeconds{ 60 };

            // FMR is the only supported pregnancy source.

            // Declared optional integrations. Each block is active only when
            // the mod is both declared here and detected at runtime.
            std::vector<std::string> optionalPlugins{
                "OStimNPCs", "OSLAroused",
                "OninusLactis", "FMR", "UBE", "SkyrimNet", "SunHelm",
                "FHU", "UIHOLD"
            };
        } integrations;

        struct Persistence
        {
            // P286: dirty flag + write on save/exit by default. The immediate
            // mode writes state.json on every mutation.
            bool immediateWrites{ false };
        } persistence;

        struct Portraits
        {
            // Optional Mesh Rendering Framework render. When disabled (or MRF
            // is absent), DataUri returns the packaged per-race fallback PNG.
            bool renderWithMrf{ true };
            // 256 is the default. 512 is optional: sharper at high DPI, but
            // roughly 4x the pixels and a heavier Magelight data URI.
            int resolution{ 256 };
        } portraits;

        struct Hud
        {
            // Optional iWant Widgets HUD (runtime-detected, toggleable from
            // the settings menu). Shows accumulated liters, fullness and
            // addiction for the player.
            bool iWantWidgets{ true };

            // When the widgets are RELEVANT (auto-show/hide):
            //   0 = always while enabled
            //   1 = only while the player is a Milk Maid      (default)
            //   2 = fullness at/above widgetRelevancePercent
            //   3 = sellable: fullness at/above the economy sale threshold
            int widgetRelevanceMode{ 1 };
            int widgetRelevancePercent{ 25 };  // mode 2 threshold

            // Text over each bar / inside the jug:
            //   0 = none, 1 = percent (default), 2 = units, 3 = liters
            int widgetBarLabelMode{ 1 };

            // HUD display style:
            //   0 = meters (bars), 1 = jug icon states (fullness)
            int widgetStyleMode{ 1 };

            // Optional third meter for the milk addiction level. Off by
            // default: the normal HUD only shows the relevant fluid bars
            // (milk for female/futa, semen for male/futa).
            bool showConversionBar{ true };

            // Placement on iWant's 1280x720 grid (widget CENTERS). Defaults:
            // top-right corner (1250/45), 60% scale.
            int widgetX{ 1250 };
            int widgetY{ 45 };
            int widgetScalePercent{ 60 };
        } hud;
    };

    class Config
    {
    public:
        // User-writable state/settings under Documents\My Games\...\SKSE\Plugins\OMilkEconomy.
        static std::optional<std::filesystem::path> Directory();

        // Packaged read-only defaults under Data\SKSE\Plugins\OMilkEconomy.
        static std::optional<std::filesystem::path> DataDirectory();

        // Loads settings.json from the user directory first, then the packaged
        // default. Missing or invalid fields fall back to the compiled defaults;
        // nothing is written to disk by Load().
        static void Load();

        [[nodiscard]] static const Settings& Get() noexcept { return settings_; }

        // Settings menu only (SKSE Menu Framework render callbacks, game
        // frozen while the menu is open). Never hand this reference to
        // gameplay code.
        [[nodiscard]] static Settings& Mutable() noexcept { return settings_; }

        // Writes the current settings to settings.json: the packaged
        // Data\SKSE\Plugins\OMilkEconomy folder when present, else the legacy
        // SKSE log directory. Returns false when no directory is available or
        // the write fails.
        [[nodiscard]] static bool Save();

        // True when settings.json was missing or invalid and compiled defaults
        // are in use. Used by the startup guards (P276).
        [[nodiscard]] static bool UsingDefaults() noexcept { return usingDefaults_; }

        // Path of the settings.json used by the last Load(). Empty when the
        // compiled defaults are active. Shown in the settings diagnostics.
        [[nodiscard]] static std::filesystem::path SourcePath() { return sourcePath_; }

        // Current settings schema version (persistence/migration).
        [[nodiscard]] static int SchemaVersion() noexcept;

    private:
        static Settings              settings_;
        static bool                  usingDefaults_;
        static std::filesystem::path sourcePath_;
    };
}


