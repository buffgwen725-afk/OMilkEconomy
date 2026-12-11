// SPDX-License-Identifier: GPL-3.0-or-later
#include "OME/Config.h"

#include <nlohmann/json.hpp>

#include <REL/Module.h>

#include <algorithm>
#include <fstream>

namespace
{
    using json = nlohmann::json;

    template <class T>
    T readValue(const json& a_object, const char* a_key, T a_fallback)
    {
        if (!a_object.is_object()) {
            return a_fallback;
        }

        const auto it = a_object.find(a_key);
        if (it == a_object.end() || it->is_null()) {
            return a_fallback;
        }

        try {
            return it->get<T>();
        } catch (const json::exception&) {
            return a_fallback;
        }
    }

    std::vector<std::string> readStringArray(const json& a_object, const char* a_key, const std::vector<std::string>& a_fallback)
    {
        if (!a_object.is_object()) {
            return a_fallback;
        }

        const auto it = a_object.find(a_key);
        if (it == a_object.end() || !it->is_array()) {
            return a_fallback;
        }

        std::vector<std::string> result;
        result.reserve(it->size());
        for (const auto& entry : *it) {
            if (!entry.is_string()) {
                return a_fallback;
            }
            result.push_back(entry.get<std::string>());
        }
        return result.empty() ? a_fallback : result;
    }

    void readFluids(const json& a_root, OME::Settings& a_settings)
    {
        const auto it = a_root.find("fluids");
        if (it == a_root.end() || !it->is_array()) {
            return;
        }

        for (auto& target : a_settings.economy.fluids) {
            for (const auto& source : *it) {
                if (readValue(source, "id", -1) != target.id) {
                    continue;
                }

                target.key = readValue(source, "key", target.key);
                target.potency = readValue(source, "potency", target.potency);
                target.pricePerLiter = readValue(source, "pricePerLiter", target.pricePerLiter);

                if (const auto purchase = source.find("purchasePrice");
                    purchase != source.end() && !purchase->is_null()) {
                    target.purchasePrice = readValue(source, "purchasePrice", 0);
                }
                break;
            }
        }
    }
}

namespace OME
{
    Settings Config::settings_{};
    bool     Config::usingDefaults_{ false };

    std::optional<std::filesystem::path> Config::Directory()
    {
        auto path = SKSE::log::log_directory();
        if (!path) {
            return std::nullopt;
        }

        *path /= "Plugins";
        *path /= "OMilkEconomy";
        return path;
    }

    std::optional<std::filesystem::path> Config::DataDirectory()
    {
        const auto executable = REL::Module::get().filePath();
        if (!executable.empty()) {
            const std::wstring executablePath{ executable.data(), executable.size() };
            auto               path = std::filesystem::path(executablePath).parent_path() /
                                     "Data" / "SKSE" / "Plugins" / "OMilkEconomy";
            if (std::filesystem::exists(path)) {
                return path;
            }
        }

        auto cwdPath = std::filesystem::current_path() / "Data" / "SKSE" / "Plugins" / "OMilkEconomy";
        if (std::filesystem::exists(cwdPath)) {
            return cwdPath;
        }

        return std::nullopt;
    }

