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
            std::vector<std::string> pageOrder{ "general", "production", "economy", "integrations", "language", "debug" };
        } general;

        struct Production
        {
            int                  unitsPerLiter{ 100 };
            int                  uiDecimalPlaces{ 1 };
            int                  baseCapacityUnits{ 300 };  // 3 L/day average
            bool                 rateEqualsCapacity{ true };
            int                  limitGainUnitsPerLiterProduced{ 5 };
            int                  initialMilkMaidPercent{ 5 };
            int                  consumptionThresholdPercent{ 90 };
            int                  consumptionWindowHours{ 24 };
            int                  pregnancyConsumptionThresholdPercent{ 45 };
            std::array<int, 4>   noticeMilestonesPercent{ 25, 50, 75, 90 };
            int                  slowdownStartPercent{ 75 };
            int                  slowdownPercentPerExtraPercent{ 1 };
            int                  slowdownCapPercent{ 25 };
            int                  weightKgPerLiter{ 1 };
            double               pregnancyProductionMultiplier{ 0.5 };
            double               pregnancyProductionBonusMultiplier{ 1.5 };
            bool                 pregnancyLimitGrowth{ false };
        } production;

        struct Economy
        {
            int      npcSaleThresholdPercent{ 75 };
            double   npcSaleFractionOfFullness{ 0.5 };
            int      npcSaleCooldownHours{ 6 };
            double   npcSaleRadius{ 1500.0 };  // game units; local buyer search
            int      fullnessReductionPerLiter{ 1 };
            bool     playerSaleUsesInventoryItem{ true };
            bool     playerSaleUsesDialog{ true };
            bool     exoticBuyersIncludeBeasts{ true };
            bool     exoticBuyersIncludeModRaces{ true };
            double   addictionBonusBasePercent{ 5.0 };
            bool     addictionBonusLinear{ true };
            double   lactacidBoostMultiplier{ 3.0 };
            int      lactacidBoostHours{ 6 };
            // Dense+ (renamed Lactacid) keeps its triple-potency behaviour but
            // does NOT instantly convert: conversion only via the normal
            // consumption threshold like any fluid. Kept configurable.
            bool     lactacidConverts{ false };
            // Implementation default for the 0..1 addiction level: 10 litres of
            // milk (potency 1) reach level 1; Lactacid potency 3 reaches it in
            // ~3.33 litres. Exposed as a setting instead of a magic number.
            double   addictionLitersPerLevel{ 10.0 };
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
                { 1, "lactacid", 3.0, 12, 44 },
                { 2, "futanariMilk", 1.5, 8, std::nullopt },
                { 3, "futanariSemen", 2.0, 10, std::nullopt },
                { 4, "semen", 1.0, 5, std::nullopt }
            };
        } economy;

        struct Integrations
        {
            std::string ostimMinVersion{ "0x07020000" };
            bool        ostimNoFurniture{ true };
            bool        ostimNoAutoMode{ true };
            bool        tattooAbuseOnly{ true };
            int         tattooChancePercent{ 25 };
            std::string tattooEntry{ "OME_Womb" };
            int         tattooFadeHours{ 72 };
            int         tattooMode{ 1 };

            // P257 default: when FMR and OMania are both detected, disable both.
            // Configurable escape hatches: "preferFMR" or "preferOMania".
            std::string pregnancyConflictResolution{ "disableBoth" };

            // Stand-in for the future FOMOD flags: an integration is activated
            // only when it is both declared here and detected at runtime.
            std::vector<std::string> optionalPlugins{
                "OStimNPCs", "OSLAroused", "AddictionFramework", "SkoomaWhore",
                "SLHH", "Defeat", "SimpleSlavery", "SlaveTats", "FadeTattoos",
                "OninusLactis", "OMind", "FMR", "OMania", "UBE", "SkyrimNet",
                "SunHelm"
            };
        } integrations;

        struct Persistence
        {
            // P286: dirty flag + write on save/exit by default. The immediate
            // mode writes state.json on every mutation.
            bool immediateWrites{ false };
        } persistence;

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
            //   0 = none (default), 1 = percent, 2 = units, 3 = liters
            int widgetBarLabelMode{ 0 };

            // HUD display style:
            //   0 = meters (bars), 1 = jug icon states (fullness)
            int widgetStyleMode{ 1 };

            // Placement on iWant's 1280x720 grid (widget CENTERS). Defaults:
            // top-right corner (1250/45), 40% scale.
            int widgetX{ 1250 };
            int widgetY{ 45 };
            int widgetScalePercent{ 40 };
        } hud;
    };

    class Config
    {
    public:
        // Persistent state under the SKSE log directory (Documents\My Games\...\SKSE\Plugins\OMilkEconomy).
        static std::optional<std::filesystem::path> Directory();

        // Packaged configuration under Data\SKSE\Plugins\OMilkEconomy (MO2-friendly).
        static std::optional<std::filesystem::path> DataDirectory();

        // Loads settings.json from Data\SKSE\Plugins\OMilkEconomy first, then the
        // legacy SKSE log directory. Missing or invalid fields fall back to the
        // compiled defaults; nothing is written to disk.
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

    private:
        static Settings settings_;
        static bool     usingDefaults_;
    };
}