    void Config::Load()
    {
        Settings loaded;

        std::filesystem::path path;
        if (const auto data = DataDirectory(); data && std::filesystem::exists(*data / "settings.json")) {
            path = *data / "settings.json";
        } else if (const auto legacy = Directory(); legacy && std::filesystem::exists(*legacy / "settings.json")) {
            path = *legacy / "settings.json";
        } else {
            SKSE::log::warn(
                "OME: settings.json not found in Data\\SKSE\\Plugins\\OMilkEconomy or SKSE\\Plugins\\OMilkEconomy; using built-in defaults");
            settings_ = loaded;
            usingDefaults_ = true;
            return;
        }

        json root;
        try {
            std::ifstream stream(path);
            stream >> root;
        } catch (const json::exception& e) {
            SKSE::log::warn("OME: invalid settings.json ({}); using built-in defaults", e.what());
            settings_ = loaded;
            usingDefaults_ = true;
            return;
        }

        if (!root.is_object()) {
            SKSE::log::warn("OME: settings.json root is not an object; using built-in defaults");
            settings_ = loaded;
            usingDefaults_ = true;
            return;
        }

        const auto general = root.value("general", json::object());
        loaded.general.language = readValue(general, "language", loaded.general.language);
        loaded.general.debugEnabled = readValue(general, "debugEnabled", loaded.general.debugEnabled);
        loaded.general.logToFile = readValue(general, "logToFile", loaded.general.logToFile);
        loaded.general.pageOrder = readStringArray(general, "pageOrder", loaded.general.pageOrder);

        const auto production = root.value("production", json::object());
        loaded.production.unitsPerLiter = readValue(production, "unitsPerLiter", loaded.production.unitsPerLiter);
        loaded.production.uiDecimalPlaces = readValue(production, "uiDecimalPlaces", loaded.production.uiDecimalPlaces);
        loaded.production.baseCapacityUnits = readValue(production, "baseCapacityUnits", loaded.production.baseCapacityUnits);
        loaded.production.rateEqualsCapacity = readValue(production, "rateEqualsCapacity", loaded.production.rateEqualsCapacity);
        loaded.production.limitGainUnitsPerLiterProduced = readValue(production, "limitGainUnitsPerLiterProduced", loaded.production.limitGainUnitsPerLiterProduced);
        loaded.production.initialMilkMaidPercent = readValue(production, "initialMilkMaidPercent", loaded.production.initialMilkMaidPercent);
        loaded.production.consumptionThresholdPercent = readValue(production, "consumptionThresholdPercent", loaded.production.consumptionThresholdPercent);
        loaded.production.consumptionWindowHours = readValue(production, "consumptionWindowHours", loaded.production.consumptionWindowHours);
        loaded.production.pregnancyConsumptionThresholdPercent = readValue(production, "pregnancyConsumptionThresholdPercent", loaded.production.pregnancyConsumptionThresholdPercent);
        loaded.production.slowdownStartPercent = readValue(production, "slowdownStartPercent", loaded.production.slowdownStartPercent);
        loaded.production.slowdownPercentPerExtraPercent = readValue(production, "slowdownPercentPerExtraPercent", loaded.production.slowdownPercentPerExtraPercent);
        loaded.production.slowdownCapPercent = readValue(production, "slowdownCapPercent", loaded.production.slowdownCapPercent);
        loaded.production.weightKgPerLiter = readValue(production, "weightKgPerLiter", loaded.production.weightKgPerLiter);
        loaded.production.pregnancyProductionMultiplier = readValue(production, "pregnancyProductionMultiplier", loaded.production.pregnancyProductionMultiplier);
        loaded.production.pregnancyProductionBonusMultiplier = readValue(production, "pregnancyProductionBonusMultiplier", loaded.production.pregnancyProductionBonusMultiplier);
        loaded.production.pregnancyLimitGrowth = readValue(production, "pregnancyLimitGrowth", loaded.production.pregnancyLimitGrowth);

        if (const auto milestones = production.find("noticeMilestonesPercent");
            milestones != production.end() && milestones->is_array()) {
            const auto count = std::min<std::size_t>(loaded.production.noticeMilestonesPercent.size(), milestones->size());
            for (std::size_t i = 0; i < count; ++i) {
                try {
                    loaded.production.noticeMilestonesPercent[i] = (*milestones)[i].get<int>();
                } catch (const json::exception&) {
                    // Keep the compiled default for this milestone.
                }
            }
        }

        const auto economy = root.value("economy", json::object());
        loaded.economy.npcSaleThresholdPercent = readValue(economy, "npcSaleThresholdPercent", loaded.economy.npcSaleThresholdPercent);
        loaded.economy.npcSaleFractionOfFullness = readValue(economy, "npcSaleFractionOfFullness", loaded.economy.npcSaleFractionOfFullness);
        loaded.economy.npcSaleCooldownHours = readValue(economy, "npcSaleCooldownHours", loaded.economy.npcSaleCooldownHours);
        loaded.economy.npcSaleRadius = readValue(economy, "npcSaleRadius", loaded.economy.npcSaleRadius);
        loaded.economy.fullnessReductionPerLiter = readValue(economy, "fullnessReductionPerLiter", loaded.economy.fullnessReductionPerLiter);
        loaded.economy.playerSaleUsesInventoryItem = readValue(economy, "playerSaleUsesInventoryItem", loaded.economy.playerSaleUsesInventoryItem);
        loaded.economy.playerSaleUsesDialog = readValue(economy, "playerSaleUsesDialog", loaded.economy.playerSaleUsesDialog);
        loaded.economy.exoticBuyersIncludeBeasts = readValue(economy, "exoticBuyersIncludeBeasts", loaded.economy.exoticBuyersIncludeBeasts);
        loaded.economy.exoticBuyersIncludeModRaces = readValue(economy, "exoticBuyersIncludeModRaces", loaded.economy.exoticBuyersIncludeModRaces);
        loaded.economy.addictionBonusBasePercent = readValue(economy, "addictionBonusBasePercent", loaded.economy.addictionBonusBasePercent);
        loaded.economy.addictionBonusLinear = readValue(economy, "addictionBonusLinear", loaded.economy.addictionBonusLinear);
        loaded.economy.lactacidBoostMultiplier = readValue(economy, "lactacidBoostMultiplier", loaded.economy.lactacidBoostMultiplier);
        loaded.economy.lactacidBoostHours = readValue(economy, "lactacidBoostHours", loaded.economy.lactacidBoostHours);
        loaded.economy.lactacidConverts = readValue(economy, "lactacidConverts", loaded.economy.lactacidConverts);
        loaded.economy.addictionLitersPerLevel = readValue(economy, "addictionLitersPerLevel", loaded.economy.addictionLitersPerLevel);
        loaded.economy.ostimBaseDoseUnits = readValue(economy, "ostimBaseDoseUnits", loaded.economy.ostimBaseDoseUnits);
        loaded.economy.ostimSpeedScalePerLevel = readValue(economy, "ostimSpeedScalePerLevel", loaded.economy.ostimSpeedScalePerLevel);
        loaded.economy.ostimOrgasmBonusUnits = readValue(economy, "ostimOrgasmBonusUnits", loaded.economy.ostimOrgasmBonusUnits);
        loaded.economy.ostimSceneCooldownMs = readValue(economy, "ostimSceneCooldownMs", loaded.economy.ostimSceneCooldownMs);
        loaded.economy.ostimMinIntervalMs = readValue(economy, "ostimMinIntervalMs", loaded.economy.ostimMinIntervalMs);
        loaded.economy.ostimOrgasmCooldownMs = readValue(economy, "ostimOrgasmCooldownMs", loaded.economy.ostimOrgasmCooldownMs);
        loaded.economy.jarLitersPerJar = readValue(economy, "jarLitersPerJar", loaded.economy.jarLitersPerJar);
        readFluids(economy, loaded);

        const auto integrations = root.value("integrations", json::object());
        loaded.integrations.ostimMinVersion = readValue(integrations, "ostimMinVersion", loaded.integrations.ostimMinVersion);
        loaded.integrations.ostimNoFurniture = readValue(integrations, "ostimNoFurniture", loaded.integrations.ostimNoFurniture);
        loaded.integrations.ostimNoAutoMode = readValue(integrations, "ostimNoAutoMode", loaded.integrations.ostimNoAutoMode);
        loaded.integrations.tattooAbuseOnly = readValue(integrations, "tattooAbuseOnly", loaded.integrations.tattooAbuseOnly);
        loaded.integrations.tattooChancePercent = readValue(integrations, "tattooChancePercent", loaded.integrations.tattooChancePercent);
        loaded.integrations.tattooEntry = readValue(integrations, "tattooEntry", loaded.integrations.tattooEntry);
        loaded.integrations.tattooFadeHours = readValue(integrations, "tattooFadeHours", loaded.integrations.tattooFadeHours);
        loaded.integrations.tattooMode = readValue(integrations, "tattooMode", loaded.integrations.tattooMode);
        loaded.integrations.pregnancyConflictResolution =
            readValue(integrations, "pregnancyConflictResolution", loaded.integrations.pregnancyConflictResolution);
        loaded.integrations.optionalPlugins = readStringArray(integrations, "optionalPlugins", loaded.integrations.optionalPlugins);

        const auto persistence = root.value("persistence", json::object());
        loaded.persistence.immediateWrites = readValue(persistence, "immediateWrites", loaded.persistence.immediateWrites);

        const auto hud = root.value("hud", json::object());
        loaded.hud.iWantWidgets = readValue(hud, "iWantWidgets", loaded.hud.iWantWidgets);
        loaded.hud.widgetRelevanceMode = readValue(hud, "widgetRelevanceMode", loaded.hud.widgetRelevanceMode);
        loaded.hud.widgetRelevancePercent = readValue(hud, "widgetRelevancePercent", loaded.hud.widgetRelevancePercent);
        loaded.hud.widgetBarLabelMode = readValue(hud, "widgetBarLabelMode", loaded.hud.widgetBarLabelMode);
        loaded.hud.widgetStyleMode = readValue(hud, "widgetStyleMode", loaded.hud.widgetStyleMode);
        if (loaded.hud.widgetStyleMode < 0 || loaded.hud.widgetStyleMode > 1) {
            // "Bars + icon" was removed: clamp old saves to the jug style.
            loaded.hud.widgetStyleMode = 1;
        }
        loaded.hud.widgetX = readValue(hud, "widgetX", loaded.hud.widgetX);
        loaded.hud.widgetY = readValue(hud, "widgetY", loaded.hud.widgetY);
        loaded.hud.widgetScalePercent = readValue(hud, "widgetScalePercent", loaded.hud.widgetScalePercent);

        settings_ = loaded;
        usingDefaults_ = false;
        SKSE::log::info("OME: settings loaded from {}", path.string());
    }

    bool Config::Save()
    {
        std::filesystem::path path;
        if (const auto data = DataDirectory()) {
            path = *data / "settings.json";
        } else if (const auto legacy = Directory()) {
            path = *legacy / "settings.json";
        } else {
            SKSE::log::warn("OME: no configuration directory available for settings.json");
            return false;
        }

        try {
            json root;

            root["general"] = {
                { "language", settings_.general.language },
                { "debugEnabled", settings_.general.debugEnabled },
                { "logToFile", settings_.general.logToFile },
                { "pageOrder", settings_.general.pageOrder }
            };

            root["production"] = {
                { "unitsPerLiter", settings_.production.unitsPerLiter },
                { "uiDecimalPlaces", settings_.production.uiDecimalPlaces },
                { "baseCapacityUnits", settings_.production.baseCapacityUnits },
                { "rateEqualsCapacity", settings_.production.rateEqualsCapacity },
                { "limitGainUnitsPerLiterProduced", settings_.production.limitGainUnitsPerLiterProduced },
                { "initialMilkMaidPercent", settings_.production.initialMilkMaidPercent },
                { "consumptionThresholdPercent", settings_.production.consumptionThresholdPercent },
                { "consumptionWindowHours", settings_.production.consumptionWindowHours },
                { "pregnancyConsumptionThresholdPercent", settings_.production.pregnancyConsumptionThresholdPercent },
                { "noticeMilestonesPercent", settings_.production.noticeMilestonesPercent },
                { "slowdownStartPercent", settings_.production.slowdownStartPercent },
                { "slowdownPercentPerExtraPercent", settings_.production.slowdownPercentPerExtraPercent },
                { "slowdownCapPercent", settings_.production.slowdownCapPercent },
                { "weightKgPerLiter", settings_.production.weightKgPerLiter },
                { "pregnancyProductionMultiplier", settings_.production.pregnancyProductionMultiplier },
                { "pregnancyProductionBonusMultiplier", settings_.production.pregnancyProductionBonusMultiplier },
                { "pregnancyLimitGrowth", settings_.production.pregnancyLimitGrowth }
            };

            json economy = {
                { "npcSaleThresholdPercent", settings_.economy.npcSaleThresholdPercent },
                { "npcSaleFractionOfFullness", settings_.economy.npcSaleFractionOfFullness },
                { "npcSaleCooldownHours", settings_.economy.npcSaleCooldownHours },
                { "npcSaleRadius", settings_.economy.npcSaleRadius },
                { "fullnessReductionPerLiter", settings_.economy.fullnessReductionPerLiter },
                { "playerSaleUsesInventoryItem", settings_.economy.playerSaleUsesInventoryItem },
                { "playerSaleUsesDialog", settings_.economy.playerSaleUsesDialog },
                { "exoticBuyersIncludeBeasts", settings_.economy.exoticBuyersIncludeBeasts },
                { "exoticBuyersIncludeModRaces", settings_.economy.exoticBuyersIncludeModRaces },
                { "addictionBonusBasePercent", settings_.economy.addictionBonusBasePercent },
                { "addictionBonusLinear", settings_.economy.addictionBonusLinear },
                { "lactacidBoostMultiplier", settings_.economy.lactacidBoostMultiplier },
                { "lactacidBoostHours", settings_.economy.lactacidBoostHours },
                { "lactacidConverts", settings_.economy.lactacidConverts },
                { "addictionLitersPerLevel", settings_.economy.addictionLitersPerLevel },
                { "ostimBaseDoseUnits", settings_.economy.ostimBaseDoseUnits },
                { "ostimSpeedScalePerLevel", settings_.economy.ostimSpeedScalePerLevel },
                { "ostimOrgasmBonusUnits", settings_.economy.ostimOrgasmBonusUnits },
                { "ostimSceneCooldownMs", settings_.economy.ostimSceneCooldownMs },
                { "ostimMinIntervalMs", settings_.economy.ostimMinIntervalMs },
                { "ostimOrgasmCooldownMs", settings_.economy.ostimOrgasmCooldownMs },
                { "jarLitersPerJar", settings_.economy.jarLitersPerJar }
            };
            json fluids = json::array();
            for (const auto& fluid : settings_.economy.fluids) {
                fluids.push_back({
                    { "id", fluid.id },
                    { "key", fluid.key },
                    { "potency", fluid.potency },
                    { "pricePerLiter", fluid.pricePerLiter },
                    { "purchasePrice", fluid.purchasePrice ? json(*fluid.purchasePrice) : json(nullptr) }
                });
            }
            economy["fluids"] = fluids;
            root["economy"] = economy;

            root["integrations"] = {
                { "ostimMinVersion", settings_.integrations.ostimMinVersion },
                { "ostimNoFurniture", settings_.integrations.ostimNoFurniture },
                { "ostimNoAutoMode", settings_.integrations.ostimNoAutoMode },
                { "tattooAbuseOnly", settings_.integrations.tattooAbuseOnly },
                { "tattooChancePercent", settings_.integrations.tattooChancePercent },
                { "tattooEntry", settings_.integrations.tattooEntry },
                { "tattooFadeHours", settings_.integrations.tattooFadeHours },
                { "tattooMode", settings_.integrations.tattooMode },
                { "pregnancyConflictResolution", settings_.integrations.pregnancyConflictResolution },
                { "optionalPlugins", settings_.integrations.optionalPlugins }
            };

            root["persistence"] = {
                { "immediateWrites", settings_.persistence.immediateWrites }
            };

            root["hud"] = {
                { "iWantWidgets", settings_.hud.iWantWidgets },
                { "widgetRelevanceMode", settings_.hud.widgetRelevanceMode },
                { "widgetRelevancePercent", settings_.hud.widgetRelevancePercent },
                { "widgetBarLabelMode", settings_.hud.widgetBarLabelMode },
                { "widgetStyleMode", settings_.hud.widgetStyleMode },
                { "widgetX", settings_.hud.widgetX },
                { "widgetY", settings_.hud.widgetY },
                { "widgetScalePercent", settings_.hud.widgetScalePercent }
            };

            std::error_code ec;
            std::filesystem::create_directories(path.parent_path(), ec);

            std::ofstream stream(path);
            if (!stream) {
                SKSE::log::warn("OME: cannot open settings.json for writing ({})", path.string());
                return false;
            }
            stream << root.dump(2) << '\n';
        } catch (const json::exception& e) {
            SKSE::log::warn("OME: failed to serialize settings.json ({})", e.what());
            return false;
        }

        usingDefaults_ = false;
        SKSE::log::info("OME: settings saved to {}", path.string());
        return true;
    }
}

